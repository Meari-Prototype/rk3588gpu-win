// hrx_calc_pin.h：交帧率的统计窗口、模式表与交集、引脚处理函数的判定、代号变化与同一代号内的恢复。
// 文档：HRX-CAP-AVS-PIN、HRX-CAP-AVS-FLT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 由 hrx_calc.h 原样拆出的纯函数子头，规矩同 hrx_calc.h 的文件头：不包含内核头，函数都是 static __inline，
// 内核侧经 hrx.h 在 ntddk.h 之后包含。先包含 hrx_regs.h 与所依赖的子头，可以单独包含；
// 包含方照旧只包含伞头 hrx_calc.h。

#pragma once

#include "hrx_regs.h"
#include "hrx_calc_frame.h"
#include "hrx_calc_sigfsm.h"

// =====================================================================================================================
// 交帧率的统计窗口（HRX-CAP-AVS-PIN：[HRX-CAP-AVS] 的"交帧率"）
// =====================================================================================================================

// RUN 期间每交出一个样本记一次；窗口满 HRX_PIN_RATE_WINDOW_100NS（1 秒）时结算一次，读数存进设备
// 上下文（"最近一秒"），诊断属性 READY 随时读得到，不必为统计专门执行一段采集。按交出的样本计、不按
// 完成中断计：应用归还帧缓冲慢时交帧率低于信号的帧率，读数是应用实际收到的帧率。
#define HRX_PIN_RATE_WINDOW_100NS 10000000ull

typedef struct {
    uint64_t Start;      // 窗口起点：窗口里第一个样本的交出时刻（精确中断时间，100 ns）；0 = 还没开始
    uint64_t Samples;    // 起点之后交出的样本数（输入画面与黑帧）
    uint64_t Input;      // 其中的输入画面
    uint32_t ConvMaxUs;  // 窗口内单帧格式转换的最长用时（微秒）
    uint64_t DropBase;   // 窗口起点时引脚流统计的丢帧总数
    uint64_t FifoBase;   // 窗口起点时缓冲环的 FIFO 上溢总数
    uint64_t RunStart;   // 本次 RUN 第一个样本的交出时刻；0 = 还没有样本
    uint64_t RunSamples; // 本次 RUN 第一个样本之后交出的样本数
    uint64_t RunInput;   // 本次 RUN 交出的输入画面（含第一个样本）
    uint64_t RunLast;    // 本次 RUN 最后一个样本的交出时刻
} HRX_PIN_RATE_WINDOW;

typedef struct {
    uint64_t Samples;   // 样本数（窗口起点之后的）
    uint64_t Input;     // 其中的输入画面
    uint64_t Elapsed;   // 窗口长度（100 ns）
    uint32_t CentiFps;  // 每秒样本数 × 100，四舍五入
    uint32_t ConvMaxUs; // 窗口内单帧格式转换的最长用时（微秒）
    uint64_t Dropped;   // 窗口内引脚流统计的丢帧增量
    uint64_t FifoOverflow; // 窗口内缓冲环的 FIFO 上溢增量
} HRX_PIN_RATE_REPORT;

// 每秒样本数 × 100：样本数 × 10^9 ÷ 用时（100 ns），四舍五入；用时为 0 时为 0。样本数在一窗之内
// 远小于 1.8 × 10^10，乘积不溢出。
static __inline uint32_t HrxPinRateCentiFps(uint64_t Samples, uint64_t Elapsed100ns)
{
    uint64_t v;

    if (Elapsed100ns == 0ull) {
        return 0u;
    }
    v = (Samples * 1000000000ull + Elapsed100ns / 2ull) / Elapsed100ns;
    return (v > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)v;
}

// RUN 进入时清零（处理函数从第一个样本起计）。
static __inline void HrxPinRateReset(HRX_PIN_RATE_WINDOW *W)
{
    W->Start = 0ull;
    W->Samples = 0ull;
    W->Input = 0ull;
    W->ConvMaxUs = 0u;
    W->DropBase = 0ull;
    W->FifoBase = 0ull;
    W->RunStart = 0ull;
    W->RunSamples = 0ull;
    W->RunInput = 0ull;
    W->RunLast = 0ull;
}

// 开新窗口：以 Now 为起点，丢帧与 FIFO 上溢以当前总数为基准。
static __inline void HrxPinRateOpen(HRX_PIN_RATE_WINDOW *W, uint64_t Now, uint64_t DropTotal, uint64_t FifoTotal)
{
    W->Start = Now;
    W->Samples = 0ull;
    W->Input = 0ull;
    W->ConvMaxUs = 0u;
    W->DropBase = DropTotal;
    W->FifoBase = FifoTotal;
}

// 记一个交出的样本。Now 是交出时刻；Input 为 1 表示输入画面（不是黑帧）；ConvUs 是这一帧格式转换的
// 用时（黑帧为 0）；DropTotal 与 FifoTotal 是此刻引脚流统计的丢帧总数与缓冲环的 FIFO 上溢总数。
// 窗口里第一个样本只定起点、不计入样本数（N 个间隔对应 N + 1 个样本，率 = N ÷ 用时）。窗口满 1 秒
// 时返回 1，*Out 带出这一窗的读数，并以 Now 为下一窗的起点；否则返回 0。时间倒退（不应发生）时从
// Now 重新开窗。缓冲环在帧 DMA 重开时清零计数：FIFO 上溢总数小于基准时按从 0 起算。
static __inline uint32_t HrxPinRateRecord(HRX_PIN_RATE_WINDOW *W, uint64_t Now, uint32_t Input, uint32_t ConvUs,
                                          uint64_t DropTotal, uint64_t FifoTotal, HRX_PIN_RATE_REPORT *Out)
{
    if (W->RunStart == 0ull || Now < W->RunLast) {
        W->RunStart = Now;
        W->RunSamples = 0ull;
        W->RunInput = 0ull;
    } else {
        W->RunSamples++;
    }
    if (Input != 0u) {
        W->RunInput++;
    }
    W->RunLast = Now;
    if (W->Start == 0ull || Now < W->Start) {
        HrxPinRateOpen(W, Now, DropTotal, FifoTotal);
        return 0u;
    }
    W->Samples++;
    if (Input != 0u) {
        W->Input++;
    }
    if (ConvUs > W->ConvMaxUs) {
        W->ConvMaxUs = ConvUs;
    }
    if (Now - W->Start < HRX_PIN_RATE_WINDOW_100NS) {
        return 0u;
    }
    Out->Samples = W->Samples;
    Out->Input = W->Input;
    Out->Elapsed = Now - W->Start;
    Out->CentiFps = HrxPinRateCentiFps(W->Samples, Out->Elapsed);
    Out->ConvMaxUs = W->ConvMaxUs;
    Out->Dropped = (DropTotal >= W->DropBase) ? (DropTotal - W->DropBase) : DropTotal;
    Out->FifoOverflow = (FifoTotal >= W->FifoBase) ? (FifoTotal - W->FifoBase) : FifoTotal;
    HrxPinRateOpen(W, Now, DropTotal, FifoTotal);
    return 1u;
}

// 本次 RUN 的总读数（停止时写 pin: stop rate 一行）：第一个样本到最后一个样本之间的样本数与用时。
static __inline void HrxPinRateRunTotal(const HRX_PIN_RATE_WINDOW *W, HRX_PIN_RATE_REPORT *Out)
{
    Out->Samples = W->RunSamples;
    Out->Input = W->RunInput;
    Out->Elapsed = (W->RunStart != 0ull && W->RunLast >= W->RunStart) ? (W->RunLast - W->RunStart) : 0ull;
    Out->CentiFps = HrxPinRateCentiFps(W->RunSamples, Out->Elapsed);
    Out->ConvMaxUs = 0u;
    Out->Dropped = 0ull;
    Out->FifoOverflow = 0ull;
}

// =====================================================================================================================
// 模式表与交集（HRX-CAP-AVS-FLT：[HRX-CAP-AVS] 的"数据范围""交集处理"两节）
// =====================================================================================================================

// 协商的子类型（数据范围与交集按它判定；与 hrx_conv.h 的 HRX_CONV_OUT_* 数值相同，
// hrx_filter.c 用 C_ASSERT 核对）。顺序即数据范围的顺序：NV12、YUY2、RGB32。
#define HRX_MODE_FMT_NV12  0u
#define HRX_MODE_FMT_YUY2  1u
#define HRX_MODE_FMT_RGB32 2u

// 模式表的模式数上限：EDID 第 1 档声明 15 个模式（第 0 档 13 个）；当前信号不与表中的
// 模式重复（宽高与档位相同时替换它，仍是 15 行），但表外的受支持信号要另插一行，因此
// 上限是第 1 档的 15 加表外一行 = 16。
#define HRX_MODE_MAX 16u

// 一个模式：一张分辨率与一个场频档。帧间隔以 100 ns 为单位（REFERENCE_TIME 同单位）。
// MinFrameInterval 与 MaxFrameInterval 覆盖该档的两个场频（60 与 59.94、30 与 29.97、
// 24 与 23.976；50 与 25 只有一个标称值），容差见 HrxModeTableBuild 的注释。
typedef struct {
    uint32_t Width;            // 宽（偶数）
    uint32_t Height;           // 高（偶数，逐行）
    uint64_t AvgTimePerFrame;  // 标称帧间隔（100 ns）；当前信号的模式是实测帧率
    uint64_t MinFrameInterval; // 应用可请求的最小帧间隔（最高帧率）
    uint64_t MaxFrameInterval; // 应用可请求的最大帧间隔（最低帧率）
} HRX_MODE;

