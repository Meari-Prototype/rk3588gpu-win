// dispout_hwfq.c：硬件翻转队列的实体——每源每层的翻页日志环、日志写入与中断目标，队列的入队与帧开始时的回放，
// 以及取消；五个 DDI：设日志缓冲（PASSIVE），更新日志写指针、设中断目标、取消排队中的翻转与按平面取消（设备
// 中断级）。
// 文档：DSP-SCAN-HWFQ
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统的规则见微软的 hardware-flip-queue.md 与 d3dkmddi.h 的 DXGK_FLIPQUEUE_LOG_ENTRY、
// DXGKDDI_SETFLIPQUEUELOGBUFFER、DXGKDDI_UPDATEFLIPQUEUELOG、DXGKDDI_SETINTERRUPTTARGETPRESENTID、
// DXGKDDI_CANCELQUEUEDFLIPS、DXGKDDI_CANCELFLIPS；判定写成纯函数在 dispout_hwfq_calc.c。理由写在
// docs/display/scanout/hw-flip-queue/design.md 的 LOG、RPT 与 CAN 几节。
//
// IRQL：SetFlipQueueLogBuffer 为 PASSIVE（写日志行）；设备中断级的 DDI 与 RkgDispHwfqLogRetire 不写日志、不拿锁、
// 不分配，只改 RKG_DISP 里本模块的记录。原因行与取消行分两段：设备中断级只置"待写"（越界与入参为空的对象与取值
// 放在 Hwfq.Pend 与 Hwfq.CancelLog，两种丢弃的待写位放在每层的 DroppedPending 与 ReleasedPending），由 DPC 调
// RkgDispHwfqLogDrain 写出、并在那一刻才置"已经写过"的位。原因：GpuLogWrite 在 IRQL 高于 DISPATCH 时直接返回，
// 中断级写不出任何一行。
// 队列、日志下标与中断目标只在中断同步里改：设备中断级进来时本来就在同步里，低于设备中断级时经
// RkgDispMpoRecSync 进入。
#include "dispout.h"
#include "dispout_hwfq.h"
#include "dispout_hwfq_k.h"

// 纯函数按三层、三源定长：内核侧的平面上限与源个数必须与它一致，否则层位图与快照的下标会越界。
C_ASSERT(RKG_HWFQ_LAYERS == RKG_DISP_MPO_MAX_PLANES);
C_ASSERT(RKG_HWFQ_SOURCES == RKG_DISP_SRC_COUNT);

// 统计行的最小间隔：10 秒，单位与 GpuNow100ns 相同（100 ns）。
#define RKG_DISP_HWFQ_STATS_100NS (10ull * 1000ull * 1000ull * 10ull)

// 一次判晚要的节拍口数据。LastFs 与 Period 是节拍口记的帧开始计数与帧长（0 = 还不知道）；
// Nominal 是正在扫的那组时序折成同一口径的帧长（0 = 时序还没记下）。
typedef struct _RKG_DISP_HWFQ_PACE {
  uint32_t Port;      // 节拍口（RKG_HWFQ_PACE_NONE = 没有）
  uint64_t LastFs;
  uint64_t Period;
  uint64_t Nominal;
} RKG_DISP_HWFQ_PACE, *PRKG_DISP_HWFQ_PACE;

// 本文件内部的前向声明：入口的判定与帧开始时的回放都要记写入时刻，两处都排在生效记账之前。
static VOID RkgDispHwfqNoteWrite(_Inout_ PRKG_DISP_HWFQ_SOURCE Queue, _In_ uint32_t Mask,
                                 _In_ const RKG_DISP_HWFQ_PACE *Pace, _In_ uint64_t Now, _In_ uint64_t Target);

// 建上下文与销毁上下文时清空本模块的一段。上下文的内存由系统清零，这里再走一遍，使销毁路径与建立路径共用一处；
// 只清驱动自己的记录，不访问系统给的日志缓冲。
VOID
RkgDispHwfqReset (_Inout_ PRKG_DISP Disp)
{
  if (Disp == NULL) {
    return;
  }
  RtlZeroMemory(&Disp->Hwfq, sizeof(Disp->Hwfq));
}

// 没有显示上下文时的原因行：那些调用没有可以放待写记录的上下文，用文件级的一份（同 dispout_ddcci.c 的失败
// 去重）。设备中断级置 NoContextPending，PASSIVE 的 SetFlipQueueLogBuffer 或下一次 DPC 写出并置 NoContextSeen；
// NoContextCalls 计这类调用的次数，写出的那一行带上它。
// 这几个静态变量与 RkgDispHwfqLogDrain 不分级别：DPC 在每一档都会调它，低档时队列与待写记录恒为空。
static volatile LONG s_hwfqNoContextSeen;
static volatile LONG s_hwfqNoContextPending;
static volatile LONG s_hwfqNoContextCalls;
static volatile LONG s_hwfqNoContextSource;
static volatile LONG s_hwfqNoContextLayer;

// 取消 DDI 的名字（取消日志行用）：Where 取 RKG_DISP_HWFQ_CANCEL_*。
static PCSTR
RkgDispHwfqCancelName (_In_ ULONG Where)
{
  return (Where == RKG_DISP_HWFQ_CANCEL_QUEUED_FLIPS) ? "CancelQueuedFlips" : "CancelFlips";
}

// 把设备中断级积累的原因行写出来（DPC 里调，DISPATCH；调用点在 dispout_irq.c 的 RkgDispDpc，紧接多平面翻页的
// 日志环之后）。下列原因各写第一行，之后只计数：
//   每源每层没有日志缓冲而丢弃，分"从没给过缓冲"（W：系统违反了先给缓冲的约定）与"缓冲已被释放"（I：系统收回
//   缓冲之后不再要这一条，停显示时常见）两种；两个中断级的 DDI 的两种原因（入参为空、源或层越界）；没有显示
//   上下文的调用。
// 两个中断级的 DDI 的每种原因有自己的格与计数，所以一种原因在等或已经写过，不影响另一种的第一行。
// "已经写过"的位在这里才置，所以中断级只承担一次计数与一格待写。
VOID
RkgDispHwfqLogDrain (_Inout_ PRKG_DISP Disp)
{
  ULONG Source;
  ULONG Layer;
  ULONG Bit;

  if (Disp != NULL) {
    for (Source = 0; Source < RKG_DISP_SRC_COUNT; Source++) {
      for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
        PRKG_DISP_HWFQ_LAYER Lay = &Disp->Hwfq.Layer[Source][Layer];

        // 两种原因各写一行，已经写过的只计数。
        if (InterlockedExchange(&Lay->DroppedPending, 0) != 0 && InterlockedExchange(&Lay->DroppedSeen, 1) == 0) {
          GpuLog('W', "disp.hwfq: source %lu layer %lu has no flip queue log buffer, the entry was dropped (%ld dropped "
                 "so far; the system provides the buffer before the first flip of the layer)",
                 Source, Layer, (LONG)InterlockedCompareExchange(&Lay->Dropped, 0, 0));
        }
        if (InterlockedExchange(&Lay->ReleasedPending, 0) != 0 && InterlockedExchange(&Lay->ReleasedSeen, 1) == 0) {
          LONG Released = InterlockedCompareExchange(&Lay->Released, 0, 0);

          GpuLog('I', "disp.hwfq: source %lu layer %lu log buffer was released, %ld retired %s dropped (last present "
                 "id %llu)", Source, Layer, Released, (Released == 1) ? "entry" : "entries",
                 (ULONG64)InterlockedCompareExchange64(&Lay->ReleasedLastId, 0, 0));
        }
      }
    }
    for (Bit = 0; Bit < RKG_DISP_HWFQ_BAD_COUNT; Bit++) {
      RKG_DISP_HWFQ_PEND *P = &Disp->Hwfq.Pend[Bit];
      ULONG               AtSource;
      ULONG               AtLayer;
      ULONG64             AtTarget;
      LONG                Calls;
      LONG                Mask;

      // 只认 READY：填字段的一方最后才置这一值，DPC 不会读到半份。
      if (InterlockedCompareExchange(&P->Kind, 0, 0) != RKG_DISP_HWFQ_PEND_READY) {
        continue;                               // 空或正在填：下一次 DPC 再看
      }
      AtSource = (ULONG)P->Source;
      AtLayer = (ULONG)P->Layer;
      AtTarget = P->Target;
      Mask = (LONG)(1ul << Bit);
      // 先置"已经写过"再清 Kind：反过来时两条之间进来的一次调用会再排一条，同一原因写第二次。
      (VOID)InterlockedOr(&Disp->Hwfq.BadSeen, Mask);
      (VOID)InterlockedExchange(&P->Kind, RKG_DISP_HWFQ_PEND_NONE);
      Calls = InterlockedCompareExchange(&Disp->Hwfq.BadCalls[Bit], 0, 0);
      if (Bit == RKG_DISP_HWFQ_BAD_UPDATE_NIL) {
        GpuLog('W', "disp.hwfq: UpdateFlipQueueLog refused: pArgs NULL -> STATUS_SUCCESS (%ld such calls so far)",
               Calls);
      } else if (Bit == RKG_DISP_HWFQ_BAD_UPDATE_RANGE) {
        GpuLog('W', "disp.hwfq: UpdateFlipQueueLog source %lu layer %lu: the source or layer is out of range -> index "
               "0, STATUS_SUCCESS (%ld such calls so far)", AtSource, AtLayer, Calls);
      } else if (Bit == RKG_DISP_HWFQ_BAD_TARGET_NIL) {
        GpuLog('W', "disp.hwfq: SetInterruptTargetPresentId refused: pArgs NULL -> STATUS_SUCCESS (%ld such calls so "
               "far)", Calls);
      } else {
        GpuLog('W', "disp.hwfq: SetInterruptTargetPresentId source %lu layer %lu target %llu: the source or layer is "
               "out of range -> not stored, STATUS_SUCCESS (%ld such calls so far)",
               AtSource, AtLayer, (unsigned long long)AtTarget, Calls);
      }
    }
    // 入队判定的两种重试原因：每源每种原因一行，带上对象（源、层、平面数、编号）、判定的依据（队列里的项数）与目标时刻。
    for (Source = 0; Source < RKG_DISP_SRC_COUNT; Source++) {
      PRKG_DISP_HWFQ_SOURCE Q = &Disp->Hwfq.Src[Source];

      for (Bit = 0; Bit < RKG_DISP_HWFQ_RETRY_COUNT; Bit++) {
        RKG_DISP_HWFQ_RETRY_PEND *P = &Q->RetryPend[Bit];
        ULONG                     AtLayer;
        ULONG                     Planes;
        ULONG64                   AtPresentId;
        ULONG                     AtCount;
        ULONG64                   AtTarget;
        LONG                      Calls;
        LONG                      Mask;

        if (InterlockedCompareExchange(&P->Kind, 0, 0) != RKG_DISP_HWFQ_PEND_READY) {
          continue;                             // 空或正在填：下一次 DPC 再看
        }
        AtLayer = (ULONG)P->Layer;
        Planes = (ULONG)P->Planes;
        AtPresentId = P->PresentId;
        AtCount = (ULONG)P->Count;
        AtTarget = P->Target;
        Mask = (LONG)(1ul << Bit);
        (VOID)InterlockedOr(&Q->RetrySeen, Mask);
        (VOID)InterlockedExchange(&P->Kind, RKG_DISP_HWFQ_PEND_NONE);
        Calls = InterlockedCompareExchange(&Q->RetryCalls[Bit], 0, 0);
        if (Bit == RKG_DISP_HWFQ_RETRY_BUSY) {
          GpuLog('I', "disp.hwfq: source %lu layer %lu: a complex flip (planes %lu, first present id %llu) arrived while "
                 "the plane queue holds %lu item(s); target flip time %llu -> STATUS_RETRY with output flags 0x%lx "
                 "(HwFlipQueueDrainNeeded | HwFlipQueueDrainAllPlanes), %ld such calls so far",
                 Source, AtLayer, Planes, (unsigned long long)AtPresentId, AtCount, (unsigned long long)AtTarget,
                 (ULONG)RKG_HWFQ_FLAGS_BUSY, Calls);
        } else {
          GpuLog('I', "disp.hwfq: source %lu layer %lu: a simple flip (planes %lu, first present id %llu) arrived while "
                 "this layer's queue holds %lu item(s) (depth %lu); target flip time %llu -> STATUS_RETRY with output "
                 "flags 0x%lx (HwFlipQueueDrainNeeded), %ld such calls so far",
                 Source, AtLayer, Planes, (unsigned long long)AtPresentId, AtCount, (ULONG)RKG_HWFQ_DEPTH,
                 (unsigned long long)AtTarget, (ULONG)RKG_HWFQ_FLAGS_FULL, Calls);
        }
      }
    }
    // 取消 DDI 的行：设备中断级记进环（一次取消的结果行，或一类参数异常的原因行），这里按序号写出。写方跑过一圈
    // 盖掉的只计数，与多平面翻页的日志环同一个做法。
    {
      LONG Write = InterlockedCompareExchange(&Disp->Hwfq.CancelLogSeq, 0, 0);
      LONG Lost = 0;

      for (;;) {
        RKG_DISP_HWFQ_CANCEL_LOG  Rec;
        RKG_DISP_HWFQ_CANCEL_LOG *Slot;
        LONG                      Read = InterlockedCompareExchange(&Disp->Hwfq.CancelLogRead, 0, 0);
        LONG                      Next;
        LONG                      S1;
        LONG                      S2;

        if (Read >= Write) {
          break;
        }
        Next = (Write - Read > (LONG)RKG_DISP_HWFQ_CANCEL_LOG_RING) ? (Write - (LONG)RKG_DISP_HWFQ_CANCEL_LOG_RING + 1)
                                                                    : (Read + 1);
        Slot = &Disp->Hwfq.CancelLog[(ULONG)(Next - 1) % RKG_DISP_HWFQ_CANCEL_LOG_RING];
        S1 = InterlockedCompareExchange(&Slot->Seq, 0, 0);
        if (S1 == 0) {
          break;                                      // 写侧还在写这一槽：下一次 DPC 再取
        }
        RtlCopyMemory(&Rec, Slot, sizeof(Rec));
        S2 = InterlockedCompareExchange(&Slot->Seq, 0, 0);
        if (InterlockedCompareExchange(&Disp->Hwfq.CancelLogRead, Next, Read) != Read) {
          continue;                                   // 另一个 DPC 先取走了
        }
        Lost += Next - Read - 1;
        if (S1 != Next || S2 != Next) {
          Lost++;                                     // 拷的时候被更新的记录盖掉了
          continue;
        }
        if (Rec.Refuse != 0u) {
          if (Rec.Refuse < RKG_HWFQ_CANCEL_WHY_COUNT) {
            LONG Calls = InterlockedCompareExchange(&Disp->Hwfq.CancelRefused[Rec.Refuse], 0, 0);

            if (Rec.Refuse == RKG_HWFQ_CANCEL_WHY_ARGS) {
              GpuLog('W', "disp.hwfq: %s refused: %s -> STATUS_SUCCESS, no present id cancelled (%ld such refusals so "
                     "far)", RkgDispHwfqCancelName(Rec.Where), RkgHwfqCalcCancelWhyName(Rec.Refuse), Calls);
            } else {
              GpuLog('W', "disp.hwfq: %s source %lu plane count %lu layer %ld plane %ld refused: %s -> STATUS_SUCCESS, "
                     "no present id cancelled (%ld such refusals so far; sources 0-%lu, layers 0-%lu, 1-%lu planes)",
                     RkgDispHwfqCancelName(Rec.Where), Rec.Source, Rec.PlaneCount,
                     (Rec.Layer == RKG_HWFQ_LAYER_NONE) ? -1L : (LONG)Rec.Layer,
                     (Rec.Plane == RKG_HWFQ_LAYER_NONE) ? -1L : (LONG)Rec.Plane,
                     RkgHwfqCalcCancelWhyName(Rec.Refuse), Calls, (ULONG)RKG_HWFQ_SOURCES - 1u,
                     (ULONG)RKG_HWFQ_LAYERS - 1u, (ULONG)RKG_HWFQ_LAYERS);
            }
          }
        } else {
          GpuLog('I', "disp.hwfq: %s source %lu cancel #%ld: requested layer mask 0x%llx, present ids %llu/%llu/%llu, "
                 "cancelled from %llu/%llu/%llu, %lu item(s) removed, %lu left; latched present ids %llu/%llu/%llu",
                 RkgDispHwfqCancelName(Rec.Where), Rec.Source, Rec.Calls, (unsigned long long)Rec.Mask,
                 (unsigned long long)Rec.Req[0], (unsigned long long)Rec.Req[1], (unsigned long long)Rec.Req[2],
                 (unsigned long long)Rec.Res[0], (unsigned long long)Rec.Res[1], (unsigned long long)Rec.Res[2],
                 Rec.Removed, Rec.Left, (unsigned long long)Rec.Latched[0], (unsigned long long)Rec.Latched[1],
                 (unsigned long long)Rec.Latched[2]);
        }
      }
      if (Lost != 0) {
        GpuLog('W', "disp.hwfq: cancel log: %ld line(s) were overwritten before the DPC wrote them (%ld so far)", Lost,
               (LONG)InterlockedAdd(&Disp->Hwfq.CancelLogLost, Lost));
      }
    }
  }
  if (InterlockedExchange(&s_hwfqNoContextPending, 0) != 0 &&
      InterlockedExchange(&s_hwfqNoContextSeen, 1) == 0) {
    GpuLog('W', "disp.hwfq: a flip queue DDI was called without a display context (last source %ld layer %ld, %ld such "
           "calls so far): the call was answered without touching a queue",
           s_hwfqNoContextSource, s_hwfqNoContextLayer,
           (LONG)InterlockedCompareExchange(&s_hwfqNoContextCalls, 0, 0));
  }
}

