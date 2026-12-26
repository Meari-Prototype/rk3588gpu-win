// video_v121_calc.h：VDPU121（旧格式解码单元，MPEG-1/2、MPEG-4 Part 2、VP8）的平台纯逻辑——寄存器组与窗口内偏移、
//   快照、两项判定（能否为 VDPU121 上电、能否访问 VDPU121）、上电与下电的步骤表、读写通路的核对表、软复位表与经
//   CRU 复位线的复位表、一组 IOMMU 的 Bank、写前通知的序列名表。窗口 0xFDB50000 长 0x1000 的识别与映射在
//   video_calc.h 与 device.c；单元描述与硬件入口在 video_v121_hw.c。寄存器位与写协议的依据见
//   docs\video\platform\power-clock\platform.md 的 aclk_vpu、hclk_vpu 与 VDPU 的复位位两节，
//   判定项与步骤表见同目录 design.md 的 VDPU121 一节与 docs\video\platform\reset\design.md 的 VDPU121 一节。
//   两个低速段门控（GATE_CON(44) bit1、5）不归本单元：它们在 video_calc.h 的低速段表里，由
//   RkgVidVdpuLowGet / RkgVidVdpuLowPut 按单元位掩码开关，本文件的上电表与下电表只写 bit8、9。
//   只计算、不访问硬件：输入是寄存器快照里的值，输出判定结果与要写的寄存器内容，经 RKG_VID_SEQ_CB 的四个回调执行；
//   test\hosttest_core.c 直接包含本文件做单测（run-core.ps1 只链接固定的几份 .c，所以纯函数一律放头文件）。
// 文档：VID-REG-LEGCY
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"   // RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB / RKG_VID_CHK / RKG_VID_MMU_BANK：与其余单元共用

// 执行器与判定的 Space 第 9 个取值：VDPU121 窗口（0xFDB50000，已知视频窗口表 RKG_VID_WIN_VDPU121_*，长 0x1000）内的
//   偏移。解码段从 +0x400 起，它的 IOMMU 在 +0x800（同一窗口，同一组），两处的读写都用这一组
//   （PMU 0、CRU 1、vdec0 2、VSI 3、AV1 4、编码核 5、编码 IOMMU 6、vdec1 7 之后顺延）
#define RKG_VID_SP_VDPU121       8u

// PMU 的两个位（RkgVidPdBits 的 PD_VDPU 行：repair bit9、req/ack/idle bit8）。上电判定只看硬件，
//   "能否为 VDPU121 上电"要求 PD_VDPU 已上电且已撤出空闲
#define RKG_VID_V121_VDPU_REPAIR_BIT 0x00000200u   // 0x290 bit9：PD_VDPU 已上电且修复完成
#define RKG_VID_V121_VDPU_IDLE_BIT   0x00000100u   // 0x120 bit8：PD_VDPU 的总线空闲位

// CRU 的掩码与写值（offset 已在 video_calc.h 里：CLKSEL_CON(98) 0x488、CLKSEL_CON(99) 0x48C、
//   GATE_CON(44) 0x8B0、GATE_CON(45) 0x8B4、SOFTRST_CON(44) 0xAB0）
//   GATE_CON(44)：bit0 aclk_vdpu_root、bit1 aclk_vdpu_low_root、bit2 hclk_vdpu_root、bit5 aclk_vdpu_low_pre
//   （链接门控）、bit8 aclk_vpu、bit9 hclk_vpu；bit0、2 属公共段，bit1、5 属低速段，本单元的上下电表只写 bit8、9
//   SOFTRST_CON(44)：bit4～6 是 VDPU 总线的三根 BIU 复位线，bit8 A_VPU、bit9 H_VPU
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1677-1685、:1718、:2346、:2431]
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:457-462]
#define RKG_VID_CRU_RST45          0xAB4u            // SOFTRST_CON(45)：JPEG 解码与 JPEG 编码的门控与复位位（快照带上）
#define RKG_VID_V121_ROOT_GATES    0x00000005u       // 能否为 VDPU121 上电：GATE_CON(44) bit0、2 为 0（公共段已打开）
#define RKG_VID_V121_SEL98_MUX     0x00000780u       // 能否为 VDPU121 上电：CLKSEL_CON(98) [8:7] 与 [10:9] 的选源都为 0
                                                     //   （[8:7] = clk_400m_src 396 MHz、[10:9] = clk_200m_src 198 MHz）
