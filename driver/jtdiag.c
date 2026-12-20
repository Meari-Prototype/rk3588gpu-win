// jtdiag.c：系统 TDR 到达时的逐队列进展快照（一次性探针，定因后删）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-RCV-DIAG、KMD-RCV-DET
//
// 规则与"哪一片怎么读"写在 jtdiag.h 的文件头。这里只补三件实现上的事：
//  - 取值全部来自已有的簿记（RKG_QUEUE 的 LastProgress / SuspSlept / SuspAckWait / Seqno / Insert / Deadline /
//    JtRenews / JtResRenews / JtProbes / CmdPtr*）与接口页（环的 output.extract、CS 的 Status* 与 CSG 的端点字段），
//    与 submit.c 的 RkgSchedTimeoutDiagLocked／RkgSchedTimeoutKillLogLocked 同一口径、同一批字段，便于两边对账。
//  - 判"卡住"用同一个式子：在槽时间 = Now − LastProgress − SuspSlept，能运行的时间 = 在槽时间 − SuspAckWait
//    （jobtimeout.h 的 RkgJobTimeoutRunnable）。相减不下溢：为 0 或比 Now 还新的时刻都按 0 处理。
//  - submit.c 的 RkgRbOut／RkgJobTimeout100ns 是那个文件的 static，这里照写一份（同一算式），不改 submit.c。
//
// 只读：不写任何字段、不发固件请求、不取锁（调用方持 SchedLock）、不等待。日志行纯 ASCII，一行只放一组字段，
// 留在 log.c 的 GPU_LOG_LINE_MAX（512 字节）之内（超了会被截断在半行处，读起来容易误判）。
#include "rk3588gpu.h"
#include "wddmif.h"     // render.h 与 rk3588gpu_wddm.h 经它进来（与 diagrep.c 同一写法）
#include "jtdiag.h"

static LONG RkgJtDiagRounds;    // 进过复位入口的轮数（前 RKG_JTDIAG_FULL_ROUNDS 轮写全表）
static LONG RkgJtDiagOverCap;   // 超过轮数上限之后又进来的次数（每 64 次写一行）

// 环的取出点。与 submit.c 的 RkgRbOut 同一算式（那份是 static）；调用方保证 Q->Iface 非空。
static volatile CSF_RINGBUF_OUTPUT *
RkgJtDiagRbOut (RKG_QUEUE *Q)
{
  return (volatile CSF_RINGBUF_OUTPUT *)(Q->Iface->Cpu + CSF_RINGBUF_OUTPUT_OFFSET);
}

// 从 At 到 Now 过去了多少 100 ns；At 为 0（没有这个时刻）或比 Now 还新（时钟或记账不一致）时按 0，相减不下溢。
static ULONG64
RkgJtDiagSince (ULONG64 Now, ULONG64 At)
{
  return (At != 0u && Now >= At) ? Now - At : 0u;
}

// 一条链上的项数（只数，不解引用；调用方持 SchedLock，链不会被别的线程改）。
static ULONG
RkgJtDiagCount (PLIST_ENTRY Head)
{
  PLIST_ENTRY E;
  ULONG       N = 0;

  for (E = Head->Flink; E != Head; E = E->Flink) {
    N++;
  }
  return N;
}

