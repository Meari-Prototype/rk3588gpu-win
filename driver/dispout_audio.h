// dispout_audio.h：HDMI 音频——音频时钟再生的 N 与 CTS、通道状态、音频信息帧、打开音频包的判定，以及只读记录的寄存器表。
// 文档：DSP-AUD-PKT、DSP-AUD-ELD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：docs/display/audio/platform.md 的"HDMI 控制器的音频寄存器""音频时钟再生（N 与 CTS）""通道状态"
//   "音频信息帧"四节；docs/display/audio/design.md 的"GPU 内核驱动的接入点"（字符率与打开条件）。
//   外部事实出自 Linux 主线的 dw-hdmi-qp.c 与 dw-hdmi.c、HDMI 规范的 N 与 CTS 推荐表，只取取值与算法，不复制其代码（GPL）。
//
// 为什么纯函数放本头：主机单测 test/run-disp.ps1 只链接固定的几份 .c。本头的函数是常量表与算术，写成
//   static __inline 后驱动与主机单测包含同一个头即可，不必改单测脚本；执行部分在 dispout_audio.c。
//   本头不包含 rk3588gpu.h、ntddk.h，执行入口原型在末尾的 _NTDDK_ 段。
//
// 固定的音频格式：2 声道、48 kHz、16 位 PCM。csaudiork3x 只支持这一档，所以打开条件与取值都按它写；
//   N、CTS 与通道状态的函数仍覆盖 32 kHz、44.1 kHz、48 kHz 三族及其倍率，供单测与以后扩展。
#pragma once

#include "dispout_hdmiqp.h"   // CMU_STATUS 的偏移与三路时钟的 off 位（同一个来源）

#define RKG_DISP_AUDIO_LOG              "disp.audio:"

// 固定格式的采样率。驱动不从音频驱动取得采样率（驱动间接口不带格式）：csaudiork3x 只提供 48 kHz，它的 I2S 分频
// 固定为 BCLK = MCLK ÷ 4、每帧 64 个 BCLK，MCLK 为 12.288 MHz 时 LRCK 正是 48 kHz。配置时另读该口 I2S 的 MCLK
// 选择器写进日志（见下面"配置时核对 I2S 的 MCLK"一节），供上板核对这一前提。
#define RKG_DISP_AUDIO_FS_HZ            48000u

// ---- 控制器里的音频寄存器偏移 -------------------------------------------------------------------------------------
// 偏移取自 platform.md 的"HDMI 控制器的音频寄存器"表，全部小于 0x1000，在控制器窗的第一页内。
// 0x040（GLOBAL_SWRESET_REQUEST）读会挂住总线，本模块不定义它的偏移，只读记录清单里也没有它。
// 0x82C（AUDIO_INTERFACE_CONTROL0）是只写寄存器，读引发总线错误、整机复位，只读记录清单里也没有它。
#define RKG_DISP_AUDIO_REG_SWDISABLE          0x044u   // GLOBAL_SWDISABLE；bit10 = 1 关闭音频数据通路
#define RKG_DISP_AUDIO_REG_INTERFACE_CONFIG0  0x820u   // AUDIO_INTERFACE_CONFIG0
#define RKG_DISP_AUDIO_REG_INTERFACE_CTRL0    0x82Cu   // AUDIO_INTERFACE_CONTROL0；只写；bit0 清音频 FIFO
#define RKG_DISP_AUDIO_REG_PKT_EN             0xAA8u   // PKTSCHED_PKT_EN
#define RKG_DISP_AUDIO_REG_AUDI_CONTENTS0     0xC20u   // PKT_AUDI_CONTENTS0..2（+0xC24、+0xC28）
#define RKG_DISP_AUDIO_REG_CTRL0              0xE20u   // AUDPKT_CONTROL0
#define RKG_DISP_AUDIO_REG_ACR_CTRL0          0xE40u   // AUDPKT_ACR_CONTROL0；[19:0] = N
#define RKG_DISP_AUDIO_REG_ACR_CTRL1          0xE44u   // AUDPKT_ACR_CONTROL1；bit1 = 1 时用 [23:4] 的 CTS
#define RKG_DISP_AUDIO_REG_CHSTATUS_OVR0      0xE60u   // AUDPKT_CHSTATUS_OVR0；通道状态字节 0、1
#define RKG_DISP_AUDIO_REG_CHSTATUS_OVR1      0xE64u   // AUDPKT_CHSTATUS_OVR1；字节 3～6，字节 3 在最低 8 位

// CMU_STATUS 的 bit7：音频时钟关（bit1、bit3、bit5 是视频的三路，定义在 dispout_hdmiqp.h）。
#define RKG_DISP_AUDIO_CMU_AUDCLK_OFF         (1u << 7)

// GLOBAL_SWDISABLE 与 PKTSCHED_PKT_EN 的位（配置顺序用）。
#define RKG_DISP_AUDIO_SWDISABLE_AUDIO        (1u << 10)   // 1 = 关闭音频数据通路
#define RKG_DISP_AUDIO_PKTEN_ACR              (1u << 1)    // ACR 包
#define RKG_DISP_AUDIO_PKTEN_AUDS             (1u << 2)    // 音频采样包
#define RKG_DISP_AUDIO_PKTEN_AMD              (1u << 8)    // 音频元数据包
#define RKG_DISP_AUDIO_PKTEN_AUDI             (1u << 15)   // 音频信息帧

// ---- 只读记录用的寄存器表 -----------------------------------------------------------------------------------------
// 清单与 platform.md 的表相同，去掉 0x040 与 0x82C 两项。第二个口第一次点亮且时钟守卫通过时，
// 按这个次序逐项读取并写日志。两项都是只写寄存器，不在表内：
//   0x040（GLOBAL_SWRESET_REQUEST）读会挂住总线；
//   0x82C（AUDIO_INTERFACE_CONTROL0）读引发总线错误，整机以 0x124 复位。
// GLOBAL_SWDISABLE 的 bit10 初值与可读性、音频时钟状态都还没有开发板实测取值。
typedef struct _RKG_DISP_AUDIO_REG {
  uint32_t    Off;
  const char *Name;
} RKG_DISP_AUDIO_REG, *PRKG_DISP_AUDIO_REG;

static const RKG_DISP_AUDIO_REG RkgDispAudioRegs[] = {
    { RKG_DISP_AUDIO_REG_SWDISABLE,         "global_swdisable" },
    { RKG_DISP_HDMIQP_CMU_STATUS,           "cmu_status" },
    { RKG_DISP_AUDIO_REG_INTERFACE_CONFIG0, "audio_interface_config0" },
    { RKG_DISP_AUDIO_REG_PKT_EN,            "pktsched_pkt_en" },
    { RKG_DISP_AUDIO_REG_AUDI_CONTENTS0,    "pkt_audi_contents0" },
    { RKG_DISP_AUDIO_REG_AUDI_CONTENTS0 + 4u, "pkt_audi_contents1" },
    { RKG_DISP_AUDIO_REG_AUDI_CONTENTS0 + 8u, "pkt_audi_contents2" },
    { RKG_DISP_AUDIO_REG_CTRL0,             "audpkt_control0" },
    { RKG_DISP_AUDIO_REG_ACR_CTRL0,         "audpkt_acr_control0" },
    { RKG_DISP_AUDIO_REG_ACR_CTRL1,         "audpkt_acr_control1" },
    { RKG_DISP_AUDIO_REG_CHSTATUS_OVR0,     "audpkt_chstatus_ovr0" },
    { RKG_DISP_AUDIO_REG_CHSTATUS_OVR1,     "audpkt_chstatus_ovr1" },
};
#define RKG_DISP_AUDIO_COUNT(A)  (sizeof(A) / sizeof((A)[0]))

// 这个偏移在只读记录清单里吗（单测核对 0x040 与 0x82C 都不在清单里）。
static __inline uint32_t
RkgDispAudioRegListed (uint32_t Off)
{
  uint32_t I;

  for (I = 0; I < (uint32_t)RKG_DISP_AUDIO_COUNT(RkgDispAudioRegs); I++) {
    if (RkgDispAudioRegs[I].Off == Off) {
      return 1u;
    }
  }
  return 0u;
}

// ---- 只读记录的音频时钟前提 -----------------------------------------------------------------------
// 0x82c 的读在旧表启动时触发异步总线错误。Linux 把 hdmi1 的 aud 时钟接到 MCLK_I2S6_8CH_TX，
// 所以读清单前同时核对 CMU 的 aud 状态和这条 MCLK 链。CRU 的选择器、门控与复位页在任何状态都可读。
// 选择器只接受测试表 _INI 的配置：AUPLL 经 1/64 小数分频得到 12.288 MHz；不在驱动里补写时钟。
#define RKG_DISP_AUDIO_CRU_SEL_CON(n)       (0x300u + 4u * (n))
#define RKG_DISP_AUDIO_CRU_RESET_CON(n)     (0xA00u + 4u * (n))
#define RKG_DISP_AUDIO_SEL144_OFF           RKG_DISP_AUDIO_CRU_SEL_CON(144)
#define RKG_DISP_AUDIO_FRAC145_OFF          RKG_DISP_AUDIO_CRU_SEL_CON(145)
#define RKG_DISP_AUDIO_SEL146_OFF           RKG_DISP_AUDIO_CRU_SEL_CON(146)
#define RKG_DISP_AUDIO_GATE62_OFF           RKG_DISP_CRU_GATE_CON(62)
#define RKG_DISP_AUDIO_RESET62_OFF          RKG_DISP_AUDIO_CRU_RESET_CON(62)
#define RKG_DISP_AUDIO_SEL144_MASK          0x01F8u  // bit8 源选 AUPLL，[7:3] 源分频值 0
#define RKG_DISP_AUDIO_SEL144_WANT          0x0100u
#define RKG_DISP_AUDIO_FRAC145_WANT         0x00010040u  // 分子 1、分母 64
#define RKG_DISP_AUDIO_SEL146_MASK          0x0003u
#define RKG_DISP_AUDIO_SEL146_WANT          0x0001u  // TX MCLK 选小数分频
#define RKG_DISP_AUDIO_GATE62_MASK          0xE000u  // I2S6 TX 源、小数分频、MCLK，0 = 门开
#define RKG_DISP_AUDIO_RESET62_MASK         0x8000u  // I2S6 TX MCLK，0 = 解复位

#define RKG_DISP_AUDIO_DUMP_OK              0u
#define RKG_DISP_AUDIO_DUMP_CMU             1u
#define RKG_DISP_AUDIO_DUMP_GATE            2u
#define RKG_DISP_AUDIO_DUMP_RESET           3u
#define RKG_DISP_AUDIO_DUMP_SEL144          4u
#define RKG_DISP_AUDIO_DUMP_FRAC145         5u
#define RKG_DISP_AUDIO_DUMP_SEL146          6u
#define RKG_DISP_AUDIO_DUMP_PARAM           7u
#define RKG_DISP_AUDIO_DUMP_COUNT           8u

typedef struct _RKG_DISP_AUDIO_DUMP_STATE {
  uint32_t CmuStatus;
  uint32_t Sel144;
  uint32_t Frac145;
  uint32_t Sel146;
  uint32_t Gate62;
  uint32_t Reset62;
} RKG_DISP_AUDIO_DUMP_STATE, *PRKG_DISP_AUDIO_DUMP_STATE;

