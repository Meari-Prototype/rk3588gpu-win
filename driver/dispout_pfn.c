// dispout_pfn.c：周期帧通知——两个 DDI 的建与毁、LINE_FLAG 的行标志 1 比较行、行标志 1 中断的认领与类型 14 的上报。
// 文档：DSP-SCAN-PFN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统给的 Time 是 VSync 之前的一段偏移（100 ns，不长于一帧）。每帧的帧开始（场）中断触发时，ISR 读一次当时正在
// 扫的行；比较行 = (帧开始行 + 总行数 − Time 换成的行数) mod 总行数（RkgPfnCalcLine）。一个视频端口只有 LINE_FLAG 的
// NUM1 一条比较值，所以同一目标上的通知共用一行，最多 4 项。
//
// 并发：12 项表与"每目标几项"只在 Disp->Lock 内改，ISR 只读这几个单字；ISR 只置位与计数，日志与上报在 DPC；重算
// 比较行要写影子寄存器并等 CFG_DONE 自清，只在 PASSIVE 的工作项里做。建与毁是 PASSIVE 的 DDI，持同一把锁。
// 句柄是表下标加魔数（RkgPfnCalcHandle）：毁通知只按编码查表，不解引用系统交回的句柄。
#include "dispout.h"
#include "wddmif.h"                                  // RkgNotifyInterrupt（NotifyInterrupt → QueueDpc 的唯一路径）

// 建与毁在拿到显示上下文之前就拒绝的两种原因（参数块为空、没有显示上下文）：没有表可计数，只有这一份位图与次数。
// 位 0 = 参数块为空，位 1 = 没有显示上下文。
static volatile LONG RkgDispPfnRejectSeenEarly;
static volatile LONG RkgDispPfnEarlyRejects;

// 本目标的计时（名义时序与每行的像素数）：提交模式时由引擎记下。没有时序时返回 FALSE，调用方只登记不算行。
static BOOLEAN
RkgDispPfnTiming (_In_ PRKG_DISP Disp, _In_ ULONG Target, _Out_ uint32_t *PclkKhz, _Out_ uint32_t *Htotal,
                  _Out_ uint32_t *Vnom)
{
  *PclkKhz = (uint32_t)Disp->Vrr[Target].PclkKhz;
  *Htotal = (uint32_t)Disp->Vrr[Target].Htotal;
  *Vnom = (uint32_t)Disp->Vrr[Target].Vnom;
  return (*PclkKhz != 0u && *Htotal != 0u && *Vnom != 0u) ? TRUE : FALSE;
}

// 本目标换算比较行用的帧开始行：还没有读到（口刚点亮、帧开始中断还没来）按 0 算，与行号公式一致。读到过时，
// 这一帧的读数与上一次重算用的值相差不超过一行就沿用上一次的值（RkgPfnCalcFsMoved）：读数在相邻两行之间来回时
// 比较行不跟着来回，同一目标上后建的通知也算出与先建的相同的比较行。
C_ASSERT(RKG_DISP_PFN_FS_UNSET == RKG_PFN_FS_UNSET);
static uint32_t
RkgDispPfnFrameStartLine (_In_ PRKG_DISP Disp, _In_ ULONG Target)
{
  uint32_t Fs;
  uint32_t Used;

  if ((InterlockedCompareExchange(&Disp->Pfn.FsKnown, 0, 0) & (LONG)RKG_DISP_PFN_BIT(Target)) == 0) {
    return 0u;
  }
  Fs = (uint32_t)Disp->Pfn.FsLine[Target];
  Used = (uint32_t)Disp->Pfn.FsUsed[Target];
  return (RkgPfnCalcFsMoved(Used, Fs, (uint32_t)Disp->Vrr[Target].Vnom) != 0u) ? Fs : Used;
}

// 这一种拒绝原因是不是第一次出现：第一次置位并返回 TRUE（调用方写一行），此后只让调用方计数。
// Slot 是目标号，目标号还没判过时取 RKG_DISP_TGT_COUNT；Kind 是 RKG_DISP_PFN_REJ_*。
static BOOLEAN
RkgDispPfnRejectFirst (_Inout_ PRKG_DISP_PFN Pfn, _In_ ULONG Slot, _In_ ULONG Kind)
{
  LONG Bit = 1L << Kind;

  return ((InterlockedOr(&Pfn->RejectSeen[Slot], Bit) & Bit) == 0) ? TRUE : FALSE;
}

// 用给定的一组时序与帧开始行把本目标的比较行算出来：同一目标的通知共用一行，取表里最先登记的那一项的 Time。
// 本目标没有通知、算不出来（时序或 Time 不合格）时返回 FALSE。
static BOOLEAN
RkgDispPfnCalcTargetLine (_In_ PRKG_DISP Disp, _In_ ULONG Target, _In_ uint32_t PclkKhz, _In_ uint32_t Htotal,
                          _In_ uint32_t Vnom, _In_ uint32_t FsLine, _Out_ uint32_t *Line)
{
  PRKG_DISP_PFN_ENTRY E;
  ULONG               i;
  ULONG               Slot;

  for (i = 0u; i < RKG_PFN_PER_TARGET; i++) {
    Slot = (Target * RKG_PFN_PER_TARGET) + i;
    E = &Disp->Pfn.Entry[Slot];
    if (E->Target != Target) {
      continue;
    }
    return (RkgPfnCalcLine((uint32_t)E->Time, PclkKhz, Htotal, Vnom, FsLine, Line, NULL) != 0u) ? TRUE : FALSE;
  }
  return FALSE;
}

