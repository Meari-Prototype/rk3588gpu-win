# RK3588 HDMI 接收控制器

本文件记录 RK3588 的 HDMI 接收控制器与 ROCK 5T 上 HDMI 输入口的事实：板上连接、寄存器窗口、中断、电源域、时钟、复位、引脚、能力上限、帧与音频的输出方式，以及 Linux 驱动的版本与许可证。寄存器的偏移、位与 Linux 驱动的寄存器序列见 [registers.md](registers.md)。

- 文档号：`EXT-HRX`。
- 使用这些事实的模块：[HDMI 输入采集](../../hdmi-rx/README.md)（`HRX`）的四个小模块。本项目的做法写在各模块的文档里，本文件不写。
- 接收控制器：Synopsys DesignWare HDMI RX 控制器与它的 PHY，设备树兼容串 `rockchip,rk3588-hdmirx-ctrler` 与 `snps,dw-hdmi-rx` [参考: ext-src/linux-mainline-hdmirx/Documentation/devicetree/bindings/media/snps,dw-hdmi-rx.yaml:1-40]。本目录简称"接收控制器"。

## 依据的来源

下表的外部参考源码路径以工作区上级目录为根；`ref/` 开头的路径在 `rk3588gpu-win` 下。全部只读。

| 简称 | 内容 | 本地路径 | 版本 | 许可证 |
|---|---|---|---|---|
| 主线驱动 | `snps_hdmirx` 驱动、设备树绑定、`pinctrl-rockchip.c`、RK3588 设备树 | `ext-src/linux-mainline-hdmirx/` | Linux 7.4-rc1 | GPL-2.0，仅阅读 |
| 主线时钟与电源域 | `clk-rk3588.c`、`rst-rk3588.c`、`pm-domains.c` | `ext-src/linux-mainline-video/` | Linux 7.4-rc1 | GPL-2.0，仅阅读 |
| 厂商驱动 | 瑞芯微内核的 `rk_hdmirx` 驱动、`rockchip_i2s_tdm.c`、`rockchip_hdmi.c` | `ext-src/rockchip-kernel-6.1-hdmirx/` | `develop-6.1` 分支 | GPL-2.0，仅阅读 |
| 厂商设备树 | `rk3588.dtsi`、`rk3588s.dtsi` 与评估板设备树 | `ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/` | `develop-6.1` 分支 | GPL-2.0 或 MIT，仅阅读 |
| 原理图 | Radxa ROCK 5T 原理图 v1.2 | `edk2-rock5t/radxa_rock5t_schematic_v1.2_20250109.pdf` | v1.2 | Radxa 公开文档 |
| 技术参考手册 | RK3588 TRM V1.0 两册；第二册第 25 章 HDMI RX（PDF 第 2938～3129 页）补两份 Linux 驱动没有写明的寄存器位与顺序 | `ext-src/rk3588-trm/`（第 25 章已抽成文本 `text/part2-ch25-hdmirx.txt`） | V1.0 | Rockchip 公开文档，仅阅读 |
| 社区 Windows 驱动 | `rk3xgpio`、`pl330dma` | `audio/Rockchip-Windows-Drivers/` | 见 [Rockchip Windows 社区驱动与固件 ACPI](../rockchip-windows-drivers/README.md) | Apache-2.0 |
| 固件 ACPI | GPIO 节点、ROCK 5T 的 DSDT | `edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/`、`edk2-rock5t/port/ROCK5T/AcpiTables/` | 见同上 | BSD-2-Clause-Patent |

- 寄存器的含义取自主线驱动与厂商驱动，TRM 第 25 章补两份驱动没有写明的事实。两份驱动的做法相同时写"两份驱动"；仅一份有的，写明出处。
- 开发板实测的读数取自开发板上的 Armbian（厂商内核 6.1.115，接收控制器由 `rk_hdmirx` 驱动）。

## 板上的连接

ROCK 5T 原理图第 16 页（VI-HDMI2.0 RX）与第 8、13、14 页。HDMI 输入口 J5 的 TMDS 数据与时钟线经 ESD 器件接 RK3588 的 `HDMI_RX_D0P`～`HDMI_RX_D2N`、`HDMI_RX_CLKP`、`HDMI_RX_CLKN`，即接收控制器的 PHY（原理图第 8 页 `RK3588_T(HDMI20 RX)`、第 16 页 ED4800 与 ED4805）。

