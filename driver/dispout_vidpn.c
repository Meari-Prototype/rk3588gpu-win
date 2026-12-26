// dispout_vidpn.c：VidPn DDI——拓扑、模式枚举与 Commit 记账。
// 文档：DSP-TOP-VIDPN、DSP-TOP-STIM、DSP-HDMI-CLONE
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本文件实现 VidPn 1/2 的 DDI：取接口、IsSupportedVidPn、RecommendFunctionalVidPn、
// SetVidPnSourceVisibility、UpdateActiveVidPnPresentPath、QueryVidPnHWCapability、
// EnumVidPnCofuncModality 与 RecommendMonitorModes（模式表取 Tgt[]）、CommitVidPn 的记账版
// （按源记模式、行距、格式、旋转与可见，不写硬件）、旋转、UpdateMonitorLinkInfo、
// 第一个口的目标模式与监视器源模式按 VP2 的固件时序填完整（系统在驱动提供 ControlInterrupt 后
// 不再接受全 NOTSPECIFIED 的目标模式）、第二个口填一组有效频率（任何目标模式都不再报 0/0），
// 以及路径字段的接受口径（纯函数 RkgDispCalcPathFieldCheck）与拒因的一次性日志与计数。
//
// 并发规则：VidPn 与模式 DDI 一律在 PASSIVE_LEVEL，本文件只记账，不分配内存、不写显示硬件。
// 两源两目标：源与目标任意配对，目标 t 由本口的 VPt 扫接它的那个源的缓冲。
// 一个源接两个目标是复制，一个源接一个目标是单路；目标 1 在单路下报自己的 EDID 模式表。
// 路径判定与每个目标的源映射在 dispout_calc.c（纯函数，主机单测已核对）。
//
#include "wddmif.h"                                  // RkgDiagCountDdi（显示 DDI 也计数）
#include "dispout.h"                                 // 另有输出色彩空间切换之后重写 AVI 的 RkgDispModeHdrSwitch
#include "dispout_hdptx.h"                           // 模式表问锁相环有没有这条像素时钟的参数
#include "dispout_hdmiqp.h"                          // 内容类型写 AVI，按目标记录重建帧
#include "dispout_audio.h"                           // 第一个口不换模式的提交结果之后补开音频包的调用点号

// ---- 第一个口的完整时序 ----------------------------------------------------------------------------------
// 系统在驱动提供 ControlInterrupt（硬件垂直同步）时不再接受全 NOTSPECIFIED 的目标模式：
// dxgkrnl 的 AddModeImpl 先在 SupportHWVSync 为真时拒绝（STATUS_GRAPHICS_INVALID_FREQUENCY），
// 旧 HDMI 显示驱动不提供 ControlInterrupt，所以它填"未指定"也能过。这里把固件设在 VP2 上的时序
// 换算成系统要的字段，目标模式与监视器源模式填同一组值（两边要能对上）。
// 换算只用纯函数（dispout_calc.c），本结构只在本文件里用。有 EDID 模式表的目标不经这里：每条模式按与模式表对齐的
// 去重列表报告自己的时序（RkgDispCalcReportSignal，隔行报场频），这里只给接管模式与读回不可用时的 CEA-861 参考值。
typedef struct _RKG_DISP_SIGNAL {
  ULONG Specified;      // 1 = 用这些值填 VideoSignalInfo；0 = 维持 NOTSPECIFIED（第二个口）
  ULONG FromFirmware;   // 1 = 来自 VP2 读回；0 = CEA-861 1920x1080@60 参考值
  ULONG HTotal;         // 总列数
  ULONG VTotal;         // 总行数
  ULONG HActive;        // 固件时序的有效列
  ULONG VActive;        // 固件时序的有效行
  ULONG VSyncNum;       // 刷新率（有理数，分子）
  ULONG VSyncDen;       // 刷新率（有理数，分母；读回与 CEA 参考值时为 1）
  ULONG HSyncHz;        // 行频
  ULONG PixelRateHz;    // 像素时钟
  ULONG Interlaced;     // 1 = 隔行
} RKG_DISP_SIGNAL;

// 取第一个口的信号时序：VP2 的四个时序寄存器（Start 时只读，Disp->Post.Timing）+ 实测帧长算出的刷新率。
// Width/Height 非 0 时再核这条模式装不装得进读回的时序（有效区与总尺寸），装不下整组改用 CEA 参考值，
// 免得报出总尺寸小于有效区的目标模式。第二个口没有读回时序，Specified = 0，由 RkgDispModeSignal 按 CEA 的
// 消隐量给每条模式配一组。调用方不持 Disp->Lock。
static VOID
RkgDispGetSignal (PRKG_DISP Disp, ULONG Target, ULONG Width, ULONG Height, RKG_DISP_SIGNAL *Signal)
{
  ULONG64  Period;
  uint32_t Refresh;
  uint32_t Ht = 0;
  uint32_t Vt = 0;
  uint32_t Ha = 0;
  uint32_t Va = 0;
  uint32_t Vs = 0;
  uint32_t Hs = 0;
  uint32_t Pr = 0;
  uint32_t Il = 0;

  if (Signal == NULL) {
    return;
  }
  RtlZeroMemory(Signal, sizeof(*Signal));
  if (Disp == NULL || Target != RKG_DISP_PORT0) {
    return;
  }
  Signal->Specified = 1;

  // 帧长由 ISR 写、这里只读（64 位量走 Interlocked）。
  Period = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Irq.PortPeriod100ns[RKG_DISP_PORT0], 0, 0);
  Refresh = RkgDispCalcRefreshHz(Period);
  if (Disp->Post.Timing.Valid != 0) {
    Signal->FromFirmware = RkgDispCalcSignalFromTiming(
        Disp->Post.Timing.HTotalHsEnd, Disp->Post.Timing.HactStEnd, Disp->Post.Timing.VTotalVsEnd, Disp->Post.Timing.VactStEnd,
        Disp->Post.Timing.DspCtrl, Refresh, &Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  }
  if (Signal->FromFirmware == 0) {
    RkgDispCalcSignalFallback(&Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
  } else if (Width != 0 && Height != 0 && (Width >= Ht || Height >= Vt)) {
    // 读回时序装不下这条模式（理论上只有接管模式一条，发生就说明读回的不是这组）：整组改用 CEA。
    GpuLog('W', RKG_DISP_LOG_VIDPN " target 0 timing %lux%lu does not fit mode %lux%lu: using the CEA fallback",
           Ht, Vt, Width, Height);
    RkgDispCalcSignalFallback(&Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);
    Signal->FromFirmware = 0;
  }

  Signal->HTotal = Ht;
  Signal->VTotal = Vt;
  Signal->HActive = Ha;
  Signal->VActive = Va;
  Signal->VSyncNum = Vs;
  Signal->VSyncDen = 1;
  Signal->HSyncHz = Hs;
  Signal->PixelRateHz = Pr;
  Signal->Interlaced = Il;
}

// 同一个口只记一次时序行（EnumVidPnCofuncModality 在启动路径上会被调十几次）。
static volatile LONG RkgDispSignalLogSeq;
// 复制源的两张表交集为空的 W 行只写一次（enum 会被反复调，同一张空交集不该让日志被重复行占满）。
static volatile LONG RkgDispCloneSrcEmptyLogSeq;
// 按路径缩放过滤后一条模式都不剩的两种 W 行各只写一次：enum 在启动路径上会被调十几次，同一原因连写会让重复行占满日志。
// SrcSide：没有源模式在目标侧（pin 住的目标模式或整张目标表）可行；TgtSide：没有目标模式在已 pin 的源侧可行。
static volatile LONG RkgDispEnumSrcSideNoFitLogSeq;
static volatile LONG RkgDispEnumTgtSideNoFitLogSeq;
// 钉住的目标模式不在该目标报告给系统的模式表里：同一原因（按目标号）只写第一次完整的一行，之后只计数。
static volatile LONG RkgDispPinnedModeMissCount[RKG_DISP_TGT_COUNT];
// 目标 2（DP）没接或没报出来时报空模式集的原因行：每个原因只写一次（enum 在启动路径上会被调十几次）。
// 位图：bit n = 原因 n（RKG_DISP_DP_*）已经写过。
static volatile LONG mgDispDpTgtWhySeen;
// 目标 2 的模式表丢掉隔行项的原因行只写第一次（enum 与热插拔都会重建这张表）。
static volatile LONG mgDispDpIlaceSeen;

// 因整卡复位关窗标记挡住的次数（各自清 0 于下一次不被它挡住的调用；第一次写 I，之后降 D）：可见性打开目标 2
// （RkgDispVisDpApply）、第二个口绑定（RkgDispPort1Bind）、目标 2 提交时点亮（RkgDispCommitDpMode）。
static volatile LONG RkgDispTdrHeldDp;
static volatile LONG RkgDispTdrHeldBind;
static volatile LONG RkgDispTdrHeldLit;

// 停设备时把上面三项清 0（RkgDispStop 在热插拔线程退出之后调）。它们是文件级的，不随显示上下文释放：不清时设备停止
// 再启动之后，挡住的第一行会因为沿用上一次设备的计数被降成 D。可重复调。任意 IRQL。
VOID
RkgDispVidPnTdrHeldReset (VOID)
{
  InterlockedExchange(&RkgDispTdrHeldDp, 0);
  InterlockedExchange(&RkgDispTdrHeldBind, 0);
  InterlockedExchange(&RkgDispTdrHeldLit, 0);
}

static VOID
RkgDispLogSignal (ULONG Target, CONST RKG_DISP_SIGNAL *Signal)
{
  if (Signal == NULL || Signal->Specified == 0) {
    return;
  }
  if (InterlockedIncrement(&RkgDispSignalLogSeq) != 1) {
    return;
  }
  GpuLog('I', RKG_DISP_LOG_VIDPN " target %lu timing (%s): total %lux%lu active %lux%lu, %lu/%lu Hz, hsync %lu Hz, pixel "
         "%lu Hz, %s", Target, (Signal->FromFirmware != 0) ? "VP2 readback" : "CEA fallback", Signal->HTotal,
         Signal->VTotal, Signal->HActive, Signal->VActive, Signal->VSyncNum, Signal->VSyncDen, Signal->HSyncHz,
         Signal->PixelRateHz,
         (Signal->Interlaced != 0) ? "interlaced" : "progressive");
}

// 取 hVidPn 的 V1 接口（全部 DDI 共用的第一步；失败即 DMM 层错误，原样上交）。
// 回调 DxgkCbQueryVidPnInterface 只收 VidPn 句柄，不收适配器句柄 [SDK: d3dkmddi.h]。
static NTSTATUS
RkgDispVidpnGetIface (PGPU_DEVICE Dev, D3DKMDT_HVIDPN hVidPn, const DXGK_VIDPN_INTERFACE **ppIface)
{
  NTSTATUS Status;

  if (ppIface == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  *ppIface = NULL;
  if (Dev->Iface.DxgkCbQueryVidPnInterface == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  // 回调 DxgkCbQueryVidPnInterface 只收 VidPn 句柄、版本与输出指针，不收适配器句柄 [SDK: d3dkmddi.h]。
  Status = Dev->Iface.DxgkCbQueryVidPnInterface(hVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, ppIface);
  if (!NT_SUCCESS(Status)) {
    GpuLog('E', RKG_DISP_LOG_VIDPN " QueryVidPnInterface failed 0x%08x", (ULONG)Status);
  }
  return Status;
}

// ---- 路径字段校验 --------------------------------------------------------------
// 只认允许的源/目标组合；四个变换/颜色字段照 RkgDispCalcPathFieldCheck 的口径：没定（0、254、255）仍然
// 接受，由后面的 pin 决定，只有明确写了而驱动不支持的值才拒（5 Custom、253 与带偏移的旋转等）。缩放 1～4
// 接受，可行性另由提交与拓扑校验按缩放计划判。三个 VidPn DDI（IsSupportedVidPn、CommitVidPn、
// UpdateActiveVidPnPresentPath）都走这一处，口径只有一份。
// EnumVidPnCofuncModality 不做这项判断：它只重建模式集与路径变换支持，没有拒绝路径的出口。

// 拒因。启动路径上系统会把这张 VidPn 问十几次，同一个原因只写第一次日志，之后只计数（次数挂在
// IsSupportedVidPn 的结束行上）。
typedef enum _RKG_DISP_REJECT {
  RKG_DISP_REJECT_SOURCE = 0,   // 源号越界
  RKG_DISP_REJECT_TARGET,       // 目标号越界
  RKG_DISP_REJECT_PATH_PAIR,    // 源/目标组合不在允许的两源两目标里
  RKG_DISP_REJECT_GAMMA,        // GammaRamp.Type
  RKG_DISP_REJECT_SCALING,      // ContentTransformation.Scaling
  RKG_DISP_REJECT_ROTATION,     // ContentTransformation.Rotation
  RKG_DISP_REJECT_COLOR,        // VidPnTargetColorBasis
  RKG_DISP_REJECT_FIELD,        // 纯函数给出的、这里不认识的路径字段拒因（值是拒因码）
  RKG_DISP_REJECT_TGT_SCAN,     // pin 的目标模式的扫描顺序：隔行下场优先、OTHER、未初始化
  RKG_DISP_REJECT_PATH_COUNT,   // 路径数超过目标数，或枚举数与计数不符
  RKG_DISP_REJECT_TOPOLOGY,     // 整张拓扑不合格（同一目标两条路径等）
  RKG_DISP_REJECT_CLONE_ROT,    // 复制：两条路径都已 pin 的内容旋转不同
  RKG_DISP_REJECT_CLONE_DP_MODE, // 复制里含目标 2：两条已 pin 的目标模式不同（VP0 要按同一模式扫描）
  RKG_DISP_REJECT_SCALE_FIT,    // 路径的缩放与源、目标尺寸不配
  RKG_DISP_REJECT_SRC_TYPE,     // pin 的源模式 Type 不是平面图形
  RKG_DISP_REJECT_SRC_COLOR,    // pin 的源模式 Format.Graphics.ColorBasis
  RKG_DISP_REJECT_SRC_ACCESS,   // pin 的源模式 Format.Graphics.PixelValueAccessMode
  RKG_DISP_REJECT_SRC_FORMAT,   // pin 的源模式 Format.Graphics.PixelFormat
  RKG_DISP_REJECT_SRC_SIZE,     // pin 的源模式宽高与行距
  RKG_DISP_REJECT_TGT_MODE,     // pin 的目标模式不在该目标报告给系统的模式表里
  RKG_DISP_REJECT_DP_TGT_OFF,   // 含目标 2（DP）的路径，而目标 2 没接
  RKG_DISP_REJECT_S3D_PAIR,     // 立体源模式与目标模式不配（帧封装能力、扫描顺序或尺寸）
  RKG_DISP_REJECT_S3D_CLONE,    // 立体源同时接两个目标
  RKG_DISP_REJECT_MAX
} RKG_DISP_REJECT;

static const char *const RkgDispRejectName[RKG_DISP_REJECT_MAX] = {
  "source id", "target id", "source->target pair", "gamma ramp type", "scaling", "rotation", "color basis",
  "unknown path field reason", "pinned target scan ordering", "path count", "topology", "clone rotation",
  "clone dp target mode", "path scaling fit", "source mode type", "source mode color basis",
  "source mode access mode", "source mode pixel format", "source mode size", "pinned target mode",
  "target 2 not connected", "stereo source-target pair", "stereo clone"
};

static volatile LONG RkgDispRejectSeen[RKG_DISP_REJECT_MAX];   // 这个原因已经写过日志
static volatile LONG RkgDispRejectCount[RKG_DISP_REJECT_MAX];  // 这个原因出现的次数

// 给一个拒因计一次数。返回 TRUE = 这个原因第一次出现，调用方写出完整的原因行；之后返回 FALSE，只计数。
static BOOLEAN
RkgDispRejectFirst (RKG_DISP_REJECT Reason)
{
  (VOID)InterlockedIncrement(&RkgDispRejectCount[Reason]);
  return (InterlockedIncrement(&RkgDispRejectSeen[Reason]) == 1) ? TRUE : FALSE;
}

// 写一行拒因：哪个 DDI、哪条路径、哪个字段、取值多少、回什么码。同一个原因只写第一次，之后只计数。
static VOID
RkgDispLogReject (const char *Where, RKG_DISP_REJECT Reason, ULONG Source, ULONG Target, ULONG Value,
                  NTSTATUS Status)
{
  CHAR Detail[64];

  if (!RkgDispRejectFirst(Reason)) {
    return;
  }
  if (Reason >= RKG_DISP_REJECT_PATH_COUNT) {
    (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "%s = %lu", RkgDispRejectName[Reason], Value);
  } else {
    (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "path %lu->%lu field %s = %lu", Source, Target,
                             RkgDispRejectName[Reason], Value);
  }
  GpuLog('W', RKG_DISP_LOG_VIDPN " %s: %s rejected (status 0x%08x; later ones of this reason are only counted)",
         Where, Detail, (ULONG)Status);
}

// 钉住的目标模式的扫描顺序（D3DDDI_VSSLO_*）只收逐行与隔行上场优先（RkgDispCalcScanOrderOk）。别的值写一行拒因：
// 对象是源与目标、字段是 ScanLineOrdering、取值是原值（这个拒因排在 RKG_DISP_REJECT_PATH_COUNT 之前，拒因行走带路径的
// 分支）；返回 FALSE，调用方按不支持拒绝。同一原因只写第一次，之后计数。
static BOOLEAN
RkgDispVidpnScanOrderOk (const char *Where, ULONG Source, ULONG Target, uint32_t ScanLineOrdering)
{
  if (RkgDispCalcScanOrderOk(ScanLineOrdering) != 0u) {
    return TRUE;
  }
  RkgDispLogReject(Where, RKG_DISP_REJECT_TGT_SCAN, Source, Target, (ULONG)ScanLineOrdering,
                   STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED);
  return FALSE;
}

// 源与目标模式在立体约束下的配对结论。源还没 pin 是正常候选状态，立体门禁不介入；源已 pin 为 GRAPHICS_STEREO
// 时先核目标类型：DP 目标即使还没 pin 也没有帧封装输出路径，立即拒绝；HDMI 目标还没 pin 时按候选拓扑放行。
// 目标已 pin 而它不是报告过的 EDID 模式时按 Fp3d = 0 传入，帧封装能力无从成立，按没有帧封装能力拒绝。
static uint32_t
RkgDispVidpnS3dPairResult (ULONG Target, ULONG SrcType, ULONG SrcW, ULONG SrcH, ULONG TgtW, ULONG TgtH,
                           ULONG TgtModeOk, CONST RKG_DISP_EDID_MODE *TgtMode)
{
  uint32_t SrcPinned = (SrcW != 0 && SrcH != 0) ? 1u : 0u;
  uint32_t TgtPinned = (TgtW != 0 && TgtH != 0) ? 1u : 0u;
  uint32_t Fp3d = (TgtPinned != 0u && TgtModeOk != 0 && TgtMode != NULL) ? (uint32_t)TgtMode->Fp3d : 0u;
  uint32_t Interlaced = (TgtPinned != 0u && TgtModeOk != 0 && TgtMode != NULL) ? (uint32_t)TgtMode->Interlaced : 0u;

  return RkgDispCalcS3dPairPath(RkgDispCalcTgtIsHdmiPort(Target), SrcPinned, (uint32_t)SrcType, TgtPinned,
                                (uint32_t)SrcW, (uint32_t)SrcH, (uint32_t)TgtW, (uint32_t)TgtH, Fp3d, Interlaced);
}

// 立体配对拒绝行：对象（源与目标）、字段（源类型、两边尺寸、目标模式的 Fp3d 与隔行位）与取值写全；
// 同一原因只写第一次，之后只计数。
static VOID
RkgDispVidpnS3dPairReject (PCSTR Where, ULONG Source, ULONG Target, ULONG SrcType, ULONG SrcW, ULONG SrcH,
                           ULONG TgtW, ULONG TgtH, CONST RKG_DISP_EDID_MODE *TgtMode, uint32_t Result)
{
  if (!RkgDispRejectFirst(RKG_DISP_REJECT_S3D_PAIR)) {
    return;
  }
  GpuLog('W', RKG_DISP_LOG_VIDPN " %s: path %lu->%lu stereo pair rejected: source type %lu (%s) %lux%lu, target "
         "%lux%lu fp3d %lu interlaced %lu: %s (status 0x%08x; later ones of this reason are only counted)", Where,
         Source, Target, SrcType, RkgDispCalcS3dSourceTypeName((uint32_t)SrcType), SrcW, SrcH, TgtW, TgtH,
         (TgtMode != NULL) ? (ULONG)TgtMode->Fp3d : 0u, (TgtMode != NULL) ? (ULONG)TgtMode->Interlaced : 0u,
         RkgDispCalcS3dPairName(Result), (ULONG)STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED);
}

// 把各拒因的次数拼成 "rotation 13, scaling 1"；一次都没拒时写空串。
static VOID
RkgDispRejectTotals (char *Buf, size_t Size)
{
  CHAR   Item[48];
  size_t Len = 0;
  size_t ItemLen = 0;
  ULONG  i;
  LONG   Count;

  Buf[0] = '\0';
  for (i = 0; i < RKG_DISP_REJECT_MAX; i++) {
    Count = InterlockedCompareExchange(&RkgDispRejectCount[i], 0, 0);
    if (Count == 0) {
      continue;
    }
    (VOID)RtlStringCbPrintfA(Item, sizeof(Item), "%s %s %ld", (Len != 0) ? "," : "", RkgDispRejectName[i], Count);
    (VOID)RtlStringCbLengthA(Item, sizeof(Item), &ItemLen);
    if (Len + ItemLen + 1 > Size) {
      break;                                   // 放不下就截断：这只是诊断行
    }
    RtlCopyMemory(Buf + Len, Item, ItemLen + 1);
    Len += ItemLen;
  }
}

static NTSTATUS
RkgDispVidpnPathFieldsValid (const char *Where, CONST D3DKMDT_VIDPN_PRESENT_PATH *Path, ULONG SrcCount,
                             uint32_t Matrix, uint32_t *Degrees)
{
  RKG_DISP_REJECT Reason;
  ULONG           Value;
  NTSTATUS        Status;
  uint32_t        Field;

  if (Path == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Path->VidPnSourceId >= SrcCount) {
    Status = STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE;
    RkgDispLogReject(Where, RKG_DISP_REJECT_SOURCE, Path->VidPnSourceId, Path->VidPnTargetId, Path->VidPnSourceId,
                     Status);
    return Status;
  }
  if (Path->VidPnTargetId >= RKG_DISP_TGT_COUNT) {
    Status = STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET;
    RkgDispLogReject(Where, RKG_DISP_REJECT_TARGET, Path->VidPnSourceId, Path->VidPnTargetId, Path->VidPnTargetId,
                     Status);
    return Status;
  }
  if (RkgDispCalcPathAllowed(Path->VidPnSourceId, Path->VidPnTargetId) == 0) {
    Status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    RkgDispLogReject(Where, RKG_DISP_REJECT_PATH_PAIR, Path->VidPnSourceId, Path->VidPnTargetId, 0, Status);
    return Status;
  }

  Field = RkgDispCalcPathFieldCheck((uint32_t)Path->GammaRamp.Type, (uint32_t)Path->ContentTransformation.Scaling,
                                    (uint32_t)Path->ContentTransformation.Rotation,
                                    (uint32_t)Path->VidPnTargetColorBasis, Matrix, Degrees);
  switch (Field) {
    case RKG_DISP_PATH_FIELD_OK:
      return STATUS_SUCCESS;
    case RKG_DISP_PATH_FIELD_GAMMA:
      Reason = RKG_DISP_REJECT_GAMMA;
      Value = (ULONG)Path->GammaRamp.Type;
      Status = STATUS_GRAPHICS_GAMMA_RAMP_NOT_SUPPORTED;
      break;
    case RKG_DISP_PATH_FIELD_SCALING:
      Reason = RKG_DISP_REJECT_SCALING;
      Value = (ULONG)Path->ContentTransformation.Scaling;
      Status = STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
      break;
    case RKG_DISP_PATH_FIELD_ROTATION:
      Reason = RKG_DISP_REJECT_ROTATION;
      Value = (ULONG)Path->ContentTransformation.Rotation;
      Status = STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
      break;
    case RKG_DISP_PATH_FIELD_COLOR:
      // 颜色基准写了本驱动不支持的值：路径的取值做不到，与旋转、缩放同一个码（源号是对的，不回源号错误的码）。
      Reason = RKG_DISP_REJECT_COLOR;
      Value = (ULONG)Path->VidPnTargetColorBasis;
      Status = STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
      break;
    default:                                   // 纯函数将来新增的拒因：单列，写出拒因码
      Reason = RKG_DISP_REJECT_FIELD;
      Value = (ULONG)Field;
      Status = STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
      break;
  }
  RkgDispLogReject(Where, Reason, Path->VidPnSourceId, Path->VidPnTargetId, Value, Status);
  return Status;
}

// ---- IsSupportedVidPn：hDesiredVidPn == 0 视为支持；否则读出路径对交给纯函数判定 ----

// 一条路径上已 pin 的源模式宽高（系统这一刻要求的主表面尺寸）。没 pin 时写 0。
// 只读，不给 DMM 记账：IsSupportedVidPn 的日志靠它回答"系统手里是哪一组模式"。
// Format（可空）回 pin 住的源模式的像素格式原值，没 pin 时写 0：系统打开 HDR 时 pin 的是 8 位还是 10 位源模式，
// 只有这个值能回答。
static VOID
RkgDispPinnedSourceSize (D3DKMDT_HVIDPN hVidPn, CONST DXGK_VIDPN_INTERFACE *pVidPnIface, ULONG SourceId,
                         ULONG *Width, ULONG *Height, ULONG *Format, ULONG *Type)
{
  CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *pSetIface = NULL;
  CONST D3DKMDT_VIDPN_SOURCE_MODE        *pPinned = NULL;
  D3DKMDT_HVIDPNSOURCEMODESET             hSet = 0;
  NTSTATUS                                Status;

  *Width = 0;
  *Height = 0;
  if (Format != NULL) {
    *Format = 0;
  }
  if (Type != NULL) {
    *Type = 0;
  }
  Status = pVidPnIface->pfnAcquireSourceModeSet(hVidPn, SourceId, &hSet, &pSetIface);
  if (!NT_SUCCESS(Status) || pSetIface == NULL) {
    return;
  }
  Status = pSetIface->pfnAcquirePinnedModeInfo(hSet, &pPinned);
  if (NT_SUCCESS(Status) && pPinned != NULL) {
    *Width = pPinned->Format.Graphics.PrimSurfSize.cx;
    *Height = pPinned->Format.Graphics.PrimSurfSize.cy;
    if (Format != NULL) {
      *Format = (ULONG)pPinned->Format.Graphics.PixelFormat;
    }
    if (Type != NULL) {
      *Type = (ULONG)pPinned->Type;
    }
    pSetIface->pfnReleaseModeInfo(hSet, pPinned);
  }
  pVidPnIface->pfnReleaseSourceModeSet(hVidPn, hSet);   // 成败都配对 Release
}

// pin 住的源模式格式在日志里的后缀：10 位的 HDR 源模式（31）写 " fmt 31"，其余（没 pin 的 0 与 8 位格式）写空串，
// 不走 HDR 时各行与没有这个后缀时逐字相同。Buf 至少 16 字节。
static const char *
RkgDispPinnedFormatSuffix (ULONG Format, char *Buf, size_t Size)
{
  Buf[0] = '\0';
  if (Format == RKG_DISP_FMT_A2B10G10R10) {
    (VOID)RtlStringCbPrintfA(Buf, Size, " fmt %lu", Format);
  }
  return Buf;
}

// 目标口的缩放窗口类别（按该口当前的桌面窗口 DeskWin 记录）。目标号越界或记录不是桌面窗口时
// 返回 RKG_DISP_SCALE_WIN_NONE：该类别只接受同尺寸的 Identity，其余取值按参数不全拒绝。只持锁读一个字段。
static uint32_t
RkgDispVidpnScaleWinClass (PRKG_DISP Disp, ULONG Target)
{
  ULONG Win = 0;

  // 桌面窗口的记录按口号存（DeskWin 只有 2 项）：目标 2（DP）不是物理口，没有这个记录。
  if (Disp == NULL || RkgDispCalcTgtIsHdmiPort(Target) == 0u) {
    return RKG_DISP_SCALE_WIN_NONE;
  }
  RkgLockAcquire(&Disp->Lock);
  Win = (ULONG)Disp->Desk.DeskWin[Target];
  RkgLockRelease(&Disp->Lock);
  return RkgDispCalcScaleWinClass(Win);
}

// 路径缩放的窗口类别：第一个口的开关为 0 时它不接管输出，目标 0 的路径只接受同尺寸的 Identity（返回 NONE，
// 非 Identity 或尺寸不等时缩放核对按参数不全拒绝）。其余与 RkgDispVidpnScaleWinClass 相同。
static uint32_t
RkgDispVidpnPathWinClass (PRKG_DISP Disp, ULONG Target)
{
  uint32_t Class = RkgDispVidpnScaleWinClass(Disp, Target);

  if (Disp != NULL && Target == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0) {
    return RKG_DISP_SCALE_WIN_NONE;
  }
  return Class;
}

// 目标模式的有效区（pinned 目标模式的 ActiveSize）。定义在 Commit 那一段，这里先用。
static BOOLEAN RkgDispCommitTargetActiveSize (D3DKMDT_HVIDPN hVidPn, CONST DXGK_VIDPN_INTERFACE *pVidPnIface,
                                              ULONG TargetId, ULONG *Width, ULONG *Height,
                                              RKG_DISP_SIGNAL_KEY *Key, uint32_t *ScanOrdering);
// 钉住的目标模式是不是该目标报告给系统的模式之一；定义在模式时序一节。
static NTSTATUS RkgDispVidpnPinnedTargetMode (PRKG_DISP Disp, ULONG Target, CONST RKG_DISP_SIGNAL_KEY *Key,
                                              uint32_t ScanOrdering, PCSTR Where, RKG_DISP_EDID_MODE *Mode,
                                              ULONG *ModeOk);
// 源模式核对（平面图形、颜色基准、直接访问、像素格式与行距）；定义在 Commit 那一段。
static NTSTATUS RkgDispCommitSourceModeValid (PRKG_DISP Disp, ULONG Source, CONST D3DKMDT_VIDPN_SOURCE_MODE *pMode,
                                              PCSTR Where);

// pin 住的源模式能不能提交：与 Commit 同一处核对（RkgDispCommitSourceModeValid，拒绝时由它写源号、字段、原值与状态码，
// 场合写 "is supported"）。
// 源没 pin 时返回成功（候选拓扑的正常状态）。
static NTSTATUS
RkgDispPinnedSourceValid (PRKG_DISP Disp, D3DKMDT_HVIDPN hVidPn, CONST DXGK_VIDPN_INTERFACE *pVidPnIface, ULONG SourceId)
{
  CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *pSetIface = NULL;
  CONST D3DKMDT_VIDPN_SOURCE_MODE        *pPinned = NULL;
  D3DKMDT_HVIDPNSOURCEMODESET             hSet = 0;
  NTSTATUS                                Status;

  Status = pVidPnIface->pfnAcquireSourceModeSet(hVidPn, SourceId, &hSet, &pSetIface);
  if (!NT_SUCCESS(Status) || pSetIface == NULL) {
    return STATUS_SUCCESS;                     // 取不到源模式集：交给 Commit 判
  }
  Status = pSetIface->pfnAcquirePinnedModeInfo(hSet, &pPinned);
  if (NT_SUCCESS(Status) && pPinned != NULL) {
    Status = RkgDispCommitSourceModeValid(Disp, SourceId, pPinned, "is supported");
    pSetIface->pfnReleaseModeInfo(hSet, pPinned);
  } else {
    Status = STATUS_SUCCESS;
  }
  pVidPnIface->pfnReleaseSourceModeSet(hVidPn, hSet);
  return Status;
}

NTSTATUS APIENTRY
RkgDispIsSupportedVidPn (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_ISSUPPORTEDVIDPN pIsSupportedVidPn)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  const DXGK_VIDPN_INTERFACE *VidPnIface = NULL;
  const DXGK_VIDPNTOPOLOGY_INTERFACE *TopoIface = NULL;
  D3DKMDT_HVIDPNTOPOLOGY hTopo = 0;
  CONST D3DKMDT_VIDPN_PRESENT_PATH *pPath = NULL;
  RKG_DISP_PATH_PAIR Pairs[RKG_DISP_TGT_COUNT];
  ULONG PathTgtW[RKG_DISP_TGT_COUNT] = { 0 };
  ULONG PathTgtH[RKG_DISP_TGT_COUNT] = { 0 };
  ULONG PathSrcW[RKG_DISP_TGT_COUNT] = { 0 };              // 每条路径已 pin 的源宽高
  ULONG PathSrcH[RKG_DISP_TGT_COUNT] = { 0 };
  ULONG PathScale[RKG_DISP_TGT_COUNT] = { 0 };             // 每条路径的缩放原值
  ULONG PathRot[RKG_DISP_TGT_COUNT] = { 0 };               // 每条路径的旋转原值（复制核对用）
  ULONG PathSrcType[RKG_DISP_TGT_COUNT] = { 0 };           // 每条路径已 pin 的源模式类型（0 = 没 pin）
  RKG_DISP_SIGNAL_KEY PathKey[RKG_DISP_TGT_COUNT];         // 每条路径钉住的目标模式的整组时序
  uint32_t PathScan[RKG_DISP_TGT_COUNT] = { 0 };           // 每条路径钉住的目标模式的扫描顺序（D3DDDI_VSSLO_*）
  SIZE_T NumPaths = 0;
  ULONG Count = 0;
  BOOLEAN FieldsOk = TRUE;                                 // 每条路径的字段都合这一处的校验
  char    Rejects[192];                                    // 各拒因的次数（挂在结束行上）
  NTSTATUS Status;

  if (Dev == NULL || pIsSupportedVidPn == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_IS_SUPPORTED_VIDPN);
  pIsSupportedVidPn->IsVidPnSupported = FALSE;
  if (pIsSupportedVidPn->hDesiredVidPn == 0) {
    pIsSupportedVidPn->IsVidPnSupported = TRUE;             // 没有期望 VidPn：按支持报（与旧路径一致）
    GpuLog('I', RKG_DISP_LOG_VIDPN " is supported: no desired vidpn -> supported");
    return STATUS_SUCCESS;
  }
  if (Dev->Disp == NULL || Dev->Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " is supported: display disabled -> not supported");
    return STATUS_SUCCESS;
  }

  Status = RkgDispVidpnGetIface(Dev, pIsSupportedVidPn->hDesiredVidPn, &VidPnIface);
  if (!NT_SUCCESS(Status)) {
    goto Exit;
  }
  Status = VidPnIface->pfnGetTopology(pIsSupportedVidPn->hDesiredVidPn, &hTopo, &TopoIface);
  if (!NT_SUCCESS(Status)) {
    goto Exit;
  }
  Status = TopoIface->pfnGetNumPaths(hTopo, &NumPaths);
  if (!NT_SUCCESS(Status)) {
    goto Exit;
  }
  if (NumPaths == 0) {
    pIsSupportedVidPn->IsVidPnSupported = TRUE;             // 空拓扑（全部输出关）视为支持
    Status = STATUS_SUCCESS;
    goto Exit;
  }
  if (NumPaths > RKG_DISP_TGT_COUNT) {
    Status = STATUS_SUCCESS;                                 // 超过两个目标：不支持，不是调用失败
    RkgDispLogReject("is supported", RKG_DISP_REJECT_PATH_COUNT, 0, 0, (ULONG)NumPaths, Status);
    goto Exit;
  }

  // 逐条取路径对；末尾 AcquireNext 回 NO_MORE_ELEMENTS_IN_DATASET（成功类码，按值判）。
  Status = TopoIface->pfnAcquireFirstPathInfo(hTopo, &pPath);
  while (NT_SUCCESS(Status) && pPath != NULL && Count < RKG_DISP_TGT_COUNT) {
    CONST D3DKMDT_VIDPN_PRESENT_PATH *pNext = NULL;
    NTSTATUS NextStatus;

    // 路径字段（含旋转角度）与 Commit、UpdatePath 同一处校验。不接受的旋转按"不支持"报，
    // 不是调用失败：DMM 会换一条拓扑或角度再问。拒的那条路径、字段与取值由校验函数自己写一次。
    if (FieldsOk && !NT_SUCCESS(RkgDispVidpnPathFieldsValid("is supported", pPath, RkgDispSourceCount(Dev->Disp),
                                                            (Dev->Disp != NULL) ? Dev->Disp->Color.Ctm.Enable : 0u, NULL))) {
      FieldsOk = FALSE;
    }

    // 每条路径一行——旋转原值、已 pin 的源模式宽高与目标有效区。转 90/270 时系统在 is supported
    // 之后直接摘掉路径，这一行与 enum 的路径行是判断它拿的是哪一组模式的唯一依据。
    {
      ULONG    SrcW = 0;
      ULONG    SrcH = 0;
      ULONG    TgtW = 0;
      ULONG    TgtH = 0;
      ULONG    SrcFmt = 0;
      CHAR     FmtText[16];
      uint32_t Deg = 0;

      (void)RkgDispCalcPathRotation((uint32_t)pPath->ContentTransformation.Rotation, &Deg);
      RkgDispPinnedSourceSize(pIsSupportedVidPn->hDesiredVidPn, VidPnIface, pPath->VidPnSourceId, &SrcW, &SrcH,
                              &SrcFmt, &PathSrcType[Count]);
      (void)RkgDispCommitTargetActiveSize(pIsSupportedVidPn->hDesiredVidPn, VidPnIface, pPath->VidPnTargetId, &TgtW,
                                          &TgtH, &PathKey[Count], &PathScan[Count]);
      // pin 的是 10 位的 HDR 源模式时源尺寸后面多写 " fmt 31"：系统打开 HDR 时选了哪个尺寸的 10 位源模式看这一行。
      GpuLog('I', RKG_DISP_LOG_VIDPN " is supported: path %u->%u rot %lu (%lu deg) src %lux%lu%s tgt %lux%lu "
             "scan %s", pPath->VidPnSourceId, pPath->VidPnTargetId, (ULONG)pPath->ContentTransformation.Rotation,
             (ULONG)Deg, SrcW, SrcH, RkgDispPinnedFormatSuffix(SrcFmt, FmtText, sizeof(FmtText)), TgtW, TgtH,
             RkgDispCalcScanOrderName(PathScan[Count]));
      // 隔行下场优先、OTHER 与未初始化没有可写的时序：按不支持拒绝，原因由校验函数写一次（对象、字段、取值）。
      if (TgtW != 0 && TgtH != 0 && FieldsOk &&
          !RkgDispVidpnScanOrderOk("is supported", pPath->VidPnSourceId, pPath->VidPnTargetId, PathScan[Count])) {
        FieldsOk = FALSE;
      }
      PathTgtW[Count] = TgtW;
      PathTgtH[Count] = TgtH;
      PathSrcW[Count] = SrcW;
      PathSrcH[Count] = SrcH;
      PathScale[Count] = (ULONG)pPath->ContentTransformation.Scaling;
      PathRot[Count] = (ULONG)pPath->ContentTransformation.Rotation;
    }

    Pairs[Count].Source = pPath->VidPnSourceId;
    Pairs[Count].Target = pPath->VidPnTargetId;
    Count++;

    NextStatus = TopoIface->pfnAcquireNextPathInfo(hTopo, pPath, &pNext);
    TopoIface->pfnReleasePathInfo(hTopo, pPath);
    pPath = NULL;
    if (NextStatus == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) {
      Status = STATUS_SUCCESS;
      break;
    }
    if (!NT_SUCCESS(NextStatus)) {
      Status = NextStatus;
      break;
    }
    pPath = pNext;
  }
  // 循环按上限停下时系统还给了下一条路径（逐条取到的路径多于 GetNumPaths 报的数）：这条路径也要放掉，再按路径数
  // 不符报不支持。
  if (pPath != NULL) {
    TopoIface->pfnReleasePathInfo(hTopo, pPath);
    pPath = NULL;
    Status = STATUS_SUCCESS;
    RkgDispLogReject("is supported", RKG_DISP_REJECT_PATH_COUNT, 0, 0, (ULONG)NumPaths, Status);
    goto Exit;
  }
  if (!NT_SUCCESS(Status)) {
    goto Exit;
  }
  if (Count != (ULONG)NumPaths) {
    Status = STATUS_SUCCESS;                                 // 枚举数与计数不符：按不支持报（保守）
    RkgDispLogReject("is supported", RKG_DISP_REJECT_PATH_COUNT, 0, 0, (ULONG)NumPaths, Status);
    goto Exit;
  }
  if (FieldsOk && RkgDispCalcTopologyValid(Pairs, Count) == 0) {
    // 拓扑被拒时把路径对写在日志里（同一目标两条路径、超出一条源等）。
    RkgDispLogReject("is supported", RKG_DISP_REJECT_TOPOLOGY, Pairs[0].Source, Pairs[0].Target, Count, Status);
    goto Exit;
  }
  // 目标 2（DP）：报出来并且接上才可能有模式集与路径。断开（或开关没把它报出来）时目标 2 的模式集为空，含它的路径
  // 判不支持；写路径与原因，同一原因只写第一次，之后只计数（挂在结束行的拒因合计上）。
  if (FieldsOk && Count != 0) {
    ULONG    pi;
    uint32_t DpState = RkgDispCalcDpTargetState(Dev->Disp->PortMask, Dev->Disp->Tgt[RKG_DISP_TGT_DP].Connected);

    for (pi = 0; pi < Count && FieldsOk; pi++) {
      if (Pairs[pi].Target == RKG_DISP_TGT_DP && DpState != RKG_DISP_DP_USABLE) {
        if (RkgDispRejectFirst(RKG_DISP_REJECT_DP_TGT_OFF)) {
          GpuLog('W', RKG_DISP_LOG_VIDPN " is supported: path %u->%u rejected: %s (PortMask 0x%lx); status 0x%08x "
                 "(later ones of this reason are only counted)", Pairs[pi].Source, Pairs[pi].Target,
                 RkgDispCalcDpTargetStateName(DpState), Dev->Disp->PortMask,
                 (ULONG)STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED);
        }
        FieldsOk = FALSE;
      }
    }
  }
  // 逐条路径用缩放计划核对源与目标尺寸，两条路径已 pin 的目标有效区不要求相同（复制也一样）。
  // 两个目标同一口径，按 RkgDispCalcPathScale（已 pin 的缩放只按那一种判，Identity 要求尺寸相等；未定时由驱动选）；
  // 窗口类别为 NONE 的路径（第一个口开关为 0 时的目标 0）只接受同尺寸的 Identity。两条路径可以有不同的有效区。
  // 不可行按不支持拒绝，写对象、字段与取值，同一原因只写第一次。
  if (FieldsOk && Count != 0) {
    ULONG pi;

    for (pi = 0; pi < Count; pi++) {
      RKG_DISP_SCALE_PLAN Plan;
      uint32_t            Use = 0u;
      uint32_t            ScaleRet;

      if (PathSrcW[pi] == 0 || PathSrcH[pi] == 0 || PathTgtW[pi] == 0 || PathTgtH[pi] == 0) {
        continue;                                // 还没 pin 源或目标模式：候选拓扑的正常状态
      }
      ScaleRet = RkgDispCalcPathScale(PathScale[pi], RkgDispVidpnPathWinClass(Dev->Disp, Pairs[pi].Target),
                                      PathSrcW[pi], PathSrcH[pi], PathTgtW[pi], PathTgtH[pi], &Plan, &Use);
      if (ScaleRet != RKG_DISP_PATH_SCALE_OK) {
        if (RkgDispRejectFirst(RKG_DISP_REJECT_SCALE_FIT)) {
          GpuLog('W', RKG_DISP_LOG_VIDPN
                 " is supported: path %u->%u scaling %lu source %lux%lu target %lux%lu rejected: %s%s%s%s "
                 "(status 0x%08x; later ones of this reason are only counted)",
                 Pairs[pi].Source, Pairs[pi].Target, PathScale[pi], PathSrcW[pi], PathSrcH[pi], PathTgtW[pi],
                 PathTgtH[pi], RkgDispCalcPathScaleName(ScaleRet),
                 (ScaleRet == RKG_DISP_PATH_SCALE_PLAN) ? " (" : "",
                 (ScaleRet == RKG_DISP_PATH_SCALE_PLAN) ? RkgDispCalcScaleName(Plan.Result) : "",
                 (ScaleRet == RKG_DISP_PATH_SCALE_PLAN) ? ")" : "",
                 (ULONG)STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED);
        }
        FieldsOk = FALSE;
        break;
      }
    }
  }
  // 复制的两条路径都已 pin 内容旋转时两者必须相同。两个目标共用一块主表面，旋转由
  // 系统合成进主表面，两条转的角度不同时同一块缓冲装不下两个方向。一个源可以接两个目标（含目标 2 的复制），
  // 因此逐对同源的路径核对。对象、字段与取值写在日志里，同一原因只写第一次，之后计数。
  if (FieldsOk && Count >= 2) {
    ULONG pi;
    ULONG pj;

    for (pi = 0; pi < Count && FieldsOk; pi++) {
      for (pj = pi + 1; pj < Count; pj++) {
        if (Pairs[pi].Source != Pairs[pj].Source ||
            RkgDispCalcCloneRotCheck((uint32_t)PathRot[pi], (uint32_t)PathRot[pj]) != 0) {
          continue;
        }
        if (RkgDispRejectFirst(RKG_DISP_REJECT_CLONE_ROT)) {
          GpuLog('W', RKG_DISP_LOG_VIDPN
                 " is supported: clone paths %u->%u rotation %lu and %u->%u rotation %lu differ "
                 "(status 0x%08x; later ones of this reason are only counted)",
                 Pairs[pi].Source, Pairs[pi].Target, PathRot[pi], Pairs[pj].Source, Pairs[pj].Target, PathRot[pj],
                 (ULONG)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
        }
        FieldsOk = FALSE;
        break;
      }
    }
  }
  // 目标 2 进入复制：VP0 按同一模式扫描复制源的缓冲，不共用另一个口（VP2 或 VP1）的时序。因此同一源的两条
  // 路径里有一条接目标 2 时，两条已 pin 的目标模式必须是同一组时序；不同按不支持拒绝，写出两条路径与各自的
  // 模式（宽高与有理数刷新率）。同一原因只写第一次，之后计数。
  if (FieldsOk && Count >= 2) {
    uint32_t pi = 0;
    uint32_t pj = 0;

    if (RkgDispCalcCloneDpModeSame(Pairs, PathKey, Count, &pi, &pj) == 0) {
      if (RkgDispRejectFirst(RKG_DISP_REJECT_CLONE_DP_MODE)) {
        GpuLog('W', RKG_DISP_LOG_VIDPN
               " is supported: clone paths %u->%u target mode %lux%lu %lu/%lu and %u->%u target mode %lux%lu %lu/%lu "
               "differ (status 0x%08x; later ones of this reason are only counted)",
               Pairs[pi].Source, Pairs[pi].Target, PathKey[pi].Width, PathKey[pi].Height, PathKey[pi].VSyncNum,
               PathKey[pi].VSyncDen, Pairs[pj].Source, Pairs[pj].Target, PathKey[pj].Width, PathKey[pj].Height,
               PathKey[pj].VSyncNum, PathKey[pj].VSyncDen, (ULONG)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
      }
      FieldsOk = FALSE;
    }
  }
  // 已 pin 的模式要是提交做得到的那一组（参考：IsSupportedVidPn 判断 VidPN 能否在不改已 pin 模式的前提下扩成驱动支持的
  // 功能 VidPN [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:36]）：
  // 目标模式在该目标报告给系统的模式表里（模式表已按显示器的链路上限与锁相环参数过滤，在表里就是链路与锁相环都做得到）；
  // 源模式与 Commit 同一处核对（像素格式在当前开关下收不收、行距装不装得下一行）。提交阶段才会发现的这几类失败因此
  // 在这里先判不支持，不进提交失败的恢复。
  if (FieldsOk && Count != 0) {
    ULONG pi;

    for (pi = 0; pi < Count && FieldsOk; pi++) {
      ULONG             ModeOk = 0;
      RKG_DISP_EDID_MODE TgtMode;
      uint32_t          PairResult;

      RtlZeroMemory(&TgtMode, sizeof(TgtMode));
      if (PathTgtW[pi] != 0 && PathTgtH[pi] != 0 && Pairs[pi].Target < RKG_DISP_TGT_COUNT &&
          !NT_SUCCESS(RkgDispVidpnPinnedTargetMode(Dev->Disp, Pairs[pi].Target, &PathKey[pi], PathScan[pi],
                                                   "is supported", &TgtMode, &ModeOk))) {
        FieldsOk = FALSE;
      }
      if (FieldsOk && PathSrcW[pi] != 0 && PathSrcH[pi] != 0 &&
          !NT_SUCCESS(RkgDispPinnedSourceValid(Dev->Disp, pIsSupportedVidPn->hDesiredVidPn, VidPnIface,
                                               Pairs[pi].Source))) {
        FieldsOk = FALSE;
      }
      if (!FieldsOk) {
        break;
      }
      PairResult = RkgDispVidpnS3dPairResult(Pairs[pi].Target, PathSrcType[pi], PathSrcW[pi], PathSrcH[pi],
                                             PathTgtW[pi], PathTgtH[pi], ModeOk,
                                             (ModeOk != 0) ? &TgtMode : NULL);
      if (PairResult != RKG_DISP_S3D_PAIR_OK) {
        RkgDispVidpnS3dPairReject("is supported", Pairs[pi].Source, Pairs[pi].Target, PathSrcType[pi], PathSrcW[pi],
                                  PathSrcH[pi], PathTgtW[pi], PathTgtH[pi], (ModeOk != 0) ? &TgtMode : NULL,
                                  PairResult);
        FieldsOk = FALSE;
      }
    }
  }
  // 立体源只接一个目标：帧封装的两个视图由这个目标的时序输出，复制拓扑没有第二个可输出的目标。同源路径数
  // 大于一时按不支持拒绝，写出对象、字段与取值，同一原因只写第一次。
  if (FieldsOk && Count >= 2) {
    ULONG pi;
    ULONG pj;

    for (pi = 0; pi < Count && FieldsOk; pi++) {
      if (PathSrcType[pi] != (ULONG)D3DKMDT_RMT_GRAPHICS_STEREO) {
        continue;
      }
      for (pj = pi + 1; pj < Count; pj++) {
        if (Pairs[pj].Source != Pairs[pi].Source) {
          continue;
        }
        if (RkgDispRejectFirst(RKG_DISP_REJECT_S3D_CLONE)) {
          GpuLog('W', RKG_DISP_LOG_VIDPN " is supported: stereo source %lu has clone paths %u->%u and %u->%u "
                 "(field Type = %lu, stereo sources are limited to one target; status 0x%08x, later ones counted)",
                 Pairs[pi].Source, Pairs[pi].Source, Pairs[pi].Target, Pairs[pj].Source, Pairs[pj].Target,
                 PathSrcType[pi], (ULONG)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
        }
        FieldsOk = FALSE;
        break;
      }
    }
  }
  pIsSupportedVidPn->IsVidPnSupported = FieldsOk;

Exit:
  // 判不支持时把各拒因的次数挂在结束行上。原因本身只在第一次出现时写一行。
  if (pIsSupportedVidPn->IsVidPnSupported != FALSE) {
    GpuLog('I', RKG_DISP_LOG_VIDPN " is supported: %Iu path(s) -> supported 1 (status 0x%08x)", NumPaths,
           (ULONG)Status);
  } else {
    RkgDispRejectTotals(Rejects, sizeof(Rejects));
    GpuLog('W', RKG_DISP_LOG_VIDPN " is supported: %Iu path(s) -> supported 0 (status 0x%08x, rejects:%s)", NumPaths,
           (ULONG)Status, (Rejects[0] != '\0') ? Rejects : " none");
  }
  return Status;
}

// ---- RecommendFunctionalVidPn：扩展桌面 ----
// 实现在文件末尾：入口与两个辅助函数要用模式表函数，放在末尾。
// 这样前面各段的定义位置保持不变。

// ---- SetVidPnSourceVisibility：按源开关硬件平面 ----

// 首个主表面地址在 Commit 之后才由 SetVidPnSourceAddress 送来，首次激活源 1 时 Commit 无法获得
// 地址、不能绑图层。源 1 变可见时补一次绑定。实现在 Commit 的硬件动作一节（同一个文件的后半）。
VOID RkgDispPort1Bind (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ PCSTR Where);

// 一个源的可见性写到它接着的每个口（记录已由调用方改好，光标已按新记录写过）。
// 读一个窗口此刻生效寄存器的使能位并集（1 = 有一笔使能位为 1）。PASSIVE，只读。
static uint32_t
RkgDispVisReadWinOn (_In_ PRKG_DISP Disp, _In_ ULONG Window)
{
  RKG_DISP_WIN_WRITE En[2];
  uint32_t           N;
  uint32_t           I;

  N = RkgDispCalcPort0LayerEnWrite((uint32_t)Window, 0u, En, 2u);
  for (I = 0u; I < N && I < 2u; I++) {
    if ((RkgDispVop2ReadReg(Disp, En[I].Off) & En[I].Mask) != 0u) {
      return 1u;
    }
  }
  return 0u;
}

typedef struct _RKG_DISP_VIS_DP_CTX {
  PRKG_DISP          Disp;
  ULONG              Source;
  uint32_t           MstOff;
  uint32_t           NeedMst;
  RKG_DISP_WIN_WRITE W[2];
  uint32_t           N;
} RKG_DISP_VIS_DP_CTX;

static BOOLEAN
RkgDispVisDpSync (_In_ PVOID Ctx)
{
  RKG_DISP_VIS_DP_CTX *C = (RKG_DISP_VIS_DP_CTX *)Ctx;
  BOOLEAN              GateIn;

  // 这一段与翻页同一类：只写 CLUSTER0 的使能与 VP0 的提交位，必须进目标 2 翻页门。拆除段先清 DpAppliedValid、关门
  // 并排干；门内这里再核一次输入源、有效位与复位，因此可见性写不会跨过拆窗/待机/接口位收尾，也不会落进换模式
  // 之后由别的源提供画面的目标 2。门关着时记录已经更新，硬件正按拆除或复位处理，这次不写按已处理返回。
  GateIn = RkgDispDpFlipGateEnter(C->Disp);
  if (!GateIn || C->Disp->Tgt[RKG_DISP_TGT_DP].Feed != C->Source || C->Disp->DpTgt.DpAppliedValid == 0 ||
      InterlockedCompareExchange(&C->Disp->Reset.ResetHold, 0, 0) != 0) {
    if (GateIn != FALSE) {
      RkgDispDpFlipGateLeave(C->Disp);
    }
    return TRUE;
  }
  if (C->NeedMst != 0u && RkgDispVop2ReadReg(C->Disp, C->MstOff) == 0u) {
    RkgDispDpFlipGateLeave(C->Disp);
    return TRUE;                             // 换模式已在门关闭期间拆掉旧表：没有扫描地址可开窗
  }
  KeMemoryBarrier();
  RkgDispVop2WriteTable(C->Disp, C->W, C->N);
  RkgDispVop2WriteReg(C->Disp, RKG_DISP_VOP2_CFG_DONE, RKG_DISP_CFG_DONE_VP0);
  RkgDispDpFlipGateLeave(C->Disp);
  return TRUE;
}

// 目标 2（DP，CLUSTER0 / VP0）跟随本源的可见性开关：置不可见时清使能位，VP0 在出帧时等提交位自清再返回；置可见时仅在
// CLUSTER0 已写过扫描地址后重开使能位（尚未写过窗口表时留给第一笔翻页整表写入）。
// 整卡复位关窗标记置着（复位之后还没有翻页写 CLUSTER0 的新地址）时置可见不写使能位：CLUSTER0 的地址寄存器里是复位前的
// 主表面（系统已撤下它的映射），只写使能位就是在旧地址上开窗；可见状态已记在 SrcHidden，由随后的第一笔翻页按它开窗
// （RkgDispCalcDeskEnPlan 的可见性打开一支）。PASSIVE。
static VOID
RkgDispVisDpApply (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ BOOLEAN Visible)
{
  RKG_DISP_VIS_DP_CTX  C;
  RKG_DISP_LAYER_WIN   Lw;
  RKG_DISP_DESKEN_PLAN EnPlan;
  LARGE_INTEGER        Interval;
  ULONG64              Start;
  ULONG64              Now;
  ULONG64              Qpc;
  uint32_t             VpStandby;
  uint32_t             WinOn;
  uint32_t             CfgPending;
  uint32_t             TdrWas;

  if (Disp == NULL || Disp->Vop2 == NULL || Disp->Tgt[RKG_DISP_TGT_DP].Feed != Source || Disp->DpTgt.DpAppliedValid == 0) {
    return;
  }
  if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &Lw) == 0u) {
    return;
  }
  if (Visible) {
    TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_TGT_DP, RKG_DISP_DESKEN_VIS_OPEN, &EnPlan);
    if (TdrWas != RKG_DISP_TDRDESK_NONE && EnPlan.En == RKG_DISP_DESKEN_HOLD) {
      GpuLog((InterlockedIncrement(&RkgDispTdrHeldDp) == 1) ? 'I' : 'D',
             RKG_DISP_LOG_VIDPN " visibility: source %lu target 2 window %lu (cluster0): desktop window stays closed until "
             "the first flip after the reset writes a new address (TdrDeskHold %lu)", Source,
             (ULONG)RKG_DISP_WIN_CLUSTER0, (ULONG)TdrWas);
      return;
    }
    InterlockedExchange(&RkgDispTdrHeldDp, 0);
    if (RkgDispVop2ReadReg(Disp, Lw.Offset + RKG_DISP_MPO_CL_YRGB_MST_OFF) == 0u) {
      return;
    }
    C.Disp = Disp;
    C.Source = Source;
    C.MstOff = Lw.Offset + RKG_DISP_MPO_CL_YRGB_MST_OFF;
    C.NeedMst = 1u;
    C.N = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 1u, C.W, 2u);
    if (C.N == 0u) {
      return;
    }
    if (Disp->Owner != NULL && Disp->Owner->IrqConnected && RkgDxgkSynchronize(Disp->Owner, RkgDispVisDpSync, &C)) {
      return;
    }
    (VOID)RkgDispVisDpSync(&C);
    return;
  }
  VpStandby = ((RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0)) & RKG_DISP_VOP2_VP_STANDBY) != 0u)
                  ? 1u
                  : 0u;
  WinOn = RkgDispVisReadWinOn(Disp, RKG_DISP_WIN_CLUSTER0);
  CfgPending = ((RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE) & RKG_DISP_VOP2_CFG_DONE_VP0_BIT) != 0u) ? 1u : 0u;
  switch (RkgDispCalcVisCloseAction(1u, VpStandby, WinOn, CfgPending)) {
    case RKG_DISP_VIS_CLOSE_NOWAIT:
    case RKG_DISP_VIS_CLOSE_WAIT:
      C.Disp = Disp;
      C.Source = Source;
      C.MstOff = Lw.Offset + RKG_DISP_MPO_CL_YRGB_MST_OFF;
      C.NeedMst = 0u;
      C.N = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 0u, C.W, 2u);
      if (C.N == 0u) {
        return;
      }
      if (!(Disp->Owner != NULL && Disp->Owner->IrqConnected &&
            RkgDxgkSynchronize(Disp->Owner, RkgDispVisDpSync, &C))) {
        (VOID)RkgDispVisDpSync(&C);
      }
      if (VpStandby == 0u) {
        Interval.QuadPart = -(LONGLONG)(5u * 10000u);
        Start = KeQueryInterruptTimePrecise(&Qpc);
        while ((RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE) & RKG_DISP_VOP2_CFG_DONE_VP0_BIT) != 0u) {
          Now = KeQueryInterruptTimePrecise(&Qpc);
          if (Now - Start >= 100ull * 10000ull) {
            break;
          }
          KeDelayExecutionThread(KernelMode, FALSE, &Interval);
        }
      }
      break;
    default:
      break;
  }
}

// FALSE：本源的叠加窗口全部关掉（RkgDispMpoSourceClose），每个在出帧的口清桌面窗口使能位并等 CFG_DONE 自清再返回
// （避免返回后系统立即 UNMAP 光圈主表面，AFBC 解码器在当前帧内读哑页拼出越界地址触发页错误）。
// TRUE：仅把桌面窗口的使能位写 1（RkgDispDeskOpen）。以下情形不写端口 0 使能位：第一个口未接管；第一个口处于
// 显示器关闭状态（PortPowerOff[0] 非 0：VP2 已待机且无像素时钟，写入不会自清，可见性由唤醒路径按 SrcHidden 应用）或
// 停在关输出态（Port0LeftOff 非 0：VP2 已待机且无像素时钟，等下一次提交重新点亮）；第一个口 VP2 处于待机
// （Port0VpStandby 非 0）。关可见性时第二个口没有点亮或已断电，同样不写（写入不会自清）；
// 第一个口的待写描述尚未由翻页写成（此时打开会按旧几何扫描新缓冲）。第二个口尚未绑定时补绑并打开窗口。
// 整卡复位关窗标记置着（复位之后还没有翻页写本口的新地址）时也不写使能位：窗口地址寄存器里是复位前的主表面，WDK 不保证
// 复位之后再调本 DDI，窗口由复位之后的第一笔翻页按可见状态打开（RkgDispCalcDeskEnPlan 的可见性打开一支）。
// PASSIVE，不持锁进入。
static VOID
RkgDispVisibilityApply (PRKG_DISP Disp, ULONG Source, BOOLEAN Visible)
{
  ULONG    Port;
  PCSTR    Why;
  PCSTR    Did;
  uint32_t VpStandby;
  uint32_t WinOn;
  uint32_t CfgPending;
  uint32_t Act;
  BOOLEAN  Opened;
  RKG_DISP_DESKEN_PLAN EnPlan;

  if (!Visible) {
    RkgDispMpoSourceClose(Disp, Source);
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if (Disp->Tgt[Port].Feed != Source || (Disp->PortMask & RKG_DISP_PORT_BIT(Port)) == 0) {
      continue;
    }
    Why = NULL;
    Opened = FALSE;
    if (Port == RKG_DISP_PORT0 && RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa) == 0) {
      Did = "not touched: port 0 was not taken over";
    } else if (Port == RKG_DISP_PORT0 && Disp->Mon.PortPowerOff[RKG_DISP_PORT0] != 0) {
      Did = "not touched: port 0 is powered off (visibility is applied on wake-up)";
    } else if (Port == RKG_DISP_PORT0 && InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0) != 0) {
      Did = "not touched: port 0 output is off (Port0LeftOff 1)";
    } else if (Port == RKG_DISP_PORT0 && InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0) != 0) {
      Did = "not touched: port 0 vp2 is in standby";
    } else if (!Visible && Port == RKG_DISP_PORT1 &&
               (!RkgDispVpLit(Disp, RKG_DISP_PORT1) || Disp->Mon.PortPowerOff[RKG_DISP_PORT1] != 0)) {
      Did = "not touched: port 1 is not lit or is powered off";
    } else if (!Visible) {
      VpStandby = ((RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[Port].Vp)) &
                    RKG_DISP_VOP2_VP_STANDBY) != 0u)
                      ? 1u
                      : 0u;
      WinOn = RkgDispVisReadWinOn(Disp, Disp->Desk.DeskWin[Port]);
      CfgPending = ((RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE) & RKG_DISP_VOP2_CFG_DONE_BIT(Port)) != 0u)
                       ? 1u
                       : 0u;
      Act = RkgDispCalcVisCloseAction(1u, VpStandby, WinOn, CfgPending);
      if (Act == RKG_DISP_VIS_CLOSE_WAIT) {
        Did = RkgDispDeskClose(Disp, Port, TRUE, NULL, NULL, &Why) ? "desktop window closed"
                                                                   : "desktop window NOT closed";
      } else if (Act == RKG_DISP_VIS_CLOSE_NOWAIT) {
        Did = RkgDispDeskClose(Disp, Port, FALSE, NULL, NULL, &Why) ? "desktop window close written (vp in standby)"
                                                                    : "desktop window NOT closed";
      } else {
        InterlockedIncrement(&Disp->Desk.DeskL0Seq[Port]);
        Disp->Desk.DeskL0[Port].Valid = 0u;
        InterlockedIncrement(&Disp->Desk.DeskL0Seq[Port]);
        Did = "desktop window already closed";
      }
    } else if (Port == RKG_DISP_PORT0 && Disp->FirstPortModeset != 0 &&
               InterlockedCompareExchange(&Disp->Port0.Port0WantDone, 0, 0) == 0) {
      Did = "desktop window stays closed until the next flip writes the window description";
    } else if (Port == RKG_DISP_PORT1 && Disp->Port1.Port1LayerBound == 0) {
      RkgDispPort1Bind(Disp, Source, "visibility");
      Did = "port 1 bind (the bind opens the desktop window)";
      Opened = (BOOLEAN)(Disp->Port1.Port1LayerBound != 0);
    } else if (RkgDispDeskEnTake(Disp, Port, RKG_DISP_DESKEN_VIS_OPEN, &EnPlan) == RKG_DISP_TDRDESK_NONE ||
               EnPlan.En != RKG_DISP_DESKEN_HOLD) {
      Opened = RkgDispDeskOpen(Disp, Port, &Why);
      Did = Opened ? "desktop window opened" : "desktop window NOT opened";
    } else {
      // 整卡复位之后还没有翻页写新地址：窗口地址寄存器里是复位前的主表面（系统已撤下它的映射），只写使能位就是在旧地址
      // 上开窗。可见状态已记下（SrcHidden），由随后的第一笔翻页按它开窗（RkgDispCalcDeskEnPlan）。
      Did = "desktop window stays closed until the first flip after the reset writes a new address";
    }
    GpuLog((Why == NULL) ? 'I' : 'W', RKG_DISP_LOG_VIDPN " visibility: source %lu port %lu window %lu: %s%s%s", Source,
           Port, Disp->Desk.DeskWin[Port], Did, (Why != NULL) ? ": " : "", (Why != NULL) ? Why : "");
    if (Opened) {
      RkgDispFaultTestTry(Disp, (uint32_t)Port);
    }
  }
  RkgDispVisDpApply(Disp, Source, Visible);
}

// 设备启动与回到 D0 时按 WDK 把全部源置为不可见：口仍然出时序，全部硬件平面关着、只出背景色（黑），系统渲染出第一帧
// 之后调 SetVidPnSourceVisibility(TRUE) 打开 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/
// plug-and-play--pnp--start-and-stop-cases.md:61]。分两步：Record 在 Disp->Lock 内改记录并按新记录重写光标窗口（恢复
// 重放写窗口表之前调，重放按隐藏写使能位），Apply 不持 Disp->Lock、按记录关每个源接着的口的叠加窗口与桌面窗口（与
// 可见性 DDI 置 FALSE 同一个函数）。没有源接着的口（启动时还没有提交）不动，第一次提交之后的翻页按隐藏写表。PASSIVE。
// Apply 在 VisLock 里逐源重读记录，只关仍隐藏着的源：回 D0 推迟的点亮在工作项里调它，系统可能已经对某个源调过
// SetVidPnSourceVisibility(TRUE)，那个源的平面归可见性 DDI 管，再关会让它一直黑。设备启动与电源 IRP 里没有并发的
// 可见性 DDI，全部源都隐藏着，行为与不重读相同。
VOID
RkgDispSourcesHideRecord (_Inout_ PRKG_DISP Disp)
{
  ULONG SrcCount = RkgDispSourceCount(Disp);
  ULONG i;

  for (i = 0; i < SrcCount; i++) {
    InterlockedExchange(&Disp->SrcHidden[i], 1);
    RkgDispCursorSourceRefresh(Disp, i);
  }
}

VOID
RkgDispSourcesHideApply (_Inout_ PRKG_DISP Disp, _In_ PCSTR Where)
{
  ULONG SrcCount = RkgDispSourceCount(Disp);
  ULONG i;

  RkgLockAcquire(&Disp->VisLock);
  GpuLog('I', RKG_DISP_LOG_VIDPN " visibility (%s): every source set to not visible by the driver (target mask source 0 "
         "0x%lx, source 1 0x%lx); the os sets them visible after the first frame", Where, Disp->Src[0].TargetMask,
         Disp->Src[1].TargetMask);
  for (i = 0; i < SrcCount; i++) {
    if (InterlockedCompareExchange(&Disp->SrcHidden[i], 0, 0) == 0) {
      GpuLog('I', RKG_DISP_LOG_VIDPN " visibility (%s): source %lu was already set visible by the os: its planes are left "
             "to SetVidPnSourceVisibility", Where, i);
      continue;
    }
    RkgDispVisibilityApply(Disp, i, FALSE);
  }
  RkgLockRelease(&Disp->VisLock);
}

NTSTATUS APIENTRY
RkgDispSetVidPnSourceVisibility (IN_CONST_HANDLE hAdapter,
                                 IN_CONST_PDXGKARG_SETVIDPNSOURCEVISIBILITY pSetVidPnSourceVisibility)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP   Disp;
  ULONG       SrcCount;
  uint32_t    First = 0u;
  uint32_t    Count = 0u;
  ULONG       i;
  ULONG       Prev = 0;                                        // 这次之前的记录值（日志用）
  BOOLEAN     Visible;

  if (Dev == NULL || pSetVidPnSourceVisibility == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_SETVIDPNSOURCEVISIBILITY);
  Disp = Dev->Disp;
  Visible = (pSetVidPnSourceVisibility->Visible != FALSE) ? TRUE : FALSE;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " visibility: source %u -> %u, display disabled (recorded nothing)",
           pSetVidPnSourceVisibility->VidPnSourceId, (ULONG)Visible);
    return STATUS_SUCCESS;
  }

  SrcCount = RkgDispSourceCount(Disp);
  if (RkgDispCalcSourceRange(Disp->PortMask, RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa),
                             (uint32_t)pSetVidPnSourceVisibility->VidPnSourceId, &First, &Count) == 0u) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " visibility: source %u out of range (0..%u or ID_ALL), ignored",
           pSetVidPnSourceVisibility->VidPnSourceId, (SrcCount != 0u) ? (UINT)(SrcCount - 1u) : 0u);
    return STATUS_SUCCESS;                                   // 旧路径同样只记 'W'，不让 DDI 失败
  }

  // 记录与平面开关：Visible = FALSE 时这个源的全部硬件平面（桌面窗口、叠加窗口、光标）关掉；TRUE 时只开桌面窗口，
  // 叠加窗口与光标保持关着，等下一次多平面翻页与指针调用 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/
  // display/multiplane-overlay-vidpn-presentation.md:20]。关着期间口仍然出时序与背景色（黑），翻页照写窗口表与地址、
  // 使能位写 0（RkgDispCalcWinTableHide），所以重新可见时只写使能位。先改记录再写寄存器：之后进来的翻页按新记录写表。
  // 记录与关开平面整段持 VisLock，与 RkgDispSourcesHideApply（回 D0 推迟的点亮在工作项里调）串行。
  RkgLockAcquire(&Disp->VisLock);
  RkgLockAcquire(&Disp->Lock);
  if (Count != 0u) {
    Prev = (InterlockedCompareExchange(&Disp->SrcHidden[First], 0, 0) == 0) ? 1u : 0u;
  }
  for (i = First; i < First + Count; i++) {
    InterlockedExchange(&Disp->SrcHidden[i], Visible ? 0 : 1);
    RkgDispCursorSourceRefresh(Disp, i);
  }
  RkgLockRelease(&Disp->Lock);
  // 这一行要能回答"谁把源关了"。系统侧关可见性的路径不止一条（改拓扑失败后的
  // DmmDisableAllFailurePathsOnAdapter 与正常交接都会走到同一个 DDI），驱动看不到调用者，能记的是
  // 调用时的线程、进程、IRQL 与上一次的值：dwm 自己的交接与本进程以外的调用从这里就能分开。
  GpuLog('I', RKG_DISP_LOG_VIDPN
         " visibility: source %u -> visible %u (was %lu, thread %p pid %p irql %lu)", pSetVidPnSourceVisibility->VidPnSourceId,
         (ULONG)Visible, Prev, PsGetCurrentThreadId(), PsGetCurrentProcessId(), (ULONG)KeGetCurrentIrql());
  for (i = First; i < First + Count; i++) {
    RkgDispVisibilityApply(Disp, i, Visible);
  }
  RkgLockRelease(&Disp->VisLock);
  return STATUS_SUCCESS;
}

// ---- UpdateActiveVidPnPresentPath：同一套路径校验，接受四种旋转 ----

NTSTATUS APIENTRY
RkgDispUpdateActiveVidPnPresentPath (IN_CONST_HANDLE hAdapter,
                                     IN_CONST_PDXGKARG_UPDATEACTIVEVIDPNPRESENTPATH_CONST pUpdateActiveVidPnPresentPath)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  CONST D3DKMDT_VIDPN_PRESENT_PATH *pPath;
  ULONG       SrcCount;
  uint32_t    Degrees = 0;
  NTSTATUS Status;

  if (Dev == NULL || pUpdateActiveVidPnPresentPath == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_UPDATEACTIVEVIDPNPRESENTPATH);
  pPath = &pUpdateActiveVidPnPresentPath->VidPnPresentPathInfo;
  SrcCount = (Dev->Disp != NULL && Dev->Disp->GpuDisplay != 0) ? RkgDispSourceCount(Dev->Disp) : RKG_DISP_SRC_COUNT;
  Status = RkgDispVidpnPathFieldsValid("update path", pPath, SrcCount,
                                       (Dev->Disp != NULL) ? Dev->Disp->Color.Ctm.Enable : 0u, &Degrees);
  if (NT_SUCCESS(Status) && Dev->Disp != NULL && Dev->Disp->GpuDisplay != 0 &&
      !RkgDispTargetValid(Dev->Disp, (ULONG)pPath->VidPnTargetId)) {
    Status = STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET;
    RkgDispLogReject("update path", RKG_DISP_REJECT_TARGET, pPath->VidPnSourceId, pPath->VidPnTargetId,
                     pPath->VidPnTargetId, Status);
  }
  if (NT_SUCCESS(Status)) {
    // 只记账：旋转由系统合成时完成，扫描地址与 VOP2 一个寄存器都不动。
    GpuLog('I', RKG_DISP_LOG_VIDPN " update path: %u->%u valid (rotation %lu degrees)", pPath->VidPnSourceId,
           pPath->VidPnTargetId, (ULONG)Degrees);
  } else {
    GpuLog('W', RKG_DISP_LOG_VIDPN " update path: %u->%u invalid (rotation %lu, status 0x%08x)", pPath->VidPnSourceId,
           pPath->VidPnTargetId, (ULONG)pPath->ContentTransformation.Rotation, (ULONG)Status);
  }
  return Status;
}

// ---- QueryVidPnHWCapability：全 0（无硬件旋转 / 缩放 / 克隆 / 指针），回 SUCCESS ----

NTSTATUS APIENTRY
RkgDispQueryVidPnHWCapability (IN_CONST_HANDLE hAdapter,
                               INOUT_PDXGKARG_QUERYVIDPNHWCAPABILITY pVidPnHWCaps)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

  if (Dev == NULL || pVidPnHWCaps == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_QUERYVIDPNHWCAPABILITY);
  RtlZeroMemory(&pVidPnHWCaps->VidPnHWCaps, sizeof(pVidPnHWCaps->VidPnHWCaps));
  GpuLog('I', RKG_DISP_LOG_VIDPN " hw capability: path %u->%u all zero (no driver-side rotation, scaling, "
         "cloning or pointer)", pVidPnHWCaps->SourceId, pVidPnHWCaps->TargetId);
  return STATUS_SUCCESS;
}

// ---- EnumVidPnCofuncModality：逐路径补源/目标模式集，并更新路径变换支持 ----
// 改两源两目标：模式表取 Tgt[]（第一个口先只有接管时的模式）。PASSIVE；
// 只建 DMM 的模式集，不分配内存、不写硬件。

// ---- 两个口模式表的日志与开关 -------------------------------------------------------------------------------------
// 链路上限的来源（Info.LinkWhy）在首次日志里写成英文短词，上板据此判"上限是多少、按哪块算出来的"。
static const char *
RkgDispVidpnLinkWhyName (RKG_DISP_EDID_LINK_WHY Why)
{
  switch (Why) {
    case RKG_DISP_EDID_LINK_WHY_NO_CAP:
      return "no cap block";
    case RKG_DISP_EDID_LINK_WHY_VSDB:
      return "hdmi vsdb";
    case RKG_DISP_EDID_LINK_WHY_FORUM:
      return "hdmi forum block";
    case RKG_DISP_EDID_LINK_WHY_FORUM_NO_SCDC:
      return "forum block, no scdc";
    default:
      return "unknown";
  }
}

// 开关 SetTimings 的取值：非 0 时目标模式集报 4:2:0 的位、把只支持 4:2:0 的模式收进模式表。
// 取 DriverEntry 定下的那个值（RkgDispSetTimingsAtLoad），不读注册表：显示 DDI 表挂不挂 DxgkDdiSetTimingsFromVidPn
// 用的是同一个值，注册表在加载之后改了，模式表与挂接也不会不一致。调用点是枚举、推荐、提交、类型 19 的应答
// 与 0xE03 的 wire 块；Disp 只表示调用方有显示上下文，取值与它无关。
_Use_decl_annotations_
ULONG
RkgDispVidpnSetTimings (PRKG_DISP Disp)
{
  UNREFERENCED_PARAMETER(Disp);
  return RkgDispSetTimingsAtLoad();
}

// 目标模式的线路格式位：RkgDispCalcWireFormat 的结果先按开关 DeepColor 截位（为 0 时 RGB、4:4:4 与 4:2:0 只留 8 位，
// 4:2:2 一组原样，RkgDispCalcWireDeepColorCap），再按锁相环表去掉没有参数的位深。某一编码某一位深的 PHY 码率
// （RkgDispCalcWirePhyRateKhz，字符率 × 10）在锁相环表里算不出参数时不报这一档：报了系统就可能选它，提交时才点不亮。
// 目标模式集、建表日志与类型 19 的应答（qai.c）都经这里。纯计算，任意 IRQL。
uint32_t
RkgDispVidpnWireFormat (uint32_t DeepColor, uint32_t WireFormat, uint32_t Port, CONST RKG_DISP_EDID_INFO *Info,
                        uint32_t PixelKhz, uint32_t Vic, uint32_t SetTimings)
{
  static const uint32_t Shift[4] = { RKG_DISP_WIRE_SHIFT_RGB, RKG_DISP_WIRE_SHIFT_Y444, RKG_DISP_WIRE_SHIFT_Y422,
                                     RKG_DISP_WIRE_SHIFT_Y420 };
  static const uint32_t Enc[4] = { RKG_DISP_WIRE_RGB, RKG_DISP_WIRE_YUV444, RKG_DISP_WIRE_YUV422, RKG_DISP_WIRE_YUV420 };
  static const uint32_t Depth[3][2] = { { RKG_DISP_WIRE_BITS_08, 8u }, { RKG_DISP_WIRE_BITS_10, 10u },
                                        { RKG_DISP_WIRE_BITS_12, 12u } };
  uint32_t              Wire = RkgDispCalcWireDeepColorCap(
      DeepColor, RkgDispCalcWireFormat(DeepColor, WireFormat, Port, Info, PixelKhz, Vic, SetTimings));
  uint32_t              g;
  uint32_t              d;

  for (g = 0u; g < 4u; g++) {
    for (d = 0u; d < 3u; d++) {
      RKG_DISP_PHY_ROPLL Cfg;
      uint32_t           Bit = Depth[d][0] << Shift[g];
      uint32_t           Rate;

      if ((Wire & Bit) == 0u) {
        continue;
      }
      Rate = RkgDispCalcWirePhyRateKhz(PixelKhz, Depth[d][1], Enc[g]);
      if (Rate == 0u || !RkgDispHdptxRopllFromBitRate(Rate, &Cfg)) {
        Wire &= ~Bit;
      }
    }
  }
  return Wire;
}

// ---- 两个口的模式表（EDID ∩ 有锁相环参数，同一条规则） -----------------------------------------------------------------
// 目标 t 报的模式 = 写 EDID 缓存时解析好的模式列表 Tgt[t].EdidModes（上限由 RkgDispEdidLimitsFor 一处构造：时钟上限
// min(回退开关 HdmiMaxPixelKhz, 源端 600 MHz) 再与这台显示器的链路上限取小，有效宽高上限 4096×2304）里锁相环有参数的
// 那些。结果存两处：Port1Modes / Port0Modes 保留完整时序，换模式时按它编程；Tgt[t].Mode 是 VidPn 与刷新率换算要的宽高、
// 行距（RkgDispCalcPrimaryPitch）与格式。解析结果与能力在锁内拷出，锁相环过滤在锁外做。每次调用都重建，模式表自动跟着
// EDID 缓存变。两个口只差两处：
//   1. 目标 1 取不到可用模式时回落 1080p60（VIC 16），第二个口仍有一个可用模式（RkgDispCalcPort1Modes 的 Fallback）。
//   2. 目标 0 只在开关 FirstPortModeset 非 0 时建表；固件点的模式在表里时排第一（系统的首选，第一次提交只记录、不重配）；
//      取不到可用模式时表为空、不回落，目标 0 退回接管时的固件时序（RkgDispCalcPort0Table）。目标 0 的 EDID 缓存空着时
//      先经 RkgDispPort0EdidReadOnce 补读一次（与子设备 0 的描述符查询共用 Port0EdidTried）。
// 每次重建写一行 `target <t> mode list: …`，内容（条数、可用条数、第一条、链路上限、首条是否固件模式或是否回落）与上一次
// 相同时降为 D；表变了（含第一次，换了显示器）时是 I，并紧跟去重后每条模式报告给系统的时序各一行。PASSIVE，调用方不持锁。
static ULONG
RkgDispPortModeTable (PRKG_DISP Disp, ULONG Port)
{
  RKG_DISP_EDID_MODE  Parsed[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Logged[RKG_DISP_EDID_MAX_MODES];   // 去重后报告给系统的表，锁外写日志用
  RKG_DISP_EDID_MODE  Fw;
  RKG_DISP_EDID_MODE  Fallback;
  RKG_DISP_EDID_MODE *Modes;
  RKG_DISP_EDID_INFO  Info;
  uint32_t            PllOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t            Count = 0;
  uint32_t            Usable = 0;
  uint32_t            N;
  uint32_t            RepN;
  uint32_t            i;
  uint32_t            FwOk = 0;
  uint32_t            FwFirst = 0;              // 目标 0：第一条是固件模式
  uint32_t            Fell = 0;                 // 目标 1：回落到了 1080p60
  ULONG               SetTimings;
  ULONG               FirstH = 0, FirstV = 0, FirstClk = 0;
  uint64_t            Sig;
  BOOLEAN             Changed;

  if (Disp == NULL || RkgDispCalcTgtIsHdmiPort(Port) == 0u ||
      (Port == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0)) {
    return 0;                                  // 开关为 0：目标 0 只报接管模式；目标 2（DP）的模式表不在这里
  }
  SetTimings = RkgDispVidpnSetTimings(Disp);
  if (Port == RKG_DISP_PORT0) {
    (VOID)RkgDispPort0EdidReadOnce(Disp, "target 0 mode list");
  }
  // EdidInfoValid = 0（没有 EDID，或校验、解析没过）时模式列表为空、能力全 0。
  RtlZeroMemory(&Info, sizeof(Info));
  RkgLockAcquire(&Disp->Lock);
  if (Disp->Tgt[Port].EdidInfoValid != 0) {
    Info = Disp->Tgt[Port].EdidInfo;
    Count = (Disp->Tgt[Port].EdidModeCount <= RKG_DISP_EDID_MAX_MODES) ? Disp->Tgt[Port].EdidModeCount
                                                                         : RKG_DISP_EDID_MAX_MODES;
    RtlCopyMemory(Parsed, Disp->Tgt[Port].EdidModes, Count * sizeof(Parsed[0]));
  }
  RkgLockRelease(&Disp->Lock);
  for (i = 0; i < Count; i++) {
    RKG_DISP_PHY_ROPLL Cfg;

    PllOk[i] = RkgDispHdptxRopllFromPixelClock(Parsed[i].ClockKhz, &Cfg);
    if (PllOk[i] != 0 && Parsed[i].HDisplay != 0 && Parsed[i].VDisplay != 0) {
      Usable++;
    }
  }
  if (Port == RKG_DISP_PORT1 && !RkgDispEdidModeFromVic(16u, &Fallback)) {
    RtlZeroMemory(&Fallback, sizeof(Fallback));       // 表里没有 VIC 16 是编译期错误；防御成"没有回退"
  }

  RkgLockAcquire(&Disp->Lock);
  if (Port == RKG_DISP_PORT0) {
    // 固件模式取快照时钟与 Start 读回的 VP2 时序（与 RkgDispCalcPort0KeepFw 同一份），在表里时排第一。
    FwOk = RkgDispCalcPort0FwMode((uint32_t)Disp->Port0.Port0SnapClockKhz, (uint32_t)Disp->Post.Timing.Valid,
                                  (uint32_t)Disp->Post.Timing.HTotalHsEnd, (uint32_t)Disp->Post.Timing.HactStEnd,
                                  (uint32_t)Disp->Post.Timing.VTotalVsEnd, (uint32_t)Disp->Post.Timing.VactStEnd,
                                  (uint32_t)Disp->Post.Timing.DspCtrl, &Fw);
    Modes = Disp->Port0.Port0Modes;
    N = RkgDispCalcPort0Table(Parsed, PllOk, Count, (FwOk != 0u) ? &Fw : NULL, Modes, RKG_DISP_EDID_MAX_MODES);
    FwFirst = (N != 0 && FwOk != 0u && RkgDispCalcModeSame(&Modes[0], &Fw) != 0u) ? 1u : 0u;
    Disp->Port0.Port0ModeCount = N;
  } else {
    Modes = Disp->Port1.Port1Modes;
    N = RkgDispCalcPort1Modes(Parsed, PllOk, Count, &Fallback, Modes, RKG_DISP_EDID_MAX_MODES);
    Fell = (Usable == 0 && N != 0) ? 1u : 0u;
    Disp->Port1.Port1ModeCount = N;
  }
  for (i = 0; i < N && i < RKG_DISP_MODE_MAX; i++) {
    Disp->Tgt[Port].Mode[i].Width = Modes[i].HDisplay;
    Disp->Tgt[Port].Mode[i].Height = Modes[i].VDisplay;
    // 行距报系统给主表面分配的那个值（宽 × 4 按 256 字节取整），不报宽 × 4：两者不等时提交模式与分配记录对不上，
    // 每帧翻页按"行距不同"降级不写，图层也按错的行距扫。
    Disp->Tgt[Port].Mode[i].Pitch = RkgDispCalcPrimaryPitch((uint32_t)Modes[i].HDisplay);
    Disp->Tgt[Port].Mode[i].Format = RKG_DISP_FMT_A8R8G8B8;
    Disp->Tgt[Port].Mode[i].Rotation = (ULONG)D3DDDI_ROTATION_IDENTITY;
    Disp->Tgt[Port].Mode[i].Reserved = 0;
  }
  Disp->Tgt[Port].ModeCount = N;
  if (N != 0) {
    FirstH = Modes[0].HDisplay;
    FirstV = Modes[0].VDisplay;
    FirstClk = Modes[0].ClockKhz;
  }
  // 报告给系统的是去重后的表（与 RkgDispTargetModeTable 同一个纯函数），日志按它写，锁外使用。
  RepN = RkgDispCalcPort1ReportModes(Modes, N, Logged, RKG_DISP_EDID_MAX_MODES);
  // 系统开机后几秒内会枚举几十次，内容一字不差；只有表真的变了（换显示器、EDID 读到、固件模式变了）才写成 I。
  Sig = RkgDispCalcPort0TableSig(N, Usable, FirstH, FirstV, FirstClk, (uint32_t)Info.LinkMaxKhz, FwFirst | (Fell << 1));
  Changed = (BOOLEAN)(Disp->LightUp.PortTableLogged[Port] == 0 || Disp->LightUp.PortTableSig[Port] != Sig);
  Disp->LightUp.PortTableSig[Port] = Sig;
  Disp->LightUp.PortTableLogged[Port] = 1;
  RkgLockRelease(&Disp->Lock);

  GpuLog((Changed != FALSE) ? 'I' : 'D', RKG_DISP_LOG_VIDPN " target %lu mode list: %u mode(s) from edid (%u pll-usable), "
         "reported %u after dedup, first %lux%lu clk %lu khz (%s), link max %u khz (%s)", Port, N, Usable, RepN, FirstH,
         FirstV, FirstClk,
         (Port == RKG_DISP_PORT0) ? ((FwFirst != 0u) ? "the firmware mode, the first commit keeps it"
                                                     : "not the firmware mode")
                                  : ((Fell != 0u) ? "no usable edid mode, 1080p60 fallback" : "the edid order"),
         (ULONG)Info.LinkMaxKhz, RkgDispVidpnLinkWhyName(Info.LinkWhy));
  if (Changed != FALSE) {
    // 去重后每条模式报告给系统的时序各一行（与目标模式集同一个纯函数），带这一条的各编码位深位，上板据此核对。
    for (i = 0; i < RepN && i < RKG_DISP_EDID_MAX_MODES; i++) {
      RKG_DISP_REPORT_SIGNAL R;
      uint32_t               Ok = RkgDispCalcReportSignal(&Logged[i], &R);
      uint32_t               Wire = RkgDispVidpnWireFormat(Disp->DeepColor, Disp->Output.WireFormat, Port, &Info,
                                                           (uint32_t)Logged[i].ClockKhz, (uint32_t)Logged[i].Vic,
                                                           (uint32_t)SetTimings);

      GpuLog('I', RKG_DISP_LOG_VIDPN " target %lu mode %lu: %lux%lu reported as total %lux%lu, %lu/%lu hz, hsync %lu "
             "hz, pixel %lu hz (vic %lu, %s), wire rgb 0x%02lx yuv444 0x%02lx yuv422 0x%02lx yuv420 0x%02lx%s", Port,
             (ULONG)i, (ULONG)Logged[i].HDisplay, (ULONG)Logged[i].VDisplay, (ULONG)R.HTotal, (ULONG)R.VTotal,
             (ULONG)R.VSyncNum, (ULONG)R.VSyncDen, (ULONG)R.HSyncHz, (ULONG)R.PixelRateHz,
             (ULONG)Logged[i].Vic, RkgDispCalcScanOrderName(R.ScanLineOrdering),
             (ULONG)((Wire >> RKG_DISP_WIRE_SHIFT_RGB) & RKG_DISP_WIRE_GROUP_MASK),
             (ULONG)((Wire >> RKG_DISP_WIRE_SHIFT_Y444) & RKG_DISP_WIRE_GROUP_MASK),
             (ULONG)((Wire >> RKG_DISP_WIRE_SHIFT_Y422) & RKG_DISP_WIRE_GROUP_MASK),
             (ULONG)((Wire >> RKG_DISP_WIRE_SHIFT_Y420) & RKG_DISP_WIRE_GROUP_MASK),
             (Ok != 0u) ? "" : ": unusable timing, the readback or cea timing is reported instead");
    }
  }
  return N;
}

// ---- 目标 2（DP）的模式表 ------------------------------------------------------------------------------------------
// 与两个 HDMI 口同一套解析、排序与去重，过滤换成 DP 一侧的判据（RkgDispCalcDpModeOk）：链路带宽、DP 的时序限制
// 与像素时钟可得性。可用通道数与最高速率取 DP 控制器算好的 RKG_DP.MaxLanes / MaxRate（连接器 DpLanes 与 DPCD
// MAX_LANE_COUNT 的较小值、HBR3 与 DPCD MAX_LINK_RATE 的较小值）。不回落 1080p60：一条都不剩时表为空，目标 2
// 报不出模式（接上处置据此不报告连接）。
// 完整时序写给调用方 Out（报告给系统前的去重与提交认模式都用它）；几何另写进 Tgt[2].Mode 与 ModeCount，与两个
// HDMI 目标同一个约定。每次重建写一行 `target 2 mode list: …`，字段与两个 HDMI 目标的同类行相同，另加通道数与
// 速率；内容与上一次相同时降为 D。表变了时另按原因写丢掉的条数（同一原因一行，日志不按每次重建重复写）。
// 隔行不在目标 2 上提供（DP 输出通路的隔行没有实现与验证）：解析结果里的隔行项在进 DP 判据之前去掉，丢掉几条
// 另写一行 I，只写第一次。
// 锁：Tgt[2] 的 EDID 缓存与 RKG_DP 的上限在 Disp->Lock 里拷出，写 Tgt[2] 的模式表也在锁里；过滤与日志在锁外。
// PASSIVE，调用方不持锁。
static ULONG
RkgDispDpModeTable (PRKG_DISP Disp, RKG_DISP_EDID_MODE *Out, ULONG Max)
{
  RKG_DISP_EDID_MODE  Parsed[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Logged[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_INFO  Info;
  RKG_DISP_DP_WIRE_IN DpWire;
  uint32_t            Reasons[RKG_DISP_DPMODE_COUNT];
  uint32_t            Lanes = 0;
  uint32_t            RateKhz = 0;
  uint32_t            Count = 0;
  uint32_t            DpCount;
  uint32_t            Ilace = 0;
  uint32_t            N;
  uint32_t            RepN;
  uint32_t            i;
  uint32_t            FirstH = 0, FirstV = 0, FirstClk = 0;
  uint64_t            Sig;
  BOOLEAN             Changed;

  if (Disp == NULL || Out == NULL || Max == 0) {
    return 0;
  }
  RtlZeroMemory(&Info, sizeof(Info));
  RtlZeroMemory(&DpWire, sizeof(DpWire));
  RtlZeroMemory(Reasons, sizeof(Reasons));
  RkgLockAcquire(&Disp->Lock);
  if (Disp->Tgt[RKG_DISP_TGT_DP].EdidInfoValid != 0) {
    Info = Disp->Tgt[RKG_DISP_TGT_DP].EdidInfo;
    Count = (Disp->Tgt[RKG_DISP_TGT_DP].EdidModeCount <= RKG_DISP_EDID_MAX_MODES)
              ? (uint32_t)Disp->Tgt[RKG_DISP_TGT_DP].EdidModeCount
              : (uint32_t)RKG_DISP_EDID_MAX_MODES;
    RtlCopyMemory(Parsed, Disp->Tgt[RKG_DISP_TGT_DP].EdidModes, Count * sizeof(Parsed[0]));
  }
  // RKG_DP 的三个上限由接上处置在 RkgDpDetect 之后写；这里只读一份快照，不与 DP 控制器自己的锁相争。
  // 线路格式位要用的通道数、速率与对端的 VSC 色度扩展能力与 EDID 能力在同一把锁里取一次。
  Lanes = (uint32_t)Disp->DpTgt.Dp.MaxLanes;
  RateKhz = (uint32_t)Disp->DpTgt.Dp.MaxRate;
  DpWire.Lanes      = Lanes;
  DpWire.MaxRateKhz = RateKhz;
  DpWire.VscOk      = (uint32_t)Disp->DpTgt.Dp.VscOk;
  DpWire.DeepColor  = Disp->DeepColor;
  DpWire.WireFormat = Disp->Output.WireFormat;
  DpWire.SetTimings = (uint32_t)RkgDispVidpnSetTimings(Disp);
  DpWire.Info       = (Disp->Tgt[RKG_DISP_TGT_DP].EdidInfoValid != 0) ? &Info : NULL;
  RkgLockRelease(&Disp->Lock);

  // 隔行不在 DP 目标上提供：按解析结果的顺序去掉隔行项（原地压缩，其余顺序不变），丢掉几条单独计数。
  // 不靠 DP 判据挡这一条：判据的原因码也会挡（RkgDispCalcDpTimingFromMode 转交隔行位），这里先去掉是为了
  // 日志能汇总成一条 I 行，而不是混进按原因去重的 D 行。
  DpCount = 0;
  for (i = 0; i < Count; i++) {
    if (Parsed[i].Interlaced != 0) {
      Ilace++;
      continue;
    }
    Parsed[DpCount] = Parsed[i];
    DpCount++;
  }

  N = RkgDispCalcDpModesEx(Parsed, DpCount, &DpWire, Out, (uint32_t)Max, Reasons);
  if (N > Max) {
    N = (uint32_t)Max;                          // 报告给系统的表最多 Max 项；EDID 上限只有 32，实际不会截断
  }

  RkgLockAcquire(&Disp->Lock);
  for (i = 0; i < N && i < RKG_DISP_MODE_MAX; i++) {
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[i].Width = Out[i].HDisplay;
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[i].Height = Out[i].VDisplay;
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[i].Pitch = RkgDispCalcPrimaryPitch((uint32_t)Out[i].HDisplay);
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[i].Format = RKG_DISP_FMT_A8R8G8B8;
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[i].Rotation = (ULONG)D3DDDI_ROTATION_IDENTITY;
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[i].Reserved = 0;
  }
  Disp->Tgt[RKG_DISP_TGT_DP].ModeCount = (N < RKG_DISP_MODE_MAX) ? N : (uint32_t)RKG_DISP_MODE_MAX;
  if (N != 0) {
    FirstH = Out[0].HDisplay;
    FirstV = Out[0].VDisplay;
    FirstClk = Out[0].ClockKhz;
  }
  RepN = RkgDispCalcPort1ReportModes(Out, N, Logged, RKG_DISP_EDID_MAX_MODES);
  Sig = RkgDispCalcDpTableSig(N, Count, FirstH, FirstV, FirstClk, Lanes, RateKhz);
  Changed = (BOOLEAN)(Disp->LightUp.PortTableLogged[RKG_DISP_TGT_DP] == 0 || Disp->LightUp.PortTableSig[RKG_DISP_TGT_DP] != Sig);
  Disp->LightUp.PortTableSig[RKG_DISP_TGT_DP] = Sig;
  Disp->LightUp.PortTableLogged[RKG_DISP_TGT_DP] = 1;
  RkgLockRelease(&Disp->Lock);

  GpuLog((Changed != FALSE) ? 'I' : 'D', RKG_DISP_LOG_VIDPN " target %u mode list: %u mode(s) from edid (%u dp-usable), "
         "reported %u after dedup, first %lux%lu clk %lu khz (%s), link max %u khz (%s), %u lane(s) at %u khz",
         RKG_DISP_TGT_DP, Count, N, RepN, (ULONG)FirstH, (ULONG)FirstV, (ULONG)FirstClk,
         (N != 0) ? "the edid order" : "no usable edid mode, the target stays without modes",
         (ULONG)Info.LinkMaxKhz, RkgDispVidpnLinkWhyName(Info.LinkWhy), Lanes, RateKhz);
  if (Changed != FALSE && DpCount > N) {
    for (i = 1; i < RKG_DISP_DPMODE_COUNT; i++) {
      if (Reasons[i] != 0) {
        GpuLog('D', RKG_DISP_LOG_VIDPN " target 2 mode list: %u mode(s) dropped: %s", Reasons[i],
               RkgDispCalcDpModeWhyName(i));
      }
    }
  }
  if (Changed != FALSE) {
    // 去重后每条模式报告给系统的线路格式位各一行，与两个 HDMI 目标的同一行同格式（DP 的位按 RkgDispCalcDpWireFormat
    // 算，不再借 HDMI 的规则）。上板据此核对目标 2 每条模式报了哪些编码与位深。
    for (i = 0; i < RepN && i < RKG_DISP_EDID_MAX_MODES; i++) {
      RKG_DISP_REPORT_SIGNAL R;
      RKG_DISP_DP_WIRE_IN    Wire = DpWire;
      uint32_t               Ok;
      uint32_t               Bits;

      Ok            = RkgDispCalcReportSignal(&Logged[i], &R);
      Wire.PixelKhz = (uint32_t)Logged[i].ClockKhz;
      Wire.Vic      = (uint32_t)Logged[i].Vic;
      Bits          = RkgDispCalcDpWireFormat(&Wire);
      GpuLog('I', RKG_DISP_LOG_VIDPN " target %u mode %lu: %lux%lu reported as total %lux%lu, %lu/%lu hz, hsync %lu "
             "hz, pixel %lu hz (vic %lu, %s), wire rgb 0x%02lx yuv444 0x%02lx yuv422 0x%02lx yuv420 0x%02lx%s",
             RKG_DISP_TGT_DP, (ULONG)i, (ULONG)Logged[i].HDisplay, (ULONG)Logged[i].VDisplay, (ULONG)R.HTotal,
             (ULONG)R.VTotal, (ULONG)R.VSyncNum, (ULONG)R.VSyncDen, (ULONG)R.HSyncHz, (ULONG)R.PixelRateHz,
             (ULONG)Logged[i].Vic, RkgDispCalcScanOrderName(R.ScanLineOrdering),
             (ULONG)((Bits >> RKG_DISP_WIRE_SHIFT_RGB) & RKG_DISP_WIRE_GROUP_MASK),
             (ULONG)((Bits >> RKG_DISP_WIRE_SHIFT_Y444) & RKG_DISP_WIRE_GROUP_MASK),
             (ULONG)((Bits >> RKG_DISP_WIRE_SHIFT_Y422) & RKG_DISP_WIRE_GROUP_MASK),
             (ULONG)((Bits >> RKG_DISP_WIRE_SHIFT_Y420) & RKG_DISP_WIRE_GROUP_MASK),
             (Ok != 0u) ? "" : ": unusable timing, the readback or cea timing is reported instead");
    }
  }
  if (Ilace != 0 && InterlockedIncrement(&mgDispDpIlaceSeen) == 1) {
    GpuLog('I', RKG_DISP_LOG_VIDPN " target 2 mode list: %u mode(s) dropped: interlaced modes are not offered on the "
           "dp target", Ilace);
  }
  return N;
}

// 取一个目标的模式表，过滤交给 RkgDispCalcModeTable。Tgt[] 会被 HPD 线程写（EDID 与模式表），
// 读时持 Disp->Lock。返回可用项数，最多写 Max 项。Signal 非 NULL 时顺带给出这条路径要报的完整时序
// （目标 0 用 VP2 的固件时序；目标 1 没有读回时序，Specified 为 0，由调用方按模式配一组）。
// 有 EDID 模式表的目标逐条报告自己的时序与刷新率：目标 1 的 Port1Modes，以及开关为 1 且表非空时目标 0 的 Port0Modes。
// EdidOut / EdidMax / EdidCount 非空时，这里把那张表按（宽高、有理数刷新率 VSyncNum/VSyncDen、隔行位）去重后写进 EdidOut，
// 并按它填 Out 的几何，
// *EdidCount 返回与 Out 对齐的条数；调用方据此对每条模式用 RkgDispCalcReportSignal 报告时序。当同一宽高有几种刷新率时，
// 只按宽高找模式的 RkgDispModeSignal 分不出它们，因此每个目标都经这份对齐的列表报告。
// 三个目标的表来源不同：目标 1 与目标 0 由 RkgDispPortModeTable 按锁相环参数建，目标 2（DP）由 RkgDispDpModeTable
// 按链路带宽、DP 时序与 V0PLL 建；报告给系统前的去重与几何处理三个目标走同一条路。
// 开关为 0、目标 0 的表为空（退回接管模式）、目标 2 的表为空或 EdidOut 为空时 *EdidCount 置 0，Out 从
// Tgt[Target].Mode 取几何、时序走 Signal。
static ULONG
RkgDispTargetModeTable (PRKG_DISP Disp, ULONG Target, RKG_DISP_MODE_DESC *Out, ULONG Max, RKG_DISP_SIGNAL *Signal,
                        RKG_DISP_EDID_MODE *EdidOut, ULONG EdidMax, ULONG *EdidCount)
{
  RKG_DISP_MODE_DESC        Raw[RKG_DISP_MODE_MAX];
  RKG_DISP_MODE_DESC        Take;
  RKG_DISP_EDID_MODE        Dedup[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE        DpModes[RKG_DISP_EDID_MAX_MODES];   // 目标 2 过滤后的完整时序（RkgDispDpModeTable 写）
  CONST RKG_DISP_EDID_MODE *EdidSrc = NULL;      // 要按去重列表报告的那张 EDID 模式表；NULL = 走 Tgt[Target].Mode
  ULONG                     EdidSrcCount = 0;
  ULONG                     DpCount = 0;
  ULONG                     Count = 0;
  ULONG                     Got;
  ULONG                     DedupCount = 0;
  ULONG                     i;

  if (Out == NULL || Max == 0 || Target >= RKG_DISP_TGT_COUNT) {
    if (EdidCount != NULL) {
      *EdidCount = 0;
    }
    return 0;
  }
  // 目标 2（DP）：报出来并且接上才有模式集（按链路带宽与 DP 时序过滤，接在 DP 一侧的模块里建）。断开时返回空集，
  // 系统对这个目标没有可 pin 的模式；按原因各写一行说明，同一原因只写第一次。接上之后按 Tgt[2] 的模式表走与 HDMI
  // 目标相同的路径（表由 DP 一侧填，本函数不区分来自哪里）。
  if (Target == RKG_DISP_TGT_DP) {
    uint32_t DpState = RkgDispCalcDpTargetState(Disp->PortMask, Disp->Tgt[RKG_DISP_TGT_DP].Connected);

    if (DpState != RKG_DISP_DP_USABLE) {
      if (EdidCount != NULL) {
        *EdidCount = 0;
      }
      if ((InterlockedOr(&mgDispDpTgtWhySeen, (LONG)(1u << DpState)) & (LONG)(1u << DpState)) == 0) {
        GpuLog('I', RKG_DISP_LOG_VIDPN " target %u mode list is empty: %s (Tgt[%u].Connected %lu, PortMask 0x%lx; later "
               "ones of this reason are not logged)", RKG_DISP_TGT_DP, RkgDispCalcDpTargetStateName(DpState),
               RKG_DISP_TGT_DP, Disp->Tgt[RKG_DISP_TGT_DP].Connected, Disp->PortMask);
      }
      return 0;
    }
  }
  // 目标 2 的表按 DP 的判据重建（链路带宽、DP 时序与 V0PLL），两个 HDMI 口照旧按锁相环参数重建。
  if (Target == RKG_DISP_TGT_DP) {
    DpCount = RkgDispDpModeTable(Disp, DpModes, RKG_DISP_EDID_MAX_MODES);
  } else {
    (VOID)RkgDispPortModeTable(Disp, Target);   // 按 Tgt[Target].Edid 重建；目标 0 在开关为 0 时保持接管模式
  }
  RkgLockAcquire(&Disp->Lock);
  if (Target == RKG_DISP_TGT_DP) {
    if (EdidOut != NULL && EdidMax != 0 && DpCount != 0) {
      EdidSrc = DpModes;
      EdidSrcCount = DpCount;
    }
  } else if (EdidOut != NULL && EdidMax != 0) {
    if (Target == RKG_DISP_PORT1) {
      EdidSrc = Disp->Port1.Port1Modes;
      EdidSrcCount = Disp->Port1.Port1ModeCount;
    } else if (Disp->FirstPortModeset != 0 && Disp->Port0.Port0ModeCount != 0) {
      EdidSrc = Disp->Port0.Port0Modes;
      EdidSrcCount = Disp->Port0.Port0ModeCount;
    }
  }
  if (EdidSrc != NULL) {
    // 按（宽高、有理数刷新率）去重，几何与 EDID 模式一一对齐填给调用方。
    DedupCount = RkgDispCalcPort1ReportModes(EdidSrc, EdidSrcCount, Dedup, RKG_DISP_EDID_MAX_MODES);
    for (i = 0; i < DedupCount && i < EdidMax && Count < RKG_DISP_MODE_MAX; i++) {
      Raw[Count].Width = Dedup[i].HDisplay;
      Raw[Count].Height = Dedup[i].VDisplay;
      Raw[Count].Pitch = RkgDispCalcPrimaryPitch((uint32_t)Dedup[i].HDisplay);   // 与主表面的分配行距一致
      Raw[Count].Format = RKG_DISP_FMT_A8R8G8B8;
      EdidOut[Count] = Dedup[i];
      Count++;
    }
    DedupCount = Count;                         // 与写进 Out / EdidOut 的项数对齐
  } else {
    for (i = 0; i < Disp->Tgt[Target].ModeCount && Count < RKG_DISP_MODE_MAX; i++) {
      Raw[Count].Width = Disp->Tgt[Target].Mode[i].Width;
      Raw[Count].Height = Disp->Tgt[Target].Mode[i].Height;
      Raw[Count].Pitch = Disp->Tgt[Target].Mode[i].Pitch;
      Raw[Count].Format = Disp->Tgt[Target].Mode[i].Format;
      Count++;
    }
  }
  Take.Width = Disp->Post.AcquireInfo.Width;
  Take.Height = Disp->Post.AcquireInfo.Height;
  // 接管模式报给系统的是系统给主表面分配的行距，不是固件帧缓冲自己的行距（AcquireInfo.Pitch）：报出的行距要与
  // 之后送来的主表面一致。回执的行距为 0（回执不可用）时照旧报 0，由下面的可用性核对退到 VP2 时序或 GOP 交接模式。
  Take.Pitch = (Disp->Post.AcquireInfo.Pitch != 0) ? RkgDispCalcPrimaryPitch((uint32_t)Disp->Post.AcquireInfo.Width) : 0u;
  Take.Format = (ULONG)Disp->Post.AcquireInfo.ColorFormat;
  RkgLockRelease(&Disp->Lock);

  RkgDispGetSignal(Disp, Target, 0, 0, Signal);
  RkgDispLogSignal(Target, Signal);

  Got = RkgDispCalcModeTable(Raw, Count, Out, Max);
  if (EdidCount != NULL) {
    // EDID 列表与 Out 前 Got 项对齐（去重项的几何恒有效，Got == DedupCount）；没有 EDID 模式表时为 0，走 Signal。
    *EdidCount = (EdidSrc != NULL && Got <= DedupCount) ? Got : 0;
  }

  // 第一个口先只有接管时的模式：接管之前 Tgt[0] 为空，改取接管回执，回执也没有时按固件
  // 设在 VP2 上的时序造一条（读不到时序时退回 GOP/CEA 的 1920x1080）。
  if (Got == 0 && Target == RKG_DISP_PORT0) {
    if (RkgDispCalcModeValid(&Take) != 0) {
      Got = RkgDispCalcModeTable(&Take, 1, Out, Max);
    } else {
      if (Signal != NULL && Signal->Specified != 0 && Signal->HActive != 0 && Signal->VActive != 0) {
        Take.Width = Signal->HActive;
        Take.Height = Signal->VActive;
        Take.Pitch = RkgDispCalcPrimaryPitch(Signal->HActive);
        Take.Format = RKG_DISP_FMT_A8R8G8B8;
        Got = RkgDispCalcModeTable(&Take, 1, Out, Max);
        GpuLog('W', RKG_DISP_LOG_VIDPN " target 0 has no takeover mode yet: using the VP2 timing %lux%lu",
               Take.Width, Take.Height);
      } else {
        RkgDispCalcModeFallback(&Take);
        Got = RkgDispCalcModeTable(&Take, 1, Out, Max);
        GpuLog('W', RKG_DISP_LOG_VIDPN " target 0 has no takeover mode yet: using the GOP fallback 1920x1080");
      }
    }
  }
  return Got;
}

// 一条路径的 HDR 源模式判定输入：两个开关、目标的链路能力位与这个口的桌面窗口。
typedef struct _RKG_DISP_HDR_SRC_CTX {
  uint32_t HdrCaps;      // 开关 HdrCaps 的有效值
  uint32_t SetTimings;   // 驱动加载时定下的 SetTimings
  uint32_t LinkCaps;     // RkgDispCalcMonitorLinkCaps 的结果；目标 0 归固件或没有 EDID 时为 0
  uint32_t DeskWindow;   // 这个口当前的桌面窗口（DeskWin[口]）
} RKG_DISP_HDR_SRC_CTX;

// 一次建源模式集里 HDR 源模式的统计（日志用）。
typedef struct _RKG_DISP_HDR_SRC_STAT {
  ULONG    Format;       // 加进去的 HDR 源模式格式（31）；一条都没加时为 0
  ULONG    Added;        // 加进去的条数
  ULONG    MaxW;         // 加进去的那些里面积最大的一条的宽高
  ULONG    MaxH;
  ULONG    Excluded;     // 路径走 HDR 而因硬件条件没加的条数（原因 WINDOW 或 SIZE）
  ULONG    ExclW;        // 其中第一条的宽高与原因（RKG_DISP_HDR_SRC_*）
  ULONG    ExclH;
  uint32_t ExclWhy;
} RKG_DISP_HDR_SRC_STAT;

// 一次建源模式集里的帧封装立体输入。Modes 与交给 RkgDispAddSourceModes 的 Modes 按同一序号对齐；
// 目标已 pin 时 PinnedValid 为 1，PinnedFp3d/PinnedInterlaced 是与 pin 的整组时序精确对上的那一条目标的属性。
typedef struct _RKG_DISP_S3D_SRC_CTX {
  CONST RKG_DISP_EDID_MODE *Modes;
  ULONG                     Count;
  ULONG                     PinnedValid;
  ULONG                     PinnedW;
  ULONG                     PinnedH;
  ULONG                     PinnedFp3d;
  ULONG                     PinnedInterlaced;
  ULONG                     Added;
} RKG_DISP_S3D_SRC_CTX;

// 立体源模式取证行的去重表：每个元素是一组（源、目标、目标是否已 pin、pin 的宽高与 Fp3d、是否加了立体源模式）
// 编成的非 0 键。系统列模式时对同一路径反复调 EnumVidPnCofuncModality，同一组合只写第一次；表满后不再写新组合，
// 只在溢出计数 mgS3dSrcSeenOverflow 里计次（表外的组合每次出现都计一次），第一次溢出写一行 D。
#define RKG_DISP_S3D_SRC_SEEN_MAX 16u
static volatile LONG64 mgS3dSrcSeen[RKG_DISP_S3D_SRC_SEEN_MAX];
static volatile LONG   mgS3dSrcSeenOverflow;

// 键第一次出现时返回 TRUE 并记下；已记过或表已满返回 FALSE。
static BOOLEAN
RkgDispVidpnS3dSrcFirst (LONG64 Key)
{
  ULONG i;

  for (i = 0; i < RKG_DISP_S3D_SRC_SEEN_MAX; i++) {
    LONG64 Old = InterlockedCompareExchange64(&mgS3dSrcSeen[i], Key, 0);

    if (Old == 0) {
      return TRUE;                               // 空位：本次写入
    }
    if (Old == Key) {
      return FALSE;
    }
  }
  if (InterlockedIncrement(&mgS3dSrcSeenOverflow) == 1) {
    GpuLog('D', RKG_DISP_LOG_VIDPN " enum: the stereo source mode log table is full (%lu combinations): later "
           "combinations are not written, only counted", (ULONG)RKG_DISP_S3D_SRC_SEEN_MAX);
  }
  return FALSE;
}

// 立体目标上每次建源模式集后写一行 D：源、目标、目标是否已 pin、pin 的目标模式（宽高、Fp3d、隔行）与本次加进
// 去的立体源模式条数。条数为 0 时写出原因。系统按源模式集生成显示模式表，只有 Type 为 GRAPHICS_STEREO 的源模式
// 在表里带 Stereo 位；这一行用来区分"驱动没报"与"系统没列"。Clone 为 1 表示这个源同时接两个目标：立体源只接
// 一个目标，复制源的源模式集不加立体源模式。
static VOID
RkgDispVidpnS3dSrcLog (ULONG Source, ULONG Target, CONST RKG_DISP_S3D_SRC_CTX *S3d, ULONG Clone)
{
  LONG64 Key;

  if (S3d == NULL || S3d->Modes == NULL) {
    return;                                      // 不是带 Stereo3d 的 HDMI 目标：不准备立体源
  }
  Key = (LONG64)(((ULONG64)1u << 62) | ((ULONG64)(Clone != 0) << 61) | ((ULONG64)(Source & 0xFu) << 56) |
                 ((ULONG64)(Target & 0xFu) << 52) |
                 ((ULONG64)(S3d->PinnedValid != 0) << 51) | ((ULONG64)(S3d->PinnedFp3d != 0) << 50) |
                 ((ULONG64)(S3d->PinnedInterlaced != 0) << 49) | ((ULONG64)(S3d->Added != 0) << 48) |
                 ((ULONG64)(S3d->PinnedW & 0xFFFFFu) << 20) | (ULONG64)(S3d->PinnedH & 0xFFFFFu));
  if (!RkgDispVidpnS3dSrcFirst(Key)) {
    return;
  }
  if (Clone != 0) {
    GpuLog('D', RKG_DISP_LOG_VIDPN " enum: path %lu->%lu stereo source modes 0: the source drives two targets "
           "(clone), stereo sources are limited to one target", Source, Target);
  } else if (S3d->PinnedValid == 0) {
    GpuLog('D', RKG_DISP_LOG_VIDPN " enum: path %lu->%lu stereo source modes %lu (target not pinned)%s", Source,
           Target, S3d->Added,
           (S3d->Added == 0) ? ": no source size matches a progressive frame-packing target mode" : "");
  } else {
    GpuLog('D', RKG_DISP_LOG_VIDPN " enum: path %lu->%lu stereo source modes %lu (target pinned %lux%lu fp3d %lu "
           "interlaced %lu)%s", Source, Target, S3d->Added, S3d->PinnedW, S3d->PinnedH, S3d->PinnedFp3d,
           S3d->PinnedInterlaced,
           (S3d->Added == 0) ? ": the pinned target mode is not a progressive frame-packing mode" : "");
  }
}

// 这个尺寸的源模式能不能另报一份帧封装立体模式。目标已 pin 时先按 pin 的那一条限住：它自己必须逐行、可帧封装，
// 且源尺寸与它相等；随后在 EDID 模式里找同尺寸、逐行、可帧封装的一条，尺寸之外仍由系统 pin 哪条目标模式决定。
static BOOLEAN
RkgDispVidpnS3dSizeAllowed (CONST RKG_DISP_S3D_SRC_CTX *S3d, ULONG Width, ULONG Height)
{
  ULONG i;

  if (S3d == NULL || S3d->Modes == NULL || S3d->Count == 0) {
    return FALSE;
  }
  if (S3d->PinnedValid != 0 &&
      (S3d->PinnedFp3d == 0 || S3d->PinnedInterlaced != 0 || Width != S3d->PinnedW || Height != S3d->PinnedH)) {
    return FALSE;
  }
  for (i = 0; i < S3d->Count; i++) {
    if (RkgDispCalcS3dPair(RKG_DISP_RMT_GRAPHICS_STEREO, (uint32_t)Width, (uint32_t)Height,
                           (uint32_t)S3d->Modes[i].HDisplay, (uint32_t)S3d->Modes[i].VDisplay,
                           (uint32_t)S3d->Modes[i].Fp3d, (uint32_t)S3d->Modes[i].Interlaced) == RKG_DISP_S3D_PAIR_OK) {
      return TRUE;
    }
  }
  return FALSE;
}

// 把模式表逐条加进新建的源模式集：源模式与路径上目标的模式同尺寸、同行距、同格式，
// 缩放只认 Identity，所以可见区 = 主表面。重复项回 ALREADY_IN_MODESET，按“已在本集”跳过。
// 源模式的宽高不随旋转对换。系统建的共享主表面用目标方向的宽高（"The Microsoft DirectX graphics
// kernel subsystem uses non-rotated surface dimensions to create the shared primary surface"
// [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver]）；
// 桌面（1920x1080 转 90 度后是 1080x1920）由系统按路径的内容旋转自己对换
// （依据：VIDPN_MGR::PopulatePublicGdiDisplayModeInfo 的反汇编）。
// 转 90/270 时系统在 VidPn 校验这一步就把路径摘掉。
// *AddedCount / *FirstWidth / *FirstHeight 回本次真的加进去的条数与第一条的宽高（都可空），
// 让 enum 的每条路径行能写出"报给系统的源模式是多大"，下次上板据此判断系统卡在哪一步。
// Hdr 非空时每条模式经 RkgDispCalcHdrSourceModeFormat 判一次，结果非 0（只会是 31）的另加一份同尺寸、同行距、
// 像素格式为它的源模式，供系统打开 HDR 时选 10 位主表面；*Stat（可空）回这一种格式的统计。Hdr 为空时加的模式与
// 条数和不报 HDR 源模式时逐项相同。
static NTSTATUS
RkgDispAddSourceModes (D3DKMDT_HVIDPNSOURCEMODESET hSet, CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *SetIface,
                       CONST RKG_DISP_MODE_DESC *Modes, ULONG Count, ULONG *AddedCount, ULONG *FirstWidth,
                       ULONG *FirstHeight, CONST RKG_DISP_HDR_SRC_CTX *Hdr, RKG_DISP_HDR_SRC_STAT *Stat,
                       RKG_DISP_S3D_SRC_CTX *S3d)
{
  ULONG                 i;
  ULONG                 f;
  ULONG                 Added = 0;
  ULONG                 FirstW = 0;
  ULONG                 FirstH = 0;
  RKG_DISP_HDR_SRC_STAT St;
  NTSTATUS              Status;

  RtlZeroMemory(&St, sizeof(St));
  if (AddedCount != NULL) {
    *AddedCount = 0;
  }
  if (FirstWidth != NULL) {
    *FirstWidth = 0;
  }
  if (FirstHeight != NULL) {
    *FirstHeight = 0;
  }
  if (Stat != NULL) {
    *Stat = St;
  }

  for (i = 0; i < Count; i++) {
    uint32_t HdrFormat = 0u;
    uint32_t Why = RKG_DISP_HDR_SRC_OK;

    if (Hdr != NULL) {
      HdrFormat = RkgDispCalcHdrSourceModeFormat(Hdr->HdrCaps, Hdr->SetTimings, Hdr->LinkCaps, Hdr->DeskWindow,
                                                 Modes[i].Width, Modes[i].Height, &Why);
    }
    // f = 0：模式表自己的格式；f = 1：HDR 源模式格式（这条模式不报时不加）。
    for (f = 0; f < 2; f++) {
      D3DKMDT_VIDPN_SOURCE_MODE *pMode = NULL;

      if (f == 1 && HdrFormat == 0u) {
        break;
      }
      Status = SetIface->pfnCreateNewModeInfo(hSet, &pMode);
      if (!NT_SUCCESS(Status)) {
        return Status;
      }
      pMode->Type = D3DKMDT_RMT_GRAPHICS;
      pMode->Format.Graphics.PrimSurfSize.cx = Modes[i].Width;
      pMode->Format.Graphics.PrimSurfSize.cy = Modes[i].Height;
      pMode->Format.Graphics.VisibleRegionSize = pMode->Format.Graphics.PrimSurfSize;
      pMode->Format.Graphics.Stride = Modes[i].Pitch;
      pMode->Format.Graphics.PixelFormat = (D3DDDIFORMAT)((f == 0) ? Modes[i].Format : HdrFormat);
      pMode->Format.Graphics.ColorBasis = D3DKMDT_CB_SCRGB;
      pMode->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;

      Status = SetIface->pfnAddMode(hSet, pMode);
      if (!NT_SUCCESS(Status)) {
        SetIface->pfnReleaseModeInfo(hSet, pMode);      // AddMode 没收下：逐个 Release（旧路径同一条约束）
        if (Status == STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) {
          continue;
        }
        return Status;
      }
      if (Added == 0) {
        FirstW = Modes[i].Width;
        FirstH = Modes[i].Height;
      }
      Added++;
      // 被硬件条件排除的条数按真的加进去的 8 位源模式计：模式表里同尺寸的第二条系统不收，不重复计。
      if (f == 0 && (Why == RKG_DISP_HDR_SRC_WINDOW || Why == RKG_DISP_HDR_SRC_SIZE)) {
        if (St.Excluded == 0) {
          St.ExclW = Modes[i].Width;
          St.ExclH = Modes[i].Height;
          St.ExclWhy = Why;
        }
        St.Excluded++;
      }
      if (f == 1) {
        St.Format = HdrFormat;
        St.Added++;
        if ((ULONG64)Modes[i].Width * Modes[i].Height > (ULONG64)St.MaxW * St.MaxH) {
          St.MaxW = Modes[i].Width;
          St.MaxH = Modes[i].Height;
        }
      }

      // 帧封装立体源与普通图形源使用同一份格式集合：本条 8 位模式与可选的 HDR 模式各按原格式复制一份，
      // 只改 Type。帧封装不缩放，所以尺寸仍等于目标有效尺寸；目标没 pin 时凡是有可帧封装同尺寸目标模式的
      // 尺寸都报，目标 pin 在非立体模式时一份也不报。
      if (S3d != NULL && RkgDispVidpnS3dSizeAllowed(S3d, Modes[i].Width, Modes[i].Height)) {
        D3DKMDT_VIDPN_SOURCE_MODE *pS3dMode = NULL;

        Status = SetIface->pfnCreateNewModeInfo(hSet, &pS3dMode);
        if (!NT_SUCCESS(Status)) {
          return Status;
        }
        pS3dMode->Type = D3DKMDT_RMT_GRAPHICS_STEREO;
        pS3dMode->Format.Graphics.PrimSurfSize.cx = Modes[i].Width;
        pS3dMode->Format.Graphics.PrimSurfSize.cy = Modes[i].Height;
        pS3dMode->Format.Graphics.VisibleRegionSize = pS3dMode->Format.Graphics.PrimSurfSize;
        pS3dMode->Format.Graphics.Stride = Modes[i].Pitch;
        pS3dMode->Format.Graphics.PixelFormat = (D3DDDIFORMAT)((f == 0) ? Modes[i].Format : HdrFormat);
        pS3dMode->Format.Graphics.ColorBasis = D3DKMDT_CB_SCRGB;
        pS3dMode->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;
        Status = SetIface->pfnAddMode(hSet, pS3dMode);
        if (!NT_SUCCESS(Status)) {
          SetIface->pfnReleaseModeInfo(hSet, pS3dMode);
          if (Status != STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) {
            return Status;
          }
        } else {
          S3d->Added++;
        }
      }
    }
  }
  if (AddedCount != NULL) {
    *AddedCount = Added;
  }
  if (Stat != NULL) {
    *Stat = St;
  }
  if (FirstWidth != NULL) {
    *FirstWidth = FirstW;
  }
  if (FirstHeight != NULL) {
    *FirstHeight = FirstH;
  }
  return STATUS_SUCCESS;
}

// 一个目标报告给系统的去重模式列表（与 RkgDispTargetModeTable 的 EdidOut 同一个纯函数 RkgDispCalcPort1ReportModes），
// 只在 Disp->Lock 里读现有的 Port1Modes / Port0Modes，不重建模式表、不读 EDID。目标 0 只在 FirstPortModeset 非 0 时有表。
// 没有 EDID 模式表（目标 0 接管模式）时返回 0。DescribeAllocation、IsSupportedVidPn 与提交按它认系统 pin 的模式。PASSIVE。
static ULONG
RkgDispTargetReported (PRKG_DISP Disp, ULONG Target, RKG_DISP_EDID_MODE *Out, ULONG Max)
{
  RKG_DISP_EDID_MODE  Parsed[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Filtered[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_INFO  Info;
  RKG_DISP_DP_WIRE_IN DpWire;
  uint32_t            Count = 0;
  uint32_t            N;
  ULONG               Result = 0;

  if (Disp == NULL || Out == NULL || Max == 0 || Target >= RKG_DISP_TGT_COUNT) {
    return 0;
  }
  if (Target == RKG_DISP_TGT_DP) {
    // 目标 2（DP）报告给系统的是按 DP 判据（链路带宽、DP 时序与 V0PLL）过滤后再按（宽高、刷新率）去重的那张表，
    // 与 RkgDispTargetModeTable 的 EdidOut 同一个算法。这里只读 Tgt[2] 的缓存现算一份，不重建 Tgt[2].Mode、不写日志：
    // 提交认钉住的目标模式时都会调到这里。
    // 过滤的输入与 RkgDispDpModeTable 同一份输入与同一组线路格式规则：EDID 能力、本次链路的上限、对端的 VSC 色度
    // 扩展能力与三个开关都在同一把锁里拷一次快照，再交给同一个 RkgDispCalcDpModesEx。只按 RGB 8 位判时，只靠 4:2:2
    // 或 4:2:0 才放得下的模式已经报给了系统，系统 pin 它时这里算不出来，提交会被拒。
    RtlZeroMemory(&Info, sizeof(Info));
    RtlZeroMemory(&DpWire, sizeof(DpWire));
    RkgLockAcquire(&Disp->Lock);
    if (Disp->Tgt[RKG_DISP_TGT_DP].EdidInfoValid != 0) {
      Info = Disp->Tgt[RKG_DISP_TGT_DP].EdidInfo;
      Count = (Disp->Tgt[RKG_DISP_TGT_DP].EdidModeCount <= RKG_DISP_EDID_MAX_MODES)
                  ? (uint32_t)Disp->Tgt[RKG_DISP_TGT_DP].EdidModeCount
                  : (uint32_t)RKG_DISP_EDID_MAX_MODES;
      RtlCopyMemory(Parsed, Disp->Tgt[RKG_DISP_TGT_DP].EdidModes, Count * sizeof(Parsed[0]));
    }
    DpWire.Lanes      = (uint32_t)Disp->DpTgt.Dp.MaxLanes;
    DpWire.MaxRateKhz = (uint32_t)Disp->DpTgt.Dp.MaxRate;
    DpWire.VscOk      = (uint32_t)Disp->DpTgt.Dp.VscOk;
    DpWire.DeepColor  = Disp->DeepColor;
    DpWire.WireFormat = Disp->Output.WireFormat;
    DpWire.SetTimings = (uint32_t)RkgDispVidpnSetTimings(Disp);
    DpWire.Info       = (Disp->Tgt[RKG_DISP_TGT_DP].EdidInfoValid != 0) ? &Info : NULL;
    RkgLockRelease(&Disp->Lock);
    if (Count == 0u) {
      return 0;
    }
    N = RkgDispCalcDpModesEx(Parsed, Count, &DpWire, Filtered, RKG_DISP_EDID_MAX_MODES, NULL);
    if (N == 0u) {
      return 0;
    }
    return RkgDispCalcPort1ReportModes(Filtered, N, Out, Max);
  }
  RkgLockAcquire(&Disp->Lock);
  if (Target == RKG_DISP_PORT1) {
    Result = RkgDispCalcPort1ReportModes(Disp->Port1.Port1Modes, Disp->Port1.Port1ModeCount, Out, Max);
  } else if (Disp->FirstPortModeset != 0) {
    Result = RkgDispCalcPort1ReportModes(Disp->Port0.Port0Modes, Disp->Port0.Port0ModeCount, Out, Max);
  }
  RkgLockRelease(&Disp->Lock);
  return Result;
}

// 系统 pin 的目标模式（Key）是不是这个目标报告给系统的模式之一。有 EDID 模式表的目标在去重列表里按有效区、总尺寸、
// 像素时钟与刷新率精确找（RkgDispCalcModeMatch），扫描顺序（ScanOrdering，D3DDDI_VSSLO_*）同时决定只与逐行还是只与
// 隔行的那一条对齐：1080i60 与 1080p60 同宽高、同场频、同总尺寸，只有扫描顺序不同。找到时 *Mode（可空）= 那一条、
// *ModeOk = 1。没有 EDID 模式表的目标（目标 0 退回接管模式）报告的只有接管模式：按宽高核对目标模式表（表为空时不核），
// *ModeOk = 0。对不上时返回 STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED，写一行 W：哪个 DDI、目标号、pin 住的整组
// 时序与列表条数；同一目标只写第一次，之后计数。PASSIVE，调用方不持 Disp->Lock。
static NTSTATUS
RkgDispVidpnPinnedTargetMode (PRKG_DISP Disp, ULONG Target, CONST RKG_DISP_SIGNAL_KEY *Key, uint32_t ScanOrdering,
                              PCSTR Where, RKG_DISP_EDID_MODE *Mode, ULONG *ModeOk)
{
  RKG_DISP_EDID_MODE List[RKG_DISP_EDID_MAX_MODES];
  ULONG              N;
  ULONG              Idx;
  ULONG              i;
  ULONG              Count = 0;
  BOOLEAN            Found = FALSE;
  LONG               Seen;
  uint32_t           Interlaced;

  *ModeOk = 0;
  if (Disp == NULL || Key == NULL || Target >= RKG_DISP_TGT_COUNT) {
    return STATUS_SUCCESS;
  }
  if (RkgDispCalcScanOrderOk(ScanOrdering) == 0u) {
    return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;   // 调用方已按 RKG_DISP_REJECT_TGT_SCAN 写过原因
  }
  Interlaced = (ScanOrdering == RKG_DISP_SCAN_ILACE_UPPER) ? 1u : 0u;
  N = RkgDispTargetReported(Disp, Target, List, RKG_DISP_EDID_MAX_MODES);
  if (N != 0) {
    Idx = RkgDispCalcModeMatch(List, N, Key, Interlaced);
    if (Idx != RKG_DISP_MODE_NO_MATCH) {
      if (Mode != NULL) {
        *Mode = List[Idx];
      }
      *ModeOk = 1;
      return STATUS_SUCCESS;
    }
    Count = N;
  } else {
    RkgLockAcquire(&Disp->Lock);
    Count = Disp->Tgt[Target].ModeCount;
    for (i = 0; i < Count && i < RKG_DISP_MODE_MAX; i++) {
      if (Disp->Tgt[Target].Mode[i].Width == Key->Width && Disp->Tgt[Target].Mode[i].Height == Key->Height) {
        Found = TRUE;
        break;
      }
    }
    RkgLockRelease(&Disp->Lock);
    if (Found || Count == 0) {
      return STATUS_SUCCESS;
    }
  }
  (VOID)InterlockedIncrement(&RkgDispRejectCount[RKG_DISP_REJECT_TGT_MODE]);   // 结束行的拒因合计
  Seen = InterlockedIncrement(&RkgDispPinnedModeMissCount[Target]);
  if (Seen == 1) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " %s: target %lu pinned mode %lux%lu total %lux%lu pixel %lu hz vsync %lu/%lu is not "
           "one of the %lu mode(s) reported for this target (%s): rejected (status 0x%08x; later ones on this target "
           "are only counted)", Where, Target, (ULONG)Key->Width, (ULONG)Key->Height, (ULONG)Key->HTotal,
           (ULONG)Key->VTotal, (ULONG)Key->PixelRateHz, (ULONG)Key->VSyncNum, (ULONG)Key->VSyncDen, Count,
           (N != 0) ? "edid mode list, exact timing" : "takeover mode, size only",
           (ULONG)STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED);
  }
  return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
}

// 一条模式要报的时序（接管模式与没有 EDID 时序的条目用）。Signal 有读回时序、且装得下这条模式时按原样；否则（第二个口
// 没有读回时序，或读回的总尺寸小于这条模式）按 CEA-861 的消隐量给这条模式配一组：总尺寸 = 有效区 + 消隐，刷新率取
// CEA 的 60/1，行频与像素时钟由总尺寸推。
// 不能报 D3DKMDT_FREQUENCY_NOTSPECIFIED（0/0）：dxgkrnl 的 DXGDEVICE::SetDisplayMode 读到刷新率分母 0 就记 triage
// 0x1BF7 并返回 0xC000000D，CDD 的模式设不上，主表面就不会交给扫描。
static VOID
RkgDispModeSignal (CONST RKG_DISP_SIGNAL *Signal, ULONG Width, ULONG Height, RKG_DISP_SIGNAL *Out)
{
  uint32_t Ht = 0;
  uint32_t Vt = 0;
  uint32_t Ha = 0;
  uint32_t Va = 0;
  uint32_t Vs = 0;
  uint32_t Hs = 0;
  uint32_t Pr = 0;
  uint32_t Il = 0;
  ULONG    HBlank;
  ULONG    VBlank;
  ULONG64  Clock;

  RtlZeroMemory(Out, sizeof(*Out));
  if (Signal != NULL) {
    *Out = *Signal;
  }
  if (Width == 0 || Height == 0) {
    return;
  }
  if (Out->Specified != 0 && Out->VSyncNum != 0 && Out->VSyncDen != 0 && Out->HTotal > Width &&
      Out->VTotal > Height) {
    return;                                              // 读回时序装得下这条模式：原样用
  }
  RkgDispCalcSignalFallback(&Ht, &Vt, &Ha, &Va, &Vs, &Hs, &Pr, &Il);   // CEA-861 1080p60 的整组值
  HBlank = (Ht > Ha) ? (Ht - Ha) : 0;
  VBlank = (Vt > Va) ? (Vt - Va) : 0;
  Out->Specified = 1;
  Out->FromFirmware = 0;
  Out->HActive = Width;
  Out->VActive = Height;
  Out->HTotal = Width + HBlank;
  Out->VTotal = Height + VBlank;
  Out->VSyncNum = Vs;
  Out->VSyncDen = 1;
  Out->HSyncHz = Out->VTotal * Vs;
  Clock = (ULONG64)Out->HTotal * (ULONG64)Out->VTotal * (ULONG64)Vs;
  Out->PixelRateHz = (Clock <= 0xFFFFFFFFull) ? (ULONG)Clock : 0xFFFFFFFFu;   // 像素时钟是 32 位字段
  Out->Interlaced = 0;
}

// 模式集里第 i 条要报告的时序：有 EDID 时序（去重列表与模式表一一对齐，EdidCount 条）且可用时按它自己的有效区、总尺寸、
// 像素时钟与刷新率报告（RkgDispCalcReportSignal，隔行报场频）；否则走 RkgDispModeSignal 的读回或 CEA 换算。目标模式集与
// 监视器源模式集都经这里，两边报的是同一组值（两边对不上时系统认为目标模式没有可用的监视器模式）。
static VOID
RkgDispModeSignalAt (CONST RKG_DISP_SIGNAL *Signal, CONST RKG_DISP_MODE_DESC *Mode, CONST RKG_DISP_EDID_MODE *EdidModes,
                     ULONG EdidCount, ULONG i, RKG_DISP_SIGNAL *Out)
{
  RKG_DISP_REPORT_SIGNAL R;

  if (EdidModes != NULL && i < EdidCount && RkgDispCalcReportSignal(&EdidModes[i], &R) != 0u) {
    RtlZeroMemory(Out, sizeof(*Out));
    Out->Specified = 1;
    Out->HActive = Mode->Width;
    Out->VActive = Mode->Height;
    Out->HTotal = R.HTotal;
    Out->VTotal = R.VTotal;
    Out->VSyncNum = R.VSyncNum;
    Out->VSyncDen = R.VSyncDen;
    Out->HSyncHz = R.HSyncHz;
    Out->PixelRateHz = R.PixelRateHz;
    Out->Interlaced = (R.ScanLineOrdering == RKG_DISP_SCAN_ILACE_UPPER) ? 1 : 0;
    return;
  }
  RkgDispModeSignal(Signal, Mode->Width, Mode->Height, Out);
}

// 一条模式的整组时序（RKG_DISP_SIGNAL_KEY 的形态），按报告给系统的值填（RkgDispCalcReportSignal）：隔行模式的
// VSyncFreq 是场频。提交时与系统 pin 住、带回来的目标模式比较用它，与报告出去的值逐项对得上。返回 0 = 时序不可用，
// *Key 清 0。只在报告值与匹配键之间换算一次，任意 IRQL。
static uint32_t
RkgDispVidpnReportKey (CONST RKG_DISP_EDID_MODE *Mode, RKG_DISP_SIGNAL_KEY *Key)
{
  RKG_DISP_REPORT_SIGNAL R;

  if (Key == NULL) {
    return 0u;
  }
  RtlZeroMemory(Key, sizeof(*Key));
  if (RkgDispCalcReportSignal(Mode, &R) == 0u) {
    return 0u;
  }
  Key->Width = R.HActive;
  Key->Height = R.VActive;
  Key->HTotal = R.HTotal;
  Key->VTotal = R.VTotal;
  Key->PixelRateHz = R.PixelRateHz;
  Key->VSyncNum = R.VSyncNum;
  Key->VSyncDen = R.VSyncDen;
  Key->HSyncHz = R.HSyncHz;
  return 1u;
}

// DescribeAllocation 给共享表面回的刷新率。dxgkrnl 的 DXGDEVICE::SetDisplayMode 在设模式时对主表面的分配调一次
// DdiDescribeAllocation，拿回的 DXGKARG_DESCRIBEALLOCATION.RefreshRate 分母为 0 判失败、并与当前模式的刷新率按容差比较。
// 共享表面没有源号，按分配的宽高认源：
//   1. 认出源、且这个源记下了提交时主路径目标模式的刷新率（Src[s].RefreshNum/RefreshDen，系统 pin 的那一条目标模式的
//      VSyncFreq 原值）时回它。
//   2. 否则（这次 DescribeAllocation 在 Commit 之前，新尺寸的主表面还认不出源）：先在这个源提供像素的目标、再在它能接的
//      目标里，取报告给系统的模式表里同宽高的第一条（与目标模式集同一个去重列表），回它的有理数（隔行是场频）。
//   3. 没有 EDID 模式表的目标（接管模式）按读回时序或 CEA 换算；什么都找不到时回 CEA 的 60/1。
// 只在锁里读现有的模式表（RkgDispTargetReported），不重建、不读 EDID。显示开关不设时返回 0/0。PASSIVE，调用方不持
// Disp->Lock。
D3DDDI_RATIONAL
RkgDispCommitRefreshRate (_In_opt_ PRKG_DISP Disp, _In_ ULONG Width, _In_ ULONG Height)
{
  D3DDDI_RATIONAL     Rate;
  RKG_DISP_SIGNAL     Signal;
  RKG_DISP_SIGNAL     Out;
  RKG_DISP_EDID_MODE  Edid[RKG_DISP_EDID_MAX_MODES];
  ULONG               Count;
  ULONG               SrcCount;
  ULONG               Source = RKG_DISP_SRC_COUNT;
  ULONG               Target = RKG_DISP_TGT_COUNT;
  ULONG               Feed[RKG_DISP_TGT_COUNT];
  ULONG               Order[RKG_DISP_TGT_COUNT * 2u];
  ULONG               NOrder = 0;
  ULONG               i;
  ULONG               j;

  Rate.Numerator = 0;
  Rate.Denominator = 0;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    return Rate;
  }
  Rate.Numerator = 60;
  Rate.Denominator = 1;
  if (Width == 0 || Height == 0) {
    return Rate;
  }

  SrcCount = RkgDispSourceCount(Disp);
  RkgLockAcquire(&Disp->Lock);
  for (i = 0; i < SrcCount; i++) {
    if (Disp->Src[i].Mode.Width == Width && Disp->Src[i].Mode.Height == Height) {
      Source = i;
      break;
    }
  }
  if (Source < SrcCount && Disp->Src[Source].RefreshDen != 0) {
    Rate.Numerator = Disp->Src[Source].RefreshNum;
    Rate.Denominator = Disp->Src[Source].RefreshDen;
    RkgLockRelease(&Disp->Lock);
    return Rate;
  }
  for (i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    Feed[i] = RkgDispTargetValid(Disp, i) ? Disp->Tgt[i].Feed : RKG_DISP_FEED_NONE;
  }
  RkgLockRelease(&Disp->Lock);

  // 先找这个源实际提供像素的目标，再找这个源能接的目标（源没认出时已报告的目标都试）。
  for (i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    if (RkgDispTargetValid(Disp, i) && Source < SrcCount && Feed[i] == Source) {
      Order[NOrder++] = i;
    }
  }
  for (i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    if (RkgDispTargetValid(Disp, i) && (Source >= SrcCount || RkgDispCalcPathAllowed(Source, i) != 0)) {
      Order[NOrder++] = i;
    }
  }
  for (j = 0; j < NOrder && Target >= RKG_DISP_TGT_COUNT; j++) {
    Count = RkgDispTargetReported(Disp, Order[j], Edid, RKG_DISP_EDID_MAX_MODES);
    for (i = 0; i < Count; i++) {
      RKG_DISP_REPORT_SIGNAL R;

      // 与目标模式集报同一个值：隔行模式回场频（1080i60 是 60/1），不回报帧频的 30/1。
      if (Edid[i].HDisplay == Width && Edid[i].VDisplay == Height && RkgDispCalcReportSignal(&Edid[i], &R) != 0u) {
        Rate.Numerator = R.VSyncNum;
        Rate.Denominator = R.VSyncDen;
        return Rate;
      }
    }
    if (Count == 0) {
      // 没有 EDID 模式表（接管模式）：按目标模式表认目标，刷新率按读回时序换算。
      RkgLockAcquire(&Disp->Lock);
      for (i = 0; i < Disp->Tgt[Order[j]].ModeCount && i < RKG_DISP_MODE_MAX; i++) {
        if (Disp->Tgt[Order[j]].Mode[i].Width == Width && Disp->Tgt[Order[j]].Mode[i].Height == Height) {
          Target = Order[j];
          break;
        }
      }
      RkgLockRelease(&Disp->Lock);
    }
  }
  if (Target < RKG_DISP_TGT_COUNT) {
    RkgDispGetSignal(Disp, Target, Width, Height, &Signal);
    RkgDispModeSignal(&Signal, Width, Height, &Out);
    if (Out.VSyncNum != 0 && Out.VSyncDen != 0) {
      Rate.Numerator = Out.VSyncNum;
      Rate.Denominator = Out.VSyncDen;
    }
  }
  return Rate;
}

// DescribeAllocation 给主表面回的旋转：不报（回 -1）。
// 系统的规则（反汇编 DXGDEVICE::SetDisplayMode）：描述主表面之后，dxgkrnl 把 DXGKARG_DESCRIBEALLOCATION.Rotation
// 与这条显示模式记下的旋转逐值比较，
// 不等就记 triage 0x1BD6、返回 0xC01E0005，这次模式设置失败。回 -1 时跳过这项比较。
// 驱动在描述分配这一刻看不到这次请求的角度：VidPn 尚未提交，驱动按"最近一次提交的角度"回，转 90/270 的
// 第一次尝试必然与请求不等（要等这一轮 Commit 之后记录才对得上），主表面被丢一次。主表面在内存里从不旋转
// （旋转是路径的属性，见 dispout_calc.c 的旋转注释），这里没有可报的角度，所以回 -1 让系统跳过比较。
// 0xFFFFFFFF 是 dxgkrnl 自己填的初值，表示"驱动不报"；它不在 D3DDDI_ROTATION 的取值里。
D3DDDI_ROTATION
RkgDispDescribeRotation (VOID)
{
  return (D3DDDI_ROTATION)(-1);
}

// 目标模式集：第一个口按 VP2 的固件时序填完整 VideoSignalInfo（总尺寸、刷新率、行频、像素时钟、
// 扫描顺序）；第二个口也填一组有效值（见 RkgDispModeSignal），不再报 NOTSPECIFIED。只有第一条标
// preferred；多条都标 preferred 会让 DMM 无法选模式。
// EdidModes / EdidCount 非空（有 EDID 模式表的目标的去重列表，与 Modes 一一对齐）时，每条模式按自己的时序与刷新率
// （隔行是场频）报告（RkgDispCalcReportSignal）；EdidModes 为空（目标 0 退回接管模式）或这一条的时序不可用时走
// RkgDispModeSignal 的换算。同宽高同刷新率（与扫描顺序）的去重已在 RkgDispTargetModeTable 做完，这里逐条加不再判重。
// DpWire 非空时（目标 2）线路格式位按 DP 的规则算（RkgDispCalcDpWireFormat），这条的像素时钟与 VIC 由本函数填进
// 那份快照；为空时（两个 HDMI 目标）按 HDMI 的规则算（RkgDispVidpnWireFormat）。
static NTSTATUS
RkgDispAddTargetModes (D3DKMDT_HVIDPNTARGETMODESET hSet, CONST DXGK_VIDPNTARGETMODESET_INTERFACE *SetIface,
                       CONST RKG_DISP_MODE_DESC *Modes, ULONG Count, CONST RKG_DISP_SIGNAL *Signal,
                       CONST RKG_DISP_EDID_MODE *EdidModes, ULONG EdidCount,
                       uint32_t DeepColor, uint32_t WireFormat, uint32_t SetTimings, uint32_t Port,
                       CONST RKG_DISP_EDID_INFO *Info, CONST RKG_DISP_DP_WIRE_IN *DpWire)
{
  ULONG    i;
  NTSTATUS Status;

  for (i = 0; i < Count; i++) {
    D3DKMDT_VIDPN_TARGET_MODE *pMode = NULL;
    RKG_DISP_SIGNAL            Sig;
    uint32_t                   ModeKhz = 0;
    uint32_t                   ModeVic = 0;
    uint32_t                   Wire = 0;

    Status = SetIface->pfnCreateNewModeInfo(hSet, &pMode);
    if (!NT_SUCCESS(Status)) {
      return Status;
    }
    // 有 EDID 模式表的目标：这条模式的有效区、总尺寸、像素时钟、刷新率与扫描顺序都由自己算出（去重列表的第 i 条）。
    // 隔行模式的纵向两值是整帧值，VSyncFreq 是场频，扫描顺序报隔行上场优先；隔行 DTD 与 VIC 模式的去重不合并逐行的一条。
    RkgDispModeSignalAt(Signal, &Modes[i], EdidModes, EdidCount, i, &Sig);
    pMode->VideoSignalInfo.VideoStandard = D3DKMDT_VSS_OTHER;
    pMode->VideoSignalInfo.ActiveSize.cx = Modes[i].Width;
    pMode->VideoSignalInfo.ActiveSize.cy = Modes[i].Height;
    // 驱动提供 ControlInterrupt（硬件垂直同步）后，系统要求目标模式带完整时序：全 NOTSPECIFIED 的
    // 频率会被 dxgkrnl 拒掉（STATUS_GRAPHICS_INVALID_FREQUENCY）。总尺寸取 Sig，有效区就是模式本身。
    pMode->VideoSignalInfo.TotalSize.cx = Sig.HTotal;
    pMode->VideoSignalInfo.TotalSize.cy = Sig.VTotal;
    pMode->VideoSignalInfo.VSyncFreq.Numerator = Sig.VSyncNum;
    pMode->VideoSignalInfo.VSyncFreq.Denominator = Sig.VSyncDen;
    pMode->VideoSignalInfo.HSyncFreq.Numerator = Sig.HSyncHz;
    pMode->VideoSignalInfo.HSyncFreq.Denominator = 1;
    pMode->VideoSignalInfo.PixelRate = Sig.PixelRateHz;
    // 隔行只有两档合法扫描顺序；VOP2 的 INTERLACE 位不带场序，按常见的上场优先报。
    pMode->VideoSignalInfo.ScanLineOrdering = (Sig.Interlaced != 0)
                                                  ? D3DDDI_VSSLO_INTERLACED_UPPERFIELDFIRST
                                                  : D3DDDI_VSSLO_PROGRESSIVE;
    // 五个编码字段按 EDID 的 YCbCr 位、链路上限与位深策略填；Preference 仍只标模式本身，
    // 第一条 preferred。系统在 SetTimingsFromVidPn 里从这几位选出要用的编码与位深。
    if (EdidModes != NULL && i < EdidCount) {
      ModeKhz = (uint32_t)EdidModes[i].ClockKhz;
      ModeVic = (uint32_t)EdidModes[i].Vic;
    }
    if (DpWire != NULL) {
      RKG_DISP_DP_WIRE_IN DpMode = *DpWire;        // 快照按值拷一份：每条模式只换自己的像素时钟与 VIC

      DpMode.PixelKhz = ModeKhz;
      DpMode.Vic      = ModeVic;
      Wire            = RkgDispCalcDpWireFormat(&DpMode);
    } else {
      Wire = RkgDispVidpnWireFormat(DeepColor, WireFormat, Port, Info, ModeKhz, ModeVic, SetTimings);
    }
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_2)
    pMode->WireFormatAndPreference.Value = Wire |
        (uint32_t)((i == 0) ? D3DKMDT_MP_PREFERRED : D3DKMDT_MP_NOTPREFERRED);
#else
    pMode->Preference = (i == 0) ? D3DKMDT_MP_PREFERRED : D3DKMDT_MP_NOTPREFERRED;
#endif

    Status = SetIface->pfnAddMode(hSet, pMode);
    if (!NT_SUCCESS(Status)) {
      SetIface->pfnReleaseModeInfo(hSet, pMode);
      if (Status == STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) {
        continue;
      }
      return Status;
    }
  }
  return STATUS_SUCCESS;
}

// 填这条路径的 HDR 源模式判定输入。链路能力位与 RkgDispUpdateMonitorLinkInfo 报给系统的是同一份：按这条路径目标的
// EDID 能力算，第一个口归固件（FirstPortModeset = 0）时目标 0 不报 HDR，按 0 算；Info 为空（没有 EDID）时也按 0。
// HDMI 目标的桌面窗口取这个口当前的记录（只持锁读一个字段）；目标 2（DP）的桌面窗口固定为 CLUSTER0（带 AFBC 解码器、
// 能扫 10 位）。逐条模式的判定在纯函数 RkgDispCalcHdrSourceModeFormat 里。
static VOID
RkgDispVidpnHdrSourceCtx (PRKG_DISP Disp, ULONG Target, uint32_t SetTimings, CONST RKG_DISP_EDID_INFO *Info,
                          RKG_DISP_HDR_SRC_CTX *Ctx)
{
  RtlZeroMemory(Ctx, sizeof(*Ctx));
  Ctx->SetTimings = SetTimings;
  Ctx->DeskWindow = 0xFFFFFFFFu;                 // 未知哨兵（不能用 0：0 是 CLUSTER0）
  if (Disp == NULL || !RkgDispTargetValid(Disp, Target)) {
    return;
  }
  Ctx->HdrCaps = (uint32_t)Disp->Output.HdrCaps;
  if (Info != NULL && !(Target == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0)) {
    Ctx->LinkCaps = RkgDispCalcMonitorLinkCaps(Info, 0u);
  }
  if (RkgDispCalcTgtIsHdmiPort(Target) != 0u) {
    RkgLockAcquire(&Disp->Lock);
    Ctx->DeskWindow = (uint32_t)Disp->Desk.DeskWin[Target];
    RkgLockRelease(&Disp->Lock);
  } else {
    Ctx->DeskWindow = RKG_DISP_WIN_CLUSTER0;
  }
}

// 路径走 HDR 而有源模式因硬件条件没报 10 位格式时写一行 W：对象（路径、第一条被排除的源模式）、字段（桌面窗口号
// 或尺寸上限）与取值、被排除的条数。系统一次协商调几十次枚举，同一目标同一原因只写第一次，之后只计数；显示上下文
// 新建时由 RkgDispVidpnLogOnceReset 清零。
static ULONG mgDispHdrSrcExclSeen[RKG_DISP_TGT_COUNT];    // 位图：bit n = 原因 n（RKG_DISP_HDR_SRC_*）已写过
static ULONG mgDispHdrSrcExclCount[RKG_DISP_TGT_COUNT];   // 这个目标的枚举里出现被排除模式的次数

static VOID
RkgDispHdrSrcExclLog (ULONG Source, ULONG Target, CONST RKG_DISP_HDR_SRC_CTX *Ctx, CONST RKG_DISP_HDR_SRC_STAT *Stat)
{
  if (Target >= RKG_DISP_TGT_COUNT || Stat->Excluded == 0 || Stat->ExclWhy >= RKG_DISP_HDR_SRC_WHY_COUNT) {
    return;
  }
  mgDispHdrSrcExclCount[Target]++;
  if ((mgDispHdrSrcExclSeen[Target] & (1u << Stat->ExclWhy)) != 0) {
    return;
  }
  mgDispHdrSrcExclSeen[Target] |= (1u << Stat->ExclWhy);
  GpuLog('W', RKG_DISP_LOG_VIDPN " enum: path %lu->%lu: %lu source mode(s) not reported in fmt %lu for hdr, the first "
         "is %lux%lu: %s (desktop window %lu, source size limit %lux%lu; hdr stays off on these sizes; later ones of "
         "this reason are only counted, %lu so far)", Source, Target, Stat->Excluded,
         (ULONG)RKG_DISP_FMT_A2B10G10R10, Stat->ExclW, Stat->ExclH, RkgDispCalcHdrSourceWhyName(Stat->ExclWhy),
         (ULONG)Ctx->DeskWindow, (ULONG)RKG_DISP_HDR_SRC_MAX_W, (ULONG)RKG_DISP_HDR_SRC_MAX_H,
         mgDispHdrSrcExclCount[Target]);
}

// 单条路径的 cofunc 处理。源/目标都只在“不是 pivot 且没有 pinned 模式”时新建模式集；失败时上层直接退出，
// 当前路径的 Release 由调用者做。Modes/ModeCount 是这条路径目标（VidPnTargetId）的模式表；Signal 是这条路径
// 要报的完整时序（目标 0 才有）。SrcModes 非空时是复制源的源模式集（两条路径都传同一份）：第一条路径
// 没 pin 源时用它建源模式集，SkipSource 非 0 的第二条路径不动源模式集，只拿它算缩放支持位。
// ScaleWinClass 是这条路径的窗口类别（RkgDispVidpnPathWinClass，与 IsSupportedVidPn、提交同一个函数）：
// RKG_DISP_SCALE_WIN_NONE 时只报 Identity（第一个口开关为 0 的目标 0），
// 其余按缩放支持位报告（两个目标同一口径）。PartnerRot 是复制里另一条路径的旋转原值（0 = 不是复制）。
// pivot 只表示那一侧的模式集不能改；那一侧 pin 住的模式仍然约束另一侧，所以 pivot 的源或目标照样读出 pin 住的宽高，
// 用来过滤模式集和算缩放支持位（ScalingSupport 的定义是"按当前已 pin 的模式" [SDK: d3dkmdt.h]）。
// 两侧没 pin 的模式集都调成与约束（另一侧 pin 住的模式、路径已 pin 的缩放、窗口类别）同时成立的最大集合：每一对
// （源，目标）按 RkgDispCalcPathPairOk 判，与 IsSupportedVidPn 和提交同一判据
// [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:46、:88]。
static NTSTATUS
RkgDispEnumOnePathModality (PRKG_DISP Disp, D3DKMDT_HVIDPN hVidPn,
                            CONST DXGKARG_ENUMVIDPNCOFUNCMODALITY *pEnum,
                            CONST D3DKMDT_VIDPN_PRESENT_PATH *pPath, CONST DXGK_VIDPN_INTERFACE *pVidPnIface,
                            CONST DXGK_VIDPNTOPOLOGY_INTERFACE *pTopoIface, D3DKMDT_HVIDPNTOPOLOGY hTopo,
                            CONST RKG_DISP_MODE_DESC *Modes, ULONG ModeCount, CONST RKG_DISP_SIGNAL *Signal,
                            CONST RKG_DISP_EDID_MODE *EdidModes, ULONG EdidCount,
                            uint32_t WirePort, uint32_t DeepColor, uint32_t WireFormat, uint32_t SetTimings,
                            CONST RKG_DISP_EDID_INFO *Info, CONST RKG_DISP_DP_WIRE_IN *DpWire, uint32_t ScaleWinClass,
                            CONST RKG_DISP_MODE_DESC *SrcModes, ULONG SrcModeCount, ULONG SkipSource,
                            ULONG PartnerRot)
{
  NTSTATUS                                        Status = STATUS_SUCCESS;
  D3DKMDT_HVIDPNSOURCEMODESET                     hNewSrcSet = 0;
  CONST DXGK_VIDPNSOURCEMODESET_INTERFACE        *pNewSrcSetIface = NULL;
  D3DKMDT_HVIDPNTARGETMODESET                     hNewTgtSet = 0;
  CONST DXGK_VIDPNTARGETMODESET_INTERFACE        *pNewTgtSetIface = NULL;
  BOOLEAN                                         SrcPinned = FALSE;
  BOOLEAN                                         TgtPinned = FALSE;
  BOOLEAN                                         SrcAdded = FALSE;
  BOOLEAN                                         TgtAdded = FALSE;
  BOOLEAN                                         SrcPivot;      // 这条路径的源是 pivot 或复制的第二条路径：不动源模式集
  BOOLEAN                                         TgtPivot;      // 这条路径的目标是 pivot：不动目标模式集
  uint32_t                                        Degrees = 0;   // 路径旋转角度；未 pin 时不支持，按 0 用
  ULONG                                           SrcW = 0;      // 已 pin 的源模式宽高；0 = 没 pin
  ULONG                                           SrcH = 0;
  ULONG                                           AddSrcW = 0;   // 本次加进去的第一条源模式（只用于日志）
  ULONG                                           AddSrcH = 0;
  ULONG                                           SrcCount = 0;  // 本次加进去的源模式条数
  ULONG                                           SrcFmt = 0;    // 已 pin 的源模式像素格式原值；0 = 没 pin
  ULONG                                           SrcType = 0;   // 已 pin 的源模式 Type 原值；0 = 没 pin
  RKG_DISP_SIGNAL_KEY                             TgtKey;        // 已 pin 的目标模式的整组时序
  uint32_t                                        TgtScan = 0;   // 已 pin 的目标模式的扫描顺序
  RKG_DISP_S3D_SRC_CTX                            S3dCtx;        // 本次建源模式集里的帧封装立体输入
  RKG_DISP_HDR_SRC_CTX                            HdrCtx;        // 这条路径的 HDR 源模式判定输入
  RKG_DISP_HDR_SRC_STAT                           HdrStat;       // 本次加进去的 HDR 源模式（31）的统计
  ULONG                                           TgtW = 0;      // 已 pin 的目标模式有效区；0 = 没 pin
  ULONG                                           TgtH = 0;
  ULONG                                           AddTgtW = 0;   // 本次加进去的第一条目标模式（只用于日志）
  ULONG                                           AddTgtH = 0;
  // 源已 pin 时挪到第一位的同尺寸目标模式的下标；RKG_DISP_MODE_NO_MATCH = 源没 pin 或没有同尺寸的时序
  uint32_t                                        SrcSizeFirst = RKG_DISP_MODE_NO_MATCH;
  // 源已 pin 时因刷新率与同尺寸时序冲突而没报的目标时序条数（RkgDispCalcTargetDropForSource，只用于日志）
  uint32_t                                        TgtDropped = 0u;
  CONST RKG_DISP_MODE_DESC                       *SrcSet;        // 源模式集里的尺寸（源没 pin 时算缩放支持位用）
  ULONG                                           SrcSetCount;
  CONST RKG_DISP_MODE_DESC                       *TgtSet = Modes; // 目标模式集里的尺寸（目标没 pin 时算缩放支持位用）
  ULONG                                           TgtSetCount = ModeCount;
  RKG_DISP_MODE_DESC                              FiltSrc[RKG_DISP_MODE_MAX];    // 单路径过滤后的源模式
  RKG_DISP_MODE_DESC                              FiltModes[RKG_DISP_MODE_MAX];  // 过滤后的目标模式
  RKG_DISP_EDID_MODE                              FiltEdid[RKG_DISP_EDID_MAX_MODES];
  uint32_t                                        KeepIdx[RKG_DISP_MODE_MAX];    // FiltModes 每条在 Modes 里的下标
  uint32_t                                        PathScaling;   // 路径缩放原值（0、254、255 = 未定）
  ULONG                                           ScaleBits = 0; // 本次报给系统的缩放支持位（RKG_DISP_SCALE_SUP_*）
  ULONG                                           RotBits = 0;   // 本次报给系统的内容旋转位（位 0～3）
  BOOLEAN                                         ScaleUpdated = FALSE;
  BOOLEAN                                         RotUpdated = FALSE;

  PathScaling = (uint32_t)pPath->ContentTransformation.Scaling;

  // 路径上已 pin 的旋转只用于日志与桌面尺寸，不再改源模式的宽高：系统用不旋转的宽高建共享主表面。
  // UNPINNED（还没 pin）时 RkgDispCalcPathRotation 返回 0，Degrees 保持 0；系统随后 pin 角度会再问一次。
  (void)RkgDispCalcPathRotation((uint32_t)pPath->ContentTransformation.Rotation, &Degrees);
  // 系统打开 HDR 时按源模式的像素格式找 10 位主表面：HDR 能用的目标在源模式集里给每条扫得出来的模式另报一份 31
  // 的源模式（RkgDispCalcHdrSourceModeFormat 的说明）。开关不满足或目标不报 HDR 时源模式集只有 8 位格式。
  RkgDispVidpnHdrSourceCtx(Disp, (ULONG)pPath->VidPnTargetId, SetTimings, Info, &HdrCtx);
  RtlZeroMemory(&HdrStat, sizeof(HdrStat));
  RtlZeroMemory(&S3dCtx, sizeof(S3dCtx));
  RtlZeroMemory(&TgtKey, sizeof(TgtKey));

  // 先读出两侧已 pin 的模式，pivot 一侧同样读：pivot 只表示那一侧的模式集不能改，pin 住的模式仍然约束另一侧的
  // 模式集与这条路径的缩放支持位（ScalingSupport 的定义是"按当前已 pin 的模式" [SDK: d3dkmdt.h]）。
  RkgDispPinnedSourceSize(hVidPn, pVidPnIface, pPath->VidPnSourceId, &SrcW, &SrcH, &SrcFmt, &SrcType);
  SrcPinned = (SrcW != 0 && SrcH != 0) ? TRUE : FALSE;
  if (!SrcPinned) {
    SrcW = 0;
    SrcH = 0;
  }
  if (RkgDispCommitTargetActiveSize(hVidPn, pVidPnIface, (ULONG)pPath->VidPnTargetId, &TgtW, &TgtH, &TgtKey,
                                    &TgtScan) &&
      TgtW != 0 && TgtH != 0) {
    TgtPinned = TRUE;
  } else {
    TgtW = 0;
    TgtH = 0;
  }

  // 只在 HDMI 目标且显示器报 Stereo3d 时准备帧封装立体源。目标 2（DP）显式排除：EDID 缓存的 Stereo3d/Fp3d 不把
  // DP 目标报成立体。目标已 pin 时找出与整组时序精确对上的 EDID 模式，源模式生成按它的 Fp3d 与扫描顺序限住。
  if (RkgDispCalcTgtIsHdmiPort((ULONG)pPath->VidPnTargetId) != 0u && Info != NULL && Info->Stereo3d != 0u &&
      EdidModes != NULL && EdidCount == ModeCount) {
    S3dCtx.Modes = EdidModes;
    S3dCtx.Count = EdidCount;
    if (TgtPinned) {
      ULONG mi;
      uint32_t Interlaced = (TgtScan == 2u) ? 1u : 0u;   // D3DDDI_VSSLO_INTERLACED_UPPERFIELDFIRST

      S3dCtx.PinnedValid = 1;
      S3dCtx.PinnedW = TgtW;
      S3dCtx.PinnedH = TgtH;
      for (mi = 0; mi < EdidCount; mi++) {
        if (RkgDispCalcModeMatch(&EdidModes[mi], 1u, &TgtKey, Interlaced) != RKG_DISP_MODE_NO_MATCH) {
          S3dCtx.PinnedFp3d = (ULONG)EdidModes[mi].Fp3d;
          S3dCtx.PinnedInterlaced = (ULONG)EdidModes[mi].Interlaced;
          break;
        }
      }
    }
  }

  // 源侧：源模式集里的尺寸是复制源的源模式集（SrcModes，RkgDispEnumCloneSrcModes 已按两条路径的约束算好），或这条
  // 路径自己的目标表按路径约束过滤后的那些尺寸。pivot 是这个源、或复制源的第二条路径（源模式集已由第一条路径建好）
  // 时不动源模式集。
  SrcSet = (SrcModes != NULL) ? SrcModes : Modes;
  SrcSetCount = (SrcModes != NULL) ? SrcModeCount : ModeCount;
  SrcPivot = (SkipSource != 0 || (pEnum->EnumPivotType == D3DKMDT_EPT_VIDPNSOURCE &&
                                  pEnum->EnumPivot.VidPnSourceId == pPath->VidPnSourceId))
                 ? TRUE
                 : FALSE;
  if (!SrcPivot && !SrcPinned) {
    CONST RKG_DISP_MODE_DESC *UseModes = SrcSet;
    ULONG                     UseCount = SrcSetCount;

    if (SrcModes == NULL && ModeCount != 0) {
      // 单路径：目标表里每个尺寸作源，对目标侧（pin 住的目标模式，或整张目标表）按这条路径的缩放可行才留下。
      UseCount = (ULONG)RkgDispCalcPathFilter(ScaleWinClass, PathScaling, 1u, Modes, ModeCount, Modes, ModeCount,
                                              TgtW, TgtH, FiltSrc, NULL, RKG_DISP_MODE_MAX);
      UseModes = FiltSrc;
      if (UseCount == 0 && InterlockedIncrement(&RkgDispEnumSrcSideNoFitLogSeq) == 1) {
        GpuLog('W', RKG_DISP_LOG_VIDPN " enum: path %u->%u: none of the %lu mode(s) fits the target side (pinned "
               "%lux%lu, scaling %lu, window class %lu) as a source, source mode set left alone (later ones are "
               "only counted)", pPath->VidPnSourceId, pPath->VidPnTargetId, ModeCount, TgtW, TgtH,
               (ULONG)PathScaling, (ULONG)ScaleWinClass);
      }
    }
    if (UseCount == 0) {
      if (ModeCount == 0) {
        GpuLog('W', RKG_DISP_LOG_VIDPN " enum: path %u->%u has no target mode, source mode set left alone",
               pPath->VidPnSourceId, pPath->VidPnTargetId);
      }
    } else {
      Status = pVidPnIface->pfnCreateNewSourceModeSet(hVidPn, pPath->VidPnSourceId, &hNewSrcSet, &pNewSrcSetIface);
      if (NT_SUCCESS(Status)) {
        Status = RkgDispAddSourceModes(hNewSrcSet, pNewSrcSetIface, UseModes, UseCount, &SrcCount, &AddSrcW,
                                       &AddSrcH, &HdrCtx, &HdrStat, (SrcModes == NULL) ? &S3dCtx : NULL);
        if (NT_SUCCESS(Status)) {
          Status = pVidPnIface->pfnAssignSourceModeSet(hVidPn, pPath->VidPnSourceId, hNewSrcSet);
          if (NT_SUCCESS(Status)) {
            static volatile LONG mgS3dSrcLogged[RKG_DISP_SRC_COUNT][RKG_DISP_TGT_COUNT];

            SrcAdded = TRUE;
            SrcSet = UseModes;                     // 目标侧过滤与缩放支持位按真正报给系统的这一组算
            SrcSetCount = UseCount;
            RkgDispHdrSrcExclLog(pPath->VidPnSourceId, pPath->VidPnTargetId, &HdrCtx, &HdrStat);
            if (S3dCtx.Added != 0 && pPath->VidPnSourceId < RKG_DISP_SRC_COUNT &&
                pPath->VidPnTargetId < RKG_DISP_TGT_COUNT &&
                mgS3dSrcLogged[pPath->VidPnSourceId][pPath->VidPnTargetId] != (LONG)S3dCtx.Added) {
              mgS3dSrcLogged[pPath->VidPnSourceId][pPath->VidPnTargetId] = (LONG)S3dCtx.Added;
              GpuLog('I', RKG_DISP_LOG_VIDPN " source %u stereo source modes %lu for target %u",
                     pPath->VidPnSourceId, S3dCtx.Added, pPath->VidPnTargetId);
            }
            RkgDispVidpnS3dSrcLog((ULONG)pPath->VidPnSourceId, (ULONG)pPath->VidPnTargetId, &S3dCtx,
                                  (SrcModes != NULL) ? 1u : 0u);
          }
        }
        if (!NT_SUCCESS(Status)) {                 // 没 Assign 成功的新模式集归我们还
          pVidPnIface->pfnReleaseSourceModeSet(hVidPn, hNewSrcSet);
        }
      }
      if (!NT_SUCCESS(Status)) {
        GpuLog('E', RKG_DISP_LOG_VIDPN " enum: path %u->%u source modality failed 0x%08x", pPath->VidPnSourceId,
               pPath->VidPnTargetId, (ULONG)Status);
        return Status;
      }
    }
  }

  // 目标侧：pivot 不是这个目标且目标没 pin 时才动。EPT_VIDPNTARGET 只认 EnumPivot.VidPnTargetId（每种 pivot 只定义
  // 对应 id），不比 VidPnSourceId。目标表里每条对源侧（pin 住的源模式，或源模式集）按这条路径的缩放可行才留下；
  // 与模式表对齐的 EDID 时序只在两者条数相等时按原下标同步搬，否则不传（按 Signal 报时序）。一条都不留时目标模式集
  // 原样留着并写一行 W。
  TgtPivot = (pEnum->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET && pEnum->EnumPivot.VidPnTargetId == pPath->VidPnTargetId)
                 ? TRUE
                 : FALSE;
  if (!TgtPivot && !TgtPinned) {
    if (ModeCount == 0) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " enum: path %u->%u has no target mode, target mode set left alone",
             pPath->VidPnSourceId, pPath->VidPnTargetId);
    } else {
      CONST RKG_DISP_EDID_MODE *UseEdid = (EdidModes != NULL && EdidCount == ModeCount) ? EdidModes : NULL;
      ULONG                     UseEdidCount = (UseEdid != NULL) ? EdidCount : 0;
      ULONG                     FiltCount;
      ULONG                     k;

      FiltCount = (ULONG)RkgDispCalcPathFilter(ScaleWinClass, PathScaling, 0u, Modes, ModeCount, SrcSet, SrcSetCount,
                                               SrcW, SrcH, FiltModes, KeepIdx, RKG_DISP_MODE_MAX);
      if (FiltCount == 0) {
        // 同一个原因只写第一次，之后只计数（enum 反复调，这一行不该重复写）。
        if (InterlockedIncrement(&RkgDispEnumTgtSideNoFitLogSeq) == 1) {
          GpuLog('W', RKG_DISP_LOG_VIDPN " enum: path %u->%u: none of the %lu target mode(s) fits the source side "
                 "(pinned %lux%lu, scaling %lu, window class %lu), target mode set left alone (later ones are only "
                 "counted)", pPath->VidPnSourceId, pPath->VidPnTargetId, ModeCount, SrcW, SrcH, (ULONG)PathScaling,
                 (ULONG)ScaleWinClass);
        }
      } else {
        if (UseEdid != NULL) {
          for (k = 0; k < FiltCount; k++) {
            FiltEdid[k] = EdidModes[KeepIdx[k]];
          }
          UseEdid = FiltEdid;
          UseEdidCount = FiltCount;
        }
        // 源已 pin 立体时目标侧只留与它配得上的 HDMI 帧封装逐行模式：尺寸相等、目标模式 Fp3d = 1。
        // 普通 GRAPHICS 源不进这组过滤；目标 2（DP）即使 EDID 缓存带 3D 位也不配。
        if (SrcType == (ULONG)D3DKMDT_RMT_GRAPHICS_STEREO) {
          ULONG KeepCount = 0;

          for (k = 0; k < FiltCount; k++) {
            uint32_t PairResult = RKG_DISP_S3D_PAIR_TARGET_NOT_FP;

            if (UseEdid != NULL && RkgDispCalcTgtIsHdmiPort((ULONG)pPath->VidPnTargetId) != 0u) {
              PairResult = RkgDispCalcS3dPair((uint32_t)SrcType, (uint32_t)SrcW, (uint32_t)SrcH,
                                              (uint32_t)FiltModes[k].Width, (uint32_t)FiltModes[k].Height,
                                              (uint32_t)FiltEdid[k].Fp3d, (uint32_t)FiltEdid[k].Interlaced);
            }
            if (PairResult == RKG_DISP_S3D_PAIR_OK) {
              FiltModes[KeepCount] = FiltModes[k];
              FiltEdid[KeepCount] = FiltEdid[k];
              KeepCount++;
            }
          }
          if (KeepCount == 0) {
            static volatile LONG mgS3dTgtNoFitLogged[RKG_DISP_TGT_COUNT];

            if (pPath->VidPnTargetId < RKG_DISP_TGT_COUNT &&
                InterlockedCompareExchange(&mgS3dTgtNoFitLogged[pPath->VidPnTargetId], 1, 0) == 0) {
              GpuLog('W', RKG_DISP_LOG_VIDPN " enum: path %u->%u: pinned stereo source %lux%lu has no frame-packing "
                     "progressive target mode of the same size (the target mode set is left alone; later ones for "
                     "this target are only counted)", pPath->VidPnSourceId, pPath->VidPnTargetId, SrcW, SrcH);
            }
          }
          FiltCount = KeepCount;
          UseEdidCount = (UseEdid != NULL) ? FiltCount : 0;
        }
        // 源已 pin 且表里有与源同尺寸的时序时，先去掉整数赫兹与同尺寸时序相同、有理数刷新率不同的其它尺寸时序
        // （RkgDispCalcTargetDropForSource）：系统按显示模式列表里那一项的有理数刷新率约束挑目标，这样的时序会让同尺寸
        // 与显示器首选的时序都被滤掉。首选时序（表的第一条）本身不去掉；源是首选尺寸时整张表不动。
        if (SrcPinned && UseEdid != NULL) {
          FiltCount = RkgDispCalcTargetDropForSource(SrcW, SrcH, &EdidModes[0], FiltModes, FiltEdid, FiltCount,
                                                     &TgtDropped);
          UseEdidCount = FiltCount;
        }
        // 源模式已 pin（含 pivot 的源）：目标模式的首选按源上 pin 住的模式判定 [SDK: d3dkmdt.h]。与源同尺寸、
        // 显示器支持的时序挪到第一位，RkgDispAddTargetModes 把第一条标 preferred；同尺寸有几种刷新率时取与表的第一条
        // （显示器或固件的首选）最接近的一条。没有同尺寸的时序时次序不动，系统按首选与缩放选。
        if (SrcPinned) {
          SrcSizeFirst = RkgDispCalcTargetOrderForSource(SrcW, SrcH, (UseEdid != NULL) ? &EdidModes[0] : NULL,
                                                         FiltModes, (UseEdid != NULL) ? FiltEdid : NULL, FiltCount);
        }
        // 空目标模式集不能创建后交给系统：Assign 会在参数验证后失败并由系统释放该集合，驱动再释放就是重复
        // 释放。立体过滤后没有可配对模式时保留原目标模式集，与这个目标的其它 no-fit 枚举同一口径。
        if (RkgDispCalcTargetModeSetCreate((uint32_t)FiltCount) != 0u) {
          Status = pVidPnIface->pfnCreateNewTargetModeSet(hVidPn, pPath->VidPnTargetId, &hNewTgtSet, &pNewTgtSetIface);
          if (NT_SUCCESS(Status)) {
            Status = RkgDispAddTargetModes(hNewTgtSet, pNewTgtSetIface, FiltModes, FiltCount, Signal, UseEdid,
                                           UseEdidCount, DeepColor, WireFormat, SetTimings, WirePort, Info, DpWire);
            if (NT_SUCCESS(Status)) {
              Status = pVidPnIface->pfnAssignTargetModeSet(hVidPn, pPath->VidPnTargetId, hNewTgtSet);
              if (NT_SUCCESS(Status)) {
                TgtAdded = TRUE;
                TgtSet = FiltModes;                  // 缩放支持位按真正报给系统的这一组算
                TgtSetCount = FiltCount;
                AddTgtW = FiltModes[0].Width;        // 目标模式表的第一条就是模式集的第一条
                AddTgtH = FiltModes[0].Height;
              }
            }
            if (!NT_SUCCESS(Status)) {             // 没 Assign 成功的新模式集归我们还
              pVidPnIface->pfnReleaseTargetModeSet(hVidPn, hNewTgtSet);
            }
          }
        }
      }
    }
    if (!NT_SUCCESS(Status)) {
      GpuLog('E', RKG_DISP_LOG_VIDPN " enum: path %u->%u target modality failed 0x%08x", pPath->VidPnSourceId,
             pPath->VidPnTargetId, (ULONG)Status);
      return Status;
    }
  }

  // 路径变换支持：没 pin（缩放与旋转都只认 1～4 为已 pin，0、254、255 都按没 pin，与
  // RkgDispCalcScalingPinned、RkgDispCalcRotationPinned 同一口径 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:110、:116]）
  // 且 pivot 不在这条路径上才更新。缩放：按"当前已 pin 的模式"报
  // （RkgDispCalcScaleSupportSets）：源与目标都 pin 住时只报这一对可行的；一侧没 pin 时按那一侧报给系统的模式集
  // 逐对求并，不能拿第一条代替——系统按这几位判断每一对模式能否同时用（同宽高要 Identity，不同宽高要任一种非
  // Identity）。窗口类别为 RKG_DISP_SCALE_WIN_NONE 的路径（第一个口开关为 0 时的目标 0）只报 Identity。CUSTOM 恒不报。
  // 旋转报 Identity 与 Rotate90/180/270，Offset0 = 1：这条路径不加旋转偏移，内容由系统合成时转好，扫描本身不旋转。
  // 复制的两条路径共用一块主表面，另一条路径的内容旋转已 pin 时这条只报同一个角度
  // （RkgDispCalcCloneRotSupport），次路径也只报 Offset0：两个口扫的是同一路像素，路径偏移只能由源侧的合成结果决定。
  // rotation 的 pivot 判断按“类型 + 源/目标 id 都命中才跳过”。改本地副本再一次 pfnUpdatePathSupportInfo：DMM 给的
  // path 是 CONST，不原地写。
  {
    D3DKMDT_VIDPN_PRESENT_PATH LocalPath = *pPath;
    BOOLEAN                     SupportModified = FALSE;

    if (RkgDispCalcScalingPinned(PathScaling) == 0u &&
        (pEnum->EnumPivotType != D3DKMDT_EPT_SCALING ||
         pEnum->EnumPivot.VidPnSourceId != pPath->VidPnSourceId ||
         pEnum->EnumPivot.VidPnTargetId != pPath->VidPnTargetId)) {
      ScaleBits = (ULONG)RkgDispCalcScaleSupportSets(ScaleWinClass, SrcW, SrcH, SrcSet, SrcSetCount, TgtW, TgtH,
                                                     TgtSet, TgtSetCount);
      LocalPath.ContentTransformation.ScalingSupport.Identity =
          ((ScaleBits & RKG_DISP_SCALE_SUP_IDENTITY) != 0u) ? 1 : 0;
      LocalPath.ContentTransformation.ScalingSupport.Centered =
          ((ScaleBits & RKG_DISP_SCALE_SUP_CENTERED) != 0u) ? 1 : 0;
      LocalPath.ContentTransformation.ScalingSupport.Stretched =
          ((ScaleBits & RKG_DISP_SCALE_SUP_STRETCHED) != 0u) ? 1 : 0;
      LocalPath.ContentTransformation.ScalingSupport.AspectRatioCenteredMax =
          ((ScaleBits & RKG_DISP_SCALE_SUP_ARCENTEREDMAX) != 0u) ? 1 : 0;
      LocalPath.ContentTransformation.ScalingSupport.Custom = 0;
      ScaleUpdated = TRUE;
      SupportModified = TRUE;
    }
    if (RkgDispCalcRotationPinned((uint32_t)pPath->ContentTransformation.Rotation) == 0u &&
        (pEnum->EnumPivotType != D3DKMDT_EPT_ROTATION ||
         pEnum->EnumPivot.VidPnSourceId != pPath->VidPnSourceId ||
         pEnum->EnumPivot.VidPnTargetId != pPath->VidPnTargetId)) {
      RotBits = (ULONG)RkgDispCalcCloneRotSupport((uint32_t)PartnerRot);
      LocalPath.ContentTransformation.RotationSupport.Identity = ((RotBits & 0x1u) != 0u) ? 1 : 0;
      LocalPath.ContentTransformation.RotationSupport.Rotate90 = ((RotBits & 0x2u) != 0u) ? 1 : 0;
      LocalPath.ContentTransformation.RotationSupport.Rotate180 = ((RotBits & 0x4u) != 0u) ? 1 : 0;
      LocalPath.ContentTransformation.RotationSupport.Rotate270 = ((RotBits & 0x8u) != 0u) ? 1 : 0;
      LocalPath.ContentTransformation.RotationSupport.Offset0 = 1;
      LocalPath.ContentTransformation.RotationSupport.Offset90 = 0;
      LocalPath.ContentTransformation.RotationSupport.Offset180 = 0;
      LocalPath.ContentTransformation.RotationSupport.Offset270 = 0;
      RotUpdated = TRUE;
      SupportModified = TRUE;
    }
    if (SupportModified) {
      Status = pTopoIface->pfnUpdatePathSupportInfo(hTopo, &LocalPath);
      if (!NT_SUCCESS(Status)) {
        GpuLog('E', RKG_DISP_LOG_VIDPN " enum: path %u->%u update scaling/rotation support failed 0x%08x",
               pPath->VidPnSourceId, pPath->VidPnTargetId, (ULONG)Status);
        return Status;
      }
    }
  }

  // 每条路径一行写全——旋转原值（pin 的值）、源与目标是"已 pin / 本次加进去 / pivot / 与第一条路径
  // 共用"，对应的宽高，桌面尺寸（目标有效区按角度对换；主表面不对换，见 RkgDispAddSourceModes 的注释），以及本次报给
  // 系统的缩放支持位（RKG_DISP_SCALE_SUP_*：0x01 Identity、0x02 Centered、0x04 Stretched、0x08 Aspect）与旋转支持位
  // （0x01 Identity、0x02/0x04/0x08 转 90/180/270、0x10 Offset0）；没更新时写这一项是 pin 住的还是 pivot。
  // 系统按这些位挑模式组合，判断它为什么不选某个源模式时先看这一行。
  {
    CHAR     SrcText[128];
    CHAR     TgtText[112];
    CHAR     FmtText[16];
    CHAR     SupText[64];
    uint32_t DeskW = (TgtPinned != FALSE) ? TgtW : AddTgtW;
    uint32_t DeskH = (TgtPinned != FALSE) ? TgtH : AddTgtH;

    if (SrcAdded != FALSE && HdrStat.Added != 0) {
      // 另报了 HDR 源模式：条数里含每个尺寸的 8 位与 10 位两份。写出 10 位那一份有几个尺寸、其中最大的一个，
      // 开发板据此确认系统打开 HDR 时每个桌面尺寸（含最大的）都有 10 位源模式可选。
      (VOID)RtlStringCbPrintfA(SrcText, sizeof(SrcText),
                               "added %lu mode(s) first %lux%lu (%lu size(s) also in fmt %lu for hdr, up to %lux%lu)",
                               SrcCount, AddSrcW, AddSrcH, HdrStat.Added, HdrStat.Format, HdrStat.MaxW, HdrStat.MaxH);
    } else if (SrcAdded != FALSE) {
      (VOID)RtlStringCbPrintfA(SrcText, sizeof(SrcText), "added %lu mode(s) first %lux%lu", SrcCount, AddSrcW,
                               AddSrcH);
    } else if (SrcPivot && SkipSource != 0) {
      if (SrcPinned != FALSE) {
        (VOID)RtlStringCbPrintfA(SrcText, sizeof(SrcText), "shared, pinned %lux%lu%s", SrcW, SrcH,
                                 RkgDispPinnedFormatSuffix(SrcFmt, FmtText, sizeof(FmtText)));
      } else {
        (VOID)RtlStringCbPrintfA(SrcText, sizeof(SrcText), "shared (%lu mode(s))", SrcSetCount);
      }
    } else if (SrcPivot) {
      if (SrcPinned != FALSE) {
        (VOID)RtlStringCbPrintfA(SrcText, sizeof(SrcText), "pivot, pinned %lux%lu%s", SrcW, SrcH,
                                 RkgDispPinnedFormatSuffix(SrcFmt, FmtText, sizeof(FmtText)));
      } else {
        (VOID)RtlStringCbPrintfA(SrcText, sizeof(SrcText), "pivot");
      }
    } else if (SrcPinned != FALSE) {
      (VOID)RtlStringCbPrintfA(SrcText, sizeof(SrcText), "pinned %lux%lu%s", SrcW, SrcH,
                               RkgDispPinnedFormatSuffix(SrcFmt, FmtText, sizeof(FmtText)));
    } else {
      (VOID)RtlStringCbPrintfA(SrcText, sizeof(SrcText), "left alone");
    }
    if (TgtAdded != FALSE) {
      // 源已 pin 时写出第一条（preferred）是不是与源同尺寸：`source size` 是同尺寸的时序排在第一位，
      // `no source-size mode` 是表里没有同尺寸的时序、次序不动（系统要缩放）。`<n> left out (refresh clash with
      // the source size)` 是因整数赫兹与同尺寸时序相同、有理数刷新率不同而没报的条数。
      if (TgtDropped != 0u) {
        (VOID)RtlStringCbPrintfA(TgtText, sizeof(TgtText),
                                 "added %lu mode(s) first %lux%lu%s, %lu left out (refresh clash with the source size)",
                                 TgtSetCount, AddTgtW, AddTgtH,
                                 (SrcSizeFirst != RKG_DISP_MODE_NO_MATCH) ? " (source size)" : " (no source-size mode)",
                                 (ULONG)TgtDropped);
      } else {
        (VOID)RtlStringCbPrintfA(TgtText, sizeof(TgtText), "added %lu mode(s) first %lux%lu%s", TgtSetCount, AddTgtW,
                                 AddTgtH,
                                 (SrcPinned == FALSE)                        ? ""
                                 : (SrcSizeFirst != RKG_DISP_MODE_NO_MATCH) ? " (source size)"
                                                                             : " (no source-size mode)");
      }
    } else if (TgtPivot) {
      if (TgtPinned != FALSE) {
        (VOID)RtlStringCbPrintfA(TgtText, sizeof(TgtText), "pivot, pinned %lux%lu", TgtW, TgtH);
      } else {
        (VOID)RtlStringCbPrintfA(TgtText, sizeof(TgtText), "pivot");
      }
    } else if (TgtPinned != FALSE) {
      (VOID)RtlStringCbPrintfA(TgtText, sizeof(TgtText), "pinned %lux%lu", TgtW, TgtH);
    } else {
      (VOID)RtlStringCbPrintfA(TgtText, sizeof(TgtText), "left alone");
    }
    if (ScaleUpdated && RotUpdated) {
      (VOID)RtlStringCbPrintfA(SupText, sizeof(SupText), "scaling support 0x%02lx, rotation support 0x%02lx",
                               ScaleBits, RotBits | 0x10u);
    } else if (ScaleUpdated) {
      (VOID)RtlStringCbPrintfA(SupText, sizeof(SupText), "scaling support 0x%02lx, rotation %s", ScaleBits,
                               (pPath->ContentTransformation.Rotation == D3DKMDT_VPPR_UNPINNED) ? "pivot" : "pinned");
    } else if (RotUpdated) {
      (VOID)RtlStringCbPrintfA(SupText, sizeof(SupText), "scaling %lu %s, rotation support 0x%02lx",
                               (ULONG)pPath->ContentTransformation.Scaling,
                               (pPath->ContentTransformation.Scaling == D3DKMDT_VPPS_UNPINNED) ? "pivot" : "pinned",
                               RotBits | 0x10u);
    } else {
      (VOID)RtlStringCbPrintfA(SupText, sizeof(SupText), "scaling %lu, rotation %lu kept",
                               (ULONG)pPath->ContentTransformation.Scaling,
                               (ULONG)pPath->ContentTransformation.Rotation);
    }
    (void)RkgDispCalcRotateSize(DeskW, DeskH, Degrees, &DeskW, &DeskH);
    GpuLog('I', RKG_DISP_LOG_VIDPN " enum: path %u->%u rot %lu (%lu deg): src %s, tgt %s, desktop %lux%lu, %s",
           pPath->VidPnSourceId, pPath->VidPnTargetId, (ULONG)pPath->ContentTransformation.Rotation,
           (ULONG)Degrees, SrcText, TgtText, (ULONG)DeskW, (ULONG)DeskH, SupText);
  }
  return NT_SUCCESS(Status) ? STATUS_SUCCESS : Status;
}

// 复制源源模式集那一行日志最多列出几条没收的尺寸（其余只写总数）：一行日志 512 字节，要同时放下收进来的尺寸。
#define RKG_DISP_CLONE_DROP_LOG 3u

// 复制源源模式集那一行日志的拒因短名（一行里要放下几条没收的尺寸，固定英文说明太长）。
static const char *
RkgDispCloneDropName (ULONG Result)
{
  switch (Result) {
    case RKG_DISP_SCALE_REJ_LIMIT:
      return "scale ratio over the window limit";
    case RKG_DISP_SCALE_REJ_SRCW:
      return "source width over 4096";
    case RKG_DISP_SCALE_REJ_ODD:
      return "odd width on an esmart downscale";
    case RKG_DISP_SCALE_REJ_MISMATCH:
      return "identity only";
    case RKG_DISP_SCALE_REJ_PARAM:
      return "no target mode";
    default:
      return "unknown";
  }
}

// 复制源的源模式集写一行 I：对象（源号）、字段（源模式集与两个目标的约束：表的条数、窗口类别、pin 住的有效区，
// 两张表算出的共同上限）与取值（收进来的尺寸、没收的尺寸及哪个目标、因为什么不收）。超过共同上限的尺寸写
// "over the common bound"：系统提交复制时不选这样的源模式。系统在一次协商里会调几十次枚举，这一行只在内容
// 变了时写（按全部输入与结果算一个摘要，与上一次写出的比）。尺寸只列前 10 条、没收的只列前 3 条，其余写条数。
static volatile LONG RkgDispCloneSrcLogSig;
static VOID
RkgDispLogCloneSrcSet (ULONG PortMask, ULONG SourceId, ULONG N0, ULONG N1, ULONG WinClass0, ULONG WinClass1,
                       CONST ULONG *PinW, CONST ULONG *PinH, ULONG BoundW, ULONG BoundH,
                       CONST RKG_DISP_MODE_DESC *Set, ULONG Count, CONST RKG_DISP_CLONE_SRC_DROP *Drop,
                       ULONG DropShown, ULONG DropCount)
{
  CHAR  Line[440];
  CHAR  Part[96];
  ULONG Sig = 2166136261u;                       // FNV-1a 32 位
  ULONG Vals[10];
  ULONG i;
  ULONG t;

  Vals[0] = SourceId;
  Vals[1] = N0;
  Vals[2] = N1;
  Vals[3] = WinClass0;
  Vals[4] = WinClass1;
  Vals[5] = (PinW[0] << 16) ^ PinH[0];
  Vals[6] = (PinW[1] << 16) ^ PinH[1];
  Vals[7] = Count;
  Vals[8] = DropCount;
  Vals[9] = (BoundW << 16) ^ BoundH;
  for (i = 0; i < 10; i++) {
    Sig = (Sig ^ Vals[i]) * 16777619u;
  }
  for (i = 0; i < Count; i++) {
    Sig = (Sig ^ ((Set[i].Width << 16) ^ Set[i].Height)) * 16777619u;
  }
  if ((ULONG)InterlockedExchange(&RkgDispCloneSrcLogSig, (LONG)Sig) == Sig) {
    return;                                      // 与上一次写出的内容相同
  }

  (VOID)RtlStringCbPrintfA(Line, sizeof(Line), "%lu size(s)", Count);
  for (i = 0; i < Count && i < 10; i++) {
    (VOID)RtlStringCbPrintfA(Part, sizeof(Part), " %lux%lu", Set[i].Width, Set[i].Height);
    (VOID)RtlStringCbCatA(Line, sizeof(Line), Part);
  }
  if (Count > 10) {
    (VOID)RtlStringCbPrintfA(Part, sizeof(Part), " +%lu", Count - 10);
    (VOID)RtlStringCbCatA(Line, sizeof(Line), Part);
  }
  for (t = 0; t < RKG_DISP_TGT_COUNT; t++) {
    if (RkgDispCalcChildUidValid(PortMask, t) == 0u) {
      continue;
    }
    if (PinW[t] != 0 && PinH[t] != 0) {
      (VOID)RtlStringCbPrintfA(Part, sizeof(Part), "; target %lu table %lu, window class %lu, pinned %lux%lu", t,
                               (t == 0) ? N0 : N1, (t == 0) ? WinClass0 : WinClass1, PinW[t], PinH[t]);
    } else {
      (VOID)RtlStringCbPrintfA(Part, sizeof(Part), "; target %lu table %lu, window class %lu, not pinned", t,
                               (t == 0) ? N0 : N1, (t == 0) ? WinClass0 : WinClass1);
    }
    (VOID)RtlStringCbCatA(Line, sizeof(Line), Part);
  }
  (VOID)RtlStringCbPrintfA(Part, sizeof(Part), "; common bound %lux%lu; left out %lu", BoundW, BoundH, DropCount);
  (VOID)RtlStringCbCatA(Line, sizeof(Line), Part);
  for (i = 0; i < DropShown && i < RKG_DISP_CLONE_DROP_LOG; i++) {
    if (Drop[i].Result == RKG_DISP_CLONE_REJ_LARGER) {
      (VOID)RtlStringCbPrintfA(Part, sizeof(Part), "%s %lux%lu (over the common bound, target %lu)",
                               (i == 0) ? ":" : ",", Drop[i].Width, Drop[i].Height, Drop[i].Target);
    } else if (Drop[i].PinW != 0 && Drop[i].PinH != 0) {
      (VOID)RtlStringCbPrintfA(Part, sizeof(Part), "%s %lux%lu (target %lu pinned %lux%lu: %s)", (i == 0) ? ":" : ",",
                               Drop[i].Width, Drop[i].Height, Drop[i].Target, Drop[i].PinW, Drop[i].PinH,
                               RkgDispCloneDropName(Drop[i].Result));
    } else {
      (VOID)RtlStringCbPrintfA(Part, sizeof(Part), "%s %lux%lu (target %lu table: %s)", (i == 0) ? ":" : ",",
                               Drop[i].Width, Drop[i].Height, Drop[i].Target, RkgDispCloneDropName(Drop[i].Result));
    }
    (VOID)RtlStringCbCatA(Line, sizeof(Line), Part);
  }
  if (DropCount > RKG_DISP_CLONE_DROP_LOG) {
    (VOID)RtlStringCbCatA(Line, sizeof(Line), ", ...");
  }
  GpuLog('I', RKG_DISP_LOG_VIDPN " enum: clone source %lu source mode set %s", SourceId, Line);
}

// 复制源的源模式集取两张目标模式表的并集里不超过共同上限、且对两个目标都可行的尺寸（RkgDispCalcCloneSrcModesPinned）。
// 共同上限是两个目标各自模式表的最大宽、高逐维取小（RkgDispCalcCloneSrcBound）：系统提交复制时不选超过它的源模式，
// 列进来设置页就会出现选了必失败的分辨率。两条路径各按自己的缩放（PathScale，按目标号）核一次：目标已 pin 时按 pin 住
// 的有效区核对，没 pin 时按该目标的整张表核对。窗口类别取各口的桌面窗口；第一个口的开关为 0 时目标 0 只接受同宽高。同宽高只留一条，
// 1920×1080 挪到首位。内容变了时写一行 I，写出收了哪些尺寸、共同上限、没收的尺寸与原因（RkgDispLogCloneSrcSet）。
// 一条都不收时退回目标 0 的整张表并写一行 W（两张表的条数、两个窗口类别与共同上限都写出来；只写第一次）。回条数。
static ULONG
RkgDispEnumCloneSrcModes (PRKG_DISP Disp, ULONG SourceId, D3DKMDT_HVIDPN hVidPn, CONST DXGK_VIDPN_INTERFACE *pVidPnIface,
                          CONST ULONG *PathScale, RKG_DISP_MODE_DESC *Out, ULONG Max)
{
  RKG_DISP_MODE_DESC      T0[RKG_DISP_MODE_MAX];
  RKG_DISP_MODE_DESC      T1[RKG_DISP_MODE_MAX];
  RKG_DISP_EDID_MODE      E0[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE      E1[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_CLONE_SRC_DROP Drop[RKG_DISP_CLONE_DROP_LOG];
  RKG_DISP_SIGNAL         Signal;
  ULONG                   PinW[RKG_DISP_TGT_COUNT] = { 0 };
  ULONG                   PinH[RKG_DISP_TGT_COUNT] = { 0 };
  uint32_t                DropCount = 0;
  uint32_t                BoundW = 0;
  uint32_t                BoundH = 0;
  ULONG                   N0;
  ULONG                   N1;
  ULONG                   Keep;
  ULONG                   WinClass0;
  ULONG                   WinClass1;
  ULONG                   t;

  for (t = 0; t < RKG_DISP_TGT_COUNT; t++) {
    if (!RkgDispTargetValid(Disp, t)) {
      continue;
    }
    if (!RkgDispCommitTargetActiveSize(hVidPn, pVidPnIface, t, &PinW[t], &PinH[t], NULL, NULL) || PinW[t] == 0 ||
        PinH[t] == 0) {
      PinW[t] = 0;
      PinH[t] = 0;
    }
  }
  WinClass0 = RkgDispVidpnPathWinClass(Disp, RKG_DISP_PORT0);   // 开关为 0 时是 NONE：源也只能取同宽高的
  WinClass1 = RkgDispVidpnPathWinClass(Disp, RKG_DISP_PORT1);
  N0 = RkgDispTargetModeTable(Disp, RKG_DISP_PORT0, T0, RKG_DISP_MODE_MAX, &Signal, E0, RKG_DISP_EDID_MAX_MODES,
                              NULL);
  N1 = RkgDispTargetModeTable(Disp, RKG_DISP_PORT1, T1, RKG_DISP_MODE_MAX, &Signal, E1, RKG_DISP_EDID_MAX_MODES,
                              NULL);
  (void)RkgDispCalcCloneSrcBound(T0, N0, T1, N1, &BoundW, &BoundH);
  Keep = RkgDispCalcCloneSrcModesPinned(T0, N0, T1, N1, WinClass0, WinClass1, (uint32_t)PathScale[RKG_DISP_PORT0],
                                        (uint32_t)PathScale[RKG_DISP_PORT1], PinW[0], PinH[0], PinW[1], PinH[1], Out,
                                        Max, Drop, RKG_DISP_CLONE_DROP_LOG, &DropCount);
  RkgDispLogCloneSrcSet(Disp->PortMask, SourceId, N0, N1, WinClass0, WinClass1, PinW, PinH, (ULONG)BoundW,
                        (ULONG)BoundH, Out, Keep, Drop,
                        (DropCount < RKG_DISP_CLONE_DROP_LOG) ? DropCount : RKG_DISP_CLONE_DROP_LOG, DropCount);
  if (Keep == 0) {
    Keep = RkgDispTargetModeTable(Disp, RKG_DISP_PORT0, Out, Max, &Signal, E0, RKG_DISP_EDID_MAX_MODES, NULL);
    if (InterlockedIncrement(&RkgDispCloneSrcEmptyLogSeq) == 1) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " enum: clone source %lu: no size in the two tables is within the common bound "
             "%lux%lu and fits both targets (%lu target 0 mode(s) with window class %lu, %lu target 1 mode(s) with "
             "window class %lu); the source mode set takes the whole target 0 table (%lu mode(s))", SourceId,
             (ULONG)BoundW, (ULONG)BoundH, N0, WinClass0, N1, WinClass1, Keep);
    }
  }
  return Keep;
}

// 拓扑里每个目标的路径来自哪个源（PathSrc，没有路径为 RKG_DISP_FEED_NONE）、路径旋转原值（PathRot）与缩放原值
// （PathScale），没有路径时后两项为 0。只读；取路径失败时停在那一条，后面的目标按没有路径记（复制的旋转支持位因此
// 四个角度都报，缩放按未定核对）。
static VOID
RkgDispEnumPathRotations (CONST DXGK_VIDPNTOPOLOGY_INTERFACE *pTopoIface, D3DKMDT_HVIDPNTOPOLOGY hTopo, ULONG *PathSrc,
                          ULONG *PathRot, ULONG *PathScale)
{
  CONST D3DKMDT_VIDPN_PRESENT_PATH *pPath = NULL;
  CONST D3DKMDT_VIDPN_PRESENT_PATH *pNext = NULL;
  NTSTATUS                          Status;
  ULONG                             t;

  for (t = 0; t < RKG_DISP_TGT_COUNT; t++) {
    PathSrc[t] = RKG_DISP_FEED_NONE;
    PathRot[t] = 0;
    PathScale[t] = 0;
  }
  Status = pTopoIface->pfnAcquireFirstPathInfo(hTopo, &pPath);
  while (Status == STATUS_SUCCESS && pPath != NULL) {
    if ((ULONG)pPath->VidPnTargetId < RKG_DISP_TGT_COUNT) {
      PathSrc[pPath->VidPnTargetId] = (ULONG)pPath->VidPnSourceId;
      PathRot[pPath->VidPnTargetId] = (ULONG)pPath->ContentTransformation.Rotation;
      PathScale[pPath->VidPnTargetId] = (ULONG)pPath->ContentTransformation.Scaling;
    }
    Status = pTopoIface->pfnAcquireNextPathInfo(hTopo, pPath, &pNext);
    pTopoIface->pfnReleasePathInfo(hTopo, pPath);
    pPath = (Status == STATUS_SUCCESS) ? pNext : NULL;
  }
}

NTSTATUS APIENTRY
RkgDispEnumVidPnCofuncModality (IN_CONST_HANDLE hAdapter,
                                IN_CONST_PDXGKARG_ENUMVIDPNCOFUNCMODALITY_CONST pEnumCofuncModality)
{
  PGPU_DEVICE                        Dev = (PGPU_DEVICE)hAdapter;
  const DXGK_VIDPN_INTERFACE        *VidPnIface = NULL;
  const DXGK_VIDPNTOPOLOGY_INTERFACE *TopoIface = NULL;
  D3DKMDT_HVIDPNTOPOLOGY             hTopo = 0;
  CONST D3DKMDT_VIDPN_PRESENT_PATH  *pPath = NULL;
  CONST D3DKMDT_VIDPN_PRESENT_PATH  *pNext = NULL;
  D3DKMDT_HVIDPN                     hVidPn;
  RKG_DISP_MODE_DESC                 Modes[RKG_DISP_MODE_MAX];
  RKG_DISP_SIGNAL                    Signal;
  RKG_DISP_EDID_MODE                 EdidModes[RKG_DISP_EDID_MAX_MODES];   // 目标 1 去重后与 Modes 对齐的完整时序
  RKG_DISP_EDID_INFO                 EdidInfo = {0};                        // 这条路目标模式表用的 EDID 能力
  RKG_DISP_DP_WIRE_IN                DpWire;                                // 目标 2 的线路格式输入（链路快照与开关）
  ULONG                              EdidInfoValid = 0;
  ULONG                              EdidCount = 0;
  ULONG                              ModeCount;
  // 复制源的源模式集。SrcModes 按源号存第一条路径算好的源模式集（RkgDispEnumCloneSrcModes），两条路径都传它：
  // 第一条路径用它建源模式集，第二条路径不动源模式集、只拿它算缩放支持位；CloneSrcBuilt 记这个调用里已经算过的源。
  RKG_DISP_MODE_DESC                 SrcModes[RKG_DISP_SRC_COUNT][RKG_DISP_MODE_MAX];
  ULONG                              SrcModeCount[RKG_DISP_SRC_COUNT] = { 0 };
  ULONG                              CloneSrcBuilt = 0;
  ULONG                              PathSrc[RKG_DISP_TGT_COUNT];   // 每个目标的路径来自哪个源（复制的另一条路径用）
  ULONG                              PathRot[RKG_DISP_TGT_COUNT];   // 每个目标的路径旋转原值
  ULONG                              PathScale[RKG_DISP_TGT_COUNT]; // 每个目标的路径缩放原值（复制源的源模式集用）
  NTSTATUS                           Status;

  if (Dev == NULL || pEnumCofuncModality == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_ENUMVIDPNCOFUNCMODALITY);
  if (Dev->Disp == NULL || Dev->Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " enum cofunc: display disabled -> no mode");
    return STATUS_UNSUCCESSFUL;
  }
  hVidPn = pEnumCofuncModality->hConstrainingVidPn;
  GpuLog('I', RKG_DISP_LOG_VIDPN " enum cofunc: pivot type %u id %u/%u", (ULONG)pEnumCofuncModality->EnumPivotType,
         pEnumCofuncModality->EnumPivot.VidPnSourceId, pEnumCofuncModality->EnumPivot.VidPnTargetId);

  Status = RkgDispVidpnGetIface(Dev, hVidPn, &VidPnIface);
  if (!NT_SUCCESS(Status)) {
    goto Exit;
  }
  Status = VidPnIface->pfnGetTopology(hVidPn, &hTopo, &TopoIface);
  if (!NT_SUCCESS(Status)) {
    goto Exit;
  }

  // 先过一遍拓扑，记下每个目标的路径来自哪个源与它的旋转：复制的一条路径报旋转支持位时要看另一条路径的旋转。
  RkgDispEnumPathRotations(TopoIface, hTopo, PathSrc, PathRot, PathScale);

  // 每条路径：先干活，再 AcquireNext + Release 当前（NO_MORE_ELEMENTS_IN_DATASET 是正常到头）。
  // 每条路径按自己目标的模式表建目标模式集；源有两条路径（复制）时，源模式集在第一条路径处理时一次算好
  // （两张目标表的并集里不超过共同上限、且对两个目标都可行的尺寸，已 pin 的目标按 pin 住的有效区核对），第二条路径
  // 不再重建。
  Status = TopoIface->pfnAcquireFirstPathInfo(hTopo, &pPath);
  while (Status == STATUS_SUCCESS && pPath != NULL) {
    SIZE_T FromSource = 0;
    ULONG  IsClone;
    ULONG  SrcIdx = 0;
    ULONG  UseSrc = 0;                     // 非 0 = 传 SrcModes[SrcIdx]（复制源的源模式集，两条路径都传）
    ULONG  SkipSource = 0;                 // 1 = 不动源模式集（复制源的第二条路径）
    ULONG  PartnerRot = 0;                 // 复制里另一条路径的旋转原值；0 = 不是复制
    uint32_t ScaleWinClass = RKG_DISP_SCALE_WIN_NONE;  // 路径的窗口类别，与 IsSupportedVidPn、提交同一个函数取

    IsClone = NT_SUCCESS(TopoIface->pfnGetNumPathsFromSource(hTopo, pPath->VidPnSourceId, &FromSource)) &&
              FromSource > 1;
    EdidCount = 0;
    ModeCount = RkgDispTargetModeTable(Dev->Disp, (ULONG)pPath->VidPnTargetId, Modes, RKG_DISP_MODE_MAX, &Signal,
                                       EdidModes, RKG_DISP_EDID_MAX_MODES, &EdidCount);
    if (IsClone && pPath->VidPnSourceId < RkgDispSourceCount(Dev->Disp)) {
      ULONG t;

      SrcIdx = (ULONG)pPath->VidPnSourceId;
      UseSrc = 1;
      if ((CloneSrcBuilt & RKG_DISP_PORT_BIT(SrcIdx)) != 0) {
        SkipSource = 1;
      } else {
        SrcModeCount[SrcIdx] = RkgDispEnumCloneSrcModes(Dev->Disp, SrcIdx, hVidPn, VidPnIface, PathScale,
                                                        SrcModes[SrcIdx], RKG_DISP_MODE_MAX);
        CloneSrcBuilt |= RKG_DISP_PORT_BIT(SrcIdx);
      }
      for (t = 0; t < RKG_DISP_TGT_COUNT; t++) {
        if (RkgDispTargetValid(Dev->Disp, t) && t != (ULONG)pPath->VidPnTargetId && PathSrc[t] == SrcIdx) {
          PartnerRot = PathRot[t];
        }
      }
    }
    if ((ULONG)pPath->VidPnTargetId < RKG_DISP_TGT_COUNT) {
      ScaleWinClass = RkgDispVidpnPathWinClass(Dev->Disp, (ULONG)pPath->VidPnTargetId);
    }
    // 模式表刚按这份 EDID 重建过，锁内复制一份能力（目标模式集按它填线路格式位）。没有 EDID 模式表
    // （EdidCount = 0，目标 0 退回接管模式）时不传，只报 RGB 8 位。
    // 目标 2（DP）另拷一份链路快照（可用通道数与速率、对端的 VSC 色度扩展能力）：线路格式位按 DP 的规则算，
    // 三个上限与 EDID 能力在同一把锁里取一次，一条路径的模式集因此不会用到两拍之间的值。
    RtlZeroMemory(&DpWire, sizeof(DpWire));
    DpWire.DeepColor  = Dev->Disp->DeepColor;
    DpWire.WireFormat = Dev->Disp->Output.WireFormat;
    DpWire.SetTimings = (uint32_t)RkgDispVidpnSetTimings(Dev->Disp);
    EdidInfoValid = 0;
    RkgLockAcquire(&Dev->Disp->Lock);
    if (EdidCount != 0) {
      if (Dev->Disp->Tgt[(ULONG)pPath->VidPnTargetId].EdidInfoValid != 0) {
        EdidInfo = Dev->Disp->Tgt[(ULONG)pPath->VidPnTargetId].EdidInfo;
        EdidInfoValid = 1;
      }
    }
    DpWire.Lanes      = (uint32_t)Dev->Disp->DpTgt.Dp.MaxLanes;
    DpWire.MaxRateKhz = (uint32_t)Dev->Disp->DpTgt.Dp.MaxRate;
    DpWire.VscOk      = (uint32_t)Dev->Disp->DpTgt.Dp.VscOk;
    RkgLockRelease(&Dev->Disp->Lock);
    DpWire.Info = (EdidInfoValid != 0) ? &EdidInfo : NULL;
    Status = RkgDispEnumOnePathModality(Dev->Disp, hVidPn, pEnumCofuncModality, pPath, VidPnIface, TopoIface, hTopo,
                                        Modes, ModeCount, &Signal, EdidModes, EdidCount,
                                        (uint32_t)pPath->VidPnTargetId,
                                        Dev->Disp->DeepColor, Dev->Disp->Output.WireFormat,
                                        (uint32_t)RkgDispVidpnSetTimings(Dev->Disp),
                                        (EdidInfoValid != 0) ? &EdidInfo : NULL,
                                        ((ULONG)pPath->VidPnTargetId == RKG_DISP_TGT_DP) ? &DpWire : NULL,
                                        ScaleWinClass,
                                        (UseSrc != 0) ? SrcModes[SrcIdx] : NULL,
                                        (UseSrc != 0) ? SrcModeCount[SrcIdx] : 0, SkipSource, PartnerRot);
    if (!NT_SUCCESS(Status)) {
      TopoIface->pfnReleasePathInfo(hTopo, pPath);
      break;
    }
    {
      NTSTATUS NextStatus = TopoIface->pfnAcquireNextPathInfo(hTopo, pPath, &pNext);

      TopoIface->pfnReleasePathInfo(hTopo, pPath);
      if (NextStatus == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) {   // 成功类码：按值判
        Status = STATUS_SUCCESS;
        break;
      }
      if (!NT_SUCCESS(NextStatus)) {
        Status = NextStatus;
        break;
      }
      pPath = pNext;
    }
  }
  if (Status == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) {   // 空拓扑的首路径枚举也回它：归一成 SUCCESS
    Status = STATUS_SUCCESS;
  }

Exit:
  GpuLog(NT_SUCCESS(Status) ? 'I' : 'E', RKG_DISP_LOG_VIDPN " enum cofunc: done, status 0x%08x", (ULONG)Status);
  return Status;
}

// ---- RecommendMonitorModes：按目标的模式表给监视器源模式集加模式 ----
// 单模式改为 Tgt[] 的模式表；第一个口只有接管时的一条，第二个口取 EDID。
// PASSIVE；不写硬件。

NTSTATUS APIENTRY
RkgDispRecommendMonitorModes (IN_CONST_HANDLE hAdapter,
                              IN_CONST_PDXGKARG_RECOMMENDMONITORMODES_CONST pRecommendMonitorModes)
{
  PGPU_DEVICE                               Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP                                 Disp;
  CONST DXGK_MONITORSOURCEMODESET_INTERFACE *pModeSet;
  RKG_DISP_MODE_DESC                        Modes[RKG_DISP_MODE_MAX];
  RKG_DISP_SIGNAL                           Signal;
  RKG_DISP_EDID_MODE                        EdidModes[RKG_DISP_EDID_MAX_MODES];
  ULONG                                     EdidCount = 0;
  ULONG                                     Target;
  ULONG                                     Count;
  ULONG                                     Added = 0;
  ULONG                                     i;
  NTSTATUS                                  Status = STATUS_SUCCESS;

  if (Dev == NULL || pRecommendMonitorModes == NULL || pRecommendMonitorModes->pMonitorSourceModeSetInterface == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_RECOMMENDMONITORMODES);
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " monitor modes: display disabled -> no mode");
    return STATUS_UNSUCCESSFUL;
  }
  Target = pRecommendMonitorModes->VideoPresentTargetId;
  if (Target >= RKG_DISP_TGT_COUNT || !RkgDispTargetValid(Disp, Target)) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " monitor modes: target %lu out of range (PortMask 0x%lx)", Target,
           Disp->PortMask);
    return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET;
  }
  // 每个目标（含复制里的目标 1）都报自己显示器模式表的监视器源模式集。
  Count = RkgDispTargetModeTable(Disp, Target, Modes, RKG_DISP_MODE_MAX, &Signal, EdidModes,
                                 RKG_DISP_EDID_MAX_MODES, &EdidCount);
  if (Count == 0) {
    // 目标 2 的模式集为空时，准确原因已由 RkgDispTargetModeTable 写过一次，这里只写状态名。
    if (Target == RKG_DISP_TGT_DP) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " monitor modes: target %lu has no mode (dp state: %s)", Target,
             RkgDispCalcDpTargetStateName(RkgDispCalcDpTargetState(Disp->PortMask, Disp->Tgt[RKG_DISP_TGT_DP].Connected)));
    } else {
      GpuLog('W', RKG_DISP_LOG_VIDPN " monitor modes: target %lu has no mode (EDID not read yet)", Target);
    }
    return STATUS_SUCCESS;
  }

  pModeSet = pRecommendMonitorModes->pMonitorSourceModeSetInterface;
  for (i = 0; i < Count; i++) {
    D3DKMDT_MONITOR_SOURCE_MODE *pMode = NULL;
    RKG_DISP_SIGNAL              Sig;

    Status = pModeSet->pfnCreateNewModeInfo(pRecommendMonitorModes->hMonitorSourceModeSet, &pMode);
    if (!NT_SUCCESS(Status)) {
      break;
    }
    // 与目标模式填同一组时序：两边对不上时系统会认为目标模式没有可用的监视器模式。
    // 有 EDID 模式表的目标：去重列表与目标模式同一条，按这条自己的时序与有理数刷新率报告。
    RkgDispModeSignalAt(&Signal, &Modes[i], EdidModes, EdidCount, i, &Sig);
    pMode->VideoSignalInfo.VideoStandard = D3DKMDT_VSS_OTHER;
    pMode->VideoSignalInfo.ActiveSize.cx = Modes[i].Width;
    pMode->VideoSignalInfo.ActiveSize.cy = Modes[i].Height;
    pMode->VideoSignalInfo.TotalSize.cx = Sig.HTotal;
    pMode->VideoSignalInfo.TotalSize.cy = Sig.VTotal;
    pMode->VideoSignalInfo.VSyncFreq.Numerator = Sig.VSyncNum;
    pMode->VideoSignalInfo.VSyncFreq.Denominator = Sig.VSyncDen;
    pMode->VideoSignalInfo.HSyncFreq.Numerator = Sig.HSyncHz;
    pMode->VideoSignalInfo.HSyncFreq.Denominator = 1;
    pMode->VideoSignalInfo.PixelRate = Sig.PixelRateHz;
    pMode->VideoSignalInfo.ScanLineOrdering = (Sig.Interlaced != 0)
                                                  ? D3DDDI_VSSLO_INTERLACED_UPPERFIELDFIRST
                                                  : D3DDDI_VSSLO_PROGRESSIVE;
    pMode->ColorBasis = D3DKMDT_CB_SRGB;
    pMode->ColorCoeffDynamicRanges.FirstChannel = 8;
    pMode->ColorCoeffDynamicRanges.SecondChannel = 8;
    pMode->ColorCoeffDynamicRanges.ThirdChannel = 8;
    pMode->ColorCoeffDynamicRanges.FourthChannel = 0;
    pMode->Origin = D3DKMDT_MCO_DRIVER;
    pMode->Preference = (i == 0) ? D3DKMDT_MP_PREFERRED : D3DKMDT_MP_NOTPREFERRED;

    Status = pModeSet->pfnAddMode(pRecommendMonitorModes->hMonitorSourceModeSet, pMode);
    if (!NT_SUCCESS(Status)) {
      // AddMode 没收下（含 ALREADY_IN_MODESET 0xC01E0314）都要 Release；已在本集的按成功跳过。
      pModeSet->pfnReleaseModeInfo(pRecommendMonitorModes->hMonitorSourceModeSet, pMode);
      if (Status == STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) {
        Status = STATUS_SUCCESS;
        continue;
      }
      break;
    }
    Added++;
  }

  GpuLog(NT_SUCCESS(Status) ? 'I' : 'E', RKG_DISP_LOG_VIDPN " monitor modes: target %lu added %lu of %lu (status 0x%08x)",
         Target, Added, Count, (ULONG)Status);
  return Status;
}

// ---- 每目标的可变刷新率链路能力 ----
// 输入：开关 Parameters\Vrr、本目标的链路类型（目标 0、1 是 HDMI，目标 2 是 DP）、DPCD 0x007 的 bit6（只有
// DP 目标有）与目标的 EDID 缓存；判定在纯函数 RkgVrrCalcCaps 里（次序与原因见 dispout_vrr.h）。系统在监视器
// 到达、EDID 更新与 DP 链路重建之后都会来问一次链路能力，所以重算挂在本 DDI：EDID 写缓存的三处
// （dispout_ddc.c、dispout_dptgt.c、dispout_hpd.c）都不在显示拓扑模块。
// 结论写进 Tgt[].VrrCaps 供引擎与翻页路径取用，变化时写一行（开关不为 1 时不写，日志与没有这个开关时相同）。
// PASSIVE；持 Disp->Lock 只读写本目标的字段，DPCD 的那个字节在锁外读（只在 PASSIVE 的检测里整块写，见
// 下面的说明），日志在锁外写。
static ULONG mgDispVrrSeen[RKG_DISP_TGT_COUNT];       // 1 = 这个目标已写过一次全行
static ULONG mgDispVrrLastKey[RKG_DISP_TGT_COUNT];    // 上次写全行时的结论（Capable 与原因码）

static ULONG
RkgDispVrrRefresh (PRKG_DISP Disp, ULONG Target)
{
  RKG_VRR_CAPS_IN    In;
  RKG_VRR_CAPS       Caps;
  RKG_VRR_EDID_RANGE Range;
  uint32_t           HfMin = 0;
  uint32_t           HfMax = 0;
  ULONG              MsaIgnore;
  ULONG              Key;
  PCSTR              LinkName;

  // DP 的 DPCD 字节由 RkgDpDetect 在 Dp->Lock 内整块写入、本函数只在 PASSIVE 读一个字节；不等锁：拿到的是
  // 同一次检测或上一次的结果，两者都只影响这一行的判定，下一次 UpdateMonitorLinkInfo 会重算。
  MsaIgnore = 0;
  if ((RkgDispCalcTgtIsHdmiPort(Target) == 0u) && (Disp->DpTgt.Dp.CapsValid != FALSE) &&
      (Disp->DpTgt.Dp.Caps.MsaTimingParIgnored != 0u)) {
    MsaIgnore = 1;
  }
  In.Switch    = RkgDispVrrSwitchValue();
  In.Link      = (RkgDispCalcTgtIsHdmiPort(Target) != 0u) ? RKG_VRR_LINK_HDMI : RKG_VRR_LINK_DP;
  In.MsaIgnore = MsaIgnore;

  // 读缓存、判定与发布在同一段锁里：结论与它依据的字节、DPCD 一一对应，读侧取到的不会是半套。
  RkgLockAcquire(&Disp->Lock);
  In.HasEdid = ((Disp->Tgt[Target].EdidValid != 0) && (Disp->Tgt[Target].EdidLen >= RKG_DISP_EDID_BLOCK_SIZE))
                   ? 1 : 0;
  (void)RkgVrrCalcEdidRange(Disp->Tgt[Target].Edid, Disp->Tgt[Target].EdidLen, &Range);
  (void)RkgVrrCalcHfVsdbVrr(Disp->Tgt[Target].Edid, Disp->Tgt[Target].EdidLen, &HfMin, &HfMax);
  In.Edid = Range;
  (void)RkgVrrCalcCaps(&In, &Caps);
  Disp->Tgt[Target].VrrCaps      = Caps;
  Disp->Tgt[Target].VrrCapsValid = 1;
  RkgLockRelease(&Disp->Lock);

  if (In.Switch != 1u) {
    return (ULONG)Caps.Capable;         // 开关 0：不写日志，能力位按 switch off 恒 0
  }

  Key = (Caps.Capable != 0u) ? 1u : 0u;
  Key |= Caps.Reason << 1;
  if ((mgDispVrrSeen[Target] != 0u) && (mgDispVrrLastKey[Target] == Key)) {
    return (ULONG)Caps.Capable;
  }
  mgDispVrrSeen[Target] = 1;
  mgDispVrrLastKey[Target] = Key;
  LinkName = (In.Link == RKG_VRR_LINK_DP) ? "dp" : "hdmi";
  GpuLog('I', "disp.vrr: target %lu variable refresh %s: %s (link %s, msa ignore %lu, edid %lu.%lu continuous %lu, "
         "range %lu-%lu Hz flags 0x%02lx, hf-vsdb vrr %lu-%lu)",
         Target, (Caps.Capable != 0u) ? "capable" : "not capable", RkgVrrCalcCapsReasonName(Caps.Reason), LinkName,
         MsaIgnore, (ULONG)Range.Major, (ULONG)Range.Minor, (ULONG)Range.Continuous, (ULONG)Range.MinHz,
         (ULONG)Range.MaxHz, (ULONG)Range.Flags, (ULONG)HfMin, (ULONG)HfMax);
  return (ULONG)Caps.Capable;
}

// 开关 HdrCaps = 1 时 UpdateMonitorLinkInfo 的能力位日志：同一目标同一结果只写全一次（目标、两个块
// 各自的判定与最终位值），之后只计数，结果变化时再写全；去重状态照 mgDispStimWire0Seen 一类的文件内
// 静态写法。开关不为 1 的路径不走这里，日志行与没有这个开关时逐字节相同。
static ULONG mgDispLinkCapsSeen[RKG_DISP_TGT_COUNT];   // 位图：bit n = 目标 n 已写过一次全行
static ULONG mgDispLinkCapsLast[RKG_DISP_TGT_COUNT];   // 上次写全时的能力位（bit8 = 带原因）
static ULONG mgDispLinkCapsCount[RKG_DISP_TGT_COUNT];  // 目标进开关路径的次数（含写全的那次）

static VOID
RkgDispLinkCapsLog (ULONG Target, ULONG Caps, const RKG_DISP_EDID_INFO *Info, ULONG Dithering, PCSTR Why)
{
  ULONG Key = Caps | ((Why != NULL) ? 0x100u : 0u);

  mgDispLinkCapsCount[Target]++;
  if ((mgDispLinkCapsSeen[Target] != 0) && (mgDispLinkCapsLast[Target] == Key)) {
    return;
  }
  mgDispLinkCapsSeen[Target] = 1;
  mgDispLinkCapsLast[Target] = Key;
  GpuLog('I', RKG_DISP_LOG_VIDPN " link info: target %lu caps 0x%x, stereo %s (stereo3d %u), wide color %s "
         "(colorimetry block %u: bt2020 %u xvycc %u), hdr %s (hdr static metadata block %u: st2084 %u hdr gamma %u), "
         "dithering rgb 8bpc %s%s%s (%lu so far)",
         Target, Caps,
         ((Caps & RKG_DISP_MLINK_CAP_STEREO) != 0) ? "yes" : "no", Info->Stereo3d,
         ((Caps & RKG_DISP_MLINK_CAP_WIDE_COLOR) != 0) ? "yes" : "no",
         Info->HasCtaColorimetry, Info->CtaBt2020, Info->CtaXvYcc,
         ((Caps & RKG_DISP_MLINK_CAP_HIGH_COLOR) != 0) ? "yes" : "no",
         Info->HasCtaHdrStatic, Info->CtaHdrSt2084, Info->CtaHdrGamma,
         (Dithering != 0) ? "supported" : "no",
         (Why != NULL) ? "; " : "", (Why != NULL) ? Why : "", mgDispLinkCapsCount[Target]);
}

// ---- UpdateMonitorLinkInfo：报监视器链路的静态能力 ----
// 没挂时 dxgkrnl 的缺省桩返回 STATUS_NOT_SUPPORTED；_UpdateLinkInfo 在监视器接口版本 >= 0x960 时不再容忍，
// 原样上交，DpiFdoCreateRelatedObjects 失败、适配器启动失败。
// 两个口都是没有 EDID 的外部 HDMI，能力缺省报 0（不声明立体、广色域、HDR 与可变刷新）；抖动支持按实际
// 做了的报（设模式时 RGB 8 位线路开预降位抖动，见下面 DitheringSupport 那一段）；
// UsageHints 是系统填的，保留不动。
// 开关 HdrCaps 恰为 1 且该目标有解析出的 EDID（Tgt[].EdidInfoValid）时，按色度数据块与
// HDR 静态元数据块报 Capabilities 的位 1（WideColorSpace）与位 2（HighColorSpace），判据是纯函数
// RkgDispCalcMonitorLinkCaps。开关按原值读、只有 1 生效（2 与其它值不报，口径照 dispout_core.c 的
// 启动日志）；开关不为 1 或无 EDID 时整字段保持清零，读数与日志和没有这个开关时逐项相同。系统把
// 位 1/位 2 当作高级颜色与 HDR 判定的驱动侧门槛，再与它自解显示器描述符的声明相与
// （docs/external/dxgkrnl/advanced-color.md）。
// 位 11（VariableRefresh）不看 HdrCaps：每次调用先按本目标的 EDID 缓存、DPCD 0x007 的 bit6 与开关
// Parameters\Vrr 重算一次链路能力（RkgDispVrrRefresh），Capable 时报这一位。开关 Vrr 不为 1 时这一位恒 0，
// 日志与没有这个开关时相同。
// PASSIVE；不写硬件；持锁只复制字段；不进 DDI 计数。

NTSTATUS APIENTRY
RkgDispUpdateMonitorLinkInfo (IN_CONST_HANDLE hAdapter,
                              INOUT_PDXGKARG_UPDATEMONITORLINKINFO pUpdateMonitorLinkInfo)
{
  PGPU_DEVICE        Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP          Disp;
  ULONG              Target;
  ULONG              Caps = 0;
  ULONG              LogEdid = 0;
  ULONG              Dithering = 0;
  PCSTR              CapsWhy = NULL;
  RKG_DISP_EDID_INFO EdidInfo;

  if (Dev == NULL || pUpdateMonitorLinkInfo == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Target = pUpdateMonitorLinkInfo->VideoPresentTargetId;
  if (Target >= RKG_DISP_TGT_COUNT) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " link info: target %lu out of range (0..%u)", Target,
           RKG_DISP_TGT_COUNT - 1);
    return STATUS_INVALID_PARAMETER;
  }
  // 上下文没建起来（RkgDispCreate 降级）时也报 0 能力：这里回错误只是把启动失败换到本函数，
  // 显示上下文缺失的后果由后面的 VidPn DDI 体现。
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " link info: target %lu without display context, caps 0", Target);
  } else if (!RkgDispTargetValid(Disp, Target)) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " link info: target %lu is not reported (PortMask 0x%lx)", Target, Disp->PortMask);
    return STATUS_INVALID_PARAMETER;
  }

  // 宁可少报也不声明做不到的能力：能力字段清零，系统据此不启用广色域、HDR 与 VRR。
  pUpdateMonitorLinkInfo->MonitorLinkInfo.Capabilities.Value = 0;
  // 持锁只拷一份 Tgt[].EdidInfo（本文件"持锁只拷字段"的惯例），判定位与日志都在锁外；EdidInfoValid = 0 时保持
  // 全 0（无 EDID，各项声明都不存在，能力 0）。Stereo 与 HDR 开关无关；位 1/位 2 仍只在 HdrCaps 恰为 1 时报。
  RtlZeroMemory(&EdidInfo, sizeof(EdidInfo));
  if (Disp != NULL && Disp->GpuDisplay != 0) {
    ULONG EdidValid;
    ULONG FirstPortModeset;
    ULONG VrrCapable;

    RkgLockAcquire(&Disp->Lock);
    EdidValid = Disp->Tgt[Target].EdidInfoValid;
    FirstPortModeset = Disp->FirstPortModeset;
    if (EdidValid != 0) {
      EdidInfo = Disp->Tgt[Target].EdidInfo;
    }
    RkgLockRelease(&Disp->Lock);
    // 可变刷新率的链路能力按本目标的 EDID 缓存、DPCD 与开关重算一次（见 RkgDispVrrRefresh），结论变化时写一行。
    VrrCapable = RkgDispVrrRefresh(Disp, Target);
    // 第一个口归固件时（FirstPortModeset = 0）驱动不访问它的控制器：帧封装、广色域、HDR 与可变刷新率都不报。
    // 日志写出原因；能力位保持 0，与没有 EDID 时同一个结果。
    if (Target == RKG_DISP_PORT0 && FirstPortModeset == 0) {
      Caps = 0;
      CapsWhy = "the first port is owned by firmware (FirstPortModeset 0), so stereo, wide color, hdr and variable "
                "refresh are not reported";
    } else {
      Caps = RkgDispCalcMonitorLinkCaps(&EdidInfo, VrrCapable);
      if (RkgDispCalcTgtIsHdmiPort(Target) == 0u) {
        Caps &= ~RKG_DISP_MLINK_CAP_STEREO;      // 帧封装只属 HDMI 口：DP 目标不报 Stereo
      }
      if (Disp->Output.HdrCaps != 1) {
        // 位 1 与位 2 是 HDR 开关管的两项；Stereo 与 VariableRefresh 不看这个开关。
        Caps &= ~(RKG_DISP_MLINK_CAP_WIDE_COLOR | RKG_DISP_MLINK_CAP_HIGH_COLOR);
      }
    }
    // 写回给系统：Stereo 是系统开放立体源模式的驱动侧门槛；位 1/位 2 是高级颜色与 HDR 的驱动侧门槛；
    // 位 11 是可变刷新率（系统的"可变刷新率"设置按它决定是否让应用按可变刷新率呈现）。
    pUpdateMonitorLinkInfo->MonitorLinkInfo.Capabilities.Value = Caps;
    LogEdid = 1;
  }

#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_4)
  // 抖动支持按实际做了的报：设模式时按线路格式写 DSP_CTRL 的预降位抖动，RGB 8 位线路置位，10 位以上与 YCbCr 线路
  // 清（RkgDispCalcVpDspCtrl，口径照厂商内核在设模式时按总线格式一次定 [参考: ext-src/rockchip-kernel-vop2/
  // rockchip_drm_vop2.c:11110-11151]），与查找表开不开无关。所以 RGB 编码报 8 bpc 一档，YCbCr 各档报 0。
  pUpdateMonitorLinkInfo->MonitorLinkInfo.DitheringSupport.Value = 0;
  if (Disp != NULL && Disp->GpuDisplay != 0) {
    pUpdateMonitorLinkInfo->MonitorLinkInfo.DitheringSupport.Rgb = D3DKMDT_BITS_PER_COMPONENT_08;
  }
  Dithering = (pUpdateMonitorLinkInfo->MonitorLinkInfo.DitheringSupport.Rgb != 0) ? 1 : 0;
  if (LogEdid != 0) {
    RkgDispLinkCapsLog(Target, Caps, &EdidInfo, Dithering, CapsWhy);
  } else {
    GpuLog('I', RKG_DISP_LOG_VIDPN " link info: target %lu caps 0, dithering rgb 8bpc %s", Target,
           (Dithering != 0) ? "supported" : "no");
  }
#else
  if (LogEdid != 0) {
    RkgDispLinkCapsLog(Target, Caps, &EdidInfo, 0, CapsWhy);
  } else {
    GpuLog('I', RKG_DISP_LOG_VIDPN " link info: target %lu caps 0", Target);
  }
#endif
  return STATUS_SUCCESS;
}

// ---- ControlModeBehavior：模式行为请求（两级构建都登记，槽位在 WDDM 2.1 的块里） --------------------------------------
// 系统在适配器启动（DXGADAPTER::Initialize）与翻页历史回调（LogActivePathPresentHistoryCallback）各调一次
// （docs/external/dxgkrnl/other.md 的缺省桩表：不挂时桩返回 0xC00000BB，前者返回 void、后者失败即跳过，两处都
// 容忍）。PASSIVE。判定与原因名在 dispout_calc.c 的 RkgDispCalcModeBehaviorAnswer /
// RkgDispCalcModeBehaviorWhyName：PrioritizeHDR 按开关 HdrCaps 如实回答，ColorimetricControl 恒报不满足
// （系统下发校准色度的 DxgkDdiSetTargetAdjustedColorimetry 没挂）。两位都回答，恒返回 STATUS_SUCCESS。
// 每次调用记一行 I（请求的两位、满足与不满足两个结果、原因的字段与取值、调用次数）；请求与结果都与上一次
// 相同时不再写行、只加计数——翻页历史回调多久调一次没有查到，逐次日志可能把日志刷满。参数为空时返回
// STATUS_INVALID_PARAMETER，哪个参数为空写一行 W，同一原因只写第一次。不进 DDI 计数。
static ULONG mgDispBehaviorSeen;                        // 0 = 还没写过一次全行
static ULONG mgDispBehaviorLastReq;                     // 上一次写全行时的请求
static ULONG mgDispBehaviorLastSat;                     // 上一次写全行时的满足结果
static ULONG mgDispBehaviorLastNot;                     // 上一次写全行时的不满足结果
static ULONG mgDispBehaviorCount;                       // 进本 DDI 的总次数（含只计数的调用）
static ULONG mgDispBehaviorNullSeen;                    // 位图：bit0 = 适配器句柄空、bit1 = 出参结构空
static ULONG mgDispBehaviorNullCount[2];                // 两个空参数原因各自的总次数

static VOID
RkgDispBehaviorNullNote (_In_ ULONG Reason)
{
  mgDispBehaviorNullCount[Reason]++;
  if ((mgDispBehaviorNullSeen & (1u << Reason)) != 0u) {
    return;
  }
  mgDispBehaviorNullSeen |= 1u << Reason;
  GpuLog('W', RKG_DISP_LOG_VIDPN " mode behavior: %s is NULL -> STATUS_INVALID_PARAMETER (%lu so far)",
         (Reason == 0u) ? "the adapter handle" : "the behavior argument", mgDispBehaviorNullCount[Reason]);
}

NTSTATUS APIENTRY
RkgDispControlModeBehavior (IN_CONST_HANDLE hAdapter,
                            INOUT_PDXGKARG_CONTROLMODEBEHAVIOR pControlModeBehaviorArg)
{
  PGPU_DEVICE       Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP         Disp;
  ULONG             Request;
  ULONG             GpuDisplay = 0;
  ULONG             HdrCaps = 0;
  uint32_t          Satisfied = 0;
  uint32_t          NotSatisfied = 0;
  uint32_t          WhyHdr = 0;
  uint32_t          WhyColor = 0;

  if (Dev == NULL) {
    RkgDispBehaviorNullNote(0);
    return STATUS_INVALID_PARAMETER;
  }
  if (pControlModeBehaviorArg == NULL) {
    RkgDispBehaviorNullNote(1);
    return STATUS_INVALID_PARAMETER;
  }

  // 开关值在建立上下文时读一次后不再改，锁外读安全；显示上下文不在（RkgDispCreate 降级）时按"两位都没有"答。
  Disp = Dev->Disp;
  if (Disp != NULL) {
    GpuDisplay = Disp->GpuDisplay;
    HdrCaps = Disp->Output.HdrCaps;
  }
  Request = pControlModeBehaviorArg->Request.Value;
  RkgDispCalcModeBehaviorAnswer(Request, (GpuDisplay != 0) ? 1u : 0u, HdrCaps, &Satisfied, &NotSatisfied,
                                &WhyHdr, &WhyColor);
  pControlModeBehaviorArg->Satisfied.Value = Satisfied;
  pControlModeBehaviorArg->NotSatisfied.Value = NotSatisfied;

  mgDispBehaviorCount++;
  if (mgDispBehaviorSeen != 0 && mgDispBehaviorLastReq == Request &&
      mgDispBehaviorLastSat == Satisfied && mgDispBehaviorLastNot == NotSatisfied) {
    return STATUS_SUCCESS;
  }
  mgDispBehaviorSeen = 1;
  mgDispBehaviorLastReq = Request;
  mgDispBehaviorLastSat = Satisfied;
  mgDispBehaviorLastNot = NotSatisfied;
  GpuLog('I', RKG_DISP_LOG_VIDPN " mode behavior: request 0x%08x (prioritize hdr %lu, colorimetric control %lu) -> "
         "satisfied 0x%08x not satisfied 0x%08x (hdr caps %lu, gpu display %lu; prioritize hdr %s; "
         "colorimetric control %s) (%lu so far)", Request, Request & 1u, (Request >> 1) & 1u, Satisfied, NotSatisfied,
         HdrCaps, GpuDisplay,
         ((Request & 0x1u) != 0u) ? RkgDispCalcModeBehaviorWhyName(WhyHdr) : "not requested",
         ((Request & 0x2u) != 0u) ? RkgDispCalcModeBehaviorWhyName(WhyColor) : "not requested",
         mgDispBehaviorCount);
  return STATUS_SUCCESS;
}

// ---- CommitVidPn：记账版 ----
// 校验骨架按两源改写：通过后按源记模式、行距、格式、旋转与可见，
// 不重映射、不清屏、不写硬件。失败契约：任一处不合格都不改现有记录，回普通
// 错误码（绝不用 STATUS_GRAPHICS_STALE_MODESET）；AffectedVidPnSourceId = ID_ALL 时整张 VidPn 是
// 单事务，先全部校验、后全部写入。PASSIVE；持 Disp->Lock 只拷贝字段，不分配内存、不读写寄存器。

typedef struct _RKG_DISP_COMMIT_ONE {
  ULONG         Valid;      // 1 = 本源要更新记账（0 = 没 pinned 模式，整源不动）
  ULONG         HasMode;    // 1 = Mode 有效
  ULONG         Visible;    // 1 = 本源在新拓扑里有模式（日志用；源可见性只记在 RKG_DISP.SrcHidden，提交不改它）
  ULONG         Seq;        // 这次提交之后本源的 CommitSeq（日志用）
  ULONG         TargetMask; // 本源接到的目标位图（bit0 端口 0、bit1 端口 1）
  ULONG         Off;        // 1 = 新拓扑里没有本源，按关源处理
  ULONG         PathStatus; // 取路径数回的状态（关源那一行用）
  ULONG         OldMask;    // 写入前记录里的目标位图（关源那一行用）
  RKG_DISP_SIGNAL_KEY TgtKey[RKG_DISP_TGT_COUNT];   // 本源接到的每个目标上钉住目标模式的整组时序，按目标号存；
                                                   // 全 0 = 目标模式没 pin，或本源的路径不接这个目标
  uint32_t            TgtScan[RKG_DISP_TGT_COUNT];  // 同一目标上钉住目标模式的扫描顺序（D3DDDI_VSSLO_*）
  RKG_DISP_EDID_MODE  TgtMode[RKG_DISP_TGT_COUNT];  // 在该目标报告给系统的去重列表里与 TgtKey 精确对上的那一条
  ULONG               TgtModeOk[RKG_DISP_TGT_COUNT]; // 1 = TgtMode 有效（有 EDID 模式表且钉住了目标模式）
  ULONG         PrimaryTgt; // 主路径的目标（ImportanceOrdinal 最小，相同时目标号小；
                            // RKG_DISP_FEED_NONE = 本源没有路径）
  // 每条路径钉住的目标模式（有效区）与实际执行的缩放、缩放计划。目标模式没 pin 时宽高为 0。
  // 第二个口挑模式按 TgtW/TgtH，绑定窗口按 TgtPlan 与 Mode 的源宽高。
  ULONG         TgtW[RKG_DISP_TGT_COUNT];
  ULONG         TgtH[RKG_DISP_TGT_COUNT];
  ULONG         TgtScaling[RKG_DISP_TGT_COUNT];          // RKG_DISP_SCALE_IDENTITY..ARCENTEREDMAX；0 = 没有这条路径
  RKG_DISP_SCALE_PLAN TgtPlan[RKG_DISP_TGT_COUNT];       // 实际执行的缩放计划，日志与绑定用
  RKG_DISP_MODE Mode;       // 提交模式（宽、高、行距、格式、旋转）；格式是扫描格式（RkgDispCalcCommitScanFormat）
  ULONG         PinnedFormat; // 系统 pin 的源模式像素格式原值（HDR 源模式是 31，Mode.Format 记 21）；只用于日志
  ULONG         PinnedType;   // 系统 pin 的源模式 Type 原值
  ULONG         Stereo;       // 1 = 这次收下的源模式是 D3DKMDT_RMT_GRAPHICS_STEREO
  ULONG         OldStereo;    // 写入前 Src[Stereo] 的值（进出立体日志用）
  ULONG         StereoChanged; // 1 = 这次提交改了本源的立体状态
} RKG_DISP_COMMIT_ONE, *PRKG_DISP_COMMIT_ONE;

C_ASSERT(RKG_DISP_STATUS_SOURCE_NOT_IN_TOPOLOGY == (ULONG)STATUS_GRAPHICS_SOURCE_NOT_IN_TOPOLOGY);
C_ASSERT(RKG_DISP_ID_ALL == (uint32_t)D3DDDI_ID_ALL);
C_ASSERT(RKG_DISP_RMT_UNINITIALIZED == (uint32_t)D3DKMDT_RMT_UNINITIALIZED);
C_ASSERT(RKG_DISP_RMT_GRAPHICS == (uint32_t)D3DKMDT_RMT_GRAPHICS);
C_ASSERT(RKG_DISP_RMT_TEXT == (uint32_t)D3DKMDT_RMT_TEXT);
C_ASSERT(RKG_DISP_RMT_GRAPHICS_STEREO == (uint32_t)D3DKMDT_RMT_GRAPHICS_STEREO);
C_ASSERT(RKG_DISP_RMT_GRAPHICS_STEREO_ADVANCED == (uint32_t)D3DKMDT_RMT_GRAPHICS_STEREO_ADVANCED_SCAN);

// 目标的连接态，与 QueryChildStatus 同口径：UID 0 经 RkgDispPort0Connected（Port0Hotplug = 1 时取
// 去抖后的值，否则恒连接）；UID 1 取 HPD 去抖后的值。
// Tgt[].Connected 是单个对齐的 ULONG，HPD 线程写、这里读，不需要锁。
static BOOLEAN
RkgDispCommitTargetConnected (PRKG_DISP Disp, ULONG Target)
{
  if (Target == RKG_DISP_PORT0) {
    return RkgDispPort0Connected(Disp);
  }
  if (Target >= RKG_DISP_TGT_COUNT) {
    return FALSE;
  }
  return (Disp->Tgt[Target].Connected != 0) ? TRUE : FALSE;
}

// 源模式校验：只认平面图形、SCRGB、直接访问与 32 位像素。扫描路径按 32 位算行距，格式不对就整条拒绝。
// 与旧路径的差别：不再要求与接管模式全等——第一个口也要能换模式。
// 像素格式按 RkgDispCalcCommitSourceFormatOk 判：21、22 恒收；HDR 源模式的 31 只在报它的那组开关（HdrCaps = 1、
// SetTimings 非 0）下收；开关不满足时拒绝，拒绝行写出源号与两个开关的取值（HdrCaps 是有效值：开关为 1 而新入口
// 没挂时是 0）。其余格式拒绝时写"不是 32 位"一行。Source 只用于日志；Where 是调用的场合（"commit" 或 "is supported"），
// 作拒绝行的开头。每类拒绝写源号、字段、原值与状态码，同一类只写第一次，之后计进 IsSupportedVidPn 结束行的拒因合计。
static NTSTATUS
RkgDispCommitSourceModeValid (PRKG_DISP Disp, ULONG Source, CONST D3DKMDT_VIDPN_SOURCE_MODE *pMode, PCSTR Where)
{
  RKG_DISP_MODE_DESC Desc;
  uint32_t           Fmt = (uint32_t)pMode->Format.Graphics.PixelFormat;
  const NTSTATUS     Rej = STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE_MODE;

  if (RkgDispCalcCommitSourceTypeOk((uint32_t)pMode->Type) == 0u) {
    if (RkgDispRejectFirst(RKG_DISP_REJECT_SRC_TYPE)) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " %s: source %lu pinned source mode Type = %lu (%s) is neither "
             "D3DKMDT_RMT_GRAPHICS (%lu) nor D3DKMDT_RMT_GRAPHICS_STEREO (%lu): source mode rejected (status "
             "0x%08x; later ones of this reason are only counted)", Where, Source, (ULONG)pMode->Type,
             RkgDispCalcS3dSourceTypeName((uint32_t)pMode->Type), (ULONG)D3DKMDT_RMT_GRAPHICS,
             (ULONG)D3DKMDT_RMT_GRAPHICS_STEREO, (ULONG)Rej);
    }
    return Rej;
  }
  if (pMode->Format.Graphics.ColorBasis != D3DKMDT_CB_SCRGB &&
      pMode->Format.Graphics.ColorBasis != D3DKMDT_CB_UNINITIALIZED) {
    if (RkgDispRejectFirst(RKG_DISP_REJECT_SRC_COLOR)) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " %s: source %lu pinned source mode ColorBasis = %lu is neither D3DKMDT_CB_SCRGB "
             "(%lu) nor uninitialized (%lu): source mode rejected (status 0x%08x; later ones of this reason are only "
             "counted)", Where, Source, (ULONG)pMode->Format.Graphics.ColorBasis, (ULONG)D3DKMDT_CB_SCRGB,
             (ULONG)D3DKMDT_CB_UNINITIALIZED, (ULONG)Rej);
    }
    return Rej;
  }
  if (pMode->Format.Graphics.PixelValueAccessMode != D3DKMDT_PVAM_DIRECT) {
    if (RkgDispRejectFirst(RKG_DISP_REJECT_SRC_ACCESS)) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " %s: source %lu pinned source mode PixelValueAccessMode = %lu is not "
             "D3DKMDT_PVAM_DIRECT (%lu): source mode rejected (status 0x%08x; later ones of this reason are only "
             "counted)", Where, Source, (ULONG)pMode->Format.Graphics.PixelValueAccessMode, (ULONG)D3DKMDT_PVAM_DIRECT,
             (ULONG)Rej);
    }
    return Rej;
  }
  if (RkgDispCalcCommitSourceFormatOk(Fmt, (uint32_t)Disp->Output.HdrCaps, (uint32_t)RkgDispVidpnSetTimings(Disp)) == 0u) {
    if (!RkgDispRejectFirst(RKG_DISP_REJECT_SRC_FORMAT)) {
      return Rej;
    }
    if (Fmt == RKG_DISP_FMT_A2B10G10R10) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " %s: source %lu pixel format %lu (10-bit hdr source mode) needs HdrCaps 1 "
             "and SetTimings 1 (effective HdrCaps %lu, SetTimings %lu): source mode rejected (status 0x%08x; later "
             "ones of this reason are only counted)", Where, Source, (ULONG)Fmt, (ULONG)Disp->Output.HdrCaps,
             (ULONG)RkgDispVidpnSetTimings(Disp), (ULONG)Rej);
    } else {
      GpuLog('W', RKG_DISP_LOG_VIDPN " %s: source %lu pixel format %lu is not 32 bpp: source mode rejected (status "
             "0x%08x; later ones of this reason are only counted)", Where, Source, (ULONG)Fmt, (ULONG)Rej);
    }
    return Rej;
  }
  Desc.Width = pMode->Format.Graphics.PrimSurfSize.cx;
  Desc.Height = pMode->Format.Graphics.PrimSurfSize.cy;
  Desc.Pitch = pMode->Format.Graphics.Stride;
  Desc.Format = Fmt;
  if (RkgDispCalcModeValid(&Desc) == 0) {
    if (RkgDispRejectFirst(RKG_DISP_REJECT_SRC_SIZE)) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " %s: source %lu mode %lux%lu stride %lu is invalid: source mode rejected (status "
             "0x%08x; later ones of this reason are only counted)", Where, Source, Desc.Width, Desc.Height, Desc.Pitch,
             (ULONG)Rej);
    }
    return Rej;
  }
  return STATUS_SUCCESS;
}

// 一条路径上的旋转与目标有效区。源模式要等取得 pinned 源模式才核，因此先按路径记下来。
typedef struct _RKG_DISP_COMMIT_PATH {
  ULONG    TargetId;      // 这条路径的目标（缩放核对按目标号判 Identity）
  uint32_t Rotation;      // 路径的 ContentTransformation.Rotation 原值
  uint32_t Degrees;       // 换成角度后的值
  ULONG    Scaling;       // 路径的 ContentTransformation.Scaling 原值
  ULONG    TgtWidth;      // 目标模式的有效宽；0 = 没有 pinned 目标模式，不核
  ULONG    TgtHeight;
  ULONG    UseScaling;    // 提交时实际执行的缩放（RKG_DISP_SCALE_*；0 = 这条路径没 pin 目标模式）
} RKG_DISP_COMMIT_PATH, *PRKG_DISP_COMMIT_PATH;

// 一条路径上目标的有效区（pinned 目标模式的 ActiveSize）与这条目标模式的整组时序（*Key：有效区、总尺寸、像素时钟与
// VSyncFreq 原值，行频四舍五入）。返回 FALSE = 没有 pinned 目标模式（不核尺寸，*Key 与 *ScanOrdering 清 0）。
// Key 与 ScanOrdering 可空。ScanOrdering 是 VideoSignalInfo 的 ScanLineOrdering 原值（D3DDDI_VSSLO_*），提交时
// 与模式表里的隔行位一起决定匹配哪一条（RkgDispCalcModeMatch）。
static BOOLEAN
RkgDispCommitTargetActiveSize (D3DKMDT_HVIDPN hVidPn, CONST DXGK_VIDPN_INTERFACE *pVidPnIface, ULONG TargetId,
                               ULONG *Width, ULONG *Height, RKG_DISP_SIGNAL_KEY *Key, uint32_t *ScanOrdering)
{
  CONST DXGK_VIDPNTARGETMODESET_INTERFACE *pSetIface = NULL;
  CONST D3DKMDT_VIDPN_TARGET_MODE        *pPinned = NULL;
  D3DKMDT_HVIDPNTARGETMODESET             hSet = 0;
  NTSTATUS                                Status;
  BOOLEAN                                 Got = FALSE;

  if (Key != NULL) {
    RtlZeroMemory(Key, sizeof(*Key));
  }
  if (ScanOrdering != NULL) {
    *ScanOrdering = 0u;
  }
  Status = pVidPnIface->pfnAcquireTargetModeSet(hVidPn, TargetId, &hSet, &pSetIface);
  if (!NT_SUCCESS(Status) || pSetIface == NULL) {
    return FALSE;
  }
  Status = pSetIface->pfnAcquirePinnedModeInfo(hSet, &pPinned);
  if (NT_SUCCESS(Status) && pPinned != NULL) {
    *Width = pPinned->VideoSignalInfo.ActiveSize.cx;
    *Height = pPinned->VideoSignalInfo.ActiveSize.cy;
    if (Key != NULL) {
      CONST D3DKMDT_VIDEO_SIGNAL_INFO *Vsi = &pPinned->VideoSignalInfo;

      Key->Width = (uint32_t)Vsi->ActiveSize.cx;
      Key->Height = (uint32_t)Vsi->ActiveSize.cy;
      Key->HTotal = (uint32_t)Vsi->TotalSize.cx;
      Key->VTotal = (uint32_t)Vsi->TotalSize.cy;
      Key->PixelRateHz = (uint32_t)Vsi->PixelRate;
      Key->VSyncNum = (uint32_t)Vsi->VSyncFreq.Numerator;
      Key->VSyncDen = (uint32_t)Vsi->VSyncFreq.Denominator;
      Key->HSyncHz = (Vsi->HSyncFreq.Denominator != 0)
                         ? (uint32_t)(((ULONG64)Vsi->HSyncFreq.Numerator + Vsi->HSyncFreq.Denominator / 2u) /
                                      Vsi->HSyncFreq.Denominator)
                         : 0u;
    }
    if (ScanOrdering != NULL) {
      *ScanOrdering = (uint32_t)pPinned->VideoSignalInfo.ScanLineOrdering;
    }
    Got = TRUE;
    pSetIface->pfnReleaseModeInfo(hSet, pPinned);
  }
  pVidPnIface->pfnReleaseTargetModeSet(hVidPn, hSet);   // 成败都配对 Release
  return Got;
}

// 实际执行的缩放值的英文名（提交日志用）。不认识的值返回 "unknown"。
static const char *
RkgDispCommitScaleName (ULONG Scaling)
{
  switch (Scaling) {
    case RKG_DISP_SCALE_IDENTITY:
      return "identity";
    case RKG_DISP_SCALE_CENTERED:
      return "centered";
    case RKG_DISP_SCALE_STRETCHED:
      return "stretched";
    case RKG_DISP_SCALE_ARCENTEREDMAX:
      return "aspect";
    default:
      return "unknown";
  }
}

// 单源校验并填记账值。路径逐条查字段与连接态，模式取 pinned 源模式；没有 pinned 模式时 Plan->Valid = 0
// （与旧路径“没有 pinned 模式 = 无事可 commit”同义）。路径上的旋转先记下来，取到 pinned 源模式后
// 按旋转对换源宽高再与目标有效区核对（转 90/270 的主表面是竖的），不符就整源拒绝、现有记录不动。
static NTSTATUS
RkgDispCommitPlanSource (PRKG_DISP Disp, D3DKMDT_HVIDPN hVidPn, ULONG SourceId,
                         CONST DXGK_VIDPN_INTERFACE *pVidPnIface,
                         CONST DXGK_VIDPNTOPOLOGY_INTERFACE *pTopoIface, D3DKMDT_HVIDPNTOPOLOGY hTopo,
                         BOOLEAN EnforceConnected, PRKG_DISP_COMMIT_ONE Plan)
{
  CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *pSrcSetIface = NULL;
  CONST D3DKMDT_VIDPN_SOURCE_MODE        *pPinned = NULL;
  RKG_DISP_COMMIT_PATH                    Paths[RKG_DISP_TGT_COUNT];
  D3DKMDT_HVIDPNSOURCEMODESET             hSrcSet = 0;
  SIZE_T                                  NumPaths = 0;
  SIZE_T                                  PathCount = 0;
  SIZE_T                                  i;
  uint32_t                                PathImp[RKG_DISP_TGT_COUNT];   // 各路径的 ImportanceOrdinal
  uint32_t                                PathTgt[RKG_DISP_TGT_COUNT];   // 与 PathImp 成对的目标号
  uint32_t                                ImpCount = 0u;
  NTSTATUS                                Status;

  RtlZeroMemory(Paths, sizeof(Paths));
  Plan->TargetMask = 0;
  Plan->PrimaryTgt = RKG_DISP_FEED_NONE;
  RtlZeroMemory(Plan->TgtKey, sizeof(Plan->TgtKey));   // 在路径循环里按每个目标钉住的目标模式填
  RtlZeroMemory(Plan->TgtScan, sizeof(Plan->TgtScan));
  RtlZeroMemory(Plan->TgtMode, sizeof(Plan->TgtMode));
  RtlZeroMemory(Plan->TgtModeOk, sizeof(Plan->TgtModeOk));
  RtlZeroMemory(Plan->TgtW, sizeof(Plan->TgtW));
  RtlZeroMemory(Plan->TgtH, sizeof(Plan->TgtH));
  RtlZeroMemory(Plan->TgtScaling, sizeof(Plan->TgtScaling));
  RtlZeroMemory(Plan->TgtPlan, sizeof(Plan->TgtPlan));
  Status = pTopoIface->pfnGetNumPathsFromSource(hTopo, SourceId, &NumPaths);
  // 系统单独提交“去掉某个源”时，新拓扑里没有这个源，这里回 SOURCE_NOT_IN_TOPOLOGY。按关源处理：
  // 不可见、目标位图 0，模式留最近一次。硬件照旧跟着记录走，见 Commit 末尾。
  switch (RkgDispCalcCommitSource((uint32_t)Status, (uint64_t)NumPaths)) {
    case RKG_DISP_COMMIT_SRC_FAIL:
      GpuLog('W', RKG_DISP_LOG_VIDPN " commit: source %lu path count failed (status 0x%08x)", SourceId,
             (ULONG)Status);
      return Status;
    case RKG_DISP_COMMIT_SRC_OFF:
      Plan->Valid = 1;
      Plan->Visible = 0;
      Plan->Off = 1;
      Plan->Stereo = 0;                        // 新拓扑里没有本源：立体输出同时结束
      Plan->PathStatus = (ULONG)Status;
      return STATUS_SUCCESS;
    default:
      break;
  }
  for (i = 0; i < NumPaths; i++) {
    D3DDDI_VIDEO_PRESENT_TARGET_ID    TargetId = D3DDDI_ID_UNINITIALIZED;
    CONST D3DKMDT_VIDPN_PRESENT_PATH *pPath = NULL;
    uint32_t                          Rotation = 0;
    uint32_t                          Degrees = 0;
    ULONG                             Scaling = 0;   // 这条路径的缩放原值
    ULONG                             Imp = 0;   // 这条路径的 ImportanceOrdinal

    Status = pTopoIface->pfnEnumPathTargetsFromSource(hTopo, SourceId, i, &TargetId);
    if (!NT_SUCCESS(Status)) {
      return Status;
    }
    Status = pTopoIface->pfnAcquirePathInfo(hTopo, SourceId, TargetId, &pPath);
    if (!NT_SUCCESS(Status)) {
      return Status;
    }
    Status = RkgDispVidpnPathFieldsValid("commit", pPath, RkgDispSourceCount(Disp), Disp->Color.Ctm.Enable, &Degrees);
    if (NT_SUCCESS(Status) && !RkgDispTargetValid(Disp, (ULONG)TargetId)) {
      Status = STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET;
      RkgDispLogReject("commit", RKG_DISP_REJECT_TARGET, SourceId, TargetId, TargetId, Status);
    }
    if (NT_SUCCESS(Status)) {
      Rotation = (uint32_t)pPath->ContentTransformation.Rotation;   // Release 之后不能再读 pPath
      Scaling = (ULONG)pPath->ContentTransformation.Scaling;
      Imp = (ULONG)pPath->ImportanceOrdinal;
    }
    if (NT_SUCCESS(Status) && EnforceConnected && !RkgDispCommitTargetConnected(Disp, TargetId)) {
      // MCC_ENFORCE 且目标没接显示器：契约要求保持当前 VidPn 生效并回 INVALID_VIDPN_TOPOLOGY
      GpuLog('W', RKG_DISP_LOG_VIDPN " commit: source %lu -> target %lu is not connected, rejected", SourceId,
             TargetId);
      Status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    }
    pTopoIface->pfnReleasePathInfo(hTopo, pPath);
    if (!NT_SUCCESS(Status)) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " commit: path %lu->%lu invalid (status 0x%08x)", SourceId, TargetId,
             (ULONG)Status);
      return Status;
    }
    if (PathCount < RKG_DISP_TGT_COUNT) {
      ULONG               TgtW = 0;
      ULONG               TgtH = 0;
      uint32_t            TgtScan = 0;
      RKG_DISP_SIGNAL_KEY TgtKey;

      Paths[PathCount].TargetId = (ULONG)TargetId;
      Paths[PathCount].Rotation = Rotation;
      Paths[PathCount].Degrees = Degrees;
      Paths[PathCount].Scaling = Scaling;
      // 目标有效区从 hVidPn 重新取（pPath 已释放）；取不到时宽高保持 0，这条路径不核尺寸。
      (void)RkgDispCommitTargetActiveSize(hVidPn, pVidPnIface, TargetId, &TgtW, &TgtH, &TgtKey, &TgtScan);
      // 扫描顺序只收逐行与隔行上场优先：别的值没有可写的时序，整源拒绝（与目标模式对不上同一类失败）。
      if (TgtW != 0 && TgtH != 0 && !RkgDispVidpnScanOrderOk("commit", SourceId, (ULONG)TargetId, TgtScan)) {
        Plan->HasMode = 0;
        return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
      }
      Paths[PathCount].TgtWidth = TgtW;
      Paths[PathCount].TgtHeight = TgtH;
      // 记下这个目标钉住目标模式的整组时序，后面在该目标报告给系统的模式表里精确找那一条。
      if (TargetId < RKG_DISP_TGT_COUNT) {
        Plan->TgtKey[TargetId] = TgtKey;
        Plan->TgtScan[TargetId] = TgtScan;
        Plan->TgtW[TargetId] = TgtW;
        Plan->TgtH[TargetId] = TgtH;
      }
      PathCount++;
    }
    // 记下本源接到哪些目标。源 0 同时接目标 0、1 就是复制模式；这个位图在 Commit 的硬件
    // 动作里区分"复制"与"扩展"（扩展是源 1 接目标 1）。
    if (TargetId < RKG_DISP_TGT_COUNT) {
      Plan->TargetMask |= (ULONG)RKG_DISP_PORT_BIT(TargetId);
    }
    if (TargetId < RKG_DISP_TGT_COUNT && ImpCount < RKG_DISP_TGT_COUNT) {
      PathImp[ImpCount] = (uint32_t)Imp;
      PathTgt[ImpCount] = (uint32_t)TargetId;
      ImpCount++;
    }
  }

  // 主路径 = ImportanceOrdinal 最小的路径，相同时取目标号小的；DescribeAllocation 的刷新率按主路径目标报。
  Plan->PrimaryTgt = (ULONG)RkgDispCalcPrimaryTarget(PathImp, PathTgt, ImpCount);
  Plan->Valid = 1;
  Plan->Visible = 1;

  Status = pVidPnIface->pfnAcquireSourceModeSet(hVidPn, SourceId, &hSrcSet, &pSrcSetIface);
  if (!NT_SUCCESS(Status)) {
    return Status;                           // 源 id 越界在这里拿到 INVALID_VIDEO_PRESENT_SOURCE
  }
  Status = pSrcSetIface->pfnAcquirePinnedModeInfo(hSrcSet, &pPinned);
  if (Status == STATUS_GRAPHICS_MODE_NOT_PINNED || (NT_SUCCESS(Status) && pPinned == NULL)) {
    pVidPnIface->pfnReleaseSourceModeSet(hVidPn, hSrcSet);
    Plan->Valid = 0;
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: source %lu has %Iu path(s) but no pinned mode, nothing recorded",
           SourceId, NumPaths);
    return STATUS_SUCCESS;
  }
  if (!NT_SUCCESS(Status)) {
    pVidPnIface->pfnReleaseSourceModeSet(hVidPn, hSrcSet);
    return Status;
  }
  Status = RkgDispCommitSourceModeValid(Disp, (ULONG)SourceId, pPinned, "commit");
  if (NT_SUCCESS(Status)) {
    Plan->HasMode = 1;
    Plan->Mode.Width = pPinned->Format.Graphics.PrimSurfSize.cx;
    Plan->Mode.Height = pPinned->Format.Graphics.PrimSurfSize.cy;
    Plan->Mode.Pitch = pPinned->Format.Graphics.Stride;
    // 10 位 HDR 源模式（31）按 21 记：提交模式在扫描路径上只给几何与行距，像素格式取每帧的分配记录
    // （RkgDispCalcCommitScanFormat）。系统 pin 的原值另记一份，只用于提交日志。
    Plan->PinnedFormat = (ULONG)pPinned->Format.Graphics.PixelFormat;
    Plan->PinnedType = (ULONG)pPinned->Type;
    Plan->Stereo = (pPinned->Type == D3DKMDT_RMT_GRAPHICS_STEREO) ? 1u : 0u;
    Plan->Mode.Format = (ULONG)RkgDispCalcCommitScanFormat((uint32_t)Plan->PinnedFormat);
    // 记账用 D3DDDI_ROTATION：四个值与路径旋转同号（IDENTITY 1、90 2、180 3、270 4），未指定/未初始化记
    // IDENTITY。这条值只用于日志与诊断，扫描路径不按它转（旋转由系统合成时完成）。
    switch ((PathCount != 0) ? Paths[0].Degrees : 0u) {
      case 90u:
        Plan->Mode.Rotation = (ULONG)D3DDDI_ROTATION_90;
        break;
      case 180u:
        Plan->Mode.Rotation = (ULONG)D3DDDI_ROTATION_180;
        break;
      case 270u:
        Plan->Mode.Rotation = (ULONG)D3DDDI_ROTATION_270;
        break;
      default:
        Plan->Mode.Rotation = (ULONG)D3DDDI_ROTATION_IDENTITY;
        break;
    }
    Plan->Mode.Reserved = 0;
  }
  pSrcSetIface->pfnReleaseModeInfo(hSrcSet, pPinned);
  pVidPnIface->pfnReleaseSourceModeSet(hVidPn, hSrcSet);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }

  // 逐条路径解析并核对缩放，与 IsSupportedVidPn 同一判据（RkgDispCalcPathScale）；窗口类别为 NONE 的路径（第一个口
  // 开关为 0 时的目标 0）只接受同尺寸的 Identity。不可行时整源拒绝，一笔硬件都不写（调用者拿到错误后不进 Apply）。
  for (i = 0; i < PathCount; i++) {
    RKG_DISP_SCALE_PLAN PathPlan;
    uint32_t            Use = 0u;
    uint32_t            ScaleRet;

    if (Paths[i].TgtWidth == 0 || Paths[i].TgtHeight == 0) {
      continue;                                  // 目标模式没 pin：尺寸无从核
    }
    ScaleRet = RkgDispCalcPathScale(Paths[i].Scaling, RkgDispVidpnPathWinClass(Disp, Paths[i].TargetId),
                                    Plan->Mode.Width, Plan->Mode.Height, Paths[i].TgtWidth, Paths[i].TgtHeight,
                                    &PathPlan, &Use);
    if (ScaleRet != RKG_DISP_PATH_SCALE_OK) {
      GpuLog('W', RKG_DISP_LOG_VIDPN
             " commit: source %lu %lux%lu -> target %lu scaling %lu target %lux%lu rejected: %s%s%s%s (status 0x%08x), "
             "nothing recorded and no register written", SourceId, Plan->Mode.Width, Plan->Mode.Height,
             Paths[i].TargetId, Paths[i].Scaling, Paths[i].TgtWidth, Paths[i].TgtHeight,
             RkgDispCalcPathScaleName(ScaleRet), (ScaleRet == RKG_DISP_PATH_SCALE_PLAN) ? " (" : "",
             (ScaleRet == RKG_DISP_PATH_SCALE_PLAN) ? RkgDispCalcScaleName(PathPlan.Result) : "",
             (ScaleRet == RKG_DISP_PATH_SCALE_PLAN) ? ")" : "",
             (ULONG)STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED);
      Plan->HasMode = 0;
      return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
    }
    Paths[i].UseScaling = Use;
    if (Paths[i].TargetId < RKG_DISP_TGT_COUNT) {
      Plan->TgtScaling[Paths[i].TargetId] = Use;
      Plan->TgtPlan[Paths[i].TargetId] = PathPlan;
    }
  }

  // 钉住的目标模式必须是该目标报告给系统的模式之一（同一组有效区、总尺寸、像素时钟与有理数刷新率）：系统只能 pin 驱动
  // 报告过的模式，对不上说明模式表在 pin 之后变了（换了显示器、EDID 变了）或系统恢复了保存的旧配置。在写任何硬件之前
  // 按不支持拒绝，不按宽高或整数刷新率近似挑一条 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:36]。
  for (i = 0; i < PathCount; i++) {
    ULONG T = Paths[i].TargetId;

    if (T >= RKG_DISP_TGT_COUNT || Paths[i].TgtWidth == 0 || Paths[i].TgtHeight == 0) {
      continue;
    }
    Status = RkgDispVidpnPinnedTargetMode(Disp, T, &Plan->TgtKey[T], Plan->TgtScan[T], "commit", &Plan->TgtMode[T],
                                          &Plan->TgtModeOk[T]);
    if (!NT_SUCCESS(Status)) {
      Plan->HasMode = 0;
      return Status;
    }
  }

  // 立体源不接复制路径；帧封装的一对视图由同一个目标的时序输出。同源多目标时写出对象、字段与取值后按拓扑拒绝。
  if (Plan->Stereo != 0 && PathCount > 1) {
    if (RkgDispRejectFirst(RKG_DISP_REJECT_S3D_CLONE)) {
      GpuLog('W', RKG_DISP_LOG_VIDPN " commit: source %lu stereo source has %Iu targets (field Type = %lu, stereo "
             "sources are limited to one target): rejected (status 0x%08x; later ones of this reason are only counted)",
             SourceId, PathCount, Plan->PinnedType, (ULONG)STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY);
    }
    Plan->HasMode = 0;
    return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
  }

  // 立体源与已 pin 的目标模式逐条配对：只走 HDMI 目标，目标模式逐行、带帧封装能力，源尺寸等于目标有效尺寸。
  for (i = 0; i < PathCount; i++) {
    ULONG    T = Paths[i].TargetId;
    uint32_t PairResult;

    if (T >= RKG_DISP_TGT_COUNT) {
      continue;
    }
    PairResult = RkgDispVidpnS3dPairResult(T, Plan->PinnedType, Plan->Mode.Width, Plan->Mode.Height,
                                           Paths[i].TgtWidth, Paths[i].TgtHeight, Plan->TgtModeOk[T],
                                           &Plan->TgtMode[T]);
    if (PairResult != RKG_DISP_S3D_PAIR_OK) {
      RkgDispVidpnS3dPairReject("commit", SourceId, T, Plan->PinnedType, Plan->Mode.Width, Plan->Mode.Height,
                                Paths[i].TgtWidth, Paths[i].TgtHeight,
                                (Plan->TgtModeOk[T] != 0) ? &Plan->TgtMode[T] : NULL, PairResult);
      Plan->HasMode = 0;
      return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
    }
  }

  // 每个接目标的源一行 I：源宽高，以及每条路径的目标模式、缩放、目标矩形与两轴因子。
  {
    CHAR Line[400];

    (VOID)RtlStringCbPrintfA(Line, sizeof(Line), RKG_DISP_LOG_VIDPN " commit: source %lu %lux%lu", SourceId,
                             Plan->Mode.Width, Plan->Mode.Height);
    for (i = 0; i < PathCount; i++) {
      CHAR One[160];

      if (Paths[i].TgtWidth == 0 || Paths[i].TgtHeight == 0) {
        continue;
      }
      (VOID)RtlStringCbPrintfA(One, sizeof(One),
                               " target %lu mode %lux%lu scaling %lu (%s) rect (%lu,%lu,%lu,%lu) "
                               "factors 0x%08lx/0x%08lx", Paths[i].TargetId, Paths[i].TgtWidth, Paths[i].TgtHeight,
                               Paths[i].UseScaling, RkgDispCommitScaleName(Paths[i].UseScaling),
                               (ULONG)Plan->TgtPlan[Paths[i].TargetId].DstX,
                               (ULONG)Plan->TgtPlan[Paths[i].TargetId].DstY,
                               (ULONG)Plan->TgtPlan[Paths[i].TargetId].DstW,
                               (ULONG)Plan->TgtPlan[Paths[i].TargetId].DstH,
                               (ULONG)Plan->TgtPlan[Paths[i].TargetId].FactorX,
                               (ULONG)Plan->TgtPlan[Paths[i].TargetId].FactorY);
      (VOID)RtlStringCbCatA(Line, sizeof(Line), One);
    }
    GpuLog('I', "%s", Line);
  }

  // 源宽高按每条路径的旋转对换后与那条路径的目标有效区核对。只对 Identity 做：
  // 其余缩放由缩放计划按目标矩形核对，源与目标的有效区本来就可以不同。没有 pinned 目标模式时跳过（系统
  // 还没 pin 目标模式，尺寸无从核）。不符就整源拒绝：记下来的模式与目标对不上，扫描出来是错的画面。
  // 旋转尚未 pin（未初始化/没 pin/未指定）时也跳过——没有角度可依，按 0 度核会误拒竖排主表面。
  for (i = 0; i < PathCount; i++) {
    if (Paths[i].TgtWidth == 0 || Paths[i].TgtHeight == 0) {
      continue;
    }
    if (Paths[i].UseScaling != RKG_DISP_SCALE_IDENTITY) {
      continue;                                  // 带缩放的路径按目标矩形核对，不比源与目标的尺寸
    }
    if (RkgDispCalcRotationPinned(Paths[i].Rotation) == 0) {
      continue;
    }
    if (RkgDispCalcRotationCheck(Paths[i].Rotation, Plan->Mode.Width, Plan->Mode.Height, Paths[i].TgtWidth,
                                 Paths[i].TgtHeight) != 0) {
      GpuLog('W', RKG_DISP_LOG_VIDPN
             " commit: source %lu %lux%lu does not match target %lux%lu after %lu degree rotation, rejected",
             SourceId, Plan->Mode.Width, Plan->Mode.Height, Paths[i].TgtWidth, Paths[i].TgtHeight,
             (ULONG)Paths[i].Degrees);
      Plan->HasMode = 0;
      return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE_MODE;
    }
  }
  return STATUS_SUCCESS;
}

// ---- 第二个口桌面窗口的描述与绑定 ------------------------------------------------------------------------------------
// 与第一个口同一个做法：提交 VidPn 时把窗口要的几何记成一份描述，翻页是窗口的唯一写点。WDDM 的提交与新主表面分两次
// 到达（docs/external/dxgkrnl/vidpn-modes.md），所以描述先记下，由后到的翻页按描述与这块缓冲写整张窗口表与地址，
// 同一笔 CFG_DONE；送来的缓冲配不上描述（上一次提交的缓冲、宽高不同）时不动窗口 [参考:
// ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1247-1490 vop2_plane_atomic_update、2014-2039 vop2_crtc_atomic_flush]。
// 绑定只在第二个口点亮之后（换模式与唤醒都会解绑）做一次：层序、port mux、混合器、bg_dly 与 pre-scan 要在 PASSIVE 写、
// 等 port mux 生效，窗口按描述与当前提交的地址随同一个写组打开。已绑时绑定什么都不写。

// 记第二个口桌面窗口的描述（RKG_DISP 的 Port1Win 一节）：几何按本源当前的提交模式、缩放与本口的生效模式算
// （RkgDispCalcPort1BindCheckScale），所属提交号取本源的 CommitSeq。几何不可行时写原因，描述保持原样：窗口仍按旧描述，
// 只收宽高等于旧描述的缓冲，不会按旧几何扫一块更小的新缓冲。写的顺序：几何记录（DeskGeom，RkgDispDeskGeomPublish）→
// 提交号 Port1WantSeq → 窗口记录 Port1Win（Interlocked 是全屏障）；翻页先读提交号、再读窗口记录
// （dispout_flip.c 的 RkgDispFlipDeskPlan），按窗口记录的宽高与送来的缓冲配，配不上就不写表。PASSIVE；本函数自己取 Disp->Lock（可重入）。
static VOID
RkgDispPort1DeskWant (PRKG_DISP Disp, ULONG Source, PCSTR Where)
{
  PRKG_DISP_SOURCE   Src;
  RKG_DISP_EDID_MODE Applied;
  RKG_DISP_MODE      SrcMode;
  RKG_DISP_WIN_GEOM  Geom;
  uint32_t           Span = 0;
  uint32_t           Len32 = 0;
  uint32_t           Scaling;
  uint32_t           WinClass;
  uint32_t           ScaleResult = 0;
  uint32_t           Check;
  LONG               Seq;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  if (Disp->Port1.Port1AppliedValid == 0) {
    RkgLockRelease(&Disp->Lock);
    return;                                    // 没有生效模式：没有可算的几何，描述等点亮之后的提交
  }
  Applied = Disp->Port1.Port1Applied;
  Src = &Disp->Src[Source];
  SrcMode = Src->Mode;
  Scaling = Src->Port1Scaling;
  WinClass = RkgDispCalcScaleWinClass((uint32_t)Disp->Desk.DeskWin[RKG_DISP_PORT1]);
  Seq = InterlockedCompareExchange(&Src->CommitSeq, 0, 0);
  // 核对在带缩放的纯函数里做。源宽高不要求等于生效模式的有效区：Identity 由计划核对，
  // 其余缩放按倍率与偶数宽判可行。三种不可行各写对象、字段与取值。
  Check = RkgDispCalcPort1BindCheckScale(SrcMode.Width, SrcMode.Height, SrcMode.Pitch, Scaling, WinClass, &Applied,
                                         &Geom, &Len32, &Span, &ScaleResult);
  if (Check != RKG_DISP_BIND_OK) {
    RkgLockRelease(&Disp->Lock);
    if (Check == RKG_DISP_BIND_NO_MODE) {
      GpuLog('W', RKG_DISP_LOG_MODE " port 1 window description (%s): Port1Applied is %ux%u clk %lu khz (no applied "
             "mode recorded) while source %lu committed %lux%lu (commit #%ld); the description is not changed", Where,
             (ULONG)Applied.HDisplay, (ULONG)Applied.VDisplay, (ULONG)Applied.ClockKhz, Source, SrcMode.Width,
             SrcMode.Height, Seq);
    } else if (Check == RKG_DISP_BIND_SIZE) {
      GpuLog('W', RKG_DISP_LOG_MODE " port 1 window description (%s): applied %ux%u clk %lu khz, source %lu committed "
             "%lux%lu (commit #%ld), scaling %lu (window class %lu) is not feasible (%s); the description is not "
             "changed", Where, (ULONG)Applied.HDisplay, (ULONG)Applied.VDisplay, (ULONG)Applied.ClockKhz, Source,
             SrcMode.Width, SrcMode.Height, Seq, Scaling, WinClass,
             (ScaleResult >= 0x100u) ? RkgDispCalcScaleName(ScaleResult & 0xFFu)
                                     : RkgDispCalcPathScaleName(ScaleResult));
    } else {
      GpuLog('W', RKG_DISP_LOG_MODE " port 1 window description (%s): committed mode %lux%lu stride %lu (commit #%ld) "
             "gives span %llu, applied %ux%u needs %lu; the description is not changed", Where, SrcMode.Width,
             SrcMode.Height, SrcMode.Pitch, Seq,
             (ULONGLONG)RkgDispCalcFlipSpan(SrcMode.Width, SrcMode.Height, SrcMode.Pitch),
             (ULONG)Applied.HDisplay, (ULONG)Applied.VDisplay, (ULONG)Span);
    }
    return;
  }
  Disp->Port1.Port1Geom = Geom;
  Disp->Port1.Port1GeomValid = 1;
  RkgDispDeskGeomPublish(Disp, RKG_DISP_PORT1, &Geom);
  InterlockedExchange(&Disp->Port1.Port1WantSeq, Seq);
  InterlockedExchange64(&Disp->Port1.Port1Win, (LONG64)RkgDispCalcPort0WinPack(Geom.SrcW, Geom.SrcH, Geom.Pitch));
  RkgLockRelease(&Disp->Lock);
  GpuLog('I', RKG_DISP_LOG_MODE " port 1 window description (%s): source %lu %lux%lu pitch %lu target %lux%lu scaling %lu "
         "rect (%lu,%lu,%lu,%lu) of commit #%ld; %s", Where, Source, (ULONG)Geom.SrcW, (ULONG)Geom.SrcH,
         (ULONG)Geom.Pitch, (ULONG)Geom.DstW, (ULONG)Geom.DstH, Scaling, (ULONG)Geom.Plan.DstX, (ULONG)Geom.Plan.DstY,
         (ULONG)Geom.Plan.DstW, (ULONG)Geom.Plan.DstH, Seq,
         (Disp->Port1.Port1LayerBound != 0) ? "the flip that brings a buffer of this size writes the whole window table"
                                      : "the bind opens the window with it");
}

// 一个源的扫描地址：只取与这次提交同号的地址（ScanSeq / PendingSeq 等于 CommitSeq）。先看正在扫的 ScanPa，再看待写的
// PendingPa；都没有时返回 0（调用方按"还没有地址"处理：第二个口不绑、目标 2 只出背景）。第二个口的桌面绑定与目标 2 的
// 换模式共用这一条规则。任意 IRQL，不加锁（两个编号与地址都用 Interlocked 读）。
static ULONG64
RkgDispSrcScanPa (PRKG_DISP Disp, ULONG Source, ULONG Seq)
{
  PRKG_DISP_SOURCE Src;
  ULONG64          Pa;
  LONG             ScanSeq;
  LONG             PendingSeq;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return 0;
  }
  Src = &Disp->Src[Source];
  ScanSeq = InterlockedCompareExchange(&Src->ScanSeq, 0, 0);
  PendingSeq = InterlockedCompareExchange(&Src->PendingSeq, 0, 0);
  Pa = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Src->ScanPa, 0, 0);
  if (Pa != 0 && ScanSeq == (LONG)Seq) {
    return Pa;
  }
  Pa = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Src->PendingPa, 0, 0);
  if (Pa != 0 && PendingSeq == (LONG)Seq) {
    return Pa;
  }
  return 0;
}

// 第二个口点亮之后绑桌面窗口。首次激活时 CommitVidPn 早于 SetVidPnSourceAddress，提交里还没有地址；翻页（PASSIVE 时）
// 与目标 1 变可见时再补（开发板顺序是 commit → flip → visibility，见 SetVidPnSourceVisibility 的注释）。已绑、没点亮、
// 描述不属于本源当前的提交、地址还没到时是空操作。Source 是为目标 1 提供画面 的那个源（0 或 1），地址取它的 ScanPa / PendingPa，
// 只用与描述同一个提交号的地址（RkgDispSrcScanPa），换过模式之后不会拿旧模式的缓冲配新几何。长度用提交模式的整面字节数
// （RkgDispCalcFlipSpan，与翻页核对同一份）。PASSIVE；绑定入口要求持 Disp->Lock，本函数自己取。
_Use_decl_annotations_
VOID
RkgDispPort1Bind (PRKG_DISP Disp, ULONG Source, PCSTR Where)
{
  PRKG_DISP_SOURCE   Src;
  RKG_DISP_EDID_MODE Applied;
  RKG_DISP_WIN_GEOM  Geom;
  ULONG64            Pa;
  ULONG64            Len;
  LONG               Seq;
  LONG               WantSeq;
  RKG_DISP_DESKEN_PLAN EnPlan;
  uint32_t           TdrWas;
  CHAR               Why[RKG_DISP_READY_REASON_CHARS];
  ULONG64            Start100ns;
  BOOLEAN            Bound = FALSE;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Start100ns = GpuNow100ns();
  RkgLockAcquire(&Disp->Lock);
  if (Disp->Port1.Port1AppliedValid == 0 || Disp->Port1.Port1LayerBound != 0) {
    RkgLockRelease(&Disp->Lock);
    return;                                    // 没点亮；或已绑，窗口只由翻页按描述写
  }
  Src = &Disp->Src[Source];
  Seq = InterlockedCompareExchange(&Src->CommitSeq, 0, 0);
  WantSeq = InterlockedCompareExchange(&Disp->Port1.Port1WantSeq, 0, 0);
  if (Disp->Port1.Port1GeomValid == 0 || WantSeq != Seq) {
    RkgLockRelease(&Disp->Lock);
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 bind (%s): the window description is %s (description commit #%ld, source %lu "
           "commit #%ld; the reason is in the port 1 window description line); desktop stays unbound", Where,
           (Disp->Port1.Port1GeomValid == 0) ? "not recorded" : "of another commit", WantSeq, Source, Seq);
    return;
  }
  Applied = Disp->Port1.Port1Applied;
  Geom = Disp->Port1.Port1Geom;
  Pa = RkgDispSrcScanPa(Disp, Source, (ULONG)Seq);
  if (Pa == 0) {
    LONG ScanSeq = InterlockedCompareExchange(&Src->ScanSeq, 0, 0);
    LONG PendingSeq = InterlockedCompareExchange(&Src->PendingSeq, 0, 0);

    RkgLockRelease(&Disp->Lock);
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 bind (%s): no scan address for source %lu from commit #%ld yet "
           "(scan #%ld pending #%ld); desktop stays unbound", Where, Source, Seq, ScanSeq, PendingSeq);
    (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "no scan address yet (commit #%ld, scan #%ld pending #%ld)", Seq,
                             ScanSeq, PendingSeq);
    RkgDispPortReadyNote(Disp, RKG_DISP_PORT1, FALSE, Start100ns, RKGPU_DISP_READY_STEP_BIND, Why);
    return;
  }
  // 整卡复位关窗标记为 OLD：这个地址是复位前的主表面（系统已撤下它的映射），绑定会按它开窗；不绑，等复位之后的翻页
  // 写来新地址（RkgDispCalcDeskEnPlan 的按记录写窗口一支）。每段复位第一次写 I，之后降 D。
  TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_PORT1, RKG_DISP_DESKEN_REPLAY, &EnPlan);
  if (EnPlan.En == RKG_DISP_DESKEN_HOLD) {
    RkgLockRelease(&Disp->Lock);
    GpuLog((InterlockedIncrement(&RkgDispTdrHeldBind) == 1) ? 'I' : 'D',
           RKG_DISP_LOG_MODE " port 1 bind (%s): scan address 0x%016llx of source %lu is from before the tdr reset "
           "(TdrDeskHold %lu); the desktop window stays closed until the first flip after the reset writes a new address",
           Where, (ULONGLONG)Pa, Source, (ULONG)TdrWas);
    (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "the scan address is from before the tdr reset (TdrDeskHold %lu)",
                             (ULONG)TdrWas);
    RkgDispPortReadyNote(Disp, RKG_DISP_PORT1, FALSE, Start100ns, RKGPU_DISP_READY_STEP_BIND, Why);
    return;
  }
  InterlockedExchange(&RkgDispTdrHeldBind, 0);
  // 描述记下时已按 RkgDispCalcPort1BindCheckScale 核过：整面不超过 4 GiB。
  Len = RkgDispCalcFlipSpan(Geom.SrcW, Geom.SrcH, Geom.Pitch);
  // 缓冲宽高取几何的源宽高（= 源提交的模式），本口布局是 AFBC 时绑定入口据此判能否按 AFBC 表打开。
  if (RkgDispLayerBindGeom(Disp, RKG_DISP_WIN_ESMART0, RKG_DISP_PORT1, Pa, (ULONG)Len, &Applied, &Geom)) {
    Disp->Port1.Port1LayerBound = 1;
    Bound = TRUE;
    // 复位关窗标记为 RECORDED 时这个地址是复位之后记下的：绑定已按可见状态开窗，标记清掉。
    RkgDispDeskEnDone(Disp, RKG_DISP_PORT1, &EnPlan, TdrWas);
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 bind (%s): desktop bound to vp1 at 0x%016llx, source %lux%lu pitch %lu "
           "target %lux%lu rect (%lu,%lu,%lu,%lu) span %lu of commit #%ld (len from the source)",
           Where, (ULONGLONG)Pa, (ULONG)Geom.SrcW, (ULONG)Geom.SrcH, (ULONG)Geom.Pitch, (ULONG)Geom.DstW,
           (ULONG)Geom.DstH, (ULONG)Geom.Plan.DstX, (ULONG)Geom.Plan.DstY, (ULONG)Geom.Plan.DstW,
           (ULONG)Geom.Plan.DstH, (ULONG)Len, Seq);
  }
  RkgLockRelease(&Disp->Lock);
  // 补绑成功就写一行就绪：绑定失败留下的"停在 bind"结论由这一行收口，不等下一次提交。
  if (Bound != FALSE) {
    RkgDispPortReadyNote(Disp, RKG_DISP_PORT1, TRUE, Start100ns, RKGPU_DISP_READY_STEP_BIND, NULL);
  }
}

// ---- Commit 对第二个口做的硬件动作 ------------------------------------------------------------------------
// 只在目标 1 的模式真的变了时调用换模式入口；换模式会解绑 ESMART0，成功之后记窗口描述，
// 由 RkgDispPort1Bind 按描述与这次提交的地址绑定。
// 源 1 还没有扫描地址时图层留空（背景黑），源 1 变可见时再补绑。请求的模式失败时 SetMode 自己先换回提交前的模式
// （Port1Applied），再失败按 1080p60 重做，都失败关输出、把 `Tgt[1].Connected` 清 0（报断开）。*Result 给这个口的
// RKG_DISP_MODESET_*（调用方先置 RKG_DISP_MODESET_SAME）；不是 SAME、OK 时 Commit 判失败，见 RkgDispCommitHwCheck。
// Test 是测试开关 DispTestCommitFail 的值。PASSIVE。
static VOID
RkgDispCommitPort1Mode (PRKG_DISP Disp, CONST RKG_DISP_COMMIT_ONE *Plan, ULONG Source, ULONG BackStereo, ULONG Test,
                        uint32_t *Result)
{
  RKG_DISP_EDID_MODE Desired = { 0 };          // 要点亮的那一条（同时序有 CTA 项时是 CTA 项）
  RKG_DISP_EDID_MODE Applied;
  RKG_DISP_EDID_MODE AppliedSnap;
  RKG_DISP_SIGNAL_KEY Key;
  PCSTR              Why = NULL;
  uint32_t           PickIdx;
  uint32_t           Twin = 0;
  ULONG              ModeCount;
  ULONG              WasBound;
  ULONG              AppliedValidSnap;
  uint32_t           SetRes = RKG_DISP_MODESET_REFUSED;
  uint32_t           WantEnc = 0u;
  uint32_t           WantBits = 0u;
  uint32_t           NowEnc = 0u;
  uint32_t           NowBits = 0u;
  BOOLEAN            Changed;
  BOOLEAN            Connected;

  if (Plan->HasMode == 0) {
    return;                                    // 源 1 不在新拓扑里（可见性 0）或没有 pinned 模式：不访问硬件
  }
  if (Plan->TgtModeOk[RKG_DISP_PORT1] == 0) {
    // 目标 1 的目标模式没 pin：提交只记源，模式等系统 pin 了目标模式再换。窗口描述按新的源模式与现在的生效模式记。
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 commit: source %lu %lux%lu has no pinned target 1 mode; port 1 keeps its "
           "mode", Source, Plan->Mode.Width, Plan->Mode.Height);
    RkgDispPort1DeskWant(Disp, Source, "commit, mode kept");
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  Connected = (Disp->Tgt[RKG_DISP_PORT1].Connected != 0) ? TRUE : FALSE;
  RkgLockRelease(&Disp->Lock);
  if (!Connected && !RkgDispVpLit(Disp, RKG_DISP_PORT1)) {
    return;                                    // 没接：接上时由热插拔线程点亮
  }
  // 源模式（主表面）的宽高恒等于目标有效区，不随角度对换；Plan->Mode 取的就是 PrimSurfSize。
  // 要点亮的是记账时在目标 1 报告给系统的模式表里精确对上的那一条（Plan->TgtMode[1]，复制时源与目标的有效区可以不同，
  // 窗口由缩放计划放大/缩小）。它没有 CTA VIC、同一时序（九项相同，极性可以不同）有 CTA 项时点亮 CTA 项：AVI 的 VIC 与
  // 线路上的时序一致（同步极性随 CTA 项，Pixio 4K60 的场同步因此由负变正）。五项时序相同的两条在 Changed 里仍是同一条，
  // 换成 CTA 项不会多换一次模式。
  Desired = Plan->TgtMode[RKG_DISP_PORT1];
  (VOID)RkgDispVidpnReportKey(&Desired, &Key);
  RkgLockAcquire(&Disp->Lock);
  ModeCount = Disp->Port1.Port1ModeCount;
  PickIdx = RkgDispCalcModeMatch(Disp->Port1.Port1Modes, ModeCount, &Key, (Desired.Interlaced != 0u) ? 1u : 0u);
  if (PickIdx != RKG_DISP_MODE_NO_MATCH) {
    Twin = RkgDispCalcModeCtaTwin(Disp->Port1.Port1Modes, ModeCount, PickIdx);
    Desired = Disp->Port1.Port1Modes[Twin];
  }
  // 模式没变就不动硬件；变了才换模式。Port1Applied 由 SetMode 记成实际生效的模式（含 1080p60 回退），
  // 下一次 Commit 才能看出硬件与请求不一致。
  AppliedSnap = Disp->Port1.Port1Applied;
  AppliedValidSnap = Disp->Port1.Port1AppliedValid;
  RkgLockRelease(&Disp->Lock);
  if (PickIdx != RKG_DISP_MODE_NO_MATCH && Twin != PickIdx) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 commit: %lux%lu at %lu/%lu hz: entry %lu is an edid detailed timing (vic 0); "
           "lighting entry %lu with the same timing and cta vic %u (sync %c/%c)", (ULONG)Key.Width, (ULONG)Key.Height,
           (ULONG)Key.VSyncNum, (ULONG)Key.VSyncDen, (ULONG)PickIdx, (ULONG)Twin, (ULONG)Desired.Vic,
           (Desired.HSyncPositive != 0) ? '+' : '-', (Desired.VSyncPositive != 0) ? '+' : '-');
  }
  Changed = (BOOLEAN)(AppliedValidSnap == 0 || RkgDispCalcModeSame(&Desired, &AppliedSnap) == 0);
  // 时序相同而线路编码或位深要变（目标记录已是本次提交的值）：按换模式处理，同一个模式整次重做。
  if (!Changed) {
    RkgLockAcquire(&Disp->Lock);
    if (!RkgDispModeWireSame(Disp, RKG_DISP_PORT1, &Desired, (uint32_t)Plan->Stereo, &WantEnc, &WantBits, &NowEnc,
                             &NowBits)) {
      Changed = TRUE;
      if (WantEnc != NowEnc || WantBits != NowBits) {
        GpuLog('I', RKG_DISP_LOG_MODE " port 1 commit: %ux%u clk %u khz is the active timing but the wire format "
               "changes (%s %lu bit -> %s %lu bit): mode change at the same timing", (ULONG)Desired.HDisplay,
               (ULONG)Desired.VDisplay, (ULONG)Desired.ClockKhz, RkgDispCalcYuvName(NowEnc), (ULONG)NowBits,
               RkgDispCalcYuvName(WantEnc), (ULONG)WantBits);
      } else {
        GpuLog('I', RKG_DISP_LOG_MODE " port 1 commit: %ux%u clk %u khz is the active timing but the stereo/vsi state "
               "changes (stereo %lu): mode change at the same timing", (ULONG)Desired.HDisplay,
               (ULONG)Desired.VDisplay, (ULONG)Desired.ClockKhz, Plan->Stereo);
      }
    }
    RkgLockRelease(&Disp->Lock);
  }

  // 显示器关着时第二个口只记模式，一笔寄存器都不写（点亮会占住 VP1，唤醒时又要点一次）。记录的生效模式
  // 与生效标志让唤醒的核对一步认为"有要恢复的输出"，按这个模式点亮；图层等唤醒之后再绑。
  if (Changed && RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_COMMIT, RKG_DISP_PORT1, Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
                                       Disp->Mon.PortPowerOff[RKG_DISP_PORT1]) == RKG_DISP_PWR_ACT_RECORD) {
    RkgLockAcquire(&Disp->Lock);
    Disp->Port1.Port1Applied = Desired;
    Disp->Port1.Port1AppliedValid = 1;
    Disp->Port1.Port1LayerBound = 0;
    RkgLockRelease(&Disp->Lock);
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 commit: %lux%lu clk %u khz recorded, no register written: %s "
           "(PortPowerOff %lu, PortResumeRetry %lu), port 1 wakes at this mode", (ULONG)Desired.HDisplay,
           (ULONG)Desired.VDisplay, (ULONG)Desired.ClockKhz,
           RkgDispCalcCommitRecordWhyName(RkgDispCalcCommitRecordWhy(Disp->Mon.PortResumeRetry[RKG_DISP_PORT1])),
           Disp->Mon.PortPowerOff[RKG_DISP_PORT1], Disp->Mon.PortResumeRetry[RKG_DISP_PORT1]);
    // 描述按记下的模式算，唤醒的绑定一步按它打开窗口。
    RkgDispPort1DeskWant(Disp, Source, "commit while the display is off");
    return;
  }

  if (Changed) {
    RkgLockAcquire(&Disp->Lock);
    WasBound = Disp->Port1.Port1LayerBound;
    Disp->Port1.Port1LayerBound = 0;                 // SetMode 第一件事就是解绑 ESMART0
    RkgLockRelease(&Disp->Lock);
    // 请求的模式失败时先换回提交前的模式（AppliedSnap），测试开关 DispTestCommitFail 的 bit1 只作用于请求的模式。
    if (!RkgDispPort1SetMode(Disp, &Desired, (AppliedValidSnap != 0) ? &AppliedSnap : NULL, (uint32_t)Plan->Stereo,
                             (uint32_t)BackStereo, RkgDispCalcTestCommitFail(Test, RKG_DISP_PORT1, 0u), &Applied,
                             &Why, &SetRes)) {
      RkgLockAcquire(&Disp->Lock);
      if (SetRes == RKG_DISP_MODESET_REFUSED && Disp->Tgt[RKG_DISP_PORT1].Connected != 0 &&
          RkgDispVpLit(Disp, RKG_DISP_PORT1)) {
        Disp->Port1.Port1LayerBound = WasBound;      // 校验或前提失败：硬件与图层都没动，绑定状态照旧
      }
      RkgLockRelease(&Disp->Lock);
      // 硬件停着的模式：没写硬件时是提交前的那一条；写过时 Applied 是 SetMode 在锁内记进 Port1Applied 的那一条
      // （全 0 = 已关输出）。
      if (SetRes == RKG_DISP_MODESET_REFUSED) {
        Applied = AppliedSnap;
      }
      GpuLog('W', RKG_DISP_LOG_MODE " port 1 commit: requested %lux%lu clk %lu khz was not applied (%s); port 1 is at "
             "%lux%lu clk %lu khz (%s); the commit fails", (ULONG)Desired.HDisplay, (ULONG)Desired.VDisplay,
             (ULONG)Desired.ClockKhz, (Why != NULL) ? Why : "unknown step", (ULONG)Applied.HDisplay,
             (ULONG)Applied.VDisplay, (ULONG)Applied.ClockKhz,
             (SetRes == RKG_DISP_MODESET_REFUSED) ? "no register written, the pre-commit mode" :
             ((SetRes == RKG_DISP_MODESET_BACK) ? "back to the pre-commit mode" :
                                                  "not the pre-commit mode: the 1080p60 fallback, 0x0 = off"));
      *Result = SetRes;
      return;
    }
    // Port1Applied 已由 SetMode 在锁内记好。
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 commit: requested %ux%u, applied %ux%u clk %u khz",
           (ULONG)Desired.HDisplay, (ULONG)Desired.VDisplay, (ULONG)Applied.HDisplay, (ULONG)Applied.VDisplay,
           (ULONG)Applied.ClockKhz);
    *Result = RKG_DISP_MODESET_OK;
    // 换过模式：刚写过整组时序，记下新的名义时序并清写组置的"过期"位。
    RkgDispVrrNoteAppliedTarget(Disp, RKG_DISP_PORT1);
  } else {
    // 时序没变：这一次没有写组（提交 VidPn 在时序相同时一笔寄存器都不写），
    // 寄存器里可能还是拉长的值。不重记（那会清掉"下一次帧开始写 Vnom"），按退出处理：模式 NOMINAL、置"过期"位、
    // 记下"帧开始写 Vnom"、当前值未知，由帧开始路径把名义值写回。
    RkgDispVrrCommitSameTiming(Disp, RKG_DISP_PORT1);
  }

  // 这次提交的窗口描述。已绑时（时序没变）窗口由送来新缓冲的那一笔翻页按描述写；换过模式时窗口已解绑，绑定要等
  // 这次提交的地址（RkgDispPort1Bind 只用与描述同号的地址，旧模式的缓冲不会配到新几何上）。
  // 第二个口关着时不绑（绑图层要等提交位，待机中的口不会自清），唤醒时按扫描地址那一步再绑。
  RkgDispPort1DeskWant(Disp, Source, "commit");
  if (Disp->Mon.PortPowerOff[RKG_DISP_PORT1] == 0) {
    RkgDispPort1Bind(Disp, Source, "commit");
  }
}

// ---- 硬件设不上请求的模式：CommitVidPn 返回失败，两个口与驱动记录都回到提交之前 ---------------------------------------
// 系统的规定与 dxgkrnl 收到失败之后的处理见 docs/external/dxgkrnl/vidpn-modes.md 的"提交失败"一节。本驱动的做法：
//   1. 返回 STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED：驱动设不出路径要求的模式时 learn 给的是这一个码。
//      STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY 与 STATUS_GRAPHICS_MONITOR_NOT_CONNECTED 不用：dxgkrnl 收到这两个码时可能换成
//      MCC_IGNORE 再提交一次同一张 VidPn。
//   2. 本次已换过模式的口换回提交前的模式。第二个口先于第一个口处理，第二个口失败时第一个口不再换模式。
//   3. 源的提交模式、可见、目标位图、主路径目标与它的刷新率、两条路径的缩放，以及每个目标由哪个源提供像素，
//      退回提交前。口的生效模式与窗口记录跟着硬件走，换回
//      成功时就是提交前的值；换不回时记的是硬件真正停着的模式，下一次提交才会重新换。
//   4. 排恢复。dxgkrnl 收到失败后先撤掉这个源的全部路径提交一次（本驱动仍然接受这次 0 条路径的提交），再提交同一个模式；
//      再失败就让这个源留在没有路径的状态，不换回提交前的 VidPn。热插拔线程到点核对目标确实没有源，就让这个口按拔掉读
//      一段时间再接回，系统接回时按保存的配置提交（dispout_hpd.c 的 RkgDispHpdRecoverPort）。
// 判据都在纯函数里（dispout_calc.c 的 RkgDispCalcCommitResult、RkgDispCalcPort0Back、RkgDispCalcPort1NextTry、
// RkgDispCalcRecoverArm、RkgDispCalcRecoverSwitch、RkgDispCalcRecoverStart）。

// 提交之前的记录。Commit 在记账的那一把锁里取（RkgDispCommitPrevSave），提交失败时按它退回。
typedef struct _RKG_DISP_COMMIT_PREV {
  RKG_DISP_MODE      Mode[RKG_DISP_SRC_COUNT];        // 各源的提交模式
  ULONG              TargetMask[RKG_DISP_SRC_COUNT];
  ULONG              Stereo[RKG_DISP_SRC_COUNT];       // 各源提交前的立体源模式状态
  ULONG              Port0Scaling[RKG_DISP_SRC_COUNT];  // 各源接到目标 0 的路径实际执行的缩放
  ULONG              Port1Scaling[RKG_DISP_SRC_COUNT];  // 各源接到目标 1 的路径实际执行的缩放
  ULONG              PrimaryTgt[RKG_DISP_SRC_COUNT];    // 各源主路径的目标
  ULONG              RefreshNum[RKG_DISP_SRC_COUNT];    // 各源主路径目标模式的刷新率（DescribeAllocation 回它）
  ULONG              RefreshDen[RKG_DISP_SRC_COUNT];
  ULONG              Feed[RKG_DISP_TGT_COUNT];        // 每个目标由哪个源提供像素
  LONG               CommitSeq[RKG_DISP_SRC_COUNT];   // 各源提交前的提交号，失败时按它核对 ScanSeq、PendingSeq 与 MainBuf[].Seq
  RKG_DISP_EDID_MODE Port0Applied;                    // 第一个口的生效模式、图层行距、窗口与窗口几何
  ULONG              Port0AppliedValid;
  ULONG              Port0AppliedPitch;
  LONG64             Port0Win;
  RKG_DISP_WIN_GEOM  Port0Geom;
  ULONG              Port0GeomValid;
  RKG_DISP_EDID_MODE Port1Applied;                    // 第二个口的生效模式
  ULONG              Port1AppliedValid;
  RKG_DISP_SET_TIMING_REC SetTiming[RKG_DISP_TGT_COUNT];   // 各目标的线路格式记录（提交本体取 pending 之前的值）
} RKG_DISP_COMMIT_PREV, *PRKG_DISP_COMMIT_PREV;

// 提交前一个目标生效输出的立体状态：按提交前的 Feed 找提交前那一份 Src.Stereo。硬件换回必须用这一份，
// 不能读当前记账的 Src[].Stereo：当前记账可能描述请求输出而不是提交前输出。
static uint32_t
RkgDispCommitPrevStereo (CONST RKG_DISP_COMMIT_PREV *Prev, ULONG Target)
{
  ULONG Feed;

  if (Prev == NULL || Target >= RKG_DISP_TGT_COUNT) {
    return 0u;
  }
  Feed = Prev->Feed[Target];
  return (Feed < RKG_DISP_SRC_COUNT && Prev->Stereo[Feed] != 0) ? 1u : 0u;
}

// 取一份提交前的记录。调用方持 Disp->Lock（Commit 记账的那一把）。
static VOID
RkgDispCommitPrevSave (PRKG_DISP Disp, PRKG_DISP_COMMIT_PREV Prev)
{
  ULONG SrcCount = RkgDispSourceCount(Disp);
  ULONG i;

  for (i = 0; i < SrcCount; i++) {
    Prev->Mode[i] = Disp->Src[i].Mode;
    Prev->TargetMask[i] = Disp->Src[i].TargetMask;
    Prev->Stereo[i] = Disp->Src[i].Stereo;
    Prev->Port0Scaling[i] = Disp->Src[i].Port0Scaling;
    Prev->Port1Scaling[i] = Disp->Src[i].Port1Scaling;
    Prev->PrimaryTgt[i] = Disp->Src[i].PrimaryTgt;
    Prev->RefreshNum[i] = Disp->Src[i].RefreshNum;
    Prev->RefreshDen[i] = Disp->Src[i].RefreshDen;
    Prev->CommitSeq[i] = (LONG)InterlockedCompareExchange(&Disp->Src[i].CommitSeq, 0, 0);
  }
  for (i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    if (!RkgDispTargetValid(Disp, i)) {
      continue;
    }
    Prev->Feed[i] = Disp->Tgt[i].Feed;
    Prev->SetTiming[i].Valid = Disp->Tgt[i].SetTimingValid;
    Prev->SetTiming[i].Update = Disp->Tgt[i].SetTimingUpdate;
    Prev->SetTiming[i].Active = Disp->Tgt[i].SetTimingActive;
    Prev->SetTiming[i].Encoding = Disp->Tgt[i].SetTimingEncoding;
    Prev->SetTiming[i].Bits = Disp->Tgt[i].SetTimingBits;
    Prev->SetTiming[i].ColorSpace = Disp->Tgt[i].SetTimingColorSpace;
  }
  Prev->Port0Applied = Disp->Port0.Port0Applied;
  Prev->Port0AppliedValid = Disp->Port0.Port0AppliedValid;
  Prev->Port0AppliedPitch = Disp->Port0.Port0AppliedPitch;
  Prev->Port0Win = InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0);
  Prev->Port0Geom = Disp->Port0.Port0Geom;
  Prev->Port0GeomValid = Disp->Port0.Port0GeomValid;
  Prev->Port1Applied = Disp->Port1.Port1Applied;
  Prev->Port1AppliedValid = Disp->Port1.Port1AppliedValid;
}

// 提交失败时把源记录与每个目标的源退回提交前。本次记了模式的源，CommitSeq 留在新号上（编号只增不减，不会与以后的提交
// 重号），只把提交前送来的扫描地址（ScanSeq、PendingSeq 等于提交前的号）改记成新号：这些缓冲按提交前的模式分配，正好配
// 退回的模式，第二个口的补绑因此不必等下一次翻页。主表面记录（MainBuf[i].Seq）同样只在它仍是提交前的号时改记新号：
// 翻页之外重写桌面窗口按它与窗口描述的提交号比对（RkgDispDeskRewrite → RkgDispFlipDeskPlan）。Plan、First、Count 同
// CommitVidPn。PASSIVE，调用方不持锁。
// MainBuf[i].Seq 的 CAS 不进 MainBufGen 的写括号：只改这一个 32 位字段，地址、长度、布局与几何都不变，读方在一次一致读
// 里看到旧号或新号对应的都是同一块缓冲；翻页同时写整条记录时，CAS 比较失败或被翻页覆盖，两种结果都正确。
static VOID
RkgDispCommitPrevRestore (PRKG_DISP Disp, CONST RKG_DISP_COMMIT_PREV *Prev, CONST RKG_DISP_COMMIT_ONE *Plan, ULONG First,
                          ULONG Count)
{
  ULONG SrcCount = RkgDispSourceCount(Disp);
  ULONG i;

  RkgLockAcquire(&Disp->Lock);
  for (i = First; i < First + Count && i < SrcCount; i++) {
    if (Plan[i].Valid == 0) {
      continue;
    }
    if (Plan[i].HasMode != 0) {
      Disp->Src[i].Mode = Prev->Mode[i];
      Disp->Src[i].Port0Scaling = Prev->Port0Scaling[i];
      Disp->Src[i].Port1Scaling = Prev->Port1Scaling[i];
      Disp->Src[i].PrimaryTgt = Prev->PrimaryTgt[i];
      Disp->Src[i].RefreshNum = Prev->RefreshNum[i];
      Disp->Src[i].RefreshDen = Prev->RefreshDen[i];
      (VOID)InterlockedCompareExchange(&Disp->Src[i].ScanSeq, (LONG)Plan[i].Seq, Prev->CommitSeq[i]);
      (VOID)InterlockedCompareExchange(&Disp->Src[i].PendingSeq, (LONG)Plan[i].Seq, Prev->CommitSeq[i]);
      (VOID)InterlockedCompareExchange(&Disp->Flip.MainBuf[i].Seq, (LONG)Plan[i].Seq, Prev->CommitSeq[i]);
    }
    if (Plan[i].HasMode != 0 || Plan[i].Off != 0) {
      Disp->Src[i].Stereo = Prev->Stereo[i];
    }
    Disp->Src[i].TargetMask = Prev->TargetMask[i];
  }
  for (i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    if (!RkgDispTargetValid(Disp, i)) {
      continue;
    }
    Disp->Tgt[i].Feed = Prev->Feed[i];
    Disp->Tgt[i].SetTimingValid = Prev->SetTiming[i].Valid;
    Disp->Tgt[i].SetTimingUpdate = Prev->SetTiming[i].Update;
    Disp->Tgt[i].SetTimingActive = Prev->SetTiming[i].Active;
    Disp->Tgt[i].SetTimingEncoding = Prev->SetTiming[i].Encoding;
    Disp->Tgt[i].SetTimingBits = Prev->SetTiming[i].Bits;
    Disp->Tgt[i].SetTimingColorSpace = Prev->SetTiming[i].ColorSpace;
  }
  RkgLockRelease(&Disp->Lock);
}

// 把时序提交入口在 body 之前写下的 pending 记录搬进 Tgt[]。调用方持 Disp->Lock，位置在 RkgDispCommitPrevSave 之后：
// 提交前的值已经存进 Prev，这次搬进去的就是本次请求；提交失败时 RkgDispCommitPrevRestore 按 Prev 退回。
static VOID
RkgDispCommitPendingApply (PRKG_DISP Disp)
{
  ULONG T;

  if (Disp->SetTiming.SetTimingPending == 0u) {
    return;
  }
  for (T = 0; T < RKG_DISP_TGT_COUNT; T++) {
    if (!RkgDispTargetValid(Disp, T) || (Disp->SetTiming.SetTimingPending & RKG_DISP_PORT_BIT(T)) == 0u) {
      continue;
    }
    Disp->Tgt[T].SetTimingValid = Disp->SetTiming.SetTimingRec[T].Valid;
    Disp->Tgt[T].SetTimingUpdate = Disp->SetTiming.SetTimingRec[T].Update;
    Disp->Tgt[T].SetTimingActive = Disp->SetTiming.SetTimingRec[T].Active;
    Disp->Tgt[T].SetTimingEncoding = Disp->SetTiming.SetTimingRec[T].Encoding;
    Disp->Tgt[T].SetTimingBits = Disp->SetTiming.SetTimingRec[T].Bits;
    Disp->Tgt[T].SetTimingColorSpace = Disp->SetTiming.SetTimingRec[T].ColorSpace;
  }
  Disp->SetTiming.SetTimingPending = 0u;
}

// 第一个口的桌面记录在 ESMART2、而开关要它在 CLUSTER2 时，把它搬回 CLUSTER2（RkgDispPort0DeskToClusterClosed：关两个
// 窗口、写 CLUSTER2 桌面的层序、改记录，窗口由随后的翻页按主表面整张表打开；前置不满足时不搬并由它写原因）。
// 记录落在 ESMART2 的来由是按快照整组写回：快照是接管固件时取的，那时桌面在 ESMART2，写回把 ESMART2 开回、两个 Cluster
// 关掉。写回之后不经换模式六步的提交（提交失败后只记回生效模式、时序不变的提交）没有第 6 步去搬，桌面主表面是 AFBC
// 缓冲时 ESMART2 不能扫描，翻页一直跳过窗口表，第一个口没有画面。两处调用：提交失败回到提交前的模式时
// （RkgDispCommitPort0Back）、时序不变的提交（RkgDispCommitPort0Mode）。Geom 是随后翻页要写的窗口几何（可空），搬之前
// 按 Cluster 窗口的缩放范围核对。返回 TRUE = 这一次把记录搬到了 CLUSTER2，调用方要重新记窗口的待写描述。
// PASSIVE，在提交的 DDI 里调（系统在提交期间不调翻页），这里持 Disp->Lock。
static BOOLEAN
RkgDispCommitPort0DeskReclaim (PRKG_DISP Disp, CONST RKG_DISP_WIN_GEOM *Geom, PCSTR Where)
{
  BOOLEAN Moved;

  if ((Disp->Desk.DeskCluster & RKG_DISP_DESK_CL_VP0) == 0u ||
      (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], 0, 0) != RKG_DISP_WIN_ESMART2) {
    return FALSE;                              // 开关没设，或记录已在 CLUSTER2：常态，不记日志
  }
  RkgLockAcquire(&Disp->Lock);
  Moved = RkgDispPort0DeskToClusterClosed(Disp, Geom, Where);
  RkgLockRelease(&Disp->Lock);
  if (Moved) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 desktop window (%s): the record was on esmart2 after a snapshot write back; "
           "moved back to cluster2 (esmart2 and cluster2 closed, cluster2 layer order), the next flip opens cluster2 "
           "with the main surface", Where);
  }
  // 没搬成的原因由 RkgDispPort0DeskToClusterClosed 写（同一原因只写第一次 W，之后计数，结果码进桌面窗口的诊断块）。
  return Moved;
}

// 第一个口回到提交前的模式。两处调用：请求的模式第 1 步起失败、换模式入口已按快照写回固件模式之后（RkgDispCommitPort0Mode）；
// 另一个口失败而本次已换过第一个口时（RkgDispCommitHwCheck；第一个口排在提交的最后，本驱动的提交顺序里不会出现）。
// Prev、PrevValid、PrevPitch、PrevWin 是提交前的生效模式、生效标志、图层行距与窗口记录。怎么回由 RkgDispCalcPort0Back 定：
// 提交前的模式就是写回之后的固件时序（RkgDispCalcPort0KeepFw）时只记回生效模式；提交前有别的生效模式时按换模式的同一条
// 路径换回，图层几何取提交前的窗口（不知道时按模式宽高与系统分配的行距），测试开关不作用于这一次；提交前没有生效模式时
// 写回快照之后就是提交前的样子。返回 RKG_DISP_MODESET_BACK 或 _LOST。PASSIVE，调用方不持锁（换模式入口要收重写回线程）。
static uint32_t
RkgDispCommitPort0Back (PRKG_DISP Disp, CONST RKG_DISP_EDID_MODE *Prev, ULONG PrevValid, ULONG PrevStereo,
                        ULONG PrevPitch, LONG64 PrevWin, CONST RKG_DISP_WIN_GEOM *PrevGeom, ULONG PrevGeomValid)
{
  PCSTR    Why = NULL;
  uint32_t PrevIsFw = 0;
  uint32_t Action;
  uint32_t SetRes = RKG_DISP_MODESET_REFUSED;
  uint32_t Lw = 0;
  uint32_t Lh = 0;
  uint32_t Lp = 0;
  ULONG    NowValid;
  BOOLEAN  DeskMoved = FALSE;
  RKG_DISP_WIN_GEOM Geom;

  RkgLockAcquire(&Disp->Lock);
  NowValid = Disp->Port0.Port0AppliedValid;
  if (PrevValid != 0) {
    PrevIsFw = RkgDispCalcPort0KeepFw(Prev, NowValid, Disp->Port0.Port0PhyTouched, Disp->Port0.Port0SnapClockKhz, Disp->Post.Timing.Valid,
                                      Disp->Post.Timing.HTotalHsEnd, Disp->Post.Timing.HactStEnd, Disp->Post.Timing.VTotalVsEnd,
                                      Disp->Post.Timing.VactStEnd, Disp->Post.Timing.DspCtrl);
    // 相同的二维时序在立体输出下并不是固件输出：帧封装要加倍时钟、改写 VP/PHY 与 3D VSI。Pre-commit 是立体时
    // 不能只记录"固件时序已恢复"，必须走一次完整换模式把帧封装写回去。
    if (PrevStereo != 0) {
      PrevIsFw = 0u;
    }
  }
  Action = RkgDispCalcPort0Back(PrevValid, PrevIsFw, NowValid);
  if (Action == RKG_DISP_P0BACK_RECORD) {
    Disp->Port0.Port0Applied = *Prev;
    Disp->Port0.Port0AppliedValid = 1;
    Disp->Port0.Port0AppliedPitch = PrevPitch;
  }
  RkgLockRelease(&Disp->Lock);

  switch (Action) {
    case RKG_DISP_P0BACK_DONE:
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 back: no applied mode before this commit; the snapshot write back left port 0 "
             "at the firmware mode, which is where it was before this commit");
      // 写回把桌面记录带回了 ESMART2；这一支不再换模式，没有第 6 步去搬，在这里搬回 CLUSTER2。
      (VOID)RkgDispCommitPort0DeskReclaim(Disp, NULL, "commit-fail back");
      return RKG_DISP_MODESET_BACK;
    case RKG_DISP_P0BACK_RECORD:
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 back: the pre-commit mode %ux%u clk %u khz is the firmware timing the snapshot "
             "write back restored; recorded as the applied mode again, no second mode change", (ULONG)Prev->HDisplay,
             (ULONG)Prev->VDisplay, (ULONG)Prev->ClockKhz);
      // 写回把桌面记录带回了 ESMART2；这一支只记回生效模式，没有第 6 步去搬，在这里搬回 CLUSTER2（提交前桌面就在
      // CLUSTER2，提交前的几何也是按它算的）。搬回之后窗口关着，要按提交前的几何重新记待写描述，由翻页整张表打开。
      DeskMoved = RkgDispCommitPort0DeskReclaim(Disp, (PrevGeomValid != 0) ? PrevGeom : NULL, "commit-fail back");
      // 提交前的窗口有缩放时，写回把硬件带回固件的 1:1 窗口：这里的模式虽然只记录，窗口还要按提交前的几何重写一次。
      if (PrevGeomValid != 0 && PrevGeom != NULL &&
          (DeskMoved ||
           PrevGeom->Plan.DstX != 0u || PrevGeom->Plan.DstY != 0u || PrevGeom->Plan.DstW != PrevGeom->DstW ||
           PrevGeom->Plan.DstH != PrevGeom->DstH || PrevGeom->Plan.FactorX != 0u || PrevGeom->Plan.FactorY != 0u)) {
        if (RkgDispCalcPort0WinUnpack((uint64_t)PrevWin, &Lw, &Lh, &Lp) == 0u) {
          Lw = (uint32_t)Prev->HDisplay;
          Lh = (uint32_t)Prev->VDisplay;
          Lp = PrevPitch;
        }
        Geom = *PrevGeom;
        Geom.SrcW = Lw;
        Geom.SrcH = Lh;
        Geom.Pitch = Lp;
        if (!RkgDispPort0LayerOnly(Disp, &Geom, &Why)) {
          GpuLog('W', RKG_DISP_LOG_MODE " port 0 back: the pre-commit window could not be written again (%s); the hardware "
                 "stays at the firmware 1:1 window while the system keeps the pre-commit mode", (Why != NULL) ? Why : "unknown step");
          return RKG_DISP_MODESET_LOST;
        }
        GpuLog('I', RKG_DISP_LOG_MODE " port 0 back: the pre-commit window is written again (%lux%lu pitch %lu, target rect "
               "(%lu,%lu,%lu,%lu)) after the snapshot write back", (ULONG)Geom.SrcW, (ULONG)Geom.SrcH, (ULONG)Geom.Pitch,
               (ULONG)Geom.Plan.DstX, (ULONG)Geom.Plan.DstY, (ULONG)Geom.Plan.DstW, (ULONG)Geom.Plan.DstH);
      }
      return RKG_DISP_MODESET_BACK;
    case RKG_DISP_P0BACK_SETMODE:
      if (RkgDispCalcPort0WinUnpack((uint64_t)PrevWin, &Lw, &Lh, &Lp) == 0u) {
        Lw = (uint32_t)Prev->HDisplay;
        Lh = (uint32_t)Prev->VDisplay;
        Lp = RkgDispCalcPrimaryPitch(Lw);
      }
      // 窗口几何取提交前的那一份：缩放计划还在时沿用它的目标矩形，源宽高与行距取提交前的窗口记录
      // （翻页可能改过行距）；没有记录时按 1:1 给。
      if (PrevGeomValid != 0 && PrevGeom != NULL && PrevGeom->DstW == (uint32_t)Prev->HDisplay &&
          PrevGeom->DstH == (uint32_t)Prev->VDisplay) {
        Geom = *PrevGeom;
        Geom.SrcW = Lw;
        Geom.SrcH = Lh;
        Geom.Pitch = Lp;
      } else {
        RkgDispCalcGeomIdentity(Lw, Lh, Lp, &Geom);
      }
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 back: changing back to the pre-commit mode %ux%u clk %u khz (layer %lux%lu pitch "
             "%lu, target rect (%lu,%lu,%lu,%lu)) along the same six steps", (ULONG)Prev->HDisplay,
             (ULONG)Prev->VDisplay, (ULONG)Prev->ClockKhz, (ULONG)Lw, (ULONG)Lh, (ULONG)Lp, (ULONG)Geom.Plan.DstX,
             (ULONG)Geom.Plan.DstY, (ULONG)Geom.Plan.DstW, (ULONG)Geom.Plan.DstH);
      if (RkgDispPort0SetMode(Disp, Prev, &Geom, (uint32_t)PrevStereo, (uint32_t)PrevStereo, 0u, &Why, &SetRes)) {
        RkgLockAcquire(&Disp->Lock);
        Disp->Port0.Port0AppliedPitch = PrevPitch;
        RkgLockRelease(&Disp->Lock);
        GpuLog('I', RKG_DISP_LOG_MODE " port 0 back: %ux%u clk %u khz (the pre-commit mode) applied again",
               (ULONG)Prev->HDisplay, (ULONG)Prev->VDisplay, (ULONG)Prev->ClockKhz);
        return RKG_DISP_MODESET_BACK;
      }
      GpuLog('W', RKG_DISP_LOG_MODE " port 0 back: changing back to %ux%u clk %u khz failed (%s): the hardware stays at the "
             "firmware mode of the snapshot, while the system keeps %ux%u (the pre-commit mode) recorded; the next commit "
             "of that mode changes port 0 again", (ULONG)Prev->HDisplay, (ULONG)Prev->VDisplay, (ULONG)Prev->ClockKhz,
             (Why != NULL) ? Why : "unknown step", (ULONG)Prev->HDisplay, (ULONG)Prev->VDisplay);
      return RKG_DISP_MODESET_LOST;
    default:
      GpuLog('W', RKG_DISP_LOG_MODE " port 0 back: no applied mode before this commit but port 0 is at %ux%u from this "
             "commit (Port0AppliedValid %lu); not changed back", (ULONG)Disp->Port0.Port0Applied.HDisplay,
             (ULONG)Disp->Port0.Port0Applied.VDisplay, NowValid);
      return RKG_DISP_MODESET_LOST;
  }
}

// 第二个口回到提交前的模式（第一个口失败、本次已换过第二个口的模式或关过它的输出时）。提交前没有自己的输出时关掉这一次
// 点亮的输出、保留连接态（摘拓扑不是拔线）；有时经换模式入口换回，Back 为空（换不回就按 1080p60 重做，不再试别的），
// 测试开关不作用于这一次。返回 RKG_DISP_MODESET_BACK 或 _LOST。PASSIVE，调用方不持锁。
static uint32_t
RkgDispCommitPort1Back (PRKG_DISP Disp, CONST RKG_DISP_COMMIT_PREV *Prev)
{
  RKG_DISP_EDID_MODE Applied;
  PCSTR              Why = NULL;
  uint32_t           SetRes = RKG_DISP_MODESET_REFUSED;

  if (Prev->Port1AppliedValid == 0) {
    RkgDispPort1OffKeepConnected(Disp, TRUE);
    GpuLog('I', RKG_DISP_LOG_MODE " port 1 back: port 1 had no output of its own before this commit; turned off again "
           "(connected state kept)");
    return RKG_DISP_MODESET_BACK;
  }
  RkgLockAcquire(&Disp->Lock);
  Disp->Port1.Port1LayerBound = 0;                   // 换模式入口第一件事就是解绑 ESMART0
  RkgLockRelease(&Disp->Lock);
  {
    uint32_t PrevStereo = RkgDispCommitPrevStereo(Prev, RKG_DISP_PORT1);

    if (RkgDispPort1SetMode(Disp, &Prev->Port1Applied, NULL, PrevStereo, PrevStereo, 0u, &Applied, &Why, &SetRes)) {
      GpuLog('I', RKG_DISP_LOG_MODE " port 1 back: %ux%u clk %u khz (the pre-commit mode) applied again",
             (ULONG)Applied.HDisplay, (ULONG)Applied.VDisplay, (ULONG)Applied.ClockKhz);
      return RKG_DISP_MODESET_BACK;
    }
  }
  GpuLog('W', RKG_DISP_LOG_MODE " port 1 back: changing back to the pre-commit mode %ux%u clk %u khz failed (%s); port 1 is "
         "at %ux%u clk %u khz (0x0 = off)", (ULONG)Prev->Port1Applied.HDisplay, (ULONG)Prev->Port1Applied.VDisplay,
         (ULONG)Prev->Port1Applied.ClockKhz, (Why != NULL) ? Why : "unknown step", (ULONG)Applied.HDisplay,
         (ULONG)Applied.VDisplay, (ULONG)Applied.ClockKhz);
  return RKG_DISP_MODESET_LOST;
}

// 日志用的结果名（RKG_DISP_MODESET_*）。
static PCSTR
RkgDispCommitResultName (uint32_t Res)
{
  switch (Res) {
    case RKG_DISP_MODESET_SAME:
      return "no mode change";
    case RKG_DISP_MODESET_OK:
      return "requested mode applied";
    case RKG_DISP_MODESET_REFUSED:
      return "refused, no register written";
    case RKG_DISP_MODESET_BACK:
      return "failed, back to the pre-commit mode";
    case RKG_DISP_MODESET_LOST:
      return "failed, NOT back to the pre-commit mode";
    default:
      return "unknown result";
  }
}

// 提交失败之后排恢复。dxgkrnl 收到失败后先撤掉这个源的全部路径提交一次，再提交同一个模式；再失败就让这个源留在没有
// 路径的状态，不换回提交前的 VidPn（docs/external/dxgkrnl/vidpn-modes.md 的"提交失败"）。这里只记请求与时刻，到点之后
// 目标是不是真的被撤掉、要不要按拔掉读，由热插拔线程判（dispout_hpd.c 的 RkgDispHpdRecoverPort）。哪些口排、哪些口
// 不排由 RkgDispCalcRecoverArm 定：Involved 是本次提交涉及的口，Reapply 是本次提交用掉的"接回之后重新套用"位，
// Hold 是挂起的口。接回之后重新套用的那一次也失败的口从这里起挂起：系统一轮会送多次提交，每次都失败时再排恢复就成了
// 每隔几秒一次的模拟拔插（理由见 dispout_hpd.h 的恢复一节）。每个结论写一行。PASSIVE，调用方不持锁。
static VOID
RkgDispCommitArmRecover (PRKG_DISP Disp, ULONG Involved, ULONG Reapply)
{
  uint32_t GiveUp = 0u;
  uint32_t Held = 0u;
  uint32_t NoHpd = 0u;
  uint32_t Arm;
  ULONG64  Now = GpuNow100ns();
  ULONG    Sampled = Disp->Hpd.HpdPorts;
  ULONG    Hold;
  ULONG    P;

  Hold = (ULONG)InterlockedCompareExchange(&Disp->Recover.RecoverHold, 0, 0);
  Arm = RkgDispCalcRecoverArm(Involved, Reapply, Hold, Sampled, &GiveUp, &Held, &NoHpd);
  for (P = 0; P < RKG_DISP_TGT_COUNT; P++) {
    if ((Arm & RKG_DISP_PORT_BIT(P)) != 0u) {
      (VOID)InterlockedExchange64(&Disp->Recover.RecoverReqTime[P], (LONG64)Now);
    }
  }
  if (Arm != 0u) {
    (VOID)InterlockedOr(&Disp->Recover.RecoverReq, (LONG)Arm);
    GpuLog('I', RKG_DISP_LOG_VIDPN " commit: recovery armed for port mask 0x%lx: the os leaves a failed source without "
           "paths (after one retry through DxgkDdiCommitVidPn, or at once and without another call through "
           "DxgkDdiSetTimingsFromVidPn, where it only makes the source invisible); if a target has no visible source "
           "%u ms after the last failed commit, its port reads as unplugged for %u ms and then plugged again, and the "
           "os applies its saved configuration", (ULONG)Arm, (UINT)RKG_DISP_RECOVER_DELAY_MS,
           (UINT)RKG_DISP_RECOVER_UNPLUG_MS);
  }
  if (GiveUp != 0u) {
    // 先置挂起位再清请求：线程这一拍读到的要么是请求还在、要么是已经挂起，不会两头都不认这个口。
    (VOID)InterlockedOr(&Disp->Recover.RecoverHold, (LONG)GiveUp);
    (VOID)InterlockedAnd(&Disp->Recover.RecoverReq, ~(LONG)GiveUp);
    for (P = 0; P < RKG_DISP_TGT_COUNT; P++) {
      if ((GiveUp & RKG_DISP_PORT_BIT(P)) != 0u) {
        (VOID)InterlockedExchange(&Disp->Recover.RecoverHeldFails[P], 0);
      }
    }
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: port mask 0x%lx failed the commit that put it back after the commit-fail "
           "recovery: no second recovery; recovery held until a commit applies a mode to it or it is unplugged (it "
           "would loop otherwise); the os keeps the target out of the topology until then", (ULONG)GiveUp);
  }
  for (P = 0; P < RKG_DISP_TGT_COUNT; P++) {
    if ((Held & RKG_DISP_PORT_BIT(P)) != 0u) {
      LONG Count = InterlockedIncrement(&Disp->Recover.RecoverHeldFails[P]);

      if (Count == 1) {                          // 每次挂起只写第一行，之后只计数
        GpuLog('W', RKG_DISP_LOG_VIDPN " commit: port mask 0x%lx failed while its recovery is held (the recovery put the "
               "port back once and that commit failed): no recovery armed (%ld held failure(s); later ones are only "
               "counted)", (ULONG)RKG_DISP_PORT_BIT(P), Count);
      }
    }
  }
  if (NoHpd != 0u) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: port mask 0x%lx gets no commit-fail recovery: the hotplug thread does not "
           "sample it (HpdPorts 0x%lx, Port0Hotplug %lu); the os keeps the target out of the topology until the topology "
           "is applied again", (ULONG)NoHpd, Sampled, Disp->Hpd.Port0Hotplug);
  }
}

// 提交成功之后解除挂起。两次 RkgDispCommitHwCheck 都通过时调：Put = 本次提交给了模式的目标（ModeMask），系统把这个
// 口放回拓扑并给它套上了模式，挂起解除，下一次失败仍然排恢复。系统回退到只用另一个目标的那次成功提交不含这个口，
// 挂起留着（开发板实测：只用目标 1 的两次成功提交时，第一个口的挂起保留）。挂起位有变化时写
// 一行 I，写出挂起期间的失败数并把计数清 0。PASSIVE，调用方不持锁。
static VOID
RkgDispCommitClearHold (PRKG_DISP Disp, ULONG Put)
{
  ULONG Hold;
  ULONG Clear;
  ULONG P;
  LONG  Count;

  Hold = (ULONG)InterlockedCompareExchange(&Disp->Recover.RecoverHold, 0, 0);
  Clear = Hold & ~RkgDispCalcRecoverHold(Hold, 0u, Put, 0u);
  if (Clear == 0u) {
    return;
  }
  (VOID)InterlockedAnd(&Disp->Recover.RecoverHold, (LONG)~Clear);
  for (P = 0; P < RKG_DISP_TGT_COUNT; P++) {
    if ((Clear & RKG_DISP_PORT_BIT(P)) != 0u) {
      Count = InterlockedExchange(&Disp->Recover.RecoverHeldFails[P], 0);
      GpuLog('I', RKG_DISP_LOG_VIDPN " commit: port mask 0x%lx: commit-fail recovery hold cleared, a commit applied a "
             "mode to it (%ld held failure(s))", (ULONG)RKG_DISP_PORT_BIT(P), Count);
    }
  }
}

// 一段硬件动作做完之后调（第二个口之后一次，第一个口之后再一次）。各口的结果 Res（按口号，RKG_DISP_MODESET_*）由
// RkgDispCalcCommitResult 合成：没有口失败时返回 STATUS_SUCCESS、什么都不做。有口失败时，本次已换到请求模式的口换回提交前的
// 模式（Res 改为换回的结果），源记录退回提交前，第二个口回到了提交前的模式时按提交前的源补绑图层，写一行 W，排恢复
// （RkgDispCommitArmRecover；Involved、Reapply 原样传过去），返回 STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED。PASSIVE，
// 调用方不持锁。
static NTSTATUS
RkgDispCommitHwCheck (PRKG_DISP Disp, CONST RKG_DISP_COMMIT_PREV *Prev, CONST RKG_DISP_COMMIT_ONE *Plan, ULONG First,
                      ULONG Count, uint32_t *Res, ULONG Involved, ULONG Reapply)
{
  uint32_t BackMask = 0;
  uint32_t FailMask;
  ULONG    Feed1;

  if (RkgDispCalcCommitResult(Res, RKG_DISP_TGT_COUNT, &BackMask) == 0u) {
    return STATUS_SUCCESS;
  }
  // 先把线路格式记录退回提交前：换回提交前的模式时，换模式入口读到的必须是提交前的编码与色彩空间。
  RkgDispCommitPrevRestore(Disp, Prev, Plan, First, Count);
  if ((BackMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u) {
    Res[RKG_DISP_PORT1] = RkgDispCommitPort1Back(Disp, Prev);
  }
  if ((BackMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u) {
    Res[RKG_DISP_PORT0] = RkgDispCommitPort0Back(Disp, &Prev->Port0Applied, Prev->Port0AppliedValid,
                                                 RkgDispCommitPrevStereo(Prev, RKG_DISP_PORT0),
                                                 Prev->Port0AppliedPitch, Prev->Port0Win, &Prev->Port0Geom,
                                                 Prev->Port0GeomValid);
  }
  Feed1 = Prev->Feed[RKG_DISP_PORT1];
  if (Res[RKG_DISP_PORT1] == RKG_DISP_MODESET_BACK && Feed1 < RKG_DISP_SRC_COUNT &&
      Disp->Mon.PortPowerOff[RKG_DISP_PORT1] == 0) {
    RkgDispPort1DeskWant(Disp, Feed1, "commit-back");
    RkgDispPort1Bind(Disp, Feed1, "commit-back");
  }
  // 请求的模式没有生效的口（换回之后的结果）：时序提交入口只给这些口的路径报链路配置失败。
  FailMask = RkgDispCalcCommitFailMask(Res, RKG_DISP_TGT_COUNT);
  (VOID)InterlockedExchange(&Disp->Recover.CommitFailMask, (LONG)FailMask);
  GpuLog('W', RKG_DISP_LOG_VIDPN " commit: the hardware did not take the requested mode (port 0: %s; port 1: %s; failed "
         "port mask 0x%lx): source modes, visibility, target masks and feeds restored to before this commit; returning "
         "0x%08x (vidpn modality not supported)", RkgDispCommitResultName(Res[RKG_DISP_PORT0]),
         RkgDispCommitResultName(Res[RKG_DISP_PORT1]), (ULONG)FailMask,
         (ULONG)STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED);
  RkgDispCommitArmRecover(Disp, Involved, Reapply);
  return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
}

// ---- Commit 对第一个口做的硬件动作 ------------------------------------------------------------------------
// FirstPortModeset = 1、源 0 接目标 0 时换第一个口的时序。复制时目标 0 的路径与扩展一样走这里：两个口各用自己的
// VP 与时序，改 VP2 只影响目标 0 的画面。模式没变（与 Port0Applied 同一条时序、同一个窗口几何、同一个源）就一笔都不写。
// 第 1 步起失败时 SetMode 自己已经按快照写回、并排了 10 秒后的重写回；这里再经 RkgDispCommitPort0Back 回到提交前的
// 模式（提交前的模式就是固件时序时只记录，窗口有缩放时再写一次第 6 步）。*Result 给这个口的
// RKG_DISP_MODESET_*（调用方先置 RKG_DISP_MODESET_SAME）；不是 SAME、OK 时 Commit 判失败，见 RkgDispCommitHwCheck。
// 还没有生效模式（启动后第一次提交，或失败写回之后）时，要设的模式就是固件时序、PHY0 也没动过，
// 且窗口是 1:1 的固件窗口，就不写硬件，只把它记成生效模式（RkgDispCalcPort0KeepFw）。判断与记录在同一次持锁里做。
// Source 是这次提交之后为目标 0 提供像素的源（Plan 属于它），OldSource 是提交之前为目标 0 提供像素的源（没有源时为
// RKG_DISP_FEED_NONE）；时序与窗口几何都没变而源换了时只重写桌面窗口（RkgDispCalcPort0Change）。
// Test 是测试开关 DispTestCommitFail 的值。PASSIVE。SetMode 自己持 Disp->Lock，所以这里不拿锁做硬件动作。
static VOID
RkgDispCommitPort0Mode (PRKG_DISP Disp, CONST RKG_DISP_COMMIT_ONE *Plan, ULONG Source, ULONG OldSource,
                        ULONG BackStereo, ULONG Test, uint32_t *Result)
{
  RKG_DISP_EDID_MODE Desired;
  RKG_DISP_EDID_MODE Applied;
  RKG_DISP_WIN_GEOM  Geom;
  RKG_DISP_WIN_GEOM  AppliedGeom;
  PCSTR              Why = NULL;
  ULONG              WantW;
  ULONG              WantH;
  ULONG              WantPitch;
  ULONG              AppliedValid;
  ULONG              AppliedPitch;
  ULONG              LeftOff;
  LONG64             AppliedWin;
  uint32_t           AppliedGeomValid;
  uint32_t           SetRes = RKG_DISP_MODESET_REFUSED;
  ULONG              SnapClock;
  uint32_t           Scaling;
  uint32_t           Change;
  uint32_t           ChangeWhy = RKG_DISP_P0CHG_WHY_SAME;
  CHAR               OldSrcText[16];
  BOOLEAN            Found = FALSE;
  BOOLEAN            KeepFwTiming = FALSE;
  BOOLEAN            KeepFw = FALSE;
  BOOLEAN            TimingSame = FALSE;
  BOOLEAN            WireSame = TRUE;
  BOOLEAN            DeskMoved = FALSE;
  uint32_t           WantEnc = 0u;
  uint32_t           WantBits = 0u;
  uint32_t           NowEnc = 0u;
  uint32_t           NowBits = 0u;

  if (Disp == NULL || Plan == NULL || Plan->HasMode == 0) {
    return;                                    // 源 0 不在新拓扑里或没有 pinned 模式：不访问硬件
  }
  if (Disp->FirstPortModeset == 0) {
    return;                                    // 开关为 0：第一个口只有 Start 那一次只读快照
  }
  RtlZeroMemory(&Desired, sizeof(Desired));
  if ((Plan->TargetMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) == 0) {
    return;                                    // 源 0 没接目标 0：第一个口不归这次提交管
  }
  // 源模式（主表面）的宽高由系统选，目标有效区是目标 0 的路径 pin 的尺寸；两者不同时由本口桌面窗口缩放。
  // 要设的是记账时在目标 0 报告给系统的模式表里精确对上的那一条（Plan->TgtMode[0]，同一组有效区、总尺寸、像素时钟与
  // 有理数刷新率）。固件模式在表里时排第一，“与固件时序相同则只记录”的判定按它比。没有这一条（目标 0 退回接管模式、
  // 没有 EDID 模式表，或目标模式没 pin）时第一个口的模式不归这次提交管。
  WantW = (Plan->TgtW[RKG_DISP_PORT0] != 0) ? Plan->TgtW[RKG_DISP_PORT0] : Plan->Mode.Width;
  WantH = (Plan->TgtH[RKG_DISP_PORT0] != 0) ? Plan->TgtH[RKG_DISP_PORT0] : Plan->Mode.Height;
  WantPitch = Plan->Mode.Pitch;
  Found = (Plan->TgtModeOk[RKG_DISP_PORT0] != 0) ? TRUE : FALSE;
  if (Found) {
    Desired = Plan->TgtMode[RKG_DISP_PORT0];
  }
  RkgLockAcquire(&Disp->Lock);
  Applied = Disp->Port0.Port0Applied;
  AppliedValid = Disp->Port0.Port0AppliedValid;
  AppliedPitch = Disp->Port0.Port0AppliedPitch;      // 与 Applied、窗口一起是提交前的样子，换回时用
  LeftOff = (ULONG)(InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0) != 0 ||
                    InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0) != 0);
  AppliedWin = InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0);
  AppliedGeom = Disp->Port0.Port0Geom;
  AppliedGeomValid = Disp->Port0.Port0GeomValid;
  SnapClock = Disp->Port0.Port0SnapClockKhz;
  // 本次提交的窗口几何：源取提交模式，目标有效区取目标 0 的路径，缩放计划是提交记账时算好的那一份。
  // 目标模式没 pin 时没有缩放，几何按 1:1 给（与改动前相同）。
  Scaling = Plan->TgtScaling[RKG_DISP_PORT0];
  if (Scaling == 0u) {
    Scaling = RKG_DISP_SCALE_IDENTITY;
  }
  if (Plan->TgtW[RKG_DISP_PORT0] != 0u && Plan->TgtH[RKG_DISP_PORT0] != 0u &&
      Plan->TgtPlan[RKG_DISP_PORT0].Result == RKG_DISP_SCALE_OK) {
    Geom.SrcW = Plan->Mode.Width;
    Geom.SrcH = Plan->Mode.Height;
    Geom.Pitch = Plan->Mode.Pitch;
    Geom.DstW = Plan->TgtW[RKG_DISP_PORT0];
    Geom.DstH = Plan->TgtH[RKG_DISP_PORT0];
    Geom.Plan = Plan->TgtPlan[RKG_DISP_PORT0];
  } else {
    RkgDispCalcGeomIdentity(Plan->Mode.Width, Plan->Mode.Height, Plan->Mode.Pitch, &Geom);
  }
  if (Found) {
    // 固件时序取 Start 读回的 VP2 时序（之后只读）与快照时钟；Port0PhyTouched 由换模式与写回在这把锁里改。
    // Port0LeftOff 非 0 表示第一个口停在关输出态（VP2 待机、PHY0 复位），既不能沿用固件时序也不能算时序相同，
    // 本次提交必须走换模式重新点亮。
    KeepFwTiming = (BOOLEAN)(LeftOff == 0 &&
                             RkgDispCalcPort0KeepFw(&Desired, AppliedValid, Disp->Port0.Port0PhyTouched, SnapClock,
                                                    Disp->Post.Timing.Valid, Disp->Post.Timing.HTotalHsEnd,
                                                    Disp->Post.Timing.HactStEnd, Disp->Post.Timing.VTotalVsEnd,
                                                    Disp->Post.Timing.VactStEnd, Disp->Post.Timing.DspCtrl) != 0u);
    // 线路编码与位深并入时序比较：要出的与实际在出的不同时按换模式处理（固件时序只出 RGB 8 位，沿用固件时序也要
    // 线路格式相同）。
    WireSame = RkgDispModeWireSame(Disp, RKG_DISP_PORT0, &Desired, (uint32_t)Plan->Stereo, &WantEnc, &WantBits,
                                   &NowEnc, &NowBits);
    KeepFwTiming = (BOOLEAN)(KeepFwTiming != FALSE && WireSame != FALSE);
    if (LeftOff == 0 && AppliedValid != 0 && RkgDispCalcModeSame(&Desired, &Applied) != 0u && WireSame != FALSE) {
      TimingSame = TRUE;
    } else if (LeftOff == 0 && AppliedValid == 0 && KeepFwTiming != FALSE) {
      TimingSame = TRUE;
    }
    // 还没有生效模式（启动后第一次提交，或失败写回之后）的提交沿用固件时序（1:1 只记录，或要缩放只做第 6 步）时不经
    // 点亮：在这里补写第一个口的位深结论行，日志里才有第一个口在出几位、为什么，与换模式点亮时那一行同一格式。
    if (RkgDispCalcPort0WireNote((uint32_t)AppliedValid, (KeepFwTiming != FALSE) ? 1u : 0u,
                                 (uint32_t)Disp->Mon.PortPowerOff[RKG_DISP_PORT0]) != 0u) {
      RkgDispModeWireNote(Disp, RKG_DISP_PORT0, &Desired, (uint32_t)Plan->Stereo);
    }
    // 沿用固件时序只在窗口就是固件的 1:1 窗口时成立：源宽高等于有效区（缩放为 Identity）。时序相同而窗口
    // 不同（例如源 3840×2160 缩到 1080p 的有效区）时走只做第 6 步。
    KeepFw = (BOOLEAN)(KeepFwTiming != FALSE && Scaling == RKG_DISP_SCALE_IDENTITY);
    if (KeepFw) {
      Disp->Port0.Port0Applied = Desired;
      Disp->Port0.Port0AppliedValid = 1;
      // 图层没写。目标 0 报的行距是系统给主表面分配的行距（RkgDispCalcPrimaryPitch），1080p 是 7680，与固件窗口相同；
      // 只在 Port0Win 不知道时用。几何按 1:1 记下，下一次提交按它比窗口。
      Disp->Port0.Port0AppliedPitch = WantPitch;
      Disp->Port0.Port0Geom = Geom;
      Disp->Port0.Port0GeomValid = 1;
    }
  }
  RkgLockRelease(&Disp->Lock);
  if (!Found) {
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit: %lux%lu has no target 0 mode from the edid mode list (no pinned "
           "target mode, or target 0 reports the takeover mode); no hardware change", WantW, WantH);
    return;
  }
  if (!WireSame) {
    if (WantEnc != NowEnc || WantBits != NowBits) {
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit: the wire format changes (%s %lu bit -> %s %lu bit): the timing "
             "counts as changed, mode change", RkgDispCalcYuvName(NowEnc), (ULONG)NowBits, RkgDispCalcYuvName(WantEnc),
             (ULONG)WantBits);
    } else {
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit: the stereo/vsi state changes (stereo %lu) at the same wire "
             "format: the timing counts as changed, mode change", Plan->Stereo);
    }
  }
  if (KeepFw) {
    // 这一行故意不带 "port 0 commit"：上板据"第一次提交之后没有 port 0 commit 行"判没有重配。
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 keeps the firmware timing: %lux%lu clk %lu khz total %lux%lu is what the "
           "firmware set (snapshot clock %lu khz); no register written, the window is 1:1 with the active area, phy0 "
           "untouched, recorded as the applied mode",
           WantW, WantH, (ULONG)Desired.ClockKhz, (ULONG)Desired.HTotal, (ULONG)Desired.VTotal, SnapClock);
    // 线路格式与固件相同（不同时上面已按换模式处理）。固件不开第一个口的音频包，这一档（启动后第一次提交，含重启 GPU 设备之后）又不经换模式那一次配置：在同一把锁里
    // 按切换之后的字符率补开，已开着且字符率没变时不写。
    if (Disp->Mon.PortPowerOff[RKG_DISP_PORT0] == 0) {
      RkgLockAcquire(&Disp->Lock);
      RkgDispModePort0AudioEnsure(Disp, RKG_DISP_AUDIO_AT_KEEP_FW);
      RkgLockRelease(&Disp->Lock);
    }
    // 沿用固件时序：第一个口没动过 PHY0，引擎按接管时读回的四个字记名义时序。
    RkgDispVrrNoteAppliedTarget(Disp, RKG_DISP_PORT0);
    // 这一档不经第 6 步：桌面记录被整组写回带回 ESMART2 时在这里搬回 CLUSTER2，并按本次的几何重新记窗口的待写描述
    // （搬回时两个窗口都关了，翻页按描述整张表打开）。显示器关着时不搬：唤醒重做六步，第 6 步自己搬。
    if (Disp->Mon.PortPowerOff[RKG_DISP_PORT0] == 0 && RkgDispCommitPort0DeskReclaim(Disp, &Geom, "commit") &&
        !RkgDispPort0LayerOnly(Disp, &Geom, &Why)) {
      GpuLog('W', RKG_DISP_LOG_MODE " port 0 commit: the window description %lux%lu pitch %lu could not be recorded after "
             "the desktop record moved back to cluster2 (%s); the window stays closed until the next commit",
             (ULONG)Geom.SrcW, (ULONG)Geom.SrcH, (ULONG)Geom.Pitch, (Why != NULL) ? Why : "unknown step");
    }
    return;
  }
  // 生效时序、源号与窗口几何分开比较：都相同不写；时序相同而源号或窗口不同只做第 6 步；时序不同做六步。
  // 提交前的几何取上面持锁时读到的记录（AppliedGeom）。
  Change = RkgDispCalcPort0Change((TimingSame != FALSE) ? 1u : 0u, OldSource, AppliedGeomValid, &AppliedGeom, Source,
                                  &Geom, &ChangeWhy);
  // 时序不变的提交不经第 6 步：桌面记录被整组写回带回 ESMART2 时在这里搬回 CLUSTER2（RkgDispCommitPort0DeskReclaim）。
  // 搬回时两个窗口都关了，所以"都相同、不写"的一档改为只重写桌面窗口，按本次的几何重新记待写描述。显示器关着时不搬：
  // 那时只记录模式，唤醒重做六步，第 6 步自己搬。
  if (Change != RKG_DISP_P0CHG_MODE &&
      RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_COMMIT, RKG_DISP_PORT0, Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
                            Disp->Mon.PortPowerOff[RKG_DISP_PORT1]) != RKG_DISP_PWR_ACT_RECORD &&
      RkgDispCommitPort0DeskReclaim(Disp, &Geom, "commit")) {
    DeskMoved = TRUE;
    Change = RKG_DISP_P0CHG_LAYER;
  }
  if (Change == RKG_DISP_P0CHG_NONE) {
    // 已经是这条时序、这个线路格式、这个源与这个窗口：不动模式。
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit: %lux%lu clk %u khz and the window geometry are both unchanged "
           "(source %lu %lux%lu pitch %lu, target rect (%lu,%lu,%lu,%lu) in %lux%lu): no register written",
           WantW, WantH, (ULONG)Desired.ClockKhz, Source, (ULONG)Geom.SrcW, (ULONG)Geom.SrcH, (ULONG)Geom.Pitch,
           (ULONG)Geom.Plan.DstX, (ULONG)Geom.Plan.DstY, (ULONG)Geom.Plan.DstW, (ULONG)Geom.Plan.DstH,
           (ULONG)Geom.DstW, (ULONG)Geom.DstH);
    // 窗口的待写描述就是本次提交要的这一份（还没写成时由后到的翻页仍然写）：不改它。
    // 音频包同样补开：显示器重新接上之后系统的那一次提交通常就是这一档（同一条模式不重配），插拔已把音频包记成
    // 未打开。已开着且字符率没变时不写。
    if (Disp->Mon.PortPowerOff[RKG_DISP_PORT0] == 0) {
      RkgLockAcquire(&Disp->Lock);
      RkgDispModePort0AudioEnsure(Disp, RKG_DISP_AUDIO_AT_SAME);
      RkgLockRelease(&Disp->Lock);
    }
    // 时序没变：这一次没有写组（提交 VidPn 在时序相同时一笔寄存器都不写），寄存器里可能
    // 还是拉长的值。不重记，按退出处理：模式 NOMINAL、置"过期"位、记下"帧开始写 Vnom"、当前值未知。
    RkgDispVrrCommitSameTiming(Disp, RKG_DISP_PORT0);
    return;
  }
  // 显示器关闭期间收到提交时，第一个口仅保存目标模式、行距与本次提交的完整窗口几何（Port0Geom / Port0GeomValid），
  // 不写寄存器也不向翻页发布 DeskGeom[0]。不再调用 RkgDispPort0DeskWant(Disp, NULL, 0u, …)：当源与目标尺寸不同
  // （例如复制模式 1920x1080 缩放到 3840x2160）时，清掉 Port0GeomValid 与 Port0Win 会导致唤醒回退按目标宽高与源行距
  // 反推而失败，同时会把关停 LAYER_OFF 留下的 Port0WantDone = 0 错误置返回 1。
  if (RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_COMMIT, RKG_DISP_PORT0, Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
                            Disp->Mon.PortPowerOff[RKG_DISP_PORT1]) == RKG_DISP_PWR_ACT_RECORD) {
    RKG_DISP_WIN_GEOM RecGeom;
    uint32_t          RecValid = RkgDispCalcPowerPort0Record(&Geom, &Desired, &RecGeom);

    RkgLockAcquire(&Disp->Lock);
    Disp->Port0.Port0Applied = Desired;
    Disp->Port0.Port0AppliedValid = 1;
    Disp->Port0.Port0AppliedPitch = WantPitch;
    if (RecValid != 0u) {
      Disp->Port0.Port0Geom = RecGeom;
      Disp->Port0.Port0GeomValid = 1;
    } else {
      Disp->Port0.Port0GeomValid = 0;
    }
    RkgLockRelease(&Disp->Lock);
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit: %lux%lu clk %u khz recorded (source %lu %lux%lu pitch %lu, target "
           "rect (%lu,%lu,%lu,%lu) in %lux%lu, geom valid %lu), no register written: %s (PortPowerOff %lu, "
           "PortResumeRetry %lu)",
           WantW, WantH, (ULONG)Desired.ClockKhz, Source, (ULONG)Geom.SrcW, (ULONG)Geom.SrcH, (ULONG)Geom.Pitch,
           (ULONG)Geom.Plan.DstX, (ULONG)Geom.Plan.DstY, (ULONG)Geom.Plan.DstW, (ULONG)Geom.Plan.DstH,
           (ULONG)Geom.DstW, (ULONG)Geom.DstH, (ULONG)RecValid,
           RkgDispCalcCommitRecordWhyName(RkgDispCalcCommitRecordWhy(Disp->Mon.PortResumeRetry[RKG_DISP_PORT0])),
           Disp->Mon.PortPowerOff[RKG_DISP_PORT0], Disp->Mon.PortResumeRetry[RKG_DISP_PORT0]);
    return;
  }
  if (Change == RKG_DISP_P0CHG_LAYER) {
    // 生效时序不变：不访问 PHY0、不重写 VP2 时序、不写 hdmi0；只重写当前桌面窗口并提交。
    if (ChangeWhy == RKG_DISP_P0CHG_WHY_SOURCE) {
      if (OldSource < RKG_DISP_SRC_COUNT) {
        (VOID)RtlStringCbPrintfA(OldSrcText, sizeof(OldSrcText), "%lu", OldSource);
      } else {
        (VOID)RtlStringCbPrintfA(OldSrcText, sizeof(OldSrcText), "none");
      }
      GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit: source changed %s -> %lu: the timing and the window geometry are "
             "unchanged, but the window description belongs to the previous source; the window is recorded again for "
             "source %lu and its next flip writes the scan address, pitch, format and afbc bits", OldSrcText, Source,
             Source);
    }
    GpuLog('I', RKG_DISP_LOG_MODE " port 0 commit: %lux%lu clk %u khz is already the active timing; %s (source %lu "
           "%lux%lu pitch %lu, target rect (%lu,%lu,%lu,%lu) in %lux%lu): layer only",
           WantW, WantH, (ULONG)Desired.ClockKhz,
           DeskMoved ? "the desktop window record moved back to cluster2" : RkgDispCalcPort0ChangeWhyName(ChangeWhy),
           Source, (ULONG)Geom.SrcW,
           (ULONG)Geom.SrcH, (ULONG)Geom.Pitch, (ULONG)Geom.Plan.DstX, (ULONG)Geom.Plan.DstY, (ULONG)Geom.Plan.DstW,
           (ULONG)Geom.Plan.DstH, (ULONG)Geom.DstW, (ULONG)Geom.DstH);
    if (!RkgDispPort0LayerOnly(Disp, &Geom, &Why)) {
      GpuLog('W', RKG_DISP_LOG_MODE " port 0 commit: layer only failed (%s); the commit fails, going back to the "
             "pre-commit mode after the snapshot write back", (Why != NULL) ? Why : "unknown step");
      SetRes = RkgDispCommitPort0Back(Disp, &Applied, AppliedValid, BackStereo, AppliedPitch, AppliedWin,
                                      &AppliedGeom, AppliedGeomValid);
      *Result = SetRes;
      return;
    }
    // 只做第 6 步不访问 hdmi0 的链路，音频包也不经换模式那一次配置：记下生效模式之后在同一把锁里补开（第一次提交的
    // 源与有效区不同时走这一档，固件不开音频包），已开着且字符率没变时不写。
    RkgLockAcquire(&Disp->Lock);
    Disp->Port0.Port0Applied = Desired;
    Disp->Port0.Port0AppliedValid = 1;
    Disp->Port0.Port0AppliedPitch = WantPitch;
    RkgDispModePort0AudioEnsure(Disp, RKG_DISP_AUDIO_AT_LAYER);
    RkgLockRelease(&Disp->Lock);
    // 只做第 6 步：时序寄存器没写（提交 VidPn 在时序相同时一笔寄存器都不写，这里只重写窗口），寄存器里
    // 可能还是拉长的值。不重记，按退出处理：模式 NOMINAL、置"过期"位、记下"帧开始写 Vnom"、当前值未知。
    RkgDispVrrCommitSameTiming(Disp, RKG_DISP_PORT0);
    *Result = RKG_DISP_MODESET_OK;
    return;
  }
  if (!RkgDispPort0SetMode(Disp, &Desired, &Geom, (uint32_t)Plan->Stereo, (uint32_t)BackStereo,
                           RkgDispCalcTestCommitFail(Test, RKG_DISP_PORT0, 0u), &Why, &SetRes)) {
    // 写回成没成由 SetMode 自己那几行说明（核对失败一笔不写、重写回线程没等到时不写回）。写过硬件时再回到提交前的模式。
    GpuLog('W', RKG_DISP_LOG_MODE " port 0 commit: %lux%lu was not applied (%s); the commit fails, %s", WantW, WantH,
           (Why != NULL) ? Why : "unknown step",
           (SetRes == RKG_DISP_MODESET_REFUSED) ? "no register written, port 0 stays at the pre-commit mode" :
                                                  "going back to the pre-commit mode after the snapshot write back");
    if (SetRes != RKG_DISP_MODESET_REFUSED) {
      SetRes = RkgDispCommitPort0Back(Disp, &Applied, AppliedValid, BackStereo, AppliedPitch, AppliedWin,
                                      &AppliedGeom, AppliedGeomValid);
    }
    *Result = SetRes;
    return;
  }
  // 记下图层行距，目标 0 离开拓扑时用它判端口 0 能否扫描固件帧缓冲（Port0Applied 没有行距）。
  RkgLockAcquire(&Disp->Lock);
  Disp->Port0.Port0AppliedPitch = WantPitch;
  RkgLockRelease(&Disp->Lock);
  // 换模式成功：刚写进去的时序交给引擎（清掉写组置的"过期"位，模式清成 NOMINAL）。
  RkgDispVrrNoteAppliedTarget(Disp, RKG_DISP_PORT0);
  *Result = RKG_DISP_MODESET_OK;
}

// ---- 目标 0 离开拓扑后端口 0 改扫固件帧缓冲 ----------------------------------------------------------------
// 目标 0 由某个源变为无源时，翻页不再写端口 0，端口 0 会停在那个源的旧缓冲上；源再换模式时，端口 0 按旧几何扫新
// 行距，画面就会错乱。这里把端口 0 换成固件帧缓冲：只写 MST 与 CFG_DONE（RkgDispPort0ScanToFw），不改时序、
// 不动源记录。要不要换、能不能换由两个纯函数判（dispout_calc.c）；每种结果写一行：哪个口、旧地址、新地址、为什么。
// 目标 0 再进拓扑时下一次翻页按位图写回源的地址，这里不管。目标 0 一直没有源时只读一次端口 0 记下它在扫哪里，
// 上板据此核对第二台换模式时端口 0 没被动过。由 Commit 在复制退出之后调。PASSIVE，换地址时不持锁（轮询要睡）。
static VOID
RkgDispCommitPort0Left (PRKG_DISP Disp, ULONG OldFeed, ULONG NewFeed)
{
  RKG_DISP_EDID_MODE Applied;
  ULONG              AppliedValid;
  ULONG              AppliedPitch;
  ULONG              PhyTouched;
  ULONG              FwW;
  ULONG              FwH;
  ULONG              FwPitch;
  ULONG64            Win;
  uint32_t           WinW;
  uint32_t           WinH;
  uint32_t           WinP;
  ULONG64            Cur = 0;
  NTSTATUS           St;
  BOOLEAN            RollbackOk = FALSE;
  const char        *Why = NULL;

  // 当目标 0 在端口 0 不出帧期间（电源关停、关输出态或 VP2 待机/无像素时钟）离开拓扑时，VP2 无像素时钟，
  // 写入固件扫描地址会等满 100 ms 的 CFG_DONE 超时并失败。因此不调用 RkgDispPort0ScanToFw，并在持 Disp->Lock 下清零
  // Port0GeomValid 与 Port0AppliedValid，避免后续唤醒带起已离开拓扑的旧模式与旧几何。
  if (OldFeed < RKG_DISP_SRC_COUNT && NewFeed >= RKG_DISP_SRC_COUNT && RkgDispPort0NotScanning(Disp)) {
    ULONG LeftOff = (ULONG)InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0);
    ULONG VpStandby = (ULONG)InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0);

    RkgLockAcquire(&Disp->Lock);
    AppliedValid = Disp->Port0.Port0AppliedValid;
    Disp->Port0.Port0GeomValid = 0;
    Disp->Port0.Port0AppliedValid = 0;
    RkgLockRelease(&Disp->Lock);
    GpuLog('I', RKG_DISP_LOG_VIDPN " commit: target 0 left the topology (source %lu -> none) while port 0 is off "
           "(PortPowerOff %lu, Port0LeftOff %lu, Port0VpStandby %lu, PortResumeRetry %lu): scan address not switched "
           "(vp2 has no pixel clock), Port0AppliedValid %lu -> 0 and Port0GeomValid cleared", OldFeed,
           Disp->Mon.PortPowerOff[RKG_DISP_PORT0], LeftOff, VpStandby, Disp->Mon.PortResumeRetry[RKG_DISP_PORT0], AppliedValid);
    return;
  }

  if (RkgDispCalcPort0ToFw(OldFeed, NewFeed, Disp->Post.FwScanPa, &Why) == 0) {
    if (Why == NULL) {
      if (NewFeed >= RKG_DISP_SRC_COUNT && Disp->Vop2 != NULL && RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa) != 0) {
        Cur = RkgDispReadBase(Disp, RKG_DISP_PORT0);
        GpuLog('I', RKG_DISP_LOG_VIDPN " commit: target 0 still has no source; port 0 scan address 0x%016llx (%s), "
               "not written", (ULONGLONG)Cur, (Cur == Disp->Post.FwScanPa) ? "the firmware framebuffer" : "NOT the firmware "
               "framebuffer");
      }
      return;                                  // 目标 0 有源：翻页仍然写端口 0
    }
    if (Disp->Vop2 != NULL) {
      Cur = RkgDispReadBase(Disp, RKG_DISP_PORT0);
    }
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: port 0 scan address kept at 0x%016llx, not switched to the firmware "
           "framebuffer 0x%016llx: target 0 left the topology (source %lu -> none) but %s", (ULONGLONG)Cur,
           (ULONGLONG)Disp->Post.FwScanPa, OldFeed, Why);
    return;
  }

  RkgLockAcquire(&Disp->Lock);
  Applied = Disp->Port0.Port0Applied;
  AppliedValid = Disp->Port0.Port0AppliedValid;
  AppliedPitch = Disp->Port0.Port0AppliedPitch;
  // 已生效但 PHY0 没动过：第一次提交只记录了固件模式，端口 0 跑的是固件时序，括注写 firmware。
  PhyTouched = Disp->Port0.Port0PhyTouched;
  RkgLockRelease(&Disp->Lock);
  // 固件帧缓冲的几何：接管时的回执，回执不可用时是 FwScanPa + VP2 读回时序（RkgDispPostTakeoverMode）。
  FwW = (ULONG)Disp->Post.AcquireInfo.Width;
  FwH = (ULONG)Disp->Post.AcquireInfo.Height;
  FwPitch = (ULONG)Disp->Post.AcquireInfo.Pitch;
  // 按端口 0 当前桌面窗口的记录比长度（DeskCluster bit0 换到 CLUSTER2 后是同一份几何记录）；窗口不知道（0）
  // 时 FwFit 按已生效的模式判。
  Win = (ULONG64)InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0);
  if (RkgDispCalcPort0FwFit((uint64_t)Win, AppliedValid, Applied.HDisplay, Applied.VDisplay, AppliedPitch, FwW, FwH,
                            FwPitch, &Why) == 0) {
    (VOID)RkgDispCalcPort0WinUnpack((uint64_t)Win, &WinW, &WinH, &WinP);
    Cur = RkgDispReadBase(Disp, RKG_DISP_PORT0);
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: port 0 scan address kept at 0x%016llx, not switched to the firmware "
           "framebuffer 0x%016llx: target 0 left the topology (source %lu -> none) but %s (window %lux%lu pitch %lu = "
           "%llu bytes%s; framebuffer %lux%lu pitch %lu = %llu bytes; applied %lux%lu pitch %lu, record %lu)",
           (ULONGLONG)Cur, (ULONGLONG)Disp->Post.FwScanPa, OldFeed, Why, (ULONG)WinW, (ULONG)WinH, (ULONG)WinP,
           (ULONGLONG)WinP * WinH, (WinP != 0u) ? "" : " (not known)", FwW, FwH, FwPitch, (ULONGLONG)FwPitch * FwH,
           (ULONG)Applied.HDisplay, (ULONG)Applied.VDisplay, AppliedPitch, AppliedValid);
    return;
  }

  St = RkgDispPort0ScanToFw(Disp, &Cur, &RollbackOk);
  if (St == STATUS_DEVICE_NOT_READY) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: port 0 not switched to the firmware framebuffer 0x%016llx: target 0 left "
           "the topology (source %lu -> none) but vop2 is not mapped", (ULONGLONG)Disp->Post.FwScanPa, OldFeed);
  } else if (NT_SUCCESS(St) && Cur == Disp->Post.FwScanPa) {
    GpuLog('I', RKG_DISP_LOG_VIDPN " commit: port 0 scan address is already the firmware framebuffer 0x%016llx (no "
           "write): target 0 left the topology (source %lu -> none)", (ULONGLONG)Cur, OldFeed);
  } else if (NT_SUCCESS(St)) {
    // 没换过模式时端口 0 的时序与图层就是固件的，打出来的几何与缓冲相同。
    GpuLog('I', RKG_DISP_LOG_VIDPN " commit: port 0 scan address 0x%016llx -> 0x%016llx (firmware framebuffer) "
           "confirmed: target 0 left the topology (source %lu -> none); port 0 mode %lux%lu pitch %lu (%s) fits the "
           "framebuffer %lux%lu pitch %lu; mst and cfg_done only, timing unchanged", (ULONGLONG)Cur,
           (ULONGLONG)Disp->Post.FwScanPa, OldFeed, (AppliedValid != 0) ? (ULONG)Applied.HDisplay : FwW,
           (AppliedValid != 0) ? (ULONG)Applied.VDisplay : FwH, (AppliedValid != 0) ? AppliedPitch : FwPitch,
           (AppliedValid != 0 && PhyTouched != 0) ? "applied by the port 0 mode change" : "firmware", FwW, FwH,
           FwPitch);
  } else {
    // 不置 Leaked：端口 0 停着的是那个源仍在用的主表面，不是要还给系统的块；停设备时交还再试一次。
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: port 0 scan address 0x%016llx -> 0x%016llx (firmware framebuffer) FAILED "
           "(status 0x%08x), rollback %s: target 0 left the topology (source %lu -> none); port 0 %s",
           (ULONGLONG)Cur, (ULONGLONG)Disp->Post.FwScanPa, (ULONG)St, RollbackOk ? "confirmed" : "NOT confirmed", OldFeed,
           RollbackOk ? "stays at the old address" : "scan address unknown");
  }
}

// ---- DPA-OUT-TGT-SET：提交里目标 2（DP）的硬件动作 ----------------------------------------------------------------
// 按本次提交钉住的目标 2 模式换 VP0 的模式并训练链路。要点：
//   * 模式取记账时在目标 2 报告给系统的模式表里精确对上的那一条（Plan->TgtMode[2]，与第二个口同一个来源）。
//     没 pin 时目标 2 的输出保持现状，只写一行。
//   * 与 DpApplied 相同就不动硬件：换模式要关流、重训链路（可达数百毫秒），每次都做画面会闪。
//   * 地址取源与这次提交同号的扫描地址（RkgDispSrcScanPa）；没有地址时 VP0 点亮但不绑窗口，翻页那一笔再绑。
//   * 失败在 RkgDispDpSetMode 里收尾（VP0 待机、清接口位、报断开），不影响提交结果：目标 2 的链路与时钟都是接上时
//     才知道的量，没有回退到提交前模式的余地。
//   * 整卡复位关窗标记（目标 2 那一份）按"按记录写窗口"一支（RKG_DISP_DESKEN_REPLAY）取处置，先取处置、后读地址：
//     复位之后的翻页先记地址、后把标记改为 RECORDED（dispout_flip.c 的 RkgDispFlipDpTdrDesk），这个次序下读到
//     RECORDED 时读到的地址一定是复位之后的。交不交地址、清不清标记由纯函数 RkgDispCalcDpLitPa 定：处置为 HOLD（标记
//     OLD：记录是复位前的主表面）或 OFF（源不可见）时点亮照做（时序、时钟、链路训练与视频流是提交要求的换模式），只是
//     不把地址交给点亮：点亮在没有地址时不写 CLUSTER0 的窗口与混合级（窗口保持关，复位时已按光圈关过），由随后的第一笔
//     翻页按可见状态写整张表并清标记；标记不动。处置为 ON（标记 RECORDED、源可见）时按记录的地址点亮，点亮成功且送了
//     地址才清标记。标记清着时照现行。
// PASSIVE，调用方不持 Disp->Lock。
static VOID
RkgDispCommitDpMode (PRKG_DISP Disp, CONST RKG_DISP_COMMIT_ONE *Plan, ULONG Source)
{
  RKG_DISP_DESKEN_PLAN EnPlan;
  RKG_DISP_EDID_MODE Desired;
  ULONG64            Pa;
  ULONG64            RecPa;                  // 按记录取到的扫描地址（RkgDispSrcScanPa）
  uint64_t           LitPa = 0u;             // 交给点亮的扫描地址（RkgDispCalcDpLitPa）
  NTSTATUS           St;
  uint32_t           TdrWas;
  uint32_t           Clear;
  uint32_t           Same = 0u;
  uint32_t           WantEnc = RKG_DISP_WIRE_RGB;
  uint32_t           WantBits = 8u;
  uint32_t           WantCs = RKG_DP_CS_SDR;
  uint32_t           NowEnc = RKG_DISP_WIRE_RGB;
  uint32_t           NowBits = 8u;
  uint32_t           NowCs = RKG_DP_CS_SDR;
  uint32_t           WireSame = 1u;
  uint32_t           CsRedo = 0u;
  uint32_t           TimingActive = 1u;
  uint32_t           ChildPowerState = 0u;
  uint32_t           RecordOnly;

  if (Disp == NULL || Plan == NULL) {
    return;
  }
  if (Plan->TgtModeOk[RKG_DISP_TGT_DP] == 0) {
    GpuLog('I', RKG_DISP_LOG_MODE " target 2 commit: source %lu %lux%lu has no pinned target 2 mode; target 2 keeps its "
           "output", Source, Plan->Mode.Width, Plan->Mode.Height);
    return;
  }
  Desired = Plan->TgtMode[RKG_DISP_TGT_DP];
  RkgLockAcquire(&Disp->Lock);
  if (Disp->DpTgt.DpAppliedValid != 0) {
    Same = RkgDispCalcModeSame(&Desired, &Disp->DpTgt.DpApplied);
  }
  // 线路格式与输出色彩空间一并比：同一条时序而编码、位深或色彩空间（0 与 12 之间）变了也按换模式处理（照两个 HDMI 口
  // 的 RkgDispModeWireSame 与 RkgDispModeHdrSwitch 的口径）。本次的编码与色彩空间取刚搬进 Tgt[2] 的记录
  // （RkgDispCommitPendingApply 在本函数之前），现在在出什么取目标 2 的线路记录：色彩空间只有点亮过才比得出变化。
  RkgDispCalcDpWireWant(Disp->Tgt[RKG_DISP_TGT_DP].SetTimingValid, Disp->Tgt[RKG_DISP_TGT_DP].SetTimingEncoding,
                        Disp->Tgt[RKG_DISP_TGT_DP].SetTimingBits, &WantEnc, &WantBits);
  WantCs = ((Disp->Tgt[RKG_DISP_TGT_DP].SetTimingValid != 0u) &&
            (Disp->Tgt[RKG_DISP_TGT_DP].SetTimingColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020)) ? RKG_DP_CS_HDR
                                                                                                  : RKG_DP_CS_SDR;
  if (Disp->Output.DpWire.Valid != 0) {
    NowEnc = Disp->Output.DpWire.Encoding;
    NowBits = Disp->Output.DpWire.Bits;
    NowCs = Disp->Output.DpWire.ColorSpace;
  }
  WireSame = RkgDispCalcDpWireSame(WantEnc, WantBits, NowEnc, NowBits);
  CsRedo = RkgDpCalcCsRedo(WantCs, NowCs);
  TimingActive = Disp->Mon.PowerTimingActive[RKG_DISP_TGT_DP];
  ChildPowerState = Disp->Tgt[RKG_DISP_TGT_DP].PowerState;
  RkgLockRelease(&Disp->Lock);
  RecordOnly = RkgDispCalcDpCommitRecordOnly(TimingActive, ChildPowerState);
  if (RecordOnly != 0u) {
    // 显示器关着（SetTimings Active 0）或子设备在 D1/D2/D3：只记录要恢复的模式，不训练、不点亮。线路格式记录已经由
    // RkgDispCommitPendingApply 写进 Tgt[2]；DpWire.Valid 是硬件当前输出，绝不能在这里置 1。DpApplied 是 D0 恢复
    // 要用的待恢复模式记录；DpAppliedValid 只表示硬件已点亮，本分支一笔不写它，正常关停状态下它已经是 0。
    RkgLockAcquire(&Disp->Lock);
    Disp->DpTgt.DpApplied = Desired;
    RkgLockRelease(&Disp->Lock);
    GpuLog('I', RKG_DISP_LOG_MODE " target 2 commit: %lux%lu clk %lu khz as %s %lu bit recorded, no register written "
           "(timing active %lu, child power state %lu); the d0 power restore uses this mode and the target 2 wire "
           "record", (ULONG)Desired.HDisplay, (ULONG)Desired.VDisplay, (ULONG)Desired.ClockKhz,
           RkgDispCalcYuvName(WantEnc), (ULONG)WantBits, (ULONG)TimingActive, (ULONG)ChildPowerState);
    return;
  }
  if (Same != 0u && WireSame != 0u && CsRedo == 0u) {
    GpuLog('I', RKG_DISP_LOG_MODE " target 2 commit: %lux%lu clk %lu khz is already the active timing on vp0; no mode "
           "change", (ULONG)Desired.HDisplay, (ULONG)Desired.VDisplay, (ULONG)Desired.ClockKhz);
    // 时序没变：这一次没有写组（提交 VidPn 在时序相同时一笔寄存器都不写），VP0 的
    // dsp_vtotal 可能还是拉长的值。不重记，按退出处理：模式 NOMINAL、置"过期"位、记下"帧开始写 Vnom"、当前值未知。
    RkgDispVrrCommitSameTiming(Disp, RKG_DISP_TGT_DP);
    return;
  }
  TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_TGT_DP, RKG_DISP_DESKEN_REPLAY, &EnPlan);
  RecPa = RkgDispSrcScanPa(Disp, Source, Plan->Seq);
  Clear = RkgDispCalcDpLitPa(TdrWas, EnPlan.En, RecPa, &LitPa);
  Pa = (ULONG64)LitPa;
  if (TdrWas != RKG_DISP_TDRDESK_NONE && Clear == 0u) {
    // 处置为 ON 而不清标记只有一种情形：这次提交没有记录的地址（RkgDispCalcDpLitPa），窗口没开，括号里写这个原因，
    // 不写处置名 opened。
    GpuLog((InterlockedIncrement(&RkgDispTdrHeldLit) == 1) ? 'I' : 'D',
           RKG_DISP_LOG_MODE " target 2 commit after the tdr reset: vp0 is lit without the recorded scan address "
           "0x%016llx (TdrDeskHold %lu, %s); cluster0 stays closed until the first flip after the reset writes the "
           "window table", (ULONGLONG)RecPa, (ULONG)TdrWas,
           (EnPlan.En == RKG_DISP_DESKEN_ON) ? "no scan address for this commit" : RkgDispCalcDeskEnName(EnPlan.En));
  } else {
    InterlockedExchange(&RkgDispTdrHeldLit, 0);
  }
  if (Same != 0u && WireSame == 0u) {
    // 同一条时序、线路格式换了：按换模式整次重做（关流、重设时钟与分频、重写 VP0 的四项与窗口、重训链路）。
    GpuLog('I', RKG_DISP_LOG_MODE " target 2: the wire format changes (%s %lu -> %s %lu) on the same %lux%lu clk %lu khz; "
           "the mode is set again", RkgDispCalcYuvName(NowEnc), (ULONG)NowBits, RkgDispCalcYuvName(WantEnc),
           (ULONG)WantBits, (ULONG)Desired.HDisplay, (ULONG)Desired.VDisplay, (ULONG)Desired.ClockKhz);
  } else if (Same != 0u && CsRedo != 0u) {
    // 同一条时序、输出色彩空间换了（0 与 12 之间）：同样整次重做，VSC 的色度、MSA 的 MISC1 与组 2 随之改。
    GpuLog('I', RKG_DISP_LOG_MODE " target 2: the output color space changes (%s -> %s) on the same %lux%lu clk %lu khz; the "
           "mode is set again", (NowCs == RKG_DP_CS_HDR) ? "G2084_P2020" : "G22_P709",
           (WantCs == RKG_DP_CS_HDR) ? "G2084_P2020" : "G22_P709", (ULONG)Desired.HDisplay, (ULONG)Desired.VDisplay,
           (ULONG)Desired.ClockKhz);
  }
  GpuLog('I', RKG_DISP_LOG_MODE " target 2 commit: source %lu -> %lux%lu clk %lu khz (vic %u, sync %c/%c), scan address "
         "0x%016llx", Source, (ULONG)Desired.HDisplay, (ULONG)Desired.VDisplay, (ULONG)Desired.ClockKhz,
         (UINT)Desired.Vic, (Desired.HSyncPositive != 0u) ? '+' : '-', (Desired.VSyncPositive != 0u) ? '+' : '-',
         (ULONGLONG)Pa);
  St = RkgDispDpSetMode(Disp, &Desired, Pa);
  // 换模式成功（失败时 DpAppliedValid 已清 0）：把 VP0 的新时序记给帧长引擎；没有生效模式时引擎保持 NOMINAL 并写一行原因。
  RkgDispVrrNoteAppliedTarget(Disp, RKG_DISP_TGT_DP);
  if (NT_SUCCESS(St) && Clear != 0u) {
    // 点亮按复位之后记下的地址写了 CLUSTER0 的整张表（使能位 1）：标记清掉，写一行。
    RkgDispDeskEnDone(Disp, RKG_DISP_TGT_DP, &EnPlan, TdrWas);
    GpuLog('I', RKG_DISP_LOG_MODE " target 2 desktop window %lu (cluster0) after the tdr reset: %s by the commit that lit "
           "vp0 (%s, pa %016llx, source visible)", (ULONG)RKG_DISP_WIN_CLUSTER0, RkgDispCalcDeskEnName(EnPlan.En),
           RkgDispCalcDeskEnPathName(RKG_DISP_DESKEN_REPLAY), (ULONGLONG)Pa);
  }
}

// ---- 提交成功后按路径装 Gamma -------------------------------------------------------------------------------
// 类型 0、1 不动：缺省斜坡由 SetTargetGamma 单独送，提交路径拿到 0/1 只表示这条路径没有指定斜坡，不代表要关表。
// 类型 2、3 走与 SetTargetGamma 同一处 RkgDispTargetGamma；开关为 1 时类型 4 也走同一处；5 与其它值在字段核对阶段拒掉。
// 装表失败不回滚提交：记录已经按系统要求写入，重装事件会在下一次点亮或换模式时再试。
// PASSIVE；RkgDispTargetGamma 自己取 Disp->Lock，这里不持锁。
static VOID
RkgDispCommitApplyGamma (PRKG_DISP Disp, D3DKMDT_HVIDPNTOPOLOGY hTopo,
                         CONST DXGK_VIDPNTOPOLOGY_INTERFACE *pTopoIface)
{
  ULONG  SrcCount;
  ULONG  Source;
  SIZE_T i;

  if (Disp == NULL || hTopo == 0 || pTopoIface == NULL) {
    return;
  }
  SrcCount = RkgDispSourceCount(Disp);
  for (Source = 0; Source < SrcCount; Source++) {
    SIZE_T NumPaths = 0;

    if (!NT_SUCCESS(pTopoIface->pfnGetNumPathsFromSource(hTopo, Source, &NumPaths))) {
      continue;
    }
    for (i = 0; i < NumPaths; i++) {
      D3DDDI_VIDEO_PRESENT_TARGET_ID    Target = D3DDDI_ID_UNINITIALIZED;
      CONST D3DKMDT_VIDPN_PRESENT_PATH *pPath = NULL;

      if (!NT_SUCCESS(pTopoIface->pfnEnumPathTargetsFromSource(hTopo, Source, i, &Target))) {
        continue;
      }
      if (!NT_SUCCESS(pTopoIface->pfnAcquirePathInfo(hTopo, Source, Target, &pPath))) {
        continue;
      }
      if (pPath->GammaRamp.Type == D3DDDI_GAMMARAMP_RGB256x3x16 ||
          pPath->GammaRamp.Type == D3DDDI_GAMMARAMP_DXGI_1 ||
          (pPath->GammaRamp.Type == D3DDDI_GAMMARAMP_MATRIX_3x4 && Disp->Color.Ctm.Enable != 0u)) {
        (VOID)RkgDispTargetGamma(Disp, (ULONG)Target, (uint32_t)pPath->GammaRamp.Type,
                                 (uint64_t)pPath->GammaRamp.DataSize, pPath->GammaRamp.Data.pRaw);
      }
      pTopoIface->pfnReleasePathInfo(hTopo, pPath);
    }
  }
}

// CommitVidPn 的本体：拓扑校验、记录与两个口的硬件动作。两个 DDI 共用——DxgkDdiCommitVidPn 只加 DDI 计数后
// 调它，DxgkDdiSetTimingsFromVidPn 直接调它，因此新入口的校验与换模式与旧入口逐项相同。
// 本体的日志前缀仍是 disp.vidpn: commit:；新入口另写一行 disp.mode: set timings: 说明这次是从新接口进来的。
static NTSTATUS
RkgDispCommitVidPnBody (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_COMMITVIDPN_CONST pCommitVidPn)
{
  PGPU_DEVICE                         Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP                           Disp;
  const DXGK_VIDPN_INTERFACE         *VidPnIface = NULL;
  const DXGK_VIDPNTOPOLOGY_INTERFACE *TopoIface = NULL;
  D3DKMDT_HVIDPNTOPOLOGY              hTopo = 0;
  RKG_DISP_COMMIT_ONE                 Plan[RKG_DISP_SRC_COUNT];
  ULONG                               SrcCount;
  ULONG                               MaxPaths;
  uint32_t                            First = 0u;
  uint32_t                            Count = 0u;
  ULONG                               Recorded = 0;
  SIZE_T                              NumPaths = 0;
  ULONG                               i;
  ULONG                               s;
  ULONG                               t;
  ULONG                               OldFeed0 = RKG_DISP_FEED_NONE;
  ULONG                               NewFeed0 = RKG_DISP_FEED_NONE;
  uint32_t                            Masks[RKG_DISP_SRC_COUNT];
  uint32_t                            Feeds[RKG_DISP_TGT_COUNT];
  RKG_DISP_COMMIT_PREV                Prev = { 0 };    // 提交前的记录，硬件设不上请求的模式时按它退回
  uint32_t                            Res[RKG_DISP_TGT_COUNT] = { RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_SAME };
  ULONG                               Test = 0;        // 测试开关 DispTestCommitFail，每次提交读一次
  ULONG64                             ReadyStart = 0;  // 进入提交的时刻：结论行的用时从这里算（GpuNow100ns）
  ULONG                               Involved = 0;    // 新拓扑里由本次提交的源提供像素的目标（位同 PortMask）
  ULONG                               ModeMask = 0;    // 其中本次提交给了模式的目标
  uint32_t                            Reapply = 0;     // 本次用掉的"恢复接回之后重新套用"位（RkgDispCalcRecoverSwitch）
  uint32_t                            PwrNeed = 0;     // 本次提交要真的动某个口的模式：先取显示组件的活跃引用
  ULONG                               StereoBorrowed[RKG_DISP_SRC_COUNT] = { 0 };  // 本次新借到右视图窗口的源（值 = 口 + 1）
  ULONG                               PrevRestored = 0;  // 1 = 硬件失败核对已经把源记录退回提交前
  BOOLEAN                             Applied = FALSE;   // 1 = 已过 Apply 标签（含"0 路径"与无功能 VidPn 两支）
  PCSTR                               FailAt = NULL;     // Apply 之前失败的一步（结论行的原因）
  NTSTATUS                            Status = STATUS_SUCCESS;

  if (Dev == NULL || pCommitVidPn == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: display disabled, nothing recorded");
    return STATUS_SUCCESS;                   // 挂表只在 GpuDisplay = 1 时发生；防御路径不让提交失败
  }
  // 上一次提交留下的"请求的模式没有生效的口"作废：本次只在硬件失败核对判失败时重新写（RkgDispCommitHwCheck）。
  (VOID)InterlockedExchange(&Disp->Recover.CommitFailMask, 0);
  ReadyStart = GpuNow100ns();
  // 显示器关着时换模式，系统只调这一次提交，参数与显示器开着时相同、只多 PathPoweredOff = 1
  // [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/seamless-state-transitions-in-wddm-1-2-and-later.md:92]：
  // 仍然记账，两个口的换模式入口按各口的电源状态（RkgDispCalcPowerEvent）决定只记录、唤醒时点亮，还是现在就换。
  // PathPoweredOff 本身不作为判定的输入：只有确实关着（PortPowerOff 置位）的口在唤醒时有一遍点亮步骤去套用记下的
  // 模式；没关的口（第一个口门槛为 0、关停失败）唤醒请求的步骤表为空，只记录就永远不生效。
  if (pCommitVidPn->Flags.PathPoweredOff) {
    GpuLog('I', RKG_DISP_LOG_VIDPN " commit: path powered off (PortPowerOff %lu/%lu): recorded as usual, the ports that "
           "are off only record the mode", Disp->Mon.PortPowerOff[RKG_DISP_PORT0], Disp->Mon.PortPowerOff[RKG_DISP_PORT1]);
  }
  SrcCount = RkgDispSourceCount(Disp);
  if (RkgDispCalcSourceRange(Disp->PortMask, RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa),
                             (uint32_t)pCommitVidPn->AffectedVidPnSourceId, &First, &Count) == 0u) {
    GpuLog('E', RKG_DISP_LOG_VIDPN " commit: source %lu out of range (0..%u or ID_ALL)",
           (ULONG)pCommitVidPn->AffectedVidPnSourceId, (SrcCount != 0u) ? (UINT)(SrcCount - 1u) : 0u);
    return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE;
  }
  RtlZeroMemory(Plan, sizeof(Plan));
  RtlZeroMemory(Masks, sizeof(Masks));

  if (pCommitVidPn->hFunctionalVidPn == 0) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: no functional vidpn, source(s) recorded invisible");
    for (i = First; i < First + Count; i++) {
      Plan[i].Valid = 1;                     // 0 路径 = 不可见：不置 Valid 时 Apply 跳过，日志与结果不符
      Plan[i].Visible = 0;
      Plan[i].Off = 1;                       // 整拓扑撤销：立体状态与目标位图一并清掉
    }
    goto Apply;
  }
  Status = RkgDispVidpnGetIface(Dev, pCommitVidPn->hFunctionalVidPn, &VidPnIface);
  if (!NT_SUCCESS(Status)) {
    FailAt = "no vidpn interface";
    goto Exit;
  }
  Status = VidPnIface->pfnGetTopology(pCommitVidPn->hFunctionalVidPn, &hTopo, &TopoIface);
  if (!NT_SUCCESS(Status)) {
    FailAt = "no topology interface";
    goto Exit;
  }
  Status = TopoIface->pfnGetNumPaths(hTopo, &NumPaths);
  if (!NT_SUCCESS(Status)) {
    FailAt = "no path count";
    goto Exit;
  }
  if (NumPaths == 0) {
    GpuLog('I', RKG_DISP_LOG_VIDPN " commit: 0 path(s), source(s) recorded invisible");
    for (i = First; i < First + Count; i++) {
      Plan[i].Valid = 1;                     // 0 路径 = 不可见，与旧路径同义
      Plan[i].Visible = 0;
      Plan[i].Off = 1;                       // 整拓扑撤销：立体状态与目标位图一并清掉
    }
    goto Apply;
  }
  MaxPaths = (ULONG)RkgDispCalcChildTable(Disp->PortMask, NULL, 0);
  if (NumPaths > MaxPaths) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " commit: %Iu path(s) exceed the %lu target(s)", NumPaths, MaxPaths);
    Status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    FailAt = "too many paths";
    goto Exit;
  }
  for (i = First; i < First + Count; i++) {
    Status = RkgDispCommitPlanSource(Disp, pCommitVidPn->hFunctionalVidPn, i, VidPnIface, TopoIface, hTopo,
                                     (pCommitVidPn->MonitorConnectivityChecks == D3DKMDT_MCC_ENFORCE), &Plan[i]);
    if (!NT_SUCCESS(Status)) {
      FailAt = "source plan failed";
      goto Exit;                             // 任一源失败：现有记录保持不动（单事务）
    }
  }

  // 立体源要用本口池里的第一个叠加窗口扫右视图。借用在记账发布 Src.Stereo 之前完成：借不到时提交失败的
  // 事务还没有改动任何源记录，也不会出现"源已经是立体、右视图窗口还没借到"的并发翻页。 already-stereo 的源
  // 重新提交时借用是幂等的；StereoBorrowed 只记本次新借的，失败回滚不把提交前已有的窗口还掉。
  for (i = First; i < First + Count && i < SrcCount; i++) {
    ULONG    StereoPort = RKG_DISP_PORT_COUNT;
    ULONG    HadBorrow;
    uint32_t BorrowWin = 0u;

    if (Plan[i].Valid == 0 || Plan[i].Stereo == 0) {
      continue;
    }
    for (t = 0; t < RKG_DISP_PORT_COUNT; t++) {
      if ((Plan[i].TargetMask & (ULONG)RKG_DISP_PORT_BIT(t)) != 0) {
        StereoPort = t;
        break;
      }
    }
    if (StereoPort >= RKG_DISP_PORT_COUNT) {
      GpuLog('W', RKG_DISP_LOG_MODE " stereo: source %lu has no hdmi target for the right-view window (target mask "
             "0x%lx): commit failed before recording it", i, Plan[i].TargetMask);
      Status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
      FailAt = "stereo source without hdmi target";
      goto Exit;
    }
    HadBorrow = ((ULONG)InterlockedCompareExchange(&Disp->Plane.StereoRightOwner[StereoPort], 0, 0) == i + 1u) ? 1u : 0u;
    // 借到没有看返回值：借来的第一个叠加窗口可以是 CLUSTER0（编号就是 0）
    if (RkgDispMpoStereoBorrow(Disp, i, StereoPort, &BorrowWin) == FALSE) {
      GpuLog('W', RKG_DISP_LOG_MODE " stereo: source %lu cannot borrow the first overlay window for the right view "
             "(target mask 0x%lx, port %lu): commit failed before recording it", i, Plan[i].TargetMask, StereoPort);
      Status = STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
      FailAt = "right-view window missing";
      goto Exit;
    }
    if (HadBorrow == 0) {
      StereoBorrowed[i] = StereoPort + 1u;
    }
  }

Apply:
  Applied = TRUE;
  RkgLockAcquire(&Disp->Lock);
  RkgDispCommitPrevSave(Disp, &Prev);
  RkgDispCommitPendingApply(Disp);
  for (i = First; i < First + Count; i++) {
    if (Plan[i].Valid == 0) {
      continue;
    }
    if (Plan[i].HasMode != 0) {
      Disp->Src[i].Mode = Plan[i].Mode;
      // 主路径目标一并记下，DescribeAllocation 的刷新率按它的生效模式报。
      Disp->Src[i].PrimaryTgt = Plan[i].PrimaryTgt;
      // 主路径目标 pin 的目标模式的刷新率原值，DescribeAllocation 认出源后回它；目标模式没 pin 时分母为 0（没有记录）。
      Disp->Src[i].RefreshNum = (Plan[i].PrimaryTgt < RKG_DISP_TGT_COUNT) ? Plan[i].TgtKey[Plan[i].PrimaryTgt].VSyncNum
                                                                          : 0;
      Disp->Src[i].RefreshDen = (Plan[i].PrimaryTgt < RKG_DISP_TGT_COUNT) ? Plan[i].TgtKey[Plan[i].PrimaryTgt].VSyncDen
                                                                          : 0;
      // 目标 1 的路径实际执行的缩放一并记下，第二个口补绑窗口时按它算几何。
      Disp->Src[i].Port1Scaling = ((Plan[i].TargetMask & (ULONG)RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0)
                                      ? Plan[i].TgtScaling[RKG_DISP_PORT1]
                                      : 0;
      // 目标 0 的路径同理：第一个口唤醒重做六步时按它重算窗口几何。
      Disp->Src[i].Port0Scaling = ((Plan[i].TargetMask & (ULONG)RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0)
                                      ? Plan[i].TgtScaling[RKG_DISP_PORT0]
                                      : 0;
      // 每次记录模式算一次提交。翻页日志里带这个号，开发板就能把"哪次提交之后的第一次翻页、
      // 用的是哪块分配"对上（分配的句柄由 SetVidPnSourceAddress 的 hAllocation 给出）。
      Plan[i].Seq = (ULONG)InterlockedIncrement((volatile LONG *)&Disp->Src[i].CommitSeq);
    }
    // 立体源模式状态随提交记录；进出各一行，叠加与光标入口按这个状态让出。源从新拓扑里拿掉时（Off）
    // 没有新模式可记，也在这里清成立体外的状态。
    if (Plan[i].HasMode != 0 || Plan[i].Off != 0) {
      Plan[i].OldStereo = Disp->Src[i].Stereo;
      Plan[i].StereoChanged = (Plan[i].OldStereo != Plan[i].Stereo) ? 1u : 0u;
      Disp->Src[i].Stereo = Plan[i].Stereo;
    }
    Plan[i].OldMask = Disp->Src[i].TargetMask;
    // DPC 按这个位图逐目标报 VSYNC。0 路径 / 源不在拓扑里时是 0，DPC 就不虚构目标。
    Disp->Src[i].TargetMask = Plan[i].TargetMask;
    Recorded++;
  }
  // 由记录重建“每个目标由哪个源输入”与复制源，翻页与 ISR 都按它决定写哪个口的扫描寄存器。
  // 判定在纯函数里，主机单测输入开发板上取到的扩展切复制序列。
  for (s = 0; s < SrcCount; s++) {
    Masks[s] = (uint32_t)Disp->Src[s].TargetMask;
  }
  (VOID)RkgDispCalcMaskFeeds(Masks, SrcCount, Feeds, RKG_DISP_TGT_COUNT);
  OldFeed0 = Disp->Tgt[RKG_DISP_PORT0].Feed;   // 目标 0 由谁输入变为没人输入时，端口 0 要改扫固件帧缓冲
  for (t = 0; t < RKG_DISP_TGT_COUNT; t++) {
    if (!RkgDispTargetValid(Disp, t)) {
      continue;
    }
    Disp->Tgt[t].Feed = Feeds[t];
  }
  NewFeed0 = Feeds[RKG_DISP_PORT0];
  RkgLockRelease(&Disp->Lock);
  // 硬件翻转队列：目标位图要变的源在改硬件之前清空队列，每项记已取消（系统保证模式切换之前队列已完成或取消；
  // 这一次只防系统之外的情形）。Plan[i] 的 OldMask 是提交前的位图，TargetMask 是提交后的。
  for (i = First; i < First + Count; i++) {
    if (Plan[i].Valid != 0 && Plan[i].OldMask != Plan[i].TargetMask) {
      RkgDispHwfqFlush(Disp, i, TRUE, RKG_DISP_HWFQ_FLUSH_VIDPN);
    }
  }
  // 提交 VidPn 退出可变刷新率：本次提交涉及的源在提交前后接的目标（两个 HDMI 口与 DP 目标）都退出。退出只记账
  // （模式 NOMINAL、置"过期"位、"下一次帧开始写 Vnom"、当前值未知），不写寄存器：提交 VidPn 在时序相同时一笔寄存器都
  // 不写（见 RkgDispCommitPort1Mode、RkgDispCommitPort0Mode 与 RkgDispCommitDpMode 的"时序没变"分支），寄存器里可能
  // 还是拉长的值。换过模式的路径随后由 RkgDispVrrNoteAppliedTarget 记下新的名义时序并清位。
  for (i = First; i < First + Count; i++) {
    ULONG Mask;

    if (Plan[i].Valid == 0) {
      continue;
    }
    Mask = Plan[i].OldMask | Plan[i].TargetMask;
    for (t = 0; t < RKG_DISP_PORT_COUNT; t++) {
      if ((Mask & RKG_DISP_PORT_BIT(t)) != 0u) {
        RkgDispVrrExit(Disp, (uint32_t)t);
      }
    }
    // DP 目标不在口的循环里（RKG_DISP_PORT_COUNT 只有两个 HDMI 口），按目标位图单独补一次。
    if ((Mask & RKG_DISP_TGT_BIT_DP) != 0u) {
      RkgDispVrrExit(Disp, RKG_DISP_TGT_DP);
    }
  }
  for (t = 0; t < RKG_DISP_TGT_COUNT; t++) {
    if (!RkgDispTargetValid(Disp, t)) {
      continue;
    }
    s = Feeds[t];
    if (s >= First && s < First + Count && s < SrcCount) {
      Involved |= RKG_DISP_PORT_BIT(t);
      if (Plan[s].Valid != 0 && Plan[s].HasMode != 0) {
        ModeMask |= RKG_DISP_PORT_BIT(t);
      }
    }
  }
  Test = RkgDispReadTestCommitFail(Disp);
  // 提交失败之后的恢复把口接回来以后，系统重新套用保存配置的那一次提交：测试开关对它不起作用（它不是用户请求的模式），
  // 这一次再失败也不再排恢复。线程开始恢复时置的位由第一次给这个口的目标模式的提交用掉（dispout_hpd.h 的同名一节）。
  if (ModeMask != 0) {
    LONG     Old = InterlockedAnd(&Disp->Recover.RecoverReapply, ~(LONG)ModeMask);
    uint32_t Eff = RkgDispCalcRecoverSwitch(Test, (uint32_t)Old, ModeMask, &Reapply);

    if (Reapply != 0u) {
      GpuLog('I', RKG_DISP_LOG_VIDPN " commit: port mask 0x%lx is put back by the os after the commit-fail recovery: "
             "DispTestCommitFail 0x%lx does not apply to this commit (0x%lx used)", (ULONG)Reapply, Test, (ULONG)Eff);
    }
    Test = Eff;
  }

  // 显示控制器的活跃引用：本次提交要真的动某个口的模式时先取一次并等到 F0（两个口都关着的口只记录模式、唤醒时自己
  // 点亮，不需要在这里取）。目标 2（DP）没有 PortPowerOff，有模式就点亮。记录写完再动第二个口的硬件。
  if (NT_SUCCESS(Status) && ModeMask != 0u) {
    if ((ModeMask & RKG_DISP_TGT_BIT_DP) != 0u) {
      PwrNeed = 1u;
    }
    for (t = 0u; t < RKG_DISP_PORT_COUNT; t++) {
      if ((ModeMask & RKG_DISP_PORT_BIT(t)) != 0u &&
          RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_COMMIT, t, Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
                                Disp->Mon.PortPowerOff[RKG_DISP_PORT1]) == RKG_DISP_PWR_ACT_NORMAL) {
        PwrNeed = 1u;
      }
    }
  }
  if (PwrNeed != 0u) {
    // 取引用的等待最长 2 s（PwrLock 是 PASSIVE 互斥量），这里不持 Disp->Lock
    RkgDispPwrEnsure(Dev, "commit vidpn");
  }
  // SetMode 自己持 Disp->Lock，所以不能放在上面那把锁里。
  // 复制不再进入接口复用，源接两个目标与其它拓扑一样处理：Tgt[1].Feed 有源时按
  // 目标 1 的模式表换第二个口的模式（Plan.TgtMode[1] 是在报告过的模式里精确对上的那一条），没有源时关掉它自己的输出。
  if (NT_SUCCESS(Status) && (Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0) {
    ULONG Feed = Disp->Tgt[RKG_DISP_PORT1].Feed;

    if (Feed < RKG_DISP_SRC_COUNT) {
      if (Plan[Feed].Valid != 0 && Plan[Feed].HasMode != 0) {
        RkgDispCommitPort1Mode(Disp, &Plan[Feed], Feed, RkgDispCommitPrevStereo(&Prev, RKG_DISP_PORT1), Test,
                               &Res[RKG_DISP_PORT1]);
      }
    } else if (Disp->Port1.Port1AppliedValid != 0 || Disp->Port1.Port1LayerBound != 0) {
      // 目标 1 不在新拓扑里：关掉它自己的输出，别留上一帧。第一个口不在这里动（只停换地址）。
      // 摘拓扑不是拔线：连接态在关输出的那把锁里保留，下一次提交加回目标 1 时还能点亮。
      RkgDispPort1OffKeepConnected(Disp, TRUE);
      Res[RKG_DISP_PORT1] = RKG_DISP_MODESET_OK;    // 关输出也算这次换过：第一个口失败时按提交前的模式重新点亮
    }
  }

  // DPA-OUT-TGT-SET：目标 2（DP）。源 2 → 目标 2 的路径按钉住的目标模式换 VP0 的模式并训练链路。失败只关输出并报
  // 断开，不判提交失败（结果码留在 SAME，提交失败的回退与恢复只管两个 HDMI 口）。
  if (NT_SUCCESS(Status) && (Disp->PortMask & RKG_DISP_TGT_BIT_DP) != 0) {
    ULONG FeedDp = Disp->Tgt[RKG_DISP_TGT_DP].Feed;

    if (FeedDp < RKG_DISP_SRC_COUNT && Plan[FeedDp].Valid != 0 && Plan[FeedDp].HasMode != 0) {
      RkgDispCommitDpMode(Disp, &Plan[FeedDp], FeedDp);
    } else if (FeedDp >= RKG_DISP_SRC_COUNT &&
               (Disp->DpTgt.DpAppliedValid != 0 || Disp->DpTgt.Dp.StreamOn != FALSE || Disp->Desk.Cl0Vp == RKG_DISP_VP0)) {
      // 目标 2 不在新拓扑里：输出去除集中在 dispout_dptgt.c 的 RkgDispDpTopologyRemove。它自带目标 2 的
      // 操作锁，先关翻页门并排干，再按关窗 → VP0 待机 → 清 DP0 接口位 → 关 DP 输出的次序做；摘拓扑不是拔线，
      // 连接态保留，不给显示器写 DPCD D3，下次加回目标 2 时重新检测链路。
      // 第三个条件是"CLUSTER0 仍记在 VP0 上"：目标 2 的点亮失败或显示器先被拔出时，DpAppliedValid 与视频流都已是 0，
      // 但桌面窗口仍归 VP0（点亮之前搬口已经搬过去了），这一次提交正是把它还给第二个口的地方——不还的话第二个口一直
      // 少一个 Cluster 叠加窗口。收尾各步都可重复调，没有输出时关窗与待机都是零写入。
      RkgDispDpTopologyRemove(Disp, "target 2 left the topology");
    }
  }

  // 硬件设不上请求的模式：第二个口失败时第一个口不再换模式（下面几段都要 Status 成功），源记录退回提交前，排恢复，
  // Commit 返回失败。
  if (NT_SUCCESS(Status)) {
    Status = RkgDispCommitHwCheck(Disp, &Prev, Plan, First, Count, Res, Involved, Reapply);
    if (!NT_SUCCESS(Status)) {
      PrevRestored = 1;
    }
  }

  // 第一个口的换模式。放在第二个口的动作之后：两个口各换自己的，VP2 在第二个口之后动。
  // 目标 0 由哪个源提供画面由 Tgt[0].Feed 给出，那一源的 Plan 就是这次提交算好的目标 0 模式与主表面几何
  //（SetMode 按它重写当前桌面窗口的寄存器）。开关、目标掩码与 HasMode 都由 RkgDispCommitPort0Mode
  // 自己判，这里只按源的记录找 Plan。
  if (NT_SUCCESS(Status)) {
    ULONG Feed0 = Disp->Tgt[RKG_DISP_PORT0].Feed;

    if (Feed0 < RKG_DISP_SRC_COUNT) {
      RkgDispCommitPort0Mode(Disp, &Plan[Feed0], Feed0, OldFeed0, RkgDispCommitPrevStereo(&Prev, RKG_DISP_PORT0),
                             Test, &Res[RKG_DISP_PORT0]);
    }
  }

  // 第一个口设不上请求的模式：本次已换过的第二个口也换回提交前的模式，源记录退回提交前，排恢复，Commit 返回失败。
  if (NT_SUCCESS(Status)) {
    Status = RkgDispCommitHwCheck(Disp, &Prev, Plan, First, Count, Res, Involved, Reapply);
    if (!NT_SUCCESS(Status)) {
      PrevRestored = 1;
    }
  }

  // 提交成功：系统把这个口放回拓扑并给它套上了模式，恢复挂起解除。只用另一个目标的那次成功提交不含这个口，挂起留着。
  if (NT_SUCCESS(Status)) {
    RkgDispCommitClearHold(Disp, ModeMask);
  }

  // 目标 0 离开拓扑时端口 0 改扫固件帧缓冲。放在上面两段之后。与换模式互斥：那一段只在
  // 目标 0 有源时做。
  if (NT_SUCCESS(Status)) {
    RkgDispCommitPort0Left(Disp, OldFeed0, NewFeed0);
  }

  // 提交成功后再按路径装 Gamma。放在换模式动作之后：换模式会重写 DSP_CTRL，表最后装。
  if (NT_SUCCESS(Status)) {
    RkgDispCommitApplyGamma(Disp, hTopo, TopoIface);
  }

  // vop_mmu 就绪之后备蓝屏缓冲：按这次提交之后各目标的模式取最大的一帧，变大时重新取
  // 一块。就绪为 0 时是空操作。放在所有换模式之后，读到的是这次提交生效的模式。
  if (NT_SUCCESS(Status)) {
    RkgDispPostBsBufferSync(Dev);
  }

  // 每口的结论行：本次提交涉及的两个 HDMI 口各写一行，用时从进入提交算到这一行（一帧之内）。失败的口写出停在
  // 哪一步与原因，判据只读这一行与 gpudiag ports。
  for (t = 0u; t < RKG_DISP_PORT_COUNT; t++) {
    BOOLEAN Connected;
    uint32_t Step = RKGPU_DISP_READY_STEP_APPLY;
    PCSTR    Why = NULL;
    BOOLEAN  Ready = FALSE;

    if ((Involved & RKG_DISP_PORT_BIT(t)) == 0u) {
      continue;
    }
    Connected = (t == RKG_DISP_PORT0) ? RkgDispPort0Connected(Disp)
                                      : ((Disp->Tgt[RKG_DISP_PORT1].Connected != 0u) ? TRUE : FALSE);
    if (Connected == FALSE) {
      Step = RKGPU_DISP_READY_STEP_CONNECT;
      Why = "no sink connected";
    } else if (!NT_SUCCESS(Status)) {
      Why = "the commit failed";
    } else if (Res[t] == RKG_DISP_MODESET_OK || Res[t] == RKG_DISP_MODESET_SAME) {
      Ready = TRUE;
    } else if (Res[t] == RKG_DISP_MODESET_REFUSED) {
      Why = "the requested mode was refused (no register written)";
    } else if (Res[t] == RKG_DISP_MODESET_BACK) {
      Why = "the requested mode was not applied (back to the old mode)";
    } else {
      Why = "the requested mode was not applied (1080p60 fallback or off)";
    }
    RkgDispPortReadyNote(Disp, t, Ready, ReadyStart, Step, Why);
  }

Exit:
  if (!NT_SUCCESS(Status)) {
    // 右视图窗口是这次提交借的：提交一旦失败，先归还再回退源记录；成功的提交不动它。
    for (i = First; i < First + Count && i < SrcCount; i++) {
      if (StereoBorrowed[i] != 0) {
        RkgDispMpoStereoReturn(Disp, i, StereoBorrowed[i] - 1u);
        StereoBorrowed[i] = 0;
      }
    }
    if (Recorded != 0 && PrevRestored == 0) {
      RkgDispCommitPrevRestore(Disp, &Prev, Plan, First, Count);
    }
  } else {
    // 离开立体在硬件提交成功之后归还右视图窗口；立体源换到另一个 HDMI 口时，旧口的借用也在成功之后归还。
    // 失败路径不做这两类归还：提交前的立体状态与旧口借用关系要保持原样。
    for (i = First; i < First + Count && i < SrcCount; i++) {
      ULONG Port;
      ULONG KeepPort = RKG_DISP_PORT_COUNT;

      if (Plan[i].Valid == 0) {
        continue;
      }
      if (Plan[i].Stereo != 0) {
        for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
          if ((Plan[i].TargetMask & (ULONG)RKG_DISP_PORT_BIT(Port)) != 0) {
            KeepPort = Port;
            break;
          }
        }
      }
      for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
        if ((ULONG)InterlockedCompareExchange(&Disp->Plane.StereoRightOwner[Port], 0, 0) == i + 1u && Port != KeepPort) {
          RkgDispMpoStereoReturn(Disp, i, Port);
        }
      }
    }
  }
  // Apply 之前就失败的提交（取接口、取拓扑、取路径数、路径超限、某个源的核对、立体右视图窗口）没有走到提交结束的
  // 结论循环：在这里给本次涉及的口各补一行"停在 apply"，原因写失败的一步与状态值。涉及的口取本次源的记录（已算过
  // Plan 的源用新目标位图，其余用提交前的目标位图），只写两个 HDMI 口。失败早于读拓扑时这就是提交前在用的口。
  if (!NT_SUCCESS(Status) && !Applied) {
    CHAR  NoteWhy[RKG_DISP_READY_REASON_CHARS];
    ULONG NoteMask = 0;

    (VOID)RtlStringCbPrintfA(NoteWhy, sizeof(NoteWhy), "commit failed: %s (0x%08x)",
                             (FailAt != NULL) ? FailAt : "unknown step", (ULONG)Status);
    for (i = First; i < First + Count && i < SrcCount; i++) {
      NoteMask |= (Plan[i].Valid != 0) ? Plan[i].TargetMask : Disp->Src[i].TargetMask;
    }
    NoteMask &= Disp->PortMask & (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1));
    for (t = 0; t < RKG_DISP_PORT_COUNT; t++) {
      if ((NoteMask & RKG_DISP_PORT_BIT(t)) != 0u) {
        RkgDispPortReadyNote(Disp, t, FALSE, ReadyStart, RKGPU_DISP_READY_STEP_APPLY, NoteWhy);
      }
    }
  }
  if (NT_SUCCESS(Status)) {
    // 成功进入立体时立刻让硬件光标让出：旧形状作废、这个源接着的 HDMI 口窗口关闭。失败路径不会到这里；
    // 离开立体不恢复旧形状，等系统下一次形状调用重新安装。
    RkgLockAcquire(&Disp->Lock);
    for (i = First; i < First + Count && i < SrcCount; i++) {
      if (Plan[i].Valid != 0 && Plan[i].StereoChanged != 0 && Plan[i].Stereo != 0) {
        RkgDispCursorStereoYield(Disp, i);
      }
    }
    RkgLockRelease(&Disp->Lock);
    for (i = First; i < First + Count && i < SrcCount; i++) {
      if (Plan[i].Valid != 0 && (Plan[i].HasMode != 0 || Plan[i].Off != 0) && Plan[i].StereoChanged != 0) {
        GpuLog('I', RKG_DISP_LOG_MODE " stereo: source %lu %s stereo (type %lu, target mask 0x%lx): overlay and "
               "hardware cursor %s", i, (Plan[i].Stereo != 0) ? "entered" : "left", Plan[i].PinnedType,
               Plan[i].TargetMask, (Plan[i].Stereo != 0) ? "yield to the os compositor and software cursor"
                                                           : "are usable again");
      }
    }
    for (i = First; i < First + Count; i++) {
      if (Plan[i].Valid != 0 && Plan[i].HasMode != 0 && Plan[i].PinnedFormat != Plan[i].Mode.Format) {
        // 系统 pin 的是 HDR 源模式（31）：原值与记成的扫描格式都写出来，开发板据此确认系统打开 HDR 时选了 10 位源模式。
        GpuLog('I', RKG_DISP_LOG_VIDPN
               " commit: source %lu #%lu %lux%lu stride %lu fmt %lu (pinned fmt %lu, the 10-bit hdr source mode; the "
               "scan path takes the pixel format from each allocation) rot %lu -> visible %lu target mask 0x%lx (%s)", i,
               Plan[i].Seq, Plan[i].Mode.Width, Plan[i].Mode.Height, Plan[i].Mode.Pitch, Plan[i].Mode.Format,
               Plan[i].PinnedFormat, Plan[i].Mode.Rotation, Plan[i].Visible, Plan[i].TargetMask,
               ((Plan[i].TargetMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0)
                   ? "recorded, port 1 hardware follows"
                   : "recorded, no hw action");
      } else if (Plan[i].Valid != 0 && Plan[i].HasMode != 0) {
        GpuLog('I', RKG_DISP_LOG_VIDPN
               " commit: source %lu #%lu %lux%lu stride %lu fmt %lu rot %lu -> visible %lu target mask 0x%lx (%s)", i,
               Plan[i].Seq, Plan[i].Mode.Width, Plan[i].Mode.Height, Plan[i].Mode.Pitch, Plan[i].Mode.Format,
               Plan[i].Mode.Rotation, Plan[i].Visible, Plan[i].TargetMask,
               ((Plan[i].TargetMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0)
                   ? "recorded, port 1 hardware follows"
                   : "recorded, no hw action");
      } else if (Plan[i].Valid != 0 && Plan[i].Off != 0) {
        // 写出取路径数回的状态与清掉前的目标位图，开发板能分清是哪次提交关的源、关之前接着哪个目标。
        GpuLog('I', RKG_DISP_LOG_VIDPN " commit: source %lu is not in the new topology (path count status 0x%08x), "
               "handled as source off: target mask 0x%lx -> 0x0, visible 0, mode kept (recorded)", i,
               Plan[i].PathStatus, Plan[i].OldMask);
      }
    }
  }
  GpuLog(NT_SUCCESS(Status) ? 'I' : 'W',
         RKG_DISP_LOG_VIDPN
         " commit: source %lu flags poff %lu ptrans %lu, %Iu path(s), recorded %lu -> status 0x%08x",
         (ULONG)pCommitVidPn->AffectedVidPnSourceId, (ULONG)pCommitVidPn->Flags.PathPoweredOff,
         (ULONG)pCommitVidPn->Flags.PathPowerTransition, NumPaths, Recorded, (ULONG)Status);
  // 提交收尾：这次提交可能关掉了某个口（第二个口或目标 2 离开拓扑），两个口与目标 2 都不需要硬件时放引用
  RkgDispPwrRelease(Dev, "commit vidpn");
  return Status;
}

// DxgkDdiCommitVidPn 的入口：只做 DDI 计数，然后走本体。开关 SetTimings 非 0 且系统选新接口时不再调这一项
// 新入口直接调本体，因此这个计数只反映系统真的调了旧接口。
NTSTATUS APIENTRY
RkgDispCommitVidPn (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_COMMITVIDPN_CONST pCommitVidPn)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_COMMITVIDPN);
  }
  return RkgDispCommitVidPnBody(hAdapter, pCommitVidPn);
}

// ---- DxgkDdiSetTimingsFromVidPn ----------------------------------------------------------------
// 开关 SetTimings 非 0 时挂。系统选新接口时经它提交时序，同一次提交不再调 CommitVidPn。本函数只做三件事：
//   1. 把路径数组换成提交计划的输入并校验（RkgDispCalcSetTimingPaths，纯函数）。目标号的范围取显示上下文已向系统
//      报告的目标（RkgDispTargetValid 的位图）：开关 DpPort = 1（缺省）时是 0～2，DpPort = 0 时是 0～1，后者与没有
//      第三个目标时逐项相同；
//   2. 用同一个功能 VidPn 调提交本体（RkgDispCommitVidPnBody），拓扑校验、换模式与记录全部复用旧入口的代码；
//   3. 回填每条路径的输出，并把线路格式与输出色彩空间记进 Tgt[]（供后续按目标输出）。
// 判定次序：路径数与指针 → 目标号是否已报告 → 更新类型与活动位 → 线路格式 → 输出色彩空间（以上在纯函数里）→ 目标 2
// （DP）的线路格式按这条模式报出的位核对（RkgDispSetTimingDpWireOk，与目标模式集同一份规则，不在时按线路格式参数错
// 拒绝；第 1 步之后、写 pending 与提交之前）。
// 参数错以外一律返回成功：已定义但本驱动不支持的输出色彩空间按路径报 0xD，整次调用仍成功；其余校验失败回
// STATUS_INVALID_PARAMETER。拒绝写明路径序号、目标、端口、字段与取值，同一原因只写第一次，之后只计数。
// SelectedWireFormat 的五个编码组合计 0 位（Preference 忽略）的路径不是参数错：VidPn 元素未变的请求（停设备、
// 开关显示器电源）系统可以不带编码，这条路径沿用该目标当前的编码（Tgt[].SetTiming*；没有生效的记录按
// RGB 8 位），另写一行说明。
//
// 每次调用写一行 disp.mode: set timings:，含路径数、每条路径的目标/更新类型/编码/位深/色彩空间/结果与总结果；
// 没解码的路径（参数错、坏参数）写目标、更新类型、活动位与线路格式、色彩空间的原值。
// 功能 VidPn 与路径信息是两份输入：前者给拓扑与模式，后者给线路格式与色彩空间；本驱动不要求两者逐项一致。

// 拒绝原因的去重与计数。键 = 结果码 × 10 + 字段码（100 个键）；同一键只在第一次写出完整原因。
// G2084_P2020 的两条拓扑原因各占一个键（98、99；9×10+8/9 这两组结果码与字段码不会出现），
// 两条原因因此各写第一次。
#define RKG_DISP_SET_TIMING_REJECT_HDR_CLONE (RKG_DISP_SET_TIMING_REJECT_KEYS - 2u)
#define RKG_DISP_SET_TIMING_REJECT_HDR_FW    (RKG_DISP_SET_TIMING_REJECT_KEYS - 1u)

static VOID
RkgDispSetTimingRejectNote (PRKG_DISP Disp, uint32_t Result, const RKG_DISP_SET_TIMING_REJECT *Reject,
                            uint32_t Target, uint32_t HasTarget, PCSTR Reason, uint32_t ReasonKey)
{
  ULONG Key = (ReasonKey == 1u) ? RKG_DISP_SET_TIMING_REJECT_HDR_CLONE
              : ((ReasonKey == 2u) ? RKG_DISP_SET_TIMING_REJECT_HDR_FW
                                   : ((ULONG)Result * 10u + ((Reject != NULL) ? (ULONG)Reject->Field : 0u)));
  ULONG Word;
  ULONG Bit;

  if (Key >= RKG_DISP_SET_TIMING_REJECT_KEYS) {
    Key = RKG_DISP_SET_TIMING_REJECT_KEYS - 1u;
  }
  Disp->SetTiming.SetTimingRejectCount[Key]++;
  Word = Key / 32u;
  Bit = Key % 32u;
  if ((Disp->SetTiming.SetTimingRejectSeen[Word] & (1u << Bit)) != 0u) {
    return;
  }
  Disp->SetTiming.SetTimingRejectSeen[Word] |= (1u << Bit);
  if (HasTarget != 0u && Reject != NULL && Reject->Path != RKG_DISP_SET_TIMING_NO_PATH) {
    GpuLog('W', RKG_DISP_LOG_MODE " set timings: path %lu target %lu port %lu field %s value 0x%lx -> %s: request "
           "rejected%s%s (%lu so far)", (ULONG)Reject->Path, Target, Target,
           RkgDispCalcSetTimingFieldName(Reject->Field), (ULONG)Reject->Value, RkgDispCalcSetTimingName(Result),
           (Reason != NULL) ? ": " : "", (Reason != NULL) ? Reason : "", Disp->SetTiming.SetTimingRejectCount[Key]);
  } else {
    GpuLog('W', RKG_DISP_LOG_MODE " set timings: call field %s value 0x%lx -> %s: request rejected%s%s (%lu so far)",
           (Reject != NULL) ? RkgDispCalcSetTimingFieldName(Reject->Field) : "none",
           (Reject != NULL) ? (ULONG)Reject->Value : 0UL, RkgDispCalcSetTimingName(Result),
           (Reason != NULL) ? ": " : "", (Reason != NULL) ? Reason : "", Disp->SetTiming.SetTimingRejectCount[Key]);
  }
}

// 色彩空间不支持时，编码与位深仍要写进日志与 Tgt[]：把色彩空间换成一个受支持的值再解一次（其余字段已校验过）。
// Reported 是已报告的目标位图；CurEncoding/CurBits 是各目标当前的线路编码与位深，编码组合计 0 位的路径按它们沿用。
static VOID
RkgDispSetTimingDecodeUnsupported (CONST RKG_DISP_SET_TIMING_IN *In, RKG_DISP_SET_TIMING_OUT *Out, uint32_t Reported,
                                   const uint32_t *CurEncoding, const uint32_t *CurBits)
{
  RKG_DISP_SET_TIMING_IN     Tmp = *In;
  RKG_DISP_SET_TIMING_REJECT Ignored;

  Tmp.ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  (VOID)RkgDispCalcSetTimingPaths(&Tmp, 1u, Out, 1u, Reported, CurEncoding, CurBits, &Ignored);
  Out->ColorSpace = In->ColorSpace;
}

// 某目标的输出色彩空间在 0（G22_P709）与 12（G2084_P2020）之间切换之后写一行"已切换"。两个 HDMI 口的切换
// 动作在 dispout_mode.c 的 RkgDispModeHdrSwitch（重写 AVI 带色度、开或停 DRM 静态元数据信息帧）；目标 2（DP）的动作是
// 按换模式整次重做同一模式（换模式比较对色彩空间多判一条，RkgDispCommitDpMode 里做，VSC 的色度、MSA 的 MISC1 与组 2
// 在那一次重做里改）。这里只写结论：目标、方向、端口一侧的结果。说法与两个 HDMI 口相同（switched、deferred to the next
// lightup）。调用方是时序提交入口，提交本体成功之后调；端口没点亮或显示器关着时切换动作不动硬件，记录留给下一次点亮
// 或唤醒。PASSIVE，自己拿 Disp->Lock。
static VOID
RkgDispHdrCsNote (PRKG_DISP Disp, ULONG Target, ULONG OldCs, ULONG NewCs, ULONG Encoding, ULONG Bits)
{
  PCSTR   Avi = NULL;
  PCSTR   Drm = NULL;
  ULONG   AviColorimetry;
  ULONG   DrmOn;
  ULONG   DrmSeq;
  uint32_t Result;
  PCSTR   State;

  if (Disp == NULL) {
    return;
  }
  // 目标 2（DP）：没有 AVI 与信息帧这两份记录（它们按 HDMI 口号存），结论按点亮时记下的输出色彩空间判——已是这一次
  // 要出的那一个说明换模式已经整次重做过，写 switched；没点亮或这一次没重做时写 deferred to the next lightup，下一次
  // 点亮按新色彩空间配 VSC 与组 2。
  if (Target == RKG_DISP_TGT_DP) {
    ULONG Lit;
    ULONG AppliedCs;
    ULONG WireEnc;
    ULONG WireBits;
    ULONG HdrSdpOn;
    ULONG VscColorimetry;

    RkgLockAcquire(&Disp->Lock);
    Lit = Disp->DpTgt.DpAppliedValid;
    AppliedCs = Disp->Output.DpWire.ColorSpace;
    WireEnc = (Disp->Output.DpWire.Valid != 0) ? Disp->Output.DpWire.Encoding : RKG_DISP_WIRE_RGB;
    WireBits = (Disp->Output.DpWire.Valid != 0) ? Disp->Output.DpWire.Bits : 8u;
    HdrSdpOn = (ULONG)Disp->DpTgt.Dp.HdrSdpOn;
    RkgLockRelease(&Disp->Lock);
    State = (RkgDpCalcCsSwitched(Lit, AppliedCs, NewCs) != 0u) ? "switched" : "deferred to the next lightup";
    // 这一次色彩空间对应的 VSC 色度（0 = 按编码取 BT.709 一侧的缺省值）：HDR 按编码取 BT.2020，RGB 用 BT2020_RGB、
    // YCbCr 用 BT2020_YCC。
    VscColorimetry = (RkgDpCalcCsHdr(NewCs) != 0u)
                         ? ((Encoding == RKG_DISP_WIRE_RGB) ? RKG_DP_VSC_COLORIMETRY_BT2020_RGB
                                                            : RKG_DP_VSC_COLORIMETRY_BT2020_YCC)
                         : 0u;
    GpuLog('I', RKG_DISP_LOG_VIDPN " set timings: target %lu output color space %lu -> %lu (%s): %s; vsc colorimetry %lu, "
           "wire %s %lu-bit, hdr static metadata sdp %s",
           Target, OldCs, NewCs,
           (NewCs == (ULONG)RKG_DISP_SET_TIMING_CS_G2084_P2020) ? "G2084_P2020" : "G22_P709", State, VscColorimetry,
           RkgDispCalcSetTimingWireName(WireEnc), WireBits, (HdrSdpOn != 0u) ? "on" : "off");
    return;
  }
  if (RkgDispCalcTgtIsHdmiPort(Target) == 0u) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  Result = RkgDispModeHdrSwitch(Disp, Target, &Avi, &Drm);
  AviColorimetry = Disp->InfoFrame.AviLast[Target].Colorimetry;
  DrmOn = Disp->InfoFrame.Drm[Target].On;
  DrmSeq = Disp->InfoFrame.Drm[Target].Seq;
  RkgLockRelease(&Disp->Lock);
  State = (Result == RKG_DISP_HDR_SWITCH_DONE) ? "switched"
          : ((Result == RKG_DISP_HDR_SWITCH_NOT_LIT) ? "deferred to the next lightup"
          : ((Result == RKG_DISP_HDR_SWITCH_POWER_OFF) ? "deferred to the wake-up (the display is off)"
                                                       : "NOT switched"));
  GpuLog((Result != RKG_DISP_HDR_SWITCH_FAILED) ? 'I' : 'W',
         RKG_DISP_LOG_VIDPN " set timings: target %lu output color space %lu -> %lu (%s): %s; avi %s (colorimetry %lu), "
         "drm infoframe %s (pkt_en %lu, seq %lu), wire %s %lu-bit",
         Target, OldCs, NewCs,
         (NewCs == (ULONG)RKG_DISP_SET_TIMING_CS_G2084_P2020) ? "G2084_P2020" : "G22_P709",
         State, (Avi != NULL) ? Avi : "unknown", AviColorimetry,
         (Drm != NULL) ? Drm : "unknown", DrmOn, DrmSeq,
         RkgDispCalcSetTimingWireName(Encoding), Bits);
}

// 编码组合计 0 位的路径不是参数错：VidPn 元素未变的请求（停设备、开关显示器电源）系统可以不带
// SelectedWireFormat，驱动沿用该目标当前的编码。第一次写出路径序号、目标、更新类型与活动位，同一目标
// 之后只计数，避免开关显示器电源这类请求把日志刷满。被移除的路径上线路格式不解读，同样沿用：字段里留着
// 非 0 的值时行里写出原值。
static ULONG mgDispStimWire0Seen;                   // 位图：bit n = 目标 n 已写过原因
static ULONG mgDispStimWire0Count[RKG_DISP_TGT_COUNT]; // 每个目标收到该类路径的次数

static VOID
RkgDispSetTimingWire0Note (ULONG Path, ULONG Target, uint32_t Update, uint32_t Active, uint32_t Wire,
                           uint32_t Encoding, uint32_t Bits)
{
  ULONG Bit;

  if (Target >= RKG_DISP_TGT_COUNT) {
    return;
  }
  Bit = 1u << Target;
  mgDispStimWire0Count[Target]++;
  if ((mgDispStimWire0Seen & Bit) != 0u) {
    return;
  }
  mgDispStimWire0Seen |= Bit;
  if ((Wire >> 2) != 0u) {
    GpuLog('I', RKG_DISP_LOG_MODE " set timings: path %lu target %lu update %lu active %lu: wire format 0x%lx not read "
           "(removed path), keeping the current encoding %s %lu-bit (%lu so far)", Path, Target, (ULONG)Update,
           (ULONG)Active, (ULONG)Wire, RkgDispCalcSetTimingWireName(Encoding), (ULONG)Bits,
           mgDispStimWire0Count[Target]);
    return;
  }
  GpuLog('I', RKG_DISP_LOG_MODE " set timings: path %lu target %lu update %lu active %lu: no wire format selected "
         "(unchanged request), keeping the current encoding %s %lu-bit (%lu so far)", Path, Target, (ULONG)Update,
         (ULONG)Active, RkgDispCalcSetTimingWireName(Encoding), (ULONG)Bits, mgDispStimWire0Count[Target]);
}

// 系统没有填输出色彩空间的路径（被移除的路径；没有选线路格式而色彩空间是 RESERVED 的路径）沿用该目标当前的
// 色彩空间，不判不支持。字段里的值与沿用的值不同时写一行说明原值与沿用的值，同一目标之后只计数。
static ULONG mgDispStimCsKeptSeen;                    // 位图：bit n = 目标 n 已写过
static ULONG mgDispStimCsKeptCount[RKG_DISP_TGT_COUNT]; // 每个目标收到该类路径的次数

static VOID
RkgDispSetTimingCsKeptNote (ULONG Path, ULONG Target, uint32_t Update, uint32_t Active, uint32_t Asked,
                            uint32_t Kept)
{
  ULONG Bit;

  if (Target >= RKG_DISP_TGT_COUNT) {
    return;
  }
  Bit = 1u << Target;
  mgDispStimCsKeptCount[Target]++;
  if ((mgDispStimCsKeptSeen & Bit) != 0u) {
    return;
  }
  mgDispStimCsKeptSeen |= Bit;
  GpuLog('I', RKG_DISP_LOG_MODE " set timings: path %lu target %lu update %lu active %lu: output color space 0x%lx "
         "not selected (%s), keeping the current color space %lu (%lu so far)", Path, Target, (ULONG)Update,
         (ULONG)Active, (ULONG)Asked, (Update == 3u) ? "removed path" : "no wire format selected", (ULONG)Kept,
         mgDispStimCsKeptCount[Target]);
}

// 功能 VidPn 里哪些目标处于复制（同一个源接两个目标）。取不到拓扑时返回 0 并把 *Ok 置 0，
// 调用方按提交前记录的目标位图补。只读，不改状态。
static uint32_t
RkgDispSetTimingCopyMask (PGPU_DEVICE Dev, D3DKMDT_HVIDPN hVidPn, uint32_t *Ok)
{
  const DXGK_VIDPN_INTERFACE         *VidPnIface = NULL;
  const DXGK_VIDPNTOPOLOGY_INTERFACE *TopoIface = NULL;
  D3DKMDT_HVIDPNTOPOLOGY              hTopo = 0;
  uint32_t                            Mask = 0u;
  ULONG                               SrcCount;
  ULONG                               Source;

  *Ok = 0u;
  if (Dev == NULL || hVidPn == 0 || !NT_SUCCESS(RkgDispVidpnGetIface(Dev, hVidPn, &VidPnIface)) || VidPnIface == NULL) {
    return 0u;
  }
  if (!NT_SUCCESS(VidPnIface->pfnGetTopology(hVidPn, &hTopo, &TopoIface)) || TopoIface == NULL) {
    return 0u;
  }
  SrcCount = RkgDispSourceCount(Dev->Disp);
  for (Source = 0; Source < SrcCount; Source++) {
    SIZE_T NumPaths = 0;
    SIZE_T i;

    if (!NT_SUCCESS(TopoIface->pfnGetNumPathsFromSource(hTopo, Source, &NumPaths)) || NumPaths < 2u) {
      continue;
    }
    for (i = 0; i < NumPaths; i++) {
      D3DDDI_VIDEO_PRESENT_TARGET_ID Target = D3DDDI_ID_UNINITIALIZED;

      if (NT_SUCCESS(TopoIface->pfnEnumPathTargetsFromSource(hTopo, Source, i, &Target)) &&
          Target < RKG_DISP_TGT_COUNT) {
        Mask |= RKG_DISP_PORT_BIT(Target);
      }
    }
  }
  *Ok = 1u;
  return Mask;
}

// 写一行聚合日志：已解码的路径写目标/更新类型/活动位/编码/位深/色彩空间、回填状态与连接变化编号；未解码的路径
// （参数错、坏参数）写目标、更新类型、活动位与系统送来的线路格式（SelectedWireFormat.Value，十六进制）、输出色彩空间
// 的原值，没有回填状态，写 “status -”；In 为空（还没抄进输入就失败）时只写序号。正常路径与提前返回（坏参数、参数错）
// 都经这里，保证每次调用写一行。
// Ids 是每条路径的输出编号，只有接口挂着、整次调用走到输出回填时才给（其余传 NULL，行与改动前逐字相同）。
// 行长：三条路径都带编号、色彩空间与编号都取最大值时约 400 字节，在 GpuLog 的单行上限（log.c 的 GPU_LOG_LINE_MAX，
// 512 字节含行首时刻）以内；缓冲取同一个长度。
static VOID
RkgDispSetTimingLogLine (CHAR Level, ULONG N, CONST RKG_DISP_SET_TIMING_IN *In, CONST RKG_DISP_SET_TIMING_OUT *Out,
                         CONST ULONG *Stats, ULONG Decoded, ULONG Status, ULONG CommitStatus, CONST uint64_t *Ids)
{
  CHAR   Line[512];
  size_t Used = 0;
  ULONG  i;

  Line[0] = 0;
  (VOID)RtlStringCbPrintfA(Line, sizeof(Line), RKG_DISP_LOG_MODE " set timings: %lu path(s)", N);
  for (i = 0; i < N && i < RKG_DISP_TGT_COUNT; i++) {
    (VOID)RtlStringCbLengthA(Line, sizeof(Line), &Used);
    if (Used >= sizeof(Line)) {
      break;
    }
    if (i < Decoded) {
      (VOID)RtlStringCbPrintfA(Line + Used, sizeof(Line) - Used,
                               "; [%lu] target %lu update %lu active %lu %s %lu-bit cs %lu status 0x%lx",
                               i, (ULONG)Out[i].Target, (ULONG)Out[i].Update, (ULONG)Out[i].Active,
                               RkgDispCalcSetTimingWireName(Out[i].Encoding), (ULONG)Out[i].Bits,
                               (ULONG)Out[i].ColorSpace, Stats[i]);
      if (Ids != NULL && Ids[i] != 0u) {
        (VOID)RtlStringCbLengthA(Line, sizeof(Line), &Used);
        if (Used < sizeof(Line)) {
          (VOID)RtlStringCbPrintfA(Line + Used, sizeof(Line) - Used, " id %llu", (ULONGLONG)Ids[i]);
        }
      }
    } else if (In != NULL) {
      (VOID)RtlStringCbPrintfA(Line + Used, sizeof(Line) - Used,
                               "; [%lu] target %lu update %lu active %lu wire 0x%08lx cs %lu status -",
                               i, (ULONG)In[i].Target, (ULONG)In[i].Update, (ULONG)In[i].Active,
                               (ULONG)In[i].WireFormat, (ULONG)In[i].ColorSpace);
    } else {
      (VOID)RtlStringCbPrintfA(Line + Used, sizeof(Line) - Used, "; [%lu] -", i);
    }
  }
  (VOID)RtlStringCbLengthA(Line, sizeof(Line), &Used);
  if (Used < sizeof(Line)) {
    (VOID)RtlStringCbPrintfA(Line + Used, sizeof(Line) - Used, " -> status 0x%08x (commit 0x%08x)", Status,
                             CommitStatus);
  }
  GpuLog(Level, "%s", Line);
}

// 输出回填之后某条路径的 ConnectionStatus 写成 0xD 时（第一个口唤醒失败、第一个口仍未点亮），把该目标"最后给出
// 的链路状态"记录同步成实际给出的值与这条路径这次用的编号：记录与系统看到的必须一致，下一次同一路径抄到的才是
// 同一个号。链路状态不入队，这里只改记录；接口没挂（编号为 0）时记录不存在，什么都不做。
// CchgLock 是叶级自旋锁：调用方不持 Disp->Lock 或 PowerReqLock，锁内只调纯函数。
static VOID
RkgDispSetTimingLinkNote (PRKG_DISP Disp, uint32_t Target, uint32_t Status, uint64_t Id)
{
  KIRQL Irql;

  if (Disp->ConnChg.CchgHooked == 0u || Id == 0u) {
    return;
  }
  KeAcquireSpinLock(&Disp->ConnChg.CchgLock, &Irql);
  RkgDispCalcCchgLinkSet(&Disp->ConnChg.Cchg, Target, Status, Id);
  KeReleaseSpinLock(&Disp->ConnChg.CchgLock, Irql);
}

// G2084_P2020 被拓扑拒绝时的原因（复制模式，或第一个口归固件）。其它色彩空间返回 0，
// 拒绝行的文字因此与起点逐字相同。1 = 复制模式，2 = 第一个口归固件。
static uint32_t
RkgDispSetTimingHdrWhyKey (const RKG_DISP_SET_TIMING_IN *In)
{
  if (In == NULL || In->ColorSpace != RKG_DISP_SET_TIMING_CS_G2084_P2020) {
    return 0u;
  }
  if (In->Copy != 0u) {
    return 1u;
  }
  if (In->Target == RKG_DISP_PORT0 && In->FirstPortModeset == 0u) {
    return 2u;
  }
  return 0u;
}

static PCSTR
RkgDispSetTimingHdrWhy (uint32_t WhyKey)
{
  if (WhyKey == 1u) {
    return "the source feeds both targets (clone mode)";
  }
  if (WhyKey == 2u) {
    return "the first port is owned by firmware (FirstPortModeset 0)";
  }
  return NULL;
}

// 目标号（target）与路径数（path-count）两条拒绝的原因：写出已报告的目标位图，上板时据此分清是开关 DpPort = 0（位图
// 0x3）还是系统送来了没有报告的目标。其余结果码返回 NULL，拒绝行与改动前逐字相同。Buf 由调用方给。
static PCSTR
RkgDispSetTimingRangeWhy (uint32_t Result, uint32_t Reported, CHAR *Buf, size_t Size)
{
  if (Result == RKG_DISP_SET_TIMING_TARGET) {
    (VOID)RtlStringCbPrintfA(Buf, Size, "the target is not one of the reported targets (reported target mask 0x%lx)",
                             (ULONG)Reported);
    return Buf;
  }
  if (Result == RKG_DISP_SET_TIMING_PATH_COUNT) {
    (VOID)RtlStringCbPrintfA(Buf, Size, "more paths than reported targets (reported target mask 0x%lx)",
                             (ULONG)Reported);
    return Buf;
  }
  return NULL;
}

// 目标 2（DP）这一次选的编码与位深要在报给系统的那几位里（RkgDispCalcDpWireFormat 的结果，与目标模式集同一份）。
// 系统是从目标模式集里那一条的几位当中选的，所以这条路径 pin 住的目标模式决定像素时钟与 VIC：在目标 2 的 EDID
// 模式表里按整组时序找它（RkgDispCalcModeMatch，与提交认模式同一份口径）。找不到时（不是来自 EDID 的目标模式）
// 不判，交给 DP 控制器自己的时序判据；没有 pin 住的目标模式（这次提交不换模式）也不判。
// 返回 1 = 合格或没有可判的输入；0 = 这一位没有被报出。*BitsOut 是这条模式实际报出的几位，供日志写出取值。
static uint32_t
RkgDispSetTimingDpWireOk (PRKG_DISP Disp, D3DKMDT_HVIDPN hVidPn, CONST DXGK_VIDPN_INTERFACE *pVidPnIface,
                          uint32_t Encoding, uint32_t Bits, uint32_t *BitsOut, uint32_t *ClockKhz,
                          uint32_t *VicOut)
{
  RKG_DISP_EDID_MODE    Edid[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_INFO    Info;
  RKG_DISP_DP_WIRE_IN   Wire;
  RKG_DISP_SIGNAL_KEY   Key;
  ULONG                 Width = 0;
  ULONG                 Height = 0;
  uint32_t              Count = 0;
  uint32_t              Index;
  uint32_t              Shift;
  uint32_t              Need;
  uint32_t              WireBits;

  *BitsOut   = 0u;
  *ClockKhz  = 0u;
  *VicOut    = 0u;
  if (Disp == NULL || pVidPnIface == NULL || hVidPn == 0) {
    return 1u;
  }
  RtlZeroMemory(&Key, sizeof(Key));
  if (!RkgDispCommitTargetActiveSize(hVidPn, pVidPnIface, RKG_DISP_TGT_DP, &Width, &Height, &Key, NULL)) {
    return 1u;
  }
  RtlZeroMemory(&Info, sizeof(Info));
  RtlZeroMemory(&Wire, sizeof(Wire));
  RkgLockAcquire(&Disp->Lock);
  if (Disp->Tgt[RKG_DISP_TGT_DP].EdidInfoValid != 0) {
    Info = Disp->Tgt[RKG_DISP_TGT_DP].EdidInfo;
    Count = (Disp->Tgt[RKG_DISP_TGT_DP].EdidModeCount <= RKG_DISP_EDID_MAX_MODES)
                ? (uint32_t)Disp->Tgt[RKG_DISP_TGT_DP].EdidModeCount
                : (uint32_t)RKG_DISP_EDID_MAX_MODES;
    RtlCopyMemory(Edid, Disp->Tgt[RKG_DISP_TGT_DP].EdidModes, Count * sizeof(Edid[0]));
  }
  // 与 RkgDispDpModeTable 同一把锁里取一次：通道数、速率、VSC 色度扩展能力、开关与 EDID 能力是同一份快照。
  Wire.Lanes      = (uint32_t)Disp->DpTgt.Dp.MaxLanes;
  Wire.MaxRateKhz = (uint32_t)Disp->DpTgt.Dp.MaxRate;
  Wire.VscOk      = (uint32_t)Disp->DpTgt.Dp.VscOk;
  Wire.DeepColor  = Disp->DeepColor;
  Wire.WireFormat = Disp->Output.WireFormat;
  Wire.SetTimings = (uint32_t)RkgDispVidpnSetTimings(Disp);
  RkgLockRelease(&Disp->Lock);
  if (Count == 0u) {
    return 1u;
  }
  Index = RkgDispCalcModeMatch(Edid, Count, &Key, 0u);
  if (Index >= Count) {
    return 1u;                                  // 不是 EDID 模式表里的时序：本函数不判
  }
  Wire.Info     = &Info;
  Wire.PixelKhz = (uint32_t)Edid[Index].ClockKhz;
  Wire.Vic      = (uint32_t)Edid[Index].Vic;
  WireBits      = RkgDispCalcDpWireFormat(&Wire);
  *BitsOut      = WireBits;
  *ClockKhz     = Wire.PixelKhz;
  *VicOut       = Wire.Vic;
  Shift = (Encoding == RKG_DISP_WIRE_YUV444) ? RKG_DISP_WIRE_SHIFT_Y444
          : ((Encoding == RKG_DISP_WIRE_YUV422) ? RKG_DISP_WIRE_SHIFT_Y422
          : ((Encoding == RKG_DISP_WIRE_YUV420) ? RKG_DISP_WIRE_SHIFT_Y420 : RKG_DISP_WIRE_SHIFT_RGB));
  Need = ((Bits == 10u) ? RKG_DISP_WIRE_BITS_10 : ((Bits == 12u) ? RKG_DISP_WIRE_BITS_12
                                                                  : RKG_DISP_WIRE_BITS_08)) << Shift;
  return (((WireBits & Need) != 0u) ? 1u : 0u);
}

NTSTATUS APIENTRY
RkgDispSetTimingsFromVidPn (IN_CONST_HANDLE hAdapter, IN_OUT_PDXGKARG_SETTIMINGSFROMVIDPN pSetTimings)
{
  PGPU_DEVICE                Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP                  Disp;
  DXGKARG_COMMITVIDPN        Commit;
  const DXGK_VIDPN_INTERFACE *VidPnIface = NULL;           // 判目标 2 的线路格式时取它 pin 住的目标模式
  RKG_DISP_SET_TIMING_IN     In[RKG_DISP_TGT_COUNT];
  RKG_DISP_SET_TIMING_OUT    Out[RKG_DISP_TGT_COUNT];
  RKG_DISP_SET_TIMING_REJECT Reject;
  ULONG                      Stats[RKG_DISP_TGT_COUNT];
  uint64_t                   Ids[RKG_DISP_TGT_COUNT];       // 各路径 TargetState 要填的连接变化编号
  uint32_t                   CurEnc[RKG_DISP_TGT_COUNT];   // 各目标当前的线路编码，编码组合计 0 位的路径沿用
  uint32_t                   CurBits[RKG_DISP_TGT_COUNT];
  uint32_t                   CurCs[RKG_DISP_TGT_COUNT];   // 各目标当前的输出色彩空间（判 0 与 12 之间的切换）
  uint32_t                   CurValid[RKG_DISP_TGT_COUNT]; // 各目标当前的记录是否生效
  uint32_t                   CopyMask = 0u;                // 复制模式的目标位图
  uint32_t                   CopyOk = 0u;
  uint32_t                   Reported = 0u;                // 已向系统报告的目标位图（位同 PortMask）
  CHAR                       Why[96];                      // 目标号与路径数两条拒绝的原因（写出 Reported）
  ULONG                      N;
  ULONG                      i;
  ULONG                      Unsupported = 0;   // 色彩空间不支持的路径（位同 PortMask）
  ULONG                      FailMask = 0;      // 提交失败时请求的模式没有生效的口（位同 PortMask）
  ULONG                      KeptOk = 0;        // 提交失败时仍然报成功的路径的目标（位同 PortMask）
  ULONG                      IgnoreAll = 0;
  uint32_t                   Result;
  NTSTATUS                   CommitStatus;
  NTSTATUS                   Status;

  if (Dev == NULL || pSetTimings == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_MODE " set timings: display disabled, nothing recorded");
    return STATUS_SUCCESS;
  }
  Disp->SetTiming.SetTimingCalls++;

  RtlZeroMemory(In, sizeof(In));
  RtlZeroMemory(Out, sizeof(Out));
  RtlZeroMemory(Stats, sizeof(Stats));
  RtlZeroMemory(Ids, sizeof(Ids));

  // 目标号的有效范围：显示上下文已向系统报告的目标（与 QueryChildRelations 同源）。开关 DpPort = 1（缺省）时是
  // 0x7，DpPort = 0 时是 0x3：后者与没有第三个目标时逐项相同，目标 2 仍按 field target 拒绝。
  for (i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    if (RkgDispTargetValid(Disp, i)) {
      Reported |= RKG_DISP_PORT_BIT(i);
    }
  }

  N = (ULONG)pSetTimings->PathCount;
  if (N > RKG_DISP_TGT_COUNT || (N != 0u && pSetTimings->pSetTimingPathInfo == NULL)) {
    // 路径数超过目标数或路径数组为空：路径抄不进 In[]。结果码与拒绝字段仍由纯函数给（路径数先于数组判），
    // 日志里的结果码因此与逐条校验用的是同一组：路径数是 path-count，数组为空是 bad-arg。
    RKG_DISP_SET_TIMING_REJECT Bad;
    uint32_t                   BadResult;

    BadResult = RkgDispCalcSetTimingPaths(NULL, N, Out, RKG_DISP_TGT_COUNT, Reported, NULL, NULL, &Bad);
    RkgDispSetTimingRejectNote(Disp, BadResult, &Bad, 0u, 0u,
                               RkgDispSetTimingRangeWhy(BadResult, Reported, Why, sizeof(Why)), 0u);
    GpuLog('W', RKG_DISP_LOG_MODE " set timings: %lu path(s), path array %s -> %s: parameter error, no commit",
           N, (pSetTimings->pSetTimingPathInfo == NULL) ? "NULL" : "present", RkgDispCalcSetTimingName(BadResult));
    RkgDispSetTimingLogLine('W', N, NULL, Out, Stats, 0u, (ULONG)STATUS_INVALID_PARAMETER, 0u, NULL);
    return STATUS_INVALID_PARAMETER;
  }

  // 没有连接变化可报：系统读 ConnectionStatusChanges 的位 0 决定要不要为单路径再调一次（报 1 时它反而会为单路径
  // 再调一次设置时序）。链路状态只体现在每条路径的 TargetState 里、不入队，所以接口挂着时这一位也清 0。
  if (pSetTimings->pResultsFlags != NULL) {
    pSetTimings->pResultsFlags->Value = 0;
  }

  // 复制模式的目标位图。先按功能 VidPn 的拓扑算；取不到拓扑时按提交前记录的目标位图补（下面拿锁时）。
  CopyMask = RkgDispSetTimingCopyMask(Dev, pSetTimings->hFunctionalVidPn, &CopyOk);

  for (i = 0; i < N; i++) {
    CONST DXGK_SET_TIMING_PATH_INFO *P = &pSetTimings->pSetTimingPathInfo[i];

    In[i].Target     = (uint32_t)P->VidPnTargetId;
    In[i].Update     = (uint32_t)P->Input.VidPnPathUpdates;
    In[i].Active     = (uint32_t)P->Input.Active;
    In[i].WireFormat = P->SelectedWireFormat.Value;
    In[i].ColorSpace = (uint32_t)P->OutputWireColorSpace;
    In[i].Copy       = ((In[i].Target < RKG_DISP_TGT_COUNT) &&
                        ((CopyMask & RKG_DISP_PORT_BIT(In[i].Target)) != 0u)) ? 1u : 0u;
    In[i].FirstPortModeset = (uint32_t)Disp->FirstPortModeset;
    if (P->Input.IgnoreConnectivity != 0u) {
      IgnoreAll = 1;
    }
  }

  // 各目标当前的线路编码与位深：编码组合计 0 位的路径（VidPn 元素未变的请求，例如停设备）按它们沿用。
  // 没有生效的记录时按 RGB 8 位，与记录不生效时的实际输出一致。同时记下各目标当前的输出色彩空间，
  // 提交成功后据此判 0 与 12 之间有没有切换。
  RtlZeroMemory(CurEnc, sizeof(CurEnc));
  RtlZeroMemory(CurBits, sizeof(CurBits));
  RtlZeroMemory(CurCs, sizeof(CurCs));
  RtlZeroMemory(CurValid, sizeof(CurValid));
  RkgLockAcquire(&Disp->Lock);
  for (i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    if (!RkgDispTargetValid(Disp, i)) {
      continue;
    }
    CurEnc[i] = (Disp->Tgt[i].SetTimingValid != 0u) ? Disp->Tgt[i].SetTimingEncoding : RKG_DISP_WIRE_RGB;
    CurBits[i] = ((Disp->Tgt[i].SetTimingValid != 0u) && Disp->Tgt[i].SetTimingBits != 0u)
                     ? Disp->Tgt[i].SetTimingBits : 8u;
    CurCs[i] = Disp->Tgt[i].SetTimingColorSpace;
    CurValid[i] = Disp->Tgt[i].SetTimingValid;
  }
  if (CopyOk == 0u) {
    ULONG SrcCount = RkgDispSourceCount(Disp);

    for (i = 0; i < SrcCount; i++) {
      // 三个目标都算：源 0 或源 1 同时接目标 2 也是复制（与 RkgDispSetTimingCopyMask 按拓扑算的口径相同）。
      ULONG M = Disp->Src[i].TargetMask & Reported;
      if (M != 0u && (M & (M - 1u)) != 0u) {
        CopyMask |= M;
      }
    }
  }
  RkgLockRelease(&Disp->Lock);
  if (CopyOk == 0u) {
    for (i = 0; i < N; i++) {
      In[i].Copy = ((In[i].Target < RKG_DISP_TGT_COUNT) &&
                    ((CopyMask & RKG_DISP_PORT_BIT(In[i].Target)) != 0u)) ? 1u : 0u;
    }
  }
  // 各目标当前生效的输出色彩空间：系统没有填色彩空间的路径（被移除的路径等）沿用它；没有生效的记录时按 0。
  for (i = 0; i < N; i++) {
    In[i].CurColorSpace = (In[i].Target < RKG_DISP_TGT_COUNT && CurValid[In[i].Target] != 0u)
                              ? CurCs[In[i].Target] : RKG_DISP_SET_TIMING_CS_G22_P709;
  }

  Result = RkgDispCalcSetTimingPaths(In, N, Out, RKG_DISP_TGT_COUNT, Reported, CurEnc, CurBits, &Reject);
  // 判目标 2 的线路格式要看功能 VidPn 里 pin 住的目标模式；取不到接口时 VidPnIface 留空，这一条不判。
  (VOID)RkgDispVidpnGetIface(Dev, pSetTimings->hFunctionalVidPn, &VidPnIface);
  if (Result == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED && Reject.Path < N) {
    ULONG Bad = (ULONG)Reject.Path;
    uint32_t BadTarget = In[Bad].Target;

    RkgDispSetTimingDecodeUnsupported(&In[Bad], &Out[Bad], Reported, CurEnc, CurBits);
    Unsupported = RKG_DISP_PORT_BIT(BadTarget);
    {
      uint32_t WhyKey = RkgDispSetTimingHdrWhyKey(&In[Bad]);

      RkgDispSetTimingRejectNote(Disp, RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED, &Reject, BadTarget, 1u,
                                 RkgDispSetTimingHdrWhy(WhyKey), WhyKey);
    }
    // 纯函数只返回第一条拒绝；其余路径（至多两条）逐条校验，并核对同一目标两条。Seen 先放第一条不支持的路径
    // 与它前面已核过的路径的目标位图（目标号先过范围再进位图），不然"前面的合法路径与后面的路径同目标"会漏判。
    {
      uint32_t Seen = RKG_DISP_PORT_BIT(BadTarget);
      ULONG   Prior;

      for (Prior = 0; Prior < Bad; Prior++) {
        if (In[Prior].Target < RKG_DISP_TGT_COUNT) {
          Seen |= RKG_DISP_PORT_BIT(In[Prior].Target);
        }
      }
      for (i = 0; i < N; i++) {
        RKG_DISP_SET_TIMING_REJECT Again;
        uint32_t                   R2;

        if (i == Bad) {
          continue;
        }
        if (In[i].Target < RKG_DISP_TGT_COUNT && (Seen & RKG_DISP_PORT_BIT(In[i].Target)) != 0u) {
          Reject.Path = i;
          Reject.Field = RKG_DISP_SET_TIMING_FIELD_TARGET;
          Reject.Value = In[i].Target;
          Result = RKG_DISP_SET_TIMING_DUP_TARGET;
          break;
        }
        R2 = RkgDispCalcSetTimingPaths(&In[i], 1u, &Out[i], 1u, Reported, CurEnc, CurBits, &Again);
        Again.Path = (uint32_t)i;   // 单条调用回的路径序号是相对序号，换回整次调用的路径序号
        if (R2 == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED) {
          // 几条路径的色彩空间都不支持：同样按路径报不支持，整次调用仍成功。
          uint32_t WhyKey = RkgDispSetTimingHdrWhyKey(&In[i]);

          RkgDispSetTimingDecodeUnsupported(&In[i], &Out[i], Reported, CurEnc, CurBits);
          Unsupported |= RKG_DISP_PORT_BIT(In[i].Target);
          Seen |= RKG_DISP_PORT_BIT(In[i].Target);
          RkgDispSetTimingRejectNote(Disp, R2, &Again, In[i].Target, 1u, RkgDispSetTimingHdrWhy(WhyKey), WhyKey);
          continue;
        }
        if (R2 != RKG_DISP_SET_TIMING_OK) {
          Reject = Again;
          Result = R2;
          break;
        }
        Seen |= RKG_DISP_PORT_BIT(In[i].Target);
      }
    }
  }
  if (Result != RKG_DISP_SET_TIMING_OK && Result != RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED) {
    uint32_t Target = (Reject.Path < N) ? In[Reject.Path].Target : 0u;

    RkgDispSetTimingRejectNote(Disp, Result, &Reject, Target, (Reject.Path < N) ? 1u : 0u,
                               RkgDispSetTimingRangeWhy(Result, Reported, Why, sizeof(Why)), 0u);
    GpuLog('W', RKG_DISP_LOG_MODE " set timings: %lu path(s) -> %s: parameter error, no commit", N,
           RkgDispCalcSetTimingName(Result));
    RkgDispSetTimingLogLine('W', N, In, Out, Stats, (Reject.Path < N) ? (ULONG)Reject.Path : 0u,
                            (ULONG)STATUS_INVALID_PARAMETER, 0u, NULL);
    return STATUS_INVALID_PARAMETER;
  }
  if (Result == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED && Unsupported == 0u) {
    // 防御路径：纯函数回的路径级拒绝必然带一条可定位的路径；没有时按参数错处理，不让没法解释的请求进提交。
    RkgDispSetTimingRejectNote(Disp, Result, &Reject, 0u, 0u, NULL, 0u);
    GpuLog('W', RKG_DISP_LOG_MODE " set timings: %lu path(s) -> %s: no path to mark, no commit", N,
           RkgDispCalcSetTimingName(Result));
    RkgDispSetTimingLogLine('W', N, In, Out, Stats, 0u, (ULONG)STATUS_INVALID_PARAMETER, 0u, NULL);
    return STATUS_INVALID_PARAMETER;
  }

  // 沿用当前值的路径在这里已经收下（不判参数错、不判不支持）：各写一行说明（路径序号、目标、更新类型、活动位
  // 与字段原值），同一目标只在第一次写全，之后只计数。哪几项沿用由纯函数在 Out[].Kept 里给：线路格式是编码
  // 组合计 0 位（去掉 Preference [1:0] 后的 30 位全 0），或被移除的路径上留着不合格的值；色彩空间是被移除的
  // 路径上本驱动不接受的值，或没选线路格式的路径上的 RESERVED。色彩空间与沿用的值相同时不写。
  for (i = 0; i < N; i++) {
    if ((Out[i].Kept & RKG_DISP_SET_TIMING_KEPT_WIRE) != 0u) {
      RkgDispSetTimingWire0Note((ULONG)i, (ULONG)In[i].Target, Out[i].Update, Out[i].Active, In[i].WireFormat,
                                Out[i].Encoding, Out[i].Bits);
    }
    if ((Out[i].Kept & RKG_DISP_SET_TIMING_KEPT_COLOR) != 0u && In[i].ColorSpace != Out[i].ColorSpace &&
        (Unsupported & RKG_DISP_PORT_BIT(In[i].Target)) == 0u) {
      RkgDispSetTimingCsKeptNote((ULONG)i, (ULONG)In[i].Target, Out[i].Update, Out[i].Active, In[i].ColorSpace,
                                 Out[i].ColorSpace);
    }
  }

  // 目标 2（DP）：系统选的编码与位深要在这条模式的线路格式位里（与目标模式集同一份规则，RkgDispCalcDpWireFormat）。
  // 不在时按线路格式参数错拒绝，写出路径、字段（wire）与取值（SelectedWireFormat 原值），另写一行说明这条模式的
  // 像素时钟、VIC 与实际报出的四位。报了才可能被选，没报过的一位说明两边用了不同的规则，不能进提交。
  // 沿用了当前编码的路径、被移除的路径与色彩空间不支持的路径不判：它们这次没有选编码。
  for (i = 0; i < N; i++) {
    uint32_t Bits = 0u;
    uint32_t ClockKhz = 0u;
    uint32_t Vic = 0u;

    if (Out[i].Target != RKG_DISP_TGT_DP || Out[i].Update == 3u ||
        (Out[i].Kept & RKG_DISP_SET_TIMING_KEPT_WIRE) != 0u ||
        (Unsupported & RKG_DISP_PORT_BIT(Out[i].Target)) != 0u) {
      continue;
    }
    if (RkgDispSetTimingDpWireOk(Disp, pSetTimings->hFunctionalVidPn, VidPnIface, Out[i].Encoding, Out[i].Bits,
                                 &Bits, &ClockKhz, &Vic) != 0u) {
      continue;
    }
    Reject.Path  = (uint32_t)i;
    Reject.Field = RKG_DISP_SET_TIMING_FIELD_WIRE;
    Reject.Value = In[i].WireFormat;
    RkgDispSetTimingRejectNote(Disp, RKG_DISP_SET_TIMING_WIRE, &Reject, Out[i].Target, 1u,
                               "the format is not one the dp target reports for this mode", 0u);
    GpuLog('W', RKG_DISP_LOG_MODE " set timings: path %lu target %lu port %lu: wire %s %lu-bit is not among the "
           "formats reported for the mode at %lu khz (vic %lu): rgb 0x%02lx yuv444 0x%02lx yuv422 0x%02lx "
           "yuv420 0x%02lx", (ULONG)i, (ULONG)Out[i].Target, (ULONG)Out[i].Target,
           RkgDispCalcSetTimingWireName(Out[i].Encoding), (ULONG)Out[i].Bits, (ULONG)ClockKhz, (ULONG)Vic,
           (ULONG)((Bits >> RKG_DISP_WIRE_SHIFT_RGB) & RKG_DISP_WIRE_GROUP_MASK),
           (ULONG)((Bits >> RKG_DISP_WIRE_SHIFT_Y444) & RKG_DISP_WIRE_GROUP_MASK),
           (ULONG)((Bits >> RKG_DISP_WIRE_SHIFT_Y422) & RKG_DISP_WIRE_GROUP_MASK),
           (ULONG)((Bits >> RKG_DISP_WIRE_SHIFT_Y420) & RKG_DISP_WIRE_GROUP_MASK));
    RkgDispSetTimingLogLine('W', N, In, Out, Stats, (ULONG)i, (ULONG)STATUS_INVALID_PARAMETER, 0u, NULL);
    return STATUS_INVALID_PARAMETER;
  }

  // 本次请求的线路格式先写成 pending：提交本体在取完提交前的记录之后把它搬进 Tgt[]，所以同一次提交的换模式
  // （含第一个口）读到的就是本次的编码；提交失败时本体按提交前的记录退回，入口在调用之后把 pending 清掉。
  {
    RKG_DISP_SET_TIMING_REC_IN RecIn[RKG_DISP_TGT_COUNT];
    RKG_DISP_SET_TIMING_REC    Rec[RKG_DISP_TGT_COUNT];
    uint32_t                   Mask;

    RtlZeroMemory(RecIn, sizeof(RecIn));
    RtlZeroMemory(Rec, sizeof(Rec));
    for (i = 0; i < N; i++) {
      RecIn[i].Target = Out[i].Target;
      RecIn[i].Valid = RkgDispCalcSetTimingValid(Out[i].Update,
                                                 ((Unsupported & RKG_DISP_PORT_BIT(Out[i].Target)) != 0u) ? 1u : 0u);
      RecIn[i].Update = Out[i].Update;
      RecIn[i].Active = Out[i].Active;
      RecIn[i].Encoding = Out[i].Encoding;
      RecIn[i].Bits = Out[i].Bits;
      RecIn[i].ColorSpace = Out[i].ColorSpace;
    }
    Mask = RkgDispCalcSetTimingRecord(RecIn, N, Rec, RKG_DISP_TGT_COUNT);
    if (Mask != 0u) {
      RkgLockAcquire(&Disp->Lock);
      for (i = 0; i < RKG_DISP_TGT_COUNT; i++) {
        if ((Mask & RKG_DISP_PORT_BIT(i)) != 0u) {
          Disp->SetTiming.SetTimingRec[i] = Rec[i];
        }
      }
      Disp->SetTiming.SetTimingPending = Mask;
      RkgLockRelease(&Disp->Lock);
    }
  }
  // 拓扑校验、换模式与记录全部走旧入口的本体。功能 VidPn 是整张的，所以按 ID_ALL 提交；
  // 任一路径要求 IgnoreConnectivity 时按 IGNORE 走（与 CommitVidPn 的 MCC 语义相同）。
  // 进入提交与电源执行段之前递增 PowerDdiInFlight，保证第一个口上电失败排队的子设备断开通知在本 DDI 返回后才派发。
  (VOID)InterlockedIncrement(&Disp->Port0Disc.PowerDdiInFlight);
  RtlZeroMemory(&Commit, sizeof(Commit));
  Commit.hFunctionalVidPn = pSetTimings->hFunctionalVidPn;
  Commit.AffectedVidPnSourceId = D3DDDI_ID_ALL;
  Commit.MonitorConnectivityChecks = (IgnoreAll != 0u) ? D3DKMDT_MCC_IGNORE : D3DKMDT_MCC_ENFORCE;
  Commit.hPrimaryAllocation = NULL;
  CommitStatus = RkgDispCommitVidPnBody(hAdapter, &Commit);
  // 新接口的约定是"参数错以外一律返回成功"：提交本体设不上时它已经按提交前的记录回退，这里不把失败往上报，
  // 由每条路径的 ConnectionStatus（0xD）说明。系统读输出字段，不读返回码。
  Status = STATUS_SUCCESS;

  // 路径收下了、提交本体成功之后，某目标的输出色彩空间在 0（G22_P709）与 12（G2084_P2020）之间
  // 变了，就在 Disp->Lock 下对该口重写 AVI（带色度）并开或停信息帧。提交失败时记录已退回，不动硬件；
  // 被移除的路径（更新类型 3）与色彩空间不支持的路径（复制模式、第一个口归固件）不写这一行。
  for (i = 0; i < N; i++) {
    uint32_t OldCs;
    uint32_t OldValid;

    if (!NT_SUCCESS(CommitStatus) || Out[i].Update == 3u ||
        (Unsupported & RKG_DISP_PORT_BIT(Out[i].Target)) != 0u || Out[i].Target >= RKG_DISP_TGT_COUNT) {
      continue;
    }
    OldCs = CurCs[Out[i].Target];
    OldValid = CurValid[Out[i].Target];
    // 开：新的色彩空间是 12，而旧记录不是生效的 12（0、没有记录、或上一次被拓扑拒绝）。
    // 关：旧的记录是生效的 12，新的回到 0。旧记录是 12 但没生效时硬件本来就没开，不写。
    if ((Out[i].ColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020 &&
         !(OldCs == RKG_DISP_SET_TIMING_CS_G2084_P2020 && OldValid != 0u)) ||
        (Out[i].ColorSpace == RKG_DISP_SET_TIMING_CS_G22_P709 &&
         OldCs == RKG_DISP_SET_TIMING_CS_G2084_P2020 && OldValid != 0u)) {
      RkgDispHdrCsNote(Disp, (ULONG)Out[i].Target, (ULONG)OldCs, (ULONG)Out[i].ColorSpace, (ULONG)Out[i].Encoding,
                       (ULONG)Out[i].Bits);
    }
  }

  // 回填每条路径的输出：前四个输入字段原样保留，只写输出字段。路径被移除时只能报 0xE；正常成功报 0xE，
  // 避免系统为单条活动路径再调一次；色彩空间不支持或提交失败报 0xD。
  //
  // 编号：连接变化接口没挂时恒为常量 RKG_DISP_SET_TIMING_CONN_ID。接口挂着时按队列的编号规则给，链路状态不入队：
  // 该目标"最后给出的链路状态"与本次相同就抄那一条的编号，否则用队列的同一个计数器取一个新编号并记进记录。
  // 先算好全部路径的链路状态，再进一次 CchgLock 批量取号与记记录：锁内只调纯函数，不写日志、不调系统回调、
  // 不取 Disp->Lock。
  //
  // 提交失败时不是每条路径都报 0xD：dxgkrnl 对报了 0xD 的每条路径不看更新类型，把它的源置为不活动、删掉这个源的路径
  // （docs/external/dxgkrnl/vidpn-modes.md 的"时序提交里一条路径报链路配置失败之后"）。没有变化、目标也不在失败的口里的
  // 路径仍然出图，报 0xE（RkgDispCalcSetTimingPathOk）；失败的口由本体在 CommitFailMask 里给出。
  FailMask = (ULONG)InterlockedCompareExchange(&Disp->Recover.CommitFailMask, 0, 0);
  for (i = 0; i < N; i++) {
    uint32_t Unsup = ((Unsupported & RKG_DISP_PORT_BIT(Out[i].Target)) != 0u) ? 1u : 0u;

    Stats[i] = RkgDispCalcSetTimingLinkStatus(Out[i].Update, Unsup,
                                              RkgDispCalcSetTimingPathOk(NT_SUCCESS(CommitStatus) ? 1u : 0u,
                                                                         Out[i].Update, FailMask, Out[i].Target));
    if (!NT_SUCCESS(CommitStatus) && Stats[i] == RKG_DISP_SET_TIMING_LINK_OK && Out[i].Update != 3u) {
      KeptOk |= RKG_DISP_PORT_BIT(Out[i].Target);
    }
  }
  if (!NT_SUCCESS(CommitStatus)) {
    // 每次失败的提交一行：哪些口失败、哪些没有变化的路径仍然报成功。失败的提交本身不是高频事件。
    GpuLog('I', RKG_DISP_LOG_MODE " set timings: the commit failed (0x%08x), failed port mask 0x%lx: the unchanged "
           "path(s) of target mask 0x%lx report 0xe (they still scan out, the os keeps their sources), every other "
           "path reports 0xd (the os deactivates its source and drops its paths without another call)",
           (ULONG)CommitStatus, FailMask, KeptOk);
  }
  if (Disp->ConnChg.CchgHooked != 0u) {
    KIRQL Irql;

    KeAcquireSpinLock(&Disp->ConnChg.CchgLock, &Irql);
    for (i = 0; i < N; i++) {
      Ids[i] = RkgDispCalcCchgLinkId(&Disp->ConnChg.Cchg, Out[i].Target, Stats[i]);
    }
    KeReleaseSpinLock(&Disp->ConnChg.CchgLock, Irql);
  }
  for (i = 0; i < N; i++) {
    DXGK_SET_TIMING_PATH_INFO *P = &pSetTimings->pSetTimingPathInfo[i];

    P->Output.RecheckMPO = 0;
    P->Output.Reserved = 0;
    RtlZeroMemory(&P->TargetState, sizeof(P->TargetState));
    P->TargetState.ConnectionChangeId = (Ids[i] != 0u) ? Ids[i] : RKG_DISP_SET_TIMING_CONN_ID;
    P->TargetState.TargetId = Out[i].Target;
    P->TargetState.ConnectionStatus = Stats[i];
    P->TargetState.Reserved = 0;
    P->DiagnosticInfo = 0x00FFFFFFu;          // 三个 Glitch 字段都填 NONE（0xFF），保留字节为 0
  }

  // pending 在提交成功时已由本体搬进 Tgt[] 并清掉；拓扑校验在取提交前记录之前就失败时它还没被搬走，
  // 这里清掉，下一次提交不会带上这一次的请求。提交失败时本体已把 Tgt[] 退回提交前。
  RkgLockAcquire(&Disp->Lock);
  Disp->SetTiming.SetTimingPending = 0u;
  RkgLockRelease(&Disp->Lock);

  // 每次调用一行：路径数、每条路径的目标/更新类型/编码/位深/色彩空间/结果与连接变化编号，最后是总结果。
  RkgDispSetTimingLogLine(NT_SUCCESS(CommitStatus) ? 'I' : 'W', N, In, Out, Stats, N, (ULONG)Status,
                          (ULONG)CommitStatus, Ids);

  // 显示器电源：系统挂上本接口之后，关开显示器按路径给 Active 位（主机应不应向目标输出信号），不再送子设备电源
  // 请求（开发板实测）。提交本体与输出回填都做完之后，逐条路径问 RkgDispCalcSetTimingPower 要不要向显示器电源的
  // 共用入口提请求；被移除的路径（拓扑变化）与没被收下的路径不提。放在本体之后的原因：
  //   * 关：本体在口还开着时处理这次提交，记录与硬件一致之后再关。
  //   * 开：本体在口关着时只记录（模式没变时一笔不写、变了记下新模式），随后的唤醒步骤按记录重做点亮、窗口与
  //     扫描地址，不受本体"模式没变就不写寄存器"的影响。
  // 唤醒失败时的输出状态与上报：端口 1 保持上面回填的原输出状态（TargetState.ConnectionStatus）不变并直接上报断开；
  // 端口 0 唤醒两次尝试均失败并已关输出时，将本路径 TargetState.ConnectionStatus 更新为 0xD（LinkConfigurationFailed），
  // 并在离开本 DDI 后上报断开。本接口在 PASSIVE（d3dkmddi.h 的 DXGKDDI_SETTIMINGSFROMVIDPN），此处不持 Disp->Lock。
  for (i = 0; i < N; i++) {
    RKG_DISP_STPWR_IN  PwrIn;
    RKG_DISP_STPWR_OUT PwrOut;
    CHAR               Who[RKG_DISP_PWR_WHO_LEN];
    ULONG              T = (ULONG)Out[i].Target;
    BOOLEAN            WakeFailedDisc = FALSE;

    if (T >= RKG_DISP_TGT_COUNT || !RkgDispCalcChildUidValid(Disp->PortMask, T)) {
      continue;
    }
    PwrIn.Update = Out[i].Update;
    PwrIn.Active = Out[i].Active;
    PwrIn.Accepted = (NT_SUCCESS(CommitStatus) && (Unsupported & RKG_DISP_PORT_BIT(T)) == 0u) ? 1u : 0u;
    PwrIn.Gate = (T == RKG_DISP_PORT0) ? RkgDispCalcPowerPort0Gate(Disp->Port0PowerOff, Disp->FirstPortModeset) : 1u;
    RkgLockAcquire(&Disp->Lock);
    PwrIn.PrevActive = Disp->Mon.PowerTimingActive[T];
    // 目标 2 没有 HDMI 口那种关停位与重试位：输出关着（含子设备 D3、断开、点亮失败）都表现为 DpAppliedValid 0。
    PwrIn.PortOff = (RkgDispCalcTgtIsHdmiPort(T) != 0u) ? Disp->Mon.PortPowerOff[T]
                                                        : ((Disp->DpTgt.DpAppliedValid == 0) ? 1u : 0u);
    PwrIn.ResumeRetry = (RkgDispCalcTgtIsHdmiPort(T) != 0u) ? Disp->Mon.PortResumeRetry[T] : 0u;
    (VOID)RkgDispCalcSetTimingPower(&PwrIn, &PwrOut);
    Disp->Mon.PowerTimingActive[T] = PwrOut.NextActive;
    RkgLockRelease(&Disp->Lock);
    if (PwrOut.Action == RKG_DISP_STPWR_NONE) {
      // 不提请求而又不是"状态已经相符"的两种情形各写一行：上板时据此区分"系统没要求"与"驱动没照办"。
      if (PwrOut.Why == RKG_DISP_STPWR_WHY_NOT_ACCEPTED && (PwrIn.Active != 0u) != (PwrIn.PrevActive != 0u)) {
        GpuLog('I', RKG_DISP_LOG_MODE " set timings: power: target %lu active %lu -> %lu not applied: %s (commit "
               "0x%08x, color space %s); display power left as it is (PortPowerOff %lu)", T, (ULONG)PwrIn.PrevActive,
               (ULONG)PwrIn.Active, RkgDispCalcSetTimingPowerWhyName(PwrOut.Why), (ULONG)CommitStatus,
               ((Unsupported & RKG_DISP_PORT_BIT(T)) != 0u) ? "not supported" : "accepted", (ULONG)PwrIn.PortOff);
      } else if (PwrOut.Why == RKG_DISP_STPWR_WHY_REMOVED && PwrIn.PortOff != 0u) {
        GpuLog('I', RKG_DISP_LOG_MODE " set timings: power: target %lu update 3 active %lu: %s; the port stays off "
               "(PortPowerOff %lu) until a path with active 1 arrives for this target", T, (ULONG)PwrIn.Active,
               RkgDispCalcSetTimingPowerWhyName(PwrOut.Why), (ULONG)PwrIn.PortOff);
      }
      continue;
    }
    (VOID)RtlStringCbPrintfA(Who, sizeof(Who), RKG_DISP_LOG_MODE " set timings: power: target %lu active %lu -> %lu%s", T,
                             (ULONG)PwrIn.PrevActive, (ULONG)((PwrIn.Active != 0u) ? 1u : 0u),
                             (PwrOut.Why == RKG_DISP_STPWR_WHY_LEVEL) ? " (active unchanged, the port state did not match)"
                                                                     : "");
    if (RkgDispCalcTgtIsHdmiPort(T) != 0u) {
      RkgDispPortPowerRequest(Dev, T, (PwrOut.Action == RKG_DISP_STPWR_ON) ? 1u : 0u, RKG_DISP_PWR_SRC_TIMING, Who,
                              &WakeFailedDisc);
    } else {
      RkgDispDpPowerRequest(Dev, (PwrOut.Action == RKG_DISP_STPWR_ON) ? 1u : 0u, Who);
    }
    if (T == RKG_DISP_PORT0 && WakeFailedDisc) {
      uint32_t Unsup = ((Unsupported & RKG_DISP_PORT_BIT(T)) != 0u) ? 1u : 0u;
      uint32_t NewStat = RkgDispCalcSetTimingPathStatus(Out[i].Update, Unsup, NT_SUCCESS(CommitStatus) ? 1u : 0u, 1u);

      pSetTimings->pSetTimingPathInfo[i].TargetState.ConnectionStatus = NewStat;
      RkgDispSetTimingLinkNote(Disp, Out[i].Target, NewStat, Ids[i]);
      GpuLog('W', RKG_DISP_LOG_MODE " set timings: path %lu target 0 wake-up failed: TargetState.ConnectionStatus "
             "0x%lx -> 0x%lx (child 0 disconnect deferred outside the DDI)",
             i, Stats[i], (ULONG)NewStat);
      Stats[i] = NewStat;
    }
  }
  // 当路径请求激活目标 0（Update 不为 3、Active 非 0），第一个口归驱动管理、未处于电源关停态且子设备连接态为已连接，
  // 而提交与电源步骤完成后端口 0 仍未点亮（例如目标 0 无可用模式表且 VP2 处于待机）时，按 DDI 约定将路径输出状态写为
  // 0xD（LinkConfigurationFailed），同一原因仅在第一次输出一行日志，此后仅累加计数。
  for (i = 0; i < N; i++) {
    ULONG    T = (ULONG)Out[i].Target;
    uint32_t Unsup;
    uint32_t Conn0 = 0u;
    uint32_t PortOff0 = 0u;
    uint32_t VpSb0;
    uint32_t LeftOff0;
    uint32_t NewStat;
    ULONG    Count;
    BOOLEAN  LogOnce = FALSE;

    if (T != RKG_DISP_PORT0 || Stats[i] == RKG_DISP_SET_TIMING_LINK_FAILED || !NT_SUCCESS(CommitStatus)) {
      continue;
    }
    VpSb0 = (uint32_t)InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0);
    LeftOff0 = (uint32_t)InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0);
    RkgLockAcquire(&Disp->Lock);
    PortOff0 = (uint32_t)Disp->Mon.PortPowerOff[RKG_DISP_PORT0];
    Conn0 = (uint32_t)RkgDispPort0Connected(Disp);
    if (RkgDispCalcSetTimingPort0Unlit(Out[i].Update, Out[i].Active, (uint32_t)Disp->FirstPortModeset,
                                       PortOff0, Conn0, VpSb0, LeftOff0) != 0u) {
      Unsup = ((Unsupported & RKG_DISP_PORT_BIT(T)) != 0u) ? 1u : 0u;
      NewStat = RkgDispCalcSetTimingPathStatus(Out[i].Update, Unsup, 1u, 1u);
      Disp->Port0.Port0UnlitCount++;
      Count = Disp->Port0.Port0UnlitCount;
      if (Disp->Port0.Port0UnlitSeen == 0u) {
        Disp->Port0.Port0UnlitSeen = 1u;
        LogOnce = TRUE;
      }
      RkgLockRelease(&Disp->Lock);
      pSetTimings->pSetTimingPathInfo[i].TargetState.ConnectionStatus = NewStat;
      RkgDispSetTimingLinkNote(Disp, Out[i].Target, NewStat, Ids[i]);
      if (LogOnce) {
        GpuLog('W', RKG_DISP_LOG_MODE " set timings: path %lu target 0 update %lu active %lu remains unlit "
               "(vp2 standby %u, Port0LeftOff %u, PortPowerOff %u, connected %u): TargetState.ConnectionStatus "
               "0x%lx -> 0x%lx (%lu time(s), logged once)",
               i, (ULONG)Out[i].Update, (ULONG)Out[i].Active, VpSb0, LeftOff0, PortOff0, Conn0,
               Stats[i], (ULONG)NewStat, Count);
      }
      Stats[i] = NewStat;
      continue;
    }
    RkgLockRelease(&Disp->Lock);
  }
  (VOID)InterlockedDecrement(&Disp->Port0Disc.PowerDdiInFlight);
  RkgDispHpdKickPort0PowerDisc(Dev, Disp);
  return Status;
}

// ---- DxgkDdiSetTargetContentType ----------------------------------------------------------------
// 显示 DDI 已挂时缺省挂（不经开关）。系统在视频参数请求时给出目标与内容类型；本驱动记进 Tgt[]，并按记录写 AVI 的
// IT 内容位与 CN 字段。只在第二个口与 FirstPortModeset 非 0 的第一个口发（第一个口缺省由固件写 AVI，驱动不访问）。
// AVI 这一次没写成时不改已生效的记录，下一次写 AVI 的路径（换模式、线路格式切换、EDID 读后的补写）按请求重试。
// 参数错返回 STATUS_INVALID_PARAMETER 并写原因；其余一律返回成功，设不上的情形写在日志行里。
// 拒绝去重：同一原因只在第一次写出完整原因，之后只计数（位图 mgDispContentSeen，位 = 原因）。
#define RKG_DISP_CONTENT_R_BAD_TARGET  0u   // 目标号不是已向系统报告的目标（RkgDispTargetValid）
#define RKG_DISP_CONTENT_R_NO_CONTEXT  1u   // 没有显示上下文（GpuDisplay = 0 或 Disp 为空）
static ULONG mgDispContentSeen;             // 位图：bit n = 原因 n 已经写过
static ULONG mgDispContentCount[2];         // 每个原因的总次数（含写日志的那次）

// 把本文件"同一原因只写第一次、之后只计数"的记录清零。这些记录是文件级静态变量，驱动不卸载就一直留着；GPU
// 设备停止后再启动时显示上下文是新建的，日志也应从第一次写起，否则重启设备之后的那一轮日志里看不到原因行
// （例如"没有选线路格式、沿用当前编码"的说明行）。RkgDispCreate 建上下文时调一次：这时设备还没启动完，
// 没有显示 DDI 在运行。新加这一类静态变量时在这里补一行。PASSIVE。
VOID
RkgDispVidpnLogOnceReset (VOID)
{
  (VOID)InterlockedExchange(&RkgDispSignalLogSeq, 0);
  (VOID)InterlockedExchange(&RkgDispCloneSrcEmptyLogSeq, 0);
  (VOID)InterlockedExchange(&RkgDispEnumSrcSideNoFitLogSeq, 0);
  (VOID)InterlockedExchange(&RkgDispEnumTgtSideNoFitLogSeq, 0);
  RtlZeroMemory(mgDispHdrSrcExclSeen, sizeof(mgDispHdrSrcExclSeen));
  RtlZeroMemory(mgDispHdrSrcExclCount, sizeof(mgDispHdrSrcExclCount));
  RtlZeroMemory((PVOID)RkgDispPinnedModeMissCount, sizeof(RkgDispPinnedModeMissCount));
  (VOID)InterlockedExchange(&mgDispDpTgtWhySeen, 0);
  (VOID)InterlockedExchange(&mgDispDpIlaceSeen, 0);
  (VOID)InterlockedExchange(&RkgDispCloneSrcLogSig, 0);
  RtlZeroMemory((PVOID)RkgDispRejectSeen, sizeof(RkgDispRejectSeen));
  RtlZeroMemory((PVOID)RkgDispRejectCount, sizeof(RkgDispRejectCount));
  RtlZeroMemory(mgDispLinkCapsSeen, sizeof(mgDispLinkCapsSeen));
  RtlZeroMemory(mgDispLinkCapsLast, sizeof(mgDispLinkCapsLast));
  RtlZeroMemory(mgDispLinkCapsCount, sizeof(mgDispLinkCapsCount));
  mgDispBehaviorSeen = 0;
  mgDispBehaviorLastReq = 0;
  mgDispBehaviorLastSat = 0;
  mgDispBehaviorLastNot = 0;
  mgDispBehaviorCount = 0;
  mgDispBehaviorNullSeen = 0;
  RtlZeroMemory(mgDispBehaviorNullCount, sizeof(mgDispBehaviorNullCount));
  mgDispStimWire0Seen = 0;
  RtlZeroMemory(mgDispStimWire0Count, sizeof(mgDispStimWire0Count));
  mgDispContentSeen = 0;
  RtlZeroMemory(mgDispContentCount, sizeof(mgDispContentCount));
}

static VOID
RkgDispContentRejectNote (_In_ PRKG_DISP Disp, _In_ ULONG Reason, _In_ ULONG Target, _In_ ULONG Content)
{
  ULONG Bit = 1u << Reason;

  mgDispContentCount[Reason]++;
  if ((mgDispContentSeen & Bit) != 0u) {
    return;
  }
  mgDispContentSeen |= Bit;
  if (Reason == RKG_DISP_CONTENT_R_BAD_TARGET) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " target content: target %lu content %lu (%s) -> the target is not one of the "
           "reported targets (PortMask 0x%lx): request rejected (%lu so far)", Target, Content,
           RkgDispCalcDdiContentName(Content), (Disp != NULL) ? (ULONG)Disp->PortMask : 0UL,
           mgDispContentCount[Reason]);
  } else {
    GpuLog('W', RKG_DISP_LOG_VIDPN " target content: target %lu content %lu (%s) -> the display context is absent "
           "(GpuDisplay %lu): request rejected (%lu so far)", Target, Content, RkgDispCalcDdiContentName(Content),
           (Disp != NULL) ? (ULONG)Disp->GpuDisplay : 0UL, mgDispContentCount[Reason]);
  }
}

NTSTATUS APIENTRY
RkgDispSetTargetContentType (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETTARGETCONTENTTYPE pSetTargetContentTypeArg)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP   Disp;
  ULONG       Target;
  ULONG       Raw;
  uint32_t    Category;
  uint32_t    Itc;
  uint32_t    Cn;
  BOOLEAN     Applies;
  BOOLEAN     Skipped = FALSE;
  BOOLEAN     Written = FALSE;
  PCSTR       Why = NULL;
  PCSTR       Result;

  if (Dev == NULL || pSetTargetContentTypeArg == NULL) {
    return STATUS_INVALID_PARAMETER;                 // 没有适配器就没有日志对象，参数无效照实回
  }
  Disp = Dev->Disp;
  Target = (ULONG)pSetTargetContentTypeArg->TargetId;
  Raw = (ULONG)pSetTargetContentTypeArg->ContentType;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    RkgDispContentRejectNote(Disp, RKG_DISP_CONTENT_R_NO_CONTEXT, Target, Raw);
    return STATUS_SUCCESS;                           // 显示关着时这项请求没有任何效果，按成功回
  }
  if (Target >= RKG_DISP_TGT_COUNT || !RkgDispTargetValid(Disp, Target)) {
    RkgDispContentRejectNote(Disp, RKG_DISP_CONTENT_R_BAD_TARGET, Target, Raw);
    return STATUS_INVALID_PARAMETER;
  }
  Category = RkgDispCalcTargetContent(Raw);
  Itc = 1u;                                          // 收到请求就声明 IT 内容
  Cn = RkgDispHdmiQpAviContentCn(Category);
  Applies = (RkgDispCalcContentApplies(Target, Disp->FirstPortModeset) != 0u) ? TRUE : FALSE;

  RkgLockAcquire(&Disp->Lock);
  // 请求先记进目标：即使这一次写不成，下一次写 AVI 也按它填。已生效的那一份在 Wire.Port[]，由 hdmiqp 的写成功路径填。
  // 只有本口由驱动写 AVI 时才置 ContentValid：不发这一口的记录不参与写 AVI，工具也不该按它报内容类型。
  Disp->Tgt[Target].ContentType = Category;
  if (Applies) {
    Disp->Tgt[Target].ContentValid = 1u;
    Written = RkgDispHdmiQpAviContentSet(Disp, Target, &Skipped, &Why);
  }
  RkgLockRelease(&Disp->Lock);

  if (!Applies) {
    Result = "not sent (this port's AVI is not written by the driver)";
  } else if (Written) {
    Result = "avi rewritten";
  } else if (Skipped) {
    Result = "avi not rewritten, kept for the next avi write (controller clocks are off)";
  } else {
    Result = "avi not rewritten, kept for the next avi write";
  }
  GpuLog((Applies && !Written) ? 'W' : 'I',
         RKG_DISP_LOG_VIDPN " target content: target %lu content %lu (%s -> %s), avi itc %lu cn %lu (cn byte 0x%02x): "
         "%s%s%s", Target, Raw, RkgDispCalcDdiContentName(Raw), RkgDispCalcContentName(Category), (ULONG)Itc,
         (ULONG)Cn, (ULONG)((Cn << RKG_DISP_HDMIQP_AVI_CN_SHIFT) & RKG_DISP_HDMIQP_AVI_CN_MASK), Result,
         (Why != NULL) ? ": " : "", (Why != NULL) ? Why : "");
  return STATUS_SUCCESS;
}

// ==== RecommendFunctionalVidPn 的实现（放在文件末尾，见前面入口处的说明） ====
// ---- RecommendFunctionalVidPn：扩展桌面 ----
// 系统在适配器初始化时给一个空 VidPn，要求驱动填一张"功能 VidPn"：至少一条路径，且拓扑里每个源与目标都要有
// pin 住的模式 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/
// nc-d3dkmddi-dxgkddi_recommendfunctionalvidpn]。
// 第二个口报进 VidPn 且接着时推荐扩展桌面——源 0 → 目标 0（重要性 PRIMARY）、源 1 → 目标 1
// （SECONDARY）。目标 2（DP）报出来且接着时，在两条 HDMI 路径之后再加源 2 → 目标 2（TERTIARY）。桌面坐标没有
// VidPn 接口可写，系统按主路径决定位置；驱动能表达"哪个口是主"的只有 ImportanceOrdinal，所以目标 0 恒为
// PRIMARY，第一个口因此在原点。
// 每口 pin 的模式取该目标模式表的第一条（目标 1 是 EDID ∩ 锁相环的首选，目标 2 是链路带宽内的首选），与
// Commit 换模式的来源相同。两个 HDMI 目标没都接着、开关关掉或目标 0 的模式取不到时回"无推荐"，由系统按
// 单口拓扑自己拼；其余目标的模式取不到时只推荐取得到的那几条。
// 模式表的三个辅助函数在本文件后半（公式表一节），这里先声明。
static ULONG RkgDispTargetModeTable (PRKG_DISP Disp, ULONG Target, RKG_DISP_MODE_DESC *Out, ULONG Max,
                                     RKG_DISP_SIGNAL *Signal, RKG_DISP_EDID_MODE *EdidOut, ULONG EdidMax,
                                     ULONG *EdidCount);
static NTSTATUS RkgDispAddSourceModes (D3DKMDT_HVIDPNSOURCEMODESET hSet,
                                       CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *SetIface,
                                       CONST RKG_DISP_MODE_DESC *Modes, ULONG Count, ULONG *AddedCount,
                                       ULONG *FirstWidth, ULONG *FirstHeight, CONST RKG_DISP_HDR_SRC_CTX *Hdr,
                                       RKG_DISP_HDR_SRC_STAT *Stat, RKG_DISP_S3D_SRC_CTX *S3d);
static NTSTATUS RkgDispAddTargetModes (D3DKMDT_HVIDPNTARGETMODESET hSet,
                                       CONST DXGK_VIDPNTARGETMODESET_INTERFACE *SetIface,
                                       CONST RKG_DISP_MODE_DESC *Modes, ULONG Count,
                                       CONST RKG_DISP_SIGNAL *Signal, CONST RKG_DISP_EDID_MODE *EdidModes,
                                       ULONG EdidCount, uint32_t DeepColor, uint32_t WireFormat, uint32_t SetTimings,
                                       uint32_t Port, CONST RKG_DISP_EDID_INFO *Info,
                                       CONST RKG_DISP_DP_WIRE_IN *DpWire);

// 往功能 VidPn 的拓扑里加一条路径。空 VidPn 的新路径只填本驱动支持的字段：缩放与旋转都是 Identity，
// 颜色基准 SCRGB、gamma 缺省、无复制保护（与 enum 报的支持、路径校验接受的口径一致）。
static NTSTATUS
RkgDispRecommendAddPath (D3DKMDT_HVIDPNTOPOLOGY hTopo, CONST DXGK_VIDPNTOPOLOGY_INTERFACE *TopoIface, ULONG Source,
                         ULONG Target, D3DKMDT_VIDPN_PRESENT_PATH_IMPORTANCE Importance)
{
  D3DKMDT_VIDPN_PRESENT_PATH *pPath = NULL;
  NTSTATUS                    Status;

  Status = TopoIface->pfnCreateNewPathInfo(hTopo, &pPath);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  if (pPath == NULL) {
    return STATUS_UNSUCCESSFUL;
  }
  pPath->VidPnSourceId = Source;
  pPath->VidPnTargetId = Target;
  pPath->ImportanceOrdinal = Importance;
  pPath->ContentTransformation.Scaling = D3DKMDT_VPPS_IDENTITY;
  pPath->ContentTransformation.ScalingSupport.Identity = 1;
  pPath->ContentTransformation.Rotation = D3DKMDT_VPPR_IDENTITY;
  pPath->ContentTransformation.RotationSupport.Identity = 1;
  pPath->Content = D3DKMDT_VPPC_GRAPHICS;
  pPath->CopyProtection.CopyProtectionType = D3DKMDT_VPPMT_NOPROTECTION;
  pPath->GammaRamp.Type = D3DDDI_GAMMARAMP_DEFAULT;
  pPath->VidPnTargetColorBasis = D3DKMDT_CB_SCRGB;

  Status = TopoIface->pfnAddPath(hTopo, pPath);
  if (!NT_SUCCESS(Status)) {
    TopoIface->pfnReleasePathInfo(hTopo, pPath);
  }
  return Status;
}

// 给一个源建模式集、加一条模式、指派并 pin 住。步骤按系统的要求：CreateNewSourceModeSet → AddMode →
// AssignSourceModeSet → AcquireSourceModeSet（pin 只接受这个接口给的句柄）→ PinMode。
static NTSTATUS
RkgDispRecommendPinSourceMode (D3DKMDT_HVIDPN hVidPn, CONST DXGK_VIDPN_INTERFACE *VidPnIface, ULONG Source,
                               CONST RKG_DISP_MODE_DESC *Mode)
{
  D3DKMDT_HVIDPNSOURCEMODESET              hNew = 0;
  D3DKMDT_HVIDPNSOURCEMODESET              hSet = 0;
  CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *NewIface = NULL;
  CONST DXGK_VIDPNSOURCEMODESET_INTERFACE *SetIface = NULL;
  CONST D3DKMDT_VIDPN_SOURCE_MODE         *pMode = NULL;
  NTSTATUS                                 Status;

  Status = VidPnIface->pfnCreateNewSourceModeSet(hVidPn, Source, &hNew, &NewIface);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  // 推荐的功能 VidPn 只 pin 一条 8 位源模式：HDR 由用户打开后系统自己按枚举挑 10 位源模式。
  Status = RkgDispAddSourceModes(hNew, NewIface, Mode, 1, NULL, NULL, NULL, NULL, NULL, NULL);
  if (NT_SUCCESS(Status)) {
    Status = VidPnIface->pfnAssignSourceModeSet(hVidPn, Source, hNew);
    if (NT_SUCCESS(Status)) {
      hNew = 0;                                // 指派成功：模式集归 VidPN，不再 Release
    }
  }
  if (!NT_SUCCESS(Status)) {
    if (hNew != 0) {
      VidPnIface->pfnReleaseSourceModeSet(hVidPn, hNew);
    }
    return Status;
  }
  Status = VidPnIface->pfnAcquireSourceModeSet(hVidPn, Source, &hSet, &SetIface);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Status = SetIface->pfnAcquireFirstModeInfo(hSet, &pMode);
  if (NT_SUCCESS(Status) && pMode != NULL) {
    Status = SetIface->pfnPinMode(hSet, pMode->Id);
    SetIface->pfnReleaseModeInfo(hSet, pMode);
  }
  VidPnIface->pfnReleaseSourceModeSet(hVidPn, hSet);
  return Status;
}

// 目标侧同上。目标模式按 Signal 带上完整时序：驱动提供 ControlInterrupt 后系统不接受全 NOTSPECIFIED 的模式。
// 有 EDID 模式表的目标传去重列表第一条（EdidMode），按这条自己的时序报告；目标 0 退回接管模式时传 NULL，走 Signal。
static NTSTATUS
RkgDispRecommendPinTargetMode (PRKG_DISP Disp, D3DKMDT_HVIDPN hVidPn, CONST DXGK_VIDPN_INTERFACE *VidPnIface,
                               ULONG Target, CONST RKG_DISP_MODE_DESC *Mode, CONST RKG_DISP_SIGNAL *Signal,
                               CONST RKG_DISP_EDID_MODE *EdidMode)
{
  D3DKMDT_HVIDPNTARGETMODESET              hNew = 0;
  D3DKMDT_HVIDPNTARGETMODESET              hSet = 0;
  CONST DXGK_VIDPNTARGETMODESET_INTERFACE *NewIface = NULL;
  CONST DXGK_VIDPNTARGETMODESET_INTERFACE *SetIface = NULL;
  CONST D3DKMDT_VIDPN_TARGET_MODE         *pMode = NULL;
  RKG_DISP_EDID_INFO                       Info = {0};
  RKG_DISP_DP_WIRE_IN                      DpWire;
  ULONG                                    InfoValid = 0;
  NTSTATUS                                 Status;

  Status = VidPnIface->pfnCreateNewTargetModeSet(hVidPn, Target, &hNew, &NewIface);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  // 与枚举同一份能力，推荐出的模式集也带线路格式位。
  // 目标 2（DP）另取链路快照（可用通道数与速率、对端的 VSC 色度扩展能力），与枚举同一把锁里取一次。
  RtlZeroMemory(&DpWire, sizeof(DpWire));
  DpWire.DeepColor  = Disp->DeepColor;
  DpWire.WireFormat = Disp->Output.WireFormat;
  DpWire.SetTimings = (uint32_t)RkgDispVidpnSetTimings(Disp);
  RkgLockAcquire(&Disp->Lock);
  if (Disp->Tgt[Target].EdidInfoValid != 0) {
    Info = Disp->Tgt[Target].EdidInfo;
    InfoValid = 1;
  }
  DpWire.Lanes      = (uint32_t)Disp->DpTgt.Dp.MaxLanes;
  DpWire.MaxRateKhz = (uint32_t)Disp->DpTgt.Dp.MaxRate;
  DpWire.VscOk      = (uint32_t)Disp->DpTgt.Dp.VscOk;
  RkgLockRelease(&Disp->Lock);
  DpWire.Info = (InfoValid != 0) ? &Info : NULL;
  Status = RkgDispAddTargetModes(hNew, NewIface, Mode, 1, Signal, EdidMode, (EdidMode != NULL) ? 1u : 0u,
                                 Disp->DeepColor, Disp->Output.WireFormat, (uint32_t)RkgDispVidpnSetTimings(Disp),
                                 (uint32_t)Target, (InfoValid != 0 && EdidMode != NULL) ? &Info : NULL,
                                 (Target == RKG_DISP_TGT_DP) ? &DpWire : NULL);
  if (NT_SUCCESS(Status)) {
    Status = VidPnIface->pfnAssignTargetModeSet(hVidPn, Target, hNew);
    if (NT_SUCCESS(Status)) {
      hNew = 0;                                // 指派成功：模式集归 VidPN，不再 Release
    }
  }
  if (!NT_SUCCESS(Status)) {
    if (hNew != 0) {
      VidPnIface->pfnReleaseTargetModeSet(hVidPn, hNew);
    }
    return Status;
  }
  Status = VidPnIface->pfnAcquireTargetModeSet(hVidPn, Target, &hSet, &SetIface);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Status = SetIface->pfnAcquireFirstModeInfo(hSet, &pMode);
  if (NT_SUCCESS(Status) && pMode != NULL) {
    Status = SetIface->pfnPinMode(hSet, pMode->Id);
    SetIface->pfnReleaseModeInfo(hSet, pMode);
  }
  VidPnIface->pfnReleaseTargetModeSet(hVidPn, hSet);
  return Status;
}

NTSTATUS APIENTRY
RkgDispRecommendFunctionalVidPn (IN_CONST_HANDLE hAdapter,
                                 IN_CONST_PDXGKARG_RECOMMENDFUNCTIONALVIDPN_CONST pRecommendFunctionalVidPn)
{
  PGPU_DEVICE                         Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP                           Disp;
  CONST DXGK_VIDPN_INTERFACE         *VidPnIface = NULL;
  CONST DXGK_VIDPNTOPOLOGY_INTERFACE *TopoIface = NULL;
  D3DKMDT_HVIDPNTOPOLOGY              hTopo = 0;
  RKG_DISP_REC_PATH                   Rec[RKG_DISP_TGT_COUNT];
  RKG_DISP_REC_PATH                   Added[RKG_DISP_TGT_COUNT];   // 加进拓扑的路径，按加入的次序
  RKG_DISP_MODE_DESC                  Modes[RKG_DISP_MODE_MAX];
  RKG_DISP_SIGNAL                     Sig[RKG_DISP_TGT_COUNT];   // 每个目标 pin 的那条模式的时序
  RKG_DISP_EDID_MODE                  EdidMode[RKG_DISP_TGT_COUNT]; // 去重列表第一条（目标 0 退回接管模式时不用）
  ULONG                               EdidCount[RKG_DISP_TGT_COUNT] = { 0 };
  ULONG                               ConnectedMask = 0;
  ULONG                               RecCount;
  ULONG                               AddedCount = 0;
  ULONG                               Added1 = 0;                  // 目标 1 的路径加进去了
  ULONG                               Added2 = 0;                  // 目标 2（DP）的路径加进去了
  ULONG                               Paths;
  ULONG                               ModeCount;
  ULONG                               Target;
  ULONG                               i;
  ULONG                               Pri0 = 0xFFFFFFFFu;   // 0xFFFFFFFF = 系统没给这一项
  ULONG                               Pri1 = 0xFFFFFFFFu;
  NTSTATUS                            Status;
  const char                         *Pin = "source 0";          // pin 失败时报是哪一步

  if (Dev == NULL || pRecommendFunctionalVidPn == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_RECOMMENDFUNCTIONALVIDPN);
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    GpuLog('I', RKG_DISP_LOG_VIDPN " recommend functional: none (display disabled; the OS builds the topology)");
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
  }
  // 三个目标的连接态，与 QueryChildStatus 同口径。推荐哪些路径由纯函数定：两个 HDMI 目标都接着时是扩展桌面，
  // 目标 2（DP）报出来且接着时在两条 HDMI 路径之后再加源 2 → 目标 2。两个 HDMI 目标没有都接着时维持"无推荐"，
  // 由系统按单口拓扑自己拼；这样 Hdmi1Port = 0 的路径除开关核对行（dispout_core.c）外与改动前相同。
  for (Target = 0; Target < RKG_DISP_TGT_COUNT; Target++) {
    if (RkgDispTargetValid(Disp, Target) && RkgDispCommitTargetConnected(Disp, Target)) {
      ConnectedMask |= RKG_DISP_PORT_BIT(Target);
    }
  }
  RecCount = RkgDispCalcRecommendPaths(Disp->PortMask, ConnectedMask, Rec, RKG_DISP_TGT_COUNT);
  if (RecCount == 0) {
    const char *Why;

    if ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) == 0) {
      Why = "Hdmi1Port 0";
    } else if (Disp->Tgt[RKG_DISP_PORT1].Connected == 0) {
      Why = "port 1 not connected";
    } else {
      Why = "port 0 not connected";
    }
    GpuLog('I', RKG_DISP_LOG_VIDPN " recommend functional: none (%s; the OS builds the topology)", Why);
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
  }
  if (pRecommendFunctionalVidPn->NumberOfVidPnTargets > 0 &&
      pRecommendFunctionalVidPn->pVidPnTargetPrioritizationVector != NULL) {
    Pri0 = pRecommendFunctionalVidPn->pVidPnTargetPrioritizationVector[0];
    if (pRecommendFunctionalVidPn->NumberOfVidPnTargets > 1) {
      Pri1 = pRecommendFunctionalVidPn->pVidPnTargetPrioritizationVector[1];
    }
  }

  // 目标 0 的模式必须有：取它作主路径。目标 1、目标 2 的模式表可能为空（EDID 读失败、DP 的链路不够），
  // 这时只推荐取得到模式的那些路径。
  ModeCount = RkgDispTargetModeTable(Disp, RKG_DISP_PORT0, &Modes[RKG_DISP_PORT0], 1, &Sig[RKG_DISP_PORT0],
                                     &EdidMode[RKG_DISP_PORT0], 1, &EdidCount[RKG_DISP_PORT0]);
  if (ModeCount == 0) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " recommend functional: target 0 has no mode (takeover %s), no recommendation",
           (Disp->Post.Timing.Valid != 0) ? "timing read" : "timing missing");
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
  }

  Status = RkgDispVidpnGetIface(Dev, pRecommendFunctionalVidPn->hRecommendedFunctionalVidPn, &VidPnIface);
  if (!NT_SUCCESS(Status)) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " recommend functional: cannot get the interface of the recommended vidpn "
           "(status 0x%08x)", (ULONG)Status);
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
  }
  Status = VidPnIface->pfnGetTopology(pRecommendFunctionalVidPn->hRecommendedFunctionalVidPn, &hTopo, &TopoIface);
  if (!NT_SUCCESS(Status)) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " recommend functional: cannot get the topology (status 0x%08x)", (ULONG)Status);
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
  }

  // 按纯函数给出的次序加路径：两个 HDMI 目标在前，目标 2（DP）在后。目标 0 加不进去就整张回"无推荐"；
  // 其余目标没有可用的模式或加不进去时跳过它并写一行，仍推荐剩下的路径。
  Paths = 0;
  for (i = 0; i < RecCount; i++) {
    Target = Rec[i].Target;
    if (Target != RKG_DISP_PORT0) {
      ModeCount = RkgDispTargetModeTable(Disp, Target, &Modes[Target], 1, &Sig[Target], &EdidMode[Target], 1,
                                         &EdidCount[Target]);
      if (ModeCount == 0) {
        GpuLog('W', RKG_DISP_LOG_VIDPN " recommend functional: target %lu has no usable mode: no path to it", Target);
        continue;
      }
    }
    Status = RkgDispRecommendAddPath(hTopo, TopoIface, Rec[i].Source, Target,
                                     (D3DKMDT_VIDPN_PRESENT_PATH_IMPORTANCE)Rec[i].Importance);
    if (!NT_SUCCESS(Status)) {
      if (Target == RKG_DISP_PORT0) {
        GpuLog('W', RKG_DISP_LOG_VIDPN " recommend functional: cannot add path 0->0 (status 0x%08x)", (ULONG)Status);
        return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
      }
      GpuLog('W', RKG_DISP_LOG_VIDPN " recommend functional: cannot add path %lu->%lu (status 0x%08x): skipped",
             Rec[i].Source, Target, (ULONG)Status);
      continue;
    }
    Added[AddedCount] = Rec[i];
    AddedCount++;
    Paths++;
    if (Target == RKG_DISP_PORT1) {
      Added1 = 1;
    } else if (Target == RKG_DISP_TGT_DP) {
      Added2 = 1;
    }
  }

  // 每个源与目标都要 pin 住模式，功能 VidPn 才算成立。任一步失败就整张回"无推荐"，系统会按单口拓扑自己拼。
  Status = STATUS_SUCCESS;
  for (i = 0; i < AddedCount; i++) {
    Target = Added[i].Target;
    Pin = (Target == RKG_DISP_PORT0) ? "source 0" : (Target == RKG_DISP_PORT1) ? "source 1" : "source 2";
    Status = RkgDispRecommendPinSourceMode(pRecommendFunctionalVidPn->hRecommendedFunctionalVidPn, VidPnIface,
                                           Added[i].Source, &Modes[Target]);
    if (NT_SUCCESS(Status)) {
      Pin = (Target == RKG_DISP_PORT0) ? "target 0" : (Target == RKG_DISP_PORT1) ? "target 1" : "target 2";
      Status = RkgDispRecommendPinTargetMode(Disp, pRecommendFunctionalVidPn->hRecommendedFunctionalVidPn, VidPnIface,
                                             Target, &Modes[Target], &Sig[Target],
                                             (EdidCount[Target] != 0) ? &EdidMode[Target] : NULL);
    }
    if (!NT_SUCCESS(Status)) {
      break;
    }
  }
  if (!NT_SUCCESS(Status)) {
    GpuLog('W', RKG_DISP_LOG_VIDPN " recommend functional: %s mode pin failed (status 0x%08x): no recommendation",
           Pin, (ULONG)Status);
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
  }

  GpuLog('I', RKG_DISP_LOG_VIDPN
         " recommend functional: %lu path(s) (source 0->target 0 primary%s), request reason %lu, priority [%lu %lu]",
         Paths,
         (Added1 != 0 && Added2 != 0) ? ", source 1->target 1 secondary, source 2->target 2 tertiary"
         : (Added1 != 0)             ? ", source 1->target 1 secondary"
         : (Added2 != 0)             ? ", source 2->target 2 tertiary"
                                     : " only",
         (ULONG)pRecommendFunctionalVidPn->RequestReason, Pri0, Pri1);
  return STATUS_SUCCESS;
}

// ---- 每口的就绪结论（Escape 0xE0E、disp.port 日志与 gpudiag ports） ----------------------------------------------
// 驱动在接上、提交与换模式之后一帧之内写一行结论，字段同时留存在 Disp->LightUp.Ready[口]，0xE0E 读回同一份。
// 结论行由纯函数 RkgDispCalcReadyLine 组装（判据只读这一行与 gpudiag ports，不解析别的日志去推断）。
// 接收端名与首选模式取 Tgt[口].EdidInfo 的解析结果；生效模式取 Port0Applied / Port1Applied；扫描状态按本口
// 当前是否在出帧判（第一个口 RkgDispPort0NotScanning、第二个口 RkgDispVpLit 的 VP 状态），不另读寄存器。
// PASSIVE；写点都在提交与热插拔处置里，读点是 Escape（同样 PASSIVE）。

// 一个 EDID 模式的刷新率（赫兹，四舍五入）。像素时钟与整帧像素数都不可用时返回 0。
static ULONG
RkgDispReadyModeHz (CONST RKG_DISP_EDID_MODE *Mode)
{
  uint64_t Total;

  if (Mode == NULL || Mode->ClockKhz == 0u || Mode->HTotal == 0u || Mode->VTotal == 0u) {
    return 0;
  }
  Total = (uint64_t)Mode->HTotal * (uint64_t)Mode->VTotal;
  return (ULONG)(((uint64_t)Mode->ClockKhz * 1000ull + Total / 2ull) / Total);
}

// 一个口的首选模式：EDID 模式表里带 Preferred 的那一条；没有时取第一条有时序的（EDID 的 DTD 次序把首选排在前面）。
// 没有 EDID 时返回 0。调用方持 Disp->Lock 或在单线程的写点调用。
static uint32_t
RkgDispReadyPreferred (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ RKG_DISP_EDID_MODE *Out)
{
  ULONG Count;
  ULONG I;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Out == NULL) {
    return 0u;
  }
  if (Disp->Tgt[Port].EdidInfoValid == 0u) {
    return 0u;
  }
  Count = (Disp->Tgt[Port].EdidModeCount <= RKG_DISP_EDID_MAX_MODES) ? Disp->Tgt[Port].EdidModeCount
                                                                     : RKG_DISP_EDID_MAX_MODES;
  for (I = 0; I < Count; I++) {
    if (Disp->Tgt[Port].EdidModes[I].Preferred != 0u && Disp->Tgt[Port].EdidModes[I].HDisplay != 0u) {
      *Out = Disp->Tgt[Port].EdidModes[I];
      return 1u;
    }
  }
  for (I = 0; I < Count; I++) {
    if (Disp->Tgt[Port].EdidModes[I].HDisplay != 0u) {
      *Out = Disp->Tgt[Port].EdidModes[I];
      return 1u;
    }
  }
  return 0u;
}

// 记一行结论：组装、写日志、把字段留进 Disp->LightUp.Ready[口]。Ready 为 0 时 Step 与 Reason 说明停在哪一步。
// Start100ns 是事件开始时刻；为 0 时用时记 0。PASSIVE；调用方不得持 Disp->Lock（本函数自己取，并把 Seq 递增包住
// 整份记录：先加到奇数、写完置 Valid、再加到偶数）。日志在放锁之后写。
VOID
RkgDispPortReadyNote (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Ready, _In_ ULONG64 Start100ns,
                      _In_ uint32_t Step, _In_opt_ PCSTR Reason)
{
  RKG_DISP_READY_IN      In;
  RKG_DISP_EDID_MODE     Preferred;
  RKG_DISP_EDID_MODE     Committed;
  RKG_DISP_PORT_READY   *Rec;
  CHAR                   Line[RKG_DISP_READY_LINE_CHARS];
  ULONG64                Now;
  uint32_t               HasPreferred;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(&Preferred, sizeof(Preferred));
  RtlZeroMemory(&Committed, sizeof(Committed));
  HasPreferred = RkgDispReadyPreferred(Disp, Port, &Preferred);
  In.Port = (uint32_t)Port;
  In.Ready = (Ready != FALSE) ? 1u : 0u;
  In.Step = Step;
  In.Connected = (Port == RKG_DISP_PORT0) ? ((RkgDispPort0Connected(Disp) != FALSE) ? 1u : 0u)
                                          : ((Disp->Tgt[RKG_DISP_PORT1].Connected != 0u) ? 1u : 0u);
  In.ScanOk = (Port == RKG_DISP_PORT0) ? ((RkgDispPort0NotScanning(Disp) != FALSE) ? 0u : 1u)
                                      : ((RkgDispVpLit(Disp, RKG_DISP_PORT1) != FALSE) ? 1u : 0u);
  In.HasEdid = (HasPreferred != 0u) ? 1u : 0u;
  In.PreferredW = Preferred.HDisplay;
  In.PreferredH = Preferred.VDisplay;
  In.PreferredHz = RkgDispReadyModeHz(&Preferred);
  if (Port == RKG_DISP_PORT0) {
    if (Disp->Port0.Port0AppliedValid != 0u) {
      Committed = Disp->Port0.Port0Applied;
    }
  } else {
    if (Disp->Port1.Port1AppliedValid != 0u) {
      Committed = Disp->Port1.Port1Applied;
    }
  }
  In.CommittedW = Committed.HDisplay;
  In.CommittedH = Committed.VDisplay;
  In.CommittedHz = RkgDispReadyModeHz(&Committed);
  if (Disp->Tgt[Port].EdidInfoValid != 0u) {
    ULONG I;
    for (I = 0; I + 1u < RKG_DISP_READY_NAME_CHARS && Disp->Tgt[Port].EdidInfo.MonitorName[I] != '\0'; I++) {
      In.Receiver[I] = Disp->Tgt[Port].EdidInfo.MonitorName[I];
    }
  }
  In.Reason = (Ready != FALSE) ? NULL : ((Reason != NULL) ? Reason : "no reason recorded");
  Now = GpuNow100ns();
  In.ElapsedMs = (Start100ns != 0ull && Now >= Start100ns) ? (uint32_t)((Now - Start100ns) / 10000ull) : 0u;
  Rec = &Disp->LightUp.Ready[Port];
  (VOID)InterlockedIncrement(&Rec->Seq);             // 奇数 = 正在写这一份
  Rec->Ready = In.Ready;
  Rec->ElapsedMs = In.ElapsedMs;
  Rec->Connected = In.Connected;
  Rec->ScanOk = In.ScanOk;
  Rec->HasEdid = In.HasEdid;
  Rec->PreferredW = In.PreferredW;
  Rec->PreferredH = In.PreferredH;
  Rec->PreferredHz = In.PreferredHz;
  Rec->CommittedW = In.CommittedW;
  Rec->CommittedH = In.CommittedH;
  Rec->CommittedHz = In.CommittedHz;
  Rec->Step = Step;
  RtlStringCchCopyA(Rec->Receiver, RKG_DISP_READY_NAME_CHARS, In.Receiver);
  RtlStringCchCopyA(Rec->Reason, RKG_DISP_READY_REASON_CHARS,
                    (In.Reason != NULL) ? In.Reason : "");
  Rec->At100ns = Now;
  (VOID)InterlockedExchange(&Rec->Valid, 1);
  (VOID)InterlockedIncrement(&Rec->Seq);             // 偶数 = 一份完整记录
  RkgLockRelease(&Disp->Lock);
  (VOID)RkgDispCalcReadyLine(&In, Line, RTL_NUMBER_OF(Line));
  GpuLog((Ready != FALSE) ? 'I' : 'W', RKG_DISP_LOG_PORT " %s", Line);
}

// 0xE0E 的出参：两个口的结论记录与硬件翻转队列的合计。没有显示上下文时只写块头，口记录与合计为 0。
// PASSIVE；不读寄存器。读侧持 Disp->Lock：每个口先读 Seq、整份拷贝、再读 Seq，两次相同才采用（写侧在同一把锁下
// 递增 Seq 包住整份更新，见 RKG_DISP_PORT_READY 的说明）。
VOID
RkgDispPortsStateFill (_Inout_opt_ PRKG_DISP Disp, _Out_ rkgpu_disp_ports_out *Out)
{
  RKG_HWFQ_TOTALS Totals;
  ULONG64         Now;
  ULONG           Port;
  ULONG           Tries;

  if (Out == NULL) {
    return;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->size = sizeof(*Out);
  Out->version = RKGPU_DISP_PORTS_VERSION;
  Out->port_count = RKG_DISP_PORT_COUNT;
  Now = GpuNow100ns();
  Out->query_ms = (Now / 10000ull > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)(Now / 10000ull);
  RtlZeroMemory(&Totals, sizeof(Totals));
  if (Disp == NULL) {
    for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
      Out->Port[Port].AgeMs = RKGPU_DISP_PORTS_AGE_NONE;
    }
    return;
  }
  RkgDispHwfqTotalsFill(Disp, &Totals);
  Out->hwfq_queued = Totals.Queued;
  Out->hwfq_shown = Totals.Shown;
  Out->hwfq_late = Totals.Late;
  Out->hwfq_cancelled = Totals.Cancelled;
  Out->hwfq_flushed = Totals.Flushed;
  Out->hwfq_os_late = Totals.OsLate;
  Out->hwfq_layers = Totals.Layers;
  RkgLockAcquire(&Disp->Lock);
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    PRKG_DISP_PORT_READY      Rec = &Disp->LightUp.Ready[Port];
    rkgpu_disp_ports_port    *P = &Out->Port[Port];
    RKG_DISP_PORT_READY       Snap;

    P->Port = (uint32_t)Port;
    P->AgeMs = RKGPU_DISP_PORTS_AGE_NONE;
    RtlZeroMemory(&Snap, sizeof(Snap));
    for (Tries = 0; Tries < 2u; Tries++) {
      LONG Before = InterlockedCompareExchange(&Rec->Seq, 0, 0);
      LONG After;

      if ((Before & 1) != 0 || Rec->Valid == 0) {
        break;                                   // 正在写，或还没有结论
      }
      Snap = *Rec;
      After = InterlockedCompareExchange(&Rec->Seq, 0, 0);
      if (Before == After) {
        P->Flags |= RKGPU_DISP_PORTS_FLAG_VALID;
        break;
      }
    }
    if ((P->Flags & RKGPU_DISP_PORTS_FLAG_VALID) == 0u) {
      continue;
    }
    if (Snap.Ready != 0u) {
      P->Flags |= RKGPU_DISP_PORTS_FLAG_READY;
    }
    if (Snap.ScanOk != 0u) {
      P->Flags |= RKGPU_DISP_PORTS_FLAG_SCAN_OK;
    }
    if (Snap.Connected != 0u) {
      P->Flags |= RKGPU_DISP_PORTS_FLAG_CONNECTED;
    }
    if (Snap.HasEdid != 0u) {
      P->Flags |= RKGPU_DISP_PORTS_FLAG_EDID;
    }
    P->ElapsedMs = Snap.ElapsedMs;
    P->PreferredW = Snap.PreferredW;
    P->PreferredH = Snap.PreferredH;
    P->PreferredHz = Snap.PreferredHz;
    P->CommittedW = Snap.CommittedW;
    P->CommittedH = Snap.CommittedH;
    P->CommittedHz = Snap.CommittedHz;
    P->Step = Snap.Step;
    RtlStringCchCopyA(P->Receiver, RTL_NUMBER_OF(P->Receiver), Snap.Receiver);
    RtlStringCchCopyA(P->Reason, RTL_NUMBER_OF(P->Reason), Snap.Reason);
    if (Now >= Snap.At100ns) {
      uint64_t AgeMs = (Now - Snap.At100ns) / 10000ull;
      P->AgeMs = (AgeMs > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)AgeMs;
    } else {
      P->AgeMs = 0u;
    }
  }
  RkgLockRelease(&Disp->Lock);
}
