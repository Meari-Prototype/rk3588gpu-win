// hrx_calc_sig.h：信号描述（锁定条件、时序与色彩格式）、信号源属性与交叉核对。
// 文档：HRX-CAP-CTRL-SIG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 由 hrx_calc.h 原样拆出的纯函数子头，规矩同 hrx_calc.h 的文件头：不包含内核头，函数都是 static __inline，
// 内核侧经 hrx.h 在 ntddk.h 之后包含。先包含 hrx_regs.h 与所依赖的子头，可以单独包含；
// 包含方照旧只包含伞头 hrx_calc.h。

#pragma once

#include "hrx_regs.h"
#include "hrx_calc_phy.h"

// ---- 信号描述：锁定条件、时序与色彩格式（HRX-CAP-CTRL-SIG）----
// 纯函数：输入是接收控制器的一次原始读数（HRX_SIGNAL_RAW），输出是信号描述（HRX_SIGNAL）。
// 字段与判定的依据见 [HRX-CAP-CTRL-SIG] 的"信号状态机"
// 一节的"时序与色彩格式"一段；每个字段的算法依据写在各函数的注释里。

// 色彩格式（DMA_STATUS11[2:0]）：0 RGB、1 4:2:2、2 4:4:4、3 4:2:0。
#define HRX_COLOR_FMT_RGB 0u
#define HRX_COLOR_FMT_422 1u
#define HRX_COLOR_FMT_444 2u
#define HRX_COLOR_FMT_420 3u

// 量化范围：0 缺省、1 有限、2 全范围（AVI 信息帧里两个量化范围字段的取值）。
#define HRX_RANGE_DEFAULT 0u
#define HRX_RANGE_LIMITED 1u
#define HRX_RANGE_FULL    2u

// 色度标准。BT.2020 只在 YCbCr 输入、AVI 写 C = 3 且 EC 为 5 或 6 时取（见 HrxSignalDecode）；转换只有
// BT.601 与 BT.709 两套系数，YCbCr 的 BT.2020 判为不支持（HRX_UNSUPPORTED_COLORIMETRY）。
#define HRX_CHROMA_BT601  0u
#define HRX_CHROMA_BT709  1u
#define HRX_CHROMA_BT2020 2u

// EOTF（DRM 信息帧 PB1 的 [2:0]）：0 SDR 伽马、1 HDR 伽马、2 SMPTE ST 2084（PQ）、3 BT.2100 HLG
// [参考: ext-src/linux-drm-modes/hdmi.h]。没有 DRM 信息帧或 DVI 模式时取 0。
#define HRX_EOTF_SDR 0u
#define HRX_EOTF_HDR 1u
#define HRX_EOTF_PQ  2u
#define HRX_EOTF_HLG 3u

// 三种信息帧的类型码、版本与长度：版本与长度两者都符才按该信息帧解码（Linux 的三个 unpack 函数
// 要求的值）[参考: ext-src/linux-drm-modes/hdmi.h]
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1570-1573][参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1677-1680]
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1863-1866]。
// AVI 版本 3、4 的字节布局要 CTA-861-G/H 第 6.4 节原文，本机未查到；这两个版本记下版本与长度，
// 字段不解码，按 AVI 缺失取缺省值。
#define HRX_AVIIF_TYPE    0x82u
#define HRX_AVIIF_VERSION 2u
#define HRX_AVIIF_LENGTH  13u
#define HRX_AUDIF_VERSION 1u
#define HRX_AUDIF_LENGTH  10u
#define HRX_DRMIF_VERSION 1u
#define HRX_DRMIF_LENGTH  26u

// 一次原始读数：三个锁定条件的寄存器、时序与色彩格式的寄存器、AVI 信息帧的包寄存器，
// SCDC 的 1/40 时钟比，以及信号源属性的只读寄存器（AVI 包体其余部分、Audio 与 DRM 信息帧、HDCP、
// 字符误码计数与解扰状态）。前 14 个字段的次序沿用最初的定义，诊断出参与调试转储按这个次序写。
// 读的次序（hrx_hw.c 的 HrxHwSignalRawRead）：每种信息帧先读 PH2_1 再读包体，包体的内容才更新
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:848-854]；
// AVI 的包体按 PB3_0、PB7_4、PB11_8……PB27_24 连续读，与主线驱动一致
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1066-1083]。
typedef struct {
    uint32_t MainUnitStatus;      // 0x0150：bit1 TMDS 数据稳定
    uint32_t DmaStatus10;         // 0x4454：bit3 DMA 一侧已锁定
    uint32_t CmuStatus;           // 0x007C：bit4 TMDS 时钟已锁定
    uint32_t CmuTmdsQpClkFreq;    // 0x0084：TMDS 时钟频率，单位 4 kHz
    uint32_t DmaStatus2;          // 0x4434：有效宽、有效高
    uint32_t DmaStatus3;          // 0x4438：行总长、场总长
    uint32_t DmaStatus4;          // 0x443C：行同步宽、场同步宽
    uint32_t DmaStatus5;          // 0x4440：行后沿、场后沿
    uint32_t DmaStatus11;         // 0x4458：扫描类型、位深、色彩格式
    uint32_t DeframerStatus;      // 0x027C：[6:4] 为 0 是 DVI 模式
    uint32_t AviPh2_1;            // 0x1200：版本、长度
    uint32_t AviPb3_0;            // 0x1204：PB0（校验和）～PB3
    uint32_t AviPb7_4;            // 0x1208：PB4（VIC）～PB7
    uint32_t ScdcRegbankStatus1;  // 0x058C：bit1 号源经 SCDC 设置的 1/40 时钟比
    uint32_t AviPb11_8;           // 0x120C：PB8～PB11
    uint32_t AviPb15_12;          // 0x1210：PB12～PB15
    uint32_t AviPb19_16;          // 0x1214：PB16～PB19
    uint32_t AviPb23_20;          // 0x1218：PB20～PB23
    uint32_t AviPb27_24;          // 0x121C：PB24～PB27
    uint32_t AudPh2_1;            // 0x1240：Audio 信息帧的版本、长度
    uint32_t AudPb3_0;            // 0x1244：PB0（校验和）～PB3
    uint32_t AudPb7_4;            // 0x1248：PB4～PB7
    uint32_t DrmPh2_1;            // 0x12A0：DRM 信息帧的版本、长度
    uint32_t DrmPb3_0;            // 0x12A4：PB0（校验和）～PB3
    uint32_t Hdcp14Status;        // 0x02B8：HDCP 1.4 认证状态机与解密
    uint32_t Hdcp2Status;         // 0x02F4：HDCP 2 的选择与解密
    uint32_t HdcpIntStatus;       // 0x50D0：HDCP 中断状态（复位以来置过的位）
    uint32_t CedDynStatus1;       // 0x0770：字符误码计数，通道 0 与通道 1
    uint32_t CedDynStatus2;       // 0x0774：字符误码计数，通道 2
    uint32_t DescrandStatus;      // 0x0218：bit4 检测到加扰、bit0 解扰器已同步
} HRX_SIGNAL_RAW;

#define HRX_SIGNAL_RAW_WORDS 30u  // HRX_SIGNAL_RAW 的字数

// 信号描述。字段按 [HRX-CAP] 的"共用的数据结构"一节里信号描述那一行：
// 是否锁定；宽、高、隔行；像素时钟、帧率（分子与分母）；色彩格式、位深、量化范围、
// 色度标准、VIC；DVI 或 HDMI；TMDS 1/40 时钟比；音频（有无、采样率）；代号；EOTF 与 AVI 的版本。
// 行与场的总长、同步宽、前沿、后沿是 [HRX-CAP-CTRL] 的"时序与色彩格式"要求描述里带的，
// 帧写入与缓冲按它们算缓冲的大小，诊断输出也要逐项打印。
// 音频的两项由输入音频模块填（本次的原始读数不含 ACR 包寄存器）；代号由信号线程在
// 每次变化时加 1。
typedef struct {
    uint32_t Locked;          // 是否锁定：三个锁定条件同时满足
    uint32_t Width;           // 有效宽
    uint32_t Height;          // 有效高（隔行时是帧高，即场高乘 2）
    uint32_t Interlaced;      // 1 = 隔行，0 = 逐行
    uint32_t HTotal;          // 行总长
    uint32_t VTotal;          // 场总长
    uint32_t HSync;           // 行同步宽
    uint32_t VSync;           // 场同步宽
    uint32_t HFrontPorch;     // 行前沿
    uint32_t VFrontPorch;     // 场前沿
    uint32_t HBackPorch;      // 行后沿
    uint32_t VBackPorch;      // 场后沿
    uint64_t PixelClock;      // 像素时钟（Hz）
    uint64_t FrameNum;        // 帧率分子
    uint64_t FrameDen;        // 帧率分母
    uint32_t ColorFormat;     // 色彩格式（HRX_COLOR_FMT_*）
    uint32_t BitDepth;        // 位深：24、30、36、48
    uint32_t QuantRange;      // 量化范围（HRX_RANGE_*）
    uint32_t ChromaStandard;  // 色度标准（HRX_CHROMA_*）
    uint32_t Vic;             // VIC
    uint32_t DviMode;         // 1 = DVI，0 = HDMI
    uint32_t TmdsRatio40;     // 1 = TMDS 1/40 时钟比，0 = 1/1
    uint32_t AudioPresent;    // 音频有无
    uint32_t AudioSampleRate; // 音频采样率（Hz）
    uint32_t Generation;      // 代号：每次变化加 1
    uint32_t Eotf;            // EOTF（HRX_EOTF_*）：DRM 信息帧缺失或 DVI 模式时为 SDR
    uint32_t AviVersion;      // AVI 信息帧的版本（PH2_1 的 [7:0]）：0 为没有收到；只有 2 时解码字段
} HRX_SIGNAL;

