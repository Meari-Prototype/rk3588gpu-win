# Type-C 连接器驱动的平台事实

本文件写 ROCK 5T 上 USB-C 口的硬件连接、设备树与固件 ACPI 的现状、UEFI 固件交给系统时的状态，以及本模块用到的 Windows 规则。芯片与框架本身的事实写在外部组件文档里，本文件仅链接。

- 原理图指 `edk2-rock5t/radxa_rock5t_schematic_v1.2_20250109.pdf`（Radxa ROCK 5T V1.2），页码为 PDF 的页码。
- 参考源码与设备树的路径以工作区上级目录为根。

## 这个口是哪一个

- ROCK 5T 有两个 USB-C 插座。`J11`（原理图第 30 页"Type-C Port"）是数据口，接 FUSB302 与 RK3588 的 TYPEC0；`J9`（第 33 页"Power TYPEC IN"）是电源输入，仅有 VBUS、CC 与 USB2 线，与本模块无关。
- 官方规格写明这个口"1x USB Type-C 端口（支持 OTG/DP）" [参考: 3588开发资料/rock5/rock5t/getting-started/introduction.md:117]。
- 结论：J11 在硬件上支持 DP 交替模式。

## J11 的走线

原理图第 7 页（RK3588 的 TYPEC0 引脚）与第 30 页（J11）：

| 信号 | RK3588 引脚 | 到 J11 的路径 |
|---|---|---|
| `TYPEC0_SSRX1P/N`（复用 `DP0_TX0P/N`） | AN13、AP13 | 0 Ω 串阻，到 B11、B10 |
| `TYPEC0_SSTX1P/N`（复用 `DP0_TX1P/N`） | AP14、AN14 | 100 nF 隔直，到 A2、A3 |
| `TYPEC0_SSRX2P/N`（复用 `DP0_TX2P/N`） | AN15、AP15 | 0 Ω 串阻，到 A11、A10 |
| `TYPEC0_SSTX2P/N`（复用 `DP0_TX3P/N`） | AP16、AN16 | 100 nF 隔直，到 B2、B3 |
| `TYPEC0_SBU1`（复用 `DP0_AUXP`） | AL15 | 100 nF 隔直，到 SBU1（A8） |
| `TYPEC0_SBU2`（复用 `DP0_AUXN`） | AM15 | 100 nF 隔直，到 SBU2（B8） |
| `TYPEC0_OTG_DP/DM`（USB2） | AL12、AM12 | 共模电感，到 A6/B6、A7/B7 |
| `TYPEC0_USB20_VBUSDET` | AM14 | 4.7 kΩ 接 `VCCA_3V3_S0`，恒为高 |

