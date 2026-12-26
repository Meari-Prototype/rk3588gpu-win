// video_venc_calc.h：编码单元（VEPU580）的纯逻辑——ACPI 资源表里编码核 0/1 与其两组 IOMMU 的四块窗口的识别，
//   以及编码核的 PMU 与 CRU 位、快照与解码、"能否为编码单元上电"与"能否访问编码核 0/1"三项判定、目标分频、
//   两核的上电与下电表、两核的 CRU 复位表与软复位表，复位入口（软复位 → 等不到 bit2 时 CRU 复位 → 读 0x000 核对 →
//   两组重新打开分页）与它各阶段的失败分类，上电链与下电链的前置条件、链上的三张表（编码核的清中断、两组屏蔽）
//   与失败之后要关什么，0x02C 的解码表与认领、看门狗屏蔽、"编码在运行"标志与屏蔽的先后，作业的启动步骤（两段：两组
//   切换页目录之后的固定 8 笔、用户条目、屏障与启动位）、完成判定与失败作业的写表补写。四块的基址与最小长度
//   登记在 video_calc.h 的已知视频窗口表
//   （RKG_VID_WIN_VENC*），video_hw.c 的 RkgVidWinMapFromRes 调用本文件的识别、按结果建映射（只建映射、不访问寄存器：
//   编码单元的电源域可能断电，断电时读写寄存器会阻塞总线）。只计算、不访问硬件：输入是 ACPI 翻译后的资源表、
//   寄存器快照里的值与执行器回调读到的值，输出识别结果、判定结果与要写的寄存器内容；test\hosttest_core.c 直接
//   包含本文件做单测（run-core.ps1 只链接固定的几份 .c，所以纯函数一律放头文件）。基址、长度、位与写值的依据见
//   docs\video\platform\platform.md、docs\video\encode\kernel\platform.md 与 docs\external\rk3588-video\README.md。
// 文档：VID-ENC-KERN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"   // 窗口表 RKG_VID_WIN_VENC*、执行器与第 2 版的表经它带入；RKG_DISP_RES / RKG_DISP_RES_MEMORY 来自它包含的 rk_res_desc.h

// 识别的输出。序号按资源描述符顺序从 1 起，与显示窗口日志里的 "resource %u" 同一计法。
typedef struct _RKG_VID_VENC_WIN_RES {
  uint32_t HaveCore0;   // 1 = 认出编码核 0 的窗口（基址与长度都满足），Core0Pa/Core0Len 有效
  uint32_t HaveMmu0;    // 1 = 认出编码核 0 的 IOMMU 组窗口，Mmu0Pa/Mmu0Len 有效
  uint32_t HaveCore1;   // 1 = 认出编码核 1 的窗口，Core1Pa/Core1Len 有效
  uint32_t HaveMmu1;    // 1 = 认出编码核 1 的 IOMMU 组窗口，Mmu1Pa/Mmu1Len 有效
  uint32_t MemCount;    // 资源表里内存块总数
  uint32_t ShortIndex;  // 第一个基址在这四块之列但长度不足的内存块的序号；0 = 没有
  uint64_t Core0Pa;     // 认出的编码核 0 基址
  uint32_t Core0Len;    // 认出的编码核 0 长度
  uint64_t Mmu0Pa;      // 认出的编码核 0 的 IOMMU 组基址
  uint32_t Mmu0Len;     // 认出的编码核 0 的 IOMMU 组长度
  uint64_t Core1Pa;     // 认出的编码核 1 基址
  uint32_t Core1Len;    // 认出的编码核 1 长度
  uint64_t Mmu1Pa;      // 认出的编码核 1 的 IOMMU 组基址
  uint32_t Mmu1Len;     // 认出的编码核 1 的 IOMMU 组长度
} RKG_VID_VENC_WIN_RES;

// 从第 8 块内存起按基址识别编码核 0/1 的四块窗口。返回 1 = 至少认出一块；返回 0 = 一块都没有认出（旧表：
// 只有 vdec0 的八块内存、带 AV1 的十块内存，都是 0）。
// 识别与忽略规则和 vdec0（video_calc.h 的 RkgVidCalcWinFromRes）、AV1（video_av1_calc.h）相同：长度不足的块不
// 识别、只写出位置（调用者记一行日志）；同一基址出现多块时取第一块长度足够的，重复的忽略；基址不在这四块之列的块
// 这里不报，由 vdec0 的识别按未知块报出，避免同一块写出两行。第 8 块之前的内存块不参与识别（前 7 块归显示判定）。
// 调用条件：与 RkgVidCalcWinFromRes 相同，输入是翻译后资源表的原样副本；数组为空或个数为 0 时返回 0，不越界读。
static __inline uint32_t
RkgVidVencCalcWinFromRes (uint32_t Count, const RKG_DISP_RES *Res, RKG_VID_VENC_WIN_RES *Win)
{
  uint32_t I;
  uint32_t Mem = 0;

  Win->HaveCore0 = 0;
  Win->HaveMmu0 = 0;
  Win->HaveCore1 = 0;
  Win->HaveMmu1 = 0;
  Win->MemCount = 0;
  Win->ShortIndex = 0;
  Win->Core0Pa = 0;
  Win->Core0Len = 0;
  Win->Mmu0Pa = 0;
  Win->Mmu0Len = 0;
  Win->Core1Pa = 0;
  Win->Core1Len = 0;
  Win->Mmu1Pa = 0;
  Win->Mmu1Len = 0;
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
    if (Res[I].Pa == RKG_VID_WIN_VENC0_PHYS) {
      if (Win->HaveCore0 != 0) {
        continue;                            // 编码核 0 的窗口重复出现：已认出长度足够的一块，重复的忽略
      }
      if (Res[I].Len < RKG_VID_WIN_VENC0_LEN) {
        if (Win->ShortIndex == 0) {
          Win->ShortIndex = I + 1;           // 基址对上但长度不足：不识别，写出位置
        }
        continue;
      }
      Win->HaveCore0 = 1;
      Win->Core0Pa = Res[I].Pa;
      Win->Core0Len = Res[I].Len;
      continue;
    }
    if (Res[I].Pa == RKG_VID_WIN_VENC0_MMU_PHYS) {
      if (Win->HaveMmu0 != 0) {
        continue;                            // 编码核 0 的 IOMMU 组窗口重复出现：重复的忽略
      }
      if (Res[I].Len < RKG_VID_WIN_VENC0_MMU_LEN) {
        if (Win->ShortIndex == 0) {
          Win->ShortIndex = I + 1;
        }
        continue;
      }
      Win->HaveMmu0 = 1;
      Win->Mmu0Pa = Res[I].Pa;
      Win->Mmu0Len = Res[I].Len;
      continue;
    }
    if (Res[I].Pa == RKG_VID_WIN_VENC1_PHYS) {
      if (Win->HaveCore1 != 0) {
        continue;                            // 编码核 1 的窗口重复出现：重复的忽略
      }
      if (Res[I].Len < RKG_VID_WIN_VENC1_LEN) {
        if (Win->ShortIndex == 0) {
          Win->ShortIndex = I + 1;
        }
        continue;
      }
      Win->HaveCore1 = 1;
      Win->Core1Pa = Res[I].Pa;
      Win->Core1Len = Res[I].Len;
      continue;
    }
    if (Res[I].Pa == RKG_VID_WIN_VENC1_MMU_PHYS) {
      if (Win->HaveMmu1 != 0) {
        continue;                            // 编码核 1 的 IOMMU 组窗口重复出现：重复的忽略
      }
      if (Res[I].Len < RKG_VID_WIN_VENC1_MMU_LEN) {
        if (Win->ShortIndex == 0) {
          Win->ShortIndex = I + 1;
        }
        continue;
      }
      Win->HaveMmu1 = 1;
      Win->Mmu1Pa = Res[I].Pa;
      Win->Mmu1Len = Res[I].Len;
    }
  }
  Win->MemCount = Mem;
  return (Win->HaveCore0 != 0 || Win->HaveMmu0 != 0 || Win->HaveCore1 != 0 || Win->HaveMmu1 != 0) ? 1u : 0u;
}

// ---- 编码核的 CRU 寄存器偏移与位 --------------------------------------------------------------------------------------
// CRU 地址公式同 video_calc.h（CLKSEL_CON(n) = 0x300 + 4n、GATE_CON(n) = 0x800 + 4n、SOFTRST_CON(n) = 0xA00 + 4n）。
// 位与选源的依据：docs\video\platform\power-clock\platform.md 的"编码核的时钟"与"编码核的复位位"两节
// （主线时钟驱动的编码核时钟表、复位表与厂商设备树）。
//   CLKSEL_CON(102)：[1:0] hclk_rkvenc0_root 选源（clk_200m_src、clk_100m_src、clk_50m_src、xin24m，没有分频位）、
//   [8:7] aclk_rkvenc0_root 选源（GPLL、CPLL、NPLL）、[6:2] aclk 分频（÷(n+1)）、[15:14] clk_rkvenc0_core 选源
//   （GPLL、CPLL、AUPLL、NPLL）、[13:9] core 分频；CLKSEL_CON(104) 同一布局给核 1。
//   GATE_CON(47)：bit0 hclk_rkvenc0_root、bit1 aclk_rkvenc0_root、bit4 hclk_rkvenc0、bit5 aclk_rkvenc0、
//   bit6 clk_rkvenc0_core（bit2、bit3 主线与厂商都没有定义，本文件不碰）。GATE_CON(48)：bit0、1 核 1 的两个根、
//   bit2 hclk_rkvenc1_pre（链接 hclk_rkvenc0）、bit3 aclk_rkvenc1_pre（链接 aclk_rkvenc0）、bit4、5 核 1 的 hclk、
//   aclk、bit6 clk_rkvenc1_core。门控位为 1 = 时钟停止。
//   SOFTRST_CON(47)：bit2 H_RKVENC0_BIU、bit3 A_RKVENC0_BIU、bit4 H_RKVENC0、bit5 A_RKVENC0、bit6 RKVENC0_CORE
//   （位为 1 = 复位保持）；SOFTRST_CON(48) 同一布局给核 1。设备树只列 A、H、CORE 三根。
#define RKG_VID_CRU_SEL102       0x498u  // hclk_rkvenc0_root、aclk_rkvenc0_root 与 clk_rkvenc0_core 的选源与分频
#define RKG_VID_CRU_SEL104       0x4A0u  // 核 1 的同三个时钟
#define RKG_VID_CRU_GATE47       0x8BCu  // 核 0 的五个门控（bit0、1、4、5、6）；bit2、bit3 两份时钟驱动都没有定义，本文件不碰
#define RKG_VID_CRU_GATE48       0x8C0u  // 核 1 的七个门控（bit0～6）
#define RKG_VID_CRU_RST47        0xABCu  // 核 0 的五根复位线（bit2～6）
#define RKG_VID_CRU_RST48        0xAC0u  // 核 1 的五根复位线（bit2～6）

#define RKG_VID_VENC0_GATES      0x00000073u  // 核 0 的五个门控的掩码（GATE_CON(47) bit0、1、4、5、6）
#define RKG_VID_VENC1_GATES      0x0000007Fu  // 核 1 的七个门控的掩码（GATE_CON(48) bit0～6）
#define RKG_VID_VENC0_ROOT_GATES 0x00000033u  // 核 0 的四个根时钟与设备时钟（bit0、1、4、5）：核 1 挂在它们下面
#define RKG_VID_VENC1_LINK_GATES 0x0000000Cu  // 核 1 的两个链接门控（GATE_CON(48) bit2 hclk、bit3 aclk）
#define RKG_VID_VENC1_SWITCH_GATES (RKG_VID_VENC0_ROOT_GATES | RKG_VID_VENC1_LINK_GATES)  // 0x3F：核 1 切换期间开的六个
#define RKG_VID_VENC_RST_LINES   0x0000007Cu  // 两核的五根复位线（SOFTRST_CON(47)、48 的 bit2～6）

// PMU 的位（0x14C 的 pwr、0x10C/0x118/0x120 的握手、0x1F0/0x1F8 的内存、0x290 的 repair）。位号见
//   docs\video\platform\power-clock\platform.md 的"视频电源域的位"表：PD_VENC0 pwr bit6、repair bit5、
//   握手 bit4、内存 bit14；PD_VENC1 pwr bit7、repair bit6、握手 bit5、内存 bit15；PD_VCODEC pwr 与 status 都是 bit2
#define RKG_VID_VENC0_PWR_BIT    0x00000040u   // 0x14C bit6：写 1 断电
#define RKG_VID_VENC1_PWR_BIT    0x00000080u   // 0x14C bit7
#define RKG_VID_VENC0_REPAIR_BIT 0x00000020u   // 0x290 bit5：PD_VENC0 已上电且修复完成
#define RKG_VID_VENC1_REPAIR_BIT 0x00000040u   // 0x290 bit6
#define RKG_VID_VENC0_IDLE_BIT   0x00000010u   // 0x10C/0x118/0x120 的 bit4：空闲请求、应答与状态
#define RKG_VID_VENC1_IDLE_BIT   0x00000020u   // 0x10C/0x118/0x120 的 bit5
#define RKG_VID_VENC0_MEM_BIT    0x00004000u   // 0x1F0/0x1F8 bit14：内存电源链与内存状态
#define RKG_VID_VENC1_MEM_BIT    0x00008000u   // 0x1F0/0x1F8 bit15
#define RKG_VID_VCODEC_PWR_BIT   0x00000004u   // 0x14C bit2：PD_VCODEC 的 pwr（0 = 上电）
#define RKG_VID_VCODEC_STATUS_BIT 0x00000004u  // 0x180 bit2：PD_VCODEC 的 status（0 = 上电）

// PMU 与 CRU 的写值（写使能在高 16 位，整字直写）。内存复位写 0x1A0，位号与 pwr 相同（platform.md 的 PMU 表）：
//   核 0 写 0x00400040（断内存电）再 0x00400000（上电），核 1 写 0x00800080 再 0x00800000
#define RKG_VID_VENC0_PWR_ON     0x00400000u   // 0x14C ← 本值：PD_VENC0 上电
#define RKG_VID_VENC0_PWR_OFF    0x00400040u   // 0x14C ← 本值：PD_VENC0 断电
#define RKG_VID_VENC1_PWR_ON     0x00800000u   // 0x14C ← 本值：PD_VENC1 上电
#define RKG_VID_VENC1_PWR_OFF    0x00800080u   // 0x14C ← 本值：PD_VENC1 断电
#define RKG_VID_VENC0_MEM_OFF    0x00400040u   // 0x1A0 ← 本值：断 PD_VENC0 的内存电（位号同 pwr：写使能 0x0040、数据 bit6）
#define RKG_VID_VENC0_MEM_ON     0x00400000u   // 0x1A0 ← 本值：PD_VENC0 的内存上电
#define RKG_VID_VENC1_MEM_OFF    0x00800080u   // 0x1A0 ← 本值：断 PD_VENC1 的内存电（写使能 0x0080、数据 bit7）
#define RKG_VID_VENC1_MEM_ON     0x00800000u
#define RKG_VID_VENC0_REQ_REQ    0x00100010u   // 0x10C ← 本值：请求总线空闲（数据 bit4 = 1）
#define RKG_VID_VENC0_REQ_REL    0x00100000u   // 0x10C ← 本值：撤销空闲请求（只写写使能）
#define RKG_VID_VENC1_REQ_REQ    0x00200020u
#define RKG_VID_VENC1_REQ_REL    0x00200000u

// 门控的三笔写值（上电表第 1、3、6 步与下电表第 3 步）：关闭将要改动的门控、打开切换期间的时钟、打开核心时钟
#define RKG_VID_VENC0_GATE47_CLOSE  0x00730073u  // 关闭五个门控：写使能 0x0073、数据 0x0073
#define RKG_VID_VENC0_GATE47_SWITCH 0x00330000u  // 打开切换期间的四个：写使能 0x0033、数据 0
#define RKG_VID_VENC0_GATE47_OPEN   0x00400000u  // 打开核心时钟：写使能 0x0040、数据 0
#define RKG_VID_VENC1_GATE48_CLOSE  0x007F007Fu  // 关闭七个门控：写使能 0x007F、数据 0x007F
#define RKG_VID_VENC1_GATE48_SWITCH 0x003F0000u  // 打开切换期间的六个：写使能 0x003F、数据 0
#define RKG_VID_VENC1_GATE48_OPEN   0x00400000u  // 打开核心时钟：写使能 0x0040、数据 0

