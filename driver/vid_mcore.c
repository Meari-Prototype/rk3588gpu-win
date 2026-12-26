// vid_mcore.c：两引擎节点的作业分派、节点上报表与按节点应答，以及视频节点的抢占（VID-ENG-MCORE）——从 vdec.c 拆出。
//   两引擎节点（vdec0 与 vdec1、编码核 0 与编码核 1、RGA3 两核）的作业经 vidMcSubmit 选一个引擎入队，同时按提交次序
//   挂上节点的上报表（video.h 的 RKG_VID_MC_NODE），完成按提交次序上报（vidJobFinishMc）；抢占（RkgVidPreempt，ddi.c
//   的 RkgDxgkPreemptCommand 调）按节点表取引擎、按节点应答。判定的纯函数在 video_mcore_calc.h。锁的次序：引擎的
//   VidJobLock（引擎号小的先）→ 节点的上报表锁 → GPU_DEVICE.ReportLock[节点序]。
//   依据见 docs\video\engine\multicore\design.md。
// 文档：VID-ENG-MCORE、VID-ENG-JOB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "render.h"     // RKG_POOL_TAG
#include "wddmif.h"     // RkgReportCompleted、RkgReportPreempted：按序上报与抢占应答
#include "vid_priv.h"   // vdec 一族之间的原型；经它带入 video_eng.h

// ---- 两引擎节点的分派、上报表与按节点应答（VID-ENG-MCORE，docs\video\engine\multicore\design.md） --------------------
// 判定的纯函数在 video_mcore_calc.h（RkgVidMcPick、RkgVidMcCnt*、绑定表与抢占的模型）；本文件只做取输入、动链表
//   与按结果上报。锁的次序：引擎的 VidJobLock（引擎号小的先）→ 节点的上报表锁（RKG_VID_MC_NODE.Lock）→
//   GPU_DEVICE.ReportLock[节点序]。上报表锁内不写日志、不分配、不调用系统回调以外的函数；ISR 不取这几把锁。

// 节点序 → 主引擎号与第二引擎号，返回"是不是两引擎节点"。单引擎节点（节点表的引擎集合只有主引擎一位）与节点表
//   还没发布、节点 0、越界的节点序都按单引擎处理（主引擎按调用者传入的引擎号）。节点表在一次启动设备之内不变，
//   两引擎与否因此不随单个作业改变
BOOLEAN
vidMcEnginesOf (PGPU_DEVICE Dev, uint32_t NodeOrdinal, uint32_t EngIx, uint32_t *MasterEng, uint32_t *SecondEng)
{
  const RKG_VID_NODE_TABLE *T = RkgVidNodeTableGet(Dev);
  uint32_t Set = RkgVidNodeEngines(T, NodeOrdinal);
  uint32_t Master = EngIx;

  if (Set != 0u) {
    Master = T->Node[NodeOrdinal].EngIx;           // Set 非 0 时 T 一定非 NULL 且节点序有效（RkgVidNodeEngines 的口径）
  }
  if (MasterEng != NULL) {
    *MasterEng = Master;
  }
  if (SecondEng != NULL) {
    *SecondEng = RKG_VID_MC_PICK_NONE;
  }
  return (RkgVidMcSetPair(Set, Master, SecondEng) >= 2u) ? TRUE : FALSE;
}

// 一个引擎的分派入参（诊断行与 RkgVidMcPick 的 Usable/Depth）：五项都是各引擎自己的状态，无锁读快照即可
//   （可用性是分派的参考，不是互斥的判据）。运行时电源的两项在节点的整个下电与上电期间至少有一项为真（下电先置
//   RtpmHold、断电之后置 RtpmOff 再清 RtpmHold；上电先置 RtpmHold、全部单元上电之后才清两项），因此切换期间到达的
//   上下文仍按队列深度在两个引擎之间选。深度是队列里的作业数（正在执行的那一个也在内，见 VidQueueDepth 的说明）
typedef struct _VID_MC_ENG_STATE {
  uint32_t Depth;      // 队列深度（VidQueueDepth 的快照）
  uint32_t Running;    // 1 = 本引擎的单元在运行
  uint32_t Off;        // 1 = 单元由运行时电源关闭（RtpmOff）
  uint32_t Hold;       // 1 = 推队列暂停（RtpmHold）
  uint32_t Broken;     // 1 = 单元已标为失效
  uint32_t ResetAsk;   // 非 0 = 复位待处理或正在进行
  uint32_t Usable;     // 上五项按 RkgVidMcUsable 折算的可用性
} VID_MC_ENG_STATE;

static VOID
vidMcEngStateOf (PGPU_DEVICE Dev, uint32_t EngIx, VID_MC_ENG_STATE *S)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);

  S->Depth = (uint32_t)InterlockedCompareExchange(&Dev->Vid->Eng[EngIx].VidQueueDepth, 0, 0);
  S->Running = (D != NULL && Dev->Vid->Unit[D->PwrUnit].Running != FALSE) ? 1u : 0u;
  S->Off = (uint32_t)InterlockedCompareExchange(&Dev->Vid->Eng[EngIx].RtpmOff, 0, 0);
  S->Hold = (uint32_t)InterlockedCompareExchange(&Dev->Vid->Eng[EngIx].RtpmHold, 0, 0);
  S->Broken = (vidEngBroken(Dev, EngIx) != FALSE) ? 1u : 0u;
  S->ResetAsk = (uint32_t)InterlockedCompareExchange(&Dev->Vid->Eng[EngIx].VidResetAsk, 0, 0);
  S->Usable = RkgVidMcUsable(S->Running, S->Off, S->Hold, S->Broken, S->ResetAsk);
}

