// vid_reset.c：视频引擎的清队列、超时与复位、页错误的上报与读回诊断（VID-ENG-RST、VID-MMU-PF）——从 vdec.c 拆出。
//   清队列：下电链、上电与进程销毁的清队列（vidJobPurgeSel、RkgVidJobPurge、RkgVidJobPurgeOne），清完 VidJobBusy 归 0。
//   超时与复位：每个作业启动时布置一次软件预算的计时（vidRstArm），定时器的 DPC 只判定与排队，复位本体在系统工作项里跑
//   （vidRstWorkRoutine → vidRecoverRun，按 RkgVidRstActionsEng 的清单执行，按引擎不同的部分读 video_eng.h 的引擎描述）；
//   整卡复位的视频两段（RkgVidTdrReset、RkgVidTdrRestart）、慢复位（RkgVidSlowReset）、经系统的单引擎复位
//   （RkgVidRecoverEngine）与下电时停复位（RkgVidEngPowerDownStop）也在这里。
//   页错误时复位工作项在 PASSIVE 写一行读回诊断（vidPfWalk；AV1 的 VSI 是 vidPfWalkVsi）：vdec0 是两组 DTE_ADDR 的读回、
//   影子目录项与页表项、GPU 页表的叶描述符；AV1 是 0x38C 的读回、影子 PTA 项、目录项、页表项与 GPU 页表的叶描述符。
//   判定是哪一层不一致。上报经 vidPfReport。
//   依据见 docs\video\engine\engine-reset\{design,reference}.md 与 docs\video\iommu\page-faults\{design,reference}.md。
// 文档：VID-ENG-RST、VID-MMU-PF、VID-MMU-VSI、VID-PLAT-RST
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "render.h"     // RKG_POOL_TAG、RkgVmWalkGpuVa 与 RKG_GPU_WALK*（读回诊断的 GPU 页表走表）
#include "wddmif.h"     // RkgReportPageFaulted、RKG_PF_REPORT：页错误上报
#include "etw.h"        // RkgEtwVidMmuFaultFill / RkgEtwVideoMmuFault、RkgEtwVidEngineResetFill / RkgEtwVideoEngineReset
#include "vid_priv.h"   // vdec 一族之间的原型与私有宏；经它带入 video_eng.h

// 复位的工作项例程、定时器 DPC 与复位体在下面定义，前面的清队列与 RkgVidRstInit 用到它们，因此先声明（跨文件用的
//   vidRstArm、vidRstDisarm、vidRstPrepare、vidRstRequest、vidPfReport 的原型在 vid_priv.h）
static IO_WORKITEM_ROUTINE_EX vidRstWorkRoutine;
_Function_class_(KDEFERRED_ROUTINE)
static VOID    vidRstDpc (PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2);
static VOID    vidRstEnsure (PGPU_DEVICE Dev, uint32_t EngIx);
static NTSTATUS vidRecoverGated (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why, PULONG LastAborted);
static ULONG   vidJobPurgeRun (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 VmSeq, BOOLEAN All, BOOLEAN ClearBlocked,
                               PCSTR Why, PBOOLEAN DroppedBusy);
static UINT    vidJobTimeoutFail (PGPU_DEVICE Dev, uint32_t EngIx);

// 清队列等"正在写寄存器的那一次启动"写完：前 RKG_VID_PURGE_SPIN_ROUNDS 轮每轮忙等 RKG_VID_PURGE_WAIT_US（合计约
//   50 ms），之后每轮睡 1 ms，直到写完为止。不写寄存器日志的启动在数十微秒内写完，最坏是切换页目录的轮询超时（两组
//   合计 180 ms）；等过 50 ms 时写一行 W，写完时再写一行
#define RKG_VID_PURGE_SPIN_ROUNDS  500ul
#define RKG_VID_PURGE_WAIT_US      100ul
// 页错误读回诊断行的限次：前这么多次写整行，之后只计数（与 video_eng.h 的 RKG_VID_SW_LOG_FIRST 同一写法）
#define RKG_VID_PFW_LOG_FIRST  16

