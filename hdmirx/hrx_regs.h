// hrx_regs.h：快照涉及的寄存器——块的映射下标、29 个快照寄存器的偏移与位定义。
// 文档：HRX-CAP-CTRL-REG（docs/hdmi-rx/capture/controller/design.md 的"快照"一节）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 纯定义头：不包含内核头，主机单测的共用头 test/hrx/hosttest_hrx.h 经 hrx_calc.h（或 hrx_diag.h）
// 间接包含。定宽整数的准备（内核态编译器内建 typedef、用户态 <stdint.h>）在本文件：
// 本文件先于 hrx_calc.h 的其余内容被包含。
// 偏移与位的规则来源：[HRX-CAP-CTRL] "HRX-CAP-CTRL-REG 寄存器与快照"，
// 位的含义见 docs/external/rk3588-hdmirx/README.md 的"时钟""复位""GRF 与引脚"
// 与 [HRX-CAP-CTRL] 的"电源域、时钟、复位与引脚寄存器"。

#pragma once

#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(HRX_HAVE_STDINT_TYPES)
#    define HRX_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// ---- 寄存器块在映射数组中的下标（hrx_calc.h 的 HrxBlockDesc 与 HRX_DEVICE.Blocks 共用） ----
#define HRX_BLOCK_CONTROLLER 0
#define HRX_BLOCK_PMU1       1
#define HRX_BLOCK_CRU        2
#define HRX_BLOCK_PMU1CRU    3
#define HRX_BLOCK_SYS_GRF    4
#define HRX_BLOCK_VO1_GRF    5
#define HRX_BLOCK_BUS_IOC    6
#define HRX_BLOCK_GPIO2      7
#define HRX_BLOCK_COUNT      8

// ---- 快照的 29 个寄存器（[HRX-CAP-CTRL] "快照"表：顺序固定） ----
// 快照的项 = 本表的一项；ReadMask 的 bit i 对应下标 i。
// VCCIO3_5_IOC 与 BUS_IOC 共用一块映射（bus_ioc，0xFD5F8000 起 0x3000 字节），
// 它的两项的偏移从映射块基址算起（VCCIO3_5_IOC 在 +0x2000）。
#define HRX_SNAP_COUNT 29
// 判定结果不对应任何寄存器时的下标（快照的项没有"无寄存器"项，用溢出值）。
#define HRX_SNAP_REG_NONE 0xFFFFFFFFu
// 判定结果不对应任何位时的位号。
#define HRX_SNAP_BIT_NONE 0xFFFFFFFFu

// 寄存器下标。
#define HRX_SNAP_PMU1_150        0u   // PMU1 0x150：PD_VO1 的请求位
#define HRX_SNAP_PMU1_290        1u   // PMU1 0x290：PD_VO1 的状态位
#define HRX_SNAP_CLKSEL_128      2u   // CRU 0x500：aclk_hdmirx_root 与 aclk_hdcp1_root 的选源与分频
#define HRX_SNAP_CLKSEL_129      3u   // CRU 0x504：I2S7 接收（MCLK_I2S7_8CH_RX）的选源与分频
#define HRX_SNAP_CLKSEL_138      4u   // CRU 0x528：CLK_HDMIRX_AUD 的源与分频
#define HRX_SNAP_CLKSEL_139      5u   // CRU 0x52C：音频小数分频的分子与分母
#define HRX_SNAP_CLKSEL_140      6u   // CRU 0x530：CLK_HDMIRX_AUD 取直接源或小数分频
#define HRX_SNAP_CLKSEL_157      7u   // CRU 0x574：clk_hdmitrx_refsrc 的选源与半分频
#define HRX_SNAP_CLKGATE_17      8u   // CRU 0x844：PCLK_GPIO2 等门控
#define HRX_SNAP_CLKGATE_59      9u   // CRU 0x8EC：VO1 域父时钟与 PCLK_VO1GRF 的门控
#define HRX_SNAP_CLKGATE_60      10u  // CRU 0x8F0：I2S7 的门控
#define HRX_SNAP_CLKGATE_61      11u  // CRU 0x8F4：接收控制器时钟的门控
#define HRX_SNAP_CLKGATE_65      12u  // CRU 0x904：PCLK_S_HDMIRX 与 clk_hdmitrx_refsrc 的门控
#define HRX_SNAP_SOFTRST_59      13u  // CRU 0xAEC：biu 复位
#define HRX_SNAP_SOFTRST_60      14u  // CRU 0xAF0：本项目未用的复位组
#define HRX_SNAP_SOFTRST_61      15u  // CRU 0xAF4：axi、apb、ref 复位
#define HRX_SNAP_SOFTRST_65      16u  // CRU 0xB04：p_s_hdmirx 复位
#define HRX_SNAP_PMU_CLKSEL_15   17u  // PMU1CRU 0x33C：CLK_CR_PARA 的选源与分频
#define HRX_SNAP_PMU_CLKGATE_4   18u  // PMU1CRU 0x810：CLK_CR_PARA 的门控
#define HRX_SNAP_SYS_GRF_304     19u  // SYS_GRF 0x304：SOC_CON1（SRAM 外部加载完成的写入口，上电判定用）
#define HRX_SNAP_SYS_GRF_384     20u  // SYS_GRF 0x384：SOC_STATUS1（SRAM 初始化完成）
#define HRX_SNAP_VO1_GRF_004     21u  // VO1_GRF 0x004：VO1_CON1（HDCP1_P0_GPIO_IN_SEL）
#define HRX_SNAP_VO1_GRF_008     22u  // VO1_GRF 0x008：VO1_CON2（SCLIN/SDAIN 屏蔽位）
#define HRX_SNAP_BUS_IOC_04C     23u  // BUS_IOC 0x04C：GPIO2B 复用高半（B7 = 5V 检测脚）
#define HRX_SNAP_BUS_IOC_078     24u  // BUS_IOC 0x078：GPIO3D 复用低半（D1～D3）
#define HRX_SNAP_BUS_IOC_07C     25u  // BUS_IOC 0x07C：GPIO3D 复用高半（D4）
#define HRX_SNAP_VCCIO35_124     26u  // VCCIO3_5_IOC 0x124：GPIO2B 组的上下拉（B7 = 5V 检测脚）
#define HRX_SNAP_VCCIO35_13C     27u  // VCCIO3_5_IOC 0x13C：GPIO3D 组的上下拉（D1～D4）
#define HRX_SNAP_GPIO2_070       28u  // GPIO2 0x070：EXT_PORT 输入电平（B7 = 5V 检测脚）

