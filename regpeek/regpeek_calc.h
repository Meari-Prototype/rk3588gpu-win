// regpeek_calc.h：只读寄存器读取驱动的纯函数与数据表——窗口表、读 HDMI 控制器前的判定表、请求检查与判定求值。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HLP-DIAG
//
// 编译约束：不引用 ntddk.h / wdf.h，内核（regpeek/rk3588regpeek.c）与主机单测（test/hosttest_regpeek.c）编同一份；
// 全部 static __inline 或 static const，只做判定与查表，不做任何 I/O。
//
// 判定表每一位的出处（文档里带行号，代码里只写文件名与符号名）：
//   PD_VO1 的上电状态：ref/linux/soc/pm-domains.c 的 rk3588_pm_domains 里 RK3588_PD_VO1 的 repair_status_mask
//     为 BIT(18)，rk3588_pmu 的 repair_status_offset 为 0x290，rockchip_pmu_domain_is_on 按 1 表示已上电读它。
//   VO1 的空闲状态：同一行的 idle 位为 BIT(16)，同文件 rk3588_pmu 的 idle_offset 为 0x120，
//     rockchip_pmu_domain_is_idle 按 (val & idle_mask) == idle_mask 判“空闲”。
//   三项时钟门，门控位 1 表示关：
//     VO1 行：CLKGATE_CON59 的 bit2、bit4、bit9，即 ref/linux/soc/clk-rk3588.c 的 HCLK_VO1_ROOT、PCLK_VO1_ROOT
//     与 HCLK_VO1 三项；三位全 0 才算开。GPU 驱动显示模块的 VO1 行判定（RKG_DISP_CRU_GATE59_VO1_BITS）取同样三位。
//     两个控制器：同一文件的 PCLK_HDMITX0、PCLK_HDMITX1 两项。
//   两个 APB 复位：ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c 的 rk3588_register_offset
//     里 SRST_P_HDMITX0、SRST_P_HDMITX1 两项（RK3588_CRU_RESET_OFFSET 的偏移是 reg * 16 + bit，基址再加 0x0A00），
//     复位位 1 表示复位中；复位 ID 的定义在 include/dt-bindings/reset/rockchip,rk3588-cru.h。
//   USB-DP PHY0 的 PMA 窗口：基址是 ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi
//     的 usbdp_phy0 节点（phy@fed80000）加 phy-rockchip-usbdp.c 的 UDPHY_PMA（0x8000），长度到同一文件
//     rk_udphy_pma_regmap_cfg 的 max_register（0x20dc）那个字为止。读前的四项与 usbc/phy_calc.h 的
//     UsbcPhyPmaSkipReason 相同：两个门是 clk-rk3588.c 的 CLK_USBDP_PHY0_IMMORTAL 与 PCLK_USBDPPHY0，两个复位是
//     rst-rk3588.c 的 SRST_USBDP_COMBO_PHY0_PCS 与 SRST_P_USBDPPHY0。
#pragma once

#include "regpeek_ioctl.h"

// ---- 窗口表 ---------------------------------------------------------------------------------------------------------
// CRU 与 PMU1 的基址与长度与 GPU 驱动的 0x811 READ_PHYS 相同（PMU1 0x400、CRU 0x1000）。两个 HDMI 控制器各 0x20000。
// 两个 I2S 控制器的基址与长度取设备树两个节点的 reg：ref/linux/soc/rk3588-base.dtsi 的 i2s@fddf0000 与
// ref/linux/soc/rk3588-extra.dtsi 的 i2s@fddf4000，各 0x1000。两个节点都写 power-domains = RK3588_PD_VO1，
// 与 HDMI 控制器同一个电源域。
// Kind 为普通窗口时直接读；为 HDMI 窗口时先查整段是否覆盖不读的偏移，再核对下面判定表的七项，整段越过
// CMU_STATUS 时再核对控制器的时钟，全部满足才读（见本文件末尾“HDMI 控制器窗口里不读的偏移与时钟”一节）；
// 为 I2S 窗口时核对判定表前三项与本控制器的 HCLK 门、HCLK 复位，全部满足才读（见“I2S 控制器自己的两项”一节）；
// 为 USB-DP PHY 窗口时核对 PHY0 的两个时钟门与两个 APB 复位，全部满足才读（见“USB-DP PHY0 的 PMA 窗口”一节）。
// 本驱动没有写入口。
#define REGPEEK_WINDOW_COUNT       7u
#define REGPEEK_WINDOW_NONE        0xFFFFFFFFu

