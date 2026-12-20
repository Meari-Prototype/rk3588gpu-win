// dispout_hwfq_calc.c：硬件翻转队列的纯函数——开关、声明、挂表、帧起点与到时、简单判定、提交判定、
// 帧开始时的选择、取消、日志环与日志缓冲核对、已显示一笔的分类、完成上报。文档：DSP-SCAN-HWFQ
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 规则取自微软的 hardware-flip-queue.md 与 d3dkmddi.h，硬件的约束取自 VOP2 的 TRM；理由写在
// docs/display/scanout/hw-flip-queue/design.md 的各微模块一节。
// 本文件不包含 rk3588gpu.h、ntddk.h、d3dkmddi.h，才能在 x64 用户态编译（test/run-disp.ps1 的 hosttest_hwfq）。
#include "dispout_hwfq.h"

// 开关只认 0 与 1。不存在或 0 返回 0；1 返回 1；其它值返回 0 并把 Invalid 置 1（调用方写一行 W）。
uint32_t
RkgHwfqCalcSwitch (uint32_t Present, uint32_t Value, uint32_t *Invalid)
{
  if (Invalid != NULL) {
    *Invalid = 0u;
  }
  if (Present == 0u || Value == 0u) {
    return 0u;
  }
  if (Value == 1u) {
    return 1u;
  }
  if (Invalid != NULL) {
    *Invalid = 1u;
  }
  return 0u;
}

// 六项都成立且 Ready 为 1 才声明。原因按"缺什么"的次序给第一个：级别、开关、硬件调度、系统放行、
// 多平面叠加能力、显示上下文、本模块就绪。多平面叠加一项的理由：队列按平面组织，完成经类型 18 按平面
// 上报，系统按多平面标志建翻页项。
uint32_t
RkgHwfqCalcDeclare (uint32_t Level, uint32_t Switch, uint32_t HwSchActive, uint32_t OsAllows,
                    uint32_t MpoCapsOn, uint32_t HaveDisp, uint32_t Ready, uint32_t *Reason)
{
  uint32_t Why = RKG_HWFQ_DECLARE_NONE;

  if (Level < 30u) {
    Why = RKG_HWFQ_DECLARE_LEVEL;
  } else if (Switch != 1u) {
    Why = RKG_HWFQ_DECLARE_SWITCH;
  } else if (HwSchActive != 1u) {
    Why = RKG_HWFQ_DECLARE_HWSCH;
  } else if (OsAllows != 1u) {
    Why = RKG_HWFQ_DECLARE_OS;
  } else if (MpoCapsOn != 1u) {
    Why = RKG_HWFQ_DECLARE_MPO;
  } else if (HaveDisp != 1u) {
    Why = RKG_HWFQ_DECLARE_DISP;
  } else if (Ready != 1u) {
    Why = RKG_HWFQ_DECLARE_READY;
  }
  if (Reason != NULL) {
    *Reason = Why;
  }
  return (Why == RKG_HWFQ_DECLARE_NONE) ? RKG_HWFQ_DEPTH : 0u;
}

// 原因串同时用在声明行与不声明行，单测按原文核对。
const char *
RkgHwfqCalcDeclareName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWFQ_DECLARE_NONE:
      return "declared";
    case RKG_HWFQ_DECLARE_LEVEL:
      return "level below 3.0";
    case RKG_HWFQ_DECLARE_SWITCH:
      return "switch off";
    case RKG_HWFQ_DECLARE_HWSCH:
      return "hardware scheduling not active";
    case RKG_HWFQ_DECLARE_OS:
      return "os does not allow HWFLIPQUEUE";
    case RKG_HWFQ_DECLARE_MPO:
      return "no multiplane overlay caps";
    case RKG_HWFQ_DECLARE_DISP:
      return "no display context";
    case RKG_HWFQ_DECLARE_READY:
      return "not ready";
    default:
      return "unknown";
  }
}

// 五个 DDI 只在 3.0 档存在，级别低于 30 时整段不编，也不挂表。
uint32_t
RkgHwfqCalcHook (uint32_t Level, uint32_t Switch)
{
  return (Level >= 30u && Switch == 1u) ? 1u : 0u;
}