#define RKG_VID_V121_GATES         0x00000327u       // 能否访问 VDPU121：GATE_CON(44) bit0、1、2、5、8、9 为 0
                                                     //   （整条父链，不只核设备自己的两个门控）
#define RKG_VID_V121_RSTS          0x00000370u       // 能否访问 VDPU121：SOFTRST_CON(44) bit4～6、8、9 为 0
#define RKG_VID_V121_GATE_BITS     0x00000300u       // 本单元的两个门控：bit8 aclk_vpu、bit9 hclk_vpu
#define RKG_VID_V121_RST_BITS      0x00000300u       // 本单元的两根复位线：bit8 A_VPU、bit9 H_VPU
#define RKG_VID_V121_GATE_CLOSE    0x03000300u       // 关闭 bit8、9：写使能 0x0300、数据 0x0300
#define RKG_VID_V121_GATE_OPEN     0x03000000u       // 打开 bit8、9：只写写使能，数据为 0
#define RKG_VID_V121_RST_HOLD      0x03000300u       // 拉住 bit8、9：写使能 0x0300、数据 0x0300
#define RKG_VID_V121_RST_REL       0x03000000u       // 撤销 bit8、9：只写写使能，数据为 0

// ---- VDPU121 窗口内的偏移 ---------------------------------------------------------------------------------------------
// 窗口 0xFDB50000 长 0x1000：VEPU2 编码段 +0x000～+0x3FF、解码段 +0x400～+0x7FF、IOMMU +0x800（一组 0x40）、
//   清缓存寄存器 +0xC10。解码段的寄存器 N 在 N × 4，因此厂商的 0x0DC、0x0E4、0x0E8 在本窗口是 0x4DC、0x4E4、0x4E8。
//   +0xC10 的含义没有查到：只在探测里读一次，作业里写一笔（由作业描述给出），本文件只用它的偏移
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4578-4632]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:55-70]
#define RKG_VID_V121_INT          0x4DCu   // 0x0DC 解码中断与状态（bit0 = 中断原状态）
#define RKG_VID_V121_DEC_EN       0x4E4u   // 0x0E4 启动与时钟门控（bit0 启动、bit4 时钟门控）
#define RKG_VID_V121_SOFT         0x4E8u   // 0x0E8 软复位：写 1 启动，读 0 表示已完成
#define RKG_VID_V121_STRM         0x500u   // 0x100 码流地址（地址表的一行）
#define RKG_VID_V121_MMU_GROUP    0u       // 一组 IOMMU 的组号
#define RKG_VID_V121_MMU_BASE     0x800u   // IOMMU 组基址（窗口内偏移）
#define RKG_VID_V121_CLR_CACHE    0xC10u   // 清缓存寄存器；VEPU2 段之外、IOMMU 之后

// ---- 快照：8 个 32 位寄存器，顺序固定 ---------------------------------------------------------------------------------
// 按设计只用得上两项判定涉及的寄存器：PMU 的 repair 与 idle，CRU 的四个选源与门控、两个复位寄存器。
//   结构另立，不改 RKG_VID_SNAP（vdec0 的诊断出参布局保持不变）；两份快照并进 RKG_VID_USNAP（video.h）。
//   读法用 video_calc.h 的 RkgVidSnapRdTab，读的次序就是表的次序，也是本结构的声明次序
typedef struct _RKG_VID_V121_SNAP {
  uint32_t Valid;               // 1 = 已从硬件读出；0 = PMU 或 CRU 没有映射，其余字段无意义
  uint32_t Repair;              // PMU 0x290：bit9 = PD_VDPU 已上电
  uint32_t Idle;                // PMU 0x120：bit8 = PD_VDPU 的总线空闲
  uint32_t Sel98;               // CLKSEL_CON(98)：两个选源（[8:7] 低速段、[10:9] hclk_vdpu_root）
  uint32_t Sel99;               // CLKSEL_CON(99)：aclk_jpeg_decoder_root 的选源（快照带上，日志用）
  uint32_t Gate44;              // GATE_CON(44)：六个与本单元有关的门控（bit0、1、2、5、8、9）
  uint32_t Gate45;              // GATE_CON(45)：其余 VDPU 单元的门控（快照带上，日志用）
  uint32_t Rst44;               // SOFTRST_CON(44)：bit4～6 的 BIU 复位线与 bit8、9 的 A_VPU、H_VPU
  uint32_t Rst45;               // SOFTRST_CON(45)：JPEG 解码与编码的复位线（快照带上，日志用）
} RKG_VID_V121_SNAP;