// 模式表：数据范围的行数（每行再乘三种子类型）。Count 是填好的模式数。
typedef struct {
    uint32_t Count;
    HRX_MODE Mode[HRX_MODE_MAX];
} HRX_MODE_TABLE;

// 交集的输出（HrxModeIntersect 填，hrx_filter.c 据它写返回的 KS_DATAFORMAT_VIDEOINFOHEADER）。
typedef struct {
    uint32_t Subtype;         // HRX_MODE_FMT_*
    uint32_t Width;           // 调用方给出的宽（与模式相同）
    uint32_t Height;          // 调用方给出的高
    uint64_t AvgTimePerFrame; // 帧间隔：调用方给的值；调用方为 0（不限帧率）时是模式的标称值
    uint32_t SizeImage;       // biSizeImage（紧密排列）
} HRX_MODE_MATCH;

// HrxModeTableBuild 的返回值。
#define HRX_MODE_TABLE_OK    0u  // 表已生成
#define HRX_MODE_TABLE_SPACE 1u  // Max 放不下生成的模式数（调用方给的容量不足）

// 一个场频档的两种场频（分数表示；50 与 25 没有配对的低场频，低场频与高场频相同）。
// 60 Hz 档的低场频 60000/1001 即 59.94 Hz，其余同理（CTA-861 的像素时钟与总长决定，
// [HRX-CAP-AVS] 的"数据范围"）。
typedef struct {
    uint32_t NumHi; // 高场频的分子（标称值，AvgTimePerFrame 按它取整）
    uint32_t DenHi; // 高场频的分母
    uint32_t NumLo; // 低场频的分子（MinFrameInterval 按高场频、MaxFrameInterval 按低场频）
    uint32_t DenLo; // 低场频的分母
} HRX_MODE_RATE;

static const HRX_MODE_RATE HrxModeRate60 = { 60u, 1u, 60000u, 1001u };
static const HRX_MODE_RATE HrxModeRate50 = { 50u, 1u, 50u, 1u };
static const HRX_MODE_RATE HrxModeRate30 = { 30u, 1u, 30000u, 1001u };
static const HRX_MODE_RATE HrxModeRate25 = { 25u, 1u, 25u, 1u };
static const HRX_MODE_RATE HrxModeRate24 = { 24u, 1u, 24000u, 1001u };

// EDID 声明的模式（[HRX-CAP-AVS] 的"数据范围"：1920×1080 的 60、50、30、25、24 Hz，
// 1280×720 的 60、50 Hz，3840×2160 的 60、50、30、25、24 Hz——其中 60 与 50 仅第 1 档声明，
// 720×480 60 Hz，720×576 50 Hz，640×480 60 Hz）。第 0 档 13 个，第 1 档 15 个。
// ProfileOnly 取 0 的行两档都声明，取 1 的行只有第 1 档声明。
typedef struct {
    uint32_t Width;
    uint32_t Height;
    const HRX_MODE_RATE *Rate;
    uint32_t ProfileOnly;   // 0 = 两档都有，1 = 仅第 1 档
} HRX_MODE_SPEC;

static const HRX_MODE_SPEC HrxEdidModes[] = {
    { 1920u, 1080u, &HrxModeRate60, 0u },
    { 1920u, 1080u, &HrxModeRate50, 0u },
    { 1920u, 1080u, &HrxModeRate30, 0u },
    { 1920u, 1080u, &HrxModeRate25, 0u },
    { 1920u, 1080u, &HrxModeRate24, 0u },
    { 1280u, 720u,  &HrxModeRate60, 0u },
    { 1280u, 720u,  &HrxModeRate50, 0u },
    { 3840u, 2160u, &HrxModeRate60, 1u },
    { 3840u, 2160u, &HrxModeRate50, 1u },
    { 3840u, 2160u, &HrxModeRate30, 0u },
    { 3840u, 2160u, &HrxModeRate25, 0u },
    { 3840u, 2160u, &HrxModeRate24, 0u },
    { 720u,  480u,  &HrxModeRate60, 0u },
    { 720u,  576u,  &HrxModeRate50, 0u },
    { 640u,  480u,  &HrxModeRate60, 0u },
};

// 场频为 Num/Den Hz 时的标称帧间隔 = round(10⁷ × Den / Num)（100 ns 单位；四舍五入：
// 60 Hz 的 166 666.67 取 166 667）。
static __inline uint64_t HrxModeIntervalRound(uint64_t Num, uint64_t Den)
{
    return (Num != 0ull) ? ((10000000ull * Den * 2ull + Num) / (Num * 2ull)) : 0ull;
}

// 模式的最小帧间隔 = floor(高场频间隔 × 0.995)，最大 = ceil(低场频间隔 × 1.005)
// （[HRX-CAP-AVS] 的"数据范围"：CTA-861 允许像素时钟有偏差，实测 1080p60 的帧间隔
// 166 662 低于标称下限 166 666；容差不使相邻两档重叠——60 档上限 167 668 < 50 档下限
// 199 000）。
static __inline uint64_t HrxModeIntervalMin(const HRX_MODE_RATE *Rate)
{
    return (10000000ull * Rate->DenHi * 995ull) / ((uint64_t)Rate->NumHi * 1000ull);
}

static __inline uint64_t HrxModeIntervalMax(const HRX_MODE_RATE *Rate)
{
    uint64_t a = 10000000ull * Rate->DenLo * 1005ull;
    uint64_t b = (uint64_t)Rate->NumLo * 1000ull;

    return (a + b - 1ull) / b;
}

// 一个输出子类型的一帧的字节数（紧密排列）：NV12 为宽 × 高 × 1.5，YUY2 为 × 2，
// RGB32 为 × 4。宽高都是偶数时乘积不越 uint32（最大 3840×2160 的 RGB32 是 33 177 600）。
static __inline uint32_t HrxModeImageBytes(uint32_t Subtype, uint32_t Width, uint32_t Height)
{
    uint64_t bytes = (uint64_t)Width * (uint64_t)Height;

    switch (Subtype) {
    case HRX_MODE_FMT_NV12:  bytes *= 3ull; bytes /= 2ull; break;
    case HRX_MODE_FMT_YUY2:  bytes *= 2ull; break;
    case HRX_MODE_FMT_RGB32: bytes *= 4ull; break;
    default:                 bytes = 0ull; break;
    }
    return (uint32_t)bytes;
}

// 交集的判定与结果（纯函数）：调用方要的子类型、宽、高与帧间隔对描述的一个模式是否可接受
// （[HRX-CAP-AVS] 的"交集处理"：子类型为三者之一，宽高与模式相同，帧间隔在模式的
// 范围内）。接受时 *Out 填返回给调用方的格式：宽高原样、帧间隔与 biSizeImage——
// 调用方的帧间隔为 0 表示"不限帧率"，取模式的标称值；biSizeImage 按紧密排列。
// 返回 1 接受，0 拒绝。
static __inline int HrxModeIntersect(const HRX_MODE *Mode, uint32_t Subtype,
                                     uint32_t Width, uint32_t Height, uint64_t FrameInterval,
                                     HRX_MODE_MATCH *Out)
{
    if (Mode == NULL || Out == NULL) {
        return 0;
    }
    if (Subtype > HRX_MODE_FMT_RGB32) {
        return 0;
    }
    if (Width == 0u || Height == 0u || Width != Mode->Width || Height != Mode->Height) {
        return 0;
    }
    // 帧间隔为 0 是"应用不限帧率"，按模式的标称值返回；其余必须在容差范围内。
    if (FrameInterval != 0ull &&
        (FrameInterval < Mode->MinFrameInterval || FrameInterval > Mode->MaxFrameInterval)) {
        return 0;
    }
    Out->Subtype = Subtype;
    Out->Width = Width;
    Out->Height = Height;
    Out->AvgTimePerFrame = (FrameInterval != 0ull) ? FrameInterval : Mode->AvgTimePerFrame;
    Out->SizeImage = HrxModeImageBytes(Subtype, Width, Height);
    return 1;
}

