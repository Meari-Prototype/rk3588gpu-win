// video_vdec1_calc.h：第二个解码核 vdec1（VDPU381）的平台纯逻辑——PMU 与 CRU 的快照、两项判定（能否为 vdec1 上电、
//   能否访问 vdec1）、上电与下电的步骤表（结构照 video_calc.h 拆出的公共段表（RkgVidVdpuSeqUp、RkgVidVdpuSeqDown）
//   与 vdec0 段表（RkgVidVdec0SegUp、RkgVidVdec0SegDown），本单元的表
//   换 PD_RKVDEC1 的位、GATE_CON(41) 与 CLKSEL_CON(93)、(94)）、软复位表与经 CRU 复位线的复位表（vdec0 的同一套
//   写法换 vdec1 的窗口与复位位）、写前通知的序列名表。窗口 0xFDC48000 的识别与映射在 video_calc.h 与 device.c，
//   单元描述与硬件入口在 video_vdec1_hw.c。寄存器位与写协议的依据见
//   docs\video\platform\power-clock\platform.md 的 vdec1 时钟、vdec1 复位位两节与 docs\video\platform\reset\design.md
//   的 vdec1 一节。
//   只计算、不访问硬件：输入是寄存器快照里的值，输出判定结果与要写的寄存器内容，经 RKG_VID_SEQ_CB 的四个回调
//   执行；test\hosttest_core.c 直接包含本文件做单测（run-core.ps1 只链接固定的几份 .c，所以纯函数一律放头文件）。
// 文档：VID-PLAT-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"   // RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB / RKG_VID_CHK：与 vdec0、AV1 共用执行器与判定结构

// 执行器与判定的 Space 第 8 个取值：vdec1 窗口（0xFDC48000，已知视频窗口表 RKG_VID_WIN_VDEC1_*，布局与 vdec0 相同）
//   内的偏移。软复位表、复位之后的通路确认与探测的读数表都用它（PMU 0、CRU 1、vdec0 2、VSI 3、AV1 4、
//   编码核 5、编码 IOMMU 6 之后顺延）
#define RKG_VID_SP_VDEC1        7u

// vdec1 的内存状态记录号（上电表第 4 步记录 0x1F8 bit17；顺延 video_calc.h 的 VDPU、RKVDEC0 与 video_av1_calc.h 的 AV1）
#define RKG_VID_REC_VDEC1       4u

// ---- vdec1 的 CRU 寄存器偏移与位 --------------------------------------------------------------------------------------
// CRU 地址公式同 video_calc.h（CLKSEL_CON(n) = 0x300 + 4n、GATE_CON(n) = 0x800 + 4n、SOFTRST_CON(n) = 0xA00 + 4n）。
//   hclk_rkvdec1_root：CLKSEL_CON(93) [1:0] 选源（200M、100M、50M、24M），无分频位；aclk_rkvdec1_root：[8:7] 选源
//   （GPLL、CPLL、AUPLL、NPLL）、[6:2] 分频；clk_rkvdec1_ca：[14] 选源（GPLL、CPLL）、[13:9] 分频
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1634-1646]。
//   CLKSEL_CON(94)：clk_rkvdec1_hevc_ca 的 [6:5] 选源（GPLL、CPLL、NPLL、1000M）、[4:0] 分频；clk_rkvdec1_core 的
//   [12] 选源（GPLL、CPLL）、[11:7] 分频 [参考: clk-rk3588.c:1647-1652]。
//   GATE_CON(41) 的九个门控：bit0 hclk_rkvdec1_root、bit1 aclk_rkvdec1_root、bit2 hclk_rkvdec1、bit3 aclk_rkvdec1、
//   bit4 hclk_rkvdec1_pre（链接 HCLK_VDPU_ROOT）、bit5 aclk_rkvdec1_pre（链接 ACLK_VDPU_ROOT）、bit6 ca、bit7
//   hevc_ca、bit8 core；没有 CCU 位，其余位比 vdec0 的 GATE_CON(40) 前移一位 [参考: clk-rk3588.c:1634-1652、
//   :2376-2379、:2436-2437]。
//   SOFTRST_CON(41)：bit2 H_RKVDEC1、bit3 A_RKVDEC1、bit4 H_RKVDEC1_BIU、bit5 A_RKVDEC1_BIU、bit6 RKVDEC1_CA、
//   bit7 RKVDEC1_HEVC_CA、bit8 RKVDEC1_CORE [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:431-437]。
#define RKG_VID_CRU_SEL93       0x474u  // hclk_rkvdec1_root、aclk_rkvdec1_root、clk_rkvdec1_ca 的选源与分频
#define RKG_VID_CRU_SEL94       0x478u  // clk_rkvdec1_hevc_ca、clk_rkvdec1_core 的选源与分频
#define RKG_VID_CRU_GATE41      0x8A4u  // vdec1 的九个门控（bit0～8，位为 1 = 时钟停止）
#define RKG_VID_CRU_RST41       0xAA4u  // vdec1 的七根复位线（bit2～8，位为 1 = 复位保持）

