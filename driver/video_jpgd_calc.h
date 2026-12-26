// video_jpgd_calc.h：rkjpegd（JPEG 解码单元）的平台纯逻辑——寄存器组与窗口内偏移、快照、两项判定（能否为 rkjpegd
//   上电、能否访问 rkjpegd）、产品号判定、上电与下电的步骤表、软复位表与经 CRU 复位线的复位表、作业描述、一组 IOMMU
//   的 Bank、写前通知的序列名表。窗口 0xFDB90000 的识别与映射在 video_calc.h 与 device.c；单元描述与硬件入口在
//   video_jpgd_hw.c。寄存器位与写协议的依据见 docs\video\platform\power-clock\platform.md 的 aclk_jpeg_decoder、
//   hclk_jpeg_decoder 两行与 VDPU 的复位位一节，判定项与步骤表见同目录 design.md 的 rkjpegd 一节与
//   docs\video\platform\reset\design.md 的 rkjpegd 一节。
//   只计算、不访问硬件：输入是寄存器快照里的值，输出判定结果与要写的寄存器内容，经 RKG_VID_SEQ_CB 的四个回调执行；
//   test\hosttest_core.c 直接包含本文件做单测（run-core.ps1 只链接固定的几份 .c，所以纯函数一律放头文件）。
// 文档：VID-REG-JPEG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"   // RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB / RKG_VID_CHK / RKG_VID_MMU_BANK：与其余单元共用

// 执行器与判定的 Space 第 10 个取值：rkjpegd 窗口（0xFDB90000，已知视频窗口表 RKG_VID_WIN_JPEGD_*，长 0x500）内的
//   偏移。单元寄存器与它的 IOMMU 在同一窗口（同一组）：PMU 0、CRU 1、vdec0 2、VSI 3、AV1 4、编码核 5、编码 IOMMU 6、
//   vdec1 7、VDPU121 8 之后顺延
#define RKG_VID_SP_JPEGD         9u

// 软复位"记录"步骤的记录号（读 0x004 的 bit0：1 = 单元正在运行，跳过强制软复位有效那一笔）。顺延 video_calc.h 的
//   VDPU 1、RKVDEC0 2，video_av1_calc.h 的 AV1 3，video_vdec1_calc.h 的 VDEC1 4 与 video_venc_calc.h 的两个编码核
//   4、5 之后取 6
#define RKG_VID_REC_JPGD         6u

// PMU 的两个位（RkgVidPdBits 的 PD_VDPU 行：repair bit9、req/ack/idle bit8）。上电判定只看硬件，
//   "能否为 rkjpegd 上电"要求 PD_VDPU 已上电且已撤出空闲
#define RKG_VID_JPGD_VDPU_REPAIR_BIT 0x00000200u   // 0x290 bit9：PD_VDPU 已上电且修复完成
#define RKG_VID_JPGD_VDPU_IDLE_BIT   0x00000100u   // 0x120 bit8：PD_VDPU 的总线空闲位