// 生成模式表（过滤器实例创建时调用，hrx_filter.c；单测逐项核对期望）：
// 当前信号（已锁定且受支持，HrxSignalUnsupported 为 0）排第一，AvgTimePerFrame 用实测帧率
// round(10⁷ × FrameDen / FrameNum)；其后是 EDID 档位 EdidProfile 声明的模式（HrxEdidModes）。
// 当前信号已在表中（宽高相同且实测间隔落在该模式的容差范围内）时不重复：实测间隔落在哪一
// 档的 [Min, Max] 里，那一档的模式就由当前信号替换（保留该档的帧间隔范围）。信号受支持但
// 不在 EDID 模式表里时，它单独排第一，帧间隔范围按它自己的实测值加同样的 ±0.5% 容差。
// Max 是调用方能放下的模式数（驱动传 HRX_MODE_MAX）；放不下返回 HRX_MODE_TABLE_SPACE，
// *Out 不填。返回 HRX_MODE_TABLE_OK 时 Out->Count 是模式数。
static __inline uint32_t HrxModeTableBuild(const HRX_SIGNAL *Sig, uint32_t EdidProfile,
                                           HRX_MODE_TABLE *Out, uint32_t Max)
{
    HRX_MODE modes[HRX_MODE_MAX];
    uint32_t count = 0u;
    uint32_t i;

    if (Out == NULL || Max > HRX_MODE_MAX) {
        return HRX_MODE_TABLE_SPACE;
    }
    for (i = 0u; i < (uint32_t)(sizeof(HrxEdidModes) / sizeof(HrxEdidModes[0])); i++) {
        const HRX_MODE_SPEC *spec = &HrxEdidModes[i];

        if (spec->ProfileOnly != 0u && EdidProfile != 1u) {
            continue;
        }
        if (count >= HRX_MODE_MAX) {
            return HRX_MODE_TABLE_SPACE;
        }
        modes[count].Width = spec->Width;
        modes[count].Height = spec->Height;
        modes[count].AvgTimePerFrame = HrxModeIntervalRound(spec->Rate->NumHi, spec->Rate->DenHi);
        modes[count].MinFrameInterval = HrxModeIntervalMin(spec->Rate);
        modes[count].MaxFrameInterval = HrxModeIntervalMax(spec->Rate);
        count++;
    }

    // 当前信号（已锁定且受支持）排第一：实测帧率换算成帧间隔，找它所属的档（宽高相同且
    // 实测间隔落在该档的容差范围内），落在哪一档就替换哪一档、保留该档的范围；不在表里时
    // 按实测值加 ±0.5% 自成一档。实测间隔与范围都是分数比较：10⁷×Den/Num ∈ [Min, Max]
    // 等价于 Min×Num ≤ 10⁷×Den ≤ Max×Num。
    // 隔行时 FrameNum/FrameDen 是场率，一帧含两场：应用交的是帧（交帧率 = 场率 ÷ 2），帧间隔
    // 也要按交帧率算（1080i50 的场率 50 Hz 对应交帧间隔 40000 µs，不是 20000）。span 是场间隔
    // 到交帧间隔的倍数；逐行为 1，隔行为 2。
    if (Sig != NULL && Sig->Locked != 0u && HrxSignalUnsupported(Sig) == HRX_UNSUPPORTED_NONE &&
        Sig->FrameNum != 0ull) {
        uint64_t span = (Sig->Interlaced != 0u) ? 2ull : 1ull;
        uint64_t a = 10000000ull * Sig->FrameDen * span;
        uint64_t num = Sig->FrameNum;
        HRX_MODE sigMode;
        uint32_t hit = HRX_MODE_MAX;

        sigMode.Width = Sig->Width;
        sigMode.Height = Sig->Height;
        sigMode.AvgTimePerFrame = HrxModeIntervalRound(Sig->FrameNum, Sig->FrameDen * span);
        sigMode.MinFrameInterval = (a * 995ull) / (num * 1000ull);
        {
            uint64_t b = num * 1000ull;
            sigMode.MaxFrameInterval = (a * 1005ull + b - 1ull) / b;
        }
        for (i = 0u; i < count; i++) {
            if (modes[i].Width == Sig->Width && modes[i].Height == Sig->Height &&
                a >= modes[i].MinFrameInterval * num && a <= modes[i].MaxFrameInterval * num) {
                sigMode.MinFrameInterval = modes[i].MinFrameInterval;
                sigMode.MaxFrameInterval = modes[i].MaxFrameInterval;
                hit = i;
                break;
            }
        }
        // 命中时删掉被替换的那一档（其余整体前移一格），然后一律插到第一。
        // 表里放不下时返回 SPACE（只有信号不在表里、要新插一行时才会超）。
        if (hit != HRX_MODE_MAX) {
            uint32_t j;

            for (j = hit; j + 1u < count; j++) {
                modes[j] = modes[j + 1u];
            }
            count--;
        }
        if (count >= Max) {
            return HRX_MODE_TABLE_SPACE;
        }
        for (i = count; i > 0u; i--) {
            modes[i] = modes[i - 1u];
        }
        count++;
        modes[0] = sigMode;
    }

    if (count > Max) {
        return HRX_MODE_TABLE_SPACE;
    }
    Out->Count = count;
    for (i = 0u; i < count; i++) {
        Out->Mode[i] = modes[i];
    }
    return HRX_MODE_TABLE_OK;
}

// =====================================================================================================================
// 引脚处理函数的判定（HRX-CAP-AVS-PIN：[HRX-CAP-AVS] 的"引脚与帧交付"一节）
// =====================================================================================================================

// "锁定已满 1 秒"的时长（100 ns 单位，KeQueryInterruptTime 的单位）：无信号帧与输入画面之间
// 切换时，信号须连续锁定 1 秒以上才从黑色切到输入画面（[HRX-CAP-FDMA] 的"无信号帧"）。
#define HRX_PIN_LOCK_STABLE_100NS 10000000ull

// 调用方持 RingLock。整数凭据避免关闭引脚后在设备中残留指针；0 只表示没有占用。
static __inline uint32_t HrxPinOwnsDma(uint64_t Owner, uint64_t Token)
{
    return (Owner != 0ull && Owner == Token) ? 1u : 0u;
}

static __inline uint32_t HrxPinDmaClaim(uint64_t *Owner, uint64_t *Serial, uint64_t *Token)
{
    if (*Owner != 0ull) {
        return HrxPinOwnsDma(*Owner, *Token);
    }
    (*Serial)++;
    if (*Serial == 0ull) {
        (*Serial)++;
    }
    *Owner = *Serial;
    *Token = *Owner;
    return 1u;
}

// 设备资源释放期间即使旧 STOP 已清 owner，也不能让新引脚提前取得下一轮凭据。
static __inline uint32_t HrxPinDmaClaimGated(uint64_t *Owner, uint64_t *Serial, uint64_t *Token,
                                             uint32_t ResourceRelease)
{
    return (ResourceRelease == 0u) ? HrxPinDmaClaim(Owner, Serial, Token) : 0u;
}

static __inline uint32_t HrxPinDmaRegistrationValid(uint64_t Owner, uint64_t Token,
                                                    uint32_t ResourceRelease)
{
    return (ResourceRelease == 0u && HrxPinOwnsDma(Owner, Token)) ? 1u : 0u;
}

static __inline void HrxPinDmaRelease(uint64_t *Owner, uint64_t Token, uint32_t StopDone)
{
    if (StopDone != 0u && HrxPinOwnsDma(*Owner, Token)) {
        *Owner = 0ull;
    }
}

// 取帧与布局快照在同一 RingLock 内核对，不能按旧计划读取新信号的较小缓冲。
static __inline uint32_t HrxPinLayoutMatches(const HRX_FRAME_LAYOUT *Plan,
                                            const HRX_FRAME_LAYOUT *Dma, uint32_t BufferBytes)
{
    return (Plan->Width == Dma->Width && Plan->Height == Dma->Height &&
            Plan->ColorFormat == Dma->ColorFormat && Plan->YStride == Dma->YStride &&
            Plan->UvOffset == Dma->UvOffset && Plan->UvStride == Dma->UvStride &&
            Plan->UvRows == Dma->UvRows && Plan->BufferBytes == Dma->BufferBytes &&
            Plan->BufferBytes <= BufferBytes) ? 1u : 0u;
}

// 相邻交出样本的最小时间步长（100 ns）：取协商帧间隔的一半（例如 1080p60 的 166,666 或 166,667
// 均为 83,333）。当相邻样本间隔过小或倒退时，从 10000k tbn 重标度到 60 tbn 会落入同一整数刻度
// 产生重复 DTS。因此，间隔小于该步长或倒退的样本直接丢弃并计入丢帧。
static __inline uint64_t HrxPinTimestampMinStep(uint64_t AvgTimePerFrame)
{
    uint64_t interval = (AvgTimePerFrame != 0ull) ? AvgTimePerFrame
                                                  : (HRX_PIN_LOCK_STABLE_100NS / 60ull);
    uint64_t half = interval / 2ull;

    return (half != 0ull) ? half : 1ull;
}

// 引脚单次 RUN 的流时间状态：真实帧与无信号黑帧共用同一精确中断时间源和同一流时间锚点。
typedef struct {
    int64_t  StreamAnchor;      // 建立锚点时的参考时钟流时间（100 ns）
    uint64_t InterruptAnchor;   // 建立锚点时的精确中断时间（100 ns）
    int64_t  LastPresentation;  // 最近一次实际交出样本的流时间（100 ns）
    uint32_t AnchorValid;       // 1 = 本次 RUN 已建立锚点
    uint32_t HasLast;           // 1 = 本次 RUN 已交出至少一帧
} HRX_PIN_TS_STATE;

static __inline void HrxPinTimestampReset(HRX_PIN_TS_STATE *State)
{
    State->StreamAnchor = 0;
    State->InterruptAnchor = 0ull;
    State->LastPresentation = 0;
    State->AnchorValid = 0u;
    State->HasLast = 0u;
}

// 建立本次 RUN 的流时间锚点：记录参考时钟流时间与精确中断时间的当前同步时刻对。
// 首帧完成早于流时间 0（帧龄 InterruptNow - FrameTime 大于 StreamNow）时，HrxPinTimestampNext
// 把首帧钳为 0，并把流时间锚点向后平移同样的量：第 2 帧起与首帧相差真实的采集间隔，不会因首帧
// 被钳而与之相差不到半帧、被守护丢弃。平移量不超过首帧帧龄减去 StreamNow（进入 RUN 时已丢弃
// 预热完成块，首帧帧龄约为一个帧间隔以内），即此后的样本最多超前参考时钟这么多。
static __inline void HrxPinTimestampAnchor(HRX_PIN_TS_STATE *State, int64_t StreamNow,
                                           uint64_t InterruptNow)
{
    State->StreamAnchor = StreamNow;
    State->InterruptAnchor = InterruptNow;
    State->AnchorValid = 1u;
}

