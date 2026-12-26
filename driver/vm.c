// vm.c：每进程 VM 的 AS 簿记（AS1～7 分配/LRU/启用/关闭、根表 PA）、AS 区域刷新（LOCK → UNLOCK）、内核对象映射原语
//       （进程的内核对象预留区 + KMD 叶表，或 MCU 内核窗口）、延迟放页、页错误、VM_GET_STATE、只读走 GPU 页表
//       （0xE02 与视频页错误读回共用）。
// 文档：KMD-MEM-VM、KMD-DIAG-DESC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 来源：下列函数的流程、检查顺序与返回值按原样写 Linux panthor（drivers/gpu/drm/panthor，SPDX GPL-2.0 or MIT，按 MIT 使用）：
//   * panthor_mmu.c：wait_ready / as_send_cmd_and_wait、panthor_mmu_as_enable / as_disable、panthor_vm_release_as_locked、
//     panthor_vm_active / panthor_vm_idle、panthor_vm_lock_region / unlock_region、panthor_vm_alloc_va（≥ 2 MiB 用 2 MiB 对齐）、
//     panthor_mmu_irq_handler、panthor_mmu_pre_reset / post_reset（全部 AS 的收回与延迟放页的位置）
//       Copyright 2019 Linaro, Ltd, Rob Herring <robh@kernel.org>
//       Copyright 2023 Collabora ltd.
//       Copyright 2025 ARM Limited. All rights reserved.
//   * panthor_drv.c：panthor_ioctl_vm_get_state
//       Copyright 2018 Marty E. Plummer <hanetzer@startmail.com>
//       Copyright 2019 Linaro, Ltd., Rob Herring <robh@kernel.org>
//       Copyright 2019 Collabora ltd.
//   * AS_COMMAND_LOCK/UNLOCK 的编码取自 panthor_mmu_regs.h（SPDX GPL-2.0 or MIT，Copyright 2026 ARM Limited）。
// AS0 描述符、页描述符属性模板（McuPtAttr）与 AS_LOCKADDR 区域计算（McuPtLockRegion）在 mcupt.c，区间分配器在 vamap.c。
//
// 进程页表与用户 VA 归 VidMm（经 paging.c 的分页引擎写），本文件没有自己的页表。VM 随 RKG_PROCESS 建/毁
// （RkgVmCreateForProcess / RkgVmProcessDestroy，paging.c 的 CreateProcess、ddi.c 的 DestroyProcess 调）。内核对象预留区的 VA 分配器
// 归所属进程（RKG_PROCESS.ResvVaAlloc），由 ProcessLock 保护，KMD 叶表 PTE 的写同在 ProcessLock 下；AsId/ActiveCnt/RootPa 归 AsLock。
//
// 锁：HwGate(L2, 共享) → ProcessLock / McuWinLock(L4) → AsLock(L6) → FlushLock(L7)；延迟链 Eng->KmapDeferred 归 AsLock。
//   * 写 GPU 寄存器的路径一律经 RkgVmHwEnter 取 HwGate 共享并得到一个判定（vmgate.h）：可写硬件 / GPU 已停（只改簿记、
//     可以当场放页）/ GPU 可能仍在运行（只改簿记、页挂延迟链，RkgVmReleaseAllAs 收回全部 AS 之后再放）。AS 的收回
//     （引擎停止 / 复位⑤）都在 HwGate 独占下做，所以持共享时"Vm->AsId > 0"就说明这个 AS 在硬件上是活的。
//     原因行与计数在 RkgVmHwNote 里按"调用点 × 判定"各写一次。
//   * 改 PTE → dsb → LOCK → UNLOCK（UNLOCK 前清缓存）在同一次持 AsLock 里做完（先写后刷），所以 AS 关闭时不会遇到
//     "还锁着的区域"。KMD 叶表与内核 BO 页都是 WC，写后不需 DC 清理。
//   * RkgVmActive 不拿 HwGate（调用者可能持 SchedLock，L2 不能在 L5 之内拿）：调用者必须已持 HwGate（共享或独占）。
//   * RkgVmMapKernel/UnmapKernel/RkgVmPut（可能最后一个引用）/RkgVmProcessDestroy/RkgVmSetRoot/RkgVmFlushRange 自己经
//     RkgVmHwEnter 拿 HwGate 共享（SetRoot/FlushRange/DropAs 只在该 VM 占着 AS 时拿）：调用者不得持 SchedLock、ProcessLock、
//     AsLock（复位线程持 HwGate 独占时再拿共享是允许的递归）。RkgVmFlushRange 由分页执行路径在 Dev->PagingLock（L1.5）下调。
#include "wddmif.h"                                 // render.h、AS 助手的导出原型、RKG_DIAG 计数写入口
#include "mcupt.h"
#include "vamap.h"
#include "vmgate.h"                                 // 能否写硬件、能否当场放页的判定（主机单测同一份）
#include "pfscene.h"                                // 映射变更表与查表（主机单测同一份）
#include "pg_hooks.h"                               // 排复位经 Dev->PgHooks->ResetRequest（不点名调用 reset.c）
#include "vmfault.h"                                // 页错误的分段入口（处置次序在 group.c 的 RkgSchedHandleMmuFaults）

C_ASSERT(RKG_VMHW_ENG_OFF == RKGPU_ENGINE_OFF && RKG_VMHW_ENG_READY == RKGPU_ENGINE_READY &&
         RKG_VMHW_ENG_RESETTING == RKGPU_ENGINE_RESETTING && RKG_VMHW_ENG_LOST == RKGPU_ENGINE_LOST &&
         RKG_VMHW_ENG_SUSPENDED == RKGPU_ENGINE_SUSPENDED);

#define RKG_AS_COMMAND_LOCK        2u              // panthor_mmu_regs.h（regs.h 第 1 段不动，那里只有 NOP/UPDATE）
#define RKG_AS_COMMAND_UNLOCK      3u
#define RKG_SZ_2M                  0x200000ull
#define RKG_MCU_WIN_BASE           0x04200000ull   // MCU 内核窗口 [0x04200000, 0x08000000)
#define RKG_MCU_WIN_LIMIT          0x08000000ull

// ---- 私有对象 -------------------------------------------------------------------------------------------------------

// RKG_VM 的 vm.c 私有外壳：RKG_VM 必须是第一个成员（RKG_VM * 与 RKG_VM_X * 互转）。
typedef struct _RKG_VM_X {
  RKG_VM          Vm;
  BOOLEAN         AsFaulted;     // AsLock：AS 因页错误被关成 UNMAPPED、槽仍归本 VM（panthor as.faulty_mask 的这一位）
  BOOLEAN         AsOffDestroyed;// AsLock：进程已销毁而组仍在槽上，AS 已关成 UNMAPPED、槽仍归本 VM 到最后一个引用。
                                 // 与 AsFaulted 一样表示"硬件 AS 已关"，但 RkgVmActive 不会重新启用它（Destroyed 先拒绝）
  // 映射变更表（叶级 UPDATE_PAGE_TABLE 的执行记录，页错误时按出错地址查）。HistLock 是只保护这张表的自旋锁：写方是分页
  // 执行（PASSIVE，持 PagingLock 或在 BuildPagingBuffer 线程），读方是 RkgVmFaultDiag（group.c 的 RkgSchedHandleMmuFaults
  // 在放掉 AsLock 与 HwGate 之后调，持 VM 引用时读）。持 HistLock 时不取别的锁、不写日志：读方在锁下只拷出要用的
  // 两三条，放锁之后写行。
  // 随 VM 一起清零分配、一起释放。
  KSPIN_LOCK      HistLock;
  RKG_PFS_HIST    Hist;
  // 解除映射表（HistLock）：同一条记录只收解除，覆盖得比 Hist 久，页错误归属行的"最近一次解除"查这张（pfscene.h）。
  RKG_PFS_UNMAPS  Unmaps;
} RKG_VM_X;

// 一条内核映射（进程预留区或 MCU 窗口）
typedef struct _RKG_KMAP {
  VA_NODE         Node;          // 在 RKG_PROCESS.ResvVaAlloc / Eng->McuWinAlloc 的树里：Start = GPU VA，Size = 长度
  RKG_BO         *Bo;            // 引用：解映射且 TLB 失效之后才放
  ULONG           Flags;         // RKG_KBO_*
  BOOLEAN         Mcu;           // TRUE = MCU 内核窗口（AS0）的映射：AS0 启用、MCU 在运行时 TLB 可能仍引用这些页
  // 延迟放页（Eng->KmapDeferred，AsLock）：TLB 没有失效时整条挂链，RkgVmReleaseAllAs 收回全部 AS 之后再放
  struct _RKG_KMAP *DeferNext;
} RKG_KMAP;

// RkgVmHwEnter 的结果：判定输入的快照（写原因行用）、判定、是否已调过 RkgVmHwEnter（持 HwGate 共享，RkgVmHwExit 放）
typedef struct _RKG_VMHW_CTX {
  RKG_VMHW_IN     In;
  ULONG           Hw;            // RKG_VMHW_*
  BOOLEAN         Gate;          // 已持 HwGate 共享；有的调用点只在需要写硬件时才调 RkgVmHwEnter，RkgVmHwExit 按它放
} RKG_VMHW_CTX;

// RkgVmHwNote 的调用点（原因行与计数按它分）
#define RKG_VMOP_DROP_AS       0u
#define RKG_VMOP_DESTROY       1u
#define RKG_VMOP_SET_ROOT      2u
#define RKG_VMOP_FLUSH         3u
#define RKG_VMOP_MAP_MCU       4u
#define RKG_VMOP_MAP_RESV      5u
#define RKG_VMOP_UNMAP_MCU     6u
#define RKG_VMOP_UNMAP_RESV    7u
#define RKG_VMOP_COUNT         8u

static const char *const RkgVmOpName[RKG_VMOP_COUNT] = {
  "drop AS", "process destroy with groups on CSG slots", "set root", "flush range", "map into the MCU window",
  "map into the kernel reservation", "unmap from the MCU window", "unmap from the kernel reservation",
};

// 每个调用点 × 判定（HALTED、STALE）的次数：第一次写原因行，之后只计数
static volatile LONG RkgVmHwSeen[RKG_VMOP_COUNT][3];

// ---- 小工具 ---------------------------------------------------------------------------------------------------------

// 排复位一律经 Dev->PgHooks->ResetRequest（reset.c 的 RkgResetRequest；IRQL 不高于 DISPATCH，可持任何锁）。

// 硬件失联（BROKEN）之后不访问寄存器。调用者持 HwGate。
static BOOLEAN
RkgVmHwOk (PRKG_ENGINE Eng)
{
  return (BOOLEAN)(Eng->Dev->HwOn && Eng->Dev->HwState != RK3588GPU_HW_BROKEN);
}

static BOOLEAN
RkgVmEngineRunning (PRKG_ENGINE Eng)
{
  LONG S = Eng->State;

  return (BOOLEAN)(S == RKGPU_ENGINE_READY || S == RKGPU_ENGINE_RESETTING);
}

static BOOLEAN
RkgVmTryGet (RKG_VM *Vm)
{
  LONG R = Vm->Ref;

  while (R > 0) {
    LONG Old = InterlockedCompareExchange(&Vm->Ref, R + 1, R);
    if (Old == R) {
      return TRUE;
    }
    R = Old;
  }
  return FALSE;                                      // 正在释放（引用已归零、还没摘下 AS）
}

// 硬件 AS 已关（页错误关掉，或进程销毁时关掉），槽仍归本 VM：不再发 AS 命令、不再刷 TLB。持 AsLock。
static BOOLEAN
RkgVmAsOff (const RKG_VM_X *X)
{
  return (BOOLEAN)(X->AsFaulted || X->AsOffDestroyed);
}

// ---- 硬件访问的统一入口（vmgate.h；panthor 的 drm_dev_enter + pre_reset / post_reset 的对应物） ----------------------

// 读判定输入并判定。Mcu = TRUE：对象是 AS0（MCU 窗口），另看 AS0 是否已启用。读一次即可：持门时引擎状态只在独占下改。
static VOID
RkgVmHwEval (PRKG_ENGINE Eng, BOOLEAN Mcu, RKG_VMHW_CTX *C)
{
  PGPU_DEVICE Dev = Eng->Dev;

  C->In.TdrActive = (Eng->Tdr.Active != 0) ? 1u : 0u;
  C->In.TdrStage = Eng->Tdr.Stage;
  C->In.TdrFailed = Eng->Tdr.Failed ? 1u : 0u;
  C->In.EngineState = (uint32_t)Eng->State;
  C->In.HwOn = Dev->HwOn ? 1u : 0u;
  C->In.HwBroken = (Dev->HwState == RK3588GPU_HW_BROKEN) ? 1u : 0u;
  C->In.AsEnabled = Mcu ? (Dev->Mmu.As0Enabled ? 1u : 0u) : 1u;
  C->Hw = RkgVmHwDecide(&C->In);
}

// 取 HwGate 共享并判定。独占者（复位、停引擎、挂起与启动）都在一个调用内持门，等待有界；持独占的复位线程再取共享是
// 允许的递归。调用者不得持 SchedLock、ProcessLock、McuWinLock、AsLock。
static VOID
RkgVmHwEnter (PRKG_ENGINE Eng, BOOLEAN Mcu, RKG_VMHW_CTX *C)
{
  RkgHwGateShared(Eng);
  C->Gate = TRUE;
  RkgVmHwEval(Eng, Mcu, C);
}

static VOID
RkgVmHwExit (PRKG_ENGINE Eng, RKG_VMHW_CTX *C)
{
  if (C->Gate) {
    RkgHwGateRelease(Eng);
    C->Gate = FALSE;
  }
}

// 一个调用点因判定不是"可写硬件"而只改了簿记：同一调用点、同一判定只在第一次写原因行（对象、判定与全部输入、
// 做了什么），之后只计数。
static VOID
RkgVmHwNote (ULONG Op, const RKG_VMHW_CTX *C, ULONG VmId, LONG As, ULONG64 Va, ULONG64 Size, PCSTR Action)
{
  LONG N = InterlockedIncrement(&RkgVmHwSeen[Op][C->Hw % 3u]);

  if (N == 1) {
    GpuLog('W', "vm: %s (vm %u, AS%ld, va %llx size %llx) without hardware access: %s (Tdr.Active %u stage %u failed %u, "
           "engine %u, hw on %u broken %u, AS enabled %u); %s; later occurrences of this reason are only counted",
           RkgVmOpName[Op], VmId, As, Va, Size, RkgVmHwName(C->Hw), C->In.TdrActive, C->In.TdrStage, C->In.TdrFailed,
           C->In.EngineState, C->In.HwOn, C->In.HwBroken, C->In.AsEnabled, Action);
  }
}

// TLB 没有失效：映射整条挂到延迟链，页留到 RkgVmReleaseAllAs 收回全部 AS 之后再放（panthor 在 LOCK 失败时同样不拆
// 映射、不放页）。不持别的锁也可调（只拿 AsLock）。
static VOID
RkgVmKmapDefer (PRKG_ENGINE Eng, RKG_KMAP *K)
{
  ULONG N;

  RkgLockAcquire(&Eng->AsLock);
  K->DeferNext = (RKG_KMAP *)Eng->KmapDeferred;
  Eng->KmapDeferred = K;
  N = ++Eng->KmapDeferredCount;
  RkgLockRelease(&Eng->AsLock);
  GpuLog((N <= 8u) ? 'I' : 'D', "vm: kernel mapping va=%016llx size=%llx: TLB not invalidated, pages deferred until the reset / engine stop "
         "releases all address spaces (%lu deferred now)", K->Node.Start, K->Node.Size, N);
}

// ---- AS 寄存器（panthor_mmu.c；持 AsLock，调用者持 HwGate 且硬件可用） --------------------------------------------------

C_ASSERT(RKG_MW_TIMEOUT_US == GPU_TIMEOUT_AS_US);
C_ASSERT(RKG_MW_CMD_UPDATE == AS_COMMAND_UPDATE && RKG_MW_CMD_LOCK == RKG_AS_COMMAND_LOCK &&
         RKG_MW_CMD_UNLOCK == RKG_AS_COMMAND_UNLOCK);