// 复位表的两笔写值：拉住 A、H、CORE 三根（写使能 0x0070、数据 0x0070），撤销时只写写使能
#define RKG_VID_VENC_RST_HOLD    0x00700070u
#define RKG_VID_VENC_RST_REL     0x00700000u

// 目标选源与分频（上电表第 2 步写 CLKSEL_CON(102)/(104)，一笔整字）：hclk_rkvenc0_root = clk_200m_src = 198 MHz
//   （选源 0，无分频位）、aclk_rkvenc0_root = GPLL ÷3 = 396 MHz（选源 0，分频字段写 2）、clk_rkvenc0_core = GPLL ÷2 =
//   594 MHz（选源 0，分频字段写 1）。三个频率都不高于设备树的上限（aclk 500 MHz、core 800 MHz）。写使能 0xFFFF 盖住
//   低 16 位的全部字段，取值按主线时钟驱动的字段位置推出。
#define RKG_VID_VENC_ACLK_DIV    2u                      // 分频字段的值：÷(2+1) = 3
#define RKG_VID_VENC_CORE_DIV    1u                      // 分频字段的值：÷(1+1) = 2
#define RKG_VID_VENC_SEL_WR      0xFFFF0208u             // 写值：写使能 0xFFFF、字段 0x0208
#define RKG_VID_VENC_SEL_MASK    0x0000FFFFu             // 读回核对的掩码（低 16 位）
#define RKG_VID_VENC_SEL_VAL     0x00000208u             // 掩码下的期望值
#define RKG_VID_VENC_HCLK_KHZ    198000u                 // clk_200m_src（固定源表）
#define RKG_VID_VENC_ACLK_KHZ    (RKG_VID_GPLL_KHZ / 3u) // 396000：目标频率（GPLL 可用时）
#define RKG_VID_VENC_CORE_KHZ    (RKG_VID_GPLL_KHZ / 2u) // 594000：目标频率（GPLL 可用时）

// ---- 编码核的快照：19 个 32 位寄存器，顺序固定 ----------------------------------------------------------------
// 复用 vdec0 快照（RKG_VID_SNAP）的 9 个 PMU 寄存器（同一组寄存器，读一次两边都覆盖），另读编码核专用的六个 CRU
//   寄存器（SEL102、SEL104、GATE47、GATE48、RST47、RST48）；GPLL 的四个寄存器与 vdec0 的 GPLL 段相同，"能否为
//   编码单元上电"的第 4 项（GPLL 可用）要用，一并放进本结构。结构另立，不改 RKG_VID_SNAP。
typedef struct _RKG_VID_VENC_SNAP {
  uint32_t Valid;               // 1 = 已从硬件读出；0 = PMU 或 CRU 没有映射，其余字段无意义
  /* PMU（9 个，与 RKG_VID_SNAP 同名同义） */
  uint32_t Req;                 // 0x10C
  uint32_t Ack;                 // 0x118
  uint32_t Idle;                // 0x120
  uint32_t Pwr;                 // 0x14C
  uint32_t Status;              // 0x180（PD_VENC0/1 没有 status 位，快照带上保持与 vdec0 同序）
  uint32_t MemPwr;              // 0x1A0
  uint32_t Chain;               // 0x1F0
  uint32_t MemStatus;           // 0x1F8
  uint32_t Repair;              // 0x290
  /* 编码核的 CRU（6 个） */
  uint32_t Sel102;              // CLKSEL_CON(102)
  uint32_t Sel104;              // CLKSEL_CON(104)
  uint32_t Gate47;              // GATE_CON(47)
  uint32_t Gate48;              // GATE_CON(48)
  uint32_t Rst47;               // SOFTRST_CON(47)
  uint32_t Rst48;               // SOFTRST_CON(48)
  /* GPLL（4 个，与 RKG_VID_SNAP 同名同义） */
  uint32_t GpllCon0;            // GPLL_CON0
  uint32_t GpllCon1;            // GPLL_CON1
  uint32_t GpllCon2;            // GPLL_CON2
  uint32_t ModeCon0;            // MODE_CON0
} RKG_VID_VENC_SNAP;

// 编码核专用的六个 CRU 寄存器单独平铺（探测出参的 SnapVenc 三行用它，每行 6 个字；顺序就是上面的声明顺序）
#define RKG_VID_VENC_CRU_REGS    6u

static __inline void
RkgVidVencCruFlatten (const RKG_VID_VENC_SNAP *Snap, uint32_t *Out)
{
  Out[0] = Snap->Sel102;         Out[1] = Snap->Sel104;     Out[2] = Snap->Gate47;
  Out[3] = Snap->Gate48;         Out[4] = Snap->Rst47;      Out[5] = Snap->Rst48;
}

// GPLL 的频率与核对：与 vdec0 同一组寄存器、同一算法，复用 video_calc.h 的 RkgVidGpll（它只读四个 GPLL 字段）
static __inline void
RkgVidVencGpll (const RKG_VID_VENC_SNAP *Snap, RKG_VID_GPLL *Out)
{
  RKG_VID_SNAP V;

  V.GpllCon0 = Snap->GpllCon0;
  V.GpllCon1 = Snap->GpllCon1;
  V.GpllCon2 = Snap->GpllCon2;
  V.ModeCon0 = Snap->ModeCon0;
  RkgVidGpll(&V, Out);
}

// 核 Core 的 GATE_CON 第 Bit 位（0 = 核 0 的 GATE_CON(47)、非 0 = 核 1 的 GATE_CON(48)；Bit 取 0～6）的时钟是否
//   打开：门控位为 0 = 打开
static __inline uint32_t
RkgVidVencGateOn (const RKG_VID_VENC_SNAP *Snap, uint32_t Core, uint32_t Bit)
{
  uint32_t Gate;

  if (Snap->Valid == 0u) {
    return 0u;
  }
  Gate = (Core != 0u) ? Snap->Gate48 : Snap->Gate47;
  return (~Gate >> Bit) & 1u;
}

// 核 Core 的 SOFTRST_CON 第 Idx 根复位线（0～4 对应 bit2～6：BIU 的 A、H 与 A、H、CORE）是否保持着
static __inline uint32_t
RkgVidVencRstHeld (const RKG_VID_VENC_SNAP *Snap, uint32_t Core, uint32_t Idx)
{
  uint32_t Rst;

  if (Snap->Valid == 0u) {
    return 1u;
  }
  Rst = (Core != 0u) ? Snap->Rst48 : Snap->Rst47;
  return (Rst >> (Idx + 2u)) & 1u;
}

// ---- 编码核的三个时钟：源、分频与频率 ---------------------------------------------------------------------------------
// 与 vdec0 的十时钟同一套结构（RKG_VID_CLK、RKG_VID_CLKSRC_*、RkgVidClkSrcKhz 复用）：CLKSEL_CON(102)/(104) 里
//   有字段的三个时钟。两个设备的 hclk、aclk 与两个链接门控挂在根时钟下，没有自己的字段，门控的开关用
//   RkgVidVencGateOn 解（位见 platform.md 的编码核时钟一节）。
#define RKG_VID_VENC_CLK_COUNT   3u

// SrcLo/SrcW、DivLo/DivW 是选源与分频字段的最低位与位数（0 宽 = 没有该字段）；GateBit 是 GATE_CON(47)/(48) 的门控位
typedef struct _RKG_VID_VENC_CLK_DESC {
  uint8_t  SrcLo;
  uint8_t  SrcW;
  uint8_t  DivLo;
  uint8_t  DivW;
  uint8_t  GateBit;
} RKG_VID_VENC_CLK_DESC;

static const RKG_VID_VENC_CLK_DESC RkgVidVencClkDesc[RKG_VID_VENC_CLK_COUNT] = {
  /* 0 hclk_rkvencN_root */ {  0u, 2u,  0u, 0u, 0u },
  /* 1 aclk_rkvencN_root */ {  7u, 2u,  2u, 5u, 1u },
  /* 2 clk_rkvencN_core  */ { 14u, 2u,  9u, 5u, 6u },
};

// 日志用的时钟名，按核序号（0、1）与 RkgVidVencClkDesc 的顺序
static const char *const RkgVidVencClkName[2][RKG_VID_VENC_CLK_COUNT] = {
  { "hclk_rkvenc0_root", "aclk_rkvenc0_root", "clk_rkvenc0_core" },
  { "hclk_rkvenc1_root", "aclk_rkvenc1_root", "clk_rkvenc1_core" },
};

// 选源编码 → RKG_VID_CLKSRC_*，每行按该时钟选源字段的取值顺序。aclk 的驱动只有三个父时钟
//   （gpll_cpll_npll_p），第 4 种编码没有定义，解码为 UNKNOWN；core 的四种按 gpll_cpll_aupll_npll_p
static const uint8_t RkgVidVencClkMux[RKG_VID_VENC_CLK_COUNT][4] = {
  /* 0 hclk_rkvencN_root */ { RKG_VID_CLKSRC_200M, RKG_VID_CLKSRC_100M, RKG_VID_CLKSRC_50M, RKG_VID_CLKSRC_XIN24M },
  /* 1 aclk_rkvencN_root */ { RKG_VID_CLKSRC_GPLL, RKG_VID_CLKSRC_CPLL, RKG_VID_CLKSRC_NPLL, RKG_VID_CLKSRC_UNKNOWN },
  /* 2 clk_rkvencN_core  */ { RKG_VID_CLKSRC_GPLL, RKG_VID_CLKSRC_CPLL, RKG_VID_CLKSRC_AUPLL, RKG_VID_CLKSRC_NPLL },
};

// 解码核 Core 的三个时钟（Sel 取 SEL102 或 SEL104，Gate 取 GATE47 或 GATE48）。Gpll 传 RkgVidVencGpll 的结果；
//   Clks 是 RKG_VID_CLK[RKG_VID_VENC_CLK_COUNT]，顺序与 RkgVidVencClkDesc 相同
static __inline void
RkgVidVencClks (uint32_t Core, const RKG_VID_VENC_SNAP *Snap, const RKG_VID_GPLL *Gpll, RKG_VID_CLK *Clks)
{
  uint32_t Sel = (Core != 0u) ? Snap->Sel104 : Snap->Sel102;
  uint32_t Gate = (Core != 0u) ? Snap->Gate48 : Snap->Gate47;
  uint32_t I;

  for (I = 0u; I < RKG_VID_VENC_CLK_COUNT; I++) {
    const RKG_VID_VENC_CLK_DESC *D = &RkgVidVencClkDesc[I];
    uint32_t Src = RkgVidVencClkMux[I][RkgVidClkField(Sel, D->SrcLo, D->SrcW)];
    uint32_t Khz = (Src == RKG_VID_CLKSRC_GPLL) ? Gpll->Khz : RkgVidClkSrcKhz[Src];

    Clks[I].Name = RkgVidVencClkName[(Core != 0u) ? 1u : 0u][I];
    Clks[I].Src = Src;
    Clks[I].Div = RkgVidClkField(Sel, D->DivLo, D->DivW) + 1u;
    Clks[I].Khz = Khz / Clks[I].Div;
    Clks[I].GateOn = (Snap->Valid == 0u) ? 0u : ((~Gate >> D->GateBit) & 1u);
  }
}

// ---- 三项判定 --------------------------------------------------------------------------------------------------------
// 结果结构、失败填法与"同一原因只写第一次"的记法复用 video_calc.h 的 RKG_VID_CHK、RkgVidChkFail 与
//   RkgVidChkLogAgain（Space 用 RKG_VID_SP_PMU 与 RKG_VID_SP_CRU，偏移按各自的基址算）。返回 1 = 全部满足；
//   返回 0 = Fail 填第一个不满足的项。调用前提：编码核的两块窗口已映射（快照读得到）。
// 能否为编码单元上电（两个核都断电才允许；上电表按核执行，见下面的 RkgVidVencCanPowerOn1）：
//   1. 快照有效；2. PD_VCODEC 已上电（0x14C bit2 为 0、0x180 bit2 为 0，两者一致才算上电）；
//   3. PD_VENC0、PD_VENC1 都已断电（0x14C bit6、bit7 为 1，且 0x290 bit5、bit6 为 0）；
//   4. GPLL 可用（PLL 模式、k 为 0、1188 MHz）。
static __inline uint32_t
RkgVidVencCanPowerOn (const RKG_VID_VENC_SNAP *Snap, RKG_VID_CHK *Fail)
{
  RKG_VID_GPLL G;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Pwr & RKG_VID_VCODEC_PWR_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Status & RKG_VID_VCODEC_STATUS_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_STATUS, Snap->Status);
  }
  if ((Snap->Pwr & (RKG_VID_VENC0_PWR_BIT | RKG_VID_VENC1_PWR_BIT)) !=
      (RKG_VID_VENC0_PWR_BIT | RKG_VID_VENC1_PWR_BIT)) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Repair & (RKG_VID_VENC0_REPAIR_BIT | RKG_VID_VENC1_REPAIR_BIT)) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  RkgVidVencGpll(Snap, &G);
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

// 能否为编码核 1 上电（核 1 的前提是核 0 已上电：它的两个链接门控挂在核 0 的 hclk、aclk 下，PD_VENC1 在
//   PD_VENC0 下）。项 1～4 与上一函数相同，位换成核 1 的；第 5 项要求核 0 已上电（0x290 bit5 为 1）且撤出空闲
//   （0x120 bit4 为 0）。核 0 未上电或还在空闲时在第 5 项拒绝。
static __inline uint32_t
RkgVidVencCanPowerOn1 (const RKG_VID_VENC_SNAP *Snap, RKG_VID_CHK *Fail)
{
  RKG_VID_GPLL G;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Pwr & RKG_VID_VCODEC_PWR_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Status & RKG_VID_VCODEC_STATUS_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_STATUS, Snap->Status);
  }
  if ((Snap->Pwr & RKG_VID_VENC1_PWR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Repair & RKG_VID_VENC1_REPAIR_BIT) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  RkgVidVencGpll(Snap, &G);
  if (G.Mode != RKG_VID_GPLL_MODE_PLL) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0, Snap->ModeCon0);
  }
  if ((Snap->GpllCon2 & 0xFFFFu) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2, Snap->GpllCon2);
  }
  if (G.Khz != RKG_VID_GPLL_KHZ) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0, Snap->GpllCon0);
  }
  if ((Snap->Repair & RKG_VID_VENC0_REPAIR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);   // 核 0 未上电
  }
  if ((Snap->Idle & RKG_VID_VENC0_IDLE_BIT) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);       // 核 0 还在空闲
  }
  return 1u;
}

// 能否访问编码核 0（上电表完成之后、读写编码核 0 窗口的任何寄存器之前重读快照做本判定，不通过时不读写）：
//   1. 0x290 bit5 为 1（PD_VENC0 已上电）；2. 0x120 bit4 为 0（总线已撤出空闲）；
//   3. GATE_CON(47) 的 bit0、1、4、5、6 为 0（五个门控已打开）；4. SOFTRST_CON(47) 的 bit2～6 为 0（五根复位线都
//   没有拉着）。
static __inline uint32_t
RkgVidVencCanAccess0 (const RKG_VID_VENC_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if ((Snap->Valid == 0u) || ((Snap->Repair & RKG_VID_VENC0_REPAIR_BIT) == 0u)) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_VENC0_IDLE_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate47 & RKG_VID_VENC0_GATES) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, Snap->Gate47);
  }
  if ((Snap->Rst47 & RKG_VID_VENC_RST_LINES) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST47, Snap->Rst47);
  }
  return 1u;
}

// 能否访问编码核 1：项 1～4 与上一函数相同，位换成核 1 的（0x290 bit6、0x120 bit5、GATE_CON(48) bit0～6、
//   SOFTRST_CON(48) bit2～6）；第 5 项要求 GATE_CON(47) 的 bit0、1、4、5 为 0（核 1 的四个时钟挂在核 0 的根时钟
//   与设备时钟下，它们打开着才轮得到核 1）。
static __inline uint32_t
RkgVidVencCanAccess1 (const RKG_VID_VENC_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if ((Snap->Valid == 0u) || ((Snap->Repair & RKG_VID_VENC1_REPAIR_BIT) == 0u)) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_VENC1_IDLE_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate48 & RKG_VID_VENC1_GATES) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE48, Snap->Gate48);
  }
  if ((Snap->Rst48 & RKG_VID_VENC_RST_LINES) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST48, Snap->Rst48);
  }
  if ((Snap->Gate47 & RKG_VID_VENC0_ROOT_GATES) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, Snap->Gate47);
  }
  return 1u;
}