// 快照表的一项：块下标、块内偏移、寄存器名（日志与诊断显示用，与 [HRX-CAP-CTRL] 同一称呼）。
typedef struct {
    uint8_t Block;    // HRX_BLOCK_*（本文件上方）
    uint16_t Offset;  // 块内偏移
    const char *Name; // 寄存器名
} HRX_SNAP_REG;

// ---- 位与字段定义 ----

// PMU1：PD_VO1 电源域（[HRX-CAP-CTRL] "电源域、时钟、复位与引脚寄存器"表）。
#define HRX_PMU1_PD_VO1_REQ_BIT  3u   // 0x150 bit3：0 = 请求上电，1 = 请求下电
#define HRX_PMU1_PD_VO1_DONE_BIT 18u  // 0x290 bit18：1 = 已上电

// CRU 门控位：1 = 门关（external README "时钟"）。位名随所属寄存器写在注释里。
#define HRX_GATE_PCLK_GPIO2_BIT         0u  // CLKGATE_CON(17) 0x844
#define HRX_GATE_PCLK_GPIO3_BIT         2u  // 同上（守护 DDC 线电平采样读 GPIO3）
#define HRX_GATE_ACLK_HDCP1_ROOT_BIT    0u  // CLKGATE_CON(59) 0x8EC
#define HRX_GATE_ACLK_HDMIRX_ROOT_BIT   1u  // 同上
#define HRX_GATE_HCLK_VO1_ROOT_BIT      2u  // 同上
#define HRX_GATE_PCLK_VO1_ROOT_BIT      4u  // 同上
#define HRX_GATE_PCLK_VO1_S_ROOT_BIT    5u  // 同上
#define HRX_GATE_HCLK_VO1_BIT           9u  // 同上
#define HRX_GATE_PCLK_VO1GRF_BIT        12u // 同上（守护 VO1_GRF 的访问）
#define HRX_GATE_HCLK_I2S7_BIT          0u  // CLKGATE_CON(60) 0x8F0
#define HRX_GATE_MCLK_I2S7_RX_BIT       3u  // 同上
#define HRX_GATE_ACLK_HDMIRX_BIT        9u  // CLKGATE_CON(61) 0x8F4
#define HRX_GATE_PCLK_HDMIRX_BIT        10u // 同上
#define HRX_GATE_CLK_HDMIRX_REF_BIT     11u // 同上
#define HRX_GATE_AUD_SRC_BIT            12u // 同上（clk_hdmirx_aud_src）
#define HRX_GATE_AUD_FRAC_BIT           13u // 同上（音频小数分频）
#define HRX_GATE_CLK_HDMIRX_AUD_BIT     14u // 同上（CLK_HDMIRX_AUD）
#define HRX_GATE_PCLK_S_HDMIRX_BIT      8u  // CLKGATE_CON(65) 0x904
#define HRX_GATE_CLK_HDMITRX_REFSRC_BIT 9u  // 同上
#define HRX_GATE_CLK_CR_PARA_BIT        11u // PMU_CLKGATE_CON(4) 0x810

// CRU 复位位：1 = 复位有效（external README "复位"）。
#define HRX_RST_BIU_BIT        7u   // SOFTRST_CON(59) 0xAEC
#define HRX_RST_AXI_BIT        9u   // SOFTRST_CON(61) 0xAF4
#define HRX_RST_APB_BIT        10u  // 同上
#define HRX_RST_REF_BIT        11u  // 同上
#define HRX_RST_P_S_HDMIRX_BIT 8u   // SOFTRST_CON(65) 0xB04

// CLKSEL_CON(128)（0x500）：aclk_hdmirx_root 与 aclk_hdcp1_root（clk-rk3588.c 的
// ACLK_HDMIRX_ROOT 与 ACLK_HDCP1_ROOT；选源 0 GPLL、1 CPLL，hdcp1 的 2 = clk_hdmitrx_refsrc）。
#define HRX_SEL_ACLK_ROOT_SRC_BIT    12u
#define HRX_SEL_ACLK_ROOT_DIV_SHIFT  7u
#define HRX_SEL_ACLK_ROOT_DIV_MASK   0x1Fu  // [11:7]；分频 = 值 + 1
#define HRX_SEL_HDCP1_ROOT_SRC_SHIFT 5u
#define HRX_SEL_HDCP1_ROOT_SRC_REFSRC 2u
#define HRX_SEL_HDCP1_ROOT_DIV_MASK  0x1Fu  // [4:0]；分频 = 值 + 1

// CLKSEL_CON(138)（0x528）：clk_hdmirx_aud_src（选源 0 GPLL、1 AUPLL；分频 = 值 + 1）。
#define HRX_SEL_AUD_SRC_BIT      8u
#define HRX_SEL_AUD_DIV_MASK     0xFFu // [7:0]
// CLKSEL_CON(139)（0x52C）：小数分频，分子在高 16 位、分母在低 16 位（[HRX-CAP-CTRL] 开发板读数）。
#define HRX_FRAC_NUM_SHIFT       16u
// CLKSEL_CON(140)（0x530）：bit0 选 CLK_HDMIRX_AUD 的源：0 = 直接取 clk_hdmirx_aud_src，1 = 取小数分频。
#define HRX_SEL_AUD_FRAC_BIT     0u

// CLKSEL_CON(157)（0x574）：clk_hdmitrx_refsrc（选源 0 GPLL、1 CPLL；半分频，除数 = 码×2+3，
// 频率 = 母钟×2 ÷ 除数，向上取整——Linux clk-half-divider.c 的 clk_half_divider_recalc_rate）。
#define HRX_SEL_REFSRC_SRC_BIT   7u
#define HRX_SEL_REFSRC_DIV_SHIFT 2u
#define HRX_SEL_REFSRC_DIV_MASK  0x1Fu // [6:2]

// PMU_CLKSEL_CON(15)（0x33C）：CLK_CR_PARA（选源 0 = 24 MHz 晶振，1～3 为 PPLL、SPLL，
// 频率未查到；分频 = 值 + 1）。
#define HRX_SEL_CR_PARA_SRC_SHIFT 5u
#define HRX_SEL_CR_PARA_DIV_MASK  0x1Fu // [4:0]

