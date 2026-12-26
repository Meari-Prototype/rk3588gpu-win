// test_kmd_sched.h：test_kmd_sched 各份源文件共用的包含、类型、共用件与用例原型（拆分方案 v2 #18）。
//   实现分在骨架 test_kmd_sched.c（共用件与 main）与 test_kmd_sched_<主题>.c；main 的调用次序就是运行次序。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#pragma once

#include "kmd_test.h"
#include "../../driver/video.h"  // Dev->Vid 是指针，字段要驱动的 GPU_VIDEO：包含次序里 WDK 的 km\video.h 排在 driver\ 之前（run-kshim.ps1 的 $kshimInc），写 "video.h" 取到 WDK 的头
#include "jobtimeout.h"   // 硬件调度下作业超时到期改判的纯判定（被抢走端点的占核组仍算执行/持端点）
#include "jobseq.h"       // JS_FLUSH_ID_*：RkgFlushIdSampleLocked 的三档取样
#include "suspack.h"
#include "heap.h"         // RKG_HEAP_POOL / RKG_HEAP 的布局：tiler OOM 用例按开发板实测的堆状态摆一个到了上限的堆
#include "pwrsave.h"      // RkgEngineResume
#include "rk3588gpu.h"    // RkgDriverObject / RkgSetDriverObject：DriverEntry 登记的本驱动对象（工作项的 IoObject）
#include "hwq_calc.h"     // RkgHwqHoldJob、RkgHwqHoldAbandonAll、RkgHwqWinAbandonAll：暂扣的进度栅栏与复位窗口
#include "vopmmu.h"       // GPU 断电/上电那一刻的 vop_mmu 读数、交回记录与固件启动失败的三行（第 10 节）
#include "dispout.h"      // RkgDispIsr / RkgDispDpc：中断回调表的显示一项（第 10b 节）
#include "irq_sink.h"     // RKG_IRQ_SINKS：hw.c 回调上层的表（第 10b 节）
#include "video_calc.h"   // RKG_VID_MMU_RUN、RKG_VID_MMU_PAGE_FAULT（vop_mmu 与视频共用的寄存器偏移）
#include "reset.h"        // GpuFwReloadAndStart（固件重载启动）
#include "sched_int.h"    // RKG_JOB_X：调度器的作业外壳（造在飞作业的用例按它分配）
#include "vmfault.h"      // RkgSchedHandleMmuFaults：页错误的处置入口（第 4 节、第 18 节）
#include <stdio.h>
#include <string.h>

// 预留区全部叶表已链接的进程（RkgProcessResvLinked 只读 Magic / LeafCount / ResvSize / LinkedMask，不需要真进程）
typedef struct _SCHED_FAKE_PROC {
  RKG_PROCESS P;
  RKG_VM      Vm;                                    // 组上挂的 VM（AS 簿记；用例直接摆 ActiveCnt / AsId）
  ULONG       Pad[64];                               // 绑定路径会按进程的叶表索引读掩码，留出余量免得越界
} SCHED_FAKE_PROC;

// 与 group.c 的组分配布局一致（RKG_GX 指向 Storage[i].TilerOom）：每组一份。
typedef struct {
  RKG_GROUP Group;
  RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
  ULONG     TilerOom;
} T501_GROUP_STORAGE;

// 作业外壳：直接用驱动的 RKG_JOB_X（sched_int.h；J 是第一个成员）。以前这里逐项抄一份镜像，字段改了不会编不过。
typedef RKG_JOB_X TEST_JOB_X;

// group.c 的 RKG_GROUP_X 布局（G 在首、Q[] 与 TilerOom 随后）：RkgGroupReleaseDrain 用 RKG_GX 算分配基址。
typedef struct _TEST_GROUP_X {
  RKG_GROUP Group;
  RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
  ULONG     TilerOom;
} TEST_GROUP_X;

// 一场绑定用的组/队列现场：组对象后紧跟队列与 TilerOom（布局与 group.c 的 RKG_GROUP_X 一致，换出扫描会读 TilerOom）。
typedef struct _SCHED_BIND_GROUP {
  RKG_GROUP       Group;
  RKG_QUEUE       Queue[RKG_MAX_CS_PER_CSG];
  ULONG           TilerOom;
  SCHED_FAKE_PROC F;                                 // 预留区全部叶表已链接的进程 + 组的 VM
} SCHED_BIND_GROUP;

