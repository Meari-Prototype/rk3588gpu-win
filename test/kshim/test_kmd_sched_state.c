// test_kmd_sched_state.c：test_kmd_sched 的状态断言用例：调度完成链、GpuRd64、看门狗、固件外壳与组释放，PendInvalidate
//   主因组，组参数位计数、提交散列、硬件队列归属，运行时电源切换推迟写穿，页错误处置次序与来宾进程销毁（第 18、19 节）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "test_kmd_sched.h"

// ---- 调度完成链、GpuRd64、看门狗、固件外壳与组释放的状态断言 ----------------------------------------------------------------
// 下面这些用例补的是审查报告里"代码执行到了、删掉函数体测试仍全绿"的盲区：主断言都落在真实状态 / 寄存器 / 回调输出上，
// 不以日志行代替（日志只作辅助）。

// ---- PendInvalidate 主因组 + 正常排队组（hwsch-on） ---------------------------------------------------------------
// 开发板现场（preempt-load）：组 4141 因 suspend timeout 已被驱动先杀（TERMINATED、Slot -1、Timedout、PendInvalidate 1，
// 已报 GPU_ENGINE_TIMEOUT）；约 375 ms 后系统调 ResetHwEngine。正常排队组 4170/4171 在飞、未超时未致命。
//  - 健康路径：入口已有 PendInvalidate 主因组，其余组健康、PING 正常 -> 只作废 4141 的硬件上下文，4170 保持 ACTIVE、
//    作业仍在飞、不作废、不标 Timedout。
//  - 复位路径：直接让复位核心终止正常排队组（受害表只列 4170），真凶 4141 仍只在组表里带 PendInvalidate。CulpritKnown
//    必须从组表认出它（不只查受害表），4170 判 INNOCENT，作废计划给 collateral 1。
VOID TestHwSchPendCulpritHealthy(VOID)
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

VOID TestHwSchPendCulpritResetPath(VOID)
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

// 1. 完成链：syncobj seqno 控制回收。三个在途作业（两个 WDDM 带退役表项、一个硬件队列带进度栅栏）：
//    seqno = 0 不回收；seqno 到 2 回收前两个、第三个留下并续期超时；seqno 仍 2 不动；到 3 回收第三个并写进度栅栏、报完成。
VOID TestQueueCheckCompletionRetire(VOID)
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
  BOOLEAN Progressed;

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

  RkgLockAcquire(&Eng->SchedLock);
  Progressed = RkgQueueCheckCompletionLocked(Eng, Q);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Progressed == FALSE && ListEntryCount(&Q->InFlight) == 3 &&
         Eng->JobsCompleted == Jobs0 && Q->Deadline == 4242,
    "seqno 0 retires nothing: queue_check FALSE, %lu job(s) left, completed %lld, deadline %llu (want 3 left, completed %lld, "
    "deadline 4242)", ListEntryCount(&Q->InFlight), (long long)Eng->JobsCompleted, (unsigned long long)Q->Deadline,
    (long long)Jobs0);

  *SeqPtr = 2;
  T0 = kshim_clock_now();
  Tmo = (ULONG64)Eng->JobTimeoutMs * 10000u;
  RkgLockAcquire(&Eng->SchedLock);
  Progressed = RkgQueueCheckCompletionLocked(Eng, Q);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Progressed == TRUE && ListEntryCount(&Q->InFlight) == 1 &&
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

  RkgLockAcquire(&Eng->SchedLock);
  Progressed = RkgQueueCheckCompletionLocked(Eng, Q);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Progressed == FALSE && ListEntryCount(&Q->InFlight) == 1 &&
         Eng->JobsCompleted == Jobs0 + 2 && Q->Deadline == Deadline1,
    "seqno still 2 retires nothing more: queue_check FALSE, %lu left, completed %lld, deadline %llu (unchanged)",
    ListEntryCount(&Q->InFlight), (long long)Eng->JobsCompleted, (unsigned long long)Q->Deadline);

  *SeqPtr = 3;
  RkgLockAcquire(&Eng->SchedLock);
  Progressed = RkgQueueCheckCompletionLocked(Eng, Q);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Progressed == TRUE && IsListEmpty(&Q->InFlight) && Q->Deadline == 0 &&
         Eng->JobsCompleted == Jobs0 + 3 && Q->HwqLastDone == 55 && ProgressFence == 55 &&
         MonitoredFenceNotifies() == Mon0 + 1,
    "seqno 3 retires the HW-queue job: queue_check TRUE, list empty %u, deadline %llu (want 0), completed %lld (want %lld), "
    "progress fence %llu / last-done %lld (want 55), MONITORED_FENCE_SIGNALED %lu (want %lu)",
    (ULONG)IsListEmpty(&Q->InFlight), (unsigned long long)Q->Deadline, (long long)Eng->JobsCompleted,
    (long long)(Jobs0 + 3), (unsigned long long)ProgressFence, (long long)Q->HwqLastDone, MonitoredFenceNotifies(), Mon0 + 1);
  RkgLockAcquire(&Eng->SchedLock);
  Progressed = RkgQueueCheckCompletionLocked(Eng, Q);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Progressed == TRUE && Q->Deadline == 0,
    "empty queue still reports progress and keeps deadline 0 (deadline %llu)", (unsigned long long)Q->Deadline);

  TestJobsFreeLeft(Q);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 2. GpuRd64 与 engine.c 的硬件属性读取：三个 PRESENT 寄存器的低/高 32 位都非 0，跑 RkgEngineStart（主机上系统线程桩失败，
//    但属性读取与接口映射在它之前）后核对 Eng->GpuInfo 的 64 位值与寄存器逐位相等。
VOID TestGpuRd64EngineInfo(VOID)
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
VOID TestWatchdogTimer(VOID)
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
VOID TestFwPrioReorder(VOID)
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

VOID TestGroupReleaseDrain(VOID)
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
VOID TestGroupInFlight(VOID)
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
VOID TestGroupSuspRequested(VOID)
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
VOID TestHwSetOnAndArmWait(VOID)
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
VOID TestHwPoll32AndSuspend(VOID)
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
VOID TestFwMcuHaltAndDisable(VOID)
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

// 11. 组参数检查里的位计数：同一块 mask 的位数决定 MaxCompute 检查放在哪一侧。
//     Csif 计数故意设成不能跑作业（scoreboard 0）：过了 popcount 的调用停在 CSIF 检查（INVALID_DEVICE_STATE），
//     没过 popcount 的调用在参数检查里就被拒（INVALID_PARAMETER）。两个返回码把 RkgPopcount64 的位数钉在 2。
VOID TestGroupParamsPopcount (VOID)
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

VOID TestSubmitFlushIdAndSig (VOID)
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
VOID TestHwqOwnerGroupDestroy (VOID)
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

// ---- 整卡运行时电源切换不在持 CtlLock 时同步写穿 -----------------------------------------------------------------
// 开发板读数（2026-12-24）：SD 卡有写负载时，温重启、温断电路径上的同步写穿（等 mFileMutex、写、刷盘）把一次
//   上电拖到 4.92 s、一次下电拖到 4.89 s，过 2 s 的那次触发了真实的整卡复位。修法：gpu_rtpm.c 的 gpuRtpmDo 在温断电、
//   温重启前后进出"本线程推迟同步落盘"（log.c 的 GpuLogDeferSyncEnter / Leave），期内本线程的写穿只叫醒落盘线程；失败
//   分支先出推迟期、照常同步写穿；stop 的同步唤醒不经 gpuRtpmDo，照常同步写穿。
// 观察法同 slow-reset-persist-not-under-ctllock：主机上写穿文件打不开，同步写穿（GpuLogPersist）每次都试开一次
//   （kmd_stub.c 的 ZwCreateFile 桩计数），推迟的写穿不试开。
static DRIVER_OBJECT g_PersistDeferDrv;

