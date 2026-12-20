# HDMI 音频：硬件链路与寄存器

本文件写 HDMI 音频的硬件事实：每个口对应的 I2S 控制器、DMA、时钟与电源域，HDMI 控制器的音频寄存器与配置顺序，音频时钟再生的 N 与 CTS、通道状态与音频信息帧的取值。社区驱动与固件 ACPI 的约定见 [Rockchip Windows 社区驱动与固件 ACPI](../../external/rockchip-windows-drivers/README.md)。

- 设备树取自 `ref/linux/soc/`（torvalds/linux 的 master，取到哪一次记在 `ref/linux/master-sha.txt`）。
- Linux 驱动源码取自同一提交，放在工作区的 `ext-src/linux-hdmi-audio/`；瑞芯微厂商内核的 `dw-hdmi-qp.c` 取自 `rockchip-linux/kernel` 的 `develop-6.1`，放在 `ext-src/rockchip-bsp-hdmi-qp/`。这两处的代码是 GPL，仅作为事实的依据。

## 链路

```
WaveRT 循环缓冲（内存）
  → DMA2（PL330，0xFED10000）
  → I2S5_8CH 的发送 FIFO（第一个口）或 I2S6_8CH（第二个口）
  → I2S 串行线（BCLK、LRCK、SDO0，在芯片内部连到 HDMI 控制器）
  → hdmi0 或 hdmi1 的音频接口
  → 音频包（ACR、音频采样包、音频信息帧）随 TMDS 链路发送到显示器
```

- 两个口的 I2S 控制器与 HDMI 控制器之间没有引脚，不需要引脚复用 [参考: linux/soc/rk3588-base.dtsi:1748-1763]。
- I2S 控制器是时钟的提供方（主模式），HDMI 控制器是接收方。Linux 在 HDMI 控制器被要求提供 BCLK 或 LRCK 时返回错误 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:487-490]。
- 丝印 HDMI 1 是第一个口（hdmi0），丝印 HDMI 2 是第二个口（hdmi1），对应关系见 [HDMI 输出通路](../hdmi/README.md)。

## 每个口的 I2S 控制器

| 项 | 第一个口（hdmi0） | 第二个口（hdmi1） | 依据 |
|---|---|---|---|
| I2S 控制器 | I2S5_8CH | I2S6_8CH | [参考: linux/soc/rk3588-base.dtsi:375-389][参考: linux/soc/rk3588-extra.dtsi:10-24] |
| 寄存器 | `0xFDDF0000`，一页 | `0xFDDF4000`，一页 | [参考: linux/soc/rk3588-base.dtsi:1748-1750][参考: linux/soc/rk3588-extra.dtsi:162-164] |
| 中断 | SPI 185，GSIV 217 | SPI 186，GSIV 218 | 同上 |
| DMA | DMA2，请求号 2 | DMA2，请求号 4 | [参考: linux/soc/rk3588-base.dtsi:1756-1757][参考: linux/soc/rk3588-extra.dtsi:170-171] |
| 方向 | 仅发送 | 仅发送 | 同上 |
| 电源域 | `PD_VO1` | `PD_VO1` | [参考: linux/soc/rk3588-base.dtsi:1758][参考: linux/soc/rk3588-extra.dtsi:172] |
| 兼容串 | `rockchip,rk3588-i2s-tdm`，与 I2S0 相同 | 同左 | [参考: linux/soc/rk3588-base.dtsi:1749、:2459] |
| Linux 的声卡 | `simple-audio-card`，格式 `i2s`，`mclk-fs` = 128 | 同左 | [参考: linux/soc/rk3588-base.dtsi:375-389] |

- ROCK 5T 的 Linux 设备树打开了两个声卡与两个 I2S 控制器 [参考: linux/soc/rk3588-rock-5b-5bp-5t.dtsi:205-207、:229-231、:437-443]。
- 寄存器布局与 I2S0 相同，`csaudiork3x` 驱动 I2S0 时写的偏移同样适用于 I2S5、I2S6 [推断]，依据是三者的兼容串相同。
- 两个控制器与 I2S0 的写法差别：DMA 用 `DMA2` 而不是 `DMA0`；没有接收方向；CRU 寄存器不同（见下一节）；固件不设置它们的时钟选择器。
- 中断号按 GIC SPI 加 32 换算，与固件 I2S0 节点的写法一致：I2S0 是 SPI 180，固件写 GSIV 212 [参考: linux/soc/rk3588-base.dtsi:2461][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/I2s.asl:27]。
- GSIV 217、218 在固件 DSDT 中没有被其他设备使用（全文搜索 `217`、`218`、`0xD9`、`0xDA`）。
- `PD_VO1` 同时为两个 HDMI 控制器供电 [参考: linux/soc/rk3588-base.dtsi:1888]。HDMI 出图时该域一定是开的。

## 时钟与复位

CRU 基址 `0xFD7C0000`。`CLKSEL_CON(n)` = `0x300 + 4n`，`CLKGATE_CON(n)` = `0x800 + 4n`，`SOFTRST_CON(n)` = `0xA00 + 4n` [参考: linux/soc/clk.h:492-494]。写入按 hiword 规则：写入值 = `(mask << 16) | (val & mask)`。

| 项 | I2S5 | I2S6 | 依据 |
|---|---|---|---|
| 源选择器（0 = GPLL，1 = AUPLL） | `CLKSEL_CON140`（`0x530`）bit10 | `CLKSEL_CON144`（`0x540`）bit8 | [参考: linux/soc/clk-rk3588.c:2024-2026、:2033-2035] |
| 源分频（分频值 + 1） | `CLKSEL_CON140` `[9:5]` | `CLKSEL_CON144` `[7:3]` | 同上 |
| 小数分频（分子 `[31:16]`、分母 `[15:0]`） | `CLKSEL_CON141`（`0x534`） | `CLKSEL_CON145`（`0x544`） | [参考: linux/soc/clk-rk3588.c:2027-2030、:2036-2040] |
| MCLK 选择器（0 = 源，1 = 小数分频，2 = 外部 MCLK 输入，3 = 12 MHz） | `CLKSEL_CON142`（`0x538`）`[1:0]` | `CLKSEL_CON146`（`0x548`）`[1:0]` | [参考: linux/soc/clk-rk3588.c:476-477、:554-560] |
| 门控：源、小数分频、MCLK | `CLKGATE_CON62`（`0x8F8`）bit6、bit7、bit8 | `CLKGATE_CON62` bit13、bit14、bit15 | [参考: linux/soc/clk-rk3588.c:2024-2042] |
| 门控：HCLK | `CLKGATE_CON62` bit12 | `CLKGATE_CON63`（`0x8FC`）bit3 | [参考: linux/soc/clk-rk3588.c:2316-2319] |
| 门控：`hclk_vo1`（两个控制器与 HDMI 共用） | `CLKGATE_CON59`（`0x8EC`）bit9 | 同左 | [参考: linux/soc/clk-rk3588.c:2441] |
| 复位：MCLK 域 | `SOFTRST_CON62`（`0xAF8`）bit8 | `SOFTRST_CON62` bit15 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Include/RK3588.h:3271-3273] |
| 复位：HCLK 域 | `SOFTRST_CON62` bit12 | `SOFTRST_CON63`（`0xAFC`）bit3 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Include/RK3588.h:3272、:3276] |