// 三个锁定条件的判定结果。
typedef struct {
    uint32_t TmdsValidStable; // MAINUNIT_STATUS bit1：TMDS 数据稳定
    uint32_t DmaLock;         // DMA_STATUS10 bit3：DMA 一侧已锁定
    uint32_t TmdsClockLocked; // CMU_STATUS bit4：TMDS 时钟已锁定
    uint32_t All;             // 三项同时为 1
} HRX_LOCK_CONDITION;

// 三个锁定条件的判定：MAINUNIT_STATUS bit1、DMA_STATUS10 bit3、CMU_STATUS bit4 同时为 1
// 才算锁定（registers.md"等待锁定与时序识别"第 1 条）
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2154-2163]。
static __inline void HrxSignalLockCondition(const HRX_SIGNAL_RAW *Raw, HRX_LOCK_CONDITION *Out)
{
    Out->TmdsValidStable = (Raw->MainUnitStatus & HRX_CTRL_TMDSVALID_STABLE_MASK) ? 1u : 0u;
    Out->DmaLock = (Raw->DmaStatus10 & HRX_CTRL_HDMIRX_LOCK_MASK) ? 1u : 0u;
    Out->TmdsClockLocked = (Raw->CmuStatus & HRX_CTRL_TMDSQPCLK_LOCKED_MASK) ? 1u : 0u;
    Out->All = (Out->TmdsValidStable && Out->DmaLock && Out->TmdsClockLocked) ? 1u : 0u;
}

// 最大公约数：帧率的分子分母约分时用。
static __inline uint64_t HrxGcd64(uint64_t A, uint64_t B)
{
    while (B != 0ull) {
        uint64_t T = A % B;
        A = B;
        B = T;
    }
    return A;
}

// AVI 信息帧的第 N 个包体字节 PBn（N 为 0～27；PB0 是校验和）：PB3_0、PB7_4、PB11_8……PB27_24 七个字
// 按字节次序排开。N 超出范围时返回 0。
static __inline uint32_t HrxAviPb(const HRX_SIGNAL_RAW *Raw, uint32_t N)
{
    uint32_t word;

    switch (N / 4u) {
    case 0u: word = Raw->AviPb3_0; break;
    case 1u: word = Raw->AviPb7_4; break;
    case 2u: word = Raw->AviPb11_8; break;
    case 3u: word = Raw->AviPb15_12; break;
    case 4u: word = Raw->AviPb19_16; break;
    case 5u: word = Raw->AviPb23_20; break;
    case 6u: word = Raw->AviPb27_24; break;
    default: return 0u;
    }
    return (word >> (8u * (N % 4u))) & 0xFFu;
}

// AVI 信息帧的校验和：类型码 0x82、版本、长度与 PB0～PB<长度> 逐字节相加，取模 256；结果为 0 是正确
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:35-45][参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1578-1579]。
// 长度超过 27 时只加到 PB27（包寄存器只有 PB0～PB27）。
static __inline uint32_t HrxAviChecksum(const HRX_SIGNAL_RAW *Raw)
{
    uint32_t len = (Raw->AviPh2_1 & HRX_CTRL_AVIIF_LENGTH_MASK) >> 8;
    uint32_t sum = HRX_AVIIF_TYPE + (Raw->AviPh2_1 & 0xFFu) + len;
    uint32_t i;

    if (len > 27u) {
        len = 27u;
    }
    for (i = 0u; i <= len; i++) {
        sum += HrxAviPb(Raw, i);
    }
    return sum & 0xFFu;
}

// AVI 信息帧能否按版本 2 解码：版本为 2、长度为 13、校验和为 0，且不是 DVI 模式（DVI 没有信息帧，包寄存器
// 里是之前的内容）。三项都对才用它的字段；校验和不对时与主线驱动一样不用这一份
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1085-1098]。
static __inline uint32_t HrxAviUsable(const HRX_SIGNAL_RAW *Raw)
{
    if ((Raw->DeframerStatus & HRX_CTRL_DEFRAMER_OPMODE_MASK) == 0u) {
        return 0u;
    }
    if ((Raw->AviPh2_1 & HRX_CTRL_AVIIF_VERSION_MASK) != HRX_AVIIF_VERSION ||
        ((Raw->AviPh2_1 & HRX_CTRL_AVIIF_LENGTH_MASK) >> 8) != HRX_AVIIF_LENGTH) {
        return 0u;
    }
    return (HrxAviChecksum(Raw) == 0u) ? 1u : 0u;
}

// 色度标准。RGB 输入按高判定（小于 720 为 BT.601，否则为 BT.709）：这时它只决定转成 YCbCr 输出时用哪套
// 系数，本项目自定的规则，见 [HRX-CAP-CTRL] 的"时序与色彩格式"一节。YCbCr 输入按 AVI 的 C 与 EC 取：
// C = 1 为 BT.601、C = 2 为 BT.709；C = 3 时看 EC：0 xvYCC601、2 sYCC601、3 opYCC601 为 BT.601，1 xvYCC709
// 为 BT.709，5 BT.2020 恒定亮度与 6 BT.2020 为 BT.2020；C = 0（无数据）、EC 为 4（opRGB，只用于 RGB）或 7
// （保留）、AVI 不能用时按高取缺省值
// [参考: ext-src/linux-drm-modes/hdmi.h]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:843-878]。
// 厂商驱动在 C = 0 时取 BT.709；本模块照普查定下的口径，C = 0 与 AVI 缺失同样按高取缺省值。
static __inline uint32_t HrxSignalChroma(uint32_t Format, uint32_t Height, uint32_t AviOk, uint32_t C, uint32_t Ec)
{
    uint32_t byHeight = (Height < 720u) ? HRX_CHROMA_BT601 : HRX_CHROMA_BT709;

    if (Format == HRX_COLOR_FMT_RGB || AviOk == 0u) {
        return byHeight;
    }
    switch (C) {
    case 1u: return HRX_CHROMA_BT601;
    case 2u: return HRX_CHROMA_BT709;
    case 3u:
        switch (Ec) {
        case 0u: case 2u: case 3u: return HRX_CHROMA_BT601;
        case 1u: return HRX_CHROMA_BT709;
        case 5u: case 6u: return HRX_CHROMA_BT2020;
        default: return byHeight;
        }
    default:
        return byHeight;
    }
}

