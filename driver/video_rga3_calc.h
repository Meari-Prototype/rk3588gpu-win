// video_rga3_calc.h：RGA3（二维加速，两个核）的平台纯逻辑——按核号的常量表、寄存器组与窗口内偏移、快照、每核两项判定
//   （能否为核 n 上电、能否访问核 n）、五张上下电步骤表（核 0 的上电与下电、核 1 的完整上电、固件已上电与下电）与回退、
//   两张 CRU 复位表、两张中断开关表与认领判定、通路核对、每核一组 IOMMU 的 Bank、写前通知的序列名表。窗口
//   0xFDB60000（核 0）、0xFDB70000（核 1）的识别与映射在 video_calc.h 与 device.c；单元描述与硬件入口在
//   video_rga3_hw.c。寄存器位与写协议的依据见 docs\video\platform\power-clock\platform.md 的
//   RGA3 的时钟、RGA3 的复位位两节与 PMU 的第二组，判定项与步骤表见同目录 design.md 的 RGA3 一节与
//   docs\video\platform\reset\design.md 的 RGA3 两核一节，IOMMU 一组见 docs\video\iommu\rk-iommu\design.md 的
//   RGA3 两核的 IOMMU 组窗口一节。
//   只计算、不访问硬件：输入是寄存器快照里的值，输出判定结果与要写的寄存器内容，经 RKG_VID_SEQ_CB 的四个回调执行；
//   test\hosttest_core.c 直接包含本文件做单测（run-core.ps1 只链接固定的几份 .c，所以纯函数一律放头文件）。
//   两核的差别（寄存器组、门控与复位的寄存器与掩码、选源寄存器与写值、电源域、是否经 PD_VDPU 公共段、中断索引、日志
//   单元名、各项判定的函数、各张步骤表的地址）全部在 RkgVidRga3Core 这张表里；本文件的执行函数不按核号分支。
// 文档：VID-PLAT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "video_calc.h"   // RKG_VID_SEQ_STEP / RKG_VID_SEQ_CB / RKG_VID_CHK / RKG_VID_MMU_BANK：与其余单元共用

// ---- 寄存器组 ----------------------------------------------------------------------------------------------------------
// 执行器与判定的寄存器组取值：核 n 的寄存器组是 RKG_VID_SP_RGA3_0 + n，偏移是核 n 窗口（0xFDB60000 + n × 0x10000）内的
//   偏移。PMU 0、CRU 1、vdec0 2、VSI 3、AV1 4、编码核 5、编码 IOMMU 6、vdec1 7、VDPU121 8、rkjpegd 9、VEPU121 的四个核
//   10～13 之后顺延；单元寄存器与它内部 +0xF00 的 IOMMU 用同一组
#define RKG_VID_SP_RGA3_0        14u
#define RKG_VID_SP_RGA3_1        15u

// 核数。两个核各是一个电源单元、各有一条链与一组 IOMMU，按核号的表按它定长
#define RKG_VID_RGA3_CORES       2u

// ---- 窗口内的寄存器偏移 ----------------------------------------------------------------------------------------------
// 本文件只读系统段里的版本号，写中断开关的两笔；命令段 0x100～0x1BC 由作业经写表写入，本文件不写。
//   每个核的窗口 0x1000，IOMMU 一组在 +0xF00（一组 0x100 字节）
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h]
#define RKG_VID_RGA3_SYS_CTRL    0x000u   // 系统控制（作业描述用）
#define RKG_VID_RGA3_CMD_CTRL    0x004u
#define RKG_VID_RGA3_CMD_ADDR    0x008u
#define RKG_VID_RGA3_VERSION     0x018u   // 版本号：通路核对读一次，[31:20] 为 3.0 版
#define RKG_VID_RGA3_INT_EN      0x020u   // 中断使能：写 RKG_VID_RGA3_INT_ALL 打开，写 0 关闭
#define RKG_VID_RGA3_INT_RAW     0x024u   // 原始中断状态：ISR 按它认领，状态原值由单元存下
#define RKG_VID_RGA3_INT_MSK     0x028u
#define RKG_VID_RGA3_INT_CLR     0x02Cu   // 中断清除：写 1 清
#define RKG_VID_RGA3_RO_SRST     0x030u   // 软复位的完成状态：[5:0] ro_srst_done（复位入口的软复位按它判完成）
#define RKG_VID_RGA3_STATUS0     0x034u
#define RKG_VID_RGA3_CMD_STATE   0x040u
#define RKG_VID_RGA3_MMU_BASE    0xF00u   // 本核 IOMMU 一组的组基址（窗口内偏移）
#define RKG_VID_RGA3_MMU_GROUP   0u       // 一组的组号

// 中断位：帧完成 bit0、命令行完成 bit3、错误一组 bit1、2、5～11、14～21、24～29；bit1 同时是这一组的 IOMMU 中断
//   （单元与 IOMMU 共用一路中断，ISR 先查 IOMMU 一组再查 INT_RAW）。INT_EN、INT_CLR 都写这一组位，认领也按它
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h]
#define RKG_VID_RGA3_INT_ALL     0x3F3FCEEFu
#define RKG_VID_RGA3_INT_MMU     0x00000002u

// 通路核对：版本号的 [31:20] 为 0x300（3.0 版，Armbian 打印的 3.0.76831 按 "%x.%01x.%05x" 换算成 0x30076831）。
//   [31:20] 不是 0x300 时拒绝；全 1 与 0 自然不收
#define RKG_VID_RGA3_ID_MASK     0xFFF00000u
#define RKG_VID_RGA3_ID_VAL      0x30000000u

// ---- PMU 的第二组与位 ------------------------------------------------------------------------------------------------
// PD_RGA30 在 PMU 第一组：pwr 0x14C bit11、repair 0x290 bit10、内存 0x1F0/0x1F8 bit19，没有总线空闲握手。
//   PD_RGA31 在第二组：pwr 0x150 bit0、mem_pwr 0x1A4 bit0、repair 0x290 bit15、内存 0x1F0/0x1F8 bit24、
//   req/ack/idle 0x10C/0x118/0x120 bit12
//   [参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1350-1354、:1555-1568]
#define RKG_VID_PMU_PWR1         0x150u   // 第二组的 pwr（PD_RGA31 用），位号与第一组独立
#define RKG_VID_PMU_MEMPWR1      0x1A4u   // 第二组的 mem_pwr（PD_RGA31 用）

#define RKG_VID_RGA3_VDPU_REPAIR 0x00000200u   // 0x290 bit9：PD_VDPU 已上电且修复完成
#define RKG_VID_RGA3_VDPU_IDLE   0x00000100u   // 0x120 bit8：PD_VDPU 的总线空闲位
#define RKG_VID_RGA3_PD30_PWR    0x00000800u   // 0x14C bit11：PD_RGA30 的断电请求，写 1 断电
#define RKG_VID_RGA3_PD30_REPAIR 0x00000400u   // 0x290 bit10：PD_RGA30 已上电且修复完成
#define RKG_VID_RGA3_PD31_PWR    0x00000001u   // 0x150 bit0：PD_RGA31 的断电请求，写 1 断电
#define RKG_VID_RGA3_PD31_REPAIR 0x00008000u   // 0x290 bit15：PD_RGA31 已上电且修复完成
#define RKG_VID_RGA3_PD31_IDLE   0x00001000u   // 0x118/0x120 bit12：PD_RGA31 的空闲应答与空闲状态
#define RKG_VID_RGA3_MEM30       0x00080000u   // 0x1F0/0x1F8 bit19：PD_RGA30 的内存电源链与内存状态
#define RKG_VID_RGA3_MEM31       0x01000000u   // 0x1F0/0x1F8 bit24：PD_RGA31 的同一对位

// ---- CRU 的寄存器偏移 ------------------------------------------------------------------------------------------------
// CRU 地址公式同 video_calc.h（CLKSEL_CON(n) = 0x300 + 4n、GATE_CON(n) = 0x800 + 4n、SOFTRST_CON(n) = 0xA00 + 4n）。
//   video_calc.h 已有的 CLKSEL_CON(98) 0x488、GATE_CON(44) 0x8B0、GATE_CON(45) 0x8B4、SOFTRST_CON(44) 0xAB0 与
//   video_v121_calc.h 的 SOFTRST_CON(45) 0xAB4 直接用，不另起名；本文件只补 RGA3 独有的四个寄存器
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1601-1613、:1711-1717]
#define RKG_VID_CRU_SEL100       0x490u   // clk_rga3_0_core：选源 [15:13]、分频 [12:8]；[7:0] 属 RGA2，不碰
#define RKG_VID_CRU_SEL174       0x5B8u   // aclk_rga3_root、hclk_rga3_root 与 clk_rga3_1_core 的选源与分频
#define RKG_VID_CRU_GATE76       0x930u   // 核 1 的五个门控：bit0、1 两个 root，bit4 hclk_rga3_1，bit5 aclk_rga3_1，bit6 core
#define RKG_VID_CRU_RST76        0xB30u   // 核 1 的三根复位线 bit4～6 与 BIU 的两根 bit2、3
// SOFTRST_CON(45) 0xAB4 与 video_v121_calc.h 的 RKG_VID_CRU_RST45 同名同值。那一份头文件与本文件都有单独包含的
//   场合（主机单测按单元逐个包含），这里只在未定义时补上，避免重定义，也不另起名
#ifndef RKG_VID_CRU_RST45
#define RKG_VID_CRU_RST45        0xAB4u   // SOFTRST_CON(45)：核 0 的三根复位线 bit10～12 与 jpegd、VEPU121 核 3 的位
#endif

