// hwq_exec.c：硬件调度下的提交与执行（SubmitCommandToHwQueue 的判定与入队、待发表交接、系统 / GDI 上下文的执行、
//   ResetHwEngine 的栅栏现场；GDI 呈现记录的执行端），原在 submit.c 与 ddi.c。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-HWS-SUB、KMD-HWS-SUSP、KMD-MEM-PT、DSP-PRES-BLT
//
// 系统上下文队列的栅栏写地址二选一（提交给的 → 驱动映射；建队列给的是只读映射）；建队列时映射没建成（FencePending）的
//   提交放行，完成路径在 PASSIVE、持 SysRunLock 时经 RkgPagingFenceMap 补建（走分页进程页表），作废的提交在 drain 时补写地址。
// 整卡 TDR 的清理期（ResetFromTimeout 返回到 RestartFromTimeout）里照样执行无组队列（系统 / GDI 上下文）上的提交：系统
//   在两个复位 DDI 之间等这些栅栏推进（PurgeSegments → QueueSystemCommandAndWait → WaitForFence），不推进就不调重启阶段。
//   清理期不写环、不写门铃寄存器、不绑槽。
// 原型在 hwq.h（调用方：hwq.c 的 DDI 入口与拆队列、ResetHwEngine，gpu_rtpm.c，submit.c 的调度线程，ddi.c 的 RkgSubmitNull）；
// 与 submit.c 共用的作业外壳 RKG_JOB_X、作业链表的成对操作与 RkgHwqRaise64 在 sched_int.h，作业的释放与回收（RkgJobFree /
// RkgJobRetire）仍在 submit.c。
#include "wddmif.h"    // render.h + RKG_SUB_PRIV（rk3588gpu_wddm.h）+ 原型
#include "hwq.h"       // 本文件各函数的原型、硬件队列的待发表、提交判定与 RKG_HWQ（提交从 SubmitCommandToHwQueue 来）
#include "hwq_calc.h"  // 暂扣进度栅栏的来源（RKG_HWQ_HOLD_SRC_*）、无组队列的执行判定
#include "dispout.h"   // RKG_DISP_BLT_REC 与 PresentReject 计数；执行端经 RKG_CORE_HOOKS.DispBltExec 调 dispout_blt.c 的 RkgDispBltExecute
#include "core_hooks.h" // RKG_CORE_HOOKS：GDI 位块记录的执行端（DispBltExec）
#include "sched_int.h" // RKG_JOB_X、RkgJobTakeHead / RkgJobLinkTail、RkgHwqRaise64、RkgJobFree / RkgJobRetire

// 硬件队列提交的限频计数（只用于日志；每种原因第一次写全，之后每 64 次一行）。原因各占一个计数器：
// 一个计数器盖几种原因时，另一种原因第一次出现就被当成"之后"，那一次拒绝没有原因行。
static LONG RkgHwqRejSubPriv;                               // 私有数据不可读
static LONG RkgHwqRejSubArgs[RKG_HWQ_SUB_R_COUNT];          // 入参不合格，按 Plan.Reason 分槽（槽 0 不用）
static LONG RkgHwqRejSubGroup;                              // 队列没有组
static LONG RkgHwqRejSubMem;                                // 非分页内存不足
static LONG RkgHwqCancelStaged; // 组不能收活或队列号已拆，当场作废的提交
static LONG RkgHwqCancelWaitCtx; // 其中组带"待作废"标记（作业超时杀组、等系统作废硬件上下文）的作废
static LONG RkgHwqSubmits;      // 收下的硬件队列提交
static LONG RkgHwqPresentSubmits; // 其中带内核写的呈现记录（RKG_SUB_F_PRESENT_BLT）的提交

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
static LONG RkgHwqSysRounds;     // 调度线程执行过无组提交的轮数（日志限频）