| 信号 | SoC 引脚与功能 | 板上电路 | 极性 |
|---|---|---|---|
| 5V 检测 `HDMIIRX_DET_L` | `GPIO2_B7`，用作 GPIO 输入 | 插头第 18 脚的 5V（信号源供电）经 100 kΩ 与 51 kΩ 分压驱动三极管 Q2；Q2 导通时把 `HDMIIRX_DET_L`（经 100 kΩ 上拉到 1.8 V）拉低 | 低电平 = 信号源接上并供 5V |
| 热插拔输出 `HDMIIRX_HPDOUT_H` | `GPIO3_D4`，功能 `HDMI_RX_HPDOUT_M1` | 经 10 kΩ 驱动三极管 Q1，Q1 打开 P 沟道 MOS 管 Q4802，后者把插头第 18 脚的 5V 经 1 kΩ 接到第 19 脚 HPD | 高电平 = HPD 有效。HPD 的电压取自信号源的 5V |
| DDC 时钟 `HDMI_RX_SCL_M1` | `GPIO3_D2`，功能 `HDMI_RX_SCL_M1` | 经电平转换器 U4302（RS0102）接插头第 15 脚。A 侧电源为 `VCC_3V3_S0`，B 侧电源为插头的 5V，`OE` 接 `VCC_3V3_S0` | — |
| DDC 数据 `HDMI_RX_SDA_M1` | `GPIO3_D3`，功能 `HDMI_RX_SDA_M1` | 同上，接插头第 16 脚 | — |
| CEC `HDMI_RX_CEC` | `GPIO3_D1`，功能 `HDMI_RX_CEC_M1` | 经 MOS 管 Q4803 做电平转换，接插头第 13 脚；插头侧经 27 kΩ 上拉到 3.3 V | — |

- 依据：原理图第 16 页（Q4802、Q1、Q2、U4302、Q4803 与 J5）；第 13 页 `GPIO2_B7` 一行的网络名 `HDMIIRX_DET_L`；第 14 页 `GPIO3_D1`～`GPIO3_D4` 四行的功能列与网络名。
- 设备树与原理图一致：主线的 ROCK 5T 设备树把 `GPIO2_B7` 作为 5V 检测脚，低有效 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-rock-5t.dts:58-61、:98-102]；引脚复用为 `hdmim1_rx_cec`、`hdmim1_rx_hpdin`、`hdmim1_rx_scl`、`hdmim1_rx_sda`，即 `GPIO3_D1`～`GPIO3_D4` 的功能 5 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-rock-5b-5bp-5t.dtsi:237-240][参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base-pinctrl.dtsi:598-623]。
- 设备树里的 `hdmim1_rx_hpdin` 是 `GPIO3_D4` 的功能 5，原理图上这个功能名为 `HDMI_RX_HPDOUT_M1`，方向为 SoC 输出。
- 开发板实测：Armbian 的设备树里，接收控制器的 5V 检测为 `GPIO2` 的第 15 脚、低有效，HPD 输出为高有效（`hpd-trigger-level` = 1）。
- 原理图第 13 页的启动配置表没有使用 `GPIO2_B7`；第 14 页 `GPIO3_D1`～`GPIO3_D4` 的名称带 `_d`，表示上电缺省下拉。
- 插头没有接信号源时，DDC 的 B 侧与 HPD 都没有电，信号源一侧看不到接收端。

## 寄存器窗口、中断与地址宽度

| 资源 | 值 | 依据 |
|---|---|---|
| 寄存器窗口 | `0xFDEE0000`，长 `0x6000` | [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:313-315]；开发板实测 `/proc/iomem`：`fdee0000-fdee5fff : fdee0000.hdmirx-controller hdmirx_regs` |
| `cec` 中断 | SPI 177（GSIV 209），电平、高有效 | [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:316-319] |
| `hdmi` 中断 | 主线：SPI 178（GSIV 210）。厂商：SPI 436（GSIV 468）。见下一节 | [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:316-319][参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588.dtsi:431-434] |
| `dma` 中断 | SPI 179（GSIV 211），电平、高有效 | 同上两处 |
| 5V 检测的中断 | `GPIO2` 第 15 脚的 GPIO 中断，双沿 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2637-2653] |
| IOMMU | 无 | 主线驱动的注释写明接收控制器不经 IOMMU [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2957-2963] |
| DMA 地址宽度 | 32 位，仅能访问物理地址 4 GB 以下 | 同上；帧地址寄存器为 32 位 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:100-104] |
| 缓存一致性 | 非一致：设备树没有 `dma-coherent` | [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:313-342] |
| 帧内存的预留 | 主线设备树为它预留 160 MiB 的连续内存，范围 4 GB 以下，64 KB 对齐 | [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:40-47] |

