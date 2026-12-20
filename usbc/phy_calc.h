// phy_calc.h：组合 PHY0 只读探测的纯函数——读前核对、读数解码、沿用固件状态的判定。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束：不引用 ntddk.h / wdf.h，内核（usbc/phy_usbdp.c）与主机单测（test/hosttest_usbc.c 的
// DPA-TC-PHY-PROBE 组）编同一份；全部 static __inline，只做判定与解码，不做任何 I/O，也不写寄存器。
// 寄存器、位与读前的前提见 docs/external/rk3588-usbdp-phy/README.md；读前逐项核对的条件见
// docs/usbc-dp/typec/usbdp-phy/design.md 的 DPA-TC-PHY-PROBE 一节：读错块可能使总线停止响应。
#pragma once

#include "usbc_ioctl.h"

// 本文件不含任何系统头；空指针常量在内核头与 <stddef.h> 都没有先被包含时在这里补上。
#ifndef NULL
#define NULL ((void *)0)
#endif

// ---- CRU 与 PMU1 的位 -----------------------------------------------------------------------------------------------
// 门控寄存器 1 表示门关，软复位寄存器 1 表示复位中，两者都与"已开、已放开"相反。
#define USBC_PHY_GATE_CON02_CLK      0x00000100u  // GATE_CON02 bit8：clk_usbdp_phy0_immortal
#define USBC_PHY_GATE_CON72_PCLK     0x00000004u  // GATE_CON72 bit2：pclk_usbdpphy0
#define USBC_PHY_GATE_CON55_VO0GRF   0x00000400u  // GATE_CON55 bit10：pclk_vo0grf
#define USBC_PHY_SOFTRST_INIT        0x00000100u  // SOFTRST_CON02 bit8：init
#define USBC_PHY_SOFTRST_CMN         0x00000200u  // SOFTRST_CON02 bit9：cmn
#define USBC_PHY_SOFTRST_LANE        0x00000400u  // SOFTRST_CON02 bit10：lane
#define USBC_PHY_SOFTRST_PCS_APB     0x00000800u  // SOFTRST_CON02 bit11：pcs_apb
#define USBC_PHY_SOFTRST_PMA_APB     0x00000004u  // SOFTRST_CON72 bit2：pma_apb
#define USBC_PHY_PMU1_PD_VO0_ON      0x00020000u  // PMU1 +0x290 bit17：PD_VO0 上电完成

// ---- PMA 的位 -------------------------------------------------------------------------------------------------------
#define USBC_PHY_PMA_LANE_MUX_SHIFT  4u
#define USBC_PHY_PMA_LANE_MUX_MASK   0x000000F0u  // 0x0288 bit7:4：每个 PHY 通道的用途，1 = DP
#define USBC_PHY_PMA_DP_TX_MASK      0x0000000Fu  // 0x0288 bit3:0：每个 PHY 通道的 DP 发送使能
#define USBC_PHY_PMA_DP_RATE_SHIFT   5u
#define USBC_PHY_PMA_DP_RATE_MASK    0x00000060u  // 0x028C bit6:5：0 RBR、1 HBR、2 HBR2、3 HBR3
#define USBC_PHY_PMA_LANE_SWAP       0x00000004u  // 0x028C bit2
#define USBC_PHY_PMA_LCPLL_LOCK      0x00000080u  // 0x0350 bit7
#define USBC_PHY_PMA_ROPLL_LOCK      0x00000002u  // 0x0354 bit1
#define USBC_PHY_PMA_DP_INIT_RSTN    0x00000008u  // 0x038C bit3：1 = 放开
#define USBC_PHY_PMA_DP_CMN_RSTN     0x00000004u  // 0x038C bit2：1 = 放开
#define USBC_PHY_PMA_CDR_DONE        0x00000001u  // 0x0B84、0x1B84 bit0

