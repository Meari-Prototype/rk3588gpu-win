// dispout_pll.c：按码率算 HDMI 锁相环参数——先查 21 档的表，查不到按 EDK2 的算式求。
// 文档：DSP-HDMI-PHY-PLL
// SPDX-License-Identifier: MIT AND BSD-2-Clause-Patent
// Copyright (c) 2026 Meari
// Copyright (c) 2022, Linaro, Ltd. All rights reserved.
// 取自 EDK2-rockchip 的部分按 BSD-2-Clause-Patent 发布，上面的 EDK2 权利人行照原文件保留；
//   本项目写的其余部分按 MIT 发布。两份许可正文见仓库根目录的 LICENSES/。
//
// 依据：表与算式取自 EDK2（edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/
//   PhyRockchipSamsungHdptxHdmi.c 的 ROPLL_TMDS_CONFIG 与 HdptxPhyClkPllCalc，BSD-2-Clause-Patent），表另加一档。
//   表的数值是 HDMI PHY 锁相环的硬件参数，与 Linux hdptx PHY 驱动（phy-rockchip-samsung-hdptx.c 的
//   rk_hdptx_tmds_ropll_cfg）里同一批频点的数值相同，另加的一档也取自那张表；本项目按硬件事实使用，见
//   THIRD-PARTY-NOTICES.md 的"按硬件事实取用的寄存器数值"一节。
//   小数部分的分数逼近用本项目的 common/ratapprox.h。码率的单位是 kHz = 字符率 kHz × 10（8 位 RGB 时等于像素时钟 × 10）。
//   各项落在哪个寄存器、表里各字段的含义见 docs/display/hdmi/phy-pll/platform.md。
//
// 本文件是纯函数：不包含 rk3588gpu.h、ntddk.h，不访问寄存器、不分配、不记日志，所以能进主机单测
//   主机单测 test\hosttest_disp.c。两个口的锁相环相（dispout_hdptx.c）与模式表的"锁相环可用"判定都调它。
//
// 为什么先查表再算：算出来的参数与表项不总是相同（1 485 000 kHz 算出 mdiv 124，表里是 123），表项是厂商按硬件调过的值。
//   表外的码率（例如 241.7 MHz 的 2560×1440@60、497.76 MHz 的 2560×1440@120）才用算式。
#include "dispout_hdptx.h"
#include "../common/ratapprox.h"     // 小数部分的最佳分数逼近（与 HDMI 输入共用）

// 各项清零用：失败时把出参清成这个全 0 表项，调用方不会读到上一次的值。
static const RKG_DISP_PHY_ROPLL sRkgDispHdptxRopllZero = { 0u };