// 引脚复用与上下拉（external README "GRF 与引脚"；功能 5 = 接收控制器）。
// 复用寄存器每 8 脚两个、每脚 4 位；上下拉寄存器每 8 脚一个、每脚 2 位。GPIO2B 组
// （B0～B7）的上下拉都在 0x124，B7 是第 8 个字段 [15:14]。
#define HRX_MUX_GPIO2B7_SHIFT 12u // BUS_IOC 0x04C [15:12]；0 = GPIO（5V 检测用）
#define HRX_MUX_GPIO          0u  // 复用值：GPIO
#define HRX_MUX_D1_SHIFT      4u  // BUS_IOC 0x078 [7:4]（GPIO3_D1，CEC）
#define HRX_MUX_D2_SHIFT      8u  // BUS_IOC 0x078 [11:8]（GPIO3_D2，SCL）
#define HRX_MUX_D3_SHIFT      12u // BUS_IOC 0x078 [15:12]（GPIO3_D3，SDA）
#define HRX_MUX_D4_SHIFT      0u  // BUS_IOC 0x07C [3:0]（GPIO3_D4，HPD 输出）
#define HRX_PULL_D1_SHIFT     2u  // VCCIO3_5_IOC 0x13C [3:2]；0 = 不上拉不下拉
#define HRX_PULL_D2_SHIFT     4u  // 同上 [5:4]
#define HRX_PULL_D3_SHIFT     6u  // 同上 [7:6]
#define HRX_PULL_D4_SHIFT     8u  // 同上 [9:8]

// 5V 检测脚 GPIO2_B7 的上下拉（VCCIO3_5_IOC 0x124 [15:14]）。开发板上电路把这个脚经 100 kΩ
// 上拉到 1.8 V，没有 5V 时靠这个上拉保持高电平；SoC 复位缺省是下拉（原理图脚名
// `GPIO2_B7_d`），内部下拉与外部上拉分压后一直读低。主线设备树为这个脚设的是
// `RK_FUNC_GPIO` 与 `pcfg_pull_none`，上电时写 0（不上拉不下拉）。
// 编码：0 = 不上拉不下拉，1 = 下拉，3 = 上拉（external README "GRF 与引脚"）。
#define HRX_PULL_GPIO2B7_SHIFT 14u
#define HRX_PULL_GPIO2B7_MASK  0xC000u
#define HRX_PULL_NONE          0u

// GPIO2 EXT_PORT（0x070）bit15：GPIO2_B7 的输入电平，0 = 信号源供 5V（[HRX-CAP-CTRL] "板上连接"）。
#define HRX_GPIO2_B7_BIT 15u

// 选源与分频计算用的母钟频率（[HRX-CAP-CTRL] "快照"：按开发板读数计算的频率）。
#define HRX_PLL_GPLL_HZ  1188000000ull
#define HRX_PLL_CPLL_HZ  1500000000ull
#define HRX_PLL_AUPLL_HZ 786432000ull
#define HRX_XTAL_HZ      24000000ull

// 一次快照的读数：29 个值、"已读"掩码与有效位。
// Valid 的含义（[HRX-CAP-CTRL] "快照"）：快照已读出，且涉及的 7 个块（PMU1、CRU、PMU1CRU、
// SYS_GRF、VO1_GRF、bus_ioc 覆盖的 IOC、GPIO2）都已映射；某个块没有映射时该块的项标为
// "未读"，Valid 为 0。VO1_GRF 与 GPIO2 因门控关闭而"未读"（映射正常）不影响 Valid。
typedef struct {
    uint32_t Valid;                    // 1 = 快照有效
    uint32_t ReadMask;                 // bit i = 快照第 i 项已读
    uint32_t Value[HRX_SNAP_COUNT];    // 未读的项为 0
} HRX_SNAPSHOT;

// ---- 接收控制器自身：EDID 存储与 HPD（HRX-CAP-CTRL-EDID / HRX-CAP-CTRL-HPD）----
// 偏移与位见 docs/external/rk3588-hdmirx/registers.md 的"控制与状态寄存器"
// "帧 DMA 与 EDID 寄存器"两表与"EDID 与热插拔"一节。接收控制器的寄存器没有写使能位，
// 部分位的修改用读、改、写（registers.md"访问规则"）；写这些寄存器的每一个都要在
// "能否访问"通过之后（[HRX-CAP-CTRL] 的"写入与回读""HPD"两节）。
#define HRX_CTRL_CORE_CONFIG   0x0050u  // bit0：HPD 输出电平（开发板电路高有效，整字写 0 或 1）
#define HRX_CTRL_SCDC_CONFIG   0x0580u  // bit1 HPDLOW（1 = HPD 拉低请求）、bit0 POWERPROVIDED
#define HRX_CTRL_DMA_CONFIG10  0x4424u  // [7:0]：EDID 写数据，每写一次存一个字节
#define HRX_CTRL_DMA_CONFIG11  0x4428u  // bit8 EDID_READ_EN、bit7 EDID_WRITE_EN、[6:0] 从地址
#define HRX_CTRL_DMA_STATUS14  0x4464u  // [7:0]：EDID 读数据，READ_EN = 1 时每读一次取一个字节
// 读改写的掩码：下面前三个是位号（位移与文档用），带 MASK 的是读改写要改的位。位号不能当
// 掩码用——位号 1 的掩码是 2，把位号直接传给 HrxHwCtrlUpdateBits 会改动别的位。
#define HRX_CTRL_HPDLOW_BIT        1u   // SCDC_CONFIG 的 HPDLOW 位
#define HRX_CTRL_EDID_READ_EN_BIT  8u   // DMA_CONFIG11 的 EDID_READ_EN 位
#define HRX_CTRL_EDID_WRITE_EN_BIT 7u   // DMA_CONFIG11 的 EDID_WRITE_EN 位
#define HRX_CTRL_HPDLOW_MASK       0x00000002u  // SCDC_CONFIG 的 HPDLOW
#define HRX_CTRL_POWERPROVIDED_MASK 0x00000001u // SCDC_CONFIG 的 POWERPROVIDED（1 = 信号源供 5V）
#define HRX_CTRL_EDID_READ_EN_MASK  0x00000100u  // DMA_CONFIG11 的 EDID_READ_EN
#define HRX_CTRL_EDID_WRITE_EN_MASK 0x00000080u  // DMA_CONFIG11 的 EDID_WRITE_EN
#define HRX_CTRL_EDID_EN_MASK       0x00000180u  // 两个使能位
#define HRX_CTRL_EDID_SLAVE_ADDR_MASK 0x7Fu  // DMA_CONFIG11 [6:0]：EDID 存储的 I2C 从地址字段
#define HRX_CTRL_EDID_SLAVE_ADDR   0x50u     // 写与读 EDID 时的从地址（registers.md"EDID 与热插拔"）
#define HRX_CTRL_EDID_CFG_MASK     0x000001FFu  // 从地址与两个使能位整段