// 上报表链表里本上下文最早的一项（绑定表满时的回退判据：链表项自带上下文指针与节点内引擎序）。返回 1 = 找到
static uint32_t
vidMcOrderFindCtx (const RKG_VID_MC_NODE *M, const void *Ctx, uint32_t *Eng)
{
  LIST_ENTRY *L;

  for (L = M->Order.Flink; L != &M->Order; L = L->Flink) {
    const RKG_VID_JOB *J = CONTAINING_RECORD(L, RKG_VID_JOB, OrderLink);

    if (J->Ctx == Ctx) {
      if (Eng != NULL) {
        *Eng = J->McEng;
      }
      return 1u;
    }
  }
  return 0u;
}

// 表里已有结果、还没上报的项数（一轮上报之后统计，OrderHeldMax 的口径）
static uint32_t
vidMcHeldNow (const RKG_VID_MC_NODE *M)
{
  LIST_ENTRY *L;
  uint32_t    N = 0u;

  for (L = M->Order.Flink; L != &M->Order; L = L->Flink) {
    if (CONTAINING_RECORD(L, RKG_VID_JOB, OrderLink)->McState != RKG_VID_MC_ST_NONE) {
      N++;
    }
  }
  return N;
}

// 判定结果 → 上报表的结果栏（RKG_VID_JOB_* 与 RKG_VID_MC_ST_* 的同一张映射；其余取值按失败）
static uint32_t
vidMcStateOfVerdict (uint32_t Verdict)
{
  switch (Verdict) {
  case RKG_VID_JOB_DONE:    return RKG_VID_MC_ST_DONE;
  case RKG_VID_JOB_TIMEOUT: return RKG_VID_MC_ST_TIMEOUT;
  case RKG_VID_JOB_FAULT:   return RKG_VID_MC_ST_FAULT;
  default:                  return RKG_VID_MC_ST_FAIL;
  }
}

// 推迟中的页错误扫描：节点的两个引擎里有页错误现场等着上报、且它的肇事栅栏号已不高于该节点最后上报的完成值
//   （主引擎的 VidLastFence，两引擎节点共用同一个值）时，把引擎号与栅栏号记给出参（至多两个引擎），由调用者在
//   放开上报表锁之后补报（vidPfReport 写日志，上报表锁内不写）。纯判据是 video_mcore_calc.h 的 RkgVidMcPfReady
static VOID
vidMcPfScan (PGPU_DEVICE Dev, uint32_t MasterEng, uint32_t SecondEng, uint32_t *PfEng, UINT *PfFence, uint32_t *PfN)
{
  const uint32_t Eng[2] = { MasterEng, SecondEng };
  uint32_t       Last = (uint32_t)InterlockedCompareExchange(&Dev->Vid->Eng[MasterEng].VidLastFence, 0, 0);
  uint32_t       I;

  for (I = 0u; I < 2u; I++) {
    RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[Eng[I]];

    if (InterlockedCompareExchange(&E->VidPfPending, 0, 0) != 0 &&
        RkgVidMcPfReady((uint32_t)E->VidPfFence, Last) != 0u) {
      PfEng[*PfN] = Eng[I];
      PfFence[*PfN] = E->VidPfFence;
      (*PfN)++;
    }
  }
}

// 分派诊断行的限次（每个两引擎节点前这么多次提交各写一行，之后只走计数）：板上的两核判据只有四个计数
//   （VIDEO_STATE 的 Rg0Start、Rg1Start、Rg1Node 与 RgMcPairStart），"核 1 没有启动"分不清"驱动没把核 1
//   放进可用集合"与"两个引擎都空闲、没有可分的排队作业"——两句话要靠这一行的深度与可用性分出来
//   （board-checks.psd1 的 rga3-idle 按 info.dispatch 收它）
#define RKG_VID_MC_LOG_FIRST  8

// 一次两引擎节点的分派写一行（前 RKG_VID_MC_LOG_FIRST 次；调用者在放掉上报表锁之后调用，锁内不写日志）：
//   两个引擎的队列深度、可用性与可用性的五项输入，以及这次选中的节点内引擎序与原因档（RkgVidMcPickWhy）。
//   作业的提交不是完成路径，可以在这里写日志（PASSIVE）
static VOID
vidMcDispatchLog (PGPU_DEVICE Dev, RKG_VID_MC_NODE *M, uint32_t Node, uint32_t MasterEng, uint32_t SecondEng,
                  uint32_t Inflight, const VID_MC_ENG_STATE St[2], uint32_t Picked, uint32_t Why)
{
  LONG Nth = InterlockedIncrement(&M->DbgShown);

  UNREFERENCED_PARAMETER(Dev);
  if (Nth > (LONG)RKG_VID_MC_LOG_FIRST) {
    return;
  }
  GpuLog('I', "vdec: node %u dispatch %ld: master engine %u depth %u usable %u (running %u off %u hold %u broken %u "
         "reset %u), second engine %u depth %u usable %u (running %u off %u hold %u broken %u reset %u), context in "
         "flight %u -> node engine %u (%s; the first %u submissions of this node are written like this, then only "
         "counted)",
         Node, Nth, MasterEng, St[0].Depth, St[0].Usable, St[0].Running, St[0].Off, St[0].Hold, St[0].Broken,
         St[0].ResetAsk, SecondEng, St[1].Depth, St[1].Usable, St[1].Running, St[1].Off, St[1].Hold, St[1].Broken,
         St[1].ResetAsk, Inflight, Picked, RkgVidMcPickWhyText(Why), (uint32_t)RKG_VID_MC_LOG_FIRST);
}