// 一条队列的四行：计时与作业超时簿记、门铃与续期、环与 seqno、CS 状态。只在有未完成作业（或在待发链上还有
// 作业）时调。Rows 是本轮已经写出的队列行数（上限 RKG_JTDIAG_QUEUE_ROWS，超出只计数）。
static VOID
RkgJtDiagQueueLocked (PRKG_ENGINE Eng, RKG_GROUP *G, LONG Slot, ULONG Q, ULONG64 Now, ULONG64 Kick, LONG Nth,
                      PCSTR Why, ULONG *Rows)
{
  RKG_QUEUE              *Qe = G->Queues[Q];
  RKG_JOB                *Head;
  volatile CSF_CS_OUTPUT *Cs = NULL;
  ULONG64                 Since, InSlot, Runnable, AckWait, Credited, Age, NextKick;
  ULONG64                 Extract = 0u, Remaining = 0u, DeadlinePast = 0u, DeadlineAhead = 0u;
  ULONG64                 HeadStart = 0u, HeadEnd = 0u, HeadSeqno = 0u;
  ULONG64                 CmdPtr = 0u;
  ULONG                   Reason = 0xFFu, ReqRes = 0, Scoreboards = 0, Wait = 0;
  ULONG                   InFlight, Pending;
  BOOLEAN                 Crossed;

  if (Qe == NULL || Qe->Dead) {
    return;
  }
  InFlight = RkgJtDiagCount(&Qe->InFlight);
  Pending = RkgJtDiagCount(&Qe->Pending);
  if (InFlight == 0 && Pending == 0) {
    return;
  }
  if (*Rows >= RKG_JTDIAG_QUEUE_ROWS) {
    (*Rows)++;                                   // 只计数：汇总行写出超出了几条
    return;
  }
  (*Rows)++;
  Since = RkgJtDiagSince(Now, Qe->LastProgress);
  InSlot = (Since >= Qe->SuspSlept) ? Since - Qe->SuspSlept : 0u;
  AckWait = Qe->SuspAckWait;
  Credited = Qe->SuspCredited;
  Runnable = (InSlot > AckWait) ? InSlot - AckWait : 0u;
  Age = Since / 10000u;
  NextKick = (Eng->StallNextKick > Now) ? (Eng->StallNextKick - Now) / 10000u : 0u;
  Crossed = (BOOLEAN)(Kick != 0u && Since >= Kick);
  if (Qe->Deadline != 0u) {                      // 0 = 没有未完成作业，不参与判超时
    DeadlinePast = (Now >= Qe->Deadline) ? (Now - Qe->Deadline) / 10000u : 0u;
    DeadlineAhead = (Qe->Deadline > Now) ? (Qe->Deadline - Now) / 10000u : 0u;
  }
  if (Qe->Iface != NULL) {
    Extract = RkgJtDiagRbOut(Qe)->Extract;
  }
  if (Slot >= 0) {
    Cs = Eng->Slots[Slot].CsOut[Q];
    if (Cs != NULL) {
      KeMemoryBarrier();
      Reason = (ULONG)(Cs->StatusBlockedReason & CSF_CS_BLOCKED_REASON_MASK);
      ReqRes = (ULONG)Cs->StatusReqResource;
      Scoreboards = (ULONG)Cs->StatusScoreboards;
      Wait = (ULONG)Cs->StatusWait;
      CmdPtr = (ULONG64)Cs->StatusCmdPtr;
    }
  }
  Head = (InFlight != 0) ? CONTAINING_RECORD(Qe->InFlight.Flink, RKG_JOB, Link) : NULL;
  if (Head != NULL) {
    HeadSeqno = (ULONG64)Head->Seqno;
    HeadStart = (ULONG64)Head->RingStart;
    HeadEnd = (ULONG64)Head->RingEnd;
    if (HeadEnd >= Extract) {
      Remaining = HeadEnd - Extract;
    }
  }
  GpuLog('W', "jtdiag: %s #%ld: slot %ld group %u CS %lu: no progress %llu ms, in slot %llu ms = runnable %llu ms + "
         "suspend ack %llu ms (%llu ms credited back), %lu suspends; deadline past %llu ms / ahead %llu ms",
         Why, Nth, Slot, G->Handle, Q, Age, InSlot / 10000u, Runnable / 10000u, AckWait / 10000u, Credited / 10000u,
         Qe->SuspCount, DeadlinePast, DeadlineAhead);
  GpuLog('W', "jtdiag: %s #%ld: slot %ld group %u CS %lu: stall kick %lu ms %s, next engine kick in %llu ms (%ld "
         "kick(s) so far); renewed for a runnable queue %lu, for an endpoint held by another group %lu, probe %lu, "
         "tiler OOM state %lu",
         Why, Nth, Slot, G->Handle, Q, (ULONG)Eng->StallKickMs, Crossed ? "crossed" : "not crossed", NextKick,
         (LONG)Eng->StallKicks, Qe->JtRenews, Qe->JtResRenews, Qe->JtProbes, Qe->OomDropState);
  GpuLog('W', "jtdiag: %s #%ld: slot %ld group %u CS %lu: %lu job(s) in flight seqno %llu..%llu, %lu pending; extract "
         "%llx insert %llx, head seqno %llu ring [%llx, %llx) left %llu bytes",
         Why, Nth, Slot, G->Handle, Q, InFlight, HeadSeqno, (ULONG64)Qe->Seqno, Pending, Extract, (ULONG64)Qe->Insert,
         HeadSeqno, HeadStart, HeadEnd, Remaining);
  GpuLog('W', "jtdiag: %s #%ld: slot %ld group %u CS %lu: CS blocked reason %lu req_resource %08lx scoreboards %08lx "
         "status_wait %08x cmd ptr %llx, moved %lu time(s), stayed %lu time(s), last %llx",
         Why, Nth, Slot, G->Handle, Q, Reason, ReqRes, Scoreboards, Wait, CmdPtr, Qe->CmdPtrMoves, Qe->CmdPtrStays,
         (ULONG64)Qe->CmdPtrLast);
}

