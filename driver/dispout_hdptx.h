// dispout_hdptx.h：两个口的 HDMI PHY——写入计划（纯数据与纯函数）与执行入口原型。
// 文档：DSP-HDMI-PHY
// SPDX-License-Identifier: MIT AND BSD-2-Clause-Patent
// Copyright (c) 2026 Meari
// Copyright (c) 2022 Rockchip Electronics Co. Ltd.
// Copyright (c) 2022, Linaro, Ltd. All rights reserved.
// Copyright (c) 2024-2025, Mario Bălănică <mariobalanica02@gmail.com>
// 取自 EDK2-rockchip 的部分按 BSD-2-Clause-Patent 发布，上面的 EDK2 权利人行照原文件保留；
//   本项目写的其余部分按 MIT 发布。两份许可正文见仓库根目录的 LICENSES/。
//
// 寄存器事实与写入顺序见 [DSP-HDMI-PHY] 与 [EXT-VOP]。
//
// 为什么把写入计划放本头（与 dispout_regs.h 同一做法）：执行部分要访问 MmMapIoSpaceEx 与 ntddk.h，进不了主机单测；
//   要核对的是写序列本身（与 EDK2、BSP 逐笔一致、失败与关断时的收口）。把序列写成纯函数 + 纯数据后，
//   driver\dispout_hdptx.c 只负责映射、写、轮询、日志，test\hosttest_disp.c 的 D11 直接编同一份计划去比对金标准。
//   本头不包含 rk3588gpu.h、ntddk.h（只有 _NTDDK_ 下的执行入口原型段用到它们）。
//
// 序列来源：EDK2 的 HdptxRopllCmnConfig 与 HdptxRopllTmdsModeConfig（BSD-2-Clause-Patent，仅抄常量）
//   [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/
//   PhyRockchipSamsungHdptxHdmi.c:817-884、1057-1404]；lane 的线对间偏斜与关断序列照 BSP
//   phy-rockchip-samsung-hdptx.c（ext-src/rockchip-bsp-hdptx-phy）的 rk_hdptx_tmds_lane_init_seq 与 rk_hdptx_phy_disable；
//   上电前与关断时的 APB 复位脉冲照 BSP rk_hdptx_pre_power_up 与 rk_hdptx_phy_disable（EDK2 没有这一步）。
//   照 BSP 的这几段只取寄存器、写入值与先后顺序，按硬件事实使用，见 THIRD-PARTY-NOTICES.md 的
//   "按硬件事实取用的寄存器数值"一节。
//   分 8 步：1 映射、2 APB 复位脉冲 + 复位置位 + GRF 关 PLL/BIAS/BGR、3 清 LC_REF_CLK_SEL + CMN 固定块、4 CMN 表项 + 读改写 +
//   后半、5 BIAS/BGR 开 + 放 init + PLL_EN + 放 cmn + 轮询 PHY_CLK_RDY、6 SB + LNTOP + 4 lane 两阶段、
//   7 放 lane + BIAS/BGR 再写 + LNTOP lane 使能、8 轮询 PHY_RDY | PLL_LOCK_DONE。步骤 1、8 没有寄存器写。
//
// 基址与复位位从端口描述表 RKG_DISP_PORT_HW 取，两个口都有表项；第一个口另要 FirstPortModeset != 0，由执行入口判。
// 锁相环参数按码率算（dispout_pll.c）。本文件不拿锁：调用方（点亮序列，PASSIVE）持 Disp->Lock。
#ifndef DISPOUT_HDPTX_H
#define DISPOUT_HDPTX_H

#include "dispout_regs.h"   // uint32_t/uint64_t、RKG_DISP_PORT_HW、RKG_DISP_PMU1CRU_PHYS

#define RKG_DISP_PHY_COUNT(A)  (sizeof(A) / sizeof((A)[0]))

// ---- 写入落在哪个寄存器块（四块的写语义不同），以及计划里的延时项 -------------------------------------------------
// PHY 本体整字写（读改写只有 4 处）；HDPTX GRF、PMU1CRU 与 CRU 主块是 hiword 写：(mask << 16) | (val & mask)。
#define RKG_DISP_PHY_SP_PHY     0u   // PHY 本体窗（本口 PhyPa，长 RKG_DISP_PHY_WIN_LEN）
#define RKG_DISP_PHY_SP_GRF     1u   // 本口 HDPTX GRF 页（本口 HdptxGrfPa，长 RKG_DISP_GRF_WIN_LEN）
#define RKG_DISP_PHY_SP_CRU     2u   // PMU1CRU（RKG_DISP_PMU1CRU_PHYS，共享；只动本口的 init/cmn/lane 复位位）
#define RKG_DISP_PHY_SP_TOPCRU  3u   // CRU 主块（RKG_DISP_CRU_PHYS，长 RKG_DISP_GRF_WIN_LEN，共享；只动本口的 APB 复位位）
// 不是写：执行侧在这一项原地等 Val 微秒（Off、Mask 为 0）。APB 复位脉冲的保持时间要夹在两笔 CRU 写之间，
// 放进计划才能让脉冲的三项与前后的写一起按顺序比对。
#define RKG_DISP_PHY_SP_DELAY   4u

