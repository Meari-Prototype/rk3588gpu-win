// video_jpege_calc.h：VEPU121（四核 JPEG 编码）的平台纯逻辑——按核号的常量表、寄存器组与窗口内偏移、快照、
//   两项判定（能否为核 n 上电、能否访问核 n）、每核的上电与下电步骤表、读写通路的核对表、每核的 CRU 复位表、
//   每核一组 IOMMU 的 Bank、中断认领判定、探测的收尾计划、写前通知的序列名表、四核共用的两份作业描述与
//   结果环一项的换算。窗口 0xFDBA0000 长 0x10000 的识别与映射在
//   video_calc.h 与 device.c；单元描述与硬件入口在 video_jpege_hw.c。寄存器位与写协议的依据见
//   docs\video\platform\power-clock\platform.md 的 aclk_jpeg_encoder0～3、hclk_jpeg_encoder0～3 两行与
//   VDPU 的复位位一节，判定项与步骤表见同目录 design.md 的 VEPU121 一节与
//   docs\video\platform\reset\design.md 的 VEPU121 四核一节。
//   只计算、不访问硬件：输入是寄存器快照里的值，输出判定结果与要写的寄存器内容，经 RKG_VID_SEQ_CB 的四个回调执行；
//   test\hosttest_core.c 直接包含本文件做单测（run-core.ps1 只链接固定的几份 .c，所以纯函数一律放头文件）。
//   四个核的步骤表由同一个宏按核生成，四核的差别只在 RkgVidJpeCore 这张表里；本文件的代码不按核号分支。
// 文档：VID-PLAT-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"   // RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB / RKG_VID_CHK / RKG_VID_MMU_BANK：与其余单元共用

// 执行器与判定的寄存器组取值：核 n 的寄存器组是 RKG_VID_SP_JPEGE0 + n，偏移是核 n 窗口（0xFDBA0000 + n × 0x4000）
//   内的偏移。PMU 0、CRU 1、vdec0 2、VSI 3、AV1 4、编码核 5、编码 IOMMU 6、vdec1 7、VDPU121 8、rkjpegd 9 之后顺延
#define RKG_VID_SP_JPEGE0        10u
#define RKG_VID_SP_JPEGE1        11u
#define RKG_VID_SP_JPEGE2        12u
#define RKG_VID_SP_JPEGE3        13u

// 核数。四个核各是一个电源单元、各有一条链与一组 IOMMU，按核号的表按它定长
#define RKG_VID_JPEGE_CORES      4u

// PMU 的两个位（RkgVidPdBits 的 PD_VDPU 行：repair bit9、req/ack/idle bit8）。上电判定只看硬件，
//   "能否为核 n 上电"要求 PD_VDPU 已上电且已撤出空闲
#define RKG_VID_JPEGE_VDPU_REPAIR_BIT 0x00000200u   // 0x290 bit9：PD_VDPU 已上电且修复完成
#define RKG_VID_JPEGE_VDPU_IDLE_BIT   0x00000100u   // 0x120 bit8：PD_VDPU 的总线空闲位

// CRU 的掩码与写值（offset 已在 video_calc.h 里：CLKSEL_CON(98) 0x488、GATE_CON(44) 0x8B0、GATE_CON(45) 0x8B4、
//   SOFTRST_CON(44) 0xAB0、SOFTRST_CON(45) 0xAB4）
//   GATE_CON(44)：bit10、12、14 是核 0～2 的 aclk_jpeg_encoder0～2，bit11、13、15 是它们各自的
//   hclk_jpeg_encoder0～2；GATE_CON(45)：bit0、1 是核 3 的 aclk_jpeg_encoder3 与 hclk_jpeg_encoder3
//   SOFTRST_CON(44)：bit10～15 是核 0～2 的 A_JPEG_ENCODER0～2 与 H_JPEG_ENCODER0～2；
//   SOFTRST_CON(45)：bit0、1 是核 3 的 A_JPEG_ENCODER3 与 H_JPEG_ENCODER3
//   四个 aclk_jpeg_encoder 的父时钟是 aclk_vdpu_low_pre（GATE_CON(44) bit5，低速段），四个 hclk_jpeg_encoder 的
//   父时钟是 hclk_vdpu_root（GATE_CON(44) bit2，公共段）：两段门控不归本单元，本文件的上下电表不写
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1694-1701、:2350-2357]
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:463-472]
#define RKG_VID_JPEGE_RST45      0xAB4u             // SOFTRST_CON(45)：核 3 的两根复位线（同名寄存器的宏名另取，
                                                    //   避免与 video_v121_calc.h 的 RKG_VID_CRU_RST45 重定义）
#define RKG_VID_JPEGE_ROOT_GATES 0x00000005u        // 能否为核 n 上电：GATE_CON(44) bit0、2 为 0（公共段已打开）
#define RKG_VID_JPEGE_SEL98_MUX  0x00000780u        // 能否为核 n 上电：CLKSEL_CON(98) [8:7] 与 [10:9] 的选源都为 0
                                                    //   （[8:7] = clk_400m_src 396 MHz、[10:9] = clk_200m_src 198 MHz）
#define RKG_VID_JPEGE_BIU_RSTS   0x00000070u        // 能否访问核 n：SOFTRST_CON(44) bit4～6 的 BIU 复位线；
                                                    //   没有人写这三根，只核为 0