// CRU 的掩码与写值（offset 已在 video_calc.h 里：CLKSEL_CON(98) 0x488、CLKSEL_CON(99) 0x48C、
//   GATE_CON(44) 0x8B0、GATE_CON(45) 0x8B4、SOFTRST_CON(44) 0xAB0）
//   GATE_CON(44)：bit0 aclk_vdpu_root、bit2 hclk_vdpu_root（公共段）；bit3 aclk_jpeg_decoder_root、
//   bit7 aclk_jpeg_decoder_pre（链接门控，链接 aclk_vdpu_root）——本单元的父时钟
//   GATE_CON(45)：bit2 aclk_jpeg_decoder、bit3 hclk_jpeg_decoder——本单元自己的两个门控
//   SOFTRST_CON(45)：bit2 A_JPEG_DECODER、bit3 H_JPEG_DECODER——本单元的两根复位线；
//   SOFTRST_CON(44) bit7 是 A_JPEG_DECODER_BIU，设备树没有用它，本单元只核它为 0、不拉
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1686-1688、:1702、:2358、:2430]
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:460、:473-474]
//   SOFTRST_CON(45) 的偏移与 video_v121_calc.h 的同名寄存器相同；两个头文件在同一个翻译单元里，这里另取一个名字，
//   避免重定义那个宏
#define RKG_VID_JPGD_RST45       0xAB4u            // SOFTRST_CON(45)：bit2 A_JPEG_DECODER、bit3 H_JPEG_DECODER
#define RKG_VID_JPGD_ROOT_GATES  0x00000005u       // 能否为 rkjpegd 上电：GATE_CON(44) bit0、2 为 0（公共段已打开）
#define RKG_VID_JPGD_SEL99_MUX   0x0000007Fu       // 能否为 rkjpegd 上电：CLKSEL_CON(99) 的 [6:5] 选源与 [4:0] 分频
#define RKG_VID_JPGD_SEL99_VAL   0x00000001u       //   为这个值：GPLL ÷2 = 594 MHz（公共段的表写的值）
#define RKG_VID_JPGD_ACC_GATE44  0x0000008Du       // 能否访问 rkjpegd：GATE_CON(44) bit0、2、3、7 为 0（整条父链）
#define RKG_VID_JPGD_ACC_GATE45  0x0000000Cu       // 能否访问 rkjpegd：GATE_CON(45) bit2、3 为 0
#define RKG_VID_JPGD_ACC_RST44   0x000000F0u       // 能否访问 rkjpegd：SOFTRST_CON(44) bit4～7 为 0（含 BIU 的 bit7）
#define RKG_VID_JPGD_ACC_RST45   0x0000000Cu       // 能否访问 rkjpegd：SOFTRST_CON(45) bit2、3 为 0
#define RKG_VID_JPGD_GATE44_BITS 0x00000088u       // 本单元在 GATE_CON(44) 上的两位：bit3、7
#define RKG_VID_JPGD_GATE45_BITS 0x0000000Cu       // 本单元在 GATE_CON(45) 上的两位：bit2、3
#define RKG_VID_JPGD_GATE44_CLOSE 0x00880088u      // 关闭 bit3、7：写使能 0x0088、数据 0x0088
#define RKG_VID_JPGD_GATE44_OPEN  0x00880000u      // 打开 bit3、7：只写写使能，数据为 0
#define RKG_VID_JPGD_GATE45_CLOSE 0x000C000Cu      // 关闭 bit2、3：写使能 0x000C、数据 0x000C
#define RKG_VID_JPGD_GATE45_OPEN  0x000C0000u      // 打开 bit2、3：只写写使能，数据为 0
#define RKG_VID_JPGD_RST45_BITS   0x0000000Cu      // 本单元的两根复位线：bit2、3
#define RKG_VID_JPGD_RST45_HOLD   0x000C000Cu      // 拉住 bit2、3：写使能 0x000C、数据 0x000C
#define RKG_VID_JPGD_RST45_REL    0x000C0000u      // 撤销 bit2、3：只写写使能，数据为 0

// ---- rkjpegd 窗口内的偏移 ---------------------------------------------------------------------------------------------
// 窗口 0xFDB90000 长 0x500：单元寄存器 0x000～0x0A4（42 个），IOMMU 一组在 +0x480～+0x4BF。设备树给 jpegd 节点的
//   reg 只到 0x400，IOMMU 在它的长度之外，另有一个节点（0xFDB90480）。驱动只直接读写 0x000、0x004、0x008、0x09C 与
//   IOMMU 组；0x004～0x044 的用户段由作业写表写入
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4715-4745]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:43、:62-75]
#define RKG_VID_JPGD_ID          0x000u   // 产品号：[31:16] prod_num、[7:0] 次版本号（0xdb1f0005，开发板实测）；只读
#define RKG_VID_JPGD_INT         0x004u   // 启动、中断使能与状态同一个寄存器
#define RKG_VID_JPGD_SYS         0x008u   // 系统配置：bit17 强制软复位有效（单元空闲时软复位才写得进去）
#define RKG_VID_JPGD_PERF        0x09Cu   // 工作周期数：厂商在中断线程里读（探测读一次）
#define RKG_VID_JPGD_MMU_GROUP   0u       // 一组 IOMMU 的组号
#define RKG_VID_JPGD_MMU_BASE    0x480u   // IOMMU 组基址（窗口内偏移）