// ---- GRF 的位 -------------------------------------------------------------------------------------------------------
#define USBC_PHY_USBDP_GRF_LOW_PWRN  0x00002000u  // USBDPPHY GRF +0x0004 bit13
#define USBC_PHY_USBDP_GRF_RX_LFPS   0x00004000u  // 同上 bit14
#define USBC_PHY_USB_GRF_CFG_MASK    0x0000FFFFu  // USB GRF +0x001C bit15:0
#define USBC_PHY_USB_GRF_CFG_OPEN    0x00000188u  // SuperSpeed 口开
#define USBC_PHY_USB_GRF_CFG_CLOSED  0x00001100u  // SuperSpeed 口关
#define USBC_PHY_VO_LANE_SEL_MASK    0x000000FFu  // VO0 GRF +0x0000 bit7:0
#define USBC_PHY_VO_AUX_INV_MASK     0x00000300u  // 同上 bit9:8：bit8 输出、bit9 输入，1 = 反相
#define USBC_PHY_VO_HPD_MASK         0x00000C00u  // 同上 bit11:10：bit10 选择、bit11 电平

// ---- 读前核对 -------------------------------------------------------------------------------------------------------
// PMA 能不能读：两个时钟门都开、pma_apb 与 pcs_apb 都已放开。返回 USBC_PHY_SKIP_* 的位或，0 表示可以读。
// 只用这四个前提：pclk_usbdpphy0 供 APB，pma_apb 与 pcs_apb 是 PMA 与 PCS 的复位，缺一个就可能读到正在复位的块。
static __inline uint32_t
UsbcPhyPmaSkipReason (uint32_t GateCon02, uint32_t GateCon72, uint32_t SoftRstCon02, uint32_t SoftRstCon72)
{
  uint32_t skip = 0;

  if (((GateCon02 & USBC_PHY_GATE_CON02_CLK) != 0) || ((GateCon72 & USBC_PHY_GATE_CON72_PCLK) != 0)) {
    skip |= USBC_PHY_SKIP_PMA_GATE;
  }
  if (((SoftRstCon02 & USBC_PHY_SOFTRST_PCS_APB) != 0) || ((SoftRstCon72 & USBC_PHY_SOFTRST_PMA_APB) != 0)) {
    skip |= USBC_PHY_SKIP_PMA_RESET;
  }
  return skip;
}

// VO0 GRF 能不能读：PD_VO0 已上电、pclk_vo0grf 的门开。返回 USBC_PHY_SKIP_* 的位或，0 表示可以读。
static __inline uint32_t
UsbcPhyVo0SkipReason (uint32_t Pmu1Status, uint32_t GateCon55)
{
  uint32_t skip = 0;

  if ((Pmu1Status & USBC_PHY_PMU1_PD_VO0_ON) == 0) {
    skip |= USBC_PHY_SKIP_VO0_POWER;
  }
  if ((GateCon55 & USBC_PHY_GATE_CON55_VO0GRF) != 0) {
    skip |= USBC_PHY_SKIP_VO0_GATE;
  }
  return skip;
}

// ---- 解码 -----------------------------------------------------------------------------------------------------------
// 每个 PHY 通道的用途位，bit0 是通道 0。
static __inline uint32_t
UsbcPhyLaneMux (uint32_t LaneMuxAndEn)
{
  return (LaneMuxAndEn & USBC_PHY_PMA_LANE_MUX_MASK) >> USBC_PHY_PMA_LANE_MUX_SHIFT;
}

// 用途位换成模式：四个通道都给 DP 是 Dp4；通道 0、1 为 USB、2、3 为 DP，或相反，是 UsbDp2；
// 其余组合（含全为 USB、三个通道给 DP、相邻通道各给一半）本模块不认，记 None。
static __inline uint32_t
UsbcPhyModeFromLaneMux (uint32_t LaneMux)
{
  if (LaneMux == 0xFu) {
    return USBC_PHY_MODE_DP4;
  }
  if (LaneMux == 0x0Cu || LaneMux == 0x03u) {
    return USBC_PHY_MODE_USBDP2;
  }
  return USBC_PHY_MODE_NONE;
}

// 用途位换方向：通道 0、1 为 USB、2、3 为 DP 是正插；相反是反插。纯 DP 与其余组合没有方向。
static __inline uint32_t
UsbcPhyDirectionFromLaneMux (uint32_t LaneMux)
{
  uint32_t pairLow = LaneMux & 0x3u;
  uint32_t pairHigh = (LaneMux >> 2) & 0x3u;

  if (pairLow == 0u && pairHigh == 0x3u) {
    return USBC_PHY_FLIP_NORMAL;
  }
  if (pairLow == 0x3u && pairHigh == 0u) {
    return USBC_PHY_FLIP_FLIP;
  }
  return USBC_PHY_FLIP_UNKNOWN;
}

