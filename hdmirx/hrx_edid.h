// hrx_edid.h：两档 EDID 的生成（纯函数）。
// 文档：HRX-CAP-CTRL-EDID（docs/hdmi-rx/capture/controller/design.md 的
// "HRX-CAP-CTRL-EDID EDID"一节的内容表；详细时序的取值见 [HRX-CAP-CTRL]
// 的"EDID 与 CTA-861"一节）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 纯函数头：不包含内核头，主机单测的共用头 test/hrx/hosttest_hrx.h 直接包含本文件，test/run-hrx.ps1
// 另编译 driver/dispout_edid.c，test/hrx/test_edid.c 用 RkgDispEdidParseEx 解析生成的 EDID 做核对
// （该文件只编译、不修改）；内核侧的写入与回读经 hrx.h 在内核头之后包含。
// 定宽整数照 hdmirx/hrx_regs.h 的准备（用户态 <stdint.h>、内核态编译器内建
// typedef），本文件开头包含它。
// 内容按 [HRX-CAP-CTRL] 的内容表逐项生成：制造商 RKP、名称 ROCK 5T HDMI、EDID 1.3
// 数字输入、首选 1920x1080 60 Hz、第二详细时序 1280x720 60 Hz、范围限制、既定
// 与标准时序、CTA 扩展块（VIC 表、音频、扬声器、HDMI 厂商数据块、视频能力数据块，
// 第 1 档另加 HDMI 论坛厂商数据块）与逐块校验和。每个字节由本文件的表算出，
// 不复制 Linux 驱动的 EDID 字节；内容表没有规定的固定项（生产周、屏幕尺寸、
// gamma、色度等）取常见缺省值，写在各字节的注释里。

#pragma once

#include "hrx_regs.h"   // 定宽整数 typedef（同 hrx_calc.h 的做法）

// 生成的 EDID 长度：2 块共 256 字节（[HRX-CAP-CTRL] 内容表：共 2 块、256 字节）。
#define HRX_EDID_SIZE 256
// 档位数：第 0 档（缺省）与第 1 档。
#define HRX_EDID_PROFILE_COUNT 2

// 每档的差异（[HRX-CAP-CTRL] 内容表中有档位差的各行）。其余项两档相同。
typedef struct {
    const uint8_t *Svd;            // 视频数据块的 SVD 字节（首个是 VIC 16 的 native 编码 128 + 16）
    uint8_t       SvdCount;        // SVD 字节数：第 0 档 15 个，第 1 档另加 97、96 共 17 个
    uint8_t       MaxHorzKhz;      // 范围限制的行频上限（kHz）：68 / 136
    uint8_t       MaxPclk10;       // 范围限制的像素时钟上限（单位 10 MHz）：30 = 300 / 60 = 600
    uint8_t       VsdbTmds5;       // HDMI 厂商数据块的 TMDS 上限（单位 5 MHz）：60 = 300 / 68 = 340
    uint8_t       HasHfVsdb;       // 1 = 另加 HDMI 论坛厂商数据块（仅第 1 档）
} HRX_EDID_PROFILE_SPEC;

// 第 0 档的 VIC 表（[HRX-CAP-CTRL] 内容表"视频数据块（VIC）"行）：16（原生）、31、34、
// 33、32、4、19、2、3、17、18、1、95、94、93。VIC 16 用 SVD 的 native 编码
// （SVD = 128 + VIC），其余按 SVD = VIC 编码。
static const uint8_t HrxEdidSvd0[15] = {
    0x90u, 31u, 34u, 33u, 32u, 4u, 19u, 2u, 3u, 17u, 18u, 1u, 95u, 94u, 93u,
};

// 第 1 档另加 97、96（4K 60 与 4K 50，594 MHz，在论坛块声明的 600 MHz 上限内）。
static const uint8_t HrxEdidSvd1[17] = {
    0x90u, 31u, 34u, 33u, 32u, 4u, 19u, 2u, 3u, 17u, 18u, 1u, 95u, 94u, 93u, 97u, 96u,
};