// 清队列：下电链（VmSeq 为 0、All 为真）、上电（同上，清掉上一次下电之后才进来的作业）、进程销毁（只清该进程的作业：
//   作业按提交进程 VM 的 RKG_VM.Seq 认归属，不按进程号——虚拟机的全部进程共用 vmmem 的进程号）
//   与复位路径四处调用，调用者都是 PASSIVE。
//   三件事按这个次序：
//   1 判"正在写寄存器的那一次启动"与本次清理的关系（video_calc.h 的 RkgVidPurgeStartPlan）。启动在锁外读它自己那个
//     作业里的写表副本，那个作业在本次范围里时（整队清，或属于被销毁的进程）不等就释放是释放后使用，因此等它写完
//     （VidJobStartRef 归 0）：先忙等约 50 ms，之后每轮睡 1 ms，直到写完，不设上限——一次启动的时长有上限，固定的短
//     上限只会在启动偏慢时误判。它属于别的进程时不等：它的作业留在队列里、不会被释放，它写进 DTE_ADDR 的也不是
//     被销毁的进程的目录；此时不动"在执行"与"等复位"，也不撤销它的超时计时。
//   2 只清该清的那些作业："在执行"（VidJobBusy）与队首有关——只有原始队首属于本次范围时才清它、才置"等复位"，
//     否则别的进程的作业还在执行，清它的标志会让下一个正在执行的作业再启动一遍。清出的作业里只有
//     "从队首起连续的那一段"补报完成：中间隔着别的进程的作业时补报会越过在飞的栅栏号，让它的真实完成被
//     单调性检查丢掉。
//   3 清掉的若是正在执行的队首，登记它的影子页表的扣留（vmmu.c 的 RkgVidShadHoldPut，记下引擎、本引擎访存用的影子
//     格式、归属键、进程号与栅栏号）：单元可能还在按 DTE_ADDR（AV1 是 PTA）访存，那一份不能还回表页缓存，等该引擎
//     复位成功或下电关闭分页之后还。五个视频引擎一样登记，扣留项不设上限。登记在摘下队首的同一段 VidJobLock 里做（扣留项
//     在取锁之前分配）：放锁之后才登记的话，并发的 DestroyProcess 会在这一段里清完本进程的队列、交还影子，找不到
//     扣留项就把单元仍在访存的那一份还掉。
//   本函数从不还扣住的影子页表：还页要等单元停下（复位成功，或下电关闭分页之后），由复位体的 SHAD 步与下电链做。
//   All 为真时（下电、复位）ClearBlocked 为真时清"等复位"（下电与整卡复位用；视频复位的路径必须传假——等复位只能在
//   故障作业上报并出队、并且单元复位成功之后才清，否则 vidJobPump 会把已经执行过的作业按 DTE_ADDR 再启动一遍）。队列
//   下一次上电沿用同一份，不需要重新初始化（VidJobReady 不动）。已经收下的抢占请求在这里应答一次，不因为清队列而丢掉。
//   返回值：清掉的作业数。最后一个被清掉的作业的栅栏号写进本引擎的 VidAbortLast（单引擎复位的 LastAbortedFenceId，
//   每个引擎一份）。DroppedBusy（可为 NULL）填"清掉了一个已经启动、还没报完成的队首"：下电链据此决定关闭分页之前要不要
//   先复位单元（单元可能还在执行它）。
//   HeadOnly 为真（只有复位体第 1 步传，All 同时为真）：范围按 video_calc.h 的 RkgVidRstPurgeJob 判，只清正在执行或
//   带"已判故障"的队首，排在后面的作业按原顺序留在队列里，复位成功之后由第 6 步推队列启动。等"正在写寄存器的那一次
//   启动"仍按整队清的规则（正在启动的一定是队首，它在范围里）；判定、摘作业、登记扣留、撤销计时与清"在执行"仍在
//   同一段 VidJobLock 里。被应答的抢占撤回区间里的作业不论在不在范围里都按撤回处理（不报完成、摘出上报表、释放）。
static ULONG
vidJobPurgeSel (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 VmSeq, BOOLEAN All, BOOLEAN HeadOnly, BOOLEAN ClearBlocked,
                PCSTR Why, PBOOLEAN DroppedBusy)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  LIST_ENTRY   Done;
  LIST_ENTRY   Keep;
  LIST_ENTRY   Withdrawn;
  RKG_VID_JOB *J;
  RKG_VID_JOB *Head;
  KIRQL        Irql;
  KIRQL        Irql2 = 0;
  RKG_VID_MC_NODE *McNode;
  BOOLEAN      McLocked;
  ULONG        Count = 0ul;
  ULONG        WithdrawnCount = 0ul;
  ULONG        Report = 0ul;
  ULONG        KeepCount;
  ULONG        Round;
  ULONG        StartPid = 0ul;
  ULONG64      StartSeq = 0ull;
  ULONG64      WaitT0 = 0ull;
  UINT         First = 0u;
  UINT         Last = 0u;
  UINT         HeldFence = 0u;
  ULONG        HeldPid = 0ul;
  ULONG64      HeldSeq = 0ull;
  uint32_t     StartPlan;
  BOOLEAN      WasBusy;
  BOOLEAN      DropRunning;
  BOOLEAN      HeadInScope;
  BOOLEAN      SeenKeep;
  BOOLEAN      Slow = FALSE;
  BOOLEAN      Held = FALSE;
  PVOID        HoldRec;
  LONG         HoldN = 0;
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  if (DroppedBusy != NULL) {
    *DroppedBusy = FALSE;
  }

  if (E->VidJobReady == 0) {
    return 0ul;                                    /* 队列从来没建过：没有作业 */
  }
  /* 扣留项先分配：登记要在 VidJobLock 之内做（见第 3 件事）。没用上时在放锁之后释放 */
  HoldRec = RkgVidShadHoldAlloc();
  InitializeListHead(&Done);
  InitializeListHead(&Keep);
  InitializeListHead(&Withdrawn);
  /* 判定必须在持锁时做：vidJobPump 在锁内写进程号、把计数加一，放锁之后才写寄存器。因此每一次尝试都是
     "取锁 → 判定不必等，锁在手，此刻不会有人开始新的启动 → 直接在锁内摘作业"，不是先等再取锁（先等再取锁
     之间另一 CPU 的 DPC 可以开始一次启动，摘下来的作业就被那次启动读着释放）。等待用与 GpuPollReg 相同的两段：
     先每轮忙等 100 µs，约 50 ms 之后改为每轮睡 1 ms（调用者都在 PASSIVE；高于 APC_LEVEL 时仍忙等） */
  for (Round = 0ul; ; Round++) {
    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    StartPid = (ULONG)InterlockedCompareExchange(&E->VidJobStartPid, 0, 0);
    StartSeq = (ULONG64)InterlockedCompareExchange64(&E->VidJobStartVmSeq, 0, 0);
    StartPlan = RkgVidPurgeStartPlan((uint32_t)InterlockedCompareExchange(&E->VidJobStartRef, 0, 0),
                                     (All != FALSE) ? 1u : 0u, (uint64_t)StartSeq, (uint64_t)VmSeq);
    if (StartPlan != RKG_VID_PURGE_WAIT) {
      break;                                       /* 锁在手 */
    }
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    if (Round == 0ul) {
      WaitT0 = GpuNowUs();
    }
    if (Round == RKG_VID_PURGE_SPIN_ROUNDS) {
      Slow = TRUE;
      InterlockedIncrement(&E->VidPurgeSlow);
      GpuLog('W', "vdec: %s: a job start of pid %p is still writing registers after %llu us: waiting until it ends "
             "(a job start is bounded by the page directory switch timeouts, 180 ms in the worst case)", Why,
             (PVOID)(ULONG_PTR)StartPid, GpuNowUs() - WaitT0);
    }
    if ((Round < RKG_VID_PURGE_SPIN_ROUNDS) || (KeGetCurrentIrql() > APC_LEVEL)) {
      KeStallExecutionProcessor(RKG_VID_PURGE_WAIT_US);
    } else {
      GpuSleepMs(1);
    }
  }
  Head = IsListEmpty(&E->VidJobs) ? NULL : CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
  WasBusy = (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) ? TRUE : FALSE;
  if (HeadOnly != FALSE) {
    HeadInScope = ((Head != NULL) &&
                   (RkgVidRstPurgeJob(1u, 1u, (WasBusy != FALSE) ? 1u : 0u,
                                      ((Head->Flags & RKG_VID_JOB_F_FAULT) != 0u) ? 1u : 0u) != 0u)) ? TRUE : FALSE;
  } else {
    HeadInScope = ((Head != NULL) && (RkgVidJobInPurge((All != FALSE) ? 1u : 0u, Head->VmSeq, VmSeq) != 0u)) ? TRUE
                                                                                                             : FALSE;
  }
  if ((All != FALSE) || HeadInScope) {
    /* 被清掉的是队首（或整个队列）：它的超时不再有意义。只清别的进程排在后面的作业时不撤销——队首那个作业还在执行，
       撤销会让它失去软件预算的超时。撤销在锁内做：放锁之后另一 CPU 可能启动下一个作业并布置它自己的计时。
       每个引擎一份计时器，这里只撤销本引擎的那一个（HeadOnly 而队首留下时，队首没有启动过，没有在走的计时） */
    vidRstDisarm(Dev, EngIx);
  }
  /* 应答抢占撤回的区间：上报表锁内读——应答的写入与清队列的判定在同一把锁里互斥（进程销毁的清队列可能与完成
     路径的应答并发，判定不能只靠无锁快照）。还没有应答过（区间空值）不取锁：单引擎节点与多数时刻都走这一条
     快速路径。锁的次序：引擎的 VidJobLock → 节点的上报表锁 */
  McNode = &Dev->Vid->McNode[vidJobNodeOf(Dev, EngIx)];
  McLocked = FALSE;
  if ((uint32_t)InterlockedCompareExchange(&McNode->PreemptFirst, 0, 0) != RKG_VID_MC_PREEMPT_NONE) {
    KeAcquireSpinLock(&McNode->Lock, &Irql2);
    McLocked = TRUE;
  }
  SeenKeep = FALSE;
  while (!IsListEmpty(&E->VidJobs)) {
    uint32_t InScope;

    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    if (HeadOnly != FALSE) {
      InScope = (J == Head) ? ((HeadInScope != FALSE) ? 1u : 0u) : RkgVidRstPurgeJob(1u, 0u, 0u, 0u);
    } else {
      InScope = RkgVidJobInPurge((All != FALSE) ? 1u : 0u, J->VmSeq, VmSeq);
    }
    RemoveEntryList(&J->Link);
    if (((InScope != 0u) || (HeadOnly != FALSE)) && (J->McReg != 0u) && McLocked &&
        (RkgVidMcPreemptFence(J->FenceId, (uint32_t)McNode->PreemptFirst, (uint32_t)McNode->PreemptLast) != 0u)) {
      /* 已被应答的抢占撤回：不报完成（系统一侧没有它的待处理记录），不占补报名额，摘出上报表、释放 */
      InsertTailList(&Withdrawn, &J->Link);
      WithdrawnCount++;
      Last = J->FenceId;
      if (Count == 0ul) {
        First = J->FenceId;
      }
      Count++;
      continue;
    }
    if (InScope != 0u) {
      InsertTailList(&Done, &J->Link);
      if (Count == 0ul) {
        First = J->FenceId;
      }
      Last = J->FenceId;
      Count++;
      if (RkgVidPurgeReports(InScope, (SeenKeep != FALSE) ? 1u : 0u) != 0u) {
        Report++;                                  /* 从队首起连续的那一段才补报 */
      }
    } else {
      InsertTailList(&Keep, &J->Link);
      SeenKeep = TRUE;
    }
  }
  if (McLocked != FALSE) {
    KeReleaseSpinLock(&McNode->Lock, Irql2);
  }
  KeepCount = 0ul;
  while (!IsListEmpty(&Keep)) {                    /* 留下的按原顺序放回，队首还是队首 */
    J = CONTAINING_RECORD(Keep.Flink, RKG_VID_JOB, Link);
    RemoveEntryList(&J->Link);
    InsertTailList(&E->VidJobs, &J->Link);
    KeepCount++;
  }
  InterlockedExchange(&E->VidQueueDepth, (LONG)KeepCount);
  if ((All != FALSE) || HeadInScope) {
    InterlockedExchange(&E->VidJobBusy, 0);        /* 队首被清掉了：下一个作业才有资格启动 */
  }
  /* 清掉的是已经启动、还没报完成的队首时，必须扣住它的影子页表：单元可能还在按 DTE_ADDR（AV1 是 PTA）访存。
     三条路都会到这里——进程销毁（All 为假）、复位、下电。下电链清队列时"在运行"标志可能已经清了，但单元还带电、
     作业可能还在执行（标志只挡 ISR 与新的启动），因此不看标志：下电链据 DroppedBusy 先复位单元、关闭分页，之后才还。
     同时置"等复位"：此刻放开队列会让下一个作业启动到一张可能正在被改写的影子页表上。
     扣留在本段临界区里登记（分配在取锁之前，日志在放锁之后） */
  DropRunning = ((HeadInScope != FALSE) && (WasBusy != FALSE)) ? TRUE : FALSE;
  if (DroppedBusy != NULL) {
    *DroppedBusy = DropRunning;
  }
  if (DropRunning != FALSE) {
    /* "等复位"的两个值：下电与整卡复位的整队清（All 非 0）置 2——单元随后被复位或断电，重新上电之后可以安全放开；
       进程销毁（All 为假）置 1——单元没有被复位，必须等这次清队列排的那一次复位成功才放开。RkgVidJobStartCheck
       按非 0 判，两个值同等挡启动 */
    InterlockedExchange(&E->VidJobBlocked, (All != FALSE) ? 2 : 1);
    HeldFence = Head->FenceId;
    HeldPid = Head->Pid;
    HeldSeq = Head->VmSeq;
    Held = TRUE;
    if (HoldRec != NULL) {
      HoldN = RkgVidShadHoldPut(Dev, HoldRec, (ULONG)EngIx, (D != NULL) ? (ULONG)D->ShadFmt : (ULONG)RKG_VID_HELD_FMT_V2,
                                HeldSeq, HeldPid, HeldFence);
      HoldRec = NULL;                              /* 已挂上扣留链：归链所有 */
    }
  }
  if ((All != FALSE) && (ClearBlocked != FALSE) && (DropRunning == FALSE)) {
    InterlockedExchange(&E->VidJobBlocked, 0);
  }
  /* 要补报的作业记进出队待报计数：补报一个一个地走 vidJobFinish，全部报完之前不应答抢占（中途应答会让后面的补报
     落在系统已经撤回的栅栏号上） */
  InterlockedAdd(&E->VidReportHold, (LONG)Report);
  KeReleaseSpinLock(&E->VidJobLock, Irql);

  if (Held != FALSE) {
    if (HoldN != 0) {
      GpuLog('W', "vdec: %s: the shadow page table of pid %p is held on engine %u (node %u, fence %u): the unit may still "
             "read it; it is returned after this engine is reset or powered off (%ld held now, n=%ld)", Why,
             (PVOID)(ULONG_PTR)HeldPid, EngIx, (UINT)vidJobNodeOf(Dev, EngIx), HeldFence, HoldN,
             InterlockedCompareExchange(&Dev->Vid->VidShadHoldCount, 0, 0));
    } else {
      GpuLog('E', "vdec: %s: the shadow page table of pid %p on engine %u (fence %u) cannot be held: no memory for the "
             "hold record (n=%ld); a process destroy before the engine reset returns it while the unit may still read "
             "it", Why, (PVOID)(ULONG_PTR)HeldPid, EngIx, HeldFence, InterlockedIncrement(&Dev->Vid->VidShadHoldFail));
    }
  } else if ((All != FALSE) && RkgVidShadHeldOn(Dev, (ULONG)EngIx)) {
    /* 单元可能还在按扣住的那一份访存：等复位成功之后由复位体的 SHAD 步还，或者等关闭分页之后下电链还 */
    GpuLog('W', "vdec: %s: the shadow page tables held on engine %u stay held: the unit may still be under them (they "
           "are returned after the reset succeeds, or after the paging groups are closed)", Why, EngIx);
  }
  RkgVidShadHoldFree(HoldRec);                     /* 没用上的那一项（NULL 时什么都不做） */
  if ((DropRunning != FALSE) && (All == FALSE)) {
    /* 进程销毁清掉了正在执行的队首："等复位"已经置起，单元可能还在按那张影子目录访存。排一次本引擎的复位：复位之后
       才放开队列，否则节点停到系统的 TDR。扣留已在上面登记，复位成功后由复位路径归还。复位与下电两条路（All 为真）
       自己负责后续，不在这里排 */
    vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_PURGE);
  }

  if (Slow != FALSE) {
    GpuLog('W', "vdec: %s: the job start of pid %p ended after %llu us of waiting; the queue is purged now", Why,
           (PVOID)(ULONG_PTR)StartPid, GpuNowUs() - WaitT0);
  }
  if (StartPlan == RKG_VID_PURGE_OTHER) {
    /* 这一行只在进程销毁与别的进程的作业启动同时发生时出现，开发板上靠它确认走到了这一支 */
    GpuLog('D', "vdec: %s (vm seq %llu): a job start of pid %p (vm seq %llu) is writing registers; it belongs to another "
           "process, so it is not waited for and the queue is not marked for a reset (n=%ld)", Why, VmSeq,
           (PVOID)(ULONG_PTR)StartPid, StartSeq, InterlockedIncrement(&E->VidPurgeOther));
  }
  if (Count != 0ul) {
    InterlockedExchange(&E->VidAbortLast, (LONG)Last);   /* 复位路径：本引擎最后一个被中止的作业的栅栏号 */
  }
  if (Count == 0ul) {
    vidJobAnswerPreempt(Dev, EngIx);               /* 没有作业也把等着的抢占请求应答掉 */
    return 0ul;
  }
  InterlockedExchangeAdd(&E->VidJobPurged, (LONG)Count);
  GpuLog('W', "vdec: %s: %u job(s) dropped from the queue (first fence %u, last fence %u); %u completion(s) reported "
         "in order%s%s", Why, Count, First, Last, Report,
         (Report < Count) ? ", the rest belong to the destroyed process and are freed without a completion" : "",
         (Held != FALSE) ? ", the shadow page directory of the running job is held until the reset" : "");
  while (!IsListEmpty(&Done)) {
    uint32_t Verdict;

    J = CONTAINING_RECORD(Done.Flink, RKG_VID_JOB, Link);
    RemoveEntryList(&J->Link);
    if ((J->Flags & RKG_VID_JOB_F_FAULT) != 0u) {
      /* 判过页错误或总线错的作业留在队首等复位，到这里才归本函数独占：补写它的写表 */
      vidJobDump(Dev, EngIx, J, RkgVidJobVerdictName(RKG_VID_JOB_FAULT));
    }
    if (Report != 0ul) {
      Report--;
      Verdict = (((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) && ((J->Flags & RKG_VID_JOB_F_REJECT) == 0u)) ?
                RKG_VID_JOB_DONE : RKG_VID_JOB_FAIL;
      /* 引擎 2：被中止的作业也写一项结果。读状态段是"复位之前的同步路径"（清理由复位工作项、ResetEngine、整卡复位
         与下电调起；后两者单元可能已经不在运行，RkgVidVencResultSnap 那时不读、环里留 ReadOk = 0） */
      vidJobFinish(Dev, EngIx, J, Verdict, NULL, ((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) ? 0u : 1u, NULL);
    } else {
      /* 不在队首那一段：不报完成（越过在飞的栅栏号会让它的真实完成被单调性检查丢掉），只释放。只有进程销毁（All 为假）
         会走到这里——整队清时被清的作业从队首起连续，全部补报。被释放的是那个已经销毁的进程的作业，系统不再等它们的
         栅栏号。两引擎节点：它们也离开节点的上报表（不会再有完成判定，留着就是悬挂项），上下文的在途数随之减一 */
      vidMcOrderDrop(Dev, EngIx, J);
      ExFreePoolWithTag(J, RKG_POOL_TAG);
    }
  }
  while (!IsListEmpty(&Withdrawn)) {
    /* 已被应答的抢占撤回的作业：不报完成（系统一侧没有它的待处理记录，报它判 0x119 子类型 1），摘出上报表、
       写一行原因、释放。锁内分拣之后到这里的间隙里又应答了抢占的项由 vidJobFinishMc 在锁内再判一次兜底 */
    J = CONTAINING_RECORD(Withdrawn.Flink, RKG_VID_JOB, Link);
    RemoveEntryList(&J->Link);
    vidMcOrderDrop(Dev, EngIx, J);
    vidMcPreemptDropLog(vidJobNodeOf(Dev, EngIx), J->FenceId,
                        (uint32_t)InterlockedCompareExchange(&McNode->PreemptFirst, 0, 0),
                        (uint32_t)InterlockedCompareExchange(&McNode->PreemptLast, 0, 0));
    ExFreePoolWithTag(J, RKG_POOL_TAG);
  }
  vidJobAnswerPreempt(Dev, EngIx);
  return Count;
}

// 清队列的常用入口：范围按 All 与 VmSeq 判（整队清，或只清一个进程的作业），说明见 vidJobPurgeSel
static ULONG
vidJobPurgeRun (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 VmSeq, BOOLEAN All, BOOLEAN ClearBlocked, PCSTR Why,
                PBOOLEAN DroppedBusy)
{
  return vidJobPurgeSel(Dev, EngIx, VmSeq, All, FALSE, ClearBlocked, Why, DroppedBusy);
}

// 队列是否已经清干净：没有在执行的作业，队首也不带"已判故障"标志。放开"等复位"之前必须成立——否则 vidJobPump 会把
//   那个已经执行过的作业按 DTE_ADDR 再启动一遍（它留在队列首、等复位把它报掉）。
BOOLEAN
vidJobQueueClear (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  RKG_VID_JOB *J;
  KIRQL        Irql;
  BOOLEAN      Clear = TRUE;

  if (E->VidJobReady == 0) {
    return TRUE;
  }
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  if (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) {
    Clear = FALSE;                                 /* 队首还在执行 */
  } else if (!IsListEmpty(&E->VidJobs)) {
    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    if ((J->Flags & RKG_VID_JOB_F_FAULT) != 0u) {
      Clear = FALSE;                               /* 已判故障的作业还在队首：等复位把它报掉 */
    }
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  return Clear;
}

// 清队列的两个出口（进程销毁与"单元不在运行"的下电）。每个引擎各清一次，各自登记本引擎的影子页表扣留（vdec0 与
//   编码核 0 的第 2 版、AV1 的 VSI）。All 为真时清"等复位"，从不还扣住的影子页表（还页在复位成功或下电关闭分页之后）。
//   进程销毁（All 为假）不清"等复位"：扣留等复位路径，"等复位"由清掉正在执行的队首那一支自己置。返回值是各引擎清掉
//   的作业数之和。单元在运行时的下电不用它，用 RkgVidEngPowerDownStop（清队列之后按需复位单元）。
ULONG
RkgVidJobPurge (PGPU_DEVICE Dev, ULONG64 VmSeq, BOOLEAN All, PCSTR Why)
{
  ULONG EngIx;
  ULONG Count = 0ul;

  for (EngIx = 0ul; EngIx < (ULONG)RKG_VID_ENGINE_COUNT; EngIx++) {
    Count += vidJobPurgeRun(Dev, (uint32_t)EngIx, VmSeq, All, All, Why, NULL);
  }
  return Count;
}

// 只清一个引擎的整队（编码已失效时的下电链用：单元的状态不能信，不复位）：与 RkgVidJobPurge 的 All 分支同一做法，
//   但只动指定的引擎，不还扣住的影子页表，清"等复位"。清队列等"正在写寄存器的那一次启动"归 0，被中止的作业按失败
//   上报完成。PASSIVE。
ULONG
RkgVidJobPurgeOne (PGPU_DEVICE Dev, ULONG EngIx, PCSTR Why)
{
  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return 0ul;
  }
  return vidJobPurgeRun(Dev, (uint32_t)EngIx, 0ul, TRUE, TRUE, Why, NULL);
}

// ---- 超时、复位与页错误（VID-ENG-RST、VID-MMU-PF） ---------------------------------------------------------------------
// 按 docs\video\engine\engine-reset\{design,reference}.md 与 docs\video\iommu\page-faults\{design,reference}.md：
//   每个引擎的每个作业启动时起一次软件预算（RKG_VID_JOB_TIMEOUT_US，1.2 s，严格早于 TDR 的 2 s）的计时，完成、失败或
//   被清出队列时撤销；到期后只复位发出超时的那个引擎，另一个引擎的作业与计时器不受影响，3D 节点的作业、组、状态与
//   排队也不受影响。复位本体（要 CtlLock，要 PASSIVE）在系统工作项里跑，定时器的 DPC 只判定与排队。
//   复位动作的次序由纯函数 RkgVidRstActionsEng 给出，五个视频引擎是同一张六步的清单（清队列、单元复位、补写屏蔽、还影子
//   页表、清"等复位"、推队列），由一份复位体 vidRecoverRun 执行；按引擎不同的单元复位、屏蔽补写与日志行首在引擎描述
//   里。每一笔寄存器写仍来自 video_calc.h、video_av1_hw.c 与 video_venc_hw.c 的步骤表。

// 布置这一次作业的超时：从启动位写完之后起算的软件预算。核对的依据 VidRstT0 与定时器一起布置（DPC 用它与队首的 T0 比）。
//   定时器对象不可用时（视频从没上过电）什么都不做：那时也不会有作业在跑。每个引擎一套，布置的是 Eng[EngIx] 的那一个。
VOID
vidRstArm (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 T0)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  LARGE_INTEGER Due;

  if (E->VidRstInit == 0) {
    return;
  }
  E->VidRstT0 = T0;
  /* KeSetTimer 的相对时间是 100 ns 单位：1.2 秒 = 1200000 µs × 10 = 12000000（与看门狗 12 s 的 -10000LL * Ms 同一换算）。
     到点必须早于 TDR（dxgkrnl 的 TdrDelay 缺省 2 s）：TDR 先到就是整卡挂死、设备被移除（VID-D12V-QUE） */
  Due.QuadPart = -(LONGLONG)RKG_VID_JOB_TIMEOUT_100NS;
  (VOID)KeSetTimer(&E->VidRstTimer, Due, &E->VidRstDpc);
}

// 撤销：作业完成、失败、被清出队列、下电与复位开始时调用。KeCancelTimer 不保证已经排队的 DPC 不再跑一次，因此把核对
//   用的 T0 清掉——那一次 DPC 找不到同一个作业就什么都不做。只撤销本引擎的那一个计时器。
VOID
vidRstDisarm (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];

  if (E->VidRstInit == 0) {
    return;
  }
  E->VidRstT0 = 0ull;
  (VOID)KeCancelTimer(&E->VidRstTimer);
}

