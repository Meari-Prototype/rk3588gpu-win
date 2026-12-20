# RK3588 USB 与 DP 组合 PHY

本文件记录 RK3588 的 USB3 与 DP 组合 PHY（USBDP PHY）的地址、相关 GRF 与复位、通道对应、初始化序列、DP 速率与摆幅的设置、HPD 模拟位，以及 UEFI 固件交给系统时的状态。

- 文档号：`EXT-UDPHY`。
- 使用这些事实的模块：[USB 与 DP 组合 PHY](../../usbc-dp/typec/usbdp-phy/README.md)（`DPA-TC-PHY`）、[DP 控制器与链路训练](../../usbc-dp/output/controller/README.md)（`DPA-OUT-CTRL`）。本项目的做法写在这些模块的文档里，本文件不写。
- 本文件的外部参考源码路径以工作区上级目录为根。"主线驱动"指 `ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c`（Linux 7.4-rc1，GPL-2.0-or-later），"瑞芯微驱动"指 `ext-src/armbian-linux-rockchip-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c`（开发板 Armbian 的内核 6.1.115），"固件驱动"指 `edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/UsbDpPhyDxe/UsbDpPhyDxe.c`。

## 地址与相关块

RK3588 有两个组合 PHY。PHY0 接 USB3 OTG0 控制器与 DP0 控制器，PHY1 接 USB3 OTG1 与 DP1 [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:467-479][参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1838-1852]。

| 块 | PHY0 | PHY1 | 依据 |
|---|---|---|---|
| PHY 本体（PCS 在 `+0x4000`，PMA 在 `+0x8000`） | `0xFED80000`，长 `0x10000` | `0xFED90000` | [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:3437-3456][参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:32-33] |
| USBDPPHY GRF | `0xFD5C8000` | `0xFD5CC000` | [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:644-647][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/UsbDpPhyDxe/UsbDpPhyDxe.c:1189-1213] |
| USB2 PHY GRF（UTMI 时钟与 B 会话有效位） | `0xFD5D0000` | `0xFD5D4000` | 同上 |
| USB GRF（两个 USB3 控制器共用） | `0xFD5AC000` | 同左 | 同上 |
| VO0 GRF（DP 通道选择、AUX 极性、HPD 模拟） | `0xFD5A6000` 的 `+0x0000` | 同块的 `+0x0008` | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1565-1572] |

- PHY0 的五个软复位都在 CRU（`0xFD7C0000`）：`SOFTRST_CON02`（`+0xA08`）的 bit8 `init`、bit9 `cmn`、bit10 `lane`、bit11 `pcs_apb`；`SOFTRST_CON72`（`+0xB20`）的 bit2 `pma_apb` [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/rst-rk3588.c:41-44][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/rst-rk3588.c:692][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/UsbDpPhyDxe/UsbDpPhyDxe.c:1196-1200]。
- PHY0 的时钟：参考时钟 `clk_usbdpphy_mipidcpphy_ref`（开发板实测 24 MHz）；`clk_usbdp_phy0_immortal` 在 `GATE_CON02`（`+0x808`）bit8；`pclk_usbdpphy0` 在 `GATE_CON72`（`+0x920`）bit2；UTMI 时钟来自 USB2 PHY0 [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2091-2092][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2137-2138][参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:3440-3445]。
- CRU 的选择器 `CLKSEL_CON(n)` = `+0x300 + 4n`，门控 `GATE_CON(n)` = `+0x800 + 4n`（1 表示门关），软复位 `SOFTRST_CON(n)` = `+0xA00 + 4n`（1 表示复位）[参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk.h:487-494]。三者都按高 16 位写使能的方式写 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/UsbDpPhyDxe/UsbDpPhyDxe.c:1196-1200][推断]。
- VO0 GRF 属于 `PD_VO0` 电源域，时钟 `pclk_vo0grf` 在 `GATE_CON55`（`+0x8DC`）bit10。`PD_VO0` 的请求位在 PMU1（`0xFD8D8000`）`+0x150` bit2（0 = 请求上电），上电完成位在 `+0x290` bit17 [参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1357][参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2445]。
- USB GRF 与 USBDPPHY GRF 的时钟门控未查到（搜索过 `clk-rk3588.c` 的 `USB_GRF`、`USBDPGRF`）。固件与 Linux 都直接访问它们 [推断]。