// 0x004 的位（厂商 JPGDEC_* 的位义）。bit0 启动、bit5 软复位使能、bit6 原始中断（ISR 按它认领）、bit14 软复位完成；
//   0x008 的 bit17 是强制软复位有效
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:48、:56-57、:62、:65]
#define RKG_VID_JPGD_START       0x00000001u   // 0x004 bit0：启动
#define RKG_VID_JPGD_SOFT_EN     0x00000020u   // 0x004 bit5：软复位使能
#define RKG_VID_JPGD_IRQ_RAW     0x00000040u   // 0x004 bit6：原始中断
#define RKG_VID_JPGD_SOFT_RDY    0x00004000u   // 0x004 bit14：软复位完成
#define RKG_VID_JPGD_FORCE_RST   0x00020000u   // 0x008 bit17：强制软复位有效

// ---- 快照：8 个 32 位寄存器，顺序固定 ---------------------------------------------------------------------------------
// 按设计只用得上两项判定涉及的寄存器：PMU 的 repair 与 idle，CRU 的两个选源、两个门控与两个复位寄存器。结构另立，
//   不复用 VDPU121 的（两者读同一组 8 个寄存器）：两个单元的纯逻辑头互不包含，以后任一方加寄存器不影响另一方。
//   两份快照并进 RKG_VID_USNAP（video.h）。读法用 video_calc.h 的 RkgVidSnapRdTab，读的次序就是表的次序，也是本结构
//   的声明次序
typedef struct _RKG_VID_JPGD_SNAP {
  uint32_t Valid;               // 1 = 已从硬件读出；0 = PMU 或 CRU 没有映射，其余字段无意义
  uint32_t Repair;              // PMU 0x290：bit9 = PD_VDPU 已上电
  uint32_t Idle;                // PMU 0x120：bit8 = PD_VDPU 的总线空闲
  uint32_t Sel98;               // CLKSEL_CON(98)：VDPU 根的选源（快照带上，日志用）
  uint32_t Sel99;               // CLKSEL_CON(99)：aclk_jpeg_decoder_root 的选源与分频
  uint32_t Gate44;              // GATE_CON(44)：两个父时钟门控 bit3、7（与公共段的 bit0、2 同一个寄存器）
  uint32_t Gate45;              // GATE_CON(45)：本单元的两个门控 bit2、3
  uint32_t Rst44;               // SOFTRST_CON(44)：bit4～6 的 BIU 复位线与 bit7 的 A_JPEG_DECODER_BIU
  uint32_t Rst45;               // SOFTRST_CON(45)：A_JPEG_DECODER、H_JPEG_DECODER 两根复位线
} RKG_VID_JPGD_SNAP;

// 快照的寄存器个数（静态断言与探测的平铺按它定）；次序与上面的声明次序一致
#define RKG_VID_JPGD_SNAP_REGS  8u

static const RKG_VID_SNAP_REG RkgVidJpgdSnapRegs[RKG_VID_JPGD_SNAP_REGS] = {
  { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL98 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL99 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE44 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE45 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_RST44 },
  { RKG_VID_SP_CRU, RKG_VID_JPGD_RST45 },
};
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_JPGD_SNAP) == (1u + RKG_VID_JPGD_SNAP_REGS) * sizeof(uint32_t),
                      "RkgVidJpgdSnapRegs lists every register of RKG_VID_JPGD_SNAP in field order");