- 高速线上仅有 ESD 器件（BTRD10A01），没有方向切换芯片与转接驱动芯片。插头方向由 RK3588 的组合 PHY 在内部切换（第 30 页）。
- 第 7 页把这组引脚标为"USB3.0 OTG/DP1.4 Alt of TYPEC0"，"USB: U3/Gen1——Controller0；DP: RBR/HBR/HBR2/HBR3"。即组合 PHY0、USB3 OTG0 控制器与 DP0 控制器。
- TYPEC1（组合 PHY1）仅接了 SSRX1、SSTX1 两对，DP1 的 AUX 与 TX2、TX3 悬空（第 7 页）。DP1 在本板不可用。
- SBU 的直流偏置：`TYPEC0_SBU1_DC`、`TYPEC0_SBU2_DC` 各经 100 kΩ 接到 SBU1、SBU2 的隔直电容之后；SBU1、SBU2 另各有 2 MΩ 下拉（第 30 页）。这两个偏置由 GPIO 输出，按插头方向设置，见 [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md#通道对应表)。
- 原理图引脚与 PHY 通道的对应与组合 PHY 文档的"通道对应表"一致：PHY 通道 0 = SSRX1（B11、B10），1 = SSTX1（A2、A3），2 = SSRX2（A11、A10），3 = SSTX2（B2、B3）。

## FUSB302 与 5V

原理图第 30 页：

| 项 | 连接 |
|---|---|
| 型号 | FUSB302BMPX（U2602） |
| CC1、CC2 | 直接接 J11 的 A5、B5，各有 220 pF 对地电容 |
| VBUS 检测脚 | 接 `VBUS_TYPEC0` |
| VCONN 输入 | `VCC5V0_SYS` |
| VDD | `VCC_3V3_S3` |
| I2C | `I2C4_SCL-3V3`、`I2C4_SDA-3V3` |
| 中断 `INT#` | 网络 `CC_INT_L`，10 kΩ 上拉到 `VCC_1V8_S3` |
| 5V 开关 | FPF2595UCX（U4）：输入 `VCC5V0_SYS`，输出 `VBUS_TYPEC0`，使能 `TYPEC5V_PWREN_H`，限流电阻 340 Ω |
| VBUS 到板上电源的通路 | 过压保护开关 WS4684C（U2）与 VBUS 分压到 `SARADC_VIN7` 的两仅电阻均标"NC"（不贴） |

- 结论：J11 不能为开发板供电。对端供电时，VBUS 仅到 FUSB302 的检测脚与 U4 的输出端。U4 关断时能否阻断反向电流未查到（搜索过工作区的 `FPF2595`）。开发板实测（Armbian）：iPad 作为供电端接在这个口上，开发板作为受电端工作，未见异常 [参考: rock5t-usb/README.md:41]。
- U4 的限流值未查到；设备树的供电能力写 5 V、3 A [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-rock-5b-5bp-5t.dtsi:344-345]。

## GPIO

| 网络 | GPIO | 原理图 | 本驱动的用法 |
|---|---|---|---|
| `I2C4_SDA` | `GPIO2_B4`（I2C4 的 M1 复用，功能 9） | 第 13 页 AB31 | I2C |
| `I2C4_SCL` | `GPIO2_B5`（同上） | 第 13 页 AB30 | I2C |
| `TYPEC5V_PWREN_H` | `GPIO2_B6`，高有效 | 第 13 页 AD33 | 5V 开关，输出 |
| `CC_INT_L` | `GPIO3_B4`，低有效 | 第 14 页 AC29 | FUSB302 中断，输入 |
| `TYPEC0_SBU1_DC` | `GPIO0_C4` | 第 6 页 R30 | SBU1 直流偏置，输出 |
| `TYPEC0_SBU2_DC` | `GPIO0_C5` | 第 6 页 P30 | SBU2 直流偏置，输出 |

- 依据另有设备树：I2C4 的 M1 引脚、`usbc0_int` = `GPIO3_B4`、`vbus5v0_typec_en` = `GPIO2_B6` [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-rock-5b-5bp-5t.dtsi:313-325][参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-rock-5b-5bp-5t.dtsi:555-563]；`sbu1-dc-gpios` = `GPIO0_C4`、`sbu2-dc-gpios` = `GPIO0_C5` [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-rock-5t.dts:136-152]。
- ACPI 的 GPIO 编号按每个 GPIO 控制器自己的 0～31 计：A0～A7 为 0～7，B0～B7 为 8～15，C0～C7 为 16～23。固件的耳机检测脚 `GPIO4_C3` 在 ACPI 里写作 `\_SB.GPI4` 的 19 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Include/Library/GpioLib.h:32][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Es8388.asl:16-27]。因此 `GPIO3_B4` = `\_SB.GPI3` 的 12，`GPIO2_B6` = `\_SB.GPI2` 的 14，`GPIO0_C4`、`GPIO0_C5` = `\_SB.GPI0` 的 20、21。
- 开发板实测（Armbian 的运行设备树）：`int-n-gpios` 为 GPIO3 的 12，`sbu1-dc-gpios`、`sbu2-dc-gpios` 为 GPIO0 的 20、21，与上表一致。
- `CC_INT_L` 上拉到 1.8 V，`GPIO3_B4` 所在的电源域按 1.8 V 工作 [推断]。

## 设备树

