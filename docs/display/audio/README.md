---
id: DSP-AUD
title: HDMI 音频
paths: []
---
# HDMI 音频

接电视或带扬声器的显示器时，系统的声音经 HDMI 输出。两个 HDMI 口各有一个音频端点。

- 文档状态：现状。

## 职责

- 负责：两个 HDMI 口的音频输出，包括 HDMI 控制器的音频包与音频时钟再生、ELD 与插拔通知、社区音频驱动的接入（ACPI 节点、驱动的使用方式与补丁）。
- 不负责：音频流本身（WaveRT 缓冲、I2S 格式、DMA 传输），归社区驱动 `csaudiork3x`、`rk3xi2sbus`、`pl330dma`，见 [Rockchip Windows 社区驱动与固件 ACPI](../../external/rockchip-windows-drivers/README.md)（`EXT-RWD`）。
- 不负责：HDMI 链路的点亮、换模式、扰码与热插拔检测，归 [HDMI 输出通路](../hdmi/README.md)（`DSP-HDMI`）。
- 不负责：EDID 的读取与缓存，归 [EDID 读取与解析](../monitors/edid/README.md)（`DSP-MON-EDID`）。本模块读取缓存里的原始字节。
- 不负责：板载 3.5 mm 模拟音频与 USB-C DisplayPort 的音频。

## 结论

- 社区驱动 `csaudiork3x` 在 I2S 节点的 `rockchip,tplg` 为 `"hdmi"` 时报告一个 HDMI 播放端点，格式为 48 kHz、16 位、2 声道。本项目以上游 `v0.2` 预编译包为基础，不新写音频驱动。开发板上装的是打过补丁的 `rk3xi2sbus`、`csaudiork3x`，补丁不进本仓库。开发板实测：上游 `v0.2` 的这组驱动经 I2S0 使 3.5 mm 耳机出声。
- 社区方案缺三部分，由本项目补齐：
  1. 固件没有 HDMI 用的 I2S5、I2S6 节点。本项目的测试 ACPI 表 `acpi/gpu0-ssdt.asl` 带 `\_SB.I2H0`、`\_SB.I2H1` 两个节点。开发板实测：带这两个节点时，三个 `RKCP3003` 与三个 `CSAUDIO` 都是 OK。上游固件尚无这两个节点。
  2. 没有驱动配置 HDMI 控制器的音频寄存器。由 GPU 内核驱动在每次链路设置之后按固定格式配置。
  3. 插孔状态与显示器信息没有来源。由 GPU 内核驱动从 EDID 构造 ELD，经命名回调对象交给打过补丁的 `csaudiork3x`；补丁提交上游。
- 第 1、2 项即可使 HDMI 出声，不依赖第 3 项。

| 口 | HDMI 控制器 | I2S 控制器 | DMA | 音频端点 |
|---|---|---|---|---|
| 第一个口（丝印 HDMI 1） | hdmi0 | I2S5_8CH | DMA2，请求号 2 | 一个 `csaudiork3x` 实例 |
| 第二个口（丝印 HDMI 2） | hdmi1 | I2S6_8CH | DMA2，请求号 4 | 一个 `csaudiork3x` 实例 |

- 两个口都由 GPU 内核驱动在链路设置之后配置音频包。第一个口在 `FirstPortModeset` 为 0 时归固件管，GPU 内核驱动一个音频寄存器都不访问，该口没有本驱动配置的 HDMI 音频；开关为 1 时换模式之后与整组写回之后配置；不换模式的提交（沿用固件时序、只做第 6 步、时序与窗口都没变）之后，音频包没打开或字符率变了时也配置；读写经 hdmi0 的访问白名单。
- 寄存器、时钟与取值见 [platform.md](platform.md)；方案比较、驱动间接口与 ACPI 节点见 [design.md](design.md)。

## 下级模块怎样配合

| 下级模块 | 所在驱动 | 做什么 |
|---|---|---|
| 音频包与时钟再生 | GPU 内核驱动 | 链路设置之后打开音频包：输入接口、N、通道状态、音频信息帧 |
| ELD 与插拔通知 | GPU 内核驱动 | 由缓存的 EDID 构造 ELD；接上、拔掉、换模式与设备启停时经回调对象通知音频驱动 |
| HDMI 音频驱动 | 社区驱动与测试 ACPI 表 | I2S5、I2S6 的 ACPI 节点与 MCLK；社区驱动的使用方式；`csaudiork3x` 与 `rk3xi2sbus` 的补丁 |

- 音频包与时钟再生先于 ELD 完成：前者决定是否打开音频包，结果写进通知消息的 `Flags` bit2。
- 两个 GPU 内核驱动的下级模块共用"显示器是否声明支持音频"的判定，判据是 EDID 的 CTA 扩展块头中的基本音频位；实现在 `driver/dispout_eld.h` 的 `RkgDispEldCtaAudio`。

## 下级模块

<!-- docs-tree:begin -->
- [音频包与时钟再生](packets/README.md)（`DSP-AUD-PKT`）：HDMI 控制器的音频输入接口、音频时钟再生的 N 与 CTS、音频信息帧与通道状态；换模式与热插拔后重配。
- [ELD 与插拔通知](eld/README.md)（`DSP-AUD-ELD`）：由 EDID 的 CTA 音频数据块生成 ELD，经命名回调对象交给 HDMI 音频驱动；插拔与换模式时通知它。
- [HDMI 音频驱动](audio-driver/README.md)（`DSP-AUD-DRV`）：社区音频驱动的接入：测试 ACPI 表的 I2S5、I2S6 节点与 MCLK，社区驱动的补丁（插孔状态、ELD、按口区分），回馈上游；每个 HDMI 口报一个音频端点。
<!-- docs-tree:end -->

## 本目录的文件

- [design.md](design.md)：方案比较与选择、驱动间接口、ACPI 节点的放置、GPU 内核驱动的接入点、风险。
- [platform.md](platform.md)：I2S 控制器、DMA、时钟、HDMI 控制器的音频寄存器与取值。