// 计算并校验下一交出样本的 PresentationTime。
// 返回 1 表示通过单调与最小半帧间隔检查并更新 LastPresentation；
// 返回 0 表示样本时间倒退或与上一交出样本相差不足半个帧间隔，调用方丢弃该样本并计入时间戳守护计数。
static __inline uint32_t HrxPinTimestampNext(HRX_PIN_TS_STATE *State, uint64_t FrameTime,
                                             uint64_t AvgTimePerFrame, int64_t *OutPresentation)
{
    int64_t pts = (FrameTime >= State->InterruptAnchor)
                  ? State->StreamAnchor + (int64_t)(FrameTime - State->InterruptAnchor)
                  : State->StreamAnchor - (int64_t)(State->InterruptAnchor - FrameTime);
    int64_t minStep;

    if (State->HasLast == 0u) {
        if (pts < 0) {
            State->StreamAnchor -= pts;   // 锚点随首帧一起平移，后续样本保持真实间隔
            pts = 0;
        }
        State->LastPresentation = pts;
        State->HasLast = 1u;
        *OutPresentation = pts;
        return 1u;
    }
    minStep = (int64_t)HrxPinTimestampMinStep(AvgTimePerFrame);
    if (pts <= State->LastPresentation || (pts - State->LastPresentation) < minStep) {
        return 0u;
    }
    State->LastPresentation = pts;
    *OutPresentation = pts;
    return 1u;
}

// 调用方持 RingLock；用于累计格式转换耗时或缓存维护耗时（单位微秒）。
static __inline void HrxPinConvertAccount(uint64_t *TotalUs, uint32_t *Count,
                                          uint32_t *MaxUs, uint32_t ElapsedUs)
{
    *TotalUs += ElapsedUs;
    (*Count)++;
    if (ElapsedUs > *MaxUs) {
        *MaxUs = ElapsedUs;
    }
}

// 真实交付画面（HRX_PIN_ACT_FRAME）的分段耗时与五档直方图（单位微秒）：
// [0, 8000)、[8000, 12000)、[12000, 16000)、[16000, 24000)、>= 24000。
// ACQUIRE 开流时清零，STOP 时持 RingLock 读取快照输出汇总并保留至下次 ACQUIRE 供 hrxdiag 查询。
#define HRX_STAGE_HIST_BINS   5u
#define HRX_STAGE_BIN_8MS_US  8000u
#define HRX_STAGE_BIN_12MS_US 12000u
#define HRX_STAGE_BIN_16MS_US 16000u
#define HRX_STAGE_BIN_24MS_US 24000u

typedef struct {
    uint64_t TotalUs;
    uint32_t Count;
    uint32_t MaxUs;
    uint32_t Bins[HRX_STAGE_HIST_BINS];
} HRX_STAGE_TIMING;

static __inline uint32_t HrxElapsedUs32(uint64_t Start100ns, uint64_t End100ns)
{
    uint64_t us;

    if (End100ns <= Start100ns) {
        return 0u;
    }
    us = (End100ns - Start100ns) / 10ull;
    return (us > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)us;
}

static __inline uint32_t HrxPinStageBinIndex(uint32_t ElapsedUs)
{
    if (ElapsedUs < HRX_STAGE_BIN_8MS_US) {
        return 0u;
    }
    if (ElapsedUs < HRX_STAGE_BIN_12MS_US) {
        return 1u;
    }
    if (ElapsedUs < HRX_STAGE_BIN_16MS_US) {
        return 2u;
    }
    if (ElapsedUs < HRX_STAGE_BIN_24MS_US) {
        return 3u;
    }
    return 4u;
}

static __inline void HrxPinStageTimingReset(HRX_STAGE_TIMING *Timing)
{
    uint32_t i;

    Timing->TotalUs = 0ull;
    Timing->Count = 0u;
    Timing->MaxUs = 0u;
    for (i = 0u; i < HRX_STAGE_HIST_BINS; i++) {
        Timing->Bins[i] = 0u;
    }
}

static __inline void HrxPinStageTimingRecord(HRX_STAGE_TIMING *Timing, uint32_t ElapsedUs)
{
    Timing->TotalUs += ElapsedUs;
    Timing->Count++;
    if (ElapsedUs > Timing->MaxUs) {
        Timing->MaxUs = ElapsedUs;
    }
    Timing->Bins[HrxPinStageBinIndex(ElapsedUs)]++;
}

static __inline uint32_t HrxPinStageTimingAvgUs(const HRX_STAGE_TIMING *Timing)
{
    return (Timing->Count != 0u) ? (uint32_t)(Timing->TotalUs / Timing->Count) : 0u;
}

// 专用处理线程的处理器选择（[HRX-CAP-AVS] 的"处理线程与处理器"）：
// 格式转换是单线程 NEON 计算，耗时取决于线程落在哪一类核上。处理器组 0 内各逻辑处理器的能效
// 等级（PROCESSOR_RELATIONSHIP.EfficiencyClass，数值越大性能越高）由调用方按
// KeQueryLogicalProcessorRelationship(RelationProcessorCore) 的结果填入 Classes[0..63]，
// PresentMask 标出有读数的处理器。本函数选出等级最高的那一组作为线程的亲和性：
// - 有读数的处理器之间等级不全相同时，FastMask 为最高等级的处理器位图，FastClass 为该等级；
// - 没有读数，或所有处理器等级相同（没有大小核之分）时，FastMask 为 0，表示不限制亲和性。
#define HRX_CPU_TABLE_MAX 64u

typedef struct {
    uint64_t FastMask;   // 线程亲和性位图；0 = 不限制
    uint32_t FastClass;  // FastMask 中处理器的能效等级；FastMask 为 0 时为有读数处理器中的最高等级
    uint32_t MinClass;   // 有读数处理器中的最低等级（日志用）
    uint32_t Present;    // 有读数的处理器个数
} HRX_CPU_PICK;

static __inline void HrxCpuPickFastest(const uint8_t *Classes, uint64_t PresentMask, HRX_CPU_PICK *Out)
{
    uint32_t i;
    uint32_t maxClass = 0u;
    uint32_t minClass = 0xFFu;

    Out->FastMask = 0ull;
    Out->FastClass = 0u;
    Out->MinClass = 0u;
    Out->Present = 0u;
    for (i = 0u; i < HRX_CPU_TABLE_MAX; i++) {
        if ((PresentMask & (1ull << i)) == 0ull) {
            continue;
        }
        Out->Present++;
        if (Classes[i] > maxClass) {
            maxClass = Classes[i];
        }
        if (Classes[i] < minClass) {
            minClass = Classes[i];
        }
    }
    if (Out->Present == 0u) {
        return;
    }
    Out->FastClass = maxClass;
    Out->MinClass = minClass;
    if (maxClass == minClass) {
        return;
    }
    for (i = 0u; i < HRX_CPU_TABLE_MAX; i++) {
        if ((PresentMask & (1ull << i)) != 0ull && Classes[i] == maxClass) {
            Out->FastMask |= 1ull << i;
        }
    }
}

// 日志用的能效等级表：处理器 i（0..15）的等级占第 4i..4i+3 位，等级大于 14 时记 14，
// 没有读数的处理器记 0xF。例如处理器 0～3 为等级 0、4～7 为等级 1 的 8 核记为 0xFFFFFFFF11110000。
static __inline uint64_t HrxCpuClassMap(const uint8_t *Classes, uint64_t PresentMask)
{
    uint64_t map = 0ull;
    uint32_t i;

    for (i = 0u; i < 16u; i++) {
        uint64_t nibble = 0xFull;

        if ((PresentMask & (1ull << i)) != 0ull) {
            nibble = (Classes[i] > 14u) ? 14ull : (uint64_t)Classes[i];
        }
        map |= nibble << (4u * i);
    }
    return map;
}

// 每帧转换所在处理器的计数（持 RingLock 累计，ACQUIRE 清零，STOP 写进汇总行）：
// Fast = 转换结束时所在处理器的能效等级是最高等级；Slow = 低于最高等级，或不在处理器组 0 的
// 能效表内；Migrated = 转换开始与结束时的处理器编号不同（转换中途被换到另一个处理器）。
// 判定按处理器自身的等级，不按亲和性：没有限制亲和性时也能看出转换落在哪一类核上。
typedef struct {
    uint32_t Fast;
    uint32_t Slow;
    uint32_t Migrated;
} HRX_CONV_CPU_COUNT;

static __inline void HrxConvCpuCountReset(HRX_CONV_CPU_COUNT *Count)
{
    Count->Fast = 0u;
    Count->Slow = 0u;
    Count->Migrated = 0u;
}

// StartCpu、EndCpu 为处理器组 0 内的编号；不在组 0 时调用方传 HRX_CPU_TABLE_MAX 或更大的值。
static __inline void HrxConvCpuCountRecord(HRX_CONV_CPU_COUNT *Count, const uint8_t *Classes,
                                           uint64_t PresentMask, uint32_t FastClass,
                                           uint32_t StartCpu, uint32_t EndCpu)
{
    if (StartCpu != EndCpu) {
        Count->Migrated++;
    }
    if (EndCpu < HRX_CPU_TABLE_MAX && (PresentMask & (1ull << EndCpu)) != 0ull &&
        Classes[EndCpu] >= FastClass) {
        Count->Fast++;
    } else {
        Count->Slow++;
    }
}

// 格式转换的分带数（[HRX-CAP-FDMA] 的"性能"一节）：一帧按输出行切成若干条带，处理线程做
// 第 0 条带，其余条带交给常驻的工作线程。开关 Parameters\ConvBands 取 1～4，缺省 2；实际条带数
// 不超过能效等级最高一组核的个数——条带多于大核时，多出的条带只能落在小核上或排队，关键路径
// 反而变长。
#define HRX_CONV_BANDS_MAX     4u
#define HRX_CONV_BANDS_DEFAULT 2u