// 排一次复位（DXGK 的中断 DPC 里调用，DISPATCH）。三件事在 VidRstLock 内一次做完：核对"停止中"、置"已排队"、
//   IoQueueWorkItemEx。"已排队"从排队那一刻保持到例程返回——它是"例程仍在队列里或仍在执行"的标志，早清会让下电误判为
//   可以释放工作项，随后反初始化与释放就落在了一个仍在排队中的对象上。一次只排一个工作项：标志已置位时不再排，改为
//   记下"又来了一次"（VidRstAgain 与原因），由例程返回之前在同一把锁里再排一次。
//   每个引擎一把锁、一个工作项：引擎 0 复位时引擎 1 的作业照跑，排队与释放也各不相干。
VOID
vidRstRequest (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  KIRQL Irql;

  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  if (E->VidRstStopping != 0 || E->VidRstWork == NULL) {
    KeReleaseSpinLock(&E->VidRstLock, Irql);
    /* 正在下电，或工作项没有分配（原因行已经写过）：这一次复位不会有人做。"待处理"标志因此也不置——置了没有人清，
       之后每个提交都留在队列里不启动、节点停住（工作项分配失败的原因行已经写过一次，提交侧按平常的路径继续跑） */
    return;
  }
  if (E->VidRstQueued == 0) {
    /* 排得进才置：两个标志与排队在同一段临界区里，工作项一定看得到 */
    InterlockedExchange(&E->VidResetAsk, 1);       /* 推队列按它不启动（提交照常入队），引擎状态按它报不响应 */
    InterlockedExchange(&E->VidRstWhy, (LONG)Why);
    InterlockedExchange(&E->VidRstQueued, 1);
    IoQueueWorkItemEx(E->VidRstWork, vidRstWorkRoutine, DelayedWorkQueue, E);
  } else if (RkgVidRstNoteAgain(1u, (uint32_t)InterlockedCompareExchange(&E->VidResetAsk, 0, 0)) != 0u) {
    /* 工作项已在队列里或正在执行、"复位待处理"已经为 0（复位体已过第 5 步）：记下"又来了一次"，例程返回之前在同一
       把锁里再排一次（RkgVidRstRequeue）。典型是复位体第 6 步推队列启动的作业在例程清"已排队"之前就失败或遇到
       页错误：不记下的话这次复位丢失。"复位待处理"同时置 1：新失败作业之后的提交留队，推队列不启动。
       "复位待处理"仍为 1 时（排队中或第 5 步之前）请求并进当次执行、什么都不改：推队列在那时不启动作业，需要重排的
       请求不会落在这一段；重排会让第二次复位把第 6 步刚启动的正常作业当作正在执行的队首清掉 */
    InterlockedExchange(&E->VidRstAgain, 1);
    InterlockedExchange(&E->VidRstAgainWhy, (LONG)Why);
    InterlockedExchange(&E->VidResetAsk, 1);
  }
  KeReleaseSpinLock(&E->VidRstLock, Irql);
}

// 定时器到期（DISPATCH）。只判定与排队，复位本体在工作项里（要 CtlLock 与 PASSIVE）。判定只比启动时刻：先核对队首
//   还是布置定时器时那一个作业（同一个 T0），不是就什么都不做（作业已经完成，或者定时器已经撤销）；再核对确实超过了
//   软件预算（RKG_VID_JOB_TIMEOUT_US，1.2 s），不到就按剩余时间重新布置（RkgVidJobTimeoutLeftUs）。软件预算严格早于
//   TDR 的 2 s，所以这一支到点一定发生在 TDR 之前，作业按 Status = 3 收尾、只复位本引擎（下面超时那一支）。不读 0x380
//   的待处理位、不看中断：那些位由 DPC 取走并交接，这里没有可看的窗口。
//   定时器的 Context 是它所属引擎的 RKG_VID_JOB_ENG（每引擎一个 KDPC），引擎号由它相对 Eng[0] 的偏移算出。
// 定时器早到、重新布置的次数（全驱动一份，只用于限次写行）与写行的限次
static volatile LONG vidRstEarly;
#define RKG_VID_RST_EARLY_LOG_FIRST  16

_Function_class_(KDEFERRED_ROUTINE)
static VOID
vidRstDpc (PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2)
{
  RKG_VID_JOB_ENG *E = (RKG_VID_JOB_ENG *)Context;
  PGPU_DEVICE  Dev = E->VidRstDev;
  uint32_t     EngIx = (uint32_t)(E - &Dev->Vid->Eng[0]);
  RKG_VID_JOB *J;
  KIRQL        Irql;
  ULONG64      T0 = 0ull;
  ULONG64      Now;
  ULONG64      Left;
  UINT         Fence = 0u;
  ULONG        Pid = 0ul;
  BOOLEAN      Same = FALSE;

  UNREFERENCED_PARAMETER(Dpc);
  UNREFERENCED_PARAMETER(Arg1);
  UNREFERENCED_PARAMETER(Arg2);
  /* 核对在本引擎的 VidJobLock 内做：指针不出这一段，判完只用拷出来的值（作业可能在这个 DPC 之前完成并被释放） */
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  if ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) && !IsListEmpty(&E->VidJobs)) {
    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    T0 = J->T0;
    Fence = J->FenceId;
    Pid = J->Pid;
    Same = ((T0 != 0ull) && (T0 == E->VidRstT0)) ? TRUE : FALSE;
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  if (Same == FALSE) {
    return;                                        /* 不是布置定时器时那个作业：它已经完成 */
  }
  Now = GpuNowUs();
  Left = RkgVidJobTimeoutLeftUs(T0, Now);
  if (Left != 0ull) {
    /* 还不到软件预算（定时器的到期时刻按时钟粒度取整，可能早到）：按剩余时间重新布置一次。在本引擎的 VidJobLock 内
       复核布置时那个作业仍在队首（VidRstT0 未被撤销）：撤销之后再布置只会多到期一次，那一次找不到同一个作业 */
    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    if (E->VidRstT0 == T0) {
      LARGE_INTEGER Due;

      Due.QuadPart = -(LONGLONG)(Left * 10ull);    /* 微秒折成 100 ns 单位，与 RKG_VID_JOB_TIMEOUT_100NS 同一换算 */
      (VOID)KeSetTimer(&E->VidRstTimer, Due, &E->VidRstDpc);
      Same = TRUE;
    } else {
      Same = FALSE;
    }
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    if ((Same != FALSE) && (InterlockedIncrement(&vidRstEarly) <= RKG_VID_RST_EARLY_LOG_FIRST)) {
      /* 上板时用它确认这一支走得到：前 RKG_VID_RST_EARLY_LOG_FIRST 次写行，之后不写 */
      GpuLog('D', "vdec: job %u timer fired %llu us after the start bit: re-armed for the %llu us left (node %u)", Fence,
             Now - T0, Left, (ULONG)vidJobNodeOf(Dev, EngIx));
    }
    return;
  }
  InterlockedIncrement(&E->VidTimeout);
  /* 单个作业停住只收回到本引擎，不上升到整卡复位（VID-D12V-QUE）：作业走 vidJobTimeoutFail 按 Status = 3
     （RKG_VID_JOB_TIMEOUT）报完成、置"等复位"；这里排的是本引擎的复位工作项（vidRecoverGated → vidRecoverRun），
     它只软/硬复位这个单元，队列里排着的作业在复位第 6 步照常启动。这条路不调 RkgResetRequest、不置 Eng->Faulted、
     不碰 Tdr.Active——那是整卡恢复，3D 的作业会全部作废，一次解码卡帧不应把它拖进 TDR（design.md"为什么不用现有的
     复位路径"）。只有单元复位本身失败、引擎描述把单元标为失效（真硬件错误或整卡挂死）时节点才停住，那才是升级的判据。
     前提是软件预算（1.2 s）严格早于 TDR 的 2 s：预算与 TDR 同窗时系统会抢在驱动之前按整卡挂死处理 */
  GpuLog('W', "vdec: job %u timed out (pid %p, %llu us since the start bit, budget %llu us): resetting the video "
         "engine, node %u only", Fence, (PVOID)(ULONG_PTR)Pid, Now - T0, RKG_VID_JOB_TIMEOUT_US,
         (ULONG)vidJobNodeOf(Dev, EngIx));
  vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_TIMEOUT);
}

// 复位工作项（PASSIVE）。第一句在 VidRstLock 内核对"停止中"，为真就直接走到退出：不碰硬件，也不需要 CtlLock（下电链
//   持着 CtlLock 在等"已排队"归零，这里再去取它就是死等）。之后取 CtlLock 并重查三件事："停止中"、"本引擎在运行"（下电链
//   在等标志的这几十毫秒里可能已经把视频关掉，那时复位没有对象）、"整卡复位进行中"（那一条持有 HwGate 独占并自己复位
//   视频单元）。每一条返回路径都在 VidRstLock 内清"已排队"，执行期间又来了复位请求时（RkgVidRstRequeue）改为保持
//   "已排队"并再排一次。Context 是所属引擎（每引擎一个工作项）。
static VOID
vidRstWorkRoutine (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  RKG_VID_JOB_ENG *E = (RKG_VID_JOB_ENG *)Context;
  PGPU_DEVICE Dev = E->VidRstDev;
  uint32_t    EngIx = (uint32_t)(E - &Dev->Vid->Eng[0]);
  KIRQL       Irql;
  BOOLEAN     Stopping;
  uint32_t    Why;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(IoWorkItem);
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  Stopping = (E->VidRstStopping != 0) ? TRUE : FALSE;
  InterlockedExchange(&E->VidRstAgain, 0);         /* 此前到达的请求并进本次执行：本次读的 VidRstWhy 之后才取 */
  KeReleaseSpinLock(&E->VidRstLock, Irql);
  if (Stopping == FALSE) {
    RkgLockAcquire(&Dev->CtlLock);
    if ((E->VidRstStopping == 0) && vidEngRunning(Dev, EngIx) &&
        ((Dev->Eng == NULL) || (Dev->Eng->Tdr.Active == 0))) {
      Why = (uint32_t)InterlockedCompareExchange(&E->VidRstWhy, 0, 0);
      (VOID)vidRecoverGated(Dev, EngIx, Why, NULL);
    }
    RkgLockRelease(&Dev->CtlLock);
  }
  /* 执行期间又来了一次复位请求（vidRstRequest 记下的 VidRstAgain）：不在下电、工作项还在时（RkgVidRstRequeue），
     "已排队"保持 1、换上那一次的原因再排一次；否则清"已排队"。判定与重排在同一段 VidRstLock 里，与下电链的
     "锁内置停止中、锁外轮询已排队归 0"不冲突：停止中置起之后这里不再重排，下电链等到的是本次返回时清的 0；
     停止中置起之前这里重排了，下电链等的是重排的那一次（它的第一句看到停止中就早退、清"已排队"） */
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  if (RkgVidRstRequeue((uint32_t)InterlockedCompareExchange(&E->VidRstAgain, 0, 0), (E->VidRstStopping != 0) ? 1u : 0u,
                       (E->VidRstWork == NULL) ? 1u : 0u) != 0u) {
    InterlockedExchange(&E->VidRstAgain, 0);
    InterlockedExchange(&E->VidRstWhy, InterlockedCompareExchange(&E->VidRstAgainWhy, 0, 0));
    IoQueueWorkItemEx(E->VidRstWork, vidRstWorkRoutine, DelayedWorkQueue, E);
  } else {
    InterlockedExchange(&E->VidRstAgain, 0);
    InterlockedExchange(&E->VidRstQueued, 0);
  }
  KeReleaseSpinLock(&E->VidRstLock, Irql);
}

// 建立闸门（每个引擎一个）：0 = 空闲、1 = 有执行体在执行建立体。建立体包括三个对象（只在第一次建立）与每次上电的清
//   标志、清队列与工作项分配；整个建立体完成之后才发布 VidRstInit = 1，因此"看到 VidRstInit 非 0"的执行体一定可以用
//   已经初始化的对象，也一定在这一次上电的清标志与清队列之后。后到的一个等先到的做完再进入
static volatile LONG vidRstInitGate[RKG_VID_ENGINE_COUNT];

// 单元的上电链置"在运行"之后调用（PASSIVE，持 CtlLock）：为一个引擎清残留的作业与标志、建立定时器与 DPC（只在第一次
//   建立，后续上电复用）、工作项按需分配。按引擎调用：每个引擎一套定时器、DPC 与工作项，各自的上电链各调一次（vdec0
//   的链为引擎 0 与引擎 1 调——AV1 只在 vdec0 的链成功之后上电；编码核 0 的链为引擎 2 调，它与 vdec0 互不依赖）。
//   上一次下电的残留留着会让"标志已置位就不再排"使超时复位永久失效，而且每次下电都要把 50 ms 等满。工作项按需分配：
//   指针非空时直接用上一次下电保留的那一个。工作项以本驱动的驱动对象作 IoObject（RkgDriverObject）：工作项在排队
//   或正在执行时系统为这个对象保持一份引用，例程返回之前本驱动映像不会被卸载；交给 IoQueueWorkItemEx 的工作项可以绑
//   驱动对象，ACPI 的物理设备对象不行。驱动对象没有登记时不分配工作项，写一行 W。
//   发布次序：VidRstInit 在建立体的末尾才置 1。建立体先建立三个对象（只有第一次），再清标志、清队列、按需分配工作项，
//   最后才发布。因此看到 VidRstInit 非 0 的执行体（提交侧的 vidRstEnsure、复位侧的 vidRstArm/vidRstDisarm
//   与复位入口）既取得到已初始化的锁、定时器与 DPC，也一定在这一次上电的清标志与清队列之后。
VOID
RkgVidRstInit (PGPU_DEVICE Dev, ULONG EngIx)
{
  RKG_VID_JOB_ENG *E;
  KIRQL           Irql;
  PIO_WORKITEM    Work;
  PDRIVER_OBJECT  Drv;

  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid->Eng[EngIx];
  E->VidRstDev = Dev;
  /* 建立体按引擎串行：拿不到闸门时睡 1 ms 再来（PASSIVE，等待不设上限）。先到的一个做完整个建立体并在末尾发布，
     后到的一个等它发布之后再进入（那时它只复用对象、同样做这一次上电的清标志与清队列） */
  while (InterlockedCompareExchange(&vidRstInitGate[EngIx], 1, 0) != 0) {
    GpuSleepMs(1);
  }
  if (E->VidRstInit == 0) {
    /* 三个对象只建立一次，之后的上电复用它们。建立必须在任何使用之前：提交侧与复位入口看到 VidRstInit 非 0 就会
       直接用 VidRstLock 与 VidRstTimer，未初始化时用它们会出错 */
    KeInitializeSpinLock(&E->VidRstLock);
    KeInitializeTimerEx(&E->VidRstTimer, NotificationTimer);
    KeInitializeDpc(&E->VidRstDpc, vidRstDpc, E);
  }
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  InterlockedExchange(&E->VidRstQueued, 0);
  InterlockedExchange(&E->VidRstStopping, 0);
  InterlockedExchange(&E->VidRstAgain, 0);         /* 上一次下电时丢下的"又来了一次"：那次请求随下电的清队列作废 */
  KeReleaseSpinLock(&E->VidRstLock, Irql);
  InterlockedExchange(&E->VidResetAsk, 0);
  InterlockedExchange(&E->VidResetRun, 0);
  InterlockedExchange(&E->VidPfPending, 0);
  /* 上一次下电的清队列之后才进来的作业还留在队列里：那时单元已经不在运行，提交侧只把它排进队列、不启动
     （VidJobBusy 为 0、队首不带"已判故障"）。这种作业不能跨过一次上电——它记下的影子目录（ShadPa）可能已经随
     进程销毁还回表页缓存，按它启动会把单元指到别人的页上。先清掉，再判"等复位"该不该留。
     运行时电源的切换期间（节点的一次上电）不清：这些作业正是在 F1 期间到达的，要跨过这一次下电与上电；它们不带
     已回收的影子目录（进程销毁另按 VmSeq 清自己的作业） */
  if (RkgVidRtpmRstInitPurge((uint32_t)InterlockedCompareExchange(&Dev->Vid->RtpmSwitching, 0, 0)) != 0u) {
    (VOID)vidJobPurgeRun(Dev, (uint32_t)EngIx, 0ull, TRUE, TRUE,
                         "video power on (queued after the previous power-off)", NULL);
  }
  /* "等复位"上电时清一次：屏蔽写 0 失败的下电路径会把标志留下（那时单元仍算在运行，清队列按"队首仍在执行"置了它），
     没有人再清——下一次上电后每个作业都会被拒绝。队列没清干净时保留并写一行 W，等复位或下一次下电处理 */
  if (E->VidJobBlocked != 0) {
    if (vidJobQueueClear(Dev, (uint32_t)EngIx) != FALSE) {
      InterlockedExchange(&E->VidJobBlocked, 0);
      vidEngDescOf(EngIx)->Log->RstFlag(Dev, EngIx, TRUE);
    } else {
      vidEngDescOf(EngIx)->Log->RstFlag(Dev, EngIx, FALSE);
    }
  }
  E->VidRstT0 = 0ull;
  if (E->VidRstWork == NULL) {
    Drv = RkgDriverObject();
    if (Drv == NULL) {
      if (InterlockedIncrement(&E->VidRstWorkFail) == 1) {
        GpuLog('W', "vdec: engine %lu (node %u): no driver object registered by DriverEntry (RkgDriverObject() = "
               "NULL): no engine reset work item, a job timeout cannot reset that engine until the device restarts "
               "(the same reason is only counted after this)", EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
      }
    } else {
      Work = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_POOL_TAG);
      if (Work == NULL) {
        if (InterlockedIncrement(&E->VidRstWorkFail) == 1) {
          vidEngDescOf(EngIx)->Log->RstWorkFail(Dev, EngIx);
        }
      } else {
        IoInitializeWorkItem(Drv, Work);
        E->VidRstWork = Work;
      }
    }
  }
  /* 建立体（对象、清标志、清队列、工作项）到这里全部做完：发布之后，等待的一方才能看到 VidRstInit 非 0。工作项
     分配失败也照这样发布：原因行已经写过一次，下一次上电再分配，提交与复位仍然按平常的路径继续执行 */
  InterlockedExchange(&E->VidRstInit, 1);
  InterlockedExchange(&vidRstInitGate[EngIx], 0);
}