#if RKG_DDI_LEVEL >= 30

// 系统给出的声明结论（qai.c 每次 DRIVERCAPS 重算）。显示一侧只看它，不看开关的原始值。
BOOLEAN
RkgDispHwfqDeclared (_In_opt_ PRKG_DISP Disp)
{
  PGPU_DEVICE Dev = (Disp != NULL) ? Disp->Owner : NULL;

  return (Dev != NULL && Dev->Hwfq.Declared != 0u) ? TRUE : FALSE;
}

// 本源至少一层有日志缓冲（系统在某层第一次翻页之前给出）：类型 18 的第二个输入。任意 IRQL。
BOOLEAN
RkgDispHwfqLogBuf (_In_opt_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer)
{
  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Layer >= RKG_HWFQ_LAYERS) {
    return FALSE;
  }
  return ((ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Hwfq.Layer[Source][Layer].Ring.Buffer, 0, 0) !=
          0ull)
             ? TRUE
             : FALSE;
}

BOOLEAN
RkgDispHwfqLogBufAny (_In_opt_ PRKG_DISP Disp, _In_ ULONG Source)
{
  ULONG Layer;

  for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
    if (RkgDispHwfqLogBuf(Disp, Source, Layer) != FALSE) {
      return TRUE;
    }
  }
  return FALSE;
}

// 任一源的队列还有项：只原子读 Count，与在中断同步里改队列的一方不冲突。
BOOLEAN
RkgDispHwfqQueueNonEmpty (_In_opt_ PRKG_DISP Disp)
{
  ULONG Source;

  if (Disp == NULL) {
    return FALSE;
  }
  for (Source = 0; Source < RKG_DISP_SRC_COUNT; Source++) {
    if (InterlockedCompareExchange(&Disp->Hwfq.Src[Source].Count, 0, 0) != 0) {
      return TRUE;
    }
  }
  return FALSE;
}

// 蓝屏之后置的冻结位：ISR 不回放、入口不入队、取消不取项。
static BOOLEAN
RkgDispHwfqFrozen (_In_ PRKG_DISP Disp)
{
  return (InterlockedCompareExchange(&Disp->Hwfq.Frozen, 0, 0) != 0) ? TRUE : FALSE;
}

// 冻结（蓝屏的 SystemDisplayEnable 调）：只置一次冻结位，不改队列、不写日志——蓝屏路径可以在任意 IRQL，日志在那里
// 写不出来，队列也由系统随后的重启重建。此后 ISR 不选不回放、入口不入队、取消不取项。
VOID
RkgDispHwfqFreeze (_Inout_ PRKG_DISP Disp)
{
  if (Disp != NULL) {
    (VOID)InterlockedExchange(&Disp->Hwfq.Frozen, 1);
  }
}

// 关停位图：PortPowerOff 非 0 的口（与 dispout_irq.c 的生效确认集合同一口径）。
static uint32_t
RkgDispHwfqOffMask (_In_ PRKG_DISP Disp)
{
  return ((Disp->Mon.PortPowerOff[RKG_DISP_PORT0] != 0) ? RKG_DISP_PORT_BIT(RKG_DISP_PORT0) : 0u) |
         ((Disp->Mon.PortPowerOff[RKG_DISP_PORT1] != 0) ? RKG_DISP_PORT_BIT(RKG_DISP_PORT1) : 0u);
}

// KeQueryPerformanceCounter 的频率（每秒的计数）：第一次取到之后存在 Hwfq.QpcFreq。0 = 取不到。
// 任意 IRQL：KeQueryPerformanceCounter 可以在 DIRQL 调。
static uint64_t
RkgDispHwfqQpcFreq (_Inout_ PRKG_DISP Disp)
{
  LARGE_INTEGER Freq;
  uint64_t      Out;

  Out = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Hwfq.QpcFreq, 0, 0);
  if (Out != 0ull) {
    return Out;
  }
  Freq.QuadPart = 0;
  (VOID)KeQueryPerformanceCounter(&Freq);
  Out = (uint64_t)Freq.QuadPart;
  if (Out != 0ull) {
    (VOID)InterlockedExchange64((volatile LONG64 *)&Disp->Hwfq.QpcFreq, (LONG64)Out);
  }
  return Out;
}

// 名义帧长：节拍口正在扫的那组时序的一帧折成 KeQueryPerformanceCounter 的计数（总行数 × 行总像素 ÷ 像素时钟
// × 每秒的计数；像素时钟以 kHz 记，所以要再除以 1000）。名义时序还没发布或频率取不到时返回 0，判晚按"帧长不可用"不计。
// 名义时序由 PASSIVE 的提交模式经中断同步发布，DIRQL 读到的是一份完整的。
static uint64_t
RkgDispHwfqNominal (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint64_t Freq)
{
  const RKG_DISP_VRR_PORT *Vrr;

  if (Port >= RKG_DISP_TGT_COUNT || Freq == 0ull) {
    return 0ull;
  }
  Vrr = &Disp->Vrr[Port];
  if (Vrr->Stale != 0u || Vrr->Vnom == 0u || Vrr->Htotal == 0u || Vrr->PclkKhz == 0u) {
    return 0ull;
  }
  return ((uint64_t)Vrr->Vnom * (uint64_t)Vrr->Htotal * Freq) / ((uint64_t)Vrr->PclkKhz * 1000ull);
}

// 源的节拍口与判晚要的三个量：按纯函数取第一个就绪且没关停的口，读它记的帧开始计数与帧长（ISR 每帧记一次），
// 再按 Hwfq.QpcFreq 与这一口的时序折算名义帧长。没有节拍口时各项为 0（Port 为 RKG_HWFQ_PACE_NONE），
// 调用方按"帧长还不知道"处理。返回 1 = 有节拍口。
static uint32_t
RkgDispHwfqClock (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _Out_ RKG_DISP_HWFQ_PACE *Pace)
{
  RtlZeroMemory(Pace, sizeof(*Pace));
  Pace->Port = RkgHwfqCalcPacePort((uint32_t)Disp->Src[Source].TargetMask, RkgDispReadyMask(Disp),
                                   RkgDispHwfqOffMask(Disp));
  if (Pace->Port >= RKG_DISP_TGT_COUNT) {
    Pace->Port = RKG_HWFQ_PACE_NONE;
    return 0u;
  }
  Pace->LastFs = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Hwfq.Clk[Pace->Port].Fs, 0, 0);
  Pace->Period = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Hwfq.Clk[Pace->Port].Period, 0, 0);
  Pace->Nominal = RkgDispHwfqNominal(Disp, Pace->Port, RkgDispHwfqQpcFreq(Disp));
  return 1u;
}

// 记一条翻页日志。由生效记账在中断同步里或 ISR 里调用：不拿锁、不分配、不写日志行。
// 编号为 0 的项（第 1 版翻页与模式切换没有编号）不进日志，系统的翻页状态里也没有它们。
VOID
RkgDispHwfqLogRetire (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer, _In_ ULONG64 PresentId,
                      _In_ ULONG64 Timestamp)
{
  PRKG_DISP_HWFQ_LAYER              Lay;
  volatile DXGK_FLIPQUEUE_LOG_ENTRY *Ring;
  uint32_t                          Index = 0u;
  uint32_t                          Next = 0u;
  uint32_t                          Put;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Layer >= RKG_HWFQ_LAYERS) {
    return;
  }
  if (PresentId == 0ull || RkgDispHwfqDeclared(Disp) == FALSE) {
    return;
  }
  if (RkgDispHwfqFrozen(Disp) != FALSE) {
    return;
  }
  Lay = &Disp->Hwfq.Layer[Source][Layer];
  Put = RkgHwfqCalcLogPut(&Lay->Ring, &Index, &Next);
  if (Put != RKG_HWFQ_LOGPUT_WRITE) {
    // 两种丢弃都计 Dropped；原因行由 DPC 写，写出时才置对应的 Seen。
    (VOID)InterlockedIncrement(&Lay->Dropped);
    if (Put == RKG_HWFQ_LOGPUT_RELEASED) {
      (VOID)InterlockedExchange64(&Lay->ReleasedLastId, (LONG64)PresentId);
      (VOID)InterlockedIncrement(&Lay->Released);
      (VOID)InterlockedExchange(&Lay->ReleasedPending, 1);
    } else {
      (VOID)InterlockedExchange(&Lay->DroppedPending, 1);
    }
    return;
  }
  Ring = (volatile DXGK_FLIPQUEUE_LOG_ENTRY *)(ULONG_PTR)Lay->Ring.Buffer;
  Ring[Index].PresentId = PresentId;
  Ring[Index].PresentTimestamp = Timestamp;
  // 条目先写完再换下标：读侧看到新下标时两个字段已经可见。
  (VOID)InterlockedExchange((volatile LONG *)&Lay->Ring.Index, (LONG)Next);
  if (Timestamp == 0ull) {
    (VOID)InterlockedIncrement(&Lay->Cancelled);
  } else {
    (VOID)InterlockedIncrement(&Lay->Shown);
  }
}

// 清空的位置名（日志行用）：Where 取 RKG_DISP_HWFQ_FLUSH_*。
static PCSTR
RkgDispHwfqFlushName (_In_ ULONG Where)
{
  switch (Where) {
    case RKG_DISP_HWFQ_FLUSH_VIDPN:
      return "commit vidpn";
    case RKG_DISP_HWFQ_FLUSH_SCAN_V1:
      return "set scan address (version 1)";
    case RKG_DISP_HWFQ_FLUSH_MPO_V1:
      return "multiplane overlay (version 1)";
    case RKG_DISP_HWFQ_FLUSH_TDR_RESET:
      return "tdr reset";
    case RKG_DISP_HWFQ_FLUSH_TDR_RESTART:
      return "tdr restart";
    case RKG_DISP_HWFQ_FLUSH_HANDBACK:
      return "stop handback";
    case RKG_DISP_HWFQ_FLUSH_DESTROY:
      return "destroy";
    default:
      return "unknown";
  }
}

// 清空的请求与结果，经中断同步在调用点与中断同步体之间传。Entries 是清掉的项数，Cancelled 是记成已取消的条数
// （每层一条，比项数多）。
typedef struct _RKG_DISP_HWFQ_FLUSH {
  PRKG_DISP Disp;
  ULONG     Source;      // RKG_HWFQ_FLUSH_ALL = 全部源
  ULONG     Where;       // RKG_DISP_HWFQ_FLUSH_*
  BOOLEAN   Log;         // 非 0 = 每项记已取消；0 = 丢弃不记
  ULONG     Entries;
  ULONG     Cancelled;
} RKG_DISP_HWFQ_FLUSH;

// 中断同步体：按源清队列。记已取消的一支逐项、逐层写一条已取消的日志（编号 0 的层不写，RkgDispHwfqLogRetire
// 自己跳过）；丢弃的一支不写日志，把各层的日志环指针清空——系统在这些时刻重建自己的翻页状态，缓存的指针不能
// 留到它给下一份缓冲之后。两支都按层计 flushed。队列清空后保留各层"最近一次执行的配置"：那是最近一次真的执行
// 的那一笔，之后简单翻页的判定以它为基线。不拿锁、不分配。
static BOOLEAN
RkgDispHwfqFlushSync (PVOID Ctx)
{
  RKG_DISP_HWFQ_FLUSH *F = (RKG_DISP_HWFQ_FLUSH *)Ctx;
  ULONG                SrcCount = RkgDispSourceCount(F->Disp);
  ULONG                Source;
  ULONG                Layer;
  ULONG                I;
  ULONG                Count;

  for (Source = 0; Source < SrcCount; Source++) {
    PRKG_DISP_HWFQ_SOURCE Queue;

    if (F->Source != RKG_HWFQ_FLUSH_ALL && F->Source != Source) {
      continue;
    }
    Queue = &F->Disp->Hwfq.Src[Source];
    Count = (ULONG)Queue->Count;
    if (Count > RKG_HWFQ_POOL) {
      Count = RKG_HWFQ_POOL;
    }
    if (F->Log != FALSE) {
      for (I = 0; I < Count; I++) {
        for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
          if ((Queue->Item[I].LayerMask & (1u << Layer)) == 0u || Queue->Item[I].PresentId[Layer] == 0ull) {
            continue;                       // 编号 0 的层是第 1 版翻页与模式切换，系统没有为它们建翻页项
          }
          RkgDispHwfqLogRetire(F->Disp, Source, Layer, Queue->Item[I].PresentId[Layer], 0ull);
          F->Cancelled++;
        }
      }
    } else {
      for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
        RkgHwfqCalcLogSet(&F->Disp->Hwfq.Layer[Source][Layer].Ring, 0ull, 0u);
      }
    }
    for (I = 0; I < Count; I++) {
      for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
        if ((Queue->Item[I].LayerMask & (1u << Layer)) != 0u) {
          (VOID)InterlockedIncrement(&F->Disp->Hwfq.Flushed[Source][Layer]);
        }
      }
    }
    F->Entries += Count;
    Queue->Count = 0;
  }
  return TRUE;
}