static __inline uint32_t
RkgDispAudioDumpGate (const RKG_DISP_AUDIO_DUMP_STATE *S)
{
  if (S == NULL) {
    return RKG_DISP_AUDIO_DUMP_PARAM;
  }
  if ((S->CmuStatus & RKG_DISP_AUDIO_CMU_AUDCLK_OFF) != 0u) {
    return RKG_DISP_AUDIO_DUMP_CMU;
  }
  if ((S->Gate62 & RKG_DISP_AUDIO_GATE62_MASK) != 0u) {
    return RKG_DISP_AUDIO_DUMP_GATE;
  }
  if ((S->Reset62 & RKG_DISP_AUDIO_RESET62_MASK) != 0u) {
    return RKG_DISP_AUDIO_DUMP_RESET;
  }
  if ((S->Sel144 & RKG_DISP_AUDIO_SEL144_MASK) != RKG_DISP_AUDIO_SEL144_WANT) {
    return RKG_DISP_AUDIO_DUMP_SEL144;
  }
  if (S->Frac145 != RKG_DISP_AUDIO_FRAC145_WANT) {
    return RKG_DISP_AUDIO_DUMP_FRAC145;
  }
  if ((S->Sel146 & RKG_DISP_AUDIO_SEL146_MASK) != RKG_DISP_AUDIO_SEL146_WANT) {
    return RKG_DISP_AUDIO_DUMP_SEL146;
  }
  return RKG_DISP_AUDIO_DUMP_OK;
}

static __inline const char *
RkgDispAudioDumpName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_AUDIO_DUMP_OK:
      return "ok";
    case RKG_DISP_AUDIO_DUMP_CMU:
      return "cmu_status has the audio clock off bit set";
    case RKG_DISP_AUDIO_DUMP_GATE:
      return "clkgate_con62 has an i2s6 tx clock gate closed";
    case RKG_DISP_AUDIO_DUMP_RESET:
      return "softrst_con62 holds i2s6 tx mclk in reset";
    case RKG_DISP_AUDIO_DUMP_SEL144:
      return "clksel_con144 does not select aupll with integer divisor 1";
    case RKG_DISP_AUDIO_DUMP_FRAC145:
      return "clksel_con145 is not fractional divisor 1/64";
    case RKG_DISP_AUDIO_DUMP_SEL146:
      return "clksel_con146 does not select the fractional divider";
    case RKG_DISP_AUDIO_DUMP_PARAM:
      return "bad parameter";
    default:
      return "unknown";
  }
}

// ---- 跳过行与首行 -------------------------------------------------------------------------------------------------
// 时钟守卫不是 OK 时写这一句，不读任何音频寄存器。原因文本由 RkgDispAudioDumpName 给出。
#define RKG_DISP_AUDIO_DUMP_SKIP_FMT \
  RKG_DISP_AUDIO_LOG " port 1 first lightup: skip audio register dump: %s " \
  "(cmu_status 0x%08x, clksel_con144 0x%08x, clksel_con145 0x%08x, clksel_con146 0x%08x, " \
  "clkgate_con62 0x%08x, softrst_con62 0x%08x); no audio register was read"

// 整组读取之前写这一行并落盘；读取本身若使整机复位，文件里留着这一行。
#define RKG_DISP_AUDIO_DUMP_INTRO_FMT \
  RKG_DISP_AUDIO_LOG " port 1 first lightup: read 12 selected audio registers once before any audio write " \
  "(no register is written; 0x040 and 0x82c are never read)"

// 每项的读数行。
#define RKG_DISP_AUDIO_DUMP_VALUE_FMT \
  RKG_DISP_AUDIO_LOG " port 1 0x%03x %s = 0x%08x"

// 时钟守卫通过时按表的次序读全部 12 项。返回项数；OutIdx 为空时只返回个数。
// 守卫不是 OK 时返回 0：一项都不读。
static __inline uint32_t
RkgDispAudioDumpList (uint32_t GateReason, uint32_t *OutIdx)
{
  uint32_t I;
  uint32_t N = (GateReason == RKG_DISP_AUDIO_DUMP_OK) ? (uint32_t)RKG_DISP_AUDIO_COUNT(RkgDispAudioRegs) : 0u;

  if (OutIdx != NULL) {
    for (I = 0; I < N; I++) {
      OutIdx[I] = I;
    }
  }
  return N;
}

// ---- 配置时核对 I2S 的 MCLK --------------------------------------------------------------------------------------
// 每次写完音频寄存器后，只读该口 I2S 的三个 MCLK 选择器写进结论之后的那一行：N 与 CTS 都按 48 kHz 算，48 kHz 的前提
// 是 MCLK = 12.288 MHz（AUPLL 786.432 MHz 不分频、小数分频 1/64、MCLK 选小数分频，与测试 ACPI 表的 _INI 相同）。
// 不满足时仍按 48 kHz 配置，只在日志里写明这一口的流采样率无法由 MCLK 确认。CRU 页在任何时钟状态下都可读。
//   第一个口（I2S5_8CH）：CLKSEL_CON140 的 bit10 与 [9:5]（& 0x07E0 == 0x0400）、CLKSEL_CON141、CLKSEL_CON142 [1:0]；
//   第二个口（I2S6_8CH）：CLKSEL_CON144 的 bit8 与 [7:3]（& 0x01F8 == 0x0100）、CLKSEL_CON145、CLKSEL_CON146 [1:0]。
#define RKG_DISP_AUDIO_MCLK_OK        0u   // 12.288 MHz 的链：I2S 的 LRCK 是 48 kHz
#define RKG_DISP_AUDIO_MCLK_SRC       1u   // 源选择器不是 AUPLL，或源分频不是 1
#define RKG_DISP_AUDIO_MCLK_FRAC      2u   // 小数分频不是 1/64
#define RKG_DISP_AUDIO_MCLK_MUX       3u   // MCLK 选择器不是小数分频
#define RKG_DISP_AUDIO_MCLK_UNMAPPED  4u   // CRU 映射失败，没有读到
#define RKG_DISP_AUDIO_MCLK_PARAM     5u   // 口号越界
#define RKG_DISP_AUDIO_MCLK_COUNT     6u

typedef struct _RKG_DISP_AUDIO_MCLK_REGS {
  uint32_t I2sIndex;  // 日志里的 I2S 编号（5 或 6）
  uint32_t SelOff;    // 源选择器与源分频
  uint32_t SelMask;
  uint32_t SelWant;
  uint32_t FracOff;   // 小数分频，整字比较
  uint32_t MuxOff;    // MCLK 选择器，[1:0] 比较
} RKG_DISP_AUDIO_MCLK_REGS;

// 表按 HDMI 口号定长（RKG_DISP_PORT_COUNT），不随消息的口数变长：目标 2（DP0）的音频走 I2S4，它的 MCLK 由测试
//   ACPI 表的 _INI 设成 12.288 MHz（docs/usbc-dp/output/audio/platform.md），本表没有它的项，RkgDispAudioMclkCheck
//   对口号 2 回参数错误（调用方只在配置两个 HDMI 口的音频时读这一处）。
static const RKG_DISP_AUDIO_MCLK_REGS RkgDispAudioMclkRegs[RKG_DISP_PORT_COUNT] = {
    { 5u, RKG_DISP_AUDIO_CRU_SEL_CON(140), 0x07E0u, 0x0400u, RKG_DISP_AUDIO_CRU_SEL_CON(141),
      RKG_DISP_AUDIO_CRU_SEL_CON(142) },
    { 6u, RKG_DISP_AUDIO_SEL144_OFF, RKG_DISP_AUDIO_SEL144_MASK, RKG_DISP_AUDIO_SEL144_WANT, RKG_DISP_AUDIO_FRAC145_OFF,
      RKG_DISP_AUDIO_SEL146_OFF },
};

// 判序：口号 → 源选择器 → 小数分频 → MCLK 选择器。纯函数，三个值由调用方读好传入。口号只认两个 HDMI 口。
static __inline uint32_t
RkgDispAudioMclkCheck (uint32_t Port, uint32_t Sel, uint32_t Frac, uint32_t Mux)
{
  const RKG_DISP_AUDIO_MCLK_REGS *R;

  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_AUDIO_MCLK_PARAM;
  }
  R = &RkgDispAudioMclkRegs[Port];
  if ((Sel & R->SelMask) != R->SelWant) {
    return RKG_DISP_AUDIO_MCLK_SRC;
  }
  if (Frac != RKG_DISP_AUDIO_FRAC145_WANT) {
    return RKG_DISP_AUDIO_MCLK_FRAC;
  }
  if ((Mux & RKG_DISP_AUDIO_SEL146_MASK) != RKG_DISP_AUDIO_SEL146_WANT) {
    return RKG_DISP_AUDIO_MCLK_MUX;
  }
  return RKG_DISP_AUDIO_MCLK_OK;
}

static __inline const char *
RkgDispAudioMclkName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_AUDIO_MCLK_OK:
      return "aupll / 1 / 64 = 12.288 mhz = 256 x 48000 hz, the i2s stream is 48000 hz";
    case RKG_DISP_AUDIO_MCLK_SRC:
      return "the source is not aupll with divisor 1, the i2s rate is not confirmed";
    case RKG_DISP_AUDIO_MCLK_FRAC:
      return "the fractional divider is not 1/64, the i2s rate is not confirmed";
    case RKG_DISP_AUDIO_MCLK_MUX:
      return "mclk does not select the fractional divider, the i2s rate is not confirmed";
    case RKG_DISP_AUDIO_MCLK_UNMAPPED:
      return "cru 0xfd7c0000 cannot be mapped read-only, the i2s rate is not confirmed";
    case RKG_DISP_AUDIO_MCLK_PARAM:
      return "bad parameter";
    default:
      return "unknown";
  }
}


// ---- 音频时钟再生：N 与 CTS ---------------------------------------------------------------------------------------
// 显示器按 128 × fs = f_TMDS × N ÷ CTS 恢复采样率。字符率用 kHz（链路计划的单位），采样率用 Hz。取法见 platform.md
// 的"音频时钟再生（N 与 CTS）"一节，分两种：
//   1. 字符率是 HDMI 规范推荐表里的一档：N 与 CTS 都取表中的推荐值，CTS 固定写入（AUDPKT_ACR_CONTROL1 bit1 = 1）。
//      表中只有一格的 CTS 不是整数（74.25/1.001 MHz 的 32 kHz，规范写 210937～210938），那一格由控制器测量。
//   2. 表外的字符率：N 按主线的算式选（在 128 × fs ÷ 1500 到 128 × fs ÷ 300 之间取 f_TMDS × N 除以 128 × fs 余数
//      最小者，余数相同时取最接近 128 × fs ÷ 1000 者），另加一条上限：CTS = f_TMDS × N ÷ (128 × fs) 不超过 20 位。
//      余数为 0 时 CTS 是整数，固定写入；余数不为 0 时这一组 N 与字符率没有整数 CTS，由控制器测量。
// 为什么能固定就固定：TMDS 字符时钟（HDPTX PHY 的锁相环）与音频 MCLK（AUPLL）都由 24 MHz 晶振倍频，比值不变，
//   规范对这种同源时钟给的 CTS 就是常数；开发板上固定写入的 74.25 与 148.5 MHz 两档播放没有杂音，交给控制器测量的
//   594 MHz 一档播放带杂音（本项目的 MCLK 是 256 × fs，Linux 两份驱动都是 128 × fs）。
// N 与 CTS 都是 20 位字段（AUDPKT_ACR_CONTROL0 [19:0]、AUDPKT_ACR_CONTROL1 [23:4]）。
#define RKG_DISP_AUDIO_ACR_FIELD_MAX   0x000FFFFFu