// ---- 核窗口内的偏移 -------------------------------------------------------------------------------------------------
// 每个核的寄存器组在窗口内 +0x000～+0x2DC（184 个），IOMMU 组在 +0x800（一组 0x40 字节），清缓存寄存器在 +0xC10。
//   驱动直接读写的是这五个与 IOMMU 一组，其余 184 个由作业写表写入；0xC10 的含义没有查到，只在探测里读一次，
//   作业里的清缓存笔归引擎
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:36-79、:410-418]
#define RKG_VID_JPEGE_STRM_LEN   0x0D4u   // 码流长度：作业完成后读
#define RKG_VID_JPEGE_AXI_CTRL   0x0D8u   // AXI 总线控制：缓冲满收尾清 0（照主线 rockchip_vpu2_vepu_irq）
#define RKG_VID_JPEGE_ENC_EN     0x19Cu   // 启动与格式：[5:4] 是格式码，JPEG 编码为 2
#define RKG_VID_JPEGE_MB_CTRL    0x1A0u   // MB_CTRL：作业完成后读
#define RKG_VID_JPEGE_INT        0x1B4u   // 中断与状态：bit0 原始中断，bit9 清除，控制位由作业写表限定
#define RKG_VID_JPEGE_CLR_CACHE  0xC10u   // 清缓存寄存器；在寄存器组之外、IOMMU 之后
#define RKG_VID_JPEGE_MMU_GROUP  0u       // 一组 IOMMU 的组号
#define RKG_VID_JPEGE_MMU_BASE   0x800u   // IOMMU 组基址（窗口内偏移）

// 0x1B4 的两位：ISR 按 bit0 认领（与厂商 vepu_irq 的 VEPU2_INT_RAW 同一含义），CRU 复位的最后一笔写
//   bit9（VEPU2_INT_CLEAR）清上一次作业留下的状态
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:36-79、:410-418、:859-883]
#define RKG_VID_JPEGE_INT_RAW    0x00000001u
#define RKG_VID_JPEGE_INT_CLEAR  0x00000200u

// ---- 快照：8 个字，四核共用一份，顺序固定 ---------------------------------------------------------------------------
// 五个 CRU 寄存器（一个选源、两个门控与两个复位）与两个 PMU 位对四核相同，按核不同的只是判定的掩码。
//   结构另立，不复用 VDPU121 或 rkjpegd 的（三个单元的纯逻辑头互不包含，以后任一方加寄存器不影响另一方）。
//   快照并进 RKG_VID_USNAP（video.h）。读法用 video_calc.h 的 RkgVidSnapRdTab，读的次序就是表的次序，也是本结构
//   的声明次序
typedef struct _RKG_VID_JPE_SNAP {
  uint32_t Valid;               // 1 = 已从硬件读出；0 = PMU 或 CRU 没有映射，其余字段无意义
  uint32_t Repair;              // PMU 0x290：bit9 = PD_VDPU 已上电
  uint32_t Idle;                // PMU 0x120：bit8 = PD_VDPU 的总线空闲
  uint32_t Sel98;               // CLKSEL_CON(98)：VDPU 根与低速段的选源（快照带上，日志用）
  uint32_t Gate44;              // GATE_CON(44)：公共段的 bit0、2，低速段的 bit1、5 与三核的六位
  uint32_t Gate45;              // GATE_CON(45)：核 3 的 bit0、1（与 rkjpegd、IEP2 的位同一个寄存器）
  uint32_t Rst44;               // SOFTRST_CON(44)：bit4～6 的 BIU 复位线与核 0～2 的六根
  uint32_t Rst45;               // SOFTRST_CON(45)：核 3 的两根复位线
} RKG_VID_JPE_SNAP;

// 快照的寄存器个数（静态断言按它定）；次序与上面的声明次序一致。七个寄存器加开头的 Valid 一共 8 个字
#define RKG_VID_JPEGE_SNAP_REGS  7u

static const RKG_VID_SNAP_REG RkgVidJpeSnapRegs[RKG_VID_JPEGE_SNAP_REGS] = {
  { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL98 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE44 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE45 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_RST44 },
  { RKG_VID_SP_CRU, RKG_VID_JPEGE_RST45 },
};
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_JPE_SNAP) == (1u + RKG_VID_JPEGE_SNAP_REGS) * sizeof(uint32_t),
                      "RkgVidJpeSnapRegs lists every register of RKG_VID_JPE_SNAP in field order");

// ---- 按核号的常量表 -------------------------------------------------------------------------------------------------
// 一项写一个核的差别：寄存器组、本核的门控与复位寄存器及其掩码、"能否访问"要核的整条父链掩码、两路中断索引、
//   日志单元名（单元描述的 Tag）与四张步骤表、一组 IOMMU 的 Bank。
//   GateReg/GateMask、RstReg/RstMask 是上下电表与 CRU 复位表写的位置；AccGate44/AccGate45/AccRst44/AccRst45 是
//   "能否访问"核 n 时该寄存器的掩码：核 0～2 的父链在 GATE_CON(44) 上，核 3 在 GATE_CON(45) 上，另一个寄存器
//   的掩码为 0（不做这项判定）。四核的掩码两两不相交，与公共段、低速段、VDPU121、rkjpegd 的位也不相交。
//   Irq/IrqMmu 与 video.h 的 RKG_VID_IRQ_JPEGE0～3、RKG_VID_IRQ_JPEGE0_MMU～3_MMU 相同（本头不包含 video.h，
//   按下标 16 + 2n、17 + 2n 写）
typedef struct _RKG_VID_JPEGE_CORE {
  uint32_t Space;         // RKG_VID_SP_JPEGE0～3：本核窗口内的偏移
  uint32_t GateReg;       // 本核门控寄存器的 CRU 偏移：核 0～2 是 GATE_CON(44)，核 3 是 GATE_CON(45)
  uint32_t GateMask;      // 本核在 GateReg 上的两位
  uint32_t RstReg;        // 本核复位线寄存器的 CRU 偏移：核 0～2 是 SOFTRST_CON(44)，核 3 是 SOFTRST_CON(45)
  uint32_t RstMask;       // 本核在 RstReg 上的两根复位线（与 GateMask 同位）
  uint32_t AccGate44;     // 能否访问：GATE_CON(44) 上与核 n 有关的位（公共段、低速段与本核的门控）
  uint32_t AccGate45;     // 能否访问：GATE_CON(45) 上与核 n 有关的位（只核 3 有）
  uint32_t AccRst44;      // 能否访问：SOFTRST_CON(44) 上与核 n 有关的位（BIU 三根与本核的复位线）
  uint32_t AccRst45;      // 能否访问：SOFTRST_CON(45) 上与核 n 有关的位（只核 3 有）
  uint32_t Irq;           // 本核的视频中断索引
  uint32_t IrqMmu;        // 本核 IOMMU 的中断索引
  const char *Tag;        // 日志行首 "video: " 之后的单元名
  const RKG_VID_SEQ_STEP *SeqUp;      // 本核的上电表
  uint32_t SeqUpCount;
  const RKG_VID_SEQ_STEP *SeqDown;    // 本核的下电表
  uint32_t SeqDownCount;
  const RKG_VID_SEQ_STEP *SeqGuard;   // 本核的通路核对表
  uint32_t SeqGuardCount;
  const RKG_VID_SEQ_STEP *SeqCruRst;  // 本核的 CRU 复位表
  uint32_t SeqCruRstCount;
  const RKG_VID_MMU_BANK *Bank;       // 本核的一组 IOMMU
} RKG_VID_JPEGE_CORE;

