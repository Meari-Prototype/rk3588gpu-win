// tcpci_calc.h：把端口控制器接口（TCPCI）的寄存器语义映射到 FUSB302 的纯函数——角色控制到 CC 开关与轮询方式、
// CC 状态与电源状态的生成、中断屏蔽的取值、PD 发送令牌序列的组装、接收 FIFO 的解析。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束：不引用 ntddk.h / wdf.h，也不引用 UcmTcpci 的头文件，内核（usbc/tcpci.c、usbc/alert.c）与主机单测
// （test/hosttest_usbc.c 的 DPA-TC-CONN-MAP 组）编同一份；全部 static __inline，只做判定与内存内的抄写，不做 I/O。
// TCPCI 一侧的取值按 WDK 的 UcmTcpciSpec.h 写成整数常量，usbc/tcpci.c 用 C_ASSERT 核对两者一致。
// FUSB302 的寄存器与位见 docs/external/fusb302/README.md；映射表见 docs/usbc-dp/typec/connector/design.md 的
// "FUSB302 与 TCPCI 映射"一节。
#pragma once

#include "usbc_calc.h"

// ---- FUSB302 的寄存器与位（PD 收发与角色控制用到的部分；检测用到的在 usbc_calc.h） ---------------------------------
#define USBC_FUSB_REG_CONTROL1    0x07u
#define USBC_FUSB_REG_CONTROL3    0x09u
#define USBC_FUSB_REG_STATUS0A    0x3Cu
#define USBC_FUSB_REG_STATUS1     0x41u
#define USBC_FUSB_REG_FIFOS       0x43u

#define USBC_FUSB_SWITCHES0_CC1_PD_EN   0x01u
#define USBC_FUSB_SWITCHES0_CC2_PD_EN   0x02u
#define USBC_FUSB_SWITCHES0_VCONN_CC1   0x10u
#define USBC_FUSB_SWITCHES0_VCONN_CC2   0x20u
#define USBC_FUSB_SWITCHES1_TXCC1_EN    0x01u
#define USBC_FUSB_SWITCHES1_TXCC2_EN    0x02u
#define USBC_FUSB_SWITCHES1_AUTO_GCRC   0x04u
#define USBC_FUSB_SWITCHES1_DATAROLE    0x10u
#define USBC_FUSB_SWITCHES1_SPECREV_SHIFT 5u
#define USBC_FUSB_SWITCHES1_POWERROLE   0x80u
#define USBC_FUSB_CONTROL0_TX_FLUSH     0x40u
#define USBC_FUSB_CONTROL0_HOST_CUR_MASK 0x0Cu
#define USBC_FUSB_CONTROL1_ENSOP1       0x01u
#define USBC_FUSB_CONTROL1_ENSOP2       0x02u
#define USBC_FUSB_CONTROL1_RX_FLUSH     0x04u
#define USBC_FUSB_CONTROL2_MODE_DRP     0x02u
#define USBC_FUSB_CONTROL2_MODE_UFP     0x04u
#define USBC_FUSB_CONTROL3_AUTO_RETRY   0x01u
#define USBC_FUSB_CONTROL3_SEND_HARDRESET 0x40u
#define USBC_FUSB_RESET_PD_RESET        0x02u
#define USBC_FUSB_MASK_COLLISION        0x02u
#define USBC_FUSB_MASK_ACTIVITY         0x40u
#define USBC_FUSB_MASK_VBUSOK           0x80u
#define USBC_FUSB_MASKA_HARDRESET       0x01u
#define USBC_FUSB_MASKA_TX_SUCCESS      0x04u
#define USBC_FUSB_MASKA_HARDSENT        0x08u
#define USBC_FUSB_MASKA_RETRYFAIL       0x10u
#define USBC_FUSB_MASKA_OCP_TEMP        0x80u
#define USBC_FUSB_MASKB_GCRCSENT        0x01u
#define USBC_FUSB_STATUS0_BC_LVL_MASK   0x03u
#define USBC_FUSB_STATUS0_ACTIVITY      0x40u
#define USBC_FUSB_STATUS0_VBUSOK        0x80u
#define USBC_FUSB_STATUS1_RX_FULL       0x10u
#define USBC_FUSB_STATUS1_RX_EMPTY      0x20u

// 发送 FIFO 的令牌。
#define USBC_FUSB_TKN_SYNC1    0x12u
#define USBC_FUSB_TKN_SYNC2    0x13u
#define USBC_FUSB_TKN_SYNC3    0x1Bu
#define USBC_FUSB_TKN_RST1     0x15u
#define USBC_FUSB_TKN_RST2     0x16u
#define USBC_FUSB_TKN_PACKSYM  0x80u
#define USBC_FUSB_TKN_JAMCRC   0xFFu
#define USBC_FUSB_TKN_EOP      0x14u
#define USBC_FUSB_TKN_TXOFF    0xFEu
#define USBC_FUSB_TKN_TXON     0xA1u

// ---- TCPCI 一侧的取值（UcmTcpciSpec.h） -----------------------------------------------------------------------------
// ROLE_CONTROL 每根 CC 的两位。
#define USBC_TCPC_CC_RA    0u
#define USBC_TCPC_CC_RP    1u
#define USBC_TCPC_CC_RD    2u
#define USBC_TCPC_CC_OPEN  3u
// ROLE_CONTROL 的 Rp 值。
#define USBC_TCPC_RP_DEFAULT  0u
#define USBC_TCPC_RP_1500MA   1u
#define USBC_TCPC_RP_3000MA   2u
// CC_STATUS 每根 CC 的两位：本端出 Rp 时为开路、Ra、Rd；本端出 Rd 时为开路、缺省、1.5 A、3.0 A。
#define USBC_TCPC_STATE_OPEN    0u
#define USBC_TCPC_STATE_SRC_RA  1u
#define USBC_TCPC_STATE_SRC_RD  2u
// TRANSMIT 的消息类型。
#define USBC_TCPC_TX_SOP         0u
#define USBC_TCPC_TX_SOP_PRIME   1u
#define USBC_TCPC_TX_SOP_DPRIME  2u
#define USBC_TCPC_TX_SOP_DBG_PRIME  3u
#define USBC_TCPC_TX_SOP_DBG_DPRIME 4u
#define USBC_TCPC_TX_HARD_RESET  5u
#define USBC_TCPC_TX_CABLE_RESET 6u
#define USBC_TCPC_TX_BIST        7u
// 发送结果计数的起始序列类别。两种调试序列与 BIST 载波模式不发送，归为无效。
#define USBC_TCPC_TX_CLASS_SOP          0u  // SOP
#define USBC_TCPC_TX_CLASS_SOP_PRIME    1u  // SOP'
#define USBC_TCPC_TX_CLASS_SOP_DPRIME   2u  // SOP''
#define USBC_TCPC_TX_CLASS_HARD_RESET   3u  // 硬复位
#define USBC_TCPC_TX_CLASS_CABLE_RESET  4u  // 线缆复位
#define USBC_TCPC_TX_CLASS_COUNT        5u
#define USBC_TCPC_TX_CLASS_INVALID      0xFFu
// 发送结果。
#define USBC_TCPC_TX_RESULT_SUCCESS    1u
#define USBC_TCPC_TX_RESULT_FAILED     2u
#define USBC_TCPC_TX_RESULT_DISCARDED  3u

