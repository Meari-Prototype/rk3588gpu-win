# DP 音频的测试

- 文档号：`DPA-OUT-AUD`。

本文件写本模块的判据汇总。单测的覆盖写在 [README.md](README.md) 的"代码位置"表（`test/hosttest_dp.c` 的 `DPA-OUT-AUD` 组）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-18 | 30.26.1217.1818，连接器驱动 0.22.19.28 | 不通过（开发板实测，Pixio 经 USB-C 转 HDMI 线）：CRU I2S4 时钟（12.288 MHz、`GATE_CON56=0x0`）、GPU 侧 `disp.dp: audio on: i2s 2ch 16bit, aud_config1 0x12001202` 与 `disp.audio: port 2 status sent: flags 0x7, eld 36 byte(s), container_valid 1` 均就绪，但向 `\_SB.I2D0`（`数字输出 (4- Rockchip I2S Audio (WDM))`，`vol=0.84, mute=False`）播放 48 kHz 16-bit 立体声测试曲时完全无声。已定位两条根因线索：① 板上实装 `csaudiork3x.sys` / `rk3xi2sbus.sys` 仍为 2026-11-08 旧版（未含 DP 音频的补丁，未读 ELD / 未报 `ConnType=DisplayPort`）；② `driver/dispout_dp.c` 的 `RkgDpAudioEnable` 在写 `DPTX_AUD_CONFIG1` 前未按上游 `dw-dp.c` 要求同时打开 `spdif_clk` 与 `i2s_clk`、写后等 20～40 us 再关 `spdif_clk`（切换接口时钟序列缺失） |
| 2026-12-19 | 30.26.1219.1616，连接器驱动 0.22.19.28，补丁版 `csaudiork3x` (`dp-audio @ 224dc39`) | 通过（开发板实测，Pixio 经 USB-C 转 HDMI 线；`\_SB.I2D0` 切至 `SPDIF_TX2` `0xFDDB0000` / GSIV 227 / `DMA1` req 6 / 24.576 MHz，DP0 `AUD_CONFIG1` 切 `Spdif=1` 并补全 `GATE_CON56`/`GATE_CON57` 门控与 `AUDIO_SAMPLER_RESET`）：① 内核日志命中 `disp.dp: audio on: spdif 2ch 16bit, aud_config1 0x12001203` 与 `disp.audio: port 2 status sent: flags 0x7 (connected 1, audio 1, pkt_open 1), eld 36 byte(s), container_valid 1`；② 经 `PX27U Wave (Rockchip HDMI)` 完整播放 12 s 桌面音乐（48 kHz 16-bit 立体声），现场听音确认正常无杂音；③ `IAudioClock` 采样率校验：`PX27U Wave` `47496.4 Hz`、`Linkr 1080P60` `47022.8 Hz`、`Headphones` `46796.6 Hz`，旧 I2S 口无回归；④ `PX27U Wave` 放音（`DMA1` req 6，`47568.7 Hz`）与 `HDMI Input` 录音（`DMA2` req 21，`wasrec` `96000/96000` 帧）并发正常无冲突；⑤ 干净冷重启复核，`PX27U Wave (Rockchip HDMI)` 与全部 14 个核心设备开机自动 `OK / CM_PROB_NONE`、`E=0` |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_dp.h`、`gpu-win:driver/dispout_dp.c`、`gpu-win:driver/dispout_dptgt.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-dp.ps1` | `^SELFTEST-DP: PASS$` |

- `code` 取 README"代码位置"表里的驱动文件（不含单测）。测试 ACPI 表里的 `\_SB.I2D0` 节点归本模块，但 `acpi/gpu0-ssdt.asl` 还含其它设备的节点，`tools/build-ssdt.ps1` 是整张测试 ACPI 表的构建脚本，都不写进来；三个驱动文件也装着 DP 控制器、显示目标接入等模块的代码，那些模块改动时本模块的读数同样变旧。
- `unit` 运行 `hosttest_dp`，本模块是其中 `DPA-OUT-AUD` 一组（`AUD_CONFIG1`、音频信息帧、组使能位、三份真实 EDID 的打开条件）；同一程序里别的组失败时这一项同样不通过。
- 本模块目录下没有判据文件，表里没有切片。