// 四张步骤表的子步数（四核相同）
#define RKG_VID_JPEGE_SEQ_UP_STEPS      3u
#define RKG_VID_JPEGE_SEQ_DOWN_STEPS    1u
#define RKG_VID_JPEGE_GUARD_STEPS       1u
#define RKG_VID_JPEGE_CRU_RST_STEPS     6u

// 四核的步骤表由同一个宏按核生成。参数是核号、寄存器组、门控与复位的寄存器偏移与掩码；四份表只有这些值不同。
//   上电表（3 步）先关后开：起点状态不确定时（例如上一次加载异常退出）先回到已知状态，关一个本来就关的门控
//   没有副作用。下电表（1 步）只关本核的门控，不写复位线、不写 PMU；关闭分页在表之前由链调用，低速段与公共段
//   在表之后由链放。通路核对表读 0x1B4，读数为全 1 表示单元不可访问（总线不应答或窗口没有映射），VEPU2 没有
//   可读的产品号。CRU 复位表 6 步照厂商 vepu_reset：先写启动寄存器 0、延时 5 µs、拉住两根复位线、延时 5 µs、
//   放开、最后写 0x1B4 的清除位；写使能只覆盖本核的两位
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:859-883]
#define RKG_VID_JPEGE_DEF_SEQ(N, SP, GREG, GMASK, RREG, RMASK)                                             \
static const RKG_VID_SEQ_STEP RkgVidJpe##N##SeqUp[] = {                                                    \
  /* 1 关闭本核的两个门控：读回这两位为 1 */                                                               \
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, GREG, (((GMASK) << 16) | (GMASK)), (GMASK), (GMASK), 0u },   \
  /* 2 打开本核的两个门控：读回这两位为 0 */                                                               \
  { 2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, GREG, ((GMASK) << 16), (GMASK), 0u, 0u },                    \
  /* 3 撤销本核的两根复位线（只写写使能）：读回这两位为 0 */                                               \
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RREG, ((RMASK) << 16), (RMASK), 0u, 0u },                    \
};                                                                                                         \
static const RKG_VID_SEQ_STEP RkgVidJpe##N##SeqDown[] = {                                                  \
  /* 1 关闭本核的两个门控：读回这两位为 1 */                                                               \
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, GREG, (((GMASK) << 16) | (GMASK)), (GMASK), (GMASK), 0u },   \
};                                                                                                         \
static const RKG_VID_SEQ_STEP RkgVidJpe##N##SeqGuard[] = {                                                 \
  /* 1 读中断状态：读数为全 1 时失败 */                                                                    \
  { 1, RKG_VID_SEQ_RDNEQ, SP, 0u, RKG_VID_JPEGE_INT, 0xFFFFFFFFu, 0u, 0xFFFFFFFFu, 0u },                   \
};                                                                                                         \
static const RKG_VID_SEQ_STEP RkgVidJpe##N##SeqCruRst[] = {                                                \
  /* 1 停住编码与格式寄存器：整字写 0，不读回 */                                                           \
  { 1, RKG_VID_SEQ_WRITE, SP, 0u, RKG_VID_JPEGE_ENC_EN, 0x00000000u, 0u, 0u, 0u },                         \
  /* 2 延时 5 µs */                                                                                        \
  { 2, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u, 0u },                                        \
  /* 3 拉住本核的两根复位线：读回这两位为 1 */                                                             \
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RREG, (((RMASK) << 16) | (RMASK)), (RMASK), (RMASK), 0u },   \
  /* 4 延时 5 µs */                                                                                        \
  { 4, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 5u, 0u, 0u, 0u },                                        \
  /* 5 撤销两根复位线（只写写使能）：读回这两位为 0 */                                                     \
  { 5, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RREG, ((RMASK) << 16), (RMASK), 0u, 0u },                    \
  /* 6 清中断状态：写清除位，不读回 */                                                                     \
  { 6, RKG_VID_SEQ_WRITE, SP, 0u, RKG_VID_JPEGE_INT, RKG_VID_JPEGE_INT_CLEAR, 0u, 0u, 0u },               \
};