// ---- CRU 的掩码与写值 ------------------------------------------------------------------------------------------------
// 核 0：hclk_rga3_0 / aclk_rga3_0 在 GATE_CON(45) bit10、11（切换期间开），clk_rga3_0_core 在 bit12（切换之后开）；
//   三根复位线在 SOFTRST_CON(45) bit10（H_RGA3_0）、11（A_RGA3_0）、12（RGA3_0_CORE）。与公共段的 0x01BF、VEPU121
//   核 3 的 bit0、1、rkjpegd 的 bit2、3、IEP2 的 bit4～6、RGA2 的 bit7～9 都不相交
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:481-483]
#define RKG_VID_RGA3_C0_GATE_ALL 0x00001C00u   // 核 0 的三个门控
#define RKG_VID_RGA3_C0_GATE_SW  0x00000C00u   // 切换期间打开的两位（hclk 与 aclk）
#define RKG_VID_RGA3_C0_GATE_CORE 0x00001000u  // 切换之后打开的 core 时钟
#define RKG_VID_RGA3_C0_RST      0x00001C00u   // 核 0 的三根复位线
// 核 0 的选源：clk_rga3_0_core 取 GPLL（选源 0）÷2（分频字段 1），写使能盖住 [15:8]（0xFF00）。读回核对 [15:8] = 1
#define RKG_VID_RGA3_C0_SEL_WR   0xFF000100u
#define RKG_VID_RGA3_C0_SEL_MASK 0x0000FF00u
#define RKG_VID_RGA3_C0_SEL_VAL  0x00000100u
// 核 0 的电源域写值（写使能在高 16 位）：上电 0x14C ← 0x08000000（写使能 bit27、数据 bit11 = 0），断电
//   0x08000800；内存复位写 0x1A0 ← 0x08000800 再 0x08000000
#define RKG_VID_RGA3_C0_PWR_ON   0x08000000u
#define RKG_VID_RGA3_C0_PWR_OFF  0x08000800u
#define RKG_VID_RGA3_C0_MEM_OFF  0x08000800u
#define RKG_VID_RGA3_C0_MEM_ON   0x08000000u

// 核 1：aclk_rga3_root 与 hclk_rga3_root 在 GATE_CON(76) bit0、1（切换期间开），hclk_rga3_1 与 aclk_rga3_1 在
//   bit4、5（切换期间开），clk_rga3_1_core 在 bit6（切换之后开）；三根复位线在 SOFTRST_CON(76) bit6（RGA3_1_CORE）、
//   5（A_RGA3_1）、4（H_RGA3_1），BIU 的两根在 bit2、3（本驱动不写，只核为 0）。GATE_CON(76) 的 bit2、3 两份时钟
//   驱动都没有定义，不写
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:732-736]
#define RKG_VID_RGA3_C1_GATE_ALL 0x00000073u   // 核 1 的五个门控（root 两位、hclk/aclk 两位、core 一位）
#define RKG_VID_RGA3_C1_GATE_SW  0x00000033u   // 切换期间打开的 root 两位与 hclk/aclk 两位
#define RKG_VID_RGA3_C1_GATE_CORE 0x00000040u  // 切换之后打开的 core 时钟
#define RKG_VID_RGA3_C1_RST      0x00000070u   // 核 1 的三根复位线
#define RKG_VID_RGA3_C1_RST_ALL  0x0000007Cu   // 三根复位线与 BIU 的两根（能否访问核 1 第 4 项的掩码）
// 核 1 的选源：aclk_rga3_root 取 GPLL（[6:5] = 0）÷2（[4:0] = 1），hclk_rga3_root 取 clk_200m_src（[8:7] = 0），
//   clk_rga3_1_core 取 GPLL（[15:14] = 0）÷2（[13:9] = 1）。低 16 位全是 RGA3 的字段，写使能盖住整个低半
#define RKG_VID_RGA3_C1_SEL_WR   0xFFFF0201u
#define RKG_VID_RGA3_C1_SEL_MASK 0x0000FFFFu
#define RKG_VID_RGA3_C1_SEL_VAL  0x00000201u
// 核 1 的电源域写值：0x150 ← 0x00010000（上电）、0x00010001（断电）；0x1A4 ← 0x00010001 再 0x00010000（内存复位）；
//   0x10C ← 0x10001000（请求空闲）、0x10000000（撤销）
#define RKG_VID_RGA3_C1_PWR_ON   0x00010000u
#define RKG_VID_RGA3_C1_PWR_OFF  0x00010001u
#define RKG_VID_RGA3_C1_MEM_OFF  0x00010001u
#define RKG_VID_RGA3_C1_MEM_ON   0x00010000u
#define RKG_VID_RGA3_C1_IDLE_REQ 0x10001000u
#define RKG_VID_RGA3_C1_IDLE_REL 0x10000000u

// 能否为核 0 上电的其余常量：GATE_CON(44) 的两个 VDPU 根时钟与 CLKSEL_CON(98) 的 [8:7]、[10:9] 选源（公共段的表
//   写的值）。CLKSEL_CON(98) 的 [6:0] 是 aclk_vdpu_root 的选源、分频与低速段的选源，本项只看 0x007F
#define RKG_VID_RGA3_ROOT_GATES  0x00000005u   // GATE_CON(44) bit0、2
#define RKG_VID_RGA3_SEL98_MASK  0x0000007Fu
#define RKG_VID_RGA3_SEL98_VAL   0x00000001u

// ---- 快照：21 个 32 位寄存器，两核共用一份，顺序固定 ----------------------------------------------------------------
// 结构另立，不复用 VDPU121、rkjpegd 或 VEPU121 的（各单元的纯逻辑头互不包含，以后任一方加寄存器不影响另一方）。
//   快照并进 RKG_VID_USNAP（video.h）。读法用 video_calc.h 的 RkgVidSnapRdTab，读的次序就是表的次序，也是本结构的
//   声明次序。PMU 第二组的 pwr 与 mem_pwr 两个寄存器只在 PD_RGA31 的判定与表里用
typedef struct _RKG_VID_RGA3_SNAP {
  uint32_t Valid;          // 1 = 已从硬件读出；0 = PMU 或 CRU 没有映射，其余字段无意义
  /* PMU（8 个） */
  uint32_t Req;            // 0x10C
  uint32_t Ack;            // 0x118
  uint32_t Idle;           // 0x120
  uint32_t Pwr;            // 0x14C（第一组）
  uint32_t Pwr1;           // 0x150（第二组，PD_RGA31）
  uint32_t Chain;          // 0x1F0
  uint32_t MemStatus;      // 0x1F8
  uint32_t Repair;         // 0x290
  /* CRU（13 个） */
  uint32_t Sel98;          // CLKSEL_CON(98)
  uint32_t Sel100;         // CLKSEL_CON(100)
  uint32_t Sel174;         // CLKSEL_CON(174)
  uint32_t Gate44;         // GATE_CON(44)
  uint32_t Gate45;         // GATE_CON(45)
  uint32_t Gate76;         // GATE_CON(76)
  uint32_t Rst44;          // SOFTRST_CON(44)
  uint32_t Rst45;          // SOFTRST_CON(45)
  uint32_t Rst76;          // SOFTRST_CON(76)
  uint32_t GpllCon0;       // GPLL_CON0
  uint32_t GpllCon1;       // GPLL_CON1
  uint32_t GpllCon2;       // GPLL_CON2
  uint32_t ModeCon0;       // MODE_CON0
} RKG_VID_RGA3_SNAP;

// 快照的寄存器个数（静态断言按它定）；次序与上面的声明次序一致
#define RKG_VID_RGA3_SNAP_REGS   21u

static const RKG_VID_SNAP_REG RkgVidRga3SnapRegs[RKG_VID_RGA3_SNAP_REGS] = {
  { RKG_VID_SP_PMU, RKG_VID_PMU_REQ },        { RKG_VID_SP_PMU, RKG_VID_PMU_ACK },
  { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE },       { RKG_VID_SP_PMU, RKG_VID_PMU_PWR },
  { RKG_VID_SP_PMU, RKG_VID_PMU_PWR1 },       { RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN },
  { RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS },  { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL98 },      { RKG_VID_SP_CRU, RKG_VID_CRU_SEL100 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_SEL174 },     { RKG_VID_SP_CRU, RKG_VID_CRU_GATE44 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GATE45 },     { RKG_VID_SP_CRU, RKG_VID_CRU_GATE76 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_RST44 },      { RKG_VID_SP_CRU, RKG_VID_CRU_RST45 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_RST76 },      { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1 },  { RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2 },
  { RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0 },
};
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_RGA3_SNAP) == (1u + RKG_VID_RGA3_SNAP_REGS) * sizeof(uint32_t),
                      "RkgVidRga3SnapRegs lists every register of RKG_VID_RGA3_SNAP in field order");