// 一项 = 一笔写（或一次延时，见 RKG_DISP_PHY_SP_DELAY）。Mask = 0 表示 PHY 本体的整字写；Mask != 0 表示只改这些位
// （PHY 本体读改写，GRF/CRU 的写入掩码）。
typedef struct _RKG_DISP_PHY_WRITE {
  uint32_t Space;   // RKG_DISP_PHY_SP_*
  uint32_t Off;     // 相对所属块基址的字节偏移
  uint32_t Val;     // 要写进去的字段值（尚未 << 16）；延时项是微秒数
  uint32_t Mask;    // 0 = 整字写；非 0 = 只改这些位
} RKG_DISP_PHY_WRITE, *PRKG_DISP_PHY_WRITE;

// 一次计划的最大项数：CMN 相 135 项、lane 相 86 项、关断 15 项（计数见 [DSP-HDMI-PHY]）。
#define RKG_DISP_PHY_PLAN_MAX 160u

// APB 复位脉冲的保持时间：BSP 上电前 usleep_range(20, 25)、关断时 usleep_range(20, 30)，两处的下限都是 20 µs，
// 执行侧用忙等取下限 [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1133-1135、:1212-1214]。
#define RKG_DISP_PHY_APB_RESET_US  20u

// ---- HDPTX GRF（本口 HdptxGrfPa；+0x00 CON0 hiword 写、+0x80 STATUS 只读轮询） -------------------------------------
// 偏移与位定义取自 archive/display/hdptx.c 的 GRF 访问与 EDK2 的 PhyRockchipSamsungHdptxHdmi.c。
#define RKG_DISP_PHY_GRF_CON0            0x00u
#define RKG_DISP_PHY_GRF_STATUS          0x80u
#define RKG_DISP_PHY_GRF_LC_REF_CLK_SEL  (1u << 11)
#define RKG_DISP_PHY_GRF_I_PLL_EN        (1u << 7)
#define RKG_DISP_PHY_GRF_I_BIAS_EN       (1u << 6)
#define RKG_DISP_PHY_GRF_I_BGR_EN        (1u << 5)
#define RKG_DISP_PHY_GRF_O_PLL_LOCK_DONE (1u << 3)
#define RKG_DISP_PHY_GRF_O_PHY_CLK_RDY   (1u << 2)
#define RKG_DISP_PHY_GRF_O_PHY_RDY       (1u << 1)

// ---- 轮询与延时（EDK2 :866-874 50 × 20 µs、:1280-1288 50 × 100 µs；:846/:854/:857 各 10 µs） ----------------------
#define RKG_DISP_PHY_PLL_POLL_TRIES   50u
#define RKG_DISP_PHY_PLL_POLL_US      20u
#define RKG_DISP_PHY_LANE_POLL_TRIES  50u
#define RKG_DISP_PHY_LANE_POLL_US     100u
#define RKG_DISP_PHY_SETTLE_US        10u

// ---- 锁相环表项（按码率算，见本头末尾的原型） ------------------------------------------------------------------------
// 12 个公共字段与 Linux rk_hdptx_tmds_ropll_cfg 的 148500000 档逐位一致，也与 EDK2 的 1485000 档一致
// （0x7b = 123、sdc_deno 0x10 = 16，取自 archive/display/hdptx.c 的锁相环表）。
// 每项的单位是 kHz（EDK2 表的 Bit_Rate 单位）；1080p60 = 148.5 MHz × 10 = 1485000 kHz。
typedef struct _RKG_DISP_PHY_ROPLL {
  uint32_t BitRateKhz;   // EDK2 ROPLL_TMDS_CONFIG 的 Bit_Rate（kHz）
  uint32_t Mdiv;         // CMN 0x144
  uint32_t MdivAfc;      // CMN 0x154
  uint32_t Pdiv;         // CMN 0x164 [7:4]
  uint32_t Refdiv;       // CMN 0x164 [3:0]
  uint32_t Sdiv;         // CMN 0x168 [7:4]（PLL_PCG_POSTDIV_SEL 同值）
  uint32_t SdmEn;        // CMN 0x178 bit6
  uint32_t SdmDeno;      // CMN 0x180
  uint32_t SdmNumSign;   // CMN 0x190 bit3
  uint32_t SdmNum;       // CMN 0x194
  uint32_t SdcN;         // CMN 0x1A4 [2:0]
  uint32_t SdcNum;       // CMN 0x1B0
  uint32_t SdcDeno;      // CMN 0x1C0
} RKG_DISP_PHY_ROPLL, *PRKG_DISP_PHY_ROPLL;

#define RKG_DISP_PHY_TMDS_1080P60_KHZ  1485000u

// 1080p60 的一档：EDK2 表的 1485000 行，也是开发板验证过的档。表里必须有逐字段相同的这一行
// （dispout_pll.c 的表由主机单测与它比对），所以留成本头的命名常量。
static const RKG_DISP_PHY_ROPLL RkgDispHdptxRopll1080p60 = {
  RKG_DISP_PHY_TMDS_1080P60_KHZ, 123u, 123u, 1u, 1u, 3u, 1u, 4u, 0u, 3u, 5u, 5u, 16u
};