// 表：EDK2 ROPLL_TMDS_CONFIG 的 20 档（PhyRockchipSamsungHdptxHdmi.c:662-705），码率单位与次序照 EDK2，只取本驱动
// 用到的 12 个字段；另加字符率 461.10125 MHz 一档。
// 加的那一档：10 位、像素时钟 368 881 kHz 的字符率。码率 4 611 012.5 kHz 不是整数，表里记 4 611 012；
//   RkgDispCalcWirePhyRateKhz 对 10 位按 像素时钟 × 25 / 2 向下取整，给出的正是 4 611 012，所以按码率查表能命中。
//   算式对这个码率给的小数分频是 SDM 15/13、SDC 7/13（N = 8），与厂商调过的 53/71、6/35（N = 5）不同，因此单列；
//   这组参数是 Linux 驱动表里同一档的数值（单个频点的硬件参数），D14 钉住它。
// 字符率 50.25 MHz（码率 502 500 kHz）不在表里：算式给出的参数与厂商值逐字段相同，D14 核对。
// 前三档（字符率 594、461.1、371.25 MHz）高于 340 MHz：要扰码，lane 走 1/40 档，
//   见 dispout_hdptx.h 的 RKG_DISP_PHY_LANE_1_40_ABOVE_KHZ 与 docs/display/hdmi/phy-pll/platform.md。
// 注意：Sdm_En = 0 的档（1620000、1080000、400000、270000）在表里仍带着 Sdm/Sdc 的数值，这些值照样写进
//   0x180 / 0x194 / 0x1A4 / 0x1B0 / 0x1C0，所以表项原样保留，不要清零。
static const RKG_DISP_PHY_ROPLL sRkgDispHdptxRopllTable[] = {
  // 码率 kHz   Mdiv MdivAfc Pdiv Refdiv Sdiv SdmEn SdmDeno NumSign Num SdcN SdcNum SdcDeno
  // EDK2 ROPLL_TMDS_CONFIG 的 20 档，次序照 EDK2
  { 5940000u, 124u, 124u, 1u, 1u, 0u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 3712500u, 155u, 155u, 1u, 1u, 1u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 2970000u, 124u, 124u, 1u, 1u, 1u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 1620000u, 135u, 135u, 1u, 1u, 3u, 0u, 4u, 0u, 3u, 5u, 5u, 16u },
  { 1856250u, 155u, 155u, 1u, 1u, 3u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 1540000u, 193u, 193u, 1u, 1u, 5u, 1u, 193u, 1u, 32u, 2u, 1u, 1u },
  { 1485000u, 123u, 123u, 1u, 1u, 3u, 1u, 4u, 0u, 3u, 5u, 5u, 16u },
  { 1462500u, 122u, 122u, 1u, 1u, 3u, 1u, 244u, 1u, 16u, 2u, 1u, 1u },
  { 1190000u, 149u, 149u, 1u, 1u, 5u, 1u, 149u, 1u, 16u, 2u, 1u, 1u },
  { 1065000u, 89u, 89u, 1u, 1u, 3u, 1u, 89u, 1u, 16u, 1u, 0u, 1u },
  { 1080000u, 135u, 135u, 1u, 1u, 5u, 0u, 9u, 0u, 5u, 0u, 20u, 24u },
  { 855000u, 214u, 214u, 1u, 1u, 11u, 1u, 214u, 1u, 16u, 2u, 1u, 1u },
  { 835000u, 105u, 105u, 1u, 1u, 5u, 1u, 42u, 1u, 16u, 1u, 0u, 1u },
  { 928125u, 155u, 155u, 1u, 1u, 7u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 742500u, 124u, 124u, 1u, 1u, 7u, 1u, 62u, 1u, 16u, 5u, 0u, 1u },
  { 650000u, 162u, 162u, 1u, 1u, 11u, 1u, 54u, 0u, 16u, 4u, 1u, 1u },
  { 337500u, 112u, 112u, 1u, 1u, 15u, 1u, 2u, 0u, 1u, 5u, 1u, 1u },
  { 400000u, 100u, 100u, 1u, 1u, 11u, 0u, 9u, 0u, 5u, 0u, 20u, 24u },
  { 270000u, 90u, 90u, 1u, 1u, 15u, 0u, 9u, 0u, 5u, 0u, 20u, 24u },
  { 251750u, 84u, 84u, 1u, 1u, 15u, 1u, 168u, 1u, 16u, 4u, 1u, 1u },
  // 10 位、像素时钟 368 881 kHz 的一档，算式给的小数分频与它不同，见上面的说明
  { 4611012u, 97u, 97u, 1u, 1u, 0u, 1u, 71u, 1u, 53u, 2u, 6u, 35u },
};

// 表的项数必须与头里的 RKG_DISP_PHY_ROPLL_TABLE_COUNT 一致：改表时两处一起改，否则编不过。
typedef char RkgDispHdptxRopllTableSizeCheck
    [(sizeof(sRkgDispHdptxRopllTable) / sizeof(sRkgDispHdptxRopllTable[0]) == RKG_DISP_PHY_ROPLL_TABLE_COUNT) ? 1 : -1];

const RKG_DISP_PHY_ROPLL *
RkgDispHdptxRopllTable (uint32_t *Count)
{
  if (Count != NULL) {
    *Count = RKG_DISP_PHY_ROPLL_TABLE_COUNT;
  }
  return sRkgDispHdptxRopllTable;
}

