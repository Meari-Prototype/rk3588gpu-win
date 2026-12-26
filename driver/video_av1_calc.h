// video_av1_calc.h：AV1 解码单元（VDPU981）与它的 Verisilicon IOMMU 的纯逻辑——ACPI 资源表里 AV1 两块窗口的识别、
//   AV1 电源域（PD_AV1）与 CRU 的快照、解码与两项判定（能否为 AV1 上电、能否访问 AV1）、上电与下电的步骤表、
//   经复位线的复位表。两块窗口的基址与最小长度登记在 video_calc.h 的已知视频窗口表（RKG_VID_WIN_AV1_*）。
//   只计算、不访问硬件：输入是 ACPI 翻译后的资源表、寄存器快照里的值与执行器回调读到的值，输出识别结果、判定
//   结果与要写的寄存器内容，device.c 与 video_av1_hw.c 调用；test\hosttest_core.c 直接包含本文件做单测
//   （run-core.ps1 只链接固定的几份 .c，所以纯函数一律放头文件）。PMU 与 CRU 的偏移与位见
//   docs\video\platform\power-clock\platform.md，判定项与步骤表见同目录 design.md，复位表见
//   docs\video\platform\reset\design.md；中断位、启动步骤与完成判定也在本文件，写法对照 video_calc.h 的同类各节。
// 文档：VID-PLAT-PWR、VID-MMU-VSI
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"   // RKG_DISP_RES / RKG_DISP_RES_MEMORY：与显示、vdec0 的窗口判定共用同一份描述符数组
#include "video_vsi_calc.h"   // RKG_VID_SP_VSI：探测单元 2 的读数表跨 AV1 解码器与 VSI IOMMU 两个窗口，
                              //   VSI 窗口的 Space 与寄存器偏移在那一头定义

// 执行器与判定的 Space 第 5 个取值：AV1 解码器窗口（RKG_VID_WIN_AV1_DEC_*）内的偏移。复位失败的分类、上电链的
//   读数核对与探测的读数表都用它
#define RKG_VID_SP_AV1DEC        4u

// 识别的输出。序号按资源描述符顺序从 1 起，与显示窗口日志里的 "resource %u" 同一计法。
typedef struct _RKG_VID_AV1_WIN_RES {
  uint32_t HaveDecoder;  // 1 = 认出 AV1 解码器窗口（基址与长度都满足），Pa/Len 有效
  uint32_t HaveMmu;      // 1 = 认出 AV1 的 VSI IOMMU 窗口（基址与长度都满足），MmuPa/MmuLen 有效
  uint32_t MemCount;     // 资源表里内存块总数
  uint32_t ShortIndex;   // 第一个基址在这两块之列但长度不足的内存块的序号；0 = 没有
  uint64_t Pa;           // 认出的 AV1 解码器基址
  uint32_t Len;          // 认出的 AV1 解码器长度
  uint64_t MmuPa;        // 认出的 VSI IOMMU 基址
  uint32_t MmuLen;       // 认出的 VSI IOMMU 长度
} RKG_VID_AV1_WIN_RES;

// 从第 8 块内存起按基址识别 AV1 的两块窗口。返回 1 = 至少认出一块；返回 0 = 一块都没有认出。
// 识别与忽略规则和 vdec0（video_calc.h 的 RkgVidCalcWinFromRes）相同：长度不足的块不识别、只写出位置（调用者记
// 一行日志）；同一基址出现多块时取第一块长度足够的，重复的忽略；基址不在两块之列的块这里不报，由 vdec0 的识别
// 按未知块报出，避免同一块写出两行。第 8 块之前的内存块不参与识别（前 7 块归显示判定）。
// 调用条件：与 RkgVidCalcWinFromRes 相同，输入是翻译后资源表的原样副本；数组为空或个数为 0 时返回 0，不越界读。
static __inline uint32_t
RkgVidAv1CalcWinFromRes (uint32_t Count, const RKG_DISP_RES *Res, RKG_VID_AV1_WIN_RES *Win)
{
  uint32_t I;
  uint32_t Mem = 0;

  Win->HaveDecoder = 0;
  Win->HaveMmu = 0;
  Win->MemCount = 0;
  Win->ShortIndex = 0;
  Win->Pa = 0;
  Win->Len = 0;
  Win->MmuPa = 0;
  Win->MmuLen = 0;
  if (Res == 0 || Count == 0) {
    return 0;
  }
  for (I = 0; I < Count; I++) {
    if (Res[I].Type != RKG_DISP_RES_MEMORY) {
      continue;                              // 中断等描述符不占内存块号
    }
    Mem++;
    if (Mem <= 1 + RKG_DISP_RES_WIN_TOTAL) {
      continue;                              // 前 7 块是 GPU 寄存器与显示窗口，归显示判定
    }
    if (Res[I].Pa == RKG_VID_WIN_AV1_DEC_PHYS) {
      if (Win->HaveDecoder != 0) {
        continue;                            // 解码器窗口重复出现：已认出长度足够的一块，重复的忽略
      }
      if (Res[I].Len < RKG_VID_WIN_AV1_DEC_LEN) {
        if (Win->ShortIndex == 0) {
          Win->ShortIndex = I + 1;           // 基址对上但长度不足：不识别，写出位置
        }
        continue;
      }
      Win->HaveDecoder = 1;
      Win->Pa = Res[I].Pa;
      Win->Len = Res[I].Len;
      continue;
    }
    if (Res[I].Pa == RKG_VID_WIN_AV1_MMU_PHYS) {
      if (Win->HaveMmu != 0) {
        continue;                            // VSI IOMMU 窗口重复出现：已认出长度足够的一块，重复的忽略
      }
      if (Res[I].Len < RKG_VID_WIN_AV1_MMU_LEN) {
        if (Win->ShortIndex == 0) {
          Win->ShortIndex = I + 1;           // 基址对上但长度不足：不识别，写出位置
        }
        continue;
      }
      Win->HaveMmu = 1;
      Win->MmuPa = Res[I].Pa;
      Win->MmuLen = Res[I].Len;
    }
  }
  Win->MemCount = Mem;
  return (Win->HaveDecoder != 0 || Win->HaveMmu != 0) ? 1u : 0u;
}

// ---- AV1 的 CRU 寄存器偏移与位 ----------------------------------------------------------------------------------------
// CRU 地址公式同 video_calc.h（CLKSEL_CON(n) = 0x300 + 4n、GATE_CON(n) = 0x800 + 4n、SOFTRST_CON(n) = 0xA00 + 4n）。
// 位与写协议的依据：docs\video\platform\power-clock\platform.md 的"AV1 的时钟与复位"一节。
//   aclk 组：CLKSEL_CON(163) [6:5] 选源（gpll、cpll、aupll）、[4:0] 分频（÷(n+1)）；pclk 组：[8:7] 选源
//   （clk_200m_src、clk_100m_src、clk_50m_src、xin24m），无分频位 [参考: ext-src/linux-mainline-video/drivers/clk/
//   rockchip/clk-rk3588.c:979-984、:438、:459]。
//   GATE_CON(68)：bit0 aclk_av1_root、bit1 aclk_av1_pre（链接 aclk_vdpu_root）、bit2 aclk_av1、bit3 pclk_av1_root、
//   bit4 pclk_av1_pre（链接 hclk_vdpu_root）、bit5 pclk_av1 [参考: clk-rk3588.c:2421-2443]。
//   SOFTRST_CON(68)：bit1 a_av1_biu、bit2 a_av1、bit4 p_av1_biu、bit5 p_av1 [参考: rst-rk3588.c:660-663]。
#define RKG_VID_CRU_SEL163       0x58Cu  // aclk_av1_root 与 pclk_av1_root 的选源与分频
#define RKG_VID_CRU_GATE68       0x910u  // AV1 的六个门控（bit0～5，位为 1 = 时钟停止）
#define RKG_VID_CRU_RST68        0xB10u  // AV1 的四根复位线（bit1、2、4、5，位为 1 = 复位保持）