// ---- 接收控制器：锁定条件、时序与 AVI 信息帧（HRX-CAP-CTRL-SIG）----
// 偏移与位的依据：docs/external/rk3588-hdmirx/registers.md 的"控制与状态寄存器"
// "帧 DMA 与 EDID 寄存器"两表与"等待锁定与时序识别"一节；位名与两份 Linux 驱动一致。
// 锁定条件：MAINUNIT_STATUS bit1、DMA_STATUS10 bit3、CMU_STATUS bit4，三个同时为 1 才算锁定
// （registers.md"等待锁定与时序识别"第 1 条）
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:93-94]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:123-124]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:326-327]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:99-101]
#define HRX_CTRL_MAINUNIT_STATUS      0x0150u  // bit1 TMDSVALID_STABLE_ST：TMDS 数据稳定
#define HRX_CTRL_DMA_STATUS10         0x4454u  // bit3 HDMIRX_LOCK：DMA 一侧已锁定
#define HRX_CTRL_CMU_STATUS           0x007Cu  // bit4 TMDSQPCLK_LOCKED_ST：TMDS 时钟已锁定
#define HRX_CTRL_TMDSVALID_STABLE_MASK 0x00000002u // MAINUNIT_STATUS 的 TMDSVALID_STABLE_ST
#define HRX_CTRL_HDMIRX_LOCK_MASK      0x00000008u // DMA_STATUS10 的 HDMIRX_LOCK
#define HRX_CTRL_TMDSQPCLK_LOCKED_MASK 0x00000010u // CMU_STATUS 的 TMDSQPCLK_LOCKED_ST

// 时序与色彩格式（registers.md"帧 DMA 与 EDID 寄存器"表与"等待锁定与时序识别"一节）
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:95]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:318-331]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:378-383]
#define HRX_CTRL_CMU_TMDSQPCLK_FREQ 0x0084u // [31:0]：TMDS 时钟频率，单位 4 kHz（驱动按 读数×4×1000 Hz 计算）
#define HRX_CTRL_DMA_STATUS2        0x4434u // [31:16] 有效宽、[15:0] 有效高
#define HRX_CTRL_DMA_STATUS3        0x4438u // [31:16] 行总长、[15:0] 场总长
#define HRX_CTRL_DMA_STATUS4        0x443Cu // [31:16] 行同步宽、[15:0] 场同步宽
#define HRX_CTRL_DMA_STATUS5        0x4440u // [31:16] 行后沿、[15:0] 场后沿
#define HRX_CTRL_DMA_STATUS11       0x4458u // [8:7] 扫描类型、[6:3] 位深编码、[2:0] 色彩格式
#define HRX_CTRL_DEFRAMER_STATUS    0x027Cu // [6:4]：0 = DVI 模式，非 0 = HDMI 模式
// DMA_STATUS11 的三个字段：位深编码 4、5、6、7 分别为 24、30、36、48 位；色彩格式 0 RGB、
// 1 4:2:2、2 4:4:4、3 4:2:0；扫描类型的 bit7 为 1 是隔行。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:391-421]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:446-455]
#define HRX_CTRL_DMA_STATUS_FORMAT_MASK  0x00000007u // DMA_STATUS11 [2:0]：色彩格式
#define HRX_CTRL_DMA_STATUS_DEPTH_MASK   0x00000078u // DMA_STATUS11 [6:3]：位深编码
#define HRX_CTRL_DMA_STATUS_DEPTH_SHIFT  3u
#define HRX_CTRL_DMA_STATUS_TYPE_MASK   0x00000180u // DMA_STATUS11 [8:7]：扫描类型
#define HRX_CTRL_DMA_STATUS_INTERLACED_BIT 7u        // 扫描类型的 bit7：1 = 隔行
#define HRX_CTRL_DEFRAMER_OPMODE_MASK   0x00000070u // DEFRAMER_STATUS [6:4]：0 = DVI 模式
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:145-146]

// AVI 信息帧的包寄存器（registers.md"控制与状态寄存器"表：0x1200～0x121C）
// 读法：先读 PH2_1，包体寄存器的内容才更新——两份驱动都先读 PH2_1 再读包体
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:848-854]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1066-1083]
// 字节的排布（字节名按 CTA-861 的 PBn：PB0 是校验和，PB1 起是数据字节）：PH2_1 的 [7:0] 是版本、
// [15:8] 是长度；PB3_0 的 [7:0]、[15:8]、[23:16]、[31:24] 依次是 PB0、PB1、PB2、PB3；PB7_4 依次是
// PB4～PB7，PB11_8 是 PB8～PB11，以此类推到 PB27_24。
// 字段：PB1 的 [6:5] 是 Y（色彩格式）、[3:2] 是 B（横条与竖条）；PB2 的 [7:6] 是 C（色度）；PB3 的
// bit7 是 ITC、[6:4] 是 EC（扩展色度）、[3:2] 是 Q（RGB 量化范围）；PB4 的 [6:0] 是 VIC；PB5 的 [7:6]
// 是 YQ（YCbCr 量化范围）、[5:4] 是 CN（内容类型）、[3:0] 是 PR（像素重复）。
// [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/hdmi.c:156-167]
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1582-1608]
#define HRX_CTRL_AVIIF_PH2_1        0x1200u // [7:0] 版本、[15:8] 长度
#define HRX_CTRL_AVIIF_PB3_0        0x1204u // PB0（校验和）～PB3
#define HRX_CTRL_AVIIF_PB7_4        0x1208u // PB4（VIC）～PB7
#define HRX_CTRL_AVIIF_PB11_8       0x120Cu // PB8～PB11
#define HRX_CTRL_AVIIF_PB15_12      0x1210u // PB12～PB15
#define HRX_CTRL_AVIIF_PB19_16      0x1214u // PB16～PB19
#define HRX_CTRL_AVIIF_PB23_20      0x1218u // PB20～PB23
#define HRX_CTRL_AVIIF_PB27_24      0x121Cu // PB24～PB27
#define HRX_CTRL_AVIIF_VERSION_MASK 0x000000FFu // PH2_1 [7:0]：版本，AVI 信息帧为 2
#define HRX_CTRL_AVIIF_LENGTH_MASK  0x0000FF00u // PH2_1 [15:8]：长度，AVI 信息帧为 13
#define HRX_CTRL_AVIIF_RGB_RANGE_MASK 0x0C000000u // PB3_0 [27:26]：PB3 的 [3:2]（Q），RGB 量化范围
#define HRX_CTRL_AVIIF_RGB_RANGE_SHIFT 26u
#define HRX_CTRL_AVIIF_VIC_MASK     0x0000007Fu // PB7_4 [6:0]：PB4 的 [6:0]，VIC
#define HRX_CTRL_AVIIF_Y_RANGE_MASK 0x0000C000u // PB7_4 [15:14]：PB5 的 [7:6]（YQ），YCbCr 量化范围
#define HRX_CTRL_AVIIF_Y_RANGE_SHIFT 14u
#define HRX_CTRL_AVIIF_CN_TYPE_MASK 0x00003000u // PB7_4 [13:12]：PB5 的 [5:4]（CN），内容类型
#define HRX_CTRL_AVIIF_CN_TYPE_SHIFT 12u

