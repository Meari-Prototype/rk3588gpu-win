# USB 与 DP 组合 PHY 的平台事实

本文件写 ROCK 5T 上两个组合 PHY 的用途、走线与固件交给系统时的状态。组合 PHY 的寄存器、GRF、复位、通道对应与序列见 [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md)，本文件不重复。

- 原理图指 `edk2-rock5t/radxa_rock5t_schematic_v1.2_20250109.pdf`，页码为 PDF 的页码。

## 两个组合 PHY 在本板的用途

| PHY | 本板的用途 | 依据 |
|---|---|---|
| PHY0（`0xFED80000`） | USB-C 口 J11：四对高速线全接，SBU 接 DP0 的 AUX | 原理图第 7 页、第 30 页 |
| PHY1（`0xFED90000`） | 仅接 SSRX1、SSTX1 一对，用作 USB3 主机；DP1 的 AUX 与另外两对悬空 | 原理图第 7 页、第 28 页 |

- 本模块仅操作 PHY0。PHY1 的寄存器、复位与 GRF 位一律不访问。PHY0 与 PHY1 共用 USB GRF（`usb3otg0_cfg` 在 `+0x1C`，`usb3otg1_cfg` 在 `+0x34`）与 VO0 GRF（PHY0 用 `+0x0000`，PHY1 用 `+0x0008`），本模块仅写 PHY0 的那一个字 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1558-1572]。

## 走线与通道

- J11 的四对高速线直接接 PHY0，中间没有方向切换芯片，见 [Type-C 连接器驱动的平台事实](../connector/platform.md#J11%20的走线)。
- PHY 通道 0～3 依次是 SSRX1、SSTX1、SSRX2、SSTX2（插座的 B11/B10、A2/A3、A11/A10、B2/B3），与组合 PHY 文档的"通道对应表"一致，因此本板直接使用该表与主线驱动的 Type-C 缺省映射，不需要 `rockchip,dp-lane-mux` 一类的板级重排。
- AUX 经 SBU1、SBU2 的隔直电容接到插座，直流偏置由 `GPIO0_C4`、`GPIO0_C5` 提供。插头反插时 AUX 极性要反相，见组合 PHY 文档的"通道对应表"。

## 时钟与电源

- 参考时钟 `clk_usbdpphy_mipidcpphy_ref` 标为常开（`CLK_IS_CRITICAL`）[参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2292-2294]。开发板实测（Armbian 的时钟表）：24 000 000 Hz，PHY0 与 PHY1 共用。
- `clk_usbdp_phy0_immortal` 带 `CLK_IGNORE_UNUSED`，Linux 不会在开机清理时关掉它 [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2137-2138]。
- VO0 GRF 所在的 `PD_VO0` 与 DP0 控制器同属一个电源域。Windows 下没有驱动打开 `PD_VO0`。
- 开发板实测（Windows 运行中，USB-C 口未接设备）：
  - `PD_VO0` 已上电：PMU1 `+0x150` = `0x00000000`，`+0x290` = `0xFFFF8003`（bit17 为 1）。
  - PHY0 的时钟都开：`GATE_CON02`（`+0x808`）= `0x00000050`，bit8 为 0；`GATE_CON72`（`+0x920`）= `0x00000000`。
  - PHY0 的五个软复位都已放开：`SOFTRST_CON02`（`+0xA08`）= `0x00000000`，`SOFTRST_CON72`（`+0xB20`）= `0x00000000`。
  - 因此在 Windows 下读 PHY0 的寄存器之前，时钟、复位与电源域这三项前提都已满足；驱动仍要逐项核对，因为别的驱动或固件版本可能改变它们。

## UEFI 固件交给系统时的状态

- 固件按 `PcdDp0LaneMux` = `{ 0x2, 0x3 }` 初始化 PHY0：模式 USB 加 DP，DP 通道 0、1 在 PHY 通道 2、3，USB 在 PHY 通道 0、1，方向固定为正插，见 [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md#UEFI%20固件交给系统时的状态)。这正是主线驱动正插时的 Type-C 缺省映射（引脚分配 D 正插）。
- 推论：插头正插时，Windows 启动后 USB3 SuperSpeed 可用；反插时 SuperSpeed 不通，设备以 USB2 工作 [推断]。社区说明页的现象与此一致 [网页: https://raw.githubusercontent.com/worproject/Rockchip-Windows-Drivers/master/README.md]。
- 固件是否打开了 DP 侧（`CMN_LANE_MUX_AND_EN` 的发送使能、`CMN_DP_RSTN`）取决于开机时 DP 是否被点亮；本板没有物理 HPD，固件判为没接显示器 [推断]。Windows 启动后 PHY0 的寄存器读数未读过。

## 开发板实测（Armbian）

| 项 | 值 |
|---|---|
| `/proc/iomem` | `fed80000-fed8ffff : fed80000.phy` |
| 内核日志 | `platform fed80000.phy: Fixed dependency cycle(s) with /i2c@feac0000/fusb302@22/connector` |
| `pclk_usbdpphy0`、`clk_usbdp_phy0_immortal` | 均为 Y（开） |
