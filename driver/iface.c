// iface.c：CSF 全局接口——共享段控制区校验、全局初始化（CFG 请求并等 ack）、req/ack 读改写、GLB_IDLE 应答、GLB_HALT、PING、门铃寄存器。
// 文档：KMD-FW-BOOT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 对照的 Linux panthor：panthor_fw.c panthor_fw_init_ifaces() / panthor_fw_init_global_iface() / panthor_fw_wait_acks() /
// panthor_fw_ping_work() / panthor_fw_halt_mcu()，panthor_sched.c 的 GLB_IDLE 处理（GPL-2.0 or MIT，按 MIT 按原样写；
// Copyright 2023 Collabora ltd.）。
// 共享段是非缓存/写合并映射：req 的读改写持 ReqLock（自旋锁），不用原子指令（panthor_fw.h 注释：WC 映射上 cmpxchg 会 SError）；
// 只做 4 字节对齐的 volatile 读写；写完 input、写门铃寄存器前屏障。
// 文件末尾是看门狗用的 GpuIfacePing（声明在 reset.h，照 panthor_fw.c panthor_fw_ping_work()）。
#include "rk3588gpu.h"
#include "reset.h"
#include "rk3588gpu_wddm.h"                          // Escape 0x815 的出参与样本布局的判定函数

static LONG GpuGlbIdleAcks;                          // 只带 GLB_IDLE 的固件事件次数（GpuIfaceGlbEvents 日志限频的累计数）

_Use_decl_annotations_
VOID
GpuRingDoorbell (PGPU_DEVICE Dev, ULONG Id)
{
  GpuBarrier();                                      // input 写完再写门铃寄存器
  GpuWr(Dev, CSF_DOORBELL(Id), 1);                   // panthor_fw_ring_doorbell()
}

_Use_decl_annotations_
VOID
GpuIfaceStop (PGPU_DEVICE Dev)
{
  KIRQL Irql;

  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  Dev->Fw.IfaceReady = FALSE;                        // 之后 DPC 不再访问共享段
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
}