// 起始序列的类型换成计数用的类别；不发送的类型（两种调试序列、BIST 载波模式与未定义的取值）返回
// USBC_TCPC_TX_CLASS_INVALID。
static __inline uint32_t
UsbcTcpcTxClass (uint32_t TransmitType)
{
  switch (TransmitType) {
  case USBC_TCPC_TX_SOP:
    return USBC_TCPC_TX_CLASS_SOP;
  case USBC_TCPC_TX_SOP_PRIME:
    return USBC_TCPC_TX_CLASS_SOP_PRIME;
  case USBC_TCPC_TX_SOP_DPRIME:
    return USBC_TCPC_TX_CLASS_SOP_DPRIME;
  case USBC_TCPC_TX_HARD_RESET:
    return USBC_TCPC_TX_CLASS_HARD_RESET;
  case USBC_TCPC_TX_CABLE_RESET:
    return USBC_TCPC_TX_CLASS_CABLE_RESET;
  default:
    return USBC_TCPC_TX_CLASS_INVALID;
  }
}

// 起始序列类别的英文名，写日志与轨迹用（程序输出用英文）。无效类别返回空串。
static __inline const char *
UsbcTcpcTxClassName (uint32_t TxClass)
{
  switch (TxClass) {
  case USBC_TCPC_TX_CLASS_SOP:
    return "sop";
  case USBC_TCPC_TX_CLASS_SOP_PRIME:
    return "sop-prime";
  case USBC_TCPC_TX_CLASS_SOP_DPRIME:
    return "sop-double-prime";
  case USBC_TCPC_TX_CLASS_HARD_RESET:
    return "hard-reset";
  case USBC_TCPC_TX_CLASS_CABLE_RESET:
    return "cable-reset";
  default:
    return "";
  }
}

// 把一次发送结果计进 Success 或 Failed 数组（各 USBC_TCPC_TX_CLASS_COUNT 项）。返回 1 表示计入了，
// 0 表示类别无效或结果不是成功/失败（丢弃只计总数）。
static __inline int
UsbcTcpcTxCount (uint32_t *Success, uint32_t *Failed, uint32_t TxClass, uint32_t Result)
{
  if (TxClass >= USBC_TCPC_TX_CLASS_COUNT) {
    return 0;
  }
  if (Result == USBC_TCPC_TX_RESULT_SUCCESS) {
    Success[TxClass]++;
    return 1;
  }
  if (Result == USBC_TCPC_TX_RESULT_FAILED) {
    Failed[TxClass]++;
    return 1;
  }
  return 0;
}

// 同一 (起始序列, 消息类型) 的失败只写第一次日志：Bitmap 每类一个 32 位字，位为消息类型（0～31）。
// 返回 1 表示第一次（已置位），0 表示之前写过。
static __inline int
UsbcTcpcMarkOnce (uint32_t *Bitmap, uint32_t Bit)
{
  uint32_t mask = (uint32_t)1u << (Bit & 31u);

  if ((Bitmap[0] & mask) != 0) {
    return 0;
  }
  Bitmap[0] |= mask;
  return 1;
}
// RX_BUF_FRAME_TYPE。
#define USBC_TCPC_RX_SOP         0u
#define USBC_TCPC_RX_SOP_PRIME   1u
#define USBC_TCPC_RX_SOP_DPRIME  2u
#define USBC_TCPC_RX_SOP_DBG_PRIME  3u
#define USBC_TCPC_RX_SOP_DBG_DPRIME 4u
#define USBC_TCPC_RX_INVALID     0xFFu
// RECEIVE_DETECT 的位。
#define USBC_TCPC_RXDET_SOP         0x01u
#define USBC_TCPC_RXDET_SOP_PRIME   0x02u
#define USBC_TCPC_RXDET_SOP_DPRIME  0x04u
#define USBC_TCPC_RXDET_HARD_RESET  0x20u

// 写 RECEIVE_DETECT 对 PD 投递与发送缓存的影响。TCPCI 4.8.2：全部位写 0 即关闭 USB PD 消息投递；
// 规范没有要求这时保留 TRANSMIT_BUFFER。FUSB302 的映射把全部关闭与检测到断开后的关闭走同一份实现：
// 清接收 FIFO，同时清发送 FIFO 与本驱动缓存的待发送消息。只打开硬复位检测（没有 SOP）时，发送缓存保留，
// 但已发出的 SOP 消息等不到 GoodCRC，未决结果清掉；打开 SOP 时写发送 FIFO 的 flush，缓存不清。
typedef struct _USBC_TCPC_RX_EFFECT {
  uint32_t DeliveryOff;   // 1 = 全部位为 0，走统一的关闭实现
  uint32_t TxFlush;       // 1 = CONTROL0 写 TX_FLUSH
  uint32_t TxValid;       // 这次写入之后的 TxValid
  uint32_t TxPending;     // 这次写入之后的 TxPending
} USBC_TCPC_RX_EFFECT;

static __inline USBC_TCPC_RX_EFFECT
UsbcTcpcReceiveDetectEffect (uint32_t ReceiveDetect, uint32_t TxValid, uint32_t TxPending)
{
  USBC_TCPC_RX_EFFECT effect;

  effect.DeliveryOff = (ReceiveDetect == 0) ? 1u : 0u;
  effect.TxFlush = (effect.DeliveryOff != 0 || (ReceiveDetect & USBC_TCPC_RXDET_SOP) != 0) ? 1u : 0u;
  effect.TxValid = (effect.DeliveryOff != 0) ? 0u : (TxValid != 0 ? 1u : 0u);
  effect.TxPending = (effect.DeliveryOff != 0 || (ReceiveDetect & USBC_TCPC_RXDET_SOP) == 0) ? 0u :
                     (TxPending != 0 ? 1u : 0u);
  return effect;
}
// POWER_STATUS 的位。
#define USBC_TCPC_PWR_SINKING_VBUS    0x01u
#define USBC_TCPC_PWR_VCONN_PRESENT   0x02u
#define USBC_TCPC_PWR_VBUS_PRESENT    0x04u
#define USBC_TCPC_PWR_VBUS_DETECT_EN  0x08u
#define USBC_TCPC_PWR_SOURCING_VBUS   0x10u
// FAULT_STATUS 的位。
#define USBC_TCPC_FAULT_VCONN_OVERCURRENT 0x02u

// ---- ROLE_CONTROL 的字段 --------------------------------------------------------------------------------------------
static __inline uint32_t UsbcTcpcRoleCc1 (uint32_t Role) { return Role & 0x3u; }
static __inline uint32_t UsbcTcpcRoleCc2 (uint32_t Role) { return (Role >> 2) & 0x3u; }
static __inline uint32_t UsbcTcpcRoleRp (uint32_t Role)  { return (Role >> 4) & 0x3u; }
static __inline uint32_t UsbcTcpcRoleDrp (uint32_t Role) { return (Role >> 6) & 0x1u; }