#define RKG_VID_VDEC1_GATES     0x000001FFu   // 九个门控的掩码（GATE_CON(41) bit0～8）
#define RKG_VID_VDEC1_SW_GATES  0x0000003Fu   // 切换期间打开的六个门控：bit0～5（两个根时钟、hclk、aclk 与两根链接门控；
                                              //   没有 vdec0 表 bit6 的 CCU 位）
#define RKG_VID_VDEC1_RST_LINES 0x000001CCu   // 复位表拉住的五根：bit2（H）、bit3（A）、bit6（CA）、bit7（HEVC_CA）、
                                              //   bit8（CORE），vdec0 的五根（SOFTRST_CON(40) bit3、4、7、8、9）各前移
                                              //   一位；BIU 的 bit4、bit5 不拉（对照 video_calc.h 的 RKG_VID_CRU_RST40_LINES）
#define RKG_VID_VDEC1_RST_ALL   0x000001FCu   // 七根复位线的掩码：bit2～8（含 BIU 的两根），"能否访问 vdec1"
                                              //   第 4 项的判定用（七根全为 0 才能访问）
#define RKG_VID_VDEC1_RST41_HOLD 0x01CC01CCu  // 拉住五根：写使能 0x01CC、数据 0x01CC
#define RKG_VID_VDEC1_RST41_REL  0x01CC0000u  // 撤销五根：只写写使能，数据为 0

// PMU 的位（RkgVidPdBits 的 PD_RKVDEC1 行：pwr bit9、repair bit8、req/ack/idle bit7、mem bit17）与写值
//   （写使能在高 16 位，整字直写）。上电写 0x14C ← 0x02000000（写使能 bit25、数据 bit9 = 0）、断电写 0x02000200；
//   空闲请求写 0x10C ← 0x00800080、撤销写 0x00800000；内存复位写 0x1A0 ← 0x02000200（断内存电）再 0x02000000
//   （上电）。同值也用于 0x1A0：mem_pwr 的位号与 pwr 相同（platform.md 的 PMU 表）
#define RKG_VID_VDEC1_PWR_BIT      0x00000200u   // 0x14C bit9：写 1 断电
#define RKG_VID_VDEC1_REPAIR_BIT   0x00000100u   // 0x290 bit8：PD_RKVDEC1 已上电且修复完成
#define RKG_VID_VDEC1_REQ_BIT      0x00000080u   // 0x10C/0x118/0x120 的 bit7：空闲请求、应答与状态
#define RKG_VID_VDEC1_MEM_BIT      0x00020000u   // 0x1F0/0x1F8 bit17：内存电源链与内存状态
#define RKG_VID_VDEC1_VDPU_REPAIR_BIT 0x00000200u // 0x290 bit9：PD_VDPU 已上电且修复完成（能否为 vdec1 上电的判定用）
#define RKG_VID_VDEC1_VDPU_REQ_BIT 0x00000100u   // 0x120 bit8：PD_VDPU 的总线空闲位（能否为 vdec1 上电的判定用）

#define RKG_VID_VDEC1_PWR_ON    0x02000000u
#define RKG_VID_VDEC1_PWR_OFF   0x02000200u
#define RKG_VID_VDEC1_REQ_REQ   0x00800080u
#define RKG_VID_VDEC1_REQ_REL   0x00800000u