// ---- "能否为 rkjpegd 上电"与"能否访问 rkjpegd"两项判定 ----------------------------------------------------------------
// 判定项与顺序按 docs\video\platform\power-clock\design.md 的 rkjpegd 一节；结果结构、失败填法与"同一原因只写第一次"
//   的记法复用 video_calc.h 的 RKG_VID_CHK、RkgVidChkFail 与 RkgVidChkLogAgain（Space 用 RKG_VID_SP_PMU 与
//   RKG_VID_SP_CRU，偏移按各自的基址算）。返回 1 = 全部满足；返回 0 = Fail 填第一个不满足的项。
// 能否为 rkjpegd 上电（调用前提：公共段已由 RkgVidVdpuGet 上电。本判定只看硬件，不读引用掩码：掩码是软件状态）：
//   1. 快照有效；2. PD_VDPU 已上电且撤出空闲（0x290 bit9 为 1、0x120 bit8 为 0）；
//   3. GATE_CON(44) bit0、2 为 0（两个 VDPU 根时钟已打开）；4. CLKSEL_CON(99) 的 [6:0] 为 0x01
//   （aclk_jpeg_decoder_root 选 GPLL、分频 ÷2 = 594 MHz；Windows 运行中、公共段没有写过时是 0x60 = SPLL ÷1，超过
//   设备树的 600 MHz，这一项在判定里核）
static __inline uint32_t
RkgVidJpgdCanPowerOn (const RKG_VID_JPGD_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Repair & RKG_VID_JPGD_VDPU_REPAIR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_JPGD_VDPU_IDLE_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate44 & RKG_VID_JPGD_ROOT_GATES) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Sel99 & RKG_VID_JPGD_SEL99_MUX) != RKG_VID_JPGD_SEL99_VAL) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL99, Snap->Sel99);
  }
  return 1u;
}

// 能否访问 rkjpegd（上电表完成之后，读写 rkjpegd 窗口的任何寄存器之前重读快照做本判定，不通过时不读）。
//   核整条父链的位，不只核设备自己的两个门控：父时钟还关着时读窗口会挂住总线。
//   1. 快照有效；2. GATE_CON(44) bit0、2、3、7 为 0（公共段的两根与本单元的两个父时钟都已打开）；
//   3. GATE_CON(45) bit2、3 为 0（本单元的两个门控已打开）；
//   4. SOFTRST_CON(44) bit4～7 为 0（VDPU 总线的三根 BIU 复位线没有拉着；bit7 是 A_JPEG_DECODER_BIU，设备树没有
//   用，只核不拉）；5. SOFTRST_CON(45) bit2、3 为 0（A_JPEG_DECODER、H_JPEG_DECODER 没有拉着）
static __inline uint32_t
RkgVidJpgdCanAccess (const RKG_VID_JPGD_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Gate44 & RKG_VID_JPGD_ACC_GATE44) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Gate45 & RKG_VID_JPGD_ACC_GATE45) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, Snap->Gate45);
  }
  if ((Snap->Rst44 & RKG_VID_JPGD_ACC_RST44) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, Snap->Rst44);
  }
  if ((Snap->Rst45 & RKG_VID_JPGD_ACC_RST45) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_JPGD_RST45, Snap->Rst45);
  }
  return 1u;
}

// 产品号判定：读 0x000 一次交给它，同时核了读写通路与"本驱动支持的硬件版本"这条前提。RK3588 上是 0xdb1f0005
//   （Armbian 下取证）。厂商对产品号不小于 0xdb1f0006 的单元（VPU720、VPU730）另写一笔中断清除掩码、作业后的软复位
//   条件也不同，本驱动不为它们上电，因此按 (Id >> 16) == 0xDB1F 且 Id < 0xDB1F0006 收：同族、次版本号更低的单元
//   也收。读到 0xFFFFFFFF（总线不应答）或 0（窗口没有映射）自然拒收
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:30-31、:408-416、:601-606]
static __inline uint32_t
RkgVidJpgdIdOk (uint32_t Id)
{
  return ((Id >> 16) == 0x0000DB1Fu && Id < 0xDB1F0006u) ? 1u : 0u;
}

