// video_iep2_calc.h：IEP2（去隔行单元）的平台纯逻辑——窗口内偏移、快照、两项判定（能否为 IEP2 上电、能否访问 IEP2）、
//   上电与下电的步骤表、软复位表与经 CRU 复位线的复位表、版本核对、中断开关表与认领判定、一组 IOMMU 的 Bank、
//   写前通知的序列名表与作业描述 RkgVidJobIep2。窗口 0xFDBB0000 长 0x1000；单元描述与硬件入口在 video_iep2_hw.c。
//   寄存器位与读数的依据见 docs\video\platform\power-clock\platform.md 的 IEP2 一节，判定项与步骤表见同目录
//   design.md 的 IEP2 一节与 docs\video\platform\reset\design.md 的 IEP2 一节。
//   只计算、不访问硬件：输入是寄存器快照里的值，输出判定结果与要写的寄存器内容，经 RKG_VID_SEQ_CB 的四个回调执行；
//   test\hosttest_core.c 直接包含本文件做单测（run-core.ps1 只链接固定的几份 .c，所以纯函数一律放头文件）。
// 文档：VID-PLAT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"   // RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB / RKG_VID_CHK / RKG_VID_MMU_BANK / RkgVidGpll：与其余单元共用

// 执行器与判定的寄存器组第 17 个取值：IEP2 窗口（0xFDBB0000，长 0x1000）内的偏移。单元寄存器与它的 IOMMU 在同一窗口、
//   同一组：PMU 0、CRU 1、vdec0 2、VSI 3、AV1 4、编码核 5、编码 IOMMU 6、vdec1 7、VDPU121 8、rkjpegd 9、VEPU121
//   四核 10～13、RGA3 两核 14、15 之后顺延
#define RKG_VID_SP_IEP2          16u

// 单元在 GATE_CON(45)、SOFTRST_CON(45) 上的位与 PMU 的两个位。上电表、下电表与两张复位表只写这三位：
//   GATE_CON(45)：bit4 hclk_iep2p0（父时钟 hclk_vdpu_root）、bit5 aclk_iep2p0（父时钟 aclk_vdpu_low_pre）、
//   bit6 clk_iep2p0_core（父时钟 gpll_cpll_p）
//   SOFTRST_CON(45)：bit4 H_IEP2P0、bit5 A_IEP2P0、bit6 IEP2P0_CORE
//   aclk_iep2p0 的父时钟 aclk_vdpu_low_pre 是低速段的门控（GATE_CON(44) bit5），hclk 的父时钟 hclk_vdpu_root 与
//   aclk_vdpu_low_root 是公共段的门控（GATE_CON(44) bit2、bit0 与 bit1）；这几位归公共段与低速段，本文件不写
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1689-1693、:2348-2349、:2431]
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:457-459、:475-477]
#define RKG_VID_IEP2_VDPU_REPAIR_BIT 0x00000200u   // 0x290 bit9：PD_VDPU 已上电且修复完成
#define RKG_VID_IEP2_VDPU_IDLE_BIT   0x00000100u   // 0x120 bit8：PD_VDPU 的总线空闲位
#define RKG_VID_IEP2_GATE45_BITS     0x00000070u   // 本单元在 GATE_CON(45) 上的三位：bit4～6
#define RKG_VID_IEP2_GATE45_CLOSE    0x00700070u   // 关闭 bit4～6：写使能 0x0070、数据 0x0070
#define RKG_VID_IEP2_GATE45_OPEN     0x00700000u   // 打开 bit4～6：只写写使能，数据为 0
#define RKG_VID_IEP2_RST45           0xAB4u        // SOFTRST_CON(45)：bit4～6 是本单元的三根复位线
#define RKG_VID_IEP2_RST45_BITS      0x00000070u   // 本单元的三根复位线：bit4～6
#define RKG_VID_IEP2_RST45_REL       0x00700000u   // 撤销 bit4～6：只写写使能，数据为 0