static VOID PersistDeferLogInit(BOOLEAN LiveLog)
{
  UNICODE_STRING SvcPath;
  static const WCHAR kSvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";

  KmdRegEnable(TRUE);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"LiveLog", LiveLog ? 1u : 0u);
  memset(&g_PersistDeferDrv, 0, sizeof g_PersistDeferDrv);
  RtlInitUnicodeString(&SvcPath, kSvcPath);
  GpuLogInit(&g_PersistDeferDrv, &SvcPath);
}

// 别的线程在主线程的推迟期里：它清不掉主线程置的推迟（Leave 只清本线程置的那一次），它自己的写穿照常同步
static VOID PersistDeferOtherThread(PVOID Ctx)
{
  UNREFERENCED_PARAMETER(Ctx);
  GpuLogDeferSyncLeave();
  GpuLogPersist();
}

// 温断电之后的现场：Hr 寄存器模型（HrRigUp）摆成 HwState OFF_KEPT、引擎 SUSPENDED、RtpmOff 1、组件 F1（模式 2，工作项
//   已分配，空闲计时器已取消），固件段按"保留着"记（Fw.Loaded、Fw.Image 指向一小块池内存、段数 0）。温重启因此走过上电
//   开始、P3、P4 与第一次读 GPU 寄存器（之前各有一次写穿，共 4 次），在 P5 的寄存器核对失败（模型没摆 L2/MEM/AS 的
//   present 寄存器），再由失败分支收回内存、冷 bringup（同样在 P5 失败）
static PGPU_DEVICE PersistDeferRigF1(VOID)
{
  PGPU_DEVICE Dev = HrRigUp(TRUE, FALSE, RK3588GPU_HW_OFF_KEPT);
  PRKG_ENGINE Eng = RkgEng(Dev);

  g_HrWedged = FALSE;                                // 软复位照常完成（不是开发板那次挂死的现场）
  Dev->Fw.Loaded = TRUE;
  Dev->Fw.Image = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, 64, GPU_POOL_TAG);
  Dev->Fw.ImageSize = 0;
  Dev->Fw.Info.SectionCount = 0;
  KmdRegSetDword(KMD_REG_PARAMETERS, L"GpuRtpm", RKG_GPU_RTPM_MODE_DRIVER);
  RkgGpuRtpmSwitchRead(Dev);
  RkgGpuRtpmInit(Dev);
  RkgGpuRtpmIdleCancel(Dev);
  InterlockedExchange(&Eng->State, RKGPU_ENGINE_SUSPENDED);
  InterlockedExchange(&Eng->RtpmOff, 1);
  Dev->GpuRtpm.Cur = RKG_GPU_RTPM_F1;
  KeClearEvent(&Dev->GpuRtpmK.OnF0);
  return Dev;
}

static VOID PersistDeferRigDown(PGPU_DEVICE Dev)
{
  RkgGpuRtpmSuspend(Dev, "end of test case");
  RkgGpuRtpmFree(Dev);
  if (Dev->Fw.Image != NULL) {
    ExFreePoolWithTag(Dev->Fw.Image, GPU_POOL_TAG);
    Dev->Fw.Image = NULL;
  }
  Dev->Fw.Loaded = FALSE;
  HrRigDown(Dev);
}

// ① log.c 一级：推迟只管置它的那个线程。期内 GpuLogPersist / GpuLogPersistIfOpen / GpuLogPersistStep 都不试开；别的线程
//   照常试开、也清不掉本线程的推迟；逐步落盘打开时期内照常试开；出期之后照常试开
static VOID TestLogPersistDeferThisThread(VOID)
{
  ULONG Before;
  ULONG InDefer;
  ULONG Other;
  ULONG InDefer2;
  ULONG Step;
  ULONG After;
  PVOID Th;

  KmdCaseBegin("log-persist-deferred-for-this-thread");
  PersistDeferLogInit(TRUE);
  KmdLogWatch(NULL);
  GpuLogPersist();
  Before = KmdLogCreates();
  GpuLogDeferSyncEnter();
  GpuLogPersist();
  GpuLogPersistIfOpen();
  GpuLogPersistStep();
  InDefer = KmdLogCreates() - Before;
  Th = kshim_thread_start(PersistDeferOtherThread, NULL);
  kshim_thread_join(Th);
  Other = KmdLogCreates() - Before - InDefer;
  GpuLogPersist();
  InDefer2 = KmdLogCreates() - Before - InDefer - Other;
  GpuLogSetStepPersist(TRUE);
  GpuLogPersist();
  GpuLogSetStepPersist(FALSE);
  Step = KmdLogCreates() - Before - InDefer - Other - InDefer2;
  GpuLogDeferSyncLeave();
  GpuLogPersist();
  After = KmdLogCreates() - Before - InDefer - Other - InDefer2 - Step;
  KCHECK(Before == 1u && InDefer == 0u && Other == 1u && InDefer2 == 0u && Step == 1u && After == 1u,
         "write-through attempts: outside %lu (want 1), this thread deferred %lu (want 0), another thread during the defer %lu "
         "(want 1), this thread again after the other thread's Leave %lu (want 0: only the thread that entered can leave), "
         "step persist on %lu (want 1), after Leave %lu (want 1)", Before, InDefer, Other, InDefer2, Step, After);
  GpuLogDeferSyncLeave();                            // 不在期内时调：无害
  GpuLogPersist();
  KCHECK(KmdLogCreates() == Before + InDefer + Other + InDefer2 + Step + After + 1u,
         "a second Leave outside the defer changes nothing: the next persist still writes through (%lu attempts in total)",
         KmdLogCreates());

  PersistDeferLogInit(FALSE);
  KmdRegClear();
  KmdRegEnable(FALSE);
  KmdCaseEnd();
}

// ② 切换一级：同一个温断电之后的现场，运行时 F1 → F0（工作项 → gpuRtpmDo）与 stop 的同步唤醒（RkgGpuRtpmSuspend）各走一次
//   温重启，都在上电的 P5 失败、转失败分支的冷 bringup。持 CtlLock 时的同步写穿次数：stop 一次比运行时多出温重启
//   成功那一段上的几处（上电开始、P3、P4、第一次读 GPU 寄存器），运行时只剩失败分支之后的（≥ 1：失败现场照常写穿）。
//   寄存器窗口到用例结束才撤，两次各占一个用例；第一个用例记下读数，第二个用例比较
static ULONG g_PersistDeferRunHeld = MAXULONG;

