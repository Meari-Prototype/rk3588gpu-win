// test_ready.c：hosttest_disp 的用例之一，覆盖每口的就绪结论行（RkgDispCalcReadyLine 与 RkgDispCalcReadyStepName）。
// 两个口的原值取自开发板实测：第一个口接收端 PX27U Wave，首选 3840x2160 clk 594000 khz（4400x2250）；第二个口
// 接收端 Linkr 1080P60，首选 1920x1080 clk 148500 khz（2200x1125）。其余字段（用时、原因、断开、名字里的坏字节）
// 是设想值，用来走未就绪、无 EDID 与截断三支。节的说明见 test/hosttest_disp.c 开头。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// 组装一行并逐字比对；OutChars 为 0 时用整份缓冲。
static void
ExpectLine (const RKG_DISP_READY_IN *In, const char *Want, uint32_t OutChars)
{
  char     Line[RKG_DISP_READY_LINE_CHARS];
  uint32_t N;

  if (OutChars == 0u) {
    OutChars = (uint32_t)sizeof(Line);
  }
  memset(Line, 0x5A, sizeof(Line));
  N = RkgDispCalcReadyLine(In, Line, OutChars);
  Check(strcmp(Line, Want) == 0 && N == (uint32_t)strlen(Want),
        "line \"%s\" (%u chars), want \"%s\"", Line, N, Want);
}

// 开发板的两个口：型号、首选与生效模式照提交行与 EDID 描述符。
static void
BoardPort (RKG_DISP_READY_IN *In, uint32_t Port, const char *Receiver, uint32_t W, uint32_t H, uint32_t Hz,
           uint32_t ElapsedMs)
{
  memset(In, 0, sizeof(*In));
  In->Port = Port;
  In->Ready = 1u;
  In->ElapsedMs = ElapsedMs;
  In->Connected = 1u;
  In->ScanOk = 1u;
  In->HasEdid = 1u;
  In->PreferredW = W;
  In->PreferredH = H;
  In->PreferredHz = Hz;
  In->CommittedW = W;
  In->CommittedH = H;
  In->CommittedHz = Hz;
  memcpy(In->Receiver, Receiver, strlen(Receiver) + 1u);
  In->Reason = NULL;
}