// 目标选源与分频（上电表第 2 步的两笔整字，vdec0 的"所有可分频的时钟取 GPLL ÷2、总线时钟取常开固定源"同一张表，
//   字段位置按本寄存器的布局换）：hclk_rkvdec1_root = clk_200m_src（198 MHz，选源写 0）；aclk_rkvdec1_root =
//   GPLL ÷2 = 594 MHz（选源写 0 = GPLL，分频字段写 1）；clk_rkvdec1_ca、clk_rkvdec1_hevc_ca、clk_rkvdec1_core 都取
//   GPLL ÷2 = 594 MHz（选源写 0、分频字段写 1）。厂商内核 Armbian 下实测 clk_rkvdec1_core、clk_rkvdec1_ca 为
//   594 MHz、hclk_rkvdec1 为 198 MHz（clk_summary）。写使能盖住本表字段：SEL93 的字段到 bit14（0x7FFF），SEL94 的
//   到 bit12（0x1FFF），同一寄存器的其余位不变
#define RKG_VID_VDEC1_SEL93_WR    0x7FFF0204u             // 写值：写使能 0x7FFF、字段 0x204（aclk 与 ca 的分频位）
#define RKG_VID_VDEC1_SEL93_MASK  0x00007FFFu             // 读回核对的掩码（全部字段）
#define RKG_VID_VDEC1_SEL93_VAL   0x00000204u             // 掩码下的期望值
#define RKG_VID_VDEC1_SEL94_WR    0x1FFF0081u             // 写值：写使能 0x1FFF、字段 0x081（hevc_ca 与 core 的分频位）
#define RKG_VID_VDEC1_SEL94_MASK  0x00001FFFu             // 读回核对的掩码
#define RKG_VID_VDEC1_SEL94_VAL   0x00000081u             // 掩码下的期望值

// 门控与写值的三笔（上电第 1、3、9 步与下电第 1、4 步共用）
#define RKG_VID_VDEC1_GATE41_CLOSE 0x01FF01FFu            // 关闭九个门控：写使能 0x01FF、数据 0x01FF
#define RKG_VID_VDEC1_GATE41_SW    0x003F0000u            // 打开切换期间的六个：写使能 0x003F、数据 0
#define RKG_VID_VDEC1_GATE41_OPEN  0x01FF0000u            // 打开九个门控：写使能 0x01FF、数据 0

// vdec1 窗口的复位寄存器与其位（布局与 vdec0 窗口相同：function 段 0x2C、0x380 就是窗口的 0x12C、0x480，
//   platform.md 的窗口一节；写法对照 video_calc.h 的 RKG_VID_VDEC0_SOFT、RKG_VID_VDEC0_RSTS）
#define RKG_VID_VDEC1_SOFT     0x12Cu          // function 段 0x2C：写 bit20 启动软复位
#define RKG_VID_VDEC1_RSTS     0x480u          // function 段 0x380：bit9 软复位就绪，bit0、1 中断与中断原状态
#define RKG_VID_VDEC1_SOFT_EN  0x00100000u     // 0x2C 的 bit20（RKVDEC_SOFTREST_EN）
#define RKG_VID_VDEC1_SOFT_RDY 0x00000200u     // 0x380 的 bit9（RKVDEC_SOFT_RESET_READY）

// ---- vdec1 快照：17 个 32 位寄存器，顺序固定 ----------------------------------------------------------------------------
// 复用 vdec0 快照（RKG_VID_SNAP）的 9 个 PMU 寄存器（同一组寄存器，读一次两边都覆盖），另读 vdec1 专用的四个 CRU
//   寄存器（SEL93、SEL94、GATE41、RST41）；GPLL 的四个寄存器与 vdec0 的 GPLL 段相同，"能否为 vdec1 上电"的
//   第 4 项（GPLL 可用）要用，一并放进本结构。结构另立，不改 RKG_VID_SNAP（vdec0 的诊断出参布局保持不变）。
//   vdec1 的"能否访问"判定只查 GATE_CON(41) 与 SOFTRST_CON(41)：两个 VDPU 根时钟已由公共段的表打开，两根链接
//   门控（bit4、bit5）在九个门控之内
typedef struct _RKG_VID_VDEC1_SNAP {
  uint32_t Valid;               // 1 = 已从硬件读出；0 = PMU 或 CRU 没有映射，其余字段无意义
  /* PMU（9 个，与 RKG_VID_SNAP 同名同义） */
  uint32_t Req;                 // 0x10C
  uint32_t Ack;                 // 0x118
  uint32_t Idle;                // 0x120
  uint32_t Pwr;                 // 0x14C
  uint32_t Status;              // 0x180（PD_RKVDEC1 没有 status 位，快照带上保持与 vdec0 同序）
  uint32_t MemPwr;              // 0x1A0
  uint32_t Chain;               // 0x1F0
  uint32_t MemStatus;           // 0x1F8
  uint32_t Repair;              // 0x290
  /* vdec1 的 CRU（4 个） */
  uint32_t Sel93;               // CLKSEL_CON(93)
  uint32_t Sel94;               // CLKSEL_CON(94)
  uint32_t Gate41;              // GATE_CON(41)
  uint32_t Rst41;               // SOFTRST_CON(41)
  /* GPLL（4 个，与 RKG_VID_SNAP 同名同义） */
  uint32_t GpllCon0;            // GPLL_CON0
  uint32_t GpllCon1;            // GPLL_CON1
  uint32_t GpllCon2;            // GPLL_CON2
  uint32_t ModeCon0;            // MODE_CON0
} RKG_VID_VDEC1_SNAP;