- 门控位为 1 表示关。复位位为 1 表示复位。
- 固件把 AUPLL 设为 786.432 MHz，但仅设置 I2S0、I2S1 的选择器，不访问 I2S5、I2S6 的时钟 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Drivers/RK3588Dxe/RK3588Dxe.c:258-296]。开机后这两组时钟与复位寄存器的取值见下节；门控全开、复位全解，选择器由新表的 `_INI` 设置。
- AUPLL 的配置寄存器从 `PLL_CON96`（`0x180`）开始，模式字段在 `MODE_CON0`（`0x280`）的第 6 位起 [参考: linux/soc/clk-rk3588.c:663-665]。
- AUPLL 的锁定位是 `PLL_CON102`（`0x198`）的 bit15（`RK3588_PLLCON6_LOCK_STATUS`），`MODE_CON0` 的 bit15 不是锁定位：`PLL` 宏只把 `_lshift` 存进 `lock_shift` [参考: linux/soc/clk.h:684-699]；用 `lock_shift` 的只有锁定位在 GRF 里的旧型 PLL，即 `rockchip_pll_wait_lock` 轮询 GRF 的 `lock_offset` 与 `lock_shift` [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-pll.c:92-99]。RK3588 不用这条路径：`rockchip_rk3588_pll_wait_lock` 在自己第 7 个 `PLL_CON`（`RK3588_PLLCON(6)`）里轮询 bit15 [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-pll.c:857、:867、:878-881]。
- AUPLL 的开关在 `PLL_CON97`（`0x184`）的 bit13（`RK3588_PLLCON1_PWRDOWN`，1 = 掉电）[参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-pll.c:866、:1035-1040]。
- 开发板实测（缺省表、GPU 在运行；带音频节点的表、GPU 停用，两次相同）：`PLL_CON96`～`CON102` 依次为 `0x00000106`、`0x00000082`、`0xFFFF24DD`、`0x00000000`、`0x00000000`、`0x00000000`、`0x0000A400`，`MODE_CON0` 为 `0x00000544`。折算：m = 262、p = 2、s = 2、k = `0x24DD`，24 MHz × (262 + 9437 ÷ 65536) ÷ 2 ÷ 4 = 786.432 MHz；`CON97` 的 bit13 = 0（未掉电）；`CON102` 的 bit15 = 1（已锁相）；`MODE_CON0` 的 `[7:6]` = 1 为 PLL 模式，它的 bit15 = 0。

### MCLK 的取值

| 用途 | MCLK | 设置 |
|---|---|---|
| `csaudiork3x` 的 I2S 分频（BCLK = MCLK ÷ 4，每帧 64 个 BCLK） | 256 × 48 kHz = 12.288 MHz | 源选 AUPLL，源分频值 0（786.432 MHz），小数分频 1/64（写入值 `0x00010040`），MCLK 选小数分频 |
| Linux 的 HDMI 声卡 | 128 × 48 kHz = 6.144 MHz | `mclk-fs` = 128 |

