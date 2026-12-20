// test_hdmi.c：hosttest_disp 的用例之一，覆盖第一个口的 HDMI——PHY 写入序列、端口描述与访问白名单、DDC、
//   模式表与 4K60、等待时序、控制器参数、EDID 表、HDCP 解码、音频包、ELD、ACR、音频回调与端口 0 的音频点、
//   CMU 保护与 AVI 信息帧。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT AND BSD-2-Clause-Patent
// Copyright (c) 2026 Meari
// Copyright (c) 2022 Rockchip Electronics Co. Ltd.
// Copyright (c) 2022, Linaro, Ltd. All rights reserved.
// Copyright (c) 2024-2025, Mario Bălănică <mariobalanica02@gmail.com>
// 取自 EDK2-rockchip 的部分按 BSD-2-Clause-Patent 发布，上面的 EDK2 权利人行照原文件保留；
//   本项目写的其余部分按 MIT 发布。两份许可正文见仓库根目录的 LICENSES/。
#include "hosttest_disp.h"

// =====================================================================================================================
// DSP-HDMI-PHY phy：第二个口 PHY 的写入序列
// =====================================================================================================================
// 旧模拟器把 hw.c + hdptx.c + hdmiqp.c + vop2.c 一起编起来跑整条点亮序列；本文件只迁与 PHY
// 本身有关的那几条：写序列与 EDK2 金标准逐笔一致（旧场景 2）、失败时三个复位重新置位（旧场景 4、5 的收口写）、
// 停止清理的复位对与幂等（旧 "stop cleanup" 用例）。旧场景 1、3、6 判的是 hw.c 的探测前提与 EDID 守卫，
// 那些编排属于点亮序列，不在这里。
// 这里的金标准是旧测试 GoldenBuild 的第三份转抄（第一份在 EDK2，第二份在驱动），逐笔比对抓笔误。
// 金标准里延时项的地址标记：0 不是任何寄存器块的地址
#define PHY_GOLDEN_DELAY 0ull

// CMN 固定直写块一（EDK2 :1086-1156，71 条）：按 EDK2 的写入顺序写成"寄存器号 CMN_REGnnnn → 值"，偏移 = 寄存器号 × 4
// [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:
// 119-136（CMN_REG0040 = 0x0100 … CMN_REG0050 = 0x0140）、:1086-1156]。不再按字节偏移手抄：手抄的偏移曾把
// CMN_REG0040～0050 写成 0x00～0x40。
static const uint16_t kPhyCmnInitReg[][2] = {
  { 0x08, 0x00 }, { 0x09, 0x0c }, { 0x0a, 0x83 }, { 0x0b, 0x06 }, { 0x0c, 0x20 }, { 0x0d, 0xb8 }, { 0x0e, 0x0f },
  { 0x0f, 0x0f }, { 0x10, 0x04 }, { 0x11, 0x01 }, { 0x12, 0x26 }, { 0x13, 0x22 }, { 0x14, 0x24 }, { 0x15, 0x77 },
  { 0x16, 0x08 }, { 0x17, 0x20 }, { 0x18, 0x04 }, { 0x19, 0x48 }, { 0x1a, 0x01 }, { 0x1b, 0x00 }, { 0x1c, 0x01 },
  { 0x1d, 0x64 }, { 0x1e, 0x14 }, { 0x1f, 0x00 }, { 0x20, 0x00 }, { 0x21, 0x00 }, { 0x22, 0x11 }, { 0x23, 0x00 },
  { 0x24, 0x00 }, { 0x25, 0x53 }, { 0x26, 0x00 }, { 0x27, 0x00 }, { 0x28, 0x01 }, { 0x29, 0x01 }, { 0x2a, 0x00 },
  { 0x2b, 0x00 }, { 0x2c, 0x00 }, { 0x2d, 0x00 }, { 0x2e, 0x04 }, { 0x2f, 0x00 }, { 0x30, 0x20 }, { 0x31, 0x30 },
  { 0x32, 0x0b }, { 0x33, 0x23 }, { 0x34, 0x00 }, { 0x35, 0x00 }, { 0x38, 0x00 }, { 0x39, 0x00 }, { 0x3a, 0x00 },
  { 0x3b, 0x00 }, { 0x3c, 0x80 }, { 0x3d, 0x40 }, { 0x3e, 0x0c }, { 0x3f, 0x83 }, { 0x40, 0x06 }, { 0x41, 0x20 },
  { 0x42, 0x78 }, { 0x43, 0x00 }, { 0x44, 0x46 }, { 0x45, 0x24 }, { 0x46, 0xdd }, { 0x47, 0x00 }, { 0x48, 0x11 },
  { 0x49, 0xfa }, { 0x4a, 0x08 }, { 0x4b, 0x00 }, { 0x4c, 0x01 }, { 0x4d, 0x64 }, { 0x4e, 0x34 }, { 0x4f, 0x00 },
  { 0x50, 0x00 },
};

// CMN 固定直写块二（EDK2 :1165-1252；0x178 / 0x190 / 0x1A4 / 0x218 的读改写不在表里）
static const uint16_t kPhyCmnTail[][2] = {
  { 0x170, 0x25 }, { 0x174, 0x0c }, { 0x178, 0x4f }, { 0x17c, 0x01 },
  { 0x1ac, 0x04 },
  { 0x1cc, 0x30 }, { 0x1d0, 0x04 }, { 0x1d4, 0x20 }, { 0x1d8, 0x30 },
  { 0x1dc, 0x08 }, { 0x1e0, 0x0c }, { 0x1e4, 0x00 },
  { 0x1ec, 0x00 }, { 0x1f0, 0x00 }, { 0x1f4, 0x00 }, { 0x1f8, 0x00 },
  { 0x1fc, 0x00 }, { 0x200, 0x00 }, { 0x204, 0x01 }, { 0x208, 0x04 },
  { 0x20c, 0x24 }, { 0x210, 0x20 }, { 0x214, 0x03 },
  { 0x21c, 0x04 },
  { 0x224, 0x00 }, { 0x228, 0x55 }, { 0x22c, 0x25 }, { 0x230, 0x2c },
  { 0x234, 0x22 }, { 0x238, 0x14 }, { 0x23c, 0x20 },
  { 0x240, 0x00 }, { 0x244, 0x00 }, { 0x248, 0x00 }, { 0x24c, 0x00 },
  { 0x254, 0x00 },
  { 0x25c, 0x02 },
  { 0x264, 0x04 }, { 0x268, 0x11 }, { 0x26c, 0x00 },
};

// 端口 1 的地址与复位位（旧代码写死的 hdmi1 值；金标准里用字面量，端口表另核一遍）
#define D11_PHY1       0xFED70000ull
#define D11_GRF1       0xFD5E4000ull
#define D11_PMU1CRU    0xFD7F0000ull
#define D11_SRST3      0x0A0Cu
#define D11_SRST4      0x0A10u
// APB 复位：CRU 主块 0xFD7C0000 的 SOFTRST_CON72 = 0xA00 + 72 × 4 = 0xB20，HDPTX1 = bit6、HDPTX0 = bit5
// [参考: ref/linux/soc/rst-rk3588.c:13-14、:695-696；ref/linux/soc/clk.h]
#define D11_CRU        0xFD7C0000ull
#define D11_SRST72     0x0B20u
#define D11_APB1       0x40u
#define D11_APB0       0x20u
// 保持时间：BSP usleep_range(20, 25) 与 (20, 30) 的下限
// [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1134、:1213]
#define D11_APB_US     20u

// CMN 相金标准（旧 GoldenBuild 的步骤 2～5）：读改写的期待值按模型初值算好（0x178 先被表写成 0x4f，其余 0）
static int
PhyGoldenCmn (PHY_GOLDEN *G, int *Step5At)
{
  const uint64_t Phy = D11_PHY1;
  int            N = 0;
  int            I;

  // 步骤 2：APB 复位脉冲（BSP rk_hdptx_pre_power_up :1133-1135）+ 复位置位 + GRF 关 PLL / BIAS / BGR
  G[N].Pa = D11_CRU + D11_SRST72;     G[N].Val = (D11_APB1 << 16) | D11_APB1;  N++;
  G[N].Pa = PHY_GOLDEN_DELAY;         G[N].Val = D11_APB_US;                   N++;
  G[N].Pa = D11_CRU + D11_SRST72;     G[N].Val = D11_APB1 << 16;               N++;
  G[N].Pa = D11_PMU1CRU + D11_SRST3;  G[N].Val = (0x8000u << 16) | 0x8000u;  N++;
  G[N].Pa = D11_PMU1CRU + D11_SRST4;  G[N].Val = (3u << 16) | 3u;            N++;
  G[N].Pa = D11_GRF1 + 0x00;          G[N].Val = (0xe0u << 16);              N++;
  // 步骤 3：LC_REF_CLK_SEL = 0 + CMN 块前半
  G[N].Pa = D11_GRF1 + 0x00;          G[N].Val = (0x800u << 16);             N++;
  for (I = 0; I < (int)(sizeof(kPhyCmnInitReg) / sizeof(kPhyCmnInitReg[0])); I++) {
    G[N].Pa = Phy + kPhyCmnInitReg[I][0] * 4u;  G[N].Val = kPhyCmnInitReg[I][1];  N++;
  }
  // 步骤 4：表项值 + 读改写 + 后半（1080p60：mdiv 123 / pdiv 1 / refdiv 1 / sdiv 3 / sdm_en 1 / sdc_n 5）
  G[N].Pa = Phy + 0x144;  G[N].Val = 123;                        N++;
  G[N].Pa = Phy + 0x154;  G[N].Val = 123;                        N++;
  G[N].Pa = Phy + 0x164;  G[N].Val = (1u << 4) | 1u;             N++;
  G[N].Pa = Phy + 0x168;  G[N].Val = 3u << 4;                    N++;
  for (I = 0; I < 3; I++) {
    G[N].Pa = Phy + kPhyCmnTail[I][0];  G[N].Val = kPhyCmnTail[I][1];      N++;
  }
  G[N].Pa = Phy + 0x178;  G[N].Val = 0x4fu;                      N++;   // SDM_EN = 1（原值 0x4f 已含 bit6）
  G[N].Pa = Phy + 0x17c;  G[N].Val = 0x01u;                      N++;
  G[N].Pa = Phy + 0x190;  G[N].Val = 0x00u;                      N++;   // SDM_NUM_SIGN = 0
  G[N].Pa = Phy + 0x194;  G[N].Val = 3u;                         N++;
  G[N].Pa = Phy + 0x180;  G[N].Val = 4u;                         N++;
  G[N].Pa = Phy + 0x1a4;  G[N].Val = 5u;                         N++;   // SDC_N = 5
  G[N].Pa = Phy + 0x1b0;  G[N].Val = 5u;                         N++;
  G[N].Pa = Phy + 0x1c0;  G[N].Val = 16u;                        N++;
  for (I = 4; I < 23; I++) {
    G[N].Pa = Phy + kPhyCmnTail[I][0];  G[N].Val = kPhyCmnTail[I][1];      N++;
  }
  G[N].Pa = Phy + 0x218;  G[N].Val = 0x30u;                      N++;   // [7:4] sdiv 3 + [3:1] CLK_SEL 0（8 位）一笔
  G[N].Pa = Phy + 0x218;  G[N].Val = 0x31u;                      N++;   // CLK_EN = 1
  for (I = 23; I < (int)(sizeof(kPhyCmnTail) / sizeof(kPhyCmnTail[0])); I++) {
    G[N].Pa = Phy + kPhyCmnTail[I][0];  G[N].Val = kPhyCmnTail[I][1];      N++;
  }
  *Step5At = N;
  // 步骤 5：BIAS/BGR 开 → 放 init → PLL_EN → 放 cmn
  G[N].Pa = D11_GRF1 + 0x00;          G[N].Val = (0x60u << 16) | 0x60u;    N++;
  G[N].Pa = D11_PMU1CRU + D11_SRST3;  G[N].Val = 0x8000u << 16;            N++;
  G[N].Pa = D11_GRF1 + 0x00;          G[N].Val = (0x80u << 16) | 0x80u;    N++;
  G[N].Pa = D11_PMU1CRU + D11_SRST4;  G[N].Val = 1u << 16;                 N++;
  return N;
}

// lane 相金标准（旧 GoldenBuild 的步骤 6～7）：SB + LNTOP（1/10 档）+ 4 lane 两阶段 + 放 lane + BIAS/BGR + 0x81C。
// LANE_REG(n1e)（Base + 0x078）按 BSP rk_hdptx_tmds_lane_init_seq 写 0x02 / 0x02 / 0x02 / 0x0a
// [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:840-845]，其余照 EDK2。
static int
PhyGoldenLane (PHY_GOLDEN *G)
{
  const uint64_t Phy = D11_PHY1;
  int            N = 0;
  unsigned       Lane;
  unsigned       Base;

  G[N].Pa = Phy + 0x414;  G[N].Val = 0x00u;  N++;
  G[N].Pa = Phy + 0x418;  G[N].Val = 0x00u;  N++;
  G[N].Pa = Phy + 0x41c;  G[N].Val = 0x00u;  N++;
  G[N].Pa = Phy + 0x420;  G[N].Val = 0x00u;  N++;
  G[N].Pa = Phy + 0x800;  G[N].Val = 0x06u;  N++;
  G[N].Pa = Phy + 0x804;  G[N].Val = 0x07u;  N++;
  G[N].Pa = Phy + 0x808;  G[N].Val = 0xc1u;  N++;
  G[N].Pa = Phy + 0x80c;  G[N].Val = 0xf0u;  N++;
  G[N].Pa = Phy + 0x810;  G[N].Val = 0x7cu;  N++;
  G[N].Pa = Phy + 0x814;  G[N].Val = 0x1fu;  N++;
  G[N].Pa = Phy + 0x818;  G[N].Val = 0x07u;  N++;
  for (Lane = 0; Lane < 4; Lane++) {
    Base = 0xC00u + Lane * 0x400u;
    G[N].Pa = Phy + Base + 0x00c;  G[N].Val = 0x0cu;                        N++;
    G[N].Pa = Phy + Base + 0x01c;  G[N].Val = 0x20u;                        N++;
    G[N].Pa = Phy + Base + 0x028;  G[N].Val = 0x17u;                        N++;
    G[N].Pa = Phy + Base + 0x02c;  G[N].Val = 0x77u;                        N++;
    G[N].Pa = Phy + Base + 0x030;  G[N].Val = 0x77u;                        N++;
    G[N].Pa = Phy + Base + 0x034;  G[N].Val = 0x77u;                        N++;
    G[N].Pa = Phy + Base + 0x038;  G[N].Val = 0x38u;                        N++;
    G[N].Pa = Phy + Base + 0x040;  G[N].Val = 0x03u;                        N++;
    G[N].Pa = Phy + Base + 0x044;  G[N].Val = 0x0fu;                        N++;
    G[N].Pa = Phy + Base + 0x048;  G[N].Val = 0x00u;                        N++;
    G[N].Pa = Phy + Base + 0x058;  G[N].Val = 0x02u;                        N++;
    G[N].Pa = Phy + Base + 0x06c;  G[N].Val = 0x01u;                        N++;
    G[N].Pa = Phy + Base + 0x078;  G[N].Val = (Lane == 3) ? 0x0au : 0x02u;  N++;   // BSP :840-845
    G[N].Pa = Phy + Base + 0x07c;  G[N].Val = 0x15u;                        N++;
    G[N].Pa = Phy + Base + 0x080;  G[N].Val = 0xa0u;                        N++;
  }
  for (Lane = 0; Lane < 4; Lane++) {
    Base = 0xC00u + Lane * 0x400u;
    G[N].Pa = Phy + Base + 0x00c;  G[N].Val = 0x2fu;                        N++;
    G[N].Pa = Phy + Base + 0x014;  G[N].Val = 0x03u;                        N++;
    G[N].Pa = Phy + Base + 0x018;  G[N].Val = 0x1cu;                        N++;
  }
  G[N].Pa = D11_PMU1CRU + D11_SRST4;  G[N].Val = 2u << 16;                  N++;
  G[N].Pa = D11_GRF1 + 0x00;          G[N].Val = (0x60u << 16) | 0x60u;     N++;
  G[N].Pa = Phy + 0x81c;              G[N].Val = 0x0fu;                     N++;
  return N;
}

uint32_t
PhyFakeRead (PHY_FAKE *F, uint32_t Off)
{
  return (Off < (uint32_t)(sizeof(F->Reg) / sizeof(F->Reg[0]))) ? F->Reg[Off] : 0u;
}

static void
PhyFakeStore (PHY_FAKE *F, uint32_t Off, uint32_t Val)
{
  if (Off < (uint32_t)(sizeof(F->Reg) / sizeof(F->Reg[0]))) {
    F->Reg[Off] = Val;
  }
}

int
PhyRunPlan (const RKG_DISP_PORT_HW *Hw, const RKG_DISP_PHY_WRITE *Plan, uint32_t Count, PHY_FAKE *F)
{
  uint32_t I;

  for (I = 0; I < Count; I++) {
    const RKG_DISP_PHY_WRITE *W = &Plan[I];
    uint64_t                  Pa;
    uint32_t                  V;

    if (F->N >= PHY_GOLDEN_MAX) {
      return 0;
    }
    if (W->Space == RKG_DISP_PHY_SP_PHY) {
      Pa = Hw->PhyPa + W->Off;
      V = (W->Mask == 0) ? W->Val : ((PhyFakeRead(F, W->Off) & ~W->Mask) | (W->Val & W->Mask));
      PhyFakeStore(F, W->Off, V);
    } else if (W->Space == RKG_DISP_PHY_SP_GRF) {
      Pa = Hw->HdptxGrfPa + W->Off;
      V = (W->Mask << 16) | (W->Val & W->Mask);
    } else if (W->Space == RKG_DISP_PHY_SP_CRU) {
      Pa = RKG_DISP_PMU1CRU_PHYS + W->Off;
      V = (W->Mask << 16) | (W->Val & W->Mask);
    } else if (W->Space == RKG_DISP_PHY_SP_TOPCRU) {
      Pa = RKG_DISP_CRU_PHYS + W->Off;
      V = (W->Mask << 16) | (W->Val & W->Mask);
    } else if (W->Space == RKG_DISP_PHY_SP_DELAY && W->Off == 0u && W->Mask == 0u) {
      Pa = PHY_GOLDEN_DELAY;                           // 延时项：记成地址 0、值 = 微秒数，与写一起按顺序比对
      V = W->Val;
    } else {
      return 0;                                        // 计划里出现未定义的块：按本文件的用例不该出现
    }
    F->D[F->N].Pa = Pa;
    F->D[F->N].Val = V;
    F->N++;
  }
  return 1;
}

void
PhyFakeReset (PHY_FAKE *F)
{
  memset(F, 0, sizeof(*F));
}