// GPLL 的频率与核对：与 vdec0 同一组寄存器、同一算法，复用 video_calc.h 的 RkgVidGpll（它只读四个 GPLL 字段）
static __inline void
RkgVidRga3Gpll (const RKG_VID_RGA3_SNAP *Snap, RKG_VID_GPLL *Out)
{
  RKG_VID_SNAP V;

  V.GpllCon0 = Snap->GpllCon0;
  V.GpllCon1 = Snap->GpllCon1;
  V.GpllCon2 = Snap->GpllCon2;
  V.ModeCon0 = Snap->ModeCon0;
  RkgVidGpll(&V, Out);
}

// ---- 记录号与步骤表 --------------------------------------------------------------------------------------------------
// 上电第 4 步记录的是 0x1F8 的内存状态位原值：0 = 内存仍上电（要做内存复位），1 = 已断电（跳过）。两个核各一个记录号，
//   顺延 video_calc.h 的 VDPU 1、RKVDEC0 2 与各单元已用的 3～6
#define RKG_VID_RGA3_REC0        7u      // 核 0：0x1F8 bit19
#define RKG_VID_RGA3_REC1        8u      // 核 1：0x1F8 bit24
#define RKG_VID_RGA3_REC_COUNT   8u

// 上电表（核 0，14 个子步，设计步号 1～10）。先关后开：起点状态不确定时（例如上一次加载异常退出）先回到已知状态，
//   关一个本来就关的门控没有副作用；选源在门控关闭时写。第 6 步的六个子步挂第 4 步的记录，只在内存仍上电时执行。
//   PD_RGA30 在 PD_VDPU 下，公共段（RkgVidVdpuGet）已由调用者先取；本表不写公共段的寄存器
static const RKG_VID_SEQ_STEP RkgVidRga30SeqUp[] = {
  /* 1 关闭本核三个门控：读回 bit10～12 为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x1C001C00u, RKG_VID_RGA3_C0_GATE_ALL,
     RKG_VID_RGA3_C0_GATE_ALL, 0u },
  /* 2 写选源与分频（clk_rga3_0_core = GPLL ÷2 = 594 MHz）：读回 [15:8] = 0x01 */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL100, RKG_VID_RGA3_C0_SEL_WR, RKG_VID_RGA3_C0_SEL_MASK,
     RKG_VID_RGA3_C0_SEL_VAL, 0u },
  /* 3 打开切换期间的两个时钟：读回 bit10、11 为 0 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x0C000000u, RKG_VID_RGA3_C0_GATE_SW, 0u, 0u },
  /* 4 记录 PD_RGA30 的内存状态：0x1F8 bit19 为 0（内存仍上电）时执行第 6 步 */
  {  4, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_RGA3_REC0, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_RGA3_MEM30, 0u },
  /* 5 PD_RGA30 上电（判定列无） */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_RGA3_C0_PWR_ON, 0u, 0u },
  /* 6 PD_RGA30 内存复位：等链上电、延时 20 µs、断内存电再上电，各 10 ms */
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_RGA3_REC0, RKG_VID_PMU_CHAIN, RKG_VID_RGA3_MEM30,
     RKG_VID_RGA3_MEM30, 0u },
  {  6, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_RGA3_REC0, 0u, 20u, 0u, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_RGA3_REC0, RKG_VID_PMU_MEMPWR, RKG_VID_RGA3_C0_MEM_OFF, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_RGA3_REC0, RKG_VID_PMU_MEMSTATUS, RKG_VID_RGA3_MEM30,
     RKG_VID_RGA3_MEM30, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_RGA3_REC0, RKG_VID_PMU_MEMPWR, RKG_VID_RGA3_C0_MEM_ON, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_RGA3_REC0, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_RGA3_MEM30, 0u },
  /* 7 等 PD_RGA30 上电：0x290 bit10 为 1，10 ms */
  {  7, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, RKG_VID_RGA3_PD30_REPAIR,
     RKG_VID_RGA3_PD30_REPAIR, 0u },
  /* 8 撤销空闲请求：PD_RGA30 没有握手位，无子步 */
  /* 9 打开 core 时钟：读回 bit10～12 为 0 */
  {  9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x10000000u, RKG_VID_RGA3_C0_GATE_ALL, 0u, 0u },
  /* 10 撤销本核三根复位线（只写写使能）：读回为 0 由调用者按"能否访问"核 */
  { 10, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST45, 0x1C000000u, 0u, 0u, 0u },
};

// 上电表（核 1，17 个子步，设计步号 1～10）。比核 0 多两处：PD_RGA31 有总线空闲握手（第 8 步撤销），
//   第 6 步的内存位换成 0x1A4 的 bit0 与 0x1F8 bit24
static const RKG_VID_SEQ_STEP RkgVidRga31SeqUp[] = {
  /* 1 关闭本核五个门控：读回 bit0、1、4、5、6 为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE76, 0x00730073u, RKG_VID_RGA3_C1_GATE_ALL,
     RKG_VID_RGA3_C1_GATE_ALL, 0u },
  /* 2 写选源与分频（aclk_rga3_root 与 clk_rga3_1_core = GPLL ÷2、hclk_rga3_root = clk_200m_src）：
       读回低 16 位 = 0x0201 */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL174, RKG_VID_RGA3_C1_SEL_WR, RKG_VID_RGA3_C1_SEL_MASK,
     RKG_VID_RGA3_C1_SEL_VAL, 0u },
  /* 3 打开切换期间的四个时钟：读回 bit0、1、4、5 为 0 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE76, 0x00330000u, RKG_VID_RGA3_C1_GATE_SW, 0u, 0u },
  /* 4 记录 PD_RGA31 的内存状态：0x1F8 bit24 为 0（内存仍上电）时执行第 6 步 */
  {  4, RKG_VID_SEQ_REC,   RKG_VID_SP_PMU, RKG_VID_RGA3_REC1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_RGA3_MEM31, 0u },
  /* 5 PD_RGA31 上电（判定列无） */
  {  5, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR1, RKG_VID_RGA3_C1_PWR_ON, 0u, 0u },
  /* 6 PD_RGA31 内存复位：等链上电、延时 20 µs、断内存电再上电，各 10 ms（0x1A4 的 bit0、0x1F8 的 bit24） */
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_RGA3_REC1, RKG_VID_PMU_CHAIN, RKG_VID_RGA3_MEM31,
     RKG_VID_RGA3_MEM31, 0u },
  {  6, RKG_VID_SEQ_DELAY, RKG_VID_SP_PMU, RKG_VID_RGA3_REC1, 0u, 20u, 0u, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_RGA3_REC1, RKG_VID_PMU_MEMPWR1, RKG_VID_RGA3_C1_MEM_OFF, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_RGA3_REC1, RKG_VID_PMU_MEMSTATUS, RKG_VID_RGA3_MEM31,
     RKG_VID_RGA3_MEM31, 0u },
  {  6, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, RKG_VID_RGA3_REC1, RKG_VID_PMU_MEMPWR1, RKG_VID_RGA3_C1_MEM_ON, 0u, 0u },
  {  6, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, RKG_VID_RGA3_REC1, RKG_VID_PMU_MEMSTATUS, 0u, RKG_VID_RGA3_MEM31, 0u },
  /* 7 等 PD_RGA31 上电：0x290 bit15 为 1，10 ms */
  {  7, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, RKG_VID_RGA3_PD31_REPAIR,
     RKG_VID_RGA3_PD31_REPAIR, 0u },
  /* 8 撤销 PD_RGA31 的空闲请求：等 0x118 bit12 为 0，再等 0x120 bit12 为 0，各 10 ms */
  {  8, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_RGA3_C1_IDLE_REL, 0u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, 0u, RKG_VID_RGA3_PD31_IDLE, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_RGA3_PD31_IDLE, 0u },
  /* 9 打开 core 时钟：读回 & 0x73 为 0 */
  {  9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE76, 0x00400000u, RKG_VID_RGA3_C1_GATE_ALL, 0u, 0u },
  /* 10 撤销本核三根复位线（只写写使能） */
  { 10, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST76, 0x00700000u, 0u, 0u, 0u },
};

