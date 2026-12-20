// engine.c：渲染引擎（第 0 段 FW_RUNNING 之上的子状态）——ENGINE_CTL 启停、GPU_INFO/CSIF 缓存、DEV_QUERY 四类、VERSION、
// DEVICE_INFO、ENGINE 属性 IOCTL 的进出保护、DPC 到调度线程的转发钩子、拆除前强停、query-remove 否决。
// 文档：KMD-LC-START、KMD-HIB-GSUSP、KMD-DIAG-PERF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 对照的 Linux panthor 代码（drivers/gpu/drm/panthor，SPDX GPL-2.0 or MIT，按 MIT 用）：
//   panthor_hw.c panthor_gpu_info_init()（Copyright 2025 ARM Limited）——GPU_INFO 寄存器逐个读，顺序按原样写；
//   panthor_sched.c panthor_sched_init()（Copyright 2023 Collabora ltd.）——csg_slot_count = min(group_num, MAX_CSGS,
//     MAX_CSG_PRIO + 1)、cs_slot_count = CSG0 stream_num、scoreboard = CS_FEATURES_SCOREBOARDS；
//   panthor_fw.c panthor_init_cs_iface()（Copyright 2023 Collabora ltd.）——cs_reg_count = CS_FEATURES_WORK_REGS、
//     unpreserved = CSF_UNPRESERVED_REG_COUNT；
//   panthor_drv.c panthor_ioctl_dev_query()、panthor_query_timestamp_info()、panthor_query_group_priorities_info()
//     （Copyright 2019 Collabora ltd. 等）——pointer = 0 只回尺寸、各类最小尺寸、copy_struct_from_user + set_uobj 的顺序；
//   panthor_device.h gpu_read64_counter()（Copyright 2019 Linaro Ltd. 等）——高-低-高读法，按原样写。
// RkgEngineInit 分配引擎上下文并挂到 Dev->Eng（RkgEng() 读它）；RkgEngineSetDefaults 填缺省值，RkgEngineApplyParams 在
// StartDevice 读注册表参数；RkgEngineCleanup 由 RemoveDevice 显式调用；WDDM 没有 query-remove 的对应 DDI，本驱动不实现该回调。
// RkgEngineStart 是 StartDevice 与 SetPowerState(D0) 的 bringup 末步；RkgEngineQueryInfo 应答 QAI 的 UMDRIVERPRIVATE
// 里的 DEV_QUERY，RkgEngineReadTimestamp 应答 CalibrateGpuClock。
// RkgIo_ENGINE_CTL 的 START/STOP 取 CtlLock，等待有超时（不超过 4 s）。Eng->Rundown 与 Eng->State 的语义不变：START 时
// 重新打开 rundown，STOP 时等它在途的持有者归零；escape.c 的 DEV_QUERY 门槛直接读这两个字段。
// 引擎上下文还持有 WDDM 组链、退役表与 RetireLock，它们随适配器一起分配，不随 START/STOP 重建。
// RkgEngineStartLocked 无法获得调度线程对象时，置 StopEvent 后按句柄等线程退出再关句柄：不等的话 StartDevice 随后失败、
// RemoveDevice 释放 Eng 时线程可能还在用它。
// 温重启的 RkgEngineResume 与挂起失败的回退都在置回 READY 之前调 ExReInitializeRundownProtection：挂起时
// ExWaitForRundownProtectionRelease 把 rundown 收掉了，不重开则所有入口一直返返回 STATUS_INVALID_DEVICE_STATE。入口放行
// 判定是纯函数 RkgGpuRtpmEntryGate（gpu_rtpm_calc.h；运行时电源断电期间放行只读缓存的入口，其余输入与 pwrsave_calc.c 的
// RkgPsEntryGate 逐值相同），ENGINE 属性、0xC00 Escape 与 QAI 查询三处共用。运行时电源的恢复在 rundown 已重开时不再重开。
#include "gpuversion.h"  // GPU_DRIVER_VERSION：驱动版本串（取自 MSBuild 属性 Rk3588GpuVersion，见 gpuversion.h），本文件报告它
#include "ddilevel.h"    // RkgDdiLevelName：VERSION 的 desc 按编译级别报 WDDM 名（缺省 3.0，别写死字符串）
#include "render.h"
#include "hwq.h"        // 注入与看门狗共用的 GPU_ENGINE_TIMEOUT 上报（RkgHwqInjectReportPlan / RkgHwqReportEngineTimeout）
#include "pwrsave.h"    // RkgPsEngineNext 的状态转移；挂起与恢复按它判边

// pwrsave.h 抄的引擎状态编号必须与 render.h / rk3588gpu_uapi.h 一致（纯函数在主机单测里也用它）
C_ASSERT(RKGPU_ENGINE_OFF == RKG_PS_ENG_OFF && RKGPU_ENGINE_READY == RKG_PS_ENG_READY &&
         RKGPU_ENGINE_RESETTING == RKG_PS_ENG_RESETTING && RKGPU_ENGINE_LOST == RKG_PS_ENG_LOST &&
         RKGPU_ENGINE_SUSPENDED == RKG_PS_ENG_SUSPENDED);

// ZwWaitForSingleObject 只在 ntifs.h 声明（ntoskrnl 导出）；本文件只包含 ntddk.h，
// 同 log.c 的 ZwFlushBuffersFile 补一个同样的声明
NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject(_In_ HANDLE Handle, _In_ BOOLEAN Alertable, _In_opt_ PLARGE_INTEGER Timeout);

static PCSTR
RkgEngineStateName (LONG State)
{
  static const PCSTR Names[] = { "OFF", "READY", "RESETTING", "LOST", "SUSPENDED" };
  return ((ULONG)State < ARRAYSIZE(Names)) ? Names[State] : "?";
}

// ---- 初始化（AddDevice）与参数（StartDevice） ---------------------------------------------------------------------------

// 缺省参数：BO 配额 = 物理内存的 3/4。
static VOID
RkgEngineSetDefaults (PRKG_ENGINE Eng)
{
  PPHYSICAL_MEMORY_RANGE Ranges;
  ULONG64                Total = 0;
  ULONG                  i;

  Eng->WatchdogMs = RKG_WATCHDOG_MS;                 // 没有注册表读取路径，恒 12 s（DEVICE_INFO 输出，reset.c 的看门狗定时器也用它）
  Eng->JobTimeoutMs = RKG_JOB_TIMEOUT_MS;
  Ranges = MmGetPhysicalMemoryRanges();
  if (Ranges != NULL) {
    for (i = 0; Ranges[i].BaseAddress.QuadPart != 0 || Ranges[i].NumberOfBytes.QuadPart != 0; i++) {
      Total += (ULONG64)Ranges[i].NumberOfBytes.QuadPart;
    }
    ExFreePool(Ranges);
  }
  Eng->BoQuotaBytes = Total / 4 * 3;
}

// 在 StartDevice 读注册表 Parameters\JobTimeoutMs、Parameters\BoQuotaMB（GpuRegQueryULong，log.c）。Key = NULL 时只记日志。
_Use_decl_annotations_
VOID
RkgEngineApplyParams (PRKG_ENGINE Eng, HANDLE ParamsKey)
{
  ULONG Val;

  if (ParamsKey != NULL) {
    if (NT_SUCCESS(GpuRegQueryULong(ParamsKey, L"JobTimeoutMs", &Val)) && Val >= 100 && Val <= 600000) {
      Eng->JobTimeoutMs = Val;
    }
    if (NT_SUCCESS(GpuRegQueryULong(ParamsKey, L"BoQuotaMB", &Val)) && Val != 0) {
      Eng->BoQuotaBytes = (ULONG64)Val << 20;      // 全设备 BO 字节配额（gem.c 用它判 STATUS_QUOTA_EXCEEDED）
    }
  }
  GpuLog('I', "engine: BO quota %llu MiB, job timeout %u ms, watchdog %u ms%s", Eng->BoQuotaBytes >> 20, Eng->JobTimeoutMs,
         Eng->WatchdogMs, (ParamsKey != NULL) ? "" : " (Parameters key not readable: defaults)");
}