// CRU 的其余掩码与写值。CLKSEL_CON(99) 的偏移用 video_calc.h 的同值常量 RKG_VID_CRU_SEL99（0x48C）：[12] 选源
//   （0 = GPLL）、[11:7] 分频（÷(n+1)），[6:0] 是 aclk_jpeg_decoder_root 的选源与分频（公共段），本表不写。
//   本单元的核心时钟取 GPLL ÷3 = 396 MHz：[12] 写 0、[11:7] 写 2，与手册的复位值、开发板实测的读数相同；不取本模块
//   "可分频时钟取 GPLL ÷2" 的规则（594 MHz 缺少可参考的实测值）
//   [参考: ext-src/rk3588-trm/text/part1-ch02-cru.txt:5651-5675]
#define RKG_VID_IEP2_SEL99_BITS      0x00001F80u   // [12:7]：选源与分频
#define RKG_VID_IEP2_SEL99_VAL       0x00000100u   // [12] = 0（GPLL）、[11:7] = 2（÷3）
#define RKG_VID_IEP2_SEL99_WR        0x1F800100u    // 写使能 [12:7]、数据 0x0100
#define RKG_VID_IEP2_ROOT_GATES      0x00000005u   // 能否为 IEP2 上电：GATE_CON(44) bit0、2 为 0（公共段已打开）
#define RKG_VID_IEP2_ACC_GATE44      0x00000027u   // 能否访问 IEP2：GATE_CON(44) bit0、1、2、5 为 0（公共段与低速段）
#define RKG_VID_IEP2_ACC_GATE45      0x00000070u   // 能否访问 IEP2：GATE_CON(45) bit4～6 为 0
#define RKG_VID_IEP2_ACC_RST44       0x00000070u   // 能否访问 IEP2：SOFTRST_CON(44) bit4～6 为 0（三根 BIU 复位线）
#define RKG_VID_IEP2_ACC_RST45       0x00000070u   // 能否访问 IEP2：SOFTRST_CON(45) bit4～6 为 0

// ---- IEP2 窗口内的偏移 ------------------------------------------------------------------------------------------------
// 设备树的单元节点 reg 长 0x500，IOMMU 节点在 0x800 长 0x100；手册的寄存器到 0x4EC（检测结果）与 0x828（IOMMU）
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4915]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h]
//   [参考: ext-src/rk3588-trm/text/part2-ch08-iep.txt:157、:995]
// 驱动直接读写的偏移：0x000 启动、0x004 配置 0（只在软复位时写 bit21）、0x008 工作模式、0x014 状态、
//   0x020 中断使能、0x024 中断清除、0x028 中断状态、0x02C 原始中断状态、0x050 超时配置、0x054 版本号；
//   0x400～0x4EC 的检测结果由作业之后的读回读（只读）；IOMMU 一组在 0x800
#define RKG_VID_IEP2_FRM_START   0x000u   // 启动：bit0 写 1 启动作业
#define RKG_VID_IEP2_CONFIG0     0x004u   // 配置 0：bit21 写 1 软复位（自清），bit19～22 是复位与保护位
#define RKG_VID_IEP2_WORK_MODE   0x008u   // 工作模式：bit0 为 1 是 IEP2 模式（本驱动每个作业都写 1）
#define RKG_VID_IEP2_STATUS      0x014u   // 状态：bit0 arst_finish_done，写 1 清零或帧启动清零
#define RKG_VID_IEP2_INT_EN_REG  0x020u   // 中断使能
#define RKG_VID_IEP2_INT_CLR_REG 0x024u   // 中断清除：写 1 清
#define RKG_VID_IEP2_INT_STS_REG 0x028u   // 中断状态：ISR 读它
#define RKG_VID_IEP2_INT_RAW_REG 0x02Cu   // 原始中断状态（厂商不读，手册列为只读）
#define RKG_VID_IEP2_TIMEOUT_CFG 0x050u   // 超时配置：厂商每作业写 0x83FFFFFF
#define RKG_VID_IEP2_VERSION     0x054u   // IEP_VERSION_INFO：只读，复位值 0x20000000，[31:28] 是主版本 2
#define RKG_VID_IEP2_DECT_BASE   0x400u   // 检测结果的第一个寄存器（0x400～0x434 共 14 个，OSD 区在 0x440 起）
#define RKG_VID_IEP2_MMU_GROUP   0u       // 一组 IOMMU 的组号
#define RKG_VID_IEP2_MMU_BASE    0x800u   // IOMMU 组基址（窗口内偏移）