- 786.432 MHz ÷ 64 = 12.288 MHz，没有误差。父时钟是输出的 64 倍，满足小数分频要求父时钟至少为输出 20 倍的条件 [推断]。
- HDMI 控制器的音频时钟（Linux 设备树的 `aud`）即该口 I2S 控制器的 MCLK：hdmi0 用 `MCLK_I2S5_8CH_TX`，hdmi1 用 `MCLK_I2S6_8CH_TX` [参考: linux/soc/rk3588-base.dtsi:1871-1877][参考: linux/soc/rk3588-extra.dtsi:246-252]。
- 限制：HDMI 控制器在 MCLK 为 256 倍采样率时测量的 CTS 是否正确，未确认；Linux 主线与厂商内核都用 128 倍。开发板上交给控制器测量 CTS 的 594 MHz 一档播放带杂音，因此本驱动在有整数 CTS 时一律固定写入，见 [音频时钟再生（N 与 CTS）› 固定写入与控制器测量](#固定写入与控制器测量)。

### 新表的 `_INI` 写入之后的状态（开发板读数）

新表的 I2S5、I2S6 节点各用 `_INI` 写三个选择器寄存器（见 [ACPI 表 › README.md › HDMI 音频的两个 I2S 节点](../../install/acpi/README.md#HDMI%20音频的两个%20I2S%20节点)）。下表是停用 GPU 驱动、用新表启动后从 Windows 侧读到的值，最后一列是对照的旧表读数。旧表不含这两个节点，读数在启用 GPU 驱动的一轮取得；两次读数之间 GPU 驱动与新表这两项都不同，逐位的对应关系只有下表列出的这些。

| 寄存器 | 偏移 | 新表 | 旧表 | 解码 |
|---|---:|---|---|---|
| `CLKSEL_CON140` | `0x530` | `0x00000400` | `0x000000A0` | 新表 bit10 = 1 选 AUPLL、`[9:5]` = 0 取源分频值 0；旧表 bit10 = 0 选 GPLL、`[9:5]` = 5 取分频 6 |
| `CLKSEL_CON141` | `0x534` | `0x00010040` | `0x03355460` | 新表小数分频分子 1、分母 64；旧表分子 `0x0335` = 821、分母 `0x5460` = 21600 |
| `CLKSEL_CON142` | `0x538` | `0x00000001` | `0x00000003` | MCLK 选择器 `[1:0]`：新表 1 = 小数分频，旧表 3 = 12 MHz |
| `CLKSEL_CON143` | `0x53C` | `0x00000000` | `0x00000000` | 主线时钟表里没有这个寄存器，用途未确认 |
| `CLKSEL_CON144` | `0x540` | `0x00000104` | `0x0000002C` | 新表 bit8 = 1 选 AUPLL、`[7:3]` = 0 取源分频值 0；旧表 bit8 = 0 选 GPLL、`[7:3]` = 5 取分频 6 |
| `CLKSEL_CON145` | `0x544` | `0x00010040` | `0x03355460` | 与 `CLKSEL_CON141` 同 |
| `CLKSEL_CON146` | `0x548` | `0x00000015` | `0x00000017` | `[1:0]`：新表 1 = 小数分频，旧表 3 = 12 MHz；bit7 = 0、`[6:2]` = 5 属 I2S6_8CH_RX |

- 新表的 MCLK：AUPLL 786.432 MHz 取源分频值 0（不分频）、小数分频 1/64、MCLK 选小数分频，得 12.288 MHz；旧表 MCLK 走 12 MHz 的固定项。这与上节 `csaudiork3x` 用的设置一致。
- 写入生效：新表的三笔 `_INI` 写入值与读数逐位相符（`0x07E0`、`0x00010040`、`0x0003` 三处掩码之外没有改动别的位）。旧表同样不含这两个节点，这三个寄存器的值在旧表下来自固件。

| 寄存器 | 偏移 | 新表 | 旧表 | 含义 |
|---|---:|---|---|---|
| `CLKGATE_CON59`～`CON63` | `0x8EC`～`0x8FC` | 全 0 | 全 0 | I2S5、I2S6 的源、小数分频、MCLK、HCLK 与共用的 `hclk_vo1` 门全开 |
| `CLKGATE_CON73`、`CON74` | `0x924`、`0x928` | 全 0 | 全 0 | 未用到 |
| `SOFTRST_CON60`～`CON63` | `0xAF0`～`0xAFC` | 全 0 | 全 0 | I2S5、I2S6 的 MCLK 域与 HCLK 域复位全解 |
| `SOFTRST_CON73` | `0xB24` | `0` | `0` | 未用到 |
| PMU1 + `0x150` | `0xFD8D8150` | `0x00000000` | `0x00000000` | 电源写寄存器，见下 |
| PMU1 + `0x290` | `0xFD8D8290` | `0xFFFF8001` | `0xFFFF8003` | 上电完成寄存器，见下 |

- `0xFD8D8290` 是 PMU 的上电完成寄存器（`repair_status_offset` = `0x290`），每个域一位，1 = 已上电（`rockchip_pmu_domain_is_on` 按 1 表示上电读它）[参考: linux/soc/pm-domains.c:505-514、:1541-1554]：`PD_VO1` 是 bit18、`PD_AUDIO` 是 bit19、`PD_GPU` 是 bit1 [参考: linux/soc/pm-domains.c:1325、:1344-1345]。两次读数只差 bit1，与音频无关。低半的 bit0 没有域使用；bit15 是 `PD_RGA31` 的上电完成位 [参考: linux/soc/pm-domains.c:1341]。高半的 bit16～26 每位各有一个域：bit16 `PD_VOP`、bit17 `PD_VO0`、bit18 `PD_VO1`、bit19 `PD_AUDIO`、bit20 `PD_PHP`、bit21 `PD_GMAC`、bit22 `PD_PCIE`、bit23 `PD_NVM0`、bit24 `PD_SDIO`、bit25 `PD_USB`、bit26 `PD_SDMMC` [参考: linux/soc/pm-domains.c:1342-1353]，bit27～31 未定义。因此两张表下 `PD_VO1` 与 `PD_AUDIO` 都已上电。
- `0xFD8D8150` 是 PMU 的电源写寄存器（`pwr_offset` = `0x14c` 加域的 `pwr_offset` = `0x4`）：低 16 位是值、`[31:16]` 是写使能，写 0 请求上电、写 1 断电——上电写 `pwr_w_mask`（低半全 0、高半为写使能），断电写 `pwr_mask | pwr_w_mask`（低半的域位为 1）[参考: linux/soc/pm-domains.c:169-186、:613-619]；`PD_VO1` 是 bit3、`PD_AUDIO` 是 bit4 [参考: linux/soc/pm-domains.c:1344-1345]。两次启动读回都是 0，说明这两次启动都没有经它记录过请求（固件用 SMC 配置电源域），读回 0 不能当作这两个域断电。
- 掩码之外的位：`CLKSEL_CON140` 的 bit0 是 HDMI 接收的音频时钟选择器，`[2:1]` 与 `[4:3]` 是 EDP0 与 EDP1 的 200 MHz 选择器 [参考: linux/soc/clk-rk3588.c:648-649、:1941-1949]，`_INI` 的 `0x07E0` 不覆盖它们；`CLKSEL_CON146` 的 bit7 与 `[6:2]` 属 I2S6_8CH_RX，`0x0003` 不覆盖 [参考: linux/soc/clk-rk3588.c:2043-2045]。两张表下这几位的值都来自固件。
- 两个 HDMI 控制器的 `CMU_STATUS` 在新表下为 `0x255`（第一口）与 `0x26A`（第二口），bit7 都是 0，即音频时钟开着。第二口这一次没有像素流，bit1、bit3、bit5 为 1 表示三路视频时钟关，与音频无关；打开视频通路后这三位会变。

这些读数取自"不故障"的一轮（GPU 驱动停用），是快照：它证明 `_INI` 生效、门控与复位已就绪、`PD_VO1` 已上电，但故障那一轮的同类状态与访问时序仍然缺，不能用它定出肇事访问。

## HDMI 控制器的音频寄存器

两个口的控制器布局相同，偏移通用。下表的偏移都小于 `0x1000`，在控制器窗的第一页内。"Linux 的访问"一列取自主线与厂商内核：两者都访问过的偏移，满足本项目"仅访问 EDK2 或 Linux 访问过的偏移"的规则（见 [HDMI 控制器 › platform.md](../hdmi/controller/platform.md#控制器窗)）。

| 寄存器 | 偏移 | Linux 的访问 | 用到的位 | 依据 |
|---|---|---|---|---|
| `GLOBAL_SWRESET_REQUEST` | `0x040` | 仅写 | bit10 `AVP_DATAPATH_PACKET_AUDIO_SWINIT_P`：复位音频数据通路，写 1 生效 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:23-25][参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:672] |
| `GLOBAL_SWDISABLE` | `0x044` | 读改写 | bit10 `AVP_DATAPATH_PACKET_AUDIO_SWDISABLE`：1 = 关闭音频数据通路 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:26-29] |
| `CMU_STATUS` | `0x0B0` | 读 | bit7 `AUDCLK_OFF`：1 = 音频时钟关 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:42-47] |
| `AUDIO_INTERFACE_CONFIG0` | `0x820` | 读改写 | `[1:0]` 输入接口（1 = I2S）；bit2 FIFO 溢出时自动清；`[7:4]` 每条 I2S 数据线一位；bit12 = 0 时通道状态位由控制器生成；`[26:24]` 包格式（0 = 普通音频采样包） | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:107-128] |
| `AUDIO_INTERFACE_CONTROL0` | `0x82C` | 仅写 | bit0 `AUDIO_FIFO_CLR_P`：清音频 FIFO | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:130-131] |
| `PKTSCHED_PKT_EN` | `0xAA8` | 读改写 | bit1 ACR、bit2 音频采样包、bit8 音频元数据包、bit15 音频信息帧 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:206-216] |
| `PKT_AUDI_CONTENTS0`～`2` | `0xC20`、`0xC24`、`0xC28` | 写 | 音频信息帧 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:298-300] |
| `AUDPKT_CONTROL0` | `0xE20` | 读改写 | bit0 用寄存器里的通道状态；bit12 强制奇偶位 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:400-404] |
| `AUDPKT_ACR_CONTROL0` | `0xE40` | 读改写 | `[19:0]` N | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:406-407] |
| `AUDPKT_ACR_CONTROL1` | `0xE44` | 读改写 | bit1 = 1 时用 `[23:4]` 的 CTS；为 0 时由控制器测量 CTS | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:408-412] |
| `AUDPKT_CHSTATUS_OVR0` | `0xE60` | 写 | 通道状态字节 0、1 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:414] |
| `AUDPKT_CHSTATUS_OVR1` | `0xE64` | 写 | 通道状态字节 3～6，字节 3 在最低 8 位 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:415] |