RKG_VID_JPEGE_DEF_SEQ(0, RKG_VID_SP_JPEGE0, RKG_VID_CRU_GATE44, 0x00000C00u, RKG_VID_CRU_RST44, 0x00000C00u)
RKG_VID_JPEGE_DEF_SEQ(1, RKG_VID_SP_JPEGE1, RKG_VID_CRU_GATE44, 0x00003000u, RKG_VID_CRU_RST44, 0x00003000u)
RKG_VID_JPEGE_DEF_SEQ(2, RKG_VID_SP_JPEGE2, RKG_VID_CRU_GATE44, 0x0000C000u, RKG_VID_CRU_RST44, 0x0000C000u)
RKG_VID_JPEGE_DEF_SEQ(3, RKG_VID_SP_JPEGE3, RKG_VID_CRU_GATE45, 0x00000003u, RKG_VID_JPEGE_RST45, 0x00000003u)

// ---- 每核一组 IOMMU 的 Bank ------------------------------------------------------------------------------------------
// 四核的 IOMMU 各在窗口内 +0x800，一组 0x40 字节；四个核的 IOMMU 节点都没有 rockchip,disable-mmu-reset，打开
//   分页之前发强制复位（命令 6），因此四份 Bank 都 ForceReset = 1。打开、关闭与切换页目录的表由
//   RkgVidMmuOnTable 等按 Bank 生成，本文件不另写表
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-592]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4747-4881]
static const uint16_t RkgVidJpeMmuBase[1] = { RKG_VID_JPEGE_MMU_BASE };
static const RKG_VID_MMU_BANK RkgVidMmuBankJpe0 = { RkgVidJpeMmuBase, RKG_VID_SP_JPEGE0, 1u, 1u };
static const RKG_VID_MMU_BANK RkgVidMmuBankJpe1 = { RkgVidJpeMmuBase, RKG_VID_SP_JPEGE1, 1u, 1u };
static const RKG_VID_MMU_BANK RkgVidMmuBankJpe2 = { RkgVidJpeMmuBase, RKG_VID_SP_JPEGE2, 1u, 1u };
static const RKG_VID_MMU_BANK RkgVidMmuBankJpe3 = { RkgVidJpeMmuBase, RKG_VID_SP_JPEGE3, 1u, 1u };

// 按核号的表。父链掩码：核 0 0x0C27、核 1 0x3027、核 2 0xC027、核 3 0x0027（GATE_CON(44)），核 3 的
//   GATE_CON(45) 另加 0x0003；复位两侧同形（0x0C70、0x3070、0xC070、0x0070 与 0x0003）
static const RKG_VID_JPEGE_CORE RkgVidJpeCore[RKG_VID_JPEGE_CORES] = {
  /* 核 0：寄存器组 10，GATE_CON(44) bit10、11，SOFTRST_CON(44) bit10、11，中断 16、17 */
  { RKG_VID_SP_JPEGE0, RKG_VID_CRU_GATE44, 0x00000C00u, RKG_VID_CRU_RST44, 0x00000C00u,
    0x00000C27u, 0x00000000u, (RKG_VID_JPEGE_BIU_RSTS | 0x00000C00u), 0x00000000u, 16u, 17u, "jpe0 ",
    RkgVidJpe0SeqUp, RKG_VID_JPEGE_SEQ_UP_STEPS, RkgVidJpe0SeqDown, RKG_VID_JPEGE_SEQ_DOWN_STEPS,
    RkgVidJpe0SeqGuard, RKG_VID_JPEGE_GUARD_STEPS, RkgVidJpe0SeqCruRst, RKG_VID_JPEGE_CRU_RST_STEPS,
    &RkgVidMmuBankJpe0 },
  /* 核 1：寄存器组 11，GATE_CON(44) bit12、13，SOFTRST_CON(44) bit12、13，中断 18、19 */
  { RKG_VID_SP_JPEGE1, RKG_VID_CRU_GATE44, 0x00003000u, RKG_VID_CRU_RST44, 0x00003000u,
    0x00003027u, 0x00000000u, (RKG_VID_JPEGE_BIU_RSTS | 0x00003000u), 0x00000000u, 18u, 19u, "jpe1 ",
    RkgVidJpe1SeqUp, RKG_VID_JPEGE_SEQ_UP_STEPS, RkgVidJpe1SeqDown, RKG_VID_JPEGE_SEQ_DOWN_STEPS,
    RkgVidJpe1SeqGuard, RKG_VID_JPEGE_GUARD_STEPS, RkgVidJpe1SeqCruRst, RKG_VID_JPEGE_CRU_RST_STEPS,
    &RkgVidMmuBankJpe1 },
  /* 核 2：寄存器组 12，GATE_CON(44) bit14、15，SOFTRST_CON(44) bit14、15，中断 20、21 */
  { RKG_VID_SP_JPEGE2, RKG_VID_CRU_GATE44, 0x0000C000u, RKG_VID_CRU_RST44, 0x0000C000u,
    0x0000C027u, 0x00000000u, (RKG_VID_JPEGE_BIU_RSTS | 0x0000C000u), 0x00000000u, 20u, 21u, "jpe2 ",
    RkgVidJpe2SeqUp, RKG_VID_JPEGE_SEQ_UP_STEPS, RkgVidJpe2SeqDown, RKG_VID_JPEGE_SEQ_DOWN_STEPS,
    RkgVidJpe2SeqGuard, RKG_VID_JPEGE_GUARD_STEPS, RkgVidJpe2SeqCruRst, RKG_VID_JPEGE_CRU_RST_STEPS,
    &RkgVidMmuBankJpe2 },
  /* 核 3：寄存器组 13，GATE_CON(45)、SOFTRST_CON(45) 的 bit0、1，中断 22、23 */
  { RKG_VID_SP_JPEGE3, RKG_VID_CRU_GATE45, 0x00000003u, RKG_VID_JPEGE_RST45, 0x00000003u,
    0x00000027u, 0x00000003u, RKG_VID_JPEGE_BIU_RSTS, 0x00000003u, 22u, 23u, "jpe3 ",
    RkgVidJpe3SeqUp, RKG_VID_JPEGE_SEQ_UP_STEPS, RkgVidJpe3SeqDown, RKG_VID_JPEGE_SEQ_DOWN_STEPS,
    RkgVidJpe3SeqGuard, RKG_VID_JPEGE_GUARD_STEPS, RkgVidJpe3SeqCruRst, RKG_VID_JPEGE_CRU_RST_STEPS,
    &RkgVidMmuBankJpe3 },
};