// 本目标有通知时按给定的一组名义时序换算比较行（时序写组在同一个 CFG_DONE 里带上 NUM1 用）。任意 IRQL，只读表。
BOOLEAN
RkgDispPfnLineForTarget (_In_ PRKG_DISP Disp, _In_ ULONG Target, _In_ uint32_t PclkKhz, _In_ uint32_t Htotal,
                         _In_ uint32_t Vnom, _Out_ uint32_t *Line)
{
  uint32_t FsLine;

  if (Line != NULL) {
    *Line = 0u;
  }
  if (Disp == NULL || Target >= RKG_DISP_TGT_COUNT || Disp->Pfn.Used[Target] == 0u) {
    return FALSE;
  }
  FsLine = RkgDispPfnFrameStartLine(Disp, Target);
  return RkgDispPfnCalcTargetLine(Disp, Target, PclkKhz, Htotal, Vnom, FsLine, Line);
}

// ---- 重算比较行的工作项 -----------------------------------------------------------------------------------------------
// 帧开始行变了、本目标又有通知时，由 DPC 排一次工作项：在 PASSIVE 里持 Disp->Lock 重算并写 NUM1（写影子寄存器
// 之后要等本口的 CFG_DONE 自清，不能在 DISPATCH 做）。同一时刻至多一个工作项在排队或执行（WorkPending），
// 停止设备时等 WorkIdle 之后再释放。写法与 dispout_audio.c 的状态通知工作项相同。
static IO_WORKITEM_ROUTINE_EX RkgDispPfnWorker;

// 排一次重算的工作项。没有工作项（建上下文时分配失败）时计数并只写第一次原因行。DISPATCH（DPC）调用。
static VOID
RkgDispPfnQueueWork (_Inout_ PRKG_DISP Disp)
{
  LONG Calls;

  if (Disp->Pfn.WorkItem == NULL) {
    Calls = InterlockedIncrement(&Disp->Pfn.WorkMissingCalls);
    if (InterlockedExchange(&Disp->Pfn.WorkMissingSeen, 1) == 0) {
      GpuLog('W', RKG_DISP_LOG_PFN " no work item for the line flag rearm (allocation failed at device start): the "
             "comparison line stays at the value of the last write until the next mode change; %ld such requests",
             Calls);
    }
    return;
  }
  if (InterlockedCompareExchange(&Disp->Pfn.WorkPending, 1, 0) != 0) {
    return;                                      // 已有一个在排队或执行：它持锁后会重新读这件事
  }
  KeClearEvent(&Disp->Pfn.WorkIdle);
  IoQueueWorkItemEx(Disp->Pfn.WorkItem, RkgDispPfnWorker, DelayedWorkQueue, Disp);
}

// ---- 行标志 1 的使能 -------------------------------------------------------------------------------------------------
// 本目标有通知时打开行标志 1：镜像置本目标的位，再按镜像写 INT_EN（RkgDispIrqApply）。调用方持 Disp->Lock，且视频
// 端口已在出时序：先写比较行、再开中断，顺序不能反（先开中断会按旧的比较行报一次）。没有通知或已经开着时不动。
VOID
RkgDispPfnArm (_Inout_ PRKG_DISP Disp, _In_ ULONG Target)
{
  ULONG Prev;
  ULONG New;
  ULONG En[RKG_DISP_TGT_COUNT];

  if (Disp == NULL || Disp->Vop2 == NULL || Target >= RKG_DISP_TGT_COUNT) {
    return;
  }
  if (Disp->Pfn.Used[Target] == 0u || InterlockedCompareExchange(&Disp->Pfn.Masked, 0, 0) != 0) {
    return;
  }
  Prev = Disp->Irq.IrqEnable;
  if ((Prev & RKG_DISP_IRQ_LINE1(Target)) != 0u) {
    return;                                      // 已经开着：INT_EN 由别的改动方按镜像收敛
  }
  (VOID)InterlockedOr((volatile LONG *)&Disp->Irq.IrqEnable, (LONG)RKG_DISP_IRQ_LINE1(Target));
  New = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IrqEnable, 0, 0);
  RkgDispIrqApply(Disp, Prev, New, En);
}

// 本目标没有通知之后关行标志 1：清镜像位、丢掉还没报的这一位，再按镜像写 INT_EN（比较行留着，下一次建通知时重写）。
// 调用方持 Disp->Lock。
static VOID
RkgDispPfnDisarm (_Inout_ PRKG_DISP Disp, _In_ ULONG Target)
{
  ULONG Prev;
  ULONG New;
  ULONG En[RKG_DISP_TGT_COUNT];

  if (Disp == NULL || Disp->Vop2 == NULL || Target >= RKG_DISP_TGT_COUNT) {
    return;
  }
  (VOID)InterlockedAnd((volatile LONG *)&Disp->Pfn.Pending, (LONG)~(LONG)RKG_DISP_PFN_BIT(Target));
  Prev = Disp->Irq.IrqEnable;
  if ((Prev & RKG_DISP_IRQ_LINE1(Target)) == 0u) {
    return;
  }
  (VOID)InterlockedAnd((volatile LONG *)&Disp->Irq.IrqEnable, (LONG)~(LONG)RKG_DISP_IRQ_LINE1(Target));
  New = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IrqEnable, 0, 0);
  RkgDispIrqApply(Disp, Prev, New, En);
}