// 清空一个源或全部源的队列（调用点见 dispout_vidpn.c 的提交、dispout_flip.c 的两个第 1 版入口、ddi.c 的两处超时
// 恢复、dispout_post.c 的停机交回与 dispout_core.c 的停设备）。进入中断同步之后再改队列。队列为空时什么也不做；
// 每处第一次真正清掉项时写一行——系统保证那些时刻队列已经空了，0 项的行只是噪声。
// 超时恢复的两处排在关窗之前：清空之后 RkgDispHwfqIsr 没有可回放的项，不会再写窗口表、扫描地址与 CFG_DONE。
VOID
RkgDispHwfqFlush (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ BOOLEAN Log, _In_ ULONG Where)
{
  RKG_DISP_HWFQ_FLUSH F;
  LONG                 Mask;

  if (Disp == NULL || Where >= RKG_DISP_HWFQ_FLUSH_COUNT) {
    return;
  }
  if (Source != RKG_HWFQ_FLUSH_ALL && Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  F.Disp = Disp;
  F.Source = Source;
  F.Where = Where;
  F.Log = Log;
  F.Entries = 0u;
  F.Cancelled = 0u;
  RkgDispMpoRecSync(Disp, RkgDispHwfqFlushSync, &F);
  if (F.Entries == 0u) {
    return;
  }
  Mask = (LONG)(1ul << Where);
  if ((InterlockedOr(&Disp->Hwfq.FlushSeen, Mask) & Mask) != 0) {
    return;                                   // 这一处已经写过一行，此后只计数（统计行的 flushed）
  }
  if (Source == RKG_HWFQ_FLUSH_ALL) {
    GpuLog((Log != FALSE) ? 'W' : 'I', "disp.hwfq: source all queue flushed (%s): %lu entries dropped, %lu logged "
           "cancelled", RkgDispHwfqFlushName(Where), F.Entries, F.Cancelled);
  } else {
    GpuLog((Log != FALSE) ? 'W' : 'I', "disp.hwfq: source %lu queue flushed (%s): %lu entries dropped, %lu logged "
           "cancelled", Source, RkgDispHwfqFlushName(Where), F.Entries, F.Cancelled);
  }
}

// 设备中断级记下一条原因行。Bit 是 RKG_DISP_HWFQ_BAD_* 的一位：先按这一位计数，抢到这一格（NONE → CLAIM）才填
// 字段，填完置 READY 交给 DPC；该原因已经写过一行（BadSeen 的位）或已有一条在等时只计数。字段填写与发布分两步，
// DPC 只认 READY，不会读到半份。每种原因各有自己的格与计数：另一种原因在等不会挡掉这一种的第一行。
static VOID
RkgDispHwfqNotePending (_Inout_ PRKG_DISP Disp, _In_ ULONG Bit, _In_ ULONG Source, _In_ ULONG Layer,
                        _In_ ULONG64 Target)
{
  RKG_DISP_HWFQ_PEND *P = &Disp->Hwfq.Pend[Bit];
  LONG                Mask = (LONG)(1ul << Bit);

  (VOID)InterlockedIncrement(&Disp->Hwfq.BadCalls[Bit]);
  if ((InterlockedOr(&Disp->Hwfq.BadSeen, 0) & Mask) != 0) {
    return;                                   // 这一种原因的原因行已经写过，此后只计数
  }
  if (InterlockedCompareExchange(&P->Kind, RKG_DISP_HWFQ_PEND_CLAIM, RKG_DISP_HWFQ_PEND_NONE) !=
      RKG_DISP_HWFQ_PEND_NONE) {
    return;                                   // 这一种原因已有一条在等，DPC 会把它写出来
  }
  P->Source = (LONG)Source;
  P->Layer = (LONG)Layer;
  P->Target = Target;
  (VOID)InterlockedExchange(&P->Kind, RKG_DISP_HWFQ_PEND_READY);
}

// 设备中断级没有显示上下文：记下一条待写（没有 RKG_DISP，放在文件级的一份）并计数。已经写过一行之后只计数。
static VOID
RkgDispHwfqNoteNoContext (_In_ ULONG Source, _In_ ULONG Layer)
{
  (VOID)InterlockedIncrement(&s_hwfqNoContextCalls);
  if (InterlockedCompareExchange(&s_hwfqNoContextSeen, 0, 0) != 0) {
    return;
  }
  s_hwfqNoContextSource = (LONG)Source;
  s_hwfqNoContextLayer = (LONG)Layer;
  (VOID)InterlockedExchange(&s_hwfqNoContextPending, 1);
}

// 设日志缓冲与释放共用的中断同步体：换指针与项数，下标从 0 起；换之前那一份的项数写回上下文供日志行用。
typedef struct _RKG_DISP_HWFQ_LOG_SET {
  PRKG_DISP Disp;
  ULONG     Source;
  ULONG     Layer;
  uint64_t  Buffer;
  uint32_t  Entries;
  uint32_t  Previous;
} RKG_DISP_HWFQ_LOG_SET;

static BOOLEAN
RkgDispHwfqLogSetSync (PVOID Ctx)
{
  RKG_DISP_HWFQ_LOG_SET *S = (RKG_DISP_HWFQ_LOG_SET *)Ctx;
  PRKG_DISP_HWFQ_LAYER   Lay = &S->Disp->Hwfq.Layer[S->Source][S->Layer];

  S->Previous = Lay->Ring.Entries;
  RkgHwfqCalcLogSet(&Lay->Ring, S->Buffer, S->Entries);
  return TRUE;
}

// 2.9：翻转队列的日志缓冲（PASSIVE）。指针为空时按释放处理并一律返回成功（WDK 要求此时必须成功，系统正要销毁
// 缓冲）；源号或层号越界、指针非空而项数为 0 时按无效参数拒绝。入参结构为空也算拒绝，返回成功（这个 DDI 的返回
// 码在两种情形下都是成功之外没有别的选择，见 design.md 的 LOG 一节）。没有显示上下文时没有可记的层，返回成功并
// 写原因。这个 DDI 在 PASSIVE，可以直接写日志。
NTSTATUS
RkgDispHwfqSetFlipQueueLogBuffer (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETFLIPQUEUELOGBUFFER pArgs)
{
  PGPU_DEVICE            Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP              Disp;
  RKG_DISP_HWFQ_LOG_SET  Set;
  uint32_t               Result;
  uint32_t               Why = RKG_HWFQ_LOGBUF_WHY_NONE;
  BOOLEAN                PtrNull;
  ULONG                  Source;
  ULONG                  Layer;
  ULONG                  Entries;

  if (pArgs == NULL) {
    // 入参结构为空：没有对象可写，返回成功，按原因去重写一行并计数。
    LONG Mask = (LONG)(1ul << RKG_HWFQ_LOGBUF_WHY_ARGS);

    Disp = (Dev != NULL) ? Dev->Disp : NULL;
    if (Disp != NULL) {
      LONG Count = InterlockedIncrement(&Disp->Hwfq.Refused[RKG_HWFQ_LOGBUF_WHY_ARGS]);

      if ((InterlockedOr(&Disp->Hwfq.RefusedSeen, Mask) & Mask) == 0) {
        GpuLog('W', "disp.hwfq: SetFlipQueueLogBuffer refused: %s -> STATUS_SUCCESS (%ld refusals so far)",
               RkgHwfqCalcLogBufWhyName(RKG_HWFQ_LOGBUF_WHY_ARGS), Count);
      }
    } else {
      (VOID)InterlockedIncrement(&s_hwfqNoContextCalls);
      if (InterlockedExchange(&s_hwfqNoContextSeen, 1) == 0) {
        GpuLog('W', "disp.hwfq: SetFlipQueueLogBuffer refused: %s with no display context -> STATUS_SUCCESS (%ld such "
               "calls so far)", RkgHwfqCalcLogBufWhyName(RKG_HWFQ_LOGBUF_WHY_ARGS),
               (LONG)InterlockedCompareExchange(&s_hwfqNoContextCalls, 0, 0));
      }
    }
    return STATUS_SUCCESS;
  }
  Source = (ULONG)pArgs->VidPnSourceId;
  Layer = (ULONG)pArgs->LayerIndex;
  Entries = (ULONG)pArgs->NumberOfEntries;
  PtrNull = (pArgs->LogBufferAddress == NULL) ? TRUE : FALSE;
  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  if (Disp == NULL) {
    // 没有显示上下文：没有可记的层，返回成功并写原因（第一次）。设备中断级记下的同一条待写也在这里一并写掉。
    LONG Calls;

    (VOID)InterlockedExchange(&s_hwfqNoContextPending, 0);
    Calls = InterlockedIncrement(&s_hwfqNoContextCalls);
    if (InterlockedExchange(&s_hwfqNoContextSeen, 1) == 0) {
      GpuLog('W', "disp.hwfq: SetFlipQueueLogBuffer source %lu layer %lu entries %lu buffer %p: there is no display "
             "context, the buffer is not used -> STATUS_SUCCESS (%ld such calls so far)",
             Source, Layer, Entries, pArgs->LogBufferAddress, Calls);
    }
    return STATUS_SUCCESS;
  }
  Result = RkgHwfqCalcLogBufferCheck((uint32_t)Source, (uint32_t)Layer, (uint32_t)Entries,
                                     (PtrNull != FALSE) ? 1u : 0u, &Why);

  // 释放。源号或层号越界时没有可清的记录，按原因计数并写原因（同一原因第一次）后照旧返回成功。
  if (PtrNull != FALSE) {
    if (Result == RKG_HWFQ_LOGBUF_REJECT) {
      LONG Mask = (LONG)(1ul << Why);
      LONG Count;

      Count = InterlockedIncrement(&Disp->Hwfq.Refused[Why]);
      if ((InterlockedOr(&Disp->Hwfq.RefusedSeen, Mask) & Mask) == 0) {
        GpuLog('W', "disp.hwfq: SetFlipQueueLogBuffer release with source %lu layer %lu: %s -> nothing to release, "
               "STATUS_SUCCESS (%ld refusals so far)", Source, Layer, RkgHwfqCalcLogBufWhyName(Why), Count);
      }
      return STATUS_SUCCESS;
    }
    Set.Disp = Disp;
    Set.Source = Source;
    Set.Layer = Layer;
    Set.Buffer = 0ull;
    Set.Entries = 0u;
    Set.Previous = 0u;
    RkgDispMpoRecSync(Disp, RkgDispHwfqLogSetSync, &Set);
    GpuLog('I', "disp.hwfq: source %lu layer %lu log buffer released (%lu entries were in use)",
           Source, Layer, (ULONG)Set.Previous);
    return STATUS_SUCCESS;
  }

  // 指针非空：越界与项数为 0 是真正的拒绝。
  if (Result == RKG_HWFQ_LOGBUF_REJECT) {
    LONG Mask = (LONG)(1ul << Why);

    (VOID)InterlockedIncrement(&Disp->Hwfq.Refused[Why]);
    if ((InterlockedOr(&Disp->Hwfq.RefusedSeen, Mask) & Mask) == 0) {
      GpuLog('W', "disp.hwfq: SetFlipQueueLogBuffer refused: source %lu layer %lu entries %lu buffer %p -> "
             "STATUS_INVALID_PARAMETER (%s; sources 0-%lu, layers 0-%lu)",
             Source, Layer, Entries, pArgs->LogBufferAddress, RkgHwfqCalcLogBufWhyName(Why),
             (ULONG)RKG_HWFQ_SOURCES - 1u, (ULONG)RKG_HWFQ_LAYERS - 1u);
    }
    return STATUS_INVALID_PARAMETER;
  }
  Set.Disp = Disp;
  Set.Source = Source;
  Set.Layer = Layer;
  Set.Buffer = (uint64_t)(ULONG_PTR)pArgs->LogBufferAddress;
  Set.Entries = (uint32_t)Entries;
  Set.Previous = 0u;
  RkgDispMpoRecSync(Disp, RkgDispHwfqLogSetSync, &Set);
  if (InterlockedCompareExchange(&Disp->Hwfq.Layer[Source][Layer].SetSeen, 1, 0) == 0) {
    GpuLog('I', "disp.hwfq: source %lu layer %lu log buffer %p entries %lu", Source, Layer,
           pArgs->LogBufferAddress, Entries);
  }
  return STATUS_SUCCESS;
}

// 中断同步里读一层的当前下标。出参写"下一条要写的下标"：系统据此知道哪几项已经写完。
typedef struct _RKG_DISP_HWFQ_INDEX {
  PRKG_DISP Disp;
  ULONG     Source;
  ULONG     Layer;
  ULONG     Index;
} RKG_DISP_HWFQ_INDEX;

static BOOLEAN
RkgDispHwfqIndexSync (PVOID Ctx)
{
  RKG_DISP_HWFQ_INDEX *C = (RKG_DISP_HWFQ_INDEX *)Ctx;
  PRKG_DISP_HWFQ_LAYER Lay = &C->Disp->Hwfq.Layer[C->Source][C->Layer];

  C->Index = (ULONG)InterlockedCompareExchange((volatile LONG *)&Lay->Ring.Index, 0, 0);
  return TRUE;
}

// 一层的日志写下标（类型 18 的每层一项）：走与 UpdateFlipQueueLog 同一段中断同步，读到的下标与 ISR 的写入互斥。
// 没有缓冲或源、层越界时返回 0。DISPATCH 或更低。
ULONG
RkgDispHwfqLogIndex (_In_opt_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer)
{
  RKG_DISP_HWFQ_INDEX C;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Layer >= RKG_HWFQ_LAYERS) {
    return 0u;
  }
  C.Disp = Disp;
  C.Source = Source;
  C.Layer = Layer;
  C.Index = 0u;
  RkgDispMpoRecSync(Disp, RkgDispHwfqIndexSync, &C);
  return C.Index;
}

// 这一次垂直同步要不要上报类型 18：FS_FIELD 开着且任一层的中断目标不是 UINT64_MAX 时每次都报，目标编号还没到的
// 帧开始也报（系统按上报次数数刷新）。判定在纯函数 RkgHwfqCalcNotify；这里只取三层的中断目标与 FS_FIELD 镜像。
BOOLEAN
RkgDispHwfqNotifyWanted (_In_opt_ PRKG_DISP Disp, _In_ ULONG Source)
{
  uint64_t Targets[RKG_HWFQ_LAYERS];
  ULONG    Mirror;
  ULONG    Layer;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return FALSE;
  }
  for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
    Targets[Layer] =
        (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Hwfq.Layer[Source][Layer].Target, 0, 0);
  }
  Mirror = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IrqEnable, 0, 0);
  return RkgHwfqCalcNotify(((Mirror & RKG_DISP_VOP2_INT_FS_FIELD) != 0u) ? 1u : 0u, Targets, RKG_HWFQ_LAYERS) != 0u
             ? TRUE
             : FALSE;
}

// 2.9：翻转队列的日志写指针（设备中断级）。本驱动的日志在生效记账里随条目写入推进下标，这里只把当前下标交回。
// 源号或层号越界时出参写 0、记下待写的原因（DPC 写一行）；入参为空时只记下待写。两者都返回成功：WDK 要求这个
// DDI 总是返回成功。
NTSTATUS
RkgDispHwfqUpdateFlipQueueLog (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_UPDATEFLIPQUEUELOG pArgs)
{
  PGPU_DEVICE         Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP           Disp;
  RKG_DISP_HWFQ_INDEX C;
  ULONG               Source;
  ULONG               Layer;

  if (pArgs == NULL) {
    // 入参结构为空：设备中断级写不出日志，记下一条待写。
    Disp = (Dev != NULL) ? Dev->Disp : NULL;
    if (Disp != NULL) {
      RkgDispHwfqNotePending(Disp, RKG_DISP_HWFQ_BAD_UPDATE_NIL, 0u, 0u, 0ull);
    } else {
      (VOID)InterlockedIncrement(&s_hwfqNoContextCalls);
    }
    return STATUS_SUCCESS;
  }
  pArgs->FirstFreeFlipQueueLogEntryIndex = 0u;
  Source = (ULONG)pArgs->VidPnSourceId;
  Layer = (ULONG)pArgs->LayerIndex;
  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  if (Disp == NULL) {
    RkgDispHwfqNoteNoContext(Source, Layer);
    return STATUS_SUCCESS;
  }
  if (RkgHwfqCalcLogIndexOk((uint32_t)Source, (uint32_t)Layer) == 0u) {
    RkgDispHwfqNotePending(Disp, RKG_DISP_HWFQ_BAD_UPDATE_RANGE, Source, Layer, 0ull);
    return STATUS_SUCCESS;
  }
  C.Disp = Disp;
  C.Source = Source;
  C.Layer = Layer;
  C.Index = 0u;
  RkgDispMpoRecSync(Disp, RkgDispHwfqIndexSync, &C);
  pArgs->FirstFreeFlipQueueLogEntryIndex = C.Index;
  return STATUS_SUCCESS;
}

// 中断同步里存一层的 VSync 中断目标。
typedef struct _RKG_DISP_HWFQ_TARGET {
  PRKG_DISP Disp;
  ULONG     Source;
  ULONG     Layer;
  ULONG64   Target;
} RKG_DISP_HWFQ_TARGET;

static BOOLEAN
RkgDispHwfqTargetSync (PVOID Ctx)
{
  RKG_DISP_HWFQ_TARGET *C = (RKG_DISP_HWFQ_TARGET *)Ctx;
  PRKG_DISP_HWFQ_LAYER  Lay = &C->Disp->Hwfq.Layer[C->Source][C->Layer];

  (VOID)InterlockedExchange64((volatile LONG64 *)&Lay->Target, (LONG64)C->Target);
  return TRUE;
}