#define REGPEEK_WINDOW_KIND_PLAIN  0u   // 直接读，读前不核对判定表
#define REGPEEK_WINDOW_KIND_HDMI   1u   // 读前必须核对判定表
#define REGPEEK_WINDOW_KIND_I2S    2u   // 读前核对判定表前三项与本控制器的 HCLK 门、HCLK 复位
#define REGPEEK_WINDOW_KIND_UDPHY  3u   // 读前核对 USB-DP PHY0 的两个时钟门与两个 APB 复位

#define REGPEEK_CRU_BASE           0xFD7C0000u
#define REGPEEK_CRU_LENGTH         0x00001000u
#define REGPEEK_PMU1_BASE          0xFD8D8000u
#define REGPEEK_PMU1_LENGTH        0x00000400u
#define REGPEEK_HDMI0_BASE         0xFDE80000u
#define REGPEEK_HDMI1_BASE         0xFDEA0000u
#define REGPEEK_HDMI_LENGTH        0x00020000u
#define REGPEEK_I2S5_BASE          0xFDDF0000u
#define REGPEEK_I2S6_BASE          0xFDDF4000u
#define REGPEEK_I2S_LENGTH         0x00001000u
#define REGPEEK_UDPHY0_PMA_BASE    0xFED88000u   // PHY0 基址 0xFED80000 + PMA 的 0x8000
#define REGPEEK_UDPHY0_PMA_LENGTH  0x000020E0u   // 最后一个寄存器在 +0x20DC，到它的末尾为止

typedef struct _REGPEEK_WINDOW {
  uint64_t    Base;      // 窗口第一个字节的物理地址
  uint32_t    Length;    // 窗口字节数
  uint32_t    Kind;      // REGPEEK_WINDOW_KIND_*
  const char *Name;      // 日志与文档里用的英文名
} REGPEEK_WINDOW;

static const REGPEEK_WINDOW RegpeekWindows[REGPEEK_WINDOW_COUNT] = {
  { (uint64_t)REGPEEK_CRU_BASE,  REGPEEK_CRU_LENGTH,  REGPEEK_WINDOW_KIND_PLAIN, "CRU"   },
  { (uint64_t)REGPEEK_PMU1_BASE, REGPEEK_PMU1_LENGTH, REGPEEK_WINDOW_KIND_PLAIN, "PMU1"  },
  { (uint64_t)REGPEEK_HDMI0_BASE, REGPEEK_HDMI_LENGTH, REGPEEK_WINDOW_KIND_HDMI, "HDMI0" },
  { (uint64_t)REGPEEK_HDMI1_BASE, REGPEEK_HDMI_LENGTH, REGPEEK_WINDOW_KIND_HDMI, "HDMI1" },
  { (uint64_t)REGPEEK_I2S5_BASE, REGPEEK_I2S_LENGTH,  REGPEEK_WINDOW_KIND_I2S,   "I2S5"  },
  { (uint64_t)REGPEEK_I2S6_BASE, REGPEEK_I2S_LENGTH,  REGPEEK_WINDOW_KIND_I2S,   "I2S6"  },
  { (uint64_t)REGPEEK_UDPHY0_PMA_BASE, REGPEEK_UDPHY0_PMA_LENGTH, REGPEEK_WINDOW_KIND_UDPHY, "UDPHY0-PMA" },
};

// 窗口名；下标越界时返回 "none"。
static __inline const char *
RegpeekWindowName (uint32_t Window)
{
  if (Window >= REGPEEK_WINDOW_COUNT) {
    return "none";
  }
  return RegpeekWindows[Window].Name;
}

