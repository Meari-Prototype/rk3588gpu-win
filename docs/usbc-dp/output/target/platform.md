# 显示目标接入的平台事实

本文件写第三个显示目标在 VOP2 一侧用到的硬件事实：可用的视频端口、像素时钟、接口位、窗口与混合槽的现状。VOP2 的寄存器与现有两个口的用法见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)，DP 控制器一侧见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md)。

## 视频端口

| 视频端口 | 最大尺寸 | 现在的用途 | 依据 |
|---|---|---|---|
| VP0 | 4096×2304 | 目标 2（DP0） | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1056-1090] |
| VP1 | 4096×2304 | 第二个口（HDMI1 控制器） | [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#主窗与口的对应关系) |
| VP2 | 4096×2304 | 第一个口（HDMI0 控制器）；复制模式时同时驱动 HDMI1 | 同上 |
| VP3 | 2048×1536 | 不用 | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1056-1090] |

- DP0 可由 VP0、VP1、VP2 驱动（设备树端点），VOP2 的 `DSP_IF_EN` bit13:12 可选 VP0～VP3，见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#与%20VOP2%20视频端口的连接)。
- 结论：DP0 接 VP0。VP1、VP2 已被两个 HDMI 口占用；VP3 的最大尺寸不够 4K，且瑞芯微的设备树没有 VP3 到 DP0 的端点。
- 无 HDR 时 VP0 的 `pre_scan_max_dly` 为 54，与 VP1 相同 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1056-1074]。
- VP0 的寄存器块在 VOP2 `+0x0C00`（块基址 = `0xC00` + VP 号 × `0x100`）。`CFG_DONE` 提交 VP0 时写 `0x00018001`（使能位 bit15 + `BIT(0)` + `BIT(0) << 16`），按现有两个口的写法类推 [推断]。

## 接口位

`DSP_IF_EN`（`0x028`）、`DSP_IF_CTRL`（`0x02C`）与 `DSP_IF_POL`（`0x030`）三个寄存器由所有输出接口共用，读改写 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h:409-412]。

| 接口 | 使能位 | 选视频端口 | 极性 |
|---|---|---|---|
| DP0 | `DSP_IF_EN` bit0 | `DSP_IF_EN` bit13:12 | `DSP_IF_POL` bit10:8 |
| HDMI0（第一个口） | `DSP_IF_EN` bit3 | `DSP_IF_EN` bit17:16 | `VO1_GRF` |
| HDMI1（第二个口） | `DSP_IF_EN` bit5 | `DSP_IF_EN` bit19:18 | `VO1_GRF` |

- 依据：[参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_drm_vop2.h:688-712]、[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#共享寄存器里的%20hdmi1%20字段)、[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Include/Library/Vop2Regs.h:25-87]。
- DP0 的字段与两个 HDMI 口的字段不重叠。
- DP 不用 `DSP_IF_CTRL` 的分频字段；VP0 的 `DSP_CLK_CTRL`（块内 `+0x0C`）bit1:0 写 core 分频、bit3:2 写输出分频，两个值都是 log2 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1586-1599、:1612-1625]。
- 两个分频与 V0PLL 取同一个 dclk：4:2:0 的 core 分频是 2（写 1）、其余编码是 4（写 2），输出分频一律 4（写 2）。取值见[设计](design.md#DPA-OUT-TGT-SET%20换模式与点亮)。
- 开发板实测（Windows 运行中、DP 未接，`gpudiag rphys 0xFDD90C00 12` 读 VP0 块）：`0xC00` 的 `DSP_CTRL` = `0x8000000F`（bit31 待机、`OUT_MODE` = `0xF`）；`0xC0C` 的 `DSP_CLK_CTRL` = `0x00000000`（两个分频都是 1，VP0 没有像素时钟）；`0xC2C` 的 `DSP_BG` = `0xA0080200`（块内 `+0x2C` 是背景色寄存器 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2679；VOP2_POST0_DSP_BG 0x002C，也已核 :13219-13240]）。对照 VP1：`0xD00` = `0x0001000F`、`0xD0C` = `0x00000002`。

## 像素时钟

- DP 的视频端口时钟不能取 HDMI PHY 的像素时钟。VP0 的 `dclk_vop0` 选 `dclk_vop0_src`，后者选 GPLL、CPLL、V0PLL、AUPLL 之一再整数分频 [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2099-2111]。

| 时钟 | 选源 | 分频 | 门 |
|---|---|---|---|
| `dclk_vop0_src` | `CLKSEL_CON111`（`+0x4BC`）bit8:7：0 GPLL、1 CPLL、2 V0PLL、3 AUPLL | `CLKSEL_CON111` bit6:0 | `GATE_CON52`（`+0x8D0`）bit10 |
| `dclk_vop0` | `CLKSEL_CON112`（`+0x4C0`）bit8:7：0 `dclk_vop0_src`、1 HDMI PHY0 像素时钟、2 HDMI PHY1 像素时钟 | — | `GATE_CON52` bit13 |
| V0PLL | 配置在 `PLL_CON(88)`（`+0x160`）起；模式在 `MODE_CON0`（`+0x280`）bit5:4 | 参数表 `rk3588_pll_rates`，算式在 `clk-pll.c` | — |

