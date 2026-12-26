// test_kmd_sched_tdr.c：test_kmd_sched 的 TDR 与复位用例（第 1～5 节）：判死之后的 TDR、提交途中与排队的手动复位、
//   慢复位不同步写穿、AS0 页错误、TDR 后停用，挂起与进度超时、ResetHwEngine 暂扣与杀组、连续复位。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "test_kmd_sched.h"

// ---- 1. 判死之后的 TDR ------------------------------------------------------------------------------------------------
// 调度线程的看门狗 ping 超时把引擎判死（原因 1），之后分页线程的 AS 命令超时（原因 4）又到达：它不经调度线程的判死门。
// 缺陷一：后到的原因覆盖了判死的原因，ResetFromTimeout 按它分流，向无响应的固件发 TERMINATE 并等满 ack 时限。
// 缺陷二：ResetFromTimeout 返回前不叫醒调度线程，判死期间暂存在无组队列上的提交要等下一笔提交或睡满才处理，
//   系统在清理期等它们的进度栅栏。
VOID TestTdrAfterPingTimeout(VOID)
{
  KmdCaseBegin("tdr-after-ping-timeout");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  EngineReady(Eng);

  RkgResetRequest(Eng, RKGPU_RESET_PING_TIMEOUT);
  RkgResetRequest(Eng, RKGPU_RESET_AS_TIMEOUT);
  KCHECK(Eng->Faulted == 1 && Eng->FaultReason == RKGPU_RESET_PING_TIMEOUT,
    "engine faulted by a ping timeout, then an AS command timeout arrives: Faulted %ld, FaultReason %lu (want %u, the reason that faulted it)",
    Eng->Faulted, (ULONG)Eng->FaultReason, RKGPU_RESET_PING_TIMEOUT);

  // 清掉此前的唤醒（与 RkgEngineWake 同一把锁），之后看 ResetFromTimeout 自己有没有叫醒
  KIRQL o;
  KeAcquireSpinLock(&Eng->EvtLock, &o);
  Eng->WakeReasons = 0;
  KeReleaseSpinLock(&Eng->EvtLock, o);
  KeClearEvent(&Eng->SchedWake);
  ULONG mark = KmdLogMark();
  NTSTATUS st = RkgDxgkResetFromTimeout(Dev);
  KCHECK(st == STATUS_SUCCESS && Eng->Tdr.SavedState == RKGPU_ENGINE_READY && Eng->State == RKGPU_ENGINE_RESETTING && Eng->Tdr.Reason == RKGPU_RESET_PING_TIMEOUT,
    "ResetFromTimeout: status 0x%08lx, Tdr.SavedState %ld, State %ld (want RESETTING %u), Tdr.Reason %lu (want the fault reason %u)",
    st, Eng->Tdr.SavedState, Eng->State, RKGPU_ENGINE_RESETTING, (ULONG)Eng->Tdr.Reason, RKGPU_RESET_PING_TIMEOUT);
  KCHECK((Eng->WakeReasons & RKG_WAKE_SUBMIT) != 0 && KeReadStateEvent(&Eng->SchedWake) != 0,
    "ResetFromTimeout wakes the scheduler thread before returning: WakeReasons 0x%lx (want bit RKG_WAKE_SUBMIT 0x%x), SchedWake signaled %ld",
    Eng->WakeReasons, RKG_WAKE_SUBMIT, KeReadStateEvent(&Eng->SchedWake));
  KCHECK(KmdLogFind(mark, "pre-reset (reason 1") != NULL,
    "the pre-reset step runs with reason 1 (ping timeout: the firmware does not answer, no TERMINATE is sent)");

  st = RkgDxgkRestartFromTimeout(Dev);
  KCHECK(st == STATUS_SUCCESS && Eng->State == RKGPU_ENGINE_LOST && Eng->Tdr.Active == 0 && Eng->Faulted == 0 && HwGateFree(Eng),
    "RestartFromTimeout after a reset without hardware: status 0x%08lx, State %ld (want LOST %u), Tdr.Active %ld, Faulted %ld, HwGate free",
    st, Eng->State, RKGPU_ENGINE_LOST, Eng->Tdr.Active, Eng->Faulted);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 2. 提交途中的 TDR：HwGate 跨线程 ----------------------------------------------------------------------------------
// 提交、页错误处理与分页线程的 AS 操作持 HwGate 共享；ResetFromTimeout 在另一条线程上要独占。要求：独占等到共享方
// 放手才拿到，之后 DDI 返回，HwGate 回到没有任何线程持有；RestartFromTimeout 补报扣下与排在后面的栅栏、清空退役表。
typedef struct {
  PRKG_ENGINE Eng;
  KEVENT Holding;          // 已持共享
  KEVENT Release;          // 主线程放行
} GATE_HOLDER;

static VOID GateHolder(PVOID P)
{
  GATE_HOLDER *h = (GATE_HOLDER *)P;
  RkgHwGateShared(h->Eng);
  KeSetEvent(&h->Holding, 0, FALSE);
  (VOID)KeWaitForSingleObject(&h->Release, Executive, KernelMode, FALSE, NULL);
  RkgHwGateRelease(h->Eng);
}

typedef struct {
  PGPU_DEVICE Dev;
  NTSTATUS St;
  KEVENT Returned;
} TDR_CALL;

static VOID TdrResetThread(PVOID P)
{
  TDR_CALL *c = (TDR_CALL *)P;
  c->St = RkgDxgkResetFromTimeout(c->Dev);
  KeSetEvent(&c->Returned, 0, FALSE);
}

VOID TestTdrMidSubmitHwGate(VOID)
{
  KmdCaseBegin("tdr-mid-submit-hwgate");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  EngineReady(Eng);
  PagingHeldThenDone(Dev, 5, 6);
  ULONG n = 0;
  UINT last = LastCompletedReport(&n);
  KCHECK(Dev->LastSubmittedFenceId == 6 && Eng->RetireCount == 2 && n == 0,
    "paging fence 5 held for the reset, fence 6 done behind it: LastSubmittedFenceId %ld, RetireCount %lu, %lu DMA_COMPLETED reported (last %u)",
    Dev->LastSubmittedFenceId, Eng->RetireCount, n, last);

  GATE_HOLDER h;
  TDR_CALL c;
  RtlZeroMemory(&h, sizeof h);
  RtlZeroMemory(&c, sizeof c);
  h.Eng = Eng;
  KeInitializeEvent(&h.Holding, NotificationEvent, FALSE);
  KeInitializeEvent(&h.Release, NotificationEvent, FALSE);
  c.Dev = Dev;
  KeInitializeEvent(&c.Returned, NotificationEvent, FALSE);
  PVOID th = kshim_thread_start(GateHolder, &h);
  LARGE_INTEGER t;
  t.QuadPart = -10LL * 1000 * 5000;
  NTSTATUS w = KeWaitForSingleObject(&h.Holding, Executive, KernelMode, FALSE, &t);
  PVOID tr = kshim_thread_start(TdrResetThread, &c);
  t.QuadPart = -10LL * 1000 * 300;
  NTSTATUS early = KeWaitForSingleObject(&c.Returned, Executive, KernelMode, FALSE, &t);
  KCHECK(w == STATUS_SUCCESS && early == STATUS_TIMEOUT,
    "ResetFromTimeout on another thread while a thread holds HwGate shared: %s within 300 ms (it must wait for the exclusive gate)",
    early == STATUS_TIMEOUT ? "did not return" : "returned");
  KeSetEvent(&h.Release, 0, FALSE);
  kshim_thread_join(th);
  kshim_thread_join(tr);
  KCHECK(c.St == STATUS_SUCCESS && Eng->State == RKGPU_ENGINE_RESETTING && Eng->Tdr.Active == 1 && HwGateFree(Eng),
    "after the shared holder let go: ResetFromTimeout status 0x%08lx, State %ld (want RESETTING), Tdr.Active %ld, HwGate held by no thread",
    c.St, Eng->State, Eng->Tdr.Active);

  NTSTATUS st = RkgDxgkRestartFromTimeout(Dev);
  last = LastCompletedReport(&n);
  KCHECK(st == STATUS_SUCCESS && n == 1 && last == 6 && Dev->LastCompletedFenceId == 6 && Eng->RetireCount == 0 && IsListEmpty(&Eng->RetireList),
    "RestartFromTimeout: %lu DMA_COMPLETED reported, last fence %u (want 6, the last submitted), LastCompletedFenceId %ld, RetireCount %lu, retire list empty %u",
    n, last, Dev->LastCompletedFenceId, Eng->RetireCount, (UINT)IsListEmpty(&Eng->RetireList));
  KCHECK(Eng->State == RKGPU_ENGINE_LOST && Eng->Tdr.Active == 0 && HwGateFree(Eng),
    "after RestartFromTimeout: State %ld (want LOST, the reset had no hardware), Tdr.Active %ld, HwGate free", Eng->State, Eng->Tdr.Active);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 3. 整卡复位期间排着的手动复位请求 -----------------------------------------------------------------------------------
// 整卡复位（TDR）开始之后到 RestartFromTimeout 之前排着或到达的手动复位请求：调度线程看到 Tdr.Active 时把复位请求交给
// RkgResetRun，它在取 CtlLock 之前看到 Tdr.Active 非 0 就放弃这一次、清 ResetPending、写一行原因。用例让另一条线程占着
// CtlLock（诊断 Escape 一类持有方最多占 2 s）：这里必须不取锁就返回，否则清理期的提交被拖住；返回之后 ResetPending 为 0，
// RestartFromTimeout 之后再来的手动复位照常排队并唤醒调度线程。
// 开发板上没有出现过 TDR 与手动复位的这种先后，这里的输入是设想的先后（原因码取 RKGPU_RESET_MANUAL，日志名 manual）。
typedef struct {
  PGPU_DEVICE Dev;
  KEVENT      Holding;     // 已持 CtlLock
  KEVENT      Release;     // 主线程放行
} CTL_HOLDER;

static VOID CtlHolder(PVOID P)
{
  CTL_HOLDER *h = (CTL_HOLDER *)P;
  RkgLockAcquire(&h->Dev->CtlLock);                  // 诊断 Escape 一类持有方的替身：最多占 2 s
  KeSetEvent(&h->Holding, 0, FALSE);
  (VOID)KeWaitForSingleObject(&h->Release, Executive, KernelMode, FALSE, NULL);
  RkgLockRelease(&h->Dev->CtlLock);
}

typedef struct {
  PRKG_ENGINE Eng;
  KEVENT      Returned;
} RESET_CALL;

static VOID ResetRunThread(PVOID P)
{
  RESET_CALL *c = (RESET_CALL *)P;
  RkgResetRun(c->Eng);
  KeSetEvent(&c->Returned, 0, FALSE);
}

VOID TestTdrManualResetPending(VOID)
{
  KmdCaseBegin("tdr-manual-reset-pending");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  EngineReady(Eng);

  ULONG mark = KmdLogMark();
  RkgResetRequest(Eng, RKGPU_RESET_MANUAL);
  KCHECK(Eng->ResetPending == 1 && KmdLogFind(mark, "reset: requested (manual)") != NULL,
    "a manual reset request queues a slow reset: ResetPending %ld (want 1), log has 'reset: requested (manual)'",
    Eng->ResetPending);

  NTSTATUS st = RkgDxgkResetFromTimeout(Dev);
  KCHECK(st == STATUS_SUCCESS && Eng->Tdr.Active == 1 && Eng->State == RKGPU_ENGINE_RESETTING && Eng->ResetPending == 1,
    "ResetFromTimeout while the manual request is still queued: status 0x%08lx, Tdr.Active %ld (want 1), State %ld (want RESETTING %u), "
    "ResetPending %ld (the adapter reset does not clear it)", st, Eng->Tdr.Active, Eng->State, RKGPU_ENGINE_RESETTING, Eng->ResetPending);

  // 另一条线程占着 CtlLock（慢复位与诊断 Escape 的持有方），主线程调 RkgResetRun 的那条线程必须在 300 ms 内返回
  CTL_HOLDER h;
  RESET_CALL c;
  RtlZeroMemory(&h, sizeof h);
  RtlZeroMemory(&c, sizeof c);
  h.Dev = Dev;
  KeInitializeEvent(&h.Holding, NotificationEvent, FALSE);
  KeInitializeEvent(&h.Release, NotificationEvent, FALSE);
  c.Eng = Eng;
  KeInitializeEvent(&c.Returned, NotificationEvent, FALSE);
  PVOID th = kshim_thread_start(CtlHolder, &h);
  LARGE_INTEGER t;
  t.QuadPart = -10LL * 1000 * 5000;
  NTSTATUS w = KeWaitForSingleObject(&h.Holding, Executive, KernelMode, FALSE, &t);
  mark = KmdLogMark();
  PVOID tr = kshim_thread_start(ResetRunThread, &c);
  t.QuadPart = -10LL * 1000 * 300;
  NTSTATUS early = KeWaitForSingleObject(&c.Returned, Executive, KernelMode, FALSE, &t);
  KCHECK(w == STATUS_SUCCESS && early == STATUS_SUCCESS && Eng->ResetPending == 0 &&
         KmdLogFind(mark, "manual reset dropped before taking CtlLock") != NULL,
    "RkgResetRun during the adapter reset, with CtlLock held by another thread: %s within 300 ms (it must not wait for CtlLock), "
    "ResetPending %ld (want 0), the drop is logged", early == STATUS_SUCCESS ? "returned" : "did not return", Eng->ResetPending);
  KCHECK(HwGateFree(Eng), "the dropped reset took neither CtlLock nor HwGate: HwGate held by no thread");
  KeSetEvent(&h.Release, 0, FALSE);
  kshim_thread_join(th);
  kshim_thread_join(tr);

  st = RkgDxgkRestartFromTimeout(Dev);
  KCHECK(st == STATUS_SUCCESS && Eng->State == RKGPU_ENGINE_LOST && Eng->Tdr.Active == 0,
    "RestartFromTimeout after a reset without hardware: status 0x%08lx, State %ld (want LOST %u), Tdr.Active %ld",
    st, Eng->State, RKGPU_ENGINE_LOST, Eng->Tdr.Active);

  // 整卡复位结束之后（主机上引擎被置 LOST，这里按有硬件时重启成功的样子置 READY）再请求一次手动复位：照常排队并唤醒
  EngineReady(Eng);
  KIRQL o;
  KeAcquireSpinLock(&Eng->EvtLock, &o);
  Eng->WakeReasons = 0;
  KeReleaseSpinLock(&Eng->EvtLock, o);
  KeClearEvent(&Eng->SchedWake);
  mark = KmdLogMark();
  RkgResetRequest(Eng, RKGPU_RESET_MANUAL);
  KCHECK(KmdLogFind(mark, "reset: requested (manual)") != NULL && Eng->ResetPending == 1 && (Eng->WakeReasons & RKG_WAKE_RESET) != 0,
    "a manual reset request after the adapter reset finished queues again: ResetPending %ld (want 1), WakeReasons 0x%lx "
    "(want bit RKG_WAKE_RESET 0x%x)", Eng->ResetPending, Eng->WakeReasons, RKG_WAKE_RESET);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 3b. 慢复位持 CtlLock 时不做同步写穿 ---------------------------------------------------------------------------------
// A7.5：调度线程停约 3.3 s 的那一次疑与复位路径写穿有关——一次写穿要等 mFileMutex 再 ZwWriteFile 加刷盘，在开发板上没有
// 上界，而慢复位这时持着 CtlLock，等这把锁的调度线程（下一次复位、ENGINE_CTL）被一起拖住。改法：取锁之前写穿一次，
// 锁内只叫醒落盘线程（GpuLogPersistAsync），放锁之后、复位结果已定时再写穿一次。
// 观察点：Parameters\LiveLog = 1 之后 log.c 的每次同步落盘都会试开写穿文件（主机上没有那张盘，落到 kmd_stub.c 的
// ZwCreateFile 桩），异步落盘只置位事件、不试开。因此"持 CtlLock 期间的试开次数"就是"持锁时的同步写穿次数"。
// 输入是设想的（开发板上有那张盘，写穿真的会写文件）；这里核对的是锁与落盘的先后。
static DRIVER_OBJECT g_ResetPersistDrv;

VOID TestSlowResetPersistNotUnderCtlLock(VOID)
{
  UNICODE_STRING SvcPath;
  static const WCHAR kSvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";

  KmdCaseBegin("slow-reset-persist-not-under-ctllock");
  // 先让 log.c 在 LiveLog = 1 下初始化：读注册表只在 GpuLogInit 里做，病例之后改回 0 并重新初始化，别的用例不受影响。
  KmdRegEnable(TRUE);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"LiveLog", 1);
  memset(&g_ResetPersistDrv, 0, sizeof g_ResetPersistDrv);
  RtlInitUnicodeString(&SvcPath, kSvcPath);
  GpuLogInit(&g_ResetPersistDrv, &SvcPath);

  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  EngineReady(Eng);
  RkgResetRequest(Eng, RKGPU_RESET_MANUAL);

  KmdLogWatch(&Dev->CtlLock);
  ULONG mark = KmdLogMark();
  RkgResetRun(Eng);                                  // 主线程 PASSIVE：引擎 READY、硬件不在 → 步骤只做簿记，终态 LOST
  KCHECK(Eng->ResetPending == 0 && Eng->State == RKGPU_ENGINE_LOST && HwGateFree(Eng),
    "the slow reset ran to its end and released both locks: ResetPending %ld, State %ld (want LOST %u), HwGate held by no thread",
    Eng->ResetPending, Eng->State, RKGPU_ENGINE_LOST);
  KCHECK(KmdLogFind(mark, "reset: begin") != NULL && KmdLogFind(mark, "reset: FAILED after") != NULL,
    "the reset logged its begin line and its outcome (the write-through after the release covers both)");
  ULONG creates = KmdLogCreates();
  ULONG held = KmdLogCreatesHeld();
  KCHECK(creates >= 2,
    "the reset path still writes through twice (before taking CtlLock and after releasing it): %lu write-through attempt(s), want at least 2",
    creates);
  KCHECK(held == 0,
    "no synchronous write-through while CtlLock is held: %lu write-through attempt(s) happened under CtlLock (want 0; the locked part only wakes the persist thread)",
    held);

  KmdRegSetDword(KMD_REG_PARAMETERS, L"LiveLog", 0);
  GpuLogInit(&g_ResetPersistDrv, &SvcPath);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 4. AS0 页错误之后关掉 MMU 中断屏蔽的 AS0 位 --------------------------------------------------------------------------
// AS0（MCU）页错误时 RkgSchedHandleMmuFaults（AsLock 循环在 vm.c 的 RkgVmFaultsTake）关掉 MMU 中断屏蔽的第 0 位，
// 再排整机复位：固件继续访问出错的地址不再反复进中断；复位、TDR、硬件调度的引擎复位与温恢复把这一位重新打开。
// 输入：故障状态字取开发板实测的用户 AS 页错误 status 0x047002c2（docs/kmd/memory/process-vm/testing.md）；AS0 页错误
// 在开发板上没有出现过，地址 0x04010000 是设想值（MCU 的 shared 段 [0x04000000, 0x04010000) 之后的第一页）。
VOID TestAs0FaultMasksMmuIrq(VOID)
{
  KmdCaseBegin("as0-fault-masks-mmu-irq");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  EngineReady(Eng);
  volatile UCHAR *win = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->Regs = win;
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  const ULONG MmuMaskPa = GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK;
  KCHECK(Dev->Irq[RK3588GPU_IRQ_MMU].Base == MMU_INT_BASE, "the MMU line is at INT_MASK %08lx (want MMU_INT_BASE %08x)",
    (ULONG)Dev->Irq[RK3588GPU_IRQ_MMU].Base, MMU_INT_BASE);
  GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0x1u);          // 固件启动之后的样子：AS0 的故障位开着
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_FAULTSTATUS(0), 0x047002C2u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_FAULTADDRESS(0), 0x04010000u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_FAULTADDRESS(0) + 4u, 0u);
  KCHECK(Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == 0x1u && kshim_mmio_peek32(MmuMaskPa) == 0x1u,
    "before the fault: Info.Mask %08lx, INT_MASK register %08lx (want 1, the AS0 fault bit open)",
    Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask, kshim_mmio_peek32(MmuMaskPa));

  RKG_FAULT_INFO faults[GPU_AS_COUNT];
  ULONG n = 99;
  ULONG mark = KmdLogMark();
  RkgSchedHandleMmuFaults(Eng, 0x1u, faults, &n);          // 只交 AS0 位
  KCHECK(n == 0 && Eng->Faulted == 1 && Eng->FaultReason == RKGPU_RESET_MCU_FAULT,
    "AS0 (MCU) page fault: %lu user AS entr(y/ies) reported (want 0), Faulted %ld (want 1), FaultReason %lu (want the MCU fault %u)",
    n, Eng->Faulted, (ULONG)Eng->FaultReason, RKGPU_RESET_MCU_FAULT);
  KCHECK((Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask & 1u) == 0 && (kshim_mmio_peek32(MmuMaskPa) & 1u) == 0,
    "the AS0 page fault masks bit 0 of the MMU interrupt mask: Info.Mask %08lx, INT_MASK register %08lx (want bit 0 clear)",
    Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask, kshim_mmio_peek32(MmuMaskPa));
  KCHECK(kshim_mmio_find_write(GPU_MMIO_PHYS + MMU_INT_BASE + INT_CLEAR, 1, 0) >= 0,
    "the AS0 fault bit is cleared in INT_CLEAR before the mask is closed");
  KCHECK(KmdLogFind(mark, "unhandled page fault in AS0") != NULL && KmdLogFind(mark, "AS0 fault interrupt masked") != NULL,
    "the fault is logged and the masking writes one line (AS0 fault interrupt masked)");

  // 关屏蔽之前已经排着的第二次页错误（固件在屏蔽生效之前又访问了一次）：屏蔽已是关的，不再写屏蔽行
  mark = KmdLogMark();
  RkgSchedHandleMmuFaults(Eng, 0x1u, faults, &n);
  const char *Again = KmdLogFind(mark, "AS0 fault interrupt masked");
  KCHECK(n == 0 && (Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask & 1u) == 0 &&
         Again == NULL && KmdLogFind(mark, "unhandled page fault in AS0") != NULL,
    "a second AS0 fault with the bit already closed: mask line %s (want none), Info.Mask %08lx stays clear in bit 0, "
    "the fault itself is still logged", Again ? "written again" : "not written", Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask);

  // 温恢复：挂起前记下的屏蔽里第 0 位是关的（判死之后、TDR 之前进入的挂起），恢复之后必须恒开
  Eng->State = RKGPU_ENGINE_SUSPENDED;
  Eng->PsMasksSaved = TRUE;
  Eng->PsMask[RK3588GPU_IRQ_GPU] = GPU_INTERRUPTS_MASK;
  Eng->PsMask[RK3588GPU_IRQ_MMU] = Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask;
  Eng->PsMask[RK3588GPU_IRQ_JOB] = JOB_INT_ALL;
  NTSTATUS st = RkgEngineResume(Dev);
  KCHECK(NT_SUCCESS(st) && Eng->State == RKGPU_ENGINE_READY && (Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask & 1u) != 0 &&
         (kshim_mmio_peek32(MmuMaskPa) & 1u) != 0,
    "RkgEngineResume opens bit 0 again: status 0x%08lx, State %ld (want READY %u), Info.Mask %08lx, INT_MASK register %08lx",
    st, Eng->State, RKGPU_ENGINE_READY, Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask, kshim_mmio_peek32(MmuMaskPa));
  KeCancelTimer(&Eng->Watchdog);                     // 恢复布置了看门狗，用例结束前取消

  Dev->Regs = NULL;                                  // 窗口由 kshim 在用例结束时撤销，拆除时不归还
  Dev->RegsLen = 0;
  Dev->HwOn = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 5. TDR 之后不重启、直接停用适配器 ---------------------------------------------------------------------------------
// 系统在 ResetFromTimeout 之后不调 RestartFromTimeout、改为 StopDevice 与 RemoveDevice 时，TDR 状态由 RkgTdrAbandon
// 收回。用例 2 的两个退役表项此时还在表上：扣到复位之后的栅栏只有 RestartFromTimeout 清表时才放，停用与拆除都不清，
// 引擎上下文释放之后表项留在非分页池里（kshim 在用例结束时报 KSHIM-LEAK）。A7.1：RkgTdrAbandon 现在清表
// （submit.c RkgRetireTdrAbandon），停用路径两条一起走完，用例不再跳过。
VOID TestTdrThenRemove(VOID)
{
  KmdCaseBegin("tdr-then-remove");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  RkgCpuevStartDev(Dev);   // StartDevice 建的 CPU 事件链与工作项：StopDevice 要数它、停它
  EngineReady(Eng);
  PagingHeldThenDone(Dev, 5, 6);
  NTSTATUS st = RkgDxgkResetFromTimeout(Dev);
  KCHECK(st == STATUS_SUCCESS && Eng->RetireCount == 2,
    "ResetFromTimeout with paging fence 5 held and fence 6 behind it: status 0x%08lx, RetireCount %lu", st, Eng->RetireCount);
  ULONG mark = KmdLogMark();
  LONG Completed0 = Dev->LastCompletedFenceId;
  ULONG Notify0 = KmdNotifyCount();
  st = RkgDxgkStopDevice(Dev);
  KCHECK(KmdLogFind(mark, "TDR state cleared before teardown") != NULL && Eng->Tdr.Active == 0 &&
         Eng->RetireCount == 0 && Dev->LastCompletedFenceId == Completed0 && KmdNotifyCount() == Notify0,
    "StopDevice after ResetFromTimeout (status 0x%08lx) abandons the TDR (RkgTdrAbandon): Tdr.Active %ld, RetireCount %lu "
    "(want 0), LastCompleted %ld -> %ld (want unchanged), DMA_COMPLETED notifications %lu -> %lu (want none)",
    st, Eng->Tdr.Active, Eng->RetireCount, Completed0, Dev->LastCompletedFenceId, Notify0, KmdNotifyCount());
  KmdDevRemove(Dev);
  KmdCaseEnd();   // 表项泄漏时由 kshim 报 KSHIM-LEAK
}

// RecentProgress：节点 0 在发出 SUSPEND 之前 50 ms 刚报过进展（轮转抢占，开发板 cts-rtp 上每 5 ms 一次）。回报期限按
// 进展算是 1650000 us（render.h 的 RKG_PREEMPT_PROGRESS_LIMIT_US 1.7 s 减 50 ms）：905334 us 时还不升级，到 1650001 us
// 才升级，之后的扣报、复位与补报与按请求算的一例相同。不设时 Node0ProgressAt 为 0，按请求算 900000 us。
VOID TestPreemptSuspendTimeout(BOOLEAN LaterFence, BOOLEAN RecentProgress)
{
  KmdCaseBegin(RecentProgress ? "preempt-suspend-timeout-after-progress"
                              : LaterFence ? "preempt-suspend-timeout-later-fence" : "preempt-suspend-timeout");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  // 与 group.c 的组分配布局一致，由本用例持有组和槽引用，无需创建 GPU 页表和 BO。
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG TilerOom;
  } Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_VM Vm = {0};
  DXGKARG_RESETENGINE Reset = {0};
  UINT LastSubmitted = LaterFence ? 5332u : 5331u;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, FinishHangDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4105;
  G->Ref = 2;
  G->Slot = 7;
  G->State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G->HeldList);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  // 开发板实测：CSG 7，origin 08，Ack 30000003、req 30000002，905334 us 超过 900000 us，
  // 扣下的原栅栏 5330..5331。最后完成 5329 取为第一笔的前一号，模拟同一抢占尚未应答。
  CsgIn.Req = 0x30000002;
  CsgOut.Ack = 0x30000003;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[7].In = &CsgIn;
  Eng->Slots[7].Out = &CsgOut;
  Eng->Slots[7].Group = G;
  Eng->PreemptWaiting = TRUE;
  Eng->PreemptWaitFenceId = 1;
  Eng->PreemptSuspWaits = 1;
  Dev->LastCompletedFenceId = 5329;
  Dev->LastSubmittedFenceId = 5331;
  Eng->Slots[7].Susp.Origin = RKG_SUSP_PREEMPT;
  Eng->Slots[7].Susp.SentAt = GpuNow100ns();
  if (RecentProgress) {
    Dev->Node0ProgressAt = (LONG64)(Eng->Slots[7].Susp.SentAt - 500000u);   // 发出前 50 ms（100 ns 计数）
  }
  kshim_clock_advance_us(905334);
  for (UINT Fence = 5330; Fence <= 5331; Fence++) {
    PRKG_FENCE_TRACK Track = (PRKG_FENCE_TRACK)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Track), RKG_POOL_TAG);

    Track->Ref = 1;
    Track->Remaining = 1;
    Track->Held = TRUE;
    Track->FenceId = Fence;
    Track->Group = G;
    Track->GroupHandle = G->Handle;
    InsertTailList(&G->HeldList, &Track->Link);
    G->HeldCount++;
  }

  ULONG Log = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (RecentProgress) {
    KCHECK(G->State == RKG_GROUP_ACTIVE && G->Slot == 7 && KmdLogFind(Log, "escalated to terminate") == NULL &&
           KmdNotifyCount() == 0,
      "905334 us after the SUSPEND, 955334 us after the node progress: still waiting (state %lu, slot %ld, notifications %lu)",
      G->State, G->Slot, KmdNotifyCount());
    kshim_clock_advance_us(1650001u - 905334u);
    Log = KmdLogMark();
    RkgHwGateShared(Eng);
    RkgLockAcquire(&Eng->SchedLock);
    (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 &&
           KmdLogFind(Log, "Ack 30000003 req 30000002, 1650001 us, limit 1650000 us") != NULL,
      "past the progress deadline the SUSPEND is escalated: group %lu state %lu, slot %ld", G->Handle, G->State, G->Slot);
  } else {
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 &&
           KmdLogFind(Log, "Ack 30000003 req 30000002, 905334 us, limit 900000 us") != NULL,
      "SUSPEND timeout terminates and unbinds group %lu: state %lu, slot %ld", G->Handle, G->State, G->Slot);
  }

  if (LaterFence) {
    // 一个已同步执行的空包不能越过挂起超时丢掉的提交，也计入复位前的最后提交值。
    RkgRetireCompleteNow(Dev, LastSubmitted, "null(user)");
  }
  RkgRetireAdvance(Dev);
  KCHECK(Dev->LastCompletedFenceId == 5329 && KmdNotifyCount() == 0,
    "no DMA_COMPLETED or DMA_PREEMPTED before reset: completed %ld, notifications %lu",
    Dev->LastCompletedFenceId, KmdNotifyCount());

  NTSTATUS Status = RkgDxgkResetEngine(Dev, &Reset);
  KCHECK(Status == STATUS_SUCCESS && Reset.LastAbortedFenceId == LastSubmitted &&
         (UINT)Dev->LastCompletedFenceId == LastSubmitted && !Eng->PreemptWaiting && KmdNotifyCount() == 0,
    "ResetEngine covers the discarded fences without an interrupt: status 0x%08lx, last aborted %u, completed %ld, notifications %lu",
    Status, Reset.LastAbortedFenceId, Dev->LastCompletedFenceId, KmdNotifyCount());

  RkgRetireCompleteNow(Dev, LastSubmitted + 1, "null(user)");
  ULONG Reports;
  UINT Last = LastCompletedReport(&Reports);
  KCHECK(Last == LastSubmitted + 1 && Reports == 1 && KmdNotifyCount() == 1,
    "the next fence is reported after reset: last completed report %u, completed reports %lu, notifications %lu",
    Last, Reports, KmdNotifyCount());

  RemoveEntryList(&G->WddmLink);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 硬件调度（HwSch = 2）下系统挂起不确认、升级为终止：组带硬件上下文时置"待作废"标记，终止确认之后不报