// 上电表（核 1，固件已上电，8 个子步）。固件把 PD_RGA31 留在上电状态时走这张：不写 pwr、不做内存复位；
//   固件留下的选源是 CPLL（与 Linux 空闲时的同一组值），换源仍要在门控关闭时做，因此先关门控。
//   撤销空闲请求并等待照完整表：等不到时按超时回退，不访问窗口
static const RKG_VID_SEQ_STEP RkgVidRga31SeqUpFw[] = {
  /* 1 关闭本核五个门控：读回为 1 */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE76, 0x00730073u, RKG_VID_RGA3_C1_GATE_ALL,
     RKG_VID_RGA3_C1_GATE_ALL, 0u },
  /* 2 写选源与分频：读回低 16 位 = 0x0201 */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_SEL174, RKG_VID_RGA3_C1_SEL_WR, RKG_VID_RGA3_C1_SEL_MASK,
     RKG_VID_RGA3_C1_SEL_VAL, 0u },
  /* 3 打开切换期间的四个时钟：读回为 0 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE76, 0x00330000u, RKG_VID_RGA3_C1_GATE_SW, 0u, 0u },
  /* 4～7 由固件完成：不写 pwr、不做内存复位（表里没有这几步） */
  /* 8 撤销 PD_RGA31 的空闲请求：等 0x118 bit12 为 0，再等 0x120 bit12 为 0，各 10 ms */
  {  8, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_RGA3_C1_IDLE_REL, 0u, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, 0u, RKG_VID_RGA3_PD31_IDLE, 0u },
  {  8, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, 0u, RKG_VID_RGA3_PD31_IDLE, 0u },
  /* 9 打开 core 时钟：读回 & 0x73 为 0 */
  {  9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE76, 0x00400000u, RKG_VID_RGA3_C1_GATE_ALL, 0u, 0u },
  /* 10 撤销本核三根复位线 */
  { 10, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST76, 0x00700000u, 0u, 0u, 0u },
};

// 下电表（核 0，4 个子步）：打开切换期间的时钟、断 PD_RGA30 的电并等 repair 为 0、关闭三个门控。
//   不写复位线；关闭分页与关中断在下电表之前由链调用
static const RKG_VID_SEQ_STEP RkgVidRga30SeqDown[] = {
  /* 1 打开切换期间的两个时钟（判定列无） */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x0C000000u, 0u, 0u },
  /* 2 PD_RGA30 断电：等 0x290 bit10 为 0，10 ms */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR, RKG_VID_RGA3_C0_PWR_OFF, 0u, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, RKG_VID_RGA3_PD30_REPAIR, 0u },
  /* 3 关闭三个门控：读回 bit10～12 为 1 */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE45, 0x1C001C00u, RKG_VID_RGA3_C0_GATE_ALL,
     RKG_VID_RGA3_C0_GATE_ALL, 0u },
};

// 下电表（核 1，7 个子步）：打开切换期间的时钟、请求总线空闲并等应答与空闲、断 PD_RGA31 的电并等 repair 为 0、
//   关闭五个门控。进两步的空闲握手照 rockchip_pd_power 的次序（platform.md 的"Linux 切换一个电源域的步骤"第 3 步）
static const RKG_VID_SEQ_STEP RkgVidRga31SeqDown[] = {
  /* 1 打开切换期间的四个时钟（判定列无） */
  {  1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE76, 0x00330000u, 0u, 0u },
  /* 2 请求 PD_RGA31 总线空闲：等 0x118 bit12 为 1，再等 0x120 bit12 为 1，各 10 ms */
  {  2, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REQ, RKG_VID_RGA3_C1_IDLE_REQ, 0u, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_ACK, RKG_VID_RGA3_PD31_IDLE, RKG_VID_RGA3_PD31_IDLE, 0u },
  {  2, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_IDLE, RKG_VID_RGA3_PD31_IDLE, RKG_VID_RGA3_PD31_IDLE, 0u },
  /* 3 PD_RGA31 断电：等 0x290 bit15 为 0，10 ms */
  {  3, RKG_VID_SEQ_WRITE, RKG_VID_SP_PMU, 0u, RKG_VID_PMU_PWR1, RKG_VID_RGA3_C1_PWR_OFF, 0u, 0u },
  {  3, RKG_VID_SEQ_POLL,  RKG_VID_SP_PMU, 0u, RKG_VID_PMU_REPAIR, 0u, RKG_VID_RGA3_PD31_REPAIR, 0u },
  /* 4 关闭五个门控：读回为 1 */
  {  4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_GATE76, 0x00730073u, RKG_VID_RGA3_C1_GATE_ALL,
     RKG_VID_RGA3_C1_GATE_ALL, 0u },
};

// 两张 CRU 复位表（每核 9 个子步，照主线 rga.c 的次序 core、axi、ahb 逐根拉住、延时 1 µs、撤销）：
//   SOFTRST_CON(45) 的 bit12、11、10 与 SOFTRST_CON(76) 的 bit6、5、4。写使能只覆盖本核的一位，
//   整字直写，不读改写，不写 BIU 的位（核 1 的 bit2、3 本驱动不写，只核为 0）
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga.c:692-702]
//   [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:481-483、:732-736]
#define RKG_VID_RGA3_CRU_RST_STEPS  9u

static const RKG_VID_SEQ_STEP RkgVidRga30SeqCruRst[RKG_VID_RGA3_CRU_RST_STEPS] = {
  /* 1 拉住 RGA3_0_CORE（bit12） */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST45, 0x10001000u, 0u, 0u },
  /* 2 延时 1 µs */
  { 2, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 1u, 0u, 0u },
  /* 3 撤销 bit12 */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST45, 0x10000000u, 0u, 0u },
  /* 4 拉住 A_RGA3_0（bit11） */
  { 4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST45, 0x08000800u, 0u, 0u },
  /* 5 延时 1 µs */
  { 5, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 1u, 0u, 0u },
  /* 6 撤销 bit11 */
  { 6, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST45, 0x08000000u, 0u, 0u },
  /* 7 拉住 H_RGA3_0（bit10） */
  { 7, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST45, 0x04000400u, 0u, 0u },
  /* 8 延时 1 µs */
  { 8, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 1u, 0u, 0u },
  /* 9 撤销 bit10 */
  { 9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST45, 0x04000000u, 0u, 0u },
};

static const RKG_VID_SEQ_STEP RkgVidRga31SeqCruRst[RKG_VID_RGA3_CRU_RST_STEPS] = {
  /* 1 拉住 RGA3_1_CORE（bit6） */
  { 1, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST76, 0x00400040u, 0u, 0u },
  /* 2 延时 1 µs */
  { 2, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 1u, 0u, 0u },
  /* 3 撤销 bit6 */
  { 3, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST76, 0x00400000u, 0u, 0u },
  /* 4 拉住 A_RGA3_1（bit5） */
  { 4, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST76, 0x00200020u, 0u, 0u },
  /* 5 延时 1 µs */
  { 5, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 1u, 0u, 0u },
  /* 6 撤销 bit5 */
  { 6, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST76, 0x00200000u, 0u, 0u },
  /* 7 拉住 H_RGA3_1（bit4） */
  { 7, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST76, 0x00100010u, 0u, 0u },
  /* 8 延时 1 µs */
  { 8, RKG_VID_SEQ_DELAY, RKG_VID_SP_CRU, 0u, 0u, 1u, 0u, 0u },
  /* 9 撤销 bit4 */
  { 9, RKG_VID_SEQ_WRITE, RKG_VID_SP_CRU, 0u, RKG_VID_CRU_RST76, 0x00100000u, 0u, 0u },
};

// 中断开关表（每核）：先清掉上一次留下的中断，再打开使能；关闭只写 INT_EN ← 0。两笔都是写 1 清的类型，
//   不读回。打开之后 ISR 认领与清除的来源是 INT_RAW 与这一组 IOMMU 的 INT_STATUS 两处
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2245-2249、:2251-2310]
#define RKG_VID_RGA3_DEF_IRQ(N, SP)                                                                       \
static const RKG_VID_SEQ_STEP RkgVidRga3##N##SeqIrqOn[] = {                                               \
  /* 1 清中断状态 */                                                                                      \
  { 1, RKG_VID_SEQ_WRITE, SP, 0u, RKG_VID_RGA3_INT_CLR, RKG_VID_RGA3_INT_ALL, 0u, 0u, 0u },               \
  /* 2 打开中断使能 */                                                                                    \
  { 2, RKG_VID_SEQ_WRITE, SP, 0u, RKG_VID_RGA3_INT_EN, RKG_VID_RGA3_INT_ALL, 0u, 0u, 0u },                \
};                                                                                                        \
static const RKG_VID_SEQ_STEP RkgVidRga3##N##SeqIrqOff[] = {                                              \
  /* 1 关闭中断使能 */                                                                                    \
  { 1, RKG_VID_SEQ_WRITE, SP, 0u, RKG_VID_RGA3_INT_EN, 0x00000000u, 0u, 0u, 0u },                         \
};

RKG_VID_RGA3_DEF_IRQ(0, RKG_VID_SP_RGA3_0)
RKG_VID_RGA3_DEF_IRQ(1, RKG_VID_SP_RGA3_1)

#define RKG_VID_RGA3_IRQ_ON_COUNT   2u
#define RKG_VID_RGA3_IRQ_OFF_COUNT  1u