- GSIV = GIC SPI 号 + 32。
- 开发板实测 `/proc/interrupts`（厂商内核，刚开机、未接信号源）：`GICv3 468 Level rk_hdmirx-hdmi` 计数 2，`GICv3 211 Level rk_hdmirx-dma` 计数 0，`rockchip_gpio_irq 15 Edge rk_hdmirx-5v` 计数 0；没有 `cec` 一行。

## hdmi 中断与 BL31

- 厂商 BL31 把接收控制器的 `hdmi` 中断改道。主线驱动的注释写明：瑞芯微下游版本的 TF-A 重新映射了这路中断，并要求使用厂商专用的固件接口；主线驱动不支持这一接口，探测时若这路中断不工作，驱动报错并要求使用开源 TF-A [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2402-2410]。
- 主线驱动检测这路中断的方法：打开中断后发起一次 PHY 寄存器读，读完成由 `hdmi` 中断通知；20 ms 内没有收到即判为不工作 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2374-2390][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:842-877]。
- 厂商驱动经 SMC 调用 BL31：`sip_fiq_control` 打开或关闭 `RK_IRQ_HDMIRX_HDMI` 的 FIQ；`sip_hdmirx_config` 下发 `HDMIRX_INFO_NOTIFY`、`HDMIRX_AUTO_TOUCH_EN`、`HDMIRX_REG_PRE_FETCH` 等请求 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1377-1386][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:2440-2446][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3410-3420]。这些请求的语义在 BL31 中实现，没有公开源码。
- 开发板上的 BL31 是瑞芯微的闭源版本，见 [Mali-G610 的电源与时钟](../mali-g610/power-clock.md)。开发板实测：Armbian 厂商内核下 `hdmi` 中断计入 GSIV 468，即厂商设备树的 SPI 436。
- 推论：在开发板的固件下，SPI 178 由 BL31 作为安全中断处理，Windows 收不到；SPI 436 仅在经 SMC 打开 FIQ 之后才会出现 [推断]。未在 Windows 下验证。
- `cec` 与 `dma` 两路中断在主线与厂商设备树中相同，厂商驱动直接使用，不经 BL31 [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588.dtsi:431-434]。

## 电源域