## GRF 字段

所有 GRF 都按高 16 位写使能的方式写：写值 = `(掩码 << 16) | 值` [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:106-114][参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:419-423]。

| 寄存器 | 位 | 关 | 开 | 用途 | 依据 |
|---|---|---|---|---|---|
| USBDPPHY GRF `+0x0004` | 13 | 0 | 1 | `low_pwrn`：PMA 上电 | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1562-1563] |
| USBDPPHY GRF `+0x0004` | 14 | 0 | 1 | `rx_lfps`：USB 的 LFPS 接收 | 同上 |
| USB GRF `+0x001C` | 15:0 | `0x1100` | `0x0188` | `usb3otg0_cfg`：关闭或打开 USB3 OTG0 的 SuperSpeed 口 | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1558] |
| USB2 PHY GRF `+0x0008` | 1:0 | `0x2` | `0x3` | B 会话有效（作 USB 设备时用） | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1554-1555] |
| USB2 PHY GRF `+0x0010` | 3:2 | `0x2` | `0x3` | 同上，GRF 侧 | 同上 |
| VO0 GRF `+0x0000` | 7:0 | — | — | DP 通道选择：PHY 通道 k 占 `[2k+1:2k]`，值为该 PHY 通道承载的 DP 通道号 | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:40-41][参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:550-563] |
| VO0 GRF `+0x0000` | 8 | 0 | 1 | AUX 输出极性：1 = 反相 | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:38-39] |
| VO0 GRF `+0x0000` | 9 | 0 | 1 | AUX 输入极性：1 = 反相 | 同上 |
| VO0 GRF `+0x0000` | 10 | 0 | 1 | `DP_SINK_HPD_SEL`：1 = DP0 的 HPD 输入取自 bit11 | [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:36-37][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1655] |
| VO0 GRF `+0x0000` | 11 | 0 | 1 | `DP_SINK_HPD_CFG`：软件给出的 HPD 电平 | 同上 |

- 瑞芯微驱动写 HPD 模拟位时，bit11:10 写 `1`（HPD 低）或 `3`（HPD 高）[参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:623-634][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1655]。

## PMA 寄存器

偏移相对 PMA 基址（PHY 基址 + `0x8000`）[参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:44-79]。

| 偏移 | 名称 | 位 |
|---|---|---|
| `0x0288` | `CMN_LANE_MUX_AND_EN` | bit7:4 每个 PHY 通道的用途（1 = DP，0 = USB）；bit3:0 每个 PHY 通道的 DP 发送使能 |
| `0x028C` | `CMN_DP_LINK` | bit6:5 链路速率（0 RBR、1 HBR、2 HBR2、3 HBR3）；bit2 通道交换 |
| `0x02D0` | `CMN_SSC_EN` | bit1 ROPLL（DP 用）的扩频；bit0 LCPLL（USB 用）的扩频 |
| `0x0350` | `CMN_ANA_LCPLL_DONE` | bit7 锁定；bit6 AFC 完成 |
| `0x0354` | `CMN_ANA_ROPLL_DONE` | bit1 锁定；bit0 AFC 完成 |
| `0x038C` | `CMN_DP_RSTN` | bit3 DP 初始化复位（1 = 放开）；bit2 DP 公共复位（1 = 放开）；bit1、bit0 CDR 看门狗 |
| `0x0810 + 0x800n`～`0x081C + 0x800n` | `trsv_reg0204`～`0207` | PHY 通道 n 的 DP 驱动电流与预加重，按表写 |
| `0x0854 + 0x800n` | `trsv_reg0215` | bit1 PHY 通道 n 的发送时钟反相 |
| `0x0B84`、`0x1B84` | `TRSV_LN0/LN2_MON_RX_CDR_DONE` | bit0 PHY 通道 0、2 的 USB 接收 CDR 锁定 |