// 核 0 能否下电（核 0 的下电表执行之前重读快照做本判定）：核 1 必须已经断电。PD_VENC1 在 PD_VENC0 下，核 1 的两个
//   链接门控挂在核 0 的 hclk、aclk 下；核 1 的下电链没有走完（失效而"在运行"仍为真、停单元失败、关闭分页失败、下电表
//   失败）时核 1 仍带电，此时给核 0 断电等于切掉核 1 的父域与父时钟，ISR 再读核 1 的窗口会挂总线。设备树把 PD_VENC1
//   写在 PD_VENC0 之下，时钟驱动把核 1 的两个链接门控挂在核 0 的 hclk、aclk 下
//   [参考: ext-src/rockchip-kernel-rk3588s-dtsi/rk3588s.dtsi:3908-3933]
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2432-2433]。
//   判定项：1. 快照有效；2. 0x14C bit7 为 1（PD_VENC1 的断电请求已置）；3. 0x290 bit6 为 0（PD_VENC1 已断电）。
//   返回 1 = 核 1 已断电，可以给核 0 下电；返回 0 = Fail 填第一个不满足的项
static __inline uint32_t
RkgVidVencCanPowerOff0 (const RKG_VID_VENC_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Pwr & RKG_VID_VENC1_PWR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Repair & RKG_VID_VENC1_REPAIR_BIT) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  return 1u;
}

// ---- 两核的上电与下电表 ----------------------------------------------------------------------------------------------
// 表按 docs\video\platform\power-clock\design.md 的编码核一节与 docs\video\encode\kernel\platform.md 逐值生成，
//   是纯代码，执行器 RkgVidSeqRun 原样复用（video_seq_calc.h）：经 RKG_VID_SEQ_CB 的四个回调访问寄存器，主机单测用
//   模拟寄存器运行同一份代码。每笔写都是整字直写，不读改写，不写表外的位。调用前提：核 0 的
//   "能否为编码单元上电"判定已通过；核 1 另要"能否为编码核 1 上电"（核 0 已上电）通过。两核的表都不写另一核的
//   窗口、不写 PMU 的 pwr 以外的域。
// 步骤表与 AV1 的两张表同一形状；差别：切换期间的时钟在 GATE_CON(47)/(48) 自己的五个（七个）门控上，PD_VCODEC
//   与 vdec0 无关（固件保持上电，"能否为编码单元上电"只核对），复位不属于上电表（CRU 复位表另立）。
#define RKG_VID_REC_VENC0        4u      // 核 0 上电第 4 步记录：0x1F8 bit14（记录号顺延 1、2、3）
#define RKG_VID_REC_VENC1        5u      // 核 1 上电第 4 步记录：0x1F8 bit15

// 核 0 上电表（9 个设计步 16 个子步；第 6 步的内存复位子步挂第 4 步的记录）。读回核对：第 1 步核对 bit0、1、4、5、6
//   全为 1，第 2 步核对写使能内的字段等于目标，第 3 步核对切换期间的四个为 0，第 6 步核对五位为 0
static const RKG_VID_SEQ_STEP RkgVidVenc0SeqUp[] = {
  /* 1 关闭将要改动的五个门控（只服务编码核 0；"能否为编码单元上电"已确认它断电）：读回五位全为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE47, RKG_VID_VENC0_GATE47_CLOSE,
     RKG_VID_VENC0_GATES, RKG_VID_VENC0_GATES },
  /* 2 写选源与分频：hclk 198 MHz、aclk GPLL÷3 = 396 MHz、core GPLL÷2 = 594 MHz；读回字段等于目标 */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL102, RKG_VID_VENC_SEL_WR, RKG_VID_VENC_SEL_MASK,
     RKG_VID_VENC_SEL_VAL },
  /* 3 打开 PD_VENC0 切换期间的时钟：读回四个全为 0 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE47, RKG_VID_VENC0_GATE47_SWITCH,
     RKG_VID_VENC0_ROOT_GATES, 0u },
  /* 4 记录 PD_VENC0 的内存状态：0x1F8 bit14 为 0（内存仍上电）时执行第 6 步 */
  {  4, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_REC_VENC0, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_VENC0_MEM_BIT, 0u },
  /* 5 PD_VENC0 上电（判定列无） */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_VENC0_PWR_ON, 0u, 0u },
  /* 6 PD_VENC0 内存复位：等链上电、延时 20 µs、断内存电再上电，各 10 ms */
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VENC0, RKG_VID_PMU_CHAIN, RKG_VID_VENC0_MEM_BIT,
     RKG_VID_VENC0_MEM_BIT, 0u },
  {  6, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_REC_VENC0, 0u, 20u, 0u, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VENC0, RKG_VID_PMU_MEMPWR, RKG_VID_VENC0_MEM_OFF, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VENC0, RKG_VID_PMU_MEMSTATUS, RKG_VID_VENC0_MEM_BIT,
     RKG_VID_VENC0_MEM_BIT, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VENC0, RKG_VID_PMU_MEMPWR, RKG_VID_VENC0_MEM_ON, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VENC0, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_VENC0_MEM_BIT, 0u },
  /* 7 等 PD_VENC0 上电：0x290 bit5 为 1，10 ms */
  {  7, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, RKG_VID_VENC0_REPAIR_BIT,
     RKG_VID_VENC0_REPAIR_BIT, 0u },
  /* 8 撤销 PD_VENC0 的空闲请求：等 0x118 bit4 为 0，再等 0x120 bit4 为 0，各 10 ms */
  {  8, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_VENC0_REQ_REL, 0u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, 0u, RKG_VID_VENC0_IDLE_BIT, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_VENC0_IDLE_BIT, 0u },
  /* 9 打开编码核 0 的核心时钟：读回五位全为 0 */
  {  9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE47, RKG_VID_VENC0_GATE47_OPEN,
     RKG_VID_VENC0_GATES, 0u },
};

// 核 0 下电表（3 个设计步 6 个子步）。第 1 步等不到空闲时不断电（返回失败、保留现场），与 vdec0 同一规则
static const RKG_VID_SEQ_STEP RkgVidVenc0SeqDown[] = {
  /* 1 请求 PD_VENC0 总线空闲：等 0x118 bit4 为 1，再等 0x120 bit4 为 1，各 10 ms */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_VENC0_REQ_REQ, 0u, 0u },
  {  1, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, RKG_VID_VENC0_IDLE_BIT, RKG_VID_VENC0_IDLE_BIT, 0u },
  {  1, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, RKG_VID_VENC0_IDLE_BIT, RKG_VID_VENC0_IDLE_BIT, 0u },
  /* 2 PD_VENC0 断电：等 0x290 bit5 为 0，10 ms */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_VENC0_PWR_OFF, 0u, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, RKG_VID_VENC0_REPAIR_BIT, 0u },
  /* 3 关闭编码核 0 的五个门控：读回五位全为 1 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE47, RKG_VID_VENC0_GATE47_CLOSE,
     RKG_VID_VENC0_GATES, RKG_VID_VENC0_GATES },
};

// 核 1 上电表（16 个子步，同一形状）：切换期间开 bit0～5、最后开 bit6；pwr bit7、握手 bit5、内存 bit15、repair bit6
static const RKG_VID_SEQ_STEP RkgVidVenc1SeqUp[] = {
  /* 1 关闭将要改动的七个门控（含两个链接门控）：读回七位全为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE48, RKG_VID_VENC1_GATE48_CLOSE,
     RKG_VID_VENC1_GATES, RKG_VID_VENC1_GATES },
  /* 2 写核 1 的选源与分频（与核 0 同一组目标值） */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL104, RKG_VID_VENC_SEL_WR, RKG_VID_VENC_SEL_MASK,
     RKG_VID_VENC_SEL_VAL },
  /* 3 打开 PD_VENC1 切换期间的六个门控：读回全为 0 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE48, RKG_VID_VENC1_GATE48_SWITCH,
     RKG_VID_VENC1_SWITCH_GATES, 0u },
  /* 4 记录 PD_VENC1 的内存状态：0x1F8 bit15 为 0 时执行第 6 步 */
  {  4, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_REC_VENC1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_VENC1_MEM_BIT, 0u },
  /* 5 PD_VENC1 上电 */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_VENC1_PWR_ON, 0u, 0u },
  /* 6 PD_VENC1 内存复位：等链上电、延时 20 µs、断内存电再上电，各 10 ms */
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VENC1, RKG_VID_PMU_CHAIN, RKG_VID_VENC1_MEM_BIT,
     RKG_VID_VENC1_MEM_BIT, 0u },
  {  6, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_REC_VENC1, 0u, 20u, 0u, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VENC1, RKG_VID_PMU_MEMPWR, RKG_VID_VENC1_MEM_OFF, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VENC1, RKG_VID_PMU_MEMSTATUS, RKG_VID_VENC1_MEM_BIT,
     RKG_VID_VENC1_MEM_BIT, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_REC_VENC1, RKG_VID_PMU_MEMPWR, RKG_VID_VENC1_MEM_ON, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_REC_VENC1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_VENC1_MEM_BIT, 0u },
  /* 7 等 PD_VENC1 上电：0x290 bit6 为 1，10 ms */
  {  7, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, RKG_VID_VENC1_REPAIR_BIT,
     RKG_VID_VENC1_REPAIR_BIT, 0u },
  /* 8 撤销 PD_VENC1 的空闲请求：等 0x118 bit5 为 0，再等 0x120 bit5 为 0，各 10 ms */
  {  8, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_VENC1_REQ_REL, 0u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, 0u, RKG_VID_VENC1_IDLE_BIT, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_VENC1_IDLE_BIT, 0u },
  /* 9 打开编码核 1 的核心时钟：读回七位全为 0 */
  {  9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE48, RKG_VID_VENC1_GATE48_OPEN,
     RKG_VID_VENC1_GATES, 0u },
};