// SUSPEND_CONTEXT_COMPLETED（系统随后经 ResetHwEngine 作废这个上下文，按完成了结在途挂起）。槽号、确认字与请求字是
// 开发板实测（CSG 7，Ack 30000003、req 30000002，取自软件调度下的同一种挂死）；硬件调度下挂起由系统的 SuspendContext
// 发起，发起方取 RKG_SUSP_OS，确认上限是固件上限 RKG_CSG_SUSPEND_TIMEOUT_US（4100000 us，不取抢占的 900000 us），
// 等待取上限加 1 us。HasHwContext 为 FALSE 时是没有硬件上下文的组（旧式上下文）：
// 不置标记，照旧报挂起完成。
VOID TestHwSchSuspendTimeout(BOOLEAN HasHwContext)
{
  KmdCaseBegin(HasHwContext ? "hwsch-suspend-timeout-invalidate" : "hwsch-suspend-timeout-no-context");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG TilerOom;
  } Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_VM Vm = {0};

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Eng->HwSchActive = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, FinishHangDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4105;
  G->Ref = 2;
  G->Slot = 7;
  G->State = RKG_GROUP_ACTIVE;
  G->hHwContext = HasHwContext ? (HANDLE)(ULONG_PTR)0x5150 : NULL;
  G->SuspOsCtx = (HANDLE)(ULONG_PTR)0x6160;
  G->SchedLogContext = (HANDLE)(ULONG_PTR)0x7170;
  G->SuspOsFence = 77;
  InitializeListHead(&G->HeldList);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  CsgIn.Req = 0x30000002;
  CsgOut.Ack = 0x30000003;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[7].In = &CsgIn;
  Eng->Slots[7].Out = &CsgOut;
  Eng->Slots[7].Group = G;
  Eng->Slots[7].Susp.Origin = RKG_SUSP_OS;
  Eng->Slots[7].Susp.SentAt = GpuNow100ns();
  kshim_clock_advance_us(RKG_CSG_SUSPEND_TIMEOUT_US + 1u);

  ULONG Log = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 &&
         KmdLogFind(Log, "Ack 30000003 req 30000002, 4100001 us, limit 4100000 us") != NULL,
    "SUSPEND timeout terminates and unbinds group %lu: state %lu, slot %ld", G->Handle, G->State, G->Slot);
  if (HasHwContext) {
    KCHECK(G->PendInvalidate != 0 && KmdNotifyCount() == 0 &&
           KmdLogFind(Log, "SUSPEND_CONTEXT_COMPLETED not reported: the group waits for ResetHwEngine") != NULL,
      "hw context marked for invalidation, no SUSPEND_CONTEXT_COMPLETED: pending %u, notifications %lu",
      (ULONG)G->PendInvalidate, KmdNotifyCount());
    // 调度线程放锁之后补报：恰好一次 GPU_ENGINE_TIMEOUT（节点 0、引擎 0），再调一次不重复报。
    RkgSchedTimeoutReportFlush(Eng);
    RkgSchedTimeoutReportFlush(Eng);
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *T = KmdNotifyAt(0);
    KCHECK(KmdNotifyCount() == 1 && T != NULL && T->InterruptType == DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT &&
           T->GpuEngineTimeout.NodeOrdinal == 0 && T->GpuEngineTimeout.EngineOrdinal == 0 &&
           KmdLogFind(Log, "GPU_ENGINE_TIMEOUT (node 0 engine 0): group killed by the driver (suspend timeout)") != NULL,
      "one GPU_ENGINE_TIMEOUT after the lock is released: notifications %lu, type %d",
      KmdNotifyCount(), (T != NULL) ? (int)T->InterruptType : -1);
  } else {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *N = KmdNotifyAt(0);

    KCHECK(G->PendInvalidate == 0 && KmdNotifyCount() == 1 && N != NULL &&
           N->InterruptType == DXGK_INTERRUPT_SUSPEND_CONTEXT_COMPLETED &&
           N->SuspendContextCompleted.hContext == G->SuspOsCtx &&
           N->SuspendContextCompleted.ContextSuspendFence == 77,
      "no hw context: not marked, the suspend completion is reported as before: pending %u, notifications %lu",
      (ULONG)G->PendInvalidate, KmdNotifyCount());
    RkgSchedTimeoutReportFlush(Eng);
    KCHECK(KmdNotifyCount() == 1,
      "no hw context: no GPU_ENGINE_TIMEOUT is reported: notifications %lu", KmdNotifyCount());
  }

  RemoveEntryList(&G->WddmLink);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 固件进展计时器到期（CSG 事件 PROGRESS_TIMER_EVENT 只置 Timedout，同一轮 RkgSchedProcessEventsLocked 杀组）之后，系统