// mmuwait.h 的读等回调：GpuPoll32 每 10 µs 读一次 AS_STATUS，等 AS_ACTIVE 清零；前后各取一次时刻算这次等了多久
static uint32_t
RkgAsPollCb (void *Ctx, uint32_t As, uint32_t TimeoutUs, uint32_t *Status, uint32_t *WaitedUs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Ctx;
  ULONG64     T0 = GpuNowUs();
  ULONG       Last = 0;
  NTSTATUS    St = GpuPoll32(Dev, AS_STATUS(As), AS_STATUS_AS_ACTIVE, 0, TimeoutUs, &Last);
  ULONG64     Dt = GpuNowUs() - T0;

  *Status = Last;
  *WaitedUs = (Dt > MAXULONG) ? MAXULONG : (uint32_t)Dt;
  return NT_SUCCESS(St) ? 0u : 1u;
}

// mmuwait.h 的写命令回调
static void
RkgAsWriteCb (void *Ctx, uint32_t As, uint32_t Cmd)
{
  GpuWr((PGPU_DEVICE)Ctx, AS_COMMAND(As), Cmd);
}

// as_send_cmd_and_wait（:556）+ wait_ready（:536）：等 AS_ACTIVE 清零 → 写命令 → 再等，每次最多 100 ms。步骤与判定在
// mmuwait.h：一次超时就把 MMU 标记为无响应、只请求一次复位，之后的 AS 命令直接返回 RKG_ST_MMU_SKIPPED，不等待也不写
// 寄存器，直到 AS 全部重建时清标记（复位⑤的 RkgVmReleaseAllAs，或 GPU 软复位成功之后的 GpuGpuReset）。
// 超时返回 STATUS_DEVICE_HARDWARE_ERROR。AS0（MCU）与用户 AS 都走这一份：panthor 的 MCU VM 同样经 as_send_cmd_and_wait。
// 等待状态在 Dev->MmuWait，引擎不存在或不在运行时也能用；RkgResetRequest 只在引擎 READY / RESETTING 时起作用，
// bringup 与拆除阶段的超时由调用者按返回码进 BROKEN。
_Use_decl_annotations_
NTSTATUS
GpuDevAsSendCmd (PGPU_DEVICE Dev, ULONG As, ULONG Cmd)
{
  RKG_MMU_WAIT *W = &Dev->MmuWait;
  PRKG_ENGINE   Eng = Dev->Eng;
  RKG_MW_EVENT  Ev;

  switch (RkgMmuCmdRun(W, As, Cmd, RkgAsPollCb, RkgAsWriteCb, Dev, &Ev)) {
  case RKG_MW_OK:
    if (Ev.SlowLog) {
      GpuLog('W', "vm: AS%u %s: AS_ACTIVE took %u us to clear (longest so far; limit %u us; slow-wait line %u of %u)", As,
             RkgMmuCmdName(Cmd), Ev.SlowUs, RKG_MW_TIMEOUT_US, W->SlowLogged, RKG_MW_SLOW_LOG_MAX);
    }
    return STATUS_SUCCESS;
  case RKG_MW_TIMEOUT:
    GpuLog('E', "vm: AS%u AS_ACTIVE bit stuck %s %s (AS_STATUS %08x after %u us; HwState %s, engine %ld, faulted %ld reason %u): "
           "the MMU is marked unresponsive and one reset is requested; later AS commands are skipped until the address "
           "spaces are rebuilt", As, Ev.After ? "after" : "before", RkgMmuCmdName(Cmd), Ev.Status, Ev.WaitedUs,
           GpuStateName(Dev->HwState), (Eng != NULL) ? Eng->State : -1L, (Eng != NULL) ? Eng->Faulted : 0L,
           (Eng != NULL) ? Eng->FaultReason : 0u);
    if (Eng != NULL) {
      Dev->PgHooks->ResetRequest(Eng, RKGPU_RESET_AS_TIMEOUT);
    }
    return STATUS_DEVICE_HARDWARE_ERROR;             // EIO
  default:
    if (Ev.FirstSkip) {
      GpuLog('W', "vm: AS%u %s skipped: the MMU has been unresponsive since AS%u got stuck %s %s (AS_STATUS %08x); nothing is "
             "written until the address spaces are rebuilt; later skipped AS commands are only counted", As,
             RkgMmuCmdName(Cmd), W->StuckAs, W->StuckAfter ? "after" : "before", RkgMmuCmdName(W->StuckCmd), W->StuckStatus);
    }
    return RKG_ST_MMU_SKIPPED;
  }
}

// 用户 AS 的入口（调用者持 HwGate 与 AsLock）。导出，原型在 wddmif.h
_Use_decl_annotations_
NTSTATUS
RkgAsSendCmd (PRKG_ENGINE Eng, ULONG As, ULONG Cmd)
{
  return GpuDevAsSendCmd(Eng->Dev, As, Cmd);
}

// MMU 中断屏蔽里该 AS 的故障位（panthor_mmu_irq_enable_events / disable_events）
static VOID
RkgMmuIrqSet (PRKG_ENGINE Eng, ULONG As, BOOLEAN On)
{
  PGPU_DEVICE Dev = Eng->Dev;
  ULONG       M = Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask;

  M = On ? (M | (1u << As)) : (M & ~(1u << As));
  GpuSetMask(Dev, RK3588GPU_IRQ_MMU, M);
}

// 清缓存的设备级实现（GpuDevFlushCaches、GpuDevFlushCachesLocked）在 hw.c

// 引擎运行时的清缓存：超时请求一次复位（panthor_gpu_flush_caches 超时调 panthor_device_schedule_reset）。
// 调用者持 HwGate、硬件可用。
_Use_decl_annotations_
NTSTATUS
RkgFlushCaches (PRKG_ENGINE Eng)
{
  NTSTATUS St = GpuDevFlushCaches(Eng->Dev, "vm");

  if (!NT_SUCCESS(St)) {
    Eng->Dev->PgHooks->ResetRequest(Eng, RKGPU_RESET_FLUSH_TIMEOUT);
  }
  return St;
}

// panthor_mmu_as_enable（:608）的寄存器部分：页表写完之后的屏障 → TRANSTAB/MEMATTR/TRANSCFG → UPDATE。
// AS0 与用户 AS 共用；中断屏蔽由调用者处理（AS0 的屏蔽在固件启动时统一设置）。
_Use_decl_annotations_
NTSTATUS
GpuDevAsProgram (PGPU_DEVICE Dev, ULONG As, ULONG64 Transtab, ULONG64 Memattr, ULONG64 Transcfg)
{
  GpuBarrier();                                      // 页表写完之后、AS 命令之前
  GpuWr64(Dev, AS_TRANSTAB(As), Transtab);
  GpuWr64(Dev, AS_MEMATTR(As), Memattr);
  GpuWr64(Dev, AS_TRANSCFG(As), Transcfg);
  return GpuDevAsSendCmd(Dev, As, AS_COMMAND_UPDATE);
}

// panthor_mmu_as_enable（:608）：开该 AS 的故障中断位 → TRANSTAB/MEMATTR/TRANSCFG → UPDATE。
// 启用前清掉该 AS 可能残留的故障位（panthor_vm_active :802-810 对 faulty 槽的做法；对非 faulty 槽是空操作）。
// Transtab = Vm->RootPa（SetRootPageTable 给的 VidMm 根表）；MEMATTR 与 TRANSCFG 与 AS0 相同。
_Use_decl_annotations_
NTSTATUS
RkgAsEnable (PRKG_ENGINE Eng, ULONG As, ULONG64 Transtab)
{
  GpuWr(Eng->Dev, MMU_INT_BASE + INT_CLEAR, 1u << As);
  RkgMmuIrqSet(Eng, As, TRUE);
  return GpuDevAsProgram(Eng->Dev, As, Transtab, MCUPT_MEMATTR, MCUPT_TRANSCFG);
}

// RkgAsDisable 的调用原因：日志里的名字与级别。正常负载下频繁发生的（换出槽、VM 正常释放）写 'D'，其余写 'I'。
#define RKG_ASOFF_WHY_PAGE_FAULT     0u
#define RKG_ASOFF_WHY_RECYCLE        1u
#define RKG_ASOFF_WHY_ENGINE_STOP    2u
#define RKG_ASOFF_WHY_SUSPEND        3u
#define RKG_ASOFF_WHY_RELEASED       4u
#define RKG_ASOFF_WHY_DESTROY        5u
#define RKG_ASOFF_WHY_COUNT          6u

static const struct {
  PCSTR Name;
  CHAR  Lvl;
} RkgAsOffWhy[RKG_ASOFF_WHY_COUNT] = {
  { "page fault", 'I' }, { "slot recycle", 'D' }, { "engine stop", 'I' }, { "engine suspend", 'I' },
  { "address space released", 'D' }, { "process destroyed with groups on slots", 'I' },
};

// mmuwait.h RkgMmuAsDisableRun 的回调上下文：两步各自的状态（RkgAsDisable 据此返回），清缓存超时行的 Who 串。
typedef struct _RKG_ASOFF_CTX {
  PRKG_ENGINE Eng;
  ULONG       Why;           // RKG_ASOFF_WHY_*
  NTSTATUS    UnmapSt;
  NTSTATUS    FlushSt;
  CHAR        Who[80];       // "vm: AS<n> disable (<why>)"：GpuDevFlushCaches 只把它用在超时的 'E' 行
} RKG_ASOFF_CTX;

static void
RkgAsOffIrqCb (void *Ctx, uint32_t As)
{
  RkgMmuIrqSet(((RKG_ASOFF_CTX *)Ctx)->Eng, As, FALSE);
}

// TRANSTAB = 0、MEMATTR = 0、TRANSCFG = UNMAPPED → UPDATE 并等完成。超时与跳过的原因行、复位请求在 GpuDevAsSendCmd 里。
static uint32_t
RkgAsOffUnmapCb (void *Ctx, uint32_t As)
{
  RKG_ASOFF_CTX *C = (RKG_ASOFF_CTX *)Ctx;
  PCSTR          Why = RkgAsOffWhy[C->Why].Name;

  C->UnmapSt = GpuDevAsProgram(C->Eng->Dev, As, 0, 0, MCUPT_TRANSCFG_UNMAPPED);
  if (!NT_SUCCESS(C->UnmapSt)) {
    GpuLog('E', "vm: AS%u -> UNMAPPED FAILED (%s, status 0x%08x): cache flush skipped", As, Why, C->UnmapSt);
    return 1u;
  }
  GpuLog(RkgAsOffWhy[C->Why].Lvl, "vm: AS%u -> UNMAPPED done (%s)", As, Why);
  return 0u;
}

// 清缓存：同 RkgFlushCaches（超时请求一次复位），只是超时行的 Who 带上 AS 号与原因。
static uint32_t
RkgAsOffFlushCb (void *Ctx, uint32_t As)
{
  RKG_ASOFF_CTX *C = (RKG_ASOFF_CTX *)Ctx;

  C->FlushSt = GpuDevFlushCaches(C->Eng->Dev, C->Who);
  if (!NT_SUCCESS(C->FlushSt)) {
    C->Eng->Dev->PgHooks->ResetRequest(C->Eng, RKGPU_RESET_FLUSH_TIMEOUT);
    return 1u;
  }
  GpuLog(RkgAsOffWhy[C->Why].Lvl, "vm: AS%u disable: flush caches (GPU_CMD %08x) done (%s)", As, GPU_FLUSH_CLEAN_INV,
         RkgAsOffWhy[C->Why].Name);
  return 0u;
}

// panthor_mmu_as_disable（Linux 主线 panthor_mmu.c:619-653）：关中断位 →
// 0/0/UNMAPPED + UPDATE 并等完成 → 清缓存（L2/LSC clean+inv、其他 inv）。
// 次序与失败判定在 mmuwait.h 的 RkgMmuAsDisableRun：UPDATE(UNMAPPED) 生效之后不再有页表遍历把这个 VM 的数据拉进缓存，
// 这时清缓存写回的才是全部脏行，之后 VidMm 回收页表与页时 L2 不会再把脏行写回已交还的内存。
// 返回：成功 STATUS_SUCCESS；UPDATE 失败返回 GpuDevAsProgram 的状态（没有清缓存，AS 状态未知）；UPDATE 成功、清缓存失败
// 回清缓存的状态（硬件 AS 已是 UNMAPPED）。两种失败都已请求过复位（AS 命令超时或早先标记 MMU 无响应时、清缓存超时时），
// 复位⑤收回全部 AS；引擎已不在 READY / RESETTING 时复位请求不起作用，由调用方照样收回槽。
// 两步各写一行日志，级别按 Why（RkgAsOffWhy）。调用者持 HwGate、AsLock，硬件可用。
// （"有 LOCK 先 UNLOCK"一步：本驱动 LOCK..UNLOCK 都在同一次持 AsLock 里，这里不会遇到锁着的区域。）
static NTSTATUS
RkgAsDisable (PRKG_ENGINE Eng, ULONG As, ULONG Why)
{
  RKG_ASOFF_CTX C;
  RKG_ASOFF_OUT Out;

  C.Eng = Eng;
  C.Why = (Why < RKG_ASOFF_WHY_COUNT) ? Why : RKG_ASOFF_WHY_RELEASED;
  C.UnmapSt = STATUS_SUCCESS;
  C.FlushSt = STATUS_SUCCESS;
  (VOID)RtlStringCbPrintfA(C.Who, sizeof(C.Who), "vm: AS%u disable (%s)", As, RkgAsOffWhy[C.Why].Name);
  switch (RkgMmuAsDisableRun(&C, As, RkgAsOffIrqCb, RkgAsOffUnmapCb, RkgAsOffFlushCb, &Out)) {
  case RKG_ASOFF_OK:
    return STATUS_SUCCESS;
  case RKG_ASOFF_UNMAP_FAILED:
    return C.UnmapSt;
  default:
    return C.FlushSt;
  }
}

// panthor_vm_lock_region（:1780）：AS_LOCKADDR = pack_region_range(start, size)（mcupt.c McuPtLockRegion 按原样写），AS_COMMAND_LOCK。
// 导出，原型在 wddmif.h
_Use_decl_annotations_
NTSTATUS
RkgAsLockRegion (PRKG_ENGINE Eng, ULONG As, ULONG64 Va, ULONG64 Size)
{
  ULONG64 Start = Va;
  ULONG64 Len = Size;

  GpuWr64(Eng->Dev, AS_LOCKADDR(As), McuPtLockRegion(&Start, &Len));
  return RkgAsSendCmd(Eng, As, RKG_AS_COMMAND_LOCK);
}

// panthor_vm_unlock_region（:1831）：清缓存成功才 UNLOCK；任一失败都已排复位。导出，原型在 wddmif.h
_Use_decl_annotations_
NTSTATUS
RkgAsUnlockRegion (PRKG_ENGINE Eng, ULONG As)
{
  NTSTATUS St = RkgFlushCaches(Eng);

  if (NT_SUCCESS(St)) {
    St = RkgAsSendCmd(Eng, As, RKG_AS_COMMAND_UNLOCK);
  }
  return St;
}

// 写完 PTE 并 dsb 之后让该 VM 的 TLB 失效。C 是调用者 RkgVmHwEnter 的结果。持 AsLock 判定该 VM 此刻是否占着硬件上活的 AS：
//   不占（AsId ≤ 0，或 AS 已因页错误 / 进程销毁关掉）→ TLB 里没有它的项，*Flushed = FALSE、返回成功；
//   占、可写硬件 → RkgAsLockRegion(Va, Size) → RkgAsUnlockRegion（已含清缓存），*Flushed = TRUE，返回 AS 命令结果（失败已排复位）；
//   占、GPU 已停 → AS 寄存器已随复位清掉或引擎已停，*Flushed = FALSE、返回成功；
//   占、GPU 可能仍在运行 → *Flushed = TRUE、返回 RKG_ST_VM_TLB_STALE：调用者不得放页，分页包要压到复位之后。
// 不成功 = TLB 里可能还有旧项。
static NTSTATUS
RkgVmAsFlushLocked (RKG_VM_X *X, const RKG_VMHW_CTX *C, ULONG64 Va, ULONG64 Size, PBOOLEAN Flushed)
{
  RKG_VM     *Vm = &X->Vm;
  PRKG_ENGINE Eng = Vm->Eng;
  NTSTATUS    St = STATUS_SUCCESS;
  LONG        As;

  *Flushed = FALSE;
  if (Size == 0) {
    return STATUS_SUCCESS;
  }
  RkgLockAcquire(&Eng->AsLock);
  As = Vm->AsId;
  if (As > 0 && !RkgVmAsOff(X)) {
    if (C->Hw == RKG_VMHW_OK) {
      *Flushed = TRUE;
      St = RkgAsLockRegion(Eng, (ULONG)As, Va, Size);
      if (NT_SUCCESS(St)) {
        St = RkgAsUnlockRegion(Eng, (ULONG)As);
      }
    } else if (C->Hw == RKG_VMHW_STALE) {
      *Flushed = TRUE;
      St = RKG_ST_VM_TLB_STALE;
    }
  }
  RkgLockRelease(&Eng->AsLock);
  return St;
}