// 核 1 下电表（6 个子步）：pwr bit7、握手 bit5、七个门控
static const RKG_VID_SEQ_STEP RkgVidVenc1SeqDown[] = {
  /* 1 请求 PD_VENC1 总线空闲：等 0x118 bit5 为 1，再等 0x120 bit5 为 1，各 10 ms */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_VENC1_REQ_REQ, 0u, 0u },
  {  1, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, RKG_VID_VENC1_IDLE_BIT, RKG_VID_VENC1_IDLE_BIT, 0u },
  {  1, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, RKG_VID_VENC1_IDLE_BIT, RKG_VID_VENC1_IDLE_BIT, 0u },
  /* 2 PD_VENC1 断电：等 0x290 bit6 为 0，10 ms */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_VENC1_PWR_OFF, 0u, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, RKG_VID_VENC1_REPAIR_BIT, 0u },
  /* 3 关闭编码核 1 的七个门控：读回七位全为 1 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE48, RKG_VID_VENC1_GATE48_CLOSE,
     RKG_VID_VENC1_GATES, RKG_VID_VENC1_GATES },
};

#define RKG_VID_VENC0_SEQ_UP_COUNT   ((uint32_t)(sizeof(RkgVidVenc0SeqUp) / sizeof(RkgVidVenc0SeqUp[0])))     // 16
#define RKG_VID_VENC0_SEQ_DOWN_COUNT ((uint32_t)(sizeof(RkgVidVenc0SeqDown) / sizeof(RkgVidVenc0SeqDown[0]))) // 6
#define RKG_VID_VENC1_SEQ_UP_COUNT   ((uint32_t)(sizeof(RkgVidVenc1SeqUp) / sizeof(RkgVidVenc1SeqUp[0])))     // 16
#define RKG_VID_VENC1_SEQ_DOWN_COUNT ((uint32_t)(sizeof(RkgVidVenc1SeqDown) / sizeof(RkgVidVenc1SeqDown[0]))) // 6

// 写前通知的序列名（RkgVidSeqStepName 按它取，video_venc_hw.c 的编码描述引用）：四张表各有名字（含核号），下电表在上电
//   这一趟里（上电失败后的回退）改称回退
static const RKG_VID_SEQ_NAME RkgVidVencSeqNames[] = {
  { RkgVidVenc0SeqUp, RKG_VID_VENC0_SEQ_UP_COUNT, "venc0-power-on", NULL },
  { RkgVidVenc1SeqUp, RKG_VID_VENC1_SEQ_UP_COUNT, "venc1-power-on", NULL },
  { RkgVidVenc0SeqDown, RKG_VID_VENC0_SEQ_DOWN_COUNT, "venc0-power-off", "venc0-rollback" },
  { RkgVidVenc1SeqDown, RKG_VID_VENC1_SEQ_DOWN_COUNT, "venc1-power-off", "venc1-rollback" },
};
#define RKG_VID_VENC_SEQ_NAMES ((uint32_t)(sizeof(RkgVidVencSeqNames) / sizeof(RkgVidVencSeqNames[0])))

// 上电：跑核 Core 的上电表。返回 1 = 完成；0 = 停在失败步（Fail 填步号、组、偏移、期望值与最后读数）。本函数
//   不回退：失败时单元可能已经上了半程，调用者（上电链）按已执行的步骤反序关闭（下电表的切片），与 AV1 的
//   RkgVidAv1SeqPowerOn 同一做法。Rec 的记录号按核取 4、5
static __inline uint32_t
RkgVidVencSeqPowerOn (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VENC1 + 1u];
  const RKG_VID_SEQ_STEP *T = (Core != 0u) ? RkgVidVenc1SeqUp : RkgVidVenc0SeqUp;
  uint32_t Count = (Core != 0u) ? RKG_VID_VENC1_SEQ_UP_COUNT : RKG_VID_VENC0_SEQ_UP_COUNT;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  return RkgVidSeqRun(T, Count, Cb, Ctx, Rec, Fail);
}

// 下电：跑核 Core 的下电表。返回 1 = 完成；0 = 停在失败步（调用者把状态记为"失效"）——下电任一步失败不再继续
static __inline uint32_t
RkgVidVencSeqPowerOff (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VENC1 + 1u];
  const RKG_VID_SEQ_STEP *T = (Core != 0u) ? RkgVidVenc1SeqDown : RkgVidVenc0SeqDown;
  uint32_t Count = (Core != 0u) ? RKG_VID_VENC1_SEQ_DOWN_COUNT : RKG_VID_VENC0_SEQ_DOWN_COUNT;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  return RkgVidSeqRun(T, Count, Cb, Ctx, Rec, Fail);
}

// ---- 两核的 CRU 复位表 ----------------------------------------------------------------------------------------------
// 表按 docs\video\platform\reset\design.md 的编码核一节逐值生成，执行器 RkgVidSeqRun 原样复用。走厂商的写法：
//   拉住 A、H、CORE 三根复位线（BIU 的两根不拉），5 µs 后撤销。不做 PMU 空闲请求：设备树给编码核带
//   rockchip,skip-pmu-idle-request，厂商的 CRU 复位也不做。软复位（编码窗口的 0x014 起的三笔）在下一节的表里，
//   与复位线是两条路径。调用前提："能否访问编码核 0/1"判定已通过。拉住的读回核对与撤销的读回核对都只查 bit4～6。
#define RKG_VID_VENC_SEQ_RST_STEPS  3u   // 3 个子步：拉住、延时 5 µs、撤销

static const RKG_VID_SEQ_STEP RkgVidVenc0SeqRst[RKG_VID_VENC_SEQ_RST_STEPS] = {
  /* 1 拉住五根复位线里的 A、H、CORE 三根（写使能 0x0070），读回 bit4～6 为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST47, RKG_VID_VENC_RST_HOLD,
     0x00000070u, 0x00000070u },
  /* 2 延时 5 µs */
  {  2, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u },
  /* 3 撤销三根复位线（只写写使能），读回 bit4～6 为 0 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST47, RKG_VID_VENC_RST_REL, 0x00000070u, 0u },
};

static const RKG_VID_SEQ_STEP RkgVidVenc1SeqRst[RKG_VID_VENC_SEQ_RST_STEPS] = {
  /* 1 拉住核 1 的三根，读回 bit4～6 为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST48, RKG_VID_VENC_RST_HOLD,
     0x00000070u, 0x00000070u },
  /* 2 延时 5 µs */
  {  2, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u },
  /* 3 撤销三根，读回 bit4～6 为 0 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST48, RKG_VID_VENC_RST_REL, 0x00000070u, 0u },
};

// 复位：跑核 Core 的复位表。返回 1 = 完成；0 = 停在失败步。失败时补一笔撤销：第 1 步的拉住已经写出（读回没通过
//   说明写进去的值不对）、第 3 步的撤销没有读回通过，两种情况都可能把复位线留在拉着的状态——照 AV1 的同一做法再写
//   一次撤销，不留单元在复位保持
static __inline uint32_t
RkgVidVencSeqReset (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VENC1 + 1u];
  const RKG_VID_SEQ_STEP *T = (Core != 0u) ? RkgVidVenc1SeqRst : RkgVidVenc0SeqRst;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  if (RkgVidSeqRun(T, RKG_VID_VENC_SEQ_RST_STEPS, Cb, Ctx, Rec, Fail) != 0u) {
    return 1u;
  }
  Cb->Wr(Ctx, RKG_VID_SP_CRU, (Core != 0u) ? RKG_VID_CRU_RST48 : RKG_VID_CRU_RST47, RKG_VID_VENC_RST_REL);
  return 0u;
}

// ---- 探测单元 3、4（编码核 0/1）的读数表与判定 -----------------------------------------------------------------------
// 模式 1 在"能否访问编码核 0/1"判定通过之后读下表的 6 个寄存器，只读不写：编码核的 0x000（ID，厂商在探测时读一次）
//   与 0x02C（状态，厂商的 ISR 读它），两组 IOMMU 的 DTE_ADDR 与 STATUS（Linux 在打开 IOMMU 与中断处理时读，
//   见 docs\video\iommu\rk-iommu\platform.md 的"Linux 读这些寄存器的状态"）。不读表外的寄存器。
// IOMMU 的组 0 在窗口 +0x00、组 1 在 +0x40（每组 0x40 字节），组内 DTE_ADDR 在 +0x00、STATUS 在 +0x04。
#define RKG_VID_VENC_CORE_ID      0x000u  // 编码核窗口内的 ID 寄存器
#define RKG_VID_VENC_CORE_STATUS  0x02Cu  // 编码核窗口内的状态寄存器（完成、错误与看门狗位，归中断一节）
#define RKG_VID_VENC_MMU_GROUP0   0x000u  // 编码核的 IOMMU 组 0 在组窗口内的基址
#define RKG_VID_VENC_MMU_GROUP1   0x040u  // 组 1
#define RKG_VID_VENC_MMU_DTE      0x000u  // 组内 DTE_ADDR 的偏移
#define RKG_VID_VENC_MMU_STATUS   0x004u  // 组内 STATUS 的偏移

#define RKG_VID_SP_VENC      5u   // 偏移是编码核窗口内的偏移（读数表、探测的读数与软复位的步骤表用）
#define RKG_VID_SP_VENC_MMU  6u   // 偏移是编码核的 IOMMU 组窗口内的偏移

#define RKG_VID_VENC_PROBE_READ_COUNT 6u
#define RKG_VID_VENC_PROBE_READ_HWID  0u   // 编码核的 0x000
#define RKG_VID_VENC_PROBE_READ_STAT  1u   // 编码核的 0x02C
#define RKG_VID_VENC_PROBE_READ_DTE0  2u   // 组 0 的 DTE_ADDR
#define RKG_VID_VENC_PROBE_READ_ST0   3u   // 组 0 的 STATUS
#define RKG_VID_VENC_PROBE_READ_DTE1  4u   // 组 1 的 DTE_ADDR
#define RKG_VID_VENC_PROBE_READ_ST1   5u   // 组 1 的 STATUS

// 读数表的行：在哪个窗口（RKG_VID_SP_VENC 或 RKG_VID_SP_VENC_MMU）的哪个偏移。顺序就是读出的顺序，出参的
//   HwId 与 Mmu 按下标取（RkgVidVencProbeFillOut）
typedef struct _RKG_VID_VENC_PROBE_READ {
  uint8_t  Win;
  uint16_t Off;
} RKG_VID_VENC_PROBE_READ;

static const RKG_VID_VENC_PROBE_READ RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_COUNT] = {
  { RKG_VID_SP_VENC,     RKG_VID_VENC_CORE_ID },
  { RKG_VID_SP_VENC,     RKG_VID_VENC_CORE_STATUS },
  { RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP0 + RKG_VID_VENC_MMU_DTE },
  { RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP0 + RKG_VID_VENC_MMU_STATUS },
  { RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP1 + RKG_VID_VENC_MMU_DTE },
  { RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP1 + RKG_VID_VENC_MMU_STATUS },
};

// 读数 → 探测出参：HwId 收编码核的 0x000；Mmu[0][0]、Mmu[0][1] 收组 0 的 DTE_ADDR 与 STATUS，Mmu[1][0]、Mmu[1][1]
//   同形状收组 1；Mmu 的其余六格填 0（单元 0 的 Mmu 前两格也是 DTE_ADDR 与 STATUS，含义相同）
static __inline void
RkgVidVencProbeFillOut (const uint32_t *Val, uint32_t *HwId, uint32_t *Mmu)
{
  uint32_t I;

  *HwId = Val[RKG_VID_VENC_PROBE_READ_HWID];
  for (I = 0u; I < 10u; I++) {
    Mmu[I] = 0u;
  }
  Mmu[0] = Val[RKG_VID_VENC_PROBE_READ_DTE0];
  Mmu[1] = Val[RKG_VID_VENC_PROBE_READ_ST0];
  Mmu[5] = Val[RKG_VID_VENC_PROBE_READ_DTE1];
  Mmu[6] = Val[RKG_VID_VENC_PROBE_READ_ST1];
}

// 模式 1 读数的判定：编码核的 0x000 为 0 或 0xFFFFFFFF 时无效（编码核的上电链已在开发板上通过，判定只要求 ID 不是这两个
//   值）；任一组 STATUS 为 0xFFFFFFFF 时无效（与单元 0 同一判据，vdec0 的 STATUS 板上读数是 0x00000018）。
//   0x02C 与两组 DTE_ADDR 不判：分页还没打开时 DTE_ADDR 可以是 0，空闲的编码核 0x02C 也可以是 0，没有可用的
//   期望值。返回 1 = 有效；返回 0 = Fail 填第一个无效的读数：项（1 ID、2 组 0 STATUS、3 组 1 STATUS）、
//   Space（RKG_VID_SP_VENC 或 RKG_VID_SP_VENC_MMU）、窗口内偏移与读数。
static __inline uint32_t
RkgVidVencProbeReadsOk (const uint32_t *Val, RKG_VID_CHK *Fail)
{
  static const uint8_t Judged[3] = { RKG_VID_VENC_PROBE_READ_HWID, RKG_VID_VENC_PROBE_READ_ST0,
                                     RKG_VID_VENC_PROBE_READ_ST1 };
  uint32_t I;
  uint32_t V;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_VENC;
  Fail->Off = 0u;
  Fail->Val = 0u;
  for (I = 0u; I < 3u; I++) {
    V = Val[Judged[I]];
    if (I == 0u) {
      if (V == 0u || V == 0xFFFFFFFFu) {
        return RkgVidChkFail(Fail, 1u, RkgVidVencProbeReadOff[Judged[I]].Win,
                             RkgVidVencProbeReadOff[Judged[I]].Off, V);
      }
    } else if (V == 0xFFFFFFFFu) {
      return RkgVidChkFail(Fail, I + 1u, RkgVidVencProbeReadOff[Judged[I]].Win,
                           RkgVidVencProbeReadOff[Judged[I]].Off, V);
    }
  }
  return 1u;
}

// ---- 编码核的软复位（编码窗口的控制段）与它的两组 IOMMU -------------------------------------------------------------
// 软复位的步骤表按 docs\video\platform\reset\design.md 的编码核一节逐值生成，执行器 RkgVidSeqRunPolls 执行。它是
//   与复位线并行的另一条路径：只把该核带回可编程的初始状态，不动电源域、不动门控、不动 IOMMU 的分页。
//   控制段的三处寄存器：0x014 是清除请求（1 = 安全清除、2 = 启动前的准备、0 = 空闲），0x024 是中断屏蔽
//   （位为 1 = 屏蔽），0x028 是中断清除（写 1 清），0x02C 是状态（bit2 = 安全清除完成）。写的是编码核窗口，
//   寄存器组 RKG_VID_SP_VENC，偏移按该核的窗口算：两个核的表相同，由调用者的回调按核选窗口（RKG_VID_SEQ_CTX
//   的 Unit）。
//   依据：厂商内核 mpp_rkvenc2.c 的软复位序列（rkvenc_soft_reset）；行号见 reset/design.md 的编码核软复位一节。
#define RKG_VID_VENC_CLEAR        0x014u                // 清除请求
#define RKG_VID_VENC_INTMASK      0x024u                // 中断屏蔽
#define RKG_VID_VENC_INTCLR       0x028u                // 中断清除
#define RKG_VID_VENC_IRQ_ALL      0x000003FFu           // 0x024 ← 本值：屏蔽全部十个中断（厂商复位的第一笔）
#define RKG_VID_VENC_CLR_SAFE     1u                    // 0x014 ← 本值：请求安全清除
#define RKG_VID_VENC_CLR_PREP     2u                    // 0x014 ← 本值：启动编码前的准备（厂商注释"避免页错误"）
#define RKG_VID_VENC_CLR_IDLE     0u                    // 0x014 ← 本值：空闲
#define RKG_VID_VENC_ST_SAFE      0x00000004u           // 0x02C 的 bit2：安全清除完成
// 等 bit2 的轮询上限：每 1 µs 读一次，共读 5 次，约 5 µs。厂商以 readl_relaxed_poll_timeout 等同一位，上限 5 µs，
//   等不到时只记一行、照样写完其余各笔，再改走 CRU 复位
#define RKG_VID_VENC_RST_POLLS    5u

// 软复位的步骤表（reset/design.md 的编码核软复位一节，8 个子步），写序与厂商 rkvenc_soft_reset 逐笔相同。第 3 步
//   等不到 bit2 不算失败：第 4～8 步照样执行，结果记为"超时"，由调用者改走 CRU 复位。六笔写不读回核对：安全清除与
//   中断寄存器的读回语义没有资料，清源是否生效由第 3 步的读数与之后的读核对
#define RKG_VID_VENC_SOFT_RST_STEPS  8u
#define RKG_VID_VENC_SOFT_WAIT_STEPS 3u   // 前三个子步：屏蔽、请求安全清除、等 bit2；其后五个子步无论第 3 步的结果都执行
#define RKG_VID_VENC_SOFT_WAIT_STEP  3u   // 等 bit2 的子步号

static const RKG_VID_SEQ_STEP RkgVidVencSeqSoftRst[RKG_VID_VENC_SOFT_RST_STEPS] = {
  /* 1 屏蔽全部中断：0x024 ← 0x3FF（厂商复位的第一笔） */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_INTMASK, RKG_VID_VENC_IRQ_ALL, 0u, 0u, 0u },
  /* 2 请求安全清除：0x014 ← 1 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_SAFE, 0u, 0u, 0u },
  /* 3 等安全清除完成：0x02C 的 bit2 为 1，上限约 5 µs；等不到时照样执行第 4～8 步 */
  { 3, RKG_VID_SEQ_POLL,  RKG_VID_SP_VENC, 0u, RKG_VID_VENC_CORE_STATUS, RKG_VID_VENC_ST_SAFE, RKG_VID_VENC_ST_SAFE,
    0u, 0u },
  /* 4 启动前的准备：0x014 ← 2 */
  { 4, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_PREP, 0u, 0u, 0u },
  /* 5 延时 5 µs */
  { 5, RKG_VID_SEQ_DELAY, RKG_VID_SP_VENC, 0u, 0u, 5u, 0u, 0u, 0u },
  /* 6 回到空闲：0x014 ← 0 */
  { 6, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_IDLE, 0u, 0u, 0u },
  /* 7 清全部中断：0x028 ← 0xFFFFFFFF */
  { 7, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_INTCLR, 0xFFFFFFFFu, 0u, 0u, 0u },
  /* 8 清状态：0x02C ← 0 */
  { 8, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_CORE_STATUS, 0u, 0u, 0u, 0u },
};

// 软复位的结果。超时不是失败：八个子步都已执行，只是安全清除没有确认完成，调用者接着走 CRU 复位
#define RKG_VID_VENC_SOFT_FAILED   0u   // 停在第 3 步以外的子步（六笔写不读回，实际不会出现）：Fail 填失败点
#define RKG_VID_VENC_SOFT_DONE     1u   // bit2 在轮询上限内置起，八个子步都已执行
#define RKG_VID_VENC_SOFT_TIMEOUT  2u   // bit2 在轮询上限内没有置起，八个子步仍都已执行：Fail 留第 3 步的读数与轮询次数

// 软复位：分两段跑上面的一张表——前三个子步（屏蔽、请求、等 bit2），再五个子步（0x014 ← 2、5 µs、0x014 ← 0、
//   清中断、清状态）。第 3 步等不到 bit2 时 Fail 留下第 3 步的失败点（步号、偏移、期望值、最后读数、轮询次数），
//   后五个子步照样执行，与厂商 rkvenc_soft_reset 在 readl_relaxed_poll_timeout 超时之后的写序相同。返回
//   RKG_VID_VENC_SOFT_*；后五个子步不会失败（没有读回与轮询），失败时 Fail 填那一步
static __inline uint32_t
RkgVidVencSeqSoftReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t         Rec[RKG_VID_REC_VENC1 + 1u];
  RKG_VID_SEQ_FAIL Tail;
  uint32_t         Res = RKG_VID_VENC_SOFT_DONE;

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  if (RkgVidSeqRunPolls(RkgVidVencSeqSoftRst, RKG_VID_VENC_SOFT_WAIT_STEPS, Cb, Ctx, Rec, Fail,
                        RKG_VID_VENC_RST_POLLS) == 0u) {
    if (Fail->Step != RKG_VID_VENC_SOFT_WAIT_STEP) {
      return RKG_VID_VENC_SOFT_FAILED;
    }
    Res = RKG_VID_VENC_SOFT_TIMEOUT;
  }
  if (RkgVidSeqRunPolls(RkgVidVencSeqSoftRst + RKG_VID_VENC_SOFT_WAIT_STEPS,
                        RKG_VID_VENC_SOFT_RST_STEPS - RKG_VID_VENC_SOFT_WAIT_STEPS, Cb, Ctx, Rec, &Tail,
                        RKG_VID_VENC_RST_POLLS) == 0u) {
    *Fail = Tail;
    return RKG_VID_VENC_SOFT_FAILED;
  }
  return Res;
}

// 编码核的两组 IOMMU：组 0 在它的 IOMMU 组窗口 +0x00、组 1 在 +0x40（每组 0x40 字节），寄存器组
//   RKG_VID_SP_VENC_MMU。打开、关闭分页的表与 vdec0 的同一份（rk_iommu_v2.h 的 RkgVidMmu*Table），按这一份基址执行
static const uint16_t RkgVidVencMmuBase[RKG_VID_MMU_GROUPS] = { RKG_VID_VENC_MMU_GROUP0, RKG_VID_VENC_MMU_GROUP1 };
// 两组、不发强制复位：编码核的 IOMMU 节点带 rockchip,disable-mmu-reset
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4992]
static const RKG_VID_MMU_BANK RkgVidVencMmuBank = { RkgVidVencMmuBase, RKG_VID_SP_VENC_MMU, 2u, 0u };