// 系统上下文队列的栅栏写地址。FenceMapVa 已有就返回它；还没有（建队列时 CPU 映射为空且当时页表没描述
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
// 更早排队的提交。私有数据：至多一条 RKG_DISP_BLT_REC，随后是 SignalMonitoredFence 的写栅栏记录；执行端是本文件的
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
  } else if (GpuLogSampled(Nth, 32)) {
    // 按提交频率出现，前 32 次 I，之后每 1024 次一行 D（行里 submit #Nth 是累计数），见 rk3588gpu.h 的 GpuLogSampled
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
  LONG        Run;
  static LONG StaleSeen;                             // 硬件队列路径上 TLB 失效没做成的提交数（第一次写原因，之后只计数）
  static LONG RunNth;                                // 执行过的分页命令表（日志限频的累计数）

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
  // 按提交频率出现，首次与每 1024 次一行，见 rk3588gpu.h 的 GpuLogSampled。执行数不等于记录数、有拒绝、有 TLB 失效
  // 没做成的照常每次写；行尾 run #n 是累计执行次数。
  Run = InterlockedIncrement(&RunNth);
  if (Done != N || Rejected != 0 || Stale != 0 || GpuLogSampled(Run, 1)) {
    GpuLog('D', "hwq: system context submit fence %llu: %u/%u paging record(s) executed on the CPU, %u rejected, %u left the "
           "TLB stale (submissions with a stale TLB so far: %ld; run #%ld)", FenceId, Done, N, Rejected, Stale,
           InterlockedCompareExchange(&StaleSeen, 0, 0), Run);
  }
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
    if (GpuLogSampled(Nth, 32)) {
      // 按提交频率出现，前 32 次 I，之后每 1024 次一行 D（与暂存那一行共用 RkgHwqSysSubmits），见 rk3588gpu.h 的 GpuLogSampled
      GpuLog(Nth <= 32 ? 'I' : 'D', "hwq: submit to system context hw queue %p: progress fence %llu dma %llx+%u flags 0x%x; "
             "paging table executed inline on the CPU (system submit #%ld)", W, A->HwQueueProgressFenceId,
             A->DmaBufferVirtualAddress, A->DmaBufferSize, A->Flags.Value, Nth);
    }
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
    if (GpuLogSampled(Nth, 32)) {
      // 按提交频率出现，前 32 次 I，之后每 1024 次一行 D（与内联那一行共用 RkgHwqSysSubmits），见 rk3588gpu.h 的 GpuLogSampled
      GpuLog(Nth <= 32 ? 'I' : 'D', "hwq: submit to system context hw queue %p: progress fence %llu dma %llx+%u flags 0x%x; "
             "command table copied (%u bytes), %ld staged (system submit #%ld)", W, A->HwQueueProgressFenceId,
             A->DmaBufferVirtualAddress, A->DmaBufferSize, A->Flags.Value, Bytes, Depth, Nth);
    }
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
    // 调度线程每轮一次，按提交频率出现：首次与每 1024 次一行，行尾 round #n 是累计轮数，见 rk3588gpu.h 的 GpuLogSampled
    LONG n = InterlockedIncrement(&RkgHwqSysRounds);

    if (GpuLogSampled(n, 1)) {
      GpuLog('D', "hwq: executed no-group context submissions on %u queue(s) (round #%ld)", Total, n);
    }
  }
}

// 无组队列上还有没执行的提交（Staged > 0）。调度线程判"这一轮不执行"时用它决定要不要写原因行：引擎停止、
// LOST、硬件不可用期间主循环照样会走到那个判定，没有提交可执行时写一行会误导排障。
BOOLEAN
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

VOID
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
  RkgLockAssertHeld(&Eng->SchedLock);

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

// ---- GDI 呈现记录的执行端（原在 ddi.c；空上下文的 RkgSubmitNull 与本文件的 GDI 队列共用） ----
C_ASSERT(RKG_HWQ_GDI_REC_MAGIC == RKG_DISP_BLT_MAGIC);
C_ASSERT(RKG_HWQ_GDI_REC_BYTES == sizeof(RKG_DISP_BLT_REC));

// GDI 呈现记录与写栅栏记录的执行端（原型处有说明）。GDI 空上下文在硬件调度下挂硬件队列，没有硬件调度时走 RkgSubmitNull，
// 两条路都调这里。调用方持 PagingLock：同一上下文的呈现按序执行，不会盖掉更早的目的写入。执行后清 magic：私有数据会被
// 下一次提交复用，执行过就不能再放一次。判定的纯函数部分在 hwq_calc.c 的 RkgHwqGdiRecordPlan。
// 读写私有数据套 __try：SubmitCommandToHwQueue 的私有数据是不是内核副本，头文件与文档都没有写明
// [SDK: shared/d3dkmddi.h 的 DXGKARG_SUBMITCOMMANDTOHWQUEUE.DmaBufferPrivateDataSize]，不能确定是否为内核副本。
static ULONG RkgHwqExecGdiFences(PGPU_DEVICE Dev, const VOID *Src, PCSTR SrcKind, PVOID PrivData, ULONG PrivBytes, ULONG Off,
                                  ULONG Fence);