- `0x040` 在本项目的读取禁止名单里：读它会挂住总线（见 [HDMI 控制器 › README.md › 排障](../hdmi/controller/README.md#排障)）。Linux 与厂商内核仅写它，不读。
- `0x82C` 同样只能写：Linux 与厂商内核都不读它。在第二个口读它引发总线错误，整机以 `0x124` 复位（开发板实测，见下面"新表下启用 GPU 设备时的总线错误"一节）。
- 本项目的板上读数中，`CMU_STATUS` 为 `0x255`、`0x25a`、`0x24a`、`0x26a`，bit7 都是 0，即音频时钟开着（开发板实测，读数见 [HDMI 控制器 › platform.md](../hdmi/controller/platform.md#CMU_STATUS%20与三路时钟)）。这时 MCLK 的来源与频率未知。
- VO1 GRF 的 `CON3`（hdmi0）、`CON6`（hdmi1）bit13 是 `I2S_SEL`，Linux 写 1 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/rockchip/dw_hdmi_qp-rockchip.c:68-77、:438-443]。开发板实测两个寄存器都是 `0x00002E00`，bit13 已由固件置 1，无需再写。
- Linux 打开 HDMI 控制器的全部时钟（含 `aud`）后才访问寄存器 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/rockchip/dw_hdmi_qp-rockchip.c:634]。

### 第二个口只读记录的时钟守卫

一次旧表启动的开发板转储中，`GLOBAL_SWDISABLE`、`CMU_STATUS`、`AUDIO_INTERFACE_CONFIG0` 三行已完整写入内存日志，值分别为 `0x00000000`、`0x00000255`、`0x00000000`；被打断的第四次循环参数是偏移 `0x82C`、名字 `audio_interface_control0`，此后没有完整日志行。SEI 是异步异常，结合循环位置与前三行边界，触发访问是读 `AUDIO_INTERFACE_CONTROL0`（`0x82C`），按位读取的实验证实了这一点（见下面"新表下启用 GPU 设备时的总线错误"一节）。这次 `CMU_STATUS` 的 bit7 已为 0，仅查这个位不足以避免总线错误。

第二个口第一次点亮时，驱动在任何音频寄存器读取之前只读取得 CRU 快照，并逐项核对下列条件。判定按表从上到下进行，只报告第一个不满足项；任一项不满足就跳过整组 12 项读取，不开门、不解复位、不改选择器。

| 顺序 | 条件 | 通过值 | 跳过原因 |
|---|---|---|---|
| 1 | `CMU_STATUS` bit7 `AUDCLK_OFF` | 0 | `cmu_status has the audio clock off bit set` |
| 2 | `CLKGATE_CON62` bit13～15（I2S6 TX 源、小数分频、MCLK） | 全 0 | `clkgate_con62 has an i2s6 tx clock gate closed` |
| 3 | `SOFTRST_CON62` bit15（I2S6 TX MCLK 复位） | 0 | `softrst_con62 holds i2s6 tx mclk in reset` |
| 4 | `CLKSEL_CON144` bit8 与 `[7:3]` | AUPLL、源分频值 0；`& 0x1F8 == 0x100` | `clksel_con144 does not select aupll with integer divisor 1` |
| 5 | `CLKSEL_CON145` 整字 | `0x00010040`（分子 1、分母 64） | `clksel_con145 is not fractional divisor 1/64` |
| 6 | `CLKSEL_CON146` `[1:0]` | 1（TX MCLK 选小数分频） | `clksel_con146 does not select the fractional divider` |

CRU 偏移为 `0x540`、`0x544`、`0x548`、`0x8F8`、`0xAF8`，这些寄存器在任何时钟状态下都可读；映射用 `PAGE_READONLY | PAGE_NOCACHE`，读完立即解映射。CRU 映射失败同样跳过，不把缺省零值当成通过。跳过时只写一行原因，包含六个原始状态值：

```
disp.audio: port 1 first lightup: skip audio register dump: <reason> (cmu_status 0x<value>, clksel_con144 0x<value>, clksel_con145 0x<value>, clksel_con146 0x<value>, clkgate_con62 0x<value>, softrst_con62 0x<value>); no audio register was read
```

满足全部条件后，驱动按表的次序读取 12 项，每项一行。整组读取之前先写第一行并落盘：

```
disp.audio: port 1 first lightup: read 12 selected audio registers once before any audio write (no register is written; 0x040 and 0x82c are never read)
disp.audio: port 1 0x<偏移> <名字> = 0x<值>
```

只读表不含 `0x040` 与 `0x82C`：两者都是只写寄存器，读 `0x82C` 引发总线错误、整机以 `0x124` 复位，读 `0x040` 挂住总线。其余 12 项的偏移与名字见上一节"HDMI 控制器的音频寄存器"（去掉这两项）。

每次驱动加载仅判断一次。第一个口不进入这条路径。六个条件有任一项不满足时，只写上面的跳过行，一项都不读。

新表下的六个条件按上节的读数全部满足：`CMU_STATUS` bit7 为 0、`CLKGATE_CON62` bit13～15 为 0、`SOFTRST_CON62` bit15 为 0、`CLKSEL_CON144` 的 `& 0x1F8` 得 `0x100`、`CLKSEL_CON145` 为 `0x00010040`、`CLKSEL_CON146` 的 `[1:0]` 为 1。因此第二口在新表下通过时钟守卫并读取这 12 项。旧表在 `CLKSEL_CON144` 处跳过，一项都不读。

### 新表下启用 GPU 设备时的总线错误

带音频节点的表下，GPU 设备一旦被启用，整机在几十毫秒内以 `0x124` 复位；缺省表下同一段路径不复位。原因是第二个口第一次点亮时读了只写寄存器 `0x82C`，其余 12 项读取安全。取值来自开发板实测与一次开发板转储。

**按位读取，定位到 `0x82C`**（同一张只写 I2S6 的表，`CLKSEL_CON144` 读回 `0x104`：选 AUPLL 且不分频。测试驱动按 `AudioRegDumpMask` 的位读，缺省不读；该开关已从驱动删除）：

| 掩码 | 读的位 | 结果 |
|---|---|---|
| 不设 | 不读 | 第二口点亮，观察 150 秒不复位，`E` 行 0 |
| `0x1FFF` | 全部 13 项 | 启用后整机复位。日志止于第 10 位读取之前，第 0～9 位都读回了值 |
| `0x400` | 第 10 位 | 不复位，观察 166 秒。`0xE44` 读回 0 |
| `0x3E0` | 第 5～9 位 | 不复位，观察 166 秒 |
| `0x1F` | 第 0～4 位 | 启用后整机复位。日志止于第 3 位读取之前 |
| `0xC` | 第 2、3 位 | 启用后整机复位。日志止于第 3 位读取之前 |
| `0x8` | 第 3 位 | 启用后整机复位。日志止于第 3 位读取之前 |
| `0x1FF7` | 除第 3 位外的 12 项 | 不复位，观察 166 秒。12 项都读回了值 |

结论：

- 读第 3 位 `0x82C`（`AUDIO_INTERFACE_CONTROL0`）是整机复位的原因，其余 12 项读取安全。
- 这个寄存器的读取有时能返回：全读那一次它读回了值，约 33 ms 后才复位，日志已走到第 10 位。总线错误异步上报，日志的最后一行不能判定肇事访问，要靠按位分开。
- 12 项的读数：`0x044`、`0x820`、`0xAA8`、`0xC24`、`0xC28`、`0xE20`、`0xE40`、`0xE44`、`0xE60`、`0xE64` 都是 0；`0x0B0` `CMU_STATUS` 是 `0x255`；`0xC20` `PKT_AUDI_CONTENTS0` 是 `0x000A0100`。

**跳过 `0x82C` 之后的完整表**（带两个音频节点的表，1886 字节，掩码 `0x1FF7`）：