static const HRX_EDID_PROFILE_SPEC HrxEdidProfiles[HRX_EDID_PROFILE_COUNT] = {
    // 第 0 档（缺省）：行频上限 68 kHz、像素时钟上限 600 MHz 的一半 300 MHz、
    // HDMI 厂商数据块的 TMDS 上限 300 MHz、没有论坛块。
    { HrxEdidSvd0, 15u, 68u, 30u, 60u, 0u },
    // 第 1 档：行频上限 136 kHz、像素时钟上限 600 MHz、HDMI 厂商数据块的 TMDS
    // 上限 340 MHz（[HRX-CAP-CTRL]：该块一字节按 5 MHz 编码的取值）、另加论坛块。
    { HrxEdidSvd1, 17u, 136u, 60u, 68u, 1u },
};

// 一块 128 字节的校验和：前 127 字节之和的补数，使整块 128 字节之和为 0 模 256
// （[HRX-CAP-CTRL] 内容表的脚注）。
static __inline uint8_t HrxEdidChecksum(const uint8_t *Block)
{
    uint32_t Sum = 0u;
    uint32_t i;

    for (i = 0u; i < 127u; i++) {
        Sum += Block[i];
    }
    return (uint8_t)((256u - (Sum & 0xFFu)) & 0xFFu);
}

// 详细时序描述符 1：1920x1080 60 Hz，VIC 16 的时序（[HRX-CAP-CTRL] 的"EDID 与 CTA-861"
// 的表：148.5 MHz，2200x1125）。逐字节按 EDID 1.3 的 DTD 编码，注释写字段与取值。
static __inline void HrxEdidWriteDtd1080(uint8_t *D)
{
    D[0] = 0x02u; D[1] = 0x3Au;        // 像素时钟 14850 x 10 kHz = 148.5 MHz（小端）
    D[2] = 0x80u; D[3] = 0x18u;        // 有效 1920 与消隐 280（2200 - 1920）的低 8 位
    D[4] = 0x71u;                      // 高 4 位：有效 [11:8] = 7、消隐 [11:8] = 1
    D[5] = 0x38u; D[6] = 0x2Du;        // 有效 1080 与消隐 45（1125 - 1080）的低 8 位
    D[7] = 0x40u;                      // 高 4 位：有效 [11:8] = 4、消隐 [11:8] = 0
    D[8] = 0x58u; D[9] = 0x2Cu;        // 行同步前沿 88、宽度 44（起点 2008 与 2052）
    D[10] = 0x45u;                     // 场同步：高 4 位 = 前沿 4、低 4 位 = 宽度 5（1084 与 1089）
    D[11] = 0x00u;                     // 行场前沿与宽度的 [9:8] 都是 0
    D[12] = 0x11u;                     // 屏幕宽高的 [11:8]：480 mm 与 270 mm 都是 1（16:9）
    D[13] = 0xE0u; D[14] = 0x0Eu;      // 屏幕宽 480 mm、高 270 mm 的低 8 位
    D[15] = 0x00u; D[16] = 0x00u;      // 无边界
    D[17] = 0x1Eu;                     // 逐行、非立体声、独立同步、行场同步都是正极性（VIC 16）
}

// 详细时序描述符 2：1280x720 60 Hz，VIC 4 的时序（74.25 MHz，1650x750）。
static __inline void HrxEdidWriteDtd720(uint8_t *D)
{
    D[0] = 0x01u; D[1] = 0x1Du;        // 像素时钟 7425 x 10 kHz = 74.25 MHz
    D[2] = 0x00u; D[3] = 0x72u;        // 有效 1280 与消隐 370（1650 - 1280）的低 8 位
    D[4] = 0x51u;                      // 高 4 位：有效 [11:8] = 5、消隐 [11:8] = 1
    D[5] = 0xD0u; D[6] = 0x1Eu;        // 有效 720 与消隐 30（750 - 720）的低 8 位
    D[7] = 0x20u;                      // 高 4 位：有效 [11:8] = 2、消隐 [11:8] = 0
    D[8] = 0x6Eu; D[9] = 0x28u;        // 行同步前沿 110、宽度 40（起点 1390 与 1430）
    D[10] = 0x55u;                     // 场同步：高 4 位 = 前沿 5、低 4 位 = 宽度 5（725 与 730）
    D[11] = 0x00u;
    D[12] = 0x00u;                     // 屏幕宽高的 [11:8] 都是 0：宽 160 mm、高 90 mm（16:9）
    D[13] = 0xA0u; D[14] = 0x5Au;
    D[15] = 0x00u; D[16] = 0x00u;
    D[17] = 0x1Eu;                     // 独立同步、行场同步都是正极性（VIC 4）
}