// 分配引擎上下文并挂到 Dev->Eng（RkgEng() 读它）；锁与硬件门在这里初始化：RkgLockInit 不返回状态，
// ExInitializeResourceLite 返回状态。注册表参数在 StartDevice 读。
// ExInitializeResourceLite 失败时释放上下文并返回该状态，Dev->Eng 保持 NULL。
_Use_decl_annotations_
NTSTATUS
RkgEngineInit (PGPU_DEVICE Dev)
{
  PRKG_ENGINE           Eng;
  NTSTATUS              Status;

  Eng = (PRKG_ENGINE)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Eng), RKG_POOL_TAG);   // 清零
  if (Eng == NULL) {
    GpuLog('E', "engine: cannot allocate the engine context (%u bytes)", (ULONG)sizeof(*Eng));
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  Status = ExInitializeResourceLite(&Eng->HwGate);
  if (!NT_SUCCESS(Status)) {
    ExFreePoolWithTag(Eng, RKG_POOL_TAG);
    return Status;
  }
  Eng->Dev = Dev;
  Eng->State = RKGPU_ENGINE_OFF;
  // 初始即"已收尾"：各入口的门槛（RkgEscEngineEnter、RkgEngineQueryInfo）一律失败，直到 START 或温重启的 RESUME 调
  // ExReInitializeRundownProtection
  ExInitializeRundownProtection(&Eng->Rundown);
  ExWaitForRundownProtectionRelease(&Eng->Rundown);
  KeInitializeEvent(&Eng->SchedWake, SynchronizationEvent, FALSE);
  KeInitializeEvent(&Eng->StopEvent, NotificationEvent, FALSE);
  KeInitializeSpinLock(&Eng->EvtLock);
  KeInitializeTimerEx(&Eng->Watchdog, NotificationTimer);
  KeInitializeDpc(&Eng->WatchdogDpc, RkgWatchdogDpc, Eng);
  KeInitializeTimerEx(&Eng->BindWatch, NotificationTimer);   // 未绑槽作业的看护（submit.c 的 RkgBindWatchDpc）
  KeInitializeDpc(&Eng->BindWatchDpc, RkgBindWatchDpc, Eng);
  // 等 CSG 请求确认用的高分辨率定时器（group.c 的 RkgCsgWaitAcks）。分配不到时字段为 NULL，等待退回 KeDelayExecutionThread。
  KeInitializeEvent(&Eng->AckTick, SynchronizationEvent, FALSE);
  Eng->AckTimer = ExAllocateTimer(RkgAckTimerFire, Eng, EX_TIMER_HIGH_RESOLUTION);
  InitializeListHead(&Eng->AsLru);
  InitializeListHead(&Eng->GroupRelease);
  InitializeListHead(&Eng->WddmGroups);              // WDDM 组链（SchedLock）
  InitializeListHead(&Eng->RetireList);              // 节点 0 的 fence 退役表（RetireLock）
  InitializeListHead(&Eng->HeldPaging);              // 中途抢占保留的分页包表项（RetireLock）
  KeInitializeSpinLock(&Eng->RetireLock);
  KeInitializeSpinLock(&Eng->PfPreLock);             // 提交前快照表（submit.c）
  Eng->AsAllocMask = 1;
  RkgLockInit(&Eng->McuWinLock);
  RkgLockInit(&Eng->SchedLock);
  RkgLockInit(&Eng->AsLock);
  RkgEngineSetDefaults(Eng);
  Dev->Eng = Eng;
  return STATUS_SUCCESS;
}

static VOID
RkgStopSchedThread (PRKG_ENGINE Eng)
{
  if (Eng->SchedThread == NULL) {
    return;
  }
  KeSetEvent(&Eng->StopEvent, IO_NO_INCREMENT, FALSE);
  (VOID)KeWaitForSingleObject(Eng->SchedThread, Executive, KernelMode, FALSE, NULL);
  ObDereferenceObject(Eng->SchedThread);
  Eng->SchedThread = NULL;
}

// 由 RemoveDevice 显式调用：正常路径上 StopDevice/SetPowerState(D3) 已经强停过引擎，这里只做最后的清理（线程、定时器、
// 各模块的设备级资源、ERESOURCE），最后释放 Dev->Eng。幂等。
_Use_decl_annotations_
VOID
RkgEngineCleanup (PGPU_DEVICE Dev)
{
  PRKG_ENGINE Eng = Dev->Eng;

  if (Eng == NULL) {
    return;
  }
  (VOID)KeCancelTimer(&Eng->Watchdog);
  // 未绑槽看护：先停用（DPC 与提交路径都不再布置），再取消。正在跑的 DPC 可能在停用前已经占到布置权、随后才
  // KeSetTimer，所以等 DPC 运行完（KeFlushQueuedDpcs）后再取消一次。
  InterlockedExchange(&Eng->BindWatchArmed, 2);
  (VOID)KeCancelTimer(&Eng->BindWatch);
  RkgStopSchedThread(Eng);
  KeFlushQueuedDpcs();
  (VOID)KeCancelTimer(&Eng->BindWatch);
  // 命令流转储请求的最后处理回收：调度线程从没建起，或别的线程（杀组、挂起收尾）在调度线程退出之后才挂上请求时，
  // 线程退出处的那次回收没有覆盖到，请求持有的 VM 引用会留下。这里写放弃行、放 VM 引用。线程退出时已回收过的，
  // 挂起标志为 0，函数直接返回，所以重复调用安全。放在各模块的设备级清理（RkgGemEngineCleanup）、
  // HwGate 删除与释放引擎上下文之前：放的可能是最后一个 VM 引用，释放时（RkgVmRelease）要用引擎上下文的 AsLock，
  // AS 仍绑定时还取 HwGate。
  RkgSchedPfDumpRun(Eng, TRUE);
  if (Eng->AckTimer != NULL) {
    (VOID)ExDeleteTimer(Eng->AckTimer, TRUE, TRUE, NULL);   // 取消并等回调运行完，之后才释放引擎上下文
    Eng->AckTimer = NULL;
  }
  RkgVmKmapDrainIdle(Eng);                           // 引擎停止时留在链上的 MCU 窗口映射（拆除已停固件、关 AS0）
  RkgGemEngineCleanup(Eng);
  (VOID)ExDeleteResourceLite(&Eng->HwGate);
  Dev->Eng = NULL;
  ExFreePoolWithTag(Eng, RKG_POOL_TAG);
}

// ---- 启动：GPU_INFO / CSIF / 接口区 -------------------------------------------------------------------------------------

// panthor_device.h gpu_read64_counter()（按原样写）：先读高、再读低、再读高，两次高位不等就重来
static ULONG64
RkgReadCounter64 (PGPU_DEVICE Dev, ULONG Off)
{
  ULONG Lo, Hi1, Hi2;

  do {
    Hi1 = GpuRd(Dev, Off + 4);
    Lo = GpuRd(Dev, Off);
    Hi2 = GpuRd(Dev, Off + 4);
  } while (Hi1 != Hi2);
  return Lo | ((ULONG64)Hi2 << 32);
}

// panthor_hw.c panthor_gpu_info_init()（顺序按原样写；本板 arch 10.8 没有 PWR_CONTROL，present 从 GPU 控制区读）
static VOID
RkgReadGpuInfo (PRKG_ENGINE Eng)
{
  PGPU_DEVICE                     Dev = Eng->Dev;
  struct rkgpu_panthor_gpu_info  *I = &Eng->GpuInfo;
  ULONG                           i;

  RtlZeroMemory(I, sizeof(*I));
  I->gpu_id = GpuRd(Dev, GPU_ID);
  I->csf_id = GpuRd(Dev, GPU_CSF_ID);
  I->gpu_rev = GpuRd(Dev, GPU_REVID);
  I->core_features = GpuRd(Dev, GPU_CORE_FEATURES);
  I->l2_features = GpuRd(Dev, GPU_L2_FEATURES);
  I->tiler_features = GpuRd(Dev, GPU_TILER_FEATURES);
  I->mem_features = GpuRd(Dev, GPU_MEM_FEATURES);
  I->mmu_features = GpuRd(Dev, GPU_MMU_FEATURES);
  I->thread_features = GpuRd(Dev, RKG_GPU_THREAD_FEATURES);
  I->max_threads = GpuRd(Dev, GPU_THREAD_MAX_THREADS);
  I->thread_max_workgroup_size = GpuRd(Dev, RKG_GPU_THREAD_MAX_WORKGROUP);
  I->thread_max_barrier_size = GpuRd(Dev, RKG_GPU_THREAD_MAX_BARRIER);
  I->coherency_features = GpuRd(Dev, GPU_COHERENCY_FEATURES);
  for (i = 0; i < 4; i++) {
    I->texture_features[i] = GpuRd(Dev, RKG_GPU_TEXTURE_FEATURES(i));
  }
  I->as_present = GpuRd(Dev, GPU_AS_PRESENT);
  I->gpu_features = GpuRd64(Dev, GPU_FEATURES);       // arch 11 起才有，本板读到 0
  I->shader_present = GpuRd64(Dev, GPU_SHADER_PRESENT);
  I->tiler_present = GpuRd64(Dev, GPU_TILER_PRESENT);
  I->l2_present = GpuRd64(Dev, GPU_L2_PRESENT);
  I->selected_coherency = RKGPU_PANTHOR_GPU_COHERENCY_NONE;   // panthor_gpu_coherency_init：非 dma-coherent → NONE（第 0 段写的 31）
}

static ULONG
RkgPopcount (ULONG64 X)
{
  ULONG N = 0;

  for (; X != 0; X &= X - 1) {
    N++;
  }
  return N;
}

// 共享段里 32 位对齐读（段是非缓存/WC 映射，只做对齐 volatile 读）
static ULONG
RkgShRd (PGPU_DEVICE Dev, ULONG Off)
{
  return *(volatile ULONG *)((volatile UCHAR *)Dev->Fw.Shared + Off);
}

