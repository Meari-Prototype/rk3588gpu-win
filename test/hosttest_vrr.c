// hosttest_vrr.c：可变刷新率、呈现时长与周期帧通知纯函数的主机自测——EDID 的范围与判定、HF-VSDB 的
// VRRmin/VRRmax、链路能力、最长帧与当前行连读、不撕裂立即翻页的写入值、呈现时长的可达帧长、
// 周期帧通知的行号与句柄。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DSP-SCAN-VRR
//
// 用驱动同一份 driver\dispout_vrr.h 与 driver\dispout_vrr_calc.c 在 x64 用户态编译运行。输入取真实值：
// 三份开发板上读到的 EDID 原样（g_EdidPixio、g_EdidBoardLinkr、g_EdidLinkr，与 test\edid_test.c 同字节）；
// 1080p60 取开发板实测的 VTOTAL_VS_END 0x04650005（像素时钟 148500 kHz、htotal 2200、vtotal 1125）与
// VACT_ST_END 0x00290461（场有效起始行 41、结束行 1121）；2160p60 取 Pixio 的 DTD1（594000 kHz、
// htotal 4400、vtotal 2250）。周期帧通知的 Time 输入 0、1、10000、20000、166666 与 166667（一帧为
// 166667 个 100 ns），帧开始行输入 0、41、1084 与开发板实测的当前行读数 437、456。
// 用法：hosttest_vrr.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
// 退出码 = 失败条数。
// 编译（MSVC x64，见 test\run-disp.ps1）：cl /W4 /WX /utf-8 /I ..\driver hosttest_vrr.c ..\driver\dispout_vrr_calc.c
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "dispout_vrr.h"