// 持锁重算一个目标的比较行，行变了才写；口点亮了而中断还没开的，写一次比较行再打开（建通知时它没有点亮，点亮路径
// 又只能登记，目标 2 就是这样）。FsUsed 记成"这一次用的帧开始行"：口没就绪或写不进去时也不每帧重排。
static VOID
RkgDispPfnRecomputeLocked (_Inout_ PRKG_DISP Disp, _In_ ULONG Target)
{
  PRKG_DISP_PFN       Pfn = &Disp->Pfn;
  PRKG_DISP_PFN_ENTRY E;
  ULONG               i;
  ULONG               Slot;
  uint32_t            PclkKhz;
  uint32_t            Htotal;
  uint32_t            Vnom;
  uint32_t            FsLine;
  uint32_t            Line = 0u;

  FsLine = RkgDispPfnFrameStartLine(Disp, Target);
  Pfn->FsUsed[Target] = (ULONG)FsLine;
  if (Pfn->Used[Target] == 0u || InterlockedCompareExchange(&Pfn->Masked, 0, 0) != 0) {
    return;
  }
  if (RkgDispPfnTiming(Disp, Target, &PclkKhz, &Htotal, &Vnom) == FALSE) {
    return;
  }
  if (RkgDispPfnCalcTargetLine(Disp, Target, PclkKhz, Htotal, Vnom, FsLine, &Line) == FALSE) {
    return;
  }
  if ((RkgDispReadyMask(Disp) & RKG_DISP_PFN_BIT(Target)) == 0u) {
    return;                                      // 口没有在出帧：点亮时按登记重算，这里不写
  }
  if ((InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IrqEnable, 0, 0) & (LONG)RKG_DISP_IRQ_LINE1(Target)) == 0) {
    // 建通知时本目标没有点亮，那时只登记：口已经就绪而中断还没开，先写比较行再打开。
    if (RkgDispPfnWriteLine(Disp, Target, Line) == FALSE) {
      return;
    }
    RkgDispPfnArm(Disp, Target);
    for (i = 0u; i < RKG_PFN_PER_TARGET; i++) {
      Slot = (Target * RKG_PFN_PER_TARGET) + i;
      E = &Pfn->Entry[Slot];
      if (E->Target == Target) {
        E->Line = (ULONG)Line;
      }
    }
    return;
  }
  for (i = 0u; i < RKG_PFN_PER_TARGET; i++) {
    Slot = (Target * RKG_PFN_PER_TARGET) + i;
    E = &Pfn->Entry[Slot];
    if (E->Target != Target) {
      continue;
    }
    if (E->Line == (ULONG)Line) {
      return;                                    // 比较行没变：一笔寄存器都不写
    }
    break;
  }
  if (RkgDispPfnWriteLine(Disp, Target, Line) == FALSE) {
    return;                                      // 写不进去时原因已由写入口写过；等下一次行号变化再试
  }
  for (i = 0u; i < RKG_PFN_PER_TARGET; i++) {
    Slot = (Target * RKG_PFN_PER_TARGET) + i;
    E = &Pfn->Entry[Slot];
    if (E->Target == Target) {
      E->Line = (ULONG)Line;
    }
  }
}

// 工作项例程：持锁把三个目标各走一遍（有通知的目标才动寄存器：比较行变了就重写，口就绪了而中断还没开就打开）。
// 退出时先清 WorkPending 再置空闲事件：停止设备等到事件之后才反初始化并释放工作项；系统在例程返回之前保持驱动映像
// 加载（IoObject 是驱动对象）。PASSIVE 的系统工作线程里跑。
static VOID
RkgDispPfnWorker (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  PRKG_DISP Disp = (PRKG_DISP)Context;
  ULONG     Target;
  BOOLEAN   Stopping;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(IoWorkItem);
  if (Disp == NULL) {
    return;
  }
  for (;;) {
    RkgLockAcquire(&Disp->Lock);
    (VOID)InterlockedExchange(&Disp->Pfn.FsDirty, 0);
    // 设备已经停止（销毁路径把 Dev->Disp 清空之后）：不再写寄存器，VOP2 的映射马上要放掉。
    Stopping = (Disp->Owner == NULL || Disp->Owner->Disp != Disp) ? TRUE : FALSE;
    if (Stopping == FALSE) {
      for (Target = 0u; Target < RKG_DISP_TGT_COUNT; Target++) {
        RkgDispPfnRecomputeLocked(Disp, Target);
      }
    }
    RkgLockRelease(&Disp->Lock);
    // 收尾的窗口与 dispout_audio.c 的状态通知工作项相同：先清 WorkPending、再置空闲事件，之后才返回。清 Pending 与
    // 返回之间新置起的"要重算"位由下一次 DPC 再排一次（DPC 每帧都走），最坏晚一帧，不会丢。
    InterlockedExchange(&Disp->Pfn.WorkPending, 0);
    if (Stopping != FALSE || InterlockedCompareExchange(&Disp->Pfn.FsDirty, 0, 0) == 0) {
      break;
    }
    if (InterlockedCompareExchange(&Disp->Pfn.WorkPending, 1, 0) != 0) {
      break;                                     // 已经有人排了新的：交给那一次
    }
  }
  KeSetEvent(&Disp->Pfn.WorkIdle, IO_NO_INCREMENT, FALSE);
}