- 接收控制器在 `PD_VO1` 电源域 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:335]。I2S7 也在这个域 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:189]。
- 开发板实测（Armbian 的电源域列表）：`vo1` 域下有两个 HDMI 输出控制器（`0xFDE80000`、`0xFDEA0000`）、接收控制器与三个 I2S（`0xFDDF0000`、`0xFDDF4000`、`0xFDDF8000`）。因此显示输出工作时 `PD_VO1` 一直上电。
- `PD_VO1` 的请求位是 PMU1（`0xFD8D8000`）`+0x150` 的 bit3（0 = 请求上电），上电完成位是 `+0x290` 的 bit18（1 = 已上电）[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:1358]。显示一侧对这两位的用法见 [显示控制器 VOP2 与 HDMI](../vop2-hdmi/README.md#第二个口的上电前提)。
- 开发板实测（Armbian）：`vo1` 域为 `on`，接收控制器的运行时状态为 `active`。Windows 下的读数未确认。

## 时钟

CRU 的基址是 `0xFD7C0000`，`CLKSEL_CON(n)` = `0x300` + 4n，`CLKGATE_CON(n)` = `0x800` + 4n，`SOFTRST_CON(n)` = `0xA00` + 4n；PMU1CRU 的寄存器在 CRU 基址 `+0x30000` 起 [参考: linux/soc/clk.h:481-511]。门控位为 1 表示门关。这些寄存器的高 16 位是写使能位，写入时仅改动写使能位为 1 的位。

| 时钟 | 设备树名 | 父时钟 | 门控 | 选源与分频 | 开发板实测频率（Armbian） |
|---|---|---|---|---|---|
| `ACLK_HDMIRX` | `aclk` | `aclk_hdmirx_root` | `CLKGATE_CON(61)` bit9 | 父时钟 `CLKSEL_CON(128)`：bit12 选 GPLL 或 CPLL，`[11:7]` 分频；父时钟门控 `CLKGATE_CON(59)` bit1 | 500 MHz（CPLL 1500 MHz ÷ 3） |
| `CLK_HDMIRX_AUD` | `audio` | `clk_hdmirx_aud_src` 或小数分频 | `CLKGATE_CON(61)` bit14 | 源 `CLKSEL_CON(138)`：bit8 选 GPLL 或 AUPLL，`[7:0]` 分频，门控 `CLKGATE_CON(61)` bit12；小数分频 `CLKSEL_CON(139)`，门控 bit13；选择 `CLKSEL_CON(140)` bit0 | 99 MHz（未用于采集音频时的值） |
| `CLK_CR_PARA` | `cr_para` | 24 MHz 晶振、PPLL 或 SPLL | PMU1CRU `PMU_CLKGATE_CON(4)` bit11 | `PMU_CLKSEL_CON(15)`：`[6:5]` 选源，`[4:0]` 分频 | 24 MHz |
| `PCLK_HDMIRX` | `pclk` | `pclk_vo1_root` | `CLKGATE_CON(61)` bit10 | 父时钟门控 `CLKGATE_CON(59)` bit4 | 150 MHz |
| `CLK_HDMIRX_REF` | `ref` | `aclk_hdcp1_root` | `CLKGATE_CON(61)` bit11 | 父时钟 `CLKSEL_CON(128)` `[6:5]` 选源、`[4:0]` 分频，门控 `CLKGATE_CON(59)` bit0；它的源 `clk_hdmitrx_refsrc` 由 `CLKSEL_CON(157)` 设置，门控 `CLKGATE_CON(65)` bit9 | 428.571429 MHz |
| `PCLK_S_HDMIRX` | `hclk_s_hdmirx` | `pclk_vo1_s_root` | `CLKGATE_CON(65)` bit8 | 父时钟门控 `CLKGATE_CON(59)` bit5 | 100 MHz |
| `HCLK_VO1` | `hclk_vo1` | `hclk_vo1_root` | `CLKGATE_CON(59)` bit9 | 父时钟门控 `CLKGATE_CON(59)` bit2 | 198 MHz |

- 依据：设备树的时钟表 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:320-333]；各时钟的寄存器 [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1895-1915][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1954-1968][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1992-1993][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2285-2287][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2441][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:640-648]。
- `aclk_hdcp1_root` 同时是两个 HDMI 输出控制器参考时钟 `clk_hdmitx0_ref`、`clk_hdmitx1_ref` 的父时钟（开发板实测时钟树）。改它的频率会影响 HDMI 输出。
- 主线驱动把参考时钟的频率按常数 428571429 Hz 写进接收控制器的定时器基准寄存器 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:995-1004]。与开发板实测的 `clk_hdmirx_ref` 相同。
- `CLK_CR_PARA` 是 PHY 配置接口的时钟。主线驱动按 24 MHz 设置 PHY 的参考频率选择 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:935-936]。
- 输入音频时，`CLK_HDMIRX_AUD` 设为采样率 × 128，并按音频 FIFO 的水位做百万分之几的微调，见 [registers.md](registers.md#音频)。
- 上表各时钟在 Windows 下的门控与频率未确认。

## 复位

| 复位 | 寄存器与位 | 设备树名 |
|---|---|---|
| `SRST_A_HDMIRX` | `SOFTRST_CON(61)` bit9 | `axi` |
| `SRST_P_HDMIRX` | `SOFTRST_CON(61)` bit10 | `apb` |
| `SRST_HDMIRX_REF` | `SOFTRST_CON(61)` bit11 | `ref` |
| `SRST_A_HDMIRX_BIU` | `SOFTRST_CON(59)` bit7 | `biu` |
| `SRST_P_S_HDMIRX` | `SOFTRST_CON(65)` bit8 | 设备树未使用 |

- 依据 [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:580][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:602-604][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:640][参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:336-338]。复位寄存器位为 1 表示复位有效。
- 主线驱动上电时先打开全部时钟，再同时置位四根复位线，等 150 µs，同时撤销，再等 150 µs [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2490-2513]。
- 主线驱动处理信号变化时只复位 `axi` 一根线，用于复位帧 DMA [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:201-206][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1786-1801]。

## GRF 与引脚

| 块 | 基址 | 寄存器 | 位 | 用途 | 依据 |
|---|---|---|---|---|---|
| `SYS_GRF` | `0xFD58C000` | `SOC_CON1`（`+0x304`） | bit1 `HDMIRXPHY_SRAM_EXT_LD_DONE` | PHY 初始化时置 1，表示外部加载完成 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:18-24][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:946-953] |
| `SYS_GRF` | 同上 | `SOC_STATUS1`（`+0x384`） | bit10 `HDMIRXPHY_SRAM_INIT_DONE` | PHY 的 SRAM 初始化完成 | 同上 |
| `VO1_GRF` | `0xFD5A8000` | `VO1_CON2`（`+0x08`） | bit1 `HDMIRX_SCLIN_MSK`、bit2 `HDMIRX_SDAIN_MSK` | 两份驱动都在上电后置 1。位名的含义未确认 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2396-2400][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4255-4270] |
| `VO1_GRF` | 同上 | `VO1_CON2` bit10、`VO1_CON1`（`+0x04`）bit8 | `HDCP1_GATING_EN`、`HDCP1_P0_GPIO_IN_SEL` | 仅厂商驱动设置，与 HDCP 1.x 有关 | [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:24-32] |
| `BUS_IOC` | `0xFD5F8000` | `GPIO3D_IOMUX_SEL_L`（`+0x78`） | `[7:4]` D1、`[11:8]` D2、`[15:12]` D3 | 写 5 选接收控制器功能 | 见下文 |
| `BUS_IOC` | 同上 | `GPIO3D_IOMUX_SEL_H`（`+0x7C`） | `[3:0]` D4 | 写 5 选 HPD 输出功能 | 见下文 |
| `BUS_IOC` | 同上 | `GPIO2B_IOMUX_SEL_H`（`+0x4C`） | `[15:12]` B7 | 0 为 GPIO，5V 检测用 | 见下文 |
| `VCCIO3_5_IOC` | `0xFD5FA000` | `GPIO3D_P`（`+0x13C`） | 每脚 2 位，D1 为 `[3:2]`～D4 为 `[9:8]` | 0 = 不上拉不下拉 | 见下文 |
| `VCCIO3_5_IOC` | 同上 | `+0x078`（名称未查到） | 每脚 4 位，D2 为 `[11:8]`、D3 为 `[15:12]` | 驱动强度。两份设备树都不设 | [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3276][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3366-3389] |
| `VCCIO3_5_IOC` | 同上 | `+0x23C`（名称未查到） | 每脚 1 位，D2 为 bit2、D3 为 bit3 | 1 = 打开施密特输入；写入时高 16 位为写使能 | [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3333][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3391-3412][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3920-3950] |
| `GPIO3` | `0xFEC40000` | `EXT_PORT`（`+0x70`） | bit25 D1、bit26 D2（SCL）、bit27 D3（SDA）、bit28 D4（HPD 输出） | 脚的输入电平；复用为接收控制器的功能 5 时是否仍反映脚上的电平未验证 [推断]。时钟 `PCLK_GPIO3` 的门控是 `CLKGATE_CON(17)` bit2 | [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:3608-3612][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1105-1106][参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:149] |