// 用途位为 DP 的通道个数。
static __inline uint32_t
UsbcPhyDpLaneCount (uint32_t LaneMux)
{
  uint32_t lanes = 0;
  uint32_t bit;

  for (bit = 0; bit < 4u; bit++) {
    if ((LaneMux & (1u << bit)) != 0) {
      lanes++;
    }
  }
  return lanes;
}

// USB GRF +0x001C 的 bit15:0 换成 SuperSpeed 口的状态。
static __inline uint32_t
UsbcPhySuperSpeedPort (uint32_t UsbGrf)
{
  uint32_t cfg = UsbGrf & USBC_PHY_USB_GRF_CFG_MASK;

  if (cfg == USBC_PHY_USB_GRF_CFG_OPEN) {
    return USBC_PHY_SS_OPEN;
  }
  if (cfg == USBC_PHY_USB_GRF_CFG_CLOSED) {
    return USBC_PHY_SS_CLOSED;
  }
  return USBC_PHY_SS_OTHER;
}

// 是否沿用固件状态：固件按正插的引脚分配 D 初始化，读数是"USB3 加 DP 2 通道、正插、LCPLL 锁定"时可以沿用，
// 不必重新初始化；其余情况返回 0。本函数只做判定，用于探测的日志与诊断；进入 D0 时的接管见
// usbc/phy_usbdp.c 的 UsbcPhyAdopt。
static __inline uint32_t
UsbcPhyReuseFirmware (uint32_t Mode, uint32_t Direction, uint32_t LcpllLocked)
{
  if (Mode == USBC_PHY_MODE_USBDP2 && Direction == USBC_PHY_FLIP_NORMAL && LcpllLocked != 0) {
    return 1u;
  }
  return 0u;
}