// 要知道这个上下文的工作被丢弃了。开发板实测：CSG 5、组 4116（硬件调度下 d3d12probe -hang 被进展计时器先收掉的那一次，
// 杀组行 "group 4116 killed (destroyed 0 timedout 1 fatal_queues 00000000)"，应用拿到的设备移除原因是 S_OK）；
// fence 92111 取自软件调度下驱动杀组的记录（作业超时，同一个杀组上报口）。CSG 的请求字与确认字是设想值：组在跑
// （状态域 START），确认字只差进展计时器事件位。
//  - Mode 0：硬件调度、组带硬件上下文 → 置待作废标记，放锁后恰好一次 GPU_ENGINE_TIMEOUT（节点 0、引擎 0），上报行写原因；
//    终止确认后不报别的中断。
//  - Mode 1：软件调度、组上有一笔还没推入的提交 → 它到退役表头时报 DMA_PAGE_FAULTED：原号、地址 0、厂商码
//    RKG_FAULT_CODE_GROUP_KILLED、不置复位标志；不报 GPU_ENGINE_TIMEOUT。
//  - Mode 2：软件调度、杀组时组上没有提交 → 故障记给这个上下文的下一次提交（组已不能收活，提交只登记），它到表头时报。
VOID TestProgressTimerKill(ULONG Mode)
{
  static const char *const Names[] = { "hwsch-progress-timer-kill-invalidate", "progress-timer-kill-dma-fault",
                                       "progress-timer-kill-next-submission" };
  KmdCaseBegin(Names[Mode]);
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG TilerOom;
  } Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_QUEUE *Q = &Storage.Queues[0];
  RKG_VM Vm = {0};
  RKG_SUB_PRIV Sub = {0};
  BOOLEAN HwSch = (BOOLEAN)(Mode == 0);
  NTSTATUS St;

  EngineReady(Eng);
  Eng->HwSchActive = HwSch ? 1 : 0;
  g_HangSlot = 5;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, FinishHangDoorbell, Dev);
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4116;
  G->Ref = 2;
  G->Slot = 5;
  G->State = RKG_GROUP_ACTIVE;
  G->hHwContext = HwSch ? (HANDLE)(ULONG_PTR)0x5150 : NULL;
  G->SchedLogContext = (HANDLE)(ULONG_PTR)0x7170;
  G->QueueCount = 1;
  G->Queues[0] = Q;
  Q->Group = G;
  Q->Index = 0;
  InitializeListHead(&Q->Pending);
  InitializeListHead(&Q->InFlight);
  InitializeListHead(&G->HeldList);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START ^ CSF_CSG_PROGRESS_TIMER_EVENT;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[5].In = &CsgIn;
  Eng->Slots[5].Out = &CsgOut;
  Eng->Slots[5].Group = G;
  Dev->LastCompletedFenceId = 92110;
  Dev->LastSubmittedFenceId = 92110;

  // 一个子队列、非空流；刷新号由用户态给出（非 0），提交时不读寄存器
  Sub.Magic = RKG_SUB_PRIV_MAGIC;
  Sub.Version = RKG_SUB_PRIV_VERSION;
  Sub.QueueCount = 1;
  Sub.Queues[0].QueueIndex = 0;
  Sub.Queues[0].LatestFlush = 1;
  Sub.Queues[0].StreamAddr = 0x100000;
  Sub.Queues[0].StreamSize = 64;
  if (Mode == 1) {
    // 硬件不在时提交：只入队、不推环（推环要真实的环与门铃），作业留在待发表上
    St = RkgWddmSubmit(Dev, G, &Sub, 92111, FALSE);
    KCHECK(St == STATUS_SUCCESS && !IsListEmpty(&Q->Pending) && Dev->LastSubmittedFenceId == 92111,
      "fence 92111 queued on group 4116 before the kill: status 0x%08lx, last submitted %ld", St, Dev->LastSubmittedFenceId);
  }
  Dev->HwOn = TRUE;

  ULONG Log = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgSchedProcessEventsLocked(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && G->Timedout &&
         KmdLogFind(Log, "CSG 5 progress timeout (group 4116)") != NULL,
    "progress timer event kills and unbinds group %lu: state %lu, slot %ld, timedout %u", G->Handle, G->State, G->Slot,
    (ULONG)G->Timedout);

  if (Mode == 0) {
    KCHECK(G->PendInvalidate != 0 && KmdNotifyCount() == 0 &&
           KmdLogFind(Log, "group 4116 killed (destroyed 0 timedout 1 fatal_queues 00000000) cause firmware progress timer, "
                      "report GPU_ENGINE_TIMEOUT") != NULL,
      "hw context marked for invalidation, nothing reported under the lock: pending %u, notifications %lu",
      (ULONG)G->PendInvalidate, KmdNotifyCount());
    RkgSchedTimeoutReportFlush(Eng);
    RkgSchedTimeoutReportFlush(Eng);
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *T = KmdNotifyAt(0);
    KCHECK(KmdNotifyCount() == 1 && T != NULL && T->InterruptType == DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT &&
           T->GpuEngineTimeout.NodeOrdinal == 0 && T->GpuEngineTimeout.EngineOrdinal == 0 &&
           KmdLogFind(Log, "GPU_ENGINE_TIMEOUT (node 0 engine 0): group killed by the driver (firmware progress timer)") != NULL,
      "one GPU_ENGINE_TIMEOUT after the lock is released: notifications %lu, type %d",
      KmdNotifyCount(), (T != NULL) ? (int)T->InterruptType : -1);
  } else {
    KCHECK(G->PendInvalidate == 0 &&
           KmdLogFind(Log, "group 4116 killed (destroyed 0 timedout 1 fatal_queues 00000000) cause firmware progress timer, "
                      "report DMA_PAGE_FAULTED") != NULL,
      "software scheduling: no invalidation mark, the kill line names the report: pending %u", (ULONG)G->PendInvalidate);
    if (Mode == 2) {
      KCHECK(G->PfNext.Valid && G->PfNext.Kind == RKG_TRACK_FAULT_KILL && !G->KillFault &&
             KmdLogFind(Log, "with no submission left to carry the error") != NULL,
        "no submission at the kill: the error waits for the next submission: valid %u, kind %ld",
        (ULONG)G->PfNext.Valid, G->PfNext.Kind);
      // 系统照常提交这个上下文的下一个包：组已不能收活，作业不执行，退役项接过故障
      Dev->HwOn = FALSE;
      St = RkgWddmSubmit(Dev, G, &Sub, 92111, FALSE);
      Dev->HwOn = TRUE;
      KCHECK(St == STATUS_SUCCESS && !G->PfNext.Valid &&
             KmdLogFind(Log, "fence 92111 of wddm group 4116") != NULL &&
             KmdLogFind(Log, "takes over the group-kill error (firmware progress timer)") != NULL,
        "the next submission takes over the error: status 0x%08lx, carry still valid %u", St, (ULONG)G->PfNext.Valid);
    }
    RkgRetireAdvance(Dev);
    RkgSchedTimeoutReportFlush(Eng);
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *N = KmdNotifyAt(0);
    KCHECK(KmdNotifyCount() == 1 && N != NULL && N->InterruptType == DXGK_INTERRUPT_DMA_PAGE_FAULTED &&
           N->DmaPageFaulted.FaultedFenceId == 92111 && N->DmaPageFaulted.FaultedVirtualAddress == 0 &&
           N->DmaPageFaulted.NodeOrdinal == 0 && (ULONG)N->DmaPageFaulted.PageFaultFlags == 0 &&
           N->DmaPageFaulted.FaultErrorCode.IsDeviceSpecificCode == 1 &&
           N->DmaPageFaulted.FaultErrorCode.DeviceSpecificCode == RKG_FAULT_CODE_GROUP_KILLED &&
           KmdLogFind(Log, "killed: DMA_PAGE_FAULTED fence 92111: the group was killed by the driver (firmware progress timer)") != NULL,
      "one DMA_PAGE_FAULTED for fence 92111 (va 0, vendor code %u, no reset flags), no GPU_ENGINE_TIMEOUT: notifications %lu, "
      "type %d, fence %u", RKG_FAULT_CODE_GROUP_KILLED, KmdNotifyCount(), (N != NULL) ? (int)N->InterruptType : -1,
      (N != NULL) ? N->DmaPageFaulted.FaultedFenceId : 0u);
    KCHECK(IsListEmpty(&Eng->RetireList) && IsListEmpty(&Q->Pending) && G->Ref == 1,
      "the retire entry and the job are released: retire list empty %u, pending empty %u, group ref %ld",
      (ULONG)IsListEmpty(&Eng->RetireList), (ULONG)IsListEmpty(&Q->Pending), G->Ref);
  }

  RemoveEntryList(&G->WddmLink);
  g_HangSlot = 7;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 硬件调度下 ResetHwEngine 结算复位核心暂扣的进度栅栏。主机上没有能让复位核心终止的