// 能效等级最高一组核的个数：FastMask 非 0（有大小核之分）时数它的位；所有处理器等级相同时
// 全部处理器同属最高一组，取有读数的处理器个数；没有读数时为 0。
static __inline uint32_t HrxCpuFastCount(const HRX_CPU_PICK *Pick)
{
    uint64_t mask = Pick->FastMask;
    uint32_t n = 0u;

    if (mask == 0ull) {
        return Pick->Present;
    }
    while (mask != 0ull) {
        mask &= mask - 1ull;
        n++;
    }
    return n;
}

// 实际条带数：Switch 是注册表读到的开关值，FastCores 是能效等级最高一组核的个数。
// 开关不在 1～HRX_CONV_BANDS_MAX 时按 HRX_CONV_BANDS_DEFAULT 计，并置 *Invalid 为 1（调用方写
// 一行原因，写出读到的值与改用的值）；否则 *Invalid 为 0。结果 = min(开关有效值, FastCores)，
// FastCores 为 0（读不到处理器等级）时按 1，结果至少为 1。
static __inline uint32_t HrxConvBandCount(uint32_t Switch, uint32_t FastCores, uint32_t *Invalid)
{
    uint32_t bands = Switch;
    uint32_t cores = (FastCores == 0u) ? 1u : FastCores;

    *Invalid = 0u;
    if (bands < 1u || bands > HRX_CONV_BANDS_MAX) {
        bands = HRX_CONV_BANDS_DEFAULT;
        *Invalid = 1u;
    }
    if (bands > cores) {
        bands = cores;
    }
    return bands;
}

// 格式转换工作线程池的派发判定（处理函数第 3 步）。WorkerCount 是可用工作线程数；GotBusy 为 1
// 表示本次以比较交换取得了派发权（ConvPoolBusy 由 0 变 1）；Ready 是 ConvPoolReady；Bands 是建池
// 时定下的条带数。返回本帧的条带数，1 表示整帧由处理线程单独转换。返回 1 而 GotBusy 为 1 时，
// 调用方立即放开派发权；返回大于 1 时，调用方等全部条带做完、读完各工作线程记录的处理器编号之后
// 才放开（放开之后下一次派发会重写这些记录）。条带数不超过 WorkerCount + 1：第 i 条带交给槽位 i - 1。
static __inline uint32_t HrxConvDispatchBands(uint32_t WorkerCount, uint32_t GotBusy, uint32_t Ready,
                                              uint32_t Bands)
{
    if (WorkerCount == 0u || GotBusy == 0u || Ready == 0u || Bands <= 1u) {
        return 1u;
    }
    return (Bands > WorkerCount + 1u) ? (WorkerCount + 1u) : Bands;
}

// 工作线程池停止请求的起算时刻（毫秒）。WasReady 为 1 表示本次停止清掉了 ConvPoolReady（第一次
// 停止），SinceMs 为 0 表示还没有记过时刻：这两种情况取 NowMs；否则沿用之前记下的时刻。等派发权
// 回收的时限从这一时刻起算。
static __inline uint32_t HrxConvStopRequestSince(uint32_t WasReady, uint32_t SinceMs, uint32_t NowMs)
{
    return (WasReady != 0u || SinceMs == 0u) ? NowMs : SinceMs;
}

#define HRX_CONV_STOP_KEEP 0u   // 派发权未回收：不置退出事件，线程与设备上下文保留
#define HRX_CONV_STOP_EXIT 1u   // 派发权已回收：退出事件已置或由调用方立即置，等线程退出

// 等派发权回收之后的判定。DrainPoll 是等派发权的 HrxPollStep 结果；ExitSet 为 1 表示退出事件已经
// 置过（之前的停止或建池失败的分支置的，SinceMs 即置位时刻）；SinceMs 是 ConvPoolExitTime 的现值。
// - DrainPoll 不是 HRX_POLL_DONE：返回 HRX_CONV_STOP_KEEP，*SetExit 为 0，*ExitSinceMs 为 SinceMs。
//   此时置退出事件，工作线程可能在工作项到达之前退出，处理线程就会一直等它的"做完"。
// - 退出事件未置：返回 HRX_CONV_STOP_EXIT，*SetExit 为 1，*ExitSinceMs 为 NowMs。等线程退出的时限
//   从退出事件置位起算；沿用停止请求的时刻会使上一次停止已经用掉的时限算在本次头上，线程来不及
//   退出就被判超时。
// - 退出事件已置：返回 HRX_CONV_STOP_EXIT，*SetExit 为 0，*ExitSinceMs 为 SinceMs（置位时刻）。
static __inline uint32_t HrxConvStopAfterDrain(uint32_t DrainPoll, uint32_t ExitSet, uint32_t SinceMs,
                                               uint32_t NowMs, uint32_t *SetExit, uint32_t *ExitSinceMs)
{
    *SetExit = 0u;
    *ExitSinceMs = SinceMs;
    if (DrainPoll != HRX_POLL_DONE) {
        return HRX_CONV_STOP_KEEP;
    }
    if (ExitSet == 0u) {
        *SetExit = 1u;
        *ExitSinceMs = NowMs;
    }
    return HRX_CONV_STOP_EXIT;
}

// 专用高优先级唤醒线程（PinKickThread）与引脚生命周期的排空同步状态机（RingLock 保护）：
// - HrxPinSetDeviceState 运行时 AVStream 已持有引脚处理互斥体（Processing Mutex），而
//   KsPinAttemptProcessing(Pin, FALSE) 内部也会获取同一把非递归处理互斥体；因此 STOP 只在
//   RingLock 内清除登记（HrxPinKickUnregister），绝不在 SetDeviceState 内阻塞等待唤醒线程。
// - KSPIN_DISPATCH.Close（HrxPinClose）在引脚已停止、仅持有外层过滤器控制互斥体（Filter Control
//   Mutex）时调用，按 AVStream 锁序 Device -> Filter Control -> Processing 有界等待 ActiveSerial
//   排空归零后再销毁引脚对象，消除死锁与释放后悬垂访问。
typedef struct {
    uint64_t RunningSerial;  // 当前处于运行登记态的引脚单调序号；0 = 无运行引脚
    uint64_t ActiveSerial;   // 专用唤醒线程正在调用 KsPinAttemptProcessing 的引脚序号；0 = 空闲
} HRX_PIN_KICK_STATE;

static __inline uint64_t HrxPinNextSerial(uint64_t *Counter)
{
    uint64_t next = ++(*Counter);

    if (next == 0ull) {
        next = ++(*Counter);
    }
    return next;
}

static __inline void HrxPinKickStateInit(HRX_PIN_KICK_STATE *State)
{
    State->RunningSerial = 0ull;
    State->ActiveSerial = 0ull;
}

static __inline void HrxPinKickRegister(HRX_PIN_KICK_STATE *State, uint64_t Serial)
{
    State->RunningSerial = Serial;
}

// Serial 为 0 表示设备级强制清除（如适配器释放），非 0 仅在当前登记仍是该引脚时清除。
static __inline void HrxPinKickUnregister(HRX_PIN_KICK_STATE *State, uint64_t Serial)
{
    if (Serial == 0ull || State->RunningSerial == Serial) {
        State->RunningSerial = 0ull;
    }
}

// 唤醒线程在 RingLock 内取当前运行引脚的一次同步调用占用；成功返回 1 并写出引脚序号。
static __inline uint32_t HrxPinKickAcquire(HRX_PIN_KICK_STATE *State, uint64_t *OutSerial)
{
    if (State->RunningSerial == 0ull || State->ActiveSerial != 0ull) {
        *OutSerial = 0ull;
        return 0u;
    }
    State->ActiveSerial = State->RunningSerial;
    *OutSerial = State->ActiveSerial;
    return 1u;
}

// 唤醒线程完成 KsPinAttemptProcessing(Pin, FALSE) 后在 RingLock 内归还占用。
static __inline uint32_t HrxPinKickRelease(HRX_PIN_KICK_STATE *State, uint64_t Serial)
{
    if (Serial != 0ull && State->ActiveSerial == Serial) {
        State->ActiveSerial = 0ull;
        return 1u;
    }
    return 0u;
}

// 引脚 Close 在 RingLock 内判定唤醒线程是否仍在对该引脚执行 KsPinAttemptProcessing。
static __inline uint32_t HrxPinKickIsActiveFor(const HRX_PIN_KICK_STATE *State, uint64_t Serial)
{
    return (Serial != 0ull && State->ActiveSerial == Serial) ? 1u : 0u;
}

// 计算信号自状态机进入锁定态以来已连续锁定的时长（100 ns）。
// 起点取信号状态机发布锁定时记录的单调时刻，不在引脚 ACQUIRE 时重置；未锁定或时刻无效时返回 0。
static __inline uint64_t HrxPinLockHeld100ns(const HRX_SIGNAL *Sig, uint64_t SignalLockedSince,
                                             uint64_t Now100ns)
{
    if (Sig == NULL || Sig->Locked == 0u || SignalLockedSince == 0ull || Now100ns <= SignalLockedSince) {
        return 0ull;
    }
    return Now100ns - SignalLockedSince;
}

// 输入画面此刻能否交出：信号已锁定、受支持（HrxSignalUnsupported 为 NONE），且从信号锁定时刻
// 起已持续 HRX_PIN_LOCK_STABLE_100NS。不满足时处理函数输出无信号帧（黑帧）。
static __inline uint32_t HrxPinInputReady(const HRX_SIGNAL *Sig, uint64_t LockHeld100ns)
{
    return (Sig != NULL && Sig->Locked != 0u &&
            HrxSignalUnsupported(Sig) == HRX_UNSUPPORTED_NONE &&
            LockHeld100ns >= HRX_PIN_LOCK_STABLE_100NS) ? 1u : 0u;
}