- GRF 与 IOC 的寄存器同样以高 16 位为写使能位。
- 引脚复用寄存器的位置：IOC 的基址 `0xFD5F0000` [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:729-730]；GPIO1～GPIO4 的复用寄存器在 IOC `+0x8000` 起，每个 GPIO 组 0x20 字节，每 8 脚两个寄存器，每脚 4 位 [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:1480-1490][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:1536-1540][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:4587-4593]。RK3588 的引脚控制描述没有复用路由表，这四个脚不需要另设 GRF 路由位 [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:5677-5685]。
- 上下拉寄存器 [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3240][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3307]；RK3588 的上下拉编码中 0 为不上拉不下拉 [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3670-3675][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3790-3800]。主线设备树把四个脚设为不上拉不下拉；厂商设备树把 SCL、SDA 另设为施密特输入 [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s-pinctrl.dtsi:612-636]。两份设备树给全部 I2C 脚与 HDMI 输出口的 DDC 脚都设施密特输入（输出口的 DDC 脚另设驱动强度 5）[参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base-pinctrl.dtsi:668-672][参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-base-pinctrl.dtsi:795-801]。开发板实测（Windows，采集驱动不写这两项时）：`0x23C` 读 `0x00000000`（两脚施密特都关），`0x078` 读 `0x00006666`。IO 电压域：厂商内核的 IO 电压域驱动没有 RK3588 的表，Linux 不为这几个脚设电压域 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/soc/rockchip/io-domain.c:553-640]。
- 固件不设置这四个脚的复用：在 `edk2-rock5t` 全文搜索 `HDMI_RX`、`HDMIRX` 与 `hdmirx`，只命中 `reference/linux/` 下的 Linux 设备树，ROCK 5T 的平台库 `RockchipPlatformLib.c` 中没有设置这四个脚的语句。固件 DSDT 的 `PINC` 节点（`PRP0001`，兼容串 `rockchip,rk3588-pinctrl`）只声明 IOC 窗口，Windows 下没有驱动绑定它 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Gpio.asl:144-170]。
- 5V 检测脚所在的 GPIO2 控制器由固件 DSDT 的 `\_SB.GPI2` 声明（`RKCP3002`，`_UID` 2，`0xFEC30000`），由社区驱动 `rk3xgpio` 驱动 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/Gpio.asl:66-90]。输入电平寄存器 `EXT_PORT` 在 `+0x70` [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:149]。
- `rk3xgpio` 是内存映射的 GPIO 控制器驱动，支持中断，双沿中断由 GPIO 类扩展模拟 [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:846][参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:913-917]。它不实现引脚功能配置的回调 [参考: audio/Rockchip-Windows-Drivers/drivers/gpio/rk3xgpio/rk3xgpio.c:320-412]。