| 操作 | 结果 |
|---|---|
| GPU 设备停用时开机，再启用 | 不复位，观察 166 秒，`E` 行 0 |
| 带这张表重启，GPU 设备开机就启用 | 不复位 |
| 重启 GPU 设备 | 不复位 |

- 每一项之后，三个 `RKCP3003` 与三个 `CSAUDIO` 都是 OK，音频端点比缺省表多两个播放端点（端点名经 ssh 显示成问号，没有核对），第一个口桌面正常（Linkr 截图）。
- 这几项没有覆盖：冷开机；真正播放声音。

**做这类实验时的注意事项与恢复办法**：

- 第二口要接显示器且开着：HPD 为 0 时驱动不走第一次点亮这条路径，不读这些寄存器，测不到结果。
- 换表之后读回 `ACPITABL.DAT` 的长度，确认表真的换上了。
- 启用 GPU 设备之前先把开发板的下次启动设成 Armbian。这样复位后开发板进 Armbian，不会在 Windows 上循环复位。
- 进 Armbian 后先判断 `/workspace` 是否已挂载。卷有脏标记时不会自动挂载，要强制挂载，再换回缺省表（离线恢复做法见[恢复脚本](../../install/setup/recovery/README.md)）。强制挂载之后回到 Windows 及时对 C 盘执行磁盘检查。

## 配置顺序

Linux 主线按下列顺序配置一路 2 声道 PCM [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:340-398、:454-531、:985-1016]。厂商内核的顺序相同 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:660-725]。

1. 写 `GLOBAL_SWRESET_REQUEST` = bit10，复位音频数据通路。
2. 清 `PKTSCHED_PKT_EN` 的 ACR、音频采样包、音频信息帧三位。
3. 写 `AUDIO_INTERFACE_CONTROL0` = bit0，清 FIFO。
4. `AUDIO_INTERFACE_CONFIG0`：`[1:0]` = 1（I2S）；`[7:4]` = `0x1`（2 声道仅用第 0 条数据线）；`[26:24]` = 0 且 bit12 = 0；bit2 = 1。
5. 写 N 与 CTS，见下一节。
6. 写通道状态，再置 `AUDPKT_CONTROL0` 的 bit0 与 bit12。
7. 写音频信息帧，置 ACR、音频信息帧、音频元数据包三位，再置音频采样包一位。
8. 清 `GLOBAL_SWDISABLE` 的 bit10，打开音频数据通路。

- 关闭时，Linux 保持 ACR、音频采样包、音频信息帧继续发送，仅置 `GLOBAL_SWDISABLE` 的 bit10。原注释说明：部分显示器在收不到这些包时会关闭音频，恢复时出现爆音 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:503-520]。
- 换模式之后，主线仅在下一次打开音频流时重写 N [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:750-783]；厂商内核在每次像素时钟变化时重写 N [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:811-818、:2849]。
- 第 1 步复位的范围仅限音频数据通路，视频不受影响 [推断]，依据是位名。

### 本项目的两个口写入