// ---- AS 槽 --------------------------------------------------------------------------------------------

// panthor_vm_release_as_locked（:689）。持 AsLock。
static VOID
RkgVmReleaseAsLocked (RKG_VM_X *X)
{
  RKG_VM     *Vm = &X->Vm;
  PRKG_ENGINE Eng = Vm->Eng;
  LONG        As = Vm->AsId;

  if (As <= 0) {
    return;
  }
  Eng->As[As].Vm = NULL;
  Eng->AsAllocMask &= ~(1u << As);
  Vm->ActiveCnt = 0;
  RemoveEntryList(&Vm->LruLink);
  InitializeListHead(&Vm->LruLink);
  Vm->AsId = -1;
  X->AsFaulted = FALSE;
  X->AsOffDestroyed = FALSE;
  InterlockedDecrement(&Eng->UserAsUsed);
}

// RkgVmActive 的拒绝原因（第一次写原因行，之后只计数）
static volatile LONG RkgVmActiveRefusedDestroyed;
static volatile LONG RkgVmActiveRefusedEngine;

// panthor_vm_active（:713）：组上槽时调。调用者必须已持 HwGate（共享或独占），可持 SchedLock（本函数只拿 AsLock/FlushLock）。
// TRANSTAB 取 Vm->RootPa，即 VidMm 的根表，由 SetRootPageTable 写入。RootPa == 0（根表尚未提供）时返回
// STATUS_DEVICE_NOT_READY，不占槽、不激活。
_Use_decl_annotations_
NTSTATUS
RkgVmActive (RKG_VM *Vm)
{
  RKG_VM_X   *X = (RKG_VM_X *)Vm;
  PRKG_ENGINE Eng = Vm->Eng;
  NTSTATUS    St = STATUS_SUCCESS;
  LONG        As;

  RkgLockAcquire(&Eng->AsLock);
  if (Vm->Destroyed) {
    // 进程已 DestroyProcess：VidMm 正在回收它的页表，AS 不能再指向这个根表。Destroyed 在 AsLock 内置位，
    // 与这里的判定互斥，所以销毁之后不会再有新的绑定（panthor 的页表归 VM 自己、不需要这一检查；本驱动的页表归 VidMm）
    LONG N = InterlockedIncrement(&RkgVmActiveRefusedDestroyed);

    GpuLog((N == 1) ? 'W' : 'D', "vm: activate vm %u refused: process %p already destroyed (AS%ld, active %ld) -> "
           "STATUS_INVALID_DEVICE_STATE (refusal %ld)", Vm->Id, Vm->Process, Vm->AsId, Vm->ActiveCnt, N);
    St = STATUS_INVALID_DEVICE_STATE;
    goto Out;
  }
  if (Vm->ActiveCnt > 0) {
    Vm->ActiveCnt++;
    goto Out;
  }
  if (!RkgVmEngineRunning(Eng) || !RkgVmHwOk(Eng)) {
    if (Eng->State == RKGPU_ENGINE_SUSPENDED) {
      // 已挂起时 AS 槽已全部解绑；恢复前不再激活（对象与页表都还在）
      GpuLog('D', "vm: activate vm %u refused: engine suspended (no AS slot until resume)", Vm->Id);
    } else {
      LONG N = InterlockedIncrement(&RkgVmActiveRefusedEngine);

      GpuLog((N == 1) ? 'W' : 'D', "vm: activate vm %u refused: engine %ld, hw on %u, HwState %s -> "
             "STATUS_INVALID_DEVICE_STATE (refusal %ld)", Vm->Id, Eng->State, (ULONG)Eng->Dev->HwOn,
             GpuStateName(Eng->Dev->HwState), N);
    }
    St = STATUS_INVALID_DEVICE_STATE;                // ENODEV：引擎已停 / 硬件不可用（drm_dev_enter 失败的对应物）
    goto Out;
  }
  if (Vm->RootPa == 0 && Vm->Process != NULL && Vm->Process->RootPaSeen != 0) {
    // SetRootPageTable 未到时，改用执行路径在 level 3 观察到的根表（paging.c 通常先写入 RootPa）
    Vm->RootPa = Vm->Process->RootPaSeen;
    Vm->RootFromDdi = FALSE;
  }
  if (Vm->RootPa == 0) {
    St = STATUS_DEVICE_NOT_READY;                    // 根表尚未提供：只记 RootPa，等它到达后的下一次调用再绑定
    goto Out;
  }
  As = Vm->AsId;
  if (As > 0) {
    if (X->AsFaulted) {
      goto Enable;                                   // 页错误后关掉的 AS：清故障、重新启用（:744-749）
    }
    goto MakeActive;                                 // 还占着 AS（在 LRU 里）：直接用
  }
  // 找空槽：ffz(alloc_mask | BIT(0))，且在 AS_PRESENT 里
  for (As = 1; As < (LONG)GPU_AS_COUNT; As++) {
    if ((Eng->AsAllocMask & (1u << As)) == 0 && (Eng->GpuInfo.as_present & (1u << As)) != 0) {
      break;
    }
  }
  if (As >= (LONG)GPU_AS_COUNT) {
    // 没有空槽：回收 LRU 头上那个空闲 VM 的 AS（先整套 as_disable）
    RKG_VM_X *Lru;

    if (IsListEmpty(&Eng->AsLru)) {
      St = STATUS_DEVICE_BUSY;                       // EBUSY（没有空槽且 LRU 为空）
      goto Out;
    }
    Lru = CONTAINING_RECORD(Eng->AsLru.Flink, RKG_VM_X, Vm.LruLink);
    As = Lru->Vm.AsId;
    if (!RkgVmAsOff(Lru)) {                          // 已关掉的 AS（页错误、进程销毁）已经走过一次完整的停用
      // 完整停用（Linux 主线 panthor_mmu.c:774 panthor_vm_active）：换出之后到新 VM 的 RkgAsEnable 之间，
      // 旧 VM 的页表不再被遍历。失败时槽仍归原 VM（panthor goto out_unlock），已请求复位，复位⑤收回全部 AS
      St = RkgAsDisable(Eng, (ULONG)As, RKG_ASOFF_WHY_RECYCLE);
      if (!NT_SUCCESS(St)) {
        goto Out;
      }
    }
    GpuLog('D', "vm: AS%ld recycled from vm %u (seq %llu) for vm %u (seq %llu)", As, Lru->Vm.Id, Lru->Vm.Seq, Vm->Id,
           Vm->Seq);
    RkgVmReleaseAsLocked(Lru);
  }
  Vm->AsId = As;
  Eng->AsAllocMask |= 1u << As;
  Eng->As[As].Vm = Vm;
  InterlockedIncrement(&Eng->UserAsUsed);
Enable:
  Vm->UnhandledFault = FALSE;                        // 重新激活就清故障（:788）
  St = RkgAsEnable(Eng, (ULONG)As, Vm->RootPa);      // VidMm 的根表
  if (!NT_SUCCESS(St)) {
    goto Out;                                        // 槽仍归本 VM（panthor 同）；已排复位
  }
  X->AsFaulted = FALSE;
MakeActive:
  Vm->ActiveCnt = 1;
  RemoveEntryList(&Vm->LruLink);
  InitializeListHead(&Vm->LruLink);
Out:
  RkgLockRelease(&Eng->AsLock);
  return St;
}

// panthor_vm_idle（:847）：最后一个组下槽 → 进 LRU，不关 AS。AS 已被收回（引擎停止 / 复位⑤）后再调是空操作。
_Use_decl_annotations_
VOID
RkgVmIdle (RKG_VM *Vm)
{
  PRKG_ENGINE Eng = Vm->Eng;

  RkgLockAcquire(&Eng->AsLock);
  if (Vm->ActiveCnt > 0) {
    Vm->ActiveCnt--;
    if (Vm->ActiveCnt == 0 && Vm->AsId > 0) {
      InsertTailList(&Eng->AsLru, &Vm->LruLink);
    }
  }
  RkgLockRelease(&Eng->AsLock);
}

// 判断这个 VM 当前能否取得 AS：ActiveCnt > 0（RkgVmActive 的复用路径）、已占着 AS（Enable 或 MakeActive 路径）、
// LRU 中有可回收的槽或有空槽。只读软件簿记、不访问寄存器，持 AsLock（调用者可持 SchedLock，锁序不变）。
// 调度线程腾槽之前调用：本函数返回 FALSE 时，腾槽之后 BindStart 仍返回 BUSY（AS 已满）。
_Use_decl_annotations_
BOOLEAN
RkgVmAsAvailable (_In_ RKG_VM *Vm)
{
  PRKG_ENGINE Eng = Vm->Eng;
  BOOLEAN     Ok = TRUE;
  LONG        As;

  RkgLockAcquire(&Eng->AsLock);
  if (Vm->ActiveCnt == 0 && Vm->AsId <= 0 && IsListEmpty(&Eng->AsLru)) {
    for (As = 1; As < (LONG)GPU_AS_COUNT; As++) {    // 找空槽，与 RkgVmActive 同一判据
      if ((Eng->AsAllocMask & (1u << As)) == 0 && (Eng->GpuInfo.as_present & (1u << As)) != 0) {
        break;
      }
    }
    Ok = (BOOLEAN)(As < (LONG)GPU_AS_COUNT);
  }
  RkgLockRelease(&Eng->AsLock);
  return Ok;
}

// MMU 无响应标记的清除（持 AsLock 调，日志在锁外写）。全部 AS 已收回时调：复位⑤（硬件已复位）、引擎停止、引擎恢复。
// 后两种情形下 MMU 若仍无响应，下一条 AS 命令再等一次时限、重新标记。返回 TRUE = 之前标记着，*Skipped = 标记期间跳过的
// AS 命令数。
static BOOLEAN
RkgVmMmuMarkClearLocked (PRKG_ENGINE Eng, PULONG Skipped)
{
  uint32_t N = 0;
  BOOLEAN  Was = (BOOLEAN)(RkgMmuWaitClear(&Eng->Dev->MmuWait, &N) != 0);

  *Skipped = N;
  return Was;
}

static NTSTATUS RkgMcuUpdate (PRKG_ENGINE Eng, ULONG64 Va, ULONG64 Size, RKG_BO *Bo, ULONG Flags, BOOLEAN Hw);

// 引擎停止（TouchHw = TRUE，持 HwGate 独占：逐个 as_disable）或复位⑤（FALSE：硬件已复位，只改账）：收回全部用户 AS。
// MMU 已标记为无响应时，引擎停止的 as_disable 不再等待（mmuwait.h），收回之后清标记。
// 收回之后放延迟链上的内核映射的页（panthor_mmu_post_reset 收回全部 AS 的对应位置）；链上各项的 PTE 在挂链之前已清、
// VA 已还。
// 硬件没有确认停下时整条不放，留到下一次收回：第 ④ 步失败的 TDR（Tdr.Failed），或硬件已判死（BROKEN：电源与 MCU
// 留在原状，GPU 可能仍在访问内存；GpuEnterBroken 关了 HwOn，所以不能按 HwOn 为 0 判"已下电"）。BROKEN 的页照
// GpuEnterBroken 的规则不再放，留到重启。
// 引擎停止（TouchHw）时 MCU 仍在运行、AS0 仍启用：MCU 窗口来源的项 TLB 没有失效过，留在链上，等复位（软复位清掉 TLB，
// TouchHw = FALSE 的那次收回）或引擎对象释放（RkgVmKmapDrainIdle，那时固件已停、AS0 已关）再放。
_Use_decl_annotations_
VOID
RkgVmReleaseAllAs (PRKG_ENGINE Eng, BOOLEAN TouchHw)
{
  PGPU_DEVICE Dev = Eng->Dev;
  ULONG       As;
  ULONG       Skipped = 0;
  BOOLEAN     Cleared;
  BOOLEAN     Drain;
  BOOLEAN     KeepMcu;
  RKG_KMAP   *K;
  ULONG       Kept = 0;
  ULONG       KeptMcu = 0;
  ULONG       Released = 0;

  Drain = (BOOLEAN)(Dev->HwState != RK3588GPU_HW_BROKEN && (!Dev->HwOn || !(Eng->Tdr.Active != 0 && Eng->Tdr.Failed)));
  KeepMcu = (BOOLEAN)(TouchHw && Dev->Mmu.As0Enabled);
  RkgLockAcquire(&Eng->AsLock);
  for (As = 1; As < GPU_AS_COUNT; As++) {
    RKG_VM_X *X = (RKG_VM_X *)Eng->As[As].Vm;

    if (X == NULL) {
      continue;
    }
    if (TouchHw && !RkgVmAsOff(X)) {
      (VOID)RkgAsDisable(Eng, As, RKG_ASOFF_WHY_ENGINE_STOP);   // 失败已记日志；照样收回
    }
    RkgVmReleaseAsLocked(X);
  }
  Eng->AsAllocMask = 1;
  if (!TouchHw) {
    // 硬件已复位（INT_MASK 被清）：只把软件记的 MMU 屏蔽里用户 AS 的位去掉，复位⑧按它恢复时不会打开没人用的 AS
    Eng->Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask &= ~(MMU_INT_FAULT_MASK & ~1u);
  }
  Cleared = RkgVmMmuMarkClearLocked(Eng, &Skipped);
  K = NULL;
  if (Drain) {
    RKG_KMAP **Link = (RKG_KMAP **)&Eng->KmapDeferred;

    while (*Link != NULL) {
      RKG_KMAP *Cur = *Link;

      if (KeepMcu && Cur->Mcu) {
        KeptMcu++;
        Link = &Cur->DeferNext;
      } else {
        *Link = Cur->DeferNext;
        Cur->DeferNext = K;
        K = Cur;
      }
    }
    Eng->KmapDeferredCount = KeptMcu;
  } else {
    Kept = Eng->KmapDeferredCount;
  }
  RkgLockRelease(&Eng->AsLock);
  if (Cleared) {
    GpuLog('I', "vm: MMU unresponsive mark cleared (%s): %lu AS command(s) were skipped while it was set",
           TouchHw ? "engine stop" : "reset rebuilt the address spaces", Skipped);
  }
  while (K != NULL) {
    RKG_KMAP *Next = K->DeferNext;

    RkgBoPut(K->Bo);
    ExFreePoolWithTag(K, RKG_POOL_TAG);
    Released++;
    K = Next;
  }
  if (Released != 0) {
    GpuLog('I', "vm: %lu deferred kernel mapping(s) returned to the system after all address spaces were released (%s)",
           Released, TouchHw ? "engine stop" : "reset");
  }
  if (Kept != 0) {
    GpuLog('W', "vm: %lu deferred kernel mapping(s) kept: the GPU is not known to be stopped (HwState %s, Tdr.Active %ld "
           "failed %u); they are returned at the next release of all address spaces%s", Kept, GpuStateName(Dev->HwState),
           Eng->Tdr.Active, (ULONG)Eng->Tdr.Failed,
           (Dev->HwState == RK3588GPU_HW_BROKEN) ? ", never while the hardware is BROKEN" : "");
  }
  if (KeptMcu != 0) {
    GpuLog('I', "vm: %lu deferred MCU window mapping(s) kept at engine stop: AS0 is still enabled and the MCU may still "
           "translate through them; they are returned after a reset or when the engine object is freed", KeptMcu);
  }
}