## 能力上限

| 项 | 上限或取值 | 依据 |
|---|---|---|
| 分辨率 | 宽 640～4096，高 480～2160 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:174-185] |
| 像素时钟 | 20～600 MHz | 同上 |
| 扫描方式 | 逐行与隔行 | 同上 |
| 时序标准 | CEA-861 | 同上 |
| 色彩格式 | RGB、YCbCr 4:4:4、4:2:2、4:2:0 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:59-64] |
| 位深 | 主线驱动按 8 位存储；厂商驱动对 4:2:2 与 4:2:0 另支持 10 位存储（`NV20`、`NV15`） | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1148-1177][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:1740-1765] |
| TMDS 字符率 | 不超过 600 MHz；超过 340 MHz 时信号源经 SCDC 设置 1/40 时钟比，驱动随之设置 PHY | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:908-926] |
| 4K | 3840×2160 与 4096×2160 的 60 Hz：RGB 与 4:4:4 的 8 位为 594 MHz，在上限内；4:2:0 为 297 MHz | 由上面三行计算 |

- Radxa 的 HDMI RX 文档写明接口支持 HDMI 2.0、最高 2160p@60Hz，并给出厂商内核下 4K NV12 的采集示例 [参考: 3588开发资料/common/dev/_hdmi-rx.mdx:1-60]。ROCK 5T 的页面引用这一公共页 [参考: radxa-docs/docs/rock5/rock5t/app-development/hdmi-rx.md:1-15]。
- 两份驱动都不支持 HDMI 2.1 的 FRL 传输。

## 帧怎样写进内存