// 窗口是不是 HDMI 控制器：这类窗口读之前要核对判定表。
static __inline int
RegpeekWindowIsHdmi (uint32_t Window)
{
  return (Window < REGPEEK_WINDOW_COUNT) && (RegpeekWindows[Window].Kind == REGPEEK_WINDOW_KIND_HDMI);
}

// 窗口是不是 I2S 控制器：这类窗口读之前要核对判定表前三项与本控制器自己的两项。
static __inline int
RegpeekWindowIsI2s (uint32_t Window)
{
  return (Window < REGPEEK_WINDOW_COUNT) && (RegpeekWindows[Window].Kind == REGPEEK_WINDOW_KIND_I2S);
}

// 窗口是不是 USB-DP PHY0 的 PMA：这类窗口读之前要核对 PHY0 的两个时钟门与两个 APB 复位。
static __inline int
RegpeekWindowIsUdphy (uint32_t Window)
{
  return (Window < REGPEEK_WINDOW_COUNT) && (RegpeekWindows[Window].Kind == REGPEEK_WINDOW_KIND_UDPHY);
}

// 请求的窗口检查。返回 REGPEEK_REFUSE_*，合法时返回 REGPEEK_REFUSE_NONE 并把窗口下标写进 Window。
// 检查顺序固定：字数、对齐、落在哪个窗口、是否跨出窗口末尾。整段不在任何窗口内与跨出末尾分开报，
// 因为前者是地址写错，后者是字数写错。
static __inline uint32_t
RegpeekCheckRequest (uint64_t Address, uint32_t Count, uint32_t *Window)
{
  uint32_t index;
  uint64_t end;

  *Window = REGPEEK_WINDOW_NONE;
  if (Count == 0u || Count > REGPEEK_MAX_WORDS) {
    return REGPEEK_REFUSE_COUNT;
  }
  if ((Address & 3u) != 0u) {
    return REGPEEK_REFUSE_UNALIGNED;
  }
  end = Address + (uint64_t)Count * 4u;
  for (index = 0u; index < REGPEEK_WINDOW_COUNT; index++) {
    const REGPEEK_WINDOW *window = &RegpeekWindows[index];
    uint64_t windowEnd = window->Base + (uint64_t)window->Length;

    if (Address < window->Base || Address >= windowEnd) {
      continue;
    }
    if (end > windowEnd) {
      return REGPEEK_REFUSE_CROSS;
    }
    *Window = index;
    return REGPEEK_REFUSE_NONE;
  }
  return REGPEEK_REFUSE_OUTSIDE;
}

// ---- 读 HDMI 控制器前的判定表 ---------------------------------------------------------------------------------------
// 两项 PMU1、三项时钟门、两项 APB 复位，共七项。读两个 HDMI 窗口前七项都要满足；读两个 I2S 窗口前只核对
// 前三项，另加 I2S 控制器自己的两项（见下文）。时钟门与复位位为 1 时不能读控制器。
#define REGPEEK_CHECK_VO1_POWER      0u
#define REGPEEK_CHECK_VO1_IDLE       1u
#define REGPEEK_CHECK_VO1_CLK        2u
#define REGPEEK_CHECK_HDMITX0_CLK    3u
#define REGPEEK_CHECK_HDMITX1_CLK    4u
#define REGPEEK_CHECK_HDMITX0_RESET  5u
#define REGPEEK_CHECK_HDMITX1_RESET  6u

// CRU 的偏移：CLKSEL_CON(n) = 0x300 + 4n，CLKGATE_CON(n) = 0x800 + 4n，SOFTRST_CON(n) = 0xA00 + 4n。
#define REGPEEK_CRU_CLKSEL_CON(n)    (0x300u + 4u * (n))
#define REGPEEK_CRU_CLKGATE_CON(n)   (0x800u + 4u * (n))
#define REGPEEK_CRU_SOFTRST_CON(n)   (0xA00u + 4u * (n))

// VO1 行的三个时钟门：CLKGATE_CON59 的 bit2 hclk_vo1_root、bit4 pclk_vo1_root、bit9 hclk_vo1。
#define REGPEEK_CRU_GATE59_VO1_BITS  ((1u << 2) | (1u << 4) | (1u << 9))