// 引脚单次采集流（ACQUIRE 到 STOP）的帧与丢帧细分统计。
// 锁定未满 1 秒稳定期内替换为黑帧的真实帧记入 StabilizeBlack，不计入 DropCount。
// 任一丢帧原因发生后置 Discontinuity 为 1，下一交出样本据此置 KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY。
#define HRX_DROP_REASON_INCOMPLETE 1u
#define HRX_DROP_REASON_LAYOUT     2u
#define HRX_DROP_REASON_TS_GUARD   3u

typedef struct {
    uint64_t CompletedFrames;   // 本次采集流累计的硬件完成帧数
    uint64_t PictureNumber;     // 已交出的总帧数
    uint64_t DropCount;         // 总丢帧数（DropRing + DropIncomplete + DropLayout + DropTsGuard）
    uint64_t DropRing;          // 缓冲环内部回收或跳过旧完成帧的丢帧数
    uint64_t LastEpoch;         // 最近一次同步时看到的 DMA 打开轮次号
    uint64_t LastRingCompleted; // 该轮次内已同步的硬件完成帧数
    uint64_t LastRingDrop;      // 该轮次内已同步的环内部丢帧数
    uint64_t DropIncomplete;    // FIFO 上溢或下溢标记不完整的丢帧数
    uint64_t DropLayout;        // 转换计划与 DMA 缓冲布局不符的丢帧数
    uint64_t DropTsGuard;       // 时间戳倒退或间隔不足半帧被守护丢弃的样本数
    uint64_t StabilizeBlack;    // 信号未满 1 秒稳定期内替换为黑帧的完成帧数（不计入 DropCount）
    uint64_t StallRestart;      // 同一代号内 DMA 开着却长时间不出帧、由处理函数停掉并重新"开始"的次数
    uint64_t ErrorRestart;      // 同一代号内 DMA 被帧 DMA 的 DPC 错误停止、由处理函数重新"开始"的次数
    uint32_t Discontinuity;     // 1 = 自上一交出样本以来发生过丢帧，下一交出样本置不连续标志
    uint32_t ResumePending;     // 1 = 信号代号变化或同一代号内恢复后重开了 DMA，下一张输入画面置不连续标志
} HRX_PIN_STREAM_STATS;

// 初始化本次采集流的统计基线，忽略开流前上一轮诊断或采集残留在缓冲环中的旧计数。
static __inline void HrxPinStreamStatsInit(HRX_PIN_STREAM_STATS *Stats, uint64_t Epoch,
                                           uint64_t RingCompleted, uint64_t RingDrop)
{
    Stats->CompletedFrames = 0ull;
    Stats->PictureNumber = 0ull;
    Stats->DropCount = 0ull;
    Stats->DropRing = 0ull;
    Stats->LastEpoch = Epoch;
    Stats->LastRingCompleted = RingCompleted;
    Stats->LastRingDrop = RingDrop;
    Stats->DropIncomplete = 0ull;
    Stats->DropLayout = 0ull;
    Stats->DropTsGuard = 0ull;
    Stats->StabilizeBlack = 0ull;
    Stats->StallRestart = 0ull;
    Stats->ErrorRestart = 0ull;
    Stats->Discontinuity = 0u;
    Stats->ResumePending = 0u;
}

// 进入 RUN 时将环计数基线对齐到当前环值，不改动已交出帧数、已累计丢帧数与不连续标志，
// 消除 ACQUIRE 到 PAUSE 预热或暂停期间环溢出导致的虚假 DropRing 与首帧不连续。
static __inline void HrxPinStreamStatsSyncBaseline(HRX_PIN_STREAM_STATS *Stats, uint64_t Epoch,
                                                   uint64_t RingCompleted, uint64_t RingDrop)
{
    Stats->LastEpoch = Epoch;
    Stats->LastRingCompleted = RingCompleted;
    Stats->LastRingDrop = RingDrop;
}

// 同步当前 DMA 轮次新增的完成帧数与缓冲环内部丢帧数；新轮次从 0 重新累计。
static __inline void HrxPinSyncRingCounters(HRX_PIN_STREAM_STATS *Stats, uint64_t Epoch,
                                            uint64_t RingCompleted, uint64_t RingDrop)
{
    uint64_t deltaCompleted = 0ull;
    uint64_t deltaDrop = 0ull;

    if (Epoch != Stats->LastEpoch) {
        Stats->LastEpoch = Epoch;
        Stats->LastRingCompleted = 0ull;
        Stats->LastRingDrop = 0ull;
    }
    if (RingCompleted > Stats->LastRingCompleted) {
        deltaCompleted = RingCompleted - Stats->LastRingCompleted;
        Stats->LastRingCompleted = RingCompleted;
        Stats->CompletedFrames += deltaCompleted;
    }
    if (RingDrop > Stats->LastRingDrop) {
        deltaDrop = RingDrop - Stats->LastRingDrop;
        Stats->LastRingDrop = RingDrop;
        Stats->DropRing += deltaDrop;
        Stats->DropCount += deltaDrop;
        Stats->Discontinuity = 1u;
    }
}

// 记录一次引脚侧丢帧（不完整帧、布局不符、时间戳守护），同时置不连续标志。
static __inline void HrxPinRecordDrop(HRX_PIN_STREAM_STATS *Stats, uint32_t Reason)
{
    switch (Reason) {
    case HRX_DROP_REASON_INCOMPLETE:
        Stats->DropIncomplete++;
        break;
    case HRX_DROP_REASON_LAYOUT:
        Stats->DropLayout++;
        break;
    case HRX_DROP_REASON_TS_GUARD:
        Stats->DropTsGuard++;
        break;
    default:
        break;
    }
    Stats->DropCount++;
    Stats->Discontinuity = 1u;
}

// 记录一次稳定期内替换为黑帧的完成帧（不计入 DropCount，也不置丢帧不连续标志）。
static __inline void HrxPinRecordStabilizeBlack(HRX_PIN_STREAM_STATS *Stats)
{
    Stats->StabilizeBlack++;
}

// 交出样本时取出并清除不连续标志（返回 1 表示本帧流头应置 KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY）。
static __inline uint32_t HrxPinConsumeDiscontinuity(HRX_PIN_STREAM_STATS *Stats)
{
    uint32_t disc = Stats->Discontinuity;

    Stats->Discontinuity = 0u;
    return disc;
}

// 交出一个样本时取出不连续标志：丢帧留下的标志由任何样本消费；信号代号变化后重开 DMA 留下的
// 标志只由输入画面（InputFrame 非 0）消费，使重新锁定后的第一张输入画面带
// KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY（数据在这一包之前不连续），其间的黑帧不消费它。
static __inline uint32_t HrxPinConsumeSampleDiscontinuity(HRX_PIN_STREAM_STATS *Stats, uint32_t InputFrame)
{
    uint32_t disc = HrxPinConsumeDiscontinuity(Stats);

    if (InputFrame != 0u && Stats->ResumePending != 0u) {
        Stats->ResumePending = 0u;
        disc = 1u;
    }
    return disc;
}

// 代号变化：引脚持有的代号与当前信号描述的代号不同。处理函数见到变化时按 HrxPinStreamRule
// 处置（[HRX-CAP-AVS] 的"处理函数"第 1 步）。
static __inline uint32_t HrxPinGenerationChanged(uint32_t HeldGeneration, uint32_t CurrentGeneration)
{
    return (HeldGeneration != CurrentGeneration) ? 1u : 0u;
}

// ---- 信号代号变化时流的规则（HRX-CAP-AVS-PIN，[HRX-CAP-AVS] 的"拔插与改分辨率"）----
// 协商的格式在流运行期间不变；引脚保持 RUN，流不结束。每一次代号变化（包括引脚错过中间的
// 代号，直接从第 N 代见到第 N+2 代）都只按"新信号描述"决定动作，与跳过了几代无关：
// - 无信号、未锁定、不受支持或帧布局不能算出：停 DMA，不重开；无信号节拍按协商帧率交黑帧；
// - 重新锁定且源一侧布局（宽、高、色彩格式、行距、UV 偏移、缓冲大小）与上一次计划相同：
//   停 DMA，按新信号重建计划（色彩系数可能变化），重开 DMA；
// - 重新锁定且源一侧布局不同（例如 1920x1080 改为 1280x720）：停 DMA，重建源一侧，输出一侧
//   仍为协商的宽高（不同时按最近邻缩放），重开 DMA。
// 后两种都在锁定满 1 秒之后才交输入画面（防闪烁规则，HrxPinInputReady），第一张输入画面置
// 不连续标志。
#define HRX_PIN_RULE_NONE     0u  // 代号未变：不动
#define HRX_PIN_RULE_BLACK    1u  // 无信号：停 DMA、不重开、交黑帧
#define HRX_PIN_RULE_SAME     2u  // 重新锁定，源一侧布局不变：停、重建计划、重开
#define HRX_PIN_RULE_RESOURCE 3u  // 重新锁定，源一侧布局改变：停、重建源一侧、重开