- 依据：[参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:440-445][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:505-507][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:660-662][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-pll.c:869-1013][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk.h:487-494]。
- DP 用四像素模式时，视频端口输出的时钟为像素时钟的 1/4，见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#与%20VOP2%20视频端口的连接)。
- 开发板实测（Armbian，DP 未接）：V0PLL 停在 24 MHz（旁路），`dclk_vop0_src` 为 594 MHz 且门关。
- 开发板实测（Windows 运行中，GPU 内核驱动显示两个 HDMI 口，DP 未接）：
  - `CLKSEL_CON111` = `0x00000201`：选 GPLL，分频值 1，`dclk_vop0_src` = 1188 MHz ÷ 2 = 594 MHz。
  - `CLKSEL_CON112` = `0x00000C01`：`dclk_vop0` 选 `dclk_vop0_src`。
  - `GATE_CON52` = `0x00000000`：两个门都开。
  - `PLL_CON(88)`～`PLL_CON(94)` = `0xC6`、`0x42`、`0`、`0`、`0`、`0`、`0x9400`；`MODE_CON0` = `0x00000544`，bit5:4 = 0：V0PLL 在旁路（24 MHz）。
- GPU 内核驱动只在目标 2 点亮时写 V0PLL 与 `dclk_vop0`（`driver/dispout_dptgt.c` 的 `RkgDispDpSetClock`，次序见下面"CRU 与 V0PLL"一节）；第一个口与第二个口的像素时钟取自 HDMI PHY0、PHY1，见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#共享寄存器里的%20hdmi1%20字段)。

## CRU 与 V0PLL

- 设 VP0 的像素时钟写 CRU 的三处：V0PLL 的参数与模式、`dclk_vop0_src` 的源与分频、`dclk_vop0` 的源，再开两个门。次序照 `rockchip_rk3588_pll_set_params`：先把 V0PLL 切到慢速（旁路 24 MHz），再断电、写参数、上电、等锁定，最后切回正常。切慢速在改参数之前，是因为改分频时锁相环的输出会抖。
- 全部用高 16 位写使能（写值 = 掩码 << 16 | 值），不读改写：`MODE_CON0` 里别的锁相环的模式、`CLKSEL_CON112` 里两个 HDMI 口的 dclk 源都不受影响。

| 序 | 寄存器（偏移） | 字段 | 写的值 |
|---|---|---|---|
| 1 | `MODE_CON0`（`+0x280`） | bit5:4 | 0，慢速（旁路 24 MHz） |
| 2 | `PLL_CON(89)`（`+0x164`） | bit13 | 1，断电 |
| 3 | `PLL_CON(88)`（`+0x160`） | bit9:0 | m |
| 4 | `PLL_CON(89)` | bit8:6 与 bit5:0 | s 与 p |
| 5 | `PLL_CON(90)`（`+0x168`） | bit15:0 | k |
| 6 | `PLL_CON(89)` | bit13 | 0，上电 |
| — | `PLL_CON(94)`（`+0x178`） | bit15 | 轮询到 1 为锁定；预算 1 ms |
| 7 | `MODE_CON0` | bit5:4 | 1，正常 |
| 8 | `CLKSEL_CON111`（`+0x4BC`） | bit8:7 与 bit6:0 | 2（V0PLL）与分频减一 |
| 9 | `CLKSEL_CON112`（`+0x4C0`） | bit8:7 | 0（`dclk_vop0_src`） |
| 10 | `GATE_CON52`（`+0x8D0`） | bit10 与 bit13 | 0，两个门都开 |

- 依据：[参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-pll.c:857-867、:869-886、:938-994][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk.h:218、:487-494]。
- 频点与分频取 `RkgDispCalcV0pllPick` 的选频结果（见[设计](design.md#DPA-OUT-TGT-MODE%20模式表)）；参数的宽度是 p 6 位、m 10 位、s 3 位（2^s）、k 有符号 16 位。锁定预算按典型 250、最长 500 个 24 MHz 输入时钟取 1 ms，忙等。
- 锁定超时时 `MODE_CON0` 留在慢速，不切回正常：没有锁上的锁相环不能给视频端口当时钟；驱动返回失败，由换模式与点亮收尾。
- 七个寄存器与 `PLL_CON(94)` 的读回已经等于这一串写的最终值时不写一笔：判据只看硬件，不看软件缓存。锁定为 0 时一律按要写处理。
- V0PLL 只给 VP0 用：开发板实测它在旁路，没有别的使用者。
- 调用方不持 `Disp->Lock`、在 PASSIVE 调用：设频在锁外做，锁只用于记录状态。等锁定是忙等，不睡眠。

## 窗口与混合槽

- VOP2 有八个窗口。现有两个口已用到七个：第一个口 ESMART2（桌面）、ESMART3（光标或叠加）、CLUSTER2、CLUSTER3；第二个口 ESMART0（桌面）、ESMART1、CLUSTER1。空着的仅有 CLUSTER0，见[图层池与槽位规划](../../../display/mpo/layer-pool/README.md)与[硬件光标的平台事实](../../../display/scanout/cursor/platform.md)。
- 开发板实测：固件的槽位划分是 VP0 无槽、VP1 占 0～3、VP2 占 4～7（`OVL_LAYER_SEL` = `0x76543210`），见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#层序)。VP0 要出画面，至少要分到一个槽。
- CLUSTER0 的归属字段在 `OVL_PORT_SEL` bit17:16，`LayerSelWinID` 为 0，见同一文档的窗口表。

## 固件交给系统时

- 固件把全部显示接口都接在 VP2；固件若点亮 DP0，`DSP_IF_EN` 的 bit0 为 1、bit13:12 为 2，DP0 与第一个口扫描同一画面，见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#UEFI%20固件的%20DP%20输出)。本板没有物理 HPD，固件不点亮 DP0 [推断]。
- 开发板实测（Windows 运行中，GPU 内核驱动已接管两个 HDMI 口）：`DSP_IF_EN`（`+0x28`）= `0x00060028`，bit0 = 0、bit13:12 = 0，DP0 没有接到任何视频端口；`DSP_IF_CTRL`（`+0x2C`）= `0x00660000`；`DSP_IF_POL`（`+0x30`）= `0x10000000`。这是 GPU 内核驱动写过之后的值，不是固件交给系统时的值。