// 第二引擎的定时器、DPC 与复位工作项的兜底建立（PASSIVE，提交入口在分派之前、系统的节点复位在复位之前调用）。
//   第二引擎（vdec1、编码核 1）的那一套由各自的上电链在置"在运行"之后调 RkgVidRstInit 建立、由下电链开头的
//   RkgVidRstDone 停止，上电之后 VidRstInit 已是 1，这里直接返回。保留这一兜底：上电链没有建立时（正常路径不会
//   发生），没有这一套时它队列里的作业不会被软件预算（1.2 s）的软件超时收尾，超时与错误位之后也没有工作项
//   可排；兜底建立时写一行 I（"has no timeout timer yet"），正常运行时不应出现。
//   并发：两个提交同时到这里时用一道静态闸门串行，后到的一个等先到的建完（VidRstInit 在建立体（对象、清标志、
//   清队列、工作项）的末尾才发布，快路径看到非 0 时对象与这一次上电的清队列都已完成）；建立的耗时以一次工作项
//   分配为界，等待不设上限（PASSIVE 下睡 1 ms）
static volatile LONG vidRstEnsureGate;   // 0 = 空闲，1 = 有执行体正在建立

static VOID
vidRstEnsure (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E;

  if (EngIx >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid->Eng[EngIx];
  if (E->VidRstInit != 0) {
    return;                                        /* 发布表示建立体已全部完成，快路径可以直接返回 */
  }
  /* 建立只有一次，耗时以一次工作项分配为界：拿不到闸门时睡 1 ms 再来，拿到之后重查一次（等闸门期间本引擎可能已经被
     另一个执行体建好）。等待不设上限；PASSIVE 下睡比空转省一个处理器 */
  while (E->VidRstInit == 0) {
    if (InterlockedCompareExchange(&vidRstEnsureGate, 1, 0) == 0) {
      if (E->VidRstInit == 0) {
        GpuLog('I', "vdec: engine %u (node %u) has no timeout timer yet (its power-on chain does not establish one): "
               "establishing it now", EngIx, (ULONG)vidJobNodeOf(Dev, EngIx));
        RkgVidRstInit(Dev, (ULONG)EngIx);
      }
      InterlockedExchange(&vidRstEnsureGate, 0);
      return;
    }
    GpuSleepMs(1);
  }
}

// 第二引擎在提交之前的一次准备（PASSIVE，RkgVidSubmit 在分派之前调用）：单元在运行时核对计时器与工作项已经建立
//   （vidRstEnsure 兜底），清掉一次被跳过的复位请求留下的"复位待处理"，并只放开值为 2 的"等复位"。第二引擎的那一套
//   由上电链调 RkgVidRstInit 建立（它同样清"复位待处理"、放开值 2），下电链开头调 RkgVidRstDone 停止；后两件在这里
//   再判一次的理由：复位工作项的两条早退路径（单元不在运行、整卡复位进行中）没有清前者（vidRstWorkRoutine）；值 2
//   在上电时队列不干净的那一支会留下（RkgVidRstInit 只写一行 W）。不清的话本引擎的每个提交都留在队列里不启动、
//   节点停住；清掉"复位待处理"之后推一次本引擎的队列。"等复位"有两个值：
//   1 = 作业的错误位、超时或页错误置起的，或进程销毁清掉正在执行的队首时置起的，必须等复位成功才放开；2 = 下电与
//   整卡复位的整队清在清掉正在执行的队首时置起的，单元随后被复位或断电，重新上电之后可以安全放开。这里只清 2，1 一律
//   不动（本函数在每次提交之前都执行，清 1 会把那些合法标记清掉）。2 的清除在队列干净、且没有复位在排队或执行时做
//   一次，用比较交换只把 2 换成 0（判定与放开之间有一段锁外的窗口，期间可能被置为 1：无条件交换会把那个 1 清掉），
//   换成功时写一行"已清"；队列不干净或期间被置为 1 时保留、不写行（1 等复位成功放开）。没有别的每次提交都写的日志。
//   VidJobBlocked 的两个值在 RkgVidJobStartCheck 里同等挡启动（它按非 0 判），不需要区分。
//   两件都按同一段临界区规则判：没有工作项在排队、也没有复位在执行（vidRstRequest 把"复位待处理"与"已排队"放进
//   同一段临界区；正在执行的复位有 VidResetRun）
VOID
vidRstPrepare (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E;
  KIRQL            Irql;
  BOOLEAN          Stale = FALSE;

  if (EngIx >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    return;
  }
  if (vidEngRunning(Dev, EngIx) == FALSE) {
    return;                                        /* 不在运行：不建立、不清；上电之后的第一次提交再来 */
  }
  vidRstEnsure(Dev, EngIx);
  E = &Dev->Vid->Eng[EngIx];
  /* 值为 2 的"等复位"是下电与整卡复位的整队清留下的：队列干净、且没有复位在排队或执行时，在提交之前放开一次；
     复位正在排队或执行时它自己会在成功之后放开，这里不动。队列不干净时也保留（单元可能还在执行队首）。值 1 不动 */
  if ((uint32_t)InterlockedCompareExchange(&E->VidJobBlocked, 0, 0) == 2u) {
    BOOLEAN ClearBlocked = FALSE;

    KeAcquireSpinLock(&E->VidRstLock, &Irql);
    if ((E->VidRstQueued == 0) && (InterlockedCompareExchange(&E->VidResetRun, 0, 0) == 0)) {
      ClearBlocked = TRUE;
    }
    KeReleaseSpinLock(&E->VidRstLock, Irql);
    /* 比较交换：上面读到 2 与这里之间没有持锁，作业的错误位、超时或进程销毁可能已把它置为 1——那个 1 要等复位成功
       才放开，无条件交换会把它清掉。只在仍是 2 时换成 0 并写行；已置为 1 时什么都不做 */
    if ((ClearBlocked != FALSE) && (vidJobQueueClear(Dev, EngIx) != FALSE) &&
        (InterlockedCompareExchange(&E->VidJobBlocked, 0, 2) == 2)) {
      vidEngDescOf(EngIx)->Log->RstFlag(Dev, EngIx, TRUE);
    }
  }
  if (E->VidResetAsk == 0) {
    return;
  }
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  if ((E->VidResetAsk != 0) && (E->VidRstQueued == 0) &&
      (InterlockedCompareExchange(&E->VidResetRun, 0, 0) == 0)) {
    InterlockedExchange(&E->VidResetAsk, 0);
    Stale = TRUE;
  }
  KeReleaseSpinLock(&E->VidRstLock, Irql);
  if (Stale == FALSE) {
    return;                                        /* 一次复位正在排队或正在执行：作业留队，由那次复位推队列 */
  }
  GpuLog('W', "vdec: engine %u (node %u): a reset request was left pending by a reset work item that skipped the "
         "engine (it was not running, or an adapter reset was active): cleared before the submission", EngIx,
         (ULONG)vidJobNodeOf(Dev, EngIx));
  if (vidJobQueueClear(Dev, EngIx) != FALSE) {
    InterlockedExchange(&E->VidJobBlocked, 0);     /* 那次复位也留下了"等复位"：队列干净时一起放开 */
  }
  /* "复位待处理"为真期间到达的作业留在本引擎的队列里（RkgVidSubmitPlan 的 HOLD），推队列在它为真时不启动它们。
     随后的提交可能被分派到另一个引擎，因此这里推一次本引擎的队列，否则它们要等本引擎的下一个提交。整卡复位进行中时
     不推：那时队列里是登记的延迟完成，要由 RestartFromTimeout 按序报掉 */
  if ((Dev->Eng == NULL) || (Dev->Eng->Tdr.Active == 0)) {
    RkgVidJobResume(Dev, (ULONG)EngIx);
  }
}

// 单元的下电链第 1 步之前调用（PASSIVE，持 CtlLock），按引擎：置"停止中"、取消定时器、排空 DPC，然后在锁外每轮取一次
//   锁读"已排队"（非 0 就放锁、睡 1 ms 重来，上限 50 ms），读到 0 之后清指针并释放工作项。这一套从没建立过时什么都
//   不做。
//   为什么这样分：KeFlushQueuedDpcs 只排空当前处理器上已排队的 DPC，而 KeSetTimer 把定时器 DPC 挂在设置它的那个处理器
//   上；只靠它时，另一个处理器上已经越过"停止中"检查的 DPC 仍可能在"已排队"归零之后才 IoQueueWorkItemEx，随后
//   反初始化与释放就落在一个仍在排队中的对象上。因此"核对停止中 + 置已排队 + 排队"在 DPC 里是同一个临界区，下电把
//   "置停止中"放进同一把锁：标志置起之后任何 DPC 都不可能再排队。轮询必须在锁外——清"已排队"的那一侧要取同一把锁，
//   持锁等会永远等不到 0，只能靠超时退出，正常路径再也走不到释放。清指针在锁内、反初始化与释放池块在锁外：指针清掉
//   之后没有别的执行体再用它，锁外也不持自旋锁。等不到时不释放（指针保留到下一次上电复用），宁可多留一个对象，也不
//   释放可能仍在执行的对象。一个引擎停下来不影响别的引擎的作业。
VOID
RkgVidRstDone (PGPU_DEVICE Dev, ULONG EngIx)
{
  RKG_VID_JOB_ENG *E;
  PIO_WORKITEM Work = NULL;
  KIRQL        Irql;
  ULONG        Round;

  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid->Eng[EngIx];
  if (E->VidRstInit == 0) {
    return;                                        /* 这个引擎的三个对象从来没有建立过 */
  }
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  InterlockedExchange(&E->VidRstStopping, 1);
  KeReleaseSpinLock(&E->VidRstLock, Irql);
  E->VidRstT0 = 0ull;
  (VOID)KeCancelTimer(&E->VidRstTimer);
  KeFlushQueuedDpcs();
  for (Round = 0ul; Round < RKG_VID_RST_WAIT_ROUNDS; Round++) {
    KeAcquireSpinLock(&E->VidRstLock, &Irql);
    if (E->VidRstQueued == 0) {
      Work = E->VidRstWork;
      E->VidRstWork = NULL;                        /* 指针先清：此后 DPC 不再排队，别的执行体也不会再用它 */
      KeReleaseSpinLock(&E->VidRstLock, Irql);
      if (Work != NULL) {
        IoUninitializeWorkItem(Work);
        ExFreePoolWithTag(Work, RKG_POOL_TAG);
      }
      break;
    }
    KeReleaseSpinLock(&E->VidRstLock, Irql);
    GpuSleepMs(1);
  }
  if (Round == RKG_VID_RST_WAIT_ROUNDS) {
    vidEngDescOf(EngIx)->Log->RstWorkKept(Dev, EngIx, (PVOID)E->VidRstWork);
  }
}

// 定时器到期的收尾（PASSIVE，工作项里、清队列之前）：本引擎的队首还在执行、而且确实超过了软件预算（1.2 s）时走作业
//   失败的路径——上报完成（Status = 3，RKG_VID_JOB_TIMEOUT）、置"等复位"、写一行 E。判定只看启动时刻 T0，不看 0x380 的
//   待处理位（那些位由 DPC 取走并交接，这里没有可看的窗口）。返回被收尾的作业的栅栏号；0 = 队首已经完成或没在执行，
//   不动队列。每个引擎只收尾自己的队首。
static UINT
vidJobTimeoutFail (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB *J = NULL;
  KIRQL        Irql;
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  UINT         Fence = 0u;
  ULONG        Pid = 0ul;
  ULONG64      T0 = 0ull;
  ULONG64      Us;

  /* 计时器按引擎各一份：这里只动本引擎的队列 */
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  if ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) && !IsListEmpty(&E->VidJobs)) {
    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    T0 = J->T0;
    Pid = J->Pid;
    if (RkgVidJobTimedOut(T0, GpuNowUs()) == 0u) {
      J = NULL;                                    /* 赶在定时器之前完成：不动队列 */
    } else {
      Fence = J->FenceId;
      RemoveEntryList(&J->Link);
      InterlockedDecrement(&E->VidQueueDepth);
      InterlockedIncrement(&E->VidReportHold);     /* 出队待报：vidJobFinish 上报之后减一 */
      InterlockedExchange(&E->VidJobBusy, 0);
    }
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  if (J == NULL) {
    return 0u;
  }
  Us = GpuNowUs() - T0;
  InterlockedIncrement(&E->VidJobFail);
  InterlockedExchange(&E->VidJobBlocked, 1);
  GpuLog('E', "vdec: job %u timed out after %llu us (budget %llu us): pid %p; reported failed, the video engine is "
         "reset before the next job", Fence, Us, RKG_VID_JOB_TIMEOUT_US, (PVOID)(ULONG_PTR)Pid);
  vidJobDump(Dev, EngIx, J, "timeout, the per-job software budget");
  /* 超时这一路径也是"复位之前的同步路径"：单元可能仍在运行（软件超时先到），读一次状态段写进结果环，再复位 */
  vidJobFinish(Dev, EngIx, J, RKG_VID_JOB_TIMEOUT, NULL, 1u, NULL);
  return Fence;
}