// Rp 值换成 CONTROL0.HOST_CUR 的两位（已移到 bit3:2）：缺省 01、1.5 A 10、3.0 A 11。未定义的取值 3 按缺省处理。
static __inline uint8_t
UsbcTcpcHostCur (uint32_t RpValue)
{
  switch (RpValue) {
  case USBC_TCPC_RP_1500MA:
    return 0x08u;
  case USBC_TCPC_RP_3000MA:
    return 0x0Cu;
  default:
    return 0x04u;
  }
}

// 作为供电端判别对端的两个阈值（MDAC 计数），随 Rp 档变化：缺省 38、4；1.5 A 38、9；3.0 A 61、18。
static __inline uint32_t
UsbcTcpcRdMdac (uint32_t RpValue)
{
  return (RpValue == USBC_TCPC_RP_3000MA) ? 61u : 38u;
}

static __inline uint32_t
UsbcTcpcRaMdac (uint32_t RpValue)
{
  switch (RpValue) {
  case USBC_TCPC_RP_1500MA:
    return 9u;
  case USBC_TCPC_RP_3000MA:
    return 18u;
  default:
    return 4u;
  }
}

// 没有对端时用哪种硬件轮询找对端，返回 CONTROL2.MODE 的取值（不含 TOGGLE 位）；0 表示不轮询。
// DRP 位为 1：双角色轮询。DRP 位为 0：两根 CC 都出 Rp 时仅出 Rp 轮询，都出 Rd 时仅出 Rd 轮询；
// 其余组合（开路、Ra、两根不同）没有可用的硬件轮询，CC 按取值固定。
static __inline uint8_t
UsbcTcpcToggleMode (uint32_t Role)
{
  uint32_t cc1 = UsbcTcpcRoleCc1(Role);
  uint32_t cc2 = UsbcTcpcRoleCc2(Role);

  if (UsbcTcpcRoleDrp(Role) != 0) {
    return USBC_FUSB_CONTROL2_MODE_DRP;
  }
  if (cc1 == USBC_TCPC_CC_RP && cc2 == USBC_TCPC_CC_RP) {
    return USBC_FUSB_CONTROL2_MODE_DFP;
  }
  if (cc1 == USBC_TCPC_CC_RD && cc2 == USBC_TCPC_CC_RD) {
    return USBC_FUSB_CONTROL2_MODE_UFP;
  }
  return 0;
}

// 有对端时 SWITCHES0 的取值。PresentRp 为 1 表示本端是供电端：仅在通信用的那根 CC 上出 Rp（另一根留给
// VCONN），比较器接通信用的 CC；为 0 表示本端是受电端：两根 CC 都出 Rd，比较器接通信用的 CC。
// Vconn 为 1 时把 VCONN 接到不用于通信的那根 CC。ActiveCc 取 USBC_CC_CC1 或 USBC_CC_CC2。
static __inline uint8_t
UsbcTcpcAttachedSwitches0 (uint32_t PresentRp, uint32_t ActiveCc, uint32_t Vconn)
{
  uint8_t value = 0;

  if (ActiveCc != USBC_CC_CC1 && ActiveCc != USBC_CC_CC2) {
    return 0;
  }
  if (PresentRp != 0) {
    value |= (ActiveCc == USBC_CC_CC1) ? USBC_FUSB_SWITCHES0_CC1_PU_EN : USBC_FUSB_SWITCHES0_CC2_PU_EN;
  } else {
    value |= (uint8_t)(USBC_FUSB_SWITCHES0_CC1_PD_EN | USBC_FUSB_SWITCHES0_CC2_PD_EN);
  }
  value |= (ActiveCc == USBC_CC_CC1) ? USBC_FUSB_SWITCHES0_MEAS_CC1 : USBC_FUSB_SWITCHES0_MEAS_CC2;
  if (Vconn != 0) {
    value |= (ActiveCc == USBC_CC_CC1) ? USBC_FUSB_SWITCHES0_VCONN_CC2 : USBC_FUSB_SWITCHES0_VCONN_CC1;
  }
  return value;
}

// 没有对端、也不轮询时 SWITCHES0 的取值：每根 CC 按 ROLE_CONTROL 的取值固定，Rp 出上拉，Rd 出下拉，
// 开路与 Ra（FUSB302 不能出 Ra）都不接。比较器不接。
static __inline uint8_t
UsbcTcpcIdleSwitches0 (uint32_t Role)
{
  uint32_t cc1 = UsbcTcpcRoleCc1(Role);
  uint32_t cc2 = UsbcTcpcRoleCc2(Role);
  uint8_t value = 0;

  if (cc1 == USBC_TCPC_CC_RP) {
    value |= USBC_FUSB_SWITCHES0_CC1_PU_EN;
  } else if (cc1 == USBC_TCPC_CC_RD) {
    value |= USBC_FUSB_SWITCHES0_CC1_PD_EN;
  }
  if (cc2 == USBC_TCPC_CC_RP) {
    value |= USBC_FUSB_SWITCHES0_CC2_PU_EN;
  } else if (cc2 == USBC_TCPC_CC_RD) {
    value |= USBC_FUSB_SWITCHES0_CC2_PD_EN;
  }
  return value;
}

// 受电端测一根 CC 时 SWITCHES0 的值：两根都出 Rd，比较器接被测的 CC。
static __inline uint8_t
UsbcTcpcSinkSwitches0 (uint32_t MeasureCc)
{
  uint8_t value = (uint8_t)(USBC_FUSB_SWITCHES0_CC1_PD_EN | USBC_FUSB_SWITCHES0_CC2_PD_EN);

  if (MeasureCc == USBC_CC_CC1) {
    value |= USBC_FUSB_SWITCHES0_MEAS_CC1;
  } else if (MeasureCc == USBC_CC_CC2) {
    value |= USBC_FUSB_SWITCHES0_MEAS_CC2;
  }
  return value;
}

// 有对端期间测一根 CC 时 SWITCHES0 的值：在"这根 CC 出 Rp 并接比较器"之上保留当前的 VCONN 位。
// AttachedSwitches0 是有对端时正在生效的值（由 UsbcTcpcAttachedSwitches0 给出）。重测时若清掉 VCONN 位，
// 靠 VCONN 供电的有源线缆会掉电，对端因此退出 DP 交替模式。只在发现对端（TOGDONE）时允许不带 VCONN：
// 那时还在轮询，VCONN 本来就是关的。
static __inline uint8_t
UsbcTcpcMeasureSourceSwitches0 (uint32_t MeasureCc, uint32_t AttachedSwitches0)
{
  return (uint8_t)(UsbcCcSourceSwitches0(MeasureCc) |
                   ((uint32_t)AttachedSwitches0 & (USBC_FUSB_SWITCHES0_VCONN_CC1 | USBC_FUSB_SWITCHES0_VCONN_CC2)));
}