// 快照的寄存器个数（静态断言与探测的平铺按它定）；次序与上面的声明次序一致
#define RKG_VID_V121_SNAP_REGS  8u

static const RKG_VID_SNAP_REG RkgVidV121SnapRegs[RKG_VID_V121_SNAP_REGS] = {
  { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL98 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL99 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE44 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE45 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_RST44 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_RST45 },
};
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_V121_SNAP) == (1u + RKG_VID_V121_SNAP_REGS) * sizeof(uint32_t),
                      "RkgVidV121SnapRegs lists every register of RKG_VID_V121_SNAP in field order");

// ---- "能否为 VDPU121 上电"与"能否访问 VDPU121"两项判定 ----------------------------------------------------------------
// 判定项与顺序按 docs\video\platform\power-clock\design.md 的 VDPU121 一节；结果结构、失败填法与"同一原因只写第一次"
//   的记法复用 video_calc.h 的 RKG_VID_CHK、RkgVidChkFail 与 RkgVidChkLogAgain（Space 用 RKG_VID_SP_PMU 与
//   RKG_VID_SP_CRU，偏移按各自的基址算）。返回 1 = 全部满足；返回 0 = Fail 填第一个不满足的项。
// 能否为 VDPU121 上电（调用前提：公共段已由 RkgVidVdpuGet 上电，低速段还没取——取低速段的写要求公共段已上电，
//   正是本判定第 3 项核的内容。本判定只看硬件，不读引用掩码：掩码是软件状态）：
//   1. 快照有效；2. PD_VDPU 已上电且撤出空闲（0x290 bit9 为 1、0x120 bit8 为 0）；
//   3. GATE_CON(44) bit0、2 为 0（两个 VDPU 根时钟已打开）；4. CLKSEL_CON(98)[8:7] 与 [10:9] 为 0
//   （低速段与 hclk_vdpu_root 的选源都是本驱动写的那一档）
static __inline uint32_t
RkgVidV121CanPowerOn (const RKG_VID_V121_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Repair & RKG_VID_V121_VDPU_REPAIR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_V121_VDPU_IDLE_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate44 & RKG_VID_V121_ROOT_GATES) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Sel98 & RKG_VID_V121_SEL98_MUX) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL98, Snap->Sel98);
  }
  return 1u;
}

// 能否访问 VDPU121（上电表完成、低速段取到之后，读写 VDPU121 窗口的任何寄存器之前重读快照做本判定，不通过时不读）。
//   核整条父链的位，不只核设备自己的两个门控：父时钟还关着时读窗口会挂住总线。
//   1. 快照有效；2. GATE_CON(44) bit0、1、2、5、8、9 为 0（两个根时钟、低速段的两根与设备自己的两根都已打开）；
//   3. SOFTRST_CON(44) bit4～6、8、9 为 0（BIU 的三根与本单元的两根都没有拉着）
static __inline uint32_t
RkgVidV121CanAccess (const RKG_VID_V121_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Gate44 & RKG_VID_V121_GATES) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Rst44 & RKG_VID_V121_RSTS) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, Snap->Rst44);
  }
  return 1u;
}