#define RKG_DISP_AUDIO_ACR_OK          0u
#define RKG_DISP_AUDIO_ACR_CHAR_ZERO   1u   // 字符率为 0：这一口还没有链路
#define RKG_DISP_AUDIO_ACR_RATE        2u   // 采样率不在 32 / 44.1 / 48 kHz 三族之内
#define RKG_DISP_AUDIO_ACR_PARAM       3u   // Out 为空指针
#define RKG_DISP_AUDIO_ACR_RANGE       4u   // 字符率过高：任何合规的 N 都使 CTS 超过 20 位
#define RKG_DISP_AUDIO_ACR_COUNT       5u

// N 与 CTS 依据什么得出（日志写出它，上板可据此对表）。
#define RKG_DISP_AUDIO_ACR_BASIS_SPEC          0u   // 规范推荐表的一档：N 与 CTS 取推荐值，CTS 固定写入
#define RKG_DISP_AUDIO_ACR_BASIS_SPEC_MEASURE  1u   // 规范推荐表的一档，但推荐的 CTS 不是整数：由控制器测量
#define RKG_DISP_AUDIO_ACR_BASIS_EXACT         2u   // 表外：N 按算式选，CTS 恰为整数，固定写入
#define RKG_DISP_AUDIO_ACR_BASIS_MEASURE       3u   // 表外：20 位之内没有整数 CTS，由控制器测量
#define RKG_DISP_AUDIO_ACR_BASIS_COUNT         4u

typedef struct _RKG_DISP_AUDIO_ACR {
  uint32_t N;         // ACR 的 N
  uint32_t Cts;       // 写进 AUDPKT_ACR_CONTROL1 [23:4] 的 CTS；0 = 不覆盖，由控制器测量
  uint32_t Dynamic;   // 1 = 字符率不在规范推荐表内，N 按算式求出
  uint32_t Basis;     // RKG_DISP_AUDIO_ACR_BASIS_*
  uint32_t CtsFloor;  // 字符率（Hz）× N ÷ (128 × fs) 的整数部分（日志用）
  uint32_t CtsRem;    // 上式的余数；0 = 按标称字符率算 CTS 恰为整数（日志用）
} RKG_DISP_AUDIO_ACR, *PRKG_DISP_AUDIO_ACR;

// HDMI 规范的推荐表：字符率（kHz）与 32 kHz、44.1 kHz、48 kHz 三族各自的推荐 N 与 CTS。CTS 为 0 的格表示规范推荐的
// CTS 不是整数。1/1.001 倍与 1.001 倍的档按 Linux 的写法以 kHz 取整作键（25 175、27 027、54 054、74 176、
// 148 352、296 703、593 407），它们的 CTS 按真实的 1000/1001 倍时钟计算，都是整数。88.2 / 176.4 与 96 / 192 kHz
// 用 44.1 与 48 kHz 的 N 乘 2 或 4，CTS 不变（规范与主线都如此）。每格都满足 f × N = CTS × 128 × fs，单测逐格核对。
// 依据：Linux 主线 dw-hdmi.c 的 hdmi_compute_n 与 dw-hdmi-qp.c 的 common_tmds_cts_table（规范推荐值），297 与
// 594 MHz 两档及其 1/1.001 倍是 HDMI 1.4b 与 2.0 推荐表的取值（platform.md 写明出处与推断）。
// 与主线 dw-hdmi-qp.c 的 common_tmds_n_table 不同处：594 MHz 的 48 kHz 主线取 10240（CTS 990 000），规范推荐 6144
// （CTS 594 000）；297 与 594 MHz 的 32 kHz 主线取 3073，计算的 CTS 不是整数，规范推荐 3072。
typedef struct _RKG_DISP_AUDIO_SPEC_ACR {
  uint32_t TmdsKhz;
  uint32_t N32;
  uint32_t Cts32;
  uint32_t N44;
  uint32_t Cts44;
  uint32_t N48;
  uint32_t Cts48;
} RKG_DISP_AUDIO_SPEC_ACR;

static const RKG_DISP_AUDIO_SPEC_ACR RkgDispAudioSpecAcr[] = {
    //  kHz        32 kHz            44.1 kHz          48 kHz
    { 25175u,   4576u, 28125u,    7007u, 31250u,    6864u, 28125u },    // 25.2/1.001 MHz
    { 25200u,   4096u, 25200u,    6272u, 28000u,    6144u, 25200u },
    { 27000u,   4096u, 27000u,    6272u, 30000u,    6144u, 27000u },
    { 27027u,   4096u, 27027u,    6272u, 30030u,    6144u, 27027u },    // 27 × 1.001 MHz
    { 54000u,   4096u, 54000u,    6272u, 60000u,    6144u, 54000u },
    { 54054u,   4096u, 54054u,    6272u, 60060u,    6144u, 54054u },    // 54 × 1.001 MHz
    { 74176u,  11648u, 0u,       17836u, 234375u,  11648u, 140625u },   // 74.25/1.001 MHz；32 kHz 的 CTS 是 210937.5
    { 74250u,   4096u, 74250u,    6272u, 82500u,    6144u, 74250u },
    { 148352u, 11648u, 421875u,   8918u, 234375u,   5824u, 140625u },   // 148.5/1.001 MHz
    { 148500u,  4096u, 148500u,   6272u, 165000u,   6144u, 148500u },
    { 296703u,  5824u, 421875u,   4459u, 234375u,   5824u, 281250u },   // 297/1.001 MHz
    { 297000u,  3072u, 222750u,   4704u, 247500u,   5120u, 247500u },
    { 593407u,  5824u, 843750u,   8918u, 937500u,   5824u, 562500u },   // 594/1.001 MHz
    { 594000u,  3072u, 445500u,   9408u, 990000u,   6144u, 594000u },
};

// 主线的算式选 N（字符率不在规范推荐表内时用）。ClkHz 与 Freq 都是 Hz；返回值落在
// [128 × fs ÷ 1500, 128 × fs ÷ 300] 之内，且 ClkHz × N ÷ (128 × fs) 不超过 20 位：N 再大时 CTS（无论固定写入
// 还是由控制器测量）装不进 AUDPKT_ACR_CONTROL1 的 [23:4]。例如 593 410 kHz、44.1 kHz 时余数为 0 的 N 是 14112，
// CTS 1 483 525 超过 20 位，因此不取。没有满足两条的 N 时返回 0。
static __inline uint32_t
RkgDispAudioComputeN (uint64_t ClkHz, uint32_t Freq)
{
  uint64_t Rate = (uint64_t)128u * Freq;
  uint32_t MinN = (uint32_t)((Rate + 1499u) / 1500u);
  uint32_t MaxN = (uint32_t)(Rate / 300u);
  uint32_t IdealN = (uint32_t)(Rate / 1000u);
  uint64_t CapN;
  uint32_t BestN = 0;
  uint32_t BestDist = IdealN;
  uint64_t BestDiff = ~(uint64_t)0;
  uint32_t N;

  if (ClkHz == 0u || Rate == 0u) {
    return 0u;
  }
  CapN = ((uint64_t)RKG_DISP_AUDIO_ACR_FIELD_MAX * Rate) / ClkHz;
  if (CapN < (uint64_t)MaxN) {
    MaxN = (uint32_t)CapN;
  }
  if (MaxN < MinN) {
    return 0u;
  }
  if (IdealN >= MinN && IdealN <= MaxN && (ClkHz * IdealN) % Rate == 0u) {
    return IdealN;
  }
  for (N = MinN; N <= MaxN; N++) {
    uint64_t Diff = (ClkHz * N) % Rate;
    uint32_t Dist = (N > IdealN) ? (N - IdealN) : (IdealN - N);

    if (Diff < BestDiff || (Diff == BestDiff && Dist < BestDist)) {
      BestN = N;
      BestDiff = Diff;
      BestDist = (BestN > IdealN) ? (BestN - IdealN) : (IdealN - BestN);
    }
    if (BestDiff == 0u && ((N > IdealN ? N - IdealN : IdealN - N) > BestDist)) {
      break;
    }
  }
  return BestN;
}

// 按字符率与采样率算 N 与 CTS。采样率只接受 32000、44100 与 48000 及 44.1 / 48 kHz 的 2 倍、4 倍。
// 结果的 N 与 CTS 都不超过 20 位。拒绝时 Out 清零，返回值是上面的拒因。
static __inline uint32_t
RkgDispAudioAcr (uint32_t CharRateKhz, uint32_t SampleRateHz, RKG_DISP_AUDIO_ACR *Out)
{
  const RKG_DISP_AUDIO_SPEC_ACR *Row = NULL;
  uint64_t ClkHz;
  uint64_t Rate;
  uint64_t Prod;
  uint32_t I;
  uint32_t Mult = 1u;
  uint32_t Family = 3u;   // 0 = 32 kHz、1 = 44.1 kHz、2 = 48 kHz、3 = 不在三族

  if (Out == NULL) {
    return RKG_DISP_AUDIO_ACR_PARAM;
  }
  Out->N = 0;
  Out->Cts = 0;
  Out->Dynamic = 0;
  Out->Basis = 0;
  Out->CtsFloor = 0;
  Out->CtsRem = 0;
  if (CharRateKhz == 0u) {
    return RKG_DISP_AUDIO_ACR_CHAR_ZERO;
  }
  if (SampleRateHz == 32000u) {
    Family = 0u;
  } else if (SampleRateHz == 44100u || SampleRateHz == 88200u || SampleRateHz == 176400u) {
    Family = 1u;
    Mult = SampleRateHz / 44100u;
  } else if (SampleRateHz == 48000u || SampleRateHz == 96000u || SampleRateHz == 192000u) {
    Family = 2u;
    Mult = SampleRateHz / 48000u;
  } else {
    return RKG_DISP_AUDIO_ACR_RATE;
  }

  ClkHz = (uint64_t)CharRateKhz * 1000u;
  Rate = (uint64_t)128u * SampleRateHz;
  for (I = 0; I < (uint32_t)RKG_DISP_AUDIO_COUNT(RkgDispAudioSpecAcr); I++) {
    if (RkgDispAudioSpecAcr[I].TmdsKhz == CharRateKhz) {
      Row = &RkgDispAudioSpecAcr[I];
      break;
    }
  }
  if (Row != NULL) {
    Out->N = Mult * ((Family == 0u) ? Row->N32 : (Family == 1u) ? Row->N44 : Row->N48);
    Out->Cts = (Family == 0u) ? Row->Cts32 : (Family == 1u) ? Row->Cts44 : Row->Cts48;
    Out->Basis = (Out->Cts != 0u) ? RKG_DISP_AUDIO_ACR_BASIS_SPEC : RKG_DISP_AUDIO_ACR_BASIS_SPEC_MEASURE;
  } else {
    Out->N = RkgDispAudioComputeN(ClkHz, SampleRateHz);
    Out->Dynamic = 1u;
    if (Out->N == 0u) {
      Out->Dynamic = 0u;
      return RKG_DISP_AUDIO_ACR_RANGE;
    }
  }
  // 按标称字符率算一次 CTS 的整数部分与余数：表外据此决定固定还是测量，表内只写进日志供对照
  // （1/1.001 倍的档以 kHz 取整作键，按键计算的余数不为 0，规范值按真实时钟计算）。
  Prod = ClkHz * Out->N;
  Out->CtsFloor = (uint32_t)(Prod / Rate);
  Out->CtsRem = (uint32_t)(Prod % Rate);
  if (Row == NULL) {
    if (Out->CtsRem == 0u && Out->CtsFloor != 0u && Out->CtsFloor <= RKG_DISP_AUDIO_ACR_FIELD_MAX) {
      Out->Cts = Out->CtsFloor;
      Out->Basis = RKG_DISP_AUDIO_ACR_BASIS_EXACT;
    } else {
      Out->Basis = RKG_DISP_AUDIO_ACR_BASIS_MEASURE;
    }
  }
  return RKG_DISP_AUDIO_ACR_OK;
}