// 下一次帧起点。相加回绕与未知都按未知处理：回绕后的计数比现在小，继续往后推只会得到更早的时刻。
uint32_t
RkgHwfqCalcNextFs (RKG_HWFQ_QPC LastFs, RKG_HWFQ_QPC Period, RKG_HWFQ_QPC Now, RKG_HWFQ_QPC *NextFs)
{
  uint64_t Next;
  uint32_t Pushed = 0u;

  if (NextFs == NULL) {
    return RKG_HWFQ_UNKNOWN;
  }
  if (LastFs.Count == RKG_HWFQ_TIME_UNKNOWN || Period.Count == 0u ||
      LastFs.Count > (RKG_HWFQ_TARGET_NONE - Period.Count)) {
    NextFs->Count = RKG_HWFQ_TIME_UNKNOWN;
    return RKG_HWFQ_UNKNOWN;
  }
  Next = LastFs.Count + Period.Count;
  while (Next <= Now.Count && Pushed < RKG_HWFQ_MAX_PUSH) {
    if (Next > (RKG_HWFQ_TARGET_NONE - Period.Count)) {
      NextFs->Count = RKG_HWFQ_TIME_UNKNOWN;
      return RKG_HWFQ_UNKNOWN;
    }
    Next += Period.Count;
    Pushed++;
  }
  NextFs->Count = Next;
  return RKG_HWFQ_KNOWN;
}

// 到时判定。帧起点未知时按现在判：只知道目标时刻已经过去，下一步就要显示。
uint32_t
RkgHwfqCalcDue (RKG_HWFQ_QPC Target, RKG_HWFQ_QPC LastFs, RKG_HWFQ_QPC Period, RKG_HWFQ_QPC Now)
{
  RKG_HWFQ_QPC Next;

  if (RkgHwfqCalcNextFs(LastFs, Period, Now, &Next) == RKG_HWFQ_UNKNOWN) {
    return (Target.Count <= Now.Count) ? 1u : 0u;
  }
  return (Target.Count <= Next.Count) ? 1u : 0u;
}

// 两个矩形是否逐字段相同。
static uint32_t
RkgHwfqRectSame (const RKG_HWFQ_RECT *A, const RKG_HWFQ_RECT *B)
{
  return (A->Left == B->Left && A->Top == B->Top && A->Right == B->Right && A->Bottom == B->Bottom) ? 1u : 0u;
}

// 简单翻页判定。分配标识与地址不比：系统换一块形状相同的缓冲时，翻页仍是只换扫描地址的简单翻页。
uint32_t
RkgHwfqCalcSimple (const RKG_HWFQ_PLANE_CFG *Prev, const RKG_HWFQ_PLANE_CFG *Cur)
{
  if (Prev == NULL || Cur == NULL) {
    return 0u;
  }
  if (Cur->PlaneCount != 1u || Cur->Enabled != 1u || Cur->PostComposition != 0u || Cur->HdrMetaData != 0u) {
    return 0u;
  }
  if (Prev->Duration != Cur->Duration) {
    return 0u;
  }
  if (RkgHwfqRectSame(&Prev->SrcRect, &Cur->SrcRect) == 0u || RkgHwfqRectSame(&Prev->DstRect, &Cur->DstRect) == 0u ||
      RkgHwfqRectSame(&Prev->ClipRect, &Cur->ClipRect) == 0u) {
    return 0u;
  }
  if (Prev->Rotation != Cur->Rotation || Prev->Blend != Cur->Blend ||
      Prev->ColorSpaceType != Cur->ColorSpaceType || Prev->StretchQuality != Cur->StretchQuality ||
      Prev->SdrWhiteLevel != Cur->SdrWhiteLevel || Prev->AttrFlags != Cur->AttrFlags ||
      Prev->InputFlags != Cur->InputFlags) {
    return 0u;
  }
  if (Prev->AllocWidth != Cur->AllocWidth || Prev->AllocHeight != Cur->AllocHeight ||
      Prev->AllocPitch != Cur->AllocPitch || Prev->AllocFormat != Cur->AllocFormat ||
      Prev->AllocLayout != Cur->AllocLayout) {
    return 0u;
  }
  return 1u;
}