// ---- ISR 的两个分支 --------------------------------------------------------------------------------------------------
// 行标志 1 的状态位置起：记次数、置"待报"位。清源由调用方按读到的状态一次清掉。DIRQL：不写日志、不拿锁、不分配。
// 本目标没有通知时直接返回（关着这个功能时 ISR 与没有它时相同）。
VOID
RkgDispIsrPfnLine1 (_Inout_ PRKG_DISP Disp, _In_ ULONG Target)
{
  if (Disp == NULL || Target >= RKG_DISP_TGT_COUNT || Disp->Pfn.Used[Target] == 0u) {
    return;
  }
  (VOID)InterlockedIncrement(&Disp->Pfn.LineIrqs[Target]);
  (VOID)InterlockedOr((volatile LONG *)&Disp->Pfn.Pending, (LONG)RKG_DISP_PFN_BIT(Target));
}

// 帧开始（场）中断：读当前行记进本目标，与上一次写日志用的行、上一次重算用的行各比一次。DIRQL。
// 本目标没有通知时不读寄存器（这一笔比较行用不到），帧开始分支因此与没有这个功能时相同。
// 相差不超过一行不算变化（RkgPfnCalcFsMoved，纯算术）：行时间短的时序上读数在相邻两行之间来回，逐次算变化会每帧
// 写一行日志并排一次重写比较行的工作项。
VOID
RkgDispIsrPfnFrameStart (_Inout_ PRKG_DISP Disp, _In_ ULONG Target)
{
  uint32_t Line = 0u;
  uint32_t Vnom;

  if (Disp == NULL || Target >= RKG_DISP_TGT_COUNT || Disp->Pfn.Used[Target] == 0u) {
    return;
  }
  (VOID)RkgDispVrrReadLine(Disp, Target, &Line);
  Vnom = (uint32_t)Disp->Vrr[Target].Vnom;
  Disp->Pfn.FsLine[Target] = (ULONG)Line;
  (VOID)InterlockedOr((volatile LONG *)&Disp->Pfn.FsKnown, (LONG)RKG_DISP_PFN_BIT(Target));
  if (RkgPfnCalcFsMoved((uint32_t)Disp->Pfn.FsLogged[Target], Line, Vnom) != 0u) {
    (VOID)InterlockedOr((volatile LONG *)&Disp->Pfn.FsLog, (LONG)RKG_DISP_PFN_BIT(Target));
  }
  if (RkgPfnCalcFsMoved((uint32_t)Disp->Pfn.FsUsed[Target], Line, Vnom) != 0u) {
    (VOID)InterlockedOr((volatile LONG *)&Disp->Pfn.FsDirty, (LONG)RKG_DISP_PFN_BIT(Target));
  }
}

// ---- DPC 里的上报 ----------------------------------------------------------------------------------------------------
// 先写帧开始行的日志（每目标第一次与变化时各一行），再对"待报"的每个通知按登记次序各报一次类型 14。与 CRTC_VSYNC
// 的开关无关：系统关着帧开始（场）中断时行标志 1 仍在按行上报。最后按"要重算"的位排一次工作项。DISPATCH。
VOID
RkgDispPfnDpc (_Inout_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA Data;
  PRKG_DISP_PFN                  Pfn;
  LONG                           Log;
  LONG                           Pending;
  ULONG                          Target;
  ULONG                          i;
  ULONG                          Slot;

  if (Dev == NULL || Disp == NULL) {
    return;
  }
  Pfn = &Disp->Pfn;
  Log = InterlockedExchange(&Pfn->FsLog, 0);
  for (Target = 0u; Target < RKG_DISP_TGT_COUNT; Target++) {
    if ((Log & (LONG)RKG_DISP_PFN_BIT(Target)) == 0) {
      continue;
    }
    GpuLog('I', RKG_DISP_LOG_PFN " port %lu frame start interrupt at line %lu of %lu", Target,
           Pfn->FsLine[Target], Disp->Vrr[Target].Vnom);
    Pfn->FsLogged[Target] = Pfn->FsLine[Target];
  }
  Pending = InterlockedExchange(&Pfn->Pending, 0);
  if (Pending != 0) {
    for (Target = 0u; Target < RKG_DISP_TGT_COUNT; Target++) {
      if ((Pending & (LONG)RKG_DISP_PFN_BIT(Target)) == 0 || Pfn->Used[Target] == 0u) {
        continue;
      }
      for (i = 0u; i < RKG_PFN_PER_TARGET; i++) {
        Slot = (Target * RKG_PFN_PER_TARGET) + i;
        if (Pfn->Entry[Slot].Target != Target) {
          continue;
        }
        RtlZeroMemory(&Data, sizeof(Data));
        Data.InterruptType = DXGK_INTERRUPT_PERIODIC_MONITORED_FENCE_SIGNALED;
        Data.PeriodicMonitoredFenceSignaled.VidPnTargetId = (D3DDDI_VIDEO_PRESENT_TARGET_ID)Target;
        Data.PeriodicMonitoredFenceSignaled.NotificationID = Pfn->Entry[Slot].NotificationID;
        if (RkgNotifyInterrupt(Dev, &Data) != FALSE) {
          (VOID)InterlockedIncrement(&Pfn->Notified[Target]);
        }
      }
    }
  }
  // 两种情形要排一次工作项：帧开始行变了（重算比较行），或有目标已就绪、有通知而镜像还没开行标志 1（建通知时它
  // 没点亮，点亮路径只能登记——目标 2 的 DpAppliedValid 在换模式的收尾才置，总走这一支）。
  if (InterlockedCompareExchange(&Pfn->FsDirty, 0, 0) != 0) {
    RkgDispPfnQueueWork(Disp);
    return;
  }
  {
    ULONG Armed = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IrqEnable, 0, 0);
    ULONG Ready = RkgDispReadyMask(Disp);

    for (Target = 0u; Target < RKG_DISP_TGT_COUNT; Target++) {
      if (Pfn->Used[Target] != 0u && (Ready & RKG_DISP_PFN_BIT(Target)) != 0u &&
          (Armed & RKG_DISP_IRQ_LINE1(Target)) == 0u) {
        RkgDispPfnQueueWork(Disp);
        break;
      }
    }
  }
}