// 拒因的英文名（日志用；程序输出用英文）。不认识的值返回 "unknown"。
static __inline const char *
RkgDispAudioAcrName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_AUDIO_ACR_OK:
      return "ok";
    case RKG_DISP_AUDIO_ACR_CHAR_ZERO:
      return "character rate is 0";
    case RKG_DISP_AUDIO_ACR_RATE:
      return "sample rate is not 32k/44.1k/48k or a multiple";
    case RKG_DISP_AUDIO_ACR_PARAM:
      return "bad parameter";
    case RKG_DISP_AUDIO_ACR_RANGE:
      return "character rate too high: every allowed n gives a cts above 20 bits";
    default:
      return "unknown";
  }
}

// N 与 CTS 依据的英文名（配置结论行用）。
static __inline const char *
RkgDispAudioAcrBasisName (uint32_t Basis)
{
  switch (Basis) {
    case RKG_DISP_AUDIO_ACR_BASIS_SPEC:
      return "hdmi spec table row";
    case RKG_DISP_AUDIO_ACR_BASIS_SPEC_MEASURE:
      return "hdmi spec table row whose cts is not an integer";
    case RKG_DISP_AUDIO_ACR_BASIS_EXACT:
      return "not in the hdmi spec table: n searched, integer cts";
    case RKG_DISP_AUDIO_ACR_BASIS_MEASURE:
      return "not in the hdmi spec table: n searched, no integer cts within 20 bits";
    default:
      return "unknown";
  }
}

// CTS 的写法（配置结论行用）：固定写入，或由控制器测量。
static __inline const char *
RkgDispAudioAcrCtsMode (const RKG_DISP_AUDIO_ACR *Acr)
{
  return (Acr != NULL && Acr->Cts != 0u) ? "fixed" : "measured by the controller";
}

// ---- 通道状态 -----------------------------------------------------------------------------------------------------
// IEC 60958 的通道状态字节：CS0 = 0x04（消费类、PCM、不主张版权、无预加重），CS1 = 0x00（类别通用），
// CS2 不写（源与声道号未指定），CS3 = 采样率 | 时钟精度 0（1000 ppm），CS4 = 0x02（字长 16 位，最大 20 位）。
// 本项目固定 16 位，其余字长不接受。AUDPKT_CHSTATUS_OVR0 收 CS0、CS1；AUDPKT_CHSTATUS_OVR1 收 CS3、CS4
// （字节 3 在最低 8 位），写入值与 platform.md 的通道状态一节相同。
#define RKG_DISP_AUDIO_CS_OK      0u
#define RKG_DISP_AUDIO_CS_RATE    1u   // 采样率没有 IEC 60958 的编码
#define RKG_DISP_AUDIO_CS_WIDTH   2u   // 字长不是 16 位
#define RKG_DISP_AUDIO_CS_PARAM   3u   // Out 为空指针
#define RKG_DISP_AUDIO_CS_COUNT   4u

typedef struct _RKG_DISP_AUDIO_CHSTATUS {
  uint32_t Ovr0;   // AUDPKT_CHSTATUS_OVR0：CS0 在 [7:0]、CS1 在 [15:8]
  uint32_t Ovr1;   // AUDPKT_CHSTATUS_OVR1：CS3 在 [7:0]、CS4 在 [15:8]
} RKG_DISP_AUDIO_CHSTATUS, *PRKG_DISP_AUDIO_CHSTATUS;

static __inline uint32_t
RkgDispAudioChannelStatus (uint32_t SampleRateHz, uint32_t WordBits, RKG_DISP_AUDIO_CHSTATUS *Out)
{
  uint32_t Cs3 = 0;
  uint32_t Cs4 = 0x02u;   // IEC958_AES4_CON_WORDLEN_20_16

  if (Out == NULL) {
    return RKG_DISP_AUDIO_CS_PARAM;
  }
  Out->Ovr0 = 0;
  Out->Ovr1 = 0;
  switch (SampleRateHz) {
    case 32000u:   Cs3 = 3u;  break;   // IEC958_AES3_CON_FS_32000
    case 44100u:   Cs3 = 0u;  break;   // IEC958_AES3_CON_FS_44100
    case 48000u:   Cs3 = 2u;  break;   // IEC958_AES3_CON_FS_48000
    case 88200u:   Cs3 = 8u;  break;   // IEC958_AES3_CON_FS_88200
    case 96000u:   Cs3 = 10u; break;   // IEC958_AES3_CON_FS_96000
    case 176400u:  Cs3 = 12u; break;   // IEC958_AES3_CON_FS_176400
    case 192000u:  Cs3 = 14u; break;   // IEC958_AES3_CON_FS_192000
    default:
      return RKG_DISP_AUDIO_CS_RATE;
  }
  if (WordBits != 16u) {
    return RKG_DISP_AUDIO_CS_WIDTH;
  }
  Out->Ovr0 = 0x04u;                     // CS0 | (CS1 << 8)，CS1 = 0
  Out->Ovr1 = Cs3 | (Cs4 << 8);          // 时钟精度 0；CS5、CS6 = 0
  return RKG_DISP_AUDIO_CS_OK;
}

static __inline const char *
RkgDispAudioChannelStatusName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_AUDIO_CS_OK:
      return "ok";
    case RKG_DISP_AUDIO_CS_RATE:
      return "sample rate has no iec 60958 code";
    case RKG_DISP_AUDIO_CS_WIDTH:
      return "word length is not 16 bit";
    case RKG_DISP_AUDIO_CS_PARAM:
      return "bad parameter";
    default:
      return "unknown";
  }
}

// ---- 音频信息帧 ---------------------------------------------------------------------------------------------------
// 2 声道 PCM 的音频信息帧共 14 字节（3 字节头 + 校验和 + 10 个数据字节）。编码类型、采样率与字长都写
// "参照流头部"，与 Linux 的 hdmi-codec 相同：PB1 的编码类型 0、声道数减 1；PB2、PB3 为 0；PB4 的扬声器
// 分配 0（前左、前右）；PB5～PB10 为 0（不禁止下混，电平偏移 0 dB）。
// 写寄存器时按主线的打包方式取 3 个字：CONTENTS0 放版本与长度，其余字节从校验和起每 4 字节一个字。
#define RKG_DISP_AUDIO_INFO_BYTES     14u
#define RKG_DISP_AUDIO_INFO_WORDS     3u
#define RKG_DISP_AUDIO_INFO_TYPE      0x84u   // 音频信息帧
#define RKG_DISP_AUDIO_INFO_VERSION   0x01u
#define RKG_DISP_AUDIO_INFO_LENGTH    0x0Au   // 10 个数据字节
#define RKG_DISP_AUDIO_INFO_OK        0u
#define RKG_DISP_AUDIO_INFO_CHANNELS  1u      // 声道数不在 1～8
#define RKG_DISP_AUDIO_INFO_PARAM     2u      // Out 为空指针
#define RKG_DISP_AUDIO_INFO_COUNT     3u

// 造 14 字节，含校验和（全部字节之和模 256 为 0）。Channels 取 1～8。
static __inline uint32_t
RkgDispAudioInfoFrame (uint32_t Channels, uint8_t Out[RKG_DISP_AUDIO_INFO_BYTES])
{
  uint32_t I;
  uint32_t Sum = 0;

  if (Out == NULL) {
    return RKG_DISP_AUDIO_INFO_PARAM;
  }
  if (Channels == 0u || Channels > 8u) {
    return RKG_DISP_AUDIO_INFO_CHANNELS;
  }
  for (I = 0; I < RKG_DISP_AUDIO_INFO_BYTES; I++) {
    Out[I] = 0;
  }
  Out[0] = (uint8_t)RKG_DISP_AUDIO_INFO_TYPE;
  Out[1] = (uint8_t)RKG_DISP_AUDIO_INFO_VERSION;
  Out[2] = (uint8_t)RKG_DISP_AUDIO_INFO_LENGTH;
  Out[4] = (uint8_t)(Channels - 1u);      // PB1：编码类型 0（参照流头部）、声道数减 1
  Out[7] = 0x00u;                         // PB4：扬声器分配 0（前左、前右）
  for (I = 0; I < RKG_DISP_AUDIO_INFO_BYTES; I++) {
    Sum += Out[I];
  }
  Out[3] = (uint8_t)(0u - Sum);           // 校验和 = 256 − 全部字节之和（模 256）
  return RKG_DISP_AUDIO_INFO_OK;
}

// 打包成 3 个寄存器字（PKT_AUDI_CONTENTS0..2 的写入值）。
static __inline void
RkgDispAudioInfoFrameWords (const uint8_t In[RKG_DISP_AUDIO_INFO_BYTES],
                            uint32_t Out[RKG_DISP_AUDIO_INFO_WORDS])
{
  Out[0] = ((uint32_t)In[1] << 8) | ((uint32_t)In[2] << 16);
  Out[1] = (uint32_t)In[3] | ((uint32_t)In[4] << 8) | ((uint32_t)In[5] << 16) | ((uint32_t)In[6] << 24);
  Out[2] = (uint32_t)In[7] | ((uint32_t)In[8] << 8) | ((uint32_t)In[9] << 16) | ((uint32_t)In[10] << 24);
}

static __inline const char *
RkgDispAudioInfoFrameName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_AUDIO_INFO_OK:
      return "ok";
    case RKG_DISP_AUDIO_INFO_CHANNELS:
      return "channel count is not 1 to 8";
    case RKG_DISP_AUDIO_INFO_PARAM:
      return "bad parameter";
    default:
      return "unknown";
  }
}