// 按有效性解码。调用方先把 Decoded 清零；DecodedMask 给出哪几组解出（没读的块对应的字段保持 0）。
// 读某个寄存器失败时 ValidMask 里没有那一位，从它取出的字段不解，模式与方向也就不能判。
static __inline void
UsbcPhyDecode (uint32_t ValidMask, const uint32_t *Raw, USBC_PHY_DECODED *Decoded, uint32_t *DecodedMask)
{
  if ((ValidMask & (1u << USBC_PHY_RAW_PMA_LANE_MUX)) != 0) {
    uint32_t laneMux = UsbcPhyLaneMux(Raw[USBC_PHY_RAW_PMA_LANE_MUX]);

    Decoded->LaneMux = laneMux;
    Decoded->DpTxEnable = Raw[USBC_PHY_RAW_PMA_LANE_MUX] & USBC_PHY_PMA_DP_TX_MASK;
    Decoded->Mode = UsbcPhyModeFromLaneMux(laneMux);
    Decoded->Direction = UsbcPhyDirectionFromLaneMux(laneMux);
    Decoded->DpLanes = UsbcPhyDpLaneCount(laneMux);
    *DecodedMask |= USBC_PHY_DECODE_PMA;
  } else {
    // 没读 PMA 就没有方向可判；写 unknown 而不是留在 0（0 是"正插"），避免把没读到当成正插。
    Decoded->Direction = USBC_PHY_FLIP_UNKNOWN;
  }
  if ((ValidMask & (1u << USBC_PHY_RAW_PMA_DP_LINK)) != 0) {
    Decoded->DpRate = (Raw[USBC_PHY_RAW_PMA_DP_LINK] & USBC_PHY_PMA_DP_RATE_MASK) >> USBC_PHY_PMA_DP_RATE_SHIFT;
    Decoded->LaneSwap = (Raw[USBC_PHY_RAW_PMA_DP_LINK] & USBC_PHY_PMA_LANE_SWAP) != 0 ? 1u : 0u;
  }
  if ((ValidMask & (1u << USBC_PHY_RAW_PMA_LCPLL)) != 0) {
    Decoded->LcpllLocked = (Raw[USBC_PHY_RAW_PMA_LCPLL] & USBC_PHY_PMA_LCPLL_LOCK) != 0 ? 1u : 0u;
  }
  if ((ValidMask & (1u << USBC_PHY_RAW_PMA_ROPLL)) != 0) {
    Decoded->RopllLocked = (Raw[USBC_PHY_RAW_PMA_ROPLL] & USBC_PHY_PMA_ROPLL_LOCK) != 0 ? 1u : 0u;
  }
  if ((ValidMask & (1u << USBC_PHY_RAW_PMA_DP_RSTN)) != 0) {
    Decoded->DpResetReleased =
        ((Raw[USBC_PHY_RAW_PMA_DP_RSTN] & (USBC_PHY_PMA_DP_INIT_RSTN | USBC_PHY_PMA_DP_CMN_RSTN)) ==
         (USBC_PHY_PMA_DP_INIT_RSTN | USBC_PHY_PMA_DP_CMN_RSTN)) ? 1u : 0u;
  }
  if ((ValidMask & (1u << USBC_PHY_RAW_PMA_CDR_LANE0)) != 0) {
    Decoded->CdrLane0 = (Raw[USBC_PHY_RAW_PMA_CDR_LANE0] & USBC_PHY_PMA_CDR_DONE) != 0 ? 1u : 0u;
  }
  if ((ValidMask & (1u << USBC_PHY_RAW_PMA_CDR_LANE2)) != 0) {
    Decoded->CdrLane2 = (Raw[USBC_PHY_RAW_PMA_CDR_LANE2] & USBC_PHY_PMA_CDR_DONE) != 0 ? 1u : 0u;
  }
  if ((ValidMask & (1u << USBC_PHY_RAW_USBDP_GRF)) != 0) {
    Decoded->LowPwrn = (Raw[USBC_PHY_RAW_USBDP_GRF] & USBC_PHY_USBDP_GRF_LOW_PWRN) != 0 ? 1u : 0u;
    Decoded->RxLfps = (Raw[USBC_PHY_RAW_USBDP_GRF] & USBC_PHY_USBDP_GRF_RX_LFPS) != 0 ? 1u : 0u;
  }
  if ((ValidMask & (1u << USBC_PHY_RAW_USB_GRF)) != 0) {
    Decoded->SuperSpeedPort = UsbcPhySuperSpeedPort(Raw[USBC_PHY_RAW_USB_GRF]);
  }
  if (((ValidMask & (1u << USBC_PHY_RAW_USBDP_GRF)) != 0) && ((ValidMask & (1u << USBC_PHY_RAW_USB_GRF)) != 0)) {
    *DecodedMask |= USBC_PHY_DECODE_GRF;
  }
  if ((ValidMask & (1u << USBC_PHY_RAW_VO0_GRF)) != 0) {
    Decoded->VoLaneSelect = Raw[USBC_PHY_RAW_VO0_GRF] & USBC_PHY_VO_LANE_SEL_MASK;
    Decoded->VoAuxInverted = (Raw[USBC_PHY_RAW_VO0_GRF] & USBC_PHY_VO_AUX_INV_MASK) >> 8;
    Decoded->VoHpd = (Raw[USBC_PHY_RAW_VO0_GRF] & USBC_PHY_VO_HPD_MASK) >> 10;
    *DecodedMask |= USBC_PHY_DECODE_VO0;
  }
  Decoded->ReuseFirmware = UsbcPhyReuseFirmware(Decoded->Mode, Decoded->Direction, Decoded->LcpllLocked);
}

// ---- 通道映射 -------------------------------------------------------------------------------------------------------
// 一种模式与方向下四个 PHY 通道的用法。PHY 通道 0～3 对应插座的 B11-B10、A2-A3、A11-A10、B2-B3。
typedef struct _USBC_PHY_LAYOUT {
  uint32_t Mode;          // USBC_PHY_MODE_USBDP2 或 USBC_PHY_MODE_DP4
  uint32_t Flip;          // USBC_PHY_FLIP_NORMAL 或 USBC_PHY_FLIP_FLIP
  uint32_t LaneMux;       // bit n = 1：PHY 通道 n 给 DP；0：给 USB
  uint32_t DpLaneSel[4];  // DP 通道 i 所在的 PHY 通道
  uint32_t DpLanes;       // DP 通道数：2 或 4
  uint32_t AuxInvert;     // 1 = AUX 的输入与输出都反相
} USBC_PHY_LAYOUT;