- PMA 的寄存器区长 `0x20DC` [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1381-1386]。
- 访问前提：`pclk_usbdpphy0` 门开、`pma_apb` 复位已放开。主线驱动在初始化时先放开 `pma_apb` 与 `pcs_apb`，再写 PMA [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:802-824]。门关或复位中读 PMA 的后果未查到；本项目的其他 IP 在时钟关闭时读寄存器会使总线停止响应（开发板实测，见 [VOP2 与 HDMI](../vop2-hdmi/README.md#端口%200%20的窗口、复位与%20HPD)），按同样处理 [推断]。

## 通道对应表

PHY 的四个通道与 Type-C 插座引脚的对应，以及各引脚分配在正插（Normal）与反插（Flip）时每个 PHY 通道承载的信号 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:507-548]：

| 插座引脚 | B11-B10 | A2-A3 | A11-A10 | B2-B3 |
|---|---|---|---|---|
| PHY 通道 | 0（收发） | 1（发） | 2（收发） | 3（发） |
| C、E 正插 | DP3 | DP2 | DP0 | DP1 |
| C、E 反插 | DP0 | DP1 | DP3 | DP2 |
| D 正插 | USB 接收 | USB 发送 | DP0 | DP1 |
| D 反插 | DP0 | DP1 | USB 接收 | USB 发送 |

- 主线驱动的 Type-C 缺省映射：正插时 DP 通道 0～3 依次在 PHY 通道 2、3、1、0，AUX 不反相，`sbu1-dc` 脚低、`sbu2-dc` 脚高；反插时依次在 PHY 通道 0、1、3、2，AUX 输入与输出都反相，`sbu1-dc` 脚高、`sbu2-dc` 脚低。接上时缺省按引脚分配 D 设置，原因注明"4 通道 USB 不支持" [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:626-650]。
- 引脚分配 C、E：四个 PHY 通道都分配给 DP，模式为纯 DP。D：正插时 PHY 通道 0、1 分配给 USB，2、3 分配给 DP；反插时相反。模式为 USB 加 DP [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:590-624]。

## 初始化序列

主线驱动的 `rk_udphy_init` [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:785-872]：

1. 置位全部五个复位，等 10 ms。
2. 模式含 USB 时，USBDPPHY GRF 的 `rx_lfps` 置 1。
3. `low_pwrn` 置 1；放开 `pma_apb`、`pcs_apb`。
4. 写初始化序列表与 24 MHz 参考时钟表 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:316-417]。
5. 写 `CMN_LANE_MUX_AND_EN`：bit7:4 按通道用途，bit3:0 清 0。
6. 模式含 USB 时放开 `init`；模式含 DP 时 `CMN_DP_RSTN.bit3` 置 1；等 1 µs。
7. 模式含 USB 时放开 `cmn` 与 `lane`。
8. 模式含 USB 时轮询 `CMN_ANA_LCPLL_DONE` 的 bit7 与 bit6，间隔 200 µs，最长 100 ms；再按插头方向轮询 PHY 通道 0 或 2 的 CDR 锁定。

- 第 8 步 LCPLL 不锁定时主线驱动返回 `-EPROBE_DEFER` 以便重试。注释写明：之前的软件（U-Boot）用过一次 USB 时，PLL 第一次可能锁不上，第二次可以 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:745-763]。
- PHY 已在工作、需要换模式或换方向时，主线驱动先关 USB3 OTG 的 SuperSpeed 口（USB GRF 写 `0x1100`），等 10 µs，按上面的步骤重新初始化，再打开 SuperSpeed 口（写 `0x0188`）。纯 DP 模式或仅高速 USB 时不打开 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:997-1030][参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:488-497]。
- 插头方向改变或模式改变（例如 D 换成 C）都要重新初始化 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:581-588][参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:669-675]。
- 拔出（方向为"无"）时，主线驱动把两个 SBU 直流偏置脚都拉低，并关掉 B 会话有效位 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:660-667]。
- 第 4 步两张表是瑞芯微为这块 PHY 调定的硬件参数（偏移与写入值成对，共 66 组与 73 组），芯片手册不公开这批寄存器，瑞芯微驱动与固件驱动里也有对应的表（名为 `rk3588_udphy_*`）。本项目逐项照主线驱动取用，只取数值，不取代码；本板 UEFI 固件初始化之后的读数也与两张表逐项相同，见下文“本板读数”。上游文件的许可、权利人与本项目的口径见 `THIRD-PARTY-NOTICES.md` 的“按硬件事实取用的寄存器数值”一节 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1-6]。