// 软复位的位与轮询上限。IEP_CONFIG0 的 bit21（厂商 ACLK_SRESET_P）写 1 启动、自清；完成条件是 STATUS 的 bit0 为 1。
//   厂商只用 5 µs 的超时（readl_relaxed_poll_timeout(..., 0, 5)），本驱动取 100 次 × 1 µs（约 100 µs），与 rkjpegd
//   的软复位上限相同：复位入口在 PASSIVE 级的工作项里，忙等 100 µs 可以接受
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:1017-1043]
//   [参考: ext-src/rk3588-trm/text/part2-ch08-iep.txt:157、:995]
#define RKG_VID_IEP2_SOFT_RST_BIT  0x00200000u   // IEP_CONFIG0 bit21：ACLK_SRESET_P
#define RKG_VID_IEP2_STATUS_DONE   0x00000001u   // STATUS bit0：arst_finish_done
#define RKG_VID_IEP2_RST_POLLS     100u

// 中断的位。INT_EN 写 0x33（bit0 帧完成、bit1 OSD 区超限、bit4 总线错、bit5 超时），清除写全 1；ISR 按 0x33 认领，
//   按 0x31（厂商的 RO_VALID_INT_STS：bit0、4、5，不含 bit1 OSD 区超限——它不结束作业）判是否置起待处理位
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:649-664]
#define RKG_VID_IEP2_INT_EN        0x00000033u
#define RKG_VID_IEP2_INT_VALID     0x00000031u

// ---- 快照：12 个 32 位寄存器，顺序固定 --------------------------------------------------------------------------------
// 单元自己的 8 个：PMU 的 0x290（PD_VDPU 的 repair 位）与 0x120（总线空闲），CRU 的 CLKSEL_CON(98)、CLKSEL_CON(99)、
//   GATE_CON(44)、GATE_CON(45)、SOFTRST_CON(44) 与 SOFTRST_CON(45)。
// GPLL 的 4 个：GPLL_CON0、GPLL_CON1、GPLL_CON2 与 MODE_CON0。"能否为 IEP2 上电"的第 4 项用 video_calc.h 的
//   RkgVidGpll 核 GPLL 可用（与 vdec0、vdec1、AV1、RGA3 的快照同一组四个寄存器），核心时钟取 GPLL ÷3，GPLL 不可用时
//   频率不对；失败行要写出原始读数，因此四个寄存器一并读进快照。
// 结构另立，不改 RKG_VID_SNAP（vdec0 的诊断出参布局保持不变）；快照并进 RKG_VID_USNAP（video.h）。读法用 video_calc.h
//   的 RkgVidSnapRdTab，读的次序就是表的次序，也是本结构的声明次序
typedef struct _RKG_VID_IEP2_SNAP {
  uint32_t Valid;               // 1 = 已从硬件读出；0 = PMU 或 CRU 没有映射，其余字段无意义
  uint32_t Repair;              // PMU 0x290：bit9 = PD_VDPU 已上电
  uint32_t Idle;                // PMU 0x120：bit8 = PD_VDPU 的总线空闲
  uint32_t Sel98;               // CLKSEL_CON(98)：VDPU 根的选源（快照带上，日志用）
  uint32_t Sel99;               // CLKSEL_CON(99)：aclk_jpeg_decoder_root 与 clk_iep2p0_core 的选源与分频
  uint32_t Gate44;              // GATE_CON(44)：公共段的 bit0、2，低速段的 bit1、5 与其余单元的门控
  uint32_t Gate45;              // GATE_CON(45)：本单元的三个门控 bit4～6 与其余单元的门控
  uint32_t Rst44;               // SOFTRST_CON(44)：bit4～6 的三根 BIU 复位线
  uint32_t Rst45;               // SOFTRST_CON(45)：本单元的三根复位线 bit4～6
  uint32_t GpllCon0;            // GPLL_CON0：m
  uint32_t GpllCon1;            // GPLL_CON1：p、s
  uint32_t GpllCon2;            // GPLL_CON2：k（小数部分）
  uint32_t ModeCon0;            // MODE_CON0：[3:2] 的 GPLL 模式
} RKG_VID_IEP2_SNAP;

// 快照的寄存器个数（静态断言与探测的平铺按它定）；次序与上面的声明次序一致
#define RKG_VID_IEP2_SNAP_REGS  12u

static const RKG_VID_SNAP_REG RkgVidIep2SnapRegs[RKG_VID_IEP2_SNAP_REGS] = {
  { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL98 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL99 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE44 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE45 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_RST44 },
  { RKG_VID_SP_CRU, RKG_VID_IEP2_RST45 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0 },
};
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_IEP2_SNAP) == (1u + RKG_VID_IEP2_SNAP_REGS) * sizeof(uint32_t),
                      "RkgVidIep2SnapRegs lists every register of RKG_VID_IEP2_SNAP in field order");