// 硬件超时（0x380 的 bit5）的归属读数（DISPATCH，失败行之后、写表补写之前调用）。这一档不是驱动判的：单元自己把
//   bit5 置起来结束作业，上面 vidJobTimeoutFail 的软件预算根本没到（单元看门狗按在 1.0 s 的下限，软件预算 1.2 s、TDR 2 s）。
//   要分清"驱动没等够"、"调用方没给阈值"、"核根本没起来"与"核停在这一帧里"，行里必须带三个数：启动位写完之后到读到
//   bit5 的实测 µs、reg032 的值、本引擎自
//   start device 起完成的作业数（判据 RkgVidJobTmoVerdict，读数行文与四档措辞在 video_calc.h）。
//   reg032 这一栏写两个数（RkgVidJobTmoText）：调用方的写表给的原值，与实际写进窗口的值——启动作业处对它做过下限
//   钳制（vidJobTmoClampStart），硬件按后者计数，反推核时钟也按后者。归属判定仍按调用方给的那个值：判的是"写表有没有
//   给、给得够不够"，与写进窗口的值无关。只读作业里的写表副本与本引擎的计数：不改判定、不限次（每个硬件超时一行 W）
VOID
vidJobTmoReadout (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, uint32_t Status, uint32_t FailBits)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  uint32_t         Caller = RKG_VID_JOB_TMO_NO_THRESHOLD;
  uint32_t         Used = Caller;
  uint32_t         Have = 0u;
  uint32_t         Verdict;
  uint32_t         Mhz;
  uint64_t         Now = GpuNowUs();
  uint64_t         Elapsed = 0ull;
  CHAR             Txt[RKG_VID_JOB_TMO_TXT_MAX];
  LONG             Done = InterlockedCompareExchange(&E->VidJobDone, 0, 0);

  if ((J->Priv != NULL) && (J->Count != 0u)) {
    Have = RkgVidWtabValue(J->Priv->Entry, (uint32_t)J->Count, RKG_VID_JOB_REG_TIMEOUT, &Caller);
  }
  Used = Caller;
  if (vidJobTmoEng(vidEngDescOf(EngIx)) != FALSE) {
    (VOID)RkgVidJobTmoClamp(Caller, Have, &Used);
  }
  if ((J->T0 != 0ull) && (Now > J->T0)) {
    Elapsed = Now - J->T0;                         /* 启动时刻为 0（没写过启动位）或时钟被抢时留 0：不据此判 */
  }
  Verdict = RkgVidJobTmoVerdict(Elapsed, Caller, (uint32_t)Done);
  Mhz = RkgVidJobTmoClockMhz(Elapsed, Used);
  (VOID)RkgVidJobTmoText(Caller, Have, Used, Txt, (uint32_t)sizeof(Txt));
  /* 行首带引擎号与节点序：失败行本身不带（vidLogVdec0Fail 的行文没有这两项），而节点 1 上有两个解码核，
     `vdec: jobs:` 汇总行的 fail 只读引擎 0 的那一套，两行对不上时靠这一行分开是哪个核 */
  GpuLog('W', "vdec: engine %lu (node %u): job %u hardware timeout ownership: %llu us since the start bit (the "
         "driver's per-job budget is %llu us), 0x380 = 0x%08x, fail bits 0x%08x, reg032 (the core's own timeout "
         "threshold) %s, %u MHz implied by the two numbers, %ld job(s) completed on this engine since the start "
         "device: %s", (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), J->FenceId, Elapsed, RKG_VID_JOB_TIMEOUT_US,
         Status, FailBits, Txt, Mhz, Done, RkgVidJobTmoName(Verdict));
}

// 一次页错误的现场拷成值（调用者持节点的上报表锁，或本引擎没有别的写入者）：DPC 到上报之间进程可能销毁，指针与
//   句柄因此全部拷成值，之后不再读本引擎的字段
static VOID
vidPfSeenCopy (const RKG_VID_JOB_ENG *E, VID_PF_SEEN *S)
{
  S->Fence = E->VidPfFence;
  S->Iova = E->VidPfIova;
  S->Group = E->VidPfGroup;
  S->Kind = E->VidPfKind;
  S->Write = E->VidPfWrite;
  S->Process = E->VidPfProcess;
}

// 上报一次页错误（PASSIVE，工作项里调用）。归属的字段由 DPC 拷进本引擎的字段：DPC 到上报之间进程可能销毁，指针活不到
//   那时。调用时清队列那一步已经报过完成，这里是"先完成、后页错误"的次序。五个视频引擎同一条路径：载荷照
//   docs\video\iommu\page-faults\reference.md 填好，交给 report.c 的每节点上报器 RkgReportPageFaulted（节点序按
//   引擎的节点表换算，最后上报值与单调性是该节点的）。载荷里只有肇事作业的栅栏号、故障地址、读写与进程句柄；不置
//   ADAPTER_RESET_REQUIRED、ENGINE_RESET_REQUIRED 与 FATAL_HARDWARE_ERROR——本模块自己复位视频引擎，系统侧的后续动作由
//   dxgkrnl 决定。影子页表只有叶级的页表项，层级报 0。上报之后的一行按引擎取自描述（种类与读写的写法不同：VSI 的
//   三个状态位不区分种类与读写）
//   两引擎节点的推迟：肇事作业的完成还没有按序上报（先提交的作业正在另一引擎上执行、还没有结果）时，故障栅栏号
//   报不得——系统把页错误栅栏号当作该节点的完成值，先报它会使更小的栅栏号也被当作完成，之后那些作业的真实完成
//   会被单调性检查丢掉。判据是 video_mcore_calc.h 的 RkgVidMcPfReady（肇事栅栏号高于该节点最后上报值 → 推迟），
//   推迟的现场留着，由完成路径的按序上报补报（vidJobFinishMc 每报出一项完成就查一次）。单引擎节点肇事作业的完成
//   刚在清队列里报出，判据恒为真，行为与起点相同
//   "有没有现场"与"能不能取"在节点的上报表锁内一次判完（判定是 RkgVidPfTakeVerdict），拷出现场与清待上报位也在
//   同一段临界区里：先清 0 再判的写法会让 vidPfScene 在这段间隙里又置 1，或让完成路径读到 0 而漏掉补报。锁内只比较
//   与拷贝，日志与上报在放锁之后
VOID
vidPfReport (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  RKG_PF_REPORT    R;
  VID_PF_SEEN      S;
  uint32_t         Node = vidJobNodeOf(Dev, EngIx);
  RKG_VID_MC_NODE *M = &Dev->Vid->McNode[Node];
  uint32_t         MasterEng;
  BOOLEAN          TwoEng;
  BOOLEAN          Raised = FALSE;
  BOOLEAN          Sent;
  uint32_t         Take;
  KIRQL            Irql;

  TwoEng = vidMcEnginesOf(Dev, Node, EngIx, &MasterEng, NULL);
  if (TwoEng != FALSE && M->Ready != 0) {
    KeAcquireSpinLock(&M->Lock, &Irql);
    vidPfSeenCopy(E, &S);                            /* 锁内拷成值：判定用它的栅栏号，取出时不再读本引擎的字段 */
    Take = RkgVidPfTakeVerdict((uint32_t)InterlockedCompareExchange(&E->VidPfPending, 0, 0), 1u,
                               (uint32_t)S.Fence,
                               (uint32_t)InterlockedCompareExchange(&Dev->Vid->Eng[MasterEng].VidLastFence, 0, 0));
    if (Take == RKG_VID_PFT_TAKE) {
      InterlockedExchange(&E->VidPfPending, 0);
    }
    KeReleaseSpinLock(&M->Lock, Irql);
    if (Take != RKG_VID_PFT_TAKE) {
      return;                                      /* 没有现场，或推迟（VidPfPending 保持 1）：由完成路径补报 */
    }
  } else {
    if (InterlockedExchange(&E->VidPfPending, 0) == 0) {
      return;
    }
    vidPfSeenCopy(E, &S);
  }
  S.Node = (UINT)Node;
  S.Reported = 0;
  RtlZeroMemory(&R, sizeof(R));
  R.FenceId = S.Fence;
  R.Va = S.Iova;
  R.Flags = (S.Write != 0ul) ? DXGK_PAGE_FAULT_WRITE : (DXGK_PAGE_FAULT_FLAGS)0;
  R.PageTableLevel = 0;
  R.ErrorCode.IsDeviceSpecificCode = 0;
  R.ErrorCode.GeneralErrorCode = DXGK_GENERAL_ERROR_PAGE_FAULT;
  R.Process = S.Process;
  Sent = RkgReportPageFaulted(Dev, S.Node, &R, NULL, &Raised);
  if (Sent != FALSE) {
    if (Raised != FALSE) {
      InterlockedIncrement(&E->VidPfFenceRaised);
    }
    S.Reported = InterlockedIncrement(&E->VidPfReported);
  }
  vidEngDescOf(EngIx)->Log->PfReport(&S, EngIx, Sent);
}

// 按物理地址读一个 4 字节表项（4 对齐、整段落在 Windows 管的物理内存里才读）。返回 TRUE = 读到。PASSIVE
//   （MmCopyMemory）。影子表页在 CPU 一侧是写合并映射，MmCopyMemory 另建一个临时映射来读；表项写入之后已经做过
//   dsb，读到的是内存里的值【推断：临时映射的缓存属性与写合并映射不同，读之前 CPU 缓存里没有这一行时读的是内存】
static BOOLEAN
vidPhysRd32 (_In_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 Pa, _Out_ ULONG *Val)
{
  const PHYSICAL_MEMORY_RANGE *R;
  MM_COPY_ADDRESS              Src;
  SIZE_T                       Got = 0;
  NTSTATUS                     St;

  *Val = 0ul;
  if ((Pa & 3ull) != 0ull) {
    return FALSE;
  }
  for (R = Ram; (R->BaseAddress.QuadPart != 0) || (R->NumberOfBytes.QuadPart != 0); R++) {
    ULONG64 Base = (ULONG64)R->BaseAddress.QuadPart;
    ULONG64 Len = (ULONG64)R->NumberOfBytes.QuadPart;

    if ((Pa >= Base) && (Pa - Base < Len) && (sizeof(*Val) <= Len - (Pa - Base))) {
      break;
    }
  }
  if ((R->BaseAddress.QuadPart == 0) && (R->NumberOfBytes.QuadPart == 0)) {
    return FALSE;                                  /* 不在物理内存表里：可能是 MMIO 或固件保留区，不读 */
  }
  RtlZeroMemory(&Src, sizeof(Src));
  Src.PhysicalAddress.QuadPart = (LONGLONG)Pa;
  St = MmCopyMemory(Val, Src, sizeof(*Val), MM_COPY_MEMORY_PHYSICAL, &Got);
  return (NT_SUCCESS(St) && (Got == sizeof(*Val))) ? TRUE : FALSE;
}

// VSI 影子表的读回诊断（AV1 的页错误）：PTA 页第 0 项 → 目录项 → 页表项 → GPU 页表的叶描述符。与第 2 版那一支的
//   区别：0x38C 的读回代替两组 DTE_ADDR 的读回；PTA 页、目录与页表项按 VSI 的编码解（RkgVidPfWalkDecodeVsi）；
//   没有读写方向位，判定不查权限位（RkgVidPfWalkJudgeVsi）。清队列清掉 AV1 正在执行的队首时同样登记扣留，进程销毁
//   时 VSI 的那一份交给扣留项、AV1 复位或下电之后才还（vmmu.c），因此本函数读回诊断时那几张页还在。读不到时按
//   "表不可读"处理。前 RKG_VID_PFW_LOG_FIRST 次写整行，之后只计数。
VOID
vidPfWalkVsi (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG       *E = &Dev->Vid->Eng[EngIx];
  PPHYSICAL_MEMORY_RANGE Ram;
  RKG_GPU_WALK           Gw;
  RKG_VID_PF_WALK        W;
  RKG_VID_VSI_SLOT       Slot;
  ULONG64                ShadPa = E->VidPfShadPa;   /* 本作业的 VSI PTA 页物理地址 */
  ULONG64                RootPa = E->VidPfRootPa;
  ULONG64                DirPa = 0ull;
  ULONG64                PtPa = 0ull;
  ULONG64                Leaf = 0ull;
  ULONG                  Iova = E->VidPfIova;
  ULONG                  Pta = E->VidPfDte;         /* 写进 0x38C 的 PTA 页地址 */
  ULONG                  PtaRd = E->VidPfDteRd[0];  /* 故障时 0x38C 的读回 */
  ULONG                  PtaEnt = 0ul;
  ULONG                  DirEnt = 0ul;
  ULONG                  PteEnt = 0ul;
  uint32_t               DteOk;
  uint32_t               ReadOk = 1u;
  uint32_t               Verdict;
  LONG                   Nth;

  if ((KeGetCurrentIrql() != PASSIVE_LEVEL) || (InterlockedCompareExchange(&E->VidPfPending, 0, 0) == 0)) {
    return;
  }
  Nth = InterlockedIncrement(&E->VidPfWalkCount);
  if (Nth > RKG_VID_PFW_LOG_FIRST) {
    return;
  }
  RtlZeroMemory(&Gw, sizeof(Gw));
  DteOk = (Pta == PtaRd) ? 1u : 0u;
  Slot = RkgVidVsiSlot(Iova);
  Ram = MmGetPhysicalMemoryRanges();
  if (Ram == NULL) {
    ReadOk = 0u;
  } else {
    if (vidPhysRd32(Ram, ShadPa, &PtaEnt) == FALSE) {
      ReadOk = 0u;
    } else {
      DirPa = RkgVidVsiPtaPa(PtaEnt);
      if (DirPa == 0ull) {
        ReadOk = 0u;
      } else if (vidPhysRd32(Ram, DirPa + (ULONG64)Slot.Dir * 4ull, &DirEnt) == FALSE) {
        ReadOk = 0u;
      } else if ((DirEnt & RKG_VID_VSI_DTE_VALID) != 0ul) {
        PtPa = RkgVidVsiDtePa(DirEnt);
        if ((PtPa == 0ull) || (vidPhysRd32(Ram, PtPa + (ULONG64)Slot.Pte * 4ull, &PteEnt) == FALSE)) {
          ReadOk = 0u;
        }
      }
    }
    if (RootPa == 0ull) {
      ReadOk = 0u;                                 /* GPU 页表根不知道：没有可比的一边 */
    } else {
      RkgVmWalkGpuVa(Ram, RootPa, (ULONG64)Iova, &Gw);
      if ((Gw.Flags & RKG_GPU_WALK_READ_FAIL) != 0ul) {
        ReadOk = 0u;
      }
      if ((Gw.Flags & RKG_GPU_WALK_MAPPED) != 0ul) {
        Leaf = Gw.Desc[RKG_GPU_WALK_LEVELS - 1u];
      }
    }
    ExFreePool(Ram);
  }
  RkgVidPfWalkDecodeVsi(Iova, DirEnt, PteEnt, Leaf, &W);
  Verdict = RkgVidPfWalkJudgeVsi(DteOk, ReadOk, &W);
  GpuLog('E', "vdec: job %u AV1 page fault walk: addr 0x%08x; pta 0x%08x (wrote 0x%08x read 0x%08x); shadow pta[0] "
         "0x%08x -> dir %llx[%u] 0x%08x -> pt %llx[%u] 0x%08x -> pa %llx flags 0x%x; gpu root %llx levels %lu leaf "
         "%llx -> pa %llx; same page %u%s; layer: %s (n=%ld)", E->VidPfFence, Iova, Pta, Pta, PtaRd, PtaEnt, DirPa,
         W.DirIdx, DirEnt, W.PtPa, W.PteIdx, PteEnt, W.ShadPa, W.PteFlags, RootPa, Gw.Levels, Leaf, W.GpuPa, W.Same,
         (ReadOk == 0u) ? ", a table was unreadable" : "", RkgVidPfWalkName(Verdict), Nth);
}