// 由原始读数算信号描述。逐字段的依据：
// - 有效宽高、行与场的总长、同步宽与后沿取自 DMA_STATUS2～DMA_STATUS5；前沿 = 总长 −
//   有效 − 同步 − 后沿；4:2:0 时行总长、行同步与行后沿乘 2（原始寄存器在 4:2:0 下记的是
//   字符单位，乘 2 换回亮度样本单位；有效宽不乘 2）
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:280-303]
// - 像素时钟 = TMDS 时钟（CMU_TMDSQPCLK_FREQ × 4000 Hz）× 24 ÷ 位深；4:2:0 时再乘 2
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:458-466]
// - 帧率 = 像素时钟 ÷（行总长 × 场总长），以分子分母表示并约分；隔行时高乘 2
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:305-331]
// - 色彩格式与位深取自 DMA_STATUS11；位深编码 4、5、6、7 分别是 24、30、36、48 位，其余按 24 位
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:391-421]
// - DVI 模式由 DEFRAMER_STATUS[6:4] 为 0 判定
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:454-455]
// - 量化范围取自 AVI 信息帧：RGB 用 PB3 的 [3:2]（Q）、YCbCr 用 PB5 的 [7:6]（YQ）；
//   AVI 信息帧不能用（缺失、版本或长度不符、校验和不对，见 HrxAviUsable）或为缺省值时，RGB 按 VIC
//   决定（VIC 为 1 或 0 时全范围，其余有限范围），YCbCr 一律有限范围；DVI 模式没有 AVI 信息帧，
//   RGB 按全范围
//   [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:901-947]
// - 色度标准见 HrxSignalChroma：RGB 按高，YCbCr 按 AVI 的 C 与 EC
// - EOTF 取自 DRM 信息帧 PB1 的 [2:0]（版本 1、长度 26 时；DVI 模式或没有时为 SDR）
//   [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:745-747]
//   [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1816]
// - TMDS 1/40 时钟比取自 SCDC_REGBANK_STATUS1 bit1
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h 的 214～215 行]
// 音频的两项与代号不由本函数填（见 HRX_SIGNAL 的注释）。
// 与厂商驱动的差别：厂商的像素时钟直接取 TMDS 时钟、不除以位深，且 4:2:0 时按位深再折算
// 一次（行总长 × 2 × 8 ÷ 分母、像素时钟 × 8 ÷ 分母）
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:996-1010]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1097-1104]；
// 本模块按 registers.md 的"等待锁定与时序识别"取主线的算法（像素时钟 × 24 ÷ 位深；4:2:0 时
// 行总长、行同步与行后沿乘 2、像素时钟乘 2），厂商驱动从 VMON 读时序的那条路径本模块不用；
// 它的 DMA 路径在 4:2:0 时另按位深折算（× 8 ÷ 分母），本模块按 registers.md 取主线的固定 × 2。
// 合理性检查的行同步上限本模块取主线的 200，厂商驱动取 500，取值见 HrxSignalTimingValid
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:344-345]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1056-1058]。
static __inline void HrxSignalDecode(const HRX_SIGNAL_RAW *Raw, HRX_SIGNAL *Out)
{
    HRX_LOCK_CONDITION Lock;
    uint32_t Ha, Va, Ht, Vt, Hs, Vs, Hb, Vb, Hf, Vf, HSum, VSum;
    uint32_t DepthCode, Depth, Format, Interlaced, AviOk, RgbRange, YRange, Vic, Dvi;
    uint64_t Tmds, Pixel, Total, G;

    Ha = (Raw->DmaStatus2 >> 16) & 0xFFFFu;
    Va = Raw->DmaStatus2 & 0xFFFFu;
    Ht = (Raw->DmaStatus3 >> 16) & 0xFFFFu;
    Vt = Raw->DmaStatus3 & 0xFFFFu;
    Hs = (Raw->DmaStatus4 >> 16) & 0xFFFFu;
    Vs = Raw->DmaStatus4 & 0xFFFFu;
    Hb = (Raw->DmaStatus5 >> 16) & 0xFFFFu;
    Vb = Raw->DmaStatus5 & 0xFFFFu;
    Format = Raw->DmaStatus11 & HRX_CTRL_DMA_STATUS_FORMAT_MASK;
    DepthCode = (Raw->DmaStatus11 & HRX_CTRL_DMA_STATUS_DEPTH_MASK) >> HRX_CTRL_DMA_STATUS_DEPTH_SHIFT;
    Interlaced = (Raw->DmaStatus11 & (1u << HRX_CTRL_DMA_STATUS_INTERLACED_BIT)) ? 1u : 0u;

    switch (DepthCode) {
    case 5u: Depth = 30u; break;
    case 6u: Depth = 36u; break;
    case 7u: Depth = 48u; break;
    default: Depth = 24u; break;
    }

    // 4:2:0：行总长、行同步与行后沿乘 2，像素时钟也乘 2，帧率因此不变。
    if (Format == HRX_COLOR_FMT_420) {
        Ht *= 2u;
        Hb *= 2u;
        Hs *= 2u;
    }
    // 前沿 = 总长 − 有效 − 同步 − 后沿。总长小于三项之和时按 0 计，不按无符号减法下溢成约
    // 42.9 亿的读数：合理性检查的"前沿为 0"一条本来就判它不合格，判定结果不变；读数保持可读，
    // 日志行同时写出总长与三项，读者能看出是总长偏小。每项不超过 0x1FFFE，三项之和不会溢出
    // 32 位。主线用 u32 直接相减（会下溢），与本模块的差别只在读数。
    HSum = Ha + Hs + Hb;
    VSum = Va + Vs + Vb;
    Hf = (Ht > HSum) ? (Ht - HSum) : 0u;
    Vf = (Vt > VSum) ? (Vt - VSum) : 0u;

    Tmds = (uint64_t)Raw->CmuTmdsQpClkFreq * 4000ull;
    Pixel = Tmds * 24ull / (uint64_t)Depth;
    if (Format == HRX_COLOR_FMT_420) {
        Pixel *= 2ull;
    }

    // 帧率 = 像素时钟 ÷（行总长 × 场总长），约分后以分子分母表示。
    Total = (uint64_t)Ht * (uint64_t)Vt;
    if (Total != 0ull && Pixel != 0ull) {
        G = HrxGcd64(Pixel, Total);
        Out->FrameNum = Pixel / G;
        Out->FrameDen = Total / G;
    } else {
        Out->FrameNum = 0ull;
        Out->FrameDen = 1ull;
    }

    // AVI 信息帧：版本、长度与校验和都对才用；否则按缺失处理。
    AviOk = HrxAviUsable(Raw);
    RgbRange = (Raw->AviPb3_0 & HRX_CTRL_AVIIF_RGB_RANGE_MASK) >> HRX_CTRL_AVIIF_RGB_RANGE_SHIFT;
    YRange = (Raw->AviPb7_4 & HRX_CTRL_AVIIF_Y_RANGE_MASK) >> HRX_CTRL_AVIIF_Y_RANGE_SHIFT;
    Vic = Raw->AviPb7_4 & HRX_CTRL_AVIIF_VIC_MASK;
    Dvi = ((Raw->DeframerStatus & HRX_CTRL_DEFRAMER_OPMODE_MASK) == 0u) ? 1u : 0u;

    HrxSignalLockCondition(Raw, &Lock);

    Out->Locked = Lock.All;
    Out->Width = Ha;
    Out->Height = Interlaced ? (Va * 2u) : Va;
    Out->Interlaced = Interlaced;
    Out->HTotal = Ht;
    Out->VTotal = Vt;
    Out->HSync = Hs;
    Out->VSync = Vs;
    Out->HFrontPorch = Hf;
    Out->VFrontPorch = Vf;
    Out->HBackPorch = Hb;
    Out->VBackPorch = Vb;
    Out->PixelClock = Pixel;
    Out->ColorFormat = Format;
    Out->BitDepth = Depth;
    Out->Vic = Vic;
    Out->DviMode = Dvi;
    Out->TmdsRatio40 = (Raw->ScdcRegbankStatus1 & HRX_CTRL_SCDC_TMDS_RATIO) ? 1u : 0u;

    if (Format == HRX_COLOR_FMT_RGB) {
        if (Dvi) {
            Out->QuantRange = HRX_RANGE_FULL;
        } else if (AviOk && RgbRange == HRX_RANGE_FULL) {
            Out->QuantRange = HRX_RANGE_FULL;
        } else if (AviOk && RgbRange == HRX_RANGE_LIMITED) {
            Out->QuantRange = HRX_RANGE_LIMITED;
        } else {
            Out->QuantRange = (Vic == 1u || Vic == 0u) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED;
        }
    } else {
        Out->QuantRange = (AviOk && YRange == HRX_RANGE_FULL) ? HRX_RANGE_FULL : HRX_RANGE_LIMITED;
    }

    Out->ChromaStandard = HrxSignalChroma(Format, Out->Height, AviOk, (HrxAviPb(Raw, 2u) >> 6) & 3u,
                                          (HrxAviPb(Raw, 3u) >> 4) & 7u);
    Out->AudioPresent = 0u;
    Out->AudioSampleRate = 0u;
    Out->Generation = 0u;
    Out->AviVersion = Raw->AviPh2_1 & HRX_CTRL_AVIIF_VERSION_MASK;
    Out->Eotf = HRX_EOTF_SDR;
    if (Dvi == 0u && (Raw->DrmPh2_1 & 0xFFu) == HRX_DRMIF_VERSION &&
        ((Raw->DrmPh2_1 >> 8) & 0xFFu) == HRX_DRMIF_LENGTH) {
        Out->Eotf = (Raw->DrmPb3_0 >> 8) & 7u;
    }
}