// TMDS 码率 = 像素时钟 × 10（8bpc）；EDK2 的 DwHdmiQpLib.c 用 BitRate = Clock * 10。
#define RKG_DISP_PHY_TMDS_MULT         10u
// 本模块的像素时钟上限 600 MHz（= 字符率 600 MHz）：HDMI 2.0 的 TMDS 字符率上限，也是 VP1 与 VP2 的点时钟上限。
// 字符率高于 600 MHz 的模式属 HDMI 2.1 FRL，本项目不实施，所以一律算不出参数、一笔不写。
#define RKG_DISP_PHY_PIXEL_MAX_KHZ     600000u
#define RKG_DISP_PHY_TMDS_MAX_KHZ      (RKG_DISP_PHY_PIXEL_MAX_KHZ * RKG_DISP_PHY_TMDS_MULT)
// 锁相环参数表的项数：EDK2 ROPLL_TMDS_CONFIG 的 20 档加一档（表本身在 dispout_pll.c）。
#define RKG_DISP_PHY_ROPLL_TABLE_COUNT 21u
// lane 时钟档的分界：码率高于 3 400 000 kHz（字符率高于 340 MHz）走 1/40 档，否则走 1/10 档。
// EDK2 的条件是 >= 3 400 000，Linux 主线的条件是字符率 > 340 MHz（EDK2 Library/DisplayLib/
// PhyRockchipSamsungHdptxHdmi.c）。本项目取"高于"，与扰码用同一个门槛：扰码与时钟比是同一件事，
// 两处门槛一致才不会出现"1/40 档却没扰码"。
#define RKG_DISP_PHY_LANE_1_40_ABOVE_KHZ  3400000u

// ---- 锁相环参数的纯函数（dispout_pll.c；不包含 rk3588gpu.h 与 ntddk.h，可进主机单测） ------------------------------
// 表：EDK2 ROPLL_TMDS_CONFIG 的 20 档（次序照 EDK2）加一档。Count 非空时回项数。
const RKG_DISP_PHY_ROPLL *RkgDispHdptxRopllTable(uint32_t *Count);
// 按像素时钟（kHz）给锁相环参数：先按码率精确查表，查不到用 EDK2 HdptxPhyClkPllCalc 的算式
// （参考 24 MHz、VCO 2.0～4.0 GHz）。1 = 成功；0 = Out 为空、像素时钟为 0 或 > 600 MHz、码率算不出来。
// 失败时清零 Out。
uint32_t RkgDispHdptxRopllFromPixelClock(uint32_t PixelClockKhz, RKG_DISP_PHY_ROPLL *Out);
// 同上，输入是 TMDS 码率（kHz = 像素时钟 × 10）；> 6 000 000 kHz 一律返回 0。
uint32_t RkgDispHdptxRopllFromBitRate(uint32_t BitRateKhz, RKG_DISP_PHY_ROPLL *Out);
// 只跑算式、不查表。单测用它核对"表档优先"（1485000 算出来的值与表项不同，见 testing.md）。
uint32_t RkgDispHdptxRopllCalc(uint32_t BitRateKhz, RKG_DISP_PHY_ROPLL *Out);

// 按 PHY 里记着的锁相环参数反算它正在出的像素时钟（kHz），照 Linux rk_hdptx_phy_clk_calc_rate_from_pll_cfg 的算式
// [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:2753-2871]：寄存器记着 PHY 实际的频率，
// 不必知道固件用的是表里哪一档还是算式。PhyItems 按快照 PHY0 的槽号给 12 项的值，ItemMask 的 bit n = 槽 n 取到了；
// 下面 9 个槽有一项没取到、SDC 分母为 0（含小数为负）、或 0x218 的 CLK_SEL 不是 8/10/12/16 位的编码时返回 0。
// 位深按 CLK_SEL 反推，字符率按 8 ÷ 位深换成像素时钟。
#define RKG_DISP_PHY_RB_MDIV      0u   // 槽 0：0x144 CMN_REG0051 Mdiv
#define RKG_DISP_PHY_RB_SDM_EN    4u   // 槽 4：0x178 bit6 = ROPLL_SDM_EN
#define RKG_DISP_PHY_RB_NUM_SIGN  5u   // 槽 5：0x190 bit3 = ROPLL_SDM_NUM_SIGN
#define RKG_DISP_PHY_RB_NUM       6u   // 槽 6：0x194 SdmNum
#define RKG_DISP_PHY_RB_DENO      7u   // 槽 7：0x180 SdmDeno
#define RKG_DISP_PHY_RB_SDC_N     8u   // 槽 8：0x1A4 [2:0] = ROPLL_SDC_N（+3 才是分频比）
#define RKG_DISP_PHY_RB_SDC_NUM   9u   // 槽 9：0x1B0 SdcNum
#define RKG_DISP_PHY_RB_SDC_DENO  10u  // 槽 10：0x1C0 SdcDeno
#define RKG_DISP_PHY_RB_PCG       11u  // 槽 11：0x218 [7:4] = POSTDIV（+1 才是后分频）、[3:1] = CLK_SEL、bit0 = CLK_EN
uint32_t RkgDispHdptxRopllRateFromRegs(const uint32_t *PhyItems, uint32_t ItemMask);

// lane 的时钟档：1 = 1/40 档（码率高于 3 400 000 kHz），0 = 1/10 档。写入计划与日志用同一个判据，
// 免得两处各写一次比较、日后改门槛时漏一处。码率 0（没有记录）按 1/10 档算，但计划函数先拒绝码率 0。
static __inline uint32_t
RkgDispHdptxPhyLaneIs1_40 (uint32_t BitRateKhz)
{
  return (BitRateKhz > RKG_DISP_PHY_LANE_1_40_ABOVE_KHZ) ? 1u : 0u;
}