// 没有登记的 'DBLT' 记录：第一次写全对象、字段与取值，之后只计数，每 64 次重报一行（规则同 hwq.c 的 RkgHwqRejectGate）。
static LONG RkgHwqRejGdiForge;
// 记录不完整（头是 'DBLT' 但放不下或 Size 不对）的限频计数：前 16 次逐条，之后每 256 次一条（行里的 #N = 累计次数）。
// 原在 ddi.c 的观测闸门 RkgObs 里独占一个槽，判据照抄。
static volatile LONG RkgHwqGdiRecSkipObs;

static BOOLEAN
RkgHwqRejGdiForgeGate (VOID)
{
  LONG     N = InterlockedIncrement(&RkgHwqRejGdiForge);
  uint32_t Action = RkgHwqRejectAction((uint32_t)N);

  if (Action == RKG_HWQ_REJECT_PERIODIC) {
    GpuLog('W', "gdi submit: same rejection, total %ld: 'DBLT' record not registered by DxgkDdiPresent", N);
  }
  return (Action == RKG_HWQ_REJECT_FIRST) ? TRUE : FALSE;
}

_Use_decl_annotations_
ULONG
RkgHwqExecGdiRecord (PGPU_DEVICE Dev, const VOID *Src, PCSTR SrcKind, PVOID PrivData, ULONG PrivBytes, ULONG Fence,
                     uint32_t *PlanOut)
{
  PRKG_DISP_BLT_REC Rec;
  RKG_DISP_BLT_REC  Local;
  uint32_t          Magic = 0;
  uint32_t          Size = 0;
  uint32_t          Plan;
  NTSTATUS          St;
  LONG              Nth;

  if (PlanOut != NULL) {
    *PlanOut = RKG_HWQ_GDI_NOP;
  }
  if (PrivData != NULL && PrivBytes >= sizeof(ULONG)) {
    __try {
      RtlCopyMemory(&Magic, PrivData, sizeof(Magic));
      if (PrivBytes >= (ULONG)sizeof(*Rec)) {
        RtlCopyMemory(&Size, (PUCHAR)PrivData + FIELD_OFFSET(RKG_DISP_BLT_REC, Size), sizeof(Size));
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Magic = 0;                                     // 读不到的私有数据按无操作处理：它没有可执行的记录
    }
  }
  Plan = RkgHwqGdiRecordPlan(PrivBytes, Magic, Size, (uint32_t)sizeof(*Rec));
  if (PlanOut != NULL) {
    *PlanOut = Plan;
  }
  if (Plan == RKG_HWQ_GDI_SKIP_SHORT || Plan == RKG_HWQ_GDI_SKIP_SIZE) {
    Nth = InterlockedIncrement(&RkgHwqGdiRecSkipObs);
    if (Nth <= 16 || (Nth % 256) == 0) {
      GpuLog('W', "gdi submit #%ld fence %u: private data head is 'DBLT' but %s (field PrivBytes %u, field Size %u, record "
             "%u bytes); blt/fill record not executed", Nth, Fence, RkgHwqGdiPlanName(Plan), PrivBytes, Size,
             (ULONG)sizeof(*Rec));
    }
    return 0;                                        // 记录不完整：后面放了什么也认不出来
  }
  if (Plan == RKG_HWQ_GDI_NOP) {
    (VOID)RkgHwqExecGdiFences(Dev, Src, SrcKind, PrivData, PrivBytes, 0u, Fence);
    return 0;
  }
  /* 记录先整条拷进栈上，只认与 DxgkDdiPresent 登记的某一条逐字节相同的拷贝，执行的也是这份拷贝：记录里有内核对象
     指针与 GPU VA，执行端按它们映射物理页再写，不能执行驱动没有写过的记录，也不能在核对之后再读私有数据。 */
  Rec = (PRKG_DISP_BLT_REC)PrivData;
  St = STATUS_SUCCESS;
  __try {
    RtlCopyMemory(&Local, Rec, sizeof(Local));
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    St = GetExceptionCode();                         // 读不到：按执行失败处理
  }
  if (NT_SUCCESS(St) && !RkgHwqGdiRecClaim(Dev, &Local)) {
    St = STATUS_INVALID_PARAMETER;
    if (RkgHwqRejGdiForgeGate()) {
      GpuLog('W', "gdi submit from %s %p fence %u: the 'DBLT' record was not written by DxgkDdiPresent or was changed "
             "afterwards (field Kind %u OpCount %u SrcVa %llx DstVa %llx DstPa %llx hKmdProcess %llx, %ux%u pitch %u) -> "
             "blt/fill record not executed", SrcKind, Src, Fence, Local.Kind, Local.OpCount, Local.SrcVa, Local.DstVa,
             Local.DstPa, Local.hKmdProcess, Local.DstWidth, Local.DstHeight, Local.DstPitch);
    }
  }
  if (NT_SUCCESS(St)) {
    __try {
      St = Dev->CoreHooks->DispBltExec(Dev, Fence, &Local);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      St = GetExceptionCode();                       // 套 __try：执行中的异常按执行失败处理
    }
  }
  __try {
    Rec->Magic = 0;                                  // 执行过或被拒：都不能让同一条私有数据再来一次
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    /* 私有数据只读：清不了；登记已放掉，同一条记录再来时按未登记拒绝。 */
  }
  (VOID)RkgHwqExecGdiFences(Dev, Src, SrcKind, PrivData, PrivBytes, (ULONG)sizeof(*Rec), Fence);   // blt 失败也按原样写：栅栏不推进就是 TDR
  if (!NT_SUCCESS(St)) {
    /* 执行失败不改提交结果（DMA 已提交，返回失败会让 VidSch 卡住）。 */
    if (Dev->Disp != NULL) {
      InterlockedIncrement(&Dev->Disp->Present.PresentReject);
    }
    GpuLog('W', "gdi submit fence %u: blt/fill execution failed 0x%08x (present counted as rejected)", Fence, St);
    return 0;
  }
  return 1;
}

// 从 Off 起执行 SignalMonitoredFence 写下的写栅栏记录（RKG_PAGING_REC 头 + 载荷，Op = RKG_POP_SIGNAL_MONITORED_FENCE），
// 交分页包同一个写栅栏执行端 RkgHwqFenceRecExecute：载荷只用来查 SignalMonitoredFence 的登记表，写的地址与值取登记的
// 那一份。记录先拷进栈上的缓冲再执行：私有数据可能随时失效。执行后把 Op 清成 NOP，私有数据复用时不再执行一次。
// 遇到别的内容就停。返回执行的条数（查表拒绝的不算）。PASSIVE，调用方持 PagingLock。
static ULONG
RkgHwqExecGdiFences (PGPU_DEVICE Dev, const VOID *Src, PCSTR SrcKind, PVOID PrivData, ULONG PrivBytes, ULONG Off, ULONG Fence)
{
  union {
    RKG_PAGING_REC Rec;
    UCHAR          Bytes[RKG_HWQ_FENCE_HDR_BYTES + RKG_HWQ_FENCE_REC_BYTES];
  } Buf;
  ULONG    N = 0;
  NTSTATUS St;

  RtlZeroMemory(&Buf, sizeof(Buf));
  while (PrivData != NULL && Off <= PrivBytes && PrivBytes - Off >= (ULONG)sizeof(Buf)) {
    PUCHAR At = (PUCHAR)PrivData + Off;
    ULONG  RecBytes;
    BOOLEAN Ok = FALSE;

    __try {
      RtlCopyMemory(&Buf, At, sizeof(Buf));
      Ok = TRUE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Ok = FALSE;
    }
    if (!Ok || Buf.Rec.Op != RKG_POP_SIGNAL_MONITORED_FENCE || Buf.Rec.DataBytes != RKG_HWQ_FENCE_REC_BYTES) {
      break;
    }
    RecBytes = RKG_PAGING_REC_BYTES(&Buf.Rec);
    St = RkgHwqFenceRecExecute(Dev, SrcKind, Src, Fence, Buf.Rec.Pte, Buf.Rec.DataBytes);
    __try {
      ((RKG_PAGING_REC *)At)->Op = RKG_POP_NOP;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      /* 只读私有数据清不了：同一条记录再来时登记表按重放处理，不再写。 */
    }
    if (NT_SUCCESS(St)) {
      N++;
    }
    Off += RecBytes;
  }
  if (N != 0) {
    GpuLog('D', "gdi submit fence %u: %lu signal_monitored_fence record(s) executed after the blt/fill record", Fence, N);
  }
  return N;
}