// 未锁定的原因。2～9 是合理性检查的各条规则（宽、高、行同步、场同步、行后沿、场后沿、
// 行前沿、场前沿），其余是状态机层面的情况（三个锁定条件没有同时满足、等待锁定超过上限、
// 去抖后没有 5V、锁定后信号变化、合理性检查不通过但查不到是哪一条、子模块初始化与 PHY 配置
// 没有完成）。HrxSignalTimingValid 只返回 0 或 1，调用方看不出是哪一条规则不通过；状态机的
// 转换函数用 HrxSignalTimingReason 取到具体的一条，线程据此写出是哪一条不合格与对应的读数。
// 14 不是合理性检查的规则码，由 HrxSignalPhyFailed 给出：这一轮没有走到等待锁定。
#define HRX_SIG_REASON_NONE           0u  // 无
#define HRX_SIG_REASON_LOCK           1u  // 三个锁定条件没有同时满足
#define HRX_SIG_REASON_WIDTH          2u  // 宽不在 100～5000
#define HRX_SIG_REASON_HEIGHT         3u  // 高不在 100～5000
#define HRX_SIG_REASON_HSYNC          4u  // 行同步为 0 或大于 200
#define HRX_SIG_REASON_VSYNC          5u  // 场同步为 0 或大于 100
#define HRX_SIG_REASON_HBACK          6u  // 行后沿为 0 或大于 3000
#define HRX_SIG_REASON_VBACK          7u  // 场后沿为 0 或大于 3000
#define HRX_SIG_REASON_HFRONT         8u  // 行前沿为 0 或大于 3000
#define HRX_SIG_REASON_VFRONT         9u  // 场前沿为 0 或大于 3000
#define HRX_SIG_REASON_TIMEOUT        10u // 等待锁定超过上限
#define HRX_SIG_REASON_NO_5V          11u // 去抖后没有 5V
#define HRX_SIG_REASON_SIGNAL_CHANGED 12u // 锁定后信号变化或锁定条件消失
#define HRX_SIG_REASON_TIMING         13u // 合理性检查不通过，但没有信号描述可查是哪一条
#define HRX_SIG_REASON_PHY            14u // 子模块初始化与 PHY 配置没有完成

// 合理性检查：宽与高在 100～5000；行同步与场同步不为 0，行同步不超过 200、场同步不超过 100；
// 行与场的前沿、后沿不为 0 且不超过 3000（registers.md"等待锁定与时序识别"末段）。
// 检查用的是解码后的值，隔行时高已是帧高。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:334-361]
static __inline uint32_t HrxSignalTimingReason(const HRX_SIGNAL *Sig)
{
    if (Sig->Width < 100u || Sig->Width > 5000u) {
        return HRX_SIG_REASON_WIDTH;
    }
    if (Sig->Height < 100u || Sig->Height > 5000u) {
        return HRX_SIG_REASON_HEIGHT;
    }
    if (Sig->HSync == 0u || Sig->HSync > 200u) {
        return HRX_SIG_REASON_HSYNC;
    }
    if (Sig->VSync == 0u || Sig->VSync > 100u) {
        return HRX_SIG_REASON_VSYNC;
    }
    if (Sig->HBackPorch == 0u || Sig->HBackPorch > 3000u) {
        return HRX_SIG_REASON_HBACK;
    }
    if (Sig->VBackPorch == 0u || Sig->VBackPorch > 3000u) {
        return HRX_SIG_REASON_VBACK;
    }
    if (Sig->HFrontPorch == 0u || Sig->HFrontPorch > 3000u) {
        return HRX_SIG_REASON_HFRONT;
    }
    if (Sig->VFrontPorch == 0u || Sig->VFrontPorch > 3000u) {
        return HRX_SIG_REASON_VFRONT;
    }
    return HRX_SIG_REASON_NONE;
}

static __inline int HrxSignalTimingValid(const HRX_SIGNAL *Sig)
{
    return (HrxSignalTimingReason(Sig) == HRX_SIG_REASON_NONE) ? 1 : 0;
}

// "不支持"的原因码：信号描述（HrxSignalUnsupported）与帧布局（HrxFrameLayoutCompute）共用这一套。
// 判定次序即下面的次序，前面的不满足时后面的不看（[HRX-CAP-CTRL] 的"时序与色彩格式"第 6 条）：
// 1～3 是采集能力（宽、高、像素时钟），4～6 是帧布局（宽高的奇偶、位深、色彩格式），7～8 是本模块
// 不做的转换（HDR 的 EOTF、YCbCr 的 BT.2020 色度）。9 只由 HrxFrameLayoutCompute 返回。
// 返回 0 表示支持，非 0 时调用方按 HrxUnsupportedName 与 HrxUnsupportedValue 写出字段与取值。
#define HRX_UNSUPPORTED_NONE         0u
#define HRX_UNSUPPORTED_WIDTH        1u  // 宽大于 4096
#define HRX_UNSUPPORTED_HEIGHT       2u  // 高大于 2160
#define HRX_UNSUPPORTED_PIXEL_CLOCK  3u  // 像素时钟不在 20～600 MHz
#define HRX_UNSUPPORTED_SIZE_PARITY  4u  // 宽或高为 0 或奇数
#define HRX_UNSUPPORTED_BIT_DEPTH    5u  // 位深不是 24（主线只按 8 位存储，EXT-HRX"能力上限"）
#define HRX_UNSUPPORTED_COLOR_FORMAT 6u  // 色彩格式不是 RGB、4:4:4、4:2:2、4:2:0 之一
#define HRX_UNSUPPORTED_HDR          7u  // EOTF 不是 SDR（本模块不做色调映射）
#define HRX_UNSUPPORTED_COLORIMETRY  8u  // YCbCr 输入的色度是 BT.2020（转换只有 BT.601、BT.709 两套系数）
#define HRX_UNSUPPORTED_NOT_LOCKED   9u  // 信号未锁定（只由 HrxFrameLayoutCompute 返回）
#define HRX_UNSUPPORTED_COUNT        10u
#define HRX_SIGNAL_MAX_WIDTH         4096u
#define HRX_SIGNAL_MAX_HEIGHT        2160u
#define HRX_SIGNAL_MIN_PIXEL_CLOCK   20000000ull
#define HRX_SIGNAL_MAX_PIXEL_CLOCK   600000000ull

// 帧布局能否算出：宽、高、宽高的奇偶、位深与色彩格式（HrxFrameLayoutCompute 的判定，不看锁定与像素时钟）。
static __inline uint32_t HrxSignalLayoutReason(const HRX_SIGNAL *Sig)
{
    if (Sig->Width > HRX_SIGNAL_MAX_WIDTH) {
        return HRX_UNSUPPORTED_WIDTH;
    }
    if (Sig->Height > HRX_SIGNAL_MAX_HEIGHT) {
        return HRX_UNSUPPORTED_HEIGHT;
    }
    if (Sig->Width == 0u || Sig->Height == 0u ||
        (Sig->Width & 1u) != 0u || (Sig->Height & 1u) != 0u) {
        return HRX_UNSUPPORTED_SIZE_PARITY;
    }
    if (Sig->BitDepth != 24u) {
        return HRX_UNSUPPORTED_BIT_DEPTH;
    }
    if (Sig->ColorFormat > HRX_COLOR_FMT_420) {
        return HRX_UNSUPPORTED_COLOR_FORMAT;
    }
    return HRX_UNSUPPORTED_NONE;
}

static __inline uint32_t HrxSignalUnsupported(const HRX_SIGNAL *Sig)
{
    uint32_t reason;

    if (Sig->Width > HRX_SIGNAL_MAX_WIDTH) {
        return HRX_UNSUPPORTED_WIDTH;
    }
    if (Sig->Height > HRX_SIGNAL_MAX_HEIGHT) {
        return HRX_UNSUPPORTED_HEIGHT;
    }
    if (Sig->PixelClock < HRX_SIGNAL_MIN_PIXEL_CLOCK || Sig->PixelClock > HRX_SIGNAL_MAX_PIXEL_CLOCK) {
        return HRX_UNSUPPORTED_PIXEL_CLOCK;
    }
    reason = HrxSignalLayoutReason(Sig);
    if (reason != HRX_UNSUPPORTED_NONE) {
        return reason;
    }
    if (Sig->Eotf != HRX_EOTF_SDR) {
        return HRX_UNSUPPORTED_HDR;
    }
    if (Sig->ColorFormat != HRX_COLOR_FMT_RGB && Sig->ChromaStandard == HRX_CHROMA_BT2020) {
        return HRX_UNSUPPORTED_COLORIMETRY;
    }
    return HRX_UNSUPPORTED_NONE;
}

// 原因码的字段名（日志与结论用，英文）。越界时返回 "unknown"。
static __inline const char *HrxUnsupportedName(uint32_t Reason)
{
    switch (Reason) {
    case HRX_UNSUPPORTED_NONE:         return "none";
    case HRX_UNSUPPORTED_WIDTH:        return "width";
    case HRX_UNSUPPORTED_HEIGHT:       return "height";
    case HRX_UNSUPPORTED_PIXEL_CLOCK:  return "pixel_clock";
    case HRX_UNSUPPORTED_SIZE_PARITY:  return "size_parity";
    case HRX_UNSUPPORTED_BIT_DEPTH:    return "bit_depth";
    case HRX_UNSUPPORTED_COLOR_FORMAT: return "color_format";
    case HRX_UNSUPPORTED_HDR:          return "eotf";
    case HRX_UNSUPPORTED_COLORIMETRY:  return "colorimetry";
    case HRX_UNSUPPORTED_NOT_LOCKED:   return "locked";
    default:                           return "unknown";
    }
}