// 提交判定。次序固定，先失败的先生效：
//   0 未声明 → 交本体（入口与没有声明时逐字相同）；
//   1 读不出平面表 → 交本体，按起点返回；
//   2 冻结 → 交本体，不入队；
//   3 复杂翻页且本源某层队列不空 → 重试 0x6（HwFlipQueueDrainNeeded | HwFlipQueueDrainAllPlanes）；
//   4 简单翻页且该层已满 → 重试 0x2（HwFlipQueueDrainNeeded）；
//   5 涉及的各层队列都空且到时 → 立即交本体；
//   6 其余 → 入队。
// 只有队列确实不空时才回重试，因此不会出现"没有待处理的翻页却重试"的无效参数情形。
uint32_t
RkgHwfqCalcSubmit (const RKG_HWFQ_SUBMIT_IN *In, RKG_HWFQ_SUBMIT_OUT *Out)
{
  RKG_HWFQ_SUBMIT_OUT Local;

  if (Out == NULL) {
    Out = &Local;
  }
  Out->Action = RKG_HWFQ_ACT_PASS_THROUGH;
  Out->OutputFlags = RKG_HWFQ_FLAGS_NONE;
  Out->Reason = RKG_HWFQ_WHY_NONE;
  if (In == NULL) {
    return Out->Action;
  }
  if (In->Declared != 1u) {
    Out->Reason = RKG_HWFQ_WHY_NOT_DECLARED;
    return Out->Action;
  }
  if (In->TableOk != 1u) {
    Out->Reason = RKG_HWFQ_WHY_TABLE;
    return Out->Action;
  }
  if (In->Frozen != 0u) {
    Out->Reason = RKG_HWFQ_WHY_FROZEN;
    return Out->Action;
  }
  if (In->Complex != 0u && In->QueueBusy != 0u) {
    Out->Action = RKG_HWFQ_ACT_RETRY_BUSY;
    Out->OutputFlags = RKG_HWFQ_FLAGS_BUSY;
    Out->Reason = RKG_HWFQ_WHY_QUEUE_BUSY;
    return Out->Action;
  }
  if (In->Complex == 0u && In->LayerQueued >= RKG_HWFQ_DEPTH) {
    Out->Action = RKG_HWFQ_ACT_RETRY_FULL;
    Out->OutputFlags = RKG_HWFQ_FLAGS_FULL;
    Out->Reason = RKG_HWFQ_WHY_QUEUE_FULL;
    return Out->Action;
  }
  if (In->InvolvedEmpty != 0u && In->Due != 0u) {
    Out->Action = RKG_HWFQ_ACT_IMMEDIATE;
    return Out->Action;
  }
  Out->Action = RKG_HWFQ_ACT_ENQUEUE;
  return Out->Action;
}

const char *
RkgHwfqCalcActionName (uint32_t Action)
{
  switch (Action) {
    case RKG_HWFQ_ACT_PASS_THROUGH:
      return "pass through";
    case RKG_HWFQ_ACT_IMMEDIATE:
      return "immediate";
    case RKG_HWFQ_ACT_ENQUEUE:
      return "enqueue";
    case RKG_HWFQ_ACT_RETRY_BUSY:
      return "retry busy";
    case RKG_HWFQ_ACT_RETRY_FULL:
      return "retry full";
    default:
      return "unknown";
  }
}

const char *
RkgHwfqCalcReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWFQ_WHY_NONE:
      return "none";
    case RKG_HWFQ_WHY_NOT_DECLARED:
      return "not declared";
    case RKG_HWFQ_WHY_TABLE:
      return "plane table not readable";
    case RKG_HWFQ_WHY_FROZEN:
      return "frozen";
    case RKG_HWFQ_WHY_QUEUE_BUSY:
      return "a plane queue is not empty";
    case RKG_HWFQ_WHY_QUEUE_FULL:
      return "the plane queue is full";
    default:
      return "unknown";
  }
}

// 这一项是否涉及这一层。
static uint32_t
RkgHwfqItemLayer (const RKG_HWFQ_ITEM *Item, uint32_t Layer)
{
  return ((Item->LayerMask & (1u << Layer)) != 0u) ? 1u : 0u;
}

// 收进快照。装不进定长存储的调用（平面数超过三、HDR 元数据超过 64 字节）返回 0，调用方把它按复杂翻页立即交本体：
// 丢字段再回放会让系统看到另一次调用。脏矩形两项清 0，本体不读它们。
uint32_t
RkgHwfqCalcSnapTake (RKG_HWFQ_SNAP *Snap)
{
  uint32_t L;

  if (Snap == NULL || Snap->PlaneCount > RKG_HWFQ_LAYERS || Snap->Hdr.Size > RKG_HWFQ_HDR_MAX) {
    return 0u;
  }
  Snap->HdrValid = (Snap->HdrValid != 0u) ? 1u : 0u;
  Snap->PostValid = (Snap->PostValid != 0u) ? 1u : 0u;
  if (Snap->HdrValid == 0u) {
    Snap->Hdr.Size = 0u;
  }
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    Snap->Plane[L].CtxValid = (Snap->Plane[L].CtxValid != 0u) ? 1u : 0u;
    Snap->Plane[L].Attr.DirtyRectCnt = 0u;
    Snap->Plane[L].Attr.DirtyRects = 0u;
  }
  return 1u;
}

// 由快照重建一次调用的取值。ContextCount 按本体的用法写：本体只看它是否不小于 1 与第 0 项，所以有上下文数据时
// 写 1，没有时写 0。其余字段原值交回，不另做换算：本体读到的就是系统入队时给的。
uint32_t
RkgHwfqCalcSnapBuild (RKG_HWFQ_SNAP *Snap)
{
  uint32_t L;

  if (Snap == NULL || Snap->PlaneCount > RKG_HWFQ_LAYERS) {
    return 0u;
  }
  for (L = 0; L < Snap->PlaneCount; L++) {
    Snap->Plane[L].ContextCount = (Snap->Plane[L].CtxValid != 0u) ? 1u : 0u;
  }
  return 1u;
}