static VOID TestGpuRtpmSwitchPersistRuntime(VOID)
{
  PGPU_DEVICE    Dev;
  PDRIVER_OBJECT SavedDrv;
  ULONG          Mark;
  ULONG          Held;
  ULONG          P4;
  ULONG          Fail;
  ULONG          Closed;
  BOOLEAN        Switched;

  KmdCaseBegin("gpu-rtpm-switch-persist-deferred-runtime");
  PersistDeferLogInit(TRUE);
  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_PersistDeferDrv);
  Dev = PersistDeferRigF1();
  Mark = KmdLogMark();
  KmdLogWatch(&Dev->CtlLock);
  RkgGpuRtpmWantOn(Dev, "unit test");
  (VOID)kshim_work_run_all();
  Held = KmdLogCreatesHeld();
  P4 = KmdLogLine(Mark, "power P4: 10c<-");
  Fail = KmdLogLine(Mark, "gpu rtpm F0: warm resume FAILED at");
  Switched = (BOOLEAN)(KmdLogFind(Mark, "F1 -> F0") != NULL && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0);
  KmdLogWatch(NULL);
  GpuLogPersist();                                   // 工作项返回之后（主线程就是跑工作项的线程）：推迟期已出
  Closed = KmdLogCreates();
  KCHECK(Switched && P4 != KMD_LOG_NOT_FOUND && Fail != KMD_LOG_NOT_FOUND && P4 < Fail,
         "the runtime F1 -> F0 warm resume passes P4 (bus idle released) before failing at the P5 register check: switch logged %u, "
         "P4 line %lu, failure line %lu", (UINT)Switched, P4, Fail);
  KCHECK(Held >= 1u, "the failure branch leaves the defer and writes through under CtlLock as before: %lu attempt(s), want >= 1",
         Held);
  KCHECK(Closed == 1u, "after the runtime switch the defer is left: a persist on the same thread writes through (%lu attempt(s), "
         "want 1)", Closed);
  g_PersistDeferRunHeld = Held;
  PersistDeferRigDown(Dev);
  RkgSetDriverObject(SavedDrv);
  PersistDeferLogInit(FALSE);
  KmdRegClear();
  KmdRegEnable(FALSE);
  KmdCaseEnd();
}

static ULONG g_PersistDeferStopHeld = MAXULONG;

static VOID TestGpuRtpmSwitchPersistStop(VOID)
{
  PGPU_DEVICE    Dev;
  PDRIVER_OBJECT SavedDrv;
  ULONG          Mark;
  ULONG          Held;
  ULONG          P4;
  ULONG          Fail;

  KmdCaseBegin("gpu-rtpm-switch-persist-sync-on-stop");
  PersistDeferLogInit(TRUE);
  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_PersistDeferDrv);
  Dev = PersistDeferRigF1();
  Mark = KmdLogMark();
  KmdLogWatch(&Dev->CtlLock);
  RkgGpuRtpmSuspend(Dev, "stop device");
  Held = KmdLogCreatesHeld();
  P4 = KmdLogLine(Mark, "power P4: 10c<-");
  Fail = KmdLogLine(Mark, "gpu rtpm F0: warm resume FAILED at");
  KmdLogWatch(NULL);
  KCHECK(P4 != KMD_LOG_NOT_FOUND && Fail != KMD_LOG_NOT_FOUND && P4 < Fail,
         "the stop wake runs the same warm resume: P4 line %lu before failure line %lu", P4, Fail);
  KCHECK(g_PersistDeferRunHeld != MAXULONG && g_PersistDeferRunHeld + 2u <= Held,
         "synchronous write-throughs under CtlLock: runtime F1 -> F0 %lu, stop wake %lu: the runtime switch defers every one on "
         "the warm resume path (want at least 2 fewer than stop; stop keeps writing through)", g_PersistDeferRunHeld, Held);
  g_PersistDeferStopHeld = Held;
  PersistDeferRigDown(Dev);
  RkgSetDriverObject(SavedDrv);
  PersistDeferLogInit(FALSE);
  KmdRegClear();
  KmdRegEnable(FALSE);
  KmdCaseEnd();
}

// ③ 运行时 F0 → F1 在第 2～4 步失败：失败分支先出推迟期，回退里的断电与温重启照常同步写穿。同一个 Hr 模型摆成在运行
//   （FW_RUNNING、HwOn 1、引擎 READY、组件 F0、全局接口挂上），MCU 不应 GLB_HALT，停 MCU 一步失败；回退的温重启与 stop 那一次一样在 P5 失败、
//   转冷 bringup，持 CtlLock 的同步写穿不少于 stop 一次（失败分支不出推迟期时，温重启那一段的几处都会被推迟）
static VOID TestGpuRtpmSwitchPersistDownFail(VOID)
{
  PGPU_DEVICE    Dev;
  PRKG_ENGINE    Eng;
  PDRIVER_OBJECT SavedDrv;
  ULONG          Mark;
  ULONG          Held;
  ULONG          Fail;
  ULONG          P4;

  KmdCaseBegin("gpu-rtpm-switch-persist-sync-on-down-failure");
  PersistDeferLogInit(TRUE);
  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_PersistDeferDrv);
  Dev = PersistDeferRigF1();
  Eng = RkgEng(Dev);
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  EngineReady(Eng);
  InterlockedExchange(&Eng->RtpmOff, 0);
  Dev->GpuRtpm.Cur = RKG_GPU_RTPM_F0;
  KeSetEvent(&Dev->GpuRtpmK.OnF0, IO_NO_INCREMENT, FALSE);
  SchedSharedSetup();                                // 全局接口挂上：引擎挂起（第 1 步）通过，GLB_HALT 等不到 MCU 停（第 2 步失败）
  Dev->Fw.Shared = (volatile ULONG *)g_SchedShared;
  Dev->Fw.SharedSize = sizeof(g_SchedShared);
  Dev->Fw.GlbIn = (volatile CSF_GLB_INPUT *)(g_SchedShared + 0x200u);
  Dev->Fw.GlbOut = (volatile CSF_GLB_OUTPUT *)(g_SchedShared + 0x300u);
  Dev->Fw.IfaceReady = TRUE;
  Mark = KmdLogMark();
  KmdLogWatch(&Dev->CtlLock);
  InterlockedExchange(&Dev->GpuRtpm.WantDown, 1);
  RkgGpuRtpmKick(Dev);
  (VOID)kshim_work_run_all();
  Held = KmdLogCreatesHeld();
  Fail = KmdLogLine(Mark, "gpu rtpm: component 0 F0 -> F1 failed at step");
  P4 = (Fail != KMD_LOG_NOT_FOUND) ? KmdLogLine(Fail, "power P4: 10c<-") : KMD_LOG_NOT_FOUND;
  KmdLogWatch(NULL);
  KCHECK(Fail != KMD_LOG_NOT_FOUND && P4 != KMD_LOG_NOT_FOUND && Dev->GpuRtpm.Cur == RKG_GPU_RTPM_F0,
         "the runtime F0 -> F1 fails at step 2-4 and its rollback warm resume passes P4: failure line %lu, P4 line %lu, cur F%u",
         Fail, P4, Dev->GpuRtpm.Cur);
  KCHECK(g_PersistDeferStopHeld != MAXULONG && Held >= g_PersistDeferStopHeld,
         "synchronous write-throughs under CtlLock: failed runtime F0 -> F1 %lu, stop wake %lu: the failure branch leaves the "
         "defer before the rollback (want at least as many as stop)", Held, g_PersistDeferStopHeld);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->Fw.Shared = NULL;
  Dev->Fw.SharedSize = 0;
  PersistDeferRigDown(Dev);
  RkgSetDriverObject(SavedDrv);
  PersistDeferLogInit(FALSE);
  KmdRegClear();
  KmdRegEnable(FALSE);
  KmdCaseEnd();
}