#define RKG_VID_RGA3_C0_UP_COUNT     ((uint32_t)(sizeof(RkgVidRga30SeqUp) / sizeof(RkgVidRga30SeqUp[0])))       // 14 个子步
#define RKG_VID_RGA3_C0_DOWN_COUNT   ((uint32_t)(sizeof(RkgVidRga30SeqDown) / sizeof(RkgVidRga30SeqDown[0])))   // 4 个子步
#define RKG_VID_RGA3_C1_UP_COUNT     ((uint32_t)(sizeof(RkgVidRga31SeqUp) / sizeof(RkgVidRga31SeqUp[0])))       // 17 个子步
#define RKG_VID_RGA3_C1_UP_FW_COUNT  ((uint32_t)(sizeof(RkgVidRga31SeqUpFw) / sizeof(RkgVidRga31SeqUpFw[0])))   // 8 个子步
#define RKG_VID_RGA3_C1_DOWN_COUNT   ((uint32_t)(sizeof(RkgVidRga31SeqDown) / sizeof(RkgVidRga31SeqDown[0])))   // 7 个子步

// ---- 每核一组 IOMMU 的 Bank ------------------------------------------------------------------------------------------
// 两个核的 IOMMU 各在本核窗口内 +0xF00，一组 0x100 字节；两个 IOMMU 节点都没有 rockchip,disable-mmu-reset，打开
//   分页之前发强制复位（命令 6），因此两份 Bank 都 ForceReset = 1。打开、关闭与切换页目录的表由 RkgVidMmuOnTable
//   等按 Bank 生成，本文件不另写表
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-592]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4656-4703]
static const uint16_t RkgVidRga3MmuBase[1] = { RKG_VID_RGA3_MMU_BASE };
static const RKG_VID_MMU_BANK RkgVidMmuBankRga30 = { RkgVidRga3MmuBase, RKG_VID_SP_RGA3_0, 1u, 1u };
static const RKG_VID_MMU_BANK RkgVidMmuBankRga31 = { RkgVidRga3MmuBase, RKG_VID_SP_RGA3_1, 1u, 1u };

// ---- PD_RGA31 的状态与两项判定 ---------------------------------------------------------------------------------------
// PD_RGA31 的 pwr 位在 PMU 第二组 0x150 bit0（快照带了这一组）：0x150 bit0 为 1 且 0x290 bit15 为 0 时已断电；
//   0x150 bit0 为 0 且 0x290 bit15 为 1 且 0x120 bit12 为 0 时已上电；其余是过渡中（请求的方向与状态位不一致）。
//   快照无效时字段无意义，按过渡中返回；调用者在"能否为核 1 上电"第 1 项先拒绝，不会用到这个结果
#define RKG_VID_RGA3_PD31_OFF    0u
#define RKG_VID_RGA3_PD31_ON     1u
#define RKG_VID_RGA3_PD31_TRANS  2u

static __inline uint32_t
RkgVidRga3Pd31State (const RKG_VID_RGA3_SNAP *Snap)
{
  if (Snap->Valid == 0u) {
    return RKG_VID_RGA3_PD31_TRANS;
  }
  if (((Snap->Pwr1 & RKG_VID_RGA3_PD31_PWR) != 0u) && ((Snap->Repair & RKG_VID_RGA3_PD31_REPAIR) == 0u)) {
    return RKG_VID_RGA3_PD31_OFF;
  }
  if (((Snap->Pwr1 & RKG_VID_RGA3_PD31_PWR) == 0u) && ((Snap->Repair & RKG_VID_RGA3_PD31_REPAIR) != 0u) &&
      ((Snap->Idle & RKG_VID_RGA3_PD31_IDLE) == 0u)) {
    return RKG_VID_RGA3_PD31_ON;
  }
  return RKG_VID_RGA3_PD31_TRANS;
}

// 两项判定的函数类型：按核号的表里各存一份，链与探测按表取，代码不按核号分支。能否上电的 FwOn 输出 1 = 走上电表的
//   "固件已上电"一张（只有核 1 有），0 = 走完整上电表
typedef uint32_t (*RKG_VID_RGA3_CANON)(const RKG_VID_RGA3_SNAP *Snap, uint32_t *FwOn, RKG_VID_CHK *Fail);
typedef uint32_t (*RKG_VID_RGA3_CANACC)(const RKG_VID_RGA3_SNAP *Snap, RKG_VID_CHK *Fail);

// 能否为核 0 上电（调用前提：RkgVidVdpuGet 已取得公共段）。判定项与顺序按 power-clock/design.md 的 RGA3 一节；
//   结果结构、失败填法与"同一原因只写第一次"的记法复用 video_calc.h 的 RKG_VID_CHK、RkgVidChkFail 与
//   RkgVidChkLogAgain。返回 1 = 全部满足；返回 0 = Fail 填第一个不满足的项：
//   1. 快照有效；2. PD_VDPU 已上电且撤出空闲（0x290 bit9 为 1、0x120 bit8 为 0）；
//   3. GATE_CON(44) 的两个根时钟已打开（bit0、2 为 0），CLKSEL_CON(98) 的 [6:0] = 0x01（本判定只看 [6:0]，
//      [8:7]、[10:9] 由公共段上电表的读回核对）；
//   4. PD_RGA30 已断电（0x14C bit11 为 1、0x290 bit10 为 0）；5. GPLL 可用（PLL 模式、k 为 0、1188 MHz）
static __inline uint32_t
RkgVidRga3CanPowerOn0 (const RKG_VID_RGA3_SNAP *Snap, uint32_t *FwOn, RKG_VID_CHK *Fail)
{
  RKG_VID_GPLL G;

  *FwOn = 0u;
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  if ((Snap->Repair & RKG_VID_RGA3_VDPU_REPAIR) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_RGA3_VDPU_IDLE) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate44 & RKG_VID_RGA3_ROOT_GATES) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Sel98 & RKG_VID_RGA3_SEL98_MASK) != RKG_VID_RGA3_SEL98_VAL) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL98, Snap->Sel98);
  }
  if ((Snap->Pwr & RKG_VID_RGA3_PD30_PWR) == 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, Snap->Pwr);
  }
  if ((Snap->Repair & RKG_VID_RGA3_PD30_REPAIR) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  RkgVidRga3Gpll(Snap, &G);
  if (G.Mode != RKG_VID_GPLL_MODE_PLL) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0, Snap->ModeCon0);
  }
  if ((Snap->GpllCon2 & 0xFFFFu) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2, Snap->GpllCon2);
  }
  if (G.Khz != RKG_VID_GPLL_KHZ) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0, Snap->GpllCon0);
  }
  return 1u;
}

// 能否为核 1 上电（PD_RGA31 是顶层域，不经过 PD_VDPU）。返回值同时给出选哪张上电表：断电 → 完整表（FwOn = 0），
//   上电（固件留着）→ 固件已上电表（FwOn = 1）。判定项与顺序按 power-clock/design.md 的 RGA3 一节：
//   1. 快照有效；2. PD_RGA31 为断电或上电（过渡中拒绝；三个读数在快照里，日志由调用者写 0x150、0x290 bit15 与
//   0x120 bit12）；3. GPLL 可用
static __inline uint32_t
RkgVidRga3CanPowerOn1 (const RKG_VID_RGA3_SNAP *Snap, uint32_t *FwOn, RKG_VID_CHK *Fail)
{
  RKG_VID_GPLL G;
  uint32_t St;

  *FwOn = 0u;
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if (Snap->Valid == 0u) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, 0u, 0u);
  }
  St = RkgVidRga3Pd31State(Snap);
  if (St == RKG_VID_RGA3_PD31_TRANS) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR1, Snap->Pwr1);
  }
  *FwOn = (St == RKG_VID_RGA3_PD31_ON) ? 1u : 0u;
  RkgVidRga3Gpll(Snap, &G);
  if (G.Mode != RKG_VID_GPLL_MODE_PLL) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0, Snap->ModeCon0);
  }
  if ((Snap->GpllCon2 & 0xFFFFu) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2, Snap->GpllCon2);
  }
  if (G.Khz != RKG_VID_GPLL_KHZ) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0, Snap->GpllCon0);
  }
  return 1u;
}

// 能否访问核 0（上电表完成之后、读写本核窗口的任何寄存器之前重读快照做本判定，不通过时不读）。核整条父链的位，
//   不只核本机的三个门控：
//   1. 0x290 bit9 为 1（PD_VDPU 已上电）；2. 0x290 bit10 为 1（PD_RGA30 已上电）；
//   3. 0x120 bit8 为 0（总线已撤出空闲）；4. GATE_CON(44) 的 bit0、2 为 0；5. GATE_CON(45) 的 bit10～12 为 0；
//   6. SOFTRST_CON(44) 的 bit4、6 为 0（A_VDPU_BIU、H_VDPU_BIU）；7. SOFTRST_CON(45) 的 bit10～12 为 0
static __inline uint32_t
RkgVidRga3CanAccess0 (const RKG_VID_RGA3_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if ((Snap->Valid == 0u) || ((Snap->Repair & RKG_VID_RGA3_VDPU_REPAIR) == 0u)) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Repair & RKG_VID_RGA3_PD30_REPAIR) == 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_RGA3_VDPU_IDLE) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate44 & RKG_VID_RGA3_ROOT_GATES) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, Snap->Gate44);
  }
  if ((Snap->Gate45 & RKG_VID_RGA3_C0_GATE_ALL) != 0u) {
    return RkgVidChkFail(Fail, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, Snap->Gate45);
  }
  if ((Snap->Rst44 & 0x00000050u) != 0u) {
    return RkgVidChkFail(Fail, 6u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, Snap->Rst44);
  }
  if ((Snap->Rst45 & RKG_VID_RGA3_C0_RST) != 0u) {
    return RkgVidChkFail(Fail, 7u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, Snap->Rst45);
  }
  return 1u;
}