// 快照里某一层的配置。这一层不在调用里时返回 0：这一层最近的配置是更早的那一笔，调用方按复杂翻页处理。
uint32_t
RkgHwfqCalcSnapCfg (const RKG_HWFQ_SNAP *Snap, uint32_t Layer, RKG_HWFQ_PLANE_CFG *Cfg)
{
  const RKG_HWFQ_PLANE_SNAP *P;
  uint32_t                   L;

  if (Snap == NULL || Cfg == NULL || Layer >= RKG_HWFQ_LAYERS) {
    return 0u;
  }
  P = NULL;
  for (L = 0; L < Snap->PlaneCount && L < RKG_HWFQ_LAYERS; L++) {
    if (Snap->Plane[L].LayerIndex == Layer) {
      P = &Snap->Plane[L];
      break;
    }
  }
  if (P == NULL) {
    return 0u;
  }
  Cfg->PlaneCount = Snap->PlaneCount;
  Cfg->Enabled = P->InputFlags & 1u;
  Cfg->InputFlags = P->InputFlags;
  Cfg->AttrFlags = P->Attr.Flags;
  Cfg->SrcRect = P->Attr.SrcRect;
  Cfg->DstRect = P->Attr.DstRect;
  Cfg->ClipRect = P->Attr.ClipRect;
  Cfg->Rotation = P->Attr.Rotation;
  Cfg->Blend = P->Attr.Blend;
  Cfg->ColorSpaceType = P->Attr.ColorSpaceType;
  Cfg->StretchQuality = P->Attr.StretchQuality;
  Cfg->SdrWhiteLevel = P->Attr.SdrWhiteLevel;
  Cfg->AllocId = P->AllocId;
  Cfg->AllocWidth = P->AllocWidth;
  Cfg->AllocHeight = P->AllocHeight;
  Cfg->AllocPitch = P->AllocPitch;
  Cfg->AllocFormat = P->AllocFormat;
  Cfg->AllocLayout = P->AllocLayout;
  Cfg->Duration = Snap->Duration;
  Cfg->PostComposition = Snap->PostValid;
  Cfg->HdrMetaData = Snap->HdrValid;
  return 1u;
}

// 帧开始时的选择。复杂项只在全部队列空时入队，所以它只可能在队首；队首是复杂项时先单独判它。
uint32_t
RkgHwfqCalcSelect (const RKG_HWFQ_ITEM *Items, uint32_t Count, uint64_t NextFs,
                   uint32_t PendingTag, uint32_t Frozen, uint32_t *Decisions)
{
  uint32_t I;
  uint32_t L;
  uint32_t Start = 0u;
  uint32_t Replays = 0u;
  uint32_t Cancel[RKG_HWFQ_POOL];
  uint32_t Replay[RKG_HWFQ_POOL];

  if (Items == NULL || Decisions == NULL || Count == 0u) {
    return 0u;
  }
  if (Count > RKG_HWFQ_POOL) {
    Count = RKG_HWFQ_POOL;
  }
  for (I = 0; I < Count; I++) {
    Decisions[I] = RKG_HWFQ_DEC_KEEP;
    Cancel[I] = 0u;
    Replay[I] = 0u;
  }
  // 冻结（蓝屏之后）与未生效的一笔：本帧不选、不回放，等下一次帧开始。
  if (Frozen != 0u || PendingTag != 0u) {
    return 0u;
  }
  if (Items[0].Complex != 0u) {
    if (Items[0].TargetFlipTime > NextFs) {
      return 0u;                             // 没到时：本帧不回放任何项
    }
    for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
      uint32_t Behind = 0u;

      if (RkgHwfqItemLayer(&Items[0], L) == 0u) {
        continue;
      }
      for (I = 1u; I < Count; I++) {
        if (RkgHwfqItemLayer(&Items[I], L) != 0u && Items[I].TargetFlipTime <= NextFs) {
          Behind = 1u;
          break;
        }
      }
      if (Behind == 0u) {
        // 它涉及的某一层后面没有已到时的项：本帧只回放它，不把半个复杂项拆开。
        Decisions[0] = RKG_HWFQ_DEC_REPLAY;
        return 1u;
      }
    }
    // 每一层后面都有已到时的项：整项记取消，交给后面的项。
    Decisions[0] = RKG_HWFQ_DEC_CANCEL;
    Start = 1u;
  }
  // 每层取最后一项已到时的项回放，同层更早的已到时项记取消。
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    uint32_t Last = 0u;
    uint32_t Found = 0u;

    for (I = Start; I < Count; I++) {
      if (RkgHwfqItemLayer(&Items[I], L) != 0u && Items[I].TargetFlipTime <= NextFs) {
        Last = I;
        Found = 1u;
      }
    }
    if (Found == 0u) {
      continue;
    }
    Replay[Last] = 1u;
    for (I = Start; I < Count; I++) {
      if (I != Last && RkgHwfqItemLayer(&Items[I], L) != 0u && Items[I].TargetFlipTime <= NextFs) {
        Cancel[I] = 1u;
      }
    }
  }
  for (I = 0; I < Count; I++) {
    if (Replay[I] != 0u) {
      Decisions[I] = RKG_HWFQ_DEC_REPLAY;
      Replays++;
    } else if (Cancel[I] != 0u) {
      Decisions[I] = RKG_HWFQ_DEC_CANCEL;
    }
  }
  return Replays;
}