// 2.9：系统要求的 VSync 中断目标 PresentId（设备中断级）。WDK 要求这个 DDI 总是返回成功；越界与入参为空都只记下
// 待写的原因、返回成功。目标为 UINT64_MAX 表示此后不要中断，为 0 表示每个垂直同步都要。
NTSTATUS
RkgDispHwfqSetInterruptTargetPresentId (IN_CONST_HANDLE hAdapter,
                                        IN_CONST_PDXGKARG_SETINTERRUPTTARGETPRESENTID pArgs)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP            Disp;
  RKG_DISP_HWFQ_TARGET C;
  ULONG                Source;
  ULONG                Layer;

  if (pArgs == NULL) {
    // 入参结构为空：设备中断级写不出日志，记下一条待写。
    Disp = (Dev != NULL) ? Dev->Disp : NULL;
    if (Disp != NULL) {
      RkgDispHwfqNotePending(Disp, RKG_DISP_HWFQ_BAD_TARGET_NIL, 0u, 0u, 0ull);
    } else {
      (VOID)InterlockedIncrement(&s_hwfqNoContextCalls);
    }
    return STATUS_SUCCESS;
  }
  Source = (ULONG)pArgs->VidPnSourceId;
  Layer = (ULONG)pArgs->LayerIndex;
  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  if (Disp == NULL) {
    RkgDispHwfqNoteNoContext(Source, Layer);
    return STATUS_SUCCESS;
  }
  if (RkgHwfqCalcLogIndexOk((uint32_t)Source, (uint32_t)Layer) == 0u) {
    RkgDispHwfqNotePending(Disp, RKG_DISP_HWFQ_BAD_TARGET_RANGE, Source, Layer,
                           (ULONG64)pArgs->InterruptTargetPresentId);
    return STATUS_SUCCESS;
  }
  C.Disp = Disp;
  C.Source = Source;
  C.Layer = Layer;
  C.Target = (ULONG64)pArgs->InterruptTargetPresentId;
  RkgDispMpoRecSync(Disp, RkgDispHwfqTargetSync, &C);
  return STATUS_SUCCESS;
}

// ---- 第 3 版入口的判定、快照入队与回放（DSP-SCAN-HWFQ-SUB） ---------------------------------------------------------
// 判决由纯函数 RkgHwfqCalcSubmit 给（次序见 design.md 的 SUB 一节），本段只负责取它的输入、保存快照与入队。
// 队列只在中断同步里改：入口在 PASSIVE 或 DISPATCH 到达时经 RkgDispMpoRecSync 进去，设备中断级到达时本来就在里面。

// 一源一层的队列项数：层位图里有这一位的项都算。
static ULONG
RkgDispHwfqLayerQueued (_In_ const PRKG_DISP_HWFQ_SOURCE Queue, _In_ ULONG Layer)
{
  ULONG I;
  ULONG N = 0;

  for (I = 0; I < (ULONG)Queue->Count && I < RKG_HWFQ_POOL; I++) {
    if ((Queue->Item[I].LayerMask & (1u << Layer)) != 0u) {
      N++;
    }
  }
  return N;
}

// 这一层最后收下的配置：队列里最后一项涉及这一层的项（队尾那一项）；队列空时取最近一次执行的那一笔。
// 没有时返回 0，调用方按复杂翻页处理。中断同步里跑，只读队列。
static uint32_t
RkgDispHwfqLayerPrev (_In_ PRKG_DISP_HWFQ_SOURCE Queue, _In_ ULONG Layer, _Out_ RKG_HWFQ_PLANE_CFG *Cfg)
{
  LONG I = Queue->Count;

  if (I > (LONG)RKG_HWFQ_POOL) {
    I = (LONG)RKG_HWFQ_POOL;
  }
  for (; I > 0; I--) {
    if ((Queue->Item[I - 1].LayerMask & (1u << Layer)) != 0u) {
      return RkgHwfqCalcSnapCfg(&Queue->Snap[I - 1], (uint32_t)Layer, Cfg);
    }
  }
  if (Queue->ExecValid[Layer] != 0) {
    *Cfg = Queue->Exec[Layer];
    return 1u;
  }
  return 0u;
}

// 一次调用涉及的层：平面表里的层号取并集；关全部平面的调用（平面数 0）每一层的配置都变，取三层。
static uint32_t
RkgDispHwfqSnapMask (_In_ const RKG_HWFQ_SNAP *Snap)
{
  uint32_t Mask = 0u;
  uint32_t I;

  if (Snap->PlaneCount == 0u) {
    return (1u << RKG_HWFQ_LAYERS) - 1u;
  }
  for (I = 0; I < Snap->PlaneCount && I < RKG_HWFQ_LAYERS; I++) {
    if (Snap->Plane[I].LayerIndex < RKG_HWFQ_LAYERS) {
      Mask |= 1u << Snap->Plane[I].LayerIndex;
    }
  }
  return Mask;
}

// 把系统给的一次调用拆进快照：字段按原值、指针只留"有没有"与所指的内容、分配的形状按本驱动的分配记录取。
// 只读系统结构与分配记录，不拿锁、不分配，任意 IRQL。回放时本体读到的就是入队那一刻系统给的值。
static VOID
RkgDispHwfqSnapNote (_In_ PGPU_DEVICE Dev, _Out_ RKG_HWFQ_SNAP *Snap,
                     _In_ const DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 *Arg)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  const DXGK_PRIMARYCONTEXTDATA        *Ctx;
  RKG_HWFQ_PLANE_SNAP                  *S;
  RKG_DISP_FLIP_ALLOC                   Alloc;
  uint32_t                              I;
  uint32_t                              N;

  RtlZeroMemory(Snap, sizeof(*Snap));
  Snap->TargetFlipTime = (uint64_t)Arg->TargetFlipTime;
  Snap->Source = (uint32_t)Arg->VidPnSourceId;
  Snap->InputFlags = (uint32_t)Arg->InputFlags.Value;
  Snap->PlaneCount = (uint32_t)Arg->PlaneCount;
  Snap->Duration = (uint32_t)Arg->Duration;
  if (Arg->pPostComposition != NULL) {
    Snap->PostValid = 1u;
    Snap->Post.Flags = (uint32_t)Arg->pPostComposition->Flags.Value;
    Snap->Post.SrcRect.Left = (uint32_t)(int32_t)Arg->pPostComposition->SrcRect.left;
    Snap->Post.SrcRect.Top = (uint32_t)(int32_t)Arg->pPostComposition->SrcRect.top;
    Snap->Post.SrcRect.Right = (uint32_t)(int32_t)Arg->pPostComposition->SrcRect.right;
    Snap->Post.SrcRect.Bottom = (uint32_t)(int32_t)Arg->pPostComposition->SrcRect.bottom;
    Snap->Post.DstRect.Left = (uint32_t)(int32_t)Arg->pPostComposition->DstRect.left;
    Snap->Post.DstRect.Top = (uint32_t)(int32_t)Arg->pPostComposition->DstRect.top;
    Snap->Post.DstRect.Right = (uint32_t)(int32_t)Arg->pPostComposition->DstRect.right;
    Snap->Post.DstRect.Bottom = (uint32_t)(int32_t)Arg->pPostComposition->DstRect.bottom;
    Snap->Post.Rotation = (uint32_t)Arg->pPostComposition->Rotation;
  }
  if (Arg->pHDRMetaData != NULL) {
    // 内容最多拷 RKG_HWFQ_HDR_MAX 字节；超过时把原字节数留在 Size 上，RkgHwfqCalcSnapTake 据它拒绝。
    Snap->HdrValid = 1u;
    Snap->Hdr.Type = (uint32_t)Arg->pHDRMetaData->Type;
    Snap->Hdr.Size = (uint32_t)Arg->pHDRMetaData->Size;
    if (Arg->pHDRMetaData->pMetaData != NULL && Snap->Hdr.Size != 0u) {
      N = (Snap->Hdr.Size > RKG_HWFQ_HDR_MAX) ? RKG_HWFQ_HDR_MAX : Snap->Hdr.Size;
      RtlCopyMemory(Snap->Hdr.Bytes, Arg->pHDRMetaData->pMetaData, N);
    }
  }
  for (I = 0; I < Snap->PlaneCount && I < RKG_HWFQ_LAYERS; I++) {
    P = Arg->ppPlanes[I];
    if (P == NULL) {
      return;                                  // 平面表已经核过非空，这里只防御
    }
    S = &Snap->Plane[I];
    S->PresentId = (uint64_t)P->PresentId;
    S->LayerIndex = (uint32_t)P->LayerIndex;
    S->InputFlags = (uint32_t)P->InputFlags.Value;
    S->OutputFlags = (uint32_t)P->OutputFlags.Value;
    S->MaxImmediateFlipLine = (uint32_t)P->MaxImmediateFlipLine;
    S->ContextCount = (uint32_t)P->ContextCount;
    if (P->ppContextData != NULL && P->ppContextData[0] != NULL) {
      Ctx = P->ppContextData[0];
      S->CtxValid = 1u;
      S->Ctx.hContext = (uint64_t)(ULONG_PTR)Ctx->hContext;
      S->Ctx.hAllocation = (uint64_t)(ULONG_PTR)Ctx->hAllocation;
      S->Ctx.SegmentId = (uint32_t)Ctx->SegmentId;
      S->Ctx.SegmentAddress = (uint64_t)Ctx->SegmentAddress.QuadPart;
    }
    S->Attr.Flags = (uint32_t)P->PlaneAttributes.Flags.Value;
    S->Attr.SrcRect.Left = (uint32_t)(int32_t)P->PlaneAttributes.SrcRect.left;
    S->Attr.SrcRect.Top = (uint32_t)(int32_t)P->PlaneAttributes.SrcRect.top;
    S->Attr.SrcRect.Right = (uint32_t)(int32_t)P->PlaneAttributes.SrcRect.right;
    S->Attr.SrcRect.Bottom = (uint32_t)(int32_t)P->PlaneAttributes.SrcRect.bottom;
    S->Attr.DstRect.Left = (uint32_t)(int32_t)P->PlaneAttributes.DstRect.left;
    S->Attr.DstRect.Top = (uint32_t)(int32_t)P->PlaneAttributes.DstRect.top;
    S->Attr.DstRect.Right = (uint32_t)(int32_t)P->PlaneAttributes.DstRect.right;
    S->Attr.DstRect.Bottom = (uint32_t)(int32_t)P->PlaneAttributes.DstRect.bottom;
    S->Attr.ClipRect.Left = (uint32_t)(int32_t)P->PlaneAttributes.ClipRect.left;
    S->Attr.ClipRect.Top = (uint32_t)(int32_t)P->PlaneAttributes.ClipRect.top;
    S->Attr.ClipRect.Right = (uint32_t)(int32_t)P->PlaneAttributes.ClipRect.right;
    S->Attr.ClipRect.Bottom = (uint32_t)(int32_t)P->PlaneAttributes.ClipRect.bottom;
    S->Attr.Rotation = (uint32_t)P->PlaneAttributes.Rotation;
    S->Attr.Blend = (uint32_t)P->PlaneAttributes.Blend.Value;
    S->Attr.ColorSpaceType = (uint32_t)P->PlaneAttributes.ColorSpaceType;
    S->Attr.StretchQuality = (uint32_t)P->PlaneAttributes.StretchQuality;
    S->Attr.SdrWhiteLevel = (uint32_t)P->PlaneAttributes.SDRWhiteLevel;
    // 分配的宽、高、行距、格式与布局：简单翻页的判定要比形状。取不到记录时 AllocValid 为 0，这一笔按复杂处理。
    if (S->CtxValid != 0u &&
        NT_SUCCESS(RkgAllocQueryFlip((HANDLE)(ULONG_PTR)S->Ctx.hAllocation, Dev, &Alloc))) {
      S->AllocValid = 1u;
      S->AllocId = (uint32_t)(ULONG_PTR)S->Ctx.hAllocation;
      S->AllocWidth = (uint32_t)Alloc.Width;
      S->AllocHeight = (uint32_t)Alloc.Height;
      S->AllocPitch = (uint32_t)Alloc.Pitch;
      S->AllocFormat = (uint32_t)Alloc.Format;
      S->AllocLayout = (uint32_t)Alloc.Layout;
    }
  }
}

// 设备中断级记下一条重试原因行（对象、字段与取值交给 DPC 写）。每源每种原因只写一行，之后只计数。
static VOID
RkgDispHwfqNoteRetry (_Inout_ PRKG_DISP_HWFQ_SOURCE Queue, _In_ ULONG Reason, _In_ ULONG Source, _In_ ULONG Layer,
                      _In_ ULONG Planes, _In_ ULONG64 PresentId, _In_ ULONG Count, _In_ ULONG64 Target)
{
  RKG_DISP_HWFQ_RETRY_PEND *P = &Queue->RetryPend[Reason];
  LONG                      Mask = 1L << Reason;

  (VOID)InterlockedIncrement(&Queue->RetryCalls[Reason]);
  if ((InterlockedOr(&Queue->RetrySeen, 0) & Mask) != 0) {
    return;                                    // 这一种原因的原因行已经写过，此后只计数
  }
  if (InterlockedCompareExchange(&P->Kind, RKG_DISP_HWFQ_PEND_CLAIM, RKG_DISP_HWFQ_PEND_NONE) !=
      RKG_DISP_HWFQ_PEND_NONE) {
    return;                                    // 这一种原因已有一条在等，DPC 会把它写出来
  }
  P->Source = (LONG)Source;
  P->Layer = (LONG)Layer;
  P->Planes = (LONG)Planes;
  P->PresentId = PresentId;
  P->Count = (LONG)Count;
  P->Target = Target;
  (VOID)InterlockedExchange(&P->Kind, RKG_DISP_HWFQ_PEND_READY);
}

// 把一项放上队尾：摘要与快照同下标。中断同步里跑（调用方已在里面）。
static VOID
RkgDispHwfqQueuePut (_Inout_ PRKG_DISP_HWFQ_SOURCE Queue, _In_ const RKG_HWFQ_SNAP *Snap, _In_ uint32_t Mask,
                     _In_ uint32_t Complex)
{
  ULONG          I = (ULONG)Queue->Count;
  PRKG_HWFQ_ITEM Item;
  uint32_t       L;
  uint32_t       K;

  Queue->Snap[I] = *Snap;
  Item = &Queue->Item[I];
  RtlZeroMemory(Item, sizeof(*Item));
  Item->TargetFlipTime = Snap->TargetFlipTime;
  Item->LayerMask = Mask;
  Item->Complex = Complex;
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    if ((Mask & (1u << L)) == 0u) {
      continue;
    }
    for (K = 0; K < Snap->PlaneCount && K < RKG_HWFQ_LAYERS; K++) {
      if (Snap->Plane[K].LayerIndex == L) {
        Item->PresentId[L] = Snap->Plane[K].PresentId;
        break;
      }
    }
  }
  Queue->Count = (LONG)(I + 1u);
}

// 判定的全部输入与结果，经中断同步在入口与本函数之间传。快照由入口给出（栈上的一份），入队时拷进池。
typedef struct _RKG_DISP_HWFQ_SUBMIT {
  PRKG_DISP     Disp;
  RKG_HWFQ_SNAP *Snap;
  uint32_t      Mask;
  uint32_t      Action;
  uint32_t      Flags;
  uint32_t      NeedDpc;   // 1 = 入队时 FS_FIELD 与保持位都关着：入口排一次 DPC，走保持位的工作项
} RKG_DISP_HWFQ_SUBMIT;