#define RKG_VID_AV1_GATES        0x0000003Fu   // 六个门控的掩码（GATE_CON(68) bit0～5）
#define RKG_VID_AV1_RST_LINES    0x00000024u   // 复位表拉住的两位：bit2（a_av1）与 bit5（p_av1），厂商的写法；
                                               //   bit1、bit4 的 BIU 两根不拉（对照 video_calc.h 的 RKG_VID_CRU_RST40_LINES）
#define RKG_VID_AV1_RST_ALL      0x00000036u   // 四根复位线的掩码：bit1、2、4、5（含 BIU 的两根），"能否访问 AV1"
                                               //   第 5 项的判定用（四根全为 0 才能访问）
#define RKG_VID_AV1_RST68_HOLD   0x00240024u   // 拉住两根：写使能 0x0024、数据 0x0024
#define RKG_VID_AV1_RST68_REL    0x00240000u   // 撤销两根：只写写使能，数据为 0
#define RKG_VID_AV1_REPAIR_BIT   0x00000800u   // 0x290 bit11：PD_AV1 已上电且修复完成
#define RKG_VID_PD_VDPU_REPAIR_BIT 0x00000200u // 0x290 bit9：PD_VDPU 已上电且修复完成（能否为 AV1 上电的判定用）
#define RKG_VID_AV1_REQ_BIT      0x00000200u   // 0x10C/0x118/0x120 的 bit9：空闲请求、应答与状态
#define RKG_VID_AV1_VDPU_REQ_BIT 0x00000100u   // 0x120 bit8：PD_VDPU 的总线空闲位（能否为 AV1 上电的判定用）
#define RKG_VID_AV1_MEM_BIT      0x00100000u   // 0x1F0/0x1F8 bit20：内存电源链与内存状态
#define RKG_VID_AV1_PWR_BIT      0x00001000u   // 0x14C bit12：写 1 断电

// PMU 与 CRU 的写值（写使能在高 16 位，整字直写）。上电写 0x14C ← 0x10000000（写使能 bit28、数据 bit12 = 0）、
//   断电写 0x10001000；空闲请求写 0x10C ← 0x02000200、撤销写 0x02000000；内存复位写 0x1A0 ← 0x10001000（断内存电）
//   再 0x10000000（上电）。同值也用于 0x1A0：mem_pwr 的位号与 pwr 相同（platform.md 的 PMU 表）
#define RKG_VID_AV1_PWR_ON       0x10000000u
#define RKG_VID_AV1_PWR_OFF      0x10001000u
#define RKG_VID_AV1_REQ_REQ      0x02000200u
#define RKG_VID_AV1_REQ_REL      0x02000000u

// 目标选源与分频（上电表第 2 步写 CLKSEL_CON(163)，一笔整字）：aclk_av1_root = GPLL ÷ 3 = 396 MHz（GPLL 1188 MHz，
//   分频字段写 2，选源写 0 = GPLL）、pclk_av1_root = clk_200m_src = 198 MHz（选源写 0，无分频位）。都不高于设备树
//   上限 400 MHz [参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1464-1476]。
//   写使能 0x01FF 盖住 [8:0] 的三个字段，同一寄存器的其余位不变
#define RKG_VID_AV1_ACLK_DIV     2u                      // 分频字段：÷(2+1) = 3
#define RKG_VID_AV1_SEL163_WR    0x01FF0002u             // 写值：写使能 0x01FF、字段 0x002
#define RKG_VID_AV1_SEL163_MASK  0x000001FFu             // 读回核对的掩码（三个字段）
#define RKG_VID_AV1_SEL163_VAL   0x00000002u             // 掩码下的期望值
#define RKG_VID_AV1_ACLK_KHZ     (RKG_VID_GPLL_KHZ / 3u) // 396000：目标频率（GPLL 可用时）
#define RKG_VID_AV1_PCLK_KHZ     198000u                 // clk_200m_src（开发板实测，固定源表）

// 门控与写值的门控三笔（上电第 1、3 步与下电第 3 步共用）
#define RKG_VID_AV1_GATE68_CLOSE 0x003F003Fu             // 关闭六个门控：写使能 0x003F、数据 0x003F
#define RKG_VID_AV1_GATE68_OPEN  0x003F0000u             // 打开六个门控：写使能 0x003F、数据 0

// ---- AV1 快照：17 个 32 位寄存器，顺序固定 ----------------------------------------------------------------------------
// 复用 vdec0 快照（RKG_VID_SNAP）的 9 个 PMU 寄存器（两组在常开域、寄存器同名同义），另读 AV1 专用的四个 CRU
//   寄存器（SEL163、GATE44、GATE68、RST68）；GPLL 的四个寄存器与 vdec0 的 GPLL 段相同，"能否为 AV1 上电"的
//   第 4 项（GPLL 可用）要用，一并放进本结构。结构另立，不改 RKG_VID_SNAP。GATE44 是 vdec0 与 AV1 共用的
//   VDPU 根时钟门控：aclk_av1_pre 链接 aclk_vdpu_root、pclk_av1_pre 链接 hclk_vdpu_root，"能否访问 AV1"要检查
//   它的 bit0 与 bit2。
typedef struct _RKG_VID_AV1_SNAP {
  uint32_t Valid;               // 1 = 已从硬件读出；0 = PMU 或 CRU 没有映射，其余字段无意义
  /* PMU（9 个，与 RKG_VID_SNAP 同名同义） */
  uint32_t Req;                 // 0x10C
  uint32_t Ack;                 // 0x118
  uint32_t Idle;                // 0x120
  uint32_t Pwr;                 // 0x14C
  uint32_t Status;              // 0x180（PD_AV1 没有 status 位，快照带上保持与 vdec0 同序）
  uint32_t MemPwr;              // 0x1A0
  uint32_t Chain;               // 0x1F0
  uint32_t MemStatus;           // 0x1F8
  uint32_t Repair;              // 0x290
  /* AV1 的 CRU（4 个） */
  uint32_t Sel163;              // CLKSEL_CON(163)
  uint32_t Gate44;              // GATE_CON(44)（VDPU 根时钟，两个域共用）
  uint32_t Gate68;              // GATE_CON(68)
  uint32_t Rst68;               // SOFTRST_CON(68)
  /* GPLL（4 个，与 RKG_VID_SNAP 同名同义） */
  uint32_t GpllCon0;            // GPLL_CON0
  uint32_t GpllCon1;            // GPLL_CON1
  uint32_t GpllCon2;            // GPLL_CON2
  uint32_t ModeCon0;            // MODE_CON0
} RKG_VID_AV1_SNAP;

// 快照的寄存器个数（平铺出参的大小，探测的出参布局按它定）；平铺顺序与上面的声明顺序一致
#define RKG_VID_AV1_SNAP_REGS    17u

static __inline void
RkgVidAv1SnapFlatten (const RKG_VID_AV1_SNAP *Snap, uint32_t *Out)
{
  Out[0] = Snap->Req;            Out[1] = Snap->Ack;         Out[2] = Snap->Idle;
  Out[3] = Snap->Pwr;            Out[4] = Snap->Status;      Out[5] = Snap->MemPwr;
  Out[6] = Snap->Chain;          Out[7] = Snap->MemStatus;   Out[8] = Snap->Repair;
  Out[9] = Snap->Sel163;         Out[10] = Snap->Gate44;     Out[11] = Snap->Gate68;
  Out[12] = Snap->Rst68;
  Out[13] = Snap->GpllCon0;      Out[14] = Snap->GpllCon1;   Out[15] = Snap->GpllCon2;
  Out[16] = Snap->ModeCon0;
}

// AV1 快照的 17 个寄存器（video_calc.h 的 RkgVidSnapRdTab 按它读），次序同 RKG_VID_AV1_SNAP 的字段
static const RKG_VID_SNAP_REG RkgVidAv1SnapRegs[RKG_VID_AV1_SNAP_REGS] = {
  { RKG_VID_SP_PMU, RKG_VID_PMU_REQ },       { RKG_VID_SP_PMU, RKG_VID_PMU_ACK },
  { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },      { RKG_VID_SP_PMU, RKG_VID_PMU_PWR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_STATUS },    { RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN },     { RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS },
  { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL163 },    { RKG_VID_SP_CRU, RKG_VID_CRU_GATE44 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE68 },    { RKG_VID_SP_CRU, RKG_VID_CRU_RST68 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0 }, { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2 }, { RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0 },
};
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_AV1_SNAP) == (1u + RKG_VID_AV1_SNAP_REGS) * sizeof(uint32_t),
                      "RkgVidAv1SnapRegs lists every register of RKG_VID_AV1_SNAP in field order");