// ---- 上电、下电与失败回退 --------------------------------------------------------------------------------------------
// 表按 docs\video\platform\power-clock\design.md 的 rkjpegd 一节逐值生成，执行器 RkgVidSeqRun 原样复用
//   （video_seq_calc.h）。每笔写都是整字直写，写使能只覆盖本单元的四位；bit0、2 与选源 CLKSEL_CON(99) 属公共段，本表不写。
//   不写 PMU、不发空闲请求：jpegd 节点带 rockchip,skip-pmu-idle-request，对 PD_VDPU 发空闲请求会停下 vdec0、vdec1、
//   AV1 与 VDPU121
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4727]
//   调用前提：公共段已上电、"能否为 rkjpegd 上电"判定通过。
// 上电表（5 个子步）：先关后开。起点状态不确定时（例如上一次加载异常退出）先回到已知状态，关一个本来就关的门控
//   没有副作用。父时钟（GATE_CON(44) bit3、7）先于子时钟（GATE_CON(45) bit2）打开，所以每个寄存器各写一笔、
//   先 GATE_CON(44) 后 GATE_CON(45)；先关的两笔与下电表同一次序：子时钟先关、父时钟后关
static const RKG_VID_SEQ_STEP RkgVidJpgdSeqUp[] = {
  /* 1 关闭本单元的两个门控：读回 bit2、3 为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, RKG_VID_JPGD_GATE45_CLOSE, RKG_VID_JPGD_GATE45_BITS,
    RKG_VID_JPGD_GATE45_BITS, 0u },
  /* 2 关闭本单元在 GATE_CON(44) 上的两个父时钟：读回 bit3、7 为 1 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, RKG_VID_JPGD_GATE44_CLOSE, RKG_VID_JPGD_GATE44_BITS,
    RKG_VID_JPGD_GATE44_BITS, 0u },
  /* 3 打开两个父时钟：读回 bit3、7 为 0 */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, RKG_VID_JPGD_GATE44_OPEN, RKG_VID_JPGD_GATE44_BITS,
    0u, 0u },
  /* 4 打开本单元的两个门控：读回 bit2、3 为 0 */
  { 4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, RKG_VID_JPGD_GATE45_OPEN, RKG_VID_JPGD_GATE45_BITS,
    0u, 0u },
  /* 5 撤销 A_JPEG_DECODER、H_JPEG_DECODER 的复位：读回 bit2、3 为 0 */
  { 5, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_JPGD_RST45, RKG_VID_JPGD_RST45_REL, RKG_VID_JPGD_RST45_BITS,
    0u, 0u },
};