// ---- CMN 的两段固定直写表（EDK2 :1086-1156 与 :1165-1252 逐条抄） ---------------------------------------------------
// 块一 71 条，按 EDK2 的写入顺序是 CMN_REG0008～CMN_REG0050，偏移 = 寄存器号 × 4，即 0x20-0x140，严格递增
// （CMN_REG0036 / 0037 即 0xD8 / 0xDC EDK2 不写，表里没有）[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/
// Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:119-136（CMN_REG0040 = 0x0100 … CMN_REG0050 = 0x0140）]。
// 块二 40 条：
// 表项相关的 0x144 / 0x154 / 0x164 / 0x168 / 0x180 / 0x194 / 0x1B0 / 0x1C0 与四处读改写
// （0x178 / 0x190 / 0x1A4 / 0x218）不在表里，由计划函数夹在中间写——顺序照 EDK2，不能合成一张表。
typedef struct _RKG_DISP_PHY_SEQ {
  uint16_t Off;
  uint8_t  Val;
} RKG_DISP_PHY_SEQ;

static const RKG_DISP_PHY_SEQ RkgDispHdptxCmnInit[] = {
  { 0x20, 0x00 }, { 0x24, 0x0c }, { 0x28, 0x83 }, { 0x2c, 0x06 },
  { 0x30, 0x20 }, { 0x34, 0xb8 }, { 0x38, 0x0f }, { 0x3c, 0x0f },
  { 0x40, 0x04 }, { 0x44, 0x01 }, { 0x48, 0x26 }, { 0x4c, 0x22 },
  { 0x50, 0x24 }, { 0x54, 0x77 }, { 0x58, 0x08 }, { 0x5c, 0x20 },
  { 0x60, 0x04 }, { 0x64, 0x48 }, { 0x68, 0x01 }, { 0x6c, 0x00 },
  { 0x70, 0x01 }, { 0x74, 0x64 }, { 0x78, 0x14 }, { 0x7c, 0x00 },
  { 0x80, 0x00 }, { 0x84, 0x00 }, { 0x88, 0x11 }, { 0x8c, 0x00 },
  { 0x90, 0x00 }, { 0x94, 0x53 }, { 0x98, 0x00 }, { 0x9c, 0x00 },
  { 0xa0, 0x01 }, { 0xa4, 0x01 }, { 0xa8, 0x00 }, { 0xac, 0x00 },
  { 0xb0, 0x00 }, { 0xb4, 0x00 }, { 0xb8, 0x04 }, { 0xbc, 0x00 },
  { 0xc0, 0x20 }, { 0xc4, 0x30 }, { 0xc8, 0x0b }, { 0xcc, 0x23 },
  { 0xd0, 0x00 }, { 0xd4, 0x00 },
  { 0xe0, 0x00 }, { 0xe4, 0x00 }, { 0xe8, 0x00 }, { 0xec, 0x00 },
  { 0xf0, 0x80 }, { 0xf4, 0x40 }, { 0xf8, 0x0c }, { 0xfc, 0x83 },
  { 0x100, 0x06 }, { 0x104, 0x20 }, { 0x108, 0x78 }, { 0x10c, 0x00 },
  { 0x110, 0x46 }, { 0x114, 0x24 }, { 0x118, 0xdd }, { 0x11c, 0x00 },
  { 0x120, 0x11 }, { 0x124, 0xfa }, { 0x128, 0x08 }, { 0x12c, 0x00 },
  { 0x130, 0x01 }, { 0x134, 0x64 }, { 0x138, 0x34 }, { 0x13c, 0x00 },
  { 0x140, 0x00 },
};