// GPLL 的频率与核对：与 vdec0 同一组寄存器、同一算法，复用 video_calc.h 的 RkgVidGpll（它只读四个 GPLL 字段）
static __inline void
RkgVidIep2Gpll (const RKG_VID_IEP2_SNAP *Snap, RKG_VID_GPLL *Out)
{
  RKG_VID_SNAP V;

  V.GpllCon0 = Snap->GpllCon0;
  V.GpllCon1 = Snap->GpllCon1;
  V.GpllCon2 = Snap->GpllCon2;
  V.ModeCon0 = Snap->ModeCon0;
  RkgVidGpll(&V, Out);
}

// ---- "能否为 IEP2 上电"与"能否访问 IEP2"两项判定 ------------------------------------------------------------------------
// 判定项与顺序按 docs\video\platform\power-clock\design.md 的 IEP2 一节；结果结构、失败填法与"同一原因只写第一次"
//   的记法复用 video_calc.h 的 RKG_VID_CHK、RkgVidChkFail 与 RkgVidChkLogAgain（Space 用 RKG_VID_SP_PMU 与
//   RKG_VID_SP_CRU，偏移按各自的基址算）。返回 1 = 全部满足；返回 0 = Fail 填第一个不满足的项。
// 能否为 IEP2 上电（调用前提：公共段已由 RkgVidVdpuGet 上电，低速段还没取——取低速段的写要求公共段已上电，正是本
//   判定第 3 项核的内容。本判定只看硬件，不读引用掩码：掩码是软件状态）：
//   1. 快照有效；2. PD_VDPU 已上电且撤出空闲（0x290 bit9 为 1、0x120 bit8 为 0）；
//   3. GATE_CON(44) bit0、2 为 0（两个 VDPU 根时钟已打开）；4. GPLL 可用（PLL 模式、k 为 0、1188 MHz）
static __inline uint32_t
RkgVidIep2CanPowerOn (const RKG_VID_IEP2_SNAP *Snap, RKG_VID_CHK *Fail)
{
  RKG_VID_GPLL G;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Repair & RKG_VID_IEP2_VDPU_REPAIR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_IEP2_VDPU_IDLE_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate44 & RKG_VID_IEP2_ROOT_GATES) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  RkgVidIep2Gpll(Snap, &G);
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

// 能否访问 IEP2（上电表完成、低速段取到之后，读写 IEP2 窗口的任何寄存器之前重读快照做本判定，不通过时不读）。
//   核整条父链的位，不只核设备自己的三个门控：父时钟还关着时读窗口会挂住总线。以下六项全部满足时才能访问：
//   1. 快照有效；2. 0x290 bit9 为 1 且 0x120 bit8 为 0（PD_VDPU 已上电、总线已撤出空闲）；
//   3. GATE_CON(44) bit0、1、2、5 为 0（公共段的两根与低速段的两根都已打开）；
//   4. GATE_CON(45) bit4～6 为 0（本单元的三个门控已打开）；
//   5. SOFTRST_CON(44) bit4～6 为 0（VDPU 总线的三根 BIU 复位线没有拉着）；
//   6. SOFTRST_CON(45) bit4～6 为 0（H_IEP2P0、A_IEP2P0、IEP2P0_CORE 没有拉着）
static __inline uint32_t
RkgVidIep2CanAccess (const RKG_VID_IEP2_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Repair & RKG_VID_IEP2_VDPU_REPAIR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_IEP2_VDPU_IDLE_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate44 & RKG_VID_IEP2_ACC_GATE44) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Gate45 & RKG_VID_IEP2_ACC_GATE45) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, Snap->Gate45);
  }
  if ((Snap->Rst44 & RKG_VID_IEP2_ACC_RST44) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, Snap->Rst44);
  }
  if ((Snap->Rst45 & RKG_VID_IEP2_ACC_RST45) != 0u) {
    return RkgVidChkFail(Fail, 6u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, Snap->Rst45);
  }
  return 1u;
}

// 版本核对：读 IEP_VERSION_INFO（0x054）一次交给它，同时核了读写通路与硬件版本。手册的复位值是 0x20000000，
//   [31:28] 是主版本 2；读到 0xFFFFFFFF（总线不应答）或 0（窗口没有映射）自然拒收。厂商不读这个寄存器
//   [参考: ext-src/rk3588-trm/text/part2-ch08-iep.txt:995]
static __inline uint32_t
RkgVidIep2IdOk (uint32_t Version)
{
  return ((Version >> 28) == 2u) ? 1u : 0u;
}