## DP 侧的上电、速率与摆幅

### 上电与下电

- 上电：按当前模式确保 PHY 已初始化；`CMN_LANE_MUX_AND_EN.bit3:0` 打开承载 DP 的 PHY 通道；写 VO0 GRF 的通道选择与 AUX 极性；然后等 10 ms 再发 AUX。注释写明：上电后立即发 AUX 会出错 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1048-1073]。
- 下电：`CMN_LANE_MUX_AND_EN.bit3:0` 清 0，`CMN_DP_RSTN.bit2` 清 0 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:565-579][参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1075-1085]。

### 设速率

[参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1207-1247]

1. `CMN_DP_RSTN.bit2` 清 0。
2. `CMN_DP_LINK.bit6:5` 写速率档（RBR 1.62 Gbps、HBR 2.7 Gbps、HBR2 5.4 Gbps、HBR3 8.1 Gbps）。
3. `CMN_SSC_EN.bit1` 按是否扩频写。
4. `CMN_DP_RSTN.bit2` 置 1。
5. 轮询 `CMN_ANA_ROPLL_DONE` 的 bit1 与 bit0，最长 1 ms。超时返回错误。

- 速率仅接受上面四档；通道数仅接受 1、2、4，且不超过当前引脚分配提供给 DP 的通道数 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1090-1126]。

### 设摆幅与预加重

[参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1249-1274][参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1153-1177]

1. 对每个使用中的 DP 通道 i，取承载它的 PHY 通道 n。
2. RBR、HBR 时，`trsv_reg0215.bit1` 写 PHY 通道 n 的用途位（DP 为 1）；HBR2、HBR3 时写 0。
3. 按速率档、摆幅档与预加重档查表，写 `trsv_reg0204`～`0207` 四个值。表的取值与“初始化序列”一节的两张表同属厂商调定的硬件参数，出处与口径相同，逐项取自主线驱动。

- 摆幅与预加重各为 0～3 档，两者之和不超过 3 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1132-1151]。
- 有 Type-C 复用时，RBR 与 HBR 使用单独的一张表（`rk3588_dp_tx_drv_ctrl_rbr_hbr_typec`），HBR2、HBR3 与非 Type-C 相同 [参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:204-314][参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1161-1164][参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:1573-1584]。

## UEFI 固件交给系统时的状态