_Use_decl_annotations_
NTSTATUS
GpuIfaceInit (PGPU_DEVICE Dev, RK3588GPU_FW_START_OUT *Out)
{
  CSF_GLB_SUMMARY *G = &Dev->Fw.Glb;
  const char      *Err = "ok";
  int              Rc;
  KIRQL            Irql;

  if (Dev->Fw.Shared == NULL) {
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  KeMemoryBarrier();                                 // 读完寄存器再读 GPU 写的共享内存
  Rc = CsfGlbCheck((const volatile CSF_U32 *)Dev->Fw.Shared, Dev->Fw.SharedSize, CSF_MCU_SHARED_VA, G, &Err);
  Out->GlbVersion    = G->Version;
  Out->GlbFeatures   = G->Features;
  Out->GlbInputVa    = G->InputVa;
  Out->GlbOutputVa   = G->OutputVa;
  Out->GroupNum      = G->GroupNum;
  Out->GroupStride   = G->GroupStride;
  Out->PerfcntSize   = G->PerfcntSize;
  Out->InstrFeatures = G->InstrFeatures;
  Dev->GlbVersion    = G->Version;

  // panthor_fw_init_ifaces() 的打印
  GpuLog('I', "glb: CSF FW using interface v%u.%u.%u, Features %#x Instrumentation features %#x",
         G->Version >> 24, (G->Version >> 16) & 0xFF, G->Version & 0xFFFF, G->Features, G->InstrFeatures);
  GpuLog('I', "glb: input_va %08x output_va %08x group_num %u stride %#x perfcnt_size %#x; CSG0 features %#x suspend %#x "
         "protm_suspend %#x stream_num %u stride %#x; CS0 features %#x",
         G->InputVa, G->OutputVa, G->GroupNum, G->GroupStride, G->PerfcntSize, G->CsgFeatures, G->SuspendSize,
         G->ProtmSuspendSize, G->StreamNum, G->StreamStride, G->CsFeatures);
  if (G->Version == 0) {
    GpuLog('E', "glb: Firmware version is 0. Firmware may have failed to boot");
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  if (Rc != CSF_OK) {
    GpuLog('E', "glb: control area rejected: %s (CSG %d, CS %d)", Err, (int)G->BadGroup, (int)G->BadStream);
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  if (G->Version != CSF_IFACE_VERSION_EXPECTED) {    // 必须是 0x01050000
    GpuLog('E', "glb: interface version %08x, expected %08x", G->Version, CSF_IFACE_VERSION_EXPECTED);
    return STATUS_DEVICE_HARDWARE_ERROR;
  }

  Dev->Fw.GlbIn  = (volatile CSF_GLB_INPUT *)((volatile UCHAR *)Dev->Fw.Shared + G->InputOffset);
  Dev->Fw.GlbOut = (volatile CSF_GLB_OUTPUT *)((volatile UCHAR *)Dev->Fw.Shared + G->OutputOffset);
  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  Dev->Fw.IfaceReady = TRUE;
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
  return STATUS_SUCCESS;
}

// 固件事件：GLB_IDLE 置位就把 ack 的 bit26 抄回 req（panthor_sched.c sched_process_idle_event_locked()，不写门铃寄存器）。
// 性能计数器打开时，PERFCNT_THRESHOLD 与 PERFCNT_OVERFLOW 两个事件同样抄回（kbase csf/mali_kbase_csf.c 的
// process_prfcnt_interrupts）。不抄回时 req 与 ack 一直不同，之后每次调用都会把它们当成新事件写日志。
// DPC（DISPATCH）和轮询循环（PASSIVE）都调。收到 GLB_IDLE 时记一次闲（负载统计见 gpuload.h）。
_Use_decl_annotations_
VOID
GpuIfaceGlbEvents (PGPU_DEVICE Dev)
{
  KIRQL   Irql;
  ULONG   Req = 0;
  ULONG   Ack = 0;
  ULONG   Evts = 0;
  ULONG   Handled;

  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  if (Dev->Fw.IfaceReady) {
    KeMemoryBarrier();
    Req = Dev->Fw.GlbIn->Req;
    Ack = Dev->Fw.GlbOut->Ack;
    Evts = (Req ^ Ack) & CSF_GLB_EVT_MASK;
    Handled = Evts & (CSF_GLB_IDLE | (Dev->Fw.HwcActive ? CSF_GLB_PERFCNT_EVTS : 0u));
    if (Handled != 0) {
      Dev->Fw.GlbIn->Req = CsfUpdateReqs(Req, Ack, Handled);
    }
  }
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
  if ((Evts & CSF_GLB_IDLE) != 0) {
    GpuLoadSet(Dev, FALSE);                          // 全部任务组空闲 = 闲（GpuLoadLock；这里不写日志）
  }
  if (Evts == CSF_GLB_IDLE) {
    // 只有 GLB_IDLE：按提交频率出现，首次与每 1024 次一行，行尾 idle ack #n 是累计数，见 rk3588gpu.h 的 GpuLogSampled
    LONG n = InterlockedIncrement(&GpuGlbIdleAcks);

    if (GpuLogSampled(n, 1)) {
      GpuLog('D', "glb: events %08x (req %08x ack %08x), GLB_IDLE acked (idle ack #%ld)", Evts, Req, Ack, n);
    }
  } else if (Evts != 0) {
    // 带别的位的固件事件照常每次写，不计入 GpuGlbIdleAcks
    GpuLog('D', "glb: events %08x (req %08x ack %08x)%s", Evts, Req, Ack, (Evts & CSF_GLB_IDLE) ? ", GLB_IDLE acked" : "");
  }
}

// GLB_HALT（v < 4.1 用 level 位 bit0；panthor_fw_halt_mcu()）
_Use_decl_annotations_
VOID
GpuIfaceRequestHalt (PGPU_DEVICE Dev)
{
  KIRQL Irql;
  ULONG Req = 0;
  BOOLEAN Ok = FALSE;

  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  if (Dev->Fw.IfaceReady) {
    Req = CsfUpdateReqs(Dev->Fw.GlbIn->Req, CSF_GLB_HALT, CSF_GLB_HALT);
    Dev->Fw.GlbIn->Req = Req;
    Ok = TRUE;
  }
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
  if (Ok) {
    GpuLog('I', "glb: GLB_HALT requested (req %08x)", Req);
    GpuRingDoorbell(Dev, CSF_GLB_DOORBELL_ID);
  }
}

// 等 (ack & Mask) == (req & Mask)（panthor_fw_wait_acks()）：先忙等约 10 µs，再按模式等；轮询模式顺手应答 GLB_IDLE、
// 清 JOB RAWSTAT bit31。*ByIrq = 期间 JOB 中断（GLOBAL_IF）被 ISR 收到过。
static NTSTATUS
GpuIfaceWaitAck (PGPU_DEVICE Dev, ULONG Mask, ULONG TimeoutMs, PULONG ByIrq, PULONG AckOut)
{
  BOOLEAN       IrqMode = Dev->IrqConnected && (Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask & JOB_INT_GLOBAL_IF) != 0;
  ULONG64       Start = GpuNowUs();
  ULONG64       El;
  LARGE_INTEGER OneMs;
  ULONG         Req;
  ULONG         Ack;

  OneMs.QuadPart = -10000;
  *ByIrq = 0;
  for (;;) {
    KeMemoryBarrier();
    Req = Dev->Fw.GlbIn->Req;
    Ack = Dev->Fw.GlbOut->Ack;
    *AckOut = Ack;
    if (((Req ^ Ack) & Mask) == 0) {
      *ByIrq = (IrqMode && (GpuSeen(Dev, RK3588GPU_IRQ_JOB) & JOB_INT_GLOBAL_IF) != 0) ? 1 : 0;
      return STATUS_SUCCESS;
    }
    if (!IrqMode) {
      GpuIfaceGlbEvents(Dev);
      if (GpuRd(Dev, JOB_INT_BASE + INT_RAWSTAT) & JOB_INT_GLOBAL_IF) {
        GpuWr(Dev, JOB_INT_BASE + INT_CLEAR, JOB_INT_GLOBAL_IF);
      }
    }
    El = GpuNowUs() - Start;
    if (El >= (ULONG64)TimeoutMs * 1000) {
      break;
    }
    if (El < 10) {
      KeStallExecutionProcessor(1);
    } else if (IrqMode) {
      (VOID)KeWaitForSingleObject(&Dev->IrqEvent, Executive, KernelMode, FALSE, &OneMs);
    } else if (El < 2000) {
      KeStallExecutionProcessor(10);
    } else {
      GpuSleepMs(1);
    }
  }
  KeMemoryBarrier();                                 // 最后再查一次
  Req = Dev->Fw.GlbIn->Req;
  Ack = Dev->Fw.GlbOut->Ack;
  *AckOut = Ack;
  return (((Req ^ Ack) & Mask) == 0) ? STATUS_SUCCESS : STATUS_IO_TIMEOUT;
}

// panthor_fw_init_global_iface() 另加一步：等 CFG 请求被 ack（100 ms）
_Use_decl_annotations_
NTSTATUS
GpuIfaceGlobalInit (PGPU_DEVICE Dev, BOOLEAN Poll)
{
  volatile CSF_GLB_INPUT  *In = Dev->Fw.GlbIn;
  volatile ULONG          *In32 = (volatile ULONG *)Dev->Fw.GlbIn;
  ULONG64                  Freq = Dev->GpuCntFrq;     // GPU 一侧的时基：两个定时器与 GPU_TIMESTAMP 计数器共用
  KIRQL                    Irql;
  ULONG                    Req;
  ULONG                    Ack;
  ULONG                    ByIrq;
  NTSTATUS                 St;

  UNREFERENCED_PARAMETER(Poll);

  // core_en_mask = shader_present（u64 在 0x18：拆成两个 32 位写，不依赖 8 字节对齐）
  In32[CSF_OFFSETOF(CSF_GLB_INPUT, CoreEnMask) / 4]     = (ULONG)Dev->ShaderPresent;
  In32[CSF_OFFSETOF(CSF_GLB_INPUT, CoreEnMask) / 4 + 1] = (ULONG)(Dev->ShaderPresent >> 32);
  In->PoweroffTimer = CsfConvTimeout(CSF_PWROFF_HYSTERESIS_US, Freq);    // 24 MHz 时 0xEB
  In->ProgressTimer = CSF_PROGRESS_TIMER_VALUE;                          // 0x271000
  In->IdleTimer     = CsfConvTimeout(CSF_IDLE_HYSTERESIS_US, Freq);      // 24 MHz 时 0x13
  In->AckIrqMask    = CSF_GLB_ACK_IRQ_MASK;                              // 0x0400050E（v < 4.1 不加 GLB_STATE_MASK）

  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  Ack = Dev->Fw.GlbOut->Ack;
  Req = CsfUpdateReqs(In->Req, CSF_GLB_IDLE_EN | CSF_GLB_COUNTER_EN, CSF_GLB_IDLE_EN | CSF_GLB_COUNTER_EN);
  Req = CsfToggleReqs(Req, Ack, CSF_GLB_CFG_MASK);
  In->Req = Req;
  KeReleaseSpinLock(&Dev->ReqLock, Irql);

  GpuLog('I', "glb: init core_en_mask %016llx poweroff_timer %#x progress_timer %#x idle_timer %#x ack_irq_mask %#x "
         "req %08x ack %08x (cntfrq %llu)", Dev->ShaderPresent, In->PoweroffTimer, In->ProgressTimer, In->IdleTimer,
         In->AckIrqMask, Req, Ack, Freq);
  GpuLogPersist();
  GpuArmWait(Dev, RK3588GPU_IRQ_JOB, JOB_INT_GLOBAL_IF);
  GpuRingDoorbell(Dev, CSF_GLB_DOORBELL_ID);

  St = GpuIfaceWaitAck(Dev, CSF_GLB_CFG_MASK, GPU_TIMEOUT_CFG_ACK_MS, &ByIrq, &Ack);
  GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "glb: CFG request %s: req %08x ack %08x (by %s)", NT_SUCCESS(St) ? "acked" : "NOT acked",
         Dev->Fw.GlbIn->Req, Ack, ByIrq ? "irq" : "poll");
  if (!NT_SUCCESS(St)) {
    GpuDumpState(Dev, "cfg ack timeout");
  }
  if (NT_SUCCESS(St) && Dev->HwCounters == 1u) {
    GpuHwcEnable(Dev);                               // 失败只写日志，计数器保持关闭，启动仍然
  }
  return St;
}

// 一次 GLB_PING（panthor_fw_ping_work 的一次 ping）：布置 GLOBAL_IF 的等待 → ReqLock 内 panthor_fw_toggle_reqs(glb_iface,
// req, ack, GLB_PING) → 写全局门铃寄存器 → panthor_fw_glb_wait_acks(GLB_PING)。诊断操作 GpuOpPing 与看门狗 GpuIfacePing 共用；
// 中断屏蔽由调用者定。全局接口没就绪 → STATUS_INVALID_DEVICE_STATE（没有翻位、没有写门铃寄存器）。
static NTSTATUS
GpuIfacePingOnce (PGPU_DEVICE Dev, ULONG TimeoutMs, PULONG ReqBefore, PULONG ReqAfter, PULONG AckOut, PULONG ByIrq,
                  PULONG64 ElapsedUs)
{
  KIRQL    Irql;
  ULONG    Req = 0;
  ULONG    Ack = 0;
  BOOLEAN  Ready;
  ULONG64  Start;
  NTSTATUS St;

  *ReqBefore = 0;
  *ReqAfter = 0;
  *AckOut = 0;
  *ByIrq = 0;
  *ElapsedUs = 0;
  GpuArmWait(Dev, RK3588GPU_IRQ_JOB, JOB_INT_GLOBAL_IF);
  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  Ready = Dev->Fw.IfaceReady;
  if (Ready) {
    Ack = Dev->Fw.GlbOut->Ack;
    Req = Dev->Fw.GlbIn->Req;
    *ReqBefore = Req;
    Req = CsfToggleReqs(Req, Ack, CSF_GLB_PING);
    Dev->Fw.GlbIn->Req = Req;
    *ReqAfter = Req;
  }
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
  if (!Ready) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Start = GpuNowUs();
  GpuRingDoorbell(Dev, CSF_GLB_DOORBELL_ID);
  St = GpuIfaceWaitAck(Dev, CSF_GLB_PING, TimeoutMs, ByIrq, &Ack);
  *AckOut = Ack;
  *ElapsedUs = GpuNowUs() - Start;
  return St;
}

_Use_decl_annotations_
VOID
GpuOpPing (PGPU_DEVICE Dev, const RK3588GPU_PING_IN *In, RK3588GPU_PING_OUT *Out)
{
  ULONG    Timeout = In->TimeoutMs ? In->TimeoutMs : GPU_TIMEOUT_PING_MS;
  BOOLEAN  Poll = (In->Flags & RK3588GPU_F_POLL) ? TRUE : FALSE;
  ULONG    ReqBefore = 0;
  ULONG    ReqAfter = 0;
  ULONG    Ack = 0;
  ULONG    ByIrq = 0;
  ULONG64  Us = 0;
  NTSTATUS St;

  if (Dev->HwState != RK3588GPU_HW_FW_RUNNING || !Dev->Fw.IfaceReady) {
    Out->Result.Status = STATUS_INVALID_DEVICE_STATE;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  if ((In->Flags & ~RK3588GPU_F_POLL) != 0 || Timeout > 10000) {
    Out->Result.Status = STATUS_INVALID_PARAMETER;
    Out->Result.Step = RK3588GPU_STEP_STATE;
    return;
  }
  // F_POLL 时 JOB 屏蔽为 0；否则打开（panthor_fw_start 后 JOB 屏蔽一直是 ~0）
  GpuSetMask(Dev, RK3588GPU_IRQ_JOB, Poll ? 0 : JOB_INT_ALL);
  // 出参字段是共享头的 uint32_t，与 ULONG 等宽但类型不同：经局部变量取回，不转换指针类型
  St = GpuIfacePingOnce(Dev, Timeout, &ReqBefore, &ReqAfter, &Ack, &ByIrq, &Us);
  Out->ReqBefore = ReqBefore;
  Out->ReqAfter = ReqAfter;
  Out->Ack = Ack;
  Out->ByIrq = ByIrq;
  GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "ping: req %08x -> %08x, ack %08x, %s after %llu us (by %s)", Out->ReqBefore,
         Out->ReqAfter, Out->Ack, NT_SUCCESS(St) ? "acked" : "TIMEOUT", Us, ByIrq ? "irq" : "poll");
  if (!NT_SUCCESS(St)) {
    GpuDumpState(Dev, "ping timeout");
    Out->Result.Status = (St == STATUS_INVALID_DEVICE_STATE) ? St : STATUS_IO_TIMEOUT;
    Out->Result.Step = (St == STATUS_INVALID_DEVICE_STATE) ? RK3588GPU_STEP_STATE : RK3588GPU_STEP_PING;
  }
}

// ---- 渲染引擎看门狗（声明在 reset.h） -----------------------------------------------------------------------------------

// panthor_fw_ping_work() 的一次 ping（GpuIfacePingOnce）。与 GpuOpPing 的差别：不改 JOB 屏蔽（引擎态常开 ~0，中断等待），
// 不填输出结构；每次一行 'D' 日志，超时 'E' + 现场。调用者持 HwGate 共享。
_Use_decl_annotations_
NTSTATUS
GpuIfacePing (PGPU_DEVICE Dev, ULONG TimeoutMs)
{
  ULONG    Req0 = 0;
  ULONG    Req = 0;
  ULONG    Ack = 0;
  ULONG    ByIrq = 0;
  ULONG64  Us = 0;
  NTSTATUS St;

  St = GpuIfacePingOnce(Dev, TimeoutMs, &Req0, &Req, &Ack, &ByIrq, &Us);
  if (St == STATUS_INVALID_DEVICE_STATE) {
    return St;
  }
  GpuLog(NT_SUCCESS(St) ? 'D' : 'E', "watchdog: ping req %08x ack %08x %s after %llu us (by %s)", Req, Ack,
         NT_SUCCESS(St) ? "acked" : "TIMEOUT", Us, ByIrq ? "irq" : "poll");
  if (!NT_SUCCESS(St)) {
    GpuDumpState(Dev, "watchdog ping timeout");
  }
  return St;
}

// ---- Mali 硬件性能计数器（文档：KMD-DIAG-HWC） -----------------------------------------------------------------------
// 固件的性能计数器接口：主机在全局 input 里写环形缓冲的地址与样本数、四类块的使能掩码，再置 GLB_REQ 的 PERFCNT_EN。
// 之后每翻一次 PERFCNT_SAMPLE，固件把一个样本写进环里 perfcnt_insert 所指的位置，再把 perfcnt_insert 加 1。主机读完样本，
// 把 perfcnt_extract 写成 perfcnt_insert 的值，交还这些位置。做法同 Arm kbase 的
// hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c（dump_enable、dump_request、get_indexes、set_extract_index）。
// 本节的函数只在 Dev->HwCounters 为 1 时被调用；开关为 0 时不分配、不写全局接口、不写日志。

// 环形缓冲在 AS0 里的虚拟地址：4 GiB。固件各段都在 4 GiB 以下，MCU 窗口是 [0x04200000, 0x08000000)，两者都不占这里。
// kbase 把环形缓冲放在同一地址（KBASE_HWC_CSF_RING_BUFFER_VA_START = 1 << 32），并要求 2 KiB 对齐。
#define GPU_HWC_RING_GVA    0x100000000ull
#define GPU_HWC_RING_BYTES  0x40000u                 // 256 KiB：本板 6400 字节的样本可放 32 个

C_ASSERT(RKGPU_HWC_R_COUNT <= RTL_NUMBER_OF_FIELD(GPU_DEVICE, HwcRefusals));
C_ASSERT((GPU_HWC_RING_GVA & 0x7FFull) == 0 && (GPU_HWC_RING_BYTES % PAGE_SIZE) == 0);

// 固件装载时调用：调用者持 CtlLock，AS0 还没有启用，所以新写的页表项不需要 AS 的 LOCK 与 UNLOCK。
// 页从池里分（已清零），随池与页表一起回收，没有单独的释放。返回失败时计数器保持关闭，装载仍然。
_Use_decl_annotations_
NTSTATUS
GpuHwcMapRing (PGPU_DEVICE Dev)
{
  CSF_U64  Attr = McuPtAttr(0, 1, 0);                // 可写、不可执行、GPU 侧不缓存；kbase 映射时同为 GPU_WR | GPU_NX | NON_CACHEABLE
  PUCHAR   Va;
  ULONG64  Pa;
  NTSTATUS St;
  int      Rc;

  St = GpuPoolAllocPages(Dev, GPU_HWC_RING_BYTES / PAGE_SIZE, "hwc-ring", MAXULONG, &Va, &Pa);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "hwc: ring buffer not allocated (0x%x bytes; pool used 0x%x of 0x%x): counters stay off", GPU_HWC_RING_BYTES,
           Dev->Pool.Used, Dev->Pool.Size);
    return St;
  }
  Rc = McuPtMap(&Dev->Mmu.Pt, GPU_HWC_RING_GVA, Pa, GPU_HWC_RING_BYTES, Attr);
  if (Rc != MCUPT_OK) {
    GpuLog('E', "hwc: ring buffer not mapped into AS0: va %016llx pa %016llx size 0x%x attr %016llx rc %d: counters stay off",
           GPU_HWC_RING_GVA, Pa, GPU_HWC_RING_BYTES, Attr, Rc);
    return (Rc == MCUPT_E_NOMEM) ? STATUS_INSUFFICIENT_RESOURCES : STATUS_INVALID_PARAMETER;
  }
  Dev->Fw.HwcRing = (volatile ULONG *)Va;
  Dev->Fw.HwcRingPa = Pa;
  Dev->Fw.HwcRingBytes = GPU_HWC_RING_BYTES;
  GpuLog('I', "hwc: ring buffer gva %016llx pa %016llx size 0x%x attr %016llx (HwCounters 1)", GPU_HWC_RING_GVA, Pa,
         GPU_HWC_RING_BYTES, Attr);
  return STATUS_SUCCESS;
}