// ---- "能否为核 n 上电"与"能否访问核 n"两项判定 ----------------------------------------------------------------------
// 判定项与顺序按 docs\video\platform\power-clock\design.md 的 VEPU121 一节；结果结构、失败填法与"同一原因只写
//   第一次"的记法复用 video_calc.h 的 RKG_VID_CHK、RkgVidChkFail 与 RkgVidChkLogAgain（Space 用 RKG_VID_SP_PMU
//   与 RKG_VID_SP_CRU，偏移按各自的基址算）。返回 1 = 全部满足；返回 0 = Fail 填第一个不满足的项。
// 能否为核 n 上电（四核相同；调用前提：公共段已由 RkgVidVdpuGet 上电，低速段还没取——取低速段的写要求公共段
//   已上电、CLKSEL_CON(98)[8:7] 已选 400M 源，正是本判定第 3、4 项核的内容。本判定只看硬件，不读引用掩码）：
//   1. 快照有效；2. PD_VDPU 已上电且撤出空闲（0x290 bit9 为 1、0x120 bit8 为 0）；
//   3. GATE_CON(44) bit0、2 为 0（两个 VDPU 根时钟已打开）；4. CLKSEL_CON(98) 的 [8:7] 与 [10:9] 为 0
//   （低速段与 hclk_vdpu_root 的选源都是本驱动写的那一档）
static __inline uint32_t
RkgVidJpeCanPowerOn (const RKG_VID_JPE_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Repair & RKG_VID_JPEGE_VDPU_REPAIR_BIT) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_JPEGE_VDPU_IDLE_BIT) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate44 & RKG_VID_JPEGE_ROOT_GATES) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Sel98 & RKG_VID_JPEGE_SEL98_MUX) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL98, Snap->Sel98);
  }
  return 1u;
}

// 能否访问核 n（上电表完成、低速段取到之后，读写核 n 窗口的任何寄存器之前重读快照做本判定，不通过时不读）。
//   核整条父链的位，不只核本机的两个门控：父时钟还关着时读窗口会挂住总线。Core 取 0～3。
//   1. 快照有效；2. GATE_CON(44) 与本核的父链掩码（公共段 bit0、2，低速段 bit1、5 与本核在 bit10～15 的两位）
//   为 0；3. GATE_CON(45) 与本核的掩码为 0（只核 3 有 bit0、1）；
//   4. SOFTRST_CON(44) 的 bit4～6 与核 0～2 的两根复位线为 0；5. SOFTRST_CON(45) 的核 3 两根复位线为 0
static __inline uint32_t
RkgVidJpeCanAccess (const RKG_VID_JPE_SNAP *Snap, uint32_t Core, RKG_VID_CHK *Fail)
{
  const RKG_VID_JPEGE_CORE *C = &RkgVidJpeCore[Core];

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Gate44 & C->AccGate44) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Gate45 & C->AccGate45) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, Snap->Gate45);
  }
  if ((Snap->Rst44 & C->AccRst44) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, Snap->Rst44);
  }
  if ((Snap->Rst45 & C->AccRst45) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_JPEGE_RST45, Snap->Rst45);
  }
  return 1u;
}