// 快照的寄存器个数（平铺出参的大小按它定）；平铺顺序与上面的声明顺序一致
#define RKG_VID_VDEC1_SNAP_REGS  17u

static __inline void
RkgVidVdec1SnapFlatten (const RKG_VID_VDEC1_SNAP *Snap, uint32_t *Out)
{
  Out[0] = Snap->Req;            Out[1] = Snap->Ack;         Out[2] = Snap->Idle;
  Out[3] = Snap->Pwr;            Out[4] = Snap->Status;      Out[5] = Snap->MemPwr;
  Out[6] = Snap->Chain;          Out[7] = Snap->MemStatus;   Out[8] = Snap->Repair;
  Out[9] = Snap->Sel93;          Out[10] = Snap->Sel94;      Out[11] = Snap->Gate41;
  Out[12] = Snap->Rst41;
  Out[13] = Snap->GpllCon0;      Out[14] = Snap->GpllCon1;   Out[15] = Snap->GpllCon2;
  Out[16] = Snap->ModeCon0;
}

// vdec1 快照的 17 个寄存器（video_calc.h 的 RkgVidSnapRdTab 按它读），次序同 RKG_VID_VDEC1_SNAP 的字段
static const RKG_VID_SNAP_REG RkgVidVdec1SnapRegs[RKG_VID_VDEC1_SNAP_REGS] = {
  { RKG_VID_SP_PMU, RKG_VID_PMU_REQ },       { RKG_VID_SP_PMU, RKG_VID_PMU_ACK },
  { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },      { RKG_VID_SP_PMU, RKG_VID_PMU_PWR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_STATUS },    { RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN },     { RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS },
  { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL93 },     { RKG_VID_SP_CRU, RKG_VID_CRU_SEL94 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE41 },    { RKG_VID_SP_CRU, RKG_VID_CRU_RST41 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0 }, { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2 }, { RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0 },
};
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_VDEC1_SNAP) == (1u + RKG_VID_VDEC1_SNAP_REGS) * sizeof(uint32_t),
                      "RkgVidVdec1SnapRegs lists every register of RKG_VID_VDEC1_SNAP in field order");

// GPLL 的频率与核对：与 vdec0 同一组寄存器、同一算法，复用 video_calc.h 的 RkgVidGpll（它只读四个 GPLL 字段）
static __inline void
RkgVidVdec1Gpll (const RKG_VID_VDEC1_SNAP *Snap, RKG_VID_GPLL *Out)
{
  RKG_VID_SNAP V;

  V.GpllCon0 = Snap->GpllCon0;
  V.GpllCon1 = Snap->GpllCon1;
  V.GpllCon2 = Snap->GpllCon2;
  V.ModeCon0 = Snap->ModeCon0;
  RkgVidGpll(&V, Out);
}

// GATE_CON(41) 第 Idx 位（0～8 对应 bit0～8）的时钟是否打开：门控位为 0 = 打开
static __inline uint32_t
RkgVidVdec1GateOn (const RKG_VID_VDEC1_SNAP *Snap, uint32_t Idx)
{
  if (Snap->Valid == 0u) {
    return 0u;
  }
  return (~Snap->Gate41 >> Idx) & 1u;
}

// SOFTRST_CON(41) 第 Idx 根（0～6 对应 bit2～8）是否保持着
static __inline uint32_t
RkgVidVdec1RstHeld (const RKG_VID_VDEC1_SNAP *Snap, uint32_t Idx)
{
  if (Snap->Valid == 0u) {
    return 1u;
  }
  return (Snap->Rst41 >> (Idx + 2u)) & 1u;
}