// SWITCHES1：GoodCRC 消息头的角色位取 MESSAGE_HEADER_INFO（bit0 电源角色、bit2:1 PD 版本、bit3 数据角色），
// AUTO_GCRC 在打开 SOP 接收时置 1，BMC 的发送接在通信用的 CC 上；没有对端时两根都不接。
static __inline uint8_t
UsbcTcpcSwitches1 (uint32_t MessageHeaderInfo, uint32_t ReceiveDetect, uint32_t Attached, uint32_t ActiveCc)
{
  uint8_t value = 0;

  if ((MessageHeaderInfo & 0x01u) != 0) {
    value |= USBC_FUSB_SWITCHES1_POWERROLE;
  }
  value |= (uint8_t)(((MessageHeaderInfo >> 1) & 0x3u) << USBC_FUSB_SWITCHES1_SPECREV_SHIFT);
  if ((MessageHeaderInfo & 0x08u) != 0) {
    value |= USBC_FUSB_SWITCHES1_DATAROLE;
  }
  if ((ReceiveDetect & USBC_TCPC_RXDET_SOP) != 0) {
    value |= USBC_FUSB_SWITCHES1_AUTO_GCRC;
  }
  if (Attached != 0) {
    if (ActiveCc == USBC_CC_CC1) {
      value |= USBC_FUSB_SWITCHES1_TXCC1_EN;
    } else if (ActiveCc == USBC_CC_CC2) {
      value |= USBC_FUSB_SWITCHES1_TXCC2_EN;
    }
  }
  return value;
}

// CONTROL1：SOP'、SOP'' 的接收开关。RX_FLUSH 由调用方在关闭接收时另写。
static __inline uint8_t
UsbcTcpcControl1 (uint32_t ReceiveDetect)
{
  uint8_t value = 0;

  if ((ReceiveDetect & USBC_TCPC_RXDET_SOP_PRIME) != 0) {
    value |= USBC_FUSB_CONTROL1_ENSOP1;
  }
  if ((ReceiveDetect & USBC_TCPC_RXDET_SOP_DPRIME) != 0) {
    value |= USBC_FUSB_CONTROL1_ENSOP2;
  }
  return value;
}

// CONTROL3：重发次数 0～3 写进 N_RETRIES（bit2:1），不为 0 时置 AUTO_RETRY。自动硬复位与自动软复位不用。
static __inline uint8_t
UsbcTcpcControl3 (uint32_t RetryCounter)
{
  uint32_t retries = RetryCounter & 0x3u;

  return (uint8_t)((retries << 1) | ((retries != 0) ? USBC_FUSB_CONTROL3_AUTO_RETRY : 0u));
}

// ---- 中断屏蔽 -------------------------------------------------------------------------------------------------------
typedef struct _USBC_TCPC_MASKS {
  uint8_t Mask;    // 0x0A
  uint8_t MaskA;   // 0x0E
  uint8_t MaskB;   // 0x0F
} USBC_TCPC_MASKS;

// 三个屏蔽寄存器的取值（1 = 屏蔽）。
//   轮询中：仅等 TOGDONE，比较器与 BC_LVL 的变化不看（轮询本身会改 CC 上的电平）。
//   有对端、本端出 Rp：COMP_CHNG 用来发现拔出。有对端、本端出 Rd：BC_LVL 的变化用来发现 Rp 档变化与拔出。
//   打开 SOP 接收：硬复位、发送成功、重发用尽、硬复位发完、已回复 GoodCRC 与冲突六个中断。
//   VBUS 检测打开：VBUSOK。VCONN 过流或过温（OCP_TEMP）一直打开。
//   角色改变后因 ACTIVITY 不能测量、等待重测：打开 ACTIVITY；它在 CC 活动停止时再产生一次中断。
static __inline USBC_TCPC_MASKS
UsbcTcpcMasks (uint32_t Toggling, uint32_t Attached, uint32_t PresentRp, uint32_t ReceiveDetect,
               uint32_t VbusDetect, uint32_t RecheckPending)
{
  USBC_TCPC_MASKS masks;
  uint8_t open = 0;
  uint8_t openA = USBC_FUSB_MASKA_OCP_TEMP;
  uint8_t openB = 0;

  if (Toggling != 0) {
    openA |= USBC_FUSB_MASKA_TOGDONE;
  } else if (Attached != 0) {
    open |= (PresentRp != 0) ? USBC_FUSB_MASK_COMP_CHNG : USBC_FUSB_MASK_BC_LVL;
  }
  if (RecheckPending != 0) {
    open |= USBC_FUSB_MASK_ACTIVITY;
  }
  if ((ReceiveDetect & USBC_TCPC_RXDET_SOP) != 0) {
    open |= USBC_FUSB_MASK_COLLISION;
    openA |= (uint8_t)(USBC_FUSB_MASKA_HARDRESET | USBC_FUSB_MASKA_TX_SUCCESS |
                       USBC_FUSB_MASKA_HARDSENT | USBC_FUSB_MASKA_RETRYFAIL);
    openB |= USBC_FUSB_MASKB_GCRCSENT;
  }
  if (VbusDetect != 0) {
    open |= USBC_FUSB_MASK_VBUSOK;
  }
  masks.Mask = (uint8_t)~open;
  masks.MaskA = (uint8_t)~openA;
  masks.MaskB = (uint8_t)~openB;
  return masks;
}

// 中断寄存器里"已打开"的位：读到的值与当前屏蔽值的反码取交（1 表示屏蔽）。屏蔽的位仍会在中断寄存器里置位，
// 不属于驱动要处理的位，也不计进 USBC_STATE.CcUnhandled。
static __inline uint32_t
UsbcTcpcOpenBits (uint32_t Value, uint32_t Mask)
{
  return Value & ((uint32_t)0xFFu & ~Mask);
}

// 驱动不打开、也不处理的位：INTERRUPTA 的 bit1、bit5（软复位相关的两位）与 INTERRUPT 的 bit2、bit3、bit4
// （CRC_CHK、ALERT、WAKE）。ACTIVITY 在等待角色重测时打开，告警处理用它触发重测，不属于未处理。
// 只在这些位"已打开"时才算一次未处理。
#define USBC_TCPC_UNHANDLED_A_BITS  0x22u
#define USBC_TCPC_UNHANDLED_BITS    0x1Cu

static __inline uint32_t
UsbcTcpcUnhandledOpenBits (uint32_t InterruptA, uint32_t Interrupt, const USBC_TCPC_MASKS *Masks)
{
  return ((UsbcTcpcOpenBits(InterruptA, Masks->MaskA) & USBC_TCPC_UNHANDLED_A_BITS) |
          (UsbcTcpcOpenBits(Interrupt, Masks->Mask) & USBC_TCPC_UNHANDLED_BITS));
}

