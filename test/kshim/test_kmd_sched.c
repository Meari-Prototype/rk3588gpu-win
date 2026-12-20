// test_kmd_sched.c：超时检测与恢复（TDR）的状态机（ddi.c 的 ResetFromTimeout / RestartFromTimeout、reset.c、submit.c 的
//   退役表、group.c 的复位前后处理，与驱动其余源文件整份链接）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 主机上没有 MCU 固件，引擎起不来：测试按 StartDevice 启动引擎之后的样子把 Eng->State 直接置 READY，HwOn 保持 0。
// 这时 ResetFromTimeout 走"引擎 READY 而硬件不在"的一支：不碰寄存器，复位步骤只做簿记（终止组、收回 AS、复位前后
// 处理），RestartFromTimeout 把引擎置 LOST、补报最后提交的栅栏并清退役表。在途的提交用退役表上的项表示：
// 分页包写了某个 AS 上 VM 的页表而清 TLB 失败时，驱动把它的栅栏扣到复位之后（RkgRetireHoldForReset），排在它后面
// 已完成的栅栏也一起等。
// 要读写 GPU 寄存器的用例（AS0 页错误关 MMU 中断屏蔽）另用 kshim_mmio_add 登记 GPU 的 MMIO 窗口、把 Dev->Regs 指向它，
// 并把 HwOn 置真；用例末尾在 KmdDevRemove 之前把 Dev->Regs 与 HwOn 改回去。
#include "kmd_test.h"
#include "jobtimeout.h"   // 硬件调度下作业超时到期改判的纯判定（被抢走端点的占核组仍算执行/持端点）
#include "jobseq.h"       // JS_FLUSH_ID_*：RkgFlushIdSampleLocked 的三档取样
#include "suspack.h"
#include "heap.h"         // RKG_HEAP_POOL / RKG_HEAP 的布局：tiler OOM 用例按开发板实测的堆状态摆一个到了上限的堆
#include "pwrsave.h"      // RkgEngineResume
#include "rk3588gpu.h"    // RkgDriverObject / RkgSetDriverObject：DriverEntry 登记的本驱动对象（工作项的 IoObject）
#include "hwq_calc.h"     // RkgHwqHoldJob、RkgHwqHoldAbandonAll、RkgHwqWinAbandonAll：暂扣的进度栅栏与复位窗口
#include "vopmmu.h"       // GPU 断电/上电那一刻的 vop_mmu 读数、交回记录与固件启动失败的三行（第 10 节）
#include "video_calc.h"   // RKG_VID_MMU_RUN、RKG_VID_MMU_PAGE_FAULT（vop_mmu 与视频共用的寄存器偏移）
#include "reset.h"        // GpuFwReloadAndStart（固件重载启动）
#include <stdio.h>
#include <string.h>

static PGPU_DEVICE SchedDevAdd(VOID)
{
  PGPU_DEVICE Dev = KmdDevAdd();
  KmdIfaceInstall(Dev);
  return Dev;
}

// 引擎启动之后的状态（RkgEngineStartLocked 的末尾），硬件仍不在
static VOID EngineReady(PRKG_ENGINE Eng) { InterlockedExchange(&Eng->State, RKGPU_ENGINE_READY); }

// 分页包（调用者持 PagingLock）：Held 的栅栏压到复位之后，Done 的栅栏已执行完、排在它后面
static VOID PagingHeldThenDone(PGPU_DEVICE Dev, UINT Held, UINT Done)
{
  RkgLockAcquire(&Dev->PagingLock);
  RkgRetireHoldForReset(Dev, Held, 1);
  RkgRetireCompleteNow(Dev, Done, "paging");
  RkgLockRelease(&Dev->PagingLock);
}

// 最后一次 DMA_COMPLETED 上报的栅栏号；没有时回 0
static UINT LastCompletedReport(ULONG *Count)
{
  UINT f = 0;
  ULONG n = 0;
  for (ULONG i = 0; i < KmdNotifyCount(); i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d && d->InterruptType == DXGK_INTERRUPT_DMA_COMPLETED) { f = d->DmaCompleted.SubmissionFenceId; n++; }
  }
  if (Count) *Count = n;
  return f;
}

// HwGate 此刻没有任何线程持有：非阻塞地独占一次再放
static BOOLEAN HwGateFree(PRKG_ENGINE Eng)
{
  KeEnterCriticalRegion();
  BOOLEAN got = ExAcquireResourceExclusiveLite(&Eng->HwGate, FALSE);
  if (got) ExReleaseResourceLite(&Eng->HwGate);
  KeLeaveCriticalRegion();
  return got;
}

// ---- 1. 判死之后的 TDR ------------------------------------------------------------------------------------------------
// 调度线程的看门狗 ping 超时把引擎判死（原因 1），之后分页线程的 AS 命令超时（原因 4）又到达：它不经调度线程的判死门。
// 缺陷一：后到的原因覆盖了判死的原因，ResetFromTimeout 按它分流，向无响应的固件发 TERMINATE 并等满 ack 时限。
// 缺陷二：ResetFromTimeout 返回前不叫醒调度线程，判死期间暂存在无组队列上的提交要等下一笔提交或睡满才处理，
//   系统在清理期等它们的进度栅栏。
static VOID TestTdrAfterPingTimeout(VOID)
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

static VOID TestTdrMidSubmitHwGate(VOID)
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

static VOID TestTdrManualResetPending(VOID)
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

static VOID TestSlowResetPersistNotUnderCtlLock(VOID)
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
// AS0（MCU）页错误时 RkgVmHandleFaults 关掉 MMU 中断屏蔽的第 0 位，再排整机复位：固件继续访问出错的地址不再反复进中断；
// 复位、TDR、硬件调度的引擎复位与温恢复把这一位重新打开。输入：故障状态字取开发板实测的用户 AS 页错误
// status 0x047002c2（docs/kmd/memory/process-vm/testing.md）；AS0 页错误在开发板上没有出现过，地址 0x04010000 是设想值
// （MCU 的 shared 段 [0x04000000, 0x04010000) 之后的第一页）。
static VOID TestAs0FaultMasksMmuIrq(VOID)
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
  RkgVmHandleFaults(Eng, 0x1u, faults, &n);          // 只交 AS0 位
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
  RkgVmHandleFaults(Eng, 0x1u, faults, &n);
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
static VOID TestTdrThenRemove(VOID)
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

// 固件在全局门铃上确认 TERMINATE 和 PING。SUSPEND 保持开发板实测的未确认状态。确认的 CSG 槽号取 g_HangSlot（用例按
// 各自的开发板实测槽号设置，用完改回 7）。
static ULONG g_HangSlot = 7;

static BOOLEAN FinishHangDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa == GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    PRKG_ENGINE Eng = RkgEng(Dev);

    Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;
    if ((Eng->Slots[g_HangSlot].In->Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_TERMINATE) {
      Eng->Slots[g_HangSlot].Out->Ack = Eng->Slots[g_HangSlot].In->Req;
    }
  }
  return FALSE;
}

// 同一次门铃应答里也确认固件优先级重排（ENDPOINT_CONFIG）：两个组先后离槽时，留在槽上的组按公式换了 FwPrio，
// 重排就要等它的应答（RkgSchedFwPrioReorderLocked 放在杀组收尾之后）。不确认时这一等满 100 ms、把引擎判死，
// 后面那个组的杀组上报就变成 report none。只给需要两组先后离槽的用例用。
static BOOLEAN AckCsgDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_ENGINE Eng;
  ULONG       s;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa != GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    return FALSE;
  }
  Eng = RkgEng(Dev);
  Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;
  for (s = 0; s < Eng->CsgSlotCount && s < RTL_NUMBER_OF(Eng->Slots); s++) {
    if (Eng->Slots[s].In == NULL || Eng->Slots[s].Out == NULL) {
      continue;
    }
    if ((Eng->Slots[s].In->Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_TERMINATE) {
      Eng->Slots[s].Out->Ack = Eng->Slots[s].In->Req;
    } else if ((Eng->Slots[s].In->Req & CSF_CSG_ENDPOINT_CONFIG) != 0) {
      Eng->Slots[s].Out->Ack ^= CSF_CSG_ENDPOINT_CONFIG;   // 重排的应答是这一位取反（RkgCsgUpdQueue 的期望值）
    }
  }
  return FALSE;
}

// RecentProgress：节点 0 在发出 SUSPEND 之前 50 ms 刚报过进展（轮转抢占，开发板 cts-rtp 上每 5 ms 一次）。回报期限按
// 进展算是 1650000 us（render.h 的 RKG_PREEMPT_PROGRESS_LIMIT_US 1.7 s 减 50 ms）：905334 us 时还不升级，到 1650001 us
// 才升级，之后的扣报、复位与补报与按请求算的一例相同。不设时 Node0ProgressAt 为 0，按请求算 900000 us。
static VOID TestPreemptSuspendTimeout(BOOLEAN LaterFence, BOOLEAN RecentProgress)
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
static VOID TestHwSchSuspendTimeout(BOOLEAN HasHwContext)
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
static VOID TestProgressTimerKill(ULONG Mode)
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
// 在飞作业（作业对象是 submit.c 内部的结构），用例替复位核心置组的 HwqHoldArm、调 RkgHwqHoldJob 交六笔带错作业（与
// RkgJobRetire 写栅栏之前的调用相同），再调 RkgDxgkResetHwEngine：核心的快照里没有未完成项，什么也不终止；组带"待作废"
// 标记时被补进受害表，作废回调的结果由用例给。Mode 0 = 作废成功（丢弃，驱动不写），1 = 作废失败（补写，DDI 回失败），
// 2 = 组不带标记、没有作废结果（补写，DDI 回成功）。
// 开发板实测：组 4106 的三条硬件队列 cs 3/4/5，进度栅栏复位前 4、4、7，以 0xc00000b5 带错退役的作业 5、6，5、6，8、9；
// 作废回调返回 STATUS_SUCCESS，上下文句柄 FFFFCB898B058FB0（主机上只作比对值，不解引用）。作废失败的状态码与没有作废
// 结果的现场是设想值。
static NTSTATUS g_HoldInvSt;      // 作废回调要回的状态
static ULONG    g_HoldInvCalls;   // 作废回调被调的次数
static HANDLE   g_HoldInvCtx;     // 作废回调收到的上下文句柄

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

static NTSTATUS APIENTRY FakeInvalidateHwContext(IN_CONST_PDXGKARGCB_INVALIDATEHWCONTEXT Args)
{
  g_HoldInvCalls++;
  g_HoldInvCtx = Args->hHwContext;
  return g_HoldInvSt;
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

static VOID TestHwSchResetHold(ULONG Mode)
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
// RkgGroupKillExLocked 置来源 KILL；submit.c 排空待作废组的提交时置 WAITCTX；hwq.c 结算、拆队列补写、整卡复位丢弃）。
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
static VOID TestHwSchKillHold(ULONG Mode)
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
static VOID TestHwSchKillResetEscalate(VOID)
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
// RkgDxgkResumeHwEngine），软件调度经 RkgDxgkResetEngine，两者共用复位核心 RkgErRunReset。
// 受害组是不在槽上的 CREATED 组，它的一笔未完成提交挂在扣下表上（与 preempt-suspend-timeout 同一造法；硬件队列的
// 作业对象是 submit.c 内部的结构，主机上造不出）。组号、提交号与上下文句柄是设想值。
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

static VOID TestResetAgain(const char *Name, ULONG GapMs, BOOLEAN HwSch)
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

// ---- 6. 汇总行的变化签名按无符号累加 ------------------------------------------------------------------------------------
// 调度线程每轮按整份计数与两个节点 fence 算一份变化签名，变了才打汇总行。签名按无符号 64 位、模 2^64 乘加，每个计数按
// 32 位原样零扩展：计数再大也只是回绕，不会走进有符号溢出的未定义行为。下面的期望值用与实现同一算法的脚本算出（无符号、
// 模 2^64），不手推。A1 的两个栅栏是开发板实测的停设备汇总行取值（`fence submitted 87655 completed 87655`，
// docs/d3d-umd/gallium/device-lost/troubleshooting.md 第 174 行）；A2～A5 是设想值，取有符号溢出与符号位的边界。
static VOID TestWStatSigUnsigned(VOID)
{
  KmdCaseBegin("wstat-sig-unsigned");
  LONG c[64];

  RtlZeroMemory(c, sizeof c);
  ULONG64 a1 = RkgWStatSigCalc(c, 4, 87655, 87655);
  KCHECK(a1 == 0x0000000037DCA5DCull,
    "A1 four zero counters, board fences submitted/completed 87655: signature 0x%016llx (want 0x0000000037DCA5DC)", a1);

  for (ULONG i = 0; i < 64; i++) {
    c[i] = 0x7FFFFFFF;
  }
  ULONG64 a2 = RkgWStatSigCalc(c, 64, 0x7FFFFFFF, 0x7FFFFFFF);
  KCHECK(a2 == 0x3696F14D1DE72CFCull,
    "A2 sixty-four counters 0x7FFFFFFF, both fences 0x7FFFFFFF: signature 0x%016llx (want 0x3696F14D1DE72CFC)", a2);

  c[63] = (LONG)0x80000000;                          // 最后一个计数是 0x80000000（LONG 的负数）
  ULONG64 a3 = RkgWStatSigCalc(c, 64, 0x7FFFFFFF, 0x7FFFFFFF);
  KCHECK(a3 == 0x3696F14D1DE72CFDull,
    "A3 A2 with the last counter 0x80000000: signature 0x%016llx (want 0x3696F14D1DE72CFD, A2 + 1)", a3);

  c[63] = 0x7FFFFFFF;
  c[0] = (LONG)0x80000000;                           // 第一个计数是 0x80000000：位于 3^63 那一档
  ULONG64 a4 = RkgWStatSigCalc(c, 64, 0x7FFFFFFF, 0x7FFFFFFF);
  KCHECK(a4 == 0x09A7A9269BBC16A7ull,
    "A4 A2 with the first counter 0x80000000: signature 0x%016llx (want 0x09A7A9269BBC16A7, A2 + 3^63 mod 2^64)", a4);

  LONG m[4] = { -1, -1, -1, -1 };                    // 两个栅栏越过 LONG 上限之后的样子
  ULONG64 a5 = RkgWStatSigCalc(m, 4, (LONG)0x80000000, (LONG)0x80000001);
  KCHECK(a5 == 0x0000150A00000029ull,
    "A5 four counters -1, fences 0x80000000/0x80000001: signature 0x%016llx (want 0x0000150A00000029)", a5);

  KCHECK(a2 != a3 && a2 != a4,
    "one counter change changes the signature: A2 0x%016llx, A3 0x%016llx, A4 0x%016llx", a2, a3, a4);
  KmdCaseEnd();
}

// ---- 6b. 空闲换出的宽限门与提交等回槽的读数 ------------------------------------------------------------------------------
// 板上现象：硬件调度（HwSch=1）下 build_tlas_8x8 / build_tlas_64x64 第一遍偏高、每遍都有离群大值；同一请求里的
// rtperf-hwsch0（HwSch=0）五次采样极差都在 40 µs 以内。两次采样之间组是空闲的，判读要能回答"这一次采样先在等重新
// 绑槽吗、等了多久"，所以这里核两件真东西：
//   A. 换出对象的宽限门：走真实的 RkgSchedPickSuspendLocked（两趟扫描），它挑出的组决定谁被换出去；
//   B. 读数：走真实的提交路径（RkgHwqDrainSubmitLocked 把硬件队列的待发表摘到待发链）→ 真实的绑槽步
//      （RkgSchedBindWaitingLocked），核 offslot / back / us / max 与 bound 行里的 waited，再核两行计数的长度
//      没有超过 log.c 的单行上限（512，超了板上会被截断，判读时看不到）。
// 不影响抢占与公平性：门只改"换谁"不改"换不换"——只剩一个候选时照换（OtherCandidate = 0 直接放行），等槽组不会被
// 饿死；时间片轮转（Busy = TRUE）根本不走这道门（判据是连续在槽满一个时间片）；系统抢占（RKG_SUSP_PREEMPT）由
// DxgkDdiPreemptCommand 发起，不经过 RkgSchedPickSuspendLocked。
#define SCHED_LOG_LINE_MAX  512u                       // 与 log.c 的 GPU_LOG_LINE_MAX 相同（那边不导出给单测）

// 预留区全部叶表已链接的进程（RkgProcessResvLinked 只读 Magic / LeafCount / ResvSize / LinkedMask，不需要真进程）
typedef struct _SCHED_FAKE_PROC {
  RKG_PROCESS P;
  RKG_VM      Vm;                                    // 组上挂的 VM（AS 簿记；用例直接摆 ActiveCnt / AsId）
  ULONG       Pad[64];                               // 绑定路径会按进程的叶表索引读掩码，留出余量免得越界
} SCHED_FAKE_PROC;

static VOID
FakeProcInit (SCHED_FAKE_PROC *F, PRKG_ENGINE Eng)
{
  ULONG i;

  RtlZeroMemory(F, sizeof *F);
  F->P.Magic = RKG_PROCESS_MAGIC;
  F->P.LeafCount = RKG_RESV_LEAVES;
  F->P.ResvSize = (ULONG64)RKG_RESV_LEAVES * RKG_RESV_LEAF_SPAN;
  for (i = 0; i < RKG_RESV_MASK_WORDS; i++) {
    F->P.LinkedMask[i] = 0xFFFFFFFFu;
  }
  F->Vm.Eng = Eng;
  F->Vm.Process = &F->P;
  F->Vm.RootPa = 0x100000ull;                        // VidMm 的根表：只在 ActiveCnt 为 0 时才被 RkgVmActive 用
  F->Vm.ActiveCnt = 1;                               // 已在用：RkgVmActive 走"直接用"那一支，不碰 MMU 寄存器
  F->Vm.AsId = 1;
}

// 一个在槽组的最小现场。布局与 group.c 的 RKG_GROUP_X 一致（组对象打头、后面是各队列、再是 TilerOom）：
// 换出对象的扫描会读 RKG_GX(Group)->TilerOom，这里给出它的落点。
typedef struct _SCHED_IDLE_SLOT {
  RKG_GROUP       G;
  RKG_QUEUE       Q[RKG_MAX_CS_PER_CSG];
  ULONG           TilerOom;
  SCHED_FAKE_PROC F;
} SCHED_IDLE_SLOT;

// A：两个在槽的空闲组——0 号的最近进展停在挂起之前（很旧）、但 200 µs 前才回到槽；1 号一直安静 10 ms。
// 旧规则只看最近进展 → 挑 0 号（刚恢复就被再换出去，两次绑槽之间一次作业都没推）；宽限门按"安静时长"看 → 挑 1 号。
static VOID
TestSwapIdleKeepGate (VOID)
{
  static RKG_ENGINE     EngStore;
  static SCHED_IDLE_SLOT S[2];
  PRKG_ENGINE Eng = &EngStore;
  RKG_GROUP  *Pick;
  ULONG64     Now;
  ULONG       g;

  KmdCaseBegin("swap-idle-keep-gate");
  RtlZeroMemory(&EngStore, sizeof EngStore);
  RtlZeroMemory(S, sizeof S);
  InitializeListHead(&Eng->WddmGroups);             // 参与宽限门的组挂在这条链上
  Eng->CsgSlotCount = 2;

  for (g = 0; g < 2; g++) {
    RKG_GROUP *G = &S[g].G;

    FakeProcInit(&S[g].F, Eng);
    G->Eng = Eng;
    G->Vm = &S[g].F.Vm;
    G->Wddm = TRUE;
    G->Handle = 4100u + g;
    G->Ref = 1;
    G->Slot = (LONG)g;
    G->KeepSlot = -1;
    G->State = RKG_GROUP_ACTIVE;
    G->QueueCount = 1;
    InitializeListHead(&G->HeldList);
    InitializeListHead(&G->WddmLink);
    S[g].Q[0].Group = G;
    S[g].Q[0].Index = 0;
    InitializeListHead(&S[g].Q[0].Pending);
    InitializeListHead(&S[g].Q[0].InFlight);
    G->Queues[0] = &S[g].Q[0];
    Eng->Slots[g].Group = G;
    InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  }
  Now = GpuNow100ns();
  S[0].Q[0].LastProgress = Now - 300000ull;          // 30 ms 没有进展（停在挂起之前）
  S[0].G.SlotStart = Now - 2000ull;                  // 但 200 µs 前才回到槽
  S[1].Q[0].LastProgress = Now - 100000ull;          // 10 ms 没有进展
  S[1].G.SlotStart = Now - 100000ull;

  // 旧规则会挑 0 号（最近进展最老）。宽限门：0 号安静不到 2000 µs 且还有别的候选 → 跳过它，挑一直安静的 1 号，
  // 0 号留在槽上（下一次提交不必重新绑槽）。
  Pick = RkgSchedPickSuspendLocked(Eng, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  KCHECK(Pick == &S[1].G && Eng->WStat.IdleKeeps == 1,
    "a group back on its slot 200 us ago is not swapped out: picked group %u (want 4101), idle_keep %ld",
    (Pick != NULL) ? Pick->Handle : 0u, Eng->WStat.IdleKeeps);

  // 反过来：把两个的现场对调 → 挑 0 号。
  S[0].Q[0].LastProgress = Now - 100000ull;
  S[0].G.SlotStart = Now - 100000ull;
  S[1].Q[0].LastProgress = Now - 300000ull;
  S[1].G.SlotStart = Now - 2000ull;
  Pick = RkgSchedPickSuspendLocked(Eng, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  KCHECK(Pick == &S[0].G && Eng->WStat.IdleKeeps == 2,
    "the other way round: picked group %u (want 4100), idle_keep %ld", (Pick != NULL) ? Pick->Handle : 0u,
    Eng->WStat.IdleKeeps);

  // 两个都刚回到槽：没有安静够的候选 → 放行全部（照旧规则），不饿死等槽组；这一趟不再计 idle_keep。
  S[0].G.SlotStart = Now - 2000ull;
  S[0].Q[0].LastProgress = Now - 300000ull;
  S[1].G.SlotStart = Now - 2000ull;
  S[1].Q[0].LastProgress = Now - 100000ull;
  Pick = RkgSchedPickSuspendLocked(Eng, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  KCHECK(Pick != NULL && Eng->WStat.IdleKeeps == 2,
    "no quiet candidate at all: the old rule still picks one (group %u), idle_keep stays %ld",
    (Pick != NULL) ? Pick->Handle : 0u, Eng->WStat.IdleKeeps);

  // 只剩一个候选（0 号换出后不在槽）：它刚空闲也照换，IdleKeeps 不再加。
  Eng->Slots[0].Group = NULL;
  S[1].G.SlotStart = Now - 2000ull;
  S[1].Q[0].LastProgress = Now - 300000ull;
  Pick = RkgSchedPickSuspendLocked(Eng, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  KCHECK(Pick == &S[1].G && Eng->WStat.IdleKeeps == 2,
    "the single candidate that just went idle is still swapped out: group %u, idle_keep %ld",
    (Pick != NULL) ? Pick->Handle : 0u, Eng->WStat.IdleKeeps);

  // 轮转一路（Busy = TRUE）：修掉 Idle = !Busy 把候选恒挡在外面的缺陷之后，同一扫描按连续在槽最久（SlotStart 最小）选；
  // 这里两个在槽组同档（LOW）、都满一个 50 ms 时间片，槽 0 在槽 300 ms、槽 1 在槽 100 ms → 选槽 0。
  Eng->Slots[0].Group = &S[0].G;
  Eng->TimeSliceMs = 50;
  S[0].G.SlotStart = Now - 3000000ull;
  S[1].G.SlotStart = Now - 1000000ull;
  Pick = RkgSchedPickSuspendLocked(Eng, TRUE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  KCHECK(Pick == &S[0].G,
    "the rotation scan (Busy = TRUE) picks the same-tier in-slot group that has been on its slot longest: picked %u (want 4100)",
    (Pick != NULL) ? Pick->Handle : 0u);
  S[0].G.SlotStart = Now - 1000000ull;
  S[1].G.SlotStart = Now - 3000000ull;
  Pick = RkgSchedPickSuspendLocked(Eng, TRUE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  KCHECK(Pick == &S[1].G,
    "the other way round on the rotation scan: picked %u (want 4101)", (Pick != NULL) ? Pick->Handle : 0u);

  KmdCaseEnd();
}

// 固件在门铃上确认 CSG 的 START / RESUME 与 ENDPOINT_CONFIG（与 AckCsgDoorbell 同一写法，多认状态域）。
// g_CsgStartAckMute 为真时门铃照写、一个 ack 也不抄回（"固件不确认 START"的那一场）。
static BOOLEAN g_CsgStartAckMute;
static BOOLEAN
AckStartDoorbell (PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_ENGINE Eng;
  ULONG       s;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa != GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    return FALSE;
  }
  Eng = RkgEng(Dev);
  if (g_CsgStartAckMute) {
    return FALSE;
  }
  Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;
  for (s = 0; s < Eng->CsgSlotCount && s < RTL_NUMBER_OF(Eng->Slots); s++) {
    if (Eng->Slots[s].In == NULL || Eng->Slots[s].Out == NULL) {
      continue;
    }
    if ((Eng->Slots[s].In->Req & CSF_CSG_STATE_MASK) != 0) {
      Eng->Slots[s].Out->Ack = Eng->Slots[s].In->Req;          // START / RESUME / TERMINATE 都当已执行
    } else if ((Eng->Slots[s].In->Req & CSF_CSG_ENDPOINT_CONFIG) != 0) {
      Eng->Slots[s].Out->Ack ^= CSF_CSG_ENDPOINT_CONFIG;       // 重排的应答是这一位取反
    }
  }
  return FALSE;
}

// B：提交落在不在槽的组上 → 等绑槽 → 回槽。核 offslot / back / us / max、bound 行的 waited，以及两行计数的长度。
static VOID
TestOffSlotBackCounts (VOID)
{
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  static SCHED_FAKE_PROC F;
  static RKG_GROUP       G;
  static RKG_QUEUE       Q;
  static RKG_KBO         Ring;
  static RKG_KBO         Iface;
  static RKG_KBO         Syncobjs;
  static UCHAR           RingMem[512];
  static UCHAR           IfaceMem[512];
  static CSF_GLB_INPUT   GlbIn;
  static CSF_GLB_OUTPUT  GlbOut;
  static CSF_CSG_INPUT   CsgIn[RKG_MAX_CSG_SLOTS];
  static CSF_CSG_OUTPUT  CsgOut[RKG_MAX_CSG_SLOTS];
  static RKG_DEVICE      CtxDev;
  static RKG_HWCTX       H;
  static RKG_HWQ         W;
  static RKG_JOB         J[2];                       // 第一笔已挂在待发链上，第二笔用另一个
  const char *Line;
  ULONG       Mark, s;

  KmdCaseBegin("offslot-back-counts");               // 先起用例再建设备：kshim 在 case begin 时清空锁记录，
  Dev = SchedDevAdd();                               // 建设备（RgkEngineInit 初始化 HwGate）必须在它之后
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckStartDoorbell, Dev);

  RtlZeroMemory(&G, sizeof G);
  RtlZeroMemory(&Q, sizeof Q);
  RtlZeroMemory(&Ring, sizeof Ring);
  RtlZeroMemory(&Iface, sizeof Iface);
  RtlZeroMemory(&Syncobjs, sizeof Syncobjs);
  RtlZeroMemory(CsgIn, sizeof CsgIn);
  RtlZeroMemory(CsgOut, sizeof CsgOut);
  RtlZeroMemory(&CtxDev, sizeof CtxDev);
  RtlZeroMemory(&H, sizeof H);
  RtlZeroMemory(&W, sizeof W);
  FakeProcInit(&F, Eng);

  Eng->CsgSlotCount = RKG_MAX_CSG_SLOTS;
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    Eng->Slots[s].In = &CsgIn[s];
    Eng->Slots[s].Out = &CsgOut[s];
  }
  Ring.GpuVa = 0x200000ull;
  Ring.Cpu = RingMem;
  Ring.Size = sizeof RingMem;
  Iface.GpuVa = 0x300000ull;
  Syncobjs.GpuVa = 0x400000ull;
  Iface.Cpu = IfaceMem;
  Iface.Size = sizeof IfaceMem;

  G.Eng = Eng;
  G.Vm = &F.Vm;
  G.Wddm = TRUE;
  G.Handle = 4105;
  G.Ref = 1;
  G.Slot = -1;                                       // 不在槽：下一笔提交要先绑槽
  G.KeepSlot = -1;
  G.State = RKG_GROUP_CREATED;
  G.QueueCount = 1;
  InitializeListHead(&G.HeldList);
  InitializeListHead(&G.WddmLink);
  Q.Group = &G;
  Q.Index = 0;
  Q.Ring = &Ring;
  Q.Iface = &Iface;
  Q.RingSize = 4096u;
  Q.Prio = 8u;
  InitializeListHead(&Q.Pending);
  InitializeListHead(&Q.InFlight);
  G.Queues[0] = &Q;
  G.Syncobjs = &Syncobjs;
  InsertTailList(&Eng->WddmGroups, &G.WddmLink);

  // 设备 → 硬件上下文 → 硬件队列三条链：提交路径（RkgHwqDrainSubmitLocked）从这里摘待发表
  CtxDev.Dev = Dev;
  InitializeListHead(&CtxDev.CtxList);               // 本驱动上下文表（排空路径会遍历它）
  InitializeListHead(&CtxDev.HwCtxList);
  InsertTailList(&Dev->DevList, &CtxDev.Link);
  H.Dev = Dev;
  H.Device = &CtxDev;
  InitializeListHead(&H.HwQList);
  InsertTailList(&CtxDev.HwCtxList, &H.DevLink);
  W.Dev = Dev;
  W.Device = &CtxDev;
  W.Queue = &Q;
  KeInitializeSpinLock(&W.SubLock);
  InitializeListHead(&W.Subs);
  InsertTailList(&H.HwQList, &W.Link);

  // 一笔硬件队列提交挂在待发表上，等调度线程排空
  RtlZeroMemory(&J[0], sizeof J[0]);
  J[0].Group = &G;
  J[0].Queue = &Q;
  J[0].Ref = 1;
  InitializeListHead(&J[0].Link);
  InsertTailList(&W.Subs, &J[0].Link);
  InterlockedExchange(&W.Staged, 1);
  KCHECK(Eng->WStat.OffSlotSubmits == 0 && Eng->WStat.OffSlotBacks == 0,
    "nothing counted before the submit: offslot %ld back %ld", Eng->WStat.OffSlotSubmits, Eng->WStat.OffSlotBacks);

  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgHwqDrainSubmitLocked(Eng);                      // 真实的提交路径：待发表 → 待发链（组不在槽 → 起算这一段等待）
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(Eng->WStat.OffSlotSubmits == 1 && G.UnboundSince != 0,
    "a submit on an off-slot group starts one wait: offslot %ld, since %llu", Eng->WStat.OffSlotSubmits,
    G.UnboundSince);

  // 同一段里再来一笔：只计第一笔。
  RtlZeroMemory(&J[1], sizeof J[1]);
  J[1].Group = &G;
  J[1].Queue = &Q;
  J[1].Ref = 1;
  InitializeListHead(&J[1].Link);
  InsertTailList(&W.Subs, &J[1].Link);
  InterlockedExchange(&W.Staged, 1);
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgHwqDrainSubmitLocked(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(Eng->WStat.OffSlotSubmits == 1,
    "a second submit in the same wait is not counted again: offslot %ld", Eng->WStat.OffSlotSubmits);

  // 1500 µs 之后绑槽步把它绑上：这一段只结算一次、记 1500 µs，并写进 bound 行。
  kshim_clock_advance_us(1500);
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedBindWaitingLocked(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G.Slot == 0 && Eng->WStat.Binds == 1 && Eng->WStat.OffSlotBacks == 1 && Eng->WStat.OffSlotBackUs == 1500 &&
         Eng->WStat.OffSlotBackMax == 1500,
    "bound after 1500 us off slot: CSG %ld, binds %ld, back %ld, us %ld, max %ld", G.Slot, Eng->WStat.Binds,
    Eng->WStat.OffSlotBacks, Eng->WStat.OffSlotBackUs, Eng->WStat.OffSlotBackMax);
  Line = KmdLogFind(Mark, "waited 1500 us off slot");
  KCHECK(Line != NULL, "the bound line carries the wait: %s", (Line != NULL) ? Line : "(line not found)");

  // 截断检测看尾部字段在不在，不看长度：kshim 自己也按同一上限截断（本用例里 sched counts 截在 479 字符、行尾停在
  // null_submit 一处），而板上 512 的截断点更靠后（实测停在 510、mid_r 一处）。长度断言 `Len < 512` 因此恒真、
  // 挡不住任何东西。这里的判据是"这一行的最后一个字段必须完整出现"：字段被拆到别的行、或被挪出行尾，用例就 FAIL。
  Eng->WStat.Submits = 805;
  Eng->WStat.Jobs = 1311;
  Eng->WStat.Pushed = 1311;
  Eng->WStat.Binds = 94;
  Eng->WStat.Retired = 804;
  Eng->WStat.Reports = 787;
  Eng->WStat.PreemptReq = 75;
  Eng->WStat.PreemptReported = 75;
  Eng->WStat.Suspends = 55;
  Eng->WStat.Resumes = 54;
  Eng->WStat.PrioReorders = 101;
  Eng->WStat.MidPreempts = 75;
  Eng->WStat.MidSuspends = 53;
  Eng->WStat.MidResumes = 52;
  Eng->WStat.MidSuspAckMax = 3126;
  Eng->WStat.OffSlotSubmits = 812;
  Eng->WStat.OffSlotBacks = 812;
  Eng->WStat.OffSlotBackUs = 456789;
  Eng->WStat.OffSlotBackMax = 4123;
  Eng->WStat.NullCtxSubmits = 812;
  Eng->WStat.SlotKept = 812;
  Eng->WStat.ReorderSkips = 75;
  Dev->LastSubmittedFenceId = 6576;
  Dev->LastCompletedFenceId = 6576;
  Mark = KmdLogMark();
  RkgWStatLog(Dev, "persist");
  Line = KmdLogFind(Mark, "sched counts (persist):");
  KCHECK(Line != NULL && strstr(Line, "null_submit 812") != NULL,
    "the counts line keeps its last field untruncated (null_submit): %s", (Line != NULL) ? Line : "(line not found)");
  Line = KmdLogFind(Mark, "sched mid (persist):");
  KCHECK(Line != NULL && strstr(Line, "mid_susp_ack_max 3126") != NULL,
    "the mid line carries the last field (mid_susp_ack_max) instead of being cut at the counts line tail: %s",
    (Line != NULL) ? Line : "(line not found)");
  Line = KmdLogFind(Mark, "sched offslot (persist):");
  KCHECK(Line != NULL && strstr(Line, "reorder_skip 75") != NULL,
    "the offslot line prints to its last field (reorder_skip): %s", (Line != NULL) ? Line : "(line not found)");
  // 用例自己摆的三个对象先下链（RemoveDevice 会把 DevList 上剩下的当池块释放）
  RemoveEntryList(&W.Link);
  RemoveEntryList(&H.DevLink);
  RemoveEntryList(&CtxDev.Link);
  Dev->Regs = NULL;
  Dev->HwOn = FALSE;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 7. CPU 事件的工作项绑定本驱动的驱动对象 ----------------------------------------------------------------------------
// kshim 不运行 DriverEntry，用例用 RkgSetDriverObject 替它登记一个驱动对象。工作项例程从系统拿到的第一个参数（即
// IoInitializeWorkItem 的 IoObject）决定系统为谁保持引用：登记过的驱动对象时，本驱动映像在例程返回之前不会被卸载；
// 绑在 ACPI 的物理设备对象（Dev->Pdo）上时，被引用的对象属于总线驱动。用例借驱动预分配的工作项排一次自己的例程，
// 核对交给它的是登记过的驱动对象。之后走一遍驱动自己的路径：引擎复位的事件进环、工作项取空环并回到空闲，停止设备时
// 反初始化并释放工作项；最后登记为 NULL，核对不分配工作项、事件只计数。
// 输入是设想值：用例核对的是工作项绑定哪个对象（指针相等），不涉及系统或硬件交来的结构。事件种类取
// RKG_CPUEV_KIND_RESET（引擎复位），目标传 NULL 表示适配器上的全部对象。
static DRIVER_OBJECT g_CpuevDrv;

typedef struct {
  PVOID Got;                                         // 例程收到的 IoObject
} CPUEV_CAPTURE;

static VOID CaptureIoObject(PVOID IoObject, PVOID Context, PIO_WORKITEM IoWorkItem)
{
  UNREFERENCED_PARAMETER(IoWorkItem);
  ((CPUEV_CAPTURE *)Context)->Got = IoObject;
}

// C：抢占离槽那一侧的真实路径。
//   A. 一个在槽组（CSG 3、ACTIVE），槽上有挂起请求记录、origin = RKG_SUSP_PREEMPT，固件已确认（两侧状态位相同）→
//      调度线程一轮之后组离槽：KeepSlot = 3、世代号记下、reorder_skip +1，而这一轮**没有**发固件优先级重排
//      （prio_reorder 不动）。
//   B. 重提交（真实的 RkgHwqDrainSubmitLocked）→ 绑槽步 → 真的回到 CSG 3，slot_kept +1，KeepSlot 清回 -1。
//   反向：把 RkgCsgSuspendStepLocked 的 ResumeSameSlot 恒假（等于整段抢占改动关掉），A 段三条核对全部失败。
static VOID
TestPreemptKeepSlot (VOID)
{
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  static SCHED_FAKE_PROC F;
  static RKG_GROUP       G;
  static RKG_QUEUE       Q;
  static RKG_KBO         Ring;
  static RKG_KBO         Iface;
  static RKG_KBO         Syncobjs;
  static UCHAR           RingMem[512];
  static UCHAR           IfaceMem[512];
  static CSF_GLB_INPUT   GlbIn;
  static CSF_GLB_OUTPUT  GlbOut;
  static CSF_CSG_INPUT   CsgIn[RKG_MAX_CSG_SLOTS];
  static CSF_CSG_OUTPUT  CsgOut[RKG_MAX_CSG_SLOTS];
  static RKG_DEVICE      CtxDev;
  static RKG_HWCTX       H;
  static RKG_HWQ         W;
  static RKG_JOB         J;
  ULONG       Mark, s;
  LONG        Reorders;
  const char *Line;

  KmdCaseBegin("preempt-keep-slot");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckStartDoorbell, Dev);

  RtlZeroMemory(&G, sizeof G);
  RtlZeroMemory(&Q, sizeof Q);
  RtlZeroMemory(&Ring, sizeof Ring);
  RtlZeroMemory(&Iface, sizeof Iface);
  RtlZeroMemory(&Syncobjs, sizeof Syncobjs);
  RtlZeroMemory(CsgIn, sizeof CsgIn);
  RtlZeroMemory(CsgOut, sizeof CsgOut);
  RtlZeroMemory(&CtxDev, sizeof CtxDev);
  RtlZeroMemory(&H, sizeof H);
  RtlZeroMemory(&W, sizeof W);
  RtlZeroMemory(&J, sizeof J);
  FakeProcInit(&F, Eng);

  Eng->CsgSlotCount = RKG_MAX_CSG_SLOTS;
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    Eng->Slots[s].In = &CsgIn[s];
    Eng->Slots[s].Out = &CsgOut[s];
    Eng->CsgSlotGen[s] = 1u;
  }
  Ring.GpuVa = 0x200000ull;
  Ring.Cpu = RingMem;
  Ring.Size = sizeof RingMem;
  Iface.GpuVa = 0x300000ull;
  Syncobjs.GpuVa = 0x400000ull;
  Iface.Cpu = IfaceMem;
  Iface.Size = sizeof IfaceMem;

  G.Eng = Eng;
  G.Vm = &F.Vm;
  G.Wddm = TRUE;
  G.Handle = 4106;
  G.Ref = 2;
  G.Slot = 3;                                        // 在 CSG 3 上跑着
  G.KeepSlot = -1;
  G.State = RKG_GROUP_ACTIVE;
  G.QueueCount = 1;
  InitializeListHead(&G.HeldList);
  Q.Group = &G;
  Q.Index = 0;
  Q.Ring = &Ring;
  Q.Iface = &Iface;
  Q.RingSize = 4096u;
  Q.Prio = 8u;
  InitializeListHead(&Q.Pending);
  InitializeListHead(&Q.InFlight);
  G.Queues[0] = &Q;
  G.Syncobjs = &Syncobjs;
  InsertTailList(&Eng->WddmGroups, &G.WddmLink);

  CtxDev.Dev = Dev;
  InitializeListHead(&CtxDev.CtxList);
  InitializeListHead(&CtxDev.HwCtxList);
  InsertTailList(&Dev->DevList, &CtxDev.Link);
  H.Dev = Dev;
  H.Device = &CtxDev;
  InitializeListHead(&H.HwQList);
  InsertTailList(&CtxDev.HwCtxList, &H.DevLink);
  W.Dev = Dev;
  W.Device = &CtxDev;
  W.Queue = &Q;
  KeInitializeSpinLock(&W.SubLock);
  InitializeListHead(&W.Subs);
  InsertTailList(&H.HwQList, &W.Link);

  Eng->Slots[3].Group = &G;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[3].Susp.Origin = RKG_SUSP_PREEMPT;      // 系统发起的上下文抢占
  Eng->Slots[3].Susp.SentAt = GpuNow100ns();
  CsgIn[3].Req = 0x30000002u;                        // 固件已确认这次挂起（两侧状态位相同）
  CsgOut[3].Ack = 0x30000002u;
  kshim_clock_advance_us(400);

  Reorders = Eng->WStat.PrioReorders;
  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G.Slot < 0 && G.KeepSlot == 3 && G.State == RKG_GROUP_SUSPENDED,
    "the preempted group leaves the slot but keeps it for the resubmission: slot %ld, kept %ld, state %lu",
    G.Slot, G.KeepSlot, G.State);
  KCHECK(Eng->WStat.ReorderSkips == 1 && Eng->WStat.PrioReorders == Reorders,
    "the off-slot pass skips the firmware priority reorder: reorder_skip %ld, prio_reorder %ld (was %ld)",
    Eng->WStat.ReorderSkips, Eng->WStat.PrioReorders, Reorders);
  Line = KmdLogFind(Mark, "group 4106 suspended: CSG 3");
  KCHECK(Line != NULL, "the suspend is logged with origin 08: %s", (Line != NULL) ? Line : "(line not found)");

  // B. 重提交回来：真实的提交路径 + 绑槽步，应该回到 CSG 3 并计一次 slot_kept。
  J.Group = &G;
  J.Queue = &Q;
  J.Ref = 1;
  InitializeListHead(&J.Link);
  InsertTailList(&W.Subs, &J.Link);
  InterlockedExchange(&W.Staged, 1);
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgHwqDrainSubmitLocked(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  kshim_clock_advance_us(700);
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedBindWaitingLocked(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G.Slot == 3 && Eng->WStat.SlotKept == 1 && G.KeepSlot < 0,
    "the resubmission resumes on the same CSG and counts one kept slot: slot %ld, slot_kept %ld, kept %ld",
    G.Slot, Eng->WStat.SlotKept, G.KeepSlot);
  KCHECK(Eng->WStat.Resumes == 1, "the group came back with RESUME: resumes %ld", Eng->WStat.Resumes);

  RemoveEntryList(&W.Link);
  RemoveEntryList(&H.DevLink);
  RemoveEntryList(&CtxDev.Link);
  RemoveEntryList(&G.WddmLink);
  Dev->Regs = NULL;
  Dev->HwOn = FALSE;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestCpuevWorkItemDriverObject(VOID)
{
  KmdCaseBegin("cpuev-workitem-driver-object");
  PDRIVER_OBJECT Saved = RkgDriverObject();
  RkgSetDriverObject(&g_CpuevDrv);
  PGPU_DEVICE Dev = SchedDevAdd();
  RkgCpuevStartDev(Dev);
  Dev->CpuEv.OsEnabled = 1;                          // StartDevice 按系统特性置它
  KCHECK(Dev->CpuEv.WorkItem != NULL,
    "StartDevice with a driver object registered by DriverEntry: work item %p (want non-NULL)", Dev->CpuEv.WorkItem);

  // 驱动此刻没有排这个工作项（Queued 为 0），用例借它排一次自己的例程，不影响驱动的状态
  CPUEV_CAPTURE Cap;
  Cap.Got = NULL;
  IoQueueWorkItemEx(Dev->CpuEv.WorkItem, CaptureIoObject, DelayedWorkQueue, &Cap);
  BOOLEAN Ran = kshim_work_run(0);
  KCHECK(Ran && Cap.Got == (PVOID)&g_CpuevDrv && Cap.Got != (PVOID)Dev->Pdo,
    "the work item routine runs (%lu) and receives the registered driver object as IoObject: %p (want %p, the ACPI PDO is %p)",
    (ULONG)Ran, Cap.Got, (PVOID)&g_CpuevDrv, (PVOID)Dev->Pdo);

  // 驱动自己的路径：引擎复位的事件进环并排一次工作项，例程取空环之后回到空闲（链上没有对象，不调 DxgkCbSignalEvent）
  RkgCpuEvPost(Dev, NULL, RKG_CPUEV_KIND_RESET, 0);
  KCHECK(kshim_work_pending() == 1 && Dev->CpuEv.Queued == 1 && KeReadStateEvent(&Dev->CpuEv.Idle) == 0,
    "an engine reset queues the work item: %lu work item(s) pending, CpuEv.Queued %ld, Idle event signaled %ld",
    kshim_work_pending(), Dev->CpuEv.Queued, KeReadStateEvent(&Dev->CpuEv.Idle));
  Ran = kshim_work_run(0);
  KCHECK(Ran && Dev->CpuEv.Queued == 0 && Dev->CpuEv.RingCount == 0 && KeReadStateEvent(&Dev->CpuEv.Idle) != 0,
    "the driver's own routine takes the ring and returns to idle: ran %lu, CpuEv.Queued %ld, RingCount %lu, Idle event signaled %ld",
    (ULONG)Ran, Dev->CpuEv.Queued, Dev->CpuEv.RingCount, KeReadStateEvent(&Dev->CpuEv.Idle));

  RkgCpuevStopDev(Dev);
  KCHECK(Dev->CpuEv.WorkItem == NULL,
    "StopDevice uninitializes and frees the work item: work item %p (want NULL)", Dev->CpuEv.WorkItem);

  // 没有登记驱动对象（生产代码里 DriverEntry 无条件登记，只有主机单测走到这一支）：不分配工作项，事件只计数
  RkgSetDriverObject(NULL);
  ULONG mark = KmdLogMark();
  RkgCpuevStartDev(Dev);
  KCHECK(Dev->CpuEv.WorkItem == NULL && KmdLogFind(mark, "no driver object registered") != NULL,
    "StartDevice without a registered driver object: work item %p (want NULL), the line 'no driver object registered' is written",
    Dev->CpuEv.WorkItem);
  RkgCpuEvPost(Dev, NULL, RKG_CPUEV_KIND_RESET, 0);
  KCHECK(kshim_work_pending() == 0 && Dev->CpuEv.NoWorkCount == 1,
    "without a work item nothing is queued and the event is only counted: %lu work item(s) pending, NoWorkCount %lu (want 1)",
    kshim_work_pending(), Dev->CpuEv.NoWorkCount);
  mark = KmdLogMark();
  RkgCpuevStopDev(Dev);
  KCHECK(KmdLogFind(mark, "arrived without a work item") != NULL,
    "StopDevice writes the count of events that arrived without a work item");

  RkgSetDriverObject(Saved);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- tiler OOM 回复前后的挂起暂缓（suspack.h 的同名一节；group.c 的 RkgGroupProcessTilerOom、RkgCsgSuspendRequestLocked、
// RkgSchedSuspendPollLocked） ----------------------------------------------------------------------------------------------
// 开发板实测：三组缩小的 tiler 堆，九层强制增量渲染的批到上限时，固件报的堆上下文是 0x211000，游标 vt_start 28、vt_end 27、
// frag_end 27，事件位 req 00000501 ack 04000001；驱动回 0 块（INSUFFICIENT_RESOURCES 0xc000009a）。之后系统的抢占让驱动对这
// 个组发 SUSPEND（发起方 08）：发出时刻 = 挂起确认的日志时刻 − 确认时长，相对回 0 块的日志时刻，出事的两次是 379 µs（x64，
// 2048 KiB、上限 2）与 116 µs（x86，256 KiB、上限 8），恢复后组再没有任何 CS 事件；没出事的两次是 1035 µs（ARM64，2048 KiB、
// 上限 2）与 2476 µs（x64，256 KiB、上限 2）。用例按暂缓规则走一遍：回 0 块、固件确认门铃、按实测间隔来抢占，挂起要暂缓到
// 固件再报 TILER_OOM，发出后这次 OOM 不回复。不暂缓时 SUSPEND 在请求时当场写出，"held" 一条失败。
typedef struct {
  const char *Name;
  ULONG       VmId;          // 堆日志里的 vm 号
  ULONG       ChunkKiB;
  ULONG       MaxChunks;
  ULONG       SuspendUs;     // 回 0 块到发 SUSPEND 的间隔
  BOOLEAN     BoardHang;     // 开发板上这一次恢复后再无进展
} OOM_BOARD_CASE;

static const OOM_BOARD_CASE g_OomBoard[] = {
  { "c2m-max2-x64", 31u, 2048u, 2u, 379u, TRUE },
  { "c256k-max8-x86", 29u, 256u, 8u, 116u, TRUE },
  { "c2m-max2-arm64", 30u, 2048u, 2u, 1035u, FALSE },
  { "c256k-max2-x64", 25u, 256u, 2u, 2476u, FALSE },
};

// 组在哪个槽、组号，以及固件报 TILER_OOM 时 CS 输出页上的游标与事件位（报之前的 req 与 ack；报时翻 ack 的 TILER_OOM 位）
typedef struct {
  ULONG Slot;
  ULONG Handle;
  ULONG VtStart, VtEnd, FragEnd;
  ULONG CsReq, CsAck;
} OOM_SITE;

// 开发板实测（缩小 tiler 堆第一次上板，x64 那次）：组 4193 在 CSG 1，vt_start 28、vt_end 27、frag_end 27，回复之前
// req 00000501 ack 04000001
static const OOM_SITE g_OomSiteShrink = { 1u, 4193u, 28u, 27u, 27u, 0x00000501u, 0x00000001u };

#define OOM_HEAP_CTX    0x211000ull  // 开发板实测：堆上下文地址
#define OOM_MAX_CHUNKS  8u

// 一个在槽的组、一条队列、一个到了上限的堆。组的外壳与 group.c 的 RKG_GROUP_X 同布局（组、队列数组、TilerOom 位）。
typedef struct {
  PGPU_DEVICE     Dev;
  PRKG_ENGINE     Eng;
  ULONG           Slot;
  CSF_GLB_INPUT   GlbIn;
  CSF_GLB_OUTPUT  GlbOut;
  CSF_CSG_INPUT   CsgIn;
  CSF_CSG_OUTPUT  CsgOut;
  CSF_CS_INPUT    CsIn;
  CSF_CS_OUTPUT   CsOut;
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } G;
  RKG_VM          Vm;
  RKG_PROCESS     Proc;
  RKG_HEAP_POOL   Pool;
  RKG_HEAP        Heap;
  RKG_HEAP_CHUNK  Chunk[OOM_MAX_CHUNKS];
  RKG_KBO         ChunkKbo[OOM_MAX_CHUNKS];
  ULONG64         ChunkHdr[OOM_MAX_CHUNKS][8];
  RKG_KBO         CtxKbo;
  ULONG64         CtxMem[JS_HEAP_MAX_PER_POOL * 8];
  RKG_KBO         IfaceKbo;
  UCHAR           IfaceMem[CSF_QUEUE_IFACE_SIZE];
  ULONG           Doorbells;     // 全局门铃寄存器（doorbell 0）被写的次数
  BOOLEAN         FwTakesDoorbell;   // TRUE：固件在门铃寄存器被写时当场处理 CSG 的 CS 门铃（DOORBELL_ACK 跟上 DOORBELL_REQ）
} OOM_FIX;

static OOM_FIX g_Oom;

static BOOLEAN OomDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Context);
  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa == GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    g_Oom.Doorbells++;
    if (g_Oom.FwTakesDoorbell) {
      g_Oom.CsgOut.DoorbellAck = g_Oom.CsgIn.DoorbellReq;
    }
  }
  return FALSE;
}

static OOM_FIX *OomSetup(const OOM_BOARD_CASE *C, const OOM_SITE *Site, ULONG TestUs)
{
  OOM_FIX   *F = &g_Oom;
  RKG_GROUP *G;
  RKG_QUEUE *Q;
  ULONG      i;

  RtlZeroMemory(F, sizeof(*F));
  RkgHostT501SnapReset();                            // 崩溃现场探针的行数预算按设备启动重来（板上由 StartDevice 清）
  F->Dev = SchedDevAdd();
  F->Eng = RkgEng(F->Dev);
  F->Slot = Site->Slot;
  EngineReady(F->Eng);
  F->Eng->OomSuspendTestUs = TestUs;
  F->Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, OomDoorbell, F->Dev);
  F->Dev->HwOn = TRUE;
  F->Dev->Fw.IfaceReady = TRUE;
  F->Dev->Fw.GlbIn = &F->GlbIn;
  F->Dev->Fw.GlbOut = &F->GlbOut;

  // 进程的预留区全部链接（挂起门放行）
  F->Proc.Magic = RKG_PROCESS_MAGIC;
  F->Proc.LeafCount = RKG_RESV_LEAVES;
  F->Proc.ResvSize = RKG_RESV_SIZE;
  for (i = 0; i < RKG_RESV_MASK_WORDS; i++) {
    F->Proc.LinkedMask[i] = -1;
  }
  F->Vm.Eng = F->Eng;
  F->Vm.Id = C->VmId;
  F->Vm.Process = &F->Proc;
  F->Vm.HeapPool = &F->Pool;
  RkgLockInit(&F->Vm.HeapLock);

  // 堆：到了上限，块按分配次序挂在表里，表头是最早分配的块（开发板实测 2048 KiB 的两块是 0x400000、0x600000）
  F->Pool.Ref = 1;
  F->Pool.Eng = F->Eng;
  F->Pool.Vm = &F->Vm;
  RkgLockInit(&F->Pool.Lock);
  F->CtxKbo.Cpu = (volatile UCHAR *)F->CtxMem;
  F->CtxKbo.GpuVa = OOM_HEAP_CTX;
  F->CtxKbo.Size = sizeof(F->CtxMem);
  F->Pool.Ctx = &F->CtxKbo;
  F->Pool.CtxVa = OOM_HEAP_CTX;
  F->Pool.CtxStride = 64u;
  F->Pool.Heaps[0] = &F->Heap;
  InitializeListHead(&F->Heap.Chunks);
  F->Heap.ChunkSize = C->ChunkKiB * 1024u;
  F->Heap.MaxChunks = C->MaxChunks;
  F->Heap.TargetInFlight = 65535u;
  for (i = 0; i < C->MaxChunks; i++) {
    F->ChunkKbo[i].Cpu = (volatile UCHAR *)F->ChunkHdr[i];
    F->ChunkKbo[i].GpuVa = 0x400000ull + (ULONG64)i * F->Heap.ChunkSize;
    F->ChunkKbo[i].Size = F->Heap.ChunkSize;
    F->Chunk[i].Kbo = &F->ChunkKbo[i];
    F->Chunk[i].Seq = i + 1u;
    InsertTailList(&F->Heap.Chunks, &F->Chunk[i].Link);
    F->Heap.ChunkCount++;
  }

  // 组与队列：在 Site->Slot 上、ACTIVE，CSG 状态 RESUME 已确认，CS 0 有一个在飞作业（环的取出点 0x80）
  G = &F->G.Group;
  Q = &F->G.Queues[0];
  G->Eng = F->Eng;
  G->Vm = &F->Vm;
  G->Wddm = TRUE;
  G->Handle = Site->Handle;
  G->Ref = 2;
  G->Slot = (LONG)F->Slot;
  G->State = RKG_GROUP_ACTIVE;
  G->QueueCount = 1;
  G->Queues[0] = Q;
  InitializeListHead(&G->HeldList);
  Q->Group = G;
  InitializeListHead(&Q->Pending);
  InitializeListHead(&Q->InFlight);
  F->IfaceKbo.Cpu = F->IfaceMem;
  F->IfaceKbo.Size = sizeof(F->IfaceMem);
  Q->Iface = &F->IfaceKbo;
  ((CSF_RINGBUF_OUTPUT *)(F->IfaceMem + CSF_RINGBUF_OUTPUT_OFFSET))->Extract = 0x80u;
  F->Eng->CsgSlotCount = 8;
  F->Eng->CsSlotCount = 1;
  F->Eng->Slots[F->Slot].Group = G;
  F->Eng->Slots[F->Slot].In = &F->CsgIn;
  F->Eng->Slots[F->Slot].Out = &F->CsgOut;
  F->Eng->Slots[F->Slot].CsIn[0] = &F->CsIn;
  F->Eng->Slots[F->Slot].CsOut[0] = &F->CsOut;
  F->CsgIn.Req = CSF_CSG_STATE_RESUME;
  F->CsgOut.Ack = CSF_CSG_STATE_RESUME;
  F->CsIn.Req = Site->CsReq;
  F->CsOut.Ack = Site->CsAck;
  F->CsOut.HeapAddress = OOM_HEAP_CTX;
  F->CsOut.HeapVtStart = Site->VtStart;
  F->CsOut.HeapVtEnd = Site->VtEnd;
  F->CsOut.HeapFragEnd = Site->FragEnd;
  return F;
}

// 固件报一次 TILER_OOM：翻 CS 的 ack 事件位与 CSG 的 cs_irq 提示位，再走调度线程的事件轮（RkgSchedProcessEventsLocked）：
// 驱动记下待处理位，照 panthor 当场翻这个 CS 的门铃请求位并敲门铃，TILER_OOM 本身要等回复才应答
static VOID OomRaise(OOM_FIX *F)
{
  F->CsOut.Ack ^= CSF_CS_TILER_OOM;
  F->CsgOut.CsIrqReq ^= 1u;
  RkgHwGateShared(F->Eng);
  RkgLockAcquire(&F->Eng->SchedLock);
  RkgSchedProcessEventsLocked(F->Eng);
  RkgLockRelease(&F->Eng->SchedLock);
  RkgHwGateRelease(F->Eng);
}

static BOOLEAN OomEventPending(const OOM_FIX *F)
{
  return (BOOLEAN)(((F->CsIn.Req ^ F->CsOut.Ack) & CSF_CS_TILER_OOM) != 0);
}

static BOOLEAN OomSuspendWritten(const OOM_FIX *F)
{
  return (BOOLEAN)((F->CsgIn.Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND);
}

static BOOLEAN OomRequest(OOM_FIX *F, ULONG Origin)
{
  BOOLEAN Written;

  RkgHwGateShared(F->Eng);
  RkgLockAcquire(&F->Eng->SchedLock);
  Written = RkgCsgSuspendRequestLocked(F->Eng, F->Slot, Origin, TRUE);
  RkgLockRelease(&F->Eng->SchedLock);
  RkgHwGateRelease(F->Eng);
  return Written;
}

static VOID OomPoll(OOM_FIX *F)
{
  RkgHwGateShared(F->Eng);
  RkgLockAcquire(&F->Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(F->Eng, NULL);
  RkgLockRelease(&F->Eng->SchedLock);
  RkgHwGateRelease(F->Eng);
}

static VOID OomTeardown(OOM_FIX *F)
{
  RtlZeroMemory(&F->Eng->Slots[F->Slot], sizeof(F->Eng->Slots[F->Slot]));
  F->Eng->PreemptSuspWaits = 0;
  F->Dev->Fw.IfaceReady = FALSE;
  F->Dev->Fw.GlbIn = NULL;
  F->Dev->Fw.GlbOut = NULL;
  F->Dev->HwOn = FALSE;
  F->Dev->Regs = NULL;
  KmdDevRemove(F->Dev);
}

// 环里的作业完成：取出点从 0x80 走到 0x100
static VOID OomJobDone(OOM_FIX *F)
{
  ((CSF_RINGBUF_OUTPUT *)(F->IfaceMem + CSF_RINGBUF_OUTPUT_OFFSET))->Extract = 0x100u;
}

// 回 0 块：堆到上限的日志与回复的内容，供各用例共用
static VOID OomReplyNoChunk(OOM_FIX *F, const OOM_BOARD_CASE *C)
{
  char  Want[160];
  ULONG Mark = KmdLogMark();
  ULONG Rings;

  OomRaise(F);
  Rings = F->Doorbells;
  RkgSchedTilerOom(F->Eng);
  (VOID)_snprintf_s(Want, sizeof(Want), _TRUNCATE, "not grown (chunk limit reached): %lu of %lu chunks, 1 render pass(es) in "
                    "flight (target 65535), 0 fragment job(s) pending", C->MaxChunks, C->MaxChunks);
  KCHECK(KmdLogFind(Mark, Want) != NULL || F->Heap.RefusedCount > 1u,
    "%s: the heap at its limit refuses to grow, the first refusal is logged with the board state ('%s')", C->Name, Want);
  KCHECK(!OomEventPending(F) && F->CsIn.HeapStart == 0 && F->CsIn.HeapEnd == 0 &&
         ((F->CsgIn.DoorbellReq ^ F->CsgOut.DoorbellAck) & 1u) != 0 && F->Doorbells == Rings + 1u &&
         KmdLogFind(Mark, "vt_start 28 vt_end 27 frag_end 27 (in flight 1, pending fragment 0) -> reply chunk 0 (0xc000009a)") != NULL,
    "%s: TILER_OOM replied with no chunk: event pending %lu, heap_start %llx, CS doorbell request pending %lu, doorbell 0 rung %lu time(s) by the reply",
    C->Name, (ULONG)OomEventPending(F), F->CsIn.HeapStart, (ULONG)((F->CsgIn.DoorbellReq ^ F->CsgOut.DoorbellAck) & 1u),
    F->Doorbells - Rings);
  KCHECK(F->G.Queues[0].OomReplyAt != 0 && F->G.Queues[0].OomReplyNull && F->G.Queues[0].OomReplyExtract == 0x80u,
    "%s: the queue records the reply: at %llu, no chunk %lu, extract %llx (want 0x80)", C->Name, F->G.Queues[0].OomReplyAt,
    (ULONG)F->G.Queues[0].OomReplyNull, F->G.Queues[0].OomReplyExtract);
  KCHECK(F->Eng->Slots[F->Slot].Susp.Origin == 0 && KmdLogFind(Mark, "oom suspend test #") == NULL,
    "%s: OomSuspendTestUs 0 (the default): no diagnostic SUSPEND after the no-chunk reply (origin %02lx)", C->Name,
    F->Eng->Slots[F->Slot].Susp.Origin);
}

static VOID OomTakeDoorbell(OOM_FIX *F)
{
  F->CsgOut.DoorbellAck = F->CsgIn.DoorbellReq;      // 固件处理了这次 CS 门铃
}

// ---- 回归：诊断注入开关 200 µs，按开发板实测的暂缓行原样回放 ----
// 开发板实测（ARM64，2048 KiB、上限 2，fl11probe -opt -only opt_rtidx_ir，OomSuspendTestUs = 200；暂缓按本驱动的规则时
// 探针 RESULT pass=3 fail=0，不暂缓或只等门铃时设备被移除 0x887a0006、ResetEngine 2 行）：
//   第 1 次：堆上下文 211000，vm 10 的堆 "2 of 2 chunks, 1 render pass(es) in flight (target 65535), 0 fragment job(s)
//   pending"，vt_start 2 vt_end 1 frag_end 1，回复时 req 04000501 ack 00000001，回 0 块；200 µs 后组 4105 CSG 7 的
//   挂起（发起方 80）暂缓，暂缓行原因只有增量渲染（门铃已被固件取走）；1233 µs 后以 "TILER_OOM pending 0, job progress 1,
//   doorbell pending 0" 发出。
//   第 2 次：vt_start 5 vt_end 4 frag_end 4，回复时 req 00000501 ack 04000001；暂缓 1099 µs 后固件再报 TILER_OOM，以
//   "TILER_OOM pending 1, job progress 0, doorbell pending 1" 发出，这次 TILER_OOM 不回复（第 1 次不回复）。
// 行尾的序号（hold #、released #、test #、不回复的 #）是 group.c 里整个进程共用的计数：本用例要在其余 tiler OOM 用例之前
// 运行，序号才与开发板的第 1、2 次相同（main 里的次序）。
static const OOM_BOARD_CASE g_OomIrSusp = { "ir-susp-c2m-max2-arm64", 10u, 2048u, 2u, 200u, FALSE };
static const OOM_SITE g_OomIrSuspSite1 = { 7u, 4105u, 2u, 1u, 1u, 0x04000501u, 0x04000001u };
static const OOM_SITE g_OomIrSuspSite2 = { 7u, 4105u, 5u, 4u, 4u, 0x00000501u, 0x00000001u };

static VOID TestOomIrSuspBoard(VOID)
{
  const OOM_BOARD_CASE *C = &g_OomIrSusp;
  RKG_CSG_SUSP         *S;
  OOM_FIX              *F;
  ULONG                 Mark, Refused;

  KmdCaseBegin("oom-hold-ir-susp-arm64-1");
  F = OomSetup(C, &g_OomIrSuspSite1, 200u);
  S = &F->Eng->Slots[F->Slot].Susp;
  F->FwTakesDoorbell = TRUE;                         // 开发板：暂缓行里没有门铃一项，200 µs 之内固件已取走回复的门铃
  Mark = KmdLogMark();
  OomRaise(F);
  RkgSchedTilerOom(F->Eng);
  KCHECK(KmdLogFind(Mark, "heap: vm 10 heap 0 not grown (chunk limit reached): 2 of 2 chunks, 1 render pass(es) in flight "
                          "(target 65535), 0 fragment job(s) pending") != NULL &&
         KmdLogFind(Mark, "sched: TILER_OOM group 4105 CSG 7 CS 0: heap 211000 vt_start 2 vt_end 1 frag_end 1 (in flight 1, "
                          "pending fragment 0) -> reply chunk 0 (0xc000009a); event pending when replied (req 04000501 ack 00000001)") != NULL &&
         !OomEventPending(F) && F->G.Queues[0].OomReplyNull,
    "board hold #1: the heap at 2 of 2 chunks refuses and TILER_OOM is answered with no chunk (event pending %lu)",
    (ULONG)OomEventPending(F));
  KCHECK(KmdLogFind(Mark, "sched: group 4105 CSG 7 SUSPEND (origin 80) held: queue 0, incremental rendering after its no-chunk "
                          "TILER_OOM reply is still running (hold #1)") != NULL &&
         KmdLogFind(Mark, "sched: oom suspend test #1: group 4105 CSG 7 SUSPEND requested 200 us after the no-chunk TILER_OOM "
                          "reply: held") != NULL,
    "board hold #1: OomSuspendTestUs 200 asks for a SUSPEND (origin 80) 200 us after the no-chunk reply and it is held, "
    "reason incremental rendering only");
  KCHECK(!OomSuspendWritten(F) && S->Origin == RKG_SUSP_TEST && S->SentAt == 0 &&
         (S->HeldAt - F->G.Queues[0].OomReplyAt) / 10u == 200u,
    "board hold #1: SUSPEND not written (CSG req %08lx), origin %02lx, sent %llu, held %llu us after the reply",
    (ULONG)F->CsgIn.Req, S->Origin, S->SentAt, (S->HeldAt - F->G.Queues[0].OomReplyAt) / 10u);
  kshim_clock_advance_us(1233u);
  OomJobDone(F);
  Mark = KmdLogMark();
  OomPoll(F);
  KCHECK(OomSuspendWritten(F) && S->SentAt != 0 &&
         KmdLogFind(Mark, "sched: group 4105 CSG 7 held SUSPEND (origin 80) sent after 1233 us: queue 0 TILER_OOM pending 0, "
                          "job progress 1, doorbell pending 0 (released #1)") != NULL,
    "board released #1: the job completed 1233 us into the hold, the SUSPEND goes out (CSG req %08lx)", (ULONG)F->CsgIn.Req);
  OomTeardown(F);
  KmdCaseEnd();

  KmdCaseBegin("oom-hold-ir-susp-arm64-2");
  F = OomSetup(C, &g_OomIrSuspSite2, 200u);
  S = &F->Eng->Slots[F->Slot].Susp;
  F->FwTakesDoorbell = TRUE;
  Mark = KmdLogMark();
  OomRaise(F);
  RkgSchedTilerOom(F->Eng);
  KCHECK(KmdLogFind(Mark, "sched: TILER_OOM group 4105 CSG 7 CS 0: heap 211000 vt_start 5 vt_end 4 frag_end 4 (in flight 1, "
                          "pending fragment 0) -> reply chunk 0 (0xc000009a); event pending when replied (req 00000501 ack 04000001)") != NULL &&
         KmdLogFind(Mark, "sched: group 4105 CSG 7 SUSPEND (origin 80) held: queue 0, incremental rendering after its no-chunk "
                          "TILER_OOM reply is still running (hold #2)") != NULL &&
         KmdLogFind(Mark, "sched: oom suspend test #2: group 4105 CSG 7 SUSPEND requested 200 us after the no-chunk TILER_OOM "
                          "reply: held") != NULL && !OomSuspendWritten(F),
    "board hold #2: replied with no chunk at vt_start 5 vt_end 4 frag_end 4, the diagnostic SUSPEND is held (CSG req %08lx)",
    (ULONG)F->CsgIn.Req);
  // 固件再报 TILER_OOM：事件轮当场翻的 CS 门铃这次还没被取走（开发板的放行行 doorbell pending 1）
  F->FwTakesDoorbell = FALSE;
  kshim_clock_advance_us(1099u);
  OomRaise(F);
  Mark = KmdLogMark();
  OomPoll(F);
  KCHECK(OomSuspendWritten(F) &&
         KmdLogFind(Mark, "sched: group 4105 CSG 7 held SUSPEND (origin 80) sent after 1099 us: queue 0 TILER_OOM pending 1, "
                          "job progress 0, doorbell pending 1 (released #2)") != NULL,
    "board released #2: the next TILER_OOM 1099 us into the hold sends the SUSPEND (CSG req %08lx)", (ULONG)F->CsgIn.Req);
  Refused = F->Heap.RefusedCount;
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(OomEventPending(F) && F->Heap.RefusedCount == Refused + 1u &&
         KmdLogFind(Mark, "sched: TILER_OOM group 4105 CSG 7 CS 0 not replied: a SUSPEND (origin 80) is in flight, the event is "
                          "dropped with the slot and raised again after the resume (heap 211000 vt_start 5 vt_end 4 frag_end 4; "
                          "the new chunk 0, 0 = none, goes back to the heap; #1)") != NULL &&
         KmdLogFind(Mark, "-> reply chunk") == NULL,
    "board not replied #1: the TILER_OOM raised with the SUSPEND in flight stays unanswered (event pending %lu, refusals %lu -> %lu)",
    (ULONG)OomEventPending(F), Refused, F->Heap.RefusedCount);
  OomTeardown(F);
  KmdCaseEnd();
}

static VOID TestOomHoldBoard(const OOM_BOARD_CASE *C)
{
  char Case[64];

  (VOID)_snprintf_s(Case, sizeof(Case), _TRUNCATE, "oom-hold-%s", C->Name);
  KmdCaseBegin(Case);
  OOM_FIX *F = OomSetup(C, &g_OomSiteShrink, 0);
  RKG_CSG_SUSP *S = &F->Eng->Slots[F->Slot].Susp;

  OomReplyNoChunk(F, C);
  OomTakeDoorbell(F);
  kshim_clock_advance_us(C->SuspendUs);
  ULONG Mark = KmdLogMark();
  BOOLEAN Written = OomRequest(F, RKG_SUSP_PREEMPT);
  KCHECK(!Written && !OomSuspendWritten(F) && S->Origin == RKG_SUSP_PREEMPT && S->SentAt == 0 && S->HeldAt != 0 &&
         F->Eng->PreemptSuspWaits == 1 &&
         KmdLogFind(Mark, "SUSPEND (origin 08) held: queue 0, incremental rendering after its no-chunk TILER_OOM reply") != NULL,
    "%s (board %s): a preemption %lu us after the no-chunk reply is held, not written: written %lu, CSG req %08lx, origin %02lx, "
    "sent %llu, held at %llu, preempt waits %ld", C->Name, C->BoardHang ? "hang after the resume" : "kept running",
    C->SuspendUs, (ULONG)Written, (ULONG)F->CsgIn.Req, S->Origin, S->SentAt, S->HeldAt, F->Eng->PreemptSuspWaits);

  // 增量渲染期间（开发板上相邻两次 OOM 相隔 1～12 ms）照样暂缓
  kshim_clock_advance_us(5000);
  OomPoll(F);
  KCHECK(!OomSuspendWritten(F) && S->SentAt == 0,
    "%s: 5 ms later, no new TILER_OOM and no job progress: still held (CSG req %08lx)", C->Name, (ULONG)F->CsgIn.Req);

  // 固件再报 TILER_OOM（分块器停在等回复的点上）：发出，这次 OOM 不回复，留给恢复后固件再报。事件轮当场翻了这个 CS 的
  // 门铃请求位（门铃 pending 1），它不属于上一次回复，不挡放行
  OomRaise(F);
  Mark = KmdLogMark();
  F->Dev->TermAckDrop = 1;                           // 崩溃现场探针的开关：这一片不发 TERMINATE，注入值只用来打开挂起前后那两行
  OomPoll(F);
  F->Dev->TermAckDrop = 0;
  KCHECK(OomSuspendWritten(F) && S->SentAt != 0 &&
         KmdLogFind(Mark, "held SUSPEND (origin 08) sent after 5") != NULL &&
         KmdLogFind(Mark, "queue 0 TILER_OOM pending 1, job progress 0, doorbell pending 1") != NULL &&
         KmdLogFind(Mark, "X-T501 snap suspend-before slot") != NULL &&
         KmdLogFind(Mark, "X-T501 snap suspend-after slot") != NULL,
    "%s: the next TILER_OOM releases the hold: CSG req %08lx, sent at %llu, probe lines before %s after %s",
    C->Name, (ULONG)F->CsgIn.Req, S->SentAt,
    KmdLogFind(Mark, "suspend-before slot") ? "written" : "missing",
    KmdLogFind(Mark, "suspend-after slot") ? "written" : "missing");
  ULONG Refused = F->Heap.RefusedCount;
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(OomEventPending(F) && F->Heap.RefusedCount == Refused + 1u &&
         KmdLogFind(Mark, "not replied: a SUSPEND (origin 08) is in flight") != NULL &&
         KmdLogFind(Mark, "-> reply chunk") == NULL,
    "%s: the TILER_OOM raised with the SUSPEND in flight is not answered: event pending %lu, refusals %lu -> %lu",
    C->Name, (ULONG)OomEventPending(F), Refused, F->Heap.RefusedCount);
  OomTeardown(F);
  KmdCaseEnd();
}

// 暂缓规则的其余几支与上限。输入同开发板实测的 c2m-max2-x64 一次（379 µs）。
static VOID TestOomHoldRules(VOID)
{
  const OOM_BOARD_CASE *C = &g_OomBoard[0];
  RKG_CSG_SUSP         *S;
  OOM_FIX              *F;
  ULONG                 Mark;

  // 放行点在回复路径上：暂缓中又来 TILER_OOM，调度线程这一轮先处理 OOM（没有经过挂起请求的重判）时，
  // RkgGroupProcessTilerOom 先按暂缓规则重判、发出 SUSPEND，再按"挂起在途"不回复
  KmdCaseBegin("oom-hold-next-in-reply");
  F = OomSetup(C, &g_OomSiteShrink, 0);
  S = &F->Eng->Slots[F->Slot].Susp;
  OomReplyNoChunk(F, C);
  OomTakeDoorbell(F);
  kshim_clock_advance_us(C->SuspendUs);
  KCHECK(!OomRequest(F, RKG_SUSP_PREEMPT), "held after the no-chunk reply");
  OomRaise(F);
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(OomSuspendWritten(F) && OomEventPending(F) && KmdLogFind(Mark, "held SUSPEND (origin 08) sent after") != NULL &&
         KmdLogFind(Mark, "not replied: a SUSPEND (origin 08) is in flight") != NULL,
    "the TILER_OOM path sends the held SUSPEND and leaves that TILER_OOM unanswered (CSG req %08lx, event pending %lu)",
    (ULONG)F->CsgIn.Req, (ULONG)OomEventPending(F));
  OomTeardown(F);
  KmdCaseEnd();

  // 门铃：固件没确认带回复的 CS 门铃时两个原因都在；确认门铃之后仍等增量渲染，再报 TILER_OOM 才发出
  KmdCaseBegin("oom-hold-doorbell");
  F = OomSetup(C, &g_OomSiteShrink, 0);
  S = &F->Eng->Slots[F->Slot].Susp;
  OomReplyNoChunk(F, C);
  kshim_clock_advance_us(C->SuspendUs);
  Mark = KmdLogMark();
  KCHECK(!OomRequest(F, RKG_SUSP_PREEMPT) && !OomSuspendWritten(F) &&
         KmdLogFind(Mark, "held: queue 0, the firmware has not taken the doorbell of the last TILER_OOM reply, and incremental "
                          "rendering after its no-chunk reply is still running (hold #") != NULL,
    "held while CSG doorbell req %08lx ack %08lx differ on CS 0, and for incremental rendering",
    (ULONG)F->CsgIn.DoorbellReq, (ULONG)F->CsgOut.DoorbellAck);
  OomTakeDoorbell(F);
  OomPoll(F);
  KCHECK(!OomSuspendWritten(F), "the firmware took the doorbell: still held for incremental rendering (CSG req %08lx)",
    (ULONG)F->CsgIn.Req);
  OomRaise(F);
  OomPoll(F);
  KCHECK(OomSuspendWritten(F), "the next TILER_OOM sends it (CSG req %08lx)", (ULONG)F->CsgIn.Req);
  OomTeardown(F);
  KmdCaseEnd();

  // 作业完成：没再报 OOM、环的取出点前进了也放行
  KmdCaseBegin("oom-hold-job-progress");
  F = OomSetup(C, &g_OomSiteShrink, 0);
  S = &F->Eng->Slots[F->Slot].Susp;
  OomReplyNoChunk(F, C);
  OomTakeDoorbell(F);
  kshim_clock_advance_us(C->SuspendUs);
  KCHECK(!OomRequest(F, RKG_SUSP_PREEMPT), "held after the no-chunk reply");
  OomJobDone(F);
  OomPoll(F);
  // 放行行按进程计数、第 9 次起不再逐次写出（这里已过 8 次），只核对 SUSPEND 写出；放行行的原文由开发板回放用例
  // oom-hold-ir-susp-arm64-1 核对
  KCHECK(OomSuspendWritten(F) && S->HeldAt != 0 && S->SentAt != 0,
    "sent once the job completed (extract 0x80 -> 0x100; CSG req %08lx)", (ULONG)F->CsgIn.Req);
  OomTeardown(F);
  KmdCaseEnd();

  // 暂缓到上限照发，写 W 行；带抢占位的确认期限扣掉暂缓的时长
  KmdCaseBegin("oom-hold-cap");
  F = OomSetup(C, &g_OomSiteShrink, 0);
  S = &F->Eng->Slots[F->Slot].Susp;
  OomReplyNoChunk(F, C);
  OomTakeDoorbell(F);
  kshim_clock_advance_us(C->SuspendUs);
  (VOID)OomRequest(F, RKG_SUSP_PREEMPT);
  kshim_clock_advance_us(RKG_OOM_HOLD_CAP_US - 1u);
  OomPoll(F);
  KCHECK(!OomSuspendWritten(F), "the hold lasts until the cap: %u us - 1 us, still held", RKG_OOM_HOLD_CAP_US);
  kshim_clock_advance_us(1u);
  Mark = KmdLogMark();
  OomPoll(F);
  KCHECK(OomSuspendWritten(F) && KmdLogFind(Mark, "the cap of 100000 us: sent while queue 0 still waits") != NULL,
    "at the cap the SUSPEND is sent anyway with a W line (CSG req %08lx)", (ULONG)F->CsgIn.Req);
  KCHECK((S->SentAt - S->HeldAt) / 10u == RKG_OOM_HOLD_CAP_US &&
         RkgSuspPreemptLimitAfterHold(RKG_PREEMPT_ANSWER_LIMIT_US, (S->SentAt - S->HeldAt) / 10u) == 800000u,
    "a preemption held %llu us keeps 800000 us of the 900000 us answer limit for the ack", (S->SentAt - S->HeldAt) / 10u);
  OomTeardown(F);
  KmdCaseEnd();
}


// ---- tiler OOM：照 kbase 处理的两种情形（group.c 的 RkgGroupProcessTilerOom 开头注释 1～3） ----
// 游标不合理（frag_end > vt_end 或 vt_end ≥ vt_start）时照 kbase 的 handle_oom_event 按 in flight 1、pending 1 申请，
// 不判队列出错；堆到上限时回 0 块。输入：开发板实测的堆（2048 KiB、上限 2、堆上下文 0x211000、组 4193 在 CSG 1、
// 报之前 req 00000501 ack 04000001），游标取设想值 vt_start 27、vt_end 27、frag_end 27（vt_end = vt_start）。
static const OOM_SITE g_OomSiteBadStats = { 1u, 4193u, 27u, 27u, 27u, 0x00000501u, 0x00000001u };

static VOID TestOomBadStats(VOID)
{
  const OOM_BOARD_CASE *C = &g_OomBoard[0];

  KmdCaseBegin("oom-bad-stats");
  OOM_FIX *F = OomSetup(C, &g_OomSiteBadStats, 0);
  ULONG    Mark = KmdLogMark();

  OomRaise(F);
  RkgSchedTilerOom(F->Eng);
  KCHECK(F->G.Group.FatalQueues == 0 && !F->G.Group.Fatal && F->G.Group.State == RKG_GROUP_ACTIVE &&
         KmdLogFind(Mark, "failed to extend the tiler heap") == NULL,
    "oom-bad-stats: statistics out of order do not kill the queue: fatal queues %lx, fatal %lu, state %lu",
    (ULONG)F->G.Group.FatalQueues, (ULONG)F->G.Group.Fatal, F->G.Group.State);
  KCHECK(KmdLogFind(Mark, "heap statistics out of order (vt_start 27 vt_end 27 frag_end 27): asking for a chunk with 1 "
                          "render pass(es) in flight and 1 fragment job(s) pending") != NULL &&
         KmdLogFind(Mark, "vt_start 27 vt_end 27 frag_end 27 (in flight 1, pending fragment 1) -> reply chunk 0") != NULL &&
         !OomEventPending(F) && F->CsIn.HeapStart == 0 && F->CsIn.HeapEnd == 0 && F->Heap.RefusedCount == 1u,
    "oom-bad-stats: asked with 1/1 like kbase, the heap at its limit refuses, the event is answered with no chunk: "
    "event pending %lu, heap_start %llx, refusals %lu", (ULONG)OomEventPending(F), F->CsIn.HeapStart, F->Heap.RefusedCount);
  OomTeardown(F);
  KmdCaseEnd();
}

// 处理时事件已不挂着（挂起再恢复时固件把 ack 置成 req）、或组的 VM 有过页错误：照 kbase 的 kbase_queue_oom_event 不处理，
// 不分块、不写 heap_start/end、不敲门铃。输入同开发板实测的 c2m-max2-x64 一次。
static VOID TestOomNotPending(VOID)
{
  const OOM_BOARD_CASE *C = &g_OomBoard[0];

  KmdCaseBegin("oom-not-pending");
  OOM_FIX *F = OomSetup(C, &g_OomSiteShrink, 0);
  ULONG    Mark;
  ULONG    Rings;

  OomRaise(F);
  F->CsIn.Req = (F->CsIn.Req & ~CSF_CS_TILER_OOM) | (F->CsOut.Ack & CSF_CS_TILER_OOM);   // 固件恢复时 ack = req
  F->CsIn.HeapStart = F->CsIn.HeapEnd = 0x5A5A5000ull;                                   // 回复会改写它
  Rings = F->Doorbells;
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(F->CsIn.HeapStart == 0x5A5A5000ull && F->CsIn.HeapEnd == 0x5A5A5000ull && F->Doorbells == Rings &&
         F->Heap.RefusedCount == 0u && F->G.Queues[0].OomReplyAt == 0 &&
         KmdLogFind(Mark, "not handled: event already acknowledged (req 04000501 ack 04000001)") != NULL &&
         KmdLogFind(Mark, "-> reply chunk") == NULL,
    "oom-not-pending: an acknowledged TILER_OOM is not handled: heap_start %llx, doorbell rung %lu time(s), refusals %lu",
    F->CsIn.HeapStart, F->Doorbells - Rings, F->Heap.RefusedCount);

  // VM 有过页错误：事件挂着也不处理
  OomRaise(F);
  F->Vm.UnhandledFault = TRUE;
  Rings = F->Doorbells;
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(OomEventPending(F) && F->CsIn.HeapStart == 0x5A5A5000ull && F->Doorbells == Rings && F->Heap.RefusedCount == 0u &&
         KmdLogFind(Mark, "not handled: event pending (req 04000501 ack 00000001), group state 1, vm 31 page fault 1") != NULL,
    "oom-not-pending: a pending TILER_OOM of a VM with a page fault is not handled: event pending %lu, heap_start %llx, "
    "doorbell rung %lu time(s), refusals %lu", (ULONG)OomEventPending(F), F->CsIn.HeapStart, F->Doorbells - Rings,
    F->Heap.RefusedCount);
  OomTeardown(F);
  KmdCaseEnd();
}
// ---- 8. 命令流转储里一遍渲染的平铺器上下文（submit.c 的 RkgPfdTilerLog） ---------------------------------------------
// 读 GPU 内存换成一张按地址查的内存表（每项一行 64 字节），表里没有的地址按没有映射处理。核对每种行的原文、读不到时
// 写 not mapped、返回的行数与日志行数相同。开发板实测的输入：出错地址 0x10463000000（当作 Polygon List，没有映射）、
// 增长出的第 3 块 0x800000（TILER_OOM vt_start 4 vt_end 3 frag_end 3 -> reply chunk 800200）里块头之后的 0x800040
// （当作写进块里的 Polygon List），以及计算子队列 CS 2 的初始化流 015a0001fffda500 1700000000000003。流里的 MOVE48、
// 上下文与帧缓冲描述符的地址和字段是按 mesa 树 v10.xml 编出的设想值。另一组用开发板实测的页错误现场 cs1 的原文：帧缓冲描述符
// 1e3fa01c0、平铺器上下文 1e3fa0140 的字 0～13（Polygon List 00080000009f5480，completed 0x800200 / 0x400200）、
// 第二行（Private state 字 24 为 0x133）、堆描述符 1fffdf000（base 600000 bottom 731b40 top 7bc800）、0x9f5480 起两行
// （e40001d898041c86 3f00010463800000 …），出错地址 0x1ce98041680。Polygon List 之下两行是按两行原文的步长往回推的
// 推算值（hosttest_sched.c 的 SrcRecord 同一推法），其中 0x9f5430 的 e40001ce980416d2 按掩码等于出错地址。
typedef struct {
  ULONG64 Va;
  ULONG64 W[8];
} PFD_MEM_LINE;

static const PFD_MEM_LINE g_PfdMem[] = {
  // 帧缓冲描述符：第 8 个字（32 位字 14～15）是平铺器上下文
  { 0x1E4011000ull, { 0, 0, 0, 0, 0, 0, 0, 0x1E4030000ull } },
  { 0x1E4012000ull, { 0, 0, 0, 0, 0, 0, 0, 0 } },  // 只清屏的通道：没有平铺器上下文
  // 平铺器上下文：Polygon List 是出错地址；fb 1920x1080、Hierarchy Mask 0xFFF、heap 0x1FFFD0000、几何缓冲 0x1FFFD1000
  { 0x1E4030000ull, { 0x0000010463000000ull, 0x0437077F00000FFFull, 0x1234567800000000ull, 0x00000001FFFD0000ull,
                      0x00000001FFFD1010ull, 0, 0, 0 } },
  // 平铺器上下文：Polygon List 在增长块 0x800000 的块头之后
  { 0x1E4030080ull, { 0x0000000000800040ull, 0x0437077F00000FFFull, 0, 0x00000001FFFD0000ull, 0x00000001FFFD1010ull,
                      0x0000000000800040ull, 0x0000000000800040ull, 0 } },
  // 平铺器上下文：Polygon List 还是 0
  { 0x1E4030100ull, { 0, 0x0437077F00000FFFull, 0, 0x00000001FFFD0000ull, 0x00000001FFFD1010ull, 0, 0, 0 } },
  { 0x800040ull, { 0x0000000000600200ull, 0x0000000000800200ull, 0, 0, 0, 0, 0, 0x00000000000000FFull } },
  // [board] 第 848 包 D 段的堆描述符 1fffdf000：当前块 0x600000，bottom 731b40，top 7bc800
  { 0x1FFFDF000ull, { 0x0020000000000029ull, 0x600000ull, 0x731B40ull, 0x7BC800ull, 0, 0, 0, 0 } },
  // [board] 第 848 包 D 段：帧缓冲描述符 1e3fa01c0 → 平铺器上下文 1e3fa0140，字 0～13 与第二行原文
  { 0x1E3FA01C0ull, { 0, 0, 0, 0, 0, 0, 0, 0x1E3FA0140ull } },
  { 0x1E3FA0140ull, { 0x00080000009F5480ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull,
                      0x0000000000800200ull, 0x0000000000400200ull, 0 } },
  { 0x1E3FA0180ull, { 0, 0, 0, 0, 0x0000000000000133ull, 0, 0, 0 } },
  // Polygon List 之下两行（推算值：往回第 8～1 条记录）
  { 0x9F5400ull, { 0xE40001C898041366ull, 0x3D00010463800000ull, 0xE40001CA9804148Aull, 0x3D40010463800000ull,
                   0xE40001CC980415AEull, 0x3D80010463800000ull, 0xE40001CE980416D2ull, 0x3DC0010463800000ull } },
  { 0x9F5440ull, { 0xE40001D0980417F6ull, 0x3E00010463800000ull, 0xE40001D29804191Aull, 0x3E40010463800000ull,
                   0xE40001D498041A3Eull, 0x3E80010463800000ull, 0xE40001D698041B62ull, 0x3EC0010463800000ull } },
  // [board] 低 48 位 0x9f5480 起两行原文
  { 0x9F5480ull, { 0xE40001D898041C86ull, 0x3F00010463800000ull, 0xE40001DA98041DAAull, 0x3F40010463800000ull,
                   0xE40001DC98041ECEull, 0x3F80010463800000ull, 0xE40001DE98041FF2ull, 0x3FC0010463800000ull } },
  { 0x9F54C0ull, { 0xE40001E098042116ull, 0x3C00010463C00000ull, 0xE40001E29804223Aull, 0x3C40010463C00000ull,
                   0xE40001E49804235Eull, 0x3C80010463C00000ull, 0xE40001E698042482ull, 0x3CC0010463C00000ull } },
};

// 逐字查表：每个字找覆盖它的那一行；从第一个没有行覆盖的字起算没有映射，返回此前读到的字数（与 RkgPagingGpuRead
// 一样，可以跨行连续读）。
static uint32_t PfdMemRead(void *Arg, uint64_t Va, uint64_t *W, uint32_t Words)
{
  UNREFERENCED_PARAMETER(Arg);
  for (uint32_t k = 0; k < Words; k++) {
    uint64_t At = Va + (uint64_t)k * 8u;
    ULONG    i;

    for (i = 0; i < RTL_NUMBER_OF(g_PfdMem); i++) {
      if (At >= g_PfdMem[i].Va && At - g_PfdMem[i].Va < sizeof(g_PfdMem[i].W)) {
        break;
      }
    }
    if (i == RTL_NUMBER_OF(g_PfdMem)) {
      return k;                                      // 从这个字起没有映射
    }
    W[k] = g_PfdMem[i].W[(At - g_PfdMem[i].Va) / 8u];
  }
  return Words;
}

static VOID TestPfdTilerLog(VOID)
{
  static const ULONG64 Frag[4] = {
    0x01280001E4011001ull,                            // MOVE48 r40 帧缓冲描述符 | 标志 1
    0x01260001E4030000ull,                            // MOVE48 r38：不是 FBD_POINTER，不跟
    0x01280001E4060001ull,                            // 帧缓冲描述符读不到
    0x01280001E4012001ull,                            // 只清屏的通道
  };
  static const ULONG64 Vt[4] = {
    0x01280001E4030080ull,                            // MOVE48 r40 平铺器上下文
    0x01280001E4050000ull,                            // 平铺器上下文读不到
    0x01280001E4030100ull,                            // Polygon List 为 0
    0x0300000000000000ull,                            // 别的指令
  };
  static const ULONG64 Init[2] = { 0x015A0001FFFDA500ull, 0x1700000000000003ull };
  static const ULONG64 Board[1] = { 0x01280001E3FA01C1ull };   // [board] 片元流 +120 的 MOVE48 r40 1e3fa01c1
  RKG_PFS_CTX_SET Set;
  ULONG Mark;
  ULONG N;

  KmdCaseBegin("pfdump-tiler-ctx");
  RtlZeroMemory(&Set, sizeof(Set));
  // 片元子队列 CS 1：经帧缓冲描述符找平铺器上下文
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(3u, RKG_PFS_CS_FRAG, Frag, RTL_NUMBER_OF(Frag), 0x10463000000ull, PfdMemRead, NULL, &Set);
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs1 fbd 1e4011000 (mov48 r40 1e4011001 at stream +0): tiler_ctx 1e4030000") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 tiler ctx 1e4030000 (fbd 1e4011000): polygon_list 10463000000 (va 10463000000, high 16 "
                          "bits 0000) heap 1fffd0000 geom_buf "
                          "1fffd1000 geom_buf_size 65536 completed_top 0 completed_bottom 0 hierarchy_mask 0x0fff sample_pattern 0 "
                          "fb 1920x1080 layers 1 layer_offset 0; words 0-13 0000010463000000 0437077f00000fff "
                          "1234567800000000 00000001fffd0000 00000001fffd1010 0000000000000000 0000000000000000") != NULL,
    "pfdump-tiler-ctx: cs1 follows the framebuffer descriptor (flag bits dropped) to tiler ctx 1e4030000 and writes words 0-13 "
    "as fields");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 -80 (tiler ctx 1e4030000): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 -40 (tiler ctx 1e4030000): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 +0 (tiler ctx 1e4030000): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 +40 (tiler ctx 1e4030000): not mapped") != NULL,
    "pfdump-tiler-ctx: the polygon list at the board fault va 10463000000 is not mapped, the two lines below it and the two "
    "lines from it say so");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs1 tiler ctx 1e4030000 +40: not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 heap desc 1fffd0000 (tiler ctx 1e4030000): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 scan (tiler ctx 1e4030000): 0 of 262144 byte(s) read, the "
                          "first 262144 byte(s), no completed chunk ends within them; 0 zero, 0 in completed chunk(s), 0 in the "
                          "current chunk (heap desc not read), 0 other") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 source (tiler ctx 1e4030000): fault va 10463000000; words "
                          "equal to it under mask 0000ffffffffff80 in 0 chunk(s) []: 0 of 0 byte(s) read, 0 hit(s); no nonzero "
                          "word read") != NULL,
    "pfdump-tiler-ctx: the second context line, the heap descriptor and the scan say not mapped / 0 of 262144 byte(s) read; "
    "with no completed chunk and no heap descriptor the source search has no chunk to read");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs1 fbd 1e4060000 (mov48 r40 1e4060001 at stream +10): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 fbd 1e4012000 (mov48 r40 1e4012001 at stream +18): tiler_ctx 0") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 tiler ctx 0 (fbd 1e4012000): null, not read") != NULL &&
         KmdLogFind(Mark, "1e4030000 at stream +8") == NULL,
    "pfdump-tiler-ctx: an unmapped descriptor writes not mapped, a clear-only pass has tiler ctx 0, MOVE48 r38 is not followed");
  KCHECK(N == 13u && KmdLogCount(Mark, "pfdump #3 cs1 ") == 13u,
    "pfdump-tiler-ctx: cs1 returns %lu line(s) and logged %lu (want 13 and 13)", N, KmdLogCount(Mark, "pfdump #3 cs1 "));
  KCHECK(Set.N == 1u && Set.Va[0] == 0x1E4030000ull,
    "pfdump-tiler-ctx: the fragment stream hands its tiler ctx 1e4030000 to the snapshot ring, not the clear-only pass's 0 "
    "(%lu ctx, first %llx)", (ULONG)Set.N, Set.Va[0]);

  // 顶点与分块子队列 CS 0：MOVE48 r40 的目标就是平铺器上下文
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(3u, RKG_PFS_CS_VT, Vt, RTL_NUMBER_OF(Vt), 0u, PfdMemRead, NULL, &Set);
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs0 tiler ctx 1e4030080 (mov48 r40 at stream +0): polygon_list 800040 (va 800040, high 16 "
                          "bits 0000) heap 1fffd0000 "
                          "geom_buf 1fffd1000 geom_buf_size 65536 completed_top 800040 completed_bottom 800040 hierarchy_mask "
                          "0x0fff") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 +0 (tiler ctx 1e4030080): 0000000000600200 0000000000800200 "
                          "0000000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000 "
                          "00000000000000ff") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 +40 (tiler ctx 1e4030080): not mapped") != NULL,
    "pfdump-tiler-ctx: cs0 reads the polygon list inside the grown chunk 800000 (first line mapped, second not)");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 scan (tiler ctx 1e4030080): 64 of 262080 byte(s) read, to the end "
                          "of the completed_top chunk 800000; 5 zero, 1 in completed chunk(s), 0 in the current chunk (heap desc "
                          "not read), 2 other: +0 0000000000600200, +38 00000000000000ff") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 -80 (tiler ctx 1e4030080): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 -40 (tiler ctx 1e4030080): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 source (tiler ctx 1e4030080): no page fault recorded for this vm, "
                          "not searched") != NULL,
    "pfdump-tiler-ctx: the scan stops where the memory ends (64 of 262080 bytes up to the 256 KiB chunk end) and lists the "
    "two words outside chunk 800000; a VM without a page fault is not searched for a source");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs0 tiler ctx 1e4050000 (mov48 r40 at stream +8): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 0 (tiler ctx 1e4030100): null, not read") != NULL &&
         N == 14u && KmdLogCount(Mark, "pfdump #3 cs0 ") == 14u && Set.N == 1u,
    "pfdump-tiler-ctx: an unmapped tiler ctx writes not mapped, a zero polygon list is not read, the vertex/tiler stream adds "
    "no ctx to the set; %lu line(s), logged %lu (want 14), %lu ctx", N, KmdLogCount(Mark, "pfdump #3 cs0 "), (ULONG)Set.N);

  // 计算子队列不找；流里没有 r40 时写一行 none
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(3u, 2u, Init, RTL_NUMBER_OF(Init), 0u, PfdMemRead, NULL, NULL);
  ULONG N2 = RkgPfdTilerLog(3u, RKG_PFS_CS_VT, Init, RTL_NUMBER_OF(Init), 0u, PfdMemRead, NULL, NULL);
  KCHECK(N == 0u && KmdLogFind(Mark, "pfdump #3 cs2") == NULL && N2 == 1u &&
         KmdLogFind(Mark, "pfdump #3 cs0 tiler ctx: none (no MOVE48 r40 in 2 stream word(s))") != NULL,
    "pfdump-tiler-ctx: [board] the compute init stream (MOVE48 r90 1fffda500) gives no tiler ctx: cs2 %lu line(s), as cs0 %lu "
    "line(s) saying none", N, N2);

  // [board] 第 848 包 D 段的平铺器上下文：Polygon List 高 16 位 0008，按低 48 位 0x9f5480 读；块 0x800000 到块尾 0xab80
  // 字节；出错地址 0x1ce98041680
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(5u, RKG_PFS_CS_FRAG, Board, RTL_NUMBER_OF(Board), 0x1CE98041680ull, PfdMemRead, NULL, &Set);
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 fbd 1e3fa01c0 (mov48 r40 1e3fa01c1 at stream +0): tiler_ctx 1e3fa0140") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 tiler ctx 1e3fa0140 (fbd 1e3fa01c0): polygon_list 80000009f5480 (va 9f5480, high 16 bits "
                          "0008) heap 1fffdf000 geom_buf 1fffe0000 geom_buf_size 65536 completed_top 800200 completed_bottom "
                          "400200 hierarchy_mask 0x00fe sample_pattern 0 fb 1920x1080 layers 1 layer_offset 0; words 0-13 "
                          "00080000009f5480 0437077f000000fe 0000000000000000 00000001fffdf000 00000001fffe0010 "
                          "0000000000800200 0000000000400200") != NULL,
    "pfdump-tiler-ctx: [board] the D context line shows polygon_list 80000009f5480 as va 9f5480 with high bits 0008");
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 tiler ctx 1e3fa0140 +40: 0000000000000000 0000000000000000 0000000000000000 "
                          "0000000000000000 0000000000000133 0000000000000000 0000000000000000 0000000000000000") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 heap desc 1fffdf000 (tiler ctx 1e3fa0140): size 2097152 base 600000 bottom 731b40 top "
                          "7bc800; words 0-7 0020000000000029 0000000000600000 0000000000731b40 00000000007bc800") != NULL,
    "pfdump-tiler-ctx: [board] the second context line (words 16-31) and the heap descriptor read as on the board");
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 -80 (tiler ctx 1e3fa0140): e40001c898041366 3d00010463800000 "
                          "e40001ca9804148a 3d40010463800000 e40001cc980415ae 3d80010463800000 e40001ce980416d2 "
                          "3dc0010463800000") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 -40 (tiler ctx 1e3fa0140): e40001d0980417f6") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 +0 (tiler ctx 1e3fa0140): e40001d898041c86 3f00010463800000 "
                          "e40001da98041daa 3f40010463800000 e40001dc98041ece 3f80010463800000 e40001de98041ff2 "
                          "3fc0010463800000") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 +40 (tiler ctx 1e3fa0140): e40001e098042116 3c00010463c00000") != NULL &&
         KmdLogFind(Mark, "polygon list 80000009f5480") == NULL,
    "pfdump-tiler-ctx: [board] the two lines below va 9f5480 come before the two lines from it; all are read at the 48-bit va");
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 scan (tiler ctx 1e3fa0140): 128 of 43904 byte(s) read, to the end "
                          "of the completed_top chunk 800000; 0 zero, 0 in completed chunk(s), 0 in the current chunk 600000, "
                          "16 other: +0 e40001d898041c86, +8 3f00010463800000, +10 e40001da98041daa, +18 3f40010463800000")
           != NULL,
    "pfdump-tiler-ctx: [board] the scan of the two board lines ends as the board line does (first four others) and names the "
    "current chunk 600000");
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 source (tiler ctx 1e3fa0140): fault va 1ce98041680; words equal to "
                          "it under mask 0000ffffffffff80 in 3 chunk(s) [800000 400000 600000(current)]: 320 of 6291456 byte(s) "
                          "read, 1 hit(s): 9f5430 (-50) e40001ce980416d2") != NULL,
    "pfdump-tiler-ctx: [board] the source search covers the completed chunks 800000, 400000 and the current chunk 600000 and "
    "finds the word 0x50 below the polygon list whose low 48 bits under the mask are the fault va");
  KCHECK(N == 10u && KmdLogCount(Mark, "pfdump #5 cs1 ") == 10u,
    "pfdump-tiler-ctx: [board] cs1 returns %lu line(s) and logged %lu (want 10 and 10)", N, KmdLogCount(Mark, "pfdump #5 cs1 "));
  KCHECK(Set.N == 2u && Set.Va[1] == 0x1E3FA0140ull,
    "pfdump-tiler-ctx: [board] the D fragment tiler ctx 1e3fa0140 joins the set after 1e4030000 (%lu ctx)", (ULONG)Set.N);
  KmdCaseEnd();
}

// ---- 8b. 片元作业开始时的快照环（submit.c 的 RkgPfdPlistSnapLog） ---------------------------------------------------
// 内存三段：同步对象数组整块分配（0xac0 字节，头在 +0x80、8 个槽从 +0xc0 起）、此刻的平铺器上下文 128 字节、此刻的分块
// 指针表开头 128 字节。开发板实测的输入：P 段同步对象数组 0x1fffda000（同
// 一驱动的 frag_diag 单测）、平铺器上下文 0x1fffc6140 的 16 个字与分块指针表 0x7e4680 的 +0、+40 两行原文。槽里的内容
// 按 mesa 单测 panvk_frag_diag 第 5 节写入一侧的结果构造（第一遍写第 0 槽，序号 1，state read）。
#define PSNAP_SYNC   0x1FFFDA000ull
#define PSNAP_CTX    0x1FFFC6140ull
#define PSNAP_TABLE  0x7E4680ull

typedef struct {
  ULONG64 Sync[0xAC0u / 8u];
  ULONG64 Ctx[16];
  ULONG64 Table[16];
} PSNAP_MEM;

static const ULONG64 g_PsnapCtx[16] = {
  0x00080000007E4680ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull,
  0x0000000000600200ull, 0x0000000000600200ull, 0, 0, 0, 0, 0, 0x0000000000000126ull, 0, 0, 0,
};
static const ULONG64 g_PsnapTable[16] = {
  0x3F00010463000000ull, 0xE400019A98032DA2ull, 0x3F40010463000000ull, 0xE400019C98032EC6ull,
  0x3F80010463000000ull, 0xE400019E98032FEAull, 0x3FC0010463000000ull, 0xE40001A09803310Eull,
  0x3C00010463400000ull, 0xE40001A298033232ull, 0x3C40010463400000ull, 0xE40001A498033356ull,
  0x3C80010463400000ull, 0xE40001A69803347Aull, 0x3CC0010463400000ull, 0xE40001A89803359Eull,
};

static uint32_t PsnapMemRead(void *Arg, uint64_t Va, uint64_t *W, uint32_t Words)
{
  const PSNAP_MEM *M = (const PSNAP_MEM *)Arg;

  for (uint32_t k = 0; k < Words; k++) {
    uint64_t At = Va + (uint64_t)k * 8u;

    if (At >= PSNAP_SYNC && At - PSNAP_SYNC < sizeof(M->Sync)) {
      W[k] = M->Sync[(At - PSNAP_SYNC) / 8u];
    } else if (At >= PSNAP_CTX && At - PSNAP_CTX < sizeof(M->Ctx)) {
      W[k] = M->Ctx[(At - PSNAP_CTX) / 8u];
    } else if (At >= PSNAP_TABLE && At - PSNAP_TABLE < sizeof(M->Table)) {
      W[k] = M->Table[(At - PSNAP_TABLE) / 8u];
    } else {
      return k;
    }
  }
  return Words;
}

// 槽 Slot：序号、state、平铺器上下文地址，ctx 与（Table 不为 NULL 时）table 两段
static VOID PsnapSlotSet(PSNAP_MEM *M, ULONG Slot, ULONG Seq, ULONG State, ULONG64 Ctx, const ULONG64 *Table)
{
  ULONG64 *S = &M->Sync[(RKG_PFS_PSNAP_SLOT0 + Slot * RKG_PFS_PSNAP_SLOT_BYTES) / 8u];

  RtlZeroMemory(S, RKG_PFS_PSNAP_SLOT_BYTES);
  S[0] = ((ULONG64)State << 32) | Seq;
  S[1] = Ctx;
  RtlCopyMemory(&S[RKG_PFS_PSNAP_CTX_WORD], g_PsnapCtx, sizeof(g_PsnapCtx));
  if (Table != NULL) {
    RtlCopyMemory(&S[RKG_PFS_PSNAP_TABLE_WORD], Table, 16u * 8u);
  }
}

static VOID TestPfdPlistSnapLog(VOID)
{
  static PSNAP_MEM M;
  RKG_PFS_CTX_SET  Set;
  ULONG64         *Hdr = &M.Sync[RKG_PFS_SYNC_PSNAP / 8u];
  ULONG            Mark;
  ULONG            N;

  KmdCaseBegin("pfdump-plist-snap");
  RtlZeroMemory(&M, sizeof(M));
  RtlCopyMemory(M.Ctx, g_PsnapCtx, sizeof(M.Ctx));
  RtlCopyMemory(M.Table, g_PsnapTable, sizeof(M.Table));
  RtlZeroMemory(&Set, sizeof(Set));
  Set.N = 1u;
  Set.Va[0] = PSNAP_CTX;

  // 标志关：+0x80 一行 magic 对不上，一行 off；上下文第一个字不像地址时不写；头读不到写 not mapped
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, PSNAP_SYNC, &Set, PsnapMemRead, &M);
  KCHECK(N == 1u && KmdLogFind(Mark, "pfdump #7 plist snap 1fffda080: off (magic 00000000 slots 0 slot_bytes 0x0)") != NULL &&
         KmdLogCount(Mark, "pfdump #7 plist snap") == 1u,
    "pfdump-plist-snap: with frag_plist_snap off the header line says off (%lu line(s))", N);
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, 0u, &Set, PsnapMemRead, &M);
  ULONG N2 = RkgPfdPlistSnapLog(7u, 0x1E0000000ull, &Set, PsnapMemRead, &M);
  KCHECK(N == 0u && N2 == 1u && KmdLogFind(Mark, "pfdump #7 plist snap 1e0000080: not mapped") != NULL &&
         KmdLogCount(Mark, "pfdump #7 plist snap") == 1u,
    "pfdump-plist-snap: syncobjs 0 writes nothing, an unmapped header writes not mapped (%lu, %lu line(s))", N, N2);

  // [board] 标志开，第一遍：第 0 槽 seq 1 读了表，此刻上下文与表都与快照相同
  Hdr[0] = ((ULONG64)1u << 32) | RKG_PFS_PSNAP_MAGIC;
  Hdr[1] = ((ULONG64)RKG_PFS_PSNAP_SLOTS << 32) | 1u;
  Hdr[2] = RKG_PFS_PSNAP_SLOT_BYTES;
  PsnapSlotSet(&M, 0u, 1u, RKG_PFS_PSNAP_READ, PSNAP_CTX, g_PsnapTable);
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, PSNAP_SYNC, &Set, PsnapMemRead, &M);
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap 1fffda080: count 1 next 1, 8 slot(s) of 0x140 byte(s) from 1fffda0c0") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0: seq 1 state read tiler ctx 1fffc6140 polygon_list 80000007e4680 "
                          "completed_top 600200 completed_bottom 600200 private 126; now: ctx 0 word(s) differ (mask 0000), "
                          "table 7e4680 0 word(s) differ (mask 0000)") != NULL,
    "pfdump-plist-snap: [board] the header and the slot 0 line (P-segment context fields, nothing changed since the snapshot)");
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap for tiler ctx 1fffc6140: slot 0 seq 1 state read (1 slot(s) match, newest "
                          "taken)") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 ctx 1fffc6140 +0 at fragment start: 00080000007e4680 0437077f000000fe "
                          "0000000000000000 00000001fffdf000 00000001fffe0010 0000000000600200 0000000000600200 "
                          "0000000000000000") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 ctx 1fffc6140 +40 at fragment start: 0000000000000000 0000000000000000 "
                          "0000000000000000 0000000000000000 0000000000000126") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 table 7e4680 +0 at fragment start: 3f00010463000000 e400019a98032da2 "
                          "3f40010463000000 e400019c98032ec6 3f80010463000000 e400019e98032fea 3fc0010463000000 "
                          "e40001a09803310e") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 table 7e4680 +40 at fragment start: 3c00010463400000") != NULL &&
         KmdLogFind(Mark, "+0 now:") == NULL && KmdLogFind(Mark, "+40 now:") == NULL,
    "pfdump-plist-snap: [board] the faulting tiler ctx picks slot 0 and writes the snapshot ctx and table lines; equal spans "
    "write no now lines");
  KCHECK(N == 7u && KmdLogCount(Mark, "pfdump #7 plist snap") == 7u,
    "pfdump-plist-snap: [board] %lu line(s), logged %lu (want 7)", N, KmdLogCount(Mark, "pfdump #7 plist snap"));

  // 之后表 +0 与 +78 被改写、上下文的 completed_top 变了；第 1 槽是另一遍（别的上下文，高 32 位不对没有读表），
  // 第 2 槽正在写；出错的上下文之外另有一个找不到槽的
  M.Table[0] = 0x0000000000600240ull;
  M.Table[15] = 0u;
  M.Ctx[5] = 0x0000000000800200ull;
  PsnapSlotSet(&M, 1u, 2u, RKG_PFS_PSNAP_SKIPPED, 0x1FFFC6540ull, NULL);
  PsnapSlotSet(&M, 2u, 3u, RKG_PFS_PSNAP_WRITING, PSNAP_CTX, NULL);
  M.Sync[(RKG_PFS_PSNAP_SLOT0 + 2u * RKG_PFS_PSNAP_SLOT_BYTES) / 8u + RKG_PFS_PSNAP_CTX_WORD] = 0;   // 上下文只抄了一半
  Hdr[0] = ((ULONG64)3u << 32) | RKG_PFS_PSNAP_MAGIC;
  Hdr[1] = ((ULONG64)RKG_PFS_PSNAP_SLOTS << 32) | 3u;
  Set.N = 2u;
  Set.Va[1] = 0x1E3FA0140ull;
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, PSNAP_SYNC, &Set, PsnapMemRead, &M);
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap slot 0: seq 1 state read tiler ctx 1fffc6140 polygon_list 80000007e4680 "
                          "completed_top 600200 completed_bottom 600200 private 126; now: ctx 1 word(s) differ (mask 0020), "
                          "table 7e4680 2 word(s) differ (mask 8001)") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 1: seq 2 state skipped tiler ctx 1fffc6540 polygon_list 80000007e4680 "
                          "completed_top 600200 completed_bottom 600200 private 126; now: ctx not mapped, table not read")
           != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 2: seq 3 state writing tiler ctx 1fffc6140 polygon_list 0 ") != NULL,
    "pfdump-plist-snap: the slot lines give the changed words as masks (completed_top is ctx word 5, table words 0 and 15), "
    "a skipped slot reads no table, a slot being written shows state writing");
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap for tiler ctx 1fffc6140: slot 2 seq 3 state writing (2 slot(s) match, newest "
                          "taken)") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 2 ctx 1fffc6140 +0 at fragment start: 0000000000000000 0437077f000000fe")
           != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 2 ctx 1fffc6140 +0 now: 00080000007e4680 0437077f000000fe 0000000000000000 "
                          "00000001fffdf000 00000001fffe0010 0000000000800200") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 2 table") == NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap for tiler ctx 1e3fa0140: no slot (3 of 8 written)") != NULL,
    "pfdump-plist-snap: the newest matching slot is taken even while being written (its ctx differs, so the now lines "
    "follow; no table for it), an unknown tiler ctx finds no slot");
  KCHECK(N == 10u && KmdLogCount(Mark, "pfdump #7 plist snap") == 10u,
    "pfdump-plist-snap: %lu line(s), logged %lu (want 1 header + 3 slots + 1 pick + 2 + 2 now + 1 no slot = 10)", N,
    KmdLogCount(Mark, "pfdump #7 plist snap"));

  // 只留第 0 槽可挑：表与上下文都与快照不同，各多两行此刻的内容
  PsnapSlotSet(&M, 2u, 0u, 0u, 0u, NULL);
  M.Sync[(RKG_PFS_PSNAP_SLOT0 + 2u * RKG_PFS_PSNAP_SLOT_BYTES) / 8u + 1u] = 0;
  Set.N = 1u;
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, PSNAP_SYNC, &Set, PsnapMemRead, &M);
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap for tiler ctx 1fffc6140: slot 0 seq 1 state read (1 slot(s) match") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 table 7e4680 +0 now: 0000000000600240 e400019a98032da2") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 table 7e4680 +40 now: 3c00010463400000 e40001a298033232 "
                          "3c40010463400000 e40001a498033356 3c80010463400000 e40001a69803347a 3cc0010463400000 "
                          "0000000000000000") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 ctx 1fffc6140 +0 now:") != NULL &&
         N == 12u && KmdLogCount(Mark, "pfdump #7 plist snap") == 12u,
    "pfdump-plist-snap: slot 0 with both spans changed writes the snapshot and the now lines of each (%lu line(s), want 12)",
    N);
  KmdCaseEnd();
}

// ---- 9. CRU 硬复位之后的电源域循环（hw.c 的 GpuCruPulse、GpuHardResetPowerCycle，reset.c 的 HardRetry，
//      device.c 的 GpuLeftoverCheckLocked） --------------------------------------------------------------------------------
// 寄存器模型（GPU、PMU1、CRU 三块窗口）只取复位路径的轮询与读回条件，不另造硬件行为：
//   * GPU：g_HrWedged 为真时是开发板实测的挂死（MCU_CONTROL = DISABLE 之后 MCU_STATUS 仍为 1，清缓存与软复位都不完成），
//     为假时 DISABLE 把 MCU_STATUS 置 0，软复位置 RAWSTAT 的 RESET_COMPLETED 并把 MCU_STATUS、GPU_STATUS、L2_READY 归 0，
//     清缓存置 CLEAN_CACHES_COMPLETED；L2_PWRON / L2_PWROFF 的 bit0 把 L2_READY 置 1 / 0；三组 INT_CLEAR 清对应 RAWSTAT 的位。
//     电源域断电期间对 GPU 窗口的任何读写记进 g_HrOffAccess（真硬件上是总线挂死）。
//   * CRU：高 16 位是写使能，只改使能的位；SOFTRST_CON66 bit4 写 1 是复位线脉冲（计 g_HrPulses），g_HrPulseClears 为真时
//     清掉挂死、核的状态归零。
//   * PMU1：高 16 位是写使能；0x10C bit0（GPU 总线空闲请求）写什么，0x118 与 0x120 的 bit0 就跟成什么，g_HrPortStuck 为真时
//     请求写 1 也不应答（GPU 的总线口在互连上还有未完成的事务）；0x14C bit0 写 1 断电（0x290 bit1 清 0、0x180 bit0 置 1、
//     GPU 状态归零、挂死清除），写 0 上电。
// 初值取开发板实测（停设备挂死之后的内核日志与装包日志）：PMU 10c=00000010 118=00000cbe 120=00000cbe 14c=0000eaf8
//   180=0000eaf8 290=ffff8a83（"power P0" 行，电源域开着），CRU sel158=00001f01 gate66=00000004 gate67=0 softrst66=0，
//   GPU_ID a8670005、MCU_STATUS 1、GPU_STATUS 00000001、L2_READY 1（"leftover" 那一行的读数）。
static BOOLEAN g_HrWedged;
static BOOLEAN g_HrPulseClears;
static BOOLEAN g_HrPortStuck;
static BOOLEAN g_HrDomainOff;
static ULONG   g_HrPulses;
static ULONG   g_HrOffAccess;

static VOID HrGpuSet(ULONG Off, ULONG V) { kshim_mmio_poke32(GPU_MMIO_PHYS + Off, V); }
static ULONG HrGpuGet(ULONG Off) { return kshim_mmio_peek32(GPU_MMIO_PHYS + Off); }

// 核复位（软复位、复位线、断电共用）：MCU 停、GPU 空闲、L2 掉电、三组 RAWSTAT 清零
static VOID HrCoreReset(VOID)
{
  HrGpuSet(MCU_STATUS, MCU_STATUS_DISABLED);
  HrGpuSet(GPU_STATUS, 0u);
  HrGpuSet(GPU_L2_READY, 0u);
  HrGpuSet(GPU_INT_BASE + INT_RAWSTAT, 0u);
  HrGpuSet(JOB_INT_BASE + INT_RAWSTAT, 0u);
  HrGpuSet(MMU_INT_BASE + INT_RAWSTAT, 0u);
}

static ULONG64 HrGpuRead(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Stored)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Pa);
  UNREFERENCED_PARAMETER(Width);
  if (g_HrDomainOff) g_HrOffAccess++;
  return Stored;
}

static BOOLEAN HrGpuWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - GPU_MMIO_PHYS);
  ULONG V = (ULONG)Value;

  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  if (g_HrDomainOff) {
    g_HrOffAccess++;
    return FALSE;
  }
  if (Off == GPU_INT_BASE + INT_CLEAR || Off == JOB_INT_BASE + INT_CLEAR || Off == MMU_INT_BASE + INT_CLEAR) {
    ULONG Raw = Off - INT_CLEAR + INT_RAWSTAT;
    HrGpuSet(Raw, HrGpuGet(Raw) & ~V);
    return FALSE;
  }
  if (Off == GPU_CMD) {
    if (V == GPU_SOFT_RESET && !g_HrWedged) {
      HrCoreReset();
      HrGpuSet(GPU_INT_BASE + INT_RAWSTAT, GPU_IRQ_RESET_COMPLETED);
    } else if (V == GPU_FLUSH_CLEAN_INV && !g_HrWedged) {
      HrGpuSet(GPU_INT_BASE + INT_RAWSTAT, HrGpuGet(GPU_INT_BASE + INT_RAWSTAT) | GPU_IRQ_CLEAN_CACHES_COMPLETED);
    }
    return TRUE;
  }
  if (Off == MCU_CONTROL && V == MCU_CONTROL_DISABLE && !g_HrWedged) {
    HrGpuSet(MCU_STATUS, MCU_STATUS_DISABLED);
  }
  if (Off == GPU_L2_PWRON && (V & 1u) != 0) {
    HrGpuSet(GPU_L2_READY, 1u);
    return FALSE;
  }
  if (Off == GPU_L2_PWROFF && (V & 1u) != 0) {
    HrGpuSet(GPU_L2_READY, 0u);
    return FALSE;
  }
  return TRUE;
}

static VOID HrHiwordMerge(ULONG64 Pa, ULONG64 Value)
{
  ULONG We = (ULONG)((Value >> 16) & 0xFFFFu);
  ULONG Dat = (ULONG)Value & 0xFFFFu;
  kshim_mmio_poke32(Pa, (kshim_mmio_peek32(Pa) & ~We) | (Dat & We));
}

static BOOLEAN HrCruWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) kshim_fail("MMIO", "cru: a %lu-byte access; the model answers 32-bit accesses only", (ULONG)Width);
  HrHiwordMerge(Pa, Value);
  if (Pa - CRU_PHYS == CRU_SOFTRST_CON66 && ((Value >> 16) & 0x10u) != 0 && (Value & 0x10u) != 0) {
    g_HrPulses++;
    if (g_HrPulseClears) {
      g_HrWedged = FALSE;
      HrCoreReset();
    }
  }
  return FALSE;
}

static VOID HrPmuBit(ULONG Off, ULONG Mask, BOOLEAN One)
{
  ULONG64 Pa = PMU1_PHYS + Off;
  kshim_mmio_poke32(Pa, One ? (kshim_mmio_peek32(Pa) | Mask) : (kshim_mmio_peek32(Pa) & ~Mask));
}

static BOOLEAN HrPmuWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - PMU1_PHYS);
  ULONG We = (ULONG)((Value >> 16) & 0xFFFFu);
  BOOLEAN One = ((ULONG)Value & PMU_GPU_BIT) != 0;

  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) kshim_fail("MMIO", "pmu: a %lu-byte access at 0x%03lx; the model answers 32-bit accesses only", (ULONG)Width, Off);
  HrHiwordMerge(Pa, Value);
  if ((We & PMU_GPU_BIT) == 0) return FALSE;
  if (Off == PMU_BUS_IDLE_SFTCON0 && !(One && g_HrPortStuck)) {
    HrPmuBit(PMU_BUS_IDLE_ACK0, PMU_GPU_BIT, One);
    HrPmuBit(PMU_BUS_IDLE_ST0, PMU_GPU_BIT, One);
  } else if (Off == PMU_PWR_GATE_SFTCON0) {
    HrPmuBit(PMU_BISR_STATUS4, PMU_GPU_REPAIR_BIT, !One);
    HrPmuBit(PMU_PWR_GATE_ST0, PMU_GPU_BIT, One);
    g_HrDomainOff = One;
    if (One) {
      g_HrWedged = FALSE;
      HrCoreReset();
    }
  }
  return FALSE;
}

// 摆出开发板实测的现场：电源域开着、MCU 挂在 enabled 上停不下、软复位不完成；驱动侧电源路径、寄存器可访问
static PGPU_DEVICE HrRigUp(BOOLEAN PulseClears, BOOLEAN PortStuck, ULONG HwState)
{
  static const struct { ULONG Off; ULONG Val; } PmuSeed[] = {
    { PMU_BUS_IDLE_SFTCON0, 0x00000010u }, { PMU_BUS_IDLE_ACK0, 0x00000CBEu }, { PMU_BUS_IDLE_ST0, 0x00000CBEu },
    { PMU_PWR_GATE_SFTCON0, 0x0000EAF8u }, { PMU_PWR_GATE_ST0, 0x0000EAF8u }, { PMU_BISR_STATUS4, 0xFFFF8A83u },
  };
  PGPU_DEVICE Dev = SchedDevAdd();
  ULONG i;

  g_HrWedged = TRUE;
  g_HrPulseClears = PulseClears;
  g_HrPortStuck = PortStuck;
  g_HrDomainOff = FALSE;
  g_HrPulses = 0;
  g_HrOffAccess = 0;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, HrGpuRead, HrGpuWrite, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->Pmu = (volatile ULONG *)kshim_mmio_add("pmu1", PMU1_PHYS, PMU1_MAP_SIZE, NULL, HrPmuWrite, NULL);
  Dev->Cru = (volatile ULONG *)kshim_mmio_add("cru", CRU_PHYS, CRU_MAP_SIZE, NULL, HrCruWrite, NULL);
  for (i = 0; i < RTL_NUMBER_OF(PmuSeed); i++) kshim_mmio_poke32(PMU1_PHYS + PmuSeed[i].Off, PmuSeed[i].Val);
  kshim_mmio_poke32(CRU_PHYS + CRU_CLKSEL_CON158, 0x00001F01u);
  kshim_mmio_poke32(CRU_PHYS + CRU_GATE_CON66, 0x00000004u);
  kshim_mmio_poke32(CRU_PHYS + CRU_GPLL_CON0, 0x000000C6u);
  kshim_mmio_poke32(CRU_PHYS + CRU_GPLL_CON1, 0x00000042u);
  HrGpuSet(GPU_ID, GPU_EXPECT_ID);
  HrGpuSet(MCU_STATUS, MCU_STATUS_ENABLED);
  HrGpuSet(GPU_STATUS, 1u);
  HrGpuSet(GPU_L2_READY, 1u);
  HrGpuSet(MMU_INT_BASE + INT_RAWSTAT, 0x00FF0000u); // 开发板现场读数：8 个 AS 的命令完成位，没有页错误
  Dev->PowerPath = GPU_PWR_DRIVER;
  Dev->HwOn = TRUE;
  Dev->HwState = HwState;
  return Dev;
}

static VOID HrRigDown(PGPU_DEVICE Dev)
{
  Dev->Regs = NULL;                                  // 三块窗口由 kshim 在用例结束时撤销，拆除时不归还、不再访问
  Dev->RegsLen = 0;
  Dev->Pmu = NULL;
  Dev->Cru = NULL;
  Dev->HwOn = FALSE;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->PowerPath = GPU_PWR_NONE;
  KmdDevRemove(Dev);
}

// 轨迹里第一次写 Pa、值的低 16 位等于 Lo 的序号（From 起）；没有时回 -1
static LONG HrFindWriteLo(ULONG64 Pa, ULONG Lo, ULONG Mask, ULONG From)
{
  ULONG n = kshim_mmio_trace_count();
  for (ULONG i = From; i < n; i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e->Write && e->Pa == Pa && ((ULONG)e->Value & Mask) == Lo) return (LONG)i;
  }
  return -1;
}

// 硬复位之后要重设的那几样（根因分析的结论）：复位线只复位 GPU 核，所以核停下（停 MCU、软复位）之后，以 GPU 总线
// 空闲握手为闸门，电源域断一次再上电，再软复位、L2 上电（一致性协议在 L2 上电之前写），然后才启动固件。PortStuck 为真时
// 闸门不过：撤回空闲请求、不断电、不启动固件，进 BROKEN（GPU 核停在干净状态，留给下一次启动）。走 TDR 的入口
// RkgDxgkResetFromTimeout；主机上没有固件，⑥ 的重载以 STATUS_INVALID_DEVICE_STATE 失败，这里只看它有没有被走到。
static VOID TestHardResetPowerCycle(BOOLEAN PortStuck)
{
  KmdCaseBegin(PortStuck ? "hard-reset-bus-not-idle" : "hard-reset-power-cycle");
  PGPU_DEVICE Dev = HrRigUp(TRUE, PortStuck, RK3588GPU_HW_FW_RUNNING);
  PRKG_ENGINE Eng = RkgEng(Dev);
  EngineReady(Eng);
  kshim_mmio_trace_clear();
  ULONG mark = KmdLogMark();
  NTSTATUS st = RkgDxgkResetFromTimeout(Dev);

  const ULONG64 Soft66 = CRU_PHYS + CRU_SOFTRST_CON66, Req = PMU1_PHYS + PMU_BUS_IDLE_SFTCON0, Pwr = PMU1_PHYS + PMU_PWR_GATE_SFTCON0;
  LONG pulse = kshim_mmio_find_write(Soft66, 0x10u, 0);
  LONG idleReq = (pulse >= 0) ? HrFindWriteLo(Req, PMU_GPU_BIT, PMU_GPU_BIT, (ULONG)pulse) : -1;
  LONG off = (idleReq >= 0) ? HrFindWriteLo(Pwr, PMU_GPU_BIT, PMU_GPU_BIT, (ULONG)idleReq) : -1;
  LONG on = (off >= 0) ? HrFindWriteLo(Pwr, 0u, PMU_GPU_BIT, (ULONG)off + 1u) : -1;
  LONG release = (idleReq >= 0) ? HrFindWriteLo(Req, 0u, PMU_GPU_BIT, (ULONG)idleReq + 1u) : -1;
  LONG coh = (on >= 0) ? kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_COHERENCY_PROTOCOL, 0, (ULONG)on) : -1;
  LONG l2on = (on >= 0) ? kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_L2_PWRON, 1u, (ULONG)on) : -1;
  LONG soft = (on >= 0) ? HrFindWriteLo(GPU_MMIO_PHYS + GPU_CMD, GPU_SOFT_RESET, 0xFFFFFFFFu, (ULONG)on) : -1;
  LONG anyPwr = kshim_mmio_find_write(Pwr, 0, 0);
  LONG autoBoot = HrFindWriteLo(GPU_MMIO_PHYS + MCU_CONTROL, MCU_CONTROL_AUTO, 0xFFFFFFFFu, 0);

  KCHECK(st == STATUS_SUCCESS && Eng->Tdr.HardReset == 1 && g_HrPulses == 1 && Eng->Tdr.Failed,
    "ResetFromTimeout on the board's wedge (MCU stuck enabled, soft reset never completes): status 0x%08lx, hard reset %lu "
    "(want 1), SRST_GPU pulses %lu (want exactly 1), Tdr.Failed %u (want 1: no firmware on the host)",
    st, Eng->Tdr.HardReset, g_HrPulses, Eng->Tdr.Failed);
  KCHECK(g_HrOffAccess == 0, "no GPU register read or write while the GPU power domain is off: %lu access(es)", g_HrOffAccess);
  KCHECK(KmdLogFind(mark, "mmu=00ff0000 MASK") != NULL && KmdLogFind(mark, "; mmu pagefault-as 0x0000 done-as 0x00ff") != NULL,
    "the dump decodes MMU RAWSTAT 00ff0000 (board reading) as {MMU RAWSTAT, low 16 bits page fault per AS, expected 0x0000}, "
    "{MMU RAWSTAT, high 16 bits AS command done per AS, expected 0x00ff}, not as a bus error");
  if (!PortStuck) {
    KCHECK(pulse >= 0 && idleReq > pulse && off > idleReq && on > off && release > on && soft > on && coh > on && l2on > coh,
      "after the pulse: bus idle request #%ld -> power off #%ld -> power on #%ld -> idle release #%ld, then soft reset #%ld, "
      "COHERENCY_PROTOCOL #%ld before L2_PWRON #%ld (pulse #%ld)", idleReq, off, on, release, soft, coh, l2on, pulse);
    KCHECK(KmdLogFind(mark, "reset: hard reset: GPU power domain cycled (bus idle granted") != NULL &&
           KmdLogLine(mark, "hard reset: GPU power domain cycled") < KmdLogLine(mark, "reset: firmware reload failed") &&
           !Dev->Mmu.As0Enabled && Dev->HwState == RK3588GPU_HW_FW_LOADED && Dev->HardCycled,
      "the firmware reload (step 6) runs only after the cycle: HwState %s (want FW_LOADED), As0Enabled %u (want 0: AS0 re-enabled "
      "by the reload), HardCycled %u (want 1 until the next FW_START)", GpuStateName(Dev->HwState), Dev->Mmu.As0Enabled, Dev->HardCycled);
  } else {
    KCHECK(idleReq > pulse && release > idleReq && anyPwr < 0 && autoBoot < 0 && Dev->HwState == RK3588GPU_HW_BROKEN,
      "GPU bus idle not granted after the pulse: request #%ld withdrawn #%ld, power gate writes #%ld (want none), "
      "MCU_CONTROL = AUTO #%ld (want none), HwState %s (want BROKEN)", idleReq, release, anyPwr, autoBoot,
      GpuStateName(Dev->HwState));
    KCHECK(KmdLogFind(mark, "{PMU 0x118 BUS_IDLE_ACK0 bit0 (GPU), expected 1 / actual 0}") != NULL &&
           KmdLogFind(mark, "reset: firmware reload failed") == NULL &&
           HrGpuGet(MCU_STATUS) == MCU_STATUS_DISABLED && HrGpuGet(GPU_STATUS) == 0u,
      "the refusal is logged as {object, field, expected / actual}, step 6 is skipped and the GPU core is left stopped "
      "(MCU_STATUS %lu, GPU_STATUS %08lx) for the next start", HrGpuGet(MCU_STATUS), HrGpuGet(GPU_STATUS));
  }

  st = RkgDxgkRestartFromTimeout(Dev);
  KCHECK(st == STATUS_SUCCESS && Eng->State == RKGPU_ENGINE_LOST && HwGateFree(Eng),
    "RestartFromTimeout: status 0x%08lx, State %ld (want LOST %u), HwGate free", st, Eng->State, RKGPU_ENGINE_LOST);
  HrRigDown(Dev);
  KmdCaseEnd();
}

// 测试开关 TdrSoftResetFail（只供测试的软复位失败注入）：软复位本身成功，注入把结论判为超时，走已有的 CRU 硬复位与
// 电源域一段；开关关时同一个"软复位会成功"的现场不脉冲、不断电。现场用 HrRigUp 摆出，再把 g_HrWedged 清掉（这个现场
// 的软复位按模型会完成）；⑥ 的重载在主机上以 STATUS_INVALID_DEVICE_STATE 失败，这里只看④ 走没走。
static VOID TestTdrSoftResetFailInjection(BOOLEAN Armed)
{
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  ULONG       mark;
  NTSTATUS    st;

  KmdCaseBegin(Armed ? "tdr-softreset-fail-injected" : "tdr-softreset-fail-off");
  Dev = HrRigUp(TRUE, FALSE, RK3588GPU_HW_FW_RUNNING);
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  g_HrWedged = FALSE;                                // 软复位、L2 与停 MCU 都按模型成功：注入只在结论上做手脚
  Dev->TdrSoftResetFail = Armed ? 1u : 0u;
  kshim_mmio_trace_clear();
  mark = KmdLogMark();
  st = RkgDxgkResetFromTimeout(Dev);

  const ULONG64 Soft66 = CRU_PHYS + CRU_SOFTRST_CON66, Req = PMU1_PHYS + PMU_BUS_IDLE_SFTCON0, Pwr = PMU1_PHYS + PMU_PWR_GATE_SFTCON0;
  LONG pulse = kshim_mmio_find_write(Soft66, 0x10u, 0);
  LONG idleReq = (pulse >= 0) ? HrFindWriteLo(Req, PMU_GPU_BIT, PMU_GPU_BIT, (ULONG)pulse) : -1;
  LONG off = (idleReq >= 0) ? HrFindWriteLo(Pwr, PMU_GPU_BIT, PMU_GPU_BIT, (ULONG)idleReq) : -1;
  LONG on = (off >= 0) ? HrFindWriteLo(Pwr, 0u, PMU_GPU_BIT, (ULONG)off + 1u) : -1;
  LONG coh = (on >= 0) ? kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_COHERENCY_PROTOCOL, 0, (ULONG)on) : -1;
  LONG l2on = (on >= 0) ? kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_L2_PWRON, 1u, (ULONG)on) : -1;
  LONG soft = (on >= 0) ? HrFindWriteLo(GPU_MMIO_PHYS + GPU_CMD, GPU_SOFT_RESET, 0xFFFFFFFFu, (ULONG)on) : -1;
  LONG anyPwr = kshim_mmio_find_write(Pwr, 0, 0);
  LONG autoBoot = HrFindWriteLo(GPU_MMIO_PHYS + MCU_CONTROL, MCU_CONTROL_AUTO, 0xFFFFFFFFu, 0);

  if (Armed) {
    KCHECK(st == STATUS_SUCCESS && Eng->Tdr.HardReset == 1 && g_HrPulses == 1 && Eng->Tdr.Failed &&
           KmdLogFind(mark, "reset: fault injection TdrSoftResetFail 1") != NULL &&
           KmdLogFind(mark, "the soft reset completed, reported as timed out on purpose") != NULL,
      "ResetFromTimeout with TdrSoftResetFail 1: status 0x%08lx, hard reset %lu (want 1), SRST_GPU pulses %lu (want exactly 1), "
      "Tdr.Failed %u (want 1: no firmware on the host), injection line %s",
      st, Eng->Tdr.HardReset, g_HrPulses, Eng->Tdr.Failed,
      KmdLogFind(mark, "reset: fault injection TdrSoftResetFail 1") ? "written" : "missing");
    KCHECK(pulse >= 0 && idleReq > pulse && off > idleReq && on > off && soft > on && coh > on && l2on > coh,
      "after the injected timeout: pulse #%ld -> bus idle request #%ld -> power off #%ld -> power on #%ld, then soft reset #%ld, "
      "COHERENCY_PROTOCOL #%ld before L2_PWRON #%ld", pulse, idleReq, off, on, soft, coh, l2on);
    KCHECK(Dev->HardCycled && !Dev->Mmu.As0Enabled && Dev->HwState == RK3588GPU_HW_FW_LOADED,
      "the power-domain cycle ran before the firmware reload: HardCycled %u (want 1), As0Enabled %u (want 0), HwState %s (want "
      "FW_LOADED)", Dev->HardCycled, Dev->Mmu.As0Enabled, GpuStateName(Dev->HwState));
  } else {
    KCHECK(st == STATUS_SUCCESS && Eng->Tdr.HardReset == 0 && g_HrPulses == 0 && Eng->Tdr.Failed &&
           KmdLogFind(mark, "fault injection TdrSoftResetFail") == NULL,
      "ResetFromTimeout with TdrSoftResetFail 0: status 0x%08lx, hard reset %lu (want 0), SRST_GPU pulses %lu (want 0), "
      "Tdr.Failed %u (want 1: no firmware on the host), injection line %s (want none)", st, Eng->Tdr.HardReset, g_HrPulses,
      Eng->Tdr.Failed, KmdLogFind(mark, "fault injection TdrSoftResetFail") ? "written" : "not written");
    KCHECK(anyPwr < 0 && autoBoot < 0 && Dev->HwState == RK3588GPU_HW_FW_LOADED,
      "switch off: no power-gate write #%ld, MCU_CONTROL = AUTO #%ld (want none), HwState %s (want FW_LOADED; the soft reset "
      "success alone does not pulse the reset line)", anyPwr, autoBoot, GpuStateName(Dev->HwState));
  }

  st = RkgDxgkRestartFromTimeout(Dev);
  KCHECK(st == STATUS_SUCCESS && Eng->State == RKGPU_ENGINE_LOST && HwGateFree(Eng),
    "RestartFromTimeout: status 0x%08lx, State %ld (want LOST %u), HwGate free", st, Eng->State, RKGPU_ENGINE_LOST);
  HrRigDown(Dev);
  KmdCaseEnd();
}

// 注入的范围：只对整卡 TDR 生效（ResetFromTimeout 在调 RkgResetSteps 之前置 Tdr.Active）。硬件调度的引擎自复位
// （ResetHwEngine）也传 HardRetry = TRUE，但它不置 Tdr.Active：同一个现场直接调 RkgResetSteps 时软复位成功，不注入、
// 不脉冲复位线、不断电源域。
static VOID TestTdrSoftResetFailNotTdr(VOID)
{
  KmdCaseBegin("tdr-softreset-fail-not-tdr");
  PGPU_DEVICE Dev = HrRigUp(TRUE, FALSE, RK3588GPU_HW_FW_RUNNING);
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG       mark;
  ULONG       stage = 0;
  ULONG       hard = 0;
  BOOLEAN     failed = FALSE;
  BOOLEAN     lost;

  EngineReady(Eng);
  g_HrWedged = FALSE;
  Dev->TdrSoftResetFail = 1;                         // 开关开着，但这不是整卡 TDR
  InterlockedExchange(&Eng->Tdr.Active, 0);
  kshim_mmio_trace_clear();
  mark = KmdLogMark();
  lost = RkgResetSteps(Eng, RKGPU_RESET_TDR, FALSE, TRUE, &stage, &hard, &failed);
  const ULONG64 Pwr = PMU1_PHYS + PMU_PWR_GATE_SFTCON0;
  LONG anyPwr = kshim_mmio_find_write(Pwr, 0, 0);
  LONG autoBoot = HrFindWriteLo(GPU_MMIO_PHYS + MCU_CONTROL, MCU_CONTROL_AUTO, 0xFFFFFFFFu, 0);
  KCHECK(lost && failed && hard == 0 && g_HrPulses == 0 && anyPwr < 0 && autoBoot < 0 &&
         KmdLogFind(mark, "fault injection TdrSoftResetFail") == NULL &&
         Dev->HwState == RK3588GPU_HW_FW_LOADED,
    "RkgResetSteps(HardRetry) outside an adapter TDR with TdrSoftResetFail 1: lost %u, failed %u (want both 1: no firmware "
    "on the host), hard reset %lu (want 0), SRST_GPU pulses %lu (want 0), power-gate write #%ld (want none), MCU_CONTROL = "
    "AUTO #%ld (want none), injection line %s (want none), HwState %s (want FW_LOADED)", lost, failed, hard, g_HrPulses, anyPwr,
    autoBoot, KmdLogFind(mark, "fault injection TdrSoftResetFail") ? "written" : "not written", GpuStateName(Dev->HwState));
  HrRigDown(Dev);
  KmdCaseEnd();
}

// 测试开关 TdrSoftResetFail 的第二个值（2）：CSG 挂起确认永远不来（group.c 的 RkgSuspAckDropArmed）。固件已经确认
// （req 与 ack 的 CSG 状态位相同）时把结论当成没确认：不解绑、不收尾，请求到上限（中途抢占的 900000 us）后按 ESCALATE
// 升级成终止——先写 RkgCsgSuspStuckNoteLocked 的现场（停设备时那一类现场），再杀组。那个现场是停设备时抢占
// 刚从包中途恢复的组，本用例用同一笔抢占请求（origin 08）代为摆出。
// 开关为 0（缺省）与 1（只注入 TDR 的软复位失败）时同一个现场照常确认离槽：缺省路径不变，也没有注入行与 stuck 行。
static VOID TestSuspAckDrop(ULONG Switch)
{
  KmdCaseBegin((Switch >= 2u) ? "susp-ack-drop-injected" : Switch != 0 ? "susp-ack-drop-softreset-only" : "susp-ack-drop-off");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  // 与 group.c 的组分配布局一致，由本用例持有组和槽引用（RKG_GX 指向 Storage.TilerOom）。
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_VM     Vm = {0};
  ULONG      Mark;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, FinishHangDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->TdrSoftResetFail = Switch;                    // GpuReadTdrSoftResetFailSwitch 读过参数键之后的样子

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

  // 槽 7 上一次中途抢占的 SUSPEND 已发出，固件确认了（两边都是 SUSPEND；CS 上没有故障、没有在途作业）。
  CsgIn.Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
  CsgOut.Ack = CsgIn.Req;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[7].In = &CsgIn;
  Eng->Slots[7].Out = &CsgOut;
  Eng->Slots[7].Group = G;
  Eng->Slots[7].Susp.Origin = RKG_SUSP_PREEMPT;
  Eng->Slots[7].Susp.SentAt = GpuNow100ns();
  Eng->PreemptWaiting = TRUE;
  Eng->PreemptWaitFenceId = 1;
  Eng->PreemptSuspWaits = 1;
  Dev->LastCompletedFenceId = 5329;
  Dev->LastSubmittedFenceId = 5329;                  // 没有在途提交：升级不扣报，WaitForTdr 为假

  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);

  if (Switch >= 2u) {
    KCHECK(G->State == RKG_GROUP_ACTIVE && G->Slot == 7 && Eng->Slots[7].Susp.Origin == RKG_SUSP_PREEMPT &&
           KmdLogFind(Mark, "sched: fault injection TdrSoftResetFail 2") != NULL &&
           KmdLogFind(Mark, "escalated to terminate") == NULL,
      "TdrSoftResetFail 2 with an acked SUSPEND: still on the slot (state %lu, slot %ld), the request is kept (origin %02lx), "
      "injection line %s, escalation %s (want none at once)", G->State, G->Slot, Eng->Slots[7].Susp.Origin,
      KmdLogFind(Mark, "sched: fault injection TdrSoftResetFail 2") ? "written" : "missing",
      KmdLogFind(Mark, "escalated to terminate") ? "written" : "not written");
    kshim_clock_advance_us(RKG_PREEMPT_ANSWER_LIMIT_US + 1u);
    Mark = KmdLogMark();
    RkgHwGateShared(Eng);
    RkgLockAcquire(&Eng->SchedLock);
    (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && G->Timedout &&
           KmdLogFind(Mark, "suspend request not acked") != NULL &&
           KmdLogFind(Mark, "suspend stuck (group 4105") != NULL,
      "past the limit the dropped ack escalates to TERMINATE: group %lu state %lu, slot %ld, Timedout %u, escalation line %s, "
      "stuck-note line %s", G->Handle, G->State, G->Slot, G->Timedout,
      KmdLogFind(Mark, "suspend request not acked") ? "written" : "missing",
      KmdLogFind(Mark, "suspend stuck (group 4105") ? "written" : "missing");

    // 一次设备启动只丢一次确认（Dev->TdrSoftResetFailUsed）：另一个槽上同一笔已确认的请求照常离槽，没有第二行注入。
    // 循环蓝屏就是每一次抢占都丢确认、系统 60 s 里的 5 次超时恢复被用光造成的。
    {
      struct {
        RKG_GROUP Group;
        RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
        ULONG     TilerOom;
      } Storage2 = {0};
      RKG_GROUP     *G2 = &Storage2.Group;
      RKG_VM         Vm2 = {0};
      CSF_CSG_INPUT  CsgIn2 = {0};
      CSF_CSG_OUTPUT CsgOut2 = {0};

      Vm2.Eng = Eng;
      G2->Eng = Eng;
      G2->Vm = &Vm2;
      G2->Wddm = TRUE;
      G2->Handle = 4106;
      G2->Ref = 2;
      G2->Slot = 6;
      G2->State = RKG_GROUP_ACTIVE;
      InitializeListHead(&G2->HeldList);
      InsertTailList(&Eng->WddmGroups, &G2->WddmLink);
      CsgIn2.Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
      CsgOut2.Ack = CsgIn2.Req;
      Eng->CsgSlotsUsed = 2;
      Eng->Slots[6].In = &CsgIn2;
      Eng->Slots[6].Out = &CsgOut2;
      Eng->Slots[6].Group = G2;
      Eng->Slots[6].Susp.Origin = RKG_SUSP_PREEMPT;
      Eng->Slots[6].Susp.SentAt = GpuNow100ns();
      Mark = KmdLogMark();
      RkgHwGateShared(Eng);
      RkgLockAcquire(&Eng->SchedLock);
      (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
      RkgLockRelease(&Eng->SchedLock);
      RkgHwGateRelease(Eng);
      KCHECK(G2->State == RKG_GROUP_SUSPENDED && G2->Slot < 0 &&
             KmdLogFind(Mark, "sched: group 4106 suspended: CSG 6") != NULL &&
             KmdLogFind(Mark, "fault injection TdrSoftResetFail") == NULL,
        "the next acked SUSPEND of the same device start leaves the slot as before: group 4106 state %lu, slot %ld, "
        "suspended line %s, injection line %s (want none: one drop per device start)",
        G2->State, G2->Slot, KmdLogFind(Mark, "sched: group 4106 suspended: CSG 6") ? "written" : "missing",
        KmdLogFind(Mark, "fault injection TdrSoftResetFail") ? "written" : "not written");
      RemoveEntryList(&G2->WddmLink);
    }
  } else {
    KCHECK(G->State == RKG_GROUP_SUSPENDED && G->Slot < 0 &&
           KmdLogFind(Mark, "sched: group 4105 suspended: CSG 7") != NULL &&
           KmdLogFind(Mark, "fault injection TdrSoftResetFail") == NULL &&
           KmdLogFind(Mark, "suspend stuck") == NULL && KmdLogFind(Mark, "suspend request not acked") == NULL,
      "switch %lu: the same acked SUSPEND leaves the slot as before (state %lu, slot %ld), suspended line %s, injection line "
      "%s (want none), stuck line %s (want none)", Switch, G->State, G->Slot,
      KmdLogFind(Mark, "sched: group 4105 suspended: CSG 7") ? "written" : "missing",
      KmdLogFind(Mark, "fault injection TdrSoftResetFail") ? "written" : "not written",
      KmdLogFind(Mark, "suspend stuck") ? "written" : "not written");
  }
  KCHECK(RkgTdrSoftResetFailArmed(Dev) == ((Switch != 0) ? TRUE : FALSE),
    "the switch also arms the TDR soft-reset failure for value %lu: armed %u (value 1 and 2 arm it, 0 does not)", Switch,
    RkgTdrSoftResetFailArmed(Dev));

  RemoveEntryList(&G->WddmLink);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->TdrSoftResetFail = 0;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 开关 StartLeftoverHardReset 写成 0 时（缺省是 1，维护者 2026-12-07 批准；读法的用例在 test_kmd_reg.c）回到改缺省之前的行为：
// 残留状态软复位超时即 BROKEN，不碰复位线、不发总线空闲请求、不断电源域，'E' 行末尾写明开关为 0。复位线模型设成
// "一脉冲就清"：真有脉冲时核对会通过，借此确认确实没有脉冲。
static VOID TestLeftoverSwitchOff(VOID)
{
  KmdCaseBegin("start-leftover-switch-off");
  PGPU_DEVICE Dev = HrRigUp(TRUE, FALSE, RK3588GPU_HW_ON);
  ULONG ByIrq = 0;
  Dev->StartLeftoverHardReset = 0;                   // GpuReadStartLeftoverSwitch 读到参数键里的 0 之后的样子
  Dev->LeftoverOn = TRUE;
  kshim_mmio_trace_clear();
  ULONG mark = KmdLogMark();
  NTSTATUS rst = GpuGpuReset(Dev, GPU_SOFT_RESET, GPU_TIMEOUT_RESET_MS, TRUE, &ByIrq);
  NTSTATUS st = GpuLeftoverCheckLocked(Dev, rst);
  LONG anyCru = kshim_mmio_find_write(CRU_PHYS + CRU_SOFTRST_CON66, 0, 0);
  LONG idleReq = kshim_mmio_find_write(PMU1_PHYS + PMU_BUS_IDLE_SFTCON0, 0, 0);
  LONG anyPwr = kshim_mmio_find_write(PMU1_PHYS + PMU_PWR_GATE_SFTCON0, 0, 0);

  KCHECK(rst == STATUS_IO_TIMEOUT && st == STATUS_DEVICE_HARDWARE_ERROR && Dev->HwState == RK3588GPU_HW_BROKEN &&
         g_HrPulses == 0 && anyCru < 0 && idleReq < 0 && anyPwr < 0 && !Dev->LeftoverHardReset && !Dev->LeftoverCycled &&
         !Dev->LeftoverRecovered,
    "switch 0, soft reset timed out (0x%08lx): status 0x%08lx (want 0xc0000483), HwState %s (want BROKEN), SRST_GPU pulses %lu "
    "and CRU writes #%ld (want none), bus idle request #%ld and power gate writes #%ld (want none)", rst, st,
    GpuStateName(Dev->HwState), g_HrPulses, anyCru, idleReq, anyPwr);
  KCHECK(KmdLogFind(mark, "start device: leftover GPU state not cleared: MCU_NOT_DISABLED, soft reset timed out (MCU_STATUS 1, "
                          "GPU_STATUS 00000001): no hard reset and no power-off, reboot required (StartLeftoverHardReset 0: "
                          "the hard reset at start is switched off)") != NULL &&
         KmdLogFind(mark, "pulsing a CRU SRST_GPU") == NULL,
    "the refusal names the switch: {StartLeftoverHardReset, expected 1 for a hard reset / actual 0}");
  HrRigDown(Dev);
  KmdCaseEnd();
}

// 开关 StartLeftoverHardReset 为 1 时：StartDevice 遇到上一个适配器上下文留下的 MCU 停不下、软复位超时
// （开发板实测装包三次的现场）：补一次 CRU 硬复位，一次为限，再决定是否进 BROKEN。PulseClears 为真时复位线清掉了挂死：
// 核对通过，电源域循环一次，回成功；为假时复位之后仍停不下：只脉冲一次，不断电，进 BROKEN。调用点照 device.c 的
// GpuHwUpLocked：上电、停 MCU 之后的软复位超时，交 GpuLeftoverCheckLocked。
static VOID TestLeftoverHardReset(BOOLEAN PulseClears)
{
  KmdCaseBegin(PulseClears ? "start-leftover-hard-reset" : "start-leftover-hard-reset-fails");
  PGPU_DEVICE Dev = HrRigUp(PulseClears, FALSE, RK3588GPU_HW_ON);
  ULONG ByIrq = 0;
  Dev->StartLeftoverHardReset = 1;                   // GpuReadStartLeftoverSwitch 读到参数键里的 1 之后的样子
  Dev->LeftoverOn = TRUE;
  kshim_mmio_trace_clear();
  ULONG mark = KmdLogMark();
  NTSTATUS rst = GpuGpuReset(Dev, GPU_SOFT_RESET, GPU_TIMEOUT_RESET_MS, TRUE, &ByIrq);
  NTSTATUS st = GpuLeftoverCheckLocked(Dev, rst);
  LONG pulse = kshim_mmio_find_write(CRU_PHYS + CRU_SOFTRST_CON66, 0x10u, 0);
  LONG off = HrFindWriteLo(PMU1_PHYS + PMU_PWR_GATE_SFTCON0, PMU_GPU_BIT, PMU_GPU_BIT, 0);

  KCHECK(rst == STATUS_IO_TIMEOUT && g_HrPulses == 1 && Dev->LeftoverHardReset &&
         KmdLogFind(mark, "start device: leftover GPU state not cleared: MCU_NOT_DISABLED, soft reset timed out (MCU_STATUS 1, "
                          "GPU_STATUS 00000001): pulsing a CRU SRST_GPU hard reset and retrying once") != NULL,
    "the leftover soft reset times out (0x%08lx): one CRU hard reset is tried (pulses %lu, want 1; LeftoverHardReset %u)",
    rst, g_HrPulses, Dev->LeftoverHardReset);
  KCHECK(g_HrOffAccess == 0, "no GPU register read or write while the GPU power domain is off: %lu access(es)", g_HrOffAccess);
  if (PulseClears) {
    KCHECK(st == STATUS_SUCCESS && Dev->LeftoverRecovered && Dev->LeftoverCycled && Dev->HwState == RK3588GPU_HW_ON &&
           Dev->HwOn && off > pulse && HrGpuGet(GPU_L2_READY) == 1u &&
           KmdLogFind(mark, "start device: leftover GPU state cleared: CLEAN after the CRU hard reset and the soft reset") != NULL,
      "after the pulse the check passes and the power domain is cycled: status 0x%08lx, Recovered %u Cycled %u, HwState %s "
      "(want ON), power off #%ld after pulse #%ld, L2_READY %lu", st, Dev->LeftoverRecovered, Dev->LeftoverCycled,
      GpuStateName(Dev->HwState), off, pulse, HrGpuGet(GPU_L2_READY));
  } else {
    KCHECK(st == STATUS_DEVICE_HARDWARE_ERROR && Dev->HwState == RK3588GPU_HW_BROKEN && !Dev->LeftoverRecovered && off < 0 &&
           KmdLogFind(mark, "start device: leftover GPU state not cleared after one CRU hard reset: MCU_NOT_DISABLED") != NULL,
      "the pulse does not clear the wedge: status 0x%08lx (want 0xc0000483), HwState %s (want BROKEN), power off #%ld (want "
      "none), one retry only", st, GpuStateName(Dev->HwState), off);
  }
  HrRigDown(Dev);
  KmdCaseEnd();
}

// ---- 10. GPU 电源域断电/上电那一刻两组 vop_mmu 的读数（诊断：hw.c 的 GpuPowerSeqOff /
//      GpuPowerSeqOn → vopmmu.c 的 RkgVopMmuNoteGpuPower，交回记录的版本 2，固件启动失败时的 RkgVopMmuLogPowerOrder） -----
// 开发板实测（DSP-MPO-YUV:caps-rgb 重启 GPU 设备）：停机 6420.9005 s 断 GPU 电源域，6421.3201 s 显示交回
//   才排空组 0 的那笔写缺页（交回前 STATUS 0x32b、IOVA 0、mask 0x0），下一次固件启动起不来。交回记录分不出"断电时组 0 是否
//   带着页错误"，诊断补的就是这一项。电源序列用上一节的 PMU/CRU 模型；vop_mmu 窗口只用数组，按板上读数摆两组 STATUS
//   （组 0 0x32b、PAGE_FAULT_ADDR 0，组 1 0x19），写一笔就记一笔（诊断只读，断电/上电路径上写数必须为 0）。
#define VS_VOP_PAGE    0xFDD97000ull                     // 登记 vop_mmu 窗口所在的那一页（窗口本身 0xFDD97E00/0x200）
#define VS_VOP(g, off) (RKG_VOPMMU_WIN_PHYS + (ULONG64)(g) * RKG_VOPMMU_GROUP_STRIDE + (off))
#define VS_ST_BOARD0   0x0000032Bu                       // 交回前组 0：分页开、页错误进行中、idle、写、bus id 0x0c
#define VS_ST_BOARD1   0x00000019u                       // 交回前组 1：分页开、idle、重放缓冲空
#define VS_TXT_BOARD0  "grp0 0x0000032b (paging 1, idle 1, replay empty 0, fault write 0x00000000 bus 0x0c)"
#define VS_TXT_BOARD1  "grp1 0x00000019 (paging 1, idle 1, replay empty 1, no fault)"
static ULONG g_VsVopWrites;

static BOOLEAN VsVopWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Pa);
  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  g_VsVopWrites++;
  return TRUE;
}

// 轨迹里第一次访问 [Lo, Hi) 的序号（Write 为 2 时读写都算，0 只算读、1 只算写）；没有时回 -1
static LONG VsFindAccess(ULONG64 Lo, ULONG64 Hi, ULONG Write)
{
  ULONG n = kshim_mmio_trace_count();
  for (ULONG i = 0; i < n; i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e->Pa >= Lo && e->Pa < Hi && (Write == 2u || (ULONG)e->Write == Write)) return (LONG)i;
  }
  return -1;
}

static VOID TestVopMmuGpuPowerSnapshot(VOID)
{
  KmdCaseBegin("vopmmu-gpu-power-snapshot");
  PGPU_DEVICE Dev = HrRigUp(TRUE, FALSE, RK3588GPU_HW_ON);
  RKG_VOPMMU_SNAP Off;
  RKG_VOPMMU_HANDBACK Hb, Back, Board;
  RKG_VID_MMU_RUN Run;
  RKG_VOPMMU_STOP_RUN Sr;
  UCHAR Store[RKG_VOPMMU_HANDBACK_BYTES];
  const ULONG64 Gate = PMU1_PHYS + PMU_PWR_GATE_SFTCON0, Req = PMU1_PHYS + PMU_BUS_IDLE_SFTCON0;

  g_VsVopWrites = 0;
  (VOID)kshim_mmio_add("vopmmu", VS_VOP_PAGE, 0x1000, NULL, VsVopWrite, NULL);
  kshim_mmio_poke32(VS_VOP(0, RKG_VOPMMU_REG_STATUS), VS_ST_BOARD0);
  kshim_mmio_poke32(VS_VOP(0, RKG_VID_MMU_PAGE_FAULT), 0u);
  kshim_mmio_poke32(VS_VOP(1, RKG_VOPMMU_REG_STATUS), VS_ST_BOARD1);
  RkgVopMmuSetWindow(NULL);                          // 固定地址自映射（_CRS 没有这一块时的做法），落在上面那一页里
  RkgVopMmuCreate();

  // ① 接管探测之前（VOP2 可能没被固件上电）：断电与上电都不碰 vop_mmu 窗口，只写"没有读"
  kshim_mmio_trace_clear();
  ULONG mark = KmdLogMark();
  NTSTATUS st = GpuPowerSeqOff(Dev);
  LONG acc = VsFindAccess(VS_VOP_PAGE, VS_VOP_PAGE + 0x1000, 2u);
  RkgVopMmuGpuOffGet(&Off);
  KCHECK(st == STATUS_SUCCESS && acc < 0 && Off.Have == 1u && Off.Mapped == 0u &&
         KmdLogFind(mark, "vopmmu: at the GPU power-off: not read (no vop_mmu window mapped, or the display had not taken "
                          "VOP2 over)") != NULL,
    "before the takeover probe the power-off reads no vop_mmu register: status 0x%08lx, first vop_mmu access #%ld (want none), "
    "snapshot Have %u Mapped %u (want 1, 0)", st, acc, Off.Have, Off.Mapped);
  st = GpuPowerSeqOn(Dev);
  acc = VsFindAccess(VS_VOP_PAGE, VS_VOP_PAGE + 0x1000, 2u);
  KCHECK(st == STATUS_SUCCESS && acc < 0 && KmdLogFind(mark, "vopmmu: at the GPU power-on: not read") != NULL,
    "before the takeover probe the power-on reads no vop_mmu register either: status 0x%08lx, access #%ld", st, acc);

  // ② 接管探测之后：断电写之前读两组（板上那一刻的组 0 带着写缺页），一笔不写；序列本身不变（读 → 空闲请求 → 断电）
  RkgVopMmuProbe('I', "takeover", 0u, NULL);
  kshim_mmio_trace_clear();
  mark = KmdLogMark();
  st = GpuPowerSeqOff(Dev);
  LONG rd0 = VsFindAccess(VS_VOP(0, RKG_VOPMMU_REG_STATUS), VS_VOP(0, RKG_VOPMMU_REG_STATUS) + 4u, 0u);
  LONG rdFault = VsFindAccess(VS_VOP(0, RKG_VID_MMU_PAGE_FAULT), VS_VOP(0, RKG_VID_MMU_PAGE_FAULT) + 4u, 0u);
  LONG idleReq = HrFindWriteLo(Req, PMU_GPU_BIT, PMU_GPU_BIT, 0);
  LONG off = HrFindWriteLo(Gate, PMU_GPU_BIT, PMU_GPU_BIT, 0);
  RkgVopMmuGpuOffGet(&Off);
  KCHECK(st == STATUS_SUCCESS && rd0 >= 0 && rdFault > rd0 && idleReq > rdFault && off > idleReq && g_VsVopWrites == 0 &&
         VsFindAccess(VS_VOP_PAGE, VS_VOP_PAGE + 0x1000, 1u) < 0,
    "the power-off reads grp0 STATUS #%ld and PAGE_FAULT_ADDR #%ld before the bus idle request #%ld and the power gate #%ld, "
    "and writes no vop_mmu register (%lu write(s))", rd0, rdFault, idleReq, off, g_VsVopWrites);
  KCHECK(Off.Have == 1u && Off.Mapped == 1u && Off.Status[0] == VS_ST_BOARD0 && Off.Status[1] == VS_ST_BOARD1 &&
         Off.FaultIova[0] == 0u && Off.FaultIova[1] == 0u,
    "snapshot at the power-off: Have %u Mapped %u, grp0 0x%08lx iova 0x%08lx, grp1 0x%08lx (want 1, 1, 0x32b, 0, 0x19)",
    Off.Have, Off.Mapped, (ULONG)Off.Status[0], (ULONG)Off.FaultIova[0], (ULONG)Off.Status[1]);
  KCHECK(KmdLogFind(mark, "vopmmu: at the GPU power-off (domain still on, before the power gate): " VS_TXT_BOARD0 ", "
                          VS_TXT_BOARD1 "; fault mask 0x1: a group holds a faulted access while the GPU power domain is "
                          "cut") != NULL,
    "the power-off line decodes 0x32b as {paging 1, idle 1, replay empty 0, fault write at iova 0 by bus 0x0c} and names the cut");

  // ③ GPU 还断着时交回：交回记录带上断电那一刻的读数（排空不在这里演：两组摆成分页已关，计划是 ALREADY_OFF）
  kshim_mmio_poke32(VS_VOP(0, RKG_VOPMMU_REG_STATUS), 0x00000338u);
  kshim_mmio_poke32(VS_VOP(1, RKG_VOPMMU_REG_STATUS), 0x00000018u);
  uint32_t res = RkgVopMmuStop(1u, &Run, &Sr);
  RkgVopMmuHandbackGet(&Hb);
  KCHECK(res == 0u && Sr.Plan.Outcome == RKG_VOPMMU_STOP_ALREADY_OFF && Hb.Have == 1u &&
         Hb.Version == RKG_VOPMMU_HANDBACK_VERSION && Hb.Status[0] == 0x338u && Hb.Status[1] == 0x18u &&
         Hb.GpuOff.Have == 1u && Hb.GpuOff.Mapped == 1u && Hb.GpuOff.Status[0] == VS_ST_BOARD0 &&
         Hb.GpuOff.Status[1] == VS_ST_BOARD1,
    "a handback while the GPU is still cut keeps the power-off reading: stop %u outcome %u, record version %lu, at the "
    "handback 0x%08lx/0x%08lx, at the cut Have %u grp0 0x%08lx grp1 0x%08lx", res, Sr.Plan.Outcome, (ULONG)Hb.Version,
    (ULONG)Hb.Status[0], (ULONG)Hb.Status[1], Hb.GpuOff.Have, (ULONG)Hb.GpuOff.Status[0], (ULONG)Hb.GpuOff.Status[1]);

  // ④ 版本 2 打包、解包逐项相同（64 字节）；升级驱动之前写进易失子键的版本 1（40 字节）照样读得回，断电读数全 0
  memset(Store, 0, sizeof(Store));
  uint32_t n = RkgVopMmuCalcHandbackPack(&Hb, Store, sizeof(Store));
  memset(&Back, 0xA5, sizeof(Back));
  uint32_t ok = RkgVopMmuCalcHandbackUnpack(Store, n, &Back);
  KCHECK(n == 64u && ok == 1u && Back.Version == 2u && Back.Status[0] == 0x338u && Back.GpuOff.Have == 1u &&
         Back.GpuOff.Mapped == 1u && Back.GpuOff.Status[0] == VS_ST_BOARD0 && Back.GpuOff.Status[1] == VS_ST_BOARD1 &&
         Back.GpuOff.FaultIova[0] == 0u && Back.GpuOff.FaultIova[1] == 0u,
    "record version 2: %lu byte(s) (want 64), unpack %lu, version %lu, at the cut Have %u grp0 0x%08lx", n, ok,
    (ULONG)Back.Version, Back.GpuOff.Have, (ULONG)Back.GpuOff.Status[0]);
  Store[4] = 1u;                                     // 版本 1、长度 40：升级之前那一版驱动写的样子
  Store[8] = 40u;
  memset(&Back, 0xA5, sizeof(Back));
  ok = RkgVopMmuCalcHandbackUnpack(Store, 40u, &Back);
  KCHECK(ok == 1u && Back.Version == 1u && Back.Have == 1u && Back.Status[0] == 0x338u && Back.GpuOff.Have == 0u &&
         Back.GpuOff.Mapped == 0u && Back.GpuOff.Status[0] == 0u,
    "a version 1 record of 40 bytes still reads back (unpack %lu, version %lu) with no power-off reading (Have %u)", ok,
    (ULONG)Back.Version, Back.GpuOff.Have);
  Store[4] = 2u;
  Store[8] = 64u;
  KCHECK(RkgVopMmuCalcHandbackWhy(Store, 40u) == RKG_VOPMMU_HB_WHY_SHORT &&
         RkgVopMmuCalcHandbackWhy(Store, 64u) == RKG_VOPMMU_HB_WHY_OK,
    "a version 2 header on a 40-byte value is too short; 64 bytes are a complete record");

  // ⑤ 固件启动失败时的三行，摆板上那一次：交回前 0x32b/0x19、IOVA 0、mask 0x0，断电那一刻同一读数
  Board = Hb;
  Board.ResetMask = 0u;
  Board.Status[0] = VS_ST_BOARD0;
  Board.Status[1] = VS_ST_BOARD1;
  Board.FaultGroup = 0u;
  Board.FaultIova = 0ull;
  mark = KmdLogMark();
  RkgVopMmuLogPowerOrder(&Board, "read back from the device key");
  KCHECK(KmdLogFind(mark, "fw: vop_mmu power order 1/3: last handback (read back from the device key, record version 2, "
                          "force reset mask 0x0): " VS_TXT_BOARD0 ", " VS_TXT_BOARD1) != NULL,
    "line 1/3 tells the iova 0 of the link line apart: grp0 has the page fault bit, a write at iova 0 by bus 0x0c");
  KCHECK(KmdLogFind(mark, "fw: vop_mmu power order 2/3: GPU power domain before that handback: cut, at the cut "
                          VS_TXT_BOARD0 ", " VS_TXT_BOARD1 "; fault mask 0x1: a group held a faulted access across "
                          "the cut") != NULL,
    "line 2/3 says the GPU domain was cut while grp0 held the faulted write");
  KCHECK(KmdLogFind(mark, "fw: vop_mmu power order 3/3: now grp0 0x00000338 (paging 0, idle 1, replay empty 1, no fault), "
                          "grp1 0x00000018 (paging 0, idle 1, replay empty 1, no fault); last GPU power-off in this image: "
                          VS_TXT_BOARD0) != NULL,
    "line 3/3 decodes the live reading and the last power-off of this image");

  // ⑥ 上电之后（例如 BROKEN 时 StartDevice 失败的撤销）再交回：记录不带断电读数，第二行写"开着"
  mark = KmdLogMark();
  st = GpuPowerSeqOn(Dev);
  KCHECK(st == STATUS_SUCCESS && KmdLogFind(mark, "vopmmu: at the GPU power-on (bus idle released): grp0 0x00000338 (paging 0, "
                                                  "idle 1, replay empty 1, no fault), grp1 0x00000018") != NULL,
    "the power-on line reads both groups after P4: status 0x%08lx", st);
  res = RkgVopMmuStop(1u, &Run, &Sr);
  RkgVopMmuHandbackGet(&Hb);
  mark = KmdLogMark();
  RkgVopMmuLogPowerOrder(&Hb, "recorded in this adapter image");
  KCHECK(res == 0u && Hb.Have == 1u && Hb.GpuOff.Have == 0u &&
         KmdLogFind(mark, "fw: vop_mmu power order 2/3: GPU power domain before that handback: on (the driver had not cut it "
                          "between its last power-on and that handback)") != NULL,
    "a handback after the GPU power-on carries no power-off reading (Have %u) and line 2/3 says the domain was on",
    Hb.GpuOff.Have);
  Hb.Version = 1u;
  mark = KmdLogMark();
  RkgVopMmuLogPowerOrder(&Hb, "read back from the device key");
  RkgVopMmuLogPowerOrder(NULL, NULL);
  KCHECK(KmdLogFind(mark, "fw: vop_mmu power order 2/3: GPU power domain before that handback: not recorded (a version 1 "
                          "record has no GPU power-off reading)") != NULL &&
         KmdLogFind(mark, "fw: vop_mmu power order 1/3: no handback record, nothing to decode") != NULL,
    "a version 1 record and no record each say so on their own lines");

  RkgVopMmuDestroy();                                // 解除映射（窗口由 kshim 在用例结束时撤销）
  HrRigDown(Dev);
  KmdCaseEnd();
}

// ---- 11. 整个 GPU（组件 0）运行时电源状态机（gpu_rtpm.c）------------------------------------------------------------
// 核对 GpuRtpm 缺省（0）与模式 2 初始化、200 ms 空闲计时器的布置/取消/到期排工作项、活跃引用与单引擎复位等待对 F1 的拒绝、
// 与整卡复位（Tdr.Active 拒绝 F1 / 推迟 F0、RkgGpuRtpmTdrInF1、复位后 Kick 唤醒回 F0）以及与停止设备（RkgGpuRtpmSuspend、
// RkgGpuRtpmResume、RkgGpuRtpmStopComplete、RkgGpuRtpmFree）的交错。
static DRIVER_OBJECT g_GpuRtpmDrv;
static volatile LONG g_GpuRtpmCompleteCalls;
static UINT          g_GpuRtpmLastComp;

static VOID APIENTRY CALLBACK FakeGpuCompleteFState(IN_CONST_HANDLE hAdapter, UINT ComponentIndex)
{
  UNREFERENCED_PARAMETER(hAdapter);
  g_GpuRtpmLastComp = ComponentIndex;
  InterlockedIncrement(&g_GpuRtpmCompleteCalls);
}

static VOID TestGpuRtpmStateMachine(VOID)
{
  PGPU_DEVICE    Dev;
  PRKG_ENGINE    Eng;
  UNICODE_STRING SvcPath;
  PDRIVER_OBJECT SavedDrv;
  ULONG          Mark;
  NTSTATUS       St;
  static const WCHAR kSvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";

  KmdCaseBegin("gpu-rtpm-state-machine");
  memset(&g_GpuRtpmDrv, 0, sizeof(g_GpuRtpmDrv));
  RtlInitUnicodeString(&SvcPath, kSvcPath);
  GpuLogInit(&g_GpuRtpmDrv, &SvcPath);
  g_GpuRtpmCompleteCalls = 0;
  g_GpuRtpmLastComp = 0xFFFFFFFFu;

  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_GpuRtpmDrv);
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Iface.DxgkCbCompleteFStateTransition = FakeGpuCompleteFState;

  // 1. 缺省状态（注册表无 GpuRtpm）：模式 0，不分配工作项、不布置空闲计时器
  KmdRegEnable(TRUE);
  RkgGpuRtpmSwitchRead(Dev);
  RkgGpuRtpmInit(Dev);
  KCHECK(Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_OFF && Dev->GpuRtpmK.Work == NULL && Dev->GpuRtpm.IdleArmed == 0,
         "default absent GpuRtpm -> mode 0: mode %u, work %p, idleArmed %ld",
         Dev->GpuRtpm.Mode, (PVOID)Dev->GpuRtpmK.Work, Dev->GpuRtpm.IdleArmed);

  // 2. GpuRtpm = 2：初始化分配工作项并布置 200 ms 空闲计时器，组件从 F0 开始
  KmdRegSetDword(KMD_REG_PARAMETERS, L"GpuRtpm", RKG_GPU_RTPM_MODE_DRIVER);
  RkgGpuRtpmSwitchRead(Dev);
  RkgGpuRtpmInit(Dev);
  KCHECK(Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_DRIVER && Dev->GpuRtpm.RawValue == 2u &&
           Dev->GpuRtpmK.Work != NULL && Dev->GpuRtpmK.IdleInited == 1 && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 &&
           Dev->GpuRtpm.IdleArmed == 1 && KeReadStateEvent(&Dev->GpuRtpmK.OnF0) != 0,
         "GpuRtpm=2 init: mode %u, raw %u, work %p, idleInited %ld, cur F%u, idleArmed %ld, onF0 %ld",
         Dev->GpuRtpm.Mode, Dev->GpuRtpm.RawValue, (PVOID)Dev->GpuRtpmK.Work, Dev->GpuRtpmK.IdleInited,
         Dev->GpuRtpm.Cur, Dev->GpuRtpm.IdleArmed, KeReadStateEvent(&Dev->GpuRtpmK.OnF0));

  // 3. 空闲计时器的取消、再布置、到期排工作项，以及 HwResetAwait 期间按忙拒绝 F1
  RkgGpuRtpmIdleCancel(Dev);
  KCHECK(Dev->GpuRtpm.IdleArmed == 0 && Dev->GpuRtpm.WantDown == 0,
         "IdleCancel clears IdleArmed and WantDown: armed %ld, wantDown %ld",
         Dev->GpuRtpm.IdleArmed, Dev->GpuRtpm.WantDown);
  RkgGpuRtpmIdleEdge(Dev);
  KCHECK(Dev->GpuRtpm.IdleArmed == 1, "IdleEdge re-arms idle timer: armed %ld", Dev->GpuRtpm.IdleArmed);
  kshim_clock_advance_us(250000);
  (VOID)kshim_dpc_run_all();
  KCHECK(Dev->GpuRtpm.IdleArmed == 0 && Dev->GpuRtpm.WantDown == 1 && Dev->GpuRtpm.Queued == 1 &&
           kshim_work_pending() == 1,
         "idle timer expiry queues switch work: armed %ld, wantDown %ld, queued %ld, pending %lu",
         Dev->GpuRtpm.IdleArmed, Dev->GpuRtpm.WantDown, Dev->GpuRtpm.Queued, kshim_work_pending());

  RkgGpuRtpmHwResetAwait(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.HwResetWait == 1 && Dev->GpuRtpm.HwResetWaits == 1 &&
           Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_BUSY] == 1u && Dev->GpuRtpm.WantDown == 0 &&
           Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0,
         "HwResetAwait causes F0->F1 to refuse as busy: resetWait %ld, refusedBusy %u, wantDown %ld, cur F%u",
         Dev->GpuRtpm.HwResetWait, Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_BUSY], Dev->GpuRtpm.WantDown,
         Dev->GpuRtpm.Cur);
  RkgGpuRtpmIdleEdge(Dev);
  KCHECK(Dev->GpuRtpm.IdleArmed == 0,
         "IdleEdge does not arm while HwResetWait=1: armed %ld", Dev->GpuRtpm.IdleArmed);
  RkgGpuRtpmHwResetDone(Dev);
  RkgGpuRtpmIdleEdge(Dev);
  KCHECK(Dev->GpuRtpm.HwResetWait == 0 && Dev->GpuRtpm.IdleArmed == 1,
         "HwResetDone allows IdleEdge to arm again: resetWait %ld, armed %ld",
         Dev->GpuRtpm.HwResetWait, Dev->GpuRtpm.IdleArmed);

  // 4. 活跃引用拒绝 F1，释放后重新布置空闲计时器
  St = RkgGpuRtpmHwRef(Dev, "unit test");
  KCHECK(St == STATUS_SUCCESS && Dev->GpuRtpm.Refs == 1 && Dev->GpuRtpm.IdleArmed == 0,
         "HwRef in F0 succeeds and cancels idle timer: st 0x%08lx, refs %ld, armed %ld",
         St, Dev->GpuRtpm.Refs, Dev->GpuRtpm.IdleArmed);
  InterlockedExchange(&Dev->GpuRtpm.WantDown, 1);
  RkgGpuRtpmKick(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_REF] == 1u && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 &&
           Dev->GpuRtpm.WantDown == 0,
         "active ref refuses F0->F1: refusedRef %u, cur F%u, wantDown %ld",
         Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_REF], Dev->GpuRtpm.Cur, Dev->GpuRtpm.WantDown);
  RkgGpuRtpmHwUnref(Dev, "unit test");
  KCHECK(Dev->GpuRtpm.Refs == 0 && Dev->GpuRtpm.IdleArmed == 1,
         "HwUnref clears Refs and re-arms idle timer: refs %ld, armed %ld",
         Dev->GpuRtpm.Refs, Dev->GpuRtpm.IdleArmed);

  // 5. 与整卡复位（TDR）交错：Tdr.Active 拒绝 F1、推迟 F0（保留 WantOn），TdrInF1 不触硬件，复位后 Kick 唤醒回 F0
  RkgGpuRtpmIdleCancel(Dev);
  InterlockedExchange(&Eng->Tdr.Active, 1);
  InterlockedExchange(&Dev->GpuRtpm.WantDown, 1);
  RkgGpuRtpmKick(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_TDR] == 1u && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 &&
           Dev->GpuRtpm.WantDown == 0,
         "Tdr.Active refuses F0->F1: refusedTdr %u, cur F%u, wantDown %ld",
         Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_REFUSE_TDR], Dev->GpuRtpm.Cur, Dev->GpuRtpm.WantDown);

  Dev->GpuRtpm.Cur = RKG_GPU_RTPM_F1;
  InterlockedExchange(&Eng->RtpmOff, 1);
  KeClearEvent(&Dev->GpuRtpmK.OnF0);
  RkgGpuRtpmSubmitInF1(Dev, "kernel-mode submit");
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.ArrivedInF1 == 1u && Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_DEFER_TDR] == 1u &&
           Dev->GpuRtpm.WantOn == 1 && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F1,
         "SubmitInF1 during TDR defers F0 and keeps WantOn: arrived %u, deferTdr %u, wantOn %ld, cur F%u",
         Dev->GpuRtpm.ArrivedInF1, Dev->GpuRtpm.Refused[RKG_GPU_RTPM_ACT_DEFER_TDR], Dev->GpuRtpm.WantOn,
         Dev->GpuRtpm.Cur);

  InterlockedExchange(&Eng->State, RKGPU_ENGINE_SUSPENDED);
  Dev->HwState = RK3588GPU_HW_OFF_KEPT;
  Mark = KmdLogMark();
  RkgGpuRtpmTdrInF1(Dev);
  KCHECK(Dev->GpuRtpm.TdrInF1 == 1 && KmdLogFind(Mark, "adapter reset while component 0 is in F1") != NULL,
         "TdrInF1 records reset on F1 without touching hardware: tdrInF1 %ld", Dev->GpuRtpm.TdrInF1);

  InterlockedExchange(&Eng->Tdr.Active, 0);
  EngineReady(Eng);
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  RkgGpuRtpmKick(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Dev->GpuRtpm.WantOn == 0 && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 && Eng->RtpmOff == 0 &&
           KeReadStateEvent(&Dev->GpuRtpmK.OnF0) != 0,
         "post-TDR Kick executes deferred WantOn back to F0: wantOn %ld, cur F%u, rtpmOff %ld, onF0 %ld",
         Dev->GpuRtpm.WantOn, Dev->GpuRtpm.Cur, Eng->RtpmOff, KeReadStateEvent(&Dev->GpuRtpmK.OnF0));

  // 6. 与停止设备交错：Suspend 取消计时器并同步唤醒 F1、停止中不排新工作项、Resume 重开、StopComplete 补调/丢弃、Free 释放工作项
  RkgGpuRtpmIdleEdge(Dev);
  Mark = KmdLogMark();
  RkgGpuRtpmSuspend(Dev, "stop device");
  KCHECK(Dev->GpuRtpm.Stopping == 1 && Dev->GpuRtpm.IdleArmed == 0 &&
           KmdLogFind(Mark, "stop device: component 0 already in F0 at entry") != NULL,
         "Suspend in F0 stops idle timer and logs already-in-F0: stopping %ld, armed %ld",
         Dev->GpuRtpm.Stopping, Dev->GpuRtpm.IdleArmed);
  RkgGpuRtpmWantOn(Dev, "during stop");
  KCHECK(kshim_work_pending() == 0,
         "WantOn while Stopping=1 does not queue work: pending %lu", kshim_work_pending());

  RkgGpuRtpmResume(Dev);
  KCHECK(Dev->GpuRtpm.Stopping == 0 && Dev->GpuRtpm.IdleArmed == 1,
         "Resume clears Stopping and re-arms idle timer: stopping %ld, armed %ld",
         Dev->GpuRtpm.Stopping, Dev->GpuRtpm.IdleArmed);

  Dev->GpuRtpm.Cur = RKG_GPU_RTPM_F1;
  InterlockedExchange(&Eng->RtpmOff, 1);
  KeClearEvent(&Dev->GpuRtpmK.OnF0);
  Mark = KmdLogMark();
  RkgGpuRtpmSuspend(Dev, "stop device");
  KCHECK(Dev->GpuRtpm.Stopping == 1 && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0 && Eng->RtpmOff == 0 &&
           KeReadStateEvent(&Dev->GpuRtpmK.OnF0) != 0 &&
           KmdLogFind(Mark, "stop device: component 0 was in F1 at entry") != NULL &&
           KmdLogFind(Mark, "woken synchronously before it, now F0") != NULL,
         "Suspend in F1 wakes synchronously to F0: cur F%u, rtpmOff %ld, onF0 %ld",
         Dev->GpuRtpm.Cur, Eng->RtpmOff, KeReadStateEvent(&Dev->GpuRtpmK.OnF0));

  // 停止设备的系统请求补调（STARTED 补调、STOPPED 丢弃）
  Dev->Vid.RtpmPmState = RKG_RTPM_CTL_STARTED;
  InterlockedExchange(&Dev->GpuRtpm.SysPending, 1);
  InterlockedExchange(&Dev->GpuRtpm.SysTarget, RKG_GPU_RTPM_F1);
  RkgGpuRtpmStopComplete(Dev);
  KCHECK(Dev->GpuRtpm.SysPending == 0 && Dev->GpuRtpm.StopCall == 1 && g_GpuRtpmCompleteCalls == 1 &&
           g_GpuRtpmLastComp == 0u,
         "StopComplete under STARTED calls CompleteFStateTransition(0): pending %ld, stopCall %ld, calls %ld, comp %u",
         Dev->GpuRtpm.SysPending, Dev->GpuRtpm.StopCall, g_GpuRtpmCompleteCalls, g_GpuRtpmLastComp);

  Dev->Vid.RtpmPmState = RKG_RTPM_CTL_STOPPED;
  InterlockedExchange(&Dev->GpuRtpm.SysPending, 1);
  RkgGpuRtpmStopComplete(Dev);
  KCHECK(Dev->GpuRtpm.SysPending == 0 && Dev->GpuRtpm.StopDrop == 1 && g_GpuRtpmCompleteCalls == 1,
         "StopComplete under STOPPED drops pending transition without callback: pending %ld, stopDrop %ld, calls %ld",
         Dev->GpuRtpm.SysPending, Dev->GpuRtpm.StopDrop, g_GpuRtpmCompleteCalls);

  RkgGpuRtpmFree(Dev);
  KCHECK(Dev->GpuRtpmK.Work == NULL && Dev->GpuRtpm.Stopping == 1 && Dev->GpuRtpm.IdleArmed == 0,
         "Free releases switch work item: work %p, stopping %ld, armed %ld",
         (PVOID)Dev->GpuRtpmK.Work, Dev->GpuRtpm.Stopping, Dev->GpuRtpm.IdleArmed);

  KmdRegEnable(FALSE);
  RkgSetDriverObject(SavedDrv);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 11. 硬件调度下的页错误上报：运行时队列句柄失效或缺失 ------------------------------------------------------------
// 板上实测（`fresh` 重启 GPU 设备之后的 `fault` 一步注入页错误）：驱动报 HWQUEUE_PAGE_FAULTED，载荷里
// 只带 FaultedHwQueue（没有 FENCE_INVALID、没有 HW_CONTEXT_VALID），dxgmms2 的 VidSchiProcessHwQueuePageFaultedDpc
// 拿它解不出队列对象，经空指针读地址 0x28 蓝屏 0xD1（小转储：句柄
// 0xFFFFA60B1C3DBB60、进度值 1、va 0x111000、PageFaultFlags 0）。FaultedHwQueue 只能填系统在本设备启动之后为这个
// 进程交来的那一个句柄（RkgHwqRtHandleLive）：核不上就降级到组的硬件上下文，再没有就只记日志、不进载荷。
//  - 句柄与进度值都在、但句柄核不上：来源是硬件上下文（FENCE_INVALID + HW_CONTEXT_VALID），载荷里没有那个句柄；
//  - 连硬件上下文都没有：Report = 0，RkgHwqReportPageFaulted 不排队中断（系统不会在那个 DPC 里遇到空对象）；
//  - 句柄核得上：载荷是 FaultedHwQueue + 进度值，标志位没有 FENCE_INVALID（与板上那一轮的差别只在这一位与句柄）。
static VOID TestHwSchFaultUnknownQueueHandle(VOID)
{
  KmdCaseBegin("hwsch-pagefault-unknown-queue-handle");
  PGPU_DEVICE             Dev = SchedDevAdd();
  RKG_HWQ_FAULT_SRC       Src;
  RKG_HWQ_FAULT_PLAN      Plan;
  uint32_t                S = 0u;
  HANDLE                  hRt = (HANDLE)(ULONG_PTR)0xFFFFA60B1C3DBB60ull;   // 转储里载荷填的那个值
  HANDLE                  hProc = (HANDLE)(ULONG_PTR)0x7000;
  const DXGKARGCB_NOTIFY_INTERRUPT_DATA *N;
  ULONG                   Log = KmdLogMark();
  ULONG                   Notify;

  // 1. 表是空的（本设备启动之后系统还没交来任何句柄）：没有句柄能核上，NULL 也不算
  RkgHwqRtForgetAll();
  KCHECK(RkgHwqRtHandleLive(hRt, hProc) == FALSE && RkgHwqRtHandleLive(hRt, NULL) == FALSE &&
         RkgHwqRtHandleLive(NULL, NULL) == FALSE,
    "empty table: no runtime hw queue handle carries a vouch (live %u), and NULL is never live",
    (ULONG)RkgHwqRtHandleLive(hRt, hProc));

  // 2. 句柄与进度值都在，但句柄核不上：降级到组的硬件上下文，绝不把那个句柄填进载荷
  RtlZeroMemory(&Src, sizeof(Src));
  Src.HwSchActive = 1u;
  Src.JobValid = 1u;
  Src.JobProgress = 1ull;
  Src.JobRtHandle = (uint64_t)(ULONG_PTR)hRt;
  Src.JobRtLive = (RkgHwqRtHandleLive(hRt, hProc) != FALSE) ? 1u : 0u;
  Src.HwContext = 0xFFFF8E05A629A470ull;
  (VOID)RkgHwqFaultAttribute(&Src, &Plan, &S);
  KCHECK(S == RKG_HWQ_FAULT_SRC_HWCTX && Plan.FenceInvalid == 1u && Plan.HwContextValid == 1u &&
         Plan.HwContext == 0xFFFF8E05A629A470ull && Plan.RtHandle == 0ull && Plan.Progress == 0ull && Plan.Report == 1u,
    "handle without a vouch: the group's hw context goes out instead (source %u, hw context %p, progress %llu)",
    S, (PVOID)(ULONG_PTR)Plan.HwContext, Plan.Progress);

  // 3. 连硬件上下文都没有：Report = 0（这一条只记日志）
  RtlZeroMemory(&Src, sizeof(Src));
  Src.HwSchActive = 1u;
  Src.JobValid = 1u;
  Src.JobProgress = 1ull;
  Src.JobRtHandle = (uint64_t)(ULONG_PTR)hRt;
  Src.JobRtLive = (RkgHwqRtHandleLive(hRt, hProc) != FALSE) ? 1u : 0u;
  (VOID)RkgHwqFaultAttribute(&Src, &Plan, &S);
  KCHECK(S == RKG_HWQ_FAULT_SRC_NONE && Plan.Report == 0u && Plan.RtHandle == 0ull &&
         Plan.HwContextValid == 0u && Plan.FenceInvalid == 1u,
    "handle without a vouch and no hw context: source %u, Report %u (no payload is sent)", S, Plan.Report);

  // 4. 送出这条 Report = 0 的载荷：不排队中断，写一行原因（系统在那个 DPC 里不会拿到空对象）
  Notify = KmdNotifyCount();
  RkgHwqReportPageFaulted(Dev, &Plan, 0x111000ull, 0u, 0u, hProc);
  KCHECK(KmdNotifyCount() == Notify && KmdDpcQueued() == 0u &&
         KmdLogFind(Log, "not reported: neither the faulting job") != NULL,
    "Report 0 queues no interrupt and no DPC (notifications %lu, dpc %lu); the reason is logged",
    KmdNotifyCount(), KmdDpcQueued());

  // 5. 句柄核得上时载荷就是板上那一轮的形状：FaultedHwQueue 是它，没有 FENCE_INVALID，进度值与故障地址原样带出
  RtlZeroMemory(&Src, sizeof(Src));
  Src.HwSchActive = 1u;
  Src.JobValid = 1u;
  Src.JobProgress = 1ull;
  Src.JobRtHandle = (uint64_t)(ULONG_PTR)hRt;
  Src.JobRtLive = 1u;
  (VOID)RkgHwqFaultAttribute(&Src, &Plan, &S);
  RkgHwqReportPageFaulted(Dev, &Plan, 0x111000ull, 0u, 0u, hProc);
  N = KmdNotifyAt(Notify);
  KCHECK(S == RKG_HWQ_FAULT_SRC_JOB && KmdNotifyCount() == Notify + 1u && N != NULL &&
         N->InterruptType == DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED &&
         N->HwQueuePageFaulted.FaultedHwQueue == hRt &&
         N->HwQueuePageFaulted.FaultedFenceId == 1ull &&
         N->HwQueuePageFaulted.FaultedVirtualAddress == 0x111000ull &&
         N->HwQueuePageFaulted.PageFaultFlags == 0u,
    "a vouched handle is what goes out: type %d, queue %p, progress fence %llu, va %llx, flags 0x%x",
    (N != NULL) ? (int)N->InterruptType : -1,
    (N != NULL) ? (PVOID)N->HwQueuePageFaulted.FaultedHwQueue : NULL,
    (N != NULL) ? N->HwQueuePageFaulted.FaultedFenceId : 0ull,
    (N != NULL) ? N->HwQueuePageFaulted.FaultedVirtualAddress : 0ull,
    (N != NULL) ? (UINT)N->HwQueuePageFaulted.PageFaultFlags : 0u);

  RkgHwqRtForgetAll();
  KCHECK(RkgHwqRtHandleLive(hRt, NULL) == FALSE, "forget all drops the table again (live %u)",
    (ULONG)RkgHwqRtHandleLive(hRt, NULL));
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 槽上还有没应答的 CSG 事件时销毁上下文。开发板实测三次形状相同：组在槽上、它的硬件队列
// 一个个拆掉（每个 CS STOP 都应答），紧接着销毁上下文发 TERMINATE，固件 100 ms 不应答，判死后整个引擎复位、同引擎
// 八个槽上的组全丢。固件在同一个 req 字里还有没应答的请求位（事件位、端点配置）时不做新的状态转换，因此驱动要先把这个
// 槽的事件收走再写状态请求（panthor 在 tick_ctx_apply 之前对每个槽跑一遍 sched_process_csg_irq_locked）。
//  - Mode 0：固件的确认要等 host 收走事件位（真固件的行为）：修好之后组当场离槽、引擎不判死、不排复位。
//  - Mode 1：事件位收走之后固件仍然一次也不确认：收走事件后重发一次仍超时，写带判读的超时行与明细行，排复位、组留槽。
// 开发板实测的输入：槽 5、组 15360、CSG 的 req 有 SYNC_UPDATE 事件位未应答、ack 的状态域 START、第一次等满 100 ms。
// 事件位在 host 落笔时清除、固件只在这一刻确认 TERMINATE、重发的 20 ms 上限，都是建模真固件行为与常量的设想值。
static ULONG g_KillEvSlot = 5;
static ULONG g_KillEvMode;
static ULONG g_KillEvDoorbells;    // 全局门铃寄存器被写的次数
static ULONG g_KillEvStateAcks;    // 固件确认状态转换的次数

static BOOLEAN KillEventDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa == GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    PRKG_ENGINE            Eng = RkgEng(Dev);
    volatile CSF_CSG_INPUT  *In = Eng->Slots[g_KillEvSlot].In;
    volatile CSF_CSG_OUTPUT *Out = Eng->Slots[g_KillEvSlot].Out;

    g_KillEvDoorbells++;
    Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;        // 门铃取走了
    if (g_KillEvMode != 0) {
      return FALSE;                                  // 固件一次也不确认状态转换
    }
    if (((In->Req ^ Out->Ack) & CSF_CSG_EVT_MASK) != 0) {
      return FALSE;                                  // 还有没应答的事件位：固件不做状态转换
    }
    if ((In->Req & CSF_CSG_STATE_MASK) != (Out->Ack & CSF_CSG_STATE_MASK)) {
      Out->Ack = (Out->Ack & ~CSF_CSG_STATE_MASK) | (In->Req & CSF_CSG_STATE_MASK);
      g_KillEvStateAcks++;
    }
  }
  return FALSE;
}

static VOID TestKillPendingCsgEvent (ULONG Mode)
{
  KmdCaseBegin(Mode == 0 ? "kill-with-pending-csg-event" : "kill-with-pending-csg-event-fw-silent");
  PGPU_DEVICE            Dev = SchedDevAdd();
  PRKG_ENGINE            Eng = RkgEng(Dev);
  CSF_GLB_INPUT          GlbIn = {0};
  CSF_GLB_OUTPUT         GlbOut = {0};
  CSF_CSG_INPUT          CsgIn = {0};
  CSF_CSG_OUTPUT         CsgOut = {0};
  CSF_CS_INPUT           CsIn[3] = {{0}};
  CSF_CS_OUTPUT          CsOut[3] = {{0}};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage = {0};
  RKG_GROUP             *G = &Storage.Group;
  RKG_VM                 Vm = {0};
  ULONG                  mark;
  ULONG                  q;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, KillEventDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  g_KillEvSlot = 5;
  g_KillEvMode = Mode;
  g_KillEvDoorbells = 0;
  g_KillEvStateAcks = 0;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 15360;                                 // 开发板实测的组号
  G->Ref = 2;
  G->Slot = 5;
  G->State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G->HeldList);
  G->QueueCount = 3;                                 // 三个硬件队列拆掉之后剩下的三个号
  for (q = 0; q < G->QueueCount; q++) {
    Storage.Queues[q].Group = G;
    Storage.Queues[q].Index = q;
    InitializeListHead(&Storage.Queues[q].Pending);
    InitializeListHead(&Storage.Queues[q].InFlight);
    G->Queues[q] = &Storage.Queues[q];
  }
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  // 现场：CSG 5 上 START 已应答，固件又置了 SYNC_UPDATE 事件位（CS 全部停掉、组没活了），host 还没收走。
  Eng->CsSlotCount = 3;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  CsgIn.Req = CSF_CSG_STATE_START | CSF_CSG_SYNC_UPDATE;
  CsgOut.Ack = CSF_CSG_STATE_START;
  for (q = 0; q < Eng->CsSlotCount; q++) {
    CsIn[q].Req = CSF_CS_STATE_STOP;
    CsOut[q].Ack = CSF_CS_STATE_STOP;
    Eng->Slots[5].CsIn[q] = &CsIn[q];
    Eng->Slots[5].CsOut[q] = &CsOut[q];
  }
  Eng->Slots[5].In = &CsgIn;
  Eng->Slots[5].Out = &CsgOut;
  Eng->Slots[5].Group = G;

  // 与 ddi.c 的 DestroyContext 同一次序：HwGate 共享 + SchedLock 下杀组（原因 = 上下文销毁）
  mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgGroupKillLocked(G, RKG_KILL_DESTROY);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);

  if (Mode == 0) {
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && g_KillEvStateAcks == 1 &&
           ((CsgIn.Req ^ CsgOut.Ack) & CSF_CSG_EVT_MASK) == 0 &&
           ((CsgIn.Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_TERMINATE),
      "pending SYNC_UPDATE on CSG 5, context destroyed: group state %lu, slot %ld (want %d and off the slot), engine "
      "faulted %ld (want 0), firmware state acks %lu (want 1), event acked %u, CSG ack state %u",
      G->State, G->Slot, RKG_GROUP_TERMINATED, Eng->Faulted, g_KillEvStateAcks,
      (ULONG)(((CsgIn.Req ^ CsgOut.Ack) & CSF_CSG_EVT_MASK) == 0), CsgOut.Ack & CSF_CSG_STATE_MASK);
    KCHECK(KmdLogFind(mark, "terminate request timed out") == NULL &&
           KmdLogFind(mark, "terminate request not acked") == NULL &&
           KmdLogFind(mark, "CSG ack timeout") == NULL,
      "the events were acked before the state request: no timeout line, no CSG ack reset (doorbell writes %lu)",
      g_KillEvDoorbells);
  } else {
    // 门铃还没被取走（这个模拟固件从不把 ack 抄成 req，与开发板三次现场的 req==ack 不同）：门铃按翻位信号判，
    // 第一次的 W 行写出判读与现场，重发一次仍超时之后写 E 行，
    // 组留在槽上等复位（内核 BO 不能放：固件可能还在访问那个环与接口页）。
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot == 5 && Eng->Faulted != 0 && Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT &&
           g_KillEvStateAcks == 0 && g_KillEvDoorbells >= 3,
      "firmware silent: group state %lu, slot %ld (want on slot 5), faulted %ld reason %u (want CSG ack timeout), "
      "firmware state acks %lu, doorbell writes %lu (want the first attempt plus one retry)",
      G->State, G->Slot, Eng->Faulted, Eng->FaultReason, g_KillEvStateAcks, g_KillEvDoorbells);
    KCHECK(KmdLogFind(mark, "terminate request not acked in 100 ms (group 15360): doorbell still pending (the firmware "
                            "has not taken the request yet)") != NULL &&
           KmdLogFind(mark, "clearing the slot's events and retrying once (20 ms)") != NULL,
      "the first attempt writes the reading and the verdict before the retry");
    KCHECK(KmdLogFind(mark, "terminate request timed out (group 15360): doorbell still pending (the firmware has not "
                            "taken the request yet), waited ") != NULL &&
           KmdLogFind(mark, "kept in slot until reset") != NULL &&
           KmdLogFind(mark, "terminate ack detail: req ") != NULL &&
           KmdLogFind(mark, "hw on 1 iface ready 1 faulted 0") != NULL,
      "the final line keeps the verdict and the slot note, and the detail line carries req/ack/doorbells/status_state");
  }
  // 用例结束：窗口与门铃由 kshim 在用例末撤销，拆除不再访问硬件（与同文件其余用例同法）。Mode 1 的组按驱动行为还在
  // 槽上（等复位），这里把槽引用与在册链摘掉，免得拆除路径走到用例栈上的组对象。
  Eng->Slots[5].Group = NULL;
  Eng->CsgSlotsUsed = 0;
  G->Slot = -1;
  RemoveEntryList(&G->WddmLink);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 复位②③（RkgSchedPreReset）按槽跳过 CSG 应答超时的槽。开发板实测（切片
// VID-VKV-ENC:cts-encode）：一个槽的 TERMINATE 等满 100 ms、重发 20 ms 都不应答 → 判死（原因 2）；复位前那一步把原因 2 与
// ping 超时、MCU 页错误并成"固件无响应"，八个槽上的组一个都没发 TERMINATE，桌面那几组（4097～4104）一起丢。
// 现在只跳过记了账的槽（Eng->CsgAckTimeoutMask，group.c 的 RkgSchedNoteCsgAckTimeout），其余槽照常发 TERMINATE、按确认收尾。
//  - Mode 0：槽 5 的固件不确认，其余七个槽确认：七个槽上面板（ack 七次），复位前那行只点名 0x20（槽 5）。
//  - Mode 1：八个槽一个也不确认（账上是全部槽，等同"ping 也不应答"）：一次 TERMINATE 都不写，后缀点名 0xff。
//  - Mode 2：原因 2 但账为 0（固件回了坏状态之类，没有可信的按槽账）：同样一次 TERMINATE 都不写、后缀是固件无响应。
//    这一支不经过"按槽跳过"，是"没有账就不发"的保守回退，Mode 1 走不到它。
// 判据取两样：Mode 0 的确认数（七个槽应答就该有七次 ack）与那行后缀（只点名没应答的那个槽）。
static ULONG g_PreResetNoTermMask;                 // 这些槽的固件不确认 TERMINATE
static ULONG g_PreResetAckSlotMask;                // 确认了 TERMINATE 的槽
static ULONG g_PreResetStateAcks;                  // 确认的状态转换次数

static BOOLEAN PreResetDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_ENGINE Eng;
  ULONG       s;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa != GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    return FALSE;
  }
  Eng = RkgEng(Dev);
  Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;          // 门铃取走了
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    volatile CSF_CSG_INPUT  *In = Eng->Slots[s].In;
    volatile CSF_CSG_OUTPUT *Out = Eng->Slots[s].Out;

    if (In == NULL || Out == NULL || Eng->Slots[s].Group == NULL) {
      continue;
    }
    if ((In->Req & CSF_CSG_STATE_MASK) != CSF_CSG_STATE_TERMINATE ||
        (Out->Ack & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_TERMINATE) {
      continue;                                      // 这个槽没有等确认的终止请求
    }
    if ((g_PreResetNoTermMask & (1u << s)) != 0) {
      continue;                                      // 这个槽的固件不确认
    }
    Out->Ack = (Out->Ack & ~CSF_CSG_STATE_MASK) | CSF_CSG_STATE_TERMINATE;
    g_PreResetAckSlotMask |= 1u << s;
    g_PreResetStateAcks++;
  }
  return FALSE;
}

static VOID TestPreResetCsgAckDrop (ULONG Mode)
{
  KmdCaseBegin((Mode == 0) ? "pre-reset-csg-ack-one-slot"
                      : ((Mode == 1) ? "pre-reset-csg-ack-all-slots" : "pre-reset-csg-ack-no-account"));
  PGPU_DEVICE    Dev = SchedDevAdd();
  PRKG_ENGINE    Eng = RkgEng(Dev);
  CSF_GLB_INPUT  GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT  CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  // 与 group.c 的组分配布局一致（RKG_GX 指向 Storage[i].TilerOom）：每组一份，组号与 VM 各用自己的。
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM Vm[RKG_MAX_CSG_SLOTS] = {0};
  ULONG  Mark;
  ULONG  s;
  ULONG  i;
  ULONG  Live = 0;
  ULONG  OnSlot = 0;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, PreResetDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  g_PreResetNoTermMask = (Mode == 0) ? (1u << 5) : ((1u << RKG_MAX_CSG_SLOTS) - 1u);   // Mode 2 不发请求，这一项不参与
  g_PreResetAckSlotMask = 0;
  g_PreResetStateAcks = 0;

  // 八个槽各一组，都在 START 已确认的状态上（板的现场：整卡复位前引擎上是桌面那几组）。
  Eng->CsSlotCount = 0;                              // 本用例不摆 CS 槽：终止只看 CSG 状态域
  Eng->CsgSlotCount = RKG_MAX_CSG_SLOTS;
  Eng->CsgSlotsUsed = (LONG)RKG_MAX_CSG_SLOTS;
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = &Storage[s].Group;

    Vm[s].Eng = Eng;
    G->Eng = Eng;
    G->Vm = &Vm[s];
    G->Wddm = TRUE;
    G->Handle = 4097u + s;                           // 开发板上桌面那几组 4097～4104
    G->Ref = 2;
    G->Slot = (LONG)s;
    G->State = RKG_GROUP_ACTIVE;
    InitializeListHead(&G->HeldList);
    InsertTailList(&Eng->WddmGroups, &G->WddmLink);
    CsgIn[s].Req = CSF_CSG_STATE_START;
    CsgOut[s].Ack = CSF_CSG_STATE_START;
    Eng->Slots[s].In = &CsgIn[s];
    Eng->Slots[s].Out = &CsgOut[s];
    Eng->Slots[s].Group = G;
  }

  // 排复位之前按槽记账（group.c 的 RkgSchedNoteCsgAckTimeout 在杀组路径里做的那一步）：Mode 0 只有槽 5，Mode 1 全部槽，
  // Mode 2 没有账（固件回了坏状态之类）。
  Eng->CsgAckTimeoutMask = (Mode == 0) ? (1u << 5)
                                          : ((Mode == 1) ? ((1u << RKG_MAX_CSG_SLOTS) - 1u) : 0u);
  Mark = KmdLogMark();
  RkgSchedPreReset(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);

  for (s = 0; s < Eng->CsgSlotCount; s++) {
    if (Storage[s].Group.State == RKG_GROUP_DEAD) {
      Live++;
    }
    if (Storage[s].Group.Slot < 0 && Eng->Slots[s].Group == NULL) {
      OnSlot++;
    }
  }
  KCHECK(Live == (ULONG)Eng->CsgSlotCount && OnSlot == (ULONG)Eng->CsgSlotCount && Eng->CsgSlotsUsed == 0,
    "pre-reset leaves every group DEAD and off its slot (DEAD %lu, off slot %lu of %u; CsgSlotsUsed %ld)",
    Live, OnSlot, (ULONG)Eng->CsgSlotCount, Eng->CsgSlotsUsed);
  KCHECK(Eng->CsgAckTimeoutMask == 0,
    "the per-slot account is used up by this reset (CsgAckTimeoutMask 0x%lx, want 0)", Eng->CsgAckTimeoutMask);

  if (Mode == 0) {
    // 七个还在应答的槽各收到一次 TERMINATE 并 ack，后缀只点名没应答的那个槽。
    KCHECK(g_PreResetStateAcks == 7u && g_PreResetAckSlotMask == ((1u << RKG_MAX_CSG_SLOTS) - 1u) - (1u << 5),
      "the firmware that still answers gets a TERMINATE on each of its slots: state acks %lu (want 7), acked slots 0x%02lx "
      "(want every slot but 5)", g_PreResetStateAcks, g_PreResetAckSlotMask);
    KCHECK((CsgIn[5].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START &&
           (CsgOut[5].Ack & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START,
      "the slot whose request timed out gets no TERMINATE at all: req state %u, ack state %u (both want START %u, the "
      "group is left to the reset)",
      CsgIn[5].Req & CSF_CSG_STATE_MASK, CsgOut[5].Ack & CSF_CSG_STATE_MASK, (ULONG)CSF_CSG_STATE_START);
    KCHECK(KmdLogFind(Mark, "sched: pre-reset (reason 2)") != NULL &&
           KmdLogFind(Mark, "(no terminate on CSG mask 0x20: CSG ack timeout, left to the reset)") != NULL &&
           KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
      "the pre-reset line names the one skipped slot and drops the FW-unresponsive suffix (the previous implementation "
      "printed that suffix here)");
    KCHECK(KmdLogFind(Mark, "CSG terminate not acked on slots 05") == NULL,
      "the other slots acked, so no terminal-not-acked line is written");
  } else {
    KCHECK(g_PreResetStateAcks == 0u && g_PreResetAckSlotMask == 0u,
      "no TERMINATE is written (mode %lu: no slot acknowledges or there is no per-slot account): state acks %lu, "
      "acked slots 0x%02lx", Mode, g_PreResetStateAcks, g_PreResetAckSlotMask);
    for (i = 0; i < Eng->CsgSlotCount; i++) {
      if ((CsgIn[i].Req & CSF_CSG_STATE_MASK) != CSF_CSG_STATE_START) {
        break;
      }
    }
    KCHECK(i == Eng->CsgSlotCount,
      "every CSG keeps its request field at START %u (first slot that differs: %lu)", (ULONG)CSF_CSG_STATE_START, i);
    if (Mode == 1) {
      // 账覆盖了全部槽：后缀仍然点名掩码（0xff）——“哪几个槽没应答”与“整个固件不在”
      // 是两件事：账不会因为没发终止就变成固件无响应。
      KCHECK(KmdLogFind(Mark, "(no terminate on CSG mask 0xff: CSG ack timeout, left to the reset)") != NULL &&
             KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
        "an account that covers every slot still names the mask, not the firmware-unresponsive verdict (the mask is "
        "factual; that wording belongs to reason 1/6 or to reason 2 without an account)");
    } else {
      KCHECK(KmdLogFind(Mark, "(no terminate: FW unresponsive)") != NULL &&
             KmdLogFind(Mark, "(no terminate on CSG mask") == NULL,
        "without a per-slot account the pre-reset line says the firmware is unresponsive, never the mask form (the whole "
        "firmware is gone, the same verdict as a ping timeout)");
    }
  }
  KCHECK(KmdLogFind(Mark, "sched: fault injection TermAckDrop") == NULL,
    "the drop injection is off in this case: no injection line (Dev->TermAckDrop %lu)", Dev->TermAckDrop);

  // 用例结束：槽引用与在册链摘掉，免得拆除路径走到用例栈上的组对象。
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    Eng->Slots[s].Group = NULL;
    Eng->Slots[s].In = NULL;
    Eng->Slots[s].Out = NULL;
    RemoveEntryList(&Storage[s].Group.WddmLink);
  }
  Eng->CsgSlotsUsed = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 注入开关 Parameters\TermAckDrop（group.c 的 RkgTermAckDropArmed）：本设备启动里第一次要发状态域 TERMINATE 的槽被定
// 下来，此后这个槽的确认当没到（重发那一次也丢）。杀组路径因此等满 100 ms、重发 20 ms 之后排复位（原因 2），组留在槽上；
// 复位②③ 按记账只跳过这一个槽。复位用过一次之后注入作废，别的槽照常确认。开关为 0 时一次都不丢。
static VOID TestTermAckDrop (ULONG Switch)
{
  KmdCaseBegin((Switch != 0) ? "term-ack-drop-injected" : "term-ack-drop-off");
  RkgHostT501SnapReset();                            // 崩溃现场探针的行数预算按设备启动重来（板上由 StartDevice 清）
  PGPU_DEVICE    Dev = SchedDevAdd();
  PRKG_ENGINE    Eng = RkgEng(Dev);
  CSF_GLB_INPUT  GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT  CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_VM     Vm = {0};
  ULONG      Mark;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, PreResetDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->TermAckDrop = Switch;                         // GpuReadTermAckDropSwitch 读过参数键之后的样子
  Dev->TermAckDropUsed = FALSE;
  g_PreResetNoTermMask = 0;                          // 固件每次都确认：丢的是驱动侧的判定
  g_PreResetAckSlotMask = 0;
  g_PreResetStateAcks = 0;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4105;
  G->Ref = 2;
  G->Slot = 3;
  G->State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G->HeldList);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  Eng->CsSlotCount = 0;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[3].In = &CsgIn;
  Eng->Slots[3].Out = &CsgOut;
  Eng->Slots[3].Group = G;

  // 与 ddi.c 的 DestroyContext 同一次序：HwGate 共享 + SchedLock 下杀组（原因 = 上下文销毁）
  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgGroupKillLocked(G, RKG_KILL_DESTROY);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);

  if (Switch != 0) {
    KCHECK(G->Slot == 3 && Eng->Faulted != 0 && Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT &&
           Eng->CsgAckTimeoutMask == (1u << 3) && g_PreResetStateAcks == 1u,
      "the ack the firmware sent is treated as not arrived: group still on slot %ld, faulted %ld reason %u (want the CSG "
      "ack timeout), account 0x%02lx (want slot 3), firmware state acks %lu (want 1: it did ack)",
      G->Slot, Eng->Faulted, Eng->FaultReason, Eng->CsgAckTimeoutMask, g_PreResetStateAcks);
    KCHECK(KmdLogFind(Mark, "): CSG 3 TERMINATE ack treated as not arrived") != NULL &&
           KmdLogFind(Mark, "kept in slot until reset") != NULL,
      "the injection line names the slot and the kill path keeps the group on it until the reset");
    // 崩溃现场定位探针（group.c 的 RkgT501SnapSlotLocked）：注入开着时终止带一行槽现场，槽号、组、req/ack 状态域都在行里。
    KCHECK(KmdLogFind(Mark, "X-T501 snap: ack drop injection 0x00000001") != NULL &&
           KmdLogFind(Mark, "X-T501 snap kill slot 3 group 4105") != NULL,
      "the crash-site probe writes one line per slot handled on the kill path (summary %s, slot line %s)",
      KmdLogFind(Mark, "X-T501 snap:") ? "written" : "missing",
      KmdLogFind(Mark, "X-T501 snap kill slot") ? "written" : "missing");

    // 复位②③ 用过一次之后注入作废：另一个槽上的组照常终止，也没有第二行注入。
    {
      struct {
        RKG_GROUP Group;
        RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
        ULONG     TilerOom;
      } Next = {0};
      RKG_GROUP *G2 = &Next.Group;
      RKG_VM     Vm2 = {0};

      // 槽 3 上的旧组按驱动行为留在槽上（等复位）：这里手工摘掉，免得拆除路径走到用例栈上的组对象。
      Eng->Slots[3].Group = NULL;
      G->Slot = -1;
      Eng->CsgSlotsUsed = 0;
      CsgIn.Req = CSF_CSG_STATE_START;
      CsgOut.Ack = CSF_CSG_STATE_START;

      Vm2.Eng = Eng;
      G2->Eng = Eng;
      G2->Vm = &Vm2;
      G2->Wddm = TRUE;
      G2->Handle = 4106;
      G2->Ref = 2;
      G2->Slot = 6;
      G2->State = RKG_GROUP_ACTIVE;
      InitializeListHead(&G2->HeldList);
      InsertTailList(&Eng->WddmGroups, &G2->WddmLink);
      // 固件不再确认那一次请求留下的 req 位：新组的槽从 START 起。
      Eng->Slots[6].In = &CsgIn;
      Eng->Slots[6].Out = &CsgOut;
      Eng->Slots[6].Group = G2;
      Eng->CsgSlotsUsed = 1;
      Eng->Faulted = 0;                              // 复位⑧ 清判死标志（之后才是新的一组）
      Dev->TermAckDropUsed = TRUE;                   // 复位②③ 用过一次的样子
      Mark = KmdLogMark();
      RkgHwGateShared(Eng);
      RkgLockAcquire(&Eng->SchedLock);
      RkgGroupKillLocked(G2, RKG_KILL_DESTROY);
      RkgLockRelease(&Eng->SchedLock);
      RkgHwGateRelease(Eng);
      KCHECK(G2->State == RKG_GROUP_TERMINATED && G2->Slot < 0 && g_PreResetStateAcks == 2u &&
             KmdLogFind(Mark, "sched: fault injection TermAckDrop") == NULL,
        "after the one drop is used up the next terminate is acknowledged as usual: state %lu, slot %ld, state acks %lu "
        "(want 2 in all), injection line %s", G2->State, G2->Slot, g_PreResetStateAcks,
        KmdLogFind(Mark, "sched: fault injection TermAckDrop") ? "written" : "not written");
      Eng->Slots[6].Group = NULL;
      Eng->CsgSlotsUsed = 0;
      RemoveEntryList(&G2->WddmLink);
    }
    Eng->Faulted = 0;
    Eng->CsgAckTimeoutMask = 0;
    RemoveEntryList(&G->WddmLink);
  } else {
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
           KmdLogFind(Mark, "sched: fault injection TermAckDrop") == NULL &&
           KmdLogFind(Mark, "X-T501 snap") == NULL,
      "switch off: the group is terminated on the slot and leaves it (state %lu, slot %ld), engine faulted %ld, account "
      "0x%lx, no injection line, probe line %s", G->State, G->Slot, Eng->Faulted, Eng->CsgAckTimeoutMask,
      KmdLogFind(Mark, "X-T501 snap") ? "written" : "not written");
    RemoveEntryList(&G->WddmLink);
  }
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 注入矩阵：Parameters\TermAckDrop 的位域（取值的含义见 docs/kmd/recovery/engine-reset/reference.md） -----------
// 位域（值 >= 2 时）：bit[7:0] 槽掩码（0 = 自动：本设备启动里第一个发出被丢类型状态请求的槽）；bit[11:8] 丢该槽第几次
// 同类状态请求（0 = 每一次，含重发；1 = 只丢第一次、重发照常确认）；bit16 = TERMINATE、bit17 = SUSPEND、
// bit18 = START/RESUME。下面五个用例一个格一个场景，槽的现场与门铃回调沿用 TestPreResetCsgAckDrop 的那一套：
// g_PreResetNoTermMask 的位 = 该槽的固件不确认 TERMINATE（其余槽照常确认），所以每个用例都能同时判"注入把确认当没到"
// 与"复位②③ 只跳过记了账的槽"。注入是驱动侧判定，不动硬件与接口页：固件在门铃回调里照常确认。
#define T501_DROP_TERM  0x00010000u                  // 位 16：丢 TERMINATE 的确认；槽掩码 0 = 自动选槽
#define T501_DROP_SUSP  0x00020000u                  // 位 17：丢 SUSPEND 的确认
#define T501_DROP_FIRST 0x00000100u                  // 位 [11:8] = 1：只丢第一次，重发照常确认
#define T501_SLOT_MASK  ((1u << RKG_MAX_CSG_SLOTS) - 1u)   // 八个槽的掩码

// 与 group.c 的组分配布局一致（RKG_GX 指向 Storage[i].TilerOom）：每组一份。
typedef struct {
  RKG_GROUP Group;
  RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
  ULONG     TilerOom;
} T501_GROUP_STORAGE;

// 注入矩阵的共用现场：引擎 READY、固件在跑（含全局门铃）、First 起的 Count 个槽各一组在 START 已确认上（板上整卡
// 复位前引擎上桌面那几组的样子），Dev->TermAckDrop 写成用例给的位域值，文件级的槽号与计数按设备启动清一遍。
static PGPU_DEVICE MatrixRigUpDoor (T501_GROUP_STORAGE *Storage, RKG_VM *Vms, CSF_CSG_INPUT *In, CSF_CSG_OUTPUT *Out,
                                    CSF_GLB_INPUT *GlbIn, CSF_GLB_OUTPUT *GlbOut, ULONG TermAckDrop, ULONG First,
                                    ULONG Count, KSHIM_MMIO_WRITE_FN *Doorbell)
{
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG       s;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, Doorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = GlbIn;
  Dev->Fw.GlbOut = GlbOut;
  Dev->TermAckDrop = TermAckDrop;                    // GpuReadTermAckDropSwitch 读过参数键之后的样子（直接赋值，不读注册表）
  Dev->TermAckDropUsed = FALSE;
  RkgSchedResetTermAckDrop();                        // 每次设备启动清文件级的槽号与注入行计数
  RkgHostTermAckDropArmAt(0);                        // 静默期关掉：用例在设备启动后 1 s 上就发请求（开发板的切片是在
                                                     // StartDevice 二十多秒之后才跑步骤，静默期那一条由 arm-delay 用例单独核）
  g_PreResetNoTermMask = 0;
  g_PreResetAckSlotMask = 0;
  g_PreResetStateAcks = 0;

  Eng->CsSlotCount = 0;                              // 本组用例不摆 CS 槽：终止只看 CSG 状态域
  Eng->CsgSlotCount = RKG_MAX_CSG_SLOTS;
  Eng->CsgSlotsUsed = (LONG)Count;
  for (s = 0; s < Count; s++) {
    RKG_GROUP *G = &Storage[s].Group;

    Vms[s].Eng = Eng;
    G->Eng = Eng;
    G->Vm = &Vms[s];
    G->Wddm = TRUE;
    G->Handle = 4097u + s;                           // 板上桌面那几组 4097～4104
    G->Ref = 2;
    G->Slot = (LONG)(First + s);
    G->State = RKG_GROUP_ACTIVE;
    InitializeListHead(&G->HeldList);
    InsertTailList(&Eng->WddmGroups, &G->WddmLink);
    In[s].Req = CSF_CSG_STATE_START;
    Out[s].Ack = CSF_CSG_STATE_START;
    Eng->Slots[First + s].In = &In[s];
    Eng->Slots[First + s].Out = &Out[s];
    Eng->Slots[First + s].Group = G;
  }
  return Dev;
}

// 缺省门铃（只确认 TERMINATE，按槽控制谁不应答）：注入矩阵的那些格子用它。
static PGPU_DEVICE MatrixRigUp (T501_GROUP_STORAGE *Storage, RKG_VM *Vms, CSF_CSG_INPUT *In, CSF_CSG_OUTPUT *Out,
                                CSF_GLB_INPUT *GlbIn, CSF_GLB_OUTPUT *GlbOut, ULONG TermAckDrop, ULONG First,
                                ULONG Count)
{
  return MatrixRigUpDoor(Storage, Vms, In, Out, GlbIn, GlbOut, TermAckDrop, First, Count, PreResetDoorbell);
}

// 用例结束：槽引用与在册链摘掉（组对象在用例栈上，拆除路径不能走到它们），判死标志、按槽的账与注入开关改回去。
static VOID MatrixRigDown (PGPU_DEVICE Dev, T501_GROUP_STORAGE *Storage, ULONG First, ULONG Count)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG       s;

  for (s = 0; s < Count; s++) {
    Eng->Slots[First + s].Group = NULL;
    Eng->Slots[First + s].In = NULL;
    Eng->Slots[First + s].Out = NULL;
    RemoveEntryList(&Storage[s].Group.WddmLink);
  }
  Eng->CsgSlotsUsed = 0;
  Eng->Faulted = 0;
  Eng->FaultReason = 0;
  Eng->CsgAckTimeoutMask = 0;
  Dev->TermAckDrop = 0;
  Dev->TermAckDropUsed = FALSE;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
}

// 杀组（与 ddi.c 的 DestroyContext 同一次序：HwGate 共享 + SchedLock 下杀组，原因 = 上下文销毁）。
static VOID MatrixKill (PRKG_ENGINE Eng, RKG_GROUP *G)
{
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgGroupKillLocked(G, RKG_KILL_DESTROY);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
}

// S1（场景表 0x00010000）：单槽终止不应答、槽号自动。本设备启动里第一个要发状态域 TERMINATE 的槽被定下来（这里是唯一走
// 杀组路径的槽 5），固件确认了也当没到：杀组路径等满 100 ms、重发 20 ms 之后排复位（原因 2），组留槽；复位②③ 按记账
// 只跳过这一个槽，其余七个槽照常 TERMINATE 并按确认收尾。后缀点名 0x20，不再是"固件无响应"。
static VOID TestMatrixAutoTerm (VOID)
{
  KmdCaseBegin("pre-reset-csg-ack-matrix-auto-term");
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUp(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, T501_DROP_TERM, 0,
                                       RKG_MAX_CSG_SLOTS);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;

  g_PreResetNoTermMask = 0;                          // 固件每次都确认：丢的是驱动侧的判定（自动选槽应当选中槽 5）
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[5].Group);
  KCHECK(Storage[5].Group.Slot == 5 && Eng->Faulted != 0 && Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT &&
         Eng->CsgAckTimeoutMask == (1u << 5) && Eng->ResetPending == 0,
    "0x%08lx: the auto-chosen slot (the first that has to send TERMINATE) keeps its group on slot %ld, engine faulted "
    "%ld reason %lu (want the CSG ack timeout), account 0x%02lx (want slot 5), ResetPending %ld (nothing is queued: "
    "WDDM waits for the VidSch TDR)",
    T501_DROP_TERM, Storage[5].Group.Slot, Eng->Faulted, Eng->FaultReason, Eng->CsgAckTimeoutMask, Eng->ResetPending);
  KCHECK(KmdLogFind(Mark, "fault injection TermAckDrop") != NULL &&
         KmdLogFind(Mark, "CSG 5 terminate request timed out") != NULL,
    "the injection line names the drop and the kill path writes the same timeout line as on the board (the group stays "
    "on slot 5 until the reset)");

  // 杀组那一次也走过门铃、也确认过一次 TERMINATE：复位②③ 的计数从零开始，只算它自己发的那一轮。
  g_PreResetStateAcks = 0;
  g_PreResetAckSlotMask = 0;
  Mark = KmdLogMark();
  RkgSchedPreReset(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
  KCHECK(g_PreResetStateAcks == 7u && g_PreResetAckSlotMask == (T501_SLOT_MASK - (1u << 5)),
    "pre-reset lets the seven slots that still answer terminate (state acks %lu, acked slots 0x%02lx, want 7 and "
    "everything but slot 5)", g_PreResetStateAcks, g_PreResetAckSlotMask);
  KCHECK(KmdLogFind(Mark, "pre-reset group 4102 CSG 5") != NULL,
    "slot 5 is the only one the reset leaves alone: its group is named by the per-group pre-reset line with terminate 0 "
    "(the firmware did ack the kill path's request; the loss is the driver-side injection), line %s",
    KmdLogFind(Mark, "pre-reset group 4102 CSG 5") ? "written" : "missing");
  KCHECK(KmdLogFind(Mark, "(no terminate on CSG mask 0x20: CSG ack timeout, left to the reset)") != NULL &&
         KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
    "the pre-reset line names the one skipped slot and drops the FW-unresponsive suffix");
  KCHECK(Dev->TermAckDropUsed && KmdLogFind(Mark, "used up by this reset") != NULL,
    "this device start's one drop is used up by the reset it caused: later TERMINATEs are acknowledged as usual");
  MatrixRigDown(Dev, Storage, 0, RKG_MAX_CSG_SLOTS);
  KmdCaseEnd();
}

// S2（场景表 0x00020000 / 0x00030000）：单槽挂起不应答。摆法与 TestSuspAckDrop 相同——槽 7 上一笔中途抢占的 SUSPEND
// 已发出、固件也确认了（两边 CSG 状态位相同），位 17 把结论当成没确认：不解绑、不收尾，到上限（中途抢占 900000 us）
// 后按 ESCALATE 升级成终止。升级那一发 TERMINATE 由位 16 决定：
//  - 0x00020000（只丢 SUSPEND）：升级的 TERMINATE 照常确认 → 组离槽、引擎不 faulted、没有账、没有复位；
//  - 0x00030000（SUSPEND 与 TERMINATE 都丢 = 场景表的"同 S1 的后缀与掩码"）：终止也不判到 → 组留槽、原因 2、
//    账 = 这一个槽，复位②③ 只跳过它、后缀点名 0x80。
static VOID TestMatrixSuspDrop (ULONG Value)
{
  KmdCaseBegin(((Value & T501_DROP_TERM) != 0) ? "pre-reset-csg-ack-matrix-susp-term"
                                                : "pre-reset-csg-ack-matrix-susp");
  CSF_GLB_INPUT  GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT  CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  // 与 group.c 的组分配布局一致（RKG_GX 指向 Storage.TilerOom），由本用例持有组与槽引用。
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage = {0};
  RKG_GROUP   *G = &Storage.Group;
  RKG_VM       Vm = {0};
  PGPU_DEVICE  Dev = SchedDevAdd();
  PRKG_ENGINE  Eng = RkgEng(Dev);
  ULONG        Mark;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, FinishHangDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->TermAckDrop = Value;                          // 位 17 = 丢 SUSPEND；位 16 = 连升级的 TERMINATE 也丢
  Dev->TermAckDropUsed = FALSE;
  RkgSchedResetTermAckDrop();
  RkgHostTermAckDropArmAt(0);                        // 静默期关掉（见 MatrixRigUp 的注释）
  g_PreResetNoTermMask = 0;                          // 固件对槽 7 的 TERMINATE 照常确认（FinishHangDoorbell）
  g_PreResetAckSlotMask = 0;
  g_PreResetStateAcks = 0;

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

  // 槽 7 上一次中途抢占的 SUSPEND 已发出、固件确认了（与 TestSuspAckDrop 同一现场）。
  CsgIn.Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
  CsgOut.Ack = CsgIn.Req;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[7].In = &CsgIn;
  Eng->Slots[7].Out = &CsgOut;
  Eng->Slots[7].Group = G;
  Eng->Slots[7].Susp.Origin = RKG_SUSP_PREEMPT;
  Eng->Slots[7].Susp.SentAt = GpuNow100ns();
  Eng->PreemptWaiting = TRUE;
  Eng->PreemptWaitFenceId = 1;
  Eng->PreemptSuspWaits = 1;
  Dev->LastCompletedFenceId = 5329;
  Dev->LastSubmittedFenceId = 5329;                  // 没有在途提交：升级不扣报，WaitForTdr 为假

  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G->State == RKG_GROUP_ACTIVE && G->Slot == 7 && Eng->Slots[7].Susp.Origin == RKG_SUSP_PREEMPT &&
         KmdLogFind(Mark, "fault injection TermAckDrop") != NULL &&
         KmdLogFind(Mark, "CSG 7 SUSPEND ack treated as not arrived") != NULL,
    "0x%08lx: the acknowledged SUSPEND of slot 7 is treated as not arrived (state %lu, slot %ld, origin %02lx kept), "
    "injection line %s", Value, G->State, G->Slot, Eng->Slots[7].Susp.Origin,
    KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing");

  kshim_clock_advance_us(RKG_PREEMPT_ANSWER_LIMIT_US + 1u);
  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G->Timedout && KmdLogFind(Mark, "suspend request not acked") != NULL,
    "past the limit the dropped ack escalates to TERMINATE: Timedout %u, escalation line %s", G->Timedout,
    KmdLogFind(Mark, "suspend request not acked") ? "written" : "missing");

  if ((Value & T501_DROP_TERM) != 0) {
    // 升级的那一发 TERMINATE 也不判到：组留槽等复位，账里只有这一个槽。
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot == 7 && Eng->Faulted != 0 &&
           Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT && Eng->CsgAckTimeoutMask == (1u << 7) &&
           Eng->ResetPending == 0,
      "the escalated TERMINATE is dropped for the same slot: group stays on slot %ld (state %lu), engine faulted %ld "
      "reason %lu (want the CSG ack timeout), account 0x%02lx (want slot 7)", G->Slot, G->State, Eng->Faulted,
      Eng->FaultReason, Eng->CsgAckTimeoutMask);
    g_PreResetStateAcks = 0;                       // 升级那一条路径也走过门铃：复位②③ 的计数从零开始
    g_PreResetAckSlotMask = 0;
    Mark = KmdLogMark();
    RkgSchedPreReset(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
    KCHECK(g_PreResetStateAcks == 0u &&
           KmdLogFind(Mark, "(no terminate on CSG mask 0x80: CSG ack timeout, left to the reset)") != NULL &&
           KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
      "pre-reset skips exactly the accounted slot: state acks %lu (want 0: it is the only group), suffix names 0x80",
      g_PreResetStateAcks);
  } else {
    // 只有 SUSPEND 被丢：升级的 TERMINATE 照常确认，组离槽，引擎不判死。
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
           Eng->ResetPending == 0,
      "only the SUSPEND is dropped: the escalated TERMINATE is acknowledged, the group leaves the slot (state %lu, "
      "slot %ld), engine faulted %ld (want 0), account 0x%02lx (want 0), ResetPending %ld (want 0)", G->State, G->Slot,
      Eng->Faulted, Eng->CsgAckTimeoutMask, Eng->ResetPending);
  }

  RkgSchedResetTermAckDrop();
  RkgHostTermAckDropArmAt(0);
  Eng->Slots[7].Group = NULL;
  Eng->Slots[7].In = NULL;
  Eng->Slots[7].Out = NULL;
  Eng->CsgSlotsUsed = 0;
  Eng->Faulted = 0;
  Eng->FaultReason = 0;
  Eng->CsgAckTimeoutMask = 0;
  RemoveEntryList(&G->WddmLink);
  Dev->TermAckDrop = 0;
  Dev->TermAckDropUsed = FALSE;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// S3（场景表 0x00010003）：两槽同时不应答。槽掩码写两位（槽 0 与槽 1）：两个槽的杀组路径各自等满 100 ms 后都不判死对方，
// 账里攒成 0x03（第二笔复位请求按 RkgResetRequest 的门是空操作，不叠加一次复位）；复位②③ 那行点名 0x03、两组都不发
// TERMINATE、其余六个槽照常确认。
static VOID TestMatrixTwoSlots (VOID)
{
  KmdCaseBegin("pre-reset-csg-ack-matrix-two-slots");
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUp(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, T501_DROP_TERM | 0x3u, 0,
                                       RKG_MAX_CSG_SLOTS);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;

  g_PreResetNoTermMask = 0;                          // 固件每次都确认：两个槽是注入按掩码丢的，不是固件不应答
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[0].Group);
  KCHECK(Storage[0].Group.Slot == 0 && Eng->Faulted != 0 && Eng->CsgAckTimeoutMask == (1u << 0),
    "the first of the two masked slots is dropped and accounted alone: slot %ld, faulted %ld, account 0x%02lx",
    Storage[0].Group.Slot, Eng->Faulted, Eng->CsgAckTimeoutMask);
  MatrixKill(Eng, &Storage[1].Group);
  KCHECK(Storage[1].Group.Slot == 1 && Eng->Faulted != 0 && Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT &&
         Eng->CsgAckTimeoutMask == 0x3u && Eng->ResetPending == 0,
    "the second masked slot is dropped too and joins the same account: slot %ld, faulted %ld reason %lu, account "
    "0x%02lx (want 0x03), ResetPending %ld (want 0: the second request is a no-op once the engine is faulted)",
    Storage[1].Group.Slot, Eng->Faulted, Eng->FaultReason, Eng->CsgAckTimeoutMask, Eng->ResetPending);
  KCHECK(KmdLogCount(Mark, "fault injection TermAckDrop") >= 2u,
    "both slots are named by the injection lines (%lu lines, want at least 2)",
    KmdLogCount(Mark, "fault injection TermAckDrop"));

  g_PreResetStateAcks = 0;                           // 两次杀组各走过一次门铃：复位②③ 的计数从零开始
  g_PreResetAckSlotMask = 0;
  Mark = KmdLogMark();
  RkgSchedPreReset(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
  KCHECK(g_PreResetStateAcks == 6u && g_PreResetAckSlotMask == (T501_SLOT_MASK - 0x3u),
    "pre-reset lets the six remaining slots terminate (state acks %lu, acked slots 0x%02lx, want 6 and everything but "
    "0 and 1)", g_PreResetStateAcks, g_PreResetAckSlotMask);
  KCHECK(KmdLogFind(Mark, "pre-reset group 4097 CSG 0") != NULL &&
         KmdLogFind(Mark, "pre-reset group 4098 CSG 1") != NULL,
    "both accounted groups are named by the per-group pre-reset lines with terminate 0 (the firmware acked both kill "
    "paths; the loss is the driver-side injection)");
  KCHECK(KmdLogFind(Mark, "(no terminate on CSG mask 0x03: CSG ack timeout, left to the reset)") != NULL &&
         KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
    "the pre-reset line names both skipped slots and keeps the mask form (the per-slot account is factual)");
  MatrixRigDown(Dev, Storage, 0, RKG_MAX_CSG_SLOTS);
  KmdCaseEnd();
}

// S4（场景表：PING 也不应答）：原因 1（RKGPU_RESET_PING_TIMEOUT）与按槽的账同时在场时，账不能把"整个固件不响应"降成
// "几个槽没应答"：复位②③ 一个 TERMINATE 都不写，后缀是固件无响应。注入（切片的做法是与 TermAckDrop 同时置 1）在这
// 一支里一次都用不上——没有请求可丢，所以没有注入行。
static VOID TestMatrixPingUnresponsive (VOID)
{
  KmdCaseBegin("pre-reset-csg-ack-matrix-ping");
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUp(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, 1u, 0, RKG_MAX_CSG_SLOTS);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;
  ULONG              i;
  ULONG              Differ = RKG_MAX_CSG_SLOTS;

  Eng->CsgAckTimeoutMask = 1u << 5;                  // 有账：一个槽的请求没应答过（就在 ping 超时之前）
  Mark = KmdLogMark();
  RkgSchedPreReset(Eng, RKGPU_RESET_PING_TIMEOUT);
  for (i = 0; i < (ULONG)Eng->CsgSlotCount; i++) {
    if ((CsgIn[i].Req & CSF_CSG_STATE_MASK) != CSF_CSG_STATE_START) {
      Differ = i;
      break;
    }
  }
  KCHECK(Differ == RKG_MAX_CSG_SLOTS && g_PreResetStateAcks == 0u && g_PreResetAckSlotMask == 0u,
    "a per-slot account does not soften reason 1: no TERMINATE is written on any slot (first slot that differs: %lu, "
    "state acks %lu, acked slots 0x%02lx)", Differ, g_PreResetStateAcks, g_PreResetAckSlotMask);
  KCHECK(KmdLogFind(Mark, "sched: pre-reset (reason 1)") != NULL &&
         KmdLogFind(Mark, "(no terminate: FW unresponsive)") != NULL &&
         KmdLogFind(Mark, "(no terminate on CSG mask") == NULL,
    "the pre-reset line carries the FW-unresponsive suffix, never the mask form");
  KCHECK(KmdLogFind(Mark, "ack treated as not arrived") == NULL && Eng->CsgAckTimeoutMask == 0,
    "nothing is dropped on this path (no drop line) and the account is used up by the reset (CsgAckTimeoutMask 0x%lx)",
    Eng->CsgAckTimeoutMask);
  MatrixRigDown(Dev, Storage, 0, RKG_MAX_CSG_SLOTS);
  KmdCaseEnd();
}

// S5（场景表 0x00010100）：只丢第一次请求，重发照常确认。唯一的组在槽 3（自动选槽选中它）：第一次 TERMINATE 的确认被
// 丢（100 ms 那次），20 ms 的重发照常确认 → 杀组路径不判死：组终止离槽、引擎不 faulted、没有账、没有排复位。
static VOID TestMatrixFirstOnly (VOID)
{
  KmdCaseBegin("pre-reset-csg-ack-matrix-first-only");
  T501_GROUP_STORAGE Storage[1] = {{0}};
  RKG_VM             Vms[1] = {{0}};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[1] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[1] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUp(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, T501_DROP_TERM | T501_DROP_FIRST,
                                       3, 1);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;

  g_PreResetNoTermMask = 0;                          // 固件每次都确认：这一格丢的是驱动侧的判定，且只丢第一次
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[0].Group);
  KCHECK(Storage[0].Group.State == RKG_GROUP_TERMINATED && Storage[0].Group.Slot < 0 && Eng->Faulted == 0 &&
         Eng->CsgAckTimeoutMask == 0 && Eng->ResetPending == 0,
    "0x%08lx (drop the first attempt only): the retried TERMINATE is acknowledged, so the kill path does not fault the "
    "engine (state %lu, slot %ld, faulted %ld, account 0x%02lx, ResetPending %ld)",
    T501_DROP_TERM | T501_DROP_FIRST, Storage[0].Group.State, Storage[0].Group.Slot, Eng->Faulted,
    Eng->CsgAckTimeoutMask, Eng->ResetPending);
  KCHECK(KmdLogFind(Mark, "fault injection TermAckDrop") != NULL &&
         KmdLogFind(Mark, "terminate request not acked in 100 ms") != NULL &&
         KmdLogFind(Mark, "terminate confirmed on retry #1") != NULL,
    "the first attempt is treated as not arrived and the retry confirms (injection line %s, first-attempt line %s, "
    "retry line %s)",
    KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing",
    KmdLogFind(Mark, "terminate request not acked in 100 ms") ? "written" : "missing",
    KmdLogFind(Mark, "terminate confirmed on retry #1") ? "written" : "missing");
  MatrixRigDown(Dev, Storage, 3, 1);
  KmdCaseEnd();
}

// ---- 定因落地：应答状态是 SUSPEND 的 CSG 先 RESUME 再 TERMINATE ----------------------------------------------------
// 开发板实测（切片 VID-VKV-DEC:cts-video，cts-klog.txt 第 74315～74318 行；同一组 5865、同一槽 2）：
// 直接发 TERMINATE 固件不应答（等满 100 ms、重发 20 ms 也不应答）；"先等 STATUS_STATE 的 IS_IDLE 再发"20.8 ms 仍不应答；
// "先 RESUME、等它的 ack、再发 TERMINATE"194 µs 就应答。驱动按定因取后者：ack 状态是 SUSPEND 时先 RESUME。
//
// 固件模型（SuspTermDoorbell）取开发板现场的形状：
//  - 门铃一律被取走（GlbOut->Ack = GlbIn->Req）；
//  - 状态域是 SUSPEND 时收到的 TERMINATE 不确认（状态域不变）——固件不接这次转换；
//  - RESUME 确认并把状态域改回 START；此后的 TERMINATE 确认；
//  - g_SuspTermAckResume = FALSE 时连 RESUME 也不确认（固件真的不响应）；
//  - 这个槽收到的状态请求按先后记进 g_SuspTermOrder，用例据此核次序。
#define T497_SLOT 2u

static ULONG   g_SuspTermOrder[8];
static ULONG   g_SuspTermSteps;
static BOOLEAN g_SuspTermAckResume = TRUE;
static ULONG   g_SuspTermLastReq;                   // 上一笔看到的 req 字（同样的字再来一次不算新请求）
// 在途的那一笔 SUSPEND（term-csg-suspend-in-flight）：进门时 req 状态已经是 SUSPEND、ack 还停在 START。板上那一笔是
// 换槽时发出去的，门铃已经被取走，固件在几十 µs 内做完；kshim 没有"过一会儿自己完成"这一维，所以把完成挂在门铃上：
// 杀组路径开头的事件收位写下的门铃只把门铃取走（ack 还是 START，与板上那一刻一致），下一个门铃才把 SUSPEND 做完
// （ack → SUSPEND）。驱动要是先把 TERMINATE 写进 req（覆写了在途的那一笔），做完那一刻留下的是 req=TERMINATE、
// ack=SUSPEND——板上那个拒收签名；驱动要是先等它落定（RkgCsgWaitStateInFlightLocked 只挂门铃不改 req），做完之后
// req 里还是 SUSPEND，之后才是 RESUME 与 TERMINATE。
static BOOLEAN g_SuspTermInFlight;                  // 进门时那一笔 SUSPEND 还没落定
static ULONG   g_SuspTermBells;                     // 这一个用例里门铃被写了几个（见上一条：第 2 个才做完）

static BOOLEAN SuspTermDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_ENGINE Eng;
  volatile CSF_CSG_INPUT  *In;
  volatile CSF_CSG_OUTPUT *Out;
  ULONG Want, Cur;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa != GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    return FALSE;
  }
  Eng = RkgEng(Dev);
  Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;          // 门铃取走了（与板上现场一致：门铃两位相同）
  In = Eng->Slots[T497_SLOT].In;
  Out = Eng->Slots[T497_SLOT].Out;
  if (In == NULL || Out == NULL) {
    return FALSE;
  }
  if (g_SuspTermInFlight) {
    if (++g_SuspTermBells >= 2u) {
      // 在途的 SUSPEND：第二个门铃就是固件把它做完的那一刻（ack → SUSPEND）。做完之后 req 里已经不是它了：驱动先写了
      // TERMINATE 的话，这里留下的是 ack=SUSPEND、req=TERMINATE（板上签名），这一笔不算新的状态请求。
      g_SuspTermInFlight = FALSE;
      if (g_SuspTermSteps < RTL_NUMBER_OF(g_SuspTermOrder)) {
        g_SuspTermOrder[g_SuspTermSteps++] = CSF_CSG_STATE_SUSPEND;
      }
      Out->Ack = (Out->Ack & ~CSF_CSG_STATE_MASK) | CSF_CSG_STATE_SUSPEND;
      g_SuspTermLastReq = In->Req;
    }
    return FALSE;
  }
  Want = In->Req & CSF_CSG_STATE_MASK;
  Cur = Out->Ack & CSF_CSG_STATE_MASK;
  if (In->Req == g_SuspTermLastReq) {
    return FALSE;                                    // 不是新请求（同一个 req 字的重复门铃）
  }
  g_SuspTermLastReq = In->Req;
  if (g_SuspTermSteps < RTL_NUMBER_OF(g_SuspTermOrder)) {
    g_SuspTermOrder[g_SuspTermSteps++] = Want;
  }
  if (Want == CSF_CSG_STATE_TERMINATE && Cur == CSF_CSG_STATE_SUSPEND) {
    return FALSE;                                    // 停在 SUSPEND 时不接 TERMINATE（板上的签名：ack 状态没变）
  }
  if (Want == CSF_CSG_STATE_RESUME && !g_SuspTermAckResume) {
    return FALSE;                                    // 固件真的不响应
  }
  Out->Ack = (Out->Ack & ~CSF_CSG_STATE_MASK) | Want;
  return FALSE;
}

// 摆一个槽上的组：Acked = 那一刻的状态域（SUSPEND / START），其余与板上现场一致。
static RKG_GROUP *SuspTermRigUp (T501_GROUP_STORAGE *Storage, RKG_VM *Vm, CSF_GLB_INPUT *GlbIn,
                                 CSF_GLB_OUTPUT *GlbOut, CSF_CSG_INPUT *CsgIn, CSF_CSG_OUTPUT *CsgOut,
                                 ULONG Acked, PGPU_DEVICE *DevOut)
{
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  RKG_GROUP  *G = &Storage->Group;

  g_SuspTermSteps = 0;
  g_SuspTermLastReq = 0;
  g_SuspTermInFlight = FALSE;
  g_SuspTermBells = 0;
  RtlZeroMemory(g_SuspTermOrder, sizeof(g_SuspTermOrder));
  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, SuspTermDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = GlbIn;
  Dev->Fw.GlbOut = GlbOut;

  Vm->Eng = Eng;
  G->Eng = Eng;
  G->Vm = Vm;
  G->Wddm = TRUE;
  G->Handle = 5865;                                  // 板上那一组
  G->Ref = 2;
  G->Slot = (LONG)T497_SLOT;
  G->State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G->HeldList);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  CsgIn->Req = 0x20000000u | Acked;                  // 状态域停在这个状态（req 与 ack 相同：已经没有在途的状态转换）
  CsgOut->Ack = CsgIn->Req;
  Eng->CsSlotCount = 0;                              // 终止只看 CSG 状态域
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[T497_SLOT].In = CsgIn;
  Eng->Slots[T497_SLOT].Out = CsgOut;
  Eng->Slots[T497_SLOT].Group = G;
  *DevOut = Dev;
  return G;
}

// Mode 0：应答状态 SUSPEND、固件接 RESUME 再 TERMINATE → 先 RESUME 后 TERMINATE 各一笔，组当场离槽、不判死、不排复位。
// Mode 1：应答状态 SUSPEND、固件连 RESUME 也不确认 → 仍然判死（组留槽、按槽记账），不假装成功。
// Mode 2：应答状态 START（正常组）→ 只发一笔 TERMINATE，不补 RESUME。
static VOID TestTermCsgSuspended (ULONG Mode)
{
  KmdCaseBegin((Mode == 0) ? "term-csg-suspended-resume-first"
                      : ((Mode == 1) ? "term-csg-suspended-fw-silent" : "term-csg-running-terminate-only"));
  T501_GROUP_STORAGE Storage = {0};
  RKG_VM             Vm = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn = {0};
  CSF_CSG_OUTPUT     CsgOut = {0};
  PGPU_DEVICE        Dev;
  PRKG_ENGINE        Eng;
  RKG_GROUP         *G;
  ULONG              Mark;
  ULONG              Acked = (Mode == 2u) ? CSF_CSG_STATE_START : CSF_CSG_STATE_SUSPEND;

  g_SuspTermAckResume = (Mode != 1u);
  G = SuspTermRigUp(&Storage, &Vm, &GlbIn, &GlbOut, &CsgIn, &CsgOut, Acked, &Dev);
  Eng = RkgEng(Dev);

  Mark = KmdLogMark();
  MatrixKill(Eng, G);

  if (Mode == 0u) {
    KCHECK(g_SuspTermSteps == 2u && g_SuspTermOrder[0] == CSF_CSG_STATE_RESUME &&
           g_SuspTermOrder[1] == CSF_CSG_STATE_TERMINATE,
      "the slot asked for RESUME first and TERMINATE second (steps %lu: %08lx then %08lx)",
      g_SuspTermSteps, g_SuspTermOrder[0], g_SuspTermOrder[1]);
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
           Eng->ResetPending == 0,
      "the group leaves the slot (state %lu, slot %ld), the engine is not faulted (%ld), no slot is accounted (0x%02lx), "
      "nothing is queued (%ld)", G->State, G->Slot, Eng->Faulted, Eng->CsgAckTimeoutMask, Eng->ResetPending);
    KCHECK(KmdLogFind(Mark, "TERMINATE on a group parked in SUSPEND") != NULL &&
           KmdLogFind(Mark, "terminate request timed out") == NULL &&
           KmdLogFind(Mark, "X-T497 term-attempt") == NULL,
      "the log names the SUSPEND-to-RESUME step and reports no timeout (parked line %s, timeout line %s, term-attempt "
      "line %s)",
      KmdLogFind(Mark, "TERMINATE on a group parked in SUSPEND") ? "written" : "missing",
      KmdLogFind(Mark, "terminate request timed out") ? "written" : "missing",
      KmdLogFind(Mark, "X-T497 term-attempt") ? "written" : "missing");
  } else if (Mode == 1u) {
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot == (LONG)T497_SLOT && Eng->Faulted != 0 &&
           Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT && Eng->CsgAckTimeoutMask == (1u << T497_SLOT) &&
           Eng->ResetPending == 0,
      "a firmware that never comes out of SUSPEND still ends as a timeout: group kept on slot %ld, faulted %ld reason "
      "%lu, accounted 0x%02lx (want slot %u), ResetPending %ld",
      G->Slot, Eng->Faulted, Eng->FaultReason, Eng->CsgAckTimeoutMask, T497_SLOT, Eng->ResetPending);
    KCHECK(KmdLogFind(Mark, "RESUME not acked") != NULL &&
           KmdLogFind(Mark, "terminate request timed out") != NULL &&
           KmdLogFind(Mark, "X-T497 term-attempt") != NULL,
      "what the driver reports: RESUME not acked (%s), the timeout (%s) and the long-term term-attempt line (%s)",
      KmdLogFind(Mark, "RESUME not acked") ? "written" : "missing",
      KmdLogFind(Mark, "terminate request timed out") ? "written" : "missing",
      KmdLogFind(Mark, "X-T497 term-attempt") ? "written" : "missing");
  } else {
    KCHECK(g_SuspTermSteps == 1u && g_SuspTermOrder[0] == CSF_CSG_STATE_TERMINATE,
      "a group that is not parked in SUSPEND gets one TERMINATE and no RESUME (steps %lu: %08lx)",
      g_SuspTermSteps, g_SuspTermOrder[0]);
    KCHECK(G->Slot < 0 && Eng->Faulted == 0 &&
           KmdLogFind(Mark, "TERMINATE on a group parked in SUSPEND") == NULL,
      "it leaves the slot (slot %ld), no fault (%ld), and no parked-in-SUSPEND line (want none)",
      G->Slot, Eng->Faulted);
  }

  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  g_SuspTermAckResume = TRUE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 换槽竞态（8 槽满换槽）：换槽那一笔 SUSPEND 只写了 req 与门铃（RkgCsgUpdRingLocked，不等 ack），几十 µs 之内
// DestroyContext 进来终止。进门那一刻 req 的状态域已经是 SUSPEND、ack 还停在 START。驱动要做的不是把 TERMINATE 直接
// 写进 req（那会把固件还没取走的那一笔覆盖掉），而是先等它在 ack 上落定，落定到 SUSPEND 就先 RESUME 再 TERMINATE。
// 板上三处 klog（VID-VKV-ENC:cts-encode、D12-ADV-RT:cts-rtp、VK-RAST-FILL:app-lines）走的都是覆写那一支：
// 固件随后把 Ack 置成 SUSPEND，重试那一轮对着 ack=SUSPEND 发 TERMINATE → 100+20 ms 超时 → 复位、同引擎八槽连坐。
// 固件模型见 SuspTermDoorbell 的 g_SuspTermInFlight 一段（第 2 个门铃做完那一笔）。
static VOID TestTermCsgSuspendInFlight (VOID)
{
  KmdCaseBegin("term-csg-suspend-in-flight");
  T501_GROUP_STORAGE Storage = {0};
  RKG_VM             Vm = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn = {0};
  CSF_CSG_OUTPUT     CsgOut = {0};
  PGPU_DEVICE        Dev;
  PRKG_ENGINE        Eng;
  RKG_GROUP         *G;
  ULONG              Mark;

  g_SuspTermAckResume = TRUE;
  // 进门那一刻：req 已经是换槽写下的 SUSPEND，ack 还停在 START（在途，固件还没做完那一笔）。
  G = SuspTermRigUp(&Storage, &Vm, &GlbIn, &GlbOut, &CsgIn, &CsgOut, CSF_CSG_STATE_SUSPEND, &Dev);
  CsgOut.Ack = 0x20000000u | CSF_CSG_STATE_START;
  g_SuspTermInFlight = TRUE;
  Eng = RkgEng(Dev);

  Mark = KmdLogMark();
  MatrixKill(Eng, G);

  // 次序：固件先把在途的 SUSPEND 做完（susp），驱动等它落定之后再 RESUME、最后 TERMINATE。
  KCHECK(g_SuspTermSteps == 3u && g_SuspTermOrder[0] == CSF_CSG_STATE_SUSPEND &&
         g_SuspTermOrder[1] == CSF_CSG_STATE_RESUME && g_SuspTermOrder[2] == CSF_CSG_STATE_TERMINATE,
    "the in-flight SUSPEND lands first, then the slot asks for RESUME and finally TERMINATE (steps %lu: %lu %lu %lu; "
    "want %lu %lu %lu)",
    g_SuspTermSteps,
    (g_SuspTermSteps > 0u) ? g_SuspTermOrder[0] : 0xFFFFFFFFu,
    (g_SuspTermSteps > 1u) ? g_SuspTermOrder[1] : 0xFFFFFFFFu,
    (g_SuspTermSteps > 2u) ? g_SuspTermOrder[2] : 0xFFFFFFFFu,
    CSF_CSG_STATE_SUSPEND, CSF_CSG_STATE_RESUME, CSF_CSG_STATE_TERMINATE);
  KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
         Eng->ResetPending == 0,
    "the group leaves the slot (state %lu, slot %ld), the engine is not faulted (%ld), no slot is accounted (0x%02lx), "
    "nothing is queued (%ld)", G->State, G->Slot, Eng->Faulted, Eng->CsgAckTimeoutMask, Eng->ResetPending);
  KCHECK(KmdLogFind(Mark, "TERMINATE while a state change was in flight") != NULL,
    "the log names the in-flight state change (%s)",
    KmdLogFind(Mark, "TERMINATE while a state change was in flight") ? "written" : "missing");
  KCHECK(KmdLogFind(Mark, "terminate request timed out") == NULL &&
         KmdLogFind(Mark, "X-T497 term-attempt") == NULL,
    "no timeout and no term-attempt line (timeout line %s, term-attempt line %s)",
    KmdLogFind(Mark, "terminate request timed out") ? "written" : "missing",
    KmdLogFind(Mark, "X-T497 term-attempt") ? "written" : "missing");

  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  g_SuspTermAckResume = TRUE;
  g_SuspTermInFlight = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// S3 的两种情形（主机侧复现开发板 30.26.1215.1226 的判读）：
//  - two-slots-auto（值 0x00012000：位 [15:12] = 2，自动选头两个发终止的槽）：槽号写在低字节不可靠——板上桌面那几组占着
//    CSG 0～5、kmtsmoke 的组落在 CSG 6，掩码 0x03 一次都没命中。这里把组摆在槽 4 与槽 5，两个都被丢、账里是 0x30。
//  - mask-miss（值 0x00010003：掩码写死槽 0 与槽 1）：组在槽 4，注入一次都不命中 → 没有注入行、终止照常确认、不排复位。
//    这一格钉住"读到了开关、注入点走不到"这一类在读数上长什么样（开发板 s3 的 drop-klog 就是它）。
static VOID TestTermAckDropSlotPick (BOOLEAN Auto)
{
  KmdCaseBegin(Auto ? "term-ack-drop-two-slots-auto" : "term-ack-drop-mask-miss");
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUpDoor(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut,
                                           Auto ? (T501_DROP_TERM | 0x2000u) : (T501_DROP_TERM | 0x3u), 4, 3,
                                           AckCsgDoorbell);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;

  g_PreResetNoTermMask = 0;                          // 固件每次都确认：丢的是驱动侧的判定
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[0].Group);                // 槽 4
  if (Auto) {
    KCHECK(Storage[0].Group.Slot == (LONG)T497_SLOT + 2 && Eng->CsgAckTimeoutMask == (1u << 4),
      "an automatic pick takes the first slot that asks whatever its number is (slot %ld, account 0x%02lx)",
      Storage[0].Group.Slot, Eng->CsgAckTimeoutMask);
    MatrixKill(Eng, &Storage[1].Group);              // 槽 5：第二个名额
    KCHECK(Eng->CsgAckTimeoutMask == ((1u << 4) | (1u << 5)) && KmdLogCount(Mark, "fault injection TermAckDrop") >= 2u,
      "the second pick joins the account (0x%02lx, want 0x30; %lu injection lines)", Eng->CsgAckTimeoutMask,
      KmdLogCount(Mark, "fault injection TermAckDrop"));
    // 名额（值里 [15:12] = 2）已用完：第三个发终止的槽照常按固件确认收尾，不再进账、组离槽。
    // 自动选槽的计数（位图里有几个位）若少算或多算，这一格会漂回 0x70 / 组留槽。
    MatrixKill(Eng, &Storage[2].Group);              // 槽 6：超出名额
    KCHECK(Eng->CsgAckTimeoutMask == ((1u << 4) | (1u << 5)) && Storage[2].Group.Slot < 0 &&
           Eng->Slots[6].Group == NULL,
      "past the pick quota the third requester is acknowledged as usual: account 0x%02lx (want 0x30), slot %ld (want off "
      "slot), slot group %p", Eng->CsgAckTimeoutMask, Storage[2].Group.Slot, (VOID *)Eng->Slots[6].Group);
  } else {
    KCHECK(Storage[0].Group.Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
           KmdLogFind(Mark, "fault injection TermAckDrop") == NULL,
      "a slot mask that names other slots drops nothing: the group leaves the slot (%ld), no fault (%ld), no account "
      "(0x%02lx), no injection line (%s)", Storage[0].Group.Slot, Eng->Faulted, Eng->CsgAckTimeoutMask,
      KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing");
  }
  MatrixRigDown(Dev, Storage, 4, 3);
  KmdCaseEnd();
}

// S5 的开机后静默期（render.h 的 RKG_TERMACK_ARM_DELAY_MS）：设备启动自己会拆掉上一次留在引擎上的上下文，那一笔
// TERMINATE 会把"只丢第一次"的一次性注入吃掉（开发板实测：开关在 282.442 s 读到，283.538 s 就命中了一笔，步骤等到
// 306 s 才跑）。这里摆两次杀组：第一次在静默期里（不丢、也没有重发行），把静默期起点往前挪之后再摆一次（丢第一次、
// 重发确认）。
static VOID TestTermAckDropArmDelay (VOID)
{
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev;
  PRKG_ENGINE        Eng;
  ULONG              Mark;

  KmdCaseBegin("term-ack-drop-arm-delay");
  Dev = MatrixRigUpDoor(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, T501_DROP_TERM | T501_DROP_FIRST, 4, 2,
                        AckCsgDoorbell);
  Eng = RkgEng(Dev);
  RkgHostTermAckDropArmAt(GpuNow100ns());            // 静默期从此刻算（MatrixRigUp 里把它关掉了）

  g_PreResetNoTermMask = 0;
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[0].Group);                // 静默期里的一次终止
  KCHECK(Storage[0].Group.Slot < 0 && Eng->Faulted == 0 &&
         KmdLogFind(Mark, "fault injection TermAckDrop") == NULL &&
         KmdLogFind(Mark, "terminate confirmed on retry") == NULL,
    "inside the settle window the ack is not dropped: the group leaves its slot (%ld), no fault (%ld), injection line "
    "%s, retry line %s", Storage[0].Group.Slot, Eng->Faulted,
    KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing",
    KmdLogFind(Mark, "terminate confirmed on retry") ? "written" : "missing");

  RkgHostTermAckDropArmAt(GpuNow100ns() - (ULONG64)(RKG_TERMACK_ARM_DELAY_MS + 1u) * 10000u);   // 静默期已过
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[1].Group);
  KCHECK(Storage[1].Group.Slot < 0 && Eng->Faulted == 0 &&
         KmdLogFind(Mark, "fault injection TermAckDrop") != NULL &&
         KmdLogFind(Mark, "terminate confirmed on retry #1") != NULL,
    "past the window the first attempt is dropped and the retry confirms: slot %ld, faulted %ld, injection line %s, "
    "retry line %s", Storage[1].Group.Slot, Eng->Faulted,
    KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing",
    KmdLogFind(Mark, "terminate confirmed on retry #1") ? "written" : "missing");

  MatrixRigDown(Dev, Storage, 4, 2);
  KmdCaseEnd();
}

// ---- 调度完成链、GpuRd64、看门狗、固件外壳与组释放的状态断言 ----------------------------------------------------------------
// 下面这些用例补的是审查报告里"代码执行到了、删掉函数体测试仍全绿"的盲区：主断言都落在真实状态 / 寄存器 / 回调输出上，
// 不以日志行代替（日志只作辅助）。

// 作业外壳的镜像（submit.c 的 RKG_JOB_X 私有；J 必须是第一个成员，后面的字段与 submit.c 的声明逐项相同）。
typedef struct _TEST_JOB_X {
  RKG_JOB   J;
  NTSTATUS  Error;
  PVOID     HwProgressCpuVa;
  ULONG64   HwProgressValue;
  HANDLE    hRtHwQueue;
  ULONG     HwqRingHeld;
  ULONG     HwqHeldCounted;
  ULONG     HwqRetired;
  ULONG     SysQueue;
  ULONG     SysPaging;
  PVOID     SysPrivCopy;
  ULONG     SysPrivBytes;
  ULONG     SysDmaBytes;
  ULONG64   SysStagedT0;
} TEST_JOB_X;

// group.c 的 RKG_GROUP_X 布局（G 在首、Q[] 与 TilerOom 随后）：RkgGroupReleaseDrain 用 RKG_GX 算分配基址。
typedef struct _TEST_GROUP_X {
  RKG_GROUP Group;
  RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
  ULONG     TilerOom;
} TEST_GROUP_X;

static ULONG ListEntryCount(PLIST_ENTRY Head)
{
  ULONG N = 0;

  for (PLIST_ENTRY E = Head->Flink; E != Head; E = E->Flink) {
    N++;
  }
  return N;
}

static TEST_JOB_X *TestJobAdd(RKG_QUEUE *Q, ULONG64 Seq, PRKG_FENCE_TRACK Track)
{
  TEST_JOB_X *X = (TEST_JOB_X *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);

  if (X == NULL) {
    return NULL;
  }
  X->J.Group = Q->Group;
  X->J.Queue = Q;
  X->J.Seqno = Seq;
  X->J.SubmissionFenceId = (UINT)Seq;
  X->J.Track = Track;
  X->J.Owner = RKG_JOB_OWNER_QUEUE;
  InsertTailList(&Q->InFlight, &X->J.Link);
  return X;
}

static VOID TestJobsFreeLeft(RKG_QUEUE *Q)
{
  while (!IsListEmpty(&Q->InFlight)) {
    PLIST_ENTRY E = RemoveHeadList(&Q->InFlight);

    ExFreePoolWithTag(CONTAINING_RECORD(E, RKG_JOB, Link), RKG_POOL_TAG);
  }
}

// ---- PendInvalidate 主因组 + 正常排队组（hwsch-on） ---------------------------------------------------------------
// 开发板现场（preempt-load）：组 4141 因 suspend timeout 已被驱动先杀（TERMINATED、Slot -1、Timedout、PendInvalidate 1，
// 已报 GPU_ENGINE_TIMEOUT）；约 375 ms 后系统调 ResetHwEngine。正常排队组 4170/4171 在飞、未超时未致命。
//  - 健康路径：入口已有 PendInvalidate 主因组，其余组健康、PING 正常 -> 只作废 4141 的硬件上下文，4170 保持 ACTIVE、
//    作业仍在飞、不作废、不标 Timedout。
//  - 复位路径：直接让复位核心终止正常排队组（受害表只列 4170），真凶 4141 仍只在组表里带 PendInvalidate。CulpritKnown
//    必须从组表认出它（不只查受害表），4170 判 INNOCENT，作废计划给 collateral 1。
static VOID TestHwSchPendCulpritHealthy(VOID)
{
  const HANDLE CtxKill = (HANDLE)(ULONG_PTR)0xFFFFCB898B058F41ull;
  const HANDLE CtxNorm = (HANDLE)(ULONG_PTR)0xFFFFCB898B058F70ull;
  KmdCaseBegin("hwsch-pend-culprit-healthy");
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
  RKG_GROUP *Kill = &Storage[0].Group;
  RKG_GROUP *Norm = &Storage[1].Group;
  RKG_VM     Vm[2] = {{0}};
  DXGKARG_RESETHWENGINE Reset = {0};
  ULONG mark;
  NTSTATUS St;

  EngineReady(Eng);
  Eng->EngineReset = 1;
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
  Eng->CsSlotCount = 0;
  Eng->CsgSlotsUsed = 1;
  Eng->Faulted = 0;

  Vm[0].Eng = Eng;
  Kill->Eng = Eng;
  Kill->Vm = &Vm[0];
  Kill->Wddm = TRUE;
  Kill->Handle = 4141;
  Kill->Ref = 2;
  Kill->Slot = -1;
  Kill->State = RKG_GROUP_TERMINATED;
  Kill->Timedout = TRUE;
  Kill->PendInvalidate = TRUE;
  Kill->hHwContext = CtxKill;
  InitializeListHead(&Kill->HeldList);
  InsertTailList(&Eng->WddmGroups, &Kill->WddmLink);

  Vm[1].Eng = Eng;
  Vm[1].ActiveCnt = 1;
  Norm->Eng = Eng;
  Norm->Vm = &Vm[1];
  Norm->Wddm = TRUE;
  Norm->Handle = 4170;
  Norm->Ref = 100;
  Norm->Slot = 2;
  Norm->State = RKG_GROUP_ACTIVE;
  Norm->hHwContext = CtxNorm;
  InitializeListHead(&Norm->HeldList);
  Norm->QueueCount = 1;
  Norm->Queues[0] = &Storage[1].Queues[0];
  Storage[1].Queues[0].Group = Norm;
  Storage[1].Queues[0].Index = 0;
  InitializeListHead(&Storage[1].Queues[0].Pending);
  InitializeListHead(&Storage[1].Queues[0].InFlight);
  KCHECK(TestJobAdd(Norm->Queues[0], 1, NULL) != NULL, "the normal queued group 4170 has one in-flight job");
  InsertTailList(&Eng->WddmGroups, &Norm->WddmLink);
  CsgIn[0].Req = CSF_CSG_STATE_START;
  CsgOut[0].Ack = CSF_CSG_STATE_START;
  Eng->Slots[2].In = &CsgIn[0];
  Eng->Slots[2].Out = &CsgOut[0];
  Eng->Slots[2].Group = Norm;

  mark = KmdLogMark();
  St = RkgDxgkResetHwEngine(Dev, &Reset);
  KCHECK(St == STATUS_SUCCESS && g_HoldInvCalls == 1 && g_HoldInvCtx == CtxKill && Kill->PendInvalidate == FALSE,
    "ResetHwEngine with a PendInvalidate culprit and a healthy in-flight group: status 0x%08lx, %lu callback(s) "
    "(last %p), culprit pending %u -> only the killed group is invalidated", St, g_HoldInvCalls, g_HoldInvCtx,
    (ULONG)Kill->PendInvalidate);
  KCHECK(Norm->State == RKG_GROUP_ACTIVE && Norm->Slot == 2 && Norm->PendInvalidate == 0 && Norm->Timedout == FALSE &&
         Norm->Fatal == FALSE && Norm->Innocent == FALSE && !IsListEmpty(&Norm->Queues[0]->InFlight),
    "normal queued group 4170 is untouched: state %lu (want ACTIVE), slot %ld (want 2), pending %u, timedout %u, fatal %u, "
    "innocent %u, in-flight list empty %u", Norm->State, Norm->Slot, (ULONG)Norm->PendInvalidate, (ULONG)Norm->Timedout,
    (ULONG)Norm->Fatal, (ULONG)Norm->Innocent, (ULONG)IsListEmpty(&Norm->Queues[0]->InFlight));
  KCHECK(KmdLogFind(mark, "1 PendInvalidate culprit group(s) killed earlier by the driver, firmware healthy and every other "
                          "group healthy: 1 normal in-flight victim(s) are kept running") != NULL &&
         KmdLogFind(mark, "group 4170") == NULL,
    "the healthy path logs that the normal in-flight group is kept running and never mentions terminating group 4170");

  RkgHwqWinAbandonAll(Dev, "end of test case");
  TestJobsFreeLeft(Norm->Queues[0]);
  RemoveEntryList(&Norm->WddmLink);
  RemoveEntryList(&Kill->WddmLink);
  Dev->Iface.DxgkCbInvalidateHwContext = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestHwSchPendCulpritResetPath(VOID)
{
  const HANDLE CtxKill = (HANDLE)(ULONG_PTR)0xFFFFCB898B058F41ull;
  const HANDLE CtxGood = (HANDLE)(ULONG_PTR)0xFFFFCB898B058F70ull;
  KmdCaseBegin("hwsch-pend-culprit-reset-collateral");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage[2] = {0};
  RKG_GROUP *Kill = &Storage[0].Group;
  RKG_GROUP *Good = &Storage[1].Group;
  RKG_VM     Vm[2] = {{0}};
  RKG_ER_VICTIM_OUT Vic = {0};
  RKG_HWQ_INV_PLAN InvPlan = {0};
  ULONG Victims[1] = { 4170 };
  ULONG mark, Done;
  LONG AckFailSlot = -1;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Eng->HwSchActive = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckCsgDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Eng->CsgSlotCount = 8;
  Eng->CsSlotCount = 0;
  Eng->CsgSlotsUsed = 1;
  Eng->Faulted = 0;

  Vm[0].Eng = Eng;
  Kill->Eng = Eng;
  Kill->Vm = &Vm[0];
  Kill->Wddm = TRUE;
  Kill->Handle = 4141;
  Kill->Ref = 2;
  Kill->Slot = -1;
  Kill->State = RKG_GROUP_TERMINATED;
  Kill->Timedout = TRUE;
  Kill->PendInvalidate = TRUE;
  Kill->hHwContext = CtxKill;
  InitializeListHead(&Kill->HeldList);
  InsertTailList(&Eng->WddmGroups, &Kill->WddmLink);

  Vm[1].Eng = Eng;
  Vm[1].ActiveCnt = 1;
  Good->Eng = Eng;
  Good->Vm = &Vm[1];
  Good->Wddm = TRUE;
  Good->Handle = 4170;
  Good->Ref = 100;
  Good->Slot = 2;
  Good->State = RKG_GROUP_ACTIVE;
  Good->hHwContext = CtxGood;
  InitializeListHead(&Good->HeldList);
  Good->QueueCount = 1;
  Good->Queues[0] = &Storage[1].Queues[0];
  Storage[1].Queues[0].Group = Good;
  Storage[1].Queues[0].Index = 0;
  InitializeListHead(&Storage[1].Queues[0].Pending);
  InitializeListHead(&Storage[1].Queues[0].InFlight);
  KCHECK(TestJobAdd(Good->Queues[0], 1, NULL) != NULL, "group 4170 has one in-flight job");
  InsertTailList(&Eng->WddmGroups, &Good->WddmLink);
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  Eng->Slots[2].In = &CsgIn;
  Eng->Slots[2].Out = &CsgOut;
  Eng->Slots[2].Group = Good;

  // 复位核心的受害组终止（调用约定：HwGate 独占 + SchedLock）：受害表只有正常排队组 4170；
  // 已 TERMINATED、带 PendInvalidate 的 4141 不在受害表里，只在组表里。
  mark = KmdLogMark();
  RkgHwGateExclusive(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Done = RkgSchedTerminateVictimsLocked(Eng, Victims, 1, &AckFailSlot, &Vic, 1);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(Done == 1 && AckFailSlot == -1 && Vic.Group == 4170,
    "the reset core terminated the listed normal group 4170: done %lu, ack fail slot %ld, victim %lu", Done, AckFailSlot,
    Vic.Group);
  KCHECK(Good->State == RKG_GROUP_DEAD && Good->Timedout == TRUE && Good->Innocent == TRUE && Vic.Innocent == 1,
    "verdicts: healthy queued group 4170 is INNOCENT because the PendInvalidate culprit 4141 is in the group table "
    "(state %lu, timedout %u, innocent %u, Vic.Innocent %u)", Good->State, (ULONG)Good->Timedout, (ULONG)Good->Innocent,
    Vic.Innocent);
  (VOID)RkgHwqResetInvalidatePlan(RKG_HWQ_RESET_SRC_OS, 1u, 1u, Vic.Innocent, &InvPlan);
  KCHECK(InvPlan.Action == RKG_HWQ_RESET_CTX_INVALIDATE && InvPlan.Collateral == 1u &&
         InvPlan.Reason == RKG_HWQ_INV_R_COLLATERAL,
    "invalidate plan for group 4170: action %u (want invalidate), collateral %u (want 1), reason %u",
    InvPlan.Action, InvPlan.Collateral, InvPlan.Reason);
  KCHECK(KmdLogFind(mark, "engine-reset group 4170 CSG 2: aborted") != NULL,
    "the per-group reset line marks group 4170 as aborted (innocent)");

  RemoveEntryList(&Kill->WddmLink);
  RemoveEntryList(&Good->WddmLink);
  Eng->Slots[2].Group = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- KMD-PWR-RTPM:hwsch-on F0 -> F1 下电切换窗口：RkgEngineQueryInfo 与 TILER_HEAP Escape 等待切换完成 ----------------
// 切换工作项持 CtlLock 做完整个下电（引擎 SUSPENDED、RtpmOff 1、rundown 先收后重开，6～20 ms）。窗口内两入口必须等 CtlLock
// 再判一次放行：切换完 rundown 重开时 Query 返回 GPU_INFO、TILER_HEAP_DESTROY 成功销毁之前建的堆；真实设备停止/不可恢复
// （OFF/LOST、D3 的 SUSPENDED 而 RtpmOff 0）不等、按原码返回 STATUS_INVALID_DEVICE_STATE。
typedef struct {
  PRKG_ENGINE Eng;
  NTSTATUS    St;
  ULONG       Size;
  struct rkgpu_panthor_gpu_info Info;
  KEVENT      Started;
  KEVENT      Done;
} RTPM_QUERY_CALL;

static VOID RtpmQueryThread(PVOID P)
{
  RTPM_QUERY_CALL *c = (RTPM_QUERY_CALL *)P;

  KeSetEvent(&c->Started, 0, FALSE);
  c->St = RkgEngineQueryInfo(c->Eng, RKGPU_PANTHOR_DEV_QUERY_GPU_INFO, &c->Info, sizeof(c->Info), &c->Size);
  KeSetEvent(&c->Done, 0, FALSE);
}

typedef struct {
  PGPU_DEVICE Dev;
  DXGKARG_ESCAPE Esc;
  UCHAR Buf[96];
  NTSTATUS St;
  KEVENT Started;
  KEVENT Done;
} RTPM_ESC_CALL;

static VOID RtpmEscThread(PVOID P)
{
  RTPM_ESC_CALL *c = (RTPM_ESC_CALL *)P;

  KeSetEvent(&c->Started, 0, FALSE);
  c->St = RkgDxgkEscape(c->Dev, &c->Esc);
  KeSetEvent(&c->Done, 0, FALSE);
}

static NTSTATUS APIENTRY FakeResvRtpm(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARGCB_RESERVEGPUVIRTUALADDRESSRANGE Args)
{
  UNREFERENCED_PARAMETER(hAdapter);
  if (Args->SizeInBytes != RKG_RESV_SIZE || Args->AllowUserModeMapping != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  Args->StartVirtualAddress = 0x200000ull;
  return STATUS_SUCCESS;
}

static VOID RtpmEscPackTilerHeapDestroy(RTPM_ESC_CALL *c, HANDLE hDevice, ULONG Handle)
{
  rkgpu_esc_hdr *Hdr = (rkgpu_esc_hdr *)c->Buf;
  struct rkgpu_panthor_tiler_heap_destroy *D;

  RtlZeroMemory(c->Buf, sizeof(c->Buf));
  Hdr->magic = RKGPU_ESC_MAGIC;
  Hdr->abi = RKGPU_WDDM_ABI_VERSION;
  Hdr->code = RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY;
  Hdr->args_size = (ULONG)sizeof(*D);
  Hdr->total_size = RKGPU_ESC_ARGS_OFFSET + Hdr->args_size;
  D = (struct rkgpu_panthor_tiler_heap_destroy *)(c->Buf + RKGPU_ESC_ARGS_OFFSET);
  D->handle = Handle;
  D->pad = 0;
  RtlZeroMemory(&c->Esc, sizeof(c->Esc));
  c->Esc.hDevice = hDevice;
  c->Esc.pPrivateDriverData = c->Buf;
  c->Esc.PrivateDriverDataSize = Hdr->total_size;
}

static VOID TestRtpmEntryWaitSwitch(VOID)
{
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  DXGKARG_CREATEPROCESS Cp;
  DXGKARG_CREATEDEVICE Cd;
  HANDLE hProc = NULL;
  HANDLE hDev = NULL;
  RTPM_QUERY_CALL Q;
  RTPM_ESC_CALL E, ERefuse;
  UCHAR CreateBuf[96];
  rkgpu_esc_hdr *Hdr = (rkgpu_esc_hdr *)CreateBuf;
  struct rkgpu_panthor_tiler_heap_create *Hc;
  DXGKARG_ESCAPE Esc;
  NTSTATUS St, St2;
  PVOID tq, te;
  LARGE_INTEGER To;
  ULONG mark;

  KmdCaseBegin("rtpm-entry-wait-switch");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  ExReInitializeRundownProtection(&Eng->Rundown);    // START 之后 rundown 重开（主机跳过 START 直接置 READY）
  Dev->Eng->GpuInfo.gpu_id = 0x3588u;
  Dev->Eng->GpuInfo.l2_features = 0x07120306u;
  Dev->Eng->BoQuotaBytes = 64ull << 20;               // 主机上物理内存度量很小：给建堆留足配额（128 KiB + 8 KiB 上下文）
  Dev->Eng->RtpmOff = 0;
  Dev->Iface.DxgkCbReserveGpuVirtualAddressRange = FakeResvRtpm;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;

  RtlZeroMemory(&Cp, sizeof(Cp));
  Cp.hDxgkProcess = (HANDLE)(ULONG_PTR)0x7400;
  St = RkgDxgkCreateProcess(Dev, &Cp);
  hProc = Cp.hKmdProcess;
  RtlZeroMemory(&Cd, sizeof(Cd));
  Cd.hKmdProcess = hProc;
  St2 = NT_SUCCESS(St) ? RkgDxgkCreateDevice(Dev, &Cd) : St;
  hDev = Cd.hDevice;
  KCHECK(NT_SUCCESS(St) && NT_SUCCESS(St2) && hDev != NULL,
    "CreateProcess 0x%08lx (hKmdProcess %p), CreateDevice 0x%08lx (hDevice %p)", St, hProc, St2, hDev);

  // 先在 READY 下建一个 tiler 堆，供切换窗口内的 TILER_HEAP_DESTROY 销毁
  RtlZeroMemory(CreateBuf, sizeof(CreateBuf));
  Hdr->magic = RKGPU_ESC_MAGIC;
  Hdr->abi = RKGPU_WDDM_ABI_VERSION;
  Hdr->code = RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE;
  Hdr->args_size = (ULONG)sizeof(*Hc);
  Hdr->total_size = RKGPU_ESC_ARGS_OFFSET + Hdr->args_size;
  Hc = (struct rkgpu_panthor_tiler_heap_create *)(CreateBuf + RKGPU_ESC_ARGS_OFFSET);
  Hc->vm_id = 0;
  Hc->initial_chunk_count = 1;
  Hc->chunk_size = 128u * 1024u;
  Hc->max_chunks = 64;
  Hc->target_in_flight = 65535;
  RtlZeroMemory(&Esc, sizeof(Esc));
  Esc.hDevice = hDev;
  Esc.pPrivateDriverData = CreateBuf;
  Esc.PrivateDriverDataSize = Hdr->total_size;
  St = RkgDxgkEscape(Dev, &Esc);
  KCHECK(NT_SUCCESS(St) && Hdr->status == 0 && Hc->handle == 0,
    "TILER_HEAP_CREATE while engine READY: outer 0x%08lx, hdr status 0x%08x, handle %u", St, Hdr->status, Hc->handle);

  // 进入 F0 -> F1 下电切换窗口：引擎 SUSPENDED、RtpmOff 1、rundown 已收掉；另一线程持 CtlLock（下电进行中）
  InterlockedExchange(&Eng->RtpmOff, 1);
  InterlockedExchange(&Eng->State, RKGPU_ENGINE_SUSPENDED);
  ExWaitForRundownProtectionRelease(&Eng->Rundown);
  RkgLockAcquire(&Dev->CtlLock);

  RtlZeroMemory(&Q, sizeof(Q));
  Q.Eng = Eng;
  KeInitializeEvent(&Q.Started, NotificationEvent, FALSE);
  KeInitializeEvent(&Q.Done, NotificationEvent, FALSE);
  RtlZeroMemory(&E, sizeof(E));
  E.Dev = Dev;
  RtpmEscPackTilerHeapDestroy(&E, hDev, Hc->handle);
  KeInitializeEvent(&E.Started, NotificationEvent, FALSE);
  KeInitializeEvent(&E.Done, NotificationEvent, FALSE);
  mark = KmdLogMark();
  tq = kshim_thread_start(RtpmQueryThread, &Q);
  te = kshim_thread_start(RtpmEscThread, &E);
  To.QuadPart = -10LL * 1000 * 5000;
  NTSTATUS qs = KeWaitForSingleObject(&Q.Started, Executive, KernelMode, FALSE, &To);
  NTSTATUS es = KeWaitForSingleObject(&E.Started, Executive, KernelMode, FALSE, &To);
  To.QuadPart = -10LL * 1000 * 100;
  NTSTATUS qd = KeWaitForSingleObject(&Q.Done, Executive, KernelMode, FALSE, &To);
  NTSTATUS ed = KeWaitForSingleObject(&E.Done, Executive, KernelMode, FALSE, &To);
  KCHECK(qs == STATUS_SUCCESS && es == STATUS_SUCCESS && qd == STATUS_TIMEOUT && ed == STATUS_TIMEOUT,
    "both entries are inside the power-off switch window (rundown closed, CtlLock held): Query %s, TILER_HEAP %s within 100 ms "
    "(they wait for the switch instead of failing immediately)", (qd == STATUS_TIMEOUT) ? "waited" : "returned",
    (ed == STATUS_TIMEOUT) ? "waited" : "returned");

  // 切换完成：rundown 重开（引擎仍 SUSPENDED、RtpmOff 1，RkgEngineRtpmRundownOpen 的做法），再放 CtlLock
  RkgEngineRtpmRundownOpen(Dev);
  RkgLockRelease(&Dev->CtlLock);
  kshim_thread_join(tq);
  kshim_thread_join(te);
  KCHECK(Q.St == STATUS_SUCCESS && Q.Size == sizeof(Q.Info) && Q.Info.gpu_id == 0x3588u && Q.Info.l2_features == 0x07120306u,
    "RkgEngineQueryInfo waited for the switch and then succeeded: status 0x%08lx, size %lu, gpu_id 0x%x, l2_features 0x%x",
    Q.St, Q.Size, Q.Info.gpu_id, Q.Info.l2_features);
  KCHECK(NT_SUCCESS(E.St) && ((rkgpu_esc_hdr *)E.Buf)->status == 0,
    "TILER_HEAP_DESTROY waited for the switch and then destroyed the heap: outer 0x%08lx, hdr status 0x%08x", E.St,
    ((rkgpu_esc_hdr *)E.Buf)->status);
  KCHECK(KmdLogFind(mark, "query entry refused after waiting") == NULL &&
         KmdLogFind(mark, "for the runtime power switch (CtlLock") == NULL,
    "neither entry wrote a refusal after the switch completed");

  // 真实设备停止/不可恢复：OFF 与 LOST（rundown 已收掉、RtpmOff 1）不等，仍按原码 STATUS_INVALID_DEVICE_STATE 拒绝
  RtlZeroMemory(&ERefuse, sizeof(ERefuse));
  ERefuse.Dev = Dev;
  {
    static const ULONG States[2] = { RKGPU_ENGINE_OFF, RKGPU_ENGINE_LOST };
    for (ULONG i = 0; i < 2; i++) {
      ULONG Size = 0;
      struct rkgpu_panthor_gpu_info GInfo;

      InterlockedExchange(&Eng->State, (LONG)States[i]);
      ExWaitForRundownProtectionRelease(&Eng->Rundown);
      St = RkgEngineQueryInfo(Eng, RKGPU_PANTHOR_DEV_QUERY_GPU_INFO, &GInfo, sizeof(GInfo), &Size);
      KCHECK(St == STATUS_INVALID_DEVICE_STATE,
        "RkgEngineQueryInfo with engine state %lu (stopped/unrecoverable), rundown closed: status 0x%08lx (want "
        "STATUS_INVALID_DEVICE_STATE, no wait)", States[i], St);
      RtpmEscPackTilerHeapDestroy(&ERefuse, hDev, 0);
      St = RkgDxgkEscape(Dev, &ERefuse.Esc);
      KCHECK(NT_SUCCESS(St) && ((rkgpu_esc_hdr *)ERefuse.Buf)->status == (int32_t)STATUS_INVALID_DEVICE_STATE,
        "TILER_HEAP_DESTROY with engine state %lu (stopped/unrecoverable), rundown closed: outer 0x%08lx, hdr status 0x%08x "
        "(want STATUS_INVALID_DEVICE_STATE, no wait)", States[i], St, ((rkgpu_esc_hdr *)ERefuse.Buf)->status);
      ExReInitializeRundownProtection(&Eng->Rundown);
    }
  }

  if (hDev != NULL) {
    (VOID)RkgDxgkDestroyDevice(hDev);
  }
  if (hProc != NULL) {
    (VOID)RkgDxgkDestroyProcess(Dev, hProc);
  }
  Dev->Iface.DxgkCbReserveGpuVirtualAddressRange = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->HwOn = FALSE;
  Dev->HwState = RK3588GPU_HW_OFF;
  InterlockedExchange(&Eng->RtpmOff, 0);
  EngineReady(Eng);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static ULONG MonitoredFenceNotifies(VOID)
{
  ULONG N = 0;

  for (ULONG i = 0; i < KmdNotifyCount(); i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);

    if (d && d->InterruptType == DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED) {
      N++;
    }
  }
  return N;
}

static BOOLEAN MmioHasReadValue(ULONG64 Pa, ULONG64 Value)
{
  for (ULONG i = 0; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);

    if (e && !e->Write && e->Pa == Pa && e->Value == Value) {
      return TRUE;
    }
  }
  return FALSE;
}

static LONG MmioFindWriteValue(ULONG64 Pa, ULONG64 Value, ULONG From)
{
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);

    if (e && e->Write && e->Pa == Pa && e->Value == Value) {
      return (LONG)i;
    }
  }
  return -1;
}

// 公共共享段布局：GLB 控制区、GLB input/output、3 个 CSG（各 8 条 CS）的控制与接口页，全部落在 0x20000 字节内。
static UCHAR g_SchedShared[0x20000];

static VOID ShW32(ULONG Off, ULONG Val)
{
  *(volatile ULONG *)(g_SchedShared + Off) = Val;
}

static VOID SchedSharedSetup(VOID)
{
  ULONG g, s;

  RtlZeroMemory(g_SchedShared, sizeof(g_SchedShared));
  ShW32(0x00, CSF_IFACE_VERSION_EXPECTED);
  ShW32(0x04, 0u);
  ShW32(0x08, CSF_MCU_SHARED_VA + 0x200u);
  ShW32(0x0C, CSF_MCU_SHARED_VA + 0x300u);
  ShW32(0x10, CSF_MIN_CSGS);
  ShW32(0x14, 0x100u);
  ShW32(0x18, 0u);
  ShW32(0x1C, 0u);
  for (g = 0; g < CSF_MIN_CSGS; g++) {
    ULONG Base = CSF_GROUP_CONTROL_OFFSET + g * 0x100u;

    ShW32(Base + 0x00u, 0u);
    ShW32(Base + 0x04u, CSF_MCU_SHARED_VA + 0x4000u + g * 0x100u);
    ShW32(Base + 0x08u, CSF_MCU_SHARED_VA + 0x4400u + g * 0x100u);
    ShW32(Base + 0x0Cu, 0u);
    ShW32(Base + 0x10u, 0u);
    ShW32(Base + 0x14u, CSF_MIN_CS_PER_CSG);
    ShW32(Base + 0x18u, 0x100u);
    for (s = 0; s < CSF_MIN_CS_PER_CSG; s++) {
      ULONG Ctl = Base + CSF_STREAM_CONTROL_OFFSET + s * 0x100u;
      ULONG Io = 0x8000u + (g * CSF_MIN_CS_PER_CSG + s) * 0x200u;

      ShW32(Ctl + 0x00u, 0u);
      ShW32(Ctl + 0x04u, CSF_MCU_SHARED_VA + Io);
      ShW32(Ctl + 0x08u, CSF_MCU_SHARED_VA + Io + 0x100u);
    }
  }
}

// 1. 完成链：syncobj seqno 控制回收。三个在途作业（两个 WDDM 带退役表项、一个硬件队列带进度栅栏）：
//    seqno = 0 不回收；seqno 到 2 回收前两个、第三个留下并续期超时；seqno 仍 2 不动；到 3 回收第三个并写进度栅栏、报完成。
static VOID TestQueueCheckCompletionRetire(VOID)
{
  KmdCaseBegin("sched-queue-check-completion-retire");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queue;
  } S = {0};
  RKG_GROUP *G = &S.Group;
  RKG_QUEUE *Q = &S.Queue;
  ULONG64   SyncPage[16] = {0};
  RKG_KBO   SyncKbo = {0};
  RKG_FENCE_TRACK Track = {0};
  __declspec(align(8)) ULONG64 ProgressFence = 0;
  volatile ULONG64 *SeqPtr;
  TEST_JOB_X *J1, *J2, *J3;
  LONG64 Jobs0;
  ULONG Mon0;
  KIRQL Irql;
  ULONG64 T0, Deadline1, Tmo;

  EngineReady(Eng);
  G->Eng = Eng;
  G->Handle = 4321;
  G->Wddm = TRUE;
  G->Ref = 4;                                        // 用例 1 + 三个作业各 1
  G->State = RKG_GROUP_ACTIVE;
  G->Slot = -1;
  InitializeListHead(&G->HeldList);
  Q->Group = G;
  Q->Index = 1;                                      // 用第 2 个 syncobj 槽，核 stride 定位
  InitializeListHead(&Q->Pending);
  InitializeListHead(&Q->InFlight);
  SyncKbo.Cpu = (volatile UCHAR *)SyncPage;
  SyncKbo.Size = sizeof(SyncPage);
  G->Syncobjs = &SyncKbo;
  Q->Deadline = 4242;
  Q->LastProgress = 111;
  Q->SuspCount = 5;
  Q->SuspSlept = 7;
  Q->JtRenews = 3;
  SeqPtr = (volatile ULONG64 *)((volatile UCHAR *)SyncKbo.Cpu + (ULONG64)Q->Index * JS_SYNCOBJ_STRIDE);
  *SeqPtr = 0;

  Track.Ref = 3;                                     // 表 1 + 两个作业各 1
  Track.Remaining = 2;
  Track.FenceId = 77;
  InitializeListHead(&Track.Link);
  J1 = TestJobAdd(Q, 1, &Track);
  J2 = TestJobAdd(Q, 2, &Track);
  J3 = TestJobAdd(Q, 3, NULL);
  if (J3 != NULL) {
    J3->HwProgressCpuVa = &ProgressFence;
    J3->HwProgressValue = 55;
  }
  KCHECK(J1 != NULL && J2 != NULL && J3 != NULL && ListEntryCount(&Q->InFlight) == 3,
    "three in-flight jobs are queued (count %lu, want 3)", ListEntryCount(&Q->InFlight));

  Jobs0 = Eng->JobsCompleted;
  Mon0 = MonitoredFenceNotifies();
  KeAcquireSpinLock(&Eng->EvtLock, &Irql);
  Eng->WakeReasons = 0;
  KeReleaseSpinLock(&Eng->EvtLock, Irql);
  KeClearEvent(&Eng->SchedWake);

  KCHECK(RkgQueueCheckCompletionLocked(Eng, Q) == FALSE && ListEntryCount(&Q->InFlight) == 3 &&
         Eng->JobsCompleted == Jobs0 && Q->Deadline == 4242,
    "seqno 0 retires nothing: queue_check FALSE, %lu job(s) left, completed %lld, deadline %llu (want 3 left, completed %lld, "
    "deadline 4242)", ListEntryCount(&Q->InFlight), (long long)Eng->JobsCompleted, (unsigned long long)Q->Deadline,
    (long long)Jobs0);

  *SeqPtr = 2;
  T0 = kshim_clock_now();
  Tmo = (ULONG64)Eng->JobTimeoutMs * 10000u;
  KCHECK(RkgQueueCheckCompletionLocked(Eng, Q) == TRUE && ListEntryCount(&Q->InFlight) == 1 &&
         Eng->JobsCompleted == Jobs0 + 2 && Track.Remaining == 0 && Track.Ref == 1 &&
         (Eng->WakeReasons & RKG_WAKE_FENCE) != 0 && KeReadStateEvent(&Eng->SchedWake) != 0 &&
         Q->Deadline != 0 && Q->Deadline != 4242 && Q->LastProgress >= T0 &&
         Q->SuspCount == 0 && Q->SuspSlept == 0 && Q->JtRenews == 0 &&
         ProgressFence == 0 && Q->HwqLastDone == 0,
    "seqno 2 retires the two WDDM jobs and leaves the HW-queue job: queue_check TRUE, %lu left, completed %lld (want %lld), "
    "track remaining %ld (want 0), ref %ld (want 1), wake 0x%lx, done-queue deadline %llu",
    ListEntryCount(&Q->InFlight), (long long)Eng->JobsCompleted, (long long)(Jobs0 + 2), Track.Remaining, Track.Ref,
    Eng->WakeReasons, (unsigned long long)Q->Deadline);
  Deadline1 = Q->Deadline;

  KCHECK(RkgQueueCheckCompletionLocked(Eng, Q) == FALSE && ListEntryCount(&Q->InFlight) == 1 &&
         Eng->JobsCompleted == Jobs0 + 2 && Q->Deadline == Deadline1,
    "seqno still 2 retires nothing more: queue_check FALSE, %lu left, completed %lld, deadline %llu (unchanged)",
    ListEntryCount(&Q->InFlight), (long long)Eng->JobsCompleted, (unsigned long long)Q->Deadline);

  *SeqPtr = 3;
  KCHECK(RkgQueueCheckCompletionLocked(Eng, Q) == TRUE && IsListEmpty(&Q->InFlight) && Q->Deadline == 0 &&
         Eng->JobsCompleted == Jobs0 + 3 && Q->HwqLastDone == 55 && ProgressFence == 55 &&
         MonitoredFenceNotifies() == Mon0 + 1,
    "seqno 3 retires the HW-queue job: queue_check TRUE, list empty %u, deadline %llu (want 0), completed %lld (want %lld), "
    "progress fence %llu / last-done %lld (want 55), MONITORED_FENCE_SIGNALED %lu (want %lu)",
    (ULONG)IsListEmpty(&Q->InFlight), (unsigned long long)Q->Deadline, (long long)Eng->JobsCompleted,
    (long long)(Jobs0 + 3), (unsigned long long)ProgressFence, (long long)Q->HwqLastDone, MonitoredFenceNotifies(), Mon0 + 1);
  KCHECK(RkgQueueCheckCompletionLocked(Eng, Q) == TRUE && Q->Deadline == 0,
    "empty queue still reports progress and keeps deadline 0 (deadline %llu)", (unsigned long long)Q->Deadline);

  TestJobsFreeLeft(Q);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 2. GpuRd64 与 engine.c 的硬件属性读取：三个 PRESENT 寄存器的低/高 32 位都非 0，跑 RkgEngineStart（主机上系统线程桩失败，
//    但属性读取与接口映射在它之前）后核对 Eng->GpuInfo 的 64 位值与寄存器逐位相等。
static VOID TestGpuRd64EngineInfo(VOID)
{
  static const ULONG64 Shader = 0x000000A5000000FFull;
  static const ULONG64 Tiler  = 0x0000005A0000003Cull;
  static const ULONG64 L2     = 0x000000C300000081ull;
  static const ULONG64 Feat   = 0x1122334455667788ull;
  KmdCaseBegin("gpu-rd64-engine-info");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  volatile UCHAR *Win;
  NTSTATUS St;
  ULONG g;

  Win = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->Regs = Win;
  Dev->RegsLen = GPU_MMIO_SIZE;
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_ID, 0x60000000u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_AS_PRESENT, 0x1FFu);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_SHADER_PRESENT, (ULONG)Shader);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_SHADER_PRESENT + 4u, (ULONG)(Shader >> 32));
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_TILER_PRESENT, (ULONG)Tiler);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_TILER_PRESENT + 4u, (ULONG)(Tiler >> 32));
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_PRESENT, (ULONG)L2);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_PRESENT + 4u, (ULONG)(L2 >> 32));
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_FEATURES, (ULONG)Feat);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_FEATURES + 4u, (ULONG)(Feat >> 32));

  SchedSharedSetup();
  Dev->Fw.Shared = (volatile ULONG *)g_SchedShared;
  Dev->Fw.SharedSize = sizeof(g_SchedShared);
  Dev->Fw.IfaceReady = TRUE;
  RtlZeroMemory(&Dev->Fw.Glb, sizeof(Dev->Fw.Glb));
  Dev->Fw.Glb.Version = CSF_IFACE_VERSION_EXPECTED;
  Dev->Fw.Glb.GroupNum = CSF_MIN_CSGS;
  Dev->Fw.Glb.GroupStride = 0x100u;
  Dev->Fw.Glb.StreamNum = CSF_MIN_CS_PER_CSG;
  Dev->Fw.Glb.StreamStride = 0x100u;
  Dev->Fw.Glb.CsFeatures = 0x0803u;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->HwOn = TRUE;

  KCHECK(GpuRd64(Dev, GPU_SHADER_PRESENT) == Shader && GpuRd64(Dev, GPU_TILER_PRESENT) == Tiler &&
         GpuRd64(Dev, GPU_L2_PRESENT) == L2 && GpuRd64(Dev, GPU_FEATURES) == Feat,
    "GpuRd64 reads both halves: shader %016llx, tiler %016llx, l2 %016llx, features %016llx",
    (unsigned long long)GpuRd64(Dev, GPU_SHADER_PRESENT), (unsigned long long)GpuRd64(Dev, GPU_TILER_PRESENT),
    (unsigned long long)GpuRd64(Dev, GPU_L2_PRESENT), (unsigned long long)GpuRd64(Dev, GPU_FEATURES));

  St = RkgEngineStart(Dev);
  KCHECK(St == STATUS_INSUFFICIENT_RESOURCES && Eng->State == RKGPU_ENGINE_OFF,
    "engine start reaches hardware probe then fails on the host thread stub: status 0x%08lx (want 0x%08lx), state %ld",
    St, STATUS_INSUFFICIENT_RESOURCES, Eng->State);
  KCHECK(Eng->GpuInfo.shader_present == Shader && Eng->GpuInfo.tiler_present == Tiler &&
         Eng->GpuInfo.l2_present == L2 && Eng->GpuInfo.gpu_features == Feat &&
         Eng->GpuInfo.shader_present == GpuRd64(Dev, GPU_SHADER_PRESENT) &&
         Eng->GpuInfo.tiler_present == GpuRd64(Dev, GPU_TILER_PRESENT) &&
         Eng->GpuInfo.l2_present == GpuRd64(Dev, GPU_L2_PRESENT) &&
         Eng->GpuInfo.as_present == 0x1FFu,
    "engine GPU info matches the 64-bit registers bit for bit: shader %016llx (want %016llx), tiler %016llx (want %016llx), "
    "l2 %016llx (want %016llx), features %016llx (want %016llx), as_present %08x",
    (unsigned long long)Eng->GpuInfo.shader_present, (unsigned long long)Shader,
    (unsigned long long)Eng->GpuInfo.tiler_present, (unsigned long long)Tiler,
    (unsigned long long)Eng->GpuInfo.l2_present, (unsigned long long)L2,
    (unsigned long long)Eng->GpuInfo.gpu_features, (unsigned long long)Feat, Eng->GpuInfo.as_present);
  KCHECK(MmioHasReadValue(GPU_MMIO_PHYS + GPU_SHADER_PRESENT + 4u, (ULONG)(Shader >> 32)) &&
         MmioHasReadValue(GPU_MMIO_PHYS + GPU_TILER_PRESENT + 4u, (ULONG)(Tiler >> 32)) &&
         MmioHasReadValue(GPU_MMIO_PHYS + GPU_L2_PRESENT + 4u, (ULONG)(L2 >> 32)),
    "the high 32-bit words of SHADER/TILER/L2_PRESENT were actually read from the MMIO window");

  for (g = 0; g < Eng->CsgSlotCount && g < RKG_MAX_CSG_SLOTS; g++) {
    Eng->Slots[g].In = NULL;
    Eng->Slots[g].Out = NULL;
    Eng->Slots[g].Group = NULL;
  }
  Eng->CsgSlotCount = 0;
  Eng->CsSlotCount = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.Shared = NULL;
  Dev->Fw.SharedSize = 0;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 3. 看门狗定时器：由生产路径 RkgEngineResume（SUSPENDED → READY）布置 RkgWatchdogStart；读 kshim 定时器表的到期字段核对
//    到期时刻；推进到点前 1 us 不触发，到点触发 DPC 置 RKG_WAKE_WATCHDOG；再布置后 RkgWatchdogStop 取消，之后推进不再触发。
static VOID TestWatchdogTimer(VOID)
{
  KmdCaseBegin("watchdog-timer-arm-cancel");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG64 Due = 0, T0, Expect;
  NTSTATUS St;
  KIRQL Irql;

  KCHECK(kshim_sched_next_due(&Due) == FALSE,
    "before any engine start/resume no kshim timer is armed (due %llu)", (unsigned long long)Due);

  Eng->State = RKGPU_ENGINE_SUSPENDED;
  Eng->WatchdogMs = RKG_WATCHDOG_MS;
  Dev->HwOn = FALSE;
  T0 = kshim_clock_now();
  St = RkgEngineResume(Dev);
  Expect = T0 + (ULONG64)RKG_WATCHDOG_MS * 10000u;
  KCHECK(NT_SUCCESS(St) && Eng->State == RKGPU_ENGINE_READY && kshim_sched_next_due(&Due) == TRUE && Due == Expect,
    "RkgEngineResume arms the watchdog: status 0x%08lx, state %ld (want READY %u), armed due %llu (want %llu = now + %lu ms)",
    St, Eng->State, RKGPU_ENGINE_READY, (unsigned long long)Due, (unsigned long long)Expect, RKG_WATCHDOG_MS);

  KeAcquireSpinLock(&Eng->EvtLock, &Irql);
  Eng->WakeReasons = 0;
  KeReleaseSpinLock(&Eng->EvtLock, Irql);
  kshim_clock_advance_us((ULONG64)RKG_WATCHDOG_MS * 1000u - 1u);
  KCHECK(kshim_sched_next_due(&Due) == TRUE && Due == Expect && (Eng->WakeReasons & RKG_WAKE_WATCHDOG) == 0,
    "1 us before due the watchdog is still armed and has not fired: armed due %llu, wake 0x%lx",
    (unsigned long long)Due, Eng->WakeReasons);
  kshim_clock_advance_us(2);
  KCHECK(kshim_sched_next_due(&Due) == FALSE && (Eng->WakeReasons & RKG_WAKE_WATCHDOG) != 0,
    "at due the timer fires and its DPC wakes the scheduler (WATCHDOG bit): armed %u, wake 0x%lx (want bit 0x%x)",
    (ULONG)kshim_sched_next_due(&Due), Eng->WakeReasons, RKG_WAKE_WATCHDOG);

  T0 = kshim_clock_now();
  RkgWatchdogStart(Eng);
  Expect = T0 + (ULONG64)RKG_WATCHDOG_MS * 10000u;
  KCHECK(kshim_sched_next_due(&Due) == TRUE && Due == Expect,
    "direct RkgWatchdogStart re-arms at now + %lu ms: due %llu (want %llu)",
    RKG_WATCHDOG_MS, (unsigned long long)Due, (unsigned long long)Expect);
  RkgWatchdogStop(Eng);
  KCHECK(kshim_sched_next_due(&Due) == FALSE,
    "RkgWatchdogStop cancels the armed timer: armed %u (want 0)", (ULONG)kshim_sched_next_due(&Due));
  (VOID)KeCancelTimer(&Eng->Watchdog);               // 变异自证时 Stop 为空也不让用例末尾报定时器泄漏
  KeAcquireSpinLock(&Eng->EvtLock, &Irql);
  Eng->WakeReasons = 0;
  KeReleaseSpinLock(&Eng->EvtLock, Irql);
  kshim_clock_advance_us((ULONG64)RKG_WATCHDOG_MS * 1000u + 10u);
  KCHECK((Eng->WakeReasons & RKG_WAKE_WATCHDOG) == 0,
    "after stop the cancelled watchdog never fires: wake 0x%lx (want no WATCHDOG bit)", Eng->WakeReasons);

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 4. 固件优先级重排：槽 1 LOW、槽 2 HIGH、槽 4 MEDIUM 在槽，杀槽 6 的组触发 RkgSchedFwPrioReorderLocked；
//    断言写进各槽 CSG Input 的 EndpointReq 优先级域与 G->FwPrio 都是排序后的值（13/15/14）。
static VOID TestFwPrioReorder(VOID)
{
  static const ULONG Slots[4] = { 1, 2, 4, 6 };
  static const UCHAR Prio[4] = { RKGPU_PANTHOR_GROUP_PRIORITY_LOW, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH,
                                 RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH };
  static const UCHAR Cur[4] = { 6, 5, 11, 10 };
  static const UCHAR Want[3] = { 13, 15, 14 };
  KmdCaseBegin("sched-fw-prio-reorder");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT  GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT  CsgIn[4] = {{0}};
  CSF_CSG_OUTPUT CsgOut[4] = {{0}};
  T501_GROUP_STORAGE Storage[4] = {0};
  RKG_VM Vm[4] = {{0}};
  ULONG i;
  ULONG PrioBefore;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Eng->FwPrioReorder = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckCsgDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Fw.Glb.Version = 0;                           // < 4.0：32 位 EndpointReq
  Dev->TermAckDrop = 0;
  Dev->TermAckDropUsed = FALSE;
  RkgSchedResetTermAckDrop();
  RkgHostTermAckDropArmAt(0);
  Eng->CsgSlotCount = 8;
  Eng->CsSlotCount = 0;
  Eng->CsgSlotsUsed = 4;
  Eng->Faulted = 0;
  Eng->CsgAckTimeoutMask = 0;
  PrioBefore = (ULONG)Eng->WStat.PrioReorders;

  for (i = 0; i < 4; i++) {
    RKG_GROUP *G = &Storage[i].Group;

    Vm[i].Eng = Eng;
    G->Eng = Eng;
    G->Vm = &Vm[i];
    G->Wddm = TRUE;
    G->Handle = 4200u + i;
    G->Ref = 2;
    G->Slot = (LONG)Slots[i];
    G->State = RKG_GROUP_ACTIVE;
    G->Prio = Prio[i];
    G->FwPrio = Cur[i];
    G->QueueCount = 0;
    InitializeListHead(&G->HeldList);
    InsertTailList(&Eng->WddmGroups, &G->WddmLink);
    CsgIn[i].Req = CSF_CSG_STATE_START;
    CsgOut[i].Ack = CSF_CSG_STATE_START;
    Eng->Slots[Slots[i]].In = &CsgIn[i];
    Eng->Slots[Slots[i]].Out = &CsgOut[i];
    Eng->Slots[Slots[i]].Group = G;
  }

  MatrixKill(Eng, &Storage[3].Group);                // 槽 6 的 HIGH 离槽 → 其余三槽重排

  KCHECK(Storage[3].Group.State == RKG_GROUP_TERMINATED && Storage[3].Group.Slot < 0 &&
         Eng->Slots[Slots[3]].Group == NULL && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0,
    "the group on slot 6 is terminated and unbound without fault: state %lu, slot %ld, slot-group %p, faulted %ld, account 0x%lx",
    Storage[3].Group.State, Storage[3].Group.Slot, (VOID *)Eng->Slots[Slots[3]].Group, Eng->Faulted,
    Eng->CsgAckTimeoutMask);
  for (i = 0; i < 3; i++) {
    ULONG Ink = (CsgIn[i].Req & CSF_CSG_STATE_MASK);
    ULONG Ack = (CsgOut[i].Ack & CSF_CSG_STATE_MASK);

    KCHECK(((CsgIn[i].EndpointReq & CSF_CSG_EP_REQ_PRIORITY_MASK) >> 28) == Want[i] &&
           Storage[i].Group.FwPrio == Want[i] &&
           ((CsgIn[i].Req & CSF_CSG_ENDPOINT_CONFIG) == (CsgOut[i].Ack & CSF_CSG_ENDPOINT_CONFIG)) && Ink == Ack,
      "CSG %lu (prio %u) gets firmware priority %lu: EndpointReq %08lx -> %lu (want %lu), FwPrio %u, req %08lx ack %08lx",
      Slots[i], (ULONG)Prio[i], (ULONG)Want[i], CsgIn[i].EndpointReq,
      (CsgIn[i].EndpointReq & CSF_CSG_EP_REQ_PRIORITY_MASK) >> 28, (ULONG)Want[i],
      (ULONG)Storage[i].Group.FwPrio, CsgIn[i].Req, CsgOut[i].Ack);
  }
  KCHECK((ULONG)Eng->WStat.PrioReorders == PrioBefore + 1u,
    "one reorder was counted: PrioReorders %ld (want %lu)", (LONG)Eng->WStat.PrioReorders, PrioBefore + 1u);

  for (i = 0; i < 4; i++) {
    Eng->Slots[Slots[i]].Group = NULL;
    Eng->Slots[Slots[i]].In = NULL;
    Eng->Slots[Slots[i]].Out = NULL;
    if (Storage[i].Group.Slot >= 0 || i == 3) {
      RemoveEntryList(&Storage[i].Group.WddmLink);
    }
  }
  Eng->CsgSlotsUsed = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 5. RkgGroupReleaseDrain：两个组按引用归零进释放链（RKG_WAKE_RELEASE），drain 后链空、Eng->Groups 与池占用回到分配前。
static TEST_GROUP_X *TestGroupAlloc(PRKG_ENGINE Eng, ULONG Handle)
{
  TEST_GROUP_X *X = (TEST_GROUP_X *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);

  if (X == NULL) {
    return NULL;
  }
  X->Group.Eng = Eng;
  X->Group.Handle = Handle;
  X->Group.Ref = 1;
  X->Group.Slot = -1;
  X->Group.State = RKG_GROUP_CREATED;
  X->Group.Band = 0xFFu;
  X->Group.QueueCount = 1;
  X->Group.Queues[0] = &X->Queues[0];
  InitializeListHead(&X->Group.HeldList);
  InitializeListHead(&X->Group.WddmLink);
  InitializeListHead(&X->Group.ReleaseLink);
  X->Queues[0].Group = &X->Group;
  X->Queues[0].Index = 0;
  InitializeListHead(&X->Queues[0].Pending);
  InitializeListHead(&X->Queues[0].InFlight);
  InterlockedIncrement(&Eng->Groups);
  return X;
}

static VOID TestGroupReleaseDrain(VOID)
{
  KmdCaseBegin("sched-group-release-drain");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  TEST_GROUP_X *X1, *X2;
  LONG Groups0 = InterlockedCompareExchange(&Eng->Groups, 0, 0);
  ULONG Out0 = kshim_mem_outstanding();
  KIRQL Irql;

  KeAcquireSpinLock(&Eng->EvtLock, &Irql);
  Eng->WakeReasons = 0;
  KeReleaseSpinLock(&Eng->EvtLock, Irql);
  X1 = TestGroupAlloc(Eng, 4401);
  X2 = TestGroupAlloc(Eng, 4402);
  KCHECK(X1 != NULL && X2 != NULL && InterlockedCompareExchange(&Eng->Groups, 0, 0) == Groups0 + 2 &&
         IsListEmpty(&Eng->GroupRelease),
    "two groups allocated and counted: Groups %ld (want %ld), release list empty %u",
    (LONG)Eng->Groups, Groups0 + 2, (ULONG)IsListEmpty(&Eng->GroupRelease));

  if (X1 != NULL) {
    RkgGroupPut(&X1->Group);
  }
  if (X2 != NULL) {
    RkgGroupPut(&X2->Group);
  }
  KCHECK(X1 != NULL && X2 != NULL && X1->Group.Ref == 0 && X2->Group.Ref == 0 &&
         ListEntryCount(&Eng->GroupRelease) == 2 && (Eng->WakeReasons & RKG_WAKE_RELEASE) != 0,
    "both groups queued on release with the wake bit: count %lu (want 2), refs %ld/%ld, wake 0x%lx",
    ListEntryCount(&Eng->GroupRelease), (X1 != NULL) ? X1->Group.Ref : -1, (X2 != NULL) ? X2->Group.Ref : -1,
    Eng->WakeReasons);

  RkgGroupReleaseDrain(Eng);
  KCHECK(IsListEmpty(&Eng->GroupRelease) && InterlockedCompareExchange(&Eng->Groups, 0, 0) == Groups0 &&
         kshim_mem_outstanding() == Out0,
    "drain frees both groups: release list empty %u, Groups %ld (want %ld), pool blocks %lu (want %lu)",
    (ULONG)IsListEmpty(&Eng->GroupRelease), (LONG)Eng->Groups, Groups0, kshim_mem_outstanding(), Out0);
  if (!IsListEmpty(&Eng->GroupRelease)) {            // 变异自证时也不留泄漏
    while (!IsListEmpty(&Eng->GroupRelease)) {
      PLIST_ENTRY E = RemoveHeadList(&Eng->GroupRelease);
      RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, ReleaseLink);

      InterlockedDecrement(&Eng->Groups);
      ExFreePoolWithTag(G, RKG_POOL_TAG);
    }
  }
  RkgGroupReleaseDrain(Eng);
  KCHECK(IsListEmpty(&Eng->GroupRelease) && InterlockedCompareExchange(&Eng->Groups, 0, 0) == Groups0,
    "a second drain is a no-op: Groups %ld (want %ld), release list empty %u",
    (LONG)Eng->Groups, Groups0, (ULONG)IsListEmpty(&Eng->GroupRelease));

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// RkgGroupVmUnlinked 的 SUSPEND 确认门铃：把 CSG Out->Ack 写成与该槽 In->Req 相同的状态域。
static BOOLEAN AckSuspendDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_ENGINE Eng;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa != GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    return FALSE;
  }
  Eng = RkgEng(Dev);
  if (Dev->Fw.GlbIn != NULL && Dev->Fw.GlbOut != NULL) {
    Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;
  }
  for (ULONG s = 0; s < Eng->CsgSlotCount && s < RKG_MAX_CSG_SLOTS; s++) {
    volatile CSF_CSG_INPUT  *In = Eng->Slots[s].In;
    volatile CSF_CSG_OUTPUT *Out = Eng->Slots[s].Out;

    if (In == NULL || Out == NULL) {
      continue;
    }
    if ((In->Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND) {
      Out->Ack = In->Req;
    }
  }
  return FALSE;
}

// 6. RkgGroupInFlight 与脱链处理：挂一个在途作业 → RkgGroupVmUnlinked 判 KEEP_BUSY（组留槽、不发 SUSPEND）；
//    摘掉作业 → 判 SUSPEND，确认后离槽（Slot < 0、State SUSPENDED）。这一路把 RkgGroupInFlight 的 TRUE/FALSE 两侧都走到。
static VOID TestGroupInFlight(VOID)
{
  KmdCaseBegin("sched-group-in-flight-unlink");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  CSF_GLB_INPUT  GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT  CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  T501_GROUP_STORAGE Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_QUEUE *Q = &Storage.Queues[0];
  RKG_VM Vm = {0};
  RKG_JOB Job = {0};
  ULONG Suspended = 0, KeptBusy = 0, KeptOther = 0;
  ULONG SuspBefore;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckSuspendDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->TermAckDrop = 0;
  Dev->TermAckDropUsed = FALSE;
  RkgSchedResetTermAckDrop();
  RkgHostTermAckDropArmAt(0);
  Eng->CsgSlotCount = 8;
  Eng->CsSlotCount = 0;
  Eng->CsgSlotsUsed = 1;
  Eng->Faulted = 0;
  SuspBefore = (ULONG)Eng->WStat.Suspends;

  Vm.Eng = Eng;
  Vm.Id = 4242;
  Vm.AsId = 3;
  Vm.ActiveCnt = 0;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4390;
  G->Ref = 2;
  G->Slot = 2;
  G->State = RKG_GROUP_ACTIVE;
  G->QueueCount = 1;
  G->Queues[0] = Q;
  InitializeListHead(&G->HeldList);
  Q->Group = G;
  Q->Index = 0;
  InitializeListHead(&Q->Pending);
  InitializeListHead(&Q->InFlight);
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  Eng->Slots[2].In = &CsgIn;
  Eng->Slots[2].Out = &CsgOut;
  Eng->Slots[2].Group = G;

  Job.Group = G;
  Job.Queue = Q;
  Job.Seqno = 1;
  Job.Owner = RKG_JOB_OWNER_QUEUE;
  InsertTailList(&Q->InFlight, &Job.Link);

  RkgGroupVmUnlinked(Eng, &Vm, &Suspended, &KeptBusy, &KeptOther);
  KCHECK(KeptBusy == 1 && Suspended == 0 && KeptOther == 0 && G->Slot == 2 && G->State == RKG_GROUP_ACTIVE &&
         (CsgIn.Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START &&
         kshim_mmio_find_write(GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID), 0, 0) < 0,
    "with one job in flight the unlink keeps the group busy: busy %lu, suspended %lu, other %lu, slot %ld, state %lu, "
    "no doorbell write", KeptBusy, Suspended, KeptOther, G->Slot, G->State);

  RemoveEntryList(&Job.Link);
  InitializeListHead(&Job.Link);
  kshim_mmio_trace_clear();
  RkgGroupVmUnlinked(Eng, &Vm, &Suspended, &KeptBusy, &KeptOther);
  KCHECK(Suspended == 1 && KeptBusy == 0 && KeptOther == 0 && G->Slot < 0 && G->State == RKG_GROUP_SUSPENDED &&
         Eng->Slots[2].Group == NULL && (CsgIn.Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         (ULONG)Eng->WStat.Suspends == SuspBefore + 1u &&
         kshim_mmio_find_write(GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID), 0, 0) >= 0,
    "with no job in flight the unlink suspends the group: suspended %lu, busy %lu, other %lu, slot %ld, state %lu, "
    "slot group %p, req %08lx, suspends %ld",
    Suspended, KeptBusy, KeptOther, G->Slot, G->State, (VOID *)Eng->Slots[2].Group, CsgIn.Req,
    (LONG)Eng->WStat.Suspends);

  Eng->Slots[2].Group = NULL;
  Eng->Slots[2].In = NULL;
  Eng->Slots[2].Out = NULL;
  Eng->CsgSlotsUsed = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 7. RkgGroupSuspRequested：在槽且有挂起发起位为 TRUE；无发起位、不在槽、槽上不是本组都为 FALSE。
static VOID TestGroupSuspRequested(VOID)
{
  KmdCaseBegin("sched-group-susp-requested");
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  RKG_GROUP G = {0};
  RKG_GROUP Other = {0};
  BOOLEAN R0, R1, R2, R3, R4;

  G.Eng = Eng;
  G.Slot = 3;
  G.State = RKG_GROUP_ACTIVE;
  Eng->CsgSlotCount = 8;
  Eng->Slots[3].Group = &G;
  Eng->Slots[3].Susp.Origin = 0;
  R0 = RkgGroupSuspRequested(&G);
  Eng->Slots[3].Susp.Origin = RKG_SUSP_OS;
  R1 = RkgGroupSuspRequested(&G);
  Eng->Slots[3].Susp.Origin = 0;
  R2 = RkgGroupSuspRequested(&G);
  Eng->Slots[3].Susp.Origin = RKG_SUSP_UNLINK;
  Eng->Slots[3].Group = &Other;                      // 槽上的组不是它
  R3 = RkgGroupSuspRequested(&G);
  Eng->Slots[3].Group = &G;
  G.Slot = -1;                                       // 不在槽
  R4 = RkgGroupSuspRequested(&G);
  KCHECK(R0 == FALSE && R1 == TRUE && R2 == FALSE && R3 == FALSE && R4 == FALSE,
    "RkgGroupSuspRequested tracks the slot record of this group: origin 0 %u (want 0), OS origin %u (want 1), "
    "cleared %u (want 0), other group on slot %u (want 0), off slot %u (want 0)",
    (ULONG)R0, (ULONG)R1, (ULONG)R2, (ULONG)R3, (ULONG)R4);

  Eng->Slots[3].Group = NULL;
  Eng->Slots[3].In = NULL;
  Eng->Slots[3].Out = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 8. GpuSetHwOn 与 GpuArmWait：经同步例程路径翻转 HwOn（中断已连接），重复设置幂等；GpuArmWait 只清指定中断线的指定位并清事件。
static VOID TestHwSetOnAndArmWait(VOID)
{
  KmdCaseBegin("hw-set-hwon-arm-wait");
  PGPU_DEVICE Dev = SchedDevAdd();
  BOOLEAN Ok;
  ULONG OtherSeen = 0x1234u, OtherPending = 0x5678u;

  Dev->HwOn = FALSE;
  Dev->IrqConnected = TRUE;
  GpuSetHwOn(Dev, TRUE);
  Ok = (Dev->HwOn != FALSE);
  KCHECK(Ok, "GpuSetHwOn(TRUE) through the sync routine sets HwOn (HwOn %u)", (ULONG)Dev->HwOn);
  GpuSetHwOn(Dev, TRUE);
  KCHECK(Dev->HwOn != FALSE, "GpuSetHwOn(TRUE) again is idempotent (HwOn %u)", (ULONG)Dev->HwOn);
  GpuSetHwOn(Dev, FALSE);
  KCHECK(Dev->HwOn == FALSE, "GpuSetHwOn(FALSE) clears HwOn (HwOn %u)", (ULONG)Dev->HwOn);
  GpuSetHwOn(Dev, FALSE);
  KCHECK(Dev->HwOn == FALSE, "GpuSetHwOn(FALSE) again is idempotent (HwOn %u)", (ULONG)Dev->HwOn);
  Dev->IrqConnected = FALSE;
  GpuSetHwOn(Dev, TRUE);
  KCHECK(Dev->HwOn != FALSE, "GpuSetHwOn(TRUE) without IRQ sets HwOn directly (HwOn %u)", (ULONG)Dev->HwOn);

  Dev->Irq[RK3588GPU_IRQ_JOB].Seen = 0x80000003u;
  Dev->Irq[RK3588GPU_IRQ_JOB].Pending = 0x80000001u;
  Dev->Irq[RK3588GPU_IRQ_GPU].Seen = OtherSeen;
  Dev->Irq[RK3588GPU_IRQ_GPU].Pending = OtherPending;
  KeSetEvent(&Dev->IrqEvent, IO_NO_INCREMENT, FALSE);
  GpuArmWait(Dev, RK3588GPU_IRQ_JOB, JOB_INT_GLOBAL_IF);
  KCHECK((ULONG)Dev->Irq[RK3588GPU_IRQ_JOB].Seen == 3u && (ULONG)Dev->Irq[RK3588GPU_IRQ_JOB].Pending == 1u &&
         (ULONG)Dev->Irq[RK3588GPU_IRQ_GPU].Seen == OtherSeen &&
         (ULONG)Dev->Irq[RK3588GPU_IRQ_GPU].Pending == OtherPending &&
         KeReadStateEvent(&Dev->IrqEvent) == 0,
    "GpuArmWait clears only the requested bits and the event: JOB seen %08lx pending %08lx (want 00000003 / 00000001), "
    "GPU seen %08lx pending %08lx (unchanged), IrqEvent %ld (want 0)",
    (ULONG)Dev->Irq[RK3588GPU_IRQ_JOB].Seen, (ULONG)Dev->Irq[RK3588GPU_IRQ_JOB].Pending,
    (ULONG)Dev->Irq[RK3588GPU_IRQ_GPU].Seen, (ULONG)Dev->Irq[RK3588GPU_IRQ_GPU].Pending,
    KeReadStateEvent(&Dev->IrqEvent));

  Dev->HwOn = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static ULONG g_PollHookCalls;

static VOID PollHitHook(VOID)
{
  g_PollHookCalls++;
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_STATUS, 0x5u);
}

// 9. GpuPoll32（命中 / 延时后命中 / 超时）与 GpuGpuSuspend（Fast 路径成功下电与 L2 卡住超时）。
static VOID TestHwPoll32AndSuspend(VOID)
{
  KmdCaseBegin("hw-poll32-gpu-suspend");
  PGPU_DEVICE Dev = SchedDevAdd();
  ULONG Last = 0;
  NTSTATUS St;
  LONG Idx;

  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->IrqConnected = FALSE;

  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_STATUS, 0x5u);
  St = GpuPoll32(Dev, GPU_STATUS, 0x7u, 0x5u, 1000u, &Last);
  KCHECK(St == STATUS_SUCCESS && Last == 0x5u && MmioHasReadValue(GPU_MMIO_PHYS + GPU_STATUS, 0x5u),
    "GpuPoll32 returns at once when the register matches: status 0x%08lx, last 0x%lx", St, Last);

  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_STATUS, 0x0u);
  kshim_mmio_trace_clear();
  St = GpuPoll32(Dev, GPU_STATUS, 0x1u, 0x1u, 100u, &Last);
  KCHECK(St == STATUS_IO_TIMEOUT && Last == 0x0u &&
         MmioHasReadValue(GPU_MMIO_PHYS + GPU_STATUS, 0x0u),
    "GpuPoll32 times out on a register that never matches: status 0x%08lx (want 0x%08lx), last 0x%lx",
    St, STATUS_IO_TIMEOUT, Last);

  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_STATUS, 0x0u);
  g_PollHookCalls = 0;
  kshim_delay_hook = PollHitHook;
  St = GpuPoll32(Dev, GPU_STATUS, 0x1u, 0x1u, 50000u, &Last);
  kshim_delay_hook = NULL;
  KCHECK(St == STATUS_SUCCESS && Last == 0x5u && g_PollHookCalls == 1u,
    "GpuPoll32 keeps polling and sees a value that appears during a sleep: status 0x%08lx, last 0x%lx, hook calls %lu",
    St, Last, g_PollHookCalls);

  // Fast = TRUE：L2_PWRTRANS=0、L2_READY=0，下电成功，写 GPU_L2_PWROFF、三组屏蔽 0 与 INT_CLEAR，并关 HwOn。
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_PWRTRANS, 0u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_PWRTRANS + 4u, 0u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_READY, 0u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_READY + 4u, 0u);
  kshim_mmio_trace_clear();
  Dev->HwOn = TRUE;
  Dev->Irq[RK3588GPU_IRQ_GPU].Info.Mask = 0xFFu;
  Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask = 0xFFu;
  Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask = 0xFFu;
  St = GpuGpuSuspend(Dev, TRUE);
  KCHECK(NT_SUCCESS(St) && Dev->HwOn == FALSE && Dev->Irq[RK3588GPU_IRQ_GPU].Info.Mask == 0 &&
         Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == 0 && Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask == 0 &&
         kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_L2_PWROFF, 1u, 0) >= 0 &&
         kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_INT_BASE + INT_CLEAR, 0xFFFFFFFFu, 0) >= 0 &&
         kshim_mmio_find_write(GPU_MMIO_PHYS + MMU_INT_BASE + INT_CLEAR, 0xFFFFFFFFu, 0) >= 0 &&
         kshim_mmio_find_write(GPU_MMIO_PHYS + JOB_INT_BASE + INT_CLEAR, 0xFFFFFFFFu, 0) >= 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_MASK) == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK) == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_MASK) == 0,
    "GpuGpuSuspend(Fast) powers L2 off and clears masks/shutdown flag: status 0x%08lx, HwOn %u, masks %lx/%lx/%lx, "
    "L2_PWROFF write %ld", St, (ULONG)Dev->HwOn, Dev->Irq[RK3588GPU_IRQ_GPU].Info.Mask,
    Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask, Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask,
    kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_L2_PWROFF, 1u, 0));

  // L2_PWRTRANS 卡在 1：超时，HwOn 保持（成功才关），屏蔽仍清零、INT_CLEAR 仍写。
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_PWRTRANS, 1u);
  kshim_mmio_trace_clear();
  Dev->HwOn = TRUE;
  St = GpuGpuSuspend(Dev, TRUE);
  Idx = kshim_mmio_find_write(GPU_MMIO_PHYS + GPU_L2_PWROFF, 1u, 0);
  KCHECK(St == STATUS_IO_TIMEOUT && Dev->HwOn != FALSE && Idx < 0 &&
         Dev->Irq[RK3588GPU_IRQ_GPU].Info.Mask == 0 && Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == 0 &&
         Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask == 0,
    "GpuGpuSuspend(Fast) with L2_PWRTRANS stuck times out and keeps HwOn: status 0x%08lx (want 0x%08lx), HwOn %u, "
    "L2_PWROFF write index %ld (want none)", St, STATUS_IO_TIMEOUT, (ULONG)Dev->HwOn, Idx);

  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static ULONG g_WriteCbMcuControlWrites;

static BOOLEAN McuMmioWrite(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;

  UNREFERENCED_PARAMETER(Width);
  if (Pa == GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    if (Dev != NULL && Dev->Fw.GlbIn != NULL && Dev->Fw.GlbOut != NULL) {
      Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;
    }
    kshim_mmio_poke32(GPU_MMIO_PHYS + MCU_STATUS, MCU_STATUS_HALT);
  } else if (Pa == GPU_MMIO_PHYS + MCU_CONTROL) {
    if (Value == MCU_CONTROL_DISABLE) {
      g_WriteCbMcuControlWrites++;
      kshim_mmio_poke32(GPU_MMIO_PHYS + MCU_STATUS, MCU_STATUS_DISABLED);
    }
  }
  return TRUE;
}

// 10. GpuMcuHaltAndDisable：写 GLB_HALT + 全局门铃、等 MCU_STATUS=HALT；JOB 屏蔽 0；写 MCU_CONTROL=DISABLE 并等 DISABLED。
static VOID TestFwMcuHaltAndDisable(VOID)
{
  KmdCaseBegin("fw-mcu-halt-and-disable");
  PGPU_DEVICE Dev = SchedDevAdd();
  CSF_GLB_INPUT GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  ULONG McuStatus = 0xDEADBEEFu;
  NTSTATUS St;
  LONG IdxDisable;

  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, McuMmioWrite, Dev);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask = JOB_INT_ALL;
  kshim_mmio_poke32(GPU_MMIO_PHYS + MCU_CONTROL, MCU_CONTROL_AUTO);
  kshim_mmio_poke32(GPU_MMIO_PHYS + MCU_STATUS, MCU_STATUS_ENABLED);
  g_WriteCbMcuControlWrites = 0;
  kshim_mmio_trace_clear();

  St = GpuMcuHaltAndDisable(Dev, 5u, &McuStatus);
  IdxDisable = MmioFindWriteValue(GPU_MMIO_PHYS + MCU_CONTROL, MCU_CONTROL_DISABLE, 0);
  KCHECK(St == STATUS_SUCCESS && McuStatus == MCU_STATUS_DISABLED && Dev->McuStatus == MCU_STATUS_DISABLED &&
         (GlbIn.Req & CSF_GLB_HALT) != 0 && (GlbOut.Ack & CSF_GLB_HALT) != 0 &&
         Dev->Fw.IfaceReady == FALSE && Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_MASK) == 0 &&
         IdxDisable >= 0 && g_WriteCbMcuControlWrites == 1u &&
         MmioFindWriteValue(GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID), 1u, 0) >= 0 &&
         MmioHasReadValue(GPU_MMIO_PHYS + MCU_STATUS, MCU_STATUS_HALT) &&
         MmioHasReadValue(GPU_MMIO_PHYS + MCU_STATUS, MCU_STATUS_DISABLED),
    "GpuMcuHaltAndDisable halts and disables the MCU: status 0x%08lx, out status %lu (want %u), Dev->McuStatus %lu, "
    "GLB req/ack %08lx/%08lx, IfaceReady %u, JOB mask %08lx, DISABLE write idx %ld, control writes %lu",
    St, McuStatus, MCU_STATUS_DISABLED, Dev->McuStatus, GlbIn.Req, GlbOut.Ack, (ULONG)Dev->Fw.IfaceReady,
    Dev->Irq[RK3588GPU_IRQ_JOB].Info.Mask, IdxDisable, g_WriteCbMcuControlWrites);

  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static BOOLEAN FwReloadMmioWrite(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  ULONG Raw;

  UNREFERENCED_PARAMETER(Width);
  if (Pa == GPU_MMIO_PHYS + GPU_CMD) {
    if (Value == GPU_FLUSH_CLEAN_INV) {
      Raw = kshim_mmio_peek32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT);
      kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT, Raw | GPU_IRQ_CLEAN_CACHES_COMPLETED);
    }
  } else if (Pa == GPU_MMIO_PHYS + GPU_INT_BASE + INT_CLEAR) {
    Raw = kshim_mmio_peek32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT);
    kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT, Raw & ~(ULONG)Value);
  } else if (Pa == GPU_MMIO_PHYS + JOB_INT_BASE + INT_CLEAR) {
    Raw = kshim_mmio_peek32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_RAWSTAT);
    kshim_mmio_poke32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_RAWSTAT, Raw & ~(ULONG)Value);
  } else if (Pa == GPU_MMIO_PHYS + MCU_CONTROL) {
    if (Value == MCU_CONTROL_AUTO) {
      Raw = kshim_mmio_peek32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_RAWSTAT);
      kshim_mmio_poke32(GPU_MMIO_PHYS + MCU_STATUS, MCU_STATUS_ENABLED);
      kshim_mmio_poke32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_RAWSTAT, Raw | JOB_INT_GLOBAL_IF);
    }
  } else if (Pa == GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    if (Dev != NULL && Dev->Fw.GlbIn != NULL && Dev->Fw.GlbOut != NULL) {
      Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;
    }
  }
  return TRUE;
}

// ---- 高优先级后到短组抢走占核长组的 status_ep_cur -------------------------------------------------------------------
// 后到的高优先级短组抢走低优先级占核长组的 status_ep_cur 时，占核长组呈 EpCurrent == 0，但它的 CS 呈
// BlockedReason == RESOURCE (5) 且 StatusScoreboards != 0。它仍在执行/持端点（RkgJobTimeoutCsExecuting）：
//  - 长组自己到期：执行位非 0 → 抢占探测（RKG_JT_EXP_PROBE 写 SUSPEND 请求，不确认即 PL-ESC 升级终止）；
//  - 等资源的短组到期：RkgSchedTimeoutEndpointOwnerLocked 把长组认作端点拥有者（EpOtherHeld = 1）→ 资源续期
//    （RKG_JT_EXP_RENEW_RES，PL-YIELD 的 renewres），不连坐双杀。
// 这里直接调 jobtimeout.h 的纯判定与 submit.c 的主机导出版 RkgHostSchedTimeoutExpiry / RkgHostSchedEndpointOwner。
extern uint32_t RkgHostSchedTimeoutExpiry (PRKG_ENGINE Eng, ULONG Slot, ULONG q, ULONG64 Now, ULONG64 Tmo);
extern uint32_t RkgHostSchedEndpointOwner (PRKG_ENGINE Eng, ULONG Slot, ULONG64 Now, ULONG64 Tmo, ULONG *Group, ULONG *EpCur,
                                           ULONG *EpHeld);
extern VOID RkgHostSchedCheckTimeouts (PRKG_ENGINE Eng);

typedef struct _JT_ENDPOINT_SLOT {
  RKG_GROUP       G;
  RKG_QUEUE       Q[2];
  RKG_JOB         J;
  CSF_CS_INPUT    CsIn[2];
  CSF_CS_OUTPUT   CsOut[2];
  SCHED_FAKE_PROC F;
} JT_ENDPOINT_SLOT;

static VOID
TestJobTimeoutTakenEndpoint (VOID)
{
  static JT_ENDPOINT_SLOT S[2];
  static CSF_GLB_INPUT    GlbIn;
  static CSF_GLB_OUTPUT   GlbOut;
  static CSF_CSG_INPUT    CsgIn[2];
  static CSF_CSG_OUTPUT   CsgOut[2];
  RKG_JT_EXPIRY_IN In;
  PGPU_DEVICE      Dev;
  PRKG_ENGINE      Eng;
  ULONG64          Now, Tmo = 20000000ull;
  uint32_t         Plan, Owner;
  ULONG            Grp = 0, Cur = 1, Held = 0, Mark, g, q;

  KmdCaseBegin("jobtimeout-taken-endpoint");        // 先起用例再建设备：kshim 在 case begin 时清空锁记录
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Eng->HwSchActive = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  RtlZeroMemory(&GlbIn, sizeof GlbIn);
  RtlZeroMemory(&GlbOut, sizeof GlbOut);

  // 1. 纯判定：被抢走端点的 RESOURCE + scoreboard 非 0 是执行/持端点；旧口径不受影响
  KCHECK(RkgJobTimeoutCsExecuting(RKG_JT_BLOCKED_RESOURCE, 0x33u, 0u) == 1u,
    "status_ep_cur 0 but blocked reason 5 (RESOURCE) and scoreboards 00000033 -> the CS is still executing / holds the endpoint");
  KCHECK(RkgJobTimeoutCsExecuting(RKG_JT_BLOCKED_RESOURCE, 0u, 0u) == 0u,
    "status_ep_cur 0 and scoreboards 0 (no deferred work) -> not executing");
  KCHECK(RkgJobTimeoutCsExecuting(RKG_JT_BLOCKED_SYNC_WAIT, 0x33u, 0u) == 0u,
    "status_ep_cur 0 and blocked reason 3 (SYNC_WAIT) -> not executing");
  KCHECK(RkgJobTimeoutCsExecuting(RKG_JT_BLOCKED_RESOURCE, 0x33u, 0x4u) == 0u,
    "an endpoint is assigned and the CS waits for a resource (reason 5) -> not executing (old rule unchanged)");
  KCHECK(RkgJobTimeoutGroupHoldsEndpoint(0u, 0x02u, 0x02u) == 1u && RkgJobTimeoutGroupHoldsEndpoint(0u, 0u, 0x02u) == 0u &&
         RkgJobTimeoutGroupHoldsEndpoint(0x04u, 0u, 0u) == 1u,
    "group holds endpoint: status_ep_cur 0 with executing bit in flight -> held; executing 0 -> not held; status_ep_cur 4 -> held");

  // 2. 纯判定：长组自己被抢态到期 → 探测；等资源短组遇到“被抢走端点但持端点”的另一个组 → 资源续期；端点 0 且未标持端点仍杀组
  memset(&In, 0, sizeof In);
  In.HwSch = 1u;
  In.Queue = 1u;
  In.QueueCount = 2u;
  In.InFlight = 0x2u;
  In.ExecQueues = 0x2u;
  In.Fresh = 1u;
  In.GateOk = 1u;
  In.DueReason = RKG_JT_BLOCKED_RESOURCE;
  KCHECK(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_PROBE,
    "the group itself whose endpoint was taken away (executing 0x2) -> preemption probe instead of kill");
  In.StatusPending = 1u;
  KCHECK(RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_WAIT, "STATUS_UPDATE in flight -> wait one round (probe not sent yet)");
  In.StatusPending = 0u;
  In.ExecQueues = 0u;
  In.EpOtherGroup = 4860u;
  In.EpOtherCurrent = 0u;
  In.EpOtherHeld = 1u;
  In.EpOtherProgress = 1u;
  KCHECK(RkgJobTimeoutResWait(&In) == 1u && RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_RENEW_RES,
    "a short group waiting for the resource, another group holds the endpoint with status_ep_cur taken away (held) -> RENEW_RES");
  In.EpOtherHeld = 0u;
  KCHECK(RkgJobTimeoutResWait(&In) == 0u && RkgJobTimeoutExpiryPlan(&In) == RKG_JT_EXP_KILL,
    "no endpoint and not marked as held (old inputs) -> still killed (no false positive)");

  // 3. 槽 4 = 等资源的短组（4850）：自身没有 CS 在执行，status_ep_cur 4；槽 5 = 被抢走端点的占核长组（4860）：
  //    status_ep_cur 0，CS 1 blocked reason 5 (RESOURCE) + scoreboards 0x33，按新判据刷新出的执行位与在飞队列相交（0x2）。
  Now = GpuNow100ns();
  for (g = 0; g < 2; g++) {
    RKG_GROUP *G = &S[g].G;

    RtlZeroMemory(&S[g], sizeof S[g]);
    RtlZeroMemory(&CsgIn[g], sizeof CsgIn[g]);
    RtlZeroMemory(&CsgOut[g], sizeof CsgOut[g]);
    FakeProcInit(&S[g].F, Eng);
    G->Eng = Eng;
    G->Vm = &S[g].F.Vm;
    G->Wddm = TRUE;
    G->Handle = 4850u + 10u * g;
    G->Ref = 1;
    G->Slot = (LONG)(4u + g);
    G->KeepSlot = -1;
    G->State = RKG_GROUP_ACTIVE;
    G->QueueCount = 2;
    G->StatusSyncAt = Now;
    G->SlotStart = Now - 1u;                         // 位图是在这次上槽之后刷新的（Fresh）
    InitializeListHead(&G->HeldList);
    InitializeListHead(&G->WddmLink);
    for (q = 0; q < 2; q++) {
      RKG_QUEUE *Q = &S[g].Q[q];

      Q->Group = G;
      Q->Index = q;
      Q->LastProgress = Now;
      Q->Deadline = Now - 1u;
      InitializeListHead(&Q->Pending);
      InitializeListHead(&Q->InFlight);
      G->Queues[q] = Q;
      Eng->Slots[4u + g].CsIn[q] = &S[g].CsIn[q];
      Eng->Slots[4u + g].CsOut[q] = &S[g].CsOut[q];
    }
    InitializeListHead(&S[g].J.Link);
    InsertTailList(&S[g].Q[1].InFlight, &S[g].J.Link);   // 队列 1 有未完成作业（InFlight = 0x2）
    Eng->CsgSlotCount = 6;
    Eng->Slots[4u + g].Group = G;
    Eng->Slots[4u + g].In = &CsgIn[g];
    Eng->Slots[4u + g].Out = &CsgOut[g];
  }
  Eng->CsgSlotsUsed = 2;
  CsgOut[0].StatusEndpointCurrent = 0x4u;            // 短组占着端点
  CsgOut[1].StatusEndpointCurrent = 0u;              // 长组的 status_ep_cur 被高优先级短组抢走
  S[0].CsOut[1].StatusBlockedReason = RKG_JT_BLOCKED_RESOURCE;
  S[0].CsOut[1].StatusScoreboards = 0u;
  S[0].G.ExecQueues = 0u;
  S[1].CsOut[1].StatusBlockedReason = RKG_JT_BLOCKED_RESOURCE;
  S[1].CsOut[1].StatusScoreboards = 0x33u;
  S[1].G.ExecQueues = 0x2u;
  S[0].Q[1].JtResRenews = 0u;
  S[0].G.JtRenewAt = 0u;

  Grp = 0u;
  Cur = 1u;
  Held = 0u;
  Owner = RkgHostSchedEndpointOwner(Eng, 4u, Now, Tmo, &Grp, &Cur, &Held);
  KCHECK(Owner == 1u && Grp == 4860u && Cur == 0u && Held == 1u,
    "endpoint owner across slots: found %u group %u (want 4860) status_ep_cur %08x (want 0) held %u (want 1) old driver found none",
    Owner, Grp, Cur, Held);

  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Plan = RkgHostSchedTimeoutExpiry(Eng, 4u, 1u, Now, Tmo);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(Plan == RKG_JT_EXP_RENEW_RES && S[0].Q[1].JtResRenews == 1u && S[0].G.JtRenewAt == Now &&
         S[0].Q[1].Deadline == Now + Tmo &&
         KmdLogFind(Mark, "resource renewal 1 of 6 of this queue") != NULL &&
         KmdLogFind(Mark, "group 4860 on a slot holds the endpoint (status_ep_cur 00000000)") != NULL,
    "short group 4850 waiting for the endpoint renews once behind group 4860: plan %u (want %u RENEW_RES), renews %lu (want 1), "
    "renewAt %llu (want %llu), deadline %llu (want %llu)", Plan, RKG_JT_EXP_RENEW_RES, S[0].Q[1].JtResRenews,
    (unsigned long long)S[0].G.JtRenewAt, (unsigned long long)Now, (unsigned long long)S[0].Q[1].Deadline,
    (unsigned long long)(Now + Tmo));
  KCHECK(Eng->Slots[5].Susp.Origin == RKG_SUSP_ROTATE && Eng->Slots[5].Susp.SentAt != 0u &&
         (Eng->Slots[5].In->Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         S[1].G.KeepSlot == RKG_JT_KEEP_FAIR_HOLD && Eng->WStat.Rotates == 1 &&
         Eng->WddmGroups.Blink == &S[1].G.WddmLink,
    "same-tier endpoint holder group 4860 (CSG 5) is yielded by the RENEW_RES fallback: origin %02lx sent at %llu, "
    "CSG req %08x (state %u want SUSPEND), keep slot %ld (want %ld), rotates %ld (want 1), chain tail %u",
    Eng->Slots[5].Susp.Origin, (unsigned long long)Eng->Slots[5].Susp.SentAt, Eng->Slots[5].In->Req,
    (Eng->Slots[5].In->Req & CSF_CSG_STATE_MASK), S[1].G.KeepSlot, RKG_JT_KEEP_FAIR_HOLD,
    (LONG)Eng->WStat.Rotates, S[1].G.Handle);

  // 长组不再持端点（执行位 0）：认不出端点拥有者，短组照旧杀组（旧口径的防假阳性）
  S[1].G.ExecQueues = 0u;
  KCHECK(RkgHostSchedEndpointOwner(Eng, 4u, Now, Tmo, &Grp, &Cur, &Held) == 0u &&
         RkgHostSchedTimeoutExpiry(Eng, 4u, 1u, Now + 1u, Tmo) == RKG_JT_EXP_KILL,
    "no executing bit in flight on group 4860 -> no endpoint owner, the waiting short group is still killed");
  // 清掉上一步兜底让出留下的槽 5 挂起请求与占位，第 4 步按原现场从 START/无请求开始。
  Eng->Slots[5].Susp.Origin = 0u;
  Eng->Slots[5].Susp.SentAt = 0u;
  Eng->Slots[5].Susp.HeldAt = 0u;
  S[1].G.KeepSlot = -1;
  CsgIn[1].Req = 0u;
  CsgOut[1].Ack = 0u;

  // 4. 占核长组 4860 自己被抢态到期：执行位非 0、挂起门开（预留区已链接）→ 发 SUSPEND 抢占探测，不杀组
  S[1].G.ExecQueues = 0x2u;
  Now = GpuNow100ns();
  S[0].G.JtRenewAt = 0u;
  S[1].G.JtRenewAt = 0u;
  S[1].G.StatusSyncAt = Now;
  S[1].G.SlotStart = Now - 1u;
  S[1].Q[1].Deadline = Now - 1u;
  S[1].Q[1].LastProgress = Now;
  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Plan = RkgHostSchedTimeoutExpiry(Eng, 5u, 1u, Now, Tmo);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(Plan == RKG_JT_EXP_PROBE && Eng->Slots[5].Susp.Origin == RKG_SUSP_PROBE &&
         Eng->Slots[5].Susp.SentAt != 0u &&
         (Eng->Slots[5].In->Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         KmdLogFind(Mark, "job timeout probe: group 4860") != NULL,
    "group 4860 whose status_ep_cur was taken away (blocked reason 5, scoreboards 00000033) triggers the preemption probe: "
    "plan %u (want %u PROBE), origin %02lx, req %08x, sentAt %llu", Plan, RKG_JT_EXP_PROBE,
    (ULONG)Eng->Slots[5].Susp.Origin, (ULONG)Eng->Slots[5].In->Req, (unsigned long long)Eng->Slots[5].Susp.SentAt);

  RemoveEntryList(&S[1].G.WddmLink);                  // 第 3 步兜底让出把它接到 WddmGroups 链上，清掉
  Eng->CsgSlotCount = 0;
  Eng->CsgSlotsUsed = 0;
  RtlZeroMemory(&Eng->Slots[4], sizeof Eng->Slots[4]);
  RtlZeroMemory(&Eng->Slots[5], sizeof Eng->Slots[5]);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 作业内 Extract 假进展、僵尸组作废、双槽状态刷新 ---------------------------------------------------------------
// 1. 组 4143：低优组作业 [0x280, 0x300) 在 t0 入环，t0 + 1585 ms 高优短组抢端点时固件把作业内 +0x28 的 Extract（0x2a8）
//    刷回；旧代码只看 Extract != LastExtract 就无条件 NoteProgress，把 Deadline 从 t0 + 2000 ms 推到 t0 + 3585 ms。
//    新判据只在 Extract 走出当前队头作业（>= RingEnd）时才算进展：t0 + 1585 ms 不续命，t0 + 2000 ms 立即发抢占探测。
// 2. 组 4166：已 TERMINATED + Timedout 的僵尸组经 RkgHwqGroupInvalidateDone 作废后必须变 DEAD 并清坏组标记，后续单罪犯
//    TDR 判定才不会再把它当 OtherBad 连坐健康组 4162。
// 3. 槽 A 进超时窗口、槽 B 未超时：任一侧 Want 时向所有活跃 CSG_START 槽发 STATUS_UPDATE，端点归属才能读到新鲜位图。

static BOOLEAN AckStatusDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_ENGINE Eng;
  ULONG       s;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa != GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    return FALSE;
  }
  Eng = RkgEng(Dev);
  Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;
  for (s = 0; s < Eng->CsgSlotCount && s < RTL_NUMBER_OF(Eng->Slots); s++) {
    if (Eng->Slots[s].In != NULL && Eng->Slots[s].Out != NULL) {
      Eng->Slots[s].Out->Ack = Eng->Slots[s].In->Req;
    }
  }
  return FALSE;
}

typedef struct _JT_IFACE_PAGE {
  CSF_RINGBUF_INPUT  In;
  UCHAR              Pad[CSF_RINGBUF_OUTPUT_OFFSET - sizeof(CSF_RINGBUF_INPUT)];
  CSF_RINGBUF_OUTPUT Out;
} JT_IFACE_PAGE;

typedef struct _JT_SCHED_SLOT {
  RKG_GROUP       Group;
  RKG_QUEUE       Queue;
  ULONG           TilerOom;
  SCHED_FAKE_PROC F;
  RKG_KBO         IfaceKbo;
  JT_IFACE_PAGE   Iface;
  CSF_CS_INPUT    CsIn;
  CSF_CS_OUTPUT   CsOut;
  CSF_CSG_INPUT   CsgIn;
  CSF_CSG_OUTPUT  CsgOut;
} JT_SCHED_SLOT;

static VOID TestJobTimeoutExtractWithinJob(VOID)
{
  static JT_SCHED_SLOT S;
  static CSF_GLB_INPUT GlbIn;
  static CSF_GLB_OUTPUT GlbOut;
  PGPU_DEVICE   Dev;
  PRKG_ENGINE   Eng;
  RKG_GROUP    *G = &S.Group;
  RKG_QUEUE    *Q = &S.Queue;
  TEST_JOB_X   *X;
  ULONG64       T0, Tmo = 20000000ull;
  ULONG         Mark;

  KmdCaseBegin("jobtimeout-extract-within-job");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Eng->HwSchActive = 1;
  Eng->JobTimeoutMs = 2000;
  Eng->StallKickMs = 0;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckStatusDoorbell, Dev);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  RtlZeroMemory(&GlbIn, sizeof GlbIn);
  RtlZeroMemory(&GlbOut, sizeof GlbOut);
  RtlZeroMemory(&S, sizeof S);
  FakeProcInit(&S.F, Eng);
  G->Eng = Eng;
  G->Vm = &S.F.Vm;
  G->Wddm = TRUE;
  G->Handle = 4143;
  G->Ref = 1;
  G->Slot = 0;
  G->KeepSlot = -1;
  G->State = RKG_GROUP_ACTIVE;
  G->QueueCount = 1;
  InitializeListHead(&G->HeldList);
  InitializeListHead(&G->WddmLink);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  Q->Group = G;
  Q->Index = 0;
  InitializeListHead(&Q->Pending);
  InitializeListHead(&Q->InFlight);
  Q->Iface = &S.IfaceKbo;
  S.IfaceKbo.Cpu = (volatile UCHAR *)&S.Iface;
  G->Queues[0] = Q;
  X = TestJobAdd(Q, 1, NULL);
  KCHECK(X != NULL, "group 4143 has one in-flight job");
  if (X == NULL) {
    RemoveEntryList(&G->WddmLink);
    Dev->Regs = NULL;
    Dev->HwOn = FALSE;
    KmdDevRemove(Dev);
    KmdCaseEnd();
    return;
  }
  X->J.RingStart = 0x280ull;
  X->J.RingEnd = 0x300ull;
  S.Iface.Out.Extract = 0x280ull;
  S.CsOut.StatusBlockedReason = 0u;
  S.CsOut.StatusScoreboards = 0x1u;
  S.CsgOut.StatusEndpointCurrent = 0x1u;
  Eng->CsgSlotCount = 1;
  Eng->Slots[0].Group = G;
  Eng->Slots[0].In = &S.CsgIn;
  Eng->Slots[0].Out = &S.CsgOut;
  Eng->Slots[0].CsIn[0] = &S.CsIn;
  Eng->Slots[0].CsOut[0] = &S.CsOut;

  T0 = GpuNow100ns();
  Q->LastExtract = 0x280ull;
  Q->LastProgress = T0;
  Q->Deadline = T0 + Tmo;
  G->SlotStart = T0 - 1u;
  G->StatusSyncAt = T0;

  // t0 + 1585 ms：固件把作业内 +0x28 的 Extract 刷回（0x280 -> 0x2a8）。仍在当前队头作业 [0x280, 0x300) 内。
  kshim_clock_advance_us(1585000);
  S.Iface.Out.Extract = 0x2a8ull;
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgHostSchedCheckTimeouts(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(Q->LastProgress == T0 && Q->Deadline == T0 + Tmo && Q->LastExtract == 0x2a8ull &&
         Eng->Slots[0].Susp.Origin == 0u,
    "Extract 0x2a8 inside head job [0x280,0x300) at t0 + 1585 ms must not renew the deadline: LastProgress %llu (want %llu), "
    "Deadline %llu (want %llu), LastExtract %llx (want 2a8), suspend origin %02lx (want 0)", (unsigned long long)Q->LastProgress,
    (unsigned long long)T0, (unsigned long long)Q->Deadline, (unsigned long long)(T0 + Tmo),
    (unsigned long long)Q->LastExtract, (unsigned long)Eng->Slots[0].Susp.Origin);

  // t0 + 2000 ms：没有走出作业的进展，到期的组立即发 RKG_SUSP_PROBE（不等到 t0 + 3585 ms）。
  kshim_clock_advance_us(415000);
  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgHostSchedCheckTimeouts(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK((Eng->Slots[0].Susp.Origin & RKG_SUSP_PROBE) != 0u && Eng->Slots[0].Susp.SentAt == T0 + Tmo &&
         (S.CsgIn.Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND && Q->LastProgress == T0 &&
         KmdLogFind(Mark, "job timeout probe: group 4143") != NULL,
    "at t0 + 2000 ms group 4143 sends RKG_SUSP_PROBE immediately: origin %02lx (want PROBE %02x), SentAt %llu (want %llu), "
    "req state %08x (want SUSPEND %u), LastProgress %llu", (unsigned long)Eng->Slots[0].Susp.Origin, RKG_SUSP_PROBE,
    (unsigned long long)Eng->Slots[0].Susp.SentAt, (unsigned long long)(T0 + Tmo), (unsigned)(S.CsgIn.Req & CSF_CSG_STATE_MASK),
    CSF_CSG_STATE_SUSPEND, (unsigned long long)Q->LastProgress);

  TestJobsFreeLeft(Q);
  RemoveEntryList(&G->WddmLink);
  Eng->Slots[0].Group = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestJobTimeoutStatusBothSlots(VOID)
{
  static JT_SCHED_SLOT S[2];
  static CSF_GLB_INPUT GlbIn;
  static CSF_GLB_OUTPUT GlbOut;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  ULONG64     Now;
  ULONG       g;

  KmdCaseBegin("jobtimeout-status-both-slots");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Eng->HwSchActive = 1;
  Eng->JobTimeoutMs = 2000;
  Eng->StallKickMs = 0;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  RtlZeroMemory(&GlbIn, sizeof GlbIn);
  RtlZeroMemory(&GlbOut, sizeof GlbOut);
  Eng->CsgSlotCount = 2;
  Now = GpuNow100ns();
  for (g = 0; g < 2; g++) {
    RKG_GROUP *G = &S[g].Group;
    RKG_QUEUE *Q = &S[g].Queue;
    TEST_JOB_X *X;

    RtlZeroMemory(&S[g], sizeof S[g]);
    FakeProcInit(&S[g].F, Eng);
    G->Eng = Eng;
    G->Vm = &S[g].F.Vm;
    G->Wddm = TRUE;
    G->Handle = 4140u + g;
    G->Ref = 1;
    G->Slot = (LONG)g;
    G->KeepSlot = -1;
    G->State = RKG_GROUP_ACTIVE;
    G->QueueCount = 1;
    InitializeListHead(&G->HeldList);
    InitializeListHead(&G->WddmLink);
    InsertTailList(&Eng->WddmGroups, &G->WddmLink);
    Q->Group = G;
    Q->Index = 0;
    InitializeListHead(&Q->Pending);
    InitializeListHead(&Q->InFlight);
    Q->Iface = &S[g].IfaceKbo;
    S[g].IfaceKbo.Cpu = (volatile UCHAR *)&S[g].Iface;
    G->Queues[0] = Q;
    X = TestJobAdd(Q, 1, NULL);
    KCHECK(X != NULL, "slot %lu has one in-flight job", g);
    if (X == NULL) {
      continue;
    }
    X->J.RingStart = 0x100ull;
    X->J.RingEnd = 0x200ull;
    S[g].Iface.Out.Extract = 0ull;
    Q->LastExtract = 0ull;
    Eng->Slots[g].Group = G;
    Eng->Slots[g].In = &S[g].CsgIn;
    Eng->Slots[g].Out = &S[g].CsgOut;
    Eng->Slots[g].CsIn[0] = &S[g].CsIn;
    Eng->Slots[g].CsOut[0] = &S[g].CsOut;
    G->SlotStart = Now - 1u;
    G->StatusSyncAt = Now;
  }
  // 槽 A（0）过了半个超时（1200 ms > 1000 ms），槽 B（1）刚有进展；两个截止时间都还没到。
  S[0].Queue.LastProgress = Now - 12000000ull;
  S[0].Queue.Deadline = Now + 8000000ull;
  S[1].Queue.LastProgress = Now;
  S[1].Queue.Deadline = Now + 20000000ull;

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgHostSchedCheckTimeouts(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK((S[0].CsgIn.Req & CSF_CSG_STATUS_UPDATE) != 0u && (S[1].CsgIn.Req & CSF_CSG_STATUS_UPDATE) != 0u &&
         S[0].Group.StatusUpdateSentAt != 0u && S[1].Group.StatusUpdateSentAt != 0u,
    "slot A in the timeout window makes the check send CSG_STATUS_UPDATE to both active slots: req A %08x (status bit %08x), "
    "req B %08x (status bit %08x), sentAt A %llu, sentAt B %llu", S[0].CsgIn.Req, S[0].CsgIn.Req & CSF_CSG_STATUS_UPDATE,
    S[1].CsgIn.Req, S[1].CsgIn.Req & CSF_CSG_STATUS_UPDATE, (unsigned long long)S[0].Group.StatusUpdateSentAt,
    (unsigned long long)S[1].Group.StatusUpdateSentAt);

  for (g = 0; g < 2; g++) {
    TestJobsFreeLeft(&S[g].Queue);
    RemoveEntryList(&S[g].Group.WddmLink);
    Eng->Slots[g].Group = NULL;
  }
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestHwSchZombieInvalidateDone(VOID)
{
  const HANDLE CtxZombie = (HANDLE)(ULONG_PTR)0xFFFFCB898B058F66ull;
  const HANDLE CtxNorm = (HANDLE)(ULONG_PTR)0xFFFFCB898B058F62ull;
  const HANDLE CtxNext = (HANDLE)(ULONG_PTR)0xFFFFCB898B058F67ull;
  KmdCaseBegin("hwsch-zombie-invalidate-done");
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
  } Storage[3] = {0};
  RKG_GROUP *Zombie = &Storage[0].Group;
  RKG_GROUP *Norm = &Storage[1].Group;
  RKG_GROUP *Next = &Storage[2].Group;
  RKG_VM     Vm[3] = {{0}};
  DXGKARG_RESETHWENGINE Reset = {0};
  ULONG mark;
  NTSTATUS St;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Eng->HwSchActive = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckCsgDoorbell, Dev);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Iface.DxgkCbInvalidateHwContext = FakeInvalidateHwContext;
  g_HoldInvSt = STATUS_SUCCESS;
  g_HoldInvCalls = 0;
  g_HoldInvCtx = NULL;
  Eng->CsgSlotCount = 8;
  Eng->CsSlotCount = 0;
  Eng->CsgSlotsUsed = 1;
  Eng->Faulted = 0;

  // 组 4166：已被驱动先杀（TERMINATED、Timedout、Fatal/FatalQueues 非 0），带 PendInvalidate 等本次 ResetHwEngine 作废。
  Vm[0].Eng = Eng;
  Zombie->Eng = Eng;
  Zombie->Vm = &Vm[0];
  Zombie->Wddm = TRUE;
  Zombie->Handle = 4166;
  Zombie->Ref = 2;
  Zombie->Slot = -1;
  Zombie->State = RKG_GROUP_TERMINATED;
  Zombie->Timedout = TRUE;
  Zombie->Fatal = TRUE;
  Zombie->FatalQueues = 1u;
  Zombie->PendInvalidate = TRUE;
  Zombie->hHwContext = CtxZombie;
  InitializeListHead(&Zombie->HeldList);
  InsertTailList(&Eng->WddmGroups, &Zombie->WddmLink);

  // 健康组 4162：在飞、未超时未致命，单罪犯保护应当一直保住它。
  Vm[1].Eng = Eng;
  Vm[1].ActiveCnt = 1;
  Norm->Eng = Eng;
  Norm->Vm = &Vm[1];
  Norm->Wddm = TRUE;
  Norm->Handle = 4162;
  Norm->Ref = 100;
  Norm->Slot = 2;
  Norm->State = RKG_GROUP_ACTIVE;
  Norm->hHwContext = CtxNorm;
  InitializeListHead(&Norm->HeldList);
  Norm->QueueCount = 1;
  Norm->Queues[0] = &Storage[1].Queues[0];
  Storage[1].Queues[0].Group = Norm;
  Storage[1].Queues[0].Index = 0;
  InitializeListHead(&Storage[1].Queues[0].Pending);
  InitializeListHead(&Storage[1].Queues[0].InFlight);
  KCHECK(TestJobAdd(Norm->Queues[0], 1, NULL) != NULL, "healthy group 4162 has one in-flight job");
  InsertTailList(&Eng->WddmGroups, &Norm->WddmLink);
  CsgIn[0].Req = CSF_CSG_STATE_START;
  CsgOut[0].Ack = CSF_CSG_STATE_START;
  Eng->Slots[2].In = &CsgIn[0];
  Eng->Slots[2].Out = &CsgOut[0];
  Eng->Slots[2].Group = Norm;

  // 第一次复位：作废僵尸组 4166 的硬件上下文；作废完成后它必须 DEAD 且坏组标记清零，健康组 4162 保持 ACTIVE。
  mark = KmdLogMark();
  St = RkgDxgkResetHwEngine(Dev, &Reset);
  KCHECK(St == STATUS_SUCCESS && g_HoldInvCalls == 1 && g_HoldInvCtx == CtxZombie &&
         Zombie->PendInvalidate == FALSE && Zombie->State == RKG_GROUP_DEAD && Zombie->Timedout == FALSE &&
         Zombie->Fatal == FALSE && Zombie->FatalQueues == 0u &&
         Norm->State == RKG_GROUP_ACTIVE && Norm->Slot == 2 && !IsListEmpty(&Norm->Queues[0]->InFlight),
    "invalidating zombie group 4166 makes it DEAD with no bad-group flags: status 0x%08lx, calls %lu ctx %p, pending %u, "
    "state %lu (want DEAD %u), timedout %u, fatal %u, fatalQueues %lu, healthy 4162 state %lu slot %ld in-flight empty %u",
    St, g_HoldInvCalls, g_HoldInvCtx, (ULONG)Zombie->PendInvalidate, Zombie->State, RKG_GROUP_DEAD, (ULONG)Zombie->Timedout,
    (ULONG)Zombie->Fatal, Zombie->FatalQueues, Norm->State, Norm->Slot, (ULONG)IsListEmpty(&Norm->Queues[0]->InFlight));

  // 第二次复位：新的 PendInvalidate 主因组 4167；僵尸组已 DEAD，不再让 OtherBad 变真，健康组 4162 不被连坐。
  Vm[2].Eng = Eng;
  Next->Eng = Eng;
  Next->Vm = &Vm[2];
  Next->Wddm = TRUE;
  Next->Handle = 4167;
  Next->Ref = 2;
  Next->Slot = -1;
  Next->State = RKG_GROUP_TERMINATED;
  Next->Timedout = TRUE;
  Next->PendInvalidate = TRUE;
  Next->hHwContext = CtxNext;
  InitializeListHead(&Next->HeldList);
  InsertTailList(&Eng->WddmGroups, &Next->WddmLink);
  g_HoldInvCalls = 0;
  g_HoldInvCtx = NULL;
  mark = KmdLogMark();
  St = RkgDxgkResetHwEngine(Dev, &Reset);
  KCHECK(St == STATUS_SUCCESS && g_HoldInvCalls == 1 && g_HoldInvCtx == CtxNext &&
         Next->PendInvalidate == FALSE && Next->State == RKG_GROUP_DEAD &&
         Norm->State == RKG_GROUP_ACTIVE && Norm->Slot == 2 && !IsListEmpty(&Norm->Queues[0]->InFlight) &&
         KmdLogFind(mark, "1 PendInvalidate culprit group(s) killed earlier by the driver") != NULL &&
         KmdLogFind(mark, "1 normal in-flight victim(s) are kept running") != NULL,
    "after the zombie is DEAD, a later TDR with culprit 4167 keeps healthy group 4162 running (OtherBad false): status 0x%08lx, "
    "calls %lu ctx %p, culprit pending %u state %lu, healthy state %lu slot %ld in-flight empty %u",
    St, g_HoldInvCalls, g_HoldInvCtx, (ULONG)Next->PendInvalidate, Next->State, Norm->State, Norm->Slot,
    (ULONG)IsListEmpty(&Norm->Queues[0]->InFlight));

  RkgHwqWinAbandonAll(Dev, "end of test case");
  TestJobsFreeLeft(Norm->Queues[0]);
  RemoveEntryList(&Norm->WddmLink);
  RemoveEntryList(&Zombie->WddmLink);
  RemoveEntryList(&Next->WddmLink);
  Eng->Slots[2].Group = NULL;
  Dev->Iface.DxgkCbInvalidateHwContext = NULL;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 11. GpuFwReloadAndStart：FW_LOADED 态、AS0 已启用、轮询模式。清理缓存命令由 MMIO 回调置完成位，MCU_CONTROL=AUTO
//     命令置 GLOBAL_IF；断言启动成功、HwState FW_LOADED → FW_RUNNING、全局接口挂上、控制寄存器与请求位都写对。
static VOID TestFwReloadAndStart(VOID)
{
  KmdCaseBegin("fw-reload-and-start");
  PGPU_DEVICE Dev = SchedDevAdd();
  NTSTATUS St, St2;
  LONG FlushIdx, AutoIdx, DoorbellIdx;

  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, FwReloadMmioWrite, Dev);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_LOADED;
  Dev->IrqConnected = FALSE;                         // In.Flags = F_POLL
  Dev->Mmu.As0Enabled = TRUE;                        // 跳过 GpuAs0Enable
  Dev->Fw.Loaded = TRUE;
  Dev->Fw.Ran = TRUE;
  Dev->Fw.Image = (PUCHAR)(ULONG_PTR)0x10;           // 非空；本用例 SectionCount = 0，不解引用
  Dev->Fw.ImageSize = 0;
  Dev->Fw.Info.SectionCount = 0;
  SchedSharedSetup();
  RtlZeroMemory(&Dev->Fw.Glb, sizeof(Dev->Fw.Glb));
  Dev->Fw.Shared = (volatile ULONG *)g_SchedShared;
  Dev->Fw.SharedSize = sizeof(g_SchedShared);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_READY, 1u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_READY + 4u, 0u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_PWRTRANS, 0u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_L2_PWRTRANS + 4u, 0u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT, 0u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_RAWSTAT, 0u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + MCU_STATUS, 0xFFFFFFFFu);
  kshim_mmio_trace_clear();

  St = GpuFwReloadAndStart(Dev, 100u);
  FlushIdx = MmioFindWriteValue(GPU_MMIO_PHYS + GPU_CMD, GPU_FLUSH_CLEAN_INV, 0);
  AutoIdx = MmioFindWriteValue(GPU_MMIO_PHYS + MCU_CONTROL, MCU_CONTROL_AUTO, 0);
  DoorbellIdx = MmioFindWriteValue(GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID), 1u, 0);
  KCHECK(NT_SUCCESS(St) && Dev->HwState == RK3588GPU_HW_FW_RUNNING && Dev->Fw.Ran != FALSE &&
         Dev->Fw.IfaceReady != FALSE && Dev->Fw.GlbIn != NULL && Dev->Fw.GlbOut != NULL &&
         FlushIdx >= 0 && AutoIdx >= 0 && DoorbellIdx >= 0 && FlushIdx < AutoIdx,
    "GpuFwReloadAndStart moves FW_LOADED to FW_RUNNING: status 0x%08lx, HwState %u (want %u), Fw.Ran %u, IfaceReady %u, "
    "GlbIn %p, GlbOut %p, flush/auto/doorbell writes %ld/%ld/%ld",
    St, (ULONG)Dev->HwState, (ULONG)RK3588GPU_HW_FW_RUNNING, (ULONG)Dev->Fw.Ran, (ULONG)Dev->Fw.IfaceReady,
    (VOID *)Dev->Fw.GlbIn, (VOID *)Dev->Fw.GlbOut, FlushIdx, AutoIdx, DoorbellIdx);
  KCHECK(Dev->Fw.GlbIn == (volatile CSF_GLB_INPUT *)(g_SchedShared + 0x200u) &&
         Dev->Fw.GlbOut == (volatile CSF_GLB_OUTPUT *)(g_SchedShared + 0x300u) &&
         (Dev->Fw.GlbIn->Req & (CSF_GLB_IDLE_EN | CSF_GLB_COUNTER_EN)) == (CSF_GLB_IDLE_EN | CSF_GLB_COUNTER_EN) &&
         ((Dev->Fw.GlbIn->Req ^ Dev->Fw.GlbOut->Ack) & CSF_GLB_CFG_MASK) == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_MASK) == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK) == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_MASK) == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_MASK) == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK) == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_MASK) == 0 &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + MCU_CONTROL) == MCU_CONTROL_AUTO &&
         kshim_mmio_peek32(GPU_MMIO_PHYS + MCU_STATUS) == MCU_STATUS_ENABLED,
    "global interface bound and initialized in polling mode: GlbIn %p (want %p), GlbOut %p (want %p), req %08lx ack %08lx, "
    "masks %lx/%lx/%lx, MCU_CONTROL %lx, MCU_STATUS %lx",
    (VOID *)Dev->Fw.GlbIn, (VOID *)(g_SchedShared + 0x200u), (VOID *)Dev->Fw.GlbOut, (VOID *)(g_SchedShared + 0x300u),
    Dev->Fw.GlbIn->Req, Dev->Fw.GlbOut->Ack,
    kshim_mmio_peek32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_MASK), kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK),
    kshim_mmio_peek32(GPU_MMIO_PHYS + JOB_INT_BASE + INT_MASK), kshim_mmio_peek32(GPU_MMIO_PHYS + MCU_CONTROL),
    kshim_mmio_peek32(GPU_MMIO_PHYS + MCU_STATUS));

  St2 = GpuFwReloadAndStart(Dev, 100u);
  KCHECK(St2 == STATUS_INVALID_DEVICE_STATE,
    "GpuFwReloadAndStart from FW_RUNNING is rejected: status 0x%08lx (want 0x%08lx)", St2, STATUS_INVALID_DEVICE_STATE);

  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->Fw.Shared = NULL;
  Dev->Fw.SharedSize = 0;
  Dev->Fw.Image = NULL;
  Dev->Fw.Loaded = FALSE;
  Dev->Fw.Ran = FALSE;
  Dev->HwOn = FALSE;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- CSG 槽编程/启动、挂起离槽、终止后处理与引擎状态（group/hwq/submit/engine 的存活函数） --------------------------

// 一场绑定用的组/队列现场：组对象后紧跟队列与 TilerOom（布局与 group.c 的 RKG_GROUP_X 一致，换出扫描会读 TilerOom）。
typedef struct _SCHED_BIND_GROUP {
  RKG_GROUP       Group;
  RKG_QUEUE       Queue[RKG_MAX_CS_PER_CSG];
  ULONG           TilerOom;
  SCHED_FAKE_PROC F;                                 // 预留区全部叶表已链接的进程 + 组的 VM
} SCHED_BIND_GROUP;

// 组里的一条队列：环与接口页的内核 BO 只摆地址与 CPU 指针（绑定路径只读 GpuVa 与接口页前 0x1010 字节），
// 同步对象缓冲同上。Pending / InFlight 清空，调用者再按需要挂作业。
static UCHAR g_CsgSyncMem[RKG_MAX_CS_PER_CSG * JS_SYNCOBJ_STRIDE];
static VOID
CsgQueueInit (RKG_GROUP *G, RKG_QUEUE *Q, RKG_KBO *Ring, RKG_KBO *Iface, RKG_KBO *Syncobjs,
              UCHAR *RingMem, UCHAR *IfaceMem, ULONG RingSize, UCHAR Prio)
{
  RtlZeroMemory(Q, sizeof *Q);
  RtlZeroMemory(Ring, sizeof *Ring);
  RtlZeroMemory(Iface, sizeof *Iface);
  RtlZeroMemory(Syncobjs, sizeof *Syncobjs);
  RtlZeroMemory(g_CsgSyncMem, sizeof g_CsgSyncMem);
  Ring->GpuVa = 0x200000ull;
  Ring->Cpu = RingMem;
  Ring->Size = RingSize;
  Iface->GpuVa = 0x300000ull;
  Iface->Cpu = IfaceMem;
  Iface->Size = 0x2000u;
  Syncobjs->GpuVa = 0x400000ull;
  Syncobjs->Cpu = g_CsgSyncMem;
  Syncobjs->Size = RKG_MAX_CS_PER_CSG * JS_SYNCOBJ_STRIDE;
  Q->Group = G;
  Q->Index = 0;
  Q->Ring = Ring;
  Q->Iface = Iface;
  Q->RingSize = RingSize;
  Q->Prio = Prio;
  InitializeListHead(&Q->Pending);
  InitializeListHead(&Q->InFlight);
  G->Queues[0] = Q;
  G->Syncobjs = Syncobjs;
  G->QueueCount = 1;
}

// 一个在槽组的最小现场：CREATED/SUSPENDED 组 + 一条队列 + 一条待发作业，等 BindWaiting 绑槽。
static VOID
CsgWaitingGroup (SCHED_BIND_GROUP *S, PRKG_ENGINE Eng, ULONG Handle, ULONG State, RKG_KBO *Ring, RKG_KBO *Iface,
                 RKG_KBO *Syncobjs, UCHAR *RingMem, UCHAR *IfaceMem, RKG_JOB *Pending, UCHAR Prio)
{
  RKG_GROUP *G = &S->Group;

  RtlZeroMemory(S, sizeof *S);
  FakeProcInit(&S->F, Eng);
  S->F.Vm.Ref = 1;                                   // 组的 VM 引用（CS 致命错误的转储请求再取一份，放回后不为 0）
  G->Eng = Eng;
  G->Vm = &S->F.Vm;
  G->Wddm = TRUE;
  G->Handle = Handle;
  G->Ref = 1;
  G->Slot = -1;
  G->KeepSlot = -1;
  G->State = State;
  G->Prio = RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM;
  G->MaxCompute = 1;
  G->MaxFragment = 1;
  G->MaxTiler = 0;
  G->ComputeMask = 0x3ull;
  G->FragmentMask = 0x1ull;
  G->TilerMask = 0ull;
  G->SchedLogContext = (HANDLE)(ULONG_PTR)(0x7100u + Handle);
  InitializeListHead(&G->HeldList);
  InitializeListHead(&G->WddmLink);
  CsgQueueInit(G, &S->Queue[0], Ring, Iface, Syncobjs, RingMem, IfaceMem, 4096u, Prio);
  RtlZeroMemory(Pending, sizeof *Pending);
  Pending->Group = G;
  Pending->Queue = &S->Queue[0];
  InitializeListHead(&Pending->Link);
  InsertTailList(&S->Queue[0].Pending, &Pending->Link);
}

// 槽的接口页：CSG 的 in/out 与第 0 个 CS 的 in/out；组指针随调用者摆。CS 页可省（CsSlotCount = 0 的用例）。
static VOID
CsgSlotWire (PRKG_ENGINE Eng, ULONG Slot, CSF_CSG_INPUT *In, CSF_CSG_OUTPUT *Out, CSF_CS_INPUT *CsIn,
             CSF_CS_OUTPUT *CsOut, RKG_GROUP *G)
{
  RtlZeroMemory(In, sizeof *In);
  RtlZeroMemory(Out, sizeof *Out);
  Eng->Slots[Slot].In = In;
  Eng->Slots[Slot].Out = Out;
  Eng->Slots[Slot].Group = G;
  if (CsIn != NULL && CsOut != NULL) {
    RtlZeroMemory(CsIn, sizeof *CsIn);
    RtlZeroMemory(CsOut, sizeof *CsOut);
    CsIn->Req = CSF_CS_STATE_STOP;
    CsOut->Ack = CSF_CS_STATE_STOP;
    Eng->Slots[Slot].CsIn[0] = CsIn;
    Eng->Slots[Slot].CsOut[0] = CsOut;
  }
}

// 调度日志缓冲：系统给的一块（头 32 字节 + N 个 32 字节条目，见 hwq.h 的 RKG_HWQ_SCHED_LOG_*）。
#define TEST_SCHEDLOG_ENTRIES 16u
typedef struct _TEST_SCHEDLOG {
  DXGK_SCHEDULING_LOG_HEADER Header;
  DXGK_SCHEDULING_LOG_ENTRY  Entries[TEST_SCHEDLOG_ENTRIES];
} TEST_SCHEDLOG;

// 在已绑缓冲的条目里找这个上下文最后一次写的状态；没写过回 0xFFFFFFFF。
static ULONG
SchedLogStateOf (const TEST_SCHEDLOG *L, HANDLE Context)
{
  ULONG i;
  ULONG State = 0xFFFFFFFFu;

  for (i = 0; i < TEST_SCHEDLOG_ENTRIES; i++) {
    if (L->Entries[i].ContextStateChange.hKmdContext == Context) {
      State = (ULONG)L->Entries[i].ContextStateChange.newContextState;
    }
  }
  return State;
}

// 1. 绑槽启动：CREATED 组带一条待发作业，BindWaiting 选槽 → 全量 prog → START 等 ack。
//    断言 CSG/CS 接口页按组与队列写出的全部字段、门铃、固件优先级公式值、调度日志 RUNNING 条目；
//    再核"原槽留给别的组"的选槽（保留位图）与不回复 TILER_OOM 的组回槽时的 OOM 状态步进；
//    最后让固件不确认 START：组留槽、按槽记账、排复位。
static VOID TestCsgBindProgStart (VOID)
{
  static SCHED_BIND_GROUP HolderG, NewG, SteerG, FailG;
  static RKG_KBO Ring, Iface, Syncobjs;
  static UCHAR   RingMem[512];
  static UCHAR   IfaceMem[0x2000];
  static CSF_GLB_INPUT  GlbIn;
  static CSF_GLB_OUTPUT GlbOut;
  static CSF_CSG_INPUT  CsgIn[2];
  static CSF_CSG_OUTPUT CsgOut[2];
  static CSF_CS_INPUT   CsIn[2];
  static CSF_CS_OUTPUT  CsOut[2];
  static TEST_SCHEDLOG LogBuf;
  static RKG_JOB Pending[2];
  PGPU_DEVICE    Dev;
  PRKG_ENGINE    Eng;
  DXGKARG_SETSCHEDULINGLOGBUFFER Slb;
  NTSTATUS       St;
  ULONG64        Now;

  KmdCaseBegin("sched-csg-bind-prog-start");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckStartDoorbell, Dev);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->Fw.Glb.Version = 0;                           // < 4.0：32 位 EndpointReq
  Eng->CsgSlotCount = 2;
  Eng->CsSlotCount = 1;
  Eng->CsgSlotsUsed = 0;
  Eng->Faulted = 0;
  Eng->ResetPending = 0;
  Eng->CsgAckTimeoutMask = 0;

  RtlZeroMemory(&LogBuf, sizeof LogBuf);
  RtlZeroMemory(&Slb, sizeof Slb);
  Slb.NumberOfEntries = TEST_SCHEDLOG_ENTRIES;
  Slb.LogBufferCpuVa = (DXGK_SCHEDULING_LOG_BUFFER *)&LogBuf;
  Slb.LogBufferGpuVa = 0x500000ull;
  Slb.InterruptEntry = TEST_SCHEDLOG_ENTRIES - 1u;
  St = RkgDxgkSetSchedulingLogBuffer(Dev, &Slb);
  KCHECK(NT_SUCCESS(St) && Eng->SchedLog != NULL && Eng->SchedLogEntries == TEST_SCHEDLOG_ENTRIES &&
         LogBuf.Header.NumberOfEntries == TEST_SCHEDLOG_ENTRIES,
    "scheduling log buffer bound: status 0x%08lx, SchedLog %p, entries %lu / header %llu", St, (VOID *)Eng->SchedLog,
    (ULONG)Eng->SchedLogEntries, LogBuf.Header.NumberOfEntries);

  // 槽 0 留给一个离槽的 SUSPENDED 组（被系统抢占前的原槽）：位图应当避开它，新组落槽 1。
  RtlZeroMemory(&HolderG, sizeof HolderG);
  FakeProcInit(&HolderG.F, Eng);
  HolderG.Group.Eng = Eng;
  HolderG.Group.Vm = &HolderG.F.Vm;
  HolderG.Group.Wddm = TRUE;
  HolderG.Group.Handle = 4110u;
  HolderG.Group.Ref = 1;
  HolderG.Group.Slot = -1;
  HolderG.Group.KeepSlot = 0;                        // 原槽
  HolderG.Group.State = RKG_GROUP_SUSPENDED;
  HolderG.Group.QueueCount = 0;
  InitializeListHead(&HolderG.Group.HeldList);
  InitializeListHead(&HolderG.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &HolderG.Group.WddmLink);
  CsgWaitingGroup(&SteerG, Eng, 4111u, RKG_GROUP_CREATED, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending[0], 8u);
  InsertTailList(&Eng->WddmGroups, &SteerG.Group.WddmLink);
  CsgSlotWire(Eng, 0, &CsgIn[0], &CsgOut[0], &CsIn[0], &CsOut[0], NULL);
  CsgSlotWire(Eng, 1, &CsgIn[1], &CsgOut[1], &CsIn[1], &CsOut[1], NULL);
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedBindWaitingLocked(Eng);
  KCHECK(SteerG.Group.Slot == 1 && HolderG.Group.Slot < 0,
    "the slot kept for the preempted group is not taken: new group CSG %ld (want 1), holder slot %ld, binds %ld",
    SteerG.Group.Slot, HolderG.Group.Slot, Eng->WStat.Binds);
  KCHECK(Eng->Slots[1].Group == &SteerG.Group && SteerG.Group.State == RKG_GROUP_ACTIVE &&
         CsgOut[1].Ack == CsgIn[1].Req,
    "the steer group is running: slot group %p (want %p), state %lu, req %08lx ack %08lx",
    (VOID *)Eng->Slots[1].Group, (VOID *)&SteerG.Group, SteerG.Group.State, CsgIn[1].Req, CsgOut[1].Ack);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  RemoveEntryList(&HolderG.Group.WddmLink);
  RemoveEntryList(&SteerG.Group.WddmLink);
  RemoveEntryList(&Pending[0].Link);
  Eng->Slots[1].Group = NULL;
  Eng->Slots[1].In = NULL;
  Eng->Slots[1].Out = NULL;
  Eng->Slots[1].CsIn[0] = NULL;
  Eng->Slots[1].CsOut[0] = NULL;
  SteerG.Group.Slot = -1;
  Eng->CsgSlotsUsed = 0;

  // 正式一场：新组落槽 0，核对 prog 的每一个字段与 START 的确认。
  CsgWaitingGroup(&NewG, Eng, 4120u, RKG_GROUP_CREATED, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending[1], 8u);
  NewG.Queue[0].OomDropState = RKG_OOM_DROP_OFF;      // 挂起在途时没回复过 TILER_OOM：回槽时按 BACK 步进
  NewG.Queue[0].OomDropSlot = 0;
  NewG.Queue[0].OomDropAt = GpuNow100ns() - 1000u;
  NewG.Queue[0].OomDropBack = -1;
  InsertTailList(&Eng->WddmGroups, &NewG.Group.WddmLink);
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Now = GpuNow100ns();
  (VOID)RkgSchedBindWaitingLocked(Eng);
  KCHECK(NewG.Group.Slot == 0 && NewG.Group.State == RKG_GROUP_ACTIVE &&
         Eng->WStat.Binds == 2,
    "a created group binds CSG 0 and reads ACTIVE: bind %u, CSG %ld (want 0), state %lu (want %lu), binds %ld",
    (UINT)TRUE, NewG.Group.Slot, NewG.Group.State, RKG_GROUP_ACTIVE, Eng->WStat.Binds);
  KCHECK(NewG.Group.FwPrio == (8u + (RKG_MAX_CSG_SLOTS - 1u)) && Eng->Slots[0].Group == &NewG.Group,
    "the firmware priority follows the formula (MEDIUM base 8 + 7 - slot): FwPrio %u (want %u), slot group %p",
    (ULONG)NewG.Group.FwPrio, (ULONG)(8u + (RKG_MAX_CSG_SLOTS - 1u)), (VOID *)Eng->Slots[0].Group);
  KCHECK(CsgIn[0].AllowCompute == 3u && CsgIn[0].AllowFragment == 1u && CsgIn[0].AllowOther == 0u &&
         CsgIn[0].EndpointReq == (ULONG)(CSF_CSG_EP_REQ_COMPUTE(1) | CSF_CSG_EP_REQ_FRAGMENT(1) |
                                        CSF_CSG_EP_REQ_PRIORITY(8u + (RKG_MAX_CSG_SLOTS - 1u))) &&
         CsgIn[0].Config == (ULONG)NewG.F.Vm.AsId && CsgIn[0].AckIrqMask == ~0u && (CsgIn[0].DoorbellReq & 1u) != 0u,
    "CSG in-page programming: allow %08lx/%08lx/%08lx, endpoint req %08lx (want %08lx), config %lu (want %ld), "
    "ack irq mask %08lx, doorbell req %08lx", CsgIn[0].AllowCompute, CsgIn[0].AllowFragment, CsgIn[0].AllowOther,
    CsgIn[0].EndpointReq, (ULONG)(CSF_CSG_EP_REQ_COMPUTE(1) | CSF_CSG_EP_REQ_FRAGMENT(1) |
                                   CSF_CSG_EP_REQ_PRIORITY(8u + (RKG_MAX_CSG_SLOTS - 1u))),
    CsgIn[0].Config, NewG.F.Vm.AsId, CsgIn[0].AckIrqMask, CsgIn[0].DoorbellReq);
  KCHECK(CsIn[0].RingbufBase == Ring.GpuVa && CsIn[0].RingbufSize == 4096u && CsIn[0].RingbufInput == Iface.GpuVa &&
         CsIn[0].RingbufOutput == Iface.GpuVa + CSF_RINGBUF_OUTPUT_OFFSET &&
         CsIn[0].Config == (ULONG)(CSF_CS_CONFIG_PRIORITY(8u) | CSF_CS_CONFIG_DOORBELL(1u)) &&
         CsIn[0].AckIrqMask == ~0u &&
         (CsIn[0].Req & CSF_CS_STATE_MASK) == CSF_CS_STATE_START &&
         (CsIn[0].Req & (CSF_CS_IDLE_SYNC_WAIT | CSF_CS_IDLE_EMPTY)) == (CSF_CS_IDLE_SYNC_WAIT | CSF_CS_IDLE_EMPTY),
    "CS slot programming: ring %llx/%lu in %llx out %llx, config %08lx (want %08lx), ack irq %08lx, req %08lx",
    (unsigned long long)CsIn[0].RingbufBase, (ULONG)CsIn[0].RingbufSize, (unsigned long long)CsIn[0].RingbufInput,
    (unsigned long long)CsIn[0].RingbufOutput, CsIn[0].Config,
    (ULONG)(CSF_CS_CONFIG_PRIORITY(8u) | CSF_CS_CONFIG_DOORBELL(1u)), CsIn[0].AckIrqMask, CsIn[0].Req);
  KCHECK((CsgIn[0].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START &&
         (CsgOut[0].Ack & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START &&
         (CsgIn[0].Req & CSF_CSG_ENDPOINT_CONFIG) != 0u,
    "the START request was acknowledged by the firmware (with an ENDPOINT_CONFIG toggle): req state %u, ack state %u "
    "(want %u), req %08lx ack %08lx", CsgIn[0].Req & CSF_CSG_STATE_MASK, CsgOut[0].Ack & CSF_CSG_STATE_MASK,
    (ULONG)CSF_CSG_STATE_START, CsgIn[0].Req, CsgOut[0].Ack);
  KCHECK(MmioFindWriteValue(GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID), 1u, 0) >= 0,
    "the CSG doorbell register was rung for slot 0");
  KCHECK(NewG.Queue[0].OomDropState == RKG_OOM_DROP_BACK && NewG.Queue[0].OomDropBack == 0 &&
         NewG.Queue[0].OomDropBackAt >= Now,
    "an unreplied TILER_OOM steps OFF -> BACK on the first bind: state %lu (want %u), back slot %ld (want 0), at %llu",
    (ULONG)NewG.Queue[0].OomDropState, RKG_OOM_DROP_BACK, NewG.Queue[0].OomDropBack,
    (unsigned long long)NewG.Queue[0].OomDropBackAt);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(SchedLogStateOf(&LogBuf, NewG.Group.SchedLogContext) == RKG_HWQ_SCHED_LOG_STATE_RUNNING,
    "the started context is published RUNNING in the scheduling log: state %lu (want %lu)",
    SchedLogStateOf(&LogBuf, NewG.Group.SchedLogContext), (ULONG)RKG_HWQ_SCHED_LOG_STATE_RUNNING);

  // 固件不确认 START：组的槽留着（不能在内核 BO 后面放 BO），按槽记进 ack 超时账、排复位。
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Eng->Slots[0].Group = NULL;                        // 让失败组挑唯一的空槽 0
  NewG.Group.Slot = -1;
  RemoveEntryList(&NewG.Group.WddmLink);
  RemoveEntryList(&Pending[1].Link);
  Eng->CsgSlotsUsed = 0;
  Eng->Slots[0].In = NULL;
  Eng->Slots[0].Out = NULL;
  Eng->Slots[0].CsIn[0] = NULL;
  Eng->Slots[0].CsOut[0] = NULL;
  CsgWaitingGroup(&FailG, Eng, 4130u, RKG_GROUP_CREATED, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending[1], 8u);
  CsgSlotWire(Eng, 0, &CsgIn[0], &CsgOut[0], &CsIn[0], &CsOut[0], NULL);
  InsertTailList(&Eng->WddmGroups, &FailG.Group.WddmLink);
  g_CsgStartAckMute = TRUE;                          // 门铃写了也不抄 ack 回
  St = (RkgSchedBindWaitingLocked(Eng) != FALSE) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
  g_CsgStartAckMute = FALSE;
  KCHECK(St != STATUS_SUCCESS && FailG.Group.Destroyed != FALSE && FailG.Group.State != RKG_GROUP_ACTIVE &&
         FailG.Group.Slot == 0 && Eng->CsgAckTimeoutMask == (1u << 0) && Eng->Faulted != 0,
    "a START the firmware never acks leaves the group on its slot and books the slot for the reset: bind status 0x%08lx, "
    "destroyed %u, state %lu, slot %ld, account 0x%lx, faulted %ld", St, (ULONG)FailG.Group.Destroyed,
    FailG.Group.State, FailG.Group.Slot, Eng->CsgAckTimeoutMask, (LONG)Eng->Faulted);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);

  RemoveEntryList(&FailG.Group.WddmLink);
  RemoveEntryList(&Pending[1].Link);
  Eng->Slots[0].Group = NULL;
  Eng->Slots[0].In = NULL;
  Eng->Slots[0].Out = NULL;
  Eng->Slots[0].CsIn[0] = NULL;
  Eng->Slots[0].CsOut[0] = NULL;
  Eng->CsgSlotsUsed = 0;
  Eng->ResetPending = 0;
  Eng->CsgAckTimeoutMask = 0;
  Eng->SchedLog = NULL;
  Eng->SchedLogEntries = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 2. 挂起确认离槽：ACTIVE 组在槽、队列有未完成作业，固件确认 SUSPEND → 由 ack 同步组的空闲/阻塞/执行位、
//    复位各 CS 槽（保存剩余超时、加回挂起在途时长、记指令地址），解绑并清挂起记录（PreemptSuspWaits 减一），
//    记最长确认时长，并把组按"还有工作"发布成 READY_STANDBY；离槽空组发布 IDLE。最后解绑调度日志缓冲。
static VOID TestCsgSuspendUnbind (VOID)
{
  static SCHED_BIND_GROUP A, C;
  static RKG_KBO Ring, Iface, Syncobjs;
  static UCHAR   RingMem[512];
  static UCHAR   IfaceMem[0x2000];
  static CSF_GLB_INPUT  GlbIn;
  static CSF_GLB_OUTPUT GlbOut;
  static CSF_CSG_INPUT  CsgIn[2];
  static CSF_CSG_OUTPUT CsgOut[2];
  static CSF_CS_INPUT   CsIn[2];
  static CSF_CS_OUTPUT  CsOut[2];
  static TEST_SCHEDLOG  LogBuf;
  static RKG_JOB Pending;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  DXGKARG_SETSCHEDULINGLOGBUFFER Slb;
  NTSTATUS    St;
  TEST_JOB_X *X;
  ULONG64     T0, Tmo;
  ULONG64     Deadline;
  RKG_HWQ_SCHED_LOG_BOUND Bound;
  RKG_GROUP  *G;

  KmdCaseBegin("sched-csg-suspend-unbind");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Eng->CsgSlotCount = 2;
  Eng->CsSlotCount = 1;
  Eng->CsgSlotsUsed = 0;
  Eng->Faulted = 0;
  Eng->CsgAckTimeoutMask = 0;
  Eng->PreemptSuspWaits = 0;

  RtlZeroMemory(&LogBuf, sizeof LogBuf);
  RtlZeroMemory(&Slb, sizeof Slb);
  Slb.NumberOfEntries = TEST_SCHEDLOG_ENTRIES;
  Slb.LogBufferCpuVa = (DXGK_SCHEDULING_LOG_BUFFER *)&LogBuf;
  Slb.LogBufferGpuVa = 0x500000ull;
  Slb.InterruptEntry = TEST_SCHEDLOG_ENTRIES - 1u;
  St = RkgDxgkSetSchedulingLogBuffer(Dev, &Slb);
  KCHECK(NT_SUCCESS(St) && Eng->SchedLog != NULL, "scheduling log buffer bound: status 0x%08lx, SchedLog %p", St,
    (VOID *)Eng->SchedLog);

  // 第一段：离槽后没有工作的组发布 IDLE（BindWaiting 的"不在槽、没活"那一支）。
  RtlZeroMemory(&C, sizeof C);
  FakeProcInit(&C.F, Eng);
  C.Group.Eng = Eng;
  C.Group.Vm = &C.F.Vm;
  C.Group.Wddm = TRUE;
  C.Group.Handle = 4150u;
  C.Group.Ref = 1;
  C.Group.Slot = -1;
  C.Group.KeepSlot = -1;
  C.Group.State = RKG_GROUP_SUSPENDED;
  C.Group.SchedLogContext = (HANDLE)(ULONG_PTR)0x7150u;
  C.Group.SchedLogState = RKG_HWQ_SCHED_LOG_STATE_NONE;
  InitializeListHead(&C.Group.HeldList);
  InitializeListHead(&C.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &C.Group.WddmLink);
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedBindWaitingLocked(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(SchedLogStateOf(&LogBuf, C.Group.SchedLogContext) == RKG_HWQ_SCHED_LOG_STATE_IDLE,
    "a group off slot with no work is published IDLE: state %lu (want %lu)",
    SchedLogStateOf(&LogBuf, C.Group.SchedLogContext), (ULONG)RKG_HWQ_SCHED_LOG_STATE_IDLE);
  RemoveEntryList(&C.Group.WddmLink);

  // 第二段：槽 1 上的 ACTIVE 组，队列一条未完成作业；SUSPEND 已发出、固件确认。
  CsgWaitingGroup(&A, Eng, 4151u, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  G = &A.Group;
  RemoveEntryList(&Pending.Link);                      // 换成一条未完成作业
  X = TestJobAdd(&A.Queue[0], 1, NULL);
  KCHECK(X != NULL, "the suspended group has one in-flight job");
  if (X != NULL) {
    X->J.RingStart = 0x100ull;
    X->J.RingEnd = 0x200ull;
  }
  G->Slot = 1;
  G->State = RKG_GROUP_ACTIVE;
  G->SlotStart = GpuNow100ns() - 1000u;
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  CsgSlotWire(Eng, 1, &CsgIn[1], &CsgOut[1], &CsIn[1], &CsOut[1], G);
  // wire 预置的 CS 请求是 STOP：先写成 START，确认收尾之后回到 STOP 的断言才锁得住 RkgCsSlotResetLocked。
  CsIn[1].Req = CSF_CS_STATE_START;
  T0 = GpuNow100ns();
  Tmo = (ULONG64)Eng->JobTimeoutMs * 10000u;
  Deadline = T0 + 4000000ull;                         // 400 ms 后到期
  A.Queue[0].Deadline = Deadline;
  A.Queue[0].LastProgress = T0;
  A.Queue[0].CmdPtrLast = 0x1000ull;
  A.Queue[0].SuspCredited = 0;
  CsgIn[1].Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
  CsgOut[1].Ack = CsgIn[1].Req;
  CsOut[1].StatusBlockedReason = RKG_JT_BLOCKED_UNBLOCKED;
  CsOut[1].StatusScoreboards = 0u;
  CsOut[1].StatusCmdPtr = 0x1234ull;
  CsgOut[1].StatusEndpointCurrent = 0u;      // 没有 CS 在执行
  Eng->Slots[1].Susp.Origin = RKG_SUSP_PREEMPT;
  Eng->Slots[1].Susp.SentAt = T0 - 200000ull;         // 发出 20 ms 之后才确认
  Eng->PreemptSuspWaits = 1;
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);

  KCHECK(G->State == RKG_GROUP_SUSPENDED && G->Slot < 0 && Eng->Slots[1].Group == NULL &&
         Eng->Slots[1].Susp.Origin == 0u && Eng->PreemptSuspWaits == 0,
    "the acked SUSPEND unbinds the group and clears its request record: state %lu (want %lu), slot %ld, slot group %p, "
    "origin %02lx, preempt waits %ld", G->State, RKG_GROUP_SUSPENDED, G->Slot, (VOID *)Eng->Slots[1].Group,
    Eng->Slots[1].Susp.Origin, Eng->PreemptSuspWaits);
  KCHECK((ULONG)Eng->WStat.Suspends == 1u && (LONG)Eng->WStat.MidSuspAckMax == (LONG)((T0 - (T0 - 200000ull)) / 10u),
    "the suspend is counted and the ack time recorded: suspends %ld (want 1), mid_susp_ack_max %ld (want %ld)",
    (LONG)Eng->WStat.Suspends, (LONG)Eng->WStat.MidSuspAckMax, (LONG)(200000ull / 10u));
  KCHECK(G->IdleQueues == 1u && G->BlockedQueues == 0u && G->ExecQueues == 0u && G->StatusSyncAt != 0u &&
         G->StatusUpdateSentAt == 0u,
    "the CS status read at the suspend ack marks the queue idle: idle %08lx, blocked %08lx, exec %08lx, synced at %llu",
    G->IdleQueues, G->BlockedQueues, G->ExecQueues, (unsigned long long)G->StatusSyncAt);
  KCHECK((CsIn[1].Req & CSF_CS_STATE_MASK) == CSF_CS_STATE_STOP &&
         A.Queue[0].SuspCount == 1u && A.Queue[0].SuspSince == T0 && A.Queue[0].Deadline == 0u &&
         A.Queue[0].SuspRemain == (4000000ull + 200000ull) && A.Queue[0].SuspCredited == 200000ull &&
         A.Queue[0].SuspAckWait == 200000ull && A.Queue[0].CmdPtrLast == 0x1234ull && A.Queue[0].CmdPtrMoves == 1u,
    "the CS slot is stopped and the queue keeps its remaining timeout plus the ack wait: req state %u, suspCount %lu, "
    "since %llu (want %llu), deadline %llu (want 0), remain %llu (want %llu), credited %llu, ackWait %llu, cmdPtr %llx "
    "moves %lu", CsIn[1].Req & CSF_CS_STATE_MASK, A.Queue[0].SuspCount, (unsigned long long)A.Queue[0].SuspSince,
    (unsigned long long)T0, (unsigned long long)A.Queue[0].Deadline, (unsigned long long)A.Queue[0].SuspRemain,
    (unsigned long long)(4000000ull + 200000ull), (unsigned long long)A.Queue[0].SuspCredited,
    (unsigned long long)A.Queue[0].SuspAckWait, (unsigned long long)A.Queue[0].CmdPtrLast, A.Queue[0].CmdPtrMoves);
  KCHECK(SchedLogStateOf(&LogBuf, G->SchedLogContext) == RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY,
    "the unbound group still has work and is published READY_STANDBY: state %lu (want %lu)",
    SchedLogStateOf(&LogBuf, G->SchedLogContext), (ULONG)RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY);
  KCHECK(Tmo == 50000000ull, "the default job timeout is %lu ms (100 ns units %llu)", Eng->JobTimeoutMs,
    (unsigned long long)Tmo);

  // 第三段：离槽时"阻塞且整组都空闲/阻塞、组还能运行"的队列计时不停：截止时间保持、不记离槽。
  RtlZeroMemory(&C, sizeof C);
  CsgWaitingGroup(&C, Eng, 4152u, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);
  X = TestJobAdd(&C.Queue[0], 1, NULL);
  KCHECK(X != NULL, "the blocked group has one in-flight job");
  C.Group.Slot = 0;
  C.Group.SlotStart = GpuNow100ns() - 1000u;
  C.Group.IdleQueues = 0u;
  C.Group.BlockedQueues = 1u;                         // 唯一队列阻塞：整组都阻塞
  InsertTailList(&Eng->WddmGroups, &C.Group.WddmLink);
  CsgSlotWire(Eng, 0, &CsgIn[0], &CsgOut[0], &CsIn[0], &CsOut[0], &C.Group);
  C.Queue[0].Deadline = GpuNow100ns() + 3000000ull;
  CsgIn[0].Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
  CsgOut[0].Ack = CsgIn[0].Req;
  CsOut[0].StatusBlockedReason = RKG_JT_BLOCKED_SYNC_WAIT;
  CsOut[0].StatusScoreboards = 0u;
  Eng->Slots[0].Susp.Origin = RKG_SUSP_OS;
  Eng->Slots[0].Susp.SentAt = GpuNow100ns();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(C.Group.State == RKG_GROUP_SUSPENDED && C.Group.Slot < 0 && C.Queue[0].SuspCount == 1u &&
         C.Queue[0].SuspSince == 0u && C.Queue[0].Deadline != 0u,
    "a blocked queue whose whole group is blocked keeps running its timeout off slot: state %lu, slot %ld, suspCount %lu, "
    "since %llu (want 0), deadline %llu (want kept)",
    C.Group.State, C.Group.Slot, C.Queue[0].SuspCount, (unsigned long long)C.Queue[0].SuspSince,
    (unsigned long long)C.Queue[0].Deadline);

  Bound.CpuVa = 0ull;
  St = (RkgHwqSchedLogRelease(Eng, &Bound) != FALSE) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
  KCHECK(St == STATUS_SUCCESS && Bound.Entries == TEST_SCHEDLOG_ENTRIES && Bound.CpuVa == (uint64_t)(ULONG_PTR)&LogBuf &&
         Bound.GpuVa == 0x500000ull && G->SchedLogState == RKG_HWQ_SCHED_LOG_STATE_NONE,
    "releasing the log buffer returns what was bound and resets the per-group dedup state: status 0x%08lx, cpu %llx, "
    "gpu %llx, entries %lu, group state %u", St, (unsigned long long)Bound.CpuVa, (unsigned long long)Bound.GpuVa,
    (ULONG)Bound.Entries, (ULONG)G->SchedLogState);
  KCHECK(RkgHwqSchedLogRelease(Eng, &Bound) == FALSE && Eng->SchedLog == NULL,
    "a second release reports nothing was bound: returned %u", (UINT)RkgHwqSchedLogRelease(Eng, &Bound));

  TestJobsFreeLeft(&A.Queue[0]);
  TestJobsFreeLeft(&C.Queue[0]);
  RemoveEntryList(&A.Group.WddmLink);
  RemoveEntryList(&C.Group.WddmLink);
  Eng->Slots[0].Group = NULL;
  Eng->Slots[0].In = NULL;
  Eng->Slots[0].Out = NULL;
  Eng->Slots[0].CsIn[0] = NULL;
  Eng->Slots[0].CsOut[0] = NULL;
  Eng->Slots[1].Group = NULL;
  Eng->Slots[1].In = NULL;
  Eng->Slots[1].Out = NULL;
  Eng->Slots[1].CsIn[0] = NULL;
  Eng->Slots[1].CsOut[0] = NULL;
  Eng->CsgSlotsUsed = 0;
  Eng->PreemptSuspWaits = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 3. 挂起确认时 CS 上挂着致命错误：按致命错误收尾（只终止这个 CSG，不判引擎死），CS 事件被应答；
//    再测 ENGINE_CTL 的 CS_FATAL 推迟（RkgSchedDeferFatalArm）：到期限之前事件原样挂着、组不受影响，
//    到期后调度线程按原路径处理并把组收掉。
extern NTSTATUS RkgSchedDeferFatalArm (PRKG_ENGINE Eng, ULONG Ms);
static VOID TestCsgSuspendFatalDefer (VOID)
{
  static SCHED_BIND_GROUP F, D;
  static RKG_KBO Ring, Iface, Syncobjs;
  static UCHAR   RingMem[512];
  static UCHAR   IfaceMem[0x2000];
  static CSF_GLB_INPUT  GlbIn;
  static CSF_GLB_OUTPUT GlbOut;
  static CSF_CSG_INPUT  CsgIn;
  static CSF_CSG_OUTPUT CsgOut;
  static CSF_CS_INPUT   CsIn;
  static CSF_CS_OUTPUT  CsOut;
  static RKG_JOB Pending;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  NTSTATUS    St;
  TEST_JOB_X *X;
  ULONG64     T0;
  ULONG       i;

  KmdCaseBegin("sched-csg-suspend-fatal-defer");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Eng->CsgSlotCount = 1;
  Eng->CsSlotCount = 1;
  Eng->CsgSlotsUsed = 1;
  Eng->Faulted = 0;
  Eng->CsgAckTimeoutMask = 0;

  // 槽 0：ACTIVE 组，SUSPEND 已被确认，CS 0 的 REQ 上挂着致命错误（ACK 没有这一位）。
  CsgWaitingGroup(&F, Eng, 4160u, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);
  X = TestJobAdd(&F.Queue[0], 1, NULL);
  KCHECK(X != NULL, "the fatal group has one in-flight job");
  F.Group.Slot = 0;
  F.Group.SlotStart = GpuNow100ns() - 1000u;
  InsertTailList(&Eng->WddmGroups, &F.Group.WddmLink);
  CsgSlotWire(Eng, 0, &CsgIn, &CsgOut, &CsIn, &CsOut, &F.Group);
  CsgIn.Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
  CsgOut.Ack = CsgIn.Req;
  CsgOut.CsIrqReq = 1u;                             // 固件在 CS 0 上置了事件（CSG 的 cs_irq 提示位）
  CsIn.Req = CSF_CS_STATE_START | CSF_CS_FATAL;
  CsIn.Req &= ~CSF_CS_STATE_MASK;
  CsIn.Req |= CSF_CS_STATE_START;
  CsOut.Ack = CSF_CS_STATE_START;
  CsOut.Fatal = 0x0BAD0001u;
  Eng->Slots[0].Susp.Origin = RKG_SUSP_OS;
  Eng->Slots[0].Susp.SentAt = GpuNow100ns() - 1000u;
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(F.Group.State == RKG_GROUP_TERMINATED && F.Group.Slot < 0 && (F.Group.FatalQueues & 1u) != 0u &&
         Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0,
    "a fatal CS event at the suspend ack ends only this CSG: state %lu (want %lu), slot %ld, fatal queues %08lx, "
    "faulted %ld, account 0x%lx", F.Group.State, RKG_GROUP_TERMINATED, F.Group.Slot, F.Group.FatalQueues, Eng->Faulted,
    Eng->CsgAckTimeoutMask);
  KCHECK((CsIn.Req & CSF_CS_FATAL) == (CsOut.Ack & CSF_CS_FATAL),
    "the fatal CS event is acknowledged while handing the group over: req %08lx ack %08lx", CsIn.Req, CsOut.Ack);

  // 推迟：新组 + 同一槽上挂着的 CS_FATAL；50 ms 推迟内调度线程不处理它。
  RemoveEntryList(&F.Group.WddmLink);
  TestJobsFreeLeft(&F.Queue[0]);
  Eng->Slots[0].Group = NULL;
  Eng->Slots[0].In = NULL;
  Eng->Slots[0].Out = NULL;
  Eng->Slots[0].CsIn[0] = NULL;
  Eng->Slots[0].CsOut[0] = NULL;
  Eng->CsgSlotsUsed = 0;
  RtlZeroMemory(&Eng->Slots[0].Susp, sizeof Eng->Slots[0].Susp);
  CsgWaitingGroup(&D, Eng, 4161u, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);                     // 这一组不收作业：推迟到期后会带错退役待发项
  D.Group.Slot = 0;
  InsertTailList(&Eng->WddmGroups, &D.Group.WddmLink);
  CsgSlotWire(Eng, 0, &CsgIn, &CsgOut, &CsIn, &CsOut, &D.Group);
  CsIn.Req = CSF_CS_STATE_START | CSF_CS_FATAL;
  CsOut.Ack = CSF_CS_STATE_START;
  CsOut.Fatal = 0x0BAD0002u;
  CsgOut.CsIrqReq = 1u;
  CsgIn.CsIrqAck = 0u;
  St = RkgSchedDeferFatalArm(Eng, 50u);
  T0 = GpuNow100ns();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgSchedProcessEventsLocked(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(NT_SUCCESS(St) && D.Group.State == RKG_GROUP_ACTIVE && D.Group.FatalQueues == 0u &&
         (CsIn.Req & CSF_CS_FATAL) != (CsOut.Ack & CSF_CS_FATAL),
    "an armed CS_FATAL deferral leaves the event and the group alone until its deadline: arm 0x%08lx, state %lu, "
    "fatal queues %08lx, req %08lx ack %08lx", St, D.Group.State, D.Group.FatalQueues, CsIn.Req, CsOut.Ack);
  kshim_clock_advance_us(60000u);                      // 50 ms 推迟到期（现在 t0 + 60 ms）
  KCHECK(IsListEmpty(&D.Queue[0].Pending) && IsListEmpty(&D.Queue[0].InFlight),
    "the deferred group reaches the scheduler with no queued jobs: pending empty %u, in-flight empty %u",
    (UINT)IsListEmpty(&D.Queue[0].Pending), (UINT)IsListEmpty(&D.Queue[0].InFlight));
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgSchedProcessEventsLocked(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(GpuNow100ns() >= T0 + 500000ull && D.Group.State == RKG_GROUP_TERMINATED && D.Group.Slot < 0 &&
         (D.Group.FatalQueues & 1u) != 0u && (CsIn.Req & CSF_CS_FATAL) == (CsOut.Ack & CSF_CS_FATAL),
    "past the deadline the scheduler processes the deferred fatal event: now %llu (armed %llu), state %lu, slot %ld, "
    "fatal queues %08lx, req %08lx ack %08lx", (unsigned long long)GpuNow100ns(), (unsigned long long)T0,
    D.Group.State, D.Group.Slot, D.Group.FatalQueues, CsIn.Req, CsOut.Ack);

  RemoveEntryList(&D.Group.WddmLink);
  TestJobsFreeLeft(&D.Queue[0]);
  for (i = 0; i < RKG_PF_DUMP_MAX; i++) {
    if (Eng->PfDump[i].Vm != NULL) {
      break;
    }
  }
  KCHECK(i < RKG_PF_DUMP_MAX,
    "the CS_FATAL events left command-stream dump requests for the scheduler thread: first pending slot %lu of %u", i,
    RKG_PF_DUMP_MAX);
  RkgSchedPfDumpRun(Eng, TRUE);                       // 两段 CS_FATAL 挂进转储请求的 VM 引用在这里放掉
  {
    ULONG Left = 0;

    for (i = 0; i < RKG_PF_DUMP_MAX; i++) {
      if (Eng->PfDump[i].Vm != NULL) {
        Left++;
      }
    }
    KCHECK(Left == 0u,
      "the drop run consumes every dump request slot: %lu slot(s) still hold a VM reference", Left);
    RkgSchedPfDumpRun(Eng, TRUE);                     // 没有新请求：再跑一次什么都不做（幂等）
    KCHECK(Eng->PfDump[0].Vm == NULL && Eng->PfDump[1].Vm == NULL && Eng->PfDump[2].Vm == NULL &&
           Eng->PfDump[3].Vm == NULL,
      "a second drop run finds no request and leaves the slots empty: %p %p %p %p", (VOID *)Eng->PfDump[0].Vm,
      (VOID *)Eng->PfDump[1].Vm, (VOID *)Eng->PfDump[2].Vm, (VOID *)Eng->PfDump[3].Vm);
  }
  Eng->Slots[0].Group = NULL;
  Eng->Slots[0].In = NULL;
  Eng->Slots[0].Out = NULL;
  Eng->Slots[0].CsIn[0] = NULL;
  Eng->Slots[0].CsOut[0] = NULL;
  Eng->CsgSlotsUsed = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 保留项（退役表项）：页错误 / 杀组故障跟着包走的判定在 render.h 的 RkgTrackFaultFollows。
static PRKG_FENCE_TRACK
HeldTrackNew (UINT Fence, LONG Fault)
{
  PRKG_FENCE_TRACK T = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*T), RKG_POOL_TAG);

  if (T != NULL) {
    T->Ref = 1;
    T->Held = TRUE;
    T->FenceId = Fence;
    T->Fault = Fault;
    InitializeListHead(&T->Link);
  }
  return T;
}

// 4. 中途抢占保留项与整组清理：RkgGroupNoteMidHeldLocked 的 mid_suspend 记账两侧、RkgGroupHeldBlocked 挡住
//    全是保留项的重提交、RkgGroupHeldFault + 终止后处理里"带故障的保留项留表 / 不带的放掉"、
//    RkgGroupsOfVmTerminate 把同一 VM 的组整组终止；另外直调 RkgGroupPfNextDropLocked 看它清掉记给下一次提交的故障。
static VOID TestGroupHeldVmClose (VOID)
{
  static SCHED_BIND_GROUP Mid, Idle, Hold, KeepG, DropG, VmG[2], PfG;
  static RKG_KBO Ring, Iface, Syncobjs;
  static UCHAR   RingMem[512];
  static UCHAR   IfaceMem[0x2000];
  static CSF_GLB_INPUT  GlbIn;
  static CSF_GLB_OUTPUT GlbOut;
  static CSF_CSG_INPUT  CsgIn;
  static CSF_CSG_OUTPUT CsgOut;
  static CSF_CS_INPUT   CsIn;
  static CSF_CS_OUTPUT  CsOut;
  static RKG_JOB Pending;
  PGPU_DEVICE     Dev;
  PRKG_ENGINE     Eng;
  PRKG_FENCE_TRACK T;
  LONG             MidBefore;
  LONG             DropBefore;
  ULONG            i;

  KmdCaseBegin("sched-group-held-vm-close");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, AckStartDoorbell, Dev);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Eng->CsgSlotCount = 1;
  Eng->CsSlotCount = 1;
  Eng->CsgSlotsUsed = 0;
  Eng->Faulted = 0;
  MidBefore = Eng->WStat.MidSuspends;
  DropBefore = Eng->WStat.MidDrops;

  // 4a. mid_suspend：离槽、组 SUSPENDED、有保留项、未完成作业全在保留项上 → 记一次；在槽的同一现场不记。
  CsgWaitingGroup(&Mid, Eng, 4180u, RKG_GROUP_SUSPENDED, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);
  T = HeldTrackNew(4100u, RKG_TRACK_FAULT_PAGE);
  KCHECK(T != NULL, "a held track for the mid-suspend case");
  Mid.Group.HeldCount = 1;
  InsertTailList(&Mid.Group.HeldList, &T->Link);
  if (T != NULL) {
    TEST_JOB_X *X = TestJobAdd(&Mid.Queue[0], 1, T);

    KCHECK(X != NULL, "the mid-suspended group has one in-flight held job");
    X->J.RingStart = 0x100ull;
    X->J.RingEnd = 0x200ull;
    RkgGroupNoteMidHeldLocked(Eng, &Mid.Group);
    KCHECK(Mid.Group.MidHeld != FALSE && Eng->WStat.MidSuspends == MidBefore + 1,
      "a held packet frozen off slot is counted once as mid_suspend: MidHeld %u, mid_suspends %ld (want %ld)",
      (ULONG)Mid.Group.MidHeld, Eng->WStat.MidSuspends, MidBefore + 1);
    Mid.Group.Slot = 0;
    RkgGroupNoteMidHeldLocked(Eng, &Mid.Group);
    KCHECK(Mid.Group.MidHeld != FALSE && Eng->WStat.MidSuspends == MidBefore + 1,
      "the same group on a slot is not counted again (idempotent flag): MidHeld %u, mid_suspends %ld",
      (ULONG)Mid.Group.MidHeld, Eng->WStat.MidSuspends);
    TestJobsFreeLeft(&Mid.Queue[0]);
  }
  RemoveEntryList(&T->Link);
  ExFreePoolWithTag(T, RKG_POOL_TAG);
  Mid.Group.HeldCount = 0;

  // 4b. RkgGroupHeldBlocked：全是保留项时不回槽；保留项一放就回槽。
  CsgWaitingGroup(&Idle, Eng, 4181u, RKG_GROUP_SUSPENDED, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  T = HeldTrackNew(4101u, RKG_TRACK_FAULT_NONE);
  if (T != NULL) {
    TEST_JOB_X *X;

    Idle.Group.HeldCount = 1;
    InsertTailList(&Idle.Group.HeldList, &T->Link);
    X = TestJobAdd(&Idle.Queue[0], 1, T);              // 未完成作业的退役项是保留项
    KCHECK(X != NULL, "the blocked group has one in-flight held job");
    if (X != NULL) {
      X->J.RingStart = 0x100ull;
      X->J.RingEnd = 0x200ull;
    }
    Pending.Group = &Idle.Group;
    Pending.Track = T;                                 // 待发表头也是保留项
    InsertTailList(&Idle.Queue[0].Pending, &Pending.Link);
  }
  CsgSlotWire(Eng, 0, &CsgIn, &CsgOut, &CsIn, &CsOut, NULL);
  InsertTailList(&Eng->WddmGroups, &Idle.Group.WddmLink);
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedBindWaitingLocked(Eng);
  KCHECK(Idle.Group.Slot < 0 && Idle.Group.State == RKG_GROUP_SUSPENDED,
    "a group whose whole work is held for a resubmission is not bound: slot %ld, state %lu",
    Idle.Group.Slot, Idle.Group.State);
  if (T != NULL) {
    T->Held = FALSE;                                   // 认领到了：保留项放掉
  }
  TestJobAdd(&Idle.Queue[0], 2, NULL);                 // 一条不保留的在飞作业（Track NULL 也算不保留）
  (VOID)RkgSchedBindWaitingLocked(Eng);
  KCHECK(Idle.Group.Slot == 0 && Idle.Group.State == RKG_GROUP_ACTIVE,
    "once a job is no longer held the group binds: slot %ld (want 0), state %lu",
    Idle.Group.Slot, Idle.Group.State);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  TestJobsFreeLeft(&Idle.Queue[0]);
  RemoveEntryList(&Pending.Link);
  RemoveEntryList(&Idle.Group.WddmLink);
  Eng->Slots[0].Group = NULL;
  Eng->Slots[0].In = NULL;
  Eng->Slots[0].Out = NULL;
  Eng->Slots[0].CsIn[0] = NULL;
  Eng->Slots[0].CsOut[0] = NULL;
  Eng->CsgSlotsUsed = 0;
  if (T != NULL) {
    RemoveEntryList(&T->Link);
    ExFreePoolWithTag(T, RKG_POOL_TAG);
    Idle.Group.HeldCount = 0;
  }

  // 4c. 终止后处理：保留项带页错误（跟着包走）时整表留着；不带故障的保留项放掉并计 mid_drop。
  RtlZeroMemory(&KeepG, sizeof KeepG);
  RtlZeroMemory(&DropG, sizeof DropG);
  for (i = 0; i < 2; i++) {
    SCHED_BIND_GROUP *S = (i == 0) ? &KeepG : &DropG;
    PRKG_FENCE_TRACK   Tr;

    FakeProcInit(&S->F, Eng);
    S->F.Vm.Ref = 1;
    S->Group.Eng = Eng;
    S->Group.Vm = &S->F.Vm;
    S->Group.Wddm = TRUE;
    S->Group.Handle = 4182u + i;
    S->Group.Ref = 1;
    S->Group.Slot = -1;
    S->Group.KeepSlot = -1;
    S->Group.State = RKG_GROUP_SUSPENDED;
    InitializeListHead(&S->Group.HeldList);
    InitializeListHead(&S->Group.WddmLink);
    Tr = HeldTrackNew(4102u + i, (i == 0) ? RKG_TRACK_FAULT_PAGE : RKG_TRACK_FAULT_NONE);
    KCHECK(Tr != NULL, "a held track for the terminate case %lu", i);
    if (Tr != NULL) {
      InsertTailList(&S->Group.HeldList, &Tr->Link);
      S->Group.HeldCount = 1;
    }
    InsertTailList(&Eng->WddmGroups, &S->Group.WddmLink);
  }
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgGroupKillLocked(&KeepG.Group, RKG_KILL_VM_CLOSE);
  RkgGroupKillLocked(&DropG.Group, RKG_KILL_VM_CLOSE);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(KeepG.Group.State == RKG_GROUP_TERMINATED && KeepG.Group.Slot < 0 && KeepG.Group.HeldCount == 1u,
    "the held list with a page fault survives the terminate post-processing: state %lu, slot %ld, held %lu (want 1)",
    KeepG.Group.State, KeepG.Group.Slot, KeepG.Group.HeldCount);
  KCHECK(DropG.Group.State == RKG_GROUP_TERMINATED && DropG.Group.Slot < 0 && DropG.Group.HeldCount == 0u &&
         Eng->WStat.MidDrops == DropBefore + 1,
    "a held list without a following fault is dropped and counted: state %lu, slot %ld, held %lu, mid_drops %ld "
    "(want %ld)", DropG.Group.State, DropG.Group.Slot, DropG.Group.HeldCount, Eng->WStat.MidDrops, DropBefore + 1);
  RemoveEntryList(&KeepG.Group.WddmLink);
  RemoveEntryList(&DropG.Group.WddmLink);
  {
    PLIST_ENTRY E = RemoveHeadList(&KeepG.Group.HeldList);

    ExFreePoolWithTag(CONTAINING_RECORD(E, RKG_FENCE_TRACK, Link), RKG_POOL_TAG);
    KeepG.Group.HeldCount = 0;
  }

  // 4d. 同一 VM 的组整组终止（CREATED 不在槽，直接终止并置 Destroyed）。
  for (i = 0; i < 2; i++) {
    SCHED_BIND_GROUP *S = &VmG[i];

    FakeProcInit(&S->F, Eng);
    S->F.Vm.Ref = 1;
    S->Group.Eng = Eng;
    S->Group.Vm = &VmG[0].F.Vm;                        // 两个组挂在同一个 VM 上
    S->Group.Wddm = TRUE;
    S->Group.Handle = 4184u + i;
    S->Group.Ref = 1;
    S->Group.Slot = -1;
    S->Group.KeepSlot = -1;
    S->Group.State = RKG_GROUP_CREATED;
    InitializeListHead(&S->Group.HeldList);
    InitializeListHead(&S->Group.WddmLink);
    InsertTailList(&Eng->WddmGroups, &S->Group.WddmLink);
  }
  RkgGroupsOfVmTerminate(Eng, &VmG[0].F.Vm);
  KCHECK(VmG[0].Group.State == RKG_GROUP_TERMINATED && VmG[0].Group.Slot < 0 && VmG[0].Group.Destroyed != FALSE &&
         VmG[1].Group.State == RKG_GROUP_TERMINATED && VmG[1].Group.Slot < 0 && VmG[1].Group.Destroyed != FALSE,
    "every group of the closed VM is terminated off slot and marked destroyed: A state %lu slot %ld destroyed %u, "
    "B state %lu slot %ld destroyed %u", VmG[0].Group.State, VmG[0].Group.Slot, (ULONG)VmG[0].Group.Destroyed,
    VmG[1].Group.State, VmG[1].Group.Slot, (ULONG)VmG[1].Group.Destroyed);
  RemoveEntryList(&VmG[0].Group.WddmLink);
  RemoveEntryList(&VmG[1].Group.WddmLink);

  // 4e. 记给下一次提交的页错误：直调 RkgGroupPfNextDropLocked 要把它清掉（没记着时什么都不做）。
  RtlZeroMemory(&PfG, sizeof PfG);
  PfG.Group.Handle = 4186u;
  PfG.Group.SchedLogContext = (HANDLE)(ULONG_PTR)0x7186u;
  InitializeListHead(&PfG.Group.HeldList);
  PfG.Group.PfNext.Valid = TRUE;
  PfG.Group.PfNext.Kind = RKG_TRACK_FAULT_KILL;
  PfG.Group.PfNext.Level = (ULONG)RKG_KILL_VM_CLOSE;
  RkgGroupPfNextDropLocked(&PfG.Group, "test release");
  KCHECK(PfG.Group.PfNext.Valid == FALSE, "the fault carried to the next submission is dropped: still valid %u",
    (ULONG)PfG.Group.PfNext.Valid);
  RkgGroupPfNextDropLocked(&PfG.Group, "test release again");
  KCHECK(PfG.Group.PfNext.Valid == FALSE, "dropping an empty carry stays a no-op: still valid %u",
    (ULONG)PfG.Group.PfNext.Valid);

  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 5. 复位⑦与引擎停止：RkgSchedPostReset 把在槽组收成 DEAD 并叫醒提交；RkgSchedKillAll 收掉组、清 fault 标志与
//    按槽的 ack 超时账，冷路径给旧组置冷丢失。
static VOID TestSchedPostResetKillAll (VOID)
{
  static SCHED_BIND_GROUP A, B, C;
  static CSF_GLB_INPUT  GlbIn;
  static CSF_GLB_OUTPUT GlbOut;
  static CSF_CSG_INPUT  CsgIn[2];
  static CSF_CSG_OUTPUT CsgOut[2];
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  ULONG       s;

  KmdCaseBegin("sched-post-reset-kill-all");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Eng->CsgSlotCount = 2;
  Eng->CsSlotCount = 0;
  Eng->CsgSlotsUsed = 2;
  Eng->Faulted = 0;
  Eng->CsgAckTimeoutMask = 0;

  for (s = 0; s < 2; s++) {
    SCHED_BIND_GROUP *S = (s == 0) ? &A : &B;

    FakeProcInit(&S->F, Eng);
    S->F.Vm.Ref = 1;
    S->Group.Eng = Eng;
    S->Group.Vm = &S->F.Vm;
    S->Group.Wddm = TRUE;
    S->Group.Handle = 4190u + s;
    S->Group.Ref = 1;
    S->Group.Slot = (LONG)s;
    S->Group.KeepSlot = -1;
    S->Group.State = RKG_GROUP_ACTIVE;
    InitializeListHead(&S->Group.HeldList);
    InitializeListHead(&S->Group.WddmLink);
    InsertTailList(&Eng->WddmGroups, &S->Group.WddmLink);
    CsgSlotWire(Eng, s, &CsgIn[s], &CsgOut[s], NULL, NULL, &S->Group);
    CsgIn[s].Req = CSF_CSG_STATE_START;
    CsgOut[s].Ack = CSF_CSG_STATE_START;
  }
  Eng->WakeReasons = 0;
  (VOID)KeResetEvent(&Eng->SchedWake);
  RkgSchedPostReset(Eng, FALSE);
  KCHECK(A.Group.State == RKG_GROUP_DEAD && B.Group.State == RKG_GROUP_DEAD && A.Group.Slot < 0 && B.Group.Slot < 0 &&
         Eng->Slots[0].Group == NULL && Eng->Slots[1].Group == NULL && Eng->CsgSlotsUsed == 0,
    "post-reset finalizes every group off slot as DEAD: A %lu/%ld, B %lu/%ld, slot groups %p/%p, used %ld",
    A.Group.State, A.Group.Slot, B.Group.State, B.Group.Slot, (VOID *)Eng->Slots[0].Group,
    (VOID *)Eng->Slots[1].Group, Eng->CsgSlotsUsed);
  KCHECK((Eng->WakeReasons & RKG_WAKE_SUBMIT) != 0 && KeReadStateEvent(&Eng->SchedWake) != 0,
    "a successful post-reset wakes the scheduler for submissions: wake reasons 0x%lx, event %ld",
    Eng->WakeReasons, KeReadStateEvent(&Eng->SchedWake));
  RemoveEntryList(&A.Group.WddmLink);
  RemoveEntryList(&B.Group.WddmLink);

  // 引擎停止：一个在槽组 + 一个不在槽的组；fault 标志与按槽账都清掉，组 TERMINATED（不是 DEAD）。
  for (s = 0; s < 2; s++) {
    SCHED_BIND_GROUP *S = (s == 0) ? &A : &C;

    FakeProcInit(&S->F, Eng);
    S->F.Vm.Ref = 1;
    S->Group.Eng = Eng;
    S->Group.Vm = &S->F.Vm;
    S->Group.Wddm = TRUE;
    S->Group.Handle = 4192u + s;
    S->Group.Ref = 1;
    S->Group.Slot = (s == 0) ? 0 : -1;
    S->Group.KeepSlot = -1;
    S->Group.State = (s == 0) ? RKG_GROUP_ACTIVE : RKG_GROUP_SUSPENDED;
    InitializeListHead(&S->Group.HeldList);
    InitializeListHead(&S->Group.WddmLink);
    InsertTailList(&Eng->WddmGroups, &S->Group.WddmLink);
    if (s == 0) {
      CsgSlotWire(Eng, 0, &CsgIn[0], &CsgOut[0], NULL, NULL, &S->Group);
      CsgIn[0].Req = CSF_CSG_STATE_START;
      CsgOut[0].Ack = CSF_CSG_STATE_START;
    }
  }
  Eng->CsgSlotsUsed = 1;
  Eng->Faulted = 1;
  Eng->CsgAckTimeoutMask = 0xFFu;
  RkgSchedKillAll(Eng, FALSE);
  KCHECK(Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0u && A.Group.State == RKG_GROUP_TERMINATED &&
         A.Group.Slot < 0 && C.Group.State == RKG_GROUP_TERMINATED && Eng->Slots[0].Group == NULL &&
         Eng->CsgSlotsUsed == 0,
    "the engine stop clears the fault flag and the per-slot account and terminates every group: faulted %ld, account "
    "0x%lx, A %lu/%ld, C %lu, slot group %p, used %ld", Eng->Faulted, Eng->CsgAckTimeoutMask, A.Group.State,
    A.Group.Slot, C.Group.State, (VOID *)Eng->Slots[0].Group, Eng->CsgSlotsUsed);
  RemoveEntryList(&A.Group.WddmLink);
  RemoveEntryList(&C.Group.WddmLink);

  // 冷路径：旧组置冷丢失标志，之后的提交只报冷丢失。
  RtlZeroMemory(&A, sizeof A);
  FakeProcInit(&A.F, Eng);
  A.F.Vm.Ref = 1;
  A.Group.Eng = Eng;
  A.Group.Vm = &A.F.Vm;
  A.Group.Wddm = TRUE;
  A.Group.Handle = 4194u;
  A.Group.Ref = 1;
  A.Group.Slot = -1;
  A.Group.KeepSlot = -1;
  A.Group.State = RKG_GROUP_SUSPENDED;
  InitializeListHead(&A.Group.HeldList);
  InitializeListHead(&A.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &A.Group.WddmLink);
  Eng->CsgSlotsUsed = 0;
  RkgSchedKillAll(Eng, TRUE);
  KCHECK(A.Group.ColdLost != FALSE && A.Group.State != RKG_GROUP_ACTIVE && Eng->Slots[0].Group == NULL,
    "a cold stop marks the old group cold lost: cold lost %u, state %lu, slot group %p", (ULONG)A.Group.ColdLost,
    A.Group.State, (VOID *)Eng->Slots[0].Group);
  RemoveEntryList(&A.Group.WddmLink);

  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 6. 引擎侧：RkgEngineInit 的缺省参数（RkgEngineSetDefaults）、RkgEngineMapIfaces 由共享段算出的各槽接口页指针、
//    RkgEngineReadTimestamp 的 64 位高-低-高读，以及 RkgEngineForceStop → RkgEngineStopLocked → RkgSchedKillAll 的收尾。
static VOID TestEngineDefaultsIfacesStamp (VOID)
{
  static UCHAR            Shared[0x4000];
  static SCHED_BIND_GROUP G;
  static CSF_CSG_INPUT    CsgIn;
  static CSF_CSG_OUTPUT   CsgOut;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  NTSTATUS    St;
  ULONG64     Ticks;

  KmdCaseBegin("engine-defaults-ifaces-stamp-stop");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  KCHECK(Eng->WatchdogMs == RKG_WATCHDOG_MS && Eng->JobTimeoutMs == RKG_JOB_TIMEOUT_MS && Eng->BoQuotaBytes != 0ull,
    "engine defaults from RkgEngineSetDefaults: watchdog %lu ms (want %lu), job timeout %lu ms (want %lu), BO quota "
    "%llu bytes", Eng->WatchdogMs, RKG_WATCHDOG_MS, Eng->JobTimeoutMs, RKG_JOB_TIMEOUT_MS,
    (unsigned long long)Eng->BoQuotaBytes);

  // 共享段：CSF_MCU_SHARED_VA + 偏移；CSG 控制块给 in/out 的 MCU VA，流控制块给各 CS 的。
  RtlZeroMemory(Shared, sizeof Shared);
  Dev->Fw.Shared = (volatile ULONG *)Shared;
  Dev->Fw.SharedSize = sizeof Shared;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.Glb.GroupStride = 0x100u;
  Dev->Fw.Glb.StreamStride = 0x40u;
  Eng->CsgSlotCount = 2;
  Eng->CsSlotCount = 1;
  *(volatile ULONG *)(Shared + 0x1000u + 0x04u) = CSF_MCU_SHARED_VA + 0x2000u;
  *(volatile ULONG *)(Shared + 0x1000u + 0x08u) = CSF_MCU_SHARED_VA + 0x2800u;
  *(volatile ULONG *)(Shared + 0x1000u + 0x40u + 0x04u) = CSF_MCU_SHARED_VA + 0x3000u;
  *(volatile ULONG *)(Shared + 0x1000u + 0x40u + 0x08u) = CSF_MCU_SHARED_VA + 0x3080u;
  *(volatile ULONG *)(Shared + 0x1100u + 0x04u) = CSF_MCU_SHARED_VA + 0x2100u;
  *(volatile ULONG *)(Shared + 0x1100u + 0x08u) = CSF_MCU_SHARED_VA + 0x2900u;
  *(volatile ULONG *)(Shared + 0x1100u + 0x40u + 0x04u) = CSF_MCU_SHARED_VA + 0x3100u;
  *(volatile ULONG *)(Shared + 0x1100u + 0x40u + 0x08u) = CSF_MCU_SHARED_VA + 0x3180u;
  St = RkgEngineMapIfaces(Eng);
  KCHECK(NT_SUCCESS(St) && Eng->Slots[0].In == (volatile CSF_CSG_INPUT *)(Shared + 0x2000u) &&
         Eng->Slots[0].Out == (volatile CSF_CSG_OUTPUT *)(Shared + 0x2800u) &&
         Eng->Slots[0].CsIn[0] == (volatile CSF_CS_INPUT *)(Shared + 0x3000u) &&
         Eng->Slots[0].CsOut[0] == (volatile CSF_CS_OUTPUT *)(Shared + 0x3080u) &&
         Eng->Slots[1].In == (volatile CSF_CSG_INPUT *)(Shared + 0x2100u) &&
         Eng->Slots[1].Out == (volatile CSF_CSG_OUTPUT *)(Shared + 0x2900u) &&
         Eng->Slots[1].CsIn[0] == (volatile CSF_CS_INPUT *)(Shared + 0x3100u),
    "RkgEngineMapIfaces derives the per-slot pages from the shared control blocks: status 0x%08lx, in/out %p/%p, "
    "cs in/out %p/%p, slot 1 in %p", St, (VOID *)Eng->Slots[0].In, (VOID *)Eng->Slots[0].Out,
    (VOID *)Eng->Slots[0].CsIn[0], (VOID *)Eng->Slots[0].CsOut[0], (VOID *)Eng->Slots[1].In);
  Dev->Fw.SharedSize = 0x100u;                         // 控制块落在共享段之外
  St = RkgEngineMapIfaces(Eng);
  Dev->Fw.SharedSize = sizeof Shared;
  KCHECK(St == STATUS_DEVICE_HARDWARE_ERROR, "an interface outside the shared section is refused: status 0x%08lx", St);
  Dev->Fw.IfaceReady = FALSE;
  St = RkgEngineMapIfaces(Eng);
  Dev->Fw.IfaceReady = TRUE;
  KCHECK(St == STATUS_INVALID_DEVICE_STATE, "mapping without a bound interface is refused: status 0x%08lx", St);

  // 64 位高-低-高读：高=1、低=0x3456789A。
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  ExReInitializeRundownProtection(&Dev->HwRundown);   // 主机上没有 StartDevice：读寄存器的保护要重开一次
  kshim_mmio_poke32(GPU_MMIO_PHYS + RKG_GPU_TIMESTAMP, 0x3456789Au);
  kshim_mmio_poke32(GPU_MMIO_PHYS + RKG_GPU_TIMESTAMP + 4u, 0x1u);
  Ticks = 0ull;
  St = RkgEngineReadTimestamp(Eng, &Ticks);
  KCHECK(NT_SUCCESS(St) && Ticks == 0x13456789Aull,
    "the GPU timestamp reads as one 64-bit counter: status 0x%08lx, ticks %llx (want 13456789a)", St,
    (unsigned long long)Ticks);
  Dev->HwOn = FALSE;
  Ticks = 0xDEADull;
  St = RkgEngineReadTimestamp(Eng, &Ticks);
  KCHECK(St == STATUS_DEVICE_NOT_READY && Ticks == 0ull,
    "a powered-off GPU reports no timestamp: status 0x%08lx, ticks %llu", St, (unsigned long long)Ticks);
  Dev->HwOn = TRUE;
  St = RkgEngineReadTimestamp(Eng, &Ticks);            // 时间戳又被读回（低 32 位对 0 也是成功）
  KCHECK(NT_SUCCESS(St) && Ticks == 0x13456789Aull, "the second read still sees the counter: status 0x%08lx ticks %llx",
    St, (unsigned long long)Ticks);

  // 强停：在槽组被终止、fault 标志与看护发布值清掉、状态 OFF。
  RtlZeroMemory(&G, sizeof G);
  FakeProcInit(&G.F, Eng);
  G.F.Vm.Ref = 1;
  G.Group.Eng = Eng;
  G.Group.Vm = &G.F.Vm;
  G.Group.Wddm = TRUE;
  G.Group.Handle = 4200u;
  G.Group.Ref = 1;
  G.Group.Slot = 0;
  G.Group.KeepSlot = -1;
  G.Group.State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G.Group.HeldList);
  InitializeListHead(&G.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &G.Group.WddmLink);
  CsgSlotWire(Eng, 0, &CsgIn, &CsgOut, NULL, NULL, &G.Group);
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  Eng->CsgSlotsUsed = 1;
  Eng->Faulted = 1;
  Eng->WakeReasons = 0xFFFFu;
  Eng->BindWatchSince = 1234ull;
  Dev->HwOn = FALSE;                                  // 强停的 MMU 收 AS 与中断屏蔽都不跑（没有寄存器窗口）
  Eng->State = RKGPU_ENGINE_READY;
  RkgEngineForceStop(Dev, "test stop", FALSE);
  KCHECK(Eng->State == RKGPU_ENGINE_OFF && G.Group.State != RKG_GROUP_ACTIVE && G.Group.Slot < 0 &&
         Eng->Slots[0].Group == NULL && Eng->CsgSlotsUsed == 0 && Eng->Faulted == 0 && Eng->WakeReasons == 0 &&
         Eng->BindWatchSince == 0,
    "RkgEngineForceStop stops the engine: state %ld (want OFF %u), group %lu/%ld, slot group %p, used %ld, faulted %ld, "
    "wake 0x%lx, bind watch since %llu", Eng->State, RKGPU_ENGINE_OFF, G.Group.State, G.Group.Slot,
    (VOID *)Eng->Slots[0].Group, Eng->CsgSlotsUsed, Eng->Faulted, Eng->WakeReasons,
    (unsigned long long)Eng->BindWatchSince);
  RkgEngineForceStop(Dev, "test stop again", FALSE);
  KCHECK(Eng->State == RKGPU_ENGINE_OFF, "a second force stop on an OFF engine is a no-op: state %ld", Eng->State);
  KCHECK(Eng->SchedThread == NULL,
    "the scheduler thread handle is left NULL after the stop (RkgStopSchedThread's postcondition): %p",
    (VOID *)Eng->SchedThread);
  // 引擎状态名：停机的每一支都按当时的状态（RESETTING / LOST / SUSPENDED）走一遍，状态本身仍是 OFF。
  {
    static const LONG States[] = { RKGPU_ENGINE_RESETTING, RKGPU_ENGINE_LOST, RKGPU_ENGINE_SUSPENDED };
    ULONG k;

    for (k = 0; k < RTL_NUMBER_OF(States); k++) {
      Eng->State = States[k];
      RkgEngineForceStop(Dev, "test stop from a transient state", FALSE);
      KCHECK(Eng->State == RKGPU_ENGINE_OFF && Eng->SchedThread == NULL,
        "a force stop from state %ld ends OFF with no scheduler thread: state %ld, thread %p", States[k], Eng->State,
        (VOID *)Eng->SchedThread);
    }
  }
  RemoveEntryList(&G.Group.WddmLink);

  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.Shared = NULL;
  Dev->Fw.SharedSize = 0;
  Dev->HwOn = FALSE;
  Dev->HwState = RK3588GPU_HW_OFF;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 7. 作业超时折算：一条完成之后还有未完成作业时，截止时间 = 现在 + JobTimeoutMs 的 100 ns 份数
//    （RkgJobTimeout100ns 被截短时这个等式立刻不成立）。
static VOID TestJobTimeoutScale (VOID)
{
  static SCHED_BIND_GROUP J;
  static RKG_KBO Ring, Iface, Syncobjs;
  static UCHAR   RingMem[512];
  static UCHAR   IfaceMem[0x2000];
  static RKG_JOB Pending;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  TEST_JOB_X *X1, *X2;
  ULONG64     T0, Tmo;
  BOOLEAN     St;

  KmdCaseBegin("sched-job-timeout-scale");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Eng->CsgSlotCount = 1;
  Eng->CsSlotCount = 1;
  Eng->HwSchActive = 0;
  Eng->JobTimeoutMs = 1000u;
  Tmo = (ULONG64)Eng->JobTimeoutMs * 10000u;

  CsgWaitingGroup(&J, Eng, 4210u, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);
  J.Group.Slot = 0;
  InsertTailList(&Eng->WddmGroups, &J.Group.WddmLink);
  X1 = TestJobAdd(&J.Queue[0], 1, NULL);
  X2 = TestJobAdd(&J.Queue[0], 2, NULL);
  KCHECK(X1 != NULL && X2 != NULL, "two in-flight jobs for the timeout scale case");
  if (X1 == NULL || X2 == NULL) {
    KmdDevRemove(Dev);
    KmdCaseEnd();
    return;
  }
  X1->J.RingStart = 0x100ull;
  X1->J.RingEnd = 0x200ull;
  X2->J.RingStart = 0x200ull;
  X2->J.RingEnd = 0x300ull;
  J.Queue[0].LastProgress = GpuNow100ns() - 5000000ull;
  J.Queue[0].Deadline = GpuNow100ns() + 3000000ull;
  *(volatile ULONG64 *)(g_CsgSyncMem + 0u) = 1ull;    // 固件只完成第一笔
  T0 = GpuNow100ns();
  St = RkgQueueCheckCompletionLocked(Eng, &J.Queue[0]);
  KCHECK(St != FALSE && ListEntryCount(&J.Queue[0].InFlight) == 1u,
    "one completed job leaves one in flight: progressed %u, in flight %lu", (UINT)St,
    ListEntryCount(&J.Queue[0].InFlight));
  KCHECK(J.Queue[0].Deadline == T0 + Tmo && J.Queue[0].LastProgress == T0,
    "a completion renews the deadline by JobTimeoutMs in 100 ns units: deadline %llu (want %llu), last progress %llu "
    "(want %llu), Tmo %llu", (unsigned long long)J.Queue[0].Deadline, (unsigned long long)(T0 + Tmo),
    (unsigned long long)J.Queue[0].LastProgress, (unsigned long long)T0, (unsigned long long)Tmo);
  *(volatile ULONG64 *)(g_CsgSyncMem + 0u) = 2ull;
  St = RkgQueueCheckCompletionLocked(Eng, &J.Queue[0]);
  KCHECK(St != FALSE && IsListEmpty(&J.Queue[0].InFlight) && J.Queue[0].Deadline == 0u,
    "the last completion stops the queue timeout: progressed %u, in flight empty %u, deadline %llu", (UINT)St,
    (UINT)IsListEmpty(&J.Queue[0].InFlight), (unsigned long long)J.Queue[0].Deadline);

  RemoveEntryList(&J.Group.WddmLink);
  Dev->Fw.IfaceReady = FALSE;
  Dev->HwOn = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 8. 未绑槽看护的发布与到期：RkgBindWatchPublish 记下组与起点并布置定时器；到期 DPC 按等待时长叫醒调度线程、
//    写一次原因（同一个起点只写一次）并重排。
static VOID TestBindWatchPublishDpc (VOID)
{
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  ULONG64     T0, Since;

  KmdCaseBegin("sched-bind-watch-publish-dpc");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Eng->Faulted = 0;
  Eng->Tdr.Active = 0;
  Eng->Tdr.T0 = 0ull;
  Eng->BindWatchArmed = 0;
  Eng->BindWatchSince = 0ull;
  Eng->BindWatchLogged = 0ull;
  Eng->BindWatchGroup = 0;
  Eng->WakeReasons = 0u;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;

  T0 = GpuNow100ns();
  RkgBindWatchPublish(Eng, 4211u, T0);
  KCHECK(Eng->BindWatchGroup == 4211 && Eng->BindWatchSince == (LONG64)T0 && Eng->BindWatchArmed == 1,
    "publishing an unbound job records the group and the start and arms the timer: group %ld (want 4211), since %llu "
    "(want %llu), armed %ld", Eng->BindWatchGroup, (unsigned long long)Eng->BindWatchSince,
    (unsigned long long)T0, Eng->BindWatchArmed);
  RkgBindWatchPublish(Eng, 4211u, 0ull);
  KCHECK(Eng->BindWatchSince == 0ll && Eng->BindWatchGroup == 4211,
    "publishing a zero start clears the wait (timer stays armed, no new arming): since %llu, group %ld",
    (unsigned long long)Eng->BindWatchSince, Eng->BindWatchGroup);
  Eng->BindWatchGroup = 0;

  Since = GpuNow100ns() - (ULONG64)(RKG_BIND_WATCH_MS + 1u) * 10000u;
  Eng->BindWatchSince = (LONG64)Since;
  Eng->BindWatchLogged = 0ull;
  Eng->BindWatchGroup = 4212;
  Eng->BindWatchArmed = 1;
  RkgBindWatchDpc(NULL, Eng, NULL, NULL);
  KCHECK(((ULONG64)Eng->BindWatchSince == Since) && ((ULONG64)Eng->BindWatchLogged == Since) &&
         (Eng->WakeReasons & RKG_WAKE_BINDWATCH) != 0 && Eng->BindWatchArmed == 1,
    "an overdue unbound job wakes the scheduler and logs it once: since %llu, logged %llu (want %llu), wake 0x%lx, armed %ld",
    (unsigned long long)Eng->BindWatchSince, (unsigned long long)Eng->BindWatchLogged, (unsigned long long)Since,
    Eng->WakeReasons, Eng->BindWatchArmed);
  RkgBindWatchDpc(NULL, Eng, NULL, NULL);
  KCHECK((ULONG64)Eng->BindWatchLogged == Since,
    "the second look at the same wait does not repeat the reason line: logged %llu (want %llu)",
    (unsigned long long)Eng->BindWatchLogged, (unsigned long long)Since);

  // 等 CSG 确认的高分辨率定时器回调：只叫醒等在 AckTick 上的线程。
  (VOID)KeResetEvent(&Eng->AckTick);
  RkgAckTimerFire(NULL, Eng);
  KCHECK(KeReadStateEvent(&Eng->AckTick) != 0,
    "RkgAckTimerFire signals the engine ack event: signaled %ld", KeReadStateEvent(&Eng->AckTick));

  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 9. ResetHwEngine 的栅栏现场：一条有组队列上被拒的提交栅栏没到 → 分类为 REFUSED；第一次写全表、现场不变时
//    第二次只计数。
static VOID TestHwqHangFenceRows (VOID)
{
  static RKG_DEVICE Dummy;
  static RKG_HWCTX  H;
  static RKG_HWQ    W;
  static RKG_QUEUE  Q;
  static RKG_GROUP  G;
  static LONG64     FenceMem;
  static LONG64     RefusedMem;
  PGPU_DEVICE          Dev;
  PRKG_ENGINE          Eng;
  RKG_HWQ_HANG_REPORT  Out;

  KmdCaseBegin("hwq-hang-fence-rows");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Eng->HwSchActive = 1;
  Eng->Tdr.Active = 0;
  Eng->Tdr.Stage = 0;
  Eng->Tdr.T0 = 0ull;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;

  RtlZeroMemory(&Dummy, sizeof Dummy);
  Dummy.Magic = RKG_DEVICE_MAGIC;
  Dummy.Dev = Dev;
  InitializeListHead(&Dummy.HwCtxList);
  InitializeListHead(&Dummy.CtxList);
  InsertTailList(&Dev->DevList, &Dummy.Link);
  RtlZeroMemory(&H, sizeof H);
  H.Magic = RKG_HWCTX_MAGIC;
  H.Dev = Dev;
  H.Device = &Dummy;
  InitializeListHead(&H.HwQList);
  InsertTailList(&Dummy.HwCtxList, &H.DevLink);
  RtlZeroMemory(&W, sizeof W);
  W.Magic = RKG_HWQ_MAGIC;
  W.OwnerKind = RKG_HWQ_OWNER_HWCTX;
  W.HwCtx = &H;
  W.Dev = Dev;
  W.Device = &Dummy;
  W.CsIndex = 0;
  W.QueuePath = RKG_HWQ_QPATH_GROUP;
  W.Queue = &Q;
  W.LastSubmittedValue = 10ll;
  W.LastFenceCpuVa = &FenceMem;
  W.RefusedValue = 7ull;
  W.RefusedFenceCpuVa = &RefusedMem;
  W.Staged = 0;
  KeInitializeSpinLock(&W.SubLock);
  InitializeListHead(&W.Subs);
  InitializeListHead(&W.Link);
  InitializeListHead(&W.SysLink);
  InsertTailList(&H.HwQList, &W.Link);
  RtlZeroMemory(&G, sizeof G);
  G.Handle = 4220u;
  RtlZeroMemory(&Q, sizeof Q);
  Q.Group = &G;
  Q.Index = 0;
  InitializeListHead(&Q.Pending);
  InitializeListHead(&Q.InFlight);
  FenceMem = 5ll;
  RefusedMem = 3ll;

  RtlZeroMemory(&Out, sizeof Out);
  RkgHwqResetHwEngineFences(Eng, "test hang report", &Out);
  KCHECK(Out.Refused == 1u && Out.TableWritten == 1u && Out.Repeat == 0u,
    "a refused submission whose fence never arrived is listed as the hang reason: refused %lu (want 1), table written %lu, "
    "repeat %lu", (ULONG)Out.Refused, (ULONG)Out.TableWritten, (ULONG)Out.Repeat);
  RkgHwqResetHwEngineFences(Eng, "test hang report again", &Out);
  KCHECK(Out.Refused == 1u && Out.TableWritten == 0u && Out.Repeat == 1u,
    "the same fence state is only counted the second time: refused %lu, table written %lu (want 0), repeat %lu (want 1)",
    (ULONG)Out.Refused, (ULONG)Out.TableWritten, (ULONG)Out.Repeat);
  RefusedMem = 7ll;                                   // 栅栏到达被拒的值：不再是 REFUSED
  RkgHwqResetHwEngineFences(Eng, "test hang report advanced", &Out);
  KCHECK(Out.Refused == 0u && Out.TableWritten == 1u,
    "once the refused fence arrives the queue is no longer a hang: refused %lu (want 0), table written %lu (want 1)",
    (ULONG)Out.Refused, (ULONG)Out.TableWritten);

  RemoveEntryList(&W.Link);
  RemoveEntryList(&H.DevLink);
  RemoveEntryList(&Dummy.Link);
  Dev->HwOn = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 10. 硬件队列的登记表与拆除：CreateHwQueue 把系统交来的运行时句柄记进表（RkgHwqRtRegister，所属进程取
//     RkgHwqOwnerProcess）；RkgHwqRtHandleLive 只认本设备启动之后的句柄与该进程；DestroyHwQueue 放掉句柄与簿记；
//     上下文销毁前的 RkgHwqTeardownContextQueues 把还挂着的队列逐个拆掉；RkgHwqRtForgetAll 清空整表。
static VOID TestHwqQueueRegistry (VOID)
{
  static RKG_DEVICE  Dummy;
  static RKG_CONTEXT C;
  DXGKARG_CREATEHWQUEUE A;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  NTSTATUS    St;
  HANDLE      h1, h2;

  KmdCaseBegin("hwq-queue-registry");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;

  RtlZeroMemory(&Dummy, sizeof Dummy);
  Dummy.Magic = RKG_DEVICE_MAGIC;
  Dummy.Dev = Dev;
  InitializeListHead(&Dummy.HwCtxList);
  InitializeListHead(&Dummy.CtxList);
  InsertTailList(&Dev->DevList, &Dummy.Link);
  RtlZeroMemory(&C, sizeof C);
  C.Magic = RKG_CONTEXT_MAGIC;
  C.Dev = Dev;
  C.Device = &Dummy;
  C.HwQueueSupported = TRUE;
  InitializeListHead(&C.HwQList);
  InsertTailList(&Dummy.CtxList, &C.DevLink);

  RtlZeroMemory(&A, sizeof A);
  A.hHwQueue = (HANDLE)(ULONG_PTR)0x9301u;
  St = RkgDxgkCreateHwQueue(&C, &A);
  h1 = A.hHwQueue;
  KCHECK(NT_SUCCESS(St) && h1 != NULL && C.HwQueues == 1 && !IsListEmpty(&C.HwQList),
    "a system hw queue is created on the context: status 0x%08lx, handle %p, HwQueues %ld, list empty %u", St, h1,
    (LONG)C.HwQueues, (UINT)IsListEmpty(&C.HwQList));
  KCHECK(Eng->State == RKGPU_ENGINE_READY && RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9301u, NULL) != FALSE,
    "the runtime handle handed over by CreateHwQueue is registered in this device start");
  KCHECK(RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9301u, (HANDLE)(ULONG_PTR)0x1u) == FALSE &&
         RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9302u, NULL) == FALSE &&
         RkgHwqRtHandleLive(NULL, NULL) == FALSE,
    "a foreign process handle or an unknown handle is not live: foreign %u, unknown %u, null %u",
    (UINT)RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9301u, (HANDLE)(ULONG_PTR)0x1u),
    (UINT)RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9302u, NULL), (UINT)RkgHwqRtHandleLive(NULL, NULL));

  RkgDxgkDestroyHwQueue(h1);
  KCHECK(C.HwQueues == 0 && IsListEmpty(&C.HwQList) &&
         RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9301u, NULL) == FALSE,
    "DestroyHwQueue drops the queue and its runtime handle: HwQueues %ld, list empty %u, handle live %u",
    (LONG)C.HwQueues, (UINT)IsListEmpty(&C.HwQList), (UINT)RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9301u, NULL));

  RtlZeroMemory(&A, sizeof A);
  A.hHwQueue = (HANDLE)(ULONG_PTR)0x9303u;
  St = RkgDxgkCreateHwQueue(&C, &A);
  h2 = A.hHwQueue;
  KCHECK(NT_SUCCESS(St) && h2 != NULL && C.HwQueues == 1, "a second hw queue before the context goes away: status 0x%08lx",
    St);
  RkgHwqTeardownContextQueues(&C, "test context teardown");
  KCHECK(C.HwQueues == 0 && IsListEmpty(&C.HwQList) &&
         RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9303u, NULL) == FALSE,
    "tearing down the context destroys the queues still attached: HwQueues %ld, list empty %u, handle live %u",
    (LONG)C.HwQueues, (UINT)IsListEmpty(&C.HwQList), (UINT)RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9303u, NULL));
  RkgHwqRtForgetAll();
  KCHECK(RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9301u, NULL) == FALSE, "forgetting the whole table leaves no live handle");
  // 表清空之后新交来的句柄会重新记下；已记下的旧句柄在 ForgetAll 之后不再算数（设备重启的语义）。
  RtlZeroMemory(&A, sizeof A);
  A.hHwQueue = (HANDLE)(ULONG_PTR)0x9304u;
  St = RkgDxgkCreateHwQueue(&C, &A);
  KCHECK(NT_SUCCESS(St) && RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9304u, NULL) != FALSE,
    "a handle handed over after the table was cleared is registered again: status 0x%08lx", St);
  RkgHwqRtForgetAll();
  KCHECK(RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9304u, NULL) == FALSE && C.HwQueues == 1,
    "forgetting the table drops that handle while the queue bookkeeping stays: live %u, HwQueues %ld",
    (UINT)RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)0x9304u, NULL), (LONG)C.HwQueues);
  RkgHwqTeardownContextQueues(&C, "test context teardown after forget");
  KCHECK(C.HwQueues == 0 && IsListEmpty(&C.HwQList),
    "the queue whose handle was forgotten still tears down with the context: HwQueues %ld, list empty %u",
    (LONG)C.HwQueues, (UINT)IsListEmpty(&C.HwQList));

  RemoveEntryList(&C.DevLink);
  RemoveEntryList(&Dummy.Link);
  Dev->HwOn = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 10b. 冷停止 + 在槽组 + 固件不确认 TERMINATE：终止请求等满 ack 时限，按槽收尾（CS 槽写 STOP）、组离槽，
//      状态 TERMINATED 且置冷丢失标志。CS 页（CsgSlotWire 的 CsIn/CsOut）必须 wire 好：收尾会解引用它们；
//      这一相位早先缺 CS 页时在 driver/group.c 的 CS 槽复位上解引用过 NULL。
static VOID TestColdStopInSlotNoTermAck (VOID)
{
  static SCHED_BIND_GROUP G;
  static CSF_GLB_INPUT  GlbIn;
  static CSF_GLB_OUTPUT GlbOut;
  static CSF_CSG_INPUT  CsgIn;
  static CSF_CSG_OUTPUT CsgOut;
  static CSF_CS_INPUT   CsIn;
  static CSF_CS_OUTPUT  CsOut;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;

  KmdCaseBegin("sched-cold-stop-in-slot-no-term-ack");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);   // 门铃没人抄 ack 回
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;

  RtlZeroMemory(&G, sizeof G);
  FakeProcInit(&G.F, Eng);
  G.F.Vm.Ref = 1;
  G.Group.Eng = Eng;
  G.Group.Vm = &G.F.Vm;
  G.Group.Wddm = TRUE;
  G.Group.Handle = 4196u;
  G.Group.Ref = 1;
  G.Group.Slot = 0;
  G.Group.KeepSlot = -1;
  G.Group.State = RKG_GROUP_ACTIVE;
  G.Group.QueueCount = 0;                             // 没有队列：收尾只看 CSG/CS 页
  InitializeListHead(&G.Group.HeldList);
  InitializeListHead(&G.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &G.Group.WddmLink);
  Eng->CsgSlotCount = 1;
  Eng->CsSlotCount = 1;
  Eng->CsgSlotsUsed = 1;
  Eng->Faulted = 1;
  Eng->CsgAckTimeoutMask = 1u;
  CsgSlotWire(Eng, 0, &CsgIn, &CsgOut, &CsIn, &CsOut, &G.Group);
  // CsgSlotWire 预置的 CS 状态是 STOP：先把 CS 请求改成 START，收尾之后断言回到 STOP 才证明是 RkgCsSlotResetLocked
  // 写的，而不是 wire 摆好之后一直没动过。CS 的 ACK 只由固件写（本用例没有抄 ack 的一方），保持 wire 的 STOP 作对照。
  CsIn.Req = CSF_CS_STATE_START;
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  KCHECK(Eng->Slots[0].Group == &G.Group && Eng->Slots[0].CsIn[0] == &CsIn && Eng->Slots[0].CsOut[0] == &CsOut,
    "the on-slot cold-stop phase is wired: slot group %p, cs in %p, cs out %p", (VOID *)Eng->Slots[0].Group,
    (VOID *)Eng->Slots[0].CsIn[0], (VOID *)Eng->Slots[0].CsOut[0]);

  RkgSchedKillAll(Eng, TRUE);                         // ColdLost：停引擎的冷路径
  KCHECK(G.Group.State == RKG_GROUP_TERMINATED && G.Group.Slot < 0 && G.Group.ColdLost != FALSE &&
         Eng->Slots[0].Group == NULL && Eng->CsgSlotsUsed == 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
         (CsIn.Req & CSF_CS_STATE_MASK) == CSF_CS_STATE_STOP &&
         (CsOut.Ack & CSF_CS_STATE_MASK) == CSF_CS_STATE_STOP,
    "a cold stop with an on-slot group whose TERMINATE is never acked ends it off slot as TERMINATED and cold lost: "
    "state %lu/%ld, cold %u, slot group %p, used %ld, faulted %ld, account 0x%lx, CS req %08lx ack %08lx",
    G.Group.State, G.Group.Slot, (ULONG)G.Group.ColdLost, (VOID *)Eng->Slots[0].Group, Eng->CsgSlotsUsed,
    Eng->Faulted, Eng->CsgAckTimeoutMask, CsIn.Req, CsOut.Ack);

  RemoveEntryList(&G.Group.WddmLink);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 10c. 时间片轮转的时间片门（group.c 的 RkgSchedRotateLocked）：真实入口是 RkgSchedBindWaitingLocked——槽满、空闲换出无解、
//      等槽组已武装时落到轮转。用假时钟摆 WaitSince / SlotStart，覆盖：
//      A. Eng->TimeSliceMs == 0 不轮转；B. 时间片未到不轮转；C. 时间片已到轮转（时间片到期与 RotateDue 更新、
//      被换出的在槽组挂上带 ROTATE 的 SUSPEND、CSG 请求写成 SUSPEND、组排到链尾，等槽组仍不绑槽、WaitSince 不被撤）；
//      D. 一个时间片最多换一次（RotateDue 未到时等满一片也不换）；E/F. BandSliceMs 覆盖（HIGH 100 ms 未到不换 / 20 ms 到了换）。
//      本用例前段走 MakeRoom 在"等槽组的 VM 拿不到 AS"时的按 VM 整组轮转（ForAs = TRUE）；后段（G 起）把等槽组改成能拿 AS，
//      走槽满且 AS 可得的 ForAs = FALSE 那一支：修复 RkgSchedPickSuspendScanLocked 的 Busy 候选被 Idle = !Busy 恒挡掉的缺陷
//      （修复前这一支 WStat.Rotates 递增与 ROTATE 挂起都不可观察）。断言全落在可观察状态（计数、槽上的挂起请求、接口页的
//      CSG 请求、组链），不看日志；时钟靠 kshim 的虚拟时钟，不 Sleep。
static VOID
SchedBindStep (PRKG_ENGINE Eng)
{
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedBindWaitingLocked(Eng);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
}

static VOID TestSchedRotateSliceGate (VOID)
{
  static SCHED_BIND_GROUP A, B, W;
  static RKG_KBO   Ring[3], Iface[3], Syncobjs[3];
  static UCHAR     RingMem[3][512];
  static UCHAR     IfaceMem[3][0x2000];
  static CSF_GLB_INPUT  GlbIn;
  static CSF_GLB_OUTPUT GlbOut;
  static CSF_CSG_INPUT  CsgIn[2];
  static CSF_CSG_OUTPUT CsgOut[2];
  static CSF_CS_INPUT   CsIn[2];
  static CSF_CS_OUTPUT  CsOut[2];
  static RKG_JOB   Pending[3];
  TEST_JOB_X *JA, *JB;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  ULONG64     Now, T0, Since;
  LONG        R0, RV0;
  const ULONG64 Slice = 500000ull;                     // TimeSliceMs 50 → 500 000 个 100 ns

  KmdCaseBegin("sched-rotate-slice-gate");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Eng->CsgSlotCount = 2;
  Eng->CsSlotCount = 1;
  Eng->CsgSlotsUsed = 2;                               // 槽满：BindStart 返回 BUSY，落到 MakeRoom
  Eng->Faulted = 0;
  Eng->CsgAckTimeoutMask = 0;
  Eng->TimeSliceMs = 50;
  Eng->FocusPresent = 0;
  Eng->FocusYield = 0;                                 // 焦点让出会跳过时间片门，这里关掉
  Eng->RotateDue = 0;

  // 两个在槽忙组（各有未完成作业：空闲换出这一路没有候选）+ 一个等槽组（待发作业、预留区已链接）。
  CsgWaitingGroup(&A, Eng, 4210u, RKG_GROUP_ACTIVE, &Ring[0], &Iface[0], &Syncobjs[0], RingMem[0], IfaceMem[0],
                   &Pending[0], 8u);
  RemoveEntryList(&Pending[0].Link);
  JA = TestJobAdd(&A.Queue[0], 1, NULL);
  KCHECK(JA != NULL, "the LOW in-slot group has one in-flight job");
  A.Group.Slot = 0;
  A.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_LOW;
  A.Group.BandSliceMs = 0;
  A.Group.BandGraceMs = 0;
  A.Group.SlotStart = GpuNow100ns() - 2000000ull;      // 连续在槽 200 ms：轮转的受害者侧时间片也满足
  InsertTailList(&Eng->WddmGroups, &A.Group.WddmLink);

  CsgWaitingGroup(&B, Eng, 4211u, RKG_GROUP_ACTIVE, &Ring[1], &Iface[1], &Syncobjs[1], RingMem[1], IfaceMem[1],
                   &Pending[1], 8u);
  RemoveEntryList(&Pending[1].Link);
  JB = TestJobAdd(&B.Queue[0], 2, NULL);
  KCHECK(JB != NULL, "the MEDIUM in-slot group has one in-flight job");
  B.Group.Slot = 1;
  B.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM;
  B.Group.BandSliceMs = 0;
  B.Group.BandGraceMs = 0;
  B.Group.SlotStart = GpuNow100ns() - 2000000ull;
  InsertTailList(&Eng->WddmGroups, &B.Group.WddmLink);

  CsgWaitingGroup(&W, Eng, 4212u, RKG_GROUP_CREATED, &Ring[2], &Iface[2], &Syncobjs[2], RingMem[2], IfaceMem[2],
                   &Pending[2], 8u);
  W.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_LOW;
  W.Group.BandSliceMs = 0;
  W.Group.BandGraceMs = 0;
  InsertTailList(&Eng->WddmGroups, &W.Group.WddmLink);
  // 等槽组的 VM 拿不到 AS（ActiveCnt 0、没有已占的 AS、也没有空 AS）：MakeRoom 走"按 VM 整组轮转"那一支，
  // 不经过槽满且 AS 可得时的 RkgSchedPickSuspendScanLocked。
  W.F.Vm.ActiveCnt = 0;
  W.F.Vm.AsId = 0;
  Eng->GpuInfo.as_present = 0ull;

  CsgSlotWire(Eng, 0, &CsgIn[0], &CsgOut[0], &CsIn[0], &CsOut[0], &A.Group);
  CsgSlotWire(Eng, 1, &CsgIn[1], &CsgOut[1], &CsIn[1], &CsOut[1], &B.Group);
  CsgIn[0].Req = CSF_CSG_STATE_START;
  CsgOut[0].Ack = CSF_CSG_STATE_START;
  CsgIn[1].Req = CSF_CSG_STATE_START;
  CsgOut[1].Ack = CSF_CSG_STATE_START;
  Now = GpuNow100ns();

  // A. TimeSliceMs = 0：关轮转。等槽组已武装一个时间片也不换。
  Eng->TimeSliceMs = 0;
  Since = Now - 10000000ull;
  W.Group.WaitSince = Since;
  R0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.RotateVms == R0 && Eng->WStat.Rotates == 0 && Eng->Slots[0].Susp.Origin == 0u &&
         Eng->Slots[0].Susp.SentAt == 0u && Eng->RotateDue == 0ull && Eng->WddmGroups.Flink == &A.Group.WddmLink &&
         W.Group.WaitSince == Since && W.Group.Slot < 0,
    "TimeSliceMs 0 turns rotation off: rotate_vms %ld (want %ld), rotates %ld (want 0), suspend origin %02lx, sent at %llu, "
    "rotate due %llu, chain head is the slot-0 group %u, waiting group slot %ld, wait since %llu (want %llu)",
    (LONG)Eng->WStat.RotateVms, R0, (LONG)Eng->WStat.Rotates, Eng->Slots[0].Susp.Origin,
    (unsigned long long)Eng->Slots[0].Susp.SentAt, (unsigned long long)Eng->RotateDue, A.Group.Handle, W.Group.Slot,
    (unsigned long long)W.Group.WaitSince, (unsigned long long)Since);

  // B. 时间片未到：已等 20 ms < 50 ms，不换；组链不动。
  Eng->TimeSliceMs = 50;
  Since = Now - 200000ull;
  W.Group.WaitSince = Since;
  R0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.RotateVms == R0 && Eng->WStat.Rotates == 0 && Eng->Slots[0].Susp.Origin == 0u &&
         Eng->Slots[0].Susp.SentAt == 0u && Eng->RotateDue == 0ull && Eng->WddmGroups.Flink == &A.Group.WddmLink &&
         W.Group.WaitSince == Since && W.Group.Slot < 0,
    "20 ms of a 50 ms slice: no rotation. rotate_vms %ld (want %ld), rotates %ld (want 0), suspend origin %02lx, "
    "rotate due %llu, chain head is the slot-0 group %u, wait since %llu (want %llu)",
    (LONG)Eng->WStat.RotateVms, R0, (LONG)Eng->WStat.Rotates, Eng->Slots[0].Susp.Origin,
    (unsigned long long)Eng->RotateDue, A.Group.Handle, (unsigned long long)W.Group.WaitSince, (unsigned long long)Since);

  // C. 时间片已到：已等 60 ms ≥ 50 ms，整组轮转一个在槽忙 VM。等槽组档位 LOW（MaxTier 0），受害者是 LOW 的 A。
  Since = Now - 600000ull;
  W.Group.WaitSince = Since;
  T0 = GpuNow100ns();
  R0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.RotateVms == R0 + 1 && Eng->WStat.Rotates == 0 &&
         Eng->Slots[0].Susp.Origin == (RKG_SUSP_VM | RKG_SUSP_ROTATE) && Eng->Slots[0].Susp.SentAt == T0 &&
         Eng->RotateDue == T0 + Slice && (CsgIn[0].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         Eng->Slots[0].Group == &A.Group && A.Group.Slot == 0 && A.Group.State == RKG_GROUP_ACTIVE &&
         Eng->WddmGroups.Blink == &A.Group.WddmLink && W.Group.Slot < 0 && W.Group.WaitSince == Since,
    "60 ms of a 50 ms slice rotates one busy in-slot VM: rotate_vms %ld (want %ld), rotates %ld (want 0), victim group %u "
    "CSG %ld origin %02lx sent at %llu (want %llu), rotate due %llu (want %llu), CSG req state %u (want SUSPEND %u), "
    "victim still on slot, victim now at chain tail, waiting group slot %ld wait since %llu (want %llu)",
    (LONG)Eng->WStat.RotateVms, R0 + 1, (LONG)Eng->WStat.Rotates, A.Group.Handle, A.Group.Slot,
    Eng->Slots[0].Susp.Origin, (unsigned long long)Eng->Slots[0].Susp.SentAt, (unsigned long long)T0,
    (unsigned long long)Eng->RotateDue, (unsigned long long)(T0 + Slice), CsgIn[0].Req & CSF_CSG_STATE_MASK,
    CSF_CSG_STATE_SUSPEND, W.Group.Slot, (unsigned long long)W.Group.WaitSince, (unsigned long long)Since);

  // D. 一个时间片最多换一次：上一个时间片刚换过（RotateDue 未到）时，等槽组已等满一片也不换。
  Eng->Slots[0].Susp.Origin = 0u;
  Eng->Slots[0].Susp.SentAt = 0u;
  R0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.RotateVms == R0 && Eng->WStat.Rotates == 0 && Eng->Slots[0].Susp.Origin == 0u &&
         Eng->Slots[0].Susp.SentAt == 0u && Eng->RotateDue == T0 + Slice && Eng->WddmGroups.Blink == &A.Group.WddmLink,
    "one rotation per slice: the next round waits for RotateDue. rotate_vms %ld (want %ld), rotates %ld (want 0), "
    "suspend origin %02lx, rotate due %llu (want %llu), victim at chain tail %u",
    (LONG)Eng->WStat.RotateVms, R0, (LONG)Eng->WStat.Rotates, Eng->Slots[0].Susp.Origin,
    (unsigned long long)Eng->RotateDue, (unsigned long long)(T0 + Slice), A.Group.Handle);

  // E. BandSliceMs 覆盖：HIGH 档组自己的片长 100 ms，60 ms 还没到 → 不换（引擎缺省 50 ms 时这里就会换）。
  Eng->RotateDue = 0ull;
  W.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_HIGH;
  W.Group.BandSliceMs = 100;
  Since = Now - 600000ull;
  W.Group.WaitSince = Since;
  R0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.RotateVms == R0 && Eng->WStat.Rotates == 0 && Eng->Slots[0].Susp.Origin == 0u &&
         Eng->Slots[0].Susp.SentAt == 0u && Eng->RotateDue == 0ull && Eng->WddmGroups.Blink == &A.Group.WddmLink &&
         W.Group.BandSliceMs == 100u && W.Group.WaitSince == Since,
    "a 100 ms band slice (HIGH group) is not reached at 60 ms: rotate_vms %ld (want %ld), rotates %ld (want 0), "
    "suspend origin %02lx, band slice %lu, wait since %llu (want %llu)", (LONG)Eng->WStat.RotateVms, R0,
    (LONG)Eng->WStat.Rotates, Eng->Slots[0].Susp.Origin, W.Group.BandSliceMs,
    (unsigned long long)W.Group.WaitSince, (unsigned long long)Since);

  // F. 同一档、同一已等时长，BandSliceMs 20 ms（低于引擎缺省）→ 片长已到，整组换出 A（受害者侧仍按 TimeSliceMs 定间隔）。
  W.Group.BandSliceMs = 20;
  W.Group.WaitSince = Now - 600000ull;
  T0 = GpuNow100ns();
  R0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.RotateVms == R0 + 1 && Eng->WStat.Rotates == 0 &&
         Eng->Slots[0].Susp.Origin == (RKG_SUSP_VM | RKG_SUSP_ROTATE) && Eng->Slots[0].Susp.SentAt == T0 &&
         Eng->RotateDue == T0 + Slice && (CsgIn[0].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         Eng->WddmGroups.Blink == &A.Group.WddmLink && W.Group.Slot < 0,
    "a 20 ms band slice is reached at 60 ms: rotate_vms %ld (want %ld), rotates %ld (want 0), victim origin %02lx sent at %llu "
    "(want %llu), rotate due %llu (want %llu), CSG req state %u (want SUSPEND %u), victim at chain tail, waiting group slot %ld",
    (LONG)Eng->WStat.RotateVms, R0 + 1, (LONG)Eng->WStat.Rotates, Eng->Slots[0].Susp.Origin,
    (unsigned long long)Eng->Slots[0].Susp.SentAt, (unsigned long long)T0, (unsigned long long)Eng->RotateDue,
    (unsigned long long)(T0 + Slice), CsgIn[0].Req & CSF_CSG_STATE_MASK, CSF_CSG_STATE_SUSPEND, W.Group.Slot);

  // ---- G 起：槽满且 AS 可得 → RkgSchedRotateLocked(ForAs = FALSE)，走 RkgSchedPickSuspendScanLocked(Busy = TRUE) ----
  // 统一复位两槽/三组现场：清挂起请求、CSG 接口页回 START、两组都在槽且能运行、链序 A,B,W（受害者 A 不在链尾，
  // 才能看出挪到链尾）、让等待组 W 能取得 AS（ActiveCnt > 0 → RkgVmAsAvailable 放行）。
  Eng->Slots[0].Susp.Origin = 0u;
  Eng->Slots[0].Susp.SentAt = 0u;
  Eng->Slots[1].Susp.Origin = 0u;
  Eng->Slots[1].Susp.SentAt = 0u;
  CsgIn[0].Req = CSF_CSG_STATE_START;
  CsgOut[0].Ack = CSF_CSG_STATE_START;
  CsgIn[1].Req = CSF_CSG_STATE_START;
  CsgOut[1].Ack = CSF_CSG_STATE_START;
  A.TilerOom = 0u;
  B.TilerOom = 0u;
  A.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM;
  B.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM;
  A.Group.BandSliceMs = 0;
  B.Group.BandSliceMs = 0;
  A.Group.BandGraceMs = 0;
  B.Group.BandGraceMs = 0;
  W.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM;
  W.Group.BandSliceMs = 0;
  W.Group.BandGraceMs = 0;
  W.F.Vm.ActiveCnt = 1;                                 // 能取得 AS：不再落到按 VM 整组换出（ForAs = TRUE）
  W.F.Vm.AsId = 0;
  RemoveEntryList(&A.Group.WddmLink);
  RemoveEntryList(&B.Group.WddmLink);
  RemoveEntryList(&W.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &A.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &B.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &W.Group.WddmLink);
  A.Group.SlotStart = Now - 3000000ull;                // 连续在槽 300 ms（最老）
  B.Group.SlotStart = Now - 1000000ull;                // 连续在槽 100 ms
  W.Group.WaitSince = Now - 600000ull;                 // 等槽 60 ms ≥ 片长 50 ms
  Eng->RotateDue = 0ull;
  Eng->TimeSliceMs = 50;

  // G. TimeSliceMs = 0：ForAs = FALSE 这一支同样关闭，不轮转。
  Eng->TimeSliceMs = 0;
  R0 = Eng->WStat.Rotates;
  RV0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->WStat.RotateVms == RV0 && Eng->Slots[0].Susp.Origin == 0u &&
         Eng->Slots[0].Susp.SentAt == 0u && Eng->RotateDue == 0ull &&
         (CsgIn[0].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START && Eng->WddmGroups.Flink == &A.Group.WddmLink &&
         W.Group.Slot < 0 && W.Group.WaitSince == Now - 600000ull,
    "ForAs=FALSE branch: TimeSliceMs 0 turns rotation off: rotates %ld (want %ld), rotate_vms %ld (want %ld), origin %02lx, "
    "sent at %llu, rotate due %llu, CSG req state %u (want START), chain head %u, waiting slot %ld",
    (LONG)Eng->WStat.Rotates, R0, (LONG)Eng->WStat.RotateVms, RV0, Eng->Slots[0].Susp.Origin,
    (unsigned long long)Eng->Slots[0].Susp.SentAt, (unsigned long long)Eng->RotateDue,
    (CsgIn[0].Req & CSF_CSG_STATE_MASK), A.Group.Handle, W.Group.Slot);

  // H. 两个在槽组都没满时间片（20 ms / 10 ms < 50 ms）：不换；RotateDue 不动。
  Eng->TimeSliceMs = 50;
  A.Group.SlotStart = Now - 200000ull;                 // 20 ms
  B.Group.SlotStart = Now - 100000ull;                 // 10 ms
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[0].Susp.Origin == 0u && Eng->Slots[1].Susp.Origin == 0u &&
         Eng->RotateDue == 0ull && Eng->WddmGroups.Flink == &A.Group.WddmLink && W.Group.Slot < 0,
    "ForAs=FALSE branch: no in-slot group has finished its slice (20/10 ms of 50 ms) -> no rotation: rotates %ld (want %ld), "
    "origins %02lx/%02lx, rotate due %llu, chain head %u, waiting slot %ld",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[0].Susp.Origin, Eng->Slots[1].Susp.Origin,
    (unsigned long long)Eng->RotateDue, A.Group.Handle, W.Group.Slot);

  // I. MaxTier 不够：等槽组 LOW（MaxTier 0），两个在槽组都是 MEDIUM（tier 1）→ 一个都不换。
  A.Group.SlotStart = Now - 3000000ull;
  B.Group.SlotStart = Now - 1000000ull;
  W.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_LOW;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[0].Susp.Origin == 0u && Eng->Slots[1].Susp.Origin == 0u &&
         Eng->RotateDue == 0ull && Eng->WddmGroups.Flink == &A.Group.WddmLink,
    "ForAs=FALSE branch: a LOW waiting group (MaxTier 0) never rotates a MEDIUM in-slot group: rotates %ld (want %ld), "
    "origins %02lx/%02lx, rotate due %llu, chain head %u",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[0].Susp.Origin, Eng->Slots[1].Susp.Origin,
    (unsigned long long)Eng->RotateDue, A.Group.Handle);
  W.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM;

  // J. 挂起门关（预留区不可达）：两个候选都被 RkgGroupSuspendGateLocked 挡下 → 不换、不发 SUSPEND。
  A.F.P.LinkedMask[0] = 0u;
  B.F.P.LinkedMask[0] = 0u;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[0].Susp.Origin == 0u && Eng->Slots[1].Susp.Origin == 0u &&
         (CsgIn[0].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START && Eng->RotateDue == 0ull &&
         Eng->WddmGroups.Flink == &A.Group.WddmLink,
    "ForAs=FALSE branch: suspend gate closed (reservation not linked) -> no victim: rotates %ld (want %ld), origins %02lx/%02lx, "
    "CSG req state %u, rotate due %llu, chain head %u",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[0].Susp.Origin, Eng->Slots[1].Susp.Origin,
    (CsgIn[0].Req & CSF_CSG_STATE_MASK), (unsigned long long)Eng->RotateDue, A.Group.Handle);
  A.F.P.LinkedMask[0] = 0xFFFFFFFFu;
  B.F.P.LinkedMask[0] = 0xFFFFFFFFu;

  // K. 最老候选 A 有待应答 TILER_OOM（TilerOom != 0）：跳过 A，换同样满片的 B（槽 1）；且不向 A 发 SUSPEND。
  A.TilerOom = 1u;
  T0 = GpuNow100ns();
  R0 = Eng->WStat.Rotates;
  RV0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 + 1 && Eng->WStat.RotateVms == RV0 && Eng->Slots[0].Susp.Origin == 0u &&
         Eng->Slots[1].Susp.Origin == RKG_SUSP_ROTATE && Eng->Slots[1].Susp.SentAt == T0 &&
         (CsgIn[0].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START &&
         (CsgIn[1].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND && Eng->RotateDue == T0 + Slice &&
         Eng->WddmGroups.Blink == &B.Group.WddmLink && Eng->WddmGroups.Flink == &A.Group.WddmLink &&
         B.Group.Slot == 1 && W.Group.Slot < 0,
    "ForAs=FALSE branch: a candidate with a pending TILER_OOM is skipped, the next same-tier in-slot group (slot 1) rotates: "
    "rotates %ld (want %ld), rotate_vms %ld (want %ld), origins %02lx/%02lx, sent at %llu (want %llu), CSG req %u/%u, "
    "rotate due %llu (want %llu), chain head %u, tail %u, waiting slot %ld",
    (LONG)Eng->WStat.Rotates, R0 + 1, (LONG)Eng->WStat.RotateVms, RV0, Eng->Slots[0].Susp.Origin,
    Eng->Slots[1].Susp.Origin, (unsigned long long)Eng->Slots[1].Susp.SentAt, (unsigned long long)T0,
    (CsgIn[0].Req & CSF_CSG_STATE_MASK), (CsgIn[1].Req & CSF_CSG_STATE_MASK), (unsigned long long)Eng->RotateDue,
    (unsigned long long)(T0 + Slice), A.Group.Handle, B.Group.Handle, W.Group.Slot);
  A.TilerOom = 0u;

  // L. 槽 1 的 B 已是 TILER_OOM 之外的已有挂起请求时也不被重选；但成功路径前先还原 B 的现场。
  Eng->Slots[1].Susp.Origin = 0u;
  Eng->Slots[1].Susp.SentAt = 0u;
  CsgIn[1].Req = CSF_CSG_STATE_START;
  CsgOut[1].Ack = CSF_CSG_STATE_START;
  Eng->RotateDue = 0ull;
  RemoveEntryList(&A.Group.WddmLink);
  RemoveEntryList(&B.Group.WddmLink);
  RemoveEntryList(&W.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &A.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &B.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &W.Group.WddmLink);
  A.Group.SlotStart = Now - 3000000ull;                // 300 ms（同档最老 → 选中 A）
  B.Group.SlotStart = Now - 1000000ull;                // 100 ms
  W.Group.WaitSince = Now - 600000ull;
  T0 = GpuNow100ns();
  R0 = Eng->WStat.Rotates;
  RV0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 + 1 && Eng->WStat.RotateVms == RV0 &&
         Eng->Slots[0].Susp.Origin == RKG_SUSP_ROTATE && Eng->Slots[0].Susp.SentAt == T0 &&
         Eng->Slots[1].Susp.Origin == 0u && Eng->Slots[1].Susp.SentAt == 0u &&
         (CsgIn[0].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         (CsgIn[1].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START && Eng->RotateDue == T0 + Slice &&
         Eng->WddmGroups.Flink == &B.Group.WddmLink && Eng->WddmGroups.Blink == &A.Group.WddmLink &&
         A.Group.Slot == 0 && A.Group.State == RKG_GROUP_ACTIVE && B.Group.Slot == 1 && W.Group.Slot < 0 &&
         W.Group.WaitSince == Now - 600000ull && Eng->FocusYield == FALSE,
    "ForAs=FALSE branch (slot full, AS available): rotates the same-tier group on its slot longest (slot 0, group %u) with "
    "origin ROTATE, moves it to the chain tail, leaves the other slot alone, waiting group still off slot: rotates %ld "
    "(want %ld), rotate_vms %ld (want %ld), origins %02lx/%02lx, sent at %llu (want %llu), CSG req state %u/%u, rotate due "
    "%llu (want %llu), chain head %u tail %u, slots %ld/%ld, waiting slot %ld wait since %llu (want %llu)",
    A.Group.Handle, (LONG)Eng->WStat.Rotates, R0 + 1, (LONG)Eng->WStat.RotateVms, RV0, Eng->Slots[0].Susp.Origin,
    Eng->Slots[1].Susp.Origin, (unsigned long long)Eng->Slots[0].Susp.SentAt, (unsigned long long)T0,
    (CsgIn[0].Req & CSF_CSG_STATE_MASK), (CsgIn[1].Req & CSF_CSG_STATE_MASK), (unsigned long long)Eng->RotateDue,
    (unsigned long long)(T0 + Slice), B.Group.Handle, A.Group.Handle, A.Group.Slot, B.Group.Slot, W.Group.Slot,
    (unsigned long long)W.Group.WaitSince, (unsigned long long)(Now - 600000ull));

  // M. NotifyFocusPresent：热点出现后的让出检查允许高档等槽组跳过时间片等待与 RotateDue 门；先验证两道门挡住，再置
  //    Eng->FocusPresent = 1（BindWaiting 消费成 FocusYield，RkgSchedRotateLocked 消费），HIGH 等槽组把同档在槽组换出去。
  Eng->Slots[0].Susp.Origin = 0u;
  Eng->Slots[0].Susp.SentAt = 0u;
  CsgIn[0].Req = CSF_CSG_STATE_START;
  CsgOut[0].Ack = CSF_CSG_STATE_START;
  RemoveEntryList(&A.Group.WddmLink);
  RemoveEntryList(&B.Group.WddmLink);
  RemoveEntryList(&W.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &A.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &B.Group.WddmLink);
  InsertTailList(&Eng->WddmGroups, &W.Group.WddmLink);
  A.Group.SlotStart = Now - 3000000ull;
  B.Group.SlotStart = Now - 1000000ull;
  W.Group.Prio = RKGPU_PANTHOR_GROUP_PRIORITY_HIGH;
  W.Group.BandSliceMs = 0;
  W.Group.WaitSince = Now - 10000ull;                  // 只等了 1 ms < 50 ms 片长
  Eng->RotateDue = Now + 10000000ull;                  // 上一片还没过（足够远的将来）
  Eng->FocusYield = FALSE;
  Eng->FocusPresent = 0;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[0].Susp.Origin == 0u && Eng->RotateDue == Now + 10000000ull &&
         Eng->WddmGroups.Flink == &A.Group.WddmLink && W.Group.Slot < 0 && W.Group.WaitSince == Now - 10000ull,
    "focus yield control: without NotifyFocusPresent both the waiting slice (1 ms) and RotateDue block the rotation: "
    "rotates %ld (want %ld), origin %02lx, rotate due %llu (want %llu), chain head %u, waiting slot %ld",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[0].Susp.Origin, (unsigned long long)Eng->RotateDue,
    (unsigned long long)(Now + 10000000ull), A.Group.Handle, W.Group.Slot);

  Eng->FocusPresent = 1;                               // 同 DxgkDdiNotifyFocusPresent 的原子标志（该 DDI 另叫醒调度线程）
  T0 = GpuNow100ns();
  R0 = Eng->WStat.Rotates;
  RV0 = Eng->WStat.RotateVms;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 + 1 && Eng->WStat.RotateVms == RV0 &&
         Eng->Slots[0].Susp.Origin == RKG_SUSP_ROTATE && Eng->Slots[0].Susp.SentAt == T0 &&
         (CsgIn[0].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         Eng->WddmGroups.Blink == &A.Group.WddmLink && Eng->RotateDue == T0 + Slice &&
         Eng->FocusPresent == 0 && Eng->FocusYield == FALSE && Eng->FocusChecks != 0 &&
         W.Group.Slot < 0 && A.Group.Slot == 0,
    "focus yield: a HIGH waiting group rotates the same-tier in-slot group (slot 0) out skipping both gates: rotates %ld "
    "(want %ld), rotate_vms %ld (want %ld), origin %02lx, sent at %llu (want %llu), CSG req state %u, tail %u, rotate due "
    "%llu (want %llu), focus present %ld, focus yield %u, focus checks %ld, waiting slot %ld",
    (LONG)Eng->WStat.Rotates, R0 + 1, (LONG)Eng->WStat.RotateVms, RV0, Eng->Slots[0].Susp.Origin,
    (unsigned long long)Eng->Slots[0].Susp.SentAt, (unsigned long long)T0, (CsgIn[0].Req & CSF_CSG_STATE_MASK),
    A.Group.Handle, (unsigned long long)Eng->RotateDue, (unsigned long long)(T0 + Slice), Eng->FocusPresent,
    Eng->FocusYield, Eng->FocusChecks, W.Group.Slot);

  TestJobsFreeLeft(&A.Queue[0]);
  TestJobsFreeLeft(&B.Queue[0]);
  RemoveEntryList(&A.Group.WddmLink);
  RemoveEntryList(&B.Group.WddmLink);
  RemoveEntryList(&W.Group.WddmLink);
  Eng->Slots[0].Susp.Origin = 0u;
  Eng->Slots[0].Susp.SentAt = 0u;
  Eng->Slots[0].Group = NULL;
  Eng->Slots[0].In = NULL;
  Eng->Slots[0].Out = NULL;
  Eng->Slots[0].CsIn[0] = NULL;
  Eng->Slots[0].CsOut[0] = NULL;
  Eng->Slots[1].Susp.Origin = 0u;
  Eng->Slots[1].Susp.SentAt = 0u;
  Eng->Slots[1].Group = NULL;
  Eng->Slots[1].In = NULL;
  Eng->Slots[1].Out = NULL;
  Eng->Slots[1].CsIn[0] = NULL;
  Eng->Slots[1].CsOut[0] = NULL;
  Eng->CsgSlotsUsed = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 槽未满、双同档在槽组竞争端点（D12-ADV-RT:cts-rtp）的受控让出 -----------------------------------------------
// 现场：组 8912（CSG 2、tier 1 MEDIUM、fw prio 13、连续在槽 200 ms、持端点 status_ep_cur 4）与 dwm 组 4103（CSG 6、
// tier 1、fw prio 9（MEDIUM 在 CSG 6 的公式值）、队列阻塞原因 5 RESOURCE、已无进展 1050 ms）同在 8 槽中的 2 槽（槽未满）。期望：SchedBindStep 走
// BindWaiting 末尾的公平让出，在等待组 5 s 作业超时前对 8912 发 RKG_SUSP_ROTATE SUSPEND（origin ROTATE、无 ENDPOINT_CONFIG、
// 无 ENDPOINT_REQ 重排）、挪链尾并记 KeepSlot 占位；确认离槽后 KeepSlot 占位让它在槽外留一片（BindWaiting 暂不绑回），
// 等待组保持 ACTIVE/未判超时。另核单活跃组、等待阈值内外、时间片内外、档位隔离（低档等待组不能挤中/高档；高档等待组可挤
// 中档）、挂起门/待处理 OOM/已有挂起/状态刷新在途逐项守卫、续期兜底 RENEW_RES 的同/高档让出与高档隔离。
typedef struct _FAIR_YIELD_RIG {
  SCHED_BIND_GROUP G[2];                               // 0 = 持端点组（CSG 2），1 = 等待组（CSG 6）
  RKG_JOB          Pending[2];
  RKG_KBO          Ring[2], Iface[2], Syncobjs[2];
  UCHAR            RingMem[2][512];
  UCHAR            IfaceMem[2][0x2000];
  CSF_GLB_INPUT    GlbIn;
  CSF_GLB_OUTPUT   GlbOut;
  CSF_CSG_INPUT    CsgIn[8];
  CSF_CSG_OUTPUT   CsgOut[8];
  CSF_CS_INPUT     CsIn[8];
  CSF_CS_OUTPUT    CsOut[8];
} FAIR_YIELD_RIG;

static VOID
FairYieldRigReset (PRKG_ENGINE Eng, FAIR_YIELD_RIG *R, ULONG64 Now)
{
  RKG_GROUP *H = &R->G[0].Group;
  RKG_GROUP *W = &R->G[1].Group;

  FakeProcInit(&R->G[0].F, Eng);
  FakeProcInit(&R->G[1].F, Eng);
  H->Vm = &R->G[0].F.Vm;
  W->Vm = &R->G[1].F.Vm;
  Eng->Slots[2].Group = H;
  Eng->Slots[6].Group = W;
  Eng->Slots[2].Susp.Origin = 0u;
  Eng->Slots[2].Susp.SentAt = 0u;
  Eng->Slots[2].Susp.HeldAt = 0u;
  Eng->Slots[6].Susp.Origin = 0u;
  Eng->Slots[6].Susp.SentAt = 0u;
  Eng->Slots[6].Susp.HeldAt = 0u;
  R->CsgIn[2].Req = CSF_CSG_STATE_START;
  R->CsgOut[2].Ack = CSF_CSG_STATE_START;
  R->CsgIn[6].Req = CSF_CSG_STATE_START;
  R->CsgOut[6].Ack = CSF_CSG_STATE_START;
  R->CsgOut[2].StatusEndpointCurrent = 0x4u;           // 持端点组分到执行端点
  R->CsOut[2].StatusBlockedReason = RKG_JT_BLOCKED_UNBLOCKED;
  R->CsOut[2].StatusScoreboards = 1u;
  R->CsgOut[6].StatusEndpointCurrent = 0u;
  R->CsOut[6].StatusBlockedReason = RKG_JT_BLOCKED_RESOURCE;
  R->CsOut[6].StatusScoreboards = 0u;
  H->Slot = 2;
  H->KeepSlot = -1;
  H->WaitSince = 0;
  H->State = RKG_GROUP_ACTIVE;
  H->Prio = RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM;
  H->FwPrio = 13u;
  H->SlotStart = Now - 2000000ull;                     // 连续在槽 200 ms（> 50 ms 片长）
  H->ExecQueues = 1u;
  H->StatusUpdateSentAt = 0;
  H->Timedout = FALSE;
  H->Fatal = FALSE;
  H->FatalQueues = 0;
  H->Destroyed = FALSE;
  R->G[0].TilerOom = 0u;
  R->G[0].Queue[0].LastProgress = Now - 1000000ull;
  W->Slot = 6;
  W->KeepSlot = -1;
  W->WaitSince = 0;
  W->State = RKG_GROUP_ACTIVE;
  W->Prio = RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM;
  W->FwPrio = 9u;                                      // MEDIUM 在 CSG 6 的公式值 8 + (7 - 6) = 9（< 持端点组 CSG 2 的 13）
  W->SlotStart = Now - 1000000ull;
  W->ExecQueues = 0u;
  W->IdleQueues = 0u;
  W->BlockedQueues = 0u;
  W->StatusUpdateSentAt = 0;
  W->StatusSyncAt = Now;                               // 位图在当前上槽之后刷新过（续期改判的 Fresh）
  W->Timedout = FALSE;
  W->Fatal = FALSE;
  W->FatalQueues = 0;
  W->Destroyed = FALSE;
  W->JtRenewAt = 0;
  R->G[1].TilerOom = 0u;
  R->G[1].Queue[0].LastProgress = Now - 10500000ull;   // 等资源 1050 ms ≥ 1000 ms 公平阈值，远小于 5 s 作业超时
  R->G[1].Queue[0].Deadline = R->G[1].Queue[0].LastProgress + (ULONG64)Eng->JobTimeoutMs * 10000u;
  R->G[1].Queue[0].JtRenews = 0;
  R->G[1].Queue[0].JtResRenews = 0;
  R->G[1].Queue[0].SuspSince = 0;
  RemoveEntryList(&H->WddmLink);
  RemoveEntryList(&W->WddmLink);
  InsertTailList(&Eng->WddmGroups, &H->WddmLink);     // 链序：持端点组在前、等待组在后
  InsertTailList(&Eng->WddmGroups, &W->WddmLink);
  Eng->RotateDue = 0;
}

static VOID
FairYieldPollStep (PRKG_ENGINE Eng)
{
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
}

static VOID TestSchedFairEndpointYield (VOID)
{
  static FAIR_YIELD_RIG R;
  PGPU_DEVICE   Dev;
  PRKG_ENGINE   Eng;
  RKG_GROUP    *H, *W;
  TEST_JOB_X   *J0, *J1;
  ULONG64       Now, T0, T1;
  LONG          R0;
  uint32_t      Plan;

  KmdCaseBegin("sched-fair-endpoint-yield");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  RtlZeroMemory(&R, sizeof R);
  RtlZeroMemory(&R.GlbIn, sizeof R.GlbIn);
  RtlZeroMemory(&R.GlbOut, sizeof R.GlbOut);
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &R.GlbIn;
  Dev->Fw.GlbOut = &R.GlbOut;
  Eng->CsgSlotCount = 8;                               // 8 槽只占 2 槽（槽未满）
  Eng->CsSlotCount = 1;
  Eng->CsgSlotsUsed = 2;
  Eng->Faulted = 0;
  Eng->CsgAckTimeoutMask = 0;
  Eng->HwSchActive = 1;                                // 硬件调度：端点由固件按 FwPrio 仲裁
  Eng->TimeSliceMs = 50;
  Eng->JobTimeoutMs = 5000;
  Eng->StallKickMs = 0;
  Eng->RotateDue = 0;
  Eng->FocusPresent = 0;
  Eng->FocusYield = 0;
  Eng->WStat.Rotates = 0;
  Eng->WStat.SuspendTimeouts = 0;
  Eng->PreemptSuspWaits = 0;

  CsgWaitingGroup(&R.G[0], Eng, 8912u, RKG_GROUP_ACTIVE, &R.Ring[0], &R.Iface[0], &R.Syncobjs[0], R.RingMem[0],
                  R.IfaceMem[0], &R.Pending[0], 8u);
  RemoveEntryList(&R.Pending[0].Link);
  J0 = TestJobAdd(&R.G[0].Queue[0], 1, NULL);
  CsgWaitingGroup(&R.G[1], Eng, 4103u, RKG_GROUP_ACTIVE, &R.Ring[1], &R.Iface[1], &R.Syncobjs[1], R.RingMem[1],
                  R.IfaceMem[1], &R.Pending[1], 8u);
  RemoveEntryList(&R.Pending[1].Link);
  J1 = TestJobAdd(&R.G[1].Queue[0], 2, NULL);
  KCHECK(J0 != NULL && J1 != NULL, "both groups have one in-flight job");
  CsgSlotWire(Eng, 2, &R.CsgIn[2], &R.CsgOut[2], &R.CsIn[2], &R.CsOut[2], &R.G[0].Group);
  CsgSlotWire(Eng, 6, &R.CsgIn[6], &R.CsgOut[6], &R.CsIn[6], &R.CsOut[6], &R.G[1].Group);
  H = &R.G[0].Group;
  W = &R.G[1].Group;
  H->Eng = Eng;
  W->Eng = Eng;
  kshim_clock_advance_us(100000);                      // 虚拟时钟起点 1 s：先推 100 ms，1000 ms 阈值不会越过时钟零点
  Now = GpuNow100ns();
  R.G[0].F.Vm.Ref = 1;
  R.G[1].F.Vm.Ref = 1;
  FairYieldRigReset(Eng, &R, Now);
  H->Ref = 2;                                          // 解绑时放掉槽引用后仍余 1（本用例不建内核对象）

  // 1. 双同档在槽组竞争端点（CSG 2 fw 13 压 CSG 6 fw 12）：等待组未满 5 s 前持端点组即被让出。
  T0 = GpuNow100ns();
  SchedBindStep(Eng);
  KCHECK(Eng->Slots[2].Susp.Origin == RKG_SUSP_ROTATE && Eng->Slots[2].Susp.SentAt == T0 &&
         (R.CsgIn[2].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         Eng->Slots[6].Susp.Origin == 0u && Eng->Slots[6].Susp.SentAt == 0u &&
         Eng->WStat.Rotates == 1 && Eng->RotateDue == T0 + 500000ull &&
         H->KeepSlot == RKG_JT_KEEP_FAIR_HOLD &&
         Eng->WddmGroups.Flink == &W->WddmLink && Eng->WddmGroups.Blink == &H->WddmLink &&
         H->Slot == 2 && H->State == RKG_GROUP_ACTIVE && !H->Timedout &&
         W->Slot == 6 && W->State == RKG_GROUP_ACTIVE && !W->Timedout &&
         Eng->WStat.SuspendTimeouts == 0 &&
         T0 < R.G[1].Queue[0].LastProgress + (ULONG64)Eng->JobTimeoutMs * 10000u,
    "slot not full, two same-tier in-slot groups compete for the endpoint: the fw prio 13 holder (CSG 2) is suspended "
    "with origin ROTATE and moved to the chain tail before the waiter's timeout, waiter (CSG 6) stays ACTIVE: origin %02lx "
    "sent at %llu (want %llu), CSG req state %u (want SUSPEND), waiter origin %02lx, rotates %ld (want 1), rotate due %llu "
    "(want %llu), holder keep slot %ld, chain head %u tail %u, slots %ld/%ld, timedout %u/%u, suspend timeouts %ld",
    Eng->Slots[2].Susp.Origin, (unsigned long long)Eng->Slots[2].Susp.SentAt, (unsigned long long)T0,
    (R.CsgIn[2].Req & CSF_CSG_STATE_MASK), Eng->Slots[6].Susp.Origin, (LONG)Eng->WStat.Rotates,
    (unsigned long long)Eng->RotateDue, (unsigned long long)(T0 + 500000ull), H->KeepSlot, W->Handle, H->Handle,
    H->Slot, W->Slot, W->Timedout, H->Timedout, (LONG)Eng->WStat.SuspendTimeouts);

  // 2. 固件确认 SUSPEND → 解绑；KeepSlot 占位生效：下一趟 BindWaiting 把持端点组先留在槽外，不立刻绑回。
  R.CsgOut[2].Ack = R.CsgIn[2].Req;
  FairYieldPollStep(Eng);
  KCHECK(H->State == RKG_GROUP_SUSPENDED && H->Slot < 0 && Eng->Slots[2].Group == NULL &&
         Eng->Slots[2].Susp.Origin == 0u && H->KeepSlot == RKG_JT_KEEP_FAIR_HOLD && H->WaitSince != 0 &&
         W->Slot == 6 && W->State == RKG_GROUP_ACTIVE && Eng->Slots[6].Group == W,
    "acked fairness SUSPEND unbinds the holder and keeps the fairness-hold marker with a timestamp: state %lu slot %ld "
    "slot group %p origin %02lx keep slot %ld wait since %llu, waiter slot %ld",
    H->State, H->Slot, (VOID *)Eng->Slots[2].Group, Eng->Slots[2].Susp.Origin, H->KeepSlot,
    (unsigned long long)H->WaitSince, W->Slot);
  T1 = H->WaitSince;
  SchedBindStep(Eng);
  KCHECK(H->Slot < 0 && H->State == RKG_GROUP_SUSPENDED && H->KeepSlot == RKG_JT_KEEP_FAIR_HOLD &&
         H->WaitSince == T1 && Eng->Slots[2].Group == NULL &&
         (R.CsgIn[2].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         W->Slot == 6 && Eng->WStat.Rotates == 1,
    "within the fairness hold slice the unbound holder is not rebound, the slot stays free for the waiter: slot %ld state "
    "%lu keep slot %ld wait since %llu (want %llu), slot group %p, CSG req state %u, waiter slot %ld, rotates %ld",
    H->Slot, H->State, H->KeepSlot, (unsigned long long)H->WaitSince, (unsigned long long)T1,
    (VOID *)Eng->Slots[2].Group, (R.CsgIn[2].Req & CSF_CSG_STATE_MASK), W->Slot, (LONG)Eng->WStat.Rotates);

  // 3. 单活跃在槽组：另一个组不在槽 → 零额外挂起；阈值以内、档位隔离、挂起守卫逐项翻转也都不发。
  Now = GpuNow100ns();
  FairYieldRigReset(Eng, &R, Now);
  Eng->Slots[6].Group = NULL;
  W->Slot = -1;
  R0 = Eng->WStat.Rotates;
  T0 = Eng->Slots[2].Susp.SentAt;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u && Eng->Slots[2].Susp.SentAt == 0u &&
         (R.CsgIn[2].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START && Eng->RotateDue == 0ull,
    "a single active in-slot group keeps everything off the firmware: rotates %ld (want %ld), holder origin %02lx sent %llu, "
    "CSG req state %u (want START), rotate due %llu", (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin,
    (unsigned long long)Eng->Slots[2].Susp.SentAt, (R.CsgIn[2].Req & CSF_CSG_STATE_MASK),
    (unsigned long long)Eng->RotateDue);
  (VOID)T0;

  // 档位隔离：LOW 等待组不能挤 MEDIUM 持端点组。
  FairYieldRigReset(Eng, &R, Now);
  W->Prio = RKGPU_PANTHOR_GROUP_PRIORITY_LOW;
  W->FwPrio = 6u;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u &&
         (R.CsgIn[2].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START,
    "a LOW waiter (tier 0) never forces a MEDIUM endpoint holder (tier 1) out: rotates %ld (want %ld), holder origin %02lx, "
    "CSG req state %u", (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin,
    (R.CsgIn[2].Req & CSF_CSG_STATE_MASK));

  // 低档压高档解饥饿：HIGH 等待组（tier 2，fw 8）能挤 MEDIUM 持端点组（tier 1，fw 13）。
  FairYieldRigReset(Eng, &R, Now);
  W->Prio = RKGPU_PANTHOR_GROUP_PRIORITY_HIGH;
  W->FwPrio = 8u;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 + 1 && Eng->Slots[2].Susp.Origin == RKG_SUSP_ROTATE &&
         (R.CsgIn[2].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND,
    "a HIGH waiter (tier 2) behind a MEDIUM holder (tier 1) gets the holder yielded: rotates %ld (want %ld), origin %02lx, "
    "CSG req state %u", (LONG)Eng->WStat.Rotates, R0 + 1, Eng->Slots[2].Susp.Origin,
    (R.CsgIn[2].Req & CSF_CSG_STATE_MASK));

  // 等待阈值边界：差 1 个 tick 不到 1000 ms 不换，正好 1000 ms 换。
  FairYieldRigReset(Eng, &R, Now);
  R.G[1].Queue[0].LastProgress = Now - 9999999ull;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u,
    "waiter 1 tick short of the 1000 ms fairness threshold: no yield (rotates %ld want %ld, origin %02lx)",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin);
  FairYieldRigReset(Eng, &R, Now);
  R.G[1].Queue[0].LastProgress = Now - 10000000ull;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 + 1 && Eng->Slots[2].Susp.Origin == RKG_SUSP_ROTATE,
    "waiter exactly at the 1000 ms fairness threshold: the holder is yielded (rotates %ld want %ld, origin %02lx)",
    (LONG)Eng->WStat.Rotates, R0 + 1, Eng->Slots[2].Susp.Origin);

  // 持端点组的时间片边界：差 1 个 tick 不换，正好 50 ms 换。
  FairYieldRigReset(Eng, &R, Now);
  H->SlotStart = Now - 499999ull;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u,
    "holder 1 tick short of its 50 ms slice: no yield (rotates %ld want %ld, origin %02lx)",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin);
  FairYieldRigReset(Eng, &R, Now);
  H->SlotStart = Now - 500000ull;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 + 1 && Eng->Slots[2].Susp.Origin == RKG_SUSP_ROTATE,
    "holder exactly at its 50 ms slice: the holder is yielded (rotates %ld want %ld, origin %02lx)",
    (LONG)Eng->WStat.Rotates, R0 + 1, Eng->Slots[2].Susp.Origin);

  // 守卫逐项翻转：挂起门关、待处理 TILER_OOM、STATUS_UPDATE 在途、槽上已有挂起请求、等待组不是在等 RESOURCE。
  FairYieldRigReset(Eng, &R, Now);
  R.G[0].F.P.LinkedMask[0] = 0u;                       // 预留区不可达（挂起门关）
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u &&
         (R.CsgIn[2].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START,
    "suspend gate closed (reservation not linked): no suspend (rotates %ld want %ld, origin %02lx, req %u)",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin, (R.CsgIn[2].Req & CSF_CSG_STATE_MASK));
  FairYieldRigReset(Eng, &R, Now);
  R.G[0].TilerOom = 1u;                                // 待处理 TILER_OOM
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u,
    "holder has a pending TILER_OOM: no suspend (rotates %ld want %ld, origin %02lx)",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin);
  FairYieldRigReset(Eng, &R, Now);
  H->StatusUpdateSentAt = Now;                         // STATUS_UPDATE 在途
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u,
    "holder has a STATUS_UPDATE in flight: no suspend (rotates %ld want %ld, origin %02lx)",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin);
  FairYieldRigReset(Eng, &R, Now);
  Eng->Slots[2].Susp.Origin = RKG_SUSP_PROBE;          // 槽上已有挂起请求
  Eng->Slots[2].Susp.SentAt = Now;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == RKG_SUSP_PROBE &&
         (R.CsgIn[2].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START,
    "holder slot already has a pending suspend request: no duplicate SUSPEND (rotates %ld want %ld, origin %02lx, req %u)",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin, (R.CsgIn[2].Req & CSF_CSG_STATE_MASK));
  FairYieldRigReset(Eng, &R, Now);
  R.CsOut[6].StatusBlockedReason = RKG_JT_BLOCKED_SYNC_WAIT;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u,
    "waiter blocked on SYNC_WAIT (not RESOURCE): no yield (rotates %ld want %ld, origin %02lx)",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin);
  FairYieldRigReset(Eng, &R, Now);
  Eng->TimeSliceMs = 0;
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u,
    "TimeSliceMs 0 disables the fairness yield too (rotates %ld want %ld, origin %02lx)",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin);
  Eng->TimeSliceMs = 50;
  FairYieldRigReset(Eng, &R, Now);
  Eng->HwSchActive = 0;                                // 软件调度：不走端点公平让出（preempt-mid 零回归）
  R0 = Eng->WStat.Rotates;
  SchedBindStep(Eng);
  KCHECK(Eng->WStat.Rotates == R0 && Eng->Slots[2].Susp.Origin == 0u,
    "HwSchActive 0 (software scheduling) keeps the fairness yield disabled (rotates %ld want %ld, origin %02lx)",
    (LONG)Eng->WStat.Rotates, R0, Eng->Slots[2].Susp.Origin);
  Eng->HwSchActive = 1;

  // 4. 续期兜底（RKG_JT_EXP_RENEW_RES）：走到续期时按同档/高档让出持端点组；HIGH 持端点组不被中档等待组挤走。
  FairYieldRigReset(Eng, &R, Now);
  R.G[1].Queue[0].Deadline = Now - 1u;                 // 等待组到期
  R0 = Eng->WStat.Rotates;
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Plan = RkgHostSchedTimeoutExpiry(Eng, 6u, 0u, Now, 50000000ull);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(Plan == RKG_JT_EXP_RENEW_RES && R.G[1].Queue[0].JtResRenews == 1u &&
         R.G[1].Queue[0].Deadline == Now + 50000000ull &&
         Eng->Slots[2].Susp.Origin == RKG_SUSP_ROTATE && Eng->Slots[2].Susp.SentAt != 0u &&
         (R.CsgIn[2].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND &&
         H->KeepSlot == RKG_JT_KEEP_FAIR_HOLD && Eng->WStat.Rotates == R0 + 1 &&
         W->Timedout == FALSE && W->State == RKG_GROUP_ACTIVE && W->Slot == 6,
    "RKG_JT_EXP_RENEW_RES fallback yields the same-tier endpoint holder instead of letting the waiter run out its "
    "renewals: plan %u (want %u), res renews %lu (want 1), deadline %llu (want %llu), holder origin %02lx sent %llu, CSG "
    "req state %u, keep slot %ld, rotates %ld (want %ld), waiter state %lu timedout %u slot %ld",
    Plan, RKG_JT_EXP_RENEW_RES, R.G[1].Queue[0].JtResRenews, (unsigned long long)R.G[1].Queue[0].Deadline,
    (unsigned long long)(Now + 50000000ull), Eng->Slots[2].Susp.Origin, (unsigned long long)Eng->Slots[2].Susp.SentAt,
    (R.CsgIn[2].Req & CSF_CSG_STATE_MASK), H->KeepSlot, (LONG)Eng->WStat.Rotates, R0 + 1, W->State, W->Timedout, W->Slot);

  FairYieldRigReset(Eng, &R, Now);
  H->Prio = RKGPU_PANTHOR_GROUP_PRIORITY_HIGH;         // HIGH 持端点组（tier 2）压 MEDIUM 等待组（tier 1）
  H->FwPrio = 15u;
  R.G[1].Queue[0].Deadline = Now - 1u;
  R0 = Eng->WStat.Rotates;
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Plan = RkgHostSchedTimeoutExpiry(Eng, 6u, 0u, Now, 50000000ull);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(Plan == RKG_JT_EXP_RENEW_RES && Eng->Slots[2].Susp.Origin == 0u && Eng->Slots[2].Susp.SentAt == 0u &&
         Eng->WStat.Rotates == R0 && (R.CsgIn[2].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START,
    "RENEW_RES fallback respects tier isolation: a HIGH holder is never yielded to a MEDIUM waiter: plan %u (want %u), "
    "holder origin %02lx sent %llu, rotates %ld (want %ld), CSG req state %u",
    Plan, RKG_JT_EXP_RENEW_RES, Eng->Slots[2].Susp.Origin, (unsigned long long)Eng->Slots[2].Susp.SentAt,
    (LONG)Eng->WStat.Rotates, R0, (R.CsgIn[2].Req & CSF_CSG_STATE_MASK));

  // 清理。
  FairYieldRigReset(Eng, &R, Now);
  TestJobsFreeLeft(&R.G[0].Queue[0]);
  TestJobsFreeLeft(&R.G[1].Queue[0]);
  RemoveEntryList(&R.G[0].Group.WddmLink);
  RemoveEntryList(&R.G[1].Group.WddmLink);
  Eng->Slots[2].Susp.Origin = 0u;
  Eng->Slots[2].Susp.SentAt = 0u;
  Eng->Slots[2].Group = NULL;
  Eng->Slots[2].In = NULL;
  Eng->Slots[2].Out = NULL;
  Eng->Slots[2].CsIn[0] = NULL;
  Eng->Slots[2].CsOut[0] = NULL;
  Eng->Slots[6].Susp.Origin = 0u;
  Eng->Slots[6].Susp.SentAt = 0u;
  Eng->Slots[6].Group = NULL;
  Eng->Slots[6].In = NULL;
  Eng->Slots[6].Out = NULL;
  Eng->Slots[6].CsIn[0] = NULL;
  Eng->Slots[6].CsOut[0] = NULL;
  Eng->CsgSlotsUsed = 0;
  Eng->CsgSlotCount = 0;
  Eng->PreemptSuspWaits = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 11. 组参数检查里的位计数：同一块 mask 的位数决定 MaxCompute 检查放在哪一侧。
//     Csif 计数故意设成不能跑作业（scoreboard 0）：过了 popcount 的调用停在 CSIF 检查（INVALID_DEVICE_STATE），
//     没过 popcount 的调用在参数检查里就被拒（INVALID_PARAMETER）。两个返回码把 RkgPopcount64 的位数钉在 2。
static VOID TestGroupParamsPopcount (VOID)
{
  static RKG_VM       Vm[2];
  static RKG_CTX_PRIV Priv;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  RKG_GROUP  *Out;
  NTSTATUS    St;

  KmdCaseBegin("sched-group-params-popcount");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Eng->GpuInfo.shader_present = 0x3ull;
  Eng->GpuInfo.tiler_present = 0x1ull;
  Eng->CsSlotCount = 1;
  Eng->Csif.cs_reg_count = 32u;
  Eng->Csif.unpreserved_cs_reg_count = 8u;
  Eng->Csif.scoreboard_slot_count = 0u;              // 不能跑作业：走过 popcount 的一侧停在这里
  RtlZeroMemory(&Priv, sizeof Priv);
  Priv.GroupPriority = RKG_CTX_PRIO_MEDIUM;
  Priv.QueueCount = 1u;
  Priv.Queues[0].Priority = 0u;
  Priv.Queues[0].RingSize = 4096u;
  Priv.ComputeMask = 0x3ull;
  Priv.MaxCompute = 2u;
  Priv.FragmentMask = 0x1ull;
  Priv.MaxFragment = 1u;
  Priv.TilerMask = 0ull;
  Priv.MaxTiler = 0u;
  RtlZeroMemory(Vm, sizeof Vm);
  Vm[0].Eng = Eng;
  Vm[0].Ref = 2;                                     // CheckParams 拒绝时放一个引用（静态对象不归零）
  Vm[1].Eng = Eng;
  Vm[1].Ref = 2;

  Out = NULL;
  St = RkgGroupCreateWddmEx(Eng, &Vm[0], &Priv, FALSE, &Out);
  KCHECK(St == STATUS_INVALID_DEVICE_STATE && Out == NULL,
    "two compute lanes satisfy MaxCompute 2: the check moves past popcount and stops at the CSIF check (status 0x%08lx, "
    "group %p)", St, (VOID *)Out);
  Priv.MaxCompute = 3u;                              // 同一个 mask 要 3 条，只有 2 位
  Out = NULL;
  St = RkgGroupCreateWddmEx(Eng, &Vm[1], &Priv, FALSE, &Out);
  KCHECK(St == STATUS_INVALID_PARAMETER && Out == NULL,
    "a two-bit mask against MaxCompute 3 is refused by the popcount check: status 0x%08lx (want INVALID_PARAMETER), "
    "group %p", St, (VOID *)Out);
  KCHECK(IsListEmpty(&Eng->WddmGroups), "the rejected calls build no group");

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 12. submit.c 的可观察结果：刷新号的三档取样（RkgFlushIdSampleLocked）与提交内容散列（RkgSubSig）。
//     刷新号落在作业的 LatestFlush 上（用户态没给号时由内核取）；散列落在退役表项的 Sig 上。
static RKG_JOB *
FindPendingJobByFence (RKG_QUEUE *Q, UINT Fence)
{
  PLIST_ENTRY E;

  for (E = Q->Pending.Flink; E != &Q->Pending; E = E->Flink) {
    RKG_JOB *J = CONTAINING_RECORD(E, RKG_JOB, Link);

    if ((UINT)J->SubmissionFenceId == Fence) {
      return J;
    }
  }
  return NULL;
}

static ULONG64
TrackSigOf (PRKG_ENGINE Eng, UINT Fence)
{
  PLIST_ENTRY E;
  ULONG64     Sig = 0ull;
  KIRQL       Irql;

  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  for (E = Eng->RetireList.Flink; E != &Eng->RetireList; E = E->Flink) {
    RKG_FENCE_TRACK *T = CONTAINING_RECORD(E, RKG_FENCE_TRACK, Link);

    if ((UINT)T->FenceId == Fence) {
      Sig = T->Sig;
      break;
    }
  }
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  return Sig;
}

static VOID TestSubmitFlushIdAndSig (VOID)
{
  static TEST_GROUP_X    GX;
  static SCHED_FAKE_PROC F;
  static RKG_KBO         Ring, Iface;
  static UCHAR           RingMem[512];
  static UCHAR           IfaceMem[0x2000];
  static RKG_SUB_PRIV    S;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  RKG_GROUP  *G;
  RKG_QUEUE  *Q;
  RKG_JOB    *J;
  NTSTATUS    St;
  ULONG64     Sig1, Sig2, Sig3;

  KmdCaseBegin("sched-submit-flushid-sig");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Eng->State = RKGPU_ENGINE_SUSPENDED;               // 只入队、不推环（推环要真实的环与门铃）
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->RegsLen = GPU_MMIO_SIZE;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  ExReInitializeRundownProtection(&Dev->HwRundown);

  RtlZeroMemory(&GX, sizeof GX);
  RtlZeroMemory(&Ring, sizeof Ring);
  RtlZeroMemory(&Iface, sizeof Iface);
  Ring.GpuVa = 0x200000ull;
  Ring.Cpu = (volatile UCHAR *)RingMem;
  Ring.Size = sizeof RingMem;
  Iface.GpuVa = 0x300000ull;
  Iface.Cpu = (volatile UCHAR *)IfaceMem;
  Iface.Size = sizeof IfaceMem;
  FakeProcInit(&F, Eng);
  F.Vm.Ref = 1;
  G = &GX.Group;
  Q = &GX.Queues[0];
  G->Eng = Eng;
  G->Vm = &F.Vm;
  G->Wddm = TRUE;
  G->Handle = 4210u;
  G->Ref = 1;
  G->Slot = -1;
  G->KeepSlot = -1;
  G->State = RKG_GROUP_CREATED;
  G->QueueCount = 1;
  InitializeListHead(&G->HeldList);
  InitializeListHead(&G->WddmLink);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  Q->Group = G;
  Q->Index = 0;
  Q->Ring = &Ring;
  Q->Iface = &Iface;
  Q->RingSize = 4096u;
  InitializeListHead(&Q->Pending);
  InitializeListHead(&Q->InFlight);
  G->Queues[0] = Q;

  RtlZeroMemory(&S, sizeof S);
  S.Magic = RKG_SUB_PRIV_MAGIC;
  S.Version = RKG_SUB_PRIV_VERSION;
  S.QueueCount = 1;
  S.Queues[0].QueueIndex = 0;
  S.Queues[0].LatestFlush = 0;
  S.Queues[0].StreamAddr = 0x100000ull;
  S.Queues[0].StreamSize = 64u;

  // 缺省档（提交时取 LATEST_FLUSH）：作业带上寄存器里的号。
  Eng->FlushIdMode = JS_FLUSH_ID_SUBMIT;
  kshim_mmio_poke32(GPU_MMIO_PHYS + CSF_GPU_LATEST_FLUSH_ID, 0x1234u);
  St = RkgWddmSubmit(Dev, G, &S, 5001u, FALSE);
  J = FindPendingJobByFence(Q, 5001u);
  KCHECK(NT_SUCCESS(St) && J != NULL && J->LatestFlush == 0x1234u,
    "the submit-time mode samples LATEST_FLUSH into the job: status 0x%08lx, job %p, flush %lx (want 1234)", St,
    (VOID *)J, (J != NULL) ? J->LatestFlush : 0ul);
  // 每作业 / 推入时取：提交时给 0（作业执行前后各刷新一次）。
  Eng->FlushIdMode = JS_FLUSH_ID_EVERY_JOB;
  St = RkgWddmSubmit(Dev, G, &S, 5002u, FALSE);
  J = FindPendingJobByFence(Q, 5002u);
  KCHECK(NT_SUCCESS(St) && J != NULL && J->LatestFlush == 0u,
    "the every-job mode leaves the flush id 0: status 0x%08lx, job %p, flush %lx", St, (VOID *)J,
    (J != NULL) ? J->LatestFlush : 0xFFFFFFFFul);
  Eng->FlushIdMode = JS_FLUSH_ID_AT_PUSH;
  St = RkgWddmSubmit(Dev, G, &S, 5003u, FALSE);
  J = FindPendingJobByFence(Q, 5003u);
  KCHECK(NT_SUCCESS(St) && J != NULL && J->LatestFlush == 0u,
    "the at-push mode leaves the flush id 0 at submit time: status 0x%08lx, job %p, flush %lx", St, (VOID *)J,
    (J != NULL) ? J->LatestFlush : 0xFFFFFFFFul);
  // GPU 断电：寄存器不可读，号取 0。
  Eng->FlushIdMode = JS_FLUSH_ID_SUBMIT;
  Dev->HwOn = FALSE;
  St = RkgWddmSubmit(Dev, G, &S, 5004u, FALSE);
  J = FindPendingJobByFence(Q, 5004u);
  KCHECK(NT_SUCCESS(St) && J != NULL && J->LatestFlush == 0u,
    "with the GPU off no flush id is sampled: status 0x%08lx, job %p, flush %lx", St, (VOID *)J,
    (J != NULL) ? J->LatestFlush : 0xFFFFFFFFul);
  Dev->HwOn = TRUE;
  // 寄存器窗口不含 LATEST_FLUSH：同样取 0。
  Dev->RegsLen = CSF_GPU_LATEST_FLUSH_ID;
  St = RkgWddmSubmit(Dev, G, &S, 5005u, FALSE);
  J = FindPendingJobByFence(Q, 5005u);
  KCHECK(NT_SUCCESS(St) && J != NULL && J->LatestFlush == 0u,
    "a register window without LATEST_FLUSH gives no flush id: status 0x%08lx, job %p, flush %lx", St, (VOID *)J,
    (J != NULL) ? J->LatestFlush : 0xFFFFFFFFul);
  Dev->RegsLen = GPU_MMIO_SIZE;
  // 保留位（bit 24..30）置上：不当刷新号用，只记一次计数。
  kshim_mmio_poke32(GPU_MMIO_PHYS + CSF_GPU_LATEST_FLUSH_ID, 0x01000000u);
  St = RkgWddmSubmit(Dev, G, &S, 5006u, FALSE);
  J = FindPendingJobByFence(Q, 5006u);
  KCHECK(NT_SUCCESS(St) && J != NULL && J->LatestFlush == 0u && Eng->FlushIdReserved == 1,
    "a LATEST_FLUSH with reserved bits is not used as a flush id (job %p flush %lx, reserved count %ld)", (VOID *)J,
    (J != NULL) ? J->LatestFlush : 0xFFFFFFFFul, Eng->FlushIdReserved);

  // 签名：同一提交内容（两个不同的号、同一份队列描述）散列相同；改一个字段就不同。
  Sig1 = TrackSigOf(Eng, 5001u);
  Sig2 = TrackSigOf(Eng, 5002u);
  KCHECK(Sig1 == Sig2 && Sig1 != 0ull,
    "two submissions of the same queues hash to the same signature: %llx vs %llx", (unsigned long long)Sig1,
    (unsigned long long)Sig2);
  S.Queues[0].StreamAddr = 0x200000ull;
  St = RkgWddmSubmit(Dev, G, &S, 5101u, FALSE);
  Sig3 = TrackSigOf(Eng, 5101u);
  KCHECK(NT_SUCCESS(St) && Sig3 != Sig1,
    "one changed queue field changes the signature: status 0x%08lx, %llx vs %llx", St, (unsigned long long)Sig3,
    (unsigned long long)Sig1);

  // 收场：整组终止把待发作业与它们的退役项放掉，再按序推进退役表（kshim 的用例结束检查池块全部归还）。
  RkgSchedKillAll(Eng, FALSE);
  RkgRetireAdvance(Dev);
  KCHECK(IsListEmpty(&Eng->RetireList),
    "the terminated group leaves no retired fence entry behind: list empty %u", (UINT)IsListEmpty(&Eng->RetireList));

  RemoveEntryList(&G->WddmLink);
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
  Dev->HwOn = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 13. RkgHwqOwnerGroup：拆除带组的硬件队列时按队列归属找到组，把 CS 号从组里收回（组记 1 个队列 → 0）。
//     队列对象按 CreateHwQueue 的登记内容摆（HWCTX 持有、Queue 指向组里的 CS 队列）；拆除走真实 DDI。
static VOID TestHwqOwnerGroupDestroy (VOID)
{
  static RKG_DEVICE Dummy;
  static RKG_HWCTX  H;
  static RKG_QUEUE  Q;
  static RKG_GROUP  G;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  PRKG_HWQ    W;
  NTSTATUS    St;

  KmdCaseBegin("hwq-owner-group-destroy");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->HwOn = FALSE;
  Dev->HwState = RK3588GPU_HW_OFF;

  RtlZeroMemory(&Dummy, sizeof Dummy);
  Dummy.Magic = RKG_DEVICE_MAGIC;
  Dummy.Dev = Dev;
  InitializeListHead(&Dummy.HwCtxList);
  InitializeListHead(&Dummy.CtxList);
  InsertTailList(&Dev->DevList, &Dummy.Link);
  RtlZeroMemory(&G, sizeof G);
  G.Eng = Eng;
  G.Wddm = TRUE;
  G.Handle = 4300u;
  G.Ref = 1;
  G.Slot = -1;
  G.KeepSlot = -1;
  G.State = RKG_GROUP_CREATED;
  G.QueueCount = 1;
  InitializeListHead(&G.HeldList);
  InitializeListHead(&G.WddmLink);
  InsertTailList(&Eng->WddmGroups, &G.WddmLink);
  RtlZeroMemory(&Q, sizeof Q);
  Q.Group = &G;
  Q.Index = 0;
  InitializeListHead(&Q.Pending);
  InitializeListHead(&Q.InFlight);
  G.Queues[0] = &Q;
  RtlZeroMemory(&H, sizeof H);
  H.Magic = RKG_HWCTX_MAGIC;
  H.Dev = Dev;
  H.Device = &Dummy;
  H.Group = &G;
  InitializeListHead(&H.HwQList);
  InsertTailList(&Dummy.HwCtxList, &H.DevLink);

  W = (PRKG_HWQ)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*W), RKG_POOL_TAG);
  KCHECK(W != NULL, "the hardware queue bookkeeping is allocated");
  if (W == NULL) {
    RemoveEntryList(&H.DevLink);
    RemoveEntryList(&Dummy.Link);
    RemoveEntryList(&G.WddmLink);
    KmdDevRemove(Dev);
    KmdCaseEnd();
    return;
  }
  RtlZeroMemory(W, sizeof(*W));
  W->Magic = RKG_HWQ_MAGIC;
  W->OwnerKind = RKG_HWQ_OWNER_HWCTX;
  W->HwCtx = &H;
  W->Dev = Dev;
  W->Device = &Dummy;
  W->Queue = &Q;
  W->CsIndex = 0;
  W->QueuePath = RKG_HWQ_QPATH_GROUP;
  W->hProgressFence = 7101u;
  W->hRtHwQueue = (HANDLE)(ULONG_PTR)0x9601u;
  KeInitializeSpinLock(&W->SubLock);
  InitializeListHead(&W->Subs);
  InitializeListHead(&W->Link);
  InitializeListHead(&W->SysLink);
  InsertTailList(&H.HwQList, &W->Link);

  St = RkgDxgkDestroyHwQueue((HANDLE)W);
  KCHECK(NT_SUCCESS(St) && G.QueueCount == 0u && G.Queues[0] == NULL && Q.Dead != FALSE && IsListEmpty(&H.HwQList),
    "DestroyHwQueue finds the owner group through the HW context and takes the CS number back: status 0x%08lx, queues %u, "
    "queue[0] %p, dead %u, list empty %u", St, G.QueueCount, (VOID *)G.Queues[0], (ULONG)Q.Dead,
    (UINT)IsListEmpty(&H.HwQList));

  RemoveEntryList(&H.DevLink);
  RemoveEntryList(&Dummy.Link);
  RemoveEntryList(&G.WddmLink);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

int main(int argc, char **argv)
{
  if (!KmdInit(argc, argv)) return 2;
  TestTdrAfterPingTimeout();
  TestTdrMidSubmitHwGate();
  TestTdrManualResetPending();
  TestSlowResetPersistNotUnderCtlLock();
  TestAs0FaultMasksMmuIrq();
  TestTdrThenRemove();
  TestPreemptSuspendTimeout(FALSE, FALSE);
  TestPreemptSuspendTimeout(TRUE, FALSE);
  TestPreemptSuspendTimeout(FALSE, TRUE);
  TestHwSchSuspendTimeout(TRUE);
  TestHwSchSuspendTimeout(FALSE);
  TestProgressTimerKill(0);
  TestProgressTimerKill(1);
  TestProgressTimerKill(2);
  TestHwSchResetHold(0);
  TestHwSchResetHold(1);
  TestHwSchResetHold(2);
  TestTdrSoftResetFailInjection(TRUE);
  TestTdrSoftResetFailInjection(FALSE);
  TestTdrSoftResetFailNotTdr();
  TestSuspAckDrop(0);
  TestSuspAckDrop(1);
  TestSuspAckDrop(2);
  TestHwSchKillHold(0);
  TestHwSchKillHold(1);
  TestHwSchKillHold(2);
  TestHwSchKillResetEscalate();
  TestHwSchPendCulpritHealthy();
  TestHwSchPendCulpritResetPath();
  TestRtpmEntryWaitSwitch();
  TestResetAgain("hwsch-reset-again-3847ms", 3847, TRUE);
  TestResetAgain("hwsch-reset-again-3813ms", 3813, TRUE);
  TestResetAgain("hwsch-reset-again-4060ms", 4060, TRUE);
  TestResetAgain("reset-again-2985ms", 2985, FALSE);
  TestWStatSigUnsigned();
  TestSwapIdleKeepGate();
  TestOffSlotBackCounts();
  TestPreemptKeepSlot();
  TestCpuevWorkItemDriverObject();
  TestOomIrSuspBoard();                               // 要在其余 tiler OOM 用例之前：日志行尾的序号按进程计
  for (ULONG i = 0; i < RTL_NUMBER_OF(g_OomBoard); i++) {
    TestOomHoldBoard(&g_OomBoard[i]);
  }
  TestOomHoldRules();
  TestOomBadStats();
  TestOomNotPending();
  TestPfdTilerLog();
  TestPfdPlistSnapLog();
  TestHardResetPowerCycle(FALSE);
  TestHardResetPowerCycle(TRUE);
  TestLeftoverSwitchOff();
  TestLeftoverHardReset(TRUE);
  TestLeftoverHardReset(FALSE);
  TestVopMmuGpuPowerSnapshot();
  TestGpuRtpmStateMachine();
  TestHwSchFaultUnknownQueueHandle();
  TestKillPendingCsgEvent(0);
  TestKillPendingCsgEvent(1);
  TestPreResetCsgAckDrop(0);                          // 一个槽不应答，其余槽照常终止
  TestPreResetCsgAckDrop(1);                          // 全部槽不应答：仍按固件无响应
  TestPreResetCsgAckDrop(2);                          // 原因 2 但账为 0：一个槽都不发
  TestTermAckDrop(0);                                 // 注入开关 Parameters\TermAckDrop
  TestTermAckDrop(1);
  TestMatrixAutoTerm();                               // 注入矩阵 S1：单槽终止不应答（自动选槽）
  TestMatrixSuspDrop(0x00020000u);                    // 注入矩阵 S2：只丢 SUSPEND，升级的终止照常确认
  TestMatrixSuspDrop(0x00030000u);                    // 注入矩阵 S2：挂起与终止都丢 → 只有那个槽留槽
  TestMatrixTwoSlots();                               // 注入矩阵 S3：两槽同时不应答
  TestMatrixPingUnresponsive();                       // 注入矩阵 S4：PING 也不应答 → 全部槽不发
  TestMatrixFirstOnly();                              // 注入矩阵 S5：只丢第一次，重发照常确认
  TestTermCsgSuspended(0);                            // 先 RESUME 再 TERMINATE（板上 194 us 应答的那种次序）
  TestTermCsgSuspended(1);                            // 固件连 RESUME 也不确认时仍然判死、组留槽
  TestTermCsgSuspended(2);                            // 不在 SUSPEND 的组只发一笔 TERMINATE
  TestTermCsgSuspendInFlight();                       // 换槽竞态：req 已是 SUSPEND、ack 还是 START → 等落定再 RESUME→TERMINATE
  TestTermAckDropSlotPick(TRUE);                      // 注入矩阵 S3：两个槽按"头两个发终止的槽"丢（槽号无关）
  TestTermAckDropSlotPick(FALSE);                     // 注入矩阵 S3 的反面：掩码点的槽没发请求 → 注入一次不命中
  TestTermAckDropArmDelay();                          // 注入矩阵 S5：设备启动之后头 5 s 不丢（一次性注入不被重启吃掉）
  TestQueueCheckCompletionRetire();                   // 完成链（syncobj seqno、退役/进度栅栏、完成信号）
  TestGpuRd64EngineInfo();                            // GpuRd64 与 engine.c 的 64 位 PRESENT 属性
  TestWatchdogTimer();                                // RkgWatchdogStart/Stop 的布置、到期时刻与取消
  TestFwPrioReorder();                                // RkgSchedFwPrioReorderLocked 写入 EP_REQ 的优先级
  TestGroupReleaseDrain();                            // RkgGroupReleaseDrain 释放链与计数归零
  TestGroupInFlight();                                // RkgGroupInFlight 有/无在途作业两侧
  TestGroupSuspRequested();                           // RkgGroupSuspRequested 两侧
  TestHwSetOnAndArmWait();                            // GpuSetHwOn 与 GpuArmWait
  TestHwPoll32AndSuspend();                           // GpuPoll32 命中/超时与 GpuGpuSuspend
  TestFwMcuHaltAndDisable();                          // GpuMcuHaltAndDisable
  TestFwReloadAndStart();                             // GpuFwReloadAndStart 状态迁移
  TestJobTimeoutTakenEndpoint();                      // 被抢走端点的占核组仍是执行/持端点
  TestJobTimeoutExtractWithinJob();                   // 作业内 Extract 假进展不续超时，t0+2s 立即发探测
  TestJobTimeoutStatusBothSlots();                    // 任一槽进超时窗口时向全部活跃槽发 STATUS_UPDATE
  TestHwSchZombieInvalidateDone();                    // 僵尸组作废后 DEAD 清标记，不连坐健康组
  TestCsgBindProgStart();                              // 绑槽全量编程、START 确认与选槽/OOM 步进
  TestCsgSuspendUnbind();                              // SUSPEND 确认离槽、CS 槽复位与调度日志发布
  TestCsgSuspendFatalDefer();                          // 挂起确认时的 CS 致命错误与 CS_FATAL 推迟
  TestGroupHeldVmClose();                              // 保留项阻挡/保留/放弃与整 VM 组终止
  TestSchedPostResetKillAll();                         // 复位⑦与引擎停止的组收尾
  TestColdStopInSlotNoTermAck();                       // 冷停止 + 在槽组 + 终止不确认的收尾
  TestSchedRotateSliceGate();                          // 时间片轮转的时间片门与 BandSliceMs 覆盖
  TestSchedFairEndpointYield();                        // 槽未满同槽同档端点饥饿的受控让出（D12-ADV-RT:cts-rtp）
  TestEngineDefaultsIfacesStamp();                     // 引擎缺省值、接口页映射、时间戳与强停
  TestJobTimeoutScale();                               // 作业超时的 100 ns 折算
  TestBindWatchPublishDpc();                           // 未绑槽看护的发布与到期
  TestHwqHangFenceRows();                              // ResetHwEngine 的栅栏现场行
  TestHwqQueueRegistry();                              // 硬件队列句柄表与拆除
  TestGroupParamsPopcount();                           // 位计数在组参数检查两侧
  TestSubmitFlushIdAndSig();                           // 刷新号三档取样与提交内容散列
  TestHwqOwnerGroupDestroy();                          // 按硬件队列归属找到组并收回 CS 号
  return KmdFinish("test_kmd_sched");
}