// 两引擎节点的提交分派与登记（RkgVidSubmit 的选引擎段）。同一把上报表锁里：查上下文的绑定（绑定表满时按上报表
//   链表回退）、按 RkgVidMcPick 选引擎、登记上下文的在途数、把作业按提交次序登记进上报表——选引擎与登记必须在
//   同一把锁内完成，否则两个线程同时提交同一上下文可能各选一个引擎；登记按链表尾追加保证表内是提交次序。
//   单引擎节点（集合只有主引擎一位）原样返回主引擎号、不登记：提交、上报与抢占走起点的直接路径。
//   没有可用的引擎（两个都不能接作业、已失效或正在复位）时进主引擎，按起点"引擎不可用"的现有路径处理（泵拒绝
//   启动并写原因行）。由运行时电源关着的引擎算可用（vidMcEngStateOf 的 Usable）：作业留在它的队列里，节点回到
//   F0 时启动。
//   返回选中的引擎号
uint32_t
vidMcSubmit (PGPU_DEVICE Dev, uint32_t NodeOrdinal, uint32_t MasterEng, RKG_VID_JOB *J)
{
  RKG_VID_MC_NODE *M = &Dev->Vid->McNode[NodeOrdinal];
  VID_MC_ENG_STATE St[2];
  uint32_t  SecondEng;
  uint32_t  Depth[2];
  uint32_t  Usable[2];
  uint32_t  EngOrder = 0u;
  uint32_t  Inflight = 0u;
  uint32_t  Why = RKG_VID_MC_WHY_NONE;
  KIRQL     Irql;

  J->McReg = 0u;
  J->McState = RKG_VID_MC_ST_NONE;
  J->McEng = 0u;
  if (vidMcEnginesOf(Dev, NodeOrdinal, MasterEng, NULL, &SecondEng) == FALSE) {
    return MasterEng;                              // 单引擎节点：起点路径
  }
  if (M->Ready == 0) {
    return MasterEng;                              // 防御：锁还没初始化（RkgVidJobInit 先于一切提交，到不了这里）
  }
  KeAcquireSpinLock(&M->Lock, &Irql);
  if (RkgVidMcCtxBound(&M->Ctx, J->Ctx, &EngOrder) == 0u) {
    if (vidMcOrderFindCtx(M, J->Ctx, &EngOrder) != 0u) {
      Inflight = 1u;                               // 绑定表满：按上报表链表回退，链表项自带上下文与引擎序
    }
  } else {
    Inflight = 1u;                                 // 有在途作业：进它绑定着的引擎（Pick 原样返回它）
  }
  vidMcEngStateOf(Dev, MasterEng, &St[0]);
  vidMcEngStateOf(Dev, SecondEng, &St[1]);
  Depth[0] = St[0].Depth;
  Depth[1] = St[1].Depth;
  Usable[0] = St[0].Usable;
  Usable[1] = St[1].Usable;
  EngOrder = RkgVidMcPick(Inflight, EngOrder, Depth, Usable);
  Why = RkgVidMcPickWhy(Inflight, EngOrder, Depth, Usable);
  if (EngOrder == RKG_VID_MC_PICK_NONE) {
    EngOrder = 0u;                                 // 没有可用的引擎：进主引擎，按"引擎不可用"的现有路径处理
  }
  (VOID)RkgVidMcCtxBind(&M->Ctx, J->Ctx, EngOrder); // 表满时没有登记：此后按链表回退找绑定，正确性不依赖本表
  J->McEng = EngOrder;
  InsertTailList(&M->Order, &J->OrderLink);
  M->Count++;
  RkgVidMcCntReg(&M->Cnt, (uint32_t)M->Count);
  J->McReg = 1u;
  KeReleaseSpinLock(&M->Lock, Irql);
  vidMcDispatchLog(Dev, M, NodeOrdinal, MasterEng, SecondEng, Inflight, St, EngOrder, Why);
  return (EngOrder == 0u) ? MasterEng : SecondEng;
}

// 两引擎节点的提交在登记之后回退（RkgVidSubmit 的分页拒绝路径：拒绝返回 STATUS_INVALID_PARAMETER、不登记完成）：
//   从上报表摘出本作业、上下文的在途数减一。作业的释放由调用者做
VOID
vidMcSubmitAbort (PGPU_DEVICE Dev, uint32_t NodeOrdinal, RKG_VID_JOB *J)
{
  RKG_VID_MC_NODE *M = &Dev->Vid->McNode[NodeOrdinal];
  KIRQL     Irql;

  if (J->McReg == 0u) {
    return;
  }
  KeAcquireSpinLock(&M->Lock, &Irql);
  RemoveEntryList(&J->OrderLink);
  M->Count--;
  RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
  J->McReg = 0u;
  KeReleaseSpinLock(&M->Lock, Irql);
}

// 清队列里不补报的作业（进程销毁时不在队首连续段里的那些：不报完成、只释放）也要离开节点的上报表——它们不会再
//   有完成判定，留在表里就是悬挂项。调用点在 vidJobPurgeRun 处理摘出链表的循环里，此刻没有持引擎的 VidJobLock
VOID
vidMcOrderDrop (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J)
{
  RKG_VID_MC_NODE *M;
  KIRQL     Irql;

  if (J->McReg == 0u) {
    return;
  }
  M = &Dev->Vid->McNode[vidJobNodeOf(Dev, EngIx)];
  KeAcquireSpinLock(&M->Lock, &Irql);
  RemoveEntryList(&J->OrderLink);
  M->Count--;
  RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
  J->McReg = 0u;
  KeReleaseSpinLock(&M->Lock, Irql);
}

