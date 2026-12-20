# HDMI 接收控制器的硬件事实

本文件汇总本模块用到的硬件事实与 CTA-861 的时序，并记录开发板读数。接收控制器的完整事实与寄存器序列在 [RK3588 HDMI 接收控制器](../../../external/rk3588-hdmirx/README.md)（`EXT-HRX`）与 [registers.md](../../../external/rk3588-hdmirx/registers.md)（`EXT-HRX-REG`），本文件只写结论并链接到出处。

## 板上连接

| 事实 | 本模块的用法 | 出处 |
|---|---|---|
| HDMI 输入口接 RK3588 的接收控制器 | 本模块驱动该控制器 | [板上的连接](../../../external/rk3588-hdmirx/README.md#板上的连接) |
| 5V 检测在 `GPIO2_B7`（`RK_PB7`），复用为 GPIO，低电平表示信号源供 5V；上下拉为不上拉不下拉 | 读 `GPIO2` `EXT_PORT` bit15，0 为有 5V；启动设备时把复用与上下拉写成检测所需的取值 | 见下文 |
| HPD 输出在 `GPIO3_D4`，功能 5；板上电路高有效 | `CORE_CONFIG` 写 1 置 HPD | 同上 |
| DDC 在 `GPIO3_D2`、`GPIO3_D3`，功能 5，经电平转换器接插头；电平转换器的插头侧由信号源的 5V 供电 | 上电时选功能 5 | 同上 |
| CEC 在 `GPIO3_D1`，功能 5 | 上电时选功能 5，使该脚不处于缺省的下拉输入；CEC 控制器不使用 | 同上 |
| 四个脚上电缺省下拉 | 上电时改为不上拉不下拉 | 同上 |

5V 检测脚的引脚、极性与上下拉：

- 引脚：`GPIO2_B7`，即 GPIO2 组的第 15 脚、`EXT_PORT` 的 bit15。主线 ROCK 5T 设备树把它作为 5V 检测脚 [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-rock-5t.dts:58-61]；原理图第 13 页这一行的脚名是 `GPIO2_B7_d`、网络名 `HDMIIRX_DET_L`，第 16 页是检测电路（Q2、R4800 100 kΩ、R4803 51 kΩ、R4815 100 kΩ）。
- 极性：低有效。设备树写 `GPIO_ACTIVE_LOW` [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-rock-5t.dts:59]；插头第 18 脚的 5V 经 100 kΩ 与 51 kΩ 分压驱动三极管 Q2，Q2 导通时把这个脚拉低。主线驱动取的是 `gpiod_get_value_cansleep` 的逻辑值（低有效时物理低读为 1），`val > 0` 判为有 5V [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:235-253][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2315-2316]，与本模块读物理 bit15、0 为有 5V 是同一极性。
- 上下拉：不上拉不下拉。板上用 100 kΩ 把脚上拉到 1.8 V，没有 5V 时靠这个上拉保持高电平；SoC 复位缺省是下拉（原理图脚名的 `_d` 后缀，与 `GPIO3_D1`～`D4` 同一写法），内部下拉与外部上拉分压后脚一直读低。主线设备树为这个脚写的是 `RK_FUNC_GPIO` 与 `pcfg_pull_none` [参考: ext-src/linux-mainline-hdmirx/arch/arm64/boot/dts/rockchip/rk3588-rock-5t.dts:98-101]，由主线驱动探测时调用的 `pinctrl_pm_select_default_state` 生效 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2490-2500][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:3000]。
- 寄存器：复用在 `BUS_IOC` 0x04C 的 `[15:12]`（0 = GPIO），寄存器位定义见 [GRF 与引脚](../../../external/rk3588-hdmirx/README.md#GRF%20与引脚)；上下拉在 `VCCIO3_5_IOC` 0x124 的 `[15:14]`（GPIO2B 组每 8 脚一个寄存器、每脚 2 位）。编码 0 = 不上拉不下拉、1 = 下拉、3 = 上拉 [参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3301][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3341-3359][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:3670-3675][参考: ext-src/linux-mainline-hdmirx/drivers/pinctrl/pinctrl-rockchip.c:5669-5670]。
- 固件不改这两项：`edk2-rock5t` 的引脚配置只写 `GPIO2B_IOMUX_SEL_L` 与 `GPIO2B_IOMUX_SEL_H` 的 `[3:0]`（B0～B4 的 FSPI 功能），B7 的复用不动；上下拉只对 `GPIO2_C4` 等脚设过，没有 B7 [参考: edk2-rock5t/port/ROCK5T/Library/RockchipPlatformLib/RockchipPlatformLib.c:138-139][参考: edk2-rock5t/port/ROCK5T/Library/RockchipPlatformLib/RockchipPlatformLib.c:340-356]。Windows 下 `rk3xgpio` 不实现引脚配置，复位缺省的下拉一直留着。

## 资源

| 事实 | 本模块的用法 | 出处 |
|---|---|---|
| 寄存器窗口 `0xFDEE0000`，长 `0x6000` | `HRX0` 的第 1 块内存 | [寄存器窗口、中断与地址宽度](../../../external/rk3588-hdmirx/README.md#寄存器窗口、中断与地址宽度) |
| `dma` 中断 SPI 179（GSIV 211） | `HRX0` 的第 1 个中断 | 同上 |
| `hdmi` 中断在开发板的固件下由 BL31 改道 | 不声明，以轮询代替 | [hdmi 中断与 BL31](../../../external/rk3588-hdmirx/README.md#hdmi%20中断与%20BL31) |
| GPIO2 由固件 DSDT 的 `\_SB.GPI2` 声明，`rk3xgpio` 驱动，支持中断 | `HRX0` 的 `GpioInt` 资源源写 `\_SB.GPI2` | [GRF 与引脚](../../../external/rk3588-hdmirx/README.md#GRF%20与引脚) |
| 硬件 ID 的分配：`RKCP3001`～`RKCP3005` 由固件、社区驱动与 GPU 节点使用，`RKCP3006` 曾用于已删除的显示控制器节点，`RKCP3007` 由 USB-C 连接器设备的设计占用 | `HRX0` 取 `RKCP3008`，`HRXA` 取 `RKCP3009` | [硬件 ID 的分配](../../../external/rockchip-windows-drivers/README.md#硬件%20ID%20的分配) |

## 电源域、时钟、复位与引脚寄存器

| 事实 | 本模块的用法 | 出处 |
|---|---|---|
| `PD_VO1`：PMU1 `+0x150` bit3（0 = 请求上电），`+0x290` bit18（1 = 已上电） | "能否上电"第 2 项 | [电源域](../../../external/rk3588-hdmirx/README.md#电源域) |
| 显示输出在工作时 `PD_VO1` 一直上电 | 本模块不开关 `PD_VO1` | 同上 |
| CRU 寄存器的位置：`CLKSEL_CON(n)` = `0x300` + 4n，`CLKGATE_CON(n)` = `0x800` + 4n，`SOFTRST_CON(n)` = `0xA00` + 4n；PMU1CRU 在 CRU `+0x30000`；高 16 位为写使能 | 快照与步骤表的偏移 | [时钟](../../../external/rk3588-hdmirx/README.md#时钟) |
| 七个时钟的门控、选源与分频位 | 快照、"能否访问"、上电第 1～6 步 | 同上 |
| `aclk_hdcp1_root` 同时是两个 HDMI 输出参考时钟的父时钟 | 不改它的频率与门控 | 同上 |
| 开发板实测（Armbian）：`aclk_hdmirx` 500 MHz，`clk_hdmirx_ref` 428.571429 MHz，`clk_cr_para` 24 MHz | 上电第 1、2 步的目标频率；参考时钟写入定时器基准 | 同上 |
| 五根复位线的位置；主线驱动同时置位与撤销，各等 150 µs | 上电第 7～12 步 | [复位](../../../external/rk3588-hdmirx/README.md#复位) |
| `PCLK_GPIO2` 是 `CLKGATE_CON(17)` bit0 | 读 `GPIO2` 之前检查 | [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1100-1101] |
| `PCLK_VO1GRF` 是 `CLKGATE_CON(59)` bit12，守护 `VO1_GRF` 的访问 | 读 `VO1_GRF` 之前检查 | [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#第二个口的上电前提) |
| 引脚复用：BUS_IOC `0x078` 的 `[15:4]`、`0x07C` 的 `[3:0]`；功能 5；上下拉在 VCCIO3_5_IOC `0x13C` | 上电第 13～15 步 | [GRF 与引脚](../../../external/rk3588-hdmirx/README.md#GRF%20与引脚) |
| `VO1_GRF` `0x008` 的 bit1、bit2 由两份驱动在上电后置 1 | 上电第 16 步 | 同上 |
| 时钟关闭时读外设寄存器，总线不应答，整机停止响应 | 读块之前检查门控；"能否访问" | [访问规则](../../../external/rk3588-hdmirx/registers.md#访问规则) |

## 接收控制器

| 事实 | 本模块的用法 | 出处 |
|---|---|---|
| EDID 存放在接收控制器内部，经 `DMA_CONFIG10`、`DMA_CONFIG11`、`DMA_STATUS14` 写入与读回，从地址 `0x50` | EDID 的写入与回读 | [EDID 与热插拔](../../../external/rk3588-hdmirx/registers.md#EDID%20与热插拔) |
| 访问 EDID 后必须清 `EDID_READ_EN` 与 `EDID_WRITE_EN` | 写入与回读的最后一步 | [访问规则](../../../external/rk3588-hdmirx/registers.md#访问规则) |
| 两份驱动写的 EDID 都是 2 块；厂商驱动最多 2 块 | 本模块写 2 块 | [EDID、热插拔与 SCDC](../../../external/rk3588-hdmirx/README.md#EDID、热插拔与%20SCDC) |
| HPD：`SCDC_CONFIG` 的 `HPDLOW` 与 `CORE_CONFIG`；撤销后至少 143 ms 再置 | HPD 的两个动作 | [EDID 与热插拔](../../../external/rk3588-hdmirx/registers.md#EDID%20与热插拔) |
| 主线驱动探测阶段最先读的接收控制器寄存器：`PHY_CONFIG`，其次是 `MAINUNIT_2` 的状态与屏蔽，以及关闭中断时读的各组状态寄存器、`SCDC_CONFIG` | 只读探测的 11 个偏移，见下表 | [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2392-2419][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2347-2372][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:539-553] |
| 子模块初始化、PHY 配置、锁定与时序识别的寄存器序列 | `HRX-CAP-CTRL-PHY` 与 `HRX-CAP-CTRL-SIG` | [registers.md](../../../external/rk3588-hdmirx/registers.md) |
| 能力上限：宽 640～4096、高 480～2160、像素时钟 20～600 MHz | 信号描述的"不支持"判定 | [能力上限](../../../external/rk3588-hdmirx/README.md#能力上限) |
| RGB 与 4:4:4 按 8 位存储；10 位存储仅厂商驱动对 4:2:2 与 4:2:0 实现 | EDID 不声明深色 | 同上 |

只读探测的 11 个偏移（按读的顺序）：

| 序 | 偏移 | 名称 |
|---|---|---|
| 1 | `0x00C0` | `PHY_CONFIG` |
| 2 | `0x5030` | `MAINUNIT_2_INT_STATUS` |
| 3 | `0x5034` | `MAINUNIT_2_INT_MASK_N` |
| 4 | `0x5010` | `MAINUNIT_0_INT_STATUS` |
| 5 | `0x5020` | `MAINUNIT_1_INT_STATUS` |
| 6 | `0x5040` | `AVPUNIT_0_INT_STATUS` |
| 7 | `0x5050` | `AVPUNIT_1_INT_STATUS` |
| 8 | `0x5080` | `PKT_0_INT_STATUS` |
| 9 | `0x50A0` | `PKT_2_INT_STATUS` |
| 10 | `0x50C0` | `SCDC_INT_STATUS` |
| 11 | `0x0580` | `SCDC_CONFIG` |

- 这 11 个偏移都是主线驱动在探测阶段读过的；上电后、写任何接收控制器寄存器之前，读它们的风险最低。复位后的取值未确认，由开发板测试记录。

## EDID 与 CTA-861

本模块的 EDID 用到的标准时序，取自 Linux 的 CTA 模式表（MIT 许可证）：

| VIC | 分辨率与场频 | 像素时钟 | 行总长 × 场总长 | 出处 |
|---|---|---|---|---|
| 1 | 640×480 60 Hz | 25.175 MHz | 800 × 525 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:787-791] |
| 4 | 1280×720 60 Hz | 74.25 MHz | 1650 × 750 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:802-806] |
| 16 | 1920×1080 60 Hz | 148.5 MHz | 2200 × 1125 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:869-873] |
| 95 | 3840×2160 30 Hz | 297 MHz | 4400 × 2250 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:1282-1286] |
| 97 | 3840×2160 60 Hz | 594 MHz | 4400 × 2250 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:1292-1296] |

- 其余 VIC（2、3、17、18、19、31～34、93、94、96）的时序在同一张表中 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:786-1300]。
- CTA 扩展块头第 3 字节：bit6 基本音频，bit5 YCbCr 4:4:4，bit4 YCbCr 4:2:2 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4192-4194]。数据块标签：1 音频，2 视频，3 厂商，4 扬声器分配；扩展标签 0 为视频能力 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4177-4184]。
- HDMI 厂商数据块：第 4、5 字节为物理地址，第 7 字节为 TMDS 上限（单位 5 MHz）[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6382-6396]。HDMI 论坛厂商数据块：第 5 字节为 TMDS 字符率上限（单位 5 MHz），第 6 字节 bit7 为 `SCDC_Present` [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6263-6291]。
- 本项目的 GPU 内核驱动带有 EDID 解析函数 `RkgDispEdidParseEx`（`driver/dispout_edid.c`），主机单测用它解析生成的 EDID，核对 VIC、名称与 TMDS 上限。

## 开发板读数

开发板实测（Armbian 厂商内核，接收控制器的驱动已加载、未采集、未录音）的快照项：

| 块 | 偏移 | 读数 | 解码 |
|---|---|---|---|
| PMU1 | `0x150` | `0x00000441` | bit3 = 0：`PD_VO1` 请求上电 |
| PMU1 | `0x290` | `0xFEDF0001` | bit18 = 1：`PD_VO1` 已上电 |
| CRU | `0x500` | `0x00001140` | `[12:7]` = `0x22`：`aclk_hdmirx_root` 为 CPLL ÷3；`[6:5]` = 2、`[4:0]` = 0：`aclk_hdcp1_root` 为 `clk_hdmitrx_refsrc` ÷1；`[14:13]` = 0 |
| CRU | `0x504` | `0x00000940` | bit11 = 1、`[10:6]` = 5：I2S7 接收的源为 AUPLL ÷6；`[5:2]` = 0 |
| CRU | `0x528` | `0x0000000B` | bit8 = 0、`[7:0]` = 11：`clk_hdmirx_aud_src` 为 GPLL ÷12（99 MHz） |
| CRU | `0x52C` | `0x0749BFAB` | 小数分频的分子 `0x0749`、分母 `0xBFAB` |
| CRU | `0x530` | `0x00000000` | bit0 = 0：`CLK_HDMIRX_AUD` 取不经小数分频的源 |
| CRU | `0x574` | `0x0000008B` | bit7 = 1、`[6:2]` = 2：`clk_hdmitrx_refsrc` 为 CPLL 的半分频，428.571429 MHz |
| CRU | `0x844` | `0x000001C0` | bit0 = 0：`PCLK_GPIO2` 打开 |
| CRU | `0x8EC` | `0x0000D048` | bit0、1、2、4、5、9 = 0；bit12 = 1：`PCLK_VO1GRF` 关闭 |
| CRU | `0x8F0` | `0x000006FE` | bit0 = 0：`HCLK_I2S7_8CH` 打开；bit3 = 1：`MCLK_I2S7_8CH_RX` 关闭 |
| CRU | `0x8F4` | `0x00002000` | bit9～12、14 = 0；bit13 = 1：小数分频关闭 |
| CRU | `0x904` | `0x000000FF` | bit8 = 0：`PCLK_S_HDMIRX` 打开；bit9 = 0：`clk_hdmitrx_refsrc` 打开 |
| CRU | `0xAEC`、`0xAF0`、`0xAF4`、`0xB04` | 全为 0 | 复位都已撤销 |

- PMU1CRU、SYS_GRF、VO1_GRF、IOC、GPIO2 的读数没有采集。
- 这组读数是"能否上电""能否访问"两项判定与解码的单测真实输入。PMU1CRU 的两项没有读数，单测按同一时刻的时钟树（`clk_cr_para` 24 MHz、已打开）取 `PMU_CLKSEL_CON(15)` 的 `[6:0]` = 0、`PMU_CLKGATE_CON(4)` bit11 = 0；在此输入下两项判定都应通过。上电第 1 步的目标值与 `0x500` 的 `[12:7]` 相同。

开发板实测（Windows 运行中，GPU 内核驱动显示两个 HDMI 输出口，本模块没有驱动）的快照项。PMU1 与 CRU 由 `gpudiag rphys` 读出；PMU1CRU `0x810`、SYS_GRF `0x304`、GPIO2 `0x070` 由寄存器快照工具 `rk3588peek` 读出：

| 块 | 偏移 | 读数 | 解码 |
|---|---|---|---|
| PMU1 | `0x150` | `0x00000000` | bit3 = 0：`PD_VO1` 请求上电 |
| PMU1 | `0x290` | `0xFFFF8003` | bit18 = 1：`PD_VO1` 已上电 |
| CRU | `0x500` | `0x00001140` | 与 Armbian 相同：`aclk_hdmirx_root` 为 CPLL ÷3，`aclk_hdcp1_root` 为 `clk_hdmitrx_refsrc` ÷1 |
| CRU | `0x504` | `0x00000140` | bit11 = 0：I2S7 接收的源与 Armbian 不同；`[10:6]` = 5 |
| CRU | `0x528` | `0x00000003` | bit8 = 0、`[7:0]` = 3：`clk_hdmirx_aud_src` 为 GPLL ÷4 |
| CRU | `0x52C` | `0x03355460` | 小数分频的分子 `0x0335`、分母 `0x5460` |
| CRU | `0x530` | `0x000000A0` | bit0 = 0：`CLK_HDMIRX_AUD` 取不经小数分频的源 |
| CRU | `0x574` | `0x0000008B` | 与 Armbian 相同：`clk_hdmitrx_refsrc` 为 CPLL 的半分频 |
| CRU | `0x844` | `0x00000000` | 全部打开，含 bit0 `PCLK_GPIO2` |
| CRU | `0x8EC` | `0x00000000` | 全部打开，含 bit12 `PCLK_VO1GRF` |
| CRU | `0x8F0` | `0x00000000` | 全部打开 |
| CRU | `0x8F4` | `0x00000000` | 全部打开，含接收控制器的 bit9～11 |
| CRU | `0x904` | `0x00000000` | 全部打开，含 bit8 `PCLK_S_HDMIRX`、bit9 `clk_hdmitrx_refsrc` |
| CRU | `0xAEC`、`0xAF0`、`0xAF4`、`0xB04` | 全为 0 | 复位都已撤销 |
| PMU1CRU | `0x810` | `0x00000000` | bit11 = 0：`CLK_CR_PARA` 打开 |
| SYS_GRF | `0x304` | `0x00000000` | — |
| GPIO2 | `0x070` | `0xFF1137CB` | bit15 = 0：`GPIO2_B7`（5V 检测）读为低 |

- 解码：Windows 运行中"能否上电"的第 2、3 项与"能否访问"的第 2、3 项都已满足：UEFI 固件把接收控制器的时钟全部打开、复位全部撤销，交给系统后没有驱动去关它们。
- PMU1CRU `0x33C`、SYS_GRF `0x384`、VO1_GRF 两项、IOC 五项：`rk3588peek` 不覆盖这些地址，这一组没有读数。其中 5V 检测相关的几项见下一组。

开发板实测（采集驱动自己的快照 `hdmirx: snapshot regs:` 一行，Windows 运行中、接收控制器未上电）：

| 块 | 偏移 | 读数 | 解码 |
|---|---|---|---|
| BUS_IOC | `0x04C` | `0x00000099` | `[15:12]` = 0：`GPIO2_B7` 复用为 GPIO（检测所需的取值） |
| VCCIO3_5_IOC | `0x124` | `0x00005F7F` | `[15:14]` = 1：`GPIO2_B7` 为下拉，检测电路的上拉到 1.8 V 被分压掉，脚一直读低 |
| VCCIO3_5_IOC | `0x13C` | `0x00000557` | `[9:2]` = `0x55`：`GPIO3_D1`～`D4` 上电前都是下拉（`_d`）；上电后同一寄存器读 `0x403`，`[9:2]` = 0 |
| GPIO2 | `0x070` | `0xFF1137CB` | bit15 = 0：`GPIO2_B7` 读为低，与上一组相同 |

- `GPIO2_B7` 读为低的原因已查明：这个脚的上下拉是 SoC 复位缺省的下拉（`VCCIO3_5_IOC` 0x124 的 `[15:14]` = 1），板上 100 kΩ 的上拉与内部下拉分压后脚停在低电平，有没有接线都读低，插拔也不产生中断。主线设备树为这个脚设的是 `pcfg_pull_none`（见"板上连接"一节）；Windows 下没有 pinctrl，`rk3xgpio` 也不实现引脚配置，下拉一直留着。采集驱动在启动设备时把 `BUS_IOC` 0x04C 的 `[15:12]` 写 0、`VCCIO3_5_IOC` 0x124 的 `[15:14]` 写 0（不上拉不下拉），并写两行 `fivev: pin setup:` 日志记下写入前后的值（复用与上下拉各一笔写）。
- 开发板实测的五种接线：没接、回接第二个输出口（接收控制器下电）、回接第二个输出口（上电）、拔下（上电中）、拔下（下电），`gpio2_b7` 的 10 次采样全是低；上电的两行去抖判为 `5V present`；GPIO 中断计数五行都是 1（启动时的自检），插拔不增加。这些读数在改正上下拉之前取得，改正后的读数由下一次上板记录。
- `SYS_GRF 0x384` 与 `GPIO2 0x070` 是实时输入状态，两次快照之间可能变化（实测 `0x1DBF2240`、`0x1DBF2250`、`0x1DBF2270` 与 `0xFF1137CB`、`0xFF1137C9`），上电序列不写它们。

Windows 运行中，接收控制器上电后读 11 个偏移（没有接信号源，20 次读数相同）：

| 寄存器 | 偏移 | 读数 |
|---|---|---|
| `PHY_CONFIG` | `0x00C0` | `0x00000103` |
| `MAINUNIT_2_INT_STATUS` | `0x5030` | `0x00000000` |
| `MAINUNIT_2_INT_MASK_N` | `0x5034` | `0x00000000` |
| `MAINUNIT_0_INT_STATUS` | `0x5010` | `0xC40000C3` |
| `MAINUNIT_1_INT_STATUS` | `0x5020` | `0x00000000` |
| `AVPUNIT_0_INT_STATUS` | `0x5040` | `0x00000000` |
| `AVPUNIT_1_INT_STATUS` | `0x5050` | `0x00000000` |
| `PKT_0_INT_STATUS` | `0x5080` | `0x00000000` |
| `PKT_2_INT_STATUS` | `0x50A0` | `0x00000000` |
| `SCDC_INT_STATUS` | `0x50C0` | `0x00000000` |
| `SCDC_CONFIG` | `0x0580` | `0x00001000` |

- `PHY_CONFIG` 的 `0x00000103` 解码：bit0 `PHY_RESET` = 1、bit1 `PHY_PDDQ` = 1、bit8 `HDMI_DISABLE` = 1，即 PHY 处于复位与掉电态。本模块的上电步骤表不写这三位（复位只在第一次 PHY 配置时撤，见 [design.md](design.md) 的"PHY 与子模块"）；两份 Linux 驱动在写缺省 EDID 之前清 bit0 与 bit1 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2396][参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:4164]。
- `SCDC_CONFIG` 的 `0x00001000` 只有 bit12，两个已知位（bit1 `HPDLOW`、bit0 `POWERPROVIDED`）都是 0；bit12 的含义未查到。
- EDID 存储的写入以 `DMA_CONFIG11` 的使能位为前提：bit7 `EDID_WRITE_EN` = 1 时 `DMA_CONFIG10` 的写入才进入存储，bit8 `EDID_READ_EN` = 1 时 `DMA_STATUS14` 才每读一次返回一个字节 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:308-316][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:562-584]。
- `MAINUNIT_0_INT_STATUS` 的 `0xC40000C3` 里 bit26 `TIMER_BASE_LOCKED` 已为 1：复位后的定时器基准已经锁定过一次。写 EDID 的序列在写 `GLOBAL_TIMER_REF_BASE` 之前先清这一位，见 [design.md](design.md) 的"写入与回读"。

Windows 运行中，上电成功之后（写 EDID 之前、上电步骤表还没有第 21 步时）另读到的 DDC 一侧：

| 寄存器 | 偏移 | 读数 | 解码 |
|---|---|---|---|
| `I2C_SLAVE_CONFIG1` | 接收控制器 `0x0164` | `0x00008015` | SDA 输出保持 `0x80`、输入保持 `0x15`，与两份 Linux 驱动写入的值相同 |
| `VCCIO3_5_IOC` 驱动强度 | `0x078` | `0x00006666` | `GPIO3_D0`～`D3` 都是 `0x6`（SCL、SDA 在 `[11:8]`、`[15:12]`） |
| `VCCIO3_5_IOC` 施密特输入 | `0x23C` | `0x00000000` | `GPIO3_D0`～`D7` 都关；上电第 21 步打开 SCL、SDA 两位之后应为 `0x0000000C` |