VOID TestGpuRtpmPersistDeferred(VOID)
{
  TestLogPersistDeferThisThread();
  TestGpuRtpmSwitchPersistRuntime();
  TestGpuRtpmSwitchPersistStop();
  TestGpuRtpmSwitchPersistDownFail();
}

// ---- 18. 页错误的处置次序（group.c 的 RkgSchedHandleMmuFaults 与 vm.c 的分段入口，vmfault.h） ---------------------------
// 处置次序在 group.c，vm.c 只读现场、关 AS、写归属与扫描行。这一节核三件拆分之后最容易走样的事：
//   a. 同一批里 AS0 与用户 AS 一起出错时，AS0 的复位请求排在用户 AS 停用超时之前（都在 vm.c 的 AsLock 循环里），
//      FaultReason 才是 MCU_FAULT（RkgResetRequest 只记第一次判死的原因）；
//   b. 杀组与放引用：故障 VM 在槽的组被判 FATAL_FAULT 杀掉，VM 引用回到调用前；
//   c. Parameters\PfScan = 1 时的行序：子队列现场 → 页错误行 → 归属行 → 扫描完成行 → 杀组行。
// 现场：引擎 READY、GPU 的 MMIO 窗口登记、HwOn 置真；固件接口不置就绪（RkgSchedHwOk 为假）：杀组不发 TERMINATE、直接
// 离槽，子队列现场写"no group of this vm is on a CSG slot (or the firmware interface is not usable)"那一行。进程经
// CreateProcess 真建（VM 是 vm.c 的私有外壳，页错误路径要写外壳里的 AsFaulted 与映射变更表），根表 PA 取一个不在
// kshim 假物理地址空间里的值（扫描按物理地址读，读不到就只扫 0 页）。故障状态字取开发板实测的用户 AS 页错误
// status 0x047002c2（docs/kmd/memory/process-vm/testing.md），地址是设想值。
typedef struct _MMU_FAULT_RIG {
  PGPU_DEVICE  Dev;
  PRKG_ENGINE  Eng;
  PRKG_PROCESS P;                                    // 用户进程，VM 占 AS1
} MMU_FAULT_RIG;

static PRKG_PROCESS SchedProcCreate(PGPU_DEVICE Dev, HANDLE Dxgk, BOOLEAN VmProc, BOOLEAN VmWorker, HANDLE hWorker)
{
  DXGKARG_CREATEPROCESS a;
  NTSTATUS              st;

  RtlZeroMemory(&a, sizeof a);
  a.hDxgkProcess = Dxgk;
  a.Flags.VirtualMachineProcess = VmProc ? 1 : 0;
  a.Flags.VirtualMachineWorkerProcess = VmWorker ? 1 : 0;
  a.hKmdVmWorkerProcess = hWorker;
  st = RkgDxgkCreateProcess(Dev, &a);
  KCHECK(NT_SUCCESS(st) && a.hKmdProcess != NULL, "CreateProcess(dxgk %p, flags 0x%x, worker %p): status 0x%08lx, hKmdProcess %p",
    Dxgk, a.Flags.Value, hWorker, st, a.hKmdProcess);
  return (PRKG_PROCESS)a.hKmdProcess;
}

static VOID MmuFaultRegs(ULONG As, ULONG Status, ULONG64 Va)
{
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_FAULTSTATUS(As), Status);
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_FAULTADDRESS(As), (ULONG)Va);
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_FAULTADDRESS(As) + 4u, (ULONG)(Va >> 32));
}

static BOOLEAN MmuFaultRigUp(MMU_FAULT_RIG *R, ULONG Dxgk)
{
  BOOLEAN  Upd = TRUE;
  NTSTATUS St;

  R->Dev = SchedDevAdd();
  R->Eng = RkgEng(R->Dev);
  EngineReady(R->Eng);
  R->Dev->Iface.DxgkCbReserveGpuVirtualAddressRange = FakeResvRtpm;
  R->Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  R->Dev->RegsLen = GPU_MMIO_SIZE;
  R->Dev->HwOn = TRUE;
  R->Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  R->Eng->GpuInfo.as_present = (uint32_t)GPU_EXPECT_AS_PRESENT;
  R->P = SchedProcCreate(R->Dev, (HANDLE)(ULONG_PTR)Dxgk, FALSE, FALSE, NULL);
  if (R->P == NULL) {
    return FALSE;
  }
  RkgVmSetRoot(R->P->Vm, 0x100000ull, 512, TRUE, &Upd);
  RkgHwGateShared(R->Eng);
  St = RkgVmActive(R->P->Vm);
  RkgHwGateRelease(R->Eng);
  KCHECK(St == STATUS_SUCCESS && R->P->Vm->AsId == 1 && R->Eng->As[1].Vm == R->P->Vm,
    "rig: the process VM takes AS1: status 0x%08lx, AsId %ld (want 1), As[1].Vm %p (want %p)", St, R->P->Vm->AsId,
    (VOID *)R->Eng->As[1].Vm, (VOID *)R->P->Vm);
  GpuSetMask(R->Dev, RK3588GPU_IRQ_MMU, 0x3u);       // 固件启动之后的样子：AS0、AS1 的故障位开着
  return (BOOLEAN)(St == STATUS_SUCCESS && R->P->Vm->AsId == 1);
}

static VOID MmuFaultRigDown(MMU_FAULT_RIG *R)
{
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_STATUS(1), 0u);
  RkgHwGateExclusive(R->Eng);
  RkgVmReleaseAllAs(R->Eng, FALSE);                  // 收回 AS 的软件账、清 MMU 无响应标记
  RkgHwGateRelease(R->Eng);
  if (R->P != NULL) {
    RkgDxgkDestroyProcess(R->Dev, (HANDLE)R->P);
  }
  R->Dev->Regs = NULL;                               // 窗口由 kshim 在用例结束时撤销，拆除时不归还
  R->Dev->RegsLen = 0;
  R->Dev->HwOn = FALSE;
  KmdDevRemove(R->Dev);
}