// ---- "能否为 vdec1 上电"与"能否访问 vdec1"两项判定 -------------------------------------------------------------------
// 判定项与顺序按 docs\video\platform\power-clock\design.md 的 vdec1 一节；结果结构、失败填法与"同一原因只写第一次"
//   的记法复用 video_calc.h 的 RKG_VID_CHK、RkgVidChkFail 与 RkgVidChkLogAgain（Space 用 RKG_VID_SP_PMU 与
//   RKG_VID_SP_CRU，偏移按各自的基址算）。返回 1 = 全部满足；返回 0 = Fail 填第一个不满足的项。
// 能否为 vdec1 上电（调用前提：公共段已由 RkgVidVdpuGet 上电，本判定只核对快照里的 PMU 位，不读引用掩码——
//   掩码是软件状态，判定只看硬件）：
//   1. 快照有效；2. PD_VDPU 已上电且撤出空闲（0x290 bit9 为 1、0x120 bit8 为 0）；
//   3. PD_RKVDEC1 已断电（0x14C bit9 为 1，且 0x290 bit8 为 0）；4. GPLL 可用（PLL 模式、k 为 0、1188 MHz）。
static __inline uint32_t
RkgVidVdec1CanPowerOn (const RKG_VID_VDEC1_SNAP *Snap, RKG_VID_CHK *Fail)
{
  RKG_VID_GPLL G;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Repair & RKG_VID_VDEC1_VDPU_REPAIR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_VDEC1_VDPU_REQ_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Pwr & RKG_VID_VDEC1_PWR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Repair & RKG_VID_VDEC1_REPAIR_BIT) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  RkgVidVdec1Gpll(Snap, &G);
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

// 能否访问 vdec1（上电表完成之后、读 vdec1 窗口的任何寄存器之前重读快照做本判定，不通过时不读）：
//   1. 0x290 bit8 为 1（PD_RKVDEC1 已上电）；2. 0x120 bit7 为 0（总线已撤出空闲）；
//   3. GATE_CON(41) 的 bit0～8 为 0（九个门控已打开）；4. SOFTRST_CON(41) 的 bit2～8 为 0（七根复位线都没有拉着）。
static __inline uint32_t
RkgVidVdec1CanAccess (const RKG_VID_VDEC1_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if ((Snap->Valid == 0u) || ((Snap->Repair & RKG_VID_VDEC1_REPAIR_BIT) == 0u)) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_VDEC1_REQ_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate41 & RKG_VID_VDEC1_GATES) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, Snap->Gate41);
  }
  if ((Snap->Rst41 & RKG_VID_VDEC1_RST_ALL) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST41, Snap->Rst41);
  }
  return 1u;
}