// 能否访问核 1（PD_RGA31 是顶层域，父链只有它自己的一组门控与复位线）：
//   1. 0x290 bit15 为 1；2. 0x120 bit12 为 0；3. GATE_CON(76) 的 bit0、1、4、5、6 为 0
//   （bit2、3 的 BIU 门控两份时钟驱动都没有定义，不核）；4. SOFTRST_CON(76) 的 bit2～6 为 0
static __inline uint32_t
RkgVidRga3CanAccess1 (const RKG_VID_RGA3_SNAP *Snap, RKG_VID_CHK *Fail)
{
  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_PMU;
  Fail->Off = 0u;
  Fail->Val = 0u;
  if ((Snap->Valid == 0u) || ((Snap->Repair & RKG_VID_RGA3_PD31_REPAIR) == 0u)) {
    return RkgVidChkFail(Fail, 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, Snap->Repair);
  }
  if ((Snap->Idle & RKG_VID_RGA3_PD31_IDLE) != 0u) {
    return RkgVidChkFail(Fail, 2u, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, Snap->Idle);
  }
  if ((Snap->Gate76 & RKG_VID_RGA3_C1_GATE_ALL) != 0u) {
    return RkgVidChkFail(Fail, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, Snap->Gate76);
  }
  if ((Snap->Rst76 & RKG_VID_RGA3_C1_RST_ALL) != 0u) {
    return RkgVidChkFail(Fail, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, Snap->Rst76);
  }
  return 1u;
}

// ---- 按核号的常量表 -------------------------------------------------------------------------------------------------
// 一项写一个核的差别：寄存器组、门控与复位的寄存器与三组掩码、选源寄存器与写值及读回核对、电源域的两个寄存器与位及
//   写值、握手位与写值（核 0 为 0，没有握手）、中断索引、日志单元名、回退切片的设计步号、五张步骤表与两张中断表、
//   两项判定的函数、一组 IOMMU 的 Bank
typedef struct _RKG_VID_RGA3_CORE {
  uint32_t Space;         // RKG_VID_SP_RGA3_0 / _1
  uint32_t GateReg;       // 本核门控寄存器的 CRU 偏移
  uint32_t GateAll;       // 本核门控的全掩码
  uint32_t GateSw;        // 切换期间打开的位
  uint32_t GateCore;      // 切换之后打开的 core 位
  uint32_t RstReg;        // 本核三根复位线的寄存器
  uint32_t RstMask;       // 本核三根复位线的掩码
  uint32_t SelReg;        // 本核选源寄存器的偏移
  uint32_t SelWr;         // 选源的整字写值
  uint32_t SelMask;       // 读回核对的掩码
  uint32_t SelVal;        // 掩码下的期望值
  uint32_t PwrReg;        // 本域的 pwr 寄存器（核 0 0x14C、核 1 0x150）
  uint32_t PwrOn;         // 上电写值
  uint32_t PwrOff;        // 断电写值
  uint32_t RepairBit;     // 本域在 0x290 的 repair 位
  uint32_t MemBit;        // 本域在 0x1F0/0x1F8 的内存位
  uint32_t MemPwrReg;     // 本域的 mem_pwr（核 0 0x1A0、核 1 0x1A4）
  uint32_t MemOff;        // 断内存电的写值
  uint32_t MemOn;         // 上内存电的写值
  uint32_t ReqBit;        // 0x10C/0x118/0x120 的空闲位；0 = 本域没有握手
  uint32_t ReqOn;         // 请求空闲的写值（ReqBit 为 0 时不用）
  uint32_t ReqOff;        // 撤销空闲的写值
  uint32_t Irq;           // 本核的视频中断索引（与它的 IOMMU 共用）
  const char *Tag;        // 日志行首 "video: " 之后的单元名
  uint32_t RollGateNo;    // 第 1～3 步失败的回退：下电表中关门控的设计步号
  uint32_t RollPwrNo;     // 第 5～8 步失败的回退：下电表中断本域电的设计步号
  const RKG_VID_SEQ_STEP *SeqUp;      // 本核的完整上电表
  uint32_t SeqUpCount;
  const RKG_VID_SEQ_STEP *SeqUpFw;    // 本核的固件已上电表（核 0 没有）
  uint32_t SeqUpFwCount;
  const RKG_VID_SEQ_STEP *SeqDown;    // 本核的下电表
  uint32_t SeqDownCount;
  const RKG_VID_SEQ_STEP *SeqCruRst;  // 本核的 CRU 复位表
  uint32_t SeqCruRstCount;
  const RKG_VID_SEQ_STEP *SeqIrqOn;   // 本核的中断打开表
  uint32_t SeqIrqOnCount;
  const RKG_VID_SEQ_STEP *SeqIrqOff;  // 本核的中断关闭表
  uint32_t SeqIrqOffCount;
  RKG_VID_RGA3_CANON CanPowerOn;      // 能否为本核上电
  RKG_VID_RGA3_CANACC CanAccess;      // 能否访问本核
  const RKG_VID_MMU_BANK *Bank;       // 本核的一组 IOMMU
  uint32_t Common;                    // 1 = 本核经 PD_VDPU 公共段（核 0 在 PD_RGA30 下），0 = 顶层电源域（核 1）；
                                      //   链与探测按这一列取放公共段，代码不按核号分支
} RKG_VID_RGA3_CORE;

static const RKG_VID_RGA3_CORE RkgVidRga3Core[RKG_VID_RGA3_CORES] = {
  /* 核 0：寄存器组 14，GATE_CON(45) bit10～12，SOFTRST_CON(45) bit10～12，CLKSEL_CON(100)；
     PD_RGA30 在 PMU 第一组、在 PD_VDPU 下（经公共段），没有空闲握手；中断 24 */
  { RKG_VID_SP_RGA3_0, RKG_VID_CRU_GATE45, RKG_VID_RGA3_C0_GATE_ALL, RKG_VID_RGA3_C0_GATE_SW,
    RKG_VID_RGA3_C0_GATE_CORE, RKG_VID_CRU_RST45, RKG_VID_RGA3_C0_RST, RKG_VID_CRU_SEL100,
    RKG_VID_RGA3_C0_SEL_WR, RKG_VID_RGA3_C0_SEL_MASK, RKG_VID_RGA3_C0_SEL_VAL, RKG_VID_PMU_PWR,
    RKG_VID_RGA3_C0_PWR_ON, RKG_VID_RGA3_C0_PWR_OFF, RKG_VID_RGA3_PD30_REPAIR, RKG_VID_RGA3_MEM30,
    RKG_VID_PMU_MEMPWR, RKG_VID_RGA3_C0_MEM_OFF, RKG_VID_RGA3_C0_MEM_ON, 0u, 0u, 0u, 24u, "rga0 ",
    3u, 2u,
    RkgVidRga30SeqUp, RKG_VID_RGA3_C0_UP_COUNT, NULL, 0u, RkgVidRga30SeqDown, RKG_VID_RGA3_C0_DOWN_COUNT,
    RkgVidRga30SeqCruRst, RKG_VID_RGA3_CRU_RST_STEPS, RkgVidRga30SeqIrqOn, RKG_VID_RGA3_IRQ_ON_COUNT,
    RkgVidRga30SeqIrqOff, RKG_VID_RGA3_IRQ_OFF_COUNT, RkgVidRga3CanPowerOn0, RkgVidRga3CanAccess0,
    &RkgVidMmuBankRga30, 1u },
  /* 核 1：寄存器组 15，GATE_CON(76) bit0、1、4～6，SOFTRST_CON(76) bit4～6，CLKSEL_CON(174)；
     PD_RGA31 是顶层域（不取公共段），有总线空闲握手；中断 25 */
  { RKG_VID_SP_RGA3_1, RKG_VID_CRU_GATE76, RKG_VID_RGA3_C1_GATE_ALL, RKG_VID_RGA3_C1_GATE_SW,
    RKG_VID_RGA3_C1_GATE_CORE, RKG_VID_CRU_RST76, RKG_VID_RGA3_C1_RST, RKG_VID_CRU_SEL174,
    RKG_VID_RGA3_C1_SEL_WR, RKG_VID_RGA3_C1_SEL_MASK, RKG_VID_RGA3_C1_SEL_VAL, RKG_VID_PMU_PWR1,
    RKG_VID_RGA3_C1_PWR_ON, RKG_VID_RGA3_C1_PWR_OFF, RKG_VID_RGA3_PD31_REPAIR, RKG_VID_RGA3_MEM31,
    RKG_VID_PMU_MEMPWR1, RKG_VID_RGA3_C1_MEM_OFF, RKG_VID_RGA3_C1_MEM_ON, RKG_VID_RGA3_PD31_IDLE,
    RKG_VID_RGA3_C1_IDLE_REQ, RKG_VID_RGA3_C1_IDLE_REL, 25u, "rga1 ",
    4u, 3u,
    RkgVidRga31SeqUp, RKG_VID_RGA3_C1_UP_COUNT, RkgVidRga31SeqUpFw, RKG_VID_RGA3_C1_UP_FW_COUNT,
    RkgVidRga31SeqDown, RKG_VID_RGA3_C1_DOWN_COUNT, RkgVidRga31SeqCruRst, RKG_VID_RGA3_CRU_RST_STEPS,
    RkgVidRga31SeqIrqOn, RKG_VID_RGA3_IRQ_ON_COUNT, RkgVidRga31SeqIrqOff, RKG_VID_RGA3_IRQ_OFF_COUNT,
    RkgVidRga3CanPowerOn1, RkgVidRga3CanAccess1, &RkgVidMmuBankRga31, 0u },
};