// 取消判定。成组的复杂项要么整组取消，要么整组保留。整组保留时它是这一层的"屏障"：请求的那一段里
// 位于屏障之前的项也不取消，只取消组后面的项。理由：同步取消的范围必须连续到该层最后提交的那一项
// （hardware-flip-queue.md 的"取消"一节），跨过一个保留的组去取消它前面的项会留下缺口。
// 已写进影子寄存器的编号不在 Items 里，请求比它小或相等时这一段的头一项就在队列里。
uint32_t
RkgHwfqCalcCancel (const RKG_HWFQ_ITEM *Items, uint32_t Count,
                   const RKG_HWFQ_CANCEL_REQ *Req, uint32_t ReqCount,
                   RKG_HWFQ_CANCEL_OUT *Out)
{
  uint32_t On[RKG_HWFQ_LAYERS];
  uint64_t Id[RKG_HWFQ_LAYERS];
  uint32_t Group[RKG_HWFQ_POOL];    // 1 = 成组复杂项可以整组取消
  uint32_t I;
  uint32_t L;
  uint32_t R;
  uint32_t Remove = 0u;

  if (Out == NULL) {
    return 0u;
  }
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    On[L] = 0u;
    Id[L] = 0u;
    Out->PresentIdCancelled[L] = 0u;
  }
  for (I = 0; I < RKG_HWFQ_POOL; I++) {
    Group[I] = 0u;
    Out->Remove[I] = 0u;
  }
  if (Req != NULL) {
    for (R = 0; R < ReqCount; R++) {
      if (Req[R].Layer < RKG_HWFQ_LAYERS) {
        On[Req[R].Layer] = 1u;
        Id[Req[R].Layer] = Req[R].PresentId;
      }
    }
  }
  if (Items == NULL || Count == 0u) {
    return 0u;
  }
  if (Count > RKG_HWFQ_POOL) {
    Count = RKG_HWFQ_POOL;
  }
  // 先定每个成组复杂项能否整组取消：组内每一层都在请求里，且每层请求的编号不大于组内该层的编号。
  for (I = 0; I < Count; I++) {
    uint32_t Whole = 1u;

    if (Items[I].Complex == 0u) {
      continue;
    }
    for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
      if (RkgHwfqItemLayer(&Items[I], L) == 0u) {
        continue;
      }
      if (On[L] == 0u || Id[L] > Items[I].PresentId[L]) {
        Whole = 0u;
        break;
      }
    }
    Group[I] = Whole;
  }
  // 每层从请求的编号起取一段；段里第一个不能整组取消的复杂项是屏障，只取消它后面的项。
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    uint32_t Barrier = 0u;
    uint32_t HaveBarrier = 0u;

    if (On[L] == 0u) {
      continue;
    }
    for (I = 0; I < Count; I++) {
      if (RkgHwfqItemLayer(&Items[I], L) != 0u && Items[I].PresentId[L] >= Id[L] &&
          Items[I].Complex != 0u && Group[I] == 0u) {
        Barrier = I;
        HaveBarrier = 1u;
        break;
      }
    }
    for (I = 0; I < Count; I++) {
      if (RkgHwfqItemLayer(&Items[I], L) == 0u || Items[I].PresentId[L] < Id[L] ||
          (HaveBarrier != 0u && I <= Barrier)) {
        continue;
      }
      if (Items[I].Complex != 0u && Group[I] == 0u) {
        continue;                            // 第二个及以后的保留组同样不动
      }
      if (Out->PresentIdCancelled[L] == 0u) {
        Out->PresentIdCancelled[L] = Items[I].PresentId[L];
      }
      Out->Remove[I] = 1u;
    }
  }
  for (I = 0; I < Count; I++) {
    if (Out->Remove[I] != 0u) {
      Remove++;
    }
  }
  return Remove;
}