两个口按上一节的第 2～8 步配置，共 14 笔。第 1 步的 `GLOBAL_SWRESET_REQUEST`（`0x040`）不写：读它会挂住总线，本驱动把它列为禁止访问，以第 3 步的清 FIFO 代替复位（见 [design.md › 设计选择](design.md#设计选择)）。第二个口在接入点表的两个时刻执行：点亮并清 avmute 之后、显示器接上并重新设置链路之后；第一个口在换模式第 6 步之后、整组写回之后执行，不换模式的三种提交结果之后在音频包没打开或字符率变了时执行（见本节末尾"第一个口的执行时机"）。

| 笔 | 寄存器 | 偏移 | 写法 | 值 |
|---:|---|---|---|---|
| 1 | `PKTSCHED_PKT_EN` | `0xAA8` | 读改写 | 清 bit1 ACR、bit2 音频采样包、bit15 音频信息帧 |
| 2 | `AUDIO_INTERFACE_CONTROL0` | `0x82C` | 整字写 | `0x00000001`（清音频 FIFO）；不读 |
| 3 | `AUDIO_INTERFACE_CONFIG0` | `0x820` | 读改写 | `0x00000015`：`[1:0]` = 1 I2S、`[7:4]` = 0x1 第 0 条数据线、bit2 = 1 FIFO 溢出自动清，`[26:24]` = 0 |
| 4 | `AUDPKT_ACR_CONTROL0` | `0xE40` | 读改写 | `[19:0]` = N，按本次字符率算 |
| 5 | `AUDPKT_ACR_CONTROL1` | `0xE44` | 读改写 | 有整数 CTS 时（规范推荐表的一档，或表外恰好整除）置 bit1 并写 `[23:4]`；否则 bit1 与 `[23:4]` 都清，由控制器测量。取法见[音频时钟再生（N 与 CTS）](#音频时钟再生（N%20与%20CTS）) |
| 6 | `AUDPKT_CHSTATUS_OVR0` | `0xE60` | 整字写 | `0x00000004` |
| 7 | `AUDPKT_CHSTATUS_OVR1` | `0xE64` | 整字写 | `0x00000202` |
| 8 | `AUDPKT_CONTROL0` | `0xE20` | 读改写 | bit0 用寄存器里的通道状态、bit12 强制奇偶位 |
| 9～11 | `PKT_AUDI_CONTENTS0`～`2` | `0xC20`、`0xC24`、`0xC28` | 整字写 | `0x000A0100`、`0x00000170`、`0x00000000` |
| 12 | `PKTSCHED_PKT_EN` | `0xAA8` | 读改写 | 置 bit1 ACR、bit15 音频信息帧、bit8 音频元数据包 |
| 13 | `PKTSCHED_PKT_EN` | `0xAA8` | 读改写 | 置 bit2 音频采样包 |
| 14 | `GLOBAL_SWDISABLE` | `0x044` | 读改写 | 清 bit10，打开音频数据通路 |

- 只写寄存器 `0x82C`、`0xE60`、`0xE64`、`0xC20`～`0xC28` 一律整字写，一笔都不读；其余几笔读改写。`0x040` 不在计划里，也不在只读记录里。
- 打开条件：`CMU_STATUS` 的三路视频时钟（bit1、bit3、bit5）与音频时钟（bit7）都为 0，且 EDID 的 CTA 扩展块头声明支持基本音频。点亮早于读 EDID，缓存里没有有效 EDID 时按 `no valid edid in the cache yet` 跳过；显示器不支持音频时按 `cta header declares no basic audio` 跳过。
- 条件不满足时不写打开计划，写一行原因与取值：`disp.audio: port <n> config: skip audio register write: <原因> (cmu_status 0x<值>, char_rate_khz <值>, edid_valid <值>, edid_len <值>, cta <值>, basic_audio <值>); occurrence <次数>, no audio register was written`。同一个口的同一原因只在第一次出现时写出，之后只计数；两个口各记各的，另一个口的同一原因照样写第一行。映射失败与访问被拒两类日志同样按口去重。
- 显示器不收音频时关音频包：原因是没有有效 EDID、没有 CTA 扩展块、扩展块头没声明基本音频，或这档字符率配不出音频，而本口不是确知关着时，写一笔关闭计划——读改写 `PKTSCHED_PKT_EN`（`0xAA8`），清 bit1 ACR、bit2 音频采样包、bit15 音频信息帧，照 Linux 主线 `dw_hdmi_qp_bridge_clear_audio_infoframe` `[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:883-891]`。不清时上一台显示器打开的音频包继续发送：第二个口的点亮序列不复位控制器，其它路径只按位改 AVI、VSI、GCP、DRMI 的使能。写成功后本口记"确知关着"并写一行 `disp.audio: port <n> close: acr, audio sample and audio infoframe packets disabled (…) because <原因>`；打开计划写成功、写了一半被拒或设备重新启动时清掉这一记录。字符率为 0（本口没点亮）或时钟关着时不写（时钟关着时访问 `0xB0` 以上的偏移会 SError）。第一个口这一笔同样经 hdmi0 白名单。
- 条件满足时先写一行首行并落盘，再按上表写 14 笔，最后写结论行与核对行。每次链路设置之后整组重写：换模式改变字符率时 N 随之改变，整组写回会覆盖 `PKTSCHED_PKT_EN`。

```
disp.audio: port <n> config: audio packets on at <字符率> khz (fs 48000 hz, n <N>, cts <CTS> <fixed | measured by the controller>, <依据>; char rate x n / (128 x fs) = <整数部分> remainder <余数>), 14 register write(s)
disp.audio: port <n> config: readback audpkt_acr_control0 0x<值> (n <N>), audpkt_acr_control1 0x<值> (cts <CTS>, override <0/1>); i2s<5/6> mclk clksel 0x<选择器> 0x<小数分频> 0x<MCLK 选择器>: <结论>
```

- 结论行：`fs` 是按固定格式取的采样率；`cts` 后写 `fixed`（固定写入）或 `measured by the controller`（写 0，由控制器测量，这时 `cts` 印 0）。`<依据>` 是 `hdmi spec table row`（规范推荐表的一档）、`hdmi spec table row whose cts is not an integer`、`not in the hdmi spec table: n searched, integer cts`、`not in the hdmi spec table: n searched, no integer cts within 20 bits` 之一。括号末段是按标称字符率计算的 CTS 整数部分与余数：表外据此决定固定还是测量；1/1.001 倍的档以 kHz 取整作键，按键计算的余数不为 0，写入的是按真实时钟计算的推荐值。
- 核对行：回读 `0xE40` 与 `0xE44`（两者都是读改写过的可读寄存器），`n` 取 `[19:0]`，`cts` 取 `[23:4]`，`override` 是 bit1。之后只读该口 I2S 的三个 MCLK 选择器（第一个口 `CLKSEL_CON140`～`142`，第二个口 `CLKSEL_CON144`～`146`），按 [时钟与复位](#时钟与复位) 的取值判定：`aupll / 1 / 64 = 12.288 mhz = 256 x 48000 hz, the i2s stream is 48000 hz` 表示 MCLK 是 12.288 MHz 的链；其余结论（源选择器、小数分频、MCLK 选择器不对，或 CRU 映射失败）的末句都是 `the i2s rate is not confirmed`。MCLK 不对时仍按 48 kHz 配置，这一行只用于判读。
- 不接显示器时这条路径不执行：两个时刻都以第二个口已点亮或已接上为前提，因此不写任何音频寄存器，与只读记录的起点逐项相同。
- 第一个口的接入：换模式第 6 步成功之后、放锁之前；整组写回之后（写回已把 `PKTSCHED_PKT_EN` 按快照恢复，快照里音频包是关的）；不换模式的三种提交结果之后（见下面"第一个口的执行时机"）。只有持 `Disp->Lock` 的写回路径配置音频：停止设备经 `RkgDispRestorePort0` 写回时不持锁，按设计也不必关音频（链路关闭后音频包随之停止）。换模式、写回与提交结果都按本模式的线路计划算字符率（8 位等于像素时钟，10 位是 1.25 倍，4:2:0 按规范除以 16）。
- 第一个口的每一笔读写经 `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpAudioRead`、`RkgDispHdmiQpAudioWrite`、`RkgDispHdmiQpAudioMod` 过 hdmi0 访问白名单；被拒的那一笔不访问，整次配置判失败，原因与取值写在白名单的 `disp.hdmi` 行与 `disp.audio` 的总结行。`FirstPortModeset` 为 0 时一个音频偏移都不访问，写一行原因。
- 第一个口同样不写 `0x040`、不读 `0x82C`；六个只写寄存器一律整字写。

### 第一个口的执行时机

换模式第 6 步之后的那一次配置直接执行。其余时刻先经纯函数 `RkgDispAudioPort0Need`（`driver/dispout_audio.h`）判要不要配置，按下表从上到下取第一个成立的一行。要配置时调同一个配置入口，入口里的打开条件（`CMU_STATUS`、EDID 与 CTA 基本音频）仍然在入口里判。

| 顺序 | 条件 | 结论 |
|---:|---|---|
| 1 | 调用点不认识，或没有输入 | 不配置，写 `W` 行 |
| 2 | 停止设备的整组写回之后 | 不配置：调用方不持 `Disp->Lock`，链路随设备停止而关闭 |
| 3 | `FirstPortModeset` 为 0 | 不配置：hdmi0 归固件 |
| 4 | 持 `Disp->Lock` 的整组写回之后（换模式失败、10 秒重写回、显示器唤醒） | 配置：写回按快照把音频包的使能位写成关，记下的"已打开"不算数 |
| 5 | 没有生效模式，或显示器被系统关着（`PortPowerOff`） | 不配置 |
| 6 | 第一个口按断开报着 | 不配置 |
| 7 | 字符率为 0 | 不配置 |
| 8 | 记下的音频包已打开，且上一次配置时的字符率等于本次 | 不配置：已按这个字符率打开 |
| 9 | 其余 | 配置 |

- 第 5～9 行用于不换模式的三种提交结果：沿用固件时序（启动后第一次提交，含重启 GPU 设备之后）、只做第 6 步（`layer only`）、时序与窗口都没变（`no register written`）。判定与配置都在该提交记下生效模式的同一次持 `Disp->Lock` 里；显示器被系统关着时提交只记模式，不经过这三种结果。
- 字符率按生效模式的像素时钟、实际线路位深与最近一次写进硬件的编码计算，与换模式那一次配置是同一个算式。因此换模式之后紧跟的 `layer only` 判为已打开；同一模式下切到 4:2:0 时字符率减半，判为要配置，N 随之重算。
- "已打开"与它的字符率是驱动记下的状态，不读硬件：配置成功时记下；配置跳过、映射失败、访问被拒时清掉；设备启动时两个口都清掉（停止设备的写回已按快照关掉第一个口的音频包，冷开机时固件也不开）；第一个口拔掉或接上时清掉。
- 第一个口拔掉或接上（真拔插与 `HdmiTestMask` bit0 的模拟同一条路）时一个寄存器都不写，只按新的连接态发一次状态：拔掉时 `Flags` 为 0，音频端点显示未连接；接上时 `Flags` 为 `0x3`（`pkt_open` 0）。系统随后提交目标 0，提交结果通常是 `no register written`，按第 9 行重新配置。
- 日志：配置时与换模式那一次相同（首行、14 笔、结论行）。不配置时写一行原因，同一原因只写第一次，之后只计数；已打开那一种在每次配置成功之后只写第一次，避免每次提交都写一行：

```
disp.audio: port 0 config after <调用点>: audio packets are already on at <字符率> khz, not rewritten (this line is written once after each config; <n> commit(s) kept so far)
disp.audio: port 0 config after <调用点>: not configured: <原因> (FirstPortModeset <0/1>, lit <0/1>, connected <0/1>, char_rate_khz <值>, pkt_open <0/1> at <值> khz); occurrence <次数>, no audio register was written
disp.audio: port 0 <connected/disconnected>: audio packet record cleared (was open <0/1> at <值> khz), no audio register written; <后续>
```

- `<调用点>` 是 `keeps the firmware timing`、`layer only`、`no register written`、`write back`、`restore (stop)` 之一。前三个与该次提交的 `disp.mode: port 0` 行里的同一句对应，后两个对应整组写回的 `disp.mode: port 0 restore (…)` 行。停止设备的原因是 `the device stop path does not write audio (the display lock is not held; the link stops with the device)`。

## 音频时钟再生（N 与 CTS）

显示器按 `128 × fs = f_TMDS × N ÷ CTS` 恢复采样率 `fs`。`f_TMDS` 是 TMDS 字符率：8 位 RGB 等于像素时钟，10 位 RGB 是像素时钟的 1.25 倍。N 写在 `AUDPKT_ACR_CONTROL0` 的 `[19:0]`；CTS 写在 `AUDPKT_ACR_CONTROL1` 的 `[23:4]`，bit1 为 1 时按写入的值发送，为 0 时由控制器测量。两个字段都是 20 位，上限 1 048 575 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:406-412]。

### 取法

1. 字符率是下面推荐表的一档：N 与 CTS 都取表中的值，CTS 固定写入。表中只有一格的 CTS 不是整数（74.25/1.001 MHz 的 32 kHz，210 937.5），那一格由控制器测量。
2. 表外的字符率：N 按 Linux 主线的算式选，即在 `128 × fs ÷ 1500` 到 `128 × fs ÷ 300` 之间先取 `f_TMDS × N` 除以 `128 × fs` 的余数最小者，余数相同时取最接近 `128 × fs ÷ 1000` 者 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:249-306]。本驱动另加一条上限：`f_TMDS × N ÷ (128 × fs)` 不超过 20 位。余数为 0 时 CTS 是整数，固定写入；余数不为 0 时由控制器测量。
3. 88.2、176.4 kHz 与 96、192 kHz 用 44.1 与 48 kHz 的 N 乘 2 或 4，CTS 不变，与主线相同 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:233-246、:324-337]。