// ---- 上电、下电、通路核对与 CRU 复位 ---------------------------------------------------------------------------------
// 四张表按 docs\video\platform\power-clock\design.md 的 VEPU121 一节与 docs\video\platform\reset\design.md 的
//   VEPU121 四核一节逐值生成，执行器 RkgVidSeqRun 原样复用（video_seq_calc.h）。序列的执行函数按核号取表，不分支。
// 上电（含失败与回退）：先跑本核的上电表；失败时执行本核的下电表（只有关门控一笔）——第 1～3 步失败时都还没有
//   访问者，关门控即可回到起点。回退也失败时返回 BROKEN，调用者把状态记为"失效"；调用前提同上
static __inline uint32_t
RkgVidJpeSeqPowerOn (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail,
                     RKG_VID_SEQ_FAIL *Roll)
{
  const RKG_VID_JPEGE_CORE *C = &RkgVidJpeCore[Core];
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(C->SeqUp, C->SeqUpCount, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  if (RkgVidSeqRun(C->SeqDown, C->SeqDownCount, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 下电：任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidJpeSeqPowerOff (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  const RKG_VID_JPEGE_CORE *C = &RkgVidJpeCore[Core];
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(C->SeqDown, C->SeqDownCount, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 通路核对表：读一次 0x1B4，读数为全 1 时失败。返回 1 = 通过，0 = 停在失败步。上电链与复位入口共用
static __inline uint32_t
RkgVidJpeSeqGuard (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  const RKG_VID_JPEGE_CORE *C = &RkgVidJpeCore[Core];
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  return RkgVidSeqRun(C->SeqGuard, C->SeqGuardCount, Cb, Ctx, Rec, Fail);
}

// CRU 复位表：返回 1 = 完成，0 = 停在失败步。调用前提："能否访问核 n"判定已通过；复位之后的关闭分页、强制复位
//   与重新打开分页由复位入口接在表后。失败时补一笔撤销：第 3 步的拉住已经写出（读回没通过说明写进去的值不对）、
//   第 5 步的撤销没有读回通过，两种情况都可能把本核的两根复位线留在拉着的状态——照 vdec1、编码核与 AV1 的同一
//   做法再按第 5 步的写值撤销一次，不留核在复位保持。撤销这一笔不经执行器的步骤循环，直接走写回调
static __inline uint32_t
RkgVidJpeSeqCruReset (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  const RKG_VID_JPEGE_CORE *C = &RkgVidJpeCore[Core];
  uint32_t Rec[RKG_VID_REC_COUNT + 1u];

  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(C->SeqCruRst, C->SeqCruRstCount, Cb, Ctx, Rec, Fail) != 0u) {
    return 1u;
  }
  if (Fail->Step == 3u || Fail->Step == 5u) {   // 复位线拉住过：先撤销一次，本核的两位回到 0
    Cb->Wr(Ctx, RKG_VID_SP_CRU, C->RstReg, C->RstMask << 16);
  }
  return 0u;
}

// ISR 的认领判定：0x1B4 的 bit0 为 1 才认领（厂商 vepu_irq 只按 VEPU2_INT_RAW 认领）。状态原值（含控制位）由
//   调用者原样存下，判定留给引擎按作业描述的掩码做。返回 1 = 认领
static __inline uint32_t
RkgVidJpeIrqClaimed (uint32_t Status)
{
  return (Status & RKG_VID_JPEGE_INT_RAW) != 0u;
}

// ---- 探测的收尾计划 -------------------------------------------------------------------------------------------------
// 单元 7 的探测（video_jpege_hw.c 的 vidJpeProbeBody）成功与在任何一步失败都按同一张计划收尾：已上电而还没有下电的
//   核按核号从大到小各执行自己的下电表，然后放低速段，最后放公共段（公共段的掩码清到 0 时它的下电表给 PD_VDPU
//   断电）。这就是成功路径的下电次序（本核的时钟先关、父时钟后关）。收尾不因某个动作失败而停下：核标为"失效"
//   只决定它以后能否再上电，不能让 PD_VDPU 留在上电状态——PD_VDPU 留着电时，此后 PD_VDPU 下各单元的公共段取用都被
//   "能否上电"第 3 项拒绝，直到开发板重启。
#define RKG_VID_JPE_RC_CORE_OFF  1u   // 执行核 Core 的下电表
#define RKG_VID_JPE_RC_LOW_PUT   2u   // 放低速段（掩码由非 0 变 0 时执行低速段的下电表）
#define RKG_VID_JPE_RC_VDPU_PUT  3u   // 放公共段（掩码清到 0 时执行公共段的下电表）
#define RKG_VID_JPE_RC_MAX       (RKG_VID_JPEGE_CORES + 2u)

typedef struct _RKG_VID_JPE_RC {
  uint32_t Act;    // RKG_VID_JPE_RC_*
  uint32_t Core;   // RKG_VID_JPE_RC_CORE_OFF 的核号；其余两种为 0
} RKG_VID_JPE_RC;

// 按探测此刻持有的东西排出收尾动作。PowMask：已上电、还没有下电的核（bit n = 核 n，只看低 4 位）；LowHeld、
//   VdpuHeld：低速段与公共段的引用是否在手（1 = 在手）。返回动作数（不超过 RKG_VID_JPE_RC_MAX），Out 按执行次序填
static __inline uint32_t
RkgVidJpeReclaimPlan (uint32_t PowMask, uint32_t LowHeld, uint32_t VdpuHeld, RKG_VID_JPE_RC *Out)
{
  uint32_t N = 0u;
  uint32_t I;

  for (I = RKG_VID_JPEGE_CORES; I > 0u; I--) {
    if ((PowMask & (1u << (I - 1u))) != 0u) {
      Out[N].Act = RKG_VID_JPE_RC_CORE_OFF;
      Out[N].Core = I - 1u;
      N++;
    }
  }
  if (LowHeld != 0u) {
    Out[N].Act = RKG_VID_JPE_RC_LOW_PUT;
    Out[N].Core = 0u;
    N++;
  }
  if (VdpuHeld != 0u) {
    Out[N].Act = RKG_VID_JPE_RC_VDPU_PUT;
    Out[N].Core = 0u;
    N++;
  }
  return N;
}

// 写前通知的序列名（RkgVidSeqStepName 按它取，单元描述引用这一张）：上电失败后的回退来自本核的下电表，上电这一趟
//   里改称 jpe<n>-rollback；其余步骤表（上电、下电、通路核对、CRU 复位）用上下文的序列名，名字里带核号
static const RKG_VID_SEQ_NAME RkgVidJpeSeqNames[] = {
  { RkgVidJpe0SeqDown, RKG_VID_JPEGE_SEQ_DOWN_STEPS, NULL, "jpe0-rollback" },
  { RkgVidJpe1SeqDown, RKG_VID_JPEGE_SEQ_DOWN_STEPS, NULL, "jpe1-rollback" },
  { RkgVidJpe2SeqDown, RKG_VID_JPEGE_SEQ_DOWN_STEPS, NULL, "jpe2-rollback" },
  { RkgVidJpe3SeqDown, RKG_VID_JPEGE_SEQ_DOWN_STEPS, NULL, "jpe3-rollback" },
};
#define RKG_VID_JPEGE_SEQ_NAMES  ((uint32_t)(sizeof(RkgVidJpeSeqNames) / sizeof(RkgVidJpeSeqNames[0])))

// ---- 作业描述（两份，四核共用） ----------------------------------------------------------------------------------------
// VEPU121 一帧的启动笔序：先清缓存（0xC10 ← 1，开关为 0 时没有这一笔，因此两份
//   描述而不是一份加条件笔，照 VDPU121 的做法），再写 0x19C ← 0x00000020 切到 JPEG 编码模式
//   （[5:4] = 2；用户条目 0x19C 的 [5:4] 已由校验保证是 2，这里写常数把模式固定下来），
//   然后是按用户条目、内存屏障与启动笔。寄存器号是核
//   窗口内的偏移，窗口前缀 UserBase = 0（单元寄存器从窗口 +0x000 起）。启动寄存器 0x19C 同时带启动位：它的用户条目
//   生成为跳过笔，启动笔写 (用户值 & 0x1FF1FFF0) | 1。0x1FF1FFF0 = 宏块高 [28:20] | 宏块宽 [16:8] | 帧类型 [7:6] |
//   格式 [5:4]（StartUserMask 的规则：用户只给定义过的位）；EntryCheck 保证宏块宽高非 0，启动笔照它写出。
//   四核同一份描述：作业表的偏移是核窗口内的偏移，四核相同，换核的基址由引擎描述的窗口回调给（每核 +0x4000）。
//   每作业不复位：厂商只在错误后复位（vepu_isr 置 reset_request），本驱动由失败与超时的按引擎复位路径做。
//   页目录切换与清 TLB 在作业表之前由 RkgVidMmuSwitchRun 做（现有模型，所有单元相同），不在描述里。
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:36-79、:357-397]
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_jpeg_enc.c:154-156]
#define RKG_VID_JPEGE_JOB_FIXED_CLR    2u            // 固定笔：0xC10 ← 1、0x19C ← 0x20
#define RKG_VID_JPEGE_JOB_FIXED_NOCLR  1u            // 上面第二笔（没有清缓存那一笔）
#define RKG_VID_JPEGE_JOB_CLR_CACHE    0x00000001u   // 清缓存的写值
#define RKG_VID_JPEGE_JOB_FMT_JPEG     0x00000020u   // 0x19C 的格式位：[5:4] = 2（JPEG 编码），其余位写 0

// 0x1B4 的判定位（厂商 mpp_vepu2.c 的 VEPU2_INT_*）：bit1 帧完成、bit2 片完成（分段编码的非末段以 RST
//   结束时开片完成中断，两位均视为完成）、bit3 熔丝（厂商不处理，判定不看）、bit4 总线错、bit5 缓冲满、bit6 硬件
//   超时；bit0 是原始中断（ISR 按它认领，判定不看），bit9 是清除位（复位表的最后一笔写它）。
//   当输出达到 0x0D4 容量上限时，硬件置起 bit5（缓冲满）并在上限处停止写入，不属于总线错或死锁。主线在中断中清源与
//   AXI_CTRL 并结束作业交回用户态，仅在看门狗超时才复位单元；若在 WDDM 异步提交模型下将纯缓冲满判为引擎错误并排异步
//   CRU 复位（CRU 复位会清空本核 IOMMU 分页，只能在 PASSIVE 线程重开），紧随其后提交的扩容重编作业会因引擎处于复位待
//   处理而被挂为不执行。因此将 bit5 归入 RKG_VID_JPEGE_JOB_DONE_BIT 而不归入 RKG_VID_JPEGE_JOB_ERR_MASK：无总线错、
//   硬件超时与页错误时按带状态的完成回写 0x1B4 原值与 0x0D4 长度（在 VidJobLock 内先锁存 0x0D4 与 0x1A0，再同步将本
//   核 0x19C、0x0D8 清 0 并写 0x1B4 清除位，不拉 CRU 复位线、不排异步复位），由用户态库按 Status 的 bit5 识别缓冲满。
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:405-421]
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:489-496]
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_drv.c:97-129]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:442-485]
#define RKG_VID_JPEGE_JOB_BUF_FULL_BIT 0x00000020u   // bit5：输出缓冲满，按带状态的完成回写结果环，不复位引擎
#define RKG_VID_JPEGE_JOB_DONE_BIT     (0x00000006u | RKG_VID_JPEGE_JOB_BUF_FULL_BIT)   // bit1 | bit2 | bit5
#define RKG_VID_JPEGE_JOB_ERR_MASK     0x00000050u   // bit4 总线错 | bit6 硬件超时
#define RKG_VID_JPEGE_JOB_TIMEOUT_BIT  0x00000040u   // bit6：硬件超时，日志单列
#define RKG_VID_JPEGE_JOB_END_MASK     (RKG_VID_JPEGE_JOB_DONE_BIT | RKG_VID_JPEGE_JOB_ERR_MASK)

