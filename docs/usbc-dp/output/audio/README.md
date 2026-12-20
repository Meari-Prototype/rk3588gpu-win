---
id: DPA-OUT-AUD
title: DP 音频
paths:
  - driver/dispout_dp.h
  - driver/dispout_dp.c
  - driver/dispout_dptgt.c
  - acpi/gpu0-ssdt.asl
  - tools/build-ssdt.ps1
  - test/hosttest_dp.c
  - test/run-dp.ps1
---
# DP 音频

DP0 的 SPDIF 音频输入与音频 SDP；ELD 与插拔交给音频驱动。

- 文档状态：现状。

## 职责

- 负责：DP0 的音频输入配置：固定 SPDIF、2 声道、16 位，写进 `AUD_CONFIG1`（`0x12001203`），并在写前后按上游时钟门控序列切换 `GATE_CON56`/`GATE_CON57`、脉冲 `AUDIO_SAMPLER_RESET` 清采样器 FIFO。
- 负责：三个音频 SDP：音频流 SDP、时间戳 SDP，以及组 0 的音频信息帧（只在竖消隐发）。
- 负责：每次打开视频流之后重写以上寄存器：DP 控制器的软复位会清掉它们。
- 负责：打开音频的条件（EDID 有 CTA 扩展块且声明基本音频）与"音频已打开"的记录，结果交给音频状态消息的 `Flags` bit2。
- 负责：测试 ACPI 表里的 `SPDIF_TX2` 节点 `\_SB.I2D0`（`RKCP3003`、`_UID` 4）：资源、`_DSD`、`_DEP`（依赖 `\_SB.DMA1`）、`_INI` 与 `_STA`。
- 不负责：音频传输控制器、DMA 与播放端点，归社区的 `rk3xi2sbus`、补丁版 `csaudiork3x`（支持 `SPDIF_TX2`）与 `pl330dma`。
- 不负责：`AUD_CONFIG1` 里的 I2S 输入：DPTX0 的 I2S 入口要求 IEC 60958 控制位，本模块统一走 `SPDIF_TX2`。
- 不负责：ELD 的构造、连接类型与音频状态消息的口 2，归 [ELD 与插拔通知](../../../display/audio/eld/README.md)（`DSP-AUD-ELD`）。
- 不负责：线路格式（YCbCr 与位深）与 HDR 的 SDP 组 1、组 2，归 [DP 线路格式与 HDR 信令](../wire-hdr/README.md)（`DPA-OUT-HDR`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_dp.h` | 音频与 SDP 寄存器的偏移与字段；纯函数 `RkgDpCalcAudConfig1`、`RkgDpCalcAudioInfoframeSdp`、`RkgDpCalcSdpEnableBit`；`RKG_DP.AudioOn`（主机单测与驱动共用） |
| `driver/dispout_dp.c` | `RkgDpAudioEnable`、`RkgDpSdpWrite`、`RkgDpSdpDisable`，以及每笔写之后的读回核对；关闭不走单独入口，关输出与下电的控制器软复位清掉音频配置并把 `AudioOn` 清 0 |
| `driver/dispout_dptgt.c` | 打开音频的条件与两处调用点（`RkgDispDpAudioOpen`，换模式的第 6 步与子设备 D0）；目标 2 的音频状态 `Tgt[2].AudioOn` |
| `acpi/gpu0-ssdt.asl`、`tools/build-ssdt.ps1` | 测试 ACPI 表的 `\_SB.I2D0` 节点与它的构建断言 |
| `test/hosttest_dp.c`、`test/run-dp.ps1` | 主机单测（`DPA-OUT-AUD` 组：`AUD_CONFIG1`、音频信息帧、组使能位、三份真实 EDID 的打开条件）与运行脚本 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Type-C 与交替模式](../../typec/README.md)（`DPA-TC`）、[HDMI 输出通路](../../../display/hdmi/README.md)（`DSP-HDMI`）、[显示器管理](../../../display/monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：通路、测试 ACPI 表里 `SPDIF_TX2` 节点（`\_SB.I2D0`）的放置与设计选择。
- [platform.md](platform.md)：`SPDIF_TX2`、DMAC1 与 CRU 的事实，电源域，DMA 通道分配。
- [testing.md](testing.md)：本模块的源码范围与验证判据表。