// GPLL 的频率与核对：与 vdec0 同一组寄存器、同一算法，复用 video_calc.h 的 RkgVidGpll（它只读四个 GPLL 字段）
static __inline void
RkgVidAv1Gpll (const RKG_VID_AV1_SNAP *Snap, RKG_VID_GPLL *Out)
{
  RKG_VID_SNAP V;

  V.GpllCon0 = Snap->GpllCon0;
  V.GpllCon1 = Snap->GpllCon1;
  V.GpllCon2 = Snap->GpllCon2;
  V.ModeCon0 = Snap->ModeCon0;
  RkgVidGpll(&V, Out);
}

// GATE_CON(68) 第 Idx 位（0～5 对应 bit0～5）的时钟是否打开：门控位为 0 = 打开
static __inline uint32_t
RkgVidAv1GateOn (const RKG_VID_AV1_SNAP *Snap, uint32_t Idx)
{
  if (Snap->Valid == 0u) {
    return 0u;
  }
  return (~Snap->Gate68 >> Idx) & 1u;
}

// SOFTRST_CON(68) 第 Idx 根（0～3 对应 bit1、2、4、5）是否保持着
static __inline uint32_t
RkgVidAv1RstHeld (const RKG_VID_AV1_SNAP *Snap, uint32_t Idx)
{
  static const uint8_t Bit[4] = { 1u, 2u, 4u, 5u };

  if (Snap->Valid == 0u) {
    return 1u;
  }
  return (Snap->Rst68 >> Bit[Idx]) & 1u;
}

// ---- AV1 的两个根时钟：源、分频与频率 ---------------------------------------------------------------------------------
// 与 vdec0 的十时钟同一套结构（RKG_VID_CLK、RKG_VID_CLKSRC_*、RkgVidClkSrcKhz 复用）：解码选源寄存器里有字段的
//   时钟。CLKSEL_CON(163) 只定义两个：aclk_av1_root（[6:5] 选源 gpll/cpll/aupll、[4:0] 分频）与 pclk_av1_root
//   （[8:7] 选源，无分频位）；两个 _pre 与两个设备时钟挂在根时钟下，没有自己的字段，门控的开关用 RkgVidAv1GateOn
//   解 [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:979-984、:2421-2443]
#define RKG_VID_AV1_CLK_COUNT    2u

// SrcLo/SrcW、DivLo/DivW 是选源与分频字段的最低位与位数（0 宽 = 没有该字段）；GateBit 是 GATE_CON(68) 的门控位
typedef struct _RKG_VID_AV1_CLK_DESC {
  const char *Name;
  uint8_t  SrcLo;
  uint8_t  SrcW;
  uint8_t  DivLo;
  uint8_t  DivW;
  uint8_t  GateBit;
} RKG_VID_AV1_CLK_DESC;

static const RKG_VID_AV1_CLK_DESC RkgVidAv1ClkDesc[RKG_VID_AV1_CLK_COUNT] = {
  /* 0 aclk_av1_root */ { "aclk_av1_root", 5u, 2u, 0u, 5u, 0u },
  /* 1 pclk_av1_root */ { "pclk_av1_root", 7u, 2u, 0u, 0u, 3u },
};

// 选源编码 → RKG_VID_CLKSRC_*，每行按该时钟选源字段的取值顺序。aclk 的第 4 种编码时钟驱动没有定义（gpll_cpll_aupll_p
//   只有三个父时钟），解码为 UNKNOWN；pclk 的四种按 mux_200m_100m_50m_24m_p
static const uint8_t RkgVidAv1ClkMux[RKG_VID_AV1_CLK_COUNT][4] = {
  /* 0 aclk_av1_root */ { RKG_VID_CLKSRC_GPLL,  RKG_VID_CLKSRC_CPLL,  RKG_VID_CLKSRC_AUPLL, RKG_VID_CLKSRC_UNKNOWN },
  /* 1 pclk_av1_root */ { RKG_VID_CLKSRC_200M,  RKG_VID_CLKSRC_100M,  RKG_VID_CLKSRC_50M,   RKG_VID_CLKSRC_XIN24M },
};

// 解码两个根时钟。Gpll 传 RkgVidAv1Gpll 的结果；Clks 是 RKG_VID_CLK[RKG_VID_AV1_CLK_COUNT]，顺序与 RkgVidAv1ClkDesc 相同
static __inline void
RkgVidAv1Clks (const RKG_VID_AV1_SNAP *Snap, const RKG_VID_GPLL *Gpll, RKG_VID_CLK *Clks)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_AV1_CLK_COUNT; I++) {
    const RKG_VID_AV1_CLK_DESC *D = &RkgVidAv1ClkDesc[I];
    uint32_t Src = RkgVidAv1ClkMux[I][RkgVidClkField(Snap->Sel163, D->SrcLo, D->SrcW)];
    uint32_t Khz = (Src == RKG_VID_CLKSRC_GPLL) ? Gpll->Khz : RkgVidClkSrcKhz[Src];

    Clks[I].Name = D->Name;
    Clks[I].Src = Src;
    Clks[I].Div = RkgVidClkField(Snap->Sel163, D->DivLo, D->DivW) + 1u;
    Clks[I].Khz = Khz / Clks[I].Div;
    Clks[I].GateOn = (Snap->Valid == 0u) ? 0u : ((~Snap->Gate68 >> D->GateBit) & 1u);
  }
}

// ---- "能否为 AV1 上电"与"能否访问 AV1"两项判定 -----------------------------------------------------------------------
// 判定项与顺序按 docs\video\platform\power-clock\design.md 的 AV1 一节；结果结构、失败填法与"同一原因只写第一次"
//   的记法复用 video_calc.h 的 RKG_VID_CHK、RkgVidChkFail 与 RkgVidChkLogAgain（Space 用 RKG_VID_SP_PMU 与
//   RKG_VID_SP_CRU，偏移按各自的基址算）。返回 1 = 全部满足；返回 0 = Fail 填第一个不满足的项。
// 能否为 AV1 上电（调用前提：vdec0 的上电链已完成，本判定只核对 PMU 的状态）：
//   1. 快照有效；2. PD_VDPU 已上电且撤出空闲（0x290 bit9 为 1、0x120 bit8 为 0）；
//   3. PD_AV1 已断电（0x14C bit12 为 1，且 0x290 bit11 为 0）；4. GPLL 可用（PLL 模式、k 为 0、1188 MHz）。
static __inline uint32_t
RkgVidAv1CanPowerOn (const RKG_VID_AV1_SNAP *Snap, RKG_VID_CHK *Fail)
{
  RKG_VID_GPLL G;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Repair & RKG_VID_PD_VDPU_REPAIR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_AV1_VDPU_REQ_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Pwr & RKG_VID_AV1_PWR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Repair & RKG_VID_AV1_REPAIR_BIT) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  RkgVidAv1Gpll(Snap, &G);
  if (G.Mode != RKG_VID_GPLL_MODE_PLL) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0, Snap->ModeCon0);
  }
  if ((Snap->GpllCon2 & 0xFFFFu) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2, Snap->GpllCon2);
  }
  if (G.Khz != RKG_VID_GPLL_KHZ) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0, Snap->GpllCon0);
  }
  return 1u;
}