// 信号源属性的只读寄存器：Audio 与 DRM 信息帧、HDCP 状态、字符误码计数与解扰状态。信号线程每轮与上面
// 的锁定条件、时序一起读一次（hrx_calc.h 的 HRX_SIGNAL_RAW），只读不写。
// Audio 信息帧（版本 1、长度 10）与 DRM 信息帧（版本 1、长度 26）的包寄存器与 AVI 同一种排布，读法同样是
// 先读 PH2_1 再读包体 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:274-289]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:745-747]。
// Audio：PB1 的 [7:4] 是 CT（编码类型）、[2:0] 是 CC（声道数 − 1，0 = 看码流）；PB2 的 [4:2] 是 SF（采样率，
// 0 = 看码流）、[1:0] 是 SS（样本位数）；PB3 的 [4:0] 是 CXT；PB4 是 CA（声道分配）
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:395-402][参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1692-1699]。
// DRM：PB1 的 [2:0] 是 EOTF，PB2 的 [2:0] 是静态元数据类型
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1816-1817]。
#define HRX_CTRL_AUDIF_PH2_1        0x1240u // [7:0] 版本、[15:8] 长度
#define HRX_CTRL_AUDIF_PB3_0        0x1244u // PB0（校验和）～PB3
#define HRX_CTRL_AUDIF_PB7_4        0x1248u // PB4～PB7
#define HRX_CTRL_DRMIF_PH2_1        0x12A0u // [7:0] 版本、[15:8] 长度
#define HRX_CTRL_DRMIF_PB3_0        0x12A4u // PB0（校验和）～PB3
// HDCP 1.4 状态：[1:0] 认证状态机（0 B0 未认证、1 B1 计算中、2 B2 已认证、3 B3 更新 Ri），bit8 解密开着
// [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:3956-3990]；厂商驱动的四种状态：[1:0] 为 0 关闭、1 认证中、
// 2 或 3 时 bit8 为 1 已认证、否则认证失败
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx_hdcp.c:280-290]。
#define HRX_CTRL_HDCP14_STATUS      0x02B8u
#define HRX_CTRL_HDCP14_STATE_MASK  0x00000003u // [1:0] auth_curstate
#define HRX_CTRL_HDCP14_DECRYPT_ON  0x00000100u // bit8 hdcp14_decrypt_on
// HDCP 2 状态：bit0 已解密、bit4 选的是 HDCP 2（0 为 HDCP 1.4）[参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:4292-4330]。
#define HRX_CTRL_HDCP2_STATUS       0x02F4u
#define HRX_CTRL_HDCP2_DECRYPTED    0x00000001u // bit0 hdcp2_decrypted
#define HRX_CTRL_HDCP2_TYPE_SEL     0x00000010u // bit4 hdcp2_type_sel_sts
// HDCP 中断状态（只读；驱动不打开、不清除这一组中断，读到的是复位以来置过的位）
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:466-471]
// [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:14412]。
#define HRX_CTRL_HDCP_INT_STATUS    0x50D0u
// 字符误码计数（CED_DYN_STATUS1 的 [14:0] 通道 0、[30:16] 通道 1，CED_DYN_STATUS2 的 [14:0] 通道 2）：
// 帧 DMA 打开时写 CED_DYN_CONTROL 清零，读数是那之后的累计
// [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:7156-7192]。
#define HRX_CTRL_CED_DYN_STATUS1    0x0770u
#define HRX_CTRL_CED_DYN_STATUS2    0x0774u
#define HRX_CTRL_CED_COUNT_MASK     0x00007FFFu // 每个通道 15 位
// 解扰状态：bit4 检测到加扰、bit0 解扰器已同步 [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:3472-3500]。
#define HRX_CTRL_DESCRAND_STATUS    0x0218u
#define HRX_CTRL_DESCRAND_SCRAMBLED 0x00000010u // bit4 scramb_det_sts
#define HRX_CTRL_DESCRAND_SYNC      0x00000001u // bit0 descrand_sync_st