// ---- 编码核的中断：0x02C 的解码表、认领判据、看门狗屏蔽与标志的先后 ------------------------------------------------
// 编码核 0 的三路电平中断（编码核 SPI 101、它的 IOMMU 组 0/1 SPI 99/100）与 vdec0、AV1 的四路进同一个 ISR：
//   由 video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述调用编码核 0 的分支（RkgVidVencIsr），排在 AV1 的分支
//   （RkgVidAv1Isr）之后；RkgVidDpcAll 按 RkgVidDpcOrder 调用 RkgVidVencDpc，排在 RkgVidAv1Dpc 之后。编码核 1 的三路（SPI 104、它的两组 SPI 102/103）在核 0 之后另立同样的分支
//   （video_venc_hw.c 的 RkgVidVenc1Isr / RkgVidVenc1Dpc）：两个核的寄存器偏移相同、位义相同，本节的一张表两核共用。
// 厂商的 ISR：读 0x02C，为 0 不认领；写 0x028 ← 读数清源；bit8（看门狗）置起时写 0x024 ← bit8，注释写"防止看门狗
//   中断风暴"——看门狗触发之后编码核仍在计时、会反复置起这一位。位表与十项的名称取自同一份寄存器定义，做法与
//   vdec0 的 0x380、AV1 的 swreg1 两节相同：认领、解码、计数与日志都按这里的一张表。
//   依据：ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c（读 0x02C、写 0x028、看门狗屏蔽
//   三笔与位名）、ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h（0x02C 的十位）。
// 0x02C 的位：bit0 完成、bit1 链表节点完成、bit2 安全清除完成、bit3 片完成、bit4 码流溢出、bit5 总线写满、
//   bit6 写总线错、bit7 读总线错、bit8 看门狗、bit9 链表错
#define RKG_VID_VENC_ST_DONE    0x00000001u   // bit0 完成
#define RKG_VID_VENC_ST_LNODE   0x00000002u   // bit1 链表节点完成
// bit2 安全清除完成是上面的 RKG_VID_VENC_ST_SAFE（软复位第 3 步轮询它，同一份位表）
#define RKG_VID_VENC_ST_SLICE   0x00000008u   // bit3 片完成
#define RKG_VID_VENC_ST_OVFL    0x00000010u   // bit4 码流溢出（本驱动按失败上报，不续编）
#define RKG_VID_VENC_ST_BRSP    0x00000020u   // bit5 总线写满（厂商的错误掩码里有这一位）
#define RKG_VID_VENC_ST_WBUS    0x00000040u   // bit6 写总线错
#define RKG_VID_VENC_ST_RBUS    0x00000080u   // bit7 读总线错
#define RKG_VID_VENC_ST_WDG     0x00000100u   // bit8 看门狗
#define RKG_VID_VENC_ST_LKTERR  0x00000200u   // bit9 链表错
#define RKG_VID_VENC_ST_MASK    0x000003FFu   // 上面十位的掩码（0x020、0x024、0x028 的位面相同）
#define RKG_VID_VENC_ST_ERR     0x000003F0u   // bit4～bit9：溢出、总线写满与四个错误位（日志走 E 级）

// 0x02C 的解码项：十位各一项，DPC 逐项计数与写行（写法对照 video_calc.h 的 RkgVidVdec0StBits 与
//   video_av1_calc.h 的 RkgVidAv1StBits）。位号就是下标（0 = bit0），表里仍逐项列出，读的人不必回头算
#define RKG_VID_VENC_ST_COUNT   10u

static const uint8_t RkgVidVencStBitNo[RKG_VID_VENC_ST_COUNT] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u };

// 把 0x02C 的读数解成置起的项：把各项的下标写进 Idx，返回项数。表外的位（bit10 以上，寄存器没有定义）不解，
//   读数原样留在待处理位里，与 AV1 的 pic_inf 同一处理
static __inline uint32_t
RkgVidVencStBits (uint32_t Reg, uint32_t *Idx)
{
  uint32_t N = 0u;
  uint32_t I;

  for (I = 0u; I < RKG_VID_VENC_ST_COUNT; I++) {
    if ((Reg & (1u << RkgVidVencStBitNo[I])) != 0u) {
      Idx[N++] = I;
    }
  }
  return N;
}

// 各解码项在日志行括号里的名称，下标同 RkgVidVencStBitNo（video_venc_hw.c 的 RkgVidVencDpc 写行时取用）
static const char *const RkgVidVencStName[RKG_VID_VENC_ST_COUNT] = {
  "done", "link node done", "safe clear done", "slice done", "stream overflow",
  "bus write full", "write bus error", "read bus error", "watchdog", "link error"
};

// 解码项的日志级别（下标同 RkgVidVencStBitNo）：bit0～bit3 是完成类，正常作业也会置起，走 D；bit4～bit9 是溢出与
//   五个错误位，走 E。溢出也走 E：本驱动把溢出判为失败（厂商在溢出时移动写指针续编，本驱动不做）
static __inline char
RkgVidVencStLevel (uint32_t Idx)
{
  if (Idx >= RKG_VID_VENC_ST_COUNT) {
    return 'E';
  }
  return (((1u << RkgVidVencStBitNo[Idx]) & RKG_VID_VENC_ST_ERR) != 0u) ? 'E' : 'D';
}

// ISR 的认领判据：0x02C 非 0 就认领（厂商的 ISR 只在读数为 0 时返回 IRQ_NONE）。不按位掩码判：定义之外的位
//   （bit10 以上）不构成中断源，但读数非 0 时写 0x028 ← 读数同样能撤掉电平线，认领比丢掉安全
static __inline uint32_t
RkgVidVencIrqClaim (uint32_t Stat)
{
  return (Stat != 0u) ? 1u : 0u;
}

// 看门狗位置起时要写进 0x024 的值，未置起时返回 0（不写）。0x024 是整字写的逐位屏蔽（1 = 屏蔽）：写 0x100 之后
//   寄存器就是 0x100，bit8 置 1，其余九位写 0。作业路径已把 0x024 写 0，因此这一笔只改到 bit8；链上 0x020 为 0，
//   其余九位即使解屏蔽也不产生中断。上电链第 5 步与下电链第 3 步会重写 0x3FF
#define RKG_VID_VENC_INTMASK_WD RKG_VID_VENC_ST_WDG

static __inline uint32_t
RkgVidVencWatchdogMask (uint32_t Stat)
{
  return ((Stat & RKG_VID_VENC_ST_WDG) != 0u) ? RKG_VID_VENC_INTMASK_WD : 0u;
}

// "编码在运行"标志与中断的先后（interrupts/design.md 的编码核一节），硬件入口（video_venc_hw.c 的上电链、下电链与
//   复位入口）按这个次序调用本文件的表：
//   上电链：0x020 ← 0 与 0x028 ← 0xFFFFFFFF → 两组 INT_MASK ← 0（打开分页）→ 置标志 → 两组 INT_MASK ← 3；
//   下电链与复位入口：两组 INT_MASK ← 0 → 0x020 ← 0、0x024 ← 0x3FF（RkgVidVencSeqChainDown）→ 清标志 → 关闭两组分页
//   （复位入口是重新打开分页）。
//   不变量：标志为假时 0x020 与两组 INT_MASK 都为 0——置标志之前没有认领者，电平线在标志为假期间不会被撤掉，只能靠
//   "屏蔽为 0"保证中断不会到来。先屏蔽再清标志：反过来的话，屏蔽之前的最后一路中断落在标志为假的状态里被丢掉，
//   电平线保持（与 vdec0 的"屏蔽与标志的先后"同一理由）。

// ---- 探测模式 2 的复位与分页两段 ------------------------------------------------------------------------------------
// 单元 3、4 的模式 2：软复位 →（安全清除等不到时）该核的 CRU 复位 → 用设备级的空页目录打开该核的两组分页。读数、
//   关闭分页与下电由探测体接在这之后；读数里的 0x02C 与两组 STATUS 就是复位之后的结果。两段各自失败时停在 Stage，
//   表失败的点在 Seq 与 Mmu 里
#define RKG_VID_VENC_M2_OK     0u   // 两段都完成
#define RKG_VID_VENC_M2_RESET  1u   // 复位段失败（软复位的步骤表，或 Cru 为 1 时的 CRU 复位表）：Seq 填失败点
#define RKG_VID_VENC_M2_MMU    2u   // 打开该核的两组分页失败：Mmu 填失败的一组、回退的一组与失败点

typedef struct _RKG_VID_VENC_M2 {
  uint32_t         Stage;   // RKG_VID_VENC_M2_*
  uint32_t         Code;    // 打开分页的结果（RKG_VID_MMU_*；Stage 为 MMU 时有效，BROKEN = 已打开的组也关不掉）
  uint32_t         Cru;     // 1 = 软复位等不到 bit2，执行了该核的 CRU 复位
  RKG_VID_SEQ_FAIL Soft;    // Cru 为 1 时：软复位第 3 步的读数与轮询次数（原因行用）
  RKG_VID_SEQ_FAIL Seq;
  RKG_VID_MMU_RUN  Mmu;
} RKG_VID_VENC_M2;

// 模式 2 的前半段：软复位 →（等不到 bit2 时）核 Core 的 CRU 复位 → 打开两组分页（Dte 是空页目录物理地址的编码，
//   由调用者先分配；用 RkgVidMmuBankVdec0 同一张设备级空页目录）。复位段与复位入口（RkgVidVencRstRun）同一取舍：
//   软复位超时不算失败，接着拉该核的 A、H、CORE 三根复位线。返回 1 = 两段都完成；0 = 失败，Stage 指出哪一段，后一段
//   不再执行。已打开的组由 RkgVidMmuOnRunBank 按"关闭分页"倒序关掉；CRU 复位表失败时由 RkgVidVencSeqReset 补写撤销
static __inline uint32_t
RkgVidVencMode2Run (uint32_t Core, uint32_t Dte, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_VENC_M2 *Run)
{
  uint32_t Soft;

  Run->Stage = RKG_VID_VENC_M2_RESET;
  Run->Code = RKG_VID_MMU_OK;
  Run->Cru = 0u;
  Soft = RkgVidVencSeqSoftReset(Cb, Ctx, &Run->Seq);
  Run->Soft = Run->Seq;
  if (Soft == RKG_VID_VENC_SOFT_FAILED) {
    return 0u;
  }
  if (Soft == RKG_VID_VENC_SOFT_TIMEOUT) {
    Run->Cru = 1u;
    if (RkgVidVencSeqReset(Core, Cb, Ctx, &Run->Seq) == 0u) {
      return 0u;
    }
  }
  Run->Stage = RKG_VID_VENC_M2_MMU;
  Run->Code = RkgVidMmuOnRunBank(Cb, Ctx, &RkgVidVencMmuBank, Dte, &Run->Mmu);
  if (Run->Code != RKG_VID_MMU_OK) {
    return 0u;
  }
  Run->Stage = RKG_VID_VENC_M2_OK;
  return 1u;
}

// ---- 探测单元 3、4 的序列：快照、两核的上电与下电、上电失败后的回退 ------------------------------------------------
// 与 AV1 的探测同一做法：本节的函数是纯代码，经执行器的回调访问 PMU 与 CRU，主机单测用模拟寄存器运行同一份；
//   video_venc_hw.c 只提供 MMIO 回调、两块窗口的检查、"能否访问"判定之后的读数、日志与出参。
// 单元 3 与单元 4 的区别只有核 1 的一段：单元 3 只上电、下电核 0；单元 4 先核 0、再核 1（核 1 的两个链接门控挂
//   在核 0 的 hclk、aclk 下，PD_VENC1 挂在 PD_VENC0 下），下电反序（先核 1、再核 0）。

// 快照：19 个寄存器（PMU 9 个、编码核的 CRU 6 个、GPLL 4 个），次序同 RKG_VID_VENC_SNAP 的字段，读法是 video_calc.h
//   的 RkgVidSnapRdTab（三个单元同一份）。调用前提：PMU 与 CRU 两块窗口已映射（与 vdec0、AV1 的快照同一前提，本函数
//   不另判）
#define RKG_VID_VENC_SNAP_REGS   19u

static const RKG_VID_SNAP_REG RkgVidVencSnapRegs[RKG_VID_VENC_SNAP_REGS] = {
  { RKG_VID_SP_PMU, RKG_VID_PMU_REQ },       { RKG_VID_SP_PMU, RKG_VID_PMU_ACK },
  { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },      { RKG_VID_SP_PMU, RKG_VID_PMU_PWR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_STATUS },    { RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN },     { RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS },
  { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL102 },    { RKG_VID_SP_CRU, RKG_VID_CRU_SEL104 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE47 },    { RKG_VID_SP_CRU, RKG_VID_CRU_GATE48 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_RST47 },     { RKG_VID_SP_CRU, RKG_VID_CRU_RST48 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0 }, { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2 }, { RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0 },
};

static __inline void
RkgVidVencSnapRd (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_VENC_SNAP *Snap)
{
  RkgVidSnapRdTab(Cb, Ctx, RkgVidVencSnapRegs, RKG_VID_VENC_SNAP_REGS, (uint32_t *)(void *)Snap);
}
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_VENC_SNAP) == (1u + RKG_VID_VENC_SNAP_REGS) * sizeof(uint32_t),
                      "RkgVidVencSnapRegs lists every register of RKG_VID_VENC_SNAP in field order");

// 上电表停在第 UpStep 步之后的回退：按步号取下电表的后缀。第 1～3 步只改了门控与选源、电源没动，只补下电表的
//   第 3 步（关门控）；第 5～9 步单元已经上电或可能上电，执行整条下电表（先请求空闲再断电）。第 4 步是纯读、
//   不会失败。返回 1 = 回退完成；0 = 回退也失败（电源状态不明，调用者不再补写）
static __inline uint32_t
RkgVidVencSeqRollback (uint32_t Core, uint32_t UpStep, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Roll)
{
  const RKG_VID_SEQ_STEP *T = (Core != 0u) ? RkgVidVenc1SeqDown : RkgVidVenc0SeqDown;
  uint32_t Count = (Core != 0u) ? RKG_VID_VENC1_SEQ_DOWN_COUNT : RKG_VID_VENC0_SEQ_DOWN_COUNT;
  uint32_t Beg = 0u;
  uint32_t Rec[RKG_VID_REC_VENC1 + 1u];
  uint32_t I;

  if (UpStep <= 3u) {                        // 只在门控与选源上动过写：从下电表的第 3 步起
    for (I = 0u; I < Count; I++) {
      if (T[I].No >= 3u) {
        Beg = I;
        break;
      }
    }
  }
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  return RkgVidSeqRun(&T[Beg], Count - Beg, Cb, Ctx, Rec, Roll);
}

// 编码核 0 的上电与下电，返回值与 vdec0 的 RkgVidSeqPowerOn / RkgVidSeqPowerOff 同一套（RKG_VID_SEQ_DONE / _FAILED /
//   _BROKEN）：三个单元的上电与下电入口（video_hw.c 的 RkgVidUnitPowerOn / RkgVidUnitPowerOff）经单元描述调它们。
//   写的寄存器与次序就是核 0 的上电表加失败后的回退（与 RkgVidVencUnitUp(0) 的核 0 一段同一份），下电是核 0 的下电表
static __inline uint32_t
RkgVidVenc0SeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  if (RkgVidVencSeqPowerOn(0u, Cb, Ctx, Fail) != 0u) {
    return RKG_VID_SEQ_DONE;
  }
  return (RkgVidVencSeqRollback(0u, Fail->Step, Cb, Ctx, Roll) != 0u) ? RKG_VID_SEQ_FAILED : RKG_VID_SEQ_BROKEN;
}

static __inline uint32_t
RkgVidVenc0SeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  return (RkgVidVencSeqPowerOff(0u, Cb, Ctx, Fail) != 0u) ? RKG_VID_SEQ_DONE : RKG_VID_SEQ_BROKEN;
}

// 编码核 1 单独的上电与下电（核 0 由上电链保持上电，核 1 的上电链只动核 1 的表）：上电表失败时按已执行的子步回退
//   到核 1 断电，与 RkgVidVenc0SeqPowerOn 同一套返回值。核 1 的上电表只写 PMU 与 CRU，不读写核 0 的窗口与门控
static __inline uint32_t
RkgVidVenc1SeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  if (RkgVidVencSeqPowerOn(1u, Cb, Ctx, Fail) != 0u) {
    return RKG_VID_SEQ_DONE;
  }
  return (RkgVidVencSeqRollback(1u, Fail->Step, Cb, Ctx, Roll) != 0u) ? RKG_VID_SEQ_FAILED : RKG_VID_SEQ_BROKEN;
}

static __inline uint32_t
RkgVidVenc1SeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  return (RkgVidVencSeqPowerOff(1u, Cb, Ctx, Fail) != 0u) ? RKG_VID_SEQ_DONE : RKG_VID_SEQ_BROKEN;
}

// 序列失败的段（RKG_VID_VENC_RUN 的 Fail）
#define RKG_VID_VENC_RUN_OK       0u   // 成功
#define RKG_VID_VENC_RUN_UP0      1u   // 核 0 的上电表（含它的回退）
#define RKG_VID_VENC_RUN_CHK1     2u   // "能否为编码核 1 上电"判定（核 0 关回断电也记这一段）
#define RKG_VID_VENC_RUN_UP1      3u   // 核 1 的上电表（含它的回退与核 0 的关闭）
#define RKG_VID_VENC_RUN_DOWN1    4u   // 核 1 的下电表
#define RKG_VID_VENC_RUN_DOWN0    5u   // 核 0 的下电表
#define RKG_VID_VENC_RUN_ROLLBACK 6u   // 上电失败后的回退也失败：电源状态不明

