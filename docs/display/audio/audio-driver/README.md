---
id: DSP-AUD-DRV
title: HDMI 音频驱动
paths:
  - acpi/gpu0-ssdt.asl
  - tools/build-ssdt.ps1
---
# HDMI 音频驱动

社区音频驱动的接入：`SPDIF_TX2`（DP0）、I2S5、I2S6 的 ACPI 节点与 MCLK，社区驱动的使用方式，`csaudiork3x` 与 `rk3xi2sbus` 的补丁及其回馈上游（补丁在上游仓库的分支上，PR 由维护者提交）。本项目不新写音频驱动。

- 文档状态：现状。

## 职责

- 负责：测试 ACPI 表中三个输出音频节点的内容：资源、`_DSD`、`_DEP`、`_STA`，以及 `_INI` 中设置 MCLK 的 CRU 写入。两个 HDMI 口的节点是 `\_SB.I2H0`、`\_SB.I2H1`（I2S5/I2S6，12.288 MHz），节点内容见 [design.md › ACPI 节点的放置](../design.md#ACPI%20节点的放置)；USB-C 口 DP0 的节点是 `\_SB.I2D0`（`SPDIF_TX2`，24.576 MHz、DMA1 req 6），除三个选择器还要打开时钟门、放开复位，并按电源域决定是否出现，见 [ACPI 表 › DP 音频的 SPDIF 节点](../../../install/acpi/README.md#DP%20音频的%20SPDIF%20节点)。
- 负责：社区驱动的版本与使用方式：以上游 `v0.2` 预编译包的 `rk3xi2sbus`、`csaudiork3x`、`pl330dma` 为基础；开发板上的 `rk3xi2sbus`、`csaudiork3x` 是补丁版。
- 负责：`rk3xi2sbus` 与 `csaudiork3x` 的补丁：读取 `rockchip,hdmi-port`，经回调对象取得 ELD 与连接状态，报告插孔状态、`KSPROPERTY_JACK_SINK_INFO`、`KSPROPERTY_JACK_CONTAINERID`，发出插孔变化事件。补丁在上游仓库的分支上，向上游提交的 PR 由维护者负责。
- 负责：第三个口（`rockchip,hdmi-port` = 2，USB-C 的 DP0）用同一套补丁：接受该取值，`KSPROPERTY_JACK_SINK_INFO` 的 `ConnType` 按 ELD 字节 5 的 bit3:2 报告 HDMI 或 DisplayPort，没有 ELD 时按 ACPI 的 `rockchip,hdmi-port` = 2 报告 DisplayPort。见 [testing.md](testing.md)。
- 负责：提交上游固件的 I2S5、I2S6 节点与 MCLK 设置。
- 不负责：测试 ACPI 表的构建、安装与回退，归 [ACPI 表](../../../install/acpi/README.md)（`INS-ACPI`）。
- 不负责：HDMI 控制器的音频寄存器，归 [音频包与时钟再生](../packets/README.md)（`DSP-AUD-PKT`）；ELD 与通知，归 [ELD 与插拔通知](../eld/README.md)（`DSP-AUD-ELD`）。

## 复用什么、新写什么

| 内容 | 来源 | 说明 |
|---|---|---|
| 音频流、I2S、DMA、HDMI 播放端点 | 上游 `v0.2` 预编译包为基础；`rk3xi2sbus`、`csaudiork3x` 在开发板上装补丁版，`pl330dma` 不改 | 开发板上已安装。行为见 [Rockchip Windows 社区驱动与固件 ACPI › csaudiork3x 的行为](../../../external/rockchip-windows-drivers/README.md#csaudiork3x%20的行为) |
| I2S 节点的写法 | 按固件 I2S0 节点 | 差别：DMA 用 `DMA2`；仅有发送；CRU 寄存器不同；`_INI` 直接写选择器与小数分频 |
| 测试 ACPI 表的三个节点 | 已写入 `acpi/gpu0-ssdt.asl`，与 `\_SB.GPU0` 同表 | 节点名 `\_SB.I2H0`、`\_SB.I2H1`（I2S5/I2S6）、`\_SB.I2D0`（`SPDIF_TX2`）；逐项取值与 `_INI` 的 CRU 写入见 [ACPI 表 › HDMI 音频的两个 I2S 节点](../../../install/acpi/README.md#HDMI%20音频的两个%20I2S%20节点) 与 [ACPI 表 › DP 音频的 SPDIF 节点](../../../install/acpi/README.md#DP%20音频的%20SPDIF%20节点) |
| `rk3xi2sbus` 的补丁 | 新写，约 10 行 | `_DSD` 增加 `rockchip,hdmi-port`；`RK_TPLG` 末尾增加字段 |
| `csaudiork3x` 的补丁 | 新写，约 250 行 | 回调对象、插孔状态、显示器信息、容器 ID、插孔事件 |
| 第三个口的上述两处补丁 | 新写，改在已有补丁里 | 接受 `rockchip,hdmi-port` = 2（DP0），按寄存器特征自动识别 `SPDIF_TX2` 与 I2S 控制器；`ConnType` 按 ELD 字节 5 的 bit3:2 取 DisplayPort，没有 ELD 时按 ACPI 的 `rockchip,hdmi-port` 取，2 报 DisplayPort、0 与 1 报 HDMI，与显示驱动是否应答无关；`KSJACK_DESCRIPTION` 的位置字段仍为 `eGeoLocHDMI`，SDK 的 `EPcxGeoLocation` 没有 DisplayPort 一项 |
| 上游固件的改动 | 新写，约 150 行 | `I2s.asl` 两个节点与 PCD、`RK3588SetupAudio` 的选择器、ROCK 5T 打开 PCD |

## 安装与分发

- 开发板实测：测试 ACPI 表带两个 I2S 节点时，三个 `RKCP3003` 与三个 `CSAUDIO` 都是 OK。装补丁版 `rk3xi2sbus`、`csaudiork3x` 后，第二个口的播放端点按显示器命名为 `PX27U Wave (Rockchip HDMI)`。记录见 [testing.md](testing.md)。
- `csaudiork3x` 的许可条件未声明，本项目的驱动包不重新分发它的二进制，用户从上游发布页安装 `RkDrvPkg_ARM64_Release_v0.2_testsigned.zip`。该包以 `WDKTestCert runneradmin` 测试签名，安装时须临时信任该证书。
- 补丁在上游仓库的分支上，不进本仓库；向上游提交的 PR 由维护者负责。补丁版本随上游合并与发布分发。

## 判据

开发板判据：

1. 设备管理器出现两个 "Rockchip I2S Bus" 与两个 HDMI 音频端点，`\_SB.GPU0` 仍在。
2. 两个口各播放 48 kHz 立体声测试音，用 Linkr 采集或显示器扬声器确认，音调正确、无断续。
3. 换模式、热插拔与重启 GPU 设备之后，声音恢复。
4. 全程没有超时恢复与整机复位。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[音频包与时钟再生](../packets/README.md)（`DSP-AUD-PKT`）、[ELD 与插拔通知](../eld/README.md)（`DSP-AUD-ELD`）
所属中模块依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [testing.md](testing.md)：社区驱动补丁的编译与签名、插孔属性与变化事件的行为、开发板验证的现状。