// ---- 上电、下电与失败回退 --------------------------------------------------------------------------------------------
// 表按 docs\video\platform\power-clock\design.md 的 VDPU121 两节逐值生成，执行器 RkgVidSeqRun 原样复用
//   （video_seq_calc.h）。每笔写都是整字直写，写使能只覆盖 bit8、9；bit0、2 属公共段、bit1、5 属低速段，本表不写。
//   调用前提：公共段已上电、"能否为 VDPU121 上电"判定通过、低速段已由 RkgVidVdpuLowGet 取到（"能否访问"核 bit1、5）。
// 上电表（3 个子步）：先关后开。起点状态不确定时（例如上一次加载异常退出）先回到已知状态，关一个本来就关的门控
//   没有副作用
static const RKG_VID_SEQ_STEP RkgVidV121SeqUp[] = {
  /* 1 关闭本单元的两个门控：读回 bit8、9 为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, RKG_VID_V121_GATE_CLOSE, RKG_VID_V121_GATE_BITS,
    RKG_VID_V121_GATE_BITS },
  /* 2 打开本单元的两个门控：读回 bit8、9 为 0 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, RKG_VID_V121_GATE_OPEN, RKG_VID_V121_GATE_BITS, 0u },
  /* 3 撤销 A_VPU、H_VPU 的复位：读回 bit8、9 为 0 */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST44, RKG_VID_V121_RST_REL, RKG_VID_V121_RST_BITS, 0u },
};

// 下电表（1 个子步）：只关本单元的两个门控，读回 bit8、9 为 1。不写复位线、不写 PMU；关闭分页在表之前由链调用，
//   低速段与公共段在表之后由链放（放低速段在下电表之后：本单元的时钟先关、父时钟后关，与上电的次序相反）
static const RKG_VID_SEQ_STEP RkgVidV121SeqDown[] = {
  /* 1 关闭本单元的两个门控：读回 bit8、9 为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, RKG_VID_V121_GATE_CLOSE, RKG_VID_V121_GATE_BITS,
    RKG_VID_V121_GATE_BITS },
};

#define RKG_VID_V121_SEQ_UP_COUNT   ((uint32_t)(sizeof(RkgVidV121SeqUp) / sizeof(RkgVidV121SeqUp[0])))     // 3 个子步
#define RKG_VID_V121_SEQ_DOWN_COUNT ((uint32_t)(sizeof(RkgVidV121SeqDown) / sizeof(RkgVidV121SeqDown[0]))) // 1 个子步

// 上电（含失败与回退）：先跑上电表；失败时执行下电表（只有关门控一笔）——第 1～3 步失败时都还没有访问者，
//   关门控即可回到起点。回退也失败时返回 BROKEN，调用者把状态记为"失效"；调用前提同上
static __inline uint32_t
RkgVidV121SeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidV121SeqUp, RKG_VID_V121_SEQ_UP_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  if (RkgVidSeqRun(RkgVidV121SeqDown, RKG_VID_V121_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 下电：任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidV121SeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidV121SeqDown, RKG_VID_V121_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// ---- 读写通路的核对 --------------------------------------------------------------------------------------------------
// VDPU121 没有可读的产品号（厂商的 reg_id 为 -1，Armbian 下读出的 hw_id 为 0），链与复位里"读 ID 核对"一步换成
//   本表：读一次中断状态，读数为全 1 表示单元不可访问（总线不应答或窗口没有映射）。上电链、探测模式 2 与复位入口
//   共用这一张表
#define RKG_VID_V121_ACCESS_STEPS  1u

static const RKG_VID_SEQ_STEP RkgVidV121SeqRstGuard[RKG_VID_V121_ACCESS_STEPS] = {
  { 1, RKG_VID_SEQ_RDNEQ, RKG_VID_SP_VDPU121, 0u, RKG_VID_V121_INT, 0xFFFFFFFFu, 0u, 0xFFFFFFFFu, 0u },
};

// ---- 复位表 ----------------------------------------------------------------------------------------------------------
// 两张表按 docs\video\platform\reset\design.md 的 VDPU121 一节逐值生成，执行器 RkgVidSeqRun 原样复用。调用前提：
//   "能否访问 VDPU121"判定已通过；复位之后的关闭分页、强制复位与重新打开分页由复位入口接在表后。
// 软复位的步骤表（4 个子步）。厂商的软复位只写 0x0E8 ← 1 并等它读回 0，复位之前另写 0x0E4 ← 0、0x0DC ← 0；
//   轮询用现有的 RKG_VID_SEQ_POLL（上限 10 ms），比厂商的 5 µs 宽，不另加种类。
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:626-660]
#define RKG_VID_V121_SOFT_RST_STEPS  4u

static const RKG_VID_SEQ_STEP RkgVidV121SeqSoftRst[RKG_VID_V121_SOFT_RST_STEPS] = {
  /* 1 清启动与时钟门控位，不读回 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDPU121, 0u, RKG_VID_V121_DEC_EN, 0x00000000u, 0u, 0u },
  /* 2 清中断状态，不读回 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDPU121, 0u, RKG_VID_V121_INT, 0x00000000u, 0u, 0u },
  /* 3 启动软复位：整字写 1，不读回 */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_VDPU121, 0u, RKG_VID_V121_SOFT, 0x00000001u, 0u, 0u },
  /* 4 等软复位完成：0x4E8 读回 0，超时 10 ms */
  { 4, RKG_VID_SEQ_POLL, RKG_VID_SP_VDPU121, 0u, RKG_VID_V121_SOFT, 0x00000000u, 0xFFFFFFFFu, 0u },
};