// 基础块（第 0 块）。两档只在范围限制描述符的三个字节不同（P->MaxHorzKhz 与
// P->MaxPclk10），其余逐字节相同。
static __inline void HrxEdidFillBlock0(const HRX_EDID_PROFILE_SPEC *P, uint8_t *B)
{
    static const uint8_t Header[8] = { 0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u };
    uint32_t i;

    for (i = 0u; i < 8u; i++) {
        B[i] = Header[i];
    }
    B[8] = 0x49u; B[9] = 0x70u;        // 制造商 ID（5:5:5 大端）：R = 18、K = 11、P = 16（A = 1），0x4970
    B[10] = 0x08u; B[11] = 0x30u;      // 产品码 0x3008（小端；取 HRX0 硬件 ID RKCP3008 的尾号）
    B[12] = 0x00u; B[13] = 0x00u; B[14] = 0x00u; B[15] = 0x00u;   // 序列号 0
    B[16] = 0x00u;                     // 生产周未给出
    B[17] = 36u;                       // 生产年 2026（字节 = 年 - 1990）
    B[18] = 1u; B[19] = 3u;            // EDID 1.3（[HRX-CAP-CTRL] 内容表）
    B[20] = 0x80u;                     // 数字输入（[HRX-CAP-CTRL] 内容表；位深与接口不声明）
    B[21] = 16u; B[22] = 9u;           // 屏幕尺寸 16 x 9 cm（16:9）
    B[23] = 0x78u;                     // gamma 2.20（编码 = (2.20 - 1) x 100）
    B[24] = 0x90u;                     // 特性：bit7 DPMS 待机、bit4 数字接口支持 RGB 4:4:4；bit3 缺省 sRGB = 0，不声明
    // 色度（字节 25..34，EDID 1.3 的布局）：sRGB 三基色与 D65 白点。8 个坐标全部
    // 按 1/1024 编码（0..1023）：字节 25 从高位到低位依次放红 x、红 y、绿 x、绿 y
    // 的最低 2 位，字节 26 从高位到低位依次放蓝 x、蓝 y、白 x、白 y 的最低 2 位；
    // 字节 27..34 依次放红 x、红 y、绿 x、绿 y、蓝 x、蓝 y、白 x、白 y 的高 8 位。
    B[25] = 0xEEu;                     // 低 2 位：红 x 3、红 y 2、绿 x 3、绿 y 2
    B[26] = 0x91u;                     // 低 2 位：蓝 x 2、蓝 y 1、白 x 0、白 y 1
    B[27] = 0xA3u; B[28] = 0x54u;      // 红 x 0.640（655）、红 y 0.330（338）的高 8 位
    B[29] = 0x4Cu; B[30] = 0x99u;      // 绿 x 0.300（307）、绿 y 0.600（614）的高 8 位
    B[31] = 0x26u; B[32] = 0x0Fu;      // 蓝 x 0.150（154）、蓝 y 0.060（61）的高 8 位
    B[33] = 0x50u; B[34] = 0x54u;      // 白 x 0.3125（320）、白 y 0.3292（337）的高 8 位
    B[35] = 0x21u;                     // 既定时序：640x480@60（bit5）、800x600@60（bit0）
    B[36] = 0x08u;                     // 1024x768@60（bit3）
    B[37] = 0x00u;                     // 1280x1024@60 不在既定时序表里，走标准时序
    B[38] = 0x81u; B[39] = 0x40u;      // 标准时序 1：1280x1024@60，4:3
    B[40] = 0xA9u; B[41] = 0xC0u;      // 标准时序 2：1600x900@60，16:9
    for (i = 42u; i <= 52u; i += 2u) {
        B[i] = 0x01u; B[i + 1] = 0x01u;   // 其余 6 个标准时序未用（惯例填 0x01 0x01）
    }
    HrxEdidWriteDtd1080(&B[54]);       // 首选时序（第 1 个详细时序描述符）
    HrxEdidWriteDtd720(&B[72]);        // 第 2 个详细时序描述符（[HRX-CAP-CTRL] 内容表）
    B[90] = 0x00u; B[91] = 0x00u; B[92] = 0x00u; B[93] = 0xFCu; B[94] = 0x00u;
    B[95] = 'R'; B[96] = 'O'; B[97] = 'C'; B[98] = 'K'; B[99] = ' ';
    B[100] = '5'; B[101] = 'T'; B[102] = ' '; B[103] = 'H'; B[104] = 'D';
    B[105] = 'M'; B[106] = 'I';        // 显示器名称描述符（0xFC）：ROCK 5T HDMI，12 字符
    B[107] = 0x0Au;                    // 文本位共 13 字节，以换行结束
    B[108] = 0x00u; B[109] = 0x00u; B[110] = 0x00u; B[111] = 0xFDu; B[112] = 0x00u;
    B[113] = 24u;                      // 场频下限 24 Hz（两档相同）
    B[114] = 60u;                      // 场频上限 60 Hz
    B[115] = 15u;                      // 行频下限 15 kHz
    B[116] = P->MaxHorzKhz;            // 行频上限：68 / 136 kHz
    B[117] = P->MaxPclk10;             // 像素时钟上限：300 / 600 MHz
    B[118] = 0x00u;                    // 时序类型：缺省 GTF
    for (i = 119u; i <= 125u; i++) {
        B[i] = 0x00u;
    }
    B[126] = 1u;                       // 扩展块数：1（CTA-861）
    B[127] = HrxEdidChecksum(B);
}