// 页错误的读回诊断（PASSIVE，复位工作项里、清队列之前调用；docs\video\iommu\shadow-tables\design.md"出错时的
//   读回诊断"）。现场由 DPC 拷进 GPU_VIDEO：故障地址、两组 DTE_ADDR 的读回、本作业的影子目录与 GPU 页表根。这里按
//   物理地址读影子目录项、它指向的页表项与 GPU 页表在同一地址的叶描述符，解码、判定是哪一层不一致，写一行 E。
//   影子页还没有还：作业留在队首等复位，进程在这之前销毁时清队列会扣住这一份。每个页错误一行，前
//   RKG_VID_PFW_LOG_FIRST 次写整行，之后只计数。本行不含 "vdec: page fault group " 与 " failed ("：探针按这两段
//   找失败原因行，这一行不替代它们。本函数是第 2 版的那一支：引擎 0 与引擎 2（编码核 0）共用每进程那一份第 2 版
//   影子页表，读表与判定相同，行首取引擎描述的 LogWho（编码核是 "video: venc"，这不是解码节点的帧）。引擎 1 的描述
//   指向 vidPfWalkVsi（VSI 的三级表）；复位体经描述调用，不按引擎号分派。
VOID
vidPfWalk (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG       *E = &Dev->Vid->Eng[EngIx];
  PPHYSICAL_MEMORY_RANGE Ram;
  RKG_GPU_WALK           Gw;
  RKG_VID_PF_WALK        W;
  ULONG64                ShadPa = E->VidPfShadPa;
  ULONG64                RootPa = E->VidPfRootPa;
  ULONG64                Leaf = 0ull;
  ULONG                  Iova = E->VidPfIova;
  ULONG                  Dte = E->VidPfDte;
  ULONG                  Rd0 = E->VidPfDteRd[0];
  ULONG                  Rd1 = E->VidPfDteRd[1];
  ULONG                  DirEnt = 0ul;
  ULONG                  PteEnt = 0ul;
  uint32_t               DteOk;
  uint32_t               ReadOk = 1u;
  uint32_t               Verdict;
  PCSTR                  Who = vidEngDescOf(EngIx)->LogWho;
  LONG                   Nth;

  if ((KeGetCurrentIrql() != PASSIVE_LEVEL) || (InterlockedCompareExchange(&E->VidPfPending, 0, 0) == 0)) {
    return;
  }
  Nth = InterlockedIncrement(&E->VidPfWalkCount);
  if (Nth > RKG_VID_PFW_LOG_FIRST) {
    return;
  }
  RtlZeroMemory(&Gw, sizeof(Gw));
  DteOk = RkgVidPfDteOk(Dte, Rd0, Rd1, E->VidPfGroups);
  Ram = MmGetPhysicalMemoryRanges();
  if (Ram == NULL) {
    ReadOk = 0u;
  } else {
    if (vidPhysRd32(Ram, ShadPa + (ULONG64)(Iova >> RKG_VID_SHAD_DIR_SHIFT) * 4ull, &DirEnt) == FALSE) {
      ReadOk = 0u;
    } else if ((DirEnt & RKG_VID_MMU_ENT_VALID) != 0ul) {
      ULONG64 PtPa = RkgVidMmuEntPa(DirEnt);
      ULONG   PteIdx = (Iova >> RKG_VID_SHAD_PAGE_SHIFT) & (RKG_VID_SHAD_PT_ENTRIES - 1u);

      if (vidPhysRd32(Ram, PtPa + (ULONG64)PteIdx * 4ull, &PteEnt) == FALSE) {
        ReadOk = 0u;
      }
    }
    if (RootPa == 0ull) {
      ReadOk = 0u;                                 /* GPU 页表根不知道：没有可比的一边 */
    } else {
      RkgVmWalkGpuVa(Ram, RootPa, (ULONG64)Iova, &Gw);
      if ((Gw.Flags & RKG_GPU_WALK_READ_FAIL) != 0ul) {
        ReadOk = 0u;
      }
      if ((Gw.Flags & RKG_GPU_WALK_MAPPED) != 0ul) {
        Leaf = Gw.Desc[RKG_GPU_WALK_LEVELS - 1u];
      }
    }
    ExFreePool(Ram);
  }
  RkgVidPfWalkDecode(Iova, DirEnt, PteEnt, Leaf, &W);
  Verdict = RkgVidPfWalkJudge(DteOk, ReadOk, E->VidPfWrite, &W);
  GpuLog('E', "%s job %u page fault walk: group %lu addr 0x%08x%s; dte wrote 0x%08x read 0x%08x/0x%08x; shadow dir "
         "%llx[%u] 0x%08x -> pt %llx[%u] 0x%08x -> pa %llx flags 0x%x; gpu root %llx levels %lu leaf %llx -> pa %llx; "
         "same page %u%s; layer: %s (n=%ld)", Who, E->VidPfFence, (ULONG)E->VidPfGroup, Iova,
         (E->VidPfWrite != 0ul) ? " write" : " read", Dte, Rd0, Rd1, ShadPa, W.DirIdx, DirEnt, W.PtPa,
         W.PteIdx, PteEnt, W.ShadPa, W.PteFlags, RootPa, Gw.Levels, Leaf, W.GpuPa, W.Same,
         (ReadOk == 0u) ? ", a table was unreadable" : "", RkgVidPfWalkName(Verdict), Nth);
}

// 一次页错误的现场（DISPATCH，vidJobDpcRun 的故障分支里、判出第一次故障时调用）。五个视频引擎同一条路径：核对故障地址
//   在不在影子范围内（不在时计数并写一行 W，只写第一次）；把归属与读回诊断的现场拷进本引擎的字段（复位工作项里的
//   上报与读回诊断用它们：DPC 到那时进程可能已销毁）；目录寄存器的读回在这里读（复位会改写它们）；写一行 E（对象是
//   作业与组，字段是地址、种类、读写、状态、pid、ctx、fence）；最后输出一次 VideoMmuFault 事件（上一行的结构化副本，
//   没有上下文指针：事件只带数字字段）。不写寄存器。复位与否由调用者按描述的 PfWaitEnd 决定。
VOID
vidPfScene (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
            uint32_t Status)
{
  RKG_VID_JOB_ENG        *E = &Dev->Vid->Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  RKG_ETW_VID_MMU_FLT     Etm;
  RKG_VID_MC_NODE        *M;
  uint32_t                Node;
  uint32_t                DropFence = 0u;
  uint32_t                PfStatus;
  BOOLEAN                 Locked;
  BOOLEAN                 Dropped = FALSE;
  KIRQL                   Irql = PASSIVE_LEVEL;

  if (RkgVidPfShouldMap((uint64_t)F->Iova, S->ResvStart, S->ResvSize) == 0u) {
    InterlockedIncrement(&E->VidPfRange);          /* 本应没有映射：越界的地址，或者影子页表没覆盖到 */
    if (InterlockedCompareExchange(&E->VidPfRangeShown, 1, 0) == 0) {
      /* 带行缓冲替换标志的作业落在本核的 SRAM 窗口跨度里：写一行说明是哪个窗口、末尾在哪里。地址不小于窗口的末尾
         时是行缓冲越过了本核 SRAM 的末尾（固定表的大小），小于时是窗口的某一页没有映射（影子的页数或清除的上界）；
         行缓冲越界先遇到没有映射的空洞，写不进另一个核的 SRAM。上报与复位不变 */
      if ((S->Rcb != 0u) && (D->Rcb != NULL) && (RkgVidRcbInWin(D->Rcb, (uint64_t)F->Iova) != 0u)) {
        GpuLog('W', "vdec: job %u: page fault addr 0x%08x is in the %s SRAM row buffer window (iova %llx, %llu bytes, "
               "ends at 0x%llx): at or above the end of this core's SRAM the row buffer ran past it, below it a window "
               "page is not mapped; reported as a page fault", S->FenceId, F->Iova, D->Rcb->Name, D->Rcb->Iova, D->Rcb->Size,
               D->Rcb->Iova + D->Rcb->Size);
      } else {
        D->Log->PfRange(Dev, EngIx, F, S->ResvStart, S->ResvSize);
      }
    }
  }
  /* 先到先留：本引擎已经有一份现场等着上报时不覆写它——上报给系统的那一份是第一次的（故障地址、种类与读写都由它
     决定）。两引擎节点上等着的那一份可能正推迟着（节点的上报次序还没轮到它），它与这一次的现场之间靠节点的上报表锁
     分开：vidPfReport 在同一把锁里判"取不取"并清待上报位，两边因此不会一个清 0、一个又置 1。单引擎节点没有别的引擎
     与上报次序，不取锁，只加这一判 */
  Node = vidJobNodeOf(Dev, EngIx);
  M = &Dev->Vid->McNode[Node];
  Locked = ((vidMcEnginesOf(Dev, Node, EngIx, NULL, NULL) != FALSE) && (M->Ready != 0)) ? TRUE : FALSE;
  if (Locked != FALSE) {
    KeAcquireSpinLock(&M->Lock, &Irql);
  }
  if (InterlockedCompareExchange(&E->VidPfPending, 0, 0) != 0) {
    Dropped = TRUE;                                /* 放锁之后计数并写行：锁内不写日志 */
    DropFence = E->VidPfFence;
  } else {
    E->VidPfIova = F->Iova;
    E->VidPfGroup = Group;
    E->VidPfKind = F->Kind;
    E->VidPfWrite = F->Write;
    E->VidPfFence = S->FenceId;
    E->VidPfPid = S->Pid;
    E->VidPfCtx = S->Ctx;
    E->VidPfProcess = S->HProcess;
    E->VidPfShadPa = S->ShadPa;
    E->VidPfRootPa = S->RootPa;
    InterlockedExchange(&E->VidPfPending, 1);
  }
  if (Locked != FALSE) {
    KeReleaseSpinLock(&M->Lock, Irql);
  }
  if (Dropped != FALSE) {
    /* 同一原因只写第一次：被丢的一份只计数。写行用的两个数在锁内拷出（此刻这两个字段可能已经属于下一份） */
    if (InterlockedIncrement(&E->VidPfDropped) == 1) {
      GpuLog('W', "%s job %u page fault addr 0x%08x dropped: the page fault of job %u is still waiting to be reported "
             "(the first scene is kept, later ones are only counted)", D->LogWho, S->FenceId, F->Iova, DropFence);
    }
    return;
  }
  D->PfDirRead(Dev, D, S->ShadPa, E);
  PfStatus = D->PfStatus(Dev, Group, F);
  D->Log->PfScene(Dev, S, F, Group, Status, PfStatus);
  RkgEtwVidMmuFaultFill(Group, (uint32_t)F->Iova, F->Write, PfStatus, S->Pid, (uint32_t)S->FenceId, &Etm);
  RkgEtwVideoMmuFault(&Etm);
}

// 复位开始与复位完成两行要的 IOMMU 读数：描述里有读数函数时按它读（vdec0 与编码核 0 的两组），没有时（AV1 的 VSI）
//   全填 0xFFFFFFFF，与"未读到"同一个标记
static VOID
vidRstMmuSnap (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, VID_MMU_SNAP *S)
{
  RtlFillMemory(S, sizeof(*S), 0xFF);
  if (D->MmuSnap != NULL) {
    D->MmuSnap(Dev, S);
  }
}

