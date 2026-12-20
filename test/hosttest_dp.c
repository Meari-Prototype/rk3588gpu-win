// hosttest_dp.c：DP0 控制器纯函数的主机自测——AUX 请求的编码与应答的判读、DPCD 能力的解析、链路参数与降速、
// 链路训练的状态判读与调整、时序的核对、视频参数与线路格式的计算、VSC SDP 的载荷、EDID 块的核对、AUX 系统接口
// 的入参核对与 I2C-over-AUX 的请求序列，以及 DP 音频的输入格式、音频信息帧 SDP、SDP 组使能与打开条件。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-OUT
//
// 用驱动同一份 driver\dispout_dp.h 在 x64 用户态编译运行。输入取 DP 规范里各字段的全部取值（速率码四档与不认识的码、
// 通道数 1、2、4 与不合格的 3、应答的三种取值、训练图样五种、摆幅与预加重各四档），以及四个常见模式的标准时序
// （1920×1080@60 与 3840×2160@30 的 CEA 时序、2560×1440@60 与 3840×2160@60 的 CVT 缩减消隐时序）。链路守护一节
// 有开发板实测输入：Pixio PX27U Wave 一次点亮的三组链路状态（77 77 01、77 77 80、77 77 81）、第一次训练通过与
// 第一次丢失的时刻差，以及重训在 link-configure 失败的状态码 0xC00000B5。线路格式按编码四种与位深两种的全部组合
// 输入，MSA 的 MISC 与 VSC SDP 的载荷另按 BT.709、BT.2020 与缺省色度各输入一遍。AUX 系统接口的入参结构没有
// 开发板实测值：按 SDK 头把三个位域的每个取值与四个地址枚举各输入一遍。DP 音频的 EDID 用三份开发板实测的
// （Pixio、SAMZHE、Linkr，与 test/hosttest_disp.c 里的同名数组逐字节相同），DPCD 版本按 drm_dp.h 的
// DP_DPCD_REV_10～_14 各输入一遍。
// 用法：hosttest_dp.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
// 退出码 = 失败条数。编译见 test\run-dp.ps1。
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "dispout_dp.h"
#include "dispout_eld.h"   // DPA-OUT-AUD：打开音频的条件（CTA 扩展块的基本音频位）与 ELD 判定的结果码

// ---- 检查与分节小计 -------------------------------------------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list ap;

  va_start(ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, ap);
  printf("\n");
  va_end(ap);
  if (Ok) {
    gSecPass++;
  } else {
    gSecFail++;
    gFail++;
  }
}

static void
Section (const char *Name)
{
  if (gSecName != NULL) {
    printf("  -- %s: %d ok, %d FAIL\n", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  printf("[%s]\n", Name);
}

// 四个模式的标准时序：像素时钟、行（有效、前肩、同步、后肩）、场（有效、前肩、同步、后肩）、同步极性，末四项
// 是线路格式（编码 RGB、每分量 8 位、不发 VSC、色度按编码取）。第四项与 DP 控制器改前的口径相同，DPA-OUT-CTRL-VIDEO
// 一节据此逐字核对。
static const RKG_DP_TIMING g1080p60 = { 148500, 1920, 88, 44, 148, 1080, 4, 5, 36, 1, 1, 0,
                                        RKG_DP_ENC_RGB, 8u, 0u, 0u };
static const RKG_DP_TIMING g1440p60 = { 241500, 2560, 48, 32, 80, 1440, 3, 5, 33, 1, 0, 0,
                                        RKG_DP_ENC_RGB, 8u, 0u, 0u };
static const RKG_DP_TIMING g2160p30 = { 297000, 3840, 176, 88, 296, 2160, 8, 10, 72, 1, 1, 0,
                                        RKG_DP_ENC_RGB, 8u, 0u, 0u };
static const RKG_DP_TIMING g2160p60 = { 533250, 3840, 48, 32, 80, 2160, 3, 5, 54, 1, 0, 0,
                                        RKG_DP_ENC_RGB, 8u, 0u, 0u };
// 3840×2160@60 的 CEA 时序（594 MHz，行消隐 560），上面四条之外多用这一条。
static const RKG_DP_TIMING g2160p60Cea = { 594000, 3840, 176, 88, 296, 2160, 8, 10, 72, 1, 1, 0,
                                           RKG_DP_ENC_RGB, 8u, 0u, 0u };

// 在一条时序上填线路格式：编码、每分量位数、是否发 VSC（色度按编码取）。
static RKG_DP_TIMING
TimingWith (const RKG_DP_TIMING *Base, uint32_t Encoding, uint32_t Bpc, uint32_t Vsc)
{
  RKG_DP_TIMING timing = *Base;

  timing.Encoding = Encoding;
  timing.Bpc = Bpc;
  timing.Vsc = Vsc;
  timing.Colorimetry = 0u;
  return timing;
}

// 一组 SDP 里除字 0（头）与字 5（DB16、DB17）之外是否全为 0。
static int
VscOthersZero (const uint32_t *Words)
{
  uint32_t index;

  for (index = 1; index < RKG_DP_SDP_BANK_WORDS; index++) {
    if (index != 5u && Words[index] != 0u) {
      return 0;
    }
  }
  return 1;
}

// DPA-OUT-AUD 的输入：三份开发板实测的 EDID，原样取自 test/hosttest_disp.c 的同名数组（来源见那里的注释），只改
// 数组名。打开音频的判据读的是 EDID 的原始字节，不能只喂构造值。
static const uint8_t kDpEdidLinkr[256] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x48, 0x98, 0x04, 0x04, 0x01, 0x00, 0x00, 0x00,
    0x20, 0x23, 0x01, 0x03, 0x80, 0x3C, 0x22, 0x78, 0x0A, 0x0D, 0xC9, 0xA0, 0x57, 0x47, 0x98, 0x27,
    0x12, 0x48, 0x4C, 0x21, 0x08, 0x00, 0x81, 0x00, 0x95, 0x00, 0xA9, 0xC0, 0xA9, 0x40, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C,
    0x45, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20,
    0x6E, 0x28, 0x55, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0xFC, 0x00, 0x4C,
    0x69, 0x6E, 0x6B, 0x72, 0x20, 0x31, 0x30, 0x38, 0x30, 0x50, 0x36, 0x30, 0x00, 0x00, 0x00, 0xFD,
    0x00, 0x1E, 0x4B, 0x16, 0x55, 0x11, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0xC7,
    0x02, 0x03, 0x15, 0x31, 0x47, 0x90, 0x22, 0x04, 0x3E, 0x11, 0x02, 0x01, 0x65, 0x03, 0x0C, 0x00,
    0x10, 0x00, 0xE2, 0x00, 0xCB, 0xA4, 0x1F, 0x40, 0x30, 0x62, 0xB0, 0x32, 0x40, 0x40, 0xC0, 0x13,
    0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x01, 0x1D, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58,
    0x2C, 0x45, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x18, 0xB2, 0x0C, 0x00, 0x40, 0x41, 0x00, 0x26,
    0x30, 0x18, 0x88, 0x36, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x66, 0x21, 0x50, 0xB0, 0x51,
    0x00, 0x1B, 0x30, 0x40, 0x70, 0x36, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xD8,
};
static const uint8_t kDpEdidSamzhe[256] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x54, 0xF2, 0xFF, 0xFF, 0x10, 0x02, 0x20, 0x20,
    0x1C, 0x1A, 0x01, 0x03, 0x80, 0x3E, 0x22, 0x78, 0xEA, 0x08, 0xA5, 0xA2, 0x57, 0x4F, 0xA2, 0x28,
    0x0F, 0x50, 0x54, 0xA5, 0x4B, 0x00, 0xD1, 0xC0, 0xA9, 0x40, 0x81, 0x80, 0x81, 0x00, 0x71, 0x4F,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C,
    0x45, 0x00, 0x20, 0xC2, 0x31, 0x00, 0x00, 0x1E, 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20,
    0x6E, 0x28, 0x55, 0x00, 0x20, 0xC2, 0x31, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0xFC, 0x00, 0x53,
    0x41, 0x4D, 0x5A, 0x48, 0x45, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xFD,
    0x00, 0x1D, 0x78, 0x1F, 0x8C, 0x3C, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0xF9,
    0x02, 0x03, 0x2B, 0xF4, 0x4C, 0x10, 0x05, 0x04, 0x03, 0x02, 0x01, 0x5D, 0x5E, 0x5F, 0x20, 0x21,
    0x22, 0x23, 0x09, 0x07, 0x07, 0x83, 0x01, 0x00, 0x00, 0x6D, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x38,
    0x3C, 0x20, 0x00, 0x60, 0x01, 0x02, 0x03, 0xE3, 0x0E, 0x60, 0x61, 0x35, 0x2F, 0x00, 0xA0, 0xA0,
    0xA0, 0x29, 0x50, 0x30, 0x20, 0x35, 0x00, 0x80, 0x68, 0x21, 0x00, 0x00, 0x1A, 0x71, 0x34, 0x00,
    0xA0, 0xA0, 0x40, 0x2E, 0x60, 0x30, 0x20, 0x36, 0x00, 0x80, 0x90, 0x21, 0x00, 0x00, 0x1A, 0x04,
    0x74, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C, 0x45, 0x00, 0xE0, 0x0E, 0x11, 0x00, 0x00,
    0x1E, 0x06, 0x3B, 0x00, 0xA0, 0xF0, 0x70, 0x3E, 0x80, 0x30, 0x20, 0x35, 0x00, 0xC0, 0x1C, 0x32,
    0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x59,
};
static const uint8_t kDpEdidPixio[384] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x43, 0x0F, 0x00, 0x27, 0x00, 0x00, 0x00, 0x00,
    0x16, 0x22, 0x01, 0x03, 0x80, 0x3C, 0x21, 0x78, 0x2A, 0x64, 0xC8, 0xAC, 0x50, 0x45, 0xA4, 0x25,
    0x09, 0x4F, 0x4F, 0xAD, 0xCF, 0x00, 0x81, 0x80, 0x95, 0x00, 0xB3, 0x00, 0xD1, 0xC0, 0x71, 0x4F,
    0xA9, 0xC0, 0xB3, 0x3C, 0xD1, 0xFC, 0x08, 0xE8, 0x00, 0x30, 0xF2, 0x70, 0x5A, 0x80, 0xB0, 0x58,
    0x8A, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00, 0x1A, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40,
    0x58, 0x2C, 0x45, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00, 0x1A, 0x00, 0x00, 0x00, 0xFD, 0x00, 0x30,
    0xA0, 0x6C, 0xFF, 0x95, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xFC,
    0x00, 0x50, 0x58, 0x32, 0x37, 0x55, 0x20, 0x57, 0x61, 0x76, 0x65, 0x0A, 0x20, 0x20, 0x02, 0x69,
    0x02, 0x03, 0x3F, 0x71, 0x4A, 0x01, 0x02, 0x03, 0x04, 0x90, 0x1F, 0x3F, 0x60, 0x61, 0x76, 0x23,
    0x09, 0x17, 0x07, 0x83, 0x01, 0x00, 0x00, 0x67, 0x03, 0x0C, 0x00, 0x20, 0x00, 0x18, 0x42, 0x6D,
    0xD8, 0x5D, 0xC4, 0x01, 0x78, 0x80, 0x67, 0x02, 0x00, 0x00, 0xC1, 0x67, 0x3F, 0xE3, 0x05, 0xE0,
    0x01, 0xE3, 0x0F, 0x30, 0x00, 0xE6, 0x06, 0x07, 0x01, 0x74, 0x72, 0x25, 0xE2, 0x00, 0xFF, 0x6A,
    0x5E, 0x00, 0xA0, 0xA0, 0xA0, 0x29, 0x50, 0x30, 0x20, 0x35, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00,
    0x1A, 0x70, 0xC2, 0x00, 0xA0, 0xA0, 0xA0, 0x55, 0x50, 0x30, 0x20, 0x35, 0x00, 0x55, 0x4C, 0x21,
    0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x82,
    0x70, 0x12, 0x79, 0x03, 0x00, 0x03, 0x01, 0x28, 0x5E, 0xF2, 0x01, 0x04, 0xFF, 0x0E, 0x9F, 0x00,
    0x2F, 0x80, 0x1F, 0x00, 0x6F, 0x08, 0x36, 0x00, 0x02, 0x00, 0x04, 0x00, 0xA1, 0x41, 0x02, 0x04,
    0xFF, 0x0E, 0x7F, 0x01, 0x2F, 0x80, 0x1F, 0x00, 0x6F, 0x08, 0x1B, 0x00, 0x02, 0x00, 0x04, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE9, 0x90,
};

