# DP 控制器与链路训练的平台事实

本文件写 ROCK 5T 上 DP0 控制器的用法、它在 Windows 下的前提与固件交给系统时的状态。DP 控制器的寄存器、AUX、链路训练与视频参数见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md)，本文件不重复。

## 本板用哪一个 DP 控制器

- DP0（`0xFDE50000`）。它接组合 PHY0，组合 PHY0 接 USB-C 口 J11，见 [组合 PHY 的平台事实](../../typec/usbdp-phy/platform.md)。
- DP1 的 AUX 与两对通道在本板悬空，不可用（原理图第 7 页）。

## 热插拔输入

- 本板的 DP0 没有物理 HPD 线。可复用为 `DP0_HPDIN` 的引脚有三组：`DP0_HPDIN_M0`、`M1`、`M2`。其中 `M1` 是 `GPIO0_C4`，本板用作 SBU1 的直流偏置（原理图第 6 页）；另外两组所在的引脚接了其他功能（原理图第 14 页）[推断]。
- 因此 DP0 的 HPD 仅有两个来源：控制器的 `FORCE_HPD`，与 VO0 GRF 的 HPD 模拟位（由组合 PHY 模块写）。见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#热插拔)。

## Windows 下的前提

| 前提 | 寄存器 | Windows 运行中的读数（DP 未接） |
|---|---|---|
| `PD_VO0` 上电 | PMU1（`0xFD8D8000`）`+0x150` bit2 为 0；`+0x290` bit17 为 1 | `+0x150` = `0x00000000`，`+0x290` = `0xFFFF8003`：已上电 |
| VO0 根时钟 | CRU `GATE_CON55`（`+0x8DC`）bit0、bit1、bit3 为 0 | `0x00000000`：开 |
| `pclk_vo0grf` | `GATE_CON55` bit10 为 0 | 开 |
| `pclk_dp0`、`clk_aux16m_0` | `GATE_CON56`（`+0x8E0`）bit4、bit2 为 0 | `0x00000000`：开 |
| `clk_aux16m_0` 的分频 | `CLKSEL_CON117`（`+0x4D4`）bit7:0；GPLL 1188 MHz ÷（值 + 1） | `0x00009393`：bit7:0 = 147，约 8.0 MHz；与 Linux 设的 15.84 MHz 不同，驱动要自己设 |
| `SRST_DP0` 已放开 | `SOFTRST_CON56`（`+0xAE0`）bit8 为 0 | `0x00000000`：已放开 |

- 位的出处见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#地址、中断、时钟与复位)与 [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md#地址与相关块)。
- 开发板实测（Armbian，DP 未接显示器）：`clk_aux16m_0` 为 15 840 000 Hz（GPLL 1188 MHz ÷ 75），`pclk_dp0` 开，`clk_dp0` 关。
- GPU 内核驱动现有的寄存器读工具 `gpudiag rphys` 可读 PMU1 与 CRU 两个窗口，上表都在这两个窗口内（`tools/gpudiag.ps1` 的 `rphys` 命令说明）。

## 固件交给系统时的状态

- 固件把 DP0 列为显示接口，但 DP0 没有 HPD，固件判为没接显示器，不点亮 DP0 [推断]。见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#UEFI%20固件的%20DP%20输出)。
- 固件若点亮了 DP0，接口位会接在 VP2 上，与第一个 HDMI 口同一个视频端口。Windows 启动时 VOP2 `DSP_IF_EN`（`0x028`）的 bit0 与 bit13:12 未读过。

## 资源

| 资源 | 值 | 依据 |
|---|---|---|
| 寄存器窗口 | `0xFDE50000`，长 `0x4000` | [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1840] |
| 中断 | GSIV 193（SPI 161），电平高有效 | 开发板实测（Armbian 的中断表） |

- 固件的 ACPI 里没有 DP0 的节点 [参考: edk2-rock5t/port/ROCK5T/AcpiTables/Dsdt.asl:24-50]。
