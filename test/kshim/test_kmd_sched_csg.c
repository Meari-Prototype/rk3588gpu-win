// test_kmd_sched_csg.c：test_kmd_sched 的 CSG 槽用例：槽编程/启动、挂起离槽、致命错误推迟、保留项与整 VM 组终止、
//   复位⑦、引擎缺省值、作业超时折算、未绑槽看护、硬件队列登记、时间片轮转与端点公平让出。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "test_kmd_sched.h"

// ---- CSG 槽编程/启动、挂起离槽、终止后处理与引擎状态（group/hwq/submit/engine 的存活函数） --------------------------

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
VOID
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
VOID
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
VOID TestCsgBindProgStart (VOID)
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
VOID TestCsgSuspendUnbind (VOID)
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

// 3a. 作业超时的抢占探测挂起在途期间出的 CS_FAULT（driver/suspack.h 的"挂起在途期间的 CS 故障"）。开发板实测
//     （DSP-MPO-FLIP:tdr-close，HwSch 1，d3d12probe -hang）：探测 SUSPEND 发出后固件对组 4107 的各 CS 报 CS_FAULT exception
//     0x69（逐出超时），事件轮写行并应答，80651 µs 后 CSG 停到 SUSPEND；改动前挂起判定看不到已应答的故障，判 "probe passed"。
//     第一段：同一次序走真实的事件轮与挂起推进——不判通过（JtProbes 不变），组按挂起带故障收掉（TERMINATED、离槽、待作废
//     标记），原因行写 "fault during probe suspend" 与 CS 位图，放锁之后恰好报一次 GPU_ENGINE_TIMEOUT，原因是
//     suspended with a pending CS fault，不是挂起超时。第二段（回归）：挂起期间没有故障的探测照旧判通过。
//     CS 只摆一条（开发板是 6 条），CSG 的请求字与确认字是设想值。由 TestCsgSuspendFatalDefer 末尾调用。
static VOID
TestCsgSuspendProbeFault (VOID)
{
  static SCHED_BIND_GROUP F, P;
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
  const DXGKARGCB_NOTIFY_INTERRUPT_DATA *T;
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  TEST_JOB_X *X;
  ULONG       Log;
  LONG        Suspends0;

  KmdCaseBegin("sched-csg-suspend-probe-fault");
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
  Eng->HwSchActive = 1;

  // 第一段：槽 0 上组 4107（带硬件上下文）一条未完成作业；探测 SUSPEND 已发出、固件还没确认，CS 0 的 REQ 上挂着 CS_FAULT。
  CsgWaitingGroup(&F, Eng, 4107u, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);
  X = TestJobAdd(&F.Queue[0], 1, NULL);
  KCHECK(X != NULL, "the probed group has one in-flight job");
  F.Group.Slot = 0;
  F.Group.SlotStart = GpuNow100ns() - 1000u;
  F.Group.hHwContext = (HANDLE)(ULONG_PTR)0x4107u;
  InsertTailList(&Eng->WddmGroups, &F.Group.WddmLink);
  CsgSlotWire(Eng, 0, &CsgIn, &CsgOut, &CsIn, &CsOut, &F.Group);
  CsgIn.Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
  CsgOut.Ack = 0x30000000u | CSF_CSG_STATE_START;   // SUSPEND 还没确认
  CsgOut.CsIrqReq = 1u;                             // 固件在 CS 0 上置了事件
  CsIn.Req = CSF_CS_STATE_START | CSF_CS_FAULT;
  CsOut.Ack = CSF_CS_STATE_START;
  CsOut.Fault = 0x69u;                               // exception 0x69 CSF_RES_EVICTION_TIMEOUT
  CsOut.FaultInfo = 0x100u;
  Eng->Slots[0].Susp.Origin = RKG_SUSP_PROBE;
  Eng->Slots[0].Susp.SentAt = GpuNow100ns() - 806510u;   // 发出 80651 µs 之前
  Suspends0 = (LONG)Eng->WStat.Suspends;
  Log = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgSchedProcessEventsLocked(Eng);                  // 事件轮：写 CS_FAULT 行并应答
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK((CsIn.Req & CSF_CS_FAULT) == (CsOut.Ack & CSF_CS_FAULT) && F.Group.State == RKG_GROUP_ACTIVE &&
         F.Group.Slot == 0 && KmdLogFind(Log, "CS_FAULT group 4107 CSG 0 CS 0: exception 0x69") != NULL,
    "the event round logs and acknowledges the CS_FAULT while the probe SUSPEND is in flight, the group stays on its slot: "
    "req %08lx ack %08lx, state %lu, slot %ld", CsIn.Req, CsOut.Ack, F.Group.State, F.Group.Slot);
  CsgOut.Ack = CsgIn.Req;                            // 固件随后确认 SUSPEND（事件位已清）
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(F.Queue[0].JtProbes == 0u && KmdLogFind(Log, "job timeout probe passed") == NULL &&
         (LONG)Eng->WStat.Suspends == Suspends0,
    "a fault acknowledged during the probe suspend: the probe does not pass: probes %lu (want 0), suspends %ld (want %ld)",
    (ULONG)F.Queue[0].JtProbes, (LONG)Eng->WStat.Suspends, Suspends0);
  KCHECK(F.Group.State == RKG_GROUP_TERMINATED && F.Group.Slot < 0 && Eng->Slots[0].Group == NULL &&
         Eng->Slots[0].Susp.Origin == 0u && F.Group.PendInvalidate != 0 && Eng->Faulted == 0 &&
         KmdLogFind(Log, "with a fault during probe suspend (the job timeout probe does not pass): CS_FAULT on CS mask "
                         "01 while the SUSPEND was in flight (acknowledged by the event round before the check") != NULL &&
         KmdLogFind(Log, "cause suspended with a pending CS fault, report GPU_ENGINE_TIMEOUT") != NULL,
    "the group is killed as suspended with a pending CS fault: state %lu (want %lu), slot %ld, origin %02lx, pending "
    "invalidate %u, faulted %ld", F.Group.State, RKG_GROUP_TERMINATED, F.Group.Slot, Eng->Slots[0].Susp.Origin,
    (ULONG)F.Group.PendInvalidate, Eng->Faulted);
  RkgSchedTimeoutReportFlush(Eng);                   // 调度线程放锁之后补报
  RkgSchedTimeoutReportFlush(Eng);
  T = KmdNotifyAt(0);
  KCHECK(KmdNotifyCount() == 1 && T != NULL && T->InterruptType == DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT &&
         KmdLogFind(Log, "GPU_ENGINE_TIMEOUT (node 0 engine 0): group killed by the driver (suspended with a pending CS "
                         "fault)") != NULL,
    "one GPU_ENGINE_TIMEOUT after the lock is released, cause suspended with a pending CS fault: notifications %lu, type %d",
    KmdNotifyCount(), (T != NULL) ? (int)T->InterruptType : -1);
  RemoveEntryList(&F.Group.WddmLink);
  TestJobsFreeLeft(&F.Queue[0]);

  // 第二段（回归）：同一个槽上的组 4108，探测挂起期间没有任何 CS 故障，确认后照旧判通过、不杀组。
  Eng->Slots[0].Group = NULL;
  Eng->CsgSlotsUsed = 0;
  RtlZeroMemory(&Eng->Slots[0].Susp, sizeof Eng->Slots[0].Susp);
  CsgWaitingGroup(&P, Eng, 4108u, RKG_GROUP_ACTIVE, &Ring, &Iface, &Syncobjs, RingMem, IfaceMem, &Pending, 8u);
  RemoveEntryList(&Pending.Link);
  X = TestJobAdd(&P.Queue[0], 1, NULL);
  KCHECK(X != NULL, "the regression group has one in-flight job");
  P.Group.Slot = 0;
  P.Group.SlotStart = GpuNow100ns() - 1000u;
  P.Group.hHwContext = (HANDLE)(ULONG_PTR)0x4108u;
  InsertTailList(&Eng->WddmGroups, &P.Group.WddmLink);
  CsgSlotWire(Eng, 0, &CsgIn, &CsgOut, &CsIn, &CsOut, &P.Group);
  Eng->CsgSlotsUsed = 1;
  CsIn.Req = CSF_CS_STATE_START;
  CsgIn.Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
  CsgOut.Ack = CsgIn.Req;
  Eng->Slots[0].Susp.Origin = RKG_SUSP_PROBE;
  Eng->Slots[0].Susp.SentAt = GpuNow100ns() - 8020000u;  // 802 ms（开发板上深递归光追的最长挂起确认）
  Log = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(P.Queue[0].JtProbes == 1u && P.Group.State == RKG_GROUP_SUSPENDED && P.Group.Slot < 0 &&
         P.Group.PendInvalidate == 0 && KmdLogFind(Log, "job timeout probe passed: group 4108 left CSG 0") != NULL &&
         KmdLogFind(Log, "fault during") == NULL && KmdNotifyCount() == 1,
    "regression: a probe suspend without any CS fault still passes: probes %lu (want 1), state %lu (want %lu), slot %ld, "
    "pending invalidate %u, notifications %lu (want 1, the earlier report)", (ULONG)P.Queue[0].JtProbes, P.Group.State,
    RKG_GROUP_SUSPENDED, P.Group.Slot, (ULONG)P.Group.PendInvalidate, KmdNotifyCount());
  RemoveEntryList(&P.Group.WddmLink);
  TestJobsFreeLeft(&P.Queue[0]);

  Eng->Slots[0].Group = NULL;
  Eng->Slots[0].In = NULL;
  Eng->Slots[0].Out = NULL;
  Eng->Slots[0].CsIn[0] = NULL;
  Eng->Slots[0].CsOut[0] = NULL;
  Eng->CsgSlotsUsed = 0;
  Eng->HwSchActive = 0;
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
//    到期后调度线程按原路径处理并把组收掉。RkgSchedDeferFatalArm 的原型在 render.h。
VOID TestCsgSuspendFatalDefer (VOID)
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
  TestCsgSuspendProbeFault();                          // 3a：探测挂起在途期间已被应答的 CS_FAULT（同一组挂起收尾，接着跑）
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
VOID TestGroupHeldVmClose (VOID)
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
    RkgLockAcquire(&Eng->SchedLock);
    RkgGroupNoteMidHeldLocked(Eng, &Mid.Group);
    RkgLockRelease(&Eng->SchedLock);
    KCHECK(Mid.Group.MidHeld != FALSE && Eng->WStat.MidSuspends == MidBefore + 1,
      "a held packet frozen off slot is counted once as mid_suspend: MidHeld %u, mid_suspends %ld (want %ld)",
      (ULONG)Mid.Group.MidHeld, Eng->WStat.MidSuspends, MidBefore + 1);
    Mid.Group.Slot = 0;
    RkgLockAcquire(&Eng->SchedLock);
    RkgGroupNoteMidHeldLocked(Eng, &Mid.Group);
    RkgLockRelease(&Eng->SchedLock);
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
VOID TestSchedPostResetKillAll (VOID)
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
VOID TestEngineDefaultsIfacesStamp (VOID)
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
VOID TestJobTimeoutScale (VOID)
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
  RkgLockAcquire(&Eng->SchedLock);
  St = RkgQueueCheckCompletionLocked(Eng, &J.Queue[0]);
  RkgLockRelease(&Eng->SchedLock);
  KCHECK(St != FALSE && ListEntryCount(&J.Queue[0].InFlight) == 1u,
    "one completed job leaves one in flight: progressed %u, in flight %lu", (UINT)St,
    ListEntryCount(&J.Queue[0].InFlight));
  KCHECK(J.Queue[0].Deadline == T0 + Tmo && J.Queue[0].LastProgress == T0,
    "a completion renews the deadline by JobTimeoutMs in 100 ns units: deadline %llu (want %llu), last progress %llu "
    "(want %llu), Tmo %llu", (unsigned long long)J.Queue[0].Deadline, (unsigned long long)(T0 + Tmo),
    (unsigned long long)J.Queue[0].LastProgress, (unsigned long long)T0, (unsigned long long)Tmo);
  *(volatile ULONG64 *)(g_CsgSyncMem + 0u) = 2ull;
  RkgLockAcquire(&Eng->SchedLock);
  St = RkgQueueCheckCompletionLocked(Eng, &J.Queue[0]);
  RkgLockRelease(&Eng->SchedLock);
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
VOID TestBindWatchPublishDpc (VOID)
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
VOID TestHwqHangFenceRows (VOID)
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
VOID TestHwqQueueRegistry (VOID)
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
VOID TestColdStopInSlotNoTermAck (VOID)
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

VOID TestSchedRotateSliceGate (VOID)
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

VOID TestSchedFairEndpointYield (VOID)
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