// 下电表（2 个子步）：只关本单元的四位，读回全为 1。不写复位线、不写 PMU；关闭分页在表之前由链调用，公共段在表
//   之后由链放。本单元的时钟（GATE_CON(45) bit2、3）先关、父时钟（GATE_CON(44) bit3、7）后关，与上电的次序相反；
//   与时钟框架关时钟的次序相同（先关本时钟、再递归关父时钟）
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/clk/clk.c:1122-1147]
static const RKG_VID_SEQ_STEP RkgVidJpgdSeqDown[] = {
  /* 1 关闭本单元的两个门控：读回 bit2、3 为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, RKG_VID_JPGD_GATE45_CLOSE, RKG_VID_JPGD_GATE45_BITS,
    RKG_VID_JPGD_GATE45_BITS, 0u },
  /* 2 关闭本单元在 GATE_CON(44) 上的两个父时钟：读回 bit3、7 为 1 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE44, RKG_VID_JPGD_GATE44_CLOSE, RKG_VID_JPGD_GATE44_BITS,
    RKG_VID_JPGD_GATE44_BITS, 0u },
};

#define RKG_VID_JPGD_SEQ_UP_COUNT   ((uint32_t)(sizeof(RkgVidJpgdSeqUp) / sizeof(RkgVidJpgdSeqUp[0])))     // 5 个子步
#define RKG_VID_JPGD_SEQ_DOWN_COUNT ((uint32_t)(sizeof(RkgVidJpgdSeqDown) / sizeof(RkgVidJpgdSeqDown[0]))) // 2 个子步

// 上电（含失败与回退）：先跑上电表；失败时执行下电表——上电表只开门控与撤销复位线，还没有访问者，关门控即可回到
//   起点。回退也失败时返回 BROKEN，调用者把状态记为"失效"；调用前提同上
static __inline uint32_t
RkgVidJpgdSeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  uint32_t Rec[RKG_VID_REC_JPGD + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_JPGD] = 0u;
  if (RkgVidSeqRun(RkgVidJpgdSeqUp, RKG_VID_JPGD_SEQ_UP_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  if (RkgVidSeqRun(RkgVidJpgdSeqDown, RKG_VID_JPGD_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 下电：任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidJpgdSeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_JPGD + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_JPGD] = 0u;
  if (RkgVidSeqRun(RkgVidJpgdSeqDown, RKG_VID_JPGD_SEQ_DOWN_COUNT, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// ---- 复位表 ----------------------------------------------------------------------------------------------------------
// 两张表按 docs\video\platform\reset\design.md 的 rkjpegd 一节逐值生成，执行器 RkgVidSeqRun 原样复用。调用前提：
//   "能否访问 rkjpegd"判定已通过；复位之后的关闭分页、强制复位与重新打开分页由复位入口接在表后。
// 软复位的步骤表（5 个子步），写序与厂商 jpgdec_soft_reset 相同：
//   1. 读 0x004 的 bit0 记下来（RKG_VID_REC_JPGD）：1 = 单元正在运行，这一次不写强制软复位有效位；
//   2. 记录为 0（单元空闲）时写 0x008 ← bit17（整字写，厂商的同一笔）；
//   3. 读改写 0x004：写"读到的值 | bit5"（厂商 mpp_write(status | JPGDEC_SOFT_REST_EN)），不读回核对；
//   4. 等 0x004 的 bit14 置起；
//   5. 0x004 ← 0（厂商 jpgdec_reset 的最后一笔，不论软复位成败都写）。
//   第 3 笔是读改写：读到的状态位一并写回，与厂商相同
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:281-302、:692-716]
// 轮询上限另取 100（每 1 µs 读一次，约 100 µs），不用执行器缺省的 RKG_VID_SEQ_POLLS（10 ms）：这张表在作业完成后由
//   DPC 执行，运行在 DISPATCH 级，失败时忙等 10 ms 太长。厂商只等 10 µs。
#define RKG_VID_JPGD_RST_POLLS     100u
#define RKG_VID_JPGD_SOFT_RST_STEPS 5u

static const RKG_VID_SEQ_STEP RkgVidJpgdSeqSoftRst[RKG_VID_JPGD_SOFT_RST_STEPS] = {
  /* 1 读 0x004 的 bit0：1 = 单元正在运行 */
  { 1, RKG_VID_SEQ_REC, RKG_VID_SP_JPEGD, RKG_VID_REC_JPGD, RKG_VID_JPGD_INT, 0u, RKG_VID_JPGD_START, 0u, 0u },
  /* 2 单元空闲时置强制软复位有效：0x008 ← bit17 */
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_JPEGD, RKG_VID_REC_JPGD, RKG_VID_JPGD_SYS, RKG_VID_JPGD_FORCE_RST, 0u, 0u, 0u },
  /* 3 置软复位使能：0x004 ← 读到的值 | bit5 */
  { 3, RKG_VID_SEQ_WROR, RKG_VID_SP_JPEGD, 0u, RKG_VID_JPGD_INT, RKG_VID_JPGD_SOFT_EN, 0u, 0u, 0u },
  /* 4 等软复位完成：0x004 的 bit14 为 1，上限 RKG_VID_JPGD_RST_POLLS 次 */
  { 4, RKG_VID_SEQ_POLL, RKG_VID_SP_JPEGD, 0u, RKG_VID_JPGD_INT, RKG_VID_JPGD_SOFT_RDY, RKG_VID_JPGD_SOFT_RDY, 0u, 0u },
  /* 5 清 0x004：停在"启动与使能全清"的状态（成功路径的一笔；失败时由入口补写同一笔） */
  { 5, RKG_VID_SEQ_WRITE, RKG_VID_SP_JPEGD, 0u, RKG_VID_JPGD_INT, 0x00000000u, 0u, 0u, 0u },
};

// 软复位：按上面的表执行，轮询上限 RKG_VID_JPGD_RST_POLLS。返回 1 = 完成，0 = 停在失败步（Fail 填步号、偏移、
//   期望值、最后读数与轮询次数）。失败时补写一笔 0x004 ← 0：表的第 5 步没有执行，单元会停在"软复位使能仍然有效"
//   的状态，此后读 0x004 的 bit0 得不到"空闲"；补写的这一笔不走步骤表，Fail 保持失败那一步的记录。厂商在软复位
//   失败时同样清 0x004 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:699-713]。
//   作业后的软复位（DPC，执行器上下文置 Quiet）与单元的完整复位（工作项）共用它，两条路径都要收尾
static __inline uint32_t
RkgVidJpgdSeqSoftReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_JPGD + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_JPGD] = 0u;
  if (RkgVidSeqRunPolls(RkgVidJpgdSeqSoftRst, RKG_VID_JPGD_SOFT_RST_STEPS, Cb, Ctx, Rec, Fail,
                        RKG_VID_JPGD_RST_POLLS) != 0u) {
    return 1u;
  }
  Cb->Wr(Ctx, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, 0u);
  return 0u;
}