- 48 kHz 下，整数 kHz 的表外字符率按算式都得 N = 6144、CTS 等于字符率的 kHz 数、余数为 0。本驱动的模式时钟来自 EDID 的详细时序（以 10 kHz 为单位）与 CTA 视频码表（整数 kHz），因此固定格式 48 kHz 下每一档都固定写入 CTS；由控制器测量只出现在 44.1 kHz 族的部分组合与上面那一格 32 kHz。
- 主线 `dw-hdmi-qp.c` 另有一张表外各档的 N 表，注释说明它是这个算式结果的预先计算 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:43-102]。本驱动不另存那张表，由算式现算：162 MHz 及以下各档的 N 与那张表相同，只有 73 250 与 146 250 kHz 的 32 kHz 不同，主线取 11648，CTS 不是整数，算式取 4096，CTS 等于 kHz 数。
- 20 位上限的例子：593 410 kHz（4K59.94 的详细时序写法）、44.1 kHz 时，主线的算式取余数为 0 的 N = 14112，CTS = 1 483 525，超过 20 位。加上限后取 N = 5293，余数不为 0，由控制器测量，按算式的 CTS 约 556 427。

### 推荐表

每格写"N / CTS"。

| 字符率（kHz） | 时钟 | 32 kHz | 44.1 kHz | 48 kHz |
|---|---|---|---|---|
| 25 175 | 25.2/1.001 MHz | 4576 / 28 125 | 7007 / 31 250 | 6864 / 28 125 |
| 25 200 | 25.2 MHz | 4096 / 25 200 | 6272 / 28 000 | 6144 / 25 200 |
| 27 000 | 27 MHz | 4096 / 27 000 | 6272 / 30 000 | 6144 / 27 000 |
| 27 027 | 27 × 1.001 MHz | 4096 / 27 027 | 6272 / 30 030 | 6144 / 27 027 |
| 54 000 | 54 MHz | 4096 / 54 000 | 6272 / 60 000 | 6144 / 54 000 |
| 54 054 | 54 × 1.001 MHz | 4096 / 54 054 | 6272 / 60 060 | 6144 / 54 054 |
| 74 176 | 74.25/1.001 MHz | 11648 / 由控制器测量（210 937.5） | 17836 / 234 375 | 11648 / 140 625 |
| 74 250 | 74.25 MHz | 4096 / 74 250 | 6272 / 82 500 | 6144 / 74 250 |
| 148 352 | 148.5/1.001 MHz | 11648 / 421 875 | 8918 / 234 375 | 5824 / 140 625 |
| 148 500 | 148.5 MHz | 4096 / 148 500 | 6272 / 165 000 | 6144 / 148 500 |
| 296 703 | 297/1.001 MHz | 5824 / 421 875 | 4459 / 234 375 | 5824 / 281 250 |
| 297 000 | 297 MHz | 3072 / 222 750 | 4704 / 247 500 | 5120 / 247 500 |
| 593 407 | 594/1.001 MHz | 5824 / 843 750 | 8918 / 937 500 | 5824 / 562 500 |
| 594 000 | 594 MHz | 3072 / 445 500 | 9408 / 990 000 | 6144 / 594 000 |

- 每格都满足 `f × N = CTS × 128 × fs`，1/1.001 倍的档按真实的 1000/1001 倍时钟计算；单测逐格核对，并核对 N 与 CTS 都在 20 位之内（最大的 CTS 是 990 000）。
- 1/1.001 倍与 1.001 倍的档按 Linux 的写法以 kHz 取整作键：Linux 以 25 175 000、27 027 000、74 176 000、148 352 000 Hz 作键 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi.c:568-628]。本驱动的模式时钟到不了 74 176 等几档（详细时序是 10 kHz 的整数倍），它们按表外的取法处理，例如 148 350 kHz 得 6144 / 148 350。
- 依据：25.175～148.5 MHz 各档与 297 MHz 的 N 与主线 `dw-hdmi.c` 的 `hdmi_compute_n` 相同，那张表按 HDMI 规范写成 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi.c:568-628]；六档 CTS 与主线 `dw-hdmi-qp.c` 的 `common_tmds_cts_table` 相同，主线注释说明它们是 HDMI 规范音频一章的推荐值 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:104-123]。594 MHz、297/1.001 MHz 与 594/1.001 MHz 三行是 HDMI 1.4b 与 2.0 推荐表的取值，本地没有规范原文 [推断]；按上式逐格计算，CTS 都是整数，594 MHz、48 kHz 的 N = 6144 也是 `dw-hdmi.c` 对表外字符率的取值 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi.c:607-619]。

### 与 Linux 驱动的对照