// ---- 回到轮询 -------------------------------------------------------------------------------------------------------
// 没有对端时（系统重新开始找对端、发现对端后复核不通过）芯片的寄存器与开机空闲相同。开发板实测的开机空闲：
// SWITCHES1 0x00、MEASURE 0x31、CONTROL2 0x03、CONTROL3 0x06、MASK 0x7F、MASKA 0x3F、MASKB 0xFF。
//   SWITCHES1 写 0：没有对端时不收发 PD，BMC 发送不接、AUTO_GCRC 关。GoodCRC 用的角色位（MESSAGE_HEADER_INFO）
//     只在 AUTO_GCRC 打开时有用，接上之后由写 RECEIVE_DETECT、MESSAGE_HEADER_INFO 与有对端的开关设置重写。
//   MEASURE、CONTROL3 写复位值：接上时留下的 Rd 判别阈值与最后一次发送的重发设置不带进下一次轮询。
#define USBC_FUSB_SWITCHES1_IDLE  0x00u
#define USBC_FUSB_MEASURE_RESET   0x31u  // 0x04 的复位值 0011_0001（FUSB302B 手册 Table 20）
#define USBC_FUSB_CONTROL3_RESET  0x06u  // 0x09 的复位值 0000_0110（FUSB302B 手册 Table 25）

// 一次寄存器写入。
typedef struct _USBC_FUSB_WRITE {
  uint8_t Reg;
  uint8_t Value;
} USBC_FUSB_WRITE;

// 回到轮询（或按 ROLE_CONTROL 把 CC 固定）时依次写的寄存器，返回条数（不超过 USBC_TCPC_IDLE_WRITES_MAX）。
// 调用方先关 PD 投递（RECEIVE_DETECT 已为 0），屏蔽值按"没有对端、RECEIVE_DETECT 为 0"算。
// 次序照 Linux 的 fusb302_set_toggling：先写 CONTROL2.MODE 并清 TOGGLE 停轮询（TOGGLE 由 1 写回 1 不会重新
// 开始），再写开关、阈值、重发设置与三个屏蔽寄存器，最后写 CONTROL2 = MODE | TOGGLE 开始轮询。最后一条之前
// 调用方读清三个中断寄存器（FUSB302B 手册第 7 页："read the interrupt register to clear them prior to setting
// the TOGGLE bit"）。没有可用的硬件轮询（ToggleMode 为 0）时 SWITCHES0 按 ROLE_CONTROL 固定，没有最后一条。
#define USBC_TCPC_IDLE_WRITES_MAX  9u

static __inline uint32_t
UsbcTcpcIdleWrites (uint32_t Role, uint32_t VbusDetect, USBC_FUSB_WRITE *Out)
{
  uint8_t mode = UsbcTcpcToggleMode(Role);
  USBC_TCPC_MASKS masks = UsbcTcpcMasks((mode != 0) ? 1u : 0u, 0, 0, 0, VbusDetect, 0);
  uint32_t count = 0;

  Out[count].Reg = USBC_FUSB_REG_CONTROL2;
  Out[count++].Value = mode;
  Out[count].Reg = USBC_FUSB_REG_SWITCHES0;
  Out[count++].Value = (mode != 0) ? 0u : UsbcTcpcIdleSwitches0(Role);
  Out[count].Reg = USBC_FUSB_REG_SWITCHES1;
  Out[count++].Value = USBC_FUSB_SWITCHES1_IDLE;
  Out[count].Reg = USBC_FUSB_REG_MEASURE;
  Out[count++].Value = USBC_FUSB_MEASURE_RESET;
  Out[count].Reg = USBC_FUSB_REG_CONTROL3;
  Out[count++].Value = USBC_FUSB_CONTROL3_RESET;
  Out[count].Reg = USBC_FUSB_REG_MASK;
  Out[count++].Value = masks.Mask;
  Out[count].Reg = USBC_FUSB_REG_MASKA;
  Out[count++].Value = masks.MaskA;
  Out[count].Reg = USBC_FUSB_REG_MASKB;
  Out[count++].Value = masks.MaskB;
  if (mode != 0) {
    Out[count].Reg = USBC_FUSB_REG_CONTROL2;
    Out[count++].Value = (uint8_t)(mode | USBC_FUSB_CONTROL2_TOGGLE);
  }
  return count;
}

// 这一条写入是否开始轮询（写 CONTROL2 且 TOGGLE 为 1）：调用方在它之前读清中断寄存器。
static __inline int
UsbcTcpcWriteStartsToggle (const USBC_FUSB_WRITE *Write)
{
  return (Write->Reg == USBC_FUSB_REG_CONTROL2 && (Write->Value & USBC_FUSB_CONTROL2_TOGGLE) != 0) ? 1 : 0;
}

// 开始轮询之前读清中断寄存器时留下的位：VBUSOK 的变化与 VCONN 过流或过温（OCP_TEMP）与这一次找对端无关，
// 系统仍要知道，交给下一次告警处理；其余位属于刚结束的连接（PD 的收发、CC 的比较器与 BC_LVL）或上一轮轮询
// （TOGDONE），丢掉。
#define USBC_TCPC_HOLD_A_BITS  USBC_FUSB_MASKA_OCP_TEMP
#define USBC_TCPC_HOLD_BITS    USBC_FUSB_MASK_VBUSOK

// 从读清的三个中断寄存器里取出要留下的位。INTERRUPTB 没有要留下的位，参数保留三个读数的完整输入。
static __inline void
UsbcTcpcSplitHeldInterrupts (uint32_t InterruptA, uint32_t InterruptB, uint32_t Interrupt,
                             uint32_t *HeldA, uint32_t *Held)
{
  (void)InterruptB;
  *HeldA = InterruptA & USBC_TCPC_HOLD_A_BITS;
  *Held = Interrupt & USBC_TCPC_HOLD_BITS;
}

// ---- 断开 -----------------------------------------------------------------------------------------------------------
// CC_STATUS 里是否有对端：本端出 Rp 时至少一根为 Rd，或两根都是 Ra（音频附件）；本端出 Rd 时至少一根不是开路。
// Looking4Connection 为 1 时还在找对端，先按没有处理。定义放在断开判定之前：后者要用它比较前后两个取值。
static __inline uint32_t
UsbcTcpcCcStatusAttached (uint32_t CcStatus)
{
  uint32_t cc1 = CcStatus & 0x3u;
  uint32_t cc2 = (CcStatus >> 2) & 0x3u;

  if ((CcStatus & 0x20u) != 0) {
    return 0;
  }
  if ((CcStatus & 0x10u) != 0) {
    return (cc1 != USBC_TCPC_STATE_OPEN || cc2 != USBC_TCPC_STATE_OPEN) ? 1u : 0u;
  }
  if (cc1 == USBC_TCPC_STATE_SRC_RD || cc2 == USBC_TCPC_STATE_SRC_RD) {
    return 1u;
  }
  return (cc1 == USBC_TCPC_STATE_SRC_RA && cc2 == USBC_TCPC_STATE_SRC_RA) ? 1u : 0u;
}