// ---- 共用件（骨架 test_kmd_sched.c） ----
PGPU_DEVICE SchedDevAdd(VOID);
VOID EngineReady(PRKG_ENGINE Eng);
VOID PagingHeldThenDone(PGPU_DEVICE Dev, UINT Held, UINT Done);
UINT LastCompletedReport(ULONG *Count);
BOOLEAN HwGateFree(PRKG_ENGINE Eng);
extern ULONG g_HangSlot;
BOOLEAN FinishHangDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value);
BOOLEAN AckCsgDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value);
extern NTSTATUS g_HoldInvSt;
extern ULONG g_HoldInvCalls;
extern HANDLE g_HoldInvCtx;
NTSTATUS APIENTRY FakeInvalidateHwContext(IN_CONST_PDXGKARGCB_INVALIDATEHWCONTEXT Args);
VOID FakeProcInit (SCHED_FAKE_PROC *F, PRKG_ENGINE Eng);
extern BOOLEAN g_CsgStartAckMute;
BOOLEAN AckStartDoorbell (PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value);
VOID MatrixKill (PRKG_ENGINE Eng, RKG_GROUP *G);
ULONG ListEntryCount(PLIST_ENTRY Head);
TEST_JOB_X *TestJobAdd(RKG_QUEUE *Q, ULONG64 Seq, PRKG_FENCE_TRACK Track);
VOID TestJobsFreeLeft(RKG_QUEUE *Q);
LONG MmioFindWriteValue(ULONG64 Pa, ULONG64 Value, ULONG From);
extern UCHAR g_SchedShared[0x20000];
VOID SchedSharedSetup(VOID);
BOOLEAN FwReloadMmioWrite(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value);

// ---- 别的份也用的现场件（test_kmd_sched_reset.c） ----
extern BOOLEAN g_HrWedged;
PGPU_DEVICE HrRigUp(BOOLEAN PulseClears, BOOLEAN PortStuck, ULONG HwState);
VOID HrRigDown(PGPU_DEVICE Dev);
NTSTATUS APIENTRY FakeResvRtpm(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARGCB_RESERVEGPUVIRTUALADDRESSRANGE Args);

// ---- 别的份也用的现场件（test_kmd_sched_csg.c） ----
VOID CsgWaitingGroup (SCHED_BIND_GROUP *S, PRKG_ENGINE Eng, ULONG Handle, ULONG State, RKG_KBO *Ring, RKG_KBO *Iface, RKG_KBO *Syncobjs, UCHAR *RingMem, UCHAR *IfaceMem, RKG_JOB *Pending, UCHAR Prio);
VOID CsgSlotWire (PRKG_ENGINE Eng, ULONG Slot, CSF_CSG_INPUT *In, CSF_CSG_OUTPUT *Out, CSF_CS_INPUT *CsIn, CSF_CS_OUTPUT *CsOut, RKG_GROUP *G);

// ---- 用例（test_kmd_sched_tdr.c，按定义次序；main 的调用次序不变） ----
VOID TestTdrAfterPingTimeout(VOID);
VOID TestTdrMidSubmitHwGate(VOID);
VOID TestTdrManualResetPending(VOID);
VOID TestSlowResetPersistNotUnderCtlLock(VOID);
VOID TestAs0FaultMasksMmuIrq(VOID);
VOID TestTdrThenRemove(VOID);
VOID TestPreemptSuspendTimeout(BOOLEAN LaterFence, BOOLEAN RecentProgress);
VOID TestHwSchSuspendTimeout(BOOLEAN HasHwContext);
VOID TestProgressTimerKill(ULONG Mode);
VOID TestHwSchResetHold(ULONG Mode);
VOID TestHwSchKillHold(ULONG Mode);
VOID TestHwSchKillResetEscalate(VOID);
VOID TestResetAgain(const char *Name, ULONG GapMs, BOOLEAN HwSch);

// ---- 用例（test_kmd_sched_slot.c，按定义次序；main 的调用次序不变） ----
VOID TestWStatSigUnsigned(VOID);
VOID TestSwapIdleKeepGate (VOID);
VOID TestOffSlotBackCounts (VOID);
VOID TestPreemptKeepSlot (VOID);
VOID TestCpuevWorkItemDriverObject(VOID);
VOID TestJobTimeoutTakenEndpoint (VOID);
VOID TestJobTimeoutExtractWithinJob(VOID);
VOID TestJobTimeoutStatusBothSlots(VOID);
VOID TestHwSchZombieInvalidateDone(VOID);
VOID TestFwReloadAndStart(VOID);

