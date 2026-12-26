// test_link.c：hosttest_disp 的用例之一，覆盖链路——链路计划与写入判定、接线表、SCDC 看护、宽限与失败等级、
//   重连与 TDR 门、TDR 之后的桌面使能、HDMI 2.0 返工，以及 DP 口的模式、线格式、事件、链路看护、
//   锁相环写入与设定模式。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// D58：HDMI 2.0 高码率的链路计划与显示器 SCDC 的取值。
// 计划的两个输入按真实 EDID 现算：本组先用新解析入口把 Pixio、Linkr、SAMZHE 三份真实 EDID（本文件的
// kEdidPixio / kEdidLinkr / kEdidSamzhe，原样取自板上读数）过一遍，拿算出来的链路上限与 SCDC 声明喂进计划
// ——Pixio 600 000 kHz 且 SCDC_Present = 1（论坛块）、Linkr 340 000 kHz、SAMZHE 300 000 kHz（VSDB）。
// 148 500 kHz 是板上第一个口的快照像素时钟。
// 0x20 的写入值（不读改写）只由开关与第几笔决定：0x00、0x02、0x03 三个，保留位恒 0。
// 期望值全部钉字面量（按位段与算式手算，不由被测函数自比）。
static void
PlanOne (const char *Name, uint32_t PixelKhz, uint32_t Bpc, uint32_t HasEdid, uint32_t LinkMax, uint32_t Scdc,
         uint32_t SwitchMax, uint32_t Want, uint32_t WantChar, uint32_t WantRate, uint32_t WantScr,
         uint32_t Want140)
{
  RKG_DISP_LINK_PLAN Plan;
  uint32_t           Got;

  Got = RkgDispCalcLinkPlan(PixelKhz, Bpc, HasEdid, LinkMax, Scdc, SwitchMax, &Plan);
  Check(Got == Want && Plan.PixelKhz == PixelKhz && Plan.Bpc == Bpc && Plan.CharRateKhz == WantChar &&
        Plan.TmdsRateKhz == WantRate && Plan.Scramble == WantScr && Plan.Lane140 == Want140,
        "%s: pixel %u khz, bpc %u, edid %u, link max %u, scdc %u, switch %u -> reason %u, char %u khz, rate %u khz, "
        "scramble %u, 1/40 %u (want reason %u, char %u, rate %u, scramble %u, 1/40 %u)", Name, PixelKhz, Bpc,
        HasEdid, LinkMax, Scdc, SwitchMax, Got, Plan.CharRateKhz, Plan.TmdsRateKhz, Plan.Scramble, Plan.Lane140,
        Want, WantChar, WantRate, WantScr, Want140);
}

void
TestLinkPlan (void)
{
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Pk;
  RKG_DISP_EDID_INFO   Lk;
  RKG_DISP_EDID_INFO   Sz;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_LINK_PLAN   Plan;
  static const uint32_t kBadBpc[] = { 0u, 1u, 6u, 9u, 11u, 20u, 32u, 0xFFFFFFFFu };
  // 守护的健康判定：0x20、0x21、0x40 三个读数 → 结果。判序是配置位 → 扰码状态 → 通道锁定。
  static const uint32_t kHealthIn[][3] = {
    { 0x03u, 0x01u, 0x0Fu }, { 0x00u, 0x01u, 0x0Fu }, { 0x01u, 0x01u, 0x0Fu }, { 0x02u, 0x01u, 0x0Fu },
    { 0xFCu, 0x01u, 0x0Fu }, { 0x03u, 0x00u, 0x0Fu }, { 0x03u, 0x02u, 0x0Fu }, { 0x03u, 0x01u, 0x00u },
    { 0x03u, 0x01u, 0x07u }, { 0x03u, 0x01u, 0x08u }, { 0x03u, 0x00u, 0x00u }, { 0x00u, 0x00u, 0x00u },
    { 0xFFu, 0x01u, 0xFFu }, { 0xFCu, 0x00u, 0x00u },
  };
  static const uint32_t kHealthWant[] = {
    RKG_DISP_SCDC_HEALTH_OK,         RKG_DISP_SCDC_HEALTH_CFG_LOST,    RKG_DISP_SCDC_HEALTH_CFG_LOST,
    RKG_DISP_SCDC_HEALTH_CFG_LOST,   RKG_DISP_SCDC_HEALTH_CFG_LOST,    RKG_DISP_SCDC_HEALTH_NOT_SCRAMB,
    RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, RKG_DISP_SCDC_HEALTH_LANES,       RKG_DISP_SCDC_HEALTH_LANES,
    RKG_DISP_SCDC_HEALTH_LANES,      RKG_DISP_SCDC_HEALTH_NOT_SCRAMB,  RKG_DISP_SCDC_HEALTH_CFG_LOST,
    RKG_DISP_SCDC_HEALTH_OK,         RKG_DISP_SCDC_HEALTH_CFG_LOST,
  };
  uint32_t              N = 0u;
  uint32_t              Bad = 0u;
  uint32_t              i;

  Section("DSP-HDMI-H20 link plan");

  // ---- 三份真实 EDID 现算的链路上限：计划要用它，不能凭想当然 ----
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  N = 0u;
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
            RKG_DISP_EDID_OK && Pk.LinkMaxKhz == 600000u && Pk.HfScdcPresent == 1u &&
        Pk.LinkWhy == RKG_DISP_EDID_LINK_WHY_FORUM,
        "pixio (real edid): link maximum 600000 khz from the hdmi forum block, scdc present 1 (why %u, max %u)",
        (uint32_t)Pk.LinkWhy, Pk.LinkMaxKhz);
  N = 0u;
  Check(RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Lk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
            RKG_DISP_EDID_OK && Lk.LinkMaxKhz == 340000u && Lk.HfScdcPresent == 0u,
        "linkr (real edid, board port 0): link maximum 340000 khz, no sink scdc (max %u, scdc %u)",
        Lk.LinkMaxKhz, Lk.HfScdcPresent);
  N = 0u;
  Check(RkgDispEdidParseEx(kEdidSamzhe, sizeof(kEdidSamzhe), &Lim, &Sz, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
            RKG_DISP_EDID_OK && Sz.LinkMaxKhz == 300000u && Sz.HfScdcPresent == 0u,
        "samzhe (real edid): link maximum 300000 khz from the hdmi vsdb, no forum block (max %u, scdc %u)",
        Sz.LinkMaxKhz, Sz.HfScdcPresent);

  // ---- 通过的四档：字符率、码率、扰码与 1/40 档逐项钉 ----
  PlanOne("pixio 3840x2160@60 (4k60, the target of this workflow)", 594000u, 8u, 1u, Pk.LinkMaxKhz,
          Pk.HfScdcPresent, 600000u, RKG_DISP_LINK_PLAN_OK, 594000u, 5940000u, 1u, 1u);
  PlanOne("pixio 2560x1440@120", 497760u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 600000u, RKG_DISP_LINK_PLAN_OK,
          497760u, 4977600u, 1u, 1u);
  PlanOne("board port 0 snapshot clock 1080p60 on linkr", 148500u, 8u, 1u, Lk.LinkMaxKhz, Lk.HfScdcPresent,
          600000u, RKG_DISP_LINK_PLAN_OK, 148500u, 1485000u, 0u, 0u);
  PlanOne("samzhe 4k30 within its 300 mhz vsdb", 297000u, 8u, 1u, Sz.LinkMaxKhz, Sz.HfScdcPresent, 600000u,
          RKG_DISP_LINK_PLAN_OK, 297000u, 2970000u, 0u, 0u);
  PlanOne("10 bpc 4k30 (char rate 371250 khz)", 297000u, 10u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 600000u,
          RKG_DISP_LINK_PLAN_OK, 371250u, 3712500u, 1u, 1u);
  PlanOne("16 bpc 1080p60", 148500u, 16u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 600000u, RKG_DISP_LINK_PLAN_OK,
          297000u, 2970000u, 0u, 0u);

  // ---- 门槛与上限的两侧：340 000 不开扰码、340 001 开；600 000 通过、600 001 拒（FRL 不支持）----
  PlanOne("exactly at the scramble threshold", 340000u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 600000u,
          RKG_DISP_LINK_PLAN_OK, 340000u, 3400000u, 0u, 0u);
  PlanOne("one khz above the scramble threshold", 340001u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 600000u,
          RKG_DISP_LINK_PLAN_OK, 340001u, 3400010u, 1u, 1u);
  PlanOne("exactly at the source maximum", 600000u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 600000u,
          RKG_DISP_LINK_PLAN_OK, 600000u, 6000000u, 1u, 1u);
  PlanOne("one khz above the source maximum", 600001u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 600000u,
          RKG_DISP_LINK_PLAN_FRL, 0u, 0u, 0u, 0u);

  // ---- 拒绝的几条：对象与取值都在上一行的输出里 ----
  PlanOne("pixio 4k120 vic 118 (1188000 khz) needs frl", 1188000u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent,
          600000u, RKG_DISP_LINK_PLAN_FRL, 0u, 0u, 0u, 0u);
  PlanOne("4k60 above linkr's 340000 khz link maximum", 594000u, 8u, 1u, Lk.LinkMaxKhz, Lk.HfScdcPresent, 600000u,
          RKG_DISP_LINK_PLAN_SINK, 594000u, 5940000u, 0u, 0u);
  PlanOne("2560x1440@120 above samzhe's 300000 khz link maximum", 497760u, 8u, 1u, Sz.LinkMaxKhz,
          Sz.HfScdcPresent, 600000u, RKG_DISP_LINK_PLAN_SINK, 497760u, 4977600u, 0u, 0u);
  PlanOne("switch hdmi 297000 refuses 4k60", 594000u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 297000u,
          RKG_DISP_LINK_PLAN_SWITCH, 594000u, 5940000u, 0u, 0u);
  PlanOne("switch 297000 keeps 4k30 (boundary)", 297000u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 297000u,
          RKG_DISP_LINK_PLAN_OK, 297000u, 2970000u, 0u, 0u);
  // 4K60 而显示器没声明 SCDC：真实论坛块没有 SCDC_Present 时解析入口会把上限压回 340 000（走 SINK 那条），
  // 这一格是调用方把 600 000 与"没有 SCDC"同时递进来的防御分支——两条判据都得自己站得住
  PlanOne("4k60 without the sink scdc (defensive branch)", 594000u, 8u, 1u, Pk.LinkMaxKhz, 0u, 600000u,
          RKG_DISP_LINK_PLAN_SCDC, 594000u, 5940000u, 0u, 0u);
  PlanOne("1080p60 without any edid", 148500u, 8u, 0u, 0u, 0u, 600000u, RKG_DISP_LINK_PLAN_OK, 148500u, 1485000u,
          0u, 0u);
  PlanOne("4k60 without any edid", 594000u, 8u, 0u, 0u, 0u, 600000u, RKG_DISP_LINK_PLAN_NOEDID, 594000u, 5940000u,
          0u, 0u);
  PlanOne("pixel clock 0", 0u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 600000u, RKG_DISP_LINK_PLAN_ZERO, 0u, 0u,
          0u, 0u);

  // ---- 位深只收 8 / 10 / 12 / 16：其余值拒绝并写原因，不按 8 位糊过去 ----
  for (i = 0u; i < (uint32_t)(sizeof(kBadBpc) / sizeof(kBadBpc[0])); i++) {
    Bad += (RkgDispCalcLinkPlan(148500u, kBadBpc[i], 1u, 600000u, 1u, 600000u, &Plan) ==
            RKG_DISP_LINK_PLAN_BPC) ? 0u : 1u;
    Bad += (RkgDispCalcLinkPlan(594000u, kBadBpc[i], 1u, 600000u, 1u, 600000u, &Plan) ==
            RKG_DISP_LINK_PLAN_BPC) ? 0u : 1u;
  }
  Check(Bad == 0u, "8 bad bpc values (0/1/6/9/11/20/32/0xffffffff) x 2 clocks all refuse with reason %u "
        "(violations %u)", RKG_DISP_LINK_PLAN_BPC, Bad);
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kBadBpc) / sizeof(kBadBpc[0])); i++) {
    Bad += (RkgDispCalcLinkPlan(148500u, kBadBpc[i], 1u, 600000u, 1u, 600000u, NULL) ==
            RKG_DISP_LINK_PLAN_PARAM) ? 0u : 1u;
  }
  Check(Bad == 0u, "a null out pointer refuses with reason %u before anything else (violations %u)",
        RKG_DISP_LINK_PLAN_PARAM, Bad);
  Check(RkgDispCalcLinkPlan(0u, 8u, 1u, 600000u, 1u, 600000u, NULL) == RKG_DISP_LINK_PLAN_PARAM,
        "the out pointer is checked first: pixel clock 0 with a null out still reports the parameter reason");

  // ---- 拒因的英文名：每条都有、都不为空，认不出的值回 unknown（日志要写得出是哪一条）----
  Check(strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_OK), "ok") == 0 &&
        strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_ZERO), "pixel clock is 0") == 0 &&
        strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_BPC), "bits per channel is not 8/10/12/16") == 0 &&
        strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_FRL),
               "char rate above 600000 khz needs hdmi 2.1 frl (not implemented)") == 0 &&
        strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_SWITCH), "pixel clock above the switch limit") == 0 &&
        strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_SINK), "char rate above this sink's link maximum") == 0 &&
        strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_SCDC),
               "scrambling needs the sink scdc, which this sink does not declare") == 0 &&
        strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_NOEDID), "above 340000 khz without an edid") == 0 &&
        strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_PARAM), "bad parameter") == 0,
        "the nine plan names are the fixed strings the mode path logs");
  Bad = 0u;
  for (i = 0u; i < RKG_DISP_LINK_PLAN_COUNT; i++) {
    if (RkgDispCalcLinkPlanName(i)[0] == '\0' || strcmp(RkgDispCalcLinkPlanName(i), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u, "every plan reason has its own non-empty name (9 reasons, empty or unknown %u)", Bad);
  Check(strcmp(RkgDispCalcLinkPlanName(RKG_DISP_LINK_PLAN_COUNT), "unknown") == 0 &&
        strcmp(RkgDispCalcLinkPlanName(0xFFFFFFFFu), "unknown") == 0,
        "a reason outside the table reads as unknown (the log never prints nothing)");

  // ---- 扰码与 1/40 档是同一门槛：计划的 Lane140 与 PHY 侧的判据逐档一致（同一个门槛函数）----
  Bad = 0u;
  for (i = 0u; i < 40u; i++) {
    uint32_t Pixel = 339990u + i;                 // 跨过 340 000 的两侧各 10 档
    uint32_t Rate;

    if (RkgDispCalcLinkPlan(Pixel, 8u, 1u, 600000u, 1u, 600000u, &Plan) != RKG_DISP_LINK_PLAN_OK) {
      Bad++;
      continue;
    }
    Rate = Plan.TmdsRateKhz;
    if (Plan.Lane140 != RkgDispHdptxPhyLaneIs1_40(Rate) || Plan.Scramble != Plan.Lane140) {
      Bad++;
    }
  }
  Check(Bad == 0u, "339990..340029 khz: the plan's 1/40 flag equals RkgDispHdptxPhyLaneIs1_40(rate) and equals the "
        "scramble flag (violations %u)", Bad);

  // ---- 0x20 的写入值：比率位 → 扰码位两笔，关是 0；保留位恒为 0、与读数无关 ----
  Check(RkgDispCalcScdcTmdsWrite(1u, 1u) == 0x02u && RkgDispCalcScdcTmdsWrite(1u, 0u) == 0x03u &&
        RkgDispCalcScdcTmdsWrite(0u, 0u) == 0x00u && RkgDispCalcScdcTmdsWrite(0u, 1u) == 0x00u,
        "scdc tmds_config writes: ratio step 0x%02x (want 0x02), scramble step 0x%02x (want 0x03), off 0x%02x and "
        "0x%02x (want 0x00)", RkgDispCalcScdcTmdsWrite(1u, 1u), RkgDispCalcScdcTmdsWrite(1u, 0u),
        RkgDispCalcScdcTmdsWrite(0u, 0u), RkgDispCalcScdcTmdsWrite(0u, 1u));
  Bad = 0u;
  for (i = 0u; i < 16u; i++) {
    uint32_t Scr = (i < 8u) ? (i & 1u) : 0xFFFFFFFFu - (i & 1u);   // 0/1 与两个非 0/1 的开关值
    uint32_t Got = RkgDispCalcScdcTmdsWrite(Scr, i >> 1);

    Bad += ((Got & ~0x03u) != 0u) ? 1u : 0u;
  }
  Check(Bad == 0u, "16 argument pairs: no write value ever sets a reserved bit [7:2] (violations %u)", Bad);

  // ---- 源端版本：读不到（0）不写；否则 min(显示器版本, 1)。0、1、2、0xFF 都按真实读数喂 ----
  Check(RkgDispCalcScdcSourceVersion(0u) == 0u && RkgDispCalcScdcSourceVersion(1u) == 1u &&
        RkgDispCalcScdcSourceVersion(2u) == 1u && RkgDispCalcScdcSourceVersion(0xFFu) == 1u,
        "scdc source version: sink 0 -> no write, sink 1/2/0xff -> 1 (got %u %u %u %u)",
        RkgDispCalcScdcSourceVersion(0u), RkgDispCalcScdcSourceVersion(1u), RkgDispCalcScdcSourceVersion(2u),
        RkgDispCalcScdcSourceVersion(0xFFu));

  // ---- 守护的健康判定（守护用它决定要不要重写）：至少含全好、0x20 = 0、0x21 = 0、通道没锁 ----
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kHealthIn) / sizeof(kHealthIn[0])); i++) {
    uint32_t Got = RkgDispCalcScdcHealth(kHealthIn[i][0], kHealthIn[i][1], kHealthIn[i][2]);

    Bad += (Got == kHealthWant[i]) ? 0u : 1u;
    Check(Got == kHealthWant[i], "scdc health tmds_config 0x%02x, status21 0x%02x, flags40 0x%02x -> %u (want %u, "
          "%s)", kHealthIn[i][0], kHealthIn[i][1], kHealthIn[i][2], Got, kHealthWant[i],
          RkgDispCalcScdcHealthName(Got));
  }
  Check(Bad == 0u, "14 register combinations judge the link in the order config bits -> scrambler status -> lane lock "
        "(violations %u)", Bad);
  Check(strcmp(RkgDispCalcScdcHealthName(RKG_DISP_SCDC_HEALTH_OK), "ok") == 0 &&
        strcmp(RkgDispCalcScdcHealthName(RKG_DISP_SCDC_HEALTH_CFG_LOST), "tmds config bits lost") == 0 &&
        strcmp(RkgDispCalcScdcHealthName(RKG_DISP_SCDC_HEALTH_NOT_SCRAMB), "sink is not descrambling") == 0 &&
        strcmp(RkgDispCalcScdcHealthName(RKG_DISP_SCDC_HEALTH_LANES), "clock or lanes not locked") == 0 &&
        strcmp(RkgDispCalcScdcHealthName(RKG_DISP_SCDC_HEALTH_COUNT), "unknown") == 0,
        "the four health names are fixed strings and a value outside the table reads as unknown");
}

// D59：LinkSet 的写入决定（纯函数 RkgDispCalcLinkSteps）逐项核对。
// 这一组覆盖：状态 关/开/未知 × 是否扰码 ×
// 显示器有无 SCDC × 真实 HPD 四格全覆盖，"关 + 不扰码"必须核出零写入。决定从 dispout_hdmiqp.c 的 LinkSet
// 抽到 dispout_calc.c，接线与诊断才能调同一个函数，驱动里也不留第二处按状态决定动不动的地方。
// 状态多喂一个三档之外的取值（RKG_DISP_LINK_STATE_COUNT = 3）：未定义的值按"未知"处理，宁可多关一笔。
// 期望全是钉字面量，图例（位值见 dispout_hdmiqp.h 的 RKG_DISP_LINK_STEP_*）：
//   0x1 = 写 SCRAMB_CONFIG0 = 1        0x2 = 写显示器的 0x20（比率位 → 1 ms → 扰码位）
//   0x4 = 写 SCRAMB_CONFIG0 = 0        0x8 = 写显示器的 0x20 = 0（不按读数决定）
//   0x10 = 允许只重写显示器的两位（守护用）    0x0 = 零写入：一笔不写、一个偏移都不访问
typedef struct _HOST_STEPS_CELL {
  uint32_t State;      // 0 关 / 1 开 / 2 未知 / 3 三档之外
  uint32_t Scramble;   // 链路计划的结论
  uint32_t Scdc;       // 这台显示器是否声明 SCDC
  uint32_t Hpd;        // 真实 HPD 电平（不经测试开关）
  uint32_t Want;       // 期望的步位
} HOST_STEPS_CELL;

static const HOST_STEPS_CELL kStepCells[] = {
  // ---- 状态"关"：要扰码时开 0x960 并写显示器两位；不扰码时零写入（四格全 0）----
  { 0u, 1u, 0u, 0u, 0x3u },   { 0u, 1u, 0u, 1u, 0x3u },   { 0u, 1u, 1u, 0u, 0x3u },   { 0u, 1u, 1u, 1u, 0x3u },
  { 0u, 0u, 0u, 0u, 0x0u },   { 0u, 0u, 0u, 1u, 0x0u },   { 0u, 0u, 1u, 0u, 0x0u },   { 0u, 0u, 1u, 1u, 0x0u },
  // ---- 状态"开"：要扰码时多一个"可重写"；不扰码时关 0x960，只有 HPD 高且有 SCDC 才清两位 ----
  { 1u, 1u, 0u, 0u, 0x13u },  { 1u, 1u, 0u, 1u, 0x13u },  { 1u, 1u, 1u, 0u, 0x13u },  { 1u, 1u, 1u, 1u, 0x13u },
  { 1u, 0u, 0u, 0u, 0x4u },   { 1u, 0u, 0u, 1u, 0x4u },   { 1u, 0u, 1u, 0u, 0x4u },   { 1u, 0u, 1u, 1u, 0xCu },
  // ---- 状态"未知"（第二个口启动、加载与恢复之后那一档）：显示器声明 SCDC 时与"开"同样要关、要清；
  //      没声明 SCDC 时零写入（不声明 SCDC 的显示器仍是零写入）----
  { 2u, 1u, 0u, 0u, 0x3u },   { 2u, 1u, 0u, 1u, 0x3u },   { 2u, 1u, 1u, 0u, 0x3u },   { 2u, 1u, 1u, 1u, 0x3u },
  { 2u, 0u, 0u, 0u, 0x0u },   { 2u, 0u, 0u, 1u, 0x0u },   { 2u, 0u, 1u, 0u, 0x4u },   { 2u, 0u, 1u, 1u, 0xCu },
  // ---- 三档之外的取值按"未知"处理：期望与上面"未知"那八格逐格相同 ----
  { 3u, 1u, 0u, 0u, 0x3u },   { 3u, 1u, 0u, 1u, 0x3u },   { 3u, 1u, 1u, 0u, 0x3u },   { 3u, 1u, 1u, 1u, 0x3u },
  { 3u, 0u, 0u, 0u, 0x0u },   { 3u, 0u, 0u, 1u, 0x0u },   { 3u, 0u, 1u, 0u, 0x4u },   { 3u, 0u, 1u, 1u, 0xCu },
};

void
TestLinkSteps (void)
{
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Pk;
  RKG_DISP_EDID_INFO   Lk;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_LINK_PLAN   Plan = { 0u, 0u, 0u, 0u, 0u, 0u };
  uint32_t             N;
  uint32_t             Got;
  uint32_t             Steps = 0u;
  uint32_t             Bad = 0u;
  uint32_t             BadZero = 0u;
  uint32_t             BadBoth = 0u;
  uint32_t             BadClear = 0u;
  uint32_t             BadRewrite = 0u;
  uint32_t             Row;

  Section("DSP-HDMI-H20 link write decision");

  // ---- 32 组逐项钉住：状态（关/开/未知/三档之外）× 是否扰码 × 有无 SCDC × 真实 HPD ----
  for (Row = 0u; Row < (uint32_t)(sizeof(kStepCells) / sizeof(kStepCells[0])); Row++) {
    const HOST_STEPS_CELL *C = &kStepCells[Row];

    Got = RkgDispCalcLinkSteps(C->State, C->Scramble, C->Scdc, C->Hpd);
    if (Got != C->Want) {
      Bad++;
    }
    Check(Got == C->Want, "cell %u: state %u, scramble %u, scdc %u, hpd %u -> steps 0x%x (want 0x%x)", Row,
          C->State, C->Scramble, C->Scdc, C->Hpd, Got, C->Want);
    // 开与关两个方向互斥：同一拍不许既写 1 又写 0
    if ((Got & (RKG_DISP_LINK_STEP_SCRAMB_ON | RKG_DISP_LINK_STEP_SCRAMB_OFF)) ==
        (RKG_DISP_LINK_STEP_SCRAMB_ON | RKG_DISP_LINK_STEP_SCRAMB_OFF)) {
      BadBoth++;
    }
    // 清显示器的两位只在"不扰码 + 有 SCDC + HPD 高"那一格出现
    if ((Got & RKG_DISP_LINK_STEP_SCDC_CLEAR) != 0u &&
        (C->Scramble != 0u || C->Scdc == 0u || C->Hpd == 0u)) {
      BadClear++;
    }
    if ((Got & RKG_DISP_LINK_STEP_SCDC_CLEAR) == 0u && C->Scramble == 0u && C->Scdc != 0u && C->Hpd != 0u &&
        C->State != 0u) {
      BadClear++;
    }
    // 重写显示器两位只在"状态开 + 这一拍要扰码"时合法（守护的受理判据）
    if ((Got & RKG_DISP_LINK_STEP_SCDC_REWRITE) != (C->State == 1u && C->Scramble != 0u
         ? RKG_DISP_LINK_STEP_SCDC_REWRITE : 0u)) {
      BadRewrite++;
    }
  }
  Check(Bad == 0u, "32 cells (state off/on/unknown/outside x scramble x scdc x hpd) match the pinned steps "
        "(violations %u)", Bad);
  Check(BadBoth == 0u, "no beat writes SCRAMB_CONFIG0 both ways (violations %u)", BadBoth);
  Check(BadClear == 0u, "the sink tmds_config clear bit appears exactly when not scrambling with a declared scdc "
        "and hpd high (violations %u)", BadClear);
  Check(BadRewrite == 0u, "the sink rewrite bit is offered only for state on with scrambling (violations %u)",
        BadRewrite);

  // ---- 硬判据：状态"关"且不扰码 → 零写入（Linkr 与缺省开机的写入序列与现行相同）----
  for (Row = 0u; Row < 4u; Row++) {
    uint32_t Scdc = Row & 1u;
    uint32_t Hpd = (Row >> 1) & 1u;

    BadZero += (RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_OFF, 0u, Scdc, Hpd) == RKG_DISP_LINK_STEP_NONE) ? 0u : 1u;
  }
  Check(BadZero == 0u, "state off + no scrambling is zero write for all four scdc/hpd combinations (violations %u)",
        BadZero);

  // ---- 真实输入：两份板上 EDID 现算的链路计划喂进决定 ----
  // Pixio 的 4K60（594 000 kHz，论坛块 600 000 且 SCDC_Present）要扰码；板上第一个口快照的 148 500 kHz
  // 不扰码。
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  N = 0u;
  Got = RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N);
  Steps = RKG_DISP_LINK_STEP_NONE;
  if (Got == RKG_DISP_EDID_OK &&
      RkgDispCalcLinkPlan(594000u, 8u, 1u, Pk.LinkMaxKhz, Pk.HfScdcPresent, 600000u, &Plan) ==
          RKG_DISP_LINK_PLAN_OK) {
    Steps = RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_OFF, Plan.Scramble, Pk.HfScdcPresent, 1u);
  }
  Check(Got == RKG_DISP_EDID_OK && Plan.Scramble == 1u &&
        Steps == (RKG_DISP_LINK_STEP_SCRAMB_ON | RKG_DISP_LINK_STEP_SCDC_SET),
        "pixio 4k60 (real edid, link max %u khz, scdc %u): the plan scrambles, so a port whose state is off still "
        "writes tmds_config and SCRAMB_CONFIG0 = 1 (steps 0x%x, plan scramble %u)", Pk.LinkMaxKhz,
        Pk.HfScdcPresent, Steps, Plan.Scramble);
  N = 0u;
  Got = RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Lk, Modes, RKG_DISP_EDID_MAX_MODES, &N);
  Steps = RKG_DISP_LINK_STEP_NONE;
  if (Got == RKG_DISP_EDID_OK &&
      RkgDispCalcLinkPlan(148500u, 8u, 1u, Lk.LinkMaxKhz, Lk.HfScdcPresent, 600000u, &Plan) ==
          RKG_DISP_LINK_PLAN_OK) {
    Steps = RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_OFF, Plan.Scramble, Lk.HfScdcPresent, 1u);
  }
  Check(Got == RKG_DISP_EDID_OK && Plan.Scramble == 0u && Steps == RKG_DISP_LINK_STEP_NONE,
        "board port 0 snapshot clock 1080p60 on linkr (real edid, link max %u khz, scdc %u): no scrambling with the "
        "state off is zero write (steps 0x%x, plan scramble %u)", Lk.LinkMaxKhz, Lk.HfScdcPresent, Steps,
        Plan.Scramble);

  // ---- 开扰码中途失败：第一笔写显示器 0x20 之后任一步失败都记"未知"，下一次不扰码的设置要清两端 ----
  Check(RkgDispCalcLinkStateAfterOn(RKG_DISP_LINK_STATE_OFF, RKG_DISP_LINK_ON_SINK) == RKG_DISP_LINK_STATE_UNKNOWN &&
            RkgDispCalcLinkStateAfterOn(RKG_DISP_LINK_STATE_ON, RKG_DISP_LINK_ON_SINK) == RKG_DISP_LINK_STATE_UNKNOWN,
        "scrambler-on stopped after the sink tmds_config write attempt (second write failed or scramb_config0 refused): "
        "state unknown from off and from on");
  Check(RkgDispCalcLinkStateAfterOn(RKG_DISP_LINK_STATE_OFF, RKG_DISP_LINK_ON_NONE) == RKG_DISP_LINK_STATE_OFF &&
            RkgDispCalcLinkStateAfterOn(RKG_DISP_LINK_STATE_UNKNOWN, RKG_DISP_LINK_ON_NONE) ==
                RKG_DISP_LINK_STATE_UNKNOWN &&
            RkgDispCalcLinkStateAfterOn(RKG_DISP_LINK_STATE_OFF, RKG_DISP_LINK_ON_DONE) == RKG_DISP_LINK_STATE_ON,
        "scrambler-on failed before touching the sink keeps the state; a completed sequence is on");
  // 回落 1080p60（不扰码）时，"未知"而显示器声明 SCDC、HPD 高：关源端扰码并清显示器 0x20；"关"会判零写入
  Steps = RkgDispCalcLinkSteps(RkgDispCalcLinkStateAfterOn(RKG_DISP_LINK_STATE_OFF, RKG_DISP_LINK_ON_SINK), 0u, 1u, 1u);
  Check(Steps == (RKG_DISP_LINK_STEP_SCRAMB_OFF | RKG_DISP_LINK_STEP_SCDC_CLEAR) &&
            RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_OFF, 0u, 1u, 1u) == RKG_DISP_LINK_STEP_NONE,
        "fallback to 1080p60 after a failed scrambler-on: the plan clears scramb_config0 and sink 0x20 (steps 0x%x); "
        "with the state left off it would write nothing", Steps);
  Check(RKG_DISP_HDMIQP_SCRAMB_SETTLE_MS == 100u && RKG_DISP_HDMIQP_RATIO_SETTLE_MS == 1u,
        "settle times: 1 ms between the ratio and scramble bits, 100 ms after scramb_config0 = 1 (vendor dw_hdmi_qp_setup)");

  // ---- 状态名三档都印得出来：把"未知"印成 off 会在上板时读成"这一口从没开过扰码"----
  Check(strcmp(RkgDispCalcLinkStateName(RKG_DISP_LINK_STATE_OFF), "off") == 0 &&
        strcmp(RkgDispCalcLinkStateName(RKG_DISP_LINK_STATE_ON), "on") == 0 &&
        strcmp(RkgDispCalcLinkStateName(RKG_DISP_LINK_STATE_UNKNOWN), "unknown") == 0 &&
        strcmp(RkgDispCalcLinkStateName(RKG_DISP_LINK_STATE_COUNT), "not a state value") == 0 &&
        strcmp(RkgDispCalcLinkStateName(0xFFFFFFFFu), "not a state value") == 0,
        "the three scrambler states print as off / on / unknown and a value outside the three says so (last two "
        "read as %s)", RkgDispCalcLinkStateName(RKG_DISP_LINK_STATE_COUNT));
}

// D61：第二个口接线的模式表对照。本张核对两个口的模式表按带上限的入口
// RkgDispEdidParseEx（时钟上限 = min(开关 HdmiMaxPixelKhz, PHY 像素上限)、宽高 ≤ 4096×2304、UseLinkMax = 1）。
// 判据：开关夹到 297000 时，Pixio 与 Linkr 两份真实 EDID 的第二个口模式表、以及第一个口
// 模式表，与改动前逐条相同。这里按 dispout_vidpn.c 的同一条流水线（解析 → 每条算 PllOk → 端口过滤纯函数）分别用
// 旧入口与新入口@297000 跑同一份 EDID，逐字段比两份表。另证接线的效果：缺省开关 600000 时 Pixio 的第二个口表里
// 出现 594000 那条 4K60，而 Linkr 那份仍受 340000 链路上限、最高是 1080p60。写入决定（D59 的 32 格）不在本组重做。
// 两份表都由 kEdidPixio / kEdidLinkr 现场解析，不手写模式（单测要使用真实输入）。
void
TestWiringTables (void)
{
  RKG_DISP_EDID_MODE  Parsed[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Fallback;
  RKG_DISP_EDID_MODE  OldP1[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  NewP1[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  OldP0[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  NewP0[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  DefP1[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_INFO  Info;
  RKG_DISP_EDID_LIMITS Lim;
  uint32_t            PllOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t            Count;
  uint32_t            N;
  uint32_t            I;
  uint32_t            Bad;
  uint32_t            Has4k60;
  uint32_t            MaxClock;
  uint32_t            LinkMaxForCap;
  RKG_DISP_LINK_PLAN  Plan;

  Section("DSP-HDMI-H20 port1/0 wiring tables");

  // 两份表都由同一条流水线跑：use_new = 0 走旧入口（改动前），use_new = 1 走新入口（改动后，开关夹进 switch_khz）。
  // 下面四个内联块按 dispout_vidpn.c 的 RkgDispPortModeTable（两个口同一个函数）建表的同一组步骤：解析 EDID、逐条算
  // 锁相环参数、过滤。
  //
  // ---- Pixio 的第二个口：旧入口 vs 新入口@297000 逐条相同 ----
  Bad = 0u;
  Count = 0u;
  (void)EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  (void)RkgDispEdidModeFromVic(16u, &Fallback);
  N = RkgDispCalcPort1Modes(Parsed, PllOk, Count, &Fallback, OldP1, RKG_DISP_EDID_MAX_MODES);
  // 新入口@297000：Min(297000, 600000) = 297000；Pixio 的链路上限 600000，取小仍是 297000。
  Count = 0u;
  Lim.MaxClockKhz = 297000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  (void)RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  LinkMaxForCap = Info.LinkMaxKhz;
  N = RkgDispCalcPort1Modes(Parsed, PllOk, Count, &Fallback, NewP1, RKG_DISP_EDID_MAX_MODES);
  Bad += (LinkMaxForCap == 600000u) ? 0u : 1u;
  Bad += (NewP1[0].HDisplay == OldP1[0].HDisplay) ? 0u : 1u;
  Check(N == 8u && LinkMaxForCap == 600000u, "pixio port1 @297000: link max %u khz, %u mode(s) after the new entry "
        "filter (old entry gave 8)", LinkMaxForCap, N);
  for (I = 0u; I < 8u; I++) {
    if (NewP1[I].ClockKhz != OldP1[I].ClockKhz || NewP1[I].HDisplay != OldP1[I].HDisplay ||
        NewP1[I].VDisplay != OldP1[I].VDisplay || NewP1[I].HTotal != OldP1[I].HTotal ||
        NewP1[I].VTotal != OldP1[I].VTotal || NewP1[I].Vic != OldP1[I].Vic || NewP1[I].Preferred != OldP1[I].Preferred) {
      Bad++;
    }
  }
  Check(Bad == 0u, "pixio port1 table at switch 297000 is row-by-row identical to the old entry (violations %u)", Bad);

  // ---- Linkr 的第二个口：旧入口 vs 新入口@297000 逐条相同 ----
  Bad = 0u;
  Count = 0u;
  (void)EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  N = RkgDispCalcPort1Modes(Parsed, PllOk, Count, &Fallback, OldP1, RKG_DISP_EDID_MAX_MODES);
  Count = 0u;
  (void)RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  LinkMaxForCap = Info.LinkMaxKhz;
  N = RkgDispCalcPort1Modes(Parsed, PllOk, Count, &Fallback, NewP1, RKG_DISP_EDID_MAX_MODES);
  Check(N == 11u && LinkMaxForCap == 340000u, "linkr port1 @297000: link max %u khz (no forum block), %u mode(s) "
        "after the new entry filter (old entry gave 11)", LinkMaxForCap, N);
  for (I = 0u; I < 11u; I++) {
    if (NewP1[I].ClockKhz != OldP1[I].ClockKhz || NewP1[I].HDisplay != OldP1[I].HDisplay ||
        NewP1[I].VDisplay != OldP1[I].VDisplay || NewP1[I].HTotal != OldP1[I].HTotal ||
        NewP1[I].VTotal != OldP1[I].VTotal || NewP1[I].Vic != OldP1[I].Vic || NewP1[I].Preferred != OldP1[I].Preferred) {
      Bad++;
    }
  }
  Check(Bad == 0u, "linkr port1 table at switch 297000 is row-by-row identical to the old entry (violations %u)", Bad);

  // ---- 第一个口：Linkr 与 Pixio 两份，旧入口 vs 新入口@297000 逐条相同（两份都在 297 000 kHz 以内）----
  Bad = 0u;
  Count = 0u;
  (void)EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  N = RkgDispCalcPort0Table(Parsed, PllOk, Count, NULL, OldP0, RKG_DISP_EDID_MAX_MODES);
  Count = 0u;
  (void)RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  N = RkgDispCalcPort0Table(Parsed, PllOk, Count, NULL, NewP0, RKG_DISP_EDID_MAX_MODES);
  if (N != 11u) {
    Bad++;
  }
  for (I = 0u; I < N; I++) {
    if (NewP0[I].ClockKhz != OldP0[I].ClockKhz || NewP0[I].HDisplay != OldP0[I].HDisplay ||
        NewP0[I].VDisplay != OldP0[I].VDisplay || NewP0[I].HTotal != OldP0[I].HTotal ||
        NewP0[I].VTotal != OldP0[I].VTotal || NewP0[I].Vic != OldP0[I].Vic) {
      Bad++;
    }
  }
  Count = 0u;
  (void)EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  N = RkgDispCalcPort0Table(Parsed, PllOk, Count, NULL, OldP0, RKG_DISP_EDID_MAX_MODES);
  Count = 0u;
  (void)RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  N = RkgDispCalcPort0Table(Parsed, PllOk, Count, NULL, NewP0, RKG_DISP_EDID_MAX_MODES);
  if (N != 8u) {
    Bad++;
  }
  for (I = 0u; I < N; I++) {
    if (NewP0[I].ClockKhz != OldP0[I].ClockKhz || NewP0[I].HDisplay != OldP0[I].HDisplay ||
        NewP0[I].VDisplay != OldP0[I].VDisplay || NewP0[I].Vic != OldP0[I].Vic) {
      Bad++;
    }
  }
  Check(Bad == 0u, "port0 tables (linkr 11, pixio 8) at switch 297000 are row-by-row identical to the old entry "
        "(violations %u)", Bad);

  // ---- 接线的效果：缺省开关 600000 时 Pixio 的第二个口出现 4K60（594000），Linkr 仍受 340000 上限 ----
  Bad = 0u;
  Count = 0u;
  Lim.MaxClockKhz = 600000u;               // min(600000, 600000) = 600000
  (void)RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  N = RkgDispCalcPort1Modes(Parsed, PllOk, Count, &Fallback, DefP1, RKG_DISP_EDID_MAX_MODES);
  Has4k60 = 0u;
  MaxClock = 0u;
  for (I = 0u; I < N; I++) {
    if (DefP1[I].ClockKhz > MaxClock) {
      MaxClock = DefP1[I].ClockKhz;
    }
    if (DefP1[I].HDisplay == 3840u && DefP1[I].VDisplay == 2160u && DefP1[I].ClockKhz == 594000u) {
      Has4k60 = 1u;
    }
  }
  // 首选 4K60 排第一（Pixio 的 EDID 首选就是 3840x2160@60）。
  Check(Has4k60 == 1u && N > 8u && DefP1[0].ClockKhz == 594000u, "pixio port1 at the default switch 600000: the "
        "4K60 (594000 khz) mode is now reported and first, %u mode(s), top clock %u khz", N, MaxClock);
  // 4K60 这条要扰码：字符率 594000 > 340000，Pixio 声明 SCDC，计划放行且 Scramble = 1。
  Bad += (RkgDispCalcLinkPlan(594000u, 8u, 1u, 600000u, 1u, 600000u, &Plan) == RKG_DISP_LINK_PLAN_OK &&
          Plan.Scramble == 1u && Plan.Lane140 == 1u && Plan.CharRateKhz == 594000u) ? 0u : 1u;
  // Linkr 那份缺省开关下最高仍是 148500（受 340000 链路上限，没有论坛块给 SCDC）。
  (void)RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count);
  for (I = 0u; I < Count; I++) {
    RKG_DISP_PHY_ROPLL C;
    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
  }
  N = RkgDispCalcPort1Modes(Parsed, PllOk, Count, &Fallback, NewP1, RKG_DISP_EDID_MAX_MODES);
  MaxClock = 0u;
  for (I = 0u; I < N; I++) {
    if (NewP1[I].ClockKhz > MaxClock) {
      MaxClock = NewP1[I].ClockKhz;
    }
  }
  Bad += (Info.LinkMaxKhz == 340000u && MaxClock <= 148500u) ? 0u : 1u;
  // 开关按像素口径原样传进计划：594000 模式在开关 297000 时被拒（高于开关），不改单位。
  Bad += (RkgDispCalcLinkPlan(594000u, 8u, 1u, 600000u, 1u, 297000u, &Plan) == RKG_DISP_LINK_PLAN_SWITCH) ? 0u : 1u;
  Check(Bad == 0u, "wiring effect + switch units: 4K60 scrambles at default, linkr stays 340000 cap, and the switch "
        "rejects 594000 by pixel clock (violations %u)", Bad);
}

// D62：热插拔线程每秒守护第二个口 SCDC 的一步（纯函数 RkgDispCalcScdcWatchStep）逐项核对。
// 覆盖：扰码状态（关/开/未知/三档之外）× 是否在出图 × 显示器关没关 ×
// 健康判定 × 连续次数 五格全覆盖，期望全是钉字面量。图例（动作见 dispout_hpd.h 的 RKG_DISP_WATCH_*）：
//   0 = 跳过：不守护，控制器、PHY 与显示器的 SCDC 一个偏移都不碰，连续次数清零
//   1 = 只读：读 0x20、0x21、0x40 并判健康，不写
//   2 = 重写：只重写显示器的两位（RkgDispHdmiQpScdcRestore，动哪几步仍由 RkgDispCalcLinkSteps 受理）
// Health 那一格填 RkgDispCalcScdcHealth 的结果（0 好 / 1 配置位丢了 / 2 没在解扰码 / 3 通道没锁 / 4 三档之外），
// 健康判定本身在 D58 已按三个读数核过 14 组，本组不重判一遍（不留第二套判定），只把结果喂进这一步。
typedef struct _HOST_WATCH_CELL {
  uint32_t State;       // 0 关 / 1 开 / 2 未知 / 3 三档之外
  uint32_t Lit;         // 是否在出图（Disp->Port1.Port1AppliedValid）
  uint32_t PowerOff;    // 显示器是否被系统关着（Disp->Mon.PortPowerOff[1]）
  uint32_t Health;      // 健康判定结果（4 = 表之外的取值）
  uint32_t Streak;      // 进函数时这一段已经连了几拍异常
  uint32_t WantStep;    // 期望动作
  uint32_t WantStreak;  // 期望新的连续次数
} HOST_WATCH_CELL;

static const HOST_WATCH_CELL kWatchCells[] = {
  // ---- 状态"关"：四格门判全不满足，20 格逐格都是跳过、次数清零 ----
  { 0u, 0u, 0u, 0u, 0u, 0u, 0u }, { 0u, 0u, 0u, 1u, 0u, 0u, 0u }, { 0u, 0u, 0u, 2u, 0u, 0u, 0u },
  { 0u, 0u, 0u, 3u, 0u, 0u, 0u }, { 0u, 0u, 0u, 4u, 0u, 0u, 0u }, { 0u, 0u, 1u, 0u, 0u, 0u, 0u },
  { 0u, 0u, 1u, 1u, 0u, 0u, 0u }, { 0u, 0u, 1u, 2u, 0u, 0u, 0u }, { 0u, 0u, 1u, 3u, 0u, 0u, 0u },
  { 0u, 0u, 1u, 4u, 0u, 0u, 0u }, { 0u, 1u, 0u, 0u, 0u, 0u, 0u }, { 0u, 1u, 0u, 1u, 0u, 0u, 0u },
  { 0u, 1u, 0u, 2u, 0u, 0u, 0u }, { 0u, 1u, 0u, 3u, 0u, 0u, 0u }, { 0u, 1u, 0u, 4u, 0u, 0u, 0u },
  { 0u, 1u, 1u, 0u, 0u, 0u, 0u }, { 0u, 1u, 1u, 1u, 0u, 0u, 0u }, { 0u, 1u, 1u, 2u, 0u, 0u, 0u },
  { 0u, 1u, 1u, 3u, 0u, 0u, 0u }, { 0u, 1u, 1u, 4u, 0u, 0u, 0u },
  // ---- 状态"开"：只有"在出图 + 没关显示器"的四格按健康判定走，其余 16 格跳过 ----
  { 1u, 0u, 0u, 0u, 0u, 0u, 0u }, { 1u, 0u, 0u, 1u, 0u, 0u, 0u }, { 1u, 0u, 0u, 2u, 0u, 0u, 0u },
  { 1u, 0u, 0u, 3u, 0u, 0u, 0u }, { 1u, 0u, 0u, 4u, 0u, 0u, 0u }, { 1u, 0u, 1u, 0u, 0u, 0u, 0u },
  { 1u, 0u, 1u, 1u, 0u, 0u, 0u }, { 1u, 0u, 1u, 2u, 0u, 0u, 0u }, { 1u, 0u, 1u, 3u, 0u, 0u, 0u },
  { 1u, 0u, 1u, 4u, 0u, 0u, 0u }, { 1u, 1u, 0u, 0u, 0u, 1u, 0u }, { 1u, 1u, 0u, 1u, 0u, 2u, 1u },
  { 1u, 1u, 0u, 2u, 0u, 2u, 1u }, { 1u, 1u, 0u, 3u, 0u, 1u, 1u }, { 1u, 1u, 0u, 4u, 0u, 1u, 1u },
  { 1u, 1u, 1u, 0u, 0u, 0u, 0u }, { 1u, 1u, 1u, 1u, 0u, 0u, 0u }, { 1u, 1u, 1u, 2u, 0u, 0u, 0u },
  { 1u, 1u, 1u, 3u, 0u, 0u, 0u }, { 1u, 1u, 1u, 4u, 0u, 0u, 0u },
  // ---- 状态"未知"（第一个口那一档）：守护不读也不写，20 格全跳过 ----
  { 2u, 0u, 0u, 0u, 0u, 0u, 0u }, { 2u, 0u, 0u, 1u, 0u, 0u, 0u }, { 2u, 0u, 0u, 2u, 0u, 0u, 0u },
  { 2u, 0u, 0u, 3u, 0u, 0u, 0u }, { 2u, 0u, 0u, 4u, 0u, 0u, 0u }, { 2u, 0u, 1u, 0u, 0u, 0u, 0u },
  { 2u, 0u, 1u, 1u, 0u, 0u, 0u }, { 2u, 0u, 1u, 2u, 0u, 0u, 0u }, { 2u, 0u, 1u, 3u, 0u, 0u, 0u },
  { 2u, 0u, 1u, 4u, 0u, 0u, 0u }, { 2u, 1u, 0u, 0u, 0u, 0u, 0u }, { 2u, 1u, 0u, 1u, 0u, 0u, 0u },
  { 2u, 1u, 0u, 2u, 0u, 0u, 0u }, { 2u, 1u, 0u, 3u, 0u, 0u, 0u }, { 2u, 1u, 0u, 4u, 0u, 0u, 0u },
  { 2u, 1u, 1u, 0u, 0u, 0u, 0u }, { 2u, 1u, 1u, 1u, 0u, 0u, 0u }, { 2u, 1u, 1u, 2u, 0u, 0u, 0u },
  { 2u, 1u, 1u, 3u, 0u, 0u, 0u }, { 2u, 1u, 1u, 4u, 0u, 0u, 0u },
  // ---- 三档之外的状态取值：按"未知"同一档处理，20 格全跳过 ----
  { 3u, 0u, 0u, 0u, 0u, 0u, 0u }, { 3u, 0u, 0u, 1u, 0u, 0u, 0u }, { 3u, 0u, 0u, 2u, 0u, 0u, 0u },
  { 3u, 0u, 0u, 3u, 0u, 0u, 0u }, { 3u, 0u, 0u, 4u, 0u, 0u, 0u }, { 3u, 0u, 1u, 0u, 0u, 0u, 0u },
  { 3u, 0u, 1u, 1u, 0u, 0u, 0u }, { 3u, 0u, 1u, 2u, 0u, 0u, 0u }, { 3u, 0u, 1u, 3u, 0u, 0u, 0u },
  { 3u, 0u, 1u, 4u, 0u, 0u, 0u }, { 3u, 1u, 0u, 0u, 0u, 0u, 0u }, { 3u, 1u, 0u, 1u, 0u, 0u, 0u },
  { 3u, 1u, 0u, 2u, 0u, 0u, 0u }, { 3u, 1u, 0u, 3u, 0u, 0u, 0u }, { 3u, 1u, 0u, 4u, 0u, 0u, 0u },
  { 3u, 1u, 1u, 0u, 0u, 0u, 0u }, { 3u, 1u, 1u, 1u, 0u, 0u, 0u }, { 3u, 1u, 1u, 2u, 0u, 0u, 0u },
  { 3u, 1u, 1u, 3u, 0u, 0u, 0u }, { 3u, 1u, 1u, 4u, 0u, 0u, 0u },
};

// 上面那张表没有填到的五格 Health（NO_READ、READ_FAIL、CLOCK_OFF、READ_INVALID、HPD_LOW）与"连续次数不为 0"的
// 每一档，共 27 行。前 13 行的门判都放过（开 + 在出图 + 没关显示器），接着 6 行专核门判没过时把 5 拍异常清零，
// 再 4 行是时钟关着与读数不合规范两格（连续次数 40 与 84 取自板上那段守护：restores 84 → 100、streak 40），
// 最后 4 行是读的时候 HPD 低那一格。
static const HOST_WATCH_CELL kWatchMore[] = {
  // 读之前那一问：门判过了就去读，连续次数不动
  { 1u, 1u, 0u, 0xFFu, 0u, 1u, 0u },   { 1u, 1u, 0u, 0xFFu, 3u, 1u, 3u },
  // 三项读数没读全：只读、不写，连续次数加 1
  { 1u, 1u, 0u, 0xFEu, 0u, 1u, 1u },   { 1u, 1u, 0u, 0xFEu, 4u, 1u, 5u },
  // 未定义的健康取值（表之外的 7）：判不出就不动笔，只读加计数
  { 1u, 1u, 0u, 7u, 0u, 1u, 1u },      { 1u, 1u, 0u, 7u, 9u, 1u, 10u },
  // 异常连着来：重写的那两档每拍都加 1，通道没锁也是异常但不重写
  { 1u, 1u, 0u, 1u, 1u, 2u, 2u },      { 1u, 1u, 0u, 1u, 2u, 2u, 3u },   { 1u, 1u, 0u, 1u, 100u, 2u, 101u },
  { 1u, 1u, 0u, 2u, 5u, 2u, 6u },      { 1u, 1u, 0u, 3u, 7u, 1u, 8u },
  // 健康那一拍把次数清零：调用方拿清零前后的值决定写不写"恢复正常"那一行
  { 1u, 1u, 0u, 0u, 5u, 1u, 0u },      { 1u, 1u, 0u, 0u, 1u, 1u, 0u },
  // 门判的每一档都清零（带着 5 拍异常进来也一样），这样换显示器或关显示器之后算新的一段
  { 0u, 1u, 0u, 1u, 5u, 0u, 0u },      { 2u, 1u, 0u, 1u, 5u, 0u, 0u },   { 3u, 1u, 0u, 1u, 5u, 0u, 0u },
  { 1u, 0u, 0u, 1u, 5u, 0u, 0u },      { 1u, 1u, 1u, 1u, 5u, 0u, 0u },   { 1u, 1u, 1u, 3u, 5u, 0u, 0u },
  // 本口时钟关着（0xFD，恢复途中）与门判同一档，跳过、清零；读数不合规范（0xFC）只读、加 1，
  // 绝不重写——板上旧字节 0x90、0x4f 被当成配置位时，守护每秒重写一次
  { 1u, 1u, 0u, 0xFDu, 0u, 0u, 0u },   { 1u, 1u, 0u, 0xFDu, 40u, 0u, 0u },
  { 1u, 1u, 0u, 0xFCu, 0u, 1u, 1u },   { 1u, 1u, 0u, 0xFCu, 84u, 1u, 85u },
  // 读的时候 HPD 低（0xFB）：这一拍没读到显示器，只读、不写，连续次数不变（0 仍是 0，开发板实测的 1 仍是 1）；
  // 门判没过时（显示器关着、没在出图）与别的取值一样跳过、清零
  { 1u, 1u, 0u, 0xFBu, 0u, 1u, 0u },   { 1u, 1u, 0u, 0xFBu, 1u, 1u, 1u },
  { 1u, 1u, 1u, 0xFBu, 5u, 0u, 0u },   { 1u, 0u, 0u, 0xFBu, 5u, 0u, 0u },
};

void
TestScdcWatch (void)
{
  // 高码率点亮时应有的一组取值（按 EDK2 头的位定义）与它的四种退化：0x20 清零、0x21 清零、0x40 少一位、三项全 0。
  // 4K60 的 0x20、0x21、0x40 取值按 EDK2 DwHdmiQpLib.h 的位定义构造。
  static const uint32_t kWatchReads[][3] = {
    { 0x03u, 0x01u, 0x0Fu }, { 0x00u, 0x01u, 0x0Fu }, { 0x03u, 0x00u, 0x0Fu },
    { 0x03u, 0x01u, 0x07u }, { 0x00u, 0x00u, 0x00u },
  };
  static const uint32_t kWatchReadStep[] = { 1u, 2u, 2u, 1u, 2u };   // 只读、重写、重写、只读、重写
  // 一段连续的拍子（板上判据里"显示器重新上电 → 守护重写 → 恢复"那一条路）：好、掉配置、又掉、读不到、
  // 通道没锁、恢复、下一拍的读之前那一问。
  static const uint32_t kWatchBeats[] = { 0u, 1u, 1u, 0xFEu, 3u, 0u, 0xFFu };
  static const uint32_t kWatchBeatStep[] = { 1u, 2u, 2u, 1u, 1u, 1u, 1u };
  static const uint32_t kWatchBeatStreak[] = { 0u, 1u, 2u, 3u, 4u, 0u, 0u };
  uint32_t              Row;
  uint32_t              Got;
  uint32_t              Next;
  uint32_t              Streak;
  uint32_t              Bad;
  uint32_t              BadGate;
  uint32_t              BadRewrite;
  uint32_t              BadRange;
  uint32_t              RewriteOn;

  Section("DSP-HDMI-H20 scdc watch step");

  // ---- 80 格逐项钉住：状态 × 是否在出图 × 显示器关没关 × 健康判定 × 连续次数（这一张表里都是 0）----
  Bad = 0u;
  BadGate = 0u;
  BadRewrite = 0u;
  BadRange = 0u;
  RewriteOn = 0u;
  for (Row = 0u; Row < (uint32_t)(sizeof(kWatchCells) / sizeof(kWatchCells[0])); Row++) {
    const HOST_WATCH_CELL *C = &kWatchCells[Row];

    Next = 0xAAAAAAAAu;                                  // 出参先填上哨兵值：没写或写错都看得见
    Got = RkgDispCalcScdcWatchStep(C->State, C->Lit, C->PowerOff, C->Health, 0u, C->Streak, &Next);
    Check(Got == C->WantStep && Next == C->WantStreak,
          "cell %u: state %u, lit %u, power off %u, health %u, streak %u -> step %u streak %u (want %u streak %u)",
          Row, C->State, C->Lit, C->PowerOff, C->Health, C->Streak, Got, Next, C->WantStep, C->WantStreak);
    if (Got != C->WantStep || Next != C->WantStreak) {
      Bad++;
    }
    if (Got >= RKG_DISP_WATCH_COUNT) {
      BadRange++;
    }
    // 不守护的每一格：状态不是"开"、没在出图或显示器关着。这三格之外才可能读或写。
    if (C->State != 1u || C->Lit == 0u || C->PowerOff != 0u) {
      if (Got != RKG_DISP_WATCH_SKIP || Next != 0u) {
        BadGate++;
      }
    }
    // 重写只在"配置位丢了"与"没在解扰码"两档出现；通道没锁与健康都不写。
    if (Got == RKG_DISP_WATCH_REWRITE) {
      RewriteOn++;
      if (C->Health != RKG_DISP_SCDC_HEALTH_CFG_LOST && C->Health != RKG_DISP_SCDC_HEALTH_NOT_SCRAMB) {
        BadRewrite++;
      }
    } else if (C->State == 1u && C->Lit == 1u && C->PowerOff == 0u &&
               (C->Health == RKG_DISP_SCDC_HEALTH_CFG_LOST || C->Health == RKG_DISP_SCDC_HEALTH_NOT_SCRAMB)) {
      BadRewrite++;
    }
  }
  Check(Bad == 0u, "80 cells (state x lit x power off x health x streak) match the pinned step and streak "
        "(violations %u)", Bad);
  Check(BadGate == 0u, "every cell that is not scrambling / not lit / display off skips and clears the streak "
        "(violations %u)", BadGate);
  Check(RewriteOn == 2u && BadRewrite == 0u, "rewrite is offered for the two lost-config health codes only, 2 of the "
        "80 cells (count %u, violations %u)", RewriteOn, BadRewrite);
  Check(BadRange == 0u, "the returned action is always inside skip / read / rewrite (violations %u)", BadRange);

  // ---- 表里没填到的两格 Health 与非 0 的连续次数 ----
  Bad = 0u;
  for (Row = 0u; Row < (uint32_t)(sizeof(kWatchMore) / sizeof(kWatchMore[0])); Row++) {
    const HOST_WATCH_CELL *C = &kWatchMore[Row];

    Next = 0xAAAAAAAAu;
    Got = RkgDispCalcScdcWatchStep(C->State, C->Lit, C->PowerOff, C->Health, 0u, C->Streak, &Next);
    Check(Got == C->WantStep && Next == C->WantStreak, "extra %u: state %u, lit %u, power off %u, health 0x%02x, "
          "streak %u -> step %u streak %u (want %u streak %u)", Row, C->State, C->Lit, C->PowerOff, C->Health,
          C->Streak, Got, Next, C->WantStep, C->WantStreak);
    if (Got != C->WantStep || Next != C->WantStreak) {
      Bad++;
    }
  }
  Check(Bad == 0u, "the not-yet-read and not-readable healths and the non-zero streaks match the pinned values "
        "(violations %u)", Bad);

  // ---- 真实输入：三个读数先按 RkgDispCalcScdcHealth 判，再喂进这一步（不自己另判一遍位）----
  Bad = 0u;
  for (Row = 0u; Row < (uint32_t)(sizeof(kWatchReads) / sizeof(kWatchReads[0])); Row++) {
    uint32_t Health = RkgDispCalcScdcHealth(kWatchReads[Row][0], kWatchReads[Row][1], kWatchReads[Row][2]);

    Next = 0u;
    Got = RkgDispCalcScdcWatchStep(1u, 1u, 0u, Health, 0u, 0u, &Next);
    Check(Got == kWatchReadStep[Row], "real reading 0x20 0x%02x, 0x21 0x%02x, 0x40 0x%02x -> health %u (%s) -> step "
          "%u (want %u, streak %u)", kWatchReads[Row][0], kWatchReads[Row][1], kWatchReads[Row][2], Health,
          RkgDispCalcScdcHealthName(Health), Got, kWatchReadStep[Row], Next);
    if (Got != kWatchReadStep[Row]) {
      Bad++;
    }
  }
  Check(Bad == 0u, "the five register combinations a high-rate link should read drive the watch as pinned "
        "(violations %u)", Bad);

  // ---- 连续次数按拍走：一段异常的第一拍与恢复那一拍是日志的两个边界，中间只加计数 ----
  Streak = 0u;
  Bad = 0u;
  for (Row = 0u; Row < (uint32_t)(sizeof(kWatchBeats) / sizeof(kWatchBeats[0])); Row++) {
    Next = Streak;
    Got = RkgDispCalcScdcWatchStep(1u, 1u, 0u, kWatchBeats[Row], 0u, Streak, &Next);
    Check(Got == kWatchBeatStep[Row] && Next == kWatchBeatStreak[Row], "beat %u: health 0x%02x with streak %u -> "
          "step %u streak %u (want %u streak %u)", Row, kWatchBeats[Row], Streak, Got, Next, kWatchBeatStep[Row],
          kWatchBeatStreak[Row]);
    if (Got != kWatchBeatStep[Row] || Next != kWatchBeatStreak[Row]) {
      Bad++;
    }
    Streak = Next;
  }
  Check(Bad == 0u && Streak == 0u, "one anomaly run counts up beat by beat and the healthy beat clears it "
        "(violations %u, final streak %u)", Bad, Streak);

  // ---- 与已有判据同源：这一步给重写的每一格，重写入口的受理判据也受理；给跳过的"状态不是开"每一格也不受理 ----
  // 按状态决定动不动的地方只有 RkgDispCalcLinkSteps 那一处，本组不引入第二套判定，只核两处口径一致。
  Bad = 0u;
  for (Row = 0u; Row < (uint32_t)(sizeof(kWatchCells) / sizeof(kWatchCells[0])); Row++) {
    const HOST_WATCH_CELL *C = &kWatchCells[Row];
    uint32_t              Offered = RkgDispCalcLinkSteps(C->State, 1u, 0u, 0u) & RKG_DISP_LINK_STEP_SCDC_REWRITE;

    Next = 0u;
    Got = RkgDispCalcScdcWatchStep(C->State, C->Lit, C->PowerOff, C->Health, 0u, C->Streak, &Next);
    if (Got == RKG_DISP_WATCH_REWRITE && Offered == 0u) {
      Bad++;                                        // 这一步要重写，重写入口却会拒：两处口径分了
    }
    if (C->State != RKG_DISP_LINK_STATE_ON && (Got != RKG_DISP_WATCH_SKIP || Offered != 0u)) {
      Bad++;                                        // 状态不是"开"：既不守护，重写入口也不受理
    }
  }
  Check(Bad == 0u, "the watch never asks for a rewrite the sink-rewrite decision refuses, and a state other than "
        "on is skipped by both (violations %u)", Bad);

  // ---- 守护的节拍：每 4 次 250 ms 轮询一拍（1 s），不另起线程或定时器 ----
  Check(RKG_DISP_HPD_WATCH_TICKS == 4u && RKG_DISP_HPD_POLL_MS == 250u &&
        RKG_DISP_HPD_WATCH_PERIOD_MS == 1000u,
        "the guard runs inside the existing poll thread every %u beat(s) of %u ms = %u ms",
        (uint32_t)RKG_DISP_HPD_WATCH_TICKS, (uint32_t)RKG_DISP_HPD_POLL_MS,
        (uint32_t)RKG_DISP_HPD_WATCH_PERIOD_MS);

  // ---- 空出参也要走得通：连续次数是调用方的局部量，OutStreak 允许为空 ----
  Check(RkgDispCalcScdcWatchStep(1u, 1u, 0u, RKG_DISP_SCDC_HEALTH_CFG_LOST, 0u, 2u, NULL) == RKG_DISP_WATCH_REWRITE &&
        RkgDispCalcScdcWatchStep(0u, 1u, 0u, RKG_DISP_SCDC_HEALTH_CFG_LOST, 0u, 2u, NULL) == RKG_DISP_WATCH_SKIP,
        "a null out-streak pointer still returns the same action for rewrite and skip");

  // ---- 开发板实测的一段（Pixio 接第二个口，第一次进 4K60 扰码模式；字符率 594000 kHz、状态"开"）----
  // 四拍依次是：宽限期内读到 0x20 0x03、0x21 0x00、0x40 0x00（还没报解扰）；显示器撤销 HPD 约 758 ms，这一拍的
  // 第一笔读（偏移 0x20）落在低电平里，DDC 入口回"没接"；HPD 恢复后读到 0x20 0x00、0x21 0x01、0x40 0x4f（配置位
  // 丢了）；重写后读到 0x20 0x03、0x21 0x01、0x40 0x4f（健康）。HPD 低的一拍不算进连续次数，也不打断这一段：
  // 四拍之后的次数是 1、1、2、0，恢复那一行写的是清零前的 2。
  {
    static const uint32_t kPulseReads[][3] = {
      { 0x03u, 0x00u, 0x00u }, { 0u, 0u, 0u }, { 0x00u, 0x01u, 0x4Fu }, { 0x03u, 0x01u, 0x4Fu },
    };
    static const uint32_t kPulseHpdLow[] = { 0u, 1u, 0u, 0u };
    static const uint32_t kPulseGrace[] = { 1u, 1u, 0u, 0u };
    static const uint32_t kPulseStep[] = { RKG_DISP_WATCH_READ, RKG_DISP_WATCH_READ, RKG_DISP_WATCH_REWRITE,
                                           RKG_DISP_WATCH_READ };
    static const uint32_t kPulseStreak[] = { 1u, 1u, 2u, 0u };
    uint32_t              Before = 0u;

    Streak = 0u;
    Bad = 0u;
    for (Row = 0u; Row < 4u; Row++) {
      uint32_t Health = (kPulseHpdLow[Row] != 0u)
                          ? RKG_DISP_WATCH_HPD_LOW
                          : RkgDispCalcScdcWatchHealth(kPulseReads[Row][0], kPulseReads[Row][1], kPulseReads[Row][2]);

      Before = Streak;
      Next = 0xAAAAAAAAu;
      Got = RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, kPulseGrace[Row], Streak, &Next);
      Check(Got == kPulseStep[Row] && Next == kPulseStreak[Row], "board hpd pulse beat %u: health 0x%02x, grace %u, "
            "streak %u -> step %u streak %u (want %u streak %u)", Row, Health, kPulseGrace[Row], Streak, Got, Next,
            kPulseStep[Row], kPulseStreak[Row]);
      if (Got != kPulseStep[Row] || Next != kPulseStreak[Row]) {
        Bad++;
      }
      Streak = Next;
    }
    Check(Bad == 0u && Before == 2u && Streak == 0u, "board hpd pulse (pixio, 758 ms low after the first 4k60 light): "
          "the low beat is not counted, the lost config is rewritten on the next beat and the healthy line reports %u "
          "beat(s) (violations %u, final streak %u)", Before, Bad, Streak);
  }
  // HPD 一直低（拔线后去抖还没关输出的几拍）：每拍都只读、不写，连续次数停在原值，绝不给重写
  Streak = 0u;
  Bad = 0u;
  for (Row = 0u; Row < 8u; Row++) {
    Got = RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, RKG_DISP_WATCH_HPD_LOW, Row & 1u, Streak, &Next);
    if (Got != RKG_DISP_WATCH_READ || Next != 0u) {
      Bad++;
    }
    Streak = Next;
  }
  Check(Bad == 0u, "eight beats in a row with hpd low: never a rewrite, the streak stays 0 (violations %u)", Bad);
  // "读的时候 HPD 低"这个入参取值不与别的入参、也不与健康判定的结果相撞
  Check(RKG_DISP_WATCH_HPD_LOW != RKG_DISP_WATCH_CLOCK_OFF && RKG_DISP_WATCH_HPD_LOW != RKG_DISP_WATCH_READ_FAIL &&
        RKG_DISP_WATCH_HPD_LOW != RKG_DISP_WATCH_READ_INVALID && RKG_DISP_WATCH_HPD_LOW != RKG_DISP_WATCH_NO_READ &&
        RKG_DISP_WATCH_HPD_LOW >= RKG_DISP_SCDC_HEALTH_COUNT,
        "the hpd-low health input 0x%02x is distinct from every other input and from the health codes",
        (uint32_t)RKG_DISP_WATCH_HPD_LOW);
}

// =====================================================================================================================
// DSP-HDMI-H20 scdc grace：点亮/换模式后的 SCDC 宽限期。两个纯函数定起算与边界，
// RkgDispCalcScdcWatchStep 的 InGrace 只压住"0x21 还没报解扰"这一档；配置位丢失、通道没锁与读失败不受影响。
// 板上 4K60 点亮后约 0.7 s 的第一次守护拍仍读到 `0x21 0x00`；运行中快照读到 `0x01`，具体锁定时间未测。守护 1 s 一拍，缺省 2000 ms 要盖住两个节拍。
// 真实读数取自开发板：一次失败（0x03/0x00/0x00, char rate 594000, state on），
// 一次健康（0x03/0x01/0x4f）。
// =====================================================================================================================
void
TestScdcWatchGrace (void)
{
  const uint64_t Ms100ns = 10000u;                 // 1 ms = 10 000 × 100 ns
  const uint64_t Start = 1000000000ull;            // 任取一个非 0 的起点
  const uint32_t GraceMs = 2000u;                  // 与 RKG_DISP_DEF_SCDC_GRACE_MS 一致（dispout.h 不进主机单测）
  uint32_t       Health;
  uint32_t       Next;

  Section("DSP-HDMI-H20 scdc grace");

  // ---- 起算：状态由"开"以外进入"开"，或"开"下字符率变了，才重启窗口 ----
  Check(RkgDispCalcScdcGraceStart(RKG_DISP_LINK_STATE_ON, RKG_DISP_LINK_STATE_OFF, 594000u, 0u) == 1u &&
        RkgDispCalcScdcGraceStart(RKG_DISP_LINK_STATE_ON, RKG_DISP_LINK_STATE_UNKNOWN, 594000u, 0u) == 1u &&
        RkgDispCalcScdcGraceStart(RKG_DISP_LINK_STATE_ON, RKG_DISP_LINK_STATE_ON, 594000u, 594000u) == 0u &&
        RkgDispCalcScdcGraceStart(RKG_DISP_LINK_STATE_ON, RKG_DISP_LINK_STATE_ON, 594000u, 148500u) == 1u &&
        RkgDispCalcScdcGraceStart(RKG_DISP_LINK_STATE_OFF, RKG_DISP_LINK_STATE_ON, 594000u, 594000u) == 0u &&
        RkgDispCalcScdcGraceStart(RKG_DISP_LINK_STATE_UNKNOWN, RKG_DISP_LINK_STATE_ON, 594000u, 594000u) == 0u,
        "the grace starts on entering state on or on a char-rate change while on, not on every beat");

  // ---- 边界：0 ms / 没起过窗口 / 到点 / 时钟倒退 ----
  Check(RkgDispCalcScdcGraceActive(0u, Start, Start) == 0u &&
        RkgDispCalcScdcGraceActive(GraceMs, 0u, Start) == 0u &&
        RkgDispCalcScdcGraceActive(GraceMs, Start, Start) == 1u &&
        RkgDispCalcScdcGraceActive(GraceMs, Start, Start + (uint64_t)1999u * Ms100ns) == 1u &&
        RkgDispCalcScdcGraceActive(GraceMs, Start, Start + (uint64_t)2000u * Ms100ns) == 0u &&
        RkgDispCalcScdcGraceActive(GraceMs, Start + Ms100ns, Start) == 1u,
        "0 ms or no start is off; 1999 ms is still inside, 2000 ms is outside, a backward clock stays inside");
  Check(GraceMs == 2000u && RKG_DISP_HPD_WATCH_PERIOD_MS == 1000u,
        "default grace %u ms covers the %u ms watch beat at 0 and 1 s, the 2 s beat decides",
        (uint32_t)GraceMs, (uint32_t)RKG_DISP_HPD_WATCH_PERIOD_MS);

  // ---- 宽限期内：0x21 还没报解扰只读、连续次数照加，不重写 ----
  Health = RkgDispCalcScdcWatchHealth(0x03u, 0x00u, 0x00u);   // 板上 4K60 冷开机失败时的读数
  Next = 0xAAAAAAAAu;
  Check(Health == RKG_DISP_SCDC_HEALTH_NOT_SCRAMB &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, 1u, 4u, &Next) ==
            RKG_DISP_WATCH_READ && Next == 5u,
        "inside the grace the not-descrambling beat only reads and still counts the streak (next %u)", Next);
  // 宽限期过后同一读数照旧重写：连续次数仍加 1。
  Next = 0xAAAAAAAAu;
  Check(RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, 0u, 4u, &Next) ==
            RKG_DISP_WATCH_REWRITE && Next == 5u,
        "after the grace the same beat rewrites the sink tmds config (next %u)", Next);
  // 板上健康值：宽限期内照旧读到"好"并清零，不被宽限期误判成没解扰。
  Health = RkgDispCalcScdcWatchHealth(0x03u, 0x01u, 0x4fu);
  Next = 0xAAAAAAAAu;
  Check(Health == RKG_DISP_SCDC_HEALTH_OK &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, 1u, 7u, &Next) ==
            RKG_DISP_WATCH_READ && Next == 0u,
        "the board healthy read 0x03/0x01/0x4f is ok inside the grace and clears the streak (next %u)", Next);

  // ---- 配置位丢失与通道没锁不受宽限期影响 ----
  Health = RkgDispCalcScdcWatchHealth(0x00u, 0x01u, 0x00u);   // 0x20 的两位都丢了
  Next = 0xAAAAAAAAu;
  Check(Health == RKG_DISP_SCDC_HEALTH_CFG_LOST &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, 1u, 2u, &Next) ==
            RKG_DISP_WATCH_REWRITE && Next == 3u,
        "lost config bits rewrite even inside the grace (next %u)", Next);
  Health = RkgDispCalcScdcWatchHealth(0x01u, 0x01u, 0x4fu);   // 比率位还在、扰码位丢了，仍是配置位丢失
  Next = 0xAAAAAAAAu;
  Check(Health == RKG_DISP_SCDC_HEALTH_CFG_LOST &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, 1u, 2u, &Next) ==
            RKG_DISP_WATCH_REWRITE && Next == 3u,
        "0x20 0x01 with the ratio bit left also rewrites inside the grace (next %u)", Next);
  Health = RkgDispCalcScdcWatchHealth(0x03u, 0x01u, 0x00u);   // 通道没锁
  Next = 0xAAAAAAAAu;
  Check(Health == RKG_DISP_SCDC_HEALTH_LANES &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, 1u, 2u, &Next) ==
            RKG_DISP_WATCH_READ && Next == 3u,
        "lanes not locked still only read inside the grace (next %u)", Next);

  // ---- 开关为 0：与改前相同，第一拍没报解扰就重写 ----
  Health = RkgDispCalcScdcWatchHealth(0x03u, 0x00u, 0x00u);
  Next = 0xAAAAAAAAu;
  Check(RkgDispCalcScdcGraceActive(0u, Start, Start) == 0u &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, 0u, 0u, &Next) ==
            RKG_DISP_WATCH_REWRITE && Next == 1u,
        "ScdcGraceMs = 0 is the pre-change behavior: the first not-descrambling beat rewrites (next %u)", Next);
}

// =====================================================================================================================
// DSP-HDMI-H20 scdc fail level：DDC 失败与 SCDC 守护失败行的级别（纯函数 RkgDispCalcDdcFailLevel、RkgDispCalcScdcWatchFailLevel）。
// 真实输入（开发板实测，第一个口接 Pixio、设备重启之后）：守护的第一拍读 0x20 超时或 NACK 到顶（RETRY），状态"开"、
// 字符率 0 kHz（状态按接管快照填"开"，驱动还没设过模式）；1053 ms 之后的一拍读到 0x00/0x00/0x40 并重写；再 1033 ms 之后
// 读到 0x03/0x01/0x4f。这一拍在上一次链路设置（设备停止途中的写回）之后 1353 ms。
// =====================================================================================================================
void
TestScdcFailLevel (void)
{
  const uint64_t Ms100ns = 10000u;
  const uint64_t Start = 3247030000ull;            // 开发板那一拍的时刻 324.703 s（100 ns）
  const uint32_t GraceMs = 2000u;
  uint32_t       EntrySeen;                        // DDC 入口写过 E 的位图
  uint32_t       WatchSeen;                        // 守护写过 E 的位图
  uint32_t       InGrace;
  uint32_t       Health;
  uint32_t       Next = 0u;
  uint32_t       Why;
  uint32_t       Bad;
  uint32_t       Rewrites = 0u;
  uint32_t       Relinks = 0u;
  uint32_t       Calm = 0u;
  char           Entry;
  char           Watch;

  Section("DSP-HDMI-H20 scdc fail level");

  // ---- 调用方不接管：第一次 E，之后不写；各原因各自第一次；诊断位不改级别 ----
  EntrySeen = 0u;
  Check(RkgDispCalcDdcFailLevel(0u, 0u, RKG_DISP_DDC_FAIL_RETRY, &EntrySeen) == 'E' &&
        EntrySeen == (1u << RKG_DISP_DDC_FAIL_RETRY) &&
        RkgDispCalcDdcFailLevel(0u, 0u, RKG_DISP_DDC_FAIL_RETRY, &EntrySeen) == 0 &&
        RkgDispCalcDdcFailLevel(0u, 1u, RKG_DISP_DDC_FAIL_HPD, &EntrySeen) == 'E' &&
        RkgDispCalcDdcFailLevel(0u, 1u, RKG_DISP_DDC_FAIL_HPD, &EntrySeen) == 0,
        "without a taking-over caller the entry writes one E per reason (seen 0x%x)", EntrySeen);

  // ---- 调用方接管：每个原因都不写 E、不置位；诊断位打开时每次写 D ----
  EntrySeen = 0u;
  Bad = 0u;
  for (Why = 0u; Why <= RKG_DISP_DDC_FAIL_COUNT; Why++) {
    if (RkgDispCalcDdcFailLevel(1u, 0u, Why, &EntrySeen) != 0 ||
        RkgDispCalcDdcFailLevel(1u, 1u, Why, &EntrySeen) != 'D' ||
        RkgDispCalcDdcFailLevel(1u, 1u, Why, &EntrySeen) != 'D') {
      Bad++;
    }
  }
  Check(Bad == 0u && EntrySeen == 0u, "with a taking-over caller the entry never writes E and never marks the reason as "
        "written (violations %u, seen 0x%x)", Bad, EntrySeen);

  // ---- 守护的失败（写了 W 或 E）不吃掉点亮、换模式、诊断查询的第一条 E；反过来也一样 ----
  EntrySeen = 0u;
  WatchSeen = 0u;
  Entry = RkgDispCalcDdcFailLevel(1u, 0u, RKG_DISP_DDC_FAIL_RETRY, &EntrySeen);
  Watch = RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, 1u, &WatchSeen);
  Check(Entry == 0 && Watch == 'W' && RkgDispCalcDdcFailLevel(0u, 0u, RKG_DISP_DDC_FAIL_RETRY, &EntrySeen) == 'E',
        "after a watch failure inside the grace, a mode set that fails with the same reason still gets its E");
  EntrySeen = 0u;
  WatchSeen = 0u;
  Entry = RkgDispCalcDdcFailLevel(1u, 0u, RKG_DISP_DDC_FAIL_RETRY, &EntrySeen);
  Watch = RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, 0u, &WatchSeen);
  Check(Entry == 0 && Watch == 'E' && RkgDispCalcDdcFailLevel(0u, 0u, RKG_DISP_DDC_FAIL_RETRY, &EntrySeen) == 'E' &&
        RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, 0u, &WatchSeen) == 'W',
        "after the watch wrote its own E, a mode set that fails with the same reason still gets its E");
  EntrySeen = 0u;
  WatchSeen = 0u;
  Check(RkgDispCalcDdcFailLevel(0u, 0u, RKG_DISP_DDC_FAIL_RETRY, &EntrySeen) == 'E' &&
        RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, 0u, &WatchSeen) == 'E',
        "after a mode set wrote its E, the watch still writes its first E outside the grace");

  // ---- 守护：宽限期内外 ----
  WatchSeen = 0u;
  InGrace = RkgDispCalcScdcGraceActive(GraceMs, Start, Start + (uint64_t)1350u * Ms100ns);
  Check(InGrace == 1u && RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, InGrace, &WatchSeen) == 'W' &&
        RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_BUDGET, InGrace, &WatchSeen) == 'W' && WatchSeen == 0u,
        "1350 ms into a 2000 ms grace the watch writes W and marks nothing (seen 0x%x)", WatchSeen);
  InGrace = RkgDispCalcScdcGraceActive(GraceMs, Start, Start + (uint64_t)2500u * Ms100ns);
  Check(InGrace == 0u && RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, InGrace, &WatchSeen) == 'E' &&
        RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, InGrace, &WatchSeen) == 'W' &&
        RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_BUDGET, InGrace, &WatchSeen) == 'E' &&
        RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_BUDGET, InGrace, &WatchSeen) == 'W',
        "2500 ms after the mode set each reason gets one E, then W (seen 0x%x)", WatchSeen);
  WatchSeen = 0u;
  InGrace = RkgDispCalcScdcGraceActive(0u, Start, Start);
  Check(InGrace == 0u && RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, InGrace, &WatchSeen) == 'E',
        "ScdcGraceMs = 0: no grace, the first failed read gets its E");

  // ---- 守护：每一种原因在宽限期外的级别；时钟关着、HPD 低与不是 DDC 给的失败恒 W，重复也是 W ----
  Bad = 0u;
  for (Why = 0u; Why < RKG_DISP_DDC_FAIL_COUNT; Why++) {
    char Want = (Why == RKG_DISP_DDC_FAIL_CMU || Why == RKG_DISP_DDC_FAIL_HPD) ? 'W' : 'E';

    WatchSeen = 0u;
    if (RkgDispCalcScdcWatchFailLevel(Why, 0u, &WatchSeen) != Want ||
        WatchSeen != ((Want == 'E') ? (1u << Why) : 0u) ||
        RkgDispCalcScdcWatchFailLevel(Why, 0u, &WatchSeen) != 'W' ||
        RkgDispCalcScdcWatchFailLevel(Why, 1u, &WatchSeen) != 'W') {
      Bad++;
    }
  }
  WatchSeen = 0u;
  Check(Bad == 0u && RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_NONE, 0u, &WatchSeen) == 'W' &&
        RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_COUNT, 0u, &WatchSeen) == 'W' && WatchSeen == 0u &&
        RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, 0u, NULL) == 'W',
        "clocks off, hpd low, no ddc failure and undefined reasons stay W outside the grace (violations %u)", Bad);
  EntrySeen = 0u;
  Check(RkgDispCalcDdcFailLevel(0u, 0u, RKG_DISP_DDC_FAIL_NONE, &EntrySeen) == 0 &&
        RkgDispCalcDdcFailLevel(0u, 0u, RKG_DISP_DDC_FAIL_COUNT, &EntrySeen) == 0 && EntrySeen == 0u &&
        RkgDispCalcDdcFailLevel(0u, 0u, RKG_DISP_DDC_FAIL_RETRY, NULL) == 0,
        "the entry writes nothing for undefined reasons or a missing bitmap");

  // ---- 失败细节的初值：有定义，不会被读成"时钟关着"（归类 0） ----
  {
    RKG_DISP_DDC_FAILINFO Info;

    memset(&Info, 0xAA, sizeof(Info));
    RkgDispDdcFailInfoInit(&Info, RKG_DISP_SCDC_TMDS_CONFIG, 1u);
    Check(Info.Why == RKG_DISP_DDC_FAIL_NONE && Info.Why != RKG_DISP_DDC_FAIL_CMU && Info.Reason != NULL &&
          Info.Reg == RKG_DISP_SCDC_TMDS_CONFIG && Info.Val == 1u && Info.Timeouts == 0u && Info.Nacks == 0u,
          "the failure detail starts as \"no ddc failure\" with every field set");
  }

  // ---- 空参数：Info 非空时写出参数不合格与具体原因，调用方不会把它读成"没有 DDC 失败"；Info 为空时一个字段都不写 ----
  {
    RKG_DISP_DDC_FAILINFO Info;
    int                   Obj = 0;                  // 只取地址：非空的指针参数不需要真对象
    uint32_t              Param;

    memset(&Info, 0xAA, sizeof(Info));
    RkgDispDdcFailInfoInit(&Info, RKG_DISP_SCDC_TMDS_CONFIG, 1u);
    Param = RkgDispDdcFailInfoParam(&Info, NULL, &Obj, 1u);
    Check(Param == RKG_DISP_DDC_FAIL_PARAM && Info.Why == RKG_DISP_DDC_FAIL_PARAM && Info.Reason != NULL &&
          strcmp(Info.Reason, "the display context is null (parameter disp, value null)") == 0 &&
          Info.Reg == RKG_DISP_SCDC_TMDS_CONFIG && Info.Val == 1u && Info.Timeouts == 0u && Info.Nacks == 0u,
          "a null disp is a parameter failure with its reason in the caller's detail (why 0x%x)", Info.Why);

    memset(&Info, 0xAA, sizeof(Info));
    RkgDispDdcFailInfoInit(&Info, 0x50u, 6u);       // 现场读 0x50～0x55 的六个字节
    Param = RkgDispDdcFailInfoParam(&Info, &Obj, NULL, 1u);
    Check(Param == RKG_DISP_DDC_FAIL_PARAM && Info.Why == RKG_DISP_DDC_FAIL_PARAM && Info.Reason != NULL &&
          strcmp(Info.Reason, "the read buffer is null (parameter buf, value null)") == 0 &&
          Info.Reg == 0x50u && Info.Val == 6u && Info.Timeouts == 0u && Info.Nacks == 0u,
          "a null read buffer is a parameter failure with its reason (offset 0x%x count 0x%x)", Info.Reg, Info.Val);

    // 写入口不查字节缓冲：Disp 非空、Buf 为空时参数合格，一个字段都不改写
    memset(&Info, 0xAA, sizeof(Info));
    RkgDispDdcFailInfoInit(&Info, RKG_DISP_SCDC_TMDS_CONFIG, 0x03u);
    Param = RkgDispDdcFailInfoParam(&Info, &Obj, NULL, 0u);
    Check(Param == RKG_DISP_DDC_FAIL_NONE && Info.Why == RKG_DISP_DDC_FAIL_NONE && Info.Reason != NULL &&
          strcmp(Info.Reason, "no ddc failure") == 0 && Info.Reg == RKG_DISP_SCDC_TMDS_CONFIG && Info.Val == 0x03u,
          "the write entry passes with a null buffer and leaves the detail as \"no ddc failure\"");

    // 写入口的 Disp 为空：与读入口同样带出原因
    memset(&Info, 0xAA, sizeof(Info));
    RkgDispDdcFailInfoInit(&Info, RKG_DISP_SCDC_TMDS_CONFIG, 0x03u);
    Param = RkgDispDdcFailInfoParam(&Info, NULL, NULL, 0u);
    Check(Param == RKG_DISP_DDC_FAIL_PARAM && Info.Why == RKG_DISP_DDC_FAIL_PARAM && Info.Reason != NULL &&
          strcmp(Info.Reason, "the display context is null (parameter disp, value null)") == 0 &&
          Info.Reg == RKG_DISP_SCDC_TMDS_CONFIG && Info.Val == 0x03u,
          "the write entry with a null disp carries the same parameter reason (value 0x%x)", Info.Val);

    // 参数合格：回 NONE 且不改写；Info 为空时一个字段都不写（不接管的调用方与改前相同）
    memset(&Info, 0xAA, sizeof(Info));
    RkgDispDdcFailInfoInit(&Info, RKG_DISP_SCDC_TMDS_CONFIG, 1u);
    Param = RkgDispDdcFailInfoParam(&Info, &Obj, &Obj, 1u);
    Check(Param == RKG_DISP_DDC_FAIL_NONE && Info.Why == RKG_DISP_DDC_FAIL_NONE &&
          RkgDispDdcFailInfoParam(NULL, NULL, NULL, 1u) == RKG_DISP_DDC_FAIL_PARAM &&
          RkgDispDdcFailInfoParam(NULL, &Obj, &Obj, 1u) == RKG_DISP_DDC_FAIL_NONE,
          "a good parameter pair returns NONE, and a missing detail cannot be written to");
  }

  // ---- 重写入口自己的两条防御：端口号不是显示口、扰码状态不是"开"。这两条不经过 DDC 入口，*Info 不写就会留着
  //      "没有 DDC 失败"，守护的行会说 "no ddc failure"。端口号取开发板上在用的 0、1 与不是显示口的 2 及以上；
  //      扰码状态取三档与三档之外的值（RKG_DISP_LINK_STATE_COUNT 是单测喂"未定义"取值的那一档） ----
  {
    RKG_DISP_DDC_FAILINFO Info;
    uint32_t              WhyOut;

    memset(&Info, 0xAA, sizeof(Info));
    RkgDispDdcFailInfoInit(&Info, RKG_DISP_SCDC_TMDS_CONFIG, 0u);
    WhyOut = RkgDispDdcFailInfoRestorePort(&Info, RKG_DISP_PORT0);
    Check(WhyOut == RKG_DISP_DDC_FAIL_NONE && Info.Why == RKG_DISP_DDC_FAIL_NONE &&
          strcmp(Info.Reason, "no ddc failure") == 0,
          "port 0 (the Pixio port) is a display port: the detail stays as \"no ddc failure\"");
    WhyOut = RkgDispDdcFailInfoRestorePort(&Info, RKG_DISP_PORT1);
    Check(WhyOut == RKG_DISP_DDC_FAIL_NONE && Info.Why == RKG_DISP_DDC_FAIL_NONE &&
          strcmp(Info.Reason, "no ddc failure") == 0,
          "port 1 (the Linkr port) is a display port: the detail stays as \"no ddc failure\"");
    WhyOut = RkgDispDdcFailInfoRestorePort(&Info, RKG_DISP_PORT_COUNT);
    Check(WhyOut == RKG_DISP_DDC_FAIL_PARAM && Info.Why == RKG_DISP_DDC_FAIL_PARAM &&
          strcmp(Info.Reason, "the port is not a display port") == 0 &&
          Info.Reg == RKG_DISP_SCDC_TMDS_CONFIG && Info.Val == 0u && Info.Timeouts == 0u && Info.Nacks == 0u,
          "port %u is a parameter failure with its reason, the request values kept (why 0x%x)",
          (unsigned)RKG_DISP_PORT_COUNT, Info.Why);
    memset(&Info, 0xAA, sizeof(Info));
    RkgDispDdcFailInfoInit(&Info, RKG_DISP_SCDC_TMDS_CONFIG, 0u);
    WhyOut = RkgDispDdcFailInfoRestorePort(&Info, 0xFFFFFFFFu);
    Check(WhyOut == RKG_DISP_DDC_FAIL_PARAM && Info.Why == RKG_DISP_DDC_FAIL_PARAM &&
          strcmp(Info.Reason, "the port is not a display port") == 0,
          "port 0xFFFFFFFF is a parameter failure with its reason");

    memset(&Info, 0xAA, sizeof(Info));
    RkgDispDdcFailInfoInit(&Info, RKG_DISP_SCDC_TMDS_CONFIG, 0u);
    Check(RkgDispDdcFailInfoRestoreState(&Info, RKG_DISP_LINK_STATE_ON) == RKG_DISP_DDC_FAIL_NONE &&
          Info.Why == RKG_DISP_DDC_FAIL_NONE && strcmp(Info.Reason, "no ddc failure") == 0,
          "the scrambler state on is accepted: the detail stays as \"no ddc failure\"");
    WhyOut = RkgDispDdcFailInfoRestoreState(&Info, RKG_DISP_LINK_STATE_OFF);
    Check(WhyOut == RKG_DISP_DDC_FAIL_NOTREADY && Info.Why == RKG_DISP_DDC_FAIL_NOTREADY &&
          strcmp(Info.Reason, "the scrambler state is off, the sink tmds config is not rewritten") == 0 &&
          Info.Reg == RKG_DISP_SCDC_TMDS_CONFIG && Info.Val == 0u && Info.Timeouts == 0u && Info.Nacks == 0u,
          "the scrambler state off is not ready for a rewrite, with its own reason (why 0x%x)", Info.Why);
    WhyOut = RkgDispDdcFailInfoRestoreState(&Info, RKG_DISP_LINK_STATE_UNKNOWN);
    Check(WhyOut == RKG_DISP_DDC_FAIL_NOTREADY && Info.Why == RKG_DISP_DDC_FAIL_NOTREADY &&
          strcmp(Info.Reason, "the scrambler state is unknown, the sink tmds config is not rewritten") == 0,
          "the scrambler state unknown is not ready for a rewrite, with its own reason");
    WhyOut = RkgDispDdcFailInfoRestoreState(&Info, RKG_DISP_LINK_STATE_COUNT);
    Check(WhyOut == RKG_DISP_DDC_FAIL_NOTREADY && Info.Why == RKG_DISP_DDC_FAIL_NOTREADY &&
          strcmp(Info.Reason, "the scrambler state is not a state value, the sink tmds config is not rewritten") == 0,
          "a scrambler state outside the three values is not ready for a rewrite, with its own reason");
    WhyOut = RkgDispDdcFailInfoRestoreState(&Info, 0xFFFFFFFFu);
    Check(WhyOut == RKG_DISP_DDC_FAIL_NOTREADY &&
          strcmp(Info.Reason, "the scrambler state is not a state value, the sink tmds config is not rewritten") == 0,
          "a corrupt scrambler state is not ready for a rewrite, with its own reason");

    // 守护的级别按归类定：这两条在宽限期内写 W、不置位，宽限期外第一次写 E、再说写 W，与"其余原因"同一格
    WatchSeen = 0u;
    Check(RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_PARAM, 1u, &WatchSeen) == 'W' &&
          RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_NOTREADY, 1u, &WatchSeen) == 'W' && WatchSeen == 0u &&
          RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_NOTREADY, 0u, &WatchSeen) == 'E' &&
          RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_PARAM, 0u, &WatchSeen) == 'E' &&
          RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_PARAM, 0u, &WatchSeen) == 'W',
          "the two defensive reasons are W inside the grace and one E each outside it (seen 0x%x)", WatchSeen);

    // Info 为空：一个字段都不写，归类照回——不带失败细节的调用方与改前相同
    Check(RkgDispDdcFailInfoRestorePort(NULL, RKG_DISP_PORT_COUNT) == RKG_DISP_DDC_FAIL_PARAM &&
          RkgDispDdcFailInfoRestorePort(NULL, RKG_DISP_PORT1) == RKG_DISP_DDC_FAIL_NONE &&
          RkgDispDdcFailInfoRestoreState(NULL, RKG_DISP_LINK_STATE_OFF) == RKG_DISP_DDC_FAIL_NOTREADY &&
          RkgDispDdcFailInfoRestoreState(NULL, RKG_DISP_LINK_STATE_ON) == RKG_DISP_DDC_FAIL_NONE,
          "a missing detail cannot be written to, and the classification is still returned");
  }

  // ---- 开发板那一次的三拍：第一拍（记录刚清零，前值状态是 0）起算宽限期，读不到写 W、只读；第二拍重写；第三拍恢复 ----
  EntrySeen = 0u;
  WatchSeen = 0u;
  Check(RkgDispCalcScdcGraceStart(RKG_DISP_LINK_STATE_ON, 0u, 0u, 0u) == 1u && RKG_DISP_LINK_STATE_ON != 0u,
        "a fresh watch record (state 0, char rate 0) starts the grace on its first beat with state on, char rate 0 khz");
  InGrace = RkgDispCalcScdcGraceActive(GraceMs, Start, Start);
  Entry = RkgDispCalcDdcFailLevel(1u, 0u, RKG_DISP_DDC_FAIL_RETRY, &EntrySeen);
  Watch = RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, InGrace, &WatchSeen);
  Check(InGrace == 1u && Entry == 0 && Watch == 'W' && WatchSeen == 0u &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, RKG_DISP_WATCH_READ_FAIL, InGrace, 0u, &Next) ==
            RKG_DISP_WATCH_READ && Next == 1u &&
        RkgDispCalcScdcRelink(RKG_DISP_PORT0, RKG_DISP_WATCH_READ, RKG_DISP_WATCH_READ_FAIL, 5u, 3u, 60u, &Rewrites,
                              &Relinks, &Calm) == 0u && Rewrites == 0u,
        "board beat 1 (324.703 s): the read fails inside the grace -> W, no E, read only, streak 1");
  Check(RkgDispCalcScdcGraceStart(RKG_DISP_LINK_STATE_ON, RKG_DISP_LINK_STATE_ON, 0u, 0u) == 0u,
        "the next beat with the same state and char rate 0 khz does not restart the grace");
  InGrace = RkgDispCalcScdcGraceActive(GraceMs, Start, Start + (uint64_t)1053u * Ms100ns);
  Health = RkgDispCalcScdcWatchHealth(0x00u, 0x00u, 0x40u);
  Check(InGrace == 1u && Health == RKG_DISP_SCDC_HEALTH_CFG_LOST &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, InGrace, 1u, &Next) == RKG_DISP_WATCH_REWRITE &&
        Next == 2u &&
        RkgDispCalcScdcRelink(RKG_DISP_PORT0, RKG_DISP_WATCH_REWRITE, Health, 5u, 3u, 60u, &Rewrites, &Relinks, &Calm) ==
            0u && Rewrites == 1u,
        "board beat 2 (325.756 s): the config bits are lost -> rewrite, also inside the grace");
  InGrace = RkgDispCalcScdcGraceActive(GraceMs, Start, Start + (uint64_t)2086u * Ms100ns);
  Health = RkgDispCalcScdcWatchHealth(0x03u, 0x01u, 0x4fu);
  Check(InGrace == 0u && Health == RKG_DISP_SCDC_HEALTH_OK &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, InGrace, 2u, &Next) == RKG_DISP_WATCH_READ &&
        Next == 0u, "board beat 3 (326.789 s): healthy again after 2 beats");
  // 驱动随后设模式：字符率 0 变成 594 000，宽限期重新起算
  Check(RkgDispCalcScdcGraceStart(RKG_DISP_LINK_STATE_ON, RKG_DISP_LINK_STATE_ON, 594000u, 0u) == 1u,
        "the first mode set of the driver (char rate 0 -> 594000 khz) starts a new grace");

  // ---- 第一条 E 压下一拍，按这一拍之间 HPD 有没有变低定级别（RkgDispCalcScdcWatchHold、RkgDispCalcScdcWatchHeldLevel）----
  // 开发板实测（第一个口接 Pixio、3840x2160 594 000 kHz 出图中拔线，宽限期早已过）：885.41 s 一拍读到 0x00/0x00/0x00
  // （配置位丢了）并重写；885.48 s 重写 0x20 = 0x3 被 NACK 三次（"byte failed after retries (timeout / nack)" =
  // RETRY）；886.51 s 一拍读的时候 HPD 低；887.53 s 去抖报断开，那一行的 soc_status1 为 0x1d228240（bit16 = 0）。
  // 压下之后的四次轮询在 886.51 s 那一拍之前，第一个口的原始电平取自这一个整字。HPD 仍为高时用同一个整字置 bit16。
  {
    const uint32_t SocDisc = 0x1d228240u;                 // 去抖报断开那一行的原文
    const uint32_t SocConn = SocDisc | (1u << 16);        // 同一个整字、第一个口 HPD 为高
    uint32_t       HpdLow;
    char           Held;

    WatchSeen = 0u;
    InGrace = RkgDispCalcScdcGraceActive(GraceMs, Start, Start + (uint64_t)600000u * Ms100ns);
    Health = RkgDispCalcScdcWatchHealth(0x00u, 0x00u, 0x00u);
    Check(InGrace == 0u && Health == RKG_DISP_SCDC_HEALTH_CFG_LOST &&
          RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Health, InGrace, 0u, &Next) ==
              RKG_DISP_WATCH_REWRITE &&
          RkgDispCalcScdcWatchHold(RKG_DISP_DDC_FAIL_RETRY, InGrace, &WatchSeen) == 1u && WatchSeen == 0u,
          "board unplug at 885.41 s: 0x00/0x00/0x00 outside the grace -> rewrite; the failed rewrite (RETRY, nacks 3) "
          "would be the first E, so it is held and the bitmap is not touched (seen 0x%x)", WatchSeen);
    HpdLow = (RkgDispCalcHpdLevel(SocDisc, RKG_DISP_PORT0) == 0u) ? 1u : 0u;
    Held = RkgDispCalcScdcWatchHeldLevel(RKG_DISP_DDC_FAIL_RETRY, HpdLow, &WatchSeen);
    Check(HpdLow == 1u && Held == 'I' && WatchSeen == 0u &&
              RkgDispCalcScdcWatchHold(RKG_DISP_DDC_FAIL_RETRY, 0u, &WatchSeen) == 1u,
          "board unplug: the hpd reads low (soc_status1 0x1d228240) before the next beat -> the held line is I, no E "
          "bit is set and a later real failure still gets its first E (level %c, seen 0x%x)", Held, WatchSeen);
    HpdLow = (RkgDispCalcHpdLevel(SocConn, RKG_DISP_PORT0) == 0u) ? 1u : 0u;
    Held = RkgDispCalcScdcWatchHeldLevel(RKG_DISP_DDC_FAIL_RETRY, HpdLow, &WatchSeen);
    Check(HpdLow == 0u && Held == 'E' && WatchSeen == (1u << RKG_DISP_DDC_FAIL_RETRY) &&
              RkgDispCalcScdcWatchHold(RKG_DISP_DDC_FAIL_RETRY, 0u, &WatchSeen) == 0u &&
              RkgDispCalcScdcWatchFailLevel(RKG_DISP_DDC_FAIL_RETRY, 0u, &WatchSeen) == 'W',
          "the same failure with the hpd high for one beat -> E and the bit is set; the next RETRY is not held and is W "
          "(level %c, seen 0x%x)", Held, WatchSeen);

    // 不会给 E 的情形一律不压：宽限期内、时钟关着、HPD 低、不是 DDC 给的失败、未定义的取值、位图为空、写过 E 的原因。
    Bad = 0u;
    for (Why = 0u; Why < RKG_DISP_DDC_FAIL_COUNT; Why++) {
      uint32_t Want = (Why == RKG_DISP_DDC_FAIL_CMU || Why == RKG_DISP_DDC_FAIL_HPD) ? 0u : 1u;
      uint32_t Seen = 0u;

      if (RkgDispCalcScdcWatchHold(Why, 0u, &Seen) != Want || Seen != 0u ||
          RkgDispCalcScdcWatchHold(Why, 1u, &Seen) != 0u) {
        Bad++;
      }
      Seen = 1u << Why;
      if (RkgDispCalcScdcWatchHold(Why, 0u, &Seen) != 0u) {
        Bad++;
      }
    }
    WatchSeen = 0u;
    Check(Bad == 0u && RkgDispCalcScdcWatchHold(RKG_DISP_DDC_FAIL_NONE, 0u, &WatchSeen) == 0u &&
              RkgDispCalcScdcWatchHold(RKG_DISP_DDC_FAIL_COUNT, 0u, &WatchSeen) == 0u &&
              RkgDispCalcScdcWatchHold(RKG_DISP_DDC_FAIL_RETRY, 0u, NULL) == 0u && WatchSeen == 0u,
          "only a would-be first E outside the grace is held; grace, clocks off, hpd low, no ddc failure, undefined "
          "reasons, a missing bitmap and reasons already written are not (violations %u)", Bad);
    WatchSeen = 0u;
    Check(RkgDispCalcScdcWatchHeldLevel(RKG_DISP_DDC_FAIL_BUDGET, 1u, &WatchSeen) == 'I' && WatchSeen == 0u &&
              RkgDispCalcScdcWatchHeldLevel(RKG_DISP_DDC_FAIL_BUDGET, 0u, &WatchSeen) == 'E' &&
              WatchSeen == (1u << RKG_DISP_DDC_FAIL_BUDGET) &&
              RkgDispCalcScdcWatchHeldLevel(RKG_DISP_DDC_FAIL_BUDGET, 0u, &WatchSeen) == 'W' &&
              RkgDispCalcScdcWatchHeldLevel(RKG_DISP_DDC_FAIL_RETRY, 0u, NULL) == 'W',
          "a held line: I when the hpd went low, otherwise the first E then W; a missing bitmap stays W (seen 0x%x)",
          WatchSeen);
  }
}

// =====================================================================================================================
// DSP-HDMI-H20 scdc relink：SCDC 守护恢复阶梯的第二级（纯函数 RkgDispCalcScdcRelink）。一段异常里重写 0x20 达 5 次仍不健康，
// 下一次该重写的那一拍改做链路重建；一段最多 3 次；连续健康 60 拍、门判跳过或换模式才重新计数；第一个口不重建。
// 序列按驱动的一拍走：WatchHealth → GraceStart/GraceActive → WatchStep → Relink，与 dispout_hpd.c 的
// RkgDispHpdScdcWatch 同一顺序（宽限期 2000 ms、1 拍 1000 ms，重建之后宽限期从重建做完的时刻重新起算）。
// 开发板实测的两组读数序列：
//   * 出问题的那一次开机（第 96 包，第二个口接 Pixio 4K60）：28.37 s 宽限期内 0x03/0x00/0x00；29.38 s HPD 低；
//     30.59 s 0x00/0x00/0x4f（配置位丢了）；其后每拍 0x03/0x00/0x4f（没解扰）；40.12 s 一拍 0x03/0x01/0x4f 之后
//     41.17 s 又是 0x03/0x00/0x4f；48.53 s 起约每 19 s 一次 HPD 低，接着一拍 0x00/0x00/0x4f；423.07 s 又一拍健康。
//     日志里 40.12 s 那一行是 "healthy again after 10 beat(s) ... rewrites 9"，48.53 s 那一行是 "streak 7 unchanged"，
//     下面的前 20 拍按这两个数核对过拍序。
//   * 同一包的正常开机：宽限期内 0x03/0x00/0x00；HPD 低；0x00/0x01/0x4f（00:46 与 00:51 两轮）或 0x00/0x00/0x40
//     （00:40 那一轮）重写一次；下一拍 0x03/0x01/0x4f 健康。00:51 那一轮约 212 s 处另有一拍 0x01/0x01/0x4f，重写一次后健康。
// 阈值与 dispout.h 的 RKG_DISP_SCDC_RELINK_AFTER / _MAX / _CALM_BEATS 取值一致（dispout.h 不进主机单测，改值时两处一起改）。
// =====================================================================================================================
#define HOST_RELINK_AFTER   5u
#define HOST_RELINK_MAX     3u
#define HOST_RELINK_CALM    60u
#define HOST_BEAT_READ      0u     // 读到三项读数
#define HOST_BEAT_HPD       1u     // 读的时候 HPD 低（DDC 入口回"没接"）
#define HOST_BEAT_SKIP      2u     // 门判跳过：扰码状态不是"开"（口关着、回落到低码率）
#define HOST_ACT_RELINK     0x10u  // 模拟一拍的返回值：这一拍做了链路重建（与 RKG_DISP_WATCH_* 不重号）

typedef struct _HOST_RELINK_BEAT {
  uint8_t Kind;
  uint8_t Cfg;     // 0x20
  uint8_t S21;     // 0x21
  uint8_t F40;     // 0x40
} HOST_RELINK_BEAT;

typedef struct _HOST_RELINK_SIM {
  uint32_t Port;
  uint32_t PrevState;      // 上一拍的扰码状态（宽限期起算用）
  uint32_t Streak;
  uint32_t Rewrites;       // 下面三格是守护记录里的阶梯计数
  uint32_t Relinks;
  uint32_t Calm;
  uint64_t GraceStart;     // 宽限期起点（100 ns）
  uint32_t RewriteN;       // 这次模拟一共重写了几次
  uint32_t RelinkN;        // 一共重建了几次
  uint32_t FirstRelink;    // 第一次重建在第几拍；0xFFFFFFFF = 没有
  uint32_t MaxRelinks;     // Relinks 出现过的最大值
} HOST_RELINK_SIM;

static void
HostRelinkSimInit (HOST_RELINK_SIM *S, uint32_t Port)
{
  memset(S, 0, sizeof(*S));
  S->Port = Port;
  S->PrevState = RKG_DISP_LINK_STATE_OFF;          // 点亮 4K60 之前是 1080p60（扰码状态"关"）
  S->FirstRelink = 0xFFFFFFFFu;
}

// 一拍：Index 从 0 起，时刻 = (Index + 1) × 1000 ms。回这一拍的动作（RKG_DISP_WATCH_* 或 HOST_ACT_RELINK）。
static uint32_t
HostRelinkBeat (HOST_RELINK_SIM *S, uint32_t Index, const HOST_RELINK_BEAT *B)
{
  const uint64_t Ms100ns = 10000u;
  const uint64_t Now = (uint64_t)(Index + 1u) * 1000u * Ms100ns;
  const uint32_t State = (B->Kind == HOST_BEAT_SKIP) ? RKG_DISP_LINK_STATE_OFF : RKG_DISP_LINK_STATE_ON;
  uint32_t       Health;
  uint32_t       InGrace;
  uint32_t       Step;
  uint32_t       Next = 0u;
  uint32_t       Relink;

  if (RkgDispCalcScdcGraceStart(State, S->PrevState, 594000u, 594000u) != 0u) {
    S->GraceStart = Now;                             // 驱动在这里同时把阶梯三格清零
    S->Rewrites = 0u;
    S->Relinks = 0u;
    S->Calm = 0u;
  }
  S->PrevState = State;
  InGrace = RkgDispCalcScdcGraceActive(2000u, S->GraceStart, Now);
  if (B->Kind == HOST_BEAT_HPD) {
    Health = RKG_DISP_WATCH_HPD_LOW;
  } else if (B->Kind == HOST_BEAT_SKIP) {
    Health = RKG_DISP_WATCH_NO_READ;
  } else {
    Health = RkgDispCalcScdcWatchHealth(B->Cfg, B->S21, B->F40);
  }
  Step = RkgDispCalcScdcWatchStep(State, 1u, 0u, Health, InGrace, S->Streak, &Next);
  S->Streak = Next;
  Relink = RkgDispCalcScdcRelink(S->Port, Step, Health, HOST_RELINK_AFTER, HOST_RELINK_MAX, HOST_RELINK_CALM,
                                 &S->Rewrites, &S->Relinks, &S->Calm);
  if (S->Relinks > S->MaxRelinks) {
    S->MaxRelinks = S->Relinks;
  }
  if (Relink != 0u) {
    S->RelinkN++;
    if (S->FirstRelink == 0xFFFFFFFFu) {
      S->FirstRelink = Index;
    }
    S->GraceStart = Now + 300u * Ms100ns;            // 板上一次重建约几百毫秒，宽限期从做完的时刻起算
    return HOST_ACT_RELINK;
  }
  if (Step == RKG_DISP_WATCH_REWRITE) {
    S->RewriteN++;
  }
  return Step;
}

// 出问题那一次开机的第 Index 拍（假设重建也救不回这台显示器：重建之后照旧喂同一个循环，核上限）。
// 前 20 拍按日志原样排；之后每 18 拍一个周期（约 19 s 一次 HPD 低，守护约 1.03 s 一拍）：HPD 低 → 配置位丢了 →
// 16 拍没解扰；第 395 拍放一次健康（对应 423.07 s 那一拍）。
static HOST_RELINK_BEAT
HostStuckBeat (uint32_t Index)
{
  static const HOST_RELINK_BEAT Grace = { HOST_BEAT_READ, 0x03u, 0x00u, 0x00u };
  static const HOST_RELINK_BEAT Hpd = { HOST_BEAT_HPD, 0u, 0u, 0u };
  static const HOST_RELINK_BEAT Lost = { HOST_BEAT_READ, 0x00u, 0x00u, 0x4fu };
  static const HOST_RELINK_BEAT Stuck = { HOST_BEAT_READ, 0x03u, 0x00u, 0x4fu };
  static const HOST_RELINK_BEAT Ok = { HOST_BEAT_READ, 0x03u, 0x01u, 0x4fu };
  uint32_t                      Phase;

  if (Index == 0u) {
    return Grace;                                    // 28.37 s
  }
  if (Index == 1u || Index == 19u) {
    return Hpd;                                      // 29.38 s、48.53 s
  }
  if (Index == 2u || Index == 20u) {
    return Lost;                                     // 30.59 s、49.92 s
  }
  if (Index == 11u || Index == 395u) {
    return Ok;                                       // 40.12 s、423.07 s
  }
  if (Index < 21u) {
    return Stuck;
  }
  Phase = (Index - 19u) % 18u;
  return (Phase == 0u) ? Hpd : ((Phase == 1u) ? Lost : Stuck);
}

void
TestScdcRelink (void)
{
  static const HOST_RELINK_BEAT Normal46[] = {      // 00:46 那一轮
    { HOST_BEAT_READ, 0x03u, 0x00u, 0x00u }, { HOST_BEAT_HPD, 0u, 0u, 0u },
    { HOST_BEAT_READ, 0x00u, 0x01u, 0x4fu }, { HOST_BEAT_READ, 0x03u, 0x01u, 0x4fu },
  };
  static const HOST_RELINK_BEAT Normal40[] = {      // 00:40 那一轮
    { HOST_BEAT_READ, 0x03u, 0x00u, 0x00u }, { HOST_BEAT_HPD, 0u, 0u, 0u },
    { HOST_BEAT_READ, 0x00u, 0x00u, 0x40u }, { HOST_BEAT_READ, 0x03u, 0x01u, 0x4fu },
  };
  static const HOST_RELINK_BEAT Ok = { HOST_BEAT_READ, 0x03u, 0x01u, 0x4fu };
  static const HOST_RELINK_BEAT Stuck = { HOST_BEAT_READ, 0x03u, 0x00u, 0x4fu };
  static const HOST_RELINK_BEAT Ratio = { HOST_BEAT_READ, 0x01u, 0x01u, 0x4fu };   // 00:51 那一轮约 212 s 处
  static const HOST_RELINK_BEAT Skip = { HOST_BEAT_SKIP, 0u, 0u, 0u };
  HOST_RELINK_SIM  S;
  HOST_RELINK_BEAT B;
  uint32_t         I;
  uint32_t         Act;
  uint32_t         Bad;
  uint32_t         Rw;
  uint32_t         Rl;
  uint32_t         Cm;
  uint32_t         Got;

  Section("DSP-HDMI-H20 scdc relink");

  // ---- 纯函数的边界：空指针、没读到显示器、门槛前后、上限、第一个口 ----
  Rw = 7u;
  Rl = 1u;
  Cm = 2u;
  Check(RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 3u, 60u,
                              NULL, &Rl, &Cm) == 0u &&
        RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 3u, 60u,
                              &Rw, NULL, &Cm) == 0u &&
        RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 3u, 60u,
                              &Rw, &Rl, NULL) == 0u && Rw == 7u && Rl == 1u && Cm == 2u,
        "a NULL counter pointer returns 0 and changes nothing");
  Check(RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_WATCH_HPD_LOW, 5u, 3u, 60u, &Rw, &Rl, &Cm) ==
            0u &&
        RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_WATCH_NO_READ, 5u, 3u, 60u, &Rw, &Rl, &Cm) ==
            0u && Rw == 7u && Rl == 1u && Cm == 2u,
        "an hpd-low beat and the before-read question keep all three counters (7/1/2)");
  Rw = 4u;
  Rl = 0u;
  Cm = 9u;
  Got = RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 3u, 60u,
                              &Rw, &Rl, &Cm);
  Check(Got == 0u && Rw == 5u && Rl == 0u && Cm == 0u,
        "the 5th rewrite of a segment is still a rewrite (got %u, rewrites %u, relinks %u, calm %u)", Got, Rw, Rl, Cm);
  Got = RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 3u, 60u,
                              &Rw, &Rl, &Cm);
  Check(Got == 1u && Rw == 0u && Rl == 1u,
        "the next rewrite beat after 5 rewrites becomes link rebuild 1 (got %u, rewrites %u, relinks %u)", Got, Rw, Rl);
  Rw = 5u;
  Rl = 0u;
  Got = RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_CFG_LOST, 5u, 3u, 60u,
                              &Rw, &Rl, &Cm);
  Check(Got == 1u && Rl == 1u, "lost config bits count the same way: the 6th rewrite beat rebuilds (got %u)", Got);
  Rw = 5u;
  Rl = 3u;
  Got = RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 3u, 60u,
                              &Rw, &Rl, &Cm);
  Check(Got == 0u && Rw == 6u && Rl == 3u,
        "with 3 rebuilds used the beat stays a rewrite (got %u, rewrites %u, relinks %u)", Got, Rw, Rl);
  Rw = 5u;
  Rl = 0u;
  Got = RkgDispCalcScdcRelink(RKG_DISP_PORT0, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 3u, 60u,
                              &Rw, &Rl, &Cm);
  Check(Got == 0u && Rw == 6u && Rl == 0u, "port 0 never rebuilds: hdmi0 only gets the sink rewrite (got %u)", Got);
  Rw = 0u;
  Rl = 0u;
  Check(RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 0u, 3u, 60u,
                              &Rw, &Rl, &Cm) == 1u &&
        RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 0u, 60u,
                              &Rw, &Rl, &Cm) == 0u,
        "After 0 rebuilds on the first rewrite beat; Max 0 never rebuilds");
  Rw = 0xFFFFFFFFu;
  Rl = 3u;
  Check(RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_REWRITE, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 3u, 60u,
                              &Rw, &Rl, &Cm) == 0u && Rw == 0xFFFFFFFFu,
        "the rewrite count saturates at 0xFFFFFFFF");
  // 只读的异常（宽限期内没解扰、通道没锁、读不到、读数不合规范）不算一次失败的重写，只打断连续健康。
  Rw = 3u;
  Rl = 1u;
  Cm = 30u;
  Bad = 0u;
  Bad |= (RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_SCDC_HEALTH_NOT_SCRAMB, 5u, 3u, 60u,
                                &Rw, &Rl, &Cm) != 0u || Rw != 3u || Cm != 0u) ? 0x1u : 0u;
  Cm = 30u;
  Bad |= (RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_SCDC_HEALTH_LANES, 5u, 3u, 60u,
                                &Rw, &Rl, &Cm) != 0u || Rw != 3u || Cm != 0u) ? 0x2u : 0u;
  Cm = 30u;
  Bad |= (RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_WATCH_READ_FAIL, 5u, 3u, 60u,
                                &Rw, &Rl, &Cm) != 0u || Rw != 3u || Cm != 0u) ? 0x4u : 0u;
  Cm = 30u;
  Bad |= (RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_WATCH_READ_INVALID, 5u, 3u, 60u,
                                &Rw, &Rl, &Cm) != 0u || Rw != 3u || Cm != 0u || Rl != 1u) ? 0x8u : 0u;
  Check(Bad == 0u, "read-only anomalies keep the rewrite and rebuild counts and clear the healthy run (bad 0x%x)", Bad);
  // 门判跳过：三格清零。
  Rw = 9u;
  Rl = 3u;
  Cm = 12u;
  Check(RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_SKIP, RKG_DISP_WATCH_NO_READ, 5u, 3u, 60u, &Rw, &Rl, &Cm) ==
            0u && Rw == 0u && Rl == 0u && Cm == 0u,
        "a skipped beat (port off, state not on, clock off) clears all three counters");
  // 持续健康：第 59 拍还记着重建次数，第 60 拍清零；CalmBeats = 0 时一拍健康就清零。
  Rw = 2u;
  Rl = 3u;
  Cm = 0u;
  for (I = 0u; I < 59u; I++) {
    (void)RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_SCDC_HEALTH_OK, 5u, 3u, 60u, &Rw, &Rl, &Cm);
  }
  Check(Rw == 0u && Rl == 3u && Cm == 59u, "59 healthy beats keep the rebuild count (rewrites %u, relinks %u, calm %u)",
        Rw, Rl, Cm);
  (void)RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_SCDC_HEALTH_OK, 5u, 3u, 60u, &Rw, &Rl, &Cm);
  (void)RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_SCDC_HEALTH_OK, 5u, 3u, 60u, &Rw, &Rl, &Cm);
  Check(Rl == 0u && Cm == 60u, "the 60th healthy beat clears the rebuild count and the run stops at 60 (relinks %u, calm %u)",
        Rl, Cm);
  Rl = 2u;
  Cm = 0u;
  (void)RkgDispCalcScdcRelink(RKG_DISP_PORT1, RKG_DISP_WATCH_READ, RKG_DISP_SCDC_HEALTH_OK, 5u, 3u, 0u, &Rw, &Rl, &Cm);
  Check(Rl == 0u, "CalmBeats 0 clears the rebuild count on every healthy beat (relinks %u)", Rl);

  // ---- 开发板实测：出问题那一次开机的前 20 拍，拍序按日志的两个数核对 ----
  HostRelinkSimInit(&S, RKG_DISP_PORT0);             // 第一个口不重建：拍序与改前的守护一模一样
  for (I = 0u; I < 12u; I++) {
    B = HostStuckBeat(I);
    (void)HostRelinkBeat(&S, I, &B);
    if (I == 10u) {
      Got = S.Streak;
    }
  }
  Check(Got == 10u && S.RewriteN == 9u && S.Streak == 0u && S.RelinkN == 0u,
        "board sequence without rebuild: 10 abnormal beats and 9 rewrites before the 40.12 s healthy beat "
        "(log: healthy again after 10 beat(s), rewrites 9; got streak %u, rewrites %u)", Got, S.RewriteN);
  for (I = 12u; I < 20u; I++) {
    B = HostStuckBeat(I);
    (void)HostRelinkBeat(&S, I, &B);
  }
  Check(S.Streak == 7u, "the 48.53 s hpd-low beat keeps streak 7 (log: streak 7 unchanged; got %u)", S.Streak);

  // ---- 出问题那一次开机：第二个口按阶梯转为重建，且重建次数有上限 ----
  HostRelinkSimInit(&S, RKG_DISP_PORT1);
  Bad = 0u;
  for (I = 0u; I < 600u; I++) {
    B = HostStuckBeat(I);
    Act = HostRelinkBeat(&S, I, &B);
    if (Act == HOST_ACT_RELINK && S.RelinkN == 1u && I != 7u) {
      Bad |= 0x1u;                                   // 第一次重建应在第 7 拍：第 2～6 拍五次重写之后的那一拍
    }
  }
  Check(S.FirstRelink == 7u && Bad == 0u,
        "the stuck sequence rebuilds at beat 7 (beats 2..6 rewrote 5 times; about 8 s after the 4k60 link set, "
        "inside the 60 s board limit; got beat %u)", S.FirstRelink);
  Check(S.RelinkN == HOST_RELINK_MAX && S.MaxRelinks == HOST_RELINK_MAX,
        "600 beats of a sink that never recovers: exactly %u rebuilds, never more (got %u, max relinks %u)",
        HOST_RELINK_MAX, S.RelinkN, S.MaxRelinks);
  Check(S.RewriteN > 400u,
        "after the limit the watch keeps rewriting the sink tmds config every rewrite beat (rewrites %u)", S.RewriteN);
  // 第三次重建在第几拍：之后的单拍健康（第 395 拍）不让重建次数复位。
  HostRelinkSimInit(&S, RKG_DISP_PORT1);
  Got = 0xFFFFFFFFu;
  for (I = 0u; I < 600u; I++) {
    B = HostStuckBeat(I);
    if (HostRelinkBeat(&S, I, &B) == HOST_ACT_RELINK) {
      Got = I;
    }
  }
  Check(Got < 60u, "all three rebuilds happen within the first 60 beats of the loop (last at beat %u)", Got);
  Check(S.Relinks == HOST_RELINK_MAX && S.Calm == 0u,
        "a single healthy beat at 423 s does not give the rebuilds back (relinks %u, calm %u)", S.Relinks, S.Calm);

  // ---- 正常开机：只重写一次，没有重建 ----
  HostRelinkSimInit(&S, RKG_DISP_PORT1);
  for (I = 0u; I < 120u; I++) {
    B = (I < (uint32_t)(sizeof(Normal46) / sizeof(Normal46[0]))) ? Normal46[I] : Ok;
    (void)HostRelinkBeat(&S, I, &B);
  }
  Check(S.RewriteN == 1u && S.RelinkN == 0u && S.Streak == 0u,
        "board normal boot (00:46): one rewrite, no rebuild in 120 beats (rewrites %u, rebuilds %u)",
        S.RewriteN, S.RelinkN);
  HostRelinkSimInit(&S, RKG_DISP_PORT1);
  for (I = 0u; I < 120u; I++) {
    B = (I < (uint32_t)(sizeof(Normal40) / sizeof(Normal40[0]))) ? Normal40[I] : Ok;
    (void)HostRelinkBeat(&S, I, &B);
  }
  Check(S.RewriteN == 1u && S.RelinkN == 0u,
        "board normal boot (00:40, 0x00/0x00/0x40 after the pulse): one rewrite, no rebuild (rewrites %u, rebuilds %u)",
        S.RewriteN, S.RelinkN);
  // 00:51 那一轮：点亮后的读数与 00:46 相同，约 212 s 处（第 171 拍）又有一拍 0x01/0x01/0x4f，单独成一段。
  HostRelinkSimInit(&S, RKG_DISP_PORT1);
  for (I = 0u; I < 240u; I++) {
    B = (I < (uint32_t)(sizeof(Normal46) / sizeof(Normal46[0]))) ? Normal46[I] : ((I == 171u) ? Ratio : Ok);
    (void)HostRelinkBeat(&S, I, &B);
  }
  Check(S.RewriteN == 2u && S.RelinkN == 0u,
        "board normal boot (00:51) with the later 0x20 0x01 beat: two rewrites, no rebuild (rewrites %u, rebuilds %u)",
        S.RewriteN, S.RelinkN);

  // ---- 重建之后恢复（显示器在第一次重建后正常）：计数随健康复位，60 拍后再遇到卡死仍能重建 ----
  HostRelinkSimInit(&S, RKG_DISP_PORT1);
  for (I = 0u; I < 8u; I++) {
    B = HostStuckBeat(I);
    (void)HostRelinkBeat(&S, I, &B);
  }
  for (I = 8u; I < 70u; I++) {
    (void)HostRelinkBeat(&S, I, &Ok);
  }
  Check(S.RelinkN == 1u && S.Relinks == 0u && S.Rewrites == 0u,
        "one rebuild then 62 healthy beats: the segment is over (rebuilds %u, relinks %u)", S.RelinkN, S.Relinks);
  Got = 0xFFFFFFFFu;
  for (I = 70u; I < 90u; I++) {
    if (HostRelinkBeat(&S, I, &Stuck) == HOST_ACT_RELINK && Got == 0xFFFFFFFFu) {
      Got = I;
    }
  }
  Check(Got == 75u && S.RelinkN == 3u,
        "a new stuck segment rebuilds again after 5 rewrites (first at beat %u, rebuilds %u)", Got, S.RelinkN);

  // ---- 门判跳过（关显示器、回落到低码率）之后再点亮 4K60：新的一段，重建次数重新给 ----
  HostRelinkSimInit(&S, RKG_DISP_PORT1);
  for (I = 0u; I < 100u; I++) {
    B = HostStuckBeat(I);
    (void)HostRelinkBeat(&S, I, &B);
  }
  (void)HostRelinkBeat(&S, 100u, &Skip);
  Check(S.Rewrites == 0u && S.Relinks == 0u && S.Calm == 0u, "the skipped beat clears the ladder (relinks %u)", S.Relinks);
  Got = S.RelinkN;
  for (I = 101u; I < 140u; I++) {
    (void)HostRelinkBeat(&S, I, &Stuck);
  }
  Check(S.RelinkN == Got + HOST_RELINK_MAX,
        "after the port came back on, the next stuck segment gets %u rebuilds again (got %u)", HOST_RELINK_MAX,
        S.RelinkN - Got);
}

// =====================================================================================================================
// scdc relink tdr gate：整卡复位期间链路重建延后（纯函数 RkgDispCalcScdcRelinkGate，包在 RkgDispCalcScdcRelink 外面）。
// TdrDisplayHold 由 DxgkDdiResetFromTimeout 的显示一段置、RestartFromTimeout 清；置着时判据要重建的那一拍改为延后，
// 不算一次重建（重建次数与重写次数退回这一拍之前），下一拍照原规则重判。四种组合逐格核对，再按开发板实测的读数序列
// （出问题那一次开机，Pixio 4K60 一直 0x03/0x00/0x4f，见上一节 HostStuckBeat）走一遍：本来在第 7 拍重建，复位期间
// 第 7～9 拍延后、计数不动，第 10 拍标记清掉后重建。标记只有本驱动写 0 与 1，另核 0xFFFFFFFF 也按置着判。
// =====================================================================================================================

// 一拍，与 HostRelinkBeat 相同，另在 Relink 之后过一次复位期间的判定（与 dispout_hpd.c 的 RkgDispHpdScdcWatch 同一顺序）。
// 回这一拍的门判结论（RKG_DISP_RELINK_GATE_*）；判为重建时按 HostRelinkBeat 的口径记一次重建并重起宽限期。
static uint32_t
HostRelinkGateBeat (HOST_RELINK_SIM *S, uint32_t Index, const HOST_RELINK_BEAT *B, uint32_t Hold)
{
  const uint64_t Ms100ns = 10000u;
  const uint64_t Now = (uint64_t)(Index + 1u) * 1000u * Ms100ns;
  const uint32_t State = (B->Kind == HOST_BEAT_SKIP) ? RKG_DISP_LINK_STATE_OFF : RKG_DISP_LINK_STATE_ON;
  uint32_t       Health;
  uint32_t       InGrace;
  uint32_t       Step;
  uint32_t       Next = 0u;
  uint32_t       Before;
  uint32_t       Gate;

  if (RkgDispCalcScdcGraceStart(State, S->PrevState, 594000u, 594000u) != 0u) {
    S->GraceStart = Now;
    S->Rewrites = 0u;
    S->Relinks = 0u;
    S->Calm = 0u;
  }
  S->PrevState = State;
  InGrace = RkgDispCalcScdcGraceActive(2000u, S->GraceStart, Now);
  if (B->Kind == HOST_BEAT_HPD) {
    Health = RKG_DISP_WATCH_HPD_LOW;
  } else if (B->Kind == HOST_BEAT_SKIP) {
    Health = RKG_DISP_WATCH_NO_READ;
  } else {
    Health = RkgDispCalcScdcWatchHealth(B->Cfg, B->S21, B->F40);
  }
  Step = RkgDispCalcScdcWatchStep(State, 1u, 0u, Health, InGrace, S->Streak, &Next);
  S->Streak = Next;
  Before = S->Rewrites;
  Gate = RkgDispCalcScdcRelinkGate(RkgDispCalcScdcRelink(S->Port, Step, Health, HOST_RELINK_AFTER, HOST_RELINK_MAX,
                                                         HOST_RELINK_CALM, &S->Rewrites, &S->Relinks, &S->Calm),
                                   Hold, Before, &S->Rewrites, &S->Relinks);
  if (Gate == RKG_DISP_RELINK_GATE_REBUILD) {
    S->RelinkN++;
    if (S->FirstRelink == 0xFFFFFFFFu) {
      S->FirstRelink = Index;
    }
    S->GraceStart = Now + 300u * Ms100ns;
  } else if (Gate == RKG_DISP_RELINK_GATE_NONE && Step == RKG_DISP_WATCH_REWRITE) {
    S->RewriteN++;
  }
  return Gate;
}

void
TestScdcRelinkTdrGate (void)
{
  HOST_RELINK_SIM  S;
  HOST_RELINK_BEAT B;
  uint32_t         I;
  uint32_t         Rw;
  uint32_t         Rl;
  uint32_t         Got;
  uint32_t         Bad;

  Section("scdc relink tdr gate");

  // ---- 四种组合：判据要不要重建 × 复位期间的标记 ----
  Rw = 0u;                                           // RkgDispCalcScdcRelink 判重建之后：重写清零、重建加到 1
  Rl = 1u;
  Got = RkgDispCalcScdcRelinkGate(1u, 1u, 5u, &Rw, &Rl);
  Check(Got == RKG_DISP_RELINK_GATE_DEFER && Rw == 5u && Rl == 0u,
        "hold set + rebuild wanted -> deferred, counts back to before the beat (got %u, rewrites %u, relinks %u)", Got,
        Rw, Rl);
  Rw = 0u;
  Rl = 1u;
  Got = RkgDispCalcScdcRelinkGate(1u, 0u, 5u, &Rw, &Rl);
  Check(Got == RKG_DISP_RELINK_GATE_REBUILD && Rw == 0u && Rl == 1u,
        "hold clear + rebuild wanted -> rebuild, counts as the ladder left them (got %u, rewrites %u, relinks %u)", Got,
        Rw, Rl);
  Rw = 6u;
  Rl = 3u;
  Got = RkgDispCalcScdcRelinkGate(0u, 1u, 5u, &Rw, &Rl);
  Check(Got == RKG_DISP_RELINK_GATE_NONE && Rw == 6u && Rl == 3u,
        "hold set + no rebuild wanted -> no rebuild, counts untouched (got %u, rewrites %u, relinks %u)", Got, Rw, Rl);
  Got = RkgDispCalcScdcRelinkGate(0u, 0u, 5u, &Rw, &Rl);
  Check(Got == RKG_DISP_RELINK_GATE_NONE && Rw == 6u && Rl == 3u,
        "hold clear + no rebuild wanted -> no rebuild, counts untouched (got %u)", Got);
  // 标记取值：本驱动只写 0 与 1，非 0 一律按置着；判据的返回值非 0 一律按要重建。
  Rw = 0u;
  Rl = 2u;
  Check(RkgDispCalcScdcRelinkGate(1u, 0xFFFFFFFFu, 5u, &Rw, &Rl) == RKG_DISP_RELINK_GATE_DEFER && Rw == 5u && Rl == 1u &&
            RkgDispCalcScdcRelinkGate(7u, 0u, 5u, &Rw, &Rl) == RKG_DISP_RELINK_GATE_REBUILD,
        "any non-zero hold defers, any non-zero rebuild verdict counts as wanted (rewrites %u, relinks %u)", Rw, Rl);
  // 持锁复核那一次只判不改（指针为空）；重建次数已是 0 时退回不下溢。
  Check(RkgDispCalcScdcRelinkGate(1u, 1u, 0u, NULL, NULL) == RKG_DISP_RELINK_GATE_DEFER &&
            RkgDispCalcScdcRelinkGate(1u, 0u, 0u, NULL, NULL) == RKG_DISP_RELINK_GATE_REBUILD,
        "NULL counters: decide only (the locked re-check in the rebuild entry)");
  Rw = 0u;
  Rl = 0u;
  (void)RkgDispCalcScdcRelinkGate(1u, 1u, 5u, &Rw, &Rl);
  Check(Rl == 0u && Rw == 5u, "a deferral with relinks already 0 does not wrap (relinks %u)", Rl);

  // ---- 开发板实测的读数序列：复位期间延后，标记清掉的下一拍重建 ----
  HostRelinkSimInit(&S, RKG_DISP_PORT1);
  Bad = 0u;
  for (I = 0u; I < 7u; I++) {
    B = HostStuckBeat(I);
    if (HostRelinkGateBeat(&S, I, &B, 0u) != RKG_DISP_RELINK_GATE_NONE) {
      Bad |= 0x1u;                                   // 第 0～6 拍：宽限、HPD 低、配置位丢失与五次重写，不重建
    }
  }
  Check(Bad == 0u && S.Rewrites == 5u && S.Relinks == 0u,
        "board sequence beats 0..6: five rewrites, no rebuild yet (rewrites %u, relinks %u)", S.Rewrites, S.Relinks);
  for (I = 7u; I < 10u; I++) {
    B = HostStuckBeat(I);                            // 0x03/0x00/0x4f：这一拍判据要重建
    if (HostRelinkGateBeat(&S, I, &B, 1u) != RKG_DISP_RELINK_GATE_DEFER) {
      Bad |= 0x2u;
    }
    if (S.Rewrites != 5u || S.Relinks != 0u || S.RelinkN != 0u) {
      Bad |= 0x4u;
    }
  }
  Check(Bad == 0u, "beats 7..9 during the reset are deferred and change no count (bad 0x%x, rewrites %u, relinks %u, "
        "rebuilds %u)", Bad, S.Rewrites, S.Relinks, S.RelinkN);
  B = HostStuckBeat(10u);
  Got = HostRelinkGateBeat(&S, 10u, &B, 0u);
  Check(Got == RKG_DISP_RELINK_GATE_REBUILD && S.Relinks == 1u && S.Rewrites == 0u && S.FirstRelink == 10u,
        "the first beat after RestartFromTimeout cleared the hold rebuilds (rebuild 1 of %u at beat %u, got %u)",
        HOST_RELINK_MAX, S.FirstRelink, Got);
  // 延后不占上限：整段 600 拍里复位期间延后的拍不计，标记清掉后照旧最多 3 次。
  HostRelinkSimInit(&S, RKG_DISP_PORT1);
  for (I = 0u; I < 600u; I++) {
    B = HostStuckBeat(I);
    (void)HostRelinkGateBeat(&S, I, &B, (I >= 7u && I < 30u) ? 1u : 0u);
  }
  Check(S.RelinkN == HOST_RELINK_MAX && S.FirstRelink >= 30u,
        "600 stuck beats with a reset over beats 7..29: still exactly %u rebuilds, the first at beat %u (>= 30)",
        HOST_RELINK_MAX, S.FirstRelink);
}

// =====================================================================================================================
// desk enable after tdr：整卡复位关掉的桌面窗口由复位之后的第一笔翻页按可见状态重开（纯函数 RkgDispCalcDeskEnPlan）。
// 复位关窗标记 TdrDeskHold 由 RkgDispTdrScanStop 置成 OLD；翻页写本口时在写新地址的同一笔按可见状态写使能位并清标记；
// 只记地址的翻页把它置为 RECORDED；可见性打开在标记置着时不写；按记录写窗口的路径在 OLD 时不做、RECORDED 时按翻页处置。
// 标记清除时三条现行行为不变（多平面全关标记的只写地址翻页写 1、可见性打开写 1、整张表照写）。
// 开发板实测的次序（第一个口开关 FirstPortModeset 1、HwSch 0 的一次整卡复位，第二个口桌面窗口 CLUSTER1 扫光圈地址
// 0x40818000 被关）：ResetFromTimeout 返回 4 ms 之后系统调可见性关（源 0 置为不可见，第二个口的窗口读回已关着）；
// 2.2 s 之后第一笔翻页（第 3 版、源 0 一个平面，第二个口整张线性表，地址 0x40000000）；随后系统调可见性开，窗口打开。
// =====================================================================================================================

// 按纯函数的结论推进两个标记（与 dispout_flip.c 的 RkgDispDeskEnDone 同一写法），回处置。
static uint32_t
HostDeskEnStep (uint32_t *Tdr, uint32_t *PlaneOff, uint32_t Visible, uint32_t Path, RKG_DISP_DESKEN_PLAN *Out)
{
  RKG_DISP_DESKEN_PLAN P;
  uint32_t             En = RkgDispCalcDeskEnPlan(*Tdr, *PlaneOff, Visible, Path, &P);

  if (P.ClearPlaneOff != 0u) {
    *PlaneOff = 0u;
  }
  *Tdr = P.TdrNext;
  if (Out != NULL) {
    *Out = P;
  }
  return En;
}

void
TestDeskEnAfterTdr (void)
{
  RKG_DISP_DESKEN_PLAN P;
  uint32_t             Tdr;
  uint32_t             Off;
  uint32_t             En;

  Section("desk enable after tdr");

  // ---- 开发板实测的次序：复位关窗 → 可见性关 → 第一笔翻页（第二个口整张表）→ 可见性开 ----
  Tdr = RKG_DISP_TDRDESK_OLD;                        // 复位关了 CLUSTER1（0x40818000 在光圈 0x40000000 + 0x40000000 内）
  Off = 0u;
  En = HostDeskEnStep(&Tdr, &Off, 0u, RKG_DISP_DESKEN_FLIP_TABLE, &P);   // 可见性关之后：源不可见
  Check(En == RKG_DISP_DESKEN_OFF && P.TdrUsed == 1u && Tdr == RKG_DISP_TDRDESK_NONE && P.ClearPlaneOff == 1u,
        "board order: the first flip (whole linear table at 0x40000000) while source 0 is not visible writes enable 0 "
        "and clears the hold (got %u, hold %u)", En, Tdr);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P);
  Check(En == RKG_DISP_DESKEN_ON && P.TdrUsed == 0u && Tdr == RKG_DISP_TDRDESK_NONE,
        "board order: the visibility on after that flip writes enable 1 (got %u)", En);

  // ---- 系统不调可见性：标记置着、源可见，第一个口只写地址的翻页写 1、清标记 ----
  Tdr = RKG_DISP_TDRDESK_OLD;
  Off = 0u;
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_ADDR, &P);
  Check(En == RKG_DISP_DESKEN_ON && P.TdrUsed == 1u && Tdr == RKG_DISP_TDRDESK_NONE,
        "no visibility call: the first address-only flip (FirstPortModeset 0) on a visible source writes enable 1 in "
        "the same commit and clears the hold (got %u, hold %u)", En, Tdr);
  Tdr = RKG_DISP_TDRDESK_OLD;
  En = HostDeskEnStep(&Tdr, &Off, 0u, RKG_DISP_DESKEN_FLIP_ADDR, &P);
  Check(En == RKG_DISP_DESKEN_OFF && Tdr == RKG_DISP_TDRDESK_NONE,
        "the first address-only flip on a hidden source writes enable 0 and clears the hold (got %u)", En);

  // ---- 系统先调可见性开、后翻页：可见性开不写、标记保留；随后的只写地址翻页写 1、清标记 ----
  Tdr = RKG_DISP_TDRDESK_OLD;
  Off = 0u;
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P);
  Check(En == RKG_DISP_DESKEN_HOLD && P.TdrUsed == 1u && Tdr == RKG_DISP_TDRDESK_OLD,
        "visibility on before any flip after the reset: no enable write, the hold stays (got %u, hold %u)", En, Tdr);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_ADDR, &P);
  Check(En == RKG_DISP_DESKEN_ON && Tdr == RKG_DISP_TDRDESK_NONE,
        "then the address-only flip writes enable 1 and clears the hold (got %u, hold %u)", En, Tdr);

  // ---- 多平面全关标记同时置着：复位之后的第一笔翻页两个标记都清 ----
  Tdr = RKG_DISP_TDRDESK_OLD;
  Off = 1u;
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_ADDR, &P);
  Check(En == RKG_DISP_DESKEN_ON && Off == 0u && Tdr == RKG_DISP_TDRDESK_NONE,
        "both holds set: the first address-only flip opens the window and clears both (got %u, plane off %u)", En, Off);

  // ---- 口关着：只记地址的翻页把 OLD 置为 RECORDED；按记录写窗口在 OLD 时不做、在 RECORDED 时按可见状态开窗 ----
  Tdr = RKG_DISP_TDRDESK_OLD;
  Off = 0u;
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_REPLAY, &P);
  Check(En == RKG_DISP_DESKEN_HOLD && P.TdrUsed == 1u && Tdr == RKG_DISP_TDRDESK_OLD,
        "rewrite from the record (resume, power on, port 1 bind) with only the address from before the reset: not done "
        "(got %u, hold %u)", En, Tdr);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_RECORD, &P);
  Check(En == RKG_DISP_DESKEN_NONE && P.TdrUsed == 0u && Tdr == RKG_DISP_TDRDESK_RECORDED,
        "a flip recorded on a powered-off port: no enable write, the hold becomes RECORDED (hold %u)", Tdr);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P);
  Check(En == RKG_DISP_DESKEN_HOLD && Tdr == RKG_DISP_TDRDESK_RECORDED,
        "RECORDED: visibility on still writes nothing (the window register holds the old address) (got %u)", En);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_RECORD, &P);
  Check(En == RKG_DISP_DESKEN_NONE && Tdr == RKG_DISP_TDRDESK_RECORDED, "a second recorded flip keeps RECORDED");
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_REPLAY, &P);
  Check(En == RKG_DISP_DESKEN_ON && P.TdrUsed == 1u && Tdr == RKG_DISP_TDRDESK_NONE,
        "RECORDED: the wake-up rewrite from the new record opens a visible source's window and clears the hold "
        "(got %u)", En);
  Tdr = RKG_DISP_TDRDESK_RECORDED;
  En = HostDeskEnStep(&Tdr, &Off, 0u, RKG_DISP_DESKEN_REPLAY, &P);
  Check(En == RKG_DISP_DESKEN_OFF && Tdr == RKG_DISP_TDRDESK_NONE,
        "RECORDED: the rewrite of a hidden source keeps the window closed and clears the hold (got %u)", En);
  Tdr = RKG_DISP_TDRDESK_RECORDED;
  En = HostDeskEnStep(&Tdr, &Off, 0u, RKG_DISP_DESKEN_FLIP_TABLE, &P);
  Check(En == RKG_DISP_DESKEN_OFF && Tdr == RKG_DISP_TDRDESK_NONE,
        "RECORDED: a flip that writes the port clears the hold like OLD (got %u)", En);

  // ---- 标记清除：现行行为不变 ----
  Tdr = RKG_DISP_TDRDESK_NONE;
  Off = 1u;
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_ADDR, &P);
  Check(En == RKG_DISP_DESKEN_ON && Off == 0u && P.TdrUsed == 0u && Tdr == RKG_DISP_TDRDESK_NONE,
        "no reset: plane-off hold + address-only flip on a visible source writes enable 1 and clears it (got %u)", En);
  Off = 1u;
  En = HostDeskEnStep(&Tdr, &Off, 0u, RKG_DISP_DESKEN_FLIP_ADDR, &P);
  Check(En == RKG_DISP_DESKEN_NONE && Off == 0u,
        "no reset: plane-off hold + address-only flip on a hidden source writes nothing and clears it (got %u)", En);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_ADDR, &P);
  Check(En == RKG_DISP_DESKEN_NONE && P.ClearPlaneOff == 0u,
        "no reset, no plane-off hold: address-only flip leaves the enable bit (got %u)", En);
  Check(RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_NONE, 0u, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P) == RKG_DISP_DESKEN_ON &&
            RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_NONE, 1u, 0u, RKG_DISP_DESKEN_VIS_OPEN, &P) == RKG_DISP_DESKEN_ON &&
            P.ClearPlaneOff == 0u,
        "no reset: visibility on writes enable 1 (plane-off hold untouched)");
  Check(RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_NONE, 0u, 1u, RKG_DISP_DESKEN_FLIP_TABLE, &P) == RKG_DISP_DESKEN_ON &&
            P.ClearPlaneOff == 1u &&
            RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_NONE, 1u, 0u, RKG_DISP_DESKEN_FLIP_TABLE, &P) == RKG_DISP_DESKEN_OFF &&
            P.ClearPlaneOff == 1u && P.TdrUsed == 0u,
        "no reset: the whole table writes the enable bit by visibility and clears the plane-off hold");
  Check(RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_NONE, 1u, 1u, RKG_DISP_DESKEN_REPLAY, &P) == RKG_DISP_DESKEN_NONE &&
            P.ClearPlaneOff == 0u &&
            RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_NONE, 1u, 1u, RKG_DISP_DESKEN_FLIP_RECORD, &P) ==
                RKG_DISP_DESKEN_NONE &&
            P.ClearPlaneOff == 0u && P.TdrNext == RKG_DISP_TDRDESK_NONE,
        "no reset: rewrite from the record and recorded flips change nothing");

  // ---- 越界输入：标记的未知取值按 OLD（不开窗），未知路径回 HOLD、标记不动；Out 为空只回处置 ----
  Check(RkgDispCalcDeskEnPlan(0xFFFFFFFFu, 0u, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P) == RKG_DISP_DESKEN_HOLD &&
            RkgDispCalcDeskEnPlan(3u, 0u, 1u, RKG_DISP_DESKEN_REPLAY, &P) == RKG_DISP_DESKEN_HOLD &&
            RkgDispCalcDeskEnPlan(3u, 0u, 1u, RKG_DISP_DESKEN_FLIP_ADDR, &P) == RKG_DISP_DESKEN_ON &&
            P.TdrNext == RKG_DISP_TDRDESK_NONE,
        "unknown hold values read as OLD: no open before a flip, the flip opens and clears");
  Check(RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_NONE, 0u, 1u, RKG_DISP_DESKEN_PATH_COUNT, &P) == RKG_DISP_DESKEN_HOLD &&
            P.TdrNext == RKG_DISP_TDRDESK_NONE &&
            RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_RECORDED, 1u, 1u, 0xFFFFFFFFu, &P) == RKG_DISP_DESKEN_HOLD &&
            P.TdrNext == RKG_DISP_TDRDESK_RECORDED && P.ClearPlaneOff == 0u,
        "unknown path: HOLD, marks untouched");
  Check(RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_OLD, 0u, 1u, RKG_DISP_DESKEN_FLIP_TABLE, NULL) == RKG_DISP_DESKEN_ON,
        "NULL plan: the action is still returned");
  Check(strcmp(RkgDispCalcDeskEnPathName(RKG_DISP_DESKEN_VIS_OPEN), "visibility on") == 0 &&
            strcmp(RkgDispCalcDeskEnPathName(RKG_DISP_DESKEN_PATH_COUNT), "unknown path") == 0 &&
            strcmp(RkgDispCalcDeskEnName(RKG_DISP_DESKEN_HOLD),
                   "kept closed until the first flip after the reset writes a new address") == 0 &&
            strcmp(RkgDispCalcDeskEnName(99u), "unknown") == 0,
        "path and action names for the log line");
}

// =====================================================================================================================
// desk enable after tdr, target 2：目标 2（DP，CLUSTER0 / VP0）的各条开窗路径经同一个纯函数（RkgDispCalcDeskEnPlan），
// 多平面全关标记恒为 0（目标 2 的多平面全关只关不开），可见状态取喂目标 2 的源。路径：源 2 的翻页与复制到目标 2 是
// FLIP_TABLE，目标 2 没点亮时翻页只记地址是 FLIP_RECORD，可见性打开是 VIS_OPEN，提交时点亮 VP0 是 REPLAY；点亮交不交
// 地址、清不清标记由 RkgDispCalcDpLitPa 定（HOLD 与 OFF 不交地址、标记不动；ON 且有地址时交地址、点亮成功后清）。
// 读改标记的包装（dispout_flip.c 的 RkgDispDeskEnTake / RkgDispDeskEnDone，读 RKG_DISP 与 Interlocked）不在主机上编译，
// 目标号 2 的读改由 HostDeskEnStep 按同一写法模拟。开发板上没接 DP，没有目标 2 的实测；地址取开发板实测的复位之后第一笔
// 翻页地址 0x40000000（第二个口，光圈起点）与复位前被关的 0x40818000。
// =====================================================================================================================

// 目标 2 提交时点亮：先取 REPLAY 的处置，再按 RkgDispCalcDpLitPa 决定交给点亮的地址；点亮成功且回 1 时按处置改标记
// （与 dispout_vidpn.c 的 RkgDispCommitDpMode 同一次序）。回交给点亮的地址。
static uint64_t
HostDpLit (uint32_t *Tdr, uint32_t Visible, uint64_t RecPa, RKG_DISP_DESKEN_PLAN *Out)
{
  RKG_DISP_DESKEN_PLAN P;
  uint64_t             Lit = 0u;
  uint32_t             Was = *Tdr;

  (void)RkgDispCalcDeskEnPlan(Was, 0u, Visible, RKG_DISP_DESKEN_REPLAY, &P);
  if (RkgDispCalcDpLitPa(Was, P.En, RecPa, &Lit) != 0u) {
    *Tdr = P.TdrNext;
  }
  if (Out != NULL) {
    *Out = P;
  }
  return Lit;
}

void
TestDeskEnAfterTdrDp (void)
{
  RKG_DISP_DESKEN_PLAN P;
  RKG_DISP_WIN_WRITE   W[2];
  uint64_t             Lit;
  uint64_t             Lit2;
  uint32_t             Tdr;
  uint32_t             Off;
  uint32_t             En;
  uint32_t             T;
  uint32_t             E;
  uint32_t             Bad;

  Section("desk enable after tdr, target 2");

  // ---- 标记 OLD、源可见：可见性打开 HOLD；随后源 2 的翻页（整张表）ON、标记清 ----
  Tdr = RKG_DISP_TDRDESK_OLD;
  Off = 0u;
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P);
  Check(En == RKG_DISP_DESKEN_HOLD && P.TdrUsed == 1u && Tdr == RKG_DISP_TDRDESK_OLD,
        "target 2, OLD, visible: visibility on does not write the cluster0 enable bit, the hold stays (got %u, hold %u)",
        En, Tdr);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_TABLE, &P);
  Check(En == RKG_DISP_DESKEN_ON && P.TdrUsed == 1u && Tdr == RKG_DISP_TDRDESK_NONE,
        "target 2: then the source 2 flip (whole cluster0 table at 0x40000000) opens it and clears the hold (got %u, "
        "hold %u)", En, Tdr);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P);
  Check(En == RKG_DISP_DESKEN_ON && P.TdrUsed == 0u,
        "target 2: a visibility on after that flip writes enable 1 again (got %u)", En);

  // ---- 标记 OLD：提交点亮 REPLAY → HOLD，不交地址、标记不动；随后复制到目标 2 的翻页按可见状态、标记清 ----
  Tdr = RKG_DISP_TDRDESK_OLD;
  Lit = HostDpLit(&Tdr, 1u, 0x40818000u, &P);
  Check(P.En == RKG_DISP_DESKEN_HOLD && P.TdrUsed == 1u && Lit == 0u && Tdr == RKG_DISP_TDRDESK_OLD,
        "target 2, OLD: the commit lights vp0 without the recorded pre-reset address 0x40818000 (cluster0 not written, "
        "stays closed), the hold stays (got %u, lit 0x%llx, hold %u)", P.En, (unsigned long long)Lit, Tdr);
  En = HostDeskEnStep(&Tdr, &Off, 0u, RKG_DISP_DESKEN_FLIP_TABLE, &P);
  Check(En == RKG_DISP_DESKEN_OFF && Tdr == RKG_DISP_TDRDESK_NONE,
        "target 2: then a source 0 flip copied to target 2 on a hidden source writes the table with enable 0 and "
        "clears the hold (got %u, hold %u)", En, Tdr);
  Tdr = RKG_DISP_TDRDESK_OLD;
  (void)HostDpLit(&Tdr, 1u, 0x40818000u, &P);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_TABLE, &P);
  Check(En == RKG_DISP_DESKEN_ON && Tdr == RKG_DISP_TDRDESK_NONE,
        "target 2: a copied flip on a visible source after the held commit opens the window (got %u, hold %u)", En,
        Tdr);
  Tdr = RKG_DISP_TDRDESK_OLD;
  Lit = HostDpLit(&Tdr, 1u, 0u, &P);
  Check(P.En == RKG_DISP_DESKEN_HOLD && Lit == 0u && Tdr == RKG_DISP_TDRDESK_OLD,
        "target 2, OLD, no recorded address: lit without an address, the hold stays (lit 0x%llx)",
        (unsigned long long)Lit);

  // ---- 目标 2 没点亮时翻页只记地址：FLIP_RECORD → RECORDED；随后点亮 REPLAY 按可见状态开窗、标记清 ----
  Tdr = RKG_DISP_TDRDESK_OLD;
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_RECORD, &P);
  Check(En == RKG_DISP_DESKEN_NONE && P.TdrUsed == 0u && Tdr == RKG_DISP_TDRDESK_RECORDED,
        "target 2 not lit: the flip only records 0x40000000, the hold becomes RECORDED (hold %u)", Tdr);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P);
  Check(En == RKG_DISP_DESKEN_HOLD && Tdr == RKG_DISP_TDRDESK_RECORDED,
        "target 2, RECORDED: visibility on still writes nothing (cluster0 still holds the old address) (got %u)", En);
  Lit = HostDpLit(&Tdr, 1u, 0x40000000u, &P);
  Check(P.En == RKG_DISP_DESKEN_ON && P.TdrUsed == 1u && Lit == 0x40000000u && Tdr == RKG_DISP_TDRDESK_NONE,
        "target 2, RECORDED, visible: the commit lights vp0 with the recorded new address 0x40000000 (window opened) "
        "and clears the hold (got %u, lit 0x%llx, hold %u)", P.En, (unsigned long long)Lit, Tdr);
  Tdr = RKG_DISP_TDRDESK_RECORDED;
  Lit = HostDpLit(&Tdr, 0u, 0x40000000u, &P);
  Check(P.En == RKG_DISP_DESKEN_OFF && Lit == 0u && Tdr == RKG_DISP_TDRDESK_RECORDED,
        "target 2, RECORDED, hidden: lit without the address (cluster0 table not written), the hold stays so a "
        "visibility on cannot open the old address (got %u, lit 0x%llx, hold %u)", P.En, (unsigned long long)Lit, Tdr);
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P);
  Check(En == RKG_DISP_DESKEN_HOLD && Tdr == RKG_DISP_TDRDESK_RECORDED,
        "target 2: after that, visibility on is still held (got %u)", En);
  Tdr = RKG_DISP_TDRDESK_RECORDED;
  Lit = HostDpLit(&Tdr, 1u, 0u, &P);
  Check(P.En == RKG_DISP_DESKEN_ON && Lit == 0u && Tdr == RKG_DISP_TDRDESK_RECORDED,
        "target 2, RECORDED, no address for this commit: nothing written, the hold stays (lit 0x%llx, hold %u)",
        (unsigned long long)Lit, Tdr);

  // ---- 标记 NONE：目标 2 三条路径的现行行为不变 ----
  Tdr = RKG_DISP_TDRDESK_NONE;
  Off = 0u;
  En = HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P);
  Check(En == RKG_DISP_DESKEN_ON && P.TdrUsed == 0u && Tdr == RKG_DISP_TDRDESK_NONE,
        "target 2, no reset: visibility on writes enable 1 (got %u)", En);
  Check(HostDeskEnStep(&Tdr, &Off, 1u, RKG_DISP_DESKEN_FLIP_TABLE, &P) == RKG_DISP_DESKEN_ON &&
            HostDeskEnStep(&Tdr, &Off, 0u, RKG_DISP_DESKEN_FLIP_TABLE, &P) == RKG_DISP_DESKEN_OFF && P.TdrUsed == 0u &&
            Tdr == RKG_DISP_TDRDESK_NONE,
        "target 2, no reset: the whole cluster0 table writes the enable bit by visibility");
  Lit = HostDpLit(&Tdr, 1u, 0x40000000u, &P);
  Lit2 = HostDpLit(&Tdr, 0u, 0x40000000u, &P);
  Check(P.En == RKG_DISP_DESKEN_NONE && Lit == 0x40000000u && Lit2 == 0x40000000u && Tdr == RKG_DISP_TDRDESK_NONE,
        "target 2, no reset: the commit lights vp0 with the recorded address as before, visible or not (lit 0x%llx, "
        "0x%llx)", (unsigned long long)Lit, (unsigned long long)Lit2);
  Check(RkgDispCalcDpLitPa(RKG_DISP_TDRDESK_NONE, RKG_DISP_DESKEN_NONE, 0u, &Lit) == 0u && Lit == 0u,
        "target 2, no reset, no address: lit without an address as before");

  // ---- 全部组合：标记置着时只有 ON 交地址；标记取值 0～3（3 不认识，按 OLD）与处置 0～4（4 不认识）各一遍 ----
  Bad = 0u;
  for (T = 0u; T <= 3u; T++) {
    for (E = 0u; E <= 4u; E++) {
      uint32_t C = RkgDispCalcDpLitPa(T, E, 0x40000000u, &Lit);
      uint64_t WantLit = (T == RKG_DISP_TDRDESK_NONE || E == RKG_DISP_DESKEN_ON) ? 0x40000000u : 0u;
      uint32_t WantC = (T != RKG_DISP_TDRDESK_NONE && E == RKG_DISP_DESKEN_ON) ? 1u : 0u;

      if (Lit != WantLit || C != WantC) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u, "target 2 lit address: every hold value 0..3 x action 0..4 (%u mismatch(es))", Bad);
  Check(RkgDispCalcDpLitPa(RKG_DISP_TDRDESK_RECORDED, RKG_DISP_DESKEN_ON, 0x40000000u, NULL) == 1u,
        "target 2 lit address: NULL out still returns the clear decision");
  // 标记置着时纯函数对 REPLAY 永远不回 NONE（照现行点亮会在旧地址上开窗）；未知标记值按 OLD 回 HOLD。
  Check(RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_OLD, 0u, 1u, RKG_DISP_DESKEN_REPLAY, NULL) == RKG_DISP_DESKEN_HOLD &&
            RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_OLD, 0u, 0u, RKG_DISP_DESKEN_REPLAY, NULL) == RKG_DISP_DESKEN_HOLD &&
            RkgDispCalcDeskEnPlan(3u, 0u, 1u, RKG_DISP_DESKEN_REPLAY, NULL) == RKG_DISP_DESKEN_HOLD,
        "target 2: REPLAY while the hold is set never returns NONE");

  // ---- 可见性打开在标记清着时写的那一笔：CLUSTER0 使能 1（与现行同一个写表函数） ----
  Check(RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 1u, W, 2u) != 0u &&
            RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 0u, W, 2u) != 0u,
        "target 2: the cluster0 enable write exists for both values");
}

// =====================================================================================================================
// dp desk close, target 2：目标 2（DP，CLUSTER0 / VP0）各条收尾路径关 CLUSTER0 的纯函数。关窗写表
// （RkgDispCalcDpDeskCloseWrites）是两个使能位清 0（与两个 HDMI 口关桌面窗口同一个纯函数同一组寄存器与位）加
// YRGB_MST 清 0：收尾之后不再有翻页重写这张表，可见性打开只看 MST 非 0 就重开使能位，地址留着就是在已撤下的
// 旧缓冲上开窗。处置（RkgDispCalcDpDeskCloseAction）：使能位、扫描地址与待取走的提交全为 0 时窗口已关净、一笔
// 不写；VP0 在待机时写影子寄存器不等自清；在出帧时写并等提交位自清——确认之后硬件不再读这块缓冲，收尾接着进
// 待机才安全。点亮没有扫描地址时按使能位读回补不写关窗由 RkgDispCalcDpLitCloseNeed 定。
//  CLUSTER0 的窗口块基址 0x1000（WIN_CTRL0 +0x00、YRGB_MST +0x10、CLUSTER_CTRL +0x100，使能位都是 bit0）。
// 开发板实测的场景（design.md 的验证记录）：断开前扫 AFBC 主表面，断开处置不关窗，插回的无扫描地址点亮把旧表
// 扫出来（vopmmu grp0 fault iova 0xa5756200）；这里的输入按这个场景取：窗口开、地址非 0、VP0 在出帧。
// =====================================================================================================================
void
TestDpDeskClose (void)
{
  RKG_DISP_WIN_WRITE W[3];
  uint32_t           We;
  uint32_t           Wm;
  uint32_t           Wc;
  uint32_t           Ws;
  uint32_t           Bad;
  uint32_t           Src;

  Section("dp desk close, target 2");

  // ---- 关窗写表：三笔的偏移、掩码与值（0x1000 bit0 清 0、0x1100 bit0 清 0、0x1010 整字清 0） ----
  Check(RkgDispCalcDpDeskCloseWrites(W, 3u) == RKG_DISP_DPCLOSE_WRITES && W[0].Off == 0x1000u &&
            W[0].Mask == 0x1u && W[0].Val == 0u && W[1].Off == 0x1100u && W[1].Mask == 0x1u && W[1].Val == 0u &&
            W[2].Off == 0x1010u && W[2].Mask == 0xFFFFFFFFu && W[2].Val == 0u,
        "the cluster0 close writes: ctrl0.enable 0 at 0x1000, cluster_ctrl.enable 0 at 0x1100, yrgb_mst 0 at 0x1010");
  Check(RkgDispCalcDpDeskCloseWrites(NULL, 0u) == RKG_DISP_DPCLOSE_WRITES &&
            RkgDispCalcDpDeskCloseWrites(W, 2u) == 0u && RkgDispCalcDpDeskCloseWrites(W, 0u) == 0u,
        "the close writes: NULL out returns the count 3, a short buffer is rejected");
  // 两笔使能位与两个 HDMI 口关桌面窗口同一个纯函数逐笔相同（同一组寄存器与位，不另造实现）。
  Check(RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 0u, W, 2u) == 2u && W[0].Off == 0x1000u &&
            W[1].Off == 0x1100u,
        "the enable pens are the same pens the hdmi ports close their desktop window with");

  // ---- 处置的全部组合：使能、地址、待取走的提交与待机四个输入 16 格 ----
  Bad = 0u;
  for (We = 0u; We <= 1u; We++) {
    for (Wm = 0u; Wm <= 1u; Wm++) {
      for (Wc = 0u; Wc <= 1u; Wc++) {
        for (Ws = 0u; Ws <= 1u; Ws++) {
          uint32_t Got = RkgDispCalcDpDeskCloseAction(We, Wm, Wc, Ws);
          uint32_t Want;

          if (We == 0u && Wm == 0u && Wc == 0u) {
            Want = RKG_DISP_DPCLOSE_SKIP;
          } else if (Ws != 0u) {
            Want = RKG_DISP_DPCLOSE_NOWAIT;
          } else {
            Want = RKG_DISP_DPCLOSE_WAIT;
          }
          if (Got != Want) {
            Bad++;
          }
        }
      }
    }
  }
  Check(Bad == 0u, "the close action truth table: skip only when closed clean, no wait in standby (%u mismatch(es))",
        Bad);
  // 开发板实测的场景：断开前窗口开着、扫 0xa5756200、VP0 在出帧 -> 写并等提交位；确认之后再判一次 -> 已关净。
  Check(RkgDispCalcDpDeskCloseAction(1u, 1u, 0u, 0u) == RKG_DISP_DPCLOSE_WAIT &&
            RkgDispCalcDpDeskCloseAction(0u, 0u, 0u, 0u) == RKG_DISP_DPCLOSE_SKIP,
        "board case: enabled and scanning at 0xa5756200 waits for the commit bit; after the close nothing is written");
  // 可见性关窗只清使能位、地址留着：使能 0 而地址非 0 时仍要写（把地址清 0），不算已关净。
  Check(RkgDispCalcDpDeskCloseAction(0u, 1u, 0u, 0u) == RKG_DISP_DPCLOSE_WAIT &&
            RkgDispCalcDpDeskCloseAction(0u, 1u, 0u, 1u) == RKG_DISP_DPCLOSE_NOWAIT,
        "a closed window with a stale address is not clean: the close writes clear the address");
  Check(strcmp(RkgDispCalcDpCloseActionName(RKG_DISP_DPCLOSE_SKIP), "already closed, nothing written") == 0 &&
            strcmp(RkgDispCalcDpCloseActionName(99u), "unknown") == 0,
        "the action names for the log line");

  // ---- 点亮没有扫描地址时补不写关窗（RkgDispCalcDpLitCloseNeed） ----
  Check(RkgDispCalcDpLitCloseNeed(0u, 0u) == 0u && RkgDispCalcDpLitCloseNeed(0u, 1u) == 1u &&
            RkgDispCalcDpLitCloseNeed(0x40000000u, 1u) == 0u && RkgDispCalcDpLitCloseNeed(0x40000000u, 0u) == 0u,
        "no-address light up: nothing written when closed clean, the close joins the commit when the enable bits "
        "are still set; a light up with an address writes the whole table instead");

  // ---- 源 0、1、2 单独接目标 2 各一遍：收尾关窗之后点亮没有扫描地址不写窗口，第一笔带地址的翻页使能 ----
  // 三个源走同一组纯函数（写窗口的翻页路径不同，判定与写表是同一组）；使能位的开笔取同一个纯函数。
  for (Src = 0u; Src < RKG_DISP_TGT_COUNT; Src++) {
    uint32_t WinEnabled = 1u;     // 收尾之前：窗口开着、扫 0x40000000（光圈 IOVA）、VP0 在出帧
    uint32_t Mst = 1u;
    uint32_t Act;
    uint32_t Need;

    Act = RkgDispCalcDpDeskCloseAction(WinEnabled, Mst, 0u, 0u);
    Need = (Act == RKG_DISP_DPCLOSE_WAIT) ? 1u : 0u;
    // 关窗写表落成之后的读回：使能位与地址都是 0 -> 已关净；点亮（扫描地址 0）读回 0 -> 一笔不写。
    WinEnabled = 0u;
    Mst = 0u;
    Check(Need == 1u && RkgDispCalcDpDeskCloseAction(WinEnabled, Mst, 0u, 0u) == RKG_DISP_DPCLOSE_SKIP &&
              RkgDispCalcDpLitCloseNeed(0u, WinEnabled) == 0u &&
              RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 1u, W, 2u) == 2u && W[0].Val == 0x1u &&
              W[1].Val == 0x1u,
          "source %lu alone on target 2: the teardown closes the window, the no-address light up writes nothing, "
          "the first flip with an address opens it with the enable pens", (unsigned long)Src);
    (void)Need;
  }
}

// =====================================================================================================================
// desk enable after tdr, blue screen：蓝屏画面（SystemDisplayEnable 把三个目标的桌面窗口指到蓝屏缓冲 IOVA 0x01000000）
// 经同一个纯函数取处置（RKG_DISP_DESKEN_BUGCHECK）。蓝屏缓冲映射在 vop_mmu 自管区，不在光圈之内，复位关窗标记置着也
// 照样开窗：任何标记取值（NONE、OLD、RECORDED 与越界值）、任何多平面全关标记与可见状态都回 ON，标记原样、不清多平面
// 全关标记、TdrUsed 为 0。其余五条路径与"不认识的路径回 HOLD"见上面两节。
// =====================================================================================================================
void
TestDeskEnAfterTdrBugcheck (void)
{
  static const uint32_t Holds[] = {RKG_DISP_TDRDESK_NONE, RKG_DISP_TDRDESK_OLD, RKG_DISP_TDRDESK_RECORDED, 3u,
                                   0xFFFFFFFFu};
  RKG_DISP_DESKEN_PLAN  P;
  uint32_t              Bad = 0u;
  uint32_t              Cells = 0u;
  uint32_t              H;
  uint32_t              Off;
  uint32_t              Vis;

  Section("desk enable after tdr, blue screen");

  Check(RKG_DISP_DESKEN_BUGCHECK < RKG_DISP_DESKEN_PATH_COUNT && RKG_DISP_DESKEN_PATH_COUNT == 6u &&
            RKG_DISP_DESKEN_BUGCHECK != RKG_DISP_DESKEN_FLIP_ADDR &&
            RKG_DISP_DESKEN_BUGCHECK != RKG_DISP_DESKEN_FLIP_TABLE &&
            RKG_DISP_DESKEN_BUGCHECK != RKG_DISP_DESKEN_FLIP_RECORD &&
            RKG_DISP_DESKEN_BUGCHECK != RKG_DISP_DESKEN_VIS_OPEN && RKG_DISP_DESKEN_BUGCHECK != RKG_DISP_DESKEN_REPLAY,
        "the blue screen path is a known path of its own (path count %u)", (unsigned)RKG_DISP_DESKEN_PATH_COUNT);

  // ---- 逐个标记取值：回 ON、标记不变、不清多平面全关、TdrUsed 0 ----
  Check(RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_NONE, 0u, 1u, RKG_DISP_DESKEN_BUGCHECK, &P) == RKG_DISP_DESKEN_ON &&
            P.En == RKG_DISP_DESKEN_ON && P.TdrNext == RKG_DISP_TDRDESK_NONE && P.ClearPlaneOff == 0u &&
            P.TdrUsed == 0u,
        "blue screen, no reset hold: enable 1, hold NONE kept (got %u, next %u)", P.En, P.TdrNext);
  Check(RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_OLD, 0u, 1u, RKG_DISP_DESKEN_BUGCHECK, &P) == RKG_DISP_DESKEN_ON &&
            P.TdrNext == RKG_DISP_TDRDESK_OLD && P.ClearPlaneOff == 0u && P.TdrUsed == 0u,
        "blue screen after a reset, before the first flip (hold OLD): the window still opens on the blue screen "
        "buffer, hold OLD kept (got %u, next %u)", P.En, P.TdrNext);
  Check(RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_RECORDED, 0u, 1u, RKG_DISP_DESKEN_BUGCHECK, &P) == RKG_DISP_DESKEN_ON &&
            P.TdrNext == RKG_DISP_TDRDESK_RECORDED && P.ClearPlaneOff == 0u && P.TdrUsed == 0u,
        "blue screen with hold RECORDED: enable 1, hold RECORDED kept (got %u, next %u)", P.En, P.TdrNext);
  Check(RkgDispCalcDeskEnPlan(0xFFFFFFFFu, 0u, 1u, RKG_DISP_DESKEN_BUGCHECK, &P) == RKG_DISP_DESKEN_ON &&
            P.TdrNext == 0xFFFFFFFFu && P.ClearPlaneOff == 0u && P.TdrUsed == 0u,
        "blue screen with an unknown hold value 0xFFFFFFFF: enable 1, the value is left as it is (next 0x%x)",
        P.TdrNext);
  Check(RkgDispCalcDeskEnPlan(3u, 1u, 0u, RKG_DISP_DESKEN_BUGCHECK, NULL) == RKG_DISP_DESKEN_ON,
        "blue screen with hold value 3, plane-off hold set, source hidden, NULL plan: enable 1");

  // ---- 全组合：标记 5 种 × 多平面全关 0/1 × 可见 0/1 ----
  for (H = 0u; H < (uint32_t)(sizeof(Holds) / sizeof(Holds[0])); H++) {
    for (Off = 0u; Off < 2u; Off++) {
      for (Vis = 0u; Vis < 2u; Vis++) {
        uint32_t En = RkgDispCalcDeskEnPlan(Holds[H], Off, Vis, RKG_DISP_DESKEN_BUGCHECK, &P);

        Cells++;
        if (En != RKG_DISP_DESKEN_ON || P.En != RKG_DISP_DESKEN_ON || P.TdrNext != Holds[H] || P.ClearPlaneOff != 0u ||
            P.TdrUsed != 0u) {
          Bad++;
        }
      }
    }
  }
  Check(Cells == 20u && Bad == 0u, "blue screen: %u cells (hold x plane-off x visible), %u mismatch(es)", Cells, Bad);

  // ---- 按读改包装的写法推进标记：蓝屏一支之后标记仍是 OLD，复位之后的其它路径照旧不开窗 ----
  {
    uint32_t Tdr = RKG_DISP_TDRDESK_OLD;
    uint32_t PlaneOff = 1u;
    uint32_t En = HostDeskEnStep(&Tdr, &PlaneOff, 1u, RKG_DISP_DESKEN_BUGCHECK, &P);

    Check(En == RKG_DISP_DESKEN_ON && Tdr == RKG_DISP_TDRDESK_OLD && PlaneOff == 1u,
          "blue screen step: both holds unchanged (hold %u, plane off %u)", Tdr, PlaneOff);
    En = HostDeskEnStep(&Tdr, &PlaneOff, 1u, RKG_DISP_DESKEN_VIS_OPEN, &P);
    Check(En == RKG_DISP_DESKEN_HOLD && Tdr == RKG_DISP_TDRDESK_OLD,
          "after the blue screen path, visibility on still keeps the window closed (got %u)", En);
  }

  Check(strcmp(RkgDispCalcDeskEnPathName(RKG_DISP_DESKEN_BUGCHECK), "blue screen buffer") == 0 &&
            strcmp(RkgDispCalcDeskEnPathName(RKG_DISP_DESKEN_REPLAY), "rewrite from the recorded main surface") == 0 &&
            strcmp(RkgDispCalcDeskEnPathName(RKG_DISP_DESKEN_PATH_COUNT), "unknown path") == 0,
        "path names: blue screen buffer; the old paths and the unknown path unchanged");
}

// D64：第一个口的白名单、按快照时钟的扰码初状态与 SCDC 守护的放行。
// 白名单这一张只加 0x0FC 与 0x960 两项、都只写：写通过、读回 WRITE_ONLY（只写不读）；原有各项、三个挂死偏移
// （含读 0x148 挂死那一组）与整窗的规模核对在 D 段前面那条已经钉住，这里另核新加的两项与规模从 18/17 变 18/19。
// 扰码初状态：接管快照的时钟 > 340 000 记"开"、否则（含 0）记"关"；输入用板上真实值 148 500 kHz、
// Pixio 的 4K60 字符率 594 000 与读回不可用的 0。
// 守护的放行：FirstPortModeset × Port0ScdcWatch 由 RkgDispCalcPort0ScdcWatch 判（只看开关），扰码状态那一维
// 合 RkgDispCalcScdcWatchStep 一起核对，一次 DDC 事务只在开关非 0 且状态"开"时发生。
void
TestPort0ScdcWatch (void)
{
  uint32_t Fpm;
  uint32_t Watch;
  uint32_t State;
  uint32_t Next;
  uint32_t Gate;
  uint32_t Step;
  uint32_t Eligible;
  uint32_t Want;
  uint32_t Bad;
  uint32_t ReadOk;
  uint32_t WriteOk;
  uint32_t i;

  Section("DSP-HDMI-P0SW port0 scdc watch");

  // ---- 白名单新加的两项：写通过、读回"只写" ----
  Check(RkgDispCalcHdmi0Access(0x0FCu, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
        RkgDispCalcHdmi0Access(0x960u, 1u) == RKG_DISP_HDMI0_ACCESS_OK,
        "0x0fc (i2cm wrdata) and 0x960 (scramb_config0) are writable on port 0");
  Check(RkgDispCalcHdmi0Access(0x0FCu, 0u) == RKG_DISP_HDMI0_ACCESS_WRITE_ONLY &&
        RkgDispCalcHdmi0Access(0x960u, 0u) == RKG_DISP_HDMI0_ACCESS_WRITE_ONLY,
        "both new offsets read back write-only: the access check refuses the read the same way it refuses 0xec");
  Check(strcmp(RkgDispCalcHdmi0AccessName(RkgDispCalcHdmi0Access(0x960u, 0u)), "write-only register") == 0 &&
        strcmp(RkgDispCalcHdmi0AccessName(RkgDispCalcHdmi0Access(0x0FCu, 0u)), "write-only register") == 0,
        "reading them prints the write-only reason, so no path can read 0x960 / 0xfc back");

  // ---- 原有各项与三个挂死偏移结果不变 ----
  // 0xEC 仍只写不读、0x0B0 与 0x10C 仍只读、0x40 / 0x148 / 0x804 读写都挂死：这一张没有动它们的结论。
  Check(RkgDispCalcHdmi0Access(0x0ECu, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
        RkgDispCalcHdmi0Access(0x0ECu, 0u) == RKG_DISP_HDMI0_ACCESS_WRITE_ONLY,
        "0xec is still write-only as before this card");
  Bad = 0u;
  {
    static const uint32_t kHang[] = { 0x040u, 0x148u, 0x804u };
    for (i = 0u; i < (uint32_t)(sizeof(kHang) / sizeof(kHang[0])); i++) {
      if (RkgDispCalcHdmi0Access(kHang[i], 0u) != RKG_DISP_HDMI0_ACCESS_HANG ||
          RkgDispCalcHdmi0Access(kHang[i], 1u) != RKG_DISP_HDMI0_ACCESS_HANG) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u, "the three hang offsets (0x40, the read-0x148 group, 0x804) are still refused both ways "
        "(violations %u)", Bad);

  // ---- 整窗规模：加 0x0FC 与 0x960 两项只写之后是 18 / 19；音频、八个 DRM 信息帧字与三个 VSI 内容字之后是 34 / 41 ----
  // 音频使可读 +5（0x044、0x820、0xE20、0xE40、0xE44）、可写 +11（这五项与六个只写偏移）；DRM 的八个字与
  // VSI 的 0xBC0/0xBC4/0xBC8 读写都放行；0x040 仍不在白名单里。
  ReadOk = 0u;
  WriteOk = 0u;
  for (i = 0u; i < 0x4000u; i += 4u) {
    if (RkgDispCalcHdmi0Access(i, 0u) == RKG_DISP_HDMI0_ACCESS_OK) {
      ReadOk++;
    }
    if (RkgDispCalcHdmi0Access(i, 1u) == RKG_DISP_HDMI0_ACCESS_OK) {
      WriteOk++;
    }
  }
  Check(ReadOk == 34u && WriteOk == 41u,
        "whitelist size over the 16 KiB window after the audio offsets, eight drm words and three vsi words: "
        "%u readable, %u writable (want 34 / 41)", ReadOk, WriteOk);

  // ---- 按快照时钟的扰码初状态 ----
  // 期望钉字面量（开 = 1、关 = 0），输入用板上真实时钟与两个边界。
  Check(RkgDispCalcLinkStateFromSnapClock(148500u) == RKG_DISP_LINK_STATE_OFF,
        "the board's port 0 snapshot 148500 khz is at or below 340 mhz, so the scrambler starts off (linkr)");
  Check(RkgDispCalcLinkStateFromSnapClock(594000u) == RKG_DISP_LINK_STATE_ON,
        "a 4k60 firmware takeover at 594000 khz starts scrambling: edk2 always enables the scrambler above 340 mhz");
  Check(RkgDispCalcLinkStateFromSnapClock(0u) == RKG_DISP_LINK_STATE_OFF,
        "snapshot clock 0 (vp2 readback not usable) starts off, not unknown: no scramble to defend");
  Check(RkgDispCalcLinkStateFromSnapClock((uint32_t)RKG_DISP_EDID_LINK_DEFAULT_KHZ) == RKG_DISP_LINK_STATE_OFF,
        "exactly the 340000 khz threshold is off (the plan scrambles only above it)");
  Check(RkgDispCalcLinkStateFromSnapClock((uint32_t)RKG_DISP_EDID_LINK_DEFAULT_KHZ + 1u) == RKG_DISP_LINK_STATE_ON,
        "one khz above the threshold is on, the same boundary the link plan uses");

  // ---- 守护放行：FirstPortModeset × Port0ScdcWatch × 扰码状态 逐项核对 ----
  // 一次 DDC 事务要同时满足：Port0ScdcWatch 放行这一拍，且守护那一份判据在这一拍的扰码状态下不整拍跳过。
  // FirstPortModeset 不影响任何一格（它只决定状态从链路设置还是快照时钟来）；Linkr 的快照状态是"关"，所以
  // 缺省配置（Fpm = 0、Watch = 1、状态"关"）这一格合起来是 0：对第一个口一次 DDC 事务都不发。
  Bad = 0u;
  for (Fpm = 0u; Fpm <= 1u; Fpm++) {
    for (Watch = 0u; Watch <= 1u; Watch++) {
      for (State = 0u; State < RKG_DISP_LINK_STATE_COUNT; State++) {
        Gate = RkgDispCalcPort0ScdcWatch(Fpm, Watch);
        Step = RkgDispCalcScdcWatchStep(State, 1u, 0u, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Next);
        Eligible = (Gate != 0u && Step != RKG_DISP_WATCH_SKIP) ? 1u : 0u;
        Want = (Watch != 0u && State == RKG_DISP_LINK_STATE_ON) ? 1u : 0u;
        Check(Eligible == Want,
              "fpm %u, Port0ScdcWatch %u, state %u: one ddc transaction %u (want %u)", Fpm, Watch, State,
              Eligible, Want);
        if (Eligible != Want) {
          Bad++;
        }
      }
    }
  }
  Check(Bad == 0u, "the port 0 watch is released iff Port0ScdcWatch is on and the scrambler state is on, over "
        "all 12 cells (violations %u)", Bad);
  // 开关关掉时，无论状态哪一档都连状态都不取、整拍不跑（默认 Linkr 那一路即便误开守护也是关，这里补一条直接证据）。
  Check(RkgDispCalcPort0ScdcWatch(0u, 0u) == 0u && RkgDispCalcPort0ScdcWatch(1u, 0u) == 0u,
        "Port0ScdcWatch = 0 blocks the port 0 beat for both FirstPortModeset values");
  Check(RkgDispCalcPort0ScdcWatch(0u, 1u) == 1u && RkgDispCalcPort0ScdcWatch(1u, 1u) == 1u,
        "Port0ScdcWatch = 1 releases the beat regardless of FirstPortModeset (the state gate inside still skips off)");
}

// D76：SCDC 守护的 EDID 门判。端口 × FirstPortModeset × 有没有有效 EDID × 声没声明 SCDC 逐格核对。
void
TestScdcWatchEdidGate (void)
{
  uint32_t Port;
  uint32_t Fpm;
  uint32_t HasEdid;
  uint32_t ScdcPresent;
  uint32_t Skip;
  uint32_t Want;

  Section("DSP-HDMI-H20 scdc watch edid gate");

  for (Port = RKG_DISP_PORT0; Port <= RKG_DISP_PORT1; Port++) {
    for (Fpm = 0u; Fpm <= 1u; Fpm++) {
      for (HasEdid = 0u; HasEdid <= 1u; HasEdid++) {
        for (ScdcPresent = 0u; ScdcPresent <= 1u; ScdcPresent++) {
          Skip = RkgDispCalcScdcWatchSkip(Port, Fpm, HasEdid, ScdcPresent);
          if (Port == RKG_DISP_PORT0 && HasEdid == 0u) {
            Want = (Fpm != 0u) ? 1u : 0u;
          } else {
            Want = (ScdcPresent == 0u) ? 1u : 0u;
          }
          Check(Skip == Want, "port %u, FirstPortModeset %u, has edid %u, scdc declared %u: skip %u (want %u)",
                Port, Fpm, HasEdid, ScdcPresent, Skip, Want);
        }
      }
    }
  }

  // 开发板实测：Linkr 的 256 字节 EDID 没有论坛块，Pixio 的 384 字节 EDID 声明 SCDC。
  // 拔下 Pixio 到 Linkr 的 EDID 读入之前 HasEdid = 0，两段时间都不能访问第一个口的 SCDC。
  Check(RkgDispCalcScdcWatchSkip(RKG_DISP_PORT0, 1u, 0u, 0u) == 1u &&
        RkgDispCalcScdcWatchSkip(RKG_DISP_PORT0, 1u, 1u, 0u) == 1u,
        "the board's Pixio-to-Linkr transition skips both the empty-edid window and Linkr's 256-byte no-scdc edid");
  Check(RkgDispCalcScdcWatchSkip(RKG_DISP_PORT0, 0u, 0u, 0u) == 0u &&
        RkgDispCalcScdcWatchSkip(RKG_DISP_PORT0, 1u, 1u, 1u) == 0u,
        "the no-edid-reader exception remains, and Pixio's 384-byte scdc edid releases the watch");
  Check(RkgDispCalcScdcWatchSkip(RKG_DISP_PORT1, 0u, 0u, 0u) == 1u &&
        RkgDispCalcScdcWatchSkip(RKG_DISP_PORT1, 1u, 1u, 0u) == 1u &&
        RkgDispCalcScdcWatchSkip(RKG_DISP_PORT1, 0u, 0u, 1u) == 0u,
        "port 1 still depends only on the scdc declaration, not FirstPortModeset or has edid");
}

// =====================================================================================================================
// D65：第二个口 4K60 的四项判定，输入取板上原文：
//   * 读到的字节怎样判有效：板上 SCDC 读回的旧字节（2f 的 0x90 = Pixio EDID 末字节、3a 的 0x4f、2d 的 0x00）与规范里
//     的合法值逐个判；守护先判合不合规范再判健康，旧字节既不触发每秒重写，也不再被判成"好"。
//   * 写 0x20 的取值：不论读到什么，写进去的只有 0x02、0x03、0x00（读改写在板上写进过 0x93 与 0x4c）。
//   * 关输出的步骤顺序：端口 1 关停表里关链路排在关图层、撤回 VP1、PHY 复位之前；恢复时 VP1 仍点着先走关停表。
//   * 扰码状态的初值：回退开关缺省（600000）起"未知"、297000 起"关"；"未知"下声明 SCDC 的 Pixio 第一次按 1080p60
//     点亮要关源端扰码并清 0x20，不声明的 Linkr 零写入。
//   * 0xE04 现场读错误计数之前的前提：口关着（lit 0， ClocksOn 不看）或 hdmi1 三路时钟没全开时整段不做；输入用
//     板上单口时段的 lit 0 与那次被拒查询的 cmu_status 0x0000026a，另核三档名表。
void
TestHdmi20Rework (void)
{
  // 板上读回的三项（0x20、0x21、0x40）：2f 重读 EDID 之后、3a 换 4K50 之后、2d 开机后第一次进 4K60。
  static const uint32_t kBoardReads[][3] = {
    { 0x90u, 0x90u, 0x90u }, { 0x4Fu, 0x4Fu, 0x4Fu }, { 0x00u, 0x00u, 0x00u },
  };
  // 上面三组：先判合规范，前两组判不出健康（只读、不重写），第三组字节都合规范、按"配置位丢了"重写
  static const uint32_t kBoardHealth[] = {
    RKG_DISP_WATCH_READ_INVALID, RKG_DISP_WATCH_READ_INVALID, RKG_DISP_SCDC_HEALTH_CFG_LOST,
  };
  static const uint32_t kBoardStep[] = { RKG_DISP_WATCH_READ, RKG_DISP_WATCH_READ, RKG_DISP_WATCH_REWRITE };
  // 寄存器号、读数、期望（1 = 合规范）。0x40 与错误计数不判
  static const uint32_t kValid[][3] = {
    { 0x01u, 0x01u, 1u }, { 0x01u, 0x90u, 0u }, { 0x01u, 0x00u, 0u }, { 0x01u, 0x4Fu, 0u }, { 0x01u, 0x02u, 0u },
    { 0x20u, 0x00u, 1u }, { 0x20u, 0x01u, 1u }, { 0x20u, 0x02u, 1u }, { 0x20u, 0x03u, 1u },
    { 0x20u, 0x90u, 0u }, { 0x20u, 0x93u, 0u }, { 0x20u, 0x4Fu, 0u }, { 0x20u, 0x4Cu, 0u }, { 0x20u, 0xFCu, 0u },
    { 0x21u, 0x00u, 1u }, { 0x21u, 0x01u, 1u }, { 0x21u, 0x90u, 0u }, { 0x21u, 0x4Fu, 0u }, { 0x21u, 0x02u, 0u },
    { 0x40u, 0x00u, 1u }, { 0x40u, 0x0Fu, 1u }, { 0x40u, 0x4Fu, 1u }, { 0x40u, 0x90u, 1u }, { 0x40u, 0xFFu, 1u },
    { 0x50u, 0xFFu, 1u }, { 0x55u, 0x80u, 1u },
  };
  // 板上 SOC_STATUS1：Pixio 接着（bit24 = 1）与真的掉了 HPD（bit24 = 0）
  static const uint32_t kSocConnected = 0x1DFF2240u;
  static const uint32_t kSocDropped = 0x00DF2240u;
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Pk;
  RKG_DISP_EDID_INFO   Lk;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  uint32_t             Steps[12];
  uint32_t             N;
  uint32_t             Got;
  uint32_t             Next;
  uint32_t             Bad;
  uint32_t             HpdRaw;
  uint32_t             State;
  uint32_t             iLink = 0xFFu;
  uint32_t             iLayer = 0xFFu;
  uint32_t             iVp = 0xFFu;
  uint32_t             iPhy = 0xFFu;
  uint32_t             i;

  Section("DSP-HDMI-H20 hdmi20 rework");

  // ---- 读到的字节怎样判有效 ----
  Check(kEdidPixio[sizeof(kEdidPixio) - 1u] == 0x90u, "the stale byte 0x90 the scdc reads returned equals the last byte of "
        "the board pixio edid (0x%02x): the reads handed back the previous ddc byte", kEdidPixio[sizeof(kEdidPixio) - 1u]);
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kValid) / sizeof(kValid[0])); i++) {
    Got = RkgDispCalcScdcByteValid(kValid[i][0], kValid[i][1]);
    Bad += (Got != kValid[i][2]) ? 1u : 0u;
    Check(Got == kValid[i][2], "scdc offset 0x%02x read 0x%02x -> valid %u (want %u)", kValid[i][0], kValid[i][1], Got,
          kValid[i][2]);
  }
  Check(Bad == 0u, "26 readings: version only 1, tmds_config bits 7:2 and scrambler status bits 7:1 must be 0, status "
        "flags and error counters not judged (violations %u)", Bad);
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kBoardReads) / sizeof(kBoardReads[0])); i++) {
    Got = RkgDispCalcScdcWatchHealth(kBoardReads[i][0], kBoardReads[i][1], kBoardReads[i][2]);
    Next = 0xAAAAAAAAu;
    N = RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, Got, 0u, 84u, &Next);
    Bad += (Got != kBoardHealth[i] || N != kBoardStep[i]) ? 1u : 0u;
    Check(Got == kBoardHealth[i] && N == kBoardStep[i], "board reading 0x20 0x%02x, 0x21 0x%02x, 0x40 0x%02x -> health "
          "0x%02x step %u (want 0x%02x step %u), streak 84 -> %u", kBoardReads[i][0], kBoardReads[i][1],
          kBoardReads[i][2], Got, N, kBoardHealth[i], kBoardStep[i], Next);
  }
  Check(Bad == 0u, "the stale 0x90 no longer rewrites every beat and the stale 0x4f no longer reads as healthy (violations "
        "%u)", Bad);
  Check(RkgDispCalcScdcHealth(0x4Fu, 0x4Fu, 0x4Fu) == RKG_DISP_SCDC_HEALTH_OK &&
        RkgDispCalcScdcHealth(0x90u, 0x90u, 0x90u) == RKG_DISP_SCDC_HEALTH_CFG_LOST,
        "without the validity step the same board bytes judge as ok (0x4f) and lost (0x90): that is the board behaviour");
  Check(RkgDispCalcScdcWatchHealth(0x03u, 0x01u, 0x0Fu) == RKG_DISP_SCDC_HEALTH_OK &&
        RkgDispCalcScdcWatchHealth(0x03u, 0x01u, 0x4Fu) == RKG_DISP_SCDC_HEALTH_OK &&
        RkgDispCalcScdcWatchHealth(0x03u, 0x00u, 0x0Fu) == RKG_DISP_SCDC_HEALTH_NOT_SCRAMB &&
        RkgDispCalcScdcWatchHealth(0x03u, 0x01u, 0x07u) == RKG_DISP_SCDC_HEALTH_LANES,
        "readings inside the definition keep the old health order (0x40 bits 7:4 from an hdmi 2.1 sink do not matter)");

  // ---- 写 0x20 的取值：读改写会写出板上那两个值，新写法只有三个固定值 ----
  Check((0x90u | 0x03u) == 0x93u && ((0x4Fu & ~0x03u) == 0x4Cu) &&
        RkgDispCalcScdcTmdsWrite(1u, 1u) == 0x02u && RkgDispCalcScdcTmdsWrite(1u, 0u) == 0x03u &&
        RkgDispCalcScdcTmdsWrite(0u, 0u) == 0x00u,
        "read-modify-write turned the stale 0x90 into 0x93 and 0x4f into 0x4c (board 2f and 12b); the writes are now "
        "0x02 -> 0x03 to scramble and 0x00 to clear, whatever was read");

  // ---- 关输出的步骤顺序：关链路在关图层、撤回 VP1、PHY 复位之前 ----
  N = RkgDispCalcPowerSteps(1u, 0u, 0u, Steps, 12u);
  for (i = 0u; i < N; i++) {
    iLink = (Steps[i] == RKG_DISP_PWR_STEP_LINK_OFF) ? i : iLink;
    iLayer = (Steps[i] == RKG_DISP_PWR_STEP_LAYER_OFF) ? i : iLayer;
    iVp = (Steps[i] == RKG_DISP_PWR_STEP_VP_OFF) ? i : iVp;
    iPhy = (Steps[i] == RKG_DISP_PWR_STEP_PHY_OFF) ? i : iPhy;
  }
  Check(N == 6u && Steps[0] == RKG_DISP_PWR_STEP_AVMUTE_ON && iLink == 1u && iLink < iLayer && iLayer < iVp && iVp < iPhy,
        "port 1 off (d3, unplug, topology change and stop device all use this table): avmute first, link off at %u, layer off %u, "
        "vp off %u, phy off %u (vp off gates ipi/vidqp off: board cmu_status 0x25a, off bits 0x0a)", iLink, iLayer, iVp,
        iPhy);
  // 关链路那一拍在 4K60 下要做的事：源端关扰码 + 写显示器 0x20 = 0。模拟拔线（HdmiTestMask = 2）时守护读的 HPD 是低，
  // 但关链路按原始电平判，Pixio 实际还接着，照样清。
  HpdRaw = (kSocConnected >> 24) & 1u;
  Check(RkgDispCalcHpdMasked(HpdRaw, 0x2u, 1u) == 0u &&
        RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_ON, 0u, 1u, HpdRaw) ==
          (RKG_DISP_LINK_STEP_SCRAMB_OFF | RKG_DISP_LINK_STEP_SCDC_CLEAR),
        "4k60 link off with the simulated unplug: masked hpd 0 but raw hpd %u (soc_status1 0x%08x), so scramb_config0 = 0 "
        "and the sink 0x20 is cleared", HpdRaw, kSocConnected);
  HpdRaw = (kSocDropped >> 24) & 1u;
  Check(RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_ON, 0u, 1u, HpdRaw) == RKG_DISP_LINK_STEP_SCRAMB_OFF,
        "4k60 link off with hpd really low (soc_status1 0x%08x): only scramb_config0 = 0, the unplugged sink is left",
        kSocDropped);

  // ---- 扰码状态的初值与第一次点亮 ----
  Check(RkgDispCalcPort1LinkStateInit(600000u) == RKG_DISP_LINK_STATE_UNKNOWN &&
        RkgDispCalcPort1LinkStateInit(340001u) == RKG_DISP_LINK_STATE_UNKNOWN &&
        RkgDispCalcPort1LinkStateInit(340000u) == RKG_DISP_LINK_STATE_OFF &&
        RkgDispCalcPort1LinkStateInit(297000u) == RKG_DISP_LINK_STATE_OFF &&
        RkgDispCalcPort1LinkStateInit(25000u) == RKG_DISP_LINK_STATE_OFF &&
        RkgDispCalcPort1LinkStateInit(0u) == RKG_DISP_LINK_STATE_OFF,
        "port 1 starts unknown when the switch lets high rates through (600000 default, 340001) and off at 340000, "
        "297000 (the board fallback), 25000 and 0");
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  N = 0u;
  Got = RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N);
  N = 0u;
  Got |= RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Lk, Modes, RKG_DISP_EDID_MAX_MODES, &N);
  Check(Got == RKG_DISP_EDID_OK && Pk.HfScdcPresent == 1u && Lk.HfScdcPresent == 0u,
        "board edids: pixio declares scdc %u, linkr %u", Pk.HfScdcPresent, Lk.HfScdcPresent);
  State = RkgDispCalcPort1LinkStateInit(600000u);
  HpdRaw = (kSocConnected >> 24) & 1u;
  Check(RkgDispCalcLinkSteps(State, 0u, 0u, HpdRaw) == RKG_DISP_LINK_STEP_NONE,
        "default switch, first 1080p60 light before the edid read (scdc not known yet): zero write, state stays unknown");
  Check(RkgDispCalcLinkSteps(State, 0u, Pk.HfScdcPresent, HpdRaw) ==
          (RKG_DISP_LINK_STEP_SCRAMB_OFF | RKG_DISP_LINK_STEP_SCDC_CLEAR),
        "default switch, pixio after the edid read at 1080p60: scramb_config0 = 0 and the sink 0x20 = 0 (what the driver "
        "restart left in 7c/7d is cleared, steps 0x%x)", RkgDispCalcLinkSteps(State, 0u, Pk.HfScdcPresent, HpdRaw));
  Check(RkgDispCalcLinkSteps(State, 0u, Lk.HfScdcPresent, HpdRaw) == RKG_DISP_LINK_STEP_NONE,
        "default switch, linkr (no scdc) at 1080p60: zero write, the write sequence of the default boot is unchanged");
  Check(RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_OFF, 0u, Pk.HfScdcPresent, HpdRaw) == RKG_DISP_LINK_STEP_NONE,
        "after that clear the state is off: the next 1080p60 light on pixio is a zero write again");
  State = RkgDispCalcPort1LinkStateInit(297000u);
  Check(RkgDispCalcLinkSteps(State, 0u, Pk.HfScdcPresent, HpdRaw) == RKG_DISP_LINK_STEP_NONE,
        "switch 297000: pixio at 1080p60 is a zero write from the start, the same as before this rework");
  Check(RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_UNKNOWN, 1u, Pk.HfScdcPresent, HpdRaw) ==
          (RKG_DISP_LINK_STEP_SCRAMB_ON | RKG_DISP_LINK_STEP_SCDC_SET) &&
        RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_UNKNOWN, 1u, 0u, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Next) ==
          RKG_DISP_WATCH_SKIP,
        "from unknown straight to 4k60: the full enable, no rewrite offer, and the watch skips until the state is on");

  // ---- 恢复：VP1 仍点着先走关停表，本口时钟关着时守护跳过这一拍 ----
  N = RkgDispCalcPowerSteps(1u, 1u, RKG_DISP_PWR_F_OFF | RKG_DISP_PWR_F_LIT, Steps, 12u);
  Check(N == 10u && Steps[0] == RKG_DISP_PWR_STEP_AVMUTE_ON && Steps[1] == RKG_DISP_PWR_STEP_LINK_OFF &&
        Steps[3] == RKG_DISP_PWR_STEP_VP_OFF && Steps[6] == RKG_DISP_PWR_STEP_CHECK && Steps[7] == RKG_DISP_PWR_STEP_PROGRAM,
        "board dispresume at 4k60 (hdmi1_free 0x00060028 miss on the driver's own enable bit): the port 1 recovery "
        "withdraws vp1 before the full preflight (%u steps)", N);
  Check(RkgDispCalcPort1StartClearHdmi1(0x00060028u) == 0x00060008u,
        "the enable bit the miss was about is hdmi1_en (0x00060028 -> 0x00060008 when cleared)");
  Next = 0xAAAAAAAAu;
  Check(RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, RKG_DISP_WATCH_CLOCK_OFF, 0u, 40u, &Next) ==
          RKG_DISP_WATCH_SKIP && Next == 0u,
        "watch beat while the port clocks are off (board 10e: cmu_status 0x25a, streak 40): skip, streak %u", Next);

  // ---- 0xE04 现场读错误计数之前的前提（RkgDispCalcScdcErrSkip）：口关着或 hdmi1 三路时钟没全开时整段不做，四格错误
  // 计数按"没有读"报；口点着且时钟全开时才交给 RkgDispCalcScdcErrReadGate 的真值表。两个输入四种组合逐格钉住，
  // 时钟一格按板上读数经 RkgDispCalcHdmiQpCmuClocksOn 现算（本文件不另判 off 位）：
  //   口关着：板上把目标 1 移出拓扑之后第二个口已关（"port 1 off: link off, layer closed, vp restored"），lit 0，
  //         期间 gpudiag link 读到的 cmu_status 是 0x0000026a（三路都关，off 位 0x2a），改动之前那一拍写的是 E 行；
  //   出图时：控制器配置的时钟守卫每次都读到 0x00000255（三路全开）。
  Check(RkgDispCalcScdcErrSkip(0u, RkgDispCalcHdmiQpCmuClocksOn(0x0000026au)) == RKG_DISP_SCDC_ERR_SKIP_PORT_OFF &&
            RkgDispCalcScdcErrSkip(0u, RkgDispCalcHdmiQpCmuClocksOn(0x00000255u)) == RKG_DISP_SCDC_ERR_SKIP_PORT_OFF,
        "port off (board: lit 0 after the topology dropped target 1): skip = port off whatever the clocks are, the "
        "clock input is not looked at (board cmu_status 0x26a off and 0x255 on)");
  Check(RkgDispCalcScdcErrSkip(1u, RkgDispCalcHdmiQpCmuClocksOn(0x0000026au)) == RKG_DISP_SCDC_ERR_SKIP_CLOCK_OFF &&
            RkgDispCalcScdcErrSkip(1u, 0u) == RKG_DISP_SCDC_ERR_SKIP_CLOCK_OFF,
        "lit with the clocks off (board cmu_status 0x0000026a of the refused query, and the raw 0): skip = clock off, "
        "no ddc transaction and no controller window");
  Check(RkgDispCalcScdcErrSkip(1u, RkgDispCalcHdmiQpCmuClocksOn(0x00000255u)) == RKG_DISP_SCDC_ERR_SKIP_NONE &&
            RkgDispCalcScdcErrSkip(1u, 1u) == RKG_DISP_SCDC_ERR_SKIP_NONE &&
            RkgDispCalcScdcErrSkip(0u, 1u) == RKG_DISP_SCDC_ERR_SKIP_PORT_OFF,
        "lit with the clocks on (board 0x00000255): read allowed, the read gate truth table decides next; the raw "
        "inputs repeat the four cells");
  Check(strcmp(RkgDispCalcScdcErrSkipName(RKG_DISP_SCDC_ERR_SKIP_NONE), "read allowed") == 0 &&
            strcmp(RkgDispCalcScdcErrSkipName(RKG_DISP_SCDC_ERR_SKIP_PORT_OFF), "not read: the port is off") == 0 &&
            strcmp(RkgDispCalcScdcErrSkipName(RKG_DISP_SCDC_ERR_SKIP_CLOCK_OFF),
                   "not read: the hdmi clocks are off") == 0 &&
            strcmp(RkgDispCalcScdcErrSkipName(RKG_DISP_SCDC_ERR_SKIP_COUNT), "unknown") == 0 &&
            strcmp(RkgDispCalcScdcErrSkipName(0xFFFFFFFFu), "unknown") == 0,
        "skip names: the three codes print as pinned (the query log line embeds them) and values past the table "
        "print \"unknown\"");

  // ---- 0x50～0x55 的拆解（RkgDispCalcScdcErrCounts）：高字节 bit7 = SCDC_CHANNEL_VALID，其余 [6:0] 是计数的
  // [14:8]，计数 15 位（参考 drm_scdc.h）。这六个字节按边界值输入：
  // 0x88/0x00 = 2048（旧口径只取 [2:0]，得 0）、0xFF/0xFF = 0x7FFF（满值）、0x7F/0xFF 的有效位为 0（计数位全 1 也不报）。
  {
    uint32_t L0 = 0u;
    uint32_t L1 = 0u;
    uint32_t L2 = 0u;
    uint32_t Valid;

    Valid = RkgDispCalcScdcErrCounts(0x00u, 0x88u, 0xFFu, 0xFFu, 0xFFu, 0x7Fu, &L0, &L1, &L2);
    Check(Valid == 0x3u && L0 == 0x800u && L1 == 0x7FFFu && L2 == 0xFFFFFFFFu,
          "scdc error counts: 0x88/0x00 = 0x%x (15-bit, was 0 when only [2:0] was kept), 0xff/0xff = 0x%x, valid bit "
          "clear with 0x7f/0xff -> invalid marker 0x%x (valid map 0x%x)", L0, L1, L2, Valid);
    Valid = RkgDispCalcScdcErrCounts(0x12u, 0x80u, 0x00u, 0x80u, 0x34u, 0xC5u, &L0, &L1, &L2);
    Check(Valid == 0x7u && L0 == 0x12u && L1 == 0u && L2 == 0x4534u,
          "scdc error counts: 0x80/0x12 = 0x12, 0x80/0x00 = 0, 0xc5/0x34 = 0x4534 (high [6:0] = 0x45)");
    Check(RkgDispCalcScdcErrCounts(0u, 0x80u, 0u, 0x80u, 0u, 0x80u, NULL, &L1, &L2) == 0u,
          "scdc error counts: a NULL output is refused (valid map 0)");
  }
}

// =====================================================================================================================
// DPA-OUT-TGT-MODE 目标 2（DP）的模式表：V0PLL 选频、DP 判据与三份真实 EDID
// =====================================================================================================================
// V0PLL 的期望值由 test\dp_v0pll_ref.py 按 rk3588_pll_rates 的 72 个频点与分频 1～128 算出（取舍规则与
// RkgDispCalcV0pllPick 相同：输出不超过 600 MHz、误差不超过 0.5%，误差最小 → 分频小 → 表里靠前）；误差列是
// 百万分比（0.017% = 170 ppm）。带宽的判据是像素时钟 × 3 <= 通道数 × 速率（RBR 162000、HBR 270000、
// HBR2 540000、HBR3 810000 kHz）。EDID 的三份输入是开发板实测的字节（见本文件前部的数组与 D32 的来源注释）。
void
TestDpMode (void)
{
  static const struct {
    uint32_t ClockKhz;
    uint32_t RateHz;
    uint32_t P;
    uint32_t M;
    uint32_t S;
    int32_t  K;
    uint32_t Div;
    uint32_t DclkHz;
    uint32_t ErrPpm;
  } V0[] = {
    { 25175u, 2064000000u, 2u, 344u, 1u, 0, 82u, 25170731u, 170u },
    { 65000u, 1560000000u, 2u, 260u, 1u, 0, 24u, 65000000u, 0u },
    { 108000u, 216000000u, 2u, 288u, 4u, 0, 2u, 108000000u, 0u },
    { 138500u, 1800000000u, 2u, 300u, 1u, 0, 13u, 138461538u, 278u },
    { 148500u, 594000000u, 2u, 198u, 2u, 0, 4u, 148500000u, 0u },
    { 154000u, 1848000000u, 2u, 308u, 1u, 0, 12u, 154000000u, 0u },
    { 241500u, 722534400u, 8u, 963u, 2u, 24850, 3u, 240844800u, 2713u },
    { 297000u, 594000000u, 2u, 198u, 2u, 0, 2u, 297000000u, 0u },
    { 533250u, 2136000000u, 2u, 356u, 1u, 0, 4u, 534000000u, 1406u },
    { 594000u, 594000000u, 2u, 198u, 2u, 0, 1u, 594000000u, 0u },
    { 600000u, 600000000u, 2u, 200u, 2u, 0, 1u, 600000000u, 0u },
  };
  // 带宽表：四行时序（像素时钟、有效区与三段行消隐）。148500 是 CEA 1080p60，241500 与 533250 是 CVT 缩减
  // 消隐（总尺寸 2720x1481 与 4000x2222），594000 是 CEA VIC 97。
  static const struct {
    uint32_t ClockKhz;
    uint32_t HActive;
    uint32_t Hfp;
    uint32_t Hsync;
    uint32_t Hbp;
    uint32_t VActive;
    uint32_t Vfp;
    uint32_t Vsync;
    uint32_t Vbp;
  } Bw[4] = {
    { 148500u, 1920u, 88u, 44u, 148u, 1080u, 4u, 5u, 36u },
    { 241500u, 2560u, 48u, 32u, 80u, 1440u, 3u, 5u, 33u },
    { 533250u, 3840u, 48u, 32u, 80u, 2160u, 3u, 5u, 54u },
    { 594000u, 3840u, 176u, 88u, 296u, 2160u, 8u, 10u, 72u },
  };
  // 可 1 / 不可 0：每行按 2 通道的 RBR、HBR、HBR2、HBR3 再按 4 通道的四档。
  static const uint8_t Want[4][8] = {
    { 0u, 1u, 1u, 1u, 1u, 1u, 1u, 1u },
    { 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u },
    { 0u, 0u, 0u, 1u, 0u, 0u, 1u, 1u },
    { 0u, 0u, 0u, 0u, 0u, 0u, 1u, 1u },
  };
  static const uint32_t Rates[4] = { 162000u, 270000u, 540000u, 810000u };
  RKG_DISP_EDID_MODE    Px[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE    Lk[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE    Sz[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE    Out[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_INFO    Info;
  RKG_DISP_EDID_LIMITS  Lim;
  RKG_DISP_V0PLL_PICK   Pick;
  RKG_DP_TIMING         Timing;
  RKG_DP_TIMING         T;
  RKG_DP_CAPS           Caps;
  uint8_t               Dpcd[16];
  uint32_t              Reasons[RKG_DISP_DPMODE_COUNT];
  uint32_t              MaxRate;
  uint32_t              MaxLanes;
  uint32_t              NPx = 0u;
  uint32_t              NLk = 0u;
  uint32_t              NSz = 0u;
  uint32_t              N;
  uint32_t              N2;
  uint32_t              i;
  uint32_t              Lanes;
  uint32_t              r;
  uint32_t              Bad;

  Section("DPA-OUT-TGT-MODE dp modes");

  // ---- V0PLL：12 行逐格核对（601000 不可得）。CLKSEL_CON111 的 bit6:0 是分频减一 --------------------------------
  for (i = 0u; i < (uint32_t)(sizeof(V0) / sizeof(V0[0])); i++) {
    memset(&Pick, 0xAA, sizeof(Pick));
    Check(RkgDispCalcV0pllPick(V0[i].ClockKhz, &Pick) == 1u && Pick.Rate.RateHz == V0[i].RateHz &&
              Pick.Rate.P == V0[i].P && Pick.Rate.M == V0[i].M && Pick.Rate.S == V0[i].S && Pick.Rate.K == V0[i].K &&
              Pick.Div == V0[i].Div && Pick.DclkHz == V0[i].DclkHz && Pick.ErrPpm == V0[i].ErrPpm,
          "v0pll %u khz: %u hz p %u m %u s %u k %d div %u (clksel %u) dclk %u, %u ppm", V0[i].ClockKhz,
          Pick.Rate.RateHz, Pick.Rate.P, Pick.Rate.M, Pick.Rate.S, Pick.Rate.K, Pick.Div, Pick.Div - 1u, Pick.DclkHz,
          Pick.ErrPpm);
  }
  memset(&Pick, 0xAA, sizeof(Pick));
  Check(RkgDispCalcV0pllPick(601000u, &Pick) == 0u && Pick.Div == 0xAAAAAAAAu,
        "601000 khz: not available (no dclk above 600 mhz), the output is left alone");
  Check(RkgDispCalcV0pllPick(0u, &Pick) == 0u && RkgDispCalcV0pllPick(148500u, NULL) == 0u,
        "0 khz and a null output: not available");
  // 600 000 kHz 恰好在上限；600 001 kHz 与 601 000 kHz 一样不可得
  Check(RkgDispCalcV0pllPick(600000u, &Pick) == 1u && RkgDispCalcV0pllPick(600001u, &Pick) == 0u,
        "600000 khz is available (600 mhz over a divider of 1), 600001 khz is not");

  // ---- 线路格式位（没有 EDID 快照的入口）：四行 × 2/4 通道 × RBR/HBR/HBR2/HBR3 -------------------------------
  // 没有 EDID 快照时只报 RGB 8 位（每像素 3 字节），判据因此仍是 像素时钟 × 3 <= 通道数 × 速率，与改前同一条。
  // 有 EDID 快照时的八种格式见 DPA-OUT-HDR 的 dp wire format 一组。
  Bad = 0u;
  for (i = 0u; i < 4u; i++) {
    memset(&T, 0, sizeof(T));
    T.ClockKhz = Bw[i].ClockKhz;
    T.HActive = Bw[i].HActive;
    T.HFrontPorch = Bw[i].Hfp;
    T.HSync = Bw[i].Hsync;
    T.HBackPorch = Bw[i].Hbp;
    T.VActive = Bw[i].VActive;
    T.VFrontPorch = Bw[i].Vfp;
    T.VSync = Bw[i].Vsync;
    T.VBackPorch = Bw[i].Vbp;
    for (r = 0u; r < 8u; r++) {
      Lanes = (r < 4u) ? 2u : 4u;
      N = RkgDispCalcDpModeOk(&T, Lanes, Rates[r & 3u]);
      Check(N == ((Want[i][r] != 0u) ? RKG_DISP_DPMODE_OK : RKG_DISP_DPMODE_FORMAT),
            "%u khz x 3 = %u vs %u lane(s) at %u khz: %s", Bw[i].ClockKhz, Bw[i].ClockKhz * 3u, Lanes,
            Rates[r & 3u], (Want[i][r] != 0u) ? "ok" : "no");
      if (N != ((Want[i][r] != 0u) ? RKG_DISP_DPMODE_OK : RKG_DISP_DPMODE_FORMAT)) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u, "the whole bandwidth matrix matches (bad %u)", Bad);
  // 通道数或速率为 0（DPCD 没读到、速率码不认识）时一位也报不出来
  memset(&T, 0, sizeof(T));
  T.ClockKhz = 148500u;
  T.HActive = 1920u;
  T.HFrontPorch = 88u;
  T.HSync = 44u;
  T.HBackPorch = 148u;
  T.VActive = 1080u;
  Check(RkgDispCalcDpModeOk(&T, 0u, 540000u) == RKG_DISP_DPMODE_FORMAT &&
            RkgDispCalcDpModeOk(&T, 4u, 0u) == RKG_DISP_DPMODE_FORMAT,
        "0 lanes or a 0 link rate: no encodable format (the dpcd caps were not read)");

  // ---- 时序的六条原因与三条边界 ---------------------------------------------------------------------------------
  T.ClockKhz = 148500u;
  T.HActive = 1920u;
  T.HFrontPorch = 88u;
  T.HSync = 44u;
  T.HBackPorch = 148u;
  T.VActive = 1080u;
  T.VFrontPorch = 4u;
  T.VSync = 5u;
  T.VBackPorch = 36u;
  T.HSyncPositive = 1u;
  T.VSyncPositive = 1u;
  T.Interlaced = 0u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_OK, "1080p60 with 4 lanes at hbr2: ok");
  T.Interlaced = 1u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_INTERLACED, "interlaced: dropped");
  T.Interlaced = 0u;
  T.HActive = 4097u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_TOO_LARGE, "4097 columns: dropped (4096 max)");
  T.HActive = 1920u;
  T.VActive = 2305u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_TOO_LARGE, "2305 lines: dropped (2304 max)");
  T.VActive = 1080u;
  T.HFrontPorch = 87u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_HFP_ODD, "an odd h front porch: dropped");
  T.HFrontPorch = 88u;
  T.HSync = 8u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_HSYNC, "an 8 pixel h sync: dropped (9 min)");
  T.HSync = 44u;
  T.HBackPorch = 15u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_HBP, "a 15 pixel h back porch: dropped (16 min)");
  T.HBackPorch = 16u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_OK, "a 16 pixel h back porch: ok (the boundary)");
  T.HSync = 9u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_OK, "a 9 pixel h sync: ok (the boundary)");
  T.HSync = 44u;
  T.HActive = 4096u;
  T.VActive = 2304u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_OK, "4096x2304: ok (the boundary)");
  T.ClockKhz = 0u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 540000u) == RKG_DISP_DPMODE_EMPTY && RkgDispCalcDpModeOk(NULL, 4u, 540000u) ==
                                                                              RKG_DISP_DPMODE_EMPTY,
        "0 pixel clock or a null timing: empty");
  // 601000 kHz：视频端口的 dclk 取一半（300 500 kHz），V0PLL 有频点（600 MHz 分频 2），因此可用
  T.ClockKhz = 601000u;
  T.HActive = 3840u;
  T.VActive = 2160u;
  T.HFrontPorch = 176u;
  T.HSync = 88u;
  T.HBackPorch = 296u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 810000u) == RKG_DISP_DPMODE_OK,
        "601000 khz with plenty of bandwidth: ok (the dclk is 300500 khz, v0pll has it)");
  // 像素时钟超过 2.4 GHz 时视频端口的 core 分频不足 1（dclk 给不出来），是时钟的原因，与带宽无关
  T.ClockKhz = 2500000u;
  Check(RkgDispCalcDpModeOk(&T, 4u, 810000u) == RKG_DISP_DPMODE_CLOCK,
        "2500000 khz: dropped for the dclk (the video port cannot clock it at any encoding)");

  // ---- 一条 EDID 模式换成 DP 时序：三个行消隐段与极性 -------------------------------------------------------------
  memset(&Timing, 0xAA, sizeof(Timing));
  RkgDispCalcDpTimingFromMode(NULL, &Timing);
  Check(Timing.HActive == 0u && Timing.Interlaced == 0u && Timing.ClockKhz == 0u, "a null mode: an all zero timing");
  {
    RKG_DISP_EDID_MODE M;

    memset(&M, 0, sizeof(M));
    M.ClockKhz = 148500u;
    M.HDisplay = 1920u;
    M.HSyncStart = 2008u;
    M.HSyncEnd = 2052u;
    M.HTotal = 2200u;
    M.VDisplay = 1080u;
    M.VSyncStart = 1084u;
    M.VSyncEnd = 1089u;
    M.VTotal = 1125u;
    M.HSyncPositive = 1u;
    M.VSyncPositive = 1u;
    RkgDispCalcDpTimingFromMode(&M, &Timing);
    Check(Timing.ClockKhz == 148500u && Timing.HActive == 1920u && Timing.HFrontPorch == 88u &&
              Timing.HSync == 44u && Timing.HBackPorch == 148u && Timing.VActive == 1080u &&
              Timing.VFrontPorch == 4u && Timing.VSync == 5u && Timing.VBackPorch == 36u &&
              Timing.HSyncPositive == 1u && Timing.VSyncPositive == 1u && Timing.Interlaced == 0u,
          "1080p60 edid mode -> dp timing: 88/44/148 and 4/5/36, polarities kept, progressive");
    M.HTotal = 1000u;                             // 列号倒挂（总宽小于同步结束）：三段按 0 记，不出现负数
    RkgDispCalcDpTimingFromMode(&M, &Timing);
    Check(Timing.HBackPorch == 0u && Timing.HActive == 1920u && Timing.HSync == 44u,
          "a total narrower than the sync end: the back porch is 0, not a wrapped number");
  }
  Check(strcmp(RkgDispCalcDpModeWhyName(RKG_DISP_DPMODE_FORMAT), "no encodable format") == 0 &&
            strcmp(RkgDispCalcDpModeWhyName(RKG_DISP_DPMODE_CLOCK), "the video port cannot give the dclk") == 0 &&
            strcmp(RkgDispCalcDpModeWhyName(RKG_DISP_DPMODE_INTERLACED), "interlaced") == 0 &&
            strcmp(RkgDispCalcDpModeWhyName(0xFFFFu), "unknown") == 0,
        "the reason names are the ones the mode list log uses");

  // ---- 三份真实 EDID：目标 2 的模式表 = 解析结果 ∩ DP 判据 ------------------------------------------------------
  memset(&Info, 0, sizeof(Info));
  memset(&Lim, 0, sizeof(Lim));
  Lim.MaxClockKhz = 600000u;                      // 写缓存那一处的上限（RkgDispEdidLimitsFor 的缺省）
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Px, RKG_DISP_EDID_MAX_MODES, &NPx) ==
                RKG_DISP_EDID_OK &&
            RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Lk, RKG_DISP_EDID_MAX_MODES, &NLk) ==
                RKG_DISP_EDID_OK &&
            RkgDispEdidParseEx(kEdidSamzhe, sizeof(kEdidSamzhe), &Lim, &Info, Sz, RKG_DISP_EDID_MAX_MODES, &NSz) ==
                RKG_DISP_EDID_OK,
        "pixio %u, linkr %u, samzhe %u mode(s) parsed", NPx, NLk, NSz);
  Check(Px[0].HDisplay == 3840u && Px[0].ClockKhz == 594000u && Px[0].Preferred == 1u,
        "pixio mode 0 is the preferred 4k60 at 594000 khz (the board monitor)");

  // 4 通道 HBR2（2 160 000）：Pixio 全部保留，第一条仍是 4K60。2 通道 HBR2（1 080 000）只剩 8 条：4K60 的
  // 详细时序与 CTA VIC 97、4K50 的 VIC 96（两者都是 594 000 kHz，× 3 = 1 782 000）与 2560×1440@120 的
  // 497 760 kHz（× 3 = 1 493 280）超过上限，其余八条都在 891 000 以下。
  N = RkgDispCalcDpModes(Px, NPx, 4u, 540000u, Out, RKG_DISP_EDID_MAX_MODES, Reasons);
  Check(N == NPx && Out[0].HDisplay == 3840u && Out[0].ClockKhz == 594000u && Reasons[RKG_DISP_DPMODE_FORMAT] == 0u,
        "pixio, 4 lanes at hbr2: %u of %u kept, the first is 4k60", N, NPx);
  Bad = 0u;
  for (i = 0u; i < NPx; i++) {
    if ((uint64_t)Px[i].ClockKhz * 3ull > 2ull * 540000ull) {
      Bad++;                                    // 按判据从解析结果数出应该丢掉几条
    }
  }
  N2 = RkgDispCalcDpModes(Px, NPx, 2u, 540000u, Out, RKG_DISP_EDID_MAX_MODES, Reasons);
  Check(Bad == 4u, "pixio: 4 parsed mode(s) need more than 2 lanes at hbr2 (the 4k60 dtd, vic 97, vic 96 and "
        "2560x1440@120); got %u", Bad);
  Check(N2 == NPx - Bad && Reasons[RKG_DISP_DPMODE_FORMAT] == Bad,
        "pixio, 2 lanes at hbr2: %u of %u kept, %u dropped (no encodable format)", N2, NPx,
        Reasons[RKG_DISP_DPMODE_FORMAT]);
  Bad = 0u;
  for (i = 0u; i < N2; i++) {
    if (Out[i].HDisplay == 3840u && Out[i].ClockKhz == 594000u) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "pixio, 2 lanes at hbr2: the 3840x2160 594000 khz mode is gone");

  // ---- 带 EDID 的判据与不带 EDID 的旧判据：4:2:2 位让一条只靠它放得下的模式留下 -----------------------------------
  // Pixio 的真实 EDID 解析结果另置 EDID 1.4 的 4:2:2 位（CTA 头也声明了它），2 通道 HBR2。带 EDID 的一路按线路格式
  // 逐编码判：2560x1440@120 的 497 760 kHz × 16 位 = 7 964 160 放得下（RGB 8 位的 11 946 240 放不下），因此留下；
  // 不带 EDID 的旧一路只判 RGB 8 位，把它丢掉。4K60 的 594 000 kHz 在 2 通道 HBR2 下 4:2:2 也要 9 504 000（超过
  // 8 640 000），到 2 通道 HBR3 才只靠 4:2:2 放得下（9 504 000 不超过 12 960 000）。
  {
    RKG_DISP_EDID_INFO  PxInfo;
    RKG_DISP_DP_WIRE_IN W;
    RKG_DISP_EDID_MODE  Parsed[RKG_DISP_EDID_MAX_MODES];
    uint32_t            RP[RKG_DISP_DPMODE_COUNT];
    uint32_t            RE[RKG_DISP_DPMODE_COUNT];
    uint32_t            Count = 0u;
    uint32_t            NEx;
    uint32_t            NOld;
    uint32_t            Seen;
    uint32_t            J;

    memset(&PxInfo, 0, sizeof(PxInfo));
    Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &PxInfo, Parsed, RKG_DISP_EDID_MAX_MODES,
                             &Count) == RKG_DISP_EDID_OK && Count == NPx,
          "pixio parsed again: %u mode(s)", Count);
    PxInfo.Edid14Ycbcr422 = 1u;
    memset(&W, 0, sizeof(W));
    W.Lanes = 2u;
    W.MaxRateKhz = 540000u;
    W.DeepColor = 1u;
    W.SetTimings = 1u;
    W.Info = &PxInfo;
    NEx = RkgDispCalcDpModesEx(Parsed, Count, &W, Out, RKG_DISP_EDID_MAX_MODES, RE);
    Seen = 0u;
    for (J = 0u; J < NEx; J++) {
      if (Out[J].HDisplay == 2560u && Out[J].ClockKhz == 497760u) {
        RKG_DISP_DP_WIRE_IN One = W;

        One.PixelKhz = (uint32_t)Out[J].ClockKhz;
        One.Vic = (uint32_t)Out[J].Vic;
        Seen = RkgDispCalcDpWireFormat(&One);     // 这条模式报出的位
      }
    }
    Check(NEx == 9u && Seen == (RKG_DISP_WIRE_BITS_08 << RKG_DISP_WIRE_SHIFT_Y422) && RE[RKG_DISP_DPMODE_FORMAT] == 3u,
          "4:2:2 edid, 2 lanes at hbr2: %u of %u kept (wire 0x%08x of 2560x1440@120), %u dropped for the format", NEx,
          Count, Seen, RE[RKG_DISP_DPMODE_FORMAT]);
    NOld = RkgDispCalcDpModes(Parsed, Count, 2u, 540000u, Out, RKG_DISP_EDID_MAX_MODES, RP);
    Seen = 0u;
    for (J = 0u; J < NOld; J++) {
      if (Out[J].HDisplay == 2560u && Out[J].ClockKhz == 497760u) {
        Seen = 1u;
      }
    }
    Check(NOld == 8u && Seen == 0u && RP[RKG_DISP_DPMODE_FORMAT] == 4u,
          "the rgb 8-bit only entry drops it with the same link: %u of %u kept, %u dropped for the format", NOld,
          Count, RP[RKG_DISP_DPMODE_FORMAT]);
    W.MaxRateKhz = 810000u;                       // 2 通道 HBR3：4K60 由 4:2:2 留下（8 位 9 504 000、10 位 11 880 000 均 ≤ 12 960 000）
    NEx = RkgDispCalcDpModesEx(Parsed, Count, &W, Out, RKG_DISP_EDID_MAX_MODES, RE);
    Seen = 0u;
    for (J = 0u; J < NEx; J++) {
      if (Out[J].HDisplay == 3840u && Out[J].ClockKhz == 594000u && Out[J].Vic == 0u) {
        RKG_DISP_DP_WIRE_IN One = W;

        One.PixelKhz = (uint32_t)Out[J].ClockKhz;
        Seen = RkgDispCalcDpWireFormat(&One);
      }
    }
    Check(NEx == Count && Seen == ((RKG_DISP_WIRE_BITS_08 | RKG_DISP_WIRE_BITS_10) << RKG_DISP_WIRE_SHIFT_Y422),
          "4:2:2 edid, 2 lanes at hbr3: every mode kept (%u), the 4k60 detail timing reports yuv422 8 and 10-bit (0x%08x)",
          NEx, Seen);
  }

  // ---- EDID 1.4 声明 6 位色深的面板：位深上限不低于 8，模式表不再整表为空 -----------------------------------------
  // 1.4 的位深码里只有 6 这一档低于 8，而本驱动只出 8 位与 10 位两种线路位深。上限取 6 时 8 位与 10 位都被①挡掉，
  // 一条模式也报不出来（改前：留下 0 条、每条都记 DPMODE_FORMAT），目标 2 的模式表整表为空。夹到 8 位之后与
  // 8 位面板报同一张表；系统选中的 8 位也因此落在 RkgDispSetTimingDpWireOk 认的几位里（同一个判定）。
  {
    RKG_DISP_EDID_INFO  SixInfo;
    RKG_DISP_DP_WIRE_IN W6;
    RKG_DISP_EDID_MODE  P6[RKG_DISP_EDID_MAX_MODES];
    uint32_t            R6[RKG_DISP_DPMODE_COUNT];
    uint32_t            R8[RKG_DISP_DPMODE_COUNT];
    uint32_t            Count = 0u;
    uint32_t            N6;
    uint32_t            N8;
    uint32_t            Seen;

    Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &SixInfo, P6, RKG_DISP_EDID_MAX_MODES, &Count) ==
              RKG_DISP_EDID_OK && Count == NPx,
          "pixio parsed for the 6-bit case: %u mode(s)", Count);
    SixInfo.DigitalBpc = 6u;
    memset(&W6, 0, sizeof(W6));
    W6.Lanes = 4u;
    W6.MaxRateKhz = 540000u;
    W6.DeepColor = 1u;
    W6.SetTimings = 1u;
    W6.Info = &SixInfo;
    W6.PixelKhz = 148500u;                            // 1080p60：4 通道 HBR2 下 RGB 8 位放得下
    Seen = RkgDispCalcDpWireFormat(&W6);
    Check((Seen & (RKG_DISP_WIRE_BITS_08 << RKG_DISP_WIRE_SHIFT_RGB)) != 0u,
          "edid 1.4 six-bit panel, 1080p60 on 4 lanes at hbr2: the ceiling stays at 8, rgb 8-bit is offered (0x%08x)",
          Seen);
    N6 = RkgDispCalcDpModesEx(P6, Count, &W6, Out, RKG_DISP_EDID_MAX_MODES, R6);
    SixInfo.DigitalBpc = 8u;
    N8 = RkgDispCalcDpModesEx(P6, Count, &W6, Out, RKG_DISP_EDID_MAX_MODES, R8);
    Check(N6 != 0u && N6 == N8 && R6[RKG_DISP_DPMODE_FORMAT] == 0u && R8[RKG_DISP_DPMODE_FORMAT] == 0u,
          "edid 1.4 six-bit panel: %u mode(s) kept, the same as the 8-bit panel (%u), %u dropped for the format",
          N6, N8, R6[RKG_DISP_DPMODE_FORMAT]);
  }

  // SAMZHE 与 Linkr：4 通道 HBR2 下除隔行外的全部可报（最高 297 000 kHz，× 3 = 891 000）。
  // SAMZHE 的 VIC 5（1080i60）是隔行：目标 2 不提供隔行，按 RKG_DISP_DPMODE_INTERLACED 丢掉一条并计数。
  N = RkgDispCalcDpModes(Sz, NSz, 4u, 540000u, Out, RKG_DISP_EDID_MAX_MODES, Reasons);
  Check(NSz >= 1u && N == NSz - 1u && Reasons[RKG_DISP_DPMODE_INTERLACED] == 1u,
        "samzhe, 4 lanes at hbr2: %u of %u kept, one interlaced mode dropped (count %u)", N, NSz,
        Reasons[RKG_DISP_DPMODE_INTERLACED]);
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    if (Out[i].Interlaced != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "samzhe, 4 lanes: no interlaced mode in the target 2 table (got %u)", Bad);
  Bad = Reasons[RKG_DISP_DPMODE_FORMAT] + Reasons[RKG_DISP_DPMODE_TOO_LARGE] + Reasons[RKG_DISP_DPMODE_HFP_ODD] +
        Reasons[RKG_DISP_DPMODE_HSYNC] + Reasons[RKG_DISP_DPMODE_HBP] + Reasons[RKG_DISP_DPMODE_EMPTY] +
        Reasons[RKG_DISP_DPMODE_CLOCK];
  Check(Bad == 0u, "samzhe, 4 lanes at hbr2: no other reason drops a mode (got %u)", Bad);
  N = RkgDispCalcDpModes(Lk, NLk, 4u, 540000u, Out, RKG_DISP_EDID_MAX_MODES, Reasons);
  Bad = 0u;
  for (i = 1u; i < RKG_DISP_DPMODE_COUNT; i++) {
    Bad += Reasons[i];
  }
  Check(N == NLk && Bad == 0u, "linkr, 4 lanes at hbr2: %u of %u kept, nothing dropped", N, NLk);

  // DPCD 的 MAX_LINK_RATE 与连接器的通道数：速率取 HBR3 与 MAX_LINK_RATE 的较小值、通道数取两者的较小值。
  // 0x14 = HBR2、0x1E = HBR3、0x08 不是四档之一（能力区判为不可用，模式表里一条都不剩）。
  memset(Dpcd, 0, sizeof(Dpcd));
  Dpcd[0] = 0x14u;                                // DPCD 版本 1.4
  Dpcd[1] = 0x14u;                                // MAX_LINK_RATE = HBR2
  Dpcd[2] = 0x84u;                                // MAX_LANE_COUNT = 4，增强帧
  Check(RkgDpCalcParseCaps(Dpcd, &Caps) == 1 && Caps.MaxRate == 540000u && Caps.MaxLanes == 4u,
        "dpcd 0x14/0x14/0x84: hbr2 over 4 lanes");
  RkgDpCalcLinkLimits(&Caps, 4u, &MaxRate, &MaxLanes);
  Check(MaxRate == 540000u && MaxLanes == 4u, "4 lanes at hbr2: limits 540000 khz over 4 lanes");
  RkgDpCalcLinkLimits(&Caps, 2u, &MaxRate, &MaxLanes);
  Check(MaxRate == 540000u && MaxLanes == 2u, "the connector says 2 lanes: limits 540000 khz over 2 lanes");
  N = RkgDispCalcDpModes(Px, NPx, MaxLanes, MaxRate, Out, RKG_DISP_EDID_MAX_MODES, Reasons);
  Check(N == NPx - 4u && Reasons[RKG_DISP_DPMODE_FORMAT] == 4u,
        "the dpcd caps (2 lanes at hbr2) drop four modes, the 4k60 among them: %u of %u", N, NPx);
  Dpcd[1] = 0x1Eu;                                // MAX_LINK_RATE = HBR3
  Check(RkgDpCalcParseCaps(Dpcd, &Caps) == 1 && Caps.MaxRate == 810000u, "dpcd max link rate 0x1e: hbr3");
  RkgDpCalcLinkLimits(&Caps, 4u, &MaxRate, &MaxLanes);
  N = RkgDispCalcDpModes(Px, NPx, MaxLanes, MaxRate, Out, RKG_DISP_EDID_MAX_MODES, Reasons);
  Check(MaxRate == 810000u && MaxLanes == 4u && N == NPx, "4 lanes at hbr3: every pixio mode kept (%u)", N);
  Dpcd[1] = 0x08u;                                // 不是 0x06/0x0A/0x14/0x1E
  Check(RkgDpCalcParseCaps(Dpcd, &Caps) == 0 && RkgDpCalcRateFromBwCode(0x08u) == 0u,
        "dpcd max link rate 0x08: not one of the four rates, the caps are unusable");
  MaxRate = 0u;
  MaxLanes = 0u;
  N = RkgDispCalcDpModes(Px, NPx, MaxLanes, MaxRate, Out, RKG_DISP_EDID_MAX_MODES, Reasons);
  Check(N == 0u && Reasons[RKG_DISP_DPMODE_FORMAT] == NPx,
        "unusable caps (0 lanes, 0 khz): every mode dropped (no encodable format, %u)",
        Reasons[RKG_DISP_DPMODE_FORMAT]);

  // ---- 条数上限与空指针 -----------------------------------------------------------------------------------------
  N = RkgDispCalcDpModes(Px, NPx, 4u, 540000u, Out, 2u, Reasons);
  Check(N == NPx && Out[1].HDisplay == Px[1].HDisplay, "max 2: returns %u and writes the first two modes", N);
  Check(RkgDispCalcDpModes(NULL, 0u, 4u, 540000u, Out, RKG_DISP_EDID_MAX_MODES, NULL) == 0u &&
            RkgDispCalcDpModes(Px, NPx, 4u, 540000u, NULL, 8u, NULL) == 0u &&
            RkgDispCalcDpModes(Px, NPx, 4u, 540000u, Out, 0u, NULL) == 0u &&
            RkgDispCalcDpModes(NULL, 3u, 4u, 540000u, Out, 8u, NULL) == 0u,
        "count 0, a null input with a count, a null output or max 0: 0");
}

// =====================================================================================================================
// DPA-OUT-HDR 目标 2 的线路格式位与视频端口的 dclk
// =====================================================================================================================
// 期望值取自 test\dp_wire_ref.py 的两段（"VP0 clock per encoding" 与 "DP wire format bits"，脚本注释写出处）：
// dclk 按 Hz 算后截成 kHz，两个分频写 log2；八种编码与位深逐条判，返回值的位排法与 D3DKMDT_WIRE_FORMAT_AND_PREFERENCE
// 相同（8 位 0x02、10 位 0x04，每个编码占 6 位）。真实输入是开发板实测的 Pixio EDID（文件头的来源注释）：按接上处置
// 同一个上限构造（RkgDispEdidLimitsFor，SetTimings = 1 时 4:2:0 可用），再按开发板实测的通道数 4 与 2、VSC 0 与 1
// 各建一遍目标 2 的模式表，逐条打印线路格式位。DP 口的 EDID 还没取到，
// 取到后按同样四遍补一次。
void
TestDpWire (void)
{
  // dclk 与两个分频：像素时钟、编码、dclk（kHz；0 = 不可得）、core 分频 log2、out 分频 log2。
  static const struct {
    uint32_t ClockKhz;
    uint32_t Encoding;
    uint32_t DclkKhz;
    uint32_t CoreLog;
    uint32_t OutLog;
  } Clk[] = {
    { 148500u,  RKG_DISP_WIRE_RGB,    148500u, 2u, 2u },
    { 148500u,  RKG_DISP_WIRE_YUV422, 148500u, 2u, 2u },
    { 148500u,  RKG_DISP_WIRE_YUV420, 74250u,  1u, 2u },
    { 594000u,  RKG_DISP_WIRE_RGB,    594000u, 2u, 2u },
    { 594000u,  RKG_DISP_WIRE_YUV420, 297000u, 1u, 2u },
    { 601000u,  RKG_DISP_WIRE_RGB,    300500u, 1u, 1u },
    { 1188000u, RKG_DISP_WIRE_YUV420, 594000u, 1u, 2u },
    { 1188000u, RKG_DISP_WIRE_RGB,    594000u, 1u, 1u },
    { 2500000u, RKG_DISP_WIRE_RGB,    0u,      0u, 0u },
  };
  // 线路格式位：像素时钟、VIC、通道数、速率、EDID 位深、DeepColor、4:4:4、4:2:2、Y420CMDB、Y420VDB、VSC、SetTimings、
  // WireFormat 与期望值（脚本 "DP wire format bits" 一段的 W1～W8 与三个开关变体）。
  static const struct {
    const char *Name;
    uint32_t    ClockKhz;
    uint32_t    Vic;
    uint32_t    Lanes;
    uint32_t    RateKhz;
    uint32_t    Bpc;
    uint32_t    DeepColor;
    uint32_t    C444;
    uint32_t    C422;
    uint32_t    Cmdb;
    uint32_t    Vdb;
    uint32_t    VscOk;
    uint32_t    SetTimings;
    uint32_t    WireFormat;
    uint32_t    Want;
  } Case[] = {
    { "W1 1080p60 4xHBR2 bpc10 deep1 444 422 vsc", 148500u, 0u, 4u, 540000u, 10u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 0u,
      0x00018618u },
    { "W2 same, DeepColor 0", 148500u, 0u, 4u, 540000u, 10u, 0u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 0x00008208u },
    { "W3 same, EDID bpc undefined (0)", 148500u, 0u, 4u, 540000u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 0x00008208u },
    { "W4 4K60 VIC97 cmdb 2xHBR2 vsc", 594000u, 97u, 2u, 540000u, 10u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 0x00200000u },
    { "W4b same, vsc 0", 594000u, 97u, 2u, 540000u, 10u, 1u, 1u, 1u, 1u, 0u, 0u, 1u, 0u, 0x00000000u },
    { "W4c same, SetTimings 0", 594000u, 97u, 2u, 540000u, 10u, 1u, 1u, 1u, 1u, 0u, 1u, 0u, 0u, 0x00000000u },
    { "W5 4K60 VIC97 cmdb 4xHBR2 vsc", 594000u, 97u, 4u, 540000u, 10u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 0x00618208u },
    { "W6 4K60 420-only (vdb) 4xHBR2 vsc", 594000u, 97u, 4u, 540000u, 10u, 1u, 1u, 1u, 0u, 1u, 1u, 1u, 0u,
      0x00600000u },
    { "W7 4K120 1188000 cmdb 4xHBR3 vsc", 1188000u, 97u, 4u, 810000u, 10u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 0x00618000u },
    { "W8 1080p60 RGB only EDID 1.3 (no 444/422) bpc 8", 148500u, 16u, 4u, 540000u, 8u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 0u,
      0x00000008u },
    // EDID 1.4 声明 6 位色深的面板：位深上限不低于 8 位，报的位与 8 位面板相同。改前这里是一条都报不出来
    // （0x00000000）：8 位与 10 位都被上限 6 档在①之外，目标 2 的模式表因此整表为空。
    { "W9 1080p60 bpc 6 deep1 444 422 vsc (edid 1.4 six-bit panel)", 148500u, 0u, 4u, 540000u, 6u, 1u, 1u, 1u, 0u, 0u,
      1u, 1u, 0u, 0x00008208u },
    { "W5 with WireFormat 1", 594000u, 97u, 4u, 540000u, 10u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 1u, 0x00000200u },
    { "W5 with WireFormat 2", 594000u, 97u, 4u, 540000u, 10u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 2u, 0x00018000u },
    { "W5 with WireFormat 3", 594000u, 97u, 4u, 540000u, 10u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 3u, 0x00600000u },
    { "W1 with WireFormat 3 (no 420)", 148500u, 0u, 4u, 540000u, 10u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 3u, 0x00000018u },
  };
  RKG_DISP_EDID_INFO   Info;
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Out[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_DP_WIRE_IN  Wire;
  RKG_DP_TIMING        Timing;
  uint32_t             Reasons[RKG_DISP_DPMODE_COUNT];
  uint32_t             Count = 0u;
  uint32_t             DclkKhz;
  uint32_t             CoreLog;
  uint32_t             OutLog;
  uint32_t             Got;
  uint32_t             N;
  uint32_t             Saw10;
  uint32_t             i;
  uint32_t             k;
  uint32_t             j;

  Section("DPA-OUT-HDR dp wire format");

  // ---- 视频端口的 dclk 与两个分频：9 行逐格核对 -----------------------------------------------------------------
  for (i = 0u; i < (uint32_t)(sizeof(Clk) / sizeof(Clk[0])); i++) {
    DclkKhz = 0xAAAAAAAAu;
    CoreLog = 0xAAAAAAAAu;
    OutLog = 0xAAAAAAAAu;
    Got = RkgDispCalcDpDclk(Clk[i].ClockKhz, Clk[i].Encoding, &DclkKhz, &CoreLog, &OutLog);
    if (Clk[i].DclkKhz == 0u) {
      Check(Got == 0u && DclkKhz == 0xAAAAAAAAu && CoreLog == 0xAAAAAAAAu && OutLog == 0xAAAAAAAAu,
            "dclk %u khz %s: not available, the outputs are left alone", Clk[i].ClockKhz,
            RkgDispCalcYuvName(Clk[i].Encoding));
      continue;
    }
    Check(Got == 1u && DclkKhz == Clk[i].DclkKhz && CoreLog == Clk[i].CoreLog && OutLog == Clk[i].OutLog,
          "dclk %u khz %s: %u Hz (dclk %u khz) core div log2 %u out div log2 %u", Clk[i].ClockKhz,
          RkgDispCalcYuvName(Clk[i].Encoding), DclkKhz * 1000u, DclkKhz, CoreLog, OutLog);
  }
  DclkKhz = 0u;
  CoreLog = 0u;
  OutLog = 0u;
  Check(RkgDispCalcDpDclk(0u, RKG_DISP_WIRE_RGB, &DclkKhz, &CoreLog, &OutLog) == 0u &&
            RkgDispCalcDpDclk(148500u, RKG_DISP_WIRE_RGB, NULL, &CoreLog, &OutLog) == 0u &&
            RkgDispCalcDpDclk(148500u, RKG_DISP_WIRE_RGB, &DclkKhz, NULL, &OutLog) == 0u &&
            RkgDispCalcDpDclk(148500u, RKG_DISP_WIRE_RGB, &DclkKhz, &CoreLog, NULL) == 0u,
        "0 khz or a null output: not available");

  // ---- 八种格式逐条判：W1～W8 与三个开关变体，与脚本逐字相同 -----------------------------------------------------
  for (i = 0u; i < (uint32_t)(sizeof(Case) / sizeof(Case[0])); i++) {
    memset(&Info, 0, sizeof(Info));
    Info.DigitalBpc     = (uint8_t)Case[i].Bpc;
    Info.Edid14Ycbcr444 = (uint8_t)Case[i].C444;
    Info.Edid14Ycbcr422 = (uint8_t)Case[i].C422;
    if (Case[i].Cmdb != 0u) {
      Info.Y420CmdbVic[Case[i].Vic >> 3] = (uint8_t)(1u << (Case[i].Vic & 7u));
    }
    if (Case[i].Vdb != 0u) {
      Info.Y420VdbVic[Case[i].Vic >> 3] = (uint8_t)(1u << (Case[i].Vic & 7u));
    }
    memset(&Wire, 0, sizeof(Wire));
    Wire.PixelKhz   = Case[i].ClockKhz;
    Wire.Vic        = Case[i].Vic;
    Wire.Lanes      = Case[i].Lanes;
    Wire.MaxRateKhz = Case[i].RateKhz;
    Wire.VscOk      = Case[i].VscOk;
    Wire.DeepColor  = Case[i].DeepColor;
    Wire.WireFormat = Case[i].WireFormat;
    Wire.SetTimings = Case[i].SetTimings;
    Wire.Info       = &Info;
    Got = RkgDispCalcDpWireFormat(&Wire);
    Check(Got == Case[i].Want, "%s: wire 0x%08x (rgb 0x%02x yuv444 0x%02x yuv422 0x%02x yuv420 0x%02x)", Case[i].Name,
          Got, (Got >> RKG_DISP_WIRE_SHIFT_RGB) & 0x3Fu, (Got >> RKG_DISP_WIRE_SHIFT_Y444) & 0x3Fu,
          (Got >> RKG_DISP_WIRE_SHIFT_Y422) & 0x3Fu, (Got >> RKG_DISP_WIRE_SHIFT_Y420) & 0x3Fu);
  }
  // ---- EDID 1.3 的数字位深字段为 0：按 VSDB DC_30BIT 或 CTA HDR 静态元数据块的 ST2084 回退到 10 位 --------------------
  // 1.3 的基本块没有数字位深字段（解析结果 DigitalBpc = 0）；经转接桥透传的 1.3 HDR 显示器（HDMI VSDB DC_30BIT
  // 与 CTA HDR 静态元数据块 ST2084 任一成立）要能报出 10 位位，否则位深上限卡在 8 位、系统拒绝激活 HDR。
  // 1.4 显式声明 8 位时优先，不因 DC_30BIT 抬到 10 位；没有这两项声明时保持 8 位；DeepColor 为 0 时全部保持 8 位。
  {
    static const struct {
      const char *Name;
      uint32_t    Bpc;
      uint32_t    Dc30;
      uint32_t    HdrStatic;
      uint32_t    St2084;
      uint32_t    DeepColor;
      uint32_t    Want;
    } Fallback[] = {
      { "F1 edid 1.3 bpc 0 vsdb dc_30bit 1 deep1", 0u, 1u, 0u, 0u, 1u, 0x00018618u },
      { "F2 edid 1.3 bpc 0 hdr static st2084 deep1", 0u, 0u, 1u, 1u, 1u, 0x00018618u },
      { "F3 edid 1.3 bpc 0 hdr static without st2084", 0u, 0u, 1u, 0u, 1u, 0x00008208u },
      { "F4 edid 1.4 explicit bpc 8 with dc_30bit", 8u, 1u, 1u, 1u, 1u, 0x00008208u },
      { "F1 edid 1.3 bpc 0 vsdb dc_30bit 1 deep0", 0u, 1u, 0u, 0u, 0u, 0x00008208u },
      { "F2 edid 1.3 bpc 0 hdr static st2084 deep0", 0u, 0u, 1u, 1u, 0u, 0x00008208u },
      { "F3 edid 1.3 bpc 0 hdr static without st2084 deep0", 0u, 0u, 1u, 0u, 0u, 0x00008208u },
      { "F4 edid 1.4 explicit bpc 8 with dc_30bit deep0", 8u, 1u, 1u, 1u, 0u, 0x00008208u },
    };
    uint32_t f;

    for (f = 0u; f < (uint32_t)(sizeof(Fallback) / sizeof(Fallback[0])); f++) {
      memset(&Info, 0, sizeof(Info));
      Info.DigitalBpc      = (uint8_t)Fallback[f].Bpc;
      Info.VsdbDc30Bit     = (uint8_t)Fallback[f].Dc30;
      Info.HasCtaHdrStatic = (uint8_t)Fallback[f].HdrStatic;
      Info.CtaHdrSt2084    = (uint8_t)Fallback[f].St2084;
      Info.Edid14Ycbcr444  = 1u;
      Info.Edid14Ycbcr422  = 1u;
      memset(&Wire, 0, sizeof(Wire));
      Wire.PixelKhz   = 148500u;                    // 1080p60：4 通道 HBR2 下 RGB 8/10 位都放得下
      Wire.Lanes      = 4u;
      Wire.MaxRateKhz = 540000u;
      Wire.VscOk      = 1u;
      Wire.DeepColor  = Fallback[f].DeepColor;
      Wire.SetTimings = 1u;
      Wire.Info       = &Info;
      Got = RkgDispCalcDpWireFormat(&Wire);
      Check(Got == Fallback[f].Want, "%s: wire 0x%08x (want 0x%08x)", Fallback[f].Name, (unsigned)Got,
            (unsigned)Fallback[f].Want);
    }
  }
  // 没有 EDID（Info 空）与没有链路（通道数或速率为 0）：只报 RGB 8 位与一位也报不出来
  memset(&Info, 0, sizeof(Info));
  Info.DigitalBpc   = 10u;
  Info.Edid14Ycbcr444 = 1u;
  Info.Edid14Ycbcr422 = 1u;
  memset(&Wire, 0, sizeof(Wire));
  Wire.PixelKhz   = 148500u;
  Wire.Lanes      = 4u;
  Wire.MaxRateKhz = 540000u;
  Wire.DeepColor  = 1u;
  Wire.SetTimings = 1u;
  Check(RkgDispCalcDpWireFormat(&Wire) == 0x00000008u && RkgDispCalcDpWireFormat(NULL) == 0u,
        "no edid: only rgb 8-bit; a null input: 0");
  Wire.Info = &Info;
  Check(RkgDispCalcDpWireFormat(&Wire) == 0x00018618u,
        "a 1.4 sink with 10-bit and both ycbcr bits at 1080p60: rgb, yuv444 and yuv422, each 8 and 10-bit");
  Wire.Lanes = 0u;
  Check(RkgDispCalcDpWireFormat(&Wire) == 0u, "0 lanes: no encoding fits");
  Wire.Lanes = 4u;
  Wire.MaxRateKhz = 0u;
  Check(RkgDispCalcDpWireFormat(&Wire) == 0u, "a 0 link rate: no encoding fits");
  Wire.MaxRateKhz = 540000u;
  Wire.SetTimings = 0u;
  Check(RkgDispCalcDpWireFormat(&Wire) == 0x00000008u, "SetTimings 0: rgb 8-bit only");

  // ---- 真实输入：Pixio 的 EDID × 4/2 通道 × VSC 0/1，目标 2 的模式表与每条的线路格式位 --------------------------
  memset(&Info, 0, sizeof(Info));
  RkgDispEdidLimitsFor(600000u, 1u, &Lim);          // 与接上处置同一份上限：SetTimings = 1 时 4:2:0 可用
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count) ==
                RKG_DISP_EDID_OK &&
            Count != 0u,
        "pixio: %u mode(s) parsed, digital bpc %u ycbcr444 %u ycbcr422 %u", Count, Info.DigitalBpc,
        Info.Edid14Ycbcr444, Info.Edid14Ycbcr422);
  for (k = 0u; k < 2u; k++) {
    for (j = 0u; j < 2u; j++) {
      memset(&Wire, 0, sizeof(Wire));
      Wire.Lanes      = (k == 0u) ? 4u : 2u;         // 开发板实测的 DpLanes 两档
      Wire.MaxRateKhz = 540000u;                     // 开发板实测的 DPCD MAX_LINK_RATE = HBR2（0x14）
      Wire.VscOk      = j;                           // 对端的 DPCD 0x2210 bit3：0 与 1 各一遍
      Wire.DeepColor  = 1u;                          // 缺省开关：位深上限取 EDID 1.4 的数字输入位深
      Wire.SetTimings = 1u;
      Wire.Info       = &Info;
      memset(Reasons, 0, sizeof(Reasons));
      N = RkgDispCalcDpModesEx(Modes, Count, &Wire, Out, RKG_DISP_EDID_MAX_MODES, Reasons);
      printf("pixio %u lane(s) vsc %u: %u of %u mode(s) usable\n", (unsigned)Wire.Lanes, (unsigned)Wire.VscOk,
             (unsigned)N, (unsigned)Count);
      Saw10 = 0u;
      for (i = 0u; i < N; i++) {
        RKG_DISP_DP_WIRE_IN One = Wire;

        One.PixelKhz = (uint32_t)Out[i].ClockKhz;
        One.Vic      = (uint32_t)Out[i].Vic;
        Got          = RkgDispCalcDpWireFormat(&One);
        printf("  %4ux%-4u %7u khz vic %3u -> wire rgb 0x%02x yuv444 0x%02x yuv422 0x%02x yuv420 0x%02x\n",
               (unsigned)Out[i].HDisplay, (unsigned)Out[i].VDisplay, (unsigned)Out[i].ClockKhz, (unsigned)Out[i].Vic,
               (unsigned)((Got >> RKG_DISP_WIRE_SHIFT_RGB) & 0x3Fu),
               (unsigned)((Got >> RKG_DISP_WIRE_SHIFT_Y444) & 0x3Fu),
               (unsigned)((Got >> RKG_DISP_WIRE_SHIFT_Y422) & 0x3Fu),
               (unsigned)((Got >> RKG_DISP_WIRE_SHIFT_Y420) & 0x3Fu));
        // 模式表里的每条都得报出一种编码：表与线路格式位按同一份规则算
        Check(Got != 0u, "pixio %u lane(s) vsc %u: %ux%u at %u khz reports at least one encoding",
              (unsigned)Wire.Lanes, (unsigned)Wire.VscOk, (unsigned)Out[i].HDisplay, (unsigned)Out[i].VDisplay,
              (unsigned)Out[i].ClockKhz);
        if ((Got & ((RKG_DISP_WIRE_BITS_10 << RKG_DISP_WIRE_SHIFT_RGB) |
                    (RKG_DISP_WIRE_BITS_10 << RKG_DISP_WIRE_SHIFT_Y444) |
                    (RKG_DISP_WIRE_BITS_10 << RKG_DISP_WIRE_SHIFT_Y422) |
                    (RKG_DISP_WIRE_BITS_10 << RKG_DISP_WIRE_SHIFT_Y420))) != 0u) {
          Saw10 = 1u;
        }
      }
      // 真实 Pixio EDID（1.3，带 VSDB DC_30BIT 与 CTA HDR ST2084）：4 通道 HBR2 下至少一条模式报出 10 位线路位
      if (Wire.Lanes == 4u) {
        Check(Saw10 != 0u, "pixio, 4 lanes at hbr2, vsc %u: at least one mode reports a 10-bit wire bit",
              (unsigned)Wire.VscOk);
      }
      // 2 通道的 1 080 000 kHz 放不下 4K60 的 24 位：Pixio 的 Y420CMDB 只列了 1 080p 的 VIC 16 与 31（实测的
      // "pixio 2 lane(s)" 一段），4K60 因此没有 4:2:0 一档，两种 VSC 下都不进表，丢掉的原因都是"没有可输出的编码"。
      if (Wire.Lanes == 2u) {
        Got = 0u;
        for (i = 0u; i < N; i++) {
          if (Out[i].HDisplay == 3840u && Out[i].ClockKhz == 594000u) {
            Got = 1u;
          }
        }
        Check(Got == 0u && Reasons[RKG_DISP_DPMODE_FORMAT] == 3u,
              "pixio, 2 lanes, vsc %u: no 4k60 (the edid lists no 4:2:0 for it), %u mode(s) dropped for the format",
              (unsigned)Wire.VscOk, (unsigned)Reasons[RKG_DISP_DPMODE_FORMAT]);
      }
    }
  }

  // ---- 判据的次序：时序 → 时钟 → 线路格式位；没有链路快照时一位也报不出来 ------------------------------------------
  memset(&Timing, 0, sizeof(Timing));
  Timing.ClockKhz    = 148500u;
  Timing.HActive     = 1920u;
  Timing.HFrontPorch = 88u;
  Timing.HSync       = 44u;
  Timing.HBackPorch  = 148u;
  Timing.VActive     = 1080u;
  Timing.VFrontPorch = 4u;
  Timing.VSync       = 5u;
  Timing.VBackPorch  = 36u;
  memset(&Wire, 0, sizeof(Wire));
  Wire.Lanes      = 4u;
  Wire.MaxRateKhz = 540000u;
  Wire.DeepColor  = 1u;
  Wire.SetTimings = 1u;
  Wire.Info       = &Info;
  Check(RkgDispCalcDpModeOkEx(&Timing, &Wire) == RKG_DISP_DPMODE_OK &&
            RkgDispCalcDpModeOkEx(&Timing, NULL) == RKG_DISP_DPMODE_FORMAT &&
            RkgDispCalcDpModeOkEx(NULL, &Wire) == RKG_DISP_DPMODE_EMPTY,
        "1080p60 with the pixio edid: usable; no link snapshot: no encodable format; no timing: empty");
  Timing.ClockKhz = 2500000u;
  Check(RkgDispCalcDpModeOkEx(&Timing, &Wire) == RKG_DISP_DPMODE_CLOCK,
        "2500000 khz: dropped for the dclk before the wire format is judged");
}

// =====================================================================================================================
// DPA-OUT-HDR VP0 按选中的编码输出
// =====================================================================================================================
// 期望值取自 test\dp_wire_ref.py 的两段（"VP0 DSP_CTRL per encoding" 与 "VP0 DSP_CLK_CTRL per encoding"），
// 脚本注释写出处。DSP_CTRL 的现值取开发板实测的 VP0 读数 0x8000000F（bit31 待机；`0xC00 DSP_CTRL =
// 0x8000000F`），期望值只改 OUT_MODE、R2Y、两位交换、pre_dither_down_en 与待机位，其余位与现值相同。
// DSP_CLK_CTRL 的三条用例：148 500 RGB 的 core 与 out 分频都是 2，两支 4:2:0 的 core 分频是 1。
void
TestDpVp0Wire (void)
{
  // 编码、位深、期望的 DSP_CTRL（点亮时 Standby = 0）。
  static const struct {
    uint32_t    Encoding;
    uint32_t    Bits;
    uint32_t    Want;
    const char *Name;
  } Ctrl[] = {
    { RKG_DISP_WIRE_RGB,    8u,  0x0001000Fu, "rgb 8" },
    { RKG_DISP_WIRE_RGB,    10u, 0x0000000Fu, "rgb 10" },
    { RKG_DISP_WIRE_YUV444, 8u,  0x0000860Fu, "yuv444 8" },
    { RKG_DISP_WIRE_YUV444, 10u, 0x0000860Fu, "yuv444 10" },
    { RKG_DISP_WIRE_YUV422, 8u,  0x0000800Cu, "yuv422 8" },
    { RKG_DISP_WIRE_YUV422, 10u, 0x0000800Cu, "yuv422 10" },
    { RKG_DISP_WIRE_YUV420, 8u,  0x0000800Eu, "yuv420 8" },
    { RKG_DISP_WIRE_YUV420, 10u, 0x0000800Eu, "yuv420 10" },
  };
  // 像素时钟、编码、期望的 dclk、core 分频 log2、out 分频 log2、期望的 DSP_CLK_CTRL（core | out << 2）。
  static const struct {
    uint32_t    ClockKhz;
    uint32_t    Encoding;
    uint32_t    DclkKhz;
    uint32_t    CoreLog;
    uint32_t    OutLog;
    uint32_t    Want;
    const char *Name;
  } Clk[] = {
    { 148500u, RKG_DISP_WIRE_RGB,    148500u, 2u, 2u, 0x0000000Au, "148500 rgb" },
    { 148500u, RKG_DISP_WIRE_YUV420, 74250u,  1u, 2u, 0x00000009u, "148500 yuv420" },
    { 594000u, RKG_DISP_WIRE_YUV420, 297000u, 1u, 2u, 0x00000009u, "594000 yuv420" },
  };
  RKG_DISP_WIN_WRITE W[RKG_DISP_YUV_VP_WRITES];
  uint32_t           Enc;
  uint32_t           Bits;
  uint32_t           DclkKhz;
  uint32_t           CoreLog;
  uint32_t           OutLog;
  uint32_t           Got;
  uint32_t           i;

  Section("DPA-OUT-HDR vp0 wire");

  // ---- DSP_CTRL 的四种编码 × 8/10 位：只改 OUT_MODE、R2Y、两位交换、pre_dither 与待机，其余位取现值 ---------------
  for (i = 0u; i < (uint32_t)(sizeof(Ctrl) / sizeof(Ctrl[0])); i++) {
    Got = RkgDispCalcDpVpDspCtrl(Ctrl[i].Encoding, Ctrl[i].Bits, 0u, 0x8000000Fu);
    Check(Got == Ctrl[i].Want, "%s over the board dsp_ctrl 0x8000000f -> 0x%08x (want 0x%08x)", Ctrl[i].Name,
          (unsigned)Got, (unsigned)Ctrl[i].Want);
  }
  // 4:2:2 的 OUT_MODE 是 DP 的 S888_DUMMY（0xC），不是 HDMI 那一支写的 9：两条互不影响。
  Check((RkgDispCalcDpVpDspCtrl(RKG_DISP_WIRE_YUV422, 8u, 0u, 0u) & RKG_DISP_VOP2_VP_DSP_CTRL_OUT_MASK) ==
            RKG_DISP_VOP2_VP_DSP_CTRL_OUT_DP422 &&
            RKG_DISP_VOP2_VP_DSP_CTRL_OUT_DP422 == 0xCu &&
            RKG_DISP_VOP2_VP_DSP_CTRL_OUT_422 == 0x9u &&
            (RkgDispCalcVpDspCtrl(RKG_DISP_WIRE_YUV422, 8u, 0u, 0u, 0u) & RKG_DISP_VOP2_VP_DSP_CTRL_OUT_MASK) == 0x9u,
        "dp 4:2:2 out_mode 0xc (s888_dummy), the hdmi function keeps 9");
  // 待机位：进待机时只把 bit31 置上，编码的位照算；点亮时再清掉。
  Check(RkgDispCalcDpVpDspCtrl(RKG_DISP_WIRE_RGB, 8u, 1u, 0x0001000Fu) == 0x8001000Fu &&
            RkgDispCalcDpVpDspCtrl(RKG_DISP_WIRE_RGB, 8u, 0u, 0x8001000Fu) == 0x0001000Fu,
        "standby: set on top of the rgb 8 bits, cleared again when lighting up");

  // ---- DSP_CLK_CTRL：两条 4:2:0 的 dclk 是像素时钟的一半，core 分频写 1；out 分频都是 2 ----------------------------
  for (i = 0u; i < (uint32_t)(sizeof(Clk) / sizeof(Clk[0])); i++) {
    DclkKhz = 0u;
    CoreLog = 0u;
    OutLog = 0u;
    Got = RkgDispCalcDpDclk(Clk[i].ClockKhz, Clk[i].Encoding, &DclkKhz, &CoreLog, &OutLog);
    Check(Got == 1u && DclkKhz == Clk[i].DclkKhz && CoreLog == Clk[i].CoreLog && OutLog == Clk[i].OutLog &&
              RkgDispCalcDpVpWrites(RKG_DISP_VP0, Clk[i].Encoding, CoreLog, OutLog, W, RKG_DISP_YUV_VP_WRITES) ==
                  RKG_DISP_YUV_VP_WRITES &&
              W[2].Off == RKG_DISP_VOP2_VP_CLK_CTRL(RKG_DISP_VP0) &&
              W[2].Mask == (RKG_DISP_VOP2_VP_CLK_CTRL_CORE_MASK | RKG_DISP_VOP2_VP_CLK_CTRL_OUT_MASK) &&
              W[2].Val == Clk[i].Want,
          "%s: dclk %u khz, core log2 %u, out log2 %u -> dsp_clk_ctrl 0x%08x (want 0x%08x)", Clk[i].Name,
          (unsigned)DclkKhz, (unsigned)CoreLog, (unsigned)OutLog, (unsigned)W[2].Val, (unsigned)Clk[i].Want);
  }
  // 同一支里另两笔：YCbCr 时 OVL_CTRL 的本 VP 位与 DSP_BG 的 YCbCr 黑，RGB 时两笔都写 0。
  Check(RkgDispCalcDpVpWrites(RKG_DISP_VP0, RKG_DISP_WIRE_YUV420, 1u, 2u, W, RKG_DISP_YUV_VP_WRITES) ==
            RKG_DISP_YUV_VP_WRITES &&
            W[0].Off == RKG_DISP_VOP2_OVL_CTRL && W[0].Mask == RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP0) &&
            W[0].Val == RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP0) &&
            W[1].Off == RKG_DISP_VOP2_VP_DSP_BG(RKG_DISP_VP0) && W[1].Mask == RKG_DISP_LAYER_ANY &&
            W[1].Val == RKG_DISP_VOP2_VP_DSP_BG_YUV_BLACK && W[2].Val == 0x00000009u,
        "yuv420 vp writes: ovl bit0 set, dsp_bg 0x20010200, dsp_clk_ctrl 0x00000009");
  Check(RkgDispCalcDpVpWrites(RKG_DISP_VP0, RKG_DISP_WIRE_RGB, 2u, 2u, W, RKG_DISP_YUV_VP_WRITES) ==
            RKG_DISP_YUV_VP_WRITES &&
            W[0].Val == 0u && W[1].Val == 0u && W[2].Val == 0x0000000Au,
        "rgb vp writes: ovl bit0 clear, dsp_bg 0, clk core 2 out 2");
  Check(RkgDispCalcDpVpWrites(RKG_DISP_VP0, RKG_DISP_WIRE_RGB, 2u, 2u, W, 2u) == 0u &&
            RkgDispCalcDpVpWrites(RKG_DISP_VP0, RKG_DISP_WIRE_RGB, 2u, 2u, NULL, RKG_DISP_YUV_VP_WRITES) == 0u &&
            RkgDispCalcDpVpWrites(RKG_DISP_VP0, RKG_DISP_WIRE_RGB, 4u, 2u, W, RKG_DISP_YUV_VP_WRITES) == 0u,
        "vp write list: capacity too small, no output buffer or a divider outside [1:0] -> 0 writes");

  // ---- 本次的线路格式与换模式比较 ----------------------------------------------------------------------------------
  // 记录没生效（旧入口、移除、色彩空间不支持）：RGB 8 位。
  Enc = 0xAAAAAAAAu;
  Bits = 0xAAAAAAAAu;
  RkgDispCalcDpWireWant(0u, RKG_DISP_WIRE_YUV420, 10u, &Enc, &Bits);
  Check(Enc == RKG_DISP_WIRE_RGB && Bits == 8u, "record not in effect: rgb 8 bit (enc %u, %u bit)", (unsigned)Enc,
        (unsigned)Bits);
  RkgDispCalcDpWireWant(1u, RKG_DISP_WIRE_YUV422, 10u, &Enc, &Bits);
  Check(Enc == RKG_DISP_WIRE_YUV422 && Bits == 10u, "record in effect: yuv422 10 bit (enc %u, %u bit)", (unsigned)Enc,
        (unsigned)Bits);
  RkgDispCalcDpWireWant(1u, RKG_DISP_WIRE_YUV420, 12u, &Enc, &Bits);
  Check(Enc == RKG_DISP_WIRE_YUV420 && Bits == 8u, "a 12 bit record: yuv420 at 8 bit (the controller has 8 and 10)");
  RkgDispCalcDpWireWant(1u, 7u, 10u, &Enc, &Bits);
  Check(Enc == RKG_DISP_WIRE_RGB && Bits == 10u, "an undefined encoding value: rgb at the recorded depth");
  RkgDispCalcDpWireWant(1u, RKG_DISP_WIRE_YUV444, 10u, NULL, NULL);
  Check(1u, "null outputs: nothing written, no crash");

  // 同一模式、编码由 RGB 8 改 4:2:2 8：要换模式；色彩空间由 0 改 12（编码与位深不变）由另一处判定，
  // RkgDispCalcDpWireSame 只比编码与位深。实际换模式比较把色彩空间也算进去（RkgDispCalcCsRedo），因此色彩空间变化
  // 同样整次重做同一模式。
  Check(RkgDispCalcDpWireSame(RKG_DISP_WIRE_YUV422, 8u, RKG_DISP_WIRE_RGB, 8u) == 0u &&
            RkgDispCalcDpWireSame(RKG_DISP_WIRE_RGB, 10u, RKG_DISP_WIRE_RGB, 8u) == 0u,
        "rgb 8 -> yuv422 8 and rgb 8 -> rgb 10: the wire format changes");
  Check(RkgDispCalcDpWireSame(RKG_DISP_WIRE_YUV422, 8u, RKG_DISP_WIRE_YUV422, 8u) == 1u &&
            RkgDispCalcDpWireSame(RKG_DISP_WIRE_RGB, 8u, RKG_DISP_WIRE_RGB, 8u) == 1u,
        "the same encoding and depth (a colour space only change is not part of this comparison): no mode change");
  Check(RkgDispCalcDpWireSame(RKG_DISP_WIRE_YUV422, 0u, RKG_DISP_WIRE_YUV422, 8u) == 1u,
        "a zero depth counts as 8 bit");
}

// =====================================================================================================================
// DPA-OUT-TGT-HPD 目标 2（DP）的热插拔：两次连接器快照的比较
// =====================================================================================================================
// 输入用开发板实测的连接器状态（连接器驱动 0.22.23.21，USB-C 转 HDMI 转接头：available 1、dp-configured 1、
// pin-assignment C、dp-lanes 4、hpd 高、irq-hpd 0）与
// SDK 枚举 UCMTCPCI_PORT_CONTROLLER_DISPLAYPORT_PIN_ASSIGNMENT 的每个取值（含 Invalid 与 UFP 的几档）。
void
TestDpEvent (void)
{
  static const uint32_t Pins[] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u };
  RKG_DISP_DP_SNAP Prev;
  RKG_DISP_DP_SNAP Now;
  RKG_DISP_DP_SNAP T;
  uint32_t          I;
  uint32_t          Expect;

  Section("DPA-OUT-TGT-HPD dp events");
  memset(&Now, 0, sizeof(Now));
  Now.Available = 1u;
  Now.DpConfigured = 1u;
  Now.PinAssignment = 3u;                 // C，4 通道
  Now.DpLanes = 4u;
  Now.HpdHigh = 1u;
  Now.IrqHpdSeq = 0u;
  memset(&Prev, 0, sizeof(Prev));
  Check(RkgDispCalcDpEvent(&Prev, &Now) == RKG_DISP_DP_EVENT_CONNECT,
        "the board snapshot against the all-zero one is a connect");
  Check(RkgDispCalcDpEvent(&Now, &Now) == RKG_DISP_DP_EVENT_NONE, "the board snapshot against itself is no change");
  Check(RkgDispCalcDpEvent(&Prev, &Prev) == RKG_DISP_DP_EVENT_NONE, "two all-zero snapshots are no change");
  T = Now;
  T.HpdSeq = 2u;
  Check(RkgDispCalcDpEvent(&Now, &T) == RKG_DISP_DP_EVENT_NONE,
        "hpd seq + 2 with the same level fields is no edge event");
  Check(RkgDispCalcDpHiddenReconnect(&Now, &T) == 1u,
        "hpd seq + 2 while both snapshots are linked is a hidden unplug/replug");
  Check(RkgDispCalcDpHiddenReconnect(&T, &T) == 0u, "the same hpd seq is no hidden reconnect");
  T.HpdHigh = 0u;
  Check(RkgDispCalcDpHiddenReconnect(&Now, &T) == 0u, "hpd ending low is a disconnect edge, not a hidden reconnect");
  T = Now;
  T.HpdSeq = 0u;
  Prev = Now;
  Prev.HpdSeq = 0xFFFFFFFFu;
  Check(RkgDispCalcDpHiddenReconnect(&Prev, &T) == 1u, "hpd seq wrap counts as a hidden reconnect");
  T = Now;
  T.HpdSeq = 2u;

  T = Now;
  T.HpdHigh = 0u;
  Check(RkgDispCalcDpEvent(&Now, &T) == RKG_DISP_DP_EVENT_DISCONNECT, "hpd high -> low is a disconnect");
  T = Now;
  T.Available = 0u;
  Check(RkgDispCalcDpEvent(&Now, &T) == RKG_DISP_DP_EVENT_DISCONNECT, "available 1 -> 0 is a disconnect");
  T = Now;
  T.DpConfigured = 0u;
  Check(RkgDispCalcDpEvent(&Now, &T) == RKG_DISP_DP_EVENT_DISCONNECT, "dp-configured 1 -> 0 is a disconnect");
  T = Now;
  T.DpLanes = 2u;
  Check(RkgDispCalcDpEvent(&Now, &T) == RKG_DISP_DP_EVENT_REPLUG, "4 lanes -> 2 lanes is a replug");
  T = Now;
  T.IrqHpdSeq = 1u;
  Check(RkgDispCalcDpEvent(&Now, &T) == RKG_DISP_DP_EVENT_IRQ_HPD, "irq-hpd seq + 1 is an irq hpd");
  // 序号回绕：0xFFFFFFFF -> 0 与加 1 同一档（按无符号差值判）。
  Prev = Now;
  Prev.IrqHpdSeq = 0xFFFFFFFFu;
  T = Now;
  T.IrqHpdSeq = 0u;
  Check(RkgDispCalcDpEvent(&Prev, &T) == RKG_DISP_DP_EVENT_IRQ_HPD,
        "irq-hpd seq wrap 0xFFFFFFFF -> 0 counts as one more");
  // 判定次序：断开优先于重接与 IRQ_HPD。
  T = Now;
  T.DpLanes = 2u;
  T.IrqHpdSeq = 1u;
  Check(RkgDispCalcDpEvent(&Now, &T) == RKG_DISP_DP_EVENT_REPLUG, "lane change plus irq-hpd is a replug");
  T = Now;
  T.HpdHigh = 0u;
  T.IrqHpdSeq = 1u;
  Check(RkgDispCalcDpEvent(&Now, &T) == RKG_DISP_DP_EVENT_DISCONNECT, "hpd low plus irq-hpd is a disconnect");
  T = Now;
  T.DpLanes = 2u;
  T.HpdHigh = 0u;
  Check(RkgDispCalcDpEvent(&Now, &T) == RKG_DISP_DP_EVENT_DISCONNECT, "lane change plus hpd low is a disconnect");

  // 引脚分配：SDK 枚举的每个取值各一遍（0 Invalid、1/2 DFP A/B、3/4/5 DFP C/D/E、6 DFP F、7～11 UFP A～E）。
  // 只有本板可用的 DFP C、D、E 判接上；DpConfigured 为 0 时一律不判接上。
  for (I = 0u; I < (uint32_t)(sizeof(Pins) / sizeof(Pins[0])); I++) {
    Expect = (Pins[I] == 3u || Pins[I] == 4u || Pins[I] == 5u) ? RKG_DISP_DP_EVENT_CONNECT : RKG_DISP_DP_EVENT_NONE;
    memset(&Prev, 0, sizeof(Prev));
    T = Now;
    T.PinAssignment = Pins[I];
    Check(RkgDispCalcDpEvent(&Prev, &T) == Expect, "pin assignment %u against all zero: %s", Pins[I],
          (Expect == RKG_DISP_DP_EVENT_CONNECT) ? "connect" : "no connect");
    T.DpConfigured = 0u;
    T.DpLanes = 0u;
    Check(RkgDispCalcDpEvent(&Prev, &T) == RKG_DISP_DP_EVENT_NONE,
          "pin assignment %u with dp-configured 0 is never a connect", Pins[I]);
    T.DpLanes = 4u;
    Check(RkgDispCalcDpEvent(&Prev, &T) == RKG_DISP_DP_EVENT_NONE,
          "pin assignment %u with dp-configured 0 and 4 lanes is never a connect", Pins[I]);
  }
  // 引脚分配从 C 变成不可用的值：上一次接着、这一次不再接着，按断开。
  Prev = Now;
  T = Now;
  T.PinAssignment = 0u;
  Check(RkgDispCalcDpEvent(&Prev, &T) == RKG_DISP_DP_EVENT_DISCONNECT,
        "the pin assignment leaving C/D/E disconnects the target");
  // DpConfigured 0 -> 1 而 HPD 已经为高：接上。
  memset(&Prev, 0, sizeof(Prev));
  Prev.Available = 1u;
  Prev.HpdHigh = 1u;
  T = Now;
  Check(RkgDispCalcDpEvent(&Prev, &T) == RKG_DISP_DP_EVENT_CONNECT,
        "dp-configured 0 -> 1 with hpd already high is a connect");
}

// =====================================================================================================================
// DPA-OUT-TGT-HPD 目标 2（DP）的链路守护：这一拍要不要调 RkgDpWatch
// =====================================================================================================================
// 训练通过后每 1 s 读一次链路状态；IRQ_HPD 序号一变化就立即读。用例的基准取开发板实测的连接器状态（连接器驱动
// 0.22.23.21 的 USB-C 转 HDMI 转接头：irq-hpd 0），并覆盖序号回绕 0xFFFFFFFF -> 0。
void
TestDpWatch (void)
{
  Section("DPA-OUT-TGT-HPD dp link watch due");

  // 训练通过、序号没变：不到 1 s 不读，满 1 s 读。
  Check(RkgDispCalcDpWatchDue(1u, 0u, 0u, 0u) == 0u, "trained, 0 ms since the last watch: not yet");
  Check(RkgDispCalcDpWatchDue(1u, 999u, 0u, 0u) == 0u, "trained, 999 ms since the last watch: not yet");
  Check(RkgDispCalcDpWatchDue(1u, 1000u, 0u, 0u) == 1u, "trained, 1000 ms since the last watch: due");
  Check(RkgDispCalcDpWatchDue(1u, 1001u, 0u, 0u) == 1u, "trained, 1001 ms since the last watch: still due");
  Check(RkgDispCalcDpWatchDue(1u, 0u, 7u, 7u) == 0u, "trained, the same irq-hpd seq: not yet");
  Check(RkgDispCalcDpWatchDue(1u, 999u, 7u, 7u) == 0u, "trained, the same seq at 999 ms: not yet");

  // 序号加 1：不管距上次多久都立即读。
  Check(RkgDispCalcDpWatchDue(1u, 0u, 8u, 7u) == 1u, "irq-hpd seq + 1 at 0 ms: due at once");
  Check(RkgDispCalcDpWatchDue(1u, 250u, 8u, 7u) == 1u, "irq-hpd seq + 1 at 250 ms: due at once");
  Check(RkgDispCalcDpWatchDue(1u, 0u, 0u, 0xFFFFFFFFu) == 1u, "irq-hpd seq wrap 0xFFFFFFFF -> 0: due at once");
  Check(RkgDispCalcDpWatchDue(1u, 500u, 12u, 7u) == 1u, "irq-hpd seq + 5: due at once");

  // 没有训练通过：只有序号变化才调（RkgDpWatch 自己按未上电或未训练直接返回）。
  Check(RkgDispCalcDpWatchDue(0u, 1000u, 3u, 3u) == 0u, "not trained, 1000 ms: nothing to watch");
  Check(RkgDispCalcDpWatchDue(0u, 100000u, 3u, 3u) == 0u, "not trained, 100 s: nothing to watch");
  Check(RkgDispCalcDpWatchDue(0u, 0u, 4u, 3u) == 1u, "not trained but the irq-hpd seq changed: due");
  // 方向不比大小，只判变化：差值为 0x80000000 也算变过。
  Check(RkgDispCalcDpWatchDue(0u, 0u, 0x80000000u, 0u) == 1u, "a seq difference of 0x80000000 is still a change");
}

// =====================================================================================================================
// DPA-OUT-TGT-HPD 目标 2（DP）的重连预算：快照不变也按退避重试，达到上限停止，真实断开与成功恢复重置
// =====================================================================================================================
void
TestDpRetry (void)
{
  RKG_DISP_DP_RETRY R;
  uint64_t          T;
  uint64_t          Due;
  uint32_t          A;
  uint32_t          N;

  Section("DPA-OUT-TGT-HPD dp reconnect retry");
  Check(RkgDispCalcDpRetryDelayMs(0u) == 1000u && RkgDispCalcDpRetryDelayMs(1u) == 2000u &&
        RkgDispCalcDpRetryDelayMs(2u) == 4000u && RkgDispCalcDpRetryDelayMs(3u) == 8000u &&
        RkgDispCalcDpRetryDelayMs(20u) == 8000u,
        "backoff: 1, 2, 4, 8 seconds, then capped at 8 seconds");

  // 快照不变化也按预算重试：linked + connected 0 先排 1 s，到点回 CONNECT；失败后同一快照再排下一档。
  memset(&R, 0, sizeof(R));
  T = 1000000ull;
  A = RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, T);
  Due = T + 1000ull * 10000ull;
  Check(A == RKG_DISP_DP_RETRY_ACT_ARMED && R.Episode == RKG_DISP_DP_RETRY_EP_CONNECT && R.Armed == 1u &&
        R.Due100ns == Due && R.Attempts == 0u,
        "unchanged linked snapshot with child disconnected: first retry armed in 1 second");
  Check(RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, Due - 10000ull) == RKG_DISP_DP_RETRY_ACT_NONE,
        "one millisecond before the deadline: no retry");
  A = RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, Due);
  Check(A == RKG_DISP_DP_RETRY_ACT_CONNECT && R.Attempts == 1u && R.Armed == 0u,
        "at the deadline with the same snapshot: retry connect once");
  T = Due + 250ull * 10000ull;
  A = RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, T);
  Due = T + 2000ull * 10000ull;
  Check(A == RKG_DISP_DP_RETRY_ACT_ARMED && R.Due100ns == Due && R.Attempts == 1u,
        "the retry failed and the snapshot is still unchanged: second retry armed 2 seconds later");

  // 继续走第 2～4 次：每次到点只重试一次；第四次失败之后第一次查询回 EXHAUSTED，之后不再重复。
  for (N = 2u; N <= RKG_DISP_DP_RETRY_MAX; N++) {
    Due = R.Due100ns;
    Check(RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, Due) == RKG_DISP_DP_RETRY_ACT_CONNECT &&
          R.Attempts == N, "retry %u of %u fires at its deadline", (unsigned)N, (unsigned)RKG_DISP_DP_RETRY_MAX);
    T = Due + 250ull * 10000ull;
    A = RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, T);
    if (N == RKG_DISP_DP_RETRY_MAX) {
      Check(A == RKG_DISP_DP_RETRY_ACT_EXHAUSTED && R.Attempts == RKG_DISP_DP_RETRY_MAX,
            "after the last retry fails: the budget is exhausted");
    } else {
      Check(A == RKG_DISP_DP_RETRY_ACT_ARMED && R.Attempts == N,
            "after retry %u fails: the next backoff is armed", (unsigned)N);
    }
  }
  Check(RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, T + 9999999ull) == RKG_DISP_DP_RETRY_ACT_NONE,
        "budget exhausted: the unchanged snapshot is not retried again");

  // 真实断开重置：快照再次表示接着时，预算从第一次退避重新开始。
  A = RkgDispCalcDpRetryStep(&R, 0u, 0u, 0u, 0u, T + 10000000ull);
  Check(A == RKG_DISP_DP_RETRY_ACT_NONE && R.Episode == RKG_DISP_DP_RETRY_EP_NONE && R.Attempts == 0u &&
        R.Exhausted == 0u, "a real unlink resets the retry budget");
  T += 20000000ull;
  A = RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, T);
  Check(A == RKG_DISP_DP_RETRY_ACT_ARMED && R.Attempts == 0u && R.Due100ns == T + 1000ull * 10000ull,
        "after a real unplug/replug generation: the first 1 second budget is available again");
  R.Attempts = 3u;
  A = RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 1u, T + 10000ull);
  Check(A == RKG_DISP_DP_RETRY_ACT_NONE && R.Episode == RKG_DISP_DP_RETRY_EP_NONE && R.Attempts == 0u,
        "a short unplug/replug observed through the hpd sequence resets the budget even when the level snapshot is unchanged");

  // 初次接上成功立即重置；恢复段只重报 connect 不算成功，重新点亮（DpAppliedValid）才重置。
  memset(&R, 0, sizeof(R));
  T = 5000000ull;
  (VOID)RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, T);
  R.Attempts = 2u;
  (VOID)RkgDispCalcDpRetryStep(&R, 1u, 1u, 0u, 0u, T + 10000ull);
  Check(R.Episode == RKG_DISP_DP_RETRY_EP_NONE && R.Attempts == 0u,
        "initial connect success resets the budget even without an applied mode");

  memset(&R, 0, sizeof(R));
  (VOID)RkgDispCalcDpRetryStep(&R, 1u, 1u, 0u, 0u, T);
  A = RkgDispCalcDpRetryStep(&R, 1u, 0u, 0u, 0u, T + 10000ull);
  Check(A == RKG_DISP_DP_RETRY_ACT_ARMED && R.Episode == RKG_DISP_DP_RETRY_EP_RECOVERY,
        "connected 1 -> 0 while the physical snapshot stays linked: a recovery episode");
  R.Attempts = 1u;
  (VOID)RkgDispCalcDpRetryStep(&R, 1u, 1u, 0u, 0u, T + 20000ull);
  Check(R.Episode == RKG_DISP_DP_RETRY_EP_RECOVERY && R.Attempts == 1u,
        "recovery reconnect without an applied mode: the budget is not reset (no infinite reconnect/mode-fail loop)");
  (VOID)RkgDispCalcDpRetryStep(&R, 1u, 1u, 1u, 0u, T + 30000ull);
  Check(R.Episode == RKG_DISP_DP_RETRY_EP_NONE && R.Attempts == 0u,
        "recovery reconnect with an applied mode: success resets the budget");
}

// =====================================================================================================================
// DPA-OUT-TGT-SET 目标 2（DP）换模式的第 2 步：V0PLL 与 dclk_vop0 的写入序列与"与当前相同时不重写"
// =====================================================================================================================
// 期望值按驱动同一套算式算出（CRU 全部高 16 位写使能，写值 = 掩码 << 16 | 值）。
// 两档像素时钟的频点与分频取 T5 的表：148 500 kHz → 594 MHz（p2 m198 s2 k0）分频 4；533 250 kHz → 2 136 MHz
// （p2 m356 s1 k0）分频 4。当前值取开发板实测：PLL_CON(88)～(94) = 0xC6、0x42、0、0、0、0、0x9400，
// MODE_CON0 = 0x544，CLKSEL_CON111 = 0x201，CLKSEL_CON112 = 0xC01，GATE_CON52 = 0。
static void
ApplyDpClock (RKG_DISP_DPCLK_CUR *Cur, const RKG_DISP_DPCLK_WRITE *W, uint32_t Count)
{
  uint32_t *Field[RKG_DISP_DPCLK_REG_COUNT];
  uint32_t  I;
  uint32_t  R;
  uint32_t  M;

  Field[0] = &Cur->ModeCon0;
  Field[1] = &Cur->PllConM;
  Field[2] = &Cur->PllConP;
  Field[3] = &Cur->PllConK;
  Field[4] = &Cur->ClkSel111;
  Field[5] = &Cur->ClkSel112;
  Field[6] = &Cur->GateCon52;
  for (I = 0u; I < Count; I++) {
    R = RkgDispCalcDpClkIndex(W[I].Off);
    if (R >= RKG_DISP_DPCLK_REG_COUNT) {
      continue;                            // 不认识的偏移：不模拟（驱动那边判为要写）
    }
    M = W[I].Val >> 16;
    *Field[R] = (*Field[R] & ~M) | (W[I].Val & M);
  }
}

void
TestDpSetClock (void)
{
  static const struct {
    uint32_t ClockKhz;
    uint32_t P;
    uint32_t M;
    uint32_t S;
    int32_t  K;
    uint32_t Div;
  } Picks[2] = {
    { 148500u, 2u, 198u, 2u, 0, 4u },
    { 533250u, 2u, 356u, 1u, 0, 4u },
  };
  // 两档的十笔写入（偏移、写入值），次序同驱动：切慢速、断电、m、p 与 s、k、上电、正常、CLKSEL_CON111、
  // CLKSEL_CON112、GATE_CON52。
  static const struct {
    uint32_t Off;
    uint32_t Val;
  } Want[2][RKG_DISP_DPCLK_WRITE_COUNT] = {
    {
      { 0x280u, 0x00300000u }, { 0x164u, 0x20002000u }, { 0x160u, 0x03FF00C6u }, { 0x164u, 0x01FF0082u },
      { 0x168u, 0xFFFF0000u }, { 0x164u, 0x20000000u }, { 0x280u, 0x00300010u }, { 0x4BCu, 0x01FF0103u },
      { 0x4C0u, 0x01800000u }, { 0x8D0u, 0x24000000u },
    },
    {
      { 0x280u, 0x00300000u }, { 0x164u, 0x20002000u }, { 0x160u, 0x03FF0164u }, { 0x164u, 0x01FF0042u },
      { 0x168u, 0xFFFF0000u }, { 0x164u, 0x20000000u }, { 0x280u, 0x00300010u }, { 0x4BCu, 0x01FF0103u },
      { 0x4C0u, 0x01800000u }, { 0x8D0u, 0x24000000u },
    },
  };
  RKG_DISP_V0PLL_PICK  Pick;
  RKG_DISP_DPCLK_WRITE Seq[2][RKG_DISP_DPCLK_WRITE_COUNT];
  RKG_DISP_DPCLK_WRITE W[RKG_DISP_DPCLK_WRITE_COUNT];
  RKG_DISP_DPCLK_CUR   Board;
  RKG_DISP_DPCLK_CUR   Cur;
  uint32_t             I;
  uint32_t             J;
  uint32_t             N;
  uint32_t             Bad;

  Section("DPA-OUT-TGT-SET v0pll writes");

  // ---- 两档：频点取 T5 的选频，十笔写入逐笔对偏移与写入值 ----------------------------------------------------
  for (I = 0u; I < 2u; I++) {
    memset(&Pick, 0, sizeof(Pick));
    N = RkgDispCalcV0pllPick(Picks[I].ClockKhz, &Pick);
    Check(N == 1u && Pick.Rate.P == Picks[I].P && Pick.Rate.M == Picks[I].M && Pick.Rate.S == Picks[I].S &&
              Pick.Rate.K == Picks[I].K && Pick.Div == Picks[I].Div,
          "%u khz: the pick is p %u m %u s %u k %d over a divider of %u", Picks[I].ClockKhz, Pick.Rate.P, Pick.Rate.M,
          Pick.Rate.S, Pick.Rate.K, Pick.Div);
    memset(Seq[I], 0xAA, sizeof(Seq[I]));
    N = RkgDispCalcDpClkWrites(Pick.Rate.P, Pick.Rate.M, Pick.Rate.S, Pick.Rate.K, Pick.Div, Seq[I],
                               RKG_DISP_DPCLK_WRITE_COUNT);
    Check(N == RKG_DISP_DPCLK_WRITE_COUNT, "%u khz: %u write(s) for one rate change", Picks[I].ClockKhz, N);
    Bad = 0u;
    for (J = 0u; J < RKG_DISP_DPCLK_WRITE_COUNT; J++) {
      Check(Seq[I][J].Off == Want[I][J].Off && Seq[I][J].Val == Want[I][J].Val,
            "%u khz step %u: cru +0x%03x write 0x%08x (want +0x%03x 0x%08x)", Picks[I].ClockKhz, J + 1u,
            Seq[I][J].Off, Seq[I][J].Val, Want[I][J].Off, Want[I][J].Val);
      // 高 16 位是写使能掩码：每笔都不为 0，低 16 位没有掩码之外的位（否则那一笔会写到别的字段上）。
      if ((Seq[I][J].Val >> 16) == 0u || ((Seq[I][J].Val & 0xFFFFu) & ~(Seq[I][J].Val >> 16)) != 0u) {
        Bad++;
      }
    }
    Check(Bad == 0u, "%u khz: every write has a non-zero mask in the high half and no value bit outside it",
          Picks[I].ClockKhz);
  }
  // 偏移：MODE_CON0 0x280、PLL_CON(88)/(89)/(90)/(94) = 0x160/0x164/0x168/0x178、CLKSEL_CON111 0x4BC、
  // CLKSEL_CON112 0x4C0、CLKGATE_CON52 0x8D0。
  Check(RKG_DISP_CRU_MODE_CON0_OFF == 0x280u && RKG_DISP_CRU_V0PLL_M_OFF == 0x160u &&
            RKG_DISP_CRU_V0PLL_P_OFF == 0x164u && RKG_DISP_CRU_V0PLL_K_OFF == 0x168u &&
            RKG_DISP_CRU_V0PLL_LOCK_OFF == 0x178u && RKG_DISP_CRU_CLKSEL111_OFF == 0x4BCu &&
            RKG_DISP_CRU_CLKSEL112_OFF == 0x4C0u && RKG_DISP_CRU_GATE52_OFF == 0x8D0u,
        "the cru offsets are 0x280, 0x160/0x164/0x168/0x178, 0x4BC, 0x4C0 and 0x8D0");

  // ---- 参数的范围：越界一笔不写 ------------------------------------------------------------------------------
  Check(RkgDispCalcDpClkWrites(0u, 198u, 2u, 0, 4u, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkWrites(64u, 198u, 2u, 0, 4u, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkWrites(2u, 0u, 2u, 0, 4u, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkWrites(2u, 1024u, 2u, 0, 4u, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkWrites(2u, 198u, 8u, 0, 4u, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkWrites(2u, 198u, 2u, 0, 0u, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkWrites(2u, 198u, 2u, 0, 129u, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkWrites(2u, 198u, 2u, 0, 4u, W, RKG_DISP_DPCLK_WRITE_COUNT - 1u) == 0u &&
            RkgDispCalcDpClkWrites(2u, 198u, 2u, 0, 4u, NULL, RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
        "p 0/64, m 0/1024, s 8, divider 0/129, a short buffer and a null output give no write");
  Check(RkgDispCalcDpClkWrites(2u, 198u, 2u, -32769, 4u, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkWrites(2u, 198u, 2u, 32768, 4u, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkWrites(2u, 198u, 2u, -32768, 4u, W, RKG_DISP_DPCLK_WRITE_COUNT) ==
                RKG_DISP_DPCLK_WRITE_COUNT &&
            W[RKG_DISP_DPCLK_STEP_K].Val == 0xFFFF8000u,
        "k is a signed 16-bit field: -32768 writes 0x8000, -32769 and 32768 are rejected");
  Check(RkgDispCalcDpClkWrites(2u, 198u, 2u, 0, 128u, W, RKG_DISP_DPCLK_WRITE_COUNT) == RKG_DISP_DPCLK_WRITE_COUNT &&
            W[RKG_DISP_DPCLK_STEP_SEL111].Val == 0x01FF017Fu,
        "a divider of 128 writes 127 into clksel_con111 bit6:0");

  // ---- 与当前相同时不重写：开发板实测的七个读回 --------------------------------------------------------------
  memset(&Board, 0, sizeof(Board));
  Board.ModeCon0 = 0x00000544u;
  Board.PllConM = 0x000000C6u;
  Board.PllConP = 0x00000042u;
  Board.PllConK = 0x00000000u;
  Board.ClkSel111 = 0x00000201u;
  Board.ClkSel112 = 0x00000C01u;
  Board.GateCon52 = 0x00000000u;
  Board.PllLock = 0x00009400u;
  Check((Board.ModeCon0 & RKG_DISP_CRU_MODE_V0PLL_MASK) == RKG_DISP_CRU_MODE_V0PLL_SLOW &&
            (Board.PllLock & RKG_DISP_CRU_V0PLL_LOCK) != 0u,
        "the board mode_con0 0x544 has v0pll at slow and pll_con94 0x9400 reports locked");
  Check(RkgDispCalcDpClkSame(&Board, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkSame(&Board, Seq[1], RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
        "the board readings need both rate changes written (v0pll is bypassed and clksel_con111 picks gpll)");

  for (I = 0u; I < 2u; I++) {
    Cur = Board;
    ApplyDpClock(&Cur, Seq[I], RKG_DISP_DPCLK_WRITE_COUNT);
    Check(RkgDispCalcDpClkSame(&Cur, Seq[I], RKG_DISP_DPCLK_WRITE_COUNT) == 1u,
          "%u khz: after the sequence is applied nothing is written again", Picks[I].ClockKhz);
    Check(RkgDispCalcDpClkSame(&Cur, Seq[1u - I], RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
          "%u khz: the other rate still has to be written", Picks[I].ClockKhz);
  }
  Cur = Board;
  ApplyDpClock(&Cur, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT);
  Check(Cur.ModeCon0 == 0x00000554u && Cur.PllConM == 0x000000C6u && Cur.PllConP == 0x00000082u &&
            Cur.PllConK == 0x00000000u && Cur.ClkSel111 == 0x00000303u && Cur.ClkSel112 == 0x00000C01u &&
            Cur.GateCon52 == 0x00000000u,
        "148500 khz applied onto the board readings: mode 0x554, con89 0x82, clksel111 0x303, the rest unchanged");

  // 逐个字段改坏：每一项都判为要写。
  Cur = Board;
  ApplyDpClock(&Cur, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT);
  {
    RKG_DISP_DPCLK_CUR T;

    T = Cur;
    T.ModeCon0 = 0x00000544u;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
          "mode_con0 back at slow: has to be written");
    T = Cur;
    T.PllConM = 0x000000C5u;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u, "m 197: has to be written");
    T = Cur;
    T.PllConP = 0x00000042u;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u, "s 1: has to be written");
    T = Cur;
    T.PllConK = 0x00000001u;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u, "k 1: has to be written");
    T = Cur;
    T.ClkSel111 = 0x00000303u & ~RKG_DISP_CRU_CLKSEL111_MUX_MASK;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
          "clksel_con111 back on gpll: has to be written");
    T = Cur;
    T.ClkSel111 = 0x00000307u;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
          "clksel_con111 with a divider of 8: has to be written");
    T = Cur;
    T.ClkSel112 = 0x00000D01u;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
          "dclk_vop0 on the hdmi phy1 pixel clock: has to be written");
    T = Cur;
    T.GateCon52 = 0x00000400u;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
          "clkgate_con52 gate bit10 closed: has to be written");
    T = Cur;
    T.PllLock = 0x00001400u;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u, "not locked: has to be written");
    T = Cur;
    T.ModeCon0 = 0x00000554u;
    T.PllConP = 0x00000083u;
    Check(RkgDispCalcDpClkSame(&T, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
          "p 3 with everything else right: has to be written");
  }

  // 空指针与空序列、不认识的偏移都判为要写（不当作"已经设好"）。
  Check(RkgDispCalcDpClkSame(NULL, Seq[0], RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkSame(&Cur, NULL, RKG_DISP_DPCLK_WRITE_COUNT) == 0u &&
            RkgDispCalcDpClkSame(&Cur, Seq[0], 0u) == 0u,
        "null and empty inputs are never 'already set'");
  memcpy(W, Seq[0], sizeof(W));
  W[RKG_DISP_DPCLK_STEP_GATE52].Off = 0x8D4u;
  Check(RkgDispCalcDpClkSame(&Cur, W, RKG_DISP_DPCLK_WRITE_COUNT) == 0u,
        "a write to an unknown offset is never 'already set'");
}

// =====================================================================================================================
// DPA-OUT-TGT-BOOT 开机清固件留在 DP0 上的接口位：`DSP_IF_EN` 的 bit0 与 bit13:12 指的提交口
// =====================================================================================================================
// 开发板实测（Windows 运行中，GPU 内核驱动接管两个 HDMI 口之后）`DSP_IF_EN` = `0x00060028`：bit0 = 0，DP0 没接在
// 任何视频端口上，这一步不改。固件把 DP0 接在 VP2 时是 `0x00062029`（bit0 = 1、bit13:12 = 2），清 bit0 之后是
// `0x00062028`，要提交的端口是 VP2（`CFG_DONE` = `0x00048004`）。期望值按驱动同一套算式算出
// （`fw dp0 on vp2: 00062029 -> 00062028`）。
void
TestFwDpIfClear (void)
{
  uint32_t IfEn = 0xAAAAAAAAu;
  uint32_t CfgDone = 0xAAAAAAAAu;

  Section("DPA-OUT-TGT-BOOT firmware dp0 interface bit");

  // ---- 开发板实测：bit0 已为 0，一个字段都不动，不用提交 ----
  Check(RkgDispCalcFwDpIfClear(0x00060028u, &IfEn, &CfgDone) == 0u && IfEn == 0x00060028u && CfgDone == 0u,
        "board reading 0x00060028 (dp0 off): nothing to change, no cfg_done");
  // ---- 固件接在 VP2：清 bit0、提交 VP2 ----
  IfEn = 0u;
  CfgDone = 0u;
  Check(RkgDispCalcFwDpIfClear(0x00062029u, &IfEn, &CfgDone) == 1u && IfEn == 0x00062028u &&
        CfgDone == 0x00048004u,
        "firmware dp0 on vp2 (0x00062029): write 0x00062028, commit vp2 with 0x00048004");
  // ---- 四个视频端口各一遍：CFG_DONE = bit15 | bit(vp) | bit(vp) << 16，与 dispout_regs.h 的三个常量一致 ----
  IfEn = 0u;
  Check(RkgDispCalcFwDpIfClear(0x00060029u, &IfEn, &CfgDone) == 1u && IfEn == 0x00060028u &&
        CfgDone == RKG_DISP_CFG_DONE_VP0 && CfgDone == 0x00018001u, "bit13:12 = 0: commit vp0 (0x00018001)");
  Check(RkgDispCalcFwDpIfClear(0x00061029u, &IfEn, &CfgDone) == 1u && IfEn == 0x00061028u &&
        CfgDone == RKG_DISP_CFG_DONE_VP1 && CfgDone == 0x00028002u, "bit13:12 = 1: commit vp1 (0x00028002)");
  Check(RkgDispCalcFwDpIfClear(0x00062029u, &IfEn, &CfgDone) == 1u && IfEn == 0x00062028u &&
        CfgDone == RKG_DISP_CFG_DONE_VP2, "bit13:12 = 2: commit vp2 (the firmware's own video port)");
  Check(RkgDispCalcFwDpIfClear(0x00063029u, &IfEn, &CfgDone) == 1u && IfEn == 0x00063028u &&
        CfgDone == 0x00088008u, "bit13:12 = 3: commit vp3 (0x00088008)");
  // ---- 出参可为 NULL：结论照算，不改别的位 ----
  Check(RkgDispCalcFwDpIfClear(0x00062029u, NULL, NULL) == 1u && RkgDispCalcFwDpIfClear(0x00060029u, NULL, NULL) == 1u,
        "null outputs: the decision is still 1 when bit0 is set");
  // ---- 两个 HDMI 口与 DSP_IF_CTRL 的字段不在这一笔里：bit3/bit5 与 [19:16] 原样写回 ----
  IfEn = 0u;
  Check(RkgDispCalcFwDpIfClear(0x000E1029u, &IfEn, &CfgDone) == 1u && IfEn == 0x000E1028u,
        "the hdmi0/hdmi1 enable bits and their mux fields are kept (0x000e1029 -> 0x000e1028)");
  // ---- DP0 的字段与两个 HDMI 口不重叠：清位只动 bit0 ----
  Check((0x00060028u & RKG_DISP_VOP2_DSP_IF_EN_DP0_MASK) == 0u,
        "the dp0 fields do not overlap the two hdmi ports in the board reading");
}

// =====================================================================================================================
// DPA-OUT-TGT-SET 目标 2（DP）换模式的第 3～5 步：VP0 的接口位、时序与失败收尾
// =====================================================================================================================
// 期望值按驱动同一套算式算出。接口位的开发板实测（GPU 内核驱动接管两个 HDMI 口之后）
// 为 DSP_IF_EN = 0x00060028、DSP_IF_POL = 0x10000000。时序两档：1920×1080@60 CEA（148 500 kHz）与 3840×2160@60
// CVT 缩减消隐（533 250 kHz，总尺寸 4000×2222，Pixio 的 4K30 详细时序是同一族）。VP0 的 port mux 在 T8 的槽划分
// 之后是 0：bg_ovl_dly = (7 - 0) << 1 = 14、bg_dly = 54 - 14 = 40。
void
TestDpSetMode (void)
{
  static const struct {
    uint32_t ClockKhz;
    uint32_t Hd;
    uint32_t Hss;
    uint32_t Hse;
    uint32_t Ht;
    uint32_t Vd;
    uint32_t Vss;
    uint32_t Vse;
    uint32_t Vt;
    uint32_t BgDly;
    uint32_t W[RKG_DISP_VP_WRITE_COUNT];
    uint32_t Pol;
  } Modes[2] = {
    { 148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 40u,
      { 0x0898002Cu, 0x00C00840u, 0x04650005u, 0x00290461u, 0x03E7002Cu }, 0x3u },
    { 533250u, 3840u, 3888u, 3920u, 4000u, 2160u, 2163u, 2168u, 2222u, 40u,
      { 0x0FA00020u, 0x00700F70u, 0x08AE0005u, 0x003B08ABu, 0x07A70020u }, 0x3u },
  };
  static const uint32_t Off[RKG_DISP_VP_WRITE_COUNT] = { 0xC48u, 0xC4Cu, 0xC50u, 0xC54u, 0xC30u };
  static const uint32_t PostOff[RKG_DISP_VP_POST_WRITES] = { 0xC34u, 0xC38u, 0xC3Cu, 0xC40u, 0x6E0u };
  RKG_DISP_EDID_MODE   M;
  RKG_DISP_BASE_WRITE  W[RKG_DISP_VP_WRITE_COUNT];
  RKG_DISP_WIN_WRITE   Post[RKG_DISP_VP_POST_WRITES];
  RKG_DISP_DPSET_FAIL  F;
  uint32_t             BgDly;
  uint32_t             Pol;
  uint32_t             I;
  uint32_t             J;
  uint32_t             Want;
  uint32_t             Mask;
  uint32_t             BgOvlDly;

  Section("DPA-OUT-TGT-SET dp vp0 and interface bits");

  // ---- DSP_IF_EN：开发板实测 0x00060028 → 点亮 0x00060029 → 关 0x00060028；两个 HDMI 口的字段不动 ------------
  Check(RkgDispCalcDpIfEn(0x00060028u, 1u) == 0x00060029u,
        "dsp_if_en 0x00060028 -> 0x00060029 (dp0 on, mux 0 = vp0)");
  Check(RkgDispCalcDpIfEn(0x00060029u, 0u) == 0x00060028u, "dsp_if_en 0x00060029 -> 0x00060028 (dp0 off)");
  Check(RkgDispCalcDpIfEn(0x000E0029u, 0u) == 0x000E0028u,
        "dsp_if_en with hdmi0/hdmi1 enabled keeps their bits (0x000e0029 -> 0x000e0028)");
  Check(RkgDispCalcDpIfEn(0x00062029u, 0u) == 0x00062028u && RkgDispCalcDpIfEn(0x00062029u, 1u) == 0x00060029u,
        "a firmware mux 2 (vp2) keeps its bits when dp0 is turned off; turning dp0 on selects mux 0 (vp0)");
  Check((RKG_DISP_VOP2_DSP_IF_EN_DP0_MASK & 0x00060028u) == 0u,
        "the dp0 fields do not overlap the two hdmi ports in the board reading");

  // ---- DSP_IF_POL：bit8 行同步正、bit9 场同步正；bit28 保留 ------------------------------------------------
  Check(RkgDispCalcDpIfPol(0x10000000u, 1u, 1u) == 0x10000300u, "+/+ -> 0x10000300 on the board reading 0x10000000");
  Check(RkgDispCalcDpIfPol(0x10000000u, 0u, 0u) == 0x10000000u, "-/- -> 0x10000000 (both positive bits clear)");
  Check(RkgDispCalcDpIfPol(0x10000000u, 1u, 0u) == 0x10000100u, "+/- -> 0x10000100 (hsync positive only)");
  Check(RkgDispCalcDpIfPol(0x10000000u, 0u, 1u) == 0x10000200u, "-/+ -> 0x10000200 (vsync positive only)");
  Check(RkgDispCalcDpIfPol(0xA0000000u, 1u, 1u) == 0xA0000300u,
        "bits outside bit10:8 (cfg_done_imd bit28 and bit31) are kept");

  // ---- VP0 时序：两档逐笔对偏移与写入值 ---------------------------------------------------------------------
  BgOvlDly = RkgDispCalcBgOvlDly(0u, RKG_DISP_VOP2_NR_MIXERS);
  Check(BgOvlDly == 14u && RKG_DISP_VP0_PRE_SCAN_MAX_DLY == 54u,
        "vp0 port mux 0: bg_ovl_dly 14, pre_scan_max_dly 54");
  for (I = 0u; I < 2u; I++) {
    memset(&M, 0, sizeof(M));
    M.ClockKhz = Modes[I].ClockKhz;
    M.HDisplay = (uint16_t)Modes[I].Hd;
    M.HSyncStart = (uint16_t)Modes[I].Hss;
    M.HSyncEnd = (uint16_t)Modes[I].Hse;
    M.HTotal = (uint16_t)Modes[I].Ht;
    M.VDisplay = (uint16_t)Modes[I].Vd;
    M.VSyncStart = (uint16_t)Modes[I].Vss;
    M.VSyncEnd = (uint16_t)Modes[I].Vse;
    M.VTotal = (uint16_t)Modes[I].Vt;
    M.HSyncPositive = 1u;
    M.VSyncPositive = 1u;
    memset(W, 0xEE, sizeof(W));
    BgDly = 0u;
    Pol = 0u;
    Check(RkgDispCalcDpVpTiming(&M, BgOvlDly, W, RKG_DISP_VP_WRITE_COUNT, &BgDly, &Pol) == RKG_DISP_VP_WRITE_COUNT,
          "%u khz: 5 writes (4 timing + pre_scan) on vp0", Modes[I].ClockKhz);
    Check(BgDly == Modes[I].BgDly && Pol == Modes[I].Pol,
          "%u khz: bg_dly %u, polarity 0x%03x (positive hsync and vsync)", Modes[I].ClockKhz, Modes[I].BgDly,
          Modes[I].Pol);
    for (J = 0u; J < RKG_DISP_VP_WRITE_COUNT; J++) {
      Check(W[J].Off == Off[J] && W[J].Val == Modes[I].W[J], "%u khz step %u: vp0 +0x%03x = 0x%08x",
            Modes[I].ClockKhz, J + 1u, W[J].Off, W[J].Val);
    }
    // 后处理五笔：行场有效区与 HACT_ST_END/VACT_ST_END 同值，1:1 缩放因子、无缩放，bg_dly 在 BG_MIX_CTRL 的 [31:24]。
    memset(Post, 0xEE, sizeof(Post));
    Check(RkgDispCalcDpPostWrites(&M, Modes[I].BgDly, Post, RKG_DISP_VP_POST_WRITES) == RKG_DISP_VP_POST_WRITES,
          "%u khz: 5 post writes on vp0", Modes[I].ClockKhz);
    for (J = 0u; J < RKG_DISP_VP_POST_WRITES; J++) {
      Want = (J == 0u) ? Modes[I].W[1] : (J == 1u) ? Modes[I].W[3] : (J == 2u) ? 0x10001000u
             : (J == 3u) ? 0u : ((Modes[I].BgDly & 0xFFu) << 24);
      Mask = (J == 4u) ? 0xFF000000u : RKG_DISP_LAYER_ANY;

      Check(Post[J].Off == PostOff[J] && Post[J].Mask == Mask && Post[J].Val == Want,
            "%u khz post step %u: +0x%03x = 0x%08x (mask 0x%08x)", Modes[I].ClockKhz, J + 1u, Post[J].Off, Post[J].Val,
            Post[J].Mask);
    }
  }

  // 极性单独核对：DP 的字段是"正"位（与两个 HDMI 口 VO1_GRF 的"负"位相反）。
  memset(&M, 0, sizeof(M));
  M.ClockKhz = 148500u;
  M.HDisplay = 1920u;
  M.HSyncStart = 2008u;
  M.HSyncEnd = 2052u;
  M.HTotal = 2200u;
  M.VDisplay = 1080u;
  M.VSyncStart = 1084u;
  M.VSyncEnd = 1089u;
  M.VTotal = 1125u;
  Check(RkgDispCalcDpVpTiming(&M, BgOvlDly, NULL, 0u, NULL, &Pol) == RKG_DISP_VP_WRITE_COUNT && Pol == 0u,
        "-/- on dp: polarity 0 (both positive bits clear)");
  M.HSyncPositive = 1u;
  Check(RkgDispCalcDpVpTiming(&M, BgOvlDly, NULL, 0u, NULL, &Pol) == RKG_DISP_VP_WRITE_COUNT && Pol == 0x1u,
        "+/- on dp: polarity 0x1 (hsync positive)");
  M.VSyncPositive = 1u;
  Check(RkgDispCalcDpVpTiming(&M, BgOvlDly, NULL, 0u, NULL, &Pol) == RKG_DISP_VP_WRITE_COUNT && Pol == 0x3u,
        "+/+ on dp: polarity 0x3");

  // ---- 拒绝：空模式、缓冲不够、时序矛盾，一笔都不写 ---------------------------------------------------------
  memset(W, 0xEE, sizeof(W));
  Check(RkgDispCalcDpVpTiming(NULL, BgOvlDly, W, RKG_DISP_VP_WRITE_COUNT, NULL, NULL) == 0u &&
            RkgDispCalcDpVpTiming(&M, BgOvlDly, W, RKG_DISP_VP_WRITE_COUNT - 1u, NULL, NULL) == 0u,
        "a null mode or a short buffer gives no write");
  M.HDisplay = 0u;
  Check(RkgDispCalcDpVpTiming(&M, BgOvlDly, NULL, 0u, NULL, NULL) == 0u, "hdisplay 0: 0");
  memset(Post, 0xEE, sizeof(Post));
  Check(RkgDispCalcDpPostWrites(NULL, 40u, Post, RKG_DISP_VP_POST_WRITES) == 0u &&
            RkgDispCalcDpPostWrites(&M, 40u, Post, RKG_DISP_VP_POST_WRITES) == 0u &&
            RkgDispCalcDpPostWrites(&M, 40u, Post, RKG_DISP_VP_POST_WRITES - 1u) == 0u,
        "post writes: a null mode, an unusable mode or a short buffer gives no write");

  // ---- 失败收尾：步号原样带回、连接态清 0；DP0 的使能位由调用方按掩码清 ------------------------------------
  Check(RKG_DISP_CFG_DONE_VP0 == 0x00018001u && RKG_DISP_VOP2_CFG_DONE_VP0_BIT == 0x00000001u,
        "the vp0 commit value is 0x00018001 and its self-clearing bit is bit0");
  Check(RKG_DISP_VOP2_VP_CLK_CTRL_DP == 0x0000000Au && RKG_DISP_VOP2_VP_CLK_CTRL_OUT_MASK == 0x0000000Cu,
        "dsp_clk_ctrl for dp: core div 4 and out div 4 (log2 = 2 each), 0xa");
  for (I = RKG_DISP_DPSET_STEP_CLOCK; I <= RKG_DISP_DPSET_STEP_TRAIN; I++) {
    memset(&F, 0xAA, sizeof(F));
    RkgDispCalcDpSetFailure(I, &F);
    Check(F.Step == I && F.Connected == 0u, "step %u failure: step kept, connected 0", I);
  }
  RkgDispCalcDpSetFailure(RKG_DISP_DPSET_STEP_WINDOW, NULL);
  Check(1, "a null output is accepted");
}

// =====================================================================================================================
// DPA-OUT-TGT dp afbc：目标 2 的桌面窗口按 AFBC 扫（Cluster 窗口集与翻页核对）
// =====================================================================================================================
// 源 2 的翻页把主表面写进 CLUSTER0，桌面窗口与两个 HDMI 口共用 dispout_mpo_calc.c 的两张表。翻页核对
// （RkgDispCalcDirectFlipAlloc）按"这块缓冲由哪个窗口扫"判 10 位 AFBC：CLUSTER0 也是 Cluster 窗口（4 个 Cluster
// 都能解 AFBC），但两个口桌面/叠加窗口的记录（DeskWin、池）里没有它，RkgDispCalcAfbcScanout 的集合仍是 CLUSTER1～3。
// 真实输入：分配 1920×1080、行距 7680（AFBC 的 Wb × 64 = 120 × 64，与分配核对同一个式子）、格式 21（8 位）与
// 31（10 位 AFBC）；SYS_STATUS0 = 0x00001002（板上读数）。
// 第三个参数是分类（0 = 主表面），第四个是扫描窗口；原因码 0、7、8 是 dispout_state.h 的 RKG_DISP_DFLIP_R_OK、
// _10BIT_LINEAR、_10BIT_WINDOW（这一支只包含纯函数头，那几组常量在只由 dispout.h 包含的 dispout_state.h）。
void
TestDpAfbc (void)
{
  RKG_DISP_DFLIP_MODE Df;
  RKG_DISP_FLIP_ALLOC A;

  Section("DPA-OUT-TGT dp afbc");

  Check(RkgDispCalcWinHasAfbc(RKG_DISP_WIN_CLUSTER0) == 1u && RkgDispCalcWinHasAfbc(RKG_DISP_WIN_CLUSTER1) == 1u &&
            RkgDispCalcWinHasAfbc(RKG_DISP_WIN_CLUSTER2) == 1u && RkgDispCalcWinHasAfbc(RKG_DISP_WIN_CLUSTER3) == 1u &&
            RkgDispCalcWinHasAfbc(RKG_DISP_WIN_ESMART0) == 0u && RkgDispCalcWinHasAfbc(0xFFFFFFFFu) == 0u,
        "all four cluster windows decode afbc (cluster0 belongs to vp0); esmart windows and unknown numbers do not");

  memset(&Df, 0, sizeof(Df));
  Df.Width = 1920u;
  Df.Height = 1080u;
  Df.Pitch = 7680u;
  Df.Format = RKG_DISP_FMT_X8R8G8B8;
  Df.Rotation = 1u;                                // D3DDDI_ROTATION_IDENTITY
  memset(&A, 0, sizeof(A));
  A.Width = 1920u;
  A.Height = 1080u;
  A.Pitch = 7680u;
  A.Format = RKG_DISP_FMT_X8R8G8B8;
  A.Layout = RKG_DISP_LAYOUT_AFBC;
  Check(RkgDispCalcDirectFlipAlloc(&Df, &A, 0u, RKG_DISP_WIN_CLUSTER0) == 0u,
        "8-bit afbc primary on cluster0 (target 2): accepted, the flip does not refuse it");

  Df.Format = RKG_DISP_MPO_FMT_A2B10G10R10;        // 提交模式 31
  A.Format = RKG_DISP_MPO_FMT_A2B10G10R10;
  Check(RkgDispCalcDirectFlipAlloc(&Df, &A, 0u, RKG_DISP_WIN_CLUSTER0) == 0u,
        "10-bit afbc primary on cluster0: accepted too (10-bit rgb only scans as afbc on a cluster window)");
  Check(RkgDispCalcDirectFlipAlloc(&Df, &A, 0u, RKG_DISP_WIN_ESMART0) == 8u,
        "10-bit afbc on esmart0: still 10bit_window (no afbc decoder there)");
  A.Layout = RKG_DISP_LAYOUT_LINEAR;
  Check(RkgDispCalcDirectFlipAlloc(&Df, &A, 0u, RKG_DISP_WIN_CLUSTER0) == 7u,
        "10-bit linear on cluster0: still 10bit_linear");

  A.Format = RKG_DISP_FMT_X8R8G8B8;
  Df.Format = RKG_DISP_FMT_X8R8G8B8;
  A.Layout = RKG_DISP_LAYOUT_LINEAR;
  A.Pitch = 7680u;
  Check(RkgDispCalcDirectFlipAlloc(&Df, &A, 0u, RKG_DISP_WIN_CLUSTER0) == 0u,
        "8-bit linear primary on cluster0: accepted (the linear table opens the same window)");

  // 复制到目标 2：CLUSTER0 只按 1:1 写，翻页（dispout_flip.c 的 RkgDispFlipDpCopy）按目标 2 路径的缩放核对判
  // 源尺寸与目标 2 的模式（不经缩放器、只接受同尺寸的 Identity）。源 1920×1080 经缩放送到目标 0 的 3840×2160
  // 时，目标 2 的模式必须与目标 0 相同（复制含目标 2 时两条目标模式相同），即 3840×2160：源尺寸与它不同，
  // 判不兼容，原因名写明尺寸不同；同尺寸时可行。
  {
    RKG_DISP_SCALE_PLAN Plan;
    uint32_t            R;

    R = RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_NONE, 1920u, 1080u, 3840u, 2160u, &Plan,
                             NULL);
    Check(R == RKG_DISP_PATH_SCALE_PLAN && Plan.Result == RKG_DISP_SCALE_REJ_MISMATCH &&
              strstr(RkgDispCalcScaleName(Plan.Result), "different sizes") != NULL,
          "copy to target 2: source 1920x1080 on a 3840x2160 target 2 mode -> cluster0 not written (identity with "
          "different sizes)");
    R = RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_NONE, 1920u, 1080u, 1920u, 1080u, &Plan,
                             NULL);
    Check(R == RKG_DISP_PATH_SCALE_OK, "copy to target 2: source 1920x1080 on a 1920x1080 target 2 mode -> 1:1 ok");
  }
}

// =====================================================================================================================
// DPA-OUT-TGT dp0 source and target range：DpPort = 0 时仅处理已报告的源与目标，不吞掉 0xC01E0304
// =====================================================================================================================
// 开发板实测：两个 HDMI 口接显示器为复制模式，开关 DpPort 写 0（PortMask = 0x3，报告 2 个源、2 个子设备）后重启 GPU 设备，
// 系统提交时传入 AffectedVidPnSourceId = 4294967293（0xFFFFFFFD，WDK 的 D3DDDI_ID_ALL），向 dxgkrnl 查询未报告的源 2
// 返回 0xC01E0304（STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE）；DpPort = 1（PortMask = 0x7，报告 3 个源）时源 2 不在
// 拓扑返回 0xC01E0339（STATUS_GRAPHICS_SOURCE_NOT_IN_TOPOLOGY）。纯函数 RkgDispCalcSourceRange 按已报告源数界定区间，
// RkgDispCalcCommitSource 保持把 0xC01E0304 判为失败、0xC01E0339 判为关源；复制枚举的目标表按 RkgDispCalcChildUidValid 过滤。
void
TestDpPortZeroRange (void)
{
  uint32_t            First = 99u;
  uint32_t            Count = 99u;
  RKG_DISP_CHILD_DESC Children[RKG_DISP_TGT_COUNT];
  uint32_t            Masks[RKG_DISP_SRC_COUNT];
  uint32_t            Feeds[RKG_DISP_TGT_COUNT];
  uint32_t            CloneTgts = 0u;
  uint32_t            t;

  Section("DPA-OUT-TGT dp0 source and target range");

  // 真实输入（开发板实测）：AffectedVidPnSourceId = 4294967293（0xFFFFFFFD = D3DDDI_ID_ALL）
  Check(RKG_DISP_ID_ALL == 4294967293u && RKG_DISP_ID_ALL == 0xFFFFFFFDu,
        "RKG_DISP_ID_ALL matches the board value 4294967293 (0xFFFFFFFD, D3DDDI_ID_ALL)");

  // DpPort = 0、Hdmi1Port = 1（PortMask = 0x3，接管成功）：ID_ALL 的区间是 [0, 2)，不含源 2
  Check(RkgDispCalcSourceRange(0x3u, 1u, 4294967293u, &First, &Count) == 1u && First == 0u && Count == 2u,
        "DpPort 0 (PortMask 0x3) with board ID_ALL (4294967293): range [0, 2), source 2 excluded");
  Check(RkgDispCalcSourceRange(0x3u, 1u, 0u, &First, &Count) == 1u && First == 0u && Count == 1u &&
            RkgDispCalcSourceRange(0x3u, 1u, 1u, &First, &Count) == 1u && First == 1u && Count == 1u,
        "DpPort 0 (PortMask 0x3): single sources 0 and 1 accepted");
  Check(RkgDispCalcSourceRange(0x3u, 1u, 2u, &First, &Count) == 0u && First == 0u && Count == 0u,
        "DpPort 0 (PortMask 0x3): unreported source 2 rejected before querying dxgkrnl");
  // SDK 头文件的特殊标识值：D3DDDI_ID_UNINITIALIZED (0xFFFFFFFF)、D3DDDI_ID_ANY (0xFFFFFFFE) 与越界源号 3
  Check(RkgDispCalcSourceRange(0x3u, 1u, 3u, &First, &Count) == 0u &&
            RkgDispCalcSourceRange(0x3u, 1u, 0xFFFFFFFEu, &First, &Count) == 0u &&
            RkgDispCalcSourceRange(0x3u, 1u, 0xFFFFFFFFu, &First, &Count) == 0u,
        "DpPort 0: source 3, 0xFFFFFFFE and D3DDDI_ID_UNINITIALIZED (0xFFFFFFFF) rejected");

  // DpPort = 1、Hdmi1Port = 1（缺省，PortMask = 0x7）：ID_ALL 的区间是 [0, 3)，单源 2 照常接受
  Check(RkgDispCalcSourceRange(0x7u, 1u, 4294967293u, &First, &Count) == 1u && First == 0u && Count == 3u,
        "DpPort 1 (PortMask 0x7) with board ID_ALL: range [0, 3), source 2 included");
  Check(RkgDispCalcSourceRange(0x7u, 1u, 2u, &First, &Count) == 1u && First == 2u && Count == 1u,
        "DpPort 1 (PortMask 0x7): single source 2 accepted");
  Check(RkgDispCalcSourceRange(0x7u, 1u, 3u, &First, &Count) == 0u &&
            RkgDispCalcSourceRange(0x7u, 1u, 0xFFFFFFFEu, &First, &Count) == 0u &&
            RkgDispCalcSourceRange(0x7u, 1u, 0xFFFFFFFFu, &First, &Count) == 0u,
        "DpPort 1: source 3, 0xFFFFFFFE and 0xFFFFFFFF still rejected");

  // Hdmi1Port = 0、DpPort = 0（PortMask = 0x1）：接管成功报 1 个源，接管失败报 0 个源
  Check(RkgDispCalcSourceRange(0x1u, 1u, RKG_DISP_ID_ALL, &First, &Count) == 1u && First == 0u && Count == 1u &&
            RkgDispCalcSourceRange(0x1u, 1u, 0u, &First, &Count) == 1u && First == 0u && Count == 1u &&
            RkgDispCalcSourceRange(0x1u, 1u, 1u, &First, &Count) == 0u,
        "PortMask 0x1 usable takeover: range [0, 1), source 1 rejected");
  Check(RkgDispCalcSourceRange(0x1u, 0u, RKG_DISP_ID_ALL, &First, &Count) == 1u && First == 0u && Count == 0u &&
            RkgDispCalcSourceRange(0x1u, 0u, 0u, &First, &Count) == 0u,
        "PortMask 0x1 unusable takeover (0 sources): ID_ALL gives empty range [0, 0), source 0 rejected");
  Check(RkgDispCalcSourceRange(0x7u, 1u, 0u, NULL, &Count) == 0u &&
            RkgDispCalcSourceRange(0x7u, 1u, 0u, &First, NULL) == 0u,
        "null output pointers rejected");

  // 两个状态码严格区分：0xC01E0304（INVALID_VIDEO_PRESENT_SOURCE）判失败，绝不当作不在拓扑放行；
  // 0xC01E0339（SOURCE_NOT_IN_TOPOLOGY）判关源（DpPort = 1 时源 2 不在拓扑的开发板实测值）
  Check(RkgDispCalcCommitSource(0xC01E0304u, 0u) == RKG_DISP_COMMIT_SRC_FAIL &&
            RkgDispCalcCommitSource(0xC01E0304u, 2u) == RKG_DISP_COMMIT_SRC_FAIL,
        "board status 0xC01E0304 (INVALID_VIDEO_PRESENT_SOURCE): always FAIL, never treated as source off");
  Check(RkgDispCalcCommitSource(0xC01E0339u, 0u) == RKG_DISP_COMMIT_SRC_OFF,
        "board status 0xC01E0339 (SOURCE_NOT_IN_TOPOLOGY on DpPort 1 source 2): handled as source off");

  // 模拟开发板复制提交（源 0 接目标 0、1，target mask 0x3；源 1 不在拓扑）：
  // DpPort = 0 时按 [0, 2) 遍历并重建输入源，不触碰源 2，目标 0、1 均由源 0 供像素，目标 2 保持 FEED_NONE
  memset(Masks, 0, sizeof(Masks));
  Masks[0] = 0x3u;
  Masks[1] = 0x0u;
  Masks[2] = 0x4u;   // 若误把未报告的源 2 算入，目标 2 会被填成源 2
  Check(RkgDispCalcMaskFeeds(Masks, RkgDispCalcSourceCount(0x3u, 1u), Feeds, RKG_DISP_TGT_COUNT) == 1u &&
            Feeds[0] == 0u && Feeds[1] == 0u && Feeds[2] == RKG_DISP_FEED_NONE,
        "DpPort 0 clone commit: only the 2 reported sources feed targets 0 and 1, target 2 stays FEED_NONE");

  // 复制枚举与日志的目标范围：DpPort = 0（PortMask = 0x3）仅含目标 0、1，不访问也不写出 target 2；
  // DpPort = 1（PortMask = 0x7）含目标 0、1、2，保持不变
  CloneTgts = 0u;
  for (t = 0u; t < RKG_DISP_TGT_COUNT; t++) {
    if (RkgDispCalcChildUidValid(0x3u, t) != 0u) {
      CloneTgts |= (1u << t);
    }
  }
  memset(Children, 0, sizeof(Children));
  Check(CloneTgts == 0x3u && RkgDispCalcChildTable(0x3u, Children, RKG_DISP_TGT_COUNT) == 2u &&
            Children[0].Uid == 0u && Children[1].Uid == 1u,
        "DpPort 0 (PortMask 0x3): clone target table and max path count cover only targets 0 and 1 (mask 0x3)");
  CloneTgts = 0u;
  for (t = 0u; t < RKG_DISP_TGT_COUNT; t++) {
    if (RkgDispCalcChildUidValid(0x7u, t) != 0u) {
      CloneTgts |= (1u << t);
    }
  }
  Check(CloneTgts == 0x7u && RkgDispCalcChildTable(0x7u, Children, RKG_DISP_TGT_COUNT) == 3u &&
            Children[2].Uid == 2u,
        "DpPort 1 (PortMask 0x7): clone target table and max path count cover targets 0, 1 and 2 (mask 0x7)");
}

// DPA-OUT-TGT port 1 check：第二个口的关键状态快照（RKG_DISP_P1_CHECK）的比较与一行正文。DP 换模式、关输出与控制器上下电
// 会写 VOP2 的共享寄存器与 CRU：这个用例钉住"只比属于第二个口的字段"——DP0 自己的字段变了不算，槽位与时钟变了要报。
// 输入按开发板实测取（取自内核日志的 already set 那一行）：
//   clksel_con111 0x00000303、clksel_con112 0x00001401、cmu_status 0x00000255、dsp_if_en 0x00040021、
//   dsp_if_ctrl 0x00600000、vp1 dsp_ctrl 0x0001000f、vp1 bg_mix_ctrl 0x2e000000、
//   pre_scan_htiming 0x03ed002c、ovl_port_sel 0xa5a47730、ovl_layer_sel 0x74563120、phy1_grf 0x0000000e
//   （phy_rdy 与 pll_lock_done 置位）。
// 没有读数的几项按设想值：gate_con52、gate_con53 为 0（门都开，开发板上这时第二个口在出帧），三个复位位为 0（已释放），
// ovl_ctrl 为 0（RGB 输出、选择位 0）。第二个口的桌面窗口（ESMART0）这一次证据里没有读数，两份快照都留成"没读到"。
static void
P1CheckBoard (RKG_DISP_P1_CHECK *S)
{
  memset(S, 0, sizeof(*S));
  S->V[RKG_DISP_P1CHK_SEL111] = 0x00000303u;
  S->V[RKG_DISP_P1CHK_SEL112] = 0x00001401u;
  S->V[RKG_DISP_P1CHK_GATE52] = 0x00000000u;
  S->V[RKG_DISP_P1CHK_GATE53] = 0x00000000u;
  S->V[RKG_DISP_P1CHK_SOFTRST61] = 0x00000000u;
  S->V[RKG_DISP_P1CHK_SOFTRST72] = 0x00000000u;
  S->V[RKG_DISP_P1CHK_PMU_SOFTRST03] = 0x00000000u;
  S->V[RKG_DISP_P1CHK_PMU_SOFTRST04] = 0x00000000u;
  S->V[RKG_DISP_P1CHK_PHY_GRF] = 0x0000000Eu;
  S->V[RKG_DISP_P1CHK_CMU_STATUS] = 0x00000255u;
  S->V[RKG_DISP_P1CHK_VP_DSP_CTRL] = 0x0001000Fu;
  S->V[RKG_DISP_P1CHK_VP_BG_MIX] = 0x2E000000u;
  S->V[RKG_DISP_P1CHK_VP_PRE_SCAN] = 0x03ED002Cu;
  S->V[RKG_DISP_P1CHK_DSP_IF_EN] = 0x00040021u;
  S->V[RKG_DISP_P1CHK_DSP_IF_CTRL] = 0x00600000u;
  S->V[RKG_DISP_P1CHK_OVL_CTRL] = 0x00000000u;
  S->V[RKG_DISP_P1CHK_OVL_PORT_SEL] = 0xA5A47730u;
  S->V[RKG_DISP_P1CHK_OVL_LAYER_SEL] = 0x74563120u;
  // ESMART0 的两项（使能与扫描地址）这次没有读数：Valid 里不置它们的位。
  S->Valid = 0x0003FFFFu;
}

void
TestDpPort1Check (void)
{
  RKG_DISP_P1_CHECK A;
  RKG_DISP_P1_CHECK B;
  uint32_t          Idx[RKG_DISP_P1_CHECK_FIELDS];
  char              Text[400];
  uint32_t          N;

  Section("DPA-OUT-TGT port 1 check");

  // 1. 两份相同的快照：一项都不变。正文写比过的项数与"没读到"的项数（ESMART0 的两项）。
  P1CheckBoard(&A);
  P1CheckBoard(&B);
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 0u, "identical snapshots: %u change(s), want 0", N);
  (VOID)RkgDispCalcP1CheckText(&A, &B, Text, sizeof(Text));
  Check(strcmp(Text, "18 field(s) unchanged (2 not readable)") == 0, "identical: text %s", Text);

  // 2. 只改 clksel_con112 的 bit10:9（2 = HDMI PHY1 的像素时钟 -> 0）：只有这一项算变化，名字与前后值都要对。
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_SEL112] = 0x00001001u;
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 1u && Idx[0] == RKG_DISP_P1CHK_SEL112,
        "clksel_con112 bit10:9 2 -> 0: %u change(s), first index %u (want 1, %u)", N, (N != 0u) ? Idx[0] : 99u,
        (uint32_t)RKG_DISP_P1CHK_SEL112);
  (VOID)RkgDispCalcP1CheckText(&A, &B, Text, sizeof(Text));
  Check(strcmp(Text, "clksel_con112 0x00001401 -> 0x00001001 changed (2 not readable)") == 0,
        "clksel_con112 changed: text %s", Text);

  // 3. 只改 DP0 自己的字段（dsp_if_en 的 bit0 使能与 bit13:12 的视频端口）：不算第二个口的变化。
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_DSP_IF_EN] = 0x00040020u;      // dp0 使能清掉、端口字段回 0
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 0u, "dsp_if_en dp0 fields only: %u change(s), want 0", N);

  // 4. 第二个口的接口位变了（HDMI1 使能清掉）：报 dsp_if_en。
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_DSP_IF_EN] = 0x00040021u & ~0x00000020u;
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 1u && Idx[0] == RKG_DISP_P1CHK_DSP_IF_EN, "dsp_if_en hdmi1 enable cleared: %u change(s)", N);

  // 5. OVL_LAYER_SEL：第二个口的槽是 0 到它在 ovl_port_sel 里的 mux（板上 mux = 3，所以是槽 0～3）。
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_OVL_LAYER_SEL] = 0x74563320u;  // 槽 2 的层号 1 -> 3
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 1u && Idx[0] == RKG_DISP_P1CHK_OVL_LAYER_SEL, "ovl_layer_sel slot 2: %u change(s), want 1", N);
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_OVL_LAYER_SEL] = 0x74463120u;  // 槽 5 的层号 5 -> 4（第一个口的槽）
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 0u, "ovl_layer_sel slot 5 (port 0): %u change(s), want 0", N);

  // 6. 第二个口的 port mux 与两个复位位、PHY 状态：各报一项，名字与顺序按项的次序。VP1 的 mux 3 -> 2 时 VP1 少了
  //    槽 3（ESMART1），按各自的 port mux 求出的层序也变了，所以 ovl_port_sel 与 ovl_layer_sel 各报一项。
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_OVL_PORT_SEL] = 0xA5A47720u;   // VP1 的 mux 3 -> 2
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 2u && Idx[0] == RKG_DISP_P1CHK_OVL_PORT_SEL && Idx[1] == RKG_DISP_P1CHK_OVL_LAYER_SEL,
        "ovl_port_sel vp1 mux 3 -> 2: %u change(s), want port_sel then layer_sel", N);
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_SOFTRST72] = RKG_DISP_PORT1_RST_APB;
  B.V[RKG_DISP_P1CHK_SOFTRST61] = RKG_DISP_PORT1_RST_TX;
  B.V[RKG_DISP_P1CHK_PHY_GRF] = 0x00000008u;        // pll_lock_done 掉了
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 3u && Idx[0] == RKG_DISP_P1CHK_SOFTRST61 && Idx[1] == RKG_DISP_P1CHK_SOFTRST72 &&
          Idx[2] == RKG_DISP_P1CHK_PHY_GRF,
        "two resets plus the phy status: %u change(s) in the field order", N);
  (VOID)RkgDispCalcP1CheckText(&A, &B, Text, sizeof(Text));
  Check(strstr(Text, "softrst_con61 0x00000000 -> 0x00000004, softrst_con72 0x00000000 -> 0x00000040, "
                     "phy1_grf 0x0000000e -> 0x00000008 changed") != NULL, "three changes: text %s", Text);

  // 7. 有一侧没读到的项不比较：把 clksel_con112 从 B 的 Valid 里去掉，改了也不报。
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_SEL112] = 0x00001001u;
  B.Valid &= ~(1u << RKG_DISP_P1CHK_SEL112);
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 0u, "an unreadable field is not compared: %u change(s), want 0", N);
  (VOID)RkgDispCalcP1CheckText(&A, &B, Text, sizeof(Text));
  Check(strcmp(Text, "17 field(s) unchanged (3 not readable)") == 0, "unreadable: text %s", Text);

  // 8. CLUSTER0 被 DP 借走：开发板实测；之前
  //    ovl_port_sel 0xa5a57738（VP0 没有层、VP1 到槽 3）、ovl_layer_sel 0x74563102，VP1 的层是 ESMART0、CLUSTER0、
  //    CLUSTER1、ESMART1；之后 0xa5a47730 与 0x74563120，VP0 占槽 0 放 CLUSTER0，VP1 是 ESMART0、CLUSTER1、ESMART1。
  //    第二个口的层序（去掉 CLUSTER0）相同：不算变化，原值写进括号。修改前这一对报 `ovl_layer_sel … changed`。
  P1CheckBoard(&A);
  A.V[RKG_DISP_P1CHK_OVL_PORT_SEL] = 0xA5A57738u;
  A.V[RKG_DISP_P1CHK_OVL_LAYER_SEL] = 0x74563102u;
  P1CheckBoard(&B);
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 0u, "cluster0 moved to vp0 (board readings): %u change(s), want 0", N);
  (VOID)RkgDispCalcP1CheckText(&A, &B, Text, sizeof(Text));
  Check(strcmp(Text, "18 field(s) unchanged (ovl_layer_sel 0x74563102 -> 0x74563120, ovl_port_sel 0xa5a57738 -> "
                     "0xa5a47730: cluster0 moved, the second port keeps its layer order) (2 not readable)") == 0,
        "cluster0 moved: text %s", Text);
  // 反方向（DP 离开，CLUSTER0 还回第二个口，同一组读数，板上 dp-flip-klog.txt 的 target 2 left the topology）。
  N = RkgDispCalcP1CheckDiff(&B, &A, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 0u, "cluster0 returned to the second port: %u change(s), want 0", N);

  // 9. 借走 CLUSTER0 的同时第二个口自己的层换了次序（ESMART0 与 CLUSTER1 对调）：要报。
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_OVL_LAYER_SEL] = 0x74563210u;  // 槽 1 = CLUSTER1、槽 2 = ESMART0
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 1u && Idx[0] == RKG_DISP_P1CHK_OVL_LAYER_SEL, "cluster0 moved plus a second port reorder: %u change(s)",
        N);

  // 10. 视图求不出（VP0 的 mux 5 在 VP1 的 mux 2 之后，编码不合格）：退回按 Before 的掩码比槽 0～2。
  P1CheckBoard(&A);
  A.V[RKG_DISP_P1CHK_OVL_PORT_SEL] = 0xA5A47725u;
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_OVL_PORT_SEL] = 0xA5A47725u;
  B.V[RKG_DISP_P1CHK_OVL_LAYER_SEL] = 0x74563121u;  // 槽 0 的层号 0 -> 1
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 1u && Idx[0] == RKG_DISP_P1CHK_OVL_LAYER_SEL, "malformed port mux falls back to the mask: %u change(s)",
        N);

  // 11. 层序视图本身：板上两组读数；VP1 没有层（mux 8）时视图为空、回 1。
  {
    uint32_t View = 0xFFFFFFFFu;
    uint32_t Count = 99u;

    Check(RkgDispCalcP1LayerView(0x74563102u, 0xA5A57738u, &View, &Count) == 1u && View == 0x312u && Count == 3u,
          "layer view before the move: 0x%x, %u layer(s) (want 0x312, 3)", View, Count);
    Check(RkgDispCalcP1LayerView(0x74563120u, 0xA5A47730u, &View, &Count) == 1u && View == 0x312u && Count == 3u,
          "layer view after the move: 0x%x, %u layer(s) (want 0x312, 3)", View, Count);
    Check(RkgDispCalcP1LayerView(0x74563120u, 0xA5A47788u, &View, &Count) == 1u && View == 0u && Count == 0u,
          "vp1 without layers: 0x%x, %u layer(s) (want 0, 0)", View, Count);
    Check(RkgDispCalcP1LayerView(0x74563120u, 0xA5A47725u, &View, &Count) == 0u,
          "vp1 mux below its start slot: rejected");
  }

  // 12. CLUSTER0 搬家时 ovl_ctrl 的 [31:30] 跟着变：开发板实测，ovl_ctrl 0x80000000 -> 0x40000000，层序读数同第 8 条。不算变化，三组原值都写进括号。
  P1CheckBoard(&A);
  A.V[RKG_DISP_P1CHK_OVL_PORT_SEL] = 0xA5A57738u;
  A.V[RKG_DISP_P1CHK_OVL_LAYER_SEL] = 0x74563102u;
  A.V[RKG_DISP_P1CHK_OVL_CTRL] = 0x80000000u;
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_OVL_CTRL] = 0x40000000u;
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 0u, "cluster0 moved with the ovl_ctrl latch select (board readings): %u change(s), want 0", N);
  (VOID)RkgDispCalcP1CheckText(&A, &B, Text, sizeof(Text));
  Check(strcmp(Text, "18 field(s) unchanged (ovl_layer_sel 0x74563102 -> 0x74563120, ovl_port_sel 0xa5a57738 -> "
                     "0xa5a47730, ovl_ctrl 0x80000000 -> 0x40000000: cluster0 moved, the second port keeps its "
                     "layer order) (2 not readable)") == 0,
        "cluster0 moved with ovl_ctrl: text %s", Text);
  N = RkgDispCalcP1CheckDiff(&B, &A, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 0u, "cluster0 returned with the ovl_ctrl latch select: %u change(s), want 0", N);

  // 13. 同一次搬家里第二个口的 YUV 合成位（bit1）也变了：要报 ovl_ctrl。
  B.V[RKG_DISP_P1CHK_OVL_CTRL] = 0x40000002u;
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 1u && Idx[0] == RKG_DISP_P1CHK_OVL_CTRL, "cluster0 moved plus the vp1 yuv bit: %u change(s), want 1", N);

  // 14. 层序没动、只有 [31:30] 变了：不是搬家，照旧报 ovl_ctrl。
  P1CheckBoard(&A);
  A.V[RKG_DISP_P1CHK_OVL_CTRL] = 0x80000000u;
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_OVL_CTRL] = 0x40000000u;
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 1u && Idx[0] == RKG_DISP_P1CHK_OVL_CTRL, "ovl_ctrl latch select alone: %u change(s), want 1", N);

  // 15. 层序整字变了、第二个口的层序也变了：ovl_ctrl 与 ovl_layer_sel 都报。
  P1CheckBoard(&A);
  A.V[RKG_DISP_P1CHK_OVL_CTRL] = 0x80000000u;
  P1CheckBoard(&B);
  B.V[RKG_DISP_P1CHK_OVL_CTRL] = 0x40000000u;
  B.V[RKG_DISP_P1CHK_OVL_LAYER_SEL] = 0x74563210u;
  N = RkgDispCalcP1CheckDiff(&A, &B, Idx, RKG_DISP_P1_CHECK_FIELDS);
  Check(N == 2u && Idx[0] == RKG_DISP_P1CHK_OVL_CTRL && Idx[1] == RKG_DISP_P1CHK_OVL_LAYER_SEL,
        "ovl_ctrl plus a second port reorder: %u change(s), want ovl_ctrl then ovl_layer_sel", N);
}