// ---- 打开音频包的条件 ---------------------------------------------------------------------------------------------
// 字符率非 0；CMU_STATUS 的三路视频时钟（bit1、bit3、bit5）与音频时钟（bit7）都开；EDID 有 CTA 扩展块，
// 且扩展块头声明支持基本音频。条件不满足时不写任何音频寄存器，调用方按拒因写一行日志（带各格取值）。
#define RKG_DISP_AUDIO_OPEN_OK              0u
#define RKG_DISP_AUDIO_OPEN_NO_LINK         1u   // 字符率为 0
#define RKG_DISP_AUDIO_OPEN_CLOCKS          2u   // CMU_STATUS 有视频或音频时钟关着
#define RKG_DISP_AUDIO_OPEN_NO_CTA          3u   // EDID 没有 CTA 扩展块
#define RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO  4u   // CTA 扩展块头没有声明基本音频
#define RKG_DISP_AUDIO_OPEN_NO_EDID         5u   // 缓存里还没有有效 EDID：点亮早于读 EDID，不写音频寄存器
#define RKG_DISP_AUDIO_OPEN_COUNT           6u

static __inline uint32_t
RkgDispAudioOpenGate (uint32_t CmuStatus, uint32_t CharRateKhz, uint32_t HasCta, uint32_t CtaBasicAudio)
{
  if (CharRateKhz == 0u) {
    return RKG_DISP_AUDIO_OPEN_NO_LINK;
  }
  if ((CmuStatus & (RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK | RKG_DISP_AUDIO_CMU_AUDCLK_OFF)) != 0u) {
    return RKG_DISP_AUDIO_OPEN_CLOCKS;
  }
  if (HasCta == 0u) {
    return RKG_DISP_AUDIO_OPEN_NO_CTA;
  }
  if (CtaBasicAudio == 0u) {
    return RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO;
  }
  return RKG_DISP_AUDIO_OPEN_OK;
}

static __inline const char *
RkgDispAudioOpenName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_AUDIO_OPEN_OK:
      return "ok";
    case RKG_DISP_AUDIO_OPEN_NO_LINK:
      return "no link: character rate is 0";
    case RKG_DISP_AUDIO_OPEN_CLOCKS:
      return "cmu_status has a video or audio clock off";
    case RKG_DISP_AUDIO_OPEN_NO_CTA:
      return "edid has no cta extension";
    case RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO:
      return "cta header declares no basic audio";
    case RKG_DISP_AUDIO_OPEN_NO_EDID:
      return "no valid edid in the cache yet";
    default:
      return "unknown";
  }
}

// ---- 配置音频的写入计划 -------------------------------------------------------------------------------------------
// 执行点：第二个口点亮并清 avmute 之后、显示器接上并重新设置链路之后；第一个口换模式第 6 步之后、整组写回之后，
// 以及不换模式的三种提交结果之后音频包没打开或字符率变了时（见下面"第一个口不换模式的提交结果"一节）。
// 计划按 platform.md 的"配置顺序"
// 从第 2 步起，第 1 步的 0x040（GLOBAL_SWRESET_REQUEST）不写：读它会挂住总线，本模块把它列为禁止访问，
// 用第 3 步的清 FIFO 代替复位（design.md 的设计选择）。
// Mask = RKG_DISP_AUDIO_WRITE_FULL 的项是整字写，只写寄存器 0x82C、0xE60、0xE64、0xC20～0xC28 都在其中，
// 这些偏移一笔都不读。其余项是读改写，偏移在 platform.md 的 Linux 访问一列里是读改写。
#define RKG_DISP_AUDIO_WRITE_FULL      0xFFFFFFFFu
#define RKG_DISP_AUDIO_WRITE_MAX       16u

typedef struct _RKG_DISP_AUDIO_WRITE {
  uint32_t Off;    // 控制器窗内的偏移
  uint32_t Mask;   // 读改写的掩码；RKG_DISP_AUDIO_WRITE_FULL = 整字写
  uint32_t Val;    // 要写进 Mask 覆盖的位（整字写时是整字的值）
} RKG_DISP_AUDIO_WRITE, *PRKG_DISP_AUDIO_WRITE;

#define RKG_DISP_AUDIO_CFG_OK       0u
#define RKG_DISP_AUDIO_CFG_GATE     1u   // 打开条件不满足：一笔都不写
#define RKG_DISP_AUDIO_CFG_PARAM    2u   // 输出为空、或容量不足
#define RKG_DISP_AUDIO_CFG_CHAR     3u   // 字符率为 0
#define RKG_DISP_AUDIO_CFG_RATE     4u   // 采样率不在 48 kHz 或倍率
#define RKG_DISP_AUDIO_CFG_WIDTH    5u   // 字长不是 16 位
#define RKG_DISP_AUDIO_CFG_INFO     6u   // 声道数不是 2
#define RKG_DISP_AUDIO_CFG_COUNT    7u

// AUDIO_INTERFACE_CONFIG0 的写入：输入接口 I2S、第 0 条数据线、控制器生成 bpcuv、普通音频采样包、
// FIFO 溢出自动清。位定义照 Linux 的 dw-hdmi-qp.h（见 platform.md 的配置顺序第 4 步）。
#define RKG_DISP_AUDIO_CFG0_MASK       0x070010F7u
#define RKG_DISP_AUDIO_CFG0_I2S        0x00000015u

// AUDPKT_ACR_CONTROL1：bit1 = 1 时 [23:4] 的 CTS 生效；为 0 时由控制器测量。
#define RKG_DISP_AUDIO_CTS_OVR_MASK    0x00FFFFF0u
#define RKG_DISP_AUDIO_CTS_OVR_EN      0x00000002u

// AUDPKT_CONTROL0：bit0 用寄存器里的通道状态、bit12 强制奇偶位。
#define RKG_DISP_AUDIO_CTRL0_MASK      0x00001001u
#define RKG_DISP_AUDIO_CTRL0_VAL       0x00001001u

// 按 platform.md 的配置顺序造写入计划。固定格式是 48 kHz、16 位、2 声道；其余采样率与字长、声道数仍拒绝，
// 因为它们不在 csaudiork3x 的这一档里，写进去只会得到错的采样率标记。
// Gate 取 RkgDispAudioOpenGate 的结果：不是 RKG_DISP_AUDIO_OPEN_OK 时 Count 写 0，Out 一项都不动，
// 调用方因此拿不到任何寄存器偏移可写。
// 成功时 Count = 14，写入次序与配置顺序的第 2～8 步相同；失败时 Out 不动、*Count = 0。
// 只取笔数时 Out 传 NULL：成功时仍回 COUNT = 14，其它拒因不变。其余拒因见上面的 RKG_DISP_AUDIO_CFG_*。
static __inline uint32_t
RkgDispAudioWritePlan (uint32_t Gate, uint32_t CharRateKhz, uint32_t SampleRateHz, uint32_t WordBits,
                       uint32_t Channels, RKG_DISP_AUDIO_WRITE *Out, uint32_t Max, uint32_t *Count)
{
  RKG_DISP_AUDIO_ACR      Acr;
  RKG_DISP_AUDIO_CHSTATUS Cs;
  uint8_t                 Info[RKG_DISP_AUDIO_INFO_BYTES];
  uint32_t                Words[RKG_DISP_AUDIO_INFO_WORDS];
  uint32_t                N = 0;
  uint32_t                I;

  if (Count != NULL) {
    *Count = 0;
  }
  if (Gate != RKG_DISP_AUDIO_OPEN_OK) {
    return RKG_DISP_AUDIO_CFG_GATE;
  }
  if (CharRateKhz == 0u) {
    return RKG_DISP_AUDIO_CFG_CHAR;
  }
  if (SampleRateHz != RKG_DISP_AUDIO_FS_HZ) {
    return RKG_DISP_AUDIO_CFG_RATE;
  }
  if (WordBits != 16u) {
    return RKG_DISP_AUDIO_CFG_WIDTH;
  }
  if (Channels != 2u) {
    return RKG_DISP_AUDIO_CFG_INFO;
  }
  if (Out == NULL) {
    if (Count != NULL) {
      *Count = 14u;
    }
    return RKG_DISP_AUDIO_CFG_OK;
  }
  if (Max < 14u) {
    return RKG_DISP_AUDIO_CFG_PARAM;
  }
  if (RkgDispAudioAcr(CharRateKhz, SampleRateHz, &Acr) != RKG_DISP_AUDIO_ACR_OK) {
    return RKG_DISP_AUDIO_CFG_RATE;
  }
  if (RkgDispAudioChannelStatus(SampleRateHz, WordBits, &Cs) != RKG_DISP_AUDIO_CS_OK) {
    return RKG_DISP_AUDIO_CFG_RATE;
  }
  if (RkgDispAudioInfoFrame(Channels, Info) != RKG_DISP_AUDIO_INFO_OK) {
    return RKG_DISP_AUDIO_CFG_INFO;
  }
  RkgDispAudioInfoFrameWords(Info, Words);

  I = 0;
  // 第 2 步：清 ACR、音频采样包、音频信息帧三位。
  Out[I].Off = RKG_DISP_AUDIO_REG_PKT_EN;
  Out[I].Mask = RKG_DISP_AUDIO_PKTEN_ACR | RKG_DISP_AUDIO_PKTEN_AUDS | RKG_DISP_AUDIO_PKTEN_AUDI;
  Out[I].Val = 0;
  I++;
  // 第 3 步：清音频 FIFO。只写。
  Out[I].Off = RKG_DISP_AUDIO_REG_INTERFACE_CTRL0;
  Out[I].Mask = RKG_DISP_AUDIO_WRITE_FULL;
  Out[I].Val = 1u;
  I++;
  // 第 4 步：输入接口与数据线。
  Out[I].Off = RKG_DISP_AUDIO_REG_INTERFACE_CONFIG0;
  Out[I].Mask = RKG_DISP_AUDIO_CFG0_MASK;
  Out[I].Val = RKG_DISP_AUDIO_CFG0_I2S;
  I++;
  // 第 5 步：N 与 CTS（RkgDispAudioAcr）。CTS 不为 0 时置覆盖位固定写入；为 0 时覆盖位与 [23:4] 都清，由控制器测量。
  Out[I].Off = RKG_DISP_AUDIO_REG_ACR_CTRL0;
  Out[I].Mask = 0x000FFFFFu;
  Out[I].Val = Acr.N & 0x000FFFFFu;
  I++;
  Out[I].Off = RKG_DISP_AUDIO_REG_ACR_CTRL1;
  Out[I].Mask = RKG_DISP_AUDIO_CTS_OVR_MASK | RKG_DISP_AUDIO_CTS_OVR_EN;
  Out[I].Val = ((Acr.Cts & 0x000FFFFFu) << 4) |
               ((Acr.Cts != 0u) ? RKG_DISP_AUDIO_CTS_OVR_EN : 0u);
  I++;
  // 第 6 步：通道状态，再置 AUDPKT_CONTROL0 的 bit0 与 bit12。
  Out[I].Off = RKG_DISP_AUDIO_REG_CHSTATUS_OVR0;
  Out[I].Mask = RKG_DISP_AUDIO_WRITE_FULL;
  Out[I].Val = Cs.Ovr0;
  I++;
  Out[I].Off = RKG_DISP_AUDIO_REG_CHSTATUS_OVR1;
  Out[I].Mask = RKG_DISP_AUDIO_WRITE_FULL;
  Out[I].Val = Cs.Ovr1;
  I++;
  Out[I].Off = RKG_DISP_AUDIO_REG_CTRL0;
  Out[I].Mask = RKG_DISP_AUDIO_CTRL0_MASK;
  Out[I].Val = RKG_DISP_AUDIO_CTRL0_VAL;
  I++;
  // 第 7 步：音频信息帧三个字；先置 ACR、音频信息帧、音频元数据包，再置音频采样包。
  for (N = 0; N < RKG_DISP_AUDIO_INFO_WORDS; N++) {
    Out[I].Off = RKG_DISP_AUDIO_REG_AUDI_CONTENTS0 + 4u * N;
    Out[I].Mask = RKG_DISP_AUDIO_WRITE_FULL;
    Out[I].Val = Words[N];
    I++;
  }
  Out[I].Off = RKG_DISP_AUDIO_REG_PKT_EN;
  Out[I].Mask = RKG_DISP_AUDIO_PKTEN_ACR | RKG_DISP_AUDIO_PKTEN_AUDI | RKG_DISP_AUDIO_PKTEN_AMD;
  Out[I].Val = RKG_DISP_AUDIO_PKTEN_ACR | RKG_DISP_AUDIO_PKTEN_AUDI | RKG_DISP_AUDIO_PKTEN_AMD;
  I++;
  Out[I].Off = RKG_DISP_AUDIO_REG_PKT_EN;
  Out[I].Mask = RKG_DISP_AUDIO_PKTEN_AUDS;
  Out[I].Val = RKG_DISP_AUDIO_PKTEN_AUDS;
  I++;
  // 第 8 步：清 GLOBAL_SWDISABLE 的 bit10，打开音频数据通路。
  Out[I].Off = RKG_DISP_AUDIO_REG_SWDISABLE;
  Out[I].Mask = RKG_DISP_AUDIO_SWDISABLE_AUDIO;
  Out[I].Val = 0;
  I++;

  if (Count != NULL) {
    *Count = I;
  }
  return RKG_DISP_AUDIO_CFG_OK;
}