// 一次检测或一个硬件请求之后要做的断开处理，返回下面各位的位或：
//   GONE    有对端期间 CC 上看到对端离开（CC_STATUS 由"有对端"变为"没有"，且不是因为开始找对端）。
//   PD_OFF  关 PD 投递：本端出 Rp（CC_STATUS.ConnectResult 为 0）时通信用的 CC 变为 SRC.Open 即为断开，TCPC
//           自己关 PD 投递（TCPCI 4.4.13、Table 4-36）；RECEIVE_DETECT 已为 0 时不再做。本端出 Rd 时的断开条件
//           是 VBUS 的受电断开检测或 10 ms 的 SNK.Open，本板都没有，由回到轮询时关。
//   ALT     系统重新开始找对端、清掉了"有对端"：清连接与 DP 的状态（UsbcAltDetach）。
//   COUNT   DetachCount 加 1。每次接上之后只计一次：GONE 与 ALT 属于同一次断开（开发板实测一次拔出依次是
//           cc 0x09 → 0x01、ROLE_CONTROL 0x6A 使 cc 0x01 → 0x20、Look4Connection），Counted 记"本次已计"，
//           下一次接上时清掉。
// CcBefore、CcAfter 是这一步前后的 CC_STATUS；WasAttached、Attached 是前后的"有对端"（USBC_TCPC.Attached）；
// ReceiveDetect 是这一步之后的 RECEIVE_DETECT；Counted 是"本次接上之后已计过断开"。
#define USBC_DETACH_GONE    0x01u
#define USBC_DETACH_PD_OFF  0x02u
#define USBC_DETACH_ALT     0x04u
#define USBC_DETACH_COUNT   0x08u

static __inline uint32_t
UsbcTcpcDetachActions (uint32_t CcBefore, uint32_t CcAfter, uint32_t WasAttached, uint32_t Attached,
                       uint32_t ReceiveDetect, uint32_t Counted)
{
  uint32_t actions = 0;

  if (UsbcTcpcCcStatusAttached(CcBefore) != 0 && UsbcTcpcCcStatusAttached(CcAfter) == 0 &&
      (CcAfter & 0x20u) == 0) {
    actions |= USBC_DETACH_GONE;
    if ((CcBefore & 0x10u) == 0 && ReceiveDetect != 0) {
      actions |= USBC_DETACH_PD_OFF;
    }
  }
  if (WasAttached != 0 && Attached == 0) {
    actions |= USBC_DETACH_ALT;
  }
  if ((actions & (USBC_DETACH_GONE | USBC_DETACH_ALT)) != 0 && Counted == 0) {
    actions |= USBC_DETACH_COUNT;
  }
  return actions;
}

// POWER_CONTROL 里本板没有、置位时按成功完成并写一次警告的位：bit2 强制放电、bit3 泄放放电、
// bit4 断开时自动放电。bit5（关闭电压报警）与 bit6（关闭电压监测）是芯片的缺省取值，不警告：
// bit6 为 1 表示关闭 VBUS 电压监测，本板没有电压监测；bit5 为 1 表示关闭电压报警。
#define USBC_TCPC_POWER_UNSUPPORTED_BITS  0x1Cu

static __inline uint32_t
UsbcTcpcPowerControlUnsupported (uint32_t Value)
{
  return Value & USBC_TCPC_POWER_UNSUPPORTED_BITS;
}

// 一个不支持的放电位对应的英文名；不是这三位时返回空串。程序输出用英文。
static __inline const char *
UsbcTcpcPowerControlBitName (uint32_t Bit)
{
  switch (Bit) {
  case 0x04u:
    return "force discharge";
  case 0x08u:
    return "bleed discharge";
  case 0x10u:
    return "auto discharge disconnect";
  default:
    return "";
  }
}

// ---- 状态寄存器的生成 -----------------------------------------------------------------------------------------------
// 本端出 Rp 时一根 CC 的状态：先按 Rd 阈值比较，COMP 为 1 是开路；否则按 Ra 阈值比较，COMP 为 1 是 Rd，为 0 是 Ra。
static __inline uint32_t
UsbcTcpcSourceCcState (uint32_t CompAtRdThreshold, uint32_t CompAtRaThreshold)
{
  if (CompAtRdThreshold != 0) {
    return USBC_TCPC_STATE_OPEN;
  }
  return (CompAtRaThreshold != 0) ? USBC_TCPC_STATE_SRC_RD : USBC_TCPC_STATE_SRC_RA;
}

// CC_STATUS：bit1:0 CC1、bit3:2 CC2、bit4 ConnectResult（1 = 本端出 Rd）、bit5 Looking4Connection。
static __inline uint8_t
UsbcTcpcCcStatus (uint32_t Cc1State, uint32_t Cc2State, uint32_t PresentRd, uint32_t Looking)
{
  return (uint8_t)((Cc1State & 0x3u) | ((Cc2State & 0x3u) << 2) |
                   ((PresentRd != 0) ? 0x10u : 0u) | ((Looking != 0) ? 0x20u : 0u));
}

// 有对端期间角色或 Rp 档改变之后的 CC_STATUS。Activity 为 1 时不能测量：两根 CC 沿用上一次有效值，
// 只更新 ConnectResult，并把 RecheckPending 置 1；这次合成值不是测量结果，不能按开路判拔出。
// Activity 为 0 时采用 MeasuredState。BasePresentRd 是沿用下来的 CC 两位编码所属的电源角色：
// 电源角色已经反转时，旧编码对未测的一根无效，先清成开路，只写这次测得的通信 CC。
static __inline uint8_t
UsbcTcpcRefreshCcStatus (uint32_t Before, uint32_t ActiveCc, uint32_t PresentRp, uint32_t BasePresentRd,
                         uint32_t Activity, uint32_t MeasuredState, uint32_t *RecheckPending)
{
  uint32_t presentRd = (PresentRp != 0) ? 0u : 1u;
  uint32_t cc1 = Before & 0x3u;
  uint32_t cc2 = (Before >> 2) & 0x3u;

  if (Activity != 0) {
    *RecheckPending = 1u;
    return UsbcTcpcCcStatus(cc1, cc2, presentRd, 0);
  }
  *RecheckPending = 0u;
  if ((BasePresentRd != 0) != (presentRd != 0)) {
    cc1 = USBC_TCPC_STATE_OPEN;
    cc2 = USBC_TCPC_STATE_OPEN;
  }
  if (ActiveCc == USBC_CC_CC1) {
    cc1 = MeasuredState;
  } else {
    cc2 = MeasuredState;
  }
  return UsbcTcpcCcStatus(cc1, cc2, presentRd, 0);
}

// POWER_STATUS。VBUS 是否有电取 STATUS0.VBUSOK；其余几位是本驱动记录的状态。
static __inline uint8_t
UsbcTcpcPowerStatus (uint32_t Status0, uint32_t VbusDetect, uint32_t SourcingVbus, uint32_t SinkingVbus,
                     uint32_t Vconn)
{
  uint8_t value = 0;

  if (SinkingVbus != 0) {
    value |= USBC_TCPC_PWR_SINKING_VBUS;
  }
  if (Vconn != 0) {
    value |= USBC_TCPC_PWR_VCONN_PRESENT;
  }
  if ((Status0 & USBC_FUSB_STATUS0_VBUSOK) != 0) {
    value |= USBC_TCPC_PWR_VBUS_PRESENT;
  }
  if (VbusDetect != 0) {
    value |= USBC_TCPC_PWR_VBUS_DETECT_EN;
  }
  if (SourcingVbus != 0) {
    value |= USBC_TCPC_PWR_SOURCING_VBUS;
  }
  return value;
}