// ---- 接收控制器：音频与 ACR 包（HRX-CAP-AUD-SRC）----
// 偏移与位的依据：docs/external/rk3588-hdmirx/registers.md 的"音频"一节与"控制与状态寄存器"
// 表；[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:75-85]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:181-210]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:235-237]。
// 接收控制器的寄存器没有写使能位（registers.md"访问规则"）：GLOBAL_SWENABLE 与
// AUDIO_PROC_CONFIG0 承载多个子模块的使能，改音频位用读、改、写；FIFO 的控制与门限是
// 音频专用的整字寄存器，照两份 Linux 驱动整字直写。
#define HRX_CTRL_GLOBAL_SWENABLE       0x0024u // bit9 AUDIO_ENABLE：音频输出（含音频 FIFO 与 I2S）
#define HRX_CTRL_AUDIO_ENABLE_MASK     0x00000200u  // GLOBAL_SWENABLE bit9
#define HRX_CTRL_AUDIO_FIFO_CONFIG     0x0460u // bit0 AFIFO_FILL_RESTART（本模块不写）
#define HRX_CTRL_AUDIO_FIFO_CONTROL    0x0464u // bit0 AFIFO_INIT_P：写 1 再写 0 重新初始化 FIFO
#define HRX_CTRL_AUDIO_FIFO_THR_PASS   0x0468u // [7:0]：水位达到门限通过的条件（主线写 128）
#define HRX_CTRL_AUDIO_FIFO_THR        0x046Cu // [25:16] 低门限、[9:0] 高门限
#define HRX_CTRL_AUDIO_FIFO_MUTE_THR   0x0470u // [25:16] 静音低门限、[9:0] 静音高门限
#define HRX_CTRL_AUDIO_FIFO_STATUS2    0x0478u // [15:0] 水位、bit24 上溢、bit25 下溢
#define HRX_CTRL_AUDIO_PROC_CONFIG0    0x0480u // bit1 I2S_EN：I2S 输出
#define HRX_CTRL_I2S_EN_MASK           0x00000002u  // AUDIO_PROC_CONFIG0 bit1
// 音频处理状态（只读）：[20:17] AUD_SAMPLE_PRESENT 是音频样本包四个子包的"有样本"位，[16:13]
// AUD_SAMPLE_FLAT 是对应的"平样本"位（样本包标为没有有效音频数据）。厂商驱动每轮音频工作读平样本位
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:229-231]
// [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3916-3917]。
// 本模块只读它写进就绪结论，用来区分"信号源送来的是平样本"与其它情形，不据它改 I2S_EN。
#define HRX_CTRL_AUDIO_PROC_STATUS1    0x0490u
#define HRX_CTRL_AUD_SAMPLE_PRESENT_SHIFT 17u
#define HRX_CTRL_AUD_SAMPLE_PRESENT_MASK  0x001E0000u  // [20:17]
#define HRX_CTRL_AUD_SAMPLE_FLAT_SHIFT    13u
#define HRX_CTRL_AUD_SAMPLE_FLAT_MASK     0x0001E000u  // [16:13]
#define HRX_CTRL_ACR_PH2_1            0x1100u // ACR 包头（先读它，下面两个包体寄存器的内容才更新）
#define HRX_CTRL_ACR_PB3_0             0x1104u // CTS：字节反转后的 [19:0]
#define HRX_CTRL_ACR_PB7_4             0x1108u // N：字节反转后的 [27:8] 右移 8
// 门限取值与布局（registers.md"音频"第 3、4 步；主线 snps_hdmirx.c 的 hdmirx_audio_setup）：
// 目标水位 = 门限通过值 × 4（hrx_calc.h 的 HRX_AUD_FIFO_TARGET 512）。
#define HRX_AUDIO_THR_PASS_VALUE       128u
#define HRX_AUDIO_THR_LOW_SHIFT        16u
#define HRX_AUDIO_THR_LOW_VALUE        0x20u
#define HRX_AUDIO_THR_HIGH_VALUE       0x160u
#define HRX_AUDIO_MUTE_THR_LOW_VALUE   0x8u
#define HRX_AUDIO_MUTE_THR_HIGH_VALUE  0x178u
// FIFO 重新初始化写 1 与写 0 之间的等待（主线 usleep_range(200, 210)，这里忙等 200 µs）。
#define HRX_AUDIO_FIFO_INIT_WAIT_US    200u

// CRU：CLK_HDMIRX_AUD 的四个寄存器与 AUPLL 的读数（[HRX-CAP-AUD] 的"接收控制器的音频"）。
// AUPLL_CON0～CON2 是 CRU 的 PLL_CON(96) 起、每 4 字节一个
// [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:663-670]；
// 布局见 TRM 第一册 CRU 文本 CLKSEL_CON138～140（ext-src/rk3588-trm/text/part1-ch02-cru.txt:6792 起）
// 与 CRU_GATE_CON61（同文件 12758 行起）。带写使能的寄存器高 16 位是写使能、低 16 位是值；
// 三个门控与 I2S7 的门控共用"位 1 = 门关"（本文件上方"CRU 门控位"）。
#define HRX_CRU_CLKSEL_138  0x528u  // CLKSEL_CON(138)：bit8 源（0 GPLL、1 AUPLL）、[7:0] 分频码
#define HRX_CRU_CLKSEL_139  0x52Cu  // CLKSEL_CON(139)：[31:16] 分子、[15:0] 分母，不带写使能
#define HRX_CRU_CLKSEL_140  0x530u  // CLKSEL_CON(140)：bit0 选直接源（0）或小数分频（1）
#define HRX_CRU_CLKGATE_61  0x8F4u  // CLKGATE_CON(61)：bit12～14 音频三个门控
#define HRX_CRU_AUPLL_CON0  0x180u  // AUPLL_CON0：[9:0] m
#define HRX_CRU_AUPLL_CON1  0x184u  // AUPLL_CON1：[5:0] p、[8:6] s
#define HRX_CRU_AUPLL_CON2  0x188u  // AUPLL_CON2：[15:0] k（bit15 为 1 时是负小数）

