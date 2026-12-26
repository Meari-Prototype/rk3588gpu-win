// test_path.c：hosttest_disp 的用例之一，覆盖路径与提交——第二个口的模式表与挑选、路径喂源、关源提交、换模式、克隆、
//   停止设备次序、路径缩放与配对、有理刷新率、线速率、提交失败的回退与恢复、设定时序的路径与保留字段、目标次序。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// =====================================================================================================================
// DSP-TOP-VIDPN port1 modes：第二个口的模式过滤
// =====================================================================================================================
// 两份真实 EDID 的解析结果各喂一遍。数组逐项取自 test/edid_test.c 的检查行：Pixio PX27U Wave
// （8 条）与 SAMZHE（15 条，含 VIC 5 的 1080i60；edid_test.c 里沿用旧名 g_EdidLinkr，实际不是 Linkr，
// 来源见 D32 的 kEdidSamzhe），Preferred 位、VIC 与隔行位原样保留。
// 两份都已由 EDID 解析滤掉 >297 MHz；隔行项在第二个口的表里保留（两个口都能换到隔行）。实测两组的每个像素时钟
// 都能算出参数，所以过滤后的条数与顺序都不变，首选仍是下标 0。
static const RKG_DISP_EDID_MODE kPixioModes[8] = {
  { 148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 0u, 1u, 0u, 0u, 0u },
  { 241700u, 2560u, 2608u, 2640u, 2720u, 1440u, 1443u, 1448u, 1481u, 1u, 0u, 0u, 0u, 0u, 0u },
  { 297000u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 0u, 0u, 63u, 0u },
  { 148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 0u, 1u, 16u, 0u },
  { 148500u, 1920u, 2448u, 2492u, 2640u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 0u, 0u, 31u, 0u },
  { 74250u, 1280u, 1390u, 1430u, 1650u, 720u, 725u, 730u, 750u, 1u, 1u, 0u, 0u, 4u, 0u },
  { 27000u, 720u, 736u, 798u, 858u, 480u, 489u, 495u, 525u, 0u, 0u, 0u, 0u, 2u, 0u },
  { 25175u, 640u, 656u, 752u, 800u, 480u, 490u, 492u, 525u, 0u, 0u, 0u, 0u, 1u, 0u },
};

// SAMZHE 的 15 条：第 8 条是 VIC 5 的 1080i60（隔行，纵向是整帧值），其余与 edid_test.c 的 Linkr 检查行一致。
static const RKG_DISP_EDID_MODE kSamzheModes[15] = {
  { 148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 1u, 0u, 16u, 0u },
  { 297000u, 3840u, 4016u, 4104u, 4400u, 2160u, 2168u, 2178u, 2250u, 1u, 1u, 0u, 0u, 95u, 0u },
  { 297000u, 3840u, 4896u, 4984u, 5280u, 2160u, 2168u, 2178u, 2250u, 1u, 1u, 0u, 0u, 94u, 0u },
  { 297000u, 3840u, 5116u, 5204u, 5500u, 2160u, 2168u, 2178u, 2250u, 1u, 1u, 0u, 0u, 93u, 0u },
  { 151100u, 3840u, 3888u, 3920u, 4000u, 2160u, 2163u, 2168u, 2222u, 1u, 1u, 0u, 0u, 0u, 0u },
  { 134250u, 2560u, 2608u, 2640u, 2720u, 1600u, 1603u, 1609u, 1646u, 1u, 0u, 0u, 0u, 0u, 0u },
  { 120850u, 2560u, 2608u, 2640u, 2720u, 1440u, 1443u, 1448u, 1481u, 1u, 0u, 0u, 0u, 0u, 0u },
  { 297000u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 0u, 0u, 0u, 0u },
  { 74250u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1094u, 1125u, 1u, 1u, 0u, 0u, 5u, 1u },
  { 74250u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 0u, 0u, 34u, 0u },
  { 74250u, 1920u, 2448u, 2492u, 2640u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 0u, 0u, 33u, 0u },
  { 74250u, 1920u, 2558u, 2602u, 2750u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 0u, 0u, 32u, 0u },
  { 74250u, 1280u, 1390u, 1430u, 1650u, 720u, 725u, 730u, 750u, 1u, 1u, 0u, 0u, 4u, 0u },
  { 27000u, 720u, 736u, 798u, 858u, 480u, 489u, 495u, 525u, 0u, 0u, 0u, 0u, 2u, 0u },
  { 25175u, 640u, 656u, 752u, 800u, 480u, 490u, 492u, 525u, 0u, 0u, 0u, 0u, 1u, 0u },
};

void
TestPort1Modes (void)
{
  RKG_DISP_EDID_MODE Out[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE In[5];
  RKG_DISP_EDID_MODE Fallback;
  RKG_DISP_EDID_MODE A;
  RKG_DISP_EDID_MODE B;
  RKG_DISP_PHY_ROPLL Cfg;
  uint32_t            PllOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t            N;
  uint32_t            i;

  Section("DSP-TOP-VIDPN port1 modes");

  Fallback = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);

  // ---- 锁相环标记由真实入口算：两份 EDID 的每个模式都要有参数（表档或算式） ----------------------------------
  for (i = 0; i < 8u; i++) {
    PllOk[i] = RkgDispHdptxRopllFromPixelClock(kPixioModes[i].ClockKhz, &Cfg);
  }
  Check(PllOk[0] == 1u && PllOk[1] == 1u && PllOk[7] == 1u, "pixio: pll has parameters for all 8 clocks");
  N = RkgDispCalcPort1Modes(kPixioModes, PllOk, 8u, &Fallback, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 8u, "pixio: 8 modes in, 8 out (every pixel clock has pll parameters)");
  Check(Out[0].ClockKhz == 148500u && Out[0].HDisplay == 1920u && Out[0].VDisplay == 1080u &&
        Out[0].Preferred == 1u && Out[0].Vic == 0u && Out[0].Native == 0u,
        "pixio: first = the edid preferred 1080p60 dtd (4k60 was filtered above 297 mhz)");
  Check(Out[1].ClockKhz == 241700u && Out[1].HDisplay == 2560u && Out[1].VDisplay == 1440u,
        "pixio: second = 2560x1440@60 at 241700 khz (the pll is calculated, not from the table)");
  for (i = 0; i < N; i++) {
    if (Out[i].HDisplay != kPixioModes[i].HDisplay || Out[i].VDisplay != kPixioModes[i].VDisplay ||
        Out[i].ClockKhz != kPixioModes[i].ClockKhz) {
      break;
    }
  }
  Check(i == N, "pixio: the whole list keeps the edid order (no reorder, nothing dropped)");

  // ---- SAMZHE：15 条都有锁相环参数（含 4K30 的 297 mhz 表档、151.1 mhz 的计算档与隔行 1080i60 的 74.25 mhz）----
  for (i = 0; i < 15u; i++) {
    PllOk[i] = RkgDispHdptxRopllFromPixelClock(kSamzheModes[i].ClockKhz, &Cfg);
  }
  Check(PllOk[1] == 1u && PllOk[4] == 1u && PllOk[14] == 1u, "samzhe: pll has parameters for all 15 clocks");
  N = RkgDispCalcPort1Modes(kSamzheModes, PllOk, 15u, &Fallback, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 15u, "samzhe: 15 modes in, 15 out");
  Check(Out[0].ClockKhz == 148500u && Out[0].Preferred == 1u && Out[1].HDisplay == 3840u &&
        Out[1].ClockKhz == 297000u && Out[14].HDisplay == 640u && Out[14].ClockKhz == 25175u,
        "samzhe: first 1080p60 preferred, then 4k30 (297 mhz table entry), last 640x480");
  Check(Out[4].ClockKhz == 151100u && Out[4].HDisplay == 3840u, "samzhe: 151.1 mhz 4k mode kept (pll calculated)");

  // ---- 没有锁相环参数的模式被丢掉：0 khz、600 001 khz（超过 600 MHz 上限）与几何为 0 的模式 ----------------
  In[0] = kPixioModes[0];
  In[1] = kPixioModes[1];
  In[1].ClockKhz = 0u;
  In[2] = kPixioModes[2];
  In[2].ClockKhz = 600001u;
  In[3] = kPixioModes[3];
  In[3].HDisplay = 0u;
  PllOk[0] = 1u;
  PllOk[1] = 0u;                                // 0 kHz 与 600.001 MHz 的真实入口都回 0
  PllOk[2] = 0u;
  PllOk[3] = 1u;
  N = RkgDispCalcPort1Modes(In, PllOk, 4u, &Fallback, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 1u && Out[0].ClockKhz == 148500u, "no pll / 600001 khz / hdisplay 0: dropped, only 1080p60 remains");
  Check(RkgDispHdptxRopllFromPixelClock(0u, &Cfg) == 0u && RkgDispHdptxRopllFromPixelClock(600001u, &Cfg) == 0u,
        "the real pll entry rejects 0 khz and 600001 khz (the marks above are not guesses; the cap is 600 mhz "
        "since s13-111)");

  // ---- 取不到可用模式时回落 1080p60（传给函数的兜底模式），不自己造模式 --------------------------------------
  N = RkgDispCalcPort1Modes(kPixioModes, PllOk, 0u, &Fallback, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 1u && Out[0].ClockKhz == Fallback.ClockKhz && Out[0].HDisplay == 1920u && Out[0].VDisplay == 1080u,
        "empty edid mode list: one fallback mode (1080p60)");
  In[0] = kPixioModes[2];
  In[0].ClockKhz = 600001u;                     // 没有锁相环参数的模式（超过 600 MHz 上限）
  PllOk[0] = 0u;
  N = RkgDispCalcPort1Modes(In, PllOk, 1u, &Fallback, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 1u && Out[0].HDisplay == 1920u && Out[0].VDisplay == 1080u,
        "no usable mode in the list: fallback 1080p60, not an empty table");
  Check(RkgDispCalcPort1Modes(In, PllOk, 1u, NULL, Out, RKG_DISP_EDID_MAX_MODES) == 0u,
        "no usable mode and no fallback: 0");
  Check(RkgDispCalcPort1Modes(kPixioModes, PllOk, 8u, &Fallback, NULL, 8u) == 0u &&
        RkgDispCalcPort1Modes(kPixioModes, PllOk, 8u, &Fallback, Out, 0u) == 0u,
        "NULL out / max 0: 0");
  Check(RkgDispCalcPort1Modes(kPixioModes, NULL, 8u, &Fallback, Out, 8u) == 0u,
        "counted modes without pll marks: 0 (marks are required)");
  PllOk[0] = PllOk[1] = PllOk[2] = 1u;
  N = RkgDispCalcPort1Modes(kPixioModes, PllOk, 8u, &Fallback, Out, 3u);
  Check(N == 3u && Out[2].HDisplay == 1920u && Out[2].ClockKhz == 297000u,
        "max 3: the first three modes, no overflow");

  // ---- ModeSame：只比时序五项，VIC / Native / Preferred 这些来源标记不算变化 ----------------------------------
  A = kPixioModes[3];
  B = A;
  B.Vic = 0u;
  B.Native = 0u;
  B.Preferred = 0u;
  Check(RkgDispCalcModeSame(&A, &B) == 1u, "same timing with different vic/native/preferred bits: 1");
  B.ClockKhz = 148501u;
  Check(RkgDispCalcModeSame(&A, &B) == 0u, "clock differs by 1 khz: 0 (same size but another mode)");
  B = A;
  B.HTotal = 2201u;
  Check(RkgDispCalcModeSame(&A, &B) == 0u, "htotal differs: 0");
  B = A;
  B.VTotal = 1126u;
  Check(RkgDispCalcModeSame(&A, &B) == 0u, "vtotal differs: 0");
  Check(RkgDispCalcModeSame(NULL, &A) == 0u && RkgDispCalcModeSame(&A, NULL) == 0u, "NULL either side: 0");
  Check(RkgDispCalcModeSame(&A, &A) == 1u, "the same mode: 1");
}

// =====================================================================================================================
// DSP-TOP-VIDPN path feeds：目标由哪个源喂——喂板上出现过的每种拓扑，含两种扩展配对与两种复制
// =====================================================================================================================
// 板上序列（开发板实测）：
// 保存的“只用第二台”是 0->1；/extend 的系统候选里有 1->0；复制候选是 0->0 + 0->1。
// 目标 t 的扫描寄存器写在本口 VPt 上，所以这里只要“哪个源喂哪个目标”。
void
TestPathFeeds (void)
{
  RKG_DISP_PATH_PAIR P[3];
  uint32_t           Feed[2];
  uint32_t           i;

  Section("DSP-TOP-VIDPN path feeds");

  // 单路径：只第一台（两种源）、只第二台（两种源）。没有路径的目标写 FEED_NONE。
  {
    static const struct {
      uint32_t Source;
      uint32_t Target;
      uint32_t F0;
      uint32_t F1;
    } One[] = {
      { 0u, 0u, 0u, RKG_DISP_FEED_NONE },
      { 1u, 0u, 1u, RKG_DISP_FEED_NONE },
      { 0u, 1u, RKG_DISP_FEED_NONE, 0u },
      { 1u, 1u, RKG_DISP_FEED_NONE, 1u },
    };

    P[0].Source = 0u;
    P[0].Target = 0u;
    for (i = 0; i < (uint32_t)(sizeof(One) / sizeof(One[0])); i++) {
      P[0].Source = One[i].Source;
      P[0].Target = One[i].Target;
      Feed[0] = Feed[1] = 0xAAu;
      Check(PathFeeds(P, 1u, Feed, 2u) == 1u && Feed[0] == One[i].F0 && Feed[1] == One[i].F1,
            "1 path %u->%u: feed [%u %u]", One[i].Source, One[i].Target, Feed[0], Feed[1]);
    }
  }

  // 两种扩展配对：0->0 + 1->1，以及板上 /extend 候选的 1->0 + 0->1。
  P[0].Source = 0u;
  P[0].Target = 0u;
  P[1].Source = 1u;
  P[1].Target = 1u;
  Check(PathFeeds(P, 2u, Feed, 2u) == 1u && Feed[0] == 0u && Feed[1] == 1u,
        "extend 0->0 + 1->1: feed [0 1]");
  P[0].Source = 1u;
  P[0].Target = 0u;
  P[1].Source = 0u;
  P[1].Target = 1u;
  Check(PathFeeds(P, 2u, Feed, 2u) == 1u && Feed[0] == 1u && Feed[1] == 0u,
        "extend 1->0 + 0->1 (board candidate): feed [1 0]");

  // 两种复制：同一个源接两个目标，两个目标都由它喂（两个口各写自己的扫描地址）。
  P[0].Source = 0u;
  P[0].Target = 0u;
  P[1].Source = 0u;
  P[1].Target = 1u;
  Check(PathFeeds(P, 2u, Feed, 2u) == 1u && Feed[0] == 0u && Feed[1] == 0u,
        "clone 0->0 + 0->1 (board candidate): feed [0 0]");
  P[0].Source = 1u;
  P[0].Target = 0u;
  P[1].Source = 1u;
  P[1].Target = 1u;
  Check(PathFeeds(P, 2u, Feed, 2u) == 1u && Feed[0] == 1u && Feed[1] == 1u,
        "clone 1->0 + 1->1: feed [1 1], the source feeds both targets");

  // 空拓扑：两个目标都没有源。
  Check(PathFeeds(NULL, 0u, Feed, 2u) == 1u && Feed[0] == RKG_DISP_FEED_NONE &&
        Feed[1] == RKG_DISP_FEED_NONE, "0 path(s): both targets have no feed");

  // 三个目标（两个 HDMI 口与 DP）：目标 2 由源 1 提供，源 0 只喂目标 0。位图与 Feed 都按 RKG_DISP_SRC_COUNT 建：
  // 只建两项时源 2 的路径会静默丢掉，目标 2 也不在 Feed 里（Max 2 只填两个 HDMI 口）。
  {
    uint32_t Feed3[RKG_DISP_SRC_COUNT];

    P[0].Source = 0u;
    P[0].Target = 0u;
    P[1].Source = 1u;
    P[1].Target = 2u;
    Feed3[0] = Feed3[1] = Feed3[2] = 0xAAu;
    Check(PathFeeds(P, 2u, Feed3, RKG_DISP_SRC_COUNT) == 1u && Feed3[0] == 0u &&
          Feed3[1] == RKG_DISP_FEED_NONE && Feed3[2] == 1u,
          "3 targets 0->0 + 1->2: feed [%u %u %u]", Feed3[0], Feed3[1], Feed3[2]);
  }

  // 不合格的输入：重复目标、NULL、3 条、Feed 为空、Max 不够。
  P[0].Source = 0u;
  P[0].Target = 1u;
  P[1].Source = 1u;
  P[1].Target = 1u;
  Check(PathFeeds(P, 2u, Feed, 2u) == 0u, "two paths to target 1: rejected");
  Check(PathFeeds(NULL, 1u, Feed, 2u) == 0u, "NULL paths with 1 path: rejected");
  P[2].Source = 0u;
  P[2].Target = 0u;
  Check(PathFeeds(P, 3u, Feed, 2u) == 0u, "3 paths: rejected");
  P[0].Source = 0u;
  P[0].Target = 0u;
  Check(PathFeeds(P, 1u, NULL, 2u) == 0u, "Feed NULL: rejected");
  Check(PathFeeds(P, 1u, Feed, 1u) == 0u, "Max 1: rejected (two targets need two slots)");
}

// =====================================================================================================================
// DSP-TOP-VIDPN commit source off：提交的源不在新拓扑里时按关源处理——喂板上的扩展切复制序列
// =====================================================================================================================
// 系统一侧照板上的行为：新拓扑里没有某个源时，取路径数回 SOURCE_NOT_IN_TOPOLOGY、条数 0。驱动一侧照
// dispout_vidpn.c 抄：受影响的源逐个用 RkgDispCalcCommitSource 定处理，任一个失败整次不动记录；写完记录用
// RkgDispCalcMaskFeeds 重建喂源；第二个口的动作照 Commit 末尾的分支（有喂源就按它自己的模式换，没有就关输出）。
// 板上：扩展是源 0 → 目标 1、源 1 → 目标 0；
// 切复制时系统先单独提交源 1（新拓扑 1 条路径，旧代码回 0xc01e0339），再提交源 0 的两条路径（target mask 0x3）。
#define D29_ALL           0xFFFFFFFFu   // D3DDDI_ID_ALL：整张 VidPn 一次提交
#define D29_HW_MODE       0x1u          // RkgDispCommitPort1Mode：按目标 1 的模式核对，变了才换
#define D29_HW_OFF        0x2u          // RkgDispPort1Off：目标 1 没有喂源，关它自己的输出

typedef struct _D29_DISP {
  uint32_t Mask[2];       // Src[].TargetMask
  uint32_t Feed[2];       // Tgt[].Feed
  uint32_t Port1Own;      // Port1AppliedValid（第二个口输出自己的模式）
} D29_DISP;

// 回提交的状态（0 = 成功）；*Hw 是第二个口的动作位。OldCheck != 0 时用旧代码的判断（取路径数失败就整次失败）。
static uint32_t
D29Commit (D29_DISP *S, uint32_t Affected, const RKG_DISP_PATH_PAIR *Paths, uint32_t Count, uint32_t OldCheck,
           uint32_t *Hw)
{
  uint32_t First = (Affected == D29_ALL) ? 0u : Affected;
  uint32_t Last = (Affected == D29_ALL) ? 2u : Affected + 1u;
  uint32_t NewMask[2] = { 0u, 0u };
  uint32_t HasMode[2] = { 0u, 0u };
  uint32_t Feed[2];
  uint32_t Status;
  uint32_t Kind;
  uint32_t n;
  uint32_t s;
  uint32_t i;

  *Hw = 0u;
  for (s = First; s < Last; s++) {
    n = 0u;
    for (i = 0; i < Count; i++) {
      if (Paths[i].Source == s) {
        n++;
        NewMask[s] |= RKG_DISP_PORT_BIT(Paths[i].Target);
      }
    }
    Status = (n == 0u) ? RKG_DISP_STATUS_SOURCE_NOT_IN_TOPOLOGY : 0u;
    if (OldCheck != 0u) {
      Kind = ((int32_t)Status < 0) ? RKG_DISP_COMMIT_SRC_FAIL
                                   : ((n == 0u) ? RKG_DISP_COMMIT_SRC_OFF : RKG_DISP_COMMIT_SRC_PATHS);
    } else {
      Kind = RkgDispCalcCommitSource(Status, n);
    }
    if (Kind == RKG_DISP_COMMIT_SRC_FAIL) {
      return Status;                                   // 单事务：记录一处都不动
    }
    HasMode[s] = (Kind == RKG_DISP_COMMIT_SRC_PATHS) ? 1u : 0u;
  }
  for (s = First; s < Last; s++) {
    S->Mask[s] = NewMask[s];
  }
  (void)RkgDispCalcMaskFeeds(S->Mask, 2u, Feed, 2u);
  S->Feed[0] = Feed[0];
  S->Feed[1] = Feed[1];
  if (Feed[1] < 2u) {
    if (HasMode[Feed[1]] != 0u) {                      // 本次没提交的源 HasMode 为 0，与驱动的 Plan[] 清零同义
      *Hw |= D29_HW_MODE;
      S->Port1Own = 1u;
    }
  } else if (S->Port1Own != 0u) {
    *Hw |= D29_HW_OFF;
    S->Port1Own = 0u;
  }
  return 0u;
}

void
TestCommitSourceOff (void)
{
  // 板上扩展切复制之前的状态：源 0 → 目标 1、源 1 → 目标 0，第二个口输出自己的模式
  static const D29_DISP kExtend = { { 0x2u, 0x1u }, { 1u, 0u }, 1u };
  RKG_DISP_PATH_PAIR    Only01[1] = { { 0u, 1u } };
  RKG_DISP_PATH_PAIR    Only10[1] = { { 1u, 0u } };
  RKG_DISP_PATH_PAIR    Clone0[2] = { { 0u, 1u }, { 0u, 0u } };
  RKG_DISP_PATH_PAIR    Extend[2] = { { 0u, 1u }, { 1u, 0u } };
  D29_DISP              S;
  D29_DISP              C;
  uint32_t              Masks[RKG_DISP_SRC_COUNT];
  uint32_t              Feed[RKG_DISP_TGT_COUNT];
  uint32_t              Hw;
  uint32_t              St;

  Section("DSP-TOP-VIDPN commit source off");

  // 取路径数的结果怎么用
  Check(RkgDispCalcCommitSource(0xC01E0339u, 0u) == RKG_DISP_COMMIT_SRC_OFF,
        "board: source 1 path count 0xc01e0339 -> source off (topo-clone.txt:35)");
  Check(RkgDispCalcCommitSource(0xC01E0339u, 1u) == RKG_DISP_COMMIT_SRC_OFF, "not in topology: count ignored -> off");
  Check(RkgDispCalcCommitSource(0u, 0u) == RKG_DISP_COMMIT_SRC_OFF, "success with 0 path(s) -> off");
  Check(RkgDispCalcCommitSource(0u, 1u) == RKG_DISP_COMMIT_SRC_PATHS &&
        RkgDispCalcCommitSource(0u, 2u) == RKG_DISP_COMMIT_SRC_PATHS, "success with 1 or 2 path(s) -> paths");
  Check(RkgDispCalcCommitSource(0x40000000u, 1u) == RKG_DISP_COMMIT_SRC_PATHS,
        "informational 0x40000000 with 1 path -> paths");
  Check(RkgDispCalcCommitSource(0xC000000Du, 0u) == RKG_DISP_COMMIT_SRC_FAIL, "0xc000000d invalid parameter -> fail");
  Check(RkgDispCalcCommitSource(0xC01E0300u, 1u) == RKG_DISP_COMMIT_SRC_FAIL, "0xc01e0300 invalid topology -> fail");
  Check(RkgDispCalcCommitSource(0xC01E0304u, 0u) == RKG_DISP_COMMIT_SRC_FAIL,
        "0xc01e0304 invalid present source -> fail");
  Check(RkgDispCalcCommitSource(0x80000005u, 1u) == RKG_DISP_COMMIT_SRC_FAIL, "warning 0x80000005 -> fail");

  // 由位图重建喂源
  Masks[0] = 0x2u;
  Masks[1] = 0x1u;
  Check(RkgDispCalcMaskFeeds(Masks, 2u, Feed, 2u) == 1u && Feed[0] == 1u && Feed[1] == 0u,
        "board extend 0->1 + 1->0: feed [1 0]");
  Masks[1] = 0u;
  Check(RkgDispCalcMaskFeeds(Masks, 2u, Feed, 2u) == 1u && Feed[0] == RKG_DISP_FEED_NONE && Feed[1] == 0u,
        "source 1 off: feed [none 0]");
  Masks[0] = 0x3u;
  Check(RkgDispCalcMaskFeeds(Masks, 2u, Feed, 2u) == 1u && Feed[0] == 0u && Feed[1] == 0u,
        "board clone mask 0x3: feed [0 0], both targets get source 0");
  Masks[0] = 0u;
  Masks[1] = 0x3u;
  Check(RkgDispCalcMaskFeeds(Masks, 2u, Feed, 2u) == 1u && Feed[0] == 1u && Feed[1] == 1u,
        "clone from source 1: feed [1 1], both targets get source 1");
  Masks[0] = 0x3u;
  Masks[1] = 0x1u;
  Check(RkgDispCalcMaskFeeds(Masks, 2u, Feed, 2u) == 1u && Feed[0] == 0u && Feed[1] == 0u,
        "stale clone 0x3 + new 1->0: lower source wins target 0, both targets still get source 0");
  Masks[0] = 0xFFFFFFFCu;
  Masks[1] = 0u;
  Masks[2] = 0u;
  Check(RkgDispCalcMaskFeeds(Masks, 2u, Feed, 2u) == 1u && Feed[0] == RKG_DISP_FEED_NONE &&
        Feed[1] == RKG_DISP_FEED_NONE, "only bit0/bit1 count");
  Check(RkgDispCalcMaskFeeds(Masks, 0u, Feed, 2u) == 1u && Feed[0] == RKG_DISP_FEED_NONE &&
        Feed[1] == RKG_DISP_FEED_NONE, "0 sources: no feed");
  Check(RkgDispCalcMaskFeeds(Masks, 2u, NULL, 2u) == 0u, "Feed NULL: rejected");
  Check(RkgDispCalcMaskFeeds(Masks, 2u, Feed, 1u) == 0u, "Max 1: rejected");
  Check(RkgDispCalcMaskFeeds(Masks, RKG_DISP_SRC_COUNT, Feed, 2u) == 1u && Feed[0] == RKG_DISP_FEED_NONE &&
        Feed[1] == RKG_DISP_FEED_NONE, "3 sources into 2 targets: accepted, the two hdmi feeds filled");
  Check(RkgDispCalcMaskFeeds(NULL, 2u, Feed, 2u) == 0u, "Masks NULL: rejected");

  // 三个目标的喂源：目标 2（DP）的位图 bit2。源 0 接目标 0、源 1 接目标 1、源 2 接目标 2 是三个都点亮；
  // 源 0 接目标 0 与目标 2 是复制到 DP，源 1 接目标 1。
  Masks[0] = 0x1u;
  Masks[1] = 0x2u;
  Masks[2] = 0x4u;
  Check(RkgDispCalcMaskFeeds(Masks, RKG_DISP_SRC_COUNT, Feed, RKG_DISP_TGT_COUNT) == 1u && Feed[0] == 0u &&
        Feed[1] == 1u && Feed[2] == 2u, "0->0, 1->1, 2->2: feed [0 1 2]");
  Masks[0] = 0x5u;
  Masks[1] = 0x2u;
  Masks[2] = 0u;
  Check(RkgDispCalcMaskFeeds(Masks, RKG_DISP_SRC_COUNT, Feed, RKG_DISP_TGT_COUNT) == 1u && Feed[0] == 0u &&
        Feed[1] == 1u && Feed[2] == 0u, "clone 0->0 and 0->2 plus 1->1: feed [0 1 0]");
  Masks[0] = 0x4u;
  Masks[1] = 0u;
  Masks[2] = 0u;
  Check(RkgDispCalcMaskFeeds(Masks, RKG_DISP_SRC_COUNT, Feed, RKG_DISP_TGT_COUNT) == 1u &&
        Feed[0] == RKG_DISP_FEED_NONE && Feed[1] == RKG_DISP_FEED_NONE && Feed[2] == 0u,
        "only 0->2: feed [none none 0]");

  // 旧代码喂板上序列：单独提交源 1、新拓扑只有 0->1，回 0xc01e0339，记录不动
  S = kExtend;
  St = D29Commit(&S, 1u, Only01, 1u, 1u, &Hw);
  Check(St == 0xC01E0339u && S.Mask[1] == 0x1u && S.Feed[0] == 1u,
        "old check: source 1 commit -> 0x%08x, records unchanged (board W line)", St);

  // 扩展切复制：先单独提交源 1（新拓扑 0->1），再提交源 0 的两条路径
  S = kExtend;
  St = D29Commit(&S, 1u, Only01, 1u, 0u, &Hw);
  Check(St == 0u && S.Mask[1] == 0u,
        "source 1 commit, new topology 0->1: success, source 1 off (mask 0x1 -> 0)");
  Check(S.Mask[0] == 0x2u && S.Feed[0] == RKG_DISP_FEED_NONE && S.Feed[1] == 0u,
        "source 1 commit: source 0 keeps 0->1, target 0 has no feed");
  Check(Hw == 0u && S.Port1Own == 1u, "source 1 commit: no port 1 hardware action (got 0x%x)", Hw);
  St = D29Commit(&S, 0u, Clone0, 2u, 0u, &Hw);
  Check(St == 0u && S.Mask[0] == 0x3u && Hw == D29_HW_MODE && S.Port1Own == 1u,
        "source 0 commit with 0->1 + 0->0: mask 0x3, port 1 relit with its own mode (board :38-40)");
  Check(S.Feed[0] == 0u && S.Feed[1] == 0u && RkgDispCalcFlipTargets(S.Mask[0]) == 0x3u,
        "clone: both targets fed by source 0, a flip writes both ports");
  C = S;

  // 复制切回扩展（0->1 + 1->0）：系统的提交顺序未上板，三种都喂
  S = C;
  (void)D29Commit(&S, 0u, Extend, 2u, 0u, &Hw);
  Check(Hw == D29_HW_MODE && S.Mask[0] == 0x2u && S.Feed[1] == 0u,
        "clone -> extend, source 0 first: port 1 keeps its own mode, target 0 loses its feed (hw 0x%x)", Hw);
  (void)D29Commit(&S, 1u, Extend, 2u, 0u, &Hw);
  Check(Hw == 0u && S.Mask[1] == 0x1u && S.Feed[0] == 1u && S.Feed[1] == 0u,
        "clone -> extend, then source 1: feed [1 0], no hardware action");
  S = C;
  (void)D29Commit(&S, 1u, Extend, 2u, 0u, &Hw);
  Check(Hw == 0u && S.Feed[0] == 0u && S.Feed[1] == 0u,
        "clone -> extend, source 1 first: the stale source 0 record still feeds both targets, no hardware action");
  (void)D29Commit(&S, 0u, Extend, 2u, 0u, &Hw);
  Check(Hw == D29_HW_MODE && S.Feed[0] == 1u && S.Feed[1] == 0u,
        "clone -> extend, then source 0: port 1 keeps its own mode, feed [1 0]");
  S = C;
  St = D29Commit(&S, D29_ALL, Extend, 2u, 0u, &Hw);
  Check(St == 0u && Hw == D29_HW_MODE && S.Feed[0] == 1u && S.Feed[1] == 0u,
        "clone -> extend in one ID_ALL commit: port 1 keeps its own mode, feed [1 0]");

  // 第二个口没有自己的输出（交回期间被关掉）：提交重新给它喂源时按自己的模式点亮
  S = kExtend;
  S.Port1Own = 0u;
  St = D29Commit(&S, D29_ALL, Only01, 1u, 0u, &Hw);
  Check(St == 0u && Hw == D29_HW_MODE && S.Port1Own == 1u,
        "target 1 gets its feed back while its own output was off: it is lit again with its own mode");

  // 扩展切只用第二台（0->1）：单独提交源 1 关源；整张一次提交时旧代码同样失败
  S = kExtend;
  St = D29Commit(&S, 1u, Only01, 1u, 0u, &Hw);
  Check(St == 0u && Hw == 0u && S.Feed[0] == RKG_DISP_FEED_NONE && S.Feed[1] == 0u,
        "extend -> only target 1, source 1 commit: source off, no hardware action");
  S = kExtend;
  St = D29Commit(&S, D29_ALL, Only01, 1u, 1u, &Hw);
  Check(St == 0xC01E0339u && S.Mask[1] == 0x1u, "old check: ID_ALL with only 0->1 failed on source 1 (0x%08x)", St);
  S = kExtend;
  St = D29Commit(&S, D29_ALL, Only01, 1u, 0u, &Hw);
  Check(St == 0u && S.Mask[0] == 0x2u && S.Mask[1] == 0u && Hw == D29_HW_MODE,
        "ID_ALL with only 0->1: source 1 off, source 0 checks the target 1 mode (unchanged mode = no switch)");

  // 复制切只用第二台：源 0 只剩 0->1
  S = C;
  (void)D29Commit(&S, 0u, Only01, 1u, 0u, &Hw);
  Check(Hw == D29_HW_MODE && S.Mask[0] == 0x2u && S.Feed[0] == RKG_DISP_FEED_NONE,
        "clone -> only target 1: port 1 keeps its own mode, target 0 loses its feed");

  // 扩展切只用第一台（1->0）：源 0 关源后目标 1 没有喂源，照旧关第二个口自己的输出
  S = kExtend;
  St = D29Commit(&S, 0u, Only10, 1u, 0u, &Hw);
  Check(St == 0u && S.Mask[0] == 0u && S.Feed[1] == RKG_DISP_FEED_NONE && Hw == D29_HW_OFF,
        "extend -> only target 0, source 0 commit: source off, target 1 unfed -> port 1 output off");

  // 0 条路径的整张 VidPn 不经取路径数，由 Commit 前段直接记成不可见；这里只核两个源都关时的喂源
  S = kExtend;
  (void)D29Commit(&S, D29_ALL, NULL, 0u, 0u, &Hw);
  Check(S.Mask[0] == 0u && S.Mask[1] == 0u && S.Feed[0] == RKG_DISP_FEED_NONE && S.Feed[1] == RKG_DISP_FEED_NONE &&
        Hw == D29_HW_OFF, "both sources off: no feed, port 1 output off");
}

// =====================================================================================================================
// DSP-TOP-MODE port1 mode switch：第二个口运行中换模式记下的生效模式与绑图层前的核对——喂板上序列
// =====================================================================================================================
// 板上序列（只用第二台 0->1，Pixio）：
//   28.284 按 VIC 16 点亮 → 31.659 commit #2 1920x1080 stride 7680 → 31.703 bind span 8294400；
//   361.97 换 2560x1440，pll 与 lane 都锁定 → commit #3 2560x1440 stride 10240 → 旧代码记 applied 0x0、一直不绑；
//   403.69 换回 1920x1080，lane 锁定 → commit #4 1920x1080 stride 7680 → 旧代码同样记 0x0。
// 驱动的走法：Commit 在目标 1 的模式表（Pixio 的 EDID 表）里按宽高取第一条，与 Port1Applied 比是不是同一条时序，
// 变了才换模式；换模式与显示器唤醒按同一个尝试循环（RkgDispCalcPort1NextTry）记实际点亮的那一条；翻页与可见性补绑前由 Port1BindCheckScale 核对（路径缩放取
// Identity：提交的源宽高要等于生效模式的有效区）。
void
TestPort1ModeSwitch (void)
{
  RKG_DISP_EDID_MODE Vic16;
  RKG_DISP_EDID_MODE Applied;
  RKG_DISP_EDID_MODE Desired;
  RKG_DISP_EDID_MODE Bad;
  uint32_t           Len;
  uint32_t           Span;
  uint32_t           R;

  Section("DSP-TOP-MODE port1 mode switch");

  // 开机：接上入口按 VIC 16 点亮，Port1Applied 记 VIC 16
  Vic16 = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Applied = Vic16;

  // commit #2：模式表里第一条 1920x1080 是 EDID 首选 DTD（vic 0），与 VIC 16 同一条时序，不换模式
  Desired = kPixioModes[0];
  Check(RkgDispCalcModeSame(&Desired, &Applied) == 1u,
        "commit #2 1920x1080: the edid preferred dtd is the vic 16 timing, no mode change (board: bind (commit))");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                     &Applied, NULL, &Len, &Span, NULL);
  Check(R == RKG_DISP_BIND_OK && Len == 8294400u && Span == 8294400u,
        "commit #2 bind: ok, len 8294400 (board 31.703409 bound with span 8294400)");

  // commit #3：2560x1440 是模式表第二条（241700 kHz），换模式；板上 pll 与 lane 都锁定 = 请求模式点亮了
  Desired = kPixioModes[1];
  Check(RkgDispCalcModeSame(&Desired, &Applied) == 0u, "commit #3 2560x1440: differs from the 1080p timing, mode change");
  R = RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_NONE, &Desired, NULL, &Vic16);
  Applied = Desired;                          // 第一次就点亮：驱动记 *Try，即请求的那一条
  Check(R == RKG_DISP_P1TRY_REQUEST && RkgDispCalcPort1TryResult(R) == RKG_DISP_MODESET_OK &&
        Applied.HDisplay == 2560u && Applied.VDisplay == 1440u && Applied.ClockKhz == 241700u,
        "commit #3: the first try is the request, lit -> applied 2560x1440 clk 241700 khz (board 362.081809 logged "
        "applied 0x0 clk 0)");
  R = RkgDispCalcPort1BindCheckScale(2560u, 1440u, 10240u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                     &Applied, NULL, &Len, &Span, NULL);
  Check(R == RKG_DISP_BIND_OK && Len == 14745600u && Span == 14745600u,
        "mode switch bind after commit #3 (stride 10240): ok, len 14745600");
  // 旧代码记下的 0x0 原样喂一遍：判 NO_MODE，就是板上 362.098614 起一直不绑的原因
  memset(&Bad, 0, sizeof(Bad));
  Check(RkgDispCalcPort1BindCheckScale(2560u, 1440u, 10240u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                       &Bad, NULL, &Len, &Span, NULL) == RKG_DISP_BIND_NO_MODE && Len == 0u &&
        Span == 0u, "the old applied 0x0 (board 362.098614): no applied mode, esmart0 stays unbound");
  Check(RkgDispCalcModeSame(&kPixioModes[1], &Applied) == 1u,
        "2560x1440 committed again: same timing, no second mode change (with 0x0 every commit redid the hardware)");

  // commit #4：换回 1920x1080 stride 7680
  Desired = kPixioModes[0];
  Check(RkgDispCalcModeSame(&Desired, &Applied) == 0u, "commit #4 1920x1080: differs from 2560x1440, mode change");
  R = RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_NONE, &Desired, &Applied, &Vic16);
  Applied = Desired;
  Check(R == RKG_DISP_P1TRY_REQUEST && Applied.HDisplay == 1920u && Applied.VDisplay == 1080u &&
        Applied.ClockKhz == 148500u,
        "commit #4: applied 1920x1080 clk 148500 khz (board 403.778192 logged applied 0x0 clk 0)");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                     &Applied, NULL, &Len, &Span, NULL);
  Check(R == RKG_DISP_BIND_OK && Len == 8294400u, "bind after commit #4: ok, len 8294400");

  // 点亮真失败（显示器唤醒也是这一条：请求 = 关停前的生效模式、没有提交前的模式）：请求失败、1080p60 重做成功 →
  // 记 VIC 16；提交模式还是 2560x1440 → 宽高不同，不绑
  R = RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, &kPixioModes[1], NULL, &Vic16);
  Applied = Vic16;
  Check(R == RKG_DISP_P1TRY_FALLBACK && RkgDispCalcPort1TryResult(R) == RKG_DISP_MODESET_LOST &&
        RkgDispCalcModeSame(&Applied, &Vic16) == 1u && Applied.Vic == 16u,
        "requested failed (wake-up or mode change without a pre-commit mode): the next try is 1080p60, applied = vic 16");
  Check(RkgDispCalcPort1BindCheckScale(2560u, 1440u, 10240u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                       &Applied, NULL, &Len, &Span, NULL) == RKG_DISP_BIND_SIZE && Len == 0u,
        "fallback with 2560x1440 committed: size mismatch, stays unbound until the next commit");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_FALLBACK, &kPixioModes[1], NULL, &Vic16) == RKG_DISP_P1TRY_NONE &&
        RkgDispCalcPort1TryResult(RKG_DISP_P1TRY_NONE) == RKG_DISP_MODESET_LOST,
        "requested and retry both failed: no more tries, lost (the caller turns the output off)");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, &kPixioModes[1], NULL, NULL) == RKG_DISP_P1TRY_NONE,
        "no fallback mode (vic 16 not in the table): no second try");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_NONE, NULL, NULL, &Vic16) == RKG_DISP_P1TRY_NONE,
        "no requested mode: nothing is tried, not taken as lit");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, &Vic16, NULL, &Vic16) == RKG_DISP_P1TRY_FALLBACK,
        "the wake-up mode is 1080p60 itself and failed: 1080p60 is tried once more (same as the mode change)");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, &kPixioModes[1], &kPixioModes[0], &Vic16) ==
            RKG_DISP_P1TRY_BACK &&
        RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_BACK, &kPixioModes[1], &kPixioModes[0], &Vic16) == RKG_DISP_P1TRY_NONE,
        "a mode change with a pre-commit mode of the 1080p60 timing: back, then no 1080p60 retry (already tried)");

  // 核对的边界：行距 0 / 小于宽 × 4（整面算不出）、行距更大、几何算不出、空指针
  Applied = kPixioModes[1];
  R = RkgDispCalcPort1BindCheckScale(2560u, 1440u, 0u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                     &Applied, NULL, &Len, &Span, NULL);
  Check(R == RKG_DISP_BIND_SPAN && Len == 0u && Span == 0u, "stride 0: span, the window geometry fails (needs 0), len 0");
  Check(RkgDispCalcPort1BindCheckScale(2560u, 1440u, 10236u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                       &Applied, NULL, &Len, &Span, NULL) == RKG_DISP_BIND_SPAN,
        "stride 10236 (< 2560 x 4): span");
  R = RkgDispCalcPort1BindCheckScale(2560u, 1440u, 10496u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                     &Applied, NULL, &Len, &Span, NULL);
  Check(R == RKG_DISP_BIND_OK && Len == 1439u * 10496u + 10240u && Span == Len,
        "stride 10496: ok, len 15113984 (last row only width x 4), the window reads the same span with that stride");
  Bad = kPixioModes[1];
  Bad.HSyncEnd = Bad.HSyncStart;
  Check(RkgDispCalcPort1BindCheckScale(2560u, 1440u, 10240u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                       &Bad, NULL, &Len, &Span, NULL) == RKG_DISP_BIND_SPAN && Span == 0u,
        "applied hsync width 0: geometry fails, span (needs 0)");
  Bad = kPixioModes[1];
  Bad.VDisplay = 0u;
  Check(RkgDispCalcPort1BindCheckScale(2560u, 1440u, 10240u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                       &Bad, NULL, &Len, &Span, NULL) == RKG_DISP_BIND_NO_MODE,
        "applied height 0: no applied mode");
  Check(RkgDispCalcPort1BindCheckScale(2560u, 1440u, 10240u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                       NULL, NULL, &Len, &Span, NULL) == RKG_DISP_BIND_NO_MODE,
        "applied NULL: no applied mode");
  Check(RkgDispCalcPort1BindCheckScale(2560u, 1440u, 10240u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART,
                                       &Applied, NULL, NULL, NULL, NULL) == RKG_DISP_BIND_OK,
        "len and span NULL: ok");
}

// =====================================================================================================================
// DSP-HDMI-P0SW stop order：停止设备的先后与第一个口换模式失败后的处置
// =====================================================================================================================
// RkgDispStop 按 RkgDispCalcStopNext 走（dispout_core.c），RkgDispPort0SetMode 按 RkgDispCalcPort0FailAction 决定
// 写不写回（dispout_mode.c），所以这里核对的就是驱动实际的顺序。FirstPortModeset 是注册表 REG_DWORD 原值：
// 输入显式 0、1，以及非 0 的任意值 2 与 0xffffffff；未设时取缺省 1 由 D47 覆盖。另喂光标图层绑着的八种组合。

// 从起点走到 DONE，经过的步按顺序记进 Out（不含 DONE），回步数；超过 Max 步还没到 DONE 回 Max + 1。
// Cursor 是"光标图层绑着"（RKG_DISP.Pointer.Cursor.Enabled）。
static uint32_t
StopWalkC (uint32_t Fpm, uint32_t Joined, uint32_t Cursor, uint32_t *Out, uint32_t Max)
{
  uint32_t Step = RKG_DISP_STOP_STEP_BEGIN;
  uint32_t N = 0u;

  for (;;) {
    Step = RkgDispCalcStopNext(Step, Fpm, Joined, Cursor);
    if (Step == RKG_DISP_STOP_STEP_DONE) {
      return N;
    }
    if (N >= Max) {
      return Max + 1u;
    }
    Out[N++] = Step;
  }
}

// 一条模式的整数刷新率（四舍五入），与 driver 侧的 RkgDispCalcModeHz 同一算式：选中的那条要能用它自证刷新率。
uint32_t
HostModeHz (const RKG_DISP_EDID_MODE *M)
{
  uint64_t Total;

  if (M == NULL || M->HTotal == 0u || M->VTotal == 0u || M->ClockKhz == 0u) {
    return 0u;
  }
  Total = (uint64_t)M->HTotal * (uint64_t)M->VTotal;
  return (uint32_t)(((uint64_t)M->ClockKhz * 1000ull + Total / 2ull) / Total);
}

// D60：目标 1 的模式表内容与去重。Pixio 经新入口（上限 600 000）与旧入口（上限 297 000）的两份真实 EDID 模式表各过
// 一遍；去重用 RkgDispCalcPort1ReportModes（按宽高与有理数刷新率）。驱动提交时按系统 pin 的整组时序精确认模式
// （RkgDispCalcModeMatch，由 D136 核对），这里只核对表里有哪些模式。
// 按"单测要使用真实输入"：两份表都由 kEdidPixio 现场解析得到，不手写模式。
// 测试辅助函数 HostPick 按宽高与四舍五入的整数刷新率查表：1920x1080 的 60/120/50 Hz、3840x2160 的 60/50 Hz 各查到
// 对应那条；表里没有 59 Hz 的 4K，查 59 Hz 时回同宽高第一条并标"不精确"；去重把 Pixio 的首选 4K60 DTD 与 VIC 97、
// 1080p60 DTD 与 VIC 16 各并成一条。
// 同一条时序的 CTA 项（RkgDispCalcModeCtaTwin）：Pixio 挑中的 4K60 与 1080p60 详细时序各有一条同时序的
// CTA 项（VIC 97 与 16，只差两个同步极性），2560x1440@60 与 1080p120 回自身；同宽高同刷新率而消隐不同的
// 项不是同一条时序，不借；空表与越界回 Index。
void
TestPort1Pick (void)
{
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Info;
  RKG_DISP_EDID_MODE   New[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Old[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Rep[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Rep2[RKG_DISP_EDID_MAX_MODES];
  uint32_t             NNew = 0u;
  uint32_t             NOld = 0u;
  uint32_t             RepNew;
  uint32_t             RepOld;
  uint32_t             Idx;
  uint32_t             Hz;
  uint32_t             Exact;
  uint32_t             Got;
  uint32_t             I;
  uint32_t             J;
  uint32_t             Raw4k60;
  uint32_t             Rep4k60;
  uint32_t             Raw1080p60;
  uint32_t             Rep1080p60;
  uint32_t             Dups;
  uint32_t             Bad;
  uint32_t             Wire;

  Section("DSP-TOP-VIDPN port1 pick");

  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, New, RKG_DISP_EDID_MAX_MODES, &NNew) ==
            RKG_DISP_EDID_OK && NNew > 0u, "pixio via the new entry (link max 600000): %u mode(s) parsed", NNew);
  Check(EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Info, Old, RKG_DISP_EDID_MAX_MODES, &NOld) ==
            RKG_DISP_EDID_OK && NOld == 8u, "pixio via the old entry (297000 cap): %u mode(s) parsed", NOld);

  // ---- 新入口那份（含 4K60/4K50）：宽高 + 刷新率逐项挑到对应那条 ----
  Bad = 0u;
  struct { uint32_t W, H, Hz; uint32_t WantExact; uint32_t WantHz; } Cases[] = {
    { 1920u, 1080u, 60u, 1u, 60u },
    { 1920u, 1080u, 120u, 1u, 120u },
    { 1920u, 1080u, 50u, 1u, 50u },
    { 3840u, 2160u, 60u, 1u, 60u },
    { 3840u, 2160u, 50u, 1u, 50u },
    { 3840u, 2160u, 59u, 0u, 60u },   // 没有 59 Hz 的 4K：回同宽高第一条（60 Hz），标不精确
  };
  for (I = 0u; I < (uint32_t)(sizeof(Cases) / sizeof(Cases[0])); I++) {
    Idx = 0xFFFFFFFFu;
    Hz = 0u;
    Exact = 0u;
    Got = HostPick(New, NNew, Cases[I].W, Cases[I].H, Cases[I].Hz, &Idx, &Hz, &Exact);
    Check(Got == 1u && Exact == Cases[I].WantExact && Hz == Cases[I].WantHz &&
          New[Idx].HDisplay == Cases[I].W && New[Idx].VDisplay == Cases[I].H,
          "new-entry pick %ux%u@%u: found %u, exact %u (want %u), chosen refresh %u (want %u) at index %u",
          Cases[I].W, Cases[I].H, Cases[I].Hz, Got, Exact, Cases[I].WantExact, Hz, Cases[I].WantHz, Idx);
    if (!(Got == 1u && Exact == Cases[I].WantExact && Hz == Cases[I].WantHz)) {
      Bad++;
    }
  }
  Check(Bad == 0u, "all six new-entry lookups land on the matching mode, 59 hz is not taken as 60 (violations %u)", Bad);

  // ---- 要 30 Hz 而没有：回同宽高第一条，标不精确（New 表里 1080 没有 30 Hz 档）----
  Idx = 0xFFFFFFFFu;
  Hz = 0u;
  Exact = 1u;
  Got = HostPick(New, NNew, 1920u, 1080u, 30u, &Idx, &Hz, &Exact);
  Check(Got == 1u && Exact == 0u && New[Idx].HDisplay == 1920u && New[Idx].VDisplay == 1080u &&
        Hz == HostModeHz(&New[Idx]),
        "new-entry pick 1080p30 (none exists): falls back to the first 1920x1080 at index %u, refresh %u, exact 0",
        Idx, Hz);

  // ---- 系统没给刷新率（WantHz 0）：按宽高取第一条，仍算精确 ----
  Idx = 0xFFFFFFFFu;
  Hz = 0u;
  Exact = 0u;
  Got = HostPick(New, NNew, 3840u, 2160u, 0u, &Idx, &Hz, &Exact);
  Check(Got == 1u && Exact == 1u && New[Idx].HDisplay == 3840u && New[Idx].VDisplay == 2160u,
        "new-entry pick 4k with no refresh requested: first 3840x2160 at index %u, exact 1", Idx);

  // ---- 旧入口那份（≤ 297 MHz，无 4K60/4K50）：1080 的 60/120/50 各挑到，4K60 挑不到 ----
  Bad = 0u;
  for (I = 0u; I < 3u; I++) {
    uint32_t WantHzs[3] = { 60u, 120u, 50u };

    Idx = 0xFFFFFFFFu;
    Hz = 0u;
    Exact = 0u;
    Got = HostPick(Old, NOld, 1920u, 1080u, WantHzs[I], &Idx, &Hz, &Exact);
    Check(Got == 1u && Exact == 1u && Hz == WantHzs[I] && Old[Idx].HDisplay == 1920u && Old[Idx].VDisplay == 1080u,
          "old-entry pick 1080p%u: found %u exact %u, chosen refresh %u", WantHzs[I], Got, Exact, Hz);
    if (!(Got == 1u && Exact == 1u && Hz == WantHzs[I])) {
      Bad++;
    }
  }
  Check(Bad == 0u, "old-entry 1080p60/120/50 each pick their own mode (violations %u)", Bad);
  Idx = 0xFFFFFFFFu;
  Hz = 0u;
  Exact = 0u;
  Got = HostPick(Old, NOld, 3840u, 2160u, 60u, &Idx, &Hz, &Exact);
  Check(Got == 0u, "old-entry pick 4k60: not found (594 mhz is above the 297 mhz old cap), found %u", Got);
  Idx = 0xFFFFFFFFu;
  Hz = 0u;
  Exact = 0u;
  Got = HostPick(Old, NOld, 1920u, 1080u, 59u, &Idx, &Hz, &Exact);
  Check(Got == 1u && Exact == 0u && Hz == 60u, "old-entry lookup 1080p59: no 59 hz mode, not taken as 60 (first 1080p "
        "is %u hz, exact 0)", Hz);

  // ---- 参数与出参可空：Modes 空 / Count 0 / 宽高 0 回 0；出参传 NULL 不崩 ----
  Bad = 0u;
  Bad += (HostPick(NULL, 4u, 1920u, 1080u, 60u, &Idx, &Hz, &Exact) == 0u) ? 0u : 1u;
  Bad += (HostPick(New, 0u, 1920u, 1080u, 60u, &Idx, &Hz, &Exact) == 0u) ? 0u : 1u;
  Bad += (HostPick(New, NNew, 0u, 1080u, 60u, &Idx, &Hz, &Exact) == 0u) ? 0u : 1u;
  Bad += (HostPick(New, NNew, 1920u, 0u, 60u, &Idx, &Hz, &Exact) == 0u) ? 0u : 1u;
  Bad += (HostPick(New, NNew, 9999u, 9999u, 60u, &Idx, &Hz, &Exact) == 0u) ? 0u : 1u;
  Bad += (HostPick(New, NNew, 1920u, 1080u, 60u, NULL, NULL, NULL) == 1u) ? 0u : 1u;
  Check(Bad == 0u, "pick rejects null/zero inputs and a size with no mode; all-null out params still return found "
        "(violations %u)", Bad);

  // ---- 去重：新入口那份把 4K60 的 DTD 与 VIC 97 并成一条，旧入口那份把 1080p60 的 DTD 与 VIC 16 并成一条 ----
  Raw4k60 = 0u;
  for (I = 0u; I < NNew; I++) {
    if (New[I].HDisplay == 3840u && New[I].VDisplay == 2160u && HostModeHz(&New[I]) == 60u) {
      Raw4k60++;
    }
  }
  RepNew = RkgDispCalcPort1ReportModes(New, NNew, Rep, RKG_DISP_EDID_MAX_MODES);
  Rep4k60 = 0u;
  for (I = 0u; I < RepNew; I++) {
    if (Rep[I].HDisplay == 3840u && Rep[I].VDisplay == 2160u && HostModeHz(&Rep[I]) == 60u) {
      Rep4k60++;
    }
  }
  Check(Raw4k60 >= 2u && Rep4k60 == 1u, "new-entry dedup 4k60: %u raw (dtd + vic 97), %u reported after dedup",
        Raw4k60, Rep4k60);

  Raw1080p60 = 0u;
  for (I = 0u; I < NOld; I++) {
    if (Old[I].HDisplay == 1920u && Old[I].VDisplay == 1080u && HostModeHz(&Old[I]) == 60u) {
      Raw1080p60++;
    }
  }
  RepOld = RkgDispCalcPort1ReportModes(Old, NOld, Rep2, RKG_DISP_EDID_MAX_MODES);
  Rep1080p60 = 0u;
  for (I = 0u; I < RepOld; I++) {
    if (Rep2[I].HDisplay == 1920u && Rep2[I].VDisplay == 1080u && HostModeHz(&Rep2[I]) == 60u) {
      Rep1080p60++;
    }
  }
  Check(Raw1080p60 >= 2u && Rep1080p60 == 1u, "old-entry dedup 1080p60: %u raw (dtd + vic 16), %u reported",
        Raw1080p60, Rep1080p60);
  Check(RepNew < NNew && RepOld < NOld, "dedup drops at least one duplicate on both real tables (new %u->%u, old "
        "%u->%u)", NNew, RepNew, NOld, RepOld);

  // ---- 去重结果：首选仍是第一条、顺序是原表的子序列、没有 (宽高, 刷新率) 重复 ----
  Check(RepNew >= 1u && Rep[0].HDisplay == New[0].HDisplay && Rep[0].VDisplay == New[0].VDisplay &&
        HostModeHz(&Rep[0]) == HostModeHz(&New[0]),
        "new-entry dedup keeps the preferred mode first (3840x2160@%u)", HostModeHz(&Rep[0]));
  Dups = 0u;
  for (I = 0u; I < RepNew; I++) {
    for (J = I + 1u; J < RepNew; J++) {
      if (Rep[I].HDisplay == Rep[J].HDisplay && Rep[I].VDisplay == Rep[J].VDisplay &&
          HostModeHz(&Rep[I]) == HostModeHz(&Rep[J])) {
        Dups++;
      }
    }
  }
  Check(Dups == 0u, "the deduped report list has no two entries sharing size and refresh (duplicates %u)", Dups);

  // 去重是原表的保序子序列：逐条能在原表里按序找到同一项。
  Bad = 0u;
  J = 0u;
  for (I = 0u; I < RepNew; I++) {
    while (J < NNew && !(New[J].HDisplay == Rep[I].HDisplay && New[J].VDisplay == Rep[I].VDisplay &&
                         New[J].ClockKhz == Rep[I].ClockKhz && New[J].HTotal == Rep[I].HTotal)) {
      J++;
    }
    if (J >= NNew) {
      Bad++;
      break;
    }
    J++;
  }
  Check(Bad == 0u, "the deduped list is an order-preserving subsequence of the raw table (violations %u)", Bad);

  // ---- 解析 + 报告去重：Pixio 的 1080p60 有 DTD 与 VIC 16 两条，去重留下 DTD 时把 VIC 16 并入保留项 ----
  // 目标模式集按去重表的 VIC 调 RkgDispCalcWireFormat，1080p60 的 4:2:0 一组应报 8/10/12 位（0x0e）。
  Bad = 0u;
  Wire = 0u;
  for (I = 0u; I < RepNew; I++) {
    if (Rep[I].HDisplay == 1920u && Rep[I].VDisplay == 1080u && HostModeHz(&Rep[I]) == 60u) {
      Bad += (Rep[I].Vic == 16u) ? 0u : 1u;
      Wire = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Info, Rep[I].ClockKhz, Rep[I].Vic, 1u);
    }
  }
  Check(Bad == 0u && Wire != 0u && RKG_DISP_WIRE_GROUP(Wire, RKG_DISP_WIRE_SHIFT_Y420) == 0x06u,
        "pixio 1080p60 after parse + dedup: vic 16 is carried by the kept dtd, yuv420 0x06 (8/10 bit) (got 0x%02x)",
        RKG_DISP_WIRE_GROUP(Wire, RKG_DISP_WIRE_SHIFT_Y420));

  // ---- 去重的边界：空输入、空出参、Max 为 0、Max 为 1 ----
  Check(RkgDispCalcPort1ReportModes(New, NNew, NULL, RKG_DISP_EDID_MAX_MODES) == 0u &&
        RkgDispCalcPort1ReportModes(New, 0u, Rep, RKG_DISP_EDID_MAX_MODES) == 0u &&
        RkgDispCalcPort1ReportModes(NULL, 4u, Rep, RKG_DISP_EDID_MAX_MODES) == 0u &&
        RkgDispCalcPort1ReportModes(New, NNew, Rep, 0u) == 0u,
        "dedup: null out / zero count / null in / max 0 all return 0");
  RepNew = RkgDispCalcPort1ReportModes(New, NNew, Rep, 1u);
  Check(RepNew == 1u && Rep[0].HDisplay == New[0].HDisplay, "dedup room for one: only the first mode is written");

  // ---- 同一条时序的 CTA 项（RkgDispCalcModeCtaTwin）：按第二个口建表的同一条流水线现算 Pixio 的表
  //（上限 600 000、Y420 开、逐条算锁相环、1080p60 兜底）。开发板实测这份 EDID 建出 12 条（12 pll-usable），
  // 第 0 条是首选 4K60 详细时序（vic 0、行正场负），同一时序的 VIC 97 项（行场都正）排在其后：Commit 挑中
  // 详细时序时改点亮 CTA 项，AVI 的 VIC 与线路上的时序才一致（Linux 与 EDK2 按完整时序匹配 VIC）。
  {
    RKG_DISP_EDID_MODE  Parsed[RKG_DISP_EDID_MAX_MODES];
    RKG_DISP_EDID_MODE  Fallback;
    RKG_DISP_EDID_MODE  Tbl[RKG_DISP_EDID_MAX_MODES];
    RKG_DISP_EDID_MODE  Mod[RKG_DISP_EDID_MAX_MODES + 1u];
    RKG_DISP_EDID_LIMITS LimY420;
    RKG_DISP_EDID_INFO  InfoY420;
    uint32_t            PllOk[RKG_DISP_EDID_MAX_MODES];
    uint32_t            Count = 0u;
    uint32_t            NTbl = 0u;
    uint32_t            DtdIdx;
    uint32_t            TwinIdx;
    uint32_t            Vic97Idx = 0u;

    LimY420.MaxClockKhz = 600000u;
    LimY420.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
    LimY420.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
    LimY420.UseLinkMax = 1u;
    LimY420.Y420 = 1u;
    Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &LimY420, &InfoY420, Parsed,
                             RKG_DISP_EDID_MAX_MODES, &Count) == RKG_DISP_EDID_OK && Count > 0u,
          "pixio y420 entry: %u mode(s) parsed", Count);
    for (I = 0u; I < Count; I++) {
      RKG_DISP_PHY_ROPLL C;

      PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
    }
    Check(RkgDispEdidModeFromVic(16u, &Fallback) != 0u, "cta 1080p60 fallback is available");
    NTbl = RkgDispCalcPort1Modes(Parsed, PllOk, Count, &Fallback, Tbl, RKG_DISP_EDID_MAX_MODES);
    Check(NTbl == 12u, "pixio port1 table with y420: %u mode(s) (board: 12 from edid, 12 pll-usable)", NTbl);
    Check(Tbl[0].Vic == 0u && Tbl[0].HSyncPositive == 1u && Tbl[0].VSyncPositive == 0u &&
          Tbl[0].ClockKhz == 594000u,
          "entry 0 is the preferred 4k60 dtd (vic 0, sync +/-, 594 mhz): got vic %u h%c v%c",
          Tbl[0].Vic, (Tbl[0].HSyncPositive != 0u) ? '+' : '-', (Tbl[0].VSyncPositive != 0u) ? '+' : '-');

    // 3840×2160@60：挑中第 0 条详细时序，同一时序的 CTA 项是 VIC 97（九项时序相同，只差两个同步极性）。
    Got = HostPick(Tbl, NTbl, 3840u, 2160u, 60u, &DtdIdx, &Hz, &Exact);
    Check(Got == 1u && DtdIdx == 0u, "pick 4k60 lands on the dtd at index %u", DtdIdx);
    TwinIdx = RkgDispCalcModeCtaTwin(Tbl, NTbl, DtdIdx);
    Check(TwinIdx != DtdIdx && TwinIdx < NTbl && Tbl[TwinIdx].Vic == 97u &&
          Tbl[TwinIdx].HSyncPositive == 1u && Tbl[TwinIdx].VSyncPositive == 1u,
          "4k60 cta twin is entry %u with vic 97 (sync +/+)", TwinIdx);
    Vic97Idx = TwinIdx;
    Check(Tbl[TwinIdx].ClockKhz == Tbl[DtdIdx].ClockKhz && Tbl[TwinIdx].HDisplay == Tbl[DtdIdx].HDisplay &&
          Tbl[TwinIdx].HSyncStart == Tbl[DtdIdx].HSyncStart && Tbl[TwinIdx].HSyncEnd == Tbl[DtdIdx].HSyncEnd &&
          Tbl[TwinIdx].HTotal == Tbl[DtdIdx].HTotal && Tbl[TwinIdx].VDisplay == Tbl[DtdIdx].VDisplay &&
          Tbl[TwinIdx].VSyncStart == Tbl[DtdIdx].VSyncStart && Tbl[TwinIdx].VSyncEnd == Tbl[DtdIdx].VSyncEnd &&
          Tbl[TwinIdx].VTotal == Tbl[DtdIdx].VTotal,
          "4k60 twin matches the dtd in all nine timing items (clock, active, fronts, widths, totals)");

    // 1920×1080@60：挑中基本块的第二条详细时序（vic 0、行正场负），CTA 项是 VIC 16。板上开机与热插拔直接按
    // VIC 16 点亮，系统换回 1080p60 时走的才是挑选，改后同样点亮 VIC 16。
    Got = HostPick(Tbl, NTbl, 1920u, 1080u, 60u, &DtdIdx, &Hz, &Exact);
    Check(Got == 1u && Tbl[DtdIdx].Vic == 0u, "pick 1080p60 lands on the dtd (vic 0) at index %u", DtdIdx);
    TwinIdx = RkgDispCalcModeCtaTwin(Tbl, NTbl, DtdIdx);
    Check(TwinIdx != DtdIdx && Tbl[TwinIdx].Vic == 16u, "1080p60 cta twin is entry %u with vic 16", TwinIdx);

    // 2560×1440@60 与 1920×1080@120：一条是 CTA 块的详细时序（没有同时序的 CTA 项），一条自带 VIC 63，
    // 都回自身，不挪。
    Got = HostPick(Tbl, NTbl, 2560u, 1440u, 60u, &DtdIdx, &Hz, &Exact);
    Check(Got == 1u && Tbl[DtdIdx].Vic == 0u, "pick 1440p60 lands on the cta-block dtd (vic 0) at index %u", DtdIdx);
    TwinIdx = RkgDispCalcModeCtaTwin(Tbl, NTbl, DtdIdx);
    Check(TwinIdx == DtdIdx, "1440p60 has no same-timing cta entry: the twin is the entry itself (%u)", TwinIdx);
    Got = HostPick(Tbl, NTbl, 1920u, 1080u, 120u, &DtdIdx, &Hz, &Exact);
    Check(Got == 1u && Tbl[DtdIdx].Vic == 63u, "pick 1080p120 lands on vic 63 at index %u", DtdIdx);
    TwinIdx = RkgDispCalcModeCtaTwin(Tbl, NTbl, DtdIdx);
    Check(TwinIdx == DtdIdx, "1080p120 already has a cta vic: the twin is the entry itself (%u)", TwinIdx);

    // 同宽高同刷新率而消隐不同的项（CVT-RB 一类，VIC 97 的时序把 HTotal 改一位）不是同一条时序：放在
    // 详细时序之前与之后各排一次，CTA 项都不借它。
    memcpy(Mod, Tbl, NTbl * sizeof(RKG_DISP_EDID_MODE));
    Mod[NTbl] = Tbl[Vic97Idx];                   // 先放在表尾：挑中的详细时序之后
    Mod[NTbl].HTotal = (uint16_t)(Tbl[Vic97Idx].HTotal + 1u);
    Got = HostPick(Mod, NTbl + 1u, 3840u, 2160u, 60u, &DtdIdx, &Hz, &Exact);
    Check(Got == 1u && DtdIdx == 0u, "4k60 with a cvt-style tail: the dtd is still picked at index %u", DtdIdx);
    TwinIdx = RkgDispCalcModeCtaTwin(Mod, NTbl + 1u, DtdIdx);
    Check(TwinIdx != DtdIdx && Mod[TwinIdx].Vic == 97u && Mod[TwinIdx].HTotal == Mod[DtdIdx].HTotal,
          "the cvt-style tail (different htotal) is not borrowed: the twin stays entry %u (vic 97)", TwinIdx);
    memcpy(Mod + 1u, Tbl, NTbl * sizeof(RKG_DISP_EDID_MODE));
    Mod[0] = Tbl[0];                             // 再放在表头：消隐不同、vic 0 的近邻排第 0
    Mod[0].HTotal = (uint16_t)(Tbl[0].HTotal + 1u);
    Got = HostPick(Mod, NTbl + 1u, 3840u, 2160u, 60u, &DtdIdx, &Hz, &Exact);
    Check(Got == 1u && DtdIdx == 0u, "4k60 with a cvt-style head: the head (vic 0) is picked at index %u", DtdIdx);
    TwinIdx = RkgDispCalcModeCtaTwin(Mod, NTbl + 1u, DtdIdx);
    Check(TwinIdx == DtdIdx,
          "the cvt-style head (vic 0, different htotal) is not a twin: the entry itself stays lit (%u)", TwinIdx);

    // 边界：Modes 空、Count 0、Index 越界（等于 Count 与更大）都回 Index。
    Check(RkgDispCalcModeCtaTwin(NULL, 4u, 0u) == 0u && RkgDispCalcModeCtaTwin(Tbl, 0u, 0u) == 0u &&
          RkgDispCalcModeCtaTwin(Tbl, NTbl, NTbl) == NTbl &&
          RkgDispCalcModeCtaTwin(Tbl, NTbl, NTbl + 5u) == NTbl + 5u,
          "cta twin boundaries: null modes / zero count / index == count / index beyond count all return index");
  }
}

// =====================================================================================================================
// DSP-HDMI-CLONE clone vidpn：复制源的源模式集（开发板两份表）、主路径与复制旋转核对
// =====================================================================================================================
// 两张目标模式表用开发板实测的两份 EDID 原文分别解析建表（出处同 D77）：Linkr 256 字节（不声明 SCDC，
// 链路上限 340 000 kHz）、Pixio 384 字节（声明 SCDC，链路上限 600 000 kHz）。表先按（宽高、有理数刷新率）
// 去重——驱动里 RkgDispTargetModeTable 在建源模式集之前做的同一步。两台的表都有 1920×1080，源模式集首条断言为
// 1920×1080。主路径与复制旋转按构造输入钉值。
void
TestCloneVidPn (void)
{
  RKG_DISP_EDID_INFO  Info;
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_MODE  Px[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Lk[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Rep[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Fallback;
  RKG_DISP_PHY_ROPLL  Cfg;
  RKG_DISP_MODE_DESC  A[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC  B[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC  Out[RKG_DISP_EDID_MAX_MODES];
  uint32_t            PxOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t            LkOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t            Imp[2];
  uint32_t            Tgt[2];
  uint32_t            NPx;
  uint32_t            NLk;
  uint32_t            NA;
  uint32_t            NB;
  uint32_t            N;
  uint32_t            Want;
  uint32_t            i;
  uint32_t            j;
  uint32_t            Bad;

  Section("DSP-HDMI-CLONE clone vidpn");

  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Check(RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Lk, RKG_DISP_EDID_MAX_MODES, &NLk) ==
            RKG_DISP_EDID_OK && NLk != 0u && Info.LinkMaxKhz == 340000u,
        "linkr (target 0, board edid): parses to %u mode(s), link maximum 340000 khz", NLk);
  for (i = 0u; i < NLk; i++) {
    LkOk[i] = RkgDispHdptxRopllFromPixelClock(Lk[i].ClockKhz, &Cfg);
  }
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Px, RKG_DISP_EDID_MAX_MODES, &NPx) ==
            RKG_DISP_EDID_OK && NPx != 0u && Info.LinkMaxKhz == 600000u,
        "pixio (target 1, board edid): parses to %u mode(s), link maximum 600000 khz", NPx);
  for (i = 0u; i < NPx; i++) {
    PxOk[i] = RkgDispHdptxRopllFromPixelClock(Px[i].ClockKhz, &Cfg);
  }

  Fallback = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  N = RkgDispCalcPort1Modes(Lk, LkOk, NLk, &Fallback, Rep, RKG_DISP_EDID_MAX_MODES);
  NA = RkgDispCalcPort1ReportModes(Rep, N, Rep, RKG_DISP_EDID_MAX_MODES);   // 就地去重（与驱动的枚举同一步）
  for (i = 0u; i < NA; i++) {
    A[i].Width = Rep[i].HDisplay;
    A[i].Height = Rep[i].VDisplay;
    A[i].Pitch = Rep[i].HDisplay * 4u;
    A[i].Format = RKG_DISP_FMT_A8R8G8B8;
  }
  N = RkgDispCalcPort1Modes(Px, PxOk, NPx, &Fallback, Rep, RKG_DISP_EDID_MAX_MODES);
  NB = RkgDispCalcPort1ReportModes(Rep, N, Rep, RKG_DISP_EDID_MAX_MODES);
  for (i = 0u; i < NB; i++) {
    B[i].Width = Rep[i].HDisplay;
    B[i].Height = Rep[i].VDisplay;
    B[i].Pitch = Rep[i].HDisplay * 4u;
    B[i].Format = RKG_DISP_FMT_A8R8G8B8;
  }
  Check(A[0].Width == 1920u && A[0].Height == 1080u, "linkr's deduped table starts with 1920x1080 (its preferred)");
  Check(NB != 0u, "pixio's deduped table has %u mode(s)", NB);

  // ---- 复制源的源模式集（驱动用的 RkgDispCalcCloneSrcModesPinned）：两张开发板表都没 pin、两条路径缩放未定 ----
  N = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_WIN_ESMART, 254u, 254u,
                                     0u, 0u, 0u, 0u, Out, (uint32_t)(sizeof(Out) / sizeof(Out[0])), NULL, 0u, NULL);
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    if (RkgDispCalcPathSideFits(RKG_DISP_SCALE_WIN_ESMART, 254u, 1u, Out[i].Width, Out[i].Height, A, NA, 0u, 0u) !=
            RKG_DISP_SCALE_OK ||
        RkgDispCalcPathSideFits(RKG_DISP_SCALE_WIN_ESMART, 254u, 1u, Out[i].Width, Out[i].Height, B, NB, 0u, 0u) !=
            RKG_DISP_SCALE_OK ||
        (Out[i].Width == 3840u && Out[i].Height == 2160u)) {
      Bad++;
    }
  }
  Check(N != 0u && Out[0].Width == 1920u && Out[0].Height == 1080u && Bad == 0u,
        "board tables, nothing pinned: %u clone source size(s), first 1920x1080, each feasible on both targets, no 4k "
        "(violations %u)", N, Bad);
  // 两条路径都已 pin 缩放为 Identity：源尺寸要在两张表里都有同宽高的一条（两张表的交集）。
  N = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_WIN_ESMART,
                                     RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_IDENTITY, 0u, 0u, 0u, 0u, Out,
                                     (uint32_t)(sizeof(Out) / sizeof(Out[0])), NULL, 0u, NULL);
  {
    uint32_t BoundW = 0u;
    uint32_t BoundH = 0u;

    (void)RkgDispCalcCloneSrcBound(A, NA, B, NB, &BoundW, &BoundH);
    Want = 0u;
    for (i = 0u; i < NA; i++) {
      for (j = 0u; j < NB; j++) {
        if (A[i].Width == B[j].Width && A[i].Height == B[j].Height && A[i].Width <= BoundW && A[i].Height <= BoundH) {
          uint32_t k;

          for (k = 0u; k < i; k++) {             // 表按（宽高、刷新率）去重，同宽高只数一次
            if (A[k].Width == A[i].Width && A[k].Height == A[i].Height) {
              break;
            }
          }
          Want += (k == i) ? 1u : 0u;
          break;
        }
      }
    }
    Check(N == Want && N != 0u && Out[0].Width == 1920u && Out[0].Height == 1080u,
          "board tables, both paths pinned to identity: %u size(s) = the sizes both tables have within the common "
          "bound %ux%u (brute force %u)", N, BoundW, BoundH, Want);
  }

  // ---- 主路径：ImportanceOrdinal 最小，相同时目标号小 ----
  Imp[0] = 1u;
  Imp[1] = 2u;
  Tgt[0] = 0u;
  Tgt[1] = 1u;
  Check(RkgDispCalcPrimaryTarget(Imp, Tgt, 2u) == 0u, "importance 1/2: the primary target is 0");
  Imp[0] = 2u;
  Imp[1] = 1u;
  Check(RkgDispCalcPrimaryTarget(Imp, Tgt, 2u) == 1u, "importance 2/1: the primary target is 1");
  Imp[0] = 1u;
  Imp[1] = 1u;
  Check(RkgDispCalcPrimaryTarget(Imp, Tgt, 2u) == 0u, "importance 1/1: the tie goes to the smaller target id (0)");
  Tgt[0] = 1u;
  Tgt[1] = 0u;
  Check(RkgDispCalcPrimaryTarget(Imp, Tgt, 2u) == 0u,
        "importance 1/1 with targets 1/0 in this order: still 0 (target id, not list order)");
  Check(RkgDispCalcPrimaryTarget(Imp, Tgt, 0u) == 0xFFu && RkgDispCalcPrimaryTarget(NULL, Tgt, 2u) == 0xFFu,
        "no paths or a null importance array: FEED_NONE (0xFF), the refresh rate falls back to the old lookup");
  // 目标 2（DP）：源只接目标 2 时主路径目标是 2（刷新率按目标 2 的生效模式报）；与 HDMI 目标复制时照常按
  // ImportanceOrdinal 取、相同时取目标号小的；目标 3 与 0xffffffff 跳过。
  {
    uint32_t I3[3] = { 1u, 1u, 1u };
    uint32_t T3[3] = { 2u, 0u, 0u };

    Check(RkgDispCalcPrimaryTarget(I3, T3, 1u) == 2u, "source on target 2 only: the primary target is 2");
    T3[1] = 3u;
    T3[2] = 0xFFFFFFFFu;
    Check(RkgDispCalcPrimaryTarget(I3, T3, 3u) == 2u,
          "target 2 next to target 3 and 0xffffffff: the out-of-range paths are skipped, 2");
    I3[0] = 2u;
    T3[1] = 1u;
    Check(RkgDispCalcPrimaryTarget(I3, T3, 2u) == 1u,
          "clone 2/1 with importance 2/1: the primary target is 1 (importance first)");
    I3[0] = 1u;
    T3[1] = 0u;
    T3[2] = 1u;
    Check(RkgDispCalcPrimaryTarget(I3, T3, 3u) == 0u,
          "clone 2/0/1 with equal importance: the tie goes to the smaller target id (0)");
  }

  // ---- 复制旋转：两条都已 pin 时必须相同，任一条还没 pin（0/254/255）都接受 ----
  Check(RkgDispCalcCloneRotCheck(1u, 1u) == 1u && RkgDispCalcCloneRotCheck(2u, 2u) == 1u,
        "both pinned to the same rotation: accepted");
  Check(RkgDispCalcCloneRotCheck(1u, 2u) == 0u && RkgDispCalcCloneRotCheck(2u, 3u) == 0u &&
            RkgDispCalcCloneRotCheck(4u, 1u) == 0u,
        "both pinned to different rotations: rejected (the is supported caller counts the reason)");
  Check(RkgDispCalcCloneRotCheck(0u, 2u) == 1u && RkgDispCalcCloneRotCheck(2u, 254u) == 1u &&
            RkgDispCalcCloneRotCheck(255u, 3u) == 1u && RkgDispCalcCloneRotCheck(0u, 255u) == 1u,
        "either rotation unpinned (0/254/255): accepted");
}

// 光标没绑时的顺序（四种组合）。
uint32_t
StopWalk (uint32_t Fpm, uint32_t Joined, uint32_t *Out, uint32_t Max)
{
  return StopWalkC(Fpm, Joined, 0u, Out, Max);
}

// 某一步在走过的序列里的位置；没有回 0xFFFFFFFF。
static uint32_t
StopIndex (const uint32_t *Seq, uint32_t N, uint32_t Step)
{
  uint32_t i;

  for (i = 0u; i < N; i++) {
    if (Seq[i] == Step) {
      return i;
    }
  }
  return 0xFFFFFFFFu;
}

void
TestStopOrder (void)
{
  static const uint32_t kFpm[] = { 0u, 1u, 2u, 0xFFFFFFFFu };
  uint32_t              Seq[8];
  uint32_t              N;
  uint32_t              Bad;
  uint32_t              i;
  uint32_t              j;
  uint32_t              s;

  Section("DSP-HDMI-P0SW stop order");

  // ---- 四种组合的完整顺序 ----
  N = StopWalk(1u, 1u, Seq, 8u);
  Check(N == 5u && Seq[0] == RKG_DISP_STOP_STEP_HPD && Seq[1] == RKG_DISP_STOP_STEP_RETRY &&
        Seq[2] == RKG_DISP_STOP_STEP_GAMMA && Seq[3] == RKG_DISP_STOP_STEP_RESTORE &&
        Seq[4] == RKG_DISP_STOP_STEP_HANDOVER,
        "FirstPortModeset 1, retry thread joined: hpd stop -> retry stop -> gamma off -> restore -> handover (%u steps)", N);
  N = StopWalk(0u, 1u, Seq, 8u);
  Check(N == 4u && Seq[0] == RKG_DISP_STOP_STEP_HPD && Seq[1] == RKG_DISP_STOP_STEP_RETRY &&
        Seq[2] == RKG_DISP_STOP_STEP_GAMMA && Seq[3] == RKG_DISP_STOP_STEP_HANDOVER,
        "FirstPortModeset 0 (registry): same order without the restore (%u steps)", N);
  N = StopWalk(1u, 0u, Seq, 8u);
  Check(N == 4u && Seq[0] == RKG_DISP_STOP_STEP_HPD && Seq[1] == RKG_DISP_STOP_STEP_RETRY &&
        Seq[2] == RKG_DISP_STOP_STEP_GAMMA && Seq[3] == RKG_DISP_STOP_STEP_HANDOVER,
        "retry thread not joined: the restore is skipped, the gamma tables are still closed, the handover runs (%u steps)",
        N);
  N = StopWalk(0u, 0u, Seq, 8u);
  Check(N == 4u && StopIndex(Seq, N, RKG_DISP_STOP_STEP_RESTORE) == 0xFFFFFFFFu,
        "FirstPortModeset 0 and not joined: no restore (%u steps)", N);

  // ---- 注册表原值：非 0 都算开 ----
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kFpm) / sizeof(kFpm[0])); i++) {
    N = StopWalk(kFpm[i], 1u, Seq, 8u);
    if ((StopIndex(Seq, N, RKG_DISP_STOP_STEP_RESTORE) != 0xFFFFFFFFu) != (kFpm[i] != 0u)) {
      Bad++;
    }
  }
  Check(Bad == 0u, "FirstPortModeset 0 / 1 / 2 / 0xffffffff: restore only for the non-zero values (wrong %u)", Bad);

  // ---- 每种组合都满足：线程先停、关表在写回与交还之前、写回在两个线程之后、交还最后 ----
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kFpm) / sizeof(kFpm[0])); i++) {
    for (j = 0u; j < 2u; j++) {
      uint32_t Restore;

      N = StopWalk(kFpm[i], j, Seq, 8u);
      Restore = StopIndex(Seq, N, RKG_DISP_STOP_STEP_RESTORE);
      if (N < 4u || N > 5u || Seq[0] != RKG_DISP_STOP_STEP_HPD || Seq[1] != RKG_DISP_STOP_STEP_RETRY ||
          Seq[2] != RKG_DISP_STOP_STEP_GAMMA || Seq[N - 1u] != RKG_DISP_STOP_STEP_HANDOVER ||
          (Restore != 0xFFFFFFFFu && Restore != 3u) ||
          StopIndex(Seq, N, RKG_DISP_STOP_STEP_HPD) != 0u || StopIndex(Seq, N, RKG_DISP_STOP_STEP_HANDOVER) != N - 1u) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u, "all 8 combinations: hpd first, retry second, gamma off third (before the write back and the "
        "handover), restore (if any) fourth, handover last, each once (wrong %u)", Bad);

  // ---- 光标图层绑着时多一步解绑，在两条线程之后、关表与整组写回之前；重写回线程没等到也解绑 ----
  N = StopWalkC(1u, 1u, 1u, Seq, 8u);
  Check(N == 6u && Seq[0] == RKG_DISP_STOP_STEP_HPD && Seq[1] == RKG_DISP_STOP_STEP_RETRY &&
        Seq[2] == RKG_DISP_STOP_STEP_CURSOR && Seq[3] == RKG_DISP_STOP_STEP_GAMMA &&
        Seq[4] == RKG_DISP_STOP_STEP_RESTORE && Seq[5] == RKG_DISP_STOP_STEP_HANDOVER,
        "cursor bound, FirstPortModeset 1, joined: hpd -> retry -> cursor unbind -> gamma off -> restore -> handover "
        "(%u steps)", N);
  N = StopWalkC(0u, 1u, 1u, Seq, 8u);
  Check(N == 5u && Seq[2] == RKG_DISP_STOP_STEP_CURSOR && Seq[3] == RKG_DISP_STOP_STEP_GAMMA &&
        Seq[4] == RKG_DISP_STOP_STEP_HANDOVER,
        "cursor bound, FirstPortModeset 0 (HwCursor alone): the cursor is unbound, no full restore (%u steps)", N);
  N = StopWalkC(1u, 0u, 1u, Seq, 8u);
  Check(N == 5u && Seq[2] == RKG_DISP_STOP_STEP_CURSOR && Seq[3] == RKG_DISP_STOP_STEP_GAMMA &&
        Seq[4] == RKG_DISP_STOP_STEP_HANDOVER,
        "cursor bound, retry thread not joined: the cursor is still unbound (it writes the snapshot values the thread "
        "would write), the full restore is skipped (%u steps)", N);
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kFpm) / sizeof(kFpm[0])); i++) {
    for (j = 0u; j < 2u; j++) {
      uint32_t Seq0[8];
      uint32_t N0 = StopWalkC(kFpm[i], j, 0u, Seq0, 8u);
      uint32_t Cur;

      N = StopWalkC(kFpm[i], j, 1u, Seq, 8u);
      Cur = StopIndex(Seq, N, RKG_DISP_STOP_STEP_CURSOR);
      // 与不绑光标的序列比：只多出光标那一步，排在第 3 位，其余各步的先后不变
      if (N != N0 + 1u || Cur != 2u || StopIndex(Seq0, N0, RKG_DISP_STOP_STEP_CURSOR) != 0xFFFFFFFFu ||
          StopIndex(Seq, N, RKG_DISP_STOP_STEP_RESTORE) != ((StopIndex(Seq0, N0, RKG_DISP_STOP_STEP_RESTORE) ==
                                                             0xFFFFFFFFu) ? 0xFFFFFFFFu : 4u) ||
          StopIndex(Seq, N, RKG_DISP_STOP_STEP_GAMMA) != 3u || Seq[N - 1u] != RKG_DISP_STOP_STEP_HANDOVER) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u, "all 8 combinations with the cursor bound: exactly one extra step, the cursor unbind third, after "
        "both threads and before the gamma tables are closed; without the cursor there is no such step (wrong %u)", Bad);
  Check(RkgDispCalcStopNext(RKG_DISP_STOP_STEP_RETRY, 1u, 1u, 0xFFFFFFFFu) == RKG_DISP_STOP_STEP_CURSOR &&
        RkgDispCalcStopNext(RKG_DISP_STOP_STEP_CURSOR, 1u, 1u, 1u) == RKG_DISP_STOP_STEP_GAMMA &&
        RkgDispCalcStopNext(RKG_DISP_STOP_STEP_GAMMA, 1u, 1u, 1u) == RKG_DISP_STOP_STEP_RESTORE &&
        RkgDispCalcStopNext(RKG_DISP_STOP_STEP_GAMMA, 0u, 1u, 1u) == RKG_DISP_STOP_STEP_HANDOVER,
        "any non-zero cursor flag counts as bound; after the cursor step come the gamma tables, then the restore or the "
        "handover");

  // ---- 走完就停：DONE 与不认识的步号都回 DONE，不会重做前面的步 ----
  Check(RkgDispCalcStopNext(RKG_DISP_STOP_STEP_HANDOVER, 1u, 1u, 1u) == RKG_DISP_STOP_STEP_DONE &&
        RkgDispCalcStopNext(RKG_DISP_STOP_STEP_DONE, 1u, 1u, 1u) == RKG_DISP_STOP_STEP_DONE &&
        RkgDispCalcStopNext(99u, 1u, 1u, 0u) == RKG_DISP_STOP_STEP_DONE &&
        RkgDispCalcStopNext(0xFFFFFFFFu, 0u, 0u, 1u) == RKG_DISP_STOP_STEP_DONE,
        "after the handover, at done and for unknown step numbers the next step is done");

  // ---- 停止路径两段等待的合并：avmute 50 ms 里扣掉写入之后已经过去的时间 ----
  // 开发板实测：avmute set 在 48486.441460；第一个口的写回窗口是 48486.553013 到 48486.743140（约 190 ms，
  // 含 100 ms 扰码稳定）。到结算时早已超过 50 ms，因此不用再等。60 Hz 一帧约 16.7 ms 是设想值，对照要等 34 ms。
  // 这里只核对 Settle 用的纯函数；两段的生产入口（Mute/OffFinish、Destroy）与等待重叠由 test/kshim/test_kmd_disp.c 跑。
  Check(RkgDispCalcAvmuteSettleMs(0ull, 50u) == 50u &&
        RkgDispCalcAvmuteSettleMs(100000ull, 50u) == 40u &&
        RkgDispCalcAvmuteSettleMs(167000ull, 50u) == 34u &&
        RkgDispCalcAvmuteSettleMs(499999ull, 50u) == 1u &&
        RkgDispCalcAvmuteSettleMs(500000ull, 50u) == 0u &&
        RkgDispCalcAvmuteSettleMs(1900000ull, 50u) == 0u &&
        RkgDispCalcAvmuteSettleMs(0ull, 0u) == 0u,
        "avmute settle: 50 ms total minus the elapsed time, rounded up to a millisecond; 0 once 50 ms passed");

  // ---- 换模式的步号：核对是第 0 步，排在第 1 步（PHY0 锁相环）之前，七步连号 ----
  Check(RKG_DISP_P0SET_STEP_CHECK == 0u && RKG_DISP_P0SET_STEP_PHY_PLL == 1u && RKG_DISP_P0SET_STEP_VP2 == 2u &&
        RKG_DISP_P0SET_STEP_CTRL == 3u && RKG_DISP_P0SET_STEP_LANE == 4u && RKG_DISP_P0SET_STEP_AVMUTE == 5u &&
        RKG_DISP_P0SET_STEP_LAYER == 6u && RKG_DISP_P0SET_STEP_COUNT == 7u,
        "mode change steps: prep check 0 before phy0 pll 1, then vp2, ctrl, lane, avmute, layer (7 steps)");

  // ---- 失败后的处置：核对失败一笔不写、不写回、不排重写回；第 1 步起都写回并排重写回 ----
  Check(RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_CHECK) == 0u,
        "prep check failed: no write back, no retry (nothing was written)");
  Bad = 0u;
  for (s = RKG_DISP_P0SET_STEP_PHY_PLL; s < RKG_DISP_P0SET_STEP_COUNT; s++) {
    if (RkgDispCalcPort0FailAction(s) != (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY)) {
      Bad++;
    }
  }
  Check(Bad == 0u, "failed at step 1..6 (phy0 pll .. layer): write back and arm the retry (wrong %u)", Bad);
  Check(RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_COUNT) ==
            (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY) &&
        RkgDispCalcPort0FailAction(0xFFFFFFFFu) == (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY),
        "unknown step numbers (7, 0xffffffff) count as written: write back and retry");
  Check((RKG_DISP_P0SET_FAIL_RESTORE & RKG_DISP_P0SET_FAIL_RETRY) == 0u,
        "the two actions are separate bits");

  // ---- 两个口共用的点亮序列：失败时按已完成的步骤撤回 ----
  // 第二个口：VP 点亮之后任何一步失败（含 EDID 补读之后重锁锁相环失败）都撤回 VP，PHY 一并置回复位。
  Check(RkgDispCalcModeUndo(1u, RKG_DISP_MODE_DONE_PHY | RKG_DISP_MODE_DONE_VP) ==
            (RKG_DISP_MODE_UNDO_VP | RKG_DISP_MODE_UNDO_PHY),
        "port 1 failed after the vp lit (relock, controller, link, lane, avmute): undo vp then phy, tx_on kept "
        "(a mode change does not redo the one-time prep)");
  Check(RkgDispCalcModeUndo(1u, RKG_DISP_MODE_DONE_PREP | RKG_DISP_MODE_DONE_PHY | RKG_DISP_MODE_DONE_VP) ==
            (RKG_DISP_MODE_UNDO_VP | RKG_DISP_MODE_UNDO_PHY | RKG_DISP_MODE_UNDO_TXON),
        "port 1 lit from scratch and failed after the vp lit: undo vp, phy and tx_on");
  Check(RkgDispCalcModeUndo(1u, RKG_DISP_MODE_DONE_PREP | RKG_DISP_MODE_DONE_PHY) ==
            (RKG_DISP_MODE_UNDO_PHY | RKG_DISP_MODE_UNDO_TXON),
        "port 1 failed at the phy pll or at the vp light up (which undoes itself): phy and tx_on, no vp restore");
  Check(RkgDispCalcModeUndo(1u, 0u) == 0u && RkgDispCalcModeUndo(1u, RKG_DISP_MODE_DONE_PREP) == RKG_DISP_MODE_UNDO_TXON,
        "port 1 failed before the phy step: nothing, or only tx_on when the prep ran");
  Bad = 0u;
  for (s = 0u; s < 8u; s++) {
    Bad += (RkgDispCalcModeUndo(0u, s) != 0u) ? 1u : 0u;
    Bad += (RkgDispCalcModeUndo(2u, s) != 0u) ? 1u : 0u;
    Bad += ((s & RKG_DISP_MODE_DONE_VP) != 0u && (RkgDispCalcModeUndo(1u, s) & RKG_DISP_MODE_UNDO_VP) == 0u) ? 1u : 0u;
  }
  Check(Bad == 0u, "port 0 never undoes in the sequence (the entry writes the snapshot back), port 2 is out of range, "
        "and every port 1 failure after the vp lit undoes the vp (wrong %u)", Bad);
}

// =====================================================================================================================
// DSP-TOP-VIDPN path scale：路径缩放的解析与核对
// =====================================================================================================================

void
TestPathScale (void)
{
  RKG_DISP_SCALE_PLAN P;
  uint32_t            Use;
  uint32_t            R;
  uint32_t            Bad;
  uint32_t            i;

  Section("DSP-TOP-VIDPN path scale");

  // ---- 开发板实测组合：源 1920x1080 → 目标 1 的 3840x2160@60，Esmart 窗口 ----
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 3840u, 2160u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_ARCENTEREDMAX &&
        P.Result == RKG_DISP_SCALE_OK && P.DstX == 0u && P.DstY == 0u && P.DstW == 3840u && P.DstH == 2160u &&
        P.FactorX == 0x7FF7u && P.FactorY == 0x7FF0u,
        "aspect 1920x1080 -> 3840x2160 (board pair): ok, full rect, factors 0x7ff7 / 0x7ff0");
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_CENTERED, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 3840u, 2160u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_CENTERED && P.DstX == 960u && P.DstY == 540u &&
        P.DstW == 1920u && P.DstH == 1080u && P.FactorX == 0u && P.FactorY == 0u,
        "centered 1920x1080 -> 3840x2160: rect (960,540,1920,1080), no scaling");
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_STRETCHED, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 3840u, 2160u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_STRETCHED && P.DstW == 3840u &&
        P.FactorX == 0x7FF7u && P.FactorY == 0x7FF0u, "stretched 1920x1080 -> 3840x2160: full rect, same factors");

  // ---- Identity 与尺寸：相等可行；不等不可行（IDENTITY 要求两侧分辨率相等 [SDK: d3dkmdt.h 的 D3DKMDT_VIDPN_PRESENT_PATH_SCALING]），不换成别的缩放 ----
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 1920u, 1080u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_IDENTITY && P.FactorX == 0u,
        "identity with equal sizes: ok, used as identity");
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 3840u, 2160u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_PLAN && Use == 0u && P.Result == RKG_DISP_SCALE_REJ_MISMATCH && P.DstW == 0u,
        "identity with different sizes: rejected (the scaling does not match the sizes), not executed as aspect");
  Check(RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 1920u, 1080u, 3840u, 2160u) ==
            RKG_DISP_SCALE_REJ_MISMATCH &&
        RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 1920u, 1080u, 1920u, 1080u) ==
            RKG_DISP_SCALE_OK,
        "the pair check gives the same answer as the commit check for identity");

  // ---- 窗口类别 NONE（第一个口开关为 0 时的目标 0）：只接受同尺寸的 Identity，与支持位/提交核对同一口径 ----
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_NONE, 1920u, 1080u, 1920u, 1080u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_IDENTITY && P.Result == RKG_DISP_SCALE_OK &&
        P.DstX == 0u && P.DstY == 0u && P.DstW == 1920u && P.DstH == 1080u && P.FactorX == 0u && P.FactorY == 0u &&
        P.ModeX == RKG_DISP_SCALE_MODE_NONE && P.ModeY == RKG_DISP_SCALE_MODE_NONE &&
        P.Skip == RKG_DISP_SCALE_SKIP_NONE &&
        RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_NONE, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_SCALE_SUP_IDENTITY,
        "window class NONE with identity and equal sizes: ok, identity plan, support bit identity only");
  Check(RkgDispCalcPathScale(RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_WIN_NONE, 1920u, 1080u, 1920u, 1080u,
                             &P, &Use) == RKG_DISP_PATH_SCALE_PARAM,
        "window class NONE with aspect pinned: rejected as a parameter (the path has no scaler)");
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_NONE, 1920u, 1080u, 3840u, 2160u, &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_PLAN && P.Result == RKG_DISP_SCALE_REJ_MISMATCH &&
        RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_NONE, 1920u, 1080u, 3840u, 2160u) == 0u,
        "window class NONE with identity and different sizes: rejected as a size mismatch, no support bit");
  // 窗口类别 NONE 而缩放未定（0 UNINITIALIZED、254 UNPINNED、255 NOTSPECIFIED，SDK 的三个"未定"取值）：同尺寸按
  // Identity 接受，不同尺寸按尺寸不配拒绝（改前三者一律按参数不全拒绝）。
  Bad = 0u;
  for (i = 0u; i < 3u; i++) {
    static const uint32_t Undecided[3] = { 0u, 254u, 255u };

    R = RkgDispCalcPathScale(Undecided[i], RKG_DISP_SCALE_WIN_NONE, 1920u, 1080u, 1920u, 1080u, &P, &Use);
    if (!(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_IDENTITY && P.DstW == 1920u)) {
      Bad++;
    }
    R = RkgDispCalcPathScale(Undecided[i], RKG_DISP_SCALE_WIN_NONE, 1920u, 1080u, 1280u, 720u, &P, &Use);
    if (!(R == RKG_DISP_PATH_SCALE_PLAN && P.Result == RKG_DISP_SCALE_REJ_MISMATCH)) {
      Bad++;
    }
  }
  Check(Bad == 0u, "window class NONE with scaling 0/254/255: identity when equal, size mismatch when not "
        "(violations %u)", Bad);

  // ---- 未定的缩放（0/254/255）按尺寸取 Identity 或 Aspect ----
  Bad = 0u;
  for (i = 0u; i < 3u; i++) {
    static const uint32_t Undecided[3] = { 0u, 254u, 255u };

    R = RkgDispCalcPathScale(Undecided[i], RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 1920u, 1080u, &P, &Use);
    if (!(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_IDENTITY)) {
      Bad++;
    }
    R = RkgDispCalcPathScale(Undecided[i], RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 3840u, 2160u, &P, &Use);
    if (!(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_ARCENTEREDMAX)) {
      Bad++;
    }
  }
  Check(Bad == 0u, "scaling undecided (0/254/255): identity when equal, aspect when not (violations %u)", Bad);
  // 未定而三种非 Identity 都不可行：Esmart 源 1921x1080 -> 1280x720，Aspect 与 Stretched 都是奇数源宽的横向缩小（Esmart
  // 要求偶数宽），Centered 的源大于目标；回 Aspect 的拒因。
  R = RkgDispCalcPathScale(254u, RKG_DISP_SCALE_WIN_ESMART, 1921u, 1080u, 1280u, 720u, &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_PLAN && P.Result == RKG_DISP_SCALE_REJ_ODD && Use == 0u,
        "undecided scaling with no feasible kind: rejected with the aspect reason (odd esmart downscale)");
  // 未定而 Aspect 超倍率、Centered 可行：Cluster 源 640x480 -> 3840x2160，Aspect 竖 4.5 倍超 4 倍上限，Stretched 横 6 倍
  // 同样超，Centered 1:1 居中可行。
  R = RkgDispCalcPathScale(0u, RKG_DISP_SCALE_WIN_CLUSTER, 640u, 480u, 3840u, 2160u, &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_CENTERED && P.DstX == 1600u && P.DstY == 840u,
        "undecided scaling where only centered fits (cluster 640x480 -> 4k): centered at (1600,840)");

  // ---- 目标 0 与目标 1 同一口径：明确写的缩放按计划核对 ----
  Bad = 0u;
  for (i = 0u; i < 3u; i++) {
    static const uint32_t Pinned[3] = { 2u, 3u, 4u };

    R = RkgDispCalcPathScale(Pinned[i], RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 1920u, 1080u, &P, &Use);
    if (!(R == RKG_DISP_PATH_SCALE_OK && Use == Pinned[i])) {
      Bad++;
    }
  }
  Check(Bad == 0u, "target 0 with centered/stretched/aspect: all accepted like target 1 (violations %u)", Bad);
  Check(RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 1920u, 1080u,
                             &P, &Use) == RKG_DISP_PATH_SCALE_OK,
        "target 0 with identity and equal sizes: ok");
  R = RkgDispCalcPathScale(0u, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 3840u, 2160u, &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_ARCENTEREDMAX && P.DstW == 3840u,
        "target 0 with undecided scaling and different sizes: resolves to aspect, planned");

  // ---- 计划拒绝与参数：5/253、超上限、Esmart 奇数宽 ----
  Check(RkgDispCalcPathScale(5u, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 3840u, 2160u, &P, &Use) ==
        RKG_DISP_PATH_SCALE_PARAM &&
        RkgDispCalcPathScale(253u, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 3840u, 2160u, &P, &Use) ==
        RKG_DISP_PATH_SCALE_PARAM,
        "scaling 5 (custom) and 253 (reserved): rejected as a parameter");
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_STRETCHED, RKG_DISP_SCALE_WIN_CLUSTER, 1600u, 900u, 320u, 180u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_PLAN && P.Result == RKG_DISP_SCALE_REJ_LIMIT,
        "cluster 1600x900 -> 320x180 (5x): rejected by the plan (cluster limit 4)");
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_STRETCHED, RKG_DISP_SCALE_WIN_ESMART, 4098u, 2160u, 1920u, 1080u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_PLAN && P.Result == RKG_DISP_SCALE_REJ_SRCW,
        "source width 4098: rejected by the plan (source width above 4096)");

  // ---- 缩小：Cluster 3840 -> 1920 隔 1 行取，因子 0x2002 ----
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_WIN_CLUSTER, 3840u, 2160u, 1920u, 1080u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && P.DstW == 1920u && P.Skip == RKG_DISP_SCALE_SKIP_2 &&
        P.FactorX == 0x2002u, "aspect 3840x2160 -> 1920x1080 on cluster: skip 2, factor 0x2002");

  // ---- 窗口类别：桌面窗口按 Esmart/Cluster，光标窗口与未知值回 0 ----
  Check(RkgDispCalcScaleWinClass(RKG_DISP_WIN_ESMART0) == RKG_DISP_SCALE_WIN_ESMART &&
        RkgDispCalcScaleWinClass(RKG_DISP_WIN_ESMART2) == RKG_DISP_SCALE_WIN_ESMART &&
        RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER1) == RKG_DISP_SCALE_WIN_CLUSTER &&
        RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER2) == RKG_DISP_SCALE_WIN_CLUSTER,
        "desktop windows: esmart0/2 map to esmart, cluster1/2 to cluster");
  Check(RkgDispCalcScaleWinClass(RKG_DISP_WIN_ESMART3) == 0u && RkgDispCalcScaleWinClass(0xFFFFu) == 0u,
        "cursor window esmart3 and an unknown window: no scale class");

  // ---- 说明字符串 ----
  Check(strcmp(RkgDispCalcPathScaleName(RKG_DISP_PATH_SCALE_OK), "ok") == 0 &&
        strcmp(RkgDispCalcPathScaleName(RKG_DISP_PATH_SCALE_PLAN), "the scale plan rejected it") == 0 &&
        strcmp(RkgDispCalcPathScaleName(RKG_DISP_PATH_SCALE_PARAM), "bad scaling, window class or size") == 0 &&
        strcmp(RkgDispCalcPathScaleName(1u), "unknown") == 0 &&
        strcmp(RkgDispCalcPathScaleName(99u), "unknown") == 0,
        "path scale names: three fixed english strings, unknown otherwise (1 is not a result)");
}

// =====================================================================================================================
// DSP-TOP-VIDPN path pair：协同模式枚举的路径约束（RkgDispCalcPathPairOk、RkgDispCalcPathSideFits、RkgDispCalcPathFilter）
// =====================================================================================================================
// 缩放取 SDK 的全部取值：UNINITIALIZED 0、IDENTITY 1、CENTERED 2、STRETCHED 3、ASPECTRATIOCENTEREDMAX 4、CUSTOM 5、
// RESERVED1 253、UNPINNED 254、NOTSPECIFIED 255 [SDK: d3dkmdt.h 的 D3DKMDT_VIDPN_PRESENT_PATH_SCALING]。三种约束：源已 pin（过滤目标模式集）、
// 目标已 pin（过滤源模式集）、复制两条路径（各按自己的缩放核一次）。源与目标尺寸取开发板 Pixio 的模式表与
// 开发板实测组合（源 1920×1080 → 3840×2160@60），表里第 3 格换成 Pixio 的 4K60 尺寸。
void
TestPathPair (void)
{
  static const uint32_t Undecided[3] = { 0u, 254u, 255u };
  RKG_DISP_MODE_DESC    T[8];
  RKG_DISP_MODE_DESC    Out[8];
  uint32_t              Keep[8];
  uint32_t              N;
  uint32_t              Bad;
  uint32_t              i;

  Section("DSP-TOP-VIDPN path pair");

  // ---- 已 pin 与未定 ----
  Check(RkgDispCalcScalingPinned(1u) == 1u && RkgDispCalcScalingPinned(2u) == 1u && RkgDispCalcScalingPinned(3u) == 1u &&
            RkgDispCalcScalingPinned(4u) == 1u && RkgDispCalcScalingPinned(0u) == 0u &&
            RkgDispCalcScalingPinned(254u) == 0u && RkgDispCalcScalingPinned(255u) == 0u &&
            RkgDispCalcScalingPinned(5u) == 0u,
        "scaling 1..4 pinned; 0, 254, 255 undecided; 5 (custom) is not a value this driver executes");
  Bad = 0u;
  for (i = 0u; i < 3u; i++) {
    if (RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, Undecided[i], 1920u, 1080u, 1920u, 1080u) !=
            RKG_DISP_SCALE_OK ||
        RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, Undecided[i], 1920u, 1080u, 3840u, 2160u) !=
            RKG_DISP_SCALE_OK ||
        RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_NONE, Undecided[i], 1920u, 1080u, 1920u, 1080u) !=
            RKG_DISP_SCALE_OK ||
        RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_NONE, Undecided[i], 1920u, 1080u, 3840u, 2160u) !=
            RKG_DISP_SCALE_REJ_MISMATCH) {
      Bad++;
    }
  }
  Check(Bad == 0u, "undecided 0/254/255: equal sizes ok, 1080p -> 4k ok on esmart; NONE class only equal sizes "
        "(violations %u)", Bad);
  Check(RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, 1u, 1920u, 1080u, 3840u, 2160u) ==
            RKG_DISP_SCALE_REJ_MISMATCH &&
        RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, 2u, 1920u, 1080u, 3840u, 2160u) == RKG_DISP_SCALE_OK &&
        RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, 2u, 3840u, 2160u, 1920u, 1080u) ==
            RKG_DISP_SCALE_REJ_MISMATCH &&
        RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, 3u, 1920u, 1080u, 3840u, 2160u) == RKG_DISP_SCALE_OK &&
        RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, 4u, 1920u, 1080u, 3840u, 2160u) == RKG_DISP_SCALE_OK,
        "pinned: identity needs equal sizes, centered needs a smaller source, stretched and aspect scale 1080p -> 4k");
  Check(RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, 5u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_SCALE_REJ_PARAM &&
            RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_ESMART, 253u, 1920u, 1080u, 1920u, 1080u) ==
                RKG_DISP_SCALE_REJ_PARAM &&
            RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_NONE, 2u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_SCALE_REJ_PARAM,
        "custom 5, reserved 253 and a non-identity scaling on the NONE class: rejected as a parameter");

  // ---- 源已 pin 1920x1080：目标模式集只留与它在这条路径缩放下可行的 ----
  for (i = 0u; i < 8u; i++) {
    T[i].Width = kPixioModes[i].HDisplay;
    T[i].Height = kPixioModes[i].VDisplay;
    T[i].Pitch = kPixioModes[i].HDisplay * 4u;
    T[i].Format = RKG_DISP_FMT_A8R8G8B8;
  }
  T[2].Width = 3840u;                            // Pixio 的 VIC 63（1080p120）一格换成它的 4K60 尺寸，表里要有 4K
  T[2].Height = 2160u;
  T[2].Pitch = 15360u;
  N = RkgDispCalcPathFilter(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 0u, T, 8u, NULL, 0u, 1920u, 1080u, Out,
                            Keep, 8u);
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    if (Out[i].Width != 1920u || Out[i].Height != 1080u || T[Keep[i]].Width != 1920u || T[Keep[i]].Height != 1080u) {
      Bad++;
    }
  }
  Check(N != 0u && Bad == 0u,
        "source pinned 1920x1080, scaling pinned identity: the target set keeps only the %u 1920x1080 entr(ies), "
        "each with its index into the table (violations %u)", N, Bad);
  N = RkgDispCalcPathFilter(RKG_DISP_SCALE_WIN_ESMART, 254u, 0u, T, 8u, NULL, 0u, 1920u, 1080u, Out, Keep, 8u);
  Check(N == 8u && Keep[0] == 0u && Keep[7] == 7u,
        "source pinned 1920x1080, scaling unpinned (254): all 8 pixio target modes keep (esmart scales up to 8x)");

  // ---- 目标已 pin 640x480：源模式集只留缩得过去的（Cluster 4 倍上限）----
  N = RkgDispCalcPathFilter(RKG_DISP_SCALE_WIN_CLUSTER, 254u, 1u, T, 8u, T, 8u, 640u, 480u, Out, Keep, 8u);
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    if (Out[i].Width == 3840u || RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_CLUSTER, 254u, Out[i].Width, Out[i].Height,
                                                       640u, 480u) != RKG_DISP_SCALE_OK) {
      Bad++;
    }
  }
  Check(N != 0u && N < 8u && Bad == 0u,
        "target pinned 640x480 on cluster: %u of 8 source size(s) keep, no 3840x2160 (6x is over the 4x limit) "
        "(violations %u)", N, Bad);
  Check(RkgDispCalcPathSideFits(RKG_DISP_SCALE_WIN_CLUSTER, 254u, 1u, 3840u, 2160u, T, 8u, 640u, 480u) ==
            RKG_DISP_SCALE_REJ_LIMIT &&
        RkgDispCalcPathSideFits(RKG_DISP_SCALE_WIN_CLUSTER, 254u, 1u, 3840u, 2160u, T, 8u, 0u, 0u) == RKG_DISP_SCALE_OK &&
        RkgDispCalcPathSideFits(RKG_DISP_SCALE_WIN_CLUSTER, 254u, 1u, 3840u, 2160u, NULL, 0u, 0u, 0u) ==
            RKG_DISP_SCALE_REJ_PARAM,
        "a 4k source: over the limit against pinned 640x480, fits the whole table, no target mode at all is a param "
        "reject");

  // ---- 复制两条路径：目标 0 已 pin 缩放为 Identity、目标 1 未定 ----
  N = RkgDispCalcCloneSrcModesPinned(T, 8u, T, 8u, RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_WIN_ESMART,
                                     RKG_DISP_SCALE_IDENTITY, 254u, 1920u, 1080u, 0u, 0u, Out, 8u, NULL, 0u, NULL);
  Check(N == 1u && Out[0].Width == 1920u && Out[0].Height == 1080u,
        "clone, path 0 identity with target 0 pinned 1080p, path 1 undecided: only 1920x1080 is a clone source (%u)", N);
  N = RkgDispCalcCloneSrcModesPinned(T, 8u, T, 8u, RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_WIN_ESMART, 254u, 254u,
                                     1920u, 1080u, 0u, 0u, Out, 8u, NULL, 0u, NULL);
  Check(N > 1u && Out[0].Width == 1920u && Out[0].Height == 1080u,
        "clone, both paths undecided with target 0 pinned 1080p: %u source size(s), the scaled ones included", N);

  // ---- 输出容量与空指针 ----
  Check(RkgDispCalcPathFilter(RKG_DISP_SCALE_WIN_ESMART, 254u, 0u, T, 8u, NULL, 0u, 1920u, 1080u, Out, NULL, 3u) == 3u &&
            RkgDispCalcPathFilter(RKG_DISP_SCALE_WIN_ESMART, 254u, 0u, NULL, 8u, NULL, 0u, 1920u, 1080u, Out, Keep,
                                  8u) == 0u &&
            RkgDispCalcPathFilter(RKG_DISP_SCALE_WIN_ESMART, 254u, 0u, T, 8u, NULL, 0u, 1920u, 1080u, NULL, Keep,
                                  8u) == 0u,
        "a capacity of 3 writes 3; a null table or a null output writes nothing");
}

// =====================================================================================================================
// DSP-TOP-VIDPN refresh rational：刷新率按有理数报告、去重与精确认模式（RkgDispCalcSignalFromMode、RkgDispCalcRefreshSame、
// RkgDispCalcSignalSame、RkgDispCalcModeMatch、RkgDispCalcPort1ReportModes）
// =====================================================================================================================
// 同一宽高 1920×1080、总 2200×1125 的两档：VIC 16（148 500 kHz，60 Hz）与 1000/1001 档（148 352 kHz，59.94 Hz）。
// 有理数刷新率 = 像素时钟 /（总列 × 总行），分子分母不约分，与微软样例的写法相同（1080p60 报 148500000 / 2475000，
// ext-src/graphics-driver-samples/render-only-sample/roskmd/Vc4Display.cpp:507-512）。另取开发板 Pixio 的 4K60
// （594 000 kHz、总 4400×2250）一组。系统 pin 回来的目标模式带的就是这几项，提交按它们精确认那一条。
void
TestRefreshRational (void)
{
  RKG_DISP_EDID_MODE  M[3];
  RKG_DISP_EDID_MODE  Rep[3];
  RKG_DISP_SIGNAL_KEY K60;
  RKG_DISP_SIGNAL_KEY K5994;
  RKG_DISP_SIGNAL_KEY K4k;
  RKG_DISP_SIGNAL_KEY Want;
  uint32_t            N;

  Section("DSP-TOP-VIDPN refresh rational");

  M[0] = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  M[1] = VpMode(148352u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 0u);
  M[2] = VpMode(594000u, 3840u, 4016u, 4104u, 4400u, 2160u, 2168u, 2178u, 2250u, 1u, 1u, 97u);
  Check(RkgDispCalcSignalFromMode(&M[0], &K60) == 1u && K60.VSyncNum == 148500000u && K60.VSyncDen == 2475000u &&
            K60.PixelRateHz == 148500000u && K60.HTotal == 2200u && K60.VTotal == 1125u && K60.HSyncHz == 67500u,
        "vic 16: vsync 148500000/2475000 (pixel rate over total 2200x1125), hsync 67500 hz");
  Check(RkgDispCalcSignalFromMode(&M[1], &K5994) == 1u && K5994.VSyncNum == 148352000u &&
            K5994.VSyncDen == 2475000u && K5994.PixelRateHz == 148352000u,
        "1080p59.94 (148352 khz): vsync 148352000/2475000");
  Check(RkgDispCalcSignalFromMode(&M[2], &K4k) == 1u && K4k.VSyncNum == 594000000u && K4k.VSyncDen == 9900000u,
        "pixio 4k60 (594000 khz, total 4400x2250, board edid): vsync 594000000/9900000");
  Check(RkgDispCalcRefreshSame(K60.VSyncNum, K60.VSyncDen, 60u, 1u) == 1u &&
            RkgDispCalcRefreshSame(K5994.VSyncNum, K5994.VSyncDen, 60u, 1u) == 0u &&
            RkgDispCalcRefreshSame(K5994.VSyncNum, K5994.VSyncDen, 60000u, 1001u) == 0u &&
            RkgDispCalcRefreshSame(60u, 0u, 60u, 0u) == 0u,
        "rational compare: 148500000/2475000 equals 60/1, 59.94 is neither 60/1 nor 60000/1001 exactly, a zero "
        "denominator never equals");

  // ---- 去重按有理数：两档都报（改前按整数 60 Hz 并成一条）----
  N = RkgDispCalcPort1ReportModes(M, 3u, Rep, 3u);
  Check(N == 3u && Rep[0].ClockKhz == 148500u && Rep[1].ClockKhz == 148352u && Rep[2].ClockKhz == 594000u,
        "report: 1080p60 and 1080p59.94 are both kept, in edid order (%u modes)", N);

  // ---- 精确认模式：按 pin 回来的整组时序取下标 ----
  Check(RkgDispCalcModeMatch(Rep, N, &K60, 0u) == 0u && RkgDispCalcModeMatch(Rep, N, &K5994, 0u) == 1u &&
            RkgDispCalcModeMatch(Rep, N, &K4k, 0u) == 2u,
        "match: each pinned timing finds its own entry");
  Want = K60;
  Want.VSyncNum = 60u;                           // 系统把刷新率约分后带回：同一个有理数
  Want.VSyncDen = 1u;
  Check(RkgDispCalcModeMatch(Rep, N, &Want, 0u) == 0u,
        "match: vsync 60/1 with the vic 16 pixel rate is the vic 16 entry");
  Want = K5994;
  Want.VSyncNum = 60u;                           // 像素时钟是 59.94 那档、刷新率却是整数 60：不是报过的任何一条
  Want.VSyncDen = 1u;
  Check(RkgDispCalcModeMatch(Rep, N, &Want, 0u) == RKG_DISP_MODE_NO_MATCH,
        "match: 148352000 hz with a 60/1 refresh is no reported mode (no 1 hz tolerance, no size-only fallback)");
  Want = K60;
  Want.HTotal = 2201u;
  Check(RkgDispCalcModeMatch(Rep, N, &Want, 0u) == RKG_DISP_MODE_NO_MATCH &&
            RkgDispCalcModeMatch(NULL, 3u, &K60, 0u) == RKG_DISP_MODE_NO_MATCH &&
            RkgDispCalcModeMatch(Rep, N, NULL, 0u) == RKG_DISP_MODE_NO_MATCH &&
            RkgDispCalcModeMatch(Rep, 0u, &K60, 0u) == RKG_DISP_MODE_NO_MATCH,
        "match: another total size, a null table, a null key and an empty table give no match");
  Check(RkgDispCalcSignalSame(&K60, &K60) == 1u && RkgDispCalcSignalSame(&K60, &K5994) == 0u &&
            RkgDispCalcSignalSame(NULL, &K60) == 0u,
        "signal compare: the same key is the same timing, 60 and 59.94 differ, null is never the same");
}

// =====================================================================================================================
// DSP-HDR-WIRE wire rate：线路字符率、PHY 码率与位深来源（RkgDispCalcWireCharKhz、RkgDispCalcWirePhyRateKhz、RkgDispCalcWireBits）
// =====================================================================================================================
// 参考公式：控制器 hdmi_get_tmdsclock 对非 4:2:2 乘位深（ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2551-2572），厂商胶层
// 4:2:2 时 tmdsclock = pixclock、4:2:0 再除以 2（ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2434-2440），
// PHY 码率 = 字符率 × 1000 Hz × 10（同文件 :2693-2705 的 tmds_char_rate 与 bpc）。像素时钟取开发板实测的 148 500 kHz（VIC 16）、
// Pixio 的 241 700 kHz 与 594 000 kHz（4K60）三档，四种编码 × 8、10、12 位逐项与公式比。
static uint32_t
HostTmdsKhz (uint32_t Pixel, uint32_t Bits, uint32_t Enc)
{
  uint64_t T = (Enc == RKG_DISP_WIRE_YUV422) ? (uint64_t)Pixel : (uint64_t)Pixel * Bits / 8u;

  return (uint32_t)((Enc == RKG_DISP_WIRE_YUV420) ? (T / 2u) : T);
}

void
TestWireRate (void)
{
  static const uint32_t Pixels[3] = { 148500u, 241700u, 594000u };
  static const uint32_t Encs[4] = { RKG_DISP_WIRE_RGB, RKG_DISP_WIRE_YUV444, RKG_DISP_WIRE_YUV422, RKG_DISP_WIRE_YUV420 };
  static const uint32_t Depths[3] = { 8u, 10u, 12u };
  uint32_t              Bad = 0u;
  uint32_t              p;
  uint32_t              e;
  uint32_t              d;

  Section("DSP-HDR-WIRE wire rate");

  for (p = 0u; p < 3u; p++) {
    for (e = 0u; e < 4u; e++) {
      for (d = 0u; d < 3u; d++) {
        uint32_t Want = HostTmdsKhz(Pixels[p], Depths[d], Encs[e]);
        uint64_t WantPhy = (Encs[e] == RKG_DISP_WIRE_YUV422) ? (uint64_t)Pixels[p] * 10u
                                                             : (uint64_t)Pixels[p] * Depths[d] * 10u /
                                                                   ((Encs[e] == RKG_DISP_WIRE_YUV420) ? 16u : 8u);

        if (RkgDispCalcWireCharKhz(Pixels[p], Depths[d], Encs[e]) != Want ||
            RkgDispCalcWirePhyRateKhz(Pixels[p], Depths[d], Encs[e]) != (uint32_t)WantPhy) {
          Bad++;
          printf("    wire rate: pixel %u enc %u bits %u -> char %u phy %u, want %u / %u\n", Pixels[p], Encs[e],
                 Depths[d], RkgDispCalcWireCharKhz(Pixels[p], Depths[d], Encs[e]),
                 RkgDispCalcWirePhyRateKhz(Pixels[p], Depths[d], Encs[e]), Want, (uint32_t)WantPhy);
        }
      }
    }
  }
  Check(Bad == 0u, "char rate and phy rate over 3 pixel clocks x 4 encodings x 8/10/12 bit equal the reference formula "
        "(%u wrong)", Bad);
  Check(RkgDispCalcWireCharKhz(148500u, 10u, RKG_DISP_WIRE_YUV422) == 148500u &&
            RkgDispCalcWirePhyRateKhz(148500u, 10u, RKG_DISP_WIRE_YUV422) == 1485000u &&
            RkgDispCalcWireCharKhz(148500u, 10u, RKG_DISP_WIRE_RGB) == 185625u &&
            RkgDispCalcWirePhyRateKhz(148500u, 10u, RKG_DISP_WIRE_RGB) == 1856250u,
        "board check values: 4:2:2 10 bit 1080p60 runs at 148500 / 1485000 khz, rgb 10 bit at 185625 / 1856250 khz");
  Check(RkgDispCalcWirePhyRateKhz(300000000u, 12u, RKG_DISP_WIRE_RGB) == 0u,
        "a phy rate that does not fit 32 bits gives 0 (the caller writes nothing)");

  // ---- 位深来源：新接口取系统选定的位深（所有编码），旧入口取策略、锁相环没有 10 位参数时回 8 ----
  Check(RkgDispCalcWireBits(1u, 10u, 8u, 0u) == 10u && RkgDispCalcWireBits(1u, 12u, 10u, 1u) == 12u &&
            RkgDispCalcWireBits(1u, 8u, 10u, 1u) == 8u,
        "set timings valid: the os-selected depth wins whatever the policy says (10, 12, 8)");
  Check(RkgDispCalcWireBits(1u, 0u, 10u, 1u) == 8u && RkgDispCalcWireBits(1u, 16u, 10u, 1u) == 8u,
        "set timings valid with a depth that is not 8/10/12 (0 unset, 16): 8 bit");
  Check(RkgDispCalcWireBits(0u, 12u, 10u, 1u) == 10u && RkgDispCalcWireBits(0u, 12u, 10u, 0u) == 8u &&
            RkgDispCalcWireBits(0u, 10u, 8u, 1u) == 8u,
        "legacy entry: the policy depth, back to 8 when the pll has no 10-bit parameters; SetTimingBits is ignored");
}

// =====================================================================================================================
// D122 port 1 bind scale：带缩放的第二个口绑定核对
// =====================================================================================================================
// 生效模式取开发板 Pixio 的 3840x2160@60（594 000 kHz，同 D77 的 4K60 详细时序）。源取板上的 1920x1080
// 提交模式（行距 7680），长度按源算。
void
TestPort1BindScale (void)
{
  RKG_DISP_EDID_MODE Applied;
  RKG_DISP_EDID_MODE Bad;
  RKG_DISP_EDID_MODE Small;
  RKG_DISP_EDID_MODE NoSync;
  RKG_DISP_WIN_GEOM  Geom;
  uint32_t           Len;
  uint32_t           Span;
  uint32_t           SR;
  uint32_t           R;

  Section("DSP-TOP-VIDPN port1 bind scale");

  Applied = VpMode(594000u, 3840u, 4016u, 4104u, 4400u, 2160u, 2168u, 2178u, 2250u, 1u, 1u, 97u);

  // ---- 板上组合：源 1920x1080 行距 7680 绑到 4K60 的第二个口 ----
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_ARCENTEREDMAX,
                                     RKG_DISP_SCALE_WIN_ESMART, &Applied, &Geom, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_OK && Len == 1080u * 7680u && Span == Len &&
        Geom.SrcW == 1920u && Geom.SrcH == 1080u && Geom.Pitch == 7680u && Geom.DstW == 3840u &&
        Geom.DstH == 2160u && Geom.Plan.DstW == 3840u && Geom.Plan.DstH == 2160u &&
        Geom.Plan.FactorX == 0x7FF7u && Geom.Plan.FactorY == 0x7FF0u,
        "aspect 1920x1080 stride 7680 on 4k60: ok, geometry full 4k, span from the source (%u)", Len);
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_CENTERED,
                                     RKG_DISP_SCALE_WIN_ESMART, &Applied, &Geom, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_OK && Geom.Plan.DstX == 960u && Geom.Plan.DstY == 540u &&
        Geom.Plan.DstW == 1920u && Geom.Plan.DstH == 1080u,
        "centered 1920x1080 on 4k60: ok, centered rect");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_STRETCHED,
                                     RKG_DISP_SCALE_WIN_CLUSTER, &Applied, &Geom, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_OK && Geom.Plan.DstW == 3840u && Geom.Plan.DstH == 2160u,
        "stretched on a cluster desktop window: ok");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_IDENTITY,
                                     RKG_DISP_SCALE_WIN_ESMART, &Applied, &Geom, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_SIZE && SR == (0x100u | RKG_DISP_SCALE_REJ_MISMATCH),
        "identity with different sizes: not bound, the plan reason is a size mismatch (identity needs equal sizes)");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, 0u, RKG_DISP_SCALE_WIN_ESMART, &Applied, &Geom, &Len,
                                     &Span, &SR);
  Check(R == RKG_DISP_BIND_OK && Geom.Plan.DstW == 3840u, "undecided scaling with different sizes: aspect, ok");

  // ---- 4K 源缩到 1080p 的生效模式 ----
  Bad = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  R = RkgDispCalcPort1BindCheckScale(3840u, 2160u, 15360u, RKG_DISP_SCALE_ARCENTEREDMAX,
                                     RKG_DISP_SCALE_WIN_CLUSTER, &Bad, &Geom, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_OK && Geom.Plan.DstW == 1920u && Geom.Plan.Skip == RKG_DISP_SCALE_SKIP_2 &&
        Geom.Plan.FactorX == 0x2002u && Len == 2160u * 15360u,
        "aspect 3840x2160 on 1080p60: ok, skip 2, factor 0x2002, span from the 4k source");

  // ---- 拒绝：倍率、缩放值、模式、行距与行同步宽度 ----
  // 320x180 的生效模式（16:9 的 5 倍缩小目标）：1600x900 在 Cluster 上倍率 5 倍，超过 4 倍上限。
  Small = VpMode(13000u, 320u, 336u, 352u, 400u, 180u, 183u, 186u, 200u, 0u, 0u, 0u);
  R = RkgDispCalcPort1BindCheckScale(1600u, 900u, 6400u, RKG_DISP_SCALE_ARCENTEREDMAX,
                                     RKG_DISP_SCALE_WIN_CLUSTER, &Small, &Geom, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_SIZE && Len == 0u && SR >= 0x100u && (SR & 0xFFu) == RKG_DISP_SCALE_REJ_LIMIT,
        "cluster 1600x900 (5x) on 320x180: bind size, plan limit in the high-byte reason");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, 5u, RKG_DISP_SCALE_WIN_ESMART, &Applied, &Geom, &Len,
                                     &Span, &SR);
  Check(R == RKG_DISP_BIND_SIZE && Len == 0u && SR == RKG_DISP_PATH_SCALE_PARAM,
        "scaling 5 (custom): bind size, parameter reason");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 0u, RKG_DISP_SCALE_ARCENTEREDMAX,
                                     RKG_DISP_SCALE_WIN_ESMART, &Applied, &Geom, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_SPAN && Len == 0u && Span == 0u, "stride 0: bind span");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_ARCENTEREDMAX,
                                     RKG_DISP_SCALE_WIN_ESMART, NULL, &Geom, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_NO_MODE && Len == 0u, "no applied mode: bind no-mode");
  NoSync = Applied;
  NoSync.HSyncEnd = NoSync.HSyncStart;
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_ARCENTEREDMAX,
                                     RKG_DISP_SCALE_WIN_ESMART, &NoSync, &Geom, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_SPAN && Len == 0u, "an applied mode with no hsync width: bind span");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_ARCENTEREDMAX,
                                     RKG_DISP_SCALE_WIN_ESMART, &Applied, NULL, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_OK && Len == 1080u * 7680u, "NULL geometry out: still ok, len returned");
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_ARCENTEREDMAX,
                                     RKG_DISP_SCALE_WIN_ESMART, &Applied, &Geom, NULL, NULL, NULL);
  Check(R == RKG_DISP_BIND_OK, "all optional out params NULL: still ok");
}

// =====================================================================================================================
// DSP-TOP-VIDPN port0 scale：第一个口按缩放计划出图的三种动作、窗口几何与"在等"的长度
// =====================================================================================================================
// 开发板实测的两台显示器组合：Linkr 1920×1080@60（目标 0 的有效区、固件时序、行距 7680）与源 3840×2160
// （行距 15360）。时序相同而窗口不同走只做第 6 步；源就是 1080p 时沿用固件时序。固件帧缓冲按 1080p 算。
void
TestPort0Scale (void)
{
  static const uint32_t kHt = 0x0898002Cu;
  static const uint32_t kHact = 0x00C00840u;
  static const uint32_t kVt = 0x04650005u;
  static const uint32_t kVact = 0x00290461u;
  static const uint32_t kDspCtrl = 0x0000000Fu;
  RKG_DISP_EDID_MODE  Fw1080;
  RKG_DISP_WIN_GEOM   Geom;
  RKG_DISP_SCALE_PLAN P;
  const char         *Why = NULL;
  uint64_t            NewWin;
  uint32_t            Use = 0u;
  uint32_t            R;
  uint32_t            GeomOk;
  uint32_t            Same;
  uint32_t            Win;

  Section("DSP-TOP-VIDPN port0 scale");

  Fw1080 = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Check(RkgDispCalcPort0KeepFw(&Fw1080, 0u, 0u, 148500u, 1u, kHt, kHact, kVt, kVact, kDspCtrl) == 1u,
        "firmware 1080p60 and the requested 1080p60: the same timing");

  // ---- 时序相同而窗口不同：源 3840×2160 缩到目标 0 的 1920×1080@60，只做第 6 步 ----
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_WIN_ESMART, 3840u, 2160u, 1920u, 1080u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_ARCENTEREDMAX && Use != RKG_DISP_SCALE_IDENTITY,
        "target 0 aspect 3840x2160 -> 1920x1080: planned, not identity");
  Check(RkgDispCalcPort0ChangeKind(1u, 0u) == RKG_DISP_P0CHG_LAYER,
        "the timing is the same and the window geometry differs: only the sixth step");
  GeomOk = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_ARCENTEREDMAX, 3840u, 2160u, 15360u,
                                1920u, 1080u, &Geom);
  Check(GeomOk == 1u && Geom.SrcW == 3840u && Geom.SrcH == 2160u && Geom.Pitch == 15360u && Geom.DstW == 1920u &&
            Geom.DstH == 1080u && Geom.Plan.DstX == 0u && Geom.Plan.DstY == 0u && Geom.Plan.DstW == 1920u &&
            Geom.Plan.DstH == 1080u && Geom.Plan.FactorX == 0x2002u && Geom.Plan.FactorY == 0u &&
            Geom.Plan.Skip == RKG_DISP_SCALE_SKIP_2,
        "port 0 window geometry: 4k source 15360 stride on 1080p, full rect, x factor 0x2002, no y factor "
        "(skip 2 halves the source rows first), skip 2");
  GeomOk = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_ARCENTEREDMAX, 3840u, 2160u, 15360u,
                                1920u, 1080u, &Geom);
  Check(GeomOk == 1u && Geom.Plan.DstW == 1920u && Geom.Plan.FactorX == 0x2002u,
        "the same pair on a cluster2 desktop: planned, 4x limit is enough");

  // ---- 源就是 1:1 的 1080p：沿用固件时序，一笔不写 ----
  R = RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_ESMART, 1920u, 1080u, 1920u, 1080u,
                           &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_IDENTITY,
        "1:1 1920x1080 source on the 1080p target: identity");
  GeomOk = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 1920u, 1080u, 7680u, 1920u,
                                1080u, &Geom);
  Check(GeomOk == 1u && Geom.Plan.DstW == 1920u && Geom.Plan.DstH == 1080u && Geom.Plan.FactorX == 0u &&
            Geom.Plan.Skip == RKG_DISP_SCALE_SKIP_NONE,
        "1:1 window geometry: full 1080p rect, no factors, no skip");
  Same = RkgDispCalcPort0KeepFw(&Fw1080, 0u, 0u, 148500u, 1u, kHt, kHact, kVt, kVact, kDspCtrl);
  Check(Same == 1u && Use == RKG_DISP_SCALE_IDENTITY,
        "firmware timing and a 1:1 1080p window: keeps the firmware timing, no register written");
  Check(RkgDispCalcPort0ChangeKind(1u, 1u) == RKG_DISP_P0CHG_NONE,
        "the timing and the window are both the same: no register written");
  Check(RkgDispCalcPort0ChangeKind(0u, 0u) == RKG_DISP_P0CHG_MODE &&
            RkgDispCalcPort0ChangeKind(0u, 1u) == RKG_DISP_P0CHG_MODE,
        "a different timing: six steps, whatever the window geometry is");

  // ---- 源号也参与判定：开发板实测，两根线插回后源 1 改喂第一个口，时序与窗口几何都是 1920×1080 ----
  // 开发板实测行：port 0 commit: 1920x1080 clk 148500 khz and the window geometry are both unchanged (source
  // 1920x1080 pitch 7680, target rect (0,0,1920,1080) in 1920x1080): no register written，口继续扫源 0 的 4K 画面。
  {
    RKG_DISP_WIN_GEOM OldGeom;
    RKG_DISP_WIN_GEOM Geom4k;
    uint32_t          TimingSame;
    uint32_t          ChWhy = 0xFFu;

    GeomOk = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_IDENTITY, 1920u, 1080u, 7680u, 1920u,
                                  1080u, &OldGeom);
    Check(GeomOk == 1u && RkgDispCalcPort0GeomSame(&OldGeom, &Geom) == 1u,
          "board 1080p window geometry recomputed: the same as the 1:1 geometry above");
    TimingSame = RkgDispCalcModeSame(&Fw1080, &Fw1080);
    Check(TimingSame == 1u, "the same 1080p60 timing at 148500 khz: the timing is the same");
    Check(RkgDispCalcPort0Change(TimingSame, 0u, 1u, &OldGeom, 1u, &Geom, &ChWhy) == RKG_DISP_P0CHG_LAYER &&
              ChWhy == RKG_DISP_P0CHG_WHY_SOURCE,
          "board: source 0 -> 1 on port 0, timing and 1920x1080 geometry unchanged: rewrite the window, the source "
          "changed");
    Check(strcmp(RkgDispCalcPort0ChangeWhyName(ChWhy), "the source changed") == 0, "reason name: the source changed");
    ChWhy = 0xFFu;
    Check(RkgDispCalcPort0Change(TimingSame, 0u, 1u, &OldGeom, 0u, &Geom, &ChWhy) == RKG_DISP_P0CHG_NONE &&
              ChWhy == RKG_DISP_P0CHG_WHY_SAME,
          "source 0 stays on port 0, timing and geometry unchanged: no register written (the shortcut stays)");
    GeomOk = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_ARCENTEREDMAX, 3840u, 2160u, 15360u, 1920u,
                                  1080u, &Geom4k);
    ChWhy = 0xFFu;
    Check(GeomOk == 1u && RkgDispCalcPort0Change(TimingSame, 0u, 1u, &OldGeom, 0u, &Geom4k, &ChWhy) ==
                              RKG_DISP_P0CHG_LAYER &&
              ChWhy == RKG_DISP_P0CHG_WHY_WINDOW,
          "source 0 stays, the geometry changes to the 4k source on 1080p: rewrite the window, the geometry changed");
    ChWhy = 0xFFu;
    Check(RkgDispCalcPort0Change(TimingSame, 0u, 1u, &OldGeom, 1u, &Geom4k, &ChWhy) == RKG_DISP_P0CHG_LAYER &&
              ChWhy == RKG_DISP_P0CHG_WHY_SOURCE,
          "source and geometry both change: rewrite the window, the source change is reported");
    ChWhy = 0xFFu;
    Check(RkgDispCalcPort0Change(TimingSame, RKG_DISP_FEED_NONE, 1u, &OldGeom, 0u, &Geom, &ChWhy) ==
                  RKG_DISP_P0CHG_LAYER &&
              ChWhy == RKG_DISP_P0CHG_WHY_SOURCE,
          "target 0 had no source before (back in the topology): counts as a source change");
    ChWhy = 0xFFu;
    Check(RkgDispCalcPort0Change(TimingSame, 0u, 0u, &OldGeom, 0u, &Geom, &ChWhy) == RKG_DISP_P0CHG_LAYER &&
              ChWhy == RKG_DISP_P0CHG_WHY_WINDOW,
          "the previous geometry is not known: rewrite the window");
    ChWhy = 0xFFu;
    Check(RkgDispCalcPort0Change(0u, 0u, 1u, &OldGeom, 1u, &Geom, &ChWhy) == RKG_DISP_P0CHG_MODE &&
              ChWhy == RKG_DISP_P0CHG_WHY_TIMING,
          "a different timing with a source change: six steps, the timing reason first");
    Check(RkgDispCalcPort0GeomSame(&OldGeom, NULL) == 0u && RkgDispCalcPort0GeomSame(NULL, &Geom) == 0u,
          "geometry compare with NULL: not the same");
    Check(RkgDispCalcPort0Change(TimingSame, 0u, 1u, &OldGeom, 0u, &Geom, NULL) == RKG_DISP_P0CHG_NONE,
          "Why may be NULL");
  }

  // ---- 目标模式集：ESMART2 桌面、源 1920×1080 时可列 4K；窗口类别 NONE 时只列与源同宽高的 ----
  Win = RkgDispCalcScaleWinClass(RKG_DISP_WIN_ESMART2);          // 开发板第一个口的桌面窗口
  Check(Win == RKG_DISP_SCALE_WIN_ESMART &&
            RkgDispCalcPathPairOk(Win, 254u, 1920u, 1080u, 3840u, 2160u) == RKG_DISP_SCALE_OK &&
            RkgDispCalcPathPairOk(Win, 254u, 1920u, 1080u, 2560u, 1440u) == RKG_DISP_SCALE_OK &&
            RkgDispCalcPathPairOk(Win, 254u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_SCALE_OK,
        "target 0 with the esmart2 desktop and a 1080p source: 4k, 1440p and 1080p all keep");
  Check(RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_NONE, 254u, 1920u, 1080u, 3840u, 2160u) != RKG_DISP_SCALE_OK &&
            RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_NONE, 254u, 1920u, 1080u, 2560u, 1440u) != RKG_DISP_SCALE_OK &&
            RkgDispCalcPathPairOk(RKG_DISP_SCALE_WIN_NONE, 254u, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_SCALE_OK,
        "target 0 with FirstPortModeset 0 (window class NONE): only the source's 1920x1080 size keeps");

  // ---- 缩放换模式：4K 源的描述只收 3840×2160 的缓冲（行距 15360，33 177 600 字节），1080p 的旧缓冲不写 ----
  NewWin = RkgDispCalcPort0WinPack(3840u, 2160u, 15360u);
  Check(RkgDispCalcPort0LayerFits(NewWin, &Why) == 1u && Why == NULL,
        "a 4k window has geometry the window registers take: it can be recorded as the description");
  {
    RKG_DISP_DESKFLIP_IN In;

    memset(&In, 0, sizeof(In));
    In.WinW = 3840u;
    In.WinH = 2160u;
    In.WantSeq = 4;
    In.CommitSeq = 4;
    In.BufW = 3840u;
    In.BufH = 2160u;
    In.Pitch = 15360u;
    In.Len = 33177600ull;
    R = RkgDispCalcDeskFlipPlan(&In, NULL);
    Check(R == RKG_DISP_DESKFLIP_TABLE, "3840x2160 source, its 33177600-byte main surface: the whole table (got %u)", R);
    In.BufW = 1920u;
    In.BufH = 1080u;
    In.Pitch = 7680u;
    In.Len = 8294400ull;
    Check(RkgDispCalcDeskFlipPlan(&In, NULL) == RKG_DISP_DESKFLIP_HOLD,
          "3840x2160 source, a 1080p buffer: the window is not written");
  }
}

// =====================================================================================================================
// DSP-HDMI-CLONE clone cofunc：复制源的协同模式枚举——源模式集按已 pin 的目标收窄、缩放支持位按已 pin 的模式算、复制旋转位
// =====================================================================================================================
// 两张目标模式表用开发板实测的两份 EDID 原文建表，做法与 D82 相同（Linkr 256 字节 = 目标 0，Pixio 384 字节 = 目标 1，
// 先按宽高与整数刷新率去重）。窗口类别取开发板实测：`gpudiag disp` 读回 DeskCluster 3、FirstPortModeset 1，两个口的
// 桌面窗口都是 Cluster（CLUSTER2、CLUSTER1）。两组协商序列取自开发板实测：
//   1. 扩展转复制并保留两个目标模式：系统送来目标 1 = 3840×2160、目标 0 = 1920×1080（display-topo 的 supply mode[1]、
//      mode[2]），源模式要 3840×2160，路径缩放源 0→目标 1 为 1（Identity）、源 0→目标 0 为 4（Aspect）。
//   2. 复制已提交（源 1920×1080；目标 1 = 3840×2160 Aspect，目标 0 = 1920×1080 Identity），设置页给复制源列分辨率。
// 对照：拿"本次加进去的第一条"源模式与目标模式代替整个模式集算缩放支持位时，开发板实测的那一行
// "path 0->1 …: src added 10 mode(s) first 1920x1080, tgt added first 3840x2160" 得到的位没有 Identity。
// 判据按系统的规则（dxgkrnl 的 OBTAIN_MODES_ON_SOURCE）：一对（源，目标）同宽高要 Identity 位，不同宽高要任一种非
// Identity 位。旋转的输入取开发板实测的两个值 1（已 pin）与 254（未 pin），另加未定的 0、255 与偏移组合 5。
static uint32_t
CloneBoardTables (RKG_DISP_MODE_DESC *A, uint32_t *NA, RKG_DISP_MODE_DESC *B, uint32_t *NB)
{
  RKG_DISP_EDID_INFO   Info;
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_MODE   Px[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Lk[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Rep[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Fallback;
  RKG_DISP_PHY_ROPLL   Cfg;
  uint32_t             PxOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t             LkOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t             NPx = 0u;
  uint32_t             NLk = 0u;
  uint32_t             N;
  uint32_t             i;

  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  if (RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Lk, RKG_DISP_EDID_MAX_MODES, &NLk) !=
          RKG_DISP_EDID_OK ||
      RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Px, RKG_DISP_EDID_MAX_MODES, &NPx) !=
          RKG_DISP_EDID_OK) {
    return 0u;
  }
  for (i = 0u; i < NLk; i++) {
    LkOk[i] = RkgDispHdptxRopllFromPixelClock(Lk[i].ClockKhz, &Cfg);
  }
  for (i = 0u; i < NPx; i++) {
    PxOk[i] = RkgDispHdptxRopllFromPixelClock(Px[i].ClockKhz, &Cfg);
  }
  Fallback = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  N = RkgDispCalcPort1Modes(Lk, LkOk, NLk, &Fallback, Rep, RKG_DISP_EDID_MAX_MODES);
  *NA = RkgDispCalcPort1ReportModes(Rep, N, Rep, RKG_DISP_EDID_MAX_MODES);
  for (i = 0u; i < *NA; i++) {
    A[i].Width = Rep[i].HDisplay;
    A[i].Height = Rep[i].VDisplay;
    A[i].Pitch = Rep[i].HDisplay * 4u;
    A[i].Format = RKG_DISP_FMT_A8R8G8B8;
  }
  N = RkgDispCalcPort1Modes(Px, PxOk, NPx, &Fallback, Rep, RKG_DISP_EDID_MAX_MODES);
  *NB = RkgDispCalcPort1ReportModes(Rep, N, Rep, RKG_DISP_EDID_MAX_MODES);
  for (i = 0u; i < *NB; i++) {
    B[i].Width = Rep[i].HDisplay;
    B[i].Height = Rep[i].VDisplay;
    B[i].Pitch = Rep[i].HDisplay * 4u;
    B[i].Format = RKG_DISP_FMT_A8R8G8B8;
  }
  return 1u;
}

// 一组尺寸里有没有 W×H。
static uint32_t
CloneHasSize (const RKG_DISP_MODE_DESC *Set, uint32_t Count, uint32_t W, uint32_t H)
{
  uint32_t i;

  for (i = 0u; i < Count; i++) {
    if (Set[i].Width == W && Set[i].Height == H) {
      return 1u;
    }
  }
  return 0u;
}

// 对照用的并集：表 A 再表 B 逐条，同宽高只留第一条；每条要对另一张表有一对可行（同宽高，或按缩放未定时驱动会试的
// Aspect、Stretched、Centered 之一经 RkgDispCalcScalePlan 可行；窗口类别 NONE 只认同宽高）。ClassForB 是表 B 所在目标
// 的窗口类别（核对 A 的条目用），ClassForA 是表 A 所在目标的。1920×1080 挪到第一条。回条数（Out 最多 Max 条）。
static uint32_t
CloneRefFits (uint32_t W, uint32_t H, const RKG_DISP_MODE_DESC *T, uint32_t N, uint32_t Class)
{
  static const uint32_t Kinds[3] = { RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_STRETCHED, RKG_DISP_SCALE_CENTERED };
  RKG_DISP_SCALE_PLAN   P;
  uint32_t              j;
  uint32_t              k;

  for (j = 0u; j < N; j++) {
    if (T[j].Width == W && T[j].Height == H) {
      return 1u;
    }
    if (Class == RKG_DISP_SCALE_WIN_NONE) {
      continue;
    }
    for (k = 0u; k < 3u; k++) {
      if (RkgDispCalcScalePlan(Class, Kinds[k], W, H, T[j].Width, T[j].Height, &P) == RKG_DISP_SCALE_OK) {
        return 1u;
      }
    }
  }
  return 0u;
}

static uint32_t
CloneRefUnion (const RKG_DISP_MODE_DESC *A, uint32_t NA, const RKG_DISP_MODE_DESC *B, uint32_t NB, uint32_t ClassForB,
               uint32_t ClassForA, RKG_DISP_MODE_DESC *Out, uint32_t Max)
{
  uint32_t n = 0u;
  uint32_t i;
  uint32_t j;

  for (i = 0u; i < NA + NB && n < Max; i++) {
    const RKG_DISP_MODE_DESC *M = (i < NA) ? &A[i] : &B[i - NA];
    uint32_t                 Fit = (i < NA) ? CloneRefFits(M->Width, M->Height, B, NB, ClassForB)
                                            : CloneRefFits(M->Width, M->Height, A, NA, ClassForA);

    if (Fit == 0u || CloneHasSize(Out, n, M->Width, M->Height) != 0u) {
      continue;
    }
    Out[n] = *M;
    n++;
  }
  for (j = 1u; j < n; j++) {
    if (Out[j].Width == 1920u && Out[j].Height == 1080u) {
      RKG_DISP_MODE_DESC T = Out[0];

      Out[0] = Out[j];
      Out[j] = T;
      break;
    }
  }
  return n;
}

// 系统对一对（源，目标）的判断：同宽高要 Identity 位，不同宽高要任一种非 Identity 位（OBTAIN_MODES_ON_SOURCE）。
static uint32_t
CloneSystemTakes (uint32_t Bits, uint32_t Sw, uint32_t Sh, uint32_t Tw, uint32_t Th)
{
  if (Sw == Tw && Sh == Th) {
    return ((Bits & RKG_DISP_SCALE_SUP_IDENTITY) != 0u) ? 1u : 0u;
  }
  return ((Bits & 0x1Eu) != 0u) ? 1u : 0u;
}

void
TestCloneCofunc (void)
{
  const uint32_t          CL = RKG_DISP_SCALE_WIN_CLUSTER;   // 开发板实测：DeskCluster 3，两个口都是 Cluster
  const uint32_t          ES = RKG_DISP_SCALE_WIN_ESMART;
  const uint32_t          All = RKG_DISP_SCALE_SUP_IDENTITY | RKG_DISP_SCALE_SUP_CENTERED |
                                RKG_DISP_SCALE_SUP_STRETCHED | RKG_DISP_SCALE_SUP_ARCENTEREDMAX;
  RKG_DISP_MODE_DESC      A[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC      B[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC      S[2u * RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC      U[2u * RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC      K[2u * RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC      Tiny[4];
  RKG_DISP_CLONE_SRC_DROP Drop[8];
  RKG_DISP_CLONE_SRC_DROP D2[2];
  RKG_DISP_SCALE_PLAN     P;
  uint32_t                NA = 0u;
  uint32_t                NB = 0u;
  uint32_t                NS;
  uint32_t                NU;
  uint32_t                NK;
  uint32_t                ND = 0u;
  uint32_t                NDPin = 0u;
  uint32_t                ND2 = 0u;
  uint32_t                Bits;
  uint32_t                Want;
  uint32_t                Bad;
  uint32_t                Use = 0u;
  uint32_t                R;
  uint32_t                i;
  uint32_t                j;

  Section("DSP-HDMI-CLONE clone cofunc");

  Check(CloneBoardTables(A, &NA, B, &NB) == 1u && NA != 0u && NB != 0u,
        "board tables: linkr (target 0) %u mode(s), pixio (target 1) %u mode(s)", NA, NB);

  // ---- 对照：没 pin 时拿第一条源模式与第一条目标模式代替整张表 ----
  Bits = RkgDispCalcScaleSupport(CL, 1920u, 1080u, 3840u, 2160u);
  Check(Bits == (RKG_DISP_SCALE_SUP_CENTERED | RKG_DISP_SCALE_SUP_STRETCHED),
        "board enum line (src added 10 first 1920x1080, tgt added first 3840x2160): the first pair alone gives 0x%02x, "
        "no identity (same aspect ratio: no aspect max either)", Bits);
  Check(CloneSystemTakes(Bits, 3840u, 2160u, 3840u, 2160u) == 0u,
        "with those bits the system cannot use source 3840x2160 on the 3840x2160 target (identity needed)");

  // ---- 两个目标都没 pin（NOPIVOT）：源模式集 = 并集里不超过共同上限的尺寸（开发板那一行的 10 条去掉 4K 与 1440p）----
  NS = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, CL, CL, 0u, 0u, 0u, 0u, 0u, 0u, S, (uint32_t)(sizeof(S) / sizeof(S[0])),
                                      Drop, 8u, &ND);
  NU = CloneRefUnion(A, NA, B, NB, CL, CL, U, (uint32_t)(sizeof(U) / sizeof(U[0])));
  Bad = 0u;
  for (i = 0u, j = 0u; i < NU; i++) {            // 并集按序去掉超过 1920×1200 的条目，应与源模式集逐条相同
    if (U[i].Width > 1920u || U[i].Height > 1200u) {
      continue;
    }
    if (j >= NS || S[j].Width != U[i].Width || S[j].Height != U[i].Height) {
      Bad++;
    }
    j++;
  }
  Check(Bad == 0u && j == NS && NU == 10u && NS == 8u,
        "nothing pinned, cluster on both ports: %u size(s) = the union (%u, the board enum added 10) without the "
        "sizes over the common bound 1920x1200, same order", NS, NU);
  Check(NS != 0u && S[0].Width == 1920u && S[0].Height == 1080u && CloneHasSize(S, NS, 3840u, 2160u) == 0u &&
            CloneHasSize(S, NS, 2560u, 1440u) == 0u && CloneHasSize(S, NS, 1600u, 1200u),
        "the clone source set has no 3840x2160 and no 2560x1440 (the system never commits them), keeps 1600x1200, "
        "first 1920x1080");
  Check(ND == 2u && Drop[0].Result == RKG_DISP_CLONE_REJ_LARGER && Drop[1].Result == RKG_DISP_CLONE_REJ_LARGER &&
            Drop[0].Target == 0u && Drop[1].Target == 0u && Drop[0].PinW == 0u && Drop[1].PinW == 0u,
        "nothing pinned: 2 size(s) left out, both over the common bound and limited by target 0 (linkr), not pinned");
  Check(((Drop[0].Width == 3840u && Drop[0].Height == 2160u) || (Drop[0].Width == 2560u && Drop[0].Height == 1440u)) &&
            ((Drop[1].Width == 3840u && Drop[1].Height == 2160u) || (Drop[1].Width == 2560u && Drop[1].Height == 1440u)) &&
            Drop[0].Width != Drop[1].Width,
        "the two left out are 3840x2160 and 2560x1440 (%ux%u, %ux%u)", Drop[0].Width, Drop[0].Height, Drop[1].Width,
        Drop[1].Height);
  NS = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, ES, ES, 0u, 0u, 0u, 0u, 0u, 0u, S, (uint32_t)(sizeof(S) / sizeof(S[0])),
                                      NULL, 0u, NULL);
  NU = CloneRefUnion(A, NA, B, NB, ES, ES, U, (uint32_t)(sizeof(U) / sizeof(U[0])));
  Check(NS + 2u == NU && NS != 0u && CloneHasSize(S, NS, 3840u, 2160u) == 0u && CloneHasSize(S, NS, 2560u, 1440u) == 0u,
        "nothing pinned, esmart on both ports: %u size(s), the union (%u) without 4k and 1440p", NS, NU);
  NS = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, RKG_DISP_SCALE_WIN_NONE, ES, 0u, 0u, 0u, 0u, 0u, 0u, S,
                                      (uint32_t)(sizeof(S) / sizeof(S[0])), NULL, 0u, NULL);
  NU = CloneRefUnion(A, NA, B, NB, ES, RKG_DISP_SCALE_WIN_NONE, U, 32u);
  Check(NS == NU && NS == 8u && CloneHasSize(S, NS, 3840u, 2160u) == 0u,
        "target 0 identity only (FirstPortModeset 0): linkr's own %u size(s), no 4k (union %u)", NS, NU);

  // ---- 没 pin 时的缩放支持位：按两侧的模式集逐对求并 ----
  NS = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, CL, CL, 0u, 0u, 0u, 0u, 0u, 0u, S, (uint32_t)(sizeof(S) / sizeof(S[0])),
                                      NULL, 0u, NULL);
  Bits = RkgDispCalcScaleSupportSets(CL, 0u, 0u, S, NS, 0u, 0u, B, NB);
  Check(Bits == All, "nopivot, path 0->1 (clone set x pixio table): bits 0x%02x, identity and the three scalings", Bits);
  Want = 0u;
  for (i = 0u; i < NS; i++) {
    for (j = 0u; j < NB; j++) {
      Want |= RkgDispCalcScaleSupport(CL, S[i].Width, S[i].Height, B[j].Width, B[j].Height);
    }
  }
  Check(Bits == Want, "the bits are the union over every (source, target) pair (brute force 0x%02x)", Want);
  Bits = RkgDispCalcScaleSupportSets(CL, 0u, 0u, S, NS, 0u, 0u, A, NA);
  Check(Bits == All, "nopivot, path 0->0 (clone set x linkr table): bits 0x%02x", Bits);
  Check(RkgDispCalcScaleSupportSets(CL, 0u, 0u, B, NB, 0u, 0u, B, NB) == All,
        "single path 0->1 with nothing pinned (pixio x pixio): all four, not identity only from the first pair");

  // ---- 协商序列 1：两个目标都已 pin（目标 1 = 3840×2160，目标 0 = 1920×1080），源没 pin ----
  NK = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, CL, CL, 0u, 0u, 1920u, 1080u, 3840u, 2160u, K,
                                      (uint32_t)(sizeof(K) / sizeof(K[0])), Drop, 8u, &ND);
  Check(CloneHasSize(K, NK, 3840u, 2160u) == 0u && CloneHasSize(K, NK, 2560u, 1440u) == 0u &&
            CloneHasSize(K, NK, 1920u, 1080u) && K[0].Width == 1920u && K[0].Height == 1080u,
        "both targets pinned (4k / 1080p): the source set has 1920x1080 first, no 3840x2160 and no 2560x1440 (over the "
        "common bound; %u size(s))", NK);
  Bad = 0u;
  for (i = 0u; i < NK; i++) {
    RKG_DISP_MODE_DESC Pin0 = { 1920u, 1080u, 7680u, RKG_DISP_FMT_A8R8G8B8 };
    RKG_DISP_MODE_DESC Pin1 = { 3840u, 2160u, 15360u, RKG_DISP_FMT_A8R8G8B8 };
    uint32_t           Ok0 = CloneRefFits(K[i].Width, K[i].Height, &Pin0, 1u, CL);
    uint32_t           Ok1 = CloneRefFits(K[i].Width, K[i].Height, &Pin1, 1u, CL);

    if (!Ok0 || !Ok1) {
      Bad++;
    }
    if (CloneSystemTakes(RkgDispCalcScaleSupportSets(CL, K[i].Width, K[i].Height, NULL, 0u, 3840u, 2160u, NULL, 0u),
                         K[i].Width, K[i].Height, 3840u, 2160u) == 0u ||
        CloneSystemTakes(RkgDispCalcScaleSupportSets(CL, K[i].Width, K[i].Height, NULL, 0u, 1920u, 1080u, NULL, 0u),
                         K[i].Width, K[i].Height, 1920u, 1080u) == 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "every size in that set is feasible on both pinned targets and passes the system's bit rule on "
        "both paths (violations %u)", Bad);
  Bad = 0u;
  Want = 0u;                                     // 超过共同上限而没收的条数
  for (i = 0u; i < ND && i < 8u; i++) {
    uint32_t Tw = (Drop[i].Target == 0u) ? 1920u : 3840u;
    uint32_t Th = (Drop[i].Target == 0u) ? 1080u : 2160u;

    if (Drop[i].PinW != Tw || Drop[i].PinH != Th || Drop[i].Result == RKG_DISP_SCALE_OK ||
        CloneHasSize(K, NK, Drop[i].Width, Drop[i].Height)) {
      Bad++;
    }
    if (Drop[i].Result == RKG_DISP_CLONE_REJ_LARGER) {
      Want++;
      if (Drop[i].Target != 0u || (Drop[i].Width <= 1920u && Drop[i].Height <= 1200u)) {
        Bad++;
      }
    } else if (RkgDispCalcScalePlan(CL, RKG_DISP_SCALE_ARCENTEREDMAX, Drop[i].Width, Drop[i].Height, Tw, Th, &P) !=
               Drop[i].Result) {
      Bad++;
    }
  }
  NDPin = ND;
  Check(ND == 2u && Want == 2u && Bad == 0u && NK + ND == 10u,
        "%u size(s) left out: both over the common bound (target 0, pinned 1920x1080); every other size fits both "
        "pinned targets with one of the three scalings (the reject reason check stays for any other: e.g. (e.g. %ux%u on target %u: %s); kept + left out = the 10 nopivot sizes "
        "(violations %u)", ND, Drop[0].Width, Drop[0].Height, Drop[0].Target, RkgDispCalcScaleName(Drop[0].Result),
        Bad);
  Bits = RkgDispCalcScaleSupportSets(CL, 0u, 0u, K, NK, 3840u, 2160u, B, NB);
  Check((Bits & RKG_DISP_SCALE_SUP_IDENTITY) == 0u && (Bits & RKG_DISP_SCALE_SUP_ARCENTEREDMAX) != 0u,
        "source not pinned, target 1 pinned 4k: path 0->1 bits 0x%02x, aspect but no identity (no 4k source left)",
        Bits);
  Bits = RkgDispCalcScaleSupportSets(CL, 0u, 0u, K, NK, 1920u, 1080u, A, NA);
  Check((Bits & RKG_DISP_SCALE_SUP_IDENTITY) != 0u && (Bits & RKG_DISP_SCALE_SUP_ARCENTEREDMAX) != 0u,
        "source not pinned, target 0 pinned 1080p: path 0->0 bits 0x%02x have identity and aspect", Bits);

  // 系统 pin 上要的源 3840×2160 之后：两条路径的支持位只按这一对算
  Bits = RkgDispCalcScaleSupportSets(CL, 3840u, 2160u, K, NK, 3840u, 2160u, B, NB);
  Check(Bits == RKG_DISP_SCALE_SUP_IDENTITY, "source 4k and target 1 4k pinned: identity only (0x%02x)", Bits);
  Bits = RkgDispCalcScaleSupportSets(CL, 3840u, 2160u, K, NK, 1920u, 1080u, A, NA);
  Check(Bits == RKG_DISP_SCALE_SUP_STRETCHED,
        "source 4k and target 0 1080p pinned: stretched only (same aspect ratio), no identity, no centered (0x%02x)",
        Bits);
  R = RkgDispCalcPathScale(1u, CL, 3840u, 2160u, 3840u, 2160u, &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_IDENTITY,
        "is supported, path 0->1 as supplied (scaling 1, 4k -> 4k): identity");
  R = RkgDispCalcPathScale(4u, CL, 3840u, 2160u, 1920u, 1080u, &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_ARCENTEREDMAX && P.DstW == 1920u && P.DstH == 1080u &&
            P.FactorX == 0x2002u && P.Skip == RKG_DISP_SCALE_SKIP_2,
        "is supported, path 0->0 as supplied (scaling 4, source 4k larger than the 1080p target): aspect, full rect, "
        "x factor 0x%04x, skip 2", P.FactorX);
  R = RkgDispCalcPathScale(254u, CL, 3840u, 2160u, 1920u, 1080u, &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_ARCENTEREDMAX,
        "is supported, path 0->0 scaling unpinned (254) with source 4k: aspect");
  R = RkgDispCalcPathScale(4u, ES, 3840u, 2160u, 1920u, 1080u, &P, &Use);
  Check(R == RKG_DISP_PATH_SCALE_OK && Use == RKG_DISP_SCALE_ARCENTEREDMAX,
        "the same path on an esmart desktop window (DeskCluster bit0 0): aspect");
  Bad = 0u;
  for (i = 0u; i < NA; i++) {
    if (((RkgDispCalcPathPairOk(CL, 254u, 3840u, 2160u, A[i].Width, A[i].Height) == RKG_DISP_SCALE_OK) ? 1u : 0u) !=
        ((RkgDispCalcScaleSupport(CL, 3840u, 2160u, A[i].Width, A[i].Height) != 0u) ? 1u : 0u)) {
      Bad++;
    }
  }
  Check(RkgDispCalcPathPairOk(CL, 254u, 3840u, 2160u, 1920u, 1080u) == RKG_DISP_SCALE_OK && Bad == 0u,
        "source 4k pinned (source pivot or the second clone path): linkr's 1920x1080 stays in the target set");

  // ---- 协商序列 2：已提交的复制（源 1920×1080，目标 1 = 4K，目标 0 = 1080p）再列源模式 ----
  Bits = RkgDispCalcScaleSupportSets(CL, 1920u, 1080u, K, NK, 3840u, 2160u, B, NB);
  Check(Bits == (RKG_DISP_SCALE_SUP_CENTERED | RKG_DISP_SCALE_SUP_STRETCHED),
        "source 1080p and target 1 4k pinned (target 1 pivot): 0x%02x, no identity, no aspect max (same aspect "
        "ratio); taking the pivot's size as 0 would report all four", Bits);
  Bits = RkgDispCalcScaleSupportSets(CL, 1920u, 1080u, K, NK, 1920u, 1080u, A, NA);
  Check(Bits == RKG_DISP_SCALE_SUP_IDENTITY,
        "source 1080p and target 0 1080p pinned (target 0 pivot): identity only (0x%02x); a non-identity pin on equal "
        "sizes is refused inside dxgkrnl", Bits);
  Bad = 0u;
  for (i = 0u; i < NK; i++) {
    uint32_t B1 = RkgDispCalcScaleSupportSets(CL, K[i].Width, K[i].Height, NULL, 0u, 3840u, 2160u, NULL, 0u);
    uint32_t B0 = RkgDispCalcScaleSupportSets(CL, K[i].Width, K[i].Height, NULL, 0u, 1920u, 1080u, NULL, 0u);

    if (CloneSystemTakes(B1, K[i].Width, K[i].Height, 3840u, 2160u) == 0u ||
        CloneSystemTakes(B0, K[i].Width, K[i].Height, 1920u, 1080u) == 0u) {
      Bad++;
    }
  }
  Check(NK >= 3u && Bad == 0u,
        "listing the committed clone: all %u source size(s) are usable on both paths by the system's bit rule "
        "(violations %u)", NK, Bad);
  Bits = RkgDispCalcScaleSupportSets(CL, 0u, 0u, K, NK, 1920u, 1080u, A, NA);
  Check((Bits & 0x1Eu) != 0u && (Bits & RKG_DISP_SCALE_SUP_IDENTITY) != 0u,
        "the second clone path (source shared, not pinned) uses the clone set: 0x%02x", Bits);

  // ---- 窗口类别 NONE、空表与边界 ----
  Check(RkgDispCalcScaleSupportSets(RKG_DISP_SCALE_WIN_NONE, 0u, 0u, K, NK, 0u, 0u, A, NA) ==
            RKG_DISP_SCALE_SUP_IDENTITY &&
            RkgDispCalcScaleSupportSets(RKG_DISP_SCALE_WIN_NONE, 3840u, 2160u, NULL, 0u, 1920u, 1080u, NULL, 0u) ==
                RKG_DISP_SCALE_SUP_IDENTITY,
        "window class none (FirstPortModeset 0): identity only, as before");
  Check(RkgDispCalcScaleSupportSets(CL, 1920u, 1080u, NULL, 0u, 0u, 0u, NULL, 0u) == All &&
            RkgDispCalcScaleSupportSets(CL, 0u, 0u, NULL, 5u, 3840u, 2160u, NULL, 0u) == All,
        "an unpinned side without a table: all four (nothing known about that mode set)");
  Tiny[0].Width = 0u;
  Tiny[0].Height = 0u;
  Tiny[1].Width = 3840u;
  Tiny[1].Height = 2160u;
  Check(RkgDispCalcScaleSupportSets(CL, 3840u, 2160u, NULL, 0u, 0u, 0u, Tiny, 2u) == RKG_DISP_SCALE_SUP_IDENTITY,
        "zero-size table entries are skipped: 4k source over {0x0, 4k}: identity only");
  Tiny[0].Width = 320u;
  Tiny[0].Height = 180u;
  Check(RkgDispCalcScaleSupportSets(CL, 1920u, 1080u, NULL, 0u, 0u, 0u, Tiny, 1u) == 0u,
        "no feasible pair (1080p over a 320x180 target on cluster, 6x): no bit at all");
  Check(RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, CL, CL, 0u, 0u, 0u, 0u, 0u, 0u, NULL, 32u, Drop, 8u, &ND) == 0u &&
            ND == 0u &&
            RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, CL, CL, 0u, 0u, 0u, 0u, 0u, 0u, S, 0u, NULL, 0u, NULL) == 0u,
        "null output or capacity 0: nothing written, 0 returned, drop count 0");
  NS = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, CL, CL, 0u, 0u, 1920u, 1080u, 3840u, 2160u, S, 3u, D2, 1u, &ND2);
  Check(NS == 3u && ND2 == NDPin && D2[0].Width == Drop[0].Width && D2[0].Height == Drop[0].Height &&
            S[0].Width == 1920u && S[0].Height == 1080u,
        "capacity 3 and one drop slot: 3 written, the drop count is still %u, first drop the same", ND2);
  Want = 0u;
  for (i = 0u; i < NB; i++) {
    if (CloneHasSize(B, i, B[i].Width, B[i].Height) == 0u) {
      Want++;                                    // pixio 表里不同的尺寸数
    }
  }
  NS = RkgDispCalcCloneSrcModesPinned(NULL, 5u, B, NB, CL, CL, 0u, 0u, 0u, 0u, 0u, 0u, S,
                                      (uint32_t)(sizeof(S) / sizeof(S[0])), NULL, 0u, &ND2);
  Check(NS == 0u && ND2 == Want,
        "no target 0 table: no size fits target 0, each of pixio's %u distinct size(s) is left out once (%u)", Want,
        ND2);
  NS = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, CL, CL, 0u, 0u, 0u, 0u, 100u, 100u, S,
                                      (uint32_t)(sizeof(S) / sizeof(S[0])), Drop, 8u, &ND2);
  Check(NS == 0u && ND2 != 0u && Drop[0].Target == 1u && Drop[0].PinW == 100u &&
            Drop[0].Result == RKG_DISP_SCALE_REJ_LIMIT,
        "target 1 pinned at 100x100 on cluster: nothing fits (every size over 4x), the caller falls back to the "
        "target 0 table and writes W");

  // ---- 复制旋转：另一条路径已 pin 时只报同一个角度 ----
  Check(RkgDispCalcCloneRotSupport(254u) == 0xFu && RkgDispCalcCloneRotSupport(0u) == 0xFu &&
            RkgDispCalcCloneRotSupport(255u) == 0xFu && RkgDispCalcCloneRotSupport(5u) == 0xFu,
        "partner rotation unpinned (board 254), none (0), not specified (255) or an offset combination (5): all four");
  Check(RkgDispCalcCloneRotSupport(1u) == 0x1u && RkgDispCalcCloneRotSupport(2u) == 0x2u &&
            RkgDispCalcCloneRotSupport(3u) == 0x4u && RkgDispCalcCloneRotSupport(4u) == 0x8u,
        "partner rotation pinned (board 1 = identity; 90/180/270): only that one");
  Bad = 0u;
  for (i = 0u; i <= 5u; i++) {
    uint32_t Partner = (i == 5u) ? 254u : i;
    uint32_t Rb = RkgDispCalcCloneRotSupport(Partner);

    for (j = 0u; j < 4u; j++) {
      if ((Rb & (1u << j)) != 0u && RkgDispCalcCloneRotCheck(j + 1u, Partner) == 0u) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u, "every reported rotation passes the clone rotation check against the partner (violations %u)", Bad);
}

// DSP-HDMI-CLONE clone source bound：复制源尺寸的共同上限
// =====================================================================================================================
// 系统提交复制时（SetDisplayConfig 与设置页）按复制组每台显示器的监视器源模式取最大宽、最大高，组内逐维取小，源模式集里
// 超过它的源模式不选（dxgkrnl 的选源逻辑，反汇编）。开发板实测：Linkr（目标 0，最大 1920×1080、另有 1600×1200）与
// Pixio（目标 1，3840×2160）复制，两次提交都没有一次 pin 源 3840×2160，系统选了源模式集的 1920×1080；设置页在复制时
// 列出了 3840×2160，选后提示无法保存。输入取开发板实测的两份 EDID 建表（同 D124），另加构造的两组表核对"逐维取最大、
// 逐维取小"与"超出的那一维由哪个目标限住"。
void
TestCloneSrcBound (void)
{
  const uint32_t          CL = RKG_DISP_SCALE_WIN_CLUSTER;
  RKG_DISP_MODE_DESC      A[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC      B[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC      S[2u * RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_MODE_DESC      T0[3];
  RKG_DISP_MODE_DESC      T1[3];
  RKG_DISP_CLONE_SRC_DROP Drop[8];
  uint32_t                NA = 0u;
  uint32_t                NB = 0u;
  uint32_t                NS;
  uint32_t                ND = 0u;
  uint32_t                W = 0u;
  uint32_t                H = 0u;
  uint32_t                W2 = 0u;
  uint32_t                H2 = 0u;
  uint32_t                Bad;
  uint32_t                i;

  Section("DSP-HDMI-CLONE clone source bound");

  Check(CloneBoardTables(A, &NA, B, &NB) == 1u && NA != 0u && NB != 0u,
        "board tables: linkr (target 0) %u mode(s), pixio (target 1) %u mode(s)", NA, NB);

  // ---- 开发板的两台显示器 ----
  Check(RkgDispCalcCloneSrcBound(A, NA, B, NB, &W, &H) == 1u && W == 1920u && H == 1200u,
        "linkr + pixio: common bound %ux%u (linkr's widest 1920 and tallest 1200 from 1600x1200; pixio 3840x2160)", W,
        H);
  Check(RkgDispCalcCloneSrcBound(B, NB, A, NA, &W2, &H2) == 1u && W2 == W && H2 == H,
        "the bound does not depend on which target is which (%ux%u)", W2, H2);
  Check(RkgDispCalcCloneSrcBound(A, NA, NULL, 0u, &W, &H) == 1u && W == 1920u && H == 1200u &&
            RkgDispCalcCloneSrcBound(NULL, 0u, B, NB, &W2, &H2) == 1u && W2 == 3840u && H2 == 2160u,
        "one table only: that table's largest (linkr %ux%u, pixio %ux%u)", W, H, W2, H2);
  W = 7u;
  H = 7u;
  Check(RkgDispCalcCloneSrcBound(NULL, 3u, NULL, 0u, &W, &H) == 0u && W == 0u && H == 0u &&
            RkgDispCalcCloneSrcBound(A, NA, B, NB, NULL, NULL) == 1u,
        "no table at all: 0, bound 0x0; null outputs are allowed");

  // 每条收进来的尺寸都不超过上限，没收的里超过上限的都标 LARGER，而且正是并集里超过上限的那几条
  NS = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, CL, CL, 0u, 0u, 0u, 0u, 0u, 0u, S, (uint32_t)(sizeof(S) / sizeof(S[0])),
                                      Drop, 8u, &ND);
  Bad = 0u;
  for (i = 0u; i < NS; i++) {
    if (S[i].Width > 1920u || S[i].Height > 1200u) {
      Bad++;
    }
  }
  for (i = 0u; i < ND && i < 8u; i++) {
    if ((Drop[i].Result == RKG_DISP_CLONE_REJ_LARGER) != (Drop[i].Width > 1920u || Drop[i].Height > 1200u)) {
      Bad++;
    }
  }
  Check(Bad == 0u && NS == 8u && ND == 2u,
        "board, nothing pinned: %u kept all within 1920x1200, %u left out, LARGER exactly for the oversize ones "
        "(violations %u)", NS, ND, Bad);
  NS = RkgDispCalcCloneSrcModesPinned(A, NA, B, NB, CL, CL, 0u, 0u, 1920u, 1080u, 3840u, 2160u, S,
                                      (uint32_t)(sizeof(S) / sizeof(S[0])), Drop, 8u, &ND);
  Check(NS == 8u && CloneHasSize(S, NS, 3840u, 2160u) == 0u && S[0].Width == 1920u && S[0].Height == 1080u,
        "board, both targets pinned as display-topo -KeepTargetModes supplied (target 0 1080p, target 1 4k): %u "
        "size(s), first 1920x1080, no 4k (the system picked 1920x1080 on the board)", NS);
  Check(RKG_DISP_CLONE_REJ_LARGER != RKG_DISP_SCALE_OK && RKG_DISP_CLONE_REJ_LARGER != RKG_DISP_SCALE_REJ_PARAM &&
            RKG_DISP_CLONE_REJ_LARGER != RKG_DISP_SCALE_REJ_LIMIT &&
            RKG_DISP_CLONE_REJ_LARGER != RKG_DISP_SCALE_REJ_SRCW &&
            RKG_DISP_CLONE_REJ_LARGER != RKG_DISP_SCALE_REJ_ODD &&
            RKG_DISP_CLONE_REJ_LARGER != RKG_DISP_SCALE_REJ_MISMATCH,
        "the clone reject code %u does not collide with the scale plan's codes", RKG_DISP_CLONE_REJ_LARGER);

  // ---- 逐维取最大、逐维取小：1920×1200 在 Linkr 一类的表（1920×1080 与 1600×1200）下不超上限 ----
  memset(T0, 0, sizeof(T0));
  memset(T1, 0, sizeof(T1));
  T0[0].Width = 1920u;
  T0[0].Height = 1080u;
  T0[1].Width = 1600u;
  T0[1].Height = 1200u;
  T1[0].Width = 3840u;
  T1[0].Height = 2160u;
  T1[1].Width = 1920u;
  T1[1].Height = 1200u;
  Check(RkgDispCalcCloneSrcBound(T0, 2u, T1, 2u, &W, &H) == 1u && W == 1920u && H == 1200u,
        "per-axis largest: {1920x1080, 1600x1200} gives 1920 wide and 1200 tall; bound %ux%u", W, H);
  NS = RkgDispCalcCloneSrcModesPinned(T0, 2u, T1, 2u, CL, CL, 0u, 0u, 0u, 0u, 0u, 0u, S, 8u, Drop, 8u, &ND);
  Check(NS == 3u && CloneHasSize(S, NS, 1920u, 1200u) && CloneHasSize(S, NS, 3840u, 2160u) == 0u && ND == 1u &&
            Drop[0].Width == 3840u && Drop[0].Result == RKG_DISP_CLONE_REJ_LARGER && Drop[0].Target == 0u,
        "1920x1200 is within the bound and kept (scaled on target 0); 3840x2160 left out, limited by target 0 (%u kept, "
        "%u left out)", NS, ND);

  // ---- 超出的那一维由哪个目标限住：目标 0 宽 2560 高 1080，目标 1 宽 1920 高 1440，上限 1920×1080 ----
  memset(T0, 0, sizeof(T0));
  memset(T1, 0, sizeof(T1));
  T0[0].Width = 2560u;
  T0[0].Height = 1080u;
  T0[1].Width = 0u;                              // 宽高为 0 的条目不参与
  T0[1].Height = 0u;
  T1[0].Width = 1920u;
  T1[0].Height = 1440u;
  T1[1].Width = 1920u;
  T1[1].Height = 1080u;
  Check(RkgDispCalcCloneSrcBound(T0, 2u, T1, 2u, &W, &H) == 1u && W == 1920u && H == 1080u,
        "target 0 {2560x1080, 0x0}, target 1 {1920x1440, 1920x1080}: bound %ux%u, the zero entry skipped", W, H);
  NS = RkgDispCalcCloneSrcModesPinned(T0, 2u, T1, 2u, CL, CL, 0u, 0u, 0u, 0u, 0u, 0u, S, 8u, Drop, 8u, &ND);
  Check(NS == 1u && S[0].Width == 1920u && S[0].Height == 1080u && ND == 2u &&
            Drop[0].Width == 2560u && Drop[0].Target == 1u && Drop[0].Result == RKG_DISP_CLONE_REJ_LARGER &&
            Drop[1].Width == 1920u && Drop[1].Height == 1440u && Drop[1].Target == 0u &&
            Drop[1].Result == RKG_DISP_CLONE_REJ_LARGER,
        "2560x1080 is too wide for target 1, 1920x1440 too tall for target 0; only 1920x1080 kept");
  NS = RkgDispCalcCloneSrcModesPinned(T0, 2u, T1, 2u, CL, CL, 0u, 0u, 0u, 0u, 1920u, 1080u, S, 8u, Drop, 8u, &ND);
  Check(NS == 1u && ND == 2u && Drop[0].Target == 1u && Drop[0].PinW == 1920u && Drop[0].PinH == 1080u &&
            Drop[1].Target == 0u && Drop[1].PinW == 0u,
        "target 1 pinned 1080p: the drop carries the limiting target's pin (target 1 1920x1080, target 0 none)");
}

// 第二个口的模式取 Pixio 的板上 EDID（kPixioModes：[0] 1920x1080@60、[1] 2560x1440、[5] 1280x720@60），第一个口取 Linkr 的
// 板上 EDID 现场解析出的那几条，固件时序取板上冷开机读回的 VP2 时序（与 D32 同一组）。开发板实测：第一个口从 1920x1080@60
// 换 1024x768@30（32 500 kHz）在第 4 步 PHY0 lane 失败、写回了快照（开发板实测）。
void
TestCommitFailBack (void)
{
  static const uint32_t kHt = 0x0898002Cu;
  static const uint32_t kHact = 0x00C00840u;
  static const uint32_t kVt = 0x04650005u;
  static const uint32_t kVact = 0x00290461u;
  static const uint32_t kDspCtrl = 0x0000000Fu;
  // 第一个口要用的四条 Linkr 模式（宽、高、刷新率）：固件模式 1080p60、判据 2 的 720p60 与 1600x1200@30、板上失败过的 1024x768@30
  static const uint32_t kWant[4][3] = { { 1920u, 1080u, 60u }, { 1280u, 720u, 60u }, { 1600u, 1200u, 30u }, { 1024u, 768u, 30u } };
  // 两个口的结果合成 Commit 的结论：{ 端口 0, 端口 1, 期望的失败, 期望的要换回位图 }
  static const uint32_t kCommit[][4] = {
    { RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_SAME, 0u, 0x0u },
    { RKG_DISP_MODESET_OK, RKG_DISP_MODESET_SAME, 0u, 0x0u },
    { RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_OK, 0u, 0x0u },
    { RKG_DISP_MODESET_OK, RKG_DISP_MODESET_OK, 0u, 0x0u },
    { RKG_DISP_MODESET_BACK, RKG_DISP_MODESET_SAME, 1u, 0x0u },     // 第一个口失败、已回到提交前
    { RKG_DISP_MODESET_LOST, RKG_DISP_MODESET_SAME, 1u, 0x0u },     // 第一个口失败、换不回
    { RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_BACK, 1u, 0x0u },     // 第二个口失败、已回到提交前
    { RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_LOST, 1u, 0x0u },     // 第二个口失败、停在 1080p60 或关输出
    { RKG_DISP_MODESET_BACK, RKG_DISP_MODESET_OK, 1u, 0x2u },       // 两个目标一失败一成功：第二个口也换回
    { RKG_DISP_MODESET_LOST, RKG_DISP_MODESET_OK, 1u, 0x2u },
    { RKG_DISP_MODESET_OK, RKG_DISP_MODESET_BACK, 1u, 0x1u },       // 反过来的一格（提交顺序里不会出现，判据照样给出）
    { RKG_DISP_MODESET_REFUSED, RKG_DISP_MODESET_SAME, 1u, 0x0u },  // 不动硬件的失败也判失败
    { RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_REFUSED, 1u, 0x0u },
    { RKG_DISP_MODESET_REFUSED, RKG_DISP_MODESET_OK, 1u, 0x2u },
    { 9u, RKG_DISP_MODESET_SAME, 1u, 0x0u },                         // 不认识的取值按失败
  };
  RKG_DISP_EDID_MODE Vic16;
  RKG_DISP_EDID_MODE Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE Lk[4];
  RKG_DISP_EDID_INFO Info;
  const RKG_DISP_EDID_MODE *Px1080 = &kPixioModes[0];
  const RKG_DISP_EDID_MODE *Px1440 = &kPixioModes[1];
  const RKG_DISP_EDID_MODE *Px720 = &kPixioModes[5];
  uint32_t Count = 0u;
  uint32_t Found = 0u;
  uint32_t Snap;
  uint32_t Idx;
  uint32_t Hz;
  uint32_t Exact;
  uint32_t Mask;
  uint32_t R[2];
  uint32_t I;

  Section("DSP-TOP-MODE commit fail back");

  Check(RkgDispEdidModeFromVic(16u, &Vic16) != 0 && RkgDispCalcModeSame(&Vic16, Px1080) == 1u &&
            RkgDispCalcModeSame(&Vic16, Px720) == 0u,
        "vic 16 is the same timing as the pixio 1920x1080@60 (the 1080p60 fallback and that pre-commit mode coincide)");

  // ---- 第二个口：请求 → 提交前 → 1080p60 ----------------------------------------------------------------------------
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_NONE, Px720, Px1080, &Vic16) == RKG_DISP_P1TRY_REQUEST &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, Px720, Px1080, &Vic16) == RKG_DISP_P1TRY_BACK &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_BACK, Px720, Px1080, &Vic16) == RKG_DISP_P1TRY_NONE,
        "pixio 1080p60 -> 720p60 (board criterion 3): the request, then back to 1080p60; no second 1080p60 try "
        "(the pre-commit mode is the fallback)");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, Px720, Px1440, &Vic16) == RKG_DISP_P1TRY_BACK &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_BACK, Px720, Px1440, &Vic16) == RKG_DISP_P1TRY_FALLBACK &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_FALLBACK, Px720, Px1440, &Vic16) == RKG_DISP_P1TRY_NONE,
        "pixio 2560x1440 -> 720p60: request, back to 2560x1440, then 1080p60, then none");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, Px720, NULL, &Vic16) == RKG_DISP_P1TRY_FALLBACK,
        "no pre-commit mode (port 1 had no output of its own): request, then 1080p60 as before");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, Px1440, Px1440, &Vic16) == RKG_DISP_P1TRY_FALLBACK,
        "pre-commit mode equal to the request: skipped, 1080p60 next");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, &Vic16, NULL, &Vic16) == RKG_DISP_P1TRY_FALLBACK,
        "1080p60 requested, no pre-commit mode: 1080p60 is tried once more, as before");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, Px720, NULL, NULL) == RKG_DISP_P1TRY_NONE &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, Px720, Px1080, NULL) == RKG_DISP_P1TRY_BACK &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_BACK, Px720, Px1080, NULL) == RKG_DISP_P1TRY_NONE,
        "no vic 16 in the table: the fallback is skipped");
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_NONE, NULL, Px1080, &Vic16) == RKG_DISP_P1TRY_NONE &&
            RkgDispCalcPort1NextTry(7u, Px720, Px1080, &Vic16) == RKG_DISP_P1TRY_NONE,
        "no requested mode, or an unknown failed try: no try");
  Check(RkgDispCalcPort1TryResult(RKG_DISP_P1TRY_REQUEST) == RKG_DISP_MODESET_OK &&
            RkgDispCalcPort1TryResult(RKG_DISP_P1TRY_BACK) == RKG_DISP_MODESET_BACK &&
            RkgDispCalcPort1TryResult(RKG_DISP_P1TRY_FALLBACK) == RKG_DISP_MODESET_LOST &&
            RkgDispCalcPort1TryResult(RKG_DISP_P1TRY_NONE) == RKG_DISP_MODESET_LOST &&
            RkgDispCalcPort1TryResult(9u) == RKG_DISP_MODESET_LOST,
        "port 1 result: request -> ok, back -> back, 1080p60 or none -> lost (not the pre-commit mode)");

  // ---- 第一个口：写回快照之后怎样回到提交前的模式 -------------------------------------------------------------------
  Check(EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count) ==
            RKG_DISP_EDID_OK, "linkr (board): the edid parses (%u modes)", Count);
  for (I = 0u; I < 4u; I++) {
    Idx = 0u;
    Hz = 0u;
    Exact = 0u;
    if (HostPick(Modes, Count, kWant[I][0], kWant[I][1], kWant[I][2], &Idx, &Hz, &Exact) != 0u &&
        Exact != 0u) {
      Lk[I] = Modes[Idx];
      Found++;
    } else {
      memset(&Lk[I], 0, sizeof(Lk[I]));
    }
  }
  Check(Found == 4u && Lk[0].ClockKhz == 148500u && Lk[1].ClockKhz == 74250u && Lk[2].ClockKhz == 81000u &&
            Lk[3].ClockKhz == 32500u,
        "linkr (board): 1080p60 148500, 720p60 74250, 1600x1200@30 81000 and 1024x768@30 32500 khz are in the table "
        "(found %u, 1024x768 at %u khz)", Found, Lk[3].ClockKhz);
  Snap = RkgDispCalcPort0SnapClockKhz(1u, kHt, kHact, kVt, kVact, kDspCtrl, 0u);
  // 判据 1：固件 1080p60 换 720p60（或板上的 1024x768@30）失败、写回快照之后 Port0AppliedValid = 0、PHY0 重走成功（标志 0）
  Check(Snap == 148500u &&
            RkgDispCalcPort0Back(1u, RkgDispCalcPort0KeepFw(&Lk[0], 0u, 0u, Snap, 1u, kHt, kHact, kVt, kVact, kDspCtrl),
                                 0u) == RKG_DISP_P0BACK_RECORD,
        "pre-commit 1080p60 = the firmware timing restored by the snapshot write back: record it again, no second mode "
        "change (board criterion 1; also the board's 1024x768@30 failure)");
  // 判据 2：720p60 换 1600x1200@30 失败、写回快照（固件 1080p60）之后要换回 720p60
  Check(RkgDispCalcPort0Back(1u, RkgDispCalcPort0KeepFw(&Lk[1], 0u, 0u, Snap, 1u, kHt, kHact, kVt, kVact, kDspCtrl),
                             0u) == RKG_DISP_P0BACK_SETMODE,
        "pre-commit 720p60 differs from the firmware 1080p60: change back along the same six steps (board criterion 2)");
  Check(RkgDispCalcPort0Back(1u, RkgDispCalcPort0KeepFw(&Lk[0], 0u, 1u, Snap, 1u, kHt, kHact, kVt, kVact, kDspCtrl),
                             0u) == RKG_DISP_P0BACK_SETMODE,
        "pre-commit 1080p60 but the phy0 relock of the write back failed (Port0PhyTouched 1): change back, not record");
  Check(RkgDispCalcPort0Back(1u, RkgDispCalcPort0KeepFw(&Lk[0], 0u, 0u, 0u, 1u, kHt, kHact, kVt, kVact, kDspCtrl),
                             0u) == RKG_DISP_P0BACK_SETMODE,
        "snapshot clock 0: the firmware timing is not known, change back (the mode switch then refuses at step 0)");
  Check(RkgDispCalcPort0Back(0u, 0u, 0u) == RKG_DISP_P0BACK_DONE && RkgDispCalcPort0Back(0u, 1u, 0u) == RKG_DISP_P0BACK_DONE &&
            RkgDispCalcPort0Back(0u, 0u, 1u) == RKG_DISP_P0BACK_NONE && RkgDispCalcPort0Back(0u, 1u, 1u) == RKG_DISP_P0BACK_NONE &&
            RkgDispCalcPort0Back(1u, 0u, 0u) == RKG_DISP_P0BACK_SETMODE &&
            RkgDispCalcPort0Back(1u, 0u, 1u) == RKG_DISP_P0BACK_SETMODE &&
            RkgDispCalcPort0Back(1u, 1u, 0u) == RKG_DISP_P0BACK_RECORD && RkgDispCalcPort0Back(1u, 1u, 1u) == RKG_DISP_P0BACK_RECORD,
        "the 8 cells (prev valid x prev is firmware x now valid): done done none none setmode setmode record record");

  // ---- 两个口的结果合成 Commit 的结论 --------------------------------------------------------------------------------
  for (I = 0u; I < sizeof(kCommit) / sizeof(kCommit[0]); I++) {
    R[0] = kCommit[I][0];
    R[1] = kCommit[I][1];
    Mask = 0xFFu;
    Check(RkgDispCalcCommitResult(R, 2u, &Mask) == kCommit[I][2] && Mask == kCommit[I][3],
          "port 0 result %u, port 1 result %u: commit %s, change back mask 0x%x (got 0x%x)", R[0], R[1],
          (kCommit[I][2] != 0u) ? "fails" : "succeeds", kCommit[I][3], Mask);
  }
  Mask = 0xFFu;
  R[0] = RKG_DISP_MODESET_LOST;
  R[1] = RKG_DISP_MODESET_OK;
  Check(RkgDispCalcCommitResult(NULL, 2u, &Mask) == 0u && Mask == 0u && RkgDispCalcCommitResult(R, 0u, &Mask) == 0u &&
            Mask == 0u && RkgDispCalcCommitResult(R, 2u, NULL) == 1u,
        "null results or count 0: succeeds with mask 0; a null mask pointer is allowed");
}

// =====================================================================================================================
// DSP-TOP-MODE commit fail switch：测试开关 DispTestCommitFail 的位与"只影响请求的模式"
// =====================================================================================================================
// 开关是系统给的 REG_DWORD：除定义的四个位外另喂 0、单独的 bit2（0x4）、全 1、全 1 去掉 bit0。端口号另喂越界的 2。
// bit2、bit3 是 KEEP 位，单独置位不让提交失败（那一组另核对）。
void
TestCommitFailSwitch (void)
{
  static const uint32_t kSwitch[7] = { 0x0u, 0x1u, 0x2u, 0x3u, 0x4u, 0xFFFFFFFEu, 0xFFFFFFFFu };
  // 请求的模式那一次（Back = 0）按端口 0、1、2 的期望值；换回那一次（Back = 1）一律 0
  static const uint32_t kWant[7][3] = {
    { 0u, 0u, 0u }, { 1u, 0u, 0u }, { 0u, 1u, 0u }, { 1u, 1u, 0u }, { 0u, 0u, 0u }, { 0u, 1u, 0u }, { 1u, 1u, 0u },
  };
  RKG_DISP_EDID_MODE Vic16;
  const RKG_DISP_EDID_MODE *Px720 = &kPixioModes[5];
  uint32_t Bad = 0u;
  uint32_t S;
  uint32_t P;
  uint32_t Kind;
  uint32_t Lit;
  uint32_t Tries;

  Section("DSP-TOP-MODE commit fail switch");

  for (S = 0u; S < 7u; S++) {
    for (P = 0u; P < 3u; P++) {
      if (RkgDispCalcTestCommitFail(kSwitch[S], P, 0u) != kWant[S][P] || RkgDispCalcTestCommitFail(kSwitch[S], P, 1u) != 0u) {
        Bad++;
        printf("        switch 0x%08x port %u: request %u (want %u), back %u (want 0)\n", kSwitch[S], P,
               RkgDispCalcTestCommitFail(kSwitch[S], P, 0u), kWant[S][P], RkgDispCalcTestCommitFail(kSwitch[S], P, 1u));
      }
    }
  }
  Check(Bad == 0u, "42 cells (7 switch values x ports 0/1/2 x request/back): bit0 fails port 0, bit1 fails port 1, other "
        "bits and port 2 do nothing, the change back is never failed (%u wrong)", Bad);
  Check(RKG_DISP_TEST_COMMIT_FAIL_PORT0 == 0x1u && RKG_DISP_TEST_COMMIT_FAIL_PORT1 == 0x2u &&
            RKG_DISP_TEST_COMMIT_FAIL_PORT0_KEEP == 0x4u && RKG_DISP_TEST_COMMIT_FAIL_PORT1_KEEP == 0x8u,
        "the bits are 0x1 and 0x2 (fail the request of port 0 at step 4 and port 1 at step 5), 0x4 and 0x8 (keep that "
        "port failing on the commit after the commit-fail recovery put it back)");

  // 第二个口按驱动的尝试循环走一遍：硬件按"开关不让它失败就成功"算，开关 = 2，Pixio 1080p60 换 720p60。
  (void)RkgDispEdidModeFromVic(16u, &Vic16);
  Kind = RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_NONE, Px720, &kPixioModes[0], &Vic16);
  Lit = RKG_DISP_P1TRY_NONE;
  Tries = 0u;
  while (Kind != RKG_DISP_P1TRY_NONE && Tries < 8u) {
    Tries++;
    if (RkgDispCalcTestCommitFail(0x2u, RKG_DISP_PORT1, (Kind != RKG_DISP_P1TRY_REQUEST) ? 1u : 0u) == 0u) {
      Lit = Kind;
      break;
    }
    Kind = RkgDispCalcPort1NextTry(Kind, Px720, &kPixioModes[0], &Vic16);
  }
  Check(Tries == 2u && Lit == RKG_DISP_P1TRY_BACK && RkgDispCalcPort1TryResult(Lit) == RKG_DISP_MODESET_BACK,
        "switch 2, pixio 1080p60 -> 720p60: the request fails, the change back to 1080p60 is not failed by the switch "
        "(%u tries, lit %u)", Tries, Lit);
  // 第一个口：开关 = 1 时请求的模式失败，换回那一次（Back = 1）不受影响；开关 = 2 时第一个口不受影响。
  Check(RkgDispCalcTestCommitFail(0x1u, RKG_DISP_PORT0, 0u) == 1u && RkgDispCalcTestCommitFail(0x1u, RKG_DISP_PORT0, 1u) == 0u &&
            RkgDispCalcTestCommitFail(0x2u, RKG_DISP_PORT0, 0u) == 0u,
        "switch 1: the port 0 request fails at step 4, its change back does not; switch 2 leaves port 0 alone");

  // bit2、bit3 单独置位（没有 bit0、bit1）不让任何提交失败：它们只在恢复接回之后那一次取消"开关对这个口不起作用"。
  {
    static const uint32_t kKeep[3] = { 0x4u, 0x8u, 0xCu };
    uint32_t              K;

    Bad = 0u;
    for (K = 0u; K < 3u; K++) {
      for (P = 0u; P < 2u; P++) {
        if (RkgDispCalcTestCommitFail(kKeep[K], P, 0u) != 0u || RkgDispCalcTestCommitFail(kKeep[K], P, 1u) != 0u) {
          Bad++;
          printf("        keep 0x%x port %u: request %u (want 0), back %u (want 0)\n", kKeep[K], P,
                 RkgDispCalcTestCommitFail(kKeep[K], P, 0u), RkgDispCalcTestCommitFail(kKeep[K], P, 1u));
        }
      }
    }
    Check(Bad == 0u, "the keep bits alone (0x4, 0x8, 0xC x ports 0/1 x request/back, 12 cells) fail no commit: they "
          "only keep bit0 or bit1 failing on the commit after the commit-fail recovery (%u wrong)", Bad);
  }
}

// =====================================================================================================================
// DSP-TOP-MODE commit fail recovery：提交失败之后按拔掉读一段时间再接回，系统重新套用保存的配置
// =====================================================================================================================
// 模拟的状态。驱动里是 RKG_DISP 的 RecoverReq、RecoverReqTime、RecoverReapply、RecoverHold 与 RecoverHeldFails，
// 时刻这里直接用毫秒。
typedef struct _RECOVER_SIM {
  uint32_t Req;          // 排了恢复、线程还没处置的口
  uint32_t ReqTime[2];   // 每个口最后一次失败的提交的时刻（ms）
  uint32_t Reapply;      // 线程开始恢复时置上、还没被提交用掉的口
  uint32_t Hold;         // 恢复挂起的口
  uint32_t HeldFails[2]; // 挂起期间每个口失败的提交数
  uint32_t Armed;        // 最近一次提交排上的口
  uint32_t GiveUp;       // 最近一次提交放弃（从这一次起挂起）的口
  uint32_t Held;         // 最近一次提交里已在挂起、又失败的口
  uint32_t NoHpd;        // 最近一次提交因线程不采而排不了的口
  uint32_t Used;         // 最近一次提交用掉的重新套用位
} RECOVER_SIM;

// 提交一侧，先后与 RkgDispCommitVidPn、RkgDispCommitArmRecover、RkgDispCommitClearHold 相同：先用掉重新套用位、算出
// 这一次的测试开关，再按开关与硬件判各口成败，有口失败时排恢复并更新挂起位，成功时解除挂起。Involved = 涉及的口，
// Mode = 给了模式的口，HwBad = 硬件本身设不上的口（与开关无关），Sampled = 线程在采的口。回失败的口。
static uint32_t
RecoverSimCommit (RECOVER_SIM *S, uint32_t NowMs, uint32_t Switch, uint32_t Involved, uint32_t Mode, uint32_t HwBad,
                  uint32_t Sampled)
{
  uint32_t Eff = Switch;
  uint32_t Fail = 0u;
  uint32_t P;

  S->Used = 0u;
  S->Armed = 0u;
  S->GiveUp = 0u;
  S->Held = 0u;
  S->NoHpd = 0u;
  if (Mode != 0u) {
    uint32_t Old = S->Reapply;

    S->Reapply &= ~Mode;
    Eff = RkgDispCalcRecoverSwitch(Switch, Old, Mode, &S->Used);
  }
  for (P = 0u; P < 2u; P++) {
    if ((Mode & (1u << P)) != 0u && (RkgDispCalcTestCommitFail(Eff, P, 0u) != 0u || (HwBad & (1u << P)) != 0u)) {
      Fail |= 1u << P;
    }
  }
  if (Fail != 0u) {
    S->Armed = RkgDispCalcRecoverArm(Involved, S->Used, S->Hold, Sampled, &S->GiveUp, &S->Held, &S->NoHpd);
    for (P = 0u; P < 2u; P++) {
      if ((S->Armed & (1u << P)) != 0u) {
        S->ReqTime[P] = NowMs;
      }
    }
    S->Req |= S->Armed;
    for (P = 0u; P < 2u; P++) {
      if ((S->GiveUp & (1u << P)) != 0u) {
        S->Req &= ~(1u << P);                   // 挂起的口不再留请求
        S->HeldFails[P] = 0u;
      }
    }
    S->Hold = RkgDispCalcRecoverHold(S->Hold, S->GiveUp, 0u, 0u);
    for (P = 0u; P < 2u; P++) {
      if ((S->Held & (1u << P)) != 0u) {
        S->HeldFails[P]++;
      }
    }
  } else if (Mode != 0u) {
    uint32_t Clear = S->Hold & ~RkgDispCalcRecoverHold(S->Hold, 0u, Mode, 0u);

    for (P = 0u; P < 2u; P++) {
      if ((Clear & (1u << P)) != 0u) {
        S->HeldFails[P] = 0u;
      }
    }
    S->Hold = RkgDispCalcRecoverHold(S->Hold, 0u, Mode, 0u);
  }
  return Fail;
}

// 线程一侧对一个口的一拍，先后与 RkgDispHpdRecoverPort 相同：没有请求回 0xFF；没到点留着请求回 WAIT；其余清掉请求，
// START 时置重新套用位、把 *Left 抬到 RKG_DISP_RECOVER_UNPLUG_TICKS（已经更长时不缩短）。
static uint32_t
RecoverSimTick (RECOVER_SIM *S, uint32_t Port, uint32_t NowMs, uint32_t HasSource, uint32_t Plugged, uint32_t *Left)
{
  uint32_t A;

  if ((S->Req & (1u << Port)) == 0u) {
    return 0xFFu;
  }
  A = RkgDispCalcRecoverStart(NowMs - S->ReqTime[Port], HasSource, Plugged);
  if (A == RKG_DISP_RECOVER_WAIT) {
    return A;
  }
  S->Req &= ~(1u << Port);
  if (A == RKG_DISP_RECOVER_START) {
    S->Reapply |= 1u << Port;
    if (*Left < RKG_DISP_RECOVER_UNPLUG_TICKS) {
      *Left = RKG_DISP_RECOVER_UNPLUG_TICKS;
    }
  }
  return A;
}

void
TestCommitFailRecover (void)
{
  // 开发板实测的失败序列（ms）：DispTestCommitFail = 1、单显示器（只有目标 0）、HpdPorts 0x3，1920x1080 换 1280x720。
  // 第一次失败、系统撤掉源 0 的全部路径提交一次（驱动收到 0 条路径）、同一个模式再提交又失败；之后系统不再提交。
  static const uint32_t kFail1 = 2197337u;
  static const uint32_t kZero = 2197409u;
  static const uint32_t kFail2 = 2197551u;
  static const uint32_t kSwitch[5] = { 0x0u, 0x1u, 0x2u, 0x3u, 0xFFFFFFFFu };
  static const uint32_t kPhase[3] = { 0u, 100u, 249u };   // 线程节拍相对失败序列的相位
  // RkgDispCalcRecoverArm：涉及、重新套用、挂起、线程在采 -> 排上、放弃、挂起中、排不了。前 10 行挂起为 0，
  // 期望与只恢复一次时的行为相同；后 6 行是挂起。
  static const uint32_t kArm[16][8] = {
    { 0x1u, 0x0u, 0x0u, 0x3u, 0x1u, 0x0u, 0x0u, 0x0u },                 // 板上：只有目标 0，两个口都在采（缺省）
    { 0x1u, 0x0u, 0x0u, 0x1u, 0x1u, 0x0u, 0x0u, 0x0u },                 // 只采第一个口
    { 0x1u, 0x1u, 0x0u, 0x3u, 0x0u, 0x1u, 0x0u, 0x0u },                 // 接回之后重新套用的那一次也失败：放弃
    { 0x1u, 0x0u, 0x0u, 0x2u, 0x0u, 0x0u, 0x0u, 0x1u },                 // Port0Hotplug = 0：线程不采第一个口
    { 0x2u, 0x0u, 0x0u, 0x3u, 0x2u, 0x0u, 0x0u, 0x0u },                 // 第二个口
    { 0x3u, 0x2u, 0x0u, 0x3u, 0x1u, 0x2u, 0x0u, 0x0u },                 // 复制：第二个口是重新套用的那一次
    { 0x3u, 0x0u, 0x0u, 0x0u, 0x0u, 0x0u, 0x0u, 0x3u },                 // 热插拔线程没起来（HpdPorts 0）
    { 0x0u, 0x3u, 0x0u, 0x3u, 0x0u, 0x0u, 0x0u, 0x0u },                 // 没有涉及的口
    { 0xFFFFFFFFu, 0x0u, 0x0u, 0xFFFFFFFFu, 0x3u, 0x0u, 0x0u, 0x0u },   // 只认两个口
    { 0xFFFFFFFCu, 0x0u, 0x0u, 0xFFFFFFFFu, 0x0u, 0x0u, 0x0u, 0x0u },   // 口号 2 以上不算
    { 0x1u, 0x1u, 0x1u, 0x3u, 0x0u, 0x1u, 0x0u, 0x0u },                 // 放弃优先于挂起：同一个口既用掉位又挂着
    { 0x3u, 0x0u, 0x1u, 0x3u, 0x2u, 0x0u, 0x1u, 0x0u },                 // 复制：第一个口挂着，第二个口照常排
    { 0x1u, 0x0u, 0x1u, 0x3u, 0x0u, 0x0u, 0x1u, 0x0u },                 // 挂起的口再失败：不排
    { 0x3u, 0x0u, 0x1u, 0x1u, 0x0u, 0x0u, 0x1u, 0x2u },                 // 挂起的口不排，另一个口线程不采
    { 0x4u, 0x0u, 0x0u, 0x3u, 0x0u, 0x0u, 0x0u, 0x0u },                 // 口号 2 以上不涉及
    { 0x1u, 0x0u, 0xFFFFFFFCu, 0x3u, 0x1u, 0x0u, 0x0u, 0x0u },          // 口号 2 以上的挂起位不起作用
  };
  // RkgDispCalcRecoverHold：挂起、这次的放弃、给了模式的口、真拔掉的口 -> 新的挂起位
  static const uint32_t kHold[6][5] = {
    { 0x1u, 0x0u, 0x1u, 0x0u, 0x0u },                 // 提交给这个口套上模式：解除
    { 0x1u, 0x0u, 0x0u, 0x1u, 0x0u },                 // 真拔掉一次：解除
    { 0x3u, 0x0u, 0x2u, 0x0u, 0x1u },                 // 只用目标 1 的成功提交：第一个口仍挂着
    { 0x0u, 0x1u, 0x0u, 0x0u, 0x1u },                 // 重新套用的那一次也失败：置挂起
    { 0xFFFFFFFFu, 0x0u, 0x0u, 0x0u, 0x3u },          // 只认两个口
    { 0x0u, 0x1u, 0x1u, 0x0u, 0x0u },                 // 同一口既放弃又套上模式：解除
  };
  // RkgDispCalcRecoverSwitch 的 KEEP 位：开关、重新套用位、给了模式的口 -> 回值、用掉的口
  static const uint32_t kKeep[6][5] = {
    { 0x5u, 0x1u, 0x1u, 0x5u, 0x1u },                 // bit2：第一个口接回之后仍失败，位照常算用掉
    { 0x1u, 0x1u, 0x1u, 0x0u, 0x1u },                 // 没有 KEEP：开关对这个口不起作用（现行行为）
    { 0xAu, 0x2u, 0x2u, 0xAu, 0x2u },                 // bit3：第二个口
    { 0x6u, 0x2u, 0x2u, 0x4u, 0x2u },                 // bit2 只管第一个口，第二个口照旧清掉
    { 0x5u, 0x0u, 0x1u, 0x5u, 0x0u },                 // 没有用掉位：开关原样
    { 0x4u, 0x1u, 0x1u, 0x4u, 0x1u },                 // 单独的 bit2 只是让这个口继续失败
  };
  // RkgDispCalcRecoverStart：距最后一次失败的毫秒、目标有没有源、口接着没有 -> 处置
  static const uint32_t kStart[11][4] = {
    { 0u, 0u, 1u, RKG_DISP_RECOVER_WAIT },
    { 2197409u - 2197337u, 0u, 1u, RKG_DISP_RECOVER_WAIT },  // 0 条路径的那一次提交：目标没有源，但系统还在重试
    { 2197551u - 2197337u, 0u, 1u, RKG_DISP_RECOVER_WAIT },  // 第二次失败
    { 999u, 0u, 1u, RKG_DISP_RECOVER_WAIT },
    { 999u, 1u, 0u, RKG_DISP_RECOVER_WAIT },
    { 1000u, 0u, 1u, RKG_DISP_RECOVER_START },
    { 1000u, 1u, 1u, RKG_DISP_RECOVER_IN_TOPO },
    { 1000u, 0u, 0u, RKG_DISP_RECOVER_UNPLUGGED },
    { 1000u, 1u, 0u, RKG_DISP_RECOVER_IN_TOPO },
    { 0xFFFFFFFFu, 0u, 1u, RKG_DISP_RECOVER_START },
    { 0xFFFFFFFFu, 1u, 1u, RKG_DISP_RECOVER_IN_TOPO },
  };
  RECOVER_SIM S;
  uint32_t    GiveUp;
  uint32_t    Held;
  uint32_t    NoHpd;
  uint32_t    Used;
  uint32_t    Eff;
  uint32_t    Bad;
  uint32_t    I;
  uint32_t    R;
  uint32_t    M;
  uint32_t    P;
  uint32_t    Left;
  uint32_t    A;
  uint32_t    Starts;

  Section("DSP-TOP-MODE commit fail recovery");

  Check(RKG_DISP_RECOVER_DELAY_MS == 1000u && RKG_DISP_RECOVER_UNPLUG_MS == 5000u && RKG_DISP_RECOVER_UNPLUG_TICKS == 20u &&
            RKG_DISP_RECOVER_UNPLUG_TICKS * RKG_DISP_HPD_POLL_MS == RKG_DISP_RECOVER_UNPLUG_MS,
        "wait 1000 ms after the last failed commit, then read the port as unplugged for 5000 ms = 20 polls of 250 ms");
  Check(kZero - kFail1 < RKG_DISP_RECOVER_DELAY_MS && kFail2 - kFail1 < RKG_DISP_RECOVER_DELAY_MS,
        "board sequence: the 0-path commit (%u ms) and the second failure (%u ms after the first) are inside the wait",
        kZero - kFail1, kFail2 - kFail1);

  // ---- RkgDispCalcRecoverArm
  Bad = 0u;
  for (I = 0u; I < 16u; I++) {
    uint32_t Arm = RkgDispCalcRecoverArm(kArm[I][0], kArm[I][1], kArm[I][2], kArm[I][3], &GiveUp, &Held, &NoHpd);

    if (Arm != kArm[I][4] || GiveUp != kArm[I][5] || Held != kArm[I][6] || NoHpd != kArm[I][7] ||
        RkgDispCalcRecoverArm(kArm[I][0], kArm[I][1], kArm[I][2], kArm[I][3], NULL, NULL, NULL) != Arm) {
      Bad++;
      printf("        involved 0x%08x reapply 0x%x hold 0x%x sampled 0x%08x: arm 0x%x give up 0x%x held 0x%x no hpd 0x%x "
             "(want 0x%x 0x%x 0x%x 0x%x)\n", kArm[I][0], kArm[I][1], kArm[I][2], kArm[I][3], Arm, GiveUp, Held, NoHpd,
             kArm[I][4], kArm[I][5], kArm[I][6], kArm[I][7]);
    }
  }
  Check(Bad == 0u, "arm: 16 rows (board single display 0x1 with HpdPorts 0x3 and 0x1, the put-back commit failing, "
        "Port0Hotplug 0, port 1, clone, no hotplug thread, nothing involved, ports above 1; the held port with and "
        "without the put-back bit, alone and in a clone commit, and hold bits above port 1); null outputs allowed "
        "(%u wrong)", Bad);

  // ---- RkgDispCalcRecoverHold
  Bad = 0u;
  for (I = 0u; I < 6u; I++) {
    M = RkgDispCalcRecoverHold(kHold[I][0], kHold[I][1], kHold[I][2], kHold[I][3]);
    if (M != kHold[I][4]) {
      Bad++;
      printf("        hold 0x%08x give up 0x%x put 0x%x replug 0x%x: next 0x%x (want 0x%x)\n", kHold[I][0], kHold[I][1],
             kHold[I][2], kHold[I][3], M, kHold[I][4]);
    }
  }
  Check(Bad == 0u, "hold: 6 rows (a commit that applies the mode, a real unplug, the fallback commit that only feeds "
        "the other target, the put-back commit failing, ports above 1, give up and put in the same commit) (%u wrong)",
        Bad);
  // 线程侧取 Replug 的规则（不是纯函数）：第一个口在 RkgDispHpdChangePort0 按低不是恢复造成时置这个口，第二个口在
  // 那一拍 FakeLeft1 为 0 时置；恢复自己造成的拔掉传 0，不解除。
  Check(RkgDispCalcRecoverHold(0x3u, 0x0u, 0x0u, 0x1u) == 0x2u && RkgDispCalcRecoverHold(0x3u, 0x0u, 0x0u, 0x0u) == 0x3u,
        "a real unplug of port 0 clears only port 0; the unplug the recovery simulates itself passes replug 0 and leaves "
        "the hold");

  // ---- RkgDispCalcRecoverSwitch：开关 5 种 × 重新套用位 4 种 × 给了模式的口 4 种。两者都有的口，开关对它不起作用并用掉
  // 这一位（这个口的 KEEP 位置位时不清它的失败位，模拟持续失败）；其余的口照 D91 的判据，定义之外的位原样留着。
  Bad = 0u;
  for (I = 0u; I < 5u; I++) {
    for (R = 0u; R < 4u; R++) {
      for (M = 0u; M < 4u; M++) {
        int Ok;

        Eff = RkgDispCalcRecoverSwitch(kSwitch[I], R, M, &Used);
        Ok = (Used == (R & M)) && ((Eff & ~0x3u) == (kSwitch[I] & ~0x3u)) &&
             RkgDispCalcRecoverSwitch(kSwitch[I], R, M, NULL) == Eff;
        for (P = 0u; P < 2u; P++) {
          uint32_t Keep = (P == 0u) ? RKG_DISP_TEST_COMMIT_FAIL_PORT0_KEEP : RKG_DISP_TEST_COMMIT_FAIL_PORT1_KEEP;
          uint32_t Want;

          if ((Used & (1u << P)) != 0u && (kSwitch[I] & Keep) == 0u) {
            Want = 0u;                          // 用掉位、没有 KEEP：这一次开关对它不起作用
          } else {
            Want = RkgDispCalcTestCommitFail(kSwitch[I], P, 0u);
          }
          if (RkgDispCalcTestCommitFail(Eff, P, 0u) != Want) {
            Ok = 0;
          }
        }
        if (!Ok) {
          Bad++;
          printf("        switch 0x%08x reapply 0x%x mode 0x%x: switch used 0x%08x, consumed 0x%x\n", kSwitch[I], R, M, Eff,
                 Used);
        }
      }
    }
  }
  Check(Bad == 0u, "switch: 80 cells (5 switch values x reapply 0-3 x mode 0-3): a port that is both put back and given "
        "a mode is not failed by the switch and its bit is used, the other port keeps the switch, other bits stay; the "
        "all-ones row keeps failing both ports because it has the keep bits set (%u wrong)", Bad);
  Bad = 0u;
  for (I = 0u; I < 6u; I++) {
    Eff = RkgDispCalcRecoverSwitch(kKeep[I][0], kKeep[I][1], kKeep[I][2], &Used);
    if (Eff != kKeep[I][3] || Used != kKeep[I][4]) {
      Bad++;
      printf("        switch 0x%08x reapply 0x%x mode 0x%x: switch used 0x%08x (want 0x%08x), consumed 0x%x (want 0x%x)\n",
             kKeep[I][0], kKeep[I][1], kKeep[I][2], Eff, kKeep[I][3], Used, kKeep[I][4]);
    }
  }
  Check(Bad == 0u, "switch keep bits: 6 rows (bit2 for port 0, bit3 for port 1, bit2 with port 1 used, no bit used, "
        "bit2 alone); a kept port still uses its bit and keeps failing (%u wrong)", Bad);
  Eff = RkgDispCalcRecoverSwitch(0x1u, 0x1u, 0x1u, &Used);
  Check(Eff == 0u && Used == 0x1u, "switch 1, port 0 put back and given its saved mode: switch 0x%x, bit used 0x%x",
        Eff, Used);
  Eff = RkgDispCalcRecoverSwitch(0x1u, 0x1u, 0x0u, &Used);
  Check(Eff == 0x1u && Used == 0u, "switch 1, port 0 put back but the commit gives it no mode (0 paths): switch 0x%x "
        "unchanged, bit not used (0x%x)", Eff, Used);
  Eff = RkgDispCalcRecoverSwitch(0x3u, 0x1u, 0x3u, &Used);
  Check(Eff == 0x2u && Used == 0x1u, "switch 3, port 0 put back in a clone commit: port 1 still fails (switch 0x%x, "
        "used 0x%x)", Eff, Used);

  // ---- RkgDispCalcRecoverStart
  Bad = 0u;
  for (I = 0u; I < 11u; I++) {
    A = RkgDispCalcRecoverStart(kStart[I][0], kStart[I][1], kStart[I][2]);
    if (A != kStart[I][3]) {
      Bad++;
      printf("        since %u ms, source %u, plugged %u: action %u (want %u)\n", kStart[I][0], kStart[I][1], kStart[I][2],
             A, kStart[I][3]);
    }
  }
  Check(Bad == 0u, "start: 11 rows, wait below 1000 ms (the board 0-path commit and the second failure included), then "
        "has source -> in topology, unplugged -> nothing, else start (%u wrong)", Bad);

  // ---- 板上序列走一整轮：提交一侧与线程一侧按时刻交错，线程每 250 ms 一拍，相位取三种。第一个口的显示器一直接着
  // （真实电平 1），去抖与驱动相同（拔掉 8 个采样、接上 2 个采样）。接上报出的那一拍系统按保存的配置提交 1920x1080。
  for (I = 0u; I < 3u; I++) {
    RKG_DISP_HPD_DEB_N Deb = RKG_DISP_HPD_DEB_N_INIT;
    uint32_t           Src0 = 1u;                       // 目标 0 有没有源
    uint32_t           Done = 0u;                       // 已经发生的提交（1 = 第一次失败，2 = 0 条路径，3 = 第二次失败）
    uint32_t           F1 = 0u;
    uint32_t           F0 = 0u;
    uint32_t           F2 = 0u;
    uint32_t           Waits = 0u;
    uint32_t           StartT = 0u;
    uint32_t           OffT = 0u;
    uint32_t           OnT = 0u;
    uint32_t           Back = 0xFFu;
    uint32_t           BackUsed = 0u;
    uint32_t           T;
    uint32_t           Next = 0u;
    int                Changed;

    memset(&S, 0, sizeof(S));
    Left = 0u;
    (void)RkgDispHpdDebStepN(&Deb, 1, RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
    for (T = 2197300u + kPhase[I]; T < 2197300u + 12000u; T += RKG_DISP_HPD_POLL_MS) {
      if (Done < 1u && T >= kFail1) {
        F1 = RecoverSimCommit(&S, kFail1, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
        Src0 = 1u;                                      // 失败：源记录退回提交前，目标 0 仍由源 0 供像素
        Done = 1u;
      }
      if (Done < 2u && T >= kZero) {
        F0 = RecoverSimCommit(&S, kZero, 0x1u, 0x0u, 0x0u, 0u, 0x3u);
        Src0 = 0u;                                      // 0 条路径：目标 0 离开拓扑
        Done = 2u;
      }
      if (Done < 3u && T >= kFail2) {
        F2 = RecoverSimCommit(&S, kFail2, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
        Src0 = 0u;                                      // 失败：退回提交前，也就是 0 条路径的那一次
        Done = 3u;
      }
      A = RecoverSimTick(&S, RKG_DISP_PORT0, T, Src0, (Deb.Stable == 1) ? 1u : 0u, &Left);
      if (A == RKG_DISP_RECOVER_WAIT) {
        Waits++;
      } else if (A == RKG_DISP_RECOVER_START) {
        StartT = T;
      }
      Changed = RkgDispHpdDebStepN(&Deb, (int)RkgDispCalcPort0Sample(1u, 0u, Left, &Next), RKG_DISP_HPD_PORT0_ON_SAMPLES,
                                   RKG_DISP_HPD_PORT0_OFF_SAMPLES);
      Left = Next;
      if (Changed == 0) {
        OffT = T;
      } else if (Changed == 1) {
        OnT = T;
        Back = RecoverSimCommit(&S, T, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
        BackUsed = S.Used;
        Src0 = (Back == 0u) ? 1u : 0u;
      }
    }
    Check(F1 == 0x1u && F0 == 0u && F2 == 0x1u && StartT >= kFail2 + RKG_DISP_RECOVER_DELAY_MS &&
              StartT < kFail2 + RKG_DISP_RECOVER_DELAY_MS + RKG_DISP_HPD_POLL_MS && Waits > 0u,
          "phase %u ms: both failures arm, the 0-path commit neither fails nor starts the recovery; it starts %u ms after "
          "the second failure (%u wait polls)", kPhase[I], StartT - kFail2, Waits);
    Check(OffT == StartT + (RKG_DISP_HPD_PORT0_OFF_SAMPLES - 1u) * RKG_DISP_HPD_POLL_MS &&
              OnT == StartT + (RKG_DISP_RECOVER_UNPLUG_TICKS + RKG_DISP_HPD_PORT0_ON_SAMPLES - 1u) * RKG_DISP_HPD_POLL_MS,
          "phase %u ms: port 0 is reported unplugged %u ms after the start and plugged %u ms after it (%u ms unplugged)",
          kPhase[I], OffT - StartT, OnT - StartT, OnT - OffT);
    Check(Back == 0u && BackUsed == 0x1u && S.Reapply == 0u && S.Req == 0u && S.Hold == 0u && Src0 == 1u &&
              OnT - kFail1 < 7000u,
          "phase %u ms: the os puts the saved mode back %u ms after the first failure; switch 1 does not fail it, the "
          "put-back bit is used, nothing is left armed and nothing is held", kPhase[I], OnT - kFail1);
    // 之后用户再要 1280x720：请求照常进驱动，开关仍让它失败，恢复照常再排一次
    F1 = RecoverSimCommit(&S, OnT + 10000u, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
    Check(F1 == 0x1u && S.Armed == 0x1u && S.GiveUp == 0u && S.Used == 0u,
          "phase %u ms: the next request for 1280x720 reaches the driver, switch 1 fails it again and the recovery is "
          "armed again (armed 0x%x)", kPhase[I], S.Armed);
  }

  // ---- 开关 5（持续失败）：恢复接回之后系统重新套用的那一次也失败 → 放弃并挂起；系统同一轮再送 3 次失败的提交都
  // 只挂起；模拟到 120 s，第二次开始恢复的次数为 0。这是开发板上每 7 s 一次的模拟拔插的短复现。
  for (I = 0u; I < 3u; I++) {
    RKG_DISP_HPD_DEB_N Deb = RKG_DISP_HPD_DEB_N_INIT;
    uint32_t           Src0 = 1u;
    uint32_t           Done = 0u;
    uint32_t           F1 = 0u;
    uint32_t           F0 = 0u;
    uint32_t           F2 = 0u;
    uint32_t           Waits = 0u;
    uint32_t           StartT = 0u;
    uint32_t           OnT = 0u;
    uint32_t           Back = 0xFFu;
    uint32_t           BackUsed = 0u;
    uint32_t           BackGiveUp = 0u;
    uint32_t           BackHold = 0u;
    uint32_t           BackArmed = 0u;
    uint32_t           HeldArmed = 0u;                  // 挂起之后 3 次失败里错误地排上恢复的次数
    uint32_t           T;
    uint32_t           Next = 0u;
    int                Changed;

    memset(&S, 0, sizeof(S));
    Left = 0u;
    Starts = 0u;
    (void)RkgDispHpdDebStepN(&Deb, 1, RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
    for (T = 2197300u + kPhase[I]; T < 2197300u + 120000u; T += RKG_DISP_HPD_POLL_MS) {
      if (Done < 1u && T >= kFail1) {
        F1 = RecoverSimCommit(&S, kFail1, 0x5u, 0x1u, 0x1u, 0u, 0x3u);
        Src0 = 1u;
        Done = 1u;
      }
      if (Done < 2u && T >= kZero) {
        F0 = RecoverSimCommit(&S, kZero, 0x5u, 0x0u, 0x0u, 0u, 0x3u);
        Src0 = 0u;
        Done = 2u;
      }
      if (Done < 3u && T >= kFail2) {
        F2 = RecoverSimCommit(&S, kFail2, 0x5u, 0x1u, 0x1u, 0u, 0x3u);
        Src0 = 0u;
        Done = 3u;
      }
      A = RecoverSimTick(&S, RKG_DISP_PORT0, T, Src0, (Deb.Stable == 1) ? 1u : 0u, &Left);
      if (A == RKG_DISP_RECOVER_WAIT) {
        Waits++;
      } else if (A == RKG_DISP_RECOVER_START) {
        StartT = T;
        Starts++;
      }
      Changed = RkgDispHpdDebStepN(&Deb, (int)RkgDispCalcPort0Sample(1u, 0u, Left, &Next), RKG_DISP_HPD_PORT0_ON_SAMPLES,
                                   RKG_DISP_HPD_PORT0_OFF_SAMPLES);
      Left = Next;
      if (Changed == 1) {
        static const uint32_t kMore[3][2] = { { 0x3u, 0x3u }, { 0x1u, 0x1u }, { 0x3u, 0x3u } };
        uint32_t             K;

        OnT = T;
        Back = RecoverSimCommit(&S, T, 0x5u, 0x1u, 0x1u, 0u, 0x3u);
        BackUsed = S.Used;
        BackGiveUp = S.GiveUp;
        BackHold = S.Hold;
        BackArmed = S.Armed;
        Src0 = (Back == 0u) ? 1u : 0u;
        // 系统在失败之后同一轮再试三种拓扑：扩展、只用目标 0、再复制。三次都失败，第一个口都只挂起、不排恢复
        // （第二个口不失败，但它在涉及的位图里，照旧排上 —— 与开发板日志里 `recovery armed for port mask 0x3` 一致）。
        for (K = 0u; K < 3u; K++) {
          if (RecoverSimCommit(&S, T + 200u * (K + 1u), 0x5u, kMore[K][0], kMore[K][1], 0u, 0x3u) == 0u ||
              (S.Armed & 0x1u) != 0u || S.Held != 0x1u) {
            HeldArmed++;
          }
        }
      }
    }
    Check(F1 == 0x1u && F0 == 0u && F2 == 0x1u && StartT >= kFail2 + RKG_DISP_RECOVER_DELAY_MS &&
              StartT < kFail2 + RKG_DISP_RECOVER_DELAY_MS + RKG_DISP_HPD_POLL_MS && Waits > 0u,
          "switch 5, phase %u ms: both failures arm, the first recovery starts %u ms after the second failure",
          kPhase[I], StartT - kFail2);
    Check(Back == 0x1u && BackUsed == 0x1u && BackGiveUp == 0x1u && BackArmed == 0u && BackHold == 0x1u,
          "switch 5, phase %u ms: the put-back commit still fails, the port is given up and held, nothing armed",
          kPhase[I]);
    Check(HeldArmed == 0u && S.HeldFails[0] == 3u && (S.Req & 0x1u) == 0u && Starts == 1u,
          "switch 5, phase %u ms: three more failures in the same round arm no recovery for port 0 and are counted "
          "(3 = %u held failures, %u wrongly armed), no request is left for it (req 0x%x) and no second recovery "
          "starts in 120 s (%u start(s))", kPhase[I], S.HeldFails[0], HeldArmed, S.Req, Starts);
  }

  // ---- 挂起之后一次给第一个口模式的成功提交：挂起解除，之后再失败重新排恢复
  memset(&S, 0, sizeof(S));
  (void)RecoverSimCommit(&S, kFail1, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
  Left = 0u;
  (void)RecoverSimTick(&S, RKG_DISP_PORT0, kFail1 + RKG_DISP_RECOVER_DELAY_MS, 0u, 1u, &Left);
  M = RecoverSimCommit(&S, kFail1 + 7000u, 0x0u, 0x1u, 0x1u, 0x1u, 0x3u);
  Check(M == 0x1u && S.Hold == 0x1u && S.GiveUp == 0x1u, "the put-back commit fails: port 0 is held (hold 0x%x)", S.Hold);
  M = RecoverSimCommit(&S, kFail1 + 8000u, 0x0u, 0x1u, 0x1u, 0u, 0x3u);
  Check(M == 0u && S.Hold == 0x0u && S.HeldFails[0] == 0u,
        "a commit that succeeds and applies the mode to port 0 clears the hold and its failure count");
  M = RecoverSimCommit(&S, kFail1 + 9000u, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
  Check(M == 0x1u && S.Armed == 0x1u && S.GiveUp == 0u,
        "the next failure after the hold was cleared arms the recovery again (armed 0x%x)", S.Armed);

  // ---- 重新套用的那一次硬件真的设不上（与开关无关）：放弃并挂起，不再排
  memset(&S, 0, sizeof(S));
  (void)RecoverSimCommit(&S, kFail1, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
  Left = 0u;
  A = RecoverSimTick(&S, RKG_DISP_PORT0, kFail1 + RKG_DISP_RECOVER_DELAY_MS, 0u, 1u, &Left);
  M = RecoverSimCommit(&S, kFail1 + 7000u, 0x0u, 0x1u, 0x1u, 0x1u, 0x3u);
  Check(A == RKG_DISP_RECOVER_START && Left == RKG_DISP_RECOVER_UNPLUG_TICKS && M == 0x1u && S.Used == 0x1u &&
            S.GiveUp == 0x1u && S.Armed == 0u && S.Req == 0u && S.Reapply == 0u && S.Hold == 0x1u,
        "the put-back commit fails in the hardware: give up 0x%x, held 0x%x, nothing armed, no loop", S.GiveUp, S.Hold);

  // ---- 开发板实测的一轮 8 次提交（取值见下）：开始时
  // RecoverReapply 0x1、RecoverHold 0、HpdPorts 0x3、开关 0；每行是一次提交，按"用掉位 → 失败时排恢复 / 成功时
  // 解除挂起"走。第一个口每次都因快照时钟为 0 被拒（与开关无关），C4、C8 只用目标 1（ModeMask 0x2）成功。
  {
    static const uint32_t kBoard[8][8] = {
      // 涉及、给了模式、硬件设不上、用掉、排上、放弃、挂起中、之后的挂起
      { 0x3u, 0x3u, 0x3u, 0x1u, 0x2u, 0x1u, 0x0u, 0x1u },   // C1 181.957579 复制，第一个口拒绝
      { 0x3u, 0x3u, 0x3u, 0x0u, 0x2u, 0x0u, 0x1u, 0x1u },   // C2 181.977738 扩展
      { 0x1u, 0x1u, 0x1u, 0x0u, 0x0u, 0x0u, 0x1u, 0x1u },   // C3 182.272586 只用目标 0
      { 0x2u, 0x2u, 0x0u, 0x0u, 0x0u, 0x0u, 0x0u, 0x1u },   // C4 182.297263 只用目标 1，成功
      { 0x3u, 0x3u, 0x3u, 0x0u, 0x2u, 0x0u, 0x1u, 0x1u },   // C5 182.360476 复制
      { 0x3u, 0x3u, 0x3u, 0x0u, 0x2u, 0x0u, 0x1u, 0x1u },   // C6 182.381261 扩展
      { 0x1u, 0x1u, 0x1u, 0x0u, 0x0u, 0x0u, 0x1u, 0x1u },   // C7 182.647455 只用目标 0
      { 0x2u, 0x2u, 0x0u, 0x0u, 0x0u, 0x0u, 0x0u, 0x1u },   // C8 182.670366 只用目标 1，成功
    };

    memset(&S, 0, sizeof(S));
    S.Reapply = 0x1u;
    Bad = 0u;
    for (I = 0u; I < 8u; I++) {
      (void)RecoverSimCommit(&S, 181957u + I * 300u, 0x0u, kBoard[I][0], kBoard[I][1], kBoard[I][2], 0x3u);
      if (S.Used != kBoard[I][3] || S.Armed != kBoard[I][4] || S.GiveUp != kBoard[I][5] || S.Held != kBoard[I][6] ||
          S.Hold != kBoard[I][7]) {
        Bad++;
        printf("        board C%u: used 0x%x armed 0x%x give up 0x%x held 0x%x hold 0x%x (want 0x%x 0x%x 0x%x 0x%x "
               "0x%x)\n", I + 1u, S.Used, S.Armed, S.GiveUp, S.Held, S.Hold, kBoard[I][3], kBoard[I][4], kBoard[I][5],
               kBoard[I][6], kBoard[I][7]);
      }
    }
    Check(Bad == 0u, "board sequence C1-C8 (clone, extend, target 0 alone, target 1 alone and again): C1 gives port 0 up "
          "and arms port 1 only, C2-C3 and C5-C7 hold port 0, the two successful fallback commits keep the hold, the "
          "put-back bit is used once (%u wrong)", Bad);
    Left = 0u;
    Check((S.Req & 0x1u) == 0u && RecoverSimTick(&S, RKG_DISP_PORT0, 183804u, 0u, 1u, &Left) == 0xFFu &&
              RkgDispCalcRecoverStart(1000u, 1u, 1u) == RKG_DISP_RECOVER_IN_TOPO,
          "after C8 (183.80 s): port 0 has no request, so the tick does not start a recovery; port 1 finds a source and "
          "drops its request");
  }

  // ---- 到点时目标已有源（系统在等待期间已放回）、或显示器已真拔掉：撤掉请求，不按拔掉读
  memset(&S, 0, sizeof(S));
  (void)RecoverSimCommit(&S, kFail1, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
  Left = 0u;
  A = RecoverSimTick(&S, RKG_DISP_PORT0, kFail1 + RKG_DISP_RECOVER_DELAY_MS, 1u, 1u, &Left);
  Check(A == RKG_DISP_RECOVER_IN_TOPO && Left == 0u && S.Req == 0u && S.Reapply == 0u &&
            RecoverSimTick(&S, RKG_DISP_PORT0, kFail1 + 2u * RKG_DISP_RECOVER_DELAY_MS, 0u, 1u, &Left) == 0xFFu,
        "target 0 has a source again at the check: request dropped, port 0 is not read as unplugged");
  memset(&S, 0, sizeof(S));
  (void)RecoverSimCommit(&S, kFail1, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
  A = RecoverSimTick(&S, RKG_DISP_PORT0, kFail1 + RKG_DISP_RECOVER_DELAY_MS, 0u, 0u, &Left);
  Check(A == RKG_DISP_RECOVER_UNPLUGGED && Left == 0u && S.Req == 0u && S.Reapply == 0u,
        "port 0 is reported unplugged at the check: request dropped, the replug applies the saved configuration anyway");

  // ---- Port0Hotplug = 0（线程不采第一个口）：排不了，写 W
  memset(&S, 0, sizeof(S));
  M = RecoverSimCommit(&S, kFail1, 0x1u, 0x1u, 0x1u, 0u, 0x2u);
  Check(M == 0x1u && S.Armed == 0u && S.NoHpd == 0x1u && S.Req == 0u,
        "Port0Hotplug 0 (HpdPorts 0x2): the failure is returned, no recovery is armed (no hpd 0x%x)", S.NoHpd);

  // ---- 恢复开始时 bit0 的 20 s 模拟拔掉还剩 60 拍：不缩短
  memset(&S, 0, sizeof(S));
  (void)RecoverSimCommit(&S, kFail1, 0x1u, 0x1u, 0x1u, 0u, 0x3u);
  Left = 60u;
  A = RecoverSimTick(&S, RKG_DISP_PORT0, kFail1 + RKG_DISP_RECOVER_DELAY_MS, 0u, 1u, &Left);
  Check(A == RKG_DISP_RECOVER_START && Left == 60u, "a longer simulated unplug in progress (60 polls) is not shortened");

  // ---- 第二个口：去抖两个方向都是 2 个采样，系统看到整 5 s 的拔掉
  {
    RKG_DISP_HPD_DEB_N Deb1 = RKG_DISP_HPD_DEB_N_INIT;
    uint32_t           T;
    uint32_t           Next = 0u;
    uint32_t           OffT = 0u;
    uint32_t           OnT = 0u;
    int                Changed;

    memset(&S, 0, sizeof(S));
    (void)RkgDispHpdDebStepN(&Deb1, 1, RKG_DISP_HPD_PORT1_SAMPLES, RKG_DISP_HPD_PORT1_SAMPLES);
    M = RecoverSimCommit(&S, 1000u, 0x2u, 0x2u, 0x2u, 0u, 0x3u);
    Left = 0u;
    for (T = 1100u; T < 1100u + 10000u; T += RKG_DISP_HPD_POLL_MS) {
      (void)RecoverSimTick(&S, RKG_DISP_PORT1, T, 0u, (Deb1.Stable == 1) ? 1u : 0u, &Left);
      Changed = RkgDispHpdDebStepN(&Deb1, (int)RkgDispCalcPort0Sample(1u, 0u, Left, &Next), RKG_DISP_HPD_PORT1_SAMPLES,
                                   RKG_DISP_HPD_PORT1_SAMPLES);
      Left = Next;
      if (Changed == 0) {
        OffT = T;
      } else if (Changed == 1) {
        OnT = T;
      }
    }
    Check(M == 0x2u && OffT != 0u && OnT - OffT == RKG_DISP_RECOVER_UNPLUG_MS && S.Reapply == 0x2u,
          "port 1 (switch 2): reported unplugged %u ms after the failure, plugged again %u ms later", OffT - 1000u,
          OnT - OffT);
  }

  // ---- 提交失败时请求的模式没有生效的口（RkgDispCalcCommitFailMask）
  {
    // 各口换回之后的结果 -> 位图。第一行是开发板实测：第一个口失败后回到提交前的模式，第二个口没有换模式。
    static const struct {
      uint32_t Res[3];
      uint32_t Want;
    } kMask[] = {
      { { RKG_DISP_MODESET_BACK, RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_SAME }, 0x1u },
      { { RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_SAME }, 0x0u },
      { { RKG_DISP_MODESET_OK, RKG_DISP_MODESET_OK, RKG_DISP_MODESET_SAME }, 0x0u },
      { { RKG_DISP_MODESET_BACK, RKG_DISP_MODESET_BACK, RKG_DISP_MODESET_SAME }, 0x3u },
      { { RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_REFUSED, RKG_DISP_MODESET_SAME }, 0x2u },
      { { RKG_DISP_MODESET_LOST, RKG_DISP_MODESET_OK, RKG_DISP_MODESET_SAME }, 0x1u },
      { { 7u, RKG_DISP_MODESET_SAME, RKG_DISP_MODESET_SAME }, 0x1u },          // 不认识的取值按没有生效
    };

    Bad = 0u;
    for (I = 0u; I < (uint32_t)(sizeof(kMask) / sizeof(kMask[0])); I++) {
      M = RkgDispCalcCommitFailMask(kMask[I].Res, 3u);
      if (M != kMask[I].Want) {
        Bad++;
        printf("        fail mask row %u: got 0x%x want 0x%x\n", I, M, kMask[I].Want);
      }
    }
    Check(Bad == 0u && RkgDispCalcCommitFailMask(NULL, 3u) == 0u && RkgDispCalcCommitFailMask(kMask[3].Res, 1u) == 0x1u,
          "commit fail mask: refused, back, lost and unknown results count, same and ok do not; board row (port 0 "
          "back, port 1 same) gives 0x1 (%u wrong)", Bad);
  }

  // ---- 时序提交失败时每条路径报什么（RkgDispCalcSetTimingPathOk 接 RkgDispCalcSetTimingLinkStatus）
  {
    uint32_t Ok;
    uint32_t Update;
    uint32_t Target;
    uint32_t Mask;
    uint32_t Want;

    // 开发板实测：两条路径，[0] 目标 1 更新类型 0（没有变化），[1] 目标 0 更新类型 2（换时序）；第一个口失败（位图 0x1）。
    // 改前两条都报 0xD，系统把两个源都设为不可见；现在没有变化的目标 1 报 0xE。
    Check(RkgDispCalcSetTimingLinkStatus(0u, 0u, RkgDispCalcSetTimingPathOk(0u, 0u, 0x1u, 1u)) == 0xEu &&
              RkgDispCalcSetTimingLinkStatus(2u, 0u, RkgDispCalcSetTimingPathOk(0u, 2u, 0x1u, 0u)) == 0xDu,
          "board set timings (target 1 update 0, target 0 update 2, port 0 failed): the unchanged path of target 1 "
          "reports 0xe, the failed path of target 0 reports 0xd");
    // 每个取值各一遍：提交成败 x 更新类型 0～3 x 失败位图 0～3 x 目标 0～2（目标 2 是 DP）。
    Bad = 0u;
    for (Ok = 0u; Ok < 2u; Ok++) {
      for (Update = 0u; Update < 4u; Update++) {
        for (Mask = 0u; Mask < 4u; Mask++) {
          for (Target = 0u; Target < 3u; Target++) {
            Want = (Ok != 0u || (Mask != 0u && Update == 0u && ((Mask >> Target) & 1u) == 0u)) ? 1u : 0u;
            if (RkgDispCalcSetTimingPathOk(Ok, Update, Mask, Target) != Want ||
                RkgDispCalcSetTimingLinkStatus(Update, 0u, Want) != ((Update == 3u || Want != 0u) ? 0xEu : 0xDu)) {
              Bad++;
            }
          }
        }
      }
    }
    Check(Bad == 0u, "set timing path result, 96 cells (commit ok x update 0-3 x fail mask 0-3 x target 0-2): only an "
          "unchanged path whose target is not in a non-empty fail mask keeps 0xe after a failed commit (%u wrong)", Bad);
    Check(RkgDispCalcSetTimingPathOk(0u, 0u, 0x0u, 1u) == 0u && RkgDispCalcSetTimingPathOk(0u, 0u, 0x1u, 0u) == 0u &&
              RkgDispCalcSetTimingPathOk(0u, 1u, 0x1u, 1u) == 0u && RkgDispCalcSetTimingPathOk(0u, 0u, 0x1u, 2u) == 1u &&
              RkgDispCalcSetTimingPathOk(0u, 0u, 0x1u, 32u) == 0u && RkgDispCalcSetTimingPathOk(0u, 0u, 0x1u, 0xFFFFFFFFu) == 0u,
          "set timing path result: an empty fail mask fails every path, the failed target fails, a changed path of "
          "another target fails, the unchanged dp path keeps 0xe, target numbers 32 and above fail");
  }

  // ---- 目标有没有源（RkgDispCalcRecoverFed）：有源号并且源可见
  {
    Check(RkgDispCalcRecoverFed(1u, RKG_DISP_SRC_COUNT, 0u) == 1u && RkgDispCalcRecoverFed(1u, RKG_DISP_SRC_COUNT, 1u) == 0u &&
              RkgDispCalcRecoverFed(0u, RKG_DISP_SRC_COUNT, 0u) == 1u && RkgDispCalcRecoverFed(2u, RKG_DISP_SRC_COUNT, 0u) == 1u &&
              RkgDispCalcRecoverFed(RKG_DISP_SRC_COUNT, RKG_DISP_SRC_COUNT, 0u) == 0u &&
              RkgDispCalcRecoverFed(RKG_DISP_FEED_NONE, RKG_DISP_SRC_COUNT, 0u) == 0u &&
              RkgDispCalcRecoverFed(RKG_DISP_FEED_NONE, RKG_DISP_SRC_COUNT, 1u) == 0u &&
              RkgDispCalcRecoverFed(0u, 0u, 0u) == 0u,
          "recover fed: a source number with a visible source counts as a source; a hidden source, no source "
          "(RKG_DISP_FEED_NONE) and a source number out of range do not");
  }

  // ---- 开发板实测：两台显示器、扩展，直接对第一个口换模式失败；系统不再提交，只把源设为不可见
  // 时刻取内核日志的毫秒：257850 提交失败（涉及两个口，两个口都有模式，开关 5 让第一个口失败），258871 线程到点
  // （日志写 1020 ms）。目标 0 由源 1 提供像素、目标 1 由源 0 提供像素；驱动的记录退回了提交前，两个目标都还有源号。
  {
    static const uint32_t kFail = 257850u;
    static const uint32_t kTick = 258871u;
    uint32_t T;
    uint32_t Hidden1;                              // 源 1（目标 0 的源）是不是不可见
    uint32_t Shown;

    // 改前的判定只看源号：两个口都判"目标已有源"，不恢复（开发板实测的两行 has source ... again ... no recovery）。
    Check(RkgDispCalcRecoverStart(kTick - kFail, 1u, 1u) == RKG_DISP_RECOVER_IN_TOPO,
          "board 257.85 s (before): judging by the source number alone, target 0 counts as fed 1021 ms after the "
          "failure and no recovery starts");
    // 现在：第一个口的源 1 不可见，到点开始恢复；第二个口的路径没有变化、报了 0xE，源 0 可见，不恢复。
    memset(&S, 0, sizeof(S));
    M = RecoverSimCommit(&S, kFail, 0x5u, 0x3u, 0x3u, 0u, 0x3u);
    Left = 0u;
    A = RecoverSimTick(&S, RKG_DISP_PORT1, kTick, RkgDispCalcRecoverFed(0u, RKG_DISP_SRC_COUNT, 0u), 1u, &Left);
    Check(M == 0x1u && S.Armed == 0x3u && A == RKG_DISP_RECOVER_IN_TOPO && Left == 0u && (S.Reapply & 0x2u) == 0u,
          "board 257.85 s: port 0 fails (switch 5), both ports are armed; port 1's source 0 stays visible, so port 1 "
          "drops its request at the check");
    A = RecoverSimTick(&S, RKG_DISP_PORT0, kTick, RkgDispCalcRecoverFed(1u, RKG_DISP_SRC_COUNT, 1u), 1u, &Left);
    Check(A == RKG_DISP_RECOVER_START && Left == RKG_DISP_RECOVER_UNPLUG_TICKS && S.Reapply == 0x1u && S.Req == 0u,
          "board 257.85 s: target 0 still records source 1, but the os hid it and did not show it again: port 0 "
          "starts the recovery at the check (reads as unplugged for %u polls)", Left);
    // 两个源都被设为不可见时（两条路径都报了 0xD 的情形，开发板实测的改前状态）两个口都恢复。
    memset(&S, 0, sizeof(S));
    (void)RecoverSimCommit(&S, kFail, 0x5u, 0x3u, 0x3u, 0u, 0x3u);
    Left = 0u;
    A = RecoverSimTick(&S, RKG_DISP_PORT1, kTick, RkgDispCalcRecoverFed(0u, RKG_DISP_SRC_COUNT, 1u), 1u, &Left);
    Check(A == RKG_DISP_RECOVER_START && S.Reapply == 0x2u,
          "both sources hidden after the failure: port 1 starts its recovery as well");

    // 整轮（120 s，线程每 250 ms 一拍）。失败后系统不再提交、源 1 一直不可见；恢复接回之后（失败后约 7 s）系统按保存
    // 的配置提交一次，两个口都给模式。开关 5（KEEP）时那一次第一个口仍失败，从此挂起，系统随后回退到只用目标 1；
    // 开关 1 时那一次成功，源 1 设回可见。两种都只开始一次恢复。
    for (I = 0u; I < 2u; I++) {
      uint32_t Switch = (I == 0u) ? 0x5u : 0x1u;

      memset(&S, 0, sizeof(S));
      (void)RecoverSimCommit(&S, kFail, Switch, 0x3u, 0x3u, 0u, 0x3u);
      Starts = 0u;
      Hidden1 = 1u;
      Shown = 0u;
      Left = 0u;
      for (T = kFail + 21u; T < kFail + 120000u; T += RKG_DISP_HPD_POLL_MS) {
        if (RecoverSimTick(&S, RKG_DISP_PORT0, T, RkgDispCalcRecoverFed(1u, RKG_DISP_SRC_COUNT, Hidden1), 1u, &Left) ==
            RKG_DISP_RECOVER_START) {
          Starts++;
        }
        (void)RecoverSimTick(&S, RKG_DISP_PORT1, T, RkgDispCalcRecoverFed(0u, RKG_DISP_SRC_COUNT, 0u), 1u, &Left);
        if (Shown == 0u && T >= kFail + 7000u) {
          // 接回之后系统重新套用保存的配置；失败时再试只用目标 0 的一张，最后停在只用目标 1。
          Shown = 1u;
          if (RecoverSimCommit(&S, T, Switch, 0x3u, 0x3u, 0u, 0x3u) == 0u) {
            Hidden1 = 0u;
          } else {
            (void)RecoverSimCommit(&S, T + 20u, Switch, 0x1u, 0x1u, 0u, 0x3u);
            (void)RecoverSimCommit(&S, T + 40u, Switch, 0x2u, 0x2u, 0u, 0x3u);
          }
        }
      }
      if (I == 0u) {
        Check(Starts == 1u && S.Hold == 0x1u && S.Req == 0u && Hidden1 == 1u && S.HeldFails[0] == 1u,
              "board wiring, switch 5 (the failure persists): one recovery in 120 s, the put-back commit fails and "
              "port 0 is held (hold 0x%x, %u held failure(s), %u start(s))", S.Hold, S.HeldFails[0], Starts);
      } else {
        Check(Starts == 1u && S.Hold == 0u && S.Req == 0u && Hidden1 == 0u,
              "board wiring, switch 1 (a passing failure): one recovery in 120 s, the put-back commit succeeds and "
              "nothing is held (hold 0x%x, %u start(s))", S.Hold, Starts);
      }
    }
  }

  // ---- 提交失败并按快照写回之后第一个口的桌面窗口：记录在 ESMART2，要不要搬回 CLUSTER2
  // 开发板实测：DeskCluster 3，写回之后 port0 desktop ESMART2；提交前的窗口是 1280x720 拉伸到 3840x2160（缩放 3）。
  // 搬回的判定是 RkgDispCalcPort0DeskClosedPlan（驱动里由 RkgDispPort0DeskToClusterClosed 执行），几何按 Cluster 窗口核对。
  {
    const uint32_t    Take = RkgDispCalcScanAddrUsable(0xE5D10000ull);   // 开发板实测的固件帧缓冲地址
    RKG_DISP_WIN_GEOM G;
    const char       *Why = NULL;
    uint32_t          Fits;

    Check(RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_STRETCHED, 1280u, 720u, 5120u, 3840u, 2160u,
                               &G) == 1u,
          "board pre-commit window 1280x720 pitch 5120 stretched to 3840x2160: geometry built");
    Fits = RkgDispCalcScaleGeomFits(RKG_DISP_SCALE_WIN_CLUSTER, &G);
    Check(Take == 1u && Fits == RKG_DISP_SCALE_OK &&
              RkgDispCalcPort0DeskClosedPlan(3u, Take, 1u, 1u, RKG_DISP_WIN_ESMART2, 1u, Fits, &Why) == RKG_DISP_DESK_R_OK,
          "board after the snapshot write back (DeskCluster 3, record on esmart2, x3 window): the record moves back "
          "to cluster2");
    // 提交前没有几何（提交前没有生效模式的一支）时不核对缩放。
    Check(RkgDispCalcPort0DeskClosedPlan(3u, Take, 1u, 1u, RKG_DISP_WIN_ESMART2, 1u, RKG_DISP_SCALE_OK, NULL) ==
              RKG_DISP_DESK_R_OK,
          "no pre-commit geometry: the record moves back to cluster2");
    // 不搬的各格：记录已在 CLUSTER2、开关 bit0 没设、快照缺 Cluster 项、电源域关、窗口超出 Cluster 的缩放范围。
    Check(RkgDispCalcPort0DeskClosedPlan(3u, Take, 1u, 1u, RKG_DISP_WIN_CLUSTER2, 1u, Fits, NULL) == RKG_DISP_DESK_R_STATE &&
              RkgDispCalcPort0DeskClosedPlan(2u, Take, 1u, 1u, RKG_DISP_WIN_ESMART2, 1u, Fits, &Why) == RKG_DISP_DESK_R_OFF &&
              Why == NULL &&
              RkgDispCalcPort0DeskClosedPlan(3u, Take, 1u, 0u, RKG_DISP_WIN_ESMART2, 1u, Fits, NULL) ==
                  RKG_DISP_DESK_R_NOCLUSTER &&
              RkgDispCalcPort0DeskClosedPlan(3u, Take, 1u, 1u, RKG_DISP_WIN_ESMART2, 0u, Fits, NULL) == RKG_DISP_DESK_R_POWER,
          "the record is not moved when it is already on cluster2, DeskCluster bit0 is off, the snapshot has no cluster "
          "items or the cluster2 power domain is off");
    Check(RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 640u, 360u, 2560u, 3840u, 2160u,
                               &G) == 1u &&
              RkgDispCalcPort0DeskClosedPlan(3u, Take, 1u, 1u, RKG_DISP_WIN_ESMART2, 1u,
                                             RkgDispCalcScaleGeomFits(RKG_DISP_SCALE_WIN_CLUSTER, &G), &Why) ==
                  RKG_DISP_DESK_R_SCALE && Why != NULL,
          "a x6 window (640x360 to 3840x2160) is beyond the cluster window: the record stays on esmart2");
  }
}

// ---- 第二个口换模式全部失败之后的待报断开（RkgDispCalcPort1DiscAct） ----------------------------------------------
// 驱动里登记在 RkgDispPort1SetMode（提交的调用栈里），判定与上报在热插拔线程（RkgDispHpdPort1PendingDisc）。
// 序列一段沿用上面的 RECOVER_SIM：提交一侧排不排恢复、线程一侧恢复什么时候开始按拔掉读，都与驱动同一组纯函数。

// 线程一侧对登记的一拍，先后与驱动相同：先走恢复（RecoverSimTick），再按剩余拍数采样（减一拍），再判登记。
// 恢复按拔掉读满 RKG_DISP_HPD_PULSE_MS 之后拔掉一支上报，上报清掉登记（RkgDispHpdChange）。回这一拍的判定。
static uint32_t
Port1DiscSimTick (RECOVER_SIM *S, uint32_t NowMs, uint32_t RegMs, uint32_t Connected, uint32_t *Left, uint32_t *Pending)
{
  uint32_t Act;

  (void)RecoverSimTick(S, 1u, NowMs, 0u, 1u, Left);   // 目标 1 没有源（系统撤掉了路径），显示器一直接着
  if (*Left != 0u) {
    (*Left)--;
    if ((RKG_DISP_RECOVER_UNPLUG_TICKS - *Left) * RKG_DISP_HPD_POLL_MS > RKG_DISP_HPD_PULSE_MS) {
      *Pending = 0u;                                    // 恢复的拔掉一支已经上报断开
    }
  }
  Act = RkgDispCalcPort1DiscAct(*Pending, NowMs - RegMs, 0u, ((S->Req & 0x2u) != 0u) ? 1u : 0u, (*Left != 0u) ? 1u : 0u,
                                (*Left != 0u) ? 0u : 1u, Connected);
  if (Act == RKG_DISP_P1DISC_DROP || Act == RKG_DISP_P1DISC_REPORT) {
    *Pending = 0u;
  }
  return Act;
}

void
TestPort1QueuedDisc (void)
{
  // 登记、距登记的 ms、DDI 在不在、恢复排着、恢复正在按拔掉读、稳定态接着、连接态 -> 期望
  static const uint32_t kRow[12][8] = {
    { 0u, 5000u, 0u, 0u, 0u, 1u, 0u, RKG_DISP_P1DISC_NONE },                        // 没有登记
    { 0u, 5000u, 0u, 0u, 0u, 1u, 1u, RKG_DISP_P1DISC_NONE },
    { 1u, 0u, 1u, 1u, 1u, 0u, 1u, RKG_DISP_P1DISC_DROP },                           // 连接态回到 1 先于其余各项
    { 1u, 5000u, 0u, 0u, 0u, 1u, 1u, RKG_DISP_P1DISC_DROP },
    { 1u, 5000u, 1u, 0u, 0u, 1u, 0u, RKG_DISP_P1DISC_WAIT },                        // 时序提交或电源 DDI 还在
    { 1u, 0u, 0u, 0u, 0u, 1u, 0u, RKG_DISP_P1DISC_WAIT },                           // 刚登记
    { 1u, RKG_DISP_P1DISC_WAIT_MS - 1u, 0u, 0u, 0u, 1u, 0u, RKG_DISP_P1DISC_WAIT },
    { 1u, RKG_DISP_P1DISC_WAIT_MS, 0u, 0u, 0u, 1u, 0u, RKG_DISP_P1DISC_REPORT },    // 恢复挂起或不排时
    { 1u, 5000u, 0u, 1u, 0u, 1u, 0u, RKG_DISP_P1DISC_WAIT },                        // 恢复排着
    { 1u, 5000u, 0u, 0u, 1u, 1u, 0u, RKG_DISP_P1DISC_WAIT },                        // 恢复正在按拔掉读
    { 1u, 5000u, 0u, 0u, 0u, 0u, 0u, RKG_DISP_P1DISC_WAIT },                        // 稳定态是拔掉（脉冲压着）
    { 7u, 0xFFFFFFFFu, 0u, 0u, 0u, 1u, 0u, RKG_DISP_P1DISC_REPORT },                // 登记过多次、很久之后
  };
  uint32_t Bad = 0u;
  uint32_t I;
  uint32_t A;

  printf("[port 1 queued disconnect after every mode change try failed]\n");
  for (I = 0u; I < 12u; I++) {
    A = RkgDispCalcPort1DiscAct(kRow[I][0], kRow[I][1], kRow[I][2], kRow[I][3], kRow[I][4], kRow[I][5], kRow[I][6]);
    if (A != kRow[I][7]) {
      Bad++;
      printf("        row %u: action %u (want %u)\n", I, A, kRow[I][7]);
    }
  }
  Check(Bad == 0u, "port 1 queued disconnect: 12 rows, none without a queue entry, drop when Tgt[1].Connected is 1, wait "
        "in a ddi, below %u ms, while the recovery is armed or reading unplugged, or the port reads unplugged; report "
        "otherwise (%u wrong)", (unsigned)RKG_DISP_P1DISC_WAIT_MS, Bad);

  // 序列：第二个口的硬件设不上请求的模式（HwBad bit1），显示器一直接着，线程每 250 ms 一拍。
  {
    RECOVER_SIM S;
    uint32_t    Left = 0u;
    uint32_t    Pending = 0u;
    uint32_t    RegMs;
    uint32_t    T;
    uint32_t    Act;
    uint32_t    Fail;
    uint32_t    Reported = 0u;
    uint32_t    Started = 0u;
    uint32_t    FirstReport = 0u;

    memset(&S, 0, sizeof(S));
    // 1. 第一次失败：排恢复。登记一直等到恢复的拔掉一支上报，线程自己不报。
    RegMs = 100u;
    Fail = RecoverSimCommit(&S, RegMs, 0u, 0x2u, 0x2u, 0x2u, 0x3u);
    Pending = 1u;
    for (T = 250u; T <= 10000u && Pending != 0u; T += 250u) {
      Act = Port1DiscSimTick(&S, T, RegMs, 0u, &Left, &Pending);
      Reported += (Act == RKG_DISP_P1DISC_REPORT) ? 1u : 0u;
      Started |= (Left != 0u) ? 1u : 0u;
    }
    Check(Fail == 0x2u && S.Armed == 0x2u && Started != 0u && Pending == 0u && Reported == 0u,
          "port 1 first failure: recovery armed (0x%x), the recovery reads unplugged (%u) and its unplug report clears "
          "the queue entry (pending %u); the thread reports nothing itself (%u report(s))", S.Armed, Started, Pending,
          Reported);
    // 跑完按拔掉读的剩余拍数：接回之后系统按保存的配置重新套用。
    for (; Left != 0u; T += 250u) {
      (void)Port1DiscSimTick(&S, T, RegMs, 0u, &Left, &Pending);
    }

    // 2. 接回之后重新套用的那一次也失败：从这一次起挂起，不排恢复。登记满 RKG_DISP_P1DISC_WAIT_MS 时由线程上报。
    RegMs = T;
    Fail = RecoverSimCommit(&S, RegMs, 0u, 0x2u, 0x2u, 0x2u, 0x3u);
    Pending = 1u;
    Reported = 0u;
    for (T = RegMs + 250u; T <= RegMs + 5000u && Pending != 0u; T += 250u) {
      Act = Port1DiscSimTick(&S, T, RegMs, 0u, &Left, &Pending);
      if (Act == RKG_DISP_P1DISC_REPORT && Reported++ == 0u) {
        FirstReport = T - RegMs;
      }
    }
    Check(Fail == 0x2u && S.GiveUp == 0x2u && S.Armed == 0u && S.Hold == 0x2u && Reported == 1u &&
              FirstReport == RKG_DISP_P1DISC_WAIT_MS,
          "port 1 reapply after the recovery also fails: held (give up 0x%x, hold 0x%x), no recovery armed; the thread "
          "reports child 1 disconnected once, %u ms after the queue entry (%u report(s))", S.GiveUp, S.Hold, FirstReport,
          Reported);

    // 3. 挂起期间又失败一次（系统没收到断开之前送的提交）：同样由线程上报。
    RegMs = T;
    Fail = RecoverSimCommit(&S, RegMs, 0u, 0x2u, 0x2u, 0x2u, 0x3u);
    Pending = 1u;
    Reported = 0u;
    FirstReport = 0u;
    for (T = RegMs + 250u; T <= RegMs + 5000u && Pending != 0u; T += 250u) {
      Act = Port1DiscSimTick(&S, T, RegMs, 0u, &Left, &Pending);
      if (Act == RKG_DISP_P1DISC_REPORT && Reported++ == 0u) {
        FirstReport = T - RegMs;
      }
    }
    Check(Fail == 0x2u && S.Held == 0x2u && S.Armed == 0u && Reported == 1u && FirstReport == RKG_DISP_P1DISC_WAIT_MS,
          "port 1 fails again while held (held 0x%x): no recovery, the thread reports once at %u ms", S.Held,
          FirstReport);

    // 4. 登记之后 500 ms 一次提交点亮了第二个口（Tgt[1].Connected 回到 1）：清掉登记，不上报。
    RegMs = T;
    Pending = 1u;
    Act = Port1DiscSimTick(&S, RegMs + 250u, RegMs, 0u, &Left, &Pending);
    A = Port1DiscSimTick(&S, RegMs + 500u, RegMs, 1u, &Left, &Pending);
    Check(Act == RKG_DISP_P1DISC_WAIT && A == RKG_DISP_P1DISC_DROP && Pending == 0u,
          "port 1 lit again by a later commit 500 ms after the queue entry: wait (%u), then drop (%u), nothing reported",
          Act, A);
  }
}

// ---- 时序提交路径的校验与提交计划输入 ------------------------------------------------------------------------------

void
TestSetTimingPaths (void)
{
  RKG_DISP_SET_TIMING_IN     In[3];
  RKG_DISP_SET_TIMING_OUT    Out[3];
  RKG_DISP_SET_TIMING_REJECT Rej;
  uint32_t                   CurEnc[2];   // 两个目标当前的线路编码，线路格式为 0 的路径按它沿用
  uint32_t                   CurBits[2];
  uint32_t                   i;
  uint32_t                   a;

  Section("DSP-TOP-STIM set timing paths");

  // 尚未上板：系统送来的路径信息没有板上读数，按 SDK 把更新类型、活动位、线路格式与色彩空间的每个取值各输一遍。
  // 更新类型的四个取值（DXGK_PATH_UPDATE 0～3），每种配单路径目标 0、活动 1、RGB 8 位、G22_P709。
  for (i = 0u; i < 4u; i++) {
    memset(&In[0], 0, sizeof(In[0]));
    memset(&Out[0], 0, sizeof(Out[0]));
    memset(&Rej, 0, sizeof(Rej));
    In[0].Target = 0u;
    In[0].Update = i;
    In[0].Active = 1u;
    In[0].WireFormat = 0x02u << 2;       // Rgb 字段置 8 位（D3DKMDT_BITS_PER_COMPONENT_08）
    In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
    Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK && Out[0].Target == 0u &&
          Out[0].Update == i && Out[0].Active == 1u && Out[0].Encoding == RKG_DISP_WIRE_RGB &&
          Out[0].Bits == 8u && Out[0].ColorSpace == RKG_DISP_SET_TIMING_CS_G22_P709 &&
          Rej.Path == RKG_DISP_SET_TIMING_NO_PATH, "1 path, update %u: target 0 active, RGB 8-bit, G22_P709", i);
  }

  // 单路径目标 1：四种编码各取一档位深。位深标志 8 位 = 0x02、10 位 = 0x04、12 位 = 0x08。
  {
    static const struct {
      uint32_t Wire;
      uint32_t Encoding;
      uint32_t Bits;
    } Cells[] = {
      { 0x02u << 2,  RKG_DISP_WIRE_RGB,     8u },    //  Rgb 8 位
      { 0x04u << 2,  RKG_DISP_WIRE_RGB,    10u },    //  Rgb 10 位
      { 0x04u << 8,  RKG_DISP_WIRE_YUV444, 10u },    //  YCbCr444 10 位
      { 0x08u << 14, RKG_DISP_WIRE_YUV422, 12u },    //  YCbCr422 12 位
      { 0x02u << 20, RKG_DISP_WIRE_YUV420,  8u },    //  YCbCr420 8 位
    };

    for (i = 0u; i < (uint32_t)(sizeof(Cells) / sizeof(Cells[0])); i++) {
      memset(&In[0], 0, sizeof(In[0]));
      memset(&Out[0], 0, sizeof(Out[0]));
      memset(&Rej, 0, sizeof(Rej));
      In[0].Target = 1u;
      In[0].Update = 1u;
      In[0].Active = 1u;
      In[0].WireFormat = Cells[i].Wire;
      In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
      Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK && Out[0].Target == 1u &&
            Out[0].Encoding == Cells[i].Encoding && Out[0].Bits == Cells[i].Bits &&
            Out[0].ColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020,
            "1 path target 1, wire 0x%08x: encoding %u, %u bits, G2084_P2020", Cells[i].Wire, Cells[i].Encoding,
            Cells[i].Bits);
    }
  }

  // 两路径：扩展与复制在路径输入里都是目标 0 与目标 1 各一条（源的关系不在这份输入里，本函数不判），
  // 两种顺序各输入一遍。位深取 8 位 RGB。
  memset(&In[0], 0, sizeof(In[0]));
  memset(&In[1], 0, sizeof(In[1]));
  memset(&Out[0], 0, sizeof(Out));
  memset(&Rej, 0, sizeof(Rej));
  In[0].Target = 0u;
  In[0].Update = 1u;
  In[0].Active = 1u;
  In[0].WireFormat = 0x02u << 2;
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In[1].Target = 1u;
  In[1].Update = 1u;
  In[1].Active = 1u;
  In[1].WireFormat = 0x02u << 2;
  In[1].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  Check(RkgDispCalcSetTimingPaths(In, 2u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK && Out[0].Target == 0u &&
        Out[1].Target == 1u && Out[0].Encoding == RKG_DISP_WIRE_RGB && Out[1].Encoding == RKG_DISP_WIRE_RGB,
        "2 paths (extend): targets 0 and 1, both RGB 8-bit");
  In[0].Target = 1u;
  In[0].Update = 0u;                       // 复制时第二条路径常是"未变"
  In[1].Target = 0u;
  In[1].Update = 0u;
  Check(RkgDispCalcSetTimingPaths(In, 2u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK && Out[0].Target == 1u &&
        Out[1].Target == 0u && Out[0].Update == 0u && Out[1].Update == 0u,
        "2 paths (clone order): targets 1 and 0, both unchanged");

  // 开发板实测（停设备时旧驱动实例收到的请求）：路径 0 是目标 1、更新类型 0、
  // 活动 1、RGB 8 位、cs 0；路径 1 是目标 0、SelectedWireFormat 整值 0x0、cs 0（当时的日志在 wire 校验处
  // 拒绝，路径 1 的更新类型与活动位没有解码出来，按同一次请求的两条路径取 0 与 1）。两个目标的记录都是
  // RGB 8 位（系统当时两个目标都选了 RGB 8 位）。改动前路径 1 判 wire 参数错使整次调用失败；改动后沿用
  // 目标当前的编码 RGB 8 位，整次调用成功。
  memset(In, 0, sizeof(In));
  memset(Out, 0, sizeof(Out));
  memset(&Rej, 0, sizeof(Rej));
  In[0].Target = 1u;
  In[0].Update = 0u;
  In[0].Active = 1u;
  In[0].WireFormat = 0x02u << 2;           // 日志原文：rgb 8-bit
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In[1].Target = 0u;
  In[1].Update = 0u;
  In[1].Active = 1u;
  In[1].WireFormat = 0x00000000u;          // 日志原文：field wire value 0x0
  In[1].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  CurEnc[0] = RKG_DISP_WIRE_RGB;
  CurBits[0] = 8u;
  CurEnc[1] = RKG_DISP_WIRE_RGB;
  CurBits[1] = 8u;
  Check(RkgDispCalcSetTimingPaths(In, 2u, Out, 3u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
        Out[0].Target == 1u && Out[0].Encoding == RKG_DISP_WIRE_RGB && Out[0].Bits == 8u &&
        Out[1].Target == 0u && Out[1].Encoding == RKG_DISP_WIRE_RGB && Out[1].Bits == 8u &&
        Rej.Path == RKG_DISP_SET_TIMING_NO_PATH,
        "board stop-device request: the path with wire 0x0 keeps rgb 8-bit, the call succeeds");

  // 一条路径线路格式为 0：更新类型取 0～3、活动位取 0/1，逐组核对沿用当前编码（目标 1 记 4:4:4 10 位）。
  CurEnc[0] = RKG_DISP_WIRE_RGB;
  CurBits[0] = 8u;
  CurEnc[1] = RKG_DISP_WIRE_YUV444;
  CurBits[1] = 10u;
  for (i = 0u; i < 4u; i++) {
    for (a = 0u; a < 2u; a++) {
      memset(&In[0], 0, sizeof(In[0]));
      memset(&Out[0], 0, sizeof(Out[0]));
      memset(&Rej, 0, sizeof(Rej));
      In[0].Target = 1u;
      In[0].Update = i;
      In[0].Active = a;
      In[0].WireFormat = 0u;
      In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
      Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
            Out[0].Update == i && Out[0].Active == a && Out[0].Encoding == RKG_DISP_WIRE_YUV444 &&
            Out[0].Bits == 10u,
            "1 path with wire 0, update %u active %u: keeps the current encoding yuv444 10-bit", i, a);
    }
  }

  // 线路格式：合计 0 位是"这次没有选编码"，不是参数错——VidPn 元素未变的请求（停设备、开关显示器电源）系统
  // 可以不带 SelectedWireFormat，沿用 CurEncoding/CurBits 给的当前编码；两位以上、Intensity、6 位与 14 位仍是
  // 参数错；Preference 非 0 被忽略。
  memset(&In[0], 0, sizeof(In[0]));
  In[0].Target = 0u;
  In[0].Update = 1u;
  In[0].Active = 1u;
  In[0].WireFormat = 0u;
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  Rej.Path = 0u;
  Rej.Field = 0u;
  Rej.Value = 0u;
  CurEnc[0] = RKG_DISP_WIRE_YUV444;
  CurBits[0] = 10u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
        Out[0].Encoding == RKG_DISP_WIRE_YUV444 && Out[0].Bits == 10u &&
        Rej.Path == RKG_DISP_SET_TIMING_NO_PATH,
        "wire 0 bits: accepted, keeps the current encoding yuv444 10-bit");
  // 仅置 Preference 位（[1:0]，其余 0）：五个编码组合计仍是 0 位，与整值 0 同样按"没有选编码"收下并沿用
  // 当前编码——Preference 在这个接口里由系统置 0、驱动忽略，判"有没有选编码"只看上面的 30 位。两个值
  // （0x1、0x3）在更新类型 0～3 下各输入一遍。
  {
    static const uint32_t PrefWires[2] = { 0x1u, 0x3u };

    for (i = 0u; i < 4u; i++) {
      for (a = 0u; a < 2u; a++) {
        In[0].Update = i;
        In[0].WireFormat = PrefWires[a];
        Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
              Out[0].Update == i && Out[0].Encoding == RKG_DISP_WIRE_YUV444 && Out[0].Bits == 10u &&
              Rej.Path == RKG_DISP_SET_TIMING_NO_PATH,
              "wire 0x%08x (preference bits only), update %u: accepted, keeps the current encoding yuv444 10-bit",
              PrefWires[a], i);
      }
    }
  }
  In[0].Update = 1u;
  In[0].WireFormat = 0u;
  CurEnc[0] = 9u;                          // 记录里的编码越出取值：按没有记录处理，回 RGB 8 位
  CurBits[0] = 7u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
        Out[0].Encoding == RKG_DISP_WIRE_RGB && Out[0].Bits == 8u,
        "wire 0 bits with no valid record: rgb 8-bit fallback");
  In[0].WireFormat = 0x02u << 2;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
        Out[0].Encoding == RKG_DISP_WIRE_RGB && Out[0].Bits == 8u, "wire 1 bit: accepted (rgb 8-bit)");
  In[0].WireFormat = (0x02u << 2) | (0x04u << 8);
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_WIRE &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_WIRE && Rej.Value == ((0x02u << 2) | (0x04u << 8)),
        "wire 2 bits: rejected (field wire, both bits)");
  In[0].WireFormat = 0x01u | (0x02u << 2);
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK,
        "preference bit set: accepted (ignored by the driver)");
  In[0].WireFormat = 0x02u << 26;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_WIRE,
        "intensity field: rejected (driver never reports it)");
  In[0].WireFormat = 0x01u << 2;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_WIRE, "rgb 6-bit: rejected");
  In[0].WireFormat = 0x10u << 2;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_WIRE, "rgb 14-bit: rejected");

  // 输出色彩空间：G22_P709 与 G2084_P2020 放行；RESERVED（4）与 30～33 是已定义但本驱动不支持的值，
  // 返回 color-unsupported；未定义的值与超出该枚举范围的值按参数错返回 color。
  // G2084_P2020 另判拓扑——复制模式或第一个口在 FirstPortModeset = 0 时按 color-unsupported 回。
  In[0].WireFormat = 0x02u << 2;
  In[0].FirstPortModeset = 1u;
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK, "color space G22_P709: accepted");
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK, "color space G2084_P2020: accepted");
  // 第一个口归固件（FirstPortModeset = 0）：目标 0 的 G2084_P2020 不支持，字段与原值写 12。
  In[0].FirstPortModeset = 0u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_COLOR && Rej.Value == RKG_DISP_SET_TIMING_CS_G2084_P2020,
        "target 0, G2084_P2020, FirstPortModeset 0: unsupported (field color)");
  // 同一个开关只拦 G2084_P2020：G22_P709 在第一个口归固件时照常放行。
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK,
        "target 0, G22_P709, FirstPortModeset 0: accepted");
  // 复制模式：两个目标都不支持 G2084_P2020（系统要求 HDR 目标独占一个源）。
  In[0].FirstPortModeset = 1u;
  In[0].Copy = 1u;
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_COLOR && Rej.Value == RKG_DISP_SET_TIMING_CS_G2084_P2020,
        "target 0, G2084_P2020, clone: unsupported (field color)");
  In[0].Target = 1u;
  In[0].FirstPortModeset = 0u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED,
        "target 1, G2084_P2020, clone: unsupported");
  // 第二个口不受 FirstPortModeset 影响：非复制时 G2084_P2020 放行。
  In[0].Copy = 0u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK,
        "target 1, G2084_P2020, FirstPortModeset 0: accepted");
  In[0].Target = 0u;
  In[0].FirstPortModeset = 1u;
  In[0].ColorSpace = 4u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_COLOR && Rej.Value == 4u,
        "color space RESERVED (4): unsupported (field color)");
  In[0].ColorSpace = 30u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_COLOR && Rej.Value == 30u,
        "color space G22_P709_WCG (30): unsupported (field color)");
  In[0].ColorSpace = 1u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_COLOR &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_COLOR && Rej.Value == 1u,
        "color space 1 (undefined): rejected (field color)");
  In[0].ColorSpace = 0xFFFFFFFFu;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_COLOR &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_COLOR && Rej.Value == 0xFFFFFFFFu,
        "color space outside enum (0xFFFFFFFF): rejected");

  // 目标号越界。
  In[0].Target = 2u;
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_TARGET && Rej.Path == 0u &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_TARGET && Rej.Value == 2u, "target 2: rejected (range)");

  // 同一目标两条路径：第二条拒绝，明细写它的序号与目标号。
  In[0].Target = 0u;
  In[1].Target = 0u;
  In[1].Update = 1u;
  In[1].Active = 1u;
  In[1].WireFormat = 0x02u << 2;
  In[1].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  Check(RkgDispCalcSetTimingPaths(In, 2u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_DUP_TARGET && Rej.Path == 1u &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_TARGET && Rej.Value == 0u,
        "target 0 twice: rejected at path 1 (field target)");

  // 更新类型与活动位的越界值（SDK 里各是 2 位与 1 位字段，越界只可能来自调用方抄错）。
  In[0].Target = 0u;
  In[0].Update = 4u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_UPDATE &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_UPDATE && Rej.Value == 4u, "update 4: rejected (field update)");
  In[0].Update = 1u;
  In[0].Active = 2u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_ACTIVE &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_ACTIVE && Rej.Value == 2u, "active 2: rejected (field active)");

  // 整次调用的坏参数：三条路径、输入为空、输出为空、输出容量不够；0 条路径视为空拓扑。
  In[0].Active = 1u;
  Check(RkgDispCalcSetTimingPaths(In, 3u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_PATH_COUNT &&
        Rej.Path == RKG_DISP_SET_TIMING_NO_PATH && Rej.Field == RKG_DISP_SET_TIMING_FIELD_COUNT &&
        Rej.Value == 3u, "3 paths: rejected (path count, no path)");
  Check(RkgDispCalcSetTimingPaths(NULL, 1u, Out, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_BAD_ARG &&
        Rej.Path == RKG_DISP_SET_TIMING_NO_PATH && Rej.Field == RKG_DISP_SET_TIMING_FIELD_INPUT &&
        Rej.Value == 1u, "NULL input: rejected (field input)");
  Check(RkgDispCalcSetTimingPaths(In, 1u, NULL, 3u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_BAD_ARG &&
        Rej.Path == RKG_DISP_SET_TIMING_NO_PATH && Rej.Field == RKG_DISP_SET_TIMING_FIELD_OUTPUT &&
        Rej.Value == 1u, "NULL output: rejected (field output)");
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 0u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_BAD_ARG &&
        Rej.Path == RKG_DISP_SET_TIMING_NO_PATH && Rej.Field == RKG_DISP_SET_TIMING_FIELD_CAPACITY &&
        Rej.Value == 0u, "output capacity 0: rejected (field capacity)");
  Check(RkgDispCalcSetTimingPaths(NULL, 0u, NULL, 0u, HOST_TGT_HDMI, NULL, NULL, NULL) == RKG_DISP_SET_TIMING_OK,
        "0 paths: empty topology accepted, no outputs");

  // 名表逐项核对。
  Check(strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_OK), "ok") == 0 &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_BAD_ARG), "bad-arg") == 0 &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_PATH_COUNT), "path-count") == 0 &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_TARGET), "target") == 0 &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_DUP_TARGET), "dup-target") == 0 &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_UPDATE), "update") == 0 &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_ACTIVE), "active") == 0 &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_WIRE), "wire") == 0 &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_COLOR), "color") == 0 &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED), "color-unsupported") == 0 &&
        strcmp(RkgDispCalcSetTimingName(99u), "unknown") == 0, "result names: 10 codes and unknown");
  Check(strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_NONE), "none") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_COUNT), "count") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_TARGET), "target") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_UPDATE), "update") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_ACTIVE), "active") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_WIRE), "wire") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_COLOR), "color") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_INPUT), "input") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_OUTPUT), "output") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(RKG_DISP_SET_TIMING_FIELD_CAPACITY), "capacity") == 0 &&
        strcmp(RkgDispCalcSetTimingFieldName(99u), "unknown") == 0, "field names: 10 fields and unknown");
}

// 系统没有填的字段沿用当前值（RkgDispCalcSetTimingPaths 的 Kept）：被移除的路径上不合格的线路格式与不接受的
// 色彩空间、没有选线路格式的路径上的 RESERVED 色彩空间，都不判参数错、不判不支持。选了线路格式的未移除路径上
// RESERVED 仍是不支持。
void
TestSetTimingKept (void)
{
  RKG_DISP_SET_TIMING_IN     In[2];
  RKG_DISP_SET_TIMING_OUT    Out[2];
  RKG_DISP_SET_TIMING_REJECT Rej;
  RKG_DISP_STPWR_IN          PwrIn;
  RKG_DISP_STPWR_OUT         PwrOut;
  uint32_t                   CurEnc[2];
  uint32_t                   CurBits[2];
  uint32_t                   Got;
  uint32_t                   Bad;
  uint32_t                   u;
  uint32_t                   a;
  uint32_t                   k;
  const uint32_t             Both = RKG_DISP_SET_TIMING_KEPT_WIRE | RKG_DISP_SET_TIMING_KEPT_COLOR;
  // 被移除的路径上不合格的线路格式：两个编码字段各置一位、Intensity 8 位、RGB 6 位、RGB 14 位、30 位全置
  static const uint32_t kBadWire[] = {
    (0x02u << 2) | (0x02u << 8), 0x02u << 26, 0x01u << 2, 0x10u << 2, 0xFFFFFFFCu,
  };
  // 本驱动不接受的色彩空间：RESERVED、30～33（已定义）、1 与枚举之外的值（未定义）
  static const uint32_t kBadCs[] = { 4u, 30u, 31u, 32u, 33u, 1u, 11u, 0xFFFFFFFFu };

  Section("DSP-TOP-STIM set timings kept fields");

  CurEnc[0] = RKG_DISP_WIRE_RGB;
  CurBits[0] = 8u;
  CurEnc[1] = RKG_DISP_WIRE_RGB;
  CurBits[1] = 8u;

  // ---- 开发板实测：重启 GPU 设备、旧实例停设备时的一次提交。两条路径：[0] 目标 1、更新类型 0、活动 1、
  // RGB 8 位、色彩空间 0；[1] 目标 0、更新类型 3（移除）、活动 0、线路格式 0、色彩空间 4（RESERVED）。
  // 两个目标当前都是 RGB 8 位、色彩空间 0；第一个口由驱动换模式（FirstPortModeset 1）。
  memset(In, 0, sizeof(In));
  memset(Out, 0xA5, sizeof(Out));
  memset(&Rej, 0, sizeof(Rej));
  In[0].Target = 1u;
  In[0].Update = 0u;
  In[0].Active = 1u;
  In[0].WireFormat = 0x02u << 2;
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In[0].FirstPortModeset = 1u;
  In[1].Target = 0u;
  In[1].Update = 3u;
  In[1].Active = 0u;
  In[1].WireFormat = 0u;
  In[1].ColorSpace = 4u;
  In[1].FirstPortModeset = 1u;
  Got = RkgDispCalcSetTimingPaths(In, 2u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_OK && Rej.Path == RKG_DISP_SET_TIMING_NO_PATH &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_NONE,
        "board stop-device request (target 0 update 3 active 0 wire 0 cs 4): accepted, nothing rejected (result %u %s, "
        "field %s value 0x%x)", Got, RkgDispCalcSetTimingName(Got), RkgDispCalcSetTimingFieldName(Rej.Field), Rej.Value);
  Check(Out[1].Target == 0u && Out[1].Update == 3u && Out[1].Active == 0u && Out[1].Encoding == RKG_DISP_WIRE_RGB &&
        Out[1].Bits == 8u && Out[1].ColorSpace == RKG_DISP_SET_TIMING_CS_G22_P709 && Out[1].Kept == Both,
        "board stop-device request: the removed path keeps rgb 8-bit and color space 0 (got %s %u-bit cs %u kept 0x%x)",
        RkgDispCalcSetTimingWireName(Out[1].Encoding), Out[1].Bits, Out[1].ColorSpace, Out[1].Kept);
  Check(Out[0].Target == 1u && Out[0].Update == 0u && Out[0].Active == 1u && Out[0].Encoding == RKG_DISP_WIRE_RGB &&
        Out[0].Bits == 8u && Out[0].ColorSpace == RKG_DISP_SET_TIMING_CS_G22_P709 && Out[0].Kept == 0u,
        "board stop-device request: the other path (target 1 update 0 active 1 rgb 8-bit cs 0) is decoded as sent, "
        "kept 0x%x", Out[0].Kept);
  // 这条路径之后的三步：回给系统 0xE、记录不生效、显示器电源不动（被移除的路径不提请求）。
  memset(&PwrIn, 0, sizeof(PwrIn));
  memset(&PwrOut, 0, sizeof(PwrOut));
  PwrIn.Update = Out[1].Update;
  PwrIn.Active = Out[1].Active;
  PwrIn.Accepted = 1u;
  PwrIn.Gate = 1u;
  PwrIn.PrevActive = 1u;
  Check(RkgDispCalcSetTimingLinkStatus(Out[1].Update, 0u, 1u) == 0xEu && RkgDispCalcSetTimingValid(Out[1].Update, 0u) == 0u &&
        RkgDispCalcSetTimingPower(&PwrIn, &PwrOut) == RKG_DISP_STPWR_NONE && PwrOut.Why == RKG_DISP_STPWR_WHY_REMOVED &&
        PwrOut.NextActive == 1u,
        "board stop-device request: status 0xE, record not valid, no display power request (%s)",
        RkgDispCalcSetTimingPowerWhyName(PwrOut.Why));

  // 同一条被移除的路径，目标当前在 HDR（色彩空间 12）：沿用 12；第一个口归固件或复制模式时也不判拓扑。
  In[1].CurColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  In[1].FirstPortModeset = 0u;
  In[1].Copy = 1u;
  Got = RkgDispCalcSetTimingPaths(&In[1], 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_OK && Out[0].ColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020 && Out[0].Kept == Both,
        "removed path, cs 4, current color space 12: keeps 12 without the topology check (result %u, cs %u)", Got,
        Out[0].ColorSpace);
  // 调用方没有生效的记录时传来的当前值不是 0 或 12：按 0。
  Bad = 0u;
  for (k = 0u; k < (uint32_t)(sizeof(kBadCs) / sizeof(kBadCs[0])); k++) {
    In[1].CurColorSpace = kBadCs[k];
    Got = RkgDispCalcSetTimingPaths(&In[1], 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
    if (Got != RKG_DISP_SET_TIMING_OK || Out[0].ColorSpace != RKG_DISP_SET_TIMING_CS_G22_P709) {
      Bad++;
    }
  }
  Check(Bad == 0u, "removed path, cs 4, current color space not 0 or 12 (8 values): keeps 0 (violations %u)", Bad);

  // ---- 选了线路格式的未移除路径：RESERVED 仍是不支持（更新类型 0、1、2 × 活动位 0、1）----
  for (u = 0u; u < 3u; u++) {
    for (a = 0u; a < 2u; a++) {
      memset(In, 0, sizeof(In));
      memset(&Rej, 0, sizeof(Rej));
      In[0].Target = 0u;
      In[0].Update = u;
      In[0].Active = a;
      In[0].WireFormat = 0x02u << 2;
      In[0].ColorSpace = 4u;
      In[0].FirstPortModeset = 1u;
      Got = RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
      Check(Got == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED && Rej.Path == 0u &&
            Rej.Field == RKG_DISP_SET_TIMING_FIELD_COLOR && Rej.Value == 4u,
            "live path (update %u active %u rgb 8-bit) with cs 4: still unsupported (result %u %s, value 0x%x)", u, a, Got,
            RkgDispCalcSetTimingName(Got), Rej.Value);
    }
  }

  // ---- 没有选线路格式的未移除路径：RESERVED 沿用当前；30 仍不支持，未定义的 1 仍是参数错 ----
  CurEnc[1] = RKG_DISP_WIRE_YUV444;
  CurBits[1] = 10u;
  for (u = 0u; u < 3u; u++) {
    for (a = 0u; a < 2u; a++) {
      memset(In, 0, sizeof(In));
      memset(Out, 0xA5, sizeof(Out));
      In[0].Target = 1u;
      In[0].Update = u;
      In[0].Active = a;
      In[0].WireFormat = 0u;
      In[0].ColorSpace = 4u;
      In[0].CurColorSpace = (a != 0u) ? RKG_DISP_SET_TIMING_CS_G2084_P2020 : RKG_DISP_SET_TIMING_CS_G22_P709;
      Got = RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
      Check(Got == RKG_DISP_SET_TIMING_OK && Out[0].Encoding == RKG_DISP_WIRE_YUV444 && Out[0].Bits == 10u &&
            Out[0].ColorSpace == In[0].CurColorSpace && Out[0].Kept == Both,
            "no wire format, cs 4, update %u active %u: keeps yuv444 10-bit and color space %u (result %u, cs %u, kept "
            "0x%x)", u, a, In[0].CurColorSpace, Got, Out[0].ColorSpace, Out[0].Kept);
    }
  }
  memset(In, 0, sizeof(In));
  In[0].Target = 1u;
  In[0].Active = 1u;
  In[0].ColorSpace = 30u;
  Got = RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED && Rej.Value == 30u,
        "no wire format, cs 30, live path: still unsupported (result %u)", Got);
  In[0].ColorSpace = 1u;
  Got = RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_COLOR && Rej.Value == 1u,
        "no wire format, cs 1 (undefined), live path: still a parameter error (result %u)", Got);
  // 没有选线路格式、色彩空间合格：只有线路格式沿用
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In[0].CurColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  Got = RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_OK && Out[0].ColorSpace == RKG_DISP_SET_TIMING_CS_G22_P709 &&
        Out[0].Kept == RKG_DISP_SET_TIMING_KEPT_WIRE,
        "no wire format, cs 0 while the current one is 12: the sent color space is used, only the wire format is kept "
        "(cs %u, kept 0x%x)", Out[0].ColorSpace, Out[0].Kept);

  // ---- 被移除的路径上其它没有意义的值：不合格的线路格式、不接受的色彩空间都沿用，不回错 ----
  Bad = 0u;
  for (k = 0u; k < (uint32_t)(sizeof(kBadWire) / sizeof(kBadWire[0])); k++) {
    for (a = 0u; a < 2u; a++) {
      memset(In, 0, sizeof(In));
      memset(Out, 0xA5, sizeof(Out));
      In[0].Target = 1u;
      In[0].Update = 3u;
      In[0].Active = a;
      In[0].WireFormat = kBadWire[k];
      In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
      Got = RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
      if (Got != RKG_DISP_SET_TIMING_OK || Out[0].Encoding != RKG_DISP_WIRE_YUV444 || Out[0].Bits != 10u ||
          Out[0].Kept != RKG_DISP_SET_TIMING_KEPT_WIRE || Rej.Path != RKG_DISP_SET_TIMING_NO_PATH) {
        Bad++;
      }
      // 同一个值在未移除的路径上仍是参数错
      In[0].Update = 0u;
      if (RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) != RKG_DISP_SET_TIMING_WIRE) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u, "removed path with a wire format that is not one accepted bit (5 values x active 0/1): accepted, the "
        "current yuv444 10-bit is kept; the same values on a live path are still rejected (violations %u)", Bad);
  Bad = 0u;
  for (k = 0u; k < (uint32_t)(sizeof(kBadCs) / sizeof(kBadCs[0])); k++) {
    memset(In, 0, sizeof(In));
    memset(Out, 0xA5, sizeof(Out));
    In[0].Target = 1u;
    In[0].Update = 3u;
    In[0].WireFormat = 0x04u << 2;                 // RGB 10 位：合格的线路格式照常解码
    In[0].ColorSpace = kBadCs[k];
    In[0].CurColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
    Got = RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
    if (Got != RKG_DISP_SET_TIMING_OK || Out[0].Encoding != RKG_DISP_WIRE_RGB || Out[0].Bits != 10u ||
        Out[0].ColorSpace != RKG_DISP_SET_TIMING_CS_G2084_P2020 || Out[0].Kept != RKG_DISP_SET_TIMING_KEPT_COLOR) {
      Bad++;
    }
  }
  Check(Bad == 0u, "removed path with a color space the driver does not accept (4, 30-33, 1, 11, 0xFFFFFFFF): accepted, "
        "the current color space 12 is kept and the valid rgb 10-bit is decoded as sent (violations %u)", Bad);
  // 被移除的路径上合格的 G2084_P2020：照常解码，复制模式与第一个口归固件都不判不支持
  memset(In, 0, sizeof(In));
  In[0].Target = 0u;
  In[0].Update = 3u;
  In[0].WireFormat = 0x04u << 2;
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  In[0].Copy = 1u;
  In[0].FirstPortModeset = 0u;
  Got = RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_OK && Out[0].ColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020 && Out[0].Kept == 0u &&
        Out[0].Bits == 10u,
        "removed path, target 0, cs 12, clone and FirstPortModeset 0: decoded as sent, no topology rejection (result %u "
        "%s)", Got, RkgDispCalcSetTimingName(Got));
  In[0].Update = 2u;
  Got = RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED && Rej.Value == RKG_DISP_SET_TIMING_CS_G2084_P2020,
        "the same path when it is modified instead of removed: still unsupported by the topology (result %u)", Got);

  // ---- 被移除的路径上有意义的字段照常校验：目标号、同一目标两条、活动位 ----
  memset(In, 0, sizeof(In));
  In[0].Target = 2u;
  In[0].Update = 3u;
  In[0].ColorSpace = 4u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_TARGET &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_TARGET && Rej.Value == 2u,
        "removed path with target 2: the target is still checked");
  In[0].Target = 0u;
  In[0].Active = 2u;
  Check(RkgDispCalcSetTimingPaths(In, 1u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_ACTIVE,
        "removed path with active 2: the active bit is still checked");
  In[0].Active = 0u;
  In[1] = In[0];
  Check(RkgDispCalcSetTimingPaths(In, 2u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_DUP_TARGET &&
        Rej.Path == 1u, "two removed paths for target 0: the duplicate target is still rejected");
}

// 新入口的输出字段。纯函数只做"路径解码后的回填规则"，DDI 的接线（开关、提交）由正式构建核对。
void
TestSetTimingOutput (void)
{
  RKG_DISP_SET_TIMING_IN     In;
  RKG_DISP_SET_TIMING_OUT    Out;
  RKG_DISP_SET_TIMING_REJECT Rej;
  static const uint32_t Wires[4] = { 0x02u << 2, 0x02u << 8, 0x02u << 14, 0x02u << 20 };
  static const uint32_t Encodings[4] = { RKG_DISP_WIRE_RGB, RKG_DISP_WIRE_YUV444, RKG_DISP_WIRE_YUV422,
                                         RKG_DISP_WIRE_YUV420 };
  static const uint32_t Spaces[2] = { RKG_DISP_SET_TIMING_CS_G22_P709, RKG_DISP_SET_TIMING_CS_G2084_P2020 };
  uint32_t               i;
  uint32_t               u;
  uint32_t               a;
  uint32_t               c;

  Section("DSP-TOP-STIM set timings output");

  // 每种更新类型 × 活动位 × 四种编码（8 位）× 两种色彩空间：输入原样解码，输出字段齐全。
  for (u = 0u; u < 4u; u++) {
    for (a = 0u; a < 2u; a++) {
      for (i = 0u; i < 4u; i++) {
        for (c = 0u; c < 2u; c++) {
          memset(&In, 0, sizeof(In));
          memset(&Out, 0, sizeof(Out));
          In.Target = 1u;
          In.Update = u;
          In.Active = a;
          In.WireFormat = Wires[i];
          In.ColorSpace = Spaces[c];
          Check(RkgDispCalcSetTimingPaths(&In, 1u, &Out, 1u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_OK && Out.Target == 1u &&
                Out.Update == u && Out.Active == a && Out.Encoding == Encodings[i] && Out.Bits == 8u &&
                Out.ColorSpace == Spaces[c],
                "update %u active %u wire %u cs %u: decoded", u, a, i, c);
        }
      }
    }
  }

  // 路径被移除时只能报 0xE（T1）；其余情况不支持或提交失败报 0xD，正常成功报 0xE。
  Check(RkgDispCalcSetTimingLinkStatus(3u, 1u, 0u) == 0xEu,
        "removed path: 0xE even when unsupported and the commit failed");
  Check(RkgDispCalcSetTimingLinkStatus(3u, 0u, 0u) == 0xEu, "removed path: 0xE");
  Check(RkgDispCalcSetTimingLinkStatus(0u, 0u, 1u) == 0xEu, "unchanged path, commit ok: 0xE");
  Check(RkgDispCalcSetTimingLinkStatus(1u, 1u, 1u) == 0xDu, "added path, unsupported color: 0xD");
  Check(RkgDispCalcSetTimingLinkStatus(2u, 0u, 0u) == 0xDu, "modified path, commit failed: 0xD");

  // 目标记录是否生效：更新类型 3（移除）即使色彩空间受支持也不生效；色彩空间不支持不生效；其余生效。
  Check(RkgDispCalcSetTimingValid(3u, 0u) == 0u, "removed path: record not valid");
  Check(RkgDispCalcSetTimingValid(3u, 1u) == 0u, "removed path with unsupported color: record not valid");
  Check(RkgDispCalcSetTimingValid(0u, 0u) == 1u, "unchanged path: record valid");
  Check(RkgDispCalcSetTimingValid(1u, 0u) == 1u, "added path: record valid");
  Check(RkgDispCalcSetTimingValid(2u, 1u) == 0u, "modified path with unsupported color: record not valid");

  // 开关 0 时 DDI 表不挂新接口；非 0 才挂（DDI 表的分支直接取这个结论）。
  Check(RkgDispCalcSetTimingHook(0u) == 0u, "switch SetTimings 0: DxgkDdiSetTimingsFromVidPn stays NULL");
  Check(RkgDispCalcSetTimingHook(1u) == 1u, "switch SetTimings 1: DxgkDdiSetTimingsFromVidPn is hooked");
  Check(RkgDispCalcSetTimingHook(7u) == 1u, "switch SetTimings 7: treated as on");

  // 编码名表（日志用）。
  Check(strcmp(RkgDispCalcSetTimingWireName(RKG_DISP_WIRE_RGB), "rgb") == 0 &&
        strcmp(RkgDispCalcSetTimingWireName(RKG_DISP_WIRE_YUV422), "yuv422") == 0 &&
        strcmp(RkgDispCalcSetTimingWireName(RKG_DISP_WIRE_YUV444), "yuv444") == 0 &&
        strcmp(RkgDispCalcSetTimingWireName(RKG_DISP_WIRE_YUV420), "yuv420") == 0 &&
        strcmp(RkgDispCalcSetTimingWireName(9u), "unknown") == 0, "wire names: 4 codes and unknown");
}

// 目标 2（DP）的时序设置：目标号的范围取已向系统报告的目标位图（开关 DpPort = 1 缺省时 0x7，DpPort = 0 时 0x3）。
// 真实输入是开发板在缺省配置下收到的三次请求（日志原文：[0] target 1 update 0 active 1 rgb 8-bit cs 0 + [1] target 2
// update 1 active 1；[0] target 2 update 1 active 1 + [1] target 1 update 1 active 1；[0] target 2 update 1 active 1），
// 当时在目标号一项被拒，目标 2 路径的线路格式与色彩空间没有解码出来，这里取 DP 模式集缺省报的 RGB 8 位与
// G22_P709（cs 0）。线路格式的五个字段 × 六个位深位与 D3DDDI_OUTPUT_WIRE_COLOR_SPACE_TYPE 的每个取值
// [SDK: d3dkmdt.h、d3dukmdt.h] 都在目标 2 上各输入一遍。目标 2 的线路格式另由入口按 DP 模式集核对，不在这里。
void
TestSetTimingTarget2 (void)
{
  RKG_DISP_SET_TIMING_IN     In[3];
  RKG_DISP_SET_TIMING_OUT    Out[3];
  RKG_DISP_SET_TIMING_REJECT Rej;
  uint32_t                   CurEnc[RKG_DISP_TGT_COUNT];
  uint32_t                   CurBits[RKG_DISP_TGT_COUNT];
  uint32_t                   Got;
  uint32_t                   Bad;
  uint32_t                   g;
  uint32_t                   d;
  uint32_t                   k;
  // 开发板三次请求：每条路径的目标、更新类型、活动位（线路格式与色彩空间见函数头）
  static const struct {
    uint32_t    N;
    uint32_t    Target[2];
    uint32_t    Update[2];
    uint32_t    Dp;                        // 目标 2 所在的路径序号
    const char *Name;
  } kBoard[3] = {
    { 2u, { 1u, 2u }, { 0u, 1u }, 1u, "[0] target 1 update 0 + [1] target 2 update 1" },
    { 2u, { 2u, 1u }, { 1u, 1u }, 0u, "[0] target 2 update 1 + [1] target 1 update 1" },
    { 1u, { 2u, 0u }, { 1u, 0u }, 0u, "[0] target 2 update 1" },
  };
  // 五个字段的位移（Rgb、YCbCr444、YCbCr422、YCbCr420、Intensity）与六个位深位（6、8、10、12、14、16 位）
  static const uint32_t kShift[5] = { 2u, 8u, 14u, 20u, 26u };
  static const uint32_t kDepth[6] = { 0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u };
  static const uint32_t kBits[6] = { 6u, 8u, 10u, 12u, 14u, 16u };
  static const uint32_t kEnc[4] = { RKG_DISP_WIRE_RGB, RKG_DISP_WIRE_YUV444, RKG_DISP_WIRE_YUV422, RKG_DISP_WIRE_YUV420 };

  Section("DSP-TOP-STIM set timing paths: target 2 (dp)");

  // ---- 开发板三次请求：DpPort = 1 收下，DpPort = 0 在目标 2 那条路径按 field target value 0x2 拒绝 ----
  for (k = 0u; k < 3u; k++) {
    memset(In, 0, sizeof(In));
    memset(Out, 0, sizeof(Out));
    for (g = 0u; g < kBoard[k].N; g++) {
      In[g].Target = kBoard[k].Target[g];
      In[g].Update = kBoard[k].Update[g];
      In[g].Active = 1u;
      In[g].WireFormat = 0x02u << 2;       // RGB 8 位
      In[g].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
      In[g].FirstPortModeset = 1u;
    }
    Got = RkgDispCalcSetTimingPaths(In, kBoard[k].N, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, NULL, NULL, &Rej);
    Check(Got == RKG_DISP_SET_TIMING_OK && Rej.Path == RKG_DISP_SET_TIMING_NO_PATH &&
          Out[kBoard[k].Dp].Target == 2u && Out[kBoard[k].Dp].Update == 1u && Out[kBoard[k].Dp].Active == 1u &&
          Out[kBoard[k].Dp].Encoding == RKG_DISP_WIRE_RGB && Out[kBoard[k].Dp].Bits == 8u &&
          Out[kBoard[k].Dp].ColorSpace == RKG_DISP_SET_TIMING_CS_G22_P709 && Out[kBoard[k].Dp].Kept == 0u,
          "board %s, reported mask 0x7: accepted, target 2 rgb 8-bit cs 0 (got %s)", kBoard[k].Name,
          RkgDispCalcSetTimingName(Got));
    Got = RkgDispCalcSetTimingPaths(In, kBoard[k].N, Out, RKG_DISP_TGT_COUNT, HOST_TGT_HDMI, NULL, NULL, &Rej);
    Check(Got == RKG_DISP_SET_TIMING_TARGET && Rej.Path == kBoard[k].Dp &&
          Rej.Field == RKG_DISP_SET_TIMING_FIELD_TARGET && Rej.Value == 0x2u,
          "board %s, reported mask 0x3 (DpPort 0): rejected at path %u, field target value 0x2 (got %s)",
          kBoard[k].Name, kBoard[k].Dp, RkgDispCalcSetTimingName(Got));
  }

  // ---- 目标号与路径数：目标 3 与 0xffffffff 在两种位图下都拒；三条路径 0/1/2 在 0x7 下收下、在 0x3 下按路径数拒；
  //      目标 2 两条按同一目标拒；目标 1 没有报告（位图 0x5）时按目标号拒 ----
  memset(In, 0, sizeof(In));
  for (g = 0u; g < 3u; g++) {
    In[g].Target = g;
    In[g].Update = 1u;
    In[g].Active = 1u;
    In[g].WireFormat = 0x02u << 2;
    In[g].FirstPortModeset = 1u;
  }
  Got = RkgDispCalcSetTimingPaths(In, 3u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, NULL, NULL, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_OK && Out[0].Target == 0u && Out[1].Target == 1u && Out[2].Target == 2u,
        "3 paths (targets 0, 1, 2), reported mask 0x7: accepted (got %s)", RkgDispCalcSetTimingName(Got));
  Got = RkgDispCalcSetTimingPaths(In, 3u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_HDMI, NULL, NULL, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_PATH_COUNT && Rej.Field == RKG_DISP_SET_TIMING_FIELD_COUNT && Rej.Value == 3u,
        "3 paths, reported mask 0x3: rejected (path count 3), the same as with no third target (got %s)",
        RkgDispCalcSetTimingName(Got));
  Got = RkgDispCalcSetTimingPaths(NULL, 4u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, NULL, NULL, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_PATH_COUNT && Rej.Value == 4u,
        "4 paths, reported mask 0x7: rejected (path count 4) (got %s)", RkgDispCalcSetTimingName(Got));
  In[0].Target = 3u;
  Got = RkgDispCalcSetTimingPaths(In, 1u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, NULL, NULL, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_TARGET && Rej.Path == 0u && Rej.Field == RKG_DISP_SET_TIMING_FIELD_TARGET &&
        Rej.Value == 3u, "target 3, reported mask 0x7: rejected (field target value 0x3) (got %s)",
        RkgDispCalcSetTimingName(Got));
  In[0].Target = 0xFFFFFFFFu;
  Got = RkgDispCalcSetTimingPaths(In, 1u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, NULL, NULL, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_TARGET && Rej.Value == 0xFFFFFFFFu,
        "target 0xffffffff, reported mask 0x7: rejected (field target) (got %s)", RkgDispCalcSetTimingName(Got));
  In[0].Target = 2u;
  In[1].Target = 2u;
  Got = RkgDispCalcSetTimingPaths(In, 2u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, NULL, NULL, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_DUP_TARGET && Rej.Path == 1u && Rej.Value == 2u,
        "target 2 twice: rejected at path 1 (dup target) (got %s)", RkgDispCalcSetTimingName(Got));
  In[0].Target = 1u;
  In[1].Target = 2u;
  Got = RkgDispCalcSetTimingPaths(In, 2u, Out, RKG_DISP_TGT_COUNT, 0x5u, NULL, NULL, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_TARGET && Rej.Path == 0u && Rej.Value == 1u,
        "reported mask 0x5 (Hdmi1Port 0, DpPort 1): target 1 rejected (field target value 0x1) (got %s)",
        RkgDispCalcSetTimingName(Got));
  In[0].Target = 2u;
  Got = RkgDispCalcSetTimingPaths(In, 1u, Out, RKG_DISP_TGT_COUNT, 0x5u, NULL, NULL, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_OK && Out[0].Target == 2u,
        "reported mask 0x5: target 2 accepted (got %s)", RkgDispCalcSetTimingName(Got));

  // ---- 线路格式：五个字段 × 六个位深位，单路径目标 2、更新类型 1、cs 0。收下的是 RGB、4:4:4、4:2:0 的 8 与 10 位和
  //      4:2:2 的 8、10、12 位（与两个 HDMI 目标同一条规则；4:2:2 12 位之后由 DP 模式集的核对拒），其余按 wire 拒；
  //      DpPort = 0 时目标号先判，30 格都按 target 拒 ----
  Bad = 0u;
  for (g = 0u; g < 5u; g++) {
    for (d = 0u; d < 6u; d++) {
      uint32_t Ok = (g < 4u && (kBits[d] == 8u || kBits[d] == 10u || (g == 2u && kBits[d] == 12u))) ? 1u : 0u;

      memset(In, 0, sizeof(In));
      memset(Out, 0, sizeof(Out));
      In[0].Target = 2u;
      In[0].Update = 1u;
      In[0].Active = 1u;
      In[0].WireFormat = kDepth[d] << kShift[g];
      In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
      Got = RkgDispCalcSetTimingPaths(In, 1u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, NULL, NULL, &Rej);
      if (Ok != 0u) {
        Bad += (Got != RKG_DISP_SET_TIMING_OK || Out[0].Encoding != kEnc[g] || Out[0].Bits != kBits[d]) ? 1u : 0u;
      } else {
        Bad += (Got != RKG_DISP_SET_TIMING_WIRE || Rej.Field != RKG_DISP_SET_TIMING_FIELD_WIRE ||
                Rej.Value != In[0].WireFormat) ? 1u : 0u;
      }
      Got = RkgDispCalcSetTimingPaths(In, 1u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_HDMI, NULL, NULL, &Rej);
      Bad += (Got != RKG_DISP_SET_TIMING_TARGET || Rej.Value != 2u) ? 1u : 0u;
    }
  }
  Check(Bad == 0u, "target 2, 5 wire fields x 6 depth bits: rgb/444/420 8 and 10, 422 8/10/12 accepted with the "
        "decoded encoding and depth, the rest rejected at field wire; mask 0x3 rejects all 30 at field target "
        "(%u mismatch)", Bad);

  // ---- 线路格式没有选（合计 0 位、只置 Preference）：目标 2 沿用自己的当前编码（CurEncoding[2]），不取 HDMI 目标的；
  //      被移除的路径上不合格的线路格式也沿用 ----
  CurEnc[0] = RKG_DISP_WIRE_RGB;
  CurBits[0] = 8u;
  CurEnc[1] = RKG_DISP_WIRE_YUV422;
  CurBits[1] = 12u;
  CurEnc[2] = RKG_DISP_WIRE_YUV444;
  CurBits[2] = 10u;
  Bad = 0u;
  for (k = 0u; k < 3u; k++) {
    static const uint32_t kNoWire[3] = { 0u, 0x1u, 0x3u };

    memset(In, 0, sizeof(In));
    memset(Out, 0, sizeof(Out));
    In[0].Target = 2u;
    In[0].Update = 0u;
    In[0].Active = 1u;
    In[0].WireFormat = kNoWire[k];
    In[0].ColorSpace = 4u;                 // RESERVED：没有选线路格式的路径上是"没有填"
    Got = RkgDispCalcSetTimingPaths(In, 1u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, CurEnc, CurBits, &Rej);
    Bad += (Got != RKG_DISP_SET_TIMING_OK || Out[0].Encoding != RKG_DISP_WIRE_YUV444 || Out[0].Bits != 10u ||
            Out[0].Kept != (RKG_DISP_SET_TIMING_KEPT_WIRE | RKG_DISP_SET_TIMING_KEPT_COLOR) ||
            Out[0].ColorSpace != RKG_DISP_SET_TIMING_CS_G22_P709) ? 1u : 0u;
  }
  Check(Bad == 0u, "target 2 with no wire selected (0, 0x1, 0x3) and cs 4: keeps its own yuv444 10-bit and cs 0, "
        "not the hdmi targets' (%u mismatch)", Bad);
  memset(In, 0, sizeof(In));
  memset(Out, 0, sizeof(Out));
  In[0].Target = 1u;                       // 开发板第一组请求的目标次序：target 1 update 0 + target 2 update 1
  In[0].Update = 0u;
  In[0].Active = 1u;
  In[1].Target = 2u;
  In[1].Update = 1u;
  In[1].Active = 1u;
  In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In[1].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  Got = RkgDispCalcSetTimingPaths(In, 2u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, CurEnc, CurBits, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_OK && Out[0].Encoding == RKG_DISP_WIRE_YUV422 && Out[0].Bits == 12u &&
        Out[1].Encoding == RKG_DISP_WIRE_YUV444 && Out[1].Bits == 10u &&
        (Out[0].Kept & RKG_DISP_SET_TIMING_KEPT_WIRE) != 0u &&
        (Out[1].Kept & RKG_DISP_SET_TIMING_KEPT_WIRE) != 0u,
        "board batch order [target 1, target 2] with no wire selected: each target keeps its own record "
        "(target 1 yuv422 12-bit, target 2 yuv444 10-bit) (got %s)", RkgDispCalcSetTimingName(Got));
  memset(In, 0, sizeof(In));
  In[0].Target = 2u;
  In[0].Update = 3u;
  In[0].Active = 0u;
  In[0].WireFormat = 0x02u << 26;          // Intensity 8 位：选了线路格式的路径上是参数错
  In[0].ColorSpace = 30u;
  In[0].CurColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  Got = RkgDispCalcSetTimingPaths(In, 1u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, CurEnc, CurBits, &Rej);
  Check(Got == RKG_DISP_SET_TIMING_OK && Out[0].Encoding == RKG_DISP_WIRE_YUV444 && Out[0].Bits == 10u &&
        Out[0].ColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020 &&
        Out[0].Kept == (RKG_DISP_SET_TIMING_KEPT_WIRE | RKG_DISP_SET_TIMING_KEPT_COLOR),
        "removed target 2 path with intensity wire and cs 30: kept (target 2 record, cs 12) (got %s)",
        RkgDispCalcSetTimingName(Got));

  // ---- 输出色彩空间：D3DDDI_OUTPUT_WIRE_COLOR_SPACE_TYPE 的七个取值与三个未定义值，单路径目标 2、RGB 8 位。
  //      0 与 12 收下（目标 2 不受 FirstPortModeset 影响）；4 与 30～33 是 color-unsupported；1、11、0xffffffff 是
  //      color；12 在复制时是 color-unsupported ----
  {
    static const struct {
      uint32_t Cs;
      uint32_t Want;
    } kCs[] = {
      { 0u,  RKG_DISP_SET_TIMING_OK },
      { 4u,  RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED },
      { 12u, RKG_DISP_SET_TIMING_OK },
      { 30u, RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED },
      { 31u, RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED },
      { 32u, RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED },
      { 33u, RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED },
      { 1u,  RKG_DISP_SET_TIMING_COLOR },
      { 11u, RKG_DISP_SET_TIMING_COLOR },
      { 0xFFFFFFFFu, RKG_DISP_SET_TIMING_COLOR },
    };

    Bad = 0u;
    for (k = 0u; k < (uint32_t)(sizeof(kCs) / sizeof(kCs[0])); k++) {
      for (d = 0u; d < 2u; d++) {              // d = FirstPortModeset 的两个取值
        memset(In, 0, sizeof(In));
        memset(Out, 0, sizeof(Out));
        In[0].Target = 2u;
        In[0].Update = 1u;
        In[0].Active = 1u;
        In[0].WireFormat = 0x02u << 2;
        In[0].ColorSpace = kCs[k].Cs;
        In[0].FirstPortModeset = d;
        Got = RkgDispCalcSetTimingPaths(In, 1u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, NULL, NULL, &Rej);
        if (Got != kCs[k].Want) {
          Bad++;
        } else if (Got == RKG_DISP_SET_TIMING_OK) {
          Bad += (Out[0].ColorSpace != kCs[k].Cs) ? 1u : 0u;
        } else {
          Bad += (Rej.Path != 0u || Rej.Field != RKG_DISP_SET_TIMING_FIELD_COLOR || Rej.Value != kCs[k].Cs) ? 1u : 0u;
        }
      }
    }
    Check(Bad == 0u, "target 2, every output wire color space (0, 4, 12, 30..33) and 1, 11, 0xffffffff, either "
          "FirstPortModeset: 0 and 12 accepted, 4 and 30..33 unsupported, the rest rejected at field color "
          "(%u mismatch)", Bad);
    memset(In, 0, sizeof(In));
    In[0].Target = 2u;
    In[0].Update = 1u;
    In[0].Active = 1u;
    In[0].WireFormat = 0x04u << 2;
    In[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
    In[0].Copy = 1u;
    Got = RkgDispCalcSetTimingPaths(In, 1u, Out, RKG_DISP_TGT_COUNT, HOST_TGT_ALL, NULL, NULL, &Rej);
    Check(Got == RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED && Rej.Value == 12u,
          "target 2 cs 12 in clone: unsupported (an hdr target needs its own source) (got %s)",
          RkgDispCalcSetTimingName(Got));
  }

  // ---- 记录：目标 2 的一批写 Rec[2]，两个 HDMI 目标的记录逐字不变；容量只有 2 项时整批不写 ----
  {
    RKG_DISP_SET_TIMING_REC_IN RI[3];
    RKG_DISP_SET_TIMING_REC    RR[RKG_DISP_TGT_COUNT];
    RKG_DISP_SET_TIMING_REC    Before[RKG_DISP_TGT_COUNT];
    uint32_t                   Mask;

    memset(RI, 0, sizeof(RI));
    for (k = 0u; k < RKG_DISP_TGT_COUNT; k++) {
      RR[k].Valid = 1u;
      RR[k].Update = 1u;
      RR[k].Active = 1u;
      RR[k].Encoding = (k == 1u) ? RKG_DISP_WIRE_YUV422 : RKG_DISP_WIRE_RGB;
      RR[k].Bits = (k == 1u) ? 12u : 8u;
      RR[k].ColorSpace = (k == 1u) ? RKG_DISP_SET_TIMING_CS_G2084_P2020 : RKG_DISP_SET_TIMING_CS_G22_P709;
    }
    memcpy(Before, RR, sizeof(RR));
    RI[0].Target = 2u;
    RI[0].Valid = 1u;
    RI[0].Update = 1u;
    RI[0].Active = 1u;
    RI[0].Encoding = RKG_DISP_WIRE_YUV444;
    RI[0].Bits = 10u;
    RI[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
    Mask = RkgDispCalcSetTimingRecord(RI, 1u, RR, RKG_DISP_TGT_COUNT);
    Check(Mask == 0x4u && RR[2].Valid == 1u && RR[2].Encoding == RKG_DISP_WIRE_YUV444 && RR[2].Bits == 10u &&
          RR[2].ColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020 &&
          memcmp(&RR[0], &Before[0], sizeof(RR[0])) == 0 && memcmp(&RR[1], &Before[1], sizeof(RR[1])) == 0,
          "record: a target 2 batch writes Rec[2] only (mask 0x4), the hdmi records are unchanged");
    memcpy(RR, Before, sizeof(RR));
    RI[1] = RI[0];
    RI[1].Target = 2u;
    RI[1].Encoding = RKG_DISP_WIRE_RGB;
    RI[1].Bits = 8u;
    RI[1].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
    RI[1].Update = 1u;
    RI[0] = RI[1];
    RI[0].Target = 1u;
    RI[0].Update = 0u;
    Mask = RkgDispCalcSetTimingRecord(RI, 2u, RR, RKG_DISP_TGT_COUNT);
    Check(Mask == 0x6u && RR[2].Encoding == RKG_DISP_WIRE_RGB && RR[1].Encoding == RKG_DISP_WIRE_RGB &&
          RR[1].Update == 0u && memcmp(&RR[0], &Before[0], sizeof(RR[0])) == 0,
          "record: board batch [0] target 1 update 0 + [1] target 2 update 1 writes Rec[1] and Rec[2] (mask 0x6), "
          "target 0 unchanged");
    memcpy(RR, Before, sizeof(RR));
    Mask = RkgDispCalcSetTimingRecord(RI, 2u, RR, 2u);
    Check(Mask == 0u && memcmp(RR, Before, sizeof(RR)) == 0,
          "record: a target 2 batch into a 2-entry table -> 0, nothing written");
    RI[0].Target = 2u;
    RI[1].Target = 2u;
    Mask = RkgDispCalcSetTimingRecord(RI, 2u, RR, RKG_DISP_TGT_COUNT);
    Check(Mask == 0u && memcmp(RR, Before, sizeof(RR)) == 0,
          "record: target 2 twice -> 0, nothing written");
  }
}

// =====================================================================================================================
// DSP-TOP-STIM default：开关 SetTimings 没写时挂 DxgkDdiSetTimingsFromVidPn，注册表写 0 才不挂
// =====================================================================================================================
// 缺省值只引用 dispout_regs.h 的 RKG_DISP_DEF_SET_TIMINGS（驱动的 RkgDispSetTimingsWantedAtLoad 读开关时传的同一个
// 常量），经 RkgDispCalcDisplaySwitch 归一后交三处判定：挂不挂新接口（RkgDispCalcSetTimingHook）、目标模式报不报
// YCbCr 4:2:0 的位（RkgDispCalcWireFormat）、HDR 源模式与它的提交核对（RkgDispCalcHdrSourceFormat、
// RkgDispCalcCommitSourceFormatOk）。注册表开关没有"未定"取值：没写、0、1、2 与 0xFFFFFFFF 各输入一遍。
// 真实输入：Pixio 的 EDID 原始字节（kEdidPixio）与它的 1080p60（VIC 16，148 500 kHz）；开发板实测新接口送来的
// 两条路径（目标 1 更新类型 1 活动 1 RGB 8 位色彩空间 0；停设备时 SelectedWireFormat 整值 0x0 的路径）。
// 入口在路径数超过目标数或路径数组为空时不抄路径，直接以空输入调 RkgDispCalcSetTimingPaths 取结果码：这两种
// 调用的结果码与拒绝字段在这里核对。
void
TestSetTimingsDefault (void)
{
  static const struct {
    uint32_t    FromRegistry;
    uint32_t    Value;
    uint32_t    Want;
    const char *Name;
  } Rows[] = {
    { 0u, 0u,          1u, "not set" },
    { 0u, 0xFFFFFFFFu, 1u, "not set (the value argument is ignored)" },
    { 1u, 0u,          0u, "registry 0" },
    { 1u, 1u,          1u, "registry 1" },
    { 1u, 2u,          1u, "registry 2 (any non-zero value counts as 1)" },
    { 1u, 0xFFFFFFFFu, 1u, "registry 0xFFFFFFFF (any non-zero value counts as 1)" },
  };
  RKG_DISP_EDID_LIMITS       Lim;
  RKG_DISP_EDID_INFO         Pk;
  RKG_DISP_EDID_MODE         Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_SET_TIMING_IN     In[2];
  RKG_DISP_SET_TIMING_OUT    Out[2];
  RKG_DISP_SET_TIMING_REJECT Rej;
  uint32_t                   CurEnc[2] = { RKG_DISP_WIRE_RGB, RKG_DISP_WIRE_RGB };
  uint32_t                   CurBits[2] = { 8u, 8u };
  uint32_t                   N = 0u;
  uint32_t                   On;
  uint32_t                   Off;
  uint32_t                   W;
  uint32_t                   i;

  Section("DSP-TOP-STIM default");

  for (i = 0u; i < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); i++) {
    uint32_t Switch = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_SET_TIMINGS, Rows[i].FromRegistry, Rows[i].Value);

    Check(Switch == Rows[i].Want && RkgDispCalcSetTimingHook(Switch) == Rows[i].Want,
          "SetTimings %s -> %u, DxgkDdiSetTimingsFromVidPn %s", Rows[i].Name, Rows[i].Want,
          (Rows[i].Want != 0u) ? "hooked" : "not hooked");
  }
  On = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_SET_TIMINGS, 0u, 0u);
  Off = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_SET_TIMINGS, 1u, 0u);

  // 目标模式的线路格式位：Pixio 1080p60（VIC 16 在 Y420CMDB 里）没写开关时另报 4:2:0 的 8/10/12 位，写 0 时不报；
  // 其余三组两种取值相同。
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = (uint8_t)On;
  memset(&Pk, 0, sizeof(Pk));
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK, "pixio edid parses with the default switch as the 4:2:0 limit (%u modes)", N);
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 16u, On);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x06u,
        "default: pixio 1080p60 vic 16 reports rgb 8, yuv444 8/10, yuv422 8/10/12 and yuv420 8/10 (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 16u, Off);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "registry 0: pixio 1080p60 vic 16 reports no yuv420 bit, the other three groups are the same (0x%08x)", W);

  // HDR 源模式（格式 31）与提交时的核对都要新接口：HdrCaps 为 1、目标报 HighColorSpace（能力位 0x4）时，没写开关
  // 可用，写 0 不可用；格式 21 不受开关影响。
  Check(RkgDispCalcHdrSourceFormat(1u, On, 0x4u) == 31u &&
        RkgDispCalcCommitSourceFormatOk(31u, 1u, On) == 1u,
        "default: with HdrCaps 1 the 10-bit hdr source mode (31) is reported and accepted at commit");
  Check(RkgDispCalcHdrSourceFormat(1u, Off, 0x4u) == 0u &&
        RkgDispCalcCommitSourceFormatOk(31u, 1u, Off) == 0u &&
        RkgDispCalcCommitSourceFormatOk(21u, 1u, Off) == 1u,
        "registry 0: no hdr source mode, 31 is refused at commit, 21 is still accepted");

  // 开发板实测新接口送来的两条路径：目标 1 更新类型 1 活动 1 RGB 8 位（SelectedWireFormat 0x8）色彩空间 0，
  // 与停设备时整值 0x0 的目标 0 路径（沿用当前编码，不判参数错）。
  memset(In, 0, sizeof(In));
  memset(Out, 0, sizeof(Out));
  In[0].Target = 1u;
  In[0].Update = 1u;
  In[0].Active = 1u;
  In[0].WireFormat = 0x00000008u;
  In[0].FirstPortModeset = RKG_DISP_DEF_FIRST_PORT_MODESET;
  In[1].Target = 0u;
  In[1].Update = 0u;
  In[1].Active = 1u;
  In[1].WireFormat = 0x00000000u;
  In[1].FirstPortModeset = RKG_DISP_DEF_FIRST_PORT_MODESET;
  Check(RkgDispCalcSetTimingPaths(In, 2u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
        Out[0].Target == 1u && Out[0].Encoding == RKG_DISP_WIRE_RGB && Out[0].Bits == 8u && Out[0].ColorSpace == 0u &&
        Out[1].Target == 0u && Out[1].Encoding == RKG_DISP_WIRE_RGB && Out[1].Bits == 8u,
        "board paths: target 1 rgb 8-bit cs 0 and a wire 0x0 path on target 0 are both accepted (rgb 8-bit kept)");
  // 驱动没有报的位深按线路格式参数错拒绝，写出路径、字段与取值：RGB 12 位（0x20）、4:4:4 12 位（0x800）、4:2:0 12 位
  // （0x800000）；4:2:2 12 位（0x20000）照收（4:2:2 的 8/10/12 位同一个字符率）。
  {
    static const uint32_t Bad12[3] = { 0x00000020u, 0x00000800u, 0x00800000u };
    uint32_t              k;

    for (k = 0u; k < 3u; k++) {
      In[0].WireFormat = Bad12[k];
      memset(&Rej, 0, sizeof(Rej));
      Check(RkgDispCalcSetTimingPaths(In, 2u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_WIRE &&
                Rej.Path == 0u && Rej.Field == RKG_DISP_SET_TIMING_FIELD_WIRE && Rej.Value == Bad12[k],
            "a 12-bit selection the driver does not report (wire 0x%08x): rejected as a wire format parameter", Bad12[k]);
    }
    In[0].WireFormat = 0x00020000u;
    Check(RkgDispCalcSetTimingPaths(In, 2u, Out, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
              Out[0].Encoding == RKG_DISP_WIRE_YUV422 && Out[0].Bits == 12u,
          "4:2:2 12 bit (wire 0x00020000) is accepted");
    In[0].WireFormat = 0x00000008u;
  }

  // 入口不抄路径的两种调用：路径数 3（超过两个目标）是 path-count、字段 count、值 3；路径数 2 而数组为空是
  // bad-arg、字段 input、值 2。路径数先于数组判，数组为空且路径数 3 时仍是 path-count。
  Check(RkgDispCalcSetTimingPaths(NULL, 3u, Out, 2u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_PATH_COUNT &&
        Rej.Path == RKG_DISP_SET_TIMING_NO_PATH && Rej.Field == RKG_DISP_SET_TIMING_FIELD_COUNT && Rej.Value == 3u &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_PATH_COUNT), "path-count") == 0,
        "entry call with 3 paths and no copied input: path-count, field count, value 3");
  Check(RkgDispCalcSetTimingPaths(NULL, 2u, Out, 2u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_BAD_ARG &&
        Rej.Path == RKG_DISP_SET_TIMING_NO_PATH && Rej.Field == RKG_DISP_SET_TIMING_FIELD_INPUT && Rej.Value == 2u &&
        strcmp(RkgDispCalcSetTimingName(RKG_DISP_SET_TIMING_BAD_ARG), "bad-arg") == 0,
        "entry call with 2 paths and a NULL path array: bad-arg, field input, value 2");
  Check(RkgDispCalcSetTimingPaths(NULL, 0xFFFFFFFFu, Out, 2u, HOST_TGT_HDMI, NULL, NULL, &Rej) == RKG_DISP_SET_TIMING_PATH_COUNT &&
        Rej.Field == RKG_DISP_SET_TIMING_FIELD_COUNT && Rej.Value == 0xFFFFFFFFu,
        "entry call with path count 0xFFFFFFFF: path-count, the count is reported as it came");
}

// 一条模式按系统的比较值（RkgDispCalcRefreshKey）与整数赫兹（RkgDispCalcRefreshInt）；时序不可用时两个都回 0。
static uint64_t
HostRowKey (const RKG_DISP_EDID_MODE *M, uint32_t *Int)
{
  RKG_DISP_SIGNAL_KEY K;

  if (RkgDispCalcSignalFromMode(M, &K) == 0u) {
    *Int = 0u;
    return 0u;
  }
  *Int = RkgDispCalcRefreshInt(K.VSyncNum, K.VSyncDen);
  return RkgDispCalcRefreshKey(K.VSyncNum, K.VSyncDen);
}

// 改前的缩放支持位（宽高比相同、尺寸不同时也报 AspectRatioCenteredMax），只用于对照改动前后的回答。
static uint32_t
HostOldScaleSupport (uint32_t WinClass, uint32_t Sw, uint32_t Sh, uint32_t Dw, uint32_t Dh)
{
  RKG_DISP_SCALE_PLAN P;
  uint32_t            Bits = RkgDispCalcScaleSupport(WinClass, Sw, Sh, Dw, Dh);

  if ((Sw != Dw || Sh != Dh) && WinClass != RKG_DISP_SCALE_WIN_NONE &&
      RkgDispCalcScalePlan(WinClass, RKG_DISP_SCALE_ARCENTEREDMAX, Sw, Sh, Dw, Dh, &P) == RKG_DISP_SCALE_OK) {
    Bits |= RKG_DISP_SCALE_SUP_ARCENTEREDMAX;
  }
  return Bits;
}

// 按查明的比较链模拟系统只改桌面分辨率时挑目标（dxgkrnl 26100 的 BmlGetNextBestTargetMode，见 vidpn 设计文档"系统挑
// 目标模式与缩放的规则"）：
//   1. 约束：路径带 CDS 的刷新率约束 Want（显示模式列表里那一项的有理数刷新率，按 RkgDispCalcRefreshKey 比），
//      BmlDoesTargetModeObeyConstraint 只留比较值与 Want 相同、这条路径做得到（缩放支持位非 0）的目标；
//   2. 比较：整数赫兹（留下的都相同）→ 显示器偏好分（与首选模式同尺寸的 0xB，其余 8：两者都来自 EDID 的时序，
//      首选那条另有驱动标首选的显示器模式）→ 与首选模式的面积差小的胜；完全平分时保留先遇到的。
// 回挑中的下标（RKG_DISP_MODE_NO_MATCH = 没有目标过得了约束），*Passed 回过了约束的条数。
static uint32_t
HostSystemPick (const RKG_DISP_EDID_MODE *Tbl, uint32_t N, uint32_t SrcW, uint32_t SrcH, uint64_t Want,
                const RKG_DISP_EDID_MODE *Pref, uint32_t WinClass, uint32_t *Passed)
{
  uint32_t Best = RKG_DISP_MODE_NO_MATCH;
  uint32_t BestScore = 0u;
  uint64_t BestDiff = 0u;
  uint64_t PrefArea = (uint64_t)Pref->HDisplay * Pref->VDisplay;
  uint32_t I;

  *Passed = 0u;
  for (I = 0u; I < N; I++) {
    uint32_t Int;
    uint64_t Area = (uint64_t)Tbl[I].HDisplay * Tbl[I].VDisplay;
    uint64_t Diff = (Area >= PrefArea) ? (Area - PrefArea) : (PrefArea - Area);
    uint32_t Score = (Tbl[I].HDisplay == Pref->HDisplay && Tbl[I].VDisplay == Pref->VDisplay) ? 0xBu : 8u;

    if (HostRowKey(&Tbl[I], &Int) != Want ||
        RkgDispCalcScaleSupport(WinClass, SrcW, SrcH, Tbl[I].HDisplay, Tbl[I].VDisplay) == 0u) {
      continue;
    }
    (*Passed)++;
    if (Best == RKG_DISP_MODE_NO_MATCH || Score > BestScore || (Score == BestScore && Diff < BestDiff)) {
      Best = I;
      BestScore = Score;
      BestDiff = Diff;
    }
  }
  return Best;
}

// 把报告给系统的表拷成驱动枚举用的两份（模式表与 EDID 时序），再按源尺寸去掉刷新率冲突的条目。
static uint32_t
HostDropFor (const RKG_DISP_EDID_MODE *Tbl, uint32_t N, uint32_t SrcW, uint32_t SrcH, RKG_DISP_EDID_MODE *Edid,
             uint32_t *Dropped)
{
  RKG_DISP_MODE_DESC Desc[RKG_DISP_EDID_MAX_MODES];
  uint32_t           I;

  for (I = 0u; I < N; I++) {
    Desc[I].Width = Tbl[I].HDisplay;
    Desc[I].Height = Tbl[I].VDisplay;
    Desc[I].Pitch = RkgDispCalcPrimaryPitch(Tbl[I].HDisplay);
    Desc[I].Format = RKG_DISP_FMT_A8R8G8B8;
    Edid[I] = Tbl[I];
  }
  N = RkgDispCalcTargetDropForSource(SrcW, SrcH, &Tbl[0], Desc, Edid, N, Dropped);
  for (I = 0u; I < N; I++) {
    if (Desc[I].Width != Edid[I].HDisplay || Desc[I].Height != Edid[I].VDisplay) {
      return 0xFFFFFFFFu;                          // 模式表与 EDID 时序没对齐
    }
  }
  return N;
}

// 按源尺寸去掉之后的表是否恰好是原表去掉 Gone 里那几个下标（其余按原次序、逐条同一条时序）。
static uint32_t
HostDropIs (const RKG_DISP_EDID_MODE *Tbl, uint32_t N, uint32_t SrcW, uint32_t SrcH, const uint32_t *Gone,
            uint32_t NGone)
{
  RKG_DISP_EDID_MODE Edid[RKG_DISP_EDID_MAX_MODES];
  uint32_t           Dropped = 0u;
  uint32_t           Left = HostDropFor(Tbl, N, SrcW, SrcH, Edid, &Dropped);
  uint32_t           K = 0u;
  uint32_t           I;
  uint32_t           G;

  if (Left != N - NGone || Dropped != NGone) {
    return 0u;
  }
  for (I = 0u; I < N; I++) {
    uint32_t Out = 0u;

    for (G = 0u; G < NGone; G++) {
      if (Gone[G] == I) {
        Out = 1u;
      }
    }
    if (Out != 0u) {
      continue;
    }
    if (K >= Left || RkgDispCalcModeSame(&Edid[K], &Tbl[I]) == 0u) {
      return 0u;
    }
    K++;
  }
  return 1u;
}

// D149 源模式已 pin 时去掉与同尺寸时序刷新率冲突的目标时序（RkgDispCalcTargetDropForSource）与宽高比相同时的缩放
// 支持位。输入是 D148 按驱动流水线建成、逐条与开发板日志相同的两张表（Linkr 目标 0、Pixio 目标 1，开发板实测）。
// 开发板实测（DxgDiagnostics 的 BML_PACKET，桌面改 1280×720）：路径的刷新率约束是 85500000/1424640（1360×768 那条
// 时序的值），10 条目标模式里只有 1 条过了约束，系统 pin 了 1360×768、缩放 4。
static void
TestTargetDropForSource (const RKG_DISP_EDID_MODE *Lk, uint32_t NLk, const RKG_DISP_EDID_MODE *Px, uint32_t NPx)
{
  const uint32_t     CL = RKG_DISP_SCALE_WIN_CLUSTER;   // 两个口的桌面窗口（缺省 DeskCluster 3）
  RKG_DISP_EDID_MODE Edid[RKG_DISP_EDID_MAX_MODES];
  uint32_t           Dropped = 0u;
  uint32_t           Passed = 0u;
  uint32_t           N;
  uint32_t           Got;
  uint32_t           Bad;
  uint32_t           Int;
  uint32_t           I;
  uint32_t           J;
  uint32_t           NewBits;
  uint32_t           OldBits;

  Section("DSP-TOP-VIDPN target refresh clash for source");

  // ---- 系统的整数赫兹与比较值（开发板报告给系统的有理数刷新率）--------------------------------------------------------
  Check(RkgDispCalcRefreshInt(85500000u, 1424640u) == 60u && RkgDispCalcRefreshKey(85500000u, 1424640u) == 6001516u,
        "1360x768 (board, the BML_PACKET constraint 85500000/1424640): integer 60, key 6001516 (60.01516 hz)");
  Check(RkgDispCalcRefreshInt(148500000u, 2475000u) == 60u && RkgDispCalcRefreshKey(148500000u, 2475000u) == 6000000u &&
            RkgDispCalcRefreshKey(74250000u, 1237500u) == 6000000u,
        "1920x1080@60 and 1280x720@60 (board): integer 60, the same key 6000000");
  Check(RkgDispCalcRefreshInt(27000000u, 450450u) == 59u && RkgDispCalcRefreshInt(25175000u, 420000u) == 59u &&
            RkgDispCalcRefreshKey(27000000u, 450450u) == 5994005u &&
            RkgDispCalcRefreshKey(25175000u, 420000u) == 5994047u,
        "720x480 and 640x480 at 59.94 (board): within 0.05%% of 60000/1001, integer 59 (rounded down), keys differ");
  Check(RkgDispCalcRefreshInt(32500000u, 1083264u) == 30u && RkgDispCalcRefreshKey(32500000u, 1083264u) == 3000192u &&
            RkgDispCalcRefreshKey(241700000u, 4028320u) == 6000019u,
        "1024x768@30.002 (linkr) and 2560x1440@60.0002 (pixio), board: keys 3000192 and 6000019");
  Check(RkgDispCalcRefreshInt(1u, 0u) == 0u && RkgDispCalcRefreshKey(1u, 0u) == 0u &&
            RkgDispCalcRefreshInt(119u, 2u) == 60u && RkgDispCalcRefreshInt(121u, 2u) == 61u,
        "denominator 0: 0; a half rounds up (59.5 -> 60, 60.5 -> 61)");

  // ---- 缩放支持位（第一个口的桌面窗口，开发板实测的几对）--------------------------------------------------------------
  Check(RkgDispCalcScaleSupport(CL, 1280u, 720u, 1280u, 720u) == RKG_DISP_SCALE_SUP_IDENTITY &&
            HostOldScaleSupport(CL, 1280u, 720u, 1280u, 720u) == RKG_DISP_SCALE_SUP_IDENTITY,
        "source 1280x720, target 1280x720 (board): 0x01, same as before");
  Check(RkgDispCalcScaleSupport(CL, 1280u, 720u, 1920u, 1080u) == 0x06u &&
            HostOldScaleSupport(CL, 1280u, 720u, 1920u, 1080u) == 0x0eu,
        "source 1280x720, target 1920x1080 (board, same aspect ratio): 0x06 (was 0x0e)");
  Check(RkgDispCalcScaleSupport(CL, 1280u, 720u, 1360u, 768u) == 0x0eu,
        "source 1280x720, target 1360x768 (board, different aspect ratio): 0x0e (centered, stretched, aspect max)");
  Check(RkgDispCalcScaleSupport(CL, 1920u, 1080u, 1920u, 1080u) == RKG_DISP_SCALE_SUP_IDENTITY &&
            RkgDispCalcScaleSupport(CL, 3840u, 2160u, 3840u, 2160u) == RKG_DISP_SCALE_SUP_IDENTITY,
        "native 1920x1080 on linkr and 3840x2160 on pixio (board): 0x01, same as before");
  // 原生分辨率的源 pin 住、目标模式集没 pin（源 pivot）：按模式集逐对求并，与改前逐对的旧口径相同
  {
    RKG_DISP_MODE_DESC T[RKG_DISP_EDID_MAX_MODES];

    OldBits = 0u;
    for (I = 0u; I < NLk; I++) {
      T[I].Width = Lk[I].HDisplay;
      T[I].Height = Lk[I].VDisplay;
      OldBits |= HostOldScaleSupport(CL, 1920u, 1080u, Lk[I].HDisplay, Lk[I].VDisplay);
    }
    NewBits = RkgDispCalcScaleSupportSets(CL, 1920u, 1080u, NULL, 0u, 0u, 0u, T, NLk);
    Check(NewBits == OldBits && NewBits == 0x0du,
          "linkr, native source 1920x1080 pinned, target set not pinned: 0x%02x, same as before (board line "
          "'src pivot, pinned 1920x1080 ... scaling support 0x0d')", NewBits);
    OldBits = 0u;
    for (I = 0u; I < NPx; I++) {
      T[I].Width = Px[I].HDisplay;
      T[I].Height = Px[I].VDisplay;
      OldBits |= HostOldScaleSupport(CL, 3840u, 2160u, Px[I].HDisplay, Px[I].VDisplay);
    }
    NewBits = RkgDispCalcScaleSupportSets(CL, 3840u, 2160u, NULL, 0u, 0u, 0u, T, NPx);
    Check(NewBits == OldBits && NewBits == 0x0du,
          "pixio, native source 3840x2160 pinned, target set not pinned: 0x%02x, same as before (the same-aspect "
          "rule applies to a pinned pair only)", NewBits);
    Check(RkgDispCalcScaleSupportSets(CL, 1280u, 720u, NULL, 0u, 1920u, 1080u, NULL, 0u) == 0x06u &&
              RkgDispCalcScaleSupportSets(CL, 1920u, 1080u, NULL, 0u, 3840u, 2160u, NULL, 0u) == 0x06u,
          "pinned pairs 1280x720 -> 1920x1080 (linkr) and 1920x1080 -> 3840x2160 (pixio): 0x06");
  }

  // ---- 去掉冲突的条目 ---------------------------------------------------------------------------------------------------
  N = HostDropFor(Lk, NLk, 1280u, 720u, Edid, &Dropped);
  Bad = 0u;
  for (I = 0u; I < N; I++) {
    uint32_t Keep = 0u;

    for (J = 0u; J < NLk; J++) {                   // 留下的按原次序，是原表里的同一条
      if (RkgDispCalcModeSame(&Edid[I], &Lk[J]) != 0u) {
        Keep = 1u;
      }
    }
    if (Keep == 0u || (Edid[I].HDisplay == 1360u && Edid[I].VDisplay == 768u) ||
        (Edid[I].HDisplay == 1024u && Edid[I].VDisplay == 768u)) {
      Bad++;
    }
    if (HostRowKey(&Edid[I], &Int) != 6000000u && Int == 60u) {
      Bad++;
    }
    if (HostRowKey(&Edid[I], &Int) != 3000000u && Int == 30u) {
      Bad++;
    }
  }
  Check(N == 8u && Dropped == 2u && Bad == 0u && Edid[0].HDisplay == 1920u && Edid[3].HDisplay == 1280u &&
            Edid[3].ClockKhz == 74250u && Edid[3].HTotal == 1650u,
        "linkr, source 1280x720 (board): %u left, 1360x768@60.015 and 1024x768@30.002 left out (%u); every 60 hz row "
        "is 6000000, every 30 hz row 3000000; order kept", N, Dropped);
  N = HostDropFor(Lk, NLk, 1920u, 1080u, Edid, &Dropped);
  Bad = 0u;
  for (I = 0u; I < N && I < NLk; I++) {
    if (RkgDispCalcModeSame(&Edid[I], &Lk[I]) == 0u) {
      Bad++;
    }
  }
  Check(N == NLk && Dropped == 0u && Bad == 0u,
        "linkr, native 1920x1080 (the preferred size): the 10 rows unchanged, same as before");
  N = HostDropFor(Px, NPx, 3840u, 2160u, Edid, &Dropped);
  Bad = 0u;
  for (I = 0u; I < N && I < NPx; I++) {
    if (RkgDispCalcModeSame(&Edid[I], &Px[I]) == 0u) {
      Bad++;
    }
  }
  Check(N == NPx && Dropped == 0u && Bad == 0u,
        "pixio, native 3840x2160 (the preferred size): the 10 rows unchanged, same as before");
  N = HostDropFor(Px, NPx, 1920u, 1080u, Edid, &Dropped);
  Bad = 0u;
  for (I = 0u; I < N; I++) {
    if (Edid[I].HDisplay == 2560u && Edid[I].VDisplay == 1440u && Edid[I].ClockKhz == 241700u) {
      Bad++;
    }
  }
  Check(N == NPx - 1u && Dropped == 1u && Bad == 0u && Edid[0].HDisplay == 3840u,
        "pixio, source 1920x1080 (board): 2560x1440@60.0002 left out (clashes with 1920x1080@60.000), %u left", N);
  N = HostDropFor(Px, NPx, 1024u, 768u, Edid, &Dropped);
  Check(N == NPx && Dropped == 0u, "pixio, source 1024x768: no source-size timing, nothing left out");
  N = HostDropFor(Lk, NLk, 640u, 480u, Edid, &Dropped);
  Check(N == NLk - 1u && Dropped == 1u,
        "linkr, source 640x480: 720x480@59.94006 left out (59 hz like 640x480@59.94048, key differs)");
  // 首选时序（表的第一条）不去掉。下标指 D148 的两张开发板表。
  {
    static const uint32_t kLk720[2] = { 3u, 6u };    // 1360x768@60.015、1024x768@30.002
    static const uint32_t kLk1360[1] = { 4u };       // 1280x720@60（1920x1080@60 是首选，留下）
    static const uint32_t kLk1024[3] = { 1u, 2u, 5u };   // 1920x1080@30、1600x1200@30、1280x720@30
    static const uint32_t kLk640[1] = { 8u };        // 720x480@59.94006
    static const uint32_t kPx1080[1] = { 3u };       // 2560x1440@60.0002
    static const uint32_t kPx1440[2] = { 5u, 7u };   // 1920x1080@60、1280x720@60（3840x2160@60 是首选，留下）

    Check(HostDropIs(Lk, NLk, 1280u, 720u, kLk720, 2u) == 1u,
          "linkr, source 1280x720: exactly rows 3 (1360x768@60.015) and 6 (1024x768@30.002) left out, the rest in "
          "order");
    Check(HostDropIs(Lk, NLk, 1360u, 768u, kLk1360, 1u) == 1u,
          "linkr, source 1360x768: only 1280x720@60 left out; 1920x1080@60 (the preferred timing, 60.00000 hz against "
          "1360x768@60.01516) kept");
    Check(HostDropIs(Lk, NLk, 1024u, 768u, kLk1024, 3u) == 1u,
          "linkr, source 1024x768: 1920x1080@30, 1600x1200@30 and 1280x720@30 left out (30 hz like 1024x768@30.002, "
          "key differs); the preferred 1920x1080@60 is a 60 hz row, kept");
    Check(HostDropIs(Lk, NLk, 640u, 480u, kLk640, 1u) == 1u, "linkr, source 640x480: exactly row 8 left out");
    Check(HostDropIs(Px, NPx, 1920u, 1080u, kPx1080, 1u) == 1u,
          "pixio, source 1920x1080: exactly row 3 (2560x1440@60.0002) left out; the preferred 3840x2160@60 has the "
          "source-size key 6000000 anyway");
    Check(HostDropIs(Px, NPx, 2560u, 1440u, kPx1440, 2u) == 1u,
          "pixio, source 2560x1440: 1920x1080@60 and 1280x720@60 left out; 3840x2160@60 (the preferred timing) kept");
  }
  {
    RKG_DISP_MODE_DESC D[2] = { { 1280u, 720u, 5120u, RKG_DISP_FMT_A8R8G8B8 }, { 1360u, 768u, 5632u, RKG_DISP_FMT_A8R8G8B8 } };
    RKG_DISP_EDID_MODE E[2];

    E[0] = Lk[4];
    E[1] = Lk[3];
    Check(RkgDispCalcTargetDropForSource(1280u, 720u, NULL, D, E, 2u, &Dropped) == 2u && Dropped == 0u &&
              RkgDispCalcTargetDropForSource(1280u, 720u, &Lk[0], D, NULL, 2u, &Dropped) == 2u && Dropped == 0u &&
              RkgDispCalcTargetDropForSource(1280u, 720u, &Lk[0], NULL, E, 2u, &Dropped) == 2u &&
              RkgDispCalcTargetDropForSource(0u, 720u, &Lk[0], D, E, 2u, &Dropped) == 2u &&
              RkgDispCalcTargetDropForSource(1280u, 720u, &Lk[0], D, E, 0u, NULL) == 0u,
          "no preferred row, no edid rows (takeover table), no mode table, source size 0 or count 0: nothing left out");
    Check(RkgDispCalcTargetDropForSource(1280u, 720u, &Lk[0], D, E, 2u, NULL) == 1u && D[0].Width == 1280u &&
              E[0].ClockKhz == 74250u,
          "two rows 1280x720@60 and 1360x768@60.015 (board): one left, the source size");
  }

  // ---- 按比较链模拟系统的挑法 ---------------------------------------------------------------------------------------------
  Got = HostSystemPick(Lk, NLk, 1280u, 720u, 6001516u, &Lk[0], CL, &Passed);
  Check(Got == 3u && Passed == 1u,
        "before, linkr, source 1280x720 with the board constraint 85500000/1424640: %u of 10 pass, the system takes "
        "row %u = 1360x768 (the board commit)", Passed, Got);
  N = HostDropFor(Lk, NLk, 1280u, 720u, Edid, &Dropped);
  Bad = 0u;
  for (I = 0u; I < N; I++) {                       // 显示模式列表那一项可能取自任何一条 60 Hz 的目标
    if (HostRowKey(&Edid[I], &Int) == 0u || Int != 60u) {
      continue;
    }
    Got = HostSystemPick(Edid, N, 1280u, 720u, HostRowKey(&Edid[I], &Int), &Lk[0], CL, &Passed);
    if (Got == RKG_DISP_MODE_NO_MATCH || Edid[Got].HDisplay != 1920u || Edid[Got].VDisplay != 1080u || Passed != 2u) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "after, linkr, source 1280x720: whichever 60 hz row the mode list entry comes from, 1920x1080@60 and "
        "1280x720@60 pass and the system takes 1920x1080 (the preferred mode, gpu scaling 0x06)");
  N = HostDropFor(Px, NPx, 1920u, 1080u, Edid, &Dropped);
  Bad = 0u;
  for (I = 0u; I < N; I++) {
    if (HostRowKey(&Edid[I], &Int) == 0u || Int != 60u) {
      continue;
    }
    Got = HostSystemPick(Edid, N, 1920u, 1080u, HostRowKey(&Edid[I], &Int), &Px[0], CL, &Passed);
    if (Got == RKG_DISP_MODE_NO_MATCH || Edid[Got].HDisplay != 3840u || Edid[Got].ClockKhz != 594000u) {
      Bad++;
    }
  }
  Check(Bad == 0u && RkgDispCalcScaleSupport(CL, 1920u, 1080u, 3840u, 2160u) == 0x06u,
        "after, pixio, source 1920x1080: the system takes 3840x2160@60 with gpu scaling as before (the board), "
        "scaling support of that pair 0x06");
  // 留下首选时序后，约束取到首选的值时只有首选过约束，取到同尺寸的值时同尺寸过约束：挑中的是同尺寸或首选。
  // 约束那一项的整数赫兹取开发板 CDS 的 60 Hz；Linkr 1024x768 只有 30 Hz 的同尺寸时序，取 30 Hz。
  {
    static const struct {
      const char *Name;
      uint32_t    Pixio;
      uint32_t    W;
      uint32_t    H;
      uint32_t    Hz;
    } kSrc[] = {
      { "linkr 1280x720", 0u, 1280u, 720u, 60u },   { "linkr 1360x768", 0u, 1360u, 768u, 60u },
      { "linkr 1024x768", 0u, 1024u, 768u, 30u },   { "linkr 640x480", 0u, 640u, 480u, 59u },
      { "pixio 1920x1080", 1u, 1920u, 1080u, 60u }, { "pixio 2560x1440", 1u, 2560u, 1440u, 60u },
    };
    uint32_t S;

    for (S = 0u; S < sizeof(kSrc) / sizeof(kSrc[0]); S++) {
      const RKG_DISP_EDID_MODE *T = (kSrc[S].Pixio != 0u) ? Px : Lk;
      uint32_t                  NT = (kSrc[S].Pixio != 0u) ? NPx : NLk;
      uint32_t                  Picks = 0u;
      uint32_t                  PickSame = 0u;
      uint32_t                  PickPref = 0u;

      N = HostDropFor(T, NT, kSrc[S].W, kSrc[S].H, Edid, &Dropped);
      Bad = 0u;
      for (I = 0u; I < N; I++) {                     // 那一项的值可能取自这一整数赫兹下任何一条留下的时序
        if (HostRowKey(&Edid[I], &Int) == 0u || Int != kSrc[S].Hz) {
          continue;
        }
        Got = HostSystemPick(Edid, N, kSrc[S].W, kSrc[S].H, HostRowKey(&Edid[I], &Int), &T[0], CL, &Passed);
        Picks++;
        if (Got != RKG_DISP_MODE_NO_MATCH && Edid[Got].HDisplay == kSrc[S].W && Edid[Got].VDisplay == kSrc[S].H) {
          PickSame++;
        } else if (Got != RKG_DISP_MODE_NO_MATCH && RkgDispCalcModeSame(&Edid[Got], &T[0]) != 0u) {
          PickPref++;
        } else {
          Bad++;
        }
      }
      Check(Bad == 0u && Picks != 0u,
            "after, %s at %u hz: whichever kept timing the constraint comes from (%u tried), the system takes the "
            "source size (%u) or the preferred timing (%u)", kSrc[S].Name, kSrc[S].Hz, Picks, PickSame, PickPref);
    }
  }
  // 不在这条规则之内：同尺寸时序与其它尺寸时序比较值完全相同时两者都过约束，比较链按"与首选的面积差"选。
  // Pixio 源 1920x1080、120 Hz：2560x1440@120 与 1920x1080@120 同为 12000000，系统选 2560x1440（离 3840x2160 近），
  // 改前改后相同。
  N = HostDropFor(Px, NPx, 1920u, 1080u, Edid, &Dropped);
  Got = HostSystemPick(Edid, N, 1920u, 1080u, 12000000u, &Px[0], CL, &Passed);
  Check(Got != RKG_DISP_MODE_NO_MATCH && Edid[Got].HDisplay == 2560u && Passed == 2u &&
            HostSystemPick(Px, NPx, 1920u, 1080u, 12000000u, &Px[0], CL, &Passed) == 2u,
        "pixio, source 1920x1080 at 120 hz: 2560x1440@120 and 1920x1080@120 share the key, both pass, the system "
        "takes 2560x1440 before and after (outside this rule)");
}

// D148 源模式已 pin 时目标模式集的次序与首选（RkgDispCalcTargetOrderForSource）。目标模式的 Preference 按源上 pin 住的
// 模式判定 [SDK: d3dkmdt.h 的 D3DKMDT_MODE_PREFERENCE]：与源同尺寸、显示器支持的时序挪到第一位（枚举时第一条标 preferred），同尺寸有几种
// 刷新率时取与表的第一条最接近的一条；没有同尺寸的时序时次序不动。
// 输入按驱动的流水线由两份开发板实测的 EDID 原文建成（与 D77 同一条路：新解析入口、锁相环过滤、建表、去重），并逐条
// 核对开发板日志里报告给系统的两张表（开发板实测，`target <t> mode <i>: WxH reported as total …` 各 10 行）：
//   Linkr 接第一个口（目标 0，固件 1080p60）：1920x1080@60、1920x1080@30、1600x1200@30、1360x768@60、1280x720@60、
//   1280x720@30、1024x768@30、720x576@50、720x480@59.94、640x480@59.94。
//   Pixio 接第二个口（目标 1）：3840x2160@60、@50，2560x1440@120、@60，1920x1080@120、@60、@50，1280x720@60、
//   720x480@59.94、640x480@59.94。
// 开发板上的两次现象（开发板实测）：第一个口桌面 1280x720 时系统选了 1360x768 的信号、缩放 4；第二个口桌面 1920x1080
// 时系统选了 3840x2160 的信号、缩放 4。两次枚举报给系统的第一条（preferred）分别是 1920x1080 与 3840x2160。
void
TestTargetOrderForSource (void)
{
  // 开发板日志报告给系统的两张表：宽、高、总宽、总高、像素时钟（kHz）
  static const uint32_t kBoardLinkr[10][5] = {
    { 1920u, 1080u, 2200u, 1125u, 148500u }, { 1920u, 1080u, 2200u, 1125u, 74250u },
    { 1600u, 1200u, 2160u, 1250u, 81000u },  { 1360u, 768u, 1792u, 795u, 85500u },
    { 1280u, 720u, 1650u, 750u, 74250u },    { 1280u, 720u, 3300u, 750u, 74250u },
    { 1024u, 768u, 1344u, 806u, 32500u },    { 720u, 576u, 864u, 625u, 27000u },
    { 720u, 480u, 858u, 525u, 27000u },      { 640u, 480u, 800u, 525u, 25175u },
  };
  static const uint32_t kBoardPixio[10][5] = {
    { 3840u, 2160u, 4400u, 2250u, 594000u }, { 3840u, 2160u, 5280u, 2250u, 594000u },
    { 2560u, 1440u, 2720u, 1525u, 497760u }, { 2560u, 1440u, 2720u, 1481u, 241700u },
    { 1920u, 1080u, 2200u, 1125u, 297000u }, { 1920u, 1080u, 2200u, 1125u, 148500u },
    { 1920u, 1080u, 2640u, 1125u, 148500u }, { 1280u, 720u, 1650u, 750u, 74250u },
    { 720u, 480u, 858u, 525u, 27000u },      { 640u, 480u, 800u, 525u, 25175u },
  };
  // Linkr 1280x720 挪到第一位之后的期望次序（Linkr 表里的原下标）
  static const uint32_t kLkOrder720[10] = { 4u, 0u, 1u, 2u, 3u, 5u, 6u, 7u, 8u, 9u };
  // Pixio 1920x1080@60 挪到第一位之后的期望次序（Pixio 表里的原下标）
  static const uint32_t kPxOrder1080[10] = { 5u, 0u, 1u, 2u, 3u, 4u, 6u, 7u, 8u, 9u };
  // 第一个口的接管快照（开发板实测，与 D77 同一组）：Linkr 由固件点成 1080p60
  static const uint32_t kLkHt = 0x0898002Cu;
  static const uint32_t kLkHact = 0x00C00840u;
  static const uint32_t kLkVt = 0x04650005u;
  static const uint32_t kLkVact = 0x00290461u;
  static const uint32_t kDspCtrl = 0x0000000Fu;
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Info;
  RKG_DISP_EDID_MODE   Parsed[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Table[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Lk[RKG_DISP_EDID_MAX_MODES];     // Linkr 报告给系统的表（目标 0）
  RKG_DISP_EDID_MODE   Px[RKG_DISP_EDID_MAX_MODES];     // Pixio 报告给系统的表（目标 1）
  RKG_DISP_EDID_MODE   Edid[RKG_DISP_EDID_MAX_MODES];   // 被测函数改写的 EDID 时序副本
  RKG_DISP_MODE_DESC   Desc[RKG_DISP_EDID_MAX_MODES];   // 被测函数改写的模式表副本
  RKG_DISP_EDID_MODE   Fallback;
  RKG_DISP_EDID_MODE   FwLk;
  RKG_DISP_EDID_MODE   Bad;
  RKG_DISP_PHY_ROPLL   Cfg;
  uint32_t             PllOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t             NParsed = 0u;
  uint32_t             NTable;
  uint32_t             NLk;
  uint32_t             NPx;
  uint32_t             Same;
  uint32_t             Got;
  uint32_t             I;

  Section("DSP-TOP-VIDPN target order for source");

  Lim.MaxClockKhz = 600000u;                   // 缺省开关 600000 与 PHY 上限 600 MHz 的小者
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  (void)RkgDispEdidModeFromVic(16u, &Fallback);

  // ---- 输入：两张报告给系统的表按驱动的流水线建，逐条与开发板日志相同 -----------------------------------------------------
  Check(RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &NParsed) ==
            RKG_DISP_EDID_OK && NParsed == 11u,
        "linkr edid: %u mode(s)", NParsed);
  for (I = 0u; I < NParsed; I++) {
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &Cfg);
  }
  Check(RkgDispCalcPort0FwMode(RkgDispCalcPort0SnapClockKhz(1u, kLkHt, kLkHact, kLkVt, kLkVact, kDspCtrl, 0u), 1u,
                               kLkHt, kLkHact, kLkVt, kLkVact, kDspCtrl, &FwLk) == 1u,
        "linkr firmware mode from the board snapshot");
  NTable = RkgDispCalcPort0Table(Parsed, PllOk, NParsed, &FwLk, Table, RKG_DISP_EDID_MAX_MODES);
  NLk = RkgDispCalcPort1ReportModes(Table, NTable, Lk, RKG_DISP_EDID_MAX_MODES);
  Same = (NLk == 10u) ? 1u : 0u;
  for (I = 0u; I < NLk && I < 10u; I++) {
    if (Lk[I].HDisplay != kBoardLinkr[I][0] || Lk[I].VDisplay != kBoardLinkr[I][1] || Lk[I].HTotal != kBoardLinkr[I][2] ||
        Lk[I].VTotal != kBoardLinkr[I][3] || Lk[I].ClockKhz != kBoardLinkr[I][4]) {
      Same = 0u;
    }
  }
  Check(Same == 1u, "linkr on target 0: %u mode(s) reported, row by row the 10 board log rows", NLk);

  NParsed = 0u;
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &NParsed) ==
            RKG_DISP_EDID_OK && NParsed == 12u,
        "pixio edid: %u mode(s) (the board line: 12 mode(s) from edid)", NParsed);
  for (I = 0u; I < NParsed; I++) {
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &Cfg);
  }
  NTable = RkgDispCalcPort1Modes(Parsed, PllOk, NParsed, &Fallback, Table, RKG_DISP_EDID_MAX_MODES);
  NPx = RkgDispCalcPort1ReportModes(Table, NTable, Px, RKG_DISP_EDID_MAX_MODES);
  Same = (NPx == 10u) ? 1u : 0u;
  for (I = 0u; I < NPx && I < 10u; I++) {
    if (Px[I].HDisplay != kBoardPixio[I][0] || Px[I].VDisplay != kBoardPixio[I][1] || Px[I].HTotal != kBoardPixio[I][2] ||
        Px[I].VTotal != kBoardPixio[I][3] || Px[I].ClockKhz != kBoardPixio[I][4]) {
      Same = 0u;
    }
  }
  Check(Same == 1u, "pixio on target 1: %u mode(s) reported, row by row the 10 board log rows", NPx);

  // ---- 源 1280x720，Linkr：1280x720@60 挪到第一位，其余次序不变 ------------------------------------------------------------
  for (I = 0u; I < NLk; I++) {
    Desc[I].Width = Lk[I].HDisplay;
    Desc[I].Height = Lk[I].VDisplay;
    Desc[I].Pitch = RkgDispCalcPrimaryPitch(Lk[I].HDisplay);
    Desc[I].Format = RKG_DISP_FMT_A8R8G8B8;
    Edid[I] = Lk[I];
  }
  Got = RkgDispCalcTargetOrderForSource(1280u, 720u, &Lk[0], Desc, Edid, NLk);
  Same = 1u;
  for (I = 0u; I < NLk; I++) {
    if (Desc[I].Width != Lk[kLkOrder720[I]].HDisplay || Desc[I].Height != Lk[kLkOrder720[I]].VDisplay ||
        RkgDispCalcModeSame(&Edid[I], &Lk[kLkOrder720[I]]) == 0u) {
      Same = 0u;
    }
  }
  Check(Got == 4u && Desc[0].Width == 1280u && Desc[0].Height == 720u && Edid[0].ClockKhz == 74250u &&
            Edid[0].HTotal == 1650u && HostModeHz(&Edid[0]) == 60u,
        "linkr, source 1280x720 (board): preferred 1280x720@60 (row %u moved first), not 1360x768 or 1280x720@30", Got);
  Check(Same == 1u, "linkr, source 1280x720: the other 9 modes keep their order, mode set and edid rows stay aligned");

  // ---- 源 1920x1080，Pixio：三种刷新率里取与首条 3840x2160@60 最接近的 60 Hz ----------------------------------------------
  for (I = 0u; I < NPx; I++) {
    Desc[I].Width = Px[I].HDisplay;
    Desc[I].Height = Px[I].VDisplay;
    Desc[I].Pitch = RkgDispCalcPrimaryPitch(Px[I].HDisplay);
    Desc[I].Format = RKG_DISP_FMT_A8R8G8B8;
    Edid[I] = Px[I];
  }
  Got = RkgDispCalcTargetOrderForSource(1920u, 1080u, &Px[0], Desc, Edid, NPx);
  Same = 1u;
  for (I = 0u; I < NPx; I++) {
    if (Desc[I].Width != Px[kPxOrder1080[I]].HDisplay || RkgDispCalcModeSame(&Edid[I], &Px[kPxOrder1080[I]]) == 0u) {
      Same = 0u;
    }
  }
  Check(Got == 5u && Desc[0].Width == 1920u && Desc[0].Height == 1080u && Edid[0].ClockKhz == 148500u &&
            Edid[0].HTotal == 2200u && HostModeHz(&Edid[0]) == 60u && Desc[1].Width == 3840u,
        "pixio, source 1920x1080 (board): preferred 1920x1080@60 (row %u), not @120 or @50; 3840x2160 second", Got);
  Check(Same == 1u, "pixio, source 1920x1080: the other 9 modes keep their order, edid rows stay aligned");

  // ---- 源 1024x768，Pixio 没有这个尺寸：表不动，首选仍是 3840x2160@60（系统照旧缩放） ----------------------------------
  for (I = 0u; I < NPx; I++) {
    Desc[I].Width = Px[I].HDisplay;
    Desc[I].Height = Px[I].VDisplay;
    Edid[I] = Px[I];
  }
  Got = RkgDispCalcTargetOrderForSource(1024u, 768u, &Px[0], Desc, Edid, NPx);
  Same = 1u;
  for (I = 0u; I < NPx; I++) {
    if (Desc[I].Width != Px[I].HDisplay || Desc[I].Height != Px[I].VDisplay ||
        RkgDispCalcModeSame(&Edid[I], &Px[I]) == 0u) {
      Same = 0u;
    }
  }
  Check(Got == RKG_DISP_MODE_NO_MATCH && Same == 1u && Desc[0].Width == 3840u && Edid[0].ClockKhz == 594000u,
        "pixio, source 1024x768 (not in the table): no match, order unchanged, preferred stays 3840x2160@60");

  // ---- 刷新率的参照：参照换成 1080p50 时取 50 Hz；没有 EDID 时序或参照时按表的顺序取第一条 ---------------------------------
  for (I = 0u; I < NPx; I++) {
    Desc[I].Width = Px[I].HDisplay;
    Desc[I].Height = Px[I].VDisplay;
    Edid[I] = Px[I];
  }
  Got = RkgDispCalcTargetOrderForSource(1920u, 1080u, &Px[6], Desc, Edid, NPx);
  Check(Got == 6u && HostModeHz(&Edid[0]) == 50u, "pixio, source 1920x1080 with a 50 hz reference: the 50 hz row %u", Got);
  for (I = 0u; I < NPx; I++) {
    Desc[I].Width = Px[I].HDisplay;
    Desc[I].Height = Px[I].VDisplay;
    Edid[I] = Px[I];
  }
  Got = RkgDispCalcTargetOrderForSource(1920u, 1080u, NULL, Desc, Edid, NPx);
  Check(Got == 4u && Edid[0].ClockKhz == 297000u, "no reference: the first 1920x1080 row in table order (%u)", Got);
  for (I = 0u; I < NPx; I++) {
    Desc[I].Width = Px[I].HDisplay;
    Desc[I].Height = Px[I].VDisplay;
  }
  Got = RkgDispCalcTargetOrderForSource(1920u, 1080u, &Px[0], Desc, NULL, NPx);
  Check(Got == 4u && Desc[0].Width == 1920u && Desc[4].Width == 2560u,
        "no edid rows (takeover mode table): the first 1920x1080 row in table order (%u), others shifted", Got);

  // ---- 本来就在第一位、时序不可用的同尺寸条目、无效输入 ----------------------------------------------------------------
  for (I = 0u; I < NLk; I++) {
    Desc[I].Width = Lk[I].HDisplay;
    Desc[I].Height = Lk[I].VDisplay;
    Edid[I] = Lk[I];
  }
  Got = RkgDispCalcTargetOrderForSource(1920u, 1080u, &Lk[0], Desc, Edid, NLk);
  Check(Got == 0u && RkgDispCalcModeSame(&Edid[0], &Lk[0]) == 1u && RkgDispCalcModeSame(&Edid[1], &Lk[1]) == 1u,
        "linkr, source 1920x1080: 1080p60 is already first, nothing moves");
  // 第一条同尺寸的总宽不大于有效宽（时序不可用）：排在可用的 1280x720@30 之后
  Bad = Lk[4];
  Bad.HTotal = Bad.HDisplay;
  for (I = 0u; I < NLk; I++) {
    Desc[I].Width = Lk[I].HDisplay;
    Desc[I].Height = Lk[I].VDisplay;
    Edid[I] = Lk[I];
  }
  Edid[4] = Bad;
  Got = RkgDispCalcTargetOrderForSource(1280u, 720u, &Lk[0], Desc, Edid, NLk);
  Check(Got == 5u && Edid[0].HTotal == 3300u, "an unusable 1280x720 row loses to the usable 1280x720@30 (row %u)", Got);
  Check(RkgDispCalcTargetOrderForSource(0u, 720u, &Lk[0], Desc, Edid, NLk) == RKG_DISP_MODE_NO_MATCH &&
            RkgDispCalcTargetOrderForSource(1280u, 0u, &Lk[0], Desc, Edid, NLk) == RKG_DISP_MODE_NO_MATCH &&
            RkgDispCalcTargetOrderForSource(1280u, 720u, &Lk[0], NULL, Edid, NLk) == RKG_DISP_MODE_NO_MATCH &&
            RkgDispCalcTargetOrderForSource(1280u, 720u, &Lk[0], Desc, Edid, 0u) == RKG_DISP_MODE_NO_MATCH,
        "source size 0, no mode table or count 0: no match");

  TestTargetDropForSource(Lk, NLk, Px, NPx);
}

// =====================================================================================================================
// DSP-MPO-POOL target 2 topology：目标 2 在不在已提交拓扑，以及它进出之后两笔端口归属的目标值
// =====================================================================================================================
// 判据只看三个量：注册表开关 DpPort、本驱动报给系统的目标位图 PortMask、最后一次提交给目标 2 的源（Tgt[2].Feed）。
// 两笔目标值由混合槽划分的纯函数算出，输入是开发板实测的两个寄存器（D156 的 ovl_layer_sel 0x74563120、
// ovl_port_sel 0xa5a47730，目标 2 点亮时）与由状态 A 按设计算出的"不在拓扑"那一组。池的条数用池规划核对：还给第二个口
// 之后它是三个平面（桌面 CLUSTER1、层 1 CLUSTER0、层 2 ESMART0），目标 2 在拓扑时是两个平面加
// RKG_DISP_MPO_R_NO_OVER2，第一个口两种情况下都还是三个平面。
void
TestTarget2Topology (void)
{
  RKG_DISP_TGT2_TOPO_IN   T2;
  RKG_DISP_MPO_SPLIT_IN   Si;
  RKG_DISP_MPO_SLOT_SPLIT Sp;
  RKG_DISP_MPO_POOL_IN    Pi;
  RKG_DISP_MPO_POOL       Po;
  uint32_t                R;

  Section("DSP-MPO-POOL target 2 topology");

  // ---- 判据：三个量缺一即"不在"，次序是开关、位图、路径 ----------------------------------------------------------
  T2.DpPort = 0u;
  T2.PortMask = 0x3u;                                // 开发板实测：DpPort = 0 时只报两个 HDMI 目标
  T2.Feed = RKG_DISP_FEED_NONE;
  Check(RkgDispCalcTarget2Topology(&T2) == RKG_DISP_TGT2_NONE, "DpPort 0 (board PortMask 0x3): not in the topology");
  T2.PortMask = 0x7u;
  T2.Feed = 2u;
  Check(RkgDispCalcTarget2Topology(&T2) == RKG_DISP_TGT2_NONE,
        "DpPort 0 with source 2 pinned: the switch alone keeps target 2 out of the topology");
  T2.DpPort = 1u;
  T2.PortMask = 0x3u;
  Check(RkgDispCalcTarget2Topology(&T2) == RKG_DISP_TGT2_NOT_REPORT,
        "DpPort 1 but PortMask 0x3 (target 2 not reported): not in the topology");
  T2.PortMask = 0x7u;
  T2.Feed = 0u;
  Check(RkgDispCalcTarget2Topology(&T2) == RKG_DISP_TGT2_IN,
        "DpPort 1, source 0 feeds target 2 (copy to targets 0 and 2): in the topology");
  T2.Feed = 1u;
  Check(RkgDispCalcTarget2Topology(&T2) == RKG_DISP_TGT2_IN,
        "board measured extend topology (PortMask 0x7, target 2 active from source 1): in the topology");
  T2.Feed = 2u;
  Check(RkgDispCalcTarget2Topology(&T2) == RKG_DISP_TGT2_IN, "source 2 alone drives target 2: in the topology");
  T2.Feed = RKG_DISP_FEED_NONE;
  Check(RkgDispCalcTarget2Topology(&T2) == RKG_DISP_TGT2_NO_PATH,
        "target 2 reported but no path pinned (board: handled as source off, 0xc01e0339): not in the topology");
  Check(RkgDispCalcTarget2Topology(NULL) == RKG_DISP_TGT2_NONE, "null input: not in the topology");
  Check(strcmp(RkgDispCalcTarget2TopologyName(RKG_DISP_TGT2_IN), "in the committed topology") == 0 &&
            strcmp(RkgDispCalcTarget2TopologyName(RKG_DISP_TGT2_NO_PATH),
                   "not in the topology: no source is pinned to target 2") == 0 &&
            strcmp(RkgDispCalcTarget2TopologyName(99u), "unknown") == 0,
        "the english names of the verdicts and of an unknown value");

  // ---- 点亮之前（给 VP0）与摘拓扑之后（还给第二个口）的两笔 ------------------------------------------------------
  memset(&Si, 0, sizeof(Si));
  Si.LayerSel = 0x74563120u;
  Si.PortSel = 0xA5A47730u;
  Si.NoTopology = 0u;
  Si.DpPort = 1u;
  Si.DeskCluster = 3u;                               // 注册表缺省：两个口都用 Cluster 桌面
  R = RkgDispCalcMpoSlotSplit(&Si, &Sp);
  Check(R == 1u && Sp.NewLayerSel == 0x74563120u && Sp.NewPortSel == 0xA5A47730u && Sp.Changed == 0u,
        "target 2 in the topology with the board values applied: the move writes nothing (0x74563120 / 0xA5A47730)");
  Si.NoTopology = 1u;
  R = RkgDispCalcMpoSlotSplit(&Si, &Sp);
  Check(R == 1u && Sp.NewLayerSel == 0x74563102u && Sp.NewPortSel == 0xA5A57738u && Sp.Changed == 1u,
        "target 2 left the topology: the move asks for ovl_layer_sel 0x74563102 and ovl_port_sel 0xA5A57738");

  // ---- 池：还给第二个口之后三个平面，目标 2 在拓扑时两个平面，第一个口两种情况都不变 ------------------------------
  memset(&Pi, 0, sizeof(Pi));
  Pi.LayerSel = 0x74563102u;
  Pi.PortSel = 0xA5A57738u;
  Pi.Port = RKG_DISP_PORT1;
  Pi.Mpo = 1u;
  Pi.DeskCluster = 3u;
  R = RkgDispCalcMpoPool(&Pi, &Po);
  Check(R == RKG_DISP_MPO_POOL_OK && Po.Planes == 3u && Po.FirstSlot == 0u && Po.LastSlot == 3u &&
            Po.Desktop.Win == RKG_DISP_WIN_CLUSTER1 && Po.Desktop.Slot == 2u &&
            Po.Overlay.Win == RKG_DISP_WIN_CLUSTER0 && Po.Overlay.Slot == 1u &&
            Po.Overlay2.Win == RKG_DISP_WIN_ESMART0 && Po.Overlay2.Slot == 0u,
        "second port after the move back: 3 planes in slots 0..3 (desktop CLUSTER1 slot 2, overlay CLUSTER0 slot 1, "
        "overlay2 ESMART0 slot 0)");
  Pi.LayerSel = 0x74563120u;
  Pi.PortSel = 0xA5A47730u;
  R = RkgDispCalcMpoPool(&Pi, &Po);
  Check(R == RKG_DISP_MPO_POOL_OK && Po.Planes == 2u && Po.Reason == RKG_DISP_MPO_R_NO_OVER2 &&
            Po.Desktop.Win == RKG_DISP_WIN_CLUSTER1 && Po.Overlay.Win == RKG_DISP_WIN_ESMART0 && Po.FirstSlot == 1u,
        "second port while target 2 is in the topology: 2 planes (desktop CLUSTER1, overlay ESMART0) and NO_OVER2");
  Pi.DeskWin = RKG_DISP_WIN_CLUSTER2;                 // 第一个口的桌面记录：DeskCluster bit0 = 1 时接管之后换成 CLUSTER2
  Pi.Port = RKG_DISP_PORT0;
  R = RkgDispCalcMpoPool(&Pi, &Po);
  Check(R == RKG_DISP_MPO_POOL_OK && Po.Planes == 3u && Po.Desktop.Win == RKG_DISP_WIN_CLUSTER2,
        "first port while target 2 is in the topology: still 3 planes, desktop CLUSTER2 (state %u, reason %u, "
        "desktop %u, %u plane(s))", R, Po.Reason, Po.Desktop.Win, Po.Planes);
  Pi.LayerSel = 0x74563102u;
  Pi.PortSel = 0xA5A57738u;
  R = RkgDispCalcMpoPool(&Pi, &Po);
  Check(R == RKG_DISP_MPO_POOL_OK && Po.Planes == 3u && Po.Desktop.Win == RKG_DISP_WIN_CLUSTER2,
        "first port after the move back: still 3 planes, desktop CLUSTER2 (state %u, reason %u, desktop %u, "
        "%u plane(s))", R, Po.Reason, Po.Desktop.Win, Po.Planes);
  Pi.DeskWin = 0u;
}
