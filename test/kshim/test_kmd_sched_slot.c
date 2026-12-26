// test_kmd_sched_slot.c：test_kmd_sched 的槽与作业超时用例：汇总行签名、空闲换出的宽限门与回槽读数、CPU 事件工作项
//   （第 6～7 节），被抢走端点、作业内 Extract、双槽状态刷新、僵尸组作废与固件重载启动。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "test_kmd_sched.h"

// ---- 6. 汇总行的变化签名按无符号累加 ------------------------------------------------------------------------------------
// 调度线程每轮按整份计数与两个节点 fence 算一份变化签名，变了才打汇总行。签名按无符号 64 位、模 2^64 乘加，每个计数按
// 32 位原样零扩展：计数再大也只是回绕，不会走进有符号溢出的未定义行为。下面的期望值用与实现同一算法的脚本算出（无符号、
// 模 2^64），不手推。A1 的两个栅栏是开发板实测的停设备汇总行取值（`fence submitted 87655 completed 87655`，
// docs/d3d-umd/gallium/device-lost/troubleshooting.md 第 174 行）；A2～A5 是设想值，取有符号溢出与符号位的边界。
VOID TestWStatSigUnsigned(VOID)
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
VOID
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
  RkgLockInit(&Eng->SchedLock);                      // 挑换出对象的约定：调用方持 SchedLock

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
  RkgLockAcquire(&Eng->SchedLock);
  Pick = RkgSchedPickSuspendLocked(Eng, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Pick == &S[1].G && Eng->WStat.IdleKeeps == 1,
    "a group back on its slot 200 us ago is not swapped out: picked group %u (want 4101), idle_keep %ld",
    (Pick != NULL) ? Pick->Handle : 0u, Eng->WStat.IdleKeeps);

  // 反过来：把两个的现场对调 → 挑 0 号。
  S[0].Q[0].LastProgress = Now - 100000ull;
  S[0].G.SlotStart = Now - 100000ull;
  S[1].Q[0].LastProgress = Now - 300000ull;
  S[1].G.SlotStart = Now - 2000ull;
  RkgLockAcquire(&Eng->SchedLock);
  Pick = RkgSchedPickSuspendLocked(Eng, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Pick == &S[0].G && Eng->WStat.IdleKeeps == 2,
    "the other way round: picked group %u (want 4100), idle_keep %ld", (Pick != NULL) ? Pick->Handle : 0u,
    Eng->WStat.IdleKeeps);

  // 两个都刚回到槽：没有安静够的候选 → 放行全部（照旧规则），不饿死等槽组；这一趟不再计 idle_keep。
  S[0].G.SlotStart = Now - 2000ull;
  S[0].Q[0].LastProgress = Now - 300000ull;
  S[1].G.SlotStart = Now - 2000ull;
  S[1].Q[0].LastProgress = Now - 100000ull;
  RkgLockAcquire(&Eng->SchedLock);
  Pick = RkgSchedPickSuspendLocked(Eng, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Pick != NULL && Eng->WStat.IdleKeeps == 2,
    "no quiet candidate at all: the old rule still picks one (group %u), idle_keep stays %ld",
    (Pick != NULL) ? Pick->Handle : 0u, Eng->WStat.IdleKeeps);

  // 只剩一个候选（0 号换出后不在槽）：它刚空闲也照换，IdleKeeps 不再加。
  Eng->Slots[0].Group = NULL;
  S[1].G.SlotStart = Now - 2000ull;
  S[1].Q[0].LastProgress = Now - 300000ull;
  RkgLockAcquire(&Eng->SchedLock);
  Pick = RkgSchedPickSuspendLocked(Eng, FALSE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Pick == &S[1].G && Eng->WStat.IdleKeeps == 2,
    "the single candidate that just went idle is still swapped out: group %u, idle_keep %ld",
    (Pick != NULL) ? Pick->Handle : 0u, Eng->WStat.IdleKeeps);

  // 轮转一路（Busy = TRUE）：修掉 Idle = !Busy 把候选恒挡在外面的缺陷之后，同一扫描按连续在槽最久（SlotStart 最小）选；
  // 这里两个在槽组同档（LOW）、都满一个 50 ms 时间片，槽 0 在槽 300 ms、槽 1 在槽 100 ms → 选槽 0。
  Eng->Slots[0].Group = &S[0].G;
  Eng->TimeSliceMs = 50;
  S[0].G.SlotStart = Now - 3000000ull;
  S[1].G.SlotStart = Now - 1000000ull;
  RkgLockAcquire(&Eng->SchedLock);
  Pick = RkgSchedPickSuspendLocked(Eng, TRUE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Pick == &S[0].G,
    "the rotation scan (Busy = TRUE) picks the same-tier in-slot group that has been on its slot longest: picked %u (want 4100)",
    (Pick != NULL) ? Pick->Handle : 0u);
  S[0].G.SlotStart = Now - 1000000ull;
  S[1].G.SlotStart = Now - 3000000ull;
  RkgLockAcquire(&Eng->SchedLock);
  Pick = RkgSchedPickSuspendLocked(Eng, TRUE, RKGPU_PANTHOR_GROUP_PRIORITY_HIGH);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(Pick == &S[1].G,
    "the other way round on the rotation scan: picked %u (want 4101)", (Pick != NULL) ? Pick->Handle : 0u);

  KmdCaseEnd();
}

// B：提交落在不在槽的组上 → 等绑槽 → 回槽。核 offslot / back / us / max、bound 行的 waited，以及两行计数的长度。
VOID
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
VOID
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

VOID TestCpuevWorkItemDriverObject(VOID)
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

// ---- 高优先级后到短组抢走占核长组的 status_ep_cur -------------------------------------------------------------------
// 后到的高优先级短组抢走低优先级占核长组的 status_ep_cur 时，占核长组呈 EpCurrent == 0，但它的 CS 呈
// BlockedReason == RESOURCE (5) 且 StatusScoreboards != 0。它仍在执行/持端点（RkgJobTimeoutCsExecuting）：
//  - 长组自己到期：执行位非 0 → 抢占探测（RKG_JT_EXP_PROBE 写 SUSPEND 请求，不确认即 PL-ESC 升级终止）；
//  - 等资源的短组到期：RkgSchedTimeoutEndpointOwnerLocked 把长组认作端点拥有者（EpOtherHeld = 1）→ 资源续期
//    （RKG_JT_EXP_RENEW_RES，PL-YIELD 的 renewres），不连坐双杀。
// 这里直接调 jobtimeout.h 的纯判定与 submit.c 的主机导出版 RkgHostSchedTimeoutExpiry / RkgHostSchedEndpointOwner
// （原型在 render.h 的 GPUWIN_HOST_KSHIM 段）。

typedef struct _JT_ENDPOINT_SLOT {
  RKG_GROUP       G;
  RKG_QUEUE       Q[2];
  RKG_JOB         J;
  CSF_CS_INPUT    CsIn[2];
  CSF_CS_OUTPUT   CsOut[2];
  SCHED_FAKE_PROC F;
} JT_ENDPOINT_SLOT;

VOID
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

VOID TestJobTimeoutExtractWithinJob(VOID)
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

VOID TestJobTimeoutStatusBothSlots(VOID)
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

VOID TestHwSchZombieInvalidateDone(VOID)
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
VOID TestFwReloadAndStart(VOID)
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