// 应答抢占时记下被撤回的栅栏号区间（调用者持 M->Lock，与清 Ask 同一段临界区）：下界是应答的抢占栅栏号，上界是
//   表里不小于它的最大栅栏号（没有时是下界减一 = 空区间）；已记下的区间并进来——上一次应答之后还没有处置的项
//   仍被它盖着。区间一经写下不再缩小：上报与清队列按它跳过被撤回的提交（判定是 video_mcore_calc.h 的
//   RkgVidMcPreemptFence），重提交的新栅栏号大于上界、照常处理
static VOID
vidMcPreemptNoteLocked (RKG_VID_MC_NODE *M, uint32_t AskFence)
{
  LIST_ENTRY *L;
  uint32_t First = AskFence;
  uint32_t Last = AskFence - 1u;

  if ((uint32_t)M->PreemptFirst != RKG_VID_MC_PREEMPT_NONE) {
    if ((int32_t)((uint32_t)M->PreemptFirst - First) < 0) {
      First = (uint32_t)M->PreemptFirst;
    }
    if ((int32_t)((uint32_t)M->PreemptLast - Last) > 0) {
      Last = (uint32_t)M->PreemptLast;
    }
  }
  for (L = M->Order.Flink; L != &M->Order; L = L->Flink) {
    uint32_t F = CONTAINING_RECORD(L, RKG_VID_JOB, OrderLink)->FenceId;

    if ((int32_t)(F - First) >= 0 && (int32_t)(F - Last) > 0) {
      Last = F;
    }
  }
  M->PreemptFirst = (LONG)First;
  M->PreemptLast = (LONG)Last;
}

// 被抢占应答撤回的作业数（诊断出参）与释放行的限次
static volatile LONG vidMcPreemptDrop;
static volatile LONG vidMcPreemptShown;
#define RKG_VID_MC_PREEMPT_DROP_LOG_FIRST  8

// 被撤回的作业释放时写一行（限次）：系统已没有这个栅栏号的待处理记录，报它的完成会判 0x119（子类型 1），所以
//   不报完成、直接释放；它由系统重新提交（新的、更大的栅栏号）再进来。上报表锁内不写日志，调用点在放锁之后
VOID
vidMcPreemptDropLog (uint32_t Node, uint32_t Fence, uint32_t First, uint32_t Last)
{
  InterlockedIncrement(&vidMcPreemptDrop);
  if (InterlockedIncrement(&vidMcPreemptShown) <= RKG_VID_MC_PREEMPT_DROP_LOG_FIRST) {
    GpuLog('W', "vdec: fence %u on node %u is dropped without a completion: the answered preemption (fence %u, up to "
           "%u) withdrew it; it comes back resubmitted with a new fence", Fence, Node, First, Last);
  }
}

// 节点计数 PairStart：本引擎开始执行队首作业时另一引擎有作业正在执行（两核在跑的证明；单引擎节点不加）。
//   启动成功之后调用（vidJobPump 写出启动位并放掉"正在启动"计数的那一步），此刻没有持任何锁：取上报表锁计数
VOID
vidMcCntStart (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_MC_NODE *M;
  uint32_t  MasterEng;
  uint32_t  SecondEng;
  uint32_t  Node = vidJobNodeOf(Dev, EngIx);
  KIRQL     Irql;

  if (vidMcEnginesOf(Dev, Node, EngIx, &MasterEng, &SecondEng) == FALSE) {
    return;
  }
  M = &Dev->Vid->McNode[Node];
  if (M->Ready == 0) {
    return;
  }
  KeAcquireSpinLock(&M->Lock, &Irql);
  RkgVidMcCntStart(&M->Cnt,
                   (InterlockedCompareExchange(&Dev->Vid->Eng[SecondEng].VidJobBusy, 0, 0) != 0) ? 1u : 0u);
  KeReleaseSpinLock(&M->Lock, Irql);
}

// 应答抢占时从队列摘下的、还没有开始的作业（锁内摘下，锁外上报 DMA_PREEMPTED 之后释放）。作业经 RKG_VID_JOB.Link
//   挂在 Jobs 上：从引擎队列摘下的作业此刻已离开队列，两引擎节点的暂存项此前已离开引擎队列，Link 都空着
typedef struct _VID_PREEMPT_TAKE {
  LIST_ENTRY Jobs;
  UINT       AskFence;    // 应答的抢占栅栏号
  uint32_t   N;           // 摘下的作业数
  UINT       First;       // 摘下的作业里最小的栅栏号（N 为 0 时为 0）
  UINT       Last;        // 最大的栅栏号
} VID_PREEMPT_TAKE;

// 应答行的限次：前这么多次应答写整行，之后只计数（VidPreemptDone、VidPreemptDropped）
#define RKG_VID_PREEMPT_LOG_FIRST  16

static VOID
vidPreemptTakeInit (VID_PREEMPT_TAKE *T)
{
  InitializeListHead(&T->Jobs);
  T->AskFence = 0u;
  T->N = 0u;
  T->First = 0u;
  T->Last = 0u;
}