- ROCK 5T 的固件设置 `PcdDp0LaneMux` = `{ 0x2, 0x3 }`：DP 通道 0、1 在 PHY 通道 2、3，模式为 USB 加 DP，方向固定为正插 [参考: edk2-rock5t/port/ROCK5T/ROCK5T.dsc:94-98][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/UsbDpPhyDxe/UsbDpPhyDxe.c:539-581]。
- 固件驱动开头注明尚缺"插头方向切换"，不接 Type-C 端口管理 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/UsbDpPhyDxe/UsbDpPhyDxe.c:5-6]。
- 社区驱动的说明页写明：Type-C 口的 USB3 仅在一个插入方向上工作；经 UEFI 的 DP 输出也仅在一个方向上工作 [网页: https://raw.githubusercontent.com/worproject/Rockchip-Windows-Drivers/master/README.md]。
- 固件驱动在模式含 DP 时向 DP 控制器驱动提供 `DpPhyProtocol`（上电、下电、配置）；DP 控制器驱动仅在检测到显示器时才调用它，见 [DesignWare DP 发送控制器](../dw-dp/README.md#UEFI%20固件的%20DP%20输出) [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/UsbDpPhyDxe/UsbDpPhyDxe.c:1139-1155]。

## 本板读数

在开发板上读回 PHY0 的 PMA 时，系统是 Windows，驱动包 30.0.1209.543，usbc 驱动不在包里，PHY0 保持 UEFI 固件交给系统时的状态。读法是只读工具 `regpeek` 的 `UDPHY0-PMA` 窗口，每次读一个寄存器（工具与读前核对见[诊断工具 › 参考](../../testing/helpers/diag-tools/reference.md)）。读数由开发板取回，证据保存在电脑上（开发板实测）。

- 读前核对：CRU `GATE_CON02` = `0x00000050`（bit8 为 0，`clk_usbdp_phy0_immortal` 开），`GATE_CON72`、`SOFTRST_CON02`、`SOFTRST_CON72` 都是 `0x00000000`，四项都满足。
- 两张表：初始化序列的 66 个偏移与 24 MHz 参考时钟的 73 个偏移逐个读回，139 个读数与 `usbc/phy_usbdp.c` 的两张表逐项相同，高 24 位都是 0。读回过程中开发板没有复位，也没有停止响应。
- 状态寄存器的读数与“UEFI 固件交给系统时的状态”一节一致：正插，USB 加 DP 2 通道，LCPLL 锁定，DP 侧没有上电。

| 偏移 | 寄存器 | 读数 | 解读 |
|---|---|---|---|
| `0x0288` | `CMN_LANE_MUX_AND_EN` | `0xC0` | PHY 通道 2、3 给 DP，0、1 给 USB；DP 发送使能全关 |
| `0x028C` | `CMN_DP_LINK` | `0x18` | 与初始化序列写入的值相同，没有设过速率 |
| `0x02D0` | `CMN_SSC_EN` | `0x8B` | bit1、bit0 都是 1 |
| `0x0350` | `CMN_ANA_LCPLL_DONE` | `0xEE` | bit7、bit6 为 1：LCPLL 锁定，AFC 完成 |
| `0x0354` | `CMN_ANA_ROPLL_DONE` | `0x3C` | bit1、bit0 为 0：ROPLL 没有锁定 |
| `0x038C` | `CMN_DP_RSTN` | `0x0A` | bit3 为 1（DP 初始化复位已放开），bit2 为 0（DP 公共复位没有放开） |
| `0x0B84` | `TRSV_LN0_MON_RX_CDR_DONE` | `0x0F` | bit0 为 1 |
| `0x1B84` | `TRSV_LN2_MON_RX_CDR_DONE` | `0x00` | bit0 为 0 |

- “设摆幅与预加重”一节的三张表只在链路训练时按档位写入，DP 侧没有上电时读不到可以核对的值，所以没有读。

## 现有驱动

| 驱动 | 版本 | 与 Type-C 的关系 | 许可证 |
|---|---|---|---|
| 主线 `phy-rockchip-usbdp.c` | Linux 7.4-rc1 | 注册为 Type-C 方向开关与模式开关，由 Type-C 框架调用 | GPL-2.0-or-later |
| 瑞芯微 `phy-rockchip-usbdp.c` | 6.1.115 | 同上；另写 VO0 GRF 的 HPD 模拟位，并模拟 IRQ_HPD 脉冲 | GPL-2.0-or-later |
| 固件 `UsbDpPhyDxe` | 本地 `edk2-rk3588` | 由 U-Boot 移植；方向与通道由 PCD 固定 | GPL-2.0-or-later（文件头声明可经作者同意改为 BSD-2-Clause-Patent）[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/UsbDpPhyDxe/UsbDpPhyDxe.c:13-19] |

本项目仅阅读上述代码以核对事实，不复制代码；寄存器数值取自主线驱动，出处与口径见“初始化序列”一节末条。

## 术语

| 术语 | 定义 |
|---|---|
| PMA、PCS | PHY 的物理媒介层与物理编码子层，各有一段寄存器 |
| LCPLL、ROPLL | PHY 的两个锁相环：LCPLL 供 USB3，ROPLL 供 DP |
| CDR | 接收端的时钟数据恢复 |
| LFPS | USB3 的低频周期信号，用于链路唤醒与握手 |
| SBU、AUX | Type-C 的边带线 SBU1、SBU2；DP 交替模式下用作 DP 的 AUX 通道 |
| RBR、HBR、HBR2、HBR3 | DP 的四档链路速率：1.62、2.7、5.4、8.1 Gbps 每通道 |