// ---- 建与毁 ----------------------------------------------------------------------------------------------------------
// 建：参数检查（空指针、目标号、Time 长于一帧）→ 本目标已有通知而比较行不同 → 本目标已有 4 项；本目标的第一个
// 通知在锁内写 NUM1（口就绪时）、按镜像打开行标志 1 的使能。每次建写一行。PASSIVE。
NTSTATUS APIENTRY
RkgDispCreatePeriodicFrameNotification (INOUT_PDXGKARG_CREATEPERIODICFRAMENOTIFICATION Args)
{
  PGPU_DEVICE        Dev;
  PRKG_DISP          Disp;
  PRKG_DISP_PFN      Pfn;
  PRKG_DISP_PFN_ENTRY E;
  ULONG              Target;
  ULONG              Base;
  BOOLEAN            First;
  ULONG              i;
  ULONG              Slot = RKG_PFN_COUNT;
  ULONG              Line = 0u;
  ULONG              LineValid = 0u;
  ULONG              SameLine = 1u;
  uint32_t           PclkKhz = 0u;
  uint32_t           Htotal = 0u;
  uint32_t           Vnom = 0u;
  const char        *Why = NULL;

  if (Args == NULL) {
    if ((InterlockedOr(&RkgDispPfnRejectSeenEarly, 1L) & 1L) == 0) {
      GpuLog('W', RKG_DISP_LOG_PFN " create rejected: the argument block is NULL (reason invalid parameter; later ones "
             "are only counted)");
    }
    (VOID)InterlockedIncrement(&RkgDispPfnEarlyRejects);
    return STATUS_INVALID_PARAMETER;
  }
  Dev = (PGPU_DEVICE)Args->hAdapter;
  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  Target = (ULONG)Args->VidPnTargetId;
  if (Disp == NULL || Disp->Vop2 == NULL) {
    if ((InterlockedOr(&RkgDispPfnRejectSeenEarly, 2L) & 2L) == 0) {
      GpuLog('W', RKG_DISP_LOG_PFN " create target %lu time %llu id %lu rejected: no display context (adapter %p, reason "
             "invalid parameter; later ones are only counted)", Target, (ULONGLONG)Args->Time, Args->NotificationID,
             Args->hAdapter);
    }
    (VOID)InterlockedIncrement(&RkgDispPfnEarlyRejects);
    return STATUS_INVALID_PARAMETER;
  }
  Pfn = &Disp->Pfn;
  if (Target >= RKG_DISP_TGT_COUNT) {
    (VOID)InterlockedIncrement(&RkgDispPfnEarlyRejects);
    if (RkgDispPfnRejectFirst(Pfn, RKG_DISP_TGT_COUNT, RKG_DISP_PFN_REJ_INVALID) != FALSE) {
      GpuLog('W', RKG_DISP_LOG_PFN " create target %lu time %llu id %lu rejected: target out of range (0..%u; later ones "
             "are only counted)", Target, (ULONGLONG)Args->Time, Args->NotificationID, RKG_DISP_TGT_COUNT - 1u);
    }
    return STATUS_INVALID_PARAMETER;
  }
  // 100 ns 的 Time 在 32 位以内才可能不超过一帧（一帧最多几十万个单位）；超过时直接按长于一帧拒绝。
  if (Args->Time > 0xFFFFFFFFull) {
    (VOID)InterlockedIncrement(&Pfn->Rejected[Target]);
    if (RkgDispPfnRejectFirst(Pfn, Target, RKG_DISP_PFN_REJ_TIME) != FALSE) {
      GpuLog('W', RKG_DISP_LOG_PFN " create target %lu time %llu id %lu rejected: %llu > %llu (reason time longer than "
             "a frame; later ones are only counted)", Target, (ULONGLONG)Args->Time, Args->NotificationID,
             (ULONGLONG)Args->Time, (ULONGLONG)0xFFFFFFFFull);
    }
    return STATUS_INVALID_PARAMETER;
  }

  RkgLockAcquire(&Disp->Lock);
  Pfn = &Disp->Pfn;
  if (RkgDispPfnTiming(Disp, Target, &PclkKhz, &Htotal, &Vnom) != FALSE) {
    uint32_t Line32 = 0u;

    // 比较行按本口现在记下的名义时序与帧开始行算；算不出来（Time 长于一帧）就拒绝，其余原因不会出现。
    if (RkgPfnCalcLine((uint32_t)Args->Time, PclkKhz, Htotal, Vnom, RkgDispPfnFrameStartLine(Disp, Target), &Line32,
                       &Why) != 0u) {
      Line = (ULONG)Line32;
      LineValid = 1u;
    } else {
      (VOID)InterlockedIncrement(&Pfn->Rejected[Target]);
      if (RkgDispPfnRejectFirst(Pfn, Target, RKG_DISP_PFN_REJ_TIME) != FALSE) {
        GpuLog('W', RKG_DISP_LOG_PFN " create target %lu time %llu id %lu rejected: %s (pclk %lu khz, htotal %lu, vtotal "
               "%lu; reason time longer than a frame; later ones are only counted)", Target, (ULONGLONG)Args->Time,
               Args->NotificationID, (Why != NULL) ? Why : "no timing", (ULONG)PclkKhz, (ULONG)Htotal, (ULONG)Vnom);
      }
      RkgLockRelease(&Disp->Lock);
      return STATUS_INVALID_PARAMETER;
    }
  }
  Base = Target * RKG_PFN_PER_TARGET;
  for (i = 0u; i < RKG_PFN_PER_TARGET; i++) {
    E = &Pfn->Entry[Base + i];
    if (E->Target == RKG_DISP_PFN_FREE) {
      if (Slot == RKG_PFN_COUNT) {
        Slot = Base + i;
      }
      continue;
    }
    if (LineValid != 0u && E->Line != Line) {
      SameLine = 0u;
    }
  }
  if (SameLine == 0u) {
    (VOID)InterlockedIncrement(&Pfn->Rejected[Target]);
    if (RkgDispPfnRejectFirst(Pfn, Target, RKG_DISP_PFN_REJ_LINE) != FALSE) {
      GpuLog('W', RKG_DISP_LOG_PFN " create target %lu time %llu id %lu rejected: target already notifies at line %lu (this "
             "request needs line %lu: one line flag per target, vtotal %lu; later ones are only counted)", Target,
             (ULONGLONG)Args->Time, Args->NotificationID, Pfn->Entry[Base].Line, Line, (ULONG)Vnom);
    }
    RkgLockRelease(&Disp->Lock);
    return STATUS_UNSUCCESSFUL;
  }
  if (Pfn->Used[Target] >= RKG_PFN_PER_TARGET || Slot >= RKG_PFN_COUNT) {
    (VOID)InterlockedIncrement(&Pfn->Rejected[Target]);
    if (RkgDispPfnRejectFirst(Pfn, Target, RKG_DISP_PFN_REJ_FULL) != FALSE) {
      GpuLog('W', RKG_DISP_LOG_PFN " create target %lu time %llu id %lu rejected: target has %lu notifications (at most %u "
             "share the one line flag; later ones are only counted)", Target, (ULONGLONG)Args->Time, Args->NotificationID,
             (ULONG)Pfn->Used[Target], (ULONG)RKG_PFN_PER_TARGET);
    }
    RkgLockRelease(&Disp->Lock);
    return STATUS_UNSUCCESSFUL;
  }
  E = &Pfn->Entry[Slot];
  First = (Pfn->Used[Target] == 0u) ? TRUE : FALSE;
  E->Target = Target;
  E->NotificationID = Args->NotificationID;
  E->Time = Args->Time;
  E->Line = Line;
  Pfn->Used[Target]++;
  if (First != FALSE && LineValid != 0u && (RkgDispReadyMask(Disp) & RKG_DISP_PFN_BIT(Target)) != 0u) {
    // 本目标的第一个通知：口已经在出帧时先写比较行（NUM1）再打开行标志 1 的使能（INT_EN）；没有点亮时只登记，
    // 点亮路径（或之后的第一帧 DPC）按登记重算行号再打开。
    (VOID)RkgDispPfnWriteLine(Disp, Target, Line);
    RkgDispPfnArm(Disp, Target);
  }
  Args->hNotification = (HANDLE)(ULONG_PTR)RkgPfnCalcHandle(Slot);
  (VOID)InterlockedIncrement(&Pfn->Created[Target]);
  RkgLockRelease(&Disp->Lock);

  GpuLog('I', RKG_DISP_LOG_PFN " create target %lu time %llu id %lu -> line %lu (frame start line %lu, vtotal %lu), "
         "handle 0x%lx", Target, (ULONGLONG)Args->Time, Args->NotificationID, Line,
         (ULONG)RkgDispPfnFrameStartLine(Disp, Target), (ULONG)Vnom, (ULONG)(ULONG_PTR)Args->hNotification);
  if (LineValid == 0u && RkgDispPfnRejectFirst(Pfn, Target, RKG_DISP_PFN_REJ_NOTIMING) != FALSE) {
    // 登记成功但没有比较行：上一行的 line 0、vtotal 0 不是算出来的值。每目标只写第一次。
    GpuLog('W', RKG_DISP_LOG_PFN " create target %lu: registered without a comparison line, the target has no nominal "
           "timing yet (pclk %lu khz, htotal %lu, vtotal %lu); line flag 1 stays off and nothing is notified until a "
           "mode commit records the timing (later ones are not logged)", Target, (ULONG)PclkKhz, (ULONG)Htotal,
           (ULONG)Vnom);
  }
  return STATUS_SUCCESS;
}