// 块二 40 条（表项相关与读改写之外的部分；下标在计划函数里按下标区间取用）
static const RKG_DISP_PHY_SEQ RkgDispHdptxCmnTail[] = {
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

// 块二里表项值要插在下标 3 与 4 之间（0x17C 之前写表项、读改写）；下标 4～22 是 0x1AC 与 0x1CC-0x214，
// 0x218 的三处读改写插在 22 与 23 之间；23～39 是 0x21C-0x26C。
#define RKG_DISP_PHY_TAIL_ENTRY_BEFORE  3u
#define RKG_DISP_PHY_TAIL_MID_BEGIN     4u
#define RKG_DISP_PHY_TAIL_MID_END       22u   // 含
#define RKG_DISP_PHY_TAIL_PCG_AFTER     22u

// 放一项；容量不够时返回 0。计划函数都靠它把"容量不足"和"成功"分开。
static __inline uint32_t
RkgDispHdptxPut (RKG_DISP_PHY_WRITE *Out, uint32_t Max, uint32_t *N, uint32_t Space, uint32_t Off, uint32_t Val,
                 uint32_t Mask)
{
  if (*N >= Max) {
    return 0;
  }
  Out[*N].Space = Space;
  Out[*N].Off = Off;
  Out[*N].Val = Val;
  Out[*N].Mask = Mask;
  (*N)++;
  return 1;
}

// 端口能不能用本文件：要 PHY 基址、HDPTX GRF 基址与四个复位位（init、cmn、lane、apb）。两个口的表项都齐，
// 表项缺一项时返回 0。参数不合格（NULL、端口号越界）也返回 0。
static __inline uint32_t
RkgDispHdptxPortUsable (const RKG_DISP_PORT_HW *Hw)
{
  if (Hw == NULL || Hw->PhyPa == 0 || Hw->HdptxGrfPa == 0) {
    return 0;
  }
  if (Hw->ResetInitOff == 0 || Hw->ResetModeOff == 0 || Hw->ResetApbOff == 0) {
    return 0;
  }
  if (Hw->ResetInitBit == 0 || Hw->ResetCmnBit == 0 || Hw->ResetLaneBit == 0 || Hw->ResetApbBit == 0) {
    return 0;
  }
  return 1;
}

// APB 复位脉冲：置位 → 等 RKG_DISP_PHY_APB_RESET_US → 放开，三项。BSP 在上电前与关断时各做一次，把 PHY 的寄存器
// 恢复成缺省值 [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1133-1135、:1212-1214]。
// 容量不够返回 0。
static __inline uint32_t
RkgDispHdptxPutApbPulse (const RKG_DISP_PORT_HW *Hw, RKG_DISP_PHY_WRITE *Out, uint32_t Max, uint32_t *N)
{
  if (!RkgDispHdptxPut(Out, Max, N, RKG_DISP_PHY_SP_TOPCRU, Hw->ResetApbOff, Hw->ResetApbBit, Hw->ResetApbBit)) {
    return 0;
  }
  if (!RkgDispHdptxPut(Out, Max, N, RKG_DISP_PHY_SP_DELAY, 0u, RKG_DISP_PHY_APB_RESET_US, 0u)) {
    return 0;
  }
  return RkgDispHdptxPut(Out, Max, N, RKG_DISP_PHY_SP_TOPCRU, Hw->ResetApbOff, 0u, Hw->ResetApbBit);
}

// CMN 相（步骤 2/8～5/8）的写入计划，回项数；容量不够或参数不合格返回 0（此时 Out 里的内容无意义）。
// Step5At 回步骤 5 那一项的下标（步骤 2～4 是 [0, Step5At)，步骤 5 是 [Step5At, 回值)）：步骤 5 的四笔写之间
// 各夹 10 µs 延时，执行侧必须分开做。Step5At 可为 NULL。步骤 5 的轮询不产生写，不在计划里。
// Bpc 是线路位深（8 或 10）：它决定 0x218 的 PLL_PCG_CLK_SEL [3:1] = (位深 − 8) / 2，8 位写 0、
// 10 位写 1，与 sdiv（[7:4]）合成同一次读改写（掩码 [7:1]）。其它值一律拒绝返回 0，一笔不写。
static __inline uint32_t
RkgDispHdptxPhyCmnPlan (const RKG_DISP_PORT_HW *Hw, const RKG_DISP_PHY_ROPLL *Cfg, uint32_t Bpc,
                        RKG_DISP_PHY_WRITE *Out, uint32_t Max, uint32_t *Step5At)
{
  uint32_t N = 0;
  uint32_t I;
  uint32_t ClkSel;

#define RKG_DISP_PHY_PUT(Space, Off, Val, Mask)                                                    \
  do {                                                                                             \
    if (!RkgDispHdptxPut(Out, Max, &N, (Space), (Off), (Val), (Mask))) {                            \
      return 0;                                                                                    \
    }                                                                                              \
  } while (0)

  if (Cfg == NULL || !RkgDispHdptxPortUsable(Hw)) {
    return 0;
  }
  if (Bpc == 10u) {
    ClkSel = 1u;
  } else if (Bpc == 8u) {
    ClkSel = 0u;
  } else {
    return 0;                                    // 位深不是 8 / 10：拒绝，调用方一笔都不写
  }

  // 步骤 2/8：APB 复位脉冲 + 三个复位置位 + GRF 关 PLL / BIAS / BGR。次序照 BSP rk_hdptx_pre_power_up：先给 APB 一个
  // 脉冲，PHY 的寄存器回到缺省值（关断计划写的 0xC00、0x43C、0x440 与四条 lane 的 +0x004 因此不会留到这次点亮），
  // 再置三个复位、关 GRF 三个使能 [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1129-1143]。
  // 三个复位的写法照 EDK2 HdptxPrePowerUp（:815-833）：init 一笔、cmn 与 lane 一笔；BSP 是 lane、cmn、init 各一笔，
  // 三个都在 GRF 写之前置位，两种写法置位后的状态相同。
  if (!RkgDispHdptxPutApbPulse(Hw, Out, Max, &N)) {
    return 0;
  }
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_CRU, Hw->ResetInitOff, Hw->ResetInitBit, Hw->ResetInitBit);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_CRU, Hw->ResetModeOff, Hw->ResetCmnBit | Hw->ResetLaneBit,
                   Hw->ResetCmnBit | Hw->ResetLaneBit);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_GRF, RKG_DISP_PHY_GRF_CON0, 0,
                   RKG_DISP_PHY_GRF_I_PLL_EN | RKG_DISP_PHY_GRF_I_BIAS_EN | RKG_DISP_PHY_GRF_I_BGR_EN);

  // 步骤 3/8：清 LC_REF_CLK_SEL + CMN 固定块前半（EDK2 :1084-1156）
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_GRF, RKG_DISP_PHY_GRF_CON0, 0, RKG_DISP_PHY_GRF_LC_REF_CLK_SEL);
  for (I = 0; I < RKG_DISP_PHY_COUNT(RkgDispHdptxCmnInit); I++) {
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, RkgDispHdptxCmnInit[I].Off, RkgDispHdptxCmnInit[I].Val, 0);
  }

  // 步骤 4/8：表项值（:1158-1197）→ 读改写（:1168-1234）→ 后半（:1199-1252）
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x144, Cfg->Mdiv, 0);                            // CMN_REG0051
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x154, Cfg->MdivAfc, 0);                         // CMN_REG0055
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x164, (Cfg->Pdiv << 4) | Cfg->Refdiv, 0);       // CMN_REG0059
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x168, Cfg->Sdiv << 4, 0);                       // CMN_REG005A
  for (I = 0; I < RKG_DISP_PHY_TAIL_ENTRY_BEFORE; I++) {                                 // 0x170 / 0x174 / 0x178
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, RkgDispHdptxCmnTail[I].Off, RkgDispHdptxCmnTail[I].Val, 0);
  }
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x178, Cfg->SdmEn << 6, 1u << 6);                // ROPLL_SDM_EN
  if (Cfg->SdmEn == 0) {
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x178, 0, 0xfu);                               // :1174-1176
  }
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, RkgDispHdptxCmnTail[RKG_DISP_PHY_TAIL_ENTRY_BEFORE].Off,
                   RkgDispHdptxCmnTail[RKG_DISP_PHY_TAIL_ENTRY_BEFORE].Val, 0);          // 0x17C
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x190, Cfg->SdmNumSign << 3, 1u << 3);           // SDM_NUM_SIGN
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x194, Cfg->SdmNum, 0);                          // CMN_REG0065
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x180, Cfg->SdmDeno, 0);                         // EDK2 顺序：num 先于 deno
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x1a4, Cfg->SdcN, 7u);                           // ROPLL_SDC_N
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x1b0, Cfg->SdcNum, 0);                          // CMN_REG006C
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x1c0, Cfg->SdcDeno, 0);                         // CMN_REG0070
  for (I = RKG_DISP_PHY_TAIL_MID_BEGIN; I <= RKG_DISP_PHY_TAIL_MID_END; I++) {           // 0x1AC、0x1CC-0x214
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, RkgDispHdptxCmnTail[I].Off, RkgDispHdptxCmnTail[I].Val, 0);
  }
  // 0x218 的读改写合成一笔：[7:4] 是 sdiv，[3:1] 是 PLL_PCG_CLK_SEL = (位深 − 8) / 2（8 位写 0、10 位写 1）。
  // 8 位的最终寄存器值与 EDK2 的两笔（先 sdiv、再把 CLK_SEL 写成 8<<1，掩码 [3:1] 后落在 0）逐位相同，
  // 所以合成一笔不改变 8 位路径（EDK2 PhyRockchipSamsungHdptxHdmi.c 的 PLL_PCG_CLK_SEL(8) 经
  // UPDATE(8,3,1) 落在 [3:1] 是 0；主线 phy-rockchip-samsung-hdptx.c 的 CLK_SEL = (bpc − 8) >> 1）。
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x218, (Cfg->Sdiv << 4) | (ClkSel << 1), 0xfeu);   // [7:1] 一次读改写
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x218, 1u, 1u);                                   // PLL_PCG_CLK_EN
  for (I = RKG_DISP_PHY_TAIL_PCG_AFTER + 1; I < RKG_DISP_PHY_COUNT(RkgDispHdptxCmnTail); I++) {   // 0x21C-0x26C
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, RkgDispHdptxCmnTail[I].Off, RkgDispHdptxCmnTail[I].Val, 0);
  }

  // 步骤 5/8：BIAS/BGR 开 → 放 init 复位 → PLL_EN → 放 cmn 复位（HdptxPostEnablePll :835-884；
  // 三处 10 µs 延时与 PHY_CLK_RDY 轮询由执行侧做，计划里没有）
  if (Step5At != NULL) {
    *Step5At = N;
  }
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_GRF, RKG_DISP_PHY_GRF_CON0,
                   RKG_DISP_PHY_GRF_I_BIAS_EN | RKG_DISP_PHY_GRF_I_BGR_EN,
                   RKG_DISP_PHY_GRF_I_BIAS_EN | RKG_DISP_PHY_GRF_I_BGR_EN);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_CRU, Hw->ResetInitOff, 0, Hw->ResetInitBit);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_GRF, RKG_DISP_PHY_GRF_CON0, RKG_DISP_PHY_GRF_I_PLL_EN,
                   RKG_DISP_PHY_GRF_I_PLL_EN);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_CRU, Hw->ResetModeOff, 0, Hw->ResetCmnBit);