// 引擎对象释放前（RkgEngineCleanup）放延迟链上剩下的映射：那时固件已停、AS0 已关（拆除走完 GpuQuiesce）。硬件已判死
// （BROKEN）或 AS0 仍启用着时不放，写一行原因（BROKEN 的内存照 GpuEnterBroken 的规则留到重启）。PASSIVE，不持锁调。
_Use_decl_annotations_
VOID
RkgVmKmapDrainIdle (PRKG_ENGINE Eng)
{
  PGPU_DEVICE Dev = Eng->Dev;
  RKG_KMAP   *K;
  ULONG       N;
  ULONG       Released = 0;

  RkgLockAcquire(&Eng->AsLock);
  N = Eng->KmapDeferredCount;
  if (N == 0 || Dev->HwState == RK3588GPU_HW_BROKEN || (Dev->HwOn && Dev->Mmu.As0Enabled)) {
    RkgLockRelease(&Eng->AsLock);
    if (N != 0) {
      GpuLog('W', "vm: %lu deferred kernel mapping(s) not returned at engine cleanup (HwState %s, HwOn %u, AS0 enabled %u): "
             "the GPU may still access them", N, GpuStateName(Dev->HwState), (ULONG)Dev->HwOn, (ULONG)Dev->Mmu.As0Enabled);
    }
    return;
  }
  K = (RKG_KMAP *)Eng->KmapDeferred;
  Eng->KmapDeferred = NULL;
  Eng->KmapDeferredCount = 0;
  RkgLockRelease(&Eng->AsLock);
  while (K != NULL) {
    RKG_KMAP *Next = K->DeferNext;

    RkgBoPut(K->Bo);
    ExFreePoolWithTag(K, RKG_POOL_TAG);
    Released++;
    K = Next;
  }
  GpuLog('I', "vm: %lu deferred kernel mapping(s) returned to the system at engine cleanup", Released);
}

// ---- 引擎挂起与恢复时的 AS 槽（panthor_mmu_suspend / panthor_mmu_resume） ----------------------------------------

// 引擎挂起时把全部用户 AS 槽关掉并解绑。与 RkgVmReleaseAllAs 的差别：AS 关掉之后不再有"用户 AS 仍可用"的假象
// （Vm->AsId = -1、ActiveCnt = 0），但 VM 对象、根表（VidMm 的页表）、BO 与进程一律保留，恢复时按组绑槽重新分配 AS 槽。
// 持 HwGate 独占、AsLock。返回解绑的槽数。AS 关不掉（寄存器超时）时同样解绑：固件复位后 AS 状态重新建立。
_Use_decl_annotations_
ULONG
RkgVmSuspendAllAs (PRKG_ENGINE Eng)
{
  ULONG As;
  ULONG Unbound = 0;

  RkgLockAcquire(&Eng->AsLock);
  for (As = 1; As < GPU_AS_COUNT; As++) {
    RKG_VM_X *X = (RKG_VM_X *)Eng->As[As].Vm;
    PCSTR     NotOff = NULL;                         // 非 NULL：这个槽没有确认停用，原因写进解绑行

    if (X == NULL) {
      continue;
    }
    if (!RkgVmAsOff(X)) {
      if (!RkgVmHwOk(Eng)) {
        NotOff = "GPU registers not usable";
      } else {
        NTSTATUS St = RkgAsDisable(Eng, As, RKG_ASOFF_WHY_SUSPEND);

        if (!NT_SUCCESS(St)) {
          GpuLog('W', "vm: AS%u disable on suspend failed 0x%08x; slot released anyway (vm %u kept)", As, St, X->Vm.Id);
          NotOff = "the AS disable failed at UNMAPPED or at the cache flush";
        }
      }
    }
    // 解绑行只在 AS 确认停用（本次停用成功，或此前已因页错误、进程销毁关掉）时写 UNMAPPED；没有确认时写原因，
    // 不对 UNMAPPED 下结论：RkgAsDisable 的两种失败（UPDATE 失败时 AS 状态未知；UPDATE 成功、清缓存失败时 AS 已是
    // UNMAPPED，前面已有 UNMAPPED done 一行）从返回值上分不出，是哪一步失败看前面的 UNMAPPED 行与清缓存行。
    if (NotOff == NULL) {
      GpuLog('I', "vm: AS%u -> UNMAPPED (engine suspend), vm %u (seq %llu) kept with its page tables", As, X->Vm.Id,
             X->Vm.Seq);
    } else {
      GpuLog('W', "vm: AS%u slot released without a completed AS disable (engine suspend: %s), vm %u (seq %llu) kept with "
             "its page tables", As, NotOff, X->Vm.Id, X->Vm.Seq);
    }
    RkgVmReleaseAsLocked(X);
    Unbound++;
  }
  Eng->AsAllocMask = 1;                              // AS0 是 MCU，恒占；恢复后用户 AS 槽全部空闲
  RkgLockRelease(&Eng->AsLock);
  return Unbound;
}

// 恢复时清空 AS 槽的分配记录，不重新启用任何 VM；绑槽时由 RkgVmActive 按需调用 RkgAsEnable。挂起已把槽解绑干净，
// 这里只处理挂起未走完留下的残余；有残余时输出一行 'W' 日志。
_Use_decl_annotations_
VOID
RkgVmResumeAllAs (PRKG_ENGINE Eng)
{
  ULONG   As;
  ULONG   Left = 0;
  ULONG   Skipped = 0;
  BOOLEAN Cleared;

  RkgLockAcquire(&Eng->AsLock);
  for (As = 1; As < GPU_AS_COUNT; As++) {
    if (Eng->As[As].Vm != NULL) {
      RkgVmReleaseAsLocked((RKG_VM_X *)Eng->As[As].Vm);
      Left++;
    }
  }
  Eng->AsAllocMask = 1;
  Cleared = RkgVmMmuMarkClearLocked(Eng, &Skipped);   // 恢复后 AS 按需重新启用
  RkgLockRelease(&Eng->AsLock);
  if (Left != 0) {
    GpuLog('W', "vm: resume cleared %u AS slot(s) still bound after suspend", Left);
  }
  if (Cleared) {
    GpuLog('I', "vm: MMU unresponsive mark cleared (engine resume): %lu AS command(s) were skipped while it was set", Skipped);
  }
}

// ---- VM 对象（每进程一个，随 RKG_PROCESS 建/毁） --------------------------------------------------------

_Use_decl_annotations_
VOID
RkgVmGet (RKG_VM *Vm)
{
  InterlockedIncrement(&Vm->Ref);
}

// 放该 VM 占着的 AS（panthor_vm_release_as_locked 的调用位置）。判定全部在 AsLock 内：先不持门查一次，没有 AS 就返回；
// 有 AS 再经 RkgVmHwEnter 取门、重新加锁复查。OnlyIdle = TRUE 时有组在槽（ActiveCnt > 0）就不放、返回 FALSE
// （DestroyProcess 时组应已先毁）。不能写硬件时只放簿记（槽号、ActiveCnt、LRU）：GPU 已停时 AS 寄存器已随复位清掉；
// GPU 可能仍在运行时硬件 AS 由随后的复位或引擎停止关掉。
static BOOLEAN
RkgVmDropAs (RKG_VM_X *X, BOOLEAN OnlyIdle)
{
  RKG_VM      *Vm = &X->Vm;
  PRKG_ENGINE  Eng = Vm->Eng;
  BOOLEAN      Done = TRUE;
  LONG         As;
  RKG_VMHW_CTX C;

  RkgLockAcquire(&Eng->AsLock);
  As = Vm->AsId;
  RkgLockRelease(&Eng->AsLock);
  if (As <= 0) {
    return TRUE;
  }
  RkgVmHwEnter(Eng, FALSE, &C);
  RkgLockAcquire(&Eng->AsLock);
  As = Vm->AsId;
  if (As > 0) {
    if (OnlyIdle && Vm->ActiveCnt > 0) {
      Done = FALSE;
    } else {
      if (!RkgVmAsOff(X)) {
        if (C.Hw == RKG_VMHW_OK) {
          (VOID)RkgAsDisable(Eng, (ULONG)As, RKG_ASOFF_WHY_RELEASED);
        } else {
          RkgVmHwNote(RKG_VMOP_DROP_AS, &C, Vm->Id, As, 0, 0,
                      "AS bookkeeping released, the reset / engine stop disables the hardware AS");
        }
      }
      RkgVmReleaseAsLocked(X);
    }
  }
  RkgLockRelease(&Eng->AsLock);
  RkgVmHwExit(Eng, &C);
  return Done;
}

// 最后一个引用（进程、组、内核 BO 均已释放）释放时依次执行：关 AS → 销毁 heap 池（若还在）→ 检查内核映射泄漏 →
// RkgProcessRelease（paging.c：释放 128 张 KMD 叶表、区内分配器与 RKG_PROCESS 本体）→ 释放本对象。
// 页表归 VidMm，GPU 内核驱动不回收用户映射与页表。
static VOID
RkgVmRelease (RKG_VM_X *X)
{
  RKG_VM      *Vm = &X->Vm;
  PRKG_ENGINE  Eng = Vm->Eng;
  PRKG_PROCESS P = Vm->Process;
  VA_ALLOC    *A;

  (VOID)RkgVmDropAs(X, FALSE);
  if (Vm->HeapPool != NULL) {
    RkgHeapPoolDestroy(Vm);                          // panthor_vm_free：WARN 后照样销毁
  }
  if (P != NULL) {
    A = (VA_ALLOC *)P->ResvVaAlloc;
    if (A != NULL && A->Used.Count != 0) {
      // 每个内核映射都由持 VM 引用的内核 BO 拆；走到这里仍有残留 = 簿记错误
      GpuLog('E', "vm: %u released with %llu kernel mappings left in the kernel reservation (kernel BO leak)", Vm->Id,
             A->Used.Count);
    }
    // 释放进程对象的一个引用。Ref 归零时才真正释放（paging.c 的 RkgProcessPut）：登记的来宾进程各持一个引用，
    // 对象活到最后一个来宾销毁；最后一个引用释放时在那里输出虚拟机的清理汇总行。
    RkgProcessPut(P);                                // 叶表 → 区内分配器 → RKG_PROCESS
  }
  InterlockedDecrement(&Eng->Vms);                   // HeapLock 是 KMUTEX，没有可删除的内核对象
  ExFreePoolWithTag(X, RKG_POOL_TAG);
}

_Use_decl_annotations_
VOID
RkgVmPut (RKG_VM *Vm)
{
  if (Vm != NULL && InterlockedDecrement(&Vm->Ref) == 0) {
    RkgVmRelease((RKG_VM_X *)Vm);
  }
}