// 毁：按句柄的编码查表，查不到返回 STATUS_INVALID_PARAMETER 并写原因。本目标最后一个通知毁掉时关行标志 1 的使能
// （NUM1 不改，下次建通知时重写）。PASSIVE。
NTSTATUS APIENTRY
RkgDispDestroyPeriodicFrameNotification (IN_CONST_PDXGKARG_DESTROYPERIODICFRAMENOTIFICATION Args)
{
  PGPU_DEVICE        Dev;
  PRKG_DISP          Disp;
  PRKG_DISP_PFN      Pfn;
  PRKG_DISP_PFN_ENTRY E;
  ULONG              Target;
  ULONG              Index = 0u;
  uint32_t           Index32 = 0u;
  ULONG              Handle;

  if (Args == NULL) {
    if ((InterlockedOr(&RkgDispPfnRejectSeenEarly, 1L) & 1L) == 0) {
      GpuLog('W', RKG_DISP_LOG_PFN " destroy rejected: the argument block is NULL (reason invalid parameter; later ones "
             "are only counted)");
    }
    (VOID)InterlockedIncrement(&RkgDispPfnEarlyRejects);
    return STATUS_INVALID_PARAMETER;
  }
  Dev = (PGPU_DEVICE)Args->hAdapter;
  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  Handle = (ULONG)(ULONG_PTR)Args->hNotification;
  if (Disp == NULL) {
    if ((InterlockedOr(&RkgDispPfnRejectSeenEarly, 2L) & 2L) == 0) {
      GpuLog('W', RKG_DISP_LOG_PFN " destroy handle 0x%lx rejected: no display context (adapter %p, reason invalid "
             "parameter; later ones are only counted)", Handle, Args->hAdapter);
    }
    (VOID)InterlockedIncrement(&RkgDispPfnEarlyRejects);
    return STATUS_INVALID_PARAMETER;
  }
  Pfn = &Disp->Pfn;
  if (RkgPfnCalcHandleIndex(Handle, &Index32) == 0u) {
    if (RkgDispPfnRejectFirst(Pfn, RKG_DISP_TGT_COUNT, RKG_DISP_PFN_REJ_HANDLE) != FALSE) {
      GpuLog('W', RKG_DISP_LOG_PFN " destroy handle 0x%lx rejected: the value is not a handle this driver gave out (magic "
             "0x%lx, slot below %u; reason invalid parameter; later ones are only counted)", Handle,
             (ULONG)RKG_PFN_HANDLE_MAGIC, (UINT)RKG_PFN_COUNT);
    }
    return STATUS_INVALID_PARAMETER;
  }
  Index = (ULONG)Index32;

  RkgLockAcquire(&Disp->Lock);
  Pfn = &Disp->Pfn;
  E = &Pfn->Entry[Index];
  if (E->Target == RKG_DISP_PFN_FREE) {
    if (RkgDispPfnRejectFirst(Pfn, RKG_DISP_TGT_COUNT, RKG_DISP_PFN_REJ_HANDLE) != FALSE) {
      GpuLog('W', RKG_DISP_LOG_PFN " destroy handle 0x%lx rejected: slot %lu holds no notification (reason invalid "
             "parameter; later ones are only counted)", Handle, Index);
    }
    RkgLockRelease(&Disp->Lock);
    return STATUS_INVALID_PARAMETER;
  }
  Target = E->Target;
  E->Target = RKG_DISP_PFN_FREE;
  E->NotificationID = 0u;
  E->Time = 0u;
  E->Line = 0u;
  if (Pfn->Used[Target] != 0u) {
    Pfn->Used[Target]--;
  }
  (VOID)InterlockedIncrement(&Pfn->Destroyed[Target]);
  if (Pfn->Used[Target] == 0u) {
    // 没有通知了：关本目标的行标志 1 使能（顺带丢掉还没报的这一位）。NUM1 留着，下一次建通知时重写。
    RkgDispPfnDisarm(Disp, Target);
  }
  RkgLockRelease(&Disp->Lock);

  GpuLog('I', RKG_DISP_LOG_PFN " destroy target %lu handle 0x%lx: %lu notification(s) left on the target", Target, Handle,
         (ULONG)Pfn->Used[Target]);
  return STATUS_SUCCESS;
}