// 由共享段控制区算出每个槽的 CSG/CS input/output 指针（panthor_init_csg_iface/panthor_init_cs_iface 的取法；
// 第 0 段 CsfGlbCheck 在 FW_START 时已逐个校验过，这里越界仍按失败处理）
_Use_decl_annotations_
NTSTATUS
RkgEngineMapIfaces (PRKG_ENGINE Eng)
{
  PGPU_DEVICE            Dev = Eng->Dev;
  const CSF_GLB_SUMMARY *G = &Dev->Fw.Glb;
  ULONG                  Sz = Dev->Fw.SharedSize;
  ULONG                  g, s;

  if (Dev->Fw.Shared == NULL || !Dev->Fw.IfaceReady) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  for (g = 0; g < Eng->CsgSlotCount; g++) {
    RKG_CSG_SLOT *Slot = &Eng->Slots[g];
    ULONG64       CsgOff = CSF_GROUP_CONTROL_OFFSET + (ULONG64)g * G->GroupStride;
    ULONG         InOff, OutOff;

    s = 0;
    if (CsgOff + sizeof(CSF_CSG_CONTROL) > Sz) {
      goto Bad;
    }
    InOff = CsfSharedOffset(CSF_MCU_SHARED_VA, Sz, RkgShRd(Dev, (ULONG)CsgOff + 0x04), sizeof(CSF_CSG_INPUT));
    OutOff = CsfSharedOffset(CSF_MCU_SHARED_VA, Sz, RkgShRd(Dev, (ULONG)CsgOff + 0x08), sizeof(CSF_CSG_OUTPUT));
    if (InOff == CSF_NO_INDEX || OutOff == CSF_NO_INDEX) {
      goto Bad;
    }
    Slot->In = (volatile CSF_CSG_INPUT *)((volatile UCHAR *)Dev->Fw.Shared + InOff);
    Slot->Out = (volatile CSF_CSG_OUTPUT *)((volatile UCHAR *)Dev->Fw.Shared + OutOff);
    for (s = 0; s < Eng->CsSlotCount; s++) {
      ULONG64 CsOff = CsgOff + CSF_STREAM_CONTROL_OFFSET + (ULONG64)s * G->StreamStride;

      if (CsOff + sizeof(CSF_CS_CONTROL) > Sz) {
        goto Bad;
      }
      InOff = CsfSharedOffset(CSF_MCU_SHARED_VA, Sz, RkgShRd(Dev, (ULONG)CsOff + 0x04), sizeof(CSF_CS_INPUT));
      OutOff = CsfSharedOffset(CSF_MCU_SHARED_VA, Sz, RkgShRd(Dev, (ULONG)CsOff + 0x08), sizeof(CSF_CS_OUTPUT));
      if (InOff == CSF_NO_INDEX || OutOff == CSF_NO_INDEX) {
        goto Bad;
      }
      Slot->CsIn[s] = (volatile CSF_CS_INPUT *)((volatile UCHAR *)Dev->Fw.Shared + InOff);
      Slot->CsOut[s] = (volatile CSF_CS_OUTPUT *)((volatile UCHAR *)Dev->Fw.Shared + OutOff);
    }
    continue;
Bad:
    GpuLog('E', "engine: CSG %u / CS %u interface outside the shared section", g, s);
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  return STATUS_SUCCESS;
}

static NTSTATUS
RkgEngineStartLocked (PRKG_ENGINE Eng)
{
  PGPU_DEVICE                     Dev = Eng->Dev;
  const CSF_GLB_SUMMARY          *G = &Dev->Fw.Glb;
  struct rkgpu_panthor_csif_info *C = &Eng->Csif;
  OBJECT_ATTRIBUTES               Oa;
  HANDLE                          Thread;
  NTSTATUS                        Status;
  ULONG                           i;

  if (Eng->State != RKGPU_ENGINE_OFF) {
    return STATUS_DEVICE_BUSY;                       // EBUSY：已在 READY，或 LOST/RESETTING（要先 STOP）
  }
  if (Dev->HwState != RK3588GPU_HW_FW_RUNNING || !Dev->HwOn || !Dev->Fw.IfaceReady) {
    GpuLog('W', "engine: start refused, HwState %s (run gpudiag bringup first)", GpuStateName(Dev->HwState));
    return STATUS_INVALID_DEVICE_STATE;              // ENODEV：先 POWER_ON → FW_LOAD → FW_START
  }

  RkgReadGpuInfo(Eng);
  // panthor_sched_init：至少要一个用户 AS；槽数 = min(group_num, MAX_CSGS, MAX_CSG_PRIO + 1)；本驱动再限到静态表大小
  if ((Eng->GpuInfo.as_present & ~1u) == 0) {
    GpuLog('E', "engine: AS_PRESENT %08x has no user address space", Eng->GpuInfo.as_present);
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  RtlZeroMemory(C, sizeof(*C));
  C->csg_slot_count = min(min(G->GroupNum, CSF_MAX_CSGS), RKG_MAX_CSG_PRIO + 1);
  C->csg_slot_count = min(C->csg_slot_count, RKG_MAX_CSG_SLOTS);
  C->cs_slot_count = G->StreamNum;
  C->cs_reg_count = (G->CsFeatures & 0xFF) + 1;            // CS_FEATURES_WORK_REGS
  C->scoreboard_slot_count = (G->CsFeatures >> 8) & 0xFF;  // CS_FEATURES_SCOREBOARDS
  C->unpreserved_cs_reg_count = RKG_CSF_UNPRESERVED_REGS;
  Eng->CsgSlotCount = C->csg_slot_count;
  Eng->CsSlotCount = min(C->cs_slot_count, RKG_MAX_CS_PER_CSG);

  RtlZeroMemory(Eng->Slots, sizeof(Eng->Slots));
  Status = RkgEngineMapIfaces(Eng);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  for (i = 0; i < GPU_AS_COUNT; i++) {
    Eng->As[i].Vm = NULL;
  }
  Eng->AsAllocMask = 1;                              // AS0 = MCU
  InitializeListHead(&Eng->AsLru);
  Eng->PendingJob = 0;
  Eng->PendingMmu = 0;
  Eng->WakeReasons = 0;
  Eng->ResetPending = 0;
  Eng->ResetReason = RKGPU_RESET_NONE;
  Eng->CsgSlotsUsed = 0;
  Eng->UserAsUsed = 0;
  Eng->Generation += 1u;                                                     // 0 留给"引擎从未启动"
  if (Eng->Generation == 0u) {
    Eng->Generation = 1u;                                                    // 32 位回绕时跳过 0
  }
  KeClearEvent(&Eng->StopEvent);

  // 调度线程
  InitializeObjectAttributes(&Oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
  Status = PsCreateSystemThread(&Thread, THREAD_ALL_ACCESS, &Oa, NULL, NULL, RkgSchedThreadMain, Eng);
  if (!NT_SUCCESS(Status)) {
    GpuLog('E', "engine: PsCreateSystemThread failed 0x%08x", Status);
    return Status;
  }
  Status = ObReferenceObjectByHandle(Thread, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&Eng->SchedThread, NULL);
  if (!NT_SUCCESS(Status)) {
    // 无法获得线程对象：线程已经在跑。置 StopEvent 后用句柄等它退出（线程看到 StopEvent 即退出），再关句柄——
    // 不等的话 StartDevice 随后失败、RemoveDevice 释放 Eng 时线程可能还在用它
    KeSetEvent(&Eng->StopEvent, IO_NO_INCREMENT, FALSE);
    (VOID)ZwWaitForSingleObject(Thread, FALSE, NULL);
    ZwClose(Thread);
    Eng->SchedThread = NULL;
    GpuLog('E', "engine: ObReferenceObjectByHandle(thread) failed 0x%08x (thread stopped and waited for)", Status);
    return Status;
  }
  ZwClose(Thread);

  ExReInitializeRundownProtection(&Eng->Rundown);
  // 中断屏蔽：记下第 0 段的值，STOP 时还原；JOB 全开、MMU 只开 AS0（用户 AS 位由 vm.c 激活时开）、GPU 0x20103
  for (i = 0; i < RK3588GPU_IRQ_COUNT; i++) {
    Eng->SavedMask[i] = Dev->Irq[i].Info.Mask;
  }
  GpuSetMasks(Dev, GPU_INTERRUPTS_MASK, 0x1u, JOB_INT_ALL);
  InterlockedExchange(&Eng->State, RKGPU_ENGINE_READY);
  RkgWatchdogStart(Eng);

  GpuLog('I', "engine: READY (gen %u): gpu_id %08x rev %08x csf %08x l2 %08x tiler %08x mem %08x mmu %08x as %08x "
         "shader %llx tiler %llx l2 %llx core %08x thread %08x/%u/%u/%u coherency %08x tex %08x %08x %08x %08x",
         Eng->Generation, Eng->GpuInfo.gpu_id, Eng->GpuInfo.gpu_rev, Eng->GpuInfo.csf_id, Eng->GpuInfo.l2_features,
         Eng->GpuInfo.tiler_features, Eng->GpuInfo.mem_features, Eng->GpuInfo.mmu_features, Eng->GpuInfo.as_present,
         Eng->GpuInfo.shader_present, Eng->GpuInfo.tiler_present, Eng->GpuInfo.l2_present, Eng->GpuInfo.core_features,
         Eng->GpuInfo.thread_features, Eng->GpuInfo.max_threads, Eng->GpuInfo.thread_max_workgroup_size,
         Eng->GpuInfo.thread_max_barrier_size, Eng->GpuInfo.coherency_features, Eng->GpuInfo.texture_features[0],
         Eng->GpuInfo.texture_features[1], Eng->GpuInfo.texture_features[2], Eng->GpuInfo.texture_features[3]);
  GpuLog('I', "engine: CSIF csg %u cs %u regs %u scoreboards %u unpreserved %u; masks gpu %08x mmu %08x job %08x "
         "(stage 0 had %08x/%08x/%08x)", C->csg_slot_count, C->cs_slot_count, C->cs_reg_count, C->scoreboard_slot_count,
         C->unpreserved_cs_reg_count, GPU_INTERRUPTS_MASK, 0x1u, JOB_INT_ALL, Eng->SavedMask[RK3588GPU_IRQ_GPU],
         Eng->SavedMask[RK3588GPU_IRQ_MMU], Eng->SavedMask[RK3588GPU_IRQ_JOB]);
  if (Eng->GpuInfo.gpu_id != GPU_EXPECT_ID || Eng->GpuInfo.l2_features != GPU_EXPECT_L2_FEATURES ||
      Eng->GpuInfo.mem_features != GPU_EXPECT_MEM_FEATURES || Eng->GpuInfo.as_present != GPU_EXPECT_AS_PRESENT ||
      Eng->GpuInfo.shader_present != GPU_EXPECT_SHADER_PRESENT) {
    GpuLog('W', "engine: GPU_INFO differs from the RK3588 values in regs.h (only logged)");
  }
  return STATUS_SUCCESS;
}

// StartDevice/SetPowerState(D0) 的 bringup 末步，与 ENGINE_CTL START 调用同一个函数。持 CtlLock。
_Use_decl_annotations_
NTSTATUS
RkgEngineStart (PGPU_DEVICE Dev)
{
  return RkgEngineStartLocked(RkgEng(Dev));
}

// 引擎停止：持 CtlLock。之后文件留着，但 ENGINE 属性 IOCTL 一律 ENODEV；
// BO 内存留到文件关闭（GPU 已不可达）。
static VOID
RkgEngineStopLocked (PRKG_ENGINE Eng, PCSTR Why, BOOLEAN ColdLost)
{
  PGPU_DEVICE Dev = Eng->Dev;
  LONG        Old = Eng->State;

  if (Old == RKGPU_ENGINE_OFF) {
    return;
  }
  GpuLog('I', "engine: stop (%s) from %s", Why, RkgEngineStateName(Old));
  InterlockedExchange(&Eng->State, RKGPU_ENGINE_OFF);  // 新来的 ENGINE 属性 IOCTL → ENODEV
  ExWaitForRundownProtectionRelease(&Eng->Rundown);  // 在途的 ENGINE 属性 IOCTL 退出（它们不拿 CtlLock）
  RkgWatchdogStop(Eng);
  RkgHwGateExclusive(Eng);
  RkgSchedKillAll(Eng, ColdLost);                    // 所有组 TERMINATE（尽力）、fence 带错完成；冷路径另置冷丢失标志
  RkgVmReleaseAllAs(Eng, (BOOLEAN)(Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN));   // 用户 AS 关闭
  RkgHwGateRelease(Eng);
  RkgStopSchedThread(Eng);
  KeFlushQueuedDpcs();                               // 已排队的看门狗 DPC 运行完再往下
  if (Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN) {
    GpuSetMasks(Dev, Eng->SavedMask[RK3588GPU_IRQ_GPU], Eng->SavedMask[RK3588GPU_IRQ_MMU], Eng->SavedMask[RK3588GPU_IRQ_JOB]);
  }
  Eng->PendingJob = 0;
  Eng->PendingMmu = 0;
  Eng->WakeReasons = 0;
  InterlockedExchange64(&Eng->BindWatchSince, 0);    // 组已全部终止：未绑槽看护的发布值作废，下次启动由调度线程重新发布
  GpuLog('I', "engine: OFF, HwState %s", GpuStateName(Dev->HwState));
}

_Use_decl_annotations_
VOID
RkgEngineForceStop (PGPU_DEVICE Dev, PCSTR Why, BOOLEAN ColdLost)
{
  PRKG_ENGINE Eng = RkgEng(Dev);

  if (Eng->State != RKGPU_ENGINE_OFF) {
    RkgEngineStopLocked(Eng, Why, ColdLost);
  }
}

_Use_decl_annotations_
BOOLEAN
RkgEngineIsOff (PGPU_DEVICE Dev)
{
  return (BOOLEAN)(RkgEng(Dev)->State == RKGPU_ENGINE_OFF);
}

// ---- 引擎挂起与恢复（温路径的第一步） -----------------------------------------------------------------------------------
// 挂起顺序照 panthor_device_suspend（ref/linux/panthor/panthor_device.c:570-605）：调度器 → 固件 → MMU → GPU；
// MMU 那一步只解绑 AS 槽，VM 与页表保留（[参考: ref/linux/panthor/panthor_mmu.c:1936-1972]）。停 MCU、关 AS0、L2 下电与整卡
// 断电在温断电入口，本函数不访问固件段、内存池与调度线程。
// 与 RkgEngineStopLocked 的差别：组只挂起不终止、VM 不销毁、调度线程不退出、中断屏蔽在恢复时还原而不是还原成 START 前的值。

_Use_decl_annotations_
NTSTATUS
RkgEngineSuspend (PGPU_DEVICE Dev)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  LONG        Old = Eng->State;
  LONG        New = (LONG)RkgPsEngineNext(RKG_PS_ENG_OP_SUSPEND, (ULONG)Old);
  LONG        Before;
  LONG        Kept;
  ULONG       Unbound;
  ULONG       i;
  NTSTATUS    St;

  if (New == (LONG)RKG_PS_ENG_ILLEGAL) {
    GpuLog('E', "engine: suspend refused from %s: only Ready can suspend; caller must use the cold power path",
           RkgEngineStateName(Old));
    return STATUS_INVALID_DEVICE_STATE;
  }
  if (Old == RKGPU_ENGINE_SUSPENDED) {
    GpuLog('I', "engine: already suspended (%ld group(s) kept, %ld AS slot(s) unbound), nothing to do",
           Eng->PsSuspendedGroups, Eng->PsUnboundVms);
    return STATUS_SUCCESS;
  }

  GpuLog('I', "engine: suspend from %s", RkgEngineStateName(Old));
  // 先置"已挂起"：新的 ENGINE 属性 IOCTL 立刻拒；提交仍然入队（submit.c 按状态判推不推）。失败时改回 READY
  InterlockedExchange(&Eng->State, RKGPU_ENGINE_SUSPENDED);
  ExWaitForRundownProtectionRelease(&Eng->Rundown);  // 在途的 ENGINE 属性 IOCTL 退出
  RkgWatchdogStop(Eng);
  RkgHwGateExclusive(Eng);                           // 调度线程的绑槽、推入与页错误处理都停在门外

  // 记下此刻的三组屏蔽（含 vm.c 给用户 AS 开着的故障位），恢复时按它还原
  for (i = 0; i < RK3588GPU_IRQ_COUNT; i++) {
    Eng->PsMask[i] = Dev->Irq[i].Info.Mask;
  }
  Eng->PsMasksSaved = TRUE;
  if (Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN) {
    GpuSetMasks(Dev, 0, 0, 0);                       // 挂起期间不收中断：没有在槽组，AS 也马上解绑
  }

  Before = Eng->WStat.Suspends;
  RkgLockAcquire(&Eng->SchedLock);
  St = RkgSchedSuspendAllLocked(Eng);                // 能运行的挂起、其余终止，逐槽等 ack
  RkgLockRelease(&Eng->SchedLock);
  Kept = Eng->WStat.Suspends - Before;
  if (!NT_SUCCESS(St)) {
    // 组已按挂起表收好（保留的仍是 SUSPENDED、终止的已是 TERMINATED）；硬件没动过，退回 READY 让调用者走现行冷路径
    if (Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN) {
      GpuSetMasks(Dev, Eng->PsMask[RK3588GPU_IRQ_GPU], Eng->PsMask[RK3588GPU_IRQ_MMU], Eng->PsMask[RK3588GPU_IRQ_JOB]);
    }
    // 上面 ExWaitForRundownProtectionRelease 已把 rundown 收掉，改回 READY 之前要重新打开，否则所有入口一直被拒。
    // 此刻状态还是 SUSPENDED，新进入者被状态与 rundown 一起挡住，重开时没有在途者。
    ExReInitializeRundownProtection(&Eng->Rundown);
    InterlockedExchange(&Eng->State, RKGPU_ENGINE_READY);
    RkgHwGateRelease(Eng);
    RkgWatchdogStart(Eng);
    GpuLog('E', "engine: suspend failed at the group suspend step (0x%08x, %ld group(s) kept): state back to Ready, "
           "caller must fall back to the cold power path", St, Kept);
    return St;
  }

  // 用户 AS 槽全部解绑：VM 对象、根表与 BO 保留，AS 在挂起期间不再可用（RkgVmActive 看引擎状态）
  Unbound = RkgVmSuspendAllAs(Eng);
  Eng->PsSuspendedGroups = Kept;
  Eng->PsUnboundVms = (LONG)Unbound;
  {
    KIRQL Irql;

    // 挂起前已到的中断位作废：AS 已解绑、槽已空，恢复后按当时现场重来（与 RkgEngineStopLocked 复位待处理位同口径）
    KeAcquireSpinLock(&Eng->EvtLock, &Irql);
    Eng->PendingJob = 0;
    Eng->PendingMmu = 0;
    Eng->WakeReasons = 0;
    KeReleaseSpinLock(&Eng->EvtLock, Irql);
  }
  RkgHwGateRelease(Eng);
  if (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) {
    // 运行时电源（组件 0 进 F1）的挂起：步骤与 D3 相同（rundown 已收、全部能运行的组已挂起保留）。下电全部做完之后
    //   运行时电源一侧调 RkgEngineRtpmRundownOpen 重开 rundown，只读缓存或只改内存的入口在断电期间放行（放行判定
    //   RkgGpuRtpmEntryGate）；下电第 2～4 步进行期间入口仍按"rundown 已收掉"被拒
    GpuLog('I', "engine: suspended for the runtime power off (%s -> %s): %ld group(s) kept, %u AS slot(s) unbound, "
           "submissions are queued until the runtime power on", RkgEngineStateName(Old), RkgEngineStateName(Eng->State),
           Kept, Unbound);
    return STATUS_SUCCESS;
  }
  GpuLog('I', "engine: suspended (%s -> %s): %ld group(s) kept, %u AS slot(s) unbound, submissions are queued until resume",
         RkgEngineStateName(Old), RkgEngineStateName(Eng->State), Kept, Unbound);
  return STATUS_SUCCESS;
}

// 运行时电源断电完成之后（持 CtlLock、PASSIVE）：引擎 SUSPENDED 且 RtpmOff 为 1 时重开挂起收掉的 rundown。挂起与停止
//   引擎（都持 CtlLock）是仅有的收 rundown 的一方，这里取不到引用即为已收掉，ExReInitializeRundownProtection 的前提成立
_Use_decl_annotations_
VOID
RkgEngineRtpmRundownOpen (PGPU_DEVICE Dev)
{
  PRKG_ENGINE Eng = RkgEng(Dev);

  if (Eng->State != RKGPU_ENGINE_SUSPENDED || InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) == 0) {
    return;
  }
  if (ExAcquireRundownProtection(&Eng->Rundown)) {
    ExReleaseRundownProtection(&Eng->Rundown);
    return;
  }
  ExReInitializeRundownProtection(&Eng->Rundown);
  GpuLog('I', "engine: rundown reopened after the runtime power off: entries that only read cached data or change memory "
         "pass while the GPU is off (engine %s, %ld group(s) kept)", RkgEngineStateName(Eng->State), Eng->PsSuspendedGroups);
}

// 恢复：硬件已由温重启入口上电、软复位、重拷固件段并启动 MCU；这里收软件状态。
// 不重新启用任何 AS：有作业或未完成作业的组由调度线程的 RkgSchedBindWaitingLocked 按 RESUME 绑回，绑槽时 RkgVmActive 重新分配 AS。
_Use_decl_annotations_
NTSTATUS
RkgEngineResume (PGPU_DEVICE Dev)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  LONG        Old = Eng->State;
  LONG        New = (LONG)RkgPsEngineNext(RKG_PS_ENG_OP_RESUME, (ULONG)Old);

  if (New == (LONG)RKG_PS_ENG_ILLEGAL) {
    GpuLog('E', "engine: resume refused from %s: only Suspended can resume; caller must use the cold bringup",
           RkgEngineStateName(Old));
    return STATUS_INVALID_DEVICE_STATE;
  }
  if (Old == RKGPU_ENGINE_READY) {
    GpuLog('I', "engine: resume from Ready: already usable, nothing to do");
    return STATUS_SUCCESS;
  }

  RkgHwGateExclusive(Eng);
  RkgVmResumeAllAs(Eng);                             // 清空 AS 槽分配（AS0 恒占）
  if (Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN) {
    const ULONG *M = Eng->PsMasksSaved ? Eng->PsMask : Eng->SavedMask;   // 没走挂起就到这里（不该发生）：退回 START 前的值

    // 还原挂起前的屏蔽；用户 AS 的故障位清掉（AS 槽已全部空出，绑槽时 RkgAsEnable 按需再开）。
    // AS0 的故障位恒开：恢复之前温重启入口已重启 MCU，AS0 页错误关掉的位不能带到恢复之后，否则此后 AS0 页错误不再上报。
    // 挂起失败退回 READY 的一支不改：那时 MCU 没有重启，照挂起前的值还原。
    GpuSetMasks(Dev, M[RK3588GPU_IRQ_GPU], (M[RK3588GPU_IRQ_MMU] & ~(MMU_INT_FAULT_MASK & ~1u)) | 1u,
                M[RK3588GPU_IRQ_JOB]);
  }
  Eng->PsMasksSaved = FALSE;
  // 挂起时 ExWaitForRundownProtectionRelease 把 rundown 收掉了，恢复必须重新打开，否则所有入口一直返回
  // STATUS_INVALID_DEVICE_STATE（温重启后 Vulkan 无法创建设备就是这个原因）。重新打开放在置 READY 之前：此刻状态还是
  // SUSPENDED，新进入者已被拒，重新打开时没有在途者；置 READY 之后再打开会把在途者的引用一起作废。
  // 运行时电源的恢复：断电完成时 rundown 已重开（RkgEngineRtpmRundownOpen），在途的只读入口持着引用，不能再重开；
  // 下电第 2～4 步失败后的温重启走到这里时 rundown 仍是收掉的，仍然重开。能取到引用即为已开
  if (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0 && ExAcquireRundownProtection(&Eng->Rundown)) {
    ExReleaseRundownProtection(&Eng->Rundown);
  } else {
    ExReInitializeRundownProtection(&Eng->Rundown);
  }
  InterlockedExchange(&Eng->State, RKGPU_ENGINE_READY);
  RkgHwGateRelease(Eng);
  RkgWatchdogStart(Eng);
  RkgEngineWake(Eng, RKG_WAKE_SUBMIT);               // 调度线程复位后按 RESUME 绑回有作业的组
  if (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) {
    // 运行时电源（组件 0 返回 F0）的恢复：步骤与 D0 相同，rundown 已在置 READY 之前重开；RtpmOff 由调用者在上电完成后清
    GpuLog('I', "engine: resumed for the runtime power on (%s -> %s, gen %u): %ld group(s) kept, masks gpu %08x mmu %08x "
           "job %08x", RkgEngineStateName(Old), RkgEngineStateName(Eng->State), Eng->Generation, Eng->PsSuspendedGroups,
           Dev->Irq[RK3588GPU_IRQ_GPU].Info.Mask, Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask,
           Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask);
    return STATUS_SUCCESS;
  }
  GpuLog('I', "engine: resumed (%s -> %s, gen %u): %ld group(s) kept, masks gpu %08x mmu %08x job %08x",
         RkgEngineStateName(Old), RkgEngineStateName(Eng->State), Eng->Generation,
         Eng->PsSuspendedGroups, Dev->Irq[RK3588GPU_IRQ_GPU].Info.Mask, Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask,
         Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask);
  return STATUS_SUCCESS;
}