// 建一个 VM：每进程一个，没有自有页表。由 paging.c 的 CreateProcess 调用（系统进程也创建：SetRootPageTable 要记它的根表）。
// Ref = 1 归进程（DestroyProcess 经 RkgVmProcessDestroy 释放）。本函数不建页表、不访问硬件。
_Use_decl_annotations_
NTSTATUS
RkgVmCreateForProcess (PRKG_ENGINE Eng, PRKG_PROCESS Process, RKG_VM **Out)
{
  RKG_VM_X *X;

  *Out = NULL;
  X = (RKG_VM_X *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);   // 已清零
  if (X == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  RkgLockInit(&X->Vm.HeapLock);                      // KMUTEX 初始化（不会失败）
  KeInitializeSpinLock(&X->HistLock);                // 映射变更表随分配清零
  X->Vm.Ref = 1;                                     // 进程那一个
  X->Vm.Eng = Eng;
  X->Vm.Process = Process;
  X->Vm.Seq = (ULONG64)InterlockedIncrement64((volatile LONG64 *)&Eng->VmSeq);
  X->Vm.Id = (ULONG)X->Vm.Seq;
  X->Vm.AsId = -1;
  InitializeListHead(&X->Vm.LruLink);
  InterlockedIncrement(&Eng->Vms);
  *Out = &X->Vm;
  return STATUS_SUCCESS;
}

// 销毁 VM，由 ddi.c 的 DestroyProcess 调用：置 Destroyed（heap.c 据此拒绝新建 heap 池；本文件据此拒绝新的内核对象映射）→
// 放 AS（无组在槽时；有组在槽表示上下文未先销毁，或 TERMINATE 未确认，这两种残留记 'E' 日志并留给最后一个引用）→ 销毁 heap 池 →
// 报告残留内核映射 → 释放进程持有的引用（最后一个引用走 RkgVmRelease 释放叶表与进程对象；否则推迟到残留内核对象的持有者
// 拆完，见 render.h 的 RKG_PROCESS 段）。之后调用者不得再访问 Vm 与 Vm->Process。
_Use_decl_annotations_
VOID
RkgVmProcessDestroy (RKG_VM *Vm)
{
  RKG_VM_X    *X = (RKG_VM_X *)Vm;
  PRKG_PROCESS P = Vm->Process;
  VA_ALLOC    *A = (P != NULL) ? (VA_ALLOC *)P->ResvVaAlloc : NULL;
  ULONG64      Left = 0;

  // Destroyed 在 AsLock 内置位：RkgVmActive 在同一把锁内判它，置位之后不会再有新的绑定
  RkgLockAcquire(&Vm->Eng->AsLock);
  Vm->Destroyed = TRUE;
  RkgLockRelease(&Vm->Eng->AsLock);
  if (!RkgVmDropAs(X, TRUE)) {
    // 组还在槽上（上下文没先毁 / TERMINATE 没 ack）——VidMm 马上回收该进程页表，AS 不能再指着它：当场关成 UNMAPPED
    // （RkgAsDisable：先置 UNMAPPED，再清缓存）并记 AsOffDestroyed，槽仍归本 VM 到最后一个引用；固件再访问就变成 AS 故障，走现有杀组路径。
    // 不排整机复位。不能写硬件时：GPU 已停 → AS 寄存器已随复位清掉，同样记 AsOffDestroyed；GPU 可能仍在运行 → 只写原因，
    // 硬件 AS 由随后的复位 / 停引擎收回。
    PRKG_ENGINE  Eng = Vm->Eng;
    LONG         As = -1;
    NTSTATUS     St = STATUS_SUCCESS;
    RKG_VMHW_CTX C;
    PCSTR        What = "AS already off";

    RkgVmHwEnter(Eng, FALSE, &C);
    RkgLockAcquire(&Eng->AsLock);
    As = Vm->AsId;
    if (As > 0 && !RkgVmAsOff(X)) {
      if (C.Hw == RKG_VMHW_OK) {
        St = RkgAsDisable(Eng, (ULONG)As, RKG_ASOFF_WHY_DESTROY);
        X->AsOffDestroyed = TRUE;
        What = "AS set UNMAPPED";
      } else if (C.Hw == RKG_VMHW_HALTED) {
        X->AsOffDestroyed = TRUE;
        What = "GPU halted, AS registers already cleared";
        RkgVmHwNote(RKG_VMOP_DESTROY, &C, Vm->Id, As, 0, 0, "the AS is recorded as off, its registers were cleared by the reset");
      } else {
        What = "AS left to the reset / engine stop";
        RkgVmHwNote(RKG_VMOP_DESTROY, &C, Vm->Id, As, 0, 0, "the AS stays as it is until the reset / engine stop releases it");
      }
    }
    RkgLockRelease(&Eng->AsLock);
    RkgVmHwExit(Eng, &C);
    GpuLog('E', "vm: %u: process destroyed while groups are still on CSG slots (AS%ld, active %ld); %s (0x%08x), kept "
           "until the last reference", Vm->Id, As, Vm->ActiveCnt, What, St);
  }
  RkgHeapPoolDestroy(Vm);                            // 幂等；heap 池的内核 BO 各持一个 VM 引用，不拆则 VM 永不归零
  if (P != NULL && A != NULL) {
    RkgLockAcquire(&P->ProcessLock);
    Left = A->Used.Count;
    RkgLockRelease(&P->ProcessLock);
  }
  if (Left != 0) {
    GpuLog('W', "vm: %u: process %p destroyed with %llu kernel mappings still alive (their contexts not destroyed yet); "
           "KMD leaf tables are kept until they are unmapped", Vm->Id, P, Left);
  }
  RkgVmPut(Vm);
}

// 记 SetRootPageTable 给的根表（或分页执行时观察到的根表）。持 AsLock 记 RootPa/RootNumEntries；该 VM 已占硬件上活的 AS 且可写
// 硬件 → 同一次 AsLock 内 RkgAsEnable（TRANSTAB + UPDATE，根表更换）。不能写硬件时只记根表：随后的复位或引擎停止收回 AS，
// 下次绑定用新根表启用。硬件门只在"无锁快查该 VM 占着 AS"时才经 RkgVmHwEnter 取；快查之后才被绑上 AS 的，带门重来一轮。
// FromDdi：TRUE = SetRootPageTable（记下并置 RootFromDdi）；FALSE = paging.c 执行 lvl-3 UPDATE 时观察到的根表
// （RootFromDdi 已置时不覆盖，只记 'W'）。
_Use_decl_annotations_
VOID
RkgVmSetRoot (RKG_VM *Vm, ULONG64 RootPa, ULONG NumEntries, BOOLEAN FromDdi, PBOOLEAN AsUpdated)
{
  RKG_VM_X    *X = (RKG_VM_X *)Vm;
  PRKG_ENGINE  Eng = Vm->Eng;
  NTSTATUS     St = STATUS_SUCCESS;
  BOOLEAN      NeedHw;
  BOOLEAN      Skipped = FALSE;
  RKG_VMHW_CTX C;
  LONG         As = -1;

  *AsUpdated = FALSE;
  if (!FromDdi && Vm->RootFromDdi) {
    if (Vm->RootPa != RootPa) {
      GpuLog('W', "vm: %u lvl-3 UPDATE root %llx differs from the SetRootPageTable root %llx (DDI value kept)", Vm->Id, RootPa,
             Vm->RootPa);
    }
    return;
  }
  RtlZeroMemory(&C, sizeof(C));
  for (;;) {
    NeedHw = (BOOLEAN)(Vm->AsId > 0);                // 无锁快查（AsId 是对齐 LONG）；以锁内复查为准
    if (NeedHw) {
      RkgVmHwEnter(Eng, FALSE, &C);
    }
    RkgLockAcquire(&Eng->AsLock);
    if (NeedHw || Vm->AsId <= 0) {
      break;
    }
    RkgLockRelease(&Eng->AsLock);                    // 快查之后刚被绑上 AS：要先拿 HwGate（L2 不能在 L6 之内拿），重来
  }
  Vm->RootPa = RootPa;
  Vm->RootNumEntries = NumEntries;
  if (FromDdi) {
    Vm->RootFromDdi = TRUE;
  }
  As = Vm->AsId;
  if (NeedHw && As > 0 && !RkgVmAsOff(X) && RootPa != 0) {
    if (C.Hw == RKG_VMHW_OK) {
      St = RkgAsEnable(Eng, (ULONG)As, RootPa);
      *AsUpdated = TRUE;
    } else {
      Skipped = TRUE;
      RkgVmHwNote(RKG_VMOP_SET_ROOT, &C, Vm->Id, As, 0, 0,
                  "the root is recorded only, the AS is enabled with it after the reset / engine stop");
    }
  }
  RkgLockRelease(&Eng->AsLock);
  RkgVmHwExit(Eng, &C);
  if (*AsUpdated) {
    GpuLog(NT_SUCCESS(St) ? 'I' : 'E', "vm: %u root %llx (%u entries, from %s) -> AS%ld TRANSTAB + UPDATE: 0x%08x", Vm->Id, RootPa,
           NumEntries, FromDdi ? "SetRootPageTable" : "lvl-3 UPDATE", As, St);
  } else if (Skipped) {
    GpuLog('I', "vm: %u root %llx (%u entries) recorded from %s (AS%ld bound, the AS enable is left to the reset / engine stop)",
           Vm->Id, RootPa, NumEntries, FromDdi ? "SetRootPageTable" : "lvl-3 UPDATE", As);
  } else {
    GpuLog('I', "vm: %u root %llx (%u entries) recorded from %s (no AS bound)", Vm->Id, RootPa, NumEntries,
           FromDdi ? "SetRootPageTable" : "lvl-3 UPDATE");
  }
}

// 分页执行路径写完页表之后让该 VM 的 TLB 失效。无锁快查该 VM 不占 AS → *Flushed = FALSE、返回成功，不拿任何锁；
// 占 → RkgVmHwEnter → RkgVmAsFlushLocked（AsLock 内复查）。快查之后才被绑上的 AS 不刷：绑定时 RkgAsEnable 的 UPDATE
// 用的是之后的表（PTE 已写完且 dsb）[推断：依据 panthor_mmu_as_enable 的 UPDATE 命令在页表写完之后发]。
// 判定为 GPU 可能仍在运行（vmgate.h：TDR 第 ④ 步之前或失败、硬件已判死、引擎 LOST）时返回 RKG_ST_VM_TLB_STALE、*Flushed = TRUE：分页包压到复位之后
// 才报完成（paging.c RkgPgAsFlush）。GPU 已停时不刷、返回成功：AS 寄存器已随复位清掉。
_Use_decl_annotations_
NTSTATUS
RkgVmFlushRange (RKG_VM *Vm, ULONG64 Va, ULONG64 Size, PBOOLEAN Flushed)
{
  NTSTATUS     St;
  RKG_VMHW_CTX C;

  *Flushed = FALSE;
  if (Vm == NULL || Vm->AsId <= 0) {
    return STATUS_SUCCESS;
  }
  RkgVmHwEnter(Vm->Eng, FALSE, &C);
  St = RkgVmAsFlushLocked((RKG_VM_X *)Vm, &C, Va, Size, Flushed);
  if (C.Hw != RKG_VMHW_OK && Vm->AsId > 0) {
    RkgVmHwNote(RKG_VMOP_FLUSH, &C, Vm->Id, Vm->AsId, Va, Size,
                (C.Hw == RKG_VMHW_STALE) ? "the TLB is not invalidated, the paging fence waits for the reset"
                                         : "not flushed, the reset cleared the AS registers");
  }
  RkgVmHwExit(Vm->Eng, &C);
  return St;
}

// ---- 内核映射（进程的内核对象预留区 + KMD 叶表，或 MCU 窗口） ------------------------------------------------------------

// MCU 窗口的 VA 分配器（持 McuWinLock；第一次用时建，设备删除时 gem.c 的 RkgGemEngineCleanup 收）
static VA_ALLOC *
RkgMcuWin (PRKG_ENGINE Eng)
{
  VA_ALLOC *A = (VA_ALLOC *)Eng->McuWinAlloc;

  if (A == NULL) {
    A = (VA_ALLOC *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*A), RKG_POOL_TAG);
    if (A != NULL) {
      VaAllocInit(A, RKG_MCU_WIN_BASE, RKG_MCU_WIN_LIMIT);
      Eng->McuWinAlloc = A;
    }
  }
  return A;
}

// 内核映射的页描述符属性（不含 PA）：RKG_KBO_READONLY / NOEXEC / UNCACHED 照 McuPtAttr（panthor 的 flags_to_prot）；
// 另带 RKG_KBO_NONSHARE 时共享属性改为不共享（heap context，heap.c 文件头差别 11）。MCU 窗口与进程预留区共用这一份。
static CSF_U64
RkgKboPteAttr (ULONG Flags)
{
  CSF_U64 Attr = McuPtAttr((Flags & RKG_KBO_READONLY) != 0, (Flags & RKG_KBO_NOEXEC) != 0, (Flags & RKG_KBO_UNCACHED) == 0);

  return ((Flags & RKG_KBO_NONSHARE) != 0) ? McuPtAttrNonShareable(Attr) : Attr;
}

// AS0 上的 LOCK → 逐页改 PTE（McuPtSetPte / McuPtClearPte）→ dsb → 清缓存 → UNLOCK。
// 持 HwGate 共享（或独占）+ McuWinLock。Hw = TRUE（调用者的判定是"可写硬件"）才发 AS 命令，否则只改内存里的 AS0 表。
// Bo != NULL → 映射 Bo 的全部页；Bo == NULL → 解除。解除时 LOCK 失败照样清 PTE，但返回 LOCK 的失败码：TLB 没有失效，
// 调用者不得放页。
static NTSTATUS
RkgMcuUpdate (PRKG_ENGINE Eng, ULONG64 Va, ULONG64 Size, RKG_BO *Bo, ULONG Flags, BOOLEAN Hw)
{
  PGPU_DEVICE Dev = Eng->Dev;
  BOOLEAN     Locked = FALSE;
  ULONG64     Pages = Size >> PAGE_SHIFT;
  ULONG64     i;
  NTSTATUS    St = STATUS_SUCCESS;
  NTSTATUS    Hs;
  int         Rc = MCUPT_OK;
  static LONG NotBuiltSeen;

  if (!Dev->Mmu.Built) {
    if (Bo != NULL && InterlockedIncrement(&NotBuiltSeen) == 1) {
      GpuLog('W', "vm: map va=%08llx size=%llx into the MCU window refused: the AS0 page table is not built (HwState %s) -> "
             "STATUS_INVALID_DEVICE_STATE; later occurrences of this reason are only counted", Va, Size,
             GpuStateName(Dev->HwState));
    }
    return (Bo != NULL) ? STATUS_INVALID_DEVICE_STATE : STATUS_SUCCESS;
  }
  RkgLockAcquire(&Eng->AsLock);
  if (Hw) {
    St = RkgAsLockRegion(Eng, 0, Va, Size);
    if (NT_SUCCESS(St)) {
      Locked = TRUE;
    } else if (Bo != NULL) {
      goto Out;                                      // 映射：什么都没改（已排复位）
    }
    // 解除：照样清 PTE（不让新映射复用旧项），St 保留 LOCK 的失败码，页由调用者挂延迟链
  }
  if (Bo != NULL) {
    PPFN_NUMBER Pfn = MmGetMdlPfnArray(Bo->Mdl);
    CSF_U64     Attr = RkgKboPteAttr(Flags);

    for (i = 0; i < Pages; i++) {
      Rc = McuPtSetPte(&Dev->Mmu.Pt, Va + i * PAGE_SIZE, Attr | ((CSF_U64)Pfn[i] << PAGE_SHIFT));
      if (Rc != MCUPT_OK) {
        break;
      }
    }
    if (Rc != MCUPT_OK) {
      GpuLog('E', "vm: MCU window map va=%08llx page %llu failed rc=%d", Va, i, Rc);
      while (i-- > 0) {
        (VOID)McuPtClearPte(&Dev->Mmu.Pt, Va + i * PAGE_SIZE, NULL);
      }
      St = (Rc == MCUPT_E_NOMEM) ? STATUS_INSUFFICIENT_RESOURCES : STATUS_INVALID_PARAMETER;
    }
  } else {
    for (i = 0; i < Pages; i++) {
      (VOID)McuPtClearPte(&Dev->Mmu.Pt, Va + i * PAGE_SIZE, NULL);
    }
  }
  GpuBarrier();                                      // dsb sy：页表写完之后、AS 命令之前
  if (Locked) {
    Hs = RkgAsUnlockRegion(Eng, 0);
    if (!NT_SUCCESS(Hs) && NT_SUCCESS(St)) {
      St = Hs;
    }
  }
Out:
  RkgLockRelease(&Eng->AsLock);
  return St;
}

// panthor_vm_alloc_va（:1112）的对齐：≥ 2 MiB 用 2 MiB，否则 4 KiB（预留区内分配沿用同一取舍）
static ULONG64
RkgKvaAlign (ULONG64 Size)
{
  return (Size >= RKG_SZ_2M) ? RKG_SZ_2M : PAGE_SIZE;
}

// 把 [Va, Va + Size)（落在 P 的预留区内、4 KiB 对齐）逐页写进 KMD 叶表：Bo != NULL → 页描述符
// McuPtAttr(Flags) | PA（与 MCU 窗口同一份属性模板）；Bo == NULL → 清 0。持 ProcessLock；叶表齐
// （LeafCount == RKG_RESV_LEAVES）由调用者保证。8 对齐的 64 位 volatile 写（叶表页 WC，写后不需 DC 清理）；dsb 由调用者做。
static VOID
RkgVmResvWrite (const RKG_PROCESS *P, ULONG64 Va, ULONG64 Size, RKG_BO *Bo, ULONG Flags)
{
  PPFN_NUMBER Pfn = (Bo != NULL) ? MmGetMdlPfnArray(Bo->Mdl) : NULL;
  CSF_U64     Attr = (Bo != NULL) ? RkgKboPteAttr(Flags) : 0;
  ULONG64     Pages = Size >> PAGE_SHIFT;
  ULONG64     i;

  for (i = 0; i < Pages; i++) {
    ULONG64 Off = Va + i * PAGE_SIZE - P->ResvStart;
    ULONG   Slot = (ULONG)(Off / RKG_RESV_LEAF_SPAN);
    ULONG   Idx = (ULONG)((Off % RKG_RESV_LEAF_SPAN) >> PAGE_SHIFT);

    P->LeafCpu[Slot][Idx] = (Pfn != NULL) ? (Attr | (((ULONG64)Pfn[i] << PAGE_SHIFT) & MCUPT_PA_MASK)) : 0;
  }
}