// ---- 上电与下电的步骤表 ----------------------------------------------------------------------------------------------
// 表按 docs\video\platform\power-clock\design.md 的 vdec1 两张表逐值生成，是纯代码，执行器 RkgVidSeqRun 原样复用
//   （video_seq_calc.h）。结构照 video_calc.h 拆出的 vdec0 段表（RkgVidVdec0SegUp、RkgVidVdec0SegDown）：公共段的表
//   （RkgVidVdpuSeqUp、RkgVidVdpuSeqDown）已把 PD_VDPU、两个 VDPU 根时钟与 GATE_CON(44)、(45) 备好，本表换
//   PD_RKVDEC1 的位、GATE_CON(41) 与 CLKSEL_CON(93)、(94)，不写公共段的寄存器。每笔写都是整字直写，不读改写，
//   不写表外的位。调用前提："能否为 vdec1 上电"判定已通过，且公共段已上电（PD_VDPU 上电、两个根时钟已打开）。
// 上电入口 RkgVidVdec1SeqPowerOn、下电入口 RkgVidVdec1SeqPowerOff 在本文件末尾；单元描述与硬件入口在
//   video_vdec1_hw.c：做两项判定、提供 MMIO 回调、写前落盘并维护"失效"状态，本文件不管设备。
// 上电表（design.md 的"vdec1 上电"，9 个设计步 17 个子步）。第 6 步的内存复位子步挂第 4 步的记录。
//   读回核对按"判定"列：第 1、3 步核对写使能覆盖的位全为 1 / 全为 0，第 2 步核对写使能内的字段等于目标
static const RKG_VID_SEQ_STEP RkgVidVdec1SeqUp[] = {
  /* 1 关闭将要改动的门控（九个门控只服务 vdec1，"能否为 vdec1 上电"已确认 PD_RKVDEC1 断电）：读回 bit0～8 全为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_CLOSE, RKG_VID_VDEC1_GATES,
     RKG_VID_VDEC1_GATES },
  /* 2 写选源与分频：hclk_rkvdec1_root = clk_200m_src = 198 MHz、aclk_rkvdec1_root = GPLL÷2 = 594 MHz、
       clk_rkvdec1_ca = GPLL÷2 = 594 MHz；clk_rkvdec1_hevc_ca 与 clk_rkvdec1_core = GPLL÷2 = 594 MHz；读回字段等于目标 */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL93, RKG_VID_VDEC1_SEL93_WR, RKG_VID_VDEC1_SEL93_MASK,
     RKG_VID_VDEC1_SEL93_VAL },
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL94, RKG_VID_VDEC1_SEL94_WR, RKG_VID_VDEC1_SEL94_MASK,
     RKG_VID_VDEC1_SEL94_VAL },
  /* 3 打开 PD_RKVDEC1 切换期间的时钟：读回 bit0～5 全为 0（两个 VDPU 根时钟已由公共段的表打开，链接门控挂在它们下面） */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_SW, RKG_VID_VDEC1_SW_GATES,
     0u },
  /* 4 记录 PD_RKVDEC1 的内存状态：0x1F8 bit17 为 0（内存仍上电）时执行第 6 步 */
  {  4, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_VDEC1_MEM_BIT, 0u },
  /* 5 PD_RKVDEC1 上电（判定列无） */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_VDEC1_PWR_ON, 0u, 0u },
  /* 6 PD_RKVDEC1 内存复位：等链上电、延时 20 µs、断内存电再上电，各 10 ms */
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VDEC1, RKG_VID_PMU_CHAIN,     RKG_VID_VDEC1_MEM_BIT,
     RKG_VID_VDEC1_MEM_BIT, 0u },
  {  6, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_REC_VDEC1, 0u,                    20u, 0u, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMPWR,    RKG_VID_VDEC1_PWR_OFF, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMSTATUS, RKG_VID_VDEC1_MEM_BIT,
     RKG_VID_VDEC1_MEM_BIT, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMPWR,    RKG_VID_VDEC1_PWR_ON, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VDEC1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_VDEC1_MEM_BIT, 0u },
  /* 7 等 PD_RKVDEC1 上电：0x290 bit8 为 1，10 ms */
  {  7, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, RKG_VID_VDEC1_REPAIR_BIT, RKG_VID_VDEC1_REPAIR_BIT,
     0u },
  /* 8 撤销 PD_RKVDEC1 的空闲请求：等 0x118 bit7 为 0，再等 0x120 bit7 为 0，各 10 ms */
  {  8, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_VDEC1_REQ_REL, 0u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  0u, RKG_VID_VDEC1_REQ_BIT, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_VDEC1_REQ_BIT, 0u },
  /* 9 打开 vdec1 的设备时钟：读回 bit0～8 全为 0（公共段的两个根时钟保持打开，本表不写 GATE_CON(44)） */
  {  9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_OPEN, RKG_VID_VDEC1_GATES,
     0u },
};

// 下电表（design.md 的"vdec1 下电"，4 个设计步 7 个子步）。本表在 vdec0 的下电链之前执行：PD_VDPU 仍上电、
//   它的时钟仍打开，本表不写 GATE_CON(44)、(45)。第 2 步等不到空闲时按 vdec0 的同一规则不断电
//   （返回失败、保留现场）
static const RKG_VID_SEQ_STEP RkgVidVdec1SeqDown[] = {
  /* 1 打开 PD_RKVDEC1 切换期间的时钟（判定列无） */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_SW, 0u, 0u },
  /* 2 请求 PD_RKVDEC1 总线空闲：等 0x118 bit7 为 1，再等 0x120 bit7 为 1，各 10 ms */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_VDEC1_REQ_REQ, 0u, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK,  RKG_VID_VDEC1_REQ_BIT, RKG_VID_VDEC1_REQ_BIT, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, RKG_VID_VDEC1_REQ_BIT, RKG_VID_VDEC1_REQ_BIT, 0u },
  /* 3 PD_RKVDEC1 断电：等 0x290 bit8 为 0，10 ms */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_VDEC1_PWR_OFF, 0u, 0u },
  {  3, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, RKG_VID_VDEC1_REPAIR_BIT, 0u },
  /* 4 关闭 vdec1 的九个门控：读回 bit0～8 全为 1 */
  {  4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_CLOSE, RKG_VID_VDEC1_GATES,
     RKG_VID_VDEC1_GATES },
};