// 入口判定的中断同步体：读本源各层的队列与现在，取处置；入队的保存快照，重试的计数并记原因行。
// 到时按本源的节拍口记的帧开始计数与帧长判（帧长还不知道时按"不晚于现在"）：现在写进影子寄存器的一笔在
// 下一次帧开始生效，目标时刻不晚于下一次帧开始就可以立即执行。
static BOOLEAN
RkgDispHwfqSubmitSync (PVOID Ctx)
{
  RKG_DISP_HWFQ_SUBMIT *S = (RKG_DISP_HWFQ_SUBMIT *)Ctx;
  PRKG_DISP_HWFQ_SOURCE Queue = &S->Disp->Hwfq.Src[S->Snap->Source];
  RKG_HWFQ_SUBMIT_IN    In;
  RKG_HWFQ_SUBMIT_OUT   Out;
  RKG_HWFQ_PLANE_CFG    Cur;
  RKG_HWFQ_PLANE_CFG    Prev;
  ULONG                 Involved = RKG_HWFQ_LAYERS;
  ULONG                 Busy = 0u;
  ULONG                 Empty = 1u;
  ULONG                 Queued = 0u;
  ULONG                 BusyLayer = 0u;
  ULONG                 BusyCount = 0u;
  ULONG                 L;
  ULONG                 N;
  ULONG                 Mirror;
  uint32_t              Complex = 1u;
  uint64_t              PresentId;
  uint64_t              Now;
  RKG_DISP_HWFQ_PACE    Pace;

  // 简单翻页只涉及一个平面、一层：与该层最后收下的配置逐项比。分配取不到、或那层的配置还没有，按复杂处理。
  if (S->Snap->PlaneCount == 1u && S->Snap->Plane[0].AllocValid != 0u) {
    Involved = (ULONG)S->Snap->Plane[0].LayerIndex;
    RkgHwfqCalcSnapCfg(S->Snap, (uint32_t)Involved, &Cur);
    if (RkgDispHwfqLayerPrev(Queue, Involved, &Prev) != 0u && RkgHwfqCalcSimple(&Prev, &Cur) != 0u) {
      Complex = 0u;
    }
  }
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    N = RkgDispHwfqLayerQueued(Queue, L);
    if (N != 0u) {
      Busy = 1u;
      if (BusyCount == 0u) {
        BusyLayer = L;
        BusyCount = N;
      }
      if ((S->Mask & (1u << L)) != 0u) {
        Empty = 0u;
      }
    }
    if (Involved == L) {
      Queued = N;
    }
  }
  Now = (uint64_t)KeQueryPerformanceCounter(NULL).QuadPart;
  (VOID)RkgDispHwfqClock(S->Disp, (ULONG)S->Snap->Source, &Pace);
  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(&Out, sizeof(Out));
  In.Declared = 1u;
  In.TableOk = 1u;
  In.Frozen = (RkgDispHwfqFrozen(S->Disp) != FALSE) ? 1u : 0u;
  In.Complex = Complex;
  In.QueueBusy = Busy;
  In.InvolvedEmpty = Empty;
  In.LayerQueued = Queued;
  In.Due = RkgHwfqCalcDue(RkgHwfqQpc(S->Snap->TargetFlipTime), RkgHwfqQpc(Pace.LastFs),
                          RkgHwfqQpc(Pace.Period), RkgHwfqQpc(Now));
  S->Action = RkgHwfqCalcSubmit(&In, &Out);
  S->Flags = Out.OutputFlags;
  // 池满（每源 24 项）时按该层已满处理：各层的深度都不到 8 时总数到不了 24，这一支只防将来改了深度。
  if (S->Action == RKG_HWFQ_ACT_ENQUEUE && Queue->Count + 1 > (LONG)RKG_HWFQ_POOL) {
    S->Action = RKG_HWFQ_ACT_RETRY_FULL;
    S->Flags = RKG_HWFQ_FLAGS_FULL;
  }
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    if ((S->Mask & (1u << L)) == 0u) {
      continue;
    }
    if (S->Action == RKG_HWFQ_ACT_IMMEDIATE) {
      (VOID)InterlockedIncrement(&Queue->Immediate[L]);
    } else if (S->Action == RKG_HWFQ_ACT_ENQUEUE) {
      (VOID)InterlockedIncrement(&Queue->Queued[L]);
    }
  }
  // 立即执行的一笔紧接着写进影子寄存器，在下一帧开始生效：记下各层的目标时刻与按写入时刻算的下一次帧开始，
  // 生效记账据它们判晚。
  if (S->Action == RKG_HWFQ_ACT_IMMEDIATE) {
    RkgDispHwfqNoteWrite(Queue, S->Mask, &Pace, Now, S->Snap->TargetFlipTime);
  }
  // 原因行里的编号：简单翻页只有一个平面，首项就是该层的编号；成组时没有单层的编号，只写首项。
  PresentId = (S->Snap->PlaneCount != 0u) ? S->Snap->Plane[0].PresentId : 0u;
  switch (S->Action) {
    case RKG_HWFQ_ACT_ENQUEUE:
      RkgDispHwfqQueuePut(Queue, S->Snap, S->Mask, Complex);
      // 系统关着 CRTC_VSYNC、保持位也没有：队列里从此有一项，而帧开始（场）中断没有开，ISR 不会来。入口排一次
      // DPC，DPC 走保持位的工作项把中断打开（设计：入队时两个都关着的情形）。镜像只原子读。
      Mirror = (ULONG)InterlockedCompareExchange((volatile LONG *)&S->Disp->Irq.IrqEnable, 0, 0);
      S->NeedDpc = ((Mirror & (RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_IRQ_HWFQ_HOLD)) == 0u) ? 1u : 0u;
      break;
    case RKG_HWFQ_ACT_RETRY_BUSY:
      (VOID)InterlockedIncrement(&Queue->RetryBusy[BusyLayer]);
      RkgDispHwfqNoteRetry(Queue, RKG_DISP_HWFQ_RETRY_BUSY, S->Snap->Source, BusyLayer, S->Snap->PlaneCount,
                           PresentId, BusyCount, S->Snap->TargetFlipTime);
      break;
    case RKG_HWFQ_ACT_RETRY_FULL:
      (VOID)InterlockedIncrement(&Queue->RetryFull[Involved < RKG_HWFQ_LAYERS ? Involved : 0u]);
      RkgDispHwfqNoteRetry(Queue, RKG_DISP_HWFQ_RETRY_FULL, S->Snap->Source,
                           Involved < RKG_HWFQ_LAYERS ? Involved : 0u, S->Snap->PlaneCount, PresentId, Queued,
                           S->Snap->TargetFlipTime);
      break;
    default:
      break;
  }
  return TRUE;
}

// 第 3 版入口在已声明时的判定与入队。读不出平面表、装不进快照、冻结：交本体，不入队（入口据此直接执行一次
// 调用，返回值与写入与没有声明时相同）。其余按纯函数的处置：立即执行、入队，或写 OutputFlags 之后回重试。
// Snap 由入口给出：判定通过时它装着这一次调用的快照，立即执行的那一条路径据它记"最近一次执行的配置"。
uint32_t
RkgDispHwfqSubmit (_Inout_ PRKG_DISP Disp, _In_ PGPU_DEVICE Dev,
                   _Inout_ IN_OUT_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 pSetVidPnSourceAddressWithMultiPlaneOverlay3,
                   _Out_ RKG_HWFQ_SNAP *Snap)
{
  RKG_DISP_HWFQ_SUBMIT                 S;
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  ULONG                                Source;
  ULONG                                I;

  if (Snap != NULL) {
    RtlZeroMemory(Snap, sizeof(*Snap));
  }
  if (Disp == NULL || Dev == NULL || Snap == NULL || pSetVidPnSourceAddressWithMultiPlaneOverlay3 == NULL) {
    return RKG_HWFQ_ACT_PASS_THROUGH;
  }
  Source = (ULONG)pSetVidPnSourceAddressWithMultiPlaneOverlay3->VidPnSourceId;
  // 平面表按本体同样的空指针规则先判：读不出时交本体（按起点返回 STATUS_INVALID_PARAMETER），不入队。
  // 平面数 0 是关全部平面的调用，本体收下，按复杂翻页处理。
  if (Source >= RKG_DISP_SRC_COUNT ||
      pSetVidPnSourceAddressWithMultiPlaneOverlay3->PlaneCount > RKG_DISP_MPO_MAX_PLANES ||
      (pSetVidPnSourceAddressWithMultiPlaneOverlay3->PlaneCount != 0u &&
       pSetVidPnSourceAddressWithMultiPlaneOverlay3->ppPlanes == NULL)) {
    return RKG_HWFQ_ACT_PASS_THROUGH;
  }
  for (I = 0; I < pSetVidPnSourceAddressWithMultiPlaneOverlay3->PlaneCount && I < RKG_DISP_MPO_MAX_PLANES; I++) {
    P = pSetVidPnSourceAddressWithMultiPlaneOverlay3->ppPlanes[I];
    if (P == NULL || P->LayerIndex >= RKG_HWFQ_LAYERS) {
      return RKG_HWFQ_ACT_PASS_THROUGH;        // 本体按层号或参数拒绝，并记好完成
    }
  }
  // 冻结（蓝屏之后）：不访问队列、不拿锁、不分配。纯函数的第三个判据也覆盖它，这里先一步省掉取快照的工作。
  if (RkgDispHwfqFrozen(Disp) != FALSE) {
    return RKG_HWFQ_ACT_PASS_THROUGH;
  }
  RkgDispHwfqSnapNote(Dev, Snap, pSetVidPnSourceAddressWithMultiPlaneOverlay3);
  if (RkgHwfqCalcSnapTake(Snap) == 0u) {
    return RKG_HWFQ_ACT_PASS_THROUGH;          // 平面或 HDR 元数据装不进快照：按复杂翻页交本体
  }
  S.Disp = Disp;
  S.Snap = Snap;
  S.Mask = RkgDispHwfqSnapMask(Snap);
  S.Action = RKG_HWFQ_ACT_PASS_THROUGH;
  S.Flags = RKG_HWFQ_FLAGS_NONE;
  S.NeedDpc = 0u;
  RkgDispMpoRecSync(Disp, RkgDispHwfqSubmitSync, &S);
  if (S.NeedDpc != 0u) {
    // 入队时帧开始（场）中断与保持位都关着：排一次 DPC，由它走保持位的工作项。与 ISR 里排 DPC 的写法相同。
    if (Dev->Iface.DxgkCbQueueDpc != NULL && Dev->DxgkDeviceHandle != NULL) {
      (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
    }
  }
  switch (S.Action) {
    case RKG_HWFQ_ACT_RETRY_BUSY:
    case RKG_HWFQ_ACT_RETRY_FULL:
      // 只有队列确实不空时才回重试（纯函数的两条判据都要求队列有项），不会出现"没有待处理的翻页却重试"。
      pSetVidPnSourceAddressWithMultiPlaneOverlay3->OutputFlags.Value = S.Flags;
      break;
    default:
      pSetVidPnSourceAddressWithMultiPlaneOverlay3->OutputFlags.Value = RKG_HWFQ_FLAGS_NONE;
      break;
  }
  return S.Action;
}

// 中断同步体：把一次已执行的调用各层的配置记成"最近一次执行的配置"。
typedef struct _RKG_DISP_HWFQ_EXEC {
  PRKG_DISP            Disp;
  ULONG                Source;
  const RKG_HWFQ_SNAP *Snap;
} RKG_DISP_HWFQ_EXEC;

static BOOLEAN
RkgDispHwfqExecSync (PVOID Ctx)
{
  RKG_DISP_HWFQ_EXEC    *S = (RKG_DISP_HWFQ_EXEC *)Ctx;
  PRKG_DISP_HWFQ_SOURCE  Queue = &S->Disp->Hwfq.Src[S->Source];
  RKG_HWFQ_PLANE_CFG     Cfg;
  ULONG                  L;

  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    if (RkgHwfqCalcSnapCfg(S->Snap, (uint32_t)L, &Cfg) != 0u) {
      Queue->Exec[L] = Cfg;
      Queue->ExecValid[L] = 1;
    }
  }
  return TRUE;
}

// 一次执行成功（没走拒绝路径）之后记下各层"最近一次执行的配置"：下一次简单翻页的判定要比这一份。
// 拒绝的那一次没有改变硬件，不记：否则下一次会拿一次没上屏的配置当"最后收下的"。
VOID
RkgDispHwfqNoteExecuted (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ const RKG_HWFQ_SNAP *Snap)
{
  RKG_DISP_HWFQ_EXEC S;

  if (Disp == NULL || Snap == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  S.Disp = Disp;
  S.Source = Source;
  S.Snap = Snap;
  RkgDispMpoRecSync(Disp, RkgDispHwfqExecSync, &S);
}

// 回放用的视图：按快照搭出来的一次调用，各指针指向这份视图自己的存储（快照里没有系统结构的布局）。
typedef struct _RKG_DISP_HWFQ_VIEW {
  DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 Arg;
  DXGK_MULTIPLANE_OVERLAY_PLANE3                      Plane[RKG_HWFQ_LAYERS];
  DXGK_PRIMARYCONTEXTDATA                             Ctx[RKG_HWFQ_LAYERS];
  DXGK_PRIMARYCONTEXTDATA                            *ppCtx[RKG_HWFQ_LAYERS];
  DXGK_MULTIPLANE_OVERLAY_PLANE3                     *ppPlane[RKG_HWFQ_LAYERS];
  DXGK_MULTIPLANE_OVERLAY_POST_COMPOSITION            Post;
  DXGK_HDR_METADATA                                   Hdr;
  UCHAR                                               HdrBytes[RKG_HWFQ_HDR_MAX];
} RKG_DISP_HWFQ_VIEW;

// 按快照搭出回放用的一次调用。平面的编号、属性与上下文都指回快照里的原值；脏矩形两项照快照的规则为 0
// （本体不读），平面私有数据不保存（本体不读，通过行里的 priv size 回放时为 0）。
static uint32_t
RkgDispHwfqViewBuild (_Out_ RKG_DISP_HWFQ_VIEW *View, _In_ const RKG_HWFQ_SNAP *Snap, _In_ ULONG Source)
{
  const RKG_HWFQ_PLANE_SNAP *S;
  DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  uint32_t                   I;

  if (View == NULL || Snap == NULL || Snap->PlaneCount > RKG_HWFQ_LAYERS) {
    return 0u;
  }
  RtlZeroMemory(View, sizeof(*View));
  View->Arg.VidPnSourceId = (D3DDDI_VIDEO_PRESENT_SOURCE_ID)Source;
  View->Arg.InputFlags.Value = Snap->InputFlags;
  View->Arg.TargetFlipTime = Snap->TargetFlipTime;
  View->Arg.Duration = Snap->Duration;
  View->Arg.PlaneCount = Snap->PlaneCount;
  if (Snap->PostValid != 0u) {
    View->Post.Flags.Value = Snap->Post.Flags;
    View->Post.SrcRect.left = (LONG)(int32_t)Snap->Post.SrcRect.Left;
    View->Post.SrcRect.top = (LONG)(int32_t)Snap->Post.SrcRect.Top;
    View->Post.SrcRect.right = (LONG)(int32_t)Snap->Post.SrcRect.Right;
    View->Post.SrcRect.bottom = (LONG)(int32_t)Snap->Post.SrcRect.Bottom;
    View->Post.DstRect.left = (LONG)(int32_t)Snap->Post.DstRect.Left;
    View->Post.DstRect.top = (LONG)(int32_t)Snap->Post.DstRect.Top;
    View->Post.DstRect.right = (LONG)(int32_t)Snap->Post.DstRect.Right;
    View->Post.DstRect.bottom = (LONG)(int32_t)Snap->Post.DstRect.Bottom;
    View->Post.Rotation = (D3DDDI_ROTATION)Snap->Post.Rotation;
    View->Arg.pPostComposition = &View->Post;
  }
  if (Snap->HdrValid != 0u) {
    View->Hdr.Type = (D3DDDI_HDR_METADATA_TYPE)Snap->Hdr.Type;
    View->Hdr.Size = Snap->Hdr.Size;
    View->Hdr.pMetaData = View->HdrBytes;
    if (Snap->Hdr.Size != 0u && Snap->Hdr.Size <= RKG_HWFQ_HDR_MAX) {
      RtlCopyMemory(View->HdrBytes, Snap->Hdr.Bytes, Snap->Hdr.Size);
    }
    View->Arg.pHDRMetaData = &View->Hdr;
  }
  for (I = 0; I < Snap->PlaneCount && I < RKG_HWFQ_LAYERS; I++) {
    S = &Snap->Plane[I];
    P = &View->Plane[I];
    P->LayerIndex = S->LayerIndex;
    P->PresentId = S->PresentId;
    P->InputFlags.Value = S->InputFlags;
    P->OutputFlags.Value = S->OutputFlags;
    P->MaxImmediateFlipLine = S->MaxImmediateFlipLine;
    P->ContextCount = S->ContextCount;
    if (S->CtxValid != 0u) {
      View->Ctx[I].hContext = (HANDLE)(ULONG_PTR)S->Ctx.hContext;
      View->Ctx[I].hAllocation = (HANDLE)(ULONG_PTR)S->Ctx.hAllocation;
      View->Ctx[I].SegmentId = (WORD)S->Ctx.SegmentId;
      View->Ctx[I].SegmentAddress.QuadPart = (LONGLONG)S->Ctx.SegmentAddress;
      View->ppCtx[I] = &View->Ctx[I];
      P->ppContextData = &View->ppCtx[I];
    }
    P->PlaneAttributes.Flags.Value = S->Attr.Flags;
    P->PlaneAttributes.SrcRect.left = (LONG)(int32_t)S->Attr.SrcRect.Left;
    P->PlaneAttributes.SrcRect.top = (LONG)(int32_t)S->Attr.SrcRect.Top;
    P->PlaneAttributes.SrcRect.right = (LONG)(int32_t)S->Attr.SrcRect.Right;
    P->PlaneAttributes.SrcRect.bottom = (LONG)(int32_t)S->Attr.SrcRect.Bottom;
    P->PlaneAttributes.DstRect.left = (LONG)(int32_t)S->Attr.DstRect.Left;
    P->PlaneAttributes.DstRect.top = (LONG)(int32_t)S->Attr.DstRect.Top;
    P->PlaneAttributes.DstRect.right = (LONG)(int32_t)S->Attr.DstRect.Right;
    P->PlaneAttributes.DstRect.bottom = (LONG)(int32_t)S->Attr.DstRect.Bottom;
    P->PlaneAttributes.ClipRect.left = (LONG)(int32_t)S->Attr.ClipRect.Left;
    P->PlaneAttributes.ClipRect.top = (LONG)(int32_t)S->Attr.ClipRect.Top;
    P->PlaneAttributes.ClipRect.right = (LONG)(int32_t)S->Attr.ClipRect.Right;
    P->PlaneAttributes.ClipRect.bottom = (LONG)(int32_t)S->Attr.ClipRect.Bottom;
    P->PlaneAttributes.Rotation = (D3DDDI_ROTATION)S->Attr.Rotation;
    P->PlaneAttributes.Blend.Value = S->Attr.Blend;
    P->PlaneAttributes.ColorSpaceType = (D3DDDI_COLOR_SPACE_TYPE)S->Attr.ColorSpaceType;
    P->PlaneAttributes.StretchQuality = (DXGK_MULTIPLANE_OVERLAY_STRETCH_QUALITY)S->Attr.StretchQuality;
    P->PlaneAttributes.SDRWhiteLevel = S->Attr.SdrWhiteLevel;
    P->PlaneAttributes.DirtyRectCnt = 0u;
    P->PlaneAttributes.pDirtyRects = NULL;
    View->ppPlane[I] = P;
  }
  if (Snap->PlaneCount != 0u) {
    View->Arg.ppPlanes = View->ppPlane;
  }
  return 1u;
}

// 回放队里的一项：按快照重建一次调用、执行一次（原始参数行不写）、记 replayed 与"最近一次执行的配置"。
// 帧开始的中断里调；不拿锁、不分配。参数从这里起一律带目标时刻与编号，本体照"仿佛系统在目标时刻提交"处理。
// 这一次不发布写组：同一源的几项由 RkgDispHwfqIsr 全部回放完之后发布一次。
NTSTATUS
RkgDispHwfqReplay (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Slot)
{
  RKG_DISP_HWFQ_VIEW   View;
  PRKG_DISP_HWFQ_SOURCE Queue;
  RKG_HWFQ_PLANE_CFG   Cfg;
  NTSTATUS             St;
  ULONG                Refused = 0u;
  ULONG                Mask;
  ULONG                L;

  if (Disp == NULL || Disp->Owner == NULL || Source >= RKG_DISP_SRC_COUNT || Slot >= RKG_HWFQ_POOL) {
    return STATUS_INVALID_PARAMETER;
  }
  Queue = &Disp->Hwfq.Src[Source];
  if (Slot >= (ULONG)Queue->Count) {
    return STATUS_INVALID_PARAMETER;
  }
  if (RkgHwfqCalcSnapBuild(&Queue->Snap[Slot]) == 0u || RkgDispHwfqViewBuild(&View, &Queue->Snap[Slot], Source) == 0u) {
    return STATUS_INVALID_PARAMETER;
  }
  Mask = Queue->Item[Slot].LayerMask;
  St = RkgDispMpo3Run(Disp->Owner, &View.Arg, TRUE, FALSE, &Refused);
  if (NT_SUCCESS(St) && Refused == 0u) {
    for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
      if (RkgHwfqCalcSnapCfg(&Queue->Snap[Slot], (uint32_t)L, &Cfg) != 0u) {
        Queue->Exec[L] = Cfg;
        Queue->ExecValid[L] = 1;
      }
    }
  }
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    if ((Mask & (1u << L)) != 0u) {
      (VOID)InterlockedIncrement(&Queue->Replayed[L]);
    }
  }
  return St;
}