typedef struct _REGPEEK_CHECK_DEF {
  uint32_t    Address;   // 寄存器的物理地址
  uint32_t    Mask;      // 参与判定的位
  uint32_t    Want;      // 这些位要求的取值
  uint32_t    Reason;    // 不满足时的拒绝原因
  const char *Name;      // 寄存器名，日志与脚本的拒绝行用它
} REGPEEK_CHECK_DEF;

static const REGPEEK_CHECK_DEF RegpeekChecks[REGPEEK_CHECK_COUNT] = {
  { REGPEEK_PMU1_BASE + 0x290u,                 1u << 18, 1u << 18, REGPEEK_REFUSE_PD_VO1,            "PMU1_STATUS"   },
  { REGPEEK_PMU1_BASE + 0x120u,                 1u << 16, 0u,       REGPEEK_REFUSE_VO1_NOT_IDLE,      "PMU1_IDLE"     },
  { REGPEEK_CRU_BASE + REGPEEK_CRU_CLKGATE_CON(59),  REGPEEK_CRU_GATE59_VO1_BITS, 0u, REGPEEK_REFUSE_VO1_CLK_GATED, "CLKGATE_CON59" },
  { REGPEEK_CRU_BASE + REGPEEK_CRU_CLKGATE_CON(60),  1u << 11, 0u,  REGPEEK_REFUSE_HDMITX0_CLK_GATED, "CLKGATE_CON60" },
  { REGPEEK_CRU_BASE + REGPEEK_CRU_CLKGATE_CON(61),  1u << 2,  0u,  REGPEEK_REFUSE_HDMITX1_CLK_GATED, "CLKGATE_CON61" },
  { REGPEEK_CRU_BASE + REGPEEK_CRU_SOFTRST_CON(60),  1u << 11, 0u,  REGPEEK_REFUSE_HDMITX0_IN_RESET,  "SOFTRST_CON60" },
  { REGPEEK_CRU_BASE + REGPEEK_CRU_SOFTRST_CON(61),  1u << 2,  0u,  REGPEEK_REFUSE_HDMITX1_IN_RESET,  "SOFTRST_CON61" },
};

// 按判定表的顺序取一项的定义；下标越界时返回最后一项，调用方先判下标。
static __inline const REGPEEK_CHECK_DEF *
RegpeekCheckAt (uint32_t Index)
{
  if (Index >= REGPEEK_CHECK_COUNT) {
    Index = REGPEEK_CHECK_COUNT - 1u;
  }
  return &RegpeekChecks[Index];
}

// 把判定表前 Count 项的原值按表的顺序核对（Count 大于七时按七）。全部满足返回 -1，否则返回第一个不满足的项的下标。
static __inline int
RegpeekFirstFailedOf (const uint32_t *Values, uint32_t Count)
{
  uint32_t index;

  if (Count > REGPEEK_CHECK_COUNT) {
    Count = REGPEEK_CHECK_COUNT;
  }
  for (index = 0u; index < Count; index++) {
    if ((Values[index] & RegpeekChecks[index].Mask) != RegpeekChecks[index].Want) {
      return (int)index;
    }
  }
  return -1;
}

// 把七个原值按判定表的顺序核对。全部满足返回 -1，否则返回第一个不满足的项的下标。
static __inline int
RegpeekFirstFailedCheck (const uint32_t *Values)
{
  return RegpeekFirstFailedOf(Values, REGPEEK_CHECK_COUNT);
}

// ---- I2S 控制器自己的两项 -------------------------------------------------------------------------------------------
// I2S5、I2S6 与 HDMI 控制器同属 PD_VO1，寄存器经 hclk_vo1 下的 HCLK 访问。读 I2S 窗口前先核对判定表前三项
// （PD_VO1 已上电、VO1 不在空闲、VO1 行的三个时钟门开），再核对本控制器的 HCLK 门与 HCLK 域复位：
//   HCLK 门：ref/linux/soc/clk-rk3588.c 的 HCLK_I2S5_8CH（CLKGATE_CON62 bit12）、HCLK_I2S6_8CH（CLKGATE_CON63 bit3），
//     父时钟都是 hclk_vo1。
//   HCLK 域复位：ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c 的 SRST_H_I2S5_8CH（SOFTRST_CON62
//     bit12）、SRST_H_I2S6_8CH（SOFTRST_CON63 bit3）。
// Linux 的 rockchip_i2s_tdm 先开 hclk 再访问寄存器，关 hclk 之前把 regmap 切成只用缓存、不再访问寄存器。
// 两项都是门控位或复位位为 1 时不能读控制器。
#define REGPEEK_CHECK_VO1_COMMON_COUNT  3u   // 判定表前三项是 VO1 域与 VO1 行的公共项，I2S 窗口同样核对
#define REGPEEK_I2S_OWN_CHECK_COUNT     2u