// 取消 DDI 的参数核对。CancelFlips 的平面表由系统给，最多三层；CancelQueuedFlips 按一个平面调用。指向平面数据的
// 指针在调用前就按系统结构读过，所以这里只判数值。次序：源号、平面数、数组、层号。
uint32_t
RkgHwfqCalcCancelCheck (uint32_t Source, uint32_t PlaneCount, uint32_t PlanesNull, const uint32_t *Layers,
                        uint32_t *Why, uint32_t *BadLayer)
{
  uint32_t I;

  if (Why != NULL) {
    *Why = RKG_HWFQ_CANCEL_WHY_NONE;
  }
  if (BadLayer != NULL) {
    *BadLayer = RKG_HWFQ_LAYER_NONE;
  }
  if (Source >= RKG_HWFQ_SOURCES) {
    if (Why != NULL) {
      *Why = RKG_HWFQ_CANCEL_WHY_SOURCE;
    }
    return 0u;
  }
  if (PlaneCount == 0u || PlaneCount > RKG_HWFQ_LAYERS) {
    if (Why != NULL) {
      *Why = RKG_HWFQ_CANCEL_WHY_PLANES;
    }
    return 0u;
  }
  if (PlanesNull != 0u || Layers == NULL) {
    if (Why != NULL) {
      *Why = RKG_HWFQ_CANCEL_WHY_ARRAY;
    }
    return 0u;
  }
  for (I = 0; I < PlaneCount; I++) {
    if (Layers[I] == RKG_HWFQ_LAYER_NONE) {
      if (Why != NULL) {
        *Why = RKG_HWFQ_CANCEL_WHY_ARRAY;
      }
      return 0u;
    }
    if (Layers[I] >= RKG_HWFQ_LAYERS) {
      if (Why != NULL) {
        *Why = RKG_HWFQ_CANCEL_WHY_LAYER;
      }
      if (BadLayer != NULL) {
        *BadLayer = Layers[I];
      }
      return 0u;
    }
  }
  return 1u;
}

// 取消参数异常原因的名字。原因串同时用在原因行与单测里。
const char *
RkgHwfqCalcCancelWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_HWFQ_CANCEL_WHY_NONE:
      return "none";
    case RKG_HWFQ_CANCEL_WHY_ARGS:
      return "pArgs is NULL";
    case RKG_HWFQ_CANCEL_WHY_SOURCE:
      return "the source id is out of range";
    case RKG_HWFQ_CANCEL_WHY_PLANES:
      return "the plane count is zero or above the plane limit";
    case RKG_HWFQ_CANCEL_WHY_ARRAY:
      return "the plane pointer array or one of its entries is NULL";
    case RKG_HWFQ_CANCEL_WHY_LAYER:
      return "the layer index is out of range";
    default:
      return "unknown";
  }
}

// 取消日志的限频：一次取消一项，前 8 次逐条，此后每 256 次一行。系统取消时常是同一原因连发，逐条写会把日志占满。
uint32_t
RkgHwfqCalcCancelLogDue (uint32_t Calls)
{
  if (Calls == 0u) {
    return 0u;
  }
  if (Calls <= RKG_HWFQ_CANCEL_LOG_FIRST) {
    return 1u;
  }
  return ((Calls % RKG_HWFQ_CANCEL_LOG_EVERY) == 0u) ? 1u : 0u;
}

// 列出这一笔记账要写的日志条目。编号 0 的层不列：第 1 版翻页与模式切换没有编号，系统没有为它们建翻页项。
uint32_t
RkgHwfqCalcRetire (uint32_t Mask, const uint64_t *Ids, uint32_t Shown, uint64_t ShownAt,
                   RKG_HWFQ_LOG_RET *Out, uint32_t Max)
{
  uint32_t L;
  uint32_t N = 0u;

  if (Ids == NULL || Out == NULL) {
    return 0u;
  }
  for (L = 0u; L < RKG_HWFQ_LAYERS && N < Max; L++) {
    if ((Mask & (1u << L)) == 0u || Ids[L] == 0ull) {
      continue;
    }
    Out[N].Layer = L;
    Out[N].PresentId = Ids[L];
    Out[N].Timestamp = (Shown != 0u) ? ShownAt : 0ull;
    N++;
  }
  return N;
}