// ---- 上电、下电与失败回退 --------------------------------------------------------------------------------------------
// 表按 docs\video\platform\power-clock\design.md 的 IEP2 一节逐值生成，执行器 RkgVidSeqRun 原样复用（video_seq_calc.h）。
//   每笔写都是整字直写，写使能只覆盖 bit4～6；bit0、2 属公共段、bit1、5 属低速段，本表不写。选源在门控关闭时写
//   （与现有各单元同一规则）。不写 PMU、不发空闲请求：设备树的 iep 节点带 rockchip,skip-pmu-idle-request，对
//   PD_VDPU 发空闲请求会停下同域的其它单元
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4895]
//   调用前提：公共段已上电、"能否为 IEP2 上电"判定通过、低速段已由 RkgVidVdpuLowGet 取到（"能否访问"核 bit1、5）。
// 上电表（4 个子步）：先关后开。起点状态不确定时（例如上一次加载异常退出）先回到已知状态，关一个本来就关的门控
//   没有副作用
static const RKG_VID_SEQ_STEP RkgVidIep2SeqUp[] = {
  /* 1 关闭本单元的三个门控：读回 bit4～6 为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, RKG_VID_IEP2_GATE45_CLOSE,
    RKG_VID_IEP2_GATE45_BITS, RKG_VID_IEP2_GATE45_BITS },
  /* 2 写核心时钟的选源与分频（门控仍关着）：读回 [12:7] 为 0x02（GPLL ÷3 = 396 MHz） */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL99, RKG_VID_IEP2_SEL99_WR,
    RKG_VID_IEP2_SEL99_BITS, RKG_VID_IEP2_SEL99_VAL },
  /* 3 打开本单元的三个门控：读回 bit4～6 为 0 */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, RKG_VID_IEP2_GATE45_OPEN,
    RKG_VID_IEP2_GATE45_BITS, 0u },
  /* 4 撤销 H_IEP2P0、A_IEP2P0、IEP2P0_CORE 的复位：读回 bit4～6 为 0 */
  { 4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_IEP2_RST45, RKG_VID_IEP2_RST45_REL,
    RKG_VID_IEP2_RST45_BITS, 0u },
};