| 项 | 主线 Linux 7.4-rc1 | 开发板上的 Armbian（瑞芯微内核 6.1.115） |
|---|---|---|
| FUSB302 节点 | `status = "fail"`。注释写明：板子发 PD 消息太晚时，供电器会硬复位并切断 VBUS，使整板复位。这一条针对由这个口供电的 ROCK 5B；5T 的设备树仅把电源角色改为 `source` [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-rock-5b-5bp-5t.dtsi:318-345][参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-rock-5t.dts:143-145] | 启用 |
| 连接器角色 | 数据双角色；5T 改为电源 `source` | 电源双角色、数据双角色、`try-power-role = "sink"`（开发板实测） |
| PD 版本 | 2.0 版本 1.2 | 开发板实测：经用户覆盖固定为 PD 2.0（`pd-revision = <0x200>`）[参考: rock5t-usb/README.md:45-49] |
| 交替模式 | `svid = 0xff01`，`vdo = 0xffffffff` | 同左，但用户覆盖把 `altmodes` 设为 `disabled`，Armbian 下不进入 DP 交替模式 [参考: rock5t-usb/README.md:45-49] |
| 连接器的端口 | port@0 接 USB3 OTG0 控制器（角色切换），port@1 接组合 PHY0 的 SuperSpeed 端点，port@2 接组合 PHY0 的 SBU 端点 | port@1 接组合 PHY0（开发板实测） |
| 组合 PHY0 | `mode-switch`、`orientation-switch` [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-rock-5b-5bp-5t.dtsi:1016-1035] | `svid = 0xff01`、`orientation-switch`（开发板实测） |
| DP0 | 未启用 | 启用，输入接 VP2（开发板实测） |
| USB3 OTG0 | `usb-role-switch` [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-rock-5b-5bp-5t.dtsi:1049-1059] | `dr_mode = "otg"`（开发板实测） |

- 开发板实测（Armbian）：FUSB302 的 Linux 设备名为 `4-0022`，端口管理日志在 `/sys/kernel/debug/usb/tcpm-4-0022/log` [参考: rock5t-usb/README.md:107]。

## UEFI 固件的 ACPI

| 节点 | 内容 | 依据 |
|---|---|---|
| `\_SB.I2C4` | `_HID` `RKCP3001`、`_UID` 4；`0xFEAC0000` 一页；中断 GSIV 353；`_DSD` 的 `i2c,clk-rate` 与 `rockchip,bclk` 都是 198 MHz；没有 `_STA`，恒存在 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/I2c.asl:82-104] |
| `\_SB.GPI0`、`GPI2`、`GPI3` | `_HID` `RKCP3002`；`0xFD8A0000`、`0xFEC30000`、`0xFEC40000`；中断 GSIV 309、311、312 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Gpio.asl:13-112] |
| `\_SB.XHC0` | USB3 OTG0 作为仅主机的 xHCI：`PNP0D10`，`0xFC000000` 长 `0x400000`，GSIV 252；没有根集线器端口的子节点与 `_PLD` | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Usb3Host0.asl:11-23] |
| ROCK 5T 的 DSDT | 包含 `Gpio.asl`、`I2c.asl`、`Usb3Host0.asl`；没有 FUSB302 的节点 | [参考: edk2-rock5t/port/ROCK5T/AcpiTables/Dsdt.asl:24-50] |

- I2C4 的引脚复用由固件在 I2C 总线初始化时设置：总线 4 列在 `PcdI2cSlaveBuses` 里时，固件调用 `I2cIomux(4)` 把 `GPIO2_B4`、`GPIO2_B5` 设为功能 9 [参考: fusb302/README-zh.md:16][参考: edk2-rock5t/port/ROCK5T/Library/RockchipPlatformLib/RockchipPlatformLib.c:186-190]。开发板上的固件（release9）含 FUSB302 检测，总线 4 已在列表里 [参考: fusb302/README-zh.md:28-38]。
- 开发板实测（Armbian 的中断表）：I2C4 的中断为 `GICv3 353`，与固件 ACPI 一致。

## UEFI 固件交给系统时的状态