void
TestPortReady (void)
{
  RKG_DISP_READY_IN In;
  char              Line[RKG_DISP_READY_LINE_CHARS];

  Section("DSP-MON-HPD port ready line");

  // ---- 两个口的就绪行：开发板提交行的读数（开发板实测：第一个口 PX27U Wave 3840x2160 clk 594000，第二个口
  //      Linkr 1080P60 1920x1080 clk 148500，都是 60 Hz） ----
  BoardPort(&In, 0u, "PX27U Wave", 3840u, 2160u, 60u, 0u);
  ExpectLine(&In, "port 0: ready in 0 ms (receiver PX27U Wave, preferred 3840x2160@60, "
                  "committed 3840x2160@60, scan ok)", 0u);
  BoardPort(&In, 1u, "Linkr 1080P60", 1920u, 1080u, 60u, 16u);
  ExpectLine(&In, "port 1: ready in 16 ms (receiver Linkr 1080P60, preferred 1920x1080@60, "
                  "committed 1920x1080@60, scan ok)", 0u);

  // ---- 未就绪：第二个口换模式失败，硬件回到提交前的模式（原因与提交路径的措辞一致） ----
  BoardPort(&In, 1u, "Linkr 1080P60", 1920u, 1080u, 60u, 41u);
  In.Ready = 0u;
  In.Step = RKGPU_DISP_READY_STEP_APPLY;
  In.Reason = "the requested mode was not applied (back to the old mode)";
  In.CommittedW = 3840u;
  In.CommittedH = 2160u;
  In.CommittedHz = 60u;
  In.ScanOk = 0u;
  ExpectLine(&In, "port 1: not ready: apply the requested mode was not applied (back to the old mode) "
                  "(receiver Linkr 1080P60, preferred 1920x1080@60, committed 3840x2160@60, scan not ok)", 0u);

  // ---- 没有 EDID、也没有点亮：接收端 unknown、首选 none、生效 none ----
  memset(&In, 0, sizeof(In));
  In.Port = 1u;
  In.Step = RKGPU_DISP_READY_STEP_CONNECT;
  In.Reason = "no sink connected";
  ExpectLine(&In, "port 1: not ready: connect no sink connected (receiver unknown, preferred none, "
                  "committed none, not connected)", 0u);

  // ---- 断开但仍有最后点亮的模式：扫描一行写 not connected，已生效模式照记 ----
  BoardPort(&In, 0u, "PX27U Wave", 3840u, 2160u, 60u, 7u);
  In.Connected = 0u;
  In.ScanOk = 0u;
  In.Ready = 0u;
  In.Step = RKGPU_DISP_READY_STEP_CONNECT;
  In.Reason = "no sink connected";
  ExpectLine(&In, "port 0: not ready: connect no sink connected (receiver PX27U Wave, "
                  "preferred 3840x2160@60, committed 3840x2160@60, not connected)", 0u);

  // ---- 名字里的坏字节换成 '?'，超长截到 15 个字符 ----
  memset(&In, 0, sizeof(In));
  In.Port = 0u;
  In.Ready = 1u;
  In.Connected = 1u;
  In.ScanOk = 1u;
  In.HasEdid = 1u;
  In.PreferredW = 1920u;
  In.PreferredH = 1080u;
  In.PreferredHz = 60u;
  In.CommittedW = 1920u;
  In.CommittedH = 1080u;
  In.CommittedHz = 60u;
  memcpy(In.Receiver, "AB\x01\x7F" "CD", 7u);
  ExpectLine(&In, "port 0: ready in 0 ms (receiver AB??CD, preferred 1920x1080@60, "
                  "committed 1920x1080@60, scan ok)", 0u);
  memset(In.Receiver, 'X', RKG_DISP_READY_NAME_CHARS - 1u);
  In.Receiver[RKG_DISP_READY_NAME_CHARS - 1u] = '\0';
  (void)RkgDispCalcReadyLine(&In, Line, (uint32_t)sizeof(Line));
  Check(strlen(Line) > 0u && strstr(Line, "receiver XXXXXXXXXXXXXXX,") != NULL,
        "a 15-character name is kept whole and ends at the field width: \"%s\"", Line);

  // ---- 缓冲截断：仍以 NUL 结尾，回写的字符数等于 strlen ----
  BoardPort(&In, 0u, "PX27U Wave", 3840u, 2160u, 60u, 12u);
  memset(Line, 0x5A, sizeof(Line));
  {
    uint32_t N = RkgDispCalcReadyLine(&In, Line, 12u);
    Check(N == 11u && strcmp(Line, "port 0: rea") == 0 && Line[12] == 0x5A,
          "a 12-byte buffer holds \"%s\" (%u chars) and the byte after it is untouched", Line, N);
  }
  Check(RkgDispCalcReadyLine(&In, Line, 0u) == 0u && RkgDispCalcReadyLine(NULL, Line, sizeof(Line)) == 0u,
        "no buffer or no input returns 0 without writing");

  // ---- 步骤名：结论行与 gpudiag ports 共用这一份 ----
  Check(strcmp(RkgDispCalcReadyStepName(RKGPU_DISP_READY_STEP_NONE), "none") == 0 &&
        strcmp(RkgDispCalcReadyStepName(RKGPU_DISP_READY_STEP_CONNECT), "connect") == 0 &&
        strcmp(RkgDispCalcReadyStepName(RKGPU_DISP_READY_STEP_APPLY), "apply") == 0 &&
        strcmp(RkgDispCalcReadyStepName(RKGPU_DISP_READY_STEP_BIND), "bind") == 0 &&
        strcmp(RkgDispCalcReadyStepName(99u), "unknown") == 0,
        "step names are none/connect/apply/bind and anything else is unknown");
}