// ---- 恢复接管与建、停上下文 -------------------------------------------------------------------------------------------
// 恢复接管时按当前的帧开始行重写有通知的目标的 NUM1：S3/S4 之后 VOP2 的寄存器可能已被复位。调用方持 Disp->Lock，
// 且已经调过 RkgDispIrqInit/RkgDispIrqRearm 的整组屏蔽；只写口就绪的目标，别的一笔不访问。
VOID
RkgDispPfnRearmLines (_Inout_ PRKG_DISP Disp)
{
  PRKG_DISP_PFN_ENTRY E;
  ULONG               Target;
  ULONG               i;
  ULONG               Slot;
  uint32_t            PclkKhz;
  uint32_t            Htotal;
  uint32_t            Vnom;
  uint32_t            Line = 0u;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  for (Target = 0u; Target < RKG_DISP_TGT_COUNT; Target++) {
    if (Disp->Pfn.Used[Target] == 0u) {
      continue;
    }
    if ((RkgDispReadyMask(Disp) & RKG_DISP_PFN_BIT(Target)) == 0u) {
      continue;
    }
    if (RkgDispPfnTiming(Disp, Target, &PclkKhz, &Htotal, &Vnom) == FALSE) {
      continue;
    }
    if (RkgDispPfnCalcTargetLine(Disp, Target, PclkKhz, Htotal, Vnom, RkgDispPfnFrameStartLine(Disp, Target),
                                 &Line) == FALSE) {
      continue;
    }
    if (RkgDispPfnWriteLine(Disp, Target, Line) == FALSE) {
      continue;
    }
    for (i = 0u; i < RKG_PFN_PER_TARGET; i++) {
      Slot = (Target * RKG_PFN_PER_TARGET) + i;
      E = &Disp->Pfn.Entry[Slot];
      if (E->Target == Target) {
        E->Line = (ULONG)Line;
      }
    }
  }
}