// 按移除位图整理一源的队列：摘要与快照一起前移，项数减掉移除的个数。中断同步里跑（调用方已在里面）。
// 位图从 0 起与队列下标一一对应；位图项数不足时，没覆盖到的项保留。
VOID
RkgDispHwfqQueueCompact (_Inout_ PRKG_DISP_HWFQ_SOURCE Queue, _In_ const uint32_t *Remove, _In_ ULONG Count)
{
  ULONG Read;
  ULONG Write = 0u;
  ULONG N;

  if (Queue == NULL || Remove == NULL) {
    return;
  }
  N = (ULONG)Queue->Count;
  if (N > RKG_HWFQ_POOL) {
    N = RKG_HWFQ_POOL;
  }
  for (Read = 0; Read < N; Read++) {
    if (Read < Count && Remove[Read] != 0u) {
      continue;
    }
    if (Write != Read) {
      Queue->Item[Write] = Queue->Item[Read];
      Queue->Snap[Write] = Queue->Snap[Read];
    }
    Write++;
  }
  Queue->Count = (LONG)Write;
}

// 记下一笔写影子寄存器时的两个时刻：每层的目标时刻，与按写入时刻计算的下一次帧开始 FirstFs（这一笔最早能在这一次
// 帧开始显示）。生效记账据它们判晚。中断同步里调（调用方已在里面）。
static VOID
RkgDispHwfqNoteWrite (_Inout_ PRKG_DISP_HWFQ_SOURCE Queue, _In_ uint32_t Mask, _In_ const RKG_DISP_HWFQ_PACE *Pace,
                      _In_ uint64_t Now, _In_ uint64_t Target)
{
  RKG_HWFQ_QPC NextFs;
  ULONG        L;

  (VOID)RkgHwfqCalcNextFs(RkgHwfqQpc(Pace->LastFs), RkgHwfqQpc(Pace->Period), RkgHwfqQpc(Now), &NextFs);
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    if ((Mask & (1u << L)) == 0u) {
      continue;
    }
    (VOID)InterlockedExchange64((volatile LONG64 *)&Queue->Target[L], (LONG64)Target);
    (VOID)InterlockedExchange64((volatile LONG64 *)&Queue->FirstFs[L], (LONG64)NextFs.Count);
  }
}

// 生效、覆盖与直接记账三处共用的日志写入。三处各自知道"这一笔哪几层、编号是多少、有没有真的上屏"，
// 日志的格式与去重（编号 0 不写、没有缓冲时丢弃并计数）由 RkgDispHwfqLogRetire 一处管。
// 已显示的时间戳取这一次帧开始 ISR 存下的计数；需要确认的口为 0 或没有这次计数时记已取消。
// 已显示的一笔另按 RkgHwfqCalcLate 记两项：驱动侧晚计 late，系统交来晚计 os late（两项可以同时成立）。
VOID
RkgDispHwfqRetire (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Mask, _In_ const ULONG64 *Ids,
                   _In_ BOOLEAN Shown)
{
  RKG_DISP_HWFQ_SOURCE *Queue;
  RKG_HWFQ_LOG_RET      List[RKG_HWFQ_LAYERS];
  RKG_DISP_HWFQ_PACE    Pace;
  uint64_t              Target;
  uint64_t              FirstFs;
  uint64_t              ShownAt = 0ull;
  uint32_t              Late;
  uint32_t              Count;
  uint32_t              I;

  if (Disp == NULL || Ids == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Queue = &Disp->Hwfq.Src[Source];
  (VOID)RkgDispHwfqClock(Disp, Source, &Pace);
  // 已显示的时刻取本源的节拍口那一次帧开始（与 FirstFs 同一把尺子、同一相位）：两个口的帧起点不同相，IsrNow 是
  // 最后进中断的那个口写的，别的口的 ISR 先确认了这一笔时取到的是那边的帧开始，判晚的窗口起点就错了一帧。
  if (Shown != FALSE) {
    ShownAt = RkgHwfqCalcStamp(Pace.Port,
                               (Pace.Port < RKG_DISP_TGT_COUNT)
                                   ? RkgHwfqQpc((uint64_t)InterlockedCompareExchange64(
                                         (volatile LONG64 *)&Disp->Hwfq.Clk[Pace.Port].Fs, 0, 0))
                                   : RkgHwfqQpc(0ull),
                               RkgHwfqQpc((uint64_t)InterlockedCompareExchange64(
                                   (volatile LONG64 *)&Disp->Hwfq.IsrNow, 0, 0))).Count;
  }
  Count = RkgHwfqCalcRetire((uint32_t)Mask, (const uint64_t *)Ids, (ShownAt != 0ull) ? 1u : 0u, ShownAt, List,
                            RKG_HWFQ_LAYERS);
  if (Count == 0u) {
    return;
  }
  for (I = 0; I < Count; I++) {
    RkgDispHwfqLogRetire(Disp, Source, List[I].Layer, (ULONG64)List[I].PresentId, (ULONG64)List[I].Timestamp);
    if (List[I].Timestamp != 0ull) {
      Target = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Queue->Target[List[I].Layer], 0, 0);
      FirstFs = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Queue->FirstFs[List[I].Layer], 0, 0);
      Late = RkgHwfqCalcLate(RkgHwfqQpc(Target), RkgHwfqQpc(FirstFs), RkgHwfqQpc(List[I].Timestamp),
                             RkgHwfqQpc(Pace.Period), RkgHwfqQpc(Pace.Nominal));
      if ((Late & RKG_HWFQ_LATE_DRIVER) != 0u) {
        (VOID)InterlockedIncrement(&Queue->Late[List[I].Layer]);
      }
      if ((Late & RKG_HWFQ_LATE_OS) != 0u) {
        (VOID)InterlockedIncrement(&Queue->OsLate[List[I].Layer]);
      }
    }
    // 这一层的编号已经写进日志，它的两个时刻不再有用。
    (VOID)InterlockedExchange64((volatile LONG64 *)&Queue->Target[List[I].Layer], 0);
    (VOID)InterlockedExchange64((volatile LONG64 *)&Queue->FirstFs[List[I].Layer], 0);
  }
}

// 每源每层现在的十三项计数（次序 RKG_DISP_HWFQ_STAT_*）。各项各自原子读，取到的不是同一瞬间的一份；
// 统计行只用来观察趋势，不要求逐项一致。
static VOID
RkgDispHwfqStatTake (_In_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer, _Out_ LONG *Out)
{
  PRKG_DISP_HWFQ_SOURCE Q = &Disp->Hwfq.Src[Source];
  PRKG_DISP_HWFQ_LAYER  L = &Disp->Hwfq.Layer[Source][Layer];

  Out[RKG_DISP_HWFQ_STAT_IMMEDIATE] = InterlockedCompareExchange(&Q->Immediate[Layer], 0, 0);
  Out[RKG_DISP_HWFQ_STAT_QUEUED] = InterlockedCompareExchange(&Q->Queued[Layer], 0, 0);
  Out[RKG_DISP_HWFQ_STAT_REPLAYED] = InterlockedCompareExchange(&Q->Replayed[Layer], 0, 0);
  Out[RKG_DISP_HWFQ_STAT_SUPERSEDED] = InterlockedCompareExchange(&Q->Superseded[Layer], 0, 0);
  Out[RKG_DISP_HWFQ_STAT_RETRY_BUSY] = InterlockedCompareExchange(&Q->RetryBusy[Layer], 0, 0);
  Out[RKG_DISP_HWFQ_STAT_RETRY_FULL] = InterlockedCompareExchange(&Q->RetryFull[Layer], 0, 0);
  Out[RKG_DISP_HWFQ_STAT_CANCELLED] = InterlockedCompareExchange(&Disp->Hwfq.Cancelled[Source][Layer], 0, 0);
  Out[RKG_DISP_HWFQ_STAT_SHOWN] = InterlockedCompareExchange(&L->Shown, 0, 0);
  Out[RKG_DISP_HWFQ_STAT_LOGGED_CANCELLED] = InterlockedCompareExchange(&L->Cancelled, 0, 0);
  Out[RKG_DISP_HWFQ_STAT_LATE] = InterlockedCompareExchange(&Q->Late[Layer], 0, 0);
  Out[RKG_DISP_HWFQ_STAT_OS_LATE] = InterlockedCompareExchange(&Q->OsLate[Layer], 0, 0);
  Out[RKG_DISP_HWFQ_STAT_DROPPED] = InterlockedCompareExchange(&L->Dropped, 0, 0);
  Out[RKG_DISP_HWFQ_STAT_FLUSHED] = InterlockedCompareExchange(&Disp->Hwfq.Flushed[Source][Layer], 0, 0);
}

// 一层有没有任何非 0 的计数：合计行据此跳过从没用过的层，一行放得下。
static BOOLEAN
RkgDispHwfqStatAny (_In_ const LONG *Counts)
{
  ULONG I;

  for (I = 0; I < RKG_DISP_HWFQ_STAT_COUNT; I++) {
    if (Counts[I] != 0) {
      return TRUE;
    }
  }
  return FALSE;
}

// 统计行：DPC 每 10 秒至多检查一次（StatsAt），某一层的十三项计数与上一次写出的不同时写这一层的一行，并把这一层
// 的计数记成"已写出"。没有变化的层不写；一直没有变化时不写任何行。DISPATCH。计数只在声明之后才有意义，未声明
// （或没有日志缓冲、队列从没用过）时不写。
VOID
RkgDispHwfqStatsDrain (_Inout_ PRKG_DISP Disp)
{
  LONG     Cur[RKG_DISP_HWFQ_STAT_COUNT];
  uint64_t Now;
  uint64_t Last;
  ULONG    Source;
  ULONG    Layer;
  ULONG    I;
  BOOLEAN  Changed;

  if (Disp == NULL || RkgDispHwfqDeclared(Disp) == FALSE) {
    return;
  }
  Now = GpuNow100ns();
  Last = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Hwfq.StatsAt, 0, 0);
  if (Last != 0ull && Now >= Last && (Now - Last) < RKG_DISP_HWFQ_STATS_100NS) {
    return;                                    // 距上一次检查不到 10 秒
  }
  (VOID)InterlockedExchange64((volatile LONG64 *)&Disp->Hwfq.StatsAt, (LONG64)Now);
  for (Source = 0; Source < RKG_DISP_SRC_COUNT; Source++) {
    for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
      RkgDispHwfqStatTake(Disp, Source, Layer, Cur);
      Changed = FALSE;
      for (I = 0; I < RKG_DISP_HWFQ_STAT_COUNT; I++) {
        if (Cur[I] != Disp->Hwfq.StatsPrev[Source][Layer].Count[I]) {
          Changed = TRUE;
          break;
        }
      }
      if (!Changed) {
        continue;
      }
      RtlCopyMemory(Disp->Hwfq.StatsPrev[Source][Layer].Count, Cur, sizeof(Cur));
      GpuLog('I', "disp.hwfq: source %lu layer %lu: immediate %ld, queued %ld, replayed %ld, superseded %ld, "
             "retry busy %ld, retry full %ld, cancelled %ld, shown %ld, logged cancelled %ld, late %ld, "
             "os late %ld, dropped %ld, flushed %ld",
             Source, Layer, Cur[RKG_DISP_HWFQ_STAT_IMMEDIATE], Cur[RKG_DISP_HWFQ_STAT_QUEUED],
             Cur[RKG_DISP_HWFQ_STAT_REPLAYED], Cur[RKG_DISP_HWFQ_STAT_SUPERSEDED],
             Cur[RKG_DISP_HWFQ_STAT_RETRY_BUSY], Cur[RKG_DISP_HWFQ_STAT_RETRY_FULL],
             Cur[RKG_DISP_HWFQ_STAT_CANCELLED], Cur[RKG_DISP_HWFQ_STAT_SHOWN],
             Cur[RKG_DISP_HWFQ_STAT_LOGGED_CANCELLED], Cur[RKG_DISP_HWFQ_STAT_LATE],
             Cur[RKG_DISP_HWFQ_STAT_OS_LATE], Cur[RKG_DISP_HWFQ_STAT_DROPPED], Cur[RKG_DISP_HWFQ_STAT_FLUSHED]);
    }
  }
}

