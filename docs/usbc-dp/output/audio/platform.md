# DP 音频的硬件与系统事实

本文件写 DP0 的声音所经的 `SPDIF_TX2`、DMAC1 与 CRU 的事实、补丁版社区音频驱动在这条通路上的用法，以及 DMA 通道分配。DP 控制器一侧的音频寄存器与音频 SDP 见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md)，ACPI 节点的逐项取值见 [ACPI 表 › DP 音频的 SPDIF 节点](../../../install/acpi/README.md#DP%20音频的%20SPDIF%20节点)。HDMI 音频的同类事实见 [HDMI 音频的平台事实](../../../display/audio/platform.md)。

## SPDIF_TX2

| 事实 | 取值 | 出处 |
|---|---|---|
| 寄存器窗口 | `0xFDDB0000`，长 `0x1000` | RK3588 设备树 `spdif_tx2`（`acpi/gpu0-ssdt.asl`） |
| 中断 | GIC SPI 195（GSIV 227），电平高有效 | 同上节点的 `interrupts` |
| 时钟 | `mclk` 接 `MCLK_SPDIF2_DP0`（24.576 MHz，512 × 48 kHz），`hclk` 接 `HCLK_SPDIF2_DP0`；`CLK_SPDIF2_DP0_SRC` 父时钟选 `PLL_AUPLL` | RK3588 CRU 与 `spdif_tx2` 定义 |
| 复位 | `SRST_H_SPDIF2_DP0`（H 域）与 `SRST_M_SPDIF2_DP0`（M 域） | RK3588 CRU 复位定义 |
| DMA | `dmas = <&dmac1 6>`、`dma-names = "tx"`：DMAC1 的外设请求号 6 | 同上节点的 `dmas` |
| 方向与电源域 | 只放音，在 `PD_VO0` 里（与 DP0 同电源域） | 同上节点 |
| DP0 的音频输入 | DP0 用 SPDIF 输入：`AUD_CONFIG1` 的 `AUDIO_INF_SELECT` = 1（读回 `0x12001203`）；`SPDIF_TX2` 内部分频 MCD = 3（÷4）到 128 × fs，DPTX0 4 倍过采样 | [参考: ext-src/armbian-linux-rockchip-typec-dp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5091-5104] 的 `spdif` 时钟名 `MCLK_SPDIF2_DP0` |

- 为何不用 I2S4（`0xFDDC0000`）：TRM 第 9.3.6.1 节与实机测试证实，DPTX0 的 I2S 采样器要求 512 × fs 与 IEC 60958 控制位（声道状态/有效性/奇偶校验），`I2S4` 经 `csaudiork3x` 只输出标准 16 位裸 PCM，显示器侧无法解码、全程静音；`SPDIF_TX2` 硬件直接接收 16 位立体声 PCM 并编码成 IEC 60958/BMC 码流，与 ROCK 5T Linux BSP 一致。

## 时钟与复位

CRU 基址 `0xFD7C0000`，除小数分频整字写入外，其余按高 16 位写使能掩码（写入值 = `(掩码 << 16) | (值 & 掩码)`）。`SPDIF_TX2` 用到五个寄存器：

| 寄存器 | 偏移 | 位 | 含义 |
|---|---|---|---|
| `CLKSEL_CON122` | `0x4E8` | bit8、`[7:3]` | `CLK_SPDIF2_DP0_SRC` 的源选择（0 = GPLL，1 = AUPLL）与源分频值（分频值 = 值 + 1；0 = ÷1）；`[1:0]` 属 `mclk_i2s8_8ch_tx_sel`，不在掩码内 |
| `CLKSEL_CON123` | `0x4EC` | `[31:16]`、`[15:0]` | 小数分频的分子与分母；整字写，没有写使能 |
| `CLKSEL_CON124` | `0x4F0` | `[1:0]` | `mclk_4x_spdif2_dp0` 选择：1 = 小数分频；bit8、`[7:3]` 属 `spdif5_dp1`，不在掩码内 |
| `GATE_CON57` | `0x8E4` | bit2～5 | `hclk_spdif2_dp0`、`clk_spdif2_dp0_src`、`clk_spdif2_dp0_frac`、`mclk_spdif2_dp0` 四个门，1 = 门关；bit0..1 属 I2S8，bit6..10 属 `SPDIF5_DP1` |
| `SOFTRST_CON57` | `0xAE4` | bit2、bit6 | `SRST_H_SPDIF2_DP0`、`SRST_M_SPDIF2_DP0`，1 = 复位；bit1 属 I2S8，bit7/11 属 `SPDIF5_DP1` |

- 父时钟：`hclk_vo0` 的门在 `GATE_CON55` bit5 [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2439]，开发板实测 `GATE_CON55` 为 `0x00000000`：这个门开着，见 [DP 控制器与链路训练的平台事实 › Windows 下的前提](../controller/platform.md#Windows%20下的前提)。
- `SPDIF_TX2` 要的 MCLK 是 512 × 48 kHz = 24.576 MHz。AUPLL 在 786.432 MHz 上，取源分频值 0（÷1）与小数分频 2/64（`0x00020040`）恰好得到 24.576 MHz，没有误差；`SPDIF_TX2` 内部设分频 `MCD = 3`（÷4）后输出 128 × fs 给 DPTX0 音频采样器（4 倍过采样）。
- 接口切换门控：GPU 驱动的 `RkgDpAudioEnable` 在写 `AUD_CONFIG1` 前同时打开 `GATE_CON57`（`spdif_clk`）与 `GATE_CON56`（`i2s_clk`），写后延时并关掉 `i2s_clk`、保持 `spdif_clk` 打开，随后脉冲 `SOFT_RESET_CTRL` bit3（`AUDIO_SAMPLER_RESET`）清空音频 FIFO。
- `_INI` 里门控与复位两笔在表加载时直接放开，确保补丁版 `csaudiork3x` 首次读 `SPDIF_TX2` 寄存器前时钟与复位已就绪。

## 电源域

- `SPDIF_TX2` 在 `PD_VO0`，与 DP0 同一个电源域。电源域关着时访问它的寄存器会使总线停止响应，ACPI 节点的 `_STA` 因此读 PMU1（`0xFD8D8000`）`+0x290`（BISR_STATUS4）的 bit17 判 `PD_VO0` 是否上电，为 0 时不启动社区驱动。
- 开发板实测：`+0x290` 读 `0xFFFF8283`，bit17 = 1，域已上电。位义与同表其他前提见 [DP 控制器与链路训练的平台事实 › Windows 下的前提](../controller/platform.md#Windows%20下的前提)。
- HDMI 音频的两个节点在 `PD_VO1`，那里的判断由 GPU 驱动与驱动自身的门控承担；两者的区别只在电源域与寄存器。

## DMA 通道

- DMAC1 与 DMAC2 均由社区的 `pl330dma` 提供（`ACPI\ARMH0330\1` 与 `\2`）。节点 `_DSD` 的 `"rockchip,dma"` 给出控制器名，`"rockchip,tx"` 给出外设请求号；驱动在流开始时用请求号取通道，流停止时释放。
- `SPDIF_TX2` 接在 **DMAC1 的外设请求号 6**（`"rockchip,dma" = "DMA1"`、`"rockchip,tx" = 6`），而两个 HDMI 输出口（请求号 2、4）与 HDMI 输入音频 `HRXA`（请求号 21）均在 **DMAC2** 上，耳机的 I2S0 接在 **DMAC0** 上 [参考: ext-src/armbian-linux-rockchip-typec-dp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:5821]。
- 因此 DP 音频与 HDMI 输入录音分属不同的 DMA 控制器，**不再存在早期 I2S4（DMAC2 请求号 0）与 HDMI 输入录音（DMAC2 请求号 21）争用 DMAC2 通道 0 的限制**。开发板实测 `PX27U Wave` 放音与 `HDMI Input` 录音同时进行，两者时钟速率与帧数均正常、无冲突。
