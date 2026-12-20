# 输出位深与抖动的硬件事实

本模块用到的事实：TMDS 码率与位深的关系、码率的单位、源端与显示器的上限，以及接线落到寄存器的四处（PHY 码率、`0x218` 分频、GRF 位深字段、`DSP_CTRL` 抖动位）。寄存器细节见 [HDMI PHY 与锁相环](../../hdmi/phy-pll/platform.md) 与 [HDMI 控制器](../../hdmi/controller/platform.md) 的 platform 页。

## 码率与位深的换算

- 8 位时 TMDS 码率 = 像素时钟 × 10，10 位时 = 像素时钟 × 1.25 × 10 = 像素时钟 × 12.5。本项目码率口径是“像素时钟 kHz × 10”：1080p60 的 8 位码率 1 485 000、10 位码率 1 856 250；2560×1440@60（241.7 MHz）的 10 位码率 3 021 250。
- 显示器的最大 TMDS 时钟按 EDID 的 HDMI VSDB 字节 7 × 5 MHz 声明，换成码率口径再乘 10（330 MHz = 3 300 000）。

## 上限

- 源端：PHY 的 TMDS 字符率上限 600 MHz（码率口径 6 000 000）。10 位字符率超过 340 MHz 时与 8 位一样走扰码（链路计划判）。
- 显示器：取 EDID 解析给出的链路上限 `LinkMaxKhz`（HDMI 1.4 VSDB 与论坛块的最大 TMDS 字符率合成），没有时按 340 MHz，与厂商驱动对 `max_tmds_clock` 为 0 的处理相同 `[参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2442-2444]`。
- 开发板实测：第二个口的 Pixio 声明 `DC_30BIT` 与最大 TMDS 330 MHz；第一个口的 Linkr 没有深色位。原始字节在 `test/hosttest_disp.c` 的 `kEdidPixio` 与 `kEdidLinkr`。

## 寄存器落点

| 位置 | 8 位 | 10 位 | 依据 |
|---|---|---|---|
| PHY 锁相环 | 码率 = 像素时钟 × 10，按码率查表或算式 | 码率 = 像素时钟 × 12.5，同一张表与算式（表不分位深） | [HDMI PHY 与锁相环](../../hdmi/phy-pll/platform.md) |
| PHY `0x218` 的 `[3:1]` | 写 0 | 写 1，与 `[7:4]` 的 sdiv 合成同一次读改写（掩码 `[7:1]`） | `[网页: 主线 `phy-rockchip-samsung-hdptx.c` 的 `CLK_SEL = (bpc − 8) >> 1`]` |
| VO GRF 的 `CON3`/`CON6` `[7:4]` | 写 0（颜色格式那笔原样） | 补一笔 `(0xF0 << 16) \| (6 << 4)`，只改本口 `[7:4]` | `[网页: 主线 `dw_hdmi_qp-rockchip.c` 的 `RK3588_10BPC` 为 `0x6`]` |
| VOP2 `DSP_CTRL` `[20:16]` | 表开着时写 bit16（预降位抖动），其余清 0 | 全 0 | `[网页: 厂商内核 `rockchip_drm_vop2.c` 的 `vop2_dither_setup`，见 design.md 的“8 位线路的抖动”]` |

- 开关为 0 或策略判 8 位时，前三处都与没有这个开关时逐项相同：`0x218` 的合并写落值与 EDK2 的两笔相同（见上表），GRF 不补那一笔，锁相环码率就是像素时钟 × 10。抖动位按“8 位线路且查找表开着”独立判定，与开关无关。
- `DSP_CTRL` 的抖动位读改写只动 `[20:16]`（bit16 预降位、bit17 降位、`[19:18]` 算法、bit20 模式），点亮序列本来就清 bit16/17；判定为“开”时 bit16 = 1，其余三种组合全 0。

## 复制模式

复制模式下两个口各自点亮，位深按每个口自己的 EDID 与模式分别定，可以一个口 10 位、另一个口 8 位。策略没有复制模式的输入，结论与扩展模式相同。

## 诊断

`gpudiag disp` 的颜色行（`color:`）包含每口的位深诊断，数据取 0xE04 DISP_LINK 出参尾部的 `DeepPack[2]`（偏移 256）与 `DeepTmdsKhz[2]`（偏移 264），下标是端口号；位段的常量是共享头的 `RKGPU_DISP_LINK_DEEP_*`。查询时驱动现场只读 VO1 GRF、PHY 与 VOP2 三处：

| 格 | 内容 |
|---|---|
| `DeepPack[0]`（端口 0）、`DeepPack[1]`（端口 1） | `[7:0]` VO1 GRF 颜色字段 `[7:0]` 读回（`[7:4]` 位深：0 = 8 位、6 = 10 位）；`[15:8]` PHY `0x218` 的 `[7:0]` 读回（`[7:4]` sdiv、`[3:1]` 位深分频）；`[20:16]` `DSP_CTRL` 的抖动位；`[24]` 线路 10 位标志；`[31]` = 1 三处都读到 |
| `DeepTmdsKhz[0]`（端口 0）、`DeepTmdsKhz[1]`（端口 1） | 这一口的 PHY 码率 kHz，按 GRF 读回的位深折算（8 位 = 像素时钟 × 10、10 位 = × 12.5）；没读到或像素时钟为 0 时 `0xFFFFFFFF` |

颜色行的 0xE01 部分（结果码、装表状态、`DSP_CTRL` bit28/bit22、`LUT_PORT_SEL`）见 [Gamma 查找表](../gamma-lut/reference.md) 的“诊断”一节。`UpdateMonitorLinkInfo` 的 `DitheringSupport` 按实际做了的上报：RGB 编码上报 8 bpc 一档（设模式时 RGB 8 位线路开预降位抖动，与查找表开关无关），YCbCr 上报 0。