// a. AsBits = 0x3：AS0（MCU）与 AS1 同一批。AS1 的 AS_STATUS 一直是 ACTIVE：停用发 UPDATE 之前等不到空闲，
// GpuDevAsSendCmd 超时，排第二个复位请求（AS_TIMEOUT）。AS0 的请求先到，FaultReason 必须是 MCU_FAULT；AS1 的现场照常进 Out。
VOID TestMmuFaultAs0ReasonFirst(VOID)
{
  MMU_FAULT_RIG  R;
  RKG_FAULT_INFO F[GPU_AS_COUNT];
  ULONG          n = 99;
  ULONG          mark;
  ULONG          L0, L1;

  KmdCaseBegin("mmu-fault-as0-reason-first");
  RtlZeroMemory(&R, sizeof R);
  if (MmuFaultRigUp(&R, 0x7600u)) {
    MmuFaultRegs(0, 0x047002C2u, 0x04010000ull);
    MmuFaultRegs(1, 0x047002C2u, 0x0000000012345000ull);
    kshim_mmio_poke32(GPU_MMIO_PHYS + AS_STATUS(1), AS_STATUS_AS_ACTIVE);
    RtlZeroMemory(F, sizeof F);
    mark = KmdLogMark();
    RkgSchedHandleMmuFaults(R.Eng, 0x3u, F, &n);
    KCHECK(R.Eng->Faulted == 1 && R.Eng->FaultReason == RKGPU_RESET_MCU_FAULT,
      "AS0 and AS1 fault in one batch: Faulted %ld (want 1), FaultReason %lu (want the MCU fault %u, requested before the AS1 "
      "disable timed out)", R.Eng->Faulted, (ULONG)R.Eng->FaultReason, RKGPU_RESET_MCU_FAULT);
    KCHECK(n == 1u && F[0].As == 1u && F[0].Addr == 0x0000000012345000ull && F[0].VmId == R.P->Vm->Id &&
           R.P->Vm->UnhandledFault == TRUE,
      "the AS1 fault is still reported: %lu entr(y/ies) (want 1), As %lu (want 1), addr 0x%llx, vm id %lu (want %lu), VM unhandled %u",
      n, F[0].As, F[0].Addr, F[0].VmId, R.P->Vm->Id, (ULONG)R.P->Vm->UnhandledFault);
    L0 = KmdLogLine(mark, "unhandled page fault in AS0");
    L1 = KmdLogLine(mark, "vm: AS1 AS_ACTIVE bit stuck");
    KCHECK(L0 != KMD_LOG_NOT_FOUND && L1 != KMD_LOG_NOT_FOUND && L0 < L1,
      "the second reset request really happened and came after the AS0 one: AS0 fault line %lu, AS1 AS_ACTIVE stuck line %lu "
      "(want both, AS0 first)", L0, L1);
  }
  MmuFaultRigDown(&R);
  KmdCaseEnd();
}

// b、c 的现场：在槽 0 上摆一个 ACTIVE 组，组的 VM 是故障 VM（组持一个 VM 引用、槽持一个组引用）。
static ULONG MmuFaultKillCase(BOOLEAN PfScan, ULONG Handle, ULONG Dxgk)
{
  static SCHED_BIND_GROUP S;
  static RKG_KBO          Ring, Iface, Syncobjs;
  static UCHAR            RingMem[512];
  static UCHAR            IfaceMem[0x2000];
  static CSF_CSG_INPUT    CsgIn;
  static CSF_CSG_OUTPUT   CsgOut;
  static CSF_CS_INPUT     CsIn;
  static CSF_CS_OUTPUT    CsOut;
  static RKG_JOB          Pending;
  MMU_FAULT_RIG           R;
  RKG_FAULT_INFO          F[GPU_AS_COUNT];
  ULONG                   n = 99;
  ULONG                   mark = 0;
  LONG                    Ref0;
  CHAR                    Want[96];

  RtlZeroMemory(&R, sizeof R);
  if (!MmuFaultRigUp(&R, Dxgk)) {
    MmuFaultRigDown(&R);
    return KMD_LOG_NOT_FOUND;
  }
  R.Eng->CsgSlotCount = 1;
  R.Eng->CsSlotCount = 1;
  R.Eng->PfScan = PfScan ? 1u : 0u;
  CsgWaitingGroup(&S, R.Eng, Handle, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);                    // 没有待发作业
  RkgVmGet(R.P->Vm);
  S.Group.Vm = R.P->Vm;
  S.Group.Ref = 2;                                   // 自己一个 + 槽一个（离槽时放）
  S.Group.Slot = 0;
  CsgSlotWire(R.Eng, 0, &CsgIn, &CsgOut, &CsIn, &CsOut, &S.Group);
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  R.Eng->CsgSlotsUsed = 1;
  InsertTailList(&R.Eng->WddmGroups, &S.Group.WddmLink);
  MmuFaultRegs(1, 0x047002C2u, 0x0000000012345000ull);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT, GPU_IRQ_CLEAN_CACHES_COMPLETED);   // 停用之后的清缓存完成
  Ref0 = R.P->Vm->Ref;
  RtlZeroMemory(F, sizeof F);
  mark = KmdLogMark();
  RkgSchedHandleMmuFaults(R.Eng, 0x2u, F, &n);
  (VOID)RtlStringCbPrintfA(Want, sizeof Want, "sched: group %lu on faulting VM %lu: FATAL_FAULT", Handle, R.P->Vm->Id);
  KCHECK(n == 1u && F[0].As == 1u && F[0].Addr == 0x0000000012345000ull && R.P->Vm->UnhandledFault == TRUE,
    "one user AS fault reported: %lu entr(y/ies) (want 1), As %lu (want 1), addr 0x%llx, VM unhandled %u", n, F[0].As, F[0].Addr,
    (ULONG)R.P->Vm->UnhandledFault);
  KCHECK(S.Group.Fatal != FALSE && S.Group.FatalQueues == 0x1u && S.Group.State == RKG_GROUP_TERMINATED && S.Group.Slot < 0 &&
         R.Eng->Slots[0].Group == NULL && KmdLogFind(mark, Want) != NULL,
    "the group on the faulting VM is killed by RkgGroupKillVm: fatal %u, fatal queues 0x%lx (want 0x1), state %lu (want "
    "TERMINATED %u), slot %ld, slot group %p, line '%s' %s", (ULONG)S.Group.Fatal, S.Group.FatalQueues, S.Group.State,
    RKG_GROUP_TERMINATED, S.Group.Slot, (VOID *)R.Eng->Slots[0].Group, Want, KmdLogFind(mark, Want) ? "present" : "missing");
  KCHECK(R.P->Vm->Ref == Ref0,
    "the VM references taken by the fault path are all put back: Ref %ld (want %ld as before the call)", R.P->Vm->Ref, Ref0);
  RemoveEntryList(&S.Group.WddmLink);
  RkgVmPut(R.P->Vm);                                 // 组的 VM 引用
  MmuFaultRigDown(&R);
  return mark;
}

// b. AsBits = 0x2，PfScan 关：故障 VM 在槽的组被判 FATAL_FAULT 杀掉，现场进 Out，VM 引用回到调用前。
VOID TestSchedMmuFaultKillsGroup(VOID)
{
  KmdCaseBegin("sched-mmu-fault-kills-group");
  (VOID)MmuFaultKillCase(FALSE, 4300u, 0x7610u);
  KmdCaseEnd();
}