// 在飞作业（作业外壳是 sched_int.h 的调度器内部件 RKG_JOB_X），用例替复位核心置组的 HwqHoldArm、调 RkgHwqHoldJob 交六笔带错作业（与
// RkgJobRetire 写栅栏之前的调用相同），再调 RkgDxgkResetHwEngine：核心的快照里没有未完成项，什么也不终止；组带"待作废"
// 标记时被补进受害表，作废回调的结果由用例给。Mode 0 = 作废成功（丢弃，驱动不写），1 = 作废失败（补写，DDI 回失败），
// 2 = 组不带标记、没有作废结果（补写，DDI 回成功）。
// 开发板实测：组 4106 的三条硬件队列 cs 3/4/5，进度栅栏复位前 4、4、7，以 0xc00000b5 带错退役的作业 5、6，5、6，8、9；
// 作废回调返回 STATUS_SUCCESS，上下文句柄 FFFFCB898B058FB0（主机上只作比对值，不解引用）。作废失败的状态码与没有作废
// 结果的现场是设想值。

static BOOLEAN  g_PingMute;       // TRUE = 固件不应答 PING（复位核心的固件检查不通过）

// 固件只在全局门铃上确认 PING（复位核心的第 4 步）；这个用例没有组在槽上，不收 TERMINATE
static BOOLEAN AckPingDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (!g_PingMute && Pa == GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;
  }
  return FALSE;
}