// 原因码对应字段的取值：宽、高、像素时钟（Hz）、奇偶不对的那一边（宽为 0 或奇数时给宽，否则给高）、位深、
// 色彩格式、EOTF、色度标准；未锁定给 0。
static __inline uint64_t HrxUnsupportedValue(const HRX_SIGNAL *Sig, uint32_t Reason)
{
    switch (Reason) {
    case HRX_UNSUPPORTED_WIDTH:        return Sig->Width;
    case HRX_UNSUPPORTED_HEIGHT:       return Sig->Height;
    case HRX_UNSUPPORTED_PIXEL_CLOCK:  return Sig->PixelClock;
    case HRX_UNSUPPORTED_SIZE_PARITY:  return (Sig->Width == 0u || (Sig->Width & 1u) != 0u) ? Sig->Width : Sig->Height;
    case HRX_UNSUPPORTED_BIT_DEPTH:    return Sig->BitDepth;
    case HRX_UNSUPPORTED_COLOR_FORMAT: return Sig->ColorFormat;
    case HRX_UNSUPPORTED_HDR:          return Sig->Eotf;
    case HRX_UNSUPPORTED_COLORIMETRY:  return Sig->ChromaStandard;
    default:                           return 0u;
    }
}

// ---- 信号源属性与交叉核对（HRX-CAP-CTRL-SIG）----
// 纯函数：输入是一次原始读数，输出是三种信息帧、HDCP、字符误码与解扰状态的解码（HrxSignalSourceDecode），
// 以及这些属性与测得的时序、色彩格式、ACR 采样率之间的交叉核对（HrxSignalCrossCheck）。依据见
// [HRX-CAP-CTRL-SIG] 的"信号源属性与交叉核对"一节。

// 信息帧的状态。
#define HRX_IF_ABSENT       0u  // 没有收到（版本字节为 0）
#define HRX_IF_DECODED      1u  // 版本与长度相符（AVI 另要校验和为 0），字段已解码
#define HRX_IF_UNKNOWN      2u  // 收到了，但版本或长度不认识（AVI 版本 3、4 属于这一类）：字段不解码
#define HRX_IF_BAD_CHECKSUM 3u  // 版本与长度相符，校验和不为 0（只对 AVI 核对）：字段不用

// HDCP 1.4 的四种状态（厂商驱动的写法，见 hrx_regs.h 的 HRX_CTRL_HDCP14_STATUS）。
#define HRX_HDCP14_OFF            0u  // 认证状态机在 B0（未认证）
#define HRX_HDCP14_AUTHENTICATING 1u  // 在 B1（计算中）
#define HRX_HDCP14_AUTHENTICATED  2u  // 在 B2 或 B3，解密开着
#define HRX_HDCP14_FAILED         3u  // 在 B2 或 B3，解密没开

// Audio 信息帧的编码类型（PB1 的 [7:4]）：0 看码流、1 PCM，2 起是压缩格式（2 为 AC-3）
// [参考: ext-src/linux-drm-modes/hdmi.h]。
#define HRX_AUD_CODING_STREAM 0u
#define HRX_AUD_CODING_PCM    1u
#define HRX_AUD_CODING_AC3    2u
// EDID 的短音频描述符只声明 2 声道 LPCM（[HRX-CAP-AUD]），声道数多于它即与 EDID 不符。
#define HRX_AUD_EDID_CHANNELS 2u

typedef struct {
    uint32_t AviState;        // HRX_IF_*
    uint32_t AviVersion;      // PH2_1 的 [7:0]
    uint32_t AviLength;       // PH2_1 的 [15:8]
    uint32_t AviChecksum;     // HrxAviChecksum 的结果：0 为正确
    uint32_t AviY;            // PB1 的 [6:5]：0 RGB、1 4:2:2、2 4:4:4、3 4:2:0（与 DMA_STATUS11 的色彩格式同编码）
    uint32_t AviC;            // PB2 的 [7:6]：0 无数据、1 BT.601、2 BT.709、3 看 EC
    uint32_t AviEc;           // PB3 的 [6:4]：扩展色度
    uint32_t AviQ;            // PB3 的 [3:2]：RGB 量化范围
    uint32_t AviVic;          // PB4 的 [6:0]
    uint32_t AviYq;           // PB5 的 [7:6]：YCbCr 量化范围
    uint32_t AviCn;           // PB5 的 [5:4]：内容类型
    uint32_t AviPr;           // PB5 的 [3:0]：像素重复（0 为不重复）
    uint32_t AudState;        // HRX_IF_*（只读了 PB0～PB7，校验和不核）
    uint32_t AudVersion;      // PH2_1 的 [7:0]
    uint32_t AudCodingType;   // PB1 的 [7:4]（HRX_AUD_CODING_*）
    uint32_t AudChannels;     // 声道数：PB1 的 [2:0] 加 1；该字段为 0（看码流）时为 0
    uint32_t AudSampleRate;   // PB2 的 [4:2] 换成 Hz；该字段为 0（看码流）时为 0
    uint32_t AudSampleSize;   // PB2 的 [1:0]：0 看码流、1 16 位、2 20 位、3 24 位
    uint32_t AudAllocation;   // PB4：声道分配
    uint32_t DrmState;        // HRX_IF_*（只读了 PB0～PB3，校验和不核）
    uint32_t DrmVersion;      // PH2_1 的 [7:0]
    uint32_t DrmEotf;         // PB1 的 [2:0]（HRX_EOTF_*）
    uint32_t DrmMetadata;     // PB2 的 [2:0]：静态元数据类型
    uint32_t Hdcp14;          // HRX_HDCP14_*
    uint32_t Hdcp2Selected;   // HDCP2_STATUS bit4：1 = 选的是 HDCP 2
    uint32_t Hdcp2Decrypted;  // HDCP2_STATUS bit0
    uint32_t CedCh0;          // 字符误码计数：通道 0
    uint32_t CedCh1;          // 通道 1
    uint32_t CedCh2;          // 通道 2
    uint32_t Scrambled;       // DESCRAND_STATUS bit4：检测到加扰
    uint32_t DescramblerSync; // DESCRAND_STATUS bit0：解扰器已同步
} HRX_SIGNAL_SOURCE;

// Audio 信息帧的采样率码（PB2 的 [4:2]）换成 Hz：1～7 依次为 32、44.1、48、88.2、96、176.4、192 kHz，
// 0 为看码流 [参考: ext-src/linux-drm-modes/hdmi.h]。
static __inline uint32_t HrxAudIfRateHz(uint32_t Code)
{
    switch (Code) {
    case 1u: return 32000u;
    case 2u: return 44100u;
    case 3u: return 48000u;
    case 4u: return 88200u;
    case 5u: return 96000u;
    case 6u: return 176400u;
    case 7u: return 192000u;
    default: return 0u;
    }
}