// 复位体（五个视频引擎同一份）：按 RkgVidRstActionsEng 给的清单走一遍，按引擎不同的部分取引擎描述。调用者持 CtlLock
//   （整卡复位那一条不持，它用 Tdr.Active 与 HwGate 独占挡住别的入口），并且已经过了本引擎 VidResetRun 的互斥。
//   1 停队列：超时的那一个先按超时收尾（上报完成、写一行 E）；清队列的范围按原因（RkgVidRstKeepQueued）：超时、
//     页错误、错误位与进程销毁只清正在执行或已判故障的队首，排着的作业留下（它们没有启动过）；系统的单引擎复位、整卡
//     复位与慢复位整队清，从队首起连续的那一段按失败上报完成。被中止的作业因此按队列次序报出，页错误的上报排在这些
//     完成之后（先完成、后页错误）。页错误的读回诊断排在清队列之前：作业还在队首，它的影子页还没有还。
//   2 单元复位（描述的 UnitReset）；3 补写屏蔽（描述的 MaskOn，没有时跳过；补写失败只影响下一轮的页错误上报，写一行
//     E 之后继续）；4 还本引擎扣住的影子页表（单元已经停下；共用同一份影子的别的引擎还扣着时由它最后归还，见
//     vidshadhold.h）；5 先清"复位待处理"、再放开"等复位"（反过来的话，整卡复位期间落在两者之间的提交会走延迟完成
//     并把"等复位"重新置起来，而复位已经走过这一步）；放开的条件是队列确实没有在执行的作业、队首不带"已判故障"；
//     6 推队列：第 1 步留下的作业与复位期间到达的作业按序启动。第 3、4、6 步与放开"等复位"只在单元复位成功之后做。
//   单元复位失败：节点停住，不再启动任何作业；不论原因，把队列里剩下的作业（RkgVidRstFailPurgeRest）整队清、按失败
//   补报完成；不还扣住的影子页表、不清"等复位"。描述的 FailBreaks 为真时（vdec0）
//   把单元标为失效，否则由单元复位自己按失败的种类决定（表页分配失败与"能否访问"判定不通过不标失效：那是主机资源或
//   电源状态的问题，下一次上电或复位重试）。返回 STATUS_SUCCESS 或 STATUS_IO_DEVICE_ERROR。
static NTSTATUS
vidRecoverRun (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why, PULONG LastAborted)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  RKG_VID_JOB_ENG        *E = &Dev->Vid->Eng[EngIx];
  RKG_VID_RST_RUN         Actions;
  VID_MMU_SNAP            Mmu;
  NTSTATUS                St = STATUS_SUCCESS;
  ULONG                   Aborted = 0ul;
  ULONG                   LastFence = 0ul;
  ULONG                   Node = (ULONG)vidJobNodeOf(Dev, EngIx);
  PCSTR                   WhyName;
  uint32_t                N;
  uint32_t                I;
  uint32_t                Pf;
  uint32_t                RawFault;            /* 不上报页错误时原始中断状态里的故障位（只进复位开始一行） */
  uint32_t                KeepQueued = RkgVidRstKeepQueued(Why);   /* 1 = 第 1 步只清队首，排着的作业留下 */
  BOOLEAN                 Ok = FALSE;          /* 单元复位还没跑：只有它成功才算这一次复位成功 */

  if (LastAborted != NULL) {
    *LastAborted = 0ul;
  }
  if (D == NULL) {
    return STATUS_IO_DEVICE_ERROR;               /* 越界的引擎号：没有单元可复位 */
  }
  WhyName = D->RstWhyName(Why);
  N = RkgVidRstActionsEng(EngIx, Why, &Actions);
  /* 页错误那一档要报；本引擎还有一次页错误的现场等着上报时也要报（RkgVidRstPf）。必须在清队列之前取：vidPfReport
     会清掉 VidPfPending */
  Pf = RkgVidRstPf(Why, (uint32_t)InterlockedCompareExchange(&E->VidPfPending, 0, 0));
  InterlockedIncrement(&E->VidRecover);
  InterlockedExchange(&E->VidAbortLast, 0);        /* 这一轮的中止从 0 数起：上一次复位留下的栅栏号不算 */
  vidRstDisarm(Dev, EngIx);                        /* 复位之后重新计时：这一次的超时已经用掉 */
  /* 复位之前的 IOMMU 读数：与复位完成一行的读数对照，看复位有没有把页错误或停顿状态清掉 */
  vidRstMmuSnap(Dev, D, &Mmu);
  /* 不上报页错误、而原始中断状态里有故障位：IOMMU 记下了故障，屏蔽没有打开、中断服务没有收到。行里写出这几位
     代替 "no page fault to report"，不计入页错误次数（页错误只经中断服务计一次） */
  RawFault = (D->MmuSnap != NULL) ? RkgVidRstRawFault(Pf, Mmu.Raw, RKG_VID_MMU_GROUPS) : 0u;
  if (RawFault != 0u) {
    GpuLog('W', "%s (%s): %u step(s), the iommu raw status has fault bits 0x%08x that no interrupt reported (masked, "
           "not counted); before: iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x "
           "fault addr 0x%08x/0x%08x", D->RstLine, WhyName, N, RawFault,
           Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Iova[0], Mmu.Iova[1]);
  } else if (D->MmuSnap != NULL) {
    GpuLog('W', "%s (%s): %u step(s), %s; before: iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x "
           "fault addr 0x%08x/0x%08x", D->RstLine, WhyName, N,
           (Pf != 0u) ? "the page fault is reported after the completions" : "no page fault to report",
           Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Iova[0], Mmu.Iova[1]);
  } else {
    GpuLog('W', "%s (%s): %u step(s), %s; the unit reset follows the queue purge", D->RstLine, WhyName, N,
           (Pf != 0u) ? "the page fault is reported after the completions" : "no page fault to report");
  }
  if (Pf != 0u) {
    D->PfWalk(Dev, EngIx);
  }
  for (I = 0u; I < N; I++) {
    switch (Actions.Act[I]) {
    case RKG_VID_RST_ACT_QUEUE:
      if (Why == RKG_VID_RST_WHY_TIMEOUT) {
        LastFence = vidJobTimeoutFail(Dev, EngIx);
        if (LastFence != 0ul) {
          Aborted = 1ul;
        }
      }
      /* 清队列的范围按原因（RkgVidRstKeepQueued）：驱动自己因一个作业排的复位只清正在执行或已判故障的队首，排着的
         作业留下、复位成功之后由第 6 步启动；系统的单引擎复位、整卡复位与慢复位整队清。两种范围下正在写寄存器的那一次
         启动都在范围里（它一定是队首），清队列等它写完才摘作业，因此返回时队列里不会留下在执行的作业 */
      if (KeepQueued == 0u) {
        Aborted += vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, FALSE, D->RstPurgeWhy(Why), NULL);
      } else {
        Aborted += vidJobPurgeSel(Dev, EngIx, 0ul, TRUE, TRUE, FALSE, D->RstPurgeWhy(Why), NULL);
      }
      if (Aborted != 0ul) {
        InterlockedExchangeAdd(&E->VidJobAborted, (LONG)Aborted);
        if (InterlockedCompareExchange(&E->VidAbortLast, 0, 0) != 0) {
          LastFence = (ULONG)InterlockedCompareExchange(&E->VidAbortLast, 0, 0);
        }
      }
      if (Pf != 0u) {
        vidPfReport(Dev, EngIx);
      }
      if (LastAborted != NULL) {
        *LastAborted = LastFence;
      }
      break;
    case RKG_VID_RST_ACT_UNIT:
      St = D->UnitReset(Dev, E);
      Ok = (BOOLEAN)NT_SUCCESS(St);
      break;
    case RKG_VID_RST_ACT_MASK:
      if ((Ok != FALSE) && (D->MaskOn != NULL) && !NT_SUCCESS(D->MaskOn(Dev))) {
        GpuLog('E', "%s (%s): the interrupt mask of the paging groups could not be written back after the reset: page "
               "faults may not be reported until the next power on", D->RstLine, WhyName);
      }
      break;
    case RKG_VID_RST_ACT_SHAD:
      if (Ok != FALSE) {
        RkgVidShadReleaseHeldEng(Dev, (ULONG)EngIx);   /* 没有扣留时是空操作 */
      }
      break;
    case RKG_VID_RST_ACT_UNBLOCK:
      if (Ok == FALSE) {
        /* 单元复位失败：先置"等复位"再清"复位待处理"。第 1 步留下的作业还在队列里，超时（队首赶在工作项之前完成）与
           没有在飞作业的页错误两档此刻"等复位"可能为 0，先清"复位待处理"会让这一段里的推队列把它们启动到没有复位
           成功的单元上；失败分支随后照旧置 1，并把留下的作业按失败补报 */
        InterlockedExchange(&E->VidJobBlocked, 1);
      }
      InterlockedExchange(&E->VidResetAsk, 0);
      if (Ok != FALSE) {
        if (vidJobQueueClear(Dev, EngIx) != FALSE) {
          InterlockedExchange(&E->VidJobBlocked, 0);
        } else {
          GpuLog('W', "%s (%s): the queue is not clear (a job is in flight, or the faulted job is still at the head): "
                 "the waiting-for-reset flag stays set, no job starts until the next reset or power cycle", D->RstLine,
                 WhyName);
        }
      }
      break;
    default:                                       /* RKG_VID_RST_ACT_PUMP */
      if (Ok != FALSE) {
        RkgVidJobResume(Dev, EngIx);
      }
      break;
    }
  }
  if (Ok == FALSE) {
    if (RkgVidRstFailPurgeRest(0u) != 0u) {
      /* 复位失败之后引擎不可用、节点随即停住：队列里剩下的作业（第 1 步留下的，以及复位期间留队的，整队清的复位
         同样会有后者）再也不会启动，必须带错完成——整队清，按失败补报，不报的话进程的等待永不结束。
         "等复位"不在这里清，下面照旧置 1 */
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, FALSE, D->RstPurgeWhy(Why), NULL);
    }
    InterlockedIncrement(&E->VidRecoverFail);
    InterlockedExchange(&E->VidJobBlocked, 1);
    if ((D->FailBreaks != FALSE) && (vidEngBroken(Dev, EngIx) == FALSE)) {
      vidEngMarkBroken(Dev, D);
    }
    if (vidEngBroken(Dev, EngIx) != FALSE) {
      GpuLog('E', "%s (%s) failed: the unit is marked broken until the device restarts (node %u stays stopped; the other "
             "video units are not affected)", D->RstLine, WhyName, Node);
    } else {
      GpuLog('E', "%s (%s) failed 0x%08x: node %u stays stopped (the unit is not marked broken; the next power cycle "
             "retries; the other video units are not affected)", D->RstLine, WhyName, St, Node);
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  /* 复位之后的读数：两组 STATUS 的 bit0 为 1、bit1 与 bit2 为 0 即分页已打开、没有页错误与停顿。中断计数是驱动
     加载以来的累计，与上一次复位完成一行对照可知这一段里 IOMMU 报了多少次页错误（ISR 在页错误时屏蔽该组、不发
     "页错误已处理"，一次故障只报一次） */
  vidRstMmuSnap(Dev, D, &Mmu);
  {
    const ULONG *Isr = (const ULONG *)((const UCHAR *)Dev->Vid + D->IsrOff);

    if (D->MmuSnap != NULL) {
      /* 页错误计数按本单元实有的 IOMMU 组数读（RkgVidRstPfCounts）：一组的单元把计数当两组读会读出数组之外相邻
         成员的值。完成行的前半段（中止的作业数、软硬复位、两组 STATUS 与屏蔽）两组与一组相同，页错误计数只按实有
         的组写：一组写 group 0，两组写 group 0 与 group 1 */
      uint32_t Pfc[RKG_VID_MMU_GROUPS][2];

      RkgVidRstPfCounts((const uint32_t *)((const UCHAR *)Dev->Vid + D->MmuCountOff), D->MmuGroups, Pfc);
      if (D->MmuGroups <= 1u) {
        GpuLog('I', "%s (%s) done: %lu job(s) aborted (last fence %u), soft %ld hard %ld, node %u resumes; after: "
               "iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x; irq isr %lu, page fault read/write "
               "group 0 %lu/%lu", D->RstLine, WhyName, Aborted, LastFence, E->VidRecoverSoft, E->VidRecoverHard,
               Node, Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], *Isr,
               (ULONG)Pfc[0][0], (ULONG)Pfc[0][1]);
      } else {
        GpuLog('I', "%s (%s) done: %lu job(s) aborted (last fence %u), soft %ld hard %ld, node %u resumes; after: "
               "iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x; irq isr %lu, page fault read/write "
               "group 0 %lu/%lu group 1 %lu/%lu", D->RstLine, WhyName, Aborted, LastFence, E->VidRecoverSoft,
               E->VidRecoverHard, Node, Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1],
               *Isr, (ULONG)Pfc[0][0], (ULONG)Pfc[0][1], (ULONG)Pfc[1][0], (ULONG)Pfc[1][1]);
      }
    } else {
      GpuLog('I', "%s (%s) done: %lu job(s) aborted (last fence %u), soft %ld hard %ld, node %u resumes; irq isr %lu",
             D->RstLine, WhyName, Aborted, LastFence, E->VidRecoverSoft, E->VidRecoverHard, Node, *Isr);
    }
  }
  {
    /* VideoEngineReset 事件：上一行完成日志的结构化副本。同一位置（复位成功之后）、同一 IRQL（PASSIVE）、同一组取值
       （软复位与硬复位的累计次数、复位之后两组 STATUS；AV1 没有两组，填"未读到"的 0xFFFFFFFF）；字段由 etw.h 的纯函数填 */
    RKG_ETW_VID_RST Etr;

    RkgEtwVidEngineResetFill(Node, (uint32_t)E->VidRecoverSoft, (uint32_t)E->VidRecoverHard, Mmu.Status[0],
                             Mmu.Status[1], &Etr);
    RkgEtwVideoEngineReset(&Etr);
  }
  RkgVidJobsLog(Dev);                              /* 诊断汇总行：与下电链完成那一行同一份行文 */
  return STATUS_SUCCESS;
}

// 复位体的互斥（按引擎）：本引擎的工作项、单引擎复位、整卡复位与慢复位四条路都会到这里，同一时间只能有一条动这个
//   引擎的寄存器。已有复位在跑时新的请求并进那一次（记一行 W 并计数），不改动作。每个引擎的 VidResetRun 各一份：
//   一个引擎复位期间别的引擎照常接作业。互斥是必要的：系统只保证 DxgkDdiResetFromTimeout 不与别的 DDI 并发，
//   驱动自己排的工作项不在这一保证之内 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/
//   thread-synchronization-and-tdr.md:21、:24]。
static NTSTATUS
vidRecoverGated (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why, PULONG LastAborted)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  RKG_VID_JOB_ENG        *E = &Dev->Vid->Eng[EngIx];
  NTSTATUS                St;

  if (LastAborted != NULL) {
    *LastAborted = 0ul;
  }
  if (D == NULL) {
    return STATUS_SUCCESS;
  }
  if (InterlockedCompareExchange(&E->VidResetRun, 1, 0) != 0) {
    InterlockedIncrement(&E->VidRecoverBusy);
    GpuLog('W', "%s (%s): a reset of this unit is already running (node %u): the new request is merged into it", D->RstLine,
           D->RstWhyName(Why), (ULONG)vidJobNodeOf(Dev, EngIx));
    return STATUS_SUCCESS;
  }
  /* 从这一刻起提交侧与引擎状态都按"复位进行中"处理。四条入口都经由这里，因此每一次复位都在这里置一次；
     vidRstRequest 排进工作项时也置（覆盖 DPC 到工作项开始之间那一段）。复位体的第 5 步清 0。提交入口不取 CtlLock
     （ddi.c 直接调），所以"复位持 CtlLock 期间启动被挡住"并不成立——挡住启动的是这个标志与"等复位"，不是锁。 */
  InterlockedExchange(&E->VidResetAsk, 1);
  St = vidRecoverRun(Dev, EngIx, Why, LastAborted);
  InterlockedExchange(&E->VidRstLastFail, NT_SUCCESS(St) ? 0 : 1);
  InterlockedExchange(&E->VidResetRun, 0);
  return St;
}

// 下电链的"停单元"一段（vdec0、AV1、编码核 0、vdec1 与编码核 1 五个单元同一份；video_hw.c、video_av1_hw.c、
//   video_venc_hw.c、video_vdec1_hw.c 的下电链在关闭分页之前调用，PASSIVE，持 CtlLock）。主线 IOMMU 驱动只在主设备挂起之后才关分页 [参考: ext-src/linux-mainline-video/drivers/
//   iommu/rockchip-iommu.c:1168][参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1331-1338]，厂商
//   驱动在作业结束之后才按需复位单元并下电，作业的映射在这之后才释放 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/
//   video/rockchip/mpp/mpp_common.c:2025-2031][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/
//   mpp_common.c:2061-2071]。次序：
//   1 清本引擎的整队（等"正在写寄存器的那一次启动"写完，被中止的作业按失败上报完成，清"等复位"）；
//   2 清掉了已经启动、还没报完成的队首，或本引擎还有扣留（进程销毁清掉了队首，排的那一次复位因下电而没有执行）时，
//     先做本引擎的单元复位（引擎描述的 UnitReset）：单元可能还在执行那个作业，此时关闭分页，它的访存就不再经过
//     影子页表；没有这两种情形时不复位。
//   返回 RKG_VID_DOWN_IDLE 或 _RESET：调用者关闭分页，成功之后调 RkgVidShadReleaseHeldEng 还本引擎的扣留。
//   返回 RKG_VID_DOWN_FAIL：单元复位失败，单元可能仍在访存——调用者不关闭分页、不下电、不还扣留（描述的 FailBreaks
//   为真时这里标失效，否则由单元复位自己按失败的种类决定）。
ULONG
RkgVidEngPowerDownStop (PGPU_DEVICE Dev, ULONG EngIx, PCSTR Why)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf((uint32_t)EngIx);
  RKG_VID_JOB_ENG        *E;
  BOOLEAN                 Busy = FALSE;
  BOOLEAN                 Held;
  ULONG                   Plan;
  ULONG                   Purged = 0ul;
  uint32_t                Switching;
  uint32_t                BusyNow;
  uint32_t                Purge = RKG_VID_RTPM_DS_PURGE;
  NTSTATUS                St;

  if (D == NULL) {
    return RKG_VID_DOWN_IDLE;
  }
  E = &Dev->Vid->Eng[EngIx];
  Held = RkgVidShadHeldOn(Dev, EngIx);
  /* 运行时电源的切换期间（"切换进行中"为真，本函数在持 CtlLock 的链里被调用）不清本引擎的队列：队列里只有 F1 判定
     之后到达、未启动的作业，它们要跨过这一次下电。VidJobBusy 应为 0；不为 0 说明判定与启动之间
     有漏洞，退回现有的清队列并写一行 E。VideoRtpm 为 0 时这一支与起点逐笔相同 */
  Switching = (InterlockedCompareExchange(&Dev->Vid->RtpmSwitching, 0, 0) != 0) ? 1u : 0u;
  if (Switching != 0u) {
    BusyNow = (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) ? 1u : 0u;
    Plan = RkgVidRtpmDownStop(1u, BusyNow, (Held != FALSE) ? 1u : 0u, &Purge);
    if (BusyNow != 0u) {
      GpuLog('E', "%s: engine %lu (node %u): a job was in flight while the node was being powered off for runtime power "
             "(the judgment and the start of a job race): the queue is cleared and the job is reported failed", Why,
             EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
    }
    if (Purge != RKG_VID_RTPM_DS_KEEP) {
      Purged = vidJobPurgeRun(Dev, (uint32_t)EngIx, 0ull, TRUE, TRUE, Why, &Busy);
    }
  } else {
    Purged = vidJobPurgeRun(Dev, (uint32_t)EngIx, 0ull, TRUE, TRUE, Why, &Busy);
    Plan = RkgVidRtpmDownStop(0u, (Busy != FALSE) ? 1u : 0u, (Held != FALSE) ? 1u : 0u, &Purge);
  }
  if (Plan == RKG_VID_DOWN_IDLE) {
    return RKG_VID_DOWN_IDLE;
  }
  GpuLog('W', "%s: engine %lu (node %u): %s; the unit is reset before its paging is closed (%lu job(s) purged)", Why,
         EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx),
         (Busy != FALSE) ? "the running job was purged" : "a purged job's shadow page table is still held", Purged);
  St = D->UnitReset(Dev, E);
  if (NT_SUCCESS(St)) {
    return RKG_VID_DOWN_RESET;
  }
  InterlockedIncrement(&E->VidRecoverFail);
  InterlockedExchange(&E->VidJobBlocked, 1);
  if ((D->FailBreaks != FALSE) && (vidEngBroken(Dev, (uint32_t)EngIx) == FALSE)) {
    vidEngMarkBroken(Dev, D);
  }
  GpuLog('E', "%s: engine %lu (node %u): the unit reset before closing the paging failed 0x%08x: the paging stays open, "
         "the unit stays powered and its held shadow page tables are kept until the device restarts", Why, EngIx,
         (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx), St);
  return RKG_VID_DOWN_FAIL;
}