// CRU 复位的步骤表（3 个子步：拉住、延时 5 µs、撤销）。写使能只覆盖 bit8、9，不写 BIU 的 bit4～6，也不写同一
//   寄存器里的其余位；整字直写，不读改写。厂商在软复位失败时拉住 rst_a、rst_h，中间延时 5 µs 再撤销
//   （注释写明不能省，否则复位之后 IOMMU 不工作）
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:637-660]
#define RKG_VID_V121_CRU_RST_STEPS  3u

static const RKG_VID_SEQ_STEP RkgVidV121SeqCruRst[RKG_VID_V121_CRU_RST_STEPS] = {
  /* 1 拉住 A_VPU、H_VPU：读回 bit8、9 为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST44, RKG_VID_V121_RST_HOLD, RKG_VID_V121_RST_BITS,
    RKG_VID_V121_RST_BITS },
  /* 2 延时 5 µs */
  { 2, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u },
  /* 3 撤销两根复位线（只写写使能）：读回 bit8、9 为 0 */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST44, RKG_VID_V121_RST_REL, RKG_VID_V121_RST_BITS, 0u },
};

// CRU 复位：返回 1 = 完成；0 = 停在失败步。失败时补一笔撤销：第 1 步的拉住已经写出（读回没通过说明写进去的值
//   不对）、第 3 步的撤销没有读回通过，两种情况都可能把复位线留在拉着的状态——照 vdec1、编码核与 AV1 的同一做法
//   再写一次撤销，不留单元在复位保持。撤销这一笔不经执行器的步骤循环，直接走写回调
static __inline uint32_t
RkgVidV121SeqCruReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidV121SeqCruRst, RKG_VID_V121_CRU_RST_STEPS, Cb, Ctx, Rec, Fail) != 0u) {
    return 1u;
  }
  if (Fail->Step == 1u || Fail->Step == 3u) {   // 复位线拉住过：先撤销一次，SOFTRST_CON(44) 的 bit8、9 回到 0
    Cb->Wr(Ctx, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, RKG_VID_V121_RST_REL);
  }
  return 0u;
}

// ---- 一组 IOMMU 的 Bank ----------------------------------------------------------------------------------------------
// VDPU121 的 IOMMU 在窗口内 +0x800，一组 0x40 字节（物理 0xFDB50800）。节点没有 rockchip,disable-mmu-reset，
//   打开分页之前发强制复位（命令 6），因此 ForceReset = 1；打开、关闭与切换的表由 RkgVidMmuOnTable 等按 Bank 生成，
//   本文件不另写表
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-592]
static const uint16_t RkgVidV121MmuBase[1] = { RKG_VID_V121_MMU_BASE };
static const RKG_VID_MMU_BANK RkgVidMmuBankV121 = { RkgVidV121MmuBase, RKG_VID_SP_VDPU121, 1u, 1u };