void
TestPhy (void)
{
  const RKG_DISP_PORT_HW *Hw = &RkgDispPortHw[RKG_DISP_PORT1];
  RKG_DISP_PHY_WRITE      Plan[RKG_DISP_PHY_PLAN_MAX];
  RKG_DISP_PHY_WRITE      Reset[RKG_DISP_PHY_DISABLE_WRITES];
  PHY_GOLDEN              Golden[PHY_GOLDEN_MAX];
  PHY_FAKE                F;
  uint32_t                N;
  uint32_t                Step5At = 0;
  int                     G;
  int                     GoldenStep5 = 0;
  int                     i;
  int                     Diff = -1;

  Section("DSP-HDMI-PHY phy");

  // 端口表：端口 1 有 PHY、HDPTX GRF 与三个复位项，值与旧代码写死的 hdmi1 一致；端口 0 没有，一律拒绝
  Check(RkgDispHdptxPortUsable(Hw) == 1u && Hw->PhyPa == D11_PHY1 && Hw->HdptxGrfPa == D11_GRF1 &&
        Hw->ResetInitOff == D11_SRST3 && Hw->ResetInitBit == 0x8000u && Hw->ResetModeOff == D11_SRST4 &&
        Hw->ResetCmnBit == 1u && Hw->ResetLaneBit == 2u,
        "port table: port 1 phy 0x%llx grf 0x%llx reset +0x%03x bit 0x%x / +0x%03x bits 0x%x/0x%x",
        (unsigned long long)Hw->PhyPa, (unsigned long long)Hw->HdptxGrfPa, Hw->ResetInitOff, Hw->ResetInitBit,
        Hw->ResetModeOff, Hw->ResetCmnBit, Hw->ResetLaneBit);
  // APB 复位：两个口都在 CRU 主块 SOFTRST_CON72，端口 1 = SRST_P_HDPTX1 = bit6、端口 0 = SRST_P_HDPTX0 = bit5
  // [参考: ref/linux/soc/rst-rk3588.c:695-696；ref/linux/soc/clk.h]
  Check(Hw->ResetApbOff == D11_SRST72 && Hw->ResetApbBit == D11_APB1 &&
            RkgDispPortHw[RKG_DISP_PORT0].ResetApbOff == D11_SRST72 &&
            RkgDispPortHw[RKG_DISP_PORT0].ResetApbBit == D11_APB0 && RKG_DISP_CRU_PHYS == D11_CRU,
        "port table: apb resets in cru 0x%llx softrst_con72 +0x%03x, port 1 bit 0x%x, port 0 bit 0x%x",
        (unsigned long long)RKG_DISP_CRU_PHYS, Hw->ResetApbOff, Hw->ResetApbBit,
        RkgDispPortHw[RKG_DISP_PORT0].ResetApbBit);
  // 表项缺 APB 复位的任何一项时整口拒绝（三份计划都要它）
  {
    RKG_DISP_PORT_HW NoApb = *Hw;

    NoApb.ResetApbBit = 0u;
    Check(RkgDispHdptxPortUsable(&NoApb) == 0u, "port table: an entry without the apb reset bit is refused");
    NoApb = *Hw;
    NoApb.ResetApbOff = 0u;
    Check(RkgDispHdptxPortUsable(&NoApb) == 0u, "port table: an entry without the apb reset offset is refused");
  }
  // 端口 0 的表项见 D31（四个基址、三个复位位与 PHY 写入计划）
  Check(RkgDispHdptxPortUsable(&RkgDispPortHw[RKG_DISP_PORT0]) == 1u,
        "port table: port 0 now carries phy 0x%llx grf 0x%llx (filled in its own step)",
        (unsigned long long)RkgDispPortHw[RKG_DISP_PORT0].PhyPa,
        (unsigned long long)RkgDispPortHw[RKG_DISP_PORT0].HdptxGrfPa);

  Check(RkgDispHdptxPortUsable(NULL) == 0u, "port table: NULL refused");

  // CMN 相：项数、步骤 5 的起点、逐笔与 EDK2 金标准一致（含四处读改写的实际写值）。0x218 的
  // sdiv 与 CLK_SEL 合成一笔（掩码 [7:1]，8 位落值与 EDK2 的两笔相同），金标准按同一口径转抄；最前面是 BSP 的
  // APB 复位脉冲三项（置位、20 µs、放开），共 135 项。
  N = RkgDispHdptxPhyCmnPlan(Hw, &RkgDispHdptxRopll1080p60, 8u, Plan, RKG_DISP_PHY_PLAN_MAX, &Step5At);
  G = PhyGoldenCmn(Golden, &GoldenStep5);
  PhyFakeReset(&F);
  Check(N == (uint32_t)G && N == 135u && Step5At == 131u && Step5At == (uint32_t)GoldenStep5,
        "cmn plan: %u write(s), step 5 at %u (golden %d at %d)", N, Step5At, G, GoldenStep5);
  Check(PhyRunPlan(Hw, Plan, N, &F) == 1 && F.N == G, "cmn plan: %d write(s) applied, golden %d", F.N, G);
  for (i = 0; i < G && i < F.N; i++) {
    if (F.D[i].Pa != Golden[i].Pa || F.D[i].Val != Golden[i].Val) {
      Diff = i;
      break;
    }
  }
  Check(F.N == G && Diff < 0, "cmn plan matches the edk2 golden sequence write by write");
  // APB 脉冲在最前、早于三个复位置位与 GRF 关使能（BSP rk_hdptx_pre_power_up :1133-1142 的次序）
  Check(Plan[0].Space == RKG_DISP_PHY_SP_TOPCRU && Plan[0].Off == D11_SRST72 && Plan[0].Val == D11_APB1 &&
            Plan[0].Mask == D11_APB1 && Plan[1].Space == RKG_DISP_PHY_SP_DELAY && Plan[1].Val == D11_APB_US &&
            Plan[2].Space == RKG_DISP_PHY_SP_TOPCRU && Plan[2].Val == 0u && Plan[2].Mask == D11_APB1 &&
            Plan[3].Space == RKG_DISP_PHY_SP_CRU && Plan[5].Space == RKG_DISP_PHY_SP_GRF,
        "cmn plan: apb reset pulse first (cru +0x%03x bit 0x%x, %u us), then the phy resets and the grf write",
        Plan[0].Off, Plan[0].Mask, Plan[1].Val);
  // 块一（步骤 3 的 71 笔，计划下标 7～77）：偏移落在 0x20～0x140、严格递增
  {
    uint32_t Prev = 0u;
    uint32_t K;

    Diff = -1;
    for (K = 7u; K < 78u; K++) {
      if (Plan[K].Space != RKG_DISP_PHY_SP_PHY || Plan[K].Off < 0x20u || Plan[K].Off > 0x140u || Plan[K].Off <= Prev) {
        Diff = (int)K;
        break;
      }
      Prev = Plan[K].Off;
    }
    Check(Diff < 0 && Plan[7].Off == 0x20u && Plan[77].Off == 0x140u && Plan[78].Off == 0x144u,
          "cmn fixed block one: 71 offsets strictly rising inside 0x20-0x140, cmn_reg0040-0050 at 0x100-0x140 "
          "(first bad write %d)", Diff);
  }
  if (Diff >= 0) {
    Check(0, "cmn write #%d = 0x%llx:0x%08x, golden 0x%llx:0x%08x", Diff,
          (unsigned long long)F.D[Diff].Pa, F.D[Diff].Val, (unsigned long long)Golden[Diff].Pa, Golden[Diff].Val);
  }

  // lane 相：项数与逐笔比对（LN3 的 0x078 = 0x0a 是唯一的不对称项）。码率用第一个口板上的快照时钟 148 500 kHz
  // 换来的 1 485 000 kHz（开发板实测），走 1/10 档，
  // 86 笔与金标准逐笔相同（这一条是"低码率序列不变"的凭据）。
  N = RkgDispHdptxPhyLanePlan(Hw, 1485000u, Plan, RKG_DISP_PHY_PLAN_MAX);
  G = PhyGoldenLane(Golden);
  PhyFakeReset(&F);
  Check(N == (uint32_t)G && N == 86u, "lane plan: %u write(s) (golden %d)", N, G);
  PhyRunPlan(Hw, Plan, N, &F);
  Diff = -1;
  for (i = 0; i < G && i < F.N; i++) {
    if (F.D[i].Pa != Golden[i].Pa || F.D[i].Val != Golden[i].Val) {
      Diff = i;
      break;
    }
  }
  Check(F.N == G && Diff < 0, "lane plan matches the edk2 golden sequence write by write");
  if (Diff >= 0) {
    Check(0, "lane write #%d = 0x%llx:0x%08x, golden 0x%llx:0x%08x", Diff,
          (unsigned long long)F.D[Diff].Pa, F.D[Diff].Val, (unsigned long long)Golden[Diff].Pa, Golden[Diff].Val);
  }

  // ---- lane 相的 1/40 档：5 940 000 kHz 的计划与上面的 1/10 档金标准只差 LNTOP 0x804～0x814 五笔 ------
  {
    // EDK2 与 Linux 的 1/40 档取值（LNTOP_REG0201～0205）[参考: EDK2 PhyRockchipSamsungHdptxHdmi.c]
    static const uint64_t kHiAddr[5] = { D11_PHY1 + 0x804, D11_PHY1 + 0x808, D11_PHY1 + 0x80c, D11_PHY1 + 0x810,
                                          D11_PHY1 + 0x814 };
    static const uint32_t kHiVal[5]  = { 0x00u, 0x00u, 0x0fu, 0xffu, 0xffu };
    PHY_FAKE              Fh;
    uint32_t              Hi = 0u;
    uint32_t              Bad = 0u;
    int                   k;

    N = RkgDispHdptxPhyLanePlan(Hw, 5940000u, Plan, RKG_DISP_PHY_PLAN_MAX);
    PhyFakeReset(&Fh);
    Check(N == 86u && PhyRunPlan(Hw, Plan, N, &Fh) == 1 && Fh.N == G,
          "lane plan at 5940000 khz: %u write(s) applied (the 1/10 plan has %d)", N, G);
    for (i = 0; i < Fh.N; i++) {
      if (Fh.D[i].Pa != Golden[i].Pa) {
        Bad++;                                   // 地址序列都变了：档位只该改五笔的值
        continue;
      }
      if (Fh.D[i].Val == Golden[i].Val) {
        continue;
      }
      for (k = 0; k < 5; k++) {
        if (Fh.D[i].Pa == kHiAddr[k] && Fh.D[i].Val == kHiVal[k]) {
          break;
        }
      }
      if (k == 5) {
        Bad++;                                   // 五笔之外出现了别的差异
      } else {
        Hi++;
      }
    }
    Check(Hi == 5u && Bad == 0u, "lane plan at 5940000 khz: only lntop 0x804-0x814 differ (00 00 0f ff ff), "
          "%u other difference(s)", Bad);
    Check(RkgDispHdptxPhyLaneIs1_40(5940000u) == 1u && RkgDispHdptxPhyLaneIs1_40(3400001u) == 1u &&
          RkgDispHdptxPhyLaneIs1_40(3400000u) == 0u && RkgDispHdptxPhyLaneIs1_40(1485000u) == 0u,
          "lane clock ratio rule: bit rate above 3400000 khz takes 1/40, 3400000 itself stays 1/10");

    // 门槛两侧各取一次实际的 LNTOP 0x804：3 400 000 kHz 仍写 1/10 档的 0x07，3 400 001 kHz 写 1/40 档的 0x00
    N = RkgDispHdptxPhyLanePlan(Hw, 3400000u, Plan, RKG_DISP_PHY_PLAN_MAX);
    Check(N == 86u && Plan[5].Off == 0x804u && Plan[5].Val == 0x07u,
          "lane plan at 3400000 khz: lntop 0x804 = 0x07 (the 1/10 ratio, edk2 would have taken 1/40 here)");
    N = RkgDispHdptxPhyLanePlan(Hw, 3400001u, Plan, RKG_DISP_PHY_PLAN_MAX);
    Check(N == 86u && Plan[5].Off == 0x804u && Plan[5].Val == 0x00u,
          "lane plan at 3400001 khz: lntop 0x804 = 0x00 (the 1/40 ratio)");

    // 码率 0 = 执行侧没有本口的记录（锁相环相没成功或复位已重新置位）：回 0，调用方一笔都不写
    Check(RkgDispHdptxPhyLanePlan(Hw, 0u, Plan, RKG_DISP_PHY_PLAN_MAX) == 0u,
          "lane plan with bit rate 0: returns 0, so the executor writes no lane register");
  }

  // 关断计划（失败收口、停止清理、显示器关闭共用），按 BSP rk_hdptx_phy_disable 逐笔
  // [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1212-1230]：APB 复位脉冲（:1212-1214），
  // LNTOP_REG(0207) = 0（:1216），LANE_REG(0300) = 0x82、SB_REG(010f) = 0xc1、SB_REG(0110) = 1（:1217-1219），
  // LANE_REG(0301/0401/0501/0601) = 0x80（:1220-1223），复位 lane → cmn → init 各一笔（:1225-1227），
  // GRF 清 PLL_EN / BIAS_EN / BGR_EN（:1229-1230）。偏移 = 寄存器号 × 4（同文件 :40-50 的 HDPTX_REG）。
  {
    static const PHY_GOLDEN kDisable[RKG_DISP_PHY_DISABLE_WRITES] = {
      { D11_CRU + D11_SRST72, (D11_APB1 << 16) | D11_APB1 },
      { PHY_GOLDEN_DELAY, D11_APB_US },
      { D11_CRU + D11_SRST72, D11_APB1 << 16 },
      { D11_PHY1 + 0x81c, 0x00u },                // LNTOP_REG(0207)
      { D11_PHY1 + 0xc00, 0x82u },                // LANE_REG(0300)
      { D11_PHY1 + 0x43c, 0xc1u },                // SB_REG(010f)
      { D11_PHY1 + 0x440, 0x01u },                // SB_REG(0110)
      { D11_PHY1 + 0xc04, 0x80u },                // LANE_REG(0301)
      { D11_PHY1 + 0x1004, 0x80u },               // LANE_REG(0401)
      { D11_PHY1 + 0x1404, 0x80u },               // LANE_REG(0501)
      { D11_PHY1 + 0x1804, 0x80u },               // LANE_REG(0601)
      { D11_PMU1CRU + D11_SRST4, 0x00020002u },   // lane
      { D11_PMU1CRU + D11_SRST4, 0x00010001u },   // cmn
      { D11_PMU1CRU + D11_SRST3, 0x80008000u },   // init
      { D11_GRF1 + 0x00, 0x00e00000u },           // GRF CON0 清三个使能
    };

    N = RkgDispHdptxDisablePlan(Hw, Reset, RKG_DISP_PHY_COUNT(Reset));
    PhyFakeReset(&F);
    Check(N == 15u && PhyRunPlan(Hw, Reset, N, &F) == 1 && F.N == 15, "disable plan: %u item(s), 15 expected", N);
    Diff = -1;
    for (i = 0; i < F.N && i < (int)RKG_DISP_PHY_DISABLE_WRITES; i++) {
      if (F.D[i].Pa != kDisable[i].Pa || F.D[i].Val != kDisable[i].Val) {
        Diff = i;
        break;
      }
    }
    Check(Diff < 0, "disable plan matches bsp rk_hdptx_phy_disable item by item: apb pulse (cru +0xb20 bit6, 20 us), "
          "lntop 0x81c = 0, lane0 0xc00 = 0x82, sb 0x43c = 0xc1 / 0x440 = 1, four lanes +0x004 = 0x80, lane / cmn / "
          "init resets, grf con0 0x00e00000 (first difference %d)", Diff);
  }

  // 容量不够时回 0（调用方按 PLAN_MAX 备数组，容量不足不能写出界）
  Check(RkgDispHdptxPhyCmnPlan(Hw, &RkgDispHdptxRopll1080p60, 8u, Plan, 134u, &Step5At) == 0u,
        "cmn plan with Max 134: returns 0 (135 items needed)");
  Check(RkgDispHdptxPhyCmnPlan(Hw, &RkgDispHdptxRopll1080p60, 8u, Plan, 2u, &Step5At) == 0u,
        "cmn plan with Max 2: returns 0 (the apb pulse alone needs 3 items)");
  Check(RkgDispHdptxPhyLanePlan(Hw, 1485000u, Plan, 85u) == 0u, "lane plan with Max 85: returns 0 (86 writes needed)");
  Check(RkgDispHdptxDisablePlan(Hw, Reset, 14u) == 0u && RkgDispHdptxDisablePlan(Hw, Reset, 2u) == 0u,
        "disable plan with Max 14 or 2: returns 0 (15 items needed)");

  // 空表项：三份计划都回 0、零写入（表项不合格时一笔寄存器都不写）。端口 0 的表项补齐之后，
  // "第一个口的 PHY 一个位都不写"由 FirstPortModeset 在驱动入口保证（主机单测看不到那段）。
  {
    RKG_DISP_PORT_HW Empty;

    memset(&Empty, 0, sizeof(Empty));
    PhyFakeReset(&F);
    Check(RkgDispHdptxPhyCmnPlan(&Empty, &RkgDispHdptxRopll1080p60, 8u, Plan, RKG_DISP_PHY_PLAN_MAX, &Step5At) == 0u &&
          RkgDispHdptxPhyLanePlan(&Empty, 1485000u, Plan, RKG_DISP_PHY_PLAN_MAX) == 0u &&
          RkgDispHdptxDisablePlan(&Empty, Reset, RKG_DISP_PHY_COUNT(Reset)) == 0u && F.N == 0,
          "empty port entry: all three plans return 0, no write");
  }

  // 表项单位：1080p60 = 148.5 MHz × 10 = 1485000 kHz，12 个字段与 Linux / EDK2 的 148500000 档一致
  Check(RkgDispHdptxRopll1080p60.BitRateKhz == 1485000u && RkgDispHdptxRopll1080p60.Mdiv == 123u &&
        RkgDispHdptxRopll1080p60.Sdiv == 3u && RkgDispHdptxRopll1080p60.SdmEn == 1u &&
        RkgDispHdptxRopll1080p60.SdcDeno == 16u,
        "ropll entry: 1485000 kHz, mdiv 123, sdiv 3, sdm_en 1, sdc_deno 16");
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0：端口描述表与端口 0 的访问规则
// =====================================================================================================================
// 金标准的来源（端口 0 的取值一律照 EDK2 点亮第一个口的代码，即 VP2 + ESMART2 + PHY0 那条路）：
//   * HDMI0 0xFDE80000 [参考: ref/linux/dts/rk3588-base.dtsi:1868-1870]。
//   * PHY0 0xFED60000 [参考: ref/linux/dts/rk3588-base.dtsi:3381-3383]。
//   * HDPTXPHY0 GRF 0xFD5E0000 [参考: ref/linux/dts/rk3588-base.dtsi:724-726]。
//   * VO GRF 0xFD5A8000：hdmi0 的复用与颜色格式在 VO1_CON3 [参考: EDK2 DwHdmiQpLib.c；
//     ref/linux/dts/rk3588-base.dtsi:608-610]。
//   * 三个复位都在 PMU1CRU SOFTRST_CON03（0xA0C）：init bit11、cmn bit12、lane bit13；置位一次写 0x3800
//     [参考: EDK2 PhyRockchipSamsungHdptxHdmi.c]。
//   * HPD 电平：SYS_GRF +0x384 的 bit16（hdmi0）与 bit24（hdmi1）[参考: EDK2 DwHdmiQpLib.c]。
// 真实输入：开发板上读到的六次 SOC_STATUS1 原值（拔插各三次）原样喂一遍，看 bit16 与 bit24 各是什么。
void
TestPort0 (void)
{
  // 白名单里必须全部通过的偏移：DDC 用的（按方向分两拨）、控制器配置六步用的、快照 HDMI0 那 11 项用的。
  // DDC 里读写都走的那几个；只读的那两个（CMU_STATUS 与 I2CM 的读数据口）DDC 也只读它们。
  static const uint32_t kDdcRwOff[] = { 0x0F4u, 0x0F8u, 0x3020u, 0x3024u, 0x3028u };
  static const uint32_t kDdcRoOff[] = { 0x0B0u, 0x10Cu };
  static const uint32_t kCfgOff[] = { 0x864u, 0x8E0u, 0x968u, 0xA9Cu, 0xAA8u, 0xAACu,
                                      0xBE0u, 0xBE4u, 0xBE8u, 0xBECu, 0xBF0u };
  static const uint32_t kVsiOff[] = { 0xBC0u, 0xBC4u, 0xBC8u };
  // 第一个口的音频寄存器：方向按 Linux 的访问方式（platform.md 的音频寄存器表）。读改写的五项两个方向都要通过；
  // 只写的六项写通过、读回 WRITE_ONLY。0x040 不在这两组里，它仍是读了会挂住总线的偏移。
  static const uint32_t kAudioRwOff[] = { 0x044u, 0x820u, 0xE20u, 0xE40u, 0xE44u };
  static const uint32_t kAudioWoOff[] = { 0x82Cu, 0xC20u, 0xC24u, 0xC28u, 0xE60u, 0xE64u };
  static const uint32_t kHangOff[] = { 0x040u, 0x148u, 0x804u };
  static const uint32_t kBoard[6] = { 0x005f2240u, 0x1d7f2240u, 0x009f2240u,
                                      0x1dbf2240u, 0x00df2240u, 0x1dff2240u };
  static const uint32_t kBoardPort0[6] = { 1u, 1u, 1u, 1u, 1u, 1u };   // Linkr 一直挂在第一个口
  static const uint32_t kBoardPort1[6] = { 0u, 1u, 0u, 1u, 0u, 1u };
  RKG_DISP_PHY_WRITE     Plan[RKG_DISP_PHY_PLAN_MAX];
  RKG_DISP_PHY_WRITE     Reset[RKG_DISP_PHY_DISABLE_WRITES];
  const RKG_DISP_PORT_HW *Hw0 = &RkgDispPortHw[RKG_DISP_PORT0];
  const RKG_DISP_PORT_HW *Hw1 = &RkgDispPortHw[RKG_DISP_PORT1];
  uint32_t               N;
  uint32_t               Step5At = 0;
  uint32_t               CmnCru = 0;
  uint32_t               CmnCruMask = 0;
  uint32_t               LaneCru = 0;
  uint32_t               LaneCruMask = 0;
  uint32_t               LaneCruOff = 0;
  uint32_t               ReadOk = 0;
  uint32_t               WriteOk = 0;
  uint32_t               Bad;
  uint32_t               i;
  uint32_t               j;

  Section("DSP-HDMI-P0SW port0");

  // ---- 端口 0 的端口表：四个基址、三个复位位、VP 与提交值都照 EDK2 ----
  Check(Hw0->Vp == RKG_DISP_VP2 && Hw0->MstOff == 0x1C14u && Hw0->CfgDone == 0x00048004u,
        "port 0: vp %u, mst 0x%04x, cfg_done 0x%08x (VP2 / ESMART2)", Hw0->Vp, Hw0->MstOff, Hw0->CfgDone);
  Check(Hw0->HdmiPa == 0xFDE80000ull && Hw0->PhyPa == 0xFED60000ull,
        "port 0 windows: hdmi 0x%08llx, phy 0x%08llx (edk2 fde80000 / fed60000)", Hw0->HdmiPa, Hw0->PhyPa);
  Check(Hw0->GrfPa == 0xFD5A8000ull && Hw0->HdptxGrfPa == 0xFD5E0000ull,
        "port 0 grf pages: vo1_grf 0x%08llx, hdptxphy0_grf 0x%08llx (edk2 fd5a8000 / fd5e0000)", Hw0->GrfPa,
        Hw0->HdptxGrfPa);
  Check(Hw0->ResetInitOff == 0xA0Cu && Hw0->ResetModeOff == 0xA0Cu,
        "port 0 resets share softrst_con03 0x%03x (init 0x%x, cmn 0x%x, lane 0x%x)", Hw0->ResetInitOff,
        Hw0->ResetInitBit, Hw0->ResetCmnBit, Hw0->ResetLaneBit);
  Check((Hw0->ResetInitBit | Hw0->ResetCmnBit | Hw0->ResetLaneBit) == 0x3800u,
        "port 0 three reset bits or together into 0x3800 (edk2 writes 0x3800 to softrst_con03)");
  // 端口 1 还在用自己那一组：init 与 cmn/lane 跨两个寄存器
  Check(Hw1->ResetInitOff == 0xA0Cu && Hw1->ResetModeOff == 0xA10u && Hw1->ResetInitBit == 0x8000u &&
        Hw1->ResetCmnBit == 0x1u && Hw1->ResetLaneBit == 0x2u,
        "port 1 keeps its own resets: con03 0x%03x bit 0x%x, con04 0x%03x bits 0x%x/0x%x", Hw1->ResetInitOff,
        Hw1->ResetInitBit, Hw1->ResetModeOff, Hw1->ResetCmnBit, Hw1->ResetLaneBit);
  Check(Hw1->GrfPa == Hw0->GrfPa, "both ports put their hdmi grf fields in the same vo1_grf page (0x%08llx)",
        Hw1->GrfPa);
  Check(RkgDispHdptxPortUsable(Hw0) == 1u && RkgDispHdptxPortUsable(Hw1) == 1u,
        "both port entries now carry phy/grf/reset, so the phy sequence accepts either port");

  // ---- 端口 0 的 PHY 写入计划：三个复位合成 SOFTRST_CON03 的 0x3800，CON04 一位都不碰 ----
  N = RkgDispHdptxPhyCmnPlan(Hw0, &RkgDispHdptxRopll1080p60, 8u, Plan, RKG_DISP_PHY_PLAN_MAX, &Step5At);
  Check(N > 0u && Step5At > 0u && Step5At < N, "port 0 cmn plan: %u write(s), step 5 at %u", N, Step5At);
  CmnCru = 0u;
  CmnCruMask = 0u;
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    if (Plan[i].Space != RKG_DISP_PHY_SP_CRU) {
      continue;
    }
    if (Plan[i].Off != 0xA0Cu) {
      Bad++;                                       // 端口 0 的复位全在 CON03，出现 CON04 就是取错了表的位
    }
    if (i < Step5At) {
      CmnCru |= Plan[i].Val & Plan[i].Mask;         // 步骤 2 的两个置位
      CmnCruMask |= Plan[i].Mask;
    } else {
      Check((Plan[i].Val & Plan[i].Mask) == 0u, "port 0 cmn step 5 write %u clears a reset bit (mask 0x%x)",
            i, Plan[i].Mask);
    }
  }
  Check(Bad == 0u, "port 0 cmn plan touches softrst_con03 only, never con04 (violations %u)", Bad);
  Check(CmnCru == 0x3800u && CmnCruMask == 0x3800u,
        "port 0 cmn step 2 asserts init/cmn/lane as one 0x3800 in softrst_con03 (got 0x%x mask 0x%x)", CmnCru,
        CmnCruMask);

  // 第一个口的板上前置条件：固件把它点成 1080p60，快照时钟 148 500 kHz（开发板实测），
  // 所以码率 1 485 000 kHz、lane 走 1/10 档
  N = RkgDispHdptxPhyLanePlan(Hw0, 1485000u, Plan, RKG_DISP_PHY_PLAN_MAX);
  Check(N > 0u, "port 0 lane plan: %u write(s)", N);
  LaneCru = 0u;
  LaneCruMask = 0u;
  LaneCruOff = 0u;
  for (i = 0u; i < N; i++) {
    if (Plan[i].Space == RKG_DISP_PHY_SP_CRU) {
      LaneCru++;
      LaneCruMask |= Plan[i].Mask;
      LaneCruOff = Plan[i].Off;
      Check((Plan[i].Val & Plan[i].Mask) == 0u, "port 0 lane step 7 clears a reset bit (mask 0x%x)", Plan[i].Mask);
    }
  }
  Check(LaneCru == 1u && LaneCruOff == 0xA0Cu && LaneCruMask == 0x2000u,
        "port 0 lane plan releases exactly the lane reset (con03 bit13, %u write(s))", LaneCru);

  // 关断计划第 11～13 项是三个复位（前面是 APB 脉冲三项与 PHY 八笔）
  N = RkgDispHdptxDisablePlan(Hw0, Reset, RKG_DISP_PHY_DISABLE_WRITES);
  Check(N == 15u && Reset[11].Off == 0xA0Cu && Reset[11].Val == 0x2000u && Reset[12].Off == 0xA0Cu &&
        Reset[12].Val == 0x1000u && Reset[13].Off == 0xA0Cu && Reset[13].Val == 0x800u,
        "port 0 disable plan re-asserts lane 0x2000, cmn 0x1000, init 0x800 in softrst_con03 (got %u item(s))", N);
  // 端口 0 的 APB 脉冲落在 CRU SOFTRST_CON72 bit5 = SRST_P_HDPTX0 [参考: ref/linux/soc/rst-rk3588.c:695]
  Check(Reset[0].Space == RKG_DISP_PHY_SP_TOPCRU && Reset[0].Off == 0xB20u && Reset[0].Val == 0x20u &&
            Reset[0].Mask == 0x20u && Reset[1].Space == RKG_DISP_PHY_SP_DELAY && Reset[1].Val == 20u &&
            Reset[2].Space == RKG_DISP_PHY_SP_TOPCRU && Reset[2].Off == 0xB20u && Reset[2].Val == 0u &&
            Reset[2].Mask == 0x20u,
        "port 0 disable plan pulses the apb reset: cru +0x%03x bit 0x%x set, %u us, cleared", Reset[0].Off,
        Reset[0].Mask, Reset[1].Val);
  N = RkgDispHdptxDisablePlan(Hw1, Reset, RKG_DISP_PHY_DISABLE_WRITES);
  Check(N == 15u && Reset[11].Off == 0xA10u && Reset[13].Off == 0xA0Cu && Reset[0].Mask == 0x40u &&
            Reset[2].Mask == 0x40u,
        "port 1 disable plan spans con04 0x%03x (lane, cmn) and con03 0x%03x (init); apb pulse on cru bit 0x%x",
        Reset[11].Off, Reset[13].Off, Reset[0].Mask);
  // 端口 0 的锁相环相同样以 APB 脉冲开头（bit5），之后才是 SOFTRST_CON03 的 0x3800
  N = RkgDispHdptxPhyCmnPlan(Hw0, &RkgDispHdptxRopll1080p60, 8u, Plan, RKG_DISP_PHY_PLAN_MAX, &Step5At);
  Check(N == 135u && Plan[0].Space == RKG_DISP_PHY_SP_TOPCRU && Plan[0].Off == 0xB20u && Plan[0].Val == 0x20u &&
            Plan[1].Space == RKG_DISP_PHY_SP_DELAY && Plan[2].Space == RKG_DISP_PHY_SP_TOPCRU && Plan[2].Val == 0u &&
            Plan[2].Mask == 0x20u && Plan[3].Space == RKG_DISP_PHY_SP_CRU,
        "port 0 cmn plan opens with the apb pulse on cru +0xb20 bit5 (%u item(s))", N);

  // ---- 每口的 HPD 电平位：喂板上六次 SOC_STATUS1 原值 ----
  Check(RkgDispPortHpdLevelBit[RKG_DISP_PORT0] == 16u && RkgDispPortHpdLevelBit[RKG_DISP_PORT1] == 24u,
        "hpd level bits per port: hdmi0 bit%u, hdmi1 bit%u", RkgDispPortHpdLevelBit[RKG_DISP_PORT0],
        RkgDispPortHpdLevelBit[RKG_DISP_PORT1]);
  Check(RKG_DISP_SYS_GRF_HDMI0_HPD_BIT == 16u && RKG_DISP_SYS_GRF_HDMI1_HPD_BIT == 24u &&
        RKG_DISP_SYS_GRF_SOC_STATUS1_OFF == 0x384u,
        "both hpd levels sit in sys_grf +0x%03x (bit16 / bit24)", RKG_DISP_SYS_GRF_SOC_STATUS1_OFF);
  Bad = 0u;
  for (i = 0u; i < 6u; i++) {
    uint32_t V0 = (kBoard[i] >> RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) & 1u;
    uint32_t V1 = (kBoard[i] >> RkgDispPortHpdLevelBit[RKG_DISP_PORT1]) & 1u;

    if (V0 != kBoardPort0[i] || V1 != kBoardPort1[i]) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "board soc_status1 samples 0x%08x..0x%08x: bit16 (linkr, port 0) stays 1, bit24 (port 1) alternates "
        "(mismatches %u)", kBoard[0], kBoard[5], Bad);

  // ---- hdmi0 的访问白名单：DDC 按方向核对、控制器配置与快照那批偏移读写都要通过 ----
  // 这里改的是单测的口径，检查本身一条都没放宽：读写都用的偏移要求读、写都 OK，只读的偏移要求读 OK、
  // 写回 READ_ONLY（白名单里 0x0B0 与 0x10C 本来就是 Read=1 / Write=0，DDC 也只读它们）。
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kDdcRwOff) / sizeof(kDdcRwOff[0])); i++) {
    if (RkgDispCalcHdmi0Access(kDdcRwOff[i], 0u) != RKG_DISP_HDMI0_ACCESS_OK ||
        RkgDispCalcHdmi0Access(kDdcRwOff[i], 1u) != RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "ddc offsets used both ways pass for read and for write: 0xf4 / 0xf8 / 0x3020 / 0x3024 / 0x3028 "
        "(violations %u)", Bad);
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kDdcRoOff) / sizeof(kDdcRoOff[0])); i++) {
    if (RkgDispCalcHdmi0Access(kDdcRoOff[i], 0u) != RKG_DISP_HDMI0_ACCESS_OK ||
        RkgDispCalcHdmi0Access(kDdcRoOff[i], 1u) != RKG_DISP_HDMI0_ACCESS_READ_ONLY) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "the read-only ddc offsets (cmu_status 0xb0, i2cm rddata 0x10c) read ok and a write comes back "
        "read-only (violations %u)", Bad);
  Check(RkgDispCalcHdmi0Access(0x0ECu, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
        RkgDispCalcHdmi0Access(0x0ECu, 0u) == RKG_DISP_HDMI0_ACCESS_WRITE_ONLY,
        "i2cm_control0 0x0ec: writing the soft reset is allowed, reading it is refused");
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kCfgOff) / sizeof(kCfgOff[0])); i++) {
    if (RkgDispCalcHdmi0Access(kCfgOff[i], 0u) != RKG_DISP_HDMI0_ACCESS_OK ||
        RkgDispCalcHdmi0Access(kCfgOff[i], 1u) != RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 0u, "every controller-config / avi offset the second port uses passes (violations %u)", Bad);
  // 厂商信息帧的三个内容字逐点核对：读、写都放行；前后相邻的两个字不认识。
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kVsiOff) / sizeof(kVsiOff[0])); i++) {
    if (RkgDispCalcHdmi0Access(kVsiOff[i], 0u) != RKG_DISP_HDMI0_ACCESS_OK ||
        RkgDispCalcHdmi0Access(kVsiOff[i], 1u) != RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 0u, "vsi content words pass both ways one by one: 0xbc0 / 0xbc4 / 0xbc8 (violations %u)", Bad);
  Check(RkgDispCalcHdmi0Access(0xBBCu, 0u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN &&
            RkgDispCalcHdmi0Access(0xBBCu, 1u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN &&
            RkgDispCalcHdmi0Access(0xBCCu, 0u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN &&
            RkgDispCalcHdmi0Access(0xBCCu, 1u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN,
        "vsi whitelist boundaries: adjacent words 0xbbc and 0xbcc do not pass in either direction");
  // 第一个口的音频寄存器按方向核对：读改写的五项读、写都通过，只写的六项写通过、读回 write-only。
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kAudioRwOff) / sizeof(kAudioRwOff[0])); i++) {
    if (RkgDispCalcHdmi0Access(kAudioRwOff[i], 0u) != RKG_DISP_HDMI0_ACCESS_OK ||
        RkgDispCalcHdmi0Access(kAudioRwOff[i], 1u) != RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "audio read-modify-write offsets pass both ways: 0x044 / 0x820 / 0xe20 / 0xe40 / 0xe44 (violations %u)", Bad);
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kAudioWoOff) / sizeof(kAudioWoOff[0])); i++) {
    if (RkgDispCalcHdmi0Access(kAudioWoOff[i], 1u) != RKG_DISP_HDMI0_ACCESS_OK ||
        RkgDispCalcHdmi0Access(kAudioWoOff[i], 0u) != RKG_DISP_HDMI0_ACCESS_WRITE_ONLY) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "audio write-only offsets write and refuse a read: 0x82c / 0xc20 / 0xc24 / 0xc28 / 0xe60 / 0xe64 "
        "(violations %u)", Bad);
  Check(RkgDispCalcHdmi0Access(0x82Cu, 0u) == RKG_DISP_HDMI0_ACCESS_WRITE_ONLY,
        "audio_interface_control0 0x82c stays write-only (reading it resets the board)");
  // 快照的 HDMI0 那 11 项（D30 的表）也必须在白名单里：写回要读现值再合入
  Bad = 0u;
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    RKG_DISP_SNAP_ITEM It;

    (void)RkgDispCalcSnapItem(i, &It);
    if (It.Block == RKG_DISP_SNAP_BLK_HDMI && RkgDispCalcHdmi0Access(It.Off, 0u) != RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 0u, "all 11 hdmi0 snapshot items are readable through the check (violations %u)", Bad);

  // ---- 读了会挂住总线的三个偏移：读与写都不通过 ----
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kHangOff) / sizeof(kHangOff[0])); i++) {
    if (RkgDispCalcHdmi0Access(kHangOff[i], 0u) != RKG_DISP_HDMI0_ACCESS_HANG ||
        RkgDispCalcHdmi0Access(kHangOff[i], 1u) != RKG_DISP_HDMI0_ACCESS_HANG) {
      Bad++;
    }
  }
  Check(Bad == 0u, "0x40 / 0x148 / 0x804 are refused for both read and write (violations %u)", Bad);
  Check(RkgDispCalcHdmi0Access(0xB0u, 1u) == RKG_DISP_HDMI0_ACCESS_READ_ONLY &&
        RkgDispCalcHdmi0Access(0x10Cu, 1u) == RKG_DISP_HDMI0_ACCESS_READ_ONLY,
        "cmu_status and the i2cm read data register are read-only for the check");
  Check(RkgDispCalcHdmi0Access(0x018u, 0u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN &&
        RkgDispCalcHdmi0Access(0x3FFCu, 1u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN,
        "an offset the second port never visits is refused (0x18, 0x3ffc)");
  Check(strcmp(RkgDispCalcHdmi0AccessName(RKG_DISP_HDMI0_ACCESS_OK), "ok") == 0 &&
        strcmp(RkgDispCalcHdmi0AccessName(RKG_DISP_HDMI0_ACCESS_HANG), "read would hang the bus") == 0 &&
        strcmp(RkgDispCalcHdmi0AccessName(RKG_DISP_HDMI0_ACCESS_WRITE_ONLY), "write-only register") == 0 &&
        strcmp(RkgDispCalcHdmi0AccessName(RKG_DISP_HDMI0_ACCESS_UNKNOWN),
               "not an offset the driver accesses") == 0 &&
        strcmp(RkgDispCalcHdmi0AccessName(RKG_DISP_HDMI0_ACCESS_READ_ONLY), "read-only register") == 0 &&
        strcmp(RkgDispCalcHdmi0AccessName(99u), "unknown") == 0,
        "the reason names are stable english strings (the log prints them)");

  // ---- 整张白名单的规模：扫一遍控制器窗，能读的 34 个、能写的 41 个偏移 ----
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
        "whitelist size over the whole 16 KiB window: %u readable, %u writable (want 34 / 41: ddc, controller-config, "
        "snapshot and audio offsets plus five avi words, three vsi words 0xbc0..0xbc8 and eight drm words "
        "0xc60..0xc7c; 0x040 is not one of them)", ReadOk, WriteOk);
  // 窗口外（第二页起）一个都没有：白名单只覆盖第二个口用过的那一段
  Bad = 0u;
  for (j = 0x4000u; j <= 0x8000u; j += 4u) {
    if (RkgDispCalcHdmi0Access(j, 0u) == RKG_DISP_HDMI0_ACCESS_OK ||
        RkgDispCalcHdmi0Access(j, 1u) == RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 0u, "nothing above the first 16 KiB of the controller passes (violations %u)", Bad);
}

// D57：DDC 的 I2CM_INTERFACE_CONTROL0（0xF4）取值。三段都在 [19:1]：从机地址 [11:5]（7 位）、
// 字节地址 [19:12]、操作位 [4:1]（读 0x4、扩展读 0x10、写 0x2）。其余位（bit0 的 FM_EN 与 [31:20]）从读到的
// 原值带过来：板上读 EDID 前记录的 ictrl0 原值是 0x0007FA00（开发板实测），本组按原样输入它，
// 另配一个 [19:1] 之外全 1 的 0xFFF00001，核对只动 [19:1] 里该动的三段。期望值全部钉字面量（按位段手算，不由被测函数自比）。
void
TestDdcIctrl0 (void)
{
  // 从机 0x50 左移 5 位是 0xA00、0x54 是 0xA80、0x3A（HDCP 端口）是 0x740；字节地址 0x20 左移 12 位是 0x20000、
  // 0xFF 是 0xFF000、0x40 是 0x40000、0x50 是 0x50000。
  // Old = 0x0007FA00 时 [19:1] 之外全 0，所以期望就是三段拼起来的值；Old = 0xFFF00001 时期望再并上 0xFFF00001。
  static const uint32_t kWantBoard[][3] = {
    /* slave 0x50, offset 0x00 */ { 0x00000A04u, 0x00000A10u, 0x00000A02u },
    /* slave 0x50, offset 0x20 */ { 0x00020A04u, 0x00020A10u, 0x00020A02u },
    /* slave 0x50, offset 0xFF */ { 0x000FFA04u, 0x000FFA10u, 0x000FFA02u },
    /* slave 0x54, offset 0x00 */ { 0x00000A84u, 0x00000A90u, 0x00000A82u },
    /* slave 0x54, offset 0x20 */ { 0x00020A84u, 0x00020A90u, 0x00020A82u },
    /* slave 0x54, offset 0xFF */ { 0x000FFA84u, 0x000FFA90u, 0x000FFA82u },
    /* slave 0x3A, offset 0x00 */ { 0x00000744u, 0x00000750u, 0x00000742u },
    /* slave 0x3A, offset 0x40 */ { 0x00040744u, 0x00040750u, 0x00040742u },
    /* slave 0x3A, offset 0x50 */ { 0x00050744u, 0x00050750u, 0x00050742u },
  };
  static const uint32_t kWantOtherOnes[][3] = {
    /* slave 0x50, offset 0x00 */ { 0xFFF00A05u, 0xFFF00A11u, 0xFFF00A03u },
    /* slave 0x50, offset 0x20 */ { 0xFFF20A05u, 0xFFF20A11u, 0xFFF20A03u },
    /* slave 0x50, offset 0xFF */ { 0xFFFFFA05u, 0xFFFFFA11u, 0xFFFFFA03u },
    /* slave 0x54, offset 0x00 */ { 0xFFF00A85u, 0xFFF00A91u, 0xFFF00A83u },
    /* slave 0x54, offset 0x20 */ { 0xFFF20A85u, 0xFFF20A91u, 0xFFF20A83u },
    /* slave 0x54, offset 0xFF */ { 0xFFFFFA85u, 0xFFFFFA91u, 0xFFFFFA83u },
    /* slave 0x3A, offset 0x00 */ { 0xFFF00745u, 0xFFF00751u, 0xFFF00743u },
    /* slave 0x3A, offset 0x40 */ { 0xFFF40745u, 0xFFF40751u, 0xFFF40743u },
    /* slave 0x3A, offset 0x50 */ { 0xFFF50745u, 0xFFF50751u, 0xFFF50743u },
  };
  static const uint32_t kSlaves[9] = { 0x50u, 0x50u, 0x50u, 0x54u, 0x54u, 0x54u, 0x3Au, 0x3Au, 0x3Au };
  static const uint32_t kOffsets[9] = { 0x00u, 0x20u, 0xFFu, 0x00u, 0x20u, 0xFFu, 0x00u, 0x40u, 0x50u };
  static const uint32_t kOps[3] = { HOST_DDC_OP_FM_READ, HOST_DDC_OP_EXT_READ, HOST_DDC_OP_FM_WRITE };
  uint32_t              Bad = 0u;
  uint32_t              Row;
  uint32_t              Op;
  uint32_t              Got;

  Section("DSP-HDMI-H20 ddc ictrl0");

  // ---- 板上原值 0x0007FA00 本身解出来是什么：从机 0x50（EDID）、字节地址 0x7F、操作位全 0、FM_EN = 0 ----
  Check(((HOST_DDC_ICTRL0_BOARD >> 5) & 0x7Fu) == 0x50u &&
        ((HOST_DDC_ICTRL0_BOARD >> 12) & 0xFFu) == 0x7Fu && (HOST_DDC_ICTRL0_BOARD & 0x1Eu) == 0u &&
        (HOST_DDC_ICTRL0_BOARD & 1u) == 0u,
        "board ictrl0 0x%08x decodes as slave 0x50 offset 0x7f, no operation bit set, fm_en 0",
        HOST_DDC_ICTRL0_BOARD);
  Check((HOST_DDC_ICTRL0_FIELDS | HOST_DDC_ICTRL0_OTHER) == 0xFFFFFFFFu &&
        (HOST_DDC_ICTRL0_FIELDS & HOST_DDC_ICTRL0_OTHER) == 0u,
        "the two masks split the whole word: [19:1] = 0x%08x, bit0 plus [31:20] = 0x%08x", HOST_DDC_ICTRL0_FIELDS,
        HOST_DDC_ICTRL0_OTHER);

  // 板上第一个口读完 EDID 之后的原值 0x000FFA00：从机 0x50、字节地址 0xFF（Linkr 两块，最后读的是块 1 的第
  // 127 号字节）。
  Check(((0x000FFA00u >> 5) & 0x7Fu) == 0x50u && ((0x000FFA00u >> 12) & 0xFFu) == 0xFFu &&
        (0x000FFA00u & 0x1Eu) == 0u,
        "board ictrl0 0x%08x from port 0 decodes as slave 0x50 offset 0xff, no operation bit set", 0x000FFA00u);
  Check(RkgDispCalcDdcIctrl0(0x000FFA00u, 0x54u, 0x20u, HOST_DDC_OP_FM_WRITE) == 0x00020A82u,
        "port 0's board value rewritten for scdc 0x54 offset 0x20 write = 0x%08x (want 0x00020a82)",
        RkgDispCalcDdcIctrl0(0x000FFA00u, 0x54u, 0x20u, HOST_DDC_OP_FM_WRITE));

  // ---- 三种操作 × 三个从机（0x50 EDID、0x54 SCDC、0x3A HDCP 端口）× 各三个字节地址，两种 Old ----
  for (Row = 0u; Row < 9u; Row++) {
    for (Op = 0u; Op < 3u; Op++) {
      uint32_t Old = HOST_DDC_ICTRL0_BOARD;

      Got = RkgDispCalcDdcIctrl0(Old, kSlaves[Row], kOffsets[Row], kOps[Op]);
      if (Got != kWantBoard[Row][Op]) {
        Bad++;
      }
      Check(Got == kWantBoard[Row][Op], "board ictrl0 + slave 0x%02x offset 0x%02x op 0x%02x = 0x%08x (want 0x%08x)",
            kSlaves[Row], kOffsets[Row], kOps[Op], Got, kWantBoard[Row][Op]);

      Old = HOST_DDC_ICTRL0_OTHER;
      Got = RkgDispCalcDdcIctrl0(Old, kSlaves[Row], kOffsets[Row], kOps[Op]);
      if (Got != kWantOtherOnes[Row][Op]) {
        Bad++;
      }
      Check(Got == kWantOtherOnes[Row][Op], "other-bits-1 ictrl0 + slave 0x%02x offset 0x%02x op 0x%02x = 0x%08x "
            "(want 0x%08x)", kSlaves[Row], kOffsets[Row], kOps[Op], Got, kWantOtherOnes[Row][Op]);

      // [19:1] 之外的位一个都不动：bit0 的 FM_EN 与 [31:20] 原样带过去（两种 Old 都核）
      if (((Got ^ Old) & HOST_DDC_ICTRL0_OTHER) != 0u) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u, "54 cases (3 ops x 3 slaves x 3 offsets x 2 old values): only [19:1] changes, bit0 and [31:20] "
        "are carried over (violations %u)", Bad);

  // ---- 越界的入参不串到相邻段：从机只取 7 位、字节地址只取 8 位、操作位只取 [4:1] ----
  Check(RkgDispCalcDdcIctrl0(0u, 0x1FFu, 0x20u, HOST_DDC_OP_FM_READ) == 0x00020FE4u,
        "a 10-bit slave value keeps 7 bits: 0x1ff becomes 0x7f (0xFE0), the offset field stays 0x20");
  Check(RkgDispCalcDdcIctrl0(0u, 0x54u, 0x123u, HOST_DDC_OP_FM_WRITE) == 0x00023A82u,
        "a 9-bit offset keeps its low 8 bits: 0x123 writes 0x23 into [19:12]");
  Check(RkgDispCalcDdcIctrl0(HOST_DDC_ICTRL0_BOARD, 0x50u, 0x00u, 0x1FFu) == 0x00000A1Eu,
        "an operation value wider than [4:1] writes 0x1E and never touches fm_en bit0");

  // ---- 收尾那一笔：操作位清 0，从机与字节地址留着（读 EDID 与 SCDC 的结束都是这个形状） ----
  Check(RkgDispCalcDdcIctrl0(0x000FFA90u, 0x54u, 0xFFu, 0u) == 0x000FFA80u,
        "clearing the operation bits of 0x000FFA90 leaves slave 0x54 offset 0xff and fm_en 0");
  Check(RkgDispCalcDdcIctrl0(HOST_DDC_ICTRL0_BOARD, 0x50u, 0x7Fu, 0u) == 0x0007FA00u,
        "rewriting the board value with its own slave and offset and op 0 gives the board value back (no drift)");
}

// I2CM 的初始化与事务两层：SCL 计数、事务开头按"已初始化"标记、每笔字节按等到的状态。SCL 计数的期望取开发板实测
// （厂商驱动在两个口上写下的 0x0E0 = 0x085F085F，参考时钟 0x080 = 428571429 Hz）。字节状态按原值输入板上见过的三种：
// 只有完成位 0x1、NACK 0x4、超时 0，另加读请求位 0x2、完成位与 NACK 同时置位 0x5 与三位之外的高位。
void
TestDdcI2cmLayers (void)
{
  const uint32_t ResetFlush = RKG_DISP_DDC_ACT_RESET | RKG_DISP_DDC_ACT_FLUSH | RKG_DISP_DDC_ACT_RETRY;

  Check(RkgDispCalcDdcSclConfig(RKG_DISP_DDC_REFCLK_HZ, RKG_DISP_DDC_SCL_NS, RKG_DISP_DDC_SCL_NS) == 0x085F085Fu,
        "scl config at 428571429 Hz and 5000/5000 ns is the board value 0x085f085f (got 0x%08x)",
        RkgDispCalcDdcSclConfig(RKG_DISP_DDC_REFCLK_HZ, RKG_DISP_DDC_SCL_NS, RKG_DISP_DDC_SCL_NS));
  Check(RkgDispCalcDdcSclConfig(RKG_DISP_DDC_REFCLK_HZ, 1248u, 1248u) == 0x02170217u,
        "1248 ns gives 535 = 0x0217, the fast-mode count the vendor driver leaves in 0x0e4");
  Check(RkgDispCalcDdcSclConfig(RKG_DISP_DDC_REFCLK_HZ, 50000u, 5000u) == 0x53B5085Fu,
        "50000 ns high gives 21429 = 0x53b5 in [31:16], 5000 ns low 0x085f in [15:0]");
  Check(RkgDispCalcDdcSclConfig(0xFFFFFFFFu, 1000000u, 0u) == 0xFFFF0000u,
        "a count above 16 bits is clamped to 0xffff, a 0 ns low time gives 0");

  // 每口"已初始化"标记：0 = 要初始化（驱动加载、控制器配置、PHY 关断、DDC/CI 切回之后），初始化后置 1。
  Check(RkgDispCalcDdcStartActs(0u, 0u) == (RKG_DISP_DDC_ACT_INIT | RKG_DISP_DDC_ACT_FLUSH),
        "ready 0: init (soft reset, scl, fm_en clear) then one discarded read");
  Check(RkgDispCalcDdcStartActs(0u, 1u) == RKG_DISP_DDC_ACT_INIT,
        "ready 0 with HdmiTestMask bit11: init without the discarded read");
  Check(RkgDispCalcDdcStartActs(1u, 0u) == 0u && RkgDispCalcDdcStartActs(1u, 1u) == 0u,
        "ready 1: no soft reset at the start of a transaction");

  // 标记的置位与清除：按驱动的次序（事务开头按 StartActs 做初始化，做完按成败改标记；清除来自 PHY、控制器配置与
  // DDC/CI 切回）走一串事件，每一步核标记与下一次事务开头的动作。
  {
    uint32_t Ready = 0u;   // 驱动加载时为 0

    Check((RkgDispCalcDdcStartActs(Ready, 0u) & RKG_DISP_DDC_ACT_INIT) != 0u, "after load: the first transaction inits");
    Ready = RkgDispCalcDdcReadyNext(Ready, RKG_DISP_DDC_READY_EV_INIT_OK);
    Check(Ready == 1u && RkgDispCalcDdcStartActs(Ready, 0u) == 0u,
          "init without failure sets ready 1, the next transaction starts without a soft reset");
    Ready = RkgDispCalcDdcReadyNext(Ready, RKG_DISP_DDC_READY_EV_INVALIDATE);
    Check(Ready == 0u && (RkgDispCalcDdcStartActs(Ready, 0u) & RKG_DISP_DDC_ACT_INIT) != 0u,
          "phy pll/lane/off, controller config or ddc/ci switch-back clears it: the next transaction inits again");
    Ready = RkgDispCalcDdcReadyNext(Ready, RKG_DISP_DDC_READY_EV_INIT_FAIL);
    Check(Ready == 0u && (RkgDispCalcDdcStartActs(Ready, 0u) & RKG_DISP_DDC_ACT_INIT) != 0u,
          "an init with a refused or failed access leaves it 0: the next transaction inits again");
    Ready = RkgDispCalcDdcReadyNext(Ready, RKG_DISP_DDC_READY_EV_INIT_OK);
    Ready = RkgDispCalcDdcReadyNext(Ready, RKG_DISP_DDC_READY_EV_INVALIDATE);
    Ready = RkgDispCalcDdcReadyNext(Ready, RKG_DISP_DDC_READY_EV_INVALIDATE);
    Check(Ready == 0u, "two clears in a row stay 0");
    Check(RkgDispCalcDdcReadyNext(1u, 7u) == 1u && RkgDispCalcDdcReadyNext(0u, 7u) == 0u &&
              RkgDispCalcDdcReadyNext(5u, 7u) == 1u,
          "an unknown event keeps the flag (any non-zero counts as 1)");
    Check(RkgDispCalcDdcReadyNext(1u, RKG_DISP_DDC_READY_EV_INIT_OK) == 1u &&
              RkgDispCalcDdcReadyNext(1u, RKG_DISP_DDC_READY_EV_INIT_FAIL) == 0u,
          "init events do not depend on the old value");
  }

  // 只有超时与 NACK 之后才软复位。
  Check(RkgDispCalcDdcByteActs(RKG_DISP_DDC_STATUS_DONE, 0u) == RKG_DISP_DDC_ACT_TAKE,
        "status 0x1 (done): take the byte, no soft reset");
  Check(RkgDispCalcDdcByteActs(RKG_DISP_DDC_STATUS_READ_REQ, 0u) == RKG_DISP_DDC_ACT_TAKE,
        "status 0x2 (read request): the vendor irq handler ends the transfer on it too, no soft reset");
  Check(RkgDispCalcDdcByteActs(0u, 0u) == ResetFlush, "status 0 (timeout): soft reset, discard one read, retry");
  Check(RkgDispCalcDdcByteActs(RKG_DISP_DDC_STATUS_NACK, 0u) == (ResetFlush | RKG_DISP_DDC_ACT_DELAY),
        "status 0x4 (nack): soft reset, discard one read, wait 10 ms, retry");
  Check(RkgDispCalcDdcByteActs(RKG_DISP_DDC_STATUS_DONE | RKG_DISP_DDC_STATUS_NACK, 0u) ==
            (ResetFlush | RKG_DISP_DDC_ACT_DELAY),
        "status 0x5: nack wins over done");
  Check(RkgDispCalcDdcByteActs(0x100u, 0u) == ResetFlush,
        "bits outside the three i2cm bits count as no completion (timeout)");
  Check(RkgDispCalcDdcByteActs(0u, 1u) == (RKG_DISP_DDC_ACT_RESET | RKG_DISP_DDC_ACT_RETRY),
        "timeout with HdmiTestMask bit11: soft reset and retry without the discarded read");
  Check(RkgDispCalcHdmi0Access(0x0E0u, 1u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN,
        "0x0e0 (scl config) is not in the hdmi0 access list: port 0 keeps the firmware scl timing");

  // 等完成位的两段：2 ms 内忙等，之后睡眠轮询，满 20 ms 超时。开发板实测单字节读约 0.4 ms、EDID 128 字节 59～80 ms
  // （每字节 0.46～0.63 ms），都落在忙等段里。
  Check(RkgDispCalcDdcWaitStep(0u) == RKG_DISP_DDC_WAIT_SPIN, "0 us after the trigger: busy-wait 50 us");
  Check(RkgDispCalcDdcWaitStep(400u) == RKG_DISP_DDC_WAIT_SPIN && RkgDispCalcDdcWaitStep(630u) == RKG_DISP_DDC_WAIT_SPIN,
        "board byte times 400 us (scdc) and 630 us (slowest edid byte): still busy-waiting");
  Check(RkgDispCalcDdcWaitStep(RKG_DISP_DDC_SPIN_US - 1u) == RKG_DISP_DDC_WAIT_SPIN &&
            RkgDispCalcDdcWaitStep(RKG_DISP_DDC_SPIN_US) == RKG_DISP_DDC_WAIT_SLEEP,
        "the busy-wait ends at 2000 us, the sleep phase starts there");
  Check(RkgDispCalcDdcWaitStep(RKG_DISP_DDC_BYTE_TMO_US - 1u) == RKG_DISP_DDC_WAIT_SLEEP &&
            RkgDispCalcDdcWaitStep(RKG_DISP_DDC_BYTE_TMO_US) == RKG_DISP_DDC_WAIT_TIMEOUT,
        "20000 us is the byte timeout: sleep before it, timeout at it");
  Check(RkgDispCalcDdcWaitStep(0xFFFFFFFFu) == RKG_DISP_DDC_WAIT_TIMEOUT, "a clamped huge elapsed time is a timeout");
  Check(RKG_DISP_DDC_SPIN_US < RKG_DISP_DDC_BYTE_TMO_US && RKG_DISP_DDC_SPIN_US % RKG_DISP_DDC_POLL_US == 0u,
        "the busy-wait phase is shorter than the timeout and a whole number of 50 us polls");
}

// 第一个口的模式表要按板上真实收到的 EDID 核对（单测要使用真实输入）。
// Linkr 采集端（第一个口上的显示器，产品名 "Linkr 1080P60"，厂商 RDX，最高像素时钟 170 MHz；2 块 256 字节）。
// 开发板在 Linux 下读 /sys/class/drm/card0-HDMI-A-1/edid 得到，四次读数相同。
// edid-decode 对照（edid-decode-card0-HDMI-A-1.txt）：基础块 DTD1 = 1920x1080@60 148.5 MHz（首选）、DTD2 = 1280x720@60 74.25 MHz；
// CTA VDB {16(native), 34, 4, 62, 17, 2, 1}；CTA 的四个 DTD 依次是 1600x1200@30 81 MHz、1920x1080@30、1024x768@30、
// 1360x768@60 85.5 MHz（edid-decode 编号 DTD 3～6）。1600x1200@60 只在标准时序里，本解析器不收。
const uint8_t kEdidLinkr[256] = {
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

// 下面两份原样取自 test/edid_test.c 的 g_EdidLinkr（:39）与 g_EdidPixio（:63），只改数组名。
// SAMZHE 显示器 EDID（2 块 256 字节，最高像素时钟 600 MHz）：不是 Linkr。EDK2 开机时 HDMI0 未检测到，
// 从 HDMI1 读到这一份，串口日志逐字节照抄 [参考: edk2-rock5t/logs/uart-edk2-boot4-20261003.log:1001-1021]。
// edid_test.c 里沿用旧名 g_EdidLinkr。这里留作第一个口模式表的另一份真实输入。
const uint8_t kEdidSamzhe[256] = {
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

// Pixio PX27U Wave（丝印 HDMI 2 实测，3 块 384 字节；来源见文件头注释）。要点（edid-decode 对照，
// edid-decode-HDMI-A-2.txt）：DTD1 = 3840x2160@60 594 MHz（显示器
// 首选，超 297 MHz 被滤）；DTD2 = 1920x1080@60 148.5 MHz，H+ V-；CTA VDB{1,2,3,4,16(native),31,63,96,97,118}
// （没有 VIC 95 = 4K30）；CTA DTD3 = 2560x1440@60 241.7 MHz；DTD4 = 2560x1440@120 497.76 MHz（被滤）；
// 第 3 块是 DisplayID（tag 0x70），本解析器不读。
const uint8_t kEdidPixio[384] = {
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


// 两张模式表条数相同，且逐条是同一条时序（RkgDispCalcModeSame：像素时钟、有效宽高、总宽高）时返回 1。
static uint32_t
HostModeListSame (const RKG_DISP_EDID_MODE *A, uint32_t NA, const RKG_DISP_EDID_MODE *B, uint32_t NB)
{
  uint32_t I;

  if (NA != NB) {
    return 0u;
  }
  for (I = 0u; I < NA; I++) {
    if (RkgDispCalcModeSame(&A[I], &B[I]) == 0u) {
      return 0u;
    }
  }
  return 1u;
}

// 两张报告给系统的表条数相同，且逐条宽、高与有理数刷新率（像素时钟 / 总尺寸，RkgDispCalcRefreshSame 交叉相乘比较）
// 相同时返回 1。驱动报告给系统的刷新率与去重都按这一组值。
static uint32_t
HostModeKeysSame (const RKG_DISP_EDID_MODE *A, uint32_t NA, const RKG_DISP_EDID_MODE *B, uint32_t NB)
{
  uint32_t I;

  if (NA != NB) {
    return 0u;
  }
  for (I = 0u; I < NA; I++) {
    if (A[I].HDisplay != B[I].HDisplay || A[I].VDisplay != B[I].VDisplay ||
        RkgDispCalcRefreshSame(A[I].ClockKhz * 1000u, (uint32_t)A[I].HTotal * A[I].VTotal, B[I].ClockKhz * 1000u,
                               (uint32_t)B[I].HTotal * B[I].VTotal) == 0u) {
      return 0u;
    }
  }
  return 1u;
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 modes：第一个口的模式表
// =====================================================================================================================
// 期望的模式表 = EDID 解析结果 ∩ 有锁相环参数（与目标 1 同一条规则，不回落 1080p60），保持 EDID 解析顺序，
// 首选是 EDID 的首选。本组用旧解析入口（上限 297 000 kHz），按三份真实 EDID 的结果：
//   * Linkr（开发板上第一个口收到的那份）：解析出 11 条，11 条都进表；开发板上验过的四种模式（1080p60、720p60、
//     1360×768@60、1600×1200@30）都在表里，按宽高与刷新率挑得到：1080p60 与 720p60 来自基础块的 DTD（VIC 16、4），
//     1360×768@60 与 1600×1200@30 来自 CTA 扩展块的 DTD。
//   * SAMZHE（EDK2 从 HDMI1 读到的另一台显示器）：解析出 14 条，14 条都进表，首选 1080p60。
//   * Pixio PX27U Wave：解析出 8 条，8 条都进表。1920×1080 有 60、120、50 Hz 三种刷新率，去重后各报告一条。
// 另核两件事，都按 Linkr 的四档与板上的 VP2 时序读回：
//   * 每条模式报给系统的时序（RkgDispCalcSignalFromMode）：720p 报总 1650×750、74.25 MHz、60 Hz，1600×1200 报 30 Hz，
//     不再借固件的 2200×1125；1080p 与按读回算的固件时序完全相同。
//   * 第一次提交要不要重配（RkgDispCalcPort0KeepFw）：板上固件时序是 1080p60，要设 1080p60 就不写硬件、PHY0 不动，
//     停止设备时也不重走 PHY0；要设 720p 照常换模式。
//   * 沿用固件时序的那一次提交补不补写第一个口的位深结论行（RkgDispCalcPort0WireNote）与行里的取值。
void
TestPort0Modes (void)
{
  // 板上冷开机读回的 VP2 时序（开发板实测）：总 2200×1125、有效 1920×1080、逐行。
  static const uint32_t kHt = 0x0898002Cu;
  static const uint32_t kHact = 0x00C00840u;
  static const uint32_t kVt = 0x04650005u;
  static const uint32_t kVact = 0x00290461u;
  static const uint32_t kDspCtrl = 0x0000000Fu;
  // 开发板上第一个口换过的四种模式（宽、高、刷新率），开发板实测：1080p60、720p60、1360×768@60、1600×1200@30
  static const uint32_t kBoardModes[4][3] = {
    { 1920u, 1080u, 60u }, { 1280u, 720u, 60u }, { 1360u, 768u, 60u }, { 1600u, 1200u, 30u }
  };
  RKG_DISP_EDID_MODE  Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Out[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Full[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Rep[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Lk[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE  Only[2];
  RKG_DISP_EDID_MODE  Bad;
  RKG_DISP_EDID_INFO  Info;
  RKG_DISP_PHY_ROPLL  Cfg;
  uint8_t             Edid[256];
  uint32_t            PllOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t            Count = 0;
  uint32_t            N;
  uint32_t            NFull;
  uint32_t            NRep;
  uint32_t            NLk;
  uint32_t            Same;
  uint32_t            Idx;
  uint32_t            Got;
  uint32_t            Exact;
  uint32_t            Sum;
  uint32_t            Usable;
  uint32_t            i;
  uint32_t            W = 0;
  uint32_t            H = 0;
  uint32_t            Hz = 0;
  uint32_t            Same1080 = 0;
  uint32_t            Ht = 0;
  uint32_t            Vt = 0;
  uint32_t            FwHt = 0;
  uint32_t            FwVt = 0;
  uint32_t            Vs = 0;
  uint32_t            Hs = 0;
  uint32_t            Pr = 0;
  uint32_t            Il = 0;
  uint32_t            FwVs = 0;
  uint32_t            FwHs = 0;
  uint32_t            FwPr = 0;
  uint32_t            SnapClock;
  uint32_t            Touched;
  uint32_t            Keep;
  uint32_t            DcBits;
  uint32_t            DcRate;
  uint32_t            DcWhy;

  Section("DSP-HDMI-P0SW port0 modes");

  // ---- Linkr：开发板上第一个口收到的那份 EDID，11 条都进表；开发板上验过的四种模式都在表里 ------------------------
  Count = 0u;
  Check(EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count) ==
            RKG_DISP_EDID_OK && Count == 11u && strcmp(Info.MonitorName, "Linkr 1080P60") == 0,
        "linkr (board): the edid parses to 11 modes, monitor name \"Linkr 1080P60\" (got %u, \"%s\")", Count,
        Info.MonitorName);
  Usable = 0u;
  for (i = 0; i < Count; i++) {
    PllOk[i] = RkgDispHdptxRopllFromPixelClock(Modes[i].ClockKhz, &Cfg);
    if (PllOk[i] != 0u && Modes[i].HDisplay != 0u && Modes[i].VDisplay != 0u) {
      Usable++;
    }
  }
  Check(Usable == 11u, "linkr (board): all 11 modes have pll parameters (the driver logs 11 pll-usable; got %u)", Usable);
  NFull = RkgDispCalcPort0Table(Modes, PllOk, Count, NULL, Full, RKG_DISP_EDID_MAX_MODES);
  Same = (NFull == Count) ? 1u : 0u;
  for (i = 0u; i < NFull && i < Count; i++) {
    Same &= RkgDispCalcModeSame(&Full[i], &Modes[i]);
  }
  Check(Same == 1u && Full[0].Preferred == 1u && Full[0].HDisplay == 1920u,
        "linkr (board): the target 0 mode list holds all 11 parsed modes in edid order, the preferred 1080p60 first "
        "(got %u)", NFull);
  // 开发板上第一个口验过的四种模式按宽高与刷新率挑（与 Commit 同一个纯函数），挑出的四条依次放进 Lk[0..3]，
  // 下面的时序与第一次提交的核对照旧用它们。
  NLk = 0u;
  for (i = 0u; i < 4u; i++) {
    Idx = 0xFFFFFFFFu;
    Hz = 0u;
    Exact = 0u;
    Got = HostPick(Full, NFull, kBoardModes[i][0], kBoardModes[i][1], kBoardModes[i][2], &Idx, &Hz,
                               &Exact);
    Check(Got == 1u && Exact == 1u && Hz == kBoardModes[i][2],
          "linkr (board): %ux%u@%u is in the table and picked by size and refresh (index %u, %u hz)",
          kBoardModes[i][0], kBoardModes[i][1], kBoardModes[i][2], Idx, Hz);
    if (Got == 1u && Exact == 1u) {
      Lk[NLk++] = Full[Idx];
    }
  }
  Idx = 7u;
  Hz = 7u;
  Exact = 7u;
  Check(HostPick(Full, NFull, 3840u, 2160u, 60u, &Idx, &Hz, &Exact) == 0u && Idx == 7u && Hz == 7u &&
            Exact == 7u,
        "linkr (board): 3840x2160 is not in its table: 0, the outputs are not touched");
  Check(NLk == 4u, "linkr (board): the four modes verified on port 0 are all in the target 0 mode list (got %u)", NLk);
  Check(Lk[0].HDisplay == 1920u && Lk[0].VDisplay == 1080u && Lk[0].ClockKhz == 148500u && Lk[0].Vic == 16u &&
        Lk[0].HTotal == 2200u && Lk[0].VTotal == 1125u && Lk[0].Preferred == 1u,
        "linkr (board): [0] = 1920x1080@60, 148500 khz, vic 16, total 2200x1125, the edid preferred");
  Check(Lk[1].HDisplay == 1280u && Lk[1].VDisplay == 720u && Lk[1].ClockKhz == 74250u && Lk[1].Vic == 4u &&
        Lk[1].HTotal == 1650u && Lk[1].VTotal == 750u,
        "linkr (board): [1] = 1280x720@60, 74250 khz, vic 4, total 1650x750");
  Check(Lk[2].HDisplay == 1360u && Lk[2].VDisplay == 768u && Lk[2].ClockKhz == 85500u && Lk[2].HTotal == 1792u &&
        Lk[2].VTotal == 795u, "linkr (board): [2] = 1360x768@60, 85500 khz, total 1792x795 (cta dtd)");
  Check(Lk[3].HDisplay == 1600u && Lk[3].VDisplay == 1200u && Lk[3].ClockKhz == 81000u && Lk[3].HTotal == 2160u &&
        Lk[3].VTotal == 1250u, "linkr (board): [3] = 1600x1200@30, 81000 khz, total 2160x1250 (cta dtd)");
  Check(RkgDispHdptxRopllFromPixelClock(148500u, &Cfg) != 0u && Cfg.Mdiv == 123u && Cfg.Pdiv == 1u && Cfg.Refdiv == 1u &&
        Cfg.Sdiv == 3u && Cfg.SdmEn == 1u, "148500 khz -> mdiv 123 pdiv 1 refdiv 1 sdiv 3 sdm_en 1 (got %u %u %u %u %u)",
        Cfg.Mdiv, Cfg.Pdiv, Cfg.Refdiv, Cfg.Sdiv, Cfg.SdmEn);
  Check(RkgDispHdptxRopllFromPixelClock(74250u, &Cfg) != 0u && Cfg.Mdiv == 124u && Cfg.Pdiv == 1u && Cfg.Refdiv == 1u &&
        Cfg.Sdiv == 7u && Cfg.SdmEn == 1u, "74250 khz -> mdiv 124 pdiv 1 refdiv 1 sdiv 7 sdm_en 1 (got %u %u %u %u %u)",
        Cfg.Mdiv, Cfg.Pdiv, Cfg.Refdiv, Cfg.Sdiv, Cfg.SdmEn);

  // ---- 每条模式报给系统的时序：按模式本身，不借固件的 2200x1125 --------------------------------------------------
  Check(HostSignal(&Lk[1], &Ht, &Vt, &Vs, &Hs, &Pr) == 1u && Ht == 1650u && Vt == 750u && Vs == 60u &&
        Hs == 45000u && Pr == 74250000u, "720p: total 1650x750, 60 hz, hsync 45000 hz, pixel 74250000 hz (got %ux%u %u %u %u)",
        Ht, Vt, Vs, Hs, Pr);
  Check(HostSignal(&Lk[3], &Ht, &Vt, &Vs, &Hs, &Pr) == 1u && Ht == 2160u && Vt == 1250u && Vs == 30u &&
        Hs == 37500u && Pr == 81000000u,
        "1600x1200@30: total 2160x1250, 30 hz (not the 60 hz of the cea fallback), hsync 37500, pixel 81000000 (got %ux%u %u %u %u)",
        Ht, Vt, Vs, Hs, Pr);
  Check(HostSignal(&Lk[2], &Ht, &Vt, &Vs, &Hs, &Pr) == 1u && Ht == 1792u && Vt == 795u && Vs == 60u &&
        Hs == 47712u && Pr == 85500000u, "1360x768: total 1792x795, 60 hz, hsync 47712, pixel 85500000 (got %ux%u %u %u %u)",
        Ht, Vt, Vs, Hs, Pr);
  Check(RkgDispCalcSignalFromTiming(kHt, kHact, kVt, kVact, kDspCtrl, 0u, &FwHt, &FwVt, &W, &H, &FwVs, &FwHs, &FwPr,
                                    &Il) == 1u &&
            HostSignal(&Lk[0], &Ht, &Vt, &Vs, &Hs, &Pr) == 1u && Ht == FwHt && Vt == FwVt &&
            Vs == FwVs && Hs == FwHs && Pr == FwPr && W == 1920u && H == 1080u,
        "1080p60: the per-mode timing equals the board vp2 readback (total %ux%u, %u hz, hsync %u, pixel %u)", Ht, Vt, Vs,
        Hs, Pr);
  Bad = Lk[1];
  Bad.HTotal = Bad.HDisplay;                   // 总列数不大于有效列
  Ht = 7u;
  Vt = 7u;
  Check(HostSignal(&Bad, &Ht, &Vt, &Vs, &Hs, &Pr) == 0u && Ht == 7u && Vt == 7u &&
        HostSignal(NULL, &Ht, NULL, NULL, NULL, NULL) == 0u,
        "unusable mode (htotal = hdisplay) or null: 0, outputs not written");
  Bad = Lk[1];
  Bad.ClockKhz = 0u;
  Check(HostSignal(&Bad, NULL, NULL, NULL, NULL, NULL) == 0u,
        "clock 0: 0 (the caller reports the readback or cea timing as before)");

  // ---- 第一次提交与固件时序相同时不重配 ------------------------------------------------------------------------
  // 快照时钟按板上读回算（D37 核过与 PHY0 快照一致），Port0AppliedValid = 0、Port0PhyTouched = 0 是启动后的样子。
  SnapClock = RkgDispCalcPort0SnapClockKhz(1u, kHt, kHact, kVt, kVact, kDspCtrl, 0u);
  Check(SnapClock == 148500u && RkgDispCalcPort0KeepFw(&Lk[0], 0u, 0u, SnapClock, 1u, kHt, kHact, kVt, kVact, kDspCtrl) == 1u,
        "first commit 1080p60 on the board firmware timing (snapshot clock %u khz): same, no register written", SnapClock);
  Check(RkgDispCalcPort0KeepFw(&Lk[1], 0u, 0u, SnapClock, 1u, kHt, kHact, kVt, kVact, kDspCtrl) == 0u,
        "first commit 720p: different, the mode change runs");
  Check(RkgDispCalcPort0KeepFw(&Lk[0], 1u, 0u, SnapClock, 1u, kHt, kHact, kVt, kVact, kDspCtrl) == 0u &&
        RkgDispCalcPort0KeepFw(&Lk[0], 0u, 1u, SnapClock, 1u, kHt, kHact, kVt, kVact, kDspCtrl) == 0u,
        "already applied (compared with Port0Applied instead) or phy0 touched since the snapshot: 0");
  Check(RkgDispCalcPort0KeepFw(&Lk[0], 0u, 0u, 0u, 1u, kHt, kHact, kVt, kVact, kDspCtrl) == 0u &&
        RkgDispCalcPort0KeepFw(&Lk[0], 0u, 0u, SnapClock, 0u, kHt, kHact, kVt, kVact, kDspCtrl) == 0u &&
        RkgDispCalcPort0KeepFw(&Lk[0], 0u, 0u, SnapClock, 1u, 0u, 0u, 0u, 0u, 0u) == 0u &&
        RkgDispCalcPort0KeepFw(NULL, 0u, 0u, SnapClock, 1u, kHt, kHact, kVt, kVact, kDspCtrl) == 0u,
        "snapshot clock 0, timing not read, readback all zero or no mode: 0 (the mode change decides)");
  Check(RkgDispCalcPort0KeepFw(&Lk[0], 0u, 0u, SnapClock, 1u, kHt, kHact, kVt, kVact, kDspCtrl | 0x80u) == 0u &&
        RkgDispCalcPort0KeepFw(&Lk[0], 0u, 0u, 123750u, 1u, kHt, kHact, kVt, kVact, kDspCtrl) == 0u,
        "interlaced firmware timing, or the same geometry at another clock (123750 khz = 50 hz): 0");
  // 序列：启动后第一次提交 1080p 不写 → PHY0 不动 → 停止设备不重走；之后换 720p 时已有生效模式，与它比出不同。
  Touched = RkgDispCalcPort0PhyTouchedNext(0u, 0u, 0u);
  Check(Touched == 0u && RkgDispCalcSnapRestoreRelock(Touched) == 0u,
        "after the kept first commit: phy0 untouched, the stop write back does not re-run phy0");
  Check(RkgDispCalcPort0KeepFw(&Lk[1], 1u, Touched, SnapClock, 1u, kHt, kHact, kVt, kVact, kDspCtrl) == 0u &&
        RkgDispCalcModeSame(&Lk[1], &Lk[0]) == 0u && RkgDispCalcModeSame(&Lk[0], &Lk[0]) == 1u,
        "then 720p: applied 1080p differs from 720p, the mode change runs; 1080p again: same, nothing written");

  // ---- 沿用固件时序的那一次提交补写第一个口的位深结论行（RkgDispCalcPort0WireNote） -----------------------------
  // Linkr 接第一个口时，重启 GPU 设备后第一次提交 1080p60，与板上固件时序相同（开发板实测，读数同上），提交不经点亮：
  // 补写一行。行里的取值是 Linkr 1080p60 的位深结论（开发板实测，开关 SetTimings 为 0 时点亮写的那一行）：8 位，原因
  // "the monitor does not declare dc_30bit"，编码 0，字符率 148500 khz，码率 1485000 khz。换模式（720p）由点亮序列
  // 自己写，不补；已有生效模式（第二次提交）、显示器关着（线路不出图）都不补。
  Keep = RkgDispCalcPort0KeepFw(&Lk[0], 0u, 0u, SnapClock, 1u, kHt, kHact, kVt, kVact, kDspCtrl);
  DcBits = 0u;
  DcRate = 0u;
  DcWhy = RkgDispCalcDeepColor(1u, RKG_DISP_PORT0, &Info, (uint32_t)Lk[0].ClockKhz, &DcBits, &DcRate);
  Check(Keep == 1u && RkgDispCalcPort0WireNote(0u, Keep, 0u) == 1u && strcmp(Info.MonitorName, "Linkr 1080P60") == 0 &&
            DcWhy == RKG_DISP_DEEP_NO_SINK && DcBits == 8u &&
            strcmp(RkgDispCalcDeepColorWhyName(DcWhy), "the monitor does not declare dc_30bit") == 0 &&
            RkgDispCalcWireCharKhz((uint32_t)Lk[0].ClockKhz, DcBits, 0u) == 148500u && DcRate == 1485000u,
        "linkr on port 0, first commit kept on the firmware 1080p60: the wire depth line is written, 8 bit (%s), char "
        "%u khz, tmds %u khz", RkgDispCalcDeepColorWhyName(DcWhy),
        RkgDispCalcWireCharKhz((uint32_t)Lk[0].ClockKhz, DcBits, 0u), DcRate);
  Check(RkgDispCalcPort0WireNote(0u, RkgDispCalcPort0KeepFw(&Lk[1], 0u, 0u, SnapClock, 1u, kHt, kHact, kVt, kVact,
                                                            kDspCtrl), 0u) == 0u,
        "first commit 720p: the mode change lights the port and writes the line itself, no extra line");
  Check(RkgDispCalcPort0WireNote(1u, 1u, 0u) == 0u && RkgDispCalcPort0WireNote(0u, 1u, 1u) == 0u &&
            RkgDispCalcPort0WireNote(0u, 0u, 0u) == 0u,
        "already applied, the monitor powered off, or the firmware timing not kept: no line");

  // ---- SAMZHE（不是 Linkr）：15 条都进表（含 VIC 5 的 1080i60），首选 1080p60；没有 1360×768@60 与 1600×1200@30 ----
  Check(EdidParseDefault(kEdidSamzhe, sizeof(kEdidSamzhe), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count) ==
            RKG_DISP_EDID_OK && Count == 15u, "samzhe: the edid parses to 15 modes (got %u)", Count);
  for (i = 0; i < Count; i++) {
    PllOk[i] = RkgDispHdptxRopllFromPixelClock(Modes[i].ClockKhz, &Cfg);
  }
  N = RkgDispCalcPort0Table(Modes, PllOk, Count, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 15u, "samzhe: all 15 parsed modes have pll parameters and are in the table (got %u)", N);
  Check(Out[0].ClockKhz == 148500u && Out[0].HDisplay == 1920u && Out[0].VDisplay == 1080u && Out[0].Vic == 16u &&
        Out[0].Preferred == 1u, "samzhe: first = 1080p60 (148500 khz, vic 16, the edid preferred)");
  Idx = 0xFFFFFFFFu;
  Check(HostPick(Out, N, 1280u, 720u, 60u, &Idx, NULL, &Exact) == 1u && Exact == 1u &&
            Out[Idx].ClockKhz == 74250u && Out[Idx].Vic == 4u,
        "samzhe: 720p60 (74250 khz, vic 4) is in the table");
  Check(HostPick(Out, N, 1360u, 768u, 60u, NULL, NULL, NULL) == 0u &&
            HostPick(Out, N, 1600u, 1200u, 30u, NULL, NULL, NULL) == 0u,
        "samzhe: no 1360x768@60 or 1600x1200@30 in its dtds or vics, so they are not reported");

  // ---- Pixio 的真实 EDID：8 条都进表；1920×1080 的 60、120、50 Hz 去重后各报告一条 ----------------------------------
  Check(EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count) ==
            RKG_DISP_EDID_OK && Count == 8u, "pixio: the edid parses to 8 modes (got %u)", Count);
  for (i = 0; i < Count; i++) {
    PllOk[i] = RkgDispHdptxRopllFromPixelClock(Modes[i].ClockKhz, &Cfg);
  }
  N = RkgDispCalcPort0Table(Modes, PllOk, Count, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 8u, "pixio: all 8 parsed modes have pll parameters and are in the table (got %u)", N);
  Check(Out[0].ClockKhz == 148500u && Out[0].HDisplay == 1920u && Out[0].VDisplay == 1080u && Out[0].Vic == 0u &&
        Out[0].Preferred == 1u, "pixio: first = 1080p60 from the dtd (148500 khz, vic 0, preferred)");
  Check(HostPick(Out, N, 1280u, 720u, 60u, &Idx, NULL, &Exact) == 1u && Exact == 1u &&
            Out[Idx].ClockKhz == 74250u,
        "pixio: 720p60 (74250 khz) is in the table");
  NRep = RkgDispCalcPort1ReportModes(Out, N, Rep, RKG_DISP_EDID_MAX_MODES);
  for (i = 0; i < NRep; i++) {
    if (Rep[i].HDisplay == 1920u && Rep[i].VDisplay == 1080u) {
      Same1080++;
    }
  }
  Check(Same1080 == 3u && HostPick(Rep, NRep, 1920u, 1080u, 50u, NULL, NULL, &Exact) == 1u && Exact == 1u,
        "pixio: 1920x1080 is reported at 60, 120 and 50 hz, one entry each after dedup (got %u)", Same1080);

  // ---- 边界：单条模式、EDID 缺 DTD、锁相环全无参数、缓冲与最大条数 ----------------------------------------------
  Only[0] = Modes[0];                          // 宽高设为 640x480 的一条，锁相环有参数时与别的模式一样进表
  Only[0].HDisplay = 640u;
  Only[0].VDisplay = 480u;
  PllOk[0] = 1u;
  N = RkgDispCalcPort0Table(Only, PllOk, 1u, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 1u && Out[0].HDisplay == 640u && Out[0].VDisplay == 480u,
        "a single 640x480 mode with pll parameters: taken (no size list to intersect with)");
  PllOk[0] = 0u;
  Out[0] = Modes[1];
  Out[1] = Modes[1];
  N = RkgDispCalcPort0Table(Only, PllOk, 1u, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 0u && Out[0].HDisplay == Modes[1].HDisplay && Out[1].HDisplay == Modes[1].HDisplay,
        "the same mode without pll parameters: 0, Out is not written");

  // EDID 缺 DTD：把四个 DTD 槽清零并按 EDID 规则补校验和，基础块只剩标准时序，模式来自 CTA 扩展块；1080p60 与 720p60 仍在表里。
  memcpy(Edid, kEdidSamzhe, sizeof(Edid));
  for (i = 54u; i < 126u; i++) {
    Edid[i] = 0u;
  }
  Sum = 0u;
  for (i = 0u; i < 127u; i++) {
    Sum += Edid[i];
  }
  Edid[127] = (uint8_t)((256u - (Sum & 0xFFu)) & 0xFFu);
  Count = 0u;
  Check(EdidParseDefault(Edid, sizeof(Edid), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count) == RKG_DISP_EDID_OK,
        "samzhe without dtds: the edid still validates");
  Check(Count != 0u, "samzhe without dtds: the cta vic list still yields %u mode(s)", Count);
  for (i = 0; i < Count; i++) {
    PllOk[i] = RkgDispHdptxRopllFromPixelClock(Modes[i].ClockKhz, &Cfg);
  }
  N = RkgDispCalcPort0Table(Modes, PllOk, Count, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  Idx = 0xFFFFFFFFu;
  Got = HostPick(Out, N, 1920u, 1080u, 60u, &Idx, NULL, &Exact);
  Check(N == Count && Got == 1u && Exact == 1u && Out[Idx].ClockKhz == 148500u && Out[Idx].Vic == 16u &&
            HostPick(Out, N, 1280u, 720u, 60u, &Idx, NULL, &Exact) == 1u && Exact == 1u &&
            Out[Idx].ClockKhz == 74250u && Out[Idx].Vic == 4u,
        "samzhe without dtds: all %u modes are in the table, 1080p60 and 720p60 still there from vic 16 and vic 4", N);

  for (i = 0; i < Count; i++) {
    PllOk[i] = 0u;
  }
  Check(RkgDispCalcPort0Table(Modes, PllOk, Count, NULL, Out, RKG_DISP_EDID_MAX_MODES) == 0u,
        "no pll parameters at all: 0 (the caller keeps the firmware timing)");
  Check(RkgDispCalcPort0Table(Modes, NULL, Count, NULL, Out, RKG_DISP_EDID_MAX_MODES) == 0u &&
        RkgDispCalcPort0Table(NULL, PllOk, 2u, NULL, Out, RKG_DISP_EDID_MAX_MODES) == 0u,
        "null pll marks or null mode list with a non-zero count: 0");
  Check(RkgDispCalcPort0Table(Modes, PllOk, 0u, NULL, NULL, 8u) == 0u &&
        RkgDispCalcPort0Table(Modes, PllOk, 0u, NULL, Out, 0u) == 0u,
        "null output buffer or room for 0 modes: 0");
  N = RkgDispCalcPort0Table(Modes, PllOk, 0u, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 0u, "an empty mode list gives an empty table (no 1080p60 fallback here: target 0 keeps the takeover mode)");

  // 一次只放得下一条时只写首选，且仍是 1080p60。
  Count = 14u;
  Check(EdidParseDefault(kEdidSamzhe, sizeof(kEdidSamzhe), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count) ==
        RKG_DISP_EDID_OK, "samzhe: reparse for the room-for-one case");
  for (i = 0; i < Count; i++) {
    PllOk[i] = RkgDispHdptxRopllFromPixelClock(Modes[i].ClockKhz, &Cfg);
  }
  N = RkgDispCalcPort0Table(Modes, PllOk, Count, NULL, Out, 1u);
  Check(N == 1u && Out[0].HDisplay == 1920u && Out[0].VDisplay == 1080u,
        "room for one mode: only the preferred 1080p60 is written");
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 4k60：第一个口的模式表里的 3840×2160@60、首选取固件模式、换模式第 0 步的缓冲预判、端口 0 的 SCDC 吸收
// =====================================================================================================================
// 真实输入：
//   * 两份 EDID：kEdidPixio 与板上第一个口读到的 384 字节逐字节相同；
//     kEdidLinkr 的前 128 字节与板上第一个口读到的当前值相同，CEA 扩展块是更早的一份。
//   * 三组接管快照。Pixio 由固件点成 4K60：VP2 时序 0x11300058 / 0x01801080 / 0x08ca000a / 0x005208c2、DSP_CTRL 0xf，
//     ESMART2 窗口 3840x2160 行距 15360，快照时钟 594000 kHz，固件扫描地址 0xe5f20000。
//     Linkr 由固件点成 1080p60：0x0898002c / 0x00c00840 / 0x04650005 / 0x00290461，窗口 1920x1080 行距 7680，
//     0xe76e0000。没接显示器开机时固件点成 640x480 行距 2560，快照时钟核对失败记 0。
//   * 端口 0 没有吸收那一笔时读回的 SCDC 0x20 = 0x90（Pixio EDID 的末字节）。
// 回退开关 HdmiMaxPixelKhz 的缺省是 600000；297000 一档核开关压低时没有 4K60，表与目标 1 在同一开关下的表相同。
void
TestPort04k60 (void)
{
  // Pixio 4K60 固件快照
  static const uint32_t kPxHt = 0x11300058u;
  static const uint32_t kPxHact = 0x01801080u;
  static const uint32_t kPxVt = 0x08CA000Au;
  static const uint32_t kPxVact = 0x005208C2u;
  static const uint64_t kPxFwPa = 0xE5F20000ull;
  // Linkr 1080p60 固件快照
  static const uint32_t kLkHt = 0x0898002Cu;
  static const uint32_t kLkHact = 0x00C00840u;
  static const uint32_t kLkVt = 0x04650005u;
  static const uint32_t kLkVact = 0x00290461u;
  static const uint64_t kLkFwPa = 0xE76E0000ull;
  static const uint32_t kDspCtrl = 0x0000000Fu;
  RKG_DISP_EDID_MODE   Px[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Lk[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Out[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Ref[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Old[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Key;
  RKG_DISP_EDID_MODE   Vic97;
  RKG_DISP_EDID_MODE   FwPx;
  RKG_DISP_EDID_MODE   FwLk;
  RKG_DISP_EDID_MODE   Fake[2];
  RKG_DISP_EDID_INFO   Info;
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_PHY_ROPLL   Cfg;
  RKG_DISP_LINK_PLAN   Plan;
  uint32_t             PxOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t             LkOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t             NoPll[RKG_DISP_EDID_MAX_MODES];
  uint32_t             NPx = 0u;
  uint32_t             NLk = 0u;
  uint32_t             N;
  uint32_t             NRef;
  uint32_t             Idx = 0u;
  uint32_t             Exact = 0u;
  uint32_t             PxClock;
  uint32_t             LkClock;
  uint32_t             Ht = 0u;
  uint32_t             Vt = 0u;
  uint32_t             Vs = 0u;
  uint32_t             Hs = 0u;
  uint32_t             Pr = 0u;
  uint32_t             Steps;
  uint32_t             Streak = 0u;
  uint32_t             Same;
  uint32_t             Bad;
  uint32_t             i;
  uint64_t             Win4k;
  uint64_t             Win1080;
  uint64_t             Win720;
  uint64_t             Win640;
  const char          *Why = NULL;

  Section("DSP-HDMI-P0SW port0 4k60");

  // ---- 3840×2160@60 的时序：CTA VIC 97，开发板上两个口都出过的那一组 ----------------------------------------------
  Check(RkgDispEdidModeFromVic(97u, &Vic97) != 0 && Vic97.HDisplay == 3840u && Vic97.VDisplay == 2160u &&
            Vic97.ClockKhz == 594000u && Vic97.HTotal == 4400u && Vic97.VTotal == 2250u,
        "cta vic 97 = 3840x2160 594000 khz total 4400x2250 (the 4k60 timing both ports ran on the board)");
  Key = Vic97;
  Key.ClockKhz = 533250u;
  Key.HTotal = 4000u;
  Key.VTotal = 2222u;
  Check(RkgDispCalcModeSame(&Key, &Vic97) == 0u && HostModeHz(&Key) == 60u,
        "3840x2160@60 cvt-rb (533250 khz, total 4000x2222) is another timing with the same size and refresh");
  Check(RkgDispCalcModeSame(&Vic97, &Vic97) == 1u && RkgDispCalcModeSame(&Vic97, NULL) == 0u,
        "the same timing compares equal; a null mode compares unequal");

  // ---- 两份真实 EDID 按驱动的入口解析（上限 = 缺省开关 600000 与 PHY 上限，链路上限照这台显示器） --------------------
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Px, RKG_DISP_EDID_MAX_MODES, &NPx) ==
            RKG_DISP_EDID_OK && NPx != 0u && Info.LinkMaxKhz == 600000u,
        "pixio (board port 0 edid): parses to %u mode(s), link maximum %u khz", NPx, Info.LinkMaxKhz);
  for (i = 0u; i < NPx; i++) {
    PxOk[i] = RkgDispHdptxRopllFromPixelClock(Px[i].ClockKhz, &Cfg);
    NoPll[i] = 0u;
  }
  Check(RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Info, Lk, RKG_DISP_EDID_MAX_MODES, &NLk) ==
            RKG_DISP_EDID_OK && NLk != 0u && Info.LinkMaxKhz == 340000u,
        "linkr (board port 0 edid): parses to %u mode(s), link maximum %u khz", NLk, Info.LinkMaxKhz);
  for (i = 0u; i < NLk; i++) {
    LkOk[i] = RkgDispHdptxRopllFromPixelClock(Lk[i].ClockKhz, &Cfg);
  }
  Check(Px[0].HDisplay == 3840u && Px[0].VDisplay == 2160u && Px[0].ClockKhz == 594000u && Px[0].Preferred == 1u &&
            PxOk[0] != 0u && RkgDispCalcModeSame(&Px[0], &Vic97) == 1u,
        "pixio: edid mode 0 is its preferred 4k60 dtd, 594000 khz, the pll has parameters, same timing as vic 97");

  // ---- 两组板上快照拼出的固件模式 --------------------------------------------------------------------------------
  PxClock = RkgDispCalcPort0SnapClockKhz(1u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl, 0u);
  LkClock = RkgDispCalcPort0SnapClockKhz(1u, kLkHt, kLkHact, kLkVt, kLkVact, kDspCtrl, 0u);
  Check(PxClock == 594000u && LkClock == 148500u, "snapshot clocks from the board readback: pixio %u khz, linkr %u khz "
        "(the driver logged 594000 and 148500)", PxClock, LkClock);
  Check(RkgDispCalcPort0FwMode(PxClock, 1u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl, &FwPx) == 1u &&
            FwPx.HDisplay == 3840u && FwPx.VDisplay == 2160u && FwPx.HTotal == 4400u && FwPx.VTotal == 2250u &&
            FwPx.ClockKhz == 594000u && RkgDispCalcModeSame(&FwPx, &Px[0]) == 1u,
        "pixio firmware mode: 3840x2160 total 4400x2250 594000 khz, the same timing as the edid 4k60");
  Check(RkgDispCalcPort0FwMode(LkClock, 1u, kLkHt, kLkHact, kLkVt, kLkVact, kDspCtrl, &FwLk) == 1u &&
            FwLk.HDisplay == 1920u && FwLk.VDisplay == 1080u && FwLk.HTotal == 2200u && FwLk.VTotal == 1125u,
        "linkr firmware mode: 1920x1080 total 2200x1125");
  Key.ClockKhz = 7u;
  Check(RkgDispCalcPort0FwMode(0u, 1u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl, &Key) == 0u && Key.ClockKhz == 7u &&
            RkgDispCalcPort0FwMode(PxClock, 0u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl, &Key) == 0u &&
            RkgDispCalcPort0FwMode(PxClock, 1u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl | 0x80u, &Key) == 0u &&
            RkgDispCalcPort0FwMode(PxClock, 1u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl, NULL) == 0u,
        "no firmware mode for snapshot clock 0 (the 640x480 boot), no readback, interlaced, or a null output");
  Win4k = RkgDispCalcPort0WinPack(3840u, 2160u, 15360u);
  Win1080 = RkgDispCalcPort0WinPack(1920u, 1080u, 7680u);
  Win720 = RkgDispCalcPort0WinPack(1280u, 720u, 5120u);
  Win640 = RkgDispCalcPort0WinPack(640u, 480u, 2560u);

  // ---- Pixio 接第一个口、固件点成 4K60（板上那一次）：解析出的 12 条都进表，4K60 排第一，第一次提交不重配 ----------
  N = RkgDispCalcPort0Table(Px, PxOk, NPx, &FwPx, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 12u && N == NPx, "pixio on a 4k60 firmware port: all 12 parsed modes (got %u)", N);
  Check(HostModeListSame(Out, N, Px, NPx) == 1u && RkgDispCalcModeSame(&Out[0], &FwPx) == 1u,
        "pixio on a 4k60 firmware port: [0] 3840x2160 (the firmware mode, the preferred), the rest in edid order");
  Check(RkgDispCalcPort0KeepFw(&Out[0], 0u, 0u, PxClock, 1u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl) == 1u,
        "the first commit of 3840x2160 equals the firmware timing: recorded, no register written");
  Idx = 0u;
  Check(HostPick(Out, N, 1920u, 1080u, 60u, &Idx, NULL, NULL) == 1u &&
            RkgDispCalcPort0KeepFw(&Out[Idx], 0u, 0u, PxClock, 1u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl) == 0u,
        "a first commit of 1080p60 on that port is a real mode change (the 1080p60 entry is at index %u)", Idx);
  Check(HostSignal(&Out[0], &Ht, &Vt, &Vs, &Hs, &Pr) == 1u && Ht == 4400u && Vt == 2250u && Vs == 60u &&
            Hs == 135000u && Pr == 594000000u,
        "3840x2160 is reported as total 4400x2250, 60 hz, hsync 135000 hz, pixel 594000000 hz (got %ux%u %u %u %u)",
        Ht, Vt, Vs, Hs, Pr);
  // 不给固件模式：保持 EDID 解析顺序，首选是 EDID 的首选 4K60。
  N = RkgDispCalcPort0Table(Px, PxOk, NPx, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 12u && HostModeListSame(Out, N, Px, NPx) == 1u && Out[0].Preferred == 1u && Out[0].HDisplay == 3840u,
        "pixio, no firmware mode: the edid order, its preferred 3840x2160@60 first");
  // 报告给系统前按宽高与有理数刷新率（像素时钟 / 总尺寸）去重，与目标 1 同一个纯函数。
  NRef = RkgDispCalcPort1ReportModes(Out, N, Ref, RKG_DISP_EDID_MAX_MODES);
  Check(NRef == 10u, "pixio: 12 modes are reported as 10 after dedup (the 4k60 dtd and vic 97, the 1080p60 dtd and "
        "vic 16 merge; got %u)", NRef);

  // ---- Pixio 接在固件点成 1080p 的口上（例如换线后插上）：4K60 照样进表，切过去时第 6 步关图层等缓冲 ----------
  // 表不按固件帧缓冲的长度过滤，系统因此看得到 4K60；固件的 1080p60 在表里，挪到第一条。
  N = RkgDispCalcPort0Table(Px, PxOk, NPx, &FwLk, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 12u && RkgDispCalcModeSame(&Out[0], &FwLk) == 1u && Out[0].Vic == 0u && Out[1].HDisplay == 3840u &&
            Out[1].ClockKhz == 594000u,
        "pixio on a 1080p firmware port: the 1080p60 dtd moves first, 3840x2160@60 follows (got %u mode(s))", N);

  // ---- 回退开关与锁相环：任一条不满足 4K60 都不进表 ------------------------------------------------------------------
  Lim.MaxClockKhz = 593999u;
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Ref, RKG_DISP_EDID_MAX_MODES, &NRef) ==
        RKG_DISP_EDID_OK, "pixio reparsed with HdmiMaxPixelKhz 593999");
  for (i = 0u; i < NRef; i++) {
    LkOk[i] = RkgDispHdptxRopllFromPixelClock(Ref[i].ClockKhz, &Cfg);   // 借 LkOk 存这一份的标记，下面重算 Linkr 的
  }
  N = RkgDispCalcPort0Table(Ref, LkOk, NRef, &FwPx, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 9u && HostPick(Out, N, 3840u, 2160u, 0u, NULL, NULL, NULL) == 0u && Out[0].HDisplay == 1920u &&
            Out[0].Preferred == 1u,
        "HdmiMaxPixelKhz 593999: no 3840x2160 even on a 4k60 firmware port, edid order with 1080p60 first (got %u)", N);
  Lim.MaxClockKhz = 297000u;
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Info, Ref, RKG_DISP_EDID_MAX_MODES, &NRef) ==
        RKG_DISP_EDID_OK, "pixio reparsed with HdmiMaxPixelKhz 297000");
  for (i = 0u; i < NRef; i++) {
    LkOk[i] = RkgDispHdptxRopllFromPixelClock(Ref[i].ClockKhz, &Cfg);
  }
  N = RkgDispCalcPort0Table(Ref, LkOk, NRef, &FwPx, Out, RKG_DISP_EDID_MAX_MODES);
  NRef = RkgDispCalcPort1Modes(Ref, LkOk, NRef, NULL, Old, RKG_DISP_EDID_MAX_MODES);
  Same = HostModeListSame(Out, N, Old, NRef);
  Check(Same == 1u && N == 8u && HostPick(Out, N, 3840u, 2160u, 0u, NULL, NULL, NULL) == 0u,
        "HdmiMaxPixelKhz 297000: no 3840x2160, the table equals target 1's table at the same switch (%u modes)", N);
  Lim.MaxClockKhz = 600000u;
  N = RkgDispCalcPort0Table(Px, NoPll, NPx, &FwPx, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 0u, "no pll parameters at all: an empty table (target 0 keeps the takeover mode)");
  for (i = 0u; i < NPx; i++) {
    NoPll[i] = (Px[i].ClockKhz == 594000u) ? 0u : PxOk[i];
  }
  N = RkgDispCalcPort0Table(Px, NoPll, NPx, &FwPx, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 9u && HostPick(Out, N, 3840u, 2160u, 0u, NULL, NULL, NULL) == 0u && Out[0].HDisplay == 2560u &&
            HostModeHz(&Out[0]) == 120u,
        "no pll parameters for 594000 khz only: no 3840x2160, the firmware 4k60 is not in the table, edid order with "
        "2560x1440@120 first (got %u)", N);
  // 3840x2160@60 的 CVT-RB（533250 kHz、总 4000x2222）：锁相环有参数时与别的 EDID 模式一样进表。
  Fake[0] = Px[0];
  Fake[0].ClockKhz = 533250u;
  Fake[0].HTotal = 4000u;
  Fake[0].VTotal = 2222u;
  Fake[1] = Px[0];
  NoPll[0] = 1u;
  NoPll[1] = 1u;
  N = RkgDispCalcPort0Table(Fake, NoPll, 1u, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 1u && Out[0].ClockKhz == 533250u,
        "3840x2160@60 cvt-rb (533250 khz, total 4000x2222) with pll parameters: taken like any edid mode");
  N = RkgDispCalcPort0Table(Fake, NoPll, 2u, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  NRef = RkgDispCalcPort1ReportModes(Out, N, Ref, RKG_DISP_EDID_MAX_MODES);
  Check(N == 2u && Out[0].ClockKhz == 533250u && Out[1].ClockKhz == 594000u && NRef == 2u && Ref[0].ClockKhz == 533250u &&
            Ref[1].ClockKhz == 594000u,
        "cvt-rb first, vic 97 timing second: both in the table in edid order and both reported (533250000/8888000 and "
        "594000000/9900000 are different refresh rates, the report dedups by the rational refresh)");
  N = RkgDispCalcPort0Table(Px, PxOk, NPx, &FwLk, Out, 2u);
  Check(N == 2u && RkgDispCalcModeSame(&Out[0], &Px[0]) == 1u && RkgDispCalcModeSame(&Out[1], &Px[1]) == 1u,
        "room for 2: the first two edid modes; the 1080p firmware mode beyond the room cannot move first");
  Check(RkgDispCalcPort0Table(Px, PxOk, NPx, &FwPx, NULL, RKG_DISP_EDID_MAX_MODES) == 0u &&
            RkgDispCalcPort0Table(Px, PxOk, NPx, &FwPx, Out, 0u) == 0u &&
            RkgDispCalcPort0Table(Px, NULL, NPx, &FwPx, Out, RKG_DISP_EDID_MAX_MODES) == 0u &&
            RkgDispCalcPort0Table(NULL, PxOk, NPx, &FwPx, Out, RKG_DISP_EDID_MAX_MODES) == 0u &&
            RkgDispCalcPort0Table(Px, PxOk, 0u, &FwPx, Out, RKG_DISP_EDID_MAX_MODES) == 0u,
        "null output, room for 0, null marks or modes with a count, or an empty edid list: 0");

  // ---- Linkr 接第一个口（平时的接法）：表与目标 1 的表逐条相同（11 条），首选 1080p60 就是固件模式 ---------------------
  for (i = 0u; i < NLk; i++) {
    LkOk[i] = RkgDispHdptxRopllFromPixelClock(Lk[i].ClockKhz, &Cfg);
  }
  N = RkgDispCalcPort0Table(Lk, LkOk, NLk, &FwLk, Out, RKG_DISP_EDID_MAX_MODES);
  NRef = RkgDispCalcPort1Modes(Lk, LkOk, NLk, NULL, Ref, RKG_DISP_EDID_MAX_MODES);
  Same = HostModeListSame(Out, N, Ref, NRef) & ((N == 11u) ? 1u : 0u);
  for (i = 0u; i < N && i < NRef; i++) {
    Same &= (Out[i].Vic == Ref[i].Vic) ? 1u : 0u;
  }
  Check(Same == 1u, "linkr on its 1080p firmware port: the same 11 modes in the same order as target 1 lists them, "
        "none left out");
  Check(RkgDispCalcModeSame(&Out[0], &FwLk) == 1u &&
            RkgDispCalcPort0KeepFw(&Out[0], 0u, 0u, LkClock, 1u, kLkHt, kLkHact, kLkVt, kLkVact, kDspCtrl) == 1u,
        "linkr: the first entry is the firmware 1080p60, the first commit keeps it (no register written, as before)");
  N = RkgDispCalcPort0Table(Lk, LkOk, NLk, &FwPx, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 11u && Out[0].HDisplay == 1920u,
        "linkr with a firmware mode that is not in its table: the order is not changed, 1080p60 first");
  // 没接显示器开机（固件点 640x480，快照时钟 0）之后再接上 Linkr：11 条照样进表，首选仍是 1080p60。
  // 表不按固件帧缓冲的长度过滤，系统因此看得到 1080p60，第一个口不必重启开发板。
  N = RkgDispCalcPort0Table(Lk, LkOk, NLk, NULL, Out, RKG_DISP_EDID_MAX_MODES);
  Check(N == 11u && Out[0].HDisplay == 1920u && Out[0].ClockKhz == 148500u &&
            HostPick(Out, N, 1280u, 720u, 60u, NULL, NULL, &Exact) == 1u && Exact == 1u &&
            HostPick(Out, N, 1360u, 768u, 60u, NULL, NULL, &Exact) == 1u && Exact == 1u &&
            HostPick(Out, N, 1600u, 1200u, 30u, NULL, NULL, &Exact) == 1u && Exact == 1u,
        "linkr after a 640x480 firmware boot: the same 11 modes, 1080p60 first, 720p60, 1360x768@60 and "
        "1600x1200@30 among them (got %u mode(s))", N);

  // ---- 换模式第 0 步的放行条件与第 6 步的三条去向 ------------------------------------------
  // 第 0 步只拒"新窗口没有几何"：其余情形第 6 步都有路可走（写一个地址，或关图层等够长的缓冲）。
  Why = NULL;
  Check(RkgDispCalcPort0LayerFits(Win4k, &Why) == 1u && Why == NULL && RkgDispCalcPort0LayerFits(Win1080, NULL) == 1u &&
            RkgDispCalcPort0LayerFits(Win640, NULL) == 1u,
        "step 0 passes for every window with geometry (4k60, 1080p, 640x480)");
  Why = NULL;
  Check(RkgDispCalcPort0LayerFits(0u, &Why) == 0u && Why != NULL &&
            strcmp(Why, "the new port 0 window has no geometry") == 0 && RkgDispCalcPort0LayerFits(0u, NULL) == 0u,
        "a new window without geometry: refused at step 0 (\"%s\")", (Why != NULL) ? Why : "");

  // 没接显示器开机（固件 640x480、行距 2560，快照时钟核对失败记 0），
  // 之后接上 Linkr、系统要提交 1080p60：第 0 步先按"没有快照时钟"拒；快照时钟可用时第 6 步只关窗口、记描述。
  {
    uint32_t NoClockCount = 0u;

    Check(RkgDispCalcPort0NoClock(0u, &NoClockCount) != 0u && NoClockCount == 1u &&
              RkgDispCalcPort0NoClock(25175u, &NoClockCount) == 0u,
          "640x480 boot: with the board's snapshot clock 0 the step 0 refusal is the no-clock one first; with a 25175 khz "
          "snapshot clock that refusal is gone and step 6 closes the window and records the description");
  }

  // 换 4K60 失败写回之后窗口回到 4K：1080p 缓冲装不下 4K 窗口，固件帧缓冲（4K60 固件口上 33 MB）装得下，不越界。
  Check(RkgDispCalcPort0ScanPick(3840u, 2160u, 15360u, 7680ull * 1080u, 7680u, NULL) == RKG_DISP_P0SCAN_FW &&
            RkgDispCalcPort0ScanPick(3840u, 2160u, 15360u, 15360ull * 2160u, 15360u, NULL) == RKG_DISP_P0SCAN_BUF,
        "4k window: a 1080p buffer goes to the firmware framebuffer (33 MB on a 4k60 firmware port), a 4k buffer is scanned");
  // 长度按分配记录算：行距对齐到 7936 的线性分配，窗口行距 7936（1920×1080）时 7936 × 1080 够窗口；按提交模式（行距
  // 7680）算就不够。AFBC 1920×1080 的整面长度 8486400 同样按分配算，够行距 7680 的窗口。
  Check(RkgDispCalcPort0ScanPick(1920u, 1080u, 7936u, 7936ull * 1080u, 7936u, NULL) == RKG_DISP_P0SCAN_BUF &&
            RkgDispCalcPort0ScanPick(1920u, 1080u, 7936u, 7680ull * 1080u, 7680u, NULL) == RKG_DISP_P0SCAN_FW &&
            RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, RkgDispCalcAfbcTotal(1920u, 1080u), 7680u, NULL) ==
                RKG_DISP_P0SCAN_BUF,
        "port 0 scan pick by the allocation record: a 7936-pitch buffer covers its window (scanned), the commit mode "
        "pitch 7680 would wrongly pick the firmware framebuffer; the 1920x1080 afbc total covers a 7680-pitch window");

  // ---- 软复位之后丢弃一笔：两个口、所有从机同一规则；只有初始化与出错软复位之后才有这一笔 ------------------------------
  Check(RkgDispCalcDdcStartActs(0u, 0u) == (RKG_DISP_DDC_ACT_INIT | RKG_DISP_DDC_ACT_FLUSH) &&
            RkgDispCalcDdcStartActs(1u, 0u) == 0u,
        "a port that still needs the i2cm init does init + one discarded read; an initialised port starts directly");
  // 吸收那一笔访问的偏移都在 hdmi0 的白名单里：0xF4 读改写、0x3028 写、0x3020 读、诊断时 0x10C 读。
  Check(RkgDispCalcHdmi0Access(0x0F4u, 0u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x0F4u, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x3028u, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x3020u, 0u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x10Cu, 0u) == RKG_DISP_HDMI0_ACCESS_OK,
        "the absorbing read on port 0 uses only white-listed hdmi0 offsets (0xf4 r/w, 0x3028 w, 0x3020 r, 0x10c r)");
  // Linkr：快照 148500 kHz → 状态"关"；四档的链路计划都不扰码、这台显示器不声明 SCDC → 每次换模式零写入，守护整拍跳过，
  // 端口 0 一次 SCDC 事务都没有，吸收那一笔也不会出现。
  Bad = 0u;
  for (i = 0u; i < 4u; i++) {
    if (RkgDispCalcLinkPlan(Ref[i].ClockKhz, 8u, 1u, 340000u, 0u, 600000u, &Plan) != RKG_DISP_LINK_PLAN_OK ||
        Plan.Scramble != 0u ||
        RkgDispCalcLinkSteps(RkgDispCalcLinkStateFromSnapClock(LkClock), Plan.Scramble, 0u, 1u) !=
            RKG_DISP_LINK_STEP_NONE) {
      Bad++;
    }
  }
  Check(Bad == 0u && RkgDispCalcScdcWatchStep(RkgDispCalcLinkStateFromSnapClock(LkClock), 1u, 0u, RKG_DISP_WATCH_NO_READ,
                                              0u, 0u, &Streak) == RKG_DISP_WATCH_SKIP,
        "linkr on port 0: state off, all 4 modes need no scrambling, zero writes and the watch skips: no scdc "
        "transaction, so no absorbing read either");
  // Pixio：快照 594000 kHz → 状态"开"。切 1080p（板上那一次）要关扰码并清显示器的 0x20：有 SCDC 事务，要吸收。
  // 板上没吸收时读回 0x90，按规范它不合法（保留位不是 0）。
  Check(RkgDispCalcLinkStateFromSnapClock(PxClock) == RKG_DISP_LINK_STATE_ON &&
            RkgDispCalcLinkPlan(148500u, 8u, 1u, 600000u, 1u, 600000u, &Plan) == RKG_DISP_LINK_PLAN_OK &&
            Plan.Scramble == 0u,
        "pixio 4k60 firmware: state on; the 1080p60 plan does not scramble");
  Steps = RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_ON, 0u, 1u, 1u);
  Check(Steps == (RKG_DISP_LINK_STEP_SCRAMB_OFF | RKG_DISP_LINK_STEP_SCDC_CLEAR) &&
            RkgDispCalcDdcStartActs(0u, 0u) == (RKG_DISP_DDC_ACT_INIT | RKG_DISP_DDC_ACT_FLUSH) &&
            RkgDispCalcScdcByteValid(RKG_DISP_SCDC_TMDS_CONFIG, 0x90u) == 0u,
        "pixio 4k60 -> 1080p: scrambler off and clear the sink 0x20 (steps 0x%x), the scdc read after the init discards one read first; "
        "the board read 0x90 without it, which is not a valid 0x20 value", Steps);
  Check(RkgDispCalcLinkPlan(594000u, 8u, 1u, 600000u, 1u, 600000u, &Plan) == RKG_DISP_LINK_PLAN_OK &&
            Plan.Scramble == 1u && Plan.Lane140 == 1u &&
            (RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_OFF, 1u, 1u, 1u) & RKG_DISP_LINK_STEP_SCDC_SET) != 0u &&
            RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Streak) ==
                RKG_DISP_WATCH_READ,
        "pixio 1080p -> 4k60: scrambling and 1/40, the sink 0x20 is written; at 4k60 the watch reads every second: "
        "both are scdc transactions on port 0 and absorb first");
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 wait timing：进"在等"、打开图层、2 秒告警三处取差值的纯函数
// =====================================================================================================================
// 开发板实测：换模式进"在等"时蓝屏 0x3b，KeQueryInterruptTimePrecise 的参数是输出指针，三处都传了 NULL。
// 修法是把"取时间"留在驱动里（GpuNow100ns 传一个有效的局部变量），差值统一由这里的纯函数算，单测钉住这三个时刻。
void
TestPort0WaitTiming (void)
{
  const uint64_t T0 = 987654321ull * 10000ull;   // 随便一个"进在等"的时刻（100 ns 单位，整毫秒）
  const uint64_t Ms = 10000ull;                  // 1 ms 的 100 ns 数
  uint64_t       Age;

  Section("DSP-HDMI-P0SW port0 wait timing");

  // 1. "在等"开始：进"在等"记下的时刻 T0，紧接着取差值 = 0 ms。
  Check(RkgDispCalcQpcAgeMs(T0, T0) == 0u, "the moment the wait starts: the age of the timestamp just taken is 0 ms");

  // 2. 打开图层：等到够长缓冲的那一次翻页，WaitQpc 到 Now 的差值就是日志里那个毫秒数（例：T0 + 120 ms → 120）。
  Check(RkgDispCalcQpcAgeMs(T0, T0 + 120u * Ms) == 120u && RkgDispCalcQpcAgeMs(T0, T0 + 1u * Ms) == 1u &&
            RkgDispCalcQpcAgeMs(T0, T0 + 9999ull) == 0u,
        "the flip that opens the layer: 120 ms later the age is 120 (1 ms is 1; below one millisecond is 0)");

  // 3. 超过 2 秒写一行 W：阈值两侧各一格，断言里用常量 RKG_DISP_P0WAIT_WARN_MS，不写字面量 2000。
  Check(RkgDispCalcQpcAgeMs(T0, T0 + (uint64_t)(RKG_DISP_P0WAIT_WARN_MS - 1u) * Ms) ==
            (uint64_t)(RKG_DISP_P0WAIT_WARN_MS - 1u),
        "%u ms: one millisecond short of the %u ms threshold, the age is exactly that", RKG_DISP_P0WAIT_WARN_MS - 1u,
        RKG_DISP_P0WAIT_WARN_MS);
  Check(RkgDispCalcQpcAgeMs(T0, T0 + (uint64_t)RKG_DISP_P0WAIT_WARN_MS * Ms) == (uint64_t)RKG_DISP_P0WAIT_WARN_MS,
        "%u ms: exactly at the threshold, the age is exactly that", RKG_DISP_P0WAIT_WARN_MS);
  Check(RkgDispCalcQpcAgeMs(T0, T0 + (uint64_t)(RKG_DISP_P0WAIT_WARN_MS + 1u) * Ms) ==
            (uint64_t)(RKG_DISP_P0WAIT_WARN_MS + 1u),
        "%u ms: one millisecond past the threshold, the age is exactly that", RKG_DISP_P0WAIT_WARN_MS + 1u);

  // 3b. 写不写那一行 W 的判定（RkgDispCalcPort0WaitWarn）：驱动里只剩一行调用，所以比较本身要在这里钉住。
  // 阈值是"到了就写"（>=），不是">"——差一格就是第一个口停在背景色却没有任何日志。
  Check(RkgDispCalcPort0WaitWarn(0u, RKG_DISP_P0WAIT_WARN_MS) == 0u &&
            RkgDispCalcPort0WaitWarn((uint64_t)(RKG_DISP_P0WAIT_WARN_MS - 1u), RKG_DISP_P0WAIT_WARN_MS) == 0u,
        "no watch line before the threshold (0 ms and %u ms)", RKG_DISP_P0WAIT_WARN_MS - 1u);
  Check(RkgDispCalcPort0WaitWarn((uint64_t)RKG_DISP_P0WAIT_WARN_MS, RKG_DISP_P0WAIT_WARN_MS) == 1u &&
            RkgDispCalcPort0WaitWarn((uint64_t)(RKG_DISP_P0WAIT_WARN_MS + 1u), RKG_DISP_P0WAIT_WARN_MS) == 1u,
        "the watch line is written at %u ms and one millisecond past it (the comparison is >=, not >)",
        RKG_DISP_P0WAIT_WARN_MS);
  // 阈值是参数，不是写死在函数里的 2000：同一个毫秒数换个阈值，结论要跟着变（否则这个函数测不出"忽略 WarnMs"那种错）。
  Check(RkgDispCalcPort0WaitWarn(600u, 500u) == 1u && RkgDispCalcPort0WaitWarn(499u, 500u) == 0u &&
            RkgDispCalcPort0WaitWarn((uint64_t)RKG_DISP_P0WAIT_WARN_MS, 4000u) == 0u,
        "the threshold is the argument, not 2000 baked in: at 500 ms 600 is due and 499 is not, "
        "and 2000 ms is not yet due when the threshold is 4000");

  // 4. 边界：没进过"在等"（Then = 0）与时钟倒退（Now 早于 Then）都回 0，不是别的哨兵值。
  Age = RkgDispCalcQpcAgeMs(0u, T0 + 120u * Ms);
  Check(Age == 0u, "no wait was ever started (then = 0): 0 ms, not a sentinel (got %llu)", (unsigned long long)Age);
  Check(RkgDispCalcQpcAgeMs(T0, T0 - 1u) == 0u && RkgDispCalcQpcAgeMs(T0, 0u) == 0u,
        "the clock went backwards (now before then, or now = 0): 0 ms");
}

// =====================================================================================================================
// port0 wait while the source is hidden：源不可见、没有翻页来过的那段不算"2 秒没写成"
// =====================================================================================================================
// 开发板实测：开关 DispTestCommitFail = 1，
// 第一个口提交前 1920x1080，提交在第 4 步失败、按快照写回、按六步换回 1920x1080；第 6 步在 5135.442237 记下描述
// （1920x1080 pitch 7680，提交 #2）。提交回 0xc01e0306，目标 0 报 0xD，系统让源 1 一直不可见（5134.725300 起），
// 模拟拔插、重新提交之后第一笔翻页在 5142.094127 把它写成（desktop window 6），5142.094224 源 1 才重新可见。改前的
// 守护按记下的时刻计时，在 5137.444090 写了 "not written after 2001 ms; ... no flip arrived"，切片的 notwritten 判 FAIL。
// 下面的 P0WaitTick 照 dispout_flip.c 的 RkgDispFlipPort0Watch 一拍的做法（判定只调被测的纯函数）。
#define P0W_US(Us) ((uint64_t)(Us) * 10ull)    // 微秒 → 100 ns
#define P0W_VSYNC_US 16667u                    // 1920x1080@60 的一帧

typedef struct _P0W_STATE {
  uint64_t Qpc;      // Port0WantQpc
  uint32_t Why;      // Port0WantWhy
  uint32_t Warned;   // Port0WantWarn
  uint64_t WarnAt;   // 写那一行 W 的时刻（100 ns）
  uint64_t WarnMs;   // 那一行写出的毫秒数
} P0W_STATE;

static void
P0WaitTick (P0W_STATE *S, uint32_t Hidden, uint64_t Now)
{
  uint64_t Ms;
  uint32_t Plan;

  if (S->Warned != 0u) {
    return;
  }
  Ms = RkgDispCalcQpcAgeMs(S->Qpc, Now);
  Plan = RkgDispCalcPort0WaitPlan(Hidden, S->Why, Ms, RKG_DISP_P0WAIT_WARN_MS);
  if (Plan == RKG_DISP_P0WAIT_PAUSE) {
    S->Qpc = Now;
  } else if (Plan == RKG_DISP_P0WAIT_WARN) {
    S->Warned = 1u;
    S->WarnAt = Now;
    S->WarnMs = Ms;
  }
}

void
TestPort0WaitHidden (void)
{
  const uint64_t Arm = P0W_US(5135442237ull);       // 第 6 步记下描述
  const uint64_t OldWarn = P0W_US(5137444090ull);   // 改前那一行 W
  const uint64_t Written = P0W_US(5142094127ull);   // 第一笔翻页写成
  const uint64_t Visible = P0W_US(5142094224ull);   // 源 1 重新可见
  P0W_STATE      S;
  uint64_t       T;
  uint32_t       Ticks = 0u;

  Section("port0 wait while the source is hidden");

  // 1. 纯函数的表：源不可见且没有翻页来过时不论多久都是 PAUSE；可见，或有翻页来过而没写成（Why 非 OK）时照阈值判。
  Check(RkgDispCalcPort0WaitPlan(1u, RKG_DISP_DESKFLIP_R_OK, 0u, RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_P0WAIT_PAUSE &&
            RkgDispCalcPort0WaitPlan(1u, RKG_DISP_DESKFLIP_R_OK, 2001u, RKG_DISP_P0WAIT_WARN_MS) ==
                RKG_DISP_P0WAIT_PAUSE &&
            RkgDispCalcPort0WaitPlan(1u, RKG_DISP_DESKFLIP_R_OK, 6652u, RKG_DISP_P0WAIT_WARN_MS) ==
                RKG_DISP_P0WAIT_PAUSE,
        "hidden source, no flip yet: pause at 0, 2001 (the board line) and 6652 ms (arm to the first flip)");
  Check(RkgDispCalcPort0WaitPlan(0u, RKG_DISP_DESKFLIP_R_OK, (uint64_t)(RKG_DISP_P0WAIT_WARN_MS - 1u),
                                 RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_P0WAIT_COUNT &&
            RkgDispCalcPort0WaitPlan(0u, RKG_DISP_DESKFLIP_R_OK, (uint64_t)RKG_DISP_P0WAIT_WARN_MS,
                                     RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_P0WAIT_WARN,
        "visible source, no flip: count below %u ms, warn at it (unchanged)", RKG_DISP_P0WAIT_WARN_MS);
  Check(RkgDispCalcPort0WaitPlan(1u, RKG_DISP_DESKFLIP_R_ESMART, (uint64_t)(RKG_DISP_P0WAIT_WARN_MS - 1u),
                                 RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_P0WAIT_COUNT &&
            RkgDispCalcPort0WaitPlan(1u, RKG_DISP_DESKFLIP_R_ESMART, (uint64_t)RKG_DISP_P0WAIT_WARN_MS,
                                     RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_P0WAIT_WARN &&
            RkgDispCalcPort0WaitPlan(0u, RKG_DISP_DESKFLIP_R_SIZE, (uint64_t)RKG_DISP_P0WAIT_WARN_MS,
                                     RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_P0WAIT_WARN,
        "a flip came and skipped the description (afbc on esmart2, or a size mismatch): counted even while hidden");

  // 2. 开发板这一次：改前的判法在 5137.444090 到了 2001 ms 要写；现在那一拍源不可见、没有翻页来过，是 PAUSE。
  Check(RkgDispCalcQpcAgeMs(Arm, OldWarn) == 2001u &&
            RkgDispCalcPort0WaitWarn(RkgDispCalcQpcAgeMs(Arm, OldWarn), RKG_DISP_P0WAIT_WARN_MS) == 1u &&
            RkgDispCalcPort0WaitPlan(1u, RKG_DISP_DESKFLIP_R_OK, RkgDispCalcQpcAgeMs(Arm, OldWarn),
                                     RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_P0WAIT_PAUSE,
        "board 30.0.1207.724: the age at 5137.444090 is 2001 ms (the line the board wrote), now a pause");

  // 3. 逐帧回放开发板这一段：从记下描述到第一笔翻页写成，源 1 一直不可见，一行 W 都不写。
  memset(&S, 0, sizeof(S));
  S.Qpc = Arm;
  S.Why = RKG_DISP_DESKFLIP_R_OK;
  for (T = Arm; T < Written; T += P0W_US(P0W_VSYNC_US)) {
    P0WaitTick(&S, 1u, T);
    Ticks++;
  }
  Check(S.Warned == 0u && Ticks > 390u && RkgDispCalcQpcAgeMs(S.Qpc, Written) <= 17u,
        "board replay: %u vsync(s) from the arm to the first flip, source hidden all along: no watch line "
        "(warned %u at %llu ms), the start follows the last vsync", Ticks, S.Warned, (unsigned long long)S.WarnMs);

  // 4. 同一段若源重新可见之后也没有翻页：从重新可见算起（起点是它之前最后一拍，差不到一帧）满 2 秒才写，
  //    不从记下描述算起。期望区间两侧各留一帧：下限差一帧，上限多两帧（阈值落在两拍之间）。
  memset(&S, 0, sizeof(S));
  S.Qpc = Arm;
  S.Why = RKG_DISP_DESKFLIP_R_OK;
  for (T = Arm; T < Visible + P0W_US(5000000u); T += P0W_US(P0W_VSYNC_US)) {
    P0WaitTick(&S, (T < Visible) ? 1u : 0u, T);
  }
  Check(S.Warned == 1u &&
            S.WarnAt + P0W_US(P0W_VSYNC_US) >= Visible + P0W_US((uint64_t)RKG_DISP_P0WAIT_WARN_MS * 1000u) &&
            S.WarnAt < Visible + P0W_US((uint64_t)RKG_DISP_P0WAIT_WARN_MS * 1000u + 2u * P0W_VSYNC_US) &&
            S.WarnMs >= (uint64_t)RKG_DISP_P0WAIT_WARN_MS && S.WarnMs <= (uint64_t)RKG_DISP_P0WAIT_WARN_MS + 17u,
        "visible again at 5142.094224 and still no flip: the line comes %lld ms after the visibility (want %u..%u), "
        "reading %llu ms", (long long)(((int64_t)S.WarnAt - (int64_t)Visible) / 10000), RKG_DISP_P0WAIT_WARN_MS - 17u,
        RKG_DISP_P0WAIT_WARN_MS + 33u, (unsigned long long)S.WarnMs);

  // 5. 改前要抓的缺陷不被藏住（testing.md"上板时遇到的问题"：AFBC 缓冲而桌面窗口不是 Cluster，2002 ms 写了 W）：
  //    源不可见期间有翻页来过、按 ESMART 不写，自它之前最后一拍起照常计时，满 2 秒写（区间同第 4 条）。
  memset(&S, 0, sizeof(S));
  S.Qpc = Arm;
  S.Why = RKG_DISP_DESKFLIP_R_OK;
  for (T = Arm; T < Arm + P0W_US(8000000u); T += P0W_US(P0W_VSYNC_US)) {
    if (T >= Arm + P0W_US(500000u)) {
      S.Why = RKG_DISP_DESKFLIP_R_ESMART;        // 0.5 s 时第一笔翻页到了，没写成
    }
    P0WaitTick(&S, 1u, T);
  }
  Check(S.Warned == 1u &&
            S.WarnAt + P0W_US(P0W_VSYNC_US) >= Arm + P0W_US(500000u + (uint64_t)RKG_DISP_P0WAIT_WARN_MS * 1000u) &&
            S.WarnAt < Arm + P0W_US(500000u + (uint64_t)RKG_DISP_P0WAIT_WARN_MS * 1000u + 2u * P0W_VSYNC_US),
        "a flip that skips the description while the source is hidden (afbc on esmart2): the line comes %llu ms "
        "after the arm (want %u..%u)", (unsigned long long)((S.WarnAt - Arm) / 10000u),
        500u + RKG_DISP_P0WAIT_WARN_MS - 17u, 500u + RKG_DISP_P0WAIT_WARN_MS + 33u);
}

// =====================================================================================================================
// DSP-HDMI-CTRL port0 ctrl：端口 0 的控制器参数表项与一次性准备的只读核对
// =====================================================================================================================
// 端口 0 的 GRF 位照 EDK2 DwHdmiQpSetIomux 的端口 0 分支（DwHdmiQpLib.c:50、:59-63、:67-68、:138-155）；HPD 通路
// bit12 属 hdmi0、bit13 属 hdmi1。TX_ON = GPIO4_PB1（bit9，GPIO4 0xFEC50000），
// 门 = CRU GATE_CON17 bit4（ref/linux/soc/rk3588-rock-5b-5bp-5t.dtsi:186、:515-517；RKG_DISP_HW_GATE_CON/RKG_DISP_HW_GATE17_PCLK_GPIO4）。
// 真实输入：gate_con17 0x00000000、
// swport_dr_l / ddr_l 0x00004124（bit9 = 0，方向输入）、ext_port 0x3f73df24（bit9 = 1）、vo1_con3 0x00002e00、
// vo1_con9 0x00001400；soc_con7 0x00003a00。
void
TestPort0Ctrl (void)
{
  // 控制器配置六步与清 avmute 访问的偏移（dispout_hdmiqp.c 用这些常量），读改写的两个方向都要过白名单
  static const uint32_t kRmw[] = { RKG_DISP_HDMIQP_HDCP2_CONFIG0, RKG_DISP_HDMIQP_LINK_CONFIG0,
                                   RKG_DISP_HDMIQP_FC_CONFIG9, RKG_DISP_HDMIQP_PKT_CONFIG1, RKG_DISP_HDMIQP_PKT_EN };
  const uint32_t              kGate17 = 0x00000000u;
  const uint32_t              kDr = 0x00004124u;
  const uint32_t              kDdr = 0x00004124u;
  const uint32_t              kExt = 0x3f73df24u;
  const uint32_t              kVoCon3 = 0x00002e00u;
  const uint32_t              kVoCon6 = 0x00002e00u;   // 端口 1 的复用寄存器
  const uint32_t              kVoCon9 = 0x00001400u;
  const uint32_t              kSocCon7 = 0x00003a00u;
  const RKG_DISP_HDMIQP_PORT *P0 = &RkgDispHdmiQpPort[RKG_DISP_PORT0];
  const RKG_DISP_HDMIQP_PORT *P1 = &RkgDispHdmiQpPort[RKG_DISP_PORT1];
  uint32_t                    Bad;
  uint32_t                    i;

  Section("DSP-HDMI-CTRL port0 ctrl");

  // ---- 端口 0 的表项：每个值 ----
  Check(P0->VoConOff == 0x0Cu && P0->VoIomuxBits == 0x2E00u && P0->VoColorMask == 0xFFu,
        "port 0 iomux: vo1_con3 0x%02x, sclin/sdain/mode/i2s_sel 0x%04x, color mask 0x%02x (edk2 0x0c / 0x2e00)",
        P0->VoConOff, P0->VoIomuxBits, P0->VoColorMask);
  Check(P0->VoGrantOff == 0x24u && P0->VoGrantBits == 0x0400u,
        "port 0 grant_sel: vo1_con9 0x%02x bit10 (0x%04x, edk2 RK3588_HDMI0_GRANT_SEL)", P0->VoGrantOff,
        P0->VoGrantBits);
  Check(P0->SocHpdBits == 0x1000u, "port 0 hpd path: sys_grf soc_con7 bit12 (0x%04x; bit13 belongs to hdmi1)",
        P0->SocHpdBits);
  Check(P0->TxOnBit == 9u && P0->TxOnGpioPa == 0xFEC50000ull,
        "port 0 tx_on: gpio4_pb1 = bit%u of gpio4 0x%08llx", P0->TxOnBit, P0->TxOnGpioPa);
  Check(P0->PrepReadOnly == 1u && P0->TxOnGateOff == 0x844u && P0->TxOnGateBit == 4u,
        "port 0 prep is read-only; gpio4 pclk gate = cru gate_con17 +0x%03x bit%u", P0->TxOnGateOff, P0->TxOnGateBit);
  Check(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_GATE_CON(17) == 0xFD7C0844ull && RKG_DISP_GPIO4_PHYS == 0xFEC50000ull,
        "the gate and gpio addresses match the board probe (gate_con17 @0xfd7c0844, gpio4 @0xfec50000)");
  Check(P0->VoGrantOff == P1->VoGrantOff && P0->VoGrantBits != P1->VoGrantBits && P0->SocHpdBits != P1->SocHpdBits &&
        P0->VoConOff != P1->VoConOff,
        "the two ports share con9 and soc_con7 but own different bits, and use different iomux registers");

  // ---- 端口 1 的表项：尾部三项都是 0 ----
  Check(P1->VoConOff == 0x18u && P1->VoIomuxBits == 0x2E00u && P1->VoColorMask == 0xFFu && P1->VoGrantOff == 0x24u &&
        P1->VoGrantBits == 0x1000u && P1->SocHpdBits == 0x2000u && P1->TxOnBit == 15u &&
        P1->TxOnGpioPa == 0xFD8A0000ull,
        "port 1 entry unchanged: con6 0x18 / 0x2e00 / 0xff, con9 0x24 bit12, soc_con7 bit13, gpio0_pb7 0xfd8a0000");
  Check(P1->PrepReadOnly == 0u && P1->TxOnGateOff == 0u && P1->TxOnGateBit == 0u,
        "port 1 keeps writing its one-time prep (prep read-only 0, no gate check)");

  // ---- 查表：两个口都可用；NULL 不可用 ----
  Check(RkgDispHdmiQpPortUsable(&RkgDispPortHw[RKG_DISP_PORT0], P0) == 1u &&
        RkgDispHdmiQpPortUsable(&RkgDispPortHw[RKG_DISP_PORT1], P1) == 1u,
        "both ports are usable by the controller module now");
  Check(RkgDispHdmiQpPortUsable(NULL, P0) == 0u && RkgDispHdmiQpPortUsable(&RkgDispPortHw[RKG_DISP_PORT0], NULL) == 0u,
        "null port hw or null entry: not usable");

  // ---- GRF 核对：板上原值通过，缺位时按块给原因，只看本口的位 ----
  Check(RkgDispHdmiQpPrepGrfCheck(P0, kVoCon3, kSocCon7, kVoCon9) == RKG_DISP_HDMIQP_PREP_OK,
        "board grf: vo1_con3 0x%08x, soc_con7 0x%08x, vo1_con9 0x%08x pass for port 0", kVoCon3, kSocCon7, kVoCon9);
  Check(RkgDispHdmiQpPrepGrfCheck(P1, kVoCon6, kSocCon7, kVoCon9) == RKG_DISP_HDMIQP_PREP_OK,
        "board grf for port 1 (vo1_con6 0x%08x) passes the same check", kVoCon6);
  Check(RkgDispHdmiQpPrepGrfCheck(P0, kVoCon3 & ~0x2000u, kSocCon7, kVoCon9) == RKG_DISP_HDMIQP_PREP_IOMUX,
        "vo1_con3 without i2s_sel (0x%08x): iomux", kVoCon3 & ~0x2000u);
  Check(RkgDispHdmiQpPrepGrfCheck(P0, kVoCon3, kSocCon7 & ~0x1000u, kVoCon9) == RKG_DISP_HDMIQP_PREP_HPD &&
        RkgDispHdmiQpPrepGrfCheck(P1, kVoCon6, kSocCon7 & ~0x1000u, kVoCon9) == RKG_DISP_HDMIQP_PREP_OK,
        "soc_con7 without bit12 (0x%08x): hpd for port 0, port 1 still ok", kSocCon7 & ~0x1000u);
  Check(RkgDispHdmiQpPrepGrfCheck(P0, kVoCon3, kSocCon7, kVoCon9 & ~0x0400u) == RKG_DISP_HDMIQP_PREP_GRANT &&
        RkgDispHdmiQpPrepGrfCheck(P1, kVoCon6, kSocCon7, kVoCon9 & ~0x0400u) == RKG_DISP_HDMIQP_PREP_OK,
        "vo1_con9 without bit10 (0x%08x): grant_sel for port 0, port 1 still ok", kVoCon9 & ~0x0400u);
  Check(RkgDispHdmiQpPrepGrfCheck(P0, kVoCon3, 0x00001000u, 0x00000400u) == RKG_DISP_HDMIQP_PREP_OK &&
        RkgDispHdmiQpPrepGrfCheck(P1, kVoCon6, 0x00001000u, 0x00000400u) == RKG_DISP_HDMIQP_PREP_HPD,
        "only port 0 bits set (soc_con7 0x1000, con9 0x400): port 0 ok, port 1 refused at its hpd bit");
  Check(RkgDispHdmiQpPrepGrfCheck(NULL, kVoCon3, kSocCon7, kVoCon9) == RKG_DISP_HDMIQP_PREP_PARAM,
        "grf check with a null entry: bad parameter");

  // ---- TX_ON 核对：板上原值通过（方向是输入也算）；ext_port bit9 = 0、gate_con17 bit4 = 1 拒绝 ----
  Check(((kDdr >> 9) & 1u) == 0u && ((kDr >> 9) & 1u) == 0u && ((kExt >> 9) & 1u) == 1u,
        "board gpio4: ddr bit9 = 0 (input), dr bit9 = 0, ext_port bit9 = 1 (the firmware never touched the pin)");
  Check(RkgDispHdmiQpPrepGateOpen(P0, kGate17) == 1u &&
        RkgDispHdmiQpPrepTxOnCheck(P0, kGate17, kExt) == RKG_DISP_HDMIQP_PREP_OK,
        "board tx_on: gate_con17 0x%08x, ext_port 0x%08x pass", kGate17, kExt);
  Check(RkgDispHdmiQpPrepTxOnCheck(P0, kGate17, kExt & ~0x200u) == RKG_DISP_HDMIQP_PREP_TX_ON &&
        strcmp(RkgDispHdmiQpPrepName(RKG_DISP_HDMIQP_PREP_TX_ON), "tx_on pin reads low") == 0,
        "ext_port bit9 = 0 (0x%08x): refused, reason 'tx_on pin reads low'", kExt & ~0x200u);
  Check(RkgDispHdmiQpPrepGateOpen(P0, kGate17 | 0x10u) == 0u &&
        RkgDispHdmiQpPrepTxOnCheck(P0, kGate17 | 0x10u, kExt) == RKG_DISP_HDMIQP_PREP_GATE &&
        strcmp(RkgDispHdmiQpPrepName(RKG_DISP_HDMIQP_PREP_GATE), "gpio pclk gate closed") == 0,
        "gate_con17 bit4 = 1 (0x%08x): refused before the gpio is read, reason 'gpio pclk gate closed'",
        kGate17 | 0x10u);
  Check(RkgDispHdmiQpPrepTxOnCheck(P0, 0xFFFFFFEFu, kExt) == RKG_DISP_HDMIQP_PREP_OK,
        "every gate_con17 bit but bit4 set (0xffffffef): still open, only bit4 counts");
  Check(RkgDispHdmiQpPrepTxOnCheck(P0, kGate17, 0x00000200u) == RKG_DISP_HDMIQP_PREP_OK &&
        RkgDispHdmiQpPrepTxOnCheck(P0, kGate17, 0xFFFFFDFFu) == RKG_DISP_HDMIQP_PREP_TX_ON,
        "only ext_port bit9 decides the level (0x200 passes, 0xfffffdff is low)");
  Check(RkgDispHdmiQpPrepGateOpen(P1, 0xFFFFFFFFu) == 1u &&
        RkgDispHdmiQpPrepTxOnCheck(P1, 0xFFFFFFFFu, 1u << 15) == RKG_DISP_HDMIQP_PREP_OK,
        "port 1 has no gate entry: the gate value is ignored, gpio0 bit15 decides");
  Check(RkgDispHdmiQpPrepGateOpen(NULL, 0u) == 0u &&
        RkgDispHdmiQpPrepTxOnCheck(NULL, kGate17, kExt) == RKG_DISP_HDMIQP_PREP_PARAM,
        "tx_on check with a null entry: bad parameter");

  // ---- 原因名：程序输出用的英文固定串 ----
  Check(strcmp(RkgDispHdmiQpPrepName(RKG_DISP_HDMIQP_PREP_OK), "ok") == 0 &&
        strcmp(RkgDispHdmiQpPrepName(RKG_DISP_HDMIQP_PREP_IOMUX), "vo grf iomux bits missing") == 0 &&
        strcmp(RkgDispHdmiQpPrepName(RKG_DISP_HDMIQP_PREP_HPD), "sys grf hpd path bit missing") == 0 &&
        strcmp(RkgDispHdmiQpPrepName(RKG_DISP_HDMIQP_PREP_GRANT), "vo grf grant_sel bit missing") == 0 &&
        strcmp(RkgDispHdmiQpPrepName(RKG_DISP_HDMIQP_PREP_MAP), "cannot map a register page") == 0 &&
        strcmp(RkgDispHdmiQpPrepName(RKG_DISP_HDMIQP_PREP_PARAM), "bad parameter") == 0 &&
        strcmp(RkgDispHdmiQpPrepName(99u), "unknown") == 0,
        "the reason names are stable english strings");
  Check(RKG_DISP_HDMIQP_PREP_REASONS <= 32u, "every reason fits in the logged-once bit mask (%u reasons)",
        RKG_DISP_HDMIQP_PREP_REASONS);

  // ---- 控制器配置与清 avmute 对端口 0 只访问白名单里的偏移，方向也对 ----
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kRmw) / sizeof(kRmw[0])); i++) {
    if (RkgDispCalcHdmi0Access(kRmw[i], 0u) != RKG_DISP_HDMI0_ACCESS_OK ||
        RkgDispCalcHdmi0Access(kRmw[i], 1u) != RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 0u, "the five read-modify-write registers pass for read and write (violations %u)", Bad);
  Bad = 0u;
  for (i = 0u; i < RKG_DISP_HDMIQP_AVI_WORDS; i++) {
    if (RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_AVI_CONTENTS0 + 4u * i, 1u) != RKG_DISP_HDMI0_ACCESS_OK) {
      Bad++;
    }
  }
  Check(Bad == 0u && RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_PKT_CONTROL0, 1u) == RKG_DISP_HDMI0_ACCESS_OK,
        "the five avi words and pktsched_pkt_control0 pass for write (violations %u)", Bad);
  Check(RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_CMU_STATUS, 0u) == RKG_DISP_HDMI0_ACCESS_OK,
        "cmu_status 0x%03x passes for read (the clock guard reads it first)", RKG_DISP_HDMIQP_CMU_STATUS);
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 edid table：第一个口的模式表与第二个口同一条规则
// =====================================================================================================================
// 两份 EDID 都是开发板实测的原始字节：Linkr（256 字节，没有 HDMI 论坛能力块、不声明 SCDC，链路上限 340 000 kHz）与
// Pixio PX27U Wave（384 字节，声明 SCDC，链路上限 600 000 kHz）。按驱动的流水线（新解析入口，时钟上限 = 开关与 PHY
// 上限再与链路上限取小，宽高上限 4096×2304；每条算锁相环参数）分别建目标 0 的表（RkgDispCalcPort0Table）与目标 1 的表
// （RkgDispCalcPort1Modes，带 1080p60 兜底），各自按报告给系统的规则去重（RkgDispCalcPort1ReportModes），再逐条比宽、高与
// 有理数刷新率。固件模式取开发板的两组接管快照：Pixio 由固件点成 4K60，Linkr 由固件点成 1080p60。
// 开发板判据按下面的条数核对 `target 0 mode list` 那一行：Linkr 11 条、去重后 10 条，首条 1920x1080@60；Pixio 12 条、
// 去重后 10 条，首条 3840x2160@60；开关为 297 000 时 Pixio 8 条、去重后 7 条，没有 3840x2160。
void
TestPort0EdidTable (void)
{
  // 开发板实测的接管快照（VP2 时序读回，与第一个口 4K60 那一组测试同一组值）：Pixio 4K60 与 Linkr 1080p60
  static const uint32_t kPxHt = 0x11300058u;
  static const uint32_t kPxHact = 0x01801080u;
  static const uint32_t kPxVt = 0x08CA000Au;
  static const uint32_t kPxVact = 0x005208C2u;
  static const uint32_t kLkHt = 0x0898002Cu;
  static const uint32_t kLkHact = 0x00C00840u;
  static const uint32_t kLkVt = 0x04650005u;
  static const uint32_t kLkVact = 0x00290461u;
  static const uint32_t kDspCtrl = 0x0000000Fu;
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   InfoLk;
  RKG_DISP_EDID_INFO   InfoPx;
  RKG_DISP_EDID_MODE   Lk[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Px[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   T0[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   T1[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   R0[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   R1[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Want[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Fallback;
  RKG_DISP_EDID_MODE   FwPx;
  RKG_DISP_EDID_MODE   FwLk;
  RKG_DISP_PHY_ROPLL   Cfg;
  uint32_t             LkOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t             PxOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t             NLk = 0u;
  uint32_t             NPx = 0u;
  uint32_t             N0;
  uint32_t             N1;
  uint32_t             NR0;
  uint32_t             NR1;
  uint32_t             NWant;
  uint32_t             Idx = 0u;
  uint32_t             Hz = 0u;
  uint32_t             Exact = 0u;
  uint32_t             PxClock;
  uint32_t             LkClock;
  uint32_t             I;

  Section("DSP-HDMI-P0SW port0 edid table");

  Lim.MaxClockKhz = 600000u;                   // 缺省开关 600000 与 PHY 上限 600 MHz 的小者
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Lim.Y420 = 0u;
  Check(RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &InfoLk, Lk, RKG_DISP_EDID_MAX_MODES, &NLk) ==
            RKG_DISP_EDID_OK && NLk == 11u && InfoLk.LinkMaxKhz == 340000u && InfoLk.HfScdcPresent == 0u,
        "linkr (256 bytes): %u mode(s), link max %u khz, scdc declared %u", NLk, InfoLk.LinkMaxKhz,
        InfoLk.HfScdcPresent);
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &InfoPx, Px, RKG_DISP_EDID_MAX_MODES, &NPx) ==
            RKG_DISP_EDID_OK && NPx == 12u && InfoPx.LinkMaxKhz == 600000u && InfoPx.HfScdcPresent == 1u,
        "pixio (384 bytes): %u mode(s), link max %u khz, scdc declared %u", NPx, InfoPx.LinkMaxKhz,
        InfoPx.HfScdcPresent);
  for (I = 0u; I < NLk; I++) {
    LkOk[I] = RkgDispHdptxRopllFromPixelClock(Lk[I].ClockKhz, &Cfg);
  }
  for (I = 0u; I < NPx; I++) {
    PxOk[I] = RkgDispHdptxRopllFromPixelClock(Px[I].ClockKhz, &Cfg);
  }
  (void)RkgDispEdidModeFromVic(16u, &Fallback);
  PxClock = RkgDispCalcPort0SnapClockKhz(1u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl, 0u);
  LkClock = RkgDispCalcPort0SnapClockKhz(1u, kLkHt, kLkHact, kLkVt, kLkVact, kDspCtrl, 0u);
  Check(RkgDispCalcPort0FwMode(PxClock, 1u, kPxHt, kPxHact, kPxVt, kPxVact, kDspCtrl, &FwPx) == 1u &&
            RkgDispCalcPort0FwMode(LkClock, 1u, kLkHt, kLkHact, kLkVt, kLkVact, kDspCtrl, &FwLk) == 1u &&
            FwPx.HDisplay == 3840u && FwLk.HDisplay == 1920u,
        "firmware modes from the board snapshots: pixio 3840x2160 %u khz, linkr 1920x1080 %u khz", PxClock, LkClock);

  // ---- Linkr：目标 0 与目标 1 按宽高与有理数刷新率逐条相同；固件 1080p60 在表里，本来就是第一条 ----------------------
  N1 = RkgDispCalcPort1Modes(Lk, LkOk, NLk, &Fallback, T1, RKG_DISP_EDID_MAX_MODES);
  NR1 = RkgDispCalcPort1ReportModes(T1, N1, R1, RKG_DISP_EDID_MAX_MODES);
  N0 = RkgDispCalcPort0Table(Lk, LkOk, NLk, NULL, T0, RKG_DISP_EDID_MAX_MODES);
  NR0 = RkgDispCalcPort1ReportModes(T0, N0, R0, RKG_DISP_EDID_MAX_MODES);
  Check(N0 == 11u && NR0 == 10u && HostModeListSame(T0, N0, T1, N1) == 1u && HostModeKeysSame(R0, NR0, R1, NR1) == 1u,
        "linkr, no firmware mode: target 0 = target 1, %u mode(s) from edid, %u reported after dedup", N0, NR0);
  Check(R0[0].HDisplay == 1920u && R0[0].VDisplay == 1080u && R0[0].ClockKhz == 148500u && HostModeHz(&R0[0]) == 60u,
        "linkr: the first reported mode is 1920x1080@60 clk 148500 khz (what the mode list line shows)");
  N0 = RkgDispCalcPort0Table(Lk, LkOk, NLk, &FwLk, T0, RKG_DISP_EDID_MAX_MODES);
  NR0 = RkgDispCalcPort1ReportModes(T0, N0, R0, RKG_DISP_EDID_MAX_MODES);
  Check(HostModeKeysSame(R0, NR0, R1, NR1) == 1u && RkgDispCalcModeSame(&R0[0], &FwLk) == 1u,
        "linkr, firmware 1080p60 in the table: still row by row the same as target 1, the firmware mode first");
  N0 = RkgDispCalcPort0Table(Lk, LkOk, NLk, &FwPx, T0, RKG_DISP_EDID_MAX_MODES);
  NR0 = RkgDispCalcPort1ReportModes(T0, N0, R0, RKG_DISP_EDID_MAX_MODES);
  Check(HostModeKeysSame(R0, NR0, R1, NR1) == 1u && RkgDispCalcModeSame(&R0[0], &FwPx) == 0u,
        "linkr, firmware 4k60 not in its table: the order is not changed, the same as target 1");

  // ---- Pixio：固件 4K60 本来就是第一条，与目标 1 逐条相同；固件 1080p60 时只差它挪到第一条 --------------------------
  N1 = RkgDispCalcPort1Modes(Px, PxOk, NPx, &Fallback, T1, RKG_DISP_EDID_MAX_MODES);
  NR1 = RkgDispCalcPort1ReportModes(T1, N1, R1, RKG_DISP_EDID_MAX_MODES);
  N0 = RkgDispCalcPort0Table(Px, PxOk, NPx, &FwPx, T0, RKG_DISP_EDID_MAX_MODES);
  NR0 = RkgDispCalcPort1ReportModes(T0, N0, R0, RKG_DISP_EDID_MAX_MODES);
  Check(N0 == 12u && NR0 == 10u && HostModeListSame(T0, N0, T1, N1) == 1u && HostModeKeysSame(R0, NR0, R1, NR1) == 1u &&
            RkgDispCalcModeSame(&R0[0], &FwPx) == 1u && R0[0].ClockKhz == 594000u,
        "pixio, firmware 4k60 in the table: target 0 = target 1, %u mode(s), %u reported, 3840x2160@60 first", N0, NR0);
  N0 = RkgDispCalcPort0Table(Px, PxOk, NPx, &FwLk, T0, RKG_DISP_EDID_MAX_MODES);
  NR0 = RkgDispCalcPort1ReportModes(T0, N0, R0, RKG_DISP_EDID_MAX_MODES);
  // 期望 = 目标 1 的去重表里与固件模式同宽高同刷新率的那一条挪到最前，其余保持原顺序。
  NWant = 0u;
  for (I = 0u; I < NR1; I++) {
    if (R1[I].HDisplay == FwLk.HDisplay && R1[I].VDisplay == FwLk.VDisplay && HostModeHz(&R1[I]) == HostModeHz(&FwLk)) {
      Want[NWant++] = R1[I];
    }
  }
  for (I = 0u; I < NR1; I++) {
    if (!(R1[I].HDisplay == FwLk.HDisplay && R1[I].VDisplay == FwLk.VDisplay &&
          HostModeHz(&R1[I]) == HostModeHz(&FwLk))) {
      Want[NWant++] = R1[I];
    }
  }
  Check(NWant == NR1 && HostModeKeysSame(R0, NR0, Want, NWant) == 1u && RkgDispCalcModeSame(&R0[0], &FwLk) == 1u &&
            R0[1].ClockKhz == 594000u,
        "pixio, firmware 1080p60 in the table: the same rows as target 1 except that 1080p60 moves first, 4k60 second");

  // ---- 开关 HdmiMaxPixelKhz = 297000：目标 0 没有 4K60，与目标 1 同开关下的表相同 ---------------------------------------
  Lim.MaxClockKhz = 297000u;
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &InfoPx, Px, RKG_DISP_EDID_MAX_MODES, &NPx) ==
        RKG_DISP_EDID_OK, "pixio reparsed with HdmiMaxPixelKhz 297000");
  for (I = 0u; I < NPx; I++) {
    PxOk[I] = RkgDispHdptxRopllFromPixelClock(Px[I].ClockKhz, &Cfg);
  }
  N1 = RkgDispCalcPort1Modes(Px, PxOk, NPx, &Fallback, T1, RKG_DISP_EDID_MAX_MODES);
  NR1 = RkgDispCalcPort1ReportModes(T1, N1, R1, RKG_DISP_EDID_MAX_MODES);
  N0 = RkgDispCalcPort0Table(Px, PxOk, NPx, &FwPx, T0, RKG_DISP_EDID_MAX_MODES);
  NR0 = RkgDispCalcPort1ReportModes(T0, N0, R0, RKG_DISP_EDID_MAX_MODES);
  Check(N0 == 8u && NR0 == 7u && HostModeKeysSame(R0, NR0, R1, NR1) == 1u &&
            HostPick(T0, N0, 3840u, 2160u, 0u, NULL, NULL, NULL) == 0u,
        "HdmiMaxPixelKhz 297000: pixio target 0 has no 3840x2160 (%u mode(s), %u reported), the same as target 1", N0,
        NR0);

  // ---- Commit 按宽高与刷新率挑：同一宽高有几种刷新率时挑到对应那一条；固件模式照旧只记录 ------------------------------
  N0 = RkgDispCalcPort0Table(Lk, LkOk, NLk, &FwLk, T0, RKG_DISP_EDID_MAX_MODES);
  Check(HostPick(T0, N0, 1920u, 1080u, 30u, &Idx, &Hz, &Exact) == 1u && Exact == 1u && Hz == 30u &&
            Idx != 0u && T0[Idx].ClockKhz == 74250u,
        "linkr 1920x1080@30 picks the 74250 khz entry at index %u, not the 1080p60 one", Idx);
  Check(HostPick(T0, N0, 1920u, 1080u, 60u, &Idx, &Hz, &Exact) == 1u && Exact == 1u && Idx == 0u &&
            RkgDispCalcPort0KeepFw(&T0[Idx], 0u, 0u, LkClock, 1u, kLkHt, kLkHact, kLkVt, kLkVact, kDspCtrl) == 1u,
        "linkr 1920x1080@60 picks the firmware mode: the first commit records it, no register written");
}

// =====================================================================================================================
// D65：显示器 HDCP 端口探测的解码与结果码。判定按 Linux 的 drm_hdcp.h：Bksv 40 位里恰好 20 个 1
// 才有效（支持 HDCP 1.x）；Bcaps bit6 = 中继器、bit5 = KSV FIFO 就绪；HDCP2Version bit2 = 支持 2.2。
// HDCP 读数没有板上值，取值用构造值。
void
TestHdcpDecode (void)
{
  static const uint8_t Ksv20[5] = { 0x0Fu, 0x0Fu, 0x0Fu, 0x0Fu, 0x0Fu };  // 20 个 1：有效的 HDCP 1.x 接收端
  static const uint8_t Ksv40[5] = { 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu };  // 40 个 1：不是有效 KSV
  static const uint8_t Ksv00[5] = { 0u, 0u, 0u, 0u, 0u };                 // 0 个 1
  static const uint8_t Ksv19[5] = { 0x0Fu, 0x0Fu, 0x0Fu, 0x0Fu, 0x0Eu };  // 19 个 1：差一个
  static const struct { uint32_t Code; const char *Name; } kNames[8] = {
    { RKG_DISP_HDCP_OK, "ok" },
    { RKG_DISP_HDCP_NO_PORT, "no-hdcp-port" },
    { RKG_DISP_HDCP_PARTIAL, "partial" },
    { RKG_DISP_HDCP_DDC_TIMEOUT, "ddc-timeout" },
    { RKG_DISP_HDCP_HPD_LOW, "hpd-low" },
    { RKG_DISP_HDCP_PORT_REFUSED, "port-refused" },
    { RKG_DISP_HDCP_BAD_PORT, "bad-port" },
    { RKG_DISP_HDCP_NOT_READY, "not-ready" },
  };
  uint32_t Ones;
  uint32_t I;

  Section("DSP-PROT-SINK hdcp sink decode");

  // ---- Bksv 的 1 个数与 HDCP 1.x 有效性：恰好 20 个 1 才算支持 ----
  Ones = RkgDispCalcHdcpKsvOnes(Ksv20);
  Check(Ones == 20u && RkgDispCalcHdcp14(Ones) == 1u,
        "ksv 0f0f0f0f0f has %u ones: a valid HDCP 1.x key selection vector, hdcp14 = 1", Ones);
  Check(RkgDispCalcHdcpKsvOnes(Ksv40) == 40u && RkgDispCalcHdcp14(40u) == 0u,
        "ksv ffffffffff has 40 ones: not a valid ksv, hdcp14 = 0");
  Check(RkgDispCalcHdcpKsvOnes(Ksv00) == 0u && RkgDispCalcHdcp14(0u) == 0u,
        "an all-zero ksv has 0 ones: hdcp14 = 0");
  Check(RkgDispCalcHdcpKsvOnes(Ksv19) == 19u && RkgDispCalcHdcp14(19u) == 0u,
        "ksv 0f0f0f0f0e has 19 ones: one short, hdcp14 = 0");
  Check(RkgDispCalcHdcp14(21u) == 0u && RkgDispCalcHdcp14(0xFFFFFFFFu) == 0u,
        "21 ones and a nonsense count are both invalid: only exactly 20 counts");

  // ---- Bcaps 的两个能力位：bit6 中继器、bit5 KSV FIFO 就绪，其余位不参与判定（原值另行照报） ----
  Check(RkgDispCalcHdcpRepeater(0x40u) == 1u && RkgDispCalcHdcpKsvFifoReady(0x40u) == 0u,
        "bcaps 0x40: bit6 set, repeater = 1, ksv fifo not ready");
  Check(RkgDispCalcHdcpRepeater(0x80u) == 0u && RkgDispCalcHdcpKsvFifoReady(0x80u) == 0u,
        "bcaps 0x80: bit7 is outside the two bits, repeater = 0, ksv fifo not ready");
  Check(RkgDispCalcHdcpRepeater(0x60u) == 1u && RkgDispCalcHdcpKsvFifoReady(0x60u) == 1u,
        "bcaps 0x60: bit6 and bit5 set, repeater = 1 and ksv fifo ready");

  // ---- HDCP2Version 的 bit2：0xFF 也按支持报（Linux 只看这一位），原值由调用方照报；没读到记"未知" ----
  Check(RkgDispCalcHdcp22(0x04u, 1u) == RKG_DISP_HDCP22_YES, "hdcp2ver 0x04: bit2 set, HDCP 2.2 yes");
  Check(RkgDispCalcHdcp22(0x00u, 1u) == RKG_DISP_HDCP22_NO, "hdcp2ver 0x00: bit2 clear, HDCP 2.2 no");
  Check(RkgDispCalcHdcp22(0xFFu, 1u) == RKG_DISP_HDCP22_YES,
        "hdcp2ver 0xff: bit2 set decides yes, the raw value is reported as-is by the caller");
  Check(RkgDispCalcHdcp22(0x04u, 0u) == RKG_DISP_HDCP22_UNKNOWN &&
        RkgDispCalcHdcp22(0x00u, 0u) == RKG_DISP_HDCP22_UNKNOWN,
        "a 0x50 byte that was not read is 'unknown' either way and does not fail the probe");

  // ---- 结果分类：读到的字节组合 × 失败原因覆盖八个结果码 ----
  Check(RkgDispCalcHdcpResult(RKG_DISP_HDCP_READ_BCAPS | RKG_DISP_HDCP_READ_KSV | RKG_DISP_HDCP_READ_HDCP2VER,
                              RKG_DISP_HDCP_WHY_NONE, 0u, 0u) == RKG_DISP_HDCP_OK,
        "all three reads done: ok");
  Check(RkgDispCalcHdcpResult(RKG_DISP_HDCP_READ_BCAPS | RKG_DISP_HDCP_READ_KSV, RKG_DISP_HDCP_WHY_TIMEOUT,
                              0u, 1u) == RKG_DISP_HDCP_OK,
        "0x50 failed after bcaps and ksv: still ok, HDCP 2.2 goes unknown");
  Check(RkgDispCalcHdcpResult(0u, RKG_DISP_HDCP_WHY_NACK, 3u, 0u) == RKG_DISP_HDCP_NO_PORT,
        "bcaps nack three times with no timeout: no hdcp port at 0x3a, nothing after it is read");
  Check(RkgDispCalcHdcpResult(RKG_DISP_HDCP_READ_BCAPS, RKG_DISP_HDCP_WHY_NACK, 3u, 0u) == RKG_DISP_HDCP_PARTIAL,
        "bcaps read but the ksv bytes did not: partial");
  Check(RkgDispCalcHdcpResult(0u, RKG_DISP_HDCP_WHY_TIMEOUT, 0u, 3u) == RKG_DISP_HDCP_DDC_TIMEOUT,
        "bcaps timed out: ddc-timeout");
  Check(RkgDispCalcHdcpResult(0u, RKG_DISP_HDCP_WHY_NONE, 0u, 0u) == RKG_DISP_HDCP_DDC_TIMEOUT,
        "a transfer stop with no reason recorded reports as ddc-timeout (unreachable in the driver)");
  Check(RkgDispCalcHdcpResult(0u, RKG_DISP_HDCP_WHY_HPD, 0u, 0u) == RKG_DISP_HDCP_HPD_LOW,
        "hpd went low before or during the probe: hpd-low");
  Check(RkgDispCalcHdcpResult(0u, RKG_DISP_HDCP_WHY_REFUSED, 0u, 0u) == RKG_DISP_HDCP_PORT_REFUSED,
        "port 0 refused by FirstPortModeset or the access check: port-refused");
  Check(RkgDispCalcHdcpResult(0u, RKG_DISP_HDCP_WHY_NOTREADY, 0u, 0u) == RKG_DISP_HDCP_NOT_READY,
        "no display source, no hdmi base, a failed mapping or clocks off: not-ready");
  // bad-port 不经字节组合：端口号在入口直接判（RkgDispDdcHdcpRead 自己查），分类函数不产这个码。

  // ---- 名表逐码核对 ----
  for (I = 0u; I < 8u; I++) {
    Check(strcmp(RkgDispCalcHdcpResultName(kNames[I].Code), kNames[I].Name) == 0,
          "result name of code %u is \"%s\"", kNames[I].Code, kNames[I].Name);
  }
  Check(strcmp(RkgDispCalcHdcpResultName(8u), "unknown") == 0, "a code outside the table prints unknown");
}

// =====================================================================================================================
// DSP-AUD-PKT audio pkt：HDMI 音频包的纯函数（N 与 CTS、通道状态、音频信息帧、打开条件、只读记录的表）
// =====================================================================================================================
void
TestAudioPackets (void)
{
  // platform.md 的音频时钟再生表：六档 48 kHz 的 N 与 CTS 是 HDMI 规范推荐值
  static const struct { uint32_t Khz; uint32_t N; uint32_t Cts; } Spec48[6] = {
    { 25175u, 6864u, 28125u }, { 25200u, 6144u, 25200u }, { 27000u, 6144u, 27000u },
    { 54000u, 6144u, 54000u }, { 74250u, 6144u, 74250u }, { 148500u, 6144u, 148500u },
  };
  // 板上实际出现的字符率：1080p60 的 148 500（板上快照的像素时钟）与 Pixio 2560×1440 的 241 700（不在表内）
  // 表外的 241 700 kHz 按算式得 N，两种采样率下 f × N 都恰为 128 × fs 的整数倍，CTS 固定写入
  static const struct { uint32_t Khz; uint32_t Rate; uint32_t N; uint32_t Cts; uint32_t Dynamic; } Real[3] = {
    { 148500u, 48000u, 6144u, 148500u, 0u },
    { 241700u, 48000u, 6144u, 241700u, 1u },
    { 241700u, 44100u, 7056u, 302125u, 1u },
  };
  // 板上 CMU_STATUS 的四个读数（见 platform.md：bit7 都是 0，音频时钟开着）
  static const uint32_t CmuBoard[4] = { 0x255u, 0x25au, 0x24au, 0x26au };
  // 开发板历史 Linux 启动的 I2S6 CRU 实值：6.144 MHz 配置。新表值按 _INI 的 hiword 写与整字写推导；
  // CON146 只改 [1:0]，其余位保留。两组共用故障转储里的 CMU_STATUS 0x255。
  static const RKG_DISP_AUDIO_DUMP_STATE OldClock = { 0x255u, 0x00000004u, 0x00403057u, 0x00000015u,
                                                      0x0000003fu, 0x00000000u };
  static const RKG_DISP_AUDIO_DUMP_STATE NewClock = { 0x255u, 0x00000104u, 0x00010040u, 0x00000015u,
                                                      0x0000003fu, 0x00000000u };
  // IEC 60958 的采样率编码（CS3 的低四位）
  static const uint32_t CsRate[7] = { 32000u, 44100u, 48000u, 88200u, 96000u, 176400u, 192000u };
  static const uint32_t Cs3[7]    = { 3u, 0u, 2u, 8u, 10u, 12u, 14u };
  // 只读记录清单：platform.md 的音频寄存器表去掉两个只写寄存器 0x040、0x82C 后的 12 项
  static const uint32_t RegOff[12] = { 0x044u, 0x0B0u, 0x820u, 0xAA8u, 0xC20u, 0xC24u,
                                       0xC28u, 0xE20u, 0xE40u, 0xE44u, 0xE60u, 0xE64u };
  static const uint32_t GateFail[6] = {
    RKG_DISP_AUDIO_DUMP_CMU, RKG_DISP_AUDIO_DUMP_GATE, RKG_DISP_AUDIO_DUMP_RESET,
    RKG_DISP_AUDIO_DUMP_SEL144, RKG_DISP_AUDIO_DUMP_FRAC145, RKG_DISP_AUDIO_DUMP_SEL146,
  };
  RKG_DISP_AUDIO_ACR      Acr;
  RKG_DISP_AUDIO_CHSTATUS Cs;
  RKG_DISP_AUDIO_DUMP_STATE S;
  RKG_DISP_AUDIO_WRITE    Plan[RKG_DISP_AUDIO_WRITE_MAX];
  uint8_t                 Info[RKG_DISP_AUDIO_INFO_BYTES];
  uint32_t                Words[RKG_DISP_AUDIO_INFO_WORDS];
  uint32_t                Idx[12];
  uint32_t                Count;
  char                    Log[512];
  uint32_t                I;
  uint32_t                N;
  uint32_t                Sum;
  uint32_t                Bad;
  int                     Ok;

  Section("DSP-AUD-PKT audio pkt");

  memset(&Acr, 0, sizeof(Acr));
  memset(&Cs, 0, sizeof(Cs));

  // N 与 CTS：规范推荐的六档，N 与 CTS 都取自表、按算式求 N 的记号是 0
  Ok = 1;
  for (I = 0; I < 6u; I++) {
    if (RkgDispAudioAcr(Spec48[I].Khz, 48000u, &Acr) != RKG_DISP_AUDIO_ACR_OK || Acr.N != Spec48[I].N ||
        Acr.Cts != Spec48[I].Cts || Acr.Dynamic != 0u) {
      Ok = 0;
      printf("    acr mismatch at %u khz: n %u cts %u dynamic %u\n", Spec48[I].Khz, Acr.N, Acr.Cts, Acr.Dynamic);
    }
  }
  Check(Ok, "48 kHz: the six hdmi spec rates give the table's N and CTS (25175: 6864/28125 ... 148500: 6144/148500)");

  // 297、594 MHz 是规范推荐表的两档，N 与 CTS 都取推荐值、固定写入；162 MHz 不在规范表内，按算式得 6144，
  // 162 000 000 × 6144 ÷ 6 144 000 恰为整数 162 000，同样固定写入
  Check(RkgDispAudioAcr(297000u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 5120u && Acr.Cts == 247500u &&
        Acr.Dynamic == 0u && Acr.Basis == RKG_DISP_AUDIO_ACR_BASIS_SPEC,
        "297000 kHz: n 5120, cts 247500 fixed (hdmi spec table)");
  Check(RkgDispAudioAcr(594000u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 6144u && Acr.Cts == 594000u &&
        Acr.Dynamic == 0u && Acr.Basis == RKG_DISP_AUDIO_ACR_BASIS_SPEC,
        "594000 kHz: n 6144, cts 594000 fixed (hdmi spec table; was n 10240 with a measured cts)");
  Check(RkgDispAudioAcr(162000u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 6144u && Acr.Cts == 162000u &&
        Acr.Dynamic == 1u && Acr.Basis == RKG_DISP_AUDIO_ACR_BASIS_EXACT && Acr.CtsRem == 0u,
        "162000 kHz: off the spec table, n 6144 searched, integer cts 162000 fixed");

  // 32 kHz 与 44.1 kHz 两族的基频
  Check(RkgDispAudioAcr(25200u, 32000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 4096u && Acr.Cts == 25200u,
        "32 kHz at 25200 kHz: n 4096, cts 25200");
  Check(RkgDispAudioAcr(25200u, 44100u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 6272u && Acr.Cts == 28000u,
        "44.1 kHz at 25200 kHz: n 6272, cts 28000");

  // 高倍率只乘 N；CTS 与主线相同，取基频的推荐值（48 kHz 族两倍、四倍）
  Check(RkgDispAudioAcr(148500u, 96000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 12288u && Acr.Cts == 148500u &&
        RkgDispAudioAcr(148500u, 192000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 24576u && Acr.Cts == 148500u,
        "96 kHz and 192 kHz at 148500 kHz: n 12288 / 24576, cts 148500 both (linux keeps the base cts)");

  // 表外的字符率按算式求 N；241 700 是板上 Pixio 2560×1440 的像素时钟
  Ok = 1;
  for (I = 0; I < 3u; I++) {
    if (RkgDispAudioAcr(Real[I].Khz, Real[I].Rate, &Acr) != RKG_DISP_AUDIO_ACR_OK || Acr.N != Real[I].N ||
        Acr.Cts != Real[I].Cts || Acr.Dynamic != Real[I].Dynamic) {
      Ok = 0;
      printf("    real rate mismatch at %u khz / %u hz: n %u cts %u dynamic %u\n", Real[I].Khz, Real[I].Rate, Acr.N,
             Acr.Cts, Acr.Dynamic);
    }
  }
  Check(Ok, "board rates: 148500/48k is the table's 6144/148500; 241700 is off-table, 6144/241700 for 48 kHz and "
            "7056/302125 for 44.1 kHz (integer cts, fixed)");

  // 拒绝：字符率 0、三族之外的采样率、空指针。拒绝时 Out 清零
  RtlZeroMemory(&Acr, sizeof(Acr));
  Check(RkgDispAudioAcr(0u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_CHAR_ZERO && Acr.N == 0u && Acr.Cts == 0u &&
        Acr.Dynamic == 0u,
        "character rate 0: rejected with the output cleared (no link)");
  Check(RkgDispAudioAcr(148500u, 22050u, &Acr) == RKG_DISP_AUDIO_ACR_RATE &&
        RkgDispAudioAcr(148500u, 0u, &Acr) == RKG_DISP_AUDIO_ACR_RATE,
        "22050 Hz and 0 Hz: rejected (not 32k/44.1k/48k or a multiple)");
  Check(RkgDispAudioAcr(148500u, 48000u, NULL) == RKG_DISP_AUDIO_ACR_PARAM,
        "null output: parameter reason");
  Check(strcmp(RkgDispAudioAcrName(RKG_DISP_AUDIO_ACR_CHAR_ZERO), "unknown") != 0 &&
        strcmp(RkgDispAudioAcrName(RKG_DISP_AUDIO_ACR_RATE), "unknown") != 0 &&
        strcmp(RkgDispAudioAcrName(RKG_DISP_AUDIO_ACR_PARAM), "unknown") != 0 &&
        strcmp(RkgDispAudioAcrName(RKG_DISP_AUDIO_ACR_COUNT), "unknown") == 0,
        "acr reasons have names; a value past the table prints \"unknown\"");

  // 通道状态：七个采样率 × 16 位，CS0 恒 0x04，CS3 按编码，CS4 = 0x02（16 位）
  Ok = 1;
  for (I = 0; I < 7u; I++) {
    if (RkgDispAudioChannelStatus(CsRate[I], 16u, &Cs) != RKG_DISP_AUDIO_CS_OK || Cs.Ovr0 != 0x04u ||
        Cs.Ovr1 != (Cs3[I] | (0x02u << 8))) {
      Ok = 0;
      printf("    channel status mismatch at %u hz: ovr0 0x%08x ovr1 0x%08x\n", CsRate[I], Cs.Ovr0, Cs.Ovr1);
    }
  }
  Check(Ok, "channel status: cs0 0x04 for every rate, cs3 = the iec 60958 rate code, cs4 0x02 (16 bit)");
  Check(RkgDispAudioChannelStatus(48000u, 16u, &Cs) == RKG_DISP_AUDIO_CS_OK && Cs.Ovr0 == 0x00000004u &&
        Cs.Ovr1 == 0x00000202u,
        "48000 hz / 16 bit: ovr0 0x00000004, ovr1 0x00000202 (the values in platform.md)");
  Check(RkgDispAudioChannelStatus(44100u, 16u, &Cs) == RKG_DISP_AUDIO_CS_OK && Cs.Ovr1 == 0x00000200u,
        "44100 hz / 16 bit: ovr1 0x00000200 (the rate code is 0)");
  Check(RkgDispAudioChannelStatus(48000u, 24u, &Cs) == RKG_DISP_AUDIO_CS_WIDTH &&
        RkgDispAudioChannelStatus(22050u, 16u, &Cs) == RKG_DISP_AUDIO_CS_RATE &&
        RkgDispAudioChannelStatus(48000u, 16u, NULL) == RKG_DISP_AUDIO_CS_PARAM,
        "24 bit, 22050 hz and a null output: three separate reasons");
  Check(strcmp(RkgDispAudioChannelStatusName(RKG_DISP_AUDIO_CS_WIDTH), "unknown") != 0 &&
        strcmp(RkgDispAudioChannelStatusName(RKG_DISP_AUDIO_CS_PARAM), "unknown") != 0 &&
        strcmp(RkgDispAudioChannelStatusName(RKG_DISP_AUDIO_CS_COUNT), "unknown") == 0,
        "channel status reasons have names; a value past the table prints \"unknown\"");

  // 音频信息帧：2 声道 PCM 的 14 字节与 platform.md 的 3 个寄存器字
  RtlZeroMemory(Info, sizeof(Info));
  Check(RkgDispAudioInfoFrame(2u, Info) == RKG_DISP_AUDIO_INFO_OK && Info[0] == 0x84u && Info[1] == 0x01u &&
        Info[2] == 0x0Au && Info[3] == 0x70u && Info[4] == 0x01u && Info[5] == 0x00u && Info[7] == 0x00u,
        "2 channel infoframe: type 0x84, version 0x01, length 0x0a, checksum 0x70, PB1 0x01, speaker 0");
  Sum = 0;
  for (I = 0; I < RKG_DISP_AUDIO_INFO_BYTES; I++) {
    Sum += Info[I];
  }
  Check((Sum & 0xFFu) == 0u, "the 14 bytes sum to 0 mod 256 (checksum)");
  RkgDispAudioInfoFrameWords(Info, Words);
  Check(Words[0] == 0x000A0100u && Words[1] == 0x00000170u && Words[2] == 0x00000000u,
        "registers: contents0 0x000a0100, contents1 0x00000170, contents2 0x00000000 (platform.md)");
  Check(RkgDispAudioInfoFrame(8u, Info) == RKG_DISP_AUDIO_INFO_OK && Info[4] == 0x07u,
        "8 channels: PB1 low bits = 7 (channel count minus one)");
  Sum = 0;
  for (I = 0; I < RKG_DISP_AUDIO_INFO_BYTES; I++) {
    Sum += Info[I];
  }
  Check((Sum & 0xFFu) == 0u, "8 channel infoframe checksum is recomputed");
  Check(RkgDispAudioInfoFrame(0u, Info) == RKG_DISP_AUDIO_INFO_CHANNELS &&
        RkgDispAudioInfoFrame(9u, Info) == RKG_DISP_AUDIO_INFO_CHANNELS &&
        RkgDispAudioInfoFrame(2u, NULL) == RKG_DISP_AUDIO_INFO_PARAM,
        "0 and 9 channels rejected, null output is a parameter reason");
  Check(strcmp(RkgDispAudioInfoFrameName(RKG_DISP_AUDIO_INFO_CHANNELS), "unknown") != 0 &&
        strcmp(RkgDispAudioInfoFrameName(RKG_DISP_AUDIO_INFO_COUNT), "unknown") == 0,
        "infoframe reasons have names; a value past the table prints \"unknown\"");

  // 打开条件：板上 CMU_STATUS 的四个读数——0x255 三路视频时钟与音频时钟都开（放行），0x25a / 0x24a / 0x26a
  // 各有一位视频时钟的 off 位（拒绝）。四个都是开发板实测读数。
  Check(RkgDispAudioOpenGate(CmuBoard[0], 148500u, 1u, 1u) == RKG_DISP_AUDIO_OPEN_OK,
        "board cmu_status 0x255 with cta basic audio: open (all four clock off bits are 0)");
  Ok = 1;
  for (I = 1; I < 4u; I++) {
    if (RkgDispAudioOpenGate(CmuBoard[I], 148500u, 1u, 1u) != RKG_DISP_AUDIO_OPEN_CLOCKS) {
      Ok = 0;
      printf("    board cmu_status 0x%08x should stay closed (a video clock off bit is set)\n", CmuBoard[I]);
    }
  }
  Check(Ok, "board cmu_status 0x25a / 0x24a / 0x26a: refused, each has a video clock off bit set");
  Check(RkgDispAudioOpenGate(0x255u | 0x02u, 148500u, 1u, 1u) == RKG_DISP_AUDIO_OPEN_CLOCKS &&
        RkgDispAudioOpenGate(0x255u | 0x08u, 148500u, 1u, 1u) == RKG_DISP_AUDIO_OPEN_CLOCKS &&
        RkgDispAudioOpenGate(0x255u | 0x20u, 148500u, 1u, 1u) == RKG_DISP_AUDIO_OPEN_CLOCKS &&
        RkgDispAudioOpenGate(0x255u | 0x80u, 148500u, 1u, 1u) == RKG_DISP_AUDIO_OPEN_CLOCKS,
        "each of the three video clocks and the audio clock (bit1/3/5/7) alone keeps audio closed");
  Check(RkgDispAudioOpenGate(0x255u, 0u, 1u, 1u) == RKG_DISP_AUDIO_OPEN_NO_LINK &&
        RkgDispAudioOpenGate(0x255u, 148500u, 0u, 1u) == RKG_DISP_AUDIO_OPEN_NO_CTA &&
        RkgDispAudioOpenGate(0x255u, 148500u, 1u, 0u) == RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO,
        "no link, no cta extension and no basic audio are three separate reasons");

  // 第一个口的打开条件用板上真实输入：Linkr 的 EDID（第一个口接的显示器）CTA 头有扩展块但不声明基本音频，
  // 148 500 kHz 的字符率下应跳过，写入计划一笔都不产出；时钟未开时用板上 CMU_STATUS 0x25a 同样跳过。
  {
    uint32_t HasCta = 0;
    uint32_t BasicAudio = 1;

    Check(RkgDispEldCtaAudio(kEdidLinkr, sizeof(kEdidLinkr), &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
          HasCta == 1u && BasicAudio == 0u,
          "linkr (the display on the first port): cta present, basic audio not declared (board edid)");
    Check(RkgDispAudioOpenGate(0x255u, 148500u, HasCta, BasicAudio) == RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO,
          "port 0 with linkr at 148500 khz: the open condition says no basic audio");
    memset(Plan, 0xA5, sizeof(Plan));
    Count = 0xFFFFFFFFu;
    Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO, 148500u, 48000u, 16u, 2u, Plan,
                                RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_GATE && Count == 0u &&
          Plan[0].Off == 0xA5A5A5A5u,
          "port 0 with linkr: no audio register write is planned, the plan is untouched (count 0)");
    Check(RkgDispAudioOpenGate(0x25Au, 148500u, 1u, 1u) == RKG_DISP_AUDIO_OPEN_CLOCKS,
          "port 0 with the board's cmu_status 0x25a: the open condition says a video clock is off");
    memset(Plan, 0xA5, sizeof(Plan));
    Count = 0xFFFFFFFFu;
    Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_CLOCKS, 148500u, 48000u, 16u, 2u, Plan,
                                RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_GATE && Count == 0u &&
          Plan[3].Off == 0xA5A5A5A5u,
          "port 0 with a clock off: no audio register write is planned, the plan is untouched (count 0)");
  }
  Bad = 0;
  for (I = 0; I < RKG_DISP_AUDIO_OPEN_COUNT; I++) {
    if (strcmp(RkgDispAudioOpenName(I), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0 && strcmp(RkgDispAudioOpenName(RKG_DISP_AUDIO_OPEN_COUNT), "unknown") == 0,
        "every open reason 0..5 has a name; a value past the table prints \"unknown\"");

  // 关闭计划（Linux 主线 dw_hdmi_qp_bridge_clear_audio_infoframe）：一笔读改写 PKTSCHED_PKT_EN，清 ACR、AUDS、AUDI
  memset(Plan, 0xA5, sizeof(Plan));
  Count = 0xFFFFFFFFu;
  Check(RkgDispAudioClosePlan(Plan, RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_OK && Count == 1u &&
            Plan[0].Off == 0xAA8u && Plan[0].Val == 0u &&
            Plan[0].Mask == ((1u << 1) | (1u << 2) | (1u << 15)) && Plan[0].Mask != RKG_DISP_AUDIO_WRITE_FULL,
        "close plan: one read-modify-write of pktsched_pkt_en 0xaa8 clearing acr (bit1), auds (bit2) and audi (bit15)");
  Check(RkgDispAudioClosePlan(NULL, 1u, &Count) == RKG_DISP_AUDIO_CFG_PARAM && Count == 0u &&
            RkgDispAudioClosePlan(Plan, 0u, &Count) == RKG_DISP_AUDIO_CFG_PARAM,
        "close plan with no buffer or no room: refused, count 0");
  // 什么时候关：显示器不收音频（没有 EDID、没有 CTA、没声明基本音频）或这档字符率配不出音频时关；本口没点亮、
  // 时钟关着时不访问控制器；已确知关着时不再写
  Check(RkgDispAudioCloseWant(RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO, 0u) == 1u &&
            RkgDispAudioCloseWant(RKG_DISP_AUDIO_OPEN_NO_CTA, 0u) == 1u &&
            RkgDispAudioCloseWant(RKG_DISP_AUDIO_OPEN_NO_EDID, 0u) == 1u &&
            RkgDispAudioCloseWant(RKG_DISP_AUDIO_OPEN_COUNT + RKG_DISP_AUDIO_CFG_RATE, 0u) == 1u,
        "close wanted: no basic audio (linkr), no cta, no edid yet, or a rate the plan refuses");
  Check(RkgDispAudioCloseWant(RKG_DISP_AUDIO_OPEN_NO_LINK, 0u) == 0u &&
            RkgDispAudioCloseWant(RKG_DISP_AUDIO_OPEN_CLOCKS, 0u) == 0u &&
            RkgDispAudioCloseWant(RKG_DISP_AUDIO_OPEN_OK, 0u) == 0u &&
            RkgDispAudioCloseWant(RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO, 1u) == 0u,
        "close not wanted: no link, a clock off (cmu_status 0x25a on the board), open ok, or already known closed");

  // 配置顺序的写入计划：条件不满足时一笔都不写；满足时按 platform.md 第 2～8 步的次序与取值写 14 笔。
  // 第 1 步的 0x040 不在计划里；0x82C、0xE60、0xE64、0xC20～0xC28 是只写寄存器，必须整字写、不读。
  memset(Plan, 0xA5, sizeof(Plan));
  Count = 0xFFFFFFFFu;
  Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_NO_LINK, 148500u, 48000u, 16u, 2u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_GATE &&
        Count == 0u && Plan[0].Off == 0xA5A5A5A5u,
        "the open gate failing (no link) writes nothing: count 0 and the plan is untouched");
  Bad = 0;
  for (I = 1; I < RKG_DISP_AUDIO_OPEN_COUNT; I++) {
    memset(Plan, 0xA5, sizeof(Plan));
    Count = 0xFFFFFFFFu;
    if (RkgDispAudioWritePlan(I, 148500u, 48000u, 16u, 2u, Plan, RKG_DISP_AUDIO_WRITE_MAX, &Count) !=
          RKG_DISP_AUDIO_CFG_GATE ||
        Count != 0u || Plan[3].Off != 0xA5A5A5A5u) {
      Bad++;
    }
  }
  Check(Bad == 0, "each of the five open failures leaves the plan untouched and the count 0");

  // 1080p60 8 位的字符率是 148 500 kHz：N 6144、CTS 148 500。逐笔核对次序、掩码与取值。
  memset(Plan, 0, sizeof(Plan));
  Count = 0;
  Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 148500u, 48000u, 16u, 2u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_OK && Count == 14u,
        "1080p60 / 48 khz: 14 write steps from platform.md step 2 to step 8");
  Check(Plan[0].Off == 0xAA8u && Plan[0].Mask == 0x8006u && Plan[0].Val == 0u &&
        Plan[1].Off == 0x82Cu && Plan[1].Mask == RKG_DISP_AUDIO_WRITE_FULL && Plan[1].Val == 1u &&
        Plan[2].Off == 0x820u && Plan[2].Mask == 0x070010F7u && Plan[2].Val == 0x15u,
        "steps 2-4: clear acr/auds/audi, clear the fifo with a full write, i2s + line 0 + fifo auto clear");
  Check(Plan[3].Off == 0xE40u && Plan[3].Mask == 0x000FFFFFu && Plan[3].Val == 6144u &&
        Plan[4].Off == 0xE44u && Plan[4].Mask == 0x00FFFFF2u && Plan[4].Val == ((148500u << 4) | 2u),
        "step 5: n 6144 in acr_control0 and cts 148500 with the override bit in acr_control1");
  Check(Plan[5].Off == 0xE60u && Plan[5].Mask == RKG_DISP_AUDIO_WRITE_FULL && Plan[5].Val == 0x00000004u &&
        Plan[6].Off == 0xE64u && Plan[6].Mask == RKG_DISP_AUDIO_WRITE_FULL && Plan[6].Val == 0x00000202u &&
        Plan[7].Off == 0xE20u && Plan[7].Mask == 0x00001001u && Plan[7].Val == 0x00001001u,
        "step 6: channel status 0x04 / 0x0202, then chstatus override and parity force");
  Check(Plan[8].Off == 0xC20u && Plan[8].Mask == RKG_DISP_AUDIO_WRITE_FULL && Plan[8].Val == 0x000A0100u &&
        Plan[9].Off == 0xC24u && Plan[9].Mask == RKG_DISP_AUDIO_WRITE_FULL && Plan[9].Val == 0x00000170u &&
        Plan[10].Off == 0xC28u && Plan[10].Mask == RKG_DISP_AUDIO_WRITE_FULL && Plan[10].Val == 0x00000000u,
        "step 7a: the audio infoframe words 0x000a0100 / 0x00000170 / 0x00000000");
  Check(Plan[11].Off == 0xAA8u && Plan[11].Mask == 0x8102u && Plan[11].Val == 0x8102u &&
        Plan[12].Off == 0xAA8u && Plan[12].Mask == 0x0004u && Plan[12].Val == 0x0004u &&
        Plan[13].Off == 0x044u && Plan[13].Mask == 0x00000400u && Plan[13].Val == 0u,
        "steps 7b-8: acr/audi/amd then auds, then clear global_swdisable bit10");

  // Pixio 的 241 700（表外，整数 CTS）与 297 000（规范表）：两档的 CTS 都带覆盖位固定写入。
  Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 241700u, 48000u, 16u, 2u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_OK && Count == 14u &&
        Plan[3].Val == 6144u && Plan[4].Val == ((241700u << 4) | 2u),
        "241700 khz: n 6144 from the off-table rule, cts 241700 with the override bit");
  Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 297000u, 48000u, 16u, 2u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_OK &&
        Plan[3].Val == 5120u && Plan[4].Val == ((247500u << 4) | 2u),
        "297000 khz: n 5120 and cts 247500 from the spec table, with the override bit");

  // 0x040 一笔都不写；只写寄存器全部是整字写；其余项可读改写；偏移在第一页内、四字节对齐。
  Bad = 0;
  for (I = 0; I < Count; I++) {
    uint32_t Off = Plan[I].Off;
    uint32_t WriteOnly = (Off == 0x82Cu || Off == 0xE60u || Off == 0xE64u || Off == 0xC20u ||
                          Off == 0xC24u || Off == 0xC28u);

    if (Off == 0x040u || Off >= 0x1000u || (Off & 3u) != 0u ||
        (WriteOnly != 0u && Plan[I].Mask != RKG_DISP_AUDIO_WRITE_FULL) ||
        (WriteOnly == 0u && Plan[I].Mask == RKG_DISP_AUDIO_WRITE_FULL)) {
      Bad++;
      printf("    plan step %u: offset 0x%03x mask 0x%08x is not the expected kind\n", I, Off, Plan[I].Mask);
    }
  }
  Check(Bad == 0, "no step writes 0x040; write-only offsets are full writes; every other step is a read-modify-write");

  // 拒因：参数、容量、字符率、采样率、字长、声道数；只取笔数时 Out 为空仍回 14。
  Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 148500u, 48000u, 16u, 2u, Plan, 13u, &Count) ==
          RKG_DISP_AUDIO_CFG_PARAM && Count == 0u &&
        RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 0u, 48000u, 16u, 2u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_CHAR &&
        RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 148500u, 44100u, 16u, 2u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_RATE &&
        RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 148500u, 48000u, 24u, 2u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_WIDTH &&
        RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 148500u, 48000u, 16u, 8u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_INFO,
        "too small a buffer, char rate 0, 44.1 khz, 24 bit and 8 channels: five separate reasons");
  Count = 0;
  Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 148500u, 48000u, 16u, 2u, NULL, 0u, &Count) ==
          RKG_DISP_AUDIO_CFG_OK && Count == 14u,
        "a null plan buffer still returns the count 14 (count only)");
  Bad = 0;
  for (I = 0; I < RKG_DISP_AUDIO_CFG_COUNT; I++) {
    if (strcmp(RkgDispAudioCfgName(I), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0 && strcmp(RkgDispAudioCfgName(RKG_DISP_AUDIO_CFG_COUNT), "unknown") == 0,
        "every write-plan reason 0..6 has a name; a value past the table prints \"unknown\"");
  Check(strcmp(RkgDispAudioCfgSkipName(RKG_DISP_AUDIO_OPEN_NO_CTA),
               RkgDispAudioOpenName(RKG_DISP_AUDIO_OPEN_NO_CTA)) == 0 &&
        strcmp(RkgDispAudioCfgSkipName(RKG_DISP_AUDIO_OPEN_COUNT + RKG_DISP_AUDIO_CFG_CHAR),
               RkgDispAudioCfgName(RKG_DISP_AUDIO_CFG_CHAR)) == 0,
        "the skip line names both the open reasons and the write-plan reasons");

  // 跳过行带对象与取值：口、CMU_STATUS、字符率、EDID 状态与两项音频判定。
  snprintf(Log, sizeof(Log), RKG_DISP_AUDIO_CFG_SKIP_FMT, 1ul,
           RkgDispAudioCfgSkipName(RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO), 0x255ul, 148500u, 1ul, 384ul, 1u, 0u, 1ul);
  Check(strstr(Log, "cta header declares no basic audio") != NULL &&
        strstr(Log, "cmu_status 0x00000255") != NULL && strstr(Log, "char_rate_khz 148500") != NULL &&
        strstr(Log, "no audio register was written") != NULL,
        "the skip line names the reason and the values (port, cmu_status, char rate, edid, cta, basic audio)");

  // 只读记录的时钟守卫：历史板上 6.144 MHz 配置拒绝；测试表 _INI 推导的 12.288 MHz 配置放行。
  Check(RkgDispAudioDumpGate(&OldClock) == RKG_DISP_AUDIO_DUMP_SEL144,
        "board's 6.144 mhz clock sample: refused at clksel_con144 (not aupll)");
  Check(RkgDispAudioDumpGate(&NewClock) == RKG_DISP_AUDIO_DUMP_OK,
        "acpi _ini-derived 12.288 mhz clock sample: the read-only dump is allowed");
  Check(((OldClock.Sel144 & ~RKG_DISP_AUDIO_SEL144_MASK) | RKG_DISP_AUDIO_SEL144_WANT) == NewClock.Sel144 &&
        OldClock.Sel144 == 0x00000004u && NewClock.Frac145 == RKG_DISP_AUDIO_FRAC145_WANT &&
        ((OldClock.Sel146 & ~RKG_DISP_AUDIO_SEL146_MASK) | RKG_DISP_AUDIO_SEL146_WANT) == NewClock.Sel146,
        "the new sample applies the acpi hiword writes to the measured old selector values");
  S = NewClock;
  S.CmuStatus |= RKG_DISP_AUDIO_CMU_AUDCLK_OFF;
  Check(RkgDispAudioDumpGate(&S) == RKG_DISP_AUDIO_DUMP_CMU,
        "cmu_status bit7 alone refuses the dump: the controller reports audio clock off");
  Ok = 1;
  for (I = 0; I < 3u; I++) {
    S = NewClock;
    S.Gate62 |= 0x2000u << I;
    if (RkgDispAudioDumpGate(&S) != RKG_DISP_AUDIO_DUMP_GATE) {
      Ok = 0;
    }
  }
  Check(Ok, "each i2s6 tx source/frac/mclk gate bit13/14/15 alone refuses the dump");
  S = NewClock;
  S.Reset62 = RKG_DISP_AUDIO_RESET62_MASK;
  Check(RkgDispAudioDumpGate(&S) == RKG_DISP_AUDIO_DUMP_RESET,
        "softrst_con62 bit15 refuses the dump while i2s6 tx mclk is in reset");
  S = NewClock;
  S.Sel144 = OldClock.Sel144;
  Check(RkgDispAudioDumpGate(&S) == RKG_DISP_AUDIO_DUMP_SEL144,
        "clksel_con144 gpll instead of aupll is a separate reason");
  S = NewClock;
  S.Frac145 = OldClock.Frac145;
  Check(RkgDispAudioDumpGate(&S) == RKG_DISP_AUDIO_DUMP_FRAC145,
        "clksel_con145 64/12375 instead of 1/64 is a separate reason");
  S = NewClock;
  S.Sel146 &= ~RKG_DISP_AUDIO_SEL146_MASK;
  Check(RkgDispAudioDumpGate(&S) == RKG_DISP_AUDIO_DUMP_SEL146 &&
        RkgDispAudioDumpGate(NULL) == RKG_DISP_AUDIO_DUMP_PARAM,
        "clksel_con146 not selecting frac and a null snapshot have separate reasons");
  Bad = 0;
  for (I = 0; I < RKG_DISP_AUDIO_DUMP_COUNT; I++) {
    if (strcmp(RkgDispAudioDumpName(I), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0 && strcmp(RkgDispAudioDumpName(RKG_DISP_AUDIO_DUMP_COUNT), "unknown") == 0,
        "every dump reason has a name; a value past the table prints \"unknown\"");

  // 只读记录的表：12 项、与 platform.md 的表去掉 0x040 与 0x82C 后逐项相同
  Check(RKG_DISP_AUDIO_COUNT(RkgDispAudioRegs) == 12u && RkgDispAudioRegs[0].Off == 0x044u &&
        RkgDispAudioRegs[11].Off == 0xE64u,
        "the read-only list has 12 registers, global_swdisable first and audpkt_chstatus_ovr1 last");
  Bad = 0;
  for (I = 0; I < 12u; I++) {
    if (RkgDispAudioRegListed(RegOff[I]) == 0u || RkgDispAudioRegs[I].Off != RegOff[I]) {
      Bad++;
      printf("    0x%03x is missing or out of order in the read-only list\n", RegOff[I]);
    }
  }
  Check(Bad == 0, "every offset of platform.md is in the read-only list, in table order");
  Check(RkgDispAudioRegListed(0x040u) == 0u && RkgDispAudioRegListed(0x82Cu) == 0u,
        "0x040 (global_swreset_request) and 0x82c (audio_interface_control0) are not in the list: both are write-only");
  Bad = 0;
  for (I = 0; I < RKG_DISP_AUDIO_COUNT(RkgDispAudioRegs); I++) {
    if (RkgDispAudioRegs[I].Off >= 0x1000u || (RkgDispAudioRegs[I].Off & 3u) != 0u ||
        RkgDispAudioRegs[I].Name == NULL) {
      Bad++;
    }
  }
  Check(Bad == 0, "all 12 offsets are in the first page and 4-byte aligned, each with a name");

  // 守卫的六项：任一项不满足时一项都不读，全部满足时按表的次序恰好读 12 项。
  memset(Idx, 0xA5, sizeof(Idx));
  N = RkgDispAudioDumpList(RKG_DISP_AUDIO_DUMP_OK, Idx);
  Bad = 0;
  for (I = 0; I < N; I++) {
    if (Idx[I] != I) {
      Bad++;
    }
  }
  Check(N == 12u && Bad == 0, "the guard passes: exactly 12 reads in table order");
  Check(RkgDispAudioDumpList(RKG_DISP_AUDIO_DUMP_OK, NULL) == 12u,
        "a null index buffer still returns the count 12");
  Bad = 0;
  for (I = 0; I < 6u; I++) {
    memset(Idx, 0xA5, sizeof(Idx));
    if (RkgDispAudioDumpList(GateFail[I], Idx) != 0u || Idx[0] != 0xA5A5A5A5u) {
      Bad++;
    }
  }
  Check(Bad == 0 && RkgDispAudioDumpList(RKG_DISP_AUDIO_DUMP_PARAM, NULL) == 0u,
        "each of the six guard failures and a null snapshot read nothing");

  // 首行与跳过行：首行写明 12 项与两个不读的偏移，跳过行保留守卫原因。
  snprintf(Log, sizeof(Log), RKG_DISP_AUDIO_DUMP_INTRO_FMT);
  Check(strcmp(Log, "disp.audio: port 1 first lightup: read 12 selected audio registers once before any "
                    "audio write (no register is written; 0x040 and 0x82c are never read)") == 0,
        "the first line names 12 registers and says 0x040 and 0x82c are never read");
  snprintf(Log, sizeof(Log), RKG_DISP_AUDIO_DUMP_SKIP_FMT,
           RkgDispAudioDumpName(RKG_DISP_AUDIO_DUMP_SEL144), OldClock.CmuStatus, OldClock.Sel144,
           OldClock.Frac145, OldClock.Sel146, OldClock.Gate62, OldClock.Reset62);
  Check(strstr(Log, "skip audio register dump: clksel_con144 does not select aupll with integer divisor 1") != NULL &&
        strstr(Log, "no audio register was read") != NULL,
        "a failing guard keeps the skip line with its reason");
}

// =====================================================================================================================
// DSP-AUD-ELD eld：由 EDID 的 CTA 扩展块造 ELD 与基本音频判定
// =====================================================================================================================

// 构造样本用：重算一个 128 字节 EDID 块结尾的校验和（块内字节和按 256 取模为 0）。
static void
HostEdidFixChecksum (uint8_t *Block)
{
  uint32_t I;
  uint32_t Sum = 0;

  Block[127] = 0;
  for (I = 0; I < 128u; I++) {
    Sum += Block[I];
  }
  Block[127] = (uint8_t)(0u - Sum);
}

// 三份板上真实 EDID 的 ELD 期望值。字节位置取自 drm_eld.h：0 版本（2 << 3）、2 基线块长度（双字数）、
// 4 CTA 修订号 << 5 | 名字长度、5 SAD 数 << 4（连接类型 HDMI = 0）、7 扬声器分配、16～19 厂商与产品码、
// 20 起显示器名与 3 字节一个的 SAD。名字按 EDID 描述符的原样字节复制，只截到 0x0A 或 13 字节；
// SAMZHE 的描述符补了 7 个空格、正好 13 字节，没有 0x0A，Linux 也把 13 个字节原样当作名字。
static const uint8_t kEldLinkr[36] = {
    0x10, 0x00, 0x08, 0x00, 0x6D, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x48, 0x98, 0x04, 0x04,
    'L', 'i', 'n', 'k', 'r', ' ', '1', '0', '8', '0', 'P', '6', '0',
    0x00, 0x00, 0x00,
};

static const uint8_t kEldSamzhe[36] = {
    0x10, 0x00, 0x08, 0x00, 0x6D, 0x10, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x54, 0xF2, 0xFF, 0xFF,
    'S', 'A', 'M', 'Z', 'H', 'E', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
    0x09, 0x07, 0x07,
};

static const uint8_t kEldPixio[36] = {
    0x10, 0x00, 0x08, 0x00, 0x6A, 0x10, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x43, 0x0F, 0x00, 0x27,
    'P', 'X', '2', '7', 'U', ' ', 'W', 'a', 'v', 'e',
    0x09, 0x17, 0x07,
    0x00, 0x00, 0x00,
};

void
TestEld (void)
{
  uint8_t                 Eld[RKG_DISP_ELD_BYTES];
  uint8_t                 EldDp[RKG_DISP_ELD_BYTES];
  uint8_t                 Edid[256];
  uint8_t                *Block;
  RKG_DISP_ELD_INFO       Info;
  RKG_DISP_ELD_INFO       DpInfo;
  RKG_DISP_AUDIO_STATUS   S;
  RKG_DISP_AUDIO_MSG      Msg;
  GUID                    Cid;
  uint32_t                HasCta;
  uint32_t                BasicAudio;
  uint32_t                Why;
  uint32_t                I;
  uint32_t                Bad;

  Section("DSP-AUD-ELD eld");

  // ---- 三份板上真实 EDID：Linkr（第一个口，没有音频块）、SAMZHE、Pixio
  memset(Eld, 0xA5, sizeof(Eld));
  memset(&Info, 0xEE, sizeof(Info));
  Check(RkgDispEldBuild(kEdidLinkr, sizeof(kEdidLinkr), Eld, &Info) == RKG_DISP_ELD_OK &&
        memcmp(Eld, kEldLinkr, sizeof(kEldLinkr)) == 0 && Info.Length == 36u && Info.Mnl == 13u &&
        Info.HasCta == 1u && Info.CtaRevision == 3u && Info.BasicAudio == 0u && Info.SadCount == 0u &&
        Info.SpeakerAlloc == 0u,
        "linkr: 36 bytes, name 13, cta rev 3, no basic audio, no sad, no speaker (the whole 36 bytes match)");
  Bad = 0;
  for (I = sizeof(kEldLinkr); I < RKG_DISP_ELD_BYTES; I++) {
    if (Eld[I] != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0, "linkr: the buffer past the 36 valid bytes is cleared to 0");

  memset(Eld, 0xA5, sizeof(Eld));
  Check(RkgDispEldBuild(kEdidSamzhe, sizeof(kEdidSamzhe), Eld, &Info) == RKG_DISP_ELD_OK &&
        memcmp(Eld, kEldSamzhe, sizeof(kEldSamzhe)) == 0 && Info.Length == 36u && Info.Mnl == 13u &&
        Info.BasicAudio == 1u && Info.SadCount == 1u && Info.SpeakerAlloc == 0x01u,
        "samzhe: 36 bytes, one sad 09 07 07, speaker 0x01, name 13 (samzhe plus seven spaces)");

  memset(Eld, 0xA5, sizeof(Eld));
  Check(RkgDispEldBuild(kEdidPixio, sizeof(kEdidPixio), Eld, &Info) == RKG_DISP_ELD_OK &&
        memcmp(Eld, kEldPixio, sizeof(kEldPixio)) == 0 && Info.Length == 36u && Info.Mnl == 10u &&
        Info.BasicAudio == 1u && Info.SadCount == 1u && Info.SpeakerAlloc == 0x01u,
        "pixio: 36 bytes, name 10 (px27u wave, ended by 0x0a), one sad 09 17 07, speaker 0x01");

  // 连接类型是 HDMI（字节 5 的低四位为 0），版本是 2，SAD 数与基线块长度互相吻合
  Check((kEldPixio[5] & 0x0Cu) == 0u && (kEldPixio[0] >> 3) == 2u &&
        kEldPixio[2] == (uint8_t)((16u + 10u + 3u + 3u) / 4u),
        "eld layout: version 2, conn type hdmi (0), baseline length = ceil((16 + mnl + 3 * sad) / 4)");

  // ---- 基本音频判定（音频包的门判与 ELD 共用）：只有 CTA 头的 bit6 算数，音频数据块不算
  Check(RkgDispEldCtaAudio(kEdidLinkr, sizeof(kEdidLinkr), &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
        HasCta == 1u && BasicAudio == 0u,
        "linkr has a cta block but its header does not declare basic audio (despite no audio block either)");
  Check(RkgDispEldCtaAudio(kEdidSamzhe, sizeof(kEdidSamzhe), &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
        HasCta == 1u && BasicAudio == 1u &&
        RkgDispEldCtaAudio(kEdidPixio, sizeof(kEdidPixio), &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
        HasCta == 1u && BasicAudio == 1u,
        "samzhe and pixio declare basic audio (cta header byte 3 bit6: 0xf4 and 0x71)");

  // ---- 只有基础块（去掉 CTA 扩展块）：HasCta 0、修订 0、没有 SAD，名字仍从基础块取
  memcpy(Edid, kEdidPixio, 128u);
  Edid[126] = 0u;
  HostEdidFixChecksum(Edid);
  memset(Eld, 0xA5, sizeof(Eld));
  Check(RkgDispEldBuild(Edid, 128u, Eld, &Info) == RKG_DISP_ELD_OK && Info.HasCta == 0u &&
        Info.CtaRevision == 0u && Info.BasicAudio == 0u && Info.SadCount == 0u && Info.Mnl == 10u &&
        Info.Length == 32u && Eld[2] == 7u && Eld[4] == 0x0Au && Eld[5] == 0u &&
        memcmp(&Eld[16], &kEdidPixio[8], 4u) == 0 && memcmp(&Eld[20], "PX27U Wave", 10u) == 0,
        "base block only: no cta, revision 0, name 10 from the base block, 32 bytes (16 + 10 rounded up)");
  Check(RkgDispEldCtaAudio(Edid, 128u, &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
        HasCta == 0u && BasicAudio == 0u,
        "base block only: the audio gate sees no cta and no basic audio");

  // ---- 显示器名只在 CTA 块的 DTD 区：把基础块的 0xFC 置为哑描述符，在 CTA 的 DTD 区放 0xFC "HDMI"
  memcpy(Edid, kEdidPixio, 256u);
  Edid[108 + 3] = 0x10u;
  HostEdidFixChecksum(Edid);
  Block = Edid + 128;
  Block[63 + 0] = 0x00u;
  Block[63 + 1] = 0x00u;
  Block[63 + 2] = 0x00u;
  Block[63 + 3] = 0xFCu;
  Block[63 + 4] = 0x00u;
  memcpy(&Block[63 + 5], "HDMI\x0A", 5u);
  HostEdidFixChecksum(Block);
  memset(Eld, 0xA5, sizeof(Eld));
  Check(RkgDispEldBuild(Edid, 256u, Eld, &Info) == RKG_DISP_ELD_OK && Info.Mnl == 4u && Info.Length == 28u &&
        memcmp(&Eld[20], "HDMI", 4u) == 0 && memcmp(&Eld[24], &kEldPixio[30], 3u) == 0,
        "name in the cta dtd area: 0xFC there wins when the base block has none, name 4, sad moved to byte 24");

  // ---- 基础块与 CTA 的 DTD 区各有一处 0xFC：遍历完全部描述符，后命中的覆盖先命中的（Linux get_monitor_name 如此）
  memcpy(Edid, kEdidPixio, 256u);
  Block = Edid + 128;
  Block[63 + 0] = 0x00u;
  Block[63 + 1] = 0x00u;
  Block[63 + 2] = 0x00u;
  Block[63 + 3] = 0xFCu;
  Block[63 + 4] = 0x00u;
  memcpy(&Block[63 + 5], "HDMI\x0A", 5u);
  HostEdidFixChecksum(Block);
  memset(Eld, 0xA5, sizeof(Eld));
  Check(RkgDispEldBuild(Edid, 256u, Eld, &Info) == RKG_DISP_ELD_OK && Info.Mnl == 4u && Info.Length == 28u &&
        memcmp(&Eld[20], "HDMI", 4u) == 0 && memcmp(&Eld[24], &kEldPixio[30], 3u) == 0,
        "0xfc in both the base block and the cta dtd area: the last one wins, name 4, sad moved to byte 24");

  // ---- 同一处 0xFC 的 pad1（字节 2）不为 0：不是显示描述符，回落到基础块的名字 "PX27U Wave"
  Block[63 + 2] = 0x01u;
  HostEdidFixChecksum(Block);
  memset(Eld, 0xA5, sizeof(Eld));
  Check(RkgDispEldBuild(Edid, 256u, Eld, &Info) == RKG_DISP_ELD_OK && Info.Mnl == 10u && Info.Length == 36u &&
        memcmp(&Eld[20], "PX27U Wave", 10u) == 0,
        "a name descriptor with a nonzero pad1 (byte 2) is skipped, so the base block name is used");

  // ---- 音频块超过 15 个 SAD：两个块共 18 个，只写前 15 个；扬声器分配块在最后
  memcpy(Edid, kEdidLinkr, sizeof(Edid));
  Block = Edid + 128;
  memset(Block, 0, 128u);
  Block[0] = 0x02u;                       // CTA 扩展块
  Block[1] = 3u;                          // 修订 3：有数据块集合
  Block[2] = 64u;                         // d = 64：DTD 区从 64 起
  Block[3] = 0x71u;                       // 基本音频，1 个 native DTD
  Block[4] = 0x3Bu;                       // 音频数据块，27 字节 = 9 个 SAD
  for (I = 0; I < 27u; I++) {
    Block[5u + I] = (uint8_t)(0x10u + I);
  }
  Block[32] = 0x3Bu;                      // 第二个音频数据块，27 字节
  for (I = 0; I < 27u; I++) {
    Block[33u + I] = (uint8_t)(0x40u + I);
  }
  Block[60] = 0x83u;                      // 扬声器分配数据块，3 字节
  Block[61] = 0x01u;
  HostEdidFixChecksum(Block);
  memset(Eld, 0xA5, sizeof(Eld));
  Check(RkgDispEldBuild(Edid, sizeof(Edid), Eld, &Info) == RKG_DISP_ELD_OK && Info.SadCount == 15u &&
        Info.Length == 80u && Eld[2] == 19u && Eld[5] == 0xF0u && Eld[7] == 0x01u,
        "18 sads in two audio blocks: only the first 15 are written, baseline 19 dwords, 80 bytes, speaker 0x01");
  Check(Eld[33] == 0x10u && Eld[33 + 26] == 0x2Au && Eld[33 + 27] == 0x40u && Eld[33 + 44] == 0x51u &&
        Eld[78] == 0x00u && Eld[79] == 0x00u,
        "sads keep the source order across the two blocks; the 16th and later sads are dropped");

  // ---- 拒绝：没有 EDID、不足一个块、空缓冲指针
  memset(Eld, 0xA5, sizeof(Eld));
  memset(&Info, 0xEE, sizeof(Info));
  Check(RkgDispEldBuild(NULL, 0u, Eld, &Info) == RKG_DISP_ELD_NO_EDID && Info.Length == 0u,
        "null edid: no-edid reason and a zero length");
  Bad = 0;
  for (I = 0; I < RKG_DISP_ELD_BYTES; I++) {
    if (Eld[I] != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0, "null edid: the buffer is cleared");
  Check(RkgDispEldBuild(kEdidLinkr, 127u, Eld, &Info) == RKG_DISP_ELD_NO_EDID,
        "127 bytes (short of one block): no-edid reason");
  Check(RkgDispEldBuild(kEdidLinkr, sizeof(kEdidLinkr), NULL, &Info) == RKG_DISP_ELD_PARAM,
        "null output buffer: parameter reason");
  Check(RkgDispEldBuild(kEdidLinkr, sizeof(kEdidLinkr), Eld, NULL) == RKG_DISP_ELD_OK,
        "a null info is allowed: the bytes are still built");
  HasCta = 1u;
  BasicAudio = 1u;
  Check(RkgDispEldCtaAudio(NULL, 0u, &HasCta, &BasicAudio) == RKG_DISP_ELD_NO_EDID && HasCta == 0u &&
        BasicAudio == 0u,
        "null edid: both audio flags come back 0");

  // ---- 连接类型：Pixio 与 SAMZHE 的板上真实 EDID 各按 HDMI 与 DP 造一份 ELD，两份只有字节 5 的 bit3:2 不同
  // （HDMI 00、DP 01）。取值照 Linux：DRM_ELD_CONN_TYPE_HDMI / DRM_ELD_CONN_TYPE_DP（include/drm/drm_eld.h），
  // DP 连接器写后者 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5767-5769]。基线块长度、SAD 数、
  // 显示器名与扬声器分配都不随连接类型改。DP 口的 EDID 还没有取到（要等 DP 显示器出图），这三份都是两个 HDMI 口上
  // 实测的那几份。
  for (I = 0; I < 2u; I++) {
    const uint8_t    *Src = (I == 0u) ? kEdidPixio : kEdidSamzhe;
    uint32_t          Len = (I == 0u) ? (uint32_t)sizeof(kEdidPixio) : (uint32_t)sizeof(kEdidSamzhe);
    RKG_DISP_ELD_INFO Hdmi;
    RKG_DISP_ELD_INFO Dp;
    uint32_t          Diff = 0u;
    uint32_t          DiffAt = 0u;
    uint32_t          J;

    memset(Eld, 0xA5, sizeof(Eld));
    memset(EldDp, 0x5A, sizeof(EldDp));
    memset(&Hdmi, 0xEE, sizeof(Hdmi));
    memset(&Dp, 0xEE, sizeof(Dp));
    Check(RkgDispEldBuildEx(Src, Len, RKG_DISP_ELD_CONN_TYPE_HDMI, Eld, &Hdmi) == RKG_DISP_ELD_OK &&
          RkgDispEldBuildEx(Src, Len, RKG_DISP_ELD_CONN_TYPE_DP, EldDp, &Dp) == RKG_DISP_ELD_OK,
          "%s: both connection types build an eld", (I == 0u) ? "pixio" : "samzhe");
    for (J = 0; J < RKG_DISP_ELD_BYTES; J++) {
      if (Eld[J] != EldDp[J]) {
        Diff++;
        DiffAt = J;
      }
    }
    Check(Diff == 1u && DiffAt == 5u && (Eld[5] & 0x0Cu) == 0x00u && (EldDp[5] & 0x0Cu) == 0x04u &&
          (Eld[5] ^ EldDp[5]) == 0x04u,
          "%s: hdmi 0x%02x and dp 0x%02x differ in byte 5 bits 3:2 alone (%u byte(s) differ, last at %u)",
          (I == 0u) ? "pixio" : "samzhe", Eld[5], EldDp[5], Diff, DiffAt);
    Check(Hdmi.Length == Dp.Length && Hdmi.SadCount == Dp.SadCount && Hdmi.Mnl == Dp.Mnl &&
          Hdmi.BasicAudio == Dp.BasicAudio && Hdmi.SpeakerAlloc == Dp.SpeakerAlloc,
          "%s: the connection type changes no other eld field (length %u, sads %u)",
          (I == 0u) ? "pixio" : "samzhe", Dp.Length, Dp.SadCount);
  }

  // Linkr 的 EDID 没有音频：两种连接类型都只报显示器名（13 字节），SAD 数为 0，基线块长度 8 个双字
  memset(Eld, 0xA5, sizeof(Eld));
  memset(EldDp, 0x5A, sizeof(EldDp));
  Check(RkgDispEldBuildEx(kEdidLinkr, sizeof(kEdidLinkr), RKG_DISP_ELD_CONN_TYPE_HDMI, Eld, &Info) == RKG_DISP_ELD_OK &&
        RkgDispEldBuildEx(kEdidLinkr, sizeof(kEdidLinkr), RKG_DISP_ELD_CONN_TYPE_DP, EldDp, &DpInfo) ==
            RKG_DISP_ELD_OK &&
        Info.SadCount == 0u && DpInfo.SadCount == 0u && Info.Mnl == 13u && DpInfo.Mnl == 13u &&
        Info.Length == 36u && DpInfo.Length == 36u && Eld[5] == 0x00u && EldDp[5] == 0x04u &&
        memcmp(&Eld[20], "Linkr 1080P60", 13u) == 0 && memcmp(&EldDp[20], "Linkr 1080P60", 13u) == 0,
        "linkr (no audio): both connection types report the 13 byte name and no sad; only byte 5 bits 3:2 differ");
  Check(memcmp(Eld, EldDp, 5u) == 0 && memcmp(&Eld[6], &EldDp[6], RKG_DISP_ELD_BYTES - 6u) == 0,
        "linkr: every byte but 5 is the same between the hdmi and the dp eld");

  // 连接类型只认两种：其余取值按参数错误拒收，缓冲与信息结构都不动
  memset(EldDp, 0x5A, sizeof(EldDp));
  memset(&DpInfo, 0xEE, sizeof(DpInfo));
  Check(RkgDispEldBuildEx(kEdidPixio, sizeof(kEdidPixio), RKG_DISP_ELD_CONN_TYPE_COUNT, EldDp, &DpInfo) ==
            RKG_DISP_ELD_PARAM &&
        RkgDispEldBuildEx(kEdidPixio, sizeof(kEdidPixio), 3u, EldDp, &DpInfo) == RKG_DISP_ELD_PARAM &&
        EldDp[5] == 0x5Au && DpInfo.Length == 0xEEEEEEEEu,
        "connection type 2 and 3: parameter reason, the buffer and the info are left untouched");

  // ---- 口 2（DP0）的状态：接上、EDID 声明音频、音频已打开 → Flags 0x7；断开时即使输入都给 1 也是全 0
  (void)RkgDispEldBuildEx(kEdidPixio, sizeof(kEdidPixio), RKG_DISP_ELD_CONN_TYPE_DP, EldDp, &DpInfo);
  memset(&Cid, 0, sizeof(Cid));
  Cid.Data1 = 0x27A0B1C2u;
  RkgDispAudioStatusFrom(1u, DpInfo.BasicAudio, 1u, EldDp, DpInfo.Length, &Cid, &S);
  Check(S.Flags == 0x7u && S.EldLength == 36u && memcmp(S.Eld, EldDp, 36u) == 0 &&
        memcmp(&S.ContainerId, &Cid, sizeof(Cid)) == 0,
        "port 2 with pixio over dp and audio open: flags 0x7 (connected, audio, pkt open), 36 eld bytes");
  Check((S.Eld[5] & 0x0Cu) == 0x04u && S.Eld[5] == 0x14u,
        "port 2 status: eld byte 5 carries conn type dp (0x14 = one sad, conn type 1)");
  RkgDispAudioStatusFrom(0u, 1u, 1u, EldDp, DpInfo.Length, &Cid, &S);
  Check(S.Flags == 0u && S.EldLength == 0u && S.Eld[5] == 0u && S.ContainerId.Data1 == 0u,
        "port 2 disconnected: flags 0 and eld length 0 even when audio and pkt open are passed in");

  // ---- 查询应答：口 2 在本版本里作答（应答后 Type 是 1），口 3 拒绝。消息长度与口数不变，只有认得的口从 2 个变成
  // 3 个。口 3 的拒因由回调 RkgDispAudioCallback 写进日志（对象、Size、Version、Type、Port 与原因），这里核对原因码
  // 与文字。
  Check(sizeof(RKG_DISP_AUDIO_MSG) == 168u && RKG_DISP_AUDIO_MSG_BYTES == 168u &&
        RKG_DISP_AUDIO_PORT_COUNT == 3u && RKG_DISP_AUDIO_PORT_COUNT == RKG_DISP_TGT_COUNT &&
        RKG_DISP_TGT_DP == 2u,
        "message layout unchanged (168 bytes); the ports are the three targets, port 2 is the dp target");
  RkgDispAudioStatusFrom(1u, DpInfo.BasicAudio, 1u, EldDp, DpInfo.Length, &Cid, &S);
  memset(&Msg, 0, sizeof(Msg));
  Msg.Size = 168u;
  Msg.Version = 1u;
  Msg.Type = 2u;
  Msg.Port = 2u;
  Why = RkgDispAudioMsgAnswerQuery(&Msg, &S, &Msg);
  Check(Why == RKG_DISP_AUDIO_MSG_OK && Msg.Type == 1u && Msg.Port == 2u && Msg.Size == 168u &&
        Msg.Version == 1u && Msg.Flags == S.Flags && Msg.EldLength == 36u &&
        memcmp(Msg.Eld, S.Eld, RKG_DISP_AUDIO_MSG_ELD_MAX) == 0 &&
        memcmp(&Msg.ContainerId, &S.ContainerId, sizeof(GUID)) == 0,
        "query for port 2: answered in the same buffer, type 1, size and version unchanged, eld and container id filled");
  Msg.Type = 2u;
  Msg.Port = 3u;
  Why = RkgDispAudioMsgAnswerQuery(&Msg, &S, &Msg);
  Check(Why == RKG_DISP_AUDIO_MSG_PORT && Msg.Type == 2u && Msg.Port == 3u &&
        strcmp(RkgDispAudioMsgName(Why), "message port is not 0, 1 or 2") == 0,
        "query for port 3: rejected with the port reason (the callback logs message, size, version, type, port and %s)",
        RkgDispAudioMsgName(Why));
}

// =====================================================================================================================
// DSP-AUD-PKT audio acr：N 与 CTS 按规范推荐表与 20 位上限取值，配置结论行与核对行，I2S 的 MCLK 核对
// =====================================================================================================================
// 开发板实测（Pixio PX27U，4K60）：两个口的配置结论都是 "audio packets on at 594000 khz (n 10240, cts 0, measured by
// the controller), 14 register write(s)"，播放带杂音；第二个口在 148 500 与 74 250 kHz 是 "n 6144, cts 148500,
// override" 与 "n 6144, cts 74250, override"，播放没有杂音。I2S 选择器的板上读数取自 platform.md 的 CRU 读数表：
// 带音频节点的表 CLKSEL_CON140～142 = 0x400 / 0x00010040 / 0x1、CON144～146 = 0x104 / 0x00010040 / 0x15；
// 缺省表 0xA0 / 0x03355460 / 0x3 与 0x2C / 0x03355460 / 0x17。
void
TestAudioAcrSpec (void)
{
  // 规范推荐表的四档（74.25、148.5、297、594 MHz）在三族下的 N 与 CTS
  static const struct { uint32_t Khz; uint32_t Rate; uint32_t N; uint32_t Cts; } Spec[12] = {
    { 74250u, 32000u, 4096u, 74250u },    { 74250u, 44100u, 6272u, 82500u },    { 74250u, 48000u, 6144u, 74250u },
    { 148500u, 32000u, 4096u, 148500u },  { 148500u, 44100u, 6272u, 165000u },  { 148500u, 48000u, 6144u, 148500u },
    { 297000u, 32000u, 3072u, 222750u },  { 297000u, 44100u, 4704u, 247500u },  { 297000u, 48000u, 5120u, 247500u },
    { 594000u, 32000u, 3072u, 445500u },  { 594000u, 44100u, 9408u, 990000u },  { 594000u, 48000u, 6144u, 594000u },
  };
  // 1/1.001 倍的相邻档（以 kHz 取整作键）：CTS 按真实的 1000/1001 倍时钟计算
  static const struct { uint32_t Khz; uint32_t Rate; uint32_t N; uint32_t Cts; } Ntsc[6] = {
    { 593407u, 32000u, 5824u, 843750u },  { 593407u, 44100u, 8918u, 937500u },  { 593407u, 48000u, 5824u, 562500u },
    { 296703u, 32000u, 5824u, 421875u },  { 296703u, 44100u, 4459u, 234375u },  { 296703u, 48000u, 5824u, 281250u },
  };
  static const uint32_t Rates[7] = { 32000u, 44100u, 48000u, 88200u, 96000u, 176400u, 192000u };
  RKG_DISP_AUDIO_ACR   Acr;
  RKG_DISP_AUDIO_ACR   Base;
  RKG_DISP_AUDIO_WRITE Plan[RKG_DISP_AUDIO_WRITE_MAX];
  char                 Log[512];
  uint32_t             Count = 0u;
  uint32_t             Bad;
  uint32_t             I;
  uint32_t             J;

  Section("DSP-AUD-PKT audio acr");

  // 四档 × 三族：规范推荐值，CTS 固定写入，N 不按算式求
  Bad = 0u;
  for (I = 0; I < 12u; I++) {
    if (RkgDispAudioAcr(Spec[I].Khz, Spec[I].Rate, &Acr) != RKG_DISP_AUDIO_ACR_OK || Acr.N != Spec[I].N ||
        Acr.Cts != Spec[I].Cts || Acr.Dynamic != 0u || Acr.Basis != RKG_DISP_AUDIO_ACR_BASIS_SPEC ||
        Acr.CtsRem != 0u || Acr.CtsFloor != Spec[I].Cts) {
      Bad++;
      printf("    spec mismatch at %u khz / %u hz: n %u cts %u basis %u rem %u\n", Spec[I].Khz, Spec[I].Rate, Acr.N,
             Acr.Cts, Acr.Basis, Acr.CtsRem);
    }
  }
  Check(Bad == 0u, "74.25 / 148.5 / 297 / 594 mhz at 32 / 44.1 / 48 khz: the spec n and cts, fixed, remainder 0 "
                   "(594/48k is 6144/594000, 594/44.1k 9408/990000, 594/32k 3072/445500)");

  // 开发板实测的三档：594 000 不再是 n 10240、测量 CTS；148 500 与 74 250 与板上没有杂音的两行相同
  Check(RkgDispAudioAcr(594000u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N != 10240u && Acr.Cts != 0u &&
        strcmp(RkgDispAudioAcrCtsMode(&Acr), "fixed") == 0,
        "board 594000 khz (pixio 4k60): n %u, cts %u fixed instead of the board's n 10240 with a measured cts",
        Acr.N, Acr.Cts);
  Check(RkgDispAudioAcr(148500u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 6144u && Acr.Cts == 148500u &&
        RkgDispAudioAcr(74250u, 48000u, &Base) == RKG_DISP_AUDIO_ACR_OK && Base.N == 6144u && Base.Cts == 74250u,
        "board 148500 and 74250 khz: n 6144 with cts 148500 / 74250 fixed, as on the board (no noise there)");

  // 旧取法在 594 MHz 下的 20 位问题：N 10240 时 44.1 kHz 的 CTS 是 1 077 551，超过 20 位；48 kHz 是 990 000。
  // 现行的 44.1 kHz 取推荐的 9408，CTS 990 000 在 20 位之内
  Check((uint64_t)594000000u * 10240u / (128u * 44100u) == 1077551u &&
        1077551u > RKG_DISP_AUDIO_ACR_FIELD_MAX &&
        (uint64_t)594000000u * 10240u / (128u * 48000u) == 990000u &&
        RkgDispAudioAcr(594000u, 44100u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 9408u && Acr.Cts == 990000u,
        "594 mhz: n 10240 would need cts 1077551 at 44.1 khz (above 20 bits); the spec n 9408 gives 990000");

  // 1/1.001 倍的相邻档：规范推荐值
  Bad = 0u;
  for (I = 0; I < 6u; I++) {
    if (RkgDispAudioAcr(Ntsc[I].Khz, Ntsc[I].Rate, &Acr) != RKG_DISP_AUDIO_ACR_OK || Acr.N != Ntsc[I].N ||
        Acr.Cts != Ntsc[I].Cts || Acr.Basis != RKG_DISP_AUDIO_ACR_BASIS_SPEC) {
      Bad++;
      printf("    1/1.001 mismatch at %u khz / %u hz: n %u cts %u\n", Ntsc[I].Khz, Ntsc[I].Rate, Acr.N, Acr.Cts);
    }
  }
  Check(Bad == 0u, "594/1.001 (593407) and 297/1.001 (296703) mhz: 5824/562500 and 5824/281250 at 48 khz, "
                   "8918/937500 and 4459/234375 at 44.1 khz, 5824/843750 and 5824/421875 at 32 khz");
  Check(RkgDispAudioAcr(74176u, 32000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 11648u && Acr.Cts == 0u &&
        Acr.Basis == RKG_DISP_AUDIO_ACR_BASIS_SPEC_MEASURE &&
        strcmp(RkgDispAudioAcrCtsMode(&Acr), "measured by the controller") == 0,
        "74.25/1.001 mhz at 32 khz: spec n 11648, its cts 210937.5 is not an integer, so the controller measures");

  // 规范表每一格 × 七个采样率：N 与 CTS 都在 20 位之内；固定写入的格满足 f × N = CTS × 128 × fs（1/1.001 倍的档
  // 按真实时钟：标称 kHz × 10^6 × N = CTS × 128 × fs × 1001）；高倍率的 N 是基频的 2 倍或 4 倍、CTS 与基频相同
  Bad = 0u;
  for (I = 0; I < (uint32_t)RKG_DISP_AUDIO_COUNT(RkgDispAudioSpecAcr); I++) {
    uint32_t Khz = RkgDispAudioSpecAcr[I].TmdsKhz;
    uint64_t Num = (uint64_t)Khz * 1000u;   // 字符时钟 = Num ÷ Den Hz
    uint64_t Den = 1u;

    if (Khz == 25175u || Khz == 74176u || Khz == 148352u || Khz == 296703u || Khz == 593407u) {
      Num = (uint64_t)((Khz == 25175u) ? 25200u : (Khz == 74176u) ? 74250u : (Khz == 148352u) ? 148500u
                       : (Khz == 296703u) ? 297000u : 594000u) * 1000000u;
      Den = 1001u;
    }
    for (J = 0; J < 7u; J++) {
      uint32_t BaseRate = (Rates[J] % 44100u == 0u) ? 44100u : (Rates[J] == 32000u) ? 32000u : 48000u;

      if (RkgDispAudioAcr(Khz, Rates[J], &Acr) != RKG_DISP_AUDIO_ACR_OK ||
          RkgDispAudioAcr(Khz, BaseRate, &Base) != RKG_DISP_AUDIO_ACR_OK ||
          Acr.N == 0u || Acr.N > RKG_DISP_AUDIO_ACR_FIELD_MAX || Acr.Cts > RKG_DISP_AUDIO_ACR_FIELD_MAX ||
          Acr.CtsFloor > RKG_DISP_AUDIO_ACR_FIELD_MAX || Acr.N != Base.N * (Rates[J] / BaseRate) ||
          Acr.Cts != Base.Cts || Acr.Dynamic != 0u ||
          (Acr.Cts != 0u && Num * Acr.N != (uint64_t)Acr.Cts * 128u * Rates[J] * Den)) {
        Bad++;
        printf("    spec row %u khz / %u hz: n %u cts %u floor %u\n", Khz, Rates[J], Acr.N, Acr.Cts, Acr.CtsFloor);
      }
    }
  }
  Check(Bad == 0u, "every spec row at 32 / 44.1 / 48 / 88.2 / 96 / 176.4 / 192 khz: n and cts within 20 bits, "
                   "f x n = cts x 128 x fs, the 2x / 4x rates double or quadruple n and keep cts");

  // 表外的板上与 EDID 档：Pixio 2560×1440 的 241 700（开发板实测）、1080p59.94 与 4K59.94 的 DTD 写法 148 350 与
  // 593 410（EDID 以 10 kHz 为单位），48 kHz 下都按算式得 6144、CTS 等于 kHz 数，固定写入
  Check(RkgDispAudioAcr(241700u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 6144u && Acr.Cts == 241700u &&
        Acr.Basis == RKG_DISP_AUDIO_ACR_BASIS_EXACT && Acr.Dynamic == 1u &&
        RkgDispAudioAcr(148350u, 48000u, &Base) == RKG_DISP_AUDIO_ACR_OK && Base.N == 6144u && Base.Cts == 148350u &&
        Base.Basis == RKG_DISP_AUDIO_ACR_BASIS_EXACT,
        "off-table 241700 (board pixio 1440p) and 148350 khz at 48 khz: n 6144, integer cts fixed");
  Check(RkgDispAudioAcr(593410u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 6144u && Acr.Cts == 593410u &&
        Acr.Basis == RKG_DISP_AUDIO_ACR_BASIS_EXACT,
        "off-table 593410 khz (a 4k59.94 dtd) at 48 khz: n 6144, cts 593410 fixed (the 593407 spec row is not used)");

  // 算式与主线 dw-hdmi-qp.c 的 common_tmds_n_table 对照：那张表注明是算式结果的预先计算，162 MHz 及以下表外各档
  // 44.1 kHz 的 N 由本驱动的算式逐个重算，取值相同，且 CTS 都是整数、固定写入
  {
    static const struct { uint32_t Khz; uint32_t N44; } Lnx[21] = {
      { 28320u, 5586u },  { 30240u, 5642u },  { 31500u, 5600u },  { 32000u, 5733u },  { 36000u, 5684u },
      { 49500u, 5488u },  { 50000u, 5292u },  { 65000u, 7056u },  { 68250u, 5376u },  { 72000u, 5635u },
      { 75000u, 5880u },  { 78800u, 5292u },  { 79500u, 4704u },  { 88750u, 14112u }, { 97750u, 14112u },
      { 106500u, 4704u }, { 115500u, 5712u }, { 119000u, 5544u }, { 135000u, 5488u }, { 154000u, 5544u },
      { 162000u, 5684u },
    };

    Bad = 0u;
    for (I = 0; I < 21u; I++) {
      if (RkgDispAudioAcr(Lnx[I].Khz, 44100u, &Acr) != RKG_DISP_AUDIO_ACR_OK || Acr.N != Lnx[I].N44 ||
          Acr.Basis != RKG_DISP_AUDIO_ACR_BASIS_EXACT || Acr.Cts == 0u) {
        Bad++;
        printf("    linux table %u khz / 44.1 khz: want n %u, got n %u basis %u\n", Lnx[I].Khz, Lnx[I].N44, Acr.N,
               Acr.Basis);
      }
    }
    Check(Bad == 0u, "the n search reproduces the linux precomputed 44.1 khz column (21 off-spec rates up to 162 mhz), "
                     "each with an integer cts");
    Check(RkgDispAudioAcr(73250u, 32000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 4096u && Acr.Cts == 73250u &&
          (uint64_t)73250000u * 11648u % (128u * 32000u) != 0u,
          "73250 khz at 32 khz: linux lists 11648 (no integer cts); the search gives 4096 with cts 73250");
  }

  // 20 位上限：593 410 kHz、44.1 kHz 时主线算式会取余数为 0 的 14112，CTS 1 483 525 超过 20 位；加上限后取 5293，
  // 没有整数 CTS，由控制器测量，按算式的 CTS 也在 20 位之内。88.2 kHz 同理
  Check((uint64_t)593410000u * 14112u % (128u * 44100u) == 0u &&
        (uint64_t)593410000u * 14112u / (128u * 44100u) == 1483525u &&
        RkgDispAudioAcr(593410u, 44100u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 5293u && Acr.Cts == 0u &&
        Acr.Basis == RKG_DISP_AUDIO_ACR_BASIS_MEASURE && Acr.CtsFloor == 556427u && Acr.CtsRem != 0u,
        "593410 khz at 44.1 khz: the uncapped search picks n 14112 (cts 1483525, above 20 bits); capped: n 5293, "
        "no integer cts, the controller measures about 556427");
  Check(RkgDispAudioAcr(593410u, 88200u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 19405u &&
        Acr.CtsFloor == 1019976u && Acr.CtsFloor <= RKG_DISP_AUDIO_ACR_FIELD_MAX &&
        Acr.Basis == RKG_DISP_AUDIO_ACR_BASIS_MEASURE,
        "593410 khz at 88.2 khz: n 19405, the measured cts stays near 1019976, within 20 bits");
  Check(RkgDispAudioAcr(1048576u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_OK && Acr.N == 6141u &&
        Acr.Cts == 1048064u && Acr.Cts <= RKG_DISP_AUDIO_ACR_FIELD_MAX,
        "1048576 khz at 48 khz: the ideal n 6144 would give cts 1048576; capped to n 6141, cts 1048064");
  memset(&Acr, 0xA5, sizeof(Acr));
  Check(RkgDispAudioAcr(2000000u, 48000u, &Acr) == RKG_DISP_AUDIO_ACR_RANGE && Acr.N == 0u && Acr.Cts == 0u &&
        Acr.Dynamic == 0u && Acr.CtsFloor == 0u,
        "2000000 khz: no allowed n keeps cts within 20 bits, range reason with the output cleared");
  Check(RkgDispAudioComputeN(0u, 48000u) == 0u && RkgDispAudioComputeN(148500000u, 0u) == 0u,
        "the n search refuses a 0 clock and a 0 sample rate");

  // 名字：拒因、依据与 CTS 写法
  Bad = 0u;
  for (I = 0; I < RKG_DISP_AUDIO_ACR_BASIS_COUNT; I++) {
    if (strcmp(RkgDispAudioAcrBasisName(I), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u && strcmp(RkgDispAudioAcrBasisName(RKG_DISP_AUDIO_ACR_BASIS_COUNT), "unknown") == 0 &&
        strcmp(RkgDispAudioAcrName(RKG_DISP_AUDIO_ACR_RANGE), "unknown") != 0 &&
        strcmp(RkgDispAudioAcrCtsMode(NULL), "measured by the controller") == 0,
        "acr bases and the range reason have names; a value past the table prints \"unknown\"");

  // 写入计划第 5 步：594 MHz 固定写入的 CTS 在 [23:4]、覆盖位 bit1；测量那一格两项都清
  memset(Plan, 0, sizeof(Plan));
  Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 594000u, RKG_DISP_AUDIO_FS_HZ, 16u, 2u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_OK && Count == 14u &&
        Plan[3].Off == 0xE40u && Plan[3].Val == 6144u && Plan[4].Off == 0xE44u && Plan[4].Mask == 0x00FFFFF2u &&
        Plan[4].Val == 0x00910502u,
        "594000 khz plan: acr_control0 n 6144, acr_control1 0x00910502 (cts 594000 << 4 | override)");

  // 配置结论行：板上 594 MHz 的结论按现行取法写出采样率、N、CTS 与写法、依据
  (void)RkgDispAudioAcr(594000u, RKG_DISP_AUDIO_FS_HZ, &Acr);
  snprintf(Log, sizeof(Log), RKG_DISP_AUDIO_CFG_DONE_FMT, 0ul, 594000u, RKG_DISP_AUDIO_FS_HZ, Acr.N, Acr.Cts,
           RkgDispAudioAcrCtsMode(&Acr), RkgDispAudioAcrBasisName(Acr.Basis), Acr.CtsFloor, Acr.CtsRem, 14u);
  Check(strstr(Log, "port 0 config: audio packets on at 594000 khz (fs 48000 hz, n 6144, cts 594000 fixed, "
                    "hdmi spec table row; char rate x n / (128 x fs) = 594000 remainder 0), 14 register write(s)") !=
          NULL,
        "done line: %s", Log);
  (void)RkgDispAudioAcr(593410u, 44100u, &Acr);
  snprintf(Log, sizeof(Log), RKG_DISP_AUDIO_CFG_DONE_FMT, 1ul, 593410u, 44100u, Acr.N, Acr.Cts,
           RkgDispAudioAcrCtsMode(&Acr), RkgDispAudioAcrBasisName(Acr.Basis), Acr.CtsFloor, Acr.CtsRem, 14u);
  Check(strstr(Log, "cts 0 measured by the controller, not in the hdmi spec table: n searched, no integer cts "
                    "within 20 bits; char rate x n / (128 x fs) = 556427 remainder") != NULL,
        "done line for a measured cts names the reason and the expected value");

  // I2S 的 MCLK：带音频节点的表的两组板上读数是 12.288 MHz 的链；缺省表的两组在源选择器处不认
  Check(RkgDispAudioMclkCheck(0u, 0x00000400u, 0x00010040u, 0x00000001u) == RKG_DISP_AUDIO_MCLK_OK &&
        RkgDispAudioMclkCheck(1u, 0x00000104u, 0x00010040u, 0x00000015u) == RKG_DISP_AUDIO_MCLK_OK,
        "board cru with the audio-node table: i2s5 0x400/0x00010040/0x1 and i2s6 0x104/0x00010040/0x15 are 12.288 mhz");
  Check(RkgDispAudioMclkCheck(0u, 0x000000A0u, 0x03355460u, 0x00000003u) == RKG_DISP_AUDIO_MCLK_SRC &&
        RkgDispAudioMclkCheck(1u, 0x0000002Cu, 0x03355460u, 0x00000017u) == RKG_DISP_AUDIO_MCLK_SRC,
        "board cru with the default table (gpll, divisor 6, 12 mhz mux): refused at the source selector");
  Check(RkgDispAudioMclkCheck(0u, 0x00000400u, 0x03355460u, 0x00000001u) == RKG_DISP_AUDIO_MCLK_FRAC &&
        RkgDispAudioMclkCheck(1u, 0x00000104u, 0x00010040u, 0x00000017u) == RKG_DISP_AUDIO_MCLK_MUX &&
        RkgDispAudioMclkCheck(0u, 0x00000420u, 0x00010040u, 0x00000001u) == RKG_DISP_AUDIO_MCLK_SRC &&
        RkgDispAudioMclkCheck(0u, 0x0000041Fu, 0x00010040u, 0x00000001u) == RKG_DISP_AUDIO_MCLK_OK &&
        RkgDispAudioMclkCheck(1u, 0x00000105u, 0x00010040u, 0x00000015u) == RKG_DISP_AUDIO_MCLK_OK &&
        RkgDispAudioMclkCheck(2u, 0x00000104u, 0x00010040u, 0x00000015u) == RKG_DISP_AUDIO_MCLK_PARAM,
        "mclk check: fraction, mux, a source divisor 2 and port 2 are separate reasons; bits outside the masks "
        "(clksel_con140 [4:0] for hdmirx and edp, clksel_con144 bit0) do not matter");
  Bad = 0u;
  for (I = 0; I < RKG_DISP_AUDIO_MCLK_COUNT; I++) {
    if (strcmp(RkgDispAudioMclkName(I), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u && strcmp(RkgDispAudioMclkName(RKG_DISP_AUDIO_MCLK_COUNT), "unknown") == 0 &&
        RkgDispAudioMclkRegs[0].I2sIndex == 5u && RkgDispAudioMclkRegs[0].SelOff == 0x530u &&
        RkgDispAudioMclkRegs[0].FracOff == 0x534u && RkgDispAudioMclkRegs[0].MuxOff == 0x538u &&
        RkgDispAudioMclkRegs[1].I2sIndex == 6u && RkgDispAudioMclkRegs[1].SelOff == 0x540u &&
        RkgDispAudioMclkRegs[1].FracOff == 0x544u && RkgDispAudioMclkRegs[1].MuxOff == 0x548u,
        "mclk reasons have names; i2s5 reads clksel_con140-142 (0x530-0x538), i2s6 clksel_con144-146 (0x540-0x548)");

  // 核对行：回读值取计划第 4、5 笔写进去的值，MCLK 用第一个口的板上读数
  snprintf(Log, sizeof(Log), RKG_DISP_AUDIO_CFG_CHECK_FMT, 0ul, (unsigned long)Plan[3].Val,
           (unsigned long)(Plan[3].Val & RKG_DISP_AUDIO_ACR_FIELD_MAX), (unsigned long)Plan[4].Val,
           (unsigned long)((Plan[4].Val >> 4) & RKG_DISP_AUDIO_ACR_FIELD_MAX),
           (unsigned long)((Plan[4].Val & RKG_DISP_AUDIO_CTS_OVR_EN) ? 1u : 0u), RkgDispAudioMclkRegs[0].I2sIndex,
           0x400ul, 0x00010040ul, 0x1ul, RkgDispAudioMclkName(RKG_DISP_AUDIO_MCLK_OK));
  Check(strstr(Log, "readback audpkt_acr_control0 0x00001800 (n 6144), audpkt_acr_control1 0x00910502 "
                    "(cts 594000, override 1); i2s5 mclk clksel 0x00000400 0x00010040 0x00000001: aupll / 1 / 64") !=
          NULL,
        "check line: %s", Log);
}

// =====================================================================================================================
// D110 音频回调对象的消息：布局、状态构造、查询应答与各拒因
// =====================================================================================================================
// 布局与社区驱动补丁的 RK_HDMI_AUDIO_MSG 相同（csaudiork3x 的 Source/Utilities/adsp.h）：六个 ULONG 之后是
// Eld[128]，最后是 ContainerId，共 168 字节；Eld 在 24、ContainerId 在 152。真实输入用板上 Pixio 与 Linkr
// 两份 EDID 现造的 ELD；查询消息的字段照补丁的 HdmiAudioQuery 填（Size 168、Version 1、Type 2、Port 1）。
void
TestAudioCallback (void)
{
  RKG_DISP_AUDIO_MSG    Msg;
  RKG_DISP_AUDIO_MSG    Out;
  RKG_DISP_AUDIO_STATUS S;
  RKG_DISP_AUDIO_STATUS T;
  RKG_DISP_ELD_INFO     Info;
  uint8_t               Eld[RKG_DISP_ELD_BYTES];
  GUID                  Cid = { 0x11223344u, 0x5566u, 0x7788u, { 0x99u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu, 0xFFu, 0x11u } };
  uint32_t              OffEld;
  uint32_t              OffCid;
  uint32_t              Why;
  uint32_t              Bad;

  Section("DSP-AUD-ELD audio callback msg");

  // ---- 布局：与 RK_HDMI_AUDIO_MSG 逐字段相同
  memset(&Msg, 0x5A, sizeof(Msg));
  OffEld = (uint32_t)((uint8_t *)&Msg.Eld - (uint8_t *)&Msg);
  OffCid = (uint32_t)((uint8_t *)&Msg.ContainerId - (uint8_t *)&Msg);
  Check(sizeof(Msg) == 168u && RKG_DISP_AUDIO_MSG_BYTES == 168u && OffEld == 24u && OffCid == 152u,
        "layout: 168 bytes, eld at 24, container id at 152 (same as RK_HDMI_AUDIO_MSG)");
  Check(RKG_DISP_AUDIO_MSG_VERSION == 1u && RKG_DISP_AUDIO_MSG_TYPE_STATUS == 1u &&
        RKG_DISP_AUDIO_MSG_TYPE_QUERY == 2u && RKG_DISP_AUDIO_MSG_FLAG_CONNECTED == 1u &&
        RKG_DISP_AUDIO_MSG_FLAG_AUDIO == 2u && RKG_DISP_AUDIO_MSG_FLAG_PKT_OPEN == 4u &&
        RKG_DISP_AUDIO_PORT_COUNT == 3u,
        "constants: version 1, type status 1 / query 2, flags connected 1 / audio 2 / pkt open 4, ports 0-2 (2 is the dp "
        "target)");

  // ---- 状态构造：Pixio 有基本音频、音频包已打开；Linkr 没有基本音频；没接显示器时全 0
  (void)RkgDispEldBuild(kEdidPixio, sizeof(kEdidPixio), Eld, &Info);
  RkgDispAudioStatusFrom(1u, Info.BasicAudio, 1u, Eld, Info.Length, &Cid, &S);
  Check(S.Flags == 0x7u && S.EldLength == 36u && memcmp(S.Eld, Eld, 36u) == 0,
        "pixio status: flags 0x7 (connected, audio, pkt open), 36 eld bytes equal to the built eld");
  Bad = 0u;
  for (uint32_t I = 36u; I < RKG_DISP_AUDIO_MSG_ELD_MAX; I++) {
    if (S.Eld[I] != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u && memcmp(&S.ContainerId, &Cid, sizeof(Cid)) == 0,
        "pixio status: the bytes past 36 are 0 and the container id is copied");
  (void)RkgDispEldBuild(kEdidLinkr, sizeof(kEdidLinkr), Eld, &Info);
  RkgDispAudioStatusFrom(1u, Info.BasicAudio, 1u, Eld, Info.Length, NULL, &S);
  Check(S.Flags == 0x5u && S.EldLength == 36u,
        "linkr status: flags 0x5 (connected and pkt open, no basic audio), container id stays 0");
  RkgDispAudioStatusFrom(0u, 1u, 1u, Eld, 36u, &Cid, &S);
  Check(S.Flags == 0u && S.EldLength == 0u && S.Eld[0] == 0u && S.ContainerId.Data1 == 0u,
        "no display: flags 0, eld length 0, eld and container id cleared even when the other inputs are set");
  RkgDispAudioStatusFrom(1u, 0u, 1u, Eld, 200u, &Cid, &S);
  Check(S.EldLength == 128u, "eld length is clamped to 128");

  // 两份状态逐字段比较
  T = S;
  Check(RkgDispAudioStatusEqual(&S, &T) != 0u, "status equality: the same copy is equal");
  T.Flags ^= 1u;
  Check(RkgDispAudioStatusEqual(&S, &T) == 0u, "status equality: a different flag is not equal");
  T = S;
  T.ContainerId.Data4[7] ^= 1u;
  Check(RkgDispAudioStatusEqual(&S, &T) == 0u, "status equality: a different container id is not equal");
  T = S;
  T.Eld[T.EldLength - 1u] ^= 1u;
  Check(RkgDispAudioStatusEqual(&S, &T) == 0u, "status equality: the last valid eld byte alone makes it unequal");
  T = S;
  T.EldLength = S.EldLength - 1u;
  Check(RkgDispAudioStatusEqual(&S, &T) == 0u, "status equality: a different eld length alone makes it unequal");
  Bad = 0u;
  T = S;
  for (uint32_t I = 0u; I < RKG_DISP_AUDIO_MSG_ELD_MAX; I++) {
    T.Eld[I] ^= 0x01u;
    if (RkgDispAudioStatusEqual(&S, &T) != 0u) {
      Bad++;                                   // 改了这一个字节还判等：比较漏了这个字节
    }
    T.Eld[I] ^= 0x01u;
  }
  Check(Bad == 0u, "status equality: changing any of the 128 eld bytes alone makes it unequal (0 wrong)");

  // ---- 填消息：Size 168、Version 1、Type 状态、Port 与六个状态字段逐项
  RkgDispAudioStatusFrom(1u, Info.BasicAudio, 1u, Eld, Info.Length, &Cid, &S);
  memset(&Msg, 0, sizeof(Msg));
  RkgDispAudioMsgFill(1u, &S, &Msg);
  Check(Msg.Size == 168u && Msg.Version == 1u && Msg.Type == 1u && Msg.Port == 1u && Msg.Flags == S.Flags &&
        Msg.EldLength == S.EldLength && memcmp(Msg.Eld, S.Eld, RKG_DISP_AUDIO_MSG_ELD_MAX) == 0 &&
        memcmp(&Msg.ContainerId, &S.ContainerId, sizeof(GUID)) == 0,
        "fill: size 168, version 1, type status, port 1 and every status field copied");

  // ---- 先比 Size 与 Version：短消息与别的版本先被拒，Type 与 Port 还没读
  memset(&Msg, 0, sizeof(Msg));       // 全 0：Size 0、Version 0
  Check(RkgDispAudioMsgCheck(NULL, RKG_DISP_AUDIO_MSG_BYTES) == RKG_DISP_AUDIO_MSG_PARAM,
        "check: a null message is a parameter error");
  Check(RkgDispAudioMsgCheck(&Msg, RKG_DISP_AUDIO_MSG_BYTES) == RKG_DISP_AUDIO_MSG_SMALL,
        "check: size 0 is rejected before the version is read");
  Msg.Size = 160u;
  Msg.Version = 1u;
  Check(RkgDispAudioMsgCheck(&Msg, RKG_DISP_AUDIO_MSG_BYTES) == RKG_DISP_AUDIO_MSG_SMALL,
        "check: 160 bytes (short of the 1st-version layout) is a short message");
  Msg.Size = 168u;
  Msg.Version = 2u;
  Check(RkgDispAudioMsgCheck(&Msg, RKG_DISP_AUDIO_MSG_BYTES) == RKG_DISP_AUDIO_MSG_VER,
        "check: version 2 is not understood");
  Msg.Size = 100u;
  Msg.Version = 2u;
  Check(RkgDispAudioMsgCheck(&Msg, RKG_DISP_AUDIO_MSG_BYTES) == RKG_DISP_AUDIO_MSG_SMALL,
        "check: size is compared before version (100 bytes and version 2 give the size reason)");

  // ---- 查询应答：字段照补丁的 HdmiAudioQuery（Size 168、Version 1、Type 2、Port 1），状态写进同一缓冲
  RkgDispAudioStatusFrom(1u, Info.BasicAudio, 1u, Eld, Info.Length, &Cid, &S);
  memset(&Msg, 0, sizeof(Msg));
  Msg.Size = 168u;
  Msg.Version = 1u;
  Msg.Type = 2u;
  Msg.Port = 1u;
  Why = RkgDispAudioMsgAnswerQuery(&Msg, &S, &Msg);
  Check(Why == RKG_DISP_AUDIO_MSG_OK && Msg.Type == 1u && Msg.Size == 168u && Msg.Version == 1u &&
        Msg.Port == 1u && Msg.Flags == S.Flags && Msg.EldLength == 36u &&
        memcmp(Msg.Eld, S.Eld, RKG_DISP_AUDIO_MSG_ELD_MAX) == 0,
        "query: type 2 becomes 1 in the same buffer, size and version stay, status fields are filled");

  // 拒因：短消息、别的版本、状态广播、不认识的类型、越界的口；Out 一个字段都不动
  memset(&Out, 0x77, sizeof(Out));
  Msg.Size = 160u;
  Why = RkgDispAudioMsgAnswerQuery(&Msg, &S, &Out);
  Check(Why == RKG_DISP_AUDIO_MSG_SMALL && Out.Type == 0x77777777u,
        "query rejected: size 160 gives the short reason and leaves the output untouched");
  Msg.Size = 168u;
  Msg.Version = 2u;
  Msg.Type = 2u;
  Why = RkgDispAudioMsgAnswerQuery(&Msg, &S, &Msg);
  Check(Why == RKG_DISP_AUDIO_MSG_VER && Msg.Version == 2u && Msg.Type == 2u,
        "query rejected: version 2 gives the version reason, type stays 2 (the audio driver keeps basic behaviour)");
  Msg.Version = 1u;
  Msg.Type = 1u;
  Check(RkgDispAudioMsgAnswerQuery(&Msg, &S, &Msg) == RKG_DISP_AUDIO_MSG_TYPE,
        "query rejected: a status broadcast (type 1) is ignored");
  Msg.Type = 9u;
  Check(RkgDispAudioMsgAnswerQuery(&Msg, &S, &Msg) == RKG_DISP_AUDIO_MSG_TYPE,
        "query rejected: an unknown type (9) is ignored");
  Msg.Type = 2u;
  Msg.Port = 3u;
  Check(RkgDispAudioMsgAnswerQuery(&Msg, &S, &Msg) == RKG_DISP_AUDIO_MSG_PORT,
        "query rejected: port 3 is out of range");
  Msg.Port = 1u;
  Check(RkgDispAudioMsgAnswerQuery(&Msg, NULL, &Msg) == RKG_DISP_AUDIO_MSG_PARAM,
        "query rejected: a null status is a parameter error");
  Check(strcmp(RkgDispAudioMsgName(RKG_DISP_AUDIO_MSG_TYPE), "message type is not a query") == 0,
        "reason names: the unknown-type reason is printable");
}

// =====================================================================================================================
// DSP-AUD-PKT audio port 0 points：第一个口不换模式的三种提交结果、整组写回与停止设备之后要不要配置音频
// =====================================================================================================================
// 开发板实测（第一个口接 Pixio PX27U、第二个口接 Linkr，带两个音频节点的 ACPI 表）：冷开机固件把 Pixio 点成 4K60，
// 系统第一次提交是 "port 0 commit: 3840x2160 clk 594000 khz is already the active timing; ... layer only"，之后没有
// "port 0 config" 行，状态是 "flags 0x3 (connected 1, audio 1, pkt_open 0), eld 36 byte(s)"；运行中换上 Pixio、完整
// 换模式之后是 "port 0 config: audio packets on at 594000 khz (n 10240, cts 0, measured by the controller), 14
// register write(s)" 与 "flags 0x7"（这一行的 N 与 CTS 是交给控制器测量 CTS 的取法，播放带杂音；现行取法见 D93b）。
// 第一个口的 CMU_STATUS 读数是 0x255；
// Linkr 1080p60 的像素时钟是 148 500 kHz。
// 判定本体是 dispout_audio.h 的 RkgDispAudioPort0Need；字符率按驱动同一个算式 RkgDispCalcWireCharKhz 求。
void
TestAudioPort0Points (void)
{
  static const uint32_t Commit3[3] = { RKG_DISP_AUDIO_AT_KEEP_FW, RKG_DISP_AUDIO_AT_LAYER, RKG_DISP_AUDIO_AT_SAME };
  static const uint32_t Rates[3] = { 0u, 148500u, 594000u };
  RKG_DISP_AUDIO_P0_IN  In;
  RKG_DISP_AUDIO_P0_IN  Board;
  RKG_DISP_AUDIO_WRITE  Plan[RKG_DISP_AUDIO_WRITE_MAX];
  RKG_DISP_AUDIO_STATUS S;
  RKG_DISP_ELD_INFO     Info;
  uint8_t               Eld[RKG_DISP_ELD_BYTES];
  char                  Log[512];
  uint32_t              HasCta = 0u;
  uint32_t              BasicAudio = 0u;
  uint32_t              Count = 0u;
  uint32_t              Bad;
  uint32_t              I;
  uint32_t              M;

  Section("DSP-AUD-PKT audio port 0 points");

  // 字符率：板上 Pixio 4K60 8 位 RGB 是 594 000，Linkr 1080p60 是 148 500；同一模式切到 4:2:0 时是 297 000
  Check(RkgDispCalcWireCharKhz(594000u, 8u, RKG_DISP_WIRE_RGB) == 594000u &&
        RkgDispCalcWireCharKhz(148500u, 8u, RKG_DISP_WIRE_RGB) == 148500u &&
        RkgDispCalcWireCharKhz(594000u, 8u, RKG_DISP_WIRE_YUV420) == 297000u,
        "char rate from the applied mode: 594000 (pixio 4k60 rgb), 148500 (linkr 1080p60), 297000 (4k60 4:2:0)");

  // ---- 冷开机：沿用固件时序之后第一次提交，音频包没打开（设备启动清 0）。三种提交结果都要配置。
  Board.FirstPortModeset = 1u;
  Board.Lit = 1u;
  Board.Connected = 1u;
  Board.CharRateKhz = 594000u;
  Board.PktOpen = 0u;
  Board.OpenKhz = 0u;
  Bad = 0u;
  for (I = 0; I < 3u; I++) {
    if (RkgDispAudioPort0Need(Commit3[I], &Board) != RKG_DISP_AUDIO_P0_CONFIG) {
      Bad++;
      printf("    commit result %s: not configured at boot (%s)\n", RkgDispAudioAtName(Commit3[I]),
             RkgDispAudioPort0NeedName(RkgDispAudioPort0Need(Commit3[I], &Board)));
    }
  }
  Check(Bad == 0u, "board cold boot (pixio 4k60 594000 khz, pkt_open 0): keeps the firmware timing, layer only and "
                   "no register written all configure");
  // 配置入口里的门判与写入计划按板上输入：Pixio 声明基本音频，CMU_STATUS 0x255 放行，14 笔。N 与 CTS 取规范推荐表
  // 594 MHz 一档的 6144 / 594 000 并固定写入（板上那一行的 n 10240、cts 0 是交给控制器测量的旧取法，播放带杂音）
  Check(RkgDispEldCtaAudio(kEdidPixio, sizeof(kEdidPixio), &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
        HasCta == 1u && BasicAudio == 1u &&
        RkgDispAudioOpenGate(0x255u, 594000u, HasCta, BasicAudio) == RKG_DISP_AUDIO_OPEN_OK,
        "pixio (board edid) with cmu_status 0x255 at 594000 khz: the open gate passes");
  memset(Plan, 0, sizeof(Plan));
  Check(RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_OK, 594000u, 48000u, 16u, 2u, Plan, RKG_DISP_AUDIO_WRITE_MAX,
                              &Count) == RKG_DISP_AUDIO_CFG_OK && Count == 14u && Plan[3].Off == 0xE40u &&
        Plan[3].Val == 6144u && Plan[4].Off == 0xE44u && Plan[4].Val == ((594000u << 4) | 2u),
        "the config then writes 14 steps with n 6144 and cts 594000 fixed (spec table, not the board's measured cts)");

  // ---- 配置成功之后：同一字符率的提交不重写
  In = Board;
  In.PktOpen = 1u;
  In.OpenKhz = 594000u;
  Bad = 0u;
  for (I = 0; I < 3u; I++) {
    if (RkgDispAudioPort0Need(Commit3[I], &In) != RKG_DISP_AUDIO_P0_KEEP) {
      Bad++;
    }
  }
  Check(Bad == 0u, "audio packets on at 594000 khz: layer only (and the other two results) at 594000 keep, no rewrite");
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_LAYER, &In) == RKG_DISP_AUDIO_P0_KEEP &&
        strstr(RkgDispAudioPort0NeedName(RKG_DISP_AUDIO_P0_KEEP), "already on") != NULL,
        "the board's mode change 1280x720 -> 1920x1080 source on 3840x2160 (layer only): kept, reason is printable");
  // 字符率变了就重配：同一模式切到 4:2:0（297 000）、或记下的是 1080p 的 148 500
  In.CharRateKhz = 297000u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_SAME, &In) == RKG_DISP_AUDIO_P0_CONFIG,
        "open at 594000, now 297000 (4:2:0 of the same mode): configure again (n follows the char rate)");
  In.CharRateKhz = 594000u;
  In.OpenKhz = 148500u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_LAYER, &In) == RKG_DISP_AUDIO_P0_CONFIG,
        "open at 148500, now 594000: configure again");

  // ---- Linkr（不声明基本音频）：判定说配置，配置入口的门判跳过，一笔都不写
  In = Board;
  In.CharRateKhz = 148500u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_KEEP_FW, &In) == RKG_DISP_AUDIO_P0_CONFIG,
        "linkr at 148500 khz, pkt_open 0: the point decision hands over to the config entry");
  HasCta = 0u;
  BasicAudio = 1u;
  memset(Plan, 0xA5, sizeof(Plan));
  Count = 0xFFFFFFFFu;
  Check(RkgDispEldCtaAudio(kEdidLinkr, sizeof(kEdidLinkr), &HasCta, &BasicAudio) == RKG_DISP_ELD_OK &&
        HasCta == 1u && BasicAudio == 0u &&
        RkgDispAudioOpenGate(0x255u, 148500u, HasCta, BasicAudio) == RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO &&
        RkgDispAudioWritePlan(RKG_DISP_AUDIO_OPEN_NO_BASIC_AUDIO, 148500u, 48000u, 16u, 2u, Plan,
                              RKG_DISP_AUDIO_WRITE_MAX, &Count) == RKG_DISP_AUDIO_CFG_GATE &&
        Count == 0u && Plan[0].Off == 0xA5A5A5A5u,
        "linkr (board edid) with cmu_status 0x255: no basic audio, the plan stays untouched (0 writes)");

  // ---- 停止设备：任何输入都不写
  Bad = 0u;
  for (M = 0; M < 32u; M++) {
    for (I = 0; I < 3u; I++) {
      In.FirstPortModeset = M & 1u;
      In.Lit = (M >> 1) & 1u;
      In.Connected = (M >> 2) & 1u;
      In.PktOpen = (M >> 3) & 1u;
      In.OpenKhz = ((M >> 4) & 1u) ? Rates[I] : 594000u;
      In.CharRateKhz = Rates[I];
      if (RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_STOP, &In) != RKG_DISP_AUDIO_P0_STOP) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u, "restore (stop): 96 input combinations (switch, lit, connected, pkt_open, char rate 0/148500/594000) "
                   "never write audio");
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_STOP, &Board) == RKG_DISP_AUDIO_P0_STOP &&
        strstr(RkgDispAudioPort0NeedName(RKG_DISP_AUDIO_P0_STOP), "stop path does not write audio") != NULL,
        "restore (stop) with the board's boot input: not written, the reason names the stop path");

  // ---- 持锁的整组写回之后：写回按快照关掉了音频包，记下的"已开着"不算数，一律配置；开关为 0 时不配置
  In = Board;
  In.PktOpen = 1u;
  In.OpenKhz = 594000u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_WRITE_BACK, &In) == RKG_DISP_AUDIO_P0_CONFIG,
        "write back after open at 594000: configure (the snapshot turned the audio packet bits off)");
  In.Lit = 0u;
  In.Connected = 0u;
  In.CharRateKhz = 0u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_WRITE_BACK, &In) == RKG_DISP_AUDIO_P0_CONFIG,
        "write back with no applied mode, disconnected and char rate 0: still handed to the config entry (it logs "
        "no link)");
  In.FirstPortModeset = 0u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_WRITE_BACK, &In) == RKG_DISP_AUDIO_P0_SWITCH_OFF,
        "write back with FirstPortModeset 0: not configured (hdmi0 stays with the firmware)");

  // ---- 拔掉与接回（HdmiTestMask bit0 模拟同一条路）：拔着时不配置；接回后记录已清，系统那一次提交要配置
  In = Board;
  In.PktOpen = 1u;
  In.OpenKhz = 594000u;
  In.Connected = 0u;
  Bad = 0u;
  for (I = 0; I < 3u; I++) {
    if (RkgDispAudioPort0Need(Commit3[I], &In) != RKG_DISP_AUDIO_P0_UNPLUGGED) {
      Bad++;
    }
  }
  Check(Bad == 0u, "port 0 reported disconnected: none of the three commit results configures");
  In = Board;                                      // 接回：插拔把记录清成 pkt_open 0
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_SAME, &In) == RKG_DISP_AUDIO_P0_CONFIG,
        "after the replug the os commit is 'no register written' (board): with the record cleared it configures");
  (void)RkgDispEldBuild(kEdidPixio, sizeof(kEdidPixio), Eld, &Info);
  RkgDispAudioStatusFrom(0u, Info.BasicAudio, 0u, Eld, Info.Length, NULL, &S);
  Check(S.Flags == 0u && S.EldLength == 0u,
        "status while unplugged: flags 0 (connected 0), eld 0 byte(s) - the endpoint shows unplugged");
  RkgDispAudioStatusFrom(1u, Info.BasicAudio, 0u, Eld, Info.Length, NULL, &S);
  Check(S.Flags == 0x3u && S.EldLength == 36u,
        "status after the replug: flags 0x3 (connected 1, audio 1, pkt_open 0), eld 36 byte(s) as on the board");
  RkgDispAudioStatusFrom(1u, Info.BasicAudio, 1u, Eld, Info.Length, NULL, &S);
  Check(S.Flags == 0x7u, "status after the commit configured audio: flags 0x7 (pkt_open 1) as on the board");

  // ---- 其余原因与判序
  In = Board;
  In.Lit = 0u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_KEEP_FW, &In) == RKG_DISP_AUDIO_P0_DARK,
        "no applied mode or display off: not configured (dark)");
  In = Board;
  In.CharRateKhz = 0u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_LAYER, &In) == RKG_DISP_AUDIO_P0_NO_RATE,
        "char rate 0: not configured (no link)");
  In = Board;
  In.FirstPortModeset = 0u;
  In.Lit = 0u;
  In.Connected = 0u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_SAME, &In) == RKG_DISP_AUDIO_P0_SWITCH_OFF,
        "order: FirstPortModeset 0 is reported before dark and disconnected");
  In = Board;
  In.Lit = 0u;
  In.Connected = 0u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_SAME, &In) == RKG_DISP_AUDIO_P0_DARK,
        "order: dark is reported before disconnected");
  In = Board;
  In.PktOpen = 1u;
  In.OpenKhz = 0u;
  In.CharRateKhz = 0u;
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_SAME, &In) == RKG_DISP_AUDIO_P0_NO_RATE,
        "order: char rate 0 never counts as 'already on at this rate' (open khz 0 == char rate 0)");
  Check(RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_COUNT, &Board) == RKG_DISP_AUDIO_P0_PARAM &&
        RkgDispAudioPort0Need(0xFFFFFFFFu, &Board) == RKG_DISP_AUDIO_P0_PARAM &&
        RkgDispAudioPort0Need(RKG_DISP_AUDIO_AT_LAYER, NULL) == RKG_DISP_AUDIO_P0_PARAM,
        "a call point past the table (5, 0xffffffff) and a null input: parameter reason");

  // ---- 名字与日志行
  Bad = 0u;
  for (I = 0; I < RKG_DISP_AUDIO_AT_COUNT; I++) {
    if (strcmp(RkgDispAudioAtName(I), "unknown") == 0) {
      Bad++;
    }
  }
  for (I = 0; I < RKG_DISP_AUDIO_P0_COUNT; I++) {
    if (strcmp(RkgDispAudioPort0NeedName(I), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u && strcmp(RkgDispAudioAtName(RKG_DISP_AUDIO_AT_COUNT), "unknown") == 0 &&
        strcmp(RkgDispAudioPort0NeedName(RKG_DISP_AUDIO_P0_COUNT), "unknown") == 0,
        "every call point 0..4 and every reason 0..7 has a name; values past the tables print \"unknown\"");
  Check(strcmp(RkgDispAudioAtName(RKG_DISP_AUDIO_AT_LAYER), "layer only") == 0 &&
        strcmp(RkgDispAudioAtName(RKG_DISP_AUDIO_AT_SAME), "no register written") == 0,
        "call point names match the commit line endings ('layer only', 'no register written')");
  snprintf(Log, sizeof(Log), RKG_DISP_AUDIO_P0_KEEP_FMT, RkgDispAudioAtName(RKG_DISP_AUDIO_AT_LAYER), 594000u, 3ul);
  Check(strstr(Log, "port 0 config after layer only: audio packets are already on at 594000 khz, not rewritten") != NULL &&
        strstr(Log, "3 commit(s) kept") != NULL,
        "keep line: call point, char rate and the kept count");
  snprintf(Log, sizeof(Log), RKG_DISP_AUDIO_P0_SKIP_FMT, RkgDispAudioAtName(RKG_DISP_AUDIO_AT_STOP),
           RkgDispAudioPort0NeedName(RKG_DISP_AUDIO_P0_STOP), 1u, 1u, 1u, 594000u, 1u, 594000u, 1ul);
  Check(strstr(Log, "port 0 config after restore (stop): not configured: the device stop path") != NULL &&
        strstr(Log, "char_rate_khz 594000, pkt_open 1 at 594000 khz") != NULL &&
        strstr(Log, "no audio register was written") != NULL,
        "skip line: call point, reason, the six inputs and 'no audio register was written'");
  snprintf(Log, sizeof(Log), RKG_DISP_AUDIO_P0_PLUG_FMT, "disconnected", 1ul, 594000ul, "x");
  Check(strstr(Log, "port 0 disconnected: audio packet record cleared (was open 1 at 594000 khz), no audio register "
                    "written") != NULL,
        "plug line: direction, the cleared record and 'no audio register written'");
}

// =====================================================================================================================
// DSP-HDMI-CTRL hdmi qp cmu guard：CMU_STATUS 三路时钟 off 位的判定（控制器配置时钟守卫的判定本体）
// =====================================================================================================================
// 位定义照 Linux dw-hdmi-qp.h：IPI_CLK_OFF bit1、VIDQPCLK_OFF bit3、LINKQPCLK_OFF bit5（0 = 开）
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h]。同一寄存器里 bit0/2/4
// 是三路时钟"在跑"的指示位（Rockchip BSP 内核把它们合成 HDMI_CTRL_CLK_EN = 0x15 读）
// [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:77]，bit6 与 bit9 板上恒为 1，含义未查到——判定只看三个 off 位。
// 开发板实测（守卫读到的 CMU_STATUS）：
//   0x00000255 三路全开（正常出图的每个口每次控制器配置都读到）；
//   0x0000024a ipi+vidqp 关（74.25 MHz 换模式的守卫跳过）；
//   0x00000240 无 off 位（同一条 720p60 换模式重试一拍的守卫放行）；
//   0x0000025a / 0x0000026a（docs/display/hdmi/controller/platform.md 的开发板实测值行，三路时钟都关的读数）。
void
TestHdmiQpCmuGuard (void)
{
  // { CMU_STATUS 读数, 期望（1 = 三路全开，0 = 有 off 位） }
  static const struct {
    uint32_t Cmu;
    uint32_t Want;
  } kVal[] = {
    { 0x00000255u, 1u },   // 板上正常出图：三路全开
    { 0x00000240u, 1u },   // 板上守卫放行（无 off 位，bit6/bit9 恒 1 不参与判定）
    { 0x00000000u, 1u },   // 全 0：三路都开
    { 0x0000024au, 0u },   // 板上守卫跳过：ipi(bit1)+vidqp(bit3) 关，linkqp 开
    { 0x0000025au, 0u },   // 板上读数：ipi+vidqp 关
    { 0x0000026au, 0u },   // 板上读数：三路都关（bit5 也在）
    { 0x00000002u, 0u },   // 只有 ipi 关
    { 0x00000008u, 0u },   // 只有 vidqp 关
    { 0x00000020u, 0u },   // 只有 linkqp 关
    { 0x0000002au, 0u },   // 三个 off 位都在
    { 0x00000015u, 1u },   // BSP 内核的"时钟在跑"指示位 0x15：不是 off 位，判开
  };
  uint32_t Bad = 0u;
  uint32_t I;

  Section("DSP-HDMI-CTRL hdmi qp cmu guard");

  // 判据的常量钉住：off 位掩码 = bit1|bit3|bit5 = 0x2a；等待预算与间隔照 VOP2 提交轮询的 100 ms / 5 ms。
  Check(RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK == 0x2au &&
            RKG_DISP_HDMIQP_CMU_IPI_CLK_OFF == (1u << 1) && RKG_DISP_HDMIQP_CMU_VIDQPCLK_OFF == (1u << 3) &&
            RKG_DISP_HDMIQP_CMU_LINKQPCLK_OFF == (1u << 5),
        "off mask: ipi bit1 + vidqp bit3 + linkqp bit5 = 0x2a (dw-hdmi-qp.h), 0 = on");
  Check(RKG_DISP_HDMIQP_CMU_WAIT_TIMEOUT_MS == 100u && RKG_DISP_HDMIQP_CMU_WAIT_INTERVAL_MS == 5u,
        "guard wait: budget 100 ms, interval 5 ms (the board measured the clocks coming on within ~30 ms of the "
        "vp commit; the single 26 us read was too early)");

  for (I = 0u; I < (uint32_t)(sizeof(kVal) / sizeof(kVal[0])); I++) {
    if (RkgDispCalcHdmiQpCmuClocksOn(kVal[I].Cmu) != kVal[I].Want) {
      Bad++;
      printf("        cmu_status 0x%08x: clocks-on %u (want %u)\n", kVal[I].Cmu, RkgDispCalcHdmiQpCmuClocksOn(kVal[I].Cmu),
             kVal[I].Want);
    }
  }
  Check(Bad == 0u, "judge: 11 rows (board 0x255/0x240 on, 0x24a/0x25a/0x26a off, per-bit 0x02/0x08/0x20/0x2a off, "
        "0x00 and the 0x15 run-bits on); %u wrong", Bad);
}

// AVI 帧按 Linux 的字段与打包、控制器配置按厂商驱动分 HDMI 与 DVI 两支。期望字节按 Linux 的
// hdmi_avi_infoframe_pack_only 与 drm_hdmi_avi_infoframe_from_display_mode 手算（ext-src/linux-hdmi-audio/
// drivers/video/hdmi.c:110-175、drivers/gpu/drm/drm_edid.c:7447-7536），YQ 与 YCbCr 色度按厂商驱动 hdmi_config_AVI。
// 显示器类型按开发板上的 Pixio EDID（有 HDMI VSDB、论坛块声明 SCDC）与它只留块 0 的版本（没有 CTA 扩展块，即 DVI）判。
void
TestHdmiQpAviLinux (void)
{
  static const struct {
    uint32_t    Vic, AviVic, Q, Enc, Colorimetry, Itc, Cn, Hdmi2;
    uint8_t     Want[9];
    const char *What;
  } kRow[] = {
    { 16u, 16u, 2u, 0u, 0u, 0u, 0u, 1u, { 0x82, 0x02, 0x0D, 0xDD, 0x12, 0x28, 0x08, 0x10, 0x40 },
      "1080p60 rgb full on an hdmi 2.0 sink: a0, m 16:9, r 8, q 2, yq 1" },
    { 2u, 2u, 0u, 2u, 0u, 0u, 0u, 0u, { 0x82, 0x02, 0x0D, 0xC3, 0x52, 0x58, 0x00, 0x02, 0x00 },
      "vic 2 yuv444: m 4:3, c 601 (sd vic)" },
    { 97u, 97u, 0u, 3u, 1u, 0u, 0u, 1u, { 0x82, 0x02, 0x0D, 0x54, 0x72, 0xE8, 0x60, 0x61, 0x00 },
      "pixio 4k60 yuv420 bt.2020: c 3, ec 6, m 16:9" },
    { 0u, 0u, 1u, 0u, 0u, 0u, 0u, 1u, { 0x82, 0x02, 0x0D, 0x51, 0x12, 0x08, 0x04, 0x00, 0x00 },
      "a detailed timing (vic 0) rgb limited: m none, yq 0" },
    { 98u, 98u, 2u, 0u, 0u, 0u, 0u, 1u, { 0x82, 0x02, 0x0D, 0xAB, 0x12, 0x08, 0x08, 0x62, 0x40 },
      "vic 98 (256:135): m none, the vic carries the aspect" },
    { 16u, 16u, 2u, 0u, 0u, 1u, 3u, 1u, { 0x82, 0x02, 0x0D, 0x2D, 0x12, 0x28, 0x88, 0x10, 0x70 },
      "1080p60 game content: itc 1, cn 3" },
    { 16u, 16u, 0u, 1u, 0u, 0u, 0u, 1u, { 0x82, 0x02, 0x0D, 0x85, 0x32, 0xA8, 0x00, 0x10, 0x00 },
      "1080p60 yuv422: c 709, yq 0 (yuv is always limited)" },
    { 16u, 16u, 2u, 0u, 0u, 0u, 0u, 0u, { 0x82, 0x02, 0x0D, 0x1D, 0x12, 0x28, 0x08, 0x10, 0x00 },
      "1080p60 rgb full on an hdmi 1.4 sink: yq 0" },
  };
  RKG_DISP_HDMIQP_AVI_FIELDS F;
  RKG_DISP_HDMIQP_STEP       Plan[RKG_DISP_HDMIQP_STEP_MAX];
  RKG_DISP_EDID_INFO         Info;
  uint8_t                    Buf[RKG_DISP_HDMIQP_AVI_BYTES];
  uint8_t                    Dvi[128];
  uint32_t                   Words[RKG_DISP_HDMIQP_AVI_WORDS];
  uint32_t                   I;
  uint32_t                   N;
  uint32_t                   Hdmi;
  uint32_t                   Hdmi2;
  uint32_t                   Count = 0;
  uint32_t                   HasAvi;
  uint32_t                   Y420;

  for (I = 0; I < (uint32_t)(sizeof(kRow) / sizeof(kRow[0])); I++) {
    uint32_t J;
    uint32_t TailZero = 1u;

    RkgDispHdmiQpAviFieldsOf(kRow[I].Vic, kRow[I].AviVic, kRow[I].Q, kRow[I].Enc, kRow[I].Colorimetry, kRow[I].Itc,
                             kRow[I].Cn, kRow[I].Hdmi2, &F);
    RkgDispHdmiQpAviPack(&F, Buf);
    for (J = 9u; J < RKG_DISP_HDMIQP_AVI_BYTES; J++) {
      TailZero &= (Buf[J] == 0u) ? 1u : 0u;
    }
    Check(memcmp(Buf, kRow[I].Want, sizeof(kRow[I].Want)) == 0 && TailZero != 0u,
          "avi like linux: %s (got %02x %02x %02x %02x | %02x %02x %02x %02x %02x)", kRow[I].What, Buf[0], Buf[1], Buf[2],
          Buf[3], Buf[4], Buf[5], Buf[6], Buf[7], Buf[8]);
  }
  // 五个字：第 0 个字是版本与长度，其余按 4 字节一组、低字节在前（第一行那一帧）
  RkgDispHdmiQpAviFieldsOf(16u, 16u, 2u, 0u, 0u, 0u, 0u, 1u, &F);
  RkgDispHdmiQpAviPack(&F, Buf);
  RkgDispHdmiQpAviWords(Buf, Words);
  Check(Words[0] == 0x000D0200u && Words[1] == 0x082812DDu && Words[2] == 0x00004010u && Words[3] == 0u &&
            Words[4] == 0u,
        "avi words: 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x", Words[0], Words[1], Words[2], Words[3], Words[4]);
  Check(RkgDispHdmiQpCeaAspect(1u) == RKG_DISP_HDMIQP_AVI_ASPECT_4_3 &&
            RkgDispHdmiQpCeaAspect(3u) == RKG_DISP_HDMIQP_AVI_ASPECT_16_9 &&
            RkgDispHdmiQpCeaAspect(64u) == RKG_DISP_HDMIQP_AVI_ASPECT_16_9 &&
            RkgDispHdmiQpCeaAspect(65u) == RKG_DISP_HDMIQP_AVI_ASPECT_NONE &&
            RkgDispHdmiQpCeaAspect(118u) == RKG_DISP_HDMIQP_AVI_ASPECT_16_9 &&
            RkgDispHdmiQpCeaAspect(127u) == RKG_DISP_HDMIQP_AVI_ASPECT_NONE &&
            RkgDispHdmiQpCeaAspect(0u) == RKG_DISP_HDMIQP_AVI_ASPECT_NONE &&
            RkgDispHdmiQpCeaAspect(194u) == RKG_DISP_HDMIQP_AVI_ASPECT_16_9 &&
            RkgDispHdmiQpCeaAspect(202u) == RKG_DISP_HDMIQP_AVI_ASPECT_NONE,
        "cea picture aspect per drm_edid.c: 1 4:3, 3/64/118/194 16:9, 0/65/127/202 none");

  // 显示器类型：Pixio（开发板实测 EDID）是 HDMI 2.0；只留块 0 是 DVI；没有 EDID 按 HDMI。
  memset(&Info, 0, sizeof(Info));
  (void)EdidParseDefault(kEdidPixio, (uint32_t)sizeof(kEdidPixio), &Info, NULL, 0u, &Count);
  for (I = 0, Y420 = 0u; I < RKG_DISP_EDID_VIC_MAP_BYTES; I++) {
    Y420 |= (uint32_t)Info.Y420CmdbVic[I] | (uint32_t)Info.Y420VdbVic[I];
  }
  RkgDispHdmiQpSinkKindOf(1u, Info.HasHdmiVsdb, Info.HfScdcPresent, Y420, &Hdmi, &Hdmi2);
  Check(Hdmi == 1u && Hdmi2 == 1u, "pixio edid: hdmi vsdb %u scdc %u -> hdmi %u, hdmi 2.0 %u",
        (uint32_t)Info.HasHdmiVsdb, (uint32_t)Info.HfScdcPresent, Hdmi, Hdmi2);
  memcpy(Dvi, kEdidPixio, sizeof(Dvi));
  Dvi[127] = (uint8_t)(Dvi[127] + Dvi[126]);         // 扩展块数改 0，校验和补回差值
  Dvi[126] = 0u;
  memset(&Info, 0, sizeof(Info));
  Check(EdidParseDefault(Dvi, (uint32_t)sizeof(Dvi), &Info, NULL, 0u, &Count) == RKG_DISP_EDID_OK,
        "pixio block 0 alone parses (a dvi edid)");
  RkgDispHdmiQpSinkKindOf(1u, Info.HasHdmiVsdb, Info.HfScdcPresent, 0u, &Hdmi, &Hdmi2);
  Check(Hdmi == 0u && Hdmi2 == 0u, "an edid without a cta block (no hdmi vsdb) is a dvi sink");
  RkgDispHdmiQpSinkKindOf(0u, 0u, 0u, 0u, &Hdmi, &Hdmi2);
  Check(Hdmi == 1u && Hdmi2 == 0u, "no edid: treated as hdmi (vendor default), not hdmi 2.0");

  // DVI 一支只写 bypass、OPMODE_DVI，并清两个信息帧使能；没有 AVI 一步。
  N = RkgDispHdmiQpCtrlPlan(0u, 1u, Plan);
  for (I = 0, HasAvi = 0u; I < N; I++) {
    HasAvi |= (Plan[I].Off == RKG_DISP_HDMIQP_STEP_AVI) ? 1u : 0u;
  }
  Check(N == 3u && HasAvi == 0u && Plan[0].Off == RKG_DISP_HDMIQP_HDCP2_CONFIG0 &&
            Plan[0].Val == RKG_DISP_HDMIQP_HDCP2_BYPASS && Plan[1].Off == RKG_DISP_HDMIQP_LINK_CONFIG0 &&
            Plan[1].Mask == RKG_DISP_HDMIQP_OPMODE_DVI && Plan[1].Val == RKG_DISP_HDMIQP_OPMODE_DVI &&
            Plan[2].Off == RKG_DISP_HDMIQP_PKT_EN && Plan[2].Val == 0u,
        "dvi plan: hdcp2 bypass, opmode_dvi set, avi/vsi enables cleared, no avi (%u writes)", N);
  // HDMI 一支：清 OPMODE_DVI 在前，AVI 在 keepout 之后，最后是 TMDS 工作模式（视频通路禁用位与两个 FRL 位）。
  N = RkgDispHdmiQpCtrlPlan(1u, 1u, Plan);
  Check(N == 9u && Plan[0].Off == RKG_DISP_HDMIQP_LINK_CONFIG0 && Plan[0].Mask == RKG_DISP_HDMIQP_OPMODE_DVI &&
            Plan[0].Val == 0u && Plan[3].Off == RKG_DISP_HDMIQP_STEP_AVI &&
            Plan[7].Off == RKG_DISP_HDMIQP_GLOBAL_SWDISABLE && Plan[7].Mask == 0x40u && Plan[7].Val == 0u &&
            Plan[8].Off == RKG_DISP_HDMIQP_LINK_CONFIG0 && Plan[8].Mask == 0x101u && Plan[8].Val == 0u,
        "hdmi plan: clear opmode_dvi, ..., avi at step 4, clear video swdisable and the frl bits (%u writes)", N);
  N = RkgDispHdmiQpCtrlPlan(1u, 0u, Plan);
  for (I = 0, HasAvi = 0u; I < N; I++) {
    HasAvi |= (Plan[I].Off == RKG_DISP_HDMIQP_GLOBAL_SWDISABLE) ? 1u : 0u;
  }
  Check(N == 8u && HasAvi == 0u, "a port whose access list lacks 0x044 gets a plan without it (%u writes)", N);
  Check(RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_GLOBAL_SWDISABLE, 0u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_GLOBAL_SWDISABLE, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_LINK_CONFIG0, 1u) == RKG_DISP_HDMI0_ACCESS_OK,
        "hdmi0 access list has 0x044 (audio uses it) and 0x968 read/write: port 0 runs the full hdmi plan");
}