// 把内核 BO 映射进 GPU 地址空间（gem.c RkgKboCreate 调）。
//   Vm == NULL：MCU 内核窗口（AS0）。判定为"GPU 可能仍在运行"时不建映射；GPU 已停时只改内存里的 AS0 表。
//   Vm != NULL：本进程的内核对象预留区。GPU 可能仍在运行时不建映射；可写硬件时写 KMD 叶表 → dsb →（VM 占 AS 时）
//     LOCK/UNLOCK；GPU 已停时只写叶表。进程无预留 / 叶表不齐 / 进程已 DestroyProcess / 区内 VA 不足 →
//     STATUS_INSUFFICIENT_RESOURCES。AS 命令失败（已排复位）→ 清回 PTE、还 VA、回该错误。
// 不能建映射时返回 STATUS_DEVICE_NOT_READY，调用者按分配失败处理。全部失败计一次 kobj_fail。
_Use_decl_annotations_
NTSTATUS
RkgVmMapKernel (PRKG_ENGINE Eng, RKG_VM *Vm, RKG_BO *Bo, ULONG Flags, PULONG64 GpuVa)
{
  RKG_KMAP    *K;
  NTSTATUS     St;
  int          Rc;
  RKG_VMHW_CTX C;

  *GpuVa = 0;
  K = (RKG_KMAP *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*K), RKG_POOL_TAG);
  if (K == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  if (Vm == NULL) {
    // MCU 内核窗口（AS0）
    VA_ALLOC    *A;
    static LONG  NoSpaceSeen;

    K->Mcu = TRUE;

    RkgVmHwEnter(Eng, TRUE, &C);
    if (C.Hw == RKG_VMHW_STALE) {
      St = STATUS_DEVICE_NOT_READY;
      RkgVmHwNote(RKG_VMOP_MAP_MCU, &C, 0, 0, 0, Bo->Size,
                  "-> STATUS_DEVICE_NOT_READY, the caller treats it as an allocation failure");
      RkgVmHwExit(Eng, &C);
      goto MapKernelFail;
    }
    RkgLockAcquire(&Eng->McuWinLock);
    A = RkgMcuWin(Eng);
    Rc = (A != NULL) ? VaAllocTake(A, &K->Node, Bo->Size, RkgKvaAlign(Bo->Size)) : VA_E_NOMEM;
    if (Rc != VA_OK) {
      St = STATUS_INSUFFICIENT_RESOURCES;
      if (InterlockedIncrement(&NoSpaceSeen) == 1) {
        GpuLog('W', "vm: map %llx bytes into the MCU window [%llx, %llx) refused: %s (va rc %d, %llu mapping(s) in the "
               "window) -> STATUS_INSUFFICIENT_RESOURCES; later occurrences of this reason are only counted", Bo->Size,
               RKG_MCU_WIN_BASE, RKG_MCU_WIN_LIMIT, (A == NULL) ? "allocator not allocated" : "no free range",
               Rc, (A != NULL) ? A->Used.Count : 0ull);
      }
    } else {
      St = RkgMcuUpdate(Eng, K->Node.Start, Bo->Size, Bo, Flags, (BOOLEAN)(C.Hw == RKG_VMHW_OK));
      if (!NT_SUCCESS(St)) {
        VaAllocRelease(A, &K->Node);
      }
    }
    RkgLockRelease(&Eng->McuWinLock);
    RkgVmHwExit(Eng, &C);
  } else {
    // 本进程的内核对象预留区
    PRKG_PROCESS P = Vm->Process;
    VA_ALLOC    *A = (P != NULL) ? (VA_ALLOC *)P->ResvVaAlloc : NULL;
    BOOLEAN      Flushed = FALSE;

    St = STATUS_INSUFFICIENT_RESOURCES;
    Rc = VA_E_NOSPACE;
    if (A != NULL) {
      RkgVmHwEnter(Eng, FALSE, &C);
      if (C.Hw == RKG_VMHW_STALE) {
        St = STATUS_DEVICE_NOT_READY;
        RkgVmHwNote(RKG_VMOP_MAP_RESV, &C, Vm->Id, Vm->AsId, 0, Bo->Size,
                    "-> STATUS_DEVICE_NOT_READY, the caller treats it as an allocation failure");
        RkgVmHwExit(Eng, &C);
        goto MapKernelFail;
      }
      RkgLockAcquire(&P->ProcessLock);
      if (!Vm->Destroyed && P->LeafCount == RKG_RESV_LEAVES) {
        Rc = VaAllocTake(A, &K->Node, Bo->Size, RkgKvaAlign(Bo->Size));
      }
      if (Rc == VA_OK) {
        RkgVmResvWrite(P, K->Node.Start, Bo->Size, Bo, Flags);
        GpuBarrier();                                // dsb sy：叶表 PTE 写完、AS 命令之前
        St = RkgVmAsFlushLocked((RKG_VM_X *)Vm, &C, K->Node.Start, Bo->Size, &Flushed);
        if (!NT_SUCCESS(St)) {
          RkgVmResvWrite(P, K->Node.Start, Bo->Size, NULL, 0);
          GpuBarrier();
          VaAllocRelease(A, &K->Node);
        }
      }
      RkgLockRelease(&P->ProcessLock);
      RkgVmHwExit(Eng, &C);
    }
    if (!NT_SUCCESS(St)) {
      GpuLog('E', "vm: %u map kernel object (%llx bytes) into the kernel reservation of process %p failed: 0x%08x (vm %s, "
             "leaves %u, va rc %d)", Vm->Id, Bo->Size, P, St, Vm->Destroyed ? "destroyed" : "live",
             (P != NULL) ? P->LeafCount : 0, Rc);
    } else {
      RkgDiagCountPg(Eng->Dev, RKG_PGC_KOBJ_MAP);
      GpuLog('D', "vm: %u kernel object %llx bytes -> kernel va %llx flags %x%s", Vm->Id, Bo->Size, K->Node.Start, Flags,
             Flushed ? " (AS flushed)" : "");
    }
  }
MapKernelFail:
  if (!NT_SUCCESS(St)) {
    // 所有失败路径（含两条 goto 与 MCU 窗口）在这里统一计一次 kobj_fail，避免正常失败路径重复计数
    RkgDiagCountPg(Eng->Dev, RKG_PGC_KOBJ_FAIL);
    ExFreePoolWithTag(K, RKG_POOL_TAG);
    return St;
  }
  RkgBoGet(Bo);
  K->Bo = Bo;
  K->Flags = Flags;
  K->DeferNext = NULL;
  *GpuVa = K->Node.Start;
  return STATUS_SUCCESS;
}

// 引擎 OFF 时拆 MCU 窗口的内核 BO 只改内存里的 AS0 表。此时 FW_UNLOAD / FW_LOAD / 拆除（ReleaseHardware、D0Exit）可以并发
// （引擎 OFF 不拦），它们持 CtlLock 执行 GpuFwRelease（RtlZeroMemory(&Dev->Mmu) 连 Ops.TableCpu 一起清零，McuPtClearPte
// 经空函数指针调用会蓝屏）、GpuPoolReset/GpuMmuInit（池页被新固件段或新页表重用，往旧表路径写 0 会改坏新装的固件）、
// GpuPoolFree（释放池后写入已释放内存）。因此，这种情形下拆窗口要先持 CtlLock（L1，PASSIVE，在 HwGate 之前取得）。
// 不能无条件取得：引擎停止（engine.c RkgEngineStopLocked）持 CtlLock 期间，调度线程退出前的释放链、持 Eng->Rundown 的
// GROUP_CREATE 失败路径都会走到这里，一直等待 CtlLock 会与停止流程互锁；复位线程（RESETTING）本身持着 CtlLock（不可重入）。
// 上述改表操作只在"State == OFF 且持 CtlLock"时执行，而停止流程从置 OFF 到释放 CtlLock 之间 SchedThread 一直非 NULL
// （RkgStopSchedThread 等线程退出后才清），所以：State ≠ OFF 或 SchedThread ≠ NULL 时该操作不会执行，无需取得；
// 否则带超时循环取得（每轮重查条件，等待期间 START 启动也能退出）。返回 TRUE 表示已取得，调用者负责释放。
// 残余窗口（仅记录）：读到 SchedThread ≠ NULL 后停止流程恰好收尾放锁、紧接着又来一个 FW_UNLOAD，需要人工命令落在几微秒内。
#define RKG_MCU_CTL_POLL_MS 10u

static BOOLEAN
RkgMcuWinCtlAcquire (PRKG_ENGINE Eng)
{
  LARGE_INTEGER Timeout;                             // 相对 100 ns（KeWaitForSingleObject 的超时）

  Timeout.QuadPart = -10000LL * RKG_MCU_CTL_POLL_MS;
  for (;;) {
    if (Eng->State != RKGPU_ENGINE_OFF || Eng->SchedThread != NULL) {
      return FALSE;
    }
    // RkgLockAcquireTimeout 返回 BOOLEAN（仅 STATUS_SUCCESS 视为取得）；
    // 超时后继续下一轮直到退出条件成立（不把超时视为已持有）
    if (RkgLockAcquireTimeout(&Eng->Dev->CtlLock, &Timeout)) {
      return TRUE;
    }
  }
}

// 解除内核 BO 的映射（gem.c RkgKboDestroy 调）。TLB 失效之后才放 BO 引用；失效不了时整条挂延迟链（RkgVmKmapDefer），
// 页留到 RkgVmReleaseAllAs 收回全部 AS 之后再放。
//   Vm == NULL：MCU 内核窗口。清 PTE、还 VA；可写硬件时前后 LOCK/UNLOCK，LOCK 失败或 GPU 可能仍在运行时页挂链。
//   Vm != NULL：本进程的内核对象预留区。清叶表 PTE → dsb →（VM 占硬件上活的 AS 时）LOCK/UNLOCK → 还 VA。VA 可以当场还：
//     新映射在这段 VA 上会再做一次 LOCK/UNLOCK，或在复位之后、AS 重新启用时才可见；TLB 失效不了时只把页挂链。
//     进程已 DestroyProcess 也照拆（叶表随进程对象留到 VM 最后一个引用）。
_Use_decl_annotations_
VOID
RkgVmUnmapKernel (PRKG_ENGINE Eng, RKG_VM *Vm, ULONG64 GpuVa, ULONG64 Size)
{
  RKG_KMAP    *K = NULL;
  VA_NODE     *N;
  BOOLEAN      Defer = FALSE;
  RKG_VMHW_CTX C;

  if (Vm == NULL) {
    VA_ALLOC *A;
    BOOLEAN   Ctl = RkgMcuWinCtlAcquire(Eng);      // 见上（L1 在 HwGate 之前）

    RkgVmHwEnter(Eng, TRUE, &C);
    RkgLockAcquire(&Eng->McuWinLock);
    A = (VA_ALLOC *)Eng->McuWinAlloc;
    N = (A != NULL) ? VaTreeLookup(&A->Used, GpuVa) : NULL;
    if (N != NULL && N->Start == GpuVa) {
      NTSTATUS St;

      K = CONTAINING_RECORD(N, RKG_KMAP, Node);
      St = RkgMcuUpdate(Eng, GpuVa, K->Node.Size, NULL, 0, (BOOLEAN)(C.Hw == RKG_VMHW_OK));
      Defer = (BOOLEAN)(C.Hw == RKG_VMHW_STALE || !NT_SUCCESS(St));
      if (C.Hw != RKG_VMHW_OK) {
        RkgVmHwNote(RKG_VMOP_UNMAP_MCU, &C, 0, 0, GpuVa, K->Node.Size,
                    (C.Hw == RKG_VMHW_STALE) ? "the PTE is cleared, the pages wait for the reset / engine stop"
                                             : "the PTE is cleared, the pages are returned now");
      }
      VaAllocRelease(A, &K->Node);
    }
    RkgLockRelease(&Eng->McuWinLock);
    RkgVmHwExit(Eng, &C);
    if (Ctl) {
      RkgLockRelease(&Eng->Dev->CtlLock);
    }
  } else {
    // 本进程的内核对象预留区
    PRKG_PROCESS P = Vm->Process;
    VA_ALLOC    *A = (P != NULL) ? (VA_ALLOC *)P->ResvVaAlloc : NULL;
    BOOLEAN      Flushed = FALSE;

    if (A != NULL) {
      RkgVmHwEnter(Eng, FALSE, &C);
      RkgLockAcquire(&P->ProcessLock);
      N = VaTreeLookup(&A->Used, GpuVa);
      if (N != NULL && N->Start == GpuVa) {
        NTSTATUS St;

        K = CONTAINING_RECORD(N, RKG_KMAP, Node);
        RkgVmResvWrite(P, GpuVa, K->Node.Size, NULL, 0);
        GpuBarrier();                                // dsb sy：清完 PTE、AS 命令之前
        St = RkgVmAsFlushLocked((RKG_VM_X *)Vm, &C, GpuVa, K->Node.Size, &Flushed);   // 失败已排复位
        Defer = (BOOLEAN)!NT_SUCCESS(St);
        if (C.Hw != RKG_VMHW_OK && Flushed) {
          RkgVmHwNote(RKG_VMOP_UNMAP_RESV, &C, Vm->Id, Vm->AsId, GpuVa, K->Node.Size,
                      "the PTE is cleared and the VA returned, the pages wait for the reset / engine stop");
        }
        VaAllocRelease(A, &K->Node);
      }
      RkgLockRelease(&P->ProcessLock);
      RkgVmHwExit(Eng, &C);
    }
    if (K != NULL) {
      RkgDiagCountPg(Eng->Dev, RKG_PGC_KOBJ_UNMAP);
    }
  }
  if (K == NULL) {
    GpuLog('E', "vm: unmap kernel va=%016llx size=%llx: no such kernel mapping (vm %u)", GpuVa, Size,
           (Vm != NULL) ? Vm->Id : 0);
    return;
  }
  if (K->Node.Size != Size) {
    GpuLog('W', "vm: unmap kernel va=%016llx: size %llx, mapped %llx", GpuVa, Size, K->Node.Size);
  }
  if (Defer) {
    RkgVmKmapDefer(Eng, K);
    return;
  }
  RkgBoPut(K->Bo);                                   // 解映射且 TLB 失效之后才释放
  ExFreePoolWithTag(K, RKG_POOL_TAG);
}

// ---- 映射变更表（页错误的归属行） ------------------------------------------------------------------------------------
// 无参考：panthor 的页错误处理只打印故障状态与地址（panthor_mmu.c 的 panthor_mmu_irq_handler），不记映射历史。
// 本驱动的页表归 VidMm，出错地址属于哪个分配、何时映射与解除，只能由驱动在执行叶级更新时自己记下。

// 归属行在每次设备启动之后的前 RKG_PF_HIST_FIRST 次页错误写 'W'（Parameters\PfFirst 非 0 时取它的值）；之后只计数，
// 每 64 次写一行 'D'（行里的 #n 是计数）。计数随驱动加载归零，重启 GPU 设备会重新加载驱动。
static volatile LONG RkgVmFaultHistSeq;

_Use_decl_annotations_
VOID
RkgVmMapHistNote (RKG_VM *Vm, ULONG64 Va, ULONG64 Size, BOOLEAN Map, ULONG AllocSeq)
{
  RKG_VM_X        *X = (RKG_VM_X *)Vm;
  RKG_PFS_HIST_REC R;
  KIRQL            Irql;

  R.Va = Va;
  R.End = Va + Size;
  R.Time100ns = GpuNow100ns();
  R.AllocSeq = AllocSeq;
  // 节点 0 最近一次上报 DMA_COMPLETED 的号，读法同 ddi.c（Interlocked 读）
  R.Fence = (uint32_t)InterlockedCompareExchange(&Vm->Eng->Dev->LastCompletedFenceId, 0, 0);
  R.Unmap = Map ? 0u : 1u;
  R.Reserved = 0u;
  KeAcquireSpinLock(&X->HistLock, &Irql);
  (VOID)RkgPfsHistPush(&X->Hist, &R);
  if (R.Unmap != 0u) {
    (VOID)RkgPfsUnmapPush(&X->Unmaps, &R);
  }
  KeReleaseSpinLock(&X->HistLock, Irql);
}

// 页错误的归属行：出错地址在该 VM 映射变更表里的现状，与解除映射表里覆盖它的最近一次解除。调用者持 VM 引用、不持 AsLock
// 与 HwGate（PASSIVE）。在表锁下只调查表的纯函数并拷出两条记录、两张表最旧一条的时刻与条数，放锁之后写行。时刻按毫秒写
// 开机以来的值（GpuNow100ns / 10000，与日志行首的秒数同一个钟）。最近一次解除只查解除映射表：映射变更表里的解除它都有，
// 而且覆盖得更久；查不到时只在表里是 VM 建立以来的全部解除时才写 never unmapped，否则写明查过多少次解除、最旧到哪个时刻。
static VOID
RkgVmFaultHistLog (RKG_VM *Vm, ULONG64 Va)
{
  RKG_VM_X        *X = (RKG_VM_X *)Vm;
  RKG_PFS_HIST_REC Cur;
  RKG_PFS_HIST_REC Unm;
  ULONG64          OldestMs = 0;
  ULONG64          UnmOldestMs = 0;
  ULONG64          UnmTotal;
  ULONG            Count;
  ULONG            UnmCount;
  int32_t          Li;
  int32_t          Ui;
  int32_t          Oi;
  int32_t          Uj;
  int32_t          Uo;
  KIRQL            Irql;
  CHAR             Now[160];
  CHAR             Last[200];
  LONG             Nth = InterlockedIncrement(&RkgVmFaultHistSeq);
  LONG             First = (LONG)RkgPfFirstLimit(Vm->Eng, RKG_PF_HIST_FIRST);

  if (Nth > First && (Nth % 64) != 0) {
    return;                                          // 只计数
  }
  RtlZeroMemory(&Cur, sizeof(Cur));
  RtlZeroMemory(&Unm, sizeof(Unm));
  KeAcquireSpinLock(&X->HistLock, &Irql);
  RkgPfsHistFind(&X->Hist, Va, &Li, &Ui);            // Ui 不用：同一次解除在解除映射表里也有
  Oi = RkgPfsHistOldest(&X->Hist);
  Count = X->Hist.Count;
  Uj = RkgPfsUnmapFind(&X->Unmaps, Va);
  Uo = RkgPfsUnmapOldest(&X->Unmaps);
  UnmCount = X->Unmaps.Count;
  UnmTotal = X->Unmaps.Total;
  if (Li >= 0) {
    Cur = X->Hist.Rec[Li];
  }
  if (Uj >= 0) {
    Unm = X->Unmaps.Rec[Uj];
  }
  if (Oi >= 0) {
    OldestMs = X->Hist.Rec[Oi].Time100ns / 10000u;
  }
  if (Uo >= 0) {
    UnmOldestMs = X->Unmaps.Rec[Uo].Time100ns / 10000u;
  }
  KeReleaseSpinLock(&X->HistLock, Irql);

  if (Li < 0) {
    (VOID)RtlStringCbPrintfA(Now, sizeof(Now), "no mapping change covers it in the last %lu changes (oldest at %llu ms)", Count,
                             OldestMs);
  } else if (Cur.Unmap == 0u) {
    (VOID)RtlStringCbPrintfA(Now, sizeof(Now), "mapped by alloc #%lu [%llx, %llx) at %llu ms", Cur.AllocSeq, Cur.Va, Cur.End,
                             Cur.Time100ns / 10000u);
  } else {
    (VOID)RtlStringCbPrintfA(Now, sizeof(Now), "not mapped");
  }
  if (Uj >= 0) {
    (VOID)RtlStringCbPrintfA(Last, sizeof(Last), "last unmapped at %llu ms (alloc #%lu [%llx, %llx), last completed fence %lu)",
                             Unm.Time100ns / 10000u, Unm.AllocSeq, Unm.Va, Unm.End, Unm.Fence);
  } else if (UnmTotal <= RKG_PFS_UNMAP_LEN) {
    (VOID)RtlStringCbPrintfA(Last, sizeof(Last), "never unmapped since the vm was created (%llu unmap(s) recorded)", UnmTotal);
  } else {
    (VOID)RtlStringCbPrintfA(Last, sizeof(Last), "not unmapped in the last %lu unmaps (oldest at %llu ms)", UnmCount, UnmOldestMs);
  }
  GpuLog((Nth <= First) ? 'W' : 'D', "vm: fault va %llx in vm %u: %s; %s (fault line #%ld)", Va, Vm->Id, Now, Last, Nth);
}