// 写前通知的序列名（RkgVidSeqStepName 按它取，单元描述引用这一张）：上电失败后的回退来自下电表，上电这一趟里
//   改称 v121-rollback；其余步骤表（上电、软复位、CRU 复位、通路核对）用上下文的序列名
static const RKG_VID_SEQ_NAME RkgVidV121SeqNames[] = {
  { RkgVidV121SeqDown, RKG_VID_V121_SEQ_DOWN_COUNT, NULL, "v121-rollback" },
};
#define RKG_VID_V121_SEQ_NAMES ((uint32_t)(sizeof(RkgVidV121SeqNames) / sizeof(RkgVidV121SeqNames[0])))

// ---- 作业描述（两份） --------------------------------------------------------------------------------------------------
// 旧格式解码核每帧的启动笔序：先软复位（0x4E4 ← 0、0x4E8 ← 1，等 5 µs），再清中断状态（0x4DC ← 0），
//   再按开关写清缓存（0xC10 ← 1，可省略），然后是按用户条目、内存屏障与启动笔。寄存器号是单元内偏移，窗口前缀
//   UserBase = 0x400（解码段从窗口 +0x400 起）。启动寄存器 0x0E4 同时带启动位：它的用户条目生成为跳过笔，值并进启动笔
//   （(用户值 & 0x0003F434) | 0x31，照厂商 vdpu2 的 reg[en] | START）。结束掩码取厂商的 VDPU2_DEC_INT_RAW（bit0）之外
//   的完成位、错误位与片中断位之并 0x3370（理由见下面 0x4DC 的位一节）：bit0 是每一次被认领的中断都会置的"中断已置"，
//   不放进结束掩码。
//   清缓存（窗口 +0xC10）的含义没有查到：厂商在 RK3588 上每作业写，主线在 RK3568 上不写。开关 VideoLegacyClrCache 缺省
//   为 1（照厂商），为 0 时用第二份描述（少第 5 笔，笔数 113 而不是 114）。
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:55-70、:353-354、:579-590]
#define RKG_VID_V121_JOB_FIXED_CLR    5u   // 固定笔：0x4E4 ← 0、0x4E8 ← 1、延时 5 µs、0x4DC ← 0、0xC10 ← 1
#define RKG_VID_V121_JOB_FIXED_NOCLR  4u   // 上面四笔（没有清缓存那一笔）

// 固定段的写值。0x4E4 ← 0 停住解码与时钟门控；0x4E8 ← 1 启动软复位，随后等 5 µs（软复位在 5 µs 内完成）；
//   0x4DC ← 0 清上一次作业留下的状态位；0xC10 ← 1 清缓存
#define RKG_VID_V121_JOB_SOFT_RST     0x00000001u
#define RKG_VID_V121_JOB_CLR_CACHE    0x00000001u
#define RKG_VID_V121_JOB_SOFT_WAIT_US 5u

static const RKG_VID_JOB_STEP RkgVidJobV121FixedClr[RKG_VID_V121_JOB_FIXED_CLR] = {
  { RKG_VID_JOB_ST_WRITE, RKG_VID_V121_DEC_EN, 0x00000000u },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_V121_SOFT, RKG_VID_V121_JOB_SOFT_RST },
  { RKG_VID_JOB_ST_DELAY, 0u, RKG_VID_V121_JOB_SOFT_WAIT_US },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_V121_INT, 0x00000000u },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_V121_CLR_CACHE, RKG_VID_V121_JOB_CLR_CACHE },
};

static const RKG_VID_JOB_STEP RkgVidJobV121FixedNoClr[RKG_VID_V121_JOB_FIXED_NOCLR] = {
  { RKG_VID_JOB_ST_WRITE, RKG_VID_V121_DEC_EN, 0x00000000u },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_V121_SOFT, RKG_VID_V121_JOB_SOFT_RST },
  { RKG_VID_JOB_ST_DELAY, 0u, RKG_VID_V121_JOB_SOFT_WAIT_US },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_V121_INT, 0x00000000u },
};