// 按模式与方向算映射；模式或方向不是已知取值时返回 0，Layout 不改。
//   正插：DP 通道 0～3 在 PHY 通道 2、3、1、0，AUX 不反相；反插：在 PHY 通道 0、1、3、2，AUX 反相。
//   USB3 加 DP 2 通道（引脚分配 D）：正插时 PHY 通道 0、1 给 USB，反插时 2、3 给 USB。
//   DP 4 通道（引脚分配 C、E）：四个通道都给 DP。
static __inline int
UsbcPhyLayout (uint32_t Mode, uint32_t Flip, USBC_PHY_LAYOUT *Layout)
{
  if (Mode != USBC_PHY_MODE_USBDP2 && Mode != USBC_PHY_MODE_DP4) {
    return 0;
  }
  if (Flip != USBC_PHY_FLIP_NORMAL && Flip != USBC_PHY_FLIP_FLIP) {
    return 0;
  }
  Layout->Mode = Mode;
  Layout->Flip = Flip;
  if (Flip == USBC_PHY_FLIP_NORMAL) {
    Layout->DpLaneSel[0] = 2; Layout->DpLaneSel[1] = 3; Layout->DpLaneSel[2] = 1; Layout->DpLaneSel[3] = 0;
    Layout->AuxInvert = 0;
  } else {
    Layout->DpLaneSel[0] = 0; Layout->DpLaneSel[1] = 1; Layout->DpLaneSel[2] = 3; Layout->DpLaneSel[3] = 2;
    Layout->AuxInvert = 1;
  }
  if (Mode == USBC_PHY_MODE_DP4) {
    Layout->LaneMux = 0xFu;
    Layout->DpLanes = 4;
  } else {
    Layout->LaneMux = (Flip == USBC_PHY_FLIP_NORMAL) ? 0xCu : 0x3u;
    Layout->DpLanes = 2;
  }
  return 1;
}

// 模式是否含 USB3（有通道分给 USB）。
static __inline uint32_t
UsbcPhyModeHasUsb (uint32_t Mode)
{
  return (Mode == USBC_PHY_MODE_USBDP2) ? 1u : 0u;
}

// CMN_LANE_MUX_AND_EN 的 bit3:0：承载前 Lanes 个 DP 通道的 PHY 通道各占一位。
static __inline uint32_t
UsbcPhyDpEnableBits (const USBC_PHY_LAYOUT *Layout, uint32_t Lanes)
{
  uint32_t bits = 0;
  uint32_t index;

  for (index = 0; index < Lanes && index < 4u; index++) {
    bits |= 1u << Layout->DpLaneSel[index];
  }
  return bits;
}

// 写进 VO0 GRF +0x0000 的值（高 16 位是写使能）：DP 通道选择（PHY 通道 k 占 [2k+1:2k]，值为它承载的 DP 通道号）、
// AUX 两个极性位、HPD 模拟位（bit10 选择恒为 1，bit11 为电平）。
static __inline uint32_t
UsbcPhyVoGrfValue (const USBC_PHY_LAYOUT *Layout, uint32_t HpdHigh)
{
  uint32_t value = 0;
  uint32_t index;

  for (index = 0; index < Layout->DpLanes; index++) {
    value |= index << (2u * Layout->DpLaneSel[index]);
  }
  if (Layout->AuxInvert != 0) {
    value |= USBC_PHY_VO_AUX_INV_MASK;
  }
  value |= (HpdHigh != 0) ? 0x00000C00u : 0x00000400u;
  return ((USBC_PHY_VO_LANE_SEL_MASK | USBC_PHY_VO_AUX_INV_MASK | USBC_PHY_VO_HPD_MASK) << 16) | value;
}

// 只改 HPD 模拟位的写入值：高写 3，低写 1。
static __inline uint32_t
UsbcPhyVoGrfHpdValue (uint32_t HpdHigh)
{
  return (USBC_PHY_VO_HPD_MASK << 16) | ((HpdHigh != 0) ? 0x00000C00u : 0x00000400u);
}

// ---- DP 的速率与摆幅 ------------------------------------------------------------------------------------------------
#define USBC_PHY_RATE_INVALID  0xFFFFFFFFu

