---
id: HRX-CAP-AUD
title: 输入音频
paths:
  - hdmirx/hrx_audio.c
  - hdmirx/hrx_calc_aud.h
  - hdmirx/hrx_audio_if.h
  - common/ratapprox.h
  - hdmirxaud/aud.h
  - hdmirxaud/aud_driver.c
  - hdmirxaud/aud_calc.h
  - hdmirxaud/aud_circuit.c
  - hdmirxaud/aud_i2s.c
  - hdmirxaud/aud_log.c
  - hdmirx/hrx_log.c
  - hdmirxaud/aud_stream.c
  - hdmirxaud/rk3588hdmirxaud.vcxproj
  - test/hrx/test_audio.c
  - acpi/gpu0-ssdt.asl
---
# 输入音频

本模块把 HDMI 输入中的声音报告为 Windows 的录音设备：采集驱动设置接收控制器的音频输出与音频时钟，输入音频驱动以从模式经 I2S7 接收，经 DMAC2 搬进循环缓冲，报告一个录音端点。

## 职责

- 负责：接收控制器一侧的音频（采样率的计算、音频 FIFO、`CLK_HDMIRX_AUD` 的设定与微调、I2S 输出的打开与关闭）；两个驱动之间的命名回调接口；`HRXA` 节点；输入音频驱动（I2S7 的时钟、复位与从模式接收、DMA、录音端点、格式与采样率变化）；`pl330dma` 的补丁。
- 不负责：信号锁定与信号描述，归[HDMI 接收控制器](../controller/README.md)（`HRX-CAP-CTRL`）；EDID 中音频数据块的内容也由它生成，本模块规定声明的格式。
- 不负责：HDMI 输出的声音，归[HDMI 音频](../../../display/audio/README.md)（`DSP-AUD`）。两者共用 DMAC2 与它的驱动 `pl330dma`，不共用音频驱动，见 [design.md](design.md#与%20HDMI%20输出音频的关系)。
- 不负责：OBS 的音视频配对。录音端点由系统枚举，OBS 中由用户选择该录音设备。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 接收控制器的音频输出 | `HRX-CAP-AUD-SRC` | 采样率、FIFO、音频时钟与微调；在采集驱动内 | `hdmirx/hrx_audio.c`、`hdmirx/hrx_calc_aud.h` |
| 驱动间接口 | `HRX-CAP-AUD-IF` | 命名回调对象 `\Callback\RkHdmiRxAudio` 的消息与时序 | `hdmirx/hrx_audio_if.h`（两个驱动共用） |
| I2S7 接收 | `HRX-CAP-AUD-I2S` | `HRXA` 节点、I2S7 的时钟与复位、从模式接收、DMA 通道 | `hdmirxaud/aud_i2s.c` |
| 录音端点 | `HRX-CAP-AUD-EP` | 录音端点、格式表、采样率变化与无信号时的静音 | `hdmirxaud/aud_circuit.c`、`aud_stream.c`、`aud_calc.h` |

## 代码位置

下表是本模块的代码。

| 文件 | 内容 |
|---|---|
| `hdmirx/hrx_audio.c` | 接收控制器一侧的音频设置与时钟微调 |
| `hdmirx/hrx_audio_if.h` | 回调消息的结构（两个驱动共用） |
| `hdmirxaud/aud.h` | 输入音频驱动的设备上下文、流上下文、资源常量与各文件的接口 |
| `hdmirxaud/aud_driver.c` | 入口、设备分派、资源与 `_DSD` 解析、驱动间回调的登记与状态接收 |
| `hdmirxaud/aud_calc.h` | 包长度、静音时钟周期与 DMA 环几何的纯函数（主机单测直接包含） |
| `hdmirxaud/aud_circuit.c` | 录音电路（主机与桥两个引脚、格式表、插孔） |
| `hdmirxaud/aud_i2s.c` | I2S7 的时钟、复位与从模式接收，DMAC2 的循环传输 |
| `hdmirxaud/aud_log.c` | 日志（内存环 + 工作项落盘，照 `hdmirx/hrx_log.c` 另写的精简版） |
| `hdmirxaud/aud_stream.c` | ACX 实时流、包完成通知、采样率变化与静音时钟 |
| `hdmirxaud/rk3588hdmirxaud.vcxproj`、`.inf`、`.rc` | 工程（KMDF + ACX）、安装 INF（录音端点的三个接口）与版本资源 |
| `test/hrx/test_audio.c` | 主机单测里本模块的各组（`audio fs`、`audio pll`、`audio plan`、`audio tune`、`audio msg`、`audio ep`、`audio ep packets`、`audio prepare`、`audio dsd`、`audio level`、`audio format list`、`audio cleanup`），各组的输入写在文件头；骨架 `test/hosttest_hrx.c`、共用头 `test/hrx/hosttest_hrx.h` 与 `test/run-hrx.ps1` 与另外三个采集模块共用，登记在 [Windows 采集接口](../avstream/README.md) 的代码位置表 |
| `acpi/gpu0-ssdt.asl` | `Device (HRXA)` |
| 社区仓库 `drivers/dma/pl330dma/threads.c` | 通道分配的补丁，以上游 PR 提交 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[ACPI 表](../../../install/acpi/README.md)（`INS-ACPI`）
被依赖：无
<!-- docs-tree:deps:end -->

- 依赖接收控制器已锁定并处于 HDMI 模式；依赖社区驱动 `pl330dma` 提供 DMAC2 的通道。

## 本目录的文件

- [design.md](design.md)：通路、EDID 中的音频声明、接收控制器一侧的设置与微调、回调接口、`HRXA` 节点、输入音频驱动的结构、采样率变化、与 HDMI 输出音频的关系、设计选择。
- [platform.md](platform.md)：接收控制器的音频寄存器、I2S7、DMAC2、社区音频驱动的限制、录音端点的系统规则，逐条标出处。
- [reference.md](reference.md)：`AUDIO` 属性与 `hrxdiag audio` 的出参、采集驱动与输入音频驱动的日志行、调试开关 `RxSelfTest`。
- [testing.md](testing.md)：单测组、构建与 INF 核对、开发板判据。