// c. 同一现场、PfScan = 1：子队列现场行在页错误行之前，扫描完成行在归属行之后、杀组行之前（板上由 KMD-RCV-PF:pfscan-kmt
// 核同一次序）。pfscan #<n> 的 n 是文件级计数，不随用例复位，从日志里读出来再配对。
VOID TestSchedMmuFaultPfScanOrder(VOID)
{
  ULONG       mark;
  const char *First;
  ULONG       Nth = 0;
  CHAR        CsNeedle[32];
  CHAR        DoneNeedle[32];
  ULONG       Lcs, Lpf, Lva, Ldone, Lkill;

  KmdCaseBegin("sched-mmu-fault-pfscan-order");
  mark = MmuFaultKillCase(TRUE, 4301u, 0x7620u);
  First = (mark != KMD_LOG_NOT_FOUND) ? KmdLogFind(mark, "pfscan #") : NULL;
  if (First != NULL) {
    (VOID)sscanf_s(strstr(First, "pfscan #") + 8, "%lu", &Nth);
  }
  (VOID)RtlStringCbPrintfA(CsNeedle, sizeof CsNeedle, "pfscan #%lu cs", Nth);
  (VOID)RtlStringCbPrintfA(DoneNeedle, sizeof DoneNeedle, "pfscan #%lu done (vm ", Nth);
  Lcs = (First != NULL) ? KmdLogLine(mark, CsNeedle) : KMD_LOG_NOT_FOUND;
  Lpf = (First != NULL) ? KmdLogLine(mark, "vm: unhandled page fault in AS1") : KMD_LOG_NOT_FOUND;
  Lva = (First != NULL) ? KmdLogLine(mark, "vm: fault va 12345000") : KMD_LOG_NOT_FOUND;
  Ldone = (First != NULL) ? KmdLogLine(mark, DoneNeedle) : KMD_LOG_NOT_FOUND;
  Lkill = (First != NULL) ? KmdLogLine(mark, "FATAL_FAULT") : KMD_LOG_NOT_FOUND;
  KCHECK(Nth != 0u && Lcs != KMD_LOG_NOT_FOUND && Lpf != KMD_LOG_NOT_FOUND && Lva != KMD_LOG_NOT_FOUND &&
         Ldone != KMD_LOG_NOT_FOUND && Lkill != KMD_LOG_NOT_FOUND && Lcs < Lpf && Lpf < Lva && Lva < Ldone && Ldone < Lkill,
    "PfScan = 1 line order for pfscan #%lu: queue scene %lu < page fault %lu < fault va %lu < scan done %lu < FATAL_FAULT %lu "
    "(want all present, in this order)", Nth, Lcs, Lpf, Lva, Ldone, Lkill);
  KCHECK(Ldone != KMD_LOG_NOT_FOUND && KmdLogFind(mark, "fault va 12345000)") != NULL,
    "the scan-done line carries the fault address of the page fault line (fault va 12345000)");
  KmdCaseEnd();
}

// d. pfdump 认 D3D12 组的角色（Parameters\PfHeapAll，增量渲染页错误的探针）：6 条队列的组（建组时的 CS 0/1/2 加硬件队列
// CS 3/4/5，dynamic-indexing 失败现场 group 4369），片元硬件队列 CS 4 报 CS_FATAL（exception 0x48、info 0xbfe70d0 取自现场）。
// PfHeapAll = 1 时挑同组的 CS 3（CS 0/1/2 与 CS 5 不认），转储写 peer cs3；PfHeapAll = 0 时与原来相同，挑 CS 0 与 CS 1。
// 进程的根表不在 kshim 的假物理地址里，流读不到：只核挑出的队列、请求里的队列数与 peer 行。
static VOID PfDumpRoleCase(ULONG PfHeapAll, ULONG Handle, ULONG Dxgk)
{
  static SCHED_BIND_GROUP S;
  static RKG_KBO          Ring, Iface, Syncobjs;
  static UCHAR            RingMem[512];
  static UCHAR            IfaceMem[0x2000];
  static RKG_JOB          Pending;
  MMU_FAULT_RIG           R;
  RKG_PF_DUMP_REQ         Req;
  ULONG                   mark;
  ULONG                   q;
  CHAR                    Cs3[64];
  CHAR                    Cs0[64];
  CHAR                    Cs1[64];

  RtlZeroMemory(&R, sizeof R);
  if (!MmuFaultRigUp(&R, Dxgk)) {
    MmuFaultRigDown(&R);
    return;
  }
  R.Eng->PfHeapAll = PfHeapAll;
  CsgWaitingGroup(&S, R.Eng, Handle, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);                    // 没有待发作业
  RkgVmGet(R.P->Vm);
  S.Group.Vm = R.P->Vm;
  for (q = 1; q < 6u; q++) {
    S.Queue[q].Group = &S.Group;
    S.Queue[q].Index = q;
    InitializeListHead(&S.Queue[q].Pending);
    InitializeListHead(&S.Queue[q].InFlight);
    S.Group.Queues[q] = &S.Queue[q];
  }
  S.Group.QueueCount = 6u;
  RkgHwGateShared(R.Eng);
  RkgLockAcquire(&R.Eng->SchedLock);
  RkgPfDumpRequestLocked(R.Eng, &S.Group, 0u, 4u, &S.Queue[4], 0u, 0u, 0x48u, 0xBFE70D0ull);
  RkgLockRelease(&R.Eng->SchedLock);
  RkgHwGateRelease(R.Eng);
  Req = R.Eng->PfDump[0];
  KCHECK(Req.Vm == R.P->Vm && Req.Cs == 4u && Req.QueueCount == 6u && Req.PfHeapAll == PfHeapAll &&
         ((PfHeapAll != 0) ? (Req.PeerCount == 1u && Req.Peer[0].Cs == 3u)
                           : (Req.PeerCount == 2u && Req.Peer[0].Cs == 0u && Req.Peer[1].Cs == 1u)),
    "pfdump request of CS 4 in a 6-queue group, PfHeapAll %lu: queue count %lu, %lu peer(s) cs%lu cs%lu (want cs3 alone when "
    "on, cs0 and cs1 when off)", PfHeapAll, Req.QueueCount, Req.PeerCount, Req.Peer[0].Cs, Req.Peer[1].Cs);
  (VOID)RtlStringCbPrintfA(Cs3, sizeof Cs3, "pfdump #%lu peer cs3: group %lu", Req.Nth, Handle);
  (VOID)RtlStringCbPrintfA(Cs0, sizeof Cs0, "pfdump #%lu peer cs0: group %lu", Req.Nth, Handle);
  (VOID)RtlStringCbPrintfA(Cs1, sizeof Cs1, "pfdump #%lu peer cs1: group %lu", Req.Nth, Handle);
  mark = KmdLogMark();
  RkgSchedPfDumpRun(R.Eng, FALSE);
  if (PfHeapAll != 0) {
    KCHECK(KmdLogFind(mark, Cs3) != NULL && KmdLogFind(mark, Cs0) == NULL && KmdLogFind(mark, Cs1) == NULL,
      "PfHeapAll 1: the dump writes '%s' and no peer cs0 / cs1 line", Cs3);
  } else {
    KCHECK(KmdLogFind(mark, Cs3) == NULL && KmdLogFind(mark, Cs0) != NULL && KmdLogFind(mark, Cs1) != NULL,
      "PfHeapAll 0: the dump writes '%s' and '%s' as before, no peer cs3 line", Cs0, Cs1);
  }
  KCHECK(R.Eng->PfDump[0].Vm == NULL, "the dump run consumes the request (VM reference put back)");
  RkgVmPut(R.P->Vm);                                 // 组的 VM 引用
  MmuFaultRigDown(&R);
}

// 每个现场一个用例：MMU 窗口在用例结束时才撤，同一用例里不能建两次。
VOID TestPfDumpD3d12Peers(VOID)
{
  KmdCaseBegin("pfdump-d3d12-peers-on");
  PfDumpRoleCase(1u, 4369u, 0x7630u);
  KmdCaseEnd();
  KmdCaseBegin("pfdump-d3d12-peers-off");
  PfDumpRoleCase(0u, 4370u, 0x7640u);
  KmdCaseEnd();
}