// 通知记录里 MONITORED_FENCE_SIGNALED 的条数
static ULONG FenceSignalReports(VOID)
{
  ULONG n = 0;
  for (ULONG i = 0; i < KmdNotifyCount(); i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d && d->InterruptType == DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED) n++;
  }
  return n;
}

VOID TestHwSchResetHold(ULONG Mode)
{
  static const char *const Names[3] = { "hwsch-reset-hold-invalidated", "hwsch-reset-hold-invalidate-failed",
                                        "hwsch-reset-hold-no-result" };
  static const ULONG   Cs[3] = { 3, 4, 5 };
  static const ULONG64 Jobs[3][2] = { { 5, 6 }, { 5, 6 }, { 8, 9 } };
  static const ULONG64 Want[3][2] = { { 4, 6 }, { 4, 6 }, { 7, 9 } };   // [队列][0 = 不写，1 = 补写之后]
  const HANDLE Ctx = (HANDLE)(ULONG_PTR)0xFFFFCB898B058FB0ull;
  KmdCaseBegin(Names[Mode]);
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG TilerOom;
  } Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_VM Vm = {0};
  DXGKARG_RESETHWENGINE Reset = {0};
  DECLSPEC_ALIGN(8) volatile ULONG64 Fence[3] = { 4, 4, 7 };   // 三条队列的进度栅栏内存
  ULONG Held = 0, q, j;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Eng->HwSchActive = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckPingDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Iface.DxgkCbInvalidateHwContext = FakeInvalidateHwContext;
  g_HoldInvSt = (Mode == 1) ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
  g_HoldInvCalls = 0;
  g_HoldInvCtx = NULL;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4106;
  G->Ref = 2;
  G->Slot = -1;
  G->State = RKG_GROUP_DEAD;                         // 复位核心已终止的样子
  G->hHwContext = Ctx;
  G->PendInvalidate = (Mode != 2) ? TRUE : FALSE;
  InitializeListHead(&G->HeldList);
  G->QueueCount = 6;
  for (q = 0; q < G->QueueCount; q++) {
    Storage.Queues[q].Group = G;
    Storage.Queues[q].Index = q;
    InitializeListHead(&Storage.Queues[q].Pending);
    InitializeListHead(&Storage.Queues[q].InFlight);
    G->Queues[q] = &Storage.Queues[q];
  }
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  // 没有标记时是正常退役：不暂扣
  KCHECK(!RkgHwqHoldJob(G, G->Queues[3], (PVOID)&Fence[0], 5, STATUS_IO_TIMEOUT),
    "group 4106 without HwqHoldArm: the job is not held (written as before)");
  // 复位核心收尾组 4106 的样子：置标记，六笔带错作业，清标记
  ULONG mark = KmdLogMark();
  G->HwqHoldArm = TRUE;
  for (q = 0; q < 3; q++) {
    for (j = 0; j < 2; j++) {
      Held += RkgHwqHoldJob(G, G->Queues[Cs[q]], (PVOID)&Fence[q], Jobs[q][j], STATUS_IO_TIMEOUT) ? 1u : 0u;
    }
  }
  G->HwqHoldArm = FALSE;
  KCHECK(Held == 6 && Fence[0] == 4 && Fence[1] == 4 && Fence[2] == 7 && FenceSignalReports() == 0 &&
         KmdLogFind(mark, "group 4106 cs 3 progress fence at") != NULL && KmdLogFind(mark, "value 5 held, not written") != NULL,
    "board values: %lu of 6 failed jobs held, fences %llu %llu %llu (want 4 4 7, nothing written), %lu fence reports",
    Held, Fence[0], Fence[1], Fence[2], FenceSignalReports());

  mark = KmdLogMark();
  Reset.NodeOrdinal = 0;
  Reset.EngineOrdinal = 0;
  NTSTATUS St = RkgDxgkResetHwEngine(Dev, &Reset);
  ULONG w = (Mode == 0) ? 0u : 1u;
  KCHECK(Fence[0] == Want[0][w] && Fence[1] == Want[1][w] && Fence[2] == Want[2][w] && FenceSignalReports() == 3u * w,
    "after ResetHwEngine: fences %llu %llu %llu (want %llu %llu %llu), %lu MONITORED_FENCE_SIGNALED (want %lu)",
    Fence[0], Fence[1], Fence[2], Want[0][w], Want[1][w], Want[2][w], FenceSignalReports(), 3u * w);
  if (Mode == 0) {
    KCHECK(St == STATUS_SUCCESS && g_HoldInvCalls == 1 && g_HoldInvCtx == Ctx && G->PendInvalidate == FALSE &&
           KmdLogFind(mark, "held value 6 (2 job(s), fence memory 4 when held, 4 before settling) discarded") != NULL &&
           KmdLogFind(mark, "held value 9 (2 job(s), fence memory 7 when held, 7 before settling) discarded") != NULL,
      "invalidate succeeds: status 0x%08lx, %lu callback(s) with context %p, the three held values are discarded", St,
      g_HoldInvCalls, g_HoldInvCtx);
  } else if (Mode == 1) {
    KCHECK(St == STATUS_UNSUCCESSFUL && g_HoldInvCalls == 1 &&
           KmdLogFind(mark, "held value 6 (2 job(s), fence memory 4 when held, 4 before settling) written back: "
                            "DxgkCbInvalidateHwContext failed") != NULL,
      "invalidate fails: status 0x%08lx (want STATUS_UNSUCCESSFUL, adapter reset), the held values are written back", St);
  } else {
    KCHECK(St == STATUS_SUCCESS && g_HoldInvCalls == 0 &&
           KmdLogFind(mark, "written back: ResetHwEngine ended without an invalidate result for the group") != NULL,
      "no invalidate result for the group: status 0x%08lx, %lu callback(s), the held values are written back", St,
      g_HoldInvCalls);
  }

  RkgHwqWinAbandonAll(Dev, "end of test case");     // 成功返回时开了复位窗口：窗口表是模块级的，用例结束前关掉
  RemoveEntryList(&G->WddmLink);
  Dev->Iface.DxgkCbInvalidateHwContext = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 硬件调度下驱动杀组（作业超时）之后的进度栅栏：暂扣到系统调 ResetHwEngine 作废硬件上下文（group.c 的