// 把一个摘下的作业记进 T（调用者持着它所在队列的锁，作业已离开引擎队列与上报表）
static VOID
vidPreemptTakeAdd (VID_PREEMPT_TAKE *T, RKG_VID_JOB *J)
{
  if ((T->N == 0u) || ((int32_t)(J->FenceId - T->First) < 0)) {
    T->First = J->FenceId;
  }
  if ((T->N == 0u) || ((int32_t)(J->FenceId - T->Last) > 0)) {
    T->Last = J->FenceId;
  }
  T->N++;
  InsertTailList(&T->Jobs, &J->Link);
}

// 应答的收尾（不持任何锁）：先上报 DMA_PREEMPTED（载荷的最后完成值由上报器在该节点的上报锁内取），再写一行、
//   释放摘下的作业。被摘下的作业不报完成：系统把它们当作已被抢占，以新的栅栏号重新提交。CntEng 是记应答计数的
//   引擎（单引擎节点是本引擎，两引擎节点是主引擎）
static VOID
vidPreemptAnswerDone (PGPU_DEVICE Dev, UINT Node, uint32_t CntEng, VID_PREEMPT_TAKE *T)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[CntEng];
  UINT             Last = 0u;
  LONG             Nth;

  (VOID)RkgReportPreempted(Dev, Node, T->AskFence, &Last);
  Nth = InterlockedIncrement(&E->VidPreemptDone);
  InterlockedAdd(&E->VidPreemptDropped, (LONG)T->N);
  if (Nth <= RKG_VID_PREEMPT_LOG_FIRST) {
    GpuLog('D', "vdec: preempt fence %u on node %u answered: DMA_PREEMPTED, last completed %u; %u job(s) not yet "
           "started dropped without a completion (first fence %u, last fence %u), the system resubmits them with new "
           "fences (answer %ld, %ld job(s) dropped so far; later answers are only counted)", T->AskFence, Node, Last,
           T->N, T->First, T->Last, Nth, (LONG)InterlockedCompareExchange(&E->VidPreemptDropped, 0, 0));
  }
  while (!IsListEmpty(&T->Jobs)) {
    RKG_VID_JOB *J = CONTAINING_RECORD(T->Jobs.Flink, RKG_VID_JOB, Link);

    RemoveEntryList(&J->Link);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
  }
}

// 单引擎节点：按 RkgVidPreemptPlan 判一次（调用者持 E->VidJobLock）。判为应答时在同一段锁里清请求、把队列里的作业
//   全部摘进 T（此刻没有在执行的作业，队列里的都还没有开始）。返回 RKG_VID_PRE_*
static uint32_t
vidJobPreemptTakeLocked (RKG_VID_JOB_ENG *E, VID_PREEMPT_TAKE *T)
{
  RKG_VID_PRE_PLAN P;
  uint32_t         Busy;
  uint32_t         Depth;

  Busy = ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) ||
          (InterlockedCompareExchange(&E->VidReportHold, 0, 0) != 0)) ? 1u : 0u;
  Depth = (uint32_t)InterlockedCompareExchange(&E->VidQueueDepth, 0, 0);
  (VOID)RkgVidPreemptPlan((InterlockedCompareExchange(&E->VidPreemptAsk, 0, 0) != 0) ? 1u : 0u, Busy,
                          (InterlockedCompareExchange(&E->VidJobBlocked, 0, 0) != 0) ? 1u : 0u,
                          ((Busy != 0u) && (Depth != 0u)) ? (Depth - 1u) : Depth, &P);
  if (P.Answer != 0u) {
    T->AskFence = (UINT)InterlockedExchange(&E->VidPreemptFence, 0);
    InterlockedExchange(&E->VidPreemptAsk, 0);
    while (!IsListEmpty(&E->VidJobs)) {
      RKG_VID_JOB *J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);

      RemoveEntryList(&J->Link);
      InterlockedDecrement(&E->VidQueueDepth);
      vidPreemptTakeAdd(T, J);
    }
  }
  return P.Act;
}

// 两引擎节点：把一个引擎队列里的作业全部摘进 T，并移出节点的上报表（调用者持两个引擎的 VidJobLock 与 M->Lock）
static VOID
vidMcPreemptTakeEngLocked (PGPU_DEVICE Dev, RKG_VID_MC_NODE *M, uint32_t EngIx, VID_PREEMPT_TAKE *T)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];

  while (!IsListEmpty(&E->VidJobs)) {
    RKG_VID_JOB *J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);

    RemoveEntryList(&J->Link);
    InterlockedDecrement(&E->VidQueueDepth);
    if (J->McReg != 0u) {
      RemoveEntryList(&J->OrderLink);
      M->Count--;
      RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
      J->McReg = 0u;
    }
    vidPreemptTakeAdd(T, J);
  }
}

// 两引擎节点：上报表里已有结果、还没有上报的暂存项也摘进 T（调用者持 M->Lock）。两个引擎都空闲、也没有出队待报的
//   作业时，暂存项一定排在一个没有结果的项之后，而那一项只能是还没有开始的作业：它被摘下、不报完成，暂存项的完成
//   就不再连续，按提交次序报不出去，只能与它一起撤回。系统重新提交时它再执行一次（同一帧的解码结果相同）
static VOID
vidMcPreemptTakeHeldLocked (RKG_VID_MC_NODE *M, VID_PREEMPT_TAKE *T)
{
  LIST_ENTRY *L = M->Order.Flink;

  while (L != &M->Order) {
    RKG_VID_JOB *J = CONTAINING_RECORD(L, RKG_VID_JOB, OrderLink);

    L = L->Flink;
    if (J->McState == RKG_VID_MC_ST_NONE) {
      continue;
    }
    RemoveEntryList(&J->OrderLink);
    M->Count--;
    RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
    J->McReg = 0u;
    vidPreemptTakeAdd(T, J);
  }
}

