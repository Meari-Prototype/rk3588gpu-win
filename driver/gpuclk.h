// gpuclk.h：GPU 时钟选频——注册表 GpuClockMHz → CLKSEL_CON158 的源与分频、RK3588 PLL 寄存器解码、CPLL 核对、源与分频的写入顺序，
//   以及运行中切换频率的读回核对与状态闸门。
//   纯逻辑（hw.c 与 test\hosttest_core.c 直接编同一份）。
// 文档：KMD-PWR-CLK
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：
//   * clk_gpu_src = COMPOSITE：CLKSEL_CON158 [7:5] 源 {gpll, cpll, aupll, npll, spll}、[4:0] 分频 ÷(n+1)，门 GATE_CON66 bit1
//     [参考: ref/linux/soc/clk-rk3588.c:446、:1362-1364]。clk_gpu / coregroup 是它的门，stacks 再经 CLKSEL_CON159 分频（同一文件的 :1365-1371）。
//   * PLL 输出 = 24 MHz × m / p >> s，k ≠ 0 时另加小数部分[参考: ref/tfa/rk3588/rk3588_clk.c:385-420]。字段位置 m = CON0[9:0]、
//     p = CON1[5:0]、s = CON1[8:6]、k = CON2[15:0]（掩码宏不在 ref/ 里 [推断]；板上 GPLL 0xC6/0x42 → 1188 MHz 与 clk_summary 一致）。
//     CPLL 1500 MHz 的参数 p 2、m 250、s 1、k 0[参考: ref/linux/soc/clk-rk3588.c:69]；CPLL_CON0 = RK3588_PLL_CON(104) = 0x1A0[参考: ref/linux/soc/clk-rk3588.c:666-668]。
//   * PLL 模式：CPLL 在 CRU_MODE_CON0 [9:8][参考: ref/linux/soc/clk-rk3588.c:666-668]；0 = 24 MHz 晶振，1 = PLL，2 = 32 kHz（[参考: ref/tfa/rk3588/rk3588_clk.c:1726-1736] 的
//     SPLL 用同一编码）。CON1 bit13 = PLL 掉电（[参考: ref/tfa/rk3588/pmu.c:1396]，用 CRU_PLLCON1_PWRDOWN，位值不在 ref/ 里 [推断]）。
//   * 写入顺序：Linux 通用时钟框架 clk_composite_set_rate_and_parent()（drivers/clk/clk-composite.c，ref/ 未收录 [推断]）——
//     "旧分频配新源"高于目标时先写分频再换源，否则先换源再写分频。RK3588 的 clk_gpu_src 走这个函数：[参考: ref/linux/soc/clk.c:107] 注册为
//     clk_hw_register_composite，门类子时钟带 CLK_SET_RATE_PARENT（[参考: ref/linux/soc/clk.c:602-603]）。
//
// 不依赖 WDK 头，不访问硬件。regs.h 只有寄存器偏移与写入值的 #define 与编译期断言，主机上同样可编。
#pragma once

#include "csffw.h"     // CSF_U32
#include "regs.h"      // CRU_SEL158_*：运行中切换的读回判据与写回原值

#define GPU_CLK_REF_KHZ          24000u       // xin24m
#define GPU_CLK_MUX_GPLL         0u           // CLKSEL_CON158 [7:5]
#define GPU_CLK_MUX_CPLL         1u
#define GPU_CLK_GPLL_KHZ         1188000u     // 板上 GPLL（TF-A rk3588_clk.c:57 GPLL_RATE）
#define GPU_CLK_CPLL_KHZ         1500000u     // TF-A rk3588_clk.c:58 CPLL_RATE；开发板实测读数 0xFA/0x42
#define GPU_CLK_DEFAULT_MHZ      594u         // 注册表没有 GpuClockMHz
#define GPU_CLK_INVALID_MHZ      198u         // 表外的值
#define GPU_CLK_CPLL_FALLBACK_MHZ 594u        // 750 档的 CPLL 核对不过
#define GPU_CLK_PLL_MODE_NORMAL  1u
#define GPU_CLK_PLL_PWRDOWN      0x2000u      // CON1 bit13

typedef struct _GPU_CLK_SEL {
  CSF_U32     Mhz;
  CSF_U32     Mux;          // CLKSEL_CON158 [7:5]
  CSF_U32     Div;          // CLKSEL_CON158 [4:0]，÷(Div + 1)
  const char *Name;         // 日志用
} GPU_CLK_SEL;

// 电压固定 750 mV（固件开机设定）。主线频率电压表：300～600 MHz 675 mV、700 MHz 700 mV、800 MHz 750 mV（rk3588-opp.dtsi:118-140），
// 表内各档都不高于 800 MHz。第一项必须是 198 MHz：GPU_DEVICE 清零时 GpuClockMhz = 0，P1 按第一项写。
static const GPU_CLK_SEL GpuClkTable[] = {
  { 198, GPU_CLK_MUX_GPLL, 5, "GPLL/6" },
  { 297, GPU_CLK_MUX_GPLL, 3, "GPLL/4" },
  { 396, GPU_CLK_MUX_GPLL, 2, "GPLL/3" },
  { 594, GPU_CLK_MUX_GPLL, 1, "GPLL/2" },
  { 750, GPU_CLK_MUX_CPLL, 1, "CPLL/2" },
};