// RkgGroupKillExLocked 置来源 KILL；hwq_exec.c 排空待作废组的提交时置 WAITCTX；hwq.c 结算、拆队列补写、整卡复位丢弃）。
// 作业走真实的提交与排空（RkgHwqSubmitToQueue → RkgHwqDrainSubmitLocked 挂进组的待发链），再由用例挪到在飞链（主机上
// 没有环与门铃，推入由用例代做），然后照 submit.c 的 RkgSchedCheckTimeoutsLocked 置 Timedout、在 HwGate 与 SchedLock 下
// RkgGroupKillLocked(RKG_KILL_JOB_TIMEOUT)。组在槽上，固件确认 TERMINATE（FinishHangDoorbell）。
// 开发板实测（d3d12probe -hang）：组 4111 在 CSG 4、硬件上下文 FFFF888F3A4FEEB0，三条硬件队列
// cs 3/4/5 的进度栅栏杀组前 4、4、7，在飞作业（进度值、DMA 地址 + 长度，提交 flags 0x0）cs 3：5 1fb3f0000+152、
// 6 1fb3d0000+312；cs 4：5 1fb3e0000+112、6 1fb3c0000+272；cs 5：8 1fff41c00+736、9 1fff42400+1064，以 0xc00000b5 带错退役。
// 当时驱动当场写出 5、5、8 并报 MONITORED_FENCE_SIGNALED，约 151 ms 后系统才作废上下文，应用读到 first=0x1。修好之后
// 杀组不写栅栏、不报完成，只报一次 GPU_ENGINE_TIMEOUT；作废回调成功时三格丢弃，栅栏留给系统了结。
//  - Mode 0：杀组之后 cs 3 又到一笔（进度值 7，设想值），并进 cs 3 的格；ResetHwEngine 作废成功，三格丢弃，驱动一笔不写。
//  - Mode 1：作废之前系统拆 cs 3（RkgGroupRemoveHwQueue，设想的次序）：cs 3 的格当场补写到 6、报一次完成；ResetHwEngine
//    作废成功，cs 4、cs 5 的格丢弃。
//  - Mode 2：作废之前升级为整卡复位（ResetFromTimeout 返回之前丢弃全表，设想的次序）：三格丢弃，驱动一笔不写。
VOID TestHwSchKillHold(ULONG Mode)
{
  static const char *const Names[3] = { "hwsch-kill-hold-invalidated", "hwsch-kill-hold-queue-destroyed",
                                        "hwsch-kill-hold-adapter-reset" };
  static const ULONG   Cs[3] = { 3, 4, 5 };
  static const ULONG64 Jobs[3][2] = { { 5, 6 }, { 5, 6 }, { 8, 9 } };
  static const ULONG64 DmaVa[3][2] = { { 0x1fb3f0000ull, 0x1fb3d0000ull }, { 0x1fb3e0000ull, 0x1fb3c0000ull },
                                       { 0x1fff41c00ull, 0x1fff42400ull } };
  static const UINT    DmaSize[3][2] = { { 152, 312 }, { 112, 272 }, { 736, 1064 } };
  const HANDLE Ctx = (HANDLE)(ULONG_PTR)0xFFFF888F3A4FEEB0ull;
  KmdCaseBegin(Names[Mode]);
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG TilerOom;
  } Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_VM Vm = {0};
  RKG_DEVICE D = {0};
  RKG_HWCTX H = {0};
  RKG_HWQ W[3] = {0};
  DXGKARG_SUBMITCOMMANDTOHWQUEUE A;
  DXGKARG_RESETHWENGINE Reset = {0};
  DECLSPEC_ALIGN(8) volatile ULONG64 Fence[3] = { 4, 4, 7 };   // 三条队列的进度栅栏内存，杀组前的值
  ULONG InFlight = 0, q, j;
  NTSTATUS St;
  BOOLEAN SubOk = TRUE;
  KIRQL Irql;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Eng->HwSchActive = 1;
  g_HangSlot = 4;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, FinishHangDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Iface.DxgkCbInvalidateHwContext = FakeInvalidateHwContext;
  g_HoldInvSt = STATUS_SUCCESS;
  g_HoldInvCalls = 0;
  g_HoldInvCtx = NULL;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4111;
  G->Ref = 2;
  G->Slot = 4;
  G->State = RKG_GROUP_ACTIVE;
  G->hHwContext = Ctx;
  G->SchedLogContext = (HANDLE)&H;
  InitializeListHead(&G->HeldList);
  G->QueueCount = 6;
  for (q = 0; q < G->QueueCount; q++) {
    Storage.Queues[q].Group = G;
    Storage.Queues[q].Index = q;
    InitializeListHead(&Storage.Queues[q].Pending);
    InitializeListHead(&Storage.Queues[q].InFlight);
    G->Queues[q] = &Storage.Queues[q];
  }
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[4].In = &CsgIn;
  Eng->Slots[4].Out = &CsgOut;
  Eng->Slots[4].Group = G;

  // 设备 → 硬件上下文 → 三条硬件队列：排空按这条链摘各队列的待发表
  D.Magic = RKG_DEVICE_MAGIC;
  D.Dev = Dev;
  InitializeListHead(&D.CtxList);
  InitializeListHead(&D.HwCtxList);
  H.Magic = RKG_HWCTX_MAGIC;
  H.Dev = Dev;
  H.Device = &D;
  H.Group = G;
  InitializeListHead(&H.HwQList);
  InsertTailList(&D.HwCtxList, &H.DevLink);
  for (q = 0; q < 3; q++) {
    W[q].Magic = RKG_HWQ_MAGIC;
    W[q].OwnerKind = RKG_HWQ_OWNER_HWCTX;
    W[q].HwCtx = &H;
    W[q].Dev = Dev;
    W[q].Device = &D;
    W[q].CsIndex = Cs[q];
    W[q].QueuePath = RKG_HWQ_QPATH_GROUP;
    W[q].Queue = G->Queues[Cs[q]];
    KeInitializeSpinLock(&W[q].SubLock);
    InitializeListHead(&W[q].Subs);
    InitializeListHead(&W[q].SysLink);
    InsertTailList(&H.HwQList, &W[q].Link);
  }
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  InsertTailList(&Dev->DevList, &D.Link);
  KeReleaseSpinLock(&Dev->DevListLock, Irql);

  // 开发板实测的六笔提交（没有私有数据：流 = DMA 缓冲），排空挂进组的待发链，再挪到在飞链
  for (q = 0; q < 3; q++) {
    for (j = 0; j < 2; j++) {
      RtlZeroMemory(&A, sizeof(A));
      A.hHwQueue = &W[q];
      A.HwQueueProgressFenceId = Jobs[q][j];
      A.DmaBufferVirtualAddress = DmaVa[q][j];
      A.DmaBufferSize = DmaSize[q][j];
      A.HwQueueProgressFenceCpuVa = (PVOID)&Fence[q];
      St = RkgHwqSubmitToQueue(Dev, &W[q], &A);
      SubOk = SubOk && St == STATUS_SUCCESS;
    }
  }
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgHwqDrainSubmitLocked(Eng);
  for (q = 0; q < 3; q++) {
    RKG_QUEUE *Q = G->Queues[Cs[q]];

    while (!IsListEmpty(&Q->Pending)) {
      InsertTailList(&Q->InFlight, RemoveHeadList(&Q->Pending));
      InFlight++;
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(SubOk && InFlight == 6 && Fence[0] == 4 && Fence[1] == 4 && Fence[2] == 7,
    "six board submissions accepted and in flight on group 4111 cs 3/4/5: %lu in flight, fences %llu %llu %llu",
    InFlight, Fence[0], Fence[1], Fence[2]);

  // 作业超时：照 RkgSchedCheckTimeoutsLocked 置 Timedout 再杀组
  ULONG mark = KmdLogMark();
  ULONG Notes0 = KmdNotifyCount();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  G->Timedout = TRUE;
  RkgGroupKillLocked(G, RKG_KILL_JOB_TIMEOUT);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && G->PendInvalidate != 0 &&
         G->HwqHoldArm == RKG_HWQ_HOLD_SRC_NONE &&
         KmdLogFind(mark, "group 4111 killed (destroyed 0 timedout 1 fatal_queues 00000000) cause job timeout, "
                          "report GPU_ENGINE_TIMEOUT") != NULL,
    "job timeout kills group 4111 on CSG 4: state %lu, slot %ld, pending invalidate %u, hold source %u after the kill",
    G->State, G->Slot, (ULONG)G->PendInvalidate, (ULONG)G->HwqHoldArm);
  KCHECK(Fence[0] == 4 && Fence[1] == 4 && Fence[2] == 7 && KmdNotifyCount() == Notes0 &&
         KmdLogFind(mark, "hwq: group killed by the driver: group 4111 cs 3 progress fence at") != NULL &&
         KmdLogFind(mark, "value 5 held, not written (fence memory 4, job failed 0xc00000b5)") != NULL &&
         KmdLogFind(mark, "value 8 held, not written (fence memory 7, job failed 0xc00000b5)") != NULL &&
         KmdLogFind(mark, "after the job failed") == NULL,
    "board values: the six failed jobs are held, fences %llu %llu %llu (want 4 4 7; the board wrote 5 5 8), %lu "
    "notification(s) under the lock (want 0)", Fence[0], Fence[1], Fence[2], KmdNotifyCount() - Notes0);
  RkgSchedTimeoutReportFlush(Eng);
  const DXGKARGCB_NOTIFY_INTERRUPT_DATA *T = KmdNotifyAt(Notes0);
  KCHECK(KmdNotifyCount() == Notes0 + 1 && T != NULL && T->InterruptType == DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT &&
         FenceSignalReports() == 0,
    "after the lock: one GPU_ENGINE_TIMEOUT and no MONITORED_FENCE_SIGNALED: notifications %lu, type %d, fence reports %lu",
    KmdNotifyCount() - Notes0, (T != NULL) ? (int)T->InterruptType : -1, FenceSignalReports());

  if (Mode == 0) {
    // 作废之前 cs 3 又到一笔：排空时带错退役，并进 cs 3 的格
    RtlZeroMemory(&A, sizeof(A));
    A.hHwQueue = &W[0];
    A.HwQueueProgressFenceId = 7;
    A.DmaBufferVirtualAddress = 0x1fb3f0000ull;
    A.DmaBufferSize = 152;
    A.HwQueueProgressFenceCpuVa = (PVOID)&Fence[0];
    mark = KmdLogMark();
    St = RkgHwqSubmitToQueue(Dev, &W[0], &A);
    RkgHwGateShared(Eng);
    RkgLockAcquire(&Eng->SchedLock);
    RkgHwqDrainSubmitLocked(Eng);
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    KCHECK(St == STATUS_SUCCESS && Fence[0] == 4 && FenceSignalReports() == 0 && G->HwqHoldArm == RKG_HWQ_HOLD_SRC_NONE &&
           KmdLogFind(mark, "hwq: submission (progress fence 7) on group 4111 cs 3 dropped: group 4111 waits for the OS to "
                            "invalidate its hw context") != NULL &&
           KmdLogFind(mark, "the progress fence is held with the killed jobs' until the invalidate result") != NULL,
      "a submission after the kill (cs 3, value 7) is held too: status 0x%08lx, fence %llu, fence reports %lu", St, Fence[0],
      FenceSignalReports());
  } else if (Mode == 1) {
    // 作废之前拆 cs 3：拆队列返回之前把 cs 3 的格补写
    mark = KmdLogMark();
    RkgGroupRemoveHwQueue(Eng, G, 3);
    KCHECK(Fence[0] == 6 && Fence[1] == 4 && Fence[2] == 7 && FenceSignalReports() == 1 && G->Queues[3]->Dead &&
           KmdLogFind(mark, "hwq: hw queue destroy: group 4111 cs 3 progress fence at") != NULL &&
           KmdLogFind(mark, "held value 6 (2 job(s), fence memory 4 when held, 4 before settling) written back: the hw queue "
                            "is destroyed before its hw context is invalidated") != NULL,
      "hw queue cs 3 destroyed before the invalidation: fences %llu %llu %llu (want 6 4 7), fence reports %lu (want 1)",
      Fence[0], Fence[1], Fence[2], FenceSignalReports());
  }

  if (Mode == 2) {
    // 升级为整卡复位：ddi.c 的 ResetFromTimeout 返回之前丢弃全表（系统了结时已写进度栅栏）
    mark = KmdLogMark();
    RkgHwqHoldAbandonAll(Eng, "ResetFromTimeout");
    KCHECK(Fence[0] == 4 && Fence[1] == 4 && Fence[2] == 7 && FenceSignalReports() == 0 &&
           KmdLogFind(mark, "hwq: ResetFromTimeout: group 4111 cs 3 progress fence at") != NULL &&
           KmdLogFind(mark, "held value 9 (2 job(s), fence memory 7 when held) dropped: the adapter is reset or restarted") !=
             NULL,
      "adapter reset before the invalidation: the held values are dropped, fences %llu %llu %llu, fence reports %lu",
      Fence[0], Fence[1], Fence[2], FenceSignalReports());
  } else {
    mark = KmdLogMark();
    Reset.NodeOrdinal = 0;
    Reset.EngineOrdinal = 0;
    St = RkgDxgkResetHwEngine(Dev, &Reset);
    KCHECK(St == STATUS_SUCCESS && g_HoldInvCalls == 1 && g_HoldInvCtx == Ctx && G->PendInvalidate == FALSE &&
           KmdLogFind(mark, "group(s) killed by the driver (timeout or job error) wait for their hw context") != NULL,
      "ResetHwEngine invalidates hw context FFFF888F3A4FEEB0 of the killed group: status 0x%08lx, %lu callback(s) with %p, "
      "pending %u", St, g_HoldInvCalls, g_HoldInvCtx, (ULONG)G->PendInvalidate);
    KCHECK(Fence[0] == ((Mode == 1) ? 6u : 4u) && Fence[1] == 4 && Fence[2] == 7 &&
           FenceSignalReports() == ((Mode == 1) ? 1u : 0u) &&
           KmdLogFind(mark, (Mode == 1) ? "held value 6 (2 job(s), fence memory 4 when held, 4 before settling) discarded"
                                        : "held value 7 (3 job(s), fence memory 4 when held, 4 before settling) discarded") !=
             NULL &&
           KmdLogFind(mark, "held value 9 (2 job(s), fence memory 7 when held, 7 before settling) discarded") != NULL &&
           ((Mode == 1) ? KmdLogFind(mark, "group 4111 cs 3 progress fence at") == NULL : TRUE),
      "after the invalidation the held values are discarded: fences %llu %llu %llu, fence reports %lu",
      Fence[0], Fence[1], Fence[2], FenceSignalReports());
    RkgHwqWinAbandonAll(Dev, "end of test case");   // 成功返回时开了复位窗口：窗口表是模块级的，用例结束前关掉
  }
  mark = KmdLogMark();
  RkgHwqHoldAbandonAll(NULL, "end of test case");   // 暂扣表是模块级的：结算之后应已空
  KCHECK(KmdLogFind(mark, "hwq: end of test case: group") == NULL, "the hold table is empty at the end of the case");

  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  RemoveEntryList(&D.Link);
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  RemoveEntryList(&G->WddmLink);
  g_HangSlot = 7;
  Dev->Iface.DxgkCbInvalidateHwContext = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 两个应用各挂一次、各被作业超时杀掉之后，系统调来的这一次 ResetHwEngine 判不过复位核心：这一片的注入就是开关
// EngineReset = 0（docs/display/scanout/hw-flip-queue/board-checks.psd1 的 tdr-flush 与 tdr-order，让 d3d12probe
// -hang 的每一次挂死都升级成整卡复位）。两次 GPU_ENGINE_TIMEOUT 都报给系统；失败返回之前，驱动杀掉的两个组的硬件
// 上下文照样逐个作废——作废是系统把那个设备置错、不再向它提交的唯一途径（docs/external/dxgkrnl/tdr.md 的"作废的
// 上下文"一行）。跳过它时整卡复位之后只有一个应用读到 device_reset，另一个读到 hr=0x00000000 name=ok。
// 开发板实测（32.26.1214.1905，DSP-SCAN-HWFQ:tdr-order）：组 4124、4125 在 41720.947 与 41720.962 各自被杀（engine
// timeout #1、#2），41721.2018 的 ResetHwEngine 322 us 回 0xc0000001、0 victim(s)，两组的暂扣格都写成"被杀在取受害表
// 之后、等下一次 ResetHwEngine 作废"，随后整卡复位，a1 读到 device_reset、a2 读到 hr=0x00000000 name=ok。
// 组号、槽号与上下文句柄是设想值；两组各在 CSG 1、2，两次杀组各认一次 TERMINATE（门铃）。暂扣格与栅栏的结算由
// hwsch-kill-hold-* 三例覆盖，这里不带在飞作业。
VOID TestHwSchKillResetEscalate(VOID)
{
  static const ULONG  GroupId[2] = { 4124, 4125 };
  static const ULONG  Slot[2] = { 1, 2 };
  static const HANDLE Ctx[2] = { (HANDLE)(ULONG_PTR)0xFFFFAF85879D0000ull, (HANDLE)(ULONG_PTR)0xFFFFAF8587C00000ull };
  KmdCaseBegin("hwsch-kill-reset-escalate");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT CsgIn[2] = {{0}};
  CSF_CSG_OUTPUT CsgOut[2] = {{0}};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage[2] = {0};
  RKG_VM Vm[2] = {{0}};
  RKG_HWCTX H[2] = {{0}};
  DXGKARG_RESETHWENGINE Reset = {0};
  ULONG Notes0, mark, g, q;
  NTSTATUS St;

  EngineReady(Eng);
  Eng->EngineReset = 0;                              // 这一片的注入：复位核心直接回失败，挂死升级整卡复位
  Eng->HwSchActive = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckCsgDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Iface.DxgkCbInvalidateHwContext = FakeInvalidateHwContext;
  g_HoldInvSt = STATUS_SUCCESS;
  g_HoldInvCalls = 0;
  g_HoldInvCtx = NULL;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 2;

  for (g = 0; g < 2; g++) {
    RKG_GROUP *G = &Storage[g].Group;

    Vm[g].Eng = Eng;
    CsgIn[g].Req = CSF_CSG_STATE_START;
    CsgOut[g].Ack = CSF_CSG_STATE_START;
    Eng->Slots[Slot[g]].In = &CsgIn[g];
    Eng->Slots[Slot[g]].Out = &CsgOut[g];
    Eng->Slots[Slot[g]].Group = G;
    H[g].Group = G;
    G->Eng = Eng;
    G->Vm = &Vm[g];
    G->Wddm = TRUE;
    G->Handle = GroupId[g];
    G->Ref = 2;
    G->Slot = (LONG)Slot[g];
    G->State = RKG_GROUP_ACTIVE;
    G->hHwContext = Ctx[g];
    G->SchedLogContext = (HANDLE)&H[g];
    InitializeListHead(&G->HeldList);
    G->QueueCount = 6;
    for (q = 0; q < G->QueueCount; q++) {
      Storage[g].Queues[q].Group = G;
      Storage[g].Queues[q].Index = q;
      InitializeListHead(&Storage[g].Queues[q].Pending);
      InitializeListHead(&Storage[g].Queues[q].InFlight);
      G->Queues[q] = &Storage[g].Queues[q];
    }
    InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  }

  // 两个应用先后作业超时：每次杀组各置"待作废"标记，放锁之后各报一次 GPU_ENGINE_TIMEOUT
  Notes0 = KmdNotifyCount();
  for (g = 0; g < 2; g++) {
    RKG_GROUP *G = &Storage[g].Group;

    g_HangSlot = Slot[g];
    mark = KmdLogMark();
    RkgHwGateShared(Eng);
    RkgLockAcquire(&Eng->SchedLock);
    G->Timedout = TRUE;
    RkgGroupKillLocked(G, RKG_KILL_JOB_TIMEOUT);
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && G->PendInvalidate != 0 &&
           KmdLogFind(mark, "cause job timeout, report GPU_ENGINE_TIMEOUT") != NULL,
      "job timeout kills group %lu on CSG %lu: state %lu, slot %ld, pending invalidate %u",
      GroupId[g], Slot[g], G->State, G->Slot, (ULONG)G->PendInvalidate);
    RkgSchedTimeoutReportFlush(Eng);               // 调度主循环放掉锁与 HwGate 之后补报（submit.c）
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *T = KmdNotifyAt(Notes0 + g);
    KCHECK(KmdNotifyCount() == Notes0 + g + 1 && T != NULL && T->InterruptType == DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT,
      "the timeout of group %lu is reported to the OS: notifications %lu, type %d",
      GroupId[g], KmdNotifyCount() - Notes0, (T != NULL) ? (int)T->InterruptType : -1);
  }
  g_HangSlot = 7;

  // 系统随后调来的 ResetHwEngine：复位核心因为开关为 0 直接回失败，两组的上下文在失败返回之前作废
  mark = KmdLogMark();
  Reset.NodeOrdinal = 0;
  Reset.EngineOrdinal = 0;
  St = RkgDxgkResetHwEngine(Dev, &Reset);
  KCHECK(St == STATUS_UNSUCCESSFUL && g_HoldInvCalls == 2 && Storage[0].Group.PendInvalidate == FALSE &&
         Storage[1].Group.PendInvalidate == FALSE,
    "ResetHwEngine fails with EngineReset = 0 but invalidates both killed contexts first: status 0x%08lx, %lu "
    "callback(s), pending %u %u", St, g_HoldInvCalls, (ULONG)Storage[0].Group.PendInvalidate,
    (ULONG)Storage[1].Group.PendInvalidate);
  KCHECK(KmdLogFind(mark, "hwq: reset hw engine node 0: 2 group(s) killed by the driver (timeout or job error) wait "
                          "for their hw context to be invalidated, added to the victim list as culprits") != NULL &&
         KmdLogFind(mark, "(group 4124, killed earlier by the driver (timeout or job error)) invalidated as the cause "
                          "of the hang (collateral 0) -> STATUS_SUCCESS") != NULL &&
         KmdLogFind(mark, "(group 4125, killed earlier by the driver (timeout or job error)) invalidated as the cause "
                          "of the hang (collateral 0) -> STATUS_SUCCESS") != NULL,
    "both killed groups are in the victim list and both contexts are invalidated as culprits");
  KCHECK(KmdLogFind(mark, "hwq: reset hw engine node 0: 2 group(s) terminated, 2 hw context(s) invalidated, 0 failed") !=
           NULL &&
         KmdLogFind(mark, "invalidate failed") == NULL,
    "the summary counts two invalidated contexts and no failure");
  mark = KmdLogMark();
  RkgHwqHoldAbandonAll(NULL, "end of test case");   // 暂扣表是模块级的：两组都没有被扣下的作业，结算之后应为空
  KCHECK(IsListEmpty(&Eng->RetireList) && KmdLogFind(mark, "hwq: end of test case: group") == NULL,
    "nothing is left behind: retire list empty %u, no held progress fence", (ULONG)IsListEmpty(&Eng->RetireList));

  for (g = 0; g < 2; g++) {
    RemoveEntryList(&Storage[g].Group.WddmLink);
  }
  Dev->Iface.DxgkCbInvalidateHwContext = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 连续挂起：单引擎复位不设最小间隔。上一次单引擎复位成功之后不久又有组挂起时，复位核心照样终止这一次的受害组、
// 返回成功（硬件调度下随后作废它的硬件上下文，应用收到 device_hung）；连续挂起交给系统的每进程上限与复位核心自身的
// 固件检查：PING 得不到应答时返回失败，由系统升级整卡复位。
// 开发板实测的两次挂起间隔（d3d12probe -hang 两个适配器背靠背，第二次挂起的复位距第一次成功的单引擎复位）：硬件调度
// 3847 ms、3813 ms、4060 ms，软件调度 2985 ms。硬件调度经 RkgDxgkResetHwEngine（每次成功之后照系统的做法调
// RkgDxgkResumeHwEngine），软件调度经 RkgDxgkResetEngine，两者共用复位核心 engreset.c 的 RkgEngineResetRun。
// 受害组是不在槽上的 CREATED 组，它的一笔未完成提交挂在扣下表上（与 preempt-suspend-timeout 同一造法；硬件队列的
// 作业对象是 sched_int.h 的调度器内部件 RKG_JOB_X，这条用例不造）。组号、提交号与上下文句柄是设想值。
typedef struct {
  RKG_GROUP Group;
  RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
  ULONG     TilerOom;
} AGAIN_GROUP;                                       // 与 group.c 的组分配布局一致

// 挂起的组：不在槽上，一笔未完成提交（Fence）在扣下表上，最后提交推到这一笔
static VOID AgainHangAdd(PGPU_DEVICE Dev, AGAIN_GROUP *S, RKG_VM *Vm, ULONG Handle, UINT Fence, HANDLE HwContext)
{
  PRKG_ENGINE      Eng = RkgEng(Dev);
  RKG_GROUP       *G = &S->Group;
  PRKG_FENCE_TRACK T = (PRKG_FENCE_TRACK)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*T), RKG_POOL_TAG);

  RtlZeroMemory(S, sizeof(*S));
  RtlZeroMemory(Vm, sizeof(*Vm));
  Vm->Eng = Eng;
  G->Eng = Eng;
  G->Vm = Vm;
  G->Wddm = TRUE;
  G->Handle = Handle;
  G->Ref = 1;                                        // 用例持有；收尾时的取放不让它归零
  G->Slot = -1;
  G->State = RKG_GROUP_CREATED;
  G->hHwContext = HwContext;
  InitializeListHead(&G->HeldList);
  T->Ref = 1;
  T->Remaining = 1;
  T->Held = TRUE;
  T->FenceId = Fence;
  T->Group = G;
  T->GroupHandle = Handle;
  InsertTailList(&G->HeldList, &T->Link);
  G->HeldCount = 1;
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  Dev->LastSubmittedFenceId = Fence;
}

