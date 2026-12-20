# HDMI PHY 与锁相环：寄存器与外部事实

本文件只写 PHY 侧的寄存器与外部驱动的事实。VOP2 与 HDMI 控制器的事实见 [docs/external/vop2-hdmi/README.md](../../../external/vop2-hdmi/README.md) 与本模块的兄弟目录。

## 地址窗

| 块 | 物理基址 | 长度 |
|---|---|---|
| PHY 本体（第二个口） | `0xFED70000` | `0x2000`（寄存器到 `0x18B4`） |
| HDPTX GRF（第二个口） | `0xFD5E4000` | `0x1000` |
| PHY 本体（第一个口） | `0xFED60000` | 同第二个口，`0x2000` |
| HDPTX GRF（第一个口） | `0xFD5E0000` | `0x1000` |
| PMU1CRU（两口共用） | `0xFD7F0000` | `0x2000`（`0xA0C`、`0xA10` 越过第 0 页） |

- 驱动映射 PHY 本体窗的长度是 64 KiB，即 `RKG_DISP_PHY_WIN_LEN`。
- 两个口的 PHY 在端口描述表里各一项，四个基址都从表里取；新表的 `GPU0` `_CRS` 带 PHY 窗口时，驱动用资源地址覆盖表里的基址。第一个口另要换模式的开关非 0，才进 PHY 序列。

## HDPTX GRF

- `CON0` = `+0x00`，hiword 写：写入值 = `(掩码 << 16) | (值 & 掩码)`。
- `STATUS` = `+0x80`，只读，用于轮询。

| 位 | 名称 | 方向 |
|---|---|---|
| 11 | `LC_REF_CLK_SEL` | 写 |
| 7 | `I_PLL_EN` | 写 |
| 6 | `I_BIAS_EN` | 写 |
| 5 | `I_BGR_EN` | 写 |
| 3 | `O_PLL_LOCK_DONE` | 读 |
| 2 | `O_PHY_CLK_RDY` | 读 |
| 1 | `O_PHY_RDY` | 读 |

## PMU1CRU 的 PHY 软复位

| 寄存器 | 偏移 | 位 | 含义 |
|---|---|---|---|
| `SOFTRST_CON03` | `+0xA0C` | 15 | `init`（第二个口） |
| `SOFTRST_CON04` | `+0xA10` | 0 / 1 | `cmn` / `lane`（第二个口） |
| `SOFTRST_CON03` | `+0xA0C` | 11 / 12 / 13 | `init` / `cmn` / `lane`（第一个口） |

- hiword 写，`1` 表示保持在复位中。
- PMU1CRU 是两个口共用的。第二个口用 `CON03` bit15 加 `CON04` bit0/1；第一个口的三个位都在 `CON03`，因此端口表里它的两个复位偏移是同一个 `0xA0C`，靠三个位区分。
- 关断时三个复位按 BSP 的顺序 lane → cmn → init 各写一笔：第二个口 `+0xA10` = `0x00020002`、`+0xA10` = `0x00010001`、`+0xA0C` = `0x80008000`；第一个口三笔都在 `+0xA0C`（`0x2000`、`0x1000`、`0x800`）。
- 三个复位的位置与 Linux 的复位表一致：`PMU1CRU_SOFTRST_CON03` 的 bit11/12/13 是 `SRST_HDPTX0_INIT/CMN/LANE`，bit15 是 `SRST_HDPTX1_INIT`；`PMU1CRU_SOFTRST_CON04` 的 bit0/1 是 `SRST_HDPTX1_CMN/LANE`。PMU1CRU 的复位从 `0xFD7F0000 + 0x0A00` 起，每个寄存器 16 位，`CON03` 因此是 `+0xA0C`、`CON04` 是 `+0xA10` `[参考: linux/soc/rst-rk3588.c:22-23、:786-795]`。
- 第一个口的三个位合起来是 `0x3800`，EDK2 一次写这个值。驱动把它拆成两笔写同一个偏移：先 `0x800`（init）、再 `0x3000`（cmn 与 lane）。后面放 init 与放 cmn 也各写这一笔，`CON04` 一个位都不碰。
- 换模式的开关为 0 时，第一个口在 PHY 序列的入口被拒，PHY0 一个位都不写，三个复位都留给固件。

## CRU 的 PHY APB 复位

| 寄存器 | 偏移（CRU `0xFD7C0000`） | 位 | 复位号 | 含义 |
|---|---|---|---|---|
| `SOFTRST_CON72` | `+0xB20` | 5 | `SRST_P_HDPTX0`（538） | 第一个口 PHY 的 APB 复位 |
| `SOFTRST_CON72` | `+0xB20` | 6 | `SRST_P_HDPTX1`（539） | 第二个口 PHY 的 APB 复位 |