// MHz → 表项；表外 → NULL
static const GPU_CLK_SEL *
GpuClkFind (CSF_U32 Mhz)
{
  CSF_U32 i;

  for (i = 0; i < sizeof(GpuClkTable) / sizeof(GpuClkTable[0]); i++) {
    if (GpuClkTable[i].Mhz == Mhz) {
      return &GpuClkTable[i];
    }
  }
  return CSF_NULL;
}

// StartDevice 的选频规则：Have = 0（键读不了或没有这个值）→ 594；Have = 1 且表外（含类型不对，调用者传 Req = 0）→ 198。
// 750 档的 CPLL 核对不在这里，在每次上电 P1（启用前），见 hw.c GpuPowerSeqOn。
static const GPU_CLK_SEL *
GpuClkPick (int Have, CSF_U32 Req)
{
  const GPU_CLK_SEL *Sel = Have ? GpuClkFind(Req) : GpuClkFind(GPU_CLK_DEFAULT_MHZ);

  return (Sel != CSF_NULL) ? Sel : GpuClkFind(GPU_CLK_INVALID_MHZ);
}

// RK3588 PLL 输出（kHz，只算整数部分；k 由调用者另查）。p = 0 → 0。24000 × 1023 不溢出 32 位
static CSF_U32
GpuClkPllKhz (CSF_U32 Con0, CSF_U32 Con1)
{
  CSF_U32 M = Con0 & 0x3FFu;
  CSF_U32 P = Con1 & 0x3Fu;
  CSF_U32 S = (Con1 >> 6) & 7u;

  return (P == 0) ? 0 : (GPU_CLK_REF_KHZ * M / P) >> S;
}

// 750 档的前提：CPLL 在 PLL 模式、没有掉电、整数模式（k = 0），输出正好 1500 MHz。可用返回 1
static int
GpuClkCpllOk (CSF_U32 Con0, CSF_U32 Con1, CSF_U32 Con2, CSF_U32 ModeCon0)
{
  return ((ModeCon0 >> 8) & 3u) == GPU_CLK_PLL_MODE_NORMAL && (Con1 & GPU_CLK_PLL_PWRDOWN) == 0 && (Con2 & 0xFFFFu) == 0 &&
         GpuClkPllKhz(Con0, Con1) == GPU_CLK_CPLL_KHZ;
}

// 写入顺序（clk_composite_set_rate_and_parent 的判据）：OldSel = 写入前的 CLKSEL_CON158。"旧分频配新源"高于目标 → 1 = 先写分频；
// 否则 0 = 先换源。这样第一笔写之后的中间频率不高于新旧频率中较大的那个 [推断：先写分频时新分频大于旧分频，中间值 < 旧频率；
// 先换源时中间值 <= 目标]。
static int
GpuClkDivFirst (CSF_U32 OldSel, const GPU_CLK_SEL *New)
{
  CSF_U32 ParentKhz = (New->Mux == GPU_CLK_MUX_CPLL) ? GPU_CLK_CPLL_KHZ : GPU_CLK_GPLL_KHZ;

  return (ParentKhz / ((OldSel & 0x1Fu) + 1u)) > New->Mhz * 1000u;
}

// ---- 运行中切换频率（KMD-PWR-DVFS 的"运行中切换频率"） -----------------------------------------------------------------
// 与上电 P1 的区别只有一条：不关门控。写序沿用同一个判据（GpuClkDivFirst），因此第一笔写之后的中间频率同样不超过
// 新旧两端的较大值。以下三个判定都是纯函数，主机单测用板上的 CLKSEL_CON158 值覆盖升档、降档、同源换分频、跨源四类。

// 可调档的 HwState（rk3588gpu_ioctl.h 的 RK3588GPU_HW_*；hw.c 有 CSF_C_ASSERT 逐项核对）。WDDM 下设备运行期间恒为
// FW_RUNNING，因此不能只认 ON。上电、下电与复位持 CtlLock，等待 0 取不到锁已经排除了它们；这里再核一次状态。
#define GPU_CLK_HW_ON               1u
#define GPU_CLK_HW_FW_LOADED        2u
#define GPU_CLK_HW_FW_RUNNING       3u

static int
GpuClkStateCanSwitch (CSF_U32 HwState)
{
  return HwState == GPU_CLK_HW_ON || HwState == GPU_CLK_HW_FW_LOADED || HwState == GPU_CLK_HW_FW_RUNNING;
}

// 读回核对：CLKSEL_CON158 & 0x40FF 等于目标的源与分频（bit14 必须是 0，即不在 PVTPLL 路径上）
static int
GpuClkSelMatches (CSF_U32 Sel, const GPU_CLK_SEL *New)
{
  return (Sel & CRU_SEL158_CHECK_MASK) == CRU_SEL158_WANT(New->Mux, New->Div);
}

// 读回不一致时写回原值：CRU 的高 16 位是低 16 位的写使能，照原样写不会生效，要按 hiword 形式重写——低 16 位写使能
// 全开、值取写入前读到的低 16 位。这与读到的内容逐位相同，因此不会动到寄存器里原有的其它字段。
static CSF_U32
GpuClkRestoreWord (CSF_U32 OldSel)
{
  return 0xFFFF0000u | (OldSel & 0xFFFFu);
}