// 停设备时的一行合计：从没用过的层不占位置，每层一段 "s<源>l<层> i/q/r/sup/rb/rf/c/sh/lc/late/os/dr/fl"（十三项的
// 次序同 RKG_DISP_HWFQ_STAT_*）。一行放不下时这一层与其余层都不写，末尾写
// " ... (<n> layer(s) omitted, see the periodic lines)"，写明省略了几层（GpuLog 的单行上限 512 字符；每 10 秒的
// 统计行已经逐层写过）。一层都没有计数时只剩前缀。PASSIVE。
VOID
RkgDispHwfqCountsLog (_In_opt_ PRKG_DISP Disp)
{
  LONG    Cur[RKG_DISP_HWFQ_STAT_COUNT];
  CHAR    Line[512];
  CHAR    One[112];
  CHAR    Tail[64];
  ULONG   Source;
  ULONG   Layer;
  ULONG   Len = 0u;
  ULONG   Omitted = 0u;
  BOOLEAN Full = FALSE;

  if (Disp == NULL || RkgDispHwfqDeclared(Disp) == FALSE) {
    return;
  }
  (VOID)RtlStringCchCopyA(Line, RTL_NUMBER_OF(Line), "disp hwfq counts:");
  Len = (ULONG)strlen(Line);
  for (Source = 0; Source < RKG_DISP_SRC_COUNT; Source++) {
    for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
      RkgDispHwfqStatTake(Disp, Source, Layer, Cur);
      if (!RkgDispHwfqStatAny(Cur)) {
        continue;
      }
      (VOID)RtlStringCchPrintfA(One, RTL_NUMBER_OF(One),
                                " s%lul%lu %ld/%ld/%ld/%ld/%ld/%ld/%ld/%ld/%ld/%ld/%ld/%ld/%ld", Source, Layer,
                                Cur[RKG_DISP_HWFQ_STAT_IMMEDIATE], Cur[RKG_DISP_HWFQ_STAT_QUEUED],
                                Cur[RKG_DISP_HWFQ_STAT_REPLAYED], Cur[RKG_DISP_HWFQ_STAT_SUPERSEDED],
                                Cur[RKG_DISP_HWFQ_STAT_RETRY_BUSY], Cur[RKG_DISP_HWFQ_STAT_RETRY_FULL],
                                Cur[RKG_DISP_HWFQ_STAT_CANCELLED], Cur[RKG_DISP_HWFQ_STAT_SHOWN],
                                Cur[RKG_DISP_HWFQ_STAT_LOGGED_CANCELLED], Cur[RKG_DISP_HWFQ_STAT_LATE],
                                Cur[RKG_DISP_HWFQ_STAT_OS_LATE], Cur[RKG_DISP_HWFQ_STAT_DROPPED],
                                Cur[RKG_DISP_HWFQ_STAT_FLUSHED]);
      if (Full != FALSE || Len + (ULONG)strlen(One) + (ULONG)sizeof(Tail) >= RTL_NUMBER_OF(Line)) {
        Full = TRUE;                           // 放不下：这一层与其余层都不写，末尾写明省略的层数
        Omitted++;
      } else {
        (VOID)RtlStringCchCatA(Line, RTL_NUMBER_OF(Line), One);
        Len += (ULONG)strlen(One);
      }
    }
  }
  if (Omitted != 0u) {
    (VOID)RtlStringCchPrintfA(Tail, RTL_NUMBER_OF(Tail), " ... (%lu layer(s) omitted, see the periodic lines)",
                              Omitted);
    (VOID)RtlStringCchCatA(Line, RTL_NUMBER_OF(Line), Tail);
  }
  GpuLog('I', "%s", Line);
}

// 帧开始时的执行：每次 ISR 在各源的生效确认之后做一次。已到时的项按纯函数的选择逐项回放，同层更早的已到时项
// 记已取消；同一源的几项沿用同一个写组序号（回放不发布），全部回放完之后发布一次。队列、快照与"最近一次执行的
// 配置"都只在中断同步里改，本函数由 ISR 调，本来就在里面。
// DIRQL：只读自己的记录与寄存器读数，不写日志行、不拿锁、不分配。日志行由 DPC 写。
VOID
RkgDispHwfqIsr (_Inout_ PRKG_DISP Disp)
{
  PRKG_DISP_HWFQ_SOURCE Queue;
  uint32_t              Decisions[RKG_HWFQ_POOL];
  uint32_t              Remove[RKG_HWFQ_POOL];
  RKG_DISP_HWFQ_PACE    Pace;
  RKG_HWFQ_QPC          NextFs;
  uint64_t              Boundary;
  uint64_t              Now;
  uint64_t              NowSrc;
  BOOLEAN               Paced;
  uint32_t              Count;
  uint32_t              Replays;
  uint32_t              Source;
  uint32_t              I;
  uint32_t              L;

  if (Disp == NULL || RkgDispHwfqDeclared(Disp) == FALSE || RkgDispHwfqFrozen(Disp) != FALSE) {
    return;
  }
  Now = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Hwfq.IsrNow, 0, 0);
  if (Now == 0ull) {
    Now = (uint64_t)KeQueryPerformanceCounter(NULL).QuadPart;
  }
  for (Source = 0; Source < RkgDispSourceCount(Disp); Source++) {
    Queue = &Disp->Hwfq.Src[Source];
    Count = (uint32_t)InterlockedCompareExchange(&Queue->Count, 0, 0);
    if (Count == 0u) {
      continue;
    }
    if (Count > RKG_HWFQ_POOL) {
      Count = RKG_HWFQ_POOL;
    }
    // 回放的界限：下一次帧起点（节拍口的帧长已知时），否则按现在。写入时刻同样取本源的节拍口那一次帧开始：
    // 三个 VP 各进各的中断，别的口的帧起点与本口不同相，按它算出的下一次帧起点会错一帧，判晚的窗口起点随之错。
    Paced = (RkgDispHwfqClock(Disp, Source, &Pace) != 0u) ? TRUE : FALSE;
    NowSrc = (Paced != FALSE) ? RkgHwfqCalcStamp(Pace.Port, RkgHwfqQpc(Pace.LastFs), RkgHwfqQpc(Now)).Count : Now;
    if (Paced != FALSE &&
        RkgHwfqCalcNextFs(RkgHwfqQpc(Pace.LastFs), RkgHwfqQpc(Pace.Period), RkgHwfqQpc(NowSrc), &NextFs) ==
            RKG_HWFQ_KNOWN) {
      Boundary = NextFs.Count;
    } else {
      Boundary = NowSrc;
    }
    Replays = RkgHwfqCalcSelect(Queue->Item, Count, Boundary,
                                (uint32_t)InterlockedCompareExchange(&Disp->Plane.MpoFlipTag[Source], 0, 0), 0u, Decisions);
    // 一项也没到时、也没有要取消的：本帧不动这个源。
    for (I = 0; I < Count; I++) {
      if (Decisions[I] != RKG_HWFQ_DEC_KEEP) {
        break;
      }
    }
    if (I >= Count) {
      continue;
    }
    for (I = 0; I < Count; I++) {
      Remove[I] = 0u;
      if (Decisions[I] == RKG_HWFQ_DEC_KEEP) {
        continue;
      }
      Remove[I] = 1u;
      if (Decisions[I] == RKG_HWFQ_DEC_CANCEL) {
        // 被同层更晚的已到时项取代：每层一条已取消，从池里移除，计 superseded。
        RkgDispHwfqRetire(Disp, Source, Queue->Item[I].LayerMask, Queue->Item[I].PresentId, FALSE);
        for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
          if ((Queue->Item[I].LayerMask & (1u << L)) != 0u) {
            (VOID)InterlockedIncrement(&Queue->Superseded[L]);
          }
        }
      }
    }
    // 回放逐项调本体：各层先记下这一笔的目标时刻（生效记账判 late），同一源的几项写入同一笔写组。
    for (I = 0; I < Count; I++) {
      if (Decisions[I] != RKG_HWFQ_DEC_REPLAY) {
        continue;
      }
      // 回放把这一笔写进影子寄存器：写入时刻是本帧的开始，下一次帧开始就是下一帧（回放排在确认之后，
      // 所以这里先记下时刻，回放本体写在后面）。
      RkgDispHwfqNoteWrite(Queue, Queue->Item[I].LayerMask, &Pace, NowSrc, Queue->Item[I].TargetFlipTime);
      (VOID)RkgDispHwfqReplay(Disp, Source, I);
    }
    if (Replays != 0u) {
      RkgDispMpoPublish(Disp, Source);
    }
    RkgDispHwfqQueueCompact(Queue, Remove, Count);
  }
}

// ---- 取消（DSP-SCAN-HWFQ-CAN） ---------------------------------------------------------------------------------------
// 两个取消 DDI 在设备中断级到达：只取还在队列里、没写进影子寄存器的项，已写进影子寄存器的一笔仍然生效、仍然记
// 日志。同步取消的项不写翻页日志（系统按 PresentIdCancelled 自己把它们记成取消），只计 cancelled。判定在纯函数
// RkgHwfqCalcCancel。队列只在中断同步里改：设备中断级本来就在里面，低于设备中断级时经 RkgDispMpoRecSync 进去。
// 日志行（一次取消的结果行与参数异常的原因行）在中断级写不出，先记进 RKG_DISP.Hwfq.CancelLog，由 DPC 的
// RkgDispHwfqLogDrain 写出。

// 一次取消的请求与结果，经中断同步在 DDI 与中断同步体之间传。
typedef struct _RKG_DISP_HWFQ_CANCEL {
  PRKG_DISP           Disp;
  ULONG               Source;
  ULONG               Where;                        // RKG_DISP_HWFQ_CANCEL_*
  ULONG               ReqCount;
  ULONG               Mask;                         // 请求里的层位图（日志行用）
  RKG_HWFQ_CANCEL_REQ Req[RKG_HWFQ_LAYERS];
  uint64_t            Cancelled[RKG_HWFQ_LAYERS];   // 出参：每层被取走的第一项（没有时为 0）
  ULONG               Removed;
  ULONG               Left;                         // 取走之后队列里剩下的项数
} RKG_DISP_HWFQ_CANCEL, *PRKG_DISP_HWFQ_CANCEL;

// 记一格取消日志（设备中断级只写环，不写日志行）。环里的一格由写方填、DPC 取；Seq 最后填，读侧看到序号时
// 字段已经写完。
static VOID
RkgDispHwfqCancelLogPut (_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_HWFQ_CANCEL_LOG *Rec)
{
  RKG_DISP_HWFQ_CANCEL_LOG *Slot;
  LONG                      Seq;

  Seq = InterlockedIncrement(&Disp->Hwfq.CancelLogSeq);
  Slot = &Disp->Hwfq.CancelLog[(ULONG)(Seq - 1) % RKG_DISP_HWFQ_CANCEL_LOG_RING];
  InterlockedExchange(&Slot->Seq, 0);
  RtlCopyMemory((PUCHAR)Slot + FIELD_OFFSET(RKG_DISP_HWFQ_CANCEL_LOG, Where),
                (const UCHAR *)Rec + FIELD_OFFSET(RKG_DISP_HWFQ_CANCEL_LOG, Where),
                sizeof(*Rec) - FIELD_OFFSET(RKG_DISP_HWFQ_CANCEL_LOG, Where));
  InterlockedExchange(&Slot->Seq, Seq);
}

// 一次取消的结果行：按限频记一格（前 8 次逐条，此后每 256 次一行，次数按源计）。Calls 是本源第几次取消。
static VOID
RkgDispHwfqCancelLogNote (_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_HWFQ_CANCEL *C, _In_ LONG Calls)
{
  RKG_DISP_HWFQ_CANCEL_LOG Rec;
  ULONG                     L;

  if (RkgHwfqCalcCancelLogDue((uint32_t)Calls) == 0u) {
    return;
  }
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Where = C->Where;
  Rec.Calls = Calls;
  Rec.Source = C->Source;
  Rec.PlaneCount = C->ReqCount;
  Rec.Layer = RKG_HWFQ_LAYER_NONE;
  Rec.Removed = C->Removed;
  Rec.Left = C->Left;
  Rec.Mask = (ULONG64)C->Mask;
  for (L = 0; L < C->ReqCount && L < RKG_HWFQ_LAYERS; L++) {
    Rec.Req[C->Req[L].Layer] = (ULONG64)C->Req[L].PresentId;
    Rec.Res[C->Req[L].Layer] = (ULONG64)C->Cancelled[C->Req[L].Layer];
  }
  // 已写进影子寄存器、还没生效的一笔（各层 MpoPendId）：它不在队列里，取消取不走，日志行写出它让这一笔可辨认。
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    Rec.Latched[L] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Plane.MpoPendId[C->Source][L], 0, 0);
  }
  RkgDispHwfqCancelLogPut(Disp, &Rec);
}

// 参数异常的原因行：每类原因只记一格（CancelRefusedSeen 的位），此后只计数。两个取消 DDI 都返回 STATUS_SUCCESS 并给
// 出参写 0：返回 STATUS_NOT_IMPLEMENTED 会让系统改调旧入口，回无效参数会把可降级的情形变成超时恢复。
static VOID
RkgDispHwfqCancelRefuseNote (_Inout_ PRKG_DISP Disp, _In_ ULONG Where, _In_ ULONG Source, _In_ ULONG PlaneCount,
                             _In_ ULONG BadLayer, _In_ ULONG BadPlane, _In_ ULONG Refuse)
{
  RKG_DISP_HWFQ_CANCEL_LOG Rec;
  LONG                     Mask = (LONG)(1ul << Refuse);
  LONG                     Calls;

  Calls = InterlockedIncrement(&Disp->Hwfq.CancelRefused[Refuse]);
  if ((InterlockedOr(&Disp->Hwfq.CancelRefusedSeen, 0) & Mask) != 0) {
    return;                                      // 这一类原因已经写过一行，此后只计数
  }
  (VOID)InterlockedOr(&Disp->Hwfq.CancelRefusedSeen, Mask);
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Where = Where;
  Rec.Refuse = Refuse;
  Rec.Calls = Calls;
  Rec.Source = Source;
  Rec.PlaneCount = PlaneCount;
  Rec.Layer = BadLayer;
  Rec.Plane = BadPlane;
  RkgDispHwfqCancelLogPut(Disp, &Rec);
}

// 中断同步体：按纯函数取走队列里的项，整理队列，按层计 cancelled，按限频记一行结果。取消之后各层"最后收下的
// 配置"就是剩下的队尾（队列空时 RkgDispHwfqLayerPrev 取最近一次执行的配置），没有单独的一份要改。
static BOOLEAN
RkgDispHwfqCancelSync (PVOID Ctx)
{
  RKG_DISP_HWFQ_CANCEL *C = (RKG_DISP_HWFQ_CANCEL *)Ctx;
  PRKG_DISP_HWFQ_SOURCE Queue = &C->Disp->Hwfq.Src[C->Source];
  RKG_HWFQ_CANCEL_OUT   Out;
  ULONG                 Count;
  ULONG                 I;
  ULONG                 L;
  LONG                  Calls;

  RtlZeroMemory(&Out, sizeof(Out));
  Count = (ULONG)Queue->Count;
  if (Count > RKG_HWFQ_POOL) {
    Count = RKG_HWFQ_POOL;
  }
  C->Removed = RkgHwfqCalcCancel(Queue->Item, Count, C->Req, C->ReqCount, &Out);
  for (I = 0; I < Count; I++) {
    if (Out.Remove[I] == 0u) {
      continue;
    }
    for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
      if ((Queue->Item[I].LayerMask & (1u << L)) != 0u) {
        (VOID)InterlockedIncrement(&C->Disp->Hwfq.Cancelled[C->Source][L]);
      }
    }
  }
  for (L = 0; L < RKG_HWFQ_LAYERS; L++) {
    C->Cancelled[L] = Out.PresentIdCancelled[L];
  }
  RkgDispHwfqQueueCompact(Queue, Out.Remove, Count);
  C->Left = (ULONG)Queue->Count;
  Calls = InterlockedIncrement(&C->Disp->Hwfq.CancelLogCalls[C->Source]);
  RkgDispHwfqCancelLogNote(C->Disp, C, Calls);
  return TRUE;
}