// CRU 复位的步骤表（4 个子步：拉住、延时 5 µs、撤销、清 0x004）。写使能只覆盖 bit2、3，不写 A_JPEG_DECODER_BIU
//   （SOFTRST_CON(44) bit7，设备树没有用），也不写同一寄存器里的其余位；整字直写，不读改写。厂商在软复位失败时拉住
//   rst_a、rst_h，延时 5 µs 再撤销，注释写明不能省，否则复位之后 IOMMU 不工作；最后不论成败都写 0x004 ← 0
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:699-713]
#define RKG_VID_JPGD_CRU_RST_STEPS  4u

static const RKG_VID_SEQ_STEP RkgVidJpgdSeqCruRst[RKG_VID_JPGD_CRU_RST_STEPS] = {
  /* 1 拉住 A_JPEG_DECODER、H_JPEG_DECODER：读回 bit2、3 为 1 */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_JPGD_RST45, RKG_VID_JPGD_RST45_HOLD, RKG_VID_JPGD_RST45_BITS,
    RKG_VID_JPGD_RST45_BITS, 0u },
  /* 2 延时 5 µs */
  { 2, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u, 0u },
  /* 3 撤销两根复位线（只写写使能）：读回 bit2、3 为 0 */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_JPGD_RST45, RKG_VID_JPGD_RST45_REL, RKG_VID_JPGD_RST45_BITS,
    0u, 0u },
  /* 4 清 0x004：与软复位表同一收尾 */
  { 4, RKG_VID_SEQ_WRITE, RKG_VID_SP_JPEGD, 0u, RKG_VID_JPGD_INT, 0x00000000u, 0u, 0u, 0u },
};

// CRU 复位：返回 1 = 完成；0 = 停在失败步。失败时补一笔撤销：第 1 步的拉住已经写出（读回没通过说明写进去的值
//   不对）、第 3 步的撤销没有读回通过，两种情况都可能把复位线留在拉着的状态——照 vdec1、编码核与 AV1 的同一做法
//   再写一次撤销，不留单元在复位保持。撤销这一笔不经执行器的步骤循环，直接走写回调
static __inline uint32_t
RkgVidJpgdSeqCruReset (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  uint32_t Rec[RKG_VID_REC_JPGD + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_JPGD] = 0u;
  if (RkgVidSeqRun(RkgVidJpgdSeqCruRst, RKG_VID_JPGD_CRU_RST_STEPS, Cb, Ctx, Rec, Fail) != 0u) {
    return 1u;
  }
  if (Fail->Step == 1u || Fail->Step == 3u) {   // 复位线拉住过：先撤销一次，SOFTRST_CON(45) 的 bit2、3 回到 0
    Cb->Wr(Ctx, RKG_VID_SP_CRU, RKG_VID_JPGD_RST45, RKG_VID_JPGD_RST45_REL);
  }
  return 0u;
}