// 两引擎节点按 RkgVidPreemptPlan 判一次，能应答就应答（调用者不持任何锁）。两个引擎的 VidJobLock（引擎号小的先）与
//   节点的上报表锁都持有时判定：Busy 是任一引擎有作业在执行或有出队待报的作业，WaitReset 是任一引擎在等复位，
//   NotStarted 是两个队列的作业数加暂存项数。只有一个引擎空闲时不应答：系统会认为节点已停，而另一引擎还在写内存。
//   判为应答时在同一段临界区里清请求、记下撤回的栅栏号区间（vidMcPreemptNoteLocked：此后到达上报段的被撤回项不报
//   完成）、摘下两个队列与暂存项；上报与释放在放锁之后。返回 TRUE = 本次应答了
static BOOLEAN
vidMcPreemptTry (PGPU_DEVICE Dev, UINT Node, uint32_t MasterEng, uint32_t SecondEng)
{
  RKG_VID_MC_NODE *M = &Dev->Vid->McNode[Node];
  uint32_t         Lo = (MasterEng < SecondEng) ? MasterEng : SecondEng;
  uint32_t         Hi = (MasterEng < SecondEng) ? SecondEng : MasterEng;
  RKG_VID_JOB_ENG *A = &Dev->Vid->Eng[Lo];
  RKG_VID_JOB_ENG *B = &Dev->Vid->Eng[Hi];
  VID_PREEMPT_TAKE T;
  RKG_VID_PRE_PLAN P;
  KIRQL            Irql0;
  KIRQL            Irql1;
  KIRQL            Irql2;
  uint32_t         Busy;
  uint32_t         Wait;

  if (M->Ready == 0) {
    return FALSE;                                  // 防御：锁还没初始化（RkgVidJobInit 先于一切提交与抢占）
  }
  vidPreemptTakeInit(&T);
  KeAcquireSpinLock(&A->VidJobLock, &Irql0);
  KeAcquireSpinLock(&B->VidJobLock, &Irql1);
  KeAcquireSpinLock(&M->Lock, &Irql2);
  Busy = ((InterlockedCompareExchange(&A->VidJobBusy, 0, 0) != 0) ||
          (InterlockedCompareExchange(&B->VidJobBusy, 0, 0) != 0) ||
          (InterlockedCompareExchange(&A->VidReportHold, 0, 0) != 0) ||
          (InterlockedCompareExchange(&B->VidReportHold, 0, 0) != 0)) ? 1u : 0u;
  Wait = ((InterlockedCompareExchange(&A->VidJobBlocked, 0, 0) != 0) ||
          (InterlockedCompareExchange(&B->VidJobBlocked, 0, 0) != 0)) ? 1u : 0u;
  (VOID)RkgVidPreemptPlan((M->Ask != 0) ? 1u : 0u, Busy, Wait,
                          (uint32_t)InterlockedCompareExchange(&A->VidQueueDepth, 0, 0) +
                          (uint32_t)InterlockedCompareExchange(&B->VidQueueDepth, 0, 0) + vidMcHeldNow(M), &P);
  if (P.Answer != 0u) {
    T.AskFence = (UINT)M->AskFence;
    M->Ask = 0;
    M->AskFence = 0;
    vidMcPreemptNoteLocked(M, (uint32_t)T.AskFence);
    vidMcPreemptTakeEngLocked(Dev, M, Lo, &T);
    vidMcPreemptTakeEngLocked(Dev, M, Hi, &T);
    vidMcPreemptTakeHeldLocked(M, &T);
  }
  KeReleaseSpinLock(&M->Lock, Irql2);
  KeReleaseSpinLock(&B->VidJobLock, Irql1);
  KeReleaseSpinLock(&A->VidJobLock, Irql0);
  if (P.Answer == 0u) {
    return FALSE;
  }
  vidPreemptAnswerDone(Dev, Node, MasterEng, &T);
  return TRUE;
}

// 有等着的抢占请求时按 RkgVidPreemptPlan 判一次、能应答就应答（调用者不持任何锁）。作业上报完成之后（vidJobFinish）、
//   清队列之后、推队列时（vidJobPump）与收到请求时（RkgVidPreempt）都调用它：应答只在"没有作业在执行、也没有出队
//   待报的作业"时发生，因此应答之前出队的作业都已报出完成；应答时还没有开始的作业从队列摘下、释放、不报完成。
//   单引擎节点的请求记在本引擎上，两引擎节点的请求记在节点上（vidMcPreemptTry）。返回 TRUE = 本次应答了
BOOLEAN
vidJobAnswerPreempt (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  UINT             Node = vidJobNodeOf(Dev, EngIx);
  uint32_t         MasterEng;
  uint32_t         SecondEng;
  VID_PREEMPT_TAKE T;
  KIRQL            Irql;
  uint32_t         Act;

  if (vidMcEnginesOf(Dev, Node, EngIx, &MasterEng, &SecondEng) != FALSE) {
    return vidMcPreemptTry(Dev, Node, MasterEng, SecondEng);
  }
  if (InterlockedCompareExchange(&E->VidPreemptAsk, 0, 0) == 0) {
    return FALSE;                                  // 没有等着的请求（快速路径；有请求时在锁内再判一次）
  }
  vidPreemptTakeInit(&T);
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  Act = vidJobPreemptTakeLocked(E, &T);
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  if (Act != RKG_VID_PRE_ANSWER) {
    return FALSE;
  }
  vidPreemptAnswerDone(Dev, Node, EngIx, &T);
  return TRUE;
}