// ---- ENGINE 属性 IOCTL 的进出 -------------------------------------------------------------------------------------------

// 状态是 READY 但 rundown 已收掉时的拒绝计数。三个入口共用一行日志：引擎、状态名、rundown 的状态原样写出。
// 同一个原因只写第一次，之后只计数。
static volatile LONG RkgEngineRundownRefusals;

_Use_decl_annotations_
VOID
RkgEngineRundownRefused (PRKG_ENGINE Eng, PCSTR Who)
{
  if (InterlockedIncrement(&RkgEngineRundownRefusals) == 1) {
    GpuLog('W', "engine: %s entry refused: state is %s but the rundown is completed; the suspend closed it at "
           "ExWaitForRundownProtectionRelease and only a start or a resume re-opens it, so every entry stays refused "
           "until then (refusal #1, this reason is logged once, later refusals are counted)",
           Who, RkgEngineStateName(Eng->State));
  }
}

// ---- DPC 转发钩子与调度线程事件 -----------------------------------------------------------------------------------------

// 第 0 段 DPC（hw.c GpuEvtDpc）在合并 Seen 之后调：引擎不在 OFF 时把 JOB 的全部位（CSG 位 + GLOBAL）、MMU 的 AS 故障位
// （bit0..15；bit16..31 是 REQ_COMPLETE，不是故障）记进待处理位并唤醒调度线程。返返回 TRUE = 引擎已接收（第 0 段 DPC 不再把
// CSG 位当"stage 0 不该有"报警）。GLB_IDLE 应答仍由第 0 段 DPC 做。DISPATCH_LEVEL。
_Use_decl_annotations_
BOOLEAN
RkgEngineOnIrq (PGPU_DEVICE Dev, ULONG Index, ULONG Bits)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG       Reason = 0;
  KIRQL       Irql;

  if (Eng->State == RKGPU_ENGINE_OFF) {
    return FALSE;
  }
  KeAcquireSpinLock(&Eng->EvtLock, &Irql);
  if (Index == RK3588GPU_IRQ_JOB && Bits != 0) {
    Eng->PendingJob |= Bits;
    Reason = RKG_WAKE_JOB;
  } else if (Index == RK3588GPU_IRQ_MMU && (Bits & MMU_INT_FAULT_MASK) != 0) {
    Eng->PendingMmu |= Bits & MMU_INT_FAULT_MASK;
    Reason = RKG_WAKE_MMU;
  }
  Eng->WakeReasons |= Reason;
  KeReleaseSpinLock(&Eng->EvtLock, Irql);
  if (Reason != 0) {
    KeSetEvent(&Eng->SchedWake, IO_NO_INCREMENT, FALSE);
  }
  return (BOOLEAN)(Reason != 0);
}