// 一次上电或下电的进出参。Unit 取 0（只核 0，探测单元 3）或 1（核 0 与核 1，探测单元 4）；
//   Core0On/Core1On 记"这一核由上电表打开、还没有关回"；Fail 与 FailCore 是失败的段与核（ROLLBACK 时是回退失败
//   的那一核）；Chk 是核 1 前提判定拒绝的原因，Seq 与 Roll 是上电/下电表与回退的失败点
typedef struct _RKG_VID_VENC_RUN {
  uint32_t           Unit;
  uint32_t           Core0On;
  uint32_t           Core1On;
  uint32_t           Fail;
  uint32_t           FailCore;
  uint32_t           RollFail;   // 1 = 回退失败而段保持原样（核 1 的前提判定拒绝之后关核 0 也失败）：Chk 里的项、
                                 //   偏移与读数仍是拒绝的原因，Roll 是关核 0 的失败点，FailCore 指明哪一核
  RKG_VID_CHK        Chk;
  RKG_VID_SEQ_FAIL   Seq;
  RKG_VID_SEQ_FAIL   Roll;
} RKG_VID_VENC_RUN;

static __inline void
RkgVidVencRunInit (uint32_t Unit, RKG_VID_VENC_RUN *Run)
{
  Run->Unit = Unit;
  Run->Core0On = 0u;
  Run->Core1On = 0u;
  Run->Fail = RKG_VID_VENC_RUN_OK;
  Run->FailCore = 0u;
  Run->RollFail = 0u;
  Run->Chk.Item = 0u;
  Run->Chk.Space = RKG_VID_SP_PMU;
  Run->Chk.Off = 0u;
  Run->Chk.Val = 0u;
  Run->Seq.Step = 0u;
  Run->Seq.Space = RKG_VID_SP_PMU;
  Run->Seq.Off = 0u;
  Run->Seq.Expect = 0u;
  Run->Seq.Last = 0u;
  Run->Seq.Polls = 0u;
  Run->Roll = Run->Seq;
}

// 上电：核 0 上电表 →（单元 4）读快照做"能否为编码核 1 上电"判定 → 核 1 上电表。任一段失败按已上电的核反序
//   回退，返回 0；回退也失败时 Fail 为 ROLLBACK（电源状态不明，调用者不再补写）。调用前提："能否为编码单元上电"
//   判定已通过（由调用者在进入本函数之前做，它用的快照也是出参的上电前那一行）
static __inline uint32_t
RkgVidVencUnitUp (uint32_t Unit, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_VENC_RUN *Run)
{
  RKG_VID_VENC_SNAP Snap;

  RkgVidVencRunInit(Unit, Run);
  if (RkgVidVencSeqPowerOn(0u, Cb, Ctx, &Run->Seq) == 0u) {
    Run->Fail = RKG_VID_VENC_RUN_UP0;
    if (RkgVidVencSeqRollback(0u, Run->Seq.Step, Cb, Ctx, &Run->Roll) == 0u) {
      Run->Fail = RKG_VID_VENC_RUN_ROLLBACK;
    }
    return 0u;
  }
  Run->Core0On = 1u;
  if (Unit == 0u) {
    return 1u;
  }
  // 核 1 的前提：核 0 已上电且撤出空闲（核 1 的门控挂在核 0 的根时钟下）。不通过时把核 0 关回断电；关不掉时
  //   段保持 CHK1（判定的项、偏移与读数留在 Chk 里，调用者据此写原因），另由 RollFail 与 Roll 给出关核 0 的失败点
  RkgVidVencSnapRd(Cb, Ctx, &Snap);
  if (RkgVidVencCanPowerOn1(&Snap, &Run->Chk) == 0u) {
    Run->Fail = RKG_VID_VENC_RUN_CHK1;
    if (RkgVidVencSeqPowerOff(0u, Cb, Ctx, &Run->Roll) == 0u) {
      Run->RollFail = 1u;                      // 核 0 还上着电：电源状态不明
      return 0u;
    }
    Run->Core0On = 0u;
    return 0u;
  }
  if (RkgVidVencSeqPowerOn(1u, Cb, Ctx, &Run->Seq) == 0u) {
    Run->Fail = RKG_VID_VENC_RUN_UP1;
    Run->FailCore = 1u;
    if (RkgVidVencSeqRollback(1u, Run->Seq.Step, Cb, Ctx, &Run->Roll) == 0u) {
      Run->Fail = RKG_VID_VENC_RUN_ROLLBACK;
      return 0u;
    }
    Run->Core1On = 0u;
    if (RkgVidVencSeqPowerOff(0u, Cb, Ctx, &Run->Roll) == 0u) {
      Run->Fail = RKG_VID_VENC_RUN_ROLLBACK;
      Run->FailCore = 0u;
      return 0u;
    }
    Run->Core0On = 0u;
    return 0u;
  }
  Run->Core1On = 1u;
  return 1u;
}

// 下电：单元 4 先核 1、再核 0（反序），单元 3 只核 0。任一步失败即停、返回 0（与下电表本身的规则相同：下电
//   失败不再继续，电源状态由下一次探测的判定核对）
static __inline uint32_t
RkgVidVencUnitDown (uint32_t Unit, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_VENC_RUN *Run)
{
  if (Unit != 0u && Run->Core1On != 0u) {
    if (RkgVidVencSeqPowerOff(1u, Cb, Ctx, &Run->Seq) == 0u) {
      Run->Fail = RKG_VID_VENC_RUN_DOWN1;
      Run->FailCore = 1u;
      return 0u;
    }
    Run->Core1On = 0u;
  }
  if (Run->Core0On != 0u) {
    if (RkgVidVencSeqPowerOff(0u, Cb, Ctx, &Run->Seq) == 0u) {
      Run->Fail = RKG_VID_VENC_RUN_DOWN0;
      Run->FailCore = 0u;
      return 0u;
    }
    Run->Core0On = 0u;
  }
  Run->Fail = RKG_VID_VENC_RUN_OK;
  return 1u;
}

// ---- 编码核 0 的上电链与下电链：开关、前置条件、链上的步骤表与失败之后要关什么 --------------------------------------
// 本节按 docs\video\platform\power-clock\design.md 的 VID-PLAT-PWR-EN 的编码一节与
//   docs\video\encode\kernel\design.md 的"上电链与下电链"一节生成，与探测那一段相同：只计算要写什么、失败之后
//   要关什么，不写日志、不访问硬件。硬件侧（MMIO 回调、写前落盘、日志与状态）在 video_venc_hw.c 的
//   RkgVidVencLifeUp、RkgVidVencLifeDown；开关的读法在 video_hw.c 的 vidUnitSwitchRead（三个开关同一份）。

// 注册表开关 Parameters\VideoEnc（DWORD）：0（缺省）不为编码核上电、1 上电、2 一次性的 1（先写回 0 并刷新）。取值
//   的换算与 VideoEnable、VideoAv1 用同一份 RkgVidSwitchPlan（video_calc.h），这里只给出值名。
//   VideoEnc1 是编码核 1 的开关（同一个换算）：它只决定核 1 是否随链上电，核 0 仍由 VideoEnc 决定；核 1 的上电表在
//   核 0 的链完成之后执行，核 0 没有上电时核 1 的链整条不执行
#define RKG_VID_SW_ENC_REG_NAME L"VideoEnc"
#define RKG_VID_SW_ENC1_REG_NAME L"VideoEnc1"

// 开关值不存在与值读不出来要分开：值不存在是缺省（不上电、一句日志都不记），值存在但读不出来（不是 REG_DWORD、
//   空串、长度不对、没有权限）按 0 处理并写一行原因。三个开关（VideoEnable、VideoAv1、VideoEnc）的读法都用它，提成纯函数供单测
//   逐值核对；入参是读注册表那一步返回的状态码（0xC0000034 = STATUS_OBJECT_NAME_NOT_FOUND）。
#define RKG_VID_SW_ENC_NOT_FOUND 0xC0000034u

static __inline uint32_t
RkgVidVencSwitchReadReason (uint32_t Status)
{
  return (Status == RKG_VID_SW_ENC_NOT_FOUND) ? RKG_VID_SW_R_OFF : RKG_VID_SW_R_READ;
}

// 上电链的前置条件不满足时整条不执行，返回第一个不满足的项；RKG_VID_VENC_SKIP_NONE = 各项都满足、可以执行。
//   各项都不看 vdec0 与 AV1：编码核的上电不经过 PD_VDPU（"能否为编码单元上电"只核对 PD_VCODEC），也不看"视频在
//   运行"与 AV1 的开关与状态，所以 vdec0 的上电链提前返回或失败时编码的链仍然执行。每一项有自己的计数，原因行
//   只在第一次写（与 AV1 上电链的窗口与失效两行同一记法）。混合调度下视频与编码节点仍走软件调度，HwSch 不再跳过上电；
//   RKG_VID_VENC_SKIP_HWSCH 常量保留以维持计数数组与枚举编号稳定。
#define RKG_VID_VENC_SKIP_NONE   0u   // 可以执行
#define RKG_VID_VENC_SKIP_WIN    1u   // 编码核 0 的两块窗口没有映射齐
#define RKG_VID_VENC_SKIP_BROKEN 2u   // 编码的状态是"失效"（上一次的链、下电或复位失败之后）
#define RKG_VID_VENC_SKIP_ON     3u   // 编码已经上电、两组分页仍打开（重复的 D0）
#define RKG_VID_VENC_SKIP_HWSCH  4u   // 保留常量：原用于硬件调度互斥，混合调度开放后不再返回此项
#define RKG_VID_VENC_SKIP_MCDM   5u   // 只计算变体（编译期 RKG_MCDM）：编码节点不报告
#define RKG_VID_VENC_SKIP_COUNT  6u   // 计数数组与位图的长度

static __inline uint32_t
RkgVidVencChainSkip (uint32_t HaveWin, uint32_t Broken, uint32_t On, uint32_t HwSch, uint32_t Mcdm)
{
  (void)HwSch;
  if (HaveWin == 0u) {
    return RKG_VID_VENC_SKIP_WIN;
  }
  if (Broken != 0u) {
    return RKG_VID_VENC_SKIP_BROKEN;
  }
  if (On != 0u) {
    return RKG_VID_VENC_SKIP_ON;
  }
  if (Mcdm != 0u) {
    return RKG_VID_VENC_SKIP_MCDM;
  }
  return RKG_VID_VENC_SKIP_NONE;
}

// 编码核 1 的上电链前置条件（第 0 项是核 0 的链已完成——核 1 的链接门控与电源域都在核 0 之下，核 0 没有上电时
//   核 1 的表只会失败）。其余四项与核 0 的链同形，位换成核 1 的：窗口、失效、已在运行。只计算变体的情形
//   由核 0 的链先跳过（核 0 没有上电，这里在第 0 项跳过），不另设项
#define RKG_VID_VENC1_SKIP_NONE   0u   // 可以执行
#define RKG_VID_VENC1_SKIP_CORE0  1u   // 编码核 0 没有上电（它的链没有执行或失败）
#define RKG_VID_VENC1_SKIP_WIN    2u   // 编码核 1 的两块窗口没有映射齐
#define RKG_VID_VENC1_SKIP_BROKEN 3u   // 编码核 1 的状态是"失效"
#define RKG_VID_VENC1_SKIP_ON     4u   // 编码核 1 已经上电、两组分页仍打开（重复的 D0）
#define RKG_VID_VENC1_SKIP_COUNT  5u   // 计数数组与位图的长度

static __inline uint32_t
RkgVidVenc1ChainSkip (uint32_t Core0On, uint32_t HaveWin, uint32_t Broken, uint32_t On)
{
  if (Core0On == 0u) {
    return RKG_VID_VENC1_SKIP_CORE0;
  }
  if (HaveWin == 0u) {
    return RKG_VID_VENC1_SKIP_WIN;
  }
  if (Broken != 0u) {
    return RKG_VID_VENC1_SKIP_BROKEN;
  }
  if (On != 0u) {
    return RKG_VID_VENC1_SKIP_ON;
  }
  return RKG_VID_VENC1_SKIP_NONE;
}

// 上电链失败的阶段，等于 design.md"上电链"表的步号。第 8 步（读两组的 STATUS、DTE_ADDR 写一行 I）只读，
//   第 9 步（置"编码在运行"）不失败（同步例程取不到时直接置），两步在表里保留步号是为了回退按步号取范围
#define RKG_VID_VENC_UP_STAGE_NONE    0u    // 没有失败
#define RKG_VID_VENC_UP_STAGE_PWRCHK  1u    // "能否为编码单元上电"拒绝：一笔寄存器都不写
#define RKG_VID_VENC_UP_STAGE_PWRSEQ  2u    // 核 0 的上电表：入口按已执行的步回退到断电
#define RKG_VID_VENC_UP_STAGE_ACCCHK  3u    // "能否访问编码核 0"拒绝：已上电，不读写编码核与 IOMMU 组窗口
#define RKG_VID_VENC_UP_STAGE_READ    4u    // 读 0x000：读数为 0 或 0xFFFFFFFF
#define RKG_VID_VENC_UP_STAGE_PRE     5u    // 0x024 ← 0x3FF、0x020 ← 0、0x028 ← 0xFFFFFFFF 三笔
#define RKG_VID_VENC_UP_STAGE_CLR     6u    // 0x028 ← 0xFFFFFFFF、0x02C ← 0 两笔（清中断状态，不做软复位）
#define RKG_VID_VENC_UP_STAGE_MMU     7u    // 两组打开分页（已打开的组由打开分页的入口倒序关掉）
#define RKG_VID_VENC_UP_STAGE_STAT    8u    // 读两组的 STATUS、DTE_ADDR 并写一行 I（只读，不会失败）
#define RKG_VID_VENC_UP_STAGE_FLAG    9u    // 置"编码在运行"（不会失败）
#define RKG_VID_VENC_UP_STAGE_IRQ    10u    // 两组 INT_MASK ← 3

// 上电链第 4 步：读编码核的 0x000，核对不为 0 与 0xFFFFFFFF（编码核的上电链已在开发板上通过，判定只要求这两个之外的读数；
//   与探测模式 1 的第 1 项同一判据）。返回 1 = 通过；0 = Fail 填项、寄存器组、偏移与读数
static __inline uint32_t
RkgVidVencChainHwIdOk (uint32_t HwId, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_VENC;
  Fail->Off = RKG_VID_VENC_CORE_ID;
  Fail->Val = HwId;
  if (HwId == 0u || HwId == 0xFFFFFFFFu) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_ID, HwId);
  }
  return 1u;
}

// 中断使能（0x020）：厂商内核 mpp_rkvenc2.c 的寄存器表里是 int_en_base = 0x0020，编码核的复位与启动作业都不写它；
//   行号见 platform/interrupts/design.md 的编码核寄存器表。本驱动上电与下电
//   时各写一次 0，作业期间由启动步骤写 0x1F7，中断的放行由 0x024 的屏蔽位决定
#define RKG_VID_VENC_INTEN 0x020u

// 上电链第 5 步的三笔写：屏蔽全部中断、清中断使能、清全部中断。三笔都不读回核对：中断寄存器的读回语义没有资料
//   （与软复位表的六笔同一规则）；清源是否生效不在链上核对，作业的完成判定只认启动位写出之后的 0x02C
//   （RkgVidVencJudgeGate）
#define RKG_VID_VENC_SEQ_PRE_STEPS 3u

static const RKG_VID_SEQ_STEP RkgVidVencSeqPre[RKG_VID_VENC_SEQ_PRE_STEPS] = {
  /* 5 屏蔽全部中断：0x024 ← 0x3FF */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_INTMASK, RKG_VID_VENC_IRQ_ALL, 0u, 0u, 0u },
  /* 5 清中断使能：0x020 ← 0 */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_INTEN, 0u, 0u, 0u, 0u },
  /* 5 清全部中断：0x028 ← 0xFFFFFFFF */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_INTCLR, 0xFFFFFFFFu, 0u, 0u, 0u },
};

// 上电链第 6 步的两笔写：清中断与清状态（0x028 ← 0xFFFFFFFF、0x02C ← 0），不做软复位、不轮询。厂商的上电路径
//   （时钟打开与运行时恢复）不写编码核的任何寄存器，软复位只在出错之后的 rkvenc_reset 里做；刚上电的编码核没有
//   在做的作业，安全清除不会完成（开发板实测：上电后 0x02C 恒为 0x00000000，1000 次轮询 bit2 都不置起）。这两笔
//   是厂商软复位序列末尾、不依赖安全清除完成的两笔，写之后"编码在运行"置起之前 0x02C 为 0。不读回核对，规则同上
#define RKG_VID_VENC_SEQ_CLR_STEPS 2u