// 由原始读数解码信号源属性。只看包寄存器与状态寄存器本身：DVI 模式（没有信息帧）由调用方按
// HRX_SIGNAL.DviMode 处理。
static __inline void HrxSignalSourceDecode(const HRX_SIGNAL_RAW *Raw, HRX_SIGNAL_SOURCE *Out)
{
    uint32_t audLen = (Raw->AudPh2_1 >> 8) & 0xFFu;
    uint32_t drmLen = (Raw->DrmPh2_1 >> 8) & 0xFFu;
    uint32_t pb1, pb2, state;

    Out->AviVersion = Raw->AviPh2_1 & 0xFFu;
    Out->AviLength = (Raw->AviPh2_1 >> 8) & 0xFFu;
    Out->AviChecksum = HrxAviChecksum(Raw);
    if (Out->AviVersion == 0u) {
        Out->AviState = HRX_IF_ABSENT;
    } else if (Out->AviVersion != HRX_AVIIF_VERSION || Out->AviLength != HRX_AVIIF_LENGTH) {
        Out->AviState = HRX_IF_UNKNOWN;
    } else {
        Out->AviState = (Out->AviChecksum == 0u) ? HRX_IF_DECODED : HRX_IF_BAD_CHECKSUM;
    }
    pb1 = HrxAviPb(Raw, 1u);
    Out->AviY = (pb1 >> 5) & 3u;
    Out->AviC = (HrxAviPb(Raw, 2u) >> 6) & 3u;
    Out->AviEc = (HrxAviPb(Raw, 3u) >> 4) & 7u;
    Out->AviQ = (HrxAviPb(Raw, 3u) >> 2) & 3u;
    Out->AviVic = HrxAviPb(Raw, 4u) & 0x7Fu;
    Out->AviYq = (HrxAviPb(Raw, 5u) >> 6) & 3u;
    Out->AviCn = (HrxAviPb(Raw, 5u) >> 4) & 3u;
    Out->AviPr = HrxAviPb(Raw, 5u) & 0xFu;
    if (Out->AviState != HRX_IF_DECODED) {
        // 版本不认识或校验和不对时字段不可信：清零，避免诊断读者误用。
        Out->AviY = Out->AviC = Out->AviEc = Out->AviQ = Out->AviVic = 0u;
        Out->AviYq = Out->AviCn = Out->AviPr = 0u;
    }

    Out->AudVersion = Raw->AudPh2_1 & 0xFFu;
    if (Out->AudVersion == 0u) {
        state = HRX_IF_ABSENT;
    } else {
        state = (Out->AudVersion == HRX_AUDIF_VERSION && audLen == HRX_AUDIF_LENGTH) ? HRX_IF_DECODED : HRX_IF_UNKNOWN;
    }
    Out->AudState = state;
    pb1 = (Raw->AudPb3_0 >> 8) & 0xFFu;
    pb2 = (Raw->AudPb3_0 >> 16) & 0xFFu;
    Out->AudCodingType = (pb1 >> 4) & 0xFu;
    Out->AudChannels = ((pb1 & 7u) != 0u) ? ((pb1 & 7u) + 1u) : 0u;
    Out->AudSampleRate = HrxAudIfRateHz((pb2 >> 2) & 7u);
    Out->AudSampleSize = pb2 & 3u;
    Out->AudAllocation = Raw->AudPb7_4 & 0xFFu;
    if (state != HRX_IF_DECODED) {
        Out->AudCodingType = Out->AudChannels = Out->AudSampleRate = Out->AudSampleSize = Out->AudAllocation = 0u;
    }

    Out->DrmVersion = Raw->DrmPh2_1 & 0xFFu;
    if (Out->DrmVersion == 0u) {
        state = HRX_IF_ABSENT;
    } else {
        state = (Out->DrmVersion == HRX_DRMIF_VERSION && drmLen == HRX_DRMIF_LENGTH) ? HRX_IF_DECODED : HRX_IF_UNKNOWN;
    }
    Out->DrmState = state;
    Out->DrmEotf = (state == HRX_IF_DECODED) ? ((Raw->DrmPb3_0 >> 8) & 7u) : 0u;
    Out->DrmMetadata = (state == HRX_IF_DECODED) ? ((Raw->DrmPb3_0 >> 16) & 7u) : 0u;

    switch (Raw->Hdcp14Status & HRX_CTRL_HDCP14_STATE_MASK) {
    case 0u: Out->Hdcp14 = HRX_HDCP14_OFF; break;
    case 1u: Out->Hdcp14 = HRX_HDCP14_AUTHENTICATING; break;
    default:
        Out->Hdcp14 = ((Raw->Hdcp14Status & HRX_CTRL_HDCP14_DECRYPT_ON) != 0u) ? HRX_HDCP14_AUTHENTICATED
                                                                              : HRX_HDCP14_FAILED;
        break;
    }
    Out->Hdcp2Selected = ((Raw->Hdcp2Status & HRX_CTRL_HDCP2_TYPE_SEL) != 0u) ? 1u : 0u;
    Out->Hdcp2Decrypted = ((Raw->Hdcp2Status & HRX_CTRL_HDCP2_DECRYPTED) != 0u) ? 1u : 0u;
    Out->CedCh0 = Raw->CedDynStatus1 & HRX_CTRL_CED_COUNT_MASK;
    Out->CedCh1 = (Raw->CedDynStatus1 >> 16) & HRX_CTRL_CED_COUNT_MASK;
    Out->CedCh2 = Raw->CedDynStatus2 & HRX_CTRL_CED_COUNT_MASK;
    Out->Scrambled = ((Raw->DescrandStatus & HRX_CTRL_DESCRAND_SCRAMBLED) != 0u) ? 1u : 0u;
    Out->DescramblerSync = ((Raw->DescrandStatus & HRX_CTRL_DESCRAND_SYNC) != 0u) ? 1u : 0u;
}

// 画面是否经 HDCP 加密：HDCP 1.4 在认证中或已认证，或 HDCP 2 已解密。
static __inline uint32_t HrxHdcpActive(const HRX_SIGNAL_SOURCE *Src)
{
    return (Src->Hdcp14 == HRX_HDCP14_AUTHENTICATING || Src->Hdcp14 == HRX_HDCP14_AUTHENTICATED ||
            Src->Hdcp2Decrypted != 0u) ? 1u : 0u;
}

// CTA-861 的 VIC 时序：有效宽高、总长、是否隔行与像素时钟（kHz）。数值取自 driver/dispout_edid.c 的
// g_RkgDispEdidVicTable（那张表逐条对照 Linux 的 edid_cea_modes_1，
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c]），由脚本按同一顺序抄出，不另行手写；
// 隔行各档的纵向是整帧值。表中没有的 VIC（像素重复的 720(1440) 宽各档、VIC 117 起）不核对。
typedef struct {
    uint8_t  Vic;
    uint8_t  Interlaced;
    uint16_t HActive;
    uint16_t HTotal;
    uint16_t VActive;
    uint16_t VTotal;
    uint32_t ClockKhz;
} HRX_VIC_TIMING;

// clang-format off
static const HRX_VIC_TIMING HrxVicTimings[] = {
    {   1, 0,  640,  800,  480,  525,  25175 },
    {   2, 0,  720,  858,  480,  525,  27000 },
    {   3, 0,  720,  858,  480,  525,  27000 },
    {   4, 0, 1280, 1650,  720,  750,  74250 },
    {   5, 1, 1920, 2200, 1080, 1125,  74250 },
    {  10, 1, 2880, 3432,  480,  525,  54000 },
    {  11, 1, 2880, 3432,  480,  525,  54000 },
    {  12, 0, 2880, 3432,  240,  262,  54000 },
    {  13, 0, 2880, 3432,  240,  262,  54000 },
    {  14, 0, 1440, 1716,  480,  525,  54000 },
    {  15, 0, 1440, 1716,  480,  525,  54000 },
    {  16, 0, 1920, 2200, 1080, 1125, 148500 },
    {  17, 0,  720,  864,  576,  625,  27000 },
    {  18, 0,  720,  864,  576,  625,  27000 },
    {  19, 0, 1280, 1980,  720,  750,  74250 },
    {  20, 1, 1920, 2640, 1080, 1125,  74250 },
    {  25, 1, 2880, 3456,  576,  625,  54000 },
    {  26, 1, 2880, 3456,  576,  625,  54000 },
    {  27, 0, 2880, 3456,  288,  312,  54000 },
    {  28, 0, 2880, 3456,  288,  312,  54000 },
    {  29, 0, 1440, 1728,  576,  625,  54000 },
    {  30, 0, 1440, 1728,  576,  625,  54000 },
    {  31, 0, 1920, 2640, 1080, 1125, 148500 },
    {  32, 0, 1920, 2750, 1080, 1125,  74250 },
    {  33, 0, 1920, 2640, 1080, 1125,  74250 },
    {  34, 0, 1920, 2200, 1080, 1125,  74250 },
    {  35, 0, 2880, 3432,  480,  525, 108000 },
    {  36, 0, 2880, 3432,  480,  525, 108000 },
    {  37, 0, 2880, 3456,  576,  625, 108000 },
    {  38, 0, 2880, 3456,  576,  625, 108000 },
    {  39, 1, 1920, 2304, 1080, 1250,  72000 },
    {  40, 1, 1920, 2640, 1080, 1125, 148500 },
    {  41, 0, 1280, 1980,  720,  750, 148500 },
    {  42, 0,  720,  864,  576,  625,  54000 },
    {  43, 0,  720,  864,  576,  625,  54000 },
    {  46, 1, 1920, 2200, 1080, 1125, 148500 },
    {  47, 0, 1280, 1650,  720,  750, 148500 },
    {  48, 0,  720,  858,  480,  525,  54000 },
    {  49, 0,  720,  858,  480,  525,  54000 },
    {  52, 0,  720,  864,  576,  625, 108000 },
    {  53, 0,  720,  864,  576,  625, 108000 },
    {  56, 0,  720,  858,  480,  525, 108000 },
    {  57, 0,  720,  858,  480,  525, 108000 },
    {  60, 0, 1280, 3300,  720,  750,  59400 },
    {  61, 0, 1280, 3960,  720,  750,  74250 },
    {  62, 0, 1280, 3300,  720,  750,  74250 },
    {  63, 0, 1920, 2200, 1080, 1125, 297000 },
    {  64, 0, 1920, 2640, 1080, 1125, 297000 },
    {  65, 0, 1280, 3300,  720,  750,  59400 },
    {  66, 0, 1280, 3960,  720,  750,  74250 },
    {  67, 0, 1280, 3300,  720,  750,  74250 },
    {  68, 0, 1280, 1980,  720,  750,  74250 },
    {  69, 0, 1280, 1650,  720,  750,  74250 },
    {  70, 0, 1280, 1980,  720,  750, 148500 },
    {  71, 0, 1280, 1650,  720,  750, 148500 },
    {  72, 0, 1920, 2750, 1080, 1125,  74250 },
    {  73, 0, 1920, 2640, 1080, 1125,  74250 },
    {  74, 0, 1920, 2200, 1080, 1125,  74250 },
    {  75, 0, 1920, 2640, 1080, 1125, 148500 },
    {  76, 0, 1920, 2200, 1080, 1125, 148500 },
    {  77, 0, 1920, 2640, 1080, 1125, 297000 },
    {  78, 0, 1920, 2200, 1080, 1125, 297000 },
    {  79, 0, 1680, 3300,  720,  750,  59400 },
    {  80, 0, 1680, 3168,  720,  750,  59400 },
    {  81, 0, 1680, 2640,  720,  750,  59400 },
    {  82, 0, 1680, 2200,  720,  750,  82500 },
    {  83, 0, 1680, 2200,  720,  750,  99000 },
    {  84, 0, 1680, 2000,  720,  825, 165000 },
    {  85, 0, 1680, 2000,  720,  825, 198000 },
    {  86, 0, 2560, 3750, 1080, 1100,  99000 },
    {  87, 0, 2560, 3200, 1080, 1125,  90000 },
    {  88, 0, 2560, 3520, 1080, 1125, 118800 },
    {  89, 0, 2560, 3300, 1080, 1125, 185625 },
    {  90, 0, 2560, 3000, 1080, 1100, 198000 },
    {  91, 0, 2560, 2970, 1080, 1250, 371250 },
    {  92, 0, 2560, 3300, 1080, 1250, 495000 },
    {  93, 0, 3840, 5500, 2160, 2250, 297000 },
    {  94, 0, 3840, 5280, 2160, 2250, 297000 },
    {  95, 0, 3840, 4400, 2160, 2250, 297000 },
    {  96, 0, 3840, 5280, 2160, 2250, 594000 },
    {  97, 0, 3840, 4400, 2160, 2250, 594000 },
    {  98, 0, 4096, 5500, 2160, 2250, 297000 },
    {  99, 0, 4096, 5280, 2160, 2250, 297000 },
    { 100, 0, 4096, 4400, 2160, 2250, 297000 },
    { 101, 0, 4096, 5280, 2160, 2250, 594000 },
    { 102, 0, 4096, 4400, 2160, 2250, 594000 },
    { 103, 0, 3840, 5500, 2160, 2250, 297000 },
    { 104, 0, 3840, 5280, 2160, 2250, 297000 },
    { 105, 0, 3840, 4400, 2160, 2250, 297000 },
    { 106, 0, 3840, 5280, 2160, 2250, 594000 },
    { 107, 0, 3840, 4400, 2160, 2250, 594000 },
    { 108, 0, 1280, 2500,  720,  750,  90000 },
    { 109, 0, 1280, 2500,  720,  750,  90000 },
    { 110, 0, 1680, 2750,  720,  750,  99000 },
    { 111, 0, 1920, 2750, 1080, 1125, 148500 },
    { 112, 0, 1920, 2750, 1080, 1125, 148500 },
    { 113, 0, 2560, 3750, 1080, 1100, 198000 },
    { 114, 0, 3840, 5500, 2160, 2250, 594000 },
    { 115, 0, 4096, 5500, 2160, 2250, 594000 },
    { 116, 0, 3840, 5500, 2160, 2250, 594000 },
};
// clang-format on
#define HRX_VIC_TIMING_COUNT (sizeof(HrxVicTimings) / sizeof(HrxVicTimings[0]))