_Use_decl_annotations_
VOID
RkgEngineWake (PRKG_ENGINE Eng, ULONG Reasons)
{
  KIRQL Irql;

  KeAcquireSpinLock(&Eng->EvtLock, &Irql);
  Eng->WakeReasons |= Reasons;
  KeReleaseSpinLock(&Eng->EvtLock, Irql);
  KeSetEvent(&Eng->SchedWake, IO_NO_INCREMENT, FALSE);
}

_Use_decl_annotations_
ULONG
RkgEngineTakeEvents (PRKG_ENGINE Eng, PULONG JobBits, PULONG MmuBits)
{
  ULONG Reasons;
  KIRQL Irql;

  KeAcquireSpinLock(&Eng->EvtLock, &Irql);
  Reasons = Eng->WakeReasons;
  *JobBits = Eng->PendingJob;
  *MmuBits = Eng->PendingMmu;
  Eng->WakeReasons = 0;
  Eng->PendingJob = 0;
  Eng->PendingMmu = 0;
  KeReleaseSpinLock(&Eng->EvtLock, Irql);
  return Reasons;
}

// ---- query-remove：WDDM 的 DDI 清单没有对应项，本驱动不实现 ------------------------------------------------------------

// ---- IOCTL：ENGINE_CTL ------------------------------------------------------------------------------------------------