// 全局初始化的 CFG 应答之后调用：每次固件启动（开机、复位后、回到 D0）都重配一遍，因为重拷段会把全局 input 恢复成镜像里的
// 初始值。先核对样本布局，不符就不写全局接口。打开失败时撤回请求并写日志，启动仍然。
_Use_decl_annotations_
VOID
GpuHwcEnable (PGPU_DEVICE Dev)
{
  volatile CSF_GLB_INPUT *In = Dev->Fw.GlbIn;
  volatile ULONG         *In32 = (volatile ULONG *)Dev->Fw.GlbIn;
  rkgpu_hwc_layout        L;
  ULONG                   Size = Dev->Fw.Glb.PerfcntSize;
  ULONG                   MemFeatures = GpuRd(Dev, GPU_MEM_FEATURES);
  ULONG                   L2 = ((MemFeatures >> 8) & 0xFu) + 1u;   // L2 切片数 = MEM_FEATURES[11:8] + 1
  ULONG                   Groups = Dev->Fw.Glb.GroupNum;
  ULONG                   CsgSelect = (Groups < 32u) ? ((1u << Groups) - 1u) : 0xFFFFFFFFu;
  ULONG                   Rc;
  ULONG                   Count;
  ULONG                   Mask;
  ULONG                   Req;
  ULONG                   Ack;
  ULONG                   ByIrq = 0;
  ULONG                   Insert;
  ULONG64                 Start;
  KIRQL                   Irql;
  NTSTATUS                St;

  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  Dev->Fw.HwcActive = FALSE;
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
  if (Dev->Fw.HwcRing == NULL) {
    GpuLog('E', "hwc: counters not enabled: no ring buffer in AS0 (see the hwc: line written at firmware load)");
    return;
  }
  Rc = RkgpuHwcLayout(CSF_PRFCNT_SIZE_HW(Size), CSF_PRFCNT_SIZE_FW(Size), Dev->ShaderPresent, L2, &L);
  Count = RkgpuHwcRingCount(Dev->Fw.HwcRingBytes, L.sample_bytes, RKGPU_HWC_RING_MAX);
  if (Rc != RKGPU_HWC_L_OK || Count == 0u) {
    GpuLog('E', "hwc: counters not enabled: layout check %u: perfcnt_size %#x = hardware %u bytes (%u blocks) + firmware %u "
           "bytes; expected 1 front-end + 1 tiler + %u L2 (MEM_FEATURES %#x) + %u shader blocks (shader_present %016llx) = %u "
           "blocks; ring 0x%x bytes holds %u samples", Rc, Size, L.sample_bytes, L.block_count, CSF_PRFCNT_SIZE_FW(Size), L2,
           MemFeatures, L.shader_count, Dev->ShaderPresent, L.expected_blocks, Dev->Fw.HwcRingBytes, Count);
    return;
  }

  // 四类硬件块的 64 个值全部打开。固件块与 CSG 块按 kbase 的缺省写：使能掩码 3（块头与前 4 个值）、选中全部 CSG；
  // perfcnt_size 的固件部分为 0 时样本里没有这两类块。
  Mask = RkgpuHwcPhysMask(~0ull, 0ull);
  In->PerfcntAs = 0;                                 // AS0：MCU 的地址空间，环形缓冲映射在这里
  In32[CSF_OFFSETOF(CSF_GLB_INPUT, PerfcntBase) / 4]     = (ULONG)(GPU_HWC_RING_GVA & 0xFFFFFFFFull);
  In32[CSF_OFFSETOF(CSF_GLB_INPUT, PerfcntBase) / 4 + 1] = (ULONG)(GPU_HWC_RING_GVA >> 32);
  In->PerfcntExtract = 0;
  In->PerfcntCsfEnable = Mask;
  In->PerfcntShaderEnable = Mask;
  In->PerfcntMmuL2Enable = Mask;
  In->PerfcntTilerEnable = Mask;
  In->PerfcntFwEnable = 3u;
  In->PerfcntCsgEnable = 3u;
  In->PerfcntCsgSelect = CsgSelect;
  In->PerfcntConfig = CSF_PRFCNT_CONFIG(Count, 0u);  // 计数器组 0（主组）

  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  Ack = Dev->Fw.GlbOut->Ack;
  Req = CsfUpdateReqs(Dev->Fw.GlbIn->Req, CSF_GLB_PERFCNT_EN, CSF_GLB_PERFCNT_EN);
  Dev->Fw.GlbIn->Req = Req;
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
  GpuLog('I', "hwc: enable: ring gva %016llx, %u samples x %u bytes, config %#x, block enable %#x, csg_select %#x, L2 %u, "
         "req %08x ack %08x", GPU_HWC_RING_GVA, Count, L.sample_bytes, In->PerfcntConfig, Mask, CsgSelect, L2, Req, Ack);
  GpuLogPersist();                                   // 第一次请求打开计数器：固件若停止响应，这一行已在日志文件里
  GpuArmWait(Dev, RK3588GPU_IRQ_JOB, JOB_INT_GLOBAL_IF);
  Start = GpuNowUs();
  GpuRingDoorbell(Dev, CSF_GLB_DOORBELL_ID);
  St = GpuIfaceWaitAck(Dev, CSF_GLB_PERFCNT_EN, GPU_TIMEOUT_CFG_ACK_MS, &ByIrq, &Ack);
  KeMemoryBarrier();
  Insert = Dev->Fw.GlbOut->PerfcntInsert;
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "hwc: counters not enabled: GLB_REQ.PERFCNT_EN not acked within %u ms: req %08x ack %08x perfcnt_status %#x "
           "perfcnt_insert %u; request withdrawn", GPU_TIMEOUT_CFG_ACK_MS, Req, Ack, Dev->Fw.GlbOut->PerfcntStatus, Insert);
    // EN 是 level 位：清掉后固件不会在之后某个时刻按这份配置开始写环
    KeAcquireSpinLock(&Dev->ReqLock, &Irql);
    Dev->Fw.GlbIn->Req = CsfUpdateReqs(Dev->Fw.GlbIn->Req, 0u, CSF_GLB_PERFCNT_EN);
    KeReleaseSpinLock(&Dev->ReqLock, Irql);
    GpuRingDoorbell(Dev, CSF_GLB_DOORBELL_ID);
    return;
  }
  In->PerfcntExtract = Insert;                       // 从空环开始：此前的位置不属于这份配置
  Dev->Fw.HwcRingCount = Count;
  Dev->Fw.HwcSampleBytes = L.sample_bytes;
  Dev->Fw.HwcL2Slices = L2;
  Dev->Fw.HwcEnableMask = Mask;
  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  Dev->Fw.HwcActive = TRUE;
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
  GpuLog('I', "hwc: enabled after %llu us (by %s): ack %08x perfcnt_status %#x perfcnt_insert %u", GpuNowUs() - Start,
         ByIrq ? "irq" : "poll", Ack, Dev->Fw.GlbOut->PerfcntStatus, Insert);
}