// 能否访问 AV1（上电表完成之后、读 AV1 解码器或 VSI IOMMU 的任何寄存器之前重读快照做本判定，不通过时不读）：
//   1. 0x290 bit11 为 1（PD_AV1 已上电）；2. 0x120 bit9 为 0（总线已撤出空闲）；
//   3. GATE_CON(68) 的 bit0～5 为 0（六个门控已打开）；4. GATE_CON(44) 的 bit0 与 bit2 为 0
//   （aclk_vdpu_root 与 hclk_vdpu_root 已打开，两根链接门控挂在这两个根时钟下）；
//   5. SOFTRST_CON(68) 的 bit1、2、4、5 为 0（四根复位线都没有拉着）。
static __inline uint32_t
RkgVidAv1CanAccess (const RKG_VID_AV1_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if ((Snap->Valid == 0u) || ((Snap->Repair & RKG_VID_AV1_REPAIR_BIT) == 0u)) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_AV1_REQ_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate68 & RKG_VID_AV1_GATES) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, Snap->Gate68);
  }
  if ((Snap->Gate44 & 0x00000005u) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Rst68 & RKG_VID_AV1_RST_ALL) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, Snap->Rst68);
  }
  return 1u;
}

// ---- 上电与下电的步骤表 ----------------------------------------------------------------------------------------------
// 表按 docs\video\platform\power-clock\design.md 的 AV1 两张表逐值生成，是纯代码，执行器 RkgVidSeqRun 原样复用
//   （video_seq_calc.h）：经 RKG_VID_SEQ_CB 的四个回调访问寄存器，主机单测用模拟寄存器运行同一份代码。每笔写都是
//   整字直写，不读改写，不写表外的位。调用前提："能否为 AV1 上电"判定已通过，且 vdec0 的上电链已完成
//   （GATE_CON(44) 的 bit0、bit2 已打开，本表不写 GATE_CON(44) 与 GATE_CON(40)、(45)）。
// 上电入口 RkgVidUnitPowerOn、下电入口 RkgVidUnitPowerOff 在 video_av1_hw.c：做两项判定、提供 MMIO
//   回调、写前落盘并维护"失效"状态，本文件不管设备。
#define RKG_VID_REC_AV1          3u      // 上电第 4 步记录：0x1F8 bit20（记录号顺延 video_calc.h 的 1、2）

// 上电表（design.md 的"AV1 上电"，8 个设计步 15 个子步）。第 6 步的内存复位子步挂第 4 步的记录。
//   读回核对按"判定"列：第 1、3 步核对 bit0～5 全为 1 / 全为 0，第 2 步核对写使能内的字段等于目标
static const RKG_VID_SEQ_STEP RkgVidAv1SeqUp[] = {
  /* 1 关闭将要改动的门控（六个门控只服务 AV1，"能否为 AV1 上电"已确认 PD_AV1 断电）：读回 bit0～5 全为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE68, RKG_VID_AV1_GATE68_CLOSE, RKG_VID_AV1_GATES,
     RKG_VID_AV1_GATES },
  /* 2 写选源与分频：aclk_av1_root = GPLL÷3 = 396 MHz、pclk_av1_root = clk_200m_src = 198 MHz；读回字段等于目标 */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL163, RKG_VID_AV1_SEL163_WR, RKG_VID_AV1_SEL163_MASK,
     RKG_VID_AV1_SEL163_VAL },
  /* 3 打开 PD_AV1 切换期间的时钟：读回 bit0～5 全为 0（两个 VDPU 根时钟已由 vdec0 的上电链打开，链在它们上面） */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE68, RKG_VID_AV1_GATE68_OPEN, RKG_VID_AV1_GATES, 0u },
  /* 4 记录 PD_AV1 的内存状态：0x1F8 bit20 为 0（内存仍上电）时执行第 6 步 */
  {  4, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_REC_AV1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_AV1_MEM_BIT, 0u },
  /* 5 PD_AV1 上电（判定列无） */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_AV1_PWR_ON, 0u, 0u },
  /* 6 PD_AV1 内存复位：等链上电、延时 20 µs、断内存电再上电，各 10 ms */
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_AV1, RKG_VID_PMU_CHAIN,     RKG_VID_AV1_MEM_BIT,
     RKG_VID_AV1_MEM_BIT, 0u },
  {  6, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_REC_AV1, 0u,                    20u, 0u, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_AV1, RKG_VID_PMU_MEMPWR,    RKG_VID_AV1_PWR_OFF, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_AV1, RKG_VID_PMU_MEMSTATUS, RKG_VID_AV1_MEM_BIT,
     RKG_VID_AV1_MEM_BIT, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_AV1, RKG_VID_PMU_MEMPWR,    RKG_VID_AV1_PWR_ON, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_AV1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_AV1_MEM_BIT, 0u },
  /* 7 等 PD_AV1 上电：0x290 bit11 为 1，10 ms */
  {  7, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, RKG_VID_AV1_REPAIR_BIT, RKG_VID_AV1_REPAIR_BIT, 0u },
  /* 8 撤销 PD_AV1 的空闲请求：等 0x118 bit9 为 0，再等 0x120 bit9 为 0，各 10 ms */
  {  8, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL, 0u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  0u, RKG_VID_AV1_REQ_BIT, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_AV1_REQ_BIT, 0u },
};