// ENGINE_CTL 的参数拒绝：按原因各一个计数，第一次写 op、字段与取值，之后只计数。
#define RKG_ENGCTL_R_OP       0u   // op 不在 1..5
#define RKG_ENGCTL_R_FLAGS    1u   // flags 不合规（只有 STOP 可带 FORCE，其余必须 0）
#define RKG_ENGCTL_R_REASON   2u   // FAULT_INJECT 的 reason 不在 PING_TIMEOUT..MCU_FAULT
#define RKG_ENGCTL_R_DEFER    3u   // DEFER_FATAL 的 timeout_ms 不在 1..500
#define RKG_ENGCTL_R_STATE    4u   // RESET / FAULT_INJECT / DEFER_FATAL 要求引擎 READY
#define RKG_ENGCTL_R_COUNT    5u
static volatile LONG RkgEngCtlRefusals[RKG_ENGCTL_R_COUNT];

static NTSTATUS
RkgEngCtlRefuse (_In_ ULONG Reason, _In_ NTSTATUS St, _In_ ULONG Op, _In_z_ PCSTR Field, _In_ ULONG Value)
{
  if (InterlockedIncrement(&RkgEngCtlRefusals[Reason]) == 1) {
    GpuLog('W', "engine_ctl op %u refused -> 0x%08x: %s = %lu; later refusals of this reason are only counted", Op, St, Field,
           Value);
  }
  return St;
}

// group.c 的 DEFER_FATAL 设定入口（推迟状态与调度线程的事件收尾同文件；SchedLock 下改）。只在本 TU 用。
NTSTATUS RkgSchedDeferFatalArm(PRKG_ENGINE Eng, ULONG Ms);

// 0xCC0 ENGINE_CTL 的五个子操作，参数校验、引擎状态判定与出参回写只有这一份（escape.c 只转交）：
//   1 START、2 STOP：取 CtlLock 最多等 timeout_ms，取不到返返回 EBUSY；STOP 有渲染文件且没带 FORCE 返返回 EBUSY。
//   3 RESET：只有 READY 引擎可复位；复位流程在调度线程里自己拿 CtlLock，这里不能持着它等，最多等 timeout_ms。
//   4 FAULT_INJECT：只调 RkgResetRequest(reason)——引擎置 Faulted、停报完成，等 VidSch 的 TDR；reason 回显。
//   5 DEFER_FATAL：推迟调度线程读到的下一个 CS 致命错误，最多 timeout_ms（1..500，超范围拒绝、不夹取）。
// 有界等待：op 1～3 的 timeout_ms 为 0 或超过 RKGPU_ESC_ENGINE_CTL_MAX_MS（4 s）一律按 4 s，只在这里钳一次。
// 管理级 + Level 2 与引擎上下文已由 escape.c 的分发层核过。op 3～5 判 READY 时不持锁，与复位流程自己取锁的口径相同。
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
RkgIo_ENGINE_CTL (_Inout_ PRKG_REQ Req, _Inout_ struct rkgpu_engine_ctl *Args)
{
  PGPU_DEVICE   Dev = Req->Dev;
  PRKG_ENGINE   Eng = Req->Eng;
  ULONG         Op = Args->op;
  ULONG         Flags = Args->flags;
  ULONG         Timeout = Args->timeout_ms;
  ULONG         Reason = Args->reason;
  ULONG64       Start = GpuNowUs();
  LARGE_INTEGER LockTimeout;
  NTSTATUS      St;

  Args->engine_state = 0;
  Args->hw_state = 0;
  Args->elapsed_us = 0;
  if (Op < RKGPU_ENGINE_OP_START || Op > RKGPU_ENGINE_OP_DEFER_FATAL) {
    Args->reason = 0;
    return RkgEngCtlRefuse(RKG_ENGCTL_R_OP, STATUS_INVALID_PARAMETER, Op, "op (1..5)", Op);
  }
  if ((Op == RKGPU_ENGINE_OP_STOP) ? ((Flags & ~RKGPU_ENGINE_F_FORCE) != 0) : (Flags != 0)) {
    Args->reason = 0;
    return RkgEngCtlRefuse(RKG_ENGCTL_R_FLAGS, STATUS_INVALID_PARAMETER, Op, "flags (only STOP takes FORCE)", Flags);
  }
  if (Op == RKGPU_ENGINE_OP_FAULT_INJECT && (Reason < RKGPU_RESET_PING_TIMEOUT || Reason > RKGPU_RESET_MCU_FAULT)) {
    return RkgEngCtlRefuse(RKG_ENGCTL_R_REASON, STATUS_INVALID_PARAMETER, Op, "reason (1..6)", Reason);
  }
  if (Op == RKGPU_ENGINE_OP_DEFER_FATAL && (Timeout < RKGPU_ENGINE_DEFER_MS_MIN || Timeout > RKGPU_ENGINE_DEFER_MS_MAX)) {
    Args->reason = 0;
    return RkgEngCtlRefuse(RKG_ENGCTL_R_DEFER, STATUS_INVALID_PARAMETER, Op, "timeout_ms (1..500)", Timeout);
  }
  if (Op <= RKGPU_ENGINE_OP_RESET && (Timeout == 0 || Timeout > RKGPU_ESC_ENGINE_CTL_MAX_MS)) {
    Timeout = RKGPU_ESC_ENGINE_CTL_MAX_MS;
  }
  if (Op >= RKGPU_ENGINE_OP_RESET && Eng->State != RKGPU_ENGINE_READY) {
    if (Op != RKGPU_ENGINE_OP_FAULT_INJECT) {
      Args->reason = 0;
    }
    St = RkgEngCtlRefuse(RKG_ENGCTL_R_STATE, STATUS_INVALID_DEVICE_STATE, Op, "engine state (needs READY)", (ULONG)Eng->State);
    Args->engine_state = (uint32_t)Eng->State;
    Args->hw_state = Dev->HwState;
    return St;
  }
  if (Op != RKGPU_ENGINE_OP_FAULT_INJECT) {
    Args->reason = 0;                                // FAULT_INJECT 回显入参的 reason
  }
  GpuLog('I', "engine_ctl op %u flags %x timeout %u ms begin (engine %s, HwState %s)", Op, Flags, Timeout,
         RkgEngineStateName(Eng->State), GpuStateName(Dev->HwState));
  GpuLogPersist();
  switch (Op) {
  case RKGPU_ENGINE_OP_RESET:
    St = RkgResetManual(Eng, Timeout);
    if (NT_SUCCESS(St)) {
      Args->reason = RKGPU_RESET_MANUAL;
    }
    break;
  case RKGPU_ENGINE_OP_FAULT_INJECT: {
    LONG FaultedBefore = Eng->Faulted;

    GpuLog('W', "engine_ctl: FAULT_INJECT reason %u: engine faulted %ld -> 1, completions stop, waiting for the VidSch TDR",
           Reason, FaultedBefore);
    RkgResetRequest(Eng, Reason);
    // 硬件调度下注入与看门狗判死共用同一条上报规则（只报 ping 超时、只报"没判死 → 已判死"的跳变，
    // 判定是纯函数 RkgHwqInjectReportPlan）。报了 GPU_ENGINE_TIMEOUT 之后系统何时调 ResetHwEngine 由系统决定，
    // WDK 没有写时限。开发板实测：不报时判死到复位等了 29 s（整段没有 GPU_ENGINE_TIMEOUT 行）；报了之后
    // GPU_ENGINE_TIMEOUT 到 ResetHwEngine 一次等了 36.7 s。
    if (RkgHwqInjectReportPlan((Eng->HwSchActive != 0) ? 1u : 0u, (FaultedBefore != 0) ? 1u : 0u,
                               Reason, RKGPU_RESET_PING_TIMEOUT) != 0u) {
      (VOID)RkgHwqReportEngineTimeout(Eng->Dev, "fault inject");
    }
    St = STATUS_SUCCESS;
    break;
  }
  case RKGPU_ENGINE_OP_DEFER_FATAL:
    GpuLog('I', "engine_ctl: DEFER_FATAL armed %u ms: the next CS fatal read by the scheduler thread is held up to %u ms (one "
           "shot)", Timeout, Timeout);
    St = RkgSchedDeferFatalArm(Eng, Timeout);
    break;
  default:
    LockTimeout.QuadPart = -10000LL * Timeout;
    if (!RkgLockAcquireTimeout(&Dev->CtlLock, &LockTimeout)) {
      St = STATUS_DEVICE_BUSY;
      GpuLog('W', "engine_ctl op %u: CtlLock busy for %u ms (another operation or a reset holds it)", Op, Timeout);
      break;
    }
    if (Op == RKGPU_ENGINE_OP_START) {
      St = RkgEngineStartLocked(Eng);
    } else {
      // ENGINE_CTL STOP 不是可恢复冷路径，旧组不置冷丢失标志（与 D3 / 停设备同口径）
      RkgEngineStopLocked(Eng, (Flags & RKGPU_ENGINE_F_FORCE) ? "engine_ctl stop force" : "engine_ctl stop", FALSE);
      St = STATUS_SUCCESS;
    }
    RkgLockRelease(&Dev->CtlLock);
    break;
  }
  Args->engine_state = (uint32_t)Eng->State;
  Args->hw_state = Dev->HwState;
  Args->elapsed_us = GpuNowUs() - Start;
  GpuLog(NT_SUCCESS(St) ? 'I' : 'W', "engine_ctl op %u -> 0x%08x, engine %s, HwState %s (%llu us)", Op, St,
         RkgEngineStateName(Eng->State), GpuStateName(Dev->HwState), Args->elapsed_us);
  GpuLogPersist();
  return St;
}