// 关音频包的写入计划：读改写 PKTSCHED_PKT_EN，清 ACR、音频采样包、音频信息帧三个使能位，照 Linux 主线
// dw_hdmi_qp_bridge_clear_audio_infoframe [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/
// dw-hdmi-qp.c:883-891]。与打开计划共用写入结构与执行入口（第一个口每一笔都过 hdmi0 白名单）。
// 成功返回 RKG_DISP_AUDIO_CFG_OK、*Count = 1；Out 为空或 Max 为 0 返回 RKG_DISP_AUDIO_CFG_PARAM、*Count = 0。
#define RKG_DISP_AUDIO_CLOSE_MASK \
  (RKG_DISP_AUDIO_PKTEN_ACR | RKG_DISP_AUDIO_PKTEN_AUDS | RKG_DISP_AUDIO_PKTEN_AUDI)
static __inline uint32_t
RkgDispAudioClosePlan (RKG_DISP_AUDIO_WRITE *Out, uint32_t Max, uint32_t *Count)
{
  if (Count != NULL) {
    *Count = 0;
  }
  if (Out == NULL || Max < 1u) {
    return RKG_DISP_AUDIO_CFG_PARAM;
  }
  Out[0].Off = RKG_DISP_AUDIO_REG_PKT_EN;
  Out[0].Mask = RKG_DISP_AUDIO_CLOSE_MASK;
  Out[0].Val = 0u;
  if (Count != NULL) {
    *Count = 1u;
  }
  return RKG_DISP_AUDIO_CFG_OK;
}

// 打开条件不满足时要不要写关闭计划。Reason 是 RkgDispAudioCfgSkip 的原因码（打开条件的 RKG_DISP_AUDIO_OPEN_*，或
// RKG_DISP_AUDIO_OPEN_COUNT + 写入计划的拒因）；KnownClosed = 本口上一次已按关闭计划关过、之后没再打开。
//   * 显示器不收音频（没有 EDID、没有 CTA 扩展块、扩展块头没声明基本音频）或这一档字符率配不出音频：上一台显示器
//     打开的音频包仍在发，要关。
//   * 字符率为 0（本口没点亮）或时钟关着：不访问控制器（时钟关着时访问 0xB0 以上的偏移会 SError）。
//   * 已确知关着：不再写。
static __inline uint32_t
RkgDispAudioCloseWant (uint32_t Reason, uint32_t KnownClosed)
{
  if (KnownClosed != 0u || Reason == RKG_DISP_AUDIO_OPEN_OK || Reason == RKG_DISP_AUDIO_OPEN_NO_LINK ||
      Reason == RKG_DISP_AUDIO_OPEN_CLOCKS) {
    return 0u;
  }
  return 1u;
}

static __inline const char *
RkgDispAudioCfgName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_AUDIO_CFG_OK:
      return "ok";
    case RKG_DISP_AUDIO_CFG_GATE:
      return "the open condition is not met";
    case RKG_DISP_AUDIO_CFG_PARAM:
      return "output buffer is null or too small";
    case RKG_DISP_AUDIO_CFG_CHAR:
      return "character rate is 0";
    case RKG_DISP_AUDIO_CFG_RATE:
      return "sample rate is not 48 khz";
    case RKG_DISP_AUDIO_CFG_WIDTH:
      return "word length is not 16 bit";
    case RKG_DISP_AUDIO_CFG_INFO:
      return "channel count is not 2";
    default:
      return "unknown";
  }
}

static __inline const char *
RkgDispAudioCfgSkipName (uint32_t Reason)
{
  if (Reason < RKG_DISP_AUDIO_OPEN_COUNT) {
    return RkgDispAudioOpenName(Reason);
  }
  return RkgDispAudioCfgName(Reason - RKG_DISP_AUDIO_OPEN_COUNT);
}

// 打开条件不满足时写这一行，一笔不写。字段取值按对象写：口、CMU_STATUS、字符率、EDID 状态与两个音频判定。
// 同一原因只在第一次写出，之后只计数（Count 是这一次的累计次数）。
#define RKG_DISP_AUDIO_CFG_SKIP_FMT \
  RKG_DISP_AUDIO_LOG " port %lu config: skip audio register write: %s (cmu_status 0x%08lx, char_rate_khz %u, " \
  "edid_valid %lu, edid_len %lu, cta %u, basic_audio %u); occurrence %lu, no audio register was written"

// 整组写入之前落盘一次：写入本身若使整机复位，文件里留着这一行。
#define RKG_DISP_AUDIO_CFG_INTRO_FMT \
  RKG_DISP_AUDIO_LOG " port %lu config: writing %u audio registers in platform.md order (0x040 not written; " \
  "0x82c is written, never read)"

// 写完的结论：字符率、采样率、N、CTS 与写法（fixed / measured by the controller）、依据（RkgDispAudioAcrBasisName）、
// 按标称字符率计算的 CTS 整数部分与余数、写入笔数。
#define RKG_DISP_AUDIO_CFG_DONE_FMT \
  RKG_DISP_AUDIO_LOG " port %lu config: audio packets on at %u khz (fs %u hz, n %u, cts %u %s, %s; " \
  "char rate x n / (128 x fs) = %u remainder %u), %u register write(s)"

// 结论之后的核对行：回读 N 与 CTS 两个寄存器（两者都可读），以及该口 I2S 的 MCLK 选择器（RkgDispAudioMclkCheck）。
// 回读值里 [19:0] 是 N；AUDPKT_ACR_CONTROL1 的 [23:4] 是 CTS、bit1 是覆盖位。
#define RKG_DISP_AUDIO_CFG_CHECK_FMT \
  RKG_DISP_AUDIO_LOG " port %lu config: readback audpkt_acr_control0 0x%08lx (n %lu), audpkt_acr_control1 0x%08lx " \
  "(cts %lu, override %lu); i2s%u mclk clksel 0x%08lx 0x%08lx 0x%08lx: %s"

// ---- 第一个口不换模式的提交结果与整组写回之后：要不要配置音频 --------------------------------------------------------
// 换模式第 6 步之后的那一次配置只覆盖"换了时序"的提交。另外三种提交结果不经那一步：沿用固件时序（启动后第一次提交，
// 含重启 GPU 设备之后）、只做第 6 步（layer only）、时序与窗口都没变（no register written）。固件不开第一个口的
// 音频包，显示器重新接上之后系统的那一次提交通常也是最后一种，所以这三种结果之后都按本节补配。整组写回与停止设备的
// 写回也经本节，判据只有 RkgDispAudioPort0Need 这一处。调用点：
#define RKG_DISP_AUDIO_AT_KEEP_FW     0u   // 提交结果：沿用固件时序
#define RKG_DISP_AUDIO_AT_LAYER       1u   // 提交结果：layer only
#define RKG_DISP_AUDIO_AT_SAME        2u   // 提交结果：no register written
#define RKG_DISP_AUDIO_AT_WRITE_BACK  3u   // 持 Disp->Lock 的整组写回之后（换模式失败、10 秒重写回、显示器唤醒）
#define RKG_DISP_AUDIO_AT_STOP        4u   // 停止设备的整组写回之后（调用方不持 Disp->Lock）
#define RKG_DISP_AUDIO_AT_COUNT       5u

// 结论。只有 CONFIG 调配置入口；EDID、CTA 基本音频与 CMU_STATUS 的门禁判定仍在配置入口里（RkgDispAudioOpenGate）。
#define RKG_DISP_AUDIO_P0_CONFIG      0u   // 配置：音频包没打开，或本次字符率与上一次配置时不同；整组写回之后一律配置
#define RKG_DISP_AUDIO_P0_KEEP        1u   // 音频包已按本次字符率打开：不重写
#define RKG_DISP_AUDIO_P0_STOP        2u   // 停止设备：不写。调用方不持锁，链路随设备停止而关闭
#define RKG_DISP_AUDIO_P0_SWITCH_OFF  3u   // FirstPortModeset 为 0：hdmi0 归固件
#define RKG_DISP_AUDIO_P0_DARK        4u   // 没有生效模式，或显示器被系统关着（PortPowerOff）
#define RKG_DISP_AUDIO_P0_UNPLUGGED   5u   // 第一个口按断开报着
#define RKG_DISP_AUDIO_P0_NO_RATE     6u   // 字符率为 0
#define RKG_DISP_AUDIO_P0_PARAM       7u   // 调用点不在上表，或没有输入
#define RKG_DISP_AUDIO_P0_COUNT       8u

typedef struct _RKG_DISP_AUDIO_P0_IN {
  uint32_t FirstPortModeset;  // 开关 FirstPortModeset（非 0 = 驱动接管 hdmi0）
  uint32_t Lit;               // 1 = 有生效模式（Port0AppliedValid）且显示器没被系统关着（PortPowerOff 为 0）
  uint32_t Connected;         // 1 = 第一个口按连接报着（RkgDispPort0Connected）
  uint32_t CharRateKhz;       // 本次的字符率，按生效模式的线路计划算
  uint32_t PktOpen;           // 本驱动记下的"音频包已打开"：配置成功置 1，设备启动、插拔与配置失败清 0
  uint32_t OpenKhz;           // 上一次配置成功时的字符率；PktOpen 为 0 时不看
} RKG_DISP_AUDIO_P0_IN;