// ---- 接收控制器：信号变化、拔出与数据通路复位（HRX-CAP-CTRL-SIG）----
// 中断组的状态与清除寄存器：每组三个偏移，状态在第一个、屏蔽在第二个、清除在第三个
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:337,349,350,359,361,367,369,389,394,397]
#define HRX_CTRL_MAINUNIT_0_INT_STATUS 0x5010u // MAINUNIT_0 的状态
#define HRX_CTRL_MAINUNIT_0_INT_MASK_N  0x5014u // MAINUNIT_0 的屏蔽（1 = 屏蔽该事件）
#define HRX_CTRL_MAINUNIT_0_INT_CLEAR  0x5018u // MAINUNIT_0 的清除
#define HRX_CTRL_MAINUNIT_2_INT_STATUS 0x5030u // MAINUNIT_2 的状态
#define HRX_CTRL_MAINUNIT_2_INT_CLEAR  0x5038u // MAINUNIT_2 的清除
#define HRX_CTRL_AVPUNIT_0_INT_STATUS  0x5040u // AVPUNIT_0 的状态
#define HRX_CTRL_AVPUNIT_0_INT_CLEAR   0x5048u // AVPUNIT_0 的清除
#define HRX_CTRL_PKT_2_INT_STATUS      0x50A0u // PKT_2 的状态
#define HRX_CTRL_PKT_2_INT_CLEAR       0x50A8u // PKT_2 的清除
#define HRX_CTRL_SCDC_INT_STATUS       0x50C0u // SCDC 的状态
#define HRX_CTRL_SCDC_INT_CLEAR        0x50C8u // SCDC 的清除
// 信号变化的状态位（读后写对应的清除寄存器）：MAINUNIT_0 的 bit4（TMDSQPCLK_LOCKED_CHG）
// 与 bit5（TMDSQPCLK_OFF_CHG）、MAINUNIT_2 的 bit1（TMDSVALID_STABLE_CHG）、AVPUNIT_0 的
// bit20～22（三个通道的动态误码计数）。SCDC 的 bit2 是 TMDS 配置变化，PKT_2 的 bit11 是
// 收到 AVI 信息帧。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:337,349,350,359,361,367,369,389,394,397]
#define HRX_CTRL_MU0_TMDSCLK_LOCKED_CHG 0x00000010u // MAINUNIT_0 bit4
#define HRX_CTRL_MU0_TMDSCLK_OFF_CHG    0x00000020u // MAINUNIT_0 bit5
#define HRX_CTRL_MU2_TMDSVALID_CHG      0x00000002u // MAINUNIT_2 bit1
#define HRX_CTRL_AVP0_CED_CNT0          0x00100000u // AVPUNIT_0 bit20
#define HRX_CTRL_AVP0_CED_CNT1          0x00200000u // AVPUNIT_0 bit21
#define HRX_CTRL_AVP0_CED_CNT2          0x00400000u // AVPUNIT_0 bit22
#define HRX_CTRL_SCDC_TMDS_CONFIG_CHG   0x00000004u // SCDC bit2
#define HRX_CTRL_PKT2_AVIIF             0x00000800u // PKT_2 bit11

// 信号变化的状态位的合并掩码（线程写日志时说明是哪一位）：bit0 是 MAINUNIT_0 的
// TMDSQPCLK_LOCKED_CHG，bit1 是它的 TMDSQPCLK_OFF_CHG，bit2 是 MAINUNIT_2 的
// TMDSVALID_STABLE_CHG，bit3～5 是 AVPUNIT_0 的三个通道的动态误码计数。
#define HRX_SIG_CHG_TMDSCLK_LOCKED 0x00000001u
#define HRX_SIG_CHG_TMDSCLK_OFF    0x00000002u
#define HRX_SIG_CHG_TMDSVALID      0x00000004u
#define HRX_SIG_CHG_CED_CNT0       0x00000008u
#define HRX_SIG_CHG_CED_CNT1       0x00000010u
#define HRX_SIG_CHG_CED_CNT2       0x00000020u
#define HRX_SIG_CHG_TIMING_DIFF    0x00000040u // 时序读数与锁定时不同

// CRU 的软复位寄存器 SOFTRST_CON(61)：bit9 是接收控制器的 axi 复位，bit10 是 apb，
// bit11 是 ref。CRU 的写是高 16 位为写使能、低 16 位为写入值。
#define HRX_CRU_SOFTRST_61   0xAF4u
#define HRX_CRU_RST_AXI_MASK 0x0200u // bit9

// 数据通路的复位请求：锁定后写一次，复位数据通路（GLOBAL_SWRESET_REQUEST 的 bit12）。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:75]
#define HRX_CTRL_GLOBAL_SWRESET_REQUEST 0x0020u
#define HRX_CTRL_DATAPATH_SWRESETREQ     0x00001000u // bit12

// 同步极性的覆盖：VIDEO_CONFIG2 的 bit19、18 是场同步极性的覆盖值与使能，bit17、16 是
// 行同步极性的覆盖值与使能；DMA_CONFIG6 的 bit5、4 是行同步与场同步的翻转使能。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:172]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:296,298,299]
#define HRX_CTRL_VIDEO_CONFIG2        0x042Cu
#define HRX_CTRL_VPROC_VSYNC_POL_OVR_VALUE 0x00080000u // bit19
#define HRX_CTRL_VPROC_VSYNC_POL_OVR_EN    0x00040000u // bit18
#define HRX_CTRL_VPROC_HSYNC_POL_OVR_VALUE 0x00020000u // bit17
#define HRX_CTRL_VPROC_HSYNC_POL_OVR_EN    0x00010000u // bit16
#define HRX_CTRL_VPROC_POL_OVR_MASK        0x000F0000u // 四个位的合集
#define HRX_CTRL_VPROC_POL_OVR_EN_MASK    0x00050000u // 两个使能位（bit18、bit16）
#define HRX_CTRL_DMA_CONFIG6          0x4414u
#define HRX_CTRL_HSYNC_TOGGLE_EN       0x00000020u // bit5
#define HRX_CTRL_VSYNC_TOGGLE_EN       0x00000010u // bit4
#define HRX_CTRL_SYNC_TOGGLE_MASK      0x00000030u