// 下电表（design.md 的"AV1 下电"，3 个设计步 6 个子步）。本表在 vdec0 的下电链之前执行：PD_VDPU 仍上电、
//   它的时钟仍打开，本表不写 GATE_CON(44)。第 1 步等不到空闲时按 vdec0 的同一规则不断电（返回失败、保留现场）
static const RKG_VID_SEQ_STEP RkgVidAv1SeqDown[] = {
  /* 1 请求 PD_AV1 总线空闲：等 0x118 bit9 为 1，再等 0x120 bit9 为 1，各 10 ms */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REQ, 0u, 0u },
  {  1, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  RKG_VID_AV1_REQ_BIT, RKG_VID_AV1_REQ_BIT, 0u },
  {  1, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, RKG_VID_AV1_REQ_BIT, RKG_VID_AV1_REQ_BIT, 0u },
  /* 2 PD_AV1 断电：等 0x290 bit11 为 0，10 ms */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_AV1_PWR_OFF, 0u, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, RKG_VID_AV1_REPAIR_BIT, 0u },
  /* 3 关闭 AV1 的六个门控：读回 bit0～5 全为 1 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE68, RKG_VID_AV1_GATE68_CLOSE, RKG_VID_AV1_GATES,
     RKG_VID_AV1_GATES },
};

#define RKG_VID_AV1_SEQ_UP_COUNT   ((uint32_t)(sizeof(RkgVidAv1SeqUp) / sizeof(RkgVidAv1SeqUp[0])))     // 15 个子步
#define RKG_VID_AV1_SEQ_DOWN_COUNT ((uint32_t)(sizeof(RkgVidAv1SeqDown) / sizeof(RkgVidAv1SeqDown[0]))) // 6 个子步

// 写前通知的序列名（RkgVidSeqStepName 按它取，video_av1_hw.c 的 AV1 描述引用）：上电失败后的回退来自下电表，上电这一趟
//   里改称 av1-rollback；其余步骤表（上电、复位、VSI 分页）用上下文的序列名
static const RKG_VID_SEQ_NAME RkgVidAv1SeqNames[] = {
  { RkgVidAv1SeqDown, RKG_VID_AV1_SEQ_DOWN_COUNT, NULL, "av1-rollback" },
};
#define RKG_VID_AV1_SEQ_NAMES ((uint32_t)(sizeof(RkgVidAv1SeqNames) / sizeof(RkgVidAv1SeqNames[0])))

// 下电表中设计步号不小于 No 的第一个子步的下标（No 一定在 1～3 内；表按步号不减排列）
static __inline uint32_t
RkgVidAv1SeqDownFrom (uint32_t No)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_AV1_SEQ_DOWN_COUNT; I++) {
    if (RkgVidAv1SeqDown[I].No >= No) {
      return I;
    }
  }
  return 0u;
}

// 上电（含失败与回退，design.md 的"AV1 失败与回退"表）：先跑上电表；失败时按下电表的切片回退——
//   第 1～3 步失败只补下电第 3 步（关门控，还没有写 PMU），第 5～8 步失败从下电第 2 步起（先断 PD_AV1 的电再
//   关门控；刚上电、还没有访问者，不做空闲握手，对照 vdec0 上电第 5～8 步失败的回退）。回退也失败时返回 BROKEN，
//   调用者把状态记为"失效"。第 4 步是纯读不会失败；调用前提是"能否为 AV1 上电"判定已通过
static __inline uint32_t
RkgVidAv1SeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  uint32_t Rec[RKG_VID_REC_AV1 + 1u];
  uint32_t Beg;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_AV1] = 0u;
  if (RkgVidSeqRun(RkgVidAv1SeqUp, RKG_VID_AV1_SEQ_UP_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  Beg = (Fail->Step <= 3u) ? RkgVidAv1SeqDownFrom(3u) : RkgVidAv1SeqDownFrom(2u);
  if (RkgVidSeqRun(&RkgVidAv1SeqDown[Beg], RKG_VID_AV1_SEQ_DOWN_COUNT - Beg, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 下电：任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidAv1SeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_AV1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_AV1] = 0u;
  if (RkgVidSeqRun(RkgVidAv1SeqDown, RKG_VID_AV1_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// ---- AV1 的复位表 -----------------------------------------------------------------------------------------------------
// 表按 docs\video\platform\reset\design.md 的 AV1 一节逐值生成，执行器 RkgVidSeqRun 原样复用。走厂商的写法：先请求
//   总线空闲，拉住 bit2（a_av1）与 bit5（p_av1）两根复位线（BIU 的 bit1、bit4 不拉），5 µs 后撤销，撤销空闲请求
//   并等总线撤出空闲。没有软复位寄存器。调用前提："能否访问 AV1"判定已通过；复位之后 VSI 的
//   分页要关闭再打开，由调用者（video_av1_hw.c 的复位入口）接在表后。
#define RKG_VID_AV1_SEQ_RST_STEPS  9u   // 6 个设计步 9 个子步

static const RKG_VID_SEQ_STEP RkgVidAv1SeqRst[RKG_VID_AV1_SEQ_RST_STEPS] = {
  /* 1 请求 PD_AV1 总线空闲：等 0x118 bit9 为 1，再等 0x120 bit9 为 1，各 10 ms */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REQ, 0u, 0u },
  {  1, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  RKG_VID_AV1_REQ_BIT, RKG_VID_AV1_REQ_BIT, 0u },
  {  1, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, RKG_VID_AV1_REQ_BIT, RKG_VID_AV1_REQ_BIT, 0u },
  /* 2 拉住两根复位线，读回 bit2、bit5 为 1（写使能不含 BIU 的 bit1、bit4，也不含其余复位位） */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_HOLD, RKG_VID_AV1_RST_LINES,
     RKG_VID_AV1_RST_LINES },
  /* 3 延时 5 µs */
  {  3, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u },
  /* 4 撤销两根复位线（只写写使能），读回 bit2、bit5 为 0 */
  {  4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_REL, RKG_VID_AV1_RST_LINES, 0u },
  /* 5 撤销空闲请求（判定列无） */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL, 0u, 0u },
  /* 6 等撤出：等 0x118 bit9 为 0，再等 0x120 bit9 为 0，各 10 ms */
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  0u, RKG_VID_AV1_REQ_BIT, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_AV1_REQ_BIT, 0u },
};


// 复位（design.md 的 AV1 一节）：返回 1 = 完成；返回 0 = 停在失败步，Fail 填步号、寄存器组与偏移、期望值与最后读数。
//   第 2～4 步失败时两根复位线可能还拉着（第 4 步的撤销没有写成或没有读回通过）：先按第 4 步的写值撤销一次再返回，
//   不留单元在复位保持（对照 video_calc.h 的 RkgVidSeqResetHard 的同一做法；第 5、6 步失败时第 4 步已经把线撤销
//   并读回通过，不再补写）。第 1～4 步失败时第 5 步的撤销空闲请求也没有执行：再按第 5 步的写值撤销一次，不留
//   PD_AV1 的空闲请求挂着（厂商的复位不看空闲请求的结果，最后总会撤销它
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:861-880]）；次序与正常路径相同，
//   先撤销复位线、后撤销空闲请求。两笔撤销都不经执行器的步骤循环，直接走写回调，不等撤出
static __inline uint32_t
RkgVidAv1SeqReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_AV1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_AV1] = 0u;
  if (RkgVidSeqRun(RkgVidAv1SeqRst, RKG_VID_AV1_SEQ_RST_STEPS, Cb, Ctx, Rec, Fail) != 0u) {
    return 1u;
  }
  if (Fail->Step >= 2u && Fail->Step <= 4u) {  // 复位线拉住过：先撤销一次，SOFTRST_CON(68) 的两位回到 0
    Cb->Wr(Ctx, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_REL);
  }
  if (Fail->Step >= 1u && Fail->Step <= 4u) {  // 空闲请求发出过而第 5 步没有执行：撤销一次，0x10C 的 bit9 回到 0
    Cb->Wr(Ctx, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL);
  }
  return 0u;
}

// 复位入口（video_av1_hw.c 的 RkgVidAv1Reset）在复位表之后的失败位置：E 行与探测的出参阶段按它分类。"能否访问
//   AV1"的判定拒绝不算失败位置（不写任何寄存器，按 STATUS_DEVICE_NOT_READY 返回）
#define RKG_VID_AV1_RST_FAIL_ALLOC  0u   // 设备级空 VSI 目录的表页分配失败（没有失败步；主机的资源问题，不标"失效"）
#define RKG_VID_AV1_RST_FAIL_TBL    1u   // 复位表失败（第 2～4 步失败时表内已把复位线撤销一次）
#define RKG_VID_AV1_RST_FAIL_READ   2u   // 复位之后读 swreg0 得 0 或 0xFFFFFFFF（单元没有回到可编程状态）
#define RKG_VID_AV1_RST_FAIL_MMU    3u   // VSI 重新打开分页失败（先写 0x388 ← 0 关掉，再标"失效"）

// 复位失败的分类：只看失败点的寄存器组与步号。没有步号（设备级空目录的表页分配失败）算分配；解码器窗口是复位
//   之后读 swreg0 的核对；VSI 窗口是分页的重新打开；其余（PMU 与 CRU）是复位表。探测把它换成出参的失败阶段，
//   复位入口按它决定"失效"
static __inline uint32_t
RkgVidAv1RstKind (const RKG_VID_SEQ_FAIL *Fail)
{
  if (Fail->Step == 0u) {
    return RKG_VID_AV1_RST_FAIL_ALLOC;
  }
  if (Fail->Space == RKG_VID_SP_AV1DEC) {
    return RKG_VID_AV1_RST_FAIL_READ;
  }
  if (Fail->Space == RKG_VID_SP_VSI) {
    return RKG_VID_AV1_RST_FAIL_MMU;
  }
  return RKG_VID_AV1_RST_FAIL_TBL;
}

// 某一类复位失败是否把 AV1 标为"失效"（reset/design.md 的"失败处理"）：复位表、swreg0 核对与 VSI 打开分页失败
//   说明单元的状态不能信，标失效并保持"AV1 在运行"为假，本次加载期间不再为 AV1 上电；设备级空目录的表页分配
//   失败是主机的资源问题，不标失效（分页已关闭、标志为假，下一次复位或上电重试）
static __inline uint32_t
RkgVidAv1RstMarksBroken (uint32_t Kind)
{
  return (Kind == RKG_VID_AV1_RST_FAIL_ALLOC) ? 0u : 1u;
}