// 下电表（1 个子步）：只关本单元的三个门控，读回 bit4～6 为 1。不写复位线、不写 PMU；关闭分页在表之前由链调用，
//   低速段与公共段在表之后由链放（本单元的时钟先关、父时钟后关，与上电的次序相反）
static const RKG_VID_SEQ_STEP RkgVidIep2SeqDown[] = {
  /* 1 关闭本单元的三个门控：读回 bit4～6 为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, RKG_VID_IEP2_GATE45_CLOSE,
    RKG_VID_IEP2_GATE45_BITS, RKG_VID_IEP2_GATE45_BITS },
};

#define RKG_VID_IEP2_SEQ_UP_COUNT   ((uint32_t)(sizeof(RkgVidIep2SeqUp) / sizeof(RkgVidIep2SeqUp[0])))     // 4 个子步
#define RKG_VID_IEP2_SEQ_DOWN_COUNT ((uint32_t)(sizeof(RkgVidIep2SeqDown) / sizeof(RkgVidIep2SeqDown[0]))) // 1 个子步

// 上电（含失败与回退）：先跑上电表；失败时执行下电表——它只有关门控一笔，第 1、2 步失败时补这一笔即可，第 3、4 步
//   失败时整张下电表也只有这一笔（复位线只撤销过、没有拉住）。回退也失败时返回 BROKEN，调用者把状态记为"失效"；
//   调用前提同上
static __inline uint32_t
RkgVidIep2SeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidIep2SeqUp, RKG_VID_IEP2_SEQ_UP_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  if (RkgVidSeqRun(RkgVidIep2SeqDown, RKG_VID_IEP2_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 下电：任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidIep2SeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidIep2SeqDown, RKG_VID_IEP2_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// ---- 复位表 ----------------------------------------------------------------------------------------------------------
// 两张表按 docs\video\platform\reset\design.md 的 IEP2 一节逐值生成，执行器 RkgVidSeqRun 原样复用。调用前提：
//   "能否访问 IEP2"判定已通过；复位之后的关闭分页、强制复位与重新打开分页由复位入口接在表后。
// 复位入口走过哪一路（RkgVidIep2Reset 的出参）：软复位完成时置 SOFT；软复位没有完成、CRU 复位表执行完成时置 CRU。
//   复位入口按这两位置本引擎的软复位与硬复位计数（与 vdec1 的 DONE_SOFT / DONE_CRU 同一口径）
#define RKG_VID_IEP2_DONE_SOFT  0x00000001u
#define RKG_VID_IEP2_DONE_CRU   0x00000002u

// CRU 复位的步骤表（7 个子步）：照厂商 iep2_reset 的次序 A、H、CORE，中间延时 5 µs，再依次撤销；三次拉住各写一笔，
//   写使能只覆盖一位。厂商的注释写明这个延时不能省，否则复位之后 IOMMU 不工作
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:1025-1043]
#define RKG_VID_IEP2_CRU_RST_STEPS  7u

static const RKG_VID_SEQ_STEP RkgVidIep2SeqCruRst[RKG_VID_IEP2_CRU_RST_STEPS] = {
  /* 1 拉住 A_IEP2P0（bit5） */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_IEP2_RST45, 0x00200020u, 0u, 0u },
  /* 2 拉住 H_IEP2P0（bit4） */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_IEP2_RST45, 0x00100010u, 0u, 0u },
  /* 3 拉住 IEP2P0_CORE（bit6） */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_IEP2_RST45, 0x00400040u, 0u, 0u },
  /* 4 延时 5 µs */
  { 4, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u },
  /* 5 撤销 A_IEP2P0（只写写使能） */
  { 5, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_IEP2_RST45, 0x00200000u, 0u, 0u },
  /* 6 撤销 H_IEP2P0（只写写使能） */
  { 6, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_IEP2_RST45, 0x00100000u, 0u, 0u },
  /* 7 撤销 IEP2P0_CORE（只写写使能） */
  { 7, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_IEP2_RST45, 0x00400000u, 0u, 0u },
};

// 软复位的步骤表（2 个子步）：写 IEP_CONFIG0 ← bit21 启动软复位，再轮询 STATUS 的 bit0 变成 1；轮询上限
//   RKG_VID_IEP2_RST_POLLS。不先清 STATUS 的 bit0：照厂商，上一次复位留下的 bit0 若仍为 1 会立即通过，此时单元本来
//   就是空闲的，不影响结果
#define RKG_VID_IEP2_SOFT_RST_STEPS 2u

static const RKG_VID_SEQ_STEP RkgVidIep2SeqSoftRst[RKG_VID_IEP2_SOFT_RST_STEPS] = {
  /* 1 启动软复位：IEP_CONFIG0 ← bit21，不读回 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_IEP2, 0u, RKG_VID_IEP2_CONFIG0, RKG_VID_IEP2_SOFT_RST_BIT, 0u, 0u },
  /* 2 等软复位完成：STATUS 的 bit0 为 1，上限 RKG_VID_IEP2_RST_POLLS 次 */
  { 2, RKG_VID_SEQ_POLL, RKG_VID_SP_IEP2, 0u, RKG_VID_IEP2_STATUS, RKG_VID_IEP2_STATUS_DONE,
    RKG_VID_IEP2_STATUS_DONE, 0u },
};

// 软复位：按上面的表执行，轮询上限 RKG_VID_IEP2_RST_POLLS。返回 1 = 完成，0 = 停在失败步（Fail 填步号、偏移、
//   期望值、最后读数与轮询次数）
static __inline uint32_t
RkgVidIep2SeqSoftReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  return RkgVidSeqRunPolls(RkgVidIep2SeqSoftRst, RKG_VID_IEP2_SOFT_RST_STEPS, Cb, Ctx, Rec, Fail,
                           RKG_VID_IEP2_RST_POLLS);
}

// CRU 复位：按上面的表执行（只拉住、延时、撤销，页号与分页不动）
static __inline uint32_t
RkgVidIep2SeqCruReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  return RkgVidSeqRun(RkgVidIep2SeqCruRst, RKG_VID_IEP2_CRU_RST_STEPS, Cb, Ctx, Rec, Fail);
}