// ---- 页错误的现场扫描（Parameters\PfScan，缺省关） -----------------------------------------------------------------
// 无参考：panthor 的页错误处理只打印故障状态与地址。用途：出错地址不属于任何映射、形同数据时，找出这个值存在进程的哪一块
// GPU 可见内存里，以及出错那一刻各队列与分块堆的状态。每次页错误写一组 pfscan #<n> 行，每行自带 vm 与出错地址：
//   1. pfscan #n cs<k>      停用地址空间之前，该 VM 在槽上的每条队列的现场（group.c 的 RkgGroupPfSceneLog）；
//   2. pfscan #n:           状态字的解码；出错地址是哨兵值时写明来处；
//   3. pfscan #n hit <i>    进程全部映射里低 48 位落在出错地址 ±RKG_PFS_SCAN_NEAR 的 64 位字（高 16 位不比，依据见
//                           pfscene.h 的 RKG_PFS_PLR_PTR_MASK 一段）：所在地址、归属（用户分配的序号与区间，或内核缓冲
//                           与分块堆的块）与块内偏移，随后是所在的 64 字节行与前后各一行；
//   4. pfscan #n hits <数>  命中总数与扫描的页数；
//   5. pfscan #n heap …     每个分块堆的上下文与各块头（heap.c 的 RkgHeapPfLog）。
// 第 2～5 步在停用地址空间、放掉 AsLock 与 HwGate 之后做：扫描按物理地址读内存，不依赖地址空间的状态；停用时已清过
// GPU 缓存，GPU 写过的内容已在内存里；持着 AsLock 与 HwGate 读几百兆字节会挡住别的进程换入地址空间。扫描在调度线程里
// 进行，期间不处理别的事件，至多读 RKG_VM_PFSCAN_MAX_PAGES 页。
// 只做每次设备启动之后的前 RKG_PF_DUMP_MAX 次页错误（Parameters\PfFirst 非 0 时取它的值），之后只在第一次超出时写一行。
#define RKG_VM_PFSCAN_MAX_PAGES  262144u             // 至多读 1 GiB
static volatile LONG RkgVmPfScanSeq;                 // 本次设备启动以来登记过现场扫描的页错误数（AS0 的不算）
static volatile LONG RkgVmPfScanOverLogged;

typedef struct _RKG_VM_PFSCAN {
  ULONG64 FaultVa;
  ULONG   Hits;                                      // 命中总数（含没有记下的）
  ULONG64 HitVa[RKG_PFS_SCAN_HITS_MAX];
  ULONG64 HitWord[RKG_PFS_SCAN_HITS_MAX];
} RKG_VM_PFSCAN;

// RkgPagingGpuScan 的回调：一页 512 个字
static VOID
RkgVmPfScanPage (PVOID Arg, ULONG64 Va, const ULONG64 *Words)
{
  RKG_VM_PFSCAN *C = (RKG_VM_PFSCAN *)Arg;
  uint32_t       Idx[RKG_PFS_SCAN_HITS_MAX];
  uint32_t       n = RkgPfsScanWords(Words, 512u, C->FaultVa, Idx, RKG_PFS_SCAN_HITS_MAX);
  uint32_t       k;

  for (k = 0; k < n && k < RKG_PFS_SCAN_HITS_MAX && C->Hits + k < RKG_PFS_SCAN_HITS_MAX; k++) {
    C->HitVa[C->Hits + k] = Va + (ULONG64)Idx[k] * 8u;
    C->HitWord[C->Hits + k] = Words[Idx[k]];
  }
  C->Hits += n;
}

// 命中地址的归属，写进 Out（英文，进日志）。内核对象预留区里的地址先问分块堆，再查内核映射的树；其余地址查映射变更表。
static VOID
RkgVmPfScanOwner (RKG_VM *Vm, ULONG64 Va, _Out_writes_z_(Size) PCHAR Out, ULONG Size)
{
  RKG_VM_X    *X = (RKG_VM_X *)Vm;
  PRKG_PROCESS P = Vm->Process;
  VA_ALLOC    *A = (P != NULL) ? (VA_ALLOC *)P->ResvVaAlloc : NULL;

  if (A != NULL && Va >= A->Base && Va < A->Limit) {
    ULONG64  Start = 0;
    ULONG64  Len = 0;
    ULONG64  ChunkVa;
    ULONG    HeapId;
    ULONG    Seq;
    VA_NODE *N;

    if (RkgHeapPfFind(Vm, Va, &HeapId, &Seq, &ChunkVa)) {
      (VOID)RtlStringCbPrintfA(Out, Size, "kbo heap %lu chunk seq %lu at %llx +%llx", HeapId, Seq, ChunkVa, Va - ChunkVa);
      return;
    }
    RkgLockAcquire(&P->ProcessLock);
    N = VaTreeLookup(&A->Used, Va);
    if (N != NULL) {
      Start = N->Start;
      Len = N->Size;
    }
    RkgLockRelease(&P->ProcessLock);
    if (Len != 0) {
      (VOID)RtlStringCbPrintfA(Out, Size, "kbo [%llx, %llx) +%llx (kernel buffer, not a tiler heap chunk)", Start, Start + Len,
                               Va - Start);
    } else {
      (VOID)RtlStringCbPrintfA(Out, Size, "kernel object reservation [%llx, %llx), no kernel buffer covers it", A->Base, A->Limit);
    }
  } else {
    RKG_PFS_HIST_REC Cur;
    int32_t          Li;
    int32_t          Ui;
    KIRQL            Irql;

    RtlZeroMemory(&Cur, sizeof(Cur));
    KeAcquireSpinLock(&X->HistLock, &Irql);
    RkgPfsHistFind(&X->Hist, Va, &Li, &Ui);
    if (Li >= 0) {
      Cur = X->Hist.Rec[Li];
    }
    KeReleaseSpinLock(&X->HistLock, Irql);
    if (Li >= 0 && Cur.Unmap == 0u) {
      (VOID)RtlStringCbPrintfA(Out, Size, "user alloc #%lu [%llx, %llx) +%llx", Cur.AllocSeq, Cur.Va, Cur.End, Va - Cur.Va);
    } else {
      (VOID)RtlStringCbPrintfA(Out, Size, "user mapping (not in the last %u mapping changes)", RKG_PFS_HIST_LEN);
    }
  }
}

// 第 2～5 步。调用者持 VM 引用，不持锁；PASSIVE（调度线程）。
static VOID
RkgVmPfScan (RKG_VM *Vm, ULONG Nth, const RKG_FAULT_INFO *F)
{
  RKG_PFS_FAULT_SRC S;
  RKG_VM_PFSCAN     C;
  CHAR              Note[96];
  CHAR              Owner[160];
  PCSTR             Why = "ok";
  PVOID             Walk = NULL;
  BOOLEAN           Trunc = FALSE;
  ULONG64           T0;
  uint32_t          Kind;
  uint32_t          Id;
  uint32_t          Off;
  ULONG             Pages;
  ULONG             Shown;
  ULONG             i;
  LONG              k;

  RkgPfsFaultDecode(F->Status, &S);
  Kind = RkgPfsPoisonDecode(F->Addr, &Id, &Off);
  Note[0] = '\0';
  if (Kind == RKG_PFS_POISON_HEAP) {
    (VOID)RtlStringCbPrintfA(Note, sizeof(Note), "; the fault va is a tiler heap chunk sentinel: chunk seq %u offset 0x%x", Id, Off);
  } else if (Kind == RKG_PFS_POISON_POOL) {
    (VOID)RtlStringCbPrintfA(Note, sizeof(Note), "; the fault va is a PanVK pool sentinel: pool id 0x%02x offset 0x%x", Id, Off);
  }
  GpuLog('W', "pfscan #%lu: vm %u AS%lu fault va %llx status %08x: core %u (%s) utlb %u requester %u (%s) access %s exception "
         "0x%02x level %u%s", Nth, Vm->Id, F->As, F->Addr, F->Status, S.Core, RkgPfsCoreTypeName(S.Core), S.Utlb, S.Requester,
         RkgPfsRequesterName(&S), RkgPfsAccessName(S.Access), S.Exception, S.Level, Note);

  RtlZeroMemory(&C, sizeof(C));
  C.FaultVa = F->Addr;
  if (Vm->Destroyed || Vm->Process == NULL) {
    Why = "the process was destroyed before the scan";
  } else {
    Walk = RkgPagingGpuReadOpen(Vm->Process, &Why);  // VM 引用保活进程对象
  }
  if (Walk == NULL) {
    GpuLog('W', "pfscan #%lu hits: not scanned (vm %u fault va %llx): %s", Nth, Vm->Id, F->Addr, Why);
  } else {
    T0 = GpuNow100ns();
    Pages = RkgPagingGpuScan(Walk, RKG_VM_PFSCAN_MAX_PAGES, RkgVmPfScanPage, &C, &Trunc);
    T0 = (GpuNow100ns() - T0) / 10000u;
    Shown = (C.Hits < RKG_PFS_SCAN_HITS_MAX) ? C.Hits : RKG_PFS_SCAN_HITS_MAX;
    for (i = 0; i < Shown; i++) {
      ULONG64 Line = C.HitVa[i] & ~(ULONG64)(RKG_PFS_LINE_BYTES - 1u);
      ULONG64 Low = C.HitWord[i] & RKG_PFS_VA_MASK;  // 按低 48 位比中的（RkgPfsScanMatch），差也按低 48 位算

      RkgVmPfScanOwner(Vm, C.HitVa[i], Owner, sizeof(Owner));
      GpuLog('W', "pfscan #%lu hit %lu: va %llx = %016llx (vm %u fault va %llx, fault va - low 48 bits = %s0x%llx) in %s", Nth,
             i, C.HitVa[i], C.HitWord[i], Vm->Id, F->Addr, (Low <= F->Addr) ? "" : "-",
             (Low <= F->Addr) ? F->Addr - Low : Low - F->Addr, Owner);
      for (k = -1; k <= 1; k++) {                    // 所在行与前后各一行
        ULONG64 V[RKG_PFS_LINE_WORDS];
        ULONG64 At = (k < 0) ? Line - RKG_PFS_LINE_BYTES : Line + (ULONG64)k * RKG_PFS_LINE_BYTES;

        if (k < 0 && Line < RKG_PFS_LINE_BYTES) {
          continue;
        }
        if (RkgPagingGpuRead(Walk, At, V, RKG_PFS_LINE_BYTES) == RKG_PFS_LINE_BYTES) {
          GpuLog('W', "pfscan #%lu hit %lu line %llx: %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx", Nth, i, At,
                 V[0], V[1], V[2], V[3], V[4], V[5], V[6], V[7]);
        } else {
          GpuLog('W', "pfscan #%lu hit %lu line %llx: not mapped", Nth, i, At);
        }
      }
    }
    GpuLog('W', "pfscan #%lu hits %lu (vm %u fault va %llx: words whose low 48 bits are within 0x%llx of it, %lu shown, %lu "
           "page(s) scanned in %llu ms%s)", Nth, C.Hits, Vm->Id, F->Addr, RKG_PFS_SCAN_NEAR, Shown, Pages, T0,
           Trunc ? ", stopped at the page limit" : "");
    RkgPagingGpuReadClose(Walk);
  }
  RkgHeapPfLog(Vm, "pfscan", Nth, F->Addr);
}

// 开关 PfScan 关时（缺省），每次设备启动的前 RKG_PF_HEAP_FIRST 次页错误（Parameters\PfFirst 非 0 时取它的值）各写一组
// pfheap #<n> 堆行（heap.c 的 RkgHeapPfLog），此后只在第一次超出时写一行、其余只计数。取 4 次的理由：与命令流转储的
// 缺省次数（RKG_PF_DUMP_MAX）相同，同一次页错误的 pfdump 与堆行都在；一组只有"每个堆一行上下文 + 每块一行块头"
// （开发板实测 3 块的堆是 4 行），不扫内存，4 组不到 20 行。开关开时堆行随现场扫描写成 pfscan #<n> heap，这里不重复。
C_ASSERT(RKG_PF_HEAP_FIRST == RKG_PF_DUMP_MAX);
static volatile LONG RkgVmPfHeapSeq;                 // 本次设备启动以来 PfScan 关时到这里的页错误数
static volatile LONG RkgVmPfHeapOverLogged;

static VOID
RkgVmPfHeapLog (PRKG_ENGINE Eng, RKG_VM *Vm, ULONG64 FaultVa)
{
  LONG  Nth = InterlockedIncrement(&RkgVmPfHeapSeq);
  ULONG Limit = RkgPfFirstLimit(Eng, RKG_PF_HEAP_FIRST);

  if (Nth > (LONG)Limit) {
    if (InterlockedExchange(&RkgVmPfHeapOverLogged, 1) == 0) {
      GpuLog('I', "pfheap: only the first %lu page fault(s) of each device start log the tiler heaps (PfFirst %lu); page fault "
             "#%ld in vm %u and later ones are only counted", Limit, Eng->PfFirst, Nth, Vm->Id);
    }
    return;
  }
  RkgHeapPfLog(Vm, "pfheap", (ULONG)Nth, FaultVa);
  GpuLog('W', "pfheap #%ld done (vm %u fault va %llx)", Nth, Vm->Id, FaultVa);
}

// ---- 页错误（panthor_mmu_irq_handler :1862） ------------------------------------------------------------
// 处置次序在 group.c 的 RkgSchedHandleMmuFaults；本节只读现场、关 AS、写归属与扫描行（原型与锁的前提在 vmfault.h）。

// 处置的第一道判定（RkgSchedHandleMmuFaults 取 HwGate 共享之后调）：引擎已停（AS 已全部收回）或硬件不可访问时不处理。
_Use_decl_annotations_
BOOLEAN
RkgVmFaultHwOk (PRKG_ENGINE Eng)
{
  return (BOOLEAN)(RkgVmEngineRunning(Eng) && RkgVmHwOk(Eng));
}

// 现场扫描的第 1 步（Parameters\PfScan，缺省关；关时这一段只清 ScanVm[]）：在停用出错的地址空间之前写各队列的现场。
// 先在 AsLock 下取出错的 VM 并加引用，放掉 AsLock 再读队列现场：读现场要取 SchedLock，而锁序是 SchedLock 在 AsLock 之外。
// 调用者持 HwGate 共享。
_Use_decl_annotations_
VOID
RkgVmFaultScanVms (PRKG_ENGINE Eng, ULONG AsBits, RKG_VM **ScanVm)
{
  ULONG As;

  RtlZeroMemory(ScanVm, GPU_AS_COUNT * sizeof(ScanVm[0]));
  if (Eng->PfScan != 0 && (AsBits & ~1u) != 0) {
    RkgLockAcquire(&Eng->AsLock);
    for (As = 1; As < GPU_AS_COUNT; As++) {
      if ((AsBits & (1u << As)) != 0 && Eng->As[As].Vm != NULL && RkgVmTryGet(Eng->As[As].Vm)) {
        ScanVm[As] = Eng->As[As].Vm;
      }
    }
    RkgLockRelease(&Eng->AsLock);
  }
}