#define RKG_VID_VDEC1_SEQ_UP_COUNT   ((uint32_t)(sizeof(RkgVidVdec1SeqUp) / sizeof(RkgVidVdec1SeqUp[0])))     // 17 个子步
#define RKG_VID_VDEC1_SEQ_DOWN_COUNT ((uint32_t)(sizeof(RkgVidVdec1SeqDown) / sizeof(RkgVidVdec1SeqDown[0]))) // 7 个子步

// 写前通知的序列名（RkgVidSeqStepName 按它取，video_vdec1_hw.c 的 vdec1 描述引用）：上电失败后的回退来自下电表，
//   上电这一趟里改称 vdec1-rollback；其余步骤表（上电、软复位、CRU 复位）用上下文的序列名
static const RKG_VID_SEQ_NAME RkgVidVdec1SeqNames[] = {
  { RkgVidVdec1SeqDown, RKG_VID_VDEC1_SEQ_DOWN_COUNT, NULL, "vdec1-rollback" },
};
#define RKG_VID_VDEC1_SEQ_NAMES ((uint32_t)(sizeof(RkgVidVdec1SeqNames) / sizeof(RkgVidVdec1SeqNames[0])))

// 下电表中设计步号不小于 No 的第一个子步的下标（No 一定在 1～4 内；表按步号不减排列）
static __inline uint32_t
RkgVidVdec1SeqDownFrom (uint32_t No)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_VDEC1_SEQ_DOWN_COUNT; I++) {
    if (RkgVidVdec1SeqDown[I].No >= No) {
      return I;
    }
  }
  return 0u;
}