static __inline const HRX_VIC_TIMING *HrxVicLookup(uint32_t Vic)
{
    uint32_t i;

    for (i = 0u; i < (uint32_t)HRX_VIC_TIMING_COUNT; i++) {
        if (HrxVicTimings[i].Vic == Vic) {
            return &HrxVicTimings[i];
        }
    }
    return 0;
}

// 测得的像素时钟（kHz）与一档 VIC 的距离：取标称时钟与它的 1000/1001 变体（60 Hz 与 59.94 Hz 一类）两者
// 中较近的一个。变体照 Linux 的 cea_mode_alternate_clock：场率是 6 的倍数时才有；240、480 行的档表里存的
// 是 59.94 Hz，变体乘 1001/1000，其余档乘 1000/1001，四舍五入到 kHz
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4291-4308]。只用于逐行档。
static __inline uint32_t HrxVicClockDistance(const HRX_VIC_TIMING *T, uint32_t MeasuredKhz)
{
    uint64_t total = (uint64_t)T->HTotal * (uint64_t)T->VTotal;
    uint32_t refresh = (total != 0ull) ? (uint32_t)(((uint64_t)T->ClockKhz * 1000ull + total / 2ull) / total) : 0u;
    uint32_t alt = T->ClockKhz;
    uint32_t d1, d2;

    if (refresh != 0u && refresh % 6u == 0u) {
        if (T->VActive == 240u || T->VActive == 480u) {
            alt = (uint32_t)(((uint64_t)T->ClockKhz * 1001ull + 500ull) / 1000ull);
        } else {
            alt = (uint32_t)(((uint64_t)T->ClockKhz * 1000ull + 500ull) / 1001ull);
        }
    }
    d1 = (MeasuredKhz > T->ClockKhz) ? (MeasuredKhz - T->ClockKhz) : (T->ClockKhz - MeasuredKhz);
    d2 = (MeasuredKhz > alt) ? (MeasuredKhz - alt) : (alt - MeasuredKhz);
    return (d1 < d2) ? d1 : d2;
}

// 交叉核对的各项（下标即 HRX_SIG_XCHK 的 Mask 位与 Want、Got 的下标）。Want 是参照值，Got 是被核对的值：
// AVI 与 Audio 信息帧各项以测得的读数（色彩格式、ACR 采样率）或 EDID 为参照，Got 是信息帧写的值（校验和
// 一项的 Got 是模 256 的和）；VIC 各项以 VIC 的标准时序为参照，Got 是测得的时序。
#define HRX_XCHK_AVI_CHECKSUM 0u   // avi.checksum：want 0
#define HRX_XCHK_AVI_Y        1u   // avi.y：want DMA_STATUS11 的色彩格式
#define HRX_XCHK_VIC_WIDTH    2u   // vic.width：want VIC 的有效宽，got 测得的宽（以下四项同此）
#define HRX_XCHK_VIC_HEIGHT   3u   // vic.height
#define HRX_XCHK_VIC_SCAN     4u   // vic.interlaced
#define HRX_XCHK_VIC_HTOTAL   5u   // vic.h_total
#define HRX_XCHK_VIC_VTOTAL   6u   // vic.v_total（只核逐行档）
#define HRX_XCHK_VIC_CLOCK    7u   // vic.pixel_clock_khz：want VIC 的标称时钟，got 测得的时钟（只核逐行档）
#define HRX_XCHK_AUD_RATE     8u   // audio_if.sample_rate：want ACR 求出的采样率
#define HRX_XCHK_AUD_CHANNELS 9u   // audio_if.channels：want 2（EDID 只声明 2 声道）
#define HRX_XCHK_AUD_CODING   10u  // audio_if.coding_type：want 1（PCM）
#define HRX_XCHK_COUNT        11u

// VIC 核对的结论。
#define HRX_VIC_CHECK_DONE         0u  // 核对过（不一致的项见 Mask）
#define HRX_VIC_CHECK_NOT_LOCKED   1u  // 未锁定：时序没有意义，整个交叉核对不做
#define HRX_VIC_CHECK_NO_AVI       2u  // DVI 模式，或 AVI 不能用（缺失、版本不认识、校验和不对）
#define HRX_VIC_CHECK_NO_VIC       3u  // VIC 为 0（不是 CTA 的标准时序）
#define HRX_VIC_CHECK_REPEAT       4u  // 像素重复（PR 不为 0）：测得的宽含不含重复未查到，不核
#define HRX_VIC_CHECK_NOT_IN_TABLE 5u  // VIC 不在 HrxVicTimings 里

typedef struct {
    uint32_t Mismatch;              // 不一致的项数
    uint32_t Mask;                  // bit n = 第 n 项（HRX_XCHK_*）不一致
    uint32_t VicCheck;              // HRX_VIC_CHECK_*
    uint32_t AudioNotPcm;           // 1 = Audio 信息帧的编码类型既不是 PCM 也不是"看码流"
    uint32_t Want[HRX_XCHK_COUNT];  // 各项应有的值（只有 Mask 置位的项有意义）
    uint32_t Got[HRX_XCHK_COUNT];   // 各项读到的值
} HRX_SIG_XCHK;

// 各项的对象与字段名（日志的 {obj field want got} 尾部用）。越界时返回 "unknown"。
static __inline const char *HrxXchkObj(uint32_t Item)
{
    if (Item <= HRX_XCHK_AVI_Y) {
        return "avi";
    }
    if (Item <= HRX_XCHK_VIC_CLOCK) {
        return "vic";
    }
    return (Item < HRX_XCHK_COUNT) ? "audio_if" : "unknown";
}