// 建上下文时清表：12 项全空、帧开始行未读到、计数清零，并按硬件翻转队列的写法准备重算行号的工作项。PASSIVE。
VOID
RkgDispPfnInit (_Inout_ PRKG_DISP Disp)
{
  ULONG i;
  ULONG Target;

  if (Disp == NULL) {
    return;
  }
  RtlZeroMemory(&Disp->Pfn, sizeof(Disp->Pfn));
  for (i = 0u; i < RKG_PFN_COUNT; i++) {
    Disp->Pfn.Entry[i].Target = RKG_DISP_PFN_FREE;
  }
  for (Target = 0u; Target < RKG_DISP_TGT_COUNT; Target++) {
    Disp->Pfn.FsLogged[Target] = RKG_DISP_PFN_FS_UNSET;
    Disp->Pfn.FsUsed[Target] = RKG_DISP_PFN_FS_UNSET;
  }
  // 重算行号的工作项：以驱动对象为 IoObject，系统在例程返回之前保持驱动映像加载。分配失败时 DPC 只计数并写一行 W。
  KeInitializeEvent(&Disp->Pfn.WorkIdle, NotificationEvent, TRUE);
  if (RkgDriverObject() != NULL) {
    PIO_WORKITEM Item = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_DISP_POOL_TAG);

    if (Item != NULL) {
      IoInitializeWorkItem(RkgDriverObject(), Item);
      Disp->Pfn.WorkItem = Item;
    } else {
      GpuLog('W', RKG_DISP_LOG_PFN " cannot allocate the work item for the line flag rearm (%lu bytes): the comparison "
             "line is only rewritten at the next mode change until the next device start", (ULONG)IoSizeofWorkItem());
    }
  }
}

// 停设备的第一步：清镜像的三位行标志并写回 INT_EN（NUM1 不改），丢掉待报位。调用方在清 Dev->Disp 之前调：
// 这一笔撤掉电平源，之后 ISR 仍能认领并清掉 LINE_FLAG1 的状态位，不会留一条没人认领的线。自己持 Disp->Lock。
VOID
RkgDispPfnMask (_Inout_ PRKG_DISP Disp)
{
  ULONG Prev;
  ULONG New;
  ULONG En[RKG_DISP_TGT_COUNT];

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  (VOID)InterlockedExchange(&Disp->Pfn.Masked, 1);
  (VOID)InterlockedExchange(&Disp->Pfn.Pending, 0);
  (VOID)InterlockedExchange(&Disp->Pfn.FsLog, 0);
  (VOID)InterlockedExchange(&Disp->Pfn.FsDirty, 0);
  Prev = Disp->Irq.IrqEnable;
  if ((Prev & RKG_DISP_IRQ_LINE1_ALL) != 0u) {
    (VOID)InterlockedAnd((volatile LONG *)&Disp->Irq.IrqEnable, (LONG)~(LONG)RKG_DISP_IRQ_LINE1_ALL);
    New = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IrqEnable, 0, 0);
    RkgDispIrqApply(Disp, Prev, New, En);
    GpuLog('I', RKG_DISP_LOG_PFN " line flag 1 disabled on every target at device stop (IrqEnable 0x%02x -> 0x%02x)",
           Prev, New);
  }
  RkgLockRelease(&Disp->Lock);
}

// 停设备的最后一步：清表、每目标写一行计数，再等工作项退出并释放。调用方先排空 ISR 与 DPC 并调过
// RkgDispPfnMask（RkgDispDestroy 的顺序），自己不持 Disp->Lock。PASSIVE。
VOID
RkgDispPfnDestroy (_Inout_ PRKG_DISP Disp)
{
  ULONG Target;
  ULONG i;

  if (Disp == NULL) {
    return;
  }
  if (Disp->Vop2 != NULL) {
    RkgLockAcquire(&Disp->Lock);
    for (i = 0u; i < RKG_PFN_COUNT; i++) {
      Disp->Pfn.Entry[i].Target = RKG_DISP_PFN_FREE;
    }
    for (Target = 0u; Target < RKG_DISP_TGT_COUNT; Target++) {
      Disp->Pfn.Used[Target] = 0u;
    }
    RkgLockRelease(&Disp->Lock);
  }
  for (Target = 0u; Target < RKG_DISP_TGT_COUNT; Target++) {
    GpuLog('I', RKG_DISP_LOG_PFN " counts target %lu: created %ld, destroyed %ld, rejected %ld, line irqs %ld, "
           "notified %ld", Target, (LONG)InterlockedCompareExchange(&Disp->Pfn.Created[Target], 0, 0),
           (LONG)InterlockedCompareExchange(&Disp->Pfn.Destroyed[Target], 0, 0),
           (LONG)InterlockedCompareExchange(&Disp->Pfn.Rejected[Target], 0, 0),
           (LONG)InterlockedCompareExchange(&Disp->Pfn.LineIrqs[Target], 0, 0),
           (LONG)InterlockedCompareExchange(&Disp->Pfn.Notified[Target], 0, 0));
  }
  if (InterlockedCompareExchange(&RkgDispPfnEarlyRejects, 0, 0) != 0) {
    GpuLog('W', RKG_DISP_LOG_PFN " counts: %ld create/destroy request(s) rejected before a display target was known "
           "(no context or a target out of range)", (LONG)InterlockedCompareExchange(&RkgDispPfnEarlyRejects, 0, 0));
  }
  // 重算行号的工作项：DPC 已排空，之后不会再有新的排队；等它退出（无超时，同硬件翻转队列与音频的做法）再释放。
  if (Disp->Pfn.WorkItem != NULL) {
    (VOID)KeWaitForSingleObject(&Disp->Pfn.WorkIdle, Executive, KernelMode, FALSE, NULL);
    IoUninitializeWorkItem(Disp->Pfn.WorkItem);
    ExFreePoolWithTag(Disp->Pfn.WorkItem, RKG_DISP_POOL_TAG);
    Disp->Pfn.WorkItem = NULL;
  }
}