int
main (void)
{
  // ---- AUX：请求的编码、数据的装拆、应答的判读 ------------------------------------------------------------------
  Section("DPA-OUT-CTRL-AUX");
  {
    static const unsigned char bytes[16] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
                                             0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xF0, 0x0F };
    uint32_t words[4];
    unsigned char back[16];

    Check(RkgDpCalcAuxCmd(RKG_DP_AUX_NATIVE_READ, 0x00000, 16) == 0x9000000Fu, "native read of 16 bytes at 0: 0x9000000F");
    Check(RkgDpCalcAuxCmd(RKG_DP_AUX_NATIVE_WRITE, 0x00100, 2) == 0x80010001u, "native write of 2 bytes at 0x100: 0x80010001");
    Check(RkgDpCalcAuxCmd(RKG_DP_AUX_NATIVE_READ, 0x00202, 6) == 0x90020205u, "native read of 6 bytes at 0x202: 0x90020205");
    Check(RkgDpCalcAuxCmd(RKG_DP_AUX_I2C_READ | RKG_DP_AUX_I2C_MOT, 0x50, 16) == 0x5000500Fu,
          "i2c read with mot of 16 bytes at 0x50: 0x5000500F");
    Check(RkgDpCalcAuxCmd(RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT, 0x30, 1) == 0x40003000u,
          "i2c write with mot of the segment pointer: 0x40003000");
    Check(RkgDpCalcAuxCmd(RKG_DP_AUX_I2C_READ, 0x50, 0) == 0x10005010u, "zero-length i2c read sets address-only: 0x10005010");
    Check(RkgDpCalcAuxCmd(RKG_DP_AUX_NATIVE_READ, 0xFFFFF, 1) == 0x9FFFFF00u, "20-bit address fills bit27:8");
    Check(RkgDpCalcAuxIsRead(RKG_DP_AUX_NATIVE_READ) == 1 && RkgDpCalcAuxIsRead(RKG_DP_AUX_I2C_READ | RKG_DP_AUX_I2C_MOT) == 1 &&
          RkgDpCalcAuxIsRead(RKG_DP_AUX_NATIVE_WRITE) == 0 && RkgDpCalcAuxIsRead(RKG_DP_AUX_I2C_WRITE) == 0, "read requests have bit0 set");

    RkgDpCalcAuxPack(bytes, 16, words);
    Check(words[0] == 0x44332211u && words[1] == 0x88776655u && words[2] == 0xCCBBAA99u && words[3] == 0x0FF0EEDDu,
          "16 bytes pack little-endian into four words");
    RkgDpCalcAuxPack(bytes, 5, words);
    Check(words[0] == 0x44332211u && words[1] == 0x00000055u && words[2] == 0 && words[3] == 0, "5 bytes: the rest is zero");
    RkgDpCalcAuxPack(bytes, 16, words);
    memset(back, 0, sizeof(back));
    RkgDpCalcAuxUnpack(words, back, 16);
    Check(memcmp(back, bytes, 16) == 0, "unpack returns the packed bytes");
    memset(back, 0xEE, sizeof(back));
    RkgDpCalcAuxUnpack(words, back, 3);
    Check(back[2] == 0x33 && back[3] == 0xEE, "unpack writes only the requested bytes");

    // AUX_STATUS：bit23:19 读到的字节数加 1、bit17 超时、bit7:4 应答。
    Check(RkgDpCalcAuxResult(0x00880000u, RKG_DP_AUX_NATIVE_READ, 16) == RKG_DP_AUX_OK, "native read ack with 16 bytes: ok");
    Check(RkgDpCalcAuxResult(0x00080000u, RKG_DP_AUX_NATIVE_READ, 16) == RKG_DP_AUX_SHORT, "ack with 0 bytes on a 16-byte read: short");
    Check(RkgDpCalcAuxResult(0x00380000u, RKG_DP_AUX_NATIVE_READ, 6) == RKG_DP_AUX_OK, "native read ack with 6 bytes: ok");
    Check(RkgDpCalcAuxResult(0x00020000u, RKG_DP_AUX_NATIVE_READ, 16) == RKG_DP_AUX_TIMEOUT, "timeout bit: timeout");
    Check(RkgDpCalcAuxResult(0x00000010u, RKG_DP_AUX_NATIVE_WRITE, 2) == RKG_DP_AUX_NACK, "native reply 1: nack");
    Check(RkgDpCalcAuxResult(0x00000020u, RKG_DP_AUX_NATIVE_WRITE, 2) == RKG_DP_AUX_DEFER, "native reply 2: defer");
    Check(RkgDpCalcAuxResult(0x00000000u, RKG_DP_AUX_NATIVE_WRITE, 2) == RKG_DP_AUX_OK, "native write ack: ok");
    Check(RkgDpCalcAuxResult(0x00000040u, RKG_DP_AUX_I2C_READ, 16) == RKG_DP_AUX_NACK, "i2c reply 1: nack");
    Check(RkgDpCalcAuxResult(0x00000080u, RKG_DP_AUX_I2C_READ, 16) == RKG_DP_AUX_DEFER, "i2c reply 2: defer");
    Check(RkgDpCalcAuxResult(0x00000040u, RKG_DP_AUX_NATIVE_WRITE, 2) == RKG_DP_AUX_OK, "i2c reply bits do not apply to a native request");
    Check(RkgDpCalcAuxResult(0x00000020u, RKG_DP_AUX_I2C_READ, 16) == RKG_DP_AUX_DEFER, "aux-level defer on an i2c request: defer");
    Check(RkgDpCalcAuxResult(0x00000000u, RKG_DP_AUX_I2C_READ, 0) == RKG_DP_AUX_OK, "zero-length i2c read: no byte count check");
    Check(RkgDpCalcAuxResult(0x00880000u, RKG_DP_AUX_I2C_READ | RKG_DP_AUX_I2C_MOT, 16) == RKG_DP_AUX_OK, "i2c read ack with 16 bytes: ok");
  }

  // ---- DPCD 能力 ------------------------------------------------------------------------------------------------
  Section("DPA-OUT-CTRL-LINK capabilities");
  {
    // DP 1.2 的显示器：HBR2、4 通道、增强帧、TPS3、扩频、8b/10b。
    static const unsigned char dp12[16] = { 0x12, 0x14, 0xC4, 0x01, 0x01, 0x00, 0x01, 0x80, 0, 0, 0, 0, 0, 0, 0x00, 0 };
    // DP 1.4 的转接头：HBR3、4 通道、TPS4、有下行端口、训练间隔字段 4。
    static const unsigned char dp14[16] = { 0x14, 0x1E, 0xC4, 0x81, 0x01, 0x15, 0x01, 0x80, 0, 0, 0, 0, 0, 0, 0x04, 0 };
    // DP 1.1 的显示器：HBR、2 通道、增强帧；TPS3 位置 1 但 1.1 没有 TPS3。
    static const unsigned char dp11[16] = { 0x11, 0x0A, 0xC2, 0x00, 0x00, 0x00, 0x01, 0x00, 0, 0, 0, 0, 0, 0, 0x01, 0 };
    unsigned char bad[16];
    RKG_DP_CAPS caps;
    uint32_t rate;
    uint32_t lanes;
    unsigned int code;
    int known = 0;

    Check(RkgDpCalcParseCaps(dp12, &caps) == 1 && caps.Revision == 0x12u && caps.MaxRate == RKG_DP_RATE_HBR2 &&
          caps.MaxLanes == 4u, "dp 1.2 monitor: hbr2, 4 lanes");
    Check(caps.EnhancedFraming == 1u && caps.Tps3 == 1u && caps.Tps4 == 0u && caps.Ssc == 1u && caps.ChannelCoding == 1u &&
          caps.IsBranch == 0u && caps.TrainingInterval == 0u, "dp 1.2 monitor: enhanced framing, tps3, ssc, not a branch");
    Check(RkgDpCalcEqPattern(&caps) == RKG_DP_TPS_3, "dp 1.2 monitor equalizes with tps3");
    Check(RkgDpCalcMstNeedCap(caps.Revision) == 1u, "dp 1.2 monitor: read mstm_cap");
    Check(RkgDpCalcCrDelayUs(&caps) == 100u && RkgDpCalcEqDelayUs(&caps) == 400u, "interval 0: 100 us and 400 us");
    RkgDpCalcLinkLimits(&caps, 2, &rate, &lanes);
    Check(rate == RKG_DP_RATE_HBR2 && lanes == 2u, "limits with a 2-lane connector: hbr2 x 2");
    RkgDpCalcLinkLimits(&caps, 4, &rate, &lanes);
    Check(rate == RKG_DP_RATE_HBR2 && lanes == 4u, "limits with a 4-lane connector: hbr2 x 4");

    Check(RkgDpCalcParseCaps(dp14, &caps) == 1 && caps.MaxRate == RKG_DP_RATE_HBR3 && caps.Tps4 == 1u && caps.IsBranch == 1u &&
          caps.TrainingInterval == 4u, "dp 1.4 adapter: hbr3, tps4, branch, interval 4");
    Check(RkgDpCalcEqPattern(&caps) == RKG_DP_TPS_4, "dp 1.4 adapter equalizes with tps4");
    Check(RkgDpCalcMstNeedCap(caps.Revision) == 1u, "dp 1.4 adapter: read mstm_cap");
    Check(RkgDpCalcCrDelayUs(&caps) == 100u && RkgDpCalcEqDelayUs(&caps) == 16000u, "dp 1.4, interval 4: cr 100 us, eq 16 ms");

    Check(RkgDpCalcParseCaps(dp11, &caps) == 1 && caps.MaxRate == RKG_DP_RATE_HBR && caps.MaxLanes == 2u &&
          caps.EnhancedFraming == 1u && caps.Tps3 == 0u && caps.Ssc == 0u, "dp 1.1 monitor: hbr, 2 lanes, the tps3 bit is ignored");
    Check(RkgDpCalcEqPattern(&caps) == RKG_DP_TPS_2, "dp 1.1 monitor equalizes with tps2");
    Check(RkgDpCalcMstNeedCap(caps.Revision) == 0u, "dp 1.1 monitor: do not read mstm_cap");
    Check(RkgDpCalcCrDelayUs(&caps) == 4000u && RkgDpCalcEqDelayUs(&caps) == 4000u, "dp 1.1, interval 1: 4 ms each");
    RkgDpCalcLinkLimits(&caps, 4, &rate, &lanes);
    Check(rate == RKG_DP_RATE_HBR && lanes == 2u, "limits: the monitor's 2 lanes win over the connector's 4");

    memcpy(bad, dp12, 16); bad[0] = 0x00;
    Check(RkgDpCalcParseCaps(bad, &caps) == 0, "revision 0 rejected");
    memcpy(bad, dp12, 16); bad[1] = 0x08;
    Check(RkgDpCalcParseCaps(bad, &caps) == 0, "unknown rate code 0x08 rejected");
    memcpy(bad, dp12, 16); bad[2] = 0xC3;
    Check(RkgDpCalcParseCaps(bad, &caps) == 0, "3 lanes rejected");
    memcpy(bad, dp12, 16); bad[2] = 0x80;
    Check(RkgDpCalcParseCaps(bad, &caps) == 0, "0 lanes rejected");
    memcpy(bad, dp12, 16); bad[2] = 0x81;
    Check(RkgDpCalcParseCaps(bad, &caps) == 1 && caps.MaxLanes == 1u, "1 lane accepted");

    // 能力区 0x007 的 bit6（MSA_TIMING_PAR_IGNORED）：可变刷新率的第一个链路条件，其它位不影响它。
    memcpy(bad, dp12, 16); bad[7] = 0x40;
    Check(RkgDpCalcParseCaps(bad, &caps) == 1 && caps.MsaTimingParIgnored == 1u,
          "dpcd 0x007 = 0x40: the sink ignores the msa timing parameters");
    memcpy(bad, dp12, 16); bad[7] = 0x00;
    Check(RkgDpCalcParseCaps(bad, &caps) == 1 && caps.MsaTimingParIgnored == 0u,
          "dpcd 0x007 = 0x00: not declared");
    memcpy(bad, dp12, 16); bad[7] = 0xC1;
    Check(RkgDpCalcParseCaps(bad, &caps) == 1 && caps.MsaTimingParIgnored == 1u,
          "dpcd 0x007 = 0xC1: bit 6 set among the down stream port count bits");
    Check(RkgDpCalcParseCaps(dp14, &caps) == 1 && caps.MsaTimingParIgnored == 0u,
          "dp 1.4 adapter with 0x007 = 0x80: bit 6 is not set");

    // 速率码 0～0xFF 里只有四个取值认识。
    for (code = 0; code < 256u; code++) {
      if (RkgDpCalcRateFromBwCode(code) != 0) {
        known++;
      }
    }
    Check(known == 4, "rate codes: %d known (want 4)", known);
    Check(RkgDpCalcRateFromBwCode(0x06) == 162000u && RkgDpCalcRateFromBwCode(0x0A) == 270000u &&
          RkgDpCalcRateFromBwCode(0x14) == 540000u && RkgDpCalcRateFromBwCode(0x1E) == 810000u, "rate codes 0x06, 0x0A, 0x14, 0x1E");
    Check(RkgDpCalcBwCode(162000) == 0x06 && RkgDpCalcBwCode(270000) == 0x0A && RkgDpCalcBwCode(540000) == 0x14 &&
          RkgDpCalcBwCode(810000) == 0x1E, "rate back to the dpcd code");
    Check(RkgDpCalcRateDown(810000) == 540000u && RkgDpCalcRateDown(540000) == 270000u && RkgDpCalcRateDown(270000) == 162000u &&
          RkgDpCalcRateDown(162000) == 0u && RkgDpCalcRateDown(123456) == 0u, "one step down; nothing below rbr");
    Check(RkgDpCalcSinkCount(0x00) == 0u && RkgDpCalcSinkCount(0x01) == 1u && RkgDpCalcSinkCount(0x41) == 1u &&
          RkgDpCalcSinkCount(0x81) == 65u && RkgDpCalcSinkCount(0x3F) == 63u, "sink count: bit5:0 plus bit7 as the seventh bit");
    Check(RkgDpCalcXmitEnable(1) == 0x1u && RkgDpCalcXmitEnable(2) == 0x3u && RkgDpCalcXmitEnable(4) == 0xFu &&
          RkgDpCalcXmitEnable(3) == 0u && RkgDpCalcXmitEnable(0) == 0u, "transmit enable bits for 1, 2, 4 lanes");
  }

  // ---- 硬件流数与对端多流能力 -----------------------------------------------------------------------------------
  Section("DPA-OUT-MST");
  {
    // 无开发板读数；输入采用 TRM 9.4 的复位值与 DPCD 字节的全部取值。
    static const uint32_t hardware[][3] = {
      { 0x02212D0D, 1, 4 }, { 0x02222D0D, 2, 4 }, { 0x02242D0D, 4, 4 },
      { 0x00000000, 0, 0 }, { 0xFFFFFFFF, 7, 7 }
    };
    static const uint32_t revisions[][2] = { { 0x00, 0 }, { 0x11, 0 }, { 0x12, 1 }, { 0x14, 1 }, { 0xFF, 1 } };
    static const uint32_t capabilities[][2] = {
      { 0x00, RKG_DP_MST_SST }, { 0x01, RKG_DP_MST_MST }, { 0x02, RKG_DP_MST_SST_SIDEBAND },
      { 0x03, RKG_DP_MST_MST }, { 0xFC, RKG_DP_MST_SST }, { 0xFF, RKG_DP_MST_MST }
    };
    static const uint32_t controls[][2] = { { 0x00, 0 }, { 0x01, 1 }, { 0x06, 0 }, { 0x07, 1 }, { 0xFE, 0 }, { 0xFF, 1 } };
    uint32_t index;
    uint32_t kind;
    uint32_t needCap = 0;
    uint32_t sst = 0;
    uint32_t mst = 0;
    uint32_t sideband = 0;
    uint32_t needClear = 0;

    for (index = 0; index < sizeof(hardware) / sizeof(hardware[0]); index++) {
      Check(RkgDpCalcHwStreams(hardware[index][0]) == hardware[index][1] &&
            RkgDpCalcHwPixelMode(hardware[index][0]) == hardware[index][2],
            "config1 0x%08x: streams %u, pixel mode %u", hardware[index][0], hardware[index][1], hardware[index][2]);
    }
    for (index = 0; index < sizeof(revisions) / sizeof(revisions[0]); index++) {
      Check(RkgDpCalcMstNeedCap(revisions[index][0]) == revisions[index][1],
            "revision 0x%02x: need mstm_cap %u", revisions[index][0], revisions[index][1]);
    }
    for (index = 0; index < sizeof(capabilities) / sizeof(capabilities[0]); index++) {
      Check(RkgDpCalcMstKind(capabilities[index][0]) == capabilities[index][1],
            "mstm_cap 0x%02x: kind %u", capabilities[index][0], capabilities[index][1]);
    }
    for (index = 0; index < sizeof(controls) / sizeof(controls[0]); index++) {
      Check(RkgDpCalcMstNeedClear(controls[index][0]) == controls[index][1],
            "mstm_ctrl 0x%02x: need clear %u", controls[index][0], controls[index][1]);
    }
    for (index = 0; index <= 0xFFu; index++) {
      needCap += RkgDpCalcMstNeedCap(index);
      kind = RkgDpCalcMstKind(index);
      sst += kind == RKG_DP_MST_SST;
      mst += kind == RKG_DP_MST_MST;
      sideband += kind == RKG_DP_MST_SST_SIDEBAND;
      needClear += RkgDpCalcMstNeedClear(index);
    }
    Check(needCap == 238u, "revisions 0x00..0xff: %u read mstm_cap (want 238)", needCap);
    Check(sst == 64u && mst == 128u && sideband == 64u,
          "mstm_cap 0x00..0xff: sst %u, mst %u, sst-sideband %u (want 64, 128, 64)", sst, mst, sideband);
    Check(needClear == 128u, "mstm_ctrl 0x00..0xff: %u need clear (want 128)", needClear);
  }

  // ---- 带宽与降速 -----------------------------------------------------------------------------------------------
  Section("DPA-OUT-CTRL-LINK bandwidth");
  {
    // 引脚分配 D（2 通道）、HBR3：上限 2 × 810 000 = 1 620 000。
    Check(RkgDpCalcBandwidthOk(533250, 24, 2, RKG_DP_RATE_HBR3) == 1, "3840x2160@60 cvt-rb (533.25 MHz) fits 2 x hbr3");
    Check(RkgDpCalcBandwidthOk(594000, 24, 2, RKG_DP_RATE_HBR3) == 0, "3840x2160@60 cea (594 MHz) does not fit 2 x hbr3");
    Check(RkgDpCalcBandwidthOk(594000, 24, 4, RKG_DP_RATE_HBR3) == 1, "it fits 4 x hbr3");
    Check(RkgDpCalcBandwidthOk(594000, 24, 4, RKG_DP_RATE_HBR2) == 1, "and 4 x hbr2 (1 782 000 <= 2 160 000)");
    Check(RkgDpCalcBandwidthOk(594000, 24, 4, RKG_DP_RATE_HBR) == 0, "but not 4 x hbr");
    Check(RkgDpCalcBandwidthOk(148500, 24, 2, RKG_DP_RATE_HBR) == 1 && RkgDpCalcBandwidthOk(148500, 24, 2, RKG_DP_RATE_RBR) == 0,
          "1920x1080@60 fits 2 x hbr, not 2 x rbr");
    Check(RkgDpCalcBandwidthOk(540000, 24, 2, RKG_DP_RATE_HBR3) == 1 && RkgDpCalcBandwidthOk(540001, 24, 2, RKG_DP_RATE_HBR3) == 0,
          "the limit itself fits, one kHz more does not");
    Check(RkgDpCalcDowngrade(RKG_DP_RATE_HBR3, 148500, 24, 4) == RKG_DP_RATE_HBR2, "1080p on 4 lanes: hbr3 -> hbr2");
    Check(RkgDpCalcDowngrade(RKG_DP_RATE_HBR, 148500, 24, 4) == RKG_DP_RATE_RBR, "1080p on 4 lanes: hbr -> rbr still fits");
    Check(RkgDpCalcDowngrade(RKG_DP_RATE_RBR, 148500, 24, 4) == 0u, "nothing below rbr");
    Check(RkgDpCalcDowngrade(RKG_DP_RATE_HBR3, 533250, 24, 2) == 0u, "4k60 on 2 lanes: hbr2 would not fit, training fails");
    Check(RkgDpCalcDowngrade(RKG_DP_RATE_HBR, 148500, 24, 2) == 0u, "1080p on 2 lanes: rbr would not fit");
    // 降不了档时同一速率再来至多两次。开发板读数：3840x2160@60（594 MHz，RGB 8 位）在 4 x 540000 上通道均衡没过，
    // 降到 270000 装不下，先同一速率再来；能降档的 1080p 照降档走，不在同一速率重来。
    Check(RkgDpCalcDowngrade(RKG_DP_RATE_HBR2, 594000, 24, 4) == 0u &&
          RkgDpCalcTrainAgain(RkgDpCalcDowngrade(RKG_DP_RATE_HBR2, 594000, 24, 4), 0u) == 1u,
          "4k60 on 4 lanes at hbr2: no lower rate, train again at the same rate");
    Check(RkgDpCalcTrainAgain(0u, 1u) == 1u && RkgDpCalcTrainAgain(0u, 2u) == 0u,
          "same-rate retries stop after two (retry 1 allowed, retry 3 not)");
    Check(RkgDpCalcTrainAgain(RkgDpCalcDowngrade(RKG_DP_RATE_HBR2, 148500, 24, 4), 0u) == 0u,
          "1080p on 4 lanes at hbr2 downgrades instead of retrying at the same rate");
  }

  // ---- 链路训练：图样、状态与调整 -------------------------------------------------------------------------------
  Section("DPA-OUT-CTRL-LINK training");
  {
    static const unsigned char crOnly[6] = { 0x11, 0x11, 0x00, 0x00, 0x00, 0x00 };
    static const unsigned char crTwo[6] = { 0x11, 0x00, 0x00, 0x00, 0x00, 0x00 };
    static const unsigned char crLane1Lost[6] = { 0x01, 0x11, 0x00, 0x00, 0x00, 0x00 };
    static const unsigned char eqDone[6] = { 0x77, 0x77, 0x01, 0x00, 0x00, 0x00 };
    static const unsigned char eqNoAlign[6] = { 0x77, 0x77, 0x00, 0x00, 0x00, 0x00 };
    static const unsigned char eqTwo[6] = { 0x77, 0x00, 0x01, 0x00, 0x00, 0x00 };
    static const unsigned char eqNoSymbol[6] = { 0x37, 0x77, 0x01, 0x00, 0x00, 0x00 };
    // 开发板实测（Pixio PX27U Wave）：第一次训练通过、守护看到链路丢失、重训成功。守护日志只写前三个状态字节；
    // 77 77 80 的后三个字节没有实测值，置 0——健康判断不看它们。
    static const unsigned char boardTrainOk[6] = { 0x77, 0x77, 0x01, 0x00, 0xBB, 0x99 };
    static const unsigned char boardLinkLost[6] = { 0x77, 0x77, 0x80, 0x00, 0x00, 0x00 };
    static const unsigned char boardRetrainOk[6] = { 0x77, 0x77, 0x81, 0x00, 0x55, 0x55 };
    // 调整请求：每通道四位，低两位摆幅、高两位预加重。0x66 是摆幅 2、预加重 1；0xF3 是通道 2 摆幅 3、
    // 通道 3 摆幅 3 加预加重 3。
    static const unsigned char adjust[6] = { 0, 0, 0, 0, 0x66, 0xF3 };
    RKG_DP_TRAIN_SET set;
    RKG_DP_WATCH_RESULT boardFailure;
    unsigned int pattern;
    int scrambled = 0;
    // 同一次点亮的日志行首时刻（秒）折成 100 ns：第一次训练通过 9899.745920，第一次链路丢失 11128.628359。
    uint64_t boardTrained100ns = 98997459200ull;
    uint64_t boardLost100ns = 111286283590ull;

    // 训练图样 0～4 各输入一遍。
    Check(RkgDpCalcPatternSet(RKG_DP_TPS_NONE) == 0x00 && RkgDpCalcPatternSet(RKG_DP_TPS_1) == 0x21 &&
          RkgDpCalcPatternSet(RKG_DP_TPS_2) == 0x22 && RkgDpCalcPatternSet(RKG_DP_TPS_3) == 0x23 &&
          RkgDpCalcPatternSet(RKG_DP_TPS_4) == 0x07, "training_pattern_set: 0x00, 0x21, 0x22, 0x23, 0x07");
    for (pattern = 0; pattern <= 4u; pattern++) {
      if (RkgDpCalcScrambleOff(pattern) == 0) {
        scrambled++;
      }
    }
    Check(scrambled == 2, "scrambling stays on for no pattern and tps4 only (%d of 5)", scrambled);

    Check(RkgDpCalcClockRecoveryOk(crOnly, 4) == 1 && RkgDpCalcChannelEqOk(crOnly, 4) == 0, "cr done on 4 lanes, eq not yet");
    Check(RkgDpCalcClockRecoveryOk(crTwo, 2) == 1 && RkgDpCalcClockRecoveryOk(crTwo, 4) == 0, "cr done on 2 lanes is not done for 4");
    Check(RkgDpCalcClockRecoveryOk(crLane1Lost, 4) == 0 && RkgDpCalcClockRecoveryOk(crLane1Lost, 1) == 1, "lane 1 without cr");
    Check(RkgDpCalcChannelEqOk(eqDone, 4) == 1 && RkgDpCalcClockRecoveryOk(eqDone, 4) == 1, "eq done on 4 lanes");
    Check(RkgDpCalcChannelEqOk(eqNoAlign, 4) == 0, "no interlane alignment: eq not done");
    Check(RkgDpCalcChannelEqOk(eqTwo, 2) == 1 && RkgDpCalcChannelEqOk(eqTwo, 4) == 0, "eq done on 2 lanes is not done for 4");
    Check(RkgDpCalcChannelEqOk(eqNoSymbol, 4) == 0, "lane 0 without symbol lock: eq not done");
    Check(RkgDpCalcLaneStatus(eqNoSymbol, 0) == 0x7u && RkgDpCalcLaneStatus(eqNoSymbol, 1) == 0x3u &&
          RkgDpCalcLaneStatus(eqNoSymbol, 2) == 0x7u, "lane status nibbles: low nibble is the even lane");

    // 三组开发板实测字节按原样输入。bit7 是 LINK_STATUS_UPDATED：77 77 81 与 77 77 01 都是健康链路，77 77 80
    // 没有通道间对齐，是丢失。
    Check(RkgDpCalcChannelEqOk(boardTrainOk, 4) == 1 && RkgDpCalcInterlaneAligned(boardTrainOk) == 1 &&
          RkgDpCalcLinkStatusUpdated(boardTrainOk) == 0, "board status 77 77 01 00 bb 99: trained link is healthy");
    Check(RkgDpCalcChannelEqOk(boardLinkLost, 4) == 0 && RkgDpCalcInterlaneAligned(boardLinkLost) == 0 &&
          RkgDpCalcLinkStatusUpdated(boardLinkLost) == 1, "board status 77 77 80: interlane alignment lost, status just updated");
    Check(RkgDpCalcChannelEqOk(boardRetrainOk, 4) == 1 && RkgDpCalcInterlaneAligned(boardRetrainOk) == 1 &&
          RkgDpCalcLinkStatusUpdated(boardRetrainOk) == 1, "board status 77 77 81 00 55 55: updated bit does not fail a healthy link");
    Check(RkgDpCalcElapsedMs100ns(boardTrained100ns, boardLost100ns) == 1228882u,
          "board interval 9899.745920 -> 11128.628359 is %u ms since last training (want 1228882)",
          RkgDpCalcElapsedMs100ns(boardTrained100ns, boardLost100ns));
    Check(RkgDpCalcElapsedMs100ns(0, boardLost100ns) == 0u && RkgDpCalcElapsedMs100ns(boardLost100ns, boardTrained100ns) == 0u,
          "no successful training or a backwards timestamp gives 0 ms");

    // 守护重训沿用上一次训练通过的速率；还没有有效记录时回到上限。
    Check(RkgDpCalcRetrainStartRate(RKG_DP_RATE_HBR2, RKG_DP_RATE_HBR3) == RKG_DP_RATE_HBR2,
          "retraining after a link trained at hbr2 starts at hbr2, not hbr3");
    Check(RkgDpCalcRetrainStartRate(RKG_DP_RATE_RBR, RKG_DP_RATE_HBR3) == RKG_DP_RATE_RBR,
          "retraining after a link trained at rbr starts at rbr");
    Check(RkgDpCalcRetrainStartRate(0u, RKG_DP_RATE_HBR3) == RKG_DP_RATE_HBR3 &&
          RkgDpCalcRetrainStartRate(123456u, RKG_DP_RATE_HBR3) == RKG_DP_RATE_HBR3,
          "without a valid current rate the retrain falls back to the maximum");

    // 第三次守护后的开发板结果：重训在 link-configure 失败，NTSTATUS 0xC00000B5；这一拍要进入断开处置。
    memset(&boardFailure, 0, sizeof(boardFailure));
    boardFailure.Retrained = 1u;
    boardFailure.TrainStage = RKG_DP_TRAIN_STAGE_LINK_CONFIGURE;
    boardFailure.TrainStatus = 0xC00000B5u;
    Check(strcmp(RkgDpCalcTrainStageName(boardFailure.TrainStage), "link-configure") == 0 &&
          strcmp(RkgDpCalcTrainStageName(RKG_DP_TRAIN_STAGE_CHANNEL_EQ), "channel-equalization") == 0,
          "failure stage names for the disconnect log");
    Check(boardFailure.TrainStatus == 0xC00000B5u &&
          RkgDpCalcWatchAction(boardFailure.TrainStatus, 0u, boardFailure.Retrained) == RKG_DP_WATCH_ACTION_DISCONNECT_RETRAIN_FAIL,
          "board retrain failure at link-configure (ntstatus 0x%08x) goes to disconnect", boardFailure.TrainStatus);
    Check(RkgDpCalcWatchAction(boardFailure.TrainStatus, 0u, 0u) == RKG_DP_WATCH_ACTION_READ_AGAIN,
          "the same ntstatus on the initial link-status read is not a retrain failure: read again next tick");
    Check(RkgDpCalcWatchAction(0u, 0u, 0u) == RKG_DP_WATCH_ACTION_NONE,
          "status_success without a retrain: no action");
    Check(RkgDpCalcWatchAction(0u, 1u, 0u) == RKG_DP_WATCH_ACTION_DISCONNECT_SINK_GONE,
          "branch device without a sink goes to disconnect");
    Check(RkgDpCalcWatchAction(0u, 0u, 1u) == RKG_DP_WATCH_ACTION_NONE,
          "a successful retrain leaves the target connected");

    memset(&set, 0, sizeof(set));
    Check(RkgDpCalcAdjust(adjust, 4, &set) == 1, "a request that differs from the current setting reports a change");
    Check(set.Swing[0] == 2 && set.PreEmphasis[0] == 1 && set.SwingMax[0] == 0 && set.PreMax[0] == 0, "lane 0: swing 2, pre 1");
    Check(set.Swing[1] == 2 && set.PreEmphasis[1] == 1, "lane 1: swing 2, pre 1");
    Check(set.Swing[2] == 3 && set.PreEmphasis[2] == 0 && set.SwingMax[2] == 1, "lane 2: swing 3 is the maximum");
    Check(set.Swing[3] == 0 && set.PreEmphasis[3] == 3 && set.PreMax[3] == 1 && set.SwingMax[3] == 0,
          "lane 3: swing 3 + pre 3 requested, swing limited to 0, pre at maximum");
    Check(RkgDpCalcTrainLaneSet(&set, 0) == 0x0A && RkgDpCalcTrainLaneSet(&set, 2) == 0x07 && RkgDpCalcTrainLaneSet(&set, 3) == 0x38,
          "training_lane_set bytes: 0x0A, 0x07, 0x38");
    Check(RkgDpCalcAdjust(adjust, 2, &set) == 0, "the same request on lanes 0 and 1 again: no change");
    memset(&set, 0, sizeof(set));
    Check(RkgDpCalcAdjust(crOnly, 4, &set) == 0 && RkgDpCalcTrainLaneSet(&set, 0) == 0x00, "all-zero request against all-zero setting: no change");
    // 摆幅与预加重各 0～3 的十六种请求：结果的两者之和都不超过 3。
    {
      unsigned char one[6] = { 0, 0, 0, 0, 0, 0 };
      unsigned int request;
      int bad = 0;
      for (request = 0; request < 16u; request++) {
        one[4] = (unsigned char)request;
        memset(&set, 0, sizeof(set));
        (void)RkgDpCalcAdjust(one, 1, &set);
        if (set.Swing[0] + set.PreEmphasis[0] > 3 || set.PreEmphasis[0] != ((request >> 2) & 3u)) {
          bad++;
        }
      }
      Check(bad == 0, "all 16 swing/pre-emphasis requests stay within a sum of 3 and keep the requested pre-emphasis (%d bad)", bad);
    }
  }

  // ---- 时序的核对 -----------------------------------------------------------------------------------------------
  Section("DPA-OUT-TGT-MODE timing");
  {
    RKG_DP_TIMING timing;

    Check(RkgDpCalcTimingCheck(&g1080p60) == RKG_DP_TIMING_OK && RkgDpCalcTimingCheck(&g1440p60) == RKG_DP_TIMING_OK &&
          RkgDpCalcTimingCheck(&g2160p30) == RKG_DP_TIMING_OK && RkgDpCalcTimingCheck(&g2160p60) == RKG_DP_TIMING_OK,
          "the four standard timings pass");
    timing = g1080p60; timing.Interlaced = 1;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_INTERLACED, "interlaced rejected");
    timing = g1080p60; timing.HFrontPorch = 87;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_HFP_ODD, "odd horizontal front porch rejected");
    timing = g1080p60; timing.HSync = 8;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_HSYNC, "hsync of 8 rejected");
    timing.HSync = 9;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_OK, "hsync of 9 accepted");
    timing = g1080p60; timing.HBackPorch = 15;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_HBP, "back porch of 15 rejected");
    timing.HBackPorch = 16;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_OK, "back porch of 16 accepted");
    timing = g2160p60; timing.HActive = 4097;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_TOO_LARGE, "4097 active columns rejected");
    timing = g2160p60; timing.HActive = 4096; timing.VActive = 2304;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_OK, "4096x2304 accepted");
    timing.VActive = 2305;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_TOO_LARGE, "2305 active lines rejected");
    timing = g1080p60; timing.ClockKhz = 0;
    Check(RkgDpCalcTimingCheck(&timing) == RKG_DP_TIMING_EMPTY, "zero pixel clock rejected");
  }

  // ---- 视频参数 -------------------------------------------------------------------------------------------------
  Section("DPA-OUT-CTRL-VIDEO");
  {
    RKG_DP_VIDEO_REGS regs;

    // 1920×1080@60，4 通道 HBR2：每 TU 平均 13.2 字节。
    memset(&regs, 0, sizeof(regs));
    Check(RkgDpCalcVideo(&g1080p60, RKG_DP_RATE_HBR2, 4, &regs) == 1, "1080p60 on 4 x hbr2 computed");
    Check(regs.VsampleCtrl == 0x00410000u, "vsample_ctrl: quad pixel, rgb 8 bpc mapping = 0x%08X (want 0x00410000)", regs.VsampleCtrl);
    Check(regs.Polarity == 0x3u, "both syncs positive");
    Check(regs.Config1 == 0x07800460u, "video_config1 0x%08X (want 0x07800460: 1920 active, 280 blank)", regs.Config1);
    Check(regs.Config2 == 0x002D0438u, "video_config2 0x%08X (want 0x002D0438: 45 blank, 1080 active)", regs.Config2);
    Check(regs.Config3 == 0x002C0058u, "video_config3 0x%08X (want 0x002C0058: hsync 44, front porch 88)", regs.Config3);
    Check(regs.Config4 == 0x00050004u, "video_config4 0x%08X (want 0x00050004: vsync 5, front porch 4)", regs.Config4);
    Check(regs.Msa1 == 0x002900C0u, "msa1 0x%08X (want 0x002900C0: vstart 41, hstart 192)", regs.Msa1);
    Check(regs.Msa2 == 0x20000000u && regs.Msa3 == 0u, "misc0 = rgb 8 bpc, misc1 = 0");
    Check(regs.AverageBytesPerTu == 13u && regs.AverageBytesPerTuFrac == 2u, "average bytes per tu %u.%u (want 13.2)",
          regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac);
    Check(regs.InitThreshold == 40u && regs.Config5 == 0x0002140Du, "init threshold %u, video_config5 0x%08X (want 40, 0x0002140D)",
          regs.InitThreshold, regs.Config5);
    Check(regs.HblankInterval == 0x000100FEu, "hblank interval 0x%08X (want 0x000100FE: 254 symbols, enabled)", regs.HblankInterval);

    // 同一模式，2 通道 HBR：每 TU 平均 52.8 字节。
    Check(RkgDpCalcVideo(&g1080p60, RKG_DP_RATE_HBR, 2, &regs) == 1 && regs.AverageBytesPerTu == 52u &&
          regs.AverageBytesPerTuFrac == 8u, "1080p60 on 2 x hbr: %u.%u bytes per tu (want 52.8)",
          regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac);
    Check(regs.HblankInterval == 0x0001007Fu, "hblank interval 0x%08X (want 0x0001007F: 127 symbols)", regs.HblankInterval);

    // 3840×2160@60 的缩减消隐时序，2 通道 HBR3（引脚分配 D 的上限）：每 TU 平均 63.2 字节，接近 64 的上限。
    Check(RkgDpCalcVideo(&g2160p60, RKG_DP_RATE_HBR3, 2, &regs) == 1 && regs.AverageBytesPerTu == 63u &&
          regs.AverageBytesPerTuFrac == 2u, "4k60 cvt-rb on 2 x hbr3: %u.%u bytes per tu (want 63.2)",
          regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac);
    Check(regs.Config5 == 0x0002143Fu, "video_config5 0x%08X (want 0x0002143F)", regs.Config5);
    Check(regs.HblankInterval == 0x0001003Cu, "hblank interval 0x%08X (want 0x0001003C: 60 symbols)", regs.HblankInterval);
    Check(regs.Polarity == 0x2u, "hsync positive, vsync negative");
    Check(regs.Config1 == 0x0F000280u, "video_config1 0x%08X (want 0x0F000280: 3840 active, 160 blank)", regs.Config1);

    // 同一模式，4 通道 HBR3：31.6 字节。
    Check(RkgDpCalcVideo(&g2160p60, RKG_DP_RATE_HBR3, 4, &regs) == 1 && regs.AverageBytesPerTu == 31u &&
          regs.AverageBytesPerTuFrac == 6u, "4k60 cvt-rb on 4 x hbr3: %u.%u bytes per tu (want 31.6)",
          regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac);
    // 3840×2160@30，4 通道 HBR2；2560×1440@60，2 通道 HBR2。
    Check(RkgDpCalcVideo(&g2160p30, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.AverageBytesPerTu == 26u &&
          regs.AverageBytesPerTuFrac == 4u, "4k30 on 4 x hbr2: %u.%u bytes per tu (want 26.4)",
          regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac);
    Check(RkgDpCalcVideo(&g1440p60, RKG_DP_RATE_HBR2, 2, &regs) == 1 && regs.AverageBytesPerTu == 42u &&
          regs.AverageBytesPerTuFrac == 9u, "1440p60 on 2 x hbr2: %u.%u bytes per tu (want 42.9)",
          regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac);
    Check(regs.InitThreshold == 40u, "rgb 8 bpc in quad pixel mode always lands on the fixed threshold 40 (got %u)", regs.InitThreshold);

    Check(RkgDpCalcVideo(&g1080p60, 0, 4, &regs) == 0 && RkgDpCalcVideo(&g1080p60, RKG_DP_RATE_HBR, 0, &regs) == 0,
          "zero rate or zero lanes rejected");
  }

  // ---- 线路格式：视频格式映射、MSA 的 MISC、每 TU 字节数、VSC SDP 与对端的能力 -----------------------------------
  // 期望值与 test\dp_wire_ref.py 的同名段逐字相同。DP 口的 DPCD 取不到（DP 显示器未出图）时，版本值按 drm_dp.h 的
  // DP_DPCD_REV_10～_14 各输入一遍。
  Section("DPA-OUT-HDR");
  {
    RKG_DP_TIMING timing;
    RKG_DP_VIDEO_REGS regs;
    uint32_t mapping;
    uint32_t bpp;
    uint32_t words[RKG_DP_SDP_BANK_WORDS];
    uint32_t index;
    uint32_t bad;

    // 编码与位深换成映射号与每像素位数：四种编码各两种位深。VsampleCtrl 是四像素（bit22:21 = 2）加映射号
    // （bit20:16）。
    {
      static const uint32_t enc[8] = { RKG_DP_ENC_RGB, RKG_DP_ENC_RGB, RKG_DP_ENC_YUV444, RKG_DP_ENC_YUV444,
                                       RKG_DP_ENC_YUV422, RKG_DP_ENC_YUV422, RKG_DP_ENC_YUV420, RKG_DP_ENC_YUV420 };
      static const uint32_t bpcs[8] = { 8u, 10u, 8u, 10u, 8u, 10u, 8u, 10u };
      static const uint32_t wantMap[8] = { 1u, 2u, 5u, 6u, 9u, 10u, 13u, 14u };
      static const uint32_t wantBpp[8] = { 24u, 30u, 24u, 30u, 16u, 20u, 12u, 15u };
      static const uint32_t wantVs[8] = { 0x00410000u, 0x00420000u, 0x00450000u, 0x00460000u,
                                          0x00490000u, 0x004A0000u, 0x004D0000u, 0x004E0000u };
      static const char *names[8] = { "rgb 8", "rgb 10", "yuv444 8", "yuv444 10",
                                      "yuv422 8", "yuv422 10", "yuv420 8", "yuv420 10" };

      for (index = 0; index < 8u; index++) {
        mapping = 0u;
        bpp = 0u;
        Check(RkgDpCalcVideoFormat(enc[index], bpcs[index], &mapping, &bpp) == 1 && mapping == wantMap[index] &&
              bpp == wantBpp[index], "%s: mapping %u, %u bit per pixel (want %u, %u)",
              names[index], mapping, bpp, wantMap[index], wantBpp[index]);
        timing = TimingWith(&g1080p60, enc[index], bpcs[index], 0u);
        Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.VsampleCtrl == wantVs[index],
              "%s on 1080p60: vsample_ctrl 0x%08X (want 0x%08X)", names[index], regs.VsampleCtrl, wantVs[index]);
      }
    }

    // 表里没有的组合：6 位、12 位、16 位与不认识的编码。不合法时两个输出都不动。
    mapping = 0xA5A5A5A5u;
    bpp = 0x5A5A5A5Au;
    Check(RkgDpCalcVideoFormat(RKG_DP_ENC_RGB, 6u, &mapping, &bpp) == 0 && mapping == 0xA5A5A5A5u &&
          bpp == 0x5A5A5A5Au, "rgb at 6 bit is not in the table: mapping 0x%08X and bpp 0x%08X are left as they "
          "were", mapping, bpp);
    Check(RkgDpCalcVideoFormat(RKG_DP_ENC_YUV422, 12u, &mapping, &bpp) == 0,
          "yuv422 at 12 bit is not in the table");
    Check(RkgDpCalcVideoFormat(RKG_DP_ENC_YUV420, 16u, &mapping, &bpp) == 0,
          "yuv420 at 16 bit is not in the table");
    Check(RkgDpCalcVideoFormat(4u, 8u, &mapping, &bpp) == 0 && RkgDpCalcVideoFormat(9u, 10u, &mapping, &bpp) == 0,
          "encodings 4 (y only) and 9 are not in the table");
    timing = TimingWith(&g1080p60, RKG_DP_ENC_RGB, 12u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 0,
          "the video registers are not computed for a format outside the table (rgb at 12 bit)");

    // MSA 的 MISC0（Msa2 的 bit31:24）与 MISC1（Msa3 的 bit31:24）：颜色格式、每分量位数与 VSC 位。4:4:4 与
    // 4:2:2 写 BT.709 那一组；4:2:0 的颜色格式是 0，色度由 VSC SDP 带过去。
    timing = TimingWith(&g1080p60, RKG_DP_ENC_RGB, 8u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.Msa2 == 0x20000000u && regs.Msa3 == 0u,
          "rgb 8: msa2 0x%08X, msa3 0x%08X (want 0x20000000, 0)", regs.Msa2, regs.Msa3);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_RGB, 10u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.Msa2 == 0x40000000u && regs.Msa3 == 0u,
          "rgb 10: msa2 0x%08X, msa3 0x%08X (want 0x40000000, 0)", regs.Msa2, regs.Msa3);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_RGB, 10u, 1u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.Msa2 == 0x40000000u &&
          regs.Msa3 == 0x40000000u, "rgb 10 with vsc: msa2 0x%08X, msa3 0x%08X (want 0x40000000, 0x40000000: misc1 "
          "bit6)", regs.Msa2, regs.Msa3);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV444, 8u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.Msa2 == 0x3C000000u,
          "yuv444 8: msa2 0x%08X (want 0x3C000000)", regs.Msa2);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV444, 10u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.Msa2 == 0x5C000000u,
          "yuv444 10: msa2 0x%08X (want 0x5C000000)", regs.Msa2);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV422, 8u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.Msa2 == 0x3A000000u,
          "yuv422 8: msa2 0x%08X (want 0x3A000000)", regs.Msa2);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV422, 10u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.Msa2 == 0x5A000000u,
          "yuv422 10: msa2 0x%08X (want 0x5A000000)", regs.Msa2);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV420, 8u, 1u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.Msa2 == 0x20000000u &&
          regs.Msa3 == 0x40000000u, "yuv420 8 with vsc: msa2 0x%08X, msa3 0x%08X (want 0x20000000, 0x40000000)",
          regs.Msa2, regs.Msa3);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV420, 10u, 1u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.Msa2 == 0x40000000u &&
          regs.Msa3 == 0x40000000u, "yuv420 10 with vsc: msa2 0x%08X, msa3 0x%08X (want 0x40000000, 0x40000000)",
          regs.Msa2, regs.Msa3);

    // 每 TU 字节数、初始阈值与行消隐的链路符号数：八个组合，行消隐分别是 280（1080p60）、560（4K60 CEA）与
    // 160（4K60 CVT 缩减消隐）。带宽按每像素位数判，同一模式在 4:2:2 与 4:2:0 下装得下更窄的链路。
    timing = TimingWith(&g1080p60, RKG_DP_ENC_RGB, 8u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.AverageBytesPerTu == 13u &&
          regs.AverageBytesPerTuFrac == 2u && regs.InitThreshold == 40u && regs.Config5 == 0x0002140Du &&
          regs.HblankInterval == 0x000100FEu,
          "1080p60 rgb 8 at 4 x hbr2: %u.%u bytes per tu, config5 0x%08X, hblank 0x%08X (want 13.2, 0x0002140D, "
          "0x000100FE)", regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac, regs.Config5, regs.HblankInterval);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_RGB, 10u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.AverageBytesPerTu == 16u &&
          regs.AverageBytesPerTuFrac == 5u && regs.InitThreshold == 40u && regs.Config5 == 0x00051410u &&
          regs.HblankInterval == 0x000100FEu,
          "1080p60 rgb 10 at 4 x hbr2: %u.%u bytes per tu, config5 0x%08X, hblank 0x%08X (want 16.5, 0x00051410, "
          "0x000100FE)", regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac, regs.Config5, regs.HblankInterval);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV444, 10u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.AverageBytesPerTu == 16u &&
          regs.AverageBytesPerTuFrac == 5u && regs.InitThreshold == 40u && regs.Config5 == 0x00051410u &&
          regs.HblankInterval == 0x000100FEu,
          "1080p60 yuv444 10 at 4 x hbr2: %u.%u bytes per tu, config5 0x%08X (want the same as rgb 10: 16.5, "
          "0x00051410)", regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac, regs.Config5);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV422, 8u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.AverageBytesPerTu == 8u &&
          regs.AverageBytesPerTuFrac == 8u && regs.InitThreshold == 40u && regs.Config5 == 0x00081408u &&
          regs.HblankInterval == 0x000100FEu,
          "1080p60 yuv422 8 at 4 x hbr2: %u.%u bytes per tu, config5 0x%08X (want 8.8, 0x00081408: the threshold "
          "stays 40 because the average is below 10)", regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac,
          regs.Config5);
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV422, 10u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR, 2, &regs) == 1 && regs.AverageBytesPerTu == 44u &&
          regs.AverageBytesPerTuFrac == 0u && regs.InitThreshold == 40u && regs.Config5 == 0x0000142Cu &&
          regs.HblankInterval == 0x0001007Fu,
          "1080p60 yuv422 10 at 2 x hbr: %u.%u bytes per tu, config5 0x%08X, hblank 0x%08X (want 44.0, 0x0000142C, "
          "0x0001007F)", regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac, regs.Config5, regs.HblankInterval);
    timing = TimingWith(&g2160p60Cea, RKG_DP_ENC_YUV420, 8u, 1u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 2, &regs) == 1 && regs.AverageBytesPerTu == 52u &&
          regs.AverageBytesPerTuFrac == 8u && regs.InitThreshold == 40u && regs.Config5 == 0x00081434u &&
          regs.HblankInterval == 0x0001007Fu,
          "4k60 cea yuv420 8 at 2 x hbr2: %u.%u bytes per tu, config5 0x%08X, hblank 0x%08X (want 52.8, 0x00081434, "
          "0x0001007F)", regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac, regs.Config5, regs.HblankInterval);
    timing = TimingWith(&g2160p60Cea, RKG_DP_ENC_YUV420, 10u, 1u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR2, 4, &regs) == 1 && regs.AverageBytesPerTu == 33u &&
          regs.AverageBytesPerTuFrac == 0u && regs.InitThreshold == 40u && regs.Config5 == 0x00001421u &&
          regs.HblankInterval == 0x0001007Fu,
          "4k60 cea yuv420 10 at 4 x hbr2: %u.%u bytes per tu, config5 0x%08X (want 33.0, 0x00001421)",
          regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac, regs.Config5);
    timing = TimingWith(&g2160p60, RKG_DP_ENC_RGB, 10u, 0u);
    Check(RkgDpCalcVideo(&timing, RKG_DP_RATE_HBR3, 4, &regs) == 1 && regs.AverageBytesPerTu == 39u &&
          regs.AverageBytesPerTuFrac == 4u && regs.InitThreshold == 40u && regs.Config5 == 0x00041427u &&
          regs.HblankInterval == 0x0001003Cu,
          "4k60 cvt-rb rgb 10 at 4 x hbr3: %u.%u bytes per tu, config5 0x%08X, hblank 0x%08X (want 39.4, 0x00041427, "
          "0x0001003C)", regs.AverageBytesPerTu, regs.AverageBytesPerTuFrac, regs.Config5, regs.HblankInterval);

    // 带宽按每像素位数判：4K60 的 4:2:0 10 位（1 113 750 kHz 的字节流）装不进 2 通道 HBR2（1 080 000），
    // 4:2:2 8 位的 1080p60 装得进 2 通道 HBR。
    timing = TimingWith(&g2160p60Cea, RKG_DP_ENC_YUV420, 10u, 1u);
    Check(RkgDpCalcBandwidthOk(timing.ClockKhz, 15u, 2, RKG_DP_RATE_HBR2) == 0 &&
          RkgDpCalcBandwidthOk(timing.ClockKhz, 15u, 4, RKG_DP_RATE_HBR2) == 1,
          "4k60 at 420 10 bit: 15 bit per pixel does not fit 2 x hbr2 but fits 4 x hbr2");
    timing = TimingWith(&g1080p60, RKG_DP_ENC_YUV422, 8u, 0u);
    Check(RkgDpCalcBandwidthOk(timing.ClockKhz, 16u, 2, RKG_DP_RATE_RBR) == 1 &&
          RkgDpCalcBandwidthOk(timing.ClockKhz, 24u, 2, RKG_DP_RATE_RBR) == 0,
          "1080p60 at 422 8 bit fits 2 x rbr (297 000 <= 324 000) where 24 bit per pixel would not (445 500)");

    // VSC SDP：头 0x13050700（00 07 05 13），字 5 是 DB16（像素编码的高 4 位、色度的低 4 位）与 DB17（每分量
    // 位数的 bit3:0、动态范围的 bit7），其余字为 0。色度为 0 时按编码取。
    Check(RkgDpCalcVscSdp(RKG_DP_ENC_YUV420, RKG_DP_VSC_COLORIMETRY_BT709_YCC, 8u, 1u, words) == 1 &&
          words[0] == 0x13050700u && words[5] == 0x00008131u && VscOthersZero(words) == 1,
          "vsc 420 8 bt709 cta: header 0x%08X, word 5 0x%08X (want 0x13050700, 0x00008131)", words[0], words[5]);
    Check(RkgDpCalcVscSdp(RKG_DP_ENC_YUV420, RKG_DP_VSC_COLORIMETRY_BT2020_YCC, 10u, 1u, words) == 1 &&
          words[5] == 0x00008237u, "vsc 420 10 bt2020 ycc cta: word 5 0x%08X (want 0x00008237)", words[5]);
    Check(RkgDpCalcVscSdp(RKG_DP_ENC_RGB, RKG_DP_VSC_COLORIMETRY_BT2020_RGB, 10u, 0u, words) == 1 &&
          words[5] == 0x00000206u, "vsc rgb 10 bt2020 rgb vesa: word 5 0x%08X (want 0x00000206)", words[5]);
    Check(RkgDpCalcVscSdp(RKG_DP_ENC_YUV444, RKG_DP_VSC_COLORIMETRY_BT709_YCC, 8u, 1u, words) == 1 &&
          words[5] == 0x00008111u, "vsc 444 8 bt709 cta: word 5 0x%08X (want 0x00008111)", words[5]);
    Check(RkgDpCalcVscSdp(RKG_DP_ENC_YUV422, RKG_DP_VSC_COLORIMETRY_BT2020_YCC, 10u, 1u, words) == 1 &&
          words[5] == 0x00008227u, "vsc 422 10 bt2020 ycc cta: word 5 0x%08X (want 0x00008227)", words[5]);
    Check(RkgDpCalcVscSdp(RKG_DP_ENC_RGB, 0u, 8u, 0u, words) == 1 && words[5] == 0x00000100u,
          "vsc rgb 8 with the default colorimetry: word 5 0x%08X (want 0x00000100)", words[5]);
    Check(RkgDpCalcVscSdp(RKG_DP_ENC_YUV420, 0u, 8u, 1u, words) == 1 && words[5] == 0x00008131u,
          "vsc 420 8 with the default colorimetry derives bt709: word 5 0x%08X (want 0x00008131)", words[5]);
    for (index = 0; index < RKG_DP_SDP_BANK_WORDS; index++) {
      words[index] = 0xA5A5A5A5u;
    }
    Check(RkgDpCalcVscSdp(RKG_DP_ENC_RGB, 0u, 12u, 0u, words) == 0 && words[0] == 0xA5A5A5A5u,
          "12 bit per component has no vsc payload: the nine words are left as they were");
    Check(RkgDpCalcVscSdp(7u, 0u, 8u, 0u, words) == 0, "encoding 7 is not a vsc pixel format");

    // 对端能否收 VSC SDP 的色度扩展：DPCD 版本不低于 1.3 且 0x2210 的 bit3 为 1。
    Check(RkgDpCalcVscOk(0x12u, 0x08u) == 0u && RkgDpCalcVscOk(0x13u, 0x08u) == 1u &&
          RkgDpCalcVscOk(0x14u, 0x00u) == 0u && RkgDpCalcVscOk(0x14u, 0xFFu) == 1u,
          "vsc ok: 0x12 with bit3 clear, 0x13 with bit3 set, 0x14 without bit3, 0x14 with all bits");
    Check(RkgDpCalcVscOk(0x10u, 0x08u) == 0u && RkgDpCalcVscOk(0x11u, 0x08u) == 0u &&
          RkgDpCalcVscOk(0x12u, 0x08u) == 0u && RkgDpCalcVscOk(0x13u, 0x08u) == 1u &&
          RkgDpCalcVscOk(0x14u, 0x08u) == 1u,
          "dpcd revisions 0x10, 0x11 and 0x12 have no feature list: only 0x13 and 0x14 report the extension");
    bad = 0;
    for (index = 0; index < 8u; index++) {
      uint32_t want = (index == 3u) ? 1u : 0u;

      if (RkgDpCalcVscOk(0x14u, 1u << index) != want) {
        bad++;
      }
    }
    Check(bad == 0, "only bit3 of 0x2210 counts: the other seven bits do not report the extension (%u bad)", bad);
  }

  // ---- HDR 静态元数据 SDP（组 2）---------------------------------------------------------------------------------
  // 期望值与 test\dp_wire_ref.py 的"HDR static metadata SDP"段逐字相同。帧是 RkgDispHdmiQpDrmFrame 的 30 字节输出：
  // 头 4 字节（类型 0x87、版本 1、长度 26、校验和）之后是 26 字节载荷，SDP 的 DB0 取帧的第 1 字节、DB1 取第 2 字节、
  // DB2～DB27 取帧的第 4～29 字节。缺省帧（EOTF 2、其余 0）的校验和是 0x5c（与主机自测里 HDMI 信息帧那一条相同）。
  Section("DPA-OUT-HDR sdp");
  {
    uint8_t  frame[30];
    uint32_t words[RKG_DP_SDP_BANK_WORDS];
    uint32_t index;
    uint32_t bad = 0u;

    // ---- 缺省帧：字 0 = 0x4C1D8700（00 87 1D 4C）、字 1 = 0x00021A01（版本 1、长度 26、EOTF 2、描述符 0）、字 2～8 = 0 ----
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x87u;
    frame[1] = 0x01u;
    frame[2] = 0x1Au;
    frame[3] = 0x5Cu;
    frame[4] = 0x02u;
    for (index = 0; index < RKG_DP_SDP_BANK_WORDS; index++) {
      words[index] = 0xA5A5A5A5u;
    }
    Check(RkgDpCalcHdrSdp(frame, words) == 1 && words[0] == 0x4C1D8700u,
          "hdr sdp default: header 0x%08X (want 0x4C1D8700: hb1 0x87, hb2 0x1D, hb3 0x13 << 2)", words[0]);
    Check(words[1] == 0x00021A01u, "hdr sdp default: word 1 0x%08X (want 0x00021A01: version 1, length 26, eotf 2, "
          "descriptor type 0)", words[1]);
    for (index = 2u; index < RKG_DP_SDP_BANK_WORDS; index++) {
      if (words[index] != 0u) {
        bad++;
      }
    }
    Check(bad == 0u, "hdr sdp default: words 2 to 8 are 0 (%u non-zero)", bad);

    // ---- 载荷 0x10～0x29：DB2～DB27 逐字节落进字 1～7，字 8 补 0 ----
    memset(frame, 0, sizeof(frame));
    frame[0] = 0x87u;
    frame[1] = 0x01u;
    frame[2] = 0x1Au;
    frame[3] = 0x5Cu;
    for (index = 4u; index < 30u; index++) {
      frame[index] = (uint8_t)(0x0Cu + index);       // 帧的第 4 字节起是 0x10、0x11、……、0x29
    }
    Check(frame[4] == 0x10u && frame[29] == 0x29u, "hdr sdp payload frame: bytes 4 to 29 are 0x10 to 0x29");
    Check(RkgDpCalcHdrSdp(frame, words) == 1 && words[0] == 0x4C1D8700u && words[1] == 0x11101A01u &&
          words[2] == 0x15141312u && words[3] == 0x19181716u && words[4] == 0x1D1C1B1Au &&
          words[5] == 0x21201F1Eu && words[6] == 0x25242322u && words[7] == 0x29282726u && words[8] == 0u,
          "hdr sdp payload 0x10..0x29: words 1 to 7 are 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X, word 8 0x%08X",
          words[1], words[2], words[3], words[4], words[5], words[6], words[7], words[8]);

    // ---- DB0 与 DB1 取帧的版本与长度：换一对值只改字 1 的低两个字节 ----
    frame[1] = 0x02u;
    frame[2] = 0x1Bu;
    Check(RkgDpCalcHdrSdp(frame, words) == 1 && (words[1] & 0xFFFFu) == 0x1B02u,
          "hdr sdp: version and length come from frame bytes 1 and 2 (word 1 low half 0x%04X, want 0x1B02)",
          words[1] & 0xFFFFu);

    // ---- 空帧：回 0，九个字不动 ----
    for (index = 0; index < RKG_DP_SDP_BANK_WORDS; index++) {
      words[index] = 0xA5A5A5A5u;
    }
    Check(RkgDpCalcHdrSdp(NULL, words) == 0 && words[0] == 0xA5A5A5A5u && words[8] == 0xA5A5A5A5u,
          "hdr sdp: a missing frame is rejected and the nine words are left as they were");

    // ---- 输出色彩空间的三个判定：HDR（12）、换模式比较、切换结论 ----
    // 只有 0（G22_P709）与 12（G2084_P2020）两个取值；其余取值在时序解码时已拒绝，这里按 SDR 处理。
    Check(RkgDpCalcCsHdr(RKG_DP_CS_SDR) == 0u && RkgDpCalcCsHdr(RKG_DP_CS_HDR) == 1u &&
          RkgDpCalcCsHdr(4u) == 0u && RkgDpCalcCsHdr(30u) == 0u && RkgDpCalcCsHdr(31u) == 0u,
          "cs hdr: only 12 is hdr; 0, 4, 30 and 31 are sdr");
    Check(RkgDpCalcCsRedo(12u, 0u) == 1u && RkgDpCalcCsRedo(0u, 12u) == 1u,
          "cs redo: 0 -> 12 and 12 -> 0 change the mode (vsc colorimetry, msa misc1 and bank 2 follow)");
    Check(RkgDpCalcCsRedo(12u, 12u) == 0u && RkgDpCalcCsRedo(0u, 0u) == 0u,
          "cs redo: 12 -> 12 and 0 -> 0 leave the mode alone");
    // D0 电源恢复沿用同一份色彩空间判定：值不变时只按记录恢复，不为电源切换额外套一次换模式；非 12 的保留值
    // 与 0 同属 SDR，不触发重做。
    Check(RkgDpCalcCsRedo(4u, 0u) == 0u && RkgDpCalcCsRedo(0u, 4u) == 0u && RkgDpCalcCsRedo(4u, 12u) == 1u,
          "cs redo for d0 restore: reserved sdr values are not a mode change, sdr -> hdr still is");
    Check(RkgDpCalcCsSwitched(1u, 12u, 12u) == 1u && RkgDpCalcCsSwitched(1u, 0u, 12u) == 0u &&
          RkgDpCalcCsSwitched(0u, 12u, 12u) == 0u,
          "cs switched: a lit target whose record already matches is switched, an unlit or not redone one is deferred");
  }

  // ---- EDID 块 --------------------------------------------------------------------------------------------------
  Section("DPA-OUT-CTRL-AUX edid");
  {
    unsigned char block[RKG_DP_EDID_BLOCK];
    unsigned int index;
    unsigned int sum = 0;

    memset(block, 0, sizeof(block));
    block[0] = 0x00; block[7] = 0x00;
    for (index = 1; index < 7u; index++) {
      block[index] = 0xFF;
    }
    block[8] = 0x4C; block[9] = 0x2D; block[126] = 1;
    for (index = 0; index < 127u; index++) {
      sum += block[index];
    }
    block[127] = (unsigned char)(0x100u - (sum & 0xFFu));
    Check(RkgDpCalcEdidHeaderOk(block) == 1 && RkgDpCalcEdidBlockOk(block) == 1, "a block with the edid header and a correct checksum passes");
    Check(RkgDpCalcEdidBlocks(block, 512) == 2u, "one extension declared: 2 blocks to read");
    block[126] = 7;
    Check(RkgDpCalcEdidBlocks(block, 512) == 4u, "seven extensions declared: capped at the 4 blocks the cache holds");
    Check(RkgDpCalcEdidBlockOk(block) == 0, "changing a byte breaks the checksum");
    block[126] = 0;
    block[127] = (unsigned char)(block[127] + 1u);
    Check(RkgDpCalcEdidBlockOk(block) == 1 && RkgDpCalcEdidBlocks(block, 512) == 1u, "no extension: 1 block");
    block[3] = 0x00;
    Check(RkgDpCalcEdidHeaderOk(block) == 0, "a broken header is rejected");
    memset(block, 0, sizeof(block));
    Check(RkgDpCalcEdidHeaderOk(block) == 0 && RkgDpCalcEdidBlockOk(block) == 1, "an all-zero block has a valid sum but no header");
  }

  // ---- AUX 系统接口：入参核对与 I2C-over-AUX 的请求序列 ----------------------------------------------------------
  Section("DPA-OUT-AUXI");
  {
    RKG_DP_AUXI_STEP plan[RKG_DP_AUXI_PLAN_MAX];
    uint32_t steps;

    // DPCD 的核对：只放行读、一笔最多 16 字节、地址在 20 位以内。次序就是拒绝的原因。
    Check(RkgDpCalcAuxIoCheck(0, 0, 0x000, 16) == RKG_DP_AUXI_OK, "dpcd read of 16 bytes at 0: ok");
    Check(RkgDpCalcAuxIoCheck(0, 0, 0x2210, 1) == RKG_DP_AUXI_OK, "dpcd read at 0x2210 (vsc colorimetry support): ok");
    Check(RkgDpCalcAuxIoCheck(0, 0, 0xFFFFF, 1) == RKG_DP_AUXI_OK, "one byte at the last dpcd address: ok");
    Check(RkgDpCalcAuxIoCheck(0, 0, 0xFFFFF, 2) == RKG_DP_AUXI_ADDRESS, "two bytes from 0xFFFFF run past the space: address");
    Check(RkgDpCalcAuxIoCheck(0, 1, 0, 1) == RKG_DP_AUXI_ROOTPORT, "root port 1: out of range");
    Check(RkgDpCalcAuxIoCheck(0, 0, 0, 0) == RKG_DP_AUXI_LENGTH && RkgDpCalcAuxIoCheck(0, 0, 0, 17) == RKG_DP_AUXI_LENGTH,
          "0 and 17 bytes: length");
    Check(RkgDpCalcAuxIoCheck(1, 0, 0x600, 1) == RKG_DP_AUXI_WRITE, "a dpcd write at 0x600: not allowed");
    Check(RkgDpCalcAuxIoCheck(1, 1, 0, 0) == RKG_DP_AUXI_ROOTPORT, "a write with root port 1: the root port is checked first");

    // I2C 的核对：EDID/DisplayID 的 E-DDC 读、MCCS 的写读、各类拒绝（次序同上）。
    Check(RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ | RKG_DP_I2C_EDDC, 0, 0xA0, 128, 0, 128) == RKG_DP_AUXI_OK,
          "e-ddc read of 128 bytes at 0xa0: ok");
    Check(RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ | RKG_DP_I2C_EDDC, 0, 0xA4, 128, 0, 128) == RKG_DP_AUXI_OK,
          "e-ddc read of 128 bytes at 0xa4 (displayid): ok");
    Check(RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ | RKG_DP_I2C_WRITE | (1u << RKG_DP_I2C_OFFSET_SHIFT), 0, 0x6E, 16, 5, 11) ==
          RKG_DP_AUXI_OK, "mccs write 5 then read 11, offset size 1: ok");
    Check(RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ | RKG_DP_I2C_WRITE, 0, 0xA0, 128, 5, 128) == RKG_DP_AUXI_MCCS,
          "a write to 0xa0: not allowed");
    Check(RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ, 0, 0x6F, 16, 0, 16) == RKG_DP_AUXI_I2C_ADDRESS, "an odd address: invalid");
    Check(RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ, 0, 0x6E, 129, 0, 128) == RKG_DP_AUXI_BUFFER, "a 129-byte buffer: invalid");
    Check(RkgDpCalcI2cIoCheck(0, 0, 0x6E, 16, 0, 0) == RKG_DP_AUXI_NOOP, "neither read nor write: no operation");
    Check(RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ | RKG_DP_I2C_EDDC, 0, 0x6E, 16, 0, 16) == RKG_DP_AUXI_EDDC_ADDRESS,
          "e-ddc mode at 0x6e: e-ddc address");
    Check(RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ | RKG_DP_I2C_WRITE | (5u << RKG_DP_I2C_OFFSET_SHIFT), 0, 0x6E, 16, 5, 11) ==
          RKG_DP_AUXI_OFFSET, "an offset size of 5 bytes: invalid");

    // SDK 的结构没有开发板实测值：OffsetSizeInBytes 是 3 位字段，0～7 每个值各输入一遍（MCCS 的写读请求）。
    {
      static const uint32_t want[8] = { RKG_DP_AUXI_OK, RKG_DP_AUXI_OK, RKG_DP_AUXI_OK, RKG_DP_AUXI_OK,
                                        RKG_DP_AUXI_OK, RKG_DP_AUXI_OFFSET, RKG_DP_AUXI_OFFSET, RKG_DP_AUXI_OFFSET };
      uint32_t size;
      int bad = 0;

      for (size = 0; size < 8u; size++) {
        uint32_t reason = RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ | RKG_DP_I2C_WRITE |
                                              (size << RKG_DP_I2C_OFFSET_SHIFT), 0, 0x6E, 16, 5, 11);
        if (reason != want[size]) {
          bad++;
        }
        Check(reason == want[size], "offset size %u -> %s", size, RkgDpCalcAuxiReasonName(reason));
      }
      Check(bad == 0, "offset sizes 0 to 4 pass, 5 to 7 are rejected (%d bad)", bad);
    }

    // DXGK_I2C_ADDRESS_TYPE 的四个枚举值 [SDK: km/dispmprt.h 的 DXGK_I2C_ADDRESS_TYPE]，按只读请求各输入一遍。0x7F 是枚举的
    // 上界（不是真实地址），按奇数拒绝。
    {
      static const uint32_t address[4] = { 0x60u, 0x6Eu, 0xA0u, 0x7Fu };
      static const uint32_t want[4] = { RKG_DP_AUXI_OK, RKG_DP_AUXI_OK, RKG_DP_AUXI_OK, RKG_DP_AUXI_I2C_ADDRESS };
      unsigned index;
      int bad = 0;

      for (index = 0; index < 4u; index++) {
        uint32_t reason = RkgDpCalcI2cIoCheck(RKG_DP_I2C_READ, 0, address[index], 128, 0, 128);

        if (reason != want[index]) {
          bad++;
        }
        Check(reason == want[index], "i2c address 0x%02x -> %s", address[index], RkgDpCalcAuxiReasonName(reason));
      }
      Check(bad == 0, "the four address enum values: the three even ones pass, 0x7f is rejected (%d bad)", bad);
    }

    // 请求序列，期望值与 test\dp_wire_ref.py 的"I2C-over-AUX plan"段一致。
    //   EDID 的段 1、偏移 0x80、读 128：先写段指针与字偏移，再 8 笔 16 字节读，最后结束，共 11 步。
    memset(plan, 0, sizeof(plan));
    steps = RkgDpCalcI2cIoPlan(RKG_DP_I2C_READ | RKG_DP_I2C_EDDC | (1u << RKG_DP_I2C_OFFSET_SHIFT), 0xA0,
                               (1u << 8) | 0x80u, 0, 128, plan, RKG_DP_AUXI_PLAN_MAX);
    Check(steps == 11u, "edid segment 1, offset 0x80, read 128: %u step(s) (want 11)", steps);
    Check(steps == 11u && plan[0].Request == (RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT) && plan[0].Address == 0x30u &&
          plan[0].Size == 1u && plan[0].Prefix == 1u && plan[0].PrefixValue == 1u,
          "step 1: write the segment pointer 1 to 0x30");
    Check(steps == 11u && plan[1].Request == (RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT) && plan[1].Address == 0x50u &&
          plan[1].Size == 1u && plan[1].Prefix == 1u && plan[1].PrefixValue == 0x80u,
          "step 2: write the word offset 0x80 to 0x50");
    Check(steps == 11u && plan[2].Request == (RKG_DP_AUX_I2C_READ | RKG_DP_AUX_I2C_MOT) && plan[2].Address == 0x50u &&
          plan[2].Size == 16u && plan[2].Offset == 0u && plan[9].Size == 16u && plan[9].Offset == 112u,
          "steps 3 to 10: eight 16-byte reads from buffer offsets 0 to 112");
    Check(steps == 11u && plan[10].Request == RKG_DP_AUX_I2C_READ && plan[10].Address == 0x50u && plan[10].Size == 0u,
          "step 11: the zero-length read without mot ends the transaction");

    //   段 0、偏移 0、读 128：没有段指针那一笔，10 步。
    memset(plan, 0, sizeof(plan));
    steps = RkgDpCalcI2cIoPlan(RKG_DP_I2C_READ | RKG_DP_I2C_EDDC | (1u << RKG_DP_I2C_OFFSET_SHIFT), 0xA0, 0, 0, 128, plan,
                               RKG_DP_AUXI_PLAN_MAX);
    Check(steps == 10u, "edid segment 0, offset 0, read 128: %u step(s) (want 10)", steps);
    Check(steps == 10u && plan[0].Request == (RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT) && plan[0].Address == 0x50u &&
          plan[0].Size == 1u && plan[0].PrefixValue == 0u &&
          plan[1].Request == (RKG_DP_AUX_I2C_READ | RKG_DP_AUX_I2C_MOT) && plan[9].Request == RKG_DP_AUX_I2C_READ &&
          plan[9].Size == 0u, "the segment pointer step is left out: word offset, eight reads, the stop");

    //   MCCS 0x6E、偏移长 1、偏移 0x51、写 5 读 11：偏移与数据合成一笔 6 字节的写，3 步。
    memset(plan, 0, sizeof(plan));
    steps = RkgDpCalcI2cIoPlan(RKG_DP_I2C_READ | RKG_DP_I2C_WRITE | (1u << RKG_DP_I2C_OFFSET_SHIFT), 0x6E, 0x51u, 5, 11,
                               plan, RKG_DP_AUXI_PLAN_MAX);
    Check(steps == 3u, "mccs 0x6e, offset 0x51, write 5 read 11: %u step(s) (want 3)", steps);
    Check(steps == 3u && plan[0].Request == (RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT) && plan[0].Address == 0x37u &&
          plan[0].Size == 6u && plan[0].Prefix == 1u && plan[0].PrefixValue == 0x51u && plan[0].Offset == 0u,
          "step 1: one offset byte 0x51 then the 5 data bytes, 6 bytes to 0x37");
    Check(steps == 3u && plan[1].Request == (RKG_DP_AUX_I2C_READ | RKG_DP_AUX_I2C_MOT) && plan[1].Address == 0x37u &&
          plan[1].Size == 11u && plan[1].Offset == 0u, "step 2: read 11 bytes from 0x37 into the buffer start");
    Check(steps == 3u && plan[2].Request == RKG_DP_AUX_I2C_READ && plan[2].Size == 0u,
          "step 3: the zero-length read without mot");

    //   步数放不下时返回 0；只写的请求以零长度的写结束；空指针返回 0。
    Check(RkgDpCalcI2cIoPlan(RKG_DP_I2C_READ, 0xA0, 0, 0, 128, plan, 4) == 0u, "four steps do not hold a 128-byte read: 0");
    memset(plan, 0, sizeof(plan));
    steps = RkgDpCalcI2cIoPlan(RKG_DP_I2C_WRITE | (1u << RKG_DP_I2C_OFFSET_SHIFT), 0x6E, 0x10u, 2, 0, plan,
                               RKG_DP_AUXI_PLAN_MAX);
    Check(steps == 2u && plan[0].Size == 3u && plan[0].Prefix == 1u && plan[1].Request == RKG_DP_AUX_I2C_WRITE &&
          plan[1].Size == 0u, "a write-only request: one 3-byte write then a zero-length write");
    Check(RkgDpCalcI2cIoPlan(RKG_DP_I2C_READ, 0xA0, 0, 0, 16, NULL, 4) == 0u, "a null step array: 0");
  }

  // ---- DP 音频：输入格式、音频信息帧 SDP、SDP 组使能、打开条件 ------------------------------------------------------
  Section("DPA-OUT-AUD");
  {
    uint32_t value;
    uint32_t mask;
    uint32_t words[RKG_DP_SDP_BANK_WORDS];
    uint32_t width;
    uint32_t index;
    uint32_t bad;

    // AUD_CONFIG1 的四个字段与掩码：期望值按 TRM 的字段位置算出（2 声道 = bit14:12 的 1、16 位 = bit9:5 的
    // 0x10、bit0 那一对声道 = bit4:1 的 0x1），算式照瑞芯微驱动的 dw_dp_audio_hw_params。
    value = 0;
    mask = 0;
    Check(RkgDpCalcAudConfig1(2, 16, 0, &value, &mask) == 1 && value == 0x00001202u && mask == 0x000073FFu,
          "2 channels at 16 bit on i2s: 0x%08X with mask 0x%08X (want 0x00001202, 0x000073FF)", value, mask);
    Check(value == (0x12001202u & 0xFFFFu), "the value equals the low half of the aud_config1 reset value 0x12001202");
    Check(RkgDpCalcAudConfig1(2, 24, 0, &value, &mask) == 1 && value == 0x00001302u,
          "2 channels at 24 bit: 0x%08X (want 0x00001302)", value);
    Check(RkgDpCalcAudConfig1(8, 16, 0, &value, &mask) == 1 && value == 0x0000721Eu,
          "8 channels at 16 bit: 0x%08X (want 0x0000721E)", value);
    Check(RkgDpCalcAudConfig1(1, 16, 0, &value, &mask) == 1 && value == 0x00000202u,
          "1 channel at 16 bit: 0x%08X (want 0x00000202)", value);
    Check(RkgDpCalcAudConfig1(2, 16, 1, &value, &mask) == 1 && value == 0x00001203u,
          "2 channels at 16 bit on spdif: 0x%08X (want 0x00001203, audio_inf_select bit0)", value);

    // 不合法时两个输出都不动：调用方拿不到半份结果。
    value = 0xA5A5A5A5u;
    mask = 0x5A5A5A5Au;
    Check(RkgDpCalcAudConfig1(6, 16, 0, &value, &mask) == 0 && value == 0xA5A5A5A5u && mask == 0x5A5A5A5Au,
          "6 channels rejected, value 0x%08X and mask 0x%08X are left as they were", value, mask);
    Check(RkgDpCalcAudConfig1(0, 16, 0, &value, &mask) == 0 && RkgDpCalcAudConfig1(3, 16, 0, &value, &mask) == 0 &&
          RkgDpCalcAudConfig1(4, 16, 0, &value, &mask) == 0 && RkgDpCalcAudConfig1(16, 16, 0, &value, &mask) == 0,
          "0, 3, 4 and 16 channels rejected");
    Check(RkgDpCalcAudConfig1(2, 15, 0, &value, &mask) == 0 && RkgDpCalcAudConfig1(2, 25, 0, &value, &mask) == 0 &&
          RkgDpCalcAudConfig1(2, 0, 0, &value, &mask) == 0 && RkgDpCalcAudConfig1(2, 32, 0, &value, &mask) == 0,
          "widths 15, 25, 0 and 32 rejected");
    bad = 0;
    for (width = 16; width <= 24; width++) {
      if (RkgDpCalcAudConfig1(2, width, 0, &value, &mask) != 1 ||
          ((value >> RKG_DP_AUD_DATA_WIDTH_SHIFT) & 0x1Fu) != width ||
          ((value >> RKG_DP_AUD_DATA_IN_EN_SHIFT) & 0xFu) != 1u ||
          ((value >> RKG_DP_AUD_NUM_CHANNELS_SHIFT) & 0x7u) != 1u) {
        bad++;
      }
    }
    Check(bad == 0, "widths 16 to 24 go into AUDIO_DATA_WIDTH as the width itself (%u bad)", bad);

    // 音频信息帧 SDP：头 0x481B8400，载荷从信息帧的第 4 字节起（校验和不进寄存器），2 声道时第 1 个载荷字是 0x1。
    RkgDpCalcAudioInfoframeSdp(2, words);
    bad = 0;
    for (index = 2; index < RKG_DP_SDP_BANK_WORDS; index++) {
      if (words[index] != 0u) {
        bad++;
      }
    }
    Check(words[0] == 0x481B8400u && words[1] == 0x00000001u && bad == 0,
          "2 channels: header 0x%08X, word 1 0x%08X, %u word(s) after 1 not zero (want 0x481B8400, 0x00000001, 0)",
          words[0], words[1], bad);
    RkgDpCalcAudioInfoframeSdp(8, words);
    Check(words[0] == 0x481B8400u && words[1] == 0x00000007u,
          "8 channels: the channels field is 7, word 1 0x%08X (want 0x00000007)", words[1]);
    RkgDpCalcAudioInfoframeSdp(1, words);
    Check(words[1] == 0x00000000u, "1 channel: the channels field is 0, word 1 0x%08X", words[1]);

    // 组使能位：第 n 组是 bit19:2 的第 n 位；本驱动只用组 0～2，其余不收。
    Check(RkgDpCalcSdpEnableBit(0) == 0x00000004u && RkgDpCalcSdpEnableBit(1) == 0x00000008u &&
          RkgDpCalcSdpEnableBit(2) == 0x00000010u, "banks 0, 1 and 2 enable bit2, bit3 and bit4");
    Check(RkgDpCalcSdpEnableBit(3) == 0u && RkgDpCalcSdpEnableBit(17) == 0u && RkgDpCalcSdpEnableBit(32) == 0u,
          "banks 3, 17 and 32 are not accepted");

    // 打开音频的条件：EDID 有 CTA 扩展块且声明基本音频。三份都是开发板实测的 EDID。DP 口的 EDID 尚未取到
    // （DP 显示器出图后补一份）。
    {
      uint32_t HasCta = 0;
      uint32_t BasicAudio = 0;

      Check(RkgDispEldCtaAudio(kDpEdidPixio, sizeof(kDpEdidPixio), &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
            HasCta == 1u && BasicAudio == 1u, "pixio px27u wave (384 bytes): cta %u, basic audio %u -> audio opens",
            HasCta, BasicAudio);
      Check(RkgDispEldCtaAudio(kDpEdidSamzhe, sizeof(kDpEdidSamzhe), &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
            HasCta == 1u && BasicAudio == 1u, "samzhe (256 bytes): cta %u, basic audio %u -> audio opens",
            HasCta, BasicAudio);
      Check(RkgDispEldCtaAudio(kDpEdidLinkr, sizeof(kDpEdidLinkr), &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
            HasCta == 1u && BasicAudio == 0u,
            "linkr 1080p60 (256 bytes): cta %u, basic audio %u -> audio not enabled (no basic audio bit)",
            HasCta, BasicAudio);
      Check(RkgDispEldCtaAudio(NULL, 0u, &HasCta, &BasicAudio) == RKG_DISP_ELD_NO_EDID && HasCta == 0u &&
            BasicAudio == 0u, "no edid: no cta and no basic audio -> audio not enabled");
    }
  }

  // ---- 绑定代数与目标 2 翻页门的纯状态机 ------------------------------------------------------------------------
  Section("DPA-OUT-T58 lifecycle");
  {
    uint32_t bound;
    uint32_t binding;
    uint32_t started;
    uint32_t bad = 0;
    uint32_t next = 0;
    uint32_t state = 0;

    // Bound/Binding/Started 的八种组合逐个输入。停止优先于一切；已绑定优先于 busy（这两个标志正常不会同时为 1，
    // 但执行侧若读到这种中间/损坏快照也绝不能再起一次绑定）。
    for (started = 0; started <= 1; started++) {
      for (binding = 0; binding <= 1; binding++) {
        for (bound = 0; bound <= 1; bound++) {
          uint32_t want = (started == 0) ? RKG_DPCONN_BIND_STOPPED
                          : (bound != 0) ? RKG_DPCONN_BIND_ALREADY
                          : (binding != 0) ? RKG_DPCONN_BIND_BUSY
                                           : RKG_DPCONN_BIND_BEGIN;
          uint32_t got = RkgDpCalcConnBindAction(bound, binding, started);

          if (got != want) {
            bad++;
          }
          Check(got == want, "bind action bound=%u binding=%u started=%u -> %u (want %u)", bound, binding, started,
                got, want);
        }
      }
    }
    Check(bad == 0, "all eight bind state combinations are covered (%u bad)", bad);

    // 发布只在 started、未绑定且代数未变时发生；取消/解绑/停止让代数前进后，同一 attempt 不得发布。
    Check(RkgDpCalcConnBindPublish(1, 0, 7, 7) == 1, "bind publishes when started, unbound and the generation matches");
    Check(RkgDpCalcConnBindPublish(1, 0, 8, 7) == 0, "query-remove/stop advanced the generation: no publish");
    Check(RkgDpCalcConnBindPublish(0, 0, 7, 7) == 0, "stopped during the lock-free bind window: no publish");
    Check(RkgDpCalcConnBindPublish(1, 1, 7, 7) == 0, "another binding is already published: no publish");
    Check(RkgDpCalcConnBindPublish(0, 1, 8, 7) == 0, "stopped+bound+stale generation: no publish");

    // DXGK 缓存命中用同一份边界判定；减法形式不因地址加长度溢出而把越界请求误判成命中。
    Check(RkgDpCalcDpcdCacheHit(1, 0, 16) == 1, "dpcd cache hit: the whole 16-byte capability block");
    Check(RkgDpCalcDpcdCacheHit(1, 15, 1) == 1, "dpcd cache hit: the last byte");
    Check(RkgDpCalcDpcdCacheHit(1, 15, 2) == 0, "dpcd cache miss: one byte past the end");
    Check(RkgDpCalcDpcdCacheHit(0, 0, 1) == 0, "dpcd cache miss while capabilities are invalid");
    Check(RkgDpCalcDpcdCacheHit(1, 0xFFFFFFFFu, 1) == 0, "dpcd cache miss on a wrapped large address");
    Check(RkgDpCalcEdidCacheHit(256, 0, 128) == 1, "edid cache hit: block 0 of a two-block cache");
    Check(RkgDpCalcEdidCacheHit(256, 128, 128) == 1, "edid cache hit: exactly the final extension block");
    Check(RkgDpCalcEdidCacheHit(256, 129, 128) == 0, "edid cache miss: the last byte crosses the end");
    Check(RkgDpCalcEdidCacheHit(0, 0, 1) == 0, "edid cache miss while the cache is empty");
    Check(RkgDpCalcEdidCacheHit(256, 0, 0) == 0, "edid cache miss on a zero-length read");

    // 翻页门状态矩阵：关门拒绝新进入但保留在飞数；在飞数减到 0 之后才允许重新开门。
    next = 0xFFFFFFFFu;
    Check(RkgDpCalcFlipGateTryEnter(0u, &next) == 0 && next == 0xFFFFFFFFu,
          "closed flip gate rejects enter and leaves the output untouched");
    Check(RkgDpCalcFlipGateTryEnter(RKG_DP_FLIPGATE_OPEN, &next) == 1 && next == RKG_DP_FLIPGATE_OPEN + 1u,
          "open empty flip gate enter -> count 1");
    Check(RkgDpCalcFlipGateTryEnter(RKG_DP_FLIPGATE_OPEN + 3u, &next) == 1 && next == RKG_DP_FLIPGATE_OPEN + 4u,
          "open flip gate with three in flight enter -> count 4");
    Check(RkgDpCalcFlipGateTryEnter(RKG_DP_FLIPGATE_OPEN + RKG_DP_FLIPGATE_COUNT_MASK, &next) == 0,
          "flip gate rejects count overflow");
    Check(RkgDpCalcFlipGateLeave(RKG_DP_FLIPGATE_OPEN + 1u, &next) == 1 && next == RKG_DP_FLIPGATE_OPEN,
          "leave count 1 -> open empty gate");
    Check(RkgDpCalcFlipGateLeave(RKG_DP_FLIPGATE_OPEN, &next) == 0, "leave on an empty gate is rejected");
    Check(RkgDpCalcFlipGateClose(RKG_DP_FLIPGATE_OPEN + 3u, &next) == 1 && next == 3u &&
          RkgDpCalcFlipGateDrained(next) == 0, "close keeps three in-flight flips and reports not drained");
    Check(RkgDpCalcFlipGateClose(2u, &next) == 0 && next == 2u, "closing an already closed gate is a no-op");
    Check(RkgDpCalcFlipGateOpen(2u, &next) == 0, "open is rejected while two flips are still in flight");
    Check(RkgDpCalcFlipGateOpen(0u, &next) == 1 && next == RKG_DP_FLIPGATE_OPEN,
          "open after the count drained to zero sets the open bit");
    Check(RkgDpCalcFlipGateDrained(RKG_DP_FLIPGATE_OPEN) == 1 && RkgDpCalcFlipGateDrained(1u) == 0,
          "drained depends only on the low 31 count bits");

    // 翻页与可见性两类写者共用同一扇门：关门时已经在门内的两段都保留，任何一类新写者都进不去；
    // 只剩可见性一段时仍不算排干，两段都离开后才允许开门。
    state = RKG_DP_FLIPGATE_OPEN;
    Check(RkgDpCalcFlipGateTryEnter(state, &next) == 1 && next == RKG_DP_FLIPGATE_OPEN + 1u,
          "matrix: flip writer enters the open gate");
    state = next;
    Check(RkgDpCalcFlipGateTryEnter(state, &next) == 1 && next == RKG_DP_FLIPGATE_OPEN + 2u,
          "matrix: visibility writer enters while a flip is in flight");
    state = next;
    Check(RkgDpCalcFlipGateClose(state, &next) == 1 && next == 2u,
          "matrix: close keeps the flip and visibility writers in flight");
    state = next;
    Check(RkgDpCalcFlipGateTryEnter(state, &next) == 0,
          "matrix: neither writer can enter after close (visibility probe rejected)");
    Check(RkgDpCalcFlipGateLeave(state, &next) == 1 && next == 1u && RkgDpCalcFlipGateDrained(next) == 0,
          "matrix: flip leaves, visibility still in flight -> not drained");
    state = next;
    Check(RkgDpCalcFlipGateLeave(state, &next) == 1 && next == 0u && RkgDpCalcFlipGateDrained(next) == 1,
          "matrix: visibility leaves last -> closed gate drained");
    state = next;
    Check(RkgDpCalcFlipGateOpen(state, &next) == 1 && next == RKG_DP_FLIPGATE_OPEN,
          "matrix: reopen only after both writer kinds left");
  }

  printf("  -- %s: %d ok, %d FAIL\n", gSecName, gSecPass, gSecFail);
  if (gFail == 0) {
    printf("RESULT: PASS\n");
    return 0;
  }
  printf("RESULT: FAIL (%d)\n", gFail);
  return gFail;
}