| 驱动 | 594 MHz、48 kHz 的 N | CTS | 依据 |
|---|---|---|---|
| 主线 `dw-hdmi-qp.c`（RK3588 的 QP 控制器） | 10240 | 594 MHz 不在 CTS 表中，由控制器测量，应测得 990 000 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:96-98、:104-123、:198-214] |
| 厂商内核 `dw-hdmi-qp.c` | 10240 | 一律由控制器测量（CTS 写 0） | [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:155-156、:791-801] |
| 主线 `dw-hdmi.c`（旧的 DW HDMI 控制器） | 6144（表外的缺省值） | I2S 输入时由控制器测量 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi.c:607-619、:650-681] |
| 本驱动 | 6144 | 594 000，固定写入 | 推荐表 |

- 主线 `dw-hdmi-qp.c` 的 297 与 594 MHz 在 32 kHz 下取 3073 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:96-98]，按上式计算的 CTS 不是整数（约 222 822.51 与 445 645.02）；推荐值是 3072。厂商内核同样取 3073 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:155-156]。
- 10240 与 6144 都在合规范围内，显示器都应能恢复 48 kHz；两者的差别是 ACR 包的速率（48 kHz 时每秒 600 个与 1000 个）。

### 固定写入与控制器测量

- 固定写入的理由：TMDS 字符时钟由 HDPTX PHY 的锁相环从 24 MHz 参考时钟得到（见 [PHY 锁相环 › platform.md](../hdmi/phy-pll/platform.md)），I2S 的 MCLK 由 AUPLL 从同一个 24 MHz 晶振得到（见[时钟与复位](#时钟与复位)）。两者同源，比值不变，CTS 是常数 [推断]。
- 开发板实测：第二个口在 74.25 与 148.5 MHz 下固定写入 CTS（日志 `n 6144, cts 74250, override` 与 `n 6144, cts 148500, override`），播放测试音没有杂音；两个口在 594 MHz 下交给控制器测量（日志 `n 10240, cts 0, measured by the controller`），播放时测试音上叠着杂音，不播放时没有。显示器是同一台 Pixio PX27U。
- 控制器测量的 CTS 为什么在这里不对，未查明。可能的原因 [推断]：控制器以音频时钟 `aud`（该口 I2S 的 MCLK）为参照测量 CTS。Linux 两份驱动的 MCLK 都是 128 × fs（`mclk-fs` = 128）[参考: linux/soc/rk3588-base.dtsi:375-389]，本驱动是 256 × fs；Linux 的头文件里没有告诉控制器 MCLK 倍率的字段。控制器若按 128 × fs 换算，测得的 CTS 是正确值的一半，显示器恢复出 96 kHz 的采样时钟，与 48 kHz 的音频采样包不符，周期性地欠载。
- 控制器测得的 CTS 在 `AUDPKT_ACR_STATUS0`（`0xE4C`）[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:413]，位定义未查到。只有厂商内核的寄存器转储读它 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:4556]，主线不访问，它也不在第一个口的白名单里，本驱动不读。
- 测量只留给没有整数 CTS 的组合：这时任何固定的 CTS 都与实际比例不符，长时间播放会累积误差。

### 流的实际采样率

- `csaudiork3x` 只提供 48 kHz、16 位、2 声道 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Filters/speakerwavtable.h:19-25]；I2S 分频固定为 BCLK = MCLK ÷ 4、每帧 64 个 BCLK，LRCK = MCLK ÷ 256 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.cpp:178-184]。播放其他采样率的文件时，由 Windows 的音频引擎转换成端点格式 48 kHz [推断]。
- GPU 内核驱动不从音频驱动取得采样率：驱动间接口的消息不带格式（见 [design.md › 驱动间接口](design.md#驱动间接口)），N 与 CTS 按固定格式 48 kHz 计算。每次配置之后，核对行写出该口 I2S 的三个 MCLK 选择器；它们是 12.288 MHz 的链时，流的采样率就是 48 kHz。
- 开发板实测的旁证：第二个口在 148.5 MHz 下以 48 kHz 的固定 CTS 播放没有杂音。若流不是 48 kHz，显示器按固定 CTS 恢复的 48 kHz 与采样包的速率不符，同样会周期性地断续。因此 594 MHz 的杂音不是 44.1 kHz 的流使 CTS 越过 20 位造成的：48 kHz、N = 10240 时 CTS 应为 990 000，在 20 位之内；若流是 44.1 kHz，CTS 应为 1 077 551，才会越界。

## 通道状态

48 kHz、16 位 PCM 的通道状态字节由 Linux 的缺省值加采样率与字长得到 [参考: ext-src/linux-hdmi-audio/sound/core/pcm_iec958.c:29-45、:48-116][参考: ext-src/linux-hdmi-audio/include/sound/asoundef.h:39-145]。

| 字节 | 值 | 含义 |
|---|---|---|
| 0 | `0x04` | 消费类、PCM、不主张版权、无预加重 |
| 1 | `0x00` | 类别：通用 |
| 2 | `0x00` | 源与声道号未指定（控制器不写这一字节） |
| 3 | `0x02` | 采样率 48 kHz，时钟精度等级 II |
| 4 | `0x02` | 字长 16 位（最大 20 位） |

写入值：`AUDPKT_CHSTATUS_OVR0` = `0x00000004`，`AUDPKT_CHSTATUS_OVR1` = `0x00000202` [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:408-452]。

## 音频信息帧

2 声道 PCM 的音频信息帧共 14 字节，编码类型、采样率与字长都写"参照流头部"，与 Linux 的 `hdmi-codec` 相同 [参考: ext-src/linux-hdmi-audio/sound/soc/codecs/hdmi-codec.c:539-549][参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:354-361、:392-411]。

| 字节 | 值 | 含义 |
|---|---|---|
| 类型 | `0x84` | 音频信息帧 |
| 版本 | `0x01` | |
| 长度 | `0x0A` | 10 个数据字节 |
| 校验和 | `0x70` | 全部字节之和模 256 为 0 |
| PB1 | `0x01` | 编码类型 0（参照流头部），声道数减 1 = 1 |
| PB2 | `0x00` | 采样率与字长参照流头部 |
| PB3 | `0x00` | |
| PB4 | `0x00` | 扬声器分配 0：前左、前右 |
| PB5～PB10 | `0x00` | 不禁止下混，电平偏移 0 dB |

写入值按主线的打包方式：头部的版本与长度放在 `PKT_AUDI_CONTENTS0` 的 `[15:8]` 与 `[23:16]`，其余字节从校验和起每 4 字节一个字 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:896-919]。

| 寄存器 | 值 |
|---|---|
| `PKT_AUDI_CONTENTS0` | `0x000A0100` |
| `PKT_AUDI_CONTENTS1` | `0x00000170` |
| `PKT_AUDI_CONTENTS2` | `0x00000000` |

## 术语

| 术语 | 定义 |
|---|---|
| ACR | 音频时钟再生包（Audio Clock Regeneration），携带 N 与 CTS，显示器据此恢复采样时钟 |
| N、CTS | ACR 的两个参数，满足 `128 × fs = f_TMDS × N ÷ CTS` |
| 音频信息帧 | 描述声道数与扬声器分配的信息帧（Audio InfoFrame，类型 `0x84`） |
| 通道状态 | IEC 60958 的通道状态位，描述采样率、字长与版权 |
| MCLK、BCLK、LRCK | I2S 的主时钟、位时钟与帧时钟 |
| GSIV | ACPI 表里写的中断号，等于 GIC SPI 号加 32 |