- 接收控制器自带帧 DMA，把每帧写进一块物理连续的缓冲区：Y 平面的地址写 `DMA_CONFIG2`，UV 平面的地址写 `DMA_CONFIG3`，都是 32 位物理地址 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1633-1636]。
- 存储格式随输入色彩格式而定，硬件不做色彩空间转换：RGB 存为 BGR24（每像素 3 字节），4:4:4 存为 NV24，4:2:2 存为 NV16，4:2:0 存为 NV12 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1032-1064][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1148-1177]。存储格式字段另有 `STORE_RGBA_ARGB` 一值，两份驱动都没有使用，行为未验证。
- 行距为一行的字节数按 64 字节向上取整；UV 平面紧跟 Y 平面，起点 = Y 起点 + 行距 × 高。两份驱动都这样计算，都不写行距寄存器 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1284-1313][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1529-1540][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:2061-2062]。因此硬件按这一规则排列各行 [推断]。
- 两个地址寄存器有影子作用：驱动在一帧中途的"行标志"中断里写下一块缓冲的地址，在帧结束的"DMA 空闲"中断里把上一块缓冲交出。因此至少需要两块缓冲轮转，详见 [registers.md](registers.md#帧%20DMA)。
- 开始采集后的前 6 帧由驱动丢弃，主线驱动的注释写明这些帧从 DMA 出来是全零 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2006-2008]。
- 隔行输入时，一块缓冲收两场，两场交织存放 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1275-1278][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2010-2011]。
- 最大一帧：4096×2160 的 BGR24 或 NV24，行距 12288 字节，共 26 542 080 字节（约 25.3 MiB）。

## EDID、热插拔与 SCDC

- EDID 由接收控制器内部的 EDID 存储提供，不使用外部 EEPROM。驱动经寄存器逐字节写入，DDC 从地址为 `0x50` [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:555-598]。
- EDID 的长度：主线驱动最多写 4 块（512 字节），厂商驱动最多写 2 块（256 字节）[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:49-50][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:66]。EDID 存储的实际容量未确认。
- 两份驱动自带的缺省 EDID：主线为 2 块、TMDS 上限 300 MHz（4K 30 Hz）；厂商有 340 MHz、600 MHz 与带 HDR 的三份，各 2 块 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2421-2456][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:312-420]。两份 EDID 的音频数据块都声明 2 声道 LPCM，采样率 32、44.1、48 kHz。
- 热插拔由驱动控制：`SCDC_CONFIG` 的 `HPDLOW` 与 `CORE_CONFIG` 共同决定 HPD 输出；撤销 HPD 后至少等 100 ms 再重新置 HPD，主线驱动另加 43 ms [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:539-553]。
- 接收控制器内部有 SCDC 从设备。信号源经 SCDC 写入 TMDS 时钟比后，驱动读 `SCDC_REGBANK_STATUS1` 并设置 PHY [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:908-926]。

## 输入音频的通路

- 接收控制器从 HDMI 数据岛解出音频，放进内部的音频 FIFO，经 I2S 输出 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2792-2809]。它也有 S/PDIF 输出，主线驱动注册了该接口但拒绝使用 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2911-2926]。
- I2S 的接收端是 I2S7（8 通道，仅接收）：

| 项 | 值 | 依据 |
|---|---|---|
| 寄存器窗口 | `0xFDDF8000`，长 `0x1000` | [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:179-193] |
| 中断 | SPI 187（GSIV 219） | 同上 |
| DMA | DMAC2（`0xFED10000`）的外设请求号 21 | 同上；DMAC2 的基址见 [Rockchip Windows 社区驱动与固件 ACPI](../rockchip-windows-drivers/README.md#DMA%20节点) |
| 时钟 | `MCLK_I2S7_8CH_RX`（`CLKGATE_CON(60)` bit3，源 `CLKSEL_CON(129)` bit11 与 `[10:6]`，小数分频 `CLKSEL_CON(130)`，选择 `CLKSEL_CON(131)` `[1:0]`）、`HCLK_I2S7_8CH`（`CLKGATE_CON(60)` bit0） | [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2004-2013][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2322-2323][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:566-568] |
| 复位 | `SRST_H_I2S7_8CH`（`SOFTRST_CON(60)` bit0）、`SRST_M_I2S7_8CH_RX`（bit3） | [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:589-590] |
| 电源域 | `PD_VO1` | [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-extra.dtsi:189] |
| 时钟主从 | 接收控制器输出位时钟与帧时钟，I2S7 为从模式；`mclk-fs` 为 128，格式为标准 I2S | [参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588-evb1-lp4.dtsi:81-91] |

- 开发板实测（Armbian）：声卡 `rockchip,hdmiin`，CPU 端为 `0xFDDF8000` 的 I2S，编解码器端为接收控制器，位时钟与帧时钟的主设备都是接收控制器；I2S7 在未录音时为 `suspended`。
- 采样率由接收控制器从音频时钟再生包（ACR 的 N 与 CTS）和 TMDS 时钟计算，取最接近的标准值：32、44.1、48、88.2、96、176.4、192 kHz [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2687-2731]。
- 主线驱动每 200～500 ms 读一次音频 FIFO 的水位，按偏差把 `CLK_HDMIRX_AUD` 调快或调慢 10～450 ppm，使 FIFO 不溢出也不读空 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2733-2861]。