static __inline const char *HrxXchkField(uint32_t Item)
{
    switch (Item) {
    case HRX_XCHK_AVI_CHECKSUM: return "checksum";
    case HRX_XCHK_AVI_Y:        return "y";
    case HRX_XCHK_VIC_WIDTH:    return "width";
    case HRX_XCHK_VIC_HEIGHT:   return "height";
    case HRX_XCHK_VIC_SCAN:     return "interlaced";
    case HRX_XCHK_VIC_HTOTAL:   return "h_total";
    case HRX_XCHK_VIC_VTOTAL:   return "v_total";
    case HRX_XCHK_VIC_CLOCK:    return "pixel_clock_khz";
    case HRX_XCHK_AUD_RATE:     return "sample_rate";
    case HRX_XCHK_AUD_CHANNELS: return "channels";
    case HRX_XCHK_AUD_CODING:   return "coding_type";
    default:                    return "unknown";
    }
}

static __inline void HrxXchkAdd(HRX_SIG_XCHK *Out, uint32_t Item, uint32_t Want, uint32_t Got)
{
    Out->Mask |= 1u << Item;
    Out->Want[Item] = Want;
    Out->Got[Item] = Got;
    Out->Mismatch++;
}

// 行总长与场总长核对的容差：与标准值相差超过 1% 才算不一致。依据是开发板实测：1280x720p60 信号源（VIC 4，
// 标准行总长 1650）的 DMA_STATUS3 在 1648 与 1652 之间交替（约 0.12%），与 HrxSignalTimingDiff 的锁定后比较
// 用同一个 1%。有效宽高相同的标准时序之间行总长最小的差约 4%（1080p24 与 1080p25 的 2750 与 2640），1% 能
// 判出。Linux 的 cea_mode_alternate_timings 给 VIC 12、13 的场总长多 1 行、27、28 多 2 行
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4310-4343]，分别是 262 的 0.38% 与 312 的 0.64%，
// 也在 1% 以内。
#define HRX_XCHK_TOTAL_TOLERANCE_PCT 1u

static __inline uint32_t HrxXchkTotalOff(uint32_t Standard, uint32_t Measured)
{
    uint32_t delta = (Measured > Standard) ? (Measured - Standard) : (Standard - Measured);

    return ((uint64_t)delta * 100ull > (uint64_t)Standard * HRX_XCHK_TOTAL_TOLERANCE_PCT) ? 1u : 0u;
}

// VIC 与测得时序的核对：有效宽高与扫描方式逐档相等，行总长按上面的容差；逐行档另核场总长（同一容差）与像素
// 时钟。像素时钟不设容差：取有效宽高与总长都相同的各档，测得时钟离 AVI 的 VIC 那一档不是最近（含 1000/1001
// 变体）才算不一致，例如 1080p 的 148.5 MHz 写成 VIC 34（74.25 MHz，30 Hz）。
static __inline void HrxXchkVic(const HRX_SIGNAL *Sig, const HRX_SIGNAL_SOURCE *Src, HRX_SIG_XCHK *Out)
{
    const HRX_VIC_TIMING *t;
    uint32_t measured, best, own, i;

    if (Src->AviVic == 0u) {
        Out->VicCheck = HRX_VIC_CHECK_NO_VIC;
        return;
    }
    if (Src->AviPr != 0u) {
        Out->VicCheck = HRX_VIC_CHECK_REPEAT;
        return;
    }
    t = HrxVicLookup(Src->AviVic);
    if (t == 0) {
        Out->VicCheck = HRX_VIC_CHECK_NOT_IN_TABLE;
        return;
    }
    Out->VicCheck = HRX_VIC_CHECK_DONE;
    if (t->HActive != Sig->Width) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_WIDTH, t->HActive, Sig->Width);
    }
    if (t->VActive != Sig->Height) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_HEIGHT, t->VActive, Sig->Height);
    }
    if (t->Interlaced != Sig->Interlaced) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_SCAN, t->Interlaced, Sig->Interlaced);
    }
    if (HrxXchkTotalOff(t->HTotal, Sig->HTotal) != 0u) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_HTOTAL, t->HTotal, Sig->HTotal);
    }
    if (t->Interlaced != 0u || Sig->Interlaced != 0u) {
        // 隔行时 DMA_STATUS3 的场总长是一场还是一帧未查到，场总长与像素时钟不核。
        return;
    }
    if (HrxXchkTotalOff(t->VTotal, Sig->VTotal) != 0u) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_VTOTAL, t->VTotal, Sig->VTotal);
    }
    measured = (uint32_t)((Sig->PixelClock + 500ull) / 1000ull);
    own = HrxVicClockDistance(t, measured);
    best = own;
    for (i = 0u; i < (uint32_t)HRX_VIC_TIMING_COUNT; i++) {
        const HRX_VIC_TIMING *c = &HrxVicTimings[i];
        uint32_t d;

        if (c->Interlaced != 0u || c->HActive != t->HActive || c->VActive != t->VActive ||
            c->HTotal != t->HTotal || c->VTotal != t->VTotal) {
            continue;
        }
        d = HrxVicClockDistance(c, measured);
        if (d < best) {
            best = d;
        }
    }
    if (own > best) {
        HrxXchkAdd(Out, HRX_XCHK_VIC_CLOCK, t->ClockKhz, measured);
    }
}

// 交叉核对（纯函数）：信号源在信息帧里写的属性与驱动测得的读数逐项比较，不一致的项写进 Mask，调用方据此
// 写一行带 {obj field want got} 的日志（同一项只写第一次）并写进就绪结论。Sig 与 Src 由同一份原始读数
// 解码（HrxSignalDecode 与 HrxSignalSourceDecode），AcrRate 是 ACR 求出的标准采样率（没有时为 0）。
// 次序：未锁定不核；DVI 没有信息帧，不核；AVI 校验和；AVI 能用时 Y 与 DMA_STATUS11 的色彩格式、VIC 与时序；
// Audio 信息帧能解码时编码类型（不是 PCM 即与 EDID 不符，并置 AudioNotPcm）、声道数（多于 EDID 的 2 声道）、
// 采样率（与 ACR 求出的不同）。信息帧里写"看码流"的字段不核。
static __inline void HrxSignalCrossCheck(const HRX_SIGNAL *Sig, const HRX_SIGNAL_SOURCE *Src, uint32_t AcrRate,
                                         HRX_SIG_XCHK *Out)
{
    uint32_t i;

    Out->Mismatch = 0u;
    Out->Mask = 0u;
    Out->AudioNotPcm = 0u;
    for (i = 0u; i < HRX_XCHK_COUNT; i++) {
        Out->Want[i] = 0u;
        Out->Got[i] = 0u;
    }
    Out->VicCheck = HRX_VIC_CHECK_NOT_LOCKED;
    if (Sig->Locked == 0u) {
        return;
    }
    Out->VicCheck = HRX_VIC_CHECK_NO_AVI;
    if (Sig->DviMode != 0u) {
        return;
    }
    if (Src->AviState == HRX_IF_BAD_CHECKSUM) {
        HrxXchkAdd(Out, HRX_XCHK_AVI_CHECKSUM, 0u, Src->AviChecksum);
    }
    if (Src->AviState == HRX_IF_DECODED) {
        if (Src->AviY != Sig->ColorFormat) {
            HrxXchkAdd(Out, HRX_XCHK_AVI_Y, Sig->ColorFormat, Src->AviY);
        }
        HrxXchkVic(Sig, Src, Out);
    }
    if (Src->AudState == HRX_IF_DECODED) {
        if (Src->AudCodingType != HRX_AUD_CODING_STREAM && Src->AudCodingType != HRX_AUD_CODING_PCM) {
            HrxXchkAdd(Out, HRX_XCHK_AUD_CODING, HRX_AUD_CODING_PCM, Src->AudCodingType);
            Out->AudioNotPcm = 1u;
        }
        if (Src->AudChannels > HRX_AUD_EDID_CHANNELS) {
            HrxXchkAdd(Out, HRX_XCHK_AUD_CHANNELS, HRX_AUD_EDID_CHANNELS, Src->AudChannels);
        }
        if (Src->AudSampleRate != 0u && AcrRate != 0u && Src->AudSampleRate != AcrRate) {
            HrxXchkAdd(Out, HRX_XCHK_AUD_RATE, AcrRate, Src->AudSampleRate);
        }
    }
}

// TMDS 时钟为 0 从何时起（毫秒计时）：读数不为 0 时为 0；为 0 而之前没有记下时记下此刻（此刻为 0 时记 1，
// 与"没有记下"区分）。代码 6、7 的结论据它写"TMDS 时钟为 0 持续多久"，区分信号源睡着与锁不上。
static __inline uint32_t HrxTmdsZeroSince(uint32_t Since, uint32_t TmdsFreq, uint32_t NowMs)
{
    if (TmdsFreq != 0u) {
        return 0u;
    }
    if (Since != 0u) {
        return Since;
    }
    return (NowMs != 0u) ? NowMs : 1u;
}

static __inline uint32_t HrxTmdsZeroMs(uint32_t Since, uint32_t NowMs)
{
    return (Since != 0u) ? (uint32_t)(NowMs - Since) : 0u;
}