// 判序：调用点或输入不对 → 停止设备 → 开关为 0 → 整组写回（写回按快照把 PKTSCHED_PKT_EN 的音频包使能位写成关，
// 记下的状态已不可信，一律配置；字符率为 0 时由配置入口按"没有链路"跳过并写原因）→ 没点亮 → 断开 → 字符率为 0
// → 已按本次字符率打开 → 配置。换模式第 6 步之后那一次不经本函数，直接配置。纯函数。
static __inline uint32_t
RkgDispAudioPort0Need (uint32_t Point, const RKG_DISP_AUDIO_P0_IN *In)
{
  if (Point >= RKG_DISP_AUDIO_AT_COUNT || In == NULL) {
    return RKG_DISP_AUDIO_P0_PARAM;
  }
  if (Point == RKG_DISP_AUDIO_AT_STOP) {
    return RKG_DISP_AUDIO_P0_STOP;
  }
  if (In->FirstPortModeset == 0u) {
    return RKG_DISP_AUDIO_P0_SWITCH_OFF;
  }
  if (Point == RKG_DISP_AUDIO_AT_WRITE_BACK) {
    return RKG_DISP_AUDIO_P0_CONFIG;
  }
  if (In->Lit == 0u) {
    return RKG_DISP_AUDIO_P0_DARK;
  }
  if (In->Connected == 0u) {
    return RKG_DISP_AUDIO_P0_UNPLUGGED;
  }
  if (In->CharRateKhz == 0u) {
    return RKG_DISP_AUDIO_P0_NO_RATE;
  }
  if (In->PktOpen != 0u && In->OpenKhz == In->CharRateKhz) {
    return RKG_DISP_AUDIO_P0_KEEP;
  }
  return RKG_DISP_AUDIO_P0_CONFIG;
}

// 调用点的英文名（日志用）：与提交结果那一行的末句相同，上板可按它对行。
static __inline const char *
RkgDispAudioAtName (uint32_t Point)
{
  switch (Point) {
    case RKG_DISP_AUDIO_AT_KEEP_FW:
      return "keeps the firmware timing";
    case RKG_DISP_AUDIO_AT_LAYER:
      return "layer only";
    case RKG_DISP_AUDIO_AT_SAME:
      return "no register written";
    case RKG_DISP_AUDIO_AT_WRITE_BACK:
      return "write back";
    case RKG_DISP_AUDIO_AT_STOP:
      return "restore (stop)";
    default:
      return "unknown";
  }
}

static __inline const char *
RkgDispAudioPort0NeedName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_AUDIO_P0_CONFIG:
      return "configure";
    case RKG_DISP_AUDIO_P0_KEEP:
      return "audio packets are already on at this character rate";
    case RKG_DISP_AUDIO_P0_STOP:
      return "the device stop path does not write audio (the display lock is not held; the link stops with the device)";
    case RKG_DISP_AUDIO_P0_SWITCH_OFF:
      return "FirstPortModeset is 0 (hdmi0 stays with the firmware)";
    case RKG_DISP_AUDIO_P0_DARK:
      return "port 0 has no applied mode or the display is off";
    case RKG_DISP_AUDIO_P0_UNPLUGGED:
      return "port 0 is reported disconnected";
    case RKG_DISP_AUDIO_P0_NO_RATE:
      return "no link: character rate is 0";
    case RKG_DISP_AUDIO_P0_PARAM:
      return "unknown call point or no input";
    default:
      return "unknown";
  }
}

// 已按本次字符率打开时写这一行：每次配置成功之后只在第一次写，之后只计数（下一次写出时带累计次数），
// 避免每次提交都写一行。
#define RKG_DISP_AUDIO_P0_KEEP_FMT \
  RKG_DISP_AUDIO_LOG " port 0 config after %s: audio packets are already on at %u khz, not rewritten (this line is " \
  "written once after each config; %lu commit(s) kept so far)"

// 不配置的其余原因：同一原因只写第一次，之后只计数。取值按对象写：调用点、开关、点亮、连接、字符率与记下的状态。
#define RKG_DISP_AUDIO_P0_SKIP_FMT \
  RKG_DISP_AUDIO_LOG " port 0 config after %s: not configured: %s (FirstPortModeset %u, lit %u, connected %u, " \
  "char_rate_khz %u, pkt_open %u at %u khz); occurrence %lu, no audio register was written"

// 第一个口插拔之后（真拔插与 HdmiTestMask bit0 的模拟同一条路）：音频包的记录清掉、按新的连接态发状态。
#define RKG_DISP_AUDIO_P0_PLUG_FMT \
  RKG_DISP_AUDIO_LOG " port 0 %s: audio packet record cleared (was open %lu at %lu khz), no audio register written; %s"

// ---- 回调对象与消息 -----------------------------------------------------------------------------------------------
// 对象名与消息布局照 docs/display/audio/design.md 的"驱动间接口"，与社区驱动补丁里的 RK_HDMI_AUDIO_MSG 逐字段
// 相同（csaudiork3x 的 Source/Utilities/adsp.h）：Size、Version、Type、Port、Flags、EldLength、Eld[128]、
// ContainerId，共 168 字节。两个驱动各自按同一个名字 Create(TRUE, TRUE) 再 Register，因此加载先后不影响接口。
// Port 2 是目标 2（DP0）：旧版 csaudiork3x 收到它按"不是自己的口"忽略，消息版本与布局都不变。
// 这里只放布局、取值与判定；创建对象、登记、通知与应答在 dispout_audio.c。
#define RKG_DISP_AUDIO_CALLBACK_NAME   L"\\Callback\\RkHdmiAudio"
#define RKG_DISP_AUDIO_MSG_VERSION     1u
#define RKG_DISP_AUDIO_MSG_TYPE_STATUS 1u   // GPU 内核驱动发出
#define RKG_DISP_AUDIO_MSG_TYPE_QUERY  2u   // 音频驱动发出，GPU 内核驱动在原缓冲里置为 1 作答
#define RKG_DISP_AUDIO_MSG_FLAG_CONNECTED 0x00000001u   // 显示器已连接且 EDID 有效
#define RKG_DISP_AUDIO_MSG_FLAG_AUDIO     0x00000002u   // 显示器声明支持音频
#define RKG_DISP_AUDIO_MSG_FLAG_PKT_OPEN  0x00000004u   // 音频包已打开
#define RKG_DISP_AUDIO_MSG_ELD_MAX     128u
#define RKG_DISP_AUDIO_MSG_BYTES       168u
// 状态消息与查询应答认得的口：0、1 是两个 HDMI 口，2 是目标 2（DP0）。按这个数定长的只有每口的状态快照
//   （dispout_audio.c 的 mStatus[] 与 mStatusDirty[]）。只对 HDMI 口有意义的按口数组（音频包开关、MCLK 读数、
//   配置与访问失败的计数、ELD 由哪一口的 HDMI 控制器配置）仍按 RKG_DISP_PORT_COUNT 定长，目标 2 不访问它们。
#define RKG_DISP_AUDIO_PORT_COUNT      3u

typedef struct _RKG_DISP_AUDIO_MSG {
  ULONG Size;                              // 消息的字节数，先比它再读其它字段
  ULONG Version;                           // RKG_DISP_AUDIO_MSG_VERSION
  ULONG Type;                              // RKG_DISP_AUDIO_MSG_TYPE_*
  ULONG Port;                              // 0 = hdmi0，1 = hdmi1，2 = DP0（目标 2）
  ULONG Flags;                             // RKG_DISP_AUDIO_MSG_FLAG_*
  ULONG EldLength;                         // Eld 的字节数，0～128
  UCHAR Eld[RKG_DISP_AUDIO_MSG_ELD_MAX];    // CEA-861 第 2 版 ELD
  GUID  ContainerId;                       // 全 0 = 未知
} RKG_DISP_AUDIO_MSG, *PRKG_DISP_AUDIO_MSG;

// 本模块保存的每口状态（查询应答与状态消息共用）：状态更新时在这里留一份，回调只复制它，不访问显示上下文。
// ContainerId 取 RkgDispGetChildContainerId 记下的值；没有记下时全 0。
typedef struct _RKG_DISP_AUDIO_STATUS {
  ULONG Flags;
  ULONG EldLength;
  UCHAR Eld[RKG_DISP_AUDIO_MSG_ELD_MAX];
  GUID  ContainerId;
} RKG_DISP_AUDIO_STATUS, *PRKG_DISP_AUDIO_STATUS;

// 消息判定与应答的结果码。
#define RKG_DISP_AUDIO_MSG_OK      0u
#define RKG_DISP_AUDIO_MSG_PARAM   1u   // 消息或状态为空指针
#define RKG_DISP_AUDIO_MSG_SMALL   2u   // Size 小于本版本的消息长度
#define RKG_DISP_AUDIO_MSG_VER     3u   // Version 不是 1
#define RKG_DISP_AUDIO_MSG_TYPE    4u   // 不是查询消息（例如状态广播，或以后新增的类型）
#define RKG_DISP_AUDIO_MSG_PORT    5u   // Port 超出 0～2
#define RKG_DISP_AUDIO_MSG_COUNT   6u

// 先比 Size 与 Version，再读 Type、Port：以后的版本只在末尾追加字段，所以旧驱动的消息按它的 Size 判短。
static __inline uint32_t
RkgDispAudioMsgCheck (const RKG_DISP_AUDIO_MSG *Msg, uint32_t NeedBytes)
{
  if (Msg == NULL) {
    return RKG_DISP_AUDIO_MSG_PARAM;
  }
  if (Msg->Size < NeedBytes) {
    return RKG_DISP_AUDIO_MSG_SMALL;
  }
  if (Msg->Version != RKG_DISP_AUDIO_MSG_VERSION) {
    return RKG_DISP_AUDIO_MSG_VER;
  }
  return RKG_DISP_AUDIO_MSG_OK;
}

// 按能力造一份状态。EldOk = 0 时（没接显示器、EDID 无效）三项都清 0，Flags 为 0；否则 bit0 与 ELD 都有，
// bit1 取 BasicAudio，bit2 取 PktOpen 且只在已连接时置位。EldLen 超过 128 时截到 128。
static __inline void
RkgDispAudioStatusFrom (uint32_t EldOk, uint32_t BasicAudio, uint32_t PktOpen, const uint8_t *Eld,
                        uint32_t EldLen, const GUID *ContainerId, RKG_DISP_AUDIO_STATUS *S)
{
  uint32_t I;

  S->Flags = 0;
  S->EldLength = 0;
  for (I = 0; I < RKG_DISP_AUDIO_MSG_ELD_MAX; I++) {
    S->Eld[I] = 0u;
  }
  for (I = 0; I < sizeof(S->ContainerId); I++) {
    ((UCHAR *)&S->ContainerId)[I] = 0u;
  }
  if (EldOk == 0u) {
    return;
  }
  S->Flags = RKG_DISP_AUDIO_MSG_FLAG_CONNECTED;
  if (BasicAudio != 0u) {
    S->Flags |= RKG_DISP_AUDIO_MSG_FLAG_AUDIO;
  }
  if (EldLen > RKG_DISP_AUDIO_MSG_ELD_MAX) {
    EldLen = RKG_DISP_AUDIO_MSG_ELD_MAX;
  }
  S->EldLength = EldLen;
  if (Eld != NULL) {
    for (I = 0; I < EldLen; I++) {
      S->Eld[I] = Eld[I];
    }
  }
  if (ContainerId != NULL) {
    S->ContainerId = *ContainerId;
  }
  if (PktOpen != 0u) {
    S->Flags |= RKG_DISP_AUDIO_MSG_FLAG_PKT_OPEN;
  }
}