// 行的先后与窗口表里 I2S5、I2S6 的先后相同；每行先 HCLK 门、后 HCLK 复位。
static const REGPEEK_CHECK_DEF RegpeekI2sChecks[2][REGPEEK_I2S_OWN_CHECK_COUNT] = {
  {
    { REGPEEK_CRU_BASE + REGPEEK_CRU_CLKGATE_CON(62), 1u << 12, 0u, REGPEEK_REFUSE_I2S_HCLK_GATED, "CLKGATE_CON62" },
    { REGPEEK_CRU_BASE + REGPEEK_CRU_SOFTRST_CON(62), 1u << 12, 0u, REGPEEK_REFUSE_I2S_IN_RESET,   "SOFTRST_CON62" },
  },
  {
    { REGPEEK_CRU_BASE + REGPEEK_CRU_CLKGATE_CON(63), 1u << 3,  0u, REGPEEK_REFUSE_I2S_HCLK_GATED, "CLKGATE_CON63" },
    { REGPEEK_CRU_BASE + REGPEEK_CRU_SOFTRST_CON(63), 1u << 3,  0u, REGPEEK_REFUSE_I2S_IN_RESET,   "SOFTRST_CON63" },
  },
};

// I2S 窗口自己的两项定义；不是 I2S 窗口时返回 NULL。按窗口基址认是哪个控制器，不依赖窗口表的下标。
static __inline const REGPEEK_CHECK_DEF *
RegpeekI2sOwnChecks (uint32_t Window)
{
  if (!RegpeekWindowIsI2s(Window)) {
    return 0;
  }
  return (RegpeekWindows[Window].Base == (uint64_t)REGPEEK_I2S5_BASE) ? RegpeekI2sChecks[0] : RegpeekI2sChecks[1];
}

// 一项判定的读数是否满足：参与判定的位等于要求值返回 1。
static __inline int
RegpeekCheckSatisfied (const REGPEEK_CHECK_DEF *Def, uint32_t Value)
{
  return (Value & Def->Mask) == Def->Want;
}

// ---- USB-DP PHY0 的 PMA 窗口 ----------------------------------------------------------------------------------------
// PMA 经 pclk_usbdpphy0 的 APB 访问。读前核对四项，与 usbc 驱动读 PMA 之前的核对相同（usbc/phy_calc.h 的
// UsbcPhyPmaSkipReason）：
//   时钟门：CLKGATE_CON02 bit8 clk_usbdp_phy0_immortal、CLKGATE_CON72 bit2 pclk_usbdpphy0，门控位 1 表示关。
//   APB 复位：SOFTRST_CON02 bit11 是 PCS 的 APB 复位，SOFTRST_CON72 bit2 是 PMA 的 APB 复位，复位位 1 表示复位中。
// 门关或复位中读 PMA 的后果没有查到；本项目的其他块在这种情况下读寄存器会使总线停止响应，按同样处理。
// 四项都在 CRU，任何时候读都安全。读数不进回复（回复的 Checks 与判定表同序），不满足时写进调试输出，CheckCount 为 0。
#define REGPEEK_UDPHY_CHECK_COUNT  4u