// 码率低于这一档（字符率 74.25 MHz）时后分频从小往上找，否则从 16 往下找（见下面算式的说明）。
#define RKG_DISP_PLL_LOW_RATE_BELOW_KHZ 742500u

// EDK2 HdptxPhyClkPllCalc（:971-1056）：按码率在 VCO 2.0～4.0 GHz、参考 24 MHz 下反推分频与 SDM/SDC 小数参数。
//   * 后分频 Sdiv（寄存器字段 + 1）只取 1 与 2～16 的偶数；第一个 Fvco 与 Mdiv 都在范围内、SDC 通路也有解的 Sdiv 定案。
//   * 与 EDK2 的差别只在找 Sdiv 的方向。EDK2 总是从 1 往上找，取 VCO 最低的一档。本驱动在字符率不低于 74.25 MHz 时
//     从 16 往下找，取 VCO 最高的一档；低于 74.25 MHz 时同 EDK2，从 1 往上找。这与 Linux 驱动对同一码率的取值相同，
//     开发板上验证过的模式都按这个方向取参数，改方向会改变表外各档的参数。
// 开发板曾记录：325 000 kHz（1024×768@30）取 Sdiv 14 时锁相环相之后 PLL_LOCK_DONE 为 0，lane 相等它超时。两个方向对这个
// 码率都取 14，只能上板再测，结果见 docs/display/hdmi/phy-pll/platform.md。
uint32_t
RkgDispHdptxRopllCalc (uint32_t BitRateKhz, RKG_DISP_PHY_ROPLL *Out)
{
  const uint32_t Fref = 24000u;              // 参考时钟 24 MHz
  const uint32_t N = 8u;                     // SDC 的分频
  uint32_t       Fout;
  uint32_t       Fvco = 0;
  uint32_t       Mdiv = 0;
  uint32_t       Sdiv;
  uint32_t       Step;
  uint32_t       Found = 0u;
  uint32_t       Sdc = 0;
  uint32_t       K = 0;
  uint32_t       Lc = 0;
  uint32_t       KSub = 0;
  uint32_t       LcSub = 0;
  uint32_t       LowRate;
  RKG_DISP_PHY_ROPLL Cfg;

  if (Out == NULL) {
    return 0;
  }
  Cfg = sRkgDispHdptxRopllZero;
  Fout = BitRateKhz / 2u;                    // VCO 是码率的一半再乘 Sdiv（原文 fout = rate / 200，rate 的单位是 Hz）
  LowRate = (BitRateKhz < RKG_DISP_PLL_LOW_RATE_BELOW_KHZ) ? 1u : 0u;

  // 16 个候选按方向依次取：低速 Sdiv = 1, 2, …, 16；高速 Sdiv = 16, 15, …, 1
  for (Step = 0u; Step < 16u; Step++) {
    Sdiv = (LowRate != 0u) ? (1u + Step) : (16u - Step);
    if ((Sdiv % 2u) != 0u && Sdiv != 1u) {
      continue;                              // 奇数只允许 1
    }
    Fvco = Fout * Sdiv;
    if ((Fvco < 2000000u) || (Fvco > 4000000u)) {
      continue;
    }
    Mdiv = (Fvco + Fref - 1u) / Fref;         // DIV_ROUND_UP
    if ((Mdiv < 20u) || (Mdiv > 255u)) {
      continue;
    }
    if ((Fref * Mdiv) != Fvco) {
      // 不是整数倍：先挑 SDC 通路的分频（264000 起按参考时钟步进），再求两组小数逼近
      for (Sdc = 264000u; Sdc <= 750000u; Sdc += Fref) {
        if (Sdc * N > Fref * Mdiv) {
          break;
        }
      }
      if (Sdc > 750000u) {
        continue;
      }
      RkgRatApprox(Fref * Mdiv - Fvco, Sdc / 16u, 0x7fu, 0xffu, &K, &Lc);
      RkgRatApprox(Sdc * N - Fref * Mdiv, Sdc, 0x7fu, 0xffu, &KSub, &LcSub);
    }
    Found = 1u;
    break;
  }
  if (Found == 0u) {
    return 0;                                // 没有可用的 Sdiv：这个码率算不出来
  }

  Cfg.BitRateKhz  = BitRateKhz;
  Cfg.Mdiv        = Mdiv;
  Cfg.MdivAfc     = Mdiv;
  Cfg.Pdiv        = 1u;
  Cfg.Refdiv      = 1u;
  Cfg.Sdiv        = Sdiv - 1u;
  Cfg.SdmEn       = (K > 0u) ? 1u : 0u;
  if (Cfg.SdmEn != 0u) {
    Cfg.SdmDeno    = Lc;
    Cfg.SdmNumSign = 1u;
    Cfg.SdmNum     = K;
    Cfg.SdcN       = N - 3u;
    Cfg.SdcNum     = KSub;
    Cfg.SdcDeno    = LcSub;
  }
  *Out = Cfg;
  return 1;
}