// 现场扫描第 1 步里单个 AS 的登记：返回 pfscan #n 的 n 并读出错地址；超过本次设备启动的上限时只在第一次写一行、返回 0
// （不读寄存器，引用留给调用者在末尾放）。调用者持 HwGate 共享、不持 AsLock。
_Use_decl_annotations_
ULONG
RkgVmPfScanClaim (PRKG_ENGINE Eng, RKG_VM *Vm, ULONG As, PULONG64 FaultVa)
{
  LONG Nth;

  *FaultVa = 0;
  Nth = InterlockedIncrement(&RkgVmPfScanSeq);
  if (Nth > (LONG)RkgPfFirstLimit(Eng, RKG_PF_DUMP_MAX)) {
    if (InterlockedExchange(&RkgVmPfScanOverLogged, 1) == 0) {
      GpuLog('I', "pfscan: only the first %lu page fault(s) of each device start are scanned (PfFirst %lu); page fault #%ld "
             "in vm %u and later ones are not", RkgPfFirstLimit(Eng, RKG_PF_DUMP_MAX), Eng->PfFirst, Nth, Vm->Id);
    }
    return 0;                                        // 引用留到调用者末尾放
  }
  *FaultVa = GpuRd64(Eng->Dev, AS_FAULTADDRESS(As));
  return (ULONG)Nth;
}

// 读现场、关 AS（AsLock 循环）。返回 Faulted[] 的个数。调用者持 HwGate 共享、不持 AsLock。
_Use_decl_annotations_
ULONG
RkgVmFaultsTake (PRKG_ENGINE Eng, ULONG AsBits, RKG_FAULT_INFO *Out, PULONG OutCount, RKG_VM **Faulted, PULONG FaultIdx)
{
  PGPU_DEVICE Dev = Eng->Dev;
  ULONG       Count = 0;
  ULONG       As;

  *OutCount = 0;
  RkgLockAcquire(&Eng->AsLock);
  for (As = 0; As < GPU_AS_COUNT; As++) {
    RKG_PFS_FAULT_SRC Src;
    ULONG             Bit = 1u << As;
    ULONG             Fs;
    ULONG64           Addr;
    RKG_VM           *Vm;

    if ((AsBits & Bit) == 0) {
      continue;
    }
    Fs = GpuRd(Dev, AS_FAULTSTATUS(As));
    Addr = GpuRd64(Dev, AS_FAULTADDRESS(As));
    Vm = Eng->As[As].Vm;
    // 解码同 panthor：[7:0] 异常类型，[9:8] 访问类型，bit10 decoder/slave，[31:16] source id。行尾是来源编号的细分
    // （核编号、微 TLB 位、内部请求者，表见 pfscene.h），离线读日志时不必再查表
    RkgPfsFaultDecode(Fs, &Src);
    if (Eng->PushTrace != 0) {
      // Parameters\PushTrace（缺省关）：行尾追加 GPU 时间戳，与 pushtrace 行和 PanVK 的 tiler_oom_diag 时间戳同一个计数器。
      // 板上脚本只按前缀匹配这一行，追加字段不破坏它们；关时走下面的原格式串，逐字节不变，也不读寄存器
      GpuLog('E', "vm: unhandled page fault in AS%u (vm %u) at va %016llx: status %08x (exception 0x%02x, access %u, %s, "
             "source 0x%04x); core %u (%s) utlb %u requester %u (%s) access %s; gpu timestamp %llu", As, (Vm != NULL) ? Vm->Id : 0,
             Addr, Fs, Fs & 0xFF, (Fs >> 8) & 3, (Fs & 0x400) ? "decoder" : "slave", Fs >> 16, Src.Core,
             RkgPfsCoreTypeName(Src.Core), Src.Utlb, Src.Requester, RkgPfsRequesterName(&Src), RkgPfsAccessName(Src.Access),
             RkgReadCounter64(Dev, RKG_GPU_TIMESTAMP));
    } else {
      GpuLog('E', "vm: unhandled page fault in AS%u (vm %u) at va %016llx: status %08x (exception 0x%02x, access %u, %s, "
             "source 0x%04x); core %u (%s) utlb %u requester %u (%s) access %s", As, (Vm != NULL) ? Vm->Id : 0, Addr, Fs, Fs & 0xFF,
             (Fs >> 8) & 3, (Fs & 0x400) ? "decoder" : "slave", Fs >> 16, Src.Core, RkgPfsCoreTypeName(Src.Core), Src.Utlb,
             Src.Requester, RkgPfsRequesterName(&Src), RkgPfsAccessName(Src.Access));
    }
    GpuWr(Dev, MMU_INT_BASE + INT_CLEAR, Bit);
    if (As == 0) {
      // AS0 故障 = MCU 故障 → 整机复位。先关掉 MMU 中断屏蔽的 AS0 位：固件仍会访问出错的地址，位开着就反复进中断
      // （panthor 对出错的 AS 同样关掉它的中断事件，复位之后重新打开）。此后固件启动、START、慢复位与 TDR 重启、
      // 硬件调度的引擎复位与温恢复都把这一位写回开。位已经关着时不再写行：复位之前到达的多次 AS0 故障只留一行。
      ULONG M = Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask;

      if ((M & 1u) != 0) {
        RkgMmuIrqSet(Eng, 0, FALSE);
        GpuLog('W', "vm: AS0 (MCU) page fault: AS0 fault interrupt masked until the engine is reset, restarted or resumed "
               "(MMU INT_MASK %08lx -> %08lx)", M, Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask);
      }
      Dev->PgHooks->ResetRequest(Eng, RKGPU_RESET_MCU_FAULT);
      continue;
    }
    if (*OutCount < GPU_AS_COUNT) {                  // 记录故障现场
      RKG_FAULT_INFO *F = &Out[*OutCount];
      PRKG_PROCESS    W = NULL;

      RtlZeroMemory(F, sizeof(*F));
      F->As = As;
      F->Status = Fs;
      F->Addr = Addr;
      F->VmId = (Vm != NULL) ? Vm->Id : 0;
      F->hDxgkProcess = (Vm != NULL && Vm->Process != NULL) ? Vm->Process->hDxgkProcess : NULL;
      // 肇事进程的归属快照（值拷贝；上报在锁外执行，指针活不到那时）。
      // Vm->Process 由本 VM 持引用，持 AsLock 时解引用安全；VM 属于宿主进程或没有进程时 Attr = 0。
      // 每虚拟机的页错误计数在工作者进程对象上，自增后的值随快按原样写入 pagefault 行（只进日志，不进 RKG_DIAG）。
      if (Vm != NULL) {
        RkgProcessVmAttr(Vm->Process, &F->Vm, &W);
        if (W != NULL) {
          F->Vm.Count = (ULONG)InterlockedIncrement(&W->VmFaults);
        }
      }
      (*OutCount)++;
    }
    if (Vm != NULL) {
      Vm->UnhandledFault = TRUE;
      Vm->PfFaultVa = Addr;                          // 命令流转储找出错地址的来源用（submit.c 的 RkgPfdTilerLog）
      ((RKG_VM_X *)Vm)->AsFaulted = TRUE;
      if (RkgVmTryGet(Vm)) {
        FaultIdx[Count] = *OutCount - 1;
        Faulted[Count++] = Vm;
      }
    }
    // CPU 事件：这个 VM 所属进程的页错误（目标 = 进程指针，只比较；Vm->Process 由本 VM 持引用，AsLock 下取是安全的）。
    // 取不到进程时不置位——没有可匹配的目标（RkgCpuEvPost 对"目标不明的非全部种类"直接返回）。
    RkgCpuEvPost(Dev, (Vm != NULL) ? Vm->Process : NULL, RKG_CPUEV_KIND_PAGE_FAULT, 0);
    (VOID)RkgAsDisable(Eng, As, RKG_ASOFF_WHY_PAGE_FAULT);   // 关掉这个 AS，让该 VM 上的作业出错；之后新组激活时重新启用
  }
  RkgLockRelease(&Eng->AsLock);
  return Count;
}

// 一个故障 VM 的诊断行。ScanNth：本次现场扫描第 1 步登记过、且此刻该 AS 上仍是同一个 VM 时是 pfscan #n 的 n，否则 0
// （调用者按 ScanVm[] / ScanNth[] 判）。调用者不持 AsLock 与 HwGate、持 VM 引用（PASSIVE）。
_Use_decl_annotations_
VOID
RkgVmFaultDiag (PRKG_ENGINE Eng, RKG_VM *Vm, const RKG_FAULT_INFO *F, ULONG ScanNth)
{
  // 归属行：出错地址在该 VM 映射变更表里的现状。放掉 AsLock 与 HwGate 之后读（持 VM 引用），表锁不与 AsLock 嵌套；
  // 只读表、写一行日志，不改故障处理的结果与次序。
  RkgVmFaultHistLog(Vm, F->Addr);
  // 现场扫描的第 2～5 步：在杀组之前（杀组之后用户态可能立刻释放内存）、不持锁。只在本次第 1 步登记过、且此刻该 AS
  // 上仍是同一个 VM 时做
  if (ScanNth != 0) {
    RkgVmPfScan(Vm, ScanNth, F);
    GpuLog('W', "pfscan #%lu done (vm %u fault va %llx)", ScanNth, Vm->Id, F->Addr);
  } else if (Eng->PfScan == 0) {
    RkgVmPfHeapLog(Eng, Vm, F->Addr);                // 缺省的堆现场：只读上下文与块头，不扫内存
  }
}

// ---- IOCTL ------------------------------------------------------------------------------------------------------------

// panthor_ioctl_vm_get_state（:1463）。Vm 由调用方（escape.c）按 hDevice → RKG_DEVICE.hKmdProcess → RKG_PROCESS.Vm 取得，
// 并在调用期间持引用（RkgVmGet/Put 包住）；vm_id 入参字段保留，非 0 时返回 EINVAL（调用方填 0）。
// 只读簿记、不访问引擎，也不持锁。VM 没有转为不可用的条件：页表归 VidMm，用户 AS 的页错误只杀该 VM 的组、
// 下次激活时重新启用 AS，所以 VM_GET_STATE 恒返回 USABLE。
_Use_decl_annotations_
NTSTATUS
RkgVmEscGetState (_In_ RKG_VM *Vm, _Inout_ struct rkgpu_panthor_vm_get_state *Args)
{
  static LONG BadIdSeen;

  if (Args->vm_id != 0) {
    LONG N = InterlockedIncrement(&BadIdSeen);

    GpuLog((N == 1) ? 'W' : 'D', "vm: VM_GET_STATE on vm %u refused: vm_id %u must be 0 (one VM per process) -> "
           "STATUS_INVALID_PARAMETER (refusal %ld)", Vm->Id, Args->vm_id, N);
    return STATUS_INVALID_PARAMETER;                   // EINVAL：保留字段必须 0
  }
  Args->state = RKGPU_PANTHOR_VM_STATE_USABLE;
  return STATUS_SUCCESS;
}

// ---- 只读走 GPU 页表（0xE02 PT_WALK 与视频页错误的读回诊断共用） ----------------------------------------------------
// 按物理地址用 MmCopyMemory(MM_COPY_MEMORY_PHYSICAL) 逐级读 8 字节描述符；VidMm 的各级表只有物理地址。只读、不改任何表。
// 调用方是 escape.c 的 RkgEscPtWalk（Escape 0xE02）与 vid_reset.c 的视频页错误读回（vidPfWalkVsi、vidPfWalk）。

// [Pa, Pa+Bytes) 是否整段落在 Windows 管的物理内存里（MmGetPhysicalMemoryRanges 的表，以全 0 项结尾）。
// 不在 → 不读：PTE 地址单位判错时表描述符里的 PA 是错的，可能落在 MMIO 或固件保留区（读安全区会外部中止）——这恰是走表
// 要查的情形，所以每一级先核对再读【推断：UEFI 保留区不进 Windows 物理内存表】。PASSIVE。
static BOOLEAN
RkgVmPaIsRam (_In_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 Pa, _In_ ULONG Bytes)
{
  for (; Ram->BaseAddress.QuadPart != 0 || Ram->NumberOfBytes.QuadPart != 0; Ram++) {
    ULONG64 Base = (ULONG64)Ram->BaseAddress.QuadPart;
    ULONG64 Len = (ULONG64)Ram->NumberOfBytes.QuadPart;

    if (Pa >= Base && Pa - Base < Len && Bytes <= Len - (Pa - Base)) {
      return TRUE;
    }
  }
  return FALSE;
}

// 按物理地址读一个 8 字节描述符（8 对齐、< 2^40、在物理内存表里才读）。PASSIVE（MmCopyMemory ≤ APC）。
static NTSTATUS
RkgVmReadPhys64 (_In_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 Pa, _Out_ ULONG64 *Val)
{
  MM_COPY_ADDRESS Src;
  SIZE_T          Got = 0;
  NTSTATUS        St;

  *Val = 0;
  if ((Pa & 7u) != 0 || Pa >= MCUPT_OA_LIMIT || !RkgVmPaIsRam(Ram, Pa, sizeof(*Val))) {
    return STATUS_INVALID_ADDRESS;
  }
  RtlZeroMemory(&Src, sizeof(Src));
  Src.PhysicalAddress.QuadPart = (LONGLONG)Pa;
  St = MmCopyMemory(Val, Src, sizeof(*Val), MM_COPY_MEMORY_PHYSICAL, &Got);
  if (NT_SUCCESS(St) && Got != sizeof(*Val)) {
    St = STATUS_PARTIAL_COPY;
  }
  return St;
}

// 只读走表的内部入口（声明与 RKG_GPU_WALK 在 render.h）：从 RootPa 起逐级读 Va 的描述符；表描述符（低 2 位 = 3）继续往下，
//   无效或块描述符停，第 4 级（叶）有效时置 MAPPED 并给出物理地址。0xE02 与视频页错误的读回诊断共用这一段。Ram 为 NULL
//   时自己取物理内存表并释放。只读、不改任何表。PASSIVE（MmGetPhysicalMemoryRanges 与 MmCopyMemory 的要求）。
_IRQL_requires_(PASSIVE_LEVEL)
VOID
RkgVmWalkGpuVa (_In_opt_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 RootPa, _In_ ULONG64 Va, _Out_ RKG_GPU_WALK *W)
{
  PPHYSICAL_MEMORY_RANGE Own = NULL;
  ULONG64                Pa;
  ULONG64                Desc;
  ULONG                  Lvl;

  RtlZeroMemory(W, sizeof(*W));
  if (Ram == NULL) {
    Own = MmGetPhysicalMemoryRanges();
    if (Own == NULL) {
      W->Flags |= RKG_GPU_WALK_READ_FAIL;
      return;
    }
    Ram = Own;
  }
  Pa = RootPa & MCUPT_PA_MASK;
  for (Lvl = 0; Lvl < RKG_GPU_WALK_LEVELS; Lvl++) {
    ULONG Idx = (ULONG)((Va >> (39u - 9u * Lvl)) & 0x1FFu);   // LPAE 级 Lvl（0 = 根 = WDDM Level 3）的下标

    W->TablePa[Lvl] = Pa;
    if (!NT_SUCCESS(RkgVmReadPhys64(Ram, Pa + (ULONG64)Idx * 8u, &Desc))) {
      W->Flags |= RKG_GPU_WALK_READ_FAIL;
      break;
    }
    W->Desc[Lvl] = Desc;
    W->Levels = Lvl + 1;
    if ((Desc & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
      break;                                         // 无效项或块描述符（GPUMMUCAPS 不报大页）：停
    }
    if (Lvl == RKG_GPU_WALK_LEVELS - 1) {
      W->Flags |= RKG_GPU_WALK_MAPPED;               // 叶表里的页描述符
      W->OutPa = (Desc & MCUPT_PA_MASK) | (Va & 0xFFFull);
      break;
    }
    Pa = Desc & MCUPT_PA_MASK;                       // 下一级表（本驱动写的表描述符 = MCUPT_DESC_TABLE | 字节地址）
  }
  if (Own != NULL) {
    ExFreePool(Own);
  }
}