// ---- IOCTL：DEV_QUERY（panthor_ioctl_dev_query 的分支与返返回值） --------------------------------------------------------

// panthor_query_timestamp_info（flags = 0 的老语义：GPU 时间戳 + 偏移 + 频率）。频率是 GPU 一侧的时基 Dev->GpuCntFrq
// （系统计数器的频率；panthor 报 arch_timer_get_cntfrq()）。它不是 QPC 的频率：虚拟机监控程序下两者不等。
// 读寄存器前取 HwGate 共享：HwGate 的独占者（复位、停引擎、挂起与启动）都在一个调用内持门，等待有界。
static NTSTATUS
RkgQueryTimestamp (PRKG_ENGINE Eng, struct rkgpu_panthor_timestamp_info *Ts)
{
  PGPU_DEVICE Dev = Eng->Dev;
  NTSTATUS    St = STATUS_SUCCESS;

  RkgHwGateShared(Eng);
  if (Eng->State != RKGPU_ENGINE_READY || !Dev->HwOn) {
    St = STATUS_INVALID_DEVICE_STATE;
  } else {
    Ts->timestamp_frequency = Dev->GpuCntFrq;
    Ts->timestamp_offset = GpuRd64(Dev, RKG_GPU_TIMESTAMP_OFFSET);
    Ts->current_timestamp = RkgReadCounter64(Dev, RKG_GPU_TIMESTAMP);
  }
  RkgHwGateRelease(Eng);
  return St;
}

// DEV_QUERY 四类应答共用的缓冲（应答布局见 rk3588gpu_uapi.h，mesa 的 Windows kmod 后端按它解析）
typedef union _RKG_DEV_QUERY_BUF {
  struct rkgpu_panthor_gpu_info               Gpu;
  struct rkgpu_panthor_csif_info              Csif;
  struct rkgpu_panthor_timestamp_info         Ts;
  struct rkgpu_panthor_group_priorities_info  Prio;
} RKG_DEV_QUERY_BUF;

// 各类应答的最小尺寸（panthor_drv.c 的 PANTHOR_UOBJ_MIN_SIZE）：调用者给的输出区小于它时 UreqSetObj 返返回 EINVAL
static ULONG
RkgDevQueryMinSize (ULONG QueryType)
{
  switch (QueryType) {
  case RKGPU_PANTHOR_DEV_QUERY_GPU_INFO:             return RKGPU_GPU_INFO_MIN_SIZE;
  case RKGPU_PANTHOR_DEV_QUERY_CSIF_INFO:            return RKGPU_CSIF_INFO_MIN_SIZE;
  case RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO:       return RKGPU_TIMESTAMP_INFO_MIN_SIZE;
  default:                                           return RKGPU_GROUP_PRIO_INFO_MIN_SIZE;
  }
}

// escape.c 的 RKGPU_ESC_PANTHOR_DEV_QUERY 入口（panthor_ioctl_dev_query 的信封语义）：只做请求内的拷入拷出，应答内容、
// 类型检查与引擎门槛都由 RkgEngineQueryInfo 给出，与 QAI 的 DEV_QUERY 是同一份数据。
// pointer = 0 只回尺寸；否则写 min(size, 结构长) 字节，其余清 0。时间戳类先按 copy_struct_from_user 读入用户结构：
// 用户结构比内核长且多出的字节不为 0 时，panthor 返返回 E2BIG，这里照做。
_Use_decl_annotations_
NTSTATUS
RkgIo_PANTHOR_DEV_QUERY (PRKG_REQ Req, struct rkgpu_panthor_dev_query *Args)
{
  PRKG_ENGINE        Eng = Req->Eng;
  RKG_DEV_QUERY_BUF  Buf;
  ULONG              Need = 0;
  NTSTATUS           St;

  St = RkgEngineQueryInfo(Eng, Args->type, NULL, 0, &Need);
  if (!NT_SUCCESS(St)) {
    return St;                                       // 类型不认识（原因行在 RkgEngineQueryInfo）
  }
  if (Args->pointer == 0) {
    Args->size = Need;
    return STATUS_SUCCESS;
  }
  RtlZeroMemory(&Buf, sizeof(Buf));
  if (Args->type == RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO) {
    St = UreqGetObj(&Req->U, Args->pointer, Args->size, &Buf.Ts, sizeof(Buf.Ts));
    if (!NT_SUCCESS(St)) {
      return St;
    }
  }
  St = RkgEngineQueryInfo(Eng, Args->type, &Buf, sizeof(Buf), &Need);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  return UreqSetObj(&Req->U, Args->pointer, Args->size, RkgDevQueryMinSize(Args->type), &Buf, Need);
}

// ---- IOCTL：VERSION、DEVICE_INFO（任何引擎状态可用） ----------------------------------------------------------------------

#if defined(RKG_MCDM) && RKG_MCDM
#define RKG_VERSION_DESC_FMT  "RK3588 GPU, rk3588gpu.sys (WDDM %s MCDM)"
#else
#define RKG_VERSION_DESC_FMT  "RK3588 GPU, rk3588gpu.sys (WDDM %s)"
#endif

