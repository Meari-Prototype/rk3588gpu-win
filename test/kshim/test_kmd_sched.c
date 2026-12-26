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
// 用例按主题分在 test_kmd_sched_{tdr,slot,oom,reset,term,state,csg}.c（拆分方案 v2 #18）；共用的包含、类型与原型在
//   test_kmd_sched.h，本文件留共用件与 main（main 的调用次序就是运行次序）。
#include "test_kmd_sched.h"

PGPU_DEVICE SchedDevAdd(VOID)
{
  PGPU_DEVICE Dev = KmdDevAdd();
  KmdIfaceInstall(Dev);
  return Dev;
}

// 引擎启动之后的状态（RkgEngineStartLocked 的末尾），硬件仍不在
VOID EngineReady(PRKG_ENGINE Eng) { InterlockedExchange(&Eng->State, RKGPU_ENGINE_READY); }

// 分页包（调用者持 PagingLock）：Held 的栅栏压到复位之后，Done 的栅栏已执行完、排在它后面
VOID PagingHeldThenDone(PGPU_DEVICE Dev, UINT Held, UINT Done)
{
  RkgLockAcquire(&Dev->PagingLock);
  RkgRetireHoldForReset(Dev, Held, 1);
  RkgRetireCompleteNow(Dev, Done, "paging");
  RkgLockRelease(&Dev->PagingLock);
}

// 最后一次 DMA_COMPLETED 上报的栅栏号；没有时回 0
UINT LastCompletedReport(ULONG *Count)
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
BOOLEAN HwGateFree(PRKG_ENGINE Eng)
{
  KeEnterCriticalRegion();
  BOOLEAN got = ExAcquireResourceExclusiveLite(&Eng->HwGate, FALSE);
  if (got) ExReleaseResourceLite(&Eng->HwGate);
  KeLeaveCriticalRegion();
  return got;
}

// 固件在全局门铃上确认 TERMINATE 和 PING。SUSPEND 保持开发板实测的未确认状态。确认的 CSG 槽号取 g_HangSlot（用例按
// 各自的开发板实测槽号设置，用完改回 7）。
ULONG g_HangSlot = 7;

BOOLEAN FinishHangDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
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
BOOLEAN AckCsgDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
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

NTSTATUS g_HoldInvSt;      // 作废回调要回的状态
ULONG    g_HoldInvCalls;   // 作废回调被调的次数
HANDLE   g_HoldInvCtx;     // 作废回调收到的上下文句柄

NTSTATUS APIENTRY FakeInvalidateHwContext(IN_CONST_PDXGKARGCB_INVALIDATEHWCONTEXT Args)
{
  g_HoldInvCalls++;
  g_HoldInvCtx = Args->hHwContext;
  return g_HoldInvSt;
}

VOID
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

// 固件在门铃上确认 CSG 的 START / RESUME 与 ENDPOINT_CONFIG（与 AckCsgDoorbell 同一写法，多认状态域）。
// g_CsgStartAckMute 为真时门铃照写、一个 ack 也不抄回（"固件不确认 START"的那一场）。
BOOLEAN g_CsgStartAckMute;
BOOLEAN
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

// 杀组（与 ddi.c 的 DestroyContext 同一次序：HwGate 共享 + SchedLock 下杀组，原因 = 上下文销毁）。
VOID MatrixKill (PRKG_ENGINE Eng, RKG_GROUP *G)
{
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgGroupKillLocked(G, RKG_KILL_DESTROY);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
}

ULONG ListEntryCount(PLIST_ENTRY Head)
{
  ULONG N = 0;

  for (PLIST_ENTRY E = Head->Flink; E != Head; E = E->Flink) {
    N++;
  }
  return N;
}

TEST_JOB_X *TestJobAdd(RKG_QUEUE *Q, ULONG64 Seq, PRKG_FENCE_TRACK Track)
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

VOID TestJobsFreeLeft(RKG_QUEUE *Q)
{
  while (!IsListEmpty(&Q->InFlight)) {
    PLIST_ENTRY E = RemoveHeadList(&Q->InFlight);

    ExFreePoolWithTag(CONTAINING_RECORD(E, RKG_JOB, Link), RKG_POOL_TAG);
  }
}

LONG MmioFindWriteValue(ULONG64 Pa, ULONG64 Value, ULONG From)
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
UCHAR g_SchedShared[0x20000];

static VOID ShW32(ULONG Off, ULONG Val)
{
  *(volatile ULONG *)(g_SchedShared + Off) = Val;
}

VOID SchedSharedSetup(VOID)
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

BOOLEAN FwReloadMmioWrite(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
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

int main(int argc, char **argv)
{
  if (!KmdInit(argc, argv)) return 2;
  TestTdrAfterPingTimeout();
  TestTdrMidSubmitHwGate();
  TestTdrManualResetPending();
  TestSlowResetPersistNotUnderCtlLock();
  TestAs0FaultMasksMmuIrq();
  TestMmuFaultAs0ReasonFirst();                       // 同一批 AS0 + AS1：AS0 的复位请求先于 AS1 停用超时
  TestSchedMmuFaultKillsGroup();                      // RkgSchedHandleMmuFaults 杀故障 VM 在槽的组、放回 VM 引用
  TestSchedMmuFaultPfScanOrder();                     // PfScan = 1：子队列现场、页错误、归属、扫描完成、杀组的行序
  TestPfDumpD3d12Peers();                             // PfHeapAll：6 条队列的组 CS 4 出错时挑 CS 3（关时挑 CS 0/1）
  TestSchedMmuFaultPushTrace();                       // PushTrace：0 时不记不写，1 时页错误之后写推入记录、vm fault 行带时间戳
  TestPvDestroyTermsGroup();                          // 经 DestroyProcess 销毁虚拟机来宾：它在槽的组终止、工作者对象计数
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
  TestOomBoardAll();                                  // g_OomBoard 逐条（循环在 test_kmd_sched_oom.c）
  TestOomHoldRules();
  TestOomBadStats();
  TestOomNotPending();
  TestPfdTilerLog();
  TestPfdD3d12Roles();                                // PfHeapAll：带硬件队列的组按 CS 3/4 认角色
  TestPfdPlistSnapLog();
  TestHardResetPowerCycle(FALSE);
  TestHardResetPowerCycle(TRUE);
  TestLeftoverSwitchOff();
  TestLeftoverHardReset(TRUE);
  TestLeftoverHardReset(FALSE);
  TestVopMmuGpuPowerSnapshot();
  TestIrqSinkTable();
  TestIrqSinkIsrOrder();
  TestIrqSinkDpcOrder();
  TestIrqSinkBrokenStop();
  TestGpuRtpmStateMachine();
  TestTdrQuiesceBeforeHwGate();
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
  TestGpuRtpmPersistDeferred();                        // 整卡运行时电源切换推迟同步写穿
  return KmdFinish("test_kmd_sched");
}