// CTA-861 扩展块（第 1 块）。数据块的顺序与偏移固定，test/hrx/test_edid.c 的"edid"节
// 按这里的偏移核对；解析器（driver/dispout_edid.c 与信号源）要求 HDMI 论坛块的
// 载荷不少于 7 字节，两块厂商数据的载荷都取 7 字节。
static __inline void HrxEdidFillBlock1(const HRX_EDID_PROFILE_SPEC *P, uint8_t *B)
{
    uint32_t Off;
    uint32_t i;

    B[0] = 0x02u;                      // 扩展块标签：CTA-861
    B[1] = 0x03u;                      // 修订号 3（有数据块集合）
    Off = 4u;
    B[Off] = (uint8_t)(0x40u | P->SvdCount);   // 视频数据块（标签 2）
    Off++;
    for (i = 0u; i < P->SvdCount; i++) {
        B[Off] = P->Svd[i];
        Off++;
    }
    B[Off] = 0x23u; Off++;             // 音频数据块（标签 1，1 个短描述符）
    B[Off] = 0x09u; Off++;             // LPCM、2 声道（[HRX-CAP-CTRL] 内容表）
    B[Off] = 0x07u; Off++;             // 32、44.1、48 kHz
    B[Off] = 0x07u; Off++;             // LPCM 字长字段 7：16、20、24 位
    B[Off] = 0x83u; Off++;             // 扬声器分配数据块（标签 4，3 字节）
    B[Off] = 0x01u; Off++;             // 左前、右前（bit0），其余 0
    B[Off] = 0x00u; Off++;
    B[Off] = 0x00u; Off++;
    B[Off] = 0x67u; Off++;             // HDMI 厂商数据块（标签 3，载荷 7 字节）
    B[Off] = 0x03u; Off++;
    B[Off] = 0x0Cu; Off++;             // OUI 0x000C03
    B[Off] = 0x00u; Off++;
    B[Off] = 0x10u; Off++;
    B[Off] = 0x00u; Off++;             // 物理地址 1.0.0.0
    B[Off] = 0x00u; Off++;             // 不声明深色（bit4..6 都是 0）
    B[Off] = P->VsdbTmds5; Off++;      // TMDS 上限：300 / 340 MHz（单位 5 MHz）
    if (P->HasHfVsdb != 0u) {
        B[Off] = 0x67u; Off++;         // HDMI 论坛厂商数据块（标签 3，载荷 7 字节）
        B[Off] = 0xD8u; Off++;
        B[Off] = 0x5Du; Off++;         // OUI 0xC45DD8（与 HDMI 厂商数据块一样低字节在前）
        B[Off] = 0xC4u; Off++;
        B[Off] = 0x01u; Off++;         // 版本 1
        B[Off] = 0x78u; Off++;         // TMDS 字符率上限 600 MHz（120 x 5 MHz）
        B[Off] = 0x80u; Off++;         // SCDC_Present = 1（bit7）
        B[Off] = 0x00u; Off++;         // 字节 7（flags2）：不声明 340 MHz 以下扰码
    }
    B[Off] = 0xE2u; Off++;             // 视频能力数据块（标签 7 的扩展块，2 字节）
    B[Off] = 0x00u; Off++;             // 扩展标签 0
    B[Off] = 0xC0u; Off++;             // bit7 QY、bit6 QS：YCC 与 RGB 量化范围都可选
    B[2] = (uint8_t)Off;               // 字节 2：DTD 起点 = 数据块集合的结束偏移
    B[3] = 0x71u;                      // bit6 基本音频、bit5 YCbCr 4:4:4、bit4 YCbCr 4:2:2，
                                       // 低 4 位：1 个原生 DTD（[HRX-CAP-CTRL] 内容表）
    HrxEdidWriteDtd1080(&B[Off]);      // 原生 DTD：首选时序原样一份
    Off += 18u;
    for (i = Off; i < 127u; i++) {
        B[i] = 0x00u;                  // 余下填 0（时钟 0 的 DTD 到此为止）
    }
    B[127] = HrxEdidChecksum(B);
}

