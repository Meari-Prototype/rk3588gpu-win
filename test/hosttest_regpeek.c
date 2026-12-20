// hosttest_regpeek.c：只读寄存器读取驱动的纯函数主机自测。窗口检查（地址落在哪个窗口、对齐、字数、跨窗口末尾）、
// 读 HDMI 控制器前的七项判定、读 I2S 控制器前的判定、读 USB-DP PHY0 的 PMA 前的四项、HDMI 控制器里不读的偏移与
// CMU_STATUS 时钟各占一节，
// 另核对接口契约的布局与判定表的数据。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HLP-DIAG
//
// 与驱动共用 regpeek/regpeek_calc.h 与 regpeek/regpeek_ioctl.h（都不含内核头），在 x64 用户态编译运行。
// 判定表的输入有两类：一类逐项把某一项的位改错，核对只有那一项不满足；另一类是开发板实测值
// （旧表下 PMU1 +0x290 为 0xFFFF8001；GPU 驱动正常时为 0xFFFF8003，其余六项都按要求的取值 0 输入），
// 核对七项全部满足。窗口检查另有一节是开发板实测的四条请求：三条判窗口内，一条判窗口外。
// PMU1 的空闲状态寄存器（+0x120）没有开发板读数，按要求的取值 0 输入。
// 用法：hosttest_regpeek.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
// 退出码 = 失败条数。编译见 test/run-regpeek.ps1。
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

#include "regpeek_calc.h"
#include "regpeek_ioctl.h"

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

// 一次窗口检查：核对原因码与窗口下标。
static void
CheckRange (unsigned long long Address, unsigned int Count, unsigned int WantReason, unsigned int WantWindow)
{
  unsigned int window = REGPEEK_WINDOW_NONE;
  unsigned int reason = RegpeekCheckRequest(Address, Count, &window);

  Check(reason == WantReason && window == WantWindow,
        "0x%08X%08X count %u -> %s (window %s), want %s (window %s)",
        (unsigned int)(Address >> 32), (unsigned int)Address, Count,
        RegpeekReasonName(reason), RegpeekWindowName(window),
        RegpeekReasonName(WantReason), RegpeekWindowName(WantWindow));
}

// 七个原值按判定表的顺序求值，核对第一个不满足的下标。
static void
CheckGate (const unsigned int *Values, int WantFailed, const char *What)
{
  int failed = RegpeekFirstFailedCheck(Values);

  Check(failed == WantFailed, "%s -> first failed %d (want %d, %s)", What, failed, WantFailed,
        failed >= 0 ? RegpeekChecks[failed].Name : "none");
}