- FUSB302：固件检测一次对端，发现受电设备时保持 Rp 并开 5V；其余情况软复位回缺省（Rd）并关 5V。检测规则见 [FUSB302 Type-C 端口控制器](../../../external/fusb302/README.md#UEFI%20固件的检测)。
- 开发板实测：开机时接着受电集线器，Windows 下读 GPIO2 得 `SWPORT_DR_L` = `0x00004000`、`EXT_PORT` bit14 = 1，5V 开着；开机时接着带充电器的集线器，`SWPORT_DR_L` = `0x00000000`、`SWPORT_DDR_L` = `0x00004000`，5V 关 [参考: fusb302/README-zh.md:43-44]。
- 组合 PHY0：固件按"DP 2 通道加 USB3、正插"初始化，反插时 USB3 的 SuperSpeed 不通，见 [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md#UEFI%20固件交给系统时的状态)。
- `GPIO0_C4`、`GPIO0_C5`（SBU 直流偏置）：固件的平台库没有设置这两个脚：在 `edk2-rock5t/port/ROCK5T/Library/RockchipPlatformLib/RockchipPlatformLib.c` 里搜索 `GPIO_PIN_PC4`、`GPIO_PIN_PC5`，仅命中 GPIO2、GPIO3 的 HDMI 引脚。
- 开发板实测（Windows 运行中，USB-C 口未接设备）：
  - GPIO0（`0xFD8A0000`）：`SWPORT_DR_H` = `0x00000000`，`SWPORT_DDR_H` = `0x00000000`，`EXT_PORT` = `0x3FE0E792`。`GPIO0_C4`（bit20）、`GPIO0_C5`（bit21）都是输入，读到 C4 为 0、C5 为 1：两个偏置脚都没有被驱动。
  - PMU2 IOC（`0xFD5F4000`）`+0x08` = `0x00008000`：`GPIO0_C4`、`GPIO0_C5` 的复用值为 0（GPIO）。
  - GPIO2（`0xFEC30000`）：`SWPORT_DR_L` = `0x00000000`，`SWPORT_DDR_L` = `0x00004000`，`EXT_PORT` bit14 = 0：`GPIO2_B6` 是输出、驱动为低，5V 关。
- 开发板实测（Armbian，未接设备）：`GPIO0_C4`、`GPIO0_C5` 的复用未被占用（`MUX UNCLAIMED`），由 GPIO 子系统以 `sbu1-dc`、`sbu2-dc` 设为输出低；`GPIO2_B6` 为 `vbus5v0-typec` 输出低；`GPIO3_B4`（pin 108）属 `usbc0-int`。FUSB302 的 tcpm 日志停在 `SNK_UNATTACHED`，`Start toggling`（双角色轮询，`cc:=2`）。

## Windows

- Windows 上，FUSB302 通过 I2C4（`ACPI\RKCP3001\4`）收发，GPIO 由社区驱动 `rk3xgpio` 提供。I2C4 需要补丁版 `rk3xi2c`，使缓冲区映射在 DPC 中执行，满足内核的 IRQL 限制。见 [I2C 控制器的补丁](../../../external/rockchip-windows-drivers/README.md#i2c-控制器的补丁)。
- 开发板实测：系统自带的 `UcmCx.sys`（181 760 字节）、`UcmTcpciCx.sys`（188 928 字节）与 `UrsSynopsys.inf`、`ufxsynopsys.inf` 都在。
- Windows 下 FUSB302 没有驱动；5V 停在固件留下的状态，运行中才接上的受电设备没有 5V [参考: fusb302/README-zh.md:23]。
- 端口控制器框架、能力表与双角色的规则见 [Windows Type-C 连接器框架](../../../external/windows-typec/README.md)。本模块用到的结论：
  - FUSB302 没有 PD 状态机，按微软的划分写 UcmTcpciCx 的客户端驱动；寄存器语义按 TCPCI 映射。
  - 能力表写在连接器子设备的 `_DSD` 里；没有能力 ID 8 时 UcmTcpciCx 不进入交替模式。
  - 桌面版 Windows 没有 USB 功能栈，固件也没有 URS 设备，因此 Windows 下这个口的数据角色仅为 DFP（主机）。
  - UcmTcpciCx 的 HPD 通知仅有"低"与"高"，没有 IRQ_HPD。