// 两份状态是否逐字段相同（状态更新时用它避免同一条消息重复发出）。
static __inline uint32_t
RkgDispAudioStatusEqual (const RKG_DISP_AUDIO_STATUS *A, const RKG_DISP_AUDIO_STATUS *B)
{
  uint32_t I;

  if (A->Flags != B->Flags || A->EldLength != B->EldLength) {
    return 0u;
  }
  for (I = 0; I < RKG_DISP_AUDIO_MSG_ELD_MAX; I++) {
    if (A->Eld[I] != B->Eld[I]) {
      return 0u;
    }
  }
  for (I = 0; I < sizeof(A->ContainerId); I++) {
    if (((const UCHAR *)&A->ContainerId)[I] != ((const UCHAR *)&B->ContainerId)[I]) {
      return 0u;
    }
  }
  return 1u;
}

// 把一份状态写进一条消息。Size 固定为本版本的 168，Type 是状态。
static __inline void
RkgDispAudioMsgFill (uint32_t Port, const RKG_DISP_AUDIO_STATUS *S, RKG_DISP_AUDIO_MSG *Out)
{
  uint32_t I;

  Out->Size = RKG_DISP_AUDIO_MSG_BYTES;
  Out->Version = RKG_DISP_AUDIO_MSG_VERSION;
  Out->Type = RKG_DISP_AUDIO_MSG_TYPE_STATUS;
  Out->Port = Port;
  Out->Flags = S->Flags;
  Out->EldLength = S->EldLength;
  for (I = 0; I < RKG_DISP_AUDIO_MSG_ELD_MAX; I++) {
    Out->Eld[I] = S->Eld[I];
  }
  Out->ContainerId = S->ContainerId;
}

// 回答查询：先按 Size 与 Version 判消息，再看 Type 是不是查询、Port 是否 0～2；都对时把状态写进 Out 并把 Type
// 置为状态，回 OK。拒因不改动 Out。Out 通常就是 Query 本身（音频驱动读回同一个缓冲）。
static __inline uint32_t
RkgDispAudioMsgAnswerQuery (const RKG_DISP_AUDIO_MSG *Query, const RKG_DISP_AUDIO_STATUS *S,
                            RKG_DISP_AUDIO_MSG *Out)
{
  uint32_t Why;

  Why = RkgDispAudioMsgCheck(Query, RKG_DISP_AUDIO_MSG_BYTES);
  if (Why != RKG_DISP_AUDIO_MSG_OK) {
    return Why;
  }
  if (S == NULL || Out == NULL) {
    return RKG_DISP_AUDIO_MSG_PARAM;
  }
  if (Query->Type != RKG_DISP_AUDIO_MSG_TYPE_QUERY) {
    return RKG_DISP_AUDIO_MSG_TYPE;
  }
  if (Query->Port >= RKG_DISP_AUDIO_PORT_COUNT) {
    return RKG_DISP_AUDIO_MSG_PORT;
  }
  RkgDispAudioMsgFill(Query->Port, S, Out);
  return RKG_DISP_AUDIO_MSG_OK;
}

static __inline const char *
RkgDispAudioMsgName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_AUDIO_MSG_OK:
      return "ok";
    case RKG_DISP_AUDIO_MSG_PARAM:
      return "bad parameter";
    case RKG_DISP_AUDIO_MSG_SMALL:
      return "message size is smaller than 168";
    case RKG_DISP_AUDIO_MSG_VER:
      return "message version is not 1";
    case RKG_DISP_AUDIO_MSG_TYPE:
      return "message type is not a query";
    case RKG_DISP_AUDIO_MSG_PORT:
      return "message port is not 0, 1 or 2";
    default:
      return "unknown";
  }
}

// ---- 回调对象的日志 ---------------------------------------------------------------------------------------------
// 查询应答与状态通知的日志：对象（消息、回调对象、口）与字段取值都写出；同一原因只在第一次写出，之后计数。
#define RKG_DISP_AUDIO_CB_INTRO_FMT \
  RKG_DISP_AUDIO_LOG " callback \\Callback\\RkHdmiAudio: register for status and query (%s)"

#define RKG_DISP_AUDIO_CB_STATUS_FMT \
  RKG_DISP_AUDIO_LOG " port %lu status sent: flags 0x%lx (connected %lu, audio %lu, pkt_open %lu), eld %lu byte(s), " \
  "container_valid %lu"

#define RKG_DISP_AUDIO_CB_QUERY_FMT \
  RKG_DISP_AUDIO_LOG " port %lu query answered: flags 0x%lx, eld %lu byte(s), container_valid %lu"

#define RKG_DISP_AUDIO_CB_REFUSE_FMT \
  RKG_DISP_AUDIO_LOG " callback refuse: %s (message 0x%p, size %lu, version %lu, type %lu, port %lu); " \
  "occurrence %lu, message left unchanged"

#define RKG_DISP_AUDIO_CB_CREATE_FMT \
  RKG_DISP_AUDIO_LOG " callback object \\Callback\\RkHdmiAudio cannot be created (status 0x%08lx); " \
  "no status or query answer is sent, occurrence %lu"

#define RKG_DISP_AUDIO_CB_REGISTER_FMT \
  RKG_DISP_AUDIO_LOG " callback object \\Callback\\RkHdmiAudio cannot be registered (ExRegisterCallback returned 0x%p); " \
  "no query answer is sent, occurrence %lu"

#define RKG_DISP_AUDIO_CB_SHUTDOWN_FMT \
  RKG_DISP_AUDIO_LOG " callback \\Callback\\RkHdmiAudio: device stop, both ports reported disconnected and the " \
  "callback is unregistered"

// ---- 执行入口（只有驱动侧用；主机单测不包含这一段） ---------------------------------------------------------------
#ifdef _NTDDK_

// 第二个口第一次点亮时只读记录音频寄存器一次。
// 先核对上面的 MCLK 链。条件不满足就写跳过行，一项都不读。
// 条件满足时按表的次序读全部 12 项，整组读取之前先写出首行并落盘。
// 调用点在控制器配置的时钟守卫之后，CmuStatus 用该守卫已经读到的值，不重复读控制器。
// 第一个口不调用。仅判断一次：停止设备再启动时不重复。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispAudioDumpOnce(_In_ volatile ULONG *Hdmi, _In_ ULONG Port, _In_ ULONG CmuStatus);

// 两个口共用的音频配置入口（名字沿用第二个口的入口）：第二个口点亮并清 avmute 之后、显示器接上并重新设置链路之后，
// 第一个口换模式第 6 步之后、整组写回之后调用。先读 CMU_STATUS，再按缓存里的 EDID 判 CTA 基本音频，最后过
// RkgDispAudioOpenGate。条件不满足时一笔寄存器都不写，只写一行原因与取值。第一个口的开关为 0 时不访问控制器；
// 开关为 1 时每一笔读写经 dispout_hdmiqp.c 的 hdmi0 白名单，被拒时整次配置判失败。
// PASSIVE，调用方持 Disp->Lock；本函数自己映射与解映射控制器窗，不分配内存。
// 返回 TRUE = 已按计划写完；FALSE = 条件不满足、映射失败或访问被拒，寄存器未写全。
BOOLEAN RkgDispAudioPort1Apply(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t CharRateKhz);

// 第一个口不换模式的三种提交结果之后、整组写回之后与停止设备的写回之后调用（调用点见 RKG_DISP_AUDIO_AT_*）。
// 按 RkgDispAudioPort0Need 判：要配置时调 RkgDispAudioPort1Apply；音频包已按本次字符率打开时不写，每次配置成功
// 之后的第一次写一行原因，之后只计数；其余原因同一原因只写第一次。点亮与连接态取自 Disp（Port0AppliedValid、
// PortPowerOff、RkgDispPort0Connected），字符率由调用方按生效模式算好传入。
// PASSIVE。停止设备那一点不持 Disp->Lock（只写原因、不访问寄存器），其余调用点调用方持 Disp->Lock。
// 返回 TRUE = 音频包按本次字符率开着（刚配置成功或本来就开着）；FALSE = 没有配置或配置没成。
BOOLEAN RkgDispAudioPort0Ensure(_Inout_ PRKG_DISP Disp, _In_ uint32_t Point, _In_ uint32_t CharRateKhz);

// 第一个口去抖后的稳定态翻转之后由热插拔线程调（真拔插与 HdmiTestMask bit0 的模拟同一条路，在
// RkgDispPort0Hotplug 写好 Tgt[0] 的连接态与 EDID 缓存之后）：两个方向都把音频包记成未打开，并按新的连接态发一次
// 状态（拔掉时 Flags 为 0，音频端点显示未连接）。一个寄存器都不写：拔掉时第一个口仍然出图；接上之后系统重新提交
// 目标 0，提交路径按"音频包没打开"重新配置。PASSIVE，调用方不持 Disp->Lock，本函数自己取一次。
VOID RkgDispAudioPort0Hotplug(_Inout_ PRKG_DISP Disp, _In_ ULONG Connected);

// 把这一口的当前状态（连接、基本音频、音频包是否打开、ELD、容器 ID）记进本模块的每口快照，状态变化时排一次
// 状态消息。调用方必须持 Disp->Lock：ELD 从 Tgt[Port] 的 EDID 缓存构造，快照也在这把锁里更新。
// 通知本身不在这个调用里发出（见下面 RkgDispAudioStatusSync 与 .c 的工作项），因此不会持锁调用音频驱动。
VOID RkgDispAudioStatusCapture(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// 同上，但自己取一次 Disp->Lock 并立刻释放：给不在锁内的路径（热插拔线程）用。通知仍在工作项里发出。
VOID RkgDispAudioStatusSync(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// 设备启动：解除上一次停止留下的静默状态、登记回调，并把三个口的当前状态各发一次（没接显示器时 Flags 为 0，
// 这样音频驱动启动时的查询能得到"未连接"的答复，不会按基本播放报成已连接）。PASSIVE，不持 Disp->Lock 调用。
VOID RkgDispAudioStart(_Inout_ PRKG_DISP Disp);

// 设备停止：停止排新的状态通知，不设超时地等未完成的工作项结束并释放它，三个口都记成未连接，再注销本驱动登记的回调。
// 之后音频驱动的查询得不到应答，按基本播放的行为工作；下一次设备启动重新分配工作项、重新登记。PASSIVE，不持 Disp->Lock 调用。
VOID RkgDispAudioShutdown(VOID);

// DriverEntry 交来本驱动的驱动对象：状态通知的工作项以它为 IoObject（IoInitializeWorkItem），系统在工作项例程返回之前
// 保持驱动映像加载。PASSIVE，只在 DriverEntry 调一次。
VOID RkgDispAudioDriverEntry(_In_ PDRIVER_OBJECT DriverObject);

#endif // _NTDDK_