static const RKG_VID_SEQ_STEP RkgVidVencSeqClr[RKG_VID_VENC_SEQ_CLR_STEPS] = {
  /* 6 清全部中断：0x028 ← 0xFFFFFFFF */
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_INTCLR, 0xFFFFFFFFu, 0u, 0u, 0u },
  /* 6 清状态：0x02C ← 0 */
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_CORE_STATUS, 0u, 0u, 0u, 0u },
};

// 上电链第 10 步：两组的 INT_MASK ← 3（页错误与总线错两位，与 vdec0 上电链第 9 步的同一对位）。读回 3。
//   下电链的第 1 步与上电链失败时的回退用同一张表写回 0
#define RKG_VID_VENC_SEQ_IRQ_STEPS 2u

static const RKG_VID_SEQ_STEP RkgVidVencSeqIrqOn[RKG_VID_VENC_SEQ_IRQ_STEPS] = {
  { 10, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC_MMU, 0u,
    RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON, 0xFFFFFFFFu, RKG_VID_IRQ_MASK_ON, 0u },
  { 10, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC_MMU, 0u,
    RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON, 0xFFFFFFFFu, RKG_VID_IRQ_MASK_ON, 0u },
};

static const RKG_VID_SEQ_STEP RkgVidVencSeqIrqOff[RKG_VID_VENC_SEQ_IRQ_STEPS] = {
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC_MMU, 0u,
    RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF, 0xFFFFFFFFu, 0u, 0u },
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC_MMU, 0u,
    RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF, 0xFFFFFFFFu, 0u, 0u },
};

// 下电链的前四笔：两组的 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF。步号是下电链的步号：第 1 步两组屏蔽写 0、
//   第 2 步清中断使能、第 3 步屏蔽编码核的全部中断
#define RKG_VID_VENC_SEQ_DOWN_STEPS 4u

static const RKG_VID_SEQ_STEP RkgVidVencSeqChainHead[RKG_VID_VENC_SEQ_DOWN_STEPS] = {
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC_MMU, 0u,
    RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF, 0xFFFFFFFFu, 0u, 0u },
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC_MMU, 0u,
    RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF, 0xFFFFFFFFu, 0u, 0u },
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_INTEN, 0u, 0u, 0u, 0u },
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_VENC, 0u, RKG_VID_VENC_INTMASK, RKG_VID_VENC_IRQ_ALL, 0u, 0u, 0u },
};

// 三张表的入口（执行器 RkgVidSeqRun，轮询上限 10 ms）。返回 1 = 完成；0 = 停在失败步（Fail 填步号、寄存器组、
//   偏移、期望值与最后读数）。上电链第 5 步的三笔与下电链第 2、3 步的两笔不读回核对（中断寄存器与编码核的屏蔽字
//   没有可用的读回语义）；两处写两组 INT_MASK 的（上电链第 10 步写 3、下电链第 1 步写回 0）要读回。
static __inline uint32_t
RkgVidVencSeqChainPre (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VENC1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  return RkgVidSeqRun(RkgVidVencSeqPre, RKG_VID_VENC_SEQ_PRE_STEPS, Cb, Ctx, Rec, Fail);
}

static __inline uint32_t
RkgVidVencSeqChainClr (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VENC1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  return RkgVidSeqRun(RkgVidVencSeqClr, RKG_VID_VENC_SEQ_CLR_STEPS, Cb, Ctx, Rec, Fail);
}

static __inline uint32_t
RkgVidVencSeqChainIrqOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VENC1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  return RkgVidSeqRun(RkgVidVencSeqIrqOn, RKG_VID_VENC_SEQ_IRQ_STEPS, Cb, Ctx, Rec, Fail);
}

static __inline uint32_t
RkgVidVencSeqChainIrqOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VENC1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  return RkgVidSeqRun(RkgVidVencSeqIrqOff, RKG_VID_VENC_SEQ_IRQ_STEPS, Cb, Ctx, Rec, Fail);
}

static __inline uint32_t
RkgVidVencSeqChainDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_VENC1 + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VENC0] = 0u;
  Rec[RKG_VID_REC_VENC1] = 0u;
  return RkgVidSeqRun(RkgVidVencSeqChainHead, RKG_VID_VENC_SEQ_DOWN_STEPS, Cb, Ctx, Rec, Fail);
}

// 上电链失败之后要关什么（"失败只关编码"）：只关已经打开的部分，按反序——两组的屏蔽可能已写成 3 时先写回 0，
//   再清"编码在运行"（调用者做），然后关闭两组分页，最后执行核 0 的下电表。vdec0 与 AV1 的门控、电源位与标志
//   不在本结构里：编码的上电链不写它们的寄存器
typedef struct _RKG_VID_VENC_UP_FAIL {
  uint32_t Stage;     // RKG_VID_VENC_UP_STAGE_*
  uint32_t MaskOff;   // 1 = 两组的 INT_MASK 可能已写成 3，先写回 0
  uint32_t Groups;    // 要关闭的分页组数：0 = 没有打开，RKG_VID_MMU_GROUPS = 两组都已打开
  uint32_t PowerOff;  // 1 = 核 0 已上电，要执行它的下电表
} RKG_VID_VENC_UP_FAIL;

// 失败阶段换算成要关什么。第 1 步（判定拒绝）一笔寄存器都没写；第 2 步的失败由入口按已执行的子步回退到断电，
//   不再关第二次；第 7 步（打开分页）失败时已打开的组由 RkgVidMmuOnRunBank 自己倒序关掉，不再关第二次；第 10 步
//   失败时两组分页仍开着、屏蔽可能已是 3，两项都要收。返回 Out->Stage。
static __inline uint32_t
RkgVidVencUpFailPlan (uint32_t Stage, RKG_VID_VENC_UP_FAIL *Out)
{
  RKG_VID_VENC_UP_FAIL P;

  P.Stage = Stage;
  P.MaskOff = 0u;
  P.Groups = 0u;
  P.PowerOff = 0u;
  if (Stage == RKG_VID_VENC_UP_STAGE_STAT || Stage == RKG_VID_VENC_UP_STAGE_FLAG ||
      Stage == RKG_VID_VENC_UP_STAGE_IRQ) {
    P.Groups = RKG_VID_MMU_GROUPS;                    // 两组的 DTE_ADDR 已写进去，要按"关闭分页"关掉
  }
  if (Stage == RKG_VID_VENC_UP_STAGE_IRQ) {
    P.MaskOff = 1u;                                   // 第 10 步的第一笔可能已经写成 3
  }
  // 第 3 步起核 0 已上电；第 1、2 步没有要下电的（第 2 步的回退切片已经处理）
  if (Stage != RKG_VID_VENC_UP_STAGE_NONE && Stage != RKG_VID_VENC_UP_STAGE_PWRCHK &&
      Stage != RKG_VID_VENC_UP_STAGE_PWRSEQ) {
    P.PowerOff = 1u;
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.Stage;
}

// 编码核 1 的上电链的阶段（失败行的 stage 取它）。与核 0 的链同一件事，少三段（核 1 的链不写核 0 的屏蔽与状态，
//   它把核 1 的上电、复位与分页打开合成一段复位入口）：第 5 段的复位入口包括软复位、CRU 复位、读 0x000 与两组打开
//   分页，失败时入口自己关闭已打开的组，因此这一段失败要下电但不关分页
#define RKG_VID_VENC1_UP_STAGE_NONE    0u   // 没有失败
#define RKG_VID_VENC1_UP_STAGE_PWRCHK  1u   // "能否为编码核 1 上电"拒绝：一笔寄存器都不写
#define RKG_VID_VENC1_UP_STAGE_PWRSEQ  2u   // 核 1 的上电表：入口按已执行的步回退到核 1 断电
#define RKG_VID_VENC1_UP_STAGE_ACCCHK  3u   // "能否访问编码核 1"拒绝：已上电，不读写核 1 与 IOMMU 组窗口
#define RKG_VID_VENC1_UP_STAGE_READ    4u   // 读 0x000：读数为 0 或 0xFFFFFFFF
#define RKG_VID_VENC1_UP_STAGE_RESET   5u   // 复位入口：软复位、CRU 复位、读 0x000 与两组打开分页
#define RKG_VID_VENC1_UP_STAGE_FLAG    6u   // 读两组的 STATUS、置"编码核 1 在运行"（不会失败）
#define RKG_VID_VENC1_UP_STAGE_IRQ     7u   // 两组 INT_MASK ← 3

// 编码核 1 的上电链失败之后要关什么（"失败只关核 1"）：第 1、2 段没有要收的（第 2 段的入口已回退到核 1 断电）；
//   第 3～5 段只下电（第 5 段失败时复位入口已经关掉它打开的组）；第 6、7 段两组分页已打开，还要关闭；
//   第 7 段的屏蔽可能已写成 3，先写回 0。核 0 的上电链与它的分页不受本结构影响
static __inline uint32_t
RkgVidVenc1UpFailPlan (uint32_t Stage, RKG_VID_VENC_UP_FAIL *Out)
{
  RKG_VID_VENC_UP_FAIL P;

  P.Stage = Stage;
  P.MaskOff = 0u;
  P.Groups = 0u;
  P.PowerOff = 0u;
  if (Stage == RKG_VID_VENC1_UP_STAGE_FLAG || Stage == RKG_VID_VENC1_UP_STAGE_IRQ) {
    P.Groups = RKG_VID_MMU_GROUPS;
  }
  if (Stage == RKG_VID_VENC1_UP_STAGE_IRQ) {
    P.MaskOff = 1u;
  }
  if (Stage != RKG_VID_VENC1_UP_STAGE_NONE && Stage != RKG_VID_VENC1_UP_STAGE_PWRCHK &&
      Stage != RKG_VID_VENC1_UP_STAGE_PWRSEQ) {
    P.PowerOff = 1u;
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.Stage;
}

// ---- 复位入口：软复位 → 等不到 bit2 时 CRU 复位 → 读 0x000 核对 → 两组重新打开分页 ----------------------------------
// 按 docs\video\platform\reset\design.md 的编码核"复位入口"一节生成，硬件侧在 video_venc_hw.c 的 RkgVidVencReset；
//   调用点是 vid_reset.c 的复位体，经引擎 2 的描述（单引擎复位、整卡复位与慢复位都经由它）。本段的函数只写编码核 0 的窗口与它的两组 IOMMU 组窗口（SOFTRST_CON(47) 由 CRU
//   复位表写），不碰 vdec0、AV1 与 PMU 的电源位：编码的失败只把编码自己标为失效。
// 软复位只把该核带回可编程的初始状态（不动电源域、门控与两组分页）。等不到 0x02C 的 bit2（约 5 µs）不算失败：软复位
//   的八个子步照样写完，再照厂商的做法拉 A、H、CORE 三根复位线。厂商在拉复位线前后各调一次 mpp_pmu_idle_request，
//   设备树给编码核带 rockchip,skip-pmu-idle-request 时它直接返回，因此本段同样不写 PMU。复位线覆盖整个单元的总线
//   接口，因此两组分页随后一律重新打开，指向设备级的空页目录；作业路径在下一次启动时切到进程的影子目录。复位之后读
//   0x000、0x02C 与两组 STATUS，进复位入口的结果行。
//   依据：厂商内核 mpp_rkvenc2.c 的 rkvenc_soft_reset 与 rkvenc_reset（软复位超时只记一行、照写其余各笔，随后拉三根
//   复位线）与 mpp_common.h 的空闲请求判据；行号见 reset/design.md 的编码核复位入口一节。

// 复位入口停在哪一段（复位失败行的 stage 取它）。入口的拒绝（窗口没有映射齐、已失效、"能否访问编码核 0"判定不通过）
//   一笔寄存器都不写，由 video_venc_hw.c 的 RkgVidVencReset 直接返回，不在本段；编号 1～3 留空，日志里的阶段号不变
#define RKG_VID_VENC_RST_NONE    0u   // 复位完成（两组分页已重新打开）
#define RKG_VID_VENC_RST_SOFT    4u   // 软复位停在等 bit2 以外的步（六笔写没有读回，实际不会出现）
#define RKG_VID_VENC_RST_CRU     5u   // 软复位等不到 bit2（不算失败），随后的 CRU 复位表失败
#define RKG_VID_VENC_RST_READ    6u   // 复位之后读 0x000 得 0 或 0xFFFFFFFF：单元没有回到可编程状态
#define RKG_VID_VENC_RST_MMU     7u   // 关闭或打开两组分页失败
#define RKG_VID_VENC_RST_IRQ     8u   // 两组 INT_MASK 写 3 失败（入口处理，不在本段的表里）

// 软复位在第 Step 步没有通过之后的去向：只有第 3 步（等 0x02C 的 bit2）等不到时才改走 CRU 复位（RkgVidVencSeqSoftReset
//   按同一判据把它记为超时，并照样执行后五个子步），与厂商"等不到就拉复位线"同一取舍；其余步的失败没有要撤销的
//   寄存器，直接按失败返回
static __inline uint32_t
RkgVidVencRstWantsCru (uint32_t Step)
{
  return (Step == RKG_VID_VENC_SOFT_WAIT_STEP) ? 1u : 0u;
}

// 某一阶段的失败是否把编码标为"失效"（reset/design.md 的失败处理表）：本段的每一个失败阶段（复位表、CRU 复位、0x000
//   核对、分页的重新打开、屏蔽写 3）都说明单元的状态不能信，标失效并保持"编码在运行"为假，本次加载期间不再为编码上电
static __inline uint32_t
RkgVidVencRstMarksBroken (uint32_t Stage)
{
  return (Stage != RKG_VID_VENC_RST_NONE) ? 1u : 0u;
}

// 一次复位的进出参
typedef struct _RKG_VID_VENC_RST {
  uint32_t         Stage;   // RKG_VID_VENC_RST_*
  uint32_t         Cru;     // 1 = 软复位等不到 bit2，执行了 CRU 复位
  uint32_t         Groups;  // 已重新打开的分页组数：0 = 没有打开，RKG_VID_MMU_GROUPS = 两组
  uint32_t         MmuCode; // Stage 为 MMU 时：RkgVidMmuOnRunBank 的返回值（BROKEN = 已打开的一组也关不掉）
  uint32_t         HwId;    // 复位之后读到的 0x000
  uint32_t         Status;  // 复位之后读到的 0x02C（与 0x000 同时读）
  uint32_t         MmuSt[RKG_VID_MMU_GROUPS];   // 两组重新打开分页之后读到的 STATUS（组 0、组 1）
  RKG_VID_CHK      Chk;     // Stage 为 READ 时：项、寄存器组、偏移与读数（RkgVidVencChainHwIdOk 的拒绝）
  RKG_VID_SEQ_FAIL Soft;    // Cru 为 1 时：软复位第 3 步的读数与轮询次数（原因行用）
  RKG_VID_SEQ_FAIL Seq;     // 软复位、CRU 复位或两组 INT_MASK 的失败点
  RKG_VID_MMU_RUN  Mmu;     // 关闭或打开分页的失败点
} RKG_VID_VENC_RST;

// 复位入口的前半段（纯代码，经回调访问寄存器）：软复位 →（等不到 bit2 时）CRU 复位 → 读 0x000 与 0x02C、核对 0x000
//   → 两组重新打开分页 → 读两组 STATUS（Dte 是设备级空页目录物理地址的编码，与 vdec0 共用同一张，由调用者先分配）。
//   返回 1 = 两组分页已重新打开；0 = 失败，Stage 指出哪一段、Seq/Mmu/Chk 给出失败点。Core 选核：软复位与两组分页的
//   回调窗口（调用者的 RKG_VID_SEQ_CTX.Core）与 CRU 复位表（核 0 拉 SOFTRST_CON(47)、核 1 拉 (48)）按它取。
//   后半段（置回"编码在运行"与两组 INT_MASK ← 3）在硬件侧：标志经同步例程改，与 ISR 的先后不能放进纯代码。分页打开
//   时两组的 INT_MASK 写死为 0（打开分页的第 6 子步），置标志之前必须为 0，置好之后才写 3，与上电链第 9、10 步同一
//   次序。调用前提：两块窗口已映射、"能否访问编码核 0/1"判定已通过、编码不是失效状态（由入口判）
static __inline uint32_t
RkgVidVencRstRunCore (uint32_t Core, uint32_t Dte, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_VENC_RST *Rst)
{
  uint32_t Soft;
  uint32_t G;

  Rst->Stage = RKG_VID_VENC_RST_NONE;
  Rst->Cru = 0u;
  Rst->Groups = 0u;
  Rst->MmuCode = RKG_VID_MMU_OK;
  Rst->HwId = 0u;
  Rst->Status = 0u;
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    Rst->MmuSt[G] = 0u;
  }
  Rst->Chk.Item = 0u;
  Rst->Chk.Space = RKG_VID_SP_VENC;
  Rst->Chk.Off = 0u;
  Rst->Chk.Val = 0u;
  Rst->Seq.Step = 0u;
  Rst->Seq.Space = RKG_VID_SP_VENC;
  Rst->Seq.Off = 0u;
  Rst->Seq.Expect = 0u;
  Rst->Seq.Last = 0u;
  Rst->Seq.Polls = 0u;
  Rst->Mmu.Group = 0u;
  Rst->Mmu.RollGroup = 0u;
  Rst->Mmu.Seq = Rst->Seq;
  Rst->Mmu.Roll = Rst->Seq;
  Rst->Soft = Rst->Seq;
  // 1 软复位（8 个子步，第 3 步等 0x02C 的 bit2，上限约 5 µs；等不到时其余子步照样执行）
  Soft = RkgVidVencSeqSoftReset(Cb, Ctx, &Rst->Seq);
  if (Soft == RKG_VID_VENC_SOFT_FAILED) {
    Rst->Stage = RKG_VID_VENC_RST_SOFT;
    return 0u;
  }
  if (Soft == RKG_VID_VENC_SOFT_TIMEOUT) {
    // 2 等不到 bit2：拉 A、H、CORE 三根复位线，5 µs 之后撤销；不写 PMU（设备树带 skip-pmu-idle-request）
    Rst->Cru = 1u;
    Rst->Soft = Rst->Seq;
    if (RkgVidVencSeqReset(Core, Cb, Ctx, &Rst->Seq) == 0u) {
      Rst->Stage = RKG_VID_VENC_RST_CRU;
      return 0u;
    }
  }
  // 3 读 0x000 与 0x02C，核对 0x000 不为 0 与 0xFFFFFFFF：复位没有把单元带回可编程状态时按失败处理。0x02C 只进
  //   结果行（空闲的编码核读 0，没有判据）
  Rst->HwId = Cb->Rd(Ctx, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_ID);
  Rst->Status = Cb->Rd(Ctx, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS);
  if (RkgVidVencChainHwIdOk(Rst->HwId, &Rst->Chk) == 0u) {
    Rst->Stage = RKG_VID_VENC_RST_READ;
    return 0u;
  }
  // 4 两组重新打开分页（先组 0 后组 1，与上电链同一张表），指向设备级的空页目录：复位线覆盖整个单元的总线接口，
  //   页目录地址与分页状态随之作废。不先关闭：复位多发生在页错误之后，有未处理页错误的组忽略进入停顿的命令，
  //   关闭表的第 1 步会等不到停顿位。打开表自己先清未处理的页错误、分页仍开着时才进停顿（与 vdec0 硬复位之后的
  //   重新打开同一张表；Linux 的 rk_iommu_enable_stall 在分页未开时同样直接返回）
  Rst->MmuCode = RkgVidMmuOnRunBank(Cb, Ctx, &RkgVidVencMmuBank, Dte, &Rst->Mmu);
  if (Rst->MmuCode != RKG_VID_MMU_OK) {
    Rst->Stage = RKG_VID_VENC_RST_MMU;
    return 0u;
  }
  Rst->Groups = RKG_VID_MMU_GROUPS;
  // 5 读两组的 STATUS，只进结果行（分页位应为 1；判定已由打开表的轮询做过）
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    Rst->MmuSt[G] = Cb->Rd(Ctx, RKG_VID_SP_VENC_MMU, (uint32_t)RkgVidVencMmuBase[G] + RKG_VID_VENC_MMU_STATUS);
  }
  return 1u;
}