#undef RKG_DISP_PHY_PUT
  return N;
}

// lane 相（步骤 6/8～7/8）的写入计划。前提：CMN 相已成功（PHY_CLK_RDY 就绪）。
// BitRateKhz 是本口这一模式的 TMDS 码率（kHz；8 位 = 像素时钟 × 10，10 位 = × 12.5）：它决定 LNTOP 0x804～0x814
// 写 1/10 还是 1/40 档，其余 81 笔与码率无关。码率 0 表示执行侧没有本口的记录（锁相环相没成功），返回 0、一笔不写。
static __inline uint32_t
RkgDispHdptxPhyLanePlan (const RKG_DISP_PORT_HW *Hw, uint32_t BitRateKhz, RKG_DISP_PHY_WRITE *Out, uint32_t Max)
{
  uint32_t N = 0;
  uint32_t Lane;
  uint32_t Base;
  uint32_t HighClk;

#define RKG_DISP_PHY_PUT(Space, Off, Val, Mask)                                                    \
  do {                                                                                             \
    if (!RkgDispHdptxPut(Out, Max, &N, (Space), (Off), (Val), (Mask))) {                            \
      return 0;                                                                                    \
    }                                                                                              \
  } while (0)

  if (BitRateKhz == 0u || !RkgDispHdptxPortUsable(Hw)) {
    return 0;
  }
  HighClk = RkgDispHdptxPhyLaneIs1_40(BitRateKhz);

  // 步骤 6/8：SB 块 + LNTOP（按码率选 1/10 或 1/40 档）+ 4 条 lane 两阶段（:1300-1401）
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x414, 0x00, 0);                                   // SB_REG0114
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x418, 0x00, 0);                                   // SB_REG0115
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x41c, 0x00, 0);                                   // SB_REG0116
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x420, 0x00, 0);                                   // SB_REG0117
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x800, 0x06, 0);                                   // LNTOP_REG0200
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x804, HighClk ? 0x00u : 0x07u, 0);                // LNTOP_REG0201
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x808, HighClk ? 0x00u : 0xc1u, 0);                // LNTOP_REG0202
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x80c, HighClk ? 0x0fu : 0xf0u, 0);                // LNTOP_REG0203
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x810, HighClk ? 0xffu : 0x7cu, 0);                // LNTOP_REG0204
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x814, HighClk ? 0xffu : 0x1fu, 0);                // LNTOP_REG0205
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x818, 0x07, 0);                                   // LNTOP_REG0206
  for (Lane = 0; Lane < 4; Lane++) {                                                       // 第一阶段（+0x400 步进）
    Base = 0xC00u + Lane * 0x400u;
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x00c, 0x0c, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x01c, 0x20, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x028, 0x17, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x02c, 0x77, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x030, 0x77, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x034, 0x77, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x038, 0x38, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x040, 0x03, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x044, 0x0f, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x048, 0x00, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x058, 0x02, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x06c, 0x01, 0);
    // LANE_REG(n1e)：线对间偏斜，按 BSP 的 TMDS lane 序列写 0x02 / 0x02 / 0x02 / 0x0a（原文注释 "Keep Inter-Pair
    // Skew in the limits"）[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:840-845]。
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x078, (Lane == 3) ? 0x0au : 0x02u, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x07c, 0x15, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x080, 0xa0, 0);
  }
  for (Lane = 0; Lane < 4; Lane++) {                                                       // 第二阶段（:1390-1401）
    Base = 0xC00u + Lane * 0x400u;
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x00c, 0x2f, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x014, 0x03, 0);
    RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, Base + 0x018, 0x1c, 0);
  }

  // 步骤 7/8：放 lane 复位 → BIAS/BGR 再写一次（EDK2 原样，幂等）→ LNTOP lane 全使能（:1257-1277）
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_CRU, Hw->ResetModeOff, 0, Hw->ResetLaneBit);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_GRF, RKG_DISP_PHY_GRF_CON0,
                   RKG_DISP_PHY_GRF_I_BIAS_EN | RKG_DISP_PHY_GRF_I_BGR_EN,
                   RKG_DISP_PHY_GRF_I_BIAS_EN | RKG_DISP_PHY_GRF_I_BGR_EN);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x81c, 0x0f, 0);                                   // LNTOP_REG0207