## HDCP 与 CEC

- HDCP：接收控制器有 HDCP 1.x 与 HDCP 2.x 的寄存器。厂商驱动从厂商存储区读取 HDCP 1.x 的密钥 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx_hdcp.c:49-75]。主线驱动不实施 HDCP，仅设置 `HDCP2_CONFIG` 的覆盖位；注释写明不设置会出错 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1197-1206]。
- CEC：接收控制器有 CEC 控制器（寄存器 `0x2000` 起，`cec` 中断），板上 `GPIO3_D1` 已接到插头第 13 脚 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:263-275]。

## Linux 驱动的处理流程

两份驱动的主流程相同，寄存器级的步骤见 [registers.md](registers.md)。

1. 探测：设 32 位 DMA 掩码；读设备树；打开时钟、复位；关闭全部中断；写缺省 EDID 并置 HPD；打开 5V 检测中断 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2944-3080]。
2. 5V 检测脚变化：10 ms 后在工作队列中采样 10 次，每次间隔 1 ms，至少 7 次为有效才判为接上 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:235-254][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2217-2237][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2271-2280]。
3. 接上：初始化子模块，置 `POWERPROVIDED`，配置 PHY，打开信号变化中断 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2203-2215]。
4. 信号变化：关帧 DMA 并复位，50 ms 后重新初始化并等待锁定；锁定后读 AVI 信息帧、色彩格式与时序 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2239-2269][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2148-2201]。
5. 采集：写第一块缓冲的地址，打开 DMA 中断与 DMA；之后按行标志与 DMA 空闲两种中断轮转缓冲 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1592-1672][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1993-2146]。
6. 拔出：清 `POWERPROVIDED`，关信号变化中断与 DMA，复位 DMA，PHY 进入关闭状态 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:659-690]。

## 许可证与复用

本项目按 MIT 许可证开源。

| 来源 | 许可证 | 可以怎样用 |
|---|---|---|
| 主线 `snps_hdmirx`、厂商 `rk_hdmirx`、`rockchip_i2s_tdm.c` | GPL-2.0 | 仅阅读，取寄存器与时序事实，代码按事实另写。两份驱动的缺省 EDID 字节不复制 |
| `pinctrl-rockchip.c`、`clk-rk3588.c` | GPL-2.0 | 同上 |
| 社区 `rk3xgpio`、`pl330dma` | Apache-2.0 | 可以使用与修改，见 [Rockchip Windows 社区驱动与固件 ACPI](../rockchip-windows-drivers/README.md#复用与许可证) |

## 本目录的文件

- [registers.md](registers.md)：接收控制器的寄存器偏移与位，以及上电、PHY、EDID、热插拔、锁定、时序、帧 DMA、音频的寄存器序列。

## 术语

| 术语 | 定义 |
|---|---|
| 接收控制器 | RK3588 的 HDMI 接收控制器（Synopsys DesignWare HDMI RX）及其 PHY |
| 5V 检测 | 检测信号源是否在 HDMI 插头第 18 脚提供 5V，用于判断线缆是否接上 |
| HPD | 热插拔检测信号，接收端经插头第 19 脚告诉信号源可以读 EDID |
| DDC | HDMI 线中的 I2C 总线，信号源经它读 EDID、读写 SCDC |
| SCDC | HDMI 2.0 的状态与控制数据通道，DDC 上的从地址 `0x54` |
| TMDS | HDMI 1.x 与 2.0 的数据传输方式；TMDS 字符率即像素时钟乘以位深系数 |
| ACR | 音频时钟再生包，携带 N 与 CTS，接收端据此恢复音频采样率 |
| BL31 | ARM 可信固件 TF-A 中常驻的安全监控程序 |
| GSIV | ACPI 中断号，等于 GIC SPI 号加 32 |