static __inline uint32_t
RkgVidVencRstRun (uint32_t Dte, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_VENC_RST *Rst)
{
  return RkgVidVencRstRunCore(0u, Dte, Cb, Ctx, Rst);
}

// ---- 作业执行与完成（单元 3，VEPU580）：作业描述 ----------------------------------------------------------------------
// 按 docs\video\engine\jobs\{design,reference}.md 的编码核一节：编码核 0 的作业与 vdec0、AV1 同形——没有命令处理器，
//   一次作业就是一张寄存器写表，由内核直接写寄存器启动。启动前的五道判定共用 RkgVidJobStartCheck（本引擎"在运行"
//   取编码单元的 Running、失效取编码单元的 State、影子目录取本进程第 2 版目录的物理地址 VidShadPa）：编码核的两组 IOMMU 也是第 2 版，
//   与 vdec0 共用每进程那一份影子页表。
//   第一段是两组切换页目录：与 vdec0 同一张表（rk_iommu_v2.h 的 RkgVidMmuSwitchTable），组基址换成编码核的 IOMMU 组窗口
//   +0x00 与 +0x40（RkgVidVencMmuBank），执行体在 video_venc_hw.c 的 vidEngVencSwitch。失败时第二段一笔都不写，作业按失败完成。
//   第二段：0x014 ← 2 → 延时 5 µs → 0x014 ← 0 → 0x5300 ← 2 → 0x020 ← 0x1F7、0x024 ← 0、0x028 ← 0xFFFFFFFF →
//   0x304 ← 0 → 用户条目 → 内存屏障 → 0x010 ← 0x100。启动位永远是最后一笔，它之前必有一笔屏障。0x014 的两笔是厂商的
//   "避免页错误"准备（1 = 安全清除、2 = 启动前的准备、0 = 空闲），0x5300 是硬件计数器的清除，0x020 打开十路中断中的
//   九路：bit0、1、2、4、5、6、7、8（bit3 片完成不开），0x024 不屏蔽，0x028 清全部中断，0x304 是双核握手寄存器
//   （单核不做握手，写 0）。
//   完成判定只看 0x02C：bit0 完成，bit8 看门狗（硬件超时），bit4～bit7、bit9 是错误位；码流溢出（bit4）判失败，不照
//   厂商的做法移动写指针续编。页错误由两组的 INT_STATUS 给出，排在所有位之前。
//   与 vdec0 的差别只在数据：寄存器号本身就是窗口内的字节偏移（没有 function 段的 0x100 前缀），启动步骤里有一笔延时。
//   逐笔生成、判定与补写是 video_calc.h 的那一份（RkgVidJobStep、RkgVidJobJudge、RkgVidJobDumpLine），本段给描述
//   RkgVidJobVenc。本段只算：不写寄存器、不写日志、不分配内存。
//   依据：厂商的启动与中断处理在 ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c，中断使能
//   与 0x02C 的十位在 ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h，MPP 的 int_en 取值在
//   ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c。

// 启动步骤用到的寄存器号（编码核窗口内的字节偏移）。0x014、0x020、0x024、0x028 与软复位那张表共用上面的定义
#define RKG_VID_VENC_JOB_CNT_CLR   0x5300u   // 硬件计数器清除：写 2 清编码核的计数
#define RKG_VID_VENC_JOB_CNT_VAL   2u
#define RKG_VID_VENC_JOB_INTEN     0x000001F7u   // 0x020 ← 本值：bit0、1、2、4、5、6、7、8 九路中断（bit3 片完成不开；MPP 的 int_en）
#define RKG_VID_VENC_JOB_HANDSHAKE 0x304u        // 双核握手寄存器：单核时写 0，不做握手
#define RKG_VID_VENC_JOB_HAND_SINGLE 0u
#define RKG_VID_VENC_JOB_START     0x010u        // 启动位：写 0x100 单元立即开始按现有寄存器编码
#define RKG_VID_VENC_JOB_START_VAL 0x00000100u   // vepu_cmd = 1、lkt_num = 0（单核、没有链表）

// 固定段的笔数（第二段，用户条目之前）：7 笔写 + 1 笔延时
#define RKG_VID_VENC_JOB_FIXED     8u
#define RKG_VID_VENC_JOB_DELAY_US  5u

// 第 1 笔是 0x014 ← 2（启动前的准备），第 2 笔是 5 µs 延时（两笔 0x014 之间不插别的写），第 3 笔回到空闲，其后清
//   硬件计数、打开中断使能、清屏蔽、清全部中断、写双核握手。0x024 写 0 的读回语义没有资料，因此不读回核对
static const RKG_VID_JOB_STEP RkgVidVencJobFixed[RKG_VID_VENC_JOB_FIXED] = {
  { RKG_VID_JOB_ST_WRITE, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_PREP },
  { RKG_VID_JOB_ST_DELAY, 0u, RKG_VID_VENC_JOB_DELAY_US },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_IDLE },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_VENC_JOB_CNT_CLR, RKG_VID_VENC_JOB_CNT_VAL },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_VENC_INTEN, RKG_VID_VENC_JOB_INTEN },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_VENC_INTMASK, 0u },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_VENC_INTCLR, 0xFFFFFFFFu },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_VENC_JOB_HANDSHAKE, RKG_VID_VENC_JOB_HAND_SINGLE },
};

// 编码核 0 的作业描述（逐笔生成、判定与补写是 video_calc.h 的那一份）。寄存器号本身就是窗口内的字节偏移，没有前缀。
//   判定只看 0x02C：bit0 完成，bit4～bit9 是错误掩码（码流溢出、总线写满、写总线错、读总线错、看门狗、链表错），其中
//   bit8 看门狗单列为硬件超时；码流溢出判失败，本驱动不照厂商的做法移动写指针续编。结束作业的位是完成位与错误掩码：
//   厂商的中断只在这两类位置起时结束作业，bit1～bit3（链表节点完成、安全清除完成、片完成）单独置起时作业继续
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1766-1796]
static const RKG_VID_JOB_DESC RkgVidJobVenc = {
  RkgVidVencJobFixed, RKG_VID_VENC_JOB_FIXED, NULL, 0u, 0u,
  RKG_VID_VENC_JOB_START, RKG_VID_VENC_JOB_START_VAL,
  RKG_VID_VENC_ST_DONE | RKG_VID_VENC_ST_ERR, RKG_VID_VENC_ST_DONE, RKG_VID_VENC_ST_ERR, RKG_VID_VENC_ST_WDG,
  RKG_VID_JOB_DUMP_FIRST_VENC,
  RKG_VID_JOB_NO_USER_START, 0u, 0u,     // 启动位 0x010 不在可写表里，没有用户值；作业后不补软复位
};

// 判定之前的前提：启动位已经写出（这个作业已经启动）且它是本引擎正在执行的那一个。编码核的启动序列里 0x020（中断
//   使能）在 0x028（清全部中断）之前写，两者之间 0x02C 上的位可能还是上一个作业留下的：那一段里把位判给在飞作业会
//   提前报完成或把上一帧的错误算到这一帧。启动位是启动序列的最后一笔，启动时刻 T0 在写它之前记进作业（vidJobStart），
//   因此 T0 为 0 就是"启动位还没写"。Busy 与 HaveJob 由调用者在 VidJobLock 内取（队首就是正在执行的作业）。
//   返回 1 = 可以判定；0 = 这一批位不属于任何已启动的作业，丢掉（下一次中断会带新的位）。
static __inline uint32_t
RkgVidVencJudgeGate (uint32_t Busy, uint32_t HaveJob, uint64_t T0)
{
  return ((Busy != 0u) && (HaveJob != 0u) && (T0 != 0ull)) ? 1u : 0u;
}

// 编码核复位原因的名字（复位开始、清队列、复位完成三行用）。与 RkgVidRstWhyName 同一张表，只有错误位一档的名字
//   不同：引擎 2 的 RKG_VID_RST_WHY_ERROR 是编码核自己置起的错误位（0x02C 的 bit4～bit7、bit9），写 encoder error
static __inline const char *
RkgVidVencRstWhyName (uint32_t Why)
{
  return RkgVidRstWhyNameErr(Why, "encoder error");
}

// 开始写寄存器之前就失败的原因（VEPU580）：编码核 0 的两块窗口缺一块（编码核窗口或它的 IOMMU 组窗口没有映射）。
//   切换页目录的入口把它放进 RKG_VID_MMU_SW_RUN 的 Why 字段（那个字段原本只给 AV1 的 VSI 用），启动作业的入口用它
//   作为失败出参：这两种失败都发生在写任何寄存器之前，原因行分开写
#define RKG_VID_VENC_SW_WHY_NONE   0u
#define RKG_VID_VENC_SW_WHY_NO_WIN 1u

static __inline const char *
RkgVidVencSwWhyName (uint32_t Why)
{
  return (Why == RKG_VID_VENC_SW_WHY_NO_WIN) ? "the encoder IOMMU window is not mapped" : "?";
}

// 启动作业之前的窗口判定：编码核窗口（Venc0）与它的 IOMMU 组窗口（Venc0Mmu）两块都映射齐才算有窗口可写。缺一块时一笔
//   寄存器都不写，原因与切换页目录时组窗口未映射是同一件事，用同一个原因码；"在运行"为真而窗口缺一块只在电源链走到一半
//   时出现（上电链中途失败、下电链清编码单元的 Running 之前）
static __inline uint32_t
RkgVidVencWinWhy (uint32_t HaveVenc0, uint32_t HaveVenc0Mmu)
{
  return ((HaveVenc0 != 0u) && (HaveVenc0Mmu != 0u)) ? RKG_VID_VENC_SW_WHY_NONE : RKG_VID_VENC_SW_WHY_NO_WIN;
}

// 编码作业的执行核：节点内引擎序 0（主引擎）是编码核 0，1（第二引擎）是编码核 1。编码节点只有这两个引擎
//   （video_calc.h 的主引擎表：编码核 1 的主引擎是编码核 0），单引擎节点与单引擎路径的作业恒为 0。结果读回按它选
//   编码核窗口与"在运行"标志（video_venc_hw.c 的 vidEngVencResultPut 与结果读回入口）
static __inline uint32_t
RkgVidVencCoreOfOrd (uint32_t McEng)
{
  return (McEng != 0u) ? 1u : 0u;
}

// ---- 作业路径的入口（定义在 video_venc_hw.c 与 vdec.c） --------------------------------------------------------------
//   编码核 1 不是 video.h 的引擎描述接口的对象：它的结果读回与完成判定入口只由编码核 1 的引擎描述
//   RkgVidEngDescVenc1（video_venc_hw.c 末尾）与 vdec.c 的 DPC 使用，因此声明在本单元自己的头里，与核 0 的 RkgVidVencResultSnap（video.h）分开。
//   两者与核 0 的同一份实现：RkgVidVenc1ResultSnap 读核 1 的窗口与它自己的"在运行"标志，读的寄存器与填法同核 0
//   （状态段与 0x4100～0x411C 共十七个读数，出参版本 3，见共享头的编码结果段），RkgVidVenc1JobDpc 把核 1 的待处理读数交给
//   vidJobDpcRun 的引擎 4
struct _GPU_DEVICE;
struct rkgpu_video_enc_result;
void RkgVidVenc1ResultSnap(struct _GPU_DEVICE *Dev, uint32_t Fence, uint32_t Verdict, uint32_t Read,
                           const uint32_t *IsrStatus, struct rkgpu_video_enc_result *Out);
void RkgVidVenc1JobDpc(struct _GPU_DEVICE *Dev, uint32_t Stat, uint32_t FaultIst, uint32_t FaultGroup, uint32_t Fault);
// 失败作业的同步软复位（vdec.c 的两个编码核描述的 FailSoftReset，定义在 video_venc_hw.c）：DPC 里、持本引擎的
//   VidJobLock 调用，只执行软复位表。返回值是 NTSTATUS（这里写 long，本头不依赖 WDK 的类型）：成功为 0，安全清除
//   超时、子步失败与该核不在运行各返回一个错误码，调用者据此退回复位工作项
long RkgVidVencFailSoftReset(struct _GPU_DEVICE *Dev);
long RkgVidVenc1FailSoftReset(struct _GPU_DEVICE *Dev);
// 同步软复位成功之后丢掉本核残留的 0x02C 待处理位（两个编码核描述的 FailPendDrop，定义在 video_venc_hw.c）：DPC 里、
//   持本引擎的 VidJobLock 调用
void RkgVidVencFailPendDrop(struct _GPU_DEVICE *Dev);
void RkgVidVenc1FailPendDrop(struct _GPU_DEVICE *Dev);