// ---- 作业描述 --------------------------------------------------------------------------------------------------------
// 单元 5（rkjpegd）的启动笔序：固定 1 笔（0x004 ← 0，清上一次作业留下的启动与状态位）→ 17 条用户
//   条目（可写段 0x004～0x044，窗口前缀 0）→ 内存屏障 → 启动笔。启动寄存器 0x004 同时带启动位，它的用户条目生成为跳过
//   笔，值并进启动笔：(用户值 & 0x0001009E) | 0x0D，照厂商 jpgdec 的 run 最后写 reg[en] | START。允许位是 bit1～4、7、16，
//   不放行 bit0（启动）与 bit5（软复位使能）；0x0D = bit0 启动 + bit2、bit3。
//   结束作业的位是就绪位 bit9 与错误位 bit10～13 之并，错误掩码只有 bit10～13；bit14 是软复位完成，不参与结束判定——
//   作业完成而它为 0 时正是要补一次软复位（AfterResetIfClear）。bit6 是原始中断（ISR 按它认领），也不参与判定
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:408-416]
#define RKG_VID_JPGD_JOB_FIXED        1u
#define RKG_VID_JPGD_JOB_DONE_BIT     0x00000200u   // 0x004 bit9：作业完成
#define RKG_VID_JPGD_JOB_ERR_MASK     0x00003C00u   // 0x004 bit10～13：四种错误
#define RKG_VID_JPGD_JOB_TIMEOUT_BIT  0x00001000u   // 0x004 bit12：硬件超时
#define RKG_VID_JPGD_JOB_END_MASK     (RKG_VID_JPGD_JOB_DONE_BIT | RKG_VID_JPGD_JOB_ERR_MASK)
#define RKG_VID_JPGD_JOB_START_VAL    0x0000000Du   // 启动笔强制 bit0 启动、bit2、bit3
#define RKG_VID_JPGD_JOB_START_MASK   0x0001009Eu   // 用户值里可以并进启动笔的位：bit1～4、7、16
#define RKG_VID_JPGD_AFTER_RST_BIT    0x00004000u   // 0x004 bit14：soft_rest_rdy，为 0 时作业后补一次软复位
// 失败作业补写写表的限次：一张写表 20 笔（17 条用户条目加固定笔、屏障与启动笔），22 行以内，与解码两个引擎同一限次
#define RKG_VID_JPGD_JOB_DUMP_FIRST   RKG_VID_JOB_DUMP_FIRST_DEC

static const RKG_VID_JOB_STEP RkgVidJobJpgdFixed[RKG_VID_JPGD_JOB_FIXED] = {
  /* 1 清 0x004：上一次作业留下的启动、状态与软复位位一并清掉 */
  { RKG_VID_JOB_ST_WRITE, RKG_VID_JPGD_INT, 0x00000000u },
};

static const RKG_VID_JOB_DESC RkgVidJobJpgd = {
  RkgVidJobJpgdFixed, RKG_VID_JPGD_JOB_FIXED, NULL, 0u, 0u,
  RKG_VID_JPGD_INT, RKG_VID_JPGD_JOB_START_VAL,
  RKG_VID_JPGD_JOB_END_MASK, RKG_VID_JPGD_JOB_DONE_BIT, RKG_VID_JPGD_JOB_ERR_MASK, RKG_VID_JPGD_JOB_TIMEOUT_BIT,
  RKG_VID_JPGD_JOB_DUMP_FIRST,
  RKG_VID_JPGD_INT, RKG_VID_JPGD_JOB_START_MASK, RKG_VID_JPGD_AFTER_RST_BIT,
};

// ---- 一组 IOMMU 的 Bank ----------------------------------------------------------------------------------------------
// rkjpegd 的 IOMMU 在窗口内 +0x480，一组 0x40 字节（物理 0xFDB90480）。节点没有 rockchip,disable-mmu-reset，打开
//   分页之前发强制复位（命令 6），因此 ForceReset = 1；打开、关闭与切换的表由 RkgVidMmuOnTable 等按 Bank 生成，
//   本文件不另写表。软复位表只写 0x004、0x008，不碰这一组，因此作业后的软复位不重开分页
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-592]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4735-4745]
static const uint16_t RkgVidJpgdMmuBase[1] = { RKG_VID_JPGD_MMU_BASE };
static const RKG_VID_MMU_BANK RkgVidMmuBankJpgd = { RkgVidJpgdMmuBase, RKG_VID_SP_JPEGD, 1u, 1u };

// 写前通知的序列名（RkgVidSeqStepName 按它取，单元描述引用这一张）：上电失败后的回退来自下电表，上电这一趟里
//   改称 jpgd-rollback；其余步骤表（上电、下电、软复位、CRU 复位）用上下文的序列名
static const RKG_VID_SEQ_NAME RkgVidJpgdSeqNames[] = {
  { RkgVidJpgdSeqDown, RKG_VID_JPGD_SEQ_DOWN_COUNT, NULL, "jpgd-rollback" },
};
#define RKG_VID_JPGD_SEQ_NAMES ((uint32_t)(sizeof(RkgVidJpgdSeqNames) / sizeof(RkgVidJpgdSeqNames[0])))