// ---- 中断开关表与认领判定 --------------------------------------------------------------------------------------------
// 打开中断：先清掉上一次留下的中断（INT_CLR ← 全 1），再打开使能（INT_EN ← 0x33）；关闭只写 INT_EN ← 0。都是写 1 清的
//   类型，不读回。作业另写一次 INT_EN（值与这里相同），两处一致
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:649-664]
static const RKG_VID_SEQ_STEP RkgVidIep2SeqIrqOn[] = {
  /* 1 清中断状态 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_IEP2, 0u, RKG_VID_IEP2_INT_CLR_REG, 0xFFFFFFFFu, 0u, 0u },
  /* 2 打开中断使能 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_IEP2, 0u, RKG_VID_IEP2_INT_EN_REG, RKG_VID_IEP2_INT_EN, 0u, 0u },
};

static const RKG_VID_SEQ_STEP RkgVidIep2SeqIrqOff[] = {
  /* 1 关闭中断使能 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_IEP2, 0u, RKG_VID_IEP2_INT_EN_REG, 0x00000000u, 0u, 0u },
};

#define RKG_VID_IEP2_IRQ_ON_COUNT   2u
#define RKG_VID_IEP2_IRQ_OFF_COUNT  1u

// 中断的认领判定：INT_STS 与 0x33 有交集才认领（bit0 帧完成、bit1 OSD 区超限、bit4 总线错、bit5 超时）。状态原值由
//   单元存下，判定留给引擎按作业描述的掩码做。单元与它的 IOMMU 共用一路中断，两个来源任一认领即认领
static __inline uint32_t
RkgVidIep2Claim (uint32_t IntSts)
{
  return ((IntSts & RKG_VID_IEP2_INT_EN) != 0u) ? 1u : 0u;
}

// 待处理判定：INT_STS 与 0x31 有交集时才置起待处理位（不含 bit1 OSD 区超限——厂商的 iep2_irq 对只置这一位的状态回应
//   IRQ_NONE，它不结束作业）
static __inline uint32_t
RkgVidIep2Pend (uint32_t IntSts)
{
  return ((IntSts & RKG_VID_IEP2_INT_VALID) != 0u) ? 1u : 0u;
}

// ---- 一组 IOMMU 的 Bank ----------------------------------------------------------------------------------------------
// IEP2 的 IOMMU 在窗口内 +0x800，一组 0x40 字节（物理 0xFDBB0800）。iep_mmu 节点没有 rockchip,disable-mmu-reset，
//   打开分页之前发强制复位（命令 6），因此 ForceReset = 1；打开、关闭与切换的表由 RkgVidMmuOnTable 等按 Bank 生成，
//   本文件不另写表
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4904-4915]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-592]
static const uint16_t RkgVidIep2MmuBase[1] = { RKG_VID_IEP2_MMU_BASE };
static const RKG_VID_MMU_BANK RkgVidMmuBankIep2 = { RkgVidIep2MmuBase, RKG_VID_SP_IEP2, 1u, 1u };

// ---- 写前通知的序列名 ------------------------------------------------------------------------------------------------
// 序列名表（RkgVidSeqStepName 按它取，单元描述引用这一张）：上电、下电、CRU 复位与软复位四张表各有一个名字。下电表
//   在上电这一趟里执行时（回退）也叫 iep2-power-off：与本模块其余单元不同，本单元的下电只有关门控一笔，失败时补的
//   就是它，不另起回退的名字
static const RKG_VID_SEQ_NAME RkgVidIep2SeqNames[] = {
  { RkgVidIep2SeqUp,     RKG_VID_IEP2_SEQ_UP_COUNT,     "iep2-power-on",  NULL },
  { RkgVidIep2SeqDown,   RKG_VID_IEP2_SEQ_DOWN_COUNT,   "iep2-power-off", NULL },
  { RkgVidIep2SeqCruRst, RKG_VID_IEP2_CRU_RST_STEPS,    "iep2-cru-reset", NULL },
  { RkgVidIep2SeqSoftRst, RKG_VID_IEP2_SOFT_RST_STEPS,  "iep2-soft-reset", NULL },
};
#define RKG_VID_IEP2_SEQ_NAMES  ((uint32_t)(sizeof(RkgVidIep2SeqNames) / sizeof(RkgVidIep2SeqNames[0])))

// ---- 作业描述 --------------------------------------------------------------------------------------------------------
// 一个作业的第二段（页目录切换不在这张描述里，由引擎的 SwitchDir 先做）：固定三笔 → 60 个配置寄存器（写表条目的偏移就是
//   窗口内的偏移，UserBase 为 0）→ 内存屏障 → 0x000 ← 1。固定三笔照厂商每个作业的写法：0x008 WORK_MODE ← 1（IEP2
//   模式）、0x050 TIMEOUT_CFG ← 0x83FFFFFF（硬件超时一律打开）、0x020 INT_EN ← 0x33。三笔都由内核写，用户写表不能覆盖
//   （共享头 rk3588gpu_wddm.h 的写表里没有这三个偏移）
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:394、:465-466、:626-630]
// 判定：结束位 0x31（帧完成 bit0、总线错 bit4、超时 bit5），完成位 bit0，错误掩码 0x30（总线错与超时），硬件超时位
//   bit5。OSD 区超限 bit1 不在结束位里（厂商的 iep2_irq 对它回应 IRQ_NONE，作业照常结束在 bit0）
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:649-664]
// 启动笔只写 0x000（不带用户位）；用户序号在提交私有数据的末尾（偏移 16408 - 8 = 16400），由结果环按它认作业，不并进
//   任何寄存器。作业后不补软复位（AfterResetIfClear 为 0）：复位只在硬件超时、总线错与页错误时由复位设施做。补写限次
//   取解码的 16（RKG_VID_JOB_DUMP_FIRST_DEC）：写表 65 笔（3 固定 + 60 用户 + 屏障 + 启动，RkgVidJobSteps），约 9 行，
//   16 个失败作业的补写行数与解码相当
#define RKG_VID_IEP2_JOB_FIXED_COUNT  3u
#define RKG_VID_IEP2_JOB_MODE         0x00000001u   // WORK_MODE：bit0 为 1 是 IEP2 模式（本驱动每个作业都写 1）
#define RKG_VID_IEP2_JOB_TIMEOUT      0x83FFFFFFu   // TIMEOUT_CFG：使能位 | 0x3FFFFFF 个周期
#define RKG_VID_IEP2_JOB_INT_EN       0x00000033u   // INT_EN：与上电表的打开值相同，作业里再写一次
#define RKG_VID_IEP2_JOB_END_MASK     0x00000031u   // 结束作业的位：帧完成 bit0、总线错 bit4、超时 bit5
#define RKG_VID_IEP2_JOB_DONE_BIT     0x00000001u   // 完成位：帧完成 bit0
#define RKG_VID_IEP2_JOB_ERR_MASK     0x00000030u   // 错误掩码：总线错 bit4、超时 bit5
#define RKG_VID_IEP2_JOB_TIMEOUT_BIT  0x00000020u   // 硬件超时位：bit5
#define RKG_VID_IEP2_JOB_START_VAL    0x00000001u   // 启动笔：0x000 ← 1

static const RKG_VID_JOB_STEP RkgVidIep2JobFixed[RKG_VID_IEP2_JOB_FIXED_COUNT] = {
  /* 1 WORK_MODE ← 1：IEP2 模式 */
  { RKG_VID_JOB_ST_WRITE, RKG_VID_IEP2_WORK_MODE, RKG_VID_IEP2_JOB_MODE },
  /* 2 TIMEOUT_CFG ← 0x83FFFFFF：硬件超时一律打开，每个作业都会结束 */
  { RKG_VID_JOB_ST_WRITE, RKG_VID_IEP2_TIMEOUT_CFG, RKG_VID_IEP2_JOB_TIMEOUT },
  /* 3 INT_EN ← 0x33：帧完成、OSD 区超限、总线错、超时四位 */
  { RKG_VID_JOB_ST_WRITE, RKG_VID_IEP2_INT_EN_REG, RKG_VID_IEP2_JOB_INT_EN },
};

static const RKG_VID_JOB_DESC RkgVidJobIep2 = {
  RkgVidIep2JobFixed, RKG_VID_IEP2_JOB_FIXED_COUNT, NULL, 0u, 0u,
  RKG_VID_IEP2_FRM_START, RKG_VID_IEP2_JOB_START_VAL,
  RKG_VID_IEP2_JOB_END_MASK, RKG_VID_IEP2_JOB_DONE_BIT, RKG_VID_IEP2_JOB_ERR_MASK, RKG_VID_IEP2_JOB_TIMEOUT_BIT,
  RKG_VID_JOB_DUMP_FIRST_DEC,
  RKG_VID_JOB_NO_USER_START, 0u, 0u,   // 启动笔只写 0x000（不带用户位）；作业后不补软复位
};