// ---- 接收控制器：帧 DMA 的配置、开始与中断（HRX-CAP-FDMA-DMA）----
// 偏移与位的依据：docs/external/rk3588-hdmirx/registers.md 的"帧 DMA 与 EDID 寄存器"表与
// "帧 DMA"一节；位名与逐位说明见 TRM 第 25.4.3 节（DMA_CONFIG1 在 PDF 第 3071 页，
// CONFIG4 在 3072～3073 页，CONFIG6 在 3073～3074 页，CONFIG7 在 3074 页，STATUS1 在 3075
// 页，STATUS6～STATUS7 在 3077 页，STATUS10 在 3078 页）
// [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:11486-12142]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:277-331]。
// DMA_CONFIG6、DMA_STATUS10 与它们的两个位（HRX_CTRL_DMA_CONFIG6 的两个翻转使能、
// HRX_CTRL_HDMIRX_LOCK_MASK）已在上文定义，这里不重复。
#define HRX_CTRL_CED_DYN_CONTROL  0x076Cu // 开始采集时写 1（CED 的动态误码检查，registers.md"控制与状态寄存器"表）
#define HRX_CTRL_DMA_CONFIG1      0x4400u // [31:28] UV_WID、[27:24] Y_WID、[15:12] 存储格式、0 ABANDON_EN
#define HRX_CTRL_DMA_CONFIG2      0x4404u // [31:0]：Y 平面（或 BGR24 唯一平面）的逻辑地址
#define HRX_CTRL_DMA_CONFIG3      0x4408u // [31:0]：UV 平面的逻辑地址；RGB 时与 Y 相同
#define HRX_CTRL_DMA_CONFIG4      0x440Cu // DMA 中断的打开位，七个掩码见下
#define HRX_CTRL_DMA_CONFIG5      0x4410u // 写 0xFFFFFFFF 清 DMA 中断（写清除寄存器）
#define HRX_CTRL_DMA_CONFIG7      0x4418u // [31:16] 行标志行号、[11:0] 锁定帧数
#define HRX_CTRL_DMA_STATUS1      0x4430u // DMA 中断的状态，位同 DMA_CONFIG4
#define HRX_CTRL_DMA_STATUS6      0x4444u // 总线错误时最后一笔 AXI 写的地址（awaddr[31:0]）
#define HRX_CTRL_DMA_STATUS7      0x4448u // 总线错误时最后一笔 AXI 写的属性（Awvalid、Awlen 等）
// DMA_CONFIG4 的七个中断打开位（位名与主线一致；bit3 timing_mismatch、bit4 false_frame_end
// 两个中断主线不打开，本模块也不打开，[HRX-CAP-FDMA] 的"中断与 DPC"）。
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:287-295]
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1652-1666]
#define HRX_CTRL_DMA_INT_BUS_ERROR       0x00000001u // bit0 hdmirx_axi_error_int_en
#define HRX_CTRL_DMA_INT_FIFO_UNDERFLOW  0x00000002u // bit1 fifo_underflow_int_en
#define HRX_CTRL_DMA_INT_FIFO_OVERFLOW   0x00000004u // bit2 fifo_overflow_int_en
#define HRX_CTRL_DMA_INT_AXI_UNFINISH    0x00000020u // bit5 last_frame_axi_unfinish_int_en
#define HRX_CTRL_DMA_INT_LOCK_DISABLE    0x00000040u // bit6 hdmirx_lock_disable_int_en
#define HRX_CTRL_DMA_INT_DMA_IDLE        0x00000080u // bit7 hdmirx_dma_idle_int_en
#define HRX_CTRL_DMA_INT_LINE_FLAG       0x00000100u // bit8 line_flag_int_en
#define HRX_CTRL_DMA_INT_OPEN_MASK       0x000001E7u // 主线打开的七位（bit0、1、2、5、6、7、8）
// DMA_CONFIG1 的字段：UV_WID、Y_WID 的取值是主线写的 1 与 2（AXI DMA 的组件号），ABANDON_EN
// 置 1（失锁时硬件把输入当无效数据丢弃）。[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c]
#define HRX_CTRL_DMA_UV_WID_SHIFT   28u
#define HRX_CTRL_DMA_UV_WID_MASK    0xF0000000u
#define HRX_CTRL_DMA_UV_WID_VALUE   1u
#define HRX_CTRL_DMA_Y_WID_SHIFT    24u
#define HRX_CTRL_DMA_Y_WID_MASK     0x0F000000u
#define HRX_CTRL_DMA_Y_WID_VALUE    2u
#define HRX_CTRL_DMA_STORE_SHIFT    12u
#define HRX_CTRL_DMA_STORE_MASK     0x0000F000u
#define HRX_CTRL_DMA_ABANDON_EN     0x00000001u
// DMA_CONFIG6 的 HDMIRX_DMA_EN（bit1）与 uv_swap_en（bit9，主线叫 RB_SWAP_EN）：4:2:2 清 0、
// 其余置 1（registers.md"帧 DMA"；TRM 表 25-17 写"格式为 YCbCr422 时置 0，其余置 1"，PDF 第 3129 页）。
#define HRX_CTRL_DMA_EN_MASK        0x00000002u
#define HRX_CTRL_DMA_UV_SWAP_MASK   0x00000200u
// DMA_CONFIG7 的字段：行标志行号在 [31:16]，锁定帧数主线写 2（连续 2 帧有效才收）
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1638-1645]。
#define HRX_CTRL_DMA_LINE_FLAG_SHIFT  16u
#define HRX_CTRL_DMA_LINE_FLAG_MASK   0xFFFF0000u
#define HRX_CTRL_DMA_LOCK_FRAME_MASK  0x00000FFFu
#define HRX_CTRL_DMA_LOCK_FRAME_VALUE 2u

// "配置与开始"第 1 步的三个写值（[HRX-CAP-FDMA] 的"配置与开始"；与主线 hdmirx_dma_config
// 的写法相同）。参数取 HRX_FRAME_LAYOUT 的对应字段（标量，主机单测不需要整个布局结构）。
// DMA_CONFIG1 整字写：UV_WID 1、Y_WID 2、存储格式按布局、ABANDON_EN 1。其余字段
// （dummy_value、alpha_value、padding 位置）只在 10 位与 RGBA/ARGB 存储时用，本模块不用
// （TRM 25.4.3，PDF 第 3071 页）。
static __inline uint32_t HrxDmaConfig1Word(uint32_t StoreFormat)
{
    return (HRX_CTRL_DMA_UV_WID_VALUE << HRX_CTRL_DMA_UV_WID_SHIFT) |
           (HRX_CTRL_DMA_Y_WID_VALUE << HRX_CTRL_DMA_Y_WID_SHIFT) |
           ((StoreFormat & 0xFu) << HRX_CTRL_DMA_STORE_SHIFT) |
           HRX_CTRL_DMA_ABANDON_EN;
}
// DMA_CONFIG6 读改写 uv_swap_en（bit9）：4:2:2 清 0，其余置 1；其余位（两个翻转使能、
// HDMIRX_DMA_EN）由各自的调用改，本函数不动。
static __inline uint32_t HrxDmaConfig6Update(uint32_t Cur, uint32_t UvSwapEn)
{
    return (Cur & ~HRX_CTRL_DMA_UV_SWAP_MASK) |
           ((UvSwapEn != 0u) ? HRX_CTRL_DMA_UV_SWAP_MASK : 0u);
}
// DMA_CONFIG7 整字写：行标志行号在 [31:16]，锁定帧数 2 在 [11:0]。
static __inline uint32_t HrxDmaConfig7Word(uint32_t LineFlag)
{
    return ((LineFlag & 0xFFFFu) << HRX_CTRL_DMA_LINE_FLAG_SHIFT) | HRX_CTRL_DMA_LOCK_FRAME_VALUE;
}