static const REGPEEK_CHECK_DEF RegpeekUdphyChecks[REGPEEK_UDPHY_CHECK_COUNT] = {
  { REGPEEK_CRU_BASE + REGPEEK_CRU_CLKGATE_CON(2),  1u << 8,  0u, REGPEEK_REFUSE_UDPHY_CLK_GATED, "CLKGATE_CON02" },
  { REGPEEK_CRU_BASE + REGPEEK_CRU_CLKGATE_CON(72), 1u << 2,  0u, REGPEEK_REFUSE_UDPHY_CLK_GATED, "CLKGATE_CON72" },
  { REGPEEK_CRU_BASE + REGPEEK_CRU_SOFTRST_CON(2),  1u << 11, 0u, REGPEEK_REFUSE_UDPHY_IN_RESET,  "SOFTRST_CON02" },
  { REGPEEK_CRU_BASE + REGPEEK_CRU_SOFTRST_CON(72), 1u << 2,  0u, REGPEEK_REFUSE_UDPHY_IN_RESET,  "SOFTRST_CON72" },
};

// 四项的读数按表的顺序核对。全部满足返回 -1，否则返回第一个不满足的项的下标。
static __inline int
RegpeekUdphyFirstFailed (const uint32_t *Values)
{
  uint32_t index;

  for (index = 0u; index < REGPEEK_UDPHY_CHECK_COUNT; index++) {
    if (!RegpeekCheckSatisfied(&RegpeekUdphyChecks[index], Values[index])) {
      return (int)index;
    }
  }
  return -1;
}

// ---- HDMI 控制器窗口里不读的偏移与时钟 ------------------------------------------------------------------------------
// 偏移相对 HDMI 窗口的基址，两个控制器的寄存器布局相同。判定表七项只保证控制器的 APB 能应答，下面两条另外拦住
// 已知会出事的读。
//
// 不读的偏移：请求的整段覆盖其中任一个就拒绝，不读判定表，也不碰控制器。
//   0x040 GLOBAL_SWRESET_REQUEST、0x148 SCDC_CONTROL0、0x804 VIDEO_INTERFACE_CONFIG1：读它会挂住总线，只能断电恢复。
//   0x82C AUDIO_INTERFACE_CONTROL0：只写；读它引发总线错误，整机在几十毫秒内以 0x124 复位（开发板实测）。
//   0x0EC I2CM_CONTROL0：写 1 是 I2CM 软复位，读这一笔同样触发一次复位。
//   0x0FC I2CM_INTERFACE_WRDATA_0_3、0x960 SCRAMB_CONFIG0：只写，EDK2 与 Linux 都只写不读。
// 这七个偏移与 GPU 驱动 hdmi0 访问白名单里“读会挂住总线”与“只写”两类相同。白名单里另有五个只写偏移
// 0xC20、0xC24、0xC28、0xE60、0xE64 本工具允许读：开发板上按位读过这五个，读数正常，整机不复位。
#define REGPEEK_HDMI_NO_READ_COUNT       7u
#define REGPEEK_OFFSET_NONE              0xFFFFFFFFu

static const uint32_t RegpeekHdmiNoReadOffsets[REGPEEK_HDMI_NO_READ_COUNT] = {
  0x040u, 0x0ECu, 0x0FCu, 0x148u, 0x804u, 0x82Cu, 0x960u,
};

// 请求的整段 [Offset, Offset + 4 * Count) 覆盖到的第一个不读的偏移（按偏移从小到大）；一个都不覆盖时返回
// REGPEEK_OFFSET_NONE。Offset 是相对窗口基址的偏移，Count 已经过 RegpeekCheckRequest。
static __inline uint32_t
RegpeekHdmiNoReadOffset (uint32_t Offset, uint32_t Count)
{
  uint64_t end = (uint64_t)Offset + (uint64_t)Count * 4u;
  uint32_t index;

  for (index = 0u; index < REGPEEK_HDMI_NO_READ_COUNT; index++) {
    uint32_t off = RegpeekHdmiNoReadOffsets[index];

    if (off >= Offset && (uint64_t)off < end) {
      return off;
    }
  }
  return REGPEEK_OFFSET_NONE;
}