uint32_t
RkgDispHdptxRopllFromBitRate (uint32_t BitRateKhz, RKG_DISP_PHY_ROPLL *Out)
{
  uint32_t I;

  if (Out == NULL) {
    return 0;
  }
  if ((BitRateKhz == 0u) || (BitRateKhz > RKG_DISP_PHY_TMDS_MAX_KHZ)) {
    *Out = sRkgDispHdptxRopllZero;            // 字符率高于 600 MHz（HDMI 2.1 FRL 不实施）：不算、不查表
    return 0;
  }
  for (I = 0; I < RKG_DISP_PHY_ROPLL_TABLE_COUNT; I++) {
    if (sRkgDispHdptxRopllTable[I].BitRateKhz == BitRateKhz) {
      *Out = sRkgDispHdptxRopllTable[I];
      return 1;
    }
  }
  if (!RkgDispHdptxRopllCalc(BitRateKhz, Out)) {
    *Out = sRkgDispHdptxRopllZero;
    return 0;
  }
  return 1;
}

uint32_t
RkgDispHdptxRopllFromPixelClock (uint32_t PixelClockKhz, RKG_DISP_PHY_ROPLL *Out)
{
  if (Out == NULL) {
    return 0;
  }
  if ((PixelClockKhz == 0u) || (PixelClockKhz > RKG_DISP_PHY_PIXEL_MAX_KHZ)) {
    *Out = sRkgDispHdptxRopllZero;
    return 0;
  }
  return RkgDispHdptxRopllFromBitRate(PixelClockKhz * RKG_DISP_PHY_TMDS_MULT, Out);
}

// 反算要的 9 个槽全取到的位图。
#define RKG_DISP_PHY_RB_NEED                                                                          \
  ((1u << RKG_DISP_PHY_RB_MDIV) | (1u << RKG_DISP_PHY_RB_SDM_EN) | (1u << RKG_DISP_PHY_RB_NUM_SIGN) | \
   (1u << RKG_DISP_PHY_RB_NUM) | (1u << RKG_DISP_PHY_RB_DENO) | (1u << RKG_DISP_PHY_RB_SDC_N) |       \
   (1u << RKG_DISP_PHY_RB_SDC_NUM) | (1u << RKG_DISP_PHY_RB_SDC_DENO) | (1u << RKG_DISP_PHY_RB_PCG))