// 启动笔：启动寄存器 0x19C 的用户条目跳过，启动笔写 (用户值 & 0x1FF1FFF0) | 1
#define RKG_VID_JPEGE_JOB_START_USER_REG   RKG_VID_JPEGE_ENC_EN
#define RKG_VID_JPEGE_JOB_START_USER_MASK  0x1FF1FFF0u
#define RKG_VID_JPEGE_JOB_START_OFF        RKG_VID_JPEGE_ENC_EN
#define RKG_VID_JPEGE_JOB_START_VAL        0x00000001u

static const RKG_VID_JOB_STEP RkgVidJobJpegeFixedClr[RKG_VID_JPEGE_JOB_FIXED_CLR] = {
  { RKG_VID_JOB_ST_WRITE, RKG_VID_JPEGE_CLR_CACHE, RKG_VID_JPEGE_JOB_CLR_CACHE },
  { RKG_VID_JOB_ST_WRITE, RKG_VID_JPEGE_ENC_EN, RKG_VID_JPEGE_JOB_FMT_JPEG },
};

static const RKG_VID_JOB_STEP RkgVidJobJpegeFixedNoClr[RKG_VID_JPEGE_JOB_FIXED_NOCLR] = {
  { RKG_VID_JOB_ST_WRITE, RKG_VID_JPEGE_ENC_EN, RKG_VID_JPEGE_JOB_FMT_JPEG },
};