_Use_decl_annotations_
VOID
GpuHwcRefuse (PGPU_DEVICE Dev, ULONG Reason, NTSTATUS St, ULONG Value, rkgpu_esc_hwc_out *Out)
{
  LONG N = 0;

  if (Reason < RTL_NUMBER_OF(Dev->HwcRefusals)) {
    N = InterlockedIncrement(&Dev->HwcRefusals[Reason]);
  }
  Out->result = (int32_t)St;
  Out->reason = Reason;
  Out->refusals = (uint32_t)N;
  if (N != 1) {
    return;                                          // 同一原因只在第一次写日志，之后只计数（出参 refusals 带次数）
  }
  switch (Reason) {
  case RKGPU_HWC_R_SWITCH_OFF:
    GpuLog('W', "escape HWC_SAMPLE refused: HwCounters %u (service key Parameters\\HwCounters; 1 = enable the hardware "
           "counters, then restart the GPU device); this reason is logged once, later refusals are counted", Value);
    break;
  case RKGPU_HWC_R_BAD_ARGS:
    GpuLog('W', "escape HWC_SAMPLE refused: rkgpu_esc_hwc_in.flags %#x (must be 0); logged once, later refusals are counted",
           Value);
    break;
  case RKGPU_HWC_R_BUSY:
    GpuLog('W', "escape HWC_SAMPLE refused: CtlLock not acquired within %u ms (bring-up, reset or power transition in "
           "progress); logged once, later refusals are counted", Value);
    break;
  case RKGPU_HWC_R_NOT_READY:
    GpuLog('W', "escape HWC_SAMPLE refused: HwOn %u, HwState %s, IfaceReady %u (needs FW_RUNNING with the global interface "
           "ready); logged once, later refusals are counted", Dev->HwOn, GpuStateName(Dev->HwState), Dev->Fw.IfaceReady);
    break;
  case RKGPU_HWC_R_NOT_ACTIVE:
    GpuLog('W', "escape HWC_SAMPLE refused: HwCounters 1 but the counters are off: HwcActive %u, ring %p, GLB_ACK %08x "
           "(PERFCNT_EN is bit 5); the reason is in the hwc: lines of the last firmware start; logged once, later refusals "
           "are counted", Dev->Fw.HwcActive, Dev->Fw.HwcRing, Value);
    break;
  case RKGPU_HWC_R_TIMEOUT:
    GpuLog('E', "escape HWC_SAMPLE: GLB_REQ.PERFCNT_SAMPLE not acked within %u ms: req %08x ack %08x perfcnt_extract %u "
           "perfcnt_insert %u -> %u perfcnt_status %#x; logged once, later timeouts are counted", Value, Out->glb_req,
           Out->glb_ack, Out->extract, Out->insert_before, Out->insert_after, Out->perfcnt_status);
    break;
  default:
    break;
  }
}