// ---- AV1 的中断位与认领（VID-PLAT-IRQ，docs\video\platform\interrupts\design.md 的 AV1 一节）--------------------------
// 按 interrupts/design.md 的 AV1 一节：AV1 的两路电平中断（VDPU981 的 SPI 108 与 VSI 的 SPI 109）进 GPU 的同一个
//   ISR，由 video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述调用 RkgVidAv1Isr，排在 vdec0 的分支（RkgVidIsr）
//   之后；RkgVidDpcAll 按 RkgVidDpcOrder 调用 RkgVidAv1Dpc，排在 RkgVidDpc 之后。ISR 只在
//   "AV1 在运行"为真时读解码器窗口的 swreg1 与 VSI 的 0x384，认领后清源，把读数用原子操作并进待处理位；DPC 取走位
//   之后按本段的解码表写日志与计数，同一原因只写第一次。本段是 ISR 与 DPC 共用的纯代码：认领判据、位解码、计数项
//   与上电链、下电链里标志、分页与 0x384 的先后（RkgVidAv1IrqOrderStep）；硬件侧在 video_av1_hw.c。
// swreg1 的位：bit0 启动、bit4 关中断（内核写，启动序列与中断屏蔽用）；bit8 原始中断位（厂商驱动的名字是
//   DEC_INT_RAW，同族的 Hantro G2 把这一位定为中断请求位），正常完成与出错时都置起；bit12 完成、bit13～bit18
//   六个错误位（总线错、缓冲空、ASO 错、码流错、slice、超时，错误掩码 0x7E000）；bit24 pic_inf。开发板实测：正常
//   完成的作业读数是 0x00001100（bit8 与 bit12），总线错误是 0x00002109 或 0x00003101（都含 bit8 与 bit13）。
//   厂商的 ISR 读 0x004 后写 0 清源，主线写 swreg1 ← 0
#define RKG_VID_AV1_SW1          0x004u          // swreg1：启动与中断状态（解码器窗口内的偏移，探测读数表同）
#define RKG_VID_AV1_SW1_START    0x00000001u     // bit0：启动位（作业的启动序列最后写它）
#define RKG_VID_AV1_SW1_IRQ_DIS  0x00000010u     // bit4：关中断（内核写）
#define RKG_VID_AV1_SW1_IRQ_RAW  0x00000100u     // bit8：原始中断位（认领判据的一部分；完成与错误都会置起它）
#define RKG_VID_AV1_SW1_DONE     0x00001000u     // bit12：完成
#define RKG_VID_AV1_SW1_ERR      0x0007E000u     // bit13～bit18：六个错误位（完成判定的错误掩码）
#define RKG_VID_AV1_SW1_TIMEOUT  0x00040000u     // bit18：六个错误位里的硬件超时（完成判定要对它单独判）
#define RKG_VID_AV1_SW1_PIC_INF  0x01000000u     // bit24：pic_inf（不触发认领，读数原样进待处理位）

// 认领判据：bit8 或 bit12～bit18 任一为 1。bit0 与 bit4 是内核写的控制位，bit24 不是中断源
#define RKG_VID_AV1_SW1_CLAIM    (RKG_VID_AV1_SW1_IRQ_RAW | RKG_VID_AV1_SW1_DONE | RKG_VID_AV1_SW1_ERR)

// ISR 的认领判据：返回 1 = 认领（写 swreg1 ← 0 清源、并进待处理位），0 = 不是 AV1 解码器的中断
static __inline uint32_t
RkgVidAv1IrqClaim (uint32_t Sw1)
{
  return (Sw1 & RKG_VID_AV1_SW1_CLAIM) != 0u;
}

// swreg1 的解码项：bit8（原始中断）与 bit12～bit18（完成与六个错误位），DPC 逐项计数与写行。bit8 与 bit12 之间隔
//   着三个未定义位，解码表按位号列出而不是连续段；认领判据与解码表是同一组位，认领了的读数不会没有解出去的项
#define RKG_VID_AV1_ST_COUNT     8u

static const uint8_t RkgVidAv1StBitNo[RKG_VID_AV1_ST_COUNT] = { 8u, 12u, 13u, 14u, 15u, 16u, 17u, 18u };

// 把 swreg1 的读数解成置起的项：把各项的下标（0 = bit8 原始中断、1 = bit12 完成、2～7 = bit13～bit18）写进 Idx，
//   返回项数。DPC 用它与 GPU_VIDEO 的 IrqAv1Count、IrqAv1Shown 逐项计数与写行（写法对照 video_calc.h 的
//   RkgVidVdec0StBits）
static __inline uint32_t
RkgVidAv1StBits (uint32_t Reg, uint32_t *Idx)
{
  uint32_t N = 0u;
  uint32_t I;

  for (I = 0u; I < RKG_VID_AV1_ST_COUNT; I++) {
    if ((Reg & (1u << RkgVidAv1StBitNo[I])) != 0u) {
      Idx[N++] = I;
    }
  }
  return N;
}

// 各解码项在日志行括号里的名称，下标同 RkgVidAv1StBitNo（video_av1_hw.c 的 RkgVidAv1Dpc 写行时取用）
static const char *const RkgVidAv1StName[RKG_VID_AV1_ST_COUNT] = {
  "raw irq", "done", "bus", "buffer empty", "aso", "stream", "slice", "timeout"
};

// 解码项的日志级别（下标同 RkgVidAv1StBitNo）：位在完成判定的错误掩码 RKG_VID_AV1_SW1_ERR 里的六项为 'E'，
//   其余两项为 'D'。bit8（原始中断）与 bit12（完成）在正常完成的作业上也置起，不是故障。级别按错误掩码定，E 级行
//   与完成判定的"失败"用同一组位。表外的下标按 'E'
static __inline char
RkgVidAv1StLevel (uint32_t Idx)
{
  if (Idx >= RKG_VID_AV1_ST_COUNT) {
    return 'E';
  }
  return (((1u << RkgVidAv1StBitNo[Idx]) & RKG_VID_AV1_SW1_ERR) != 0u) ? 'E' : 'D';
}

// VSI 的中断状态只占 0x384 的低 3 位，三个状态位的含义没有资料（video_vsi_calc.h 的 RkgVidVsiFault 原样解出），
//   ISR 认领的判据是低 3 位非 0（RKG_VID_VSI_IRQ_MASK），DPC 按位号逐位计数与写行
#define RKG_VID_AV1_MMU_KINDS    3u

// "AV1 在运行"标志、分页与 0x384 的先后（design.md 的 AV1 一节）。VSI 没有屏蔽寄存器，先后只能靠顺序保证：
//   上电链打开分页 → 清 0x384 → 置标志；下电链清标志 → 关闭分页 → 下电。不变量是"标志为真时分页必已打开且
//   0x384 已清"与"关闭分页时标志必已清"；"分页开着而标志为假"的窗口两侧都有——其间到来的中断不被认领，电平线
//   保持，上电侧标志置位之后的第一次 ISR 认领并清源，下电侧由下电把源清掉，窗口不可避免，理由见 design.md。
//   硬件入口（video_av1_hw.c 的 RkgVidAv1LifeUp / RkgVidAv1LifeDown）按这个顺序调用，主机单测按同一张表核对
#define RKG_VID_AV1_IRQ_EV_OPEN_PAGING   0u   // 打开分页（打开分页表完成，0x388 bit0 = 1）
#define RKG_VID_AV1_IRQ_EV_CLEAR_STATUS  1u   // 0x384 ← 0（清打开分页之前残留的中断状态）
#define RKG_VID_AV1_IRQ_EV_SET_RUNNING   2u   // 经同步例程置"AV1 在运行"
#define RKG_VID_AV1_IRQ_EV_CLEAR_RUNNING 3u   // 经同步例程清"AV1 在运行"（下电链的第一步）
#define RKG_VID_AV1_IRQ_EV_CLOSE_PAGING  4u   // 0x388 ← 0（下电链与上电链失败回退的关闭分页）

typedef struct _RKG_VID_AV1_IRQ_ORDER {
  uint32_t Running;      // 1 = "AV1 在运行"
  uint32_t Paging;       // 1 = VSI 分页打开（0x388 bit0 = 1）
  uint32_t StatusClear;  // 1 = 这一次分页打开之后已经写过 0x384 ← 0
} RKG_VID_AV1_IRQ_ORDER;