// 按核号取两项判定（调用者按表取，不按核号分支）
static __inline uint32_t
RkgVidRga3CanPowerOn (const RKG_VID_RGA3_SNAP *Snap, uint32_t Core, uint32_t *FwOn, RKG_VID_CHK *Fail)
{
  return RkgVidRga3Core[Core].CanPowerOn(Snap, FwOn, Fail);
}

static __inline uint32_t
RkgVidRga3CanAccess (const RKG_VID_RGA3_SNAP *Snap, uint32_t Core, RKG_VID_CHK *Fail)
{
  return RkgVidRga3Core[Core].CanAccess(Snap, Fail);
}

// ---- 上电、下电、CRU 复位与中断开关的执行 -----------------------------------------------------------------------------
// 执行器 RkgVidSeqRun 原样复用（video_seq_calc.h）。序列的执行函数按核号取表，代码不按核号分支。调用前提由调用者保证：
//   核 0 已取得公共段；核 1 不需要（PD_RGA31 是顶层域，不写公共段）

// 按"能否为核 1 上电"的结果选表：FwOn 为 1 且本核有固件已上电表时取它，否则取完整表
static __inline void
RkgVidRga3SeqUpSel (uint32_t Core, uint32_t FwOn, const RKG_VID_SEQ_STEP **T, uint32_t *Count)
{
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];

  if ((FwOn != 0u) && (C->SeqUpFw != NULL)) {
    *T = C->SeqUpFw;
    *Count = C->SeqUpFwCount;
  } else {
    *T = C->SeqUp;
    *Count = C->SeqUpCount;
  }
}

// 下电表中设计步号不小于 No 的第一个子步的下标（No 一定在 1～4 内；表按步号不减排列）
static __inline uint32_t
RkgVidRga3SeqDownFrom (uint32_t Core, uint32_t No)
{
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  uint32_t I;

  for (I = 0u; I < C->SeqDownCount; I++) {
    if (C->SeqDown[I].No >= No) {
      return I;
    }
  }
  return 0u;
}

// 上电（含失败与回退，power-clock/design.md 的 RGA3 失败与回退一节）：
//   完整表（两核都有，FwOn 为 0）第 1～3 步失败只补关本核门控；第 5～8 步失败先断本域的电、等 repair 为 0，
//   再关本核门控（下电表的切片）；第 9、10 步失败执行整张下电表；固件已上电表（只有核 1，FwOn 为 1）任一步
//   失败也执行整张下电表。回退也失败时返回 BROKEN，调用者把核标为失效。第 4 步是纯读不会失败
static __inline uint32_t
RkgVidRga3SeqPowerOn (uint32_t Core, uint32_t FwOn, const RKG_VID_SEQ_CB *Cb, void *Ctx,
                      RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  const RKG_VID_SEQ_STEP *T;
  uint32_t Rec[RKG_VID_RGA3_REC_COUNT + 1u];
  uint32_t Count;
  uint32_t Beg = 0u;
  uint32_t I;

  for (I = 0u; I <= RKG_VID_RGA3_REC_COUNT; I++) {
    Rec[I] = 0u;
  }
  RkgVidRga3SeqUpSel(Core, FwOn, &T, &Count);
  if (RkgVidSeqRun(T, Count, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  // 完整表按失败步号取切片（FwOn 为 0 时核 0 与核 1 走的都是完整表）；固件已上电表（FwOn 为 1）任一步失败、
  //   完整表的第 9、10 步失败都执行整张下电表
  if (FwOn == 0u) {
    if (Fail->Step <= 3u) {
      Beg = RkgVidRga3SeqDownFrom(Core, C->RollGateNo);
    } else if (Fail->Step <= 8u) {
      Beg = RkgVidRga3SeqDownFrom(Core, C->RollPwrNo);
    }
  }
  if (RkgVidSeqRun(&C->SeqDown[Beg], C->SeqDownCount - Beg, Cb, Ctx, Rec, Roll)) {
    return RKG_VID_SEQ_FAILED;
  }
  return RKG_VID_SEQ_BROKEN;
}

// 下电：任一步失败不再继续，状态记为"失效"；返回 FAILED 不会出现
static __inline uint32_t
RkgVidRga3SeqPowerOff (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  uint32_t Rec[RKG_VID_RGA3_REC_COUNT + 1u];
  uint32_t I;

  for (I = 0u; I <= RKG_VID_RGA3_REC_COUNT; I++) {
    Rec[I] = 0u;
  }
  if (RkgVidSeqRun(C->SeqDown, C->SeqDownCount, Cb, Ctx, Rec, Fail)) {
    return RKG_VID_SEQ_DONE;
  }
  return RKG_VID_SEQ_BROKEN;
}

// CRU 复位：返回 1 = 完成，0 = 停在失败步。调用前提："能否访问核 n"判定已通过；复位之后的关闭分页、强制复位与
//   重新打开分页由复位入口接在表后。失败时不再补写撤销：表里的拉住与撤销各带走一笔写使能，失败行写出步号与最后
//   读数，调用者按"失效"处置并保持现场
static __inline uint32_t
RkgVidRga3SeqCruReset (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  uint32_t Rec[RKG_VID_RGA3_REC_COUNT + 1u];
  uint32_t I;

  for (I = 0u; I <= RKG_VID_RGA3_REC_COUNT; I++) {
    Rec[I] = 0u;
  }
  return RkgVidSeqRun(C->SeqCruRst, C->SeqCruRstCount, Cb, Ctx, Rec, Fail);
}

// 打开中断：清掉上一次留下的中断，再打开使能。返回 1 = 完成
static __inline uint32_t
RkgVidRga3SeqIrqOn (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  uint32_t Rec[RKG_VID_RGA3_REC_COUNT + 1u];
  uint32_t I;

  for (I = 0u; I <= RKG_VID_RGA3_REC_COUNT; I++) {
    Rec[I] = 0u;
  }
  return RkgVidSeqRun(C->SeqIrqOn, C->SeqIrqOnCount, Cb, Ctx, Rec, Fail);
}

// 关闭中断：写 INT_EN ← 0。返回 1 = 完成
static __inline uint32_t
RkgVidRga3SeqIrqOff (uint32_t Core, const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  uint32_t Rec[RKG_VID_RGA3_REC_COUNT + 1u];
  uint32_t I;

  for (I = 0u; I <= RKG_VID_RGA3_REC_COUNT; I++) {
    Rec[I] = 0u;
  }
  return RkgVidSeqRun(C->SeqIrqOff, C->SeqIrqOffCount, Cb, Ctx, Rec, Fail);
}

// ---- 通路核对与中断认领 ----------------------------------------------------------------------------------------------
// 通路核对：读 VERSION_NUM 一次，[31:20] 为 0x300（3.0 版）才收。一次读同时核读写通路与硬件版本；0xFFFFFFFF 与 0
//   自然不收。版本号的依据见 rga3_get_version 与开发板 Linux 下读出的 3.0.76831
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2209-2233]
static __inline uint32_t
RkgVidRga3IdOk (uint32_t Version)
{
  return ((Version & RKG_VID_RGA3_ID_MASK) == RKG_VID_RGA3_ID_VAL) ? 1u : 0u;
}

// ---- 软复位（运行中的单元复位）-------------------------------------------------------------------------------------------
// 厂商在作业的错误中断、IOMMU 页错误的回调与作业超时三处都用同一条软复位：SYS_CTRL ← CCLK_SRESET（bit4）|
//   ACLK_SRESET（bit3），每 1 µs 读一次 RO_SRST，[5:0] 有一位为 1 即完成，最多 1000 次；随后 SYS_CTRL ← 0 撤销两位，
//   再把复位前读下的 DTE_ADDR 写回并打开分页
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1735-1770]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_iommu.c:224-241]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_job.c:315-333]。
//   页错误时厂商先在 IOMMU 的中断处理里调回调做这次软复位，回调返回之后才写 ZAP 与 PAGE_FAULT_DONE：单元先复位，
//   IOMMU 再放掉停住的那一笔访问。CRU 的三根复位线厂商在运行中不用，主线只在探测时、时钟打开之前拉
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga.c:671-702]；
//   运行中拉复位线时 AXI 上还有本核在途的读写，复位之后的作业可能收到它们的应答 [推断]。
//   完成位的含义：手册 RO_SRST[5:0] ro_srst_done，"RGA soft reset done"
//   [参考: ext-src/rk3588-trm/text/part2-ch05-rga3.txt:1766-1775]
#define RKG_VID_RGA3_SRST_REQ    0x00000018u   // SYS_CTRL：CCLK_SRESET bit4 | ACLK_SRESET bit3（[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.h 的 SYS_CTRL 复位位]）
#define RKG_VID_RGA3_SRST_REL    0x00000000u   // SYS_CTRL：两位撤销（厂商写 0，下一个作业再写 0x804）
#define RKG_VID_RGA3_SRST_DONE   0x0000003Fu   // RO_SRST 的完成位 m_RGA3_RO_SRST_RO_RST_DONE（[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.h 的 RO_SRST 完成位]）
#define RKG_VID_RGA3_SRST_POLLS  1000u         // 读 RO_SRST 的上限，每次间隔 1 µs（厂商 RGA_RESET_TIMEOUT 与 udelay(1)）