// 已显示一笔的判定（规则见 dispout_hwfq.h 的 RkgHwfqCalcLate）。帧开始等距，相位由 FirstFs 给出：把目标时刻按整帧
// 折到 FirstFs 的相位上，得到目标之后的第一次帧开始 Vt。FirstFs 晚于 Vt 是系统交来晚；确认晚于 Vt 与 FirstFs 中较晚
// 的一次半帧以上是驱动侧晚。两项可以同时成立：交来晚的一笔，驱动仍应在写入之后的第一次帧开始显示。
uint32_t
RkgHwfqCalcLate (RKG_HWFQ_QPC Target, RKG_HWFQ_QPC FirstFs, RKG_HWFQ_QPC Shown, RKG_HWFQ_QPC Period,
                 RKG_HWFQ_QPC Nominal)
{
  uint64_t F = Period.Count;
  uint64_t Steps;
  uint64_t Vt;          // 目标之后的第一次帧开始
  uint64_t Earliest;    // 最早可以显示的那一次帧开始
  uint32_t Out = 0u;

  if (Target.Count == RKG_HWFQ_TIME_UNKNOWN || Target.Count == RKG_HWFQ_TARGET_NONE ||
      FirstFs.Count == RKG_HWFQ_TIME_UNKNOWN || Shown.Count == RKG_HWFQ_TIME_UNKNOWN) {
    return 0u;
  }
  if (F == 0ull || Nominal.Count == 0ull ||
      F * RKG_HWFQ_PERIOD_TOLERANCE < Nominal.Count * (RKG_HWFQ_PERIOD_TOLERANCE - 1u) ||
      F * RKG_HWFQ_PERIOD_TOLERANCE > Nominal.Count * (RKG_HWFQ_PERIOD_TOLERANCE + 1u)) {
    return 0u;                                  // 帧长不可用：按它折出的帧开始没有意义
  }
  if (Target.Count <= FirstFs.Count) {
    Steps = (FirstFs.Count - Target.Count) / F;
    Vt = FirstFs.Count - Steps * F;
  } else {
    Steps = (Target.Count - FirstFs.Count + F - 1ull) / F;
    if (Steps > (RKG_HWFQ_TARGET_NONE - FirstFs.Count) / F) {
      return 0u;                                // 目标远得算不出帧开始（回绕域）
    }
    Vt = FirstFs.Count + Steps * F;
  }
  Earliest = Vt;
  if (FirstFs.Count > Vt) {
    Out |= RKG_HWFQ_LATE_OS;
    Earliest = FirstFs.Count;
  }
  if (Earliest > RKG_HWFQ_TARGET_NONE - F / 2u) {
    return Out;
  }
  if (Shown.Count > Earliest + F / 2u) {
    Out |= RKG_HWFQ_LATE_DRIVER;
  }
  return Out;
}

// 节拍口。位 = 目标号（RKG_DISP_PORT_BIT 与 RKG_DISP_TGT_BIT_DP 同一个口径），两个 HDMI 口排在目标 2 之前。
uint32_t
RkgHwfqCalcPacePort (uint32_t TargetMask, uint32_t ReadyMask, uint32_t OffMask)
{
  uint32_t Port;
  uint32_t Bit;

  for (Port = 0u; Port < RKG_HWFQ_SOURCES; Port++) {
    Bit = 1u << Port;
    if ((TargetMask & Bit) != 0u && (ReadyMask & Bit) != 0u && (OffMask & Bit) == 0u) {
      return Port;
    }
  }
  return RKG_HWFQ_PACE_NONE;
}

// 帧开始时刻的取值：本源的节拍口记的那一次帧开始（PortFs）优先，没有节拍口或它还没记下帧开始时取 Global。
// 两个口、目标 2 各进各的帧开始中断，中断里写的那个全局值属于最后进中断的 VP；一笔的写入时刻与已显示时刻都要与
// FirstFs 同一个相位，否则按整帧折出的窗口起点会错一帧，判晚（RkgHwfqCalcLate）随之错。判据见
// docs/display/scanout/hw-flip-queue/design.md 的 "DSP-SCAN-HWFQ-LATE" 一节。
RKG_HWFQ_QPC
RkgHwfqCalcStamp (uint32_t PacePort, RKG_HWFQ_QPC PortFs, RKG_HWFQ_QPC Global)
{
  if (PacePort < RKG_HWFQ_SOURCES && PortFs.Count != RKG_HWFQ_TIME_UNKNOWN) {
    return PortFs;
  }
  return Global;
}

// 环形缓冲的下一个下标。项数为 0 时返回 0，调用方据此判"没有缓冲"。
uint32_t
RkgHwfqCalcLogNext (uint32_t Index, uint32_t Entries)
{
  if (Entries == 0u) {
    return 0u;
  }
  Index++;
  if (Index >= Entries) {
    Index = 0u;
  }
  return Index;
}