int
main (void)
{
  unsigned int board[REGPEEK_CHECK_COUNT];
  unsigned int values[REGPEEK_CHECK_COUNT];
  unsigned int index;

  // ---- 接口契约：脚本按这些大小与偏移解码 -------------------------------------------------------------
  Section("TST-HLP-DIAG contract");
  Check(sizeof(REGPEEK_READ_IN) == 16u, "sizeof(REGPEEK_READ_IN)=%u (want 16)", (unsigned int)sizeof(REGPEEK_READ_IN));
  Check(sizeof(REGPEEK_CHECK) == 20u, "sizeof(REGPEEK_CHECK)=%u (want 20)", (unsigned int)sizeof(REGPEEK_CHECK));
  Check(sizeof(REGPEEK_REPLY) == 436u, "sizeof(REGPEEK_REPLY)=%u (want 436)", (unsigned int)sizeof(REGPEEK_REPLY));
  Check(offsetof(REGPEEK_REPLY, Checks) == 40u, "offsetof(Checks)=%u (want 40)", (unsigned int)offsetof(REGPEEK_REPLY, Checks));
  Check(offsetof(REGPEEK_REPLY, Values) == 180u, "offsetof(Values)=%u (want 180)", (unsigned int)offsetof(REGPEEK_REPLY, Values));
  Check(offsetof(REGPEEK_CHECK, Value) == 8u, "offsetof(Check.Value)=%u (want 8)", (unsigned int)offsetof(REGPEEK_CHECK, Value));
  Check(REGPEEK_IOCTL_READ == ((0x22u << 16) | (0x900u << 2)), "IOCTL 0x%08X = FILE_DEVICE_UNKNOWN(0x22) << 16 | 0x900 << 2",
        REGPEEK_IOCTL_READ);
  Check(REGPEEK_MAX_WORDS == 64u, "max words %u (want 64)", REGPEEK_MAX_WORDS);
  Check(REGPEEK_CHECK_COUNT == 7u, "check count %u (want 7)", REGPEEK_CHECK_COUNT);
  Check(REGPEEK_REPLY_VERSION == 1u && REGPEEK_DRIVER_VERSION == 0x00010000u, "reply version %u, driver version 0x%08X",
        REGPEEK_REPLY_VERSION, REGPEEK_DRIVER_VERSION);

  // ---- 窗口表：基址、长度、种类与名字与文档一致，窗口互不重叠 ------------------------------------------
  Section("TST-HLP-DIAG windows table");
  Check(REGPEEK_WINDOW_COUNT == 7u, "window count %u (want 7)", REGPEEK_WINDOW_COUNT);
  Check(RegpeekWindows[0].Base == 0xFD7C0000ull && RegpeekWindows[0].Length == 0x1000u,
        "CRU base 0x%08X length 0x%X (want 0xFD7C0000 / 0x1000)",
        (unsigned int)RegpeekWindows[0].Base, RegpeekWindows[0].Length);
  Check(RegpeekWindows[1].Base == 0xFD8D8000ull && RegpeekWindows[1].Length == 0x400u,
        "PMU1 base 0x%08X length 0x%X (want 0xFD8D8000 / 0x400)",
        (unsigned int)RegpeekWindows[1].Base, RegpeekWindows[1].Length);
  Check(RegpeekWindows[2].Base == 0xFDE80000ull && RegpeekWindows[2].Length == 0x20000u,
        "HDMI0 base 0x%08X length 0x%X (want 0xFDE80000 / 0x20000)",
        (unsigned int)RegpeekWindows[2].Base, RegpeekWindows[2].Length);
  Check(RegpeekWindows[3].Base == 0xFDEA0000ull && RegpeekWindows[3].Length == 0x20000u,
        "HDMI1 base 0x%08X length 0x%X (want 0xFDEA0000 / 0x20000)",
        (unsigned int)RegpeekWindows[3].Base, RegpeekWindows[3].Length);
  Check(RegpeekWindows[4].Base == 0xFDDF0000ull && RegpeekWindows[4].Length == 0x1000u,
        "I2S5 base 0x%08X length 0x%X (want 0xFDDF0000 / 0x1000)",
        (unsigned int)RegpeekWindows[4].Base, RegpeekWindows[4].Length);
  Check(RegpeekWindows[5].Base == 0xFDDF4000ull && RegpeekWindows[5].Length == 0x1000u,
        "I2S6 base 0x%08X length 0x%X (want 0xFDDF4000 / 0x1000)",
        (unsigned int)RegpeekWindows[5].Base, RegpeekWindows[5].Length);
  Check(RegpeekWindows[6].Base == 0xFED88000ull && RegpeekWindows[6].Length == 0x20E0u,
        "UDPHY0-PMA base 0x%08X length 0x%X (want 0xFED88000 / 0x20E0)",
        (unsigned int)RegpeekWindows[6].Base, RegpeekWindows[6].Length);
  Check(strcmp(RegpeekWindowName(0), "CRU") == 0 && strcmp(RegpeekWindowName(1), "PMU1") == 0 &&
        strcmp(RegpeekWindowName(2), "HDMI0") == 0 && strcmp(RegpeekWindowName(3), "HDMI1") == 0 &&
        strcmp(RegpeekWindowName(4), "I2S5") == 0 && strcmp(RegpeekWindowName(5), "I2S6") == 0 &&
        strcmp(RegpeekWindowName(6), "UDPHY0-PMA") == 0 &&
        strcmp(RegpeekWindowName(REGPEEK_WINDOW_NONE), "none") == 0,
        "window names CRU PMU1 HDMI0 HDMI1 I2S5 I2S6 UDPHY0-PMA, out of range none");
  Check(RegpeekWindowIsHdmi(0) == 0 && RegpeekWindowIsHdmi(1) == 0 &&
        RegpeekWindowIsHdmi(2) == 1 && RegpeekWindowIsHdmi(3) == 1 &&
        RegpeekWindowIsHdmi(4) == 0 && RegpeekWindowIsHdmi(5) == 0 && RegpeekWindowIsHdmi(6) == 0 &&
        RegpeekWindowIsHdmi(REGPEEK_WINDOW_NONE) == 0,
        "only HDMI0 and HDMI1 need the full decision table");
  Check(RegpeekWindowIsI2s(0) == 0 && RegpeekWindowIsI2s(1) == 0 &&
        RegpeekWindowIsI2s(2) == 0 && RegpeekWindowIsI2s(3) == 0 &&
        RegpeekWindowIsI2s(4) == 1 && RegpeekWindowIsI2s(5) == 1 && RegpeekWindowIsI2s(6) == 0 &&
        RegpeekWindowIsI2s(REGPEEK_WINDOW_NONE) == 0,
        "I2S5 and I2S6 need the I2S checks, CRU and PMU1 are read directly");
  Check(RegpeekWindowIsUdphy(0) == 0 && RegpeekWindowIsUdphy(1) == 0 && RegpeekWindowIsUdphy(2) == 0 &&
        RegpeekWindowIsUdphy(3) == 0 && RegpeekWindowIsUdphy(4) == 0 && RegpeekWindowIsUdphy(5) == 0 &&
        RegpeekWindowIsUdphy(6) == 1 && RegpeekWindowIsUdphy(REGPEEK_WINDOW_NONE) == 0,
        "only UDPHY0-PMA needs the USB-DP PHY checks");
  for (index = 0u; index < REGPEEK_WINDOW_COUNT; index++) {
    unsigned int other;
    unsigned int overlap = 0u;

    for (other = index + 1u; other < REGPEEK_WINDOW_COUNT; other++) {
      unsigned long long firstEnd = RegpeekWindows[index].Base + RegpeekWindows[index].Length;
      unsigned long long secondEnd = RegpeekWindows[other].Base + RegpeekWindows[other].Length;

      if (RegpeekWindows[index].Base < secondEnd && RegpeekWindows[other].Base < firstEnd) {
        overlap = 1u;
      }
    }
    Check(overlap == 0u, "%s does not overlap the later windows", RegpeekWindows[index].Name);
  }

  // ---- 窗口检查：每个窗口的首尾、对齐、字数与跨窗口末尾 ------------------------------------------------
  Section("TST-HLP-DIAG window check");
  CheckRange(0xFD7C0000ull, 1u, REGPEEK_REFUSE_NONE, 0u);
  CheckRange(0xFD7C0530ull, 7u, REGPEEK_REFUSE_NONE, 0u);
  CheckRange(0xFD7C0FFCu, 1u, REGPEEK_REFUSE_NONE, 0u);
  CheckRange(0xFD8D8000ull, 1u, REGPEEK_REFUSE_NONE, 1u);
  CheckRange(0xFD8D8290ull, 1u, REGPEEK_REFUSE_NONE, 1u);
  CheckRange(0xFD8D83FCu, 1u, REGPEEK_REFUSE_NONE, 1u);
  CheckRange(0xFD8D8000ull, 64u, REGPEEK_REFUSE_NONE, 1u);
  CheckRange(0xFDE80000ull, 1u, REGPEEK_REFUSE_NONE, 2u);
  CheckRange(0xFDE9FFFCull, 1u, REGPEEK_REFUSE_NONE, 2u);
  CheckRange(0xFDE800B0ull, 1u, REGPEEK_REFUSE_NONE, 2u);
  CheckRange(0xFDEA0000ull, 1u, REGPEEK_REFUSE_NONE, 3u);
  CheckRange(0xFDEBFFFCull, 1u, REGPEEK_REFUSE_NONE, 3u);
  // 两页 I2S：首字、中部、末字、整段正好到末尾、跨出末尾，以及越过末尾一个字节。
  CheckRange(0xFDDF0000ull, 1u, REGPEEK_REFUSE_NONE, 4u);     // I2S5 首字
  CheckRange(0xFDDF0800ull, 1u, REGPEEK_REFUSE_NONE, 4u);     // I2S5 中部
  CheckRange(0xFDDF0FFCull, 1u, REGPEEK_REFUSE_NONE, 4u);     // I2S5 末字
  CheckRange(0xFDDF0F00ull, 64u, REGPEEK_REFUSE_NONE, 4u);    // 整段正好到 I2S5 末尾
  CheckRange(0xFDDF0FFCull, 2u, REGPEEK_REFUSE_CROSS, REGPEEK_WINDOW_NONE);
  CheckRange(0xFDDF1000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);   // 越过 I2S5 末尾一个字节
  CheckRange(0xFDDF4000ull, 1u, REGPEEK_REFUSE_NONE, 5u);     // I2S6 首字
  CheckRange(0xFDDF4800ull, 1u, REGPEEK_REFUSE_NONE, 5u);     // I2S6 中部
  CheckRange(0xFDDF4FFCull, 1u, REGPEEK_REFUSE_NONE, 5u);     // I2S6 末字
  CheckRange(0xFDDF4F00ull, 64u, REGPEEK_REFUSE_NONE, 5u);    // 整段正好到 I2S6 末尾
  CheckRange(0xFDDF4FFCull, 2u, REGPEEK_REFUSE_CROSS, REGPEEK_WINDOW_NONE);
  CheckRange(0xFDDF5000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);   // 越过 I2S6 末尾一个字节
  // USB-DP PHY0 的 PMA：首字、初始化序列的第一个与最后一个偏移、最后一个寄存器、跨出末尾、越过末尾，
  // 以及 PMA 之前的 PHY 本体（PCS 等）不在窗口内。
  CheckRange(0xFED88000ull, 1u, REGPEEK_REFUSE_NONE, 6u);     // PMA +0x0000
  CheckRange(0xFED88104ull, 1u, REGPEEK_REFUSE_NONE, 6u);     // PMA +0x0104，初始化序列的第一项
  CheckRange(0xFED8A0D4ull, 1u, REGPEEK_REFUSE_NONE, 6u);     // PMA +0x20D4，初始化序列里最大的偏移
  CheckRange(0xFED8A0DCull, 1u, REGPEEK_REFUSE_NONE, 6u);     // PMA +0x20DC，最后一个寄存器
  CheckRange(0xFED88000ull, 64u, REGPEEK_REFUSE_NONE, 6u);
  CheckRange(0xFED8A0DCull, 2u, REGPEEK_REFUSE_CROSS, REGPEEK_WINDOW_NONE);
  CheckRange(0xFED8A0E0ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);   // 越过 PMA 末尾
  CheckRange(0xFED80000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);   // PHY0 基址，不在窗口内
  CheckRange(0xFED87FFCull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);   // PMA 前一个字
  CheckRange(0xFED98000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);   // PHY1 的 PMA，不读
  CheckRange(0xFDE80000ull, 64u, REGPEEK_REFUSE_NONE, 2u);
  CheckRange(0xFDE80000ull, 65u, REGPEEK_REFUSE_COUNT, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD7C0000ull, 0u, REGPEEK_REFUSE_COUNT, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD7C0002ull, 4u, REGPEEK_REFUSE_UNALIGNED, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD7C0FFEu, 1u, REGPEEK_REFUSE_UNALIGNED, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD7C0FFCull, 2u, REGPEEK_REFUSE_CROSS, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD8D83FCull, 2u, REGPEEK_REFUSE_CROSS, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD8D83F8ull, 64u, REGPEEK_REFUSE_CROSS, REGPEEK_WINDOW_NONE);
  CheckRange(0xFDE9FFFCull, 2u, REGPEEK_REFUSE_CROSS, REGPEEK_WINDOW_NONE);
  CheckRange(0xFDE9FF00ull, 64u, REGPEEK_REFUSE_NONE, 2u);   // 整段正好到 HDMI0 末尾
  CheckRange(0xFDE9FF04ull, 64u, REGPEEK_REFUSE_CROSS, REGPEEK_WINDOW_NONE);
  CheckRange(0xFDEBFFFCull, 2u, REGPEEK_REFUSE_CROSS, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD7D0000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD7C1000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD8D8400ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);
  CheckRange(0xFDE70000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);
  CheckRange(0xFDEC0000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);
  CheckRange(0x00000000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);
  CheckRange(0x100000000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);
  // 字数先于对齐检查、对齐先于窗口检查：三个条件同时不满足时按这个顺序报。
  CheckRange(0xFD7D0002ull, 0u, REGPEEK_REFUSE_COUNT, REGPEEK_WINDOW_NONE);
  CheckRange(0xFD7D0002ull, 1u, REGPEEK_REFUSE_UNALIGNED, REGPEEK_WINDOW_NONE);

  // ---- 窗口检查：开发板实测的四条请求 ----------------------------------------------------------------
  // 开发板实测（GPU 驱动正常、当前 ACPI 表）：regpeek.ps1 发出的这四条请求，前三条在窗口内
  // （CRU、PMU1、HDMI0），第四条在 CRU 末尾之外。板上曾把四条全部回成 outside-window，
  // 原因是驱动先清零出参再读入参（METHOD_BUFFERED 两段共用同一块系统缓冲），与窗口表无关；
  // 窗口判定对这四条的真实输入应给出下面的结论。同一时刻 gpudiag rphys 读出同一段：
  // CRU 七个字 0x000000A0 0x03355460 0x00000003 0x00000000 0x0000002C 0x03355460 0x00000017，
  // PMU1 一个字 0xFFFF8003。
  Section("TST-HLP-DIAG board real requests");
  CheckRange(0xFD7C0530ull, 7u, REGPEEK_REFUSE_NONE, 0u);      // CRU +0x530 起 7 个字，判窗口内
  CheckRange(0xFD8D8290ull, 1u, REGPEEK_REFUSE_NONE, 1u);      // PMU1 +0x290，判窗口内
  CheckRange(0xFDE800B0ull, 1u, REGPEEK_REFUSE_NONE, 2u);      // HDMI0 +0x00B0，判窗口内，读前按判定表核对
  CheckRange(0xFD7D0000ull, 1u, REGPEEK_REFUSE_OUTSIDE, REGPEEK_WINDOW_NONE);   // CRU 末尾外，判窗口外

  // ---- 判定表的数据：地址、掩码、要求值与原因逐项与文档一致 --------------------------------------------
  Section("TST-HLP-DIAG decision table");
  Check(REGPEEK_CHECK_COUNT == 7u, "seven items");
  Check(RegpeekChecks[0].Address == 0xFD8D8290u && RegpeekChecks[0].Mask == (1u << 18) &&
        RegpeekChecks[0].Want == (1u << 18) && RegpeekChecks[0].Reason == REGPEEK_REFUSE_PD_VO1 &&
        strcmp(RegpeekChecks[0].Name, "PMU1_STATUS") == 0,
        "item 0 PMU1_STATUS 0x%08X mask 0x%08X want 0x%08X (%s)", RegpeekChecks[0].Address,
        RegpeekChecks[0].Mask, RegpeekChecks[0].Want, RegpeekChecks[0].Name);
  Check(RegpeekChecks[1].Address == 0xFD8D8120u && RegpeekChecks[1].Mask == (1u << 16) &&
        RegpeekChecks[1].Want == 0u && RegpeekChecks[1].Reason == REGPEEK_REFUSE_VO1_NOT_IDLE &&
        strcmp(RegpeekChecks[1].Name, "PMU1_IDLE") == 0,
        "item 1 PMU1_IDLE 0x%08X mask 0x%08X want 0x%08X (%s)", RegpeekChecks[1].Address,
        RegpeekChecks[1].Mask, RegpeekChecks[1].Want, RegpeekChecks[1].Name);
  Check(RegpeekChecks[2].Address == 0xFD7C08ECu && RegpeekChecks[2].Mask == 0x00000214u &&
        RegpeekChecks[2].Want == 0u && RegpeekChecks[2].Reason == REGPEEK_REFUSE_VO1_CLK_GATED &&
        strcmp(RegpeekChecks[2].Name, "CLKGATE_CON59") == 0,
        "item 2 CLKGATE_CON59 0x%08X mask 0x%08X want 0x%08X (%s)", RegpeekChecks[2].Address,
        RegpeekChecks[2].Mask, RegpeekChecks[2].Want, RegpeekChecks[2].Name);
  Check(RegpeekChecks[3].Address == 0xFD7C08F0u && RegpeekChecks[3].Mask == (1u << 11) &&
        RegpeekChecks[3].Want == 0u && RegpeekChecks[3].Reason == REGPEEK_REFUSE_HDMITX0_CLK_GATED &&
        strcmp(RegpeekChecks[3].Name, "CLKGATE_CON60") == 0,
        "item 3 CLKGATE_CON60 0x%08X mask 0x%08X want 0x%08X (%s)", RegpeekChecks[3].Address,
        RegpeekChecks[3].Mask, RegpeekChecks[3].Want, RegpeekChecks[3].Name);
  Check(RegpeekChecks[4].Address == 0xFD7C08F4u && RegpeekChecks[4].Mask == (1u << 2) &&
        RegpeekChecks[4].Want == 0u && RegpeekChecks[4].Reason == REGPEEK_REFUSE_HDMITX1_CLK_GATED &&
        strcmp(RegpeekChecks[4].Name, "CLKGATE_CON61") == 0,
        "item 4 CLKGATE_CON61 0x%08X mask 0x%08X want 0x%08X (%s)", RegpeekChecks[4].Address,
        RegpeekChecks[4].Mask, RegpeekChecks[4].Want, RegpeekChecks[4].Name);
  Check(RegpeekChecks[5].Address == 0xFD7C0AF0u && RegpeekChecks[5].Mask == (1u << 11) &&
        RegpeekChecks[5].Want == 0u && RegpeekChecks[5].Reason == REGPEEK_REFUSE_HDMITX0_IN_RESET &&
        strcmp(RegpeekChecks[5].Name, "SOFTRST_CON60") == 0,
        "item 5 SOFTRST_CON60 0x%08X mask 0x%08X want 0x%08X (%s)", RegpeekChecks[5].Address,
        RegpeekChecks[5].Mask, RegpeekChecks[5].Want, RegpeekChecks[5].Name);
  Check(RegpeekChecks[6].Address == 0xFD7C0AF4u && RegpeekChecks[6].Mask == (1u << 2) &&
        RegpeekChecks[6].Want == 0u && RegpeekChecks[6].Reason == REGPEEK_REFUSE_HDMITX1_IN_RESET &&
        strcmp(RegpeekChecks[6].Name, "SOFTRST_CON61") == 0,
        "item 6 SOFTRST_CON61 0x%08X mask 0x%08X want 0x%08X (%s)", RegpeekChecks[6].Address,
        RegpeekChecks[6].Mask, RegpeekChecks[6].Want, RegpeekChecks[6].Name);
  for (index = 0u; index < REGPEEK_REFUSE_KIND_COUNT; index++) {
    const char *name = RegpeekReasonName(index);

    Check(name != NULL && strcmp(name, "unknown-reason") != 0, "reason %u has a name (%s)", index, name);
  }
  Check(strcmp(RegpeekReasonName(REGPEEK_REFUSE_VO1_NOT_IDLE), "vo1-idle") == 0 &&
        strcmp(RegpeekReasonName(REGPEEK_REFUSE_OUTSIDE), "outside-window") == 0 &&
        strcmp(RegpeekReasonName(REGPEEK_REFUSE_CROSS), "crosses-window") == 0,
        "the names the script prints for idle, outside and cross");

  // ---- 判定：开发板旧表下的实测值全部满足 --------------------------------------------------------------
  Section("TST-HLP-DIAG decision board values");
  // 开发板实测（旧表）：PMU1 +0x290 为 0xFFFF8001；CLKGATE_CON59～63 与 SOFTRST_CON60～63 都是 0。
  // PMU1 +0x120 没有开发板读数，按要求的取值 0 输入。
  board[0] = 0xFFFF8001u;   // PMU1_STATUS：bit18 PD_VO1 已上电
  board[1] = 0x00000000u;   // PMU1_IDLE：bit16 为 0
  board[2] = 0x00000000u;   // CLKGATE_CON59
  board[3] = 0x00000000u;   // CLKGATE_CON60
  board[4] = 0x00000000u;   // CLKGATE_CON61
  board[5] = 0x00000000u;   // SOFTRST_CON60
  board[6] = 0x00000000u;   // SOFTRST_CON61
  Check((board[0] & (1u << 18)) == (1u << 18), "board PMU1_STATUS bit18 is 1 (0x%08X)", board[0]);
  CheckGate(board, -1, "board values");
  CheckGate(board, -1, "board values again (no state kept)");

  // 开发板实测（GPU 驱动正常、当前 ACPI 表）：PMU1 +0x290 为 0xFFFF8003（gpudiag rphys 读出，
  // bit18 同样为 1）。其余六项没有这一时刻的读数，按要求的取值 0 输入。
  board[0] = 0xFFFF8003u;
  Check((board[0] & (1u << 18)) == (1u << 18), "board PMU1_STATUS bit18 is 1 (0x%08X)", board[0]);
  CheckGate(board, -1, "board values with the GPU driver running");

  // ---- 判定：七项逐个单独不满足 ------------------------------------------------------------------------
  Section("TST-HLP-DIAG decision single failures");
  for (index = 0u; index < REGPEEK_CHECK_COUNT; index++) {
    memcpy(values, board, sizeof(values));
    values[index] ^= RegpeekChecks[index].Mask;
    CheckGate(values, (int)index, RegpeekChecks[index].Name);
  }

  // 同一个字的其他位不参与判定：PMU1_STATUS 全是 1 仍算上电；两个门控字只改别的位仍算开。
  memcpy(values, board, sizeof(values));
  values[0] = 0xFFFFFFFFu;
  values[2] = 0xFFFFFDEBu;   // bit2、bit4、bit9 为 0，其余为 1
  values[3] = 0xFFFFF7FFu;   // bit11 为 0
  values[4] = 0xFFFFFFFBu;   // bit2 为 0
  values[5] = 0xFFFFF7FFu;   // bit11 为 0
  values[6] = 0xFFFFFFFBu;   // bit2 为 0
  CheckGate(values, -1, "other bits of the same words do not matter");

  // 多项不满足时只报第一个：两项门控都关，先报 pclk_vo1_root。
  memcpy(values, board, sizeof(values));
  values[2] |= (1u << 4);
  values[3] |= (1u << 11);
  CheckGate(values, 2, "two gates closed, first is reported");

  // VO1 行的三个门逐位单独关：bit2 hclk_vo1_root、bit4 pclk_vo1_root、bit9 hclk_vo1，每一位都报第 3 项。
  memcpy(values, board, sizeof(values));
  values[2] = 1u << 2;
  CheckGate(values, 2, "hclk_vo1_root gated (CLKGATE_CON59 bit2)");
  memcpy(values, board, sizeof(values));
  values[2] = 1u << 4;
  CheckGate(values, 2, "pclk_vo1_root gated (CLKGATE_CON59 bit4)");
  memcpy(values, board, sizeof(values));
  values[2] = 1u << 9;
  CheckGate(values, 2, "hclk_vo1 gated (CLKGATE_CON59 bit9)");

  // 开发板实测（Armbian 下，Linux 驱动在运行）：CRU 0x8EC = 0x0000D048，bit12 pclk_vo1grf 关，
  // VO1 行三位都是 0，判第 3 项满足。
  memcpy(values, board, sizeof(values));
  values[2] = 0x0000D048u;
  CheckGate(values, -1, "board CLKGATE_CON59 0x0000D048 under Armbian (pclk_vo1grf gated only)");

  // 开发板的另两种取值：PD_VO1 断电（bit18 清 0，其余保持实测值）、VO1 空闲位为 1。
  memcpy(values, board, sizeof(values));
  values[0] = 0xFFFB8001u;
  CheckGate(values, 0, "PD_VO1 off with the rest of the board word");
  memcpy(values, board, sizeof(values));
  values[1] = 1u << 16;
  CheckGate(values, 1, "VO1 idle");

  // ---- I2S 窗口：判定表前三项与本控制器的两项 ----------------------------------------------------------------
  Section("TST-HLP-DIAG i2s checks");
  Check(REGPEEK_CHECK_VO1_COMMON_COUNT == 3u && REGPEEK_I2S_OWN_CHECK_COUNT == 2u,
        "I2S windows check the first %u table items and %u own items", REGPEEK_CHECK_VO1_COMMON_COUNT,
        REGPEEK_I2S_OWN_CHECK_COUNT);
  {
    const REGPEEK_CHECK_DEF *i2s5 = RegpeekI2sOwnChecks(4u);
    const REGPEEK_CHECK_DEF *i2s6 = RegpeekI2sOwnChecks(5u);

    Check(i2s5 != NULL && i2s5[0].Address == 0xFD7C08F8u && i2s5[0].Mask == (1u << 12) && i2s5[0].Want == 0u &&
          i2s5[0].Reason == REGPEEK_REFUSE_I2S_HCLK_GATED && strcmp(i2s5[0].Name, "CLKGATE_CON62") == 0,
          "I2S5 HCLK gate: CLKGATE_CON62 0xFD7C08F8 bit12 want 0");
    Check(i2s5 != NULL && i2s5[1].Address == 0xFD7C0AF8u && i2s5[1].Mask == (1u << 12) && i2s5[1].Want == 0u &&
          i2s5[1].Reason == REGPEEK_REFUSE_I2S_IN_RESET && strcmp(i2s5[1].Name, "SOFTRST_CON62") == 0,
          "I2S5 HCLK reset: SOFTRST_CON62 0xFD7C0AF8 bit12 want 0");
    Check(i2s6 != NULL && i2s6[0].Address == 0xFD7C08FCu && i2s6[0].Mask == (1u << 3) && i2s6[0].Want == 0u &&
          i2s6[0].Reason == REGPEEK_REFUSE_I2S_HCLK_GATED && strcmp(i2s6[0].Name, "CLKGATE_CON63") == 0,
          "I2S6 HCLK gate: CLKGATE_CON63 0xFD7C08FC bit3 want 0");
    Check(i2s6 != NULL && i2s6[1].Address == 0xFD7C0AFCu && i2s6[1].Mask == (1u << 3) && i2s6[1].Want == 0u &&
          i2s6[1].Reason == REGPEEK_REFUSE_I2S_IN_RESET && strcmp(i2s6[1].Name, "SOFTRST_CON63") == 0,
          "I2S6 HCLK reset: SOFTRST_CON63 0xFD7C0AFC bit3 want 0");
    Check(RegpeekI2sOwnChecks(0u) == NULL && RegpeekI2sOwnChecks(2u) == NULL &&
          RegpeekI2sOwnChecks(REGPEEK_WINDOW_NONE) == NULL, "no own I2S items for CRU, HDMI0 and none");

    // 开发板实测（新表、GPU 驱动停用）：CLKGATE_CON59～63 与 SOFTRST_CON60～63 全为 0，PMU1 +0x290 为 0xFFFF8001。
    // 前三项与本控制器两项都满足。
    board[0] = 0xFFFF8001u;
    board[1] = 0x00000000u;
    board[2] = 0x00000000u;
    Check(RegpeekFirstFailedOf(board, REGPEEK_CHECK_VO1_COMMON_COUNT) == -1, "board values: the first three items pass");
    Check(i2s5 != NULL && RegpeekCheckSatisfied(&i2s5[0], 0u) && RegpeekCheckSatisfied(&i2s5[1], 0u) &&
          i2s6 != NULL && RegpeekCheckSatisfied(&i2s6[0], 0u) && RegpeekCheckSatisfied(&i2s6[1], 0u),
          "board values: CLKGATE_CON62/63 and SOFTRST_CON62/63 are 0, all own items pass");

    // 只核对前三项：后四项（两个 HDMI 控制器的门与复位）不参与，即使全关也不影响 I2S 窗口。
    memcpy(values, board, sizeof(values));
    values[3] = 0xFFFFFFFFu;
    values[4] = 0xFFFFFFFFu;
    values[5] = 0xFFFFFFFFu;
    values[6] = 0xFFFFFFFFu;
    Check(RegpeekFirstFailedOf(values, REGPEEK_CHECK_VO1_COMMON_COUNT) == -1,
          "HDMI gates and resets closed do not affect the I2S windows");
    Check(RegpeekFirstFailedOf(values, REGPEEK_CHECK_COUNT) == 3, "the same values fail item 3 for the HDMI windows");
    memcpy(values, board, sizeof(values));
    values[0] = 0xFFFB8001u;
    Check(RegpeekFirstFailedOf(values, REGPEEK_CHECK_VO1_COMMON_COUNT) == 0, "PD_VO1 off fails item 0 for I2S");
    memcpy(values, board, sizeof(values));
    values[1] = 1u << 16;
    Check(RegpeekFirstFailedOf(values, REGPEEK_CHECK_VO1_COMMON_COUNT) == 1, "VO1 idle fails item 1 for I2S");
    memcpy(values, board, sizeof(values));
    values[2] = 1u << 9;
    Check(RegpeekFirstFailedOf(values, REGPEEK_CHECK_VO1_COMMON_COUNT) == 2, "hclk_vo1 gated fails item 2 for I2S");

    // 本控制器两项逐位：要求的位为 1 时不满足；同一个字的其他位不参与。
    Check(i2s5 != NULL && !RegpeekCheckSatisfied(&i2s5[0], 1u << 12) && RegpeekCheckSatisfied(&i2s5[0], ~(1u << 12)),
          "I2S5 HCLK gate: bit12 set fails, every other bit set passes");
    Check(i2s5 != NULL && !RegpeekCheckSatisfied(&i2s5[1], 1u << 12) && RegpeekCheckSatisfied(&i2s5[1], ~(1u << 12)),
          "I2S5 HCLK reset: bit12 set fails, every other bit set passes");
    Check(i2s6 != NULL && !RegpeekCheckSatisfied(&i2s6[0], 1u << 3) && RegpeekCheckSatisfied(&i2s6[0], ~(1u << 3)),
          "I2S6 HCLK gate: bit3 set fails, every other bit set passes");
    Check(i2s6 != NULL && !RegpeekCheckSatisfied(&i2s6[1], 1u << 3) && RegpeekCheckSatisfied(&i2s6[1], ~(1u << 3)),
          "I2S6 HCLK reset: bit3 set fails, every other bit set passes");
    // I2S5 的门（CLKGATE_CON62 bit12）关着不影响 I2S6：I2S6 的 HCLK 门在 CLKGATE_CON63。
    Check(i2s5 != NULL && i2s6 != NULL && i2s5[0].Address != i2s6[0].Address,
          "I2S5 and I2S6 HCLK gates are in different registers");
  }
  Check(strcmp(RegpeekReasonName(REGPEEK_REFUSE_I2S_HCLK_GATED), "i2s-hclk-gated") == 0 &&
        strcmp(RegpeekReasonName(REGPEEK_REFUSE_I2S_IN_RESET), "i2s-hclk-in-reset") == 0,
        "reason names i2s-hclk-gated and i2s-hclk-in-reset");

  // ---- USB-DP PHY0 的 PMA 窗口：四项 --------------------------------------------------------------------------
  Section("TST-HLP-DIAG udphy checks");
  Check(REGPEEK_UDPHY_CHECK_COUNT == 4u, "four items");
  Check(RegpeekUdphyChecks[0].Address == 0xFD7C0808u && RegpeekUdphyChecks[0].Mask == (1u << 8) &&
        RegpeekUdphyChecks[0].Want == 0u && RegpeekUdphyChecks[0].Reason == REGPEEK_REFUSE_UDPHY_CLK_GATED &&
        strcmp(RegpeekUdphyChecks[0].Name, "CLKGATE_CON02") == 0,
        "clk_usbdp_phy0_immortal: CLKGATE_CON02 0xFD7C0808 bit8 want 0");
  Check(RegpeekUdphyChecks[1].Address == 0xFD7C0920u && RegpeekUdphyChecks[1].Mask == (1u << 2) &&
        RegpeekUdphyChecks[1].Want == 0u && RegpeekUdphyChecks[1].Reason == REGPEEK_REFUSE_UDPHY_CLK_GATED &&
        strcmp(RegpeekUdphyChecks[1].Name, "CLKGATE_CON72") == 0,
        "pclk_usbdpphy0: CLKGATE_CON72 0xFD7C0920 bit2 want 0");
  Check(RegpeekUdphyChecks[2].Address == 0xFD7C0A08u && RegpeekUdphyChecks[2].Mask == (1u << 11) &&
        RegpeekUdphyChecks[2].Want == 0u && RegpeekUdphyChecks[2].Reason == REGPEEK_REFUSE_UDPHY_IN_RESET &&
        strcmp(RegpeekUdphyChecks[2].Name, "SOFTRST_CON02") == 0,
        "PCS APB reset: SOFTRST_CON02 0xFD7C0A08 bit11 want 0");
  Check(RegpeekUdphyChecks[3].Address == 0xFD7C0B20u && RegpeekUdphyChecks[3].Mask == (1u << 2) &&
        RegpeekUdphyChecks[3].Want == 0u && RegpeekUdphyChecks[3].Reason == REGPEEK_REFUSE_UDPHY_IN_RESET &&
        strcmp(RegpeekUdphyChecks[3].Name, "SOFTRST_CON72") == 0,
        "PMA APB reset: SOFTRST_CON72 0xFD7C0B20 bit2 want 0");
  // 四个地址都在 CRU 窗口里：判定只读 CRU。
  for (index = 0u; index < REGPEEK_UDPHY_CHECK_COUNT; index++) {
    unsigned int window = REGPEEK_WINDOW_NONE;

    Check(RegpeekCheckRequest(RegpeekUdphyChecks[index].Address, 1u, &window) == REGPEEK_REFUSE_NONE && window == 0u,
          "%s is in the CRU window", RegpeekUdphyChecks[index].Name);
  }
  {
    unsigned int udphy[REGPEEK_UDPHY_CHECK_COUNT] = { 0u, 0u, 0u, 0u };
    unsigned int bits[REGPEEK_UDPHY_CHECK_COUNT] = { 1u << 8, 1u << 2, 1u << 11, 1u << 2 };

    Check(RegpeekUdphyFirstFailed(udphy) == -1, "gates open and resets released: all four pass");
    for (index = 0u; index < REGPEEK_UDPHY_CHECK_COUNT; index++) {
      unsigned int other;

      for (other = 0u; other < REGPEEK_UDPHY_CHECK_COUNT; other++) {
        udphy[other] = 0u;
      }
      udphy[index] = bits[index];
      Check(RegpeekUdphyFirstFailed(udphy) == (int)index, "%s bit set: first failed %d (want %u)",
            RegpeekUdphyChecks[index].Name, RegpeekUdphyFirstFailed(udphy), index);
      udphy[index] = ~bits[index];
      Check(RegpeekUdphyFirstFailed(udphy) == -1, "%s: every other bit set passes", RegpeekUdphyChecks[index].Name);
    }
    // 两个门都关时只报第一个；门开、复位中时报第一个复位。
    udphy[0] = 1u << 8;
    udphy[1] = 1u << 2;
    udphy[2] = 0u;
    udphy[3] = 1u << 2;
    Check(RegpeekUdphyFirstFailed(udphy) == 0, "both gates closed: CLKGATE_CON02 first");
    udphy[0] = 0u;
    udphy[1] = 0u;
    Check(RegpeekUdphyFirstFailed(udphy) == 3, "gates open, PMA APB in reset: SOFTRST_CON72");
  }
  Check(strcmp(RegpeekReasonName(REGPEEK_REFUSE_UDPHY_CLK_GATED), "udphy-clk-gated") == 0 &&
        strcmp(RegpeekReasonName(REGPEEK_REFUSE_UDPHY_IN_RESET), "udphy-apb-in-reset") == 0,
        "reason names udphy-clk-gated and udphy-apb-in-reset");

  // ---- HDMI 控制器窗口里不读的偏移 -----------------------------------------------------------------------
  // 偏移相对窗口基址。名单七项：0x040、0x0EC、0x0FC、0x148、0x804、0x82C、0x960；覆盖任一项就拒绝。
  Section("TST-HLP-DIAG hdmi offsets never read");
  Check(REGPEEK_HDMI_NO_READ_COUNT == 7u && RegpeekHdmiNoReadOffsets[0] == 0x040u &&
        RegpeekHdmiNoReadOffsets[1] == 0x0ECu && RegpeekHdmiNoReadOffsets[2] == 0x0FCu &&
        RegpeekHdmiNoReadOffsets[3] == 0x148u && RegpeekHdmiNoReadOffsets[4] == 0x804u &&
        RegpeekHdmiNoReadOffsets[5] == 0x82Cu && RegpeekHdmiNoReadOffsets[6] == 0x960u,
        "the list is 0x040 0x0EC 0x0FC 0x148 0x804 0x82C 0x960, sorted");
  {
    static const struct {
      unsigned int Offset;
      unsigned int Count;
      unsigned int Want;
      const char  *What;
    } cases[] = {
      { 0x000u, 16u, REGPEEK_OFFSET_NONE, "0x000 x16 ends at 0x03C" },
      { 0x000u, 17u, 0x040u, "0x000 x17 reaches GLOBAL_SWRESET_REQUEST" },
      { 0x000u, 64u, 0x040u, "0x000 x64 reports the lowest offset" },
      { 0x040u, 1u, 0x040u, "GLOBAL_SWRESET_REQUEST itself" },
      { 0x044u, 1u, REGPEEK_OFFSET_NONE, "GLOBAL_SWDISABLE right after it" },
      { 0x03Cu, 1u, REGPEEK_OFFSET_NONE, "the word before it" },
      { 0x0B0u, 1u, REGPEEK_OFFSET_NONE, "CMU_STATUS (the board request 0xFDE800B0)" },
      { 0x0E0u, 8u, 0x0ECu, "0x0E0 x8 reaches I2CM_CONTROL0 first" },
      { 0x0F0u, 4u, 0x0FCu, "0x0F0 x4 reaches I2CM_INTERFACE_WRDATA_0_3" },
      { 0x100u, 64u, 0x148u, "0x100 x64 reaches SCDC_CONTROL0" },
      { 0x800u, 2u, 0x804u, "0x800 x2 reaches VIDEO_INTERFACE_CONFIG1" },
      { 0x820u, 3u, REGPEEK_OFFSET_NONE, "0x820 x3 stops at 0x828" },
      { 0x820u, 4u, 0x82Cu, "0x820 x4 reaches AUDIO_INTERFACE_CONTROL0" },
      { 0x960u, 1u, 0x960u, "SCRAMB_CONFIG0" },
      { 0x964u, 1u, REGPEEK_OFFSET_NONE, "the word after SCRAMB_CONFIG0" },
      { 0xC20u, 3u, REGPEEK_OFFSET_NONE, "PKT_AUDI_CONTENTS0..2 are readable (read on the board)" },
      { 0xE60u, 2u, REGPEEK_OFFSET_NONE, "AUDPKT_CHSTATUS_OVR0..1 are readable (read on the board)" },
      { 0x3020u, 3u, REGPEEK_OFFSET_NONE, "MAINUNIT_1 interrupt registers" },
      { 0x1FF00u, 64u, REGPEEK_OFFSET_NONE, "the last 64 words of the window" },
    };

    for (index = 0u; index < (unsigned int)(sizeof(cases) / sizeof(cases[0])); index++) {
      unsigned int got = RegpeekHdmiNoReadOffset(cases[index].Offset, cases[index].Count);

      Check(got == cases[index].Want, "+0x%X x%u -> 0x%X (want 0x%X): %s", cases[index].Offset, cases[index].Count,
            got, cases[index].Want, cases[index].What);
    }
  }

  // ---- HDMI 控制器窗口：越过 CMU_STATUS 时核对时钟 ----------------------------------------------------------
  Section("TST-HLP-DIAG hdmi clocks");
  Check(REGPEEK_HDMI_CMU_STATUS_OFFSET == 0x0B0u && REGPEEK_HDMI_CMU_OFF_MASK == 0x000000AAu,
        "CMU_STATUS at +0x0B0, off bits mask 0x%02X (bit1 bit3 bit5 bit7)", REGPEEK_HDMI_CMU_OFF_MASK);
  Check(RegpeekHdmiNeedsCmu(0x0B0u, 1u) == 0, "CMU_STATUS alone needs no clock check");
  Check(RegpeekHdmiNeedsCmu(0x000u, 1u) == 0, "CORE_ID needs no clock check");
  Check(RegpeekHdmiNeedsCmu(0x000u, 45u) == 0, "0x000 x45 ends at 0x0B0, no clock check");
  Check(RegpeekHdmiNeedsCmu(0x000u, 46u) == 1, "0x000 x46 ends at 0x0B4, clock check");
  Check(RegpeekHdmiNeedsCmu(0x0ACu, 2u) == 0, "0x0AC x2 ends at 0x0B0, no clock check");
  Check(RegpeekHdmiNeedsCmu(0x0B0u, 2u) == 1, "0x0B0 x2 reaches 0x0B4, clock check");
  Check(RegpeekHdmiNeedsCmu(0x0B4u, 1u) == 1, "0x0B4 needs the clock check");
  Check(RegpeekHdmiNeedsCmu(0x1FFFCu, 1u) == 1, "the last word of the window needs the clock check");
  // 开发板实测的 CMU_STATUS：0x255 与 0x240 时三路视频时钟与音频时钟都开；0x25A、0x26A、0x24A 有视频时钟关。
  // bit0、bit2、bit4 是运行指示位，bit6 与 bit9 在开发板上恒为 1，都不参与判定。
  Check(RegpeekHdmiCmuClocksOn(0x00000255u) == 1, "board CMU_STATUS 0x255 (port lit): clocks on");
  Check(RegpeekHdmiCmuClocksOn(0x00000240u) == 1, "board CMU_STATUS 0x240 (no off bit): clocks on");
  Check(RegpeekHdmiCmuClocksOn(0x0000025Au) == 0, "board CMU_STATUS 0x25A: ipi and vidqp off");
  Check(RegpeekHdmiCmuClocksOn(0x0000026Au) == 0, "board CMU_STATUS 0x26A (port 2 without a pixel stream): off");
  Check(RegpeekHdmiCmuClocksOn(0x0000024Au) == 0, "board CMU_STATUS 0x24A: ipi and vidqp off");
  Check(RegpeekHdmiCmuClocksOn(0x00000002u) == 0, "IPI off alone");
  Check(RegpeekHdmiCmuClocksOn(0x00000008u) == 0, "VIDQP off alone");
  Check(RegpeekHdmiCmuClocksOn(0x00000020u) == 0, "LINKQP off alone");
  Check(RegpeekHdmiCmuClocksOn(0x00000080u) == 0, "audio clock off alone");
  Check(RegpeekHdmiCmuClocksOn(0xFFFFFF55u) == 1, "all other bits set: clocks on");
  Check(strcmp(RegpeekReasonName(REGPEEK_REFUSE_HDMI_NO_READ), "hdmi-offset-never-read") == 0 &&
        strcmp(RegpeekReasonName(REGPEEK_REFUSE_HDMI_CLOCKS_OFF), "hdmi-clocks-off") == 0,
        "reason names hdmi-offset-never-read and hdmi-clocks-off");

  printf("  -- %s: %d ok, %d FAIL\n", gSecName, gSecPass, gSecFail);
  if (gFail == 0) {
    printf("RESULT: PASS\n");
    return 0;
  }
  printf("RESULT: FAIL (%d)\n", gFail);
  return gFail;
}