// 能不能开 5V：VBUS 上已有电压（对端在供电或残余电压）时不能开。返回 1 表示可以开。
static __inline uint32_t
UsbcVbusMaySource (uint32_t Status0)
{
  return ((Status0 & USBC_FUSB_STATUS0_VBUSOK) != 0) ? 0u : 1u;
}

// ---- PD 发送 --------------------------------------------------------------------------------------------------------
// 发送 FIFO 一次写入的最大字节数：4 个起始令牌、1 个 PACKSYM、2 字节消息头、28 字节数据对象、JAMCRC、EOP、
// TXOFF、TXON。
#define USBC_TCPC_TX_FIFO_MAX  39u
#define USBC_TCPC_TX_DATA_MAX  28u

// 消息头里的数据对象个数（bit14:12）与消息类型（bit4:0）。Header 按线上的顺序，低字节在前。
static __inline uint32_t
UsbcPdHeaderObjects (const uint8_t *Header)
{
  return (uint32_t)((Header[1] >> 4) & 0x7u);
}

// 待发送消息的字节数（消息头 2 字节加数据对象）。以消息头里的数据对象个数为准；TRANSMIT_BYTE_COUNT 与它
// 不同时返回 0，由调用方拒绝并写日志。
static __inline uint32_t
UsbcTcpcTxLength (uint32_t TransmitByteCount, const uint8_t *Header)
{
  uint32_t length = 2u + 4u * UsbcPdHeaderObjects(Header);

  return (TransmitByteCount == length) ? length : 0u;
}

// 把起始序列的四个令牌写进 Out，返回 1；该类型没有起始序列（硬复位、BIST）或本驱动不发送时返回 0。
//   SOP：SYNC1 SYNC1 SYNC1 SYNC2；SOP'：SYNC1 SYNC1 SYNC3 SYNC3；SOP''：SYNC1 SYNC3 SYNC1 SYNC3；
//   线缆复位：RST1 SYNC1 RST1 SYNC3。
static __inline int
UsbcTcpcTxStartTokens (uint32_t TransmitType, uint8_t *Out)
{
  switch (TransmitType) {
  case USBC_TCPC_TX_SOP:
    Out[0] = USBC_FUSB_TKN_SYNC1; Out[1] = USBC_FUSB_TKN_SYNC1;
    Out[2] = USBC_FUSB_TKN_SYNC1; Out[3] = USBC_FUSB_TKN_SYNC2;
    return 1;
  case USBC_TCPC_TX_SOP_PRIME:
    Out[0] = USBC_FUSB_TKN_SYNC1; Out[1] = USBC_FUSB_TKN_SYNC1;
    Out[2] = USBC_FUSB_TKN_SYNC3; Out[3] = USBC_FUSB_TKN_SYNC3;
    return 1;
  case USBC_TCPC_TX_SOP_DPRIME:
    Out[0] = USBC_FUSB_TKN_SYNC1; Out[1] = USBC_FUSB_TKN_SYNC3;
    Out[2] = USBC_FUSB_TKN_SYNC1; Out[3] = USBC_FUSB_TKN_SYNC3;
    return 1;
  case USBC_TCPC_TX_CABLE_RESET:
    Out[0] = USBC_FUSB_TKN_RST1; Out[1] = USBC_FUSB_TKN_SYNC1;
    Out[2] = USBC_FUSB_TKN_RST1; Out[3] = USBC_FUSB_TKN_SYNC3;
    return 1;
  default:
    return 0;
  }
}

// 组装写进 FIFOS 的令牌序列，返回字节数；0 表示该类型不能经 FIFO 发送或长度不合格。
// 线缆复位只有起始序列，没有消息体。Message 是消息头加数据对象，Length 为 2～30。
static __inline uint32_t
UsbcTcpcBuildTxFifo (uint32_t TransmitType, const uint8_t *Message, uint32_t Length, uint8_t *Out)
{
  uint32_t count = 4;
  uint32_t index;

  if (UsbcTcpcTxStartTokens(TransmitType, Out) == 0) {
    return 0;
  }
  if (TransmitType != USBC_TCPC_TX_CABLE_RESET) {
    if (Length < 2u || Length > 2u + USBC_TCPC_TX_DATA_MAX) {
      return 0;
    }
    Out[count++] = (uint8_t)(USBC_FUSB_TKN_PACKSYM | Length);
    for (index = 0; index < Length; index++) {
      Out[count++] = Message[index];
    }
    Out[count++] = USBC_FUSB_TKN_JAMCRC;
    Out[count++] = USBC_FUSB_TKN_EOP;
  }
  Out[count++] = USBC_FUSB_TKN_TXOFF;
  Out[count++] = USBC_FUSB_TKN_TXON;
  return count;
}

// ---- PD 接收 --------------------------------------------------------------------------------------------------------
// 接收 FIFO 一包的首字节是起始序列的令牌，类型在 bit7:5：111 SOP、110 SOP'、101 SOP''、100 SOP'_Debug、
// 011 SOP''_Debug；其余取值不是一包的开头。
static __inline uint32_t
UsbcTcpcRxFrameType (uint32_t Token)
{
  switch ((Token >> 5) & 0x7u) {
  case 7u:
    return USBC_TCPC_RX_SOP;
  case 6u:
    return USBC_TCPC_RX_SOP_PRIME;
  case 5u:
    return USBC_TCPC_RX_SOP_DPRIME;
  case 4u:
    return USBC_TCPC_RX_SOP_DBG_PRIME;
  case 3u:
    return USBC_TCPC_RX_SOP_DBG_DPRIME;
  default:
    return USBC_TCPC_RX_INVALID;
  }
}

// 消息头之后还要从 FIFO 读的字节数：数据对象加 4 字节 CRC。
static __inline uint32_t
UsbcTcpcRxRemaining (const uint8_t *Header)
{
  return 4u * UsbcPdHeaderObjects(Header) + 4u;
}

// 读到的是不是 GoodCRC：控制消息（没有数据对象、不是扩展消息）且消息类型为 1。本端发出的消息收到的 GoodCRC
// 也进接收 FIFO，按它判发送完成。
static __inline int
UsbcPdIsGoodCrc (const uint8_t *Header)
{
  if (UsbcPdHeaderObjects(Header) != 0 || (Header[1] & 0x80u) != 0) {
    return 0;
  }
  return ((Header[0] & 0x1Fu) == 1u) ? 1 : 0;
}

// RECEIVE_BYTE_COUNT：帧类型 1 字节、消息头 2 字节加数据对象。
static __inline uint8_t
UsbcTcpcRxByteCount (const uint8_t *Header)
{
  return (uint8_t)(3u + 4u * UsbcPdHeaderObjects(Header));
}

// ---- PD 合约的解码 ---------------------------------------------------------------------------------------------------
// 接入结论报 PD 合约的电压与电流（usbc/altmode.c 的 UsbcConnectPdMessage）。系统（UcmTcpciCx）负责协商，
// 驱动只旁听同一组消息：本端作为供电端时看自己发出的 Source_Capabilities 与对端回来的 Request；作为受电端时
// 两条方向相反。取值见 [参考: ext-src/linux-mainline-typec-dp/include/linux/usb/pd.h]。
#define USBC_PD_MSG_SOURCE_CAP 1u  // 数据消息：源能力
#define USBC_PD_MSG_REQUEST    2u  // 数据消息：请求