// 走一步：返回 1 = 顺序正确并已更新 Out；0 = 这一步会破坏不变量（Out 不变）
static __inline uint32_t
RkgVidAv1IrqOrderStep (const RKG_VID_AV1_IRQ_ORDER *In, uint32_t Ev, RKG_VID_AV1_IRQ_ORDER *Out)
{
  RKG_VID_AV1_IRQ_ORDER S = *In;

  switch (Ev) {
  case RKG_VID_AV1_IRQ_EV_OPEN_PAGING:
    S.Paging = 1u;                             // 打开分页的表无条件写四笔再刷 TLB，重复打开没有副作用
    S.StatusClear = 0u;
    break;
  case RKG_VID_AV1_IRQ_EV_CLEAR_STATUS:
    if (S.Paging == 0u) {
      return 0u;                               // 0x384 的清写只在打开分页之后
    }
    S.StatusClear = 1u;
    break;
  case RKG_VID_AV1_IRQ_EV_SET_RUNNING:
    if (S.Paging == 0u || S.StatusClear == 0u) {
      return 0u;                               // 标志为真时 ISR 会读两个窗口：分页必须已打开、旧状态必须已清
    }
    S.Running = 1u;
    break;
  case RKG_VID_AV1_IRQ_EV_CLEAR_RUNNING:
    if (S.Paging == 0u) {
      return 0u;                               // 清标志在关闭分页之前：在途的 ISR 已经读完才动寄存器
    }
    S.Running = 0u;
    break;
  case RKG_VID_AV1_IRQ_EV_CLOSE_PAGING:
    if (S.Running != 0u) {
      return 0u;                               // 关闭分页与下电都在清标志之后
    }
    S.Paging = 0u;
    S.StatusClear = 0u;
    break;
  default:
    return 0u;
  }
  if (Out != NULL) {
    *Out = S;
  }
  return 1u;
}

// ---- 开关 VideoAv1 与上电链的失败回退（design.md 的 VID-PLAT-PWR-EN 一节） --------------------------------------------
// 开关 Parameters\VideoAv1（DWORD，服务键的 Parameters 子键，启动设备与每次回到 D0 时读取）：0（缺省）不为
//   AV1 上电、1 上电、2 一次性的 1（先把值写回 0 并刷新，照 VideoEnable）。取值的换算与拒绝原因复用
//   video_calc.h 的 RkgVidSwitchPlan 与 RKG_VID_SW_R_*（同一纯函数、同一套原因码），只是注册表值名不同；
//   日志行在 video_hw.c 的 vidUnitSwitchRead（三个开关同一份读法与五类行），开关的状态字段在 GPU_VIDEO 的
//   AV1 单元的 Enable / SwReason / SwValue / SwRefused
#define RKG_VID_SW_AV1_REG_NAME  L"VideoAv1"

// 上电链（RkgVidAv1LifeUp）的失败阶段：E 行写它，RkgVidAv1UpFailPlan 按它给回退。上电表内部的判定拒绝与序列
//   失败都算第 1 阶段（判定不写寄存器；序列失败已由 RkgVidUnitPowerOn 的回退切片关回断电）
#define RKG_VID_AV1_UP_STAGE_PWRSEQ  1u   // AV1 的上电表（含"能否为 AV1 上电"判定）
#define RKG_VID_AV1_UP_STAGE_ACCCHK  2u   // 重读快照的"能否访问 AV1"判定不通过
#define RKG_VID_AV1_UP_STAGE_READ    3u   // swreg0 的读数为 0 或 0xFFFFFFFF
#define RKG_VID_AV1_UP_STAGE_VSIDIR  4u   // 设备级空 VSI 目录的表页分配失败（没写任何 VSI 寄存器）
#define RKG_VID_AV1_UP_STAGE_MMU     5u   // VSI 打开分页失败（分页状态不明：先关闭再下电）

// 上电链失败之后还要执行哪些关闭（design.md 的"AV1 的上电链"一节）：CloseVsi = 1 先写 VSI 的 0x388 ← 0
//   （分页可能开着，关闭没有读回、不会失败）；PowerOff = 1 再执行 AV1 的下电表（RkgVidUnitPowerOff）。
//   上电表自身的失败不在这里回退——入口的回退切片已经把 AV1 关回断电，链条只写 E 行
static __inline void
RkgVidAv1UpFailPlan (uint32_t Stage, uint32_t *CloseVsi, uint32_t *PowerOff)
{
  *CloseVsi = 0u;
  *PowerOff = 0u;
  if (Stage == RKG_VID_AV1_UP_STAGE_ACCCHK || Stage == RKG_VID_AV1_UP_STAGE_READ ||
      Stage == RKG_VID_AV1_UP_STAGE_VSIDIR) {
    *PowerOff = 1u;                              // 单元已上电：执行下电表（分页还没打开）
  } else if (Stage == RKG_VID_AV1_UP_STAGE_MMU) {
    *CloseVsi = 1u;                              // 打开分页失败：先写 0x388 ← 0 把分页关掉
    *PowerOff = 1u;
  }
}

// ---- 探测单元 2（Escape VIDEO_PROBE）的只读寄存器与判定 --------------------------------------------------------------
// 模式 1 在 AV1 上电之后读 5 个寄存器再下电，只读 Linux 在同一状态下读过的寄存器：厂商的探测读 swreg0，
//   ISR 读 swreg1 与 VSI 的 0x384、0x380，打开分页之前读 VSI 的 0x388。写表、启动与
//   清中断都不做：探测是只读的。swreg0 进出参 HwId，VSI 的 0x388、0x384、0x380 进 Mmu[0][0..2]
//   （rk3588gpu_wddm.h 的 rkgpu_esc_video_probe_out）；swreg1 只写一行日志（出参没有它的位置）。

#define RKG_VID_AV1_PROBE_READ_COUNT 5u  // swreg0、swreg1（解码器窗口）+ VSI 的三个
#define RKG_VID_AV1_PROBE_READ_HWID  0u  // Val 里的下标：swreg0（ID 寄存器，进出参 HwId）
#define RKG_VID_AV1_PROBE_READ_SW1   1u  // swreg1（启动与中断状态）：只记日志，不进出参
#define RKG_VID_AV1_PROBE_READ_INT   2u  // VSI 0x384（中断状态）
#define RKG_VID_AV1_PROBE_READ_CTRL  3u  // VSI 0x388（分页开关）
#define RKG_VID_AV1_PROBE_READ_PFA   4u  // VSI 0x380（读：故障 IOVA）

// 读出顺序与窗口：Val[0]、Val[1] 在解码器窗口（偏移 0x000、0x004），Val[2..4] 在 VSI 窗口。出参的
//   Mmu[0][0..2] 按 0x388、0x384、0x380 的顺序放（对照 vdec0 的 Mmu[.][0..4] 是 DTE、STATUS、PFA、INT、
//   GATING 的顺序），Mmu[0][3..4] 与 Mmu[1] 恒 0
typedef struct _RKG_VID_AV1_PROBE_OFF {
  uint8_t  Win;    // RKG_VID_SP_AV1DEC 或 RKG_VID_SP_VSI（video_vsi_calc.h）
  uint16_t Off;    // 窗口内的偏移
} RKG_VID_AV1_PROBE_OFF;

static const RKG_VID_AV1_PROBE_OFF RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_COUNT] = {
  { RKG_VID_SP_AV1DEC, 0x000u },   // swreg0：ID 寄存器（厂商的探测读它）
  { RKG_VID_SP_AV1DEC, RKG_VID_AV1_SW1 },   // swreg1：启动与中断状态（厂商的 ISR 读它）
  { RKG_VID_SP_VSI,    0x384u },   // VSI 的中断状态（两家的 ISR 读它）
  { RKG_VID_SP_VSI,    0x388u },   // VSI 的分页开关（打开分页之前读它）
  { RKG_VID_SP_VSI,    0x380u },   // VSI 的故障 IOVA（两家的 ISR 读它）
};