// ---- 检查与分节小计（骨架同 hosttest_ctm.c） -------------------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
static char        gSummary[8][96];
static int         gSecCount;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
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
  if (gSecName != NULL && gSecCount < (int)(sizeof(gSummary) / sizeof(gSummary[0]))) {
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-20s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// ---- 三份真实 EDID：与 test\edid_test.c 的 g_EdidLinkr、g_EdidPixio、g_EdidBoardLinkr 逐字节相同 ----
// SAMZHE 显示器（丝印 HDMI 2，2 块 256 字节）：EDID 1.3、特征字节 0xEA、范围 29-120 Hz。
static const uint8_t g_EdidLinkr[256] = {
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

// Pixio PX27U Wave（丝印 HDMI 2，3 块 384 字节）：EDID 1.3、特征字节 0x2A、范围 48-160 Hz，
// 有 HDMI Forum VSDB（ALLM，VRRmin = VRRmax = 0）。
static const uint8_t g_EdidPixio[384] = {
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

// Linkr 1080P60（丝印 HDMI 1，2 块 256 字节）：EDID 1.3、特征字节 0x0A、范围 30-75 Hz，
// 没有 HDMI Forum VSDB。
static const uint8_t g_EdidBoardLinkr[256] = {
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

// ---- 一份 EDID 的变体与两个真实时序 -----------------------------------------------------------------------------------
// 两个时序：一帧的总行数、像素时钟与 htotal 都取真实值。
typedef struct _TIMING {
  const char *Name;
  uint32_t    PclkKhz;
  uint32_t    Htotal;
  uint32_t    Vnom;
} TIMING;

static const TIMING k1080p60 = { "1080p60", 148500u, 2200u, 1125u };
static const TIMING k2160p60 = { "2160p60", 594000u, 4400u, 2250u };

// 重算 EDID 第一块（128 字节）的校验和。
static void
FixChecksum (uint8_t *Block)
{
  uint32_t I;
  uint32_t Sum = 0u;

  Block[127] = 0u;
  for (I = 0; I < 128u; I++) {
    Sum += Block[I];
  }
  Block[127] = (uint8_t)((256u - (Sum & 0xFFu)) & 0xFFu);
}

// 从一份 EDID 造变体：改版本、连续频率位与范围描述符的偏移位、两个频率、标志，再重算校验和。
// 只改第一块，调用方传 128 字节的缓冲。
static void
MakeRangeVariant (uint8_t *Out, const uint8_t *Src, uint32_t Version, uint32_t Continuous, uint32_t Offsets,
                  uint32_t MinHz, uint32_t MaxHz, uint32_t Flags)
{
  uint32_t I;

  memcpy(Out, Src, 128u);
  Out[18] = 1u;
  Out[19] = (uint8_t)Version;
  if (Continuous != 0u) {
    Out[24] |= 0x01u;
  } else {
    Out[24] &= 0xFEu;
  }
  for (I = 0; I < 4u; I++) {
    uint8_t *Desc = &Out[54u + 18u * I];

    if (Desc[0] == 0u && Desc[1] == 0u && Desc[3] == 0xFDu) {
      Desc[4] = (uint8_t)Offsets;
      Desc[5] = (uint8_t)MinHz;
      Desc[6] = (uint8_t)MaxHz;
      Desc[10] = (uint8_t)Flags;
    }
  }
  FixChecksum(Out);
}

// 这份变体的范围描述符 tag 是显示器名（0xFC），因此它没有范围描述符。
static void
MakeNoRangeVariant (uint8_t *Out, const uint8_t *Src)
{
  uint32_t I;

  MakeRangeVariant(Out, Src, 4u, 1u, 0u, 48u, 160u, 0x01u);
  for (I = 0; I < 4u; I++) {
    uint8_t *Desc = &Out[54u + 18u * I];

    if (Desc[0] == 0u && Desc[1] == 0u && Desc[3] == 0xFDu) {
      Desc[3] = 0xFCu;
    }
  }
  FixChecksum(Out);
}

// ---- 比较一条 EDID 判读的全部输出 -------------------------------------------------------------------------------------
// Want 写"版本、特征、范围、标志、原因"五项；Got 用同样的写法拼出来比较，失败时打印实际值。
static void
CheckRange (const char *Name, const uint8_t *Edid, uint32_t Len, const char *Want)
{
  RKG_VRR_EDID_RANGE Range;
  char               Got[192];
  uint32_t           Ok;

  Ok = RkgVrrCalcEdidRange(Edid, Len, &Range);
  snprintf(Got, sizeof(Got), "edid %u.%u features 0x%02X range %u-%u flags 0x%02X %s", Range.Major, Range.Minor,
           Range.Features, Range.MinHz, Range.MaxHz, Range.Flags, RkgVrrCalcCapsReasonName(Range.Reason));
  Check(strcmp(Got, Want) == 0 && Ok == ((Range.Reason == RKG_VRR_REASON_OK) ? 1u : 0u), "%s: %s", Name, Got);
}

// =====================================================================================================================
// 开关：不存在、0、1、2、0xFFFFFFFF
// =====================================================================================================================
static void
TestSwitch (void)
{
  uint32_t Inv = 0xDEADBEEFu;

  Section("switch");

  Check(RkgVrrCalcSwitch(0u, 0u, &Inv) == 0u && Inv == 0u, "switch absent reads 0");
  Check(RkgVrrCalcSwitch(1u, 0u, &Inv) == 0u && Inv == 0u, "switch 0 reads 0");
  Check(RkgVrrCalcSwitch(1u, 1u, &Inv) == 1u && Inv == 0u, "switch 1 reads 1");
  Check(RkgVrrCalcSwitch(1u, 2u, &Inv) == 0u && Inv == 1u, "switch 2 reads 0 and flags invalid");
  Check(RkgVrrCalcSwitch(1u, 0xFFFFFFFFu, &Inv) == 0u && Inv == 1u, "switch 0xFFFFFFFF reads 0 and flags invalid");
  Check(RkgVrrCalcSwitch(0u, 1u, NULL) == 0u, "absent switch reads 0 with no Invalid output");
}

// =====================================================================================================================
// DSP-SCAN-VRR-CAP 链路能力：EDID 的范围与判定、HF-VSDB、判定次序
// =====================================================================================================================
static void
TestVrrCaps (void)
{
  uint8_t            Variant[128];
  uint8_t            Variant260[128];
  uint8_t            NoContinuous[128];
  uint8_t            NotLimitsOnly[128];
  uint8_t            NoRange[128];
  uint8_t            Narrow[128];
  uint32_t           Min;
  uint32_t           Max;
  RKG_VRR_CAPS_IN    In;
  RKG_VRR_CAPS       Caps;

  Section("DSP-SCAN-VRR-CAP");

  // 三份真实 EDID 原样：都是 1.3，判 below 1.4，但范围描述符与特征字节照读。
  CheckRange("Pixio", g_EdidPixio, sizeof(g_EdidPixio), "edid 1.3 features 0x2A range 48-160 flags 0x00 edid below 1.4");
  CheckRange("Linkr", g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr),
             "edid 1.3 features 0x0A range 30-75 flags 0x00 edid below 1.4");
  CheckRange("SAMZHE", g_EdidLinkr, sizeof(g_EdidLinkr), "edid 1.3 features 0xEA range 29-120 flags 0x00 edid below 1.4");

  // 两份变体：Pixio 的版本 1.4、连续频率位 1、范围描述符只给范围；第二份的偏移位是 0x02、最高字节是 5
  // （加 255 得 260）。
  MakeRangeVariant(Variant, g_EdidPixio, 4u, 1u, 0x00u, 48u, 160u, 0x01u);
  MakeRangeVariant(Variant260, g_EdidPixio, 4u, 1u, 0x02u, 48u, 5u, 0x01u);
  CheckRange("Pixio variant 1.4 limits-only", Variant, 128u,
             "edid 1.4 features 0x2B range 48-160 flags 0x01 ok");
  CheckRange("Pixio variant with max offset", Variant260, 128u,
             "edid 1.4 features 0x2B range 48-260 flags 0x01 ok");

  // 三个不成立的原因。
  MakeRangeVariant(NoContinuous, g_EdidPixio, 4u, 0u, 0x00u, 48u, 160u, 0x01u);
  MakeRangeVariant(NotLimitsOnly, g_EdidPixio, 4u, 1u, 0x00u, 48u, 160u, 0x00u);
  MakeNoRangeVariant(NoRange, g_EdidPixio);
  CheckRange("1.4 without the continuous bit", NoContinuous, 128u,
             "edid 1.4 features 0x2A range 48-160 flags 0x01 no continuous frequency");
  CheckRange("1.4 with flags 0x00", NotLimitsOnly, 128u,
             "edid 1.4 features 0x2B range 48-160 flags 0x00 range descriptor is not limits-only");
  CheckRange("1.4 without a range descriptor", NoRange, 128u,
             "edid 1.4 features 0x2B range 0-0 flags 0x00 no range descriptor");
  CheckRange("Pixio truncated to one byte short", g_EdidPixio, 127u,
             "edid 0.0 features 0x00 range 0-0 flags 0x00 edid too short");

  // HF-VSDB 的 VRRmin 与 VRRmax：Pixio 有论坛块但两个值都是 0，另两份没有论坛块。
  Check(RkgVrrCalcHfVsdbVrr(g_EdidPixio, sizeof(g_EdidPixio), &Min, &Max) == 1u && Min == 0u && Max == 0u,
        "Pixio HF-VSDB found: VRRmin %u VRRmax %u", Min, Max);
  Check(RkgVrrCalcHfVsdbVrr(g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr), &Min, &Max) == 0u && Min == 0u && Max == 0u,
        "Linkr has no HF-VSDB: VRRmin %u VRRmax %u", Min, Max);
  Check(RkgVrrCalcHfVsdbVrr(g_EdidLinkr, sizeof(g_EdidLinkr), &Min, &Max) == 0u && Min == 0u && Max == 0u,
        "SAMZHE has no HF-VSDB: VRRmin %u VRRmax %u", Min, Max);

  // 判定次序。In.Edid 先按 RkgVrrCalcEdidRange 算好。
  memset(&In, 0, sizeof(In));
  In.Switch = 0u;
  In.HasEdid = 1u;
  In.Link = RKG_VRR_LINK_DP;
  In.MsaIgnore = 1u;
  (void)RkgVrrCalcEdidRange(Variant, 128u, &In.Edid);
  Check(RkgVrrCalcCaps(&In, &Caps) == 0u && Caps.Reason == RKG_VRR_REASON_SWITCH_OFF,
        "switch 0: %s", RkgVrrCalcCapsReasonName(Caps.Reason));

  In.Switch = 1u;
  In.HasEdid = 0u;
  Check(RkgVrrCalcCaps(&In, &Caps) == 0u && Caps.Reason == RKG_VRR_REASON_NO_EDID,
        "switch 1 without an edid: %s", RkgVrrCalcCapsReasonName(Caps.Reason));

  In.HasEdid = 1u;
  In.Link = RKG_VRR_LINK_HDMI;
  Check(RkgVrrCalcCaps(&In, &Caps) == 0u && Caps.Reason == RKG_VRR_REASON_HDMI,
        "HDMI with a limits-only EDID: %s", RkgVrrCalcCapsReasonName(Caps.Reason));

  In.Link = RKG_VRR_LINK_DP;
  In.MsaIgnore = 0u;
  Check(RkgVrrCalcCaps(&In, &Caps) == 0u && Caps.Reason == RKG_VRR_REASON_NO_MSA_IGNORE,
        "DP without MSA timing ignore: %s", RkgVrrCalcCapsReasonName(Caps.Reason));

  In.MsaIgnore = 1u;
  Check(RkgVrrCalcCaps(&In, &Caps) == 1u && Caps.Capable == 1u && Caps.MinMilliHz == 48000u &&
        Caps.MaxMilliHz == 160000u && Caps.Reason == RKG_VRR_REASON_OK,
        "DP with MSA timing ignore and 48-160 Hz: capable %u, %u-%u mHz", Caps.Capable, Caps.MinMilliHz,
        Caps.MaxMilliHz);

  MakeRangeVariant(Narrow, g_EdidPixio, 4u, 1u, 0x00u, 50u, 60u, 0x01u);
  (void)RkgVrrCalcEdidRange(Narrow, 128u, &In.Edid);
  Check(RkgVrrCalcCaps(&In, &Caps) == 0u && Caps.Reason == RKG_VRR_REASON_RANGE_TOO_NARROW,
        "DP with 50-60 Hz: %s", RkgVrrCalcCapsReasonName(Caps.Reason));

  // 原因串：日志按同一张表写。
  Check(strcmp(RkgVrrCalcCapsReasonName(RKG_VRR_REASON_NO_EDID), "no edid") == 0 &&
        strcmp(RkgVrrCalcCapsReasonName(RKG_VRR_REASON_HDMI), "hdmi vrr not implemented") == 0 &&
        strcmp(RkgVrrCalcCapsReasonName(RKG_VRR_REASON_NO_MSA_IGNORE), "no msa timing ignore") == 0 &&
        strcmp(RkgVrrCalcCapsReasonName(RKG_VRR_REASON_EDID_BELOW_1_4), "edid below 1.4") == 0 &&
        strcmp(RkgVrrCalcCapsReasonName(RKG_VRR_REASON_NOT_LIMITS_ONLY), "range descriptor is not limits-only") == 0 &&
        strcmp(RkgVrrCalcCapsReasonName(0xFFFFFFFFu), "unknown") == 0, "reason names");
}

// =====================================================================================================================
// DSP-SCAN-VRR-ENG 最长帧与当前行连读
// =====================================================================================================================
static void
CheckWrite (uint32_t Stale, uint32_t Line, uint32_t Vnom, uint32_t Vtotal, uint32_t VsEnd, uint32_t Kind,
            uint32_t Want)
{
  uint32_t Word = 0xDEADBEEFu;
  uint32_t Got = RkgVrrCalcWrite(Stale, Line, Vnom, Vtotal, VsEnd, RKG_VRR_GUARD_LINES, &Word);

  Check(Got == Kind && Word == Want, "write (stale %u, line %u, nominal %u, vtotal %u, vs end %u): %s 0x%08x", Stale,
        Line, Vnom, Vtotal, VsEnd, (Got == RKG_VRR_WRITE_VALUE) ? "write" : "none", Word);
}

static void
TestVrrEngine (void)
{
  uint32_t Ok = 0xDEADBEEFu;

  Section("DSP-SCAN-VRR-ENG");

  Check(RkgVrrCalcVtotalMax(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 48000u) == 1406u,
        "1080p60 at 48000 mHz: 1406 lines");
  Check(RkgVrrCalcVtotalMax(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 40000u) == 1687u,
        "1080p60 at 40000 mHz: 1687 lines");
  Check(RkgVrrCalcVtotalMax(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 30000u) == 2250u,
        "1080p60 at 30000 mHz: 2250 lines");
  Check(RkgVrrCalcVtotalMax(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 60000u) == 1125u,
        "1080p60 at 60000 mHz stays at the nominal 1125 lines");
  Check(RkgVrrCalcVtotalMax(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 61000u) == 1125u,
        "1080p60 at 61000 mHz stays at the nominal 1125 lines");
  Check(RkgVrrCalcVtotalMax(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 1000u) == 8191u,
        "1080p60 at 1000 mHz is clamped to 8191 lines");
  Check(RkgVrrCalcVtotalMax(k2160p60.PclkKhz, k2160p60.Htotal, k2160p60.Vnom, 48000u) == 2812u,
        "2160p60 at 48000 mHz: 2812 lines");
  Check(RkgVrrCalcVtotalMax(k2160p60.PclkKhz, k2160p60.Htotal, k2160p60.Vnom, 40000u) == 3375u,
        "2160p60 at 40000 mHz: 3375 lines");
  Check(RkgVrrCalcVtotalMax(k2160p60.PclkKhz, k2160p60.Htotal, k2160p60.Vnom, 30000u) == 4500u,
        "2160p60 at 30000 mHz: 4500 lines");

  // 两次读数：开发板实测的 VP1 当前行 0x01B5（437）连读两次；另输入计数器回绕与差两行。
  Check(RkgVrrCalcVcntPick(437u, 437u, &Ok) == 437u && Ok == 1u, "437 then 437: keep 437");
  Check(RkgVrrCalcVcntPick(500u, 501u, &Ok) == 501u && Ok == 1u, "500 then 501: keep 501");
  Check(RkgVrrCalcVcntPick(500u, 503u, &Ok) == 503u && Ok == 0u, "500 then 503 is two lines apart, read again");
  Check(RkgVrrCalcVcntPick(8191u, 0u, &Ok) == 0u && Ok == 1u, "8191 then 0 wraps to one line, keep 0");
  // 开发板实测：VP1 的 +0x64 连读 20 次，前两次的 [28:16] 是 0x01B5（437）与 0x01C8（456）。两次之间隔了 19 行，
  // 连读不成立，引擎要重读（取值是后一次 456）。
  Check(RkgVrrCalcVcntPick(437u, 456u, &Ok) == 456u && Ok == 0u,
        "board VP1 reads 437 then 456: 19 lines apart, read again and keep 456");
  // VP2 的那 20 次读到全 0（第二个口没出图，不能判读），这里按它记一格；另一个 0 → 1 是第二个口出图之后的构造值，
  // 相邻两行连读成立。
  Check(RkgVrrCalcVcntPick(0u, 0u, &Ok) == 0u && Ok == 1u,
        "board VP2 reads 0 then 0 while the port is not lit: keep 0");
  Check(RkgVrrCalcVcntPick(0u, 1u, &Ok) == 1u && Ok == 1u, "constructed VP2 0 then 1: one line apart, keep 1");

  // 扫描期间唯一写函数的判定：1080p60 的名义 1125 行、最长帧 1406 行、场同步结束 5。
  CheckWrite(1u, 0u, 1125u, 1406u, 5u, RKG_VRR_WRITE_NONE, 0u);
  CheckWrite(0u, 0u, 1125u, 1124u, 5u, RKG_VRR_WRITE_NONE, 0u);
  CheckWrite(0u, 1400u, 1125u, 1405u, 5u, RKG_VRR_WRITE_NONE, 0u);
  CheckWrite(0u, 0u, 1125u, 1406u, 5u, RKG_VRR_WRITE_VALUE, 0x057E8005u);
  CheckWrite(0u, 0u, 0u, 1406u, 5u, RKG_VRR_WRITE_NONE, 0u);
  CheckWrite(0u, 0u, 1125u, 8192u, 5u, RKG_VRR_WRITE_NONE, 0u);
  CheckWrite(0u, 8192u, 1125u, 8191u, 5u, RKG_VRR_WRITE_NONE, 0u);
  CheckWrite(0u, 0u, 1125u, 8191u, 5u, RKG_VRR_WRITE_VALUE, 0x1FFF8005u);
  // 场同步结束行的低 16 位只取 [12:0]：0x2005 写出去仍是 5。
  CheckWrite(0u, 0u, 1125u, 1406u, 0x2005u, RKG_VRR_WRITE_VALUE, 0x057E8005u);

  // 名义模式的刷新率高于链路最高频率：1080p60 与 2160p60 都是 60000 毫赫兹。
  Check(RkgVrrCalcAboveRange(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 60000u) == 0u,
        "1080p60 at a 60000 mHz maximum is inside the range");
  Check(RkgVrrCalcAboveRange(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 59999u) == 1u,
        "1080p60 at a 59999 mHz maximum is above the range");
  Check(RkgVrrCalcAboveRange(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 160000u) == 0u,
        "1080p60 at a 160000 mHz maximum is inside the range");
  Check(RkgVrrCalcAboveRange(k2160p60.PclkKhz, k2160p60.Htotal, k2160p60.Vnom, 59999u) == 1u,
        "2160p60 at a 59999 mHz maximum is above the range");
  Check(RkgVrrCalcAboveRange(k1080p60.PclkKhz, k1080p60.Htotal, k1080p60.Vnom, 0u) == 0u,
        "no link maximum: not above the range");
  Check(RkgVrrCalcAboveRange(0u, k1080p60.Htotal, k1080p60.Vnom, 60000u) == 0u,
        "no pixel clock: not above the range");

  // DP 目标（目标 2，VP0）也按同一套判记名义时序：2160p60 + 48～160 Hz 的链路记成 NOMINAL、最长帧 2812 行，
  // 引擎本身什么都不写；链路不支持、高于范围、没有时序各一格。
  {
    RKG_VRR_NOTE_STATE St;
    uint32_t           Reason;

    Reason = RkgVrrCalcNote(k2160p60.PclkKhz, k2160p60.Htotal, k2160p60.Vnom, 1u, 48000u, 160000u, &St);
    Check(Reason == RKG_VRR_NOTE_OK && St.Mode == RKG_VRR_MODE_NOMINAL && St.Stale == 0u && St.Vnom == 2250u &&
          St.VtotalMax == 2812u,
          "DP target 2 4K60 at 48-160 Hz: nominal 2250, max 2812, mode nominal, nothing written");
    Reason = RkgVrrCalcNote(k2160p60.PclkKhz, k2160p60.Htotal, k2160p60.Vnom, 0u, 0u, 0u, &St);
    Check(Reason == RKG_VRR_NOTE_NOT_CAPABLE && St.Mode == RKG_VRR_MODE_NOMINAL && St.Stale == 0u &&
          St.VtotalMax == 2250u, "DP target 2 without variable refresh: nominal 2250, max stays 2250");
    Reason = RkgVrrCalcNote(k2160p60.PclkKhz, k2160p60.Htotal, k2160p60.Vnom, 1u, 48000u, 59999u, &St);
    Check(Reason == RKG_VRR_NOTE_ABOVE_RANGE && St.VtotalMax == 2250u,
          "DP target 2 above the link range: max stays 2250");
    Reason = RkgVrrCalcNote(k2160p60.PclkKhz, k2160p60.Htotal, 0u, 1u, 48000u, 160000u, &St);
    Check(Reason == RKG_VRR_NOTE_BAD_TIMING && St.Stale == 1u && St.Vnom == 0u,
          "DP target 2 without a timing: stale, nothing written");
  }

  // 时序没变的提交（没有写组）：寄存器里可能还是拉长的值，记下"下一次帧开始写 Vnom"，置过期位，当前值记成未知。
  {
    RKG_VRR_EXIT_STATE E;

    RkgVrrCalcExit(1406u, &E);
    Check(E.Mode == RKG_VRR_MODE_NOMINAL && E.Stale == 1u && E.FsWrite == 1406u && E.FsWriteValid == 1u &&
          E.CurVtotal == 0u, "exit without a write group: nominal, stale, next frame writes 1406, current unknown");
    RkgVrrCalcExit(0u, &E);
    Check(E.Mode == RKG_VRR_MODE_NOMINAL && E.Stale == 1u && E.FsWrite == 0u && E.FsWriteValid == 0u,
          "exit without a nominal timing: nothing to write back");
  }

  // 时序没变的提交对引擎做哪一件事：已有名义时序时退出；还没有时记一次。第一个口沿用固件的 2160p60 时序、源是
  // 1080p 时，设备启动后的第一次提交只重写图层（时序没变），那时本口还没有名义时序：要记下 2250 行的那一条，
  // 之后引擎与周期帧通知才有时序可用。
  {
    RKG_VRR_NOTE_STATE St;

    Check(RkgVrrCalcSameTiming(0u) == RKG_VRR_SAME_NOTE,
          "unchanged-timing commit with no nominal timing yet (first commit, layer only): note the applied timing");
    Check(RkgVrrCalcSameTiming(k2160p60.Vnom) == RKG_VRR_SAME_EXIT &&
          RkgVrrCalcSameTiming(k1080p60.Vnom) == RKG_VRR_SAME_EXIT,
          "unchanged-timing commit with a nominal timing: exit, the record is kept");
    Check(RkgVrrCalcNote(k2160p60.PclkKhz, k2160p60.Htotal, k2160p60.Vnom, 0u, 48000u, 160000u, &St) ==
              RKG_VRR_NOTE_NOT_CAPABLE && St.Vnom == 2250u && St.Stale == 0u,
          "first port firmware 2160p60 (hdmi, not capable) noted on that commit: nominal 2250, not stale");
  }
}

// =====================================================================================================================
// DSP-SCAN-VRR-FLIP 不撕裂立即翻页的写入值
// =====================================================================================================================
static void
CheckNoTear (uint32_t Line, uint32_t Vnom, uint32_t VtotalMax, uint32_t Guard, uint32_t Kind, uint32_t Value)
{
  uint32_t Vtotal = 0xDEADBEEFu;
  uint32_t Got = RkgVrrCalcNoTear(Line, Vnom, VtotalMax, Guard, &Vtotal);

  Check(Got == Kind && Vtotal == Value, "line %u of %u (max %u, guard %u): %s %u", Line, Vnom, VtotalMax, Guard,
        (Got == RKG_VRR_WRITE_VALUE) ? "write" : "none", Vtotal);
}

// 非名义模式下的扫描行：当前行是整帧的计数，场有效区从 VactSt 起、共 ActiveLines 行。
static void
CheckScanLine (uint32_t Vcnt, uint32_t VactSt, uint32_t ActiveLines, uint32_t WantLine, uint32_t WantBlank)
{
  uint32_t Line = 0xDEADBEEFu;
  uint32_t Blank = 0xDEADBEEFu;
  uint32_t Ok = RkgVrrCalcScanLine(Vcnt, VactSt, ActiveLines, &Line, &Blank);

  Check(Ok == 1u && Line == WantLine && Blank == WantBlank, "vcnt %u (active from %u, %u lines): line %u, blank %u",
        Vcnt, VactSt, ActiveLines, Line, Blank);
}

static void
TestVrrFlip (void)
{
  Section("DSP-SCAN-VRR-FLIP");

  CheckNoTear(0u, 1125u, 1406u, 8u, RKG_VRR_WRITE_VALUE, 1125u);
  CheckNoTear(500u, 1125u, 1406u, 8u, RKG_VRR_WRITE_VALUE, 1125u);
  CheckNoTear(1100u, 1125u, 1406u, 8u, RKG_VRR_WRITE_VALUE, 1125u);
  CheckNoTear(1117u, 1125u, 1406u, 8u, RKG_VRR_WRITE_VALUE, 1125u);
  CheckNoTear(1118u, 1125u, 1406u, 8u, RKG_VRR_WRITE_VALUE, 1126u);
  CheckNoTear(1121u, 1125u, 1406u, 8u, RKG_VRR_WRITE_VALUE, 1129u);
  CheckNoTear(1200u, 1125u, 1406u, 8u, RKG_VRR_WRITE_VALUE, 1208u);
  CheckNoTear(1397u, 1125u, 1406u, 8u, RKG_VRR_WRITE_VALUE, 1405u);
  CheckNoTear(1398u, 1125u, 1406u, 8u, RKG_VRR_WRITE_NONE, 0u);
  CheckNoTear(1405u, 1125u, 1406u, 8u, RKG_VRR_WRITE_NONE, 0u);
  CheckNoTear(1406u, 1125u, 1406u, 8u, RKG_VRR_WRITE_NONE, 0u);

  // 平面标志：开发板实测的桌面翻页 0x5（开着的平面、下一帧生效，没有不撕裂位），构造值 0x21（开着的平面 + 不撕裂）、
  // 0x25（开着的平面 + 下一帧生效 + 不撕裂）；另判关着的平面带不撕裂位、以及只带 FlipImmediate 的 0x2 都不算。
  {
    uint32_t Flags[2];

    Flags[0] = 0x00000005u;
    Check(RkgVrrCalcPlaneNoTear(Flags, 1u) == 0u, "plane flags 0x5 (the board desktop flip): no no-tearing flag");
    Flags[0] = 0x00000021u;
    Check(RkgVrrCalcPlaneNoTear(Flags, 1u) == 1u, "plane flags 0x21: no-tearing flag");
    Flags[0] = 0x00000025u;
    Check(RkgVrrCalcPlaneNoTear(Flags, 1u) == 1u, "plane flags 0x25: no-tearing flag with FlipOnNextVSync");
    Flags[0] = 0x00000020u;
    Check(RkgVrrCalcPlaneNoTear(Flags, 1u) == 0u, "plane flags 0x20 with the plane off: not counted");
    Flags[0] = 0x00000002u;
    Check(RkgVrrCalcPlaneNoTear(Flags, 1u) == 0u, "plane flags 0x2 (immediate flip, tearing allowed): not counted");
    Flags[0] = 0x00000005u;
    Flags[1] = 0x00000021u;
    Check(RkgVrrCalcPlaneNoTear(Flags, 2u) == 1u, "two planes, only the second one no-tearing: counted");
    Check(RkgVrrCalcPlaneNoTear(NULL, 0u) == 0u, "no plane table: not counted");
  }

  // 进入与退出：1080p60、名义 1125 行、最长 1406 行；当前行 500（有效区内）与 1200（拉长的前肩里）。
  {
    RKG_VRR_FLIP_IN    In;
    RKG_VRR_FLIP_STATE St;

    In.Extendable = 1u;
    In.Mode = RKG_VRR_MODE_NOMINAL;
    In.Vnom = 1125u;
    In.VtotalMax = 1406u;
    In.NoTear = 1u;
    In.Duration = 0u;
    In.DurationOk = 0u;
    In.PclkKhz = 148500u;
    In.Htotal = 2200u;
    In.Line = 500u;
    Check(RkgVrrCalcFlip(&In, &St) == 1u && St.Mode == RKG_VRR_MODE_VARIABLE && St.Changed == 1u &&
          St.Why == RKG_VRR_WHY_NOTEAR && St.Exit == 0u && St.Write == RKG_VRR_WRITE_VALUE &&
          St.Vtotal == 1125u && St.Arm == 1u && St.FsWrite == 1406u,
          "nominal plus a no-tearing flip at line 500: variable, this frame 1125, next frame 1406");

    In.Mode = RKG_VRR_MODE_VARIABLE;
    In.Line = 1200u;
    Check(RkgVrrCalcFlip(&In, &St) == 1u && St.Mode == RKG_VRR_MODE_VARIABLE && St.Changed == 0u &&
          St.Write == RKG_VRR_WRITE_VALUE && St.Vtotal == 1208u && St.Arm == 1u && St.FsWrite == 1406u,
          "variable plus a no-tearing flip at line 1200: this frame ends at 1208");

    In.NoTear = 0u;
    Check(RkgVrrCalcFlip(&In, &St) == 1u && St.Mode == RKG_VRR_MODE_NOMINAL && St.Changed == 1u &&
          St.Why == RKG_VRR_WHY_PLAIN && St.Exit == 1u && St.Write == RKG_VRR_WRITE_NONE && St.Arm == 1u &&
          St.FsWrite == 1125u,
          "variable plus a plain flip: nominal, the next frame start writes 1125");

    In.Mode = RKG_VRR_MODE_NOMINAL;
    Check(RkgVrrCalcFlip(&In, &St) == 1u && St.Mode == RKG_VRR_MODE_NOMINAL && St.Changed == 0u && St.Exit == 0u &&
          St.Write == RKG_VRR_WRITE_NONE && St.Arm == 0u,
          "nominal plus a plain flip: nothing changes");

    In.Extendable = 0u;
    In.NoTear = 1u;
    Check(RkgVrrCalcFlip(&In, &St) == 0u, "not extendable plus a no-tearing flip: nothing changes (an HDMI port)");

    // 带呈现时长、源判定通过的翻页：固定帧长（1080p60 的 416667 选中 k = 2、v = 1406），下一帧开始写入。
    In.Extendable = 1u;
    In.Mode = RKG_VRR_MODE_VARIABLE;
    In.NoTear = 0u;
    In.Duration = 416667u;
    In.DurationOk = 1u;
    Check(RkgVrrCalcFlip(&In, &St) == 1u && St.Mode == RKG_VRR_MODE_FIXED && St.Changed == 1u &&
          St.Why == RKG_VRR_WHY_DURATION && St.Exit == 0u && St.Write == RKG_VRR_WRITE_NONE && St.Arm == 1u &&
          St.FsWrite == 1406u && St.K == 2u,
          "a flip with a present duration fixes the frame at 1406 lines on the next frame start");

    // 源判定不通过（本源的某个目标不支持可变刷新率、复制时时序不同）时这一笔的时长被忽略：按没有时长处理。
    In.DurationOk = 0u;
    Check(RkgVrrCalcFlip(&In, &St) == 1u && St.Mode == RKG_VRR_MODE_NOMINAL && St.Changed == 1u && St.Exit == 1u &&
          St.Why == RKG_VRR_WHY_PLAIN && St.Arm == 1u && St.FsWrite == 1125u,
          "a flip whose duration the source cannot use: nominal, the next frame start writes 1125");
  }

  Check(strcmp(RkgVrrCalcModeName(RKG_VRR_MODE_VARIABLE), "variable") == 0 &&
        strcmp(RkgVrrCalcModeName(RKG_VRR_MODE_FIXED), "fixed") == 0 &&
        strcmp(RkgVrrCalcModeName(RKG_VRR_MODE_NOMINAL), "nominal") == 0 &&
        strcmp(RkgVrrCalcModeName(7u), "unknown") == 0 &&
        strcmp(RkgVrrCalcWhyName(RKG_VRR_WHY_NOTEAR), "no-tearing flip") == 0 &&
        strcmp(RkgVrrCalcWhyName(RKG_VRR_WHY_PLAIN), "flip without the no-tearing flag") == 0 &&
        strcmp(RkgVrrCalcWhyName(RKG_VRR_WHY_COMMIT), "vidpn commit") == 0 &&
        strcmp(RkgVrrCalcWhyName(7u), "unknown") == 0, "mode and reason names");

  // 非名义模式的扫描行：开发板实测的场有效区从第 41 行起、1080 行（VACT_ST_END 0x00290461）。
  // 41 是有效区第一行、500 在有效区内、1200 在拉长的前肩里、40 在有效区之前：后两个都报最后一个有效行并置消隐。
  CheckScanLine(41u, 41u, 1080u, 0u, 0u);
  CheckScanLine(500u, 41u, 1080u, 459u, 0u);
  CheckScanLine(1200u, 41u, 1080u, 1079u, 1u);
  CheckScanLine(40u, 41u, 1080u, 1079u, 1u);
  {
    uint32_t Line = 0xDEADBEEFu;
    uint32_t Blank = 0xDEADBEEFu;

    Check(RkgVrrCalcScanLine(41u, 41u, 0u, &Line, &Blank) == 0u && Line == 0u && Blank == 0u,
          "no active lines: no scan line");
  }
}

// =====================================================================================================================
// DSP-SCAN-PDUR-CALC 呈现时长的可达帧长
// =====================================================================================================================
static void
CheckDuration (const TIMING *Timing, uint32_t VtotalMax, uint32_t D, uint32_t Kind, uint32_t Smaller, uint32_t Larger,
               uint32_t K, uint32_t Vtotal)
{
  RKG_PDUR_RESULT Result;
  const char     *Name;
  uint32_t        Ok;

  Ok = RkgVrrCalcDuration(D, Timing->PclkKhz, Timing->Htotal, Timing->Vnom, VtotalMax, &Result);
  Name = (Result.Kind == RKG_PDUR_NOMINAL) ? "nominal" : ((Result.Kind == RKG_PDUR_FIXED) ? "fixed" : "unsupported");
  Check(Ok == 1u && Result.Kind == Kind && Result.Smaller == Smaller && Result.Larger == Larger && Result.K == K &&
        Result.Vtotal == Vtotal, "%s D %u: %s smaller %u larger %u k %u vtotal %u", Timing->Name, D, Name,
        Result.Smaller, Result.Larger, Result.K, Result.Vtotal);
}

static void
TestPresentDuration (void)
{
  Section("DSP-SCAN-PDUR-CALC");

  // 1080p60：名义帧长 166667，最长帧 1406 行（48 Hz）。
  CheckDuration(&k1080p60, 1406u, 416667u, RKG_PDUR_FIXED, 416593u, 500000u, 2u, 1406u);
  CheckDuration(&k1080p60, 1406u, 417083u, RKG_PDUR_FIXED, 416593u, 500000u, 2u, 1406u);
  CheckDuration(&k1080p60, 1406u, 416593u, RKG_PDUR_FIXED, 416593u, 500000u, 2u, 1406u);
  CheckDuration(&k1080p60, 1406u, 333333u, RKG_PDUR_NOMINAL, 208296u, 333333u, 2u, 1125u);
  CheckDuration(&k1080p60, 1406u, 200000u, RKG_PDUR_FIXED, 200000u, 200000u, 1u, 1350u);
  CheckDuration(&k1080p60, 1406u, 166667u, RKG_PDUR_NOMINAL, 166667u, 166815u, 1u, 1125u);
  CheckDuration(&k1080p60, 1406u, 166666u, RKG_PDUR_NOMINAL, 0u, 166667u, 1u, 1125u);
  CheckDuration(&k1080p60, 1406u, 100000u, RKG_PDUR_NOMINAL, 0u, 166667u, 1u, 1125u);
  CheckDuration(&k1080p60, 1406u, 500000u, RKG_PDUR_NOMINAL, 500000u, 500000u, 3u, 1125u);
  CheckDuration(&k1080p60, 1406u, 2000000u, RKG_PDUR_FIXED, 833185u, 0u, 4u, 1406u);
  CheckDuration(&k1080p60, 1406u, 0u, RKG_PDUR_NOMINAL, 0u, 0u, 0u, 1125u);
  CheckDuration(&k1080p60, 1406u, RKG_VRR_DURATION_MAX, RKG_PDUR_NOMINAL, 0u, 0u, 0u, 1125u);

  // 2160p60：名义帧长 166667，最长帧 2812 行（48 Hz）。
  CheckDuration(&k2160p60, 2812u, 416667u, RKG_PDUR_FIXED, 416593u, 500000u, 2u, 2812u);
  CheckDuration(&k2160p60, 2812u, 200000u, RKG_PDUR_FIXED, 200000u, 200000u, 1u, 2700u);
  CheckDuration(&k2160p60, 2812u, 166667u, RKG_PDUR_NOMINAL, 166667u, 166741u, 1u, 2250u);
}

// =====================================================================================================================
// DSP-SCAN-PDUR-KMD 源判定与固定帧长
// =====================================================================================================================
static void
TestPdurSource (void)
{
  RKG_PDUR_SRC_IN    In;
  RKG_PDUR_SRC       Src;
  RKG_VRR_FLIP_IN    Fi;
  RKG_VRR_FLIP_STATE St;

  Section("DSP-SCAN-PDUR-KMD");

  // 复制模式下两个 HDMI 口都支持、时序都是 1080p60（开发板实测的名义时序与 48 Hz 的最长帧）。
  memset(&In, 0, sizeof(In));
  memset(&Src, 0, sizeof(Src));
  In.Targets = 0x3u;
  In.Target[0].Capable = 1u;
  In.Target[0].PclkKhz = k1080p60.PclkKhz;
  In.Target[0].Htotal = k1080p60.Htotal;
  In.Target[0].Vnom = k1080p60.Vnom;
  In.Target[0].VtotalMax = 1406u;
  In.Target[1] = In.Target[0];
  Check(RkgVrrCalcPdurSource(&In, &Src) == 1u && Src.Supported == 1u && Src.Reason == RKG_PDUR_REASON_OK &&
        Src.PclkKhz == 148500u && Src.Htotal == 2200u && Src.Vnom == 1125u && Src.VtotalMax == 1406u,
        "clone 1080p60 at both ports: supported (pclk %u htotal %u vtotal %u max %u)", Src.PclkKhz, Src.Htotal,
        Src.Vnom, Src.VtotalMax);

  // 只接一个目标（单口）：只看自己。
  In.Targets = 0x1u;
  Check(RkgVrrCalcPdurSource(&In, &Src) == 1u && Src.Vnom == 1125u, "one port alone: supported");

  // 一个目标不支持可变刷新率：回答 0/0 的原因。
  In.Targets = 0x3u;
  In.Target[1].Capable = 0u;
  Check(RkgVrrCalcPdurSource(&In, &Src) == 0u && Src.Supported == 0u &&
        Src.Reason == RKG_PDUR_REASON_TARGET_NOT_CAPABLE && Src.PclkKhz == 0u && Src.Vnom == 0u,
        "one port not capable: target not capable, no timing written");

  // 复制时两个口的时序不同（1080p60 与 2160p60，Pixio 的 DTD1）。
  In.Target[1].Capable = 1u;
  In.Target[1].PclkKhz = k2160p60.PclkKhz;
  In.Target[1].Htotal = k2160p60.Htotal;
  In.Target[1].Vnom = k2160p60.Vnom;
  In.Target[1].VtotalMax = 2812u;
  Check(RkgVrrCalcPdurSource(&In, &Src) == 0u && Src.Reason == RKG_PDUR_REASON_CLONE_DIFFERS,
        "clone 1080p60 and 2160p60: clone timings differ");

  // 目标还没有名义时序（口关着、没出图）、位图为空、位图里有不存在的目标号。
  In.Target[1] = In.Target[0];
  In.Target[0].Stale = 1u;
  Check(RkgVrrCalcPdurSource(&In, &Src) == 0u && Src.Reason == RKG_PDUR_REASON_NO_TIMING,
        "one port without nominal timing: no nominal timing");
  In.Target[0].Stale = 0u;
  In.Targets = 0u;
  Check(RkgVrrCalcPdurSource(&In, &Src) == 0u && Src.Reason == RKG_PDUR_REASON_NO_TIMING, "no target: no timing");
  In.Targets = 0x8u;
  Check(RkgVrrCalcPdurSource(&In, &Src) == 0u && Src.Reason == RKG_PDUR_REASON_NO_TIMING,
        "target bit 3 does not exist: no timing");
  Check(RkgVrrCalcPdurSource(NULL, &Src) == 0u && RkgVrrCalcPdurSource(&In, NULL) == 0u, "null inputs: not supported");

  Check(strcmp(RkgVrrCalcPdurReasonName(RKG_PDUR_REASON_OK), "ok") == 0 &&
        strcmp(RkgVrrCalcPdurReasonName(RKG_PDUR_REASON_DURATION_MAX), "duration max") == 0 &&
        strcmp(RkgVrrCalcPdurReasonName(RKG_PDUR_REASON_TARGET_NOT_CAPABLE), "target not capable") == 0 &&
        strcmp(RkgVrrCalcPdurReasonName(RKG_PDUR_REASON_CLONE_DIFFERS), "clone timings differ") == 0 &&
        strcmp(RkgVrrCalcPdurReasonName(RKG_PDUR_REASON_NO_TIMING), "no nominal timing") == 0 &&
        strcmp(RkgVrrCalcPdurReasonName(RKG_PDUR_REASON_NO_DURATION), "no reachable duration") == 0 &&
        strcmp(RkgVrrCalcPdurReasonName(99u), "unknown") == 0, "reason names");

  // 翻页带时长：D = 416667（板上实测的第一个值）选中 k = 2、v = 1406，固定成 1406 行，下一帧开始写。
  // 同一笔带不撕裂位时以固定为准（模式从可变变固定）。
  Fi.Extendable = 1u;
  Fi.Mode = RKG_VRR_MODE_VARIABLE;
  Fi.Vnom = 1125u;
  Fi.VtotalMax = 1406u;
  Fi.NoTear = 1u;
  Fi.Duration = 416667u;
  Fi.DurationOk = 1u;
  Fi.PclkKhz = 148500u;
  Fi.Htotal = 2200u;
  Fi.Line = 500u;
  Check(RkgVrrCalcFlip(&Fi, &St) == 1u && St.Mode == RKG_VRR_MODE_FIXED && St.Changed == 1u &&
        St.Why == RKG_VRR_WHY_DURATION && St.Arm == 1u && St.FsWrite == 1406u && St.K == 2u &&
        St.Write == RKG_VRR_WRITE_NONE && St.Exit == 0u,
        "D 416667 from variable with the no-tearing flag: fixed k 2 vtotal 1406 on the next frame start");

  // D = 333333 选中名义帧长（k = 2、v = 1125）：按没有时长处理，这一笔带不撕裂位 → 可变模式。
  Fi.Duration = 333333u;
  Check(RkgVrrCalcFlip(&Fi, &St) == 1u && St.Mode == RKG_VRR_MODE_VARIABLE && St.Why == RKG_VRR_WHY_NOTEAR &&
        St.FsWrite == 1406u && St.K == 0u, "D 333333 selects the nominal frame: variable");

  // 固定模式下 D 选中名义帧长、又不带不撕裂位：退出，下一次帧开始写回名义值。
  Fi.Mode = RKG_VRR_MODE_FIXED;
  Fi.NoTear = 0u;
  Check(RkgVrrCalcFlip(&Fi, &St) == 1u && St.Mode == RKG_VRR_MODE_NOMINAL && St.Exit == 1u && St.Arm == 1u &&
        St.FsWrite == 1125u && St.Changed == 1u, "fixed plus a nominal D without the no-tearing flag: nominal");

  // 源判定不通过（DurationOk = 0）时按 0 处理：带时长的普通翻页照常退出。
  Fi.Mode = RKG_VRR_MODE_FIXED;
  Fi.Duration = 416667u;
  Fi.DurationOk = 0u;
  Check(RkgVrrCalcFlip(&Fi, &St) == 1u && St.Mode == RKG_VRR_MODE_NOMINAL && St.Exit == 1u && St.FsWrite == 1125u,
        "an unsupported duration is ignored: the flip exits the fixed mode");

  // DURATION_MAX 与 D = 0 一样按没有时长处理（原因由调用方写一次）。
  Fi.Duration = RKG_VRR_DURATION_MAX;
  Fi.DurationOk = 1u;
  Check(RkgVrrCalcFlip(&Fi, &St) == 1u && St.Mode == RKG_VRR_MODE_NOMINAL && St.Exit == 1u,
        "DURATION_MAX is handled as 0: nominal");
}

// =====================================================================================================================
// DSP-SCAN-PFN-LINE 周期帧通知的行号
// =====================================================================================================================
static void
CheckPfnLine (const TIMING *Timing, uint32_t FsLine, uint32_t Time, uint32_t Reject, uint32_t Line)
{
  const char *Reason = "unset";
  uint32_t    Out = 0xDEADBEEFu;
  uint32_t    Ok;

  Ok = RkgPfnCalcLine(Time, Timing->PclkKhz, Timing->Htotal, Timing->Vnom, FsLine, &Out, &Reason);
  if (Reject != 0u) {
    Check(Ok == 0u && Reason != NULL && strcmp(Reason, "time longer than a frame") == 0,
          "%s frame start %u time %u: rejected (%s)", Timing->Name, FsLine, Time,
          (Reason != NULL) ? Reason : "null");
  } else {
    Check(Ok == 1u && Out == Line && Reason == NULL, "%s frame start %u time %u: line %u", Timing->Name, FsLine, Time,
          Out);
  }
}

static void
TestPfnLine (void)
{
  Section("DSP-SCAN-PFN-LINE");

  // 1080p60：帧开始所在行 0（还没有读到）与开发板实测的 41；另传入帧内靠后的 1084。
  CheckPfnLine(&k1080p60, 0u, 0u, 0u, 0u);
  CheckPfnLine(&k1080p60, 0u, 1u, 0u, 1124u);
  CheckPfnLine(&k1080p60, 0u, 10000u, 0u, 1057u);
  CheckPfnLine(&k1080p60, 0u, 20000u, 0u, 990u);
  CheckPfnLine(&k1080p60, 0u, 166666u, 0u, 0u);
  CheckPfnLine(&k1080p60, 0u, 166667u, 1u, 0u);
  CheckPfnLine(&k1080p60, 0u, 200000u, 1u, 0u);
  CheckPfnLine(&k1080p60, 41u, 0u, 0u, 41u);
  CheckPfnLine(&k1080p60, 41u, 1u, 0u, 40u);
  CheckPfnLine(&k1080p60, 41u, 10000u, 0u, 1098u);
  CheckPfnLine(&k1080p60, 41u, 20000u, 0u, 1031u);
  CheckPfnLine(&k1080p60, 1084u, 20000u, 0u, 949u);

  // 开发板实测的当前行读数（第二个口 VP1 连读 20 次里的 0x01B5 = 437 与 0x01C8 = 456）作帧开始行：两次读数落在
  // 帧中段，不是帧开始所在行，但换算是同一条式子，一样要按真实读数走一遍。
  CheckPfnLine(&k1080p60, 437u, 0u, 0u, 437u);
  CheckPfnLine(&k1080p60, 437u, 1u, 0u, 436u);
  CheckPfnLine(&k1080p60, 437u, 10000u, 0u, 369u);
  CheckPfnLine(&k1080p60, 437u, 20000u, 0u, 302u);
  CheckPfnLine(&k1080p60, 456u, 0u, 0u, 456u);
  CheckPfnLine(&k1080p60, 456u, 10000u, 0u, 388u);

  // 2160p60：行数按 2250 回绕。
  CheckPfnLine(&k2160p60, 0u, 20000u, 0u, 1980u);
  CheckPfnLine(&k2160p60, 0u, 10000u, 0u, 2115u);

  // 源 1080p、目标 2160p（第一个口沿用固件时序，路径缩放）：比较行按目标的时序算，与源的大小无关。
  // 开发板上帧开始行读到 0 与 1 交替：两个读数各自的比较行只差一行。
  CheckPfnLine(&k2160p60, 1u, 20000u, 0u, 1981u);
  CheckPfnLine(&k2160p60, 0u, 166666u, 0u, 0u);
  CheckPfnLine(&k2160p60, 0u, 166667u, 1u, 0u);

  // 本目标还没有名义时序（三个字都是 0）：算不出比较行，原因是没有时序，不是 Time 太长。
  {
    const char *Reason = "unset";
    uint32_t    Out = 0xDEADBEEFu;

    Check(RkgPfnCalcLine(20000u, 0u, 0u, 0u, 0u, &Out, &Reason) == 0u && Out == 0xDEADBEEFu && Reason != NULL &&
          strcmp(Reason, "no timing") == 0, "no nominal timing, time 20000: no line (%s)",
          (Reason != NULL) ? Reason : "null");
  }

  // 帧开始行动了没有：相差不超过一行不算动，差按总行数回绕。
  Check(RkgPfnCalcFsMoved(RKG_PFN_FS_UNSET, 0u, 2250u) == 1u, "frame start line: no earlier value, moved");
  Check(RkgPfnCalcFsMoved(0u, 1u, 2250u) == 0u && RkgPfnCalcFsMoved(1u, 0u, 2250u) == 0u,
        "frame start line 0 <-> 1 of 2250 (the board reading): not moved");
  Check(RkgPfnCalcFsMoved(0u, 0u, 2250u) == 0u && RkgPfnCalcFsMoved(41u, 41u, 1125u) == 0u,
        "frame start line unchanged: not moved");
  Check(RkgPfnCalcFsMoved(0u, 2u, 2250u) == 1u && RkgPfnCalcFsMoved(2u, 0u, 2250u) == 1u,
        "frame start line 0 <-> 2 of 2250: moved");
  Check(RkgPfnCalcFsMoved(0u, 2249u, 2250u) == 0u && RkgPfnCalcFsMoved(2249u, 0u, 2250u) == 0u,
        "frame start line 0 <-> 2249 of 2250 (neighbours across the frame end): not moved");
  Check(RkgPfnCalcFsMoved(0u, 2248u, 2250u) == 1u && RkgPfnCalcFsMoved(1u, 2249u, 2250u) == 1u,
        "frame start line two lines apart across the frame end: moved");
  Check(RkgPfnCalcFsMoved(0u, 41u, 1125u) == 1u, "frame start line 0 -> 41 of 1125: moved");
  Check(RkgPfnCalcFsMoved(0u, 1u, 0u) == 0u && RkgPfnCalcFsMoved(0u, 2249u, 0u) == 1u,
        "no total line count: one line apart is not moved, no wrap");
}

// =====================================================================================================================
// DSP-SCAN-PFN-OBJ 周期帧通知的句柄编码
// =====================================================================================================================
static void
TestPfnObject (void)
{
  uint32_t Index = 0xDEADBEEFu;

  Section("DSP-SCAN-PFN-OBJ");

  Check(RkgPfnCalcHandleIndex(RkgPfnCalcHandle(0u), &Index) == 1u && Index == 0u, "slot 0 round-trips to 0");
  Check(RkgPfnCalcHandleIndex(RkgPfnCalcHandle(11u), &Index) == 1u && Index == 11u, "slot 11 round-trips to 11");
  Check(RkgPfnCalcHandleIndex(RkgPfnCalcHandle(12u), &Index) == 0u, "slot 12 is past the 12-entry table");
  Check(RkgPfnCalcHandleIndex(RkgPfnCalcHandle(3u) ^ 0x00010000u, &Index) == 0u, "a handle with one magic bit flipped");
  Check(RkgPfnCalcHandleIndex(0u, &Index) == 0u, "handle 0");
  Check(RkgPfnCalcHandleIndex(0xFFFFFFFFu, &Index) == 0u, "handle 0xFFFFFFFF");
}

int
main (void)
{
  TestSwitch();
  TestVrrCaps();
  TestVrrEngine();
  TestVrrFlip();
  TestPresentDuration();
  TestPdurSource();
  TestPfnLine();
  TestPfnObject();
  Section(NULL);

  printf("\n=== summary\n");
  for (int S = 0; S < gSecCount; S++) {
    printf("  %s\n", gSummary[S]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}