// 两引擎节点的完成上报（vidJobFinish 的上报段；单引擎节点走 vidJobFinish 的原有路径）。调用者已独占 J（引擎队列
//   里已摘出）且不持任何锁。上报表锁内：标结果、从表头起把连续的、已有结果的作业依次上报并移出（后完成的作业
//   在它之前的作业上报时跟着报出；遇到没有结果的即停——它可能正在另一引擎上执行，也可能是等复位的故障作业）。
//   上报的系统回调在锁内，日志与作业的释放在锁外。按节点的抢占请求由调用者 vidJobFinish 在本函数
//   返回、出队待报计数减一之后应答（vidJobAnswerPreempt）。
//   页错误上报的推迟：故障作业不在这里报——它按现行做法等复位，复位清队列按失败上报它的完成；肇事栅栏号高于该
//   节点最后上报值时 vidPfReport 自己推迟（先报故障栅栏号会使系统认为更小的栅栏号也已结束）。本函数每按序报出
//   一项完成就查一次两个引擎的推迟现场，可报的记下来在放锁之后补报（先完成、后页错误的次序由此保持）
//   抢占应答撤回的提交不在这里报：应答（DMA_PREEMPTED）之后系统已把栅栏号在撤回区间里、还没有报出完成的提交
//   撤回，重提交会带着新的、更大的栅栏号再来；再报被撤回的栅栏号，系统一侧没有它的待处理记录，判 0x119
//   （子类型 1）。判定是 RkgVidMcPreemptFence（与应答写区间在同一把锁里，两边有全序）；被撤回的项摘出后不报
//   完成、放锁之后释放
VOID
vidJobFinishMc (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J, uint32_t Verdict)
{
  RKG_VID_MC_NODE   *M;
  uint32_t  MasterEng;
  uint32_t  SecondEng;
  uint32_t  Node = vidJobNodeOf(Dev, EngIx);
  LIST_ENTRY   Done;
  LIST_ENTRY   Withdrawn;
  RKG_VID_JOB *H;
  KIRQL        Irql;
  uint32_t     PfEng[2];
  UINT         PfFence[2];
  uint32_t     PfN = 0u;
  uint32_t     I;
  uint32_t     WLast = 0u;

  if (vidMcEnginesOf(Dev, Node, EngIx, &MasterEng, &SecondEng) == FALSE) {
    /* 不该到这里：登记时本节点是两引擎，节点表在一次启动设备之内不变。防御按单引擎收尾，但要先把本作业从上报表
       摘出，不留悬挂项 */
    M = &Dev->Vid->McNode[Node];
    if (M->Ready != 0) {
      KeAcquireSpinLock(&M->Lock, &Irql);
      if (J->McReg != 0u) {
        RemoveEntryList(&J->OrderLink);
        M->Count--;
        RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
        J->McReg = 0u;
      }
      KeReleaseSpinLock(&M->Lock, Irql);
    }
    (VOID)RkgReportCompleted(Dev, Node, J->FenceId);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
    return;
  }
  M = &Dev->Vid->McNode[Node];
  InitializeListHead(&Done);
  InitializeListHead(&Withdrawn);
  KeAcquireSpinLock(&M->Lock, &Irql);
  if (RkgVidMcPreemptFence(J->FenceId, (uint32_t)M->PreemptFirst, (uint32_t)M->PreemptLast) != 0u) {
    /* 本作业已被应答的抢占撤回：不报完成，摘出后释放（放锁之后） */
    RemoveEntryList(&J->OrderLink);
    M->Count--;
    RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
    J->McReg = 0u;
    I = (uint32_t)M->PreemptFirst;                  // 放锁之后写日志用（此刻还在锁内，拷出区间）
    WLast = (uint32_t)M->PreemptLast;
    H = NULL;
    KeReleaseSpinLock(&M->Lock, Irql);
    vidMcPreemptDropLog(Node, J->FenceId, I, WLast);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
    return;
  }
  J->McState = vidMcStateOfVerdict(Verdict);       // 结果栏一经标定不回"没有结果"
  if (M->Order.Flink != &J->OrderLink) {
    RkgVidMcCntFinish(&M->Cnt, 0u);                // 不是表头：结果暂存，计一次
  }
  while (!IsListEmpty(&M->Order)) {
    H = CONTAINING_RECORD(M->Order.Flink, RKG_VID_JOB, OrderLink);
    if (H->McState == RKG_VID_MC_ST_NONE) {
      break;                                       // 表头还没有结果：即停，后面的作业暂存
    }
    if (RkgVidMcPreemptFence(H->FenceId, (uint32_t)M->PreemptFirst, (uint32_t)M->PreemptLast) != 0u) {
      /* 已被应答的抢占撤回：不报完成，摘出收集（放锁之后释放） */
      RemoveEntryList(&H->OrderLink);
      M->Count--;
      RkgVidMcCtxRelease(&M->Ctx, H->Ctx);
      H->McReg = 0u;
      InsertTailList(&Withdrawn, &H->OrderLink);
      continue;
    }
    RemoveEntryList(&H->OrderLink);
    M->Count--;
    RkgVidMcCtxRelease(&M->Ctx, H->Ctx);           // 上下文的在途数在移出时减一
    InsertTailList(&Done, &H->OrderLink);          // 收集：作业的释放在锁外
    (VOID)RkgReportCompleted(Dev, Node, H->FenceId);   // 系统回调，锁内允许
    vidMcPfScan(Dev, MasterEng, SecondEng, PfEng, PfFence, &PfN);
  }
  RkgVidMcCntReported(&M->Cnt, vidMcHeldNow(M));   // 一轮上报之后统计暂存最大值
  I = (uint32_t)M->PreemptFirst;                  // 撤回项的日志在放锁之后写（此刻还在锁内，拷出区间）
  WLast = (uint32_t)M->PreemptLast;
  H = NULL;
  KeReleaseSpinLock(&M->Lock, Irql);
  while (!IsListEmpty(&Done)) {                    // 已上报的作业此刻释放（上报表锁内不释放）
    H = CONTAINING_RECORD(Done.Flink, RKG_VID_JOB, OrderLink);
    RemoveEntryList(&H->OrderLink);
    ExFreePoolWithTag(H, RKG_POOL_TAG);
  }
  while (!IsListEmpty(&Withdrawn)) {               // 被撤回的作业不报完成，释放并写一行
    H = CONTAINING_RECORD(Withdrawn.Flink, RKG_VID_JOB, OrderLink);
    RemoveEntryList(&H->OrderLink);
    vidMcPreemptDropLog(Node, H->FenceId, I, WLast);
    ExFreePoolWithTag(H, RKG_POOL_TAG);
  }
  for (I = 0u; I < PfN; I++) {
    vidPfReport(Dev, PfEng[I]);                    // 推迟的页错误：先完成、后页错误（重复上报由 VidPfPending 挡住）
  }
}