// 系统发起的一次单引擎复位；硬件调度下成功之后照系统的做法调 ResumeHwEngine（关复位窗口）
static NTSTATUS AgainReset(PGPU_DEVICE Dev, BOOLEAN HwSch, NTSTATUS *Resume)
{
  NTSTATUS St;

  *Resume = STATUS_SUCCESS;
  if (HwSch) {
    DXGKARG_RESETHWENGINE  R = {0};
    DXGKARG_RESUMEHWENGINE U = {0};

    St = RkgDxgkResetHwEngine(Dev, &R);
    if (NT_SUCCESS(St)) {
      *Resume = RkgDxgkResumeHwEngine(Dev, &U);
    }
  } else {
    DXGKARG_RESETENGINE R = {0};

    St = RkgDxgkResetEngine(Dev, &R);
  }
  return St;
}

VOID TestResetAgain(const char *Name, ULONG GapMs, BOOLEAN HwSch)
{
  static const ULONG Handle[3] = { 4106, 4107, 4108 };
  static const UINT  Fence[3] = { 101, 102, 103 };
  KmdCaseBegin(Name);
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  AGAIN_GROUP S[3];
  RKG_VM Vm[3];
  HANDLE Ctx[3];
  NTSTATUS St, Res;
  ULONG mark, i;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Eng->HwSchActive = HwSch ? 1 : 0;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckPingDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Iface.DxgkCbInvalidateHwContext = FakeInvalidateHwContext;
  g_HoldInvSt = STATUS_SUCCESS;
  g_HoldInvCalls = 0;
  g_HoldInvCtx = NULL;
  g_PingMute = FALSE;
  Dev->LastCompletedFenceId = 100;
  for (i = 0; i < 3; i++) {
    Ctx[i] = HwSch ? (HANDLE)(ULONG_PTR)(0x5150u + i) : NULL;   // 软件调度的组没有硬件上下文
  }

  // 第一次挂起：组 4106 的提交 101
  AgainHangAdd(Dev, &S[0], &Vm[0], Handle[0], Fence[0], Ctx[0]);
  St = AgainReset(Dev, HwSch, &Res);
  KCHECK(St == STATUS_SUCCESS && Res == STATUS_SUCCESS && S[0].Group.State == RKG_GROUP_DEAD &&
         (UINT)Dev->LastCompletedFenceId == Fence[0],
    "first hang: reset status 0x%08lx, resume 0x%08lx, group 4106 state %lu (want DEAD %u), completed %ld (want 101)", St, Res,
    S[0].Group.State, RKG_GROUP_DEAD, Dev->LastCompletedFenceId);

  // 第二次挂起，距第一次成功的单引擎复位 GapMs（开发板实测）：仍走单引擎复位
  kshim_clock_advance_us((ULONG64)GapMs * 1000u);
  mark = KmdLogMark();
  AgainHangAdd(Dev, &S[1], &Vm[1], Handle[1], Fence[1], Ctx[1]);
  St = AgainReset(Dev, HwSch, &Res);
  KCHECK(St == STATUS_SUCCESS && Res == STATUS_SUCCESS && S[1].Group.State == RKG_GROUP_DEAD &&
         (UINT)Dev->LastCompletedFenceId == Fence[1] && KmdLogFind(mark, "STATUS_UNSUCCESSFUL") == NULL,
    "board value: second hang %lu ms after the first engine reset: reset status 0x%08lx (want STATUS_SUCCESS, a single engine "
    "reset, not an adapter reset), resume 0x%08lx, group 4107 state %lu (want DEAD %u), completed %ld (want 102)", GapMs, St, Res,
    S[1].Group.State, RKG_GROUP_DEAD, Dev->LastCompletedFenceId);
  if (HwSch) {
    KCHECK(g_HoldInvCalls == 2 && g_HoldInvCtx == Ctx[1],
      "the second hang's hw context is invalidated as well (the application gets device_hung): %lu callback(s) (want 2), last "
      "context %p (want %p)", g_HoldInvCalls, g_HoldInvCtx, Ctx[1]);
  }

  // 紧接着第三次挂起，固件不应答 PING：复位核心的固件检查不通过，返回失败交整卡复位，组不动
  mark = KmdLogMark();
  AgainHangAdd(Dev, &S[2], &Vm[2], Handle[2], Fence[2], Ctx[2]);
  g_PingMute = TRUE;
  St = AgainReset(Dev, HwSch, &Res);
  g_PingMute = FALSE;
  KCHECK(St == STATUS_UNSUCCESSFUL && S[2].Group.State == RKG_GROUP_CREATED && KmdLogFind(mark, "firmware PING failed") != NULL,
    "third hang with the firmware not answering PING: reset status 0x%08lx (want STATUS_UNSUCCESSFUL, the OS escalates to an "
    "adapter reset), group 4108 state %lu (want CREATED %u, untouched)", St, S[2].Group.State, RKG_GROUP_CREATED);

  // 第三个组没有被收尾：扣下项由用例放掉
  while (!IsListEmpty(&S[2].Group.HeldList)) {
    ExFreePoolWithTag(CONTAINING_RECORD(RemoveHeadList(&S[2].Group.HeldList), RKG_FENCE_TRACK, Link), RKG_POOL_TAG);
  }
  for (i = 0; i < 3; i++) {
    RemoveEntryList(&S[i].Group.WddmLink);
  }
  RkgHwqWinAbandonAll(Dev, "end of test case");     // 窗口表是模块级的；ResumeHwEngine 已关，这里只作防御
  Dev->Iface.DxgkCbInvalidateHwContext = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}
