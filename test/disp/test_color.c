// test_color.c：hosttest_disp 的用例之一，覆盖色彩——深色、YUV 与 4:2:0 输出、线格式、伽马表与读回、伽马时序与斜坡、
//   色彩变换、目标伽马、量化范围、内容类型、HDR10 与 DRM 信息帧、HDR 能力与元数据、色域覆盖、HDR 源模式。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// 点亮序列内读 EDID 的判定与读失败的原因名（定义在 driver/dispout_edid.c；点亮序列在
// dispout_mode.c 的 RkgDispModeProgram：先按 8 位配锁相环，VP1 出时序之后读一次再按策略定一次）
uint32_t RkgDispEdidLightPending(uint32_t Port, uint32_t DeepColor, uint32_t EdidValid, uint32_t EdidLen);
extern const char RkgDispDeepEdidFailName[];

// CTEST-4K 输入（2 块 256 字节）：与 edid_test.c 的 g_EdidCtest4k 同一份，用作没有 3D 字段的第四份
// 链路能力钉住输入。
static const uint8_t kEdidCtest4k[256] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x0D, 0xD4, 0x34, 0x12, 0x01, 0x00, 0x00, 0x00,
    0x05, 0x1E, 0x01, 0x03, 0x80, 0x3C, 0x23, 0x78, 0x0F, 0xEE, 0x95, 0xA3, 0x54, 0x4C, 0x9B, 0x26,
    0x10, 0x4C, 0x3F, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x04, 0x74, 0x00, 0x30, 0xF2, 0x70, 0x5A, 0x80, 0xB0, 0x58,
    0x8A, 0x00, 0x0F, 0x08, 0xAC, 0x00, 0x00, 0x1E, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40,
    0x58, 0x2C, 0x45, 0x00, 0x0F, 0x08, 0xAC, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0xFC, 0x00, 0x43,
    0x54, 0x45, 0x53, 0x54, 0x2D, 0x34, 0x4B, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFD,
    0x00, 0x18, 0x78, 0x1E, 0x8C, 0x3E, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0xBF,
    0x02, 0x03, 0x0E, 0x80, 0x44, 0x5F, 0x10, 0x04, 0x01, 0xE2, 0x0E, 0x60, 0x41, 0x61, 0x01, 0x1D,
    0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C, 0x4A, 0x00, 0x0F, 0x08, 0xAC, 0x00, 0x00, 0x9E,
    0x08, 0xE8, 0x00, 0x30, 0xF2, 0x70, 0x5A, 0x80, 0xB0, 0x58, 0x8A, 0x00, 0x0F, 0x08, 0xAC, 0x00,
    0x00, 0x1E, 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20, 0x6E, 0x28, 0x55, 0x00, 0x0F, 0x08,
    0xAC, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xDE,
};

// =====================================================================================================================
// DSP-CLR-DEEP deep color：输出位深的策略
// =====================================================================================================================
// 输入 = 开关 DeepColor、端口号、显示器的 EDID 能力、模式像素时钟（kHz），没有复制模式的输入；输出 = 位深、
// 码率（8 位 = 像素时钟 ×10、10 位 = ×12.5 的码率口径）与原因码。真实输入：Pixio 与 Linkr 两份开发板 EDID
// （kEdidPixio / kEdidLinkr）现场解析出能力；像素时钟取开发板快照的 148 500 kHz 与 Pixio 的 2560x1440@60（241 700）、
// 4K30（297 000）。上限按厂商驱动取 min(EDID 算出的链路上限 LinkMaxKhz, 源端 600 MHz)，10 位字符率 = 像素时钟 × 10 / 8
// （厂商驱动 dw_hdmi_qp-rockchip 的上限算法）。构造输入只补 EDID 覆盖不到的边界：
// 链路上限 165 MHz 与没有链路上限（按 340 MHz）、链路上限 600 MHz 而源端压线、端口号越界、能力结构为空，以及恰好压线与
// 压线之上各一条。另有接线用例：10 位码率查表与算式、
// 0x218 的 [7:1] 合并读改写按位深落值、GRF 位深字段的写入值。另有抖动判定用例：
// 线路位深 × 查找表开关四种组合（8 位 + 表开 = 预降位抖动，其余全 0）与两个非法位深。
void
TestDeepColor (void)
{
  RKG_DISP_EDID_INFO Pk;            // Pixio PX27U Wave（真实 EDID 现场解析）
  RKG_DISP_EDID_INFO Lk;             // 第一个口的 Linkr 采集端（真实 EDID 现场解析）
  RKG_DISP_EDID_INFO No;             // 构造：有 DC_30BIT，链路上限 165 MHz 或没有
  RKG_DISP_EDID_INFO Hi;             // 构造：DC_30BIT 且链路上限 600 MHz（与源端相同）
  uint32_t              N;
  uint32_t              Bits;
  uint32_t              Rate;
  uint32_t              Why;

  Section("DSP-CLR-DEEP deep color");

  // 两份真实 EDID 的能力先核对一遍（解析本身在 edid_test 覆盖，这里只取本函数要用的字段）
  memset(&Pk, 0, sizeof(Pk));
  memset(&Lk, 0, sizeof(Lk));
  Check(EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Pk, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Pk.VsdbDc30Bit == 1u && Pk.VsdbDcY444 == 1u && Pk.VsdbMaxTmdsMhz == 330u,
        "pixio real edid: parse ok, dc_30bit 1, dc_y444 1, vsdb max tmds 330 mhz (%u modes)", N);
  Check(EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Lk, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Lk.VsdbDc30Bit == 0u && Lk.VsdbMaxTmdsMhz == 0u,
        "linkr real edid: parse ok, no dc_30bit and no vsdb max tmds (%u modes)", N);

  // Pixio 1080p60、2560x1440@60 与 4K30 都走 10 位（论坛块声明 600 MHz，链路上限 600 000）；Linkr 不支持；开关 0
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Pk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_IS_10 && Bits == 10u && Rate == 1856250u,
        "pixio 1080p60 (148500 khz): 10 bit, rate 1856250 (why %s)", RkgDispCalcDeepColorWhyName(Why));
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Pk, 241700u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_IS_10 && Bits == 10u && Rate == 3021250u,
        "pixio 2560x1440@60 (241700 khz): 10 bit, rate 3021250 (the pll computes this step, the table has no such entry)");
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Pk, 297000u, &Bits, &Rate);
  Check(Pk.LinkMaxKhz == 600000u && Why == RKG_DISP_DEEP_IS_10 && Bits == 10u && Rate == 3712500u,
        "pixio 4k30 (297000 khz): 10 bit, char 371250 is within the link maximum %u (forum block 600 mhz; the hdmi 1.4 "
        "vsdb 330 mhz alone is not the sink limit)", Pk.LinkMaxKhz);
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Pk, 594000u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_OVER_SINK && Bits == 8u && Rate == 5940000u,
        "pixio 4k60 (594000 khz): 8 bit, the 10-bit char 742500 is above min(600000, 600000)");
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Lk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_NO_SINK && Bits == 8u && Rate == 1485000u,
        "linkr 1080p60: 8 bit, the monitor does not declare dc_30bit");
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(0u, RKG_DISP_PORT1, &Pk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_SWITCH_OFF && Bits == 8u && Rate == 1485000u,
        "switch 0 on pixio 1080p60: 8 bit with the switch reason, the rate stays the 8-bit x10");
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Pk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_IS_10 && Bits == 10u && Rate == 1856250u,
        "clone on pixio 1080p60: 10 bit, each port negotiates its own depth (no clone reason any more)");

  // 端口 0 与端口 1 的策略相同：第一个口动不动 PHY 由调用方的 FirstPortModeset 管，不归本函数
  Bits = 0u; Rate = 0u;
  Check(RkgDispCalcDeepColor(1u, RKG_DISP_PORT0, &Pk, 148500u, &Bits, &Rate) == RKG_DISP_DEEP_IS_10 &&
        Bits == 10u && Rate == 1856250u,
        "port 0 follows the same policy (the first-port gate is the caller's, not this function's)");

  // 边界：链路上限 165 MHz 时 10 位字符率恰好等于上限走 10 位，再高一条就超
  memset(&No, 0, sizeof(No));
  No.VsdbDc30Bit = 1u;
  No.LinkMaxKhz = 165000u;
  Bits = 0u; Rate = 0u;
  Check(RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &No, 132000u, &Bits, &Rate) == RKG_DISP_DEEP_IS_10 &&
        Bits == 10u && Rate == 1650000u,
        "link maximum 165000: 132000 khz (10-bit char 165000) hits it exactly and stays 10 bit");
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &No, 134000u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_OVER_SINK && Bits == 8u && Rate == 1340000u,
        "link maximum 165000: 134000 khz (10-bit char 167500) exceeds it, back to 8 bit");
  // 没有链路上限（0）时按 340 MHz：272000 khz 的 10 位字符率 340000 压线，274000 khz 超
  No.LinkMaxKhz = 0u;
  Check(RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &No, 272000u, &Bits, &Rate) == RKG_DISP_DEEP_IS_10 &&
            RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &No, 274000u, &Bits, &Rate) == RKG_DISP_DEEP_OVER_SINK,
        "no link maximum: 340000 is the ceiling (272000 khz stays 10 bit, 274000 khz falls back)");

  // 链路上限 600 MHz：源端上限也是 600 MHz，480000 khz（10 位字符率 600000）压线，480800 khz 超
  memset(&Hi, 0, sizeof(Hi));
  Hi.VsdbDc30Bit = 1u;
  Hi.LinkMaxKhz = 600000u;
  Bits = 0u; Rate = 0u;
  Check(RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Hi, 480000u, &Bits, &Rate) == RKG_DISP_DEEP_IS_10 && Bits == 10u,
        "link maximum 600000: 480000 khz (10-bit char 600000) stays 10 bit");
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Hi, 480800u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_OVER_SINK && Bits == 8u && Rate == 4808000u,
        "link maximum 600000: 480800 khz (10-bit char 601000) exceeds min(link, source 600000)");

  // 端口号越界与能力结构为空：各回各的 8 位原因，码率与位深照常写出
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT_COUNT, &Pk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_BAD_PORT && Bits == 8u && Rate == 1485000u,
        "port number outside the table: 8 bit with the bad-port reason");
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, NULL, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_NO_SINK && Bits == 8u && Rate == 1485000u,
        "no edid info at all: the same reason as a monitor without dc_30bit");

  // 出参可空：只取原因码时不写出参
  Check(RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Pk, 148500u, NULL, NULL) == RKG_DISP_DEEP_IS_10,
        "null outputs: the reason code still comes back");

  // 名表：五个码都印得出非空的英文名，未知码回 unknown
  Check(strcmp(RkgDispCalcDeepColorWhyName(RKG_DISP_DEEP_IS_10), "10 bit") == 0 &&
        strcmp(RkgDispCalcDeepColorWhyName(RKG_DISP_DEEP_SWITCH_OFF), "the DeepColor switch is 0") == 0 &&
        strcmp(RkgDispCalcDeepColorWhyName(RKG_DISP_DEEP_NO_SINK), "the monitor does not declare dc_30bit") == 0 &&
        strcmp(RkgDispCalcDeepColorWhyName(RKG_DISP_DEEP_OVER_SINK),
               "the 10-bit char rate exceeds min(the monitor's link maximum, 600 mhz)") == 0 &&
        strcmp(RkgDispCalcDeepColorWhyName(RKG_DISP_DEEP_BAD_PORT), "the port number is outside the port table") == 0 &&
        strcmp(RkgDispCalcDeepColorWhyName(5u), "unknown") == 0,
        "the why-name table covers all five codes and returns unknown otherwise");

  // ---- 10 位接线（PHY 按码率取档、0x218 的 [3:1] 位深分频、GRF 位深字段的写入值） ----------------------------------
  {
    RKG_DISP_PHY_ROPLL      C10;
    RKG_DISP_PHY_WRITE      Plan[RKG_DISP_PHY_PLAN_MAX];
    const RKG_DISP_PORT_HW *Hw1 = &RkgDispPortHw[RKG_DISP_PORT1];
    uint32_t                Np;
    uint32_t                Step5 = 0u;
    uint32_t                k;
    uint32_t                PostDiv = 0u;
    uint32_t                ClkEn = 0u;
    uint32_t                Vco;

    // 10 位的 1 856 250（1080p60）查表命中（EDK2 的 1856250 行：mdiv 155、sdiv 3）
    Check(RkgDispHdptxRopllFromBitRate(1856250u, &C10) == 1u && C10.BitRateKhz == 1856250u && C10.Mdiv == 155u &&
          C10.Sdiv == 3u, "10-bit 1856250 khz (1080p60 x12.5) hits the table row mdiv 155 sdiv 3");
    // 3 021 250（2560×1440@60 的 10 位码率）不在表里，走算式：mdiv 126、sdiv 档 2，VCO 3 021 250 kHz 在 2～4 GHz
    Check(RkgDispHdptxRopllFromBitRate(3021250u, &C10) == 1u && C10.Mdiv == 126u && C10.Sdiv == 1u,
          "10-bit 3021250 khz (2560x1440@60) comes from the calc: mdiv 126, sdiv stage 2");
    Vco = (3021250u / 2u) * (C10.Sdiv + 1u);
    Check(Vco >= 2000000u && Vco <= 4000000u, "its vco is %u khz, inside 2-4 ghz", Vco);
    // 0x218 的 [7:1] 一次读改写：10 位（sdiv 3、CLK_SEL 1）落值 (3<<4)|(1<<1) = 0x32、掩码 0xfe，CLK_EN 仍单独一笔；
    // 计划共 135 项（0x218 从三笔并成两笔；最前面是 APB 复位脉冲三项），步骤 5 从下标 131 起。
    Check(RkgDispHdptxRopllFromBitRate(1856250u, &C10) == 1u, "reload the 1856250 row for the plan");
    Np = RkgDispHdptxPhyCmnPlan(Hw1, &C10, 10u, Plan, RKG_DISP_PHY_PLAN_MAX, &Step5);
    for (k = 0; k < Np; k++) {
      if (Plan[k].Space == RKG_DISP_PHY_SP_PHY && Plan[k].Off == 0x218u) {
        if (Plan[k].Mask == 0xfeu) {
          PostDiv = Plan[k].Val;
        } else if (Plan[k].Mask == 1u) {
          ClkEn = Plan[k].Val;
        }
      }
    }
    Check(Np == 135u && Step5 == 131u && PostDiv == 0x32u && ClkEn == 1u,
          "10-bit cmn plan: %u write(s), step 5 at %u, 0x218 [7:1] write 0x%02x (mask 0xfe) then clk_en %u",
          Np, Step5, PostDiv, ClkEn);
    // 8 位同码率不成立（1 856 250 的 8 位像素时钟不存在），8 位的落值由 D11 的 1080p60 金标准核对（0x30）
    Check(RkgDispHdptxPhyCmnPlan(Hw1, &C10, 12u, Plan, RKG_DISP_PHY_PLAN_MAX, &Step5) == 0u &&
          RkgDispHdptxPhyCmnPlan(Hw1, &C10, 0u, Plan, RKG_DISP_PHY_PLAN_MAX, &Step5) == 0u,
          "bpc 12 and bpc 0 are refused: the plan function returns 0 and writes nothing");
    // GRF 位深字段的 hiword 写值：10 位 = (0xF0 << 16) | (6 << 4)，8 位是 (0xF0 << 16) | 0（驱动侧 8 位不写）
    Check(RkgDispHdmiQpDepthWrite(10u) == 0x00F00060u, "grf depth write at 10 bpc: 0x00F00060 = (0xF0 << 16) | (6 << 4)");
    Check(RkgDispHdmiQpDepthWrite(8u) == 0x00F00000u, "grf depth write at 8 bpc: (0xF0 << 16) | 0 (not written)");
  }

  // ---- 点亮序列内的 EDID 读取（设备启动、显示器打开、关着期间插拔 三种序列） ------------------------------------------
  // 第二个口点亮之前读不了 EDID：DDC 走本口控制器里的 I2CM，PHY1 在复位中读它触发 ARM SError，
  // PHY 出复位而 VP1 没出时序时 IPI/视频时钟仍关（板上 cmu_status 0x25a），这一档访问 0xB0 以上
  // 寄存器同样 SError；三路时钟全开最早在 VP1 出时序之后（板上 ctrl config 守卫在 vp1 timing on
  // 之后放行）。序列 = 先按"没读 EDID"配 8 位 → VP1 出时序
  // → 读一次 EDID → 按策略定一次（结论行只写这一次）→ 位深变了把锁相环重锁一次；一条序列一次点亮。
  // 板上三条序列进序列时缓存都空，打开后曾三次点亮 8/8/10；
  // 开关值 DeepColor = 1 与 384 字节缓存取自同一次开发板读数。
  {
    uint32_t Bits0;

    // 判定矩阵：只有"第二个口、非复制、开关 1、缓存无效"要在序列内读；EdidLen 不足一块也算无效；
    // 端口 0 与越界、复制、开关 0、缓存有效都不读。
    Check(RkgDispEdidLightPending(1u, 1u, 0u, 0u) == 1u &&
          RkgDispEdidLightPending(1u, 1u, 1u, 127u) == 1u,
          "empty cache and a short cache are both pending (one block is 128 bytes)");
    Check(RkgDispEdidLightPending(1u, 1u, 1u, 384u) == 0u,
          "a valid cache is not pending: pick once from the cache, no re-read in the same connection");
    Check(RkgDispEdidLightPending(1u, 0u, 0u, 0u) == 0u,
          "switch 0 is never pending: the lightup path does not read the edid, same as before");
    Check(RkgDispEdidLightPending(1u, 2u, 0u, 0u) == 1u,
          "any non-zero DeepColor switch value counts as on (clone lighting reads the edid like any other lightup)");
    Check(RkgDispEdidLightPending(0u, 1u, 0u, 0u) == 0u && RkgDispEdidLightPending(2u, 1u, 0u, 0u) == 0u,
          "port 0 and an out-of-range port are never pending");

    // 序列 1（设备启动）与序列 3（关着期间插拔后打开）：缓存空 → 判定要读 → 先按 8 位配（策略对空缓存恒回
    // 8 位与像素时钟 × 10，板上先点亮的那一行就是它）→ 读到 Pixio → 10 位、码率 1 856 250 → 与先配的不同
    // → 锁相环按新码率重锁一次；读完后缓存有效，同模式的下一次提交不再进读与重锁（一次点亮、一行结论）。
    Check(RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, NULL, 148500u, &Bits, &Rate) == RKG_DISP_DEEP_NO_SINK &&
          Bits == 8u && Rate == 1485000u,
          "seq start / replug, before the read: the provisional pick is 8 bit at pixel x10 (the board's first line)");
    Bits0 = Bits;
    Check(RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Pk, 148500u, &Bits, &Rate) == RKG_DISP_DEEP_IS_10 &&
          Bits == 10u && Rate == 1856250u,
          "seq start / replug, after the in-sequence read: 10 bit, tmds 1856250 (the only deep color line)");
    Check(Bits != Bits0,
          "the wire depth changed 8 -> 10: the phy pll re-locks once, the mode and the lightup stay the same");
    Check(RkgDispEdidLightPending(1u, 1u, 1u, 384u) == 0u,
          "after the read the cache is valid: a re-commit of the same mode lights nothing and picks nothing new");

    // 序列 2（显示器打开、关着期间没有插拔）：缓存还是这台的（关停不清缓存，拔线路才清）→ 不读，按已有
    // 能力一次定 10 位，一次点亮；与改前的唯一区别是不再有中间那次 8 位点亮。
    Check(RkgDispEdidLightPending(1u, 1u, 1u, 384u) == 0u &&
          RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Pk, 148500u, &Bits, &Rate) == RKG_DISP_DEEP_IS_10 &&
          Bits == 10u && Rate == 1856250u,
          "seq display-on without unplug: no read, one pick from the cache: 10 bit, tmds 1856250");

    // 开关 0 的三条序列：判定都不读，策略按开关回 8 位（原因"开关为 0"），点亮次数、寄存器写入与改前相同；
    // 序列内不读时，收尾在点亮完成之后读一次（与改前相同的位置）。
    Check(RkgDispEdidLightPending(1u, 0u, 0u, 0u) == 0u &&
          RkgDispCalcDeepColor(0u, RKG_DISP_PORT1, NULL, 148500u, &Bits, &Rate) == RKG_DISP_DEEP_SWITCH_OFF &&
          Bits == 8u && Rate == 1485000u,
          "switch 0, empty cache: no in-sequence read, one pick: 8 bit (the switch), same as before");

    // 读失败：判定要读、读了失败 → 结论行的原因用固定英文名"edid read failed"（原因码仍是 NO_SINK，
    // 名字被覆盖），位深停在先配的 8 位——位深没变就不重锁，也不在序列里重试成环。
    Check(RkgDispEdidLightPending(1u, 1u, 0u, 0u) == 1u &&
          strcmp(RkgDispDeepEdidFailName, "edid read failed") == 0,
          "the read-failure reason name is the fixed english string \"edid read failed\"");
    Check(RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, NULL, 148500u, &Bits, &Rate) == RKG_DISP_DEEP_NO_SINK &&
          Bits == 8u && Rate == 1485000u,
          "seq with a failed read: the pick stays at the provisional 8 bit, no relock and no retry loop");

    // 同一序列换一台不声明深色的显示器（Linkr 接第二个口的口径）：读到了也按策略回 8 位，位深没变，不重锁。
    Check(RkgDispCalcDeepColor(1u, RKG_DISP_PORT1, &Lk, 148500u, &Bits, &Rate) == RKG_DISP_DEEP_NO_SINK &&
          Bits == 8u && Rate == 1485000u,
          "seq with a monitor that declares no dc_30bit: the in-sequence read still ends at 8 bit, no relock");
  }
}

// =====================================================================================================================
// DSP-SW kinds：显示开关的读取合成一处之后，每个开关按自己的种类换算（RkgDispCalcSwitchValue）
// =====================================================================================================================
// 驱动的 RkgDispCreate 对每个开关传（种类、缺省）；读失败（键打不开、类型不是 REG_DWORD）与没写一样按
// FromRegistry = 0 取缺省。缺省取值照 dispout.h 的 RKG_DISP_DEF_*（单测不包含 dispout.h，这里按同值列出）。
// 注册表开关没有"未定"取值：没写、读失败、0、越界值（0xFFFFFFFF）各输入一遍。
void
TestSwitchKinds (void)
{
  static const struct {
    const char *Name;
    uint32_t    Kind;
    uint32_t    Default;
    uint32_t    Big;        // 注册表写 0xFFFFFFFF 时的取值
    uint32_t    Zero;       // 注册表写 0 时的取值
  } Rows[] = {
    { "Hdmi1Port",       RKG_DISP_SW_KIND_ONOFF,     1u,      1u,          0u },
    { "HwCursor",        RKG_DISP_SW_KIND_ONOFF,     1u,      1u,          0u },
    { "Port0PowerOff",   RKG_DISP_SW_KIND_ONOFF,     1u,      1u,          0u },
    { "GammaLut",        RKG_DISP_SW_KIND_ONOFF,     1u,      1u,          0u },
    { "ColorTransform",  RKG_DISP_SW_KIND_ONOFF,     1u,      1u,          0u },
    { "Port0ScdcWatch",  RKG_DISP_SW_KIND_ONOFF,     1u,      1u,          0u },
    { "DeepColor",       RKG_DISP_SW_KIND_ONOFF,     1u,      1u,          0u },
    { "Displayable",     RKG_DISP_SW_KIND_ONOFF,     1u,      1u,          0u },
    { "HdmiMaxPixelKhz", RKG_DISP_SW_KIND_PIXEL_KHZ, 600000u, 600000u,     600000u },
    { "ScdcGraceMs",     RKG_DISP_SW_KIND_RAW,       2000u,   0xFFFFFFFFu, 0u },
    { "WireFormat",      RKG_DISP_SW_KIND_RAW,       0u,      0xFFFFFFFFu, 0u },
    { "HdrCaps",         RKG_DISP_SW_KIND_RAW,       1u,      0xFFFFFFFFu, 0u },
    { "Mpo",             RKG_DISP_SW_KIND_RAW,       1u,      0xFFFFFFFFu, 0u },
    { "DeskCluster",     RKG_DISP_SW_KIND_RAW,       0u,      0xFFFFFFFFu, 0u },
    { "FlipRejectOnce",  RKG_DISP_SW_KIND_RAW,       0u,      0xFFFFFFFFu, 0u },
  };
  uint32_t i;

  Section("DSP-SW kinds");
  for (i = 0u; i < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); i++) {
    uint32_t Def = RkgDispCalcSwitchValue(Rows[i].Kind, Rows[i].Default, 0u, 0u);
    uint32_t Fail = RkgDispCalcSwitchValue(Rows[i].Kind, Rows[i].Default, 0u, 0xFFFFFFFFu);
    uint32_t Big = RkgDispCalcSwitchValue(Rows[i].Kind, Rows[i].Default, 1u, 0xFFFFFFFFu);
    uint32_t Zero = RkgDispCalcSwitchValue(Rows[i].Kind, Rows[i].Default, 1u, 0u);

    Check(Def == Rows[i].Default && Fail == Rows[i].Default && Big == Rows[i].Big && Zero == Rows[i].Zero,
          "%s: not set %u, read failed %u (the default), registry 0xFFFFFFFF -> %u, registry 0 -> %u", Rows[i].Name,
          Def, Fail, Big, Zero);
  }
  Check(RkgDispCalcSwitchValue(RKG_DISP_SW_KIND_PIXEL_KHZ, 600000u, 1u, 1000u) == 25000u &&
            RkgDispCalcSwitchValue(RKG_DISP_SW_KIND_PIXEL_KHZ, 600000u, 1u, 297000u) == 297000u &&
            RkgDispCalcSwitchValue(RKG_DISP_SW_KIND_RAW, 1u, 1u, 2u) == 2u &&
            RkgDispCalcSwitchValue(RKG_DISP_SW_KIND_ONOFF, 0u, 1u, 2u) == 1u,
        "HdmiMaxPixelKhz 1000 clamps to 25000, 297000 stays; Mpo 2 (probe) stays 2; an on/off switch at 2 counts as 1");
  Check(RkgDispCalcSwitchValue(7u, 0u, 1u, 5u) == 1u,
        "an unknown kind converts as on/off");
}

// =====================================================================================================================
// DSP-CLR-DEEP default：开关 DeepColor 没写时按打开工作，注册表写 0 才关
// =====================================================================================================================
// 缺省值只引用 dispout_regs.h 的 RKG_DISP_DEF_DEEP_COLOR（驱动的 RkgDispCreate 读开关时传的同一个常量），经
// RkgDispCalcDisplaySwitch 归一后交位深策略与"点亮序列内要不要读 EDID"的判定。
// 真实输入：两份开发板 EDID（kEdidLinkr 接第一个口、kEdidPixio 接第二个口）与开发板模式的像素时钟
// 148 500 kHz（1080p60）、594 000 kHz（3840x2160@60）。期望取自开发板实测的结论行：Pixio 1080p60
// "10 bit, tmds 1856250 khz"；3840x2160@60 "the 10-bit rate exceeds the monitor's max tmds"；Linkr
// "the monitor does not declare dc_30bit"；开关 0 "8 bit, tmds 1485000 khz (the DeepColor switch is 0)"。
// 注册表开关没有"未定"取值：没写、0、1、2 与 0xFFFFFFFF 各输入一遍。
void
TestDeepColorDefault (void)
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
  RKG_DISP_EDID_INFO Pk;
  RKG_DISP_EDID_INFO Lk;
  uint32_t           N;
  uint32_t           Bits;
  uint32_t           Rate;
  uint32_t           Why;
  uint32_t           On;
  uint32_t           Off;
  uint32_t           i;

  Section("DSP-CLR-DEEP default");

  for (i = 0u; i < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); i++) {
    Check(RkgDispCalcDisplaySwitch(RKG_DISP_DEF_DEEP_COLOR, Rows[i].FromRegistry, Rows[i].Value) == Rows[i].Want,
          "DeepColor %s -> %u", Rows[i].Name, Rows[i].Want);
  }
  On = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_DEEP_COLOR, 0u, 0u);
  Off = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_DEEP_COLOR, 1u, 0u);

  memset(&Pk, 0, sizeof(Pk));
  memset(&Lk, 0, sizeof(Lk));
  Check(EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Pk, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Lk, NULL, 0u, &N) == RKG_DISP_EDID_OK,
        "both board edids parse (pixio dc_30bit %u max tmds %u mhz, linkr dc_30bit %u)",
        (uint32_t)Pk.VsdbDc30Bit, (uint32_t)Pk.VsdbMaxTmdsMhz, (uint32_t)Lk.VsdbDc30Bit);

  // 没写开关时：每个口按自己的显示器与模式定位深。
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(On, RKG_DISP_PORT0, &Lk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_NO_SINK && Bits == 8u && Rate == 1485000u,
        "default, linkr 1080p60 on port 0: 8 bit, tmds %u (%s)", Rate, RkgDispCalcDeepColorWhyName(Why));
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(On, RKG_DISP_PORT1, &Pk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_IS_10 && Bits == 10u && Rate == 1856250u,
        "default, pixio 1080p60 on port 1: 10 bit, tmds %u (%s)", Rate, RkgDispCalcDeepColorWhyName(Why));
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(On, RKG_DISP_PORT1, &Pk, 594000u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_OVER_SINK && Bits == 8u && Rate == 5940000u,
        "default, pixio 3840x2160@60 on port 1: 8 bit, tmds %u (%s)", Rate, RkgDispCalcDeepColorWhyName(Why));
  // 复制模式：策略只看这个口自己的显示器，两个口的结论与扩展模式相同（同一份 1080p60 时序）。
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(On, RKG_DISP_PORT1, &Pk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_IS_10 && Bits == 10u &&
        RkgDispCalcDeepColor(On, RKG_DISP_PORT0, &Lk, 148500u, &Bits, &Rate) == RKG_DISP_DEEP_NO_SINK && Bits == 8u,
        "default, clone at 1080p60: each port follows its own monitor (pixio 10 bit, linkr 8 bit)");

  // 注册表写 0：两个口都是 8 位，原因是开关；与缺省值改为打开之前没写开关时的结论相同。
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(Off, RKG_DISP_PORT1, &Pk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_SWITCH_OFF && Bits == 8u && Rate == 1485000u,
        "registry 0, pixio 1080p60 on port 1: 8 bit, tmds %u (%s)", Rate, RkgDispCalcDeepColorWhyName(Why));
  Bits = 0u; Rate = 0u;
  Why = RkgDispCalcDeepColor(Off, RKG_DISP_PORT0, &Lk, 148500u, &Bits, &Rate);
  Check(Why == RKG_DISP_DEEP_SWITCH_OFF && Bits == 8u && Rate == 1485000u,
        "registry 0, linkr 1080p60 on port 0: 8 bit, tmds %u (%s)", Rate, RkgDispCalcDeepColorWhyName(Why));

  // 点亮序列内读 EDID 的判定取同一个开关值：没写时第二个口在缓存无效的第一次点亮读一次，写 0 时不读。
  Check(RkgDispEdidLightPending(RKG_DISP_PORT1, On, 0u, 0u) == 1u &&
        RkgDispEdidLightPending(RKG_DISP_PORT1, On, 1u, 384u) == 0u &&
        RkgDispEdidLightPending(RKG_DISP_PORT0, On, 0u, 0u) == 0u,
        "default: port 1 reads the edid inside the first lightup when the cache is empty, port 0 never does");
  Check(RkgDispEdidLightPending(RKG_DISP_PORT1, Off, 0u, 0u) == 0u,
        "registry 0: no in-sequence edid read, the lightup sequence is the 8-bit one");
}

// =====================================================================================================================
// DSP-HDR-WIRE yuv output：线路格式的写清单
// =====================================================================================================================
// 编码 RGB、4:4:4、4:2:2 与 4:2:0 对两个口（第一个口分 FirstPortModeset 0 与 1）与复制模式的写清单逐笔核对；
// 切回 RGB 的写清单把每一项还原到起点。起点是两个口都出 RGB：VP 级四笔写 OUT_MODE = 0xF、R2Y 与交换位 0、
// core 分频 0x2、AVI 的 Y 是 00、VO GRF 的编码是 0。
// 真实输入：板上两个口的 VO GRF 颜色寄存器偏移（端口 0 CON3 = 0x0C、端口 1 CON6 = 0x18，D33 已核）；
// 编码与位深来自时序提交入口记在 Tgt[] 的线路格式 [SDK: d3dkmdt.h 的 D3DKMDT_WIRE_FORMAT_AND_PREFERENCE]。
void
TestYuvOutput (void)
{
  RKG_DISP_WIN_WRITE W[RKG_DISP_YUV_VP_WRITES];
  RKG_DISP_WIN_WRITE O;
  uint8_t            Avi[RKG_DISP_HDMIQP_AVI_BYTES];
  uint32_t           i;

  Section("DSP-HDR-WIRE yuv output");

  // ---- 本口这一次出什么编码：两条路径各看自己目标的记录；第一个口只在 FirstPortModeset = 1 时参与 ----
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT1, 0u, 1u, 2u) == 2u,
        "port 1 with ycbcr444 recorded: yuv444 is output");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT1, 0u, 1u, 1u) == 1u,
        "port 1 with ycbcr422 recorded: yuv422 is output");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT1, 0u, 1u, 0u) == 0u,
        "port 1 with rgb recorded: rgb is output");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT1, 0u, 0u, 2u) == 0u,
        "port 1 with a record that is not in effect (removed or unsupported): rgb is output");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT0, 0u, 1u, 2u) == 0u,
        "port 0 with FirstPortModeset 0 (the firmware owns it): rgb is output");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT0, 1u, 1u, 2u) == 2u,
        "port 0 with FirstPortModeset 1 and ycbcr444 recorded: yuv444 is output");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT0, 1u, 1u, 1u) == 1u,
        "port 0 with FirstPortModeset 1 and ycbcr422 recorded: yuv422 is output");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT1, 0u, 1u, 3u) == 3u,
        "port 1 with ycbcr420 recorded: yuv420 is output");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT0, 1u, 1u, 3u) == 3u,
        "port 0 with FirstPortModeset 1 and ycbcr420 recorded: yuv420 is output");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT0, 0u, 1u, 3u) == 0u &&
        RkgDispCalcYuvEncoding(RKG_DISP_PORT1, 0u, 0u, 3u) == 0u,
        "ycbcr420 on the firmware port or with a record that is not in effect: rgb");
  Check(RkgDispCalcYuvEncoding(RKG_DISP_PORT1, 0u, 1u, 7u) == 0u &&
        RkgDispCalcYuvEncoding(2u, 0u, 1u, 2u) == 0u,
        "an undefined encoding value and a port out of range: rgb");

  // ---- 色彩空间换 CSC 模式：G22_P709 -> BT709L（1）、G2084_P2020 -> BT2020（3） ----
  Check(RkgDispCalcYuvCsc(0u) == RKG_DISP_CSC_BT709L && RkgDispCalcYuvCsc(12u) == RKG_DISP_CSC_BT2020 &&
        RkgDispCalcYuvCsc(4u) == RKG_DISP_CSC_BT709L,
        "csc mode: G22_P709 -> BT709L, G2084_P2020 -> BT2020, anything else -> BT709L");
  Check(strcmp(RkgDispCalcYuvName(0u), "rgb") == 0 && strcmp(RkgDispCalcYuvName(1u), "yuv422") == 0 &&
        strcmp(RkgDispCalcYuvName(2u), "yuv444") == 0 && strcmp(RkgDispCalcYuvName(3u), "yuv420") == 0 &&
        strcmp(RkgDispCalcYuvName(9u), "unknown") == 0,
        "encoding names: rgb, yuv422, yuv444, yuv420, unknown");

  // ---- VP 级 DSP_CTRL 以外的三笔：OVL_CTRL 的本 VP 位、背景色、core 分频 ----
  Check(RkgDispCalcYuvVpWrites(RKG_DISP_VP1, 2u, W, RKG_DISP_YUV_VP_WRITES) == RKG_DISP_YUV_VP_WRITES &&
        W[0].Off == RKG_DISP_VOP2_OVL_CTRL && W[0].Mask == RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP1) &&
        W[0].Val == RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP1) &&
        W[1].Off == RKG_DISP_VOP2_VP_DSP_BG(RKG_DISP_VP1) && W[1].Mask == RKG_DISP_LAYER_ANY &&
        W[1].Val == RKG_DISP_VOP2_VP_DSP_BG_YUV_BLACK &&
        W[2].Off == RKG_DISP_VOP2_VP_CLK_CTRL(RKG_DISP_VP1) && W[2].Val == RKG_DISP_VOP2_VP_CLK_CTRL_DIV,
        "port 1 yuv444 vp writes: ovl bit1, dsp_bg 0x20010200, clk core 2");
  Check(RkgDispCalcYuvVpWrites(RKG_DISP_VP2, 1u, W, RKG_DISP_YUV_VP_WRITES) == RKG_DISP_YUV_VP_WRITES &&
        W[0].Off == RKG_DISP_VOP2_OVL_CTRL && W[0].Mask == 4u && W[0].Val == 4u &&
        W[1].Off == RKG_DISP_VOP2_VP_DSP_BG(RKG_DISP_VP2) && W[1].Val == RKG_DISP_VOP2_VP_DSP_BG_YUV_BLACK,
        "port 0 yuv422 vp writes: ovl bit2, dsp_bg 0x20010200");
  // 4:2:0：core 分频写 1（log2(2)，dclk 是像素时钟的一半）。
  Check(RkgDispCalcYuvVpWrites(RKG_DISP_VP1, 3u, W, RKG_DISP_YUV_VP_WRITES) == RKG_DISP_YUV_VP_WRITES &&
        W[0].Val == RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP1) && W[1].Val == RKG_DISP_VOP2_VP_DSP_BG_YUV_BLACK &&
        W[2].Off == RKG_DISP_VOP2_VP_CLK_CTRL(RKG_DISP_VP1) && W[2].Mask == RKG_DISP_VOP2_VP_CLK_CTRL_CORE_MASK &&
        W[2].Val == RKG_DISP_VOP2_VP_CLK_CTRL_DIV_420,
        "port 1 yuv420 vp writes: ovl bit1, dsp_bg 0x20010200, clk core 1");
  Check(RKG_DISP_VOP2_VP_CLK_CTRL_DIV == 2u && RKG_DISP_VOP2_VP_CLK_CTRL_DIV_420 == 1u &&
        (RKG_DISP_VOP2_VP_CLK_CTRL_DIV & RKG_DISP_VOP2_VP_CLK_CTRL_CORE_MASK) == RKG_DISP_VOP2_VP_CLK_CTRL_DIV &&
        (RKG_DISP_VOP2_VP_CLK_CTRL_DIV_420 & RKG_DISP_VOP2_VP_CLK_CTRL_CORE_MASK) ==
          RKG_DISP_VOP2_VP_CLK_CTRL_DIV_420,
        "core divider values: rgb 2, yuv420 1, both inside [1:0]");
  Check(RkgDispCalcYuvVpWrites(RKG_DISP_VP2, 3u, W, RKG_DISP_YUV_VP_WRITES) == RKG_DISP_YUV_VP_WRITES &&
        W[0].Mask == 4u && W[0].Val == 4u &&
        W[2].Off == RKG_DISP_VOP2_VP_CLK_CTRL(RKG_DISP_VP2) && W[2].Val == RKG_DISP_VOP2_VP_CLK_CTRL_DIV_420,
        "port 0 (VP2) yuv420 vp writes: ovl bit2, clk core 1");
  Check(RkgDispCalcYuvVpWrites(RKG_DISP_VP1, 1u, W, RKG_DISP_YUV_VP_WRITES) == RKG_DISP_YUV_VP_WRITES &&
        W[2].Val == RKG_DISP_VOP2_VP_CLK_CTRL_DIV,
        "yuv422 keeps the light-up clock divider (core 2)");
  Check(RkgDispCalcYuvVpWrites(RKG_DISP_VP1, 0u, W, RKG_DISP_YUV_VP_WRITES) == RKG_DISP_YUV_VP_WRITES &&
        W[0].Val == 0u && W[1].Val == 0u && W[2].Val == RKG_DISP_VOP2_VP_CLK_CTRL_DIV,
        "back to rgb: ovl bit 0, dsp_bg 0, clk core 2");
  Check(RkgDispCalcYuvVpWrites(RKG_DISP_VP1, 2u, W, 2u) == 0u && RkgDispCalcYuvVpWrites(RKG_DISP_VP1, 2u, NULL, 3u) == 0u,
        "vp write list: capacity too small or no output buffer -> 0 writes");

  // ---- DSP_CTRL 整字（RkgDispCalcVpDspCtrl）：编码、位深与待机定本层的位，其余位取现值 -------------------------------
  // 现值取开发板实测的点亮那一行（`port 1 light up ...`）：4:2:0 残留 0x8000800e（standby + R2Y + OUT_MODE 0xE）、
  // 4:2:2 残留 0x80008009、4:4:4 残留 0x0000860f（R2Y + 两位交换 + OUT_MODE 0xF）、正常的 RGB 0x0000000f。
  // 按状态整字算之后，上一会话的 R2Y、两位交换与 OUT_MODE 都被盖掉，不需要另判残留。
  Check(RkgDispCalcVpDspCtrl(0u, 8u, 0u, 0x8000800eu, 0u) == 0x0001000fu &&
        RkgDispCalcVpDspCtrl(0u, 8u, 0u, 0x80008009u, 0u) == 0x0001000fu &&
        RkgDispCalcVpDspCtrl(0u, 8u, 0u, 0x0000860fu, 0u) == 0x0001000fu,
        "rgb 8 bit over a ycbcr residue (0x8000800e / 0x80008009 / 0x0000860f): 0x0001000f, r2y and both swaps "
        "cleared, standby 0, pre dither on");
  Check(RkgDispCalcVpDspCtrl(0u, 10u, 0u, 0x0001000fu, 0u) == 0x0000000fu &&
        RkgDispCalcVpDspCtrl(0u, 12u, 0u, 0x0001000fu, 0u) == 0x0000000fu,
        "rgb 10 and 12 bit: pre dither off (0x0000000f)");
  Check(RkgDispCalcVpDspCtrl(2u, 8u, 0u, 0x0001000fu, 0u) == 0x0000860fu &&
        RkgDispCalcVpDspCtrl(1u, 10u, 0u, 0x0000000fu, 0u) == 0x00008009u &&
        RkgDispCalcVpDspCtrl(3u, 8u, 0u, 0x0000000fu, 0u) == 0x0000800eu,
        "yuv444 0x0000860f (r2y, rb/rg swap, out 0xF), yuv422 0x00008009, yuv420 0x0000800e; ycbcr never dithers");
  Check(RkgDispCalcVpDspCtrl(0u, 8u, 1u, 0x0000000fu, 0u) == 0x8001000fu &&
        RkgDispCalcVpDspCtrl(3u, 8u, 1u, 0u, 0u) == 0x8000800eu,
        "standby 1 sets bit31 and keeps the encoding bits");
  // 本层以外的位按现值保留：开表 bit28、表更新 bit22；P2I、场极性、隔行与五个抖动位（[20:16]）由本层整字算。
  // 抖动位按 Linux：dither_down_sel 写 DITHER_DOWN_ALLEGRO（0），dither_down_en 与 dither_down_mode 写 0。
  Check(RkgDispCalcVpDspCtrl(0u, 8u, 0u, 0x105C00AFu, 0u) == 0x1041000Fu,
        "lut enable and gamma update are kept; p2i, interlace, dither_down_en, dither_down_sel and dither mode "
        "are cleared (0x105c00af -> 0x1041000f)");
  Check(RkgDispCalcVpDspCtrl(0u, 10u, 0u, 0x001E0000u, 0u) == 0x0000000Fu &&
        RkgDispCalcVpDspCtrl(2u, 8u, 0u, 0x001F0000u, 0u) == 0x0000860Fu,
        "a residue with all five dither bits set (sel = 3, mode = 1) is cleared to sel = allegro on rgb 10 bit "
        "and yuv444");
  Check(RKG_DISP_VOP2_VP_DSP_CTRL_OWN == 0x801F86EFu,
        "the bits this layer owns: standby, dither [20:16], r2y, rg/rb swap, interlace, p2i, out_mode");

  // ---- 抖动五位（RkgDispCalcVpDither）：Linux 的 dither_down_sel / dither_down_mode 取值，各种 HDMI 线路 --------
  Check(RKG_DISP_VOP2_DITHER_DOWN_ALLEGRO == 0u && RKG_DISP_VOP2_DITHER_DOWN_FRC == 1u &&
        RKG_DISP_VOP2_DITHER_RGB888_TO_RGB565 == 0u && RKG_DISP_VOP2_DITHER_RGB888_TO_RGB666 == 1u,
        "rockchip_drm_vop.h: DITHER_DOWN_ALLEGRO 0, DITHER_DOWN_FRC 1, RGB888_TO_RGB565 0, RGB888_TO_RGB666 1");
  Check(RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_SEL_MASK == (3u << RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_SEL_SHIFT) &&
        RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_SEL_MASK == 0x000C0000u &&
        RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_MODE == 0x00100000u && RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_ALL == 0x001F0000u,
        "dsp_ctrl dither fields: pre bit16, en bit17, sel [19:18], mode bit20 (linux rockchip_drm_vop2.h)");
  Check(RkgDispCalcVpDither(0u, 8u) == RKG_DISP_VOP2_VP_DSP_CTRL_PRE_DITHER &&
        RkgDispCalcVpDither(0u, 6u) == 0x00010000u,
        "rgb888: pre_dither_down_en 1, dither_down_en 0, sel allegro, mode 0 (0x00010000)");
  Check(RkgDispCalcVpDither(0u, 10u) == 0u && RkgDispCalcVpDither(0u, 12u) == 0u,
        "rgb101010 / 12 bit: all five dither bits 0 (sel allegro)");
  Check(RkgDispCalcVpDither(1u, 8u) == 0u && RkgDispCalcVpDither(1u, 10u) == 0u && RkgDispCalcVpDither(2u, 8u) == 0u &&
        RkgDispCalcVpDither(2u, 10u) == 0u && RkgDispCalcVpDither(3u, 8u) == 0u && RkgDispCalcVpDither(3u, 10u) == 0u,
        "ycbcr 4:2:2 / 4:4:4 / 4:2:0 at 8 and 10 bit: rk3588 has no post_frc_v2, pre dither 0, sel allegro");

  // ---- 一个窗口的转换位：Esmart 的 CTRL0（bit1 R2Y、[3:2] CSC）与 Cluster 的 WIN_CTRL0（bit9、[11:10]） ----
  Check(RkgDispCalcYuvWinWrite(0u, 2u, RKG_DISP_CSC_BT709L, &O) == 1u && O.Mask == 0x0Eu && O.Val == 0x06u,
        "esmart window yuv444 bt709l: ctrl0 mask 0xE, value 0x6 (r2y bit1 + csc 1)");
  Check(RkgDispCalcYuvWinWrite(0u, 1u, RKG_DISP_CSC_BT709L, &O) == 1u && O.Mask == 0x0Eu && O.Val == 0x06u,
        "esmart window yuv422: same ctrl0 mask and value as 4:4:4 (the vp does r2y)");
  Check(RkgDispCalcYuvWinWrite(0u, 2u, RKG_DISP_CSC_BT2020, &O) == 1u && O.Mask == 0x0Eu && O.Val == 0x0Eu,
        "esmart window yuv444 bt2020: csc [3:2] = 3, value 0xE");
  Check(RkgDispCalcYuvWinWrite(0u, 0u, RKG_DISP_CSC_BT709L, &O) == 1u && O.Mask == 0x02u && O.Val == 0u,
        "esmart window back to rgb: only r2y is cleared, the window table keeps csc = bt709l");
  Check(RkgDispCalcYuvWinWrite(1u, 2u, RKG_DISP_CSC_BT709L, &O) == 1u && O.Mask == 0x0E00u && O.Val == 0x0600u,
        "cluster window yuv444 bt709l: win_ctrl0 mask 0xE00, value 0x600 (r2y bit9 + csc 1)");
  Check(RkgDispCalcYuvWinWrite(1u, 2u, RKG_DISP_CSC_BT2020, &O) == 1u && O.Mask == 0x0E00u && O.Val == 0x0E00u,
        "cluster window yuv444 bt2020: csc [11:10] = 3");
  Check(RkgDispCalcYuvWinWrite(1u, 0u, RKG_DISP_CSC_BT709L, &O) == 1u && O.Mask == 0x0E00u && O.Val == 0u,
        "cluster window back to rgb: r2y and csc both cleared (the cluster table never writes csc)");
  Check(RkgDispCalcYuvWinWrite(0u, 0u, 0u, NULL) == 0u, "window write: no output buffer -> 0 writes");

  // 4:4:4 的两位交换是颜色顺序的一部分：红像素 (R=1023, G=0, B=0) 在总线上先换 R/B 再换 R/G，
  // 顺序不对时红色会显示成蓝色。单测钉住两位都置上、4:2:2 与 RGB 都不置（不只看灰色）。
  Check((RkgDispCalcVpDspCtrl(2u, 8u, 0u, 0u, 0u) & RKG_DISP_VOP2_VP_DSP_CTRL_RB_SWAP) != 0u &&
        (RkgDispCalcVpDspCtrl(2u, 8u, 0u, 0u, 0u) & RKG_DISP_VOP2_VP_DSP_CTRL_RG_SWAP) != 0u,
        "4:4:4 colored pixel order: rb swap and rg swap are both set (red must not show as blue)");
  Check((RkgDispCalcVpDspCtrl(1u, 8u, 0u, 0u, 0u) & (RKG_DISP_VOP2_VP_DSP_CTRL_RB_SWAP | RKG_DISP_VOP2_VP_DSP_CTRL_RG_SWAP)) ==
          0u,
        "4:2:2 colored pixel order: no rb/rg swap (16-bit yuv422 output)");

  // ---- 时序提交入口的记录：同一次提交写 pending，失败按提交前退回 ----
  {
    RKG_DISP_SET_TIMING_REC_IN RI[2];
    RKG_DISP_SET_TIMING_REC    RR[2];
    uint32_t                   Mask;

    memset(RI, 0, sizeof(RI));
    memset(RR, 0, sizeof(RR));
    RI[0].Target = 0u; RI[0].Valid = 1u; RI[0].Update = 1u; RI[0].Active = 1u; RI[0].Encoding = 1u; RI[0].Bits = 8u;
    RI[1].Target = 1u; RI[1].Valid = 1u; RI[1].Update = 1u; RI[1].Active = 1u; RI[1].Encoding = 2u; RI[1].Bits = 8u;
    Mask = RkgDispCalcSetTimingRecord(RI, 2u, RR, 2u);
    Check(Mask == 3u && RR[0].Encoding == 1u && RR[1].Encoding == 2u && RR[1].ColorSpace == 0u,
          "record: two paths write target 0 (422) and target 1 (444), mask 0x3");
    Check(RkgDispCalcYuvEncoding(1u, 0u, RR[1].Valid, RR[1].Encoding) == 2u,
          "record: the same commit already reads yuv444 for port 1");
    Check(RkgDispCalcYuvEncoding(0u, 1u, RR[0].Valid, RR[0].Encoding) == 1u,
          "record: port 0 with FirstPortModeset 1 already reads yuv422 for the same commit");
    RR[0].Encoding = 0u;                       // 提交失败按上一份记录退回
    RR[1].Encoding = 0u;
    Check(RkgDispCalcYuvEncoding(1u, 0u, RR[1].Valid, RR[1].Encoding) == 0u &&
          RkgDispCalcYuvEncoding(0u, 1u, RR[0].Valid, RR[0].Encoding) == 0u,
          "record rollback: the previous records put both ports back to rgb");
    RI[0].Target = 1u; RI[1].Target = 1u;
    Check(RkgDispCalcSetTimingRecord(RI, 2u, RR, 2u) == 0u, "record: two paths for the same target -> 0");
    RI[0].Target = 2u;
    Check(RkgDispCalcSetTimingRecord(RI, 1u, RR, 2u) == 0u, "record: target out of range -> 0");
    Check(RkgDispCalcSetTimingRecord(RI, 0u, RR, 2u) == 0u &&
          RkgDispCalcSetTimingRecord(RI, 1u, NULL, 2u) == 0u,
          "record: no paths or no output buffer -> 0");
  }

  // ---- AVI 的 Y 字段：数据字节 1 的 [6:5]，00 RGB、01 4:2:2、10 4:4:4 ----
  RkgDispHdmiQpAviFrame(16u, 0u, 0u, Avi);
  Check(Avi[RKG_DISP_HDMIQP_AVI_Y_IDX] == 0x02u && Avi[3] == 0x5Du,
        "avi rgb vic 16 q default: y 0x02 (underscan only), checksum 0x5d (the board value)");
  RkgDispHdmiQpAviFrame(16u, 0u, 1u, Avi);
  Check(Avi[RKG_DISP_HDMIQP_AVI_Y_IDX] == 0x22u && Avi[3] == 0x3Du,
        "avi yuv422 vic 16: y 0x22 (y1:y0 = 01), checksum 0x3d");
  RkgDispHdmiQpAviFrame(16u, 0u, 2u, Avi);
  Check(Avi[RKG_DISP_HDMIQP_AVI_Y_IDX] == 0x42u && Avi[3] == 0x1Du,
        "avi yuv444 vic 16: y 0x42 (y1:y0 = 10), checksum 0x1d");
  RkgDispHdmiQpAviFrame(16u, 0u, 3u, Avi);
  Check(Avi[RKG_DISP_HDMIQP_AVI_Y_IDX] == 0x62u && Avi[3] == 0xFDu,
        "avi yuv420 vic 16: y 0x62 (y1:y0 = 11), checksum 0xfd");
  RkgDispHdmiQpAviFrame(16u, 1u, 2u, Avi);
  Check(Avi[RKG_DISP_HDMIQP_AVI_Y_IDX] == 0x42u && Avi[6] == 0x04u,
        "avi yuv444 with limited range: y field and q [3:2] = 1 both survive");
  RkgDispHdmiQpAviFrame(16u, 0u, 0u, Avi);
  Check(Avi[3] == 0x5Du, "avi back to rgb: the y field and checksum are restored");

  // ---- VO GRF 的编码字段：端口 0 CON3 / 端口 1 CON6 的 [3:0]，hiword 写；位深 [7:4] 不动 ----
  Check(RkgDispHdmiQpPort[RKG_DISP_PORT0].VoConOff == 0x0Cu && RkgDispHdmiQpPort[RKG_DISP_PORT1].VoConOff == 0x18u,
        "grf color register: port 0 con3 0x0c, port 1 con6 0x18");
  for (i = 0u; i <= 3u; i++) {
    Check(RkgDispHdmiQpColorVal(i) == i && (RkgDispHdmiQpColorVal(i) & 0xF0u) == 0u,
          "grf color value for encoding %u is %u in [3:0] with the depth bits untouched", i, i);
  }
  Check(RkgDispHdmiQpDepthWrite(10u) == ((RKG_DISP_HDMIQP_DEPTH_MASK << 16) | RKG_DISP_HDMIQP_DEPTH_10BPC) &&
        RkgDispHdmiQpDepthWrite(8u) == (RKG_DISP_HDMIQP_DEPTH_MASK << 16),
        "the depth write is unchanged (10 bit: [7:4] = 6; 8 bit: 0)");
}

// =====================================================================================================================
// DSP-HDR-WIRE yuv420 output：字符率、PHY 码率与链路计划
// =====================================================================================================================
// 4:2:0 每两个像素共用一组色度：字符率 = 像素时钟 × 位深 ÷ 16，PHY 的码率 = 字符率 × 10。真实输入取 Pixio 的
// 1080p60（VIC 16，像素时钟 148 500 kHz，Y420CMDB 列了 VIC 16）与 4K60（594 000 kHz）两档；1080p60 4:2:0 8 位的
// 字符率必须是 74 250 kHz、PHY 码率落在表项 742 500 kHz（mdiv 124、sdiv 7）。
void
TestYuv420Output (void)
{
  RKG_DISP_PHY_ROPLL   Cfg;
  RKG_DISP_LINK_PLAN   Plan;
  RKG_DISP_LINK_PLAN   RgbPlan;

  Section("DSP-HDR-WIRE yuv420 output");

  // 帧封装输出时钟：只有立体源、模式可帧封装、逐行三者同时成立才加倍；缺任一条件都回原二维时钟。
  // 加倍装不进 32 位时回 0（点亮预检按无可用时钟拒绝、一笔不写）。
  Check(RkgDispCalcFpOutClockKhz(74250u, 1u, 1u, 0u) == 148500u,
        "frame packing output clock: stereo + fp3d + progressive doubles 74250 to 148500 khz");
  Check(RkgDispCalcFpOutClockKhz(74250u, 0u, 1u, 0u) == 74250u &&
        RkgDispCalcFpOutClockKhz(74250u, 1u, 0u, 0u) == 74250u &&
        RkgDispCalcFpOutClockKhz(74250u, 1u, 1u, 1u) == 74250u,
        "frame packing output clock: non-stereo, non-fp3d and interlaced inputs keep the 2d clock");
  Check(RkgDispCalcFpOutClockKhz(0u, 1u, 1u, 0u) == 0u &&
        RkgDispCalcFpOutClockKhz(0x80000000u, 1u, 1u, 0u) == 0u &&
        RkgDispCalcFpOutClockKhz(0x7FFFFFFFu, 1u, 1u, 0u) == 0xFFFFFFFEu,
        "frame packing output clock: zero stays zero, overflow returns zero, the largest fitting input doubles");

  // 字符率：1080p60 8/10/12 位与 4K60 8 位；74 250 是板上判据的那个数。
  Check(RkgDispCalcWireCharKhz(148500u, 8u, RKG_DISP_WIRE_YUV420) == 74250u,
        "1080p60 4:2:0 8 bit: char rate 74250 khz");
  Check(RkgDispCalcWireCharKhz(148500u, 10u, RKG_DISP_WIRE_YUV420) == 92812u &&
        RkgDispCalcWireCharKhz(148500u, 12u, RKG_DISP_WIRE_YUV420) == 111375u,
        "1080p60 4:2:0 10/12 bit: char rate 92812 / 111375 khz");
  Check(RkgDispCalcWireCharKhz(594000u, 8u, RKG_DISP_WIRE_YUV420) == 297000u,
        "4K60 4:2:0 8 bit: char rate 297000 khz (half of the 594000 rgb rate)");

  // PHY 码率 = 字符率 × 10；8 位 1080p60 = 742 500、10 位 = 928 125，两者都是锁相环表的表项。
  Check(RkgDispCalcWireY420PhyRateKhz(148500u, 8u) == 742500u &&
        RkgDispCalcWireY420PhyRateKhz(148500u, 10u) == 928125u,
        "phy rate for 1080p60 4:2:0: 742500 khz (8 bit) and 928125 khz (10 bit)");
  Check(RkgDispCalcWireY420PhyRateKhz(594000u, 8u) == 2970000u,
        "phy rate for 4K60 4:2:0 8 bit: 2970000 khz");
  Check(RkgDispCalcWireY420PhyRateKhz(0u, 8u) == 0u,
        "phy rate with a zero pixel clock: 0, the caller writes nothing");
  Check(RkgDispHdptxRopllFromBitRate(742500u, &Cfg) == 1u && Cfg.BitRateKhz == 742500u &&
        Cfg.Mdiv == 124u && Cfg.Sdiv == 7u,
        "the half rate 742500 khz picks the table entry (mdiv 124, sdiv 7), not the calculator");
  Check(RkgDispHdptxRopllFromBitRate(928125u, &Cfg) == 1u && Cfg.BitRateKhz == 928125u &&
        Cfg.Mdiv == 155u && Cfg.Sdiv == 7u,
        "the 10 bit half rate 928125 khz picks the table entry (mdiv 155, sdiv 7)");
  Check(RkgDispHdptxPhyLaneIs1_40(742500u) == 0u && RkgDispHdptxPhyLaneIs1_40(2970000u) == 0u,
        "the half rate stays on the 1/10 lane clock ratio (below 340 mhz char rate)");

  // 4:2:2 的 TMDS 字符率恒等于像素时钟，与位深无关：控制器 hdmi_get_tmdsclock 只对非 4:2:2 乘位深
  // （厂商驱动 hdmi_get_tmdsclock），厂商 4:2:2 时 tmdsclock = pixclock
  // （厂商驱动）。1080p60 的 8、10、12 位都是 148 500，
  // PHY 码率都是 1 485 000（PHY 位深按 8 配）。
  Check(RkgDispCalcWireCharKhz(148500u, 8u, RKG_DISP_WIRE_YUV422) == 148500u &&
        RkgDispCalcWireCharKhz(148500u, 10u, RKG_DISP_WIRE_YUV422) == 148500u &&
        RkgDispCalcWireCharKhz(148500u, 12u, RKG_DISP_WIRE_YUV422) == 148500u,
        "4:2:2 char rate: 1080p60 is 148500 khz at 8, 10 and 12 bit (the pixel clock)");
  Check(RkgDispCalcWirePhyRateKhz(148500u, 8u, RKG_DISP_WIRE_YUV422) == 1485000u &&
        RkgDispCalcWirePhyRateKhz(148500u, 10u, RKG_DISP_WIRE_YUV422) == 1485000u &&
        RkgDispCalcWirePhyRateKhz(148500u, 12u, RKG_DISP_WIRE_YUV422) == 1485000u,
        "4:2:2 phy rate: 1485000 khz at every depth (the phy bpc stays 8)");
  // PHY 与 VO GRF 位深字段的位深：4:2:2 恒为 8（厂商驱动的 phy_cfg.bpc 与
  // GRF 8BPC），其余编码原样。系统可选的位深 8/10/12 与 D3DKMDT 枚举里没有对应编码的取值 0xFFFFFFFF 各输入一遍。
  Check(RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_YUV422, 8u) == 8u && RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_YUV422, 10u) == 8u &&
        RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_YUV422, 12u) == 8u && RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_RGB, 8u) == 8u &&
        RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_RGB, 10u) == 10u && RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_YUV444, 10u) == 10u &&
        RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_YUV420, 10u) == 10u && RkgDispCalcWirePhyBpc(0xFFFFFFFFu, 10u) == 10u,
        "phy and grf bpc: 4:2:2 is 8 at 8, 10 and 12 bit; rgb, 4:4:4, 4:2:0 and an unknown encoding keep the bits");
  {
    RKG_DISP_PHY_WRITE PhyPlan[RKG_DISP_PHY_PLAN_MAX];
    const RKG_DISP_PORT_HW *PhyHw = &RkgDispPortHw[RKG_DISP_PORT1];

    // 4:2:2 的 10、12 位按 8 配之后 PHY 的写入计划能建（直接给 12 时计划拒绝，点亮会在 "phy pll failed" 失败）。
    Check(RkgDispHdptxPhyCmnPlan(PhyHw, &RkgDispHdptxRopll1080p60, RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_YUV422, 12u),
                                 PhyPlan, RKG_DISP_PHY_PLAN_MAX, NULL) != 0u &&
          RkgDispHdptxPhyCmnPlan(PhyHw, &RkgDispHdptxRopll1080p60, RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_YUV422, 10u),
                                 PhyPlan, RKG_DISP_PHY_PLAN_MAX, NULL) != 0u &&
          RkgDispHdptxPhyCmnPlan(PhyHw, &RkgDispHdptxRopll1080p60, 12u, PhyPlan, RKG_DISP_PHY_PLAN_MAX, NULL) == 0u,
          "phy plan for 4:2:2 1080p60: builds at 10 and 12 bit with the 8 bpc phy depth; a raw 12 is refused");
  }
  Check(RkgDispCalcWireCharKhz(148500u, 8u, RKG_DISP_WIRE_RGB) == 148500u &&
        RkgDispCalcWireCharKhz(148500u, 10u, RKG_DISP_WIRE_RGB) == 185625u &&
        RkgDispCalcWireCharKhz(148500u, 12u, RKG_DISP_WIRE_RGB) == 222750u &&
        RkgDispCalcWireCharKhz(148500u, 10u, RKG_DISP_WIRE_YUV444) == 185625u &&
        RkgDispCalcWireCharKhz(148500u, 8u, RKG_DISP_WIRE_YUV420) == 74250u,
        "char rate: rgb and 4:4:4 are pixel x bits / 8 (10 bit 185625), 4:2:0 8 bit is half of the pixel clock");
  Check(RkgDispCalcWireCharKhz(594000u, 8u, RKG_DISP_WIRE_YUV422) == 594000u &&
        RkgDispCalcLinkPlanWire(594000u, 8u, RKG_DISP_WIRE_YUV422, 1u, 340000u, 0u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_SINK && Plan.CharRateKhz == 594000u,
        "4K60 4:2:2 8 bit runs at 594000 khz, so a 340 mhz sink refuses it");
  Check(RkgDispCalcLinkPlanWire(148500u, 10u, RKG_DISP_WIRE_YUV422, 1u, 340000u, 0u, 600000u, &Plan) ==
            RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == 148500u && Plan.TmdsRateKhz == 1485000u &&
            RkgDispCalcLinkPlanWire(148500u, 12u, RKG_DISP_WIRE_YUV422, 1u, 340000u, 0u, 600000u, &Plan) ==
                RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == 148500u,
        "link plan 4:2:2 10 and 12 bit: the char rate stays the pixel clock 148500");

  // 链路计划：4:2:0 按分母 16 算字符率。1080p60 与 4K60 的 8 位都在 340 MHz 以下，不扰码；10 位的 4K60 是
  // 371 250 kHz，要扰码，显示器没声明 SCDC 时拒绝。
  Check(RkgDispCalcLinkPlanWire(148500u, 8u, RKG_DISP_WIRE_YUV420, 1u, 340000u, 0u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == 74250u && Plan.TmdsRateKhz == 742500u &&
        Plan.Scramble == 0u && Plan.Lane140 == 0u,
        "link plan 1080p60 4:2:0 8 bit: char 74250, no scrambling");
  Check(RkgDispCalcLinkPlanWire(594000u, 8u, RKG_DISP_WIRE_YUV420, 1u, 340000u, 0u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == 297000u && Plan.Scramble == 0u,
        "link plan 4K60 4:2:0 8 bit: char 297000, no scrambling even without scdc");
  Check(RkgDispCalcLinkPlanWire(594000u, 10u, RKG_DISP_WIRE_YUV420, 1u, 600000u, 0u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_SCDC && Plan.CharRateKhz == 371250u,
        "link plan 4K60 4:2:0 10 bit: char 371250 needs scrambling, no scdc -> refused");
  Check(RkgDispCalcLinkPlanWire(594000u, 10u, RKG_DISP_WIRE_YUV420, 1u, 600000u, 1u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == 371250u && Plan.Scramble == 1u && Plan.Lane140 == 1u,
        "link plan 4K60 4:2:0 10 bit with scdc: scramble and 1/40 lane ratio");
  // 其余编码与不带编码的旧入口一致：RGB 的字符率仍是像素时钟。
  (void)RkgDispCalcLinkPlan(148500u, 8u, 1u, 340000u, 1u, 600000u, &RgbPlan);
  Check(RkgDispCalcLinkPlanWire(148500u, 8u, RKG_DISP_WIRE_RGB, 1u, 340000u, 1u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == 148500u && Plan.Scramble == RgbPlan.Scramble &&
        Plan.Lane140 == RgbPlan.Lane140,
        "link plan with rgb: unchanged (char rate is the pixel clock)");
  Check(RkgDispCalcLinkPlanWire(148500u, 8u, RKG_DISP_WIRE_YUV422, 1u, 340000u, 1u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == 148500u,
        "link plan with yuv422: the char rate is the pixel clock (RkgDispCalcWireCharKhz)");

  // 4:2:0 与其余编码的 PHY 码率由同一个纯函数给出：4:2:0 走半速档，其余与位深策略同口径。RkgDispModeUsable
  // 与点亮序列（RkgDispModeProgram）都走它，所以下面几档就是"4K60 4:2:0 放行、4K60 RGB 不放行"的锁相环一侧。
  Check(RkgDispCalcWirePhyRateKhz(148500u, 8u, RKG_DISP_WIRE_YUV420) == 742500u &&
        RkgDispCalcWirePhyRateKhz(148500u, 10u, RKG_DISP_WIRE_YUV420) == 928125u &&
        RkgDispCalcWirePhyRateKhz(148500u, 8u, RKG_DISP_WIRE_RGB) == 1485000u &&
        RkgDispCalcWirePhyRateKhz(148500u, 10u, RKG_DISP_WIRE_RGB) == 1856250u,
        "wire phy rate: 4:2:0 half rate, rgb is the char rate x10 (8 bit x10, 10 bit x12.5)");
  Check(RkgDispCalcWirePhyRateKhz(594000u, 8u, RKG_DISP_WIRE_YUV420) == 2970000u &&
        RkgDispCalcWirePhyRateKhz(594000u, 8u, RKG_DISP_WIRE_RGB) == 5940000u,
        "4K60: wire phy rate 2970000 khz for 4:2:0 and 5940000 khz for rgb");
  // 2 970 000 与 3 712 500 也是锁相环表的表项（4K60 4:2:0 的 8 位与 10 位），不是算式兜底。
  Check(RkgDispHdptxRopllFromBitRate(2970000u, &Cfg) == 1u && Cfg.BitRateKhz == 2970000u &&
        Cfg.Mdiv == 124u && Cfg.Sdiv == 1u,
        "2970000 khz is a table entry (mdiv 124, sdiv 1)");
  Check(RkgDispHdptxRopllFromBitRate(3712500u, &Cfg) == 1u && Cfg.BitRateKhz == 3712500u &&
        Cfg.Mdiv == 155u && Cfg.Sdiv == 1u,
        "3712500 khz is a table entry (mdiv 155, sdiv 1)");
  // 模式可用的链路一侧：同一台显示器（Linkr 的链路上限 340 MHz），4K60 4:2:0 8 位的字符率 297 000 放行；
  // 4K60 RGB 的 594 000 超过它的链路上限，拒绝。这正是 RkgDispModeUsable 的"编码 + 链路计划"组合。
  Check(RkgDispCalcLinkPlanWire(594000u, 8u, RKG_DISP_WIRE_YUV420, 1u, 340000u, 0u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == 297000u,
        "4K60 4:2:0 8 bit on a 340 mhz sink: usable (char 297000)");
  Check(RkgDispCalcLinkPlanWire(594000u, 8u, RKG_DISP_WIRE_RGB, 1u, 340000u, 0u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_SINK && Plan.CharRateKhz == 594000u,
        "4K60 rgb on the same 340 mhz sink: rejected (char 594000 above the link maximum)");
  // 两个方向的链路计划：Pixio 的 4K60（594 000 kHz、声明 SCDC、上限 600 000）。RGB 的字符率 594 000 要扰码、
  // 走 1/40；切到 4:2:0 后 297 000，不扰码、回 1/10；切回 RGB 再回到前一组。编码变化按换模式整次重做。
  Check(RkgDispCalcLinkPlanWire(594000u, 8u, RKG_DISP_WIRE_RGB, 1u, 600000u, 1u, 600000u, &RgbPlan) ==
        RKG_DISP_LINK_PLAN_OK && RgbPlan.CharRateKhz == 594000u && RgbPlan.Scramble == 1u &&
        RgbPlan.Lane140 == 1u,
        "4K60 rgb before entering 4:2:0: char 594000, scramble, 1/40");
  Check(RkgDispCalcLinkPlanWire(594000u, 8u, RKG_DISP_WIRE_YUV420, 1u, 600000u, 1u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == 297000u && Plan.Scramble == 0u && Plan.Lane140 == 0u,
        "4K60 4:2:0 after the switch: char 297000, no scramble, 1/10 (the plan is recomputed)");
  Check(RkgDispCalcLinkPlanWire(594000u, 8u, RKG_DISP_WIRE_RGB, 1u, 600000u, 1u, 600000u, &Plan) ==
        RKG_DISP_LINK_PLAN_OK && Plan.CharRateKhz == RgbPlan.CharRateKhz && Plan.Scramble == RgbPlan.Scramble &&
        Plan.Lane140 == RgbPlan.Lane140,
        "back to rgb after leaving 4:2:0: the same plan as before");
  // 10 位 4:2:0 的查询值与表项差 5 kHz：RkgDispLinkQuery 先把字符率截成整数（92 812）再乘 10，得 928 120；
  // PHY 重锁用先乘后除的 928 125。查询值只作诊断读数，不参与锁相环。
  Check(RkgDispCalcWireCharKhz(148500u, 10u, RKG_DISP_WIRE_YUV420) * 10u == 928120u &&
        RkgDispCalcWireY420PhyRateKhz(148500u, 10u) == 928125u,
        "10 bit 4:2:0: the query's char*10 is 928120 khz, the pll table entry is 928125 (truncation order)");
}

// =====================================================================================================================
// DSP-HDR-WIRE wire format：目标模式的线路格式位
// =====================================================================================================================
// 规则：RGB 8 位恒报、10 位取 DSP-CLR 的策略；YCbCr 4:4:4 报 8/10 位、4:2:2 报 8/10/12 位、4:2:0 报 8/10/12 位，
// 各按 EDID 的 YCbCr 位、4:2:0 能力图与链路上限；开关 WireFormat 0 两种都报、1 只报 4:4:4、2 只报 4:2:2、
// 3 只报 4:2:0（测试用）。4:2:0 的位只在开关 SetTimings 非 0 时报；只支持 4:2:0 的模式（Y420VDB）只报 4:2:0 一组。
// 真实输入是 Pixio、第一个口的 Linkr 与 SAMZHE 三份板上 EDID 现场解析出的能力与模式；
// 像素时钟取
// Pixio 的 1080p60（148 500 kHz）与 4K60（594 000 kHz）、Linkr 的 1080p60；Linkr 没有 4K60。构造输入只补真实
// EDID 覆盖不到的边界：两种 YCbCr 都声明、链路上限恰好卡住 12 位 4:2:2、能力结构为空、Y420CMDB 的位图长度为 0。
#define EDID_VIC_BIT(Map, Vic) (((Map)[(Vic) >> 3] >> ((Vic) & 7u)) & 1u)

// 把一块 EDID 的体积分和补到校验和字节；一次一块，重复调用结果相同。
static void
TestEdidFixBlock (uint8_t *Block)
{
  uint32_t Sum = 0u;
  uint32_t i;

  for (i = 0u; i < 127u; i++) {
    Sum += Block[i];
  }
  Block[127] = (uint8_t)(0u - Sum);
}

void
TestWireFormat (void)
{
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_LIMITS Lim420;
  RKG_DISP_EDID_INFO   Pk;            // Pixio PX27U Wave（真实 EDID）
  RKG_DISP_EDID_INFO   Lk;             // 第一个口的 Linkr 采集端（真实 EDID）
  RKG_DISP_EDID_INFO   Sam;            // SAMZHE（真实 EDID，Y420VDB 里有 4K50/60）
  RKG_DISP_EDID_INFO   Both;           // 构造：两种 YCbCr 都声明
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  uint8_t              Buf[384];
  uint32_t             N = 0u;
  uint32_t             i;
  uint32_t             W;
  int                  Pixio1080 = 0;
  int                  Pixio4k = 0;
  int                  Linkr4k = 0;
  int                  Linkr1080 = 0;
  int                  Sam4k60 = 0;

  Section("DSP-HDR-WIRE wire format");

  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  Lim420 = Lim;
  Lim420.Y420 = 1u;

  // ---- 真实 EDID：能力与模式表（4K60 的像素时钟 594 000 kHz） ----
  memset(&Pk, 0, sizeof(Pk));
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK && Pk.CtaYcbcr422 == 1u && Pk.CtaYcbcr444 == 1u && Pk.LinkMaxKhz == 600000u &&
        EDID_VIC_BIT(Pk.Y420CmdbVic, 16u) == 1u && EDID_VIC_BIT(Pk.Y420CmdbVic, 31u) == 1u &&
        EDID_VIC_BIT(Pk.Y420CmdbVic, 96u) == 0u && EDID_VIC_BIT(Pk.Y420VdbVic, 16u) == 0u &&
        Pk.HfDc30Bit420 == 1u && Pk.HfDc36Bit420 == 1u && Pk.HfDc48Bit420 == 1u,
        "pixio real edid: ycbcr 444/422 declared, y420cmdb {16,31}, no y420vdb, dc 420 10/12/16, link 600000 khz (%u mode(s))",
        N);
  for (i = 0u; i < N; i++) {
    if (Modes[i].HDisplay == 1920u && Modes[i].VDisplay == 1080u && Modes[i].ClockKhz == 148500u) {
      Pixio1080 = 1;
    }
    if (Modes[i].HDisplay == 3840u && Modes[i].VDisplay == 2160u && Modes[i].ClockKhz == 594000u) {
      Pixio4k = 1;
    }
  }
  Check(Pixio1080 == 1 && Pixio4k == 1, "pixio mode table: 1080p60 and 4k60 are both in it");

  memset(&Lk, 0, sizeof(Lk));
  Check(RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Lk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK && Lk.LinkMaxKhz == 340000u,
        "linkr real edid: link max 340000 khz (%u mode(s))", N);
  for (i = 0u; i < N; i++) {
    if (Modes[i].HDisplay == 3840u && Modes[i].VDisplay == 2160u) {
      Linkr4k = 1;
    }
    if (Modes[i].HDisplay == 1920u && Modes[i].VDisplay == 1080u && Modes[i].ClockKhz == 148500u) {
      Linkr1080 = 1;
    }
  }
  Check(Linkr1080 == 1 && Linkr4k == 0, "linkr mode table: 1080p60 is in it, no 4k60 (its edid has none)");
  Check(EDID_VIC_BIT(Lk.Y420CmdbVic, 16u) == 0u && Lk.Y420VdbVic[0] == 0u && Lk.Y420VdbVic[15] == 0u &&
        Lk.HfDc30Bit420 == 0u && Lk.HfDc36Bit420 == 0u,
        "linkr real edid: no y420cmdb, no y420vdb, no 4:2:0 deep color");

  // ---- Pixio 1080p60：RGB 8 位恒报；开关 DeepColor 1 时 RGB 多报 10 位；4:4:4 报 8/10 位、4:2:2 报 8/10/12 位 ----
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu && (W & 3u) == 0u,
        "pixio 1080p60, deep color 0, auto: rgb 8, yuv444 8/10, yuv422 8/10/12, preference left 0 (0x%08x)", W);
  W = RkgDispCalcWireFormat(1u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "pixio 1080p60, deep color 1: rgb 8/10, yuv444 8/10, yuv422 8/10/12 (0x%08x)", W);
  // 开关 DeepColor 为 0 时报给系统的位（RkgDispVidpnWireFormat 经 RkgDispCalcWireDeepColorCap 截位）：RGB、4:4:4 与
  // 4:2:0 只留 8 位，4:2:2 一组原样。开发板实测 DeepColor 0、Pixio 1080p60 打开 HDR 时系统选了 `yuv444 10-bit`（截位前
  // 4:4:4 报 8/10 位）；把 4:2:2 也截成 8 位时没有一档 10 位以上，系统报 hdrSupported=0、打开 HDR 回 50。
  // 开关为 1 时原样返回，Preference 两位不动。
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x06u,
        "pixio 1080p60 vic 16, deep color 0 before the cap: yuv444 8/10 and yuv420 8/10 (0x%08x)", W);
  W = RkgDispCalcWireDeepColorCap(0u, W);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x02u && (W & 3u) == 0u && W == 0x00238208u,
        "pixio 1080p60 vic 16, deep color 0 cap: rgb 8, yuv444 8, yuv422 8/10/12 (same 24-bit tmds format), "
        "yuv420 8 (0x%08x)", W);
  W = RkgDispCalcWireFormat(1u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 16u, 1u);
  Check(RkgDispCalcWireDeepColorCap(1u, W) == W && RkgDispCalcWireDeepColorCap(0u, W | 1u) == 0x00238209u,
        "deep color 1 cap keeps 0x%08x; deep color 0 cap keeps the 8-bit flags, the yuv422 group and the preference bits",
        W);
  // 4:2:2 的 10/12 位不提高码率：PHY 码率与 PHY 位深与 8 位相同，截位留它不破坏"线路保持 8 位码率"。
  Check(RkgDispCalcWirePhyRateKhz(148500u, 12u, RKG_DISP_WIRE_YUV422) ==
            RkgDispCalcWirePhyRateKhz(148500u, 8u, RKG_DISP_WIRE_RGB) &&
        RkgDispCalcWirePhyBpc(RKG_DISP_WIRE_YUV422, 12u) == 8u,
        "yuv422 12 bit at 1080p60: phy rate %u khz and phy bpc 8, the same as rgb 8 bit",
        RkgDispCalcWirePhyRateKhz(148500u, 12u, RKG_DISP_WIRE_YUV422));

  // ---- Pixio 4K60：RGB 只有 8 位（10 位码率超上限）；4:4:4 只有 8 位；4:2:2 有 8/10/12 位 ----
  W = RkgDispCalcWireFormat(1u, 0u, RKG_DISP_PORT1, &Pk, 594000u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "pixio 4k60, deep color 1: rgb 8 only, yuv444 8 only, yuv422 8/10/12 (12-bit 4:2:2 = 594000 khz) (0x%08x)", W);
  // DeepColor 0 截位后的 1080p60 与这一组的 RGB、4:4:4、4:2:2 相同：开发板实测 wb-hdr4k（缺省档 4K60）这一组下
  // 系统认 HDR 并选 `rgb 8-bit cs 12`。
  Check((RkgDispCalcWireDeepColorCap(0u, RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT0, &Pk, 148500u, 16u, 1u)) &
         0x000FFFFCu) == (W & 0x000FFFFCu),
        "pixio 1080p60 deep color 0 cap: the rgb, yuv444 and yuv422 groups equal the 4k60 deep color 1 ones (0x%08x)",
        W & 0x000FFFFCu);

  // ---- 开关 WireFormat：凡报告所选编码的模式只留所选的一组（RGB、其余 YCbCr 与 4:2:0 全部置 0），
  //      没有所选编码的模式照旧报 RGB；0 与上面自动的位逐项相同。五个组逐位核对（Intensity 恒 0）。
  //      Pixio 1080p60（VIC 16，SetTimings 1：另报 4:2:0）：
  W = RkgDispCalcWireFormat(0u, 1u, RKG_DISP_PORT1, &Pk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u &&
        ((W >> 26) & 0x3Fu) == 0u && (W & 3u) == 0u,
        "pixio 1080p60, switch 1: yuv444 8/10 only, rgb/yuv422/yuv420/intensity/preference all 0 (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 2u, RKG_DISP_PORT1, &Pk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "pixio 1080p60, switch 2: yuv422 8/10/12 only (0x%08x)", W);
  // Pixio 4K60（VIC 97 不在 Y420CMDB 里，没有 4:2:0）：开关 0 与 3 照旧报 RGB 8 位；
  // 开关 1 报 4:4:4 8 位（10 位的字符率超上限），开关 2 报 4:2:2 8/10/12 位。
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 594000u, 97u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "pixio 4k60, switch 0: rgb 8, yuv444 8, yuv422 8/10/12, no yuv420 (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 1u, RKG_DISP_PORT1, &Pk, 594000u, 97u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x00u,
        "pixio 4k60, switch 1: yuv444 8 only (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 2u, RKG_DISP_PORT1, &Pk, 594000u, 97u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "pixio 4k60, switch 2: yuv422 8/10/12 only (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 3u, RKG_DISP_PORT1, &Pk, 594000u, 97u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "pixio 4k60, switch 3: no yuv420 (vic 97 not in y420cmdb), rgb 8 as the fallback (0x%08x)", W);
  // Linkr 1080p60（VIC 16）：开关 0 与自动相同；开关 1、2 各只留所选的一组；开关 3 没有 4:2:0，照旧报 RGB。
  // Linkr 的 VSDB 没有 DC_Y444 与 DC_30BIT：4:4:4 只报 8 位（厂商的 YUV444_10BIT 要 ycbcr444 的 DC_30）。
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Lk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "linkr 1080p60, switch 0: rgb 8, yuv444 8 (no dc_y444), yuv422 8/10/12, no yuv420 (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 1u, RKG_DISP_PORT1, &Lk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "linkr 1080p60, switch 1: yuv444 8 only (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 2u, RKG_DISP_PORT1, &Lk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "linkr 1080p60, switch 2: yuv422 8/10/12 only (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 3u, RKG_DISP_PORT1, &Lk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "linkr 1080p60, switch 3: no 4:2:0 capability, rgb 8 only as before (0x%08x)", W);
  // Linkr 的 EDID 没有 4K60 这条模式；按 4K60 的像素时钟 594 000 kHz 输入：RGB 8 位之外各组码率都超过
  // 链路上限 340 MHz，四个开关取值都没有所选编码，全部照旧只报 RGB 8 位。
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Lk, 594000u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "linkr 594000 khz, switch 0: rgb 8 only, all ycbcr char rates exceed the 340 mhz link max (0x%08x)", W);
  Check(RkgDispCalcWireFormat(0u, 1u, RKG_DISP_PORT1, &Lk, 594000u, 16u, 1u) == W &&
        RkgDispCalcWireFormat(0u, 2u, RKG_DISP_PORT1, &Lk, 594000u, 16u, 1u) == W &&
        RkgDispCalcWireFormat(0u, 3u, RKG_DISP_PORT1, &Lk, 594000u, 16u, 1u) == W,
        "linkr 594000 khz, switch 1/2/3: no selected encoding anywhere, rgb 8 only in all four values (0x%08x)", W);
  // 上面逐位核对的补充断言：四个开关取值 × 两份 EDID × 两条模式（Linkr 的模式表里没有 4K60，按 4K60 的
  // 像素时钟输入）的每个组合里 Preference（[1:0]）与 Intensity（[31:26]）两组恒为 0——驱动从不报强度编码，
  // Preference 在线路格式接口里由系统置 0，模式集接口的偏好不在这四个组里。
  {
    const RKG_DISP_EDID_INFO *Infos[4] = { &Pk, &Pk, &Lk, &Lk };
    const uint32_t Khzs[4] = { 148500u, 594000u, 148500u, 594000u };
    const uint32_t Vics[4] = { 16u, 97u, 16u, 16u };
    uint32_t sw;

    for (sw = 0u; sw < 4u; sw++) {
      for (i = 0u; i < 4u; i++) {
        W = RkgDispCalcWireFormat(0u, sw, RKG_DISP_PORT1, Infos[i], Khzs[i], Vics[i], 1u);
        Check((W & 0x3u) == 0u && ((W >> 26) & 0x3Fu) == 0u,
              "switch %u, edid %u at %u khz vic %u: preference and intensity groups are 0 (0x%08x)",
              sw, i, Khzs[i], Vics[i], W);
      }
    }
  }

  // ---- 字符率：4:2:0 每两个像素共用两个色度分量，是 RGB 同位深时的一半 ----
  Check(RkgDispCalcWireCharKhz(148500u, 8u, RKG_DISP_WIRE_RGB) == 148500u &&
        RkgDispCalcWireCharKhz(148500u, 8u, RKG_DISP_WIRE_YUV420) == 74250u &&
        RkgDispCalcWireCharKhz(148500u, 10u, RKG_DISP_WIRE_YUV420) == 92812u &&
        RkgDispCalcWireCharKhz(148500u, 12u, RKG_DISP_WIRE_YUV420) == 111375u &&
        RkgDispCalcWireCharKhz(594000u, 8u, RKG_DISP_WIRE_YUV420) == 297000u &&
        RkgDispCalcWireCharKhz(594000u, 10u, RKG_DISP_WIRE_YUV420) == 371250u &&
        RkgDispCalcWireCharKhz(594000u, 12u, RKG_DISP_WIRE_YUV420) == 445500u &&
        RkgDispCalcWireCharKhz(594000u, 12u, RKG_DISP_WIRE_YUV422) == 594000u,
        "char rate: 4:2:0 8/10/12 bit at 1080p60 = 74250/92812/111375, at 4k60 = 297000/371250/445500; "
        "rgb 8 bit = 148500 and 12-bit 4:2:2 = 594000");

  // ---- Pixio 1080p60（VIC 16）与 1080p50（VIC 31）在 Y420CMDB 里：SetTimings 1 时另报 4:2:0 8/10 位 ----
  //      （12 位不报：PHY 位深只配 8 或 10，厂商的能力表也只有 YUV420_8BIT 与 YUV420_10BIT）
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x06u,
        "pixio 1080p60 vic 16, set timings 1: rgb 8, yuv444 8/10, yuv422 8/10/12, yuv420 8/10 (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 31u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x06u,
        "pixio 1080p50 vic 31, set timings 1: yuv420 8/10 (0x%08x)", W);
  // Pixio 的 4K60（VIC 97）不在 Y420CMDB 里：即使开关 SetTimings 为 1 也不报 4:2:0。
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 594000u, 97u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "pixio 4k60 vic 97 is not in y420cmdb: no yuv420 bit even with set timings 1 (0x%08x)", W);
  // 开关 SetTimings 为 0：旧入口只能出 RGB，4:2:0 的位一律不报。
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 16u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0u,
        "pixio 1080p60 vic 16, set timings 0: no yuv420 bit (0x%08x)", W);
  // 开关 WireFormat = 3：能报 4:2:0 的模式只留 4:2:0 一组（4K60 一项在上一段"开关 WireFormat"里核对）。
  W = RkgDispCalcWireFormat(0u, 3u, RKG_DISP_PORT1, &Pk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x06u,
        "pixio 1080p60 vic 16, switch 3: yuv420 8/10 only (0x%08x)", W);

  // ---- SAMZHE：Y420VDB {96, 97} 的 4K50/60 只在 SetTimings 1 时收进模式表；只报 4:2:0 8 位 ----
  memset(&Sam, 0, sizeof(Sam));
  Check(RkgDispEdidParseEx(kEdidSamzhe, sizeof(kEdidSamzhe), &Lim, &Sam, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK && Sam.LinkMaxKhz == 300000u &&
        Sam.LinkWhy == RKG_DISP_EDID_LINK_WHY_VSDB && EDID_VIC_BIT(Sam.Y420VdbVic, 96u) == 1u &&
        EDID_VIC_BIT(Sam.Y420VdbVic, 97u) == 1u,
        "samzhe real edid, set timings 0: y420vdb {96,97}, link 300000 khz from vsdb");
  for (i = 0u; i < N; i++) {
    Check(Modes[i].ClockKhz != 594000u, "samzhe, set timings 0: no 4k50/60 in the mode table");
  }
  Check(RkgDispEdidParseEx(kEdidSamzhe, sizeof(kEdidSamzhe), &Lim420, &Sam, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK && N == 17u,
        "samzhe real edid, set timings 1: 4k50/60 are collected (17 modes)");
  for (i = 0u; i < N; i++) {
    if (Modes[i].Vic == 96u || Modes[i].Vic == 97u) {
      Sam4k60 = 1;
    }
  }
  Check(Sam4k60 == 1 && Sam.LinkMaxKhz == 300000u && Sam.LinkWhy == RKG_DISP_EDID_LINK_WHY_VSDB,
        "samzhe, set timings 1: vic 96/97 in the table, link max stays 300000 khz (4:2:0 char rate fits)");
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Sam, 594000u, 96u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x02u,
        "samzhe 4k50 vic 96, set timings 1: yuv420 8 only, no rgb/444/422 (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Sam, 594000u, 96u, 0u);
  Check(W == 0u, "samzhe 4k50 vic 96, set timings 0: no encoding reported (defensive) (0x%08x)", W);

  // ---- Linkr（第一个口的真 Linkr）：没有 4:2:0 能力，开关为 1 时也不报 4:2:0 ----
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Lk, 148500u, 16u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "linkr 1080p60 vic 16, set timings 1: no yuv420 bit (0x%08x)", W);

  // ---- 构造：Y420CMDB 的位图长度为 0（按标准表示视频数据块里所有 SVD 都支持 4:2:0）----
  // Pixio 的 Y420CMDB 在块 1 的 177 起：数据块头是 2 字节（标签 7、载荷 1，只有扩展标签）。
  // d = 0x3F，后面的字节被当成数据块头时马上越过 d，扫描在这里停下；DTD 仍从 d 起，模式表不受影响。
  memcpy(Buf, kEdidPixio, sizeof(Buf));
  Buf[177] = 0xE1u;
  Buf[178] = 0x0Fu;
  TestEdidFixBlock(Buf + 128);
  memset(&Pk, 0, sizeof(Pk));
  Check(RkgDispEdidParseEx(Buf, sizeof(Buf), &Lim420, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK && EDID_VIC_BIT(Pk.Y420CmdbVic, 1u) == 1u &&
        EDID_VIC_BIT(Pk.Y420CmdbVic, 4u) == 1u && EDID_VIC_BIT(Pk.Y420CmdbVic, 16u) == 1u &&
        EDID_VIC_BIT(Pk.Y420CmdbVic, 63u) == 1u && EDID_VIC_BIT(Pk.Y420CmdbVic, 97u) == 1u &&
        EDID_VIC_BIT(Pk.Y420CmdbVic, 118u) == 1u,
        "empty y420cmdb bitmap: every svd in the video data block also supports 4:2:0 (%u mode(s))", N);
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 594000u, 97u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == 0x06u,
        "empty y420cmdb bitmap: 4k60 vic 97 gets yuv420 8/10 (0x%08x)", W);

  // ---- Linkr 1080p60：CTA 头声明 444/422，不支持深色，链路上限 340 MHz ----
  W = RkgDispCalcWireFormat(1u, 0u, RKG_DISP_PORT1, &Lk, 148500u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "linkr 1080p60, deep color 1: rgb 8 only (no dc_30bit), yuv444 8 (no dc_y444), yuv422 8/10/12 (0x%08x)", W);

  // ---- 构造：两种 YCbCr 都声明，三个开关取值各一遍（1080p60 与 4K60） ----
  memset(&Both, 0, sizeof(Both));
  Both.HasCta = 1u;
  Both.CtaYcbcr444 = 1u;
  Both.CtaYcbcr422 = 1u;
  Both.LinkMaxKhz = 600000u;
  Both.VsdbDc30Bit = 1u;
  Both.VsdbDcY444 = 1u;
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Both, 148500u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "both encodings, 1080p60, switch 0: rgb 8, yuv444 8/10, yuv422 8/10/12 (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 1u, RKG_DISP_PORT1, &Both, 148500u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x06u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x00u,
        "both encodings, 1080p60, switch 1: yuv444 8/10 only, rgb and yuv422 zeroed (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 2u, RKG_DISP_PORT1, &Both, 148500u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "both encodings, 1080p60, switch 2: yuv422 8/10/12 only, rgb and yuv444 zeroed (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Both, 594000u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "both encodings, 4k60: yuv444 8 only (10-bit 742500 > link max), yuv422 8/10/12 (0x%08x)", W);
  W = RkgDispCalcWireFormat(0u, 1u, RKG_DISP_PORT1, &Both, 594000u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x00u,
        "both encodings, 4k60, switch 1: yuv444 8 only, rgb zeroed (0x%08x)", W);

  // ---- 链路上限 495 000 kHz 而 4K60：4:2:2 的字符率在每个位深都是像素时钟 594 000，一档都放不下 ----
  Both.LinkMaxKhz = 495000u;
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Both, 594000u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x00u,
        "link max 495000 at 4k60: yuv444 none and yuv422 none (594000 at every 4:2:2 depth) (0x%08x)", W);
  // 链路上限 594 000 kHz：4:2:2 的 8/10/12 位一起报（同一个字符率）
  Both.LinkMaxKhz = 594000u;
  W = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Both, 594000u, 0u, 0u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "link max 594000 at 4k60: yuv422 8/10/12 together (0x%08x)", W);

  // ---- 没有 EDID：只报 RGB 8 位，三个开关取值都一样 ----
  Check(RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, NULL, 148500u, 0u, 0u) == 0x08u &&
        RkgDispCalcWireFormat(1u, 1u, RKG_DISP_PORT1, NULL, 148500u, 0u, 0u) == 0x08u &&
        RkgDispCalcWireFormat(1u, 2u, RKG_DISP_PORT1, NULL, 148500u, 0u, 0u) == 0x08u,
        "no edid: rgb 8 (0x08) for all three switch values, no ycbcr bit even with deep color 1");
}

void
TestGammaLut (void)
{
  RKG_DISP_GAMMA_PLAN Plan;
  uint32_t            Old;
  uint32_t            New;
  uint32_t            R;

  Section("DSP-CLR-LUT gamma LUT");

  // 打包：全 0、全 0x3FF、三通道不同值；超过 10 位的部分截掉。
  Check(RkgDispCalcGammaPack(0u, 0u, 0u) == 0x00000000u, "pack 0/0/0 -> 0x00000000");
  Check(RkgDispCalcGammaPack(0x3FFu, 0x3FFu, 0x3FFu) == 0x3FFFFFFFu, "pack 0x3ff/0x3ff/0x3ff -> 0x3fffffff");
  Check(RkgDispCalcGammaPack(0x001u, 0x002u, 0x003u) == 0x00300801u, "pack 0x001/0x002/0x003 -> 0x00300801");
  Check(RkgDispCalcGammaPack(0x155u, 0x2AAu, 0x3FFu) == 0x3FFAA955u, "pack 0x155/0x2aa/0x3ff -> 0x3ffaa955");
  Check(RkgDispCalcGammaPack(0x7FFu, 0x401u, 0x402u) == 0x002007FFu, "pack masks each channel to 10 bits");

  // 端口 0：VP2，LUT_PORT_SEL [13:12] = 2；DSP_CTRL 只给 bit28 与 bit22。
  R = RkgDispCalcGammaPlan(RKG_DISP_PORT0, 1u, &Plan);
  Check(R == RKG_DISP_GAMMA_OK && Plan.Vp == 2u && Plan.LutPortSel == 2u &&
        Plan.LutPortSelMask == RKG_DISP_VOP2_LUT_PORT_SEL_MASK &&
        Plan.DspCtrlEn == RKG_DISP_VOP2_VP_DSP_LUT_EN &&
        Plan.DspCtrlUpdate == RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE,
        "port 0: plan ok, vp2, lut_port_sel [13:12] = 2, dsp_ctrl bit28/bit22");

  // 端口 1：VP1，LUT_PORT_SEL [13:12] = 1。
  R = RkgDispCalcGammaPlan(RKG_DISP_PORT1, 1u, &Plan);
  Check(R == RKG_DISP_GAMMA_OK && Plan.Vp == 1u && Plan.LutPortSel == 1u,
        "port 1: plan ok, vp1, lut_port_sel [13:12] = 1");

  // 选端口只改 [13:12]：直接调执行层用的纯函数，不在测试里重算读改写表达式。
  Old = 0xF1234ABCu;
  New = RkgDispCalcGammaSel(Old, &Plan);
  Check((New & ~RKG_DISP_VOP2_LUT_PORT_SEL_MASK) == (Old & ~RKG_DISP_VOP2_LUT_PORT_SEL_MASK) &&
        ((New >> RKG_DISP_VOP2_LUT_PORT_SEL_SHIFT) & 3u) == 1u,
        "port 1: lut_port_sel read-modify-write keeps the other bits (0xf1234abc -> 0x%08x)", New);
  Check(RkgDispCalcGammaSel(Old, NULL) == Old, "null plan: lut_port_sel unchanged");

  // 复制时两个口各用自己的 VP，计划与扩展、单路径相同：同一个源的两个目标各装自己那一份表。
  R = RkgDispCalcGammaPlan(RKG_DISP_PORT0, 1u, &Plan);
  Check(R == RKG_DISP_GAMMA_OK && Plan.Vp == 2u && Plan.LutPortSel == 2u,
        "clone: port 0 plans vp2 for its target");
  R = RkgDispCalcGammaPlan(RKG_DISP_PORT1, 1u, &Plan);
  Check(R == RKG_DISP_GAMMA_OK && Plan.Vp == 1u && Plan.LutPortSel == 1u,
        "clone: port 1 plans vp1 for its own target (no standby plan any more)");

  // 越界端口与不可用端口：明确的返回值，输出清空。
  R = RkgDispCalcGammaPlan(RKG_DISP_PORT_COUNT, 1u, &Plan);
  Check(R == RKG_DISP_GAMMA_BAD_PORT && Plan.Vp == 0u && Plan.LutPortSel == 0u,
        "port 2: plan rejected with port-out-of-range, out cleared");
  R = RkgDispCalcGammaPlan(RKG_DISP_PORT1, 0u, &Plan);
  Check(R == RKG_DISP_GAMMA_PORT_OFF && Plan.Vp == 0u && Plan.LutPortSel == 0u,
        "port 1 not in the port mask: plan rejected, out cleared");
  R = RkgDispCalcGammaPlan(RKG_DISP_PORT0, 1u, NULL);
  Check(R == RKG_DISP_GAMMA_BAD_ARG, "null plan output: bad argument");

  Check(strcmp(RkgDispCalcGammaResultName(RKG_DISP_GAMMA_OK), "installed") == 0 &&
        strcmp(RkgDispCalcGammaResultName(RKG_DISP_GAMMA_DSP_READBACK),
               "DSP_CTRL readback changed other bits") == 0 &&
        strcmp(RkgDispCalcGammaResultName(0xFEu), "unknown") == 0,
        "result names: 0 installed, 10 readback, other unknown");
}

// D56：提交后的 DSP_CTRL 判定与失败日志。两组开表位输入取自板上原值，失败日志与执行层共用格式宏。
void
TestGammaDspReadback (void)
{
  const uint32_t Before  = 0x0000000Fu;
  const uint32_t Written = Before | RKG_DISP_VOP2_VP_DSP_LUT_EN | RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE;
  const uint32_t Missing = RKG_DISP_GAMMA_DSP_CHECK_ENABLE_MISSING;
  const uint32_t Other   = RKG_DISP_GAMMA_DSP_CHECK_OTHER_CHANGED;
  char           Log[256];

  Section("DSP-CLR-LUT gamma DSP readback");

  // 板上成功行：写前 0x0000000f，提交后 0x1000000f；bit22 已自清，bit28 留下。
  Check(RkgDispCalcGammaDspCheck(Before, 0x1000000Fu) == RKG_DISP_GAMMA_DSP_CHECK_OK,
        "board success: bit28 remains after CFG_DONE; bit22 may self clear");
  Check(RkgDispCalcGammaDspCheck(Before, Written) == RKG_DISP_GAMMA_DSP_CHECK_OK,
        "bit28 and bit22 both remain: readback succeeds");

  // 板上失败行：第二笔若采用提交前的旧读数，最终仍是 0x0000000f，必须判失败。
  Check(RkgDispCalcGammaDspCheck(Before, 0x0000000Fu) == Missing,
        "board failure: bit28 missing is an install failure, not installed");
  Check(RkgDispCalcGammaDspCheck(Before, 0x10000007u) == Other &&
        RkgDispCalcGammaDspCheck(Before, 0x00000007u) == (Other | Missing),
        "other-bit changes are reported with and without a missing bit28");

  // 首次装表（写前表关着）提交超时：读回仍是旧生效值 0x0000000f（bit28 为 0）。先看提交，走超时分支，不判成
  // "bit28 没留下"；回滚值取写前的影子值清 bit28/bit22，不取提交前的读数——读数换成别的值，回滚值也不变。
  {
    uint32_t Restore = 0xFFFFFFFFu;

    Check(RkgDispCalcGammaCommit(0u, Before, 0x0000000Fu, &Restore) == RKG_DISP_GAMMA_COMMIT_TIMEOUT &&
              Restore == 0x0000000Fu,
          "first install, cfg_done timeout: the timeout branch (not the bit28 readback branch), roll back to the "
          "shadow 0x%08x", Restore);
    Restore = 0xFFFFFFFFu;
    Check(RkgDispCalcGammaCommit(0u, Before, 0x00000007u, &Restore) == RKG_DISP_GAMMA_COMMIT_TIMEOUT &&
              Restore == 0x0000000Fu,
          "timeout: the rollback value comes from the shadow, not from the pre-commit readback 0x00000007");
    // 换表时写前表开着（bit28 1）：超时只清 bit22，bit28 保留，正在用的旧表继续生效。
    Restore = 0u;
    Check(RkgDispCalcGammaCommit(0u, 0x1000000Fu, 0x1000000Fu, &Restore) == RKG_DISP_GAMMA_COMMIT_TIMEOUT &&
              Restore == 0x1000000Fu,
          "replacing an installed table, timeout: roll back to 0x%08x (bit22 cleared, bit28 kept)", Restore);
    Check(RkgDispCalcGammaCommit(1u, Before, 0x1000000Fu, &Restore) == RKG_DISP_GAMMA_COMMIT_OK &&
              RkgDispCalcGammaCommit(1u, Before, 0x0000000Fu, &Restore) == RKG_DISP_GAMMA_COMMIT_READBACK &&
              RkgDispCalcGammaCommit(1u, Before, 0x10000007u, &Restore) == RKG_DISP_GAMMA_COMMIT_READBACK &&
              Restore == 0x0000000Fu,
          "committed: board success 0x1000000f is ok; bit28 missing or other bits changed is a readback failure, "
          "rolled back to 0x0000000f");
    Check(RkgDispCalcGammaCommit(0u, Before, 0u, NULL) == RKG_DISP_GAMMA_COMMIT_TIMEOUT,
          "a null rollback pointer is allowed");
  }
  // 期望状态：系统斜坡优先；没有斜坡而按有限范围输出时装恒等表；两样都没有时关表。
  Check(RkgDispCalcGammaWant(1u, 0u) == RKG_DISP_GAMMA_WANT_USER &&
            RkgDispCalcGammaWant(1u, 1u) == RKG_DISP_GAMMA_WANT_USER &&
            RkgDispCalcGammaWant(0u, 1u) == RKG_DISP_GAMMA_WANT_IDENTITY &&
            RkgDispCalcGammaWant(0u, 0u) == RKG_DISP_GAMMA_WANT_OFF &&
            RkgDispCalcGammaWant(7u, 0u) == RKG_DISP_GAMMA_WANT_USER,
        "gamma want: the system ramp first, the identity ramp under range compression, otherwise off");
  Check(strcmp(RkgDispCalcGammaWantName(RKG_DISP_GAMMA_WANT_OFF), "table off") == 0 &&
            strcmp(RkgDispCalcGammaWantName(RKG_DISP_GAMMA_WANT_IDENTITY),
                   "the identity ramp for range compression") == 0 &&
            strcmp(RkgDispCalcGammaWantName(9u), "unknown") == 0,
        "gamma want names");

  snprintf(Log, sizeof(Log), RKG_DISP_GAMMA_ENABLE_FAIL_LOG, 0u, 2u, Before, Written, 0x0000000Fu);
  Check(strcmp(Log, "gamma enable readback failed on port 0 (vp2): dsp_ctrl before 0x0000000f, "
                    "wrote 0x1040000f, readback 0x0000000f; bit28 is 0, install failed") == 0,
        "failure log carries the before, second-write and post-CFG_DONE readback values");
}

// 一份端口状态。参数顺序与结构体字段一致。
static RKG_DISP_GAMMA_STATE
D52State (uint32_t On, uint32_t Installed, uint32_t Standby, uint32_t Usable, uint32_t Pending)
{
  RKG_DISP_GAMMA_STATE S;

  S.On = On;
  S.Installed = Installed;
  S.Standby = Standby;
  S.Usable = Usable;
  S.Pending = Pending;
  return S;
}

// 判定一次，核对（处置，原因，KeepWant）。回 1 = 三项都对。
static uint32_t
D52Is (uint32_t Event, uint32_t Port, const RKG_DISP_GAMMA_STATE *S, uint32_t Action, uint32_t Why, uint32_t Keep)
{
  RKG_DISP_GAMMA_DECISION D;

  if (RkgDispCalcGammaEvent(Event, Port, S, &D) != RKG_DISP_GAMMA_OK) {
    return 0u;
  }
  return (D.Action == Action && D.Why == Why && D.KeepWant == Keep) ? 1u : 0u;
}

void
TestGammaTiming (void)
{
  RKG_DISP_GAMMA_STATE    S;
  RKG_DISP_GAMMA_DECISION D;
  uint32_t                R;
  uint32_t                E;
  uint32_t                P;
  uint32_t                On;
  uint32_t                Inst;
  uint32_t                Sb;
  uint32_t                Us;
  uint32_t                Pd;
  uint32_t                Bad;
  uint32_t                Seen;

  Section("DSP-CLR-LUT gamma timing");

  // ---- 参数：空指针、越界端口、越界事件；出错时输出清零 ----
  S = D52State(1u, 1u, 0u, 1u, 0u);
  Check(RkgDispCalcGammaEvent(RKG_DISP_GAMMA_EV_STOP, RKG_DISP_PORT0, &S, NULL) == RKG_DISP_GAMMA_BAD_ARG &&
        RkgDispCalcGammaEvent(RKG_DISP_GAMMA_EV_STOP, RKG_DISP_PORT0, NULL, &D) == RKG_DISP_GAMMA_BAD_ARG,
        "null state or output: bad argument");
  D.Action = 9u;
  D.Why = 9u;
  D.KeepWant = 9u;
  R = RkgDispCalcGammaEvent(RKG_DISP_GAMMA_EV_STOP, RKG_DISP_PORT_COUNT, &S, &D);
  Check(R == RKG_DISP_GAMMA_BAD_PORT && D.Action == RKG_DISP_GAMMA_ACT_NONE && D.Why == RKG_DISP_GAMMA_WHY_NONE &&
        D.KeepWant == 0u, "port 2: bad port, output cleared");
  D.Action = 9u;
  R = RkgDispCalcGammaEvent(RKG_DISP_GAMMA_EV_COUNT, RKG_DISP_PORT0, &S, &D);
  Check(R == RKG_DISP_GAMMA_BAD_EVENT && D.Action == RKG_DISP_GAMMA_ACT_NONE && D.Why == RKG_DISP_GAMMA_WHY_NONE,
        "event 9: bad event, output cleared");

  // ---- 第二个口点亮：装过表就装回去，没装过不动，待机延后，只认端口 1 ----
  S = D52State(1u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_LIT, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_INSTALL,
              RKG_DISP_GAMMA_WHY_LIT, 0u), "port 1 lit, table on: reinstall");
  S = D52State(0u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_LIT, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NO_TABLE, 0u), "port 1 lit, no table in use: nothing");
  S = D52State(0u, 1u, 0u, 1u, 1u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_LIT, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_INSTALL,
              RKG_DISP_GAMMA_WHY_LIT, 0u), "port 1 lit with a pending request: reinstall");
  S = D52State(0u, 0u, 0u, 1u, 1u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_LIT, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NO_TABLE, 0u), "port 1 lit with a request but no cached table: nothing");
  S = D52State(1u, 1u, 1u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_LIT, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_DEFER,
              RKG_DISP_GAMMA_WHY_STANDBY, 0u), "port 1 lit but vp1 in standby: deferred");
  S = D52State(1u, 1u, 0u, 0u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_LIT, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NOT_USABLE, 0u), "port 1 not in the port mask: nothing");
  S = D52State(1u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_LIT, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_OTHER_PORT, 0u), "port 1 lit asked about port 0: nothing");

  // ---- 换模式成功：两个口都装回去 ----
  S = D52State(1u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_INSTALL,
              RKG_DISP_GAMMA_WHY_LIT, 0u) &&
        D52Is(RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_INSTALL,
              RKG_DISP_GAMMA_WHY_LIT, 0u),
        "mode switch ok: port 0 (vp2) and port 1 (vp1) reinstall the table in use");
  S = D52State(0u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NO_TABLE, 0u), "mode switch ok, table off (default ramp): nothing");
  S = D52State(1u, 1u, 1u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_DEFER,
              RKG_DISP_GAMMA_WHY_STANDBY, 0u), "mode switch ok on a port still in standby: deferred");
  S = D52State(1u, 0u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NO_TABLE, 0u), "table wanted but no cached table: nothing");
  S = D52State(1u, 1u, 0u, 0u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NOT_USABLE, 0u), "gamma window not mapped: nothing");

  // ---- 整组写回的三种 × 表开着 / 关着：换模式失败、10 秒重写回各写回前值，停止设备关表 ----
  for (E = RKG_DISP_GAMMA_EV_MODESET_FAIL; E <= RKG_DISP_GAMMA_EV_RESTORE_RETRY; E++) {
    S = D52State(1u, 1u, 0u, 1u, 0u);
    Check(D52Is(E, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_INSTALL, RKG_DISP_GAMMA_WHY_RESTORE, 0u),
          "%s: port 0 table on -> reinstall (the write back put dsp_ctrl back to the snapshot)",
          RkgDispCalcGammaEventName(E));
    S = D52State(0u, 1u, 0u, 1u, 0u);
    Check(D52Is(E, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE, RKG_DISP_GAMMA_WHY_ALREADY_OFF, 0u),
          "%s: port 0 table off -> nothing", RkgDispCalcGammaEventName(E));
    S = D52State(1u, 1u, 0u, 1u, 0u);
    Check(D52Is(E, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_NONE, RKG_DISP_GAMMA_WHY_OTHER_PORT, 0u),
          "%s: the write back only writes port 0, port 1 does nothing", RkgDispCalcGammaEventName(E));
  }
  S = D52State(1u, 1u, 1u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_MODESET_FAIL, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_DEFER,
              RKG_DISP_GAMMA_WHY_STANDBY, 0u), "mode switch failed, port 0 still in standby: deferred");
  S = D52State(1u, 0u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_RESTORE_RETRY, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NO_TABLE, 0u), "10 s write back with no cached table: nothing");
  S = D52State(1u, 1u, 0u, 0u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_MODESET_FAIL, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NOT_USABLE, 0u), "mode switch failed with the window unmapped: nothing");

  // ---- 10 秒重写回没提交：在用的表只记请求（延后），口在不在待机都一样；表不用、没缓存、端口 1 都不动 ----
  S = D52State(1u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_DEFER,
              RKG_DISP_GAMMA_WHY_UNCOMMITTED, 0u), "10 s write back not committed, port 0 table on: deferred");
  S = D52State(0u, 1u, 0u, 1u, 1u);
  Check(D52Is(RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_DEFER,
              RKG_DISP_GAMMA_WHY_UNCOMMITTED, 0u), "10 s write back not committed with a pending request: deferred");
  S = D52State(1u, 1u, 1u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_DEFER,
              RKG_DISP_GAMMA_WHY_UNCOMMITTED, 0u), "10 s write back not committed, port 0 in standby: deferred");
  S = D52State(0u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_ALREADY_OFF, 0u), "10 s write back not committed, table not in use: nothing");
  S = D52State(1u, 0u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NO_TABLE, 0u), "10 s write back not committed, no cached table: nothing");
  S = D52State(1u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_OTHER_PORT, 0u), "10 s write back not committed asked about port 1: nothing");

  // ---- 显示器电源恢复：两个口都装回去；口还停在待机时延后 ----
  S = D52State(1u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_POWER_ON, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_INSTALL,
              RKG_DISP_GAMMA_WHY_LIT, 0u) &&
        D52Is(RKG_DISP_GAMMA_EV_POWER_ON, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_INSTALL,
              RKG_DISP_GAMMA_WHY_LIT, 0u),
        "monitor power on: port 0 and port 1 reinstall the table in use");
  S = D52State(1u, 1u, 1u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_POWER_ON, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_DEFER,
              RKG_DISP_GAMMA_WHY_STANDBY, 0u), "monitor power on but the port did not light: deferred");
  S = D52State(0u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_POWER_ON, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NO_TABLE, 0u), "monitor power on with no table in use: nothing");
  S = D52State(1u, 1u, 0u, 0u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_POWER_ON, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_NOT_USABLE, 0u), "monitor power on for a port that is not reported: nothing");

  // ---- 停止设备 × 两口：交回固件之前两个口都关表，待机也按关表处置（执行层记原因） ----
  On = 1u;
  for (P = 0u; P < RKG_DISP_PORT_COUNT; P++) {
    S = D52State(On, 1u, 0u, 1u, 0u);
    Check(D52Is(RKG_DISP_GAMMA_EV_STOP, P, &S, RKG_DISP_GAMMA_ACT_OFF, RKG_DISP_GAMMA_WHY_STOP, 0u),
          "stop device: port %u table on -> table off (%s)", P, RkgDispCalcGammaEventName(RKG_DISP_GAMMA_EV_STOP));
    S = D52State(On, 1u, 1u, 1u, 0u);
    Check(D52Is(RKG_DISP_GAMMA_EV_STOP, P, &S, RKG_DISP_GAMMA_ACT_OFF, RKG_DISP_GAMMA_WHY_STOP, 0u),
          "stop device: port %u table on but in standby -> still told to close (the layer logs the drop)", P);
    S = D52State(0u, 1u, 0u, 1u, 0u);
    Check(D52Is(RKG_DISP_GAMMA_EV_STOP, P, &S, RKG_DISP_GAMMA_ACT_NONE, RKG_DISP_GAMMA_WHY_ALREADY_OFF, 0u),
          "stop device: port %u table already off -> nothing", P);
    S = D52State(1u, 1u, 0u, 0u, 0u);
    Check(D52Is(RKG_DISP_GAMMA_EV_STOP, P, &S, RKG_DISP_GAMMA_ACT_NONE, RKG_DISP_GAMMA_WHY_NOT_USABLE, 0u),
          "stop device: port %u not reported -> nothing", P);
  }
  S = D52State(1u, 1u, 0u, 1u, 1u);
  Check(D52Is(RKG_DISP_GAMMA_EV_STOP, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_OFF, RKG_DISP_GAMMA_WHY_STOP, 0u),
        "stop device clears the pending reinstall (the port is handed back to the firmware)");

  // ---- 第二个口关输出：VP1 进待机之前关表并记着重装请求 ----
  S = D52State(1u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_OFF, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_OFF,
              RKG_DISP_GAMMA_WHY_PORT_OFF, 1u), "port 1 off: table off before vp1 enters standby, reinstall kept");
  S = D52State(1u, 1u, 1u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_OFF, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_DEFER,
              RKG_DISP_GAMMA_WHY_STANDBY, 0u), "port 1 off with vp1 already in standby: deferred");
  S = D52State(0u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_OFF, RKG_DISP_PORT1, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_ALREADY_OFF, 0u), "port 1 off with the table already off: nothing");
  S = D52State(1u, 1u, 0u, 1u, 0u);
  Check(D52Is(RKG_DISP_GAMMA_EV_PORT1_OFF, RKG_DISP_PORT0, &S, RKG_DISP_GAMMA_ACT_NONE,
              RKG_DISP_GAMMA_WHY_OTHER_PORT, 0u), "port 1 off asked about port 0: nothing");

  // ---- 组合表逐项：事件 × 端口 × 八种状态，按不变式核对 ----
  // 不变式：端口不可用一律不动；重装要求表要用（On 或 Pending）、缓存里有表、口不在待机；关表要求表开着；
  // 延后只出现在待机与写回没提交；原因码在表内；输出永远是四种处置之一。
  Bad = 0u;
  Seen = 0u;
  for (E = 0u; E < RKG_DISP_GAMMA_EV_COUNT; E++) {
    for (P = 0u; P < RKG_DISP_PORT_COUNT; P++) {
      for (On = 0u; On < 2u; On++) {
        for (Inst = 0u; Inst < 2u; Inst++) {
          for (Sb = 0u; Sb < 2u; Sb++) {
            for (Us = 0u; Us < 2u; Us++) {
              for (Pd = 0u; Pd < 2u; Pd++) {
                S = D52State(On, Inst, Sb, Us, Pd);
                if (RkgDispCalcGammaEvent(E, P, &S, &D) != RKG_DISP_GAMMA_OK) {
                  Bad++;
                  continue;
                }
                Seen++;
                if (D.Action != RKG_DISP_GAMMA_ACT_NONE && D.Action != RKG_DISP_GAMMA_ACT_INSTALL &&
                    D.Action != RKG_DISP_GAMMA_ACT_OFF && D.Action != RKG_DISP_GAMMA_ACT_DEFER) {
                  Bad++;
                }
                if (D.Why >= RKG_DISP_GAMMA_WHY_COUNT || D.KeepWant > 1u) {
                  Bad++;
                }
                if (Us == 0u && D.Action != RKG_DISP_GAMMA_ACT_NONE) {
                  Bad++;
                }
                if (D.Action == RKG_DISP_GAMMA_ACT_INSTALL &&
                    (Us == 0u || Sb != 0u || Inst == 0u || (On == 0u && Pd == 0u))) {
                  Bad++;
                }
                if (D.Action == RKG_DISP_GAMMA_ACT_OFF && (Us == 0u || On == 0u)) {
                  Bad++;
                }
                if (D.Action == RKG_DISP_GAMMA_ACT_DEFER &&
                    (Us == 0u || (Sb == 0u && E != RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED))) {
                  Bad++;
                }
              }
            }
          }
        }
      }
    }
  }
  Check(Bad == 0u, "all 8 events x 2 ports x 32 states: every row obeys the invariants (rows %u, wrong %u)", Seen, Bad);

  // ---- 英文名：定义过的值都有名字，未定义的回 unknown ----
  Bad = 0u;
  for (E = 0u; E < RKG_DISP_GAMMA_EV_COUNT; E++) {
    if (strcmp(RkgDispCalcGammaEventName(E), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u && strcmp(RkgDispCalcGammaEventName(RKG_DISP_GAMMA_EV_COUNT), "unknown") == 0 &&
        strcmp(RkgDispCalcGammaActionName(RKG_DISP_GAMMA_ACT_NONE), "nothing") == 0 &&
        strcmp(RkgDispCalcGammaActionName(RKG_DISP_GAMMA_ACT_INSTALL), "reinstall") == 0 &&
        strcmp(RkgDispCalcGammaActionName(RKG_DISP_GAMMA_ACT_OFF), "table off") == 0 &&
        strcmp(RkgDispCalcGammaActionName(RKG_DISP_GAMMA_ACT_DEFER), "deferred") == 0 &&
        strcmp(RkgDispCalcGammaActionName(9u), "unknown") == 0,
        "names: 8 events, 4 actions, unknown values say unknown (wrong %u)", Bad);
  Bad = 0u;
  for (E = 0u; E < RKG_DISP_GAMMA_WHY_COUNT; E++) {
    if (strcmp(RkgDispCalcGammaWhyName(E), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u && strcmp(RkgDispCalcGammaWhyName(RKG_DISP_GAMMA_WHY_COUNT), "unknown") == 0,
        "names: every reason code has a sentence, the next value says unknown (wrong %u)", Bad);
}

// D53：Gamma 斜坡换算：按类型与 DataSize 判可用与拒因；RGB256x3x16（三个 256 项 USHORT）与 DXGI_1
// （Scale、Offset 与 1025 点曲线，SDK 结构原样）各换算成 1024 项；恒等斜坡与恒等曲线都得到恒等表；蓝通道 0.85；
// 另有 DataSize 不符、空指针与 float 的 NaN、正负无穷、负数、非规格化数位型。

static uint32_t
RampCheck (uint32_t Type, uint64_t DataSize, const void *Data)
{
  return RkgDispCalcGammaRampCheck(Type, DataSize, Data, 0u);
}

// 一项里某个通道的 10 位值。
static uint32_t
D53Channel (uint32_t Entry, uint32_t Shift)
{
  return (Entry >> Shift) & 0x3FFu;
}

// 恒等曲线：Scale 1、Offset 0、第 k 点三个通道都是 k/1024。
static void
D53IdentityDxgi (D3DDDI_GAMMA_RAMP_DXGI_1 *D)
{
  uint32_t K;

  memset(D, 0, sizeof(*D));
  D->Scale.Red = 1.0f;
  D->Scale.Green = 1.0f;
  D->Scale.Blue = 1.0f;
  for (K = 0; K <= 1024u; K++) {
    float V = (float)K / 1024.0f;

    D->GammaCurve[K].Red = V;
    D->GammaCurve[K].Green = V;
    D->GammaCurve[K].Blue = V;
  }
}

// 恒等斜坡：三个通道的第 i 项都是 i × 257（16 位满量程的 0、1/255、…、1）。
static void
D53IdentityRgb256 (D3DDDI_GAMMA_RAMP_RGB256x3x16 *R)
{
  uint32_t I;

  for (I = 0; I < 256u; I++) {
    R->Red[I] = (USHORT)(I * 257u);
    R->Green[I] = (USHORT)(I * 257u);
    R->Blue[I] = (USHORT)(I * 257u);
  }
}

// =====================================================================================================================
// DSP-HDR-CTM default：开关 ColorTransform 没写时按打开工作，注册表写 0 才关
// =====================================================================================================================
// 缺省值只引用 dispout_regs.h 的 RKG_DISP_DEF_COLOR_TRANSFORM（驱动的 RkgDispCreate 读开关时传的同一个常量），经
// RkgDispCalcDisplaySwitch 归一后交两处判定：第一个口的快照项表（RkgDispCalcSnapCtmSet，85 项或 84 项）与类型 4
// 斜坡的可用性（RkgDispCalcGammaRampCheck 的 Matrix 参数）。
// 真实输入：开发板实测关表之后第一个口（VP2）的 3D 表控制寄存器读回 0x00000210（两位使能都是 0）。
// 注册表开关没有"未定"取值：没写、0、1、2 与 0xFFFFFFFF 各输入一遍。
void
TestColorTransformDefault (void)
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
  static uint8_t     Ctm[49204];
  const uint32_t     CtrlOff = RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + 0x10u;   // 第一个口的 3D 表控制寄存器
  RKG_DISP_SNAP_ITEM It;
  uint32_t           On;
  uint32_t           Off;
  uint32_t           Hits;
  uint32_t           i;

  Section("DSP-HDR-CTM default");

  for (i = 0u; i < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); i++) {
    Check(RkgDispCalcDisplaySwitch(RKG_DISP_DEF_COLOR_TRANSFORM, Rows[i].FromRegistry, Rows[i].Value) == Rows[i].Want,
          "ColorTransform %s -> %u", Rows[i].Name, Rows[i].Want);
  }
  On = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_COLOR_TRANSFORM, 0u, 0u);
  Off = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_COLOR_TRANSFORM, 1u, 0u);

  // 没写开关时：项表 87 项，VP2 块 17 项，正向 30 是 3D 表控制寄存器，HDMI 与窗口块后移一位，提交点在写回 74。
  RkgDispCalcSnapCtmSet(On);
  Hits = 0u;
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    if (RkgDispCalcSnapItem(i, &It) == 1u && It.Off == CtrlOff) {
      Hits++;
    }
  }
  Check(RkgDispCalcSnapItemCount() == 87u && RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_VP2) == 17u && Hits == 1u,
        "default: the port 0 snapshot has 87 items, vp2 17, and the 3D LUT control register 0x%03x once (got %u, %u)",
        CtrlOff, (unsigned)RkgDispCalcSnapItemCount(), Hits);
  Check(RkgDispCalcSnapItem(30u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_VP2 && It.Slot == 16u &&
        It.Off == 0xE10u && It.Mask == 0xFFFFFFFFu &&
        RkgDispCalcSnapItem(31u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_HDMI && It.Off == 0x864u,
        "default: forward 30 is vp2 slot 16 at 0xE10 (whole word), forward 31 is the first hdmi item 0x864");
  Check(RkgDispCalcSnapCommitAfter(20u) == 1u && RkgDispCalcSnapCommitAfter(19u) == 0u &&
        RkgDispCalcSnapCommitAfter(74u) == 1u && RkgDispCalcSnapCommitAfter(73u) == 0u &&
        RkgDispCalcSnapItem(87u, &It) == 0u,
        "default: the two commit points are restore 20 and restore 74, index 87 is out of range");
  // 类型 4 斜坡（3×4 矩阵）按同一个开关值判：没写时可用。
  Check(RkgDispCalcGammaRampCheck(RKG_DISP_RAMP_TYPE_MATRIX_3X4, sizeof(Ctm), Ctm, On) == RKG_DISP_RAMP_OK,
        "default: a type 4 ramp of 49204 bytes is usable");

  // 注册表写 0：项表 86 项，没有 3D 表控制寄存器，下标与提交点与没有这一项时相同；类型 4 回不支持。
  RkgDispCalcSnapCtmSet(Off);
  Hits = 0u;
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    if (RkgDispCalcSnapItem(i, &It) == 1u && It.Off == CtrlOff) {
      Hits++;
    }
  }
  Check(RkgDispCalcSnapItemCount() == 86u && RKG_DISP_SNAP_ITEM_COUNT == 86u &&
        RkgDispCalcSnapBlockCount(RKG_DISP_SNAP_BLK_VP2) == 16u && Hits == 0u,
        "registry 0: the port 0 snapshot has 86 items, vp2 16, and no 3D LUT control register (got %u, %u)",
        (unsigned)RkgDispCalcSnapItemCount(), Hits);
  Check(RkgDispCalcSnapItem(30u, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_HDMI && It.Slot == 0u &&
        It.Off == 0x864u && RkgDispCalcSnapCommitAfter(19u) == 1u && RkgDispCalcSnapCommitAfter(20u) == 0u &&
        RkgDispCalcSnapCommitAfter(73u) == 1u && RkgDispCalcSnapCommitAfter(74u) == 0u &&
        RkgDispCalcSnapItem(86u, &It) == 0u,
        "registry 0: forward 30 is the first hdmi item 0x864, the commit points are restore 19 and 73, index 86 is out of range");
  Check(RkgDispCalcGammaRampCheck(RKG_DISP_RAMP_TYPE_MATRIX_3X4, sizeof(Ctm), Ctm, Off) == RKG_DISP_RAMP_UNSUPPORTED,
        "registry 0: a type 4 ramp is rejected as unsupported");
  // 项表的开关是文件级状态：这里已经是 0，其它组按 85 项核对。
}

void
TestGammaRamp (void)
{
  static D3DDDI_GAMMA_RAMP_RGB256x3x16 Ramp;
  static D3DDDI_GAMMA_RAMP_DXGI_1      Dxgi;
  static uint8_t                       Ctm[49204];
  static uint32_t                      Tab[1024];
  static const uint32_t                kFloatBits[9] = {
    0x7FC00000u,   // NaN
    0x7F800000u,   // +无穷
    0xFF800000u,   // -无穷
    0xBF000000u,   // -0.5
    0x80000000u,   // -0
    0x00000001u,   // 最小的非规格化数
    0x007FFFFFu,   // 最大的非规格化数
    0x40000000u,   // 2.0（越界）
    0x3F000000u,   // 0.5
  };
  uint32_t                             I;
  uint32_t                             Bad;
  uint32_t                             R;

  Section("DSP-CLR-RAMP gamma ramp");

  // ---- 类型 0～5 与一个越界值：可用性与拒因各一遍 ----
  Check(RampCheck(RKG_DISP_RAMP_TYPE_UNINITIALIZED, 0u, NULL) == RKG_DISP_RAMP_DEFAULT &&
        RampCheck(RKG_DISP_RAMP_TYPE_DEFAULT, 0u, NULL) == RKG_DISP_RAMP_DEFAULT,
        "types 0 and 1 (uninitialized / default ramp): no table, data ignored");
  Check(RampCheck(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp), &Ramp) == RKG_DISP_RAMP_OK &&
        RampCheck(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi) == RKG_DISP_RAMP_OK,
        "types 2 and 3 with the sdk sizes: usable");
  Check(RampCheck(RKG_DISP_RAMP_TYPE_MATRIX_3X4, 0u, NULL) == RKG_DISP_RAMP_UNSUPPORTED &&
        RampCheck(RKG_DISP_RAMP_TYPE_MATRIX_V2, 0u, NULL) == RKG_DISP_RAMP_UNSUPPORTED,
        "types 4 and 5 (matrix ramps): rejected as unsupported in this batch");
  Check(RkgDispCalcGammaRampCheck(RKG_DISP_RAMP_TYPE_MATRIX_3X4, 49204u, Ctm, 1u) == RKG_DISP_RAMP_OK &&
        RkgDispCalcGammaRampCheck(RKG_DISP_RAMP_TYPE_MATRIX_3X4, 49204u, Ctm, 0u) == RKG_DISP_RAMP_UNSUPPORTED &&
        RkgDispCalcGammaRampCheck(RKG_DISP_RAMP_TYPE_MATRIX_3X4, 49203u, Ctm, 1u) == RKG_DISP_RAMP_BAD_SIZE &&
        RkgDispCalcGammaRampCheck(RKG_DISP_RAMP_TYPE_MATRIX_3X4, 49205u, Ctm, 1u) == RKG_DISP_RAMP_BAD_SIZE &&
        RkgDispCalcGammaRampCheck(RKG_DISP_RAMP_TYPE_MATRIX_3X4, 49204u, NULL, 1u) == RKG_DISP_RAMP_BAD_DATA,
        "type 4 with ColorTransform 1: 49204 bytes and a data pointer are usable; switch 0, size +/- 1 and null data "
        "are rejected");
  Check(RampCheck(6u, 0u, NULL) == RKG_DISP_RAMP_BAD_TYPE &&
        RampCheck(0xFFFFFFFFu, sizeof(Dxgi), &Dxgi) == RKG_DISP_RAMP_BAD_TYPE,
        "type 6 and 0xffffffff: rejected as an unknown type");

  // ---- DataSize 不符、数据指针为空、输出为空：拒绝时输出一个字节都不写 ----
  for (I = 0; I < 1024u; I++) {
    Tab[I] = 0xA5A5A5A5u;
  }
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp) - 1u, &Ramp, Tab) ==
        RKG_DISP_RAMP_BAD_SIZE && Tab[0] == 0xA5A5A5A5u && Tab[1023] == 0xA5A5A5A5u,
        "rgb256 ramp with DataSize - 1: rejected, table untouched");
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi) + 1u, &Dxgi, Tab) ==
        RKG_DISP_RAMP_BAD_SIZE && Tab[0] == 0xA5A5A5A5u,
        "dxgi1 ramp with DataSize + 1: rejected, table untouched");
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp), NULL, Tab) ==
        RKG_DISP_RAMP_BAD_DATA && RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), NULL, Tab) ==
        RKG_DISP_RAMP_BAD_DATA && Tab[0] == 0xA5A5A5A5u,
        "null ramp data with the sdk size: rejected as bad data, table untouched");
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp), &Ramp, NULL) == RKG_DISP_RAMP_BAD_ARG,
        "null output buffer: rejected as bad argument");
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_MATRIX_V2, 0u, NULL, Tab) == RKG_DISP_RAMP_UNSUPPORTED &&
        Tab[0] == 0xA5A5A5A5u,
        "matrix ramp through the converting entry: rejected, table untouched");

  // ---- RGB256x3x16：恒等斜坡（第 i 项 = i × 257）得到恒等表 ----
  D53IdentityRgb256(&Ramp);
  R = RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp), &Ramp, Tab);
  Check(R == RKG_DISP_RAMP_OK && RkgDispCalcGammaRampIsIdentity(Tab, 1024u) == 1u,
        "rgb256 identity ramp (i * 257): the 1024-entry table is the identity");
  Check(Tab[0] == 0x00000000u && Tab[1] == 0x00100401u && Tab[511] == 0x1FF7FDFFu && Tab[1023] == 0x3FFFFFFFu,
        "rgb256 identity ramp: entries 0/1/511/1023 are 0/1/511/1023 on every channel "
        "(0x%08x 0x%08x 0x%08x 0x%08x)", Tab[0], Tab[1], Tab[511], Tab[1023]);
  Check(RkgDispCalcGammaRampIdentity(512u) == 0x20080200u && RkgDispCalcGammaRampIdentity(1024u) == 0u,
        "identity entry: 512 packs 512/512/512, an index past the table is 0");

  // 全 0 与全 0xFFFF 的斜坡。
  memset(&Ramp, 0, sizeof(Ramp));
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp), &Ramp, Tab) == RKG_DISP_RAMP_OK &&
        Tab[0] == 0u && Tab[1023] == 0u && RkgDispCalcGammaRampIsIdentity(Tab, 1024u) == 0u,
        "rgb256 ramp all 0: the table is all 0 and not identity");
  for (I = 0; I < 768u; I++) {
    ((USHORT *)&Ramp)[I] = 0xFFFFu;
  }
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp), &Ramp, Tab) == RKG_DISP_RAMP_OK &&
        Tab[0] == 0x3FFFFFFFu && Tab[1023] == 0x3FFFFFFFu,
        "rgb256 ramp all 0xffff: the table is 0x3fffffff on every entry");

  // ---- RGB256x3x16：蓝通道 0.85 倍的斜坡 ----
  D53IdentityRgb256(&Ramp);
  for (I = 0; I < 256u; I++) {
    Ramp.Blue[I] = (USHORT)((I * 257u * 85u) / 100u);
  }
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp), &Ramp, Tab) == RKG_DISP_RAMP_OK,
        "rgb256 blue 0.85 ramp: converted");
  Bad = 0u;
  for (I = 0; I < 1024u; I++) {
    uint32_t Blue = D53Channel(Tab[I], RKG_DISP_GAMMA_LUT_B_SHIFT);

    if (D53Channel(Tab[I], RKG_DISP_GAMMA_LUT_R_SHIFT) != I ||
        D53Channel(Tab[I], RKG_DISP_GAMMA_LUT_G_SHIFT) != I) {
      Bad++;
    }
    // 0.85 的 10 位期望值与量化后的 16 位斜坡差不到 1 个 10 位步长。
    if (Blue + 1u < (I * 85u + 50u) / 100u || Blue > (I * 85u + 50u) / 100u + 1u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "rgb256 blue 0.85 ramp: red and green stay identity, blue is within 1 of i * 0.85 (wrong %u)", Bad);
  Check(D53Channel(Tab[0], RKG_DISP_GAMMA_LUT_B_SHIFT) == 0u &&
        D53Channel(Tab[128], RKG_DISP_GAMMA_LUT_B_SHIFT) == 109u &&
        D53Channel(Tab[512], RKG_DISP_GAMMA_LUT_B_SHIFT) == 435u &&
        D53Channel(Tab[1023], RKG_DISP_GAMMA_LUT_B_SHIFT) == 870u,
        "rgb256 blue 0.85 ramp: blue entries 0/128/512/1023 are 0/109/435/870");

  // ---- DXGI_1：恒等曲线（第 k 点 = k/1024，Scale 1、Offset 0）得到恒等表 ----
  D53IdentityDxgi(&Dxgi);
  R = RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi, Tab);
  Check(R == RKG_DISP_RAMP_OK && RkgDispCalcGammaRampIsIdentity(Tab, 1024u) == 1u,
        "dxgi1 identity curve (k / 1024, scale 1, offset 0): the 1024-entry table is the identity");

  // ---- DXGI_1：蓝通道 0.85（Scale 蓝 = 0.85，曲线恒等）----
  D53IdentityDxgi(&Dxgi);
  Dxgi.Scale.Blue = 0.85f;
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi, Tab) == RKG_DISP_RAMP_OK,
        "dxgi1 blue 0.85: converted");
  Bad = 0u;
  for (I = 0; I < 1024u; I++) {
    uint32_t Blue = D53Channel(Tab[I], RKG_DISP_GAMMA_LUT_B_SHIFT);

    if (D53Channel(Tab[I], RKG_DISP_GAMMA_LUT_R_SHIFT) != I ||
        D53Channel(Tab[I], RKG_DISP_GAMMA_LUT_G_SHIFT) != I ||
        Blue + 1u < (I * 85u + 50u) / 100u || Blue > (I * 85u + 50u) / 100u + 1u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "dxgi1 blue 0.85: red and green stay identity, blue is within 1 of i * 0.85 (wrong %u)", Bad);
  Check(D53Channel(Tab[128], RKG_DISP_GAMMA_LUT_B_SHIFT) == 109u &&
        D53Channel(Tab[512], RKG_DISP_GAMMA_LUT_B_SHIFT) == 435u &&
        D53Channel(Tab[1023], RKG_DISP_GAMMA_LUT_B_SHIFT) == 870u,
        "dxgi1 blue 0.85: blue entries 128/512/1023 are 109/435/870");

  // ---- DXGI_1：曲线是 gamma 2.0（第 k 点 = (k/1024)²）----
  memset(&Dxgi, 0, sizeof(Dxgi));
  Dxgi.Scale.Red = 1.0f;
  Dxgi.Scale.Green = 1.0f;
  Dxgi.Scale.Blue = 1.0f;
  for (I = 0; I <= 1024u; I++) {
    float V = ((float)I / 1024.0f) * ((float)I / 1024.0f);

    Dxgi.GammaCurve[I].Red = V;
    Dxgi.GammaCurve[I].Green = V;
    Dxgi.GammaCurve[I].Blue = V;
  }
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi, Tab) == RKG_DISP_RAMP_OK &&
        (Tab[0] & 0x3FFu) == 0u && (Tab[128] & 0x3FFu) == 16u && (Tab[512] & 0x3FFu) == 256u &&
        (Tab[1023] & 0x3FFu) == 1023u,
        "dxgi1 gamma 2.0 curve: entries 0/128/512/1023 are 0/16/256/1023");

  // ---- DXGI_1：Offset 先于查曲线（红 +0.5、蓝 -1）----
  // 蓝 Offset -1：x - 1 在整个 [0, 1] 上都不大于 0，夹到 0，第 1023 项也是 0（期望不是 1023：Offset 先被逐项夹成 0，
  // 负偏移丢失；按"x × Scale + Offset，结果夹到 [0, 1]"判）。
  D53IdentityDxgi(&Dxgi);
  Dxgi.Offset.Red = 0.5f;
  Dxgi.Offset.Blue = -1.0f;
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi, Tab) == RKG_DISP_RAMP_OK &&
        (Tab[0] & 0x3FFu) == 512u && (Tab[511] & 0x3FFu) == 1023u &&
        D53Channel(Tab[0], RKG_DISP_GAMMA_LUT_B_SHIFT) == 0u &&
        D53Channel(Tab[1023], RKG_DISP_GAMMA_LUT_B_SHIFT) == 0u,
        "dxgi1 offset: red starts at 0.5 and clamps at 1, blue -1 makes x - 1 <= 0 everywhere, so all blue entries are 0");

  // ---- DXGI_1：Scale、Offset 是有符号的，按 x × Scale + Offset 乘加之后才夹到 [0, 1]（曲线恒等）----
  // 红 Scale 2.0：第 256 项 2 × 256/1023 = 0.5005 → 512，第 600 项已越出 1 → 1023（逐项夹取 Scale 时是 256 与 600）。
  // 绿 Offset -0.25：第 1023 项 0.75 → 767，第 200 项 200/1023 - 0.25 < 0 → 0（逐项夹取 Offset 时是 1023 与 200）。
  // 蓝 Scale 2.0 且 Offset -0.5：第 512 项 2 × 0.5005 - 0.5 = 0.501 → 513，第 255 项 < 0 → 0，第 1023 项 1.5 → 1023。
  D53IdentityDxgi(&Dxgi);
  Dxgi.Scale.Red = 2.0f;
  Dxgi.Offset.Green = -0.25f;
  Dxgi.Scale.Blue = 2.0f;
  Dxgi.Offset.Blue = -0.5f;
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi, Tab) == RKG_DISP_RAMP_OK &&
            (Tab[256] & 0x3FFu) >= 511u && (Tab[256] & 0x3FFu) <= 513u && (Tab[600] & 0x3FFu) == 1023u &&
            D53Channel(Tab[1023], RKG_DISP_GAMMA_LUT_G_SHIFT) >= 766u &&
            D53Channel(Tab[1023], RKG_DISP_GAMMA_LUT_G_SHIFT) <= 768u &&
            D53Channel(Tab[200], RKG_DISP_GAMMA_LUT_G_SHIFT) == 0u &&
            D53Channel(Tab[512], RKG_DISP_GAMMA_LUT_B_SHIFT) >= 512u &&
            D53Channel(Tab[512], RKG_DISP_GAMMA_LUT_B_SHIFT) <= 514u &&
            D53Channel(Tab[255], RKG_DISP_GAMMA_LUT_B_SHIFT) == 0u &&
            D53Channel(Tab[1023], RKG_DISP_GAMMA_LUT_B_SHIFT) == 1023u,
        "dxgi1 signed scale and offset: red x2 gives %u at 256, green -0.25 gives %u at 1023, blue x2-0.5 gives %u at "
        "512; the clamp to [0, 1] comes after the multiply-add", Tab[256] & 0x3FFu,
        D53Channel(Tab[1023], RKG_DISP_GAMMA_LUT_G_SHIFT), D53Channel(Tab[512], RKG_DISP_GAMMA_LUT_B_SHIFT));
  // 很大的 Scale（1e6，幅值夹到 32768）：非 0 的 x 全部越出 1，第 0 项仍是 0
  D53IdentityDxgi(&Dxgi);
  Dxgi.Scale.Red = 1.0e6f;
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi, Tab) == RKG_DISP_RAMP_OK &&
            (Tab[0] & 0x3FFu) == 0u && (Tab[1] & 0x3FFu) == 1023u,
        "dxgi1 scale 1e6: entry 0 stays 0, entry 1 is already 1023 (no overflow)");

  // ---- float 位型：NaN、正负无穷、负数、非规格化数、越界 ----
  // Scale 蓝喂位型（曲线恒等），看第 1023 项：NaN 与负数、非规格化数都按 0，+无穷与 2.0 夹到 1。
  for (I = 0; I < 9u; I++) {
    uint32_t Want;

    D53IdentityDxgi(&Dxgi);
    memcpy(&Dxgi.Scale.Blue, &kFloatBits[I], sizeof(float));
    if (RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi, Tab) != RKG_DISP_RAMP_OK) {
      Check(0u, "float bits 0x%08x: converted", kFloatBits[I]);
      continue;
    }
    if (I == 1u || I == 7u) {
      Want = 1023u;                        // +无穷、2.0：夹到 1.0
    } else if (I == 6u) {
      Want = 0u;                           // 最大的非规格化数：约 1e-38，按 0
    } else if (I == 8u) {
      Want = 512u;                         // 0.5
    } else {
      Want = 0u;                           // NaN、-无穷、-0.5、-0、最小的非规格化数
    }
    Check(D53Channel(Tab[1023], RKG_DISP_GAMMA_LUT_B_SHIFT) == Want,
          "float bits 0x%08x on scale blue: entry 1023 is %u", kFloatBits[I], Want);
  }
  // 曲线点里的 NaN 按 0、+无穷夹到 1。
  D53IdentityDxgi(&Dxgi);
  memcpy(&Dxgi.GammaCurve[0].Red, &kFloatBits[0], sizeof(float));
  memcpy(&Dxgi.GammaCurve[512].Green, &kFloatBits[1], sizeof(float));
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi, Tab) == RKG_DISP_RAMP_OK &&
        (Tab[0] & 0x3FFu) == 0u && D53Channel(Tab[512], RKG_DISP_GAMMA_LUT_G_SHIFT) == 768u,
        "curve point NaN -> 0, curve point +inf -> 1 (green at 512 is the midpoint of 1.0 and 0.5)");

  // ---- 有限范围压缩：10 位 0～1023 → 64～940，逐项三个通道；In 与 Out 可同一块 ----
  Check(RkgDispCalcGammaRampCompress10(0u) == 64u && RkgDispCalcGammaRampCompress10(512u) == 502u &&
        RkgDispCalcGammaRampCompress10(1023u) == 940u && RkgDispCalcGammaRampCompress10(2047u) == 940u,
        "compress10: 0/512/1023 are 64/502/940, bits above 10 are masked");
  for (I = 0; I < 1024u; I++) {
    Tab[I] = RkgDispCalcGammaRampIdentity(I);
  }
  RkgDispCalcGammaRampCompress(Tab, Tab, 1024u);
  Check(Tab[0] == 0x04010040u && Tab[1] == 0x04110441u && Tab[1023] == 0x3ACEB3ACu,
        "compress identity table in place: 0 -> 64/64/64, 1023 -> 940/940/940 (0x%08x 0x%08x 0x%08x)",
        Tab[0], Tab[1], Tab[1023]);
  Bad = 1u;
  for (I = 1; I < 1024u; I++) {
    if (Tab[I] < Tab[I - 1u]) {
      Bad = 0u;
    }
  }
  Check(Bad == 1u && (Tab[0] & 0x3FFu) == 64u && (Tab[1023] & 0x3FFu) == 940u &&
        RkgDispCalcGammaRampIsIdentity(Tab, 1024u) == 0u,
        "compressed table: never decreases, runs from 64 to 940, and is no longer identity");

  // ---- 结果码的英文名 ----
  Check(strcmp(RkgDispCalcGammaRampReason(RKG_DISP_RAMP_OK), "usable") == 0 &&
        strcmp(RkgDispCalcGammaRampReason(RKG_DISP_RAMP_DEFAULT), "default ramp (type 0 or 1): no table") == 0 &&
        strcmp(RkgDispCalcGammaRampReason(RKG_DISP_RAMP_UNSUPPORTED),
               "matrix ramp (type 4 or 5) is not supported in this batch") == 0 &&
        strcmp(RkgDispCalcGammaRampReason(RKG_DISP_RAMP_BAD_TYPE), "unknown gamma ramp type") == 0 &&
        strcmp(RkgDispCalcGammaRampReason(RKG_DISP_RAMP_BAD_SIZE),
               "DataSize does not match the gamma ramp type") == 0 &&
        strcmp(RkgDispCalcGammaRampReason(RKG_DISP_RAMP_BAD_DATA), "gamma ramp data pointer is null") == 0 &&
        strcmp(RkgDispCalcGammaRampReason(RKG_DISP_RAMP_BAD_ARG), "gamma ramp output buffer is null") == 0 &&
        strcmp(RkgDispCalcGammaRampReason(7u), "unknown") == 0,
        "reason names: 0..6 have sentences, 7 says unknown");
}

// =====================================================================================================================
// D114：kmtprobe ctm 的三个预设。预设 0 是单位矩阵，1 是通道轮换，2 是全通道 × 0.5；
// 1D 表都是恒等斜坡。检查矩阵的 12 个字、ScalarMultiplier 与 1D 表的端点；非法预设不写缓冲。
void
TestCtmPreset (void)
{
  static uint8_t Buf[49204];
  static uint8_t Bad[49204];
  uint32_t       *W = (uint32_t *)Buf;

  Section("DSP-HDR-CTM ctm preset");
  memset(Buf, 0, sizeof(Buf));
  Check(RkgDispCalcCtmPreset(0u, Buf) == 1u && W[0] == 0x3F800000u && W[5] == 0x3F800000u &&
        W[10] == 0x3F800000u && W[12] == 0x3F800000u,
        "preset 0: identity matrix and ScalarMultiplier 1.0");
  Check(W[1] == 0u && W[4] == 0u && W[6] == 0u && W[8] == 0u,
        "preset 0: the off-diagonal matrix elements are 0");
  Check(W[13] == 0u && W[13 + 4095u * 3u] == 0x3F800000u,
        "preset 0: the 1D table runs from 0.0 to 1.0");
  Check(W[13 + 2048u * 3u] > W[13 + 2047u * 3u] && W[13 + 2048u * 3u] > 0x3F000000u &&
        W[13 + 2048u * 3u] < 0x3F010000u,
        "preset 0: the 1D table is increasing around 0.5");

  memset(Buf, 0, sizeof(Buf));
  Check(RkgDispCalcCtmPreset(1u, Buf) == 1u && W[1] == 0x3F800000u && W[6] == 0x3F800000u &&
        W[8] == 0x3F800000u && W[0] == 0u && W[5] == 0u && W[10] == 0u && W[12] == 0x3F800000u,
        "preset 1: R<-G, G<-B, B<-R and ScalarMultiplier 1.0");

  memset(Buf, 0, sizeof(Buf));
  Check(RkgDispCalcCtmPreset(2u, Buf) == 1u && W[0] == 0x3F000000u && W[5] == 0x3F000000u &&
        W[10] == 0x3F000000u && W[1] == 0u && W[4] == 0u && W[6] == 0u && W[8] == 0u &&
        W[12] == 0x3F800000u,
        "preset 2: all three diagonal elements are 0.5 and ScalarMultiplier is 1.0");

  memset(Bad, 0xA5, sizeof(Bad));
  Check(RkgDispCalcCtmPreset(3u, Bad) == 0u && Bad[0] == 0xA5u && Bad[49203] == 0xA5u &&
        RkgDispCalcCtmPreset(0u, NULL) == 0u,
        "preset 3 and a null buffer: rejected, the buffer is untouched");
}

// D54：SetTargetGamma 的按目标处置。每种斜坡类型一遍；目标号越界；复制模式下两个目标先后设不同斜坡
// （各装自己那个口：目标 0 装 VP2、目标 1 装 VP1）；目标未连接、口在待机、端口不可用。

// 先把输出填成哨兵值，再调计划函数：核对拒绝时四个字段都被清 0，而不是留着上一次的结果。
static uint32_t
D54Plan (uint32_t Target, uint32_t Connected, uint32_t Standby, uint32_t Usable, uint32_t Default,
         RKG_DISP_TGT_GAMMA_PLAN *Out)
{
  if (Out != NULL) {
    memset(Out, 0xEE, sizeof(*Out));
  }
  return RkgDispCalcTgtGammaPlan(Target, Connected, Standby, Usable, Default, 0u, 1u, Out);
}

static uint32_t
D54PlanCtm (uint32_t Target, uint32_t Connected, uint32_t Standby, uint32_t Usable, uint32_t Default,
            uint32_t Matrix, uint32_t CtmUsable, RKG_DISP_TGT_GAMMA_PLAN *Out)
{
  if (Out != NULL) {
    memset(Out, 0xEE, sizeof(*Out));
  }
  return RkgDispCalcTgtGammaPlan(Target, Connected, Standby, Usable, Default, Matrix, CtmUsable, Out);
}

void
TestTargetGamma (void)
{
  static D3DDDI_GAMMA_RAMP_RGB256x3x16 Ramp0;
  static D3DDDI_GAMMA_RAMP_RGB256x3x16 Ramp1;
  static D3DDDI_GAMMA_RAMP_DXGI_1      Dxgi;
  static uint32_t                      Tab0[1024];
  static uint32_t                      Tab1[1024];
  RKG_DISP_TGT_GAMMA_PLAN              P;
  uint32_t                             I;
  uint32_t                             Diff = 0;

  Section("DSP-CLR-RAMP target gamma");

  // ---- 每种斜坡类型一遍：0、1 是缺省斜坡（关表），2、3 可用，4、5 与其它值拒绝 ----
  Check(RampCheck(RKG_DISP_RAMP_TYPE_UNINITIALIZED, 0u, NULL) == RKG_DISP_RAMP_DEFAULT &&
        RampCheck(RKG_DISP_RAMP_TYPE_DEFAULT, 0u, NULL) == RKG_DISP_RAMP_DEFAULT &&
        D54Plan(0u, 1u, 0u, 1u, 1u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_OFF && P.Why == RKG_DISP_TGT_GAMMA_WHY_DEFAULT,
        "types 0 and 1: default ramp, the plan turns the table off");
  D53IdentityRgb256(&Ramp0);
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp0), &Ramp0, Tab0) == RKG_DISP_RAMP_OK &&
        RkgDispCalcGammaRampIsIdentity(Tab0, 1024u) == 1u &&
        D54Plan(0u, 1u, 0u, 1u, 1u, &P) == RKG_DISP_TGT_GAMMA_OK && P.Action == RKG_DISP_TGT_GAMMA_ACT_OFF,
        "type 2 (rgb256 identity): converted to an identity table, the plan turns the table off");
  D53IdentityDxgi(&Dxgi);
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_DXGI_1, sizeof(Dxgi), &Dxgi, Tab1) == RKG_DISP_RAMP_OK &&
        RkgDispCalcGammaRampIsIdentity(Tab1, 1024u) == 1u &&
        D54Plan(0u, 1u, 0u, 1u, 1u, &P) == RKG_DISP_TGT_GAMMA_OK && P.Action == RKG_DISP_TGT_GAMMA_ACT_OFF,
        "type 3 (dxgi1 identity): converted to an identity table, the plan turns the table off");
  Check(RampCheck(RKG_DISP_RAMP_TYPE_MATRIX_3X4, 0u, NULL) == RKG_DISP_RAMP_UNSUPPORTED &&
        RampCheck(RKG_DISP_RAMP_TYPE_MATRIX_V2, 0u, NULL) == RKG_DISP_RAMP_UNSUPPORTED &&
        RampCheck(6u, 0u, NULL) == RKG_DISP_RAMP_BAD_TYPE,
        "types 4, 5 and 6: rejected before any plan (not supported)");
  Check(D54PlanCtm(0u, 1u, 0u, 1u, 0u, 1u, 0u, &P) == RKG_DISP_TGT_GAMMA_NO_CTM && P.Port == 0u && P.Vp == 2u &&
        P.Action == 0u && P.Why == 0u,
        "type 4 on a port without a 3D LUT: no plan, the output is cleared");
  Check(D54PlanCtm(0u, 1u, 0u, 1u, 0u, 1u, 1u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_INSTALL && P.Port == 0u && P.Vp == 2u,
        "type 4 with a 3D LUT: install on port 0 (vp2)");
  Check(D54PlanCtm(1u, 0u, 0u, 1u, 0u, 1u, 1u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_STORE && P.Why == RKG_DISP_TGT_GAMMA_WHY_NOT_CONNECTED,
        "type 4 on a target that is not connected: store the 1D table");
  Check(D54PlanCtm(0u, 1u, 0u, 1u, 1u, 1u, 1u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_OFF && P.Why == RKG_DISP_TGT_GAMMA_WHY_DEFAULT,
        "type 4 identity matrix: the plan turns both tables off");

  // ---- 目标号越界：回 BAD_TARGET，输出清 0 ----
  Check(D54Plan(2u, 1u, 0u, 1u, 0u, &P) == RKG_DISP_TGT_GAMMA_BAD_TARGET && P.Port == 0u && P.Vp == 0u &&
        P.Action == 0u && P.Why == 0u,
        "target 2: out of range (0..1), the output is cleared");
  Check(D54Plan(0xFFFFFFFFu, 1u, 0u, 1u, 0u, &P) == RKG_DISP_TGT_GAMMA_BAD_TARGET,
        "target 0xffffffff: out of range");
  Check(D54Plan(0u, 1u, 0u, 1u, 0u, NULL) == RKG_DISP_TGT_GAMMA_BAD_ARG,
        "null output: bad argument");

  // ---- 复制模式：两个目标先后设不同斜坡，各装自己那个口（目标 0 装 VP2、目标 1 装 VP1） ----
  D53IdentityRgb256(&Ramp0);
  for (I = 0; I < 256u; I++) {
    Ramp0.Blue[I] = (USHORT)((uint32_t)Ramp0.Blue[I] * 85u / 100u);      // 目标 0：蓝通道 0.85
  }
  D53IdentityRgb256(&Ramp1);
  for (I = 0; I < 256u; I++) {
    Ramp1.Red[I] = (USHORT)((uint32_t)Ramp1.Red[I] * 70u / 100u);        // 目标 1：红通道 0.70
  }
  Check(RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp0), &Ramp0, Tab0) == RKG_DISP_RAMP_OK &&
        RkgDispCalcGammaRampToLut(RKG_DISP_RAMP_TYPE_RGB256x3x16, sizeof(Ramp1), &Ramp1, Tab1) == RKG_DISP_RAMP_OK,
        "clone: the two targets get two different rgb256 ramps");
  for (I = 0; I < 1024u; I++) {
    if (Tab0[I] != Tab1[I]) {
      Diff++;
    }
  }
  Check(Diff > 0u && RkgDispCalcGammaRampIsIdentity(Tab0, 1024u) == 0u &&
        RkgDispCalcGammaRampIsIdentity(Tab1, 1024u) == 0u,
        "clone: both converted tables differ from each other and from the identity (%u entries)", Diff);
  // 目标 0：表装到端口 0 的 VP2。
  Check(D54Plan(0u, 1u, 0u, 1u, 0u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_INSTALL && P.Port == 0u && P.Vp == 2u,
        "clone, target 0: install on port 0 (vp2)");
  // 目标 1：同一个源的另一个目标各用自己的口，表装到端口 1 的 VP1。
  Check(D54Plan(1u, 1u, 0u, 1u, 0u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_INSTALL && P.Why == RKG_DISP_TGT_GAMMA_WHY_NONE && P.Port == 1u &&
        P.Vp == 1u,
        "clone, target 1: install on port 1 (vp1), each target has its own table");
  // 目标 0 的蓝通道 0.85、目标 1 的红通道 0.70 各在自己的表里：两个口各装自己那一份。
  Check(D53Channel(Tab0[1023], RKG_DISP_GAMMA_LUT_B_SHIFT) == 870u &&
        D53Channel(Tab1[1023], RKG_DISP_GAMMA_LUT_R_SHIFT) == 716u,
        "clone: target 0 blue 0.85 -> 870 at entry 1023, target 1 red 0.70 -> 716; each port gets its own table");

  // ---- 目标未连接、口在待机、端口不可用：都只存不装 ----
  Check(D54Plan(1u, 0u, 0u, 1u, 0u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_STORE && P.Why == RKG_DISP_TGT_GAMMA_WHY_NOT_CONNECTED,
        "target 1 not connected: store the ramp, no table written");
  Check(D54Plan(0u, 1u, 1u, 1u, 0u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_STORE && P.Why == RKG_DISP_TGT_GAMMA_WHY_STANDBY,
        "target 0 with dsp_ctrl standby set: store the ramp, no table written");
  Check(D54Plan(0u, 1u, 0u, 0u, 0u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_STORE && P.Why == RKG_DISP_TGT_GAMMA_WHY_PORT_OFF,
        "port not in the port mask: store the ramp");
  Check(D54Plan(0u, 1u, 0u, 1u, 0u, &P) == RKG_DISP_TGT_GAMMA_OK &&
        P.Action == RKG_DISP_TGT_GAMMA_ACT_INSTALL && P.Why == RKG_DISP_TGT_GAMMA_WHY_NONE,
        "connected, not in standby, usable: install on the target port");

  // ---- 名字函数 ----
  Check(strcmp(RkgDispCalcTgtGammaActionName(RKG_DISP_TGT_GAMMA_ACT_INSTALL), "install") == 0 &&
        strcmp(RkgDispCalcTgtGammaActionName(RKG_DISP_TGT_GAMMA_ACT_OFF), "table off") == 0 &&
        strcmp(RkgDispCalcTgtGammaActionName(RKG_DISP_TGT_GAMMA_ACT_STORE), "store only") == 0 &&
        strcmp(RkgDispCalcTgtGammaActionName(7u), "unknown") == 0,
        "action names: install / table off / store only, unknown for other values");
  Check(strcmp(RkgDispCalcTgtGammaWhyName(RKG_DISP_TGT_GAMMA_WHY_STANDBY),
               "the target port is in standby, the ramp is stored until the port lights") == 0 &&
        strcmp(RkgDispCalcTgtGammaWhyName(RKG_DISP_TGT_GAMMA_WHY_NOT_CONNECTED),
               "the target is not connected, the ramp is stored until it connects") == 0 &&
        strcmp(RkgDispCalcTgtGammaWhyName(9u), "unknown") == 0,
        "why names: standby and not connected have sentences, other values say unknown");
}

// 量化范围、EDID 视频能力块与 AVI 帧（D55）。
// AVI 的 VIC 规则（RkgDispHdmiQpAviVic）也并入本组：七个原因码各至少一格、整帧字节与校验和，输入用
// 开发板实测的 Pixio 与 SAMZHE 两份 EDID 现算的显示器口径。
void
TestQuantRange (void)
{
  RKG_DISP_EDID_INFO      Info;
  RKG_DISP_EDID_MODE      Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_AVI_RANGE_PLAN P;
  uint8_t                 Frame[RKG_DISP_HDMIQP_AVI_BYTES];
  uint8_t                 Want[RKG_DISP_HDMIQP_AVI_BYTES];
  uint32_t                Words[5];
  uint32_t                Count = 0;
  uint32_t                Vic = 0;
  uint32_t                Q = 0;
  uint32_t                I;
  uint32_t                J;
  uint32_t                Sum;

  Section("DSP-CLR-QUANT quant range");

  // ---- 第一个口上的真 Linkr（kEdidLinkr）：VCDB 能力字节 0xCB，QY = 1、QS = 1；
  //       CTA 块头字节 3 = 0x31 = 0011_0001，bit7/bit6 为 0（不要求 underscan、无 basic audio），
  //       bit5/bit4 为 1/1，即声明支持 YCbCr 444 与 422 ----
  Check(EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count) ==
        RKG_DISP_EDID_OK && Info.HasCtaVcdb == 1 && Info.CtaQy == 1 && Info.CtaQs == 1 &&
        Info.CtaYcbcr444 == 1 && Info.CtaYcbcr422 == 1,
        "edid linkr: video capability block present, QY 1 and QS 1, CTA header bit5/bit4 declare YCbCr 444/422");

  // ---- 选 Q 的规则 ----
  Check(RkgDispCalcAviRangePlan(1u, 1u, 16u, 0u, &P) == 1u && P.Q == RKG_DISP_AVI_RANGE_FULL &&
        P.Source == RKG_DISP_AVI_SRC_EDID_SELECTABLE && P.Compress == 0u,
        "auto, edid selectable (QS 1), VIC 16: full range 2, no compression");
  Check(RkgDispCalcAviRangePlan(1u, 0u, 16u, 0u, &P) == 1u && P.Q == RKG_DISP_AVI_RANGE_LIMITED &&
        P.Source == RKG_DISP_AVI_SRC_EDID_LIMITED && P.Compress == 1u,
        "auto, edid non-selectable (QS 0), VIC 16: limited range 1 and compress the table");
  Check(RkgDispCalcAviRangePlan(1u, 0u, 1u, 0u, &P) == 1u && P.Q == RKG_DISP_AVI_RANGE_DEFAULT &&
        P.Source == RKG_DISP_AVI_SRC_DEFAULT && P.Compress == 0u,
        "auto, VIC 1 (TVI): default 0, no compression");
  Check(RkgDispCalcAviRangePlan(1u, 0u, 0u, 0u, &P) == 1u && P.Q == RKG_DISP_AVI_RANGE_DEFAULT &&
        P.Compress == 0u,
        "auto, VIC 0 (TVI): default 0, no compression");
  Check(RkgDispCalcAviRangePlan(0u, 0u, 16u, 0u, &P) == 1u && P.Q == RKG_DISP_AVI_RANGE_DEFAULT &&
        P.Source == RKG_DISP_AVI_SRC_DEFAULT && P.Compress == 0u,
        "no edid yet, VIC 16: default 0 (the first port 1 light has not read the edid)");
  Check(RkgDispCalcAviRangePlan(1u, 1u, 16u, 1u, &P) == 1u && P.Q == RKG_DISP_AVI_RANGE_LIMITED &&
        P.Source == RKG_DISP_AVI_SRC_FORCED_LIMITED && P.Compress == 1u,
        "RgbRange 1 overrides the edid: limited range 1 and compress");
  Check(RkgDispCalcAviRangePlan(1u, 0u, 1u, 1u, &P) == 1u && P.Q == RKG_DISP_AVI_RANGE_LIMITED &&
        P.Compress == 0u,
        "RgbRange 1 with VIC 1: limited range 1, but TVI formats are not compressed");
  Check(RkgDispCalcAviRangePlan(1u, 0u, 16u, 2u, &P) == 1u && P.Q == RKG_DISP_AVI_RANGE_FULL &&
        P.Source == RKG_DISP_AVI_SRC_FORCED_FULL && P.Compress == 0u,
        "RgbRange 2 overrides the edid: full range 2, no compression");
  Check(RkgDispCalcAviRangePlan(1u, 1u, 16u, 3u, &P) == 1u && P.Q == RKG_DISP_AVI_RANGE_FULL &&
        P.Source == RKG_DISP_AVI_SRC_EDID_SELECTABLE,
        "RgbRange 3 is not a value: treated as 0 (auto)");
  Check(RkgDispCalcAviRangePlan(1u, 1u, 16u, 0u, NULL) == 0u, "range plan: null output is rejected");
  Check(strcmp(RkgDispCalcAviRangeSourceName(RKG_DISP_AVI_SRC_EDID_SELECTABLE), "edid declared selectable") == 0 &&
        strcmp(RkgDispCalcAviRangeSourceName(RKG_DISP_AVI_SRC_FORCED_LIMITED), "forced limited (RgbRange 1)") == 0 &&
        strcmp(RkgDispCalcAviRangeSourceName(9u), "unknown") == 0,
        "range source names: edid / forced / unknown");

  // ---- AVI 帧：板上那一帧的原样（VIC 16、Q 缺省、校验和 0x5d），再核 Q = 1、Q = 2 ----
  RkgDispHdmiQpAviFrame(16u, RKG_DISP_AVI_RANGE_DEFAULT, 0u, Frame);
  memset(Want, 0, sizeof(Want));
  Want[0] = 0x82u;
  Want[1] = 0x02u;
  Want[2] = 0x0Du;
  Want[3] = 0x5Du;
  Want[4] = 0x02u;
  Want[7] = 16u;
  Check(memcmp(Frame, Want, sizeof(Want)) == 0,
        "avi frame vic 16 q 0: the board frame byte for byte (type 0x82 len 13, checksum 0x5d)");
  RkgDispHdmiQpAviFrame(16u, RKG_DISP_AVI_RANGE_LIMITED, 0u, Frame);
  Check(Frame[6] == 0x04u && Frame[3] == 0x59u &&
        memcmp(Frame, Want, 3) == 0 && memcmp(Frame + 4, Want + 4, 2) == 0 &&
        memcmp(Frame + 7, Want + 7, sizeof(Want) - 7) == 0,
        "avi frame vic 16 q 1: data byte 3 [3:2] = 1, checksum 0x59, other bytes unchanged");
  RkgDispHdmiQpAviFrame(16u, RKG_DISP_AVI_RANGE_FULL, 0u, Frame);
  Check(Frame[6] == 0x08u && Frame[3] == 0x55u,
        "avi frame vic 16 q 2: data byte 3 [3:2] = 2, checksum 0x55");
  RkgDispHdmiQpAviFrame(0u, RKG_DISP_AVI_RANGE_FULL, 0u, Frame);
  Check(Frame[7] == 0u && Frame[6] == 0x08u,
        "avi frame vic 0: vic byte stays 0, q is still written");
  for (I = 0, Sum = 0; I < RKG_DISP_HDMIQP_AVI_BYTES; I++) {
    Sum += Frame[I];
  }
  Check((Sum & 0xFFu) == 0u, "avi frame checksum: all 17 bytes sum to 0 mod 256");

  // ---- AVI 的 VIC 规则（RkgDispHdmiQpAviVic，判序见 dispout_hdmiqp.h）：7 个原因码各至少一格。
  // 真实输入：Pixio（板上 384 字节）的 1080p60 = VIC 16、4K60 = VIC 97，论坛块声明 SCDC、Y420CMDB 列了
  // VIC，两个来源任一都算 HDMI 2.0（Linux is_hdmi2_sink 的口径）；SAMZHE（板上 EDK2 串口日志的 256 字节）
  // 的 4K30 = VIC 95 来自它的 VDB：按 Linux 口径（Y420VDB 列了 VIC）与 EDK2 口径（只看论坛块，它没有）
  // 两种 SinkHdmi20 都回 HDMI_NO_VSI、AVI 写 95。厂商信息帧本驱动不发，VsiSent 恒 0；HDMI_VSI 一支按
  // "将来发了"的取值覆盖。
  {
    RKG_DISP_EDID_INFO Px;
    RKG_DISP_EDID_INFO Sz;
    uint32_t           AviVic = 0u;
    uint32_t           Hv = 0u;
    uint32_t           Y420;

    Check(EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Px, NULL, 0u, &Count) == RKG_DISP_EDID_OK,
          "edid pixio parsed for the avi vic rule");
    Y420 = 0u;
    for (I = 0u; I < RKG_DISP_EDID_VIC_MAP_BYTES; I++) {
      if (Px.Y420VdbVic[I] != 0u || Px.Y420CmdbVic[I] != 0u) {
        Y420 = 1u;
        break;
      }
    }
    Check((Px.HfScdcPresent != 0u) && Y420 == 1u,
          "pixio sink hdmi 2.0 by the linux reading: scdc %u, y420 %u (both declared in the board edid)",
          (uint32_t)Px.HfScdcPresent, Y420);
    Check(RkgDispHdmiQpAviVic(16u, 0u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_MODE &&
          AviVic == 16u && Hv == 0u,
          "pixio 1080p60 (mode vic 16, sink hdmi 2.0, vic from the edid, no vsi): avi 16, reason mode");
    Check(RkgDispHdmiQpAviVic(97u, 0u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_MODE &&
          AviVic == 97u && Hv == 0u,
          "pixio 4k60 (mode vic 97): avi 97, reason mode");

    Check(EdidParseDefault(kEdidSamzhe, sizeof(kEdidSamzhe), &Sz, NULL, 0u, &Count) == RKG_DISP_EDID_OK,
          "edid samzhe parsed for the avi vic rule");
    Check(Sz.HasHfBlock == 0u && Sz.HfScdcPresent == 0u && Sz.CtaQs == 0u,
          "samzhe: no hdmi forum block (no scdc) and no vcdb (qs 0)");
    Y420 = 0u;
    for (I = 0u; I < RKG_DISP_EDID_VIC_MAP_BYTES; I++) {
      if (Sz.Y420VdbVic[I] != 0u || Sz.Y420CmdbVic[I] != 0u) {
        Y420 = 1u;
        break;
      }
    }
    Check(Y420 == 1u, "samzhe y420 vdb lists vic(s): hdmi 2.0 by the linux reading, 1.4 by the edk2 reading");
    Check(RkgDispHdmiQpAviVic(95u, 0u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_NO_VSI &&
          AviVic == 95u && Hv == 1u,
          "samzhe 4k30 (vic 95, sink hdmi 2.0 by the linux reading): no vendor infoframe, avi keeps 95, hdmi vic 1");
    Check(RkgDispHdmiQpAviVic(95u, 0u, 0u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_NO_VSI &&
          AviVic == 95u && Hv == 1u,
          "samzhe 4k30 with the edk2 sink reading (no forum block): vic 95 is from its edid, avi still 95");

    // HDMI 1.4b 四档 4K 与三个原因码：发了厂商信息帧写 0（HDMI_VSI），不发而 VIC 来自 VDB 写 CTA VIC
    //（HDMI_NO_VSI），不发而 VIC 不来自 EDID 写 0（HDMI_ONLY）；HDMI 1.4 显示器 + 驱动自己的模式是 HDMI14。
    Check(RkgDispHdmiQpAviVic(95u, 1u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_VSI &&
          AviVic == 0u && Hv == 1u, "vic 95 with the vendor infoframe sent: avi 0, hdmi vic 1, reason hdmi_vsi");
    Check(RkgDispHdmiQpAviVic(94u, 1u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_VSI &&
          AviVic == 0u && Hv == 2u, "vic 94 + vsi: avi 0, hdmi vic 2");
    Check(RkgDispHdmiQpAviVic(93u, 1u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_VSI &&
          AviVic == 0u && Hv == 3u, "vic 93 + vsi: avi 0, hdmi vic 3");
    Check(RkgDispHdmiQpAviVic(98u, 1u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_VSI &&
          AviVic == 0u && Hv == 4u, "vic 98 + vsi: avi 0, hdmi vic 4");
    Check(RkgDispHdmiQpAviVic(94u, 0u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_NO_VSI &&
          AviVic == 94u && Hv == 2u, "vic 94 without the vendor infoframe: avi 94, hdmi vic 2");
    Check(RkgDispHdmiQpAviVic(93u, 0u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_NO_VSI &&
          AviVic == 93u && Hv == 3u, "vic 93 without the vendor infoframe: avi 93, hdmi vic 3");
    Check(RkgDispHdmiQpAviVic(98u, 0u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_NO_VSI &&
          AviVic == 98u && Hv == 4u, "vic 98 without the vendor infoframe: avi 98, hdmi vic 4");
    Check(RkgDispHdmiQpAviVic(95u, 0u, 0u, 0u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI_ONLY &&
          AviVic == 0u && Hv == 1u,
          "a hdmi-vic-only mode (vic 95 not from the edid, no vendor infoframe): avi 0, hdmi vic 1, reason hdmi_only");
    Check(RkgDispHdmiQpAviVic(97u, 0u, 0u, 0u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_HDMI14 &&
          AviVic == 0u && Hv == 0u,
          "hdmi 1.4 sink (no scdc, no y420), vic 97 not from its edid: avi 0, reason hdmi14");

    // 边界：VIC 64（HDMI 1.4 也认）与非 0 但挡在 HDMI 14 之外的 VIC 来自 EDID；0、128、255 与原因名表。
    Check(RkgDispHdmiQpAviVic(64u, 0u, 0u, 0u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_MODE && AviVic == 64u,
          "vic 64 is inside the hdmi 1.4 range: avi 64 even on a 1.4 sink");
    Check(RkgDispHdmiQpAviVic(65u, 0u, 0u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_MODE && AviVic == 65u,
          "vic 65 from the edid on a hdmi 1.4 sink: the edid listing wins, avi 65");
    Check(RkgDispHdmiQpAviVic(0u, 0u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_NONE &&
          AviVic == 0u && Hv == 0u, "mode vic 0 (detailed or cvt timing): avi 0, reason none");
    Check(RkgDispHdmiQpAviVic(128u, 0u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_OVER127 &&
          AviVic == 0u && Hv == 0u, "mode vic 128 (beyond the 7-bit avi v2 field): avi 0, reason over127");
    Check(RkgDispHdmiQpAviVic(255u, 0u, 1u, 1u, &AviVic, &Hv) == RKG_DISP_HDMIQP_AVI_VIC_OVER127 &&
          AviVic == 0u && Hv == 0u, "mode vic 255: avi 0, reason over127");
    Check(RkgDispHdmiQpAviVic(16u, 0u, 1u, 1u, NULL, NULL) == RKG_DISP_HDMIQP_AVI_VIC_MODE,
          "null out params are accepted");
    Check(strcmp(RkgDispHdmiQpAviVicName(RKG_DISP_HDMIQP_AVI_VIC_MODE), "mode vic") == 0 &&
          strcmp(RkgDispHdmiQpAviVicName(RKG_DISP_HDMIQP_AVI_VIC_NONE), "no cta vic (detailed or cvt timing)") == 0 &&
          strcmp(RkgDispHdmiQpAviVicName(RKG_DISP_HDMIQP_AVI_VIC_OVER127), "vic above 127 needs avi version 3") == 0 &&
          strcmp(RkgDispHdmiQpAviVicName(RKG_DISP_HDMIQP_AVI_VIC_HDMI_VSI), "hdmi vic in the vendor infoframe") == 0 &&
          strcmp(RkgDispHdmiQpAviVicName(RKG_DISP_HDMIQP_AVI_VIC_HDMI_ONLY),
                 "hdmi vic 1-4 mode not from the edid: only the vendor infoframe could carry it") == 0 &&
          strcmp(RkgDispHdmiQpAviVicName(RKG_DISP_HDMIQP_AVI_VIC_HDMI_NO_VSI),
                 "hdmi vic 1-4 mode, no vendor infoframe sent: the avi keeps the cta vic") == 0 &&
          strcmp(RkgDispHdmiQpAviVicName(RKG_DISP_HDMIQP_AVI_VIC_HDMI14),
                 "hdmi 1.4 sink: vic above 64 not from its edid") == 0 &&
          strcmp(RkgDispHdmiQpAviVicName(RKG_DISP_HDMIQP_AVI_VIC_WHY_COUNT), "unknown") == 0 &&
          strcmp(RkgDispHdmiQpAviVicName(RKG_DISP_HDMIQP_AVI_VIC_WHY_COUNT + 9u), "unknown") == 0,
          "avi vic reason names: all seven codes print by name, out-of-range values print unknown");

    // 改后 4K60 的整帧（RGB、Q 2：Pixio 的 QS 1 按现有规则写全范围）：校验和 0x04；HDR 打开色度写 BT.2020
    // 时数据字节 2/3 是 0xc0/0x68、校验和 0xe4。改前板上那一帧挑中的详细时序没有 VIC：vic 0、校验和 0x65
    //（开发板实测）。SAMZHE 的 4K30（VIC 95、QS 0 → 有限范围）校验和 0x0a。
    RkgDispHdmiQpAviFrameEx(97u, RKG_DISP_AVI_RANGE_FULL, RKG_DISP_WIRE_RGB, 0u, 0u,
                            RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE, Frame);
    memset(Want, 0, sizeof(Want));
    Want[0] = 0x82u;
    Want[1] = 0x02u;
    Want[2] = 0x0Du;
    Want[3] = 0x04u;
    Want[4] = 0x02u;
    Want[6] = 0x08u;
    Want[7] = 97u;
    Check(memcmp(Frame, Want, sizeof(Want)) == 0,
          "avi frame vic 97 q 2 rgb: 17 bytes byte for byte (type 0x82 len 13, checksum 0x04, the 4k60 avi after the fix)");
    RkgDispHdmiQpAviFrameEx(97u, RKG_DISP_AVI_RANGE_FULL, RKG_DISP_WIRE_RGB, 0u, 0u,
                            RKG_DISP_HDMIQP_AVI_COLORIMETRY_BT2020, Frame);
    Check(Frame[RKG_DISP_HDMIQP_AVI_C_IDX] == 0xC0u && Frame[RKG_DISP_HDMIQP_AVI_Q_IDX] == 0x68u &&
          Frame[3] == 0xE4u,
          "avi frame vic 97 q 2 with bt.2020 chroma: c/ec bytes 0xc0/0x68, checksum 0xe4 (hdr open)");
    RkgDispHdmiQpAviFrame(0u, RKG_DISP_AVI_RANGE_FULL, 0u, Frame);
    Check(Frame[7] == 0u && Frame[3] == 0x65u,
          "avi frame vic 0 q 2: checksum 0x65 (the board 4k60 frame before the fix, the picked dtd has no vic)");
    RkgDispHdmiQpAviFrame(95u, RKG_DISP_AVI_RANGE_LIMITED, 0u, Frame);
    Check(Frame[7] == 95u && Frame[6] == 0x04u && Frame[3] == 0x0Au,
          "avi frame vic 95 q 1: checksum 0x0a (samzhe 4k30, qs 0 keeps limited range)");
    RkgDispHdmiQpAviFrame(97u, RKG_DISP_AVI_RANGE_FULL, 0u, Frame);
    for (I = 0, Sum = 0; I < RKG_DISP_HDMIQP_AVI_BYTES; I++) {
      Sum += Frame[I];
    }
    Check((Sum & 0xFFu) == 0u && Frame[7] == 97u,
          "avi frame vic 97: all 17 bytes still sum to 0 mod 256");
  }

  // ---- 从 5 个字还原 Q 与 VIC（第一个口的固件帧只读日志用） ----
  RkgDispHdmiQpAviFrame(16u, RKG_DISP_AVI_RANGE_FULL, 0u, Frame);
  Words[0] = ((uint32_t)Frame[1] << 8) | ((uint32_t)Frame[2] << 16);
  for (I = 0; I < 4u; I++) {
    Words[1u + I] = 0;
    for (J = 0; J < 4u; J++) {
      uint32_t Idx = 3u + I * 4u + J;

      if (Idx < RKG_DISP_HDMIQP_AVI_BYTES) {
        Words[1u + I] |= (uint32_t)Frame[Idx] << (8u * J);
      }
    }
  }
  Check(RkgDispCalcAviQFromContents(Words, &Vic, &Q) == 1u && Vic == 16u && Q == RKG_DISP_AVI_RANGE_FULL,
        "avi contents words: VIC 16 and q 2 are recovered from pkt_avi_contents0..4");
  Check(RkgDispCalcAviQFromContents(NULL, &Vic, &Q) == 0u, "avi contents words: null input is rejected");
}

// =====================================================================================================================
// DSP-TOP-STIM target content type：AVI 的 IT 内容位与 CN 字节
// =====================================================================================================================
// 基准是开发板上第二个口的那一帧：VIC 16、Q 缺省时校验和 0x5d，Q = 2（全范围）时 0x55。内容类型分两处写：
// ITC 在数据字节 3（缓冲下标 6）的 bit7，与 Q 同字节，Q = 2 时为 0x88；CN 是 2 位，在数据字节 5（缓冲下标 8）
// 的 [5:4]，四档字节是 0x00、0x10、0x20、0x30。数据字节 2（下标 5）保持 0。校验和各减 0x10：0xD5、0xC5、0xB5、0xA5。
void
TestAviContent (void)
{
  uint8_t  Frame[RKG_DISP_HDMIQP_AVI_BYTES];
  uint32_t I;
  uint32_t Sum;

  Section("DSP-TOP-STIM target content type");

  // 没有内容类型时 ITC 与 CN 都写 0：数据字节 3 只有 Q = 2，数据字节 2 与 5 保持 0，与板上那一帧逐字节相同。
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_FULL, RKG_DISP_WIRE_RGB, 0u, 0u,
                          RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE, Frame);
  Check(Frame[RKG_DISP_HDMIQP_AVI_Q_IDX] == 0x08u && Frame[5] == 0u && Frame[RKG_DISP_HDMIQP_AVI_CN_IDX] == 0u &&
        Frame[3] == 0x55u,
        "avi vic 16 q 2 without content type: itc 0 cn 0, data bytes 2 and 5 stay 0, checksum 0x55 (the board frame)");

  // 四个内容类型：ITC = 1、CN = 0～3；其余字节不变，校验和随 ITC 的 0x80 与 CN 字节各档减 0x10。
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_FULL, RKG_DISP_WIRE_RGB, 1u,
                          RkgDispHdmiQpAviContentCn(RKG_DISP_CONTENT_GRAPHICS),
                          RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE, Frame);
  Check(Frame[RKG_DISP_HDMIQP_AVI_Q_IDX] == 0x88u && Frame[RKG_DISP_HDMIQP_AVI_CN_IDX] == 0x00u && Frame[5] == 0u &&
        Frame[3] == 0xD5u,
        "content graphics: itc 1 in data byte 3 (0x88), cn 0 (byte 0x00), checksum 0xd5");
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_FULL, RKG_DISP_WIRE_RGB, 1u,
                          RkgDispHdmiQpAviContentCn(RKG_DISP_CONTENT_PHOTO),
                          RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE, Frame);
  Check(Frame[RKG_DISP_HDMIQP_AVI_Q_IDX] == 0x88u && Frame[RKG_DISP_HDMIQP_AVI_CN_IDX] == 0x10u && Frame[5] == 0u &&
        Frame[3] == 0xC5u,
        "content photo: cn 1 in data byte 5 (0x10), checksum 0xc5");
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_FULL, RKG_DISP_WIRE_RGB, 1u,
                          RkgDispHdmiQpAviContentCn(RKG_DISP_CONTENT_CINEMA),
                          RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE, Frame);
  Check(Frame[RKG_DISP_HDMIQP_AVI_Q_IDX] == 0x88u && Frame[RKG_DISP_HDMIQP_AVI_CN_IDX] == 0x20u && Frame[5] == 0u &&
        Frame[3] == 0xB5u,
        "content cinema: cn 2 in data byte 5 (0x20), checksum 0xb5");
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_FULL, RKG_DISP_WIRE_RGB, 1u,
                          RkgDispHdmiQpAviContentCn(RKG_DISP_CONTENT_GAME),
                          RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE, Frame);
  Check(Frame[RKG_DISP_HDMIQP_AVI_Q_IDX] == 0x88u && Frame[RKG_DISP_HDMIQP_AVI_CN_IDX] == 0x30u && Frame[5] == 0u &&
        Frame[3] == 0xA5u,
        "content game: cn 3 in data byte 5 (0x30), checksum 0xa5");
  for (I = 0, Sum = 0; I < RKG_DISP_HDMIQP_AVI_BYTES; I++) {
    Sum += Frame[I];
  }
  Check((Sum & 0xFFu) == 0u, "content game: all 17 bytes still sum to 0 mod 256");

  // 没有请求过与不认识的编号都按图形（CN = 0）；0x30 的掩码不会把上面的位带进帧。
  Check(RkgDispHdmiQpAviContentCn(RKG_DISP_CONTENT_NONE) == RKG_DISP_CONTENT_GRAPHICS &&
        RkgDispHdmiQpAviContentCn(RKG_DISP_CONTENT_COUNT) == RKG_DISP_CONTENT_GRAPHICS &&
        RkgDispHdmiQpAviContentCn(0xFFFFFFFFu) == RKG_DISP_CONTENT_GRAPHICS,
        "no request and undefined content types fall back to graphics (cn 0)");

  // 内容类型与线路编码各占自己的字节：4:2:0 的 Y 字段 0x62、ITC 的 0x88 与影院的 CN 字节 0x20 同时在。
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_FULL, RKG_DISP_WIRE_YUV420, 1u,
                          RkgDispHdmiQpAviContentCn(RKG_DISP_CONTENT_CINEMA),
                          RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE, Frame);
  Check(Frame[RKG_DISP_HDMIQP_AVI_Y_IDX] == 0x62u && Frame[RKG_DISP_HDMIQP_AVI_Q_IDX] == 0x88u &&
        Frame[RKG_DISP_HDMIQP_AVI_CN_IDX] == 0x20u,
        "yuv420 with cinema: the y field 0x62, itc 1 and the cn byte 0x20 all survive");

  // 系统值 → 内容类型：GRAPHICS(1) = 图形、VIDEO(2) = 影院；未初始化(0)、未指定(255) 与其他值按图形。
  Check(RkgDispCalcTargetContent(1u) == RKG_DISP_CONTENT_GRAPHICS &&
        RkgDispCalcTargetContent(2u) == RKG_DISP_CONTENT_CINEMA &&
        RkgDispCalcTargetContent(0u) == RKG_DISP_CONTENT_GRAPHICS &&
        RkgDispCalcTargetContent(255u) == RKG_DISP_CONTENT_GRAPHICS &&
        RkgDispCalcTargetContent(3u) == RKG_DISP_CONTENT_GRAPHICS,
        "ddi content type: graphics -> graphics, video -> cinema, uninitialized / not specified / undefined -> graphics");
  Check(strcmp(RkgDispCalcDdiContentName(0u), "uninitialized") == 0 &&
        strcmp(RkgDispCalcDdiContentName(1u), "graphics") == 0 &&
        strcmp(RkgDispCalcDdiContentName(2u), "video") == 0 &&
        strcmp(RkgDispCalcDdiContentName(255u), "not specified") == 0 &&
        strcmp(RkgDispCalcDdiContentName(3u), "unknown") == 0,
        "ddi content type names: uninitialized / graphics / video / not specified / unknown");
  Check(strcmp(RkgDispCalcContentName(RKG_DISP_CONTENT_GRAPHICS), "graphics") == 0 &&
        strcmp(RkgDispCalcContentName(RKG_DISP_CONTENT_PHOTO), "photo") == 0 &&
        strcmp(RkgDispCalcContentName(RKG_DISP_CONTENT_CINEMA), "cinema") == 0 &&
        strcmp(RkgDispCalcContentName(RKG_DISP_CONTENT_GAME), "game") == 0 &&
        strcmp(RkgDispCalcContentName(RKG_DISP_CONTENT_NONE), "not set") == 0 &&
        strcmp(RkgDispCalcContentName(9u), "unknown") == 0,
        "content type names: graphics / photo / cinema / game / not set / unknown");

  // 适用范围：第二个口一律发；第一个口只在 FirstPortModeset 非 0 时发；端口号越界不发。
  Check(RkgDispCalcContentApplies(RKG_DISP_PORT1, 0u) == 1u &&
        RkgDispCalcContentApplies(RKG_DISP_PORT1, 1u) == 1u &&
        RkgDispCalcContentApplies(RKG_DISP_PORT0, 0u) == 0u &&
        RkgDispCalcContentApplies(RKG_DISP_PORT0, 1u) == 1u &&
        RkgDispCalcContentApplies(2u, 1u) == 0u,
        "content applies: port 1 always, port 0 only with FirstPortModeset set, a bad port never");
}

// =====================================================================================================================
// DSP-HDR-HDR10 hdr10 infoframe：DRM 静态元数据信息帧、元数据收取与 AVI 的 BT.2020 色度
// =====================================================================================================================
// DRM 帧的基准取 Pixio 的 EDID：原色 10 位编码 689/322、277/656、151/36、白点 318/316，按 0.00002 单位
// 四舍五入换成 33643/15723、13525/32031、7373/1758、15527/15430；最大母版亮度 617、最小 1297（EDID 的
// 亮度码 0x74 与 0x25 换成 1 与 0.0001 cd/m²，见 hdr10-signaling/design.md 的类型 19 一节）。
// 期望帧逐字节写死，校验和 0x6e。AVI 的 BT.2020 色度：数据字节 2 的 C = 3（0xc0），数据字节 3 的 EC = 6
// （0x60）；VIC 16、Q 缺省时校验和从 0x5d 变成 0x3d，与 Q = 2、ITC = 1 同字节时是 0xe8、校验和 0xb5。
void
TestHdr10Infoframe (void)
{
  static const uint8_t Want[RKG_DISP_DRM_IF_BYTES] = {
      0x87u, 0x01u, 0x1Au, 0x6Eu, 0x02u, 0x00u, 0x6Bu, 0x83u, 0x6Bu, 0x3Du,
      0xD5u, 0x34u, 0x1Fu, 0x7Du, 0xCDu, 0x1Cu, 0xDEu, 0x06u, 0xA7u, 0x3Cu,
      0x46u, 0x3Cu, 0x69u, 0x02u, 0x11u, 0x05u, 0x00u, 0x00u, 0x00u, 0x00u,
  };
  uint8_t                 Frame[RKG_DISP_DRM_IF_BYTES];
  uint8_t                 Avi[RKG_DISP_HDMIQP_AVI_BYTES];
  uint8_t                 AviBase[RKG_DISP_HDMIQP_AVI_BYTES];
  RKG_DISP_HDR10_METADATA Meta;
  RKG_DISP_HDR10_METADATA Got;
  uint32_t                I;
  uint32_t                Sum;

  Section("DSP-HDR-HDR10 hdr10 infoframe");

  // ---- 缺省帧：EOTF = 2、描述符类型 1、载荷全 0，校验和 0x5c ----
  memset(Frame, 0xA5, sizeof(Frame));
  RkgDispHdmiQpDrmFrame(NULL, Frame);
  for (I = 6u; I < RKG_DISP_DRM_IF_BYTES; I++) {
    if (Frame[I] != 0u) {
      break;
    }
  }
  Check(Frame[0] == 0x87u && Frame[1] == 0x01u && Frame[2] == 0x1Au && Frame[3] == 0x5Cu && Frame[4] == 0x02u &&
        Frame[5] == 0x00u && I == RKG_DISP_DRM_IF_BYTES,
        "drm default frame: type 0x87 version 1 length 26, eotf 2, descriptor type 1, payload all 0, checksum 0x5c");

  // ---- Pixio 的 HDR10 元数据：逐字节核对，校验和 0x6e ----
  memset(&Meta, 0, sizeof(Meta));
  Meta.RedPrimary[0] = 33643u;
  Meta.RedPrimary[1] = 15723u;
  Meta.GreenPrimary[0] = 13525u;
  Meta.GreenPrimary[1] = 32031u;
  Meta.BluePrimary[0] = 7373u;
  Meta.BluePrimary[1] = 1758u;
  Meta.WhitePoint[0] = 15527u;
  Meta.WhitePoint[1] = 15430u;
  Meta.MaxMasteringLuminance = 617u;
  Meta.MinMasteringLuminance = 1297u;
  Meta.MaxContentLightLevel = 0u;
  Meta.MaxFrameAverageLightLevel = 0u;
  RkgDispHdmiQpDrmFrame(&Meta, Frame);
  Check(memcmp(Frame, Want, sizeof(Want)) == 0,
        "drm frame pixio: rgb primaries 689/322 277/656 151/36, white 318/316, max mastering 617, checksum 0x6e");
  for (I = 0u, Sum = 0u; I < RKG_DISP_DRM_IF_BYTES; I++) {
    Sum += Frame[I];
  }
  Check((Sum & 0xFFu) == 0u, "drm frame pixio: all 30 bytes sum to 0 mod 256");

  // ---- 超出 16 位的值截到 0xFFFF；16 位字段原样 ----
  Meta.MaxMasteringLuminance = 0x00012345u;
  Meta.MinMasteringLuminance = 0xFFFF0000u;
  Meta.MaxContentLightLevel = 0xFFFFu;
  Meta.MaxFrameAverageLightLevel = 0x1234u;
  RkgDispHdmiQpDrmFrame(&Meta, Frame);
  Check(Frame[22] == 0xFFu && Frame[23] == 0xFFu && Frame[24] == 0xFFu && Frame[25] == 0xFFu &&
        Frame[26] == 0xFFu && Frame[27] == 0xFFu && Frame[28] == 0x34u && Frame[29] == 0x12u,
        "drm frame: 32-bit luminance values above 16 bits are clipped to 0xffff, 16-bit fields pass through");

  // ---- 元数据收取：Type = 1、Size = 28 收下；Type = 0 清回缺省；其余不收且不写输出 ----
  Check(sizeof(RKG_DISP_HDR10_METADATA) == 28u, "hdr10 metadata structure is 28 bytes");
  memset(&Got, 0xA5, sizeof(Got));
  Check(RkgDispHdmiQpHdrMetaTake(1u, 28u, &Meta, &Got) == RKG_DISP_HDR_META_OK &&
        memcmp(&Got, &Meta, sizeof(Meta)) == 0,
        "metadata take: type 1 size 28 is copied field for field");
  memset(&Got, 0xA5, sizeof(Got));
  Check(RkgDispHdmiQpHdrMetaTake(0u, 0u, NULL, &Got) == RKG_DISP_HDR_META_DEFAULT &&
        Got.RedPrimary[0] == 0u && Got.MaxMasteringLuminance == 0u && Got.MaxFrameAverageLightLevel == 0u,
        "metadata take: type 0 clears the stored metadata back to the default");
  memset(&Got, 0xA5, sizeof(Got));
  Check(RkgDispHdmiQpHdrMetaTake(1u, 0u, &Meta, &Got) == RKG_DISP_HDR_META_BAD_SIZE &&
        Got.RedPrimary[0] == 0xA5A5u,
        "metadata take: size 0 is rejected and the output is untouched");
  memset(&Got, 0xA5, sizeof(Got));
  Check(RkgDispHdmiQpHdrMetaTake(1u, 27u, &Meta, &Got) == RKG_DISP_HDR_META_BAD_SIZE &&
        Got.RedPrimary[0] == 0xA5A5u && Got.MaxFrameAverageLightLevel == 0xA5A5u,
        "metadata take: size 27 is rejected and the output is untouched");
  memset(&Got, 0xA5, sizeof(Got));
  Check(RkgDispHdmiQpHdrMetaTake(1u, 29u, &Meta, &Got) == RKG_DISP_HDR_META_BAD_SIZE &&
        Got.RedPrimary[0] == 0xA5A5u,
        "metadata take: size 29 is rejected and the output is untouched");
  memset(&Got, 0xA5, sizeof(Got));
  Check(RkgDispHdmiQpHdrMetaTake(1u, 28u, NULL, &Got) == RKG_DISP_HDR_META_BAD_DATA &&
        Got.RedPrimary[0] == 0xA5A5u,
        "metadata take: a null pointer with size 28 is rejected and the output is untouched");
  memset(&Got, 0xA5, sizeof(Got));
  Check(RkgDispHdmiQpHdrMetaTake(2u, 28u, &Meta, &Got) == RKG_DISP_HDR_META_BAD_TYPE &&
        RkgDispHdmiQpHdrMetaTake(3u, 28u, &Meta, &Got) == RKG_DISP_HDR_META_BAD_TYPE &&
        RkgDispHdmiQpHdrMetaTake(0xFFFFFFFFu, 28u, &Meta, &Got) == RKG_DISP_HDR_META_BAD_TYPE &&
        Got.RedPrimary[0] == 0xA5A5u,
        "metadata take: hdr10+ (2), undefined (3) and 0xffffffff are rejected as types");
  Check(RkgDispHdmiQpHdrMetaTake(1u, 28u, &Meta, NULL) == RKG_DISP_HDR_META_BAD_ARG,
        "metadata take: a null output buffer is rejected");
  Check(strcmp(RkgDispHdmiQpHdrMetaName(RKG_DISP_HDR_META_OK), "accepted") == 0 &&
        strcmp(RkgDispHdmiQpHdrMetaName(RKG_DISP_HDR_META_DEFAULT), "type 0: back to the default frame") == 0 &&
        strcmp(RkgDispHdmiQpHdrMetaName(RKG_DISP_HDR_META_BAD_TYPE), "not hdr10 metadata (type is not 1)") == 0 &&
        strcmp(RkgDispHdmiQpHdrMetaName(RKG_DISP_HDR_META_BAD_SIZE), "hdr10 metadata size is not 28 bytes") == 0 &&
        strcmp(RkgDispHdmiQpHdrMetaName(RKG_DISP_HDR_META_BAD_DATA), "hdr10 metadata pointer is null") == 0 &&
        strcmp(RkgDispHdmiQpHdrMetaName(RKG_DISP_HDR_META_BAD_ARG), "metadata output buffer is null") == 0 &&
        strcmp(RkgDispHdmiQpHdrMetaName(RKG_DISP_HDR_META_COUNT), "unknown") == 0,
        "metadata take: every reason code has an english name, the first undefined one says unknown");

  // ---- 真实输入：SDK 的 D3DDDI_HDR_METADATA_HDR10 原样喂进收取函数 ----
  {
    D3DDDI_HDR_METADATA_HDR10 Sdk;

    memset(&Sdk, 0, sizeof(Sdk));
    Sdk.RedPrimary[0] = 33643u;
    Sdk.RedPrimary[1] = 15723u;
    Sdk.GreenPrimary[0] = 13525u;
    Sdk.GreenPrimary[1] = 32031u;
    Sdk.BluePrimary[0] = 7373u;
    Sdk.BluePrimary[1] = 1758u;
    Sdk.WhitePoint[0] = 15527u;
    Sdk.WhitePoint[1] = 15430u;
    Sdk.MaxMasteringLuminance = 617u;
    Sdk.MinMasteringLuminance = 1297u;
    Check(sizeof(Sdk) == 28u && sizeof(RKG_DISP_HDR10_METADATA) == 28u, "sdk hdr10 metadata is 28 bytes too");
    memset(&Got, 0xA5, sizeof(Got));
    Check(RkgDispHdmiQpHdrMetaTake(1u, (uint32_t)sizeof(Sdk), &Sdk, &Got) == RKG_DISP_HDR_META_OK &&
          memcmp(&Got, &Sdk, sizeof(Sdk)) == 0,
          "metadata take: the sdk D3DDDI_HDR_METADATA_HDR10 is accepted as is and copied byte for byte");
  }

  // ---- AVI 的 BT.2020 色度：数据字节 2 的 C = 3、数据字节 3 的 EC = 6 ----
  RkgDispHdmiQpAviFrame(16u, RKG_DISP_AVI_RANGE_DEFAULT, RKG_DISP_WIRE_RGB, AviBase);
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_DEFAULT, RKG_DISP_WIRE_RGB, 0u, 0u,
                          RKG_DISP_HDMIQP_AVI_COLORIMETRY_BT2020, Avi);
  Check(Avi[RKG_DISP_HDMIQP_AVI_C_IDX] == 0xC0u && Avi[RKG_DISP_HDMIQP_AVI_Q_IDX] == 0x60u && Avi[3] == 0x3Du,
        "avi bt2020: c 3 in data byte 2 (0xc0), ec 6 in data byte 3 (0x60), checksum 0x3d");
  for (I = 0u, Sum = 0u; I < RKG_DISP_HDMIQP_AVI_BYTES; I++) {
    Sum += Avi[I];
  }
  Check((Sum & 0xFFu) == 0u && Avi[0] == AviBase[0] && Avi[1] == AviBase[1] && Avi[2] == AviBase[2] &&
        Avi[4] == AviBase[4] && Avi[7] == AviBase[7],
        "avi bt2020: all 17 bytes sum to 0 mod 256, type/version/length/vic and the y field are unchanged");

  // C 与 EC 与 Q、ITC、CN 各占自己的位：Q = 2、ITC = 1、图形时数据字节 3 是 0xe8，校验和 0xb5。
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_FULL, RKG_DISP_WIRE_RGB, 1u,
                          RkgDispHdmiQpAviContentCn(RKG_DISP_CONTENT_GRAPHICS),
                          RKG_DISP_HDMIQP_AVI_COLORIMETRY_BT2020, Avi);
  Check(Avi[RKG_DISP_HDMIQP_AVI_C_IDX] == 0xC0u && Avi[RKG_DISP_HDMIQP_AVI_Q_IDX] == 0xE8u && Avi[3] == 0xB5u,
        "avi bt2020 with q 2 and itc 1: c 0xc0, data byte 3 0xe8 (ec 0x60, itc 0x80, q 0x08), checksum 0xb5");

  // 0 与未定义值都不写 C 与 EC：帧与不带色度的逐字节相同。
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_DEFAULT, RKG_DISP_WIRE_RGB, 0u, 0u,
                          RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE, Avi);
  Check(memcmp(Avi, AviBase, sizeof(Avi)) == 0, "avi colorimetry 0: byte for byte the frame without colorimetry");
  RkgDispHdmiQpAviFrameEx(16u, RKG_DISP_AVI_RANGE_DEFAULT, RKG_DISP_WIRE_RGB, 0u, 0u, 2u, Avi);
  Check(memcmp(Avi, AviBase, sizeof(Avi)) == 0, "avi colorimetry 2 (undefined): treated as 0, the frame is unchanged");
}

// =====================================================================================================================
// DSP-HDR-HDR10 drm infoframe：DRM 静态元数据信息帧的八个字、使能位、第一个口的白名单与快照掩码
// =====================================================================================================================
// 打包照 dw-hdmi-qp 的 dw_hdmi_qp_write_infoframe：第一个字是版本与长度（类型 0x87 由硬件固定，不写），之后从
// 校验和起每 4 字节一个字，最后一字只放 3 个字节、高字节为 0。基准帧取 D115 的 Pixio 帧（校验和 0x6e），八个字
// 逐字钉住。第一个口的白名单只多这八个字；快照项 PKT_EN 的掩码含 bit17，保存值 bit17 为 0 时写回把信息帧停掉。
void
TestDrmInfoframe (void)
{
  static const uint32_t kWantVal[8] = { 0x001A0100u, 0x6B00026Eu, 0xD53D6B83u, 0xCD7D1F34u,
                                        0xA706DE1Cu, 0x693C463Cu, 0x00051102u, 0x00000000u };
  RKG_DISP_BASE_WRITE       Plan[8];
  RKG_DISP_SNAP_ITEM        It;
  RKG_DISP_HDR10_METADATA   Meta;
  uint8_t                   Frame[RKG_DISP_DRM_IF_BYTES];
  uint32_t                  I;
  uint32_t                  N;
  uint32_t                  Bad;

  Section("DSP-HDR-HDR10 drm infoframe");

  // ---- Pixio 的帧：八个字逐字核对（第一字 0x001a0100 = 版本 1 与长度 26）----
  memset(&Meta, 0, sizeof(Meta));
  Meta.RedPrimary[0] = 33643u;
  Meta.RedPrimary[1] = 15723u;
  Meta.GreenPrimary[0] = 13525u;
  Meta.GreenPrimary[1] = 32031u;
  Meta.BluePrimary[0] = 7373u;
  Meta.BluePrimary[1] = 1758u;
  Meta.WhitePoint[0] = 15527u;
  Meta.WhitePoint[1] = 15430u;
  Meta.MaxMasteringLuminance = 617u;
  Meta.MinMasteringLuminance = 1297u;
  RkgDispHdmiQpDrmFrame(&Meta, Frame);
  N = RkgDispCalcDrmWriteTable(Frame, Plan, 8u);
  Check(N == 8u, "drm write table: eight words");
  for (I = 0u; I < 8u; I++) {
    Check(Plan[I].Off == RKG_DISP_HDMIQP_DRMI_CONTENTS0 + 4u * I && Plan[I].Val == kWantVal[I],
          "drm word %u at 0x%03x: got 0x%08x want 0x%08x", I, Plan[I].Off, Plan[I].Val, kWantVal[I]);
  }

  // ---- 缺省帧：头 0x87 0x01 0x1a、校验和 0x5c，之后全 0；第一字仍是版本与长度 ----
  RkgDispHdmiQpDrmFrame(NULL, Frame);
  N = RkgDispCalcDrmWriteTable(Frame, Plan, 8u);
  Check(N == 8u && Plan[0].Off == 0xC60u && Plan[0].Val == 0x001A0100u && Plan[1].Val == 0x0000025Cu &&
        Plan[2].Val == 0u && Plan[7].Val == 0u,
        "drm default frame: word0 0x001a0100, word1 0x0000025c (checksum 0x5c), the rest 0");

  // ---- 容量不足与空指针：回 0，一笔都不写 ----
  Check(RkgDispCalcDrmWriteTable(Frame, Plan, 7u) == 0u && RkgDispCalcDrmWriteTable(NULL, Plan, 8u) == 0u &&
        RkgDispCalcDrmWriteTable(Frame, NULL, 8u) == 0u,
        "drm write table: max below 8 or a null pointer returns 0 and writes nothing");

  // ---- 使能位：只动 bit17，其余位原样保留 ----
  Check(RkgDispCalcDrmPktEn(0x00003008u, 1u) == 0x00023008u &&
        RkgDispCalcDrmPktEn(0x00023008u, 0u) == 0x00003008u &&
        RkgDispCalcDrmPktEn(0xFFFFFFFFu, 0u) == 0xFFFDFFFFu &&
        RkgDispCalcDrmPktEn(0xFFFFFFFFu, 1u) == 0xFFFFFFFFu,
        "drm pkt_en: bit17 set or cleared, every other bit kept");

  // ---- 第一个口的白名单恰好放行八个字：0xc60..0xc7c 读写都过，前后两个偏移不认识 ----
  Bad = 0u;
  for (I = 0u; I < 8u; I++) {
    if (RkgDispCalcHdmi0Access(0xC60u + 4u * I, 0u) != RKG_DISP_HDMI0_ACCESS_OK ||
        RkgDispCalcHdmi0Access(0xC60u + 4u * I, 1u) != RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 0u && RkgDispCalcHdmi0Access(0xC5Cu, 0u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN &&
        RkgDispCalcHdmi0Access(0xC80u, 1u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN,
        "hdmi0 whitelist: exactly the eight drm words 0xc60..0xc7c pass both ways, 0xc5c and 0xc80 do not");
  // 0xc00..0xcff 里可写的是这八个字与音频信息帧的三个只写字 0xc20..0xc28（音频配置用），共 11 个。
  Bad = 0u;
  for (I = 0xC00u; I <= 0xCFFu; I += 4u) {
    if (RkgDispCalcHdmi0Access(I, 1u) == RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 11u, "hdmi0 whitelist: %u writable offsets in 0xc00..0xcff, want the eight drm words and the three "
        "audio infoframe words 0xc20..0xc28; the vsi words are below 0xc00 and are pinned with the avi range", Bad);
  // VSI 在 0xb 段：这一段可写的是 AVI 五个字加 VSI 三个内容字，共 8 个；前后边界逐点在上面核对。
  Bad = 0u;
  for (I = 0xB00u; I <= 0xBFFu; I += 4u) {
    if (RkgDispCalcHdmi0Access(I, 1u) == RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 8u, "hdmi0 whitelist: %u writable offsets in 0xb00..0xbff, want five avi words and three vsi words", Bad);

  // ---- 快照项：PKT_EN 的掩码含 bit17；保存值 bit17 为 0 时写回值与起点相同，当前值 bit17 为 1 时被清掉 ----
  Check(RkgDispCalcSnapItem(34u, &It) == 1u && It.Off == 0xAA8u && It.Mask == 0x0002B10Eu &&
        (It.Mask & (1u << 17)) != 0u,
        "snapshot item 34 pkt_en: mask 0x%08x includes the drmi enable bit17", It.Mask);
  Check(RkgDispCalcSnapMerge(0x00003008u, 0x00003008u, 0x00023008u) == 0x00003008u,
        "pkt_en write back with saved bit17 = 0 and current bit17 = 0: the same value as before DSP.T13");
  Check(RkgDispCalcSnapMerge(0x00023008u, 0x00003008u, 0x00023008u) == 0x00003008u,
        "pkt_en write back with saved bit17 = 0 and current bit17 = 1: the infoframe is stopped");
}

// =====================================================================================================================
// DPA-OUT-HDR：目标 2（DP）的 HDR10——组 2 的 SDP 载荷、输出色彩空间切换与换模式比较、元数据重写
// =====================================================================================================================
// 组 2 的帧取 D115 的三条真实用例（缺省帧、Pixio 元数据、超出 16 位被截断的那一条），各包一遍并核对 DB2～DB27
// 与帧的第 4～29 字节逐字节相同。换模式比较的三条：点亮时记下的色彩空间 0、本次 12 → 换模式；未点亮 → 不比较，
// 只等下一次点亮；12 → 12 → 不动。系统送来的不支持取值（4、30、31）与两个 HDMI 口同一组输入，逐个核对拒绝码与
// 字段。元数据重写按序号四种输入：0、等于已写、等于已试、新序号。
void
TestDpHdr10 (void)
{
  RKG_DISP_HDR10_METADATA   Meta;
  uint8_t                   Frame[RKG_DISP_DRM_IF_BYTES];
  RKG_DISP_SET_TIMING_IN    In;
  RKG_DISP_SET_TIMING_OUT   Out;
  RKG_DISP_SET_TIMING_REJECT Rej;
  uint32_t                  Words[RKG_DP_SDP_BANK_WORDS];
  uint32_t                  I;
  uint32_t                  Bad;

  Section("DPA-OUT-HDR");

  // ---- DB2～DB27 与帧的第 4～29 字节逐字节相同：DB0/DB1 是帧的版本与长度（这里版本 1、长度 26），帧的校验和
  //     不进 SDP。三条帧都用 RkgDispHdmiQpDrmFrame 造，与 D115 的期望逐字节相同。----
  memset(&Meta, 0, sizeof(Meta));
  Meta.RedPrimary[0] = 33643u;
  Meta.RedPrimary[1] = 15723u;
  Meta.GreenPrimary[0] = 13525u;
  Meta.GreenPrimary[1] = 32031u;
  Meta.BluePrimary[0] = 7373u;
  Meta.BluePrimary[1] = 1758u;
  Meta.WhitePoint[0] = 15527u;
  Meta.WhitePoint[1] = 15430u;
  Meta.MaxMasteringLuminance = 617u;
  Meta.MinMasteringLuminance = 1297u;
  for (I = 0u; I < 3u; I++) {
    const RKG_DISP_HDR10_METADATA *Src = (I == 0u) ? NULL : &Meta;
    uint32_t                      K;

    if (I == 2u) {
      // 第三条：超 16 位的亮度与内容亮度被截到 0xFFFF，帧的载荷因此与 Pixio 那一条不同
      Meta.MaxMasteringLuminance = 0x00012345u;
      Meta.MinMasteringLuminance = 0xFFFF0000u;
      Meta.MaxContentLightLevel = 0xFFFFu;
      Meta.MaxFrameAverageLightLevel = 0x1234u;
    }
    RkgDispHdmiQpDrmFrame(Src, Frame);
    Bad = 0u;
    if (RkgDpCalcHdrSdp(Frame, Words) == 1) {
      if (Words[0] != 0x4C1D8700u || (Words[1] & 0xFFFFu) != ((uint32_t)Frame[1] | ((uint32_t)Frame[2] << 8))) {
        Bad++;
      }
      for (K = 2u; K < 28u; K++) {
        uint32_t got = (Words[1u + (K / 4u)] >> (8u * (K % 4u))) & 0xFFu;

        if (got != (uint32_t)Frame[K + 2u]) {
          Bad++;
        }
      }
      if (Words[8] != 0u) {
        Bad++;
      }
    } else {
      Bad++;
    }
    Check(Bad == 0u, "hdr sdp frame %u: db0/db1 are the version and length, db2..db27 are frame bytes 4..29 byte for "
          "byte, word 8 is 0 (%u mismatch, checksum 0x%02x not carried)", I, Bad, Frame[3]);
  }

  // 帧的校验和（第 3 字节）不进 SDP：改它九个字不变
  RkgDispHdmiQpDrmFrame(&Meta, Frame);
  RkgDpCalcHdrSdp(Frame, Words);
  Frame[3] = (uint8_t)(Frame[3] ^ 0xFFu);
  {
    uint32_t Again[RKG_DP_SDP_BANK_WORDS];

    RkgDpCalcHdrSdp(Frame, Again);
    Bad = 0u;
    for (I = 0u; I < RKG_DP_SDP_BANK_WORDS; I++) {
      if (Again[I] != Words[I]) {
        Bad++;
      }
    }
    Check(Bad == 0u, "hdr sdp: flipping the checksum byte changes none of the nine words (%u differ)", Bad);
  }
  RkgDispHdmiQpDrmFrame(&Meta, Frame);

  // ---- 换模式比较：同一条模式、同一个编码与位深，只有输出色彩空间 0 → 12 也要换模式（提交里三样都相同才不动硬件，
  //     判定与 RkgDispCommitDpMode 相同）----
  Check(RkgDispCalcDpWireSame(RKG_DISP_WIRE_YUV422, 8u, RKG_DISP_WIRE_YUV422, 8u) == 1u &&
        RkgDpCalcCsRedo(RKG_DP_CS_HDR, RKG_DP_CS_SDR) == 1u,
        "target 2 lit, cs 0 -> 12 on the same wire: the mode is set again");
  Check(RkgDispCalcDpWireSame(RKG_DISP_WIRE_YUV422, 8u, RKG_DISP_WIRE_YUV422, 8u) == 1u &&
        RkgDpCalcCsRedo(RKG_DP_CS_HDR, RKG_DP_CS_HDR) == 0u,
        "target 2 lit, cs 12 -> 12 on the same wire: nothing changes");
  Check(RkgDpCalcCsSwitched(0u, RKG_DP_CS_SDR, RKG_DP_CS_HDR) == 0u,
        "target 2 not lit, cs 0 -> 12: only recorded, the next lightup writes the vsc colorimetry and bank 2");

  // ---- 系统送来不支持的色彩空间：与两个 HDMI 口同一组输入（4 = RESERVED、30 与 31 是已定义但本驱动不支持的值），
  //     两个口的拒绝码与字段相同；目标 2 没有另一套色彩空间判定，它的记录取值只经 RkgDpCalcCsHdr 认 12（见
  //     hosttest_dp 的同名判定）----
  {
    static const uint32_t kBadCs[] = { 4u, 30u, 31u };
    uint32_t              T;
    uint32_t              K;

    Bad = 0u;
    for (K = 0u; K < 3u; K++) {
      for (T = 0u; T < 2u; T++) {
        memset(&In, 0, sizeof(In));
        memset(&Out, 0, sizeof(Out));
        memset(&Rej, 0, sizeof(Rej));
        In.Target = T;
        In.Update = 1u;
        In.Active = 1u;
        In.WireFormat = 0x02u << 2;                  // Rgb 8 位
        In.ColorSpace = kBadCs[K];
        In.FirstPortModeset = 1u;
        if (RkgDispCalcSetTimingPaths(&In, 1u, &Out, 1u, HOST_TGT_HDMI, NULL, NULL, &Rej) != RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED ||
            Rej.Field != RKG_DISP_SET_TIMING_FIELD_COLOR || Rej.Value != kBadCs[K]) {
          Bad++;
        }
      }
    }
    Check(Bad == 0u, "cs 4, 30 and 31 on a live target 0 and target 1 path: refused with color-unsupported at the color "
          "field for both ports (%u mismatch)", Bad);
  }

  // ---- 元数据重写：序号 0、等于已写、等于已试、新序号四种输入（判定与 HDMI 口同一个纯函数，HdrOn 取目标 2 的
  //     记录：生效且是 12、已点亮）----
  Check(RkgDispHdmiQpDrmTickWant(1u, 0u, 0u, 0u) == 0u,
        "target 2 hdr metadata: seq 0 (no metadata yet) is not rewritten, the lightup sent the default frame");
  Check(RkgDispHdmiQpDrmTickWant(1u, 6u, 6u, 6u) == 0u,
        "target 2 hdr metadata: seq 6 already written is not rewritten");
  Check(RkgDispHdmiQpDrmTickWant(1u, 7u, 6u, 7u) == 0u,
        "target 2 hdr metadata: seq 7 already attempted is not retried after a failure");
  Check(RkgDispHdmiQpDrmTickWant(1u, 8u, 6u, 7u) == 1u,
        "target 2 hdr metadata: a new seq 8 is written on this tick");
  Check(RkgDispHdmiQpDrmTickWant(0u, 8u, 6u, 7u) == 0u,
        "target 2 hdr metadata: with hdr off (or not lit) nothing is written");
}

// =====================================================================================================================
// DSP-HDR-HDR10 hdr metadata handoff：翻页路径收下的元数据落进待写槽、热插拔线程按序号重写
// =====================================================================================================================
// 翻页路径只做三件纯事：RkgDispHdmiQpHdrMetaTake 判收取结果、RkgDispHdmiQpHdrMetaSlot 拷 28 字节、
// Interlocked 加序号。热插拔线程按 RkgDispHdmiQpDrmTickWant 判要不要重写。真实输入取 D115 的 Pixio 元数据
// （原色 689/322、277/656、151/36、白点 318/316、最大母版亮度 617、最小 1297）。
void
TestHdrMetaHandoff (void)
{
  RKG_DISP_HDR10_METADATA Meta;
  RKG_DISP_HDR10_METADATA Got;
  uint8_t                 Slot[28];
  uint32_t                Reason;
  uint32_t                I;

  Section("DSP-HDR-HDR10 hdr metadata handoff");

  memset(&Meta, 0, sizeof(Meta));
  Meta.RedPrimary[0] = 33643u;
  Meta.RedPrimary[1] = 15723u;
  Meta.GreenPrimary[0] = 13525u;
  Meta.GreenPrimary[1] = 32031u;
  Meta.BluePrimary[0] = 7373u;
  Meta.BluePrimary[1] = 1758u;
  Meta.WhitePoint[0] = 15527u;
  Meta.WhitePoint[1] = 15430u;
  Meta.MaxMasteringLuminance = 617u;
  Meta.MinMasteringLuminance = 1297u;

  // ---- 收下的两类：Type = 1 的 28 字节与 Type = 0 的清回缺省 ----
  Check(RkgDispHdmiQpHdrMetaKeep(RKG_DISP_HDR_META_OK) == 1u &&
        RkgDispHdmiQpHdrMetaKeep(RKG_DISP_HDR_META_DEFAULT) == 1u,
        "metadata keep: accepted and type 0 are kept");
  Check(RkgDispHdmiQpHdrMetaKeep(RKG_DISP_HDR_META_BAD_TYPE) == 0u &&
        RkgDispHdmiQpHdrMetaKeep(RKG_DISP_HDR_META_BAD_SIZE) == 0u &&
        RkgDispHdmiQpHdrMetaKeep(RKG_DISP_HDR_META_BAD_DATA) == 0u &&
        RkgDispHdmiQpHdrMetaKeep(RKG_DISP_HDR_META_BAD_ARG) == 0u &&
        RkgDispHdmiQpHdrMetaKeep(RKG_DISP_HDR_META_COUNT) == 0u,
        "metadata keep: every refusal reason is not kept");
  memset(Slot, 0xA5, sizeof(Slot));
  Check(RkgDispHdmiQpHdrMetaSlot(&Meta, RKG_DISP_HDR_META_OK, Slot) == 1u &&
        memcmp(Slot, &Meta, sizeof(Meta)) == 0,
        "metadata slot: type 1 copies the 28 bytes field for field");
  memset(Slot, 0xA5, sizeof(Slot));
  memset(&Got, 0, sizeof(Got));
  Reason = RkgDispHdmiQpHdrMetaTake(0u, 0u, NULL, &Got);
  Check(RkgDispHdmiQpHdrMetaSlot(&Got, Reason, Slot) == 1u,
        "metadata slot: type 0 is kept");
  for (I = 0u; I < sizeof(Slot); I++) {
    if (Slot[I] != 0u) {
      break;
    }
  }
  Check(I == sizeof(Slot), "metadata slot: type 0 writes 28 zero bytes (the default frame)");
  // 不收时一个字节都不写
  memset(Slot, 0xA5, sizeof(Slot));
  Check(RkgDispHdmiQpHdrMetaSlot(&Meta, RKG_DISP_HDR_META_BAD_SIZE, Slot) == 0u &&
        Slot[0] == 0xA5u && Slot[27] == 0xA5u,
        "metadata slot: a refused reason writes nothing");
  Check(RkgDispHdmiQpHdrMetaSlot(NULL, RKG_DISP_HDR_META_OK, Slot) == 0u &&
        RkgDispHdmiQpHdrMetaSlot(&Meta, RKG_DISP_HDR_META_OK, NULL) == 0u,
        "metadata slot: a null metadata or slot returns 0");

  // ---- 热插拔线程这一拍要不要重写：HDR 开着、序号非 0 且与本口已写序号、最近一次尝试的序号都不同 ----
  Check(RkgDispHdmiQpDrmTickWant(1u, 5u, 4u, 3u) == 1u,
        "drm tick: hdr on, pending 5, written 4, attempted 3 -> rewrite");
  Check(RkgDispHdmiQpDrmTickWant(1u, 5u, 5u, 4u) == 0u, "drm tick: hdr on, pending 5, written 5 -> nothing");
  Check(RkgDispHdmiQpDrmTickWant(1u, 5u, 4u, 5u) == 0u,
        "drm tick: the same pending seq was already attempted (write failed) -> no retry every tick");
  Check(RkgDispHdmiQpDrmTickWant(0u, 5u, 4u, 3u) == 0u, "drm tick: hdr off -> nothing");
  Check(RkgDispHdmiQpDrmTickWant(1u, 0u, 0u, 0u) == 0u,
        "drm tick: no metadata yet (seq 0), the default frame was already sent -> nothing");
  Check(RkgDispHdmiQpDrmTickWant(1u, 0u, 4u, 3u) == 0u,
        "drm tick: pending 0 after a written frame -> nothing");

  // ---- 守卫跳过之后下一拍重发：硬件一笔没写时"已试"序号保持原值，同一序号只写一次 W 行 ----
  Check(RkgDispHdmiQpDrmAttemptNext(RKG_DISP_DRM_TRY_DEFERRED, 5u, 4u) == 4u,
        "drm tick: a guard skip keeps the previous attempted seq 4 -> seq 5 is retried on the next tick");
  Check(RkgDispHdmiQpDrmAttemptNext(RKG_DISP_DRM_TRY_FAILED, 5u, 4u) == 5u,
        "drm tick: a write failure records seq 5 -> the same seq is not retried");
  Check(RkgDispHdmiQpDrmAttemptNext(RKG_DISP_DRM_TRY_WRITTEN, 5u, 4u) == 5u,
        "drm tick: a written seq 5 is recorded as attempted");
  Check(RkgDispHdmiQpDrmAttemptNext(RKG_DISP_DRM_TRY_DEFERRED, 5u, 0u) == 0u,
        "drm tick: a guard skip with no earlier attempt keeps 0");
  // 连起来：跳过之后下一拍还满足重写条件；写失败、写成或序号 0 之后不满足
  Check(RkgDispHdmiQpDrmTickWant(1u, 5u, 3u, RkgDispHdmiQpDrmAttemptNext(RKG_DISP_DRM_TRY_DEFERRED, 5u, 4u)) == 1u,
        "drm tick: after a guard skip the same pending seq 5 is retried");
  Check(RkgDispHdmiQpDrmTickWant(1u, 5u, 3u, RkgDispHdmiQpDrmAttemptNext(RKG_DISP_DRM_TRY_FAILED, 5u, 4u)) == 0u,
        "drm tick: after a failed write the same pending seq 5 is not retried");
  Check(RkgDispHdmiQpDrmTickWant(1u, 5u, RkgDispHdmiQpDrmAttemptNext(RKG_DISP_DRM_TRY_WRITTEN, 5u, 4u), 4u) == 0u,
        "drm tick: after a written seq 5 nothing is rewritten");
  Check(RkgDispHdmiQpDrmTickWant(1u, 0u, 3u, 4u) == 0u, "drm tick: pending seq 0 is never retried");
  // W 行按（口，序号）限流：这一序号没写过才写
  Check(RkgDispHdmiQpDrmDeferLog(5u, 0u) == 1u, "drm defer log: seq 5 has not been logged yet -> write W once");
  Check(RkgDispHdmiQpDrmDeferLog(5u, 5u) == 0u, "drm defer log: seq 5 already logged -> only count the later skips");
  Check(RkgDispHdmiQpDrmDeferLog(6u, 5u) == 1u, "drm defer log: a new seq 6 is logged again");
  // 真实输入（开发板实测）：控制器时钟关着时 cmu_status 0x0000025a，off 位 0x0a（ipi 0x02 与 vidqp 0x08）
  Check(RkgDispCalcHdmiQpCmuClocksOn(0x0000025Au) == 0u &&
            (0x0000025Au & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK) == 0x0Au,
        "drm tick guard: board cmu_status 0x0000025a reads as clocks off, off bits 0x0a");

  // ---- 待写槽的序号锁：拷前拷后两次序号相同且是偶数才用，否则重读 ----
  Check(RkgDispHdmiQpHdrMetaSeqOk(4u, 4u) == 1u && RkgDispHdmiQpHdrMetaSeqOk(0u, 0u) == 1u,
        "hdr meta seq: the same even seq before and after the copy is a whole slot");
  Check(RkgDispHdmiQpHdrMetaSeqOk(5u, 5u) == 0u, "hdr meta seq: an odd seq (the writer is copying) -> read again");
  Check(RkgDispHdmiQpHdrMetaSeqOk(4u, 6u) == 0u && RkgDispHdmiQpHdrMetaSeqOk(4u, 5u) == 0u,
        "hdr meta seq: the seq moved during the copy -> read again");
  {
    // 模拟读侧的重读循环：写侧在读侧第一次与第二次拷贝期间各写一次（序号 4 → 5 → 6 → 7 → 8），第三次读到稳定的 8；
    // 写侧一直在写时读满次数上限放弃
    static const uint32_t kBefore[4] = { 4u, 6u, 8u, 8u };
    static const uint32_t kAfter[4]  = { 5u, 7u, 8u, 8u };
    uint32_t              Try;
    uint32_t              SeqGot = 0xFFFFFFFFu;

    for (Try = 0u; Try < RKG_DISP_HDR_META_READ_TRIES; Try++) {
      if (RkgDispHdmiQpHdrMetaSeqOk(kBefore[Try], kAfter[Try]) != 0u) {
        SeqGot = kBefore[Try];
        break;
      }
    }
    Check(RKG_DISP_HDR_META_READ_TRIES == 4u && SeqGot == 8u && Try == 2u,
          "hdr meta seq: two torn reads, the third read takes seq %u (try %u)", SeqGot, Try);
    SeqGot = 0xFFFFFFFFu;
    for (Try = 0u; Try < RKG_DISP_HDR_META_READ_TRIES; Try++) {
      if (RkgDispHdmiQpHdrMetaSeqOk(2u * Try + 1u, 2u * Try + 1u) != 0u) {
        SeqGot = Try;
        break;
      }
    }
    Check(SeqGot == 0xFFFFFFFFu && Try == RKG_DISP_HDR_META_READ_TRIES,
          "hdr meta seq: a writer that is always copying exhausts the %u tries, this tick gives up",
          RKG_DISP_HDR_META_READ_TRIES);
  }
}

// =====================================================================================================================
// DSP-HDR-HDR10 hdr caps：显示能力扩展结构的两位
// =====================================================================================================================
// 位值照 DXGK_DISPLAY_DRIVERCAPS_EXTENSION [SDK: d3dkmddi.h]：HdrARGB10ScanoutSupport = 0x08（2.5 段）、
// Hdr10MetadataSupport = 0x10（2.7 段）。接口 2.6 与 2.7 各输入一遍，开关 HdrCaps 的 0 与 1 各一遍：2.6 只有
// ARGB10 一位，2.7 两位都有，开关 0 时两位都没有。另输入 2.4、2.9、3.0、3.2 与开关的其它值。
// 2.6 已不在驱动的编译级别里（27、29、30、31、32），这里按数值输入，核对低级别的头文件只有那一位。
// 开关按原值读、不做归一，所以 2 与其它非 1 的值一位都不报。
void
TestHdrCaps (void)
{
  Section("DSP-HDR-HDR10 hdr caps");

  Check(RkgDispCalcHdrCaps(26u, 0u) == 0u, "ddi 2.6 with HdrCaps 0: no bit");
  Check(RkgDispCalcHdrCaps(26u, 1u) == 0x08u,
        "ddi 2.6 with HdrCaps 1: HdrARGB10ScanoutSupport only (0x08)");
  Check(RkgDispCalcHdrCaps(27u, 0u) == 0u, "ddi 2.7 with HdrCaps 0: no bit");
  Check(RkgDispCalcHdrCaps(27u, 1u) == 0x18u,
        "ddi 2.7 with HdrCaps 1: HdrARGB10ScanoutSupport and Hdr10MetadataSupport (0x18)");
  Check(RkgDispCalcHdrCaps(29u, 1u) == 0x18u && RkgDispCalcHdrCaps(30u, 1u) == 0x18u &&
        RkgDispCalcHdrCaps(32u, 1u) == 0x18u,
        "ddi 2.9, 3.0 and 3.2 keep both bits");
  Check(RkgDispCalcHdrCaps(24u, 1u) == 0u, "ddi 2.4 has neither field: no bit");
  Check(RkgDispCalcHdrCaps(27u, 2u) == 0u && RkgDispCalcHdrCaps(27u, 0xFFFFFFFFu) == 0u,
        "HdrCaps other than 1 reports nothing (the switch keeps its raw value, so 2 reports no bit)");
}

// =====================================================================================================================
// DSP-HDR-HDR10 monitor link caps：UpdateMonitorLinkInfo 要报的 MonitorLinkInfo 能力位
// =====================================================================================================================
// 纯函数 RkgDispCalcMonitorLinkCaps：色度数据块声明 BT.2020（字节 1 的 [7:5] 任一）或
// xvYCC（字节 1 的 [1:0] 任一）报位 1（WideColorSpace，0x2）；HDR 静态元数据块存在且声明 ST2084 或
// HDR 一档的传统 gamma（字节 1 的 bit2/bit1）报位 2（HighColorSpace，0x4）。入参 VariableRefresh 非 0 时
// 再报位 11（VariableRefresh，0x800），这一位与 EDID 无关、按本目标的链路能力传入。真实输入是两台开发板
// 显示器的 EDID 原样解析：Pixio 色度块字节 1 = 0xE0（三种 BT.2020）、HDR 块字节 1 = 0x07（ST2084 与 HDR gamma
// 都置）→ 0x6；Linkr 两块都没有 → 0x0——这两台正是板上 advcolor.ps1 判据的对照。
// 构造输入只补 EDID 覆盖不到的组合与空输入。
void
TestMonitorLinkCaps (void)
{
  RKG_DISP_EDID_INFO Pk;
  RKG_DISP_EDID_INFO Lk;
  RKG_DISP_EDID_INFO C;
  uint32_t           N;

  Section("DSP-HDR-HDR10 monitor link caps");

  memset(&Pk, 0, sizeof(Pk));
  memset(&Lk, 0, sizeof(Lk));
  Check(EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Pk, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Pk.HasCtaColorimetry == 1u && Pk.CtaBt2020 == 1u && Pk.CtaXvYcc == 0u &&
        Pk.HasCtaHdrStatic == 1u && Pk.CtaHdrSt2084 == 1u && Pk.CtaHdrGamma == 1u,
        "pixio real edid: colorimetry block declares bt2020, hdr static metadata declares st2084 + hdr gamma");
  Check(RkgDispCalcMonitorLinkCaps(&Pk, 0u) == 0x6u,
        "pixio real edid: caps 0x6 (bit 1 wide color + bit 2 high color), the pixio half of the board criterion");
  Check(EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Lk, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Lk.HasCtaColorimetry == 0u && Lk.HasCtaHdrStatic == 0u,
        "linkr real edid: neither block");
  Check(RkgDispCalcMonitorLinkCaps(&Lk, 0u) == 0x0u,
        "linkr real edid: caps 0x0, the linkr half of the board criterion");

  // 只有色度块：BT.2020 与 xvYCC 任一声明都给位 1
  memset(&C, 0, sizeof(C));
  C.CtaBt2020 = 1u;
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0x2u,
        "colorimetry block with bt2020 only: bit 1 (0x2)");
  C.CtaBt2020 = 0u;
  C.CtaXvYcc = 1u;
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0x2u,
        "colorimetry block with xvycc only: bit 1 (0x2)");

  // 只有静态元数据块：ST2084 与 HDR gamma 任一声明都给位 2；块不存在时声明位单独不算
  C.CtaXvYcc = 0u;
  C.HasCtaHdrStatic = 1u;
  C.CtaHdrSt2084 = 1u;
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0x4u,
        "hdr static metadata block with st2084 only: bit 2 (0x4)");
  C.CtaHdrSt2084 = 0u;
  C.CtaHdrGamma = 1u;
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0x4u,
        "hdr static metadata block with hdr gamma only: bit 2 (0x4)");
  C.HasCtaHdrStatic = 0u;
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0x0u,
        "eotf bits without the block are not reported (the parser leaves them 0, this pins the rule)");

  // 两块都有但什么都不声明、空指针与全零结构：都是 0
  memset(&C, 0, sizeof(C));
  C.HasCtaColorimetry = 1u;
  C.HasCtaHdrStatic = 1u;
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0x0u,
        "both blocks present but neither declares: caps 0x0");
  Check(RkgDispCalcMonitorLinkCaps(NULL, 0u) == 0x0u,
        "null info (no edid at all): caps 0x0");
  memset(&C, 0, sizeof(C));
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0x0u,
        "all-zero info struct: caps 0x0");

  // 可变刷新率（VariableRefresh，位 11 = 0x800）：这一位不来自 EDID，按调用方的链路能力结论置位。
  // 传 0 时结果与没有这一位时逐位相同（上面各例已经覆盖）；传 1 时只是多这一位。
  Check(RkgDispCalcMonitorLinkCaps(&C, 1u) == 0x800u,
        "variable refresh 1 with an all-zero info struct: only bit 11 (0x800)");
  Check(RkgDispCalcMonitorLinkCaps(&Pk, 1u) == 0x806u,
        "pixio real edid with variable refresh 1: 0x6 plus bit 11 (0x800)");
  Check(RkgDispCalcMonitorLinkCaps(&Lk, 1u) == 0x800u,
        "linkr real edid with variable refresh 1: only bit 11 (0x800)");
  Check(RkgDispCalcMonitorLinkCaps(NULL, 1u) == 0x800u,
        "null info (no edid) with variable refresh 1: bit 11 still reported");
  memset(&C, 0, sizeof(C));
  C.Stereo3d = 1u;
  C.CtaBt2020 = 1u;
  C.HasCtaHdrStatic = 1u;
  C.CtaHdrSt2084 = 1u;
  Check(RkgDispCalcMonitorLinkCaps(&C, 1u) == 0x807u,
        "stereo + wide color + high color + variable refresh: caps 0x807");
}


// =====================================================================================================================
// D118 帧封装立体源模式：配对矩阵、提交类型与链路能力
// =====================================================================================================================
void
TestS3dPairing (void)
{
  static const uint32_t Types[5] = { RKG_DISP_RMT_UNINITIALIZED, RKG_DISP_RMT_GRAPHICS, RKG_DISP_RMT_TEXT,
                                     RKG_DISP_RMT_GRAPHICS_STEREO, RKG_DISP_RMT_GRAPHICS_STEREO_ADVANCED };
  static const char *const TypeNames[5] = { "uninitialized", "graphics", "text", "stereo", "advanced" };
  RKG_DISP_EDID_INFO C;
  RKG_DISP_EDID_INFO Edid;
  uint32_t           Type;
  uint32_t           Fp;
  uint32_t           Same;
  uint32_t           Scan;
  uint32_t           N;

  Section("D118 stereo source pairing");

  // 五种源类型 × Fp3d 两值 × 尺寸相等/不等 × 逐行/隔行，40 格逐格核对。原因的优先次序固定为：
  // 不接受的源类型最先；立体源先核目标有没有帧封装能力，再核隔行，最后核尺寸。
  for (Type = 0u; Type < 5u; Type++) {
    for (Fp = 0u; Fp < 2u; Fp++) {
      for (Same = 0u; Same < 2u; Same++) {
        for (Scan = 0u; Scan < 2u; Scan++) {
          uint32_t SrcW = (Same != 0u) ? 1920u : 1280u;
          uint32_t Expect;
          uint32_t Got;

          if (Types[Type] == RKG_DISP_RMT_GRAPHICS) {
            Expect = RKG_DISP_S3D_PAIR_OK;
          } else if (Types[Type] != RKG_DISP_RMT_GRAPHICS_STEREO) {
            Expect = RKG_DISP_S3D_PAIR_TYPE;
          } else if (Fp == 0u) {
            Expect = RKG_DISP_S3D_PAIR_TARGET_NOT_FP;
          } else if (Scan != 0u) {
            Expect = RKG_DISP_S3D_PAIR_INTERLACED;
          } else {
            Expect = (Same != 0u) ? RKG_DISP_S3D_PAIR_OK : RKG_DISP_S3D_PAIR_SIZE;
          }
          Got = RkgDispCalcS3dPair(Types[Type], SrcW, 1080u, 1920u, 1080u, Fp, Scan);
          Check(Got == Expect, "pair type %u (%s), fp3d %u, %s size, %s: %s", Types[Type], TypeNames[Type], Fp,
                (Same != 0u) ? "same" : "different", (Scan != 0u) ? "interlaced" : "progressive",
                RkgDispCalcS3dPairName(Got));
        }
      }
    }
  }

  // 源还没 pin 是正常候选状态，类型 0 与尺寸 0 不是非法 pin；HDMI 与 DP 都不能因此被立体门禁误拒。源已 pin
  // 普通图形时也不受立体约束。源已 pin 立体时先把目标类型放在目标 pin 状态之前：DP 目标即使没有 pin 目标模式
  // 也不放成立体；HDMI 目标没 pin 时仍按候选拓扑协商。空目标模式集不能创建，条数为 0 时枚举保留原集合。
  Check(RkgDispCalcS3dPairPath(1u, 0u, RKG_DISP_RMT_UNINITIALIZED, 0u, 0u, 0u, 0u, 0u, 0u, 0u) ==
        RKG_DISP_S3D_PAIR_OK, "unpinned source on hdmi: type 0 and size 0 are a normal candidate state");
  Check(RkgDispCalcS3dPairPath(0u, 0u, RKG_DISP_RMT_UNINITIALIZED, 0u, 0u, 0u, 0u, 0u, 0u, 0u) ==
        RKG_DISP_S3D_PAIR_OK, "unpinned source on dp: not mistaken for an illegal pinned type");
  Check(RkgDispCalcS3dPairPath(0u, 1u, RKG_DISP_RMT_GRAPHICS_STEREO, 0u, 1920u, 1080u, 0u, 0u, 0u, 0u) ==
        RKG_DISP_S3D_PAIR_TARGET_NOT_FP, "pinned stereo source on dp with no pinned target mode: reject");
  Check(RkgDispCalcS3dPairPath(1u, 1u, RKG_DISP_RMT_GRAPHICS_STEREO, 0u, 1920u, 1080u, 0u, 0u, 0u, 0u) ==
        RKG_DISP_S3D_PAIR_OK, "pinned stereo source on hdmi with no pinned target mode: still negotiated");
  Check(RkgDispCalcS3dPairPath(0u, 1u, RKG_DISP_RMT_GRAPHICS_STEREO, 1u, 1920u, 1080u, 1920u, 1080u, 1u, 0u) ==
        RKG_DISP_S3D_PAIR_TARGET_NOT_FP, "pinned stereo source on dp with a pinned fp mode: rejected by target type");
  Check(RkgDispCalcS3dPairPath(0u, 1u, RKG_DISP_RMT_GRAPHICS, 0u, 1920u, 1080u, 0u, 0u, 0u, 0u) ==
        RKG_DISP_S3D_PAIR_OK, "pinned ordinary graphics on dp: unaffected by the stereo gate");
  Check(RkgDispCalcS3dPairPath(1u, 1u, RKG_DISP_RMT_GRAPHICS, 1u, 1920u, 1080u, 1920u, 1080u, 0u, 0u) ==
        RKG_DISP_S3D_PAIR_OK, "pinned ordinary graphics on hdmi: unaffected by the stereo gate");
  Check(RkgDispCalcTargetModeSetCreate(0u) == 0u && RkgDispCalcTargetModeSetCreate(1u) == 1u,
        "target mode set creation gate: empty set never created, one mode created");

  // 提交收普通图形与帧封装立体两种；其它三种按类型拒绝。
  for (Type = 0u; Type < 5u; Type++) {
    uint32_t Expect = (Types[Type] == RKG_DISP_RMT_GRAPHICS || Types[Type] == RKG_DISP_RMT_GRAPHICS_STEREO) ? 1u : 0u;

    Check(RkgDispCalcCommitSourceTypeOk(Types[Type]) == Expect, "commit source type %u (%s): %s", Types[Type],
          TypeNames[Type], (Expect != 0u) ? "accepted" : "rejected");
  }

  // Stereo3d 只影响位 0；广色域与 HDR 两位照旧叠加。
  memset(&C, 0, sizeof(C));
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0u, "stereo link caps: zero edid stays zero");
  C.Stereo3d = 1u;
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0x1u, "stereo3d edid: monitor link caps bit 0 stereo");
  C.CtaBt2020 = 1u;
  C.HasCtaHdrStatic = 1u;
  C.CtaHdrSt2084 = 1u;
  Check(RkgDispCalcMonitorLinkCaps(&C, 0u) == 0x7u, "stereo + wide color + high color: caps 0x7");
  Check(RkgDispCalcMonitorLinkCaps(NULL, 0u) == 0u, "stereo link caps: null stays zero");

  // 四份非立体输入原样解析：能力字与起点相同。前三份是板上 EDID，CTEST-4K 是 edid_test.c 同一份输入。
  memset(&Edid, 0, sizeof(Edid));
  Check(EdidParseDefault(kEdidSamzhe, sizeof(kEdidSamzhe), &Edid, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Edid.Stereo3d == 0u && RkgDispCalcMonitorLinkCaps(&Edid, 0u) == 0x0u,
        "samzhe real edid: stereo3d 0, caps unchanged at 0x0");
  memset(&Edid, 0, sizeof(Edid));
  Check(EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Edid, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Edid.Stereo3d == 0u && RkgDispCalcMonitorLinkCaps(&Edid, 0u) == 0x6u,
        "pixio real edid: stereo3d 0, caps unchanged at 0x6");
  memset(&Edid, 0, sizeof(Edid));
  Check(EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Edid, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Edid.Stereo3d == 0u && RkgDispCalcMonitorLinkCaps(&Edid, 0u) == 0x0u,
        "board linkr real edid: stereo3d 0, caps unchanged at 0x0");
  memset(&Edid, 0, sizeof(Edid));
  Check(EdidParseDefault(kEdidCtest4k, sizeof(kEdidCtest4k), &Edid, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Edid.Stereo3d == 0u && RkgDispCalcMonitorLinkCaps(&Edid, 0u) == 0x0u,
        "ctest-4k input: stereo3d 0, caps unchanged at 0x0");
}

// D106 按 EDID 填 DXGK_COLORIMETRY：两台真实 EDID（Pixio 有 HDR 静态元数据块、第一个口的 Linkr
// 没有）逐字段核对，线路位深取目标模式表同一份结论（RkgDispCalcWireFormat）。板上判据是 HdrCaps = 1 时 Pixio 的
// wideColorSupported 翻成 1、Linkr 仍为 0，电脑单测只核驱动填出的这一段。
void
TestColorimetryOverrides (void)
{
  RKG_DISP_EDID_INFO   Pk;
  RKG_DISP_EDID_INFO   Lk;
  RKG_DISP_COLORIMETRY Col;
  uint32_t             Wire;
  uint32_t             N;

  Section("DSP-HDR-HDR10 colorimetry overrides");

  memset(&Pk, 0, sizeof(Pk));
  memset(&Lk, 0, sizeof(Lk));
  Check(EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Pk, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Pk.HasCtaHdrStatic == 1u && Pk.CtaHdrSt2084 == 1u,
        "pixio real edid: hdr static metadata block with st2084");

  // Pixio 1080p60（VIC 16）、三个开关缺省：目标模式表报 rgb 8、yuv444 8/10、yuv422 8/10/12。
  Wire = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Pk, 148500u, 16u, 0u);
  Check(Wire == 0x00038608u, "pixio 1080p60 wire format: rgb 8, yuv444 8/10, yuv422 8/10/12 (0x%08x)", Wire);
  memset(&Col, 0, sizeof(Col));
  Check(RkgDispEdidColorimetryOf(&Pk, Wire, &Col) == 1 &&
        Col.Override == 1u && Col.FormatBitDepths == Wire &&
        Col.RedX == 689u && Col.RedY == 322u && Col.GreenX == 277u && Col.GreenY == 656u &&
        Col.BlueX == 151u && Col.BlueY == 36u && Col.WhiteX == 318u && Col.WhiteY == 316u &&
        Col.MaxLuminance == 6160000u && Col.MaxFullFrameLuminance == 5920000u && Col.MinLuminance == 1297u &&
        Col.Bt2020Rgb == 1u && Col.Bt2020Ycc == 1u && Col.St2084 == 1u,
        "pixio real edid with the target mode table's wire bits: primaries, luminance and standard colorimetry flags");

  // 第一个口的 Linkr：没有 HDR 静态元数据块，亮度填不出来 → 整份 0（系统按"不覆盖"处理）。
  Check(EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Lk, NULL, 0u, &N) == RKG_DISP_EDID_OK &&
        Lk.HasCtaHdrStatic == 0u, "linkr real edid: no hdr static metadata block");
  Wire = RkgDispCalcWireFormat(0u, 0u, RKG_DISP_PORT1, &Lk, 148500u, 16u, 0u);
  memset(&Col, 0, sizeof(Col));
  Check(RkgDispEdidColorimetryOf(&Lk, Wire, &Col) == 0 && Col.Override == 0u &&
        Col.FormatBitDepths == 0u,
        "linkr real edid: nothing to report, the whole struct stays zero (wire 0x%08x)", Wire);
}

// D107 类型 19 在开发板次序的时点上回答：DDC 读完 EDID 进缓存之后、生成模式表之前。开发板内核日志
// 里 DDC 读完 EDID（`read: 256 byte(s) into target 0 cache, edid valid`）之后紧接着类型 20 与类型 19，模式表日志
// （`mode list: … from edid`）在其后。DDC 写缓存的同一处解析一次、存下能力与模式列表（Tgt[].EdidInfo、EdidModes，
// EdidInfoValid 置 1，dispout_ddc.c），所以那一时刻这两项已经在了；类型 19 只读它们。
// 描述符查询（类型 20）在驱动侧由 qai.c 的 RkgQaiDisplayIdDescriptor 回答，返回 Length 0，不改变缓存；主机单测不链
// qai.c，因此按这一时点建模但不调用它，直接调驱动用的同一份判定（RkgDispEdidColorimetryQuery），把 52 字节与
// "建模式表那一侧"现算的答案逐字段比对。两台真实 EDID 与板上的
// 字节数：target 0 的 Linkr 256 字节、target 1 的 Pixio 384 字节。
static uint32_t
HostAnswerAllZero (const RKG_DISP_COLORIMETRY_ANSWER *A)
{
  uint32_t I;

  for (I = 0u; I < sizeof(*A); I++) {
    if (((const uint8_t *)A)[I] != 0u) {
      return 0u;
    }
  }
  return 1u;
}

// 建模式表那一侧的 52 字节应答：解析与 dispout_vidpn.c 两个建表函数同一组上限（回退开关与 PHY 上限的小者，缺省都是
// 600000 kHz）、4096×2304、UseLinkMax 1、Y420 取 SetTimings；解析入口与线路位深是同一份纯函数。FormatBitDepths 是
// 解析出的每条模式按它自己的像素时钟与 VIC 各算一遍 RkgDispCalcWireFormat 再取并集（Preference 与 Intensity 两位
// 不进），与类型 19 纯函数的口径相同。回 1 = 有可报的覆盖（A 已填），0 = 整份 0（A 被清 0）。
static uint32_t
HostColorimetryFromModeTable (const uint8_t *Edid, uint32_t Len, uint32_t Target, uint32_t DeepColor, uint32_t WireFormat,
                              uint32_t SetTimings, RKG_DISP_COLORIMETRY_ANSWER *A)
{
  RKG_DISP_EDID_INFO   Info;
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_COLORIMETRY Col;
  RKG_DISP_EDID_MODE   Parsed[RKG_DISP_EDID_MAX_MODES];
  uint32_t             Count = 0u;
  uint32_t             Wire = 0u;
  uint32_t             I;

  memset(A, 0, sizeof(*A));
  memset(&Info, 0, sizeof(Info));
  memset(&Lim, 0, sizeof(Lim));
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive  = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive  = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax  = 1u;
  Lim.Y420        = (SetTimings != 0u) ? 1u : 0u;
  if (RkgDispEdidParseEx(Edid, Len, &Lim, &Info, Parsed, RKG_DISP_EDID_MAX_MODES, &Count) != RKG_DISP_EDID_OK) {
    return 0u;                                          // 解析不成功：建模式表一侧同样没有能力可报
  }
  for (I = 0u; I < Count; I++) {
    Wire |= RkgDispCalcWireFormat(DeepColor, WireFormat, Target, &Info, Parsed[I].ClockKhz, Parsed[I].Vic,
                                  SetTimings) & 0x03FFFFFCu;      // 四组位深占 [25:2]，Preference 与 Intensity 不进
  }
  if (Wire == 0u) {
    Wire = 0x02u << RKG_DISP_WIRE_SHIFT_RGB;            // 解析不出模式（或入口为空）时按 8 位 RGB
  }
  if (RkgDispEdidColorimetryOf(&Info, Wire, &Col) == 0) {
    return 0u;
  }
  A->RedCx   = Col.RedX;
  A->RedCy   = Col.RedY;
  A->GreenCx = Col.GreenX;
  A->GreenCy = Col.GreenY;
  A->BlueCx  = Col.BlueX;
  A->BlueCy  = Col.BlueY;
  A->WhiteCx = Col.WhiteX;
  A->WhiteCy = Col.WhiteY;
  A->MinLuminance          = Col.MinLuminance;
  A->MaxLuminance          = Col.MaxLuminance;
  A->MaxFullFrameLuminance = Col.MaxFullFrameLuminance;
  A->FormatBitDepths       = Col.FormatBitDepths;
  A->StandardColorimetryFlags = 0u;
  if (Col.Bt2020Ycc != 0u) {
    A->StandardColorimetryFlags |= RKG_DISP_COLORIMETRY_FLAG_BT2020YCC;
  }
  if (Col.Bt2020Rgb != 0u) {
    A->StandardColorimetryFlags |= RKG_DISP_COLORIMETRY_FLAG_BT2020RGB;
  }
  if (Col.St2084 != 0u) {
    A->StandardColorimetryFlags |= RKG_DISP_COLORIMETRY_FLAG_ST2084;
  }
  return 1u;
}

// 写缓存那一处的解析（照 dispout_ddc.c 的 RkgDispDdcLogEdid：RkgDispEdidLimitsFor(HdmiMaxPixelKhz, SetTimings)，
// 缺省 600 000 kHz），结果按 Tgt[].EdidInfo / EdidModes 的样子填进类型 19 的输入。回解析出的模式数。
static uint32_t
HostQueryFromCache (RKG_DISP_COLORIMETRY_QUERY *Q, const uint8_t *Edid, uint32_t Len, uint32_t SetTimings,
                    RKG_DISP_EDID_INFO *Info, RKG_DISP_EDID_MODE *Modes)
{
  RKG_DISP_EDID_LIMITS Lim;
  uint32_t             Count = 0u;

  memset(Info, 0, sizeof(*Info));
  RkgDispEdidLimitsFor(600000u, SetTimings, &Lim);
  Q->EdidInfoValid = (RkgDispEdidParseEx(Edid, Len, &Lim, Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count) ==
                      RKG_DISP_EDID_OK) ? 1u : 0u;
  Q->Info = Info;
  Q->Modes = Modes;
  Q->ModeCount = (Q->EdidInfoValid != 0u) ? Count : 0u;
  return Q->ModeCount;
}

// 驱动传给类型 19 的入口 RkgDispVidpnWireFormat 先按 DeepColor 截位再按锁相环过滤；主机单测不链锁相环表，这里只做
// 截位那一步（Pixio 的模式全部过锁相环，开发板实测 12 条全过）。
static uint32_t
HostWireDeepColorCapped (uint32_t DeepColor, uint32_t WireFormat, uint32_t Port, const RKG_DISP_EDID_INFO *Info,
                         uint32_t PixelKhz, uint32_t Vic, uint32_t SetTimings)
{
  return RkgDispCalcWireDeepColorCap(DeepColor,
                                     RkgDispCalcWireFormat(DeepColor, WireFormat, Port, Info, PixelKhz, Vic, SetTimings));
}

void
TestColorimetryOverridesOrder (void)
{
  static const uint8_t *const Edids[2] = { kEdidLinkr, kEdidPixio };
  static const uint32_t       Lens[2]  = { 256u, 384u };   // 板上的两个缓存字节数
  RKG_DISP_COLORIMETRY_QUERY  Q;
  RKG_DISP_COLORIMETRY_ANSWER Got;
  RKG_DISP_COLORIMETRY_ANSWER Want;
  RKG_DISP_COLORIMETRY_RESULT Rc;
  RKG_DISP_EDID_INFO          Info;
  RKG_DISP_EDID_LIMITS        Lim;
  RKG_DISP_EDID_MODE          Modes[RKG_DISP_EDID_MAX_MODES];
  uint32_t                    CacheModes;
  uint32_t                    I;
  uint32_t                    SetTimings;
  uint32_t                    Has;

  Section("DSP-HDR-HDR10 colorimetry overrides in board order");

  Check(sizeof(Got) == 52u, "the answer is 52 bytes, the size of DXGK_COLORIMETRY");

  // ---- 两台 EDID 各走一遍开发板次序；SetTimings 两种取值各一遍（它同时进入建模式表的解析上限与线路位深） ----
  for (I = 0u; I < 2u; I++) {
    for (SetTimings = 0u; SetTimings <= 1u; SetTimings++) {
      // 第一步：DDC 已把这块 EDID 读进缓存，并按同一组上限解析一次存下能力与模式列表（照 dispout_ddc.c 的
      // RkgDispDdcLogEdid：RkgDispEdidLimitsFor(HdmiMaxPixelKhz, SetTimings)）。开发板次序的第二步是描述符查询
      // （类型 20），由驱动侧回答，不改变缓存；主机单测不调用它（qai.c 未链入），直接在这一状态上做第三步。
      memset(&Info, 0, sizeof(Info));
      CacheModes = 0u;
      RkgDispEdidLimitsFor(600000u, SetTimings, &Lim);
      Check(RkgDispEdidParseEx(Edids[I], Lens[I], &Lim, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &CacheModes) ==
                RKG_DISP_EDID_OK && CacheModes != 0u,
            "edid %u set timings %u: the cache write parses once (%u mode(s))", I, SetTimings, CacheModes);
      memset(&Q, 0, sizeof(Q));
      Q.ContextValid    = 1u;
      Q.TargetCount     = 2u;
      Q.Target          = (I == 0u) ? RKG_DISP_PORT0 : RKG_DISP_PORT1;
      Q.DeepColor       = 0u;
      Q.WireFormat      = 0u;
      Q.SetTimings      = SetTimings;
      Q.PixelKhz        = (I == 0u) ? 148500u : 148500u;
      Q.Vic             = 16u;
      Q.EdidInfoValid   = 1u;                             // 写缓存时那一次解析成功
      Q.Info            = &Info;
      Q.Modes           = Modes;
      Q.ModeCount       = CacheModes;
      Q.WireFormatFn    = RkgDispCalcWireFormat;

      // 第三步：查类型 19。Linkr 有字节但没有 HDR 静态元数据块 → 成功、整份 0；Pixio → 成功、52 字节已填。
      memset(&Got, 0xAA, sizeof(Got));
      Rc = RkgDispEdidColorimetryQuery(&Q, &Got);
      Check(Rc == ((I == 0u) ? RKG_DISP_COLORIMETRY_NOTHING : RKG_DISP_COLORIMETRY_FILLED),
            "edid %u set timings %u: type 19 answers from the parse stored with the cache, before the mode table (result %u)",
            I, SetTimings, (uint32_t)Rc);

      // 第四步：建模式表。同一份字节按 dispout_vidpn.c 的上限与入口现算一份应答（位深取全部可报模式的并集），
      // 逐字段必须与第三步相同。
      Has = HostColorimetryFromModeTable(Edids[I], Lens[I], Q.Target, Q.DeepColor, Q.WireFormat, SetTimings, &Want);
      Check(Has == ((I == 0u) ? 0u : 1u) && memcmp(&Got, &Want, sizeof(Got)) == 0,
            "edid %u set timings %u: the 52-byte answer equals the mode table path (filled %u, wire 0x%08x)",
            I, SetTimings, Has, Want.FormatBitDepths);
      if (I == 0u) {
        Check(HostAnswerAllZero(&Got) == 1u, "linkr: the whole 52-byte answer stays zero (no override)");
      } else {
        Check(Got.RedCx == 689u && Got.RedCy == 322u && Got.GreenCx == 277u && Got.GreenCy == 656u &&
              Got.BlueCx == 151u && Got.BlueCy == 36u && Got.WhiteCx == 318u && Got.WhiteCy == 316u &&
              Got.MaxLuminance == 6160000u && Got.MaxFullFrameLuminance == 5920000u &&
              Got.MinLuminance == 1297u && Got.FormatBitDepths == Want.FormatBitDepths &&
              Got.StandardColorimetryFlags == (RKG_DISP_COLORIMETRY_FLAG_BT2020YCC |
                                               RKG_DISP_COLORIMETRY_FLAG_BT2020RGB |
                                               RKG_DISP_COLORIMETRY_FLAG_ST2084),
              "pixio set timings %u: primaries, luminance, wire bits (0x%08x) and colorimetry flags of the 52-byte answer",
              SetTimings, Got.FormatBitDepths);
        // 并集取四组的值（DeepColor 0：RGB 只报 8 位）。SetTimings 0 → rgb 0x02 yuv444 0x06 yuv422 0x0e
        // yuv420 0x00；SetTimings 1 → 4:2:0 多出 vic 16 与 31 的 8/10 位（论坛块声明了 10 位的 4:2:0；12 位不报）。
        Check(Got.FormatBitDepths == ((SetTimings != 0u) ? 0x00638608u : 0x00038608u),
              "pixio union at the registry defaults (deep color 0, wire format 0): 0x%08x (rgb 8, yuv444 8/10, "
              "yuv422 8/10/12%s)", Got.FormatBitDepths, (SetTimings != 0u) ? ", yuv420 8/10" : "");
        Check((Got.FormatBitDepths & 3u) == 0u,
              "pixio set timings %u: the preference bits stay D3DKMDT_MP_UNINITIALIZED (0)", SetTimings);
      }
    }
  }

  // ---- 板上开关（HdrCaps 1 引出的 DeepColor 1 与 WireFormat 4、SetTimings 1）：应答是全部可报模式的并集，
  //      与当前生效模式无关。WireFormat 4 与 0 相同按自动算；按厂商的模式能力，Pixio 的 RGB 10 位以链路上限
  //      600 MHz 为界，4:4:4 有 DC_Y444 与 DC_30BIT 报 8/10 位，4:2:2 报 8/10/12 位，Y420CMDB 在解析出的 VIC 里只有
  //      16 与 31、报 8/10 位 → rgb 0x06 yuv444 0x06 yuv422 0x0e yuv420 0x06（板上旧驱动的类型 19 应答是
  //      0x00208218：那时 WireFormat 4 把 YCbCr 三组截到 8 位）。生效模式取 1080p60、4K60 与"没有生效模式"三种，
  //      应答必须相同。 ----
  {
    static const uint32_t ModeKhz[3] = { 148500u, 594000u, 0u };
    static const uint32_t ModeVic[3] = { 16u, 97u, 0u };

    for (I = 0u; I < 3u; I++) {
      memset(&Q, 0, sizeof(Q));
      Q.ContextValid    = 1u;
      Q.TargetCount     = 2u;
      Q.Target          = RKG_DISP_PORT1;
      Q.DeepColor       = 1u;
      Q.WireFormat      = 4u;
      Q.SetTimings      = 1u;
      Q.PixelKhz        = ModeKhz[I];
      Q.Vic             = ModeVic[I];
      Q.WireFormatFn    = RkgDispCalcWireFormat;
      (void)HostQueryFromCache(&Q, kEdidPixio, sizeof(kEdidPixio), Q.SetTimings, &Info, Modes);
      memset(&Got, 0xAA, sizeof(Got));
      Check(RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_FILLED &&
            Got.FormatBitDepths == 0x00638618u,
            "board switches, applied mode %u khz vic %u: the union answer 0x%08x (rgb 8/10, yuv444 8/10, yuv422 "
            "8/10/12, yuv420 8/10) does not depend on the applied mode", ModeKhz[I], ModeVic[I], Got.FormatBitDepths);
      Check((Got.FormatBitDepths & 3u) == 0u,
            "board switches, applied mode %u khz: preference stays D3DKMDT_MP_UNINITIALIZED (0)", ModeKhz[I]);
    }
    // SetTimings 0：写缓存那一次解析不收只支持 4:2:0 的模式、4:2:0 一组不报，其余三组不变。
    Q.SetTimings = 0u;
    (void)HostQueryFromCache(&Q, kEdidPixio, sizeof(kEdidPixio), 0u, &Info, Modes);
    memset(&Got, 0xAA, sizeof(Got));
    Check(RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_FILLED && Got.FormatBitDepths == 0x00038618u,
          "board switches, set timings 0: the same union without the yuv420 group (0x%08x)", Got.FormatBitDepths);
    // DeepColor 0 经截位的入口（与驱动的 RkgDispVidpnWireFormat 同一次截位；Pixio 的模式全部过锁相环）：开发板实测
    // （DeepColor 0、Pixio 第一个口）`format bit depths 0x00208208 (union over 12 mode(s): rgb 0x02 yuv444 0x02
    // yuv422 0x02 yuv420 0x02, deep color 0 wire format 0 set timings 1)` 时系统报 hdrSupported=0；4:2:2 一组原样后
    // 并集多出 4:2:2 的 10/12 位，4:4:4、RGB 与 4:2:0 仍只有 8 位。
    {
      RKG_DISP_COLORIMETRY_QUERY QCap = Q;     // 独立一份输入，后面各段沿用的 Q、Info 与 Modes 不动
      RKG_DISP_EDID_INFO         InfoCap;
      RKG_DISP_EDID_MODE         ModesCap[RKG_DISP_EDID_MAX_MODES];
      uint32_t                   NCap;

      QCap.Target       = RKG_DISP_PORT0;
      QCap.DeepColor    = 0u;
      QCap.WireFormat   = 0u;
      QCap.SetTimings   = 1u;
      QCap.WireFormatFn = HostWireDeepColorCapped;
      NCap = HostQueryFromCache(&QCap, kEdidPixio, sizeof(kEdidPixio), 1u, &InfoCap, ModesCap);
      memset(&Got, 0xAA, sizeof(Got));
      Check(NCap == 12u && RkgDispEdidColorimetryQuery(&QCap, &Got) == RKG_DISP_COLORIMETRY_FILLED &&
            Got.FormatBitDepths == 0x00238208u &&
            (Got.FormatBitDepths & ((RKG_DISP_WIRE_BITS_10 | RKG_DISP_WIRE_BITS_12) << RKG_DISP_WIRE_SHIFT_Y422)) != 0u,
            "deep color 0 cap, pixio on port 0 (%u mode(s)): union 0x%08x (rgb 8, yuv444 8, yuv422 8/10/12, yuv420 8), "
            "not the all-8-bit 0x00208208 the board answered with hdrSupported=0", NCap, Got.FormatBitDepths);
    }
    // 线路位深函数的入口为空：并集为 0，按 8 位 RGB 报（与"解析不出模式"同一个兜底）。
    Q.WireFormatFn = NULL;
    memset(&Got, 0xAA, sizeof(Got));
    Check(RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_FILLED && Got.FormatBitDepths == 0x00000008u,
          "no wire format entry: the union falls back to rgb 8 bit (0x%08x)", Got.FormatBitDepths);
  }

  // ---- 并集与上报给系统的目标模式表同源：按 dispout_vidpn.c 建第二个口模式表的同一条流水线（解析 → 逐条锁相环 →
  //      端口过滤 → 去重）现算上报给系统的那 10 条，逐条取位深再或起来，必须与类型 19 的并集逐位相同。 ----
  {
    RKG_DISP_EDID_MODE  Parsed[RKG_DISP_EDID_MAX_MODES];
    RKG_DISP_EDID_MODE  Fallback;
    RKG_DISP_EDID_MODE  Tbl[RKG_DISP_EDID_MAX_MODES];
    RKG_DISP_EDID_MODE  Rep[RKG_DISP_EDID_MAX_MODES];
    RKG_DISP_EDID_LIMITS LimB;
    RKG_DISP_EDID_INFO  InfoB;
    uint32_t            PllOk[RKG_DISP_EDID_MAX_MODES];
    uint32_t            Count = 0u;
    uint32_t            NTbl = 0u;
    uint32_t            NRep = 0u;
    uint32_t            Union = 0u;

    LimB.MaxClockKhz = 600000u;
    LimB.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
    LimB.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
    LimB.UseLinkMax = 1u;
    LimB.Y420 = 1u;
    Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &LimB, &InfoB, Parsed, RKG_DISP_EDID_MAX_MODES,
                             &Count) == RKG_DISP_EDID_OK && Count == 12u,
          "pixio parses to the board's 12 mode(s) with the mode table limits (got %u)", Count);
    for (I = 0u; I < Count; I++) {
      RKG_DISP_PHY_ROPLL C;

      PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &C);
    }
    Check(RkgDispEdidModeFromVic(16u, &Fallback) != 0u, "cta 1080p60 fallback is available");
    NTbl = RkgDispCalcPort1Modes(Parsed, PllOk, Count, &Fallback, Tbl, RKG_DISP_EDID_MAX_MODES);
    NRep = RkgDispCalcPort1ReportModes(Tbl, NTbl, Rep, RKG_DISP_EDID_MAX_MODES);
    Check(NRep == 10u, "pixio reports 10 mode(s) after dedup (board: reported 10, got %u)", NRep);
    for (I = 0u; I < NRep; I++) {
      Union |= RkgDispCalcWireFormat(1u, 4u, RKG_DISP_PORT1, &InfoB, Rep[I].ClockKhz, Rep[I].Vic, 1u);
    }
    Check(Union == 0x00638618u,
          "union over the 10 reported modes (board log line by line): 0x%08x", Union);
    memset(&Got, 0xAA, sizeof(Got));
    Q.SetTimings = 1u;
    Q.WireFormatFn = RkgDispCalcWireFormat;
    (void)HostQueryFromCache(&Q, kEdidPixio, sizeof(kEdidPixio), 1u, &Info, Modes);
    Check(RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_FILLED && Got.FormatBitDepths == Union,
          "type 19 union 0x%08x equals the union over the modes the target mode set reports (0x%08x)",
          Got.FormatBitDepths, Union);
  }

  // ---- 门槛是写缓存时那一次校验与解析成功（EdidInfoValid）：板上的两个字节数（256、384）都解析成功；少一块或
  //      非整块的字节在写缓存时就校验不过，EdidInfoValid 为 0，类型 19 拒绝 ----
  memset(&Q, 0, sizeof(Q));
  Q.ContextValid    = 1u;
  Q.TargetCount     = 2u;
  Q.Target          = RKG_DISP_PORT1;
  Q.PixelKhz        = 148500u;
  Q.Vic             = 16u;
  Q.WireFormatFn    = RkgDispCalcWireFormat;
  Check(HostQueryFromCache(&Q, kEdidPixio, sizeof(kEdidPixio), 0u, &Info, Modes) != 0u &&
            RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_FILLED,
        "pixio 384 bytes: the cache write parses, type 19 answers");
  Check(HostQueryFromCache(&Q, kEdidLinkr, 256u, 0u, &Info, Modes) != 0u &&
            RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_NOTHING,
        "linkr 256 bytes: the cache write parses, type 19 answers with no override");
  (void)HostQueryFromCache(&Q, kEdidPixio, 128u, 0u, &Info, Modes);
  Check(Q.EdidInfoValid == 0u && RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_NO_EDID,
        "length mismatch: pixio declares 3 blocks, 128 bytes do not parse at the cache write, type 19 refuses");
  (void)HostQueryFromCache(&Q, kEdidPixio, 256u, 0u, &Info, Modes);
  Check(Q.EdidInfoValid == 0u && RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_NO_EDID,
        "length mismatch: pixio declares 3 blocks, the first 256 bytes (2 blocks) do not parse, type 19 refuses");
  (void)HostQueryFromCache(&Q, kEdidPixio, sizeof(kEdidPixio) - 1u, 0u, &Info, Modes);
  Check(Q.EdidInfoValid == 0u && RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_NO_EDID,
        "a partial block does not parse, type 19 refuses");
  (void)HostQueryFromCache(&Q, kEdidPixio, sizeof(kEdidPixio), 0u, &Info, Modes);
  Q.Info = NULL;
  Check(RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_NO_EDID, "no parsed capabilities: refused");
  Q.Info = &Info;
  Q.EdidInfoValid = 0u;
  Check(RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_NO_EDID,
        "the cache is empty (EdidInfoValid 0): refused, so the board log names the cache state");
  Q.EdidInfoValid = 1u;
  Q.Modes = NULL;
  Check(RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_FILLED && Got.FormatBitDepths == 0x00000008u,
        "no mode list: the union falls back to rgb 8 bit (0x%08x)", Got.FormatBitDepths);
  Q.Modes = Modes;

  // ---- 其余拒绝：没有上下文、目标号越界、空指针 ----
  Q.ContextValid = 0u;
  Check(RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_NO_CONTEXT, "no display context: refused");
  Q.ContextValid = 1u;
  Q.Target = 2u;
  Check(RkgDispEdidColorimetryQuery(&Q, &Got) == RKG_DISP_COLORIMETRY_BAD_TARGET, "target 2: refused");
  Q.Target = RKG_DISP_PORT1;
  Check(RkgDispEdidColorimetryQuery(NULL, &Got) == RKG_DISP_COLORIMETRY_BAD_INPUT &&
        RkgDispEdidColorimetryQuery(&Q, NULL) == RKG_DISP_COLORIMETRY_SMALL_OUT,
        "null query struct or null answer buffer: refused");
}

// D118 打开 HDR 时系统要的源模式像素格式，以及 HdrCaps = 1 时目标模式集的线路格式（HdrCaps 不改 WireFormat；
// 不是测试档的取值 4 与 0 相同按自动算）。
// 真实输入（开发板实测）：
//   * 两台显示器的链路能力位：Pixio `link info: target 1 caps 0x6`、Linkr `target 0 caps 0x0`，由两份板上 EDID 现场算；
//   * 提交时系统 pin 的源模式格式 21（`commit: source 0 #3 1920x1080 stride 7680 fmt 21`）；
//   * 目标 1 的模式表线路位（WireFormat 0、DeepColor 1、SetTimings 1），板上旧驱动的日志：4K60 `rgb 0x02 yuv444 0x02
//     yuv422 0x0e yuv420 0x00`、2560x1440@60 `rgb 0x06 yuv444 0x06 yuv422 0x0e yuv420 0x00`、1080p120 `rgb 0x02 yuv444 0x06
//     yuv422 0x0e yuv420 0x00`、1080p60 `rgb 0x06 yuv444 0x06 yuv422 0x0e yuv420 0x0e`。按厂商的模式能力改后有两处不同：
//     1080p120 的 RGB 10 位（字符率 371 250 不超过链路上限 600 MHz，旧规则按 HDMI 1.4 VSDB 的 330 MHz 判）与 1080p60 的
//     4:2:0 不报 12 位（0x06）。下表是改后的期望。
// 枚举的"未指定"值 D3DDDIFMT_UNKNOWN（0，shared/d3dukmdt.h）与越界值 0xFFFFFFFF 各输入一遍。
void
TestHdrSourceMode (void)
{
  static const uint32_t HdrVals[4] = { 0u, 1u, 2u, 0xFFFFFFFFu };
  static const uint32_t CapVals[4] = { 0x0u, 0x2u, 0x4u, 0x6u };
  // 板上目标 1 的四条模式：像素时钟、VIC 与 WireFormat 0 时报的四组位（RGB、4:4:4、4:2:2、4:2:0）。
  static const struct {
    uint32_t    Khz;
    uint32_t    Vic;
    uint32_t    Rgb;
    uint32_t    Y444;
    uint32_t    Y422;
    uint32_t    Y420;
    const char *Name;
  } Board[4] = {
    { 594000u, 97u, 0x02u, 0x02u, 0x0Eu, 0x00u, "3840x2160@60" },
    { 241700u, 0u, 0x06u, 0x06u, 0x0Eu, 0x00u, "2560x1440@60" },
    { 297000u, 63u, 0x06u, 0x06u, 0x0Eu, 0x00u, "1920x1080@120" },
    { 148500u, 16u, 0x06u, 0x06u, 0x0Eu, 0x06u, "1920x1080@60" },
  };
  RKG_DISP_EDID_LIMITS        Lim420;
  RKG_DISP_EDID_INFO          Pk;
  RKG_DISP_EDID_INFO          Lk;
  RKG_DISP_EDID_MODE          Modes[RKG_DISP_EDID_MAX_MODES];
  uint32_t                    N = 0u;
  uint32_t                    PkCaps;
  uint32_t                    LkCaps;
  uint32_t                    W;
  uint32_t                    W4;
  uint32_t                    H;
  uint32_t                    S;
  uint32_t                    C;
  uint32_t                    I;
  uint32_t                    Bad = 0u;

  Section("DSP-HDR-HDR10 hdr source mode");

  // ---- 两份板上 EDID：按 SetTimings 1 的上限解析（与开发板这次的开关相同），链路能力位与板上日志一致 ----
  Lim420.MaxClockKhz = 600000u;
  Lim420.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim420.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim420.UseLinkMax = 1u;
  Lim420.Y420 = 1u;
  memset(&Pk, 0, sizeof(Pk));
  memset(&Lk, 0, sizeof(Lk));
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim420, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK, "pixio real edid parses with the set timings 1 limits (%u mode(s))", N);
  Check(RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim420, &Lk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK, "linkr real edid parses (%u mode(s))", N);
  PkCaps = RkgDispCalcMonitorLinkCaps(&Pk, 0u);
  LkCaps = RkgDispCalcMonitorLinkCaps(&Lk, 0u);
  Check(PkCaps == 0x6u && LkCaps == 0x0u,
        "link caps from the board edids: pixio 0x%x (board: caps 0x6), linkr 0x%x (board: caps 0x0)", PkCaps, LkCaps);

  // ---- 要另报的 HDR 源模式格式：只有 HdrCaps 恰为 1、SetTimings 非 0、目标报位 2 时是 31 ----
  for (H = 0u; H < 4u; H++) {
    for (S = 0u; S < 2u; S++) {
      for (C = 0u; C < 4u; C++) {
        uint32_t Want = (HdrVals[H] == 1u && S != 0u && (CapVals[C] & 0x4u) != 0u) ? 31u : 0u;

        if (RkgDispCalcHdrSourceFormat(HdrVals[H], S, CapVals[C]) != Want) {
          Bad++;
          printf("    hdr source format: HdrCaps 0x%x SetTimings %u caps 0x%x -> %u, want %u\n", HdrVals[H], S,
                 CapVals[C], RkgDispCalcHdrSourceFormat(HdrVals[H], S, CapVals[C]), Want);
        }
      }
    }
  }
  Check(Bad == 0u, "hdr source format over HdrCaps {0,1,2,0xffffffff} x SetTimings {0,1} x caps {0,2,4,6}: 31 only "
        "for HdrCaps 1, SetTimings 1 and bit 2 (%u wrong)", Bad);
  Check(RkgDispCalcHdrSourceFormat(1u, 1u, PkCaps) == 31u && RkgDispCalcHdrSourceFormat(1u, 1u, LkCaps) == 0u,
        "board switches (HdrCaps 1, SetTimings 1): pixio gets the 31 source modes, linkr does not");
  Check(RkgDispCalcHdrSourceFormat(1u, 0u, PkCaps) == 0u && RkgDispCalcHdrSourceFormat(0u, 1u, PkCaps) == 0u,
        "pixio without SetTimings or without HdrCaps: no 31 source mode (the source mode set is unchanged)");
  Check(RkgDispCalcHdrSourceFormat(1u, 0xFFFFFFFFu, PkCaps) == 31u && RkgDispCalcHdrSourceFormat(1u, 1u, 0x4u) == 31u,
        "any non-zero SetTimings counts; bit 2 alone is enough");

  // ---- 提交时收不收：21、22 恒收；31 只在 HdrCaps 1 且 SetTimings 非 0 时收；其余（含 UNKNOWN 0 与越界值）不收 ----
  Check(RkgDispCalcCommitSourceFormatOk(21u, 0u, 0u) == 1u && RkgDispCalcCommitSourceFormatOk(22u, 0u, 0u) == 1u &&
        RkgDispCalcCommitSourceFormatOk(21u, 1u, 1u) == 1u && RkgDispCalcCommitSourceFormatOk(22u, 2u, 1u) == 1u,
        "fmt 21 (board value) and 22 are taken whatever the switches");
  Check(RkgDispCalcCommitSourceFormatOk(31u, 1u, 1u) == 1u && RkgDispCalcCommitSourceFormatOk(31u, 1u, 0u) == 0u &&
        RkgDispCalcCommitSourceFormatOk(31u, 0u, 1u) == 0u && RkgDispCalcCommitSourceFormatOk(31u, 2u, 1u) == 0u &&
        RkgDispCalcCommitSourceFormatOk(31u, 0xFFFFFFFFu, 1u) == 0u,
        "fmt 31 is taken only with HdrCaps 1 and SetTimings 1");
  Check(RkgDispCalcCommitSourceFormatOk(0u, 1u, 1u) == 0u && RkgDispCalcCommitSourceFormatOk(35u, 1u, 1u) == 0u &&
        RkgDispCalcCommitSourceFormatOk(113u, 1u, 1u) == 0u && RkgDispCalcCommitSourceFormatOk(20u, 1u, 1u) == 0u &&
        RkgDispCalcCommitSourceFormatOk(0xFFFFFFFFu, 1u, 1u) == 0u,
        "unknown 0, a2r10g10b10 35, fp16 113, r8g8b8 20 and 0xffffffff are refused even with both switches on");

  // ---- 提交记录的扫描格式：31 记成 21，其余原样 ----
  Check(RkgDispCalcCommitScanFormat(31u) == 21u && RkgDispCalcCommitScanFormat(21u) == 21u &&
        RkgDispCalcCommitScanFormat(22u) == 22u && RkgDispCalcCommitScanFormat(35u) == 35u &&
        RkgDispCalcCommitScanFormat(0u) == 0u && RkgDispCalcCommitScanFormat(0xFFFFFFFFu) == 0xFFFFFFFFu,
        "scan format: 31 -> 21; 21, 22, 35, 0 and 0xffffffff unchanged");

  // ---- 线路格式：WireFormat 0 时与上表四条模式逐组相同；4（不是测试档的取值，按 0 算）与 0 逐位相同 ----
  for (I = 0u; I < 4u; I++) {
    W = RkgDispCalcWireFormat(1u, 0u, RKG_DISP_PORT1, &Pk, Board[I].Khz, Board[I].Vic, 1u);
    W4 = RkgDispCalcWireFormat(1u, 4u, RKG_DISP_PORT1, &Pk, Board[I].Khz, Board[I].Vic, 1u);
    Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == Board[I].Rgb &&
          RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == Board[I].Y444 &&
          RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == Board[I].Y422 &&
          RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y420) == Board[I].Y420,
          "pixio %s, WireFormat 0: same as the board mode list (0x%08x)", Board[I].Name, W);
    Check(W4 == W && ((W4 >> 26) & 0x3Fu) == 0u && (W4 & 3u) == 0u,
          "pixio %s, WireFormat 4: the same bits as 0 (0x%08x)", Board[I].Name, W4);
  }
  // 4K60：RGB 只有 8 位（10 位字符率 742 500 超过 600 MHz），4:4:4 只有 8 位，4:2:2 有 8/10/12 位（字符率 594 000）。
  W4 = RkgDispCalcWireFormat(1u, 4u, RKG_DISP_PORT1, &Pk, 594000u, 97u, 1u);
  Check(W4 == ((0x02u << RKG_DISP_WIRE_SHIFT_RGB) | (0x02u << RKG_DISP_WIRE_SHIFT_Y444) |
               (0x0Eu << RKG_DISP_WIRE_SHIFT_Y422)),
        "pixio 4k60, WireFormat 4: rgb 8, yuv444 8, yuv422 8/10/12 (0x%08x)", W4);
  // 1080p60：RGB 与 4:4:4 都有 8/10 位，4:2:2 有 8/10/12 位，4:2:0 有 8/10 位。
  W4 = RkgDispCalcWireFormat(1u, 4u, RKG_DISP_PORT1, &Pk, 148500u, 16u, 1u);
  Check(W4 == ((0x06u << RKG_DISP_WIRE_SHIFT_RGB) | (0x06u << RKG_DISP_WIRE_SHIFT_Y444) |
               (0x0Eu << RKG_DISP_WIRE_SHIFT_Y422) | (0x06u << RKG_DISP_WIRE_SHIFT_Y420)),
        "pixio 1080p60, WireFormat 4: rgb 8/10, yuv444 8/10, yuv422 8/10/12, yuv420 8/10 (0x%08x)", W4);
  // Linkr 1080p60（第一个口；没有深色声明）：RGB 8 位，4:4:4 8 位，4:2:2 8/10/12 位，与 0 相同。
  W = RkgDispCalcWireFormat(1u, 0u, RKG_DISP_PORT0, &Lk, 148500u, 16u, 1u);
  W4 = RkgDispCalcWireFormat(1u, 4u, RKG_DISP_PORT0, &Lk, 148500u, 16u, 1u);
  Check(W4 == W && RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "linkr 1080p60, WireFormat 4: the same as 0 (0x%08x): rgb 8, yuv444 8, yuv422 8/10/12", W4);
  // 测试档 1、2、3 不受影响：2 仍只留 4:2:2 的 8/10/12 位。
  W = RkgDispCalcWireFormat(1u, 2u, RKG_DISP_PORT1, &Pk, 594000u, 97u, 1u);
  Check(RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_RGB) == 0x00u &&
        RKG_DISP_WIRE_GROUP(W, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu,
        "pixio 4k60, WireFormat 2 (test switch): still yuv422 8/10/12 only (0x%08x)", W);

  // ---- 模式行为请求（DxgkDdiControlModeBehavior）的判定，输入按 SDK 头的取值各一遍：请求 0、0x1、0x2、0x3、
  //      0xFFFFFFFC（只置保留位）与 0xFFFFFFFF，HdrCaps 0、1、2 与 0xFFFFFFFF，显示上下文不在单独一组。
  //      PrioritizeHDR 只在显示上下文在（GpuDisplay 非 0）且 HdrCaps 恰为 1 时满足；ColorimetricControl 恒
  //      不满足（系统下发校准色度的 DxgkDdiSetTargetAdjustedColorimetry 没挂）；没请求的位与保留位两个结果
  //      都为 0；返回的两个原因名与结果一致。 ----
  {
    static const uint32_t ReqVals[6] = { 0x0u, 0x1u, 0x2u, 0x3u, 0xFFFFFFFCu, 0xFFFFFFFFu };
    static const uint32_t BehaviorCaps[4] = { 0x0u, 0x1u, 0x2u, 0xFFFFFFFFu };
    uint32_t              Rq;
    uint32_t              Cp;
    uint32_t              Sat;
    uint32_t              Not;
    uint32_t              WantSat;
    uint32_t              WantNot;
    uint32_t              WhyH;
    uint32_t              WhyC;

    for (Rq = 0u; Rq < 6u; Rq++) {
      for (Cp = 0u; Cp < 4u; Cp++) {
        WantSat = (((ReqVals[Rq] & 0x1u) != 0u) && BehaviorCaps[Cp] == 1u) ? 0x1u : 0u;
        WantNot = (ReqVals[Rq] & 0x3u) & ~WantSat;
        RkgDispCalcModeBehaviorAnswer(ReqVals[Rq], 1u, BehaviorCaps[Cp], &Sat, &Not, &WhyH, &WhyC);
        Check(Sat == WantSat && Not == WantNot && (Sat & Not) == 0u,
              "mode behavior request 0x%08x, hdr caps 0x%x: satisfied 0x%x not satisfied 0x%x (want 0x%x/0x%x)",
              ReqVals[Rq], BehaviorCaps[Cp], Sat, Not, WantSat, WantNot);
        Check(WhyH == ((Sat & 0x1u) != 0u ? RKG_DISP_BEHAVIOR_WHY_HDR_ON : RKG_DISP_BEHAVIOR_WHY_HDR_CAPS) &&
              WhyC == RKG_DISP_BEHAVIOR_WHY_COLOR_NO_DDI,
              "mode behavior request 0x%08x, hdr caps 0x%x: reasons name the fields (hdr %s, colorimetry %s)",
              ReqVals[Rq], BehaviorCaps[Cp], RkgDispCalcModeBehaviorWhyName(WhyH), RkgDispCalcModeBehaviorWhyName(WhyC));
      }
    }
    // 板上开关（HdrCaps 1、显示上下文在）请求两位：PrioritizeHDR 满足、ColorimetricControl 不满足。
    RkgDispCalcModeBehaviorAnswer(0x3u, 1u, 1u, &Sat, &Not, &WhyH, &WhyC);
    Check(Sat == 0x1u && Not == 0x2u && WhyH == RKG_DISP_BEHAVIOR_WHY_HDR_ON &&
          WhyC == RKG_DISP_BEHAVIOR_WHY_COLOR_NO_DDI,
          "board switches with both bits requested: hdr satisfied, colorimetric control not (satisfied 0x%x, "
          "not satisfied 0x%x)", Sat, Not);
    // 显示上下文不在（GpuDisplay 0）：两个行为都没有，原因写出是哪一项。
    RkgDispCalcModeBehaviorAnswer(0x3u, 0u, 1u, &Sat, &Not, &WhyH, &WhyC);
    Check(Sat == 0x0u && Not == 0x3u && WhyH == RKG_DISP_BEHAVIOR_WHY_HDR_DISPLAY &&
          WhyC == RKG_DISP_BEHAVIOR_WHY_COLOR_NO_DDI,
          "no display context: neither behavior is answered (satisfied 0x%x, not satisfied 0x%x)", Sat, Not);
  }
}

// D133 逐条源模式另报不报 10 位的 HDR 源模式格式（RkgDispCalcHdrSourceModeFormat）。
// 真实输入（开发板实测）：
//   * Pixio 在第二个口，开关 HdrCaps 1、SetTimings 1，链路能力位 0x6，桌面窗口 CLUSTER1（DeskCluster 两位都开）；
//   * 桌面 3840x2160 与 1920x1080 两种状态下的枚举行都是 `enum: path 0->1 … src added 12 mode(s) first 3840x2160
//     (6 in fmt 31 for hdr)`：6 个尺寸各一份 8 位、一份 10 位，其中有 3840x2160。尺寸由板上 EDID 现场解析；
//   * 打开 HDR 时系统 pin 的 10 位源模式：`commit: source 0 #6 1920x1080 stride 7680 fmt 21 (pinned fmt 31, …)`；
//   * Linkr 在第一个口，链路能力位 0x0，桌面窗口 ESMART2 或 CLUSTER2。
// 窗口号没有"未指定"的枚举值：记录未知的 0（与 CLUSTER0 同值）、8 个窗口号、表外的 4 与越界值 0xFFFFFFFF 各输入一遍。
void
TestHdrSourceModeSize (void)
{
  static const uint32_t HdrVals[4] = { 0u, 1u, 2u, 0xFFFFFFFFu };
  static const uint32_t CapVals[4] = { 0x0u, 0x2u, 0x4u, 0x6u };
  // 窗口号没有"未指定"的枚举值：四个 Cluster 窗口（含目标 2 桌面窗口 CLUSTER0）、四个 Esmart 窗口、表外的 4 与
  // 未知哨兵 0xFFFFFFFF 各输入一遍。
  static const struct {
    uint32_t Window;
    uint32_t Ok;
  } Wins[10] = {
    { RKG_DISP_WIN_CLUSTER0, 1u }, { RKG_DISP_WIN_CLUSTER1, 1u }, { RKG_DISP_WIN_ESMART0, 0u },
    { RKG_DISP_WIN_ESMART1, 0u },  { RKG_DISP_WIN_CLUSTER2, 1u }, { RKG_DISP_WIN_CLUSTER3, 1u },
    { RKG_DISP_WIN_ESMART2, 0u },  { RKG_DISP_WIN_ESMART3, 0u },  { 4u, 0u },
    { 0xFFFFFFFFu, 0u },
  };
  static const struct {
    uint32_t W;
    uint32_t H;
    uint32_t Ok;
  } Sizes[10] = {
    { 3840u, 2160u, 1u }, { 1920u, 1080u, 1u }, { 640u, 480u, 1u }, { 4096u, 2304u, 1u }, { 4096u, 4320u, 1u },
    { 4097u, 2160u, 0u }, { 3840u, 4321u, 0u }, { 0u, 1080u, 0u },  { 1920u, 0u, 0u },
    { 0xFFFFFFFFu, 0xFFFFFFFFu, 0u },
  };
  RKG_DISP_EDID_LIMITS Lim420;
  RKG_DISP_EDID_INFO   Pk;
  RKG_DISP_EDID_INFO   Lk;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   LkModes[RKG_DISP_EDID_MAX_MODES];
  uint32_t             N = 0u;
  uint32_t             LkN = 0u;
  uint32_t             PkCaps;
  uint32_t             LkCaps;
  uint32_t             Why = 0xFFu;
  uint32_t             H;
  uint32_t             S;
  uint32_t             C;
  uint32_t             I;
  uint32_t             J;
  uint32_t             Bad = 0u;
  uint32_t             SizeCount = 0u;
  uint32_t             HdrCount = 0u;
  uint32_t             MaxW = 0u;
  uint32_t             MaxH = 0u;
  uint32_t             Has4k = 0u;
  uint32_t             Has1080 = 0u;

  Section("DSP-HDR-HDR10 hdr source mode per size");

  Lim420.MaxClockKhz = 600000u;
  Lim420.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim420.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim420.UseLinkMax = 1u;
  Lim420.Y420 = 1u;
  memset(&Pk, 0, sizeof(Pk));
  memset(&Lk, 0, sizeof(Lk));
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim420, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK &&
        RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim420, &Lk, LkModes, RKG_DISP_EDID_MAX_MODES, &LkN) ==
        RKG_DISP_EDID_OK, "both board edids parse (pixio %u mode(s), linkr %u mode(s))", N, LkN);
  PkCaps = RkgDispCalcMonitorLinkCaps(&Pk, 0u);
  LkCaps = RkgDispCalcMonitorLinkCaps(&Lk, 0u);

  // ---- 板上那一行枚举：Pixio 的每个尺寸都另报 31，共 6 个，最大的是 3840x2160 ----
  for (I = 0u; I < N; I++) {
    uint32_t Seen = 0u;

    for (J = 0u; J < I; J++) {
      if (Modes[J].HDisplay == Modes[I].HDisplay && Modes[J].VDisplay == Modes[I].VDisplay) {
        Seen = 1u;
      }
    }
    if (Seen != 0u) {
      continue;                              // 同尺寸的第二条：系统按"已在本集"不收，不重复计
    }
    SizeCount++;
    if (RkgDispCalcHdrSourceModeFormat(1u, 1u, PkCaps, RKG_DISP_WIN_CLUSTER1, Modes[I].HDisplay, Modes[I].VDisplay,
                                       &Why) == 31u && Why == RKG_DISP_HDR_SRC_OK) {
      HdrCount++;
      if ((uint64_t)Modes[I].HDisplay * Modes[I].VDisplay > (uint64_t)MaxW * MaxH) {
        MaxW = Modes[I].HDisplay;
        MaxH = Modes[I].VDisplay;
      }
      if (Modes[I].HDisplay == 3840u && Modes[I].VDisplay == 2160u) {
        Has4k = 1u;
      }
      if (Modes[I].HDisplay == 1920u && Modes[I].VDisplay == 1080u) {
        Has1080 = 1u;
      }
    }
  }
  Check(SizeCount == 6u && HdrCount == 6u,
        "pixio on port 1 (board: 12 source modes, 6 in fmt 31): %u size(s), %u of them also in fmt 31", SizeCount,
        HdrCount);
  Check(Has4k == 1u && Has1080 == 1u && MaxW == 3840u && MaxH == 2160u,
        "3840x2160 and 1920x1080 are both among the fmt 31 sizes, the largest is %ux%u", MaxW, MaxH);
  Check(RkgDispCalcHdrSourceModeFormat(1u, 1u, PkCaps, RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, NULL) == 31u &&
        RkgDispCalcHdrSourceModeFormat(1u, 1u, PkCaps, RKG_DISP_WIN_CLUSTER1, 1920u, 1080u, NULL) == 31u,
        "3840x2160 (the 60 hz desktop) and 1920x1080 (board: pinned fmt 31) get fmt 31; the reason pointer may be null");

  // ---- 路径的三个条件：窗口与尺寸都成立时与路径级判定逐项相同，原因按开关、SetTimings、链路能力位的顺序 ----
  for (H = 0u; H < 4u; H++) {
    for (S = 0u; S < 2u; S++) {
      for (C = 0u; C < 4u; C++) {
        uint32_t WantWhy = (HdrVals[H] != 1u) ? RKG_DISP_HDR_SRC_SWITCH
                           : ((S == 0u) ? RKG_DISP_HDR_SRC_SET_TIMINGS
                              : (((CapVals[C] & 0x4u) == 0u) ? RKG_DISP_HDR_SRC_LINK : RKG_DISP_HDR_SRC_OK));
        uint32_t Got = RkgDispCalcHdrSourceModeFormat(HdrVals[H], S, CapVals[C], RKG_DISP_WIN_CLUSTER1, 3840u, 2160u,
                                                      &Why);

        if (Got != RkgDispCalcHdrSourceFormat(HdrVals[H], S, CapVals[C]) || Why != WantWhy) {
          Bad++;
          printf("    per size: HdrCaps 0x%x SetTimings %u caps 0x%x -> %u reason %u, want reason %u\n", HdrVals[H], S,
                 CapVals[C], Got, Why, WantWhy);
        }
      }
    }
  }
  Check(Bad == 0u, "on a cluster window at 3840x2160 the per-size answer equals the per-path one over HdrCaps "
        "{0,1,2,0xffffffff} x SetTimings {0,1} x caps {0,2,4,6}, reasons in the order switch, set timings, link "
        "(%u wrong)", Bad);
  Check(RkgDispCalcHdrSourceModeFormat(1u, 1u, LkCaps, RKG_DISP_WIN_CLUSTER2, 1920u, 1080u, &Why) == 0u &&
        Why == RKG_DISP_HDR_SRC_LINK,
        "linkr (board: caps 0x0) on cluster2: no fmt 31, reason link (%s)", RkgDispCalcHdrSourceWhyName(Why));
  // 路径不走 HDR 时不报硬件原因：枚举只为后两个原因写日志。
  Check(RkgDispCalcHdrSourceModeFormat(0u, 1u, PkCaps, RKG_DISP_WIN_ESMART0, 0u, 0u, &Why) == 0u &&
        Why == RKG_DISP_HDR_SRC_SWITCH,
        "HdrCaps 0 on an esmart window with an empty size: the reason is the switch, not the hardware");
  Check(RkgDispCalcHdrSourceModeFormat(1u, 1u, LkCaps, RKG_DISP_WIN_ESMART2, 5000u, 5000u, &Why) == 0u &&
        Why == RKG_DISP_HDR_SRC_LINK,
        "linkr on esmart2 with an oversized mode: the reason is the link caps, not the hardware");

  // ---- 桌面窗口：四个 Cluster 窗口（含目标 2 的 CLUSTER0）都报；Esmart、表外 4 与未知哨兵 0xFFFFFFFF 都不报，原因是窗口 ----
  Bad = 0u;
  for (I = 0u; I < 10u; I++) {
    uint32_t Got = RkgDispCalcHdrSourceModeFormat(1u, 1u, PkCaps, Wins[I].Window, 3840u, 2160u, &Why);

    if (Got != ((Wins[I].Ok != 0u) ? 31u : 0u) ||
        Why != ((Wins[I].Ok != 0u) ? RKG_DISP_HDR_SRC_OK : RKG_DISP_HDR_SRC_WINDOW)) {
      Bad++;
      printf("    per size: window %u -> %u reason %u\n", Wins[I].Window, Got, Why);
    }
  }
  Check(Bad == 0u, "desktop window: cluster0..3 report fmt 31 at 3840x2160; the four esmart windows, 4 and "
        "0xffffffff do not, reason window (%u wrong)", Bad);
  Check(RkgDispCalcHdrSourceModeFormat(1u, 1u, PkCaps, RKG_DISP_WIN_ESMART0, 1920u, 1080u, &Why) == 0u &&
        Why == RKG_DISP_HDR_SRC_WINDOW,
        "port 1 with its desktop on esmart0 (DeskCluster bit1 off): 1920x1080 is not reported either (%s)",
        RkgDispCalcHdrSourceWhyName(Why));

  // ---- 尺寸：不超过 4096x4320 的都报；宽或高为 0、超过上限的不报，原因是尺寸；窗口不行时先报窗口 ----
  Bad = 0u;
  for (I = 0u; I < 10u; I++) {
    uint32_t Got = RkgDispCalcHdrSourceModeFormat(1u, 1u, PkCaps, RKG_DISP_WIN_CLUSTER1, Sizes[I].W, Sizes[I].H, &Why);

    if (Got != ((Sizes[I].Ok != 0u) ? 31u : 0u) ||
        Why != ((Sizes[I].Ok != 0u) ? RKG_DISP_HDR_SRC_OK : RKG_DISP_HDR_SRC_SIZE)) {
      Bad++;
      printf("    per size: %ux%u -> %u reason %u\n", Sizes[I].W, Sizes[I].H, Got, Why);
    }
  }
  Check(Bad == 0u, "size: 3840x2160, 1920x1080, 640x480, 4096x2304 and 4096x4320 report fmt 31; 4097x2160, "
        "3840x4321, a zero width or height and 0xffffffff do not, reason size (%u wrong)", Bad);
  Check(RKG_DISP_HDR_SRC_MAX_W == 4096u && RKG_DISP_HDR_SRC_MAX_H == 4320u &&
        RKG_DISP_HDR_SRC_MAX_W == RKG_DISP_SCALE_MAX_SRCW,
        "the size limit is the vop2 window input limit 4096x4320 (same width as the scaling source limit)");
  Check(RkgDispCalcHdrSourceModeFormat(1u, 1u, PkCaps, RKG_DISP_WIN_ESMART2, 4097u, 0u, &Why) == 0u &&
        Why == RKG_DISP_HDR_SRC_WINDOW, "an esmart window with a bad size: the window is named first");

  // ---- 原因码的说明：六个码各有一条、互不相同，表外的值回 unknown ----
  Bad = 0u;
  for (I = 0u; I < RKG_DISP_HDR_SRC_WHY_COUNT; I++) {
    const char *Name = RkgDispCalcHdrSourceWhyName(I);

    if (Name == NULL || Name[0] == '\0' || strcmp(Name, "unknown") == 0) {
      Bad++;
    }
    for (J = 0u; J < I; J++) {
      if (strcmp(Name, RkgDispCalcHdrSourceWhyName(J)) == 0) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u && strcmp(RkgDispCalcHdrSourceWhyName(RKG_DISP_HDR_SRC_WHY_COUNT), "unknown") == 0 &&
        strcmp(RkgDispCalcHdrSourceWhyName(0xFFFFFFFFu), "unknown") == 0,
        "reason names: %u codes each have their own text, values outside the table are unknown",
        (uint32_t)RKG_DISP_HDR_SRC_WHY_COUNT);
}

// =====================================================================================================================
// DSP-HDR-HDR10 default：开关 HdrCaps 没写时 HDR10 各项都做，注册表写 0 才关；新入口没挂时按 0 处理
// =====================================================================================================================
// 缺省值只引用 dispout_regs.h 的 RKG_DISP_DEF_HDR_CAPS（驱动的 RkgDispCreate 读开关时传的同一个常量），经保留原值
// 的读法 RkgDispCalcRawSwitch 与有效值判定 RkgDispCalcHdrCapsEffective 之后，交读上下文 HdrCaps 的各处判定：
// 类型 16 的两位（RkgDispCalcHdrCaps）、模式行为请求（RkgDispCalcModeBehaviorAnswer）、格式 31 的源模式与提交核对
// （RkgDispCalcHdrSourceFormat、RkgDispCalcCommitSourceFormatOk）、线路格式开关的连带（有效值为 1 时 WireFormat 按
// 4 算）。挂接结果取 RKG_DISP_DEF_SET_TIMINGS 经 RkgDispCalcDisplaySwitch 与 RkgDispCalcSetTimingHook 的结果。
// 注册表开关没有"未定"取值：没写、0、1、2 与 0xFFFFFFFF 各输入一遍。
// 真实输入：两份开发板 EDID（kEdidLinkr 是主屏，没有 HDR 静态元数据块、没有 DC_30BIT；kEdidPixio 声明两者）与
// 开发板模式的像素时钟 148 500 kHz（1080p60，VIC 16）、594 000 kHz（3840x2160@60，VIC 97）。开发板实测 HdrCaps 为 1
// 时 Pixio 的类型 19 应答（旧驱动 0x00208218：RGB 8/10 位，YCbCr 三组只有 8 位；线路格式开关 4 现与 0 相同）。
void
TestHdrCapsDefault (void)
{
  static const struct {
    uint32_t    FromRegistry;
    uint32_t    Value;
    uint32_t    Raw;          // 读到的原值
    uint32_t    Eff;          // 新入口挂着时的有效值
    uint32_t    On;           // HDR 各项做不做
    const char *Name;
  } Rows[] = {
    { 0u, 0u,          1u,          1u,          1u, "not set" },
    { 0u, 0xFFFFFFFFu, 1u,          1u,          1u, "not set (the value argument is ignored)" },
    { 1u, 0u,          0u,          0u,          0u, "registry 0" },
    { 1u, 1u,          1u,          1u,          1u, "registry 1" },
    { 1u, 2u,          2u,          2u,          0u, "registry 2 (kept as read, only 1 turns hdr on)" },
    { 1u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u, "registry 0xFFFFFFFF (kept as read, only 1 turns hdr on)" },
  };
  static const uint32_t Vals[4] = { 0u, 1u, 2u, 0xFFFFFFFFu };
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Pk;
  RKG_DISP_EDID_INFO   Lk;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  uint32_t             N = 0u;
  uint32_t             Def;
  uint32_t             Hook;
  uint32_t             NoHook;
  uint32_t             StimOn;
  uint32_t             Eff;
  uint32_t             Why;
  uint32_t             Sat;
  uint32_t             Not;
  uint32_t             WhyH;
  uint32_t             WhyC;
  uint32_t             Deep;
  uint32_t             W0;
  uint32_t             W4;
  uint32_t             i;
  uint32_t             h;

  Section("DSP-HDR-HDR10 default");

  StimOn = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_SET_TIMINGS, 0u, 0u);
  Hook = RkgDispCalcSetTimingHook(StimOn);
  NoHook = RkgDispCalcSetTimingHook(RkgDispCalcDisplaySwitch(RKG_DISP_DEF_SET_TIMINGS, 1u, 0u));
  Check(Hook == 1u && NoHook == 0u, "SetTimings not set hooks the new entry, registry 0 does not");

  // 读法与有效值：没写 → 1；写 0 → 0；写 1 → 1；写 2 与 0xFFFFFFFF 保留原值，各处判定只认 1。
  for (i = 0u; i < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); i++) {
    uint32_t Raw = RkgDispCalcRawSwitch(RKG_DISP_DEF_HDR_CAPS, Rows[i].FromRegistry, Rows[i].Value);

    Why = 99u;
    Eff = RkgDispCalcHdrCapsEffective(Raw, 1u, Hook, &Why);
    Check(Raw == Rows[i].Raw && Eff == Rows[i].Eff &&
          Why == ((Rows[i].On != 0u) ? RKG_DISP_HDR_EFF_ON : RKG_DISP_HDR_EFF_SWITCH) &&
          RkgDispCalcHdrCaps(30u, Eff) == ((Rows[i].On != 0u) ? 0x18u : 0u),
          "HdrCaps %s -> read 0x%x, effective 0x%x, type 16 bits 0x%02x", Rows[i].Name, Raw, Eff,
          RkgDispCalcHdrCaps(30u, Eff));
  }
  Def = RkgDispCalcRawSwitch(RKG_DISP_DEF_HDR_CAPS, 0u, 0u);

  // 类型 16 的两位：缺省值在 3.0 的档两位都报，2.6 只有 HdrARGB10ScanoutSupport。
  Check(RkgDispCalcHdrCaps(30u, RKG_DISP_DEF_HDR_CAPS) == 0x18u,
        "default at ddi 3.0: HdrARGB10ScanoutSupport and Hdr10MetadataSupport are both reported");
  Check(RkgDispCalcHdrCaps(26u, RKG_DISP_DEF_HDR_CAPS) == 0x08u,
        "default at ddi 2.6: only HdrARGB10ScanoutSupport is reported");

  // 连带：开关原值 0、1、2、0xFFFFFFFF × 新入口挂与不挂。只有"1 而没挂"回 0，原因是新入口；其余回原值。
  for (i = 0u; i < 4u; i++) {
    for (h = 0u; h < 2u; h++) {
      uint32_t Want = (Vals[i] == 1u && h == 0u) ? 0u : Vals[i];
      uint32_t WantWhy = (Vals[i] != 1u) ? RKG_DISP_HDR_EFF_SWITCH
                                         : ((h == 0u) ? RKG_DISP_HDR_EFF_NO_SET_TIMINGS : RKG_DISP_HDR_EFF_ON);

      Why = 99u;
      Eff = RkgDispCalcHdrCapsEffective(Vals[i], 1u, h, &Why);
      Check(Eff == Want && Why == WantWhy, "HdrCaps 0x%x, DxgkDdiSetTimingsFromVidPn %s -> effective 0x%x (why %u)",
            Vals[i], (h != 0u) ? "hooked" : "not hooked", Eff, Why);
    }
  }
  // 显示 DDI 没挂（GpuDisplay 0）时开关没读注册表、取缺省：有效值 0，原因先于新入口判。
  Why = 99u;
  Check(RkgDispCalcHdrCapsEffective(Def, 0u, Hook, &Why) == 0u && Why == RKG_DISP_HDR_EFF_NO_DISPLAY &&
        RkgDispCalcHdrCapsEffective(Def, 0u, NoHook, &Why) == 0u && Why == RKG_DISP_HDR_EFF_NO_DISPLAY &&
        RkgDispCalcHdrCapsEffective(0u, 0u, Hook, &Why) == 0u && Why == RKG_DISP_HDR_EFF_SWITCH,
        "GpuDisplay 0: the default is treated as 0 (no display ddi), a switch that is not 1 keeps its own reason");
  Check(RkgDispCalcHdrCapsEffective(Def, 1u, Hook, NULL) == 1u, "the reason pointer may be NULL");

  // 缺省值接到模式行为请求：有效值为缺省值时 PrioritizeHDR 满足，为 0 时不满足；SetTimings 写 0 时缺省值被按 0
  // 处理，同样不满足，类型 16 一位都不报，格式 31 的源模式不报、提交时不收。
  Eff = RkgDispCalcHdrCapsEffective(Def, 1u, Hook, NULL);
  RkgDispCalcModeBehaviorAnswer(0x1u, 1u, Eff, &Sat, &Not, &WhyH, &WhyC);
  Check(Sat == 0x1u && Not == 0x0u && WhyH == RKG_DISP_BEHAVIOR_WHY_HDR_ON,
        "default: PrioritizeHDR is satisfied (%s)", RkgDispCalcModeBehaviorWhyName(WhyH));
  RkgDispCalcModeBehaviorAnswer(0x1u, 1u, RkgDispCalcRawSwitch(RKG_DISP_DEF_HDR_CAPS, 1u, 0u), &Sat, &Not, &WhyH,
                                &WhyC);
  Check(Sat == 0x0u && Not == 0x1u && WhyH == RKG_DISP_BEHAVIOR_WHY_HDR_CAPS,
        "registry 0: PrioritizeHDR is not satisfied (%s)", RkgDispCalcModeBehaviorWhyName(WhyH));
  Eff = RkgDispCalcHdrCapsEffective(Def, 1u, NoHook, NULL);
  RkgDispCalcModeBehaviorAnswer(0x1u, 1u, Eff, &Sat, &Not, &WhyH, &WhyC);
  Check(Eff == 0u && Sat == 0x0u && Not == 0x1u && RkgDispCalcHdrCaps(30u, Eff) == 0u &&
        RkgDispCalcHdrSourceFormat(Eff, 0u, 0x4u) == 0u && RkgDispCalcCommitSourceFormatOk(31u, Eff, 0u) == 0u,
        "default with SetTimings 0: treated as 0, PrioritizeHDR not satisfied, no type 16 bit, no fmt 31 source mode");

  // 两台开发板显示器在缺省值下的结论。Linkr（主屏，没有 HDR 静态元数据块）：链路能力位没有 HighColorSpace，
  // 不报格式 31 的源模式；它的 1080p60 在线路格式开关 4 下 RGB 一组与开关 0 相同（只有 8 位），YCbCr 4:4:4 的
  // 10 位与 4:2:2 的 10、12 位不再报——这是 HdrCaps 的缺省值改为 1 之后它的目标模式集唯一的差别，系统在 SDR 下
  // 选 RGB 8 位，输出不变。Pixio：报 HighColorSpace 与格式 31 的源模式。
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = (uint8_t)StimOn;
  memset(&Pk, 0, sizeof(Pk));
  memset(&Lk, 0, sizeof(Lk));
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK &&
        RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Lk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
        RKG_DISP_EDID_OK,
        "both board edids parse (hdr static metadata block: pixio %u, linkr %u)",
        (uint32_t)Pk.HasCtaHdrStatic, (uint32_t)Lk.HasCtaHdrStatic);
  Eff = RkgDispCalcHdrCapsEffective(Def, 1u, Hook, NULL);
  Deep = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_DEEP_COLOR, 0u, 0u);
  Check((RkgDispCalcMonitorLinkCaps(&Lk, 0u) & 0x4u) == 0u &&
        RkgDispCalcHdrSourceFormat(Eff, StimOn, RkgDispCalcMonitorLinkCaps(&Lk, 0u)) == 0u,
        "default, linkr: link caps 0x%x have no HighColorSpace, no fmt 31 source mode",
        RkgDispCalcMonitorLinkCaps(&Lk, 0u));
  W0 = RkgDispCalcWireFormat(Deep, 0u, RKG_DISP_PORT0, &Lk, 148500u, 16u, StimOn);
  W4 = RkgDispCalcWireFormat(Deep, 4u, RKG_DISP_PORT0, &Lk, 148500u, 16u, StimOn);
  Check(W0 == 0x00038208u && W4 == W0,
        "default, linkr 1080p60 on port 0: rgb 8, yuv444 8 (no dc_y444), yuv422 8/10/12; switch 4 gives the same "
        "(0x%08x, switch 0 gives 0x%08x)", W4, W0);
  Check((RkgDispCalcMonitorLinkCaps(&Pk, 0u) & 0x4u) != 0u &&
        RkgDispCalcHdrSourceFormat(Eff, StimOn, RkgDispCalcMonitorLinkCaps(&Pk, 0u)) == 31u &&
        RkgDispCalcCommitSourceFormatOk(31u, Eff, StimOn) == 1u,
        "default, pixio: link caps 0x%x have HighColorSpace, the fmt 31 source mode is reported and accepted",
        RkgDispCalcMonitorLinkCaps(&Pk, 0u));
  // Pixio 1080p60 在缺省开关下（HdrCaps 不改 WireFormat；这里输入不是测试档的取值 4，与 0 相同）：RGB 8/10、4:4:4 8/10、4:2:2 8/10/12、
  // 4:2:0 8/10 位（开发板上旧驱动的类型 19 应答是 0x00208218：那时 4 把 YCbCr 三组截到 8 位）；3840x2160@60 的 RGB 只有
  // 8 位（10 位字符率超过 600 MHz），4:2:2 仍有 8/10/12 位。
  W4 = RkgDispCalcWireFormat(Deep, 4u, RKG_DISP_PORT1, &Pk, 148500u, 16u, StimOn);
  Check(W4 == 0x00638618u, "default, pixio 1080p60: rgb 8/10, yuv444 8/10, yuv422 8/10/12, yuv420 8/10 (0x%08x)",
        W4);
  W4 = RkgDispCalcWireFormat(Deep, 4u, RKG_DISP_PORT1, &Pk, 594000u, 97u, StimOn);
  Check(RKG_DISP_WIRE_GROUP(W4, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W4, RKG_DISP_WIRE_SHIFT_Y444) == 0x02u &&
        RKG_DISP_WIRE_GROUP(W4, RKG_DISP_WIRE_SHIFT_Y422) == 0x0Eu &&
        RKG_DISP_WIRE_GROUP(W4, RKG_DISP_WIRE_SHIFT_Y420) == 0x00u,
        "default, pixio 3840x2160@60: rgb 8, yuv444 8, yuv422 8/10/12 (0x%08x)", W4);
  // DeepColor 由注册表写 0 时不受 HdrCaps 影响：Pixio 1080p60 的 RGB 只报 8 位，HDR 输出保持 8 位线路
  // （抖动位按线路格式在设模式时写，不在本节）。
  Deep = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_DEEP_COLOR, 1u, 0u);
  W4 = RkgDispCalcWireFormat(Deep, 4u, RKG_DISP_PORT1, &Pk, 148500u, 16u, StimOn);
  Check(Deep == 0u && RKG_DISP_WIRE_GROUP(W4, RKG_DISP_WIRE_SHIFT_RGB) == 0x02u,
        "DeepColor registry 0 with HdrCaps 1, pixio 1080p60: rgb 8 only (0x%08x)", W4);
}