// Linux 的读回。先算 TMDS 字符率：`fout = REF × mdiv`，SDM 打开时按
// `sdm = REF × sdc_deno × mdiv × sdm_num ÷ (16 × sdm_deno × (sdc_deno × sdc_n − sdc_num))` 加或减，
// 再 `Hz = fout × 2 ÷ (sdiv × 10)`。除法全是无符号向下取整，与 Linux 的 div_u64 相同。
// 再照 Linux rk_hdptx_phy_clk_recalc_rate 换成像素时钟：`Hz × 8 ÷ 位深` 四舍五入（DIV_ROUND_CLOSEST_ULL），
// 最后按 Hz 四舍五入到 kHz。8 位时字符率就是像素时钟；10 位时字符率是像素时钟的 1.25 倍，不换算会多出四分之一。
// 位深取自 0x218 的 PLL_PCG_CLK_SEL [3:1]：配置时写入的是 (位深 − 8) >> 1，反推得位深 = 8 + 2 × CLK_SEL。
// Linux 的读回用软件里记着的位深；这里读的是固件或驱动配置后留在 PHY 里的寄存器，软件里没有对应的位深，
// 只能按写入的编码反推。
// Linux 只接受 8、10、12、16 位（CLK_SEL 为 0、1、2、4），其余编码返回 0。
// 参考时钟 24 MHz；sdc_n 取 `[2:0] + 3`、sdiv 取 `[7:4] + 1`。SDC 分母不为正时返回 0：Linux 在这里整除，
// 分母落到 0 是参数坏了，不能拿它冒充一个频率。0x218 的 PLL_PCG_CLK_EN（bit0）不在这里看：
// 像素时钟输出门开没开由 RkgDispCalcPort0PhyLive 单独判定，这里只回锁相环参数对应的频率。
uint32_t
RkgDispHdptxRopllRateFromRegs (const uint32_t *PhyItems, uint32_t ItemMask)
{
  const uint64_t Ref = 24000000ull;
  uint64_t       Fout;
  uint64_t       Den;
  uint64_t       Sdm;
  uint64_t       Hz;
  uint32_t       Sdiv;
  uint32_t       SdcN;
  uint32_t       SdcDeno;
  uint32_t       SdcNum;
  uint32_t       ClkSel;
  uint32_t       Bpc;

  if ((PhyItems == NULL) || ((ItemMask & RKG_DISP_PHY_RB_NEED) != RKG_DISP_PHY_RB_NEED)) {
    return 0u;
  }
  ClkSel = (PhyItems[RKG_DISP_PHY_RB_PCG] >> 1) & 0x7u;
  if ((ClkSel != 0u) && (ClkSel != 1u) && (ClkSel != 2u) && (ClkSel != 4u)) {
    return 0u;                                 // 不是 8、10、12、16 位的编码：参数坏了
  }
  Bpc = 8u + 2u * ClkSel;
  Sdiv = ((PhyItems[RKG_DISP_PHY_RB_PCG] >> 4) & 0xFu) + 1u;
  SdcN = (PhyItems[RKG_DISP_PHY_RB_SDC_N] & 0x7u) + 3u;
  SdcDeno = PhyItems[RKG_DISP_PHY_RB_SDC_DENO];
  SdcNum = PhyItems[RKG_DISP_PHY_RB_SDC_NUM];
  Fout = Ref * PhyItems[RKG_DISP_PHY_RB_MDIV];
  if ((PhyItems[RKG_DISP_PHY_RB_SDM_EN] & 0x40u) != 0u) {
    if ((PhyItems[RKG_DISP_PHY_RB_DENO] == 0u) || ((uint64_t)SdcDeno * SdcN <= SdcNum)) {
      return 0u;
    }
    Den = 16ull * PhyItems[RKG_DISP_PHY_RB_DENO] * ((uint64_t)SdcDeno * SdcN - SdcNum);
    Sdm = Ref * SdcDeno * PhyItems[RKG_DISP_PHY_RB_MDIV] * PhyItems[RKG_DISP_PHY_RB_NUM] / Den;
    if ((PhyItems[RKG_DISP_PHY_RB_NUM_SIGN] & 0x8u) != 0u) {
      if (Sdm > Fout) {
        return 0u;                             // 参数坏了：减出负数不是频率
      }
      Fout -= Sdm;
    } else {
      Fout += Sdm;
    }
  }
  Hz = (Fout * 2u) / ((uint64_t)Sdiv * 10u);  // TMDS 字符率
  Hz = (Hz * 8u + Bpc / 2u) / Bpc;             // 像素时钟（8 位时不变）
  return (uint32_t)((Hz + 500u) / 1000u);
}