// 按档位生成 256 字节的 EDID。Profile 为 0（缺省）或 1；Out 至少 HRX_EDID_SIZE
// 字节。返回 0 = 成功；档位越界或 Out 为空时返回 -1，不写 Out。
static __inline int HrxBuildEdid(uint32_t Profile, uint8_t *Out)
{
    const HRX_EDID_PROFILE_SPEC *P;

    if ((Profile >= HRX_EDID_PROFILE_COUNT) || (Out == 0)) {
        return -1;
    }
    P = &HrxEdidProfiles[Profile];
    HrxEdidFillBlock0(P, Out);
    HrxEdidFillBlock1(P, Out + 128u);
    return 0;
}

// ---- 诊断请求 replug 用的 EDID 变体 ----
// 变体只经诊断请求生效，不写入注册表；设备重启（重新 bring-up）仍按 EdidProfile 生成。
// 变体 0 表示缺省档位（由 HrxBuildEdid(EdidProfile) 生成），1～5 是下面五种。
#define HRX_EDID_VARIANT_DEFAULT 0u  // 缺省：按 EdidProfile 的两档 EDID
#define HRX_EDID_VARIANT_720P    1u  // 首选 1280x720p60（第 1 个 DTD 换成 VIC 4）
#define HRX_EDID_VARIANT_NO_YCBCR 2u // 不声明 YCbCr：CTA 头字节 3 的 4:4:4 / 4:2:2 位清 0
#define HRX_EDID_VARIANT_NO_CTA  3u  // 没有 CTA 扩展块：扩展块数 0、第 1 块全 0（源按 DVI、无音频）
#define HRX_EDID_VARIANT_SAD441  4u  // 音频数据块的采样率只声明 44.1 kHz
#define HRX_EDID_VARIANT_QS0     5u  // 视频能力数据块的 QS 位清 0（YQ 保持 1）
#define HRX_EDID_VARIANT_COUNT   6u

// 一块 128 字节的字节和（模 256 保留低 8 位）：生成之后核对两块各为 0。
static __inline uint32_t HrxEdidBlockSum(const uint8_t *Block)
{
    uint32_t Sum = 0u;
    uint32_t i;

    for (i = 0u; i < 128u; i++) {
        Sum += Block[i];
    }
    return Sum & 0xFFu;
}