#undef RKG_DISP_PHY_PUT
  return N;
}

// 关断计划（失败收口、停止清理、显示器关闭共用），按 BSP rk_hdptx_phy_disable 的顺序逐笔按原样写
// [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1208-1231]：
//   1. APB 复位脉冲：CRU SOFTRST_CON72 本口位置位 → 等 20 µs → 放开（三项，见 RkgDispHdptxPutApbPulse）；
//   2. LNTOP_REG(0207) = 0，关四条 lane；
//   3. LANE_REG(0300) = 0x82、SB_REG(010f) = 0xc1、SB_REG(0110) = 0x01；
//   4. 四条 lane 的 LANE_REG(0301/0401/0501/0601) = 0x80；
//   5. 置复位：lane → cmn → init，每个一笔；
//   6. GRF CON0 清 PLL_EN、BIAS_EN、BGR_EN。
// 偏移 = 寄存器号 × 4（BSP HDPTX_REG，:40-50）：0207 → 0x81C、0300 → 0xC00、010f → 0x43C、0110 → 0x440、
// 0301 / 0401 / 0501 / 0601 → 0xC04 / 0x1004 / 0x1404 / 0x1804。
// 第 2～4 步写入的值不留到下一次点亮：锁相环相的步骤 2 先给 APB 一个脉冲，PHY 的寄存器回到缺省值。
// GRF 的三个使能由锁相环相的步骤 2 与 5 重新写。回项数（15，其中一项是延时）；容量不够或端口表项不合格返回 0。
#define RKG_DISP_PHY_DISABLE_WRITES 15u
static __inline uint32_t
RkgDispHdptxDisablePlan (const RKG_DISP_PORT_HW *Hw, RKG_DISP_PHY_WRITE *Out, uint32_t Max)
{
  uint32_t N = 0;

#define RKG_DISP_PHY_PUT(Space, Off, Val, Mask)                                                    \
  do {                                                                                             \
    if (!RkgDispHdptxPut(Out, Max, &N, (Space), (Off), (Val), (Mask))) {                            \
      return 0;                                                                                    \
    }                                                                                              \
  } while (0)

  if (!RkgDispHdptxPortUsable(Hw)) {
    return 0;
  }
  if (!RkgDispHdptxPutApbPulse(Hw, Out, Max, &N)) {
    return 0;
  }
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x81c, 0x00, 0);                                   // LNTOP_REG(0207)
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0xc00, 0x82, 0);                                   // LANE_REG(0300)
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x43c, 0xc1, 0);                                   // SB_REG(010f)
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x440, 0x01, 0);                                   // SB_REG(0110)
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0xc04, 0x80, 0);                                   // LANE_REG(0301)
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x1004, 0x80, 0);                                  // LANE_REG(0401)
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x1404, 0x80, 0);                                  // LANE_REG(0501)
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_PHY, 0x1804, 0x80, 0);                                  // LANE_REG(0601)
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_CRU, Hw->ResetModeOff, Hw->ResetLaneBit, Hw->ResetLaneBit);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_CRU, Hw->ResetModeOff, Hw->ResetCmnBit, Hw->ResetCmnBit);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_CRU, Hw->ResetInitOff, Hw->ResetInitBit, Hw->ResetInitBit);
  RKG_DISP_PHY_PUT(RKG_DISP_PHY_SP_GRF, RKG_DISP_PHY_GRF_CON0, 0,
                   RKG_DISP_PHY_GRF_I_PLL_EN | RKG_DISP_PHY_GRF_I_BIAS_EN | RKG_DISP_PHY_GRF_I_BGR_EN);