// 软复位是否完成：RO_SRST[5:0] 有一位为 1（厂商的判法）。返回 1 = 完成
static __inline uint32_t
RkgVidRga3SoftRstDone (uint32_t RoSrst)
{
  return ((RoSrst & RKG_VID_RGA3_SRST_DONE) != 0u) ? 1u : 0u;
}

// 中断的认领判定：INT_RAW 与这一组中断位有交集才认领。状态原值由单元存下，判定留给引擎按作业描述的掩码做。
//   返回 1 = 认领。IOMMU 一组的中断先由 ISR 单独读 INT_STATUS 并清除（单元与 IOMMU 共用一路，见 rk-iommu 的设计）
static __inline uint32_t
RkgVidRga3Claim (uint32_t IntRaw)
{
  return ((IntRaw & RKG_VID_RGA3_INT_ALL) != 0u) ? 1u : 0u;
}

// ---- 写前通知的序列名 ------------------------------------------------------------------------------------------------
// 写前通知的序列名表（RkgVidSeqStepName 按它取，单元描述引用这一张）：核 0 与核 1 的完整上电、固件已上电、
//   CRU 复位三张表各有名字；两张下电表在上电这一趟里执行时改称 rga<n>-rollback。名字里带核号
static const RKG_VID_SEQ_NAME RkgVidRga3SeqNames[] = {
  { RkgVidRga30SeqUp,     RKG_VID_RGA3_C0_UP_COUNT,     "rga0-power-on",     NULL },
  { RkgVidRga30SeqDown,   RKG_VID_RGA3_C0_DOWN_COUNT,   NULL,                "rga0-rollback" },
  { RkgVidRga30SeqCruRst, RKG_VID_RGA3_CRU_RST_STEPS,   "rga0-cru-reset",    NULL },
  { RkgVidRga31SeqUp,     RKG_VID_RGA3_C1_UP_COUNT,     "rga1-power-on",     NULL },
  { RkgVidRga31SeqUpFw,   RKG_VID_RGA3_C1_UP_FW_COUNT,  "rga1-power-on-fw",  NULL },
  { RkgVidRga31SeqDown,   RKG_VID_RGA3_C1_DOWN_COUNT,   NULL,                "rga1-rollback" },
  { RkgVidRga31SeqCruRst, RKG_VID_RGA3_CRU_RST_STEPS,   "rga1-cru-reset",    NULL },
};
#define RKG_VID_RGA3_SEQ_NAMES  ((uint32_t)(sizeof(RkgVidRga3SeqNames) / sizeof(RkgVidRga3SeqNames[0])))

// ---- 作业描述（从模式）------------------------------------------------------------------------------------------------
// 一个作业的第二段（页目录切换不在这张描述里，由引擎的 SwitchDir 先做）：固定三笔 → 48 个命令寄存器（写表条目的偏移
//   0x100～0x1BC 就是核窗口内的偏移，UserBase 为 0）→ 内存屏障 → SYS_CTRL ← 预写值 | rga_start。从模式的固定三笔照厂商
//   rga3_set_reg 的从模式分支的次序：SYS_CTRL ← 预写值、CMD_ADDR ← 0、CMD_CTRL ← 0
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2179-2189]。从模式的原因：厂商注释
//   "Currently there is no iova allocated for storing cmd for the IOMMU device, so the iommu device needs to use the
//   slave mode"（同文件 2134～2136 行）——主模式要内核把命令缓冲放进 IOMMU 的地址空间，本驱动的写表在内核内存里，因此
//   只做从模式。CMD_MODE（bit1）必须为 0（从模式）；0x804 与 0x805 由内核定死，不由用户给：SYS_CTRL 在系统段，写表的
//   校验范围只有命令段（用户写不到），启动位也只能由内核写。
//   判定：厂商对单任务把 FRM_DONE 与 CMD_LINE_FINISH 任一置起当作完成（rga3_irq 的分支）
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2251、:2290]；
//   RkgVidJobJudge 对 DoneBit 判"任一位为 1"，两位都收。bit4、bit8（两个窗口读完，厂商注释 "not error"）与 bit13（厂商
//   注释该信号无效）不在 EndMask 里，不结束作业；没有错误位而只有它们时等软件超时。RGA3 没有硬件超时位（厂商的中断位表里
//   没有超时位），TimeoutBit 为 0，作业不结束时由按引擎的 2 秒软件超时收尾。中断使能不在作业里写：上电链与单元
//   复位入口已写 INT_EN ← RKG_VID_RGA3_INT_ALL（与本描述的 EndMask 同一张位图）。作业后不补软复位（AfterResetIfClear
//   = 0）。补写限次取解码的 16（RKG_VID_JOB_DUMP_FIRST_DEC）：一张写表 53 笔约 7 行，16 个失败作业的补写行数与解码相当。
//   两核共用这一份描述：写表的偏移是单元窗口内的偏移，两核相同，换核的基址由引擎描述的窗口回调给
#define RKG_VID_RGA3_JOB_SYS_CTRL  0x00000804u   // SYS_CTRL 预写：RGA_LGC_CLK_ON bit2 与 FRMEND_AUTO_RSTN_EN bit11，CMD_MODE bit1 = 0（从模式）
#define RKG_VID_RGA3_JOB_START     0x00000805u   // SYS_CTRL 启动笔的写值：预写值 | rga_start bit0
#define RKG_VID_RGA3_JOB_DONE      0x00000009u   // 完成位：FRM_DONE bit0 或 CMD_LINE_FINISH bit3（[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.h 的 FRM_DONE 与 CMD_LINE_FINISH 位]）
#define RKG_VID_RGA3_JOB_ERR_MASK  0x3F3FCEE6u   // 错误掩码 = 厂商 m_RGA3_INT_ERROR_MASK：22 个错误位（bit1 IOMMU、
                                                 //   bit2 读总线错、bit15 写总线错等；不含 bit0、3、4、8 与被注释的 bit13）
#define RKG_VID_RGA3_JOB_FIXED_COUNT 3u          // 固定三笔（SYS_CTRL 预写、CMD_ADDR ← 0、CMD_CTRL ← 0）

static const RKG_VID_JOB_STEP RkgVidRga3JobFixed[RKG_VID_RGA3_JOB_FIXED_COUNT] = {
  /* 1 SYS_CTRL ← 预写值（[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c 的固定三笔写值]） */
  { RKG_VID_JOB_ST_WRITE, RKG_VID_RGA3_SYS_CTRL, RKG_VID_RGA3_JOB_SYS_CTRL },
  /* 2 CMD_ADDR ← 0（从模式不用命令地址，[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c 的 CMD_ADDR 写值]） */
  { RKG_VID_JOB_ST_WRITE, RKG_VID_RGA3_CMD_ADDR, 0u },
  /* 3 CMD_CTRL ← 0（从模式不启动命令行，[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c 的 CMD_CTRL 写值]） */
  { RKG_VID_JOB_ST_WRITE, RKG_VID_RGA3_CMD_CTRL, 0u },
};

static const RKG_VID_JOB_DESC RkgVidJobRga3 = {
  RkgVidRga3JobFixed, RKG_VID_RGA3_JOB_FIXED_COUNT, NULL, 0u, 0u,
  RKG_VID_RGA3_SYS_CTRL, RKG_VID_RGA3_JOB_START,
  RKG_VID_RGA3_INT_ALL, RKG_VID_RGA3_JOB_DONE, RKG_VID_RGA3_JOB_ERR_MASK, 0u,
  RKG_VID_JOB_DUMP_FIRST_DEC,
  RKG_VID_JOB_NO_USER_START, 0u, 0u,   // 启动笔只写 SYS_CTRL（不带用户位）；作业后不补软复位
};