// 对生成的 256 字节做一份与 RkgDispEdidParseEx 同口径的最低限度自检（驱动侧不能调用
// driver/dispout_edid.c）：头 8 字节、基础块校验和、扩展块数与 CTA 标签、CTA 校验和，
// 以及第 1 个 DTD 的像素时钟非 0。返回 1 = 通过，0 = 不通过。主机单测用
// RkgDispEdidParseEx 逐项核对生成的变体；诊断出参的 Parse 字段用本函数。
static __inline int HrxEdidParseOk(const uint8_t *Edid)
{
    static const uint8_t Header[8] = { 0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u };
    uint32_t i;

    if (Edid == 0) {
        return 0;
    }
    for (i = 0u; i < 8u; i++) {
        if (Edid[i] != Header[i]) {
            return 0;
        }
    }
    if (HrxEdidBlockSum(&Edid[0]) != 0u) {
        return 0;
    }
    if ((Edid[54] | Edid[55]) == 0u) {
        return 0;
    }
    if (Edid[126] == 0u) {
        return 1;   // 没有扩展块：第 1 块全 0 是"没有 CTA"变体的写法
    }
    if (Edid[126] != 1u || Edid[128] != 0x02u) {
        return 0;   // 256 字节只装得下 1 个 CTA 块
    }
    if (HrxEdidBlockSum(&Edid[128]) != 0u) {
        return 0;
    }
    return 1;
}

// 生成一个 EDID 变体。Variant 为 1～5（HRX_EDID_VARIANT_*）；Out 至少 HRX_EDID_SIZE 字节。
// 五种变体都以第 0 档为底（内容表的两档里变体不区分档位），块的顺序与偏移与
// HrxEdidFillBlock1 相同，只改动下表列出的字节；每块末尾重算校验和，两块之和为 0。
// 返回 0 = 成功；变体越界（含 0，缺省档位不经本函数）或 Out 为空时返回 -1，不写 Out。
static __inline int HrxBuildEdidVariant(uint32_t Variant, uint8_t *Out)
{
    const HRX_EDID_PROFILE_SPEC *P;
    uint32_t i;

    if ((Variant == HRX_EDID_VARIANT_DEFAULT) || (Variant >= HRX_EDID_VARIANT_COUNT) || (Out == 0)) {
        return -1;
    }
    P = &HrxEdidProfiles[0];
    HrxEdidFillBlock0(P, Out);
    if (Variant == HRX_EDID_VARIANT_NO_CTA) {
        // 扩展块数 0：第 1 块写成全 0（和也是 0），解析器与信号源都看不到 CTA 块。
        for (i = 128u; i < HRX_EDID_SIZE; i++) {
            Out[i] = 0u;
        }
        Out[126] = 0u;
        Out[127] = HrxEdidChecksum(Out);
        return 0;
    }
    HrxEdidFillBlock1(P, Out + 128u);
    switch (Variant) {
    case HRX_EDID_VARIANT_720P:
        // 首选 DTD 换成 1280x720p60（74.25 MHz，1650x750）；第 2 个 DTD 保留 1080p 供源
        // 选择。CTA 的原生 DTD 也换成同一份，保证 DTD 起点（CTA 字节 2 = 39）不变。
        HrxEdidWriteDtd720(&Out[54u]);
        HrxEdidWriteDtd1080(&Out[72u]);
        HrxEdidWriteDtd720(&Out[128u + 39u]);
        break;
    case HRX_EDID_VARIANT_NO_YCBCR:
        // CTA 头字节 3：bit6 基本音频、bit5 YCbCr 4:4:4、bit4 YCbCr 4:2:2、低 4 位原生 DTD 数。
        Out[128u + 3u] = (uint8_t)(Out[128u + 3u] & 0xCFu);
        break;
    case HRX_EDID_VARIANT_SAD441:
        // 音频数据块（数据块集合里的第 2 块）的采样率字节：第 0 档固定在相对偏移 22
        // （4 + 1 + 15 字节 SVD + 数据块头与 LPCM 字节）。只留 44.1 kHz（bit1）。
        Out[128u + 22u] = 0x02u;
        break;
    case HRX_EDID_VARIANT_QS0:
        // 视频能力数据块（扩展标签 0）的能力字节：bit7 QY、bit6 QS。清 QS 保留 QY。
        for (i = 4u; i + 2u < 127u; i++) {
            if (Out[128u + i] == 0xE2u && Out[128u + i + 1u] == 0x00u) {
                Out[128u + i + 2u] = (uint8_t)(Out[128u + i + 2u] & 0xBFu);
                break;
            }
        }
        break;
    default:
        break;
    }
    Out[127] = HrxEdidChecksum(Out);
    Out[255] = HrxEdidChecksum(&Out[128u]);
    return 0;
}