// 系统要求的节点复位（ddi.c 的 RkgDxgkResetEngine 在节点表里有单元的节点上经 RkgErResetVideoNode 调用）。恒返回 STATUS_SUCCESS：返回失败会让系统做
//   整卡恢复，而视频是可选功能；复位本身失败时把该引擎标为失效，它的节点不再启动作业。按引擎取"在运行"标志、停止中
//   标志与 VidResetAsk：每个引擎各一份。整卡复位进行中时直接返回成功（那一条自己按引擎复位各单元）。
//   两引擎节点（vdec1 在运行）按节点复位它的全部引擎：视频节点在系统看来是一个节点（引擎序 0），它的两个核各有队列，
//   只复位主引擎会让第二引擎的作业留在一个已经停下、却已被系统认为复位过的节点上。两个引擎按引擎号小的先依次复位
//   （各自的窗口、复位线与 IOMMU 互不依赖），每个引擎的复位体与起点相同；不在运行的那个只清队列、按失败上报（单元
//   写不了寄存器）。单引擎节点与起点逐笔相同。
//   LastAborted（见 RkgVidMcAbortFence）：各引擎在这一次复位里最后中止的栅栏号与节点最后上报完成值的最大。系统在它小于该节点的
//   最后完成值或大于最后提交值时判 0x119（子类型 0xA）；没有中止的作业时应回最后完成值
//   （[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md:88-96]）。
NTSTATUS
RkgVidRecoverEngine (PGPU_DEVICE Dev, ULONG EngIx, ULONG Why, PULONG LastAborted)
{
  RKG_VID_JOB_ENG *E;
  RKG_VID_JOB_ENG *Ei;
  uint32_t     Eng[2];
  uint32_t     N;
  uint32_t     I;
  uint32_t     Abort[2] = { 0u, 0u };
  uint32_t     Master;
  ULONG        Node;
  ULONG        Aborted = 0ul;

  if (LastAborted != NULL) {
    *LastAborted = 0ul;
  }
  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return STATUS_SUCCESS;
  }
  E = &Dev->Vid->Eng[EngIx];
  Node = (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx);
  /* 节点最后上报的完成值存在主引擎的 VidLastFence（report.c 的 RkgReportLastOf 按节点表取主引擎）。调用者给的是主引擎，
     这里仍按节点表取一次：两引擎节点的引擎集合以主引擎为首，按引擎号排序时主引擎也一定在前 */
  Master = RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), Node);
  if (Master >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    Master = (uint32_t)EngIx;
  }
  N = RkgVidMcNodeResetEngines(RkgVidNodeEngines(RkgVidNodeTableGet(Dev), Node), (uint32_t)EngIx, Eng);
  /* 本次复位的中止从 0 数起：上一次复位、进程销毁或下电的清队列留下的栅栏号不算。不清时，这一次没有执行复位体的引擎
     （整卡复位进行中、不在运行而队列为空）会把早已过期的旧值带进 LastAbortedFenceId；栅栏号回绕之后旧值在序上早于
     最后完成值，系统判 0x119 */
  for (I = 0u; I < N; I++) {
    InterlockedExchange(&Dev->Vid->Eng[Eng[I]].VidAbortLast, 0);
  }
  if (N == 1u) {
    /* 单引擎节点：起点的路径逐字不变（先看本引擎是否建立过、在运行、没在下电，取得 CtlLock 之后重查） */
    if ((E->VidRstInit != 0) && (vidEngRunning(Dev, (uint32_t)EngIx) != FALSE) && (E->VidRstStopping == 0)) {
      if ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) {
        /* 整卡复位进行中：它自己会清队列并复位单元，两条路同时动寄存器没有意义 */
        GpuLog('W', "vdec: ResetEngine node %u while an adapter reset is active: the adapter reset owns the video unit",
               Node);
      } else {
        RkgLockAcquire(&Dev->CtlLock);
        if ((vidEngRunning(Dev, (uint32_t)EngIx) != FALSE) && (E->VidRstStopping == 0)) {
          (VOID)vidRecoverGated(Dev, (uint32_t)EngIx, Why, NULL);
        }
        RkgLockRelease(&Dev->CtlLock);
      }
    }
  } else if ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) {
    GpuLog('W', "vdec: ResetEngine node %u while an adapter reset is active: the adapter reset owns the video units",
           Node);
  } else {
    RkgLockAcquire(&Dev->CtlLock);
    GpuLog('W', "vdec: ResetEngine node %u: engine %u and engine %u are reset in turn (system request)", Node, Eng[0],
           Eng[1]);
    for (I = 0u; I < N; I++) {
      Ei = &Dev->Vid->Eng[Eng[I]];
      if (vidEngRunning(Dev, Eng[I]) != FALSE) {
        vidRstEnsure(Dev, Eng[I]);               /* 兜底：计时器与工作项已由各单元的上电链建立，没有建立时在这里补建 */
      }
      if ((Ei->VidRstInit != 0) && (vidEngRunning(Dev, Eng[I]) != FALSE) && (Ei->VidRstStopping == 0)) {
        (VOID)vidRecoverGated(Dev, Eng[I], Why, NULL);
      } else {
        /* 不在运行、正在下电或计时器还没建立：只清它的整队（作业已经没有可能完成），不写寄存器。
           ClearBlocked 为真与整卡复位的"单元不在运行"一支同一做法 */
        (VOID)vidJobPurgeRun(Dev, Eng[I], 0ull, TRUE, TRUE, "system reset (the unit was not running)", NULL);
      }
    }
    RkgLockRelease(&Dev->CtlLock);
  }
  /* 两个引擎在这一次复位里最后中止的栅栏号（入口已清 0，没有中止时为 0、不参与），与节点最后上报的完成值按回绕比较
     取最大 */
  Abort[0] = (uint32_t)InterlockedCompareExchange(&Dev->Vid->Eng[Eng[0]].VidAbortLast, 0, 0);
  if (N == 2u) {
    Abort[1] = (uint32_t)InterlockedCompareExchange(&Dev->Vid->Eng[Eng[1]].VidAbortLast, 0, 0);
  }
  Aborted = (ULONG)RkgVidMcAbortFence(Abort[0], Abort[1],
                                      (uint32_t)InterlockedCompareExchange(&Dev->Vid->Eng[Master].VidLastFence, 0, 0));
  if (LastAborted != NULL) {
    *LastAborted = Aborted;
  }
  return STATUS_SUCCESS;
}

// 整卡复位（ResetFromTimeout 的 ①～④ 之后），按引擎循环：先撤本引擎的计时器；单元在运行时走它自己的复位体
//   （vidRecoverGated，原因 RKG_VID_RST_WHY_ADAPTER：停本引擎的队列、复位本单元、清"等复位"），与单引擎复位是同一个
//   复位体、经同一个 VidResetRun 互斥——本引擎的复位工作项若已经越过 Tdr.Active 的检查正在复位，这一次并进那一次，
//   两条路不会同时写同一个单元；单元不在运行时只清它的队列（作业已经没有可能完成，一并清掉）。扣住的影子页表不在
//   这里还：单元不在运行可能是下电链关闭分页失败之后，那时单元仍可能在按它访存（还页只在复位成功或关闭分页之后）。
//   五个视频引擎互不依赖：vdec0 不在运行时编码核 0 照样复位。不取 CtlLock：整卡复位已经持有 HwGate 独占，再取 CtlLock
//   会与慢复位的次序（CtlLock → HwGate）反序；工作项与 ResetEngine 两条路在整卡复位期间都自行退出（前者取得 CtlLock
//   之后重查"停止中""在运行"与 Tdr.Active，后者看 Tdr.Active）。
//   每个引擎先把 VidRstLastFail 清 0：之后它只记本次窗口里复位体的结果（并进的那一次由正在跑的复位体写），
//   RkgVidTdrRestart 按它决定放不放开"等复位"。
//   运行时电源的切换已由 ResetFromTimeout 在取 HwGate 独占之前经 rtpm_hub.c 的 RkgRtpmHubTdrQuiesce 等过（视频一段是
//   video_rtpm.c 的 RkgVidRtpmTdrWait），这里不再等。
VOID
RkgVidTdrReset (PGPU_DEVICE Dev)
{
  uint32_t EngIx;

  for (EngIx = 0u; EngIx < (uint32_t)RKG_VID_ENGINE_COUNT; EngIx++) {
    vidRstDisarm(Dev, EngIx);
    InterlockedExchange(&Dev->Vid->Eng[EngIx].VidRstLastFail, 0);
    if (RkgVidAdapterPlan((Dev->Vid->Eng[EngIx].VidRstInit != 0) ? 1u : 0u,
                          (vidEngRunning(Dev, EngIx) != FALSE) ? 1u : 0u) == RKG_VID_ADAPTER_RECOVER) {
      (VOID)vidRecoverGated(Dev, EngIx, RKG_VID_RST_WHY_ADAPTER, NULL);
    } else {
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, TRUE, "adapter reset (the unit was not running)", NULL);
    }
  }
}

// 整卡复位的第二条入口（RestartFromTimeout），按引擎循环：窗口期间登记下来的延迟完成按序报掉，然后推队列。不重新
//   上电，也不再复位一次——ResetFromTimeout 已经复位过。每个引擎先清"复位待处理"（窗口里到期的超时可能把它置起，
//   工作项见 Tdr.Active 直接退出、不清它）。整卡复位失败、引擎判死时，在运行的单元同样标为失效并停下它的队列：
//   单元停在哪里不知道，不能再启动任何作业；扣住的影子页表不还（单元可能仍在按它访存），留到下一次下电关闭分页之后
//   或设备重新启动。
VOID
RkgVidTdrRestart (PGPU_DEVICE Dev, BOOLEAN Failed)
{
  uint32_t EngIx;

  for (EngIx = 0u; EngIx < (uint32_t)RKG_VID_ENGINE_COUNT; EngIx++) {
    RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];

    vidRstDisarm(Dev, EngIx);
    InterlockedExchange(&E->VidResetAsk, 0);
    switch (RkgVidRestartPlan((vidEngRunning(Dev, EngIx) != FALSE) ? 1u : 0u, (Failed != FALSE) ? 1u : 0u,
                              (vidEngBroken(Dev, EngIx) != FALSE) ? 1u : 0u,
                              (InterlockedCompareExchange(&E->VidRstLastFail, 0, 0) != 0) ? 1u : 0u)) {
    case RKG_VID_RESTART_PURGE:
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, TRUE, "adapter reset restart (the unit was not running)", NULL);
      break;
    case RKG_VID_RESTART_FAIL:
      if (vidEngBroken(Dev, EngIx) == FALSE) {
        InterlockedIncrement(&E->VidRecoverFail);
        vidEngMarkBroken(Dev, vidEngDescOf(EngIx));
        GpuLog('E', "vdec: engine %lu (node %u): the adapter reset failed: the unit is marked broken until the device "
               "restarts (the queue is stopped and its jobs are reported as failed)", (ULONG)EngIx,
               (ULONG)vidJobNodeOf(Dev, EngIx));
      }
      InterlockedExchange(&E->VidJobBlocked, 1);
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, FALSE, "adapter reset failed", NULL);
      break;
    case RKG_VID_RESTART_KEEP:
      /* 窗口里这个单元的复位失败过（已标失效，或复位体没有完成而单元没有标失效：能否访问判定不通过、空页目录分配
         失败）：单元停在哪里不知道，"等复位"留着，不再启动任何作业；推队列只把登记的延迟完成报掉（"等复位"为 1 时
         推队列不启动作业） */
      RkgVidJobResume(Dev, EngIx);
      break;
    default:                                       /* RKG_VID_RESTART_RESUME */
      InterlockedExchange(&E->VidJobBlocked, 0);   /* 单元已经复位过：窗口期间登记的那些可以按序走完 */
      RkgVidJobResume(Dev, EngIx);
      break;
    }
  }
  /* 运行时电源：整卡复位期间推迟的系统 F0 请求在这里再排一次工作项（Tdr.Active 已在调用点清 0）。没有推迟的请求
     时 Kick 什么都不做 */
  RkgVidRtpmKick(Dev);
}

// 慢复位（原因 7，诊断与验收用）的调用点（reset.c 的 RkgResetRun），按引擎循环：单元在运行时走它自己的复位体，
//   不在运行时只清它的队列（不访问它的寄存器：未上电的单元过不了"能否访问"判定，复位体会写一行假失败并停住节点）。
//   调用者持 CtlLock，因此本入口不取它。
VOID
RkgVidSlowReset (PGPU_DEVICE Dev)
{
  uint32_t EngIx;

  for (EngIx = 0u; EngIx < (uint32_t)RKG_VID_ENGINE_COUNT; EngIx++) {
    vidRstDisarm(Dev, EngIx);
    if (RkgVidAdapterPlan((Dev->Vid->Eng[EngIx].VidRstInit != 0) ? 1u : 0u,
                          (vidEngRunning(Dev, EngIx) != FALSE) ? 1u : 0u) == RKG_VID_ADAPTER_RECOVER) {
      (VOID)vidRecoverGated(Dev, EngIx, RKG_VID_RST_WHY_SLOW, NULL);
    } else {
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, TRUE, "slow reset (the unit was not running)", NULL);
    }
  }
}

// 推一次队列（复位与整卡复位之后调用，PASSIVE）。队列没建过时什么都不做。按引擎：只推指定的那一个。
VOID
RkgVidJobResume (PGPU_DEVICE Dev, ULONG EngIx)
{
  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return;
  }
  if (Dev->Vid->Eng[EngIx].VidJobReady == 0) {
    return;
  }
  vidJobPump(Dev, (uint32_t)EngIx);
}

// 队首正在执行的那个作业已执行的毫秒数（QueryEngineStatus 的 StallMs）。读 T0 时持该引擎的 VidJobLock：
//   作业可能在别的处理器上完成并被释放，指针不能出这一段。没有作业在执行时返回 0。按引擎号取（节点 1 用引擎 0，
//   节点 2 用引擎 1）。
ULONG
RkgVidJobElapsedMsOf (PGPU_DEVICE Dev, ULONG EngIx)
{
  RKG_VID_JOB_ENG *E;
  KIRQL        Irql;
  ULONG64      T0 = 0ull;
  ULONG64      Now;

  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return 0ul;
  }
  E = &Dev->Vid->Eng[EngIx];
  if (E->VidJobReady == 0) {
    return 0ul;
  }
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  if ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) && !IsListEmpty(&E->VidJobs)) {
    T0 = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link)->T0;
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  if (T0 == 0ull) {
    return 0ul;
  }
  Now = GpuNowUs();
  if (Now <= T0) {
    return 0ul;
  }
  return (ULONG)((Now - T0) / 1000ull);
}

// 队首作业的影子页表标识（影子清项之后清 TLB 的判定用，vmmu.c 在持本引擎的 VidJobLock 时调用）：与入队时记下的
//   ShadPa 同一口径，第 2 版的引擎是影子目录的物理地址、AV1 是它的 PTA 页。队列没有初始化（还没有作业的可能）或
//   队列空时返回 0：判定为 IDLE，不清 TLB。只在持本引擎的 VidJobLock 时调用，读的是一个 8 字节字段
ULONG64
RkgVidJobHeadShadPa (PGPU_DEVICE Dev, ULONG EngIx)
{
  RKG_VID_JOB_ENG *E;

  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return 0ull;
  }
  E = &Dev->Vid->Eng[EngIx];
  if (E->VidJobReady == 0 || IsListEmpty(&E->VidJobs)) {
    return 0ull;
  }
  return CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link)->ShadPa;
}

// 指定引擎的复位待处理或正在进行（QueryEngineStatus 按它报该节点不响应；各引擎的推队列各自按自己的那一位不启动
//   作业，提交照常入队，见 RkgVidSubmit 与 vidJobPump）。按引擎号取（节点 1 用引擎 0，节点 2 用引擎 1）。
BOOLEAN
RkgVidResettingOf (PGPU_DEVICE Dev, ULONG EngIx)
{
  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return FALSE;
  }
  return (InterlockedCompareExchange(&Dev->Vid->Eng[EngIx].VidResetAsk, 0, 0) != 0) ? TRUE : FALSE;
}