#undef RKG_DISP_PHY_PUT
  return N;
}

// ---- 执行入口（只有驱动侧用；主机单测不包含这一段） -----------------------------------------------------------------
#endif  // DISPOUT_HDPTX_H

// 执行入口段另有守卫：纯函数段可能经 dispout_calc.h 先于 dispout.h 的 RKG_DISP 被包含，这一段的原型用
// PRKG_DISP，要等 dispout.h 定义了 RKG_DISP_CTX_DECLARED 之后再包含本头时才展开。
#if defined(_NTDDK_) && defined(RKG_DISP_CTX_DECLARED) && !defined(DISPOUT_HDPTX_KERNEL_H)
#define DISPOUT_HDPTX_KERNEL_H

#include "rk3588gpu.h"

// 初始化本口 PHY 的锁相环部分（步骤 2/8～5/8：复位置位、CMN 块、表项、BIAS/BGR、放复位、轮询 PHY_CLK_RDY）。
// BitRateKhz 是本口当前模式的 TMDS 码率（kHz；8 位 = 像素时钟 × 10，10 位 = × 12.5），Bpc 是线路位深
//（8 或 10，只影响 0x218 的 [3:1]）。参数由 RkgDispHdptxRopllFromBitRate 算（dispout_pll.c 的表与算式按码率取档）。
// 成功返回 TRUE（PHY_CLK_RDY 就绪已写日志）；失败返回 FALSE（已按关断计划关断、已写日志）。每一步写之前
// 已经 GpuLog 并 GpuLogPersist 落盘：停止响应时文件末行就是出错前的那一步。PASSIVE，调用方持 Disp->Lock。
// EDK2 的 DwHdmiQpSetup 把 HDMI 控制器配置放在锁相环与 lane 之间（DwHdmiQpLib.c），所以本函数只到
// 锁相环为止；控制器配置夹在本函数与 LaneInit 之间。
BOOLEAN RkgDispHdptxPhyCmnInit(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t BitRateKhz,
                               _In_ uint32_t Bpc);

// 初始化本口 PHY 的 lane 部分（步骤 6/8～8/8：SB、LNTOP、4 条 lane 两阶段、放 lane 复位、轮询
// PHY_RDY | PLL_LOCK_DONE）。前提：PhyCmnInit 已成功——本口的 TMDS 码率由锁相环相成功时按口记下，lane 相取它选
// 1/10 还是 1/40 档；没有记录（锁相环相没成功或复位已重新置位）时判失败、写原因、一笔不写。失败返回 FALSE
// （已按关断计划关断、已写日志）。
BOOLEAN RkgDispHdptxPhyLaneInit(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// 第一个口按快照写回时用。两相连跑（同点亮序列的 CmnInit → 控制器配置 → LaneInit），按 PixelClockKhz（快照时的像素时钟）重走一遍：
// 复位置位 → 锁相环重配 → 等 PHY_CLK_RDY → lane → 放 lane 复位 → 等 PHY_RDY | PLL_LOCK_DONE。Where 是日志里的
// 来源标记（stop / commit-fail / retry）。lane 相的时钟档同样按这次锁相环相记下的码率选：开发板实测快照时钟
// 148 500 kHz 时走 1/10 档。失败返回 FALSE：三个复位已重新
// 置位，另写一行 E（哪一步、GRF STATUS 读到的值与期望值）。PASSIVE；调用方持 Disp->Lock，或在两条线程都已停的
// 停止路径上。
BOOLEAN RkgDispHdptxPhyRelock(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t PixelClockKhz,
                              _In_ PCSTR Where);

// 锁相环与 lane 已成功、后续步骤（控制器配置等）失败时调用：按关断计划关 lane、置三个复位、关 GRF 三个使能。
// 本次启动没放开过复位时是空操作。
VOID RkgDispHdptxPhyAbort(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// 停止设备时清理：本次启动放开过本口 PHY 的复位就按关断计划关断；没放开过就什么都不做。幂等。
VOID RkgDispHdptxStopCleanup(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// 查询本次启动是否放开过本口 PHY 的复位（StopCleanup 的状态；测试与诊断用）。
BOOLEAN RkgDispHdptxResetsReleased(_In_ PRKG_DISP Disp, _In_ ULONG Port);

// 只读一次本口 HDPTX GRF 的 CON0（`RKG_DISP_PHY_GRF_CON0`），只用来判 `I_PLL_EN`。映射本口 `HdptxGrfPa` 一页、
// 读一个字、立即解映射：不写任何寄存器，不改快照项表。端口越界、表项没有这个 GRF 页或映射失败时返回 FALSE
// （*Val 不动）。PASSIVE（映射要睡眠）。
BOOLEAN RkgDispHdptxGrfCon0(_In_ ULONG Port, _Out_ PULONG Val);

#endif // _NTDDK_