// 模式 1 读数的判定（写法对照 vdec0 的 RkgVidProbeReadsOk）。判据：读出全 1（0xFFFFFFFF）说明访问没有到达
//   寄存器（总线挂死或单元不可访问）；swreg0 是 ID 寄存器，0 同样无效——开发板判据要求它不为 0 与 0xFFFFFFFF。
//   其余两个（swreg1、VSI 0x380）不判：上电后的期望值没有资料，开发板读数见 testing.md。
//   返回 1 = 有效；返回 0 = Fail 填第一个无效的读数：项（1 swreg0、2 VSI 0x388、3 VSI 0x384）、Space
//   （RKG_VID_SP_AV1DEC 或 RKG_VID_SP_VSI）、窗口内偏移与读数。
static __inline uint32_t
RkgVidAv1ProbeReadsOk (const uint32_t *Val, RKG_VID_CHK *Fail)
{
  uint32_t V;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_AV1DEC;
  Fail->Off = 0u;
  Fail->Val = 0u;
  V = Val[RKG_VID_AV1_PROBE_READ_HWID];
  if (V == 0u || V == 0xFFFFFFFFu) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_AV1DEC,
                         RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off, V);
  }
  V = Val[RKG_VID_AV1_PROBE_READ_CTRL];
  if (V == 0xFFFFFFFFu) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_VSI,
                         RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_CTRL].Off, V);
  }
  V = Val[RKG_VID_AV1_PROBE_READ_INT];
  if (V == 0xFFFFFFFFu) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_VSI,
                         RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_INT].Off, V);
  }
  return 1u;
}

// 单元 2 收下的模式：0、1 与 2（与单元 0 相同；模式 2 在读寄存器之前先执行 AV1 的复位与 VSI 分页的关闭再打开，
//   复位入口见 video_av1_hw.c 的 RkgVidAv1Reset）
static __inline uint32_t
RkgVidAv1ProbeModeOk (uint32_t Mode)
{
  return (Mode <= RKG_VID_PROBE_MODE_RESET) ? 1u : 0u;
}

// 模式 1 的读数进出参（rk3588gpu_wddm.h 的 rkgpu_esc_video_probe_out 布局）：HwId ← swreg0；Mmu 是平铺的 10 个字（2 组 × 5），
//   [0] ← VSI 0x388、[1] ← VSI 0x384、[2] ← VSI 0x380（与 vdec0 的 Mmu[.][0..4] 的 DTE、STATUS、PFA 顺序
//   对齐），其余 7 个字写 0
static __inline void
RkgVidAv1ProbeFillOut (const uint32_t *Val, uint32_t *HwId, uint32_t *Mmu)
{
  uint32_t I;

  *HwId = Val[RKG_VID_AV1_PROBE_READ_HWID];
  for (I = 0u; I < 10u; I++) {
    Mmu[I] = 0u;
  }
  Mmu[0] = Val[RKG_VID_AV1_PROBE_READ_CTRL];
  Mmu[1] = Val[RKG_VID_AV1_PROBE_READ_INT];
  Mmu[2] = Val[RKG_VID_AV1_PROBE_READ_PFA];
}

// ---- 作业执行与完成（AV1）：作业描述 ----------------------------------------------------------------------------------
// 按 docs\video\engine\jobs\{design,reference}.md 的 AV1 一节：AV1 的作业与 vdec0 同形，逐笔生成、完成判定与补写都是
//   video_calc.h 的那一份（RkgVidJobStep、RkgVidJobJudge、RkgVidJobDumpLine），本节只给描述 RkgVidJobAv1。启动前的
//   五道判定共用 RkgVidJobStartCheck（本引擎"在运行"取 AV1 单元的 Running、失效取 AV1 单元的 State、影子目录取 VSI 的影子 PTA 页）；
//   第一段是本进程 VSI 页目录的切换（RkgVidVsiSwitch，执行体在 video_av1_hw.c 的 vidEngAv1Switch），失败时第二段一笔都不写。
//   第二段：swreg1 ← 0（清上一个作业留下的状态位）→ 地址表每项的高半 ← 0 → 用户条目 → 内存屏障 → swreg1 ← bit0。
//   AV1 的寄存器号本身就是窗口内的字节偏移（swreg1 在 0x004，最大 0x628），没有 function 段的前缀。地址寄存器成对排列
//   （高半在前、低半在后，高半 = 低半 − 4），高半按 video_wtab.h 的地址表 RkgVidValidVdpu981Address 生成，与校验用同一张
//   表：VSI 的 IOVA 是 32 位，高半恒为 0；用户表里不用的缓冲把低半写成 0，高半不写就会留下上一个作业的值，因此全部写 0。
//   完成判定只看 swreg1：bit12 完成、bit13～18 错误位（厂商的错误掩码 0x7E000）、bit18 硬件超时。结束作业的位取全部位：
//   主线在中断里只要就绪位置起就完成、否则失败 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:423-438]，
//   厂商在中断之后同样结束作业 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:675-688]。
//   abort（bit11）、外部超时（bit21）与 tile（bit23）没有就绪位时因此判失败。

// 固定的第 1 笔：swreg1 ← 0
static const RKG_VID_JOB_STEP RkgVidJobAv1Fixed[1] = {
  { RKG_VID_JOB_ST_WRITE, RKG_VID_AV1_SW1, 0u },
};

// 第二段固定的前 70 笔：swreg1 ← 0 与 69 笔地址高半 ← 0（含 pp2、pp3 输出基址的高半 0x5B0、0x5B8、0x5F4、0x5FC）
#define RKG_VID_AV1_JOB_FIXED  (1u + RKG_VID_VALID_VDPU981_ADDRESS_COUNT)

static const RKG_VID_JOB_DESC RkgVidJobAv1 = {
  RkgVidJobAv1Fixed, 1u, RkgVidValidVdpu981Address, RKG_VID_VALID_VDPU981_ADDRESS_COUNT, 0u,
  RKG_VID_AV1_SW1, RKG_VID_AV1_SW1_START,
  0xFFFFFFFFu, RKG_VID_AV1_SW1_DONE, RKG_VID_AV1_SW1_ERR, RKG_VID_AV1_SW1_TIMEOUT, RKG_VID_JOB_DUMP_FIRST_DEC,
  RKG_VID_JOB_NO_USER_START, 0u, 0u,     // swreg1 不在可写表里（可写区段从 0x008 起），没有用户值；作业后不补软复位
};

// VSI 切换页目录失败的原因行里写的步名（RkgVidVsiSwitchTable 的七个设计步：1 关闭分页、2 写 PTA、3 写 BIT28、
//   4 写 AHB 异常控制、5 打开分页、6 刷 TLB、7 读回分页已打开）
static __inline const char *
RkgVidAv1VsiStepName (uint32_t No)
{
  switch (No) {
  case 1u: return "disable paging";
  case 2u: return "write PTA";
  case 3u: return "write config1 bit28";
  case 4u: return "write AHB exception";
  case 5u: return "enable paging";
  case 6u: return "zap TLB";
  case 7u: return "paging on";
  default: return "?";
  }
}

// 写寄存器之前就失败的原因（RKG_VID_MMU_SW_RUN 的 Why）：PTA 页地址为 0、超过 32 位，或 VSI 窗口没有映射。
//   这三种情况下 RkgVidVsiSwitch 一笔寄存器都不写，失败行因此没有步号、寄存器与读数可写；原因行按这里的名称
//   写清是哪一种，并带栅栏号、进程号与 PTA 值
#define RKG_VID_AV1_VSI_WHY_NONE     0u   // 没有这一档失败（按 RkgVidVsiSwitch 的步骤失败处理）
#define RKG_VID_AV1_VSI_WHY_PTA_ZERO 1u   // PTA 页地址为 0
#define RKG_VID_AV1_VSI_WHY_PTA_HIGH 2u   // PTA 页地址超过 32 位
#define RKG_VID_AV1_VSI_WHY_NO_WIN   3u   // VSI 窗口没有映射

static __inline const char *
RkgVidAv1VsiWhyName (uint32_t Why)
{
  switch (Why) {
  case RKG_VID_AV1_VSI_WHY_PTA_ZERO: return "the PTA page address is 0";
  case RKG_VID_AV1_VSI_WHY_PTA_HIGH: return "the PTA page address is above 32 bits";
  case RKG_VID_AV1_VSI_WHY_NO_WIN:   return "the VSI window is not mapped";
  default:                           return "?";
  }
}