typedef struct {
    uint32_t Mode;          // HRX_PIN_RULE_*
    uint32_t StopDma;       // 1 = 先"停止"（DMA 未打开时"停止"直接成功）
    uint32_t BuildPlan;     // 1 = 按新信号重建转换计划的源一侧
    uint32_t StartDma;      // 1 = 计划建成后"开始"
    uint32_t MarkResume;    // 1 = 重开后的第一张输入画面置不连续标志
    uint32_t Scaled;        // 1 = 新信号的宽高与协商的宽高不同，按最近邻缩放
    uint32_t Unsupported;   // 锁定但不受支持时 HrxSignalUnsupported 的原因；否则 0
    uint32_t LayoutReason;  // 锁定且受支持但帧布局不能算出时 HrxFrameLayoutCompute 的原因；否则 0（两者用同一套
                            // 原因码，HrxSignalUnsupported 已包含布局的各项，这一格只在两者不一致时才不为 0）
} HRX_PIN_RULE;

// HeldGeneration：引脚持有的代号；HeldSource：上一次建成的计划的源一侧布局（Width 为 0 表示
// 还没有建成过）；Sig：当前信号描述；OutWidth、OutHeight：协商的宽高。
static __inline void HrxPinStreamRule(uint32_t HeldGeneration, const HRX_FRAME_LAYOUT *HeldSource,
                                      const HRX_SIGNAL *Sig, uint32_t OutWidth, uint32_t OutHeight,
                                      HRX_PIN_RULE *Out)
{
    HRX_FRAME_LAYOUT layout;

    Out->Mode = HRX_PIN_RULE_NONE;
    Out->StopDma = 0u;
    Out->BuildPlan = 0u;
    Out->StartDma = 0u;
    Out->MarkResume = 0u;
    Out->Scaled = 0u;
    Out->Unsupported = 0u;
    Out->LayoutReason = 0u;
    if (!HrxPinGenerationChanged(HeldGeneration, Sig->Generation)) {
        return;
    }
    Out->StopDma = 1u;
    Out->Mode = HRX_PIN_RULE_BLACK;
    if (Sig->Locked == 0u) {
        return;
    }
    Out->Unsupported = HrxSignalUnsupported(Sig);
    if (Out->Unsupported != HRX_UNSUPPORTED_NONE) {
        return;
    }
    Out->LayoutReason = HrxFrameLayoutCompute(Sig, &layout);
    if (Out->LayoutReason != HRX_UNSUPPORTED_NONE) {
        return;
    }
    Out->BuildPlan = 1u;
    Out->StartDma = 1u;
    Out->MarkResume = 1u;
    Out->Scaled = (Sig->Width != OutWidth || Sig->Height != OutHeight) ? 1u : 0u;
    Out->Mode = (HeldSource != NULL && HeldSource->Width != 0u &&
                 HrxPinLayoutMatches(HeldSource, &layout, layout.BufferBytes))
                ? HRX_PIN_RULE_SAME : HRX_PIN_RULE_RESOURCE;
}

// 无信号节拍到期时是否要让处理函数运行一次。InputReady 是 HrxPinInputReady 的结果，
// HeldGeneration 与 CurrentGeneration 是引脚持有与信号描述当前的代号，InputPathOpen 是
// "转换计划已建成且帧 DMA 已打开"。任一条件表明引脚此刻交不出输入画面，或有代号变化还没有
// 处理，都要运行处理函数：前者由它交黑帧，后者由它按 HrxPinStreamRule 停、建、开。
// DmaStall 是 HrxPinDmaStall 的结果：DMA 开着却不出帧（不为 HRX_PIN_STALL_NONE）时同样运行
// 处理函数，由它补交黑帧、到期后停 DMA 并重新"开始"。DMA 被错误停止或"开始"待重试时
// InputPathOpen 为 0，也落在上面的条件里。
// 只有输入画面正常流动（锁定满 1 秒、代号已处理、DMA 开着且按帧率出帧）时不打扰处理函数，
// 由帧 DMA 的 DPC 驱动。
static __inline uint32_t HrxPinTickWantsProcess(uint32_t InputReady, uint32_t HeldGeneration,
                                                uint32_t CurrentGeneration, uint32_t InputPathOpen,
                                                uint32_t DmaStall)
{
    return (InputReady == 0u || HeldGeneration != CurrentGeneration || InputPathOpen == 0u ||
            DmaStall != 0u) ? 1u : 0u;
}

// ---- 同一代号内帧 DMA 停了或不出帧时的恢复（[HRX-CAP-AVS] 的"同一代号内的恢复"）----
// 代号不变时 HrxPinStreamRule 不动，下面三种情形由处理函数按纯函数的结果恢复：
// 1. "开始"没有打开 DMA 而计划已建成：单飞闸 200 ms 内取不到（STATUS_DEVICE_BUSY），或"开始"
//    成功返回却按条件没有打开（取闸前后控制状态不是 IDLE、等闸期间信号变化）。处理函数每隔
//    HRX_PIN_START_RETRY_100NS 重试一次，直到 DMA 打开或代号变化。其余失败（帧布局被拒、适配器
//    或中断不可用、缓冲分配失败、访问检查失败）已由"开始"写出原因，同一信号下重试也不会成功，
//    不重试。
// 2. DMA 在引脚没有停它时被关掉（帧 DMA 的 DPC 遇总线错误时在 DPC 里关 DMA）：信号仍为同一
//    代号时按情形 1 重试"开始"。
// 3. DMA 开着、计划已建成，但距最近一次 DMA 空闲中断（与这次打开 DMA 的时刻取较晚者）超过
//    HRX_PIN_STALL_FRAMES 个帧间隔：节拍正常调处理函数，处理函数按黑帧节拍补交黑帧（时间戳
//    规则不变）；超过 HRX_PIN_STALL_RESTART_100NS 时停 DMA 并按情形 1 重新"开始"。
// 重试间隔取"开始"等单飞闸的最长时长 200 ms，使处理函数在闸长期被占时至多一半时间等闸，
// 其余时间正常交黑帧【推断】。
#define HRX_PIN_START_RETRY_100NS    2000000ull   // 200 ms【推断】
#define HRX_PIN_STALL_FRAMES         3ull         // 超过 3 个帧间隔没有 DMA 空闲中断即判为不出帧【推断】
#define HRX_PIN_STALL_RESTART_100NS  5000000ull   // 500 ms【推断】：与"停止"等最后一次中断的时长相同

#define HRX_PIN_STALL_NONE    0u  // 出帧正常，或 DMA 未开、计划未建成（由其他条件处理）
#define HRX_PIN_STALL_BLACK   1u  // 不出帧：补交黑帧
#define HRX_PIN_STALL_RESTART 2u  // 不出帧已超过 500 ms：补交黑帧，并停 DMA、重新"开始"

// "开始"返回之后要不要由处理函数再试（情形 1）。PlanReady：计划已建成；Busy：返回
// STATUS_DEVICE_BUSY；Succeeded：NT_SUCCESS；DmaOpen："开始"返回后 DMA 是否打开。
static __inline uint32_t HrxPinStartNeedsRetry(uint32_t PlanReady, uint32_t Busy, uint32_t Succeeded,
                                               uint32_t DmaOpen)
{
    return (PlanReady != 0u && DmaOpen == 0u && (Busy != 0u || Succeeded != 0u)) ? 1u : 0u;
}

// 处理函数此刻要不要重试"开始"：有待重试的"开始"、计划已建成、代号已处理（代号变化先由
// HrxPinStreamRule 处置）、DMA 没有打开，且已到重试时刻 RetryAt（精确中断时间，100 ns）。
static __inline uint32_t HrxPinStartRetryDue(uint32_t StartRetry, uint32_t PlanReady, uint32_t GenerationSame,
                                             uint32_t DmaOpen, uint64_t RetryAt, uint64_t Now)
{
    return (StartRetry != 0u && PlanReady != 0u && GenerationSame != 0u && DmaOpen == 0u &&
            Now >= RetryAt) ? 1u : 0u;
}

// DMA 在引脚没有停它时被关掉（情形 2）：引脚打开过 DMA 且没有停它（ExpectOpen），DMA 却已
// 关闭，而代号未变（代号变化时信号线程的"中止"同样关 DMA，由 HrxPinStreamRule 处置）。
static __inline uint32_t HrxPinDmaLost(uint32_t ExpectOpen, uint32_t DmaOpen, uint32_t GenerationSame)
{
    return (ExpectOpen != 0u && DmaOpen == 0u && GenerationSame != 0u) ? 1u : 0u;
}

// "开始"此刻能不能打开帧 DMA（hrx_dma.c 的 HrxDmaStart 在入口与取闸之后各判一次）。
// Fenced：设备级挡标志 DmaStartFenced，收尾路径在"停止"之前置位、启动设备与回到 D0 时清除；
// HdmiRxEnable：注册表开关；CtrlState：接收控制器的状态（HRX_CTRL_STATE_*）。挡标志排第一：
// 收尾已开始时，开关与控制状态都不再作数。
#define HRX_DMA_START_OPEN     0u  // 可以打开
#define HRX_DMA_START_FENCED   1u  // 收尾序列已开始
#define HRX_DMA_START_DISABLED 2u  // 开关 HdmiRxEnable 为 0
#define HRX_DMA_START_NOT_IDLE 3u  // 控制状态不是 IDLE
static __inline uint32_t HrxDmaStartGate(uint32_t Fenced, uint32_t HdmiRxEnable, uint32_t CtrlState)
{
    if (Fenced != 0u) {
        return HRX_DMA_START_FENCED;
    }
    if (HdmiRxEnable == 0u) {
        return HRX_DMA_START_DISABLED;
    }
    if (CtrlState != HRX_CTRL_STATE_IDLE) {
        return HRX_DMA_START_NOT_IDLE;
    }
    return HRX_DMA_START_OPEN;
}