// ---- 用例（test_kmd_sched_oom.c，按定义次序；main 的调用次序不变） ----
VOID TestOomIrSuspBoard(VOID);
VOID TestOomHoldRules(VOID);
VOID TestOomBadStats(VOID);
VOID TestOomNotPending(VOID);
VOID TestPfdTilerLog(VOID);
VOID TestPfdD3d12Roles(VOID);
VOID TestPfdPlistSnapLog(VOID);
VOID TestOomBoardAll(VOID);

// ---- 用例（test_kmd_sched_reset.c，按定义次序；main 的调用次序不变） ----
VOID TestHardResetPowerCycle(BOOLEAN PortStuck);
VOID TestTdrSoftResetFailInjection(BOOLEAN Armed);
VOID TestTdrSoftResetFailNotTdr(VOID);
VOID TestSuspAckDrop(ULONG Switch);
VOID TestLeftoverSwitchOff(VOID);
VOID TestLeftoverHardReset(BOOLEAN PulseClears);
VOID TestVopMmuGpuPowerSnapshot(VOID);
VOID TestIrqSinkTable(VOID);
VOID TestIrqSinkIsrOrder(VOID);
VOID TestIrqSinkDpcOrder(VOID);
VOID TestIrqSinkBrokenStop(VOID);
VOID TestGpuRtpmStateMachine(VOID);
VOID TestTdrQuiesceBeforeHwGate(VOID);
VOID TestRtpmEntryWaitSwitch(VOID);

// ---- 用例（test_kmd_sched_term.c，按定义次序；main 的调用次序不变） ----
VOID TestHwSchFaultUnknownQueueHandle(VOID);
VOID TestKillPendingCsgEvent (ULONG Mode);
VOID TestPreResetCsgAckDrop (ULONG Mode);
VOID TestTermAckDrop (ULONG Switch);
VOID TestMatrixAutoTerm (VOID);
VOID TestMatrixSuspDrop (ULONG Value);
VOID TestMatrixTwoSlots (VOID);
VOID TestMatrixPingUnresponsive (VOID);
VOID TestMatrixFirstOnly (VOID);
VOID TestTermCsgSuspended (ULONG Mode);
VOID TestTermCsgSuspendInFlight (VOID);
VOID TestTermAckDropSlotPick (BOOLEAN Auto);
VOID TestTermAckDropArmDelay (VOID);

// ---- 用例（test_kmd_sched_state.c，按定义次序；main 的调用次序不变） ----
VOID TestHwSchPendCulpritHealthy(VOID);
VOID TestHwSchPendCulpritResetPath(VOID);
VOID TestQueueCheckCompletionRetire(VOID);
VOID TestGpuRd64EngineInfo(VOID);
VOID TestWatchdogTimer(VOID);
VOID TestFwPrioReorder(VOID);
VOID TestGroupReleaseDrain(VOID);
VOID TestGroupInFlight(VOID);
VOID TestGroupSuspRequested(VOID);
VOID TestHwSetOnAndArmWait(VOID);
VOID TestHwPoll32AndSuspend(VOID);
VOID TestFwMcuHaltAndDisable(VOID);
VOID TestGroupParamsPopcount (VOID);
VOID TestSubmitFlushIdAndSig (VOID);
VOID TestHwqOwnerGroupDestroy (VOID);
VOID TestGpuRtpmPersistDeferred(VOID);
VOID TestMmuFaultAs0ReasonFirst(VOID);
VOID TestSchedMmuFaultKillsGroup(VOID);
VOID TestSchedMmuFaultPfScanOrder(VOID);
VOID TestPfDumpD3d12Peers(VOID);
VOID TestSchedMmuFaultPushTrace(VOID);
VOID TestPvDestroyTermsGroup(VOID);

// ---- 用例（test_kmd_sched_csg.c，按定义次序；main 的调用次序不变） ----
VOID TestCsgBindProgStart (VOID);
VOID TestCsgSuspendUnbind (VOID);
VOID TestCsgSuspendFatalDefer (VOID);
VOID TestGroupHeldVmClose (VOID);
VOID TestSchedPostResetKillAll (VOID);
VOID TestEngineDefaultsIfacesStamp (VOID);
VOID TestJobTimeoutScale (VOID);
VOID TestBindWatchPublishDpc (VOID);
VOID TestHwqHangFenceRows (VOID);
VOID TestHwqQueueRegistry (VOID);
VOID TestColdStopInSlotNoTermAck (VOID);
VOID TestSchedRotateSliceGate (VOID);
VOID TestSchedFairEndpointYield (VOID);