// e. 推入记录（Parameters\PushTrace，增量渲染页错误的探针）：同 b 的现场，页错误之前经 RkgWddmSubmit 就地推入一个作业（固件
// 接口只在提交时置就绪，页错误处置仍照 b 不发 TERMINATE）。PushTrace = 0：环一条都不写，页错误之后没有 pushtrace 行，vm fault
// 行没有 gpu timestamp；PushTrace = 1：环里一条，页错误之后有头行与这一条（组、CS、fence、序言 0x233 与 wait_frag 0），vm fault
// 行尾带 gpu timestamp（计数器取 GPU_TIMESTAMP 的 MMIO 值）。CSIF 96/4/8 与 status 是开发板读数，fence 与时间戳是设想值。
static VOID PushTraceCase(ULONG PushTrace, ULONG Handle, ULONG Dxgk)
{
  static SCHED_BIND_GROUP S;
  static RKG_KBO          Ring, Iface, Syncobjs;
  static UCHAR            RingMem[4096];
  static UCHAR            IfaceMem[0x2000];
  static CSF_CSG_INPUT    CsgIn;
  static CSF_CSG_OUTPUT   CsgOut;
  static CSF_CS_INPUT     CsIn;
  static CSF_CS_OUTPUT    CsOut;
  static RKG_JOB          Pending;
  static RKG_SUB_PRIV     Sub;
  MMU_FAULT_RIG           R;
  RKG_FAULT_INFO          F[GPU_AS_COUNT];
  ULONG                   n = 99;
  ULONG                   mark;
  NTSTATUS                St;
  CHAR                    Head[96];
  CHAR                    Rec[160];

  RtlZeroMemory(&R, sizeof R);
  if (!MmuFaultRigUp(&R, Dxgk)) {
    MmuFaultRigDown(&R);
    return;
  }
  R.Eng->CsgSlotCount = 1;
  R.Eng->CsSlotCount = 1;
  R.Eng->PushTrace = PushTrace;
  R.Eng->PushTraceLogged = 0;
  RtlZeroMemory(&R.Eng->PushRing, sizeof R.Eng->PushRing);
  R.Eng->Csif.cs_reg_count = 96u;
  R.Eng->Csif.unpreserved_cs_reg_count = 4u;
  R.Eng->Csif.scoreboard_slot_count = 8u;
  CsgWaitingGroup(&S, R.Eng, Handle, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);                    // 作业经 RkgWddmSubmit 来
  RkgVmGet(R.P->Vm);
  S.Group.Vm = R.P->Vm;
  S.Group.Ref = 2;                                   // 自己一个 + 槽一个（离槽时放）
  S.Group.Slot = 0;
  S.Queue[0].Doorbell = 1u;
  CsgSlotWire(R.Eng, 0, &CsgIn, &CsgOut, &CsIn, &CsOut, &S.Group);
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  R.Eng->CsgSlotsUsed = 1;
  InsertTailList(&R.Eng->WddmGroups, &S.Group.WddmLink);
  RtlZeroMemory(&Sub, sizeof Sub);
  Sub.Magic = RKG_SUB_PRIV_MAGIC;
  Sub.Version = RKG_SUB_PRIV_VERSION;
  Sub.QueueCount = 1;
  Sub.Queues[0].QueueIndex = 0;
  Sub.Queues[0].StreamAddr = 0x100000ull;
  Sub.Queues[0].StreamSize = 64u;
  kshim_mmio_poke32(GPU_MMIO_PHYS + RKG_GPU_TIMESTAMP, 0x3456789Au);
  kshim_mmio_poke32(GPU_MMIO_PHYS + RKG_GPU_TIMESTAMP + 4u, 0x1u);
  R.Dev->Fw.IfaceReady = TRUE;                       // 就地推入要 RkgSchedHwOk
  St = RkgWddmSubmit(R.Dev, &S.Group, &Sub, 6001u, FALSE);
  R.Dev->Fw.IfaceReady = FALSE;
  KCHECK(NT_SUCCESS(St) && !IsListEmpty(&S.Queue[0].InFlight) && S.Queue[0].Seqno == 1u &&
         R.Eng->PushRing.Count == ((PushTrace != 0) ? 1u : 0u) && R.Eng->PushRing.Total == ((PushTrace != 0) ? 1u : 0u),
    "PushTrace %lu: the submit writes one job to the ring (status 0x%08lx, seqno %llu) and the push ring holds %lu record(s) "
    "(want %lu)", PushTrace, St, S.Queue[0].Seqno, R.Eng->PushRing.Count, (PushTrace != 0) ? 1u : 0u);
  MmuFaultRegs(1, 0x047002C2u, 0x0000810430018100ull);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  RtlZeroMemory(F, sizeof F);
  mark = KmdLogMark();
  RkgSchedHandleMmuFaults(R.Eng, 0x2u, F, &n);
  (VOID)RtlStringCbPrintfA(Head, sizeof Head, "pushtrace #1: 1 push(es) of this GPU before the fault (vm %lu fault va 810430018100; "
                           "gpu timestamp 5173049498)", R.P->Vm->Id);
  (VOID)RtlStringCbPrintfA(Rec, sizeof Rec, "pushtrace #1 1/1: t ");
  if (PushTrace != 0) {
    KCHECK(KmdLogFind(mark, Head) != NULL && KmdLogFind(mark, Rec) != NULL &&
           KmdLogFind(mark, "gpu_ts 5173049498 group ") != NULL && KmdLogFind(mark, " cs 0 fence 6001 seqno 1 preamble 0x233 ") != NULL &&
           KmdLogFind(mark, "wait_frag 0 hwq 0") != NULL &&
           KmdLogFind(mark, "access READ; gpu timestamp 5173049498") != NULL,
      "PushTrace 1: header '%s', the record (fence 6001 seqno 1 preamble 0x233) and the vm fault line ending in the gpu "
      "timestamp", Head);
    KCHECK(KmdLogLine(mark, "vm: unhandled page fault in AS1") < KmdLogLine(mark, "pushtrace #1:") &&
           KmdLogLine(mark, "pushtrace #1 1/1") < KmdLogLine(mark, "FATAL_FAULT"),
      "PushTrace 1: the pushtrace lines come after the page fault line and before the group is killed");
  } else {
    KCHECK(KmdLogFind(mark, "pushtrace") == NULL && KmdLogFind(mark, "gpu timestamp") == NULL &&
           KmdLogFind(mark, "vm: unhandled page fault in AS1") != NULL && R.Eng->PushRing.Count == 0u,
      "PushTrace 0: no pushtrace line, no gpu timestamp on the vm fault line, the ring stays empty (%lu)", R.Eng->PushRing.Count);
  }
  RemoveEntryList(&S.Group.WddmLink);
  RkgSchedKillAll(R.Eng, FALSE);
  RkgRetireAdvance(R.Dev);
  RkgVmPut(R.P->Vm);                                 // 组的 VM 引用
  MmuFaultRigDown(&R);
}

VOID TestSchedMmuFaultPushTrace(VOID)
{
  KmdCaseBegin("sched-mmu-fault-pushtrace-off");
  PushTraceCase(0u, 4302u, 0x7650u);
  KmdCaseEnd();
  KmdCaseBegin("sched-mmu-fault-pushtrace-on");
  PushTraceCase(1u, 4303u, 0x7660u);
  KmdCaseEnd();
}