// DMA 开着却不出帧（情形 3）。InputPathOpen：计划已建成、DMA 开着且代号已处理；LastIdle：
// 最近一次 DMA 空闲中断的时刻；OpenedAt：引脚这次打开 DMA 的时刻；Now：此刻（都是精确中断
// 时间，100 ns）。返回 HRX_PIN_STALL_*。阈值取"超过 N 个帧间隔"与"满 500 ms"的较大者，
// 帧率很低时不会把正常的帧间隔判为不出帧。
static __inline uint32_t HrxPinDmaStall(uint32_t InputPathOpen, uint64_t LastIdle, uint64_t OpenedAt,
                                        uint64_t Now, uint64_t AvgTimePerFrame)
{
    uint64_t interval = (AvgTimePerFrame != 0ull) ? AvgTimePerFrame : (HRX_PIN_LOCK_STABLE_100NS / 60ull);
    uint64_t last = (LastIdle > OpenedAt) ? LastIdle : OpenedAt;
    uint64_t age;

    if (InputPathOpen == 0u || last == 0ull || Now <= last) {
        return HRX_PIN_STALL_NONE;
    }
    age = Now - last;
    if (age <= HRX_PIN_STALL_FRAMES * interval) {
        return HRX_PIN_STALL_NONE;
    }
    return (age >= HRX_PIN_STALL_RESTART_100NS) ? HRX_PIN_STALL_RESTART : HRX_PIN_STALL_BLACK;
}

// 进入 RUN 时是否为本次 ACQUIRE 之后的第一次（RunEntered 在 ACQUIRE 时清 0）：第一次时丢弃
// 预热完成块并清零预热阶段的环溢出计数；RUN → PAUSE → RUN 时只丢弃完成块、不清计数。
// 不以"已交出帧数为 0"判定：暂停之前一帧也没有交出时，那样会再次清零。
static __inline uint32_t HrxPinRunEnterFirst(uint32_t *RunEntered)
{
    uint32_t first = (*RunEntered == 0u) ? 1u : 0u;

    *RunEntered = 1u;
    return first;
}

// 黑帧的节拍（采集时刻按协商帧间隔排开）。定时器 DPC 的到期受系统时钟粒度限制（缺省 15.625 ms，
// 帧间隔 16.67 ms 的相对到期常在第二个时钟中断才触发，只按定时器到期交黑帧会降到约 32 帧/秒），
// 因此处理函数按 NextBlack 补交：此刻已到期的黑帧逐一交出，采集时刻取节拍上的时刻，相邻黑帧
// 的时间戳恰差一个帧间隔。落后超过 HRX_PIN_BLACK_RESYNC_FRAMES 个帧间隔（例如"停止"等了
// 500 ms）时不补交积压，从此刻重新排节拍。NextBlack 为 0 表示还没有排节拍（RUN 开始）。
// 返回 1 = 此刻应交一帧黑帧，*FrameTime 是该黑帧的采集时刻（精确中断时间，100 ns）。
#define HRX_PIN_BLACK_RESYNC_FRAMES 4ull
static __inline uint32_t HrxPinBlackDue(uint64_t *NextBlack, uint64_t Now, uint64_t AvgTimePerFrame,
                                        uint64_t *FrameTime)
{
    uint64_t interval = (AvgTimePerFrame != 0ull) ? AvgTimePerFrame : (HRX_PIN_LOCK_STABLE_100NS / 60ull);

    if (*NextBlack == 0ull || Now >= *NextBlack + HRX_PIN_BLACK_RESYNC_FRAMES * interval) {
        *FrameTime = Now;
        *NextBlack = Now + interval;
        return 1u;
    }
    if (Now >= *NextBlack) {
        *FrameTime = *NextBlack;
        *NextBlack += interval;
        return 1u;
    }
    return 0u;
}

// 交出一个来自帧 DMA 的样本（输入画面或稳定期换黑帧，采集时刻 FrameTime）之后，把下一张黑帧
// 推到 1.5 个帧间隔之后：帧 DMA 按帧率持续出帧时黑帧节拍永不到期，不在两路之间插入黑帧；
// DMA 停止出帧时，黑帧从最后一帧之后 1.5 个帧间隔起按节拍补上。
static __inline void HrxPinBlackDefer(uint64_t *NextBlack, uint64_t FrameTime, uint64_t AvgTimePerFrame)
{
    uint64_t interval = (AvgTimePerFrame != 0ull) ? AvgTimePerFrame : (HRX_PIN_LOCK_STABLE_100NS / 60ull);

    *NextBlack = FrameTime + interval + interval / 2ull;
}

// 映射表的本次需要量与实际分配容量分开计算。调用方只有在更大分配成功后才替换指针并
// 把新需要量记为实际容量；已按小格式分配的工作区复用于大格式时不能把需要量直接写成容量。
static __inline uint32_t HrxPinMapBytes(uint32_t Width, uint32_t Height)
{
    return (uint32_t)(sizeof(uint32_t) * (Width + Height));
}

static __inline uint32_t HrxPinMapCapacityEnough(uint32_t CapacityBytes, uint32_t NeededBytes)
{
    return (CapacityBytes >= NeededBytes) ? 1u : 0u;
}

// 本帧的输出行距（字节）：分配器帧只有协商的紧密图像大小，因此三种格式都固定使用紧密
// 行距。lSurfacePitch 为 0、正负紧密值、正负短值或更长的补齐值时都得到同一结果；负值只
// 表示下游给出的方向，不能使本驱动按重叠行写出却仍报告完整的 SizeImage。
// 子类型码不在三种之内时返回 0（调用方拒绝）。
static __inline uint32_t HrxPinStride(int32_t SurfacePitch, uint32_t Subtype, uint32_t Width)
{
    uint32_t tight;

    (void)SurfacePitch;
    switch (Subtype) {
    case HRX_MODE_FMT_NV12:  tight = Width; break;
    case HRX_MODE_FMT_YUY2:  tight = Width * 2u; break;
    case HRX_MODE_FMT_RGB32: tight = Width * 4u; break;
    default:                 return 0u;
    }
    return tight;
}

// 引脚处理函数对一个领先边沿的处置。
// TakenBlock 是 HrxDmaRingTake 的返回值（< 0 = 没有完成的帧），MaybeIncomplete 是取到的帧的
// "可能不完整"标记，InputReady 是 HrxPinInputReady、转换计划已生成与帧 DMA 已打开三者的与，
// TickDue 是黑帧节拍到期（HrxPinBlackDue 返回 1）。处置规则：
// - 取到的帧标为"可能不完整"：归还并计丢帧，继续取下一帧；
// - 取到帧但输入画面不能交出（未锁定、不受支持或锁定不足 1 秒）：归还并记入稳定期换黑帧（不计丢帧），
//   写一帧无信号黑帧交出；
// - 取到帧且输入画面可交出：转换后交出；
// - 没有完成的帧而节拍到期且输入画面不能交出：写一帧无信号黑帧交出；输入画面可交出时返回 PENDING，
//   等待帧 DMA 的下一次 KsPinAttemptProcessing（黑帧仅在无画面可交时写出，避免闪黑）；
// - 其余：返回 PENDING，等待下一次 KsPinAttemptProcessing。
#define HRX_PIN_ACT_PENDING       0u  // 没有可交出的内容：解锁领先边沿并返回 STATUS_PENDING
#define HRX_PIN_ACT_FRAME         1u  // 转换取到的帧并交出
#define HRX_PIN_ACT_BLACK         2u  // 写一帧无信号黑帧并交出
#define HRX_PIN_ACT_DROP_BLACK    3u  // 归还取到的帧并记入稳定期换黑帧（不计丢帧），写一帧无信号黑帧交出
#define HRX_PIN_ACT_DROP_CONTINUE 4u  // 归还"可能不完整"的帧并计丢帧，继续取下一帧
static __inline uint32_t HrxPinFrameAction(int TakenBlock, uint32_t MaybeIncomplete,
                                           uint32_t InputReady, uint32_t TickDue)
{
    if (TakenBlock >= 0 && MaybeIncomplete != 0u) {
        return HRX_PIN_ACT_DROP_CONTINUE;
    }
    if (TakenBlock >= 0 && InputReady == 0u) {
        return HRX_PIN_ACT_DROP_BLACK;
    }
    if (TakenBlock >= 0) {
        return HRX_PIN_ACT_FRAME;
    }
    if (TickDue != 0u && InputReady == 0u) {
        return HRX_PIN_ACT_BLACK;
    }
    return HRX_PIN_ACT_PENDING;
}

// 时间戳守护拒绝一次样本时的记账规则：
// - HRX_PIN_ACT_FRAME：真实输入帧被丢弃，计入 DropTsGuard、DropCount 并置不连续标志，返回 1；
// - HRX_PIN_ACT_DROP_BLACK：稳定期内完成帧按换黑帧处理，计入 StabilizeBlack，不计入 dropped，返回 0；
// - HRX_PIN_ACT_BLACK：纯节拍黑帧紧跟上一帧到达，跳过本次合成节拍等待下一次到期，不计入 dropped，返回 0。
static __inline uint32_t HrxPinRecordTsGuard(HRX_PIN_STREAM_STATS *Stats, uint32_t Action)
{
    if (Action == HRX_PIN_ACT_FRAME) {
        HrxPinRecordDrop(Stats, HRX_DROP_REASON_TS_GUARD);
        return 1u;
    }
    if (Action == HRX_PIN_ACT_DROP_BLACK) {
        HrxPinRecordStabilizeBlack(Stats);
    }
    return 0u;
}