// 视频节点的抢占（ddi.c 的 RkgDxgkPreemptCommand 在节点表里有单元的节点上调用）：按节点表取引擎。视频单元没有能
//   中途停下的机制：一帧一旦开始就是不可分割的。请求先记下（单引擎节点记在该引擎的 VidPreemptAsk，两引擎节点在
//   两个引擎的 VidJobLock 内取节点的上报表锁记在 RKG_VID_MC_NODE.Ask），再按 RkgVidPreemptPlan 判一次
//   （vidJobAnswerPreempt）：没有作业在执行时当场应答，并把还没有开始的作业摘下、释放、不报完成；有作业在执行时
//   等它结束——作业的上报（vidJobFinish）与推队列（vidJobPump）都会再判。请求在锁内记下、判定在锁内做，因此不会
//   出现"请求记下之后再也没有人判定、应答悬空"。应答的节点序与入参相同。
//   节点不在表里时（调用点已按节点表分流，不会出现）按参数无效拒绝并写原因。
static volatile LONG vidPreemptBadNode;   // 节点序没有视频引擎的请求（只进日志）

NTSTATUS
RkgVidPreempt (PGPU_DEVICE Dev, UINT NodeOrdinal, UINT PreemptionFenceId, UINT EngineOrdinal)
{
  uint32_t         EngIx = RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), (uint32_t)NodeOrdinal);
  RKG_VID_JOB_ENG *E;
  uint32_t         MasterEng;
  uint32_t         SecondEng;
  KIRQL            Irql;
  KIRQL            Irql2;
  KIRQL            Irql3;

  UNREFERENCED_PARAMETER(EngineOrdinal);
  if (EngIx >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    if (InterlockedIncrement(&vidPreemptBadNode) == 1) {
      GpuLog('W', "vdec: preempt fence %u refused: field NodeOrdinal %u has no video engine -> STATUS_INVALID_PARAMETER; "
             "later occurrences of this reason are only counted", PreemptionFenceId, NodeOrdinal);
    }
    return STATUS_INVALID_PARAMETER;
  }
  E = &Dev->Vid->Eng[EngIx];
  RkgVidJobInit(Dev);
  if (vidMcEnginesOf(Dev, (uint32_t)NodeOrdinal, EngIx, &MasterEng, &SecondEng) == FALSE) {
    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    InterlockedExchange(&E->VidPreemptFence, (LONG)PreemptionFenceId);
    InterlockedExchange(&E->VidPreemptAsk, 1);
    KeReleaseSpinLock(&E->VidJobLock, Irql);
  } else {
    /* 两引擎节点：请求在两个引擎锁（引擎号小的先取）之内取上报表锁记下——与推队列的启动（引擎锁内）互斥，
       记下之后开始的启动一定看得到请求 */
    RKG_VID_MC_NODE *M = &Dev->Vid->McNode[(uint32_t)NodeOrdinal];
    uint32_t         Lo = (MasterEng < SecondEng) ? MasterEng : SecondEng;
    uint32_t         Hi = (MasterEng < SecondEng) ? SecondEng : MasterEng;

    KeAcquireSpinLock(&Dev->Vid->Eng[Lo].VidJobLock, &Irql);
    KeAcquireSpinLock(&Dev->Vid->Eng[Hi].VidJobLock, &Irql2);
    KeAcquireSpinLock(&M->Lock, &Irql3);
    M->AskFence = (LONG)PreemptionFenceId;
    M->Ask = 1;
    KeReleaseSpinLock(&M->Lock, Irql3);
    KeReleaseSpinLock(&Dev->Vid->Eng[Hi].VidJobLock, Irql2);
    KeReleaseSpinLock(&Dev->Vid->Eng[Lo].VidJobLock, Irql);
  }
  if (vidJobAnswerPreempt(Dev, EngIx) == FALSE) {
    GpuLog('D', "vdec: preempt fence %u on node %u: a job is in flight (or the engine waits for its reset), answered "
           "when it ends (a decoded frame cannot be stopped halfway); the jobs not yet started are then dropped",
           PreemptionFenceId, NodeOrdinal);
  }
  return STATUS_SUCCESS;
}