// CMU_STATUS（偏移 0xB0）给出控制器内部各路时钟的开关，off 位为 1 表示关：bit1 IPI、bit3 VIDQP、bit5 LINKQP、
// bit7 音频（出处：ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h 的 IPI_CLK_OFF、
// VIDQPCLK_OFF、LINKQPCLK_OFF、AUDCLK_OFF）。任一路关着时读 0xB0 以上的偏移会引发总线错误，整机以 0x124 复位。
// GPU 驱动访问控制器前按 bit1、bit3、bit5 判，读音频寄存器前另判 bit7；本工具不按偏移区分寄存器属于哪一路，
// 四位都要为 0。bit9 是 eARC 时钟，开发板上恒为 1，不参与判定。CMU_STATUS 本身与它之前的偏移不需要这一判定，
// 与 GPU 驱动的界相同。
#define REGPEEK_HDMI_CMU_STATUS_OFFSET   0x0B0u
#define REGPEEK_HDMI_CMU_OFF_MASK        ((1u << 1) | (1u << 3) | (1u << 5) | (1u << 7))

// 请求的最后一个字的偏移在 CMU_STATUS 之后时返回 1：读之前要先核对 CMU_STATUS。
static __inline int
RegpeekHdmiNeedsCmu (uint32_t Offset, uint32_t Count)
{
  return ((uint64_t)Offset + (uint64_t)Count * 4u - 4u) > (uint64_t)REGPEEK_HDMI_CMU_STATUS_OFFSET;
}

// CMU_STATUS 的四个 off 位全 0 返回 1，任一位为 1 返回 0。其余位不参与判定。
static __inline int
RegpeekHdmiCmuClocksOn (uint32_t Cmu)
{
  return (Cmu & REGPEEK_HDMI_CMU_OFF_MASK) == 0u;
}

// 拒绝原因的名字，脚本的 REFUSED 行按同一份名字打印。
static __inline const char *
RegpeekReasonName (uint32_t Reason)
{
  switch (Reason) {
  case REGPEEK_REFUSE_NONE:              return "none";
  case REGPEEK_REFUSE_INPUT_LENGTH:      return "input-length";
  case REGPEEK_REFUSE_IRQL:              return "irql-not-passive";
  case REGPEEK_REFUSE_COUNT:             return "count-out-of-range";
  case REGPEEK_REFUSE_UNALIGNED:         return "address-not-aligned";
  case REGPEEK_REFUSE_OUTSIDE:           return "outside-window";
  case REGPEEK_REFUSE_CROSS:             return "crosses-window";
  case REGPEEK_REFUSE_MAP_FAILED:        return "map-failed";
  case REGPEEK_REFUSE_PD_VO1:            return "pd-vo1-off";
  case REGPEEK_REFUSE_VO1_NOT_IDLE:      return "vo1-idle";
  // VO1 行三个门中任一个关都报这个名字；名字与 tools/regpeek.ps1 的原因名表一致，不随判定的位数改动。
  case REGPEEK_REFUSE_VO1_CLK_GATED:     return "pclk-vo1-root-gated";
  case REGPEEK_REFUSE_HDMITX0_CLK_GATED: return "pclk-hdmitx0-gated";
  case REGPEEK_REFUSE_HDMITX1_CLK_GATED: return "pclk-hdmitx1-gated";
  case REGPEEK_REFUSE_HDMITX0_IN_RESET:  return "hdmitx0-apb-in-reset";
  case REGPEEK_REFUSE_HDMITX1_IN_RESET:  return "hdmitx1-apb-in-reset";
  case REGPEEK_REFUSE_OUTPUT_TOO_SMALL:  return "output-too-small";
  case REGPEEK_REFUSE_HDMI_NO_READ:      return "hdmi-offset-never-read";
  case REGPEEK_REFUSE_HDMI_CLOCKS_OFF:   return "hdmi-clocks-off";
  case REGPEEK_REFUSE_I2S_HCLK_GATED:    return "i2s-hclk-gated";
  case REGPEEK_REFUSE_I2S_IN_RESET:      return "i2s-hclk-in-reset";
  case REGPEEK_REFUSE_UDPHY_CLK_GATED:   return "udphy-clk-gated";
  case REGPEEK_REFUSE_UDPHY_IN_RESET:    return "udphy-apb-in-reset";
  default:                               return "unknown-reason";
  }
}