#define USBC_PD_PDO_MAX        7u  // 一包最多 7 个数据对象

// 消息类型（消息头低 5 位）。
static __inline uint32_t
UsbcPdMessageType (const uint8_t *Header)
{
  return (uint32_t)(Header[0] & 0x1Fu);
}

// 数据对象按线上的字节序换成 32 位值：低字节在前。
static __inline uint32_t
UsbcPdDataObject (const uint8_t *Data)
{
  return (uint32_t)Data[0] | ((uint32_t)Data[1] << 8) | ((uint32_t)Data[2] << 16) | ((uint32_t)Data[3] << 24);
}

// 固定电压源能力的电压与最大电流。只有固定电压档（类型 0）给出单一电压；电池、可变电压与 APDO 不换算，
// 返回 0 表示这一档不报。电压按 50 mV、电流按 10 mA 计。
static __inline uint32_t
UsbcPdPdoFixed (uint32_t Pdo, uint32_t *VoltageMv, uint32_t *CurrentMa)
{
  if (((Pdo >> 30) & 0x3u) != 0u) {
    return 0;
  }
  *VoltageMv = ((Pdo >> 10) & 0x3FFu) * 50u;
  *CurrentMa = (Pdo & 0x3FFu) * 10u;
  return 1;
}

// 请求里选中的源能力序号（1 起，0 表示没选）与执行电流（10 mA 计）。
static __inline uint32_t
UsbcPdRequestPosition (uint32_t Request)
{
  return (Request >> 28) & 0x7u;
}

static __inline uint32_t
UsbcPdRequestCurrentMa (uint32_t Request)
{
  return ((Request >> 10) & 0x3FFu) * 10u;
}

// 从本端（或对端）最近一包源能力的固定电压档与请求解出合约。返回 1 表示解出：序号落在源能力之内且该档是
// 固定电压档。电压取该档的电压，电流取请求的执行电流。
static __inline uint32_t
UsbcPdContract (const uint32_t *SourcePdos, uint32_t SourceCount, uint32_t Request, uint32_t *VoltageMv,
                uint32_t *CurrentMa)
{
  uint32_t position = UsbcPdRequestPosition(Request);

  if (position == 0u || position > SourceCount || SourceCount > USBC_PD_PDO_MAX) {
    return 0;
  }
  if (UsbcPdPdoFixed(SourcePdos[position - 1u], VoltageMv, CurrentMa) == 0) {
    return 0;
  }
  *CurrentMa = UsbcPdRequestCurrentMa(Request);
  return 1;
}

// ---- 告警 -----------------------------------------------------------------------------------------------------------
// 三个中断寄存器换成要处理的事项，一位一项。CC 的三个来源（轮询有结果、比较器变化、BC_LVL 变化）与接收 FIFO
// （已回复 GoodCRC、发送成功）要再读寄存器才能定告警，其余各对应一个告警。
#define USBC_ALERT_TOGDONE        0x0001u
#define USBC_ALERT_COMP_CHNG      0x0002u
#define USBC_ALERT_BC_LVL         0x0004u
#define USBC_ALERT_VBUSOK         0x0008u
#define USBC_ALERT_RX_FIFO        0x0010u
#define USBC_ALERT_TX_SUCCESS     0x0020u
#define USBC_ALERT_TX_FAILED      0x0040u
#define USBC_ALERT_TX_DISCARDED   0x0080u
#define USBC_ALERT_HARD_RESET     0x0100u
#define USBC_ALERT_HARD_SENT      0x0200u
#define USBC_ALERT_FAULT          0x0400u

static __inline uint32_t
UsbcTcpcAlertsFromInterrupts (uint32_t InterruptA, uint32_t InterruptB, uint32_t Interrupt)
{
  uint32_t alerts = 0;

  if ((InterruptA & USBC_FUSB_MASKA_TOGDONE) != 0) {
    alerts |= USBC_ALERT_TOGDONE;
  }
  if ((InterruptA & USBC_FUSB_MASKA_HARDRESET) != 0) {
    alerts |= USBC_ALERT_HARD_RESET;
  }
  if ((InterruptA & USBC_FUSB_MASKA_TX_SUCCESS) != 0) {
    alerts |= USBC_ALERT_TX_SUCCESS | USBC_ALERT_RX_FIFO;
  }
  if ((InterruptA & USBC_FUSB_MASKA_HARDSENT) != 0) {
    alerts |= USBC_ALERT_HARD_SENT;
  }
  if ((InterruptA & USBC_FUSB_MASKA_RETRYFAIL) != 0) {
    alerts |= USBC_ALERT_TX_FAILED;
  }
  if ((InterruptA & USBC_FUSB_MASKA_OCP_TEMP) != 0) {
    alerts |= USBC_ALERT_FAULT;
  }
  if ((InterruptB & USBC_FUSB_MASKB_GCRCSENT) != 0) {
    alerts |= USBC_ALERT_RX_FIFO;
  }
  if ((Interrupt & USBC_FUSB_MASK_COMP_CHNG) != 0) {
    alerts |= USBC_ALERT_COMP_CHNG;
  }
  if ((Interrupt & USBC_FUSB_MASK_BC_LVL) != 0) {
    alerts |= USBC_ALERT_BC_LVL;
  }
  if ((Interrupt & USBC_FUSB_MASK_VBUSOK) != 0) {
    alerts |= USBC_ALERT_VBUSOK;
  }
  if ((Interrupt & USBC_FUSB_MASK_COLLISION) != 0) {
    alerts |= USBC_ALERT_TX_DISCARDED;
  }
  return alerts;
}

// 有对端期间通信用的 CC 上的变化要做什么。本端出 Rp：只有 COMP_CHNG 且 COMP 为 1 时按拔出处理（把该 CC 记为
// 开路并报 CCStatus）；COMP 为 0 时什么也不做，也不写任何寄存器。本端出 Rd：BC_LVL 变化且不在收发 PD 时复核
// （读两次 STATUS0，不写寄存器）。
#define USBC_CC_CHANGE_NONE    0u  // 不写寄存器、不改 CC 状态
#define USBC_CC_CHANGE_DETACH  1u  // 通信用的 CC 记为开路
#define USBC_CC_CHANGE_RECHECK 2u  // 本端出 Rd：复核 BC_LVL

static __inline uint32_t
UsbcTcpcCcChangeAction (uint32_t PresentRp, uint32_t Events, uint32_t Status0)
{
  if (PresentRp != 0) {
    if ((Events & USBC_ALERT_COMP_CHNG) == 0) {
      return USBC_CC_CHANGE_NONE;
    }
    return ((Status0 & USBC_FUSB_STATUS0_COMP) != 0) ? USBC_CC_CHANGE_DETACH : USBC_CC_CHANGE_NONE;
  }
  if ((Events & USBC_ALERT_BC_LVL) == 0 || (Status0 & USBC_FUSB_STATUS0_ACTIVITY) != 0) {
    return USBC_CC_CHANGE_NONE;
  }
  return USBC_CC_CHANGE_RECHECK;
}