// 链路速率（Mbps 每通道）换成 CMN_DP_LINK 的速率档：1620、2700、5400、8100 对应 0～3；其余返回 USBC_PHY_RATE_INVALID。
static __inline uint32_t
UsbcPhyRateIndex (uint32_t LinkRateMbps)
{
  switch (LinkRateMbps) {
  case 1620u:
    return 0u;
  case 2700u:
    return 1u;
  case 5400u:
    return 2u;
  case 8100u:
    return 3u;
  default:
    return USBC_PHY_RATE_INVALID;
  }
}

// 通道数是否合格：1、2、4，且不大于当前映射提供给 DP 的通道数。
static __inline int
UsbcPhyLanesValid (uint32_t Lanes, uint32_t DpLanes)
{
  if (Lanes != 1u && Lanes != 2u && Lanes != 4u) {
    return 0;
  }
  return (Lanes <= DpLanes) ? 1 : 0;
}

// 一个通道的摆幅与预加重是否合格：各 0～3，两者之和不大于 3。
static __inline int
UsbcPhyVoltageValid (uint32_t Swing, uint32_t PreEmphasis)
{
  if (Swing > 3u || PreEmphasis > 3u) {
    return 0;
  }
  return (Swing + PreEmphasis <= 3u) ? 1 : 0;
}

// 一组驱动参数：写进 PHY 通道 n 的 trsv_reg0204～0207（PMA 0x0810 + 0x800n 起的四个寄存器）。
typedef struct _USBC_PHY_DRIVE {
  uint8_t Reg[4];
} USBC_PHY_DRIVE;

// 按速率档、摆幅档与预加重档取驱动参数；组合不合格时返回 NULL。
// 取值是瑞芯微为这块 PHY 调定的硬件参数。来源：逐项取自 Linux 主线 drivers/phy/rockchip/phy-rockchip-usbdp.c 的
// rk3588_dp_tx_drv_ctrl_rbr_hbr_typec、rk3588_dp_tx_drv_ctrl_hbr2 与 rk3588_dp_tx_drv_ctrl_hbr3（权利人
// Rockchip Electronics Co., Ltd.、Collabora Ltd.），只取数值，按硬件事实使用（出处、许可与口径见
// THIRD-PARTY-NOTICES.md 的"按硬件事实取用的寄存器数值"一节）；写入步骤见 docs/external/rk3588-usbdp-phy/README.md
// 的"设摆幅与预加重"一节。RBR 与 HBR 用 Type-C 复用时的那一张表（与不经 Type-C 的表只差摆幅 2、预加重 0 一组），
// HBR2、HBR3 各一张。
static __inline const USBC_PHY_DRIVE *
UsbcPhyDrive (uint32_t RateIndex, uint32_t Swing, uint32_t PreEmphasis)
{
  static const USBC_PHY_DRIVE rbrHbr[4][4] = {
    { { { 0x20, 0x10, 0x42, 0xE5 } }, { { 0x26, 0x14, 0x42, 0xE5 } }, { { 0x29, 0x18, 0x42, 0xE5 } }, { { 0x2B, 0x1C, 0x43, 0xE7 } } },
    { { { 0x23, 0x10, 0x42, 0xE7 } }, { { 0x2A, 0x17, 0x43, 0xE7 } }, { { 0x2B, 0x1A, 0x43, 0xE7 } }, { { 0, 0, 0, 0 } } },
    { { { 0x27, 0x10, 0x43, 0x67 } }, { { 0x2B, 0x17, 0x43, 0xE7 } }, { { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 } } },
    { { { 0x29, 0x10, 0x43, 0xE7 } }, { { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 } } },
  };
  static const USBC_PHY_DRIVE hbr2[4][4] = {
    { { { 0x21, 0x10, 0x42, 0xE5 } }, { { 0x26, 0x14, 0x42, 0xE5 } }, { { 0x26, 0x16, 0x43, 0xE5 } }, { { 0x2A, 0x19, 0x43, 0xE7 } } },
    { { { 0x24, 0x10, 0x42, 0xE7 } }, { { 0x2A, 0x17, 0x43, 0xE7 } }, { { 0x2B, 0x1A, 0x43, 0xE7 } }, { { 0, 0, 0, 0 } } },
    { { { 0x28, 0x10, 0x42, 0xE7 } }, { { 0x2B, 0x17, 0x43, 0xE7 } }, { { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 } } },
    { { { 0x28, 0x10, 0x43, 0xE7 } }, { { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 } } },
  };
  static const USBC_PHY_DRIVE hbr3[4][4] = {
    { { { 0x21, 0x10, 0x42, 0xE5 } }, { { 0x26, 0x14, 0x42, 0xE5 } }, { { 0x26, 0x16, 0x43, 0xE5 } }, { { 0x29, 0x18, 0x43, 0xE7 } } },
    { { { 0x24, 0x10, 0x42, 0xE7 } }, { { 0x2A, 0x18, 0x43, 0xE7 } }, { { 0x2B, 0x1B, 0x43, 0xE7 } }, { { 0, 0, 0, 0 } } },
    { { { 0x27, 0x10, 0x42, 0xE7 } }, { { 0x2B, 0x18, 0x43, 0xE7 } }, { { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 } } },
    { { { 0x28, 0x10, 0x43, 0xE7 } }, { { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 } } },
  };

  if (RateIndex > 3u || UsbcPhyVoltageValid(Swing, PreEmphasis) == 0) {
    return NULL;
  }
  if (RateIndex <= 1u) {
    return &rbrHbr[Swing][PreEmphasis];
  }
  return (RateIndex == 2u) ? &hbr2[Swing][PreEmphasis] : &hbr3[Swing][PreEmphasis];
}