// 0x815 的执行体。调用者持 CtlLock（与启动、复位、电源切换互斥）与 HwGate 共享（与 TDR 互斥）。
// 采样请求与看门狗的 PING 都改 GLB_REQ，读改写持 ReqLock；两者的位不同，互不影响。
_Use_decl_annotations_
ULONG
GpuHwcSample (PGPU_DEVICE Dev, ULONG TimeoutMs, rkgpu_esc_hwc_out *Out, PUCHAR Samples, ULONG Cap)
{
  ULONG    Bytes = Dev->Fw.HwcSampleBytes;
  ULONG    Count = Dev->Fw.HwcRingCount;
  ULONG    Words = Bytes / 4u;
  ULONG    Blocks = Bytes / RKGPU_HWC_BLOCK_BYTES;
  ULONG    Req;
  ULONG    Ack;
  ULONG    Extract = 0;
  ULONG    InsertBefore = 0;
  ULONG    Insert;
  uint32_t First;
  uint32_t Dropped;
  ULONG    N;
  ULONG    Clear;
  ULONG    i;
  ULONG    w;
  ULONG    ByIrq = 0;
  BOOLEAN  Active;
  BOOLEAN  Pending = FALSE;
  ULONG64  Start;
  KIRQL    Irql;
  NTSTATUS St;

  Out->perfcnt_size = Dev->Fw.Glb.PerfcntSize;
  Out->sample_bytes = Bytes;
  Out->ring_count = Count;
  Out->l2_slices = Dev->Fw.HwcL2Slices;
  Out->enable_mask = Dev->Fw.HwcEnableMask;
  Out->shader_present = Dev->ShaderPresent;
  Out->ring_gva = (Dev->Fw.HwcRing != NULL) ? GPU_HWC_RING_GVA : 0;
  if (!Dev->HwOn || Dev->HwState != RK3588GPU_HW_FW_RUNNING || !Dev->Fw.IfaceReady) {
    GpuHwcRefuse(Dev, RKGPU_HWC_R_NOT_READY, STATUS_DEVICE_NOT_READY, 0, Out);
    return 0;
  }

  // Out 在 Escape 缓冲区里，可分页：持自旋锁（DISPATCH 级）时只写局部变量，放锁后再写 Out
  KeAcquireSpinLock(&Dev->ReqLock, &Irql);
  KeMemoryBarrier();
  Req = Dev->Fw.GlbIn->Req;
  Ack = Dev->Fw.GlbOut->Ack;
  Active = (BOOLEAN)(Dev->Fw.HwcActive && (Ack & CSF_GLB_PERFCNT_EN) != 0 && Count != 0u && Bytes != 0u);
  if (Active) {
    Extract = Dev->Fw.GlbIn->PerfcntExtract;
    InsertBefore = Dev->Fw.GlbOut->PerfcntInsert;
    // 上一次请求超时后仍未应答时，req 与 ack 的这一位不同：不再翻转（再翻一次就与 ack 相同，会被当成已完成），继续等它
    Pending = (BOOLEAN)(((Req ^ Ack) & CSF_GLB_PERFCNT_SAMPLE) != 0);
    if (!Pending) {
      Dev->Fw.GlbIn->Req = CsfToggleReqs(Req, Ack, CSF_GLB_PERFCNT_SAMPLE);
    }
  }
  KeReleaseSpinLock(&Dev->ReqLock, Irql);
  Out->insert_before = InsertBefore;
  Out->extract = Extract;
  if (!Active) {
    GpuHwcRefuse(Dev, RKGPU_HWC_R_NOT_ACTIVE, STATUS_INVALID_DEVICE_STATE, Ack, Out);
    return 0;
  }

  Start = GpuNowUs();
  GpuRingDoorbell(Dev, CSF_GLB_DOORBELL_ID);
  St = GpuIfaceWaitAck(Dev, CSF_GLB_PERFCNT_SAMPLE, TimeoutMs, &ByIrq, &Ack);
  KeMemoryBarrier();                                 // 读固件写的 insert 与环形缓冲之前
  Insert = Dev->Fw.GlbOut->PerfcntInsert;
  Out->wait_us = (ULONG)(GpuNowUs() - Start);
  Out->glb_req = Dev->Fw.GlbIn->Req;
  Out->glb_ack = Ack;
  Out->insert_after = Insert;
  Out->perfcnt_status = Dev->Fw.GlbOut->PerfcntStatus;
  if (!NT_SUCCESS(St)) {
    GpuHwcRefuse(Dev, RKGPU_HWC_R_TIMEOUT, STATUS_IO_TIMEOUT, TimeoutMs, Out);
    return 0;
  }

  // 环与出参都只做 4 字节对齐的访问：环在池里，CPU 侧是写合并或不缓存映射
  N = RkgpuHwcRingPlan(Extract, Insert, Count, Cap / Bytes, &First, &Dropped);
  for (i = 0; i < N; i++) {
    const volatile ULONG *Src = Dev->Fw.HwcRing + (SIZE_T)((First + i) & (Count - 1u)) * Words;
    PULONG                Dst = (PULONG)(Samples + (SIZE_T)i * Bytes);

    for (w = 0; w < Words; w++) {
      Dst[w] = Src[w];
    }
  }
  // 清掉已取走位置上各块的使能掩码，再交还这些位置（kbase 的 kbasep_hwcnt_backend_csf_accumulate_samples 同样处理）。
  // 当固件某一圈没有写某块（核下电）时，这一块的掩码保持 0，下一圈不会把上一圈的旧数据当成新样本。
  Clear = Insert - Extract;
  if (Clear > Count) {
    Clear = Count;
  }
  for (i = 0; i < Clear; i++) {
    volatile ULONG *S = Dev->Fw.HwcRing + (SIZE_T)((Insert - Clear + i) & (Count - 1u)) * Words;

    for (w = 0; w < Blocks; w++) {
      S[w * RKGPU_HWC_BLOCK_VALUES + RKGPU_HWC_HDR_ENABLE] = 0;
    }
  }
  GpuBarrier();                                      // 掩码清零先于交还位置：固件看到新的 extract 时环里已是清过的块
  Dev->Fw.GlbIn->PerfcntExtract = Insert;

  Out->result = 0;
  Out->reason = RKGPU_HWC_R_OK;
  Out->refusals = 0;
  Out->sample_count = N;
  Out->dropped = Dropped;
  GpuLog('D', "hwc: sample: extract %u, insert %u -> %u, %u copied, %u dropped, ack after %u us (by %s)%s", Extract,
         Out->insert_before, Insert, N, Dropped, Out->wait_us, ByIrq ? "irq" : "poll",
         Pending ? ", the previous request was still pending" : "");
  return N * Bytes;
}