- 依据：
  - 设备树给每个 PHY 的第二个复位是 `SRST_P_HDPTX0` / `SRST_P_HDPTX1`，名为 `"apb"` `[参考: linux/soc/rk3588-base.dtsi:3388-3393]`。
  - 复位号 `[参考: linux/soc/dt-bindings-reset/rockchip,rk3588-cru.h:615-616]`。
  - 复位表把它们记为 `(72, 5)` 与 `(72, 6)`，CRU 的复位从 `0xFD7C0000 + 0x0A00` 起、每个寄存器 16 位 `[参考: linux/soc/rst-rk3588.c:13-14、:695-696]`。
  - `RK3588_SOFTRST_CON(x)` = `x × 4 + 0xa00`，72 号即 `0xB20` `[参考: linux/soc/clk.h:494]`。
  - 同一寄存器号的门控也是这两位：`PCLK_HDPTX0` / `PCLK_HDPTX1` 在 `CLKGATE_CON(72)` 的 bit5 / bit6 `[参考: linux/soc/clk-rk3588.c:2087-2090]`。
- 复位号到"寄存器、位"的换算（复位号除以 16 得寄存器、余数得位）在 Linux 的 `drivers/clk/rockchip/softrst.c`，本机没有这份文件。上表的换算按 `rst-rk3588.c` 第 13～14、22～23 行的注释与宏推出；同一换算用在 PMU1CRU 上得到的 `+0xA0C`、`+0xA10` 与 EDK2 写的地址相同，见上一节。
- hiword 写，`1` 表示保持在复位中。`SOFTRST_CON72` 的其余位是 USBDP、USB2PHY GRF 等别的模块的复位，驱动只写本口这一位。
- 驱动在锁相环相的步骤 2 与关断计划的开头各给它一个脉冲：置位、等 20 µs、放开，照 BSP 的 `rk_hdptx_pre_power_up` 与 `rk_hdptx_phy_disable` `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1133-1135、:1212-1214]`。EDK2 没有这一步。
- CRU 映射一页（`0x1000`），与 HDPTX GRF 同长。

## PHY 本体