// trsv_reg0215 的发送时钟反相位（bit1）：RBR、HBR 时写该 PHY 通道的用途位（给 DP 的通道为 1），HBR2、HBR3 时写 0。
static __inline uint32_t
UsbcPhyTxClockInvert (uint32_t RateIndex, uint32_t LaneIsDp)
{
  return (RateIndex <= 1u && LaneIsDp != 0) ? 1u : 0u;
}

// 引脚分配换成模式：C、E 是 DP 4 通道，D 是 USB3 加 DP 2 通道，其余本板不支持，返回 USBC_PHY_MODE_NONE。
// 入参是 USBC_PIN_ASSIGNMENT_*（usbc_dpif.h），数值与 DP 交替模式的字母顺序相同：C 为 3、D 为 4、E 为 5。
static __inline uint32_t
UsbcPhyModeFromPinAssignment (uint32_t PinAssignment)
{
  switch (PinAssignment) {
  case 3u:
  case 5u:
    return USBC_PHY_MODE_DP4;
  case 4u:
    return USBC_PHY_MODE_USBDP2;
  default:
    return USBC_PHY_MODE_NONE;
  }
}

// DP 许可（USBC_PHY_STATE.DpAllowed，持 PhyLock）：GPU 内核驱动经接口表调 DP 侧的上电、设速率、设摆幅时，在
// PhyLock 之内先查它。连接器驱动在 DP 配置完成（组合 PHY 已切到引脚分配对应的模式、DpConfigured 已置 1）之后
// 置 1；拔出、退出 DP 模式、换引脚分配、离开 D0 时，在清 DpConfigured 与其余清理之前清 0，进入 D0 时为 0。
// 置位晚于 DpConfigured、清零早于 DpConfigured，许可为 1 时 DpConfigured 必为 1。返回 1 表示放行。
static __inline int
UsbcPhyDpCallAllowed (uint32_t DpAllowed)
{
  return (DpAllowed != 0) ? 1 : 0;
}

// 名称，写日志与诊断输出用（程序输出用英文）。
static __inline const char *
UsbcPhyModeName (uint32_t Mode)
{
  switch (Mode) {
  case USBC_PHY_MODE_USBDP2:
    return "usbdp2";
  case USBC_PHY_MODE_DP4:
    return "dp4";
  default:
    return "none";
  }
}

static __inline const char *
UsbcPhyDirectionName (uint32_t Direction)
{
  switch (Direction) {
  case USBC_PHY_FLIP_NORMAL:
    return "normal";
  case USBC_PHY_FLIP_FLIP:
    return "flip";
  default:
    return "unknown";
  }
}

static __inline const char *
UsbcPhySuperSpeedName (uint32_t Port)
{
  switch (Port) {
  case USBC_PHY_SS_OPEN:
    return "open";
  case USBC_PHY_SS_CLOSED:
    return "closed";
  default:
    return "other";
  }
}

static __inline const char *
UsbcPhyLockName (uint32_t Locked)
{
  return (Locked != 0) ? "locked" : "unlocked";
}