_Use_decl_annotations_
NTSTATUS
RkgIo_VERSION (PRKG_REQ Req, struct rkgpu_version *Args)
{
  PGPU_DEVICE Dev = (Req != NULL) ? Req->Dev : NULL;

  RtlZeroMemory(Args, sizeof(*Args));
  Args->version_major = RKGPU_PANTHOR_MAJOR;         // 报 panthor 1.6
  Args->version_minor = RKGPU_PANTHOR_MINOR;
  Args->version_patchlevel = 0;
  Args->uapi_abi = RKGPU_UAPI_ABI_VERSION;
  // 驱动没有 syncobj：RKGPU_CAP_SYNCOBJ 与 _TIMELINE 两位都不置。历史缓冲三项（类型 10 报 64、格式化、建分配）都实做，
  // 恒置这一位；用户态据它决定建不建带时间标记的命令列表的历史缓冲。
  // 光圈段分配按私有标志报 Cached 也恒成立（建分配那条路不看开关），同时恒置 RKGPU_CAP_BO_CPU_SYNC——按地址的缓存
  // 维护入口 0xE12 也在。两位一起来：只有前一位的包（2026-12 那一版）报出可缓存映射后，用户态没有可用的维护入口，
  // 开发板上整条 Vulkan 线出错。用户态两位都看到才报带 HOST_CACHED 的内存类型。
  Args->caps = RKGPU_CAP_HISTORY_BUFFER | RKGPU_CAP_BO_WB_MMAP | RKGPU_CAP_BO_CPU_SYNC;
  // 3.0 起的两个特性按 StartDevice 查询系统得到的 OsEnabled 置位。StartDevice 之前两位为 0；
  // 2.7 档不查询，恒为 0。没有适配器上下文的请求（防御）同样按 0。
  if (Dev != NULL) {
    if (Dev->CpuEv.OsEnabled != 0) {
      Args->caps |= RKGPU_CAP_KMD_CPU_EVENT;
    }
    if (Dev->Bstor.OsEnabled != 0) {
      Args->caps |= RKGPU_CAP_SHARE_BACKING_STORE;
    }
  }
  (VOID)RtlStringCbCopyA(Args->name, sizeof(Args->name), RKGPU_PANTHOR_NAME);
  (VOID)RtlStringCbCopyA(Args->date, sizeof(Args->date), "20261008");
  (VOID)RtlStringCbPrintfA(Args->desc, sizeof(Args->desc), RKG_VERSION_DESC_FMT, RkgDdiLevelName(RKG_DDI_LEVEL));  // 描述串不带 "(KMDF)"
  (VOID)RtlStringCbCopyA(Args->driver_version, sizeof(Args->driver_version), GPU_DRIVER_VERSION);
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS
RkgIo_DEVICE_INFO (PRKG_REQ Req, struct rkgpu_device_info *Args)
{
  PGPU_DEVICE Dev = Req->Dev;
  PRKG_ENGINE Eng = Req->Eng;

  RtlZeroMemory(Args, sizeof(*Args));
  Args->hw_state = Dev->HwState;
  Args->engine_state = (uint32_t)Eng->State;
  Args->gpu_id = Eng->GpuInfo.gpu_id ? Eng->GpuInfo.gpu_id : Dev->GpuId;
  Args->csg_slots_total = Eng->CsgSlotCount;
  Args->csg_slots_used = (uint32_t)Eng->CsgSlotsUsed;
  Args->user_as_total = RkgPopcount(Eng->GpuInfo.as_present & ~1u);
  Args->user_as_used = (uint32_t)Eng->UserAsUsed;
  Args->render_files = 0;                            // 驱动没有渲染文件对象，字段保留在应答布局里
  Args->groups = (uint32_t)Eng->Groups;
  Args->vms = (uint32_t)Eng->Vms;
  Args->syncobjs = 0;                                // 驱动没有 syncobj，字段保留在应答布局里
  Args->user_mappings = 0;                           // 驱动没有用户映射（用户态显存是 WDDM 分配），字段保留在应答布局里
  Args->bo_count = (uint64_t)Eng->BoCount;
  Args->bo_bytes = (uint64_t)Eng->BoBytes;
  Args->kernel_bo_bytes = (uint64_t)Eng->KernelBoBytes;
  Args->jobs_submitted = (uint64_t)Eng->JobsSubmitted;
  Args->jobs_completed = (uint64_t)Eng->JobsCompleted;
  Args->reset_count = (uint64_t)Eng->ResetCount;
  Args->engine_reset_count = (uint64_t)Eng->EngineResetCount;   // 整卡计数不动，单引擎复位另计
  Args->last_reset_reason = Eng->LastResetReason;
  Args->watchdog_ms = Eng->WatchdogMs;
  Args->job_timeout_ms = Eng->JobTimeoutMs;
  Args->orphan_mappings = 0;
  return STATUS_SUCCESS;
}

// ---- QAI / CalibrateGpuClock 用的两个读数入口 --------------------------------------------------------------------------

// DEV_QUERY 的唯一实现（panthor_ioctl_dev_query 的四类应答：GpuInfo、Csif、时间戳、允许的优先级），QAI 的
// UMDRIVERPRIVATE 与 Escape 的 RkgIo_PANTHOR_DEV_QUERY 都调它。引擎须 READY：持 Eng->Rundown（不等复位）。
// Out == NULL → 只回 *Size（不过门槛）；否则 OutSize < 结构 → STATUS_BUFFER_TOO_SMALL（*Size = 需要的大小）。
static LONG RkgDevQueryBadType;   // 不认识的查询类型（只进日志）

_Use_decl_annotations_
NTSTATUS
RkgEngineQueryInfo (PRKG_ENGINE Eng, ULONG QueryType, PVOID Out, ULONG OutSize, PULONG Size)
{
  struct rkgpu_panthor_timestamp_info         Ts;
  struct rkgpu_panthor_group_priorities_info  Prio;
  const VOID                                 *Src = NULL;
  ULONG                                       Need;
  ULONG                                       Gate;
  ULONG                                       Held;
  ULONG                                       Off;
  LONG                                        State;
  BOOLEAN                                     Waited = FALSE;
  NTSTATUS                                    St = STATUS_SUCCESS;

  *Size = 0;
  switch (QueryType) {
  case RKGPU_PANTHOR_DEV_QUERY_GPU_INFO:             Need = sizeof(Eng->GpuInfo); break;
  case RKGPU_PANTHOR_DEV_QUERY_CSIF_INFO:            Need = sizeof(Eng->Csif);    break;
  case RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO:       Need = sizeof(Ts);           break;
  case RKGPU_PANTHOR_DEV_QUERY_GROUP_PRIORITIES_INFO: Need = sizeof(Prio);        break;
  default:
    // 含主线的 MMU_INFO。拒绝写原因：同一原因只写第一次，之后计数
    if (InterlockedIncrement(&RkgDevQueryBadType) == 1) {
      GpuLog('W', "engine: DEV_QUERY type %lu refused: field type is not GPU_INFO %u, CSIF_INFO %u, TIMESTAMP_INFO %u or "
             "GROUP_PRIORITIES_INFO %u -> STATUS_INVALID_PARAMETER; later occurrences of this reason are only counted",
             QueryType, RKGPU_PANTHOR_DEV_QUERY_GPU_INFO, RKGPU_PANTHOR_DEV_QUERY_CSIF_INFO,
             RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO, RKGPU_PANTHOR_DEV_QUERY_GROUP_PRIORITIES_INFO);
    }
    return STATUS_INVALID_PARAMETER;
  }
  *Size = Need;
  if (Out == NULL) {
    return STATUS_SUCCESS;
  }
  if (OutSize < Need) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  // 与 ENGINE 属性、0xC00 Escape 用同一份放行判定。状态先判：引擎 OFF 或正在停止时 rundown 本来就是收掉的
  // （RkgEngineInit 初始化后立刻收），此时报"挂起收了没重开"是错误的原因。
  // 运行时电源断电期间（RtpmOff 为 1、引擎 SUSPENDED、rundown 已重开）放行：GPU_INFO、CSIF_INFO 与 GROUP_PRIORITIES
  // 只读缓存。TIMESTAMP_INFO 要读寄存器：QAI 与 Escape 两条路都在调用之前取活跃引用（GPU 已返回 F0），断电期间走不到
  // 这里；RkgQueryTimestamp 自己在 HwGate 下再核 READY 与 HwOn，是读寄存器之前的复核
  Held = ExAcquireRundownProtection(&Eng->Rundown) ? 1u : 0u;
  State = Eng->State;
  Off = (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) ? 1u : 0u;
  // 运行时电源切换进行中（引擎 SUSPENDED、RtpmOff 为 1、rundown 已收掉，F0 -> F1 下电或温重启的 6～20 ms 窗口）：
  // 切换工作项持 CtlLock 做完整个下电/上电；这里按 2 s 上限取一次 CtlLock 立即放掉（与 escape.c 的
  // RkgEscEngineEnter 同款），取到即说明切换已结束，再取 rundown 并重判放行。调用方不持任何驱动锁，PASSIVE 安全
  if (RkgGpuRtpmEntryWaitSwitch((uint32_t)State, (Held != 0u) ? 0u : 1u, Off) != 0u) {
    LARGE_INTEGER Timeout;
    BOOLEAN       Locked;

    Timeout.QuadPart = -10000LL * 2000;              // 与 escape.c 的 GPU_QUERY_LOCK_TIMEOUT_MS 相同
    Locked = RkgLockAcquireTimeout(&Eng->Dev->CtlLock, &Timeout);
    if (Locked) {
      RkgLockRelease(&Eng->Dev->CtlLock);
    }
    Waited = TRUE;
    Held = ExAcquireRundownProtection(&Eng->Rundown) ? 1u : 0u;   // 第一次判定时没有取到，这里不用先放
    State = Eng->State;
    Off = (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) ? 1u : 0u;
  }
  Gate = RkgGpuRtpmEntryGate((uint32_t)State, (Held != 0u) ? 0u : 1u, Off);
  if (Gate != RKG_PS_GATE_OK && Gate != RKG_PS_GATE_OK_RTPM_OFF) {
    if (Waited) {
      GpuLog('W', "engine: query entry refused after waiting for the runtime power switch: render engine state %ld "
             "(1 READY, 4 SUSPENDED), RtpmOff %lu, rundown %s", State, Off, (Held != 0u) ? "open" : "closed");
    }
    if (Gate == RKG_PS_GATE_REF_RUNDOWN) {
      RkgEngineRundownRefused(Eng, "query");
    }
    if (Held != 0u) {
      ExReleaseRundownProtection(&Eng->Rundown);
    }
    return STATUS_INVALID_DEVICE_STATE;              // ENODEV：引擎 OFF、正在停止、已挂起，或 rundown 已收掉
  }
  switch (QueryType) {
  case RKGPU_PANTHOR_DEV_QUERY_GPU_INFO:
    Src = &Eng->GpuInfo;
    break;
  case RKGPU_PANTHOR_DEV_QUERY_CSIF_INFO:
    Src = &Eng->Csif;
    break;
  case RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO:
    RtlZeroMemory(&Ts, sizeof(Ts));
    St = RkgQueryTimestamp(Eng, &Ts);
    Src = &Ts;
    break;
  default:
    // GROUP_PRIORITIES：MEDIUM 及以下总允许，REALTIME 仍拒；HIGH 在建组时按特权门放开（group.c 的 RkgGroupCheckParams，
    // 映像名映射不过门）。这里只报 LOW|MEDIUM：mesa 的 Gallium 与 Vulkan 按 allowed_mask 决定向应用开放的优先级，
    // 报 HIGH 会让没过特权门的进程也去请求 HIGH（panthor_query_group_priorities_info）
    RtlZeroMemory(&Prio, sizeof(Prio));
    Prio.allowed_mask = (uint8_t)((1u << RKGPU_PANTHOR_GROUP_PRIORITY_LOW) | (1u << RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM));
    Src = &Prio;
    break;
  }
  if (NT_SUCCESS(St)) {
    RtlCopyMemory(Out, Src, Need);
  }
  ExReleaseRundownProtection(&Eng->Rundown);
  return St;
}

// CalibrateGpuClock（GPU_TIMESTAMP 高-低-高读，RkgReadCounter64 按原样写 panthor；≤ DISPATCH）：该 DDI 可在 DISPATCH 级到达，
// ERESOURCE 不能在这里获取，因此持 Dev->HwRundown（第 0 段 DPC 读写寄存器时的同款保护）
_Use_decl_annotations_
NTSTATUS
RkgEngineReadTimestamp (PRKG_ENGINE Eng, PULONG64 GpuTicks)
{
  PGPU_DEVICE Dev = Eng->Dev;

  *GpuTicks = 0;
  if (!ExAcquireRundownProtection(&Dev->HwRundown)) {
    return STATUS_DEVICE_NOT_READY;                  // 没上电 / 正在拆除
  }
  if (Dev->HwOn) {
    *GpuTicks = RkgReadCounter64(Dev, RKG_GPU_TIMESTAMP);
  }
  ExReleaseRundownProtection(&Dev->HwRundown);
  return (*GpuTicks != 0) ? STATUS_SUCCESS : STATUS_DEVICE_NOT_READY;
}