// 两份描述仅固定段不同（写清缓存 188 笔，不写 187 笔；184 条用户条目含 0x19C 一条跳过笔）。判定仅看 ISR 存下的
//   0x1B4 读数与一组 IOMMU 的故障位：0x1403、0x11405、0x11407、0x1421、0x1423 完成（ErrMask 内无错误位时判完成，纯缓
//   冲满回写结果环且不复位引擎），0x1441、0x1443、0x1461 硬件超时，0x1411、0x1431 失败，0x1409、0x1401（仅有 bit0 或
//   bit3）不结束，等待软件超时。作业后不补软复位（AfterResetIfClear = 0）。补写限次取解码的 16：一张写表 188 笔约 16
//   行，16 个失败作业的补写行数与解码相当。写清缓存的那份由开关 VideoJpegeClrCache 选中（缺省写，= 0 时用 NoClr）
static const RKG_VID_JOB_DESC RkgVidJobJpege = {
  RkgVidJobJpegeFixedClr, RKG_VID_JPEGE_JOB_FIXED_CLR, NULL, 0u, 0u,
  RKG_VID_JPEGE_JOB_START_OFF, RKG_VID_JPEGE_JOB_START_VAL,
  RKG_VID_JPEGE_JOB_END_MASK, RKG_VID_JPEGE_JOB_DONE_BIT, RKG_VID_JPEGE_JOB_ERR_MASK, RKG_VID_JPEGE_JOB_TIMEOUT_BIT,
  RKG_VID_JOB_DUMP_FIRST_DEC,
  RKG_VID_JPEGE_JOB_START_USER_REG, RKG_VID_JPEGE_JOB_START_USER_MASK, 0u,   // 作业后不补软复位
};

static const RKG_VID_JOB_DESC RkgVidJobJpegeNoClr = {
  RkgVidJobJpegeFixedNoClr, RKG_VID_JPEGE_JOB_FIXED_NOCLR, NULL, 0u, 0u,
  RKG_VID_JPEGE_JOB_START_OFF, RKG_VID_JPEGE_JOB_START_VAL,
  RKG_VID_JPEGE_JOB_END_MASK, RKG_VID_JPEGE_JOB_DONE_BIT, RKG_VID_JPEGE_JOB_ERR_MASK, RKG_VID_JPEGE_JOB_TIMEOUT_BIT,
  RKG_VID_JOB_DUMP_FIRST_DEC,
  RKG_VID_JPEGE_JOB_START_USER_REG, RKG_VID_JPEGE_JOB_START_USER_MASK, 0u,
};

// ---- 结果换算 --------------------------------------------------------------------------------------------------------
// 单元 6 的一项结果（rkgpu_video_enc_result 的单元 6 语义）：入参是判定结果、是否读到了寄存器、ISR 存下的
//   0x1B4 原值（ISR 已写 0x1B4 ← 0 清源，再读只会读到 0，因此用 ISR 的存根；DPC 取走前一直有效，没有时为 NULL）、
//   读到的 0x0D4（码流位数）与 0x1A0（诊断）。Status = 0x1B4、BsBytes = 0x0D4 >> 3（硬件按 64 位访问计数，照 MPP 与
//   主线除以 8；除以 8 放内核，库与探针不必知道硬件单位）、BsPtr = 0x0D4、EncState = 0x1A0；BsHigh、SseLow、QpSum、
//   BusStatus、Slices 恒为 0（VEPU121 没有对应的读数），版本 3 追加的八个分块计数同样恒为 0（它不统计编码单元）。
//   没读到时（核已不在运行、窗口没有映射）寄存器各字段全 0、ReadOk = 0，判定照填：用户态等的是这个用户序号，
//   缺项会让它等到超时，所以环里留一项 ReadOk = 0 而不跳过。
//   Size、Version、Fence、Verdict 与 UserSeq 的填法照编码核 0 的 RkgpuVencResultFill；UserSeq = 0，写进环时由
//   RkgpuVencResultRingPut 填。只填这一项：读寄存器在本核的硬件文件（接入之后），与编码核 0 的读、填分工相同。
//   [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:870-884]
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_jpeg_enc.c:189-197]
static __inline void
RkgVidJpeResultFill (rkgpu_video_enc_result *Out, uint32_t Fence, uint32_t Verdict, uint32_t ReadOk,
                     const uint32_t *IsrStatus, uint32_t StrmLen, uint32_t MbCtrl)
{
  Out->Size = (uint32_t)sizeof(*Out);
  Out->Version = RKGPU_VIDEO_ENC_RESULT_VERSION;
  Out->Fence = Fence;
  Out->Verdict = Verdict;
  if ((ReadOk != 0u) && (IsrStatus != NULL)) {
    Out->Status    = *IsrStatus;
    Out->BsBytes   = StrmLen >> 3;
    Out->BsPtr     = StrmLen;
    Out->EncState  = MbCtrl;
    Out->BsHigh    = 0u;
    Out->SseLow    = 0u;
    Out->QpSum     = 0u;
    Out->BusStatus = 0u;
    Out->Slices    = 0u;
    Out->ReadOk    = 1u;
  } else {
    Out->Status    = 0u;
    Out->BsBytes   = 0u;
    Out->BsHigh    = 0u;
    Out->SseLow    = 0u;
    Out->QpSum     = 0u;
    Out->EncState  = 0u;
    Out->BsPtr     = 0u;
    Out->BusStatus = 0u;
    Out->Slices    = 0u;
    Out->ReadOk    = 0u;
  }
  Out->PnumP64 = 0u;
  Out->PnumP32 = 0u;
  Out->PnumP16 = 0u;
  Out->PnumP8  = 0u;
  Out->PnumI32 = 0u;
  Out->PnumI16 = 0u;
  Out->PnumI8  = 0u;
  Out->PnumI4  = 0u;
  Out->UserSeq = 0u;
}