// 日志缓冲核对。指针为空时按释放处理（WDK 允许系统在此时销毁缓冲，DDI 必须返回 STATUS_SUCCESS）；
// 指针非空而项数为 0 时没有可写的项，拒绝。
uint32_t
RkgHwfqCalcLogBufferCheck (uint32_t Source, uint32_t Layer, uint32_t Entries, uint32_t PtrNull,
                           uint32_t *Reason)
{
  if (Reason != NULL) {
    *Reason = RKG_HWFQ_LOGBUF_WHY_NONE;
  }
  if (Source >= RKG_HWFQ_SOURCES) {
    if (Reason != NULL) {
      *Reason = RKG_HWFQ_LOGBUF_WHY_SOURCE;
    }
    return RKG_HWFQ_LOGBUF_REJECT;
  }
  if (Layer >= RKG_HWFQ_LAYERS) {
    if (Reason != NULL) {
      *Reason = RKG_HWFQ_LOGBUF_WHY_LAYER;
    }
    return RKG_HWFQ_LOGBUF_REJECT;
  }
  if (PtrNull != 0u) {
    return RKG_HWFQ_LOGBUF_RELEASE;
  }
  if (Entries == 0u) {
    if (Reason != NULL) {
      *Reason = RKG_HWFQ_LOGBUF_WHY_ENTRIES;
    }
    return RKG_HWFQ_LOGBUF_REJECT;
  }
  return RKG_HWFQ_LOGBUF_ACCEPT;
}

// UpdateFlipQueueLog 与 SetInterruptTargetPresentId 的越界判定：越界时按现行做法返回成功、出参写 0，
// 所以这里只回答"能不能取这一层的记录"。
uint32_t
RkgHwfqCalcLogIndexOk (uint32_t Source, uint32_t Layer)
{
  return (Source < RKG_HWFQ_SOURCES && Layer < RKG_HWFQ_LAYERS) ? 1u : 0u;
}

// 日志缓冲拒绝原因的名字。原因串同时用在拒绝行与单测里。
const char *
RkgHwfqCalcLogBufWhyName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWFQ_LOGBUF_WHY_NONE:
      return "ok";
    case RKG_HWFQ_LOGBUF_WHY_SOURCE:
      return "the source id is out of range";
    case RKG_HWFQ_LOGBUF_WHY_LAYER:
      return "the layer index is out of range";
    case RKG_HWFQ_LOGBUF_WHY_ENTRIES:
      return "a buffer with zero entries has no room for a log entry";
    case RKG_HWFQ_LOGBUF_WHY_ARGS:
      return "pArgs is NULL";
    default:
      return "unknown";
  }
}

// 取下一条要写的下标。没有缓冲（指针为 0 或项数为 0）时丢弃，按这一层给过没有分两种：系统会在某一层第一次翻页
// 之前给出缓冲，之后也可以在没有未完成的请求时释放、再给新的；停显示时系统先释放缓冲、再交（或交了还没生效的）
// 关平面一笔就落在"给过、已释放"一种。
uint32_t
RkgHwfqCalcLogPut (const RKG_HWFQ_LOGRING *Ring, uint32_t *Index, uint32_t *Next)
{
  if (Ring == NULL) {
    return RKG_HWFQ_LOGPUT_DROP;
  }
  if (Ring->Buffer == 0u || Ring->Entries == 0u) {
    return (Ring->Given != 0u) ? RKG_HWFQ_LOGPUT_RELEASED : RKG_HWFQ_LOGPUT_DROP;
  }
  if (Index != NULL) {
    *Index = Ring->Index;
  }
  if (Next != NULL) {
    *Next = RkgHwfqCalcLogNext(Ring->Index, Ring->Entries);
  }
  return RKG_HWFQ_LOGPUT_WRITE;
}

// 换缓冲或释放。下标从 0 起：文档没有写起始下标，按"下一个空位是第 0 项"处理。释放不清 Given：之后丢弃的
// 条目要与"从没给过"分开写原因。
void
RkgHwfqCalcLogSet (RKG_HWFQ_LOGRING *Ring, uint64_t Buffer, uint32_t Entries)
{
  if (Ring == NULL) {
    return;
  }
  Ring->Buffer = Buffer;
  Ring->Entries = (Buffer != 0u) ? Entries : 0u;
  Ring->Index = 0u;
  if (Ring->Entries != 0u) {
    Ring->Given = 1u;
  }
}

// 类型 18 的上报判定。FS_FIELD 开着时，任一层的中断目标不是 UINT64_MAX 就上报（目标为 0 与目标还没到的帧开始都报）：
// 系统的垂直同步计数按上报次数加 1，帧统计的刷新次数由它而来，跳过的帧开始不会被补数。三层都是 UINT64_MAX 时系统
// 已按两段式关掉垂直同步，不报。
uint32_t
RkgHwfqCalcNotify (uint32_t VsyncOn, const uint64_t *Targets, uint32_t Layers)
{
  uint32_t L;

  if (VsyncOn == 0u || Targets == NULL) {
    return 0u;
  }
  if (Layers > RKG_HWFQ_LAYERS) {
    Layers = RKG_HWFQ_LAYERS;
  }
  for (L = 0; L < Layers; L++) {
    if (Targets[L] != RKG_HWFQ_TARGET_NONE) {
      return 1u;
    }
  }
  return 0u;
}