// 一个组的两到三行（每条有活的队列再各四行，见 RkgJtDiagQueueLocked），在槽组多一行端点现场。
// Quiet 为 1 时（离槽组）没有未完成作业就整组不写。
static VOID
RkgJtDiagGroupLocked (PRKG_ENGINE Eng, RKG_GROUP *G, LONG Slot, ULONG64 Now, ULONG64 Kick, LONG Nth, PCSTR Why,
                      BOOLEAN Quiet, ULONG *Rows)
{
  volatile CSF_CSG_INPUT  *In = NULL;
  volatile CSF_CSG_OUTPUT *Out = NULL;
  ULONG64                  EpReq = 0u, OldestAge = 0u, Since;
  ULONG                    q, Work = 0, Oldest = 0xFFFFFFFFu;
  BOOLEAN                  Any = FALSE;

  for (q = 0; q < G->QueueCount && q < RKG_MAX_CS_PER_CSG; q++) {
    RKG_QUEUE *Qe = G->Queues[q];

    if (Qe == NULL || Qe->Dead) {
      continue;
    }
    if (!IsListEmpty(&Qe->InFlight) || !IsListEmpty(&Qe->Pending)) {
      Work |= 1u << q;
      Any = TRUE;
    }
    if (!IsListEmpty(&Qe->InFlight)) {
      Since = RkgJtDiagSince(Now, Qe->LastProgress);
      if (Since >= OldestAge) {                    // 同一个年龄取后面的队列号，读法固定
        OldestAge = Since;
        Oldest = q;
      }
    }
  }
  if (Quiet && !Any) {
    return;
  }
  if (Slot >= 0) {
    In = Eng->Slots[Slot].In;
    Out = Eng->Slots[Slot].Out;
    if (In != NULL && Out != NULL) {
      KeMemoryBarrier();
      EpReq = (Eng->Dev->Fw.Glb.Version >= CSF_IFACE_VERSION_64BIT_EP_REQ) ? (ULONG64)In->EndpointReq2
                                                                          : (ULONG64)In->EndpointReq;
    }
  }
  GpuLog('W', "jtdiag: %s #%ld: slot %ld group %u state %lu fw prio %u hw context %u timed out %u, queues with work "
         "%02lx of %lu", Why, Nth, Slot, G->Handle, (ULONG)G->State, (ULONG)G->FwPrio,
         (G->hHwContext != NULL) ? 1u : 0u, (ULONG)(G->Timedout ? 1u : 0u), Work, G->QueueCount);
  GpuLog('W', "jtdiag: %s #%ld: slot %ld group %u: idle %02lx blocked %02lx exec %02lx, oldest queue without progress "
         "CS %lu for %llu ms, on slot %llu ms, status sync %llu ms ago, last renewal %llu ms ago",
         Why, Nth, Slot, G->Handle, G->IdleQueues, G->BlockedQueues, G->ExecQueues, Oldest, OldestAge / 10000u,
         RkgJtDiagSince(Now, G->SlotStart) / 10000u, RkgJtDiagSince(Now, G->StatusSyncAt) / 10000u,
         RkgJtDiagSince(Now, G->JtRenewAt) / 10000u);
  if (Slot >= 0 && In != NULL && Out != NULL) {
    GpuLog('W', "jtdiag: %s #%ld: slot %ld group %u: endpoints requested %08llx, firmware current %08x, firmware "
           "requested %08x, resource dependency %08x, state %08x; suspend in flight %u, sent %llu ms ago",
           Why, Nth, Slot, G->Handle, EpReq, (ULONG)Out->StatusEndpointCurrent, (ULONG)Out->StatusEndpointReq,
           (ULONG)Out->ResourceDep, (ULONG)Out->StatusState, (Eng->Slots[Slot].Susp.SentAt != 0u) ? 1u : 0u,
           RkgJtDiagSince(Now, Eng->Slots[Slot].Susp.SentAt) / 10000u);
  }
  for (q = 0; q < G->QueueCount && q < RKG_MAX_CS_PER_CSG; q++) {
    if ((Work & (1u << q)) != 0u) {
      RkgJtDiagQueueLocked(Eng, G, Slot, q, Now, Kick, Nth, Why, Rows);
    }
  }
}