// 0x4DC 的位（厂商的 VDPU2_DEC_INT_*）：bit0 中断已置、bit4 完成、bit5 总线错、bit6 缓冲空、bit8 ASO 错、bit9 片、
//   bit12 码流错、bit13 超时。错误掩码 0x3160 照厂商 vdpu_isr 的 err_mask（不含完成位、bit0 与 bit9），硬件超时是
//   bit13。结束作业的位是完成、错误与 bit9 之并 0x3370：厂商在每一次中断里都结束当前作业，ISR 认领时已整字写
//   0x4E4 ← 0x10 关解码时钟，只有 bit9（片中断，本驱动不用片模式）而没有完成位的一次中断若不结束作业，作业要等到软件
//   超时；带 bit9 而没有完成位时判失败
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:579-621]
#define RKG_VID_V121_JOB_DONE_BIT     0x00000010u
#define RKG_VID_V121_JOB_ERR_MASK     0x00003160u
#define RKG_VID_V121_JOB_SLICE_BIT    0x00000200u
#define RKG_VID_V121_JOB_TIMEOUT_BIT  0x00002000u
#define RKG_VID_V121_JOB_END_MASK     (RKG_VID_V121_JOB_DONE_BIT | RKG_VID_V121_JOB_ERR_MASK | RKG_VID_V121_JOB_SLICE_BIT)

// 启动笔：启动寄存器 0x0E4 的用户条目跳过，启动笔写 (用户值 & 0x0003F434) | 0x31。0x31 = bit0 启动 + bit4 时钟门控
//   之外的复位后初值（厂商 run 的最后写 reg[en] | START）
#define RKG_VID_V121_JOB_START_USER_REG  0x00E4u
#define RKG_VID_V121_JOB_START_USER_MASK 0x0003F434u
#define RKG_VID_V121_JOB_START_OFF       (RKG_VID_V121_DEC_EN)
#define RKG_VID_V121_JOB_START_VAL       0x00000031u

static const RKG_VID_JOB_DESC RkgVidJobV121 = {
  RkgVidJobV121FixedClr, RKG_VID_V121_JOB_FIXED_CLR, NULL, 0u, 0x400u,
  RKG_VID_V121_JOB_START_OFF, RKG_VID_V121_JOB_START_VAL,
  RKG_VID_V121_JOB_END_MASK, RKG_VID_V121_JOB_DONE_BIT, RKG_VID_V121_JOB_ERR_MASK, RKG_VID_V121_JOB_TIMEOUT_BIT,
  RKG_VID_JOB_DUMP_FIRST_DEC,
  RKG_VID_V121_JOB_START_USER_REG, RKG_VID_V121_JOB_START_USER_MASK, 0u,   // 作业后不补软复位
};

static const RKG_VID_JOB_DESC RkgVidJobV121NoClr = {
  RkgVidJobV121FixedNoClr, RKG_VID_V121_JOB_FIXED_NOCLR, NULL, 0u, 0x400u,
  RKG_VID_V121_JOB_START_OFF, RKG_VID_V121_JOB_START_VAL,
  RKG_VID_V121_JOB_END_MASK, RKG_VID_V121_JOB_DONE_BIT, RKG_VID_V121_JOB_ERR_MASK, RKG_VID_V121_JOB_TIMEOUT_BIT,
  RKG_VID_JOB_DUMP_FIRST_DEC,
  RKG_VID_V121_JOB_START_USER_REG, RKG_VID_V121_JOB_START_USER_MASK, 0u,
};

// 开关 VideoLegacyClrCache 的换算（适配器键 Parameters\VideoLegacyClrCache 的 DWORD）：1 = 作业写清缓存一笔（用
//   RkgVidJobV121），0 = 不写（用 RkgVidJobV121NoClr）。值不存在（Have 为 0）或为 1 时按 1；其它值按 1 并在第一次写一行
//   W（Warn 出参为 1，同一取值只在第一次写行由调用者判）。上电链读一次存进单元状态，作业生成时按它选描述
static __inline uint32_t
RkgVidV121ClrCachePlan (uint32_t Have, uint32_t Value, uint32_t *Warn)
{
  if (Warn != NULL) {
    *Warn = 0u;
  }
  if (Have == 0u) {
    return 1u;
  }
  if (Value == 0u) {
    return 0u;
  }
  if (Value != 1u) {
    if (Warn != NULL) {
      *Warn = 1u;
    }
  }
  return 1u;
}
