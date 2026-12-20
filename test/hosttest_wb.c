// hosttest_wb.c：画面回读纯函数的主机自测骨架——出图尺寸、x 缩放因子、寄存器写值、校准结论与尾段核对。
//   用例在 test/disp/test_wb.c（与 hosttest_disp 共用同一份），本文件只提供检查骨架、分节小计与 main，使这一组
//   在不重编 hosttest_disp 时也能单独运行。被测实现是 driver\dispout_calc.c 里的一节，纯函数不碰硬件。
// 输入取开发板实测的 Pixio 3840×2160 与 Linkr 1920×1080 两种时序，另有厂商规则的宽度与丢行边界值。
// 用法：hosttest_wb.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
//   退出码 = 失败条数。
// 文档：TST-HOST-DISP、DSP-SCAN-WB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include <stdarg.h>
#include <stdio.h>

#include "hosttest_disp.h"

// ---- 检查与分节小计（骨架同 hosttest_disp.c，本支只跑画面回读一组） ---------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
static char        gSummary[8][96];
static int         gSecCount;

void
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

void
Section (const char *Name)
{
  if (gSecName != NULL) {
    if (gSecCount < (int)(sizeof(gSummary) / sizeof(gSummary[0]))) {
      snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-20s %3d passed, %d failed", gSecName, gSecPass,
               gSecFail);
    } else {
      printf("FAIL  summary rows are full (increase gSummary in hosttest_wb.c)\n");
      gFail++;
    }
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

int
main (void)
{
  TestWbPlan();
  Section(NULL);

  printf("\n=== summary\n");
  for (int s = 0; s < gSecCount; s++) {
    printf("  %s\n", gSummary[s]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}
