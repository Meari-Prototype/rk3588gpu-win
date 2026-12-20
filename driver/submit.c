// submit.c：WDDM 普通提交（RkgWddmSubmit 校验私有数据后建作业与退役表项、推入）、作业对象、每队列待发 FIFO、环信用、写环与门铃寄存器、完成判定、作业超时、调度线程主循环。作业的完成只经退役表与进度栅栏报给系统，驱动内没有作业 fence 与 syncobj。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-RING-PUSH、KMD-SCH-FENCE-RET、KMD-SCH-FENCE-PF、KMD-SCH-PRMT
// 作业超时缺省 5 s（JobTimeoutMs），等在 SYNC_WAIT 上的队列不续期。
// 来源：下列函数的流程、检查顺序与返返回值按原样写 Linux panthor（drivers/gpu/drm/panthor，SPDX GPL-2.0 or MIT，按 MIT 使用）：
//   * panthor_sched.c（Copyright 2023 Collabora ltd.）：queue_run_job（写环、
//     input.extract = output.extract、insert、写队列门铃寄存器；空流 = "等本队列此前全部完成"）、queue_check_job_completion、
//     group_sync_upd_work、queue_timeout_work / queue_timedout_job（到期先查完成，再发 CSG_STATUS_UPDATE 看
//     status_blocked_reason，是 SYNC_WAIT 就续期；panthor 在此续期，本驱动不续期，见上）、cs_slot_process_fault_event_locked 的作业标错、
//     group_term_post_processing 的作业带错完成。
//   * 指令序列、环写入、环空间在 jobseq.c（同样照 panthor_sched.c）。
// drm_sched 的替代：每队列一个待发 FIFO（Queue->Pending）。WDDM 提交入口与调度线程都从这里推入：
// FIFO 头的环剩 ≥ 128 B 才写环；完成由退役表按 SubmissionFenceId 上报。作业之间的依赖由系统在提交之前解决
// （VidSch 的同步对象与监视栅栏），驱动不再等依赖。
// 空流（stream_size = 0）：不写环；推入时以本队列当前 seqno 作标记放进未完成表，完成扫描到 GPU seqno ≥ 它时算完成，
// 与 panthor"done_fence = last_fence"同义。
//
// 锁：提交路径 HwGate 共享(L2) → SchedLock(L5)。
// 调度线程：持 SchedLock 前一定先持 HwGate 共享（停止/复位持独占时拿 SchedLock 不会与它互等）；页错误、tiler OOM、组释放链、
// 都在不持锁时做。
// 主循环直接调用 reset.c 的 RkgResetRun / RkgWatchdogRun。
// 锁操作经 RkgLockAcquire / RkgLockRelease（RKG_LOCK = KMUTEX）。
// 提交与退役：RkgWddmSubmit 建带 SubmissionFenceId 的作业与退役表项；节点 0 的 fence 退役表（RkgTrack*、
//   RkgRetireAdvance / RkgRetireCompleteNow / RkgRetireTdrRestart）在 RetireLock 下只报连续完成的最大 fence；
//   抢占（RkgSchedPreemptTake）切下没完成的包，先报完成再报 DMA_PREEMPTED；页错误由 RkgSchedReportFaults 在锁外上报；
//   另有引擎进展判定（RkgSchedEngineResponsive）与新路径计数汇总（RkgWStatLog）。RkgJobRetire / RkgJobFree 放退役表项，
//   RkgQueuePushLocked 记 Started 与 WDDM 作业日志；主循环依次做抢占、绑槽、推入、推进退役表、页错误上报、绑槽等待时 10 ms 轮询与 persist 点汇总。
// 抢占：RkgSchedPreemptTake 切下退役表里没完成的项扣起来（作业原地不动），对仍在槽上执行被切下包的组发 SUSPEND，它们离槽后
//   报 DMA_PREEMPTED；VidSch 带 Resubmission 重提交时 RkgWddmReclaim / RkgRetirePagingResubmit 按原序认领（不建新作业、不重写环、
//   已执行的不再执行）；推入跳过保留的作业。
// 系统上下文队列的栅栏写地址二选一（提交给的 → 驱动映射；建队列给的是只读映射）；建队列时映射没建成（FencePending）的
//   提交放行，完成路径在 PASSIVE、持 SysRunLock 时经 RkgPagingFenceMap 补建（走分页进程页表），作废的提交在 drain 时补写地址。
// 整卡 TDR 的清理期（ResetFromTimeout 返回到 RestartFromTimeout）里照样执行无组队列（系统 / GDI 上下文）上的提交：系统
//   在两个复位 DDI 之间等这些栅栏推进（PurgeSegments → QueueSystemCommandAndWait → WaitForFence），不推进就不调重启阶段。
//   清理期不写环、不写门铃寄存器、不绑槽。
#include "wddmif.h"    // render.h + RKG_SUB_PRIV（rk3588gpu_wddm.h）+ 原型
#include "jobseq.h"
#include "jobtimeout.h" // 作业超时的纯判定：截止时间、挂起在途的加回
#include "suspack.h"   // 槽上有没有挂起在等确认（RkgSuspInFlight，诊断行用）
#include "preemptplan.h" // 抢占的应答时机（RkgPreemptSuspendWanted / RkgPreemptAnswerReady）
#include "pfplan.h"    // 页错误记到哪里、何时上报、报哪个号（RkgPfPlan）
#include "pwrsave.h"   // RkgPsSubmitRoute——已挂起时提交只入队、不就地推入
#include "etw.h"      // 抢占各步的事件
#include "hwq.h"      // 硬件队列的待发表、进度栅栏的纯判定与 RKG_HWQ（提交从 SubmitCommandToHwQueue 来）
#include "hwq_calc.h" // 暂扣进度栅栏的来源（RKG_HWQ_HOLD_SRC_*）
#include "pfscene.h"  // CS 致命错误转储里 MOVE48 目标的提取（RkgPfsMov48Targets）

/* hwq.h 镜像的引擎状态编号必须与 uapi 头一致（纯函数在主机单测里也用它） */
C_ASSERT(RKG_HWQ_SYSRUN_ENGINE_OFF == RKGPU_ENGINE_OFF);
C_ASSERT(RKG_HWQ_SYSRUN_ENGINE_READY == RKGPU_ENGINE_READY);
C_ASSERT(RKG_HWQ_SYSRUN_ENGINE_SUSPENDED == RKGPU_ENGINE_SUSPENDED);
// 纯判定里的归属编号必须与 render.h 的 RKG_JOB.Owner 一致
C_ASSERT(RKG_HWQ_JOB_NONE == 0u && RKG_HWQ_JOB_QUEUE == 1u && RKG_HWQ_JOB_HWQ == 2u && RKG_HWQ_JOB_BATCH == 3u);
C_ASSERT((UCHAR)RKG_HWQ_JOB_NONE == RKG_JOB_OWNER_NONE && (UCHAR)RKG_HWQ_JOB_QUEUE == RKG_JOB_OWNER_QUEUE &&
         (UCHAR)RKG_HWQ_JOB_HWQ == RKG_JOB_OWNER_HWQ && (UCHAR)RKG_HWQ_JOB_BATCH == RKG_JOB_OWNER_BATCH);

// 作业的私有外壳：render.h 的 RKG_JOB 在最前面
// 硬件队列提交的作业（HwProgressCpuVa 非空）不进退役表，完成或作废时按队列顺序推进度栅栏。
// hRtHwQueue：页错误上报要系统给的运行时队列句柄（HwQueuePageFaulted.FaultedHwQueue）。
typedef struct _RKG_JOB_X {
  RKG_JOB   J;
  NTSTATUS  Error;          // SchedLock：CS_FAULT 给覆盖 extract 的作业标的错（panthor dma_fence_set_error(-EINVAL)）
  PVOID     HwProgressCpuVa;   // 进度栅栏的内核 CPU 映射（SubmitCommandToHwQueue 入参；NULL = 普通上下文提交）
  ULONG64   HwProgressValue;   // 这条提交完成时要达到的进度值（HwQueueProgressFenceId）
  HANDLE    hRtHwQueue;        // 硬件队列的运行时句柄（建队列时的 hHwQueue 入参；只用于页错误上报与日志）
  ULONG     HwqRingHeld;       // 1 = 这一笔因环空间不足留在待发链上，排队行已写过（每个作业只写一次）
  ULONG     HwqHeldCounted;    // 1 = 收下时给 J->Queue->HwqHeld 加过一，释放时减回
  ULONG     HwqRetired;        // 1 = 经回收路径（RkgJobRetire）释放：进度栅栏已写
  // ---- 系统上下文队列的提交（没有任务组，提交由 CPU 执行分页命令表） ----
  ULONG     SysQueue;          // 1 = 这条作业属于系统上下文队列：调度线程执行分页表，而不进待发链写环
  ULONG     SysPaging;         // 1 = SysPrivCopy 是分页命令表（系统上下文的队列）：释放时结束它锁住的页表页
  PVOID     SysPrivCopy;       // 私有命令表的非分页副本（只有 DISPATCH 提交才拷；执行完随作业释放）
  ULONG     SysPrivBytes;      // 副本长度
  ULONG     SysDmaBytes;       // DmaBufferSize（记录条数 = 它 / 8，与分页包同一条规则）
  ULONG64   SysStagedT0;       // 暂存时刻（GpuNowUs()）。复位窗口的丢弃判定按它与 Eng->Tdr.T0 比先后
} RKG_JOB_X;

// 硬件队列提交的限频计数（只用于日志；每种原因第一次写全，之后每 64 次一行）。原因各占一个计数器：
// 一个计数器盖几种原因时，另一种原因第一次出现就被当成"之后"，那一次拒绝没有原因行。
static LONG RkgHwqRejSubPriv;                               // 私有数据不可读
static LONG RkgHwqRejSubArgs[RKG_HWQ_SUB_R_COUNT];          // 入参不合格，按 Plan.Reason 分槽（槽 0 不用）
static LONG RkgHwqRejSubGroup;                              // 队列没有组
static LONG RkgHwqRejSubMem;                                // 非分页内存不足
static LONG RkgHwqCancelStaged; // 组不能收活或队列号已拆，当场作废的提交
static LONG RkgHwqCancelWaitCtx; // 其中组带"待作废"标记（作业超时杀组、等系统作废硬件上下文）的作废
static LONG RkgSchedJobTimeoutReport;   // 本轮杀组要补报 GPU_ENGINE_TIMEOUT（杀组函数持 SchedLock 置，放锁后消费）
static LONG RkgSchedKillReportCause;    // 待补报的第一个杀组原因（RKG_KILL_CAUSE + 1；0 = 没有），只进补报行
static LONG RkgSchedJobTimeoutNoCtx;    // 硬件调度下被杀的组没有硬件上下文（不可作废）的次数
static LONG RkgSchedKillNoTrack;        // 软件调度下被杀的组没有带退役项的作业、改记给下一次提交的次数
static LONG RkgHwqSubmits;      // 收下的硬件队列提交
static LONG RkgHwqPresentSubmits; // 其中带内核写的呈现记录（RKG_SUB_F_PRESENT_BLT）的提交
static LONG RkgHwqPushes;       // 写进环的硬件队列作业
static LONG RkgHwqRingHolds;    // 硬件队列的作业因环空间不足留在待发链上的次数（每个作业至多计一次）
static LONG RkgSchedRingHolds;  // 软件调度的作业因环空间不足留在待发链上的次数（每个作业至多计一次）
static LONG RkgRingLimitNotes;  // 写环后环已到上限（再写一个作业就会出错）的次数，两种作业合计
static LONG RkgHwqRingBad[RKG_HWQ_RING_BAD_ALIGN + 1u];  // 环空间判定的输入不合格，按 RkgHwqRingPlan 的结果分槽
static LONG RkgHwqTimeoutUnreported[RKGPU_RESET_MCU_FAULT + 1u]; // HwSch 下引擎因原因 2..6 判死、没报 GPU_ENGINE_TIMEOUT 的次数

FORCEINLINE volatile CSF_RINGBUF_OUTPUT *
RkgRbOut (RKG_QUEUE *Q)
{
  return (volatile CSF_RINGBUF_OUTPUT *)(Q->Iface->Cpu + CSF_RINGBUF_OUTPUT_OFFSET);
}

FORCEINLINE volatile CSF_RINGBUF_INPUT *
RkgRbIn (RKG_QUEUE *Q)
{
  return (volatile CSF_RINGBUF_INPUT *)Q->Iface->Cpu;
}

FORCEINLINE ULONG64
RkgJobTimeout100ns (PRKG_ENGINE Eng)
{
  return (ULONG64)Eng->JobTimeoutMs * 10000u;
}

static LONG RkgHwqFaultNoSource;   // 硬件调度下页错误没有可归属对象、这一条报不出去的次数（只进日志）


// 进展点（extract 前进、完成、推入）。进展把超时时钟重置：LastProgress 移到进展时刻，在槽等待的累计
// SuspSlept / SuspCount 清零。离槽中的进展也可达——抢占的忙挂起在组置 SUSPENDED 之后还按队列收一次完成，收到的
// 完成同样算进展：此时离槽记账从进展时刻重新起算，剩余超时刷新为整份，回槽后从整份超时重新起算。于是每段离槽
// 区间都整体落在 LastProgress 之后，杀组原因行的 waited（期间减 SuspSlept）只含在槽时间、不会下溢。
static VOID
RkgQueueNoteProgress (RKG_QUEUE *Q, ULONG64 Now, ULONG64 Timeout)
{
  Q->LastProgress = Now;
  Q->SuspSlept = 0;
  Q->SuspCount = 0;
  Q->SuspAckWait = 0;                                // 挂起请求在途时长的簿记同样从进展时刻重新起算
  Q->SuspCredited = 0;
  Q->CmdPtrLast = 0;
  Q->CmdPtrMoves = 0;
  Q->CmdPtrStays = 0;
  Q->JtRenews = 0;                                   // 硬件调度下到期没判死的次数同样从进展时刻重新起算
  Q->JtResRenews = 0;
  Q->JtProbes = 0;
  if (Q->SuspSince != 0) {                           // 离槽中的进展：记账从进展时刻重新起算，剩余刷新为整份
    Q->SuspSince = Now;
    Q->SuspRemain = Timeout;
  }
}

// ---- 作业对象 -------------------------------------------------------------------------------------------------------

// ---- 退役表项（RKG_FENCE_TRACK，render.h） ----

static PRKG_FENCE_TRACK
RkgTrackAlloc (UINT FenceId, LONG Jobs, BOOLEAN Paging)
{
  PRKG_FENCE_TRACK T = (PRKG_FENCE_TRACK)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*T), RKG_POOL_TAG);   // 已清零

  if (T != NULL) {
    T->Ref = 1 + Jobs;                               // 表 1 + 每个作业 1
    T->Remaining = Jobs;
    T->FenceId = FenceId;
    T->Paging = Paging;
    InitializeListHead(&T->Link);
  }
  return T;
}

static VOID
RkgTrackPut (PRKG_FENCE_TRACK T)
{
  if (InterlockedDecrement(&T->Ref) == 0) {
    ExFreePoolWithTag(T, RKG_POOL_TAG);
  }
}

// 给退役项记故障（RKG_TRACK_FAULT_*）：这一项到达表头时先报 DMA_PAGE_FAULTED 再按序报完成（RkgRetireAdvanceLocked）。
// 只记第一次（多队列提交的多个作业同属一项；冷丢失与页错误同时落在一项上时只报先记的那一种）。在 RetireLock 下写，
// 读者（RkgRetireAdvanceLocked）在同一把锁下取载荷，看不到写了一半的值。≤ DISPATCH，调用者不得持 RetireLock。
static VOID
RkgTrackSetFault (PRKG_ENGINE Eng, PRKG_FENCE_TRACK T, LONG Kind, HANDLE Process, ULONG64 Va, ULONG Flags, ULONG Level)
{
  KIRQL Irql;

  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  if (T->Fault == RKG_TRACK_FAULT_NONE) {
    T->Fault = Kind;
    T->Process = Process;
    T->FaultVa = Va;
    T->FaultFlags = Flags;
    T->FaultLevel = Level;
  }
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
}

// 冷丢失：组在可恢复冷路径里被终止时打上（旧组丢掉的作业与之后的提交）。进程句柄的取法与 vm.c 填页错误现场相同。
static VOID
RkgTrackColdLost (PRKG_ENGINE Eng, PRKG_FENCE_TRACK T, RKG_GROUP *G)
{
  HANDLE Process = (G != NULL && G->Vm != NULL && G->Vm->Process != NULL) ? G->Vm->Process->hDxgkProcess : NULL;

  RkgTrackSetFault(Eng, T, RKG_TRACK_FAULT_COLD, Process, 0, 0, 0);
}

// 软件调度下组被驱动杀掉（RKG_GROUP.KillFault）：第一个带错完成的作业的退役项记 RKG_TRACK_FAULT_KILL，原因记在
// FaultLevel（只进上报行），清组上的 KillFault——一次杀组只记一项，系统把设备置错之后同一设备的其余包按完成报。
// 进程句柄的取法与冷丢失相同。SchedLock。
static VOID
RkgTrackKilled (PRKG_ENGINE Eng, PRKG_FENCE_TRACK T, RKG_GROUP *G)
{
  HANDLE Process = (G->Vm != NULL && G->Vm->Process != NULL) ? G->Vm->Process->hDxgkProcess : NULL;

  RkgTrackSetFault(Eng, T, RKG_TRACK_FAULT_KILL, Process, 0, 0, (ULONG)G->KillCause);
  G->KillFault = FALSE;
}

// 记给下一次提交的故障的种类名，只进重提交对不上时的日志行：读日志的人要分清转交的是页错误还是杀组故障
static PCSTR
RkgCarryWhat (LONG Kind)
{
  return (Kind == RKG_TRACK_FAULT_KILL) ? "group-kill error" : "page fault";
}

// 一个作业完成（Error = 0）或作废：记第一个错误 → Remaining 减 1 → 放作业持有的引用。返回 TRUE = 这一项刚变成"全部完成"。任意 IRQL
static BOOLEAN
RkgTrackJobDone (PRKG_FENCE_TRACK T, NTSTATUS Error)
{
  BOOLEAN Done;

  if (Error != STATUS_SUCCESS) {
    (VOID)InterlockedCompareExchange(&T->FirstError, (LONG)Error, 0);
  }
  Done = (BOOLEAN)(InterlockedDecrement(&T->Remaining) == 0);
  RkgTrackPut(T);                                    // 之后不再访问 T
  return Done;
}

// ---- 作业归属与链表操作成对 ----
// 挂上一条链表的同时记下归属；摘下时清归属，并把 Link 收回自环（再摘一次是无害的空操作，但回收本身只认"已经离开链表"）。
// 归属的判定见 hwq.h / hwq_calc.c 的 RkgHwqReclaimPlan。
static VOID
RkgJobLinkTail (LIST_ENTRY *Head, RKG_JOB *J, UCHAR Owner)
{
  InsertTailList(Head, &J->Link);
  J->Owner = Owner;
}

// 从链表头取一个作业，归属交给调用方。队列链表（SchedLock）与待发表（SubLock）都用这一处，调用方按锁的归属调用。
static RKG_JOB *
RkgJobTakeHead (LIST_ENTRY *Head, UCHAR NextOwner)
{
  RKG_JOB *J = CONTAINING_RECORD(RemoveHeadList(Head), RKG_JOB, Link);

  InitializeListHead(&J->Link);
  J->Owner = NextOwner;
  return J;
}

static LONG RkgHwqFreeUnretired;   // 收下之后没经回收路径就释放的硬件队列作业数（应为 0）

// job_release：放退役表项与组引用。≤ DISPATCH（不访问分页内存）。没放过退役表项的作业（没进队列就作废、抢占摘掉）按
// STATUS_CANCELLED 放。
static VOID
RkgJobFree (PRKG_ENGINE Eng, RKG_JOB *J)
{
  if (J->Track != NULL) {
    if (RkgTrackJobDone(J->Track, STATUS_CANCELLED)) {
      RkgEngineWake(Eng, RKG_WAKE_FENCE);            // 调度线程推进退役表
    }
    J->Track = NULL;
  }
  if (CONTAINING_RECORD(J, RKG_JOB_X, J)->HwqHeldCounted != 0u && J->Queue != NULL) {
    // 收下之后的硬件队列作业只经回收路径释放：回收路径写进度栅栏，别的路径释放就没有人写，系统一直等到 TDR。
    if (CONTAINING_RECORD(J, RKG_JOB_X, J)->HwqRetired == 0u) {
      LONG Nth = InterlockedIncrement(&RkgHwqFreeUnretired);

      NT_ASSERT(FALSE);
      if (Nth == 1 || (Nth % 64) == 0) {
        GpuLog('E', "hwq: job %p (group %u cs %u, progress fence %llu) freed without being retired: its progress fence is "
               "never written (unretired free #%ld)", J, (J->Group != NULL) ? J->Group->Handle : 0u, J->Queue->Index,
               CONTAINING_RECORD(J, RKG_JOB_X, J)->HwProgressValue, Nth);
      }
    }
    // 硬件队列作业的在手计数（render.h 的 RKG_QUEUE.HwqHeld）：放组引用之前减，队列此刻还在
    InterlockedDecrement(&J->Queue->HwqHeld);
    CONTAINING_RECORD(J, RKG_JOB_X, J)->HwqHeldCounted = 0u;
  }
  if (J->Group != NULL) {
    RkgGroupPut(J->Group);
  }
  if (CONTAINING_RECORD(J, RKG_JOB_X, J)->SysPrivCopy != NULL) {
    // 系统上下文的私有命令表是分页记录：记录若没执行（复位窗口丢弃、队列拆除、TDR），它锁住的页表页在这里结束；
    // 执行过的记录查不到令牌，什么都不做（RkgPagingDropRecords 幂等）。这份副本是这些令牌的唯一载体：硬件队列的
    // 私有数据在提交 DDI 返回时即被系统释放，没有以同一份私有数据重提交的语义，副本释放后其中的记录不会再执行
    // （依据见 paging.c 第 2.9 节节首）。
    if (CONTAINING_RECORD(J, RKG_JOB_X, J)->SysPaging != 0u) {
      (VOID)RkgPagingDropRecords(Eng->Dev, CONTAINING_RECORD(J, RKG_JOB_X, J)->SysPrivCopy,
                                 CONTAINING_RECORD(J, RKG_JOB_X, J)->SysPrivBytes,
                                 CONTAINING_RECORD(J, RKG_JOB_X, J)->SysDmaBytes);
    }
    ExFreePoolWithTag(CONTAINING_RECORD(J, RKG_JOB_X, J)->SysPrivCopy, RKG_POOL_TAG);
    CONTAINING_RECORD(J, RKG_JOB_X, J)->SysPrivCopy = NULL;
  }
  ExFreePoolWithTag(CONTAINING_RECORD(J, RKG_JOB_X, J), RKG_POOL_TAG);
}

// 带 Error 信号 Done、释放。SchedLock。回收对每个作业只做一次。
// 作业还在组队列链表上时由本函数摘这一次；已经在排空 / 拆除路径的本地批里（BATCH）时不再摘；还挂在硬件队列
// 待发表上（HWQ）或已经回收过（NONE）时拒绝并写一次原因、返返回 FALSE。重复摘除同一链表项会以 0x139 参数 3 蓝屏；
// 因此回收仅摘一次，按 Owner 区分是否摘链。
// 硬件队列的作业在这时推进度栅栏（只按序前进、64 位原子写），之后才释放。退役顺序 = 该队列的提交
// 顺序（未完成表按 seqno，待发表按提交顺序），所以进度值单调；扫描万一先看到大的值，纯函数也不会让旧值回退。
// RkgHwqProgressSignal 报 MONITORED_FENCE_SIGNALED（走 ddi.c 的同步例程）：值与通知是两件事，这次不需要写也照报。
static LONG RkgJobRetireRefused;   // 拒绝第二次回收的次数（只进日志）

static VOID RkgHwqRaise64(volatile LONG64 *Field, ULONG64 Value);
static VOID RkgBindWatchArm(PRKG_ENGINE Eng, ULONG64 RelTicks);

// 返回 TRUE = 这一次回收完成；FALSE = 拒绝（作业还在待发表上或已经回收过）。调用方在遍历链表的循环里必须按 FALSE
// 停下，否则作业留在链表上、循环不前进。
static BOOLEAN
RkgJobRetire (PRKG_ENGINE Eng, RKG_JOB *J, NTSTATUS Error)
{
  RKG_JOB_X *X = CONTAINING_RECORD(J, RKG_JOB_X, J);
  RKG_HWQ_RECLAIM_PLAN Plan;
  uint32_t Action = RkgHwqReclaimPlan((uint32_t)J->Owner, &Plan);

  if (Action != RKG_HWQ_RECLAIM_UNLINK && Action != RKG_HWQ_RECLAIM_FREE) {
    LONG Nth = InterlockedIncrement(&RkgJobRetireRefused);

    if (Nth == 1) {
      GpuLog('W', "sched: job %p (group %u cs %u, progress fence %llu) not reclaimed: field RKG_JOB.Owner %u, reason: %s "
             "(error 0x%08x); a job is reclaimed once, later occurrences of this reason are only counted", J,
             (J->Group != NULL) ? J->Group->Handle : 0u, (J->Queue != NULL) ? J->Queue->Index : 0u,
             CONTAINING_RECORD(J, RKG_JOB_X, J)->HwProgressValue, J->Owner, RkgHwqReclaimName(Action), (ULONG)Error);
    }
    return FALSE;
  }
  if (Action == RKG_HWQ_RECLAIM_UNLINK) {             // 还在组的队列链表上：摘这一次
    RemoveEntryList(&J->Link);
  }
  InitializeListHead(&J->Link);                      // 离开所有链表；之后任何路径不得再摘它
  J->Owner = RKG_JOB_OWNER_NONE;
  if (X->HwProgressCpuVa != NULL) {
    // 收尾随后要被作废硬件上下文的组时（复位核心的受害组、驱动杀组、待作废组的提交，组的 HwqHoldArm 非 0）这一笔
    // 记进暂扣表、不写，作废结果出来之后由 hwq.c 丢弃或补写；HwqLastDone 照抬：驱动这一侧作业已了结，值由补写或系统
    // 了结写进栅栏。
    if (!RkgHwqHoldJob(J->Group, J->Queue, X->HwProgressCpuVa, X->HwProgressValue, Error)) {
      RkgHwqProgressSignal(Eng->Dev, X->HwProgressCpuVa, X->HwProgressValue, Error);
    }
    if (J->Queue != NULL) {
      RkgHwqRaise64(&J->Queue->HwqLastDone, X->HwProgressValue);   // 作业持组引用，队列此刻还在
    }
  }
  if (J->Track != NULL) {                            // WDDM 作业：退役表项减 1（带错也算完成，fence 仍按序退役）
    if (RkgTrackJobDone(J->Track, Error)) {
      RkgEngineWake(Eng, RKG_WAKE_FENCE);
    }
    J->Track = NULL;
  }
  InterlockedIncrement64(&Eng->JobsCompleted);
  X->HwqRetired = 1u;
  RkgJobFree(Eng, J);
  return TRUE;
}

// ---- 完成、出错、终止（SchedLock） --------------------------------------------------------------------------------------

// queue_check_job_completion：GPU 端 syncobjs[q].seqno ≥ 作业 seqno 的未完成作业按顺序信号并移出。未完成表空了 → 停超时；
// 有完成 → 续期。返回"有进展"（含未完成表为空）。
_Use_decl_annotations_
BOOLEAN
RkgQueueCheckCompletionLocked (PRKG_ENGINE Eng, RKG_QUEUE *Q)
{
  RKG_GROUP *G = Q->Group;
  ULONG64    Seq;
  ULONG64    Now;
  ULONG      Done = 0;

  if (IsListEmpty(&Q->InFlight)) {
    Q->Deadline = 0;
    return TRUE;
  }
  if (G->Syncobjs == NULL) {
    return FALSE;
  }
  KeMemoryBarrier();                                 // 先读寄存器/事件，再读 GPU 写的内存
  Seq = *(volatile ULONG64 *)(G->Syncobjs->Cpu + (ULONG64)Q->Index * JS_SYNCOBJ_STRIDE);
  while (!IsListEmpty(&Q->InFlight)) {
    RKG_JOB *J = CONTAINING_RECORD(Q->InFlight.Flink, RKG_JOB, Link);

    if (!JsJobDone(Seq, J->Seqno)) {
      break;
    }
    if (!RkgJobRetire(Eng, J, CONTAINING_RECORD(J, RKG_JOB_X, J)->Error)) {
      break;                                         // 拒绝回收时作业仍挂在链表上：停下，避免原地循环
    }
    Done++;
  }
  if (IsListEmpty(&Q->InFlight)) {
    Q->Deadline = 0;
    return TRUE;
  }
  if (Done != 0) {
    ULONG64 Tmo = RkgJobTimeout100ns(Eng);

    Now = GpuNow100ns();
    RkgQueueNoteProgress(Q, Now, Tmo);
    Q->Deadline = Now + Tmo;
    return TRUE;
  }
  return FALSE;
}

// cs_slot_process_fault_event_locked：覆盖当前 extract 的未完成作业标错（作业尾的 ERROR_BARRIER 让 CS 在作业边界恢复）
_Use_decl_annotations_
VOID
RkgQueueFaultLocked (RKG_QUEUE *Q, ULONG64 Extract, NTSTATUS Error)
{
  PLIST_ENTRY E;

  for (E = Q->InFlight.Flink; E != &Q->InFlight; E = E->Flink) {
    RKG_JOB *J = CONTAINING_RECORD(E, RKG_JOB, Link);

    if (Extract >= J->RingEnd) {
      continue;
    }
    if (Extract < J->RingStart) {
      break;
    }
    CONTAINING_RECORD(J, RKG_JOB_X, J)->Error = Error;
  }
}

// group_term_post_processing 的作业部分：未完成作业带 Error 完成；还没推入的作业 ECANCELED（panthor：组不能跑时 run_job
// 返回 -ECANCELED）。组在可恢复冷路径里被终止时，先给作业所属的退役项记冷丢失，取消之后按故障上报；软件调度下组被
// 驱动杀掉（KillFault）时，第一个带退役项的作业记杀组故障（RkgTrackKilled），到退役表头时报 DMA_PAGE_FAULTED。
_Use_decl_annotations_
VOID
RkgQueueFailJobsLocked (PRKG_ENGINE Eng, RKG_QUEUE *Q, NTSTATUS Error)
{
  RKG_GROUP *G = Q->Group;

  while (!IsListEmpty(&Q->InFlight)) {
    RKG_JOB *J = CONTAINING_RECORD(Q->InFlight.Flink, RKG_JOB, Link);

    if (G->ColdLost && J->Track != NULL) {
      RkgTrackColdLost(Eng, J->Track, G);
    } else if (G->KillFault && J->Track != NULL) {
      RkgTrackKilled(Eng, J->Track, G);
    }
    if (!RkgJobRetire(Eng, J, Error)) {
      break;                                         // 拒绝回收时作业仍未完成表上：停下，避免原地循环
    }
  }
  while (!IsListEmpty(&Q->Pending)) {
    RKG_JOB *J = CONTAINING_RECORD(Q->Pending.Flink, RKG_JOB, Link);

    if (G->ColdLost && J->Track != NULL) {
      RkgTrackColdLost(Eng, J->Track, G);
    } else if (G->KillFault && J->Track != NULL) {
      RkgTrackKilled(Eng, J->Track, G);
    }
    if (!RkgJobRetire(Eng, J, STATUS_CANCELLED)) {
      break;                                         // 同上：待发链上的作业没有离开链表时不再循环
    }
  }
  Q->Deadline = 0;
}

// ---- 推入（Locked，硬件可用） ------------------------------------------------------------------------------------------

// 作业序言按 JobFlushCleanMask 高位（位 16 + n）在 FLUSH_CACHE2 之前等 CS 1 完成的累计命中次数（只用于首 8 次与每 256 次日志）
static LONG RkgWaitFragHits;

// 硬件队列的作业：没有退役表项、带进度栅栏的内核映射（RkgHwqSubmitToQueue 建的作业）。
FORCEINLINE BOOLEAN
RkgJobIsHwq (RKG_JOB *J)
{
  return J->Track == NULL && CONTAINING_RECORD(J, RKG_JOB_X, J)->HwProgressCpuVa != NULL;
}

// 写环日志里的作业标识：硬件队列的作业写进度栅栏值，软件调度的作业写提交 fence。
FORCEINLINE PCSTR
RkgRingJobWho (RKG_JOB *J)
{
  return RkgJobIsHwq(J) ? "hwq: progress fence" : "sched: fence";
}

FORCEINLINE ULONG64
RkgRingJobId (RKG_JOB *J)
{
  return RkgJobIsHwq(J) ? CONTAINING_RECORD(J, RKG_JOB_X, J)->HwProgressValue : (ULONG64)J->SubmissionFenceId;
}

// 作业能否写环。软件调度与硬件队列的作业用同一个判定（hwq_calc.c 的 RkgHwqRingPlan）：写入后"插入点 − 取出点所在作业
// 的起点"必须严格小于环长，否则作业留在待发链上，返返回 FALSE。完成扫描与完成中断会再叫醒调度线程，取出点前进之后再判。
// 排队行每个作业只写一次；输入不合格的每种结果只在第一次写全取值，之后每 64 次一行计数。
static BOOLEAN
RkgRingAdmitLocked (RKG_QUEUE *Q, RKG_JOB *J, ULONG64 Extract)
{
  RKG_JOB_X *X = CONTAINING_RECORD(J, RKG_JOB_X, J);
  uint32_t   Plan = RkgHwqRingPlan(Q->RingSize, Q->Insert, Extract, JS_JOB_BYTES);
  ULONG64    Start;
  LONG       Nth;

  if (Plan == RKG_HWQ_RING_WRITE) {
    return TRUE;
  }
  if (Plan == RKG_HWQ_RING_FULL) {
    if (X->HwqRingHeld == 0u) {
      X->HwqRingHeld = 1u;
      Start = RkgHwqRingJobStart(Extract, JS_JOB_BYTES);        // 判 FULL 时取出点不大于插入点
      Nth = InterlockedIncrement(RkgJobIsHwq(J) ? &RkgHwqRingHolds : &RkgSchedRingHolds);
      GpuLog(Nth <= 32 ? 'I' : 'D', "%s %llu on group %u CSG %ld CS %u stays queued: insert %llx extract %llx, the job holding "
             "the extract starts at %llx; insert - job start = %llu of %u ring bytes (insert - extract = %llu), one more %u-byte "
             "job would make insert - job start reach the ring size; it is written after the extract advances (ring full #%ld)",
             RkgRingJobWho(J), RkgRingJobId(J), Q->Group->Handle, Q->Group->Slot, Q->Index, Q->Insert, Extract, Start,
             Q->Insert - Start, Q->RingSize, Q->Insert - Extract, (ULONG)JS_JOB_BYTES, Nth);
    }
    return FALSE;
  }
  Nth = InterlockedIncrement(&RkgHwqRingBad[(Plan <= RKG_HWQ_RING_BAD_ALIGN) ? Plan : 0u]);
  if (Nth == 1 || (Nth % 64) == 0) {
    GpuLog(Nth == 1 ? 'W' : 'D', "%s %llu on group %u CSG %ld CS %u not written to the ring: ring size %u, insert %llx, "
           "extract %llx, job %u bytes: %s (ring check #%ld for this reason)", RkgRingJobWho(J), RkgRingJobId(J),
           Q->Group->Handle, Q->Group->Slot, Q->Index, Q->RingSize, Q->Insert, Extract, (ULONG)JS_JOB_BYTES,
           RkgHwqRingPlanName(Plan), Nth);
  }
  return FALSE;
}

// 写环之后环已到上限：再写一个作业，"插入点 − 作业起点"就会等于环长。记下这一刻的插入点与取出点；固件若在没有排队行
// 的情况下报 CS_FATAL，按该队列最后一行核对写环时的状态。前 32 次 'I'，之后 'D'。
static VOID
RkgRingLimitNoteLocked (RKG_QUEUE *Q, RKG_JOB *J, ULONG64 Extract)
{
  ULONG64 Start = RkgHwqRingJobStart(Extract, JS_JOB_BYTES);
  LONG    Nth = InterlockedIncrement(&RkgRingLimitNotes);

  GpuLog(Nth <= 32 ? 'I' : 'D', "%s %llu -> group %u CSG %ld CS %u fills the ring to its limit: insert %llx extract %llx, the "
         "job holding the extract starts at %llx; insert - job start = %llu of %u ring bytes, the next job waits for the extract "
         "to advance (ring limit #%ld)", RkgRingJobWho(J), RkgRingJobId(J), Q->Group->Handle, Q->Group->Slot, Q->Index, Q->Insert,
         Extract, Start, Q->Insert - Start, Q->RingSize, Nth);
}

// 取一次刷新号，给用户态没有自己取号（刷新号 0）的作业用。规则在 jobseq.h 的 JsFlushIdPick。
// 上游由用户态在提交前读 LATEST_FLUSH 寄存器页 [参考: mesa 的 src/panfrost/lib/kmod/panthor_kmod.c 的
// panthor_kmod_get_flush_id、src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c 的 panvk_queue_submit_init_*]；本驱动的用户态
// 不映射这一页，由内核在收下提交、作业挂进队列的待发链时读：这一刻晚于用户态写完这次提交的数据，早于作业执行，
// 与用户态在提交前读等价（读得更晚只会多刷新，不会少）。
// GPU 断电或寄存器窗口不含这个偏移时不读寄存器，刷新号取 0（无条件刷新；理由见 jobseq.h）。复位与电源循环之后寄存器
// 从头计数：作业带的旧号与它不相等时不刷新，恰好相等时多刷新一次，panthor 同样不另外处理。
// 锁规则：读寄存器的前后持 Dev->HwRundown，并在持有期间判 HwOn。HwGate 不够：温断电与运行时电源的挂起
// （engine.c 的 RkgEngineSuspend）做完组挂起就放掉 HwGate，之后的下电步骤只持 CtlLock，而引擎挂起期间提交仍然入队；
// GpuSetHwOn(FALSE)（hw.c）在清 HwOn 之后等 HwRundown 的持有者全部离开才返回，整卡断电排在它之后，所以持有
// HwRundown 且看到 HwOn 为 1 时寄存器可读。ExAcquireRundownProtection 不等待（DPC 读写寄存器时用的是同一个保护）；两个调用点都在 PASSIVE 级、持调度锁。
static ULONG
RkgFlushIdSampleLocked (PRKG_ENGINE Eng, ULONG Mode, ULONG UserId)
{
  PGPU_DEVICE Dev = Eng->Dev;
  int         InWindow = (Dev->RegsLen >= CSF_GPU_LATEST_FLUSH_ID + 4u) ? 1 : 0;
  int         On = 0;
  ULONG       Reg = 0;

  if (UserId == 0 && Mode == JS_FLUSH_ID_SUBMIT && InWindow && ExAcquireRundownProtection(&Dev->HwRundown)) {
    if (Dev->HwOn) {
      On = 1;
      Reg = GpuRd(Dev, CSF_GPU_LATEST_FLUSH_ID);
    }
    ExReleaseRundownProtection(&Dev->HwRundown);
    if (On && (Reg & JS_FLUSH_ID_RESERVED_MASK) != 0) {
      // 寄存器值带了提交核对不接受的位：不当刷新号用（作业无条件刷新）。只写第一次，之后只计数
      if (InterlockedIncrement(&Eng->FlushIdReserved) == 1) {
        GpuLog('W', "sched: LATEST_FLUSH reads 0x%08lx, bit(s) 24..30 are set (mask 0x%08x): such a value is not used as a "
               "flush id, the job flushes unconditionally; later occurrences are only counted", Reg, JS_FLUSH_ID_RESERVED_MASK);
      }
    }
  }
  return JsFlushIdPick(Mode, UserId, On, InWindow, Reg);
}

// 跨组按提交号写环（Parameters\CrossGroupOrder，缺省关；上板诊断，规则见 hwq.h 的 RkgOrderGateStep）。返回 TRUE = 本作业
// 留在待发链上。持 SchedLock 调；短取 RetireLock（最低层，持别的锁时可以拿），只读表项、不改表。作业第一次被留下与
// 放行时各写一行（各自前 16 次与之后每 256 次），放行时累计等待时长，汇总进 RkgWStatLog 的 order gate 一行。
static BOOLEAN
RkgOrderGateHoldsLocked (PRKG_ENGINE Eng, RKG_QUEUE *Q, RKG_JOB *J)
{
  PRKG_FENCE_TRACK  Own = J->Track;
  RKG_GROUP        *G = J->Group;
  LIST_ENTRY       *E;
  KIRQL             Irql;
  uint32_t          Step = RKG_ORDER_NEXT;
  UINT              ByFence = 0;
  ULONG             ByGroup = 0;
  ULONG             Ahead = 0;
  ULONG64           Now;
  ULONG64           Waited;
  LONG              Nth;

  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  for (E = Eng->RetireList.Flink; E != &Eng->RetireList; E = E->Flink) {
    PRKG_FENCE_TRACK T = CONTAINING_RECORD(E, RKG_FENCE_TRACK, Link);

    Step = RkgOrderGateStep(T->FenceId, Own->FenceId, (T == Own) ? 1u : 0u, (int32_t)T->Remaining, T->Paging ? 1u : 0u,
                            (T->Group == G && T->GroupHandle == G->Handle) ? 1u : 0u);
    if (Step != RKG_ORDER_NEXT) {
      if (Step == RKG_ORDER_BLOCKED) {
        ByFence = T->FenceId;
        ByGroup = T->GroupHandle;
      }
      break;
    }
    Ahead++;
  }
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  if (Step == RKG_ORDER_BLOCKED) {
    if (J->OrderSince == 0) {
      J->OrderSince = GpuNow100ns();
      Nth = InterlockedIncrement(&Eng->OrderHolds);
      if (Nth <= 16 || (Nth & 0xFF) == 0) {
        GpuLog('I', "sched: order gate: fence %u group %u CS %u waits for fence %u of group %u (%lu earlier entries "
               "passed; hold #%ld; the first 16 and every 256th are logged)", Own->FenceId, G->Handle, Q->Index, ByFence,
               ByGroup, Ahead, Nth);
      }
    }
    return TRUE;
  }
  if (J->OrderSince != 0) {
    Now = GpuNow100ns();
    Waited = (Now > J->OrderSince) ? Now - J->OrderSince : 0;
    J->OrderSince = 0;
    Nth = InterlockedIncrement(&Eng->OrderReleases);
    InterlockedExchangeAdd64(&Eng->OrderWait100ns, (LONG64)Waited);
    if ((LONG64)Waited > Eng->OrderWaitMax100ns) {
      Eng->OrderWaitMax100ns = (LONG64)Waited;
    }
    if (Nth <= 16 || (Nth & 0xFF) == 0) {
      GpuLog('I', "sched: order gate: fence %u group %u CS %u released after %llu us (release #%ld; the first 16 and "
             "every 256th are logged)", Own->FenceId, G->Handle, Q->Index, Waited / 10u, Nth);
    }
  }
  return FALSE;
}

// drm_sched 的 run_job 条件 + queue_run_job：FIFO 头依赖齐、环空间够 → 分 seqno、生成指令、写环；一批写完 dsb → 写
// input.extract/insert → 写队列门铃寄存器。空流只放标记。
static VOID
RkgQueuePushLocked (PRKG_ENGINE Eng, RKG_QUEUE *Q)
{
  RKG_GROUP                    *G = Q->Group;
  volatile CSF_RINGBUF_INPUT   *In;
  volatile CSF_RINGBUF_OUTPUT  *Out;
  CSF_U64                       Instrs[JS_INSTRS_PER_JOB];
  JS_PARAMS                     P;
  ULONG64                       Extract;
  ULONG64                       Now;
  BOOLEAN                       Written = FALSE;
  BOOLEAN                       Marker = FALSE;
  ULONG                         n;

  if (G->Slot < 0 || !RkgGroupCanRun(G) || IsListEmpty(&Q->Pending) || Q->Doorbell == 0 || Q->Dead) {
    return;                                          // 门铃寄存器号 0：这个 CS 没在槽上编程，写 0 号是全局门铃寄存器
  }
  // 这个组有挂起请求（已发出等确认，或系统挂起推迟中）：固件此刻可能仍在执行它环里的作业，新提交只扣在待发链上，
  // 不推进环；组离槽（确认或终止）或请求撤掉之后按现有规则处理。
  if (RkgGroupSuspRequested(G)) {
    return;
  }
  if (JsParamsFromCsif(&P, Eng->Csif.cs_reg_count, Eng->Csif.unpreserved_cs_reg_count,
                       Eng->Csif.scoreboard_slot_count) != JS_OK) {
    return;                                          // GROUP_CREATE 已查过，不会发生
  }
  In = RkgRbIn(Q);
  Out = RkgRbOut(Q);
  while (!IsListEmpty(&Q->Pending)) {
    RKG_JOB *J = CONTAINING_RECORD(Q->Pending.Flink, RKG_JOB, Link);

    if (J->Track != NULL && J->Track->Held) {
      break;                                         // 被抢占保留、还没等到重提交认领的不上环（FIFO：后面的也不越过）
    }
    if (J->Empty) {
      J->Seqno = Q->Seqno;                           // 本队列此前的作业全部完成时信号
      J->RingStart = Q->Insert;
      J->RingEnd = Q->Insert;
      RemoveEntryList(&J->Link);
      InsertTailList(&Q->InFlight, &J->Link);
      Marker = TRUE;
      if (J->Track != NULL) {                        // 已开始：抢占不再摘它
        J->Track->Started++;
        InterlockedIncrement(&Eng->WStat.Pushed);
        GpuLog('I', "sched: fence %u -> group %u CSG %ld CS %u: empty-stream marker at seqno %llu", J->SubmissionFenceId,
               G->Handle, G->Slot, Q->Index, J->Seqno);
      }
      continue;
    }
    // 上板诊断（Parameters\CrossGroupOrder，缺省关）：退役表里还有别的组提交号更小、没完成的项时不写环（FIFO：后面的
    // 也不越过）；那一项完成时调度线程被叫醒（RkgJobRetire 的 RKG_WAKE_FENCE），下一轮推入再判。
    if (Eng->CrossGroupOrder != 0 && J->Track != NULL && RkgOrderGateHoldsLocked(Eng, Q, J)) {
      break;
    }
    KeMemoryBarrier();
    Extract = Out->Extract;
    if (!RkgRingAdmitLocked(Q, J, Extract)) {
      break;                                         // 写入后会到达环长：留在待发链上，等取出点前进后再判（FIFO）
    }
    P.SyncAddr = G->Syncobjs->GpuVa + (ULONG64)Q->Index * JS_SYNCOBJ_STRIDE;
    P.CsStart = J->StreamAddr;
    P.CsSize = J->StreamSize;
    P.LatestFlush = J->LatestFlush;
    // 刷新号在作业挂进待发链时已经取好（RkgFlushIdSampleLocked）。Parameters\FlushIdMode = 2 时改在这里取：
    // 同一批写环的作业读到同一个值，只供与"提交时取号"对照。
    if (Eng->FlushIdMode == JS_FLUSH_ID_AT_PUSH) {
      P.LatestFlush = RkgFlushIdSampleLocked(Eng, JS_FLUSH_ID_SUBMIT, J->LatestFlush);
    }
    P.FlushOp = JsFlushOpForQueue(Eng->JobFlushOp, Eng->JobFlushCleanMask, Q->Index);
    P.FlushRepeat = 0;
    P.WaitSyncAddr = 0;
    P.WaitSyncSeqno = 0;
    // JobFlushCleanMask 位 [23:16]：失效其它缓存的序言先等此前已入队的 CS 1 片元作业完成，避免与在途片元作业重叠。
    if (J->WaitFragSeqno != 0 &&
        JsFlushWaitFragForQueue(Eng->JobFlushOp, Eng->JobFlushCleanMask, Q->Index) != 0 &&
        G->QueueCount > JS_FRAG_QUEUE_INDEX && G->Queues[JS_FRAG_QUEUE_INDEX] != NULL &&
        !G->Queues[JS_FRAG_QUEUE_INDEX]->Dead) {
      LONG Hit = InterlockedIncrement(&RkgWaitFragHits);

      P.WaitSyncAddr = G->Syncobjs->GpuVa + (ULONG64)JS_FRAG_QUEUE_INDEX * JS_SYNCOBJ_STRIDE;
      P.WaitSyncSeqno = J->WaitFragSeqno;
      if (J->WaitFragForceFlush && P.FlushRepeat == 0) {
        P.LatestFlush = 0;
      }
      if (Hit <= 8 || (Hit & 0xFF) == 0) {
        GpuLog('I', "sched: JobFlushCleanMask wait-frag: group %u CS %u waits for CS %u seqno %llu before FLUSH_CACHE2 "
               "(mask 0x%lx, flush id 0x%x, hit #%ld; the first 8 and every 256th are logged)", G->Handle, Q->Index,
               JS_FRAG_QUEUE_INDEX, P.WaitSyncSeqno, Eng->JobFlushCleanMask, P.LatestFlush, Hit);
      }
    }
    // 上板实验（Parameters\JobFlushStress，缺省关）：同组的子队列 0 有未完成作业时，其它子队列的作业序言改发若干次
    // 无条件刷新。PanVK 的子队列 0 是顶点与分块、1 是片元、2 是计算 [参考: mesa 的 enum panvk_subqueue_id]；
    // 这里按这个约定认子队列，别的用户态驱动不适用。
    // 判定取写环这一刻：作业真正执行时子队列 0 的作业可能已经完成，所以它只是提高"刷新与分块同时进行"的机会。
    if (Eng->JobFlushStress != 0 && Q->Index != 0 && G->QueueCount != 0 && G->Queues[0] != NULL &&
        !IsListEmpty(&G->Queues[0]->InFlight)) {
      LONG Hit = InterlockedIncrement(&Eng->JobFlushStressHits);

      P.FlushRepeat = Eng->JobFlushStress;
      // 前 8 次各写一行，之后每 256 次写一行（本函数持 SchedLock，不逐个作业写日志）
      if (Hit <= 8 || (Hit & 0xFF) == 0) {
        GpuLog('I', "sched: JobFlushStress: group %u CS %u job gets %lu unconditional flush(es) in its preamble, "
               "CS 0 of the group has a job in flight (stress #%ld; the first 8 and every 256th are logged)", G->Handle,
               Q->Index, Eng->JobFlushStress, Hit);
      }
    }
    // 上板取证（Parameters\PfSceneSeq，缺省关）：子队列 1 的第 PfSceneSeq 个作业写环之前写一组对照现场行。
    // 每个组一次，每次设备启动至多 RkgPfFirstLimit 个组。
    if (Eng->PfSceneSeq != 0 && Q->Index == 1u && Q->Seqno + 1 == Eng->PfSceneSeq && RkgSchedHwOk(Eng) &&
        Eng->PfSceneSeqDone < (LONG)RkgPfFirstLimit(Eng, RKG_PF_DUMP_MAX)) {
      RkgGroupSceneAtPushLocked(Eng, G, (ULONG)InterlockedIncrement(&Eng->PfSceneSeqDone), Q->Index, Q->Seqno + 1);
    }
    n = JsPrepare(&P, Instrs);
    J->Seqno = ++Q->Seqno;
    if (J->Seqno == 1) {                             // 第一个非空作业：CS 致命错误的转储把它当初始化流读出
      Q->InitStreamAddr = J->StreamAddr;
      Q->InitStreamSize = J->StreamSize;
    }
    J->RingStart = Q->Insert;
    J->RingEnd = JsRingWrite((volatile CSF_U64 *)Q->Ring->Cpu, Q->RingSize, Q->Insert, Instrs, n);
    Q->Insert = J->RingEnd;
    RemoveEntryList(&J->Link);
    InsertTailList(&Q->InFlight, &J->Link);
    if (J->Track != NULL) {                          // WDDM 作业写环（前 32 次 'I'，之后 'D'）
      LONG Nth = InterlockedIncrement(&Eng->WStat.Pushed);

      J->Track->Started++;
      GpuLog(Nth <= 32 ? 'I' : 'D', "sched: fence %u -> group %u CSG %ld CS %u: seqno %llu ring [%llx, %llx) stream %llx+%u sync %llx "
             "doorbell %u (push #%ld)", J->SubmissionFenceId, G->Handle, G->Slot, Q->Index, J->Seqno, J->RingStart, J->RingEnd,
             J->StreamAddr, J->StreamSize, P.SyncAddr, Q->Doorbell, Nth);
    } else if (CONTAINING_RECORD(J, RKG_JOB_X, J)->HwProgressCpuVa != NULL) {
      RKG_JOB_X *X = CONTAINING_RECORD(J, RKG_JOB_X, J);
      LONG       Nth = InterlockedIncrement(&RkgHwqPushes);   // 硬件队列的作业（没有退役表项）

      GpuLog(Nth <= 32 ? 'I' : 'D', "hwq: progress fence %llu -> group %u CSG %ld CS %u: seqno %llu ring [%llx, %llx) stream "
             "%llx+%u doorbell %u (push #%ld)", X->HwProgressValue, G->Handle, G->Slot,
             Q->Index, J->Seqno, J->RingStart, J->RingEnd, J->StreamAddr, J->StreamSize, Q->Doorbell, Nth);
    }
    if (RkgHwqRingPlan(Q->RingSize, Q->Insert, Extract, JS_JOB_BYTES) == RKG_HWQ_RING_FULL) {
      RkgRingLimitNoteLocked(Q, J, Extract);         // 按同一判定，环已容不下下一个作业
    }
    if (Q->Deadline == 0) {
      ULONG64 Tmo = RkgJobTimeout100ns(Eng);

      Now = GpuNow100ns();
      Q->LastExtract = Extract;
      RkgQueueNoteProgress(Q, Now, Tmo);
      Q->Deadline = Now + Tmo;
    }
    Written = TRUE;
  }
  if (Written) {
    GpuBarrier();                                    // jobseq J3：环写完再改 insert（panthor wmb()）
    In->Extract = Out->Extract;
    In->Insert = Q->Insert;
    GpuRingDoorbell(Eng->Dev, Q->Doorbell);          // 内部先 dsb 再写门铃寄存器
    GpuLoadSet(Eng->Dev, TRUE);                      // 作业上环 = 忙（负载统计的起点；GLB_IDLE 记闲）
  }
  if (Marker) {
    (VOID)RkgQueueCheckCompletionLocked(Eng, Q);
  }
}

static VOID
RkgSchedPushAllLocked (PRKG_ENGINE Eng)
{
  ULONG s, q;

  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL || !RkgGroupCanRun(G) || Eng->Slots[s].Susp.Origin != 0) {
      continue;                                      // 有挂起请求的组不再写环 / 写门铃寄存器
    }
    for (q = 0; q < G->QueueCount; q++) {
      RkgQueuePushLocked(Eng, G->Queues[q]);
    }
  }
}

// 完成扫描：每轮读一遍各在槽队列的 GPU seqno（CSG_SYNC_UPDATE 是主路径，这里兜住漏掉的事件）
static VOID
RkgSchedScanCompletionLocked (PRKG_ENGINE Eng)
{
  ULONG s, q;

  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL) {
      continue;
    }
    for (q = 0; q < G->QueueCount; q++) {
      if (!IsListEmpty(&G->Queues[q]->InFlight)) {
        (VOID)RkgQueueCheckCompletionLocked(Eng, G->Queues[q]);
      }
    }
  }
}

// ---- 作业超时 ----

// 作业超时按 panthor 的 queue_timeout_work / queue_timedout_job [参考: ref/linux/panthor/panthor_sched.c:3413-3494]：
// 有未完成作业的队列以 output.extract 前进或完成 seqno 前进为进展（续期）；到期时先查一次完成，仍没有进展就判超时、
// 杀组。检查不向固件发请求、不等待，也不因为 SYNC_WAIT 续期。组离槽时停表（RkgCsSlotResetLocked），例外是"这个队列
// 阻塞、整组都空闲或阻塞"：计时不停，离槽组在这里照样判到期（jobtimeout.h 的 RkgJobTimeoutKeepsRunning）。
// 阻塞与空闲位由固件确认挂起或 STATUS_UPDATE 时同步；STATUS_UPDATE 由这里对"过了半个超时还没有进展"的在槽组异步
// 判定（group.c 的 RkgCsgStatusUpdateAsyncLocked），判完全部在槽组之后经 CSG 批量请求一次发出
// （RkgCsgStatusUpdateRingLocked）；超过确认上限就判引擎无响应，本轮不再向其余槽发请求。
// 硬件调度下系统不判单个上下文的超时，到期时不直接杀组，先按 jobtimeout.h 的 RkgJobTimeoutExpiryPlan 判：SYNC_WAIT 阻塞而
// 同组还有能运行的队列时续一份超时；组里有 CS 在执行时发 SUSPEND 作为抢占探测（suspack.h 的 RKG_SUSP_PROBE），确认就重算
// 截止时间（group.c 的 RkgGroupJtProbePassedLocked），上限内不确认由挂起超时的升级终止杀组；其余照旧杀组。软件调度不变。
// 队列停滞时写全局门铃寄存器。
// CQS（跨队列同步对象）：内存中的一个计数值。队列执行 SYNC_WAIT 指令，等待该值达到指定值。
// 全局门铃寄存器（doorbell 0）：写入后，固件处理全局接口的请求，并重新检查全部挂起的 SYNC_WAIT。
// 当队列停在 SYNC_WAIT 上，而 CPU 随后修改了 CQS 的值时，固件不会重新检查等待条件。
// 该队列会一直停在等待状态，作业无法完成。
// Linux kbase 在 CPU 写入 CQS 之后写全局门铃寄存器。WDDM 下，内核驱动无法得知 CPU 何时写入 CQS。
// 因此，当活动队列有未完成的作业、且超过 StallKickMs 无进展时，每隔 StallKickMs 写一次全局门铃寄存器。
// 代价：队列停滞期间，每个周期增加一次 4 字节寄存器写入和一次固件检查；调度线程按该周期唤醒。
// 引擎已判无响应时整个检查不做：在槽组由复位收尾。

// ---- 作业超时的诊断行 ---------------------------------------------------------------------------------------------------
//
// 杀组行只有超时队列自己的阻塞原因。阻塞原因是 RESOURCE（等端点）时，要判断它为什么等不到，还需要三类事实，
// 这里在杀组行之前写出（每次开机前 RKG_JT_DIAG_MAX 次超时写，之后只计数）：
//  1. 每个在槽 CSG 一行：驱动申请的端点（CSG_EP_REQ）、固件当前分给它的端点（CSG_STATUS_EP_CURRENT）、固件
//     记的申请（CSG_STATUS_EP_REQ）、CSG_RESOURCE_DEP。端点字段的位域与 CSG_EP_REQ 相同：[7:0] 计算、[15:8] 片元、
//     [19:16] 分块。别的组占着端点、它的队列同样等资源，是两个组互相等待；端点没有分给任何组而超时组仍等不到，
//     是这个组自己的申请没有被满足。
//  2. 每个在槽组里有未完成作业的 CS 一行：这条命令流申请的资源（CS_STATUS_REQ_RESOURCE）、阻塞原因、scoreboard、
//     指令地址。
//  3. 超时队列一行：自上次进展以来的在槽时间里，组能运行的时间与"SUSPEND 已发出、等确认"的时间各多少，以及
//     相邻两次离槽之间指令地址变没变。能运行的时间只占很小一部分时，组是被接连的抢占挂起占满了在槽时间，
//     杀组行的阻塞原因只是回槽后还没有重新分到端点时的取值。
// 诊断只读接口内存里已有的取值，不向固件发请求、不等待：取值是固件上一次刷新时的（它确认 SUSPEND 或 STATUS_UPDATE
// 的时刻）；超时组的槽在过半个超时时由检查异步请求过一次刷新，确认过时行里记 refreshed 1。

#define RKG_JT_DIAG_MAX 8

static LONG RkgJtDiagCount;   // 写过诊断行的超时次数

// 一个在槽 CSG 的端点行。SchedLock。
static VOID
RkgSchedTimeoutDiagCsgLocked (PRKG_ENGINE Eng, ULONG Slot, LONG Nth, BOOLEAN Refreshed, BOOLEAN Culprit)
{
  RKG_GROUP               *G = Eng->Slots[Slot].Group;
  volatile CSF_CSG_INPUT  *In = Eng->Slots[Slot].In;
  volatile CSF_CSG_OUTPUT *Out = Eng->Slots[Slot].Out;
  ULONG64                  EpReq;
  ULONG                    InFlight = 0, q;

  KeMemoryBarrier();
  EpReq = (Eng->Dev->Fw.Glb.Version >= CSF_IFACE_VERSION_64BIT_EP_REQ) ? In->EndpointReq2 : (ULONG64)In->EndpointReq;
  for (q = 0; q < G->QueueCount; q++) {
    if (!IsListEmpty(&G->Queues[q]->InFlight)) {
      InFlight |= 1u << q;
    }
  }
  GpuLog('W', "sched: job timeout diag #%ld: CSG %lu group %u%s state %u fw prio %u: ep_req %08llx status_ep_cur %08x "
         "status_ep_req %08x resource_dep %08x status_state %08x, in-flight queues %02lx, suspend in flight %u, refreshed %u",
         Nth, Slot, G->Handle, Culprit ? " (timed out)" : "", (ULONG)G->State, (ULONG)G->FwPrio, EpReq,
         Out->StatusEndpointCurrent, Out->StatusEndpointReq, Out->ResourceDep, Out->StatusState, InFlight,
         RkgSuspInFlight(Eng->Slots[Slot].Susp.Origin, Eng->Slots[Slot].Susp.SentAt),
         Refreshed ? 1u : 0u);
  for (q = 0; q < G->QueueCount; q++) {
    RKG_QUEUE              *Q = G->Queues[q];
    volatile CSF_CS_OUTPUT *Cs = Eng->Slots[Slot].CsOut[q];

    if (IsListEmpty(&Q->InFlight)) {
      continue;
    }
    GpuLog('W', "sched: job timeout diag #%ld: group %u CS %lu: req_resource %08x blocked reason %u scoreboards %08x "
           "status_wait %08x cmd_ptr %llx, extract %llx insert %llx", Nth, G->Handle, q, Cs->StatusReqResource,
           Cs->StatusBlockedReason & CSF_CS_BLOCKED_REASON_MASK, Cs->StatusScoreboards, Cs->StatusWait, Cs->StatusCmdPtr,
           RkgRbOut(Q)->Extract, Q->Insert);
  }
}

// 超时队列所在的槽是 Slot、队列是 Queue。SchedLock。
static VOID
RkgSchedTimeoutDiagLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG Queue, ULONG64 Now)
{
  RKG_GROUP *G = Eng->Slots[Slot].Group;
  RKG_QUEUE *Q = G->Queues[Queue];
  LONG       Nth = InterlockedIncrement(&RkgJtDiagCount);
  ULONG64    InSlot, Runnable;
  ULONG      s;

  if (Nth > RKG_JT_DIAG_MAX) {
    return;
  }
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    if (Eng->Slots[s].Group != NULL) {
      RkgSchedTimeoutDiagCsgLocked(Eng, s, Nth, (BOOLEAN)(s == Slot && G->StatusUpdateSentAt == 0), (BOOLEAN)(s == Slot));
    }
  }
  InSlot = Now - Q->LastProgress - Q->SuspSlept;
  Runnable = RkgJobTimeoutRunnable(InSlot, Q->SuspAckWait);
  GpuLog('W', "sched: job timeout diag #%ld: group %u queue %lu since its last progress: in slot %llu ms = runnable %llu ms + "
         "suspend request in flight %llu ms (%llu ms of it not counted against the timeout), %lu suspends; CS instruction "
         "pointer between suspends: moved %lu unchanged %lu (last %llx); deadline renewed %lu time(s) while another queue "
         "of the group could run, %lu time(s) while another group held the endpoint, preemption probe passed %lu time(s)", Nth,
         G->Handle, Queue, InSlot / 10000u, Runnable / 10000u, Q->SuspAckWait / 10000u, Q->SuspCredited / 10000u, Q->SuspCount,
         Q->CmdPtrMoves, Q->CmdPtrStays, Q->CmdPtrLast, Q->JtRenews, Q->JtResRenews, Q->JtProbes);
}

// 杀组行（同一个组只写一次）：肇事进程的归属与每虚拟机的作业超时计数（只进日志）。组持 VM 引用、VM 持进程引用，
// SchedLock（KMUTEX，PASSIVE_LEVEL）下解引用安全；宿主进程不加后缀。Slot < 0 表示组已离槽（计时没有停的阻塞队列），
// 那时没有接口页可读，诊断行不写，阻塞原因写 0xff。
static VOID
RkgSchedTimeoutKillLogLocked (PRKG_ENGINE Eng, RKG_GROUP *G, LONG Slot, ULONG q, ULONG64 Now)
{
  RKG_QUEUE     *Q = G->Queues[q];
  RKG_VM_ATTR    A;
  PRKG_PROCESS   W = NULL;
  CHAR           Vm[RKG_PV_ATTR_TEXT_MAX];           // 归属后缀（宿主进程为空串）
  ULONG64        Waited;
  ULONG          Reason = 0xFFu, Scoreboards = 0;
  ULONG64        Extract = (Q->Iface != NULL) ? RkgRbOut(Q)->Extract : 0;
  CHAR           Where[16];                          // "CSG <n>" 或 "off slot"：离槽组没有槽号，不打 -1

  (VOID)RtlStringCbCopyA(Where, sizeof(Where), "off slot");
  if (Slot >= 0) {
    volatile CSF_CS_OUTPUT *Cs = Eng->Slots[Slot].CsOut[q];

    KeMemoryBarrier();
    Reason = Cs->StatusBlockedReason & CSF_CS_BLOCKED_REASON_MASK;
    Scoreboards = Cs->StatusScoreboards;
    RkgSchedTimeoutDiagLocked(Eng, (ULONG)Slot, q, Now);   // 各槽端点、各 CS 的资源申请、在槽时间的构成（限次）
    (VOID)RtlStringCbPrintfA(Where, sizeof(Where), "CSG %ld", Slot);
  }
  RkgProcessVmAttr((G->Vm != NULL) ? G->Vm->Process : NULL, &A, &W);
  if (W != NULL) {
    A.Count = (ULONG)InterlockedIncrement(&W->VmTimeouts);
  }
  // waited 不含停表的离槽时长：每次进展都把 SuspSlept 清零，离槽中的进展把记账起点移到进展时刻，所以每段停表的
  // 离槽区间都整体落在 LastProgress 之后，相减不会下溢。写出离槽次数，便于区分"单个包运行太久"与"确实挂死"。
  Waited = (Now - Q->LastProgress - Q->SuspSlept) / 10000u;
  GpuLog('W', "sched: job timeout: group %u %s queue %lu seqno %llu..%llu, extract %llx insert %llx, blocked reason %lu "
         "scoreboards %08lx, idle %02lx blocked %02lx, waited %llu ms, suspends %lu, deadline %llu (100 ns); killing the group%s",
         G->Handle, Where, q, CONTAINING_RECORD(Q->InFlight.Flink, RKG_JOB, Link)->Seqno, Q->Seqno, Extract, Q->Insert,
         Reason, Scoreboards, G->IdleQueues, G->BlockedQueues, Waited, Q->SuspCount, Q->Deadline,
         RkgProcessVmAttrFormat(&A, "timeouts", Vm, sizeof(Vm)));
}

// 杀组之后的上报准备（判定是 killplan.h 的 RkgKillReportPlan，规则与 WDK 依据写在那里）。只由 group.c 的杀组函数在
// 终止之前调，所有杀组点都经那里，杀组点自己不置标记。持 SchedLock（KMUTEX），不能在这里经 RkgNotifyInterrupt 的
// 同步例程上报——同步例程升到 DIRQL，持 KMUTEX 期间不许升 IRQL。
//  - INVALIDATE（硬件调度、组带硬件上下文）：置待作废标记，主循环放锁之后补报一次 GPU_ENGINE_TIMEOUT，同一轮杀多个组
//    也只报一次（载荷只有节点与引擎，作废对象由 ResetHwEngine 在组上逐个找带标记的）。带标记的组不再报
//    SUSPEND_CONTEXT_COMPLETED（group.c 的 RkgCsgSuspReportLocked）：被作废的上下文由系统了结在途挂起。杀组也可能
//    发生在主循环放锁之后（分块堆扩展失败）或别的线程（拆硬件队列），所以叫醒调度线程，由下一轮补报。
//  - NOCTX（硬件调度、组没有硬件上下文）：没有可作废的对象，留一行原因（第一次写出，之后计数）。
//  - DMA_FAULT（软件调度、WDDM 组）：置 KillFault，作业带错完成时记到第一个带退役项的作业上（RkgQueueFailJobsLocked），
//    到退役表头时报 DMA_PAGE_FAULTED；组没有可记的作业时由终止后处理改记给下一次提交（RkgGroupKillFaultToNextLocked）。
_Use_decl_annotations_
uint32_t
RkgSchedKillReportLocked (PRKG_ENGINE Eng, RKG_GROUP *G, RKG_KILL_CAUSE Cause, BOOLEAN WaitForTdr)
{
  RKG_KILL_IN In;
  uint32_t    Plan;

  RtlZeroMemory(&In, sizeof(In));
  In.Cause = Cause;
  In.HwSch = (Eng->HwSchActive != 0) ? 1u : 0u;
  In.Wddm = G->Wddm ? 1u : 0u;
  In.HasHwContext = (G->hHwContext != NULL) ? 1u : 0u;
  In.PendInvalidate = (G->PendInvalidate != 0) ? 1u : 0u;
  In.EngineFaulted = (InterlockedCompareExchange(&Eng->Faulted, 0, 0) != 0) ? 1u : 0u;
  In.WaitForTdr = WaitForTdr ? 1u : 0u;
  In.Live = (G->State == RKG_GROUP_CREATED || G->State == RKG_GROUP_ACTIVE || G->State == RKG_GROUP_SUSPENDED) ? 1u : 0u;
  Plan = RkgKillReportPlan(&In);
  if (Plan == RKG_KILL_REPORT_INVALIDATE) {
    G->PendInvalidate = 1;
    (VOID)InterlockedCompareExchange(&RkgSchedKillReportCause, (LONG)Cause + 1, 0);
    InterlockedExchange(&RkgSchedJobTimeoutReport, 1);
    RkgEngineWake(Eng, RKG_WAKE_FENCE);
  } else if (Plan == RKG_KILL_REPORT_NOCTX) {
    LONG Nth = InterlockedIncrement(&RkgSchedJobTimeoutNoCtx);

    if (Nth == 1) {
      GpuLog('W', "sched: %s: group %u has no hw context (legacy or bookkeeping-only, hwsch %u): the OS is not "
             "asked to invalidate one and no GPU_ENGINE_TIMEOUT is reported, existing rules apply (no-context #%ld)",
             RkgKillCauseName(Cause), G->Handle, Eng->HwSchActive, Nth);
    }
  } else if (Plan == RKG_KILL_REPORT_DMA_FAULT) {
    G->KillFault = TRUE;
    G->KillCause = (UCHAR)Cause;
  }
  return Plan;
}

_Use_decl_annotations_
VOID
RkgGroupKillFaultToNextLocked (RKG_GROUP *G)
{
  LONG Nth;

  if (!G->KillFault) {
    return;
  }
  G->KillFault = FALSE;
  if (G->PfNext.Valid) {
    return;                                          // 已记着一条（页错误）：它报出时同一设备一样置错
  }
  G->PfNext.Valid = TRUE;
  G->PfNext.Kind = RKG_TRACK_FAULT_KILL;
  G->PfNext.FromFence = 0;
  G->PfNext.Process = (G->Vm != NULL && G->Vm->Process != NULL) ? G->Vm->Process->hDxgkProcess : NULL;
  G->PfNext.Va = 0;
  G->PfNext.Flags = 0;
  G->PfNext.Level = (ULONG)G->KillCause;
  Nth = InterlockedIncrement(&RkgSchedKillNoTrack);
  GpuLog('W', "killed: wddm group %u (context %p) was killed by the driver (%s) with no submission left to carry the error: "
         "DMA_PAGE_FAULTED goes out with the next submission of the context (no-submission kill #%ld)", G->Handle,
         G->SchedLogContext, RkgKillCauseName((RKG_KILL_CAUSE)G->KillCause), Nth);
}

// 杀组的 GPU_ENGINE_TIMEOUT 在锁外补报（杀组函数持 SchedLock，不能在里面升 IRQL；说明见 RkgSchedKillReportLocked）。
// 调度主循环放掉 SchedLock 与 HwGate 之后调；本轮杀了带硬件上下文的组时报一次，系统随后走 ResetHwEngine。
// 没有待报时什么也不做。上报行写本轮第一个待报的杀组原因。
_Use_decl_annotations_
VOID
RkgSchedTimeoutReportFlush (PRKG_ENGINE Eng)
{
  CHAR Why[80];
  LONG Cause;

  if (InterlockedExchange(&RkgSchedJobTimeoutReport, 0) != 0) {
    Cause = InterlockedExchange(&RkgSchedKillReportCause, 0) - 1;
    (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "group killed by the driver (%s)", RkgKillCauseName((RKG_KILL_CAUSE)Cause));
    (VOID)RkgHwqReportEngineTimeout(Eng->Dev, Why);
  }
}

// ---- 硬件调度下作业超时到期时的改判（规则与开发板依据见 jobtimeout.h 的"硬件调度下作业超时到期时怎么判"） ----

static LONG RkgJtRenewCount;    // 续一份超时的次数（日志限频与 #n）
static LONG RkgJtResRenewCount; // 等引擎资源而续一份超时的次数
static LONG RkgJtProbeCount;    // 发出或并入抢占探测的次数
static LONG RkgJtNoGateCount;   // 组里有 CS 在执行、挂起门不开而照旧杀组的次数
static LONG RkgJtResCapCount;   // 等资源的续期用满上限而照旧杀组的次数

// 另一个在槽组还在动：取它的快照（执行位、有未完成作业的队列位图、这些队列里最近一次进展的时刻、最近一次续作业超时的
// 时刻），判定交 jobtimeout.h 的 RkgJobTimeoutOwnerProgress。InFlightOut（可空）回有未完成作业的队列位图，调用方判它是不是
// 持着端点时用同一次快照。只读已有的簿记，不发请求、不等待。SchedLock。
static uint32_t
RkgSchedOtherGroupAliveLocked (RKG_GROUP *G, ULONG64 Now, ULONG64 Tmo, ULONG *InFlightOut)
{
  ULONG   InFlight = 0;
  ULONG64 LastProgress = 0;
  ULONG   q;

  for (q = 0; q < G->QueueCount && q < 32u; q++) {
    RKG_QUEUE *Q = G->Queues[q];

    if (IsListEmpty(&Q->InFlight)) {
      continue;
    }
    InFlight |= 1u << q;
    if (Q->LastProgress > LastProgress) {
      LastProgress = Q->LastProgress;                // 只取在飞队列的：空闲队列的时刻说明不了它的端点还在用
    }
  }
  if (InFlightOut != NULL) {
    *InFlightOut = InFlight;
  }
  return RkgJobTimeoutOwnerProgress(G->ExecQueues, InFlight, LastProgress, G->JtRenewAt, Now, Tmo);
}

// 同一时刻占着端点的另一个在槽组（组 4850 等计算端点、组 4860 占着的那一类；以及占着端点而被后到的高优先级短组抢走
// status_ep_cur、呈 status_ep_cur 0 但本组仍有 CS 呈 RESOURCE + scoreboard 非 0 的那一类）：返回 1 = 找到，*Group 填它的
// 组号、*EpCur 填它的 CSG 输出页里的 status_ep_cur（固件上次写的；被抢走时为 0）、*EpHeld 填 1 = 端点被抢走但仍持端点。
// 端点归属交 jobtimeout.h 的 RkgJobTimeoutGroupHoldsEndpoint 判（EpCur 非 0，或执行位与在飞队列相交即被抢走仍持端点）。
// 别的组从它自己的 CSG 输出页读（同 RkgSchedTimeoutDiagCsgLocked 的先例），只读接口内存里已有的值，不向固件发请求、不等待。
// SchedLock。
static uint32_t
RkgSchedTimeoutEndpointOwnerLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG64 Now, ULONG64 Tmo, ULONG *Group, ULONG *EpCur,
                                    ULONG *EpHeld)
{
  ULONG s;

  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;
    ULONG      Cur, InFlight = 0;

    if (s == Slot || G == NULL || G->State != RKG_GROUP_ACTIVE) {
      continue;
    }
    KeMemoryBarrier();
    Cur = Eng->Slots[s].Out->StatusEndpointCurrent;
    if (RkgSchedOtherGroupAliveLocked(G, Now, Tmo, &InFlight) == 0u ||
        RkgJobTimeoutGroupHoldsEndpoint(Cur, G->ExecQueues, InFlight) == 0u) {
      continue;
    }
    *Group = G->Handle;
    *EpCur = Cur;
    *EpHeld = (Cur == 0u) ? 1u : 0u;
    return 1u;
  }
  return 0u;
}

// 与 group.c 的 RkgGroupTier 同一口径（Tier 是 submit.c 可见的 Prio 钳位：LOW 0 / MEDIUM 1 / HIGH 2）。
static ULONG
RkgSchedPrioTier (const RKG_GROUP *G)
{
  return (G->Prio > RKGPU_PANTHOR_GROUP_PRIORITY_HIGH) ? 0u : (ULONG)G->Prio;
}

// 等资源的组走到 RKG_JT_EXP_RENEW_RES（续一份超时）时的兜底：若占端点的另一个在槽组档位不高于等待组（同档或低档压
// 高档），按 jobtimeout.h 的 RkgJobTimeoutResYieldPlan 和全部挂起守卫对持有者触发一次让出（与 group.c 的公平让出同款：
// RKG_SUSP_ROTATE 的 SUSPEND + WddmGroups 链尾 + KeepSlot 占位让它在槽外留一片）。守卫不满足、已有挂起请求或持有者
// 不是 ACTIVE WDDM 组时不发；每次只对持有者发一笔（Origin 非 0 后重入即跳过）。SchedLock，硬件可用。
static VOID
RkgSchedRenewResYieldOwnerLocked (PRKG_ENGINE Eng, ULONG WaiterSlot, RKG_GROUP *Waiter, ULONG OwnerHandle)
{
  RKG_GROUP         *Owner = NULL;
  RKG_JT_RESYIELD_IN In;
  ULONG              OwnerSlot = 0, s, q, InFlightMask = 0;
  uint32_t           TilerOom = 0u, EpCur = 0u;

  if (OwnerHandle == 0u || Waiter == NULL || Eng->HwSchActive == 0 || Eng->Faulted != 0 || !RkgSchedHwOk(Eng)) {
    return;
  }
  for (s = 0; s < Eng->CsgSlotCount && s < RKG_MAX_CSG_SLOTS; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G != NULL && s != WaiterSlot && G->Handle == OwnerHandle && G->Wddm && G->Vm != NULL &&
        RkgGroupCanRun(G)) {
      Owner = G;
      OwnerSlot = s;
      break;
    }
  }
  if (Owner == NULL || Eng->Slots[OwnerSlot].Out == NULL || Eng->Slots[OwnerSlot].Susp.Origin != 0 ||
      Owner->StatusUpdateSentAt != 0) {
    return;
  }
  if (RkgGroupSuspendGateLocked(Owner, OwnerSlot, RKG_RG_CAUSE_SWAP) != RKG_RG_SUSPEND) {
    return;
  }
  for (q = 0; q < Owner->QueueCount && q < 32u; q++) {
    RKG_QUEUE              *Q = Owner->Queues[q];
    volatile CSF_CS_INPUT  *Ci;
    volatile CSF_CS_OUTPUT *Co;

    if (Q == NULL || IsListEmpty(&Q->InFlight)) {
      continue;
    }
    InFlightMask |= 1u << q;
    Ci = (q < RKG_MAX_CS_PER_CSG) ? Eng->Slots[OwnerSlot].CsIn[q] : NULL;
    Co = (q < RKG_MAX_CS_PER_CSG) ? Eng->Slots[OwnerSlot].CsOut[q] : NULL;
    if (Ci != NULL && Co != NULL) {
      KeMemoryBarrier();
      if (((Ci->Req ^ Co->Ack) & CSF_CS_TILER_OOM) != 0) {
        TilerOom = 1u;                               // CS 事件位还挂着 = 待处理 TILER_OOM（group.c 的 TilerOom 位）
      }
    }
  }
  if (InFlightMask == 0u) {
    return;                                          // 持有者没有未完成作业：不满足让出前提
  }
  KeMemoryBarrier();
  EpCur = Eng->Slots[OwnerSlot].Out->StatusEndpointCurrent;
  RtlZeroMemory(&In, sizeof In);
  In.OwnerTier = (uint32_t)RkgSchedPrioTier(Owner);
  In.WaiterTier = (uint32_t)RkgSchedPrioTier(Waiter);
  In.GateOk = 1u;                                    // 上面过了 RkgGroupSuspendGateLocked
  In.SlotIdle = 1u;                                  // 上面判了 Susp.Origin == 0
  In.TilerOomFree = (TilerOom == 0u) ? 1u : 0u;
  In.StatusIdle = 1u;                                // 上面判了 StatusUpdateSentAt == 0
  In.OwnerInFlight = 1u;
  In.OwnerHolds = RkgJobTimeoutGroupHoldsEndpoint(EpCur, Owner->ExecQueues, InFlightMask);
  if (RkgJobTimeoutResYieldPlan(&In) == 0u) {
    return;
  }
  Owner->KeepSlot = RKG_JT_KEEP_FAIR_HOLD;
  (VOID)RkgCsgSuspendRequestLocked(Eng, OwnerSlot, RKG_SUSP_ROTATE, TRUE);
  RemoveEntryList(&Owner->WddmLink);
  InsertTailList(&Eng->WddmGroups, &Owner->WddmLink);
  InterlockedIncrement(&Eng->WStat.Rotates);
  GpuLog('I', "sched: fairness yield (resource renewal fallback): suspend requested for group %u on CSG %lu (AS %ld tier %u fw "
         "prio %u, status_ep_cur %08lx) to unblock group %u on CSG %lu (tier %u)", Owner->Handle, OwnerSlot, Owner->Vm->AsId,
         RkgSchedPrioTier(Owner), Owner->FwPrio, EpCur, Waiter->Handle, WaiterSlot, RkgSchedPrioTier(Waiter));
}

// 在槽 Slot 上组的队列 q 过了截止时间、查过完成仍没有进展：按 RkgJobTimeoutExpiryPlan 判这一轮做什么。续期与发探测在这里
// 做完；返回 RKG_JT_EXP_KILL 时调用方照旧杀组。软件调度、引擎已判无响应时恒为杀组（与改动前相同）。日志每种前 8 次与之后
// 每 64 次写一行。SchedLock，硬件可用。
static uint32_t
RkgSchedTimeoutExpiryLocked (PRKG_ENGINE Eng, ULONG Slot, ULONG q, ULONG64 Now, ULONG64 Tmo)
{
  RKG_GROUP        *G = Eng->Slots[Slot].Group;
  RKG_QUEUE        *Q = G->Queues[q];
  RKG_CSG_SUSP     *S = &Eng->Slots[Slot].Susp;
  volatile CSF_CS_OUTPUT *Cs = Eng->Slots[Slot].CsOut[q];
  RKG_JT_EXPIRY_IN  In;
  uint32_t          Plan;
  ULONG             Runnable;
  ULONG             EpGroup = 0, EpCur = 0, EpHeld = 0;
  ULONG             r;
  BOOLEAN           Written;
  LONG              Nth;

  if (Eng->HwSchActive == 0 || InterlockedCompareExchange(&Eng->Faulted, 0, 0) != 0) {
    return RKG_JT_EXP_KILL;
  }
  RtlZeroMemory(&In, sizeof(In));
  In.HwSch = 1u;
  In.Queue = q;
  In.QueueCount = G->QueueCount;
  for (r = 0; r < G->QueueCount && r < 32u; r++) {
    if (!IsListEmpty(&G->Queues[r]->InFlight)) {
      In.InFlight |= 1u << r;
    }
  }
  In.IdleQueues = G->IdleQueues;
  In.BlockedQueues = G->BlockedQueues;
  In.ExecQueues = G->ExecQueues;
  In.Fresh = (G->StatusSyncAt != 0 && G->StatusSyncAt >= G->SlotStart) ? 1u : 0u;
  In.ProbePending = ((S->Origin & RKG_SUSP_PROBE) != 0) ? 1u : 0u;
  In.StatusPending = (G->StatusUpdateSentAt != 0) ? 1u : 0u;
  In.GateOk = RkgProcessResvLinked((HANDLE)G->Vm->Process) ? 1u : 0u;   // 挂起门的判据（group.c 的 RkgGroupSuspendGateLocked）
  KeMemoryBarrier();
  In.DueReason = (Cs != NULL) ? (Cs->StatusBlockedReason & CSF_CS_BLOCKED_REASON_MASK) : 0xFFu;
  In.ResRenews = Q->JtResRenews;
  if (In.DueReason == RKG_JT_BLOCKED_RESOURCE &&
      RkgSchedTimeoutEndpointOwnerLocked(Eng, Slot, Now, Tmo, &EpGroup, &EpCur, &EpHeld) != 0u) {
    In.EpOtherGroup = EpGroup;
    In.EpOtherCurrent = EpCur;
    In.EpOtherHeld = EpHeld;
    In.EpOtherProgress = 1u;                         // 有进展的判据在 RkgSchedOtherGroupAliveLocked 里
  }
  Plan = RkgJobTimeoutExpiryPlan(&In);
  Runnable = In.InFlight & ~(1u << q) & ~(In.IdleQueues | In.BlockedQueues);
  switch (Plan) {
  case RKG_JT_EXP_RENEW:
    Q->Deadline = Now + Tmo;
    Q->JtRenews++;
    G->JtRenewAt = Now;
    Nth = InterlockedIncrement(&RkgJtRenewCount);
    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('I', "sched: job timeout: group %u CSG %lu queue %lu waits in SYNC_WAIT with no progress for %llu ms while queue(s) "
             "%02lx of the same group can still run (in flight %02lx, idle %02lx, blocked %02lx, executing %02lx): progress is "
             "judged per group, deadline renewed by %lu ms, renewal %lu of this queue (renewal #%ld)", G->Handle, Slot, q,
             (Now - Q->LastProgress) / 10000u, Runnable, In.InFlight, In.IdleQueues, In.BlockedQueues, In.ExecQueues,
             Eng->JobTimeoutMs, Q->JtRenews, Nth);
    }
    break;
  case RKG_JT_EXP_RENEW_RES:
    Q->Deadline = Now + Tmo;
    Q->JtResRenews++;
    G->JtRenewAt = Now;                              // 别的等资源组据此判本组是否还在动（RkgSchedOtherGroupAliveLocked）
    Nth = InterlockedIncrement(&RkgJtResRenewCount);
    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('I', "sched: job timeout: group %u CSG %lu queue %lu waits for an engine resource (blocked reason %u) with no progress "
             "for %llu ms while no CS of the group executes and group %u on a slot holds the endpoint (status_ep_cur %08lx) and "
             "keeps moving: the wait is legitimate queueing behind that group, deadline renewed by %lu ms, resource renewal %lu "
             "of %u of this queue (renewal #%ld)", G->Handle, Slot, q, In.DueReason, (Now - Q->LastProgress) / 10000u,
             In.EpOtherGroup, In.EpOtherCurrent, Eng->JobTimeoutMs, Q->JtResRenews, RKG_JT_RES_RENEW_MAX, Nth);
    }
    // 兜底：若走到这里还没让出过，且端点持有者档位不高于这个等待组（同档 / 低档压高档），按全部守卫触发一次让出。
    RkgSchedRenewResYieldOwnerLocked(Eng, Slot, G, EpGroup);
    break;
  case RKG_JT_EXP_PROBE:
    Written = RkgCsgSuspendRequestLocked(Eng, Slot, RKG_SUSP_PROBE, TRUE);   // 已有请求在途时只并入，不重发
    Nth = InterlockedIncrement(&RkgJtProbeCount);
    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('I', "sched: job timeout probe: group %u CSG %lu queue %lu no progress for %llu ms while CS %02lx execute(s) "
             "(endpoints in use, waiting on scoreboards): SUSPEND %s as a preemption probe instead of killing the group "
             "(origin %02lx); acked within %u ms = not hung, new deadlines; not acked = suspend timeout, the group is killed "
             "(probe #%ld)", G->Handle, Slot, q, (Now - Q->LastProgress) / 10000u, In.ExecQueues & In.InFlight,
             Written ? "sent" : ((S->SentAt != 0) ? "merged into the pending request" : "held (tiler OOM reply)"), S->Origin,
             RKG_SUSP_PROBE_LIMIT_US / 1000u, Nth);
    }
    break;
  case RKG_JT_EXP_KILL:
    if ((In.ExecQueues & In.InFlight) != 0u && In.GateOk == 0u) {
      Nth = InterlockedIncrement(&RkgJtNoGateCount);
      if (Nth <= 8 || (Nth % 64) == 0) {
        GpuLog('W', "sched: job timeout: group %u CSG %lu has CS %02lx executing but the reservation of process %p is not "
               "linked: a SUSPEND would write the CS state back into it, so no preemption probe; the group is killed (#%ld)",
               G->Handle, Slot, In.ExecQueues & In.InFlight, G->Vm->Process, Nth);
      }
    }
    if (RkgJobTimeoutResWait(&In) != 0u) {           // 等资源的续期用满了（Q->JtResRenews 已到上限）：照旧杀组
      Nth = InterlockedIncrement(&RkgJtResCapCount);
      if (Nth <= 8 || (Nth % 64) == 0) {
        GpuLog('W', "sched: job timeout: group %u CSG %lu queue %lu still waits for an engine resource (blocked reason %u) after "
               "%lu resource renewal(s) of at most %u (group %u on a slot holds the endpoint, status_ep_cur %08lx): the wait has "
               "used up its budget, the group is killed (#%ld)", G->Handle, Slot, q, In.DueReason, Q->JtResRenews,
               RKG_JT_RES_RENEW_MAX, In.EpOtherGroup, In.EpOtherCurrent, Nth);
      }
    }
    break;
  default:                                           // 等：探测在途、位图还没在这次上槽之后刷新、状态刷新还没确认
    break;
  }
  return Plan;
}

#ifdef GPUWIN_HOST_KSHIM
// 主机单测用（test/kshim/test_kmd_sched.c）：不启动调度线程，直接走作业超时到期的改判与端点持有者查找。生产内核不编入。
// 调用条件同两个 static 函数：SchedLock，硬件可用。
uint32_t
RkgHostSchedTimeoutExpiry (PRKG_ENGINE Eng, ULONG Slot, ULONG q, ULONG64 Now, ULONG64 Tmo)
{
  return RkgSchedTimeoutExpiryLocked(Eng, Slot, q, Now, Tmo);
}

uint32_t
RkgHostSchedEndpointOwner (PRKG_ENGINE Eng, ULONG Slot, ULONG64 Now, ULONG64 Tmo, ULONG *Group, ULONG *EpCur, ULONG *EpHeld)
{
  return RkgSchedTimeoutEndpointOwnerLocked(Eng, Slot, Now, Tmo, Group, EpCur, EpHeld);
}
#endif

static VOID
RkgSchedCheckTimeoutsLocked (PRKG_ENGINE Eng)
{
  ULONG64     Now = GpuNow100ns();
  ULONG64     Tmo = RkgJobTimeout100ns(Eng);
  ULONG64     Kick = (ULONG64)Eng->StallKickMs * 10000u; // 0 = 关
  BOOLEAN     KickDue = (BOOLEAN)(Kick != 0 && Now >= Eng->StallNextKick);
  BOOLEAN     StatusOk = TRUE;                       // 本轮状态刷新请求没有失败过
  BOOLEAN     AnyWant = FALSE;                       // 本轮任一活跃槽进入超时窗口：全部活跃槽一起刷新端点位图
  ULONG       SendMask = 0;                          // 本轮要发 STATUS_UPDATE 的槽，判完全部槽后一次发出
  ULONG       s, q;
  PLIST_ENTRY E;

  if (Eng->Faulted != 0) {
    return;                                          // 本轮前面已判引擎无响应（例如挂起到了上限）：不再向固件发请求
  }
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL || G->State != RKG_GROUP_ACTIVE) {
      continue;
    }
    for (q = 0; q < G->QueueCount; q++) {
      RKG_QUEUE *Q = G->Queues[q];
      ULONG64    Extract;
      BOOLEAN    ExtractChanged;

      if (IsListEmpty(&Q->InFlight)) {
        Q->Deadline = 0;
        if (Q->OomDropState != 0) {                    // 诊断：不回复过 TILER_OOM，作业已全部完成（group.c）
          RkgQueueOomDropPollLocked(Eng, G, s, q, TRUE, Now);
        }
        continue;
      }
      KeMemoryBarrier();
      Extract = RkgRbOut(Q)->Extract;
      ExtractChanged = (BOOLEAN)(Extract != Q->LastExtract);
      if (ExtractChanged) {
        RKG_JOB *Head = CONTAINING_RECORD(Q->InFlight.Flink, RKG_JOB, Link);

        if (RkgJobTimeoutExtractProgress(Extract, Q->LastExtract, Head->RingEnd) != 0u) {
          Q->LastExtract = Extract;
          RkgQueueNoteProgress(Q, Now, Tmo);
          Q->Deadline = Now + Tmo;
        } else {
          Q->LastExtract = Extract;                    // 仍在当前队头作业内：不续命，不重置 LastProgress / Deadline
        }
      }
      if (Q->Deadline == 0) {                          // 在槽上却没有截止时间（离槽回槽的路径都会重设；这是最后处理）
        if (Q->LastProgress == 0) {
          Q->LastProgress = Now;                       // 还没写过环（不应发生）：从现在起算
        }
        Q->Deadline = RkgJobTimeoutNextDeadline(Now, Q->LastProgress, Tmo);
      }
      if (Q->OomDropState != 0) {                      // 诊断：不回复过 TILER_OOM，环前进了 / 回槽之后一直不动（group.c）
        RkgQueueOomDropPollLocked(Eng, G, s, q, ExtractChanged, Now);
      }
      if (Now - Q->LastProgress >= Tmo / 2u ||
          (Eng->HwSchActive != 0 && Q->Deadline != 0 && Now >= Q->Deadline)) {
        AnyWant = TRUE;                                // 过了半个超时没有进展：请固件刷新阻塞与空闲位（硬件调度下过了截止
      }                                                // 时间也请：到期的改判要这次上槽之后的位图，jobtimeout.h）
      if (KickDue && Now - Q->LastProgress >= Kick) { // 一次写入即可使固件检查全部 SYNC_WAIT，因此每个周期仅写一次
        LONG N = ++Eng->StallKicks;

        GpuRingDoorbell(Eng->Dev, CSF_GLB_DOORBELL_ID);
        KickDue = FALSE;
        Eng->StallNextKick = Now + Kick;
        if (N == 1 || (N & 63) == 0) {
          GpuLog('I', "sched: stall kick #%ld: doorbell 0 (group %u queue %u no progress for %llu ms; firmware re-evaluates SYNC_WAIT)",
                 N, G->Handle, q, (Now - Q->LastProgress) / 10000u);
        }
      }
    }
  }
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL || G->State != RKG_GROUP_ACTIVE) {
      continue;
    }
    // 任一侧进入超时窗口就刷新所有活跃槽：到期的改判要读别的在槽组的端点位图（RkgSchedTimeoutEndpointOwnerLocked）。
    // 节流间隔由 RkgCsgStatusUpdateAsyncLocked 的 StatusUpdateSentAt 与确认上限保证（在途不重发）。
    if (StatusOk && !NT_SUCCESS(RkgCsgStatusUpdateAsyncLocked(Eng, s, AnyWant, &SendMask))) {
      StatusOk = FALSE;                              // 已判引擎无响应：本轮不再向其余槽发请求，到期的组仍然判
    }
    for (q = 0; q < G->QueueCount; q++) {
      RKG_QUEUE *Q = G->Queues[q];

      if (IsListEmpty(&Q->InFlight) || Q->Deadline == 0 || Now < Q->Deadline) {
        continue;
      }
      if (RkgQueueCheckCompletionLocked(Eng, Q)) {
        continue;
      }
      if (RkgSchedTimeoutExpiryLocked(Eng, s, q, Now, Tmo) != RKG_JT_EXP_KILL) {
        continue;                                    // 硬件调度：续了期、发了抢占探测，或等探测与状态刷新的结果
      }
      if (!G->Timedout) {
        RkgSchedTimeoutKillLogLocked(Eng, G, (LONG)s, q, Now);
      }
      G->Timedout = TRUE;
      RkgGroupKillLocked(G, RKG_KILL_JOB_TIMEOUT);   // 上报准备在杀组函数里（硬件调度：待作废标记，放锁后补报）
      break;
    }
  }
  RkgCsgStatusUpdateRingLocked(Eng, SendMask);
  // 离槽的组：只有计时没有停的队列（离槽时阻塞且整组空闲）带截止时间；到期且仍没有完成就判超时。
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    if (G->Slot >= 0 || G->State != RKG_GROUP_SUSPENDED) {
      continue;
    }
    for (q = 0; q < G->QueueCount; q++) {
      RKG_QUEUE *Q = G->Queues[q];

      if (IsListEmpty(&Q->InFlight) || RkgJobTimeoutOffSlotDue(Q->SuspSince, Q->Deadline, Now) == 0u) {
        continue;
      }
      if (RkgQueueCheckCompletionLocked(Eng, Q)) {
        continue;
      }
      if (!G->Timedout) {
        RkgSchedTimeoutKillLogLocked(Eng, G, -1, q, Now);
      }
      G->Timedout = TRUE;
      RkgGroupKillLocked(G, RKG_KILL_JOB_TIMEOUT);   // 离槽：不发固件请求，作业带错完成
      break;
    }
  }
}

#ifdef GPUWIN_HOST_KSHIM
// 主机单测用（test/kshim/test_kmd_sched.c）：直接走作业超时检查（status 刷新与到期改判）。生产内核不编入。
VOID
RkgHostSchedCheckTimeouts (PRKG_ENGINE Eng)
{
  RkgSchedCheckTimeoutsLocked(Eng);
}
#endif

static ULONG64
RkgSchedNextDeadlineLocked (PRKG_ENGINE Eng)
{
  ULONG64 Next = 0;
  ULONG   s, q;

  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL) {
      continue;
    }
    if (RkgSuspInFlight(Eng->Slots[s].Susp.Origin, Eng->Slots[s].Susp.SentAt) != 0u) {   // 挂起在途：按固定间隔重查（ack 中断通常更早）
      ULONG64 P = GpuNow100ns() + (ULONG64)RKG_CSG_SUSP_POLL_US * 10u;

      if (Next == 0 || P < Next) {
        Next = P;
      }
    }
    if (G->StatusUpdateSentAt != 0) {                // 在途的状态刷新：最晚到确认上限时再看一次
      ULONG64 P = G->StatusUpdateSentAt + (ULONG64)RKG_CSG_ACK_TIMEOUT_MS * 10000u;

      if (Next == 0 || P < Next) {
        Next = P;
      }
    }
    for (q = 0; q < G->QueueCount; q++) {
      // 抢占探测在途时到期的截止时间不再定唤醒：结果由挂起请求的重查（RKG_CSG_SUSP_POLL_US）与 ack 中断带回
      ULONG64 D = ((Eng->Slots[s].Susp.Origin & RKG_SUSP_PROBE) != 0) ? 0 : G->Queues[q]->Deadline;

      if (Eng->StallKickMs != 0 && G->State == RKG_GROUP_ACTIVE && !IsListEmpty(&G->Queues[q]->InFlight)) {
        ULONG64 K = max(G->Queues[q]->LastProgress + (ULONG64)Eng->StallKickMs * 10000u, Eng->StallNextKick);   // 下次写全局门铃寄存器的时刻

        if (D == 0 || K < D) {
          D = K;
        }
      }
      if (D != 0 && (Next == 0 || D < Next)) {
        Next = D;
      }
    }
  }
  {
    // 离槽组里计时没有停的队列（阻塞且整组空闲）
    PLIST_ENTRY E;

    for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
      RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

      if (G->Slot >= 0 || G->State != RKG_GROUP_SUSPENDED) {
        continue;
      }
      for (q = 0; q < G->QueueCount; q++) {
        ULONG64 D = G->Queues[q]->Deadline;

        if (G->Queues[q]->SuspSince == 0 && D != 0 && (Next == 0 || D < Next)) {
          Next = D;
        }
      }
    }
  }
  return Next;
}

// ---- 节点 0 的 fence 退役表 ----
// 表 = Eng->RetireList（RKG_FENCE_TRACK，按提交顺序），Eng->RetireLock（最低层自旋锁）护。三种中断上报（DMA_COMPLETED / DMA_PREEMPTED /
// DMA_PAGE_FAULTED）都在这把锁下经同步例程做，报出的 fence 单调。提交 DDI、分页 DDI、调度线程都调 RkgRetireAdvance。
// 页错误的 fence 也进这个单调性：系统在处理 DMA_PAGE_FAULTED 时按 FaultedFenceId 把这个节点的最后完成值抬上去，
// 之后再报更小的编号就是倒退（0x119 子类型 1）。所以页错误记在肇事项上（故障项），到达表头时才报，它之前的提交
// 先报完成。判定与"最后上报值"的推进在 wddmif.h 的 RkgFenceReportFaulted。

// LastSubmittedFenceId 只前进（Resubmission 可能复用旧 id）。RetireLock
static VOID
RkgNoteSubmittedLocked (PGPU_DEVICE Dev, UINT FenceId)
{
  LONG Last = Dev->LastSubmittedFenceId;

  if (Last == 0 || (LONG)(FenceId - (UINT)Last) > 0) {
    InterlockedExchange(&Dev->LastSubmittedFenceId, (LONG)FenceId);
  }
}

// 表尾追加（RetireLock）。表按提交顺序 = fence 顺序（VidSch 对节点 0 串行调 SubmitCommandVirtual【推断】）；新项不在表尾项之后就记 'W'
// （表序与 fence 序不一致时"连续最大"会报错位，上板要看到）
static VOID
RkgRetireAppendLocked (PRKG_ENGINE Eng, PRKG_FENCE_TRACK T)
{
  if (!IsListEmpty(&Eng->RetireList)) {
    PRKG_FENCE_TRACK Tail = CONTAINING_RECORD(Eng->RetireList.Blink, RKG_FENCE_TRACK, Link);

    if ((LONG)(T->FenceId - Tail->FenceId) <= 0) {
      GpuLog('W', "retire: fence %u appended after fence %u (submission order != fence order)", T->FenceId, Tail->FenceId);
    }
  }
  InsertTailList(&Eng->RetireList, &T->Link);
  Eng->RetireCount++;
}

// 退役项上的故障载荷（RetireLock 下从 RKG_FENCE_TRACK 拷出，上报时 T 可能已经释放）。
typedef struct _RKG_TRACK_FAULT_SNAP {
  LONG    Kind;                                      // RKG_TRACK_FAULT_*
  HANDLE  Process;
  ULONG64 Va;
  ULONG   Flags;
  ULONG   Level;
  ULONG   Source;                                    // RKG_PF_SRC_*（render.h）：号的来源，只进上报行
  UINT    FromFence;                                 // Source 不为 NONE 时：故障所属提交的号
} RKG_TRACK_FAULT_SNAP;

static LONG RkgPfHeadRefused;                        // 故障项到表头却不按类型 9 报的次数（RkgPfPlan 返回 LOG_ONLY）

// 故障项的上报（RetireLock 下，经 ddi.c 的每节点上报器）：
//  - 冷丢失：FaultedVirtualAddress = 0，错误码走厂商专用分支（IsDeviceSpecificCode = 1），不置整卡或单引擎复位标志——
//    硬件已完成冷重装，只让丢掉上下文的设备进入错误状态；
//  - 杀组：同样地址 0、厂商码（RKG_FAULT_CODE_GROUP_KILLED）、不置复位标志——组已终止、引擎仍然运行，只让这个设备
//    进入错误状态（依据见 killplan.h 的文件头）；
//  - 页错误：故障地址、页表层级与标志取自 MMU 故障现场（RkgHwqFaultPlanFor 记到退役项或保留项上），错误码
//    DXGK_GENERAL_ERROR_PAGE_FAULT。
// 调用者保证这一项之前的提交都已报完成。报不报、报哪个号只照 RkgPfPlan（pfplan.h）：号必须满足"最后完成值 < 号 ≤
// 最后提交值"，硬件调度节点上不发类型 9。返回 TRUE = 已经调了上报器；FALSE = 没报，调用者按普通完成报这个号。
static BOOLEAN
RkgReportTrackFaultLocked (PGPU_DEVICE Dev, PRKG_ENGINE Eng, UINT FenceId, const RKG_TRACK_FAULT_SNAP *S)
{
  RKG_PF_REPORT P;
  RKG_PFP_IN    In;
  RKG_PFP_OUT   Out;
  ULONG         Source = S->Source;
  UINT          Old = (Source != RKG_PF_SRC_NONE) ? S->FromFence : FenceId;

  In.HwSchNode = (Eng->HwSchActive != 0) ? 1u : 0u;
  In.Where = RKG_PFP_AT_HEAD;
  In.Fence = FenceId;
  In.LastCompleted = (uint32_t)Dev->LastCompletedFenceId;
  In.LastSubmitted = (uint32_t)Dev->LastSubmittedFenceId;
  if (RkgPfPlan(&In, &Out) != RKG_PFP_REPORT_DMA) {
    LONG Nth = InterlockedIncrement(&RkgPfHeadRefused);

    GpuLog('E', "pagefault: %s fence %u (original fence %u) not reported as DMA_PAGE_FAULTED: %s (last completed %u, last "
           "submitted %u); reported as completed instead (#%ld)", (S->Kind == RKG_TRACK_FAULT_COLD) ? "cold-lost"
           : (S->Kind == RKG_TRACK_FAULT_KILL) ? "killed-group" : "faulted",
           FenceId, Old, RkgPfWhyName(Out.Why), In.LastCompleted, In.LastSubmitted, Nth);
    return FALSE;
  }
  RtlZeroMemory(&P, sizeof(P));
  P.FenceId = Out.Fence;
  P.Process = S->Process;
  if (S->Kind == RKG_TRACK_FAULT_COLD) {
    P.Flags = (DXGK_PAGE_FAULT_FLAGS)0;             // 不置 ADAPTER_RESET_REQUIRED / ENGINE_RESET_REQUIRED
    P.ErrorCode.IsDeviceSpecificCode = 1;
    P.ErrorCode.DeviceSpecificCode = RKG_FAULT_CODE_COLD_CONTEXT_LOST;
    InterlockedIncrement(&Eng->WStat.ColdLost);
    GpuLog('W', "coldlost: DMA_PAGE_FAULTED fence %u: the context state was lost in the cold power cycle (vendor code %u, no "
           "reset requested), process %p", Out.Fence, RKG_FAULT_CODE_COLD_CONTEXT_LOST, S->Process);
    (VOID)RkgReportPageFaulted(Dev, 0u, &P, NULL, NULL);
    return TRUE;
  }
  if (S->Kind == RKG_TRACK_FAULT_KILL) {
    P.Flags = (DXGK_PAGE_FAULT_FLAGS)0;             // 不置 ADAPTER_RESET_REQUIRED / ENGINE_RESET_REQUIRED
    P.ErrorCode.IsDeviceSpecificCode = 1;
    P.ErrorCode.DeviceSpecificCode = RKG_FAULT_CODE_GROUP_KILLED;
    GpuLog('W', "killed: DMA_PAGE_FAULTED fence %u: the group was killed by the driver (%s), its work was dropped (vendor code "
           "%u, va 0, no reset requested; fence source: %s, original fence %u), process %p", Out.Fence,
           RkgKillCauseName((RKG_KILL_CAUSE)S->Level), RKG_FAULT_CODE_GROUP_KILLED,
           (Source == RKG_PF_SRC_CLAIM) ? "resubmission that took over the held submission"
           : (Source == RKG_PF_SRC_NEXT) ? "next submission of the context" : "retire entry of the failed job", Old, S->Process);
    (VOID)RkgReportPageFaulted(Dev, 0u, &P, NULL, NULL);
    return TRUE;
  }
  P.Flags = (DXGK_PAGE_FAULT_FLAGS)S->Flags;
  P.Va = S->Va;
  P.PageTableLevel = S->Level;
  P.ErrorCode.IsDeviceSpecificCode = 0;
  P.ErrorCode.GeneralErrorCode = DXGK_GENERAL_ERROR_PAGE_FAULT;
  GpuLog('W', "pagefault: DMA_PAGE_FAULTED fence %u va %llx flags 0x%lx level %lu process %p (reported in retire order; fence "
         "source: %s, original fence %u; last completed %u, last submitted %u)", Out.Fence, S->Va, S->Flags, S->Level,
         S->Process, (Source == RKG_PF_SRC_CLAIM) ? "resubmission that took over the held submission"
                     : (Source == RKG_PF_SRC_NEXT) ? "next submission of the context" : "retire entry of the faulting job",
         Old, In.LastCompleted, In.LastSubmitted);
  (VOID)RkgReportPageFaulted(Dev, 0u, &P, NULL, NULL);
  return TRUE;
}

// RetireLock 下：从表头起弹出连续已完成的项并上报；表空、有等待中的抢占且被切下包的组都已离槽（PreemptSuspWaits 为 0）
// → 再报 DMA_PREEMPTED（先 COMPLETED 后 PREEMPTED）。一批里的故障项（页错误与冷丢失）按 fence 顺序原位上报：它之前的项先报完成，再报故障，最后报这一批的
// 最后一个 fence（顺序由 pwrsave_calc.c 的 RkgPsRetireReportPlan 定）。一批最多 RKG_PS_REPORT_MAX 项，一次推进里分批
// 复用同一份缓冲。≤ DISPATCH
static VOID RkgPreemptGenDropLog(PRKG_ENGINE Eng, PCSTR Where, UINT Fence, LONG ReqGen, LONG Gen);

static VOID
RkgRetireAdvanceLocked (PGPU_DEVICE Dev, PRKG_ENGINE Eng)
{
  RKG_PS_RETIRE_IN     In[RKG_PS_REPORT_MAX];
  RKG_PS_REPORT_PLAN   Plan;
  RKG_TRACK_FAULT_SNAP Snap[RKG_PS_REPORT_MAX];

  if (Eng->SuspendResetPending) {
    return;                                         // 后续完成或故障上报也会推进节点栅栏，越过已丢弃的包
  }
  for (;;) {
    UINT    Last = 0;
    UINT    ErrFence = 0;
    LONG    FirstErr = 0;
    ULONG   Popped = 0;
    ULONG   Faults = 0;
    ULONG   i;
    BOOLEAN Paging = TRUE;                           // 弹出的全是分页/空包项（日志降级为 'D'）

    while (!IsListEmpty(&Eng->RetireList) && Popped < RKG_PS_REPORT_MAX) {
      PRKG_FENCE_TRACK T = CONTAINING_RECORD(Eng->RetireList.Flink, RKG_FENCE_TRACK, Link);

      if (T->Remaining != 0) {
        break;                                       // 先完成的后 fence 压着不报
      }
      RemoveEntryList(&T->Link);
      InitializeListHead(&T->Link);
      Eng->RetireCount--;
      Last = T->FenceId;
      In[Popped].FenceId = T->FenceId;
      In[Popped].Fault = (T->Fault != RKG_TRACK_FAULT_NONE) ? 1u : 0u;
      if (T->Fault != RKG_TRACK_FAULT_NONE) {
        Snap[Faults].Kind = T->Fault;
        Snap[Faults].Process = T->Process;
        Snap[Faults].Va = T->FaultVa;
        Snap[Faults].Flags = T->FaultFlags;
        Snap[Faults].Level = T->FaultLevel;
        Snap[Faults].Source = T->PfSource;
        Snap[Faults].FromFence = T->PfFromFence;
        Faults++;
      } else if (T->FirstError != 0 && FirstErr == 0) {
        FirstErr = T->FirstError;
        ErrFence = T->FenceId;
      }
      Popped++;
      if (!T->Paging) {
        Paging = FALSE;
      }
      RkgTrackPut(T);
    }
    if (Popped == 0) {
      break;
    }
    InterlockedExchangeAdd(&Eng->WStat.Retired, (LONG)Popped);
    if (FirstErr != 0) {
      GpuLog('W', "retire: fence %u finished with error 0x%08x (job failed / cancelled; reported as completed so the node "
             "keeps moving)", ErrFence, (ULONG)FirstErr);
    }
    if (RkgPsRetireReportPlan(In, Popped, &Plan) != 0) {
      ULONG   c = 0;
      BOOLEAN FaultSent = FALSE;                     // 上一步的故障是否已报出（没报出时同一个号仍然报完成）

      for (i = 0; i < Plan.Steps; i++) {
        if (Plan.Step[i].Kind == RKG_PS_REPORT_FAULT) {
          FaultSent = FALSE;
          if (c < Faults) {
            FaultSent = RkgReportTrackFaultLocked(Dev, Eng, Plan.Step[i].FenceId, &Snap[c]);
          }
          c++;
        } else if (i > 0 && Plan.Step[i - 1].Kind == RKG_PS_REPORT_FAULT && FaultSent &&
                   Plan.Step[i - 1].FenceId == Plan.Step[i].FenceId) {
          continue;                                  // 故障已把节点的完成值抬到这一项，不再报同一个号
        } else if (RkgReportCompleted(Dev, 0u, Plan.Step[i].FenceId)) {
          LONG Nth = InterlockedIncrement(&Eng->WStat.Reports);

          GpuLog((Nth <= 32 && !Paging) ? 'I' : 'D', "retire: DMA_COMPLETED fence %u (%lu entr%s popped, last %u, %lu left, "
                 "report #%ld)", Plan.Step[i].FenceId, Popped, (Popped == 1) ? "y" : "ies", Last, Eng->RetireCount, Nth);
        }
      }
    }
  }
  if (Eng->PreemptWaiting && Eng->PreemptSuspWaits < 0) {
    // 计数为负是簿记错误（离槽清位比发出时加的次数多）：RkgPreemptAnswerReady 按已全部离槽处理，这里写出现场
    static LONG NegSeen;

    if (InterlockedIncrement(&NegSeen) == 1) {
      GpuLog('E', "preempt: PreemptSuspWaits is %ld (below 0: groups were taken off the wait count more often than they "
             "were added; preemption fence %u, retire table %s): answered as if every preempted group had left its slot; "
             "later occurrences are only counted", Eng->PreemptSuspWaits, Eng->PreemptWaitFenceId,
             IsListEmpty(&Eng->RetireList) ? "empty" : "not empty");
    }
  }
  if (RkgPreemptAnswerReady(Eng->PreemptWaiting ? 1u : 0u, IsListEmpty(&Eng->RetireList) ? 1u : 0u,
                            (int32_t)Eng->PreemptSuspWaits) != 0u) {
    LONG WaitGen = (LONG)InterlockedCompareExchange(&Eng->PreemptWaitGen, 0, 0);
    LONG Gen = (LONG)InterlockedCompareExchange(&Eng->PreemptGen, 0, 0);

    if (WaitGen != Gen) {                            // 第三处：报 DMA_PREEMPTED 之前
      Eng->PreemptWaiting = FALSE;
      RkgPreemptGenDropLog(Eng, "before report", Eng->PreemptWaitFenceId, WaitGen, Gen);
    } else {
      UINT Fence = Eng->PreemptWaitFenceId;          // 取走时记下的号，不读请求一侧（可能已是下一次请求的）
      UINT Last = 0;

      Eng->PreemptWaiting = FALSE;
      InterlockedIncrement(&Eng->WStat.PreemptReported);
      (VOID)RkgReportPreempted(Dev, 0u, Fence, &Last);   // 载荷的最后完成值由上报器按节点 0 取
      GpuLog('I', "preempt: DMA_PREEMPTED preemption fence %u, last completed %u", Fence, Last);
      RkgEtwPreempt(Fence, RKG_ETW_PREEMPT_REPORTED, 0, Last);
    }
  }
}

_Use_decl_annotations_
VOID
RkgRetireAdvance (PGPU_DEVICE Dev)
{
  PRKG_ENGINE Eng = (Dev != NULL) ? Dev->Eng : NULL;
  KIRQL       Irql;

  if (Eng == NULL) {
    return;
  }
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  RkgRetireAdvanceLocked(Dev, Eng);
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
}

// 分页包 / 空包已在调用者里同步执行完：表空（节点上没有未完成的普通提交）就当场报；否则登记一项
// 已完成压在表尾，等前面的完成后一起报（只报连续最大）。ColdG 非空表示这是冷丢失旧组上的空包：不执行、不报普通完成，
// 登记一项带冷丢失标记的退役项，上报时走故障通道。
static VOID
RkgRetireCompleteNowEx (PGPU_DEVICE Dev, UINT FenceId, PCSTR What, RKG_GROUP *ColdG)
{
  PRKG_ENGINE      Eng = Dev->Eng;
  PRKG_FENCE_TRACK T;
  PLIST_ENTRY      E;
  ULONG            Inflight = 0;
  RKG_TRACK_FAULT_SNAP Cold;
  BOOLEAN          Paging = (BOOLEAN)(strcmp(What, "paging") == 0);
  KIRQL            Irql;

  RtlZeroMemory(&Cold, sizeof(Cold));
  if (ColdG != NULL) {
    Cold.Kind = RKG_TRACK_FAULT_COLD;
    Cold.Process = (ColdG->Vm != NULL && ColdG->Vm->Process != NULL) ? ColdG->Vm->Process->hDxgkProcess : NULL;
  }
  if (Eng == NULL) {
    RkgReportDmaCompleted(Dev, FenceId);             // 不会发生（引擎上下文在 AddDevice 建、RemoveDevice 放）
    return;
  }
  T = RkgTrackAlloc(FenceId, 0, TRUE);               // 锁外先分好（表非空时才用）
  if (T != NULL) {
    T->PagingPkt = Paging;   // 真分页包（ddi.c 的 What 只有 "paging" 与 "null(...)"）
    if (ColdG != NULL) {
      RkgTrackColdLost(Eng, T, ColdG);             // T 还没登记进表，记故障时拿一次 RetireLock 也不会嵌套
    }
  }
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  RkgNoteSubmittedLocked(Dev, FenceId);
  if (Eng->SuspendResetPending) {
    if (T != NULL) {
      RkgRetireAppendLocked(Eng, T);
    } else if (Paging) {
      Eng->SuspendResetUntrackedPaging = TRUE;       // 复位快照看不到这个分页包，仍须升级整卡
    }
    KeReleaseSpinLock(&Eng->RetireLock, Irql);
    return;
  }
  if (IsListEmpty(&Eng->RetireList)) {
    // 冷丢失：报故障（节点的完成值随之到这一项）；故障不能报时按完成报。否则走快路径：节点上没有更早的未退役包
    if (ColdG == NULL || !RkgReportTrackFaultLocked(Dev, Eng, FenceId, &Cold)) {
      RkgReportDmaCompleted(Dev, FenceId);
    }
    KeReleaseSpinLock(&Eng->RetireLock, Irql);
    if (T != NULL) {
      ExFreePoolWithTag(T, RKG_POOL_TAG);            // 没交出去，Ref 未共享
    }
    return;
  }
  for (E = Eng->RetireList.Flink; E != &Eng->RetireList; E = E->Flink) {
    if (CONTAINING_RECORD(E, RKG_FENCE_TRACK, Link)->Remaining != 0) {
      Inflight++;
    }
  }
  if (T == NULL) {
    // RKG_FENCE_TRACK（x64 64 B）的非分页池都分不到：只能越序报（记 'E'），总比不报（2 s 后 TDR）好
    GpuLog('E', "retire: %s fence %u: no memory for a retire entry, reported out of order (%lu earlier still in flight)", What,
           FenceId, Inflight);
    if (ColdG == NULL || !RkgReportTrackFaultLocked(Dev, Eng, FenceId, &Cold)) {
      RkgReportDmaCompleted(Dev, FenceId);
    }
    KeReleaseSpinLock(&Eng->RetireLock, Irql);
    return;
  }
  RkgRetireAppendLocked(Eng, T);
  if (Inflight != 0) {
    LONG Nth = InterlockedIncrement(&Eng->WStat.PagingWhileInflight);

    GpuLog(Nth <= 8 ? 'W' : 'D', "retire: %s fence %u executed while %lu earlier submission(s) are still in flight (the "
           "paging DDI runs it synchronously); its DMA_COMPLETED waits for them (paging_while_inflight #%ld)", What, FenceId, Inflight, Nth);
  }
  RkgRetireAdvanceLocked(Dev, Eng);
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
}

_Use_decl_annotations_
VOID
RkgRetireCompleteNow (PGPU_DEVICE Dev, UINT FenceId, PCSTR What)
{
  RkgRetireCompleteNowEx(Dev, FenceId, What, NULL);
}

// 冷丢失的旧组上的空包 / 空提交。与普通空包同一条退役表、同样的连续最大上报；区别只在上报时走故障通道。
_Use_decl_annotations_
VOID
RkgRetireColdLostNow (PGPU_DEVICE Dev, UINT FenceId, RKG_GROUP *G, PCSTR What)
{
  RkgRetireCompleteNowEx(Dev, FenceId, What, G);
}

// 分页包压到复位之后（用途见 wddmif.h 的原型）。表项 Remaining = 1，没有作业持有它，只有清表时放掉（表的那一个引用）：
// 整卡复位的 RkgRetireTdrRestart，或单引擎复位的 RkgRetireEngineReset——后者在表里有分页项时不会走到（engreset_calc.c
// 第 7 步返回失败，系统随即升级整卡复位）。复位⑤收回全部 AS 时一并清 MMU 无响应标记（vm.c）。
// 当前压着的包数只用于日志限频：同一轮复位之前只第一个包记 'W'，清表时归 0。
static volatile LONG RkgRetireHeldForReset;

_Use_decl_annotations_
VOID
RkgRetireHoldForReset (PGPU_DEVICE Dev, UINT FenceId, ULONG Records)
{
  PRKG_ENGINE      Eng = Dev->Eng;
  PRKG_FENCE_TRACK T = (Eng != NULL) ? RkgTrackAlloc(FenceId, 0, TRUE) : NULL;
  ULONG            Ahead;
  LONG             Nth;
  KIRQL            Irql;

  if (T == NULL) {
    // 引擎上下文不在，或连一个表项都分不到：压不住，只能仍然登记完成
    GpuLog('E', "retire: paging fence %u: %lu record(s) left the TLB stale but the fence cannot be held for the reset (%s): "
           "completed now", FenceId, Records, (Eng == NULL) ? "no engine" : "no memory for a retire entry");
    RkgRetireCompleteNow(Dev, FenceId, "paging");
    return;
  }
  T->PagingPkt = TRUE;
  T->Remaining = 1;                                  // 没有作业会把它减到 0：等复位清表
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  RkgNoteSubmittedLocked(Dev, FenceId);
  RkgRetireAppendLocked(Eng, T);
  Ahead = Eng->RetireCount - 1;
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  Nth = InterlockedIncrement(&RkgRetireHeldForReset);
  GpuLog((Nth == 1) ? 'W' : 'D', "retire: paging fence %u held until the GPU reset: %lu record(s) wrote the page tables of a "
         "VM on an AS but the TLB invalidation failed (MMU unresponsive); VidMm must not reuse the old pages before the GPU "
         "stops, so DMA_COMPLETED waits for RestartFromTimeout (%lu entr%s ahead, held #%ld)", FenceId, Records, Ahead,
         (Ahead == 1) ? "y" : "ies", Nth);
}

// 分页包执行前（ddi.c，持 PagingLock）。Eng->HeldPaging = 中途抢占切点之后、已同步执行过的分页包（原序）。VidSch 把它们当
// 被抢占的包，带 Resubmission 按原序、用相同的 fence id 重提交，排在这个引擎的其它命令之前（gpu-preemption.md："resubmit
// preempted paging commands with the same fence IDs"）：认领头一项、不再执行（重放会盖掉切点后其它包已写的结果），以这次提交带来的
// fence id 登记"已完成"、按序报，返回 TRUE。不带 Resubmission 的新分页包到来时还有保留的 → VidSch 不会再重提交它们，放弃（'W'），返回 FALSE。
// 没有保留的 → FALSE（调用者仍然执行，含 TDR 后按原 fence 重放的分页包）。
_Use_decl_annotations_
BOOLEAN
RkgRetirePagingResubmit (PGPU_DEVICE Dev, UINT FenceId, BOOLEAN Resubmission)
{
  PRKG_ENGINE      Eng = Dev->Eng;
  PRKG_FENCE_TRACK T;
  UINT             Old = 0;
  ULONG            Dropped = 0;
  BOOLEAN          Taken = FALSE;
  KIRQL            Irql;

  if (Eng == NULL) {
    return FALSE;
  }
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  if (!IsListEmpty(&Eng->HeldPaging)) {
    if (Resubmission) {
      T = CONTAINING_RECORD(RemoveHeadList(&Eng->HeldPaging), RKG_FENCE_TRACK, Link);
      Eng->HeldPagingCount--;
      Old = T->FenceId;
      T->Held = FALSE;
      T->FenceId = FenceId;
      RkgNoteSubmittedLocked(Dev, FenceId);
      RkgRetireAppendLocked(Eng, T);                 // 保留时的"表"引用随项回到表里；Remaining 恒 0
      InterlockedIncrement(&Eng->WStat.MidResubmits);
      InterlockedIncrement(&Eng->WStat.MidSkips);
      RkgRetireAdvanceLocked(Dev, Eng);
      Taken = TRUE;
    } else {
      while (!IsListEmpty(&Eng->HeldPaging)) {
        T = CONTAINING_RECORD(RemoveHeadList(&Eng->HeldPaging), RKG_FENCE_TRACK, Link);
        InitializeListHead(&T->Link);
        T->Held = FALSE;
        RkgTrackPut(T);
        Dropped++;
      }
      Eng->HeldPagingCount = 0;
      InterlockedExchangeAdd(&Eng->WStat.MidDrops, (LONG)Dropped);
    }
  }
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  if (Taken) {
    GpuLog('I', "preempt: paging resubmission fence %u takes over held paging fence %u: already executed before the preemption, "
           "completed in order without running again", FenceId, Old);
  } else if (Dropped != 0) {
    GpuLog('W', "preempt: new paging fence %u arrived while %lu held paging submission(s) were never resubmitted: dropped (they "
           "were executed once already)", FenceId, Dropped);
  }
  return Taken;
}

// TDR：RestartFromTimeout 把 last completed 推进到 last submitted，并清表（VidSch 已把全部 fence 当完成；之后表项的
// 作业再完成也不会报——表项由作业的引用兜住）+ 撤掉等待中的抢占。Force = TRUE 时不看 SuspendResetPending：TDR 没等到
// RestartFromTimeout 就停用适配器（StopDevice / RemoveDevice / D3 睡眠）时，RkgTdrAbandon 用它把表清掉（不补报完成）。
static VOID
RkgRetireTdrFinish (PGPU_DEVICE Dev, BOOLEAN Restart, BOOLEAN Force)
{
  PRKG_ENGINE Eng = Dev->Eng;
  ULONG       Flushed = 0;
  LONG        Submitted;
  LONG        HeldForReset;
  KIRQL       Irql;

  if (Eng == NULL) {
    return;
  }
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  if (!Restart && !Force && !Eng->SuspendResetPending) {
    KeReleaseSpinLock(&Eng->RetireLock, Irql);
    return;
  }
  Submitted = Dev->LastSubmittedFenceId;
  if (Restart && Submitted != Dev->LastCompletedFenceId) {
    RkgReportDmaCompleted(Dev, (UINT)Submitted);
  }
  while (!IsListEmpty(&Eng->RetireList)) {
    PRKG_FENCE_TRACK T = CONTAINING_RECORD(RemoveHeadList(&Eng->RetireList), RKG_FENCE_TRACK, Link);

    InitializeListHead(&T->Link);
    RkgTrackPut(T);
    Flushed++;
  }
  Eng->RetireCount = 0;
  Eng->SuspendResetPending = FALSE;
  Eng->SuspendResetUntrackedPaging = FALSE;
  Eng->PreemptWaiting = FALSE;
  // 还没取走的抢占请求一并撤掉，并让抢占代数加一：复位前发出、复位后才处理的请求在调度线程的核对处被丢掉，
  // 不会用一个旧 fence 补报 DMA_PREEMPTED（本函数已把最后完成值推到最后提交值）。
  InterlockedExchange(&Eng->PreemptReq, 0);
  InterlockedIncrement(&Eng->PreemptGen);
  // 中途抢占保留的分页包同样作废（VidSch 已把全部 fence 当完成；TDR 后按原 fence 重放的分页包仍执行）
  while (!IsListEmpty(&Eng->HeldPaging)) {
    PRKG_FENCE_TRACK T = CONTAINING_RECORD(RemoveHeadList(&Eng->HeldPaging), RKG_FENCE_TRACK, Link);

    InitializeListHead(&T->Link);
    T->Held = FALSE;
    RkgTrackPut(T);
    InterlockedIncrement(&Eng->WStat.MidDrops);
    Flushed++;
  }
  Eng->HeldPagingCount = 0;
  InterlockedExchangeAdd(&Eng->WStat.TdrFlushed, (LONG)Flushed);
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  HeldForReset = InterlockedExchange(&RkgRetireHeldForReset, 0);
  if (Flushed != 0 && Restart) {
    GpuLog('W', "tdr: retire table flushed (%lu entries, %ld paging fence(s) held for the reset) after reporting fence %ld as "
           "completed", Flushed, HeldForReset, Submitted);
  } else if (Flushed != 0) {
    GpuLog('I', "tdr: device teardown discarded %lu retire entr%s held after a suspend timeout (last submitted fence %ld)",
           Flushed, (Flushed == 1) ? "y" : "ies", Submitted);
  }
}

_Use_decl_annotations_
VOID
RkgRetireTdrRestart (PGPU_DEVICE Dev)
{
  RkgRetireTdrFinish(Dev, TRUE, FALSE);
}

// 停止或移除设备时，复位可能没机会了结挂起超时的提交。系统正在撤下队列，只清退役状态。
_Use_decl_annotations_
VOID
RkgRetireSuspendAbandon (PGPU_DEVICE Dev)
{
  RkgRetireTdrFinish(Dev, FALSE, FALSE);
}

// TDR 没等到 RestartFromTimeout 就停用适配器（RkgTdrAbandon）时系统已把全部 fence 当成完成并撤下队列：表里的项
// （含分页包与中途抢占保留的分页包）在这里释放，不补报完成。RkgRetireSuspendAbandon 只认挂起超时留下的状态，
// 这个入口不看 SuspendResetPending（停用与拆除不会再有 ResetEngine 来清表，表项会留在非分页池里）。
_Use_decl_annotations_
VOID
RkgRetireTdrAbandon (PGPU_DEVICE Dev)
{
  RkgRetireTdrFinish(Dev, FALSE, TRUE);
}

// ---- 中途抢占保留的提交（组的 HeldList；Resubmission 按序认领） ----

// 一次普通提交的执行内容散列（FNV-1a 64，取各子队列 {QueueIndex, StreamAddr, StreamSize, LatestFlush}）。认领时核对"这次重提交就是
// HeldList 头那一个"；同内容的不同包散列相同，靠 VidSch 按原序重提交区分（每上下文 FIFO）。
static ULONG64
RkgSubSig (const RKG_SUB_PRIV *S)
{
  ULONG64 H = 0xCBF29CE484222325ull;
  ULONG64 V[4];
  ULONG   i, k;

  for (i = 0; i < S->QueueCount && i < RKG_MAX_CS_PER_CSG; i++) {
    V[0] = S->Queues[i].QueueIndex;
    V[1] = S->Queues[i].StreamAddr;
    V[2] = S->Queues[i].StreamSize;
    V[3] = S->Queues[i].LatestFlush;
    for (k = 0; k < 4; k++) {
      H = (H ^ V[k]) * 0x100000001B3ull;
    }
  }
  return H ^ S->QueueCount;
}

// SchedLock 下，在终止组、改动作业和挂起记录之前封住节点 0 的上报。抢占已切下但未应答的包仍在系统队列里；
// 轮转等挂起则在退役表里找该组的未完成包，空闲换出失败不必等 TDR。
_Use_decl_annotations_
BOOLEAN
RkgRetireSuspendTimeoutLocked (PRKG_ENGINE Eng, RKG_GROUP *G, BOOLEAN Preempt)
{
  PGPU_DEVICE Dev = Eng->Dev;
  BOOLEAN     Outstanding = FALSE;
  PLIST_ENTRY E;
  KIRQL       Irql;

  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  if (Dev->LastSubmittedFenceId != Dev->LastCompletedFenceId) {
    Outstanding = (BOOLEAN)(Preempt && Eng->PreemptWaiting && G->HeldCount != 0);
    for (E = Eng->RetireList.Flink; !Outstanding && E != &Eng->RetireList; E = E->Flink) {
      PRKG_FENCE_TRACK T = CONTAINING_RECORD(E, RKG_FENCE_TRACK, Link);

      Outstanding = (BOOLEAN)(T->Group == G && T->GroupHandle == G->Handle && T->Remaining != 0);
    }
    if (Outstanding) {
      Eng->SuspendResetPending = TRUE;
    }
  }
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  return Outstanding;
}

_Use_decl_annotations_
VOID
RkgGroupHeldDropLocked (PRKG_ENGINE Eng, RKG_GROUP *G, CHAR Level, PCSTR Why)
{
  UINT  First = 0, Last = 0;
  ULONG N = 0;

  while (!IsListEmpty(&G->HeldList)) {
    PRKG_FENCE_TRACK T = CONTAINING_RECORD(RemoveHeadList(&G->HeldList), RKG_FENCE_TRACK, Link);

    InitializeListHead(&T->Link);
    T->Held = FALSE;                                 // 作业仍然运行完（待发的不再被挡）/ 随组终止带错完成；不在退役表里，fence 不报
    if (T->Fault == RKG_TRACK_FAULT_PAGE) {
      // 带页错误的保留项没等到可报的号：原号已不在系统的硬件队列里，报了就是 0x119 子类型 1，只写日志
      GpuLog('W', "pagefault: held fence %u of wddm group %u (context %p, process %p) carried a page fault at va %llx: "
             "released without DMA_PAGE_FAULTED (%s)", T->FenceId, G->Handle, G->SchedLogContext, T->Process, T->FaultVa, Why);
    } else if (T->Fault == RKG_TRACK_FAULT_KILL) {
      GpuLog('W', "killed: held fence %u of wddm group %u (context %p, process %p) carried the group-kill error (%s): "
             "released without DMA_PAGE_FAULTED (%s)", T->FenceId, G->Handle, G->SchedLogContext, T->Process,
             RkgKillCauseName((RKG_KILL_CAUSE)T->FaultLevel), Why);
    }
    First = (N == 0) ? T->FenceId : First;
    Last = T->FenceId;
    N++;
    RkgTrackPut(T);                                  // 保留时接过来的"表"引用
  }
  G->HeldCount = 0;
  if (N != 0) {
    InterlockedExchangeAdd(&Eng->WStat.MidDrops, (LONG)N);
    GpuLog(Level, "preempt: wddm group %u: %lu held submission(s) (original fence %u..%u) dropped: %s", G->Handle, N, First, Last, Why);
  }
}

_Use_decl_annotations_
VOID
RkgGroupPfNextDropLocked (RKG_GROUP *G, PCSTR Why)
{
  if (!G->PfNext.Valid) {
    return;
  }
  // 没等到下一次提交：原号不在系统的硬件队列里，没有可报的号，只写日志
  if (G->PfNext.Kind == RKG_TRACK_FAULT_KILL) {
    GpuLog('W', "killed: wddm group %u (context %p, process %p) carried the group-kill error (%s) for the next submission of "
           "the context: released without DMA_PAGE_FAULTED (%s)", G->Handle, G->SchedLogContext, G->PfNext.Process,
           RkgKillCauseName((RKG_KILL_CAUSE)G->PfNext.Level), Why);
  } else {
    GpuLog('W', "pagefault: fence %u of wddm group %u (context %p, process %p) carried a page fault at va %llx for the next "
           "submission of the context: released without DMA_PAGE_FAULTED (%s)", G->PfNext.FromFence, G->Handle,
           G->SchedLogContext, G->PfNext.Process, G->PfNext.Va, Why);
  }
  RtlZeroMemory(&G->PfNext, sizeof(G->PfNext));
}

// 组的保留项要整表放弃、而其中有带页错误或杀组故障的项时（RkgTrackFaultFollows），把第一份故障载荷改记到组上，交给
// 这个上下文的下一次提交（它的包在系统的硬件队列里），并清掉那一项的故障，免得放弃时再记一行"不上报"。组上已有一条
// 时不覆盖。SchedLock（内部取 RetireLock）。
static VOID
RkgGroupHeldFaultToNextLocked (PRKG_ENGINE Eng, RKG_GROUP *G)
{
  PLIST_ENTRY E;
  KIRQL       Irql;

  if (G->PfNext.Valid) {
    return;
  }
  for (E = G->HeldList.Flink; E != &G->HeldList; E = E->Flink) {
    PRKG_FENCE_TRACK T = CONTAINING_RECORD(E, RKG_FENCE_TRACK, Link);

    if (!RkgTrackFaultFollows(T->Fault)) {
      continue;
    }
    KeAcquireSpinLock(&Eng->RetireLock, &Irql);
    G->PfNext.Valid = TRUE;
    G->PfNext.Kind = T->Fault;
    G->PfNext.FromFence = T->FenceId;
    G->PfNext.Process = T->Process;
    G->PfNext.Va = T->FaultVa;
    G->PfNext.Flags = T->FaultFlags;
    G->PfNext.Level = T->FaultLevel;
    T->Fault = RKG_TRACK_FAULT_NONE;
    KeReleaseSpinLock(&Eng->RetireLock, Irql);
    return;
  }
}

// 这次提交的退役项 T（号 FenceId，还没进退役表）接过组上记给下一次提交的故障（页错误或杀组）：T 换上故障载荷，到表头
// 时按 FenceId 报 DMA_PAGE_FAULTED（这个号在系统的硬件队列里）。接不接只照 pfplan.h 的 RkgPfNextTake。SchedLock（内部
// 取 RetireLock）。
static VOID
RkgPfNextTakeLocked (PRKG_ENGINE Eng, RKG_GROUP *G, PRKG_FENCE_TRACK T, UINT FenceId)
{
  RKG_PF_CARRY C = G->PfNext;

  if (RkgPfNextTake(C.Valid ? 1u : 0u, (T->Fault != RKG_TRACK_FAULT_NONE) ? 1u : 0u) == 0u) {
    return;
  }
  RtlZeroMemory(&G->PfNext, sizeof(G->PfNext));
  RkgTrackSetFault(Eng, T, C.Kind, C.Process, C.Va, C.Flags, C.Level);
  T->PfSource = RKG_PF_SRC_NEXT;                     // 项还没进退役表，没有别的读者
  T->PfFromFence = C.FromFence;
  if (C.Kind == RKG_TRACK_FAULT_KILL) {
    GpuLog('W', "killed: fence %u of wddm group %u (context %p) takes over the group-kill error (%s): DMA_PAGE_FAULTED goes "
           "out with fence %u when every earlier fence has completed", FenceId, G->Handle, G->SchedLogContext,
           RkgKillCauseName((RKG_KILL_CAUSE)C.Level), FenceId);
  } else {
    GpuLog('W', "pagefault: fence %u of wddm group %u (context %p) takes over the page fault at va %llx of fence %u: "
           "DMA_PAGE_FAULTED goes out with fence %u when every earlier fence has completed", FenceId, G->Handle,
           G->SchedLogContext, C.Va, C.FromFence, FenceId);
  }
}

// 链表（队列 Pending / InFlight）里属于表项 T 的作业改记 fence id。SchedLock
static VOID
RkgJobsSetFence (PLIST_ENTRY Head, PRKG_FENCE_TRACK T, UINT FenceId)
{
  PLIST_ENTRY E;

  for (E = Head->Flink; E != Head; E = E->Flink) {
    RKG_JOB *J = CONTAINING_RECORD(E, RKG_JOB, Link);

    if (J->Track == T) {
      J->SubmissionFenceId = FenceId;
    }
  }
}

// Resubmission 认领：VidSch 按原序重提交被抢占的包，非分页包换新的 fence id（gpu-preemption.md："Nonpaging commands will be
// resubmitted with newly assigned fence IDs"），组 HeldList 头就是这次重提交对应的原
// 提交。散列对上 → 原表项换上新 fence id、回到退役表尾，作业原地不动：未完成的随组 RESUME 从挂起处继续、待发的不再被挡仍然推入、
// 早已完成的当场按序报完成——不建新作业、不写环，同一个包只执行一次。返回 TRUE = 已认领。没有保留的 → FALSE
// （调用者按新包处理）；散列对不上 → 保留的全部放弃（'W'），FALSE。HwGate 共享 → SchedLock → RetireLock。
// 被判死（不能再收活）而没销毁的组：组终止时带页错误的保留项留着（group.c 的 RkgGroupTermPostLocked），照同一个对应关系
// 认领——项换上新号进退役表，作业已带错完成，不再执行；带故障的项到表头时按新号报 DMA_PAGE_FAULTED（新号在系统的硬件
// 队列里）。散列对不上时，保留项里的第一份页错误改记到组上（RkgGroupHeldFaultToNextLocked），由调用者新建的这次提交接过。
// 认领到的项自己没带故障而组上记着给下一次提交的页错误时，由它接过（RkgPfNextTakeLocked）。
static BOOLEAN
RkgWddmReclaim (PGPU_DEVICE Dev, RKG_GROUP *G, ULONG64 Sig, UINT FenceId)
{
  PRKG_ENGINE      Eng = Dev->Eng;
  PRKG_FENCE_TRACK T = NULL;
  PCSTR            What = NULL;
  UINT             Old = 0;
  ULONG            Left = 0, q;
  BOOLEAN          Accept, Mismatch = FALSE, Faulted = FALSE, Moved = FALSE;
  BOOLEAN          OnSlot;                           // 认领时组还在槽上：抢占没有挂起它，未完成作业一直在执行
  ULONG64          FaultVa = 0;
  LONG             FaultKind = RKG_TRACK_FAULT_NONE; // 认领到的项带的故障种类（日志用）；Moved 时是改记到组上的种类
  ULONG            FaultLevel = 0;
  KIRQL            Irql;

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Accept = RkgGroupCanAccept(G);
  OnSlot = (BOOLEAN)(G->Slot >= 0);
  if (!G->Destroyed && !IsListEmpty(&G->HeldList)) {
    T = CONTAINING_RECORD(G->HeldList.Flink, RKG_FENCE_TRACK, Link);
    Old = T->FenceId;
    if (T->Sig != Sig) {
      T = NULL;
      Mismatch = TRUE;
      RkgGroupHeldFaultToNextLocked(Eng, G);
      Moved = G->PfNext.Valid;
      FaultKind = G->PfNext.Kind;
      RkgGroupHeldDropLocked(Eng, G, 'W', "resubmission does not match the oldest held submission");
    } else {
      Faulted = RkgTrackFaultFollows(T->Fault);
      FaultKind = T->Fault;
      FaultVa = T->FaultVa;
      FaultLevel = T->FaultLevel;
      What = !Accept ? ((T->Remaining == 0) ? "the group can no longer run: completes in order without running"
                                            : "the group can no longer run: completes when its jobs are failed")
           : (T->Remaining == 0) ? "already executed: completes in order without running again"
           : (T->Started != 0) ? (OnSlot ? "partially executed: the group stayed on its CSG slot and keeps running"
                                         : "partially executed: the group resumes where it was suspended")
                               : "never started: pushed normally";
      if (T->Remaining == 0) {
        InterlockedIncrement(&Eng->WStat.MidSkips);
      }
      RemoveEntryList(&T->Link);
      G->HeldCount--;
      Left = G->HeldCount;
      T->Held = FALSE;
      for (q = 0; q < G->QueueCount; q++) {          // 还没完成的作业改记新 fence（推入日志、页错误上报的肇事包都取它）
        RkgJobsSetFence(&G->Queues[q]->InFlight, T, FenceId);
        RkgJobsSetFence(&G->Queues[q]->Pending, T, FenceId);
      }
      if (Faulted) {
        T->PfSource = RKG_PF_SRC_CLAIM;              // 上报行写出号的来源；项不在任何表上，没有别的读者
        T->PfFromFence = Old;
      } else {
        RkgPfNextTakeLocked(Eng, G, T, FenceId);
      }
      KeAcquireSpinLock(&Eng->RetireLock, &Irql);
      T->FenceId = FenceId;
      RkgNoteSubmittedLocked(Dev, FenceId);
      RkgRetireAppendLocked(Eng, T);                 // 保留时接过来的"表"引用随项回到表里
      KeReleaseSpinLock(&Eng->RetireLock, Irql);
      InterlockedIncrement(&Eng->WStat.MidResubmits);
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (T == NULL) {
    if (Accept && !Mismatch) {
      GpuLog('W', "preempt: resubmission fence %u on wddm group %u: nothing held for it, queued as a new submission", FenceId, G->Handle);
    } else if (Mismatch) {
      GpuLog('W', "preempt: resubmission fence %u on wddm group %u does not match held fence %u (signature): queued as a new "
             "submission%s%s", FenceId, G->Handle, Old, Moved ? " that takes over the " : "", Moved ? RkgCarryWhat(FaultKind) : "");
    }
    return FALSE;
  }
  GpuLog('I', "preempt: resubmission fence %u on wddm group %u takes over held fence %u (%s); %lu still held, no new job, ring not "
         "rewritten", FenceId, G->Handle, Old, What, Left);
  if (Faulted && FaultKind == RKG_TRACK_FAULT_KILL) {
    GpuLog('W', "killed: held fence %u of wddm group %u carried the group-kill error (%s): resubmitted as fence %u, "
           "DMA_PAGE_FAULTED goes out with fence %u when every earlier fence has completed", Old, G->Handle,
           RkgKillCauseName((RKG_KILL_CAUSE)FaultLevel), FenceId, FenceId);
  } else if (Faulted) {
    GpuLog('W', "pagefault: held fence %u of wddm group %u carried a page fault at va %llx: resubmitted as fence %u, "
           "DMA_PAGE_FAULTED goes out with fence %u when every earlier fence has completed", Old, G->Handle, FaultVa,
           FenceId, FenceId);
  }
  RkgRetireAdvance(Dev);                             // 早已完成的项当场按序报
  RkgEngineWake(Eng, RKG_WAKE_SUBMIT);               // 调度线程：RESUME 冻结的组 / 推入不再被挡的待发作业
  return TRUE;
}

// 提交前快照（Parameters\PfPreRead），定义在 CS 致命错误转储一节
_IRQL_requires_(PASSIVE_LEVEL) static VOID RkgPfPreSnap(PRKG_ENGINE Eng, RKG_GROUP *G, const RKG_SUB_PRIV *S, UINT FenceId);

// ---- WDDM 普通提交（提交 DDI 内的流程；HwGate 共享 → SchedLock） ----
// Resubmission 先 RkgWddmReclaim 认领保留的原提交；新提交（非 Resubmission）到来时组里还有保留的 → VidSch
// 不会再按序重提交它们，放弃（'W'：作业仍然运行完，fence 不报）；其中带页错误的项把故障改记到组上。组上记着给下一次
// 提交的页错误时由本次提交接过，按本次的新号上报。表项记组（弱指针 + 编号）与内容散列，给中途抢占切点用。
_Use_decl_annotations_
NTSTATUS
RkgWddmSubmit (PGPU_DEVICE Dev, RKG_GROUP *G, const RKG_SUB_PRIV *S, UINT FenceId, BOOLEAN Resubmission)
{
  PRKG_ENGINE      Eng = Dev->Eng;
  RKG_JOB_X       *Jobs[RKG_MAX_CS_PER_CSG];
  PRKG_FENCE_TRACK T;
  ULONG            N = S->QueueCount;
  ULONG            QMask = 0;
  ULONG            i;
  BOOLEAN          Accept;
  BOOLEAN          Pushed = FALSE;
  LONG             Slot;
  ULONG            Route;                            // RkgPsSubmitRoute 的结果
  KIRQL            Irql;
  ULONG64          Sig = RkgSubSig(S);

  // 冷丢失的旧组不认领保留的提交（终止时已作废），一律走下面的仅通知路。
  if (Resubmission && !G->ColdLost && RkgWddmReclaim(Dev, G, Sig, FenceId)) {
    return STATUS_SUCCESS;                           // 认领到保留的原提交（原作业继续，本次不建作业）
  }
  RtlZeroMemory(Jobs, sizeof(Jobs));
  T = RkgTrackAlloc(FenceId, (LONG)N, FALSE);
  if (T == NULL) {
    return STATUS_NO_MEMORY;
  }
  T->Group = G;                                      // 中途抢占切点按组扣项（弱指针 + 单调编号认组）
  T->GroupHandle = G->Handle;
  T->Sig = Sig;
  for (i = 0; i < N; i++) {
    Jobs[i] = (RKG_JOB_X *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(RKG_JOB_X), RKG_POOL_TAG);   // 已清零
    if (Jobs[i] == NULL) {
      while (i-- > 0) {
        ExFreePoolWithTag(Jobs[i], RKG_POOL_TAG);
      }
      ExFreePoolWithTag(T, RKG_POOL_TAG);
      return STATUS_NO_MEMORY;
    }
  }
  for (i = 0; i < N; i++) {
    RKG_JOB              *J = &Jobs[i]->J;
    const RKG_SUB_QUEUE  *Sq = &S->Queues[i];

    J->Ref = 1;
    RkgGroupGet(G);                                  // 作业持一个组引用（RkgJobFree 放）
    J->Group = G;
    J->Queue = G->Queues[Sq->QueueIndex];            // QueueIndex < QueueCount 已由调用者校验
    J->StreamAddr = Sq->StreamAddr;
    J->StreamSize = Sq->StreamSize;
    J->LatestFlush = Sq->LatestFlush;
    J->Empty = (BOOLEAN)(Sq->StreamSize == 0);
    J->SubmissionFenceId = FenceId;
    J->Track = T;                                    // 作业持 T 的一个引用（RkgTrackAlloc 已按 N 计）
    InitializeListHead(&J->Link);
    QMask |= 1u << Sq->QueueIndex;
  }
  InterlockedExchangeAdd(&Eng->WStat.Jobs, (LONG)N);
  // 提交前快照（诊断开关，缺省关；关时只多这一次判断）。放在取 HwGate 与 SchedLock 之前：作业尚未入队，门铃寄存器尚未写入。
  // 这里是 PASSIVE、不持驱动锁：调用链是 DxgkDdiSubmitCommandVirtual（d3dkmddi.h 标 _IRQL_requires_(PASSIVE_LEVEL)）
  // → ddi.c 的 RkgSubmitUser（只有不走到这里的空包分支持 PagingLock）→ 本函数。读物理内存的
  // MmCopyMemory 只能在 PASSIVE，在 SchedLock 下读会拖住调度线程。
  if (Eng->PfPreRead != 0) {
    RkgPfPreSnap(Eng, G, S, FenceId);
  }

  // 先取 HwGate 共享，再拿 SchedLock 做入队与退役表的簿记
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Accept = (BOOLEAN)(RkgGroupCanAccept(G) && !G->ColdLost);   // 冷丢失的旧组不再收活（提交只登记、不执行）
  if (G->ColdLost) {
    RkgTrackColdLost(Eng, T, G);                     // 表项在上报时改走冷丢失故障通道
  }
  if (!Resubmission && G->HeldCount != 0) {          // VidSch 未按序重提交保留的就交来新包：它们不会再被认领
    // 保留项里带页错误的（被判死的组留着等重提交的项）：故障改记到组上，下面由这次提交接过，它的包在系统的硬件队列里
    RkgGroupHeldFaultToNextLocked(Eng, G);
    RkgGroupHeldDropLocked(Eng, G, 'W', "a new submission arrived before the held ones were resubmitted");
  }
  RkgPfNextTakeLocked(Eng, G, T, FenceId);           // 本项还没进表；冷丢失已先记上时不接（只报先记的一种）
  // 表尾追加放在 SchedLock 里：抢占摘项（SchedLock → RetireLock）看到的表与各队列 Pending 一致
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  RkgNoteSubmittedLocked(Dev, FenceId);
  RkgRetireAppendLocked(Eng, T);
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  if (Accept) {
    // 一次提交的各个子队列作业用同一个刷新号（上游的用户态每次提交读一次）。用户态自己给了非 0 的号时不动。
    ULONG FlushId = RkgFlushIdSampleLocked(Eng, Eng->FlushIdMode, 0);

    // 记下 CS 1 非空作业的入队序号，并在 JobFlushCleanMask 高位打开时为失效其它缓存的非片元作业算等 CS 1 的同步点。
    if (N <= RKG_MAX_CS_PER_CSG && G->QueueCount > JS_FRAG_QUEUE_INDEX && G->Queues[JS_FRAG_QUEUE_INDEX] != NULL) {
      CSF_U32             QIdx[RKG_MAX_CS_PER_CSG];
      CSF_U32             NonEmpty[RKG_MAX_CS_PER_CSG];
      JS_SUBMIT_WAIT_ITEM WaitPlan[RKG_MAX_CS_PER_CSG];

      RtlZeroMemory(QIdx, sizeof(QIdx));
      RtlZeroMemory(NonEmpty, sizeof(NonEmpty));
      RtlZeroMemory(WaitPlan, sizeof(WaitPlan));
      for (i = 0; i < N; i++) {
        QIdx[i] = S->Queues[i].QueueIndex;
        NonEmpty[i] = (S->Queues[i].StreamSize != 0) ? 1u : 0u;
      }
      JsPlanSubmitFragWait(QIdx, NonEmpty, N, Eng->JobFlushOp, Eng->JobFlushCleanMask,
                           &G->Queues[JS_FRAG_QUEUE_INDEX]->EnqueuedSeqno, WaitPlan);
      for (i = 0; i < N; i++) {
        Jobs[i]->J.WaitFragSeqno = WaitPlan[i].WaitFragSeqno;
        Jobs[i]->J.WaitFragForceFlush = (BOOLEAN)(WaitPlan[i].ForceFlush != 0u);
      }
    }
    for (i = 0; i < N; i++) {
      if (Jobs[i]->J.LatestFlush == 0) {
        Jobs[i]->J.LatestFlush = FlushId;
      }
      RkgJobLinkTail(&Jobs[i]->J.Queue->Pending, &Jobs[i]->J, RKG_JOB_OWNER_QUEUE);
      InterlockedIncrement64(&Eng->JobsSubmitted);
    }
    // 已绑槽、引擎可用、没有待处理的抢占（抢占待处理期间只入队不上环）、没有在等 CSG 的挂起 ack → 就地推入；
    // 否则等调度线程（绑槽 / 推入）。Faulted 的引擎不推（固件可能已无响应）：留 Pending 等 TDR。
    // 已挂起、挂起等在 ack 期间同样只入队
    Route = RkgPsSubmitRoute((uint32_t)Eng->State, (Eng->Faulted != 0) ? 1u : 0u,
                             (G->Slot >= 0 && RkgSchedHwOk(Eng) && Eng->PreemptReq == 0 && !RkgGroupSuspRequested(G)) ? 1u : 0u);
    if (Route == RKG_PS_SUB_PUSH) {
      for (i = 0; i < G->QueueCount; i++) {
        if (QMask & (1u << i)) {
          RkgQueuePushLocked(Eng, G->Queues[i]);
        }
      }
      Pushed = TRUE;
    }
    InterlockedIncrement(&Eng->WStat.Submits);
  } else {
    for (i = 0; i < N; i++) {
      RkgJobFree(Eng, &Jobs[i]->J);                  // 退役表项按 STATUS_CANCELLED 完成：fence 仍然按序报（节点不卡）
    }
    if (!G->ColdLost) {
      InterlockedIncrement(&Eng->WStat.SubmitDead);  // 冷丢失的提交只在下面写日志处计一次（ColdSubmits）
    }
  }
  Slot = G->Slot;
  if (Accept && Slot < 0 && Eng->State == RKGPU_ENGINE_READY) {
    // 作业进了不在槽上的组：记下开始等绑槽的时刻；还没有发布值时发布这个组并布置看护定时器，绑槽不依赖调度线程
    // 自己算出的等待超时或下一次提交。在 SchedLock 下做，与 BindWaiting 的重新发布有先后，不会留下过期的值。
    if (RkgGroupOffSlotWaitStart(G, GpuNow100ns())) {
      InterlockedIncrement(&Eng->WStat.OffSlotSubmits);   // 一笔提交落在不在槽的组上（先计次数，等回槽再计时长）
    }
    if (InterlockedCompareExchange64(&Eng->BindWatchSince, 0, 0) == 0) {
      RkgBindWatchPublish(Eng, G->Handle, G->UnboundSince);
    } else {
      RkgBindWatchArm(Eng, (ULONG64)RKG_BIND_WATCH_MS * 10000u);   // 已有更早的组在等：只确保定时器在跑
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (!Accept && G->ColdLost) {
    // 冷丢失的旧组：上下文状态随冷重装丢了，作业不执行。这次提交本身没有出错，返返回 STATUS_SUCCESS；失效经退役表的冷丢失故障
    // 上报传给用户态。上面分配失败时回的 STATUS_NO_MEMORY 是提交本身的失败，与这里无关。
    LONG nth = InterlockedIncrement(&Eng->WStat.ColdSubmits);

    GpuLog(nth <= 8 ? 'W' : 'D', "submit: fence %u on wddm group %u: the context was lost in the cold power cycle (state %u); "
           "%lu job(s) not executed, reported as a fault (cold submit #%ld)", FenceId, G->Handle, G->State, N, nth);
  } else if (!Accept) {
    GpuLog('W', "submit: fence %u on wddm group %u: group cannot take work any more (state %u destroyed %u timedout %u fatal %u); "
           "%lu job(s) cancelled, fence retires in order", FenceId, G->Handle, G->State, G->Destroyed, G->Timedout, G->Fatal, N);
  } else if (Eng->State == RKGPU_ENGINE_SUSPENDED) {
    // 已挂起时到达的提交仍入队、不报错；恢复后调度线程绑回组再推。第一次与之后每 64 次记一行
    LONG n = InterlockedIncrement(&Eng->WStat.PsSubmits);

    if (n == 1 || (n & 0x3F) == 0) {
      GpuLog('I', "submit: engine suspended: fence %u on wddm group %u queued for resume (%lu job(s), %ld such submits)",
             FenceId, G->Handle, N, n);
    }
  } else if (Slot < 0) {
    GpuLog('D', "submit: fence %u on wddm group %u queued (not bound yet; the scheduler binds it once the reservation is linked "
           "and the root table is known)", FenceId, G->Handle);
  } else {
    GpuLog('D', "submit: fence %u on wddm group %u queued on CSG %ld%s", FenceId, G->Handle, Slot,
           Pushed ? " (pushed in place)" : " (push left to the scheduler)");
  }
  // 运行时电源：作业到了，空闲计时器取消；F1 期间（引擎因断电而挂起）受理的作业已入队，置"要打开"，上电后由调度线程
  // 绑回再推。RtpmOff 在作业入队之后读：与下电一侧"先置 RtpmOff、后复核忙"配对（gpu_rtpm.c 的 gpuRtpmRun）
  RkgGpuRtpmIdleCancel(Dev);
  if (Accept && InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) {
    RkgGpuRtpmSubmitInF1(Dev, "kernel-mode submit");
  }
  RkgRetireAdvance(Dev);
  RkgEngineWake(Eng, RKG_WAKE_SUBMIT);
  return STATUS_SUCCESS;
}

// ---- 硬件队列的提交（SubmitCommandToHwQueue → 作业 → 待发表 → 调度线程） ----
// 提交入口 SubmitCommandToHwQueue 在 DISPATCH 调用，所以这条路径只用自旋锁与原子操作：判定是纯函数、作业对象用 NonPaged
// 池、入队仅取 RKG_HWQ.SubLock 并叫醒调度线程；SchedLock（KMUTEX）与退役表、待发链都归调度线程。拉下来的作业走
// 现有推入路径（RkgQueuePushLocked 写环、写门铃寄存器），完成时按队列顺序推进度栅栏（RkgJobRetire）。

// 与 hwq.c 的 RkgHwqRejectGate 同一条规则：每种原因第一次写全，之后只计数，每 64 次重报一行。调用方给的原因
// 各自一个计数器，所以另一种原因第一次出现时照样写全。
static BOOLEAN
RkgHwqSubRejectGate (volatile LONG *Seen, _In_z_ PCSTR Short)
{
  LONG N = InterlockedIncrement(Seen);

  if (N == 1) {
    return TRUE;
  }
  if (N % 64 == 0) {
    GpuLog('W', "hwq: same submission rejection, total %ld: %s", N, Short);
  }
  return FALSE;
}

// 系统上下文队列的提交（没有任务组，提交由 CPU 执行分页命令表）。计数按具体原因分开，互不吞掉首次日志。
static LONG RkgHwqSysSubmits;    // 收下的提交（日志限频）
static LONG RkgHwqSysStaleDrops; // 复位窗口里丢弃的系统已作废提交（日志限次）
static LONG RkgHwqRejSysOwner;   // 归属种类不认识
static LONG RkgHwqRejSysFenceVa; // 进度栅栏 CPU VA 不合格
static LONG RkgHwqRejSysFenceId; // 进度栅栏号为 0
static LONG RkgHwqRejSysPrivRead; // 私有命令表不可读
static LONG RkgHwqRejSysPrivSize; // 私有命令表超过 64 KiB
static LONG RkgHwqRejSysMemTable; // 命令表副本分配失败
static LONG RkgHwqRejSysMemJob;  // 作业分配失败
static LONG RkgHwqSysFenceTries; // 完成路径补建映射的次数（日志限频）

// 把记账值抬到 Value（只增不减）。字段只由提交与执行路径写，读者只需单调值。
static VOID
RkgHwqRaise64 (volatile LONG64 *Field, ULONG64 Value)
{
  LONG64 Cur;

  for (;;) {
    Cur = InterlockedCompareExchange64(Field, 0, 0);
    if ((ULONG64)Cur >= Value) {
      return;
    }
    if (InterlockedCompareExchange64(Field, (LONG64)Value, Cur) == Cur) {
      return;
    }
  }
}

// 系统上下文队列的栅栏写地址。FenceMapVa 已有就返返回它；还没有（建队列时 CPU 映射为空且当时页表没描述
// 栅栏页）就在这里补建。PASSIVE、调用方持 SysRunLock（补建要 MmCopyMemory 读分页进程的表页；SysRunLock 是 KMUTEX，
// 持锁等待与 PagingLock 下的既有做法同类）。建成之后 FencePending 清 0，之后的提交在判定时就取得写地址。
// 仍失败返回 NULL 并限频记一行：这笔提交的栅栏不写，系统等不到会 TDR，但日志写明了原因。
static PVOID
RkgHwqSysFenceResolve (PRKG_HWQ W)
{
  PRKG_PROCESS P = (W->Device != NULL) ? (PRKG_PROCESS)W->Device->hKmdProcess : NULL;
  PVOID        Va;
  PMDL         Mdl = NULL;
  ULONG64      Pa = 0;
  PCSTR        Why = NULL;

  if (W->FenceMapVa != NULL || W->FencePending == 0) {
    return (PVOID)W->FenceMapVa;                     // 没有待补建的队列：原样回（NULL 就是真没有）
  }
  Va = RkgPagingFenceMap(P, W->ProgressFenceGpuVa, &Mdl, &Pa, &Why);
  if (Va == NULL) {
    LONG Nth = InterlockedIncrement(&RkgHwqSysFenceTries);

    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog((Nth <= 8) ? 'W' : 'D', "hwq: system context hw queue %p: progress fence gpu va %llx still not mapped: %s "
             "(retry #%ld)", W, W->ProgressFenceGpuVa, Why, Nth);
    }
    return NULL;
  }
  W->FenceMapVa = Va;
  W->FenceMdl = Mdl;
  W->FencePending = 0;
  GpuLog('I', "hwq: system context hw queue %p: progress fence gpu va %llx mapped by the driver's page tables "
         "(page pa %llx) to %p", W, W->ProgressFenceGpuVa, Pa, Va);
  return Va;
}

// ---- GDI 空上下文上的硬件队列（没有任务组，提交执行 blt/fill 记录） ----
// 板上 dwm 的 GDI 上下文以 flags 0x16 建出，系统随后为它建硬件队列，建队列入参全零（dxgkrnl.sys 的反汇编结论）。
// 它的提交与系统队列共用待发表、SysRunLock 与"PASSIVE 内联 / 更高 IRQL 暂存"框架，但执行的是
// 私有数据里的至多一条 blt/fill 记录（RkgSubmitNull 的判定），绝不执行分页命令表：分页进程的页表不属于 GDI 进程。
static LONG RkgHwqGdiSubmits;      // 收下的 GDI 队列提交（日志限频）
static LONG RkgHwqGdiRuns;         // 执行完的 GDI 提交（日志限频）
static LONG RkgHwqRejGdiFenceVa;   // 进度栅栏写地址不合格
static LONG RkgHwqRejGdiFenceId;   // 进度栅栏号为 0
static LONG RkgHwqRejGdiPrivSize;  // 私有数据超过 64 KiB
static LONG RkgHwqRejGdiPrivRead;  // 私有数据不可读
static LONG RkgHwqRejGdiMemTable;  // 私有数据副本分配失败
static LONG RkgHwqRejGdiMemJob;    // 作业分配失败

// 私有数据的头 4 字节（'DBLT' 判定与日志用）。读不到按 0 处理：没有可执行的记录。
static ULONG
RkgHwqGdiHead (PVOID Priv, ULONG Bytes)
{
  ULONG Head = 0;

  if (Priv != NULL && Bytes >= sizeof(ULONG)) {
    __try {
      RtlCopyMemory(&Head, Priv, sizeof(Head));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Head = 0;
    }
  }
  return Head;
}

// 一条提交执行完后给日志的结论。拒绝（执行失败）与无操作要能分清。
static PCSTR
RkgHwqGdiOutcome (uint32_t Plan, ULONG Executed)
{
  if (Plan == RKG_HWQ_GDI_EXEC) {
    return (Executed != 0) ? "blt record executed" : "blt record rejected by the executor, nothing else to execute";
  }
  if (Plan == RKG_HWQ_GDI_SKIP_SHORT || Plan == RKG_HWQ_GDI_SKIP_SIZE) {
    return "nothing to execute on the GDI queue (the 'DBLT' record is incomplete, reason in the gdi submit line)";
  }
  return "nothing to execute on the GDI queue";
}

// 执行这个队列上已经排队的 GDI 提交（PASSIVE；调用方持 SysRunLock；本函数自己拿 PagingLock）。返回执行的提交数。
// 同一队列按提交顺序执行，执行完才写进度值。
static ULONG
RkgHwqRunGdiQueue (PRKG_ENGINE Eng, PRKG_HWQ W)
{
  PGPU_DEVICE Dev = Eng->Dev;
  LIST_ENTRY  Batch;
  KIRQL       Irql;
  ULONG       Done = 0;

  InitializeListHead(&Batch);
  KeAcquireSpinLock(&W->SubLock, &Irql);
  while (!IsListEmpty(&W->Subs)) {
    RKG_JOB *J = RkgJobTakeHead(&W->Subs, RKG_JOB_OWNER_BATCH);

    InsertTailList(&Batch, &J->Link);
  }
  InterlockedExchange(&W->Staged, 0);
  KeReleaseSpinLock(&W->SubLock, Irql);
  if (IsListEmpty(&Batch)) {
    return 0;
  }
  while (!IsListEmpty(&Batch)) {
    RKG_JOB   *J = RkgJobTakeHead(&Batch, RKG_JOB_OWNER_BATCH);
    RKG_JOB_X *X = CONTAINING_RECORD(J, RKG_JOB_X, J);
    uint32_t   Plan = RKG_HWQ_GDI_NOP;
    ULONG      Executed;
    LONG       Nth;

    RkgLockAcquire(&Dev->PagingLock);
    Executed = RkgHwqExecGdiRecord(Dev, W, "gdi hw queue", X->SysPrivCopy, X->SysPrivBytes, (ULONG)X->HwProgressValue,
                                   &Plan);
    RkgLockRelease(&Dev->PagingLock);
    RkgHwqRaise64(&W->LastExecutedValue, X->HwProgressValue);    // 执行完才记账（收口按它判断漏报）
    (VOID)RkgHwqProgressSignal(Dev, X->HwProgressCpuVa, X->HwProgressValue, STATUS_SUCCESS);
    Nth = InterlockedIncrement(&RkgHwqGdiRuns);
    if (Nth <= 32) {
      GpuLog((Plan == RKG_HWQ_GDI_EXEC && Executed == 0) ? 'W' : 'D',
             "hwq: gdi queue %p: staged submission fence %llu dma %llx+%u private %u bytes: %s (gdi run #%ld)", W,
             X->HwProgressValue, J->StreamAddr, J->StreamSize, X->SysPrivBytes,
             RkgHwqGdiOutcome(Plan, Executed), Nth);
    }
    J->Owner = RKG_JOB_OWNER_NONE;                   // 离开本地批，之后不再被任何路径摘链
    RkgJobFree(Eng, J);
    Done++;
  }
  return Done;
}

// hwq.c 的 RkgDxgkSubmitCommandToHwQueue 调（≤ DISPATCH；入参已判定，FenceCpuVa 是进度栅栏的写地址）。
// PASSIVE 当场执行，更高 IRQL 把私有数据拷一份后交给调度线程。两种路都保持同一队列的完成顺序：内联先执行队列上
// 更早排队的提交。私有数据：至多一条 RKG_DISP_BLT_REC，随后是 SignalMonitoredFence 的写栅栏记录；执行端是 ddi.c 的
// RkgHwqExecGdiRecord（与空上下文的 RkgSubmitNull 共用）。
static NTSTATUS
RkgHwqSubmitToGdiQueue (PGPU_DEVICE Dev, PRKG_HWQ W, const DXGKARG_SUBMITCOMMANDTOHWQUEUE *A, PVOID FenceCpuVa)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  uint32_t    Route = RkgHwqSysSubmitRoute(W->OwnerKind, (KeGetCurrentIrql() == PASSIVE_LEVEL) ? 1u : 0u);
  LONG        Nth;

  if (Route == RKG_HWQ_SYSSUB_INLINE) {
    uint32_t Plan = RKG_HWQ_GDI_NOP;
    ULONG    Executed;
    ULONG    Head = RkgHwqGdiHead(A->pDmaBufferPrivateData, A->DmaBufferPrivateDataSize);

    RkgHwqRaise64(&W->LastSubmittedValue, A->HwQueueProgressFenceId);
    RkgLockAcquire(&Dev->SysRunLock);
    (VOID)RkgHwqRunGdiQueue(Eng, W);                 // 更早排队的提交先执行
    RkgLockAcquire(&Dev->PagingLock);
    Executed = RkgHwqExecGdiRecord(Dev, W, "gdi hw queue", A->pDmaBufferPrivateData, A->DmaBufferPrivateDataSize,
                                   (ULONG)A->HwQueueProgressFenceId, &Plan);
    RkgLockRelease(&Dev->PagingLock);
    RkgHwqRaise64(&W->LastExecutedValue, A->HwQueueProgressFenceId);      // 内联执行完，记账
    (VOID)RkgHwqProgressSignal(Dev, FenceCpuVa, A->HwQueueProgressFenceId, STATUS_SUCCESS);
    RkgLockRelease(&Dev->SysRunLock);
    Nth = InterlockedIncrement(&RkgHwqGdiSubmits);
    GpuLog((Plan == RKG_HWQ_GDI_EXEC && Executed == 0) ? 'W' : ((Nth <= 32) ? 'I' : 'D'),
           "hwq: submit to gdi context hw queue %p: progress fence %llu dma %llx+%u private %u head %08x: %s "
           "(gdi submit #%ld)", W, A->HwQueueProgressFenceId, A->DmaBufferVirtualAddress, A->DmaBufferSize,
           A->DmaBufferPrivateDataSize, Head, RkgHwqGdiOutcome(Plan, Executed), Nth);
    return STATUS_SUCCESS;
  }
  if (Route != RKG_HWQ_SYSSUB_STAGED) {
    if (RkgHwqSubRejectGate(&RkgHwqRejSysOwner, "hw queue submit: gdi queue owner is not a context")) {
      GpuLog('W', "hwq: submit to gdi context hw queue %p: owner kind %u is not a HwQueueSupported context -> "
             "STATUS_INVALID_PARAMETER", W, W->OwnerKind);
    }
    return STATUS_INVALID_PARAMETER;
  }
  {
    // 高于 PASSIVE：私有数据在 DDI 返回后可能失效，只能拷一份到非分页内存，交给调度线程执行。
    PVOID      Copy = NULL;
    ULONG      Bytes = A->DmaBufferPrivateDataSize;
    ULONG      Head = RkgHwqGdiHead(A->pDmaBufferPrivateData, Bytes);
    uint32_t   Plan = RKG_HWQ_GDI_NOP;
    RKG_JOB_X *X;
    RKG_JOB   *J;
    KIRQL      Irql;
    LONG       Depth;

    if (Bytes > RKG_HWQ_SYS_PRIV_MAX) {
      if (RkgHwqSubRejectGate(&RkgHwqRejGdiPrivSize, "hw queue submit: gdi private data over 64 KiB")) {
        GpuLog('W', "hwq: submit to gdi context hw queue %p: private data is %u bytes, over the %u byte limit -> "
               "STATUS_INVALID_PARAMETER", W, Bytes, (ULONG)RKG_HWQ_SYS_PRIV_MAX);
      }
      return STATUS_INVALID_PARAMETER;
    }
    if (A->pDmaBufferPrivateData != NULL && Bytes != 0) {
      uint32_t Size = 0;

      Copy = ExAllocatePool2(POOL_FLAG_NON_PAGED, Bytes, RKG_POOL_TAG);
      if (Copy == NULL) {
        if (RkgHwqSubRejectGate(&RkgHwqRejGdiMemTable, "hw queue submit: no non-paged memory for the gdi private data")) {
          GpuLog('W', "hwq: submit to gdi context hw queue %p: private data copy of %u bytes failed -> "
                 "STATUS_INSUFFICIENT_RESOURCES", W, Bytes);
        }
        return STATUS_INSUFFICIENT_RESOURCES;
      }
      __try {
        RtlCopyMemory(Copy, A->pDmaBufferPrivateData, Bytes);
        if (Bytes >= (ULONG)RKG_HWQ_GDI_REC_BYTES) {
          RtlCopyMemory(&Size, (PUCHAR)Copy + sizeof(uint32_t), sizeof(Size));
        }
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        ExFreePoolWithTag(Copy, RKG_POOL_TAG);
        if (RkgHwqSubRejectGate(&RkgHwqRejGdiPrivRead, "hw queue submit: gdi private data not readable")) {
          GpuLog('W', "hwq: submit to gdi context hw queue %p: private data %p (%u bytes) not readable (0x%08x) -> "
                 "STATUS_INVALID_PARAMETER", W, A->pDmaBufferPrivateData, Bytes, GetExceptionCode());
        }
        return STATUS_INVALID_PARAMETER;
      }
      /* 私有数据会被下一次提交复用：副本挂进 W->Subs 之后才清原缓冲的 magic，免得同一条记录再执行一次。
         副本保留 magic，调度线程从副本执行。清原缓冲排在分配与挂链之后，失败路不动原私有数据。 */
      Plan = RkgHwqGdiRecordPlan(Bytes, Head, Size, RKG_HWQ_GDI_REC_BYTES);
    }
    X = (RKG_JOB_X *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);
    if (X == NULL) {
      if (Copy != NULL) {
        ExFreePoolWithTag(Copy, RKG_POOL_TAG);
      }
      if (RkgHwqSubRejectGate(&RkgHwqRejGdiMemJob, "hw queue submit: no non-paged memory for the gdi job")) {
        GpuLog('W', "hwq: submit to gdi context hw queue %p: job allocation of %u bytes failed -> "
               "STATUS_INSUFFICIENT_RESOURCES", W, (ULONG)sizeof(*X));
      }
      return STATUS_INSUFFICIENT_RESOURCES;
    }
    J = &X->J;
    J->Ref = 1;
    J->Group = NULL;
    J->Queue = NULL;
    J->StreamAddr = A->DmaBufferVirtualAddress;
    J->StreamSize = A->DmaBufferSize;
    J->LatestFlush = 0;
    J->Empty = FALSE;
    J->SubmissionFenceId = (UINT)A->HwQueueProgressFenceId;
    J->Track = NULL;
    X->HwProgressCpuVa = FenceCpuVa;
    X->HwProgressValue = A->HwQueueProgressFenceId;
    X->hRtHwQueue = W->hRtHwQueue;
    X->SysQueue = 1;                                 // 与系统队列一样不进待发链、不进退役表
    X->SysPrivCopy = Copy;
    X->SysPrivBytes = Bytes;
    X->SysDmaBytes = A->DmaBufferSize;
    InitializeListHead(&J->Link);
    // 收下提交时不记账：包还没执行。记账点是执行完的那两处（RkgHwqRunSystemQueue / RkgHwqRunGdiQueue）。
    // LastSubmittedValue 只进日志。
    RkgHwqRaise64(&W->LastSubmittedValue, A->HwQueueProgressFenceId);
    KeAcquireSpinLock(&W->SubLock, &Irql);
    RkgJobLinkTail(&W->Subs, J, RKG_JOB_OWNER_HWQ);
    Depth = InterlockedIncrement(&W->Staged);
    KeReleaseSpinLock(&W->SubLock, Irql);
    if (Plan == RKG_HWQ_GDI_EXEC) {
      __try {
        *(volatile uint32_t *)A->pDmaBufferPrivateData = 0u;
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        /* 原缓冲只读时清不了：这一笔由调度线程按副本执行，最坏情况下同一条记录会在下一次提交再执行一次。 */
      }
    }
    Nth = InterlockedIncrement(&RkgHwqGdiSubmits);
    GpuLog(Nth <= 32 ? 'I' : 'D', "hwq: submit to gdi context hw queue %p: progress fence %llu dma %llx+%u private %u head "
           "%08x: copied (%u bytes), %ld staged (gdi submit #%ld)", W, A->HwQueueProgressFenceId,
           A->DmaBufferVirtualAddress, A->DmaBufferSize, A->DmaBufferPrivateDataSize, Head, Bytes, Depth, Nth);
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);             // 调度线程：在 PASSIVE 执行记录
    return STATUS_SUCCESS;
  }
}

// hwq.c 的 RkgDxgkSubmitCommandToHwQueue 调（≤ DISPATCH，见 hwq.h）。pDmaBufferPrivateData 可没有；有的话按
// RKG_SUB_PRIV 的头 + 一个子队列项核，长度上限只拷 56 字节。无组队列（系统 / GDI）的私有数据另走前面的路。
// 运行时的呈现提交（入参 Flags 带 Present 位）交来的是 DxgkDdiPresent 写好的 DMA 缓冲与整块私有数据缓冲：
// 私有数据开头是 GPU 拷贝路线写的 RKG_SUB_PRIV（Flags = RKG_SUB_F_PRESENT_BLT），判定见 RkgHwqSubmitCheck。
// 收下之后与用户态提交走同一条路：作业执行判定给出的命令流（呈现记录的流在 DMA 开头的参数块之后，末尾可能带
// SignalMonitoredFence 追加的写值指令），在这个应用队列上排在此前的渲染之后，完成时写运行时给的进度栅栏。
_Use_decl_annotations_
NTSTATUS
RkgHwqSubmitToQueue (PGPU_DEVICE Dev, PRKG_HWQ W, const DXGKARG_SUBMITCOMMANDTOHWQUEUE *A)
{
  PRKG_ENGINE      Eng = RkgEng(Dev);
  RKG_SUB_PRIV     Hdr;
  RKG_HWQ_SUB_INPUT In;
  RKG_HWQ_SUB_PLAN Plan;
  RKG_QUEUE       *Q;
  RKG_GROUP       *G;
  RKG_JOB_X       *X;
  RKG_JOB         *J;
  ULONG            PrivLen = 0;
  KIRQL            Irql;
  LONG             Nth;
  LONG             Depth;

  // 系统上下文队列的私有数据是分页命令表，不是 RKG_SUB_PRIV。只核进度栅栏两样；DMA 地址与长度沿用
  // 现有分页包的做法（不要求 64 字节对齐，长度按记录条数向下取整），再交给 CPU 执行路径。
  // 写地址二选一（提交给的 → 驱动映射；建队列给的是只读映射，不写）。驱动映射还没建成的队列（FencePending）放行
  // 没有写地址的提交，完成路径在 PASSIVE 补建。GDI 空上下文的队列同样没有组、没有 CS 号，写地址走同一条判定；但它
  // 不建驱动映射（FencePending 恒 0），每次提交必须给写地址。执行内容按 QueuePath 分给 GDI 或系统那条路。
  if (W->OwnerKind == RKG_HWQ_OWNER_CONTEXT && W->Queue == NULL) {
    uint64_t Eff = 0;
    uint32_t SysReason = RkgHwqSysSubmitPlanVa((uint64_t)(ULONG_PTR)A->HwQueueProgressFenceCpuVa,
                                               (uint64_t)(ULONG_PTR)W->FenceMapVa, W->FencePending,
                                               A->HwQueueProgressFenceId, &Eff);
    BOOLEAN  IsGdi = (W->QueuePath == RKG_HWQ_QPATH_GDI) ? TRUE : FALSE;

    if (SysReason != RKG_HWQ_SYS_R_OK) {
      if (RkgHwqSubRejectGate((SysReason == RKG_HWQ_SYS_R_FENCE_VA) ?
                                  (IsGdi ? &RkgHwqRejGdiFenceVa : &RkgHwqRejSysFenceVa) :
                                  (IsGdi ? &RkgHwqRejGdiFenceId : &RkgHwqRejSysFenceId),
                              RkgHwqSysSubReasonName(SysReason))) {
        GpuLog('W', "hwq: submit to %s context hw queue %p: progress fence cpu %p id %llu (write address %llx), arg flags "
               "0x%x -> STATUS_INVALID_PARAMETER: %s", IsGdi ? "gdi" : "system", W, A->HwQueueProgressFenceCpuVa,
               A->HwQueueProgressFenceId, Eff, A->Flags.Value, RkgHwqSysSubReasonName(SysReason));
      }
      return STATUS_INVALID_PARAMETER;
    }
    if (IsGdi) {
      return RkgHwqSubmitToGdiQueue(Dev, W, A, (PVOID)(ULONG_PTR)Eff);
    }
    return RkgHwqSubmitToSystemQueue(Dev, W, A, (PVOID)(ULONG_PTR)Eff);
  }

  RtlZeroMemory(&Hdr, sizeof(Hdr));
  if (A->pDmaBufferPrivateData != NULL && A->DmaBufferPrivateDataSize != 0) {
    PrivLen = A->DmaBufferPrivateDataSize;
    __try {
      RtlCopyMemory(&Hdr, A->pDmaBufferPrivateData, min(PrivLen, RKG_HWQ_SUB_PRIV_BYTES));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      if (RkgHwqSubRejectGate(&RkgHwqRejSubPriv, "hw queue submit: private data not readable")) {
        GpuLog('W', "hwq: submit to hw queue %p: private data %p (%u bytes) not readable (0x%08x), arg flags 0x%x -> "
               "STATUS_INVALID_PARAMETER", W, A->pDmaBufferPrivateData, PrivLen, GetExceptionCode(), A->Flags.Value);
      }
      return STATUS_INVALID_PARAMETER;
    }
  }
  RtlZeroMemory(&In, sizeof(In));
  In.SubmitFlags = A->Flags.Value;
  In.PrivLen = PrivLen;
  In.DmaVa = A->DmaBufferVirtualAddress;
  In.DmaSize = A->DmaBufferSize;
  In.PrivMagic = Hdr.Magic;
  In.PrivVersion = Hdr.Version;
  In.PrivFlags = Hdr.Flags;
  In.PrivQueueCount = Hdr.QueueCount;
  In.PrivStreamAddr = Hdr.Queues[0].StreamAddr;
  In.PrivStreamSize = Hdr.Queues[0].StreamSize;
  In.PrivLatestFlush = Hdr.Queues[0].LatestFlush;
  In.FenceCpuVa = (ULONG64)(ULONG_PTR)A->HwQueueProgressFenceCpuVa;
  In.FenceId = A->HwQueueProgressFenceId;
  RtlZeroMemory(&Plan, sizeof(Plan));
  (VOID)RkgHwqSubmitCheck(&In, &Plan);
  if (Plan.Action == RKG_HWQ_SUB_A_REJECT) {
    ULONG Reason = (Plan.Reason < RKG_HWQ_SUB_R_COUNT) ? Plan.Reason : RKG_HWQ_SUB_R_OK;

    if (RkgHwqSubRejectGate(&RkgHwqRejSubArgs[Reason], RkgHwqSubReasonName(Plan.Reason))) {
      GpuLog('W', "hwq: submit to hw queue %p: dma %llx+%u (64-byte aligned, size a multiple of 8, not 0) arg flags 0x%x "
             "(present bits 0x%x), private %u bytes (0, or at least %u = RKG_SUB_PRIV header + 1 queue), magic %08x "
             "version %u priv flags %x (0 = user submission, %x = kernel present record, needs a present bit) queues %u "
             "stream %llx+%u flush %x, fence cpu %p id %llu -> STATUS_INVALID_PARAMETER: %s", W,
             A->DmaBufferVirtualAddress, A->DmaBufferSize, A->Flags.Value, RKG_HWQ_SUB_ARG_PRESENT_MASK, PrivLen,
             RKG_HWQ_SUB_PRIV_BYTES, Hdr.Magic, Hdr.Version, Hdr.Flags, RKG_SUB_F_PRESENT_BLT, Hdr.QueueCount,
             Hdr.Queues[0].StreamAddr, Hdr.Queues[0].StreamSize, Hdr.Queues[0].LatestFlush,
             A->HwQueueProgressFenceCpuVa, A->HwQueueProgressFenceId, RkgHwqSubReasonName(Plan.Reason));
    }
    return STATUS_INVALID_PARAMETER;
  }
  Q = W->Queue;
  G = (Q != NULL) ? Q->Group : ((W->Ctx != NULL) ? W->Ctx->Group : NULL);
  if (G == NULL) {
    if (RkgHwqSubRejectGate(&RkgHwqRejSubGroup, "hw queue submit: the queue has no group")) {
      GpuLog('W', "hwq: submit to hw queue %p: its group is gone (queue %p), arg flags 0x%x -> STATUS_INVALID_PARAMETER", W, Q,
             A->Flags.Value);
    }
    return STATUS_DEVICE_REMOVED;
  }
  X = (RKG_JOB_X *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);   // 已清零；DISPATCH 下只许不分页池
  if (X == NULL) {
    if (RkgHwqSubRejectGate(&RkgHwqRejSubMem, "hw queue submit: no non-paged memory for the job")) {
      GpuLog('W', "hwq: submit to hw queue %p: job allocation of %u bytes failed, arg flags 0x%x -> STATUS_INSUFFICIENT_RESOURCES",
             W, (ULONG)sizeof(*X), A->Flags.Value);
    }
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  J = &X->J;
  J->Ref = 1;
  RkgGroupGet(G);                                    // 作业持一个组引用（RkgJobFree 放）
  J->Group = G;
  J->Queue = Q;
  J->StreamAddr = Plan.StreamAddr;                   // 呈现记录的命令流在参数块之后；用户态提交 = DMA 缓冲
  J->StreamSize = (ULONG)Plan.StreamSize;            // 不超过 DmaBufferSize（UINT），判定里核过
  J->LatestFlush = Plan.LatestFlush;
  J->Empty = FALSE;
  J->SubmissionFenceId = (UINT)A->HwQueueProgressFenceId;   // 日志用；真正的进度值在 HwProgressValue
  J->Track = NULL;                                   // 硬件队列的作业不进退役表（没有 SubmissionFenceId）
  X->HwProgressCpuVa = A->HwQueueProgressFenceCpuVa;
  X->HwProgressValue = A->HwQueueProgressFenceId;
  X->hRtHwQueue = W->hRtHwQueue;                     // 页错误上报用的运行时队列句柄
  InitializeListHead(&J->Link);
  // 先记在手、再挂链、最后抬"收下的最大值"：ResetHwEngine 不拿 SchedLock 读这三样，读到某个最大值时这一笔一定已经
  // 计入 Q->HwqHeld（还在手）或已经释放（render.h 的 RKG_QUEUE.HwqHeld）。
  if (Q != NULL) {
    InterlockedIncrement(&Q->HwqHeld);
    X->HwqHeldCounted = 1u;
  }
  KeAcquireSpinLock(&W->SubLock, &Irql);
  RkgJobLinkTail(&W->Subs, J, RKG_JOB_OWNER_HWQ);
  Depth = InterlockedIncrement(&W->Staged);
  KeReleaseSpinLock(&W->SubLock, Irql);
  RkgHwqRaise64(&W->LastSubmittedValue, A->HwQueueProgressFenceId);   // ResetHwEngine 的队列表与停滞队列判定
  if (A->HwQueueProgressFenceCpuVa != NULL) {
    InterlockedExchangePointer(&W->LastFenceCpuVa, A->HwQueueProgressFenceCpuVa);   // ResetHwEngine 的现场表读它
  }
  Nth = InterlockedIncrement(&RkgHwqSubmits);
  if (Plan.Flags == RKG_SUB_F_PRESENT_BLT) {
    // 呈现记录每帧一笔：前 32 笔 I，之后每 256 笔一行 D，计数一直在。
    LONG PNth = InterlockedIncrement(&RkgHwqPresentSubmits);

    if (PNth <= 32 || (PNth % 256) == 0) {
      GpuLog(PNth <= 32 ? 'I' : 'D', "hwq: submit to hw queue %p (group %u cs %u): progress fence %llu dma %llx+%u "
             "stream %llx+%llu flags 0x%x: kernel present record (RKG_SUB_F_PRESENT_BLT, private %u bytes) queued on the "
             "app queue; %ld staged (present record #%ld, submit #%ld)", W, G->Handle, Q->Index, A->HwQueueProgressFenceId,
             A->DmaBufferVirtualAddress, A->DmaBufferSize, Plan.StreamAddr, Plan.StreamSize, A->Flags.Value, PrivLen, Depth,
             PNth, Nth);
    }
  } else {
    GpuLog(Nth <= 32 ? 'I' : 'D', "hwq: submit to hw queue %p (group %u cs %u): progress fence %llu dma %llx+%u flags 0x%x "
           "flush %x; %ld staged (submit #%ld)", W, G->Handle, Q->Index, A->HwQueueProgressFenceId,
           A->DmaBufferVirtualAddress, A->DmaBufferSize, A->Flags.Value, Plan.LatestFlush, Depth, Nth);
  }
  RkgEngineWake(Eng, RKG_WAKE_SUBMIT);             // 调度线程：摘下待发表、写环、写门铃寄存器
  return STATUS_SUCCESS;
}

// ---- 系统上下文上的硬件队列（没有任务组，提交由 CPU 执行分页命令表） ----

// 分页命令表按 RkgDxgkSubmitCommandVirtual 的同一顺序逐条执行：记录条数 = DmaBufferSize / 8，记录头 64 字节，
// 步进取 RKG_PAGING_REC_BYTES，累计步进不超过私有数据长度。调用方持 PagingLock（KMUTEX，PASSIVE）。
_Use_decl_annotations_
ULONG
RkgHwqRunPagingTable (PGPU_DEVICE Dev, PVOID PrivData, ULONG PrivBytes, ULONG DmaBytes, ULONG64 FenceId)
{
  PUCHAR      P = (PUCHAR)PrivData;
  ULONG       Left = (P != NULL) ? PrivBytes : 0;
  ULONG       N = DmaBytes / RKG_PAGING_DMA_TOKEN_BYTES;
  ULONG       Done = 0;
  ULONG       Rejected = 0;
  ULONG       Stale = 0;
  ULONG       i;
  static LONG StaleSeen;                             // 硬件队列路径上 TLB 失效没做成的提交数（第一次写原因，之后只计数）

  for (i = 0; i < N; i++) {
    const RKG_PAGING_REC *Rec = (const RKG_PAGING_REC *)P;
    ULONG                 Bytes;
    NTSTATUS              St;

    if (Left < RKG_PAGING_REC_HDR_BYTES || Rec->DataBytes > Left - RKG_PAGING_REC_HDR_BYTES) {
      GpuLog('E', "hwq: system context submit fence %llu: record %u/%u runs past the private data (%u bytes left): rest skipped",
             FenceId, i, N, Left);
      /* 剩下的记录定位不到：RkgPagingDropRecords 会停在同一条检查上、一把锁也结束不了，所以不调；它们的令牌由设备
         停止时的 RkgPagingPtLocksDrain 收回（paging.c 第 2.9 节节首） */
      break;
    }
    Bytes = RKG_PAGING_REC_BYTES(Rec);
    St = RkgPagingExecute(Dev, Rec);
    if (St == RKG_PG_ST_WAIT_RESET) {
      Stale++;
    } else if (!NT_SUCCESS(St)) {
      Rejected++;
      GpuLog('W', "hwq: system context submit fence %llu: record %u op %u rejected 0x%08x (continuing)", FenceId, i, Rec->Op, St);
    }
    Done++;
    P += Bytes;
    Left -= Bytes;
  }
  if (Stale != 0 && InterlockedIncrement(&StaleSeen) == 1) {
    // 退役表的"压到复位之后"只在软件调度的分页路径上做（ddi.c）；这条路径的进度栅栏仍然写
    GpuLog('W', "hwq: system context submit fence %llu: %u record(s) left the TLB stale (MMU unresponsive); the hardware-queue "
           "path signals its progress fence without waiting for the GPU reset; later occurrences are only counted", FenceId,
           Stale);
  }
  GpuLog('D', "hwq: system context submit fence %llu: %u/%u paging record(s) executed on the CPU, %u rejected, %u left the TLB "
         "stale (submissions with a stale TLB so far: %ld)", FenceId, Done, N, Rejected, Stale,
         InterlockedCompareExchange(&StaleSeen, 0, 0));
  return Done;
}

// 执行这个队列上已经排队的提交（PASSIVE；调用方持 SysRunLock；本函数自己拿 PagingLock）。返回执行的提交数。
// 同一队列按提交顺序执行，完成值只前进：作业各自带进度值，乱序提交不会让栅栏倒退。
static ULONG
RkgHwqRunSystemQueue (PRKG_ENGINE Eng, PRKG_HWQ W)
{
  PGPU_DEVICE Dev = Eng->Dev;
  LIST_ENTRY  Batch;
  KIRQL       Irql;
  ULONG       Done = 0;

  InitializeListHead(&Batch);
  KeAcquireSpinLock(&W->SubLock, &Irql);
  while (!IsListEmpty(&W->Subs)) {
    RKG_JOB *Job = RkgJobTakeHead(&W->Subs, RKG_JOB_OWNER_BATCH);

    InsertTailList(&Batch, &Job->Link);
  }
  InterlockedExchange(&W->Staged, 0);
  KeReleaseSpinLock(&W->SubLock, Irql);
  if (IsListEmpty(&Batch)) {
    return 0;
  }
  while (!IsListEmpty(&Batch)) {
    RKG_JOB   *J = RkgJobTakeHead(&Batch, RKG_JOB_OWNER_BATCH);
    RKG_JOB_X *X = CONTAINING_RECORD(J, RKG_JOB_X, J);
    PVOID      CpuVa = X->HwProgressCpuVa;
    uint32_t   Arrived;
    ULONG64    FenceNow;
    ULONG64    FenceBefore;
    BOOLEAN    Rep;

    // 复位窗口里不再执行系统已作废的提交。提交在 ResetFromTimeout 开始之前就暂存（暂存时刻早于
    // Tdr.T0）、而栅栏内存已不小于它的值时，系统已在升级整卡复位之前替它完成（VidSchiRundownHardwareContext 的
    // VidSchiSimulateProgressFenceCompletion；开发板实测同一笔提交在 ResetHwEngine 的现场表里栅栏读
    // 4294969267、复位窗口里执行时已是 4294969268）：它的分页记录属于已被系统作废的上下文，不执行、不写栅栏、
    // 不报中断，丢弃并限次记一行。清理期（ResetFromTimeout 返回之后到达）与常态到达的提交照旧执行。
    Arrived = (Eng->Tdr.T0 != 0 && X->SysStagedT0 != 0 && X->SysStagedT0 < Eng->Tdr.T0) ? 1u : 0u;
    FenceNow = RkgHwqFencePeek(CpuVa);
    if (RkgHwqSysStalePlan(FenceNow, X->HwProgressValue, Arrived) == RKG_HWQ_SYSSTALE_DROP) {
      LONG Nth = InterlockedIncrement(&RkgHwqSysStaleDrops);

      if (Nth <= 8 || (Nth % 64) == 0) {
        GpuLog(Nth <= 8 ? 'W' : 'D', "hwq: system context submit fence %llu dropped: the OS already completed it "
               "(fence %llu) before the adapter reset; its paging records are not executed (drop #%ld)",
               X->HwProgressValue, FenceNow, Nth);
      }
      if (Eng->Tdr.Active != 0) {
        // 清理期：丢弃也是要看的现场（这些提交在复位开始之前就扣下了）
        RkgHwqTdrSysNote(Dev, (1u << RKG_HWQ_TDRK_SEEN) | (1u << RKG_HWQ_TDRK_DROP), "dropped: the OS already "
                          "completed it before the adapter reset, paging records not executed", W, W->CsIndex, CpuVa,
                          X->HwProgressValue, FenceNow, -1);
      }
      J->Owner = RKG_JOB_OWNER_NONE;                 // 离开本地批：之后不再被任何路径摘链
      RkgJobFree(Eng, J);
      Done++;
      continue;
    }
    RkgLockAcquire(&Dev->PagingLock);
    (VOID)RkgHwqRunPagingTable(Dev, X->SysPrivCopy, X->SysPrivBytes, X->SysDmaBytes, X->HwProgressValue);
    RkgLockRelease(&Dev->PagingLock);
    if (CpuVa == NULL) {
      CpuVa = RkgHwqSysFenceResolve(W);              // 建队列时映射还没建成，这里补建并取写地址
    }
    // 先执行完，再写值、报中断。执行完才记已执行，报出去了才记这一笔已经报给系统，
    // 窗口收口按这两个值判断有没有漏报。
    RkgHwqRaise64(&W->LastExecutedValue, X->HwProgressValue);
    FenceBefore = RkgHwqFencePeek(CpuVa);
    Rep = RkgHwqProgressSignal(Dev, CpuVa, X->HwProgressValue, STATUS_SUCCESS);
    if (Eng->Tdr.Active != 0) {
      // 清理期：扣下的提交由调度线程执行完，系统等的就是这一笔的进度栅栏（判据 B 要看报没报）
      RkgHwqTdrSysNote(Dev, (1u << RKG_HWQ_TDRK_RAN) | (1u << (Rep ? RKG_HWQ_TDRK_REPORT : RKG_HWQ_TDRK_HELD)),
                       "executed by the scheduler, paging records run on the CPU", W, W->CsIndex, CpuVa,
                       X->HwProgressValue, FenceBefore, (CpuVa == NULL) ? -1 : (Rep ? 1l : 0l));
    }
    J->Owner = RKG_JOB_OWNER_NONE;                   // 离开本地批，之后不再被任何路径摘链
    RkgJobFree(Eng, J);
    Done++;
  }
  return Done;
}

// hwq.c 的 RkgDxgkSubmitCommandToHwQueue 调（≤ DISPATCH；入参已判定，FenceCpuVa 是二选一的写地址）。
// PASSIVE 当场执行，更高 IRQL 拷一份命令表后交给调度线程。两种路都保持同一队列的完成顺序：内联先执行队列上更早
// 排队的提交。
_Use_decl_annotations_
NTSTATUS
RkgHwqSubmitToSystemQueue (PGPU_DEVICE Dev, PRKG_HWQ W, const DXGKARG_SUBMITCOMMANDTOHWQUEUE *A, PVOID FenceCpuVa)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  uint32_t    Route = RkgHwqSysSubmitRoute(W->OwnerKind, (KeGetCurrentIrql() == PASSIVE_LEVEL) ? 1u : 0u);
  ULONG64     FenceBefore;
  BOOLEAN     Rep;
  LONG        Nth;

  if (Route == RKG_HWQ_SYSSUB_INLINE) {
    RkgHwqRaise64(&W->LastSubmittedValue, A->HwQueueProgressFenceId);
    RkgLockAcquire(&Dev->SysRunLock);
    if (FenceCpuVa != NULL) {
      // 本笔生效的栅栏写地址记进队列。系统上下文分页队列建队列不给栅栏（开发板实测四项全空），地址随每笔提交来
      // 且作业释放后队列上不再有它；ResetHwEngine 的现场表据此读栅栏内存。
      InterlockedExchangePointer(&W->LastFenceCpuVa, FenceCpuVa);
    }
    (VOID)RkgHwqRunSystemQueue(Eng, W);                // 更早排队的提交先执行
    RkgLockAcquire(&Dev->PagingLock);
    (VOID)RkgHwqRunPagingTable(Dev, A->pDmaBufferPrivateData, A->DmaBufferPrivateDataSize, A->DmaBufferSize,
                               A->HwQueueProgressFenceId);
    RkgLockRelease(&Dev->PagingLock);
    if (FenceCpuVa == NULL) {
      FenceCpuVa = RkgHwqSysFenceResolve(W);           // PASSIVE、持 SysRunLock，补建驱动映射
    }
    RkgHwqRaise64(&W->LastExecutedValue, A->HwQueueProgressFenceId);      // 内联执行完，记账
    FenceBefore = RkgHwqFencePeek(FenceCpuVa);
    Rep = RkgHwqProgressSignal(Dev, FenceCpuVa, A->HwQueueProgressFenceId, STATUS_SUCCESS);
    if (Eng->Tdr.Active != 0) {
      // 清理期：这一笔在 DDI 里当场执行完、写栅栏并上报。系统在 PurgeAllSegments 里等它的栅栏，报没报就在这里（判据 B）。
      RkgHwqTdrSysNote(Dev, (1u << RKG_HWQ_TDRK_SEEN) | (1u << RKG_HWQ_TDRK_INLINE) |
                       (1u << (Rep ? RKG_HWQ_TDRK_REPORT : RKG_HWQ_TDRK_HELD)),
                       "executed inline in the DDI, paging records run on the CPU", W, W->CsIndex, FenceCpuVa,
                       A->HwQueueProgressFenceId, FenceBefore, (FenceCpuVa == NULL) ? -1 : (Rep ? 1l : 0l));
    }
    RkgLockRelease(&Dev->SysRunLock);
    Nth = InterlockedIncrement(&RkgHwqSysSubmits);
    GpuLog(Nth <= 32 ? 'I' : 'D', "hwq: submit to system context hw queue %p: progress fence %llu dma %llx+%u flags 0x%x; "
           "paging table executed inline on the CPU (system submit #%ld)", W, A->HwQueueProgressFenceId,
           A->DmaBufferVirtualAddress, A->DmaBufferSize, A->Flags.Value, Nth);
    return STATUS_SUCCESS;
  }
  if (Route != RKG_HWQ_SYSSUB_STAGED) {
    if (RkgHwqSubRejectGate(&RkgHwqRejSysOwner, "hw queue submit: system queue owner is not a context")) {
      GpuLog('W', "hwq: submit to system context hw queue %p: owner kind %u is not a HwQueueSupported context -> "
             "STATUS_INVALID_PARAMETER", W, W->OwnerKind);
    }
    return STATUS_INVALID_PARAMETER;
  }
  {
    // 高于 PASSIVE：私有命令表在 DDI 返回后可能失效，只能拷一份到非分页内存，交给调度线程执行。
    PVOID      Copy = NULL;
    ULONG      Bytes = A->DmaBufferPrivateDataSize;
    RKG_JOB_X *X;
    RKG_JOB   *J;
    KIRQL      Irql;
    LONG       Depth;

    if (Bytes > RKG_HWQ_SYS_PRIV_MAX) {
      if (RkgHwqSubRejectGate(&RkgHwqRejSysPrivSize, "hw queue submit: system command table over 64 KiB")) {
        GpuLog('W', "hwq: submit to system context hw queue %p: private command table is %u bytes, over the %u byte system "
               "context limit -> STATUS_INVALID_PARAMETER", W, Bytes, (ULONG)RKG_HWQ_SYS_PRIV_MAX);
      }
      return STATUS_INVALID_PARAMETER;
    }
    if (A->pDmaBufferPrivateData != NULL && Bytes != 0) {
      Copy = ExAllocatePool2(POOL_FLAG_NON_PAGED, Bytes, RKG_POOL_TAG);
      if (Copy == NULL) {
        if (RkgHwqSubRejectGate(&RkgHwqRejSysMemTable, "hw queue submit: no non-paged memory for the system command table")) {
          GpuLog('W', "hwq: submit to system context hw queue %p: private command table copy of %u bytes failed -> "
                 "STATUS_INSUFFICIENT_RESOURCES", W, Bytes);
        }
        return STATUS_INSUFFICIENT_RESOURCES;
      }
      __try {
        RtlCopyMemory(Copy, A->pDmaBufferPrivateData, Bytes);
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        ExFreePoolWithTag(Copy, RKG_POOL_TAG);
        if (RkgHwqSubRejectGate(&RkgHwqRejSysPrivRead, "hw queue submit: system command table not readable")) {
          GpuLog('W', "hwq: submit to system context hw queue %p: private data %p (%u bytes) not readable (0x%08x) -> "
                 "STATUS_INVALID_PARAMETER", W, A->pDmaBufferPrivateData, Bytes, GetExceptionCode());
        }
        return STATUS_INVALID_PARAMETER;
      }
    }
    X = (RKG_JOB_X *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);
    if (X == NULL) {
      if (Copy != NULL) {
        ExFreePoolWithTag(Copy, RKG_POOL_TAG);
      }
      if (RkgHwqSubRejectGate(&RkgHwqRejSysMemJob, "hw queue submit: no non-paged memory for the system job")) {
        GpuLog('W', "hwq: submit to system context hw queue %p: job allocation of %u bytes failed -> "
               "STATUS_INSUFFICIENT_RESOURCES", W, (ULONG)sizeof(*X));
      }
      return STATUS_INSUFFICIENT_RESOURCES;
    }
    J = &X->J;
    J->Ref = 1;
    J->Group = NULL;
    J->Queue = NULL;
    J->StreamAddr = A->DmaBufferVirtualAddress;
    J->StreamSize = A->DmaBufferSize;
    J->LatestFlush = 0;
    J->Empty = FALSE;
    J->SubmissionFenceId = (UINT)A->HwQueueProgressFenceId;
    J->Track = NULL;
    X->HwProgressCpuVa = FenceCpuVa;                   // 二选一的写地址；映射延后时为 NULL，完成路径补
    X->HwProgressValue = A->HwQueueProgressFenceId;
    X->hRtHwQueue = W->hRtHwQueue;
    X->SysQueue = 1;
    X->SysPaging = 1;                                  // 这一份是分页命令表（记录里带页表锁令牌）
    X->SysPrivCopy = Copy;
    X->SysPrivBytes = Bytes;
    X->SysDmaBytes = A->DmaBufferSize;
    X->SysStagedT0 = GpuNowUs();                       // 丢弃判定按它与本轮复位的 Tdr.T0 比先后
    InitializeListHead(&J->Link);
    // 收下提交时不记账：包还没执行。记账点是执行完的那两处（RkgHwqRunSystemQueue / RkgHwqRunGdiQueue）。
    // LastSubmittedValue 只进日志。
    RkgHwqRaise64(&W->LastSubmittedValue, A->HwQueueProgressFenceId);
    KeAcquireSpinLock(&W->SubLock, &Irql);
    RkgJobLinkTail(&W->Subs, J, RKG_JOB_OWNER_HWQ);
    Depth = InterlockedIncrement(&W->Staged);
    KeReleaseSpinLock(&W->SubLock, Irql);
    if (FenceCpuVa != NULL) {
      // 本笔生效的栅栏写地址记进队列（内联路径同一做法）。暂存的作业释放前由调度线程执行，执行时用的就是
      // X->HwProgressCpuVa（与本笔生效地址相同）。
      InterlockedExchangePointer(&W->LastFenceCpuVa, FenceCpuVa);
    }
    Nth = InterlockedIncrement(&RkgHwqSysSubmits);
    GpuLog(Nth <= 32 ? 'I' : 'D', "hwq: submit to system context hw queue %p: progress fence %llu dma %llx+%u flags 0x%x; "
           "command table copied (%u bytes), %ld staged (system submit #%ld)", W, A->HwQueueProgressFenceId,
           A->DmaBufferVirtualAddress, A->DmaBufferSize, A->Flags.Value, Bytes, Depth, Nth);
    if (Eng->Tdr.Active != 0) {
      // 清理期、高于 PASSIVE 到达：这一笔交到驱动了、扣在待发表上，等调度线程执行（判据 A 的反面就是这一行）
      RkgHwqTdrSysNote(Dev, (1u << RKG_HWQ_TDRK_SEEN) | (1u << RKG_HWQ_TDRK_STAGED), "staged for the scheduler "
                        "(arrived above PASSIVE), the command table was copied", W, W->CsIndex, FenceCpuVa,
                        A->HwQueueProgressFenceId, RkgHwqFencePeek(FenceCpuVa), -1);
    }
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);               // 调度线程：在 PASSIVE 执行分页表
    return STATUS_SUCCESS;
  }
}

// 系统调 ResetHwEngine 时的硬件队列表（见 hwq.h 的 RkgHwqResetHwEngineFences）。一行一条队列，超出的只计数。
#define RKG_HWQ_HANG_ROWS 16u

typedef struct _RKG_HWQ_HANG_ROW {
  PRKG_HWQ W;          // 只进日志与指纹：放 DevListLock 之后不再解引用
  PVOID    Fence;      // 读值用的栅栏内存：最近一笔提交给的写地址 → 无组队列的驱动映射
  ULONG    Group;      // 组句柄；无组队列为 0
  ULONG    Cs;         // 组里的 CS 号；无组队列为 RKG_HWQ_NO_INDEX
  ULONG    Path;       // RKG_HWQ_QPATH_*
  LONG     Staged;
  LONG     Held;       // 驱动手里这条队列还没释放的作业数（RKG_QUEUE.HwqHeld；无组队列为 0）
  LONG     Refusals;   // 被拒的提交数（RKG_HWQ.RefusedCount）
  uint64_t Current;    // 栅栏内存里的值（放 DevListLock 之后在 PASSIVE 读）
  uint64_t Written;    // 驱动最后完成并写栅栏的进度值：无组队列 LastExecutedValue，组队列 RKG_QUEUE.HwqLastDone
  uint64_t Submitted;  // 系统交来的最大进度值（LastSubmittedValue）
  uint64_t RefusedValue;    // 最近被拒的那一笔的进度值（0 = 没有）
  PVOID    RefusedFence;    // 那一笔的栅栏写地址（NULL = 地址不合格，不读）
  uint64_t RefusedCurrent;  // 那一笔的栅栏内存现在的值
  uint32_t GroupQueue;      // 1 = 有组队列
  RKG_HWQ_HANG_PLAN Hang;   // 分类（RkgHwqHangPlan）
} RKG_HWQ_HANG_ROW;

// 持 DevListLock 调：抄一条队列的地址与计数，不读栅栏内存（DevListLock 在 DISPATCH，栅栏内存不保证可在 DISPATCH 读）。
static VOID
RkgHwqHangRowFill (RKG_HWQ_HANG_ROW *R, PRKG_HWQ W)
{
  RKG_QUEUE *Q = W->Queue;
  KIRQL      Irql;

  RtlZeroMemory(R, sizeof(*R));
  R->W = W;
  R->Fence = (PVOID)W->LastFenceCpuVa;
  if (R->Fence == NULL && Q == NULL) {
    R->Fence = (PVOID)W->FenceMapVa;
  }
  R->Group = (Q != NULL && Q->Group != NULL) ? Q->Group->Handle : 0u;
  R->Cs = W->CsIndex;
  R->Path = W->QueuePath;
  R->GroupQueue = (Q != NULL) ? 1u : 0u;
  // 读的先后与收下、释放两条路径相反：收下的最大值 → 在手数 → 最后完成值（render.h 的 RKG_QUEUE.HwqHeld）。
  R->Submitted = (uint64_t)InterlockedCompareExchange64(&W->LastSubmittedValue, 0, 0);
  R->Held = (Q != NULL) ? InterlockedCompareExchange(&Q->HwqHeld, 0, 0) : 0;
  R->Written = (Q != NULL) ? (uint64_t)InterlockedCompareExchange64(&Q->HwqLastDone, 0, 0)
                           : (uint64_t)InterlockedCompareExchange64(&W->LastExecutedValue, 0, 0);
  R->Staged = InterlockedCompareExchange(&W->Staged, 0, 0);
  KeAcquireSpinLock(&W->SubLock, &Irql);             // DevListLock → SubLock，与调度线程的排空同一锁序
  R->RefusedValue = W->RefusedValue;
  R->RefusedFence = W->RefusedFenceCpuVa;
  KeReleaseSpinLock(&W->SubLock, Irql);
  R->Refusals = InterlockedCompareExchange(&W->RefusedCount, 0, 0);
}

// PASSIVE、持 SysRunLock 调：读栅栏内存并分类。拆队列也持 SysRunLock，队列与它的栅栏内存这时仍有效。
static VOID
RkgHwqHangRowRead (RKG_HWQ_HANG_ROW *R)
{
  RKG_HWQ_HANG_IN In;

  R->Current = (R->Fence != NULL) ? (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)R->Fence, 0, 0) : 0u;
  R->RefusedCurrent = (R->RefusedFence != NULL)
                          ? (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)R->RefusedFence, 0, 0) : 0u;
  RtlZeroMemory(&In, sizeof(In));
  In.GroupQueue = R->GroupQueue;
  In.Held = R->Held;
  In.Written = R->Written;
  In.Submitted = R->Submitted;
  In.RefusedValue = R->RefusedValue;
  In.RefusedCurrent = R->RefusedCurrent;
  In.RefusedReadable = (R->RefusedFence != NULL) ? 1u : 0u;
  (VOID)RkgHwqHangPlan(&In, &R->Hang);
}

_Use_decl_annotations_
VOID
RkgHwqResetHwEngineFences (PRKG_ENGINE Eng, PCSTR Why, RKG_HWQ_HANG_REPORT *Out)
{
  PGPU_DEVICE      Dev;
  RKG_HWQ_HANG_ROW Rows[RKG_HWQ_HANG_ROWS];
  ULONG            Count = 0;
  ULONG            Total = 0;
  ULONG            Stuck = 0;
  ULONG            Seen = 0;
  ULONG            i;
  BOOLEAN          First;
  BOOLEAN          Table;
  uint64_t         NextT0 = 0;
  uint64_t         Sig = RKG_HWQ_HANG_SIG_SEED;
  KIRQL            Irql;
  PLIST_ENTRY      Dl;
  PLIST_ENTRY      E;
  PLIST_ENTRY      Qe;
  static ULONG64   TableLoggedT0;                    // 已经写过队列表的那一轮整卡复位（Tdr.T0），SysRunLock 下读写
  static uint64_t  TableSig;                         // 上一次写出的表的指纹（SysRunLock 下读写）
  static ULONG     TableRepeat;                      // 之后现场与它相同、只计数的次数（SysRunLock 下读写）

  if (Out != NULL) {
    RtlZeroMemory(Out, sizeof(*Out));
  }
  if (Eng == NULL || Eng->Dev == NULL) {
    return;
  }
  Dev = Eng->Dev;
  RkgLockAcquire(&Dev->SysRunLock);                  // 无组队列对象在这把锁下不会被拆
  // 每轮整卡复位之后第一次进来必写表（与复位后第一次排空同一判定：窗口已关、重启走完、Tdr.T0 是新的一轮）。
  First = (RkgHwqDrainFirstPlan((Eng->HwSchActive != 0) ? 1u : 0u, (Eng->Tdr.Active != 0) ? 1u : 0u, Eng->Tdr.Stage,
                                Eng->Tdr.T0, TableLoggedT0, &NextT0) == RKG_HWQ_DRAIN_FIRST_LOG) ? TRUE : FALSE;
  TableLoggedT0 = NextT0;
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  for (E = Dev->SysHwQList.Flink; E != &Dev->SysHwQList; E = E->Flink) {
    Total++;
    if (Count < RKG_HWQ_HANG_ROWS) {
      RkgHwqHangRowFill(&Rows[Count++], CONTAINING_RECORD(E, RKG_HWQ, SysLink));
    }
  }
  for (Dl = Dev->DevList.Flink; Dl != &Dev->DevList; Dl = Dl->Flink) {
    PRKG_DEVICE D = CONTAINING_RECORD(Dl, RKG_DEVICE, Link);

    for (E = D->HwCtxList.Flink; E != &D->HwCtxList; E = E->Flink) {
      PRKG_HWCTX H = CONTAINING_RECORD(E, RKG_HWCTX, DevLink);

      for (Qe = H->HwQList.Flink; Qe != &H->HwQList; Qe = Qe->Flink) {
        PRKG_HWQ W = CONTAINING_RECORD(Qe, RKG_HWQ, Link);

        if (W->Queue == NULL) {
          continue;                                  // 无组队列已在 SysHwQList 里取过
        }
        Total++;
        if (Count < RKG_HWQ_HANG_ROWS) {
          RkgHwqHangRowFill(&Rows[Count++], W);
        }
      }
    }
    for (E = D->CtxList.Flink; E != &D->CtxList; E = E->Flink) {
      PRKG_CONTEXT C = CONTAINING_RECORD(E, RKG_CONTEXT, DevLink);

      for (Qe = C->HwQList.Flink; Qe != &C->HwQList; Qe = Qe->Flink) {
        PRKG_HWQ W = CONTAINING_RECORD(Qe, RKG_HWQ, Link);

        if (W->Queue == NULL) {
          continue;
        }
        Total++;
        if (Count < RKG_HWQ_HANG_ROWS) {
          RkgHwqHangRowFill(&Rows[Count++], W);
        }
      }
    }
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  // 放锁之后在 PASSIVE 读栅栏内存；下面只用抄下的值，不再解引用 W。
  for (i = 0; i < Count; i++) {
    RkgHwqHangRowRead(&Rows[i]);
  }
  for (i = 0; i < Count; i++) {
    const RKG_HWQ_HANG_ROW *R = &Rows[i];

    Sig = RkgHwqHangSigStep(Sig, (uint64_t)(ULONG_PTR)R->W);
    Sig = RkgHwqHangSigStep(Sig, R->Current);
    Sig = RkgHwqHangSigStep(Sig, R->Written);
    Sig = RkgHwqHangSigStep(Sig, R->Submitted);
    Sig = RkgHwqHangSigStep(Sig, ((uint64_t)(uint32_t)R->Staged << 32) | (uint32_t)R->Held);
    Sig = RkgHwqHangSigStep(Sig, R->RefusedValue);
    Sig = RkgHwqHangSigStep(Sig, R->RefusedCurrent);
    Sig = RkgHwqHangSigStep(Sig, R->Hang.Kind);
    if (R->Hang.Kind == RKG_HWQ_HANG_REFUSED) {
      Stuck++;
    }
  }
  Sig = RkgHwqHangSigStep(Sig, Total);
  // 同一现场只在第一次写全表，之后只计数；整卡复位之后的第一次按原样写（拒绝要写原因）。
  Table = (First || Sig != TableSig) ? TRUE : FALSE;
  if (Table) {
    Seen = TableRepeat;
    TableSig = Sig;
    TableRepeat = 0;
  } else {
    TableRepeat++;
  }
  if (Out != NULL) {
    Out->Refused = Stuck;
    Out->TableWritten = Table ? 1u : 0u;
    Out->Repeat = TableRepeat;
  }
  if (Table) {
    // 单行上限 512 字节（log.c 的 GPU_LOG_LINE_MAX）：表头只列字段名，取值逐行写。
    GpuLog('W', "hwq: %s: %s (Tdr.T0 %llu, stage %u): %lu hw queue(s), %lu listed, %lu refused fence(s) behind, previous table seen %lu "
           "more time(s); per queue: fence memory, driver wrote, OS submitted, staged, jobs held, last "
           "refused submission", Why,
           First ? "first engine reset request after the adapter reset" : "hw queue fence state changed since the last table",
           Eng->Tdr.T0, Eng->Tdr.Stage, Total, Count, Stuck, Seen);
    for (i = 0; i < Count; i++) {
      const RKG_HWQ_HANG_ROW *R = &Rows[i];
      PCSTR Note = "";

      if (R->Hang.Kind == RKG_HWQ_HANG_REFUSED) {
        GpuLog('W', "hwq: %s: queue %p group %u cs %d path %u: fence %p current %llu, driver wrote %llu, OS submitted %llu, "
               "staged %ld, held %ld, refused %llu at %p (now %llu, %ld refusal(s)) <- the refused submission's fence %llu "
               "has not arrived (%s; diagnostic only)", Why, R->W, R->Group, (R->Cs == RKG_HWQ_NO_INDEX) ? -1 : (int)R->Cs,
               R->Path, R->Fence, R->Current, R->Written, R->Submitted, R->Staged, R->Held, R->RefusedValue,
               R->RefusedFence, R->RefusedCurrent, R->Refusals, R->Hang.Value, RkgHwqHangKindName(R->Hang.Kind));
        continue;
      }
      if (R->Submitted > R->Current) {
        // 有组队列上驱动是栅栏的唯一写者，落后就是漏写。无组队列（系统 / GDI 空上下文）这块内存与系统共有：系统替已
        // 交出的提交写完成值、作废上下文时写全 1，那里的 current 是系统最后写下的值，不是驱动的进度（开发板实测同一
        // 栅栏 current 4294996734、驱动写过与系统提交过都是 4294996598）。
        Note = (R->GroupQueue != 0u) ? " <- the fence is behind the last value the OS submitted"
                                     : " <- shared with the OS on a no-group queue: current is the OS's own write";
      }
      GpuLog('W', "hwq: %s: queue %p group %u cs %d path %u: fence %p current %llu, driver wrote %llu, OS submitted %llu, "
             "staged %ld, held %ld, refused %llu at %p (now %llu, %ld refusal(s))%s", Why, R->W, R->Group,
             (R->Cs == RKG_HWQ_NO_INDEX) ? -1 : (int)R->Cs, R->Path, R->Fence, R->Current, R->Written, R->Submitted,
             R->Staged, R->Held, R->RefusedValue, R->RefusedFence, R->RefusedCurrent, R->Refusals, Note);
    }
  }
  RkgLockRelease(&Dev->SysRunLock);
}

// 调度线程调（PASSIVE；不持 SchedLock / HwGate / PagingLock）。把各无组队列（系统 / GDI）上排队的提交执行完。
_Use_decl_annotations_
VOID
RkgHwqRunSystemSubmits (PRKG_ENGINE Eng)
{
  PGPU_DEVICE Dev = Eng->Dev;
  ULONG       Total = 0;

  RkgLockAcquire(&Dev->SysRunLock);
  for (;;) {
    PRKG_HWQ   W = NULL;
    PLIST_ENTRY E;
    KIRQL       Irql;

    KeAcquireSpinLock(&Dev->DevListLock, &Irql);
    for (E = Dev->SysHwQList.Flink; E != &Dev->SysHwQList; E = E->Flink) {
      PRKG_HWQ Q = CONTAINING_RECORD(E, RKG_HWQ, SysLink);

      if (InterlockedCompareExchange(&Q->Staged, 0, 0) > 0) {
        W = Q;
        break;
      }
    }
    KeReleaseSpinLock(&Dev->DevListLock, Irql);
    if (W == NULL) {
      break;
    }
    if (((W->QueuePath == RKG_HWQ_QPATH_GDI) ? RkgHwqRunGdiQueue(Eng, W) : RkgHwqRunSystemQueue(Eng, W)) == 0) {
      break;                                          // 竞争下 Staged 可能刚被另一条路清掉，避免空转
    }
    Total++;
  }
  RkgLockRelease(&Dev->SysRunLock);
  if (Total != 0) {
    GpuLog('D', "hwq: executed no-group context submissions on %u queue(s)", Total);
  }
}

// 无组队列上还有没执行的提交（Staged > 0）。调度线程判"这一轮不执行"时用它决定要不要写原因行：引擎停止、
// LOST、硬件不可用期间主循环照样会走到那个判定，没有提交可执行时写一行会误导排障。
static BOOLEAN
RkgHwqSysStaged (PGPU_DEVICE Dev)
{
  PLIST_ENTRY E;
  KIRQL       Irql;
  BOOLEAN     Any = FALSE;

  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  for (E = Dev->SysHwQList.Flink; E != &Dev->SysHwQList; E = E->Flink) {
    PRKG_HWQ Q = CONTAINING_RECORD(E, RKG_HWQ, SysLink);

    if (InterlockedCompareExchange(&Q->Staged, 0, 0) > 0) {
      Any = TRUE;
      break;
    }
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  return Any;
}

// RkgHwqSysRunPlan 判"不执行"、而队列上确有提交被保留时写一行原因（引擎与硬件状态取自同一轮）。每种原因只写第一次，
// 之后只计数并每 64 次重报一行。这些提交留在队列的待发表里，不进退役表、不推进度栅栏：
// 系统等它的栅栏时会看到 TDR，日志要能把这一档与"执行了"分开。
static LONG RkgHwqSysSkip[RKG_HWQ_SYSRUN_WHY_HW + 1u];

static VOID
RkgHwqSysSkipLog (PRKG_ENGINE Eng, uint32_t Why)
{
  LONG Nth;

  if (Why > RKG_HWQ_SYSRUN_WHY_HW) {
    return;
  }
  Nth = InterlockedIncrement(&RkgHwqSysSkip[Why]);
  if (Nth == 1) {
    GpuLog('W', "hwq: no-group context submissions left in the staged lists, not executed: %s (Tdr.Active %ld stage %u, "
           "engine %ld, faulted %ld, hardware %s): the paging records of a submission refresh and enable address spaces, "
           "so they only run while the engine is ready and the hardware is usable, or inside the reset window",
           RkgHwqSysRunWhyName(Why), Eng->Tdr.Active, Eng->Tdr.Stage, Eng->State, Eng->Faulted,
           RkgSchedHwOk(Eng) ? "usable" : "unusable");
  } else if ((Nth % 64) == 0) {
    GpuLog('D', "hwq: same no-group submission left in the staged lists, total %ld: %s", Nth, RkgHwqSysRunWhyName(Why));
  }
}

// 调度线程（持 HwGate 共享与 SchedLock）：把各硬件队列的待发表摘下来，按提交顺序挂进该队列的待发链，或当场作废。
// 摘取仅取 DevListLock 与各队列的 SubLock（与提交路径的锁序一致：提交路径仅取 SubLock）；此后不再访问硬件队列对象，
// 所以拆队列与提交可以交错。不分配内存。
// 作业从待发表摘下时归属改为 BATCH（已经离开所有链表），之后回收不再摘链。复位第一阶段只管已经进了
// 组的待发链 / 未完成链的作业，留在待发表上的作业归这里；组已被复位带错终止时按同一个错误作废（下面计数），
// 组还能收活时挂进待发链。复位后的第一次排空写一行，含处理数、来源链表与其中已在复位中带错完成的个数。
_Use_decl_annotations_
VOID
RkgHwqDrainSubmitLocked (PRKG_ENGINE Eng)
{
  PGPU_DEVICE Dev = Eng->Dev;
  LIST_ENTRY  Batch;
  KIRQL       Irql;
  PLIST_ENTRY Dl;
  PLIST_ENTRY E;
  PLIST_ENTRY Qe;
  ULONG       Jobs = 0;
  ULONG       ResetFailed = 0;
  BOOLEAN     FirstAfterReset = FALSE;
  uint64_t    NextResetT0;
  static ULONG64 DrainLoggedT0;                      // 已经写过"复位后第一次排空"行的那一轮（Tdr.T0）

  // 复位后的第一次排空：用这一轮复位的 Tdr.T0 作代号，两轮复位各写一次；Stage 在重启成功后恒为 8，不能用作代号。
  FirstAfterReset = (RkgHwqDrainFirstPlan((Eng->HwSchActive != 0) ? 1u : 0u, (Eng->Tdr.Active != 0) ? 1u : 0u,
                                          Eng->Tdr.Stage, Eng->Tdr.T0, DrainLoggedT0, &NextResetT0) ==
                     RKG_HWQ_DRAIN_FIRST_LOG);
  DrainLoggedT0 = NextResetT0;
  InitializeListHead(&Batch);
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  for (Dl = Dev->DevList.Flink; Dl != &Dev->DevList; Dl = Dl->Flink) {
    PRKG_DEVICE D = CONTAINING_RECORD(Dl, RKG_DEVICE, Link);

    for (E = D->HwCtxList.Flink; E != &D->HwCtxList; E = E->Flink) {
      PRKG_HWCTX H = CONTAINING_RECORD(E, RKG_HWCTX, DevLink);

      for (Qe = H->HwQList.Flink; Qe != &H->HwQList; Qe = Qe->Flink) {
        PRKG_HWQ W = CONTAINING_RECORD(Qe, RKG_HWQ, Link);
        KIRQL    SubIrql;

        KeAcquireSpinLock(&W->SubLock, &SubIrql);
        while (!IsListEmpty(&W->Subs)) {
          RKG_JOB *J = RkgJobTakeHead(&W->Subs, RKG_JOB_OWNER_BATCH);

          InsertTailList(&Batch, &J->Link);
        }
        InterlockedExchange(&W->Staged, 0);
        KeReleaseSpinLock(&W->SubLock, SubIrql);
      }
    }
    // CreateContext 带 HwQueueSupported 建出的普通上下文也挂硬件队列。无组队列（系统 / GDI，Queue = NULL）
    // 不进这里：它们由 RkgHwqRunSystemSubmits 在 PASSIVE 执行，摘到待发链会把它们当成没有队列的作业作废。
    for (E = D->CtxList.Flink; E != &D->CtxList; E = E->Flink) {
      PRKG_CONTEXT C = CONTAINING_RECORD(E, RKG_CONTEXT, DevLink);

      for (Qe = C->HwQList.Flink; Qe != &C->HwQList; Qe = Qe->Flink) {
        PRKG_HWQ W = CONTAINING_RECORD(Qe, RKG_HWQ, Link);
        KIRQL    SubIrql;

        if (W->Queue == NULL) {
          continue;                                    // 无组队列：交给 RkgHwqRunSystemSubmits
        }
        KeAcquireSpinLock(&W->SubLock, &SubIrql);
        while (!IsListEmpty(&W->Subs)) {
          RKG_JOB *J = RkgJobTakeHead(&W->Subs, RKG_JOB_OWNER_BATCH);

          InsertTailList(&Batch, &J->Link);
        }
        InterlockedExchange(&W->Staged, 0);
        KeReleaseSpinLock(&W->SubLock, SubIrql);
      }
    }
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  while (!IsListEmpty(&Batch)) {
    RKG_JOB   *J = RkgJobTakeHead(&Batch, RKG_JOB_OWNER_BATCH);
    RKG_GROUP *G = J->Group;
    RKG_QUEUE *Q = J->Queue;
    uint32_t   Alive = (G != NULL && Q != NULL && Q->Index < G->QueueCount && G->Queues[Q->Index] == Q && !Q->Dead) ? 1u : 0u;
    uint32_t   Accept = (G != NULL && RkgGroupCanAccept(G) && !G->ColdLost) ? 1u : 0u;

    Jobs++;
    if (RkgHwqSubmitRoute(Accept, Alive) == RKG_HWQ_ROUTE_PENDING) {
      // 硬件队列的一次提交只有一个子队列作业；提交入口在 DISPATCH 级、不持 HwGate，不能读寄存器，刷新号在这里取
      J->LatestFlush = RkgFlushIdSampleLocked(Eng, Eng->FlushIdMode, J->LatestFlush);
      RkgJobLinkTail(&Q->Pending, J, RKG_JOB_OWNER_QUEUE);   // 与普通提交同一个待发链；推入由 RkgQueuePushLocked 仍然做
      InterlockedIncrement64(&Eng->JobsSubmitted);
      if (G != NULL && G->Slot < 0 && Eng->State == RKGPU_ENGINE_READY) {
        // 硬件队列的提交落在不在槽的组上：与软件调度的提交路径同一个口径记下等绑槽的起点。
        // 提交入口不持 SchedLock，所以只在这里记——此刻组就在这个队列上、不在槽，下一次 BindWaiting 绑上 /
        // 恢复时由 RkgSchedNoteOffSlotBackLocked 算这段等待。一段等待只计第一笔：同一组连着的几笔都只有它。
        // 提交入口不持 SchedLock，这里也是排空阶段、与 BindWaiting 的清账可能交错：用原子比较交换起算
        if (RkgGroupOffSlotWaitStart(G, GpuNow100ns())) {
          InterlockedIncrement(&Eng->WStat.OffSlotSubmits);
        }
      }
    } else {
      NTSTATUS Err = STATUS_CANCELLED;
      LONG     Nth;
      uint32_t FatalBit = (Q != NULL && Q->Index < 32u) ? (1u << Q->Index) : 0u;
      uint32_t Cls = RkgHwqCancelClass(Accept, Alive,
                                       (G != NULL && G->PendInvalidate != 0) ? 1u : 0u);

      // 组已被复位第一阶段的终止带错（死组 + 超时 / 本队列致命）：这一笔按复位定下的错误完成，计入下面那一行。
      if (G != NULL && (G->State == RKG_GROUP_DEAD || G->State == RKG_GROUP_TERMINATED) &&
          (G->Timedout || (G->FatalQueues & FatalBit) != 0u)) {
        ResetFailed++;
        Err = ((G->FatalQueues & FatalBit) != 0u) ? STATUS_INVALID_PARAMETER : STATUS_IO_TIMEOUT;
      }
      if (Cls == RKG_HWQ_CANCEL_WAIT_CTX) {
        // 驱动杀掉的组在系统作废它的硬件上下文之前到达的提交。仍带错退役，进度栅栏与杀组时带错退役的作业一样暂扣
        // （并进这条队列已有的格）：按原样写就是在作废之前报完成，系统先按完成处理这一笔之后的应用 Signal。栅栏停着不会
        // 让系统多判一次超时：系统随后调的 ResetHwEngine 作废上下文、自己写栅栏；GPU_ENGINE_TIMEOUT 没送达时它按
        // TdrDelay 判超时，同样走到 ResetHwEngine。日志单独一类并单独计数；系统作废之后不再交这个设备的提交，这一类
        // 自然绝迹。
        Nth = InterlockedIncrement(&RkgHwqCancelWaitCtx);
        if (Nth <= 8 || (Nth % 64) == 0) {
          GpuLog(Nth <= 8 ? 'W' : 'D', "hwq: submission (progress fence %llu) on group %u cs %u dropped: group %u waits for "
                 "the OS to invalidate its hw context (killed by the driver, wait-ctx #%ld); the progress fence is held "
                 "with the killed jobs' until the invalidate result",
                 CONTAINING_RECORD(J, RKG_JOB_X, J)->HwProgressValue, (G != NULL) ? G->Handle : 0u,
                 (Q != NULL) ? Q->Index : 0u, (G != NULL) ? G->Handle : 0u, Nth);
        }
      } else {
        Nth = InterlockedIncrement(&RkgHwqCancelStaged);
        if (Nth <= 8 || (Nth % 64) == 0) {
          GpuLog(Nth <= 8 ? 'W' : 'D', "hwq: submission (progress fence %llu) on group %u cs %u dropped: group can accept %u, "
                 "queue alive %u; the progress fence advances in order (cancel #%ld)",
                 CONTAINING_RECORD(J, RKG_JOB_X, J)->HwProgressValue, (G != NULL) ? G->Handle : 0u,
                 (Q != NULL) ? Q->Index : 0u, Accept, Alive, Nth);
        }
      }
      if (Cls == RKG_HWQ_CANCEL_WAIT_CTX && G != NULL && G->HwqHoldArm == RKG_HWQ_HOLD_SRC_NONE) {
        // Cls 为 WAIT_CTX 时组带待作废标记（RkgHwqCancelClass），作废的就是它的硬件上下文
        G->HwqHoldArm = RkgHwqHoldArmGroup(G, TRUE, (UCHAR)RKG_HWQ_HOLD_SRC_WAITCTX);
        (VOID)RkgJobRetire(Eng, J, Err);
        G->HwqHoldArm = (UCHAR)RKG_HWQ_HOLD_SRC_NONE;
      } else {
        (VOID)RkgJobRetire(Eng, J, Err);             // 进度栅栏仍然推进：系统按它判完成，不推就是 TDR
      }
    }
  }
  if (FirstAfterReset) {
    GpuLog('I', "hwq: first drain after the reset: %lu job(s) from the hardware queue staged lists (RKG_HWQ.Subs), %lu "
           "already failed with the reset's error (reset reason %u, stage %u); every job is reclaimed once", Jobs, ResetFailed,
           Eng->Tdr.Reason, Eng->Tdr.Stage);
  }
}

// 拆硬件队列之前调（PASSIVE，hwq.c 的 RkgHwqDestroyOne）：把这个队列还没交给调度线程的提交全部作废。自己拿 HwGate 共享
// 与 SchedLock（调用方不再持锁）。组队列上的待发与未完成作业随后由 RkgGroupRemoveHwQueue 了结。
_Use_decl_annotations_
VOID
RkgHwqDrainQueue (PRKG_ENGINE Eng, PRKG_HWQ W)
{
  LIST_ENTRY Batch;
  KIRQL      Irql;
  LONG       N = 0;

  InitializeListHead(&Batch);
  KeAcquireSpinLock(&W->SubLock, &Irql);
  while (!IsListEmpty(&W->Subs)) {
    RKG_JOB *J = RkgJobTakeHead(&W->Subs, RKG_JOB_OWNER_BATCH);

    InsertTailList(&Batch, &J->Link);
  }
  InterlockedExchange(&W->Staged, 0);
  KeReleaseSpinLock(&W->SubLock, Irql);
  if (IsListEmpty(&Batch)) {
    return;
  }
  // 系统队列的映射在提交之后才建成时，作废的提交也要把栅栏按序推进：写地址换成现在已建成的映射。
  // 系统队列的调用点都持 SysRunLock；有组的队列映射恒为 NULL，读它无竞态。
  {
    LIST_ENTRY *E;

    for (E = Batch.Flink; E != &Batch; E = E->Flink) {
      RKG_JOB_X *X = CONTAINING_RECORD(E, RKG_JOB_X, J);

      if (X->HwProgressCpuVa == NULL) {
        X->HwProgressCpuVa = (PVOID)W->FenceMapVa;
      }
    }
  }
  // 按提交顺序作废这批作业（只写内存与进度栅栏，不访问固件）
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  while (!IsListEmpty(&Batch)) {
    (VOID)RkgJobRetire(Eng, RkgJobTakeHead(&Batch, RKG_JOB_OWNER_BATCH), STATUS_CANCELLED);
    N++;
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  GpuLog('I', "hwq: hw queue %p (group %u cs %d) torn down: %ld staged submission(s) cancelled", W,
         (W->OwnerKind == RKG_HWQ_OWNER_HWCTX) ? ((W->HwCtx != NULL && W->HwCtx->Group != NULL) ? W->HwCtx->Group->Handle : 0u)
                                               : ((W->Ctx != NULL && W->Ctx->Group != NULL) ? W->Ctx->Group->Handle : 0u),
         (W->CsIndex == RKG_HWQ_NO_INDEX) ? -1 : (int)W->CsIndex, N);
}

// ---- 抢占（节点 0） ---------------------------------------------------------------------------------------------------
// 应答的含义：DMA_PREEMPTED.LastCompletedFenceId 是"抢占之前最后完成的提交"，之后的包已被抢占、不在执行
// [SDK: d3dkmddi.h 的 DmaPreempted]；系统要求驱动向 GPU 请求中途抢占 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-preemption.md:62]。
// 做法只有一条：切下退役表里没完成的项扣在所属组上，对有被切下的未完成包仍在槽上执行的组发 SUSPEND（挂起请求的发起方
// RKG_SUSP_PREEMPT），这些组都离槽之后才报 DMA_PREEMPTED；VidSch 带 Resubmission 重提交时按原序认领（RkgWddmReclaim /
// RkgRetirePagingResubmit：不建新作业、不重写环、已执行的不再执行），认领到最早一项时绑槽步骤 RESUME 组，从挂起处继续。
// 抢占请求带代数：请求在 DDI 里先记下当前 PreemptGen；单引擎复位与 TDR 重启清表会让 PreemptGen 加一。
// 调度线程在取请求、取锁后、报 DMA_PREEMPTED 前各核对一次，代数变了就丢掉请求并写一行日志（对象、字段、取值）。
static VOID
RkgPreemptGenDropLog (PRKG_ENGINE Eng, PCSTR Where, UINT Fence, LONG ReqGen, LONG Gen)
{
  LONG Nth = InterlockedIncrement(&Eng->WStat.PreemptDropped);

  GpuLog(Nth <= 8 ? 'W' : 'D', "preempt: request %u dropped (%s): field PreemptGen %ld, request gen %ld: engine reset cleared it "
         "(drop #%ld)", Fence, Where, Gen, ReqGen, Nth);
  // 事件只带数字：代数与丢弃位置留在日志里，事件用来和同一时刻的其他事件对齐
  RkgEtwPreempt(Fence, RKG_ETW_PREEMPT_DROPPED, 0, (UINT)Eng->Dev->LastCompletedFenceId);
}

// DDI 的三步收在这里：当前 PreemptGen、fence 与请求位在 RetireLock 下一起记下，再计数、唤醒调度线程。≤ DISPATCH。
// 三项成组写：调度线程取走请求时（RkgSchedPreemptTake，同一把锁）拿到的号与代数属于同一次请求，并发的另一次请求
// 要么整个在取走之前（被这一次覆盖，系统只等最新的应答），要么整个留给下一轮。RetireLock 是最低层自旋锁，调用方
// 不持别的锁。
_Use_decl_annotations_
VOID
RkgSchedPreemptRequest (PRKG_ENGINE Eng, UINT FenceId)
{
  KIRQL Irql;

  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  InterlockedExchange(&Eng->PreemptReqGen, InterlockedCompareExchange(&Eng->PreemptGen, 0, 0));
  InterlockedExchange(&Eng->PreemptFenceId, (LONG)FenceId);
  InterlockedExchange(&Eng->PreemptReq, 1);
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  InterlockedIncrement(&Eng->WStat.PreemptReq);
  RkgEngineWake(Eng, RKG_WAKE_PREEMPT);
  RkgEtwPreempt(FenceId, RKG_ETW_PREEMPT_REQUEST, 0, (UINT)Eng->Dev->LastCompletedFenceId);
}

// 在 Eng->WddmGroups 里按（指针，编号）找表项的组：只比指针、找到后再比编号，不解引用可能已释放的组（编号单调不复用，防地址复用）。SchedLock
static RKG_GROUP *
RkgWddmGroupFindLocked (PRKG_ENGINE Eng, RKG_GROUP *Ptr, ULONG Handle)
{
  PLIST_ENTRY E;

  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups && Ptr != NULL; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    if (G == Ptr) {
      return (G->Handle == Handle) ? G : NULL;
    }
  }
  return NULL;
}

// 组的未完成表里有没有被保留的作业（它所属的提交被抢占、还没有等到重提交认领）。组在槽上时这些作业仍在执行，要挂起；
// 组离槽时它们的现场冻在挂起缓冲里，等认领后 RESUME。SchedLock
_Use_decl_annotations_
BOOLEAN
RkgGroupHeldInFlight (RKG_GROUP *G)
{
  PLIST_ENTRY E;
  ULONG       q;

  for (q = 0; q < G->QueueCount; q++) {
    for (E = G->Queues[q]->InFlight.Flink; E != &G->Queues[q]->InFlight; E = E->Flink) {
      RKG_JOB *J = CONTAINING_RECORD(E, RKG_JOB, Link);

      if (J->Track != NULL && J->Track->Held) {
        return TRUE;
      }
    }
  }
  return FALSE;
}

// 切退役表的结果
typedef struct _RKG_PREEMPT_CUT {
  ULONG Partial;      // 部分执行过的提交
  ULONG NotStarted;   // 还没开始的提交
  ULONG Done;         // 切点前已经执行完的
  ULONG Paging;       // 真分页包
  ULONG Dropped;      // 丢弃的项（空包 / 组已销毁或判死）
} RKG_PREEMPT_CUT;

// 切退役表：RetireLock 下从表头报连续已完成段（DMA_COMPLETED），表里剩下的（第一个没完成的及其后全部）一项不撤、全部摘出：
// 普通提交 → 扣进所属组的 HeldList（原序，排在该组更早保留的项前面——这次切下的更早）；真分页包 → 扣进 Eng->HeldPaging；空包、
// 组已销毁 / 判死的 → 丢掉（重提交时当空包 / 按"组不能再收活"处理）。保留的未完成作业留在 InFlight（组在认领到它最早一项之前不
// RESUME，RkgGroupHeldBlocked），待发作业留在 Pending（推入被 Held 挡住）：同一个包只执行一次，被抢占的 fence 一个都不报。
// 这里不置 PreemptWaiting：要挂起的组发出请求之后才置（RkgSchedPreemptTake）。SchedLock + RetireLock。
static VOID
RkgSchedPreemptCutLocked (PRKG_ENGINE Eng, RKG_PREEMPT_CUT *Out)
{
  PGPU_DEVICE Dev = Eng->Dev;
  LIST_ENTRY  Cut;
  KIRQL       Irql;

  RtlZeroMemory(Out, sizeof(*Out));
  InitializeListHead(&Cut);
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  RkgRetireAdvanceLocked(Dev, Eng);                  // 连续完成段 → DMA_COMPLETED
  while (!IsListEmpty(&Eng->RetireList)) {
    InsertTailList(&Cut, RemoveHeadList(&Eng->RetireList));
    Eng->RetireCount--;
  }
  while (!IsListEmpty(&Cut)) {                       // 从尾往头落位，每项插到目标链表头：各链表 = 本次切下的（原序）+ 早先保留的
    PRKG_FENCE_TRACK T = CONTAINING_RECORD(RemoveTailList(&Cut), RKG_FENCE_TRACK, Link);
    RKG_GROUP       *G = NULL;

    if (T->PagingPkt) {
      T->Held = TRUE;
      InsertHeadList(&Eng->HeldPaging, &T->Link);
      Eng->HeldPagingCount++;
      Out->Paging++;
      continue;
    }
    if (!T->Paging) {
      G = RkgWddmGroupFindLocked(Eng, T->Group, T->GroupHandle);
    }
    // 判死而没销毁的组上带页错误或杀组故障的项照样保留：它的号随抢占移出系统的硬件队列，故障要等重提交换上新号才能报
    if (RkgPfCutHold((G != NULL) ? 1u : 0u, (G != NULL && RkgGroupCanAccept(G)) ? 1u : 0u,
                     (G != NULL && G->Destroyed) ? 1u : 0u, RkgTrackFaultFollows(T->Fault) ? 1u : 0u) == 0u) {
      InitializeListHead(&T->Link);
      RkgTrackPut(T);                                // 空包 / 组已销毁或判死：没有可认领的地方（作业由组的终止后处理收）
      Out->Dropped++;
      continue;
    }
    T->Held = TRUE;
    InsertHeadList(&G->HeldList, &T->Link);
    G->HeldCount++;
    if (T->Remaining == 0) {
      Out->Done++;
    } else if (T->Started != 0) {
      Out->Partial++;
    } else {
      Out->NotStarted++;
    }
  }
  InterlockedExchangeAdd(&Eng->WStat.MidDrops, (LONG)Out->Dropped);
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
}

// 调度线程，不持锁调用。取走 PreemptCommand 记下的请求：HwGate 共享 → SchedLock 下收一次完成、切退役表，对仍在槽上执行被
// 切下包的组发 SUSPEND（不等确认），再置 PreemptWaiting。DMA_PREEMPTED 由 RkgRetireAdvanceLocked 在这些组都离槽
// （PreemptSuspWaits 归 0）且退役表为空时报出；挂起超时丢了系统队列里的包时，留给系统复位。
// 引擎不可用（不在 READY、硬件不可用、已判死）时组不在执行或即将由复位收掉，不发 SUSPEND，切完即应答。
// 预留区不可达的组不能挂起（挂起门写出原因行）：它们的包继续执行到完成，应答不等它们。
static VOID
RkgSchedPreemptTake (PRKG_ENGINE Eng)
{
  RKG_PREEMPT_CUT Cut;
  UINT            Fence;
  LONG            ReqGen;
  LONG            Gen;
  ULONG           Sent = 0, Kept = 0, s;
  BOOLEAN         HwOk, WaitForTdr;
  KIRQL           Irql;

  if (InterlockedCompareExchange(&Eng->PreemptReq, 0, 0) == 0) {
    return;                                          // 提示性的快查；有请求时下面在锁里取
  }
  // 请求位、号与代数成组取走（与 RkgSchedPreemptRequest 同一把锁）
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  if (InterlockedExchange(&Eng->PreemptReq, 0) == 0) {
    KeReleaseSpinLock(&Eng->RetireLock, Irql);
    return;                                          // 复位清表刚把它撤掉
  }
  Fence = (UINT)Eng->PreemptFenceId;
  ReqGen = InterlockedCompareExchange(&Eng->PreemptReqGen, 0, 0);
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  Gen = InterlockedCompareExchange(&Eng->PreemptGen, 0, 0);
  if (ReqGen != Gen) {                               // 第一处：取请求
    RkgPreemptGenDropLog(Eng, "take", Fence, ReqGen, Gen);
    return;
  }
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  Gen = InterlockedCompareExchange(&Eng->PreemptGen, 0, 0);
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  WaitForTdr = Eng->SuspendResetPending;
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  if (WaitForTdr) {                                  // 保留原退役表供复位取受害组
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    return;
  }
  if (Gen != ReqGen) {                               // 第二处：拿到 HwGate 共享 + SchedLock 后
    RkgLockRelease(&Eng->SchedLock);
    RkgHwGateRelease(Eng);
    RkgPreemptGenDropLog(Eng, "after locks", Fence, ReqGen, Gen);
    return;
  }
  InterlockedIncrement(&Eng->WStat.MidPreempts);
  HwOk = (BOOLEAN)(Eng->State == RKGPU_ENGINE_READY && RkgSchedHwOk(Eng) && Eng->Faulted == 0);
  if (HwOk) {
    RkgSchedScanCompletionLocked(Eng);               // 已经做完的作业先收掉：它们的表项按完成上报，不必保留
  }
  RkgSchedPreemptCutLocked(Eng, &Cut);
  for (s = 0; s < Eng->CsgSlotCount && HwOk; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL || RkgPreemptSuspendWanted(G->Wddm ? 1u : 0u, (G->State == RKG_GROUP_ACTIVE) ? 1u : 0u,
                                             (G->HeldCount != 0 && RkgGroupHeldInFlight(G)) ? 1u : 0u) == 0u) {
      continue;                                      // 没有被切下、仍在执行的包：不用停
    }
    if (RkgSuspInFlight(Eng->Slots[s].Susp.Origin, Eng->Slots[s].Susp.SentAt) == 0u &&
        RkgGroupSuspendGateLocked(G, s, RKG_RG_CAUSE_PREEMPT) != RKG_RG_SUSPEND) {
      Kept++;                                        // 预留区不可达：挂起会写入页错误（原因行由挂起门写出）
      continue;
    }
    (VOID)RkgCsgSuspendRequestLocked(Eng, s, RKG_SUSP_PREEMPT, TRUE);   // 已在途时并入；tiler OOM 暂缓时只置位，应答等它发出并确认
    Sent++;
  }
  {
    PLIST_ENTRY E;                                   // 已经离槽、未完成作业冻在挂起缓冲里的组：计 mid_suspend

    for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
      RkgGroupNoteMidHeldLocked(Eng, CONTAINING_RECORD(E, RKG_GROUP, WddmLink));
    }
  }
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  if (Eng->PreemptWaiting) {
    GpuLog('W', "preempt: request %u arrived while an earlier one was still waiting; one DMA_PREEMPTED (latest id) will be sent", Fence);
  }
  Eng->PreemptWaiting = TRUE;
  Eng->PreemptWaitGen = ReqGen;
  Eng->PreemptWaitFenceId = Fence;                   // 应答报这一次取走的号；之后到达的请求不改它
  RkgRetireAdvanceLocked(Eng->Dev, Eng);             // 不用等挂起的组时当场报 DMA_PREEMPTED
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  GpuLog('I', "preempt: request %u: held %lu partial / %lu not started / %lu already done / %lu paging, %lu dropped; %lu group(s) "
         "asked to suspend, %lu kept running (reservation not linked); DMA_PREEMPTED goes out when they are off their slots",
         Fence, Cut.Partial, Cut.NotStarted, Cut.Done, Cut.Paging, Cut.Dropped, Sent, Kept);
  RkgEtwPreempt(Fence, RKG_ETW_PREEMPT_MID, Sent, (UINT)Eng->Dev->LastCompletedFenceId);
}


// ---- 页错误的肇事作业（软件调度与硬件队列共用） --------------------------------------------------------------------------
// 一个队列里的候选：CS_FAULT 已标错的作业 → 覆盖取出点的作业 → 未完成表头（规则见 hwq.h 的 RKG_FAULT_CAND）。SchedLock。
static RKG_JOB_X *
RkgQueueFaultCandLocked (RKG_QUEUE *Q, BOOLEAN ReadExtract, uint32_t *Rank)
{
  PLIST_ENTRY E;
  ULONG64     Extract = 0;

  if (Q == NULL || IsListEmpty(&Q->InFlight)) {
    return NULL;
  }
  for (E = Q->InFlight.Flink; E != &Q->InFlight; E = E->Flink) {
    RKG_JOB_X *X = CONTAINING_RECORD(E, RKG_JOB_X, J.Link);

    if (X->Error != STATUS_SUCCESS) {
      *Rank = RKG_FAULT_RANK_CSFAULT;
      return X;
    }
  }
  if (ReadExtract && Q->Iface != NULL) {
    KeMemoryBarrier();
    Extract = RkgRbOut(Q)->Extract;
    for (E = Q->InFlight.Flink; E != &Q->InFlight; E = E->Flink) {
      RKG_JOB_X *X = CONTAINING_RECORD(E, RKG_JOB_X, J.Link);

      if (JsJobCoversExtract(X->J.RingStart, X->J.RingEnd, Extract)) {
        *Rank = RKG_FAULT_RANK_EXTRACT;
        return X;
      }
    }
  }
  *Rank = RKG_FAULT_RANK_HEAD;
  return CONTAINING_RECORD(Q->InFlight.Flink, RKG_JOB_X, J.Link);
}

_Use_decl_annotations_
VOID
RkgSchedFaultCulpritLocked (PRKG_ENGINE Eng, ULONG VmId, BOOLEAN HwOk, RKG_FAULT_CULPRIT *Out)
{
  RKG_FAULT_CAND Cands[RKG_FAULT_CAND_MAX];
  RKG_JOB_X     *Jobs[RKG_FAULT_CAND_MAX];
  RKG_GROUP     *Groups[RKG_FAULT_CAND_MAX];
  uint32_t       Count = 0;
  uint32_t       Pick;
  ULONG          s, q;

  RtlZeroMemory(Out, sizeof(*Out));
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL || G->Vm == NULL || G->Vm->Id != VmId || G->State != RKG_GROUP_ACTIVE) {
      continue;                                      // 只认故障 VM 上在槽、ACTIVE 的组（RkgGroupKillVm 杀的同一批）
    }
    Out->Matched++;
    if (Out->HwContext == 0u && G->hHwContext != NULL) {
      Out->HwContext = (ULONG64)(ULONG_PTR)G->hHwContext;
    }
    if (HwOk) {
      RkgCsgFaultEventsLocked(Eng, s);              // 先收这个槽的 CS_FAULT / CS_FATAL，再取候选
      if (Eng->Slots[s].Group != G) {
        continue;
      }
    }
    for (q = 0; q < G->QueueCount && q < RKG_MAX_CS_PER_CSG && Count < RKG_FAULT_CAND_MAX; q++) {
      uint32_t   Rank = RKG_FAULT_RANK_HEAD;
      RKG_JOB_X *X = RkgQueueFaultCandLocked(G->Queues[q], HwOk, &Rank);

      if (X == NULL) {
        continue;
      }
      // 硬件队列的作业认运行时队列句柄，不认进度栅栏的 CPU 映射：提交可能不给这个映射（用建队列时给的那份）。
      Cands[Count].Rank = Rank;
      Cands[Count].HwJob = (X->hRtHwQueue != NULL) ? 1u : 0u;
      Cands[Count].FenceId = X->J.SubmissionFenceId;
      Cands[Count].Progress = X->HwProgressValue;
      Cands[Count].RtHandle = (uint64_t)(ULONG_PTR)X->hRtHwQueue;
      Jobs[Count] = X;
      Groups[Count] = G;
      Count++;
    }
  }
  Out->Cands = Count;
  Pick = RkgFaultCulpritPick(Cands, Count);
  if (Pick < Count) {
    Out->Job = &Jobs[Pick]->J;
    Out->Group = Groups[Pick];
    Out->Rank = Cands[Pick].Rank;
  }
}

// 页错误的页表层级：异常码低 3 位 = LPAE 硬件级（0 = 根）的那几类（TRANSLATION / PERMISSION / TRANSTAB_BUS /
// ACCESS_FLAG：0xC0..0xDB）换成叶 = 0 的口径；其余报 0。
static ULONG
RkgFaultLevel (ULONG Status)
{
  ULONG Exc = Status & 0xFFu;

  return (Exc >= 0xC0u && Exc <= 0xDBu && (Exc & 7u) <= 3u) ? 3u - (Exc & 7u) : 0u;
}

// 肇事作业的退役项在哪里（RkgPfPlan 的输入，pfplan.h 的 RKG_PFP_AT_*）。SchedLock：保留与认领都在这把锁下改 Link 与 Held。
//  - 在退役表上：Link 在 Eng->RetireList 上、Held 为 FALSE；
//  - 被保留：Link 在组的 HeldList 上、Held 为 TRUE（抢占切下，原号已随应答移出系统的硬件队列）；
//  - 已清表：Link 自环——组还活着时保留项被放弃（散列对不上、或没等到重提交就来了新包）而作业仍在执行，
//    或复位清过表；这个号同样不在系统的硬件队列里。
static uint32_t
RkgFaultWhereLocked (const RKG_JOB *J)
{
  const RKG_FENCE_TRACK *T = (J != NULL) ? J->Track : NULL;

  if (T == NULL) {
    return RKG_PFP_AT_NONE;
  }
  if (IsListEmpty(&T->Link)) {
    return RKG_PFP_AT_CLEARED;
  }
  return T->Held ? RKG_PFP_AT_HELD : RKG_PFP_AT_RETIRE;
}

// 软件调度的页错误记到肇事作业的退役项上（调度线程，SchedLock 下调，作业还在未完成表上）。退役项在退役表上时，这一项
// 到达表头时由 RkgRetireAdvanceLocked 报 DMA_PAGE_FAULTED，它之前的提交先报完成；在保留表上时，故障随项等重提交认领
// （RkgWddmReclaim）换成新号进退役表，组被杀时保留项不丢（group.c 的 RkgGroupTermPostLocked）。
static VOID
RkgFaultQueueOnTrackLocked (PRKG_ENGINE Eng, RKG_JOB *J, const RKG_FAULT_INFO *F)
{
  RKG_DMA_FAULT_PLAN Dma;
  ULONG              Access = (F->Status >> 8) & 3u;

  // Access 3 = AS_FAULTSTATUS_ACCESS_TYPE_WRITE（panthor_mmu.c access_type_name）；找到了肇事包，不置 FENCE_INVALID
  (VOID)RkgDmaFaultPlan(1u, (Access == 3u) ? 1u : 0u, &Dma);
  RkgTrackSetFault(Eng, J->Track, RKG_TRACK_FAULT_PAGE, F->hDxgkProcess, F->Addr, Dma.Flags, RkgFaultLevel(F->Status));
}

// ---- 页错误上报（RkgVmHandleFaults 之后、不持锁） ------------------------------------------------------------------------
// 归属在杀组之前取：杀组把未完成作业全部退役（RkgJobRetire 摘表），杀完再扫未完成表就是空的。vm.c 先调本函数、再调
// RkgGroupKillVm；肇事作业只在这里经 RkgSchedFaultCulpritLocked 选一次，软件调度的作业把 fence 写回 F，杀组不再另选
// （两次之间放过 SchedLock，另选可能选到别的作业，故障就记在一项上、报的却是另一个 fence）。
//  - 软件调度（没有声明硬件调度）：肇事作业是软件调度的作业时，按 RkgPfPlan（pfplan.h）的结果把故障现场记到它的退役项
//    或保留项上（RkgFaultQueueOnTrackLocked），或记下肇事组、等杀组之后记给这个上下文的下一次提交；位置写进
//    Eng->PfMark[AS 号]（render.h 的 RKG_PF_MARK），RkgSchedReportFaults 据此定去向。DMA_PAGE_FAULTED 都由退役表按序
//    报出，号是那一项到表头时的号。
//  - 硬件队列：肇事作业是硬件队列的作业时载它的进度值与运行时队列句柄；没有时退到组的硬件上下文
//    （RkgHwqFaultAttribute）。进度值取自 CS 故障事件定下的那一笔，与 panthor 按取出点定位作业相同
//    [参考: ref/linux/panthor/panthor_sched.c:1521-1555]。已声明硬件调度时手上必须有能归属的对象：系统在
//    VidSchiProcessHwQueuePageFaultedDpc 里没有可归属的对象就判 0x119/0xD。
// HwGate 共享在本函数里取（等的只有 ResetFromTimeout 那一段），锁序 HwGate → SchedLock → RetireLock。
_Use_decl_annotations_
BOOLEAN
RkgHwqFaultPlanFor (PRKG_ENGINE Eng, RKG_FAULT_INFO *F, RKG_HWQ_FAULT_PLAN *Plan)
{
  RKG_FAULT_CULPRIT    C;
  RKG_HWQ_FAULT_SRC    Src;
  RKG_PFP_IN           Pin;
  RKG_PFP_OUT          Pf;
  RKG_PF_MARK         *Mark;
  uint32_t             Why = RKG_HWQ_FAULT_SRC_NONE;
  ULONG                HwSchActive;
  BOOLEAN              HwOk;
  BOOLEAN              HwJob;
  ULONG                s, q;

  if (Eng == NULL || F == NULL || Plan == NULL) {
    return FALSE;
  }
  RtlZeroMemory(&Src, sizeof(Src));
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  HwOk = (BOOLEAN)(Eng->State == RKGPU_ENGINE_READY && Eng->Faulted == 0 && RkgSchedHwOk(Eng));
  HwSchActive = (Eng->HwSchActive != 0) ? 1u : 0u;
  RkgSchedFaultCulpritLocked(Eng, F->VmId, HwOk, &C);
  if (C.Job != NULL && C.Job->Track != NULL) {
    F->FenceId = C.Job->SubmissionFenceId;           // DMA_PAGE_FAULTED.FaultedFenceId
    F->FenceValid = TRUE;
  }
  // 节点是不是硬件调度节点：已声明硬件调度，或肇事作业属于硬件队列（硬件队列只在硬件调度下由系统建）
  HwJob = (BOOLEAN)(C.Job != NULL && CONTAINING_RECORD(C.Job, RKG_JOB_X, J)->hRtHwQueue != NULL);
  Pin.HwSchNode = (HwSchActive != 0u || HwJob) ? 1u : 0u;
  Pin.Where = (C.Job != NULL && !HwJob) ? RkgFaultWhereLocked(C.Job) : RKG_PFP_AT_NONE;
  Pin.Fence = 0u;
  Pin.LastCompleted = 0u;
  Pin.LastSubmitted = 0u;
  (VOID)RkgPfPlan(&Pin, &Pf);
  Mark = (F->As < GPU_AS_COUNT) ? &Eng->PfMark[F->As] : NULL;
  if (Mark != NULL) {
    RtlZeroMemory(Mark, sizeof(*Mark));
  }
  if (HwJob) {
    RKG_JOB_X *X = CONTAINING_RECORD(C.Job, RKG_JOB_X, J);

    Src.JobValid = 1u;
    Src.JobProgress = X->HwProgressValue;
    Src.JobRtHandle = (uint64_t)(ULONG_PTR)X->hRtHwQueue;
  } else if (Mark != NULL && (Pf.Action == RKG_PFP_RECORD_RETIRE || Pf.Action == RKG_PFP_RECORD_HELD)) {
    RkgFaultQueueOnTrackLocked(Eng, C.Job, F);
    Mark->Valid = TRUE;
    Mark->Where = (UCHAR)Pin.Where;
  } else if (Mark != NULL && Pf.Action == RKG_PFP_RECORD_NEXT && C.Group != NULL) {
    Mark->Valid = TRUE;
    Mark->Where = (UCHAR)Pin.Where;
    Mark->Group = C.Group;
    Mark->GroupHandle = C.Group->Handle;
    Mark->Fence = C.Job->SubmissionFenceId;
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  Src.HwSchActive = HwSchActive;
  Src.HwContext = C.HwContext;
  // 句柄核在锁外（表的锁不与 SchedLock 嵌套）：系统认不得的句柄不能进载荷，降级到组的硬件上下文，再没有就不报
  if (Src.JobValid != 0u) {
    Src.JobRtLive = (RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)Src.JobRtHandle, F->hDxgkProcess) != FALSE) ? 1u : 0u;
  }
  (VOID)RkgHwqFaultAttribute(&Src, Plan, &Why);
  if (Why == RKG_HWQ_FAULT_SRC_NONE && HwSchActive != 0u) {
    // 没有可归属的对象：这一条报不出去（系统判 0x119 子类型 0xD）。把判定依据写全——槽数、匹配到的组数、候选数与取出
    // 依据，再逐槽打出本 VM 的组的实际取值（状态、队列数、各队列表头的进度值与运行时队列句柄）。匹配组数为 0 说明
    // 槽 / VM / 状态这道门没过，候选数为 0 而匹配组数为 1 说明这些队列的未完成表是空的。
    LONG Nth = InterlockedIncrement(&RkgHwqFaultNoSource);

    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('D', "hwq: page fault attribution: AS%lu vm %lu va %llx: no source (slots %lu, groups matched %lu, in-flight "
             "candidates %lu, culprit %s rank %lu): the fault is logged without a notification, later occurrences are only "
             "counted (#%ld)", F->As, F->VmId, F->Addr, Eng->CsgSlotCount, C.Matched, C.Cands,
             (C.Job == NULL) ? "none" : ((Src.JobValid != 0u) ? "a hardware queue job with an unknown runtime queue handle"
                                                              : "a software-scheduled job"), C.Rank, Nth);
      if (Src.JobValid != 0u && Src.JobRtLive == 0u) {
        GpuLog('W', "hwq: page fault attribution: AS%lu vm %lu va %llx: the culprit job's runtime hw queue %p is not a handle "
               "the system handed over for process %p in this device start (queue destroyed, device restarted, or another "
               "process's queue): not reported against it, dxgmms2 cannot resolve it and reads a null object (0xD1) (#%ld)",
               F->As, F->VmId, F->Addr, (PVOID)(ULONG_PTR)Src.JobRtHandle, F->hDxgkProcess, Nth);
      }
    }
    if (Nth <= 8) {
      RkgLockAcquire(&Eng->SchedLock);
      for (s = 0; s < Eng->CsgSlotCount; s++) {
        RKG_GROUP *G = Eng->Slots[s].Group;

        if (G == NULL) {
          continue;                                  // 槽里没有组：不打这一槽；有组的槽都打，好与"别的 VM 的组"分开
        }
        GpuLog('D', "hwq: page fault attribution: slot %lu group %u state %u vm %lu queues %u%s", s, G->Handle, G->State,
               (G->Vm != NULL) ? G->Vm->Id : 0, G->QueueCount,
               (G->Vm != NULL && G->Vm->Id == F->VmId) ? ", this VM" : ", another VM");
        if (G->Vm == NULL || G->Vm->Id != F->VmId) {
          continue;                                  // 别的 VM 的组只打上面那一行；队列明细只给本次故障的 VM
        }
        for (q = 0; q < G->QueueCount && q < RKG_MAX_CS_PER_CSG; q++) {
          RKG_QUEUE *Q = G->Queues[q];
          RKG_JOB_X *X;

          if (Q == NULL) {
            GpuLog('D', "hwq: page fault attribution: slot %lu group %u cs %lu: no queue object, this VM", s, G->Handle, q);
            continue;
          }
          if (IsListEmpty(&Q->InFlight)) {
            GpuLog('D', "hwq: page fault attribution: slot %lu group %u cs %lu: the in-flight list is empty, this VM", s, G->Handle, q);
            continue;
          }
          X = CONTAINING_RECORD(Q->InFlight.Flink, RKG_JOB_X, J);
          GpuLog('D', "hwq: page fault attribution: slot %lu group %u cs %lu: head progress %llu runtime queue %p, this VM", s,
                 G->Handle, q, X->HwProgressValue, X->hRtHwQueue);
        }
      }
      RkgLockRelease(&Eng->SchedLock);
    }
  }
  // vm.c 只把 Plan 的 Progress 与 RtHandle 存进现场（RKG_FAULT_INFO 的字段是固定的）：没有肇事作业时把组的硬件
  // 上下文句柄放进 RtHandle，上报时按 Progress 为 0 认回来（RkgSchedReportFaults）。
  if (Plan->Progress == 0u) {
    Plan->RtHandle = Plan->HwContext;
  }
  return (BOOLEAN)(Plan->Kind == RKG_HWQ_FAULT_HWQUEUE);
}

// hwq_calc.c 的 RkgDmaFaultPlan 用 RKG_PF_* 填 PageFaultFlags（主机单测不引 d3dkmdt.h），这里核对与 SDK 同值。
C_ASSERT(RKG_PF_WRITE == DXGK_PAGE_FAULT_WRITE);
C_ASSERT(RKG_PF_FENCE_INVALID == DXGK_PAGE_FAULT_FENCE_INVALID);
C_ASSERT(RKG_PF_ADAPTER_RESET_REQUIRED == DXGK_PAGE_FAULT_ADAPTER_RESET_REQUIRED);
C_ASSERT(RKG_PF_ENGINE_RESET_REQUIRED == DXGK_PAGE_FAULT_ENGINE_RESET_REQUIRED);
C_ASSERT(RKG_PF_FATAL_HARDWARE_ERROR == DXGK_PAGE_FAULT_FATAL_HARDWARE_ERROR);
C_ASSERT(RKG_PF_HW_CONTEXT_VALID == DXGK_PAGE_FAULT_HW_CONTEXT_VALID);
C_ASSERT(RKG_PF_PROCESS_HANDLE_VALID == DXGK_PAGE_FAULT_PROCESS_HANDLE_VALID);

static LONG RkgDmaFaultSkipped;                    // 软件调度下没发 DMA_PAGE_FAULTED 的页错误次数（调度线程写）

// 软件调度下找不到肇事作业的页错误不发通知（RkgDmaFaultPlan 返回 0）：带 FENCE_INVALID 的 DMA_PAGE_FAULTED 会被系统搬进
// 处理硬件队列页错误的 DPC，那里没有硬件上下文可归属就判 0x119 子类型 0xD。组已由 RkgGroupKillVm 判 FATAL_FAULT 并终止，
// 该 VM 上没有在途作业，不发通知也没有 fence 等着退役。原因只在第一次写全，之后每次只写现场与计数。
static VOID
RkgDmaFaultSkipLog (const RKG_FAULT_INFO *F, ULONG Exc, ULONG Access, ULONG Flags, ULONG Level)
{
  LONG Nth = InterlockedIncrement(&RkgDmaFaultSkipped);
  CHAR VmText[RKG_PV_ATTR_TEXT_MAX];                // 归属后缀（宿主进程为空串），与现场行同一个
  PCSTR Vm = RkgProcessVmAttrFormat(&F->Vm, "faults", VmText, sizeof(VmText));

  if (Nth == 1) {
    GpuLog('W', "pagefault: DMA_PAGE_FAULTED AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) flags 0x%lx level %lu "
           "process %p%s not reported: no faulting job in flight (FENCE_INVALID); with software scheduling the system moves such a "
           "fault to the hardware queue page fault DPC, which records 0x119 subtype 0xD without a hardware context; the groups "
           "on this VM were terminated with FATAL_FAULT (#%ld; later occurrences log the fault only)", F->As, F->VmId, F->Addr,
           F->Status, Exc, Access, Flags, Level, F->hDxgkProcess, Vm, Nth);
  } else {
    GpuLog('W', "pagefault: DMA_PAGE_FAULTED AS%lu vm %lu va %llx status %08x flags 0x%lx process %p%s not reported: no faulting "
           "job in flight (#%ld)", F->As, F->VmId, F->Addr, F->Status, Flags, F->hDxgkProcess, Vm, Nth);
  }
}

// 肇事项已不在任何表上（RKG_PFP_RECORD_NEXT）：这个号不在系统的硬件队列里，当场报是 0x119 子类型 1，抬到最后完成值
// 又会被系统忽略。组被杀之后（调度线程，不持锁调用，vm.c 已调过 RkgGroupKillVm），把故障记在组上（RKG_GROUP.PfNext）：
// 这个上下文的下一次提交（不论是不是重提交）接过它，按自己的号进退役表、到表头时报（RkgPfNextTakeLocked）。组没被判死、
// 已在销毁、已找不到或组上已记着一条时不记，只写日志。HwGate 共享 → SchedLock。
static VOID
RkgPfDeferToNext (PRKG_ENGINE Eng, const RKG_FAULT_INFO *F, const RKG_PF_MARK *M, ULONG Flags, ULONG Level)
{
  RKG_GROUP *G;
  PCSTR      Why = NULL;
  PVOID      Ctx = NULL;

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  G = RkgWddmGroupFindLocked(Eng, M->Group, M->GroupHandle);
  if (G == NULL) {
    Why = "the context is gone";
  } else if (G->Destroyed) {
    Why = "the context is being destroyed";
  } else if (RkgGroupCanAccept(G)) {
    Why = "the group was not judged dead and keeps running";
  } else if (G->PfNext.Valid) {
    Why = "the context already carries a page fault for its next submission";
  } else {
    G->PfNext.Valid = TRUE;
    G->PfNext.Kind = RKG_TRACK_FAULT_PAGE;
    G->PfNext.FromFence = M->Fence;
    G->PfNext.Process = F->hDxgkProcess;
    G->PfNext.Va = F->Addr;
    G->PfNext.Flags = Flags;
    G->PfNext.Level = Level;
    Ctx = G->SchedLogContext;
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (Why == NULL) {
    GpuLog('W', "pagefault: fence %u (AS%lu vm %lu, wddm group %lu, context %p) is on no table any more (its held entry was "
           "dropped while the group kept running): not reported now, the page fault at va %llx goes out with the next "
           "submission of this context", M->Fence, F->As, F->VmId, M->GroupHandle, Ctx, F->Addr);
  } else {
    GpuLog('W', "pagefault: fence %u (AS%lu vm %lu, wddm group %lu) is on no table any more: the page fault at va %llx is "
           "not reported (%s)", M->Fence, F->As, F->VmId, M->GroupHandle, F->Addr, Why);
  }
}

// 软件调度的页错误：故障已记在肇事作业的退役项或保留项上（RkgHwqFaultPlanFor）的，这里只写现场行，DMA_PAGE_FAULTED 由
// 退役表在它之前的提交都完成之后报出（RkgRetireAdvanceLocked）；系统按 FaultedFenceId 把节点的完成值抬到它，当场报会让
// 仍在别的槽上执行的更早提交被系统当成已完成 [SDK: d3dkmddi.h 的 DmaFaulted]。肇事项已不在任何表上时交给这个上下文
// 的下一次提交（RkgPfDeferToNext）。找不到肇事作业时不报（RkgDmaFaultSkipLog）。去向只照 RkgPfPlan（pfplan.h）的结果。
static VOID
RkgSchedReportFaults (PRKG_ENGINE Eng, const RKG_FAULT_INFO *F, ULONG Count)
{
  PGPU_DEVICE Dev = Eng->Dev;
  BOOLEAN     AnyQueued = FALSE;
  ULONG       i;

  for (i = 0; i < Count; i++) {
    RKG_HWQ_FAULT_PLAN              Hwq;
    RKG_DMA_FAULT_PLAN              Dma;
    RKG_PFP_IN                      Pin;
    RKG_PFP_OUT                     Pf;
    ULONG                           Exc = F[i].Status & 0xFFu;
    ULONG                           Access = (F[i].Status >> 8) & 3u;
    ULONG                           Flags;
    ULONG                           Level = RkgFaultLevel(F[i].Status);
    RKG_PF_MARK                     Mark;
    PCSTR                           Tail;
    CHAR                            VmText[RKG_PV_ATTR_TEXT_MAX];   // 归属后缀（宿主进程为空串）

    // Access 3 = AS_FAULTSTATUS_ACCESS_TYPE_WRITE（panthor_mmu.c access_type_name）；FENCE_INVALID 只在确实找不到肇事包时置
    (VOID)RkgDmaFaultPlan(F[i].FenceValid ? 1u : 0u, (Access == 3u) ? 1u : 0u, &Dma);
    Flags = Dma.Flags;
    // 硬件队列所在 VM 的页错误报 HWQUEUE_PAGE_FAULTED（进度栅栏号与运行时队列句柄）；软件调度的上下文走下面的
    // DMA 路径。归属已在杀组之前存进现场（HwqValid），这里只按现场填载荷，不再扫未完成表。没有肇事作业时 HwqRtHandle
    // 存的是组的硬件上下文句柄（见 RkgHwqFaultPlanFor），这里认回来；已声明硬件调度时无论有没有找到作业都不走
    // DMA 路径——系统把页错误都交给处理硬件队列页错误的 DPC，那个 DPC 没有可归属的对象就判 0x119 子类型 0xD。
    // 运行时队列句柄按 RkgHwqRtHandleLive 再核一次：归属到这里之间同步例程与 DPC 还要跑一段，队列可能已经拆了。
    {
      RKG_HWQ_FAULT_SRC Src;
      uint64_t          RtHandle = F[i].HwqRtHandle;
      uint64_t          HwContext = 0;

      if (F[i].HwqValid && F[i].HwqProgress == 0u) {
        HwContext = RtHandle;
        RtHandle = 0u;
      }
      RtlZeroMemory(&Src, sizeof(Src));
      Src.HwSchActive = (Eng->HwSchActive != 0) ? 1u : 0u;
      Src.JobValid = F[i].HwqValid ? 1u : 0u;
      Src.JobProgress = F[i].HwqProgress;
      Src.JobRtHandle = RtHandle;
      Src.JobRtLive = (RtHandle != 0u &&
                       RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)RtHandle, F[i].hDxgkProcess) != FALSE) ? 1u : 0u;
      Src.HwContext = HwContext;
      (VOID)RkgHwqFaultAttribute(&Src, &Hwq, NULL);
    }
    // 去向：硬件调度节点（RkgHwqFaultPlan 判为 HWQUEUE 的条件相同）现在报类型 12；软件调度按归属时记下的位置
    RtlZeroMemory(&Mark, sizeof(Mark));
    if (F[i].As < GPU_AS_COUNT) {
      Mark = Eng->PfMark[F[i].As];
      RtlZeroMemory(&Eng->PfMark[F[i].As], sizeof(Eng->PfMark[F[i].As]));
    }
    Pin.HwSchNode = (Hwq.Kind == RKG_HWQ_FAULT_HWQUEUE) ? 1u : 0u;
    Pin.Where = Mark.Valid ? (uint32_t)Mark.Where : RKG_PFP_AT_NONE;
    Pin.Fence = 0u;
    Pin.LastCompleted = 0u;
    Pin.LastSubmitted = 0u;
    (VOID)RkgPfPlan(&Pin, &Pf);
    if (Pf.Action == RKG_PFP_REPORT_HWQ) {
      ULONG HwFlags = Flags & ~(ULONG)DXGK_PAGE_FAULT_FENCE_INVALID;

      InterlockedIncrement(&Eng->WStat.PageFaults);
      GpuLog('W', "pagefault: HWQUEUE_PAGE_FAULTED AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) progress "
             "fence %llu rt hw queue %p hw context %p%s%s process %p%s", F[i].As, F[i].VmId, F[i].Addr, F[i].Status, Exc,
             Access, Hwq.Progress, (Hwq.HwContextValid != 0) ? NULL : (PVOID)(ULONG_PTR)Hwq.RtHandle,
             (Hwq.HwContextValid != 0) ? (PVOID)(ULONG_PTR)Hwq.HwContext : NULL,
             (Hwq.FenceInvalid != 0) ? " (FENCE_INVALID)" : "",
             (Hwq.Report == 0u) ? ", not reported: nothing to attribute it to" : "", F[i].hDxgkProcess,
             RkgProcessVmAttrFormat(&F[i].Vm, "faults", VmText, sizeof(VmText)));
      RkgHwqReportPageFaulted(Dev, &Hwq, F[i].Addr, HwFlags, Level, F[i].hDxgkProcess);
      continue;
    }
    if (Pf.Action != RKG_PFP_RECORD_RETIRE && Pf.Action != RKG_PFP_RECORD_HELD && Pf.Action != RKG_PFP_RECORD_NEXT) {
      RkgDmaFaultSkipLog(&F[i], Exc, Access, Flags, Level);   // RKG_PFP_LOG_ONLY：找不到肇事作业
      continue;
    }
    InterlockedIncrement(&Eng->WStat.PageFaults);
    if (Pf.Action == RKG_PFP_RECORD_RETIRE) {
      AnyQueued = TRUE;
      Tail = "queued on the retire entry, DMA_PAGE_FAULTED follows when every earlier fence has completed";
    } else if (Pf.Action == RKG_PFP_RECORD_HELD) {
      Tail = "queued on the held entry (the submission was preempted and left the system's hardware queue), "
             "DMA_PAGE_FAULTED goes out with the fence of its resubmission";
    } else {
      Tail = "the faulting submission is on no table any more, DMA_PAGE_FAULTED goes out with the next submission of "
             "this context once the group is dead";
    }
    // 宿主进程不加后缀；虚拟机进程加所属虚拟机的 GUID、来宾进程名与这台虚拟机的页错误计数（判不出写 vm unknown）。
    // 上报给系统的内容（FaultedProcessHandle 等）不变。
    GpuLog('W', "pagefault: page fault AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) fence %u level %lu "
           "process %p%s: %s", F[i].As, F[i].VmId, F[i].Addr, F[i].Status, Exc, Access, F[i].FenceId, Level,
           F[i].hDxgkProcess, RkgProcessVmAttrFormat(&F[i].Vm, "faults", VmText, sizeof(VmText)), Tail);
    if (Pf.Action == RKG_PFP_RECORD_NEXT) {
      RkgPfDeferToNext(Eng, &F[i], &Mark, Flags, Level);
    }
  }
  RtlZeroMemory(Eng->PfMark, sizeof(Eng->PfMark));   // 本轮没有对上现场的记号作废（下一轮重新归属）
  if (AnyQueued) {
    RkgRetireAdvance(Dev);                           // 肇事组已被杀，它之前的提交若都已完成，故障这时就报出
  }
}

// ---- 引擎进展（QueryEngineStatus 接 LastProgress） ----
_Use_decl_annotations_
BOOLEAN
RkgSchedEngineResponsive (PRKG_ENGINE Eng, PULONG StallMs)
{
  ULONG64 Now = GpuNow100ns();
  ULONG64 Oldest = 0;
  ULONG64 Stall;
  BOOLEAN Any = FALSE;
  ULONG   s, q;

  RkgLockAcquire(&Eng->SchedLock);
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = Eng->Slots[s].Group;

    if (G == NULL) {
      continue;
    }
    for (q = 0; q < G->QueueCount; q++) {
      RKG_QUEUE *Q = G->Queues[q];

      if (!IsListEmpty(&Q->InFlight) && (!Any || Q->LastProgress < Oldest)) {
        Oldest = Q->LastProgress;
        Any = TRUE;
      }
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  if (!Any) {
    *StallMs = 0;
    return TRUE;
  }
  Stall = (Now > Oldest) ? (Now - Oldest) / 10000u : 0;
  *StallMs = (Stall > MAXULONG) ? MAXULONG : (ULONG)Stall;
  return (BOOLEAN)(Stall <= Eng->JobTimeoutMs);
}

// ---- 新路径计数汇总（0xE01 不升 ABI，只进日志） ----
_Use_decl_annotations_
VOID
RkgWStatLog (PGPU_DEVICE Dev, PCSTR Why)
{
  PRKG_ENGINE Eng = (Dev != NULL) ? Dev->Eng : NULL;
  RKG_WSTAT  *W;

  if (Eng == NULL) {
    return;
  }
  W = &Eng->WStat;
  GpuLog('I', "sched counts (%s): ctx %ld/%ld rej %ld; submit %ld rej %ld dead %ld null %ld jobs %ld pushed %ld; bind %ld wait %ld "
         "fail %ld; retired %ld reports %ld table %lu; preempt %ld removed %ld reported %ld; pagefault %ld coldlost %ld/%ld; "
         "tdr_flushed %ld; "
         "paging_while_inflight %ld; suspend %ld timeout %ld resume %ld; evict_for_as %ld bind_as_full %ld; stop_offslot %ld; "
         "prio_reorder %ld prio_map %ld; rotate %ld rotate_vm %ld frozen_max %ld; fence submitted %ld "
         "completed %ld; null_ctx %ld/%ld null_submit %ld",
         Why, W->CtxCreated, W->CtxDestroyed, W->CtxRejected,
         W->Submits, W->SubmitRejected, W->SubmitDead,
         W->NullUser, W->Jobs, W->Pushed, W->Binds,
         W->BindWaits, W->BindFails, W->Retired, W->Reports, Eng->RetireCount, W->PreemptReq, W->PreemptRemoved, W->PreemptReported,
         W->PageFaults, W->ColdLost, W->ColdSubmits, W->TdrFlushed, W->PagingWhileInflight, W->Suspends, W->SuspendTimeouts,
         W->Resumes, W->EvictForAs,
         W->BindAsFull, W->StopOffslot, W->PrioReorders, W->PrioMap, W->Rotates, W->RotateVms, W->FrozenMax,
         Dev->LastSubmittedFenceId, Dev->LastCompletedFenceId,
         W->NullCtxCreated, W->NullCtxDestroyed, W->NullCtxSubmits);           // 空上下文计数
  // 中途抢占与保留项这一组另起一行：它们原来挂在 sched counts 的尾巴上，而那一行实测在板上被截在 510 字符
  //（GPU_LOG_LINE_MAX 是 512，log.c），mid_resume 之后到 mid_susp_ack_max 根本打不出来。拆开之后每行都在限内；
  // 主机侧按"尾部字段在不在"判截断（test/kshim 的 offslot-back-counts），不看长度，因为 kshim 自己也截断。
  GpuLog('I', "sched mid (%s): mid_preempt %ld mid_suspend %ld mid_resume %ld mid_abandon %ld mid_resub %ld "
         "mid_skip %ld mid_drop %ld held_paging %lu susp_escalate %ld mid_susp_ack_max %ld",
         Why, W->MidPreempts, W->MidSuspends, W->MidResumes, W->MidAbandons, W->MidResubmits, W->MidSkips, W->MidDrops,
         Eng->HeldPagingCount, W->SuspEscalates, W->MidSuspAckMax);
  // 提交等重新绑槽的读数再单独一行（理由同上）。
  GpuLog('I', "sched offslot (%s): submit %ld back %ld us %ld max %ld idle_keep %ld slot_kept %ld reorder_skip %ld",
         Why, W->OffSlotSubmits, W->OffSlotBacks, W->OffSlotBackUs, W->OffSlotBackMax, W->IdleKeeps, W->SlotKept,
         W->ReorderSkips);
  if (Eng->CrossGroupOrder != 0) {                   // 诊断开关打开时另写一行（关时只有上面的汇总行）
    GpuLog('I', "sched order gate (%s): held %ld released %ld wait total %lld us max %lld us", Why, Eng->OrderHolds,
           Eng->OrderReleases, Eng->OrderWait100ns / 10, Eng->OrderWaitMax100ns / 10);
  }
}

// 汇总行的变化签名：只用来判断计数有没有变化，不是对外可比的标识。两个节点 fence 与每个计数都按 32 位原样零扩展，
// 再按无符号 64 位乘加、按 2^64 取模——无符号的回绕有定义，计数再大也不出错。任一个计数单独变化都改变签名：
// 3 与 2^64 互素，变化的差值乘以 3 的幂之后仍非零。
ULONG64
RkgWStatSigCalc (_In_reads_(N) const volatile LONG *P, ULONG N, LONG Completed, LONG Submitted)
{
  ULONG64 Sum = (ULONG64)(ULONG)Completed * 131u + (ULONG64)(ULONG)Submitted;
  ULONG   i;

  for (i = 0; i < N; i++) {
    Sum = Sum * 3u + (ULONG64)(ULONG)P[i];
  }
  return Sum;
}

// 汇总行是否要打：整份计数与节点 fence 的变化签名（变了才打）
static ULONG64
RkgWStatSig (PRKG_ENGINE Eng)
{
  return RkgWStatSigCalc((const volatile LONG *)&Eng->WStat, (ULONG)(sizeof(Eng->WStat) / sizeof(LONG)),
                         Eng->Dev->LastCompletedFenceId, Eng->Dev->LastSubmittedFenceId);
}

// ---- 调度线程 ----

// 第 1 段活动期间写穿日志也要跟上：第 1 段里蓝屏时 recover.sh 取到的文件才不缺
// 最后一段。每轮末尾调（PASSIVE、不持任何锁）：环里有新内容就落盘，限速 ≥ RKG_LOG_PERSIST_MS 一次；新内容里有 'W'/'E' 行
// 就立即落盘。被限速挡下的内容记下到期时刻 *Due（0 = 没有待落盘的），主循环的等待超时不超过它，所以最迟约 1 s 后补上。
// 落盘由落盘线程做：本线程只叫醒它（GpuLogPersistAsync），不做文件 I/O——写穿文件的写入加刷盘用时没有上限（开发板实测
// 每次约 5 ms），这期间绑槽、抢占与看门狗全停（判定与开发板现场见 hwq.h 的 RkgSchedPersistPlan）。落盘线程还没建时才同步写已打开的文件
// （GpuLogPersistIfOpen，不新开文件；LiveLog = 0 时什么也不做）。
#define RKG_LOG_PERSIST_MS       1000u

static VOID
RkgSchedLogPersist (_Inout_ ULONG64 *Seen, _Inout_ ULONG64 *Last, _Inout_ ULONG64 *Due)
{
  BOOLEAN              Warn = FALSE;
  ULONG64              End = GpuLogScanNew(*Seen, &Warn);
  RKG_SCHED_PERSIST_IN In;
  uint32_t             Plan;

  In.Now = GpuNow100ns();
  In.Last = *Last;
  In.PeriodTicks = (ULONG64)RKG_LOG_PERSIST_MS * 10000u;
  In.NewData = (End != *Seen) ? 1u : 0u;
  In.Deferred = (*Due != 0) ? 1u : 0u;
  In.Warn = Warn ? 1u : 0u;
  In.ThreadRunning = 1u;                             // 先按落盘线程在跑判；叫醒失败（线程不在）时再改走同步写
  Plan = RkgSchedPersistPlan(&In);
  if (Plan == RKG_SCHED_PERSIST_NONE) {
    return;                                          // 没有新内容，也没有被限速挡下的
  }
  *Seen = End;
  if (Plan == RKG_SCHED_PERSIST_DEFER) {
    *Due = *Last + In.PeriodTicks;
    return;
  }
  if (!GpuLogPersistAsync()) {
    GpuLogPersistIfOpen();                           // 落盘线程还没建（驱动加载后的头几秒）：这一次同步写
  }
  *Last = GpuNow100ns();
  *Due = 0;
}

// 调度线程记下正在做的步骤（未绑槽看护的日志行用；两次原子写，不拿锁）。
static __inline VOID
RkgSchedPhaseSet (PRKG_ENGINE Eng, LONG Phase)
{
  InterlockedExchange64(&Eng->SchedPhaseAt, (LONG64)GpuNow100ns());
  InterlockedExchange(&Eng->SchedPhase, Phase);
}

static PCSTR
RkgSchedPhaseName (LONG Phase)
{
  switch (Phase) {
    case RKG_SCHED_PHASE_WAIT:      return "waiting for a wake";
    case RKG_SCHED_PHASE_ROUND:     return "taking events, page faults and the preempt request";
    case RKG_SCHED_PHASE_LOCKED:    return "taking HwGate and SchedLock, or binding and pushing under them";
    case RKG_SCHED_PHASE_SYSTEM:    return "no-group submissions and retire reports";
    case RKG_SCHED_PHASE_HOUSEKEEP: return "tiler OOM, group release, watchdog and counters";
    case RKG_SCHED_PHASE_LOG:       return "log persist at the end of the round";
    default:                        return "?";
  }
}

// 一轮里走到哪一步、哪一步最久（停顿行写出这一句）。只在调度线程内用，不新增 RKG_ENGINE 的字段。
typedef struct _RKG_SCHED_STEPS {
  ULONG64 Since;      // 进入当前步骤的时刻（0 = 下一步只换步骤，不计上一步的用时）
  ULONG64 Worst;      // 本轮最长的一步用了多久
  LONG    WorstPhase; // 那一步是哪一步（RKG_SCHED_PHASE_*）
  LONG    Phase;      // 当前步骤
} RKG_SCHED_STEPS;

// 停顿行的限速与计数：写过的最长一轮、上一次写行的时刻、超过上限的轮数。
typedef struct _RKG_SCHED_STALL_LOG {
  ULONG64 At;        // 上一次写行的时刻（0 = 还没写过）
  ULONG64 Record;    // 已经写过的最长一轮（更长的一轮不受限速）
  ULONG   Slow;      // 超过 RKG_SCHED_STALL_MS 的轮数
} RKG_SCHED_STALL_LOG;

// 进入下一步：把上一步的用时记进最长的一步，再发布新的步骤（发布值给未绑槽看护与 HwGate 读数用）。
static VOID
RkgSchedStep (PRKG_ENGINE Eng, ULONG64 Now, LONG Phase, RKG_SCHED_STEPS *S)
{
  if (S->Since != 0u) {
    ULONG64 D = (Now > S->Since) ? Now - S->Since : 0u;

    if (D >= S->Worst) {
      S->Worst = D;
      S->WorstPhase = S->Phase;
    }
  }
  S->Phase = Phase;
  S->Since = Now;
  RkgSchedPhaseSet(Eng, Phase);
}

// 轮末：进入落盘步骤 → 落盘 → 核这一轮的时长，慢轮写一行（时长、迟到的醒来、最久的那一步与用时、唤醒原因位）。
// 落盘这一步算在内：开发板上约 3.3 s 的停顿就发生在它里面。判定见 RkgSchedStallPlan。PASSIVE、不持任何锁。
static VOID
RkgSchedRoundEnd (PRKG_ENGINE Eng, ULONG64 *Seen, ULONG64 *Last, ULONG64 *Due, ULONG64 WokeAt, ULONG64 WakeDue, ULONG Why,
                  RKG_SCHED_STEPS *Steps, RKG_SCHED_STALL_LOG *Log)
{
  RKG_SCHED_STALL_IN   In;
  RKG_SCHED_STALL_PLAN Plan;
  ULONG64              Now;

  RkgSchedStep(Eng, GpuNow100ns(), RKG_SCHED_PHASE_LOG, Steps);
  RkgSchedLogPersist(Seen, Last, Due);
  Now = GpuNow100ns();
  {
    ULONG64 D = (Now > Steps->Since) ? Now - Steps->Since : 0u;

    if (D >= Steps->Worst) {                         // 落盘这一步的用时也进最长的一步
      Steps->Worst = D;
      Steps->WorstPhase = RKG_SCHED_PHASE_LOG;
    }
  }
  RtlZeroMemory(&In, sizeof(In));
  In.Now = Now;
  In.WokeAt = WokeAt;
  In.WakeDue = WakeDue;
  In.LastLogAt = Log->At;
  In.RecordTicks = Log->Record;
  In.LimitTicks = (ULONG64)RKG_SCHED_STALL_MS * 10000u;
  In.LogPeriodTicks = (ULONG64)RKG_SCHED_STALL_LOG_MS * 10000u;
  if (RkgSchedStallPlan(&In, &Plan) == 0u) {
    if (Plan.Slow != 0u) {
      Log->Slow++;
    }
    return;
  }
  Log->Slow++;
  Log->At = Now;
  Log->Record = Plan.ElapsedTicks;
  GpuLog('W', "sched: the round took %llu us (limit %u ms): stopped in \"%s\" for %llu us, the wake was %llu us late (woke "
         "why 0x%lx); %lu slow round(s) so far, a line every %u ms for rounds of this size",
         Plan.ElapsedTicks / 10u, RKG_SCHED_STALL_MS, RkgSchedPhaseName(Steps->WorstPhase), Steps->Worst / 10u,
         Plan.LateTicks / 10u, Why, Log->Slow, RKG_SCHED_STALL_LOG_MS);
}

// 布置未绑槽看护的定时器（≤ DISPATCH）。已布置或已停用（2）时什么也不做。
static VOID
RkgBindWatchArm (PRKG_ENGINE Eng, ULONG64 RelTicks)
{
  LARGE_INTEGER Due;

  if (InterlockedCompareExchange(&Eng->BindWatchArmed, 1, 0) != 0) {
    return;
  }
  Due.QuadPart = -(LONGLONG)RelTicks;
  (VOID)KeSetTimer(&Eng->BindWatch, Due, &Eng->BindWatchDpc);
}

_Use_decl_annotations_
VOID
RkgBindWatchPublish (PRKG_ENGINE Eng, ULONG Group, ULONG64 Since)
{
  InterlockedExchange(&Eng->BindWatchGroup, (LONG)Group);
  InterlockedExchange64(&Eng->BindWatchSince, (LONG64)Since);
  if (Since != 0) {
    RkgBindWatchArm(Eng, (ULONG64)RKG_BIND_WATCH_MS * 10000u);
  }
}

// 未绑槽看护到期（DISPATCH）。只读发布值与调度线程的步骤记录，不拿锁、不访问硬件；判定见 RkgBindWatchPlan。
VOID
RkgBindWatchDpc (PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2)
{
  PRKG_ENGINE         Eng = (PRKG_ENGINE)Context;
  RKG_BIND_WATCH_IN   In;
  RKG_BIND_WATCH_PLAN P;

  UNREFERENCED_PARAMETER(Dpc);
  UNREFERENCED_PARAMETER(Arg1);
  UNREFERENCED_PARAMETER(Arg2);
  if (InterlockedCompareExchange(&Eng->BindWatchArmed, 0, 1) == 2) {
    return;                                          // 已停用（RkgEngineCleanup）
  }
  In.Now = GpuNow100ns();
  In.Since = (uint64_t)InterlockedCompareExchange64(&Eng->BindWatchSince, 0, 0);
  In.Logged = (uint64_t)InterlockedCompareExchange64(&Eng->BindWatchLogged, 0, 0);
  In.LimitTicks = (uint64_t)RKG_BIND_WATCH_MS * 10000u;
  In.EngineReady = (Eng->State == RKGPU_ENGINE_READY && Eng->Faulted == 0 && Eng->Tdr.Active == 0) ? 1u : 0u;
  (VOID)RkgBindWatchPlan(&In, &P);
  if (P.Log != 0u) {
    ULONG64 Woke = (ULONG64)InterlockedCompareExchange64(&Eng->SchedWokeAt, 0, 0);
    ULONG64 PhaseAt = (ULONG64)InterlockedCompareExchange64(&Eng->SchedPhaseAt, 0, 0);
    LONG    Phase = InterlockedCompareExchange(&Eng->SchedPhase, 0, 0);
    LONG    Used = InterlockedCompareExchange(&Eng->CsgSlotsUsed, 0, 0);

    InterlockedExchange64(&Eng->BindWatchLogged, (LONG64)In.Since);
    GpuLog('W', "sched: wddm group %u: job unbound for %llu ms (limit %u ms): %ld of %u CSG slots free; scheduler last woke "
           "%llu ms ago (wake bits 0x%lx), now %s for %llu ms; scheduler woken, rechecked every %u ms while the job waits",
           (ULONG)InterlockedCompareExchange(&Eng->BindWatchGroup, 0, 0), P.WaitedTicks / 10000u, RKG_BIND_WATCH_MS,
           (LONG)Eng->CsgSlotCount - Used, Eng->CsgSlotCount, (Woke != 0 && In.Now > Woke) ? (In.Now - Woke) / 10000u : 0u,
           (ULONG)InterlockedCompareExchange(&Eng->SchedWokeWhy, 0, 0), RkgSchedPhaseName(Phase),
           (PhaseAt != 0 && In.Now > PhaseAt) ? (In.Now - PhaseAt) / 10000u : 0u, RKG_BIND_WATCH_MS);
  }
  if (P.Wake != 0u) {
    RkgEngineWake(Eng, RKG_WAKE_BINDWATCH);
  }
  if (P.Rearm != 0u) {
    RkgBindWatchArm(Eng, P.RearmTicks);
  }
}

// ---- CS 致命错误的命令流转储 -------------------------------------------------------------------------------------------
// 无参考：panthor 出错时只打印异常码与 fatal_info（panthor_sched.c 的 cs_slot_process_fatal_event_locked），不转储命令流。
// 转储的内容按定位"命令流前端从哪里取到一个非地址值"所需的证据定：出错作业的用户流、同一队列的初始化流，以及两段流里
// MOVE48 立即数指向的内存，交给离线解码，驱动不解码。
// 两段：CS_FATAL 处理（持 HwGate 共享与 SchedLock）只拷值、取 VM 引用（RkgPfDumpRequestLocked）；调度线程每轮放掉全部锁
// 之后、与 tiler OOM 同一步在 PASSIVE 读内存（RkgSchedPfDumpRun）。读内存用 MmCopyMemory，只能在 PASSIVE；在 SchedLock 下
// 读会拖住调度线程。转储不改杀组、上报与复位的次序：请求只拷值，读内存在这些步骤之后。
// 别的线程（杀组、挂起收尾）处理的 CS_FATAL 同样挂进请求，等调度线程下一轮醒来再转储。
#define RKG_PFD_STREAM_MAX   4096u        // 出错作业的用户流最多读这么多字节
#define RKG_PFD_INIT_MAX     256u         // 初始化流最多读这么多字节
#define RKG_PFD_TARGET_BYTES 64u          // 每个 MOVE48 目标读这么多字节
#define RKG_PFD_WORDS_LINE   4u           // 流的每行 4 个字
// 同组顶点与分块、片元子队列的流最多读这么多字节，只用来找装平铺器上下文的 MOVE48，不逐字写出。上限按开发板实测的
// 流长定：zink 的 glbench -s fill 一次提交的顶点与分块流 20176 字节、片元流 1904 字节。
#define RKG_PFD_PEER_STREAM_MAX 32768u

static volatile LONG RkgPfDumpFatals;     // 本次设备启动以来的 CS_FATAL 次数（转储的与只计数的都算）；第 n 次是 pfdump #n
static volatile LONG RkgPfDumpPending;    // 1 = Eng->PfDump 里可能有挂着的请求（调度线程据此决定要不要取 SchedLock 去看）
static volatile LONG RkgPfDumpSkipSeen[4];
static const char *const RkgPfDumpSkipWhy[4] = {
  "CS_FATAL events of each device start are dumped",   // 日志行在它前面接 "only the first <上限> "
  "the group has no VM",
  "the CS has no queue object",
  "all the dump request slots are pending",
};

// render.h 原型处的说明。SchedLock（HwGate 共享），不等待、不读 GPU 内存。
_Use_decl_annotations_
VOID
RkgPfDumpRequestLocked (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG Slot, ULONG Cs, RKG_QUEUE *Q, ULONG64 Extract, ULONG64 Insert,
                        ULONG Exception, ULONG64 Info)
{
  LONG             Nth = InterlockedIncrement(&RkgPfDumpFatals);
  ULONG            Limit = RkgPfFirstLimit(Eng, RKG_PF_DUMP_MAX);
  RKG_PF_DUMP_REQ *R = NULL;
  PLIST_ENTRY      E;
  ULONG            Why;
  ULONG            i;

  // 请求占第一个空格。上限取缺省值时，一次设备启动至多接受 RKG_PF_DUMP_MAX 次请求，必有空格；上限由 PfFirst 调大后，
  // 调度线程还没有转储的请求可能把格占满，这时本次不转储。
  for (i = 0; i < RKG_PF_DUMP_MAX && R == NULL; i++) {
    if (Eng->PfDump[i].Vm == NULL) {
      R = &Eng->PfDump[i];
    }
  }
  Why = (Nth > (LONG)Limit) ? 0u : (G->Vm == NULL) ? 1u : (Q == NULL) ? 2u : (R == NULL) ? 3u : MAXULONG;
  if (Why != MAXULONG) {
    LONG K = InterlockedIncrement(&RkgPfDumpSkipSeen[Why]);

    if (K == 1 || (K % 64) == 0) {
      CHAR First[40];

      First[0] = '\0';
      if (Why == 0u) {
        (VOID)RtlStringCbPrintfA(First, sizeof(First), "only the first %lu ", Limit);
      }
      GpuLog('I', "sched: CS_FATAL group %u CSG %lu CS %lu: command stream not dumped: %s%s (CS_FATAL #%ld, this reason #%ld)",
             G->Handle, Slot, Cs, First, RkgPfDumpSkipWhy[Why], Nth, K);
    }
    return;
  }
  RtlZeroMemory(R, sizeof(*R));
  R->Nth = (ULONG)Nth;
  R->Group = G->Handle;
  R->Slot = Slot;
  R->Cs = Cs;
  R->QueueIndex = Q->Index;
  R->InitAddr = Q->InitStreamAddr;
  R->InitSize = Q->InitStreamSize;
  R->Extract = Extract;
  R->Insert = Insert;
  R->Exception = Exception;
  R->Info = Info;
  // 出错地址：vm.c 在 AsLock 下写、这里在 SchedLock 下读，只供转储找来源，读到上一次的值也只影响诊断行。页错误先于
  // CS_FATAL 处理（开发板日志里 E mmu 行在 CS_FATAL 行之前），VM 出错之后不再跑新作业，这个值就是本次的出错地址
  R->FaultVa = G->Vm->PfFaultVa;
  // 覆盖作业：RingStart ≤ Extract < RingEnd（同 CS_FAULT 定位作业的口径）；空流标记的区间为空，不会覆盖
  for (E = Q->InFlight.Flink; E != &Q->InFlight; E = E->Flink) {
    RKG_JOB *J = CONTAINING_RECORD(E, RKG_JOB, Link);

    if (!J->Empty && JsJobCoversExtract(J->RingStart, J->RingEnd, Extract)) {
      R->Covered = TRUE;
      R->Fence = RkgRingJobId(J);
      R->Seqno = J->Seqno;
      R->StreamAddr = J->StreamAddr;
      R->StreamSize = J->StreamSize;
      break;
    }
  }
  // 同组的顶点与分块、片元子队列：此刻的取出点与覆盖它的未完成作业（同样只拷值）
  for (i = 0; i < G->QueueCount && i < RKG_MAX_CS_PER_CSG && R->PeerCount < RKG_PF_DUMP_PEERS; i++) {
    RKG_QUEUE        *Pq = G->Queues[i];
    RKG_PF_DUMP_PEER *P = &R->Peer[R->PeerCount];

    if (i == Cs || Pq == NULL || RkgPfsTilerSrcReg(i) == 0) {
      continue;
    }
    P->Cs = i;
    P->Extract = (Pq->Iface != NULL) ? RkgRbOut(Pq)->Extract : 0;
    P->Insert = Pq->Insert;
    for (E = Pq->InFlight.Flink; E != &Pq->InFlight; E = E->Flink) {
      RKG_JOB *J = CONTAINING_RECORD(E, RKG_JOB, Link);

      P->InFlight++;
      if (!P->Covered && !J->Empty && JsJobCoversExtract(J->RingStart, J->RingEnd, P->Extract)) {
        P->Covered = TRUE;
        P->Fence = RkgRingJobId(J);
        P->Seqno = J->Seqno;
        P->StreamAddr = J->StreamAddr;
        P->StreamSize = J->StreamSize;
      }
    }
    R->PeerCount++;
  }
  RkgVmGet(G->Vm);                                   // 组持 VM 引用，SchedLock 下 G->Vm 有效；VM 保活进程对象
  R->Vm = G->Vm;
  InterlockedExchange(&RkgPfDumpPending, 1);
}

// 一段流按每行 4 个字写出（每个字 16 位十六进制）；Got < Want 时末尾写一行"从这一页起读不到"。返回写的行数。
static ULONG
RkgPfDumpWords (ULONG Nth, PCSTR What, const ULONG64 *W, ULONG Got, ULONG Want)
{
  ULONG Lines = 0;
  ULONG Words = Got / 8u;
  ULONG i;

  for (i = 0; i < Words; i += RKG_PFD_WORDS_LINE) {
    CHAR  Row[RKG_PFD_WORDS_LINE * 17u + 1u];
    ULONG k;

    Row[0] = '\0';
    for (k = i; k < Words && k < i + RKG_PFD_WORDS_LINE; k++) {
      (VOID)RtlStringCbPrintfA(Row + (k - i) * 17u, sizeof(Row) - (k - i) * 17u, " %016llx", W[k]);
    }
    GpuLog('W', "pfdump #%lu %s +%lx:%s", Nth, What, i * 8u, Row);   // 字不足 4 个的末行只写读到的字
    Lines++;
  }
  if (Got < Want) {
    GpuLog('W', "pfdump #%lu %s: not mapped at +%lx", Nth, What, Got);
    Lines++;
  }
  return Lines;
}

// 字节数按 8 取整（命令流的指令是 8 字节）再截到上限
FORCEINLINE ULONG
RkgPfDumpBytes (ULONG Size, ULONG Max)
{
  ULONG B = (Size > Max) ? Max : ((Size + 7u) & ~7u);

  return (B > Max) ? Max : B;
}

// pfscene.h 的 RKG_PFS_READ：按进程页表读 Words 个字，返回读到的字数。Arg 是 RkgPagingGpuReadOpen 的走查上下文。PASSIVE。
static uint32_t
RkgPfdReadWords (void *Arg, uint64_t Va, uint64_t *W, uint32_t Words)
{
  return RkgPagingGpuRead(Arg, Va, W, Words * 8u) / 8u;
}

#define RKG_PFD_PLIST_BLOCK_WORDS 32u     // 多边形列表区逐字分类时每次读的字数（栈上 256 字节）

// 多边形列表区的逐字分类，写一行：从 Polygon List 的地址（低 48 位，向下取整到 8 字节）读到 RkgPfsPlistScanEnd 给的
// 终点，按 RkgPfsPlistScanAdd 分成 0、落在本遍 completed 块里、落在堆描述符的当前块里（H 为 NULL 时不分）、其它四类，
// "其它"记前 RKG_PFS_PLIST_OTHER_MAX 个的偏移与原文。读不到的页之后不再读，行里写读到的字节数。返回 1。
static ULONG
RkgPfdPlistScanLog (ULONG Nth, ULONG Cs, ULONG64 CtxVa, const RKG_PFS_TILER_CTX *D, const RKG_PFS_HEAP_DESC *H,
                    RKG_PFS_READ Read, void *Arg)
{
  ULONG64            Blk[RKG_PFD_PLIST_BLOCK_WORDS];
  RKG_PFS_PLIST_SCAN S;
  CHAR               Where[96];
  CHAR               Cur[48];
  CHAR               Others[RKG_PFS_PLIST_OTHER_MAX * 28u + 8u];
  uint32_t           How;
  uint64_t           Chunk;
  ULONG64            Start = D->PolygonListVa & ~7ull;
  ULONG64            End = RkgPfsPlistScanEnd(D, &How, &Chunk);
  ULONG              Want = (ULONG)((End - Start) & ~7ull);   // 不超过 RKG_PFS_PLIST_SCAN_MAX + 7
  ULONG              Got = 0;
  ULONG              k;

  RtlZeroMemory(&S, sizeof(S));
  while (Got < Want) {
    ULONG N = (Want - Got) / 8u;
    ULONG R;

    if (N > RKG_PFD_PLIST_BLOCK_WORDS) {
      N = RKG_PFD_PLIST_BLOCK_WORDS;
    }
    R = Read(Arg, Start + Got, Blk, N);
    RkgPfsPlistScanAdd(&S, D, H, Blk, R, Got);
    Got += R * 8u;
    if (R < N) {
      break;                                         // 从这一页起读不到
    }
  }
  if (How == RKG_PFS_PLIST_END_TOP || How == RKG_PFS_PLIST_END_BOTTOM) {
    (VOID)RtlStringCbPrintfA(Where, sizeof(Where), "to the end of the %s chunk %llx",
                             (How == RKG_PFS_PLIST_END_TOP) ? "completed_top" : "completed_bottom", Chunk);
  } else {
    (VOID)RtlStringCbPrintfA(Where, sizeof(Where), "the first %u byte(s), no completed chunk ends within them",
                             RKG_PFS_PLIST_SCAN_MAX);
  }
  if (H != NULL) {
    (VOID)RtlStringCbPrintfA(Cur, sizeof(Cur), "the current chunk %llx", H->Base);
  } else {
    (VOID)RtlStringCbPrintfA(Cur, sizeof(Cur), "the current chunk (heap desc not read)");
  }
  Others[0] = '\0';
  for (k = 0; k < S.Shown; k++) {
    SIZE_T Len = strlen(Others);

    (VOID)RtlStringCbPrintfA(Others + Len, sizeof(Others) - Len, "%s +%lx %016llx", (k == 0) ? ":" : ",", S.OtherOff[k],
                             S.OtherVal[k]);
  }
  GpuLog('W', "pfdump #%lu cs%lu polygon list %llx scan (tiler ctx %llx): %lu of %lu byte(s) read, %s; %lu zero, %lu in "
         "completed chunk(s), %lu in %s, %lu other%s", Nth, Cs, Start, CtxVa, Got, Want, Where, S.Zero, S.InPass, S.InCurrent,
         Cur, S.Other, Others);
  return 1u;
}

#define RKG_PFD_SRC_BLOCK_BYTES 4096u     // 来源搜索每次至多读到页尾（池里分配的缓冲）

// 相对 Polygon List 地址的有符号偏移，写成 "+off" 或 "-off"。
static VOID
RkgPfdSignedOff (PCHAR Buf, SIZE_T Size, ULONG64 Va, ULONG64 Ref)
{
  (VOID)RtlStringCbPrintfA(Buf, Size, "%s%llx", (Va >= Ref) ? "+" : "-", (Va >= Ref) ? Va - Ref : Ref - Va);
}

// 出错地址的来源，写一行：在本遍的块链与当前块（pfscene.h 的 RkgPfsPassChunks）里逐字找低 48 位按 RKG_PFS_PLR_PTR_MASK
// 等于出错地址的字（RkgPfsPlistSrcAdd），记前 RKG_PFS_PLIST_SRC_MAX 处的地址、相对 Polygon List 的偏移与原文；没有命中
// 时写低 48 位离出错地址最近的非零字。每次至多读到页尾；读不到的字跳过它所在的 64 字节行，仍然往后读；一共至多覆盖
// RKG_PFS_PLIST_SRC_BYTES_MAX 字节。块列表里堆描述符的当前块后缀 "(current)"。FaultVa 为 0 时不找。返回 1。
static ULONG
RkgPfdPlistSourceLog (ULONG Nth, ULONG Cs, ULONG64 CtxVa, const RKG_PFS_TILER_CTX *D, const RKG_PFS_HEAP_DESC *H,
                      ULONG64 FaultVa, RKG_PFS_READ Read, void *Arg)
{
  uint64_t          Base[RKG_PFS_PLIST_CHUNKS];
  uint64_t          Size[RKG_PFS_PLIST_CHUNKS];
  CHAR              List[RKG_PFS_PLIST_CHUNKS * 28u + 8u];
  CHAR              Hits[RKG_PFS_PLIST_SRC_MAX * 56u + 96u];
  CHAR              Off[24];
  RKG_PFS_PLIST_SRC S;
  ULONG64          *Blk;
  ULONG64           Covered = 0;
  ULONG64           Got = 0;
  ULONG64           CurB = (H != NULL) ? (H->Base & RKG_PFS_VA_MASK) : 0;
  ULONG64           Pl = D->PolygonListVa;
  uint32_t          N;
  uint32_t          c;
  ULONG             k;

  if (FaultVa == 0) {
    GpuLog('W', "pfdump #%lu cs%lu polygon list %llx source (tiler ctx %llx): no page fault recorded for this vm, not searched",
           Nth, Cs, Pl, CtxVa);
    return 1u;
  }
  N = RkgPfsPassChunks(D, H, Read, Arg, Base, Size, RKG_PFS_PLIST_CHUNKS);
  List[0] = '\0';
  for (c = 0; c < N; c++) {
    SIZE_T Len = strlen(List);

    (VOID)RtlStringCbPrintfA(List + Len, sizeof(List) - Len, "%s%llx%s", (c == 0) ? "" : " ", Base[c],
                             (Base[c] == CurB) ? "(current)" : "");
  }
  Blk = (N == 0) ? NULL : (ULONG64 *)ExAllocatePool2(POOL_FLAG_NON_PAGED, RKG_PFD_SRC_BLOCK_BYTES, RKG_POOL_TAG);
  if (N != 0 && Blk == NULL) {
    GpuLog('W', "pfdump #%lu cs%lu polygon list %llx source (tiler ctx %llx): fault va %llx; no memory for the search buffer",
           Nth, Cs, Pl, CtxVa, FaultVa);
    return 1u;
  }
  RtlZeroMemory(&S, sizeof(S));
  for (c = 0; c < N; c++) {
    ULONG64 At = 0;

    while (At < Size[c] && Covered < RKG_PFS_PLIST_SRC_BYTES_MAX) {
      ULONG64 Va = Base[c] + At;
      ULONG64 Bytes = RKG_PFD_SRC_BLOCK_BYTES - (Va & (RKG_PFD_SRC_BLOCK_BYTES - 1u));
      ULONG64 Adv;
      ULONG   R;

      if (Bytes > Size[c] - At) {
        Bytes = Size[c] - At;
      }
      if (Bytes > RKG_PFS_PLIST_SRC_BYTES_MAX - Covered) {
        Bytes = RKG_PFS_PLIST_SRC_BYTES_MAX - Covered;
      }
      Bytes &= ~7ull;
      if (Bytes == 0) {
        break;
      }
      R = Read(Arg, Va, Blk, (uint32_t)(Bytes / 8u));
      RkgPfsPlistSrcAdd(&S, FaultVa, Blk, R, Va);
      Got += (ULONG64)R * 8u;
      Adv = Bytes;
      if ((ULONG64)R * 8u < Bytes) {                   // 读不到的字：跳过它所在的 64 字节行
        Adv = (((Va + (ULONG64)R * 8u) | (RKG_PFS_LINE_BYTES - 1u)) + 1u) - Va;
        if (Adv > Bytes) {
          Adv = Bytes;
        }
      }
      Covered += Adv;
      At += Adv;
    }
  }
  if (Blk != NULL) {
    ExFreePoolWithTag(Blk, RKG_POOL_TAG);
  }
  Hits[0] = '\0';
  for (k = 0; k < S.Shown; k++) {
    SIZE_T Len = strlen(Hits);

    RkgPfdSignedOff(Off, sizeof(Off), S.HitVa[k], Pl);
    (VOID)RtlStringCbPrintfA(Hits + Len, sizeof(Hits) - Len, "%s %llx (%s) %016llx", (k == 0) ? ":" : ",", S.HitVa[k], Off,
                             S.HitVal[k]);
  }
  if (S.Hits == 0) {
    if (S.NearVa != 0) {
      RkgPfdSignedOff(Off, sizeof(Off), S.NearVa, Pl);
      (VOID)RtlStringCbPrintfA(Hits, sizeof(Hits), "; nearest %llx (%s) %016llx, distance %llx", S.NearVa, Off, S.NearVal,
                               S.NearDist);
    } else {
      (VOID)RtlStringCbPrintfA(Hits, sizeof(Hits), "; no nonzero word read");
    }
  }
  GpuLog('W', "pfdump #%lu cs%lu polygon list %llx source (tiler ctx %llx): fault va %llx; words equal to it under mask %016llx "
         "in %lu chunk(s) [%s]: %llu of %llu byte(s) read, %lu hit(s)%s", Nth, Cs, Pl, CtxVa, FaultVa, RKG_PFS_PLR_PTR_MASK, N,
         List, Got, Covered, S.Hits, Hits);
  return 1u;
}

// 一个平铺器上下文：第一行字 0～13 的字段与原文、第二行（字 16～31）原文、它指向的堆描述符，再按 Polygon List 的低
// 48 位读它之下 RKG_PFS_PLIST_BELOW_LINES 行与它起 RKG_PFS_PLIST_LINES 行，把多边形列表区逐字分类（RkgPfdPlistScanLog），
// 并找出错地址 FaultVa 的来源（RkgPfdPlistSourceLog）。From 写这个地址从哪里来。返回写的行数。
static ULONG
RkgPfdTilerCtxLog (ULONG Nth, ULONG Cs, ULONG64 CtxVa, PCSTR From, ULONG64 FaultVa, RKG_PFS_READ Read, void *Arg)
{
  ULONG64           W[RKG_PFS_LINE_WORDS];
  RKG_PFS_TILER_CTX D;
  RKG_PFS_HEAP_DESC H;
  BOOLEAN           HaveH = FALSE;
  LONG              l;

  if (CtxVa == 0) {
    GpuLog('W', "pfdump #%lu cs%lu tiler ctx 0 (%s): null, not read", Nth, Cs, From);
    return 1u;
  }
  if ((CtxVa & 7u) != 0 || Read(Arg, CtxVa, W, RKG_PFS_LINE_WORDS) != RKG_PFS_LINE_WORDS) {
    GpuLog('W', "pfdump #%lu cs%lu tiler ctx %llx (%s): not mapped", Nth, Cs, CtxVa, From);
    return 1u;
  }
  RkgPfsTilerCtxDecode(W, &D);
  GpuLog('W', "pfdump #%lu cs%lu tiler ctx %llx (%s): polygon_list %llx (va %llx, high 16 bits %04lx) heap %llx geom_buf %llx "
         "geom_buf_size %lu completed_top %llx completed_bottom %llx hierarchy_mask 0x%04lx sample_pattern %lu fb %lux%lu layers "
         "%lu layer_offset %ld; words 0-13 %016llx %016llx %016llx %016llx %016llx %016llx %016llx", Nth, Cs, CtxVa, From,
         D.PolygonList, D.PolygonListVa, D.PolygonListHigh, D.Heap, D.GeomBuf, D.GeomBufSize, D.CompletedTop, D.CompletedBottom,
         D.HierMask, D.SamplePattern, D.FbWidth, D.FbHeight, D.LayerCount, (LONG)D.LayerOffset, W[0], W[1], W[2], W[3], W[4],
         W[5], W[6]);
  // 上下文第二行：字 16～31（字 24～31 是 Private state；PanVK 每遍开始时把字 16～31 清零）
  if (Read(Arg, CtxVa + RKG_PFS_LINE_BYTES, W, RKG_PFS_LINE_WORDS) == RKG_PFS_LINE_WORDS) {
    GpuLog('W', "pfdump #%lu cs%lu tiler ctx %llx +40: %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx", Nth,
           Cs, CtxVa, W[0], W[1], W[2], W[3], W[4], W[5], W[6], W[7]);
  } else {
    GpuLog('W', "pfdump #%lu cs%lu tiler ctx %llx +40: not mapped", Nth, Cs, CtxVa);
  }
  // 堆描述符：分块器从这里取首块；读出来看它在出错时是不是还是 PanVK 写的初值
  if (D.Heap == 0) {
    GpuLog('W', "pfdump #%lu cs%lu heap desc 0 (tiler ctx %llx): null, not read", Nth, Cs, CtxVa);
  } else if ((D.Heap & 7u) != 0 || Read(Arg, D.Heap, W, 4u) != 4u) {
    GpuLog('W', "pfdump #%lu cs%lu heap desc %llx (tiler ctx %llx): not mapped", Nth, Cs, D.Heap, CtxVa);
  } else {
    RkgPfsHeapDescDecode(W, &H);
    HaveH = TRUE;
    GpuLog('W', "pfdump #%lu cs%lu heap desc %llx (tiler ctx %llx): size %lu base %llx bottom %llx top %llx; words 0-7 %016llx "
           "%016llx %016llx %016llx", Nth, Cs, D.Heap, CtxVa, H.Size, H.Base, H.Bottom, H.Top, W[0], W[1], W[2], W[3]);
  }
  if (D.PolygonListVa == 0) {
    GpuLog('W', "pfdump #%lu cs%lu polygon list 0 (tiler ctx %llx): null, not read", Nth, Cs, CtxVa);
    return 4u;
  }
  // 按低 48 位读；不按 8 字节对齐时从向下取整的地址读（同 target 行）。先读它之下的 RKG_PFS_PLIST_BELOW_LINES 行（行名
  // 写 -80、-40），再读它起的 RKG_PFS_PLIST_LINES 行（+0、+40）
  for (l = -(LONG)RKG_PFS_PLIST_BELOW_LINES; l < (LONG)RKG_PFS_PLIST_LINES; l++) {
    ULONG64 Base = D.PolygonListVa & ~7ull;
    ULONG   Dist = (ULONG)((l < 0) ? -l : l) * RKG_PFS_LINE_BYTES;
    PCSTR   Sign = (l < 0) ? "-" : "+";
    ULONG64 At = (l < 0) ? Base - Dist : Base + Dist;

    if (l < 0 && Base < Dist) {
      GpuLog('W', "pfdump #%lu cs%lu polygon list %llx %s%lx (tiler ctx %llx): below address 0, not read", Nth, Cs,
             D.PolygonListVa, Sign, Dist, CtxVa);
    } else if (Read(Arg, At, W, RKG_PFS_LINE_WORDS) == RKG_PFS_LINE_WORDS) {
      GpuLog('W', "pfdump #%lu cs%lu polygon list %llx %s%lx (tiler ctx %llx): %016llx %016llx %016llx %016llx %016llx %016llx "
             "%016llx %016llx", Nth, Cs, D.PolygonListVa, Sign, Dist, CtxVa, W[0], W[1], W[2], W[3], W[4], W[5], W[6], W[7]);
    } else {
      GpuLog('W', "pfdump #%lu cs%lu polygon list %llx %s%lx (tiler ctx %llx): not mapped", Nth, Cs, D.PolygonListVa, Sign,
             Dist, CtxVa);
    }
  }
  return 3u + RKG_PFS_PLIST_BELOW_LINES + RKG_PFS_PLIST_LINES +
         RkgPfdPlistScanLog(Nth, Cs, CtxVa, &D, HaveH ? &H : NULL, Read, Arg) +
         RkgPfdPlistSourceLog(Nth, Cs, CtxVa, &D, HaveH ? &H : NULL, FaultVa, Read, Arg);
}

// render.h 原型处的说明。
_Use_decl_annotations_
ULONG
RkgPfdTilerLog (ULONG Nth, ULONG Cs, const ULONG64 *Words, ULONG NWords, ULONG64 FaultVa, RKG_PFS_READ Read, void *Arg,
                RKG_PFS_CTX_SET *Frag)
{
  RKG_PFS_TARGET T[RKG_PFS_TILER_MAX];
  ULONG64        Seen[RKG_PFS_TILER_MAX];
  ULONG          NSeen = 0;
  ULONG          Reg = RkgPfsTilerSrcReg(Cs);
  uint32_t       Dropped = 0;
  ULONG          Nt;
  ULONG          Out = 0;
  ULONG          i;
  ULONG          k;

  if (Reg == 0) {
    return 0u;                                       // 计算子队列没有平铺器上下文
  }
  Nt = RkgPfsMov48RegTargets(Words, NWords, Reg, T, RKG_PFS_TILER_MAX, &Dropped);
  if (Nt == 0) {
    GpuLog('W', "pfdump #%lu cs%lu tiler ctx: none (no MOVE48 r%lu in %lu stream word(s))", Nth, Cs, Reg, NWords);
    return 1u;
  }
  for (i = 0; i < Nt; i++) {
    ULONG64 CtxVa = T[i].Va;
    CHAR    From[64];

    if (Cs == RKG_PFS_CS_FRAG) {
      ULONG64 Fbd = RkgPfsFbdVa(T[i].Va);
      ULONG64 W[RKG_PFS_LINE_WORDS];

      if (Read(Arg, Fbd, W, RKG_PFS_LINE_WORDS) != RKG_PFS_LINE_WORDS) {
        GpuLog('W', "pfdump #%lu cs%lu fbd %llx (mov48 r%lu %llx at stream +%lx): not mapped", Nth, Cs, Fbd, Reg, T[i].Va,
               T[i].Word * 8u);
        Out++;
        continue;
      }
      CtxVa = W[RKG_PFS_FBD_TILER_WORD];
      GpuLog('W', "pfdump #%lu cs%lu fbd %llx (mov48 r%lu %llx at stream +%lx): tiler_ctx %llx", Nth, Cs, Fbd, Reg, T[i].Va,
             T[i].Word * 8u, CtxVa);
      Out++;
      if (Frag != NULL) {
        (VOID)RkgPfsCtxSetAdd(Frag, CtxVa);          // 片元作业的平铺器上下文：快照环按它挑槽（RkgPfdPlistSnapLog）
      }
      (VOID)RtlStringCbPrintfA(From, sizeof(From), "fbd %llx", Fbd);
    } else {
      (VOID)RtlStringCbPrintfA(From, sizeof(From), "mov48 r%lu at stream +%lx", Reg, T[i].Word * 8u);
    }
    for (k = 0; k < NSeen && Seen[k] != CtxVa; k++) {
    }
    if (k < NSeen) {
      continue;                                      // 两个帧缓冲描述符指向同一个上下文：上一行已写过
    }
    Seen[NSeen++] = CtxVa;
    Out += RkgPfdTilerCtxLog(Nth, Cs, CtxVa, From, FaultVa, Read, Arg);
  }
  if (Dropped != 0) {
    GpuLog('W', "pfdump #%lu cs%lu tiler ctx: %lu more MOVE48 r%lu with other values not followed (at most %u per stream)", Nth,
           Cs, (ULONG)Dropped, Reg, RKG_PFS_TILER_MAX);
    Out++;
  }
  return Out;
}

// 同组顶点与分块、片元子队列的未完成作业（RKG_PF_DUMP_REQ.Peer）：每条一行现场；有覆盖取出点的作业时读它的流（至多
// RKG_PFD_PEER_STREAM_MAX 字节）交给 RkgPfdTilerLog，片元流的平铺器上下文加进 *Frag。返回写的行数。PASSIVE，不持锁。
static ULONG
RkgPfdPeerLog (const RKG_PF_DUMP_REQ *R, PVOID Walk, RKG_PFS_CTX_SET *Frag)
{
  ULONG64 *Buf = NULL;
  ULONG    Out = 0;
  ULONG    p;

  for (p = 0; p < R->PeerCount; p++) {
    const RKG_PF_DUMP_PEER *P = &R->Peer[p];
    ULONG                   Bytes;
    ULONG                   Got = 0;
    PCSTR                   Note = "";

    if (!P->Covered) {
      GpuLog('W', "pfdump #%lu peer cs%lu: group %lu extract %llx insert %llx, %lu job(s) in flight, no in-flight job covers "
             "extract", R->Nth, P->Cs, R->Group, P->Extract, P->Insert, P->InFlight);
      Out++;
      continue;
    }
    Bytes = RkgPfDumpBytes(P->StreamSize, RKG_PFD_PEER_STREAM_MAX);
    if (Buf == NULL) {
      Buf = (ULONG64 *)ExAllocatePool2(POOL_FLAG_NON_PAGED, RKG_PFD_PEER_STREAM_MAX, RKG_POOL_TAG);
    }
    if (Buf == NULL) {
      Note = " (no memory for the stream buffer)";
    } else if ((P->StreamAddr & 7ull) != 0) {
      Note = " (the stream address is not 8-byte aligned)";
    } else {
      Got = RkgPagingGpuRead(Walk, P->StreamAddr, Buf, Bytes);
      Note = (Got < Bytes) ? " (not mapped from there)" : "";
    }
    GpuLog('W', "pfdump #%lu peer cs%lu: group %lu fence %llu seqno %llu extract %llx insert %llx, %lu job(s) in flight; stream "
           "%llx+%lu, %lu of %lu byte(s) read%s", R->Nth, P->Cs, R->Group, P->Fence, P->Seqno, P->Extract, P->Insert, P->InFlight,
           P->StreamAddr, P->StreamSize, Got, Bytes, Note);
    Out++;
    if (Got >= 8u) {
      Out += RkgPfdTilerLog(R->Nth, P->Cs, Buf, Got / 8u, R->FaultVa, RkgPfdReadWords, Walk, Frag);
    }
  }
  if (Buf != NULL) {
    ExFreePoolWithTag(Buf, RKG_POOL_TAG);
  }
  return Out;
}

// 快照环一个槽的一行：序号、状态、快照里平铺器上下文的字段，以及与此刻内存逐字比的结果（ctx 与 table 各 16 个字，
// mask 的位 i 是第 i 个字不同）。*CtxMask / *TabMask 带回比的结果，读不到或没有读表时为 0xFFFFFFFF。
static VOID
RkgPfdPsnapSlotLine (ULONG Nth, ULONG Slot, const RKG_PFS_PSNAP_SLOT *S, const ULONG64 *W, RKG_PFS_READ Read, void *Arg,
                     ULONG *CtxMask, ULONG *TabMask)
{
  ULONG64           Now[RKG_PFS_PSNAP_SPAN_WORDS];
  RKG_PFS_TILER_CTX D;
  CHAR              CtxNow[64];
  CHAR              TabNow[96];

  *CtxMask = 0xFFFFFFFFu;
  *TabMask = 0xFFFFFFFFu;
  RkgPfsTilerCtxDecode(&W[RKG_PFS_PSNAP_CTX_WORD], &D);
  if ((S->TilerCtx & 7u) == 0 && Read(Arg, S->TilerCtx, Now, RKG_PFS_PSNAP_SPAN_WORDS) == RKG_PFS_PSNAP_SPAN_WORDS) {
    *CtxMask = RkgPfsWordsDiffMask(&W[RKG_PFS_PSNAP_CTX_WORD], Now, RKG_PFS_PSNAP_SPAN_WORDS);
    (VOID)RtlStringCbPrintfA(CtxNow, sizeof(CtxNow), "%lu word(s) differ (mask %04lx)", RkgPfsBitCount(*CtxMask), *CtxMask);
  } else {
    (VOID)RtlStringCbPrintfA(CtxNow, sizeof(CtxNow), "not mapped");
  }
  if (S->State != RKG_PFS_PSNAP_READ) {
    (VOID)RtlStringCbPrintfA(TabNow, sizeof(TabNow), "not read");
  } else if (Read(Arg, S->TableVa, Now, RKG_PFS_PSNAP_SPAN_WORDS) == RKG_PFS_PSNAP_SPAN_WORDS) {
    *TabMask = RkgPfsWordsDiffMask(&W[RKG_PFS_PSNAP_TABLE_WORD], Now, RKG_PFS_PSNAP_SPAN_WORDS);
    (VOID)RtlStringCbPrintfA(TabNow, sizeof(TabNow), "%llx %lu word(s) differ (mask %04lx)", S->TableVa,
                             RkgPfsBitCount(*TabMask), *TabMask);
  } else {
    (VOID)RtlStringCbPrintfA(TabNow, sizeof(TabNow), "%llx not mapped", S->TableVa);
  }
  GpuLog('W', "pfdump #%lu plist snap slot %lu: seq %lu state %s tiler ctx %llx polygon_list %llx completed_top %llx "
         "completed_bottom %llx private %llx; now: ctx %s, table %s", Nth, Slot, (ULONG)S->Seq,
         RkgPfsPsnapStateName(S->State), S->TilerCtx, S->PolygonList, D.CompletedTop, D.CompletedBottom,
         W[RKG_PFS_PSNAP_CTX_WORD + RKG_PFS_PSNAP_PRIV_WORD], CtxNow, TabNow);
}

// 两行 16 个字：Base 起 8 个、+40 起 8 个。What 写这是哪一段（例如 "slot 3 table 7e4680"）。
static ULONG
RkgPfdPsnapWords (ULONG Nth, PCSTR What, PCSTR When, const ULONG64 *W)
{
  GpuLog('W', "pfdump #%lu plist snap %s +0 %s: %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx", Nth, What,
         When, W[0], W[1], W[2], W[3], W[4], W[5], W[6], W[7]);
  GpuLog('W', "pfdump #%lu plist snap %s +40 %s: %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx", Nth, What,
         When, W[8], W[9], W[10], W[11], W[12], W[13], W[14], W[15]);
  return 2u;
}

// render.h 原型处的说明。
_Use_decl_annotations_
ULONG
RkgPfdPlistSnapLog (ULONG Nth, ULONG64 Syncobjs, const RKG_PFS_CTX_SET *Frag, RKG_PFS_READ Read, void *Arg)
{
  ULONG64            W[RKG_PFS_PSNAP_SLOT_WORDS];
  ULONG64            Now[RKG_PFS_PSNAP_SPAN_WORDS];
  RKG_PFS_PSNAP_HDR  H;
  RKG_PFS_PSNAP_SLOT S[RKG_PFS_PSNAP_SLOTS];
  ULONG              CtxMask[RKG_PFS_PSNAP_SLOTS];
  ULONG              TabMask[RKG_PFS_PSNAP_SLOTS];
  ULONG64            Hva = RkgPfsPsnapVa(Syncobjs);
  ULONG              Out = 0;
  ULONG              Written = 0;
  ULONG              i;

  if (Hva == 0) {
    return 0u;                                       // 上下文第一个字不像地址：user syncobjs 那一行已写 not mapped
  }
  if (Read(Arg, Hva, W, RKG_PFS_LINE_WORDS) != RKG_PFS_LINE_WORDS) {
    GpuLog('W', "pfdump #%lu plist snap %llx: not mapped", Nth, Hva);
    return 1u;
  }
  if (RkgPfsPsnapHdrDecode(W, &H) == 0u) {
    GpuLog('W', "pfdump #%lu plist snap %llx: off (magic %08lx slots %lu slot_bytes 0x%lx)", Nth, Hva, (ULONG)H.Magic,
           (ULONG)H.Slots, (ULONG)H.SlotBytes);
    return 1u;
  }
  GpuLog('W', "pfdump #%lu plist snap %llx: count %lu next %lu, %lu slot(s) of 0x%lx byte(s) from %llx", Nth, Hva,
         (ULONG)H.Count, (ULONG)H.Next, (ULONG)H.Slots, (ULONG)H.SlotBytes, RkgPfsPsnapSlotVa(Syncobjs, 0u));
  Out++;
  for (i = 0; i < RKG_PFS_PSNAP_SLOTS; i++) {
    ULONG64 Sva = RkgPfsPsnapSlotVa(Syncobjs, i);

    RtlZeroMemory(&S[i], sizeof(S[i]));
    CtxMask[i] = TabMask[i] = 0xFFFFFFFFu;
    if (Read(Arg, Sva, W, RKG_PFS_PSNAP_SLOT_WORDS) != RKG_PFS_PSNAP_SLOT_WORDS) {
      GpuLog('W', "pfdump #%lu plist snap slot %lu %llx: not mapped", Nth, i, Sva);
      Out++;
      continue;
    }
    RkgPfsPsnapSlotDecode(W, &S[i]);
    if (S[i].Seq == 0u) {
      continue;                                      // 没写过的槽不写行
    }
    Written++;
    RkgPfdPsnapSlotLine(Nth, i, &S[i], W, Read, Arg, &CtxMask[i], &TabMask[i]);
    Out++;
  }
  // 出错的片元作业的平铺器上下文：取 tiler ctx 相同、序号最大的槽，写出快照原文；与此刻不同的一段另写此刻的内容
  for (i = 0; Frag != NULL && i < Frag->N; i++) {
    uint32_t Matches;
    uint32_t P = RkgPfsPsnapPick(S, RKG_PFS_PSNAP_SLOTS, Frag->Va[i], &Matches);
    CHAR     What[64];

    if (P == RKG_PFS_PSNAP_SLOTS) {
      GpuLog('W', "pfdump #%lu plist snap for tiler ctx %llx: no slot (%lu of %lu written)", Nth, Frag->Va[i], Written,
             RKG_PFS_PSNAP_SLOTS);
      Out++;
      continue;
    }
    GpuLog('W', "pfdump #%lu plist snap for tiler ctx %llx: slot %lu seq %lu state %s (%lu slot(s) match, newest taken)", Nth,
           Frag->Va[i], (ULONG)P, (ULONG)S[P].Seq, RkgPfsPsnapStateName(S[P].State), (ULONG)Matches);
    Out++;
    if (Read(Arg, RkgPfsPsnapSlotVa(Syncobjs, P), W, RKG_PFS_PSNAP_SLOT_WORDS) != RKG_PFS_PSNAP_SLOT_WORDS) {
      GpuLog('W', "pfdump #%lu plist snap slot %lu: not mapped on the second read", Nth, (ULONG)P);
      Out++;
      continue;
    }
    (VOID)RtlStringCbPrintfA(What, sizeof(What), "slot %lu ctx %llx", (ULONG)P, S[P].TilerCtx);
    Out += RkgPfdPsnapWords(Nth, What, "at fragment start", &W[RKG_PFS_PSNAP_CTX_WORD]);
    if (CtxMask[P] != 0u && CtxMask[P] != 0xFFFFFFFFu &&
        Read(Arg, S[P].TilerCtx, Now, RKG_PFS_PSNAP_SPAN_WORDS) == RKG_PFS_PSNAP_SPAN_WORDS) {
      Out += RkgPfdPsnapWords(Nth, What, "now", Now);
    }
    if (S[P].State == RKG_PFS_PSNAP_READ) {
      (VOID)RtlStringCbPrintfA(What, sizeof(What), "slot %lu table %llx", (ULONG)P, S[P].TableVa);
      Out += RkgPfdPsnapWords(Nth, What, "at fragment start", &W[RKG_PFS_PSNAP_TABLE_WORD]);
      if (TabMask[P] != 0u && TabMask[P] != 0xFFFFFFFFu &&
          Read(Arg, S[P].TableVa, Now, RKG_PFS_PSNAP_SPAN_WORDS) == RKG_PFS_PSNAP_SPAN_WORDS) {
        Out += RkgPfdPsnapWords(Nth, What, "now", Now);
      }
    }
  }
  return Out;
}

// ---- 提交前快照（Parameters\PfPreRead） ----
// 无参考：panthor 没有这类诊断。目的是对照"写门铃寄存器之前物理内存里的内容"与"出错时同一行的内容"：用户态驱动用写合并映射
// 写节点，出错时节点的 next 已被命令流自己改写，单看出错时的内容分不出"CPU 的写在提交时尚未到达内存"与"提交之后整行被
// 别的内容写盖"。快照不清 GPU 缓存（要看的正是 GPU 读之前内存里的内容），也不取 HwGate。
C_ASSERT(RKG_PF_PRE_LINES == RKG_PFS_PRE_LINES_MAX);
C_ASSERT(RKG_PF_PRE_LINES <= 64u);                   // ReadMask 是 64 位
C_ASSERT(sizeof(((RKG_PF_PRE *)0)->W[0]) == RKG_PFS_LINE_BYTES);

#define RKG_PFP_SKIP_COUNT 4u
static volatile LONG RkgPfPreOn;                     // 第一次做快照时写一行说明开关已开
static volatile LONG RkgPfPreSkipSeen[RKG_PFP_SKIP_COUNT];
static const char *const RkgPfPreSkipWhy[RKG_PFP_SKIP_COUNT] = {
  "the submit path is not at PASSIVE_LEVEL",
  "the group has no VM or its process is destroyed",
  "no memory for the read buffer",
  "the page-table walk could not be opened",
};

// 快照没做成：同一原因只在第一次与之后每 64 次写一行。Detail 是走查打不开时的原因串（其余为 NULL）。
static VOID
RkgPfPreSkip (ULONG Why, RKG_GROUP *G, UINT FenceId, PCSTR Detail)
{
  LONG K = InterlockedIncrement(&RkgPfPreSkipSeen[Why]);

  if (K == 1 || (K % 64) == 0) {
    GpuLog('W', "pfdump pre-read: fence %u on wddm group %u not snapshotted: %s%s%s (this reason #%ld)", FenceId, G->Handle,
           RkgPfPreSkipWhy[Why], Detail != NULL ? ": " : "", Detail != NULL ? Detail : "", K);
  }
}

// 把一份快按原样写进引擎的表：同一（组、队列）的格就地覆盖，否则覆盖写入次序最早的一格（空格的次序是 0，先被用上）。
static VOID
RkgPfPreStore (PRKG_ENGINE Eng, RKG_PF_PRE *P)
{
  KIRQL Irql;
  ULONG Pick = 0;
  ULONG i;

  KeAcquireSpinLock(&Eng->PfPreLock, &Irql);
  for (i = 0; i < RKG_PF_PRE_SLOTS; i++) {
    if (Eng->PfPre[i].Group == P->Group && Eng->PfPre[i].QueueIndex == P->QueueIndex) {
      Pick = i;
      break;
    }
    if (Eng->PfPre[i].Seq < Eng->PfPre[Pick].Seq) {
      Pick = i;
    }
  }
  P->Seq = ++Eng->PfPreSeq;
  RtlCopyMemory(&Eng->PfPre[Pick], P, sizeof(*P));
  KeReleaseSpinLock(&Eng->PfPreLock, Irql);
}

// RkgWddmSubmit 调（开关开时）。PASSIVE，不持驱动锁。对这次提交的每个非空子队列流：读流（最多 4096 字节）→ 取 MOVE48
// 目标（RkgPfsMov48Targets）→ 读每个目标所在的 64 字节行与后一行（RkgPfsTargetLines）→ 存进引擎的快照表。
// 读不到的行只记"没有映射"，不影响提交；整个快照做不成时写原因行，提交仍然。
_IRQL_requires_(PASSIVE_LEVEL) static VOID
RkgPfPreSnap (PRKG_ENGINE Eng, RKG_GROUP *G, const RKG_SUB_PRIV *S, UINT FenceId)
{
  typedef struct _RKG_PFP_BUF {
    ULONG64        Stream[RKG_PFD_STREAM_MAX / 8u];
    RKG_PF_PRE     Snap;
    RKG_PFS_TARGET T[RKG_PFS_TARGETS_MAX];
  } RKG_PFP_BUF;
  RKG_PFP_BUF *B;
  PVOID        Walk;
  PCSTR        Why = NULL;
  ULONG        q;

  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    RkgPfPreSkip(0u, G, FenceId, NULL);
    return;
  }
  if (G->Vm == NULL || G->Vm->Destroyed) {           // 组持 VM 引用；Destroyed 无锁读，竞态时读到的是已回收页，只影响诊断
    RkgPfPreSkip(1u, G, FenceId, NULL);
    return;
  }
  B = (RKG_PFP_BUF *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*B), RKG_POOL_TAG);
  if (B == NULL) {
    RkgPfPreSkip(2u, G, FenceId, NULL);
    return;
  }
  Walk = RkgPagingGpuReadOpen(G->Vm->Process, &Why);
  if (Walk == NULL) {
    RkgPfPreSkip(3u, G, FenceId, Why);
    ExFreePoolWithTag(B, RKG_POOL_TAG);
    return;
  }
  if (InterlockedCompareExchange(&RkgPfPreOn, 1, 0) == 0) {
    GpuLog('I', "pfdump pre-read: on (PfPreRead %lu): before each submission is queued, the MOVE48 targets of its streams are "
           "read (the 64-byte line of each target and the next line) for the CS_FATAL dump; not for performance runs",
           Eng->PfPreRead);
  }
  for (q = 0; q < S->QueueCount; q++) {
    const RKG_SUB_QUEUE *Sq = &S->Queues[q];
    ULONG                Bytes = RkgPfDumpBytes(Sq->StreamSize, RKG_PFD_STREAM_MAX);
    ULONG                Got;
    ULONG                Nt;
    ULONG                k;

    if (Sq->StreamSize == 0) {
      continue;                                      // 空流标记不写环，不会出 CS_FATAL
    }
    RtlZeroMemory(&B->Snap, sizeof(B->Snap));
    Got = RkgPagingGpuRead(Walk, Sq->StreamAddr, B->Stream, Bytes);
    Nt = RkgPfsMov48Targets(B->Stream, Got / 8u, RKG_PFS_SRC_STREAM, B->T, 0u, RKG_PFS_TARGETS_MAX);
    B->Snap.Lines = RkgPfsTargetLines(B->T, Nt, B->Snap.Va, RKG_PF_PRE_LINES);
    for (k = 0; k < B->Snap.Lines; k++) {
      if (RkgPagingGpuRead(Walk, B->Snap.Va[k], B->Snap.W[k], RKG_PFS_LINE_BYTES) == RKG_PFS_LINE_BYTES) {
        B->Snap.ReadMask |= 1ull << k;
      }
    }
    B->Snap.Group = G->Handle;
    B->Snap.QueueIndex = Sq->QueueIndex;
    B->Snap.Fence = FenceId;
    RkgPfPreStore(Eng, &B->Snap);
  }
  RkgPagingGpuReadClose(Walk);
  ExFreePoolWithTag(B, RKG_POOL_TAG);
}

// 取出（组、队列）的快照拷到 *Out。没有时返返回 FALSE。PASSIVE；只在 PfPreLock 下拷内存。
static BOOLEAN
RkgPfPreFind (PRKG_ENGINE Eng, ULONG Group, ULONG QueueIndex, RKG_PF_PRE *Out)
{
  KIRQL   Irql;
  BOOLEAN Found = FALSE;
  ULONG   i;

  KeAcquireSpinLock(&Eng->PfPreLock, &Irql);
  for (i = 0; i < RKG_PF_PRE_SLOTS; i++) {
    if (Eng->PfPre[i].Group == Group && Eng->PfPre[i].QueueIndex == QueueIndex && Group != 0) {
      RtlCopyMemory(Out, &Eng->PfPre[i], sizeof(*Out));
      Found = TRUE;
      break;
    }
  }
  KeReleaseSpinLock(&Eng->PfPreLock, Irql);
  return Found;
}

static const char *const RkgPfdChainName[2] = { "ts", "ts_done" };
// 两条链最多 2 × 4 个节点；24 字节的节点最多跨 2 行，再加前一行，每个节点最多 3 行
#define RKG_PFD_LINES_ALL (2u * RKG_PFS_CHAIN_MAX * 3u)

// 写一条时间戳链的行：pfdump #n chain <名> head <va> tail <va>: <节点>{<next> <reports> <avail>} … <结尾>。
static VOID
RkgPfdChainLog (ULONG Nth, ULONG Which, const RKG_PFS_CHAIN *C, const RKG_PFS_NODE *Nodes, ULONG N, ULONG Stop, ULONG64 StopVa)
{
  CHAR   Row[400];
  PSTR   End = Row;
  size_t Left = sizeof(Row);
  ULONG  i;

  Row[0] = '\0';
  for (i = 0; i < N; i++) {
    (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " %llx{%016llx %016llx %016llx}", Nodes[i].Va, Nodes[i].W[0],
                               Nodes[i].W[1], Nodes[i].W[2]);
  }
  if (C->Head == 0) {
    (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " empty");
  } else if (Stop == RKG_PFS_WALK_END) {
    (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " end");
  } else if (Stop == RKG_PFS_WALK_LOOP) {
    (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " loop back to %llx", StopVa);
  } else if (Stop == RKG_PFS_WALK_UNMAPPED) {
    (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " %llx{not mapped}", StopVa);
  } else {
    (VOID)RtlStringCbPrintfExA(End, Left, &End, &Left, 0, " more from %llx (only %u nodes are read)", StopVa,
                               RKG_PFS_CHAIN_MAX);
  }
  GpuLog('W', "pfdump #%lu chain %s head %llx tail %llx:%s", Nth, RkgPfdChainName[Which], C->Head, C->Tail, Row);
}

// 一行 64 字节的日志：pfdump #n <What> <va>: <w0> … <w7>
static VOID
RkgPfdLineLog (ULONG Nth, PCSTR What, ULONG64 Va, const ULONG64 *W)
{
  GpuLog('W', "pfdump #%lu %s %llx: %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx", Nth, What, Va, W[0], W[1],
         W[2], W[3], W[4], W[5], W[6], W[7]);
}

// 子队列上下文、两条时间戳链、节点邻近的行与提交前快照的对照行（RkgPfDumpOne 在 target 行之后调）。返回写的行数。
// Ctx 是上下文目标的下标（RkgPfsFindCtx；-1 = 没有）。PASSIVE，不持锁。
static ULONG
RkgPfDumpChains (PRKG_ENGINE Eng, const RKG_PF_DUMP_REQ *R, PVOID Walk, const RKG_PFS_TARGET *T, int32_t Ctx)
{
  ULONG64       Cw[RKG_PFS_CTX_BYTES / 8u];
  RKG_PFS_CHAIN Ch[2];
  RKG_PFS_NODE  Nodes[2][RKG_PFS_CHAIN_MAX];
  ULONG         Nn[2];
  ULONG64       Lines[RKG_PFD_LINES_ALL];
  ULONG         NLines = 0;                          // 实际读的行数（不超过 16）
  ULONG         Want = 0;                            // 不受 16 行上限时应读的行数
  ULONG         Out = 0;
  RKG_PF_PRE   *Pre = NULL;
  BOOLEAN       PreOk = FALSE;
  ULONG         c;
  ULONG         i;
  ULONG         k;

  if (Ctx < 0) {
    GpuLog('W', "pfdump #%lu chain: no subqueue context (no MOVE48 r%u in the init stream)", R->Nth, RKG_PFS_CTX_REG);
    return 1u;
  }
  if (RkgPagingGpuRead(Walk, T[Ctx].Va & ~7ull, Cw, (ULONG)sizeof(Cw)) != sizeof(Cw)) {
    GpuLog('W', "pfdump #%lu chain: subqueue context %llx not mapped", R->Nth, T[Ctx].Va);
    return 1u;
  }
  RkgPfsCtxChains(Cw, &Ch[0], &Ch[1]);
  for (c = 0; c < 2u; c++) {
    uint32_t Stop;
    uint64_t StopVa;

    Nn[c] = RkgPfsChainWalk(Ch[c].Head, RkgPfdReadWords, Walk, Nodes[c], RKG_PFS_CHAIN_MAX, &Stop, &StopVa);
    RkgPfdChainLog(R->Nth, c, &Ch[c], Nodes[c], Nn[c], Stop, StopVa);
    Out++;
  }
  // 节点邻近的行：两条链读到的节点按链序合并去重，只读前 16 行，其余只计数
  for (c = 0; c < 2u; c++) {
    for (i = 0; i < Nn[c]; i++) {
      Want = RkgPfsNodeLines(Nodes[c][i].Va, RKG_PFS_NODE_BYTES, Lines, Want, RKG_PFD_LINES_ALL);
    }
  }
  NLines = (Want > RKG_PFS_DUMP_LINES_MAX) ? RKG_PFS_DUMP_LINES_MAX : Want;
  for (k = 0; k < NLines; k++) {
    ULONG64 V[RKG_PFS_LINE_WORDS];

    if (RkgPagingGpuRead(Walk, Lines[k], V, (ULONG)sizeof(V)) == sizeof(V)) {
      RkgPfdLineLog(R->Nth, "line", Lines[k], V);
    } else {
      GpuLog('W', "pfdump #%lu line %llx: not mapped", R->Nth, Lines[k]);
    }
    Out++;
  }
  if (Want > NLines) {
    GpuLog('W', "pfdump #%lu line: %lu more line(s) not read (at most %u per dump)", R->Nth, Want - NLines, RKG_PFS_DUMP_LINES_MAX);
    Out++;
  }
  if (Eng->PfPreRead == 0 || NLines == 0) {
    return Out;
  }
  // 提交前快照：fence 相同才逐行对照
  Pre = (RKG_PF_PRE *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Pre), RKG_POOL_TAG);
  if (Pre == NULL) {
    GpuLog('W', "pfdump #%lu pre: no memory to copy the snapshot", R->Nth);
    return Out + 1u;
  }
  PreOk = RkgPfPreFind(Eng, R->Group, R->QueueIndex, Pre);
  if (!PreOk) {
    GpuLog('W', "pfdump #%lu pre: no snapshot of group %lu queue %lu (the table keeps the latest %u queues)", R->Nth, R->Group,
           R->QueueIndex, RKG_PF_PRE_SLOTS);
    Out++;
  } else if (!R->Covered || Pre->Fence != R->Fence) {
    GpuLog('W', "pfdump #%lu pre: snapshot is for fence %llu, not %llu%s", R->Nth, Pre->Fence, R->Fence,
           R->Covered ? "" : " (no in-flight job covers extract)");
    Out++;
  } else {
    for (k = 0; k < NLines; k++) {
      for (i = 0; i < Pre->Lines && Pre->Va[i] != Lines[k]; i++) {
      }
      if (i == Pre->Lines) {
        GpuLog('W', "pfdump #%lu pre %llx: not in the snapshot", R->Nth, Lines[k]);
      } else if ((Pre->ReadMask & (1ull << i)) == 0) {
        GpuLog('W', "pfdump #%lu pre %llx: not mapped", R->Nth, Lines[k]);
      } else {
        RkgPfdLineLog(R->Nth, "pre", Lines[k], Pre->W[i]);
      }
      Out++;
    }
  }
  ExFreePoolWithTag(Pre, RKG_POOL_TAG);
  return Out;
}

static VOID
RkgPfDumpOne (PRKG_ENGINE Eng, const RKG_PF_DUMP_REQ *R)
{
  ULONG64       *Sw = NULL;
  ULONG64       *Iw = NULL;
  ULONG          SBytes = R->Covered ? RkgPfDumpBytes(R->StreamSize, RKG_PFD_STREAM_MAX) : 0u;
  ULONG          IBytes = RkgPfDumpBytes(R->InitSize, RKG_PFD_INIT_MAX);
  ULONG          SGot = 0;
  ULONG          IGot = 0;
  RKG_PFS_TARGET T[RKG_PFS_TARGETS_MAX];
  ULONG          Nt = 0;
  PVOID          Walk = NULL;
  PCSTR          Why = "ok";
  PCSTR          Flush = "";
  ULONG          Lines = 0;
  ULONG64        SnapSync = 0;                       // 同步对象数组的地址（第一个子队列上下文的第一个字）
  RKG_PFS_CTX_SET FragCtx;                           // 转储里各条片元流的平铺器上下文
  ULONG          i;

  FragCtx.N = 0;
  // 先清一次 GPU 缓存（L2 / LSC clean + invalidate），让 GPU 写过的数据回到内存，再按物理地址读。清缓存超时只写原因，
  // 不请求复位（诊断不改变故障处理的结果）。
  RkgHwGateShared(Eng);
  if (Eng->State == RKGPU_ENGINE_READY && RkgSchedHwOk(Eng)) {
    if (!NT_SUCCESS(GpuDevFlushCaches(Eng->Dev, "pfdump"))) {
      Flush = "; caches not flushed (flush timed out)";
    }
  } else {
    Flush = "; caches not flushed (GPU not available)";
  }
  RkgHwGateRelease(Eng);

  if (R->Vm->Destroyed) {
    Why = "the process was destroyed before the dump";
  } else if (((R->StreamAddr | R->InitAddr) & 7ull) != 0) {
    Why = "a stream address is not 8-byte aligned";
  } else {
    Sw = (ULONG64 *)ExAllocatePool2(POOL_FLAG_NON_PAGED, RKG_PFD_STREAM_MAX + RKG_PFD_INIT_MAX, RKG_POOL_TAG);
    if (Sw == NULL) {
      Why = "no memory for the dump buffer";
    } else {
      Iw = Sw + RKG_PFD_STREAM_MAX / 8u;
      Walk = RkgPagingGpuReadOpen(R->Vm->Process, &Why);   // VM 引用保活进程对象
    }
  }
  if (Walk != NULL) {
    SGot = (SBytes != 0) ? RkgPagingGpuRead(Walk, R->StreamAddr, Sw, SBytes) : 0u;
    IGot = (IBytes != 0) ? RkgPagingGpuRead(Walk, R->InitAddr, Iw, IBytes) : 0u;
    Nt = RkgPfsMov48Targets(Sw, SGot / 8u, RKG_PFS_SRC_STREAM, T, 0u, RKG_PFS_TARGETS_MAX);
    Nt = RkgPfsMov48Targets(Iw, IGot / 8u, RKG_PFS_SRC_INIT, T, Nt, RKG_PFS_TARGETS_MAX);
  }
  if (R->Covered) {
    GpuLog('W', "pfdump #%lu: group %lu CSG %lu CS %lu fence %llu seqno %llu exception 0x%lx info 0x%llx extract %llx insert %llx; "
           "stream %llx+%lu, init stream %llx+%lu, %lu mov48 target(s)%s", R->Nth, R->Group, R->Slot, R->Cs, R->Fence, R->Seqno,
           R->Exception, R->Info, R->Extract, R->Insert, R->StreamAddr, R->StreamSize, R->InitAddr, R->InitSize, Nt, Flush);
  } else {
    GpuLog('W', "pfdump #%lu: group %lu CSG %lu CS %lu exception 0x%lx info 0x%llx extract %llx insert %llx; no in-flight job "
           "covers extract %llx, init stream %llx+%lu, %lu mov48 target(s)%s", R->Nth, R->Group, R->Slot, R->Cs, R->Exception,
           R->Info, R->Extract, R->Insert, R->Extract, R->InitAddr, R->InitSize, Nt, Flush);
  }
  Lines++;
  if (Walk == NULL) {
    GpuLog('W', "pfdump #%lu: memory not read: %s", R->Nth, Why);
    Lines++;
  } else {
    Lines += RkgPfDumpWords(R->Nth, "stream", Sw, SGot, SBytes);
    Lines += RkgPfDumpWords(R->Nth, "init", Iw, IGot, IBytes);
    for (i = 0; i < Nt; i++) {
      ULONG64 V[RKG_PFS_CTX_BYTES / 8u];
      PCSTR   Src = (T[i].Src == RKG_PFS_SRC_INIT) ? "init" : "stream";
      BOOLEAN IsCtx = (BOOLEAN)RkgPfsIsCtxTarget(&T[i]);
      ULONG   Bytes = IsCtx ? RKG_PFS_CTX_BYTES : RKG_PFD_TARGET_BYTES;

      // 立即数不按 8 字节对齐时从向下取整的地址读（物理读要求 8 字节对齐）。子队列上下文读 128 字节，分两行写
      if (RkgPagingGpuRead(Walk, T[i].Va & ~7ull, V, Bytes) != Bytes) {
        GpuLog('W', "pfdump #%lu target %llx (mov48 r%lu at %s +%lx): not mapped", R->Nth, T[i].Va, T[i].Reg, Src,
               T[i].Word * 8u);
        Lines++;
        continue;
      }
      GpuLog('W', "pfdump #%lu target %llx (mov48 r%lu at %s +%lx%s): %016llx %016llx %016llx %016llx %016llx %016llx %016llx "
             "%016llx", R->Nth, T[i].Va, T[i].Reg, Src, T[i].Word * 8u, IsCtx ? ", subqueue context" : "", V[0], V[1], V[2],
             V[3], V[4], V[5], V[6], V[7]);
      Lines++;
      if (IsCtx) {
        ULONG64 So[6];

        GpuLog('W', "pfdump #%lu target %llx +40: %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx", R->Nth,
               T[i].Va, V[8], V[9], V[10], V[11], V[12], V[13], V[14], V[15]);
        Lines++;
        // 上下文的第一个字是用户态队列的同步对象数组的地址（PanVK 的 struct panvk_cs_subqueue_context.syncobjs），三个
        // 子队列各 16 字节：序号与状态。片元子队列等分块完成、内核之外的跨子队列等待都看这三个序号。
        if ((V[0] & 7u) == 0 && V[0] >= 0x1000u && RkgPagingGpuRead(Walk, V[0], So, (ULONG)sizeof(So)) == sizeof(So)) {
          GpuLog('W', "pfdump #%lu user syncobjs %llx (iter_sb %lu): vertex/tiler seqno %llu status %08lx, fragment seqno %llu "
                 "status %08lx, compute seqno %llu status %08lx", R->Nth, V[0], (ULONG)V[1], So[0], (ULONG)So[1], So[2],
                 (ULONG)So[3], So[4], (ULONG)So[5]);
        } else {
          GpuLog('W', "pfdump #%lu user syncobjs %llx: not mapped", R->Nth, V[0]);
        }
        Lines++;
        // 同步对象数组之后的一行是 PanVK 片元一侧的诊断记录 frag_diag（位置与字段见 pfscene.h）：三条子队列的上下文
        // 第一个字相同，不论转储的是哪一条子队列都读到同一行。判别实验 frag_sync_log 关时五个值都是 0。只读，不改调度。
        {
          ULONG64           Frag[RKG_PFS_LINE_WORDS];
          ULONG64           Fva = RkgPfsFragDiagVa(V[0]);
          RKG_PFS_FRAG_DIAG D;

          if (Fva != 0 && RkgPagingGpuRead(Walk, Fva, Frag, (ULONG)sizeof(Frag)) == sizeof(Frag)) {
            RkgPfsFragDiagDecode(Frag, &D);
            GpuLog('W', "pfdump #%lu user syncobjs %llx +%x: vt passes %lu, fragment pass %lu (%lu with tiling), wait point "
                   "%llu, vt seqno %llu", R->Nth, V[0], RKG_PFS_SYNC_FRAG_DIAG, (ULONG)D.VtPasses, (ULONG)D.FragPasses,
                   (ULONG)D.FragTiledPasses, D.WaitPoint, D.VtSeqno);
          } else {
            GpuLog('W', "pfdump #%lu user syncobjs %llx +%x: not mapped", R->Nth, V[0], RKG_PFS_SYNC_FRAG_DIAG);
          }
          Lines++;
        }
        if (SnapSync == 0 && RkgPfsPsnapVa(V[0]) != 0) {
          SnapSync = V[0];                           // 快照环在同一块分配里（RkgPfdPlistSnapLog），转储末尾再读
        }
      }
    }
    Lines += RkgPfDumpChains(Eng, R, Walk, T, RkgPfsFindCtx(T, Nt));
    // 平铺器上下文：报 CS_FATAL 的若是顶点与分块或片元子队列，从它自己的流找；再转储同组另外两条子队列的未完成作业
    if (SGot >= 8u) {
      Lines += RkgPfdTilerLog(R->Nth, R->Cs, Sw, SGot / 8u, R->FaultVa, RkgPfdReadWords, Walk, &FragCtx);
    }
    Lines += RkgPfdPeerLog(R, Walk, &FragCtx);
    // 片元作业开始时的快照环（判别实验 frag_plist_snap，关时一行 off）：按上面找到的片元平铺器上下文挑槽
    Lines += RkgPfdPlistSnapLog(R->Nth, SnapSync, &FragCtx, RkgPfdReadWords, Walk);
  }
  GpuLog('W', "pfdump #%lu done: %lu line(s)", R->Nth, Lines + 1u);   // 行数含首行与本行
  RkgPagingGpuReadClose(Walk);
  if (Sw != NULL) {
    ExFreePoolWithTag(Sw, RKG_POOL_TAG);
  }
}

// render.h 原型处的说明。调度线程，PASSIVE，不持锁。
_Use_decl_annotations_
VOID
RkgSchedPfDumpRun (PRKG_ENGINE Eng, BOOLEAN Drop)
{
  RKG_PF_DUMP_REQ Reqs[RKG_PF_DUMP_MAX];
  ULONG           N = 0;
  ULONG           i;

  if (InterlockedExchange(&RkgPfDumpPending, 0) == 0) {
    return;
  }
  RkgLockAcquire(&Eng->SchedLock);
  for (i = 0; i < RKG_PF_DUMP_MAX; i++) {
    if (Eng->PfDump[i].Vm != NULL) {
      Reqs[N++] = Eng->PfDump[i];
      RtlZeroMemory(&Eng->PfDump[i], sizeof(Eng->PfDump[i]));
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  for (i = 0; i < N; i++) {
    if (Drop) {
      GpuLog('W', "pfdump #%lu: group %lu CSG %lu CS %lu not dumped: the scheduler thread is stopping", Reqs[i].Nth, Reqs[i].Group,
             Reqs[i].Slot, Reqs[i].Cs);
    } else {
      RkgPfDumpOne(Eng, &Reqs[i]);
    }
    RkgVmPut(Reqs[i].Vm);                            // 可能是最后一个引用：不持锁、PASSIVE
  }
}

// 主循环：等 {StopEvent, SchedWake}（超时 = 最近的作业 deadline，没有时 RKG_SCHED_IDLE_WAKE_MS）→ 取事件 → 复位 → 页错误 →
// HwGate 共享 + SchedLock{固件事件、完成扫描、超时检查、推入} → tiler OOM → 组释放链 → 看门狗。
// 中断位只当"该看看了"的提示：事件处理直接读各在槽 CSG 的 req/ack（hw.c 的 DPC 转发没接上时也不会漏处理，只是要等下次醒来）。
VOID
RkgSchedThreadMain (PVOID Context)
{
  PRKG_ENGINE   Eng = (PRKG_ENGINE)Context;
  PVOID         Objs[2];
  LARGE_INTEGER Timeout;
  ULONG64       Now, Wait, Next = 0;
  ULONG64       LogSeen, LogLast = 0, LogDue = 0;   // 写穿日志限速落盘（RkgSchedLogPersist）
  ULONG64       RoundAt = 0, WakeDue;                // 本轮醒来的时刻与等待的到期时刻（停顿计时）
  RKG_SCHED_STEPS     Steps;                         // 本轮走到哪一步、哪一步最久
  RKG_SCHED_STALL_LOG Stall = { 0, 0, 0 };           // 停顿行的限速与计数
  ULONG         Job, Mmu, Why;
  NTSTATUS      St;
  RKG_FAULT_INFO Faults[GPU_AS_COUNT];               // 本轮用户 AS 页错误现场
  ULONG         NFaults;
  BOOLEAN       BindWait;                            // 还有组在等绑槽 → 10 ms 轮询
  BOOLEAN       SuspPending = FALSE;                 // 还有挂起请求没收尾（缩短等待，兜住没有中断的 ack）
  ULONG64       SuspNext = 0;                        // 挂起请求下一次重查的时刻
  ULONG64       StatSig = 0;                         // 汇总行（计数有变化、限速 1 s）
  ULONG64       StatLast = 0;
  RKG_KBO      *Zombie = NULL;                       // 本轮摘下的离槽组的环与接口页

  Objs[0] = &Eng->StopEvent;
  Objs[1] = &Eng->SchedWake;
  // 负载统计从线程启动起按闲计时，忙由第一次写门铃寄存器开始（gpuload.h 的 GpuLoadBegin）。
  // 取样与 60 s 汇总由选档线程做（device.c 的 GpuDvfsThreadMain，每 50 ms 一次）；这里只把每次起线程的
  // 起点重置一次，上一次停在忙也不带过来。
  {
    KIRQL LoadIrql;

    KeAcquireSpinLock(&Eng->Dev->GpuLoadLock, &LoadIrql);
    RtlZeroMemory(&Eng->Dev->GpuLoad, sizeof(Eng->Dev->GpuLoad));   // 每次起线程重新计（上一次停在忙也不带过来）
    GpuLoadBegin(&Eng->Dev->GpuLoad, GpuNow100ns());
    KeReleaseSpinLock(&Eng->Dev->GpuLoadLock, LoadIrql);
  }
  GpuLog('I', "sched: thread started (job timeout %u ms)", Eng->JobTimeoutMs);
  LogSeen = GpuLogTotal();                           // 之前的内容由 ENGINE_CTL 结束时落盘（engine.c）
  for (;;) {
    Now = GpuNow100ns();
    Wait = (ULONG64)RKG_SCHED_IDLE_WAKE_MS * 10000u;
    if (Next != 0) {
      ULONG64 D = (Next > Now) ? Next - Now : 0;

      if (D < Wait) {
        Wait = D;
      }
    }
    if (LogDue != 0) {
      ULONG64 D = (LogDue > Now) ? LogDue - Now : 0;

      if (D < Wait) {
        Wait = D;
      }
    }
    if (SuspPending && Wait > 100000u) {
      Wait = 100000u;                                // 挂起 ack 没等到中断也至少每 10 ms 看一次
    }
    if (Wait < 10000) {
      Wait = 10000;                                  // 至少 1 ms：到期处理后不空转
    }
    Timeout.QuadPart = -(LONGLONG)Wait;
    WakeDue = Now + Wait;                            // 醒来晚于它多少：线程本身没在跑（停顿行写出这个差值）
    RkgSchedPhaseSet(Eng, RKG_SCHED_PHASE_WAIT);
    St = KeWaitForMultipleObjects(2, Objs, WaitAny, Executive, KernelMode, FALSE, &Timeout, NULL);
    if (St == STATUS_WAIT_0) {
      break;
    }
    RoundAt = GpuNow100ns();                         // 本轮从这里算到轮末落盘返回（判定见 RkgSchedStallPlan）
    Steps.Since = 0u;                                // 上一轮末尾到醒来的这一段是等待，不算某一步的用时
    Steps.Worst = 0u;
    RkgSchedStep(Eng, RoundAt, RKG_SCHED_PHASE_ROUND, &Steps);
    Why = RkgEngineTakeEvents(Eng, &Job, &Mmu);
    InterlockedExchange64(&Eng->SchedWokeAt, (LONG64)GpuNow100ns());   // 未绑槽看护的日志行写出最近一次醒来
    InterlockedExchange(&Eng->SchedWokeWhy, (LONG)Why);
    UNREFERENCED_PARAMETER(Job);                     // CSG 位只是提示：下面逐槽读 req/ack

    // 负载取样与 60 s 汇总由选档线程做（device.c 的 GpuDvfsThreadMain）。本线程不再取样：两处取样会把
    // 同一组累计各清一次，汇总行只剩最后一次 50 ms 的数据。
    NFaults = 0;
    if (Eng->Tdr.Active != 0) {
      // 整卡 TDR：ResetFromTimeout 执行期间它独占 HwGate，本线程在下面取门处等它返回（有界：硬件步骤在那一个 DDI 内
      // 做完）。返回之后到 RestartFromTimeout 之间是系统的清理期：引擎已复位、State 为 RESETTING，加锁段整段跳过，
      // 不绑槽、不推作业；本轮的页错误位与抢占请求是复位前的现场，作废（RestartFromTimeout 撤掉抢占、清退役表）。
      // 复位请求不在这里丢：交给 RkgResetRun 清掉——它看到 Tdr.Active 非 0 就在取 CtlLock 与 HwGate 之前放弃这一次、
      // 清 ResetPending 并写一行原因。留给它清的理由：ResetPending 一直留着，此后手动复位的 0→1 不再成立，看门狗也
      // 因它非 0 不再 ping。Tdr.Active 在这里判过之后被 RestartFromTimeout 清掉时，RkgResetRun 按正常慢复位处理这次
      // 请求，这是对的：请求仍然有效，引擎此刻是 READY 或 LOST。本线程此刻不持任何锁，与下面一支的调用条件相同。
      // 无组队列（系统 / GDI 上下文）上的提交仍然执行：系统在清理期送分页记录并等它们的进度栅栏。
      if (Why & RKG_WAKE_RESET) {
        RkgResetRun(Eng);
      }
      Why &= ~(ULONG)RKG_WAKE_RESET;
      Mmu = 0;
    } else if (Why & RKG_WAKE_RESET) {
      // reset.c 的复位步骤 ①～⑧：自己拿 CtlLock（带超时、查 StopEvent）+ HwGate 独占；本线程此刻不持任何锁。
      // 复位清空了槽和 AS，这一轮的页错误位作废。复位后本轮继续往下走（State 为 READY 时没有在槽组，
      // 什么也不做；LOST / OFF 时跳过加锁段），释放链顺带收掉复位解绑的组。
      // 原因 1..6 不排 RkgResetRun（置 Faulted），这条只剩 MANUAL（诊断 / 操作员逃生口）
      RkgResetRun(Eng);
    } else if (Eng->Faulted != 0) {
      // 引擎判死（内部触发，原因 1..6）：本轮不推作业、不报 DMA_COMPLETED / 不推进 fence（VidSch 看不到进展，
      // TdrDelay 后 TDR 接手）、不收抢占（TDR Restart 的 RkgRetireTdrRestart 会撤掉等待中的抢占）、不看门狗
      //（reset.c 已按 Faulted 跳过）、不绑槽、不收 CS 事件（要等固件的响应）。
      // 只做无硬件访问的收尾（释放链）。引擎空闲时 fault 没有未完成 fence：要等下一次提交的 fence 不推进才触发 TDR
      //（接受此代价）。清 Faulted 的出口：TDR Restart ⑧ / RkgTdrAbandon / 引擎停止 / MANUAL 慢复位。
      // AS0 的页错误仍处理：MMU 的 AS 寄存器与中断屏蔽属于 GPU，RkgVmHandleFaults 自己按 RkgVmHwOk 判断能不能访问，
      // 与固件是否响应无关。判死在先、AS0 页错误在后时，不在这里关掉屏蔽的第 0 位就会一直反复进中断。只交 AS0 位：
      // 用户 AS 的位照旧作废（引擎已判死，TDR 会收回全部 AS）。AS0 不进 Faults，NFaults 因此保持 0；
      // RkgResetRequest 在已判死时是空操作。
      if ((Mmu & 1u) != 0) {
        RkgVmHandleFaults(Eng, 1u, Faults, &NFaults);
      }
      // 判死到窗口打开之间（系统刚注入故障、还没走到 ResetFromTimeout），系统可能已经把分页包送来。
      // 这一段不执行它们（分页记录里的 AS 刷新与使能要写寄存器，固件已判无响应），但要写一行原因：直接跳过时
      // RkgHwqSysRunPlan 的 FAULTED 一档从主循环到不了，日志上这一段是空白（开发板现场如此）。
      if (RkgHwqSysStaged(Eng->Dev)) {
        RkgHwqSysSkipLog(Eng, RKG_HWQ_SYSRUN_WHY_FAULTED);
      }
      RkgGroupReleaseDrain(Eng);
      Next = 0;                                         // 没有作业 deadline 可等：按 RKG_SCHED_IDLE_WAKE_MS 或事件醒
      RkgSchedRoundEnd(Eng, &LogSeen, &LogLast, &LogDue, RoundAt, WakeDue, Why, &Steps, &Stall);  // 判死 'E' 行立即落盘
      continue;
    } else if (Eng->State == RKGPU_ENGINE_SUSPENDED) {
      // 引擎已挂起（温路径的 D3）。不读写寄存器、不处理页错误与抢占、不绑槽、不推作业：AS 已解绑、组不在槽、
      // 提交留在各队列的待发链上。页错误位在这期间作废（开关已关；恢复后绑槽时 AS 重新使能，真故障会再来）。只收释放链。
      if (Mmu != 0) {
        InterlockedIncrement(&Eng->WStat.PsDroppedFaults);
      }
      // 运行时电源断电期间（RtpmOff 为 1）无组队列（系统 / GDI 上下文）的提交仍然由 CPU 执行、不唤醒 GPU：分页记录只改
      // 页表内存，AS 命令由 RkgVmHwDecide 判 HALTED 挡住（hwq.h 的 RkgHwqSysRunPlan 说明）。D3 的挂起（RtpmOff 为 0）不执行。
      // 这里不持锁，与主路径同一调用条件
      if (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) {
        RKG_HWQ_SYSRUN_IN   SysIn;
        RKG_HWQ_SYSRUN_PLAN SysPlan;

        SysIn.TdrActive = (Eng->Tdr.Active != 0) ? 1u : 0u;
        SysIn.EngState = (uint32_t)Eng->State;
        SysIn.Faulted = (Eng->Faulted != 0) ? 1u : 0u;
        SysIn.HwOk = RkgSchedHwOk(Eng) ? 1u : 0u;
        SysIn.RtpmOff = 1u;
        if (RkgHwqSysRunPlan(&SysIn, &SysPlan) != RKG_HWQ_SYSRUN_NO) {
          RkgHwqRunSystemSubmits(Eng);
        }
      }
      RkgGroupReleaseDrain(Eng);
      Next = 0;
      RkgSchedRoundEnd(Eng, &LogSeen, &LogLast, &LogDue, RoundAt, WakeDue, Why, &Steps, &Stall);
      continue;
    } else if (Mmu != 0) {
      RkgVmHandleFaults(Eng, Mmu, Faults, &NFaults); // 不持锁；内部对故障 VM 调 RkgGroupKillVm（取回现场与肇事包 fence）
    }
    if (NFaults != 0) {
      RkgSchedReportFaults(Eng, Faults, NFaults);    // 锁外：写现场行；DMA_PAGE_FAULTED 由退役表按序报
    }
    if (Eng->Tdr.Active == 0) {
      RkgSchedPreemptTake(Eng);                      // 有抢占请求就先切表、对被切下包的组发挂起（推入之前）
    }

    Next = 0;
    BindWait = FALSE;
    SuspPending = FALSE;                             // 本轮不处理挂起（复位 / 判死 / 已挂起）时撤掉上一轮的等待
    SuspNext = 0;
    RkgSchedStep(Eng, GpuNow100ns(), RKG_SCHED_PHASE_LOCKED, &Steps);
    RkgHwGateShared(Eng);
    if (Eng->State == RKGPU_ENGINE_READY && RkgSchedHwOk(Eng)) {
      RkgLockAcquire(&Eng->SchedLock);
      RkgSchedProcessEventsLocked(Eng);
      RkgSchedScanCompletionLocked(Eng);
      SuspPending = (BOOLEAN)(RkgSchedSuspendPollLocked(Eng, &SuspNext) != 0);   // 各槽挂起请求：确认则离槽，到上限升级终止
      RkgSchedCheckTimeoutsLocked(Eng);
      RkgHwqDrainSubmitLocked(Eng);                  // 硬件队列的待发表 → 各队列的待发链（或作废）
      BindWait = RkgSchedBindWaitingLocked(Eng);     // 未绑槽且就绪的 WDDM 组 → 绑槽 + START（槽 / AS 满且空闲换出无解时这里做时间片轮转）
      RkgSchedPushAllLocked(Eng);
      Zombie = RkgGroupZombieTakeLocked(Eng);        // 组离槽后收它在槽拆除留下的环与接口页
      Next = RkgSchedNextDeadlineLocked(Eng);
      if (SuspNext != 0 && (Next == 0 || SuspNext < Next)) {
        Next = SuspNext;                             // 挂起请求的重查时刻也要定时唤醒（没有 ACK 中断时兜住上限）
      }
      RkgLockRelease(&Eng->SchedLock);
    }
    RkgHwGateRelease(Eng);
    RkgSchedTimeoutReportFlush(Eng);
    RkgSchedStep(Eng, GpuNow100ns(), RKG_SCHED_PHASE_SYSTEM, &Steps);
    {
      // 系统上下文上的硬件队列没有组，不能走绑槽与写环；提交由 CPU 执行分页命令表。
      // 是否执行交给纯函数判（窗口里照样执行，其余要求 READY 且硬件可用）。必须在放掉 HwGate 之后调：
      // 本函数拿 SysRunLock 与 PagingLock（L1.5），不能与 HwGate（L2）反序。
      // 判"不执行"时按纯函数给的原因写一行（只写第一次，之后计数）：保留的提交系统等不到栅栏，日志要能说明是哪一档。
      RKG_HWQ_SYSRUN_IN   SysIn;
      RKG_HWQ_SYSRUN_PLAN SysPlan;

      SysIn.TdrActive = (Eng->Tdr.Active != 0) ? 1u : 0u;
      SysIn.EngState = (uint32_t)Eng->State;
      SysIn.Faulted = (Eng->Faulted != 0) ? 1u : 0u;
      SysIn.HwOk = RkgSchedHwOk(Eng) ? 1u : 0u;
      SysIn.RtpmOff = (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) ? 1u : 0u;
      if (RkgHwqSysRunPlan(&SysIn, &SysPlan) != RKG_HWQ_SYSRUN_NO) {
        RkgHwqRunSystemSubmits(Eng);
      } else if (RkgHwqSysStaged(Eng->Dev)) {
        RkgHwqSysSkipLog(Eng, SysPlan.Why);
      }
    }
    RkgKboFreeChain(Zombie);                         // 锁外销毁（内核 BO 不持 SchedLock 释放）
    Zombie = NULL;
    RkgRetireAdvance(Eng->Dev);                      // 报连续完成的最大 fence（含带错完成的；表空时补报等待中的抢占）
    RkgGpuRtpmIdleEdge(Eng->Dev);                    // 运行时电源（模式 2）：两条提交路径都已退役时布置空闲计时器（不持锁）
    if (BindWait) {
      ULONG64 Poll = GpuNow100ns() + 100000u;        // 10 ms 后再试（等 VidMm 建预留区所在的 level-1 表 / 根表落到 VM）

      if (Next == 0 || Poll < Next) {
        Next = Poll;
      }
    }

    RkgSchedStep(Eng, GpuNow100ns(), RKG_SCHED_PHASE_HOUSEKEEP, &Steps);
    RkgSchedTilerOom(Eng);                           // 分配时不持 SchedLock
    RkgSchedPfDumpRun(Eng, FALSE);                   // CS 致命错误的命令流转储：读 GPU 内存只在 PASSIVE、不持锁
    RkgGroupReleaseDrain(Eng);                       // 内核 BO 在不持 SchedLock 时释放
    if (Why & RKG_WAKE_WATCHDOG) {
      LONG FaultedBefore = InterlockedCompareExchange(&Eng->Faulted, 0, 0);

      RkgWatchdogRun(Eng);                           // reset.c：不持锁调用，内部 HwGate 共享下 ping，超时 → RkgResetRequest
      // 硬件调度打开时，看门狗判死要立刻告诉系统（GPU_ENGINE_TIMEOUT），不等 VidSch 的 TdrDelay。
      // 只在"没判死 → 已判死"的跳变、且原因是固件 ping 超时（原因 1）时报一次；软件调度与其它原因不报。
      if (RkgHwqTimeoutPlan((Eng->HwSchActive != 0) ? 1u : 0u, (FaultedBefore != 0) ? 1u : 0u,
                            (Eng->Faulted != 0) ? 1u : 0u, Eng->FaultReason, RKGPU_RESET_PING_TIMEOUT) != 0u) {
        (VOID)RkgHwqReportEngineTimeout(Eng->Dev, "FW ping watchdog");
      } else if (Eng->HwSchActive != 0 && FaultedBefore == 0 && Eng->Faulted != 0 &&
                 Eng->FaultReason >= RKGPU_RESET_CSG_ACK_TIMEOUT && Eng->FaultReason <= RKGPU_RESET_MCU_FAULT) {
        // 原因 2..6 由 VidSch 的 TDR 接手，不报 GPU_ENGINE_TIMEOUT。留一行说明原因与取值，每种原因只写第一次。
        LONG Nth = InterlockedIncrement(&RkgHwqTimeoutUnreported[Eng->FaultReason]);

        if (Nth == 1) {
          GpuLog('W', "hwq: engine faulted by reason %u: no GPU_ENGINE_TIMEOUT (hwsch %u, faulted %ld -> %ld), "
                 "the VidSch TDR handles it (unreported #%ld)", Eng->FaultReason, Eng->HwSchActive,
                 FaultedBefore, (LONG)Eng->Faulted, Nth);
        }
      }
    }
    {
      // persist 点打一行新路径计数汇总（有变化才打，最多每秒一次；没打的变化留到下一轮）
      ULONG64 Sig = RkgWStatSig(Eng);

      Now = GpuNow100ns();
      if (Sig != StatSig && Now - StatLast >= 10000000u) {
        RkgWStatLog(Eng->Dev, "persist");
        StatSig = Sig;
        StatLast = Now;
      } else if (Sig != StatSig && (Next == 0 || StatLast + 10000000u < Next)) {
        Next = StatLast + 10000000u;                 // 被限速挡下的变化：到点再醒一次补打
      }
    }
    RkgSchedRoundEnd(Eng, &LogSeen, &LogLast, &LogDue, RoundAt, WakeDue, Why, &Steps, &Stall);  // 本轮末尾、不持锁
  }
  RkgGroupReleaseDrain(Eng);                         // 引擎停止：KillAll 放掉的组
  RkgSchedPfDumpRun(Eng, TRUE);                      // 没来得及做的转储：写放弃行、放 VM 引用
  GpuLog('I', "sched: thread exits");
  PsTerminateSystemThread(STATUS_SUCCESS);
}


// 单引擎复位的第 9 步：RetireLock 下清退役表，
// 把驱动的最后完成值置为 LastAborted（= 驱动的最后提交值，系统也把节点的最后完成值置为它），撤掉等待中与还没取走的
// 抢占，并让抢占代数加一——复位前发出、复位后才处理的抢占请求在调度线程的三处检查里被丢掉。不补报 DMA_COMPLETED；
// 不动 HeldPaging（调用者在第 7 步已因分页包返回失败）。
_Use_decl_annotations_
VOID
RkgRetireEngineReset (PGPU_DEVICE Dev, UINT LastAborted)
{
  PRKG_ENGINE Eng = Dev->Eng;
  LONG        Completed;
  LONG        Submitted;
  LONG        Gen;
  ULONG       Flushed = 0;
  ULONG       HeldPaging;
  KIRQL       Irql;

  if (Eng == NULL) {
    return;
  }
  KeAcquireSpinLock(&Eng->RetireLock, &Irql);
  Completed = Dev->LastCompletedFenceId;
  Submitted = Dev->LastSubmittedFenceId;
  while (!IsListEmpty(&Eng->RetireList)) {
    PRKG_FENCE_TRACK T = CONTAINING_RECORD(RemoveHeadList(&Eng->RetireList), RKG_FENCE_TRACK, Link);

    InitializeListHead(&T->Link);
    RkgTrackPut(T);
    Flushed++;
  }
  Eng->RetireCount = 0;
  InterlockedExchange(&Dev->LastCompletedFenceId, (LONG)LastAborted);
  Eng->SuspendResetPending = FALSE;
  Eng->SuspendResetUntrackedPaging = FALSE;
  Eng->PreemptWaiting = FALSE;
  InterlockedExchange(&Eng->PreemptReq, 0);
  Gen = InterlockedIncrement(&Eng->PreemptGen);
  HeldPaging = Eng->HeldPagingCount;
  KeReleaseSpinLock(&Eng->RetireLock, Irql);
  (VOID)InterlockedExchange(&RkgRetireHeldForReset, 0);   // 压到复位之后的分页包随表一并放掉（正常走不到，见其定义处）
  GpuLog('I', "tdr: engine reset: retire table flushed (%lu entries), last completed %ld -> %u (submitted %ld), preempt "
         "request and waits withdrawn, PreemptGen %ld", Flushed, Completed, LastAborted, Submitted, Gen);
  if (HeldPaging != 0) {
    GpuLog('W', "tdr: engine reset: field Eng->HeldPagingCount is %lu, expected 0: not touched, caller must fail on paging",
           HeldPaging);
  }
}