// 2.9：取消一层队列里编号不小于 PresentIdCancelRequested 的那些项（设备中断级）。WDK 要求这个 DDI 总是返回成功：
// 入参为空、源号或层号越界都只把出参写 0、记下原因行（每类原因第一次）并返回 STATUS_SUCCESS。
NTSTATUS
RkgDispHwfqCancelQueuedFlips (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CANCELQUEUEDFLIPS pArgs)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP            Disp;
  RKG_DISP_HWFQ_CANCEL C;
  uint32_t             Layers[RKG_HWFQ_LAYERS];
  ULONG                Source;
  ULONG                Layer;
  uint32_t             Why = RKG_HWFQ_CANCEL_WHY_NONE;
  uint32_t             Bad = RKG_HWFQ_LAYER_NONE;

  if (pArgs == NULL) {
    Disp = (Dev != NULL) ? Dev->Disp : NULL;
    if (Disp != NULL) {
      RkgDispHwfqCancelRefuseNote(Disp, RKG_DISP_HWFQ_CANCEL_QUEUED_FLIPS, 0u, 0u, RKG_HWFQ_LAYER_NONE,
                                  RKG_HWFQ_LAYER_NONE, RKG_HWFQ_CANCEL_WHY_ARGS);
    } else {
      RkgDispHwfqNoteNoContext(0u, 0u);
    }
    return STATUS_SUCCESS;
  }
  pArgs->PresentIdCancelled = 0ull;
  Source = (ULONG)pArgs->VidPnSourceId;
  Layer = (ULONG)pArgs->LayerIndex;
  Layers[0] = (uint32_t)Layer;
  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  if (Disp == NULL) {
    RkgDispHwfqNoteNoContext(Source, Layer);
    return STATUS_SUCCESS;
  }
  if (RkgHwfqCalcCancelCheck((uint32_t)Source, 1u, 0u, Layers, &Why, &Bad) == 0u) {
    RkgDispHwfqCancelRefuseNote(Disp, RKG_DISP_HWFQ_CANCEL_QUEUED_FLIPS, Source, 1u, Bad, RKG_HWFQ_LAYER_NONE, Why);
    return STATUS_SUCCESS;
  }
  if (RkgDispHwfqDeclared(Disp) == FALSE || RkgDispHwfqFrozen(Disp) != FALSE) {
    return STATUS_SUCCESS;                       // 没有声明或蓝屏之后：出参已经是 0
  }
  C.Disp = Disp;
  C.Source = Source;
  C.Where = RKG_DISP_HWFQ_CANCEL_QUEUED_FLIPS;
  C.ReqCount = 1u;
  C.Mask = 1u << Layer;
  C.Removed = 0u;
  C.Left = 0u;
  RtlZeroMemory(C.Cancelled, sizeof(C.Cancelled));
  RtlZeroMemory(C.Req, sizeof(C.Req));
  C.Req[0].Layer = Layer;
  C.Req[0].PresentId = (uint64_t)pArgs->PresentIdCancelRequested;
  RkgDispMpoRecSync(Disp, RkgDispHwfqCancelSync, &C);
  pArgs->PresentIdCancelled = (ULONGLONG)C.Cancelled[Layer];
  return STATUS_SUCCESS;
}

// 3.0：取消一次调用里各平面指定编号起的那些项（设备中断级）。参数异常（入参为空、源号越界、平面数为 0 或超过 3、
// 平面指针数组或其中一项为空、层号越界）时每个平面的出参写 0、记下原因行（每类原因第一次）并返回 STATUS_SUCCESS：
// 返回 STATUS_NOT_IMPLEMENTED 会让系统改调 CancelQueuedFlips，回无效参数会把可降级的情形变成超时恢复。
NTSTATUS
RkgDispHwfqCancelFlips (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CANCELFLIPS pArgs)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP            Disp;
  RKG_DISP_HWFQ_CANCEL C;
  uint32_t             Layers[RKG_HWFQ_LAYERS];
  ULONG                Source;
  ULONG                Count;
  ULONG                N;
  ULONG                I;
  uint32_t             PlanesNull = 0u;
  uint32_t             Why = RKG_HWFQ_CANCEL_WHY_NONE;
  uint32_t             Bad = RKG_HWFQ_LAYER_NONE;
  ULONG                Plane = RKG_HWFQ_LAYER_NONE;

  if (pArgs == NULL) {
    Disp = (Dev != NULL) ? Dev->Disp : NULL;
    if (Disp != NULL) {
      RkgDispHwfqCancelRefuseNote(Disp, RKG_DISP_HWFQ_CANCEL_FLIPS, 0u, 0u, RKG_HWFQ_LAYER_NONE,
                                  RKG_HWFQ_LAYER_NONE, RKG_HWFQ_CANCEL_WHY_ARGS);
    } else {
      RkgDispHwfqNoteNoContext(0u, 0u);
    }
    return STATUS_SUCCESS;
  }
  Source = (ULONG)pArgs->VidPnSourceId;
  Count = (ULONG)pArgs->PlaneCount;
  // 前三个平面的层号先读出来（超过三个按参数异常拒绝），各平面的出参按 PlaneCount 全部清 0：指针为空的项没有出参，
  // 记下它的下标供原因行写出。
  N = (Count < RKG_HWFQ_LAYERS) ? Count : RKG_HWFQ_LAYERS;
  for (I = 0; I < N; I++) {
    Layers[I] = RKG_HWFQ_LAYER_NONE;
  }
  if (pArgs->ppPlanes == NULL) {
    PlanesNull = 1u;
  } else {
    for (I = 0; I < N; I++) {
      if (pArgs->ppPlanes[I] != NULL) {
        Layers[I] = (ULONG)pArgs->ppPlanes[I]->LayerIndex;
      }
    }
    for (I = 0; I < Count; I++) {
      if (pArgs->ppPlanes[I] == NULL) {
        PlanesNull = 1u;
        if (Plane == RKG_HWFQ_LAYER_NONE) {
          Plane = I;
        }
        continue;
      }
      pArgs->ppPlanes[I]->PresentIdCancelled = 0ull;
    }
  }
  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  if (Disp == NULL) {
    RkgDispHwfqNoteNoContext(Source, 0u);
    return STATUS_SUCCESS;
  }
  if (RkgHwfqCalcCancelCheck((uint32_t)Source, (uint32_t)Count, PlanesNull, Layers, &Why, &Bad) == 0u) {
    RkgDispHwfqCancelRefuseNote(Disp, RKG_DISP_HWFQ_CANCEL_FLIPS, Source, Count, Bad, Plane, Why);
    return STATUS_SUCCESS;
  }
  if (RkgDispHwfqDeclared(Disp) == FALSE || RkgDispHwfqFrozen(Disp) != FALSE) {
    return STATUS_SUCCESS;                       // 没有声明或蓝屏之后：各平面的出参已经是 0
  }
  C.Disp = Disp;
  C.Source = Source;
  C.Where = RKG_DISP_HWFQ_CANCEL_FLIPS;
  C.ReqCount = Count;
  C.Mask = 0u;
  C.Removed = 0u;
  C.Left = 0u;
  RtlZeroMemory(C.Cancelled, sizeof(C.Cancelled));
  RtlZeroMemory(C.Req, sizeof(C.Req));
  for (I = 0; I < Count; I++) {
    C.Req[I].Layer = Layers[I];
    C.Req[I].PresentId = (uint64_t)pArgs->ppPlanes[I]->PresentIdCancelRequested;
    C.Mask |= 1u << Layers[I];
  }
  RkgDispMpoRecSync(Disp, RkgDispHwfqCancelSync, &C);
  for (I = 0; I < Count; I++) {
    pArgs->ppPlanes[I]->PresentIdCancelled = (ULONGLONG)C.Cancelled[Layers[I]];
  }
  return STATUS_SUCCESS;
}

#else /* RKG_DDI_LEVEL < 30 */

// 级别低于 3.0 时本模块的队列与日志整体不编。三处记账与 ISR 的调用点在各档都在，这里给空实现：
// 未声明时这些记录恒为空，空实现与"什么也不做"逐字相同。

// 低档不声明硬件翻转队列：类型判定、保持位与统计行的调用方都按"没有"处理。
BOOLEAN
RkgDispHwfqDeclared (_In_opt_ PRKG_DISP Disp)
{
  UNREFERENCED_PARAMETER(Disp);
  return FALSE;
}

BOOLEAN
RkgDispHwfqLogBufAny (_In_opt_ PRKG_DISP Disp, _In_ ULONG Source)
{
  UNREFERENCED_PARAMETER(Disp);
  UNREFERENCED_PARAMETER(Source);
  return FALSE;
}

BOOLEAN
RkgDispHwfqLogBuf (_In_opt_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer)
{
  UNREFERENCED_PARAMETER(Disp);
  UNREFERENCED_PARAMETER(Source);
  UNREFERENCED_PARAMETER(Layer);
  return FALSE;
}

BOOLEAN
RkgDispHwfqQueueNonEmpty (_In_opt_ PRKG_DISP Disp)
{
  UNREFERENCED_PARAMETER(Disp);
  return FALSE;
}

ULONG
RkgDispHwfqLogIndex (_In_opt_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer)
{
  UNREFERENCED_PARAMETER(Disp);
  UNREFERENCED_PARAMETER(Source);
  UNREFERENCED_PARAMETER(Layer);
  return 0u;
}

BOOLEAN
RkgDispHwfqNotifyWanted (_In_opt_ PRKG_DISP Disp, _In_ ULONG Source)
{
  UNREFERENCED_PARAMETER(Disp);
  UNREFERENCED_PARAMETER(Source);
  return FALSE;
}

VOID
RkgDispHwfqStatsDrain (_Inout_ PRKG_DISP Disp)
{
  UNREFERENCED_PARAMETER(Disp);
}

VOID
RkgDispHwfqCountsLog (_In_opt_ PRKG_DISP Disp)
{
  UNREFERENCED_PARAMETER(Disp);
}

VOID
RkgDispHwfqRetire (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Mask, _In_ const ULONG64 *Ids,
                   _In_ BOOLEAN Shown)
{
  UNREFERENCED_PARAMETER(Disp);
  UNREFERENCED_PARAMETER(Source);
  UNREFERENCED_PARAMETER(Mask);
  UNREFERENCED_PARAMETER(Ids);
  UNREFERENCED_PARAMETER(Shown);
}

VOID
RkgDispHwfqIsr (_Inout_ PRKG_DISP Disp)
{
  UNREFERENCED_PARAMETER(Disp);
}

// 低于 3.0 档不声明硬件翻转队列，队列恒空：TDR 复位与重启、模式切换、显示路径销毁与翻转前都会清空队列，
// 空队列没有可清的项，这里什么都不做。
VOID
RkgDispHwfqFlush (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ BOOLEAN Log, _In_ ULONG Where)
{
  UNREFERENCED_PARAMETER(Disp);
  UNREFERENCED_PARAMETER(Source);
  UNREFERENCED_PARAMETER(Log);
  UNREFERENCED_PARAMETER(Where);
}

// 低于 3.0 档不声明硬件翻转队列，队列恒空：蓝屏冻结只对队列项与 ISR 回放起作用，没有队列时无需置位，
// 这里什么都不做。
VOID
RkgDispHwfqFreeze (_Inout_ PRKG_DISP Disp)
{
  UNREFERENCED_PARAMETER(Disp);
}

#endif /* RKG_DDI_LEVEL >= 30 */

// 合计（Escape 0xE0E 的 hwfq_* 字段）：所有源所有层的七项计数加在一起，与停设备时的 "disp hwfq counts:" 行同源。
// 每一层的十三项计数各自原子读，取到的不是同一瞬间的一份；合计只用于观察与判据的相对比较，不要求
// 逐项一致。没声明（开关为 0，或系统只允许高码率档的包）或从没用过队列时各项为 0、层数为 0。
// 各项加到 32 位上限为止，不因溢出回绕成小值。读法不依赖档位（每个计数直接原子读），因此放在两档的公共段。PASSIVE。
VOID
RkgDispHwfqTotalsFill (_In_opt_ PRKG_DISP Disp, _Out_ PRKG_HWFQ_TOTALS Out)
{
  LONG     Values[RKG_DISP_HWFQ_STAT_COUNT];
  uint64_t Queued = 0ull;
  uint64_t Shown = 0ull;
  uint64_t Late = 0ull;
  uint64_t Cancelled = 0ull;
  uint64_t Flushed = 0ull;
  uint64_t OsLate = 0ull;
  uint64_t Layers = 0ull;
  ULONG    Source;
  ULONG    Layer;
  ULONG    I;
  BOOLEAN  Any;

  if (Out == NULL) {
    return;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (Disp == NULL || RkgDispHwfqDeclared(Disp) == FALSE) {
    return;
  }
  for (Source = 0; Source < RKG_DISP_SRC_COUNT; Source++) {
    for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
      PRKG_DISP_HWFQ_SOURCE Q = &Disp->Hwfq.Src[Source];
      PRKG_DISP_HWFQ_LAYER  L = &Disp->Hwfq.Layer[Source][Layer];

      Values[RKG_DISP_HWFQ_STAT_IMMEDIATE] = InterlockedCompareExchange(&Q->Immediate[Layer], 0, 0);
      Values[RKG_DISP_HWFQ_STAT_QUEUED] = InterlockedCompareExchange(&Q->Queued[Layer], 0, 0);
      Values[RKG_DISP_HWFQ_STAT_REPLAYED] = InterlockedCompareExchange(&Q->Replayed[Layer], 0, 0);
      Values[RKG_DISP_HWFQ_STAT_SUPERSEDED] = InterlockedCompareExchange(&Q->Superseded[Layer], 0, 0);
      Values[RKG_DISP_HWFQ_STAT_RETRY_BUSY] = InterlockedCompareExchange(&Q->RetryBusy[Layer], 0, 0);
      Values[RKG_DISP_HWFQ_STAT_RETRY_FULL] = InterlockedCompareExchange(&Q->RetryFull[Layer], 0, 0);
      Values[RKG_DISP_HWFQ_STAT_CANCELLED] = InterlockedCompareExchange(&Disp->Hwfq.Cancelled[Source][Layer], 0, 0);
      Values[RKG_DISP_HWFQ_STAT_SHOWN] = InterlockedCompareExchange(&L->Shown, 0, 0);
      Values[RKG_DISP_HWFQ_STAT_LOGGED_CANCELLED] = InterlockedCompareExchange(&L->Cancelled, 0, 0);
      Values[RKG_DISP_HWFQ_STAT_LATE] = InterlockedCompareExchange(&Q->Late[Layer], 0, 0);
      Values[RKG_DISP_HWFQ_STAT_OS_LATE] = InterlockedCompareExchange(&Q->OsLate[Layer], 0, 0);
      Values[RKG_DISP_HWFQ_STAT_DROPPED] = InterlockedCompareExchange(&L->Dropped, 0, 0);
      Values[RKG_DISP_HWFQ_STAT_FLUSHED] = InterlockedCompareExchange(&Disp->Hwfq.Flushed[Source][Layer], 0, 0);
      // 十三项全 0 的层不算用过（与停设备时的合计行同一判据）；用过的层整份相加。
      Any = FALSE;
      for (I = 0; I < RKG_DISP_HWFQ_STAT_COUNT; I++) {
        if (Values[I] != 0) {
          Any = TRUE;
          break;
        }
      }
      if (!Any) {
        continue;
      }
      Layers++;
      Queued += (uint64_t)Values[RKG_DISP_HWFQ_STAT_QUEUED];
      Shown += (uint64_t)Values[RKG_DISP_HWFQ_STAT_SHOWN];
      Late += (uint64_t)Values[RKG_DISP_HWFQ_STAT_LATE];
      Cancelled += (uint64_t)Values[RKG_DISP_HWFQ_STAT_CANCELLED];
      Flushed += (uint64_t)Values[RKG_DISP_HWFQ_STAT_FLUSHED];
      OsLate += (uint64_t)Values[RKG_DISP_HWFQ_STAT_OS_LATE];
    }
  }
  Out->Queued = (Queued > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Queued;
  Out->Shown = (Shown > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Shown;
  Out->Late = (Late > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Late;
  Out->Cancelled = (Cancelled > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Cancelled;
  Out->Flushed = (Flushed > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Flushed;
  Out->OsLate = (OsLate > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)OsLate;
  Out->Layers = (Layers > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Layers;
}