- 除 4 处读改写之外只写不读：`0x178`（SDM_EN）、`0x190`（SDM_NUM_SIGN）、`0x1A4`（SDC_N）、`0x218`（PCG 的两段）。
- 写入分 5 组：CMN 固定块 `0x20-0x140`（71 条）、表项相关的 `0x144-0x1C0`、CMN 后半块 `0x170-0x26C`、SB 块 `0x414-0x420`、LNTOP 与 lane 块 `0x800-0x81C` 与 `0xC0C-0x1880`。
- 关断另写 8 笔空闲值，照 BSP `rk_hdptx_phy_disable`：`0x81C` = `0x00`、`0xC00` = `0x82`、`0x43C` = `0xc1`、`0x440` = `0x01`、`0xC04` / `0x1004` / `0x1404` / `0x1804` = `0x80` `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1216-1223]`。下一次点亮先给 APB 复位一个脉冲，这些值回到缺省值。
- LNTOP 的取值与码率档有关，五笔一起换（`0x804`～`0x814`）：字符率高于 340 MHz（码率高于 3 400 000 kHz）走 1/40 档 = `00 00 0f ff ff`，其余走 1/10 档 = `07 c1 f0 7c 1f`；`0x800` = `06` 与 `0x818` = `07` 两档相同。1080p60 的码率 1 485 000 kHz 与第一个口开发板上的快照时钟都落在 1/10 档；4K60 的 5 940 000 kHz 走 1/40 档。EDK2 的分支条件是 `>= 3 400 000`，本项目取"高于"，与开扰码的门槛一致，见 [design.md › DSP-HDMI-PHY-LANE](design.md#DSP-HDMI-PHY-LANE%20lane%20相)。
- 4 条 lane 的寄存器基址 = `0xC00` 加 lane 号乘 `0x400`。
- `+0x078`（`LANE_REG(n1e)`，线对间偏斜）按 BSP 的 TMDS lane 序列写 `0x02`、`0x02`、`0x02`、`0x0a`，原文注释 "Keep Inter-Pair Skew in the limits" `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:840-845]`；EDK2 写 `0x00`、`0x00`、`0x00`、`0x08`。

## 轮询与延时

| 项目 | 值 |
|---|---|
| 等 `PHY_CLK_RDY` | 50 次乘 20 µs |
| 等 `PHY_RDY` 与 `PLL_LOCK_DONE` | 50 次乘 100 µs |
| 放复位与 `PLL_EN` 之间的延时 | 3 次乘 10 µs |

## 锁相环参数

一项表项 13 个字段：码率（kHz）、`mdiv`、`mdiv_afc`、`pdiv`、`refdiv`、`sdiv`、`sdm_en`、`sdm_deno`、`sdm_num_sign`、`sdm_num`、`sdc_n`、`sdc_num`、`sdc_deno`。

| 字段 | CMN 偏移 | 写法 |
|---|---|---|
| `mdiv` | `0x144` | 整字写 |
| `mdiv_afc` | `0x154` | 整字写 |
| `pdiv`、`refdiv` | `0x164` | 整字写 `(pdiv << 4) | refdiv` |
| `sdiv` | `0x168`、`0x218` | 整字写 `sdiv << 4`；`0x218` 的 `[7:1]` 是读改写（`[7:4]` sdiv 与 `[3:1]` 位深分频合成一笔） |
| `sdm_en` | `0x178` | 读改写 bit6 |
| `sdm_deno` | `0x180` | 整字写 |
| `sdm_num_sign` | `0x190` | 读改写 bit3 |
| `sdm_num` | `0x194` | 整字写 |
| `sdc_n` | `0x1a4` | 读改写 `[2:0]` |
| `sdc_num` | `0x1b0` | 整字写 |
| `sdc_deno` | `0x1c0` | 整字写 |

- 码率的单位是 kHz，等于像素时钟 kHz 乘 10（8bpc TMDS）。1080p60 = 1 485 000 kHz。
- 表共 21 档，在 `driver/dispout_pll.c`：EDK2 `ROPLL_TMDS_CONFIG` 的 20 档，码率单位（kHz）与次序照 EDK2 `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:662-705]`；另加字符率 461.10125 MHz 一档。
- 加的那一档：算式对这个码率给的小数分频是 SDM 15/13、SDC 7/13，与厂商调过的 SDM 53/71、SDC 6/35（`sdc_n` 字段 2）不同，因此单列。这组参数是 Linux 驱动表里同一档的数值（单个频点的硬件参数）`[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:455-480]`。
- Linux 驱动的表另有字符率 50.25 MHz（码率 502 500 kHz）一档；算式对这个码率给出的参数与它逐字段相同，所以不列进表，由算式给出。
- 21 档的码率（kHz）按从大到小列出：5 940 000、4 611 012、3 712 500、2 970 000、1 856 250、1 620 000、1 540 000、1 485 000、1 462 500、1 190 000、1 080 000、1 065 000、928 125、855 000、835 000、742 500、650 000、400 000、337 500、270 000、251 750。
- 461 101 250 Hz 换成码率是 4 611 012.5 kHz，不是整数，表里记 4 611 012。这是 10 位、像素时钟 368 881 kHz 的字符率；`RkgDispCalcWirePhyRateKhz` 对 10 位按"像素时钟 × 25 ÷ 2"向下取整，给出的正是 4 611 012，按码率查表能命中。
- 像素时钟上限 600 MHz（码率 6 000 000 kHz），覆盖 HDMI 2.0 的 4K60（5 940 000 kHz）与 10 位色深的 371.25 MHz、461.1 MHz 档。
- 两档高码率的 12 个字段（EDK2 与 Linux 主线同值）：

| 码率（kHz） | `mdiv` | `mdiv_afc` | `pdiv` | `refdiv` | `sdiv` | `sdm_en` | `sdm_deno` | `sdm_num_sign` | `sdm_num` | `sdc_n` | `sdc_num` | `sdc_deno` |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 5 940 000 | 124 | 124 | 1 | 1 | 0 | 1 | 62 | 1 | 16 | 5 | 0 | 1 |
| 3 712 500 | 155 | 155 | 1 | 1 | 1 | 1 | 62 | 1 | 16 | 5 | 0 | 1 |

- 码率高于 6 000 000 kHz（字符率高于 600 MHz）属 HDMI 2.1 FRL 的速率，本项目不实施，表与算式都不给出参数。
- `sdm_en` = 0 的四档（1 620 000、1 080 000、400 000、270 000）在表里仍带 `sdm_deno`、`sdm_num`、`sdc_*` 的数值，这些值照样写进寄存器，不要清零。
- 与 Linux `rk_hdptx_tmds_ropll_cfg` 的 148 500 000 档逐位一致；Linux 按像素时钟记 Hz，EDK2 按码率记 kHz。
- 1080p60（像素时钟 148.5 MHz）一档的 12 个字段如下。第一个口的固件就按这一档设 PHY0：开机快照读到的 12 个锁相环寄存器与按这一档写出的值逐项相同。

| 码率（kHz） | `mdiv` | `mdiv_afc` | `pdiv` | `refdiv` | `sdiv` | `sdm_en` | `sdm_deno` | `sdm_num_sign` | `sdm_num` | `sdc_n` | `sdc_num` | `sdc_deno` |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 485 000 | 123 | 123 | 1 | 1 | 3 | 1 | 4 | 0 | 3 | 5 | 5 | 16 |

表外的码率用 EDK2 的 `HdptxPhyClkPllCalc` 计算 `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:971-1056]`，小数部分取上限内离目标最近的分数（`driver/ratapprox.h` 的 `RkgRatApprox`，见下面第五条）。与 EDK2 只差找后分频的方向（见下面第三条）：

- 参考时钟 24 MHz；VCO 2.0～4.0 GHz；`mdiv` 20～255；SDC 通路 264 000～750 000 kHz、按参考时钟步进；分子与分母上限分别是 7 位与 8 位。
- 后分频（`sdiv` 字段 + 1）只取 1 与 2～16 的偶数。
- 查找方向按字符率分两侧：不低于 74.25 MHz（码率不低于 742 500 kHz）时从 16 往下找，取第一个可用的，即 VCO 最高的一档；低于 74.25 MHz 时从 1 往上找，VCO 靠近 2 GHz。EDK2 两侧都从 1 往上找；本驱动的取法与 Linux 驱动对同一码率的取值相同 `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1233-1313]`，开发板上验证过的模式都按它取参数。例：88.75 MHz 取 8（VCO 3.55 GHz），74.25～80 MHz 之间的表外码率取 10，32.5 MHz 取 14（VCO 2.275 GHz）。
- 开发板曾记录：325 000 kHz（1024×768@30）取 14（`mdiv` 95、`sdiv` 13）时，锁相环相之后 HDPTX GRF 的 `STATUS` 是 `0x04`（`PHY_CLK_RDY` 1、`PLL_LOCK_DONE` 0），lane 相等 `PHY_RDY | PLL_LOCK_DONE` 超时；那次的 PHY 写入序列里 CMN 固定块最后 17 笔的偏移少了 `0x100`（现已改正，见 [design.md](design.md)）。Linux 对同一码率同样取 14，后分频与写后分频的两处寄存器（`0x168`、`0x218`）与 Linux 一致。驱动按 Linux 取值；14 与 10 两档能否锁上由开发板判定，锁不上时把这两档排除并在此写明开发板读数。
- 小数部分的分数逼近不用 EDK2 的 `RationalBestApproximation`：它与 Linux `lib/math/rational.c`（GPL-2.0）逐字同源，而且上一收敛值是 0/1 时除以 0，在内核里是蓝屏。本驱动按 Stern–Brocot 树有界下降另写，分子上限 127、分母上限 255，取离目标最近的分数，一样近时取分母小的；在 25 MHz～6 GHz 的每个整 kHz 码率上，算出的参数与改写前的实现逐项相同。码率的小数部分只差几十 kHz 时（例如 479.99 MHz：`24000 × 100 − 2 399 950 = 50`，SDM 要逼近 50/19 500）给出 SDM 1/255、VCO 2 399 924 kHz，偏差约 11 ppm。
- 算式对同一码率给出的值与表项不一定相同：1 485 000 kHz 计算得到 `mdiv` 124 与小数 1/4，表里是 123 与小数 3/4（`sdm_deno` 4、`sdm_num` 3）。因此先查表、查不到才计算。
- 算术结果是像素时钟不小于 25 MHz 才能计算得到：再低就没有 `sdiv` 能把 VCO 抬到 2 GHz。
- 计算档的期望值（单测基准，按 Linux 原文的算法另行复算）：

| 模式 | 像素时钟 | 码率（kHz） | 结果 |
|---|---|---|---|
| 2560×1440@60 | 241.7 MHz | 2 417 000 | `mdiv` 101、`sdiv` 1、`sdm_en` 1、`sdm_deno` 39、`sdm_num_sign` 1、`sdm_num` 14、`sdc_n` 5、`sdc_num` 3、`sdc_deno` 13 |
| 1600×1200@30 | 81 MHz | 810 000 | `mdiv` 135、`sdiv` 7、`sdm_en` 0；整数倍 VCO 3.24 GHz |
| 表外档 | 88.75 MHz | 887 500 | `mdiv` 148、`sdiv` 7、`sdm_en` 1、`sdm_deno` 57、`sdm_num_sign` 1、`sdm_num` 4、`sdc_n` 5、`sdc_num` 4、`sdc_deno` 19（VCO 3.55 GHz） |
| 表外档 | 79 MHz | 790 000 | `mdiv` 165、`sdiv` 9、`sdm_en` 1、`sdm_deno` 63、`sdm_num_sign` 1、`sdm_num` 20、`sdc_n` 5、`sdc_num` 1、`sdc_deno` 7（VCO 3.95 GHz） |
| 1024×768@30 | 32.5 MHz | 325 000 | `mdiv` 95、`sdiv` 13、`sdm_en` 1、`sdm_deno` 18、`sdm_num_sign` 1、`sdm_num` 5、`sdc_n` 5、`sdc_num` 1、`sdc_deno` 12（VCO 2.275 GHz） |
| 2560×1440@120 | 497.76 MHz | 4 977 600 | `mdiv` 104、`sdiv` 0、`sdm_en` 1、`sdm_deno` 35、`sdm_num_sign` 1、`sdm_num` 12、`sdc_n` 5、`sdc_num` 4、`sdc_deno` 7（VCO 2.4888 GHz） |
| 上限档 | 600 MHz | 6 000 000 | `mdiv` 125、`sdiv` 0、`sdm_en` 0；整数倍 VCO 3 GHz，`sdm_deno`、`sdm_num_sign`、`sdm_num`、`sdc_*` 都是 0 |

- 像素时钟为 0、超过 600 MHz、或无法计算时返回 0，调用方一笔都不写。
- 像素时钟上限的来源与 EDID 侧同一个数，见 [TMDS 码率与档位上限](../../../external/vop2-hdmi/README.md#TMDS%20码率与档位上限)。

## 4:2:0 的半速字符率

- YCbCr 4:2:0 每两个像素共用一组色度，字符率是同位深 RGB 的一半：8 位 = 像素时钟 ÷ 2、10 位 = 像素时钟 × 1.25 ÷ 2。
  PHY 的码率（kHz）= 字符率 × 10，所以 8 位 = 像素时钟 × 5、10 位 = 像素时钟 × 6.25。
- 1080p60（像素时钟 148 500 kHz）的 4:2:0 8 位是 74 250 kHz 字符率、742 500 kHz 码率；10 位是 92 812.5 kHz
  字符率、928 125 kHz 码率。4K60 的 4:2:0 8 位是 297 MHz 字符率、2 970 000 kHz 码率。
- 这三个码率都是表项，不需要改表，也不需要算式兜底：742 500（`mdiv` 124、`sdiv` 7）、928 125（`mdiv` 155、
  `sdiv` 7）、2 970 000（`mdiv` 124、`sdiv` 1）。见 [HDMI PHY 与锁相环 › platform.md](platform.md#锁相环参数)。
- 10 位 4:2:0 的 `bpc` 按 10 传：`0x218` 的 `PLL_PCG_CLK_SEL [3:1]` = 1，与厂商 glue 的
  `phy_cfg.bpc = color_depth` 一致 `[参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2702-2706]`。
- lane 的时钟比按半速码率判：1080p60 与 4K60 的 4:2:0 8 位都低于 3 400 000 kHz，走 1/10 档；4K60 10 位
  （3 712 500 kHz）走 1/40 档，与扰码门槛同一个数。
- 厂商 glue 在 4:2:0 时把 `tmdsclk` 除以 2 再交给 PHY `[参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2661-2663、:2694-2706]`；
  PHY 驱动用这个字符率查 TMDS 表（`rk_hdptx_tmds_ropll_cmn_config`，`:1390-1459`）
  `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1390-1459]`。
- 本项目由 `RkgDispCalcWireY420PhyRateKhz` 给出半速码率（先乘后除，10 位取到 928 125 这个表项），点亮与换模式
  共用同一条 PHY 序列。跨进或跨出 4:2:0 按换模式整次重做，同一条序列按新码率走锁相环相与 lane 相。

## 依据来源

- EDK2：`PhyRockchipSamsungHdptxHdmi.c` 的 `HdptxRopllCmnConfig`、`HdptxRopllTmdsModeConfig`、`HdptxPrePowerUp`、`HdptxPostEnablePll`、`HdptxPostEnableLane`，以及 `DwHdmiQpLib.c` 的 `DwHdmiQpSetup`。
- Linux：`drivers/phy/rockchip/phy-rockchip-samsung-hdptx.c` 的 `pre_power_up`、`tmds_ropll_cmn_config`、`post_enable_pll`、`tmds_ropll_mode_config`、`post_enable_lane`，同序同值。