// ---- 19. 虚拟机来宾进程销毁时终止它在槽的组（ddi.c 的 RkgDxgkDestroyProcess → paging.c 的 RkgPgDestroyBegin） ---------
// DestroyProcess 的编排在 ddi.c，前半（含虚拟机进程的退出清理）在 paging.c，组终止经 RKG_PG_HOOKS.GroupsTerm（group.c 的
// RkgGroupsOfVmTerminate）。pg-own-ptbuf-pvvm（test_kmd_mem.c）里的虚拟机进程没有真组、计数是直接调 RkgProcessVmNoteGroupTerm
// 算的；这里经 CreateProcess 真建一个工作者进程与登记到它名下的来宾进程，在槽 0 上摆一个 VM 是来宾 VM 的 ACTIVE 组，
// 经 DestroyProcess 真收：核组已终止离槽、工作者对象的终止计数加一、来宾数减一；再销毁工作者、放掉组的 VM 引用，工作者
// 对象随来宾对象的最后一个引用释放，写清理汇总行（需要 SetVirtualMachineData 记过 GUID）。
// 固件接口不置就绪（RkgSchedHwOk 为假）：杀组不发 TERMINATE、直接离槽，计入"终止"而不是"留槽"。
VOID TestPvDestroyTermsGroup(VOID)
{
  static SCHED_BIND_GROUP S;
  static RKG_KBO          Ring, Iface, Syncobjs;
  static UCHAR            RingMem[512];
  static UCHAR            IfaceMem[0x2000];
  static CSF_CSG_INPUT    CsgIn;
  static CSF_CSG_OUTPUT   CsgOut;
  static CSF_CS_INPUT     CsIn;
  static CSF_CS_OUTPUT    CsOut;
  static RKG_JOB          Pending;
  static const GUID       Guid = { 0x00112233u, 0x4455u, 0x6677u, { 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF } };
  DXGKARG_SETVIRTUALMACHINEDATA Sv;
  PGPU_DEVICE  Dev;
  PRKG_ENGINE  Eng;
  PRKG_PROCESS Worker;
  PRKG_PROCESS Guest;
  RKG_VM      *GuestVm;
  NTSTATUS     St;
  LONG         Done0, Guests0, Gone0;
  ULONG        mark;
  CHAR         Want[64];

  KmdCaseBegin("pv-destroy-terms-group");
  Dev = SchedDevAdd();
  Eng = RkgEng(Dev);
  EngineReady(Eng);
  Dev->Iface.DxgkCbReserveGpuVirtualAddressRange = FakeResvRtpm;
  Worker = SchedProcCreate(Dev, (HANDLE)(ULONG_PTR)0x7700u, FALSE, TRUE, NULL);
  Guest = (Worker != NULL) ? SchedProcCreate(Dev, (HANDLE)(ULONG_PTR)0x7701u, TRUE, FALSE, (HANDLE)Worker) : NULL;
  KCHECK(Worker != NULL && Guest != NULL && Guest->VmWorker == Worker && Worker->VmGuestCount == 1 && Guest->Vm != NULL,
    "a VM worker and a guest registered under it: worker %p, guest %p, guest VmWorker %p (want the worker), worker guest "
    "count %ld (want 1)", (VOID *)Worker, (VOID *)Guest, Guest ? (VOID *)Guest->VmWorker : NULL, Worker ? Worker->VmGuestCount : -1);
  if (Worker == NULL || Guest == NULL || Guest->VmWorker != Worker) {
    if (Guest != NULL) {
      RkgDxgkDestroyProcess(Dev, (HANDLE)Guest);
    }
    if (Worker != NULL) {
      RkgDxgkDestroyProcess(Dev, (HANDLE)Worker);
    }
    KmdDevRemove(Dev);
    KmdCaseEnd();
    return;
  }
  RtlZeroMemory(&Sv, sizeof Sv);
  Sv.hKmdVmWorkerProcess = (HANDLE)Worker;
  Sv.pVmGuid = (GUID *)&Guid;
  St = RkgDxgkSetVirtualMachineData(Dev, &Sv);
  KCHECK(St == STATUS_SUCCESS && Worker->VmRecorded == 1, "SetVirtualMachineData on the worker: status 0x%08lx, recorded %ld (want 1)",
    St, Worker->VmRecorded);

  // 在槽 0 上的 ACTIVE 组，VM 是来宾的（组持一个 VM 引用、槽持一个组引用）；在 WddmGroups 上，GroupsTerm 按它找组
  Eng->CsgSlotCount = 1;
  Eng->CsSlotCount = 1;
  GuestVm = Guest->Vm;
  CsgWaitingGroup(&S, Eng, 4310u, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);
  RkgVmGet(GuestVm);
  S.Group.Vm = GuestVm;
  S.Group.Ref = 2;
  S.Group.Slot = 0;
  CsgSlotWire(Eng, 0, &CsgIn, &CsgOut, &CsIn, &CsOut, &S.Group);
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  Eng->CsgSlotsUsed = 1;
  InsertTailList(&Eng->WddmGroups, &S.Group.WddmLink);

  Done0 = Worker->VmGroupsTerm + Worker->VmGroupsLeft;
  Guests0 = Worker->VmGuestCount;
  Gone0 = Worker->VmGuestsGone;
  mark = KmdLogMark();
  St = RkgDxgkDestroyProcess(Dev, (HANDLE)Guest);    // 来宾对象由组的 VM 引用保活
  KCHECK(St == STATUS_SUCCESS && S.Group.State == RKG_GROUP_TERMINATED && S.Group.Slot < 0 && S.Group.Destroyed != FALSE &&
         Eng->Slots[0].Group == NULL && Eng->CsgSlotsUsed == 0,
    "DestroyProcess of the guest terminates its group on slot 0: status 0x%08lx, state %lu (want TERMINATED %u), slot %ld, "
    "destroyed %u, slot group %p, slots used %ld", St, S.Group.State, RKG_GROUP_TERMINATED, S.Group.Slot,
    (ULONG)S.Group.Destroyed, (VOID *)Eng->Slots[0].Group, Eng->CsgSlotsUsed);
  KCHECK(Worker->VmGroupsTerm + Worker->VmGroupsLeft == Done0 + 1 && Worker->VmGroupsLeft == 0 &&
         Worker->VmGuestCount == Guests0 - 1 && Worker->VmGuestsGone == Gone0 + 1,
    "the worker object counts it: groups terminated %ld + left %ld (want %ld in total, 0 left), guest count %ld (want %ld), "
    "guests gone %ld (want %ld)", Worker->VmGroupsTerm, Worker->VmGroupsLeft, Done0 + 1, Worker->VmGuestCount, Guests0 - 1,
    Worker->VmGuestsGone, Gone0 + 1);
  KCHECK(KmdLogFind(mark, "cleanup: 1 group(s) terminated, 0 left on slots") != NULL,
    "RkgGroupsOfVmTerminate writes its line for the guest VM (1 group terminated, 0 left)");

  RemoveEntryList(&S.Group.WddmLink);
  RkgDxgkDestroyProcess(Dev, (HANDLE)Worker);        // 工作者对象由来宾对象的登记引用保活
  mark = KmdLogMark();
  RkgVmPut(GuestVm);                                 // 组的 VM 引用：来宾 VM 的最后一个 → 来宾对象 → 工作者对象释放
  (VOID)RtlStringCbPrintfA(Want, sizeof Want, "guest processes destroyed %ld, groups terminated %ld, groups left 0", Gone0 + 1,
                           Done0 + 1);
  KCHECK(KmdLogFind(mark, "pg vm cleanup: vm ") != NULL && KmdLogFind(mark, Want) != NULL,
    "the worker object is released with the guest's last reference and writes the cleanup summary: '%s' %s", Want,
    KmdLogFind(mark, Want) ? "present" : "missing");
  KmdDevRemove(Dev);
  KmdCaseEnd();
}