// 系统 TDR 到达时调（ddi.c 的 RkgDxgkResetEngine，受害组还没有被终止）：把每条在飞队列的进展与位置写进日志。
// 持 SchedLock、PASSIVE、不等待。每轮的上限见 jtdiag.h 的两个常量。
_Use_decl_annotations_
VOID
RkgJtDiagDumpLocked (PRKG_ENGINE Eng, PCSTR Why)
{
  ULONG64     Now, Kick;
  ULONG       s, OnSlot = 0, Live = 0, Rows = 0, Written;
  LONG        Nth, Over;
  PLIST_ENTRY E;

  if (Eng == NULL) {
    return;
  }
  Nth = InterlockedIncrement(&RkgJtDiagRounds);
  if (Nth > (LONG)RKG_JTDIAG_FULL_ROUNDS) {
    Over = InterlockedIncrement(&RkgJtDiagOverCap);
    if ((Over % 64) == 0) {
      GpuLog('W', "jtdiag: %s: queue progress snapshot skipped (round #%ld over the per-boot cap %u), %ld round(s) "
             "skipped so far", Why, Nth, RKG_JTDIAG_FULL_ROUNDS, Over);
    }
    return;
  }
  Now = GpuNow100ns();
  Kick = (ULONG64)Eng->StallKickMs * 10000u;
  for (s = 0; s < Eng->CsgSlotCount && s < RKG_MAX_CSG_SLOTS; s++) {
    if (Eng->Slots[s].Group != NULL) {
      OnSlot++;
    }
  }
  GpuLog('W', "jtdiag: %s #%ld: engine READY %u hwsch %lu faulted %ld (reason %lu), job timeout %lu ms, stall kick "
         "%lu ms with %ld kick(s) so far, next in %llu ms; TDR active %ld stage %lu, fences completed %u submitted %u",
         Why, Nth, (ULONG)(Eng->State == RKGPU_ENGINE_READY), (ULONG)Eng->HwSchActive, (LONG)Eng->Faulted,
         (ULONG)Eng->FaultReason, (ULONG)Eng->JobTimeoutMs, (ULONG)Eng->StallKickMs, (LONG)Eng->StallKicks,
         (Eng->StallNextKick > Now) ? (Eng->StallNextKick - Now) / 10000u : 0u, (LONG)Eng->Tdr.Active,
         (ULONG)Eng->Tdr.Stage, (ULONG)Eng->Dev->LastCompletedFenceId, (ULONG)Eng->Dev->LastSubmittedFenceId);
  GpuLog('W', "jtdiag: %s #%ld: CSG slots %lu used %lu, WDDM groups %ld live %lu on slot; per group and queue: "
         "progress age, in-flight seqno, ring positions, CS blocked reason",
         Why, Nth, (ULONG)Eng->CsgSlotCount, OnSlot, (LONG)Eng->Groups, OnSlot);
  for (s = 0; s < Eng->CsgSlotCount && s < RKG_MAX_CSG_SLOTS; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G != NULL) {
      RkgJtDiagGroupLocked(Eng, G, (LONG)s, Now, Kick, Nth, Why, FALSE, &Rows);
    }
  }
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    Live++;
    if (G->Slot >= 0) {
      continue;                                    // 在槽组上面已经写过
    }
    RkgJtDiagGroupLocked(Eng, G, -1, Now, Kick, Nth, Why, TRUE, &Rows);
  }
  Written = (Rows < RKG_JTDIAG_QUEUE_ROWS) ? Rows : RKG_JTDIAG_QUEUE_ROWS;
  GpuLog('W', "jtdiag: %s #%ld: end of the snapshot: %lu WDDM group(s) live, %lu on slot, %lu queue row(s) written "
         "(cap %u), %lu over the cap", Why, Nth, Live, OnSlot, Written, RKG_JTDIAG_QUEUE_ROWS, Rows - Written);
}