// 上电（含失败与回退，design.md 的"vdec1 失败与回退"表）：先跑上电表；失败时按下电表的切片回退——
//   第 1～3 步失败只补下电第 4 步（关门控，还没有写 PMU），第 5～9 步失败从下电第 3 步起（先断 PD_RKVDEC1 的电
//   再关门控；刚上电、还没有访问者，不做空闲握手，对照 vdec0 段与 AV1 的同一规则）。第 4 步是纯读不会失败。
//   回退也失败时返回 BROKEN，调用者把状态记为"失效"；调用前提是"能否为 vdec1 上电"判定已通过
static __inline uint32_t
RkgVidVdec1SeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  uint32_t Rec[RKG_VID_REC_VDEC1 + 1u];
  uint32_t Beg;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDEC1] = 0u;
  if (RkgVidSeqRun(RkgVidVdec1SeqUp, RKG_VID_VDEC1_SEQ_UP_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  Beg = (Fail->Step <= 3u) ? RkgVidVdec1SeqDownFrom(4u) : RkgVidVdec1SeqDownFrom(3u);
  if (RkgVidSeqRun(&RkgVidVdec1SeqDown[Beg], RKG_VID_VDEC1_SEQ_DOWN_COUNT - Beg, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 下电：任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidVdec1SeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VDEC1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDEC1] = 0u;
  if (RkgVidSeqRun(RkgVidVdec1SeqDown, RKG_VID_VDEC1_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// ---- vdec1 的复位表 ---------------------------------------------------------------------------------------------------
// 两张表按 docs\video\platform\reset\design.md 的 vdec1 一节逐值生成，执行器 RkgVidSeqRun 原样复用。
//   软复位表与 vdec0 的同一张表换窗口（RKG_VID_SP_VDEC1）：写本窗口的 0x12C 启动、轮询 0x480 的 bit9；
//   CRU 复位表照编码核的三子步写法（拉住、延时、撤销，不做 PMU 空闲请求），拉住 bit2、3、6、7、8 五根
//   （BIU 的 bit4、bit5 不拉）。调用前提："能否访问 vdec1"判定已通过；复位之后两组 IOMMU 的分页要关闭再打开、
//   ID 核对与"失效"的处置由调用者（video_vdec1_hw.c 的复位入口）接在表后。

// 软复位的步骤表（5 个子步，与 video_calc.h 的 RkgVidSeqSoftRst 同一结构，窗口换成 vdec1 的）。
//   第 4 步等不到 bit9 时按失败返回，不执行第 5 步
#define RKG_VID_VDEC1_SOFT_RST_STEPS  5u

static const RKG_VID_SEQ_STEP RkgVidVdec1SeqSoftRst[RKG_VID_VDEC1_SOFT_RST_STEPS] = {
  /* 1 先清掉上一次留下的中断与就绪位，不读回 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC1, 0u, RKG_VID_VDEC1_RSTS, 0x00000000u, 0u, 0u },
  /* 2 启动软复位：bit20 整字直写 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC1, 0u, RKG_VID_VDEC1_SOFT, RKG_VID_VDEC1_SOFT_EN, 0u, 0u },
  /* 3 延时 5 µs */
  { 3, RKG_VID_SEQ_DELAY, RKG_VID_SP_VDEC1, 0u, 0u, 5u, 0u, 0u },
  /* 4 等软复位就绪：0x480 的 bit9，超时 10 ms */
  { 4, RKG_VID_SEQ_POLL, RKG_VID_SP_VDEC1, 0u, RKG_VID_VDEC1_RSTS, RKG_VID_VDEC1_SOFT_RDY, RKG_VID_VDEC1_SOFT_RDY,
    0u },
  /* 5 清就绪位与中断，不读回 */
  { 5, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDEC1, 0u, RKG_VID_VDEC1_RSTS, 0x00000000u, 0u, 0u },
};

// CRU 复位的步骤表（3 个子步：拉住、延时 5 µs、撤销，写法对照 video_venc_calc.h 的 RkgVidVenc0SeqRst）。
//   写使能只覆盖五根线（0x01CC），不写 BIU 的 bit4、bit5，也不含其余复位位；整字直写，同一寄存器里的其他位不变
#define RKG_VID_VDEC1_CRU_RST_STEPS  3u

static const RKG_VID_SEQ_STEP RkgVidVdec1SeqCruRst[RKG_VID_VDEC1_CRU_RST_STEPS] = {
  /* 1 拉住五根复位线，读回 bit2、3、6、7、8 为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST41, RKG_VID_VDEC1_RST41_HOLD, RKG_VID_VDEC1_RST_LINES,
    RKG_VID_VDEC1_RST_LINES },
  /* 2 延时 5 µs */
  { 2, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u },
  /* 3 撤销五根复位线（只写写使能），读回五根为 0 */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST41, RKG_VID_VDEC1_RST41_REL, RKG_VID_VDEC1_RST_LINES,
    0u },
};

// 软复位：返回 1 = 完成；返回 0 = 停在失败步，Fail 填步号、窗口内偏移、期望的位与最后读数。
//   软复位之后不重新打开分页：IOMMU 的寄存器不在软复位写的两个偏移内（与 vdec0 同一做法）
static __inline uint32_t
RkgVidVdec1SeqSoftReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VDEC1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDEC1] = 0u;
  return RkgVidSeqRun(RkgVidVdec1SeqSoftRst, RKG_VID_VDEC1_SOFT_RST_STEPS, Cb, Ctx, Rec, Fail);
}

// CRU 复位：返回 1 = 完成；0 = 停在失败步。失败时补一笔撤销：第 1 步的拉住已经写出（读回没通过说明写进去的值
//   不对）、第 3 步的撤销没有读回通过，两种情况都可能把复位线留在拉着的状态——照编码核与 AV1 的同一做法再写
//   一次撤销，不留单元在复位保持。撤销这一笔不经执行器的步骤循环，直接走写回调
static __inline uint32_t
RkgVidVdec1SeqCruReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VDEC1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDEC1] = 0u;
  if (RkgVidSeqRun(RkgVidVdec1SeqCruRst, RKG_VID_VDEC1_CRU_RST_STEPS, Cb, Ctx, Rec, Fail) != 0u) {
    return 1u;
  }
  if (Fail->Step == 1u || Fail->Step == 3u) {   // 复位线拉住过：先撤销一次，SOFTRST_CON(41) 的五根回到 0
    Cb->Wr(Ctx, RKG_VID_SP_CRU, RKG_VID_CRU_RST41, RKG_VID_VDEC1_RST41_REL);
  }
  return 0u;
}
