---
id: DSP-AUD-PKT
title: 音频包与时钟再生
paths:
  - driver/dispout_audio.h
  - driver/dispout_audio.c
  - driver/dispout_vidpn.c
  - driver/dispout_mode.c
  - driver/dispout_hpd.c
  - driver/dispout_hdmiqp.c
  - driver/dispout_calc.c
---
# 音频包与时钟再生

HDMI 控制器的音频输入接口、音频时钟再生的 N 与 CTS、音频信息帧与通道状态；换模式与热插拔后重配。

- 文档状态：现状。

## 职责

- 负责：GPU 内核驱动每次设置好 HDMI 链路之后，按 2 声道、48 kHz、16 位 PCM 配置该口的 HDMI 控制器：I2S 输入接口、N、通道状态、音频信息帧；打开 ACR、音频采样包、音频元数据包与音频信息帧；打开音频数据通路。N 与 CTS 取 HDMI 规范的推荐表，表外按算式选 N；CTS 为整数时固定写入，没有整数 CTS 时由控制器测量，N 与 CTS 都不超过 20 位。
- 负责：判定是否打开音频包。条件是该口的三路视频时钟与音频时钟都开（`CMU_STATUS` 的 bit1、bit3、bit5、bit7 都为 0），且显示器的 EDID 声明支持基本音频。不满足时不写音频寄存器，写一行日志说明原因与取值。
- 负责：第一个口的访问白名单增加音频寄存器，方向按 Linux 的访问方式；`0x040` 不加入。
- 不负责：链路设置本身与它的时机，归 [HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）。本模块的执行入口由点亮、换模式、写回与热插拔路径在链路设置之后调用。
- 不负责：ELD 与通知音频驱动，归 [ELD 与插拔通知](../eld/README.md)（`DSP-AUD-ELD`）。
- 不负责：I2S 控制器、DMA 与 MCLK，归社区驱动与 [HDMI 音频驱动](../audio-driver/README.md)（`DSP-AUD-DRV`）。

## 复用什么、新写什么

| 内容 | 来源 | 说明 |
|---|---|---|
| 寄存器偏移、位定义、配置顺序 | Linux 主线与厂商内核的 `dw-hdmi-qp.c`，GPL，仅取事实 | 取值见 [platform.md › HDMI 控制器的音频寄存器](../platform.md#HDMI%20控制器的音频寄存器) 与 [配置顺序](../platform.md#配置顺序) |
| N 与 CTS 的推荐表、表外的选取规则、固定写入与控制器测量的选法 | 按 HDMI 规范的取值与公式新写，不复制 GPL 代码 | 取值见 [platform.md › 音频时钟再生](../platform.md#音频时钟再生（N%20与%20CTS）) |
| 通道状态与音频信息帧的寄存器字 | 新写，固定格式下是常量 | 取值见 [platform.md › 通道状态](../platform.md#通道状态) 与 [音频信息帧](../platform.md#音频信息帧)。以后支持多种格式时，信息帧打包可以移植 MIT 许可的 Linux `drivers/video/hdmi.c` |
| 执行入口、接入点、日志 | 新写 | 接入点见 [design.md › GPU 内核驱动的接入点](../design.md#GPU%20内核驱动的接入点) |

## 代码落点

| 文件 | 内容 | 现状 |
|---|---|---|
| `driver/dispout_audio.h` | 纯函数与常量：按字符率与采样率算 N 与 CTS（`RkgDispAudioAcr`，推荐表 `RkgDispAudioSpecAcr`）、核对 I2S 的 MCLK 选择器（`RkgDispAudioMclkCheck`）、通道状态（`RkgDispAudioChannelStatus`）、音频信息帧与三个寄存器字（`RkgDispAudioInfoFrame`、`RkgDispAudioInfoFrameWords`）、打开条件（`RkgDispAudioOpenGate`）、按配置顺序造的写入计划（`RkgDispAudioWritePlan`）、第一个口不换模式的提交结果与写回之后要不要配置（`RkgDispAudioPort0Need`），以及只读记录的寄存器表（`RkgDispAudioRegs`）。不含 `ntddk.h`，进主机单测 | 已实现 |
| `driver/dispout_audio.c` | 执行入口：第二个口第一次点亮时只读记录音频寄存器一次（`RkgDispAudioDumpOnce`）；两个口的点亮、换模式、整组写回与热插拔重连之后按配置顺序写音频寄存器（`RkgDispAudioPort1Apply`，名字沿用第二个口的入口）；第一个口不换模式的提交结果、整组写回与停止设备之后按判定配置或写原因（`RkgDispAudioPort0Ensure`）；第一个口拔插之后清音频包的记录、发状态（`RkgDispAudioPort0Hotplug`） | 已实现（两个口） |
| `driver/dispout_vidpn.c` 的 `RkgDispCommitPort0Mode`、`driver/dispout_mode.c` 的 `RkgDispModePort0AudioEnsure` | 沿用固件时序、`layer only`、`no register written` 三种提交结果之后，按生效模式算字符率，调 `RkgDispAudioPort0Ensure` | 已接入 |
| `driver/dispout_hpd.c` 的 `RkgDispHpdChangePort0` | 第一个口去抖后的稳定态翻转之后调 `RkgDispAudioPort0Hotplug` | 已接入 |
| `driver/dispout_hdmiqp.c` | 控制器配置的时钟守卫之后调用只读记录；第一个口音频寄存器的读写入口（`RkgDispHdmiQpAudioRead`、`RkgDispHdmiQpAudioWrite`、`RkgDispHdmiQpAudioMod`）逐笔过 hdmi0 白名单 | 已接入 |
| `driver/dispout_calc.c` | 第一个口访问白名单增加音频寄存器（方向按 Linux，`0x040` 不加）；快照与写回的 `PKTSCHED_PKT_EN` 掩码加音频包使能位 | 已实现 |
| 两个口的链路设置路径（`driver/dispout_mode.c` 的 `RkgDispModeProgram`、`RkgDispPort1Connect`、`RkgDispPort0SetMode`、`RkgDispModeRestoreBody`） | 链路设置之后调用音频配置入口 `RkgDispAudioPort1Apply`；整组写回之后经 `RkgDispAudioPort0Ensure`（持锁时配置，停止设备时只写原因） | 已接入 |

- 只读记录按 `platform.md` 的音频寄存器表逐项读 12 个偏移，一笔不写，`0x040` 与 `0x82C` 不在清单内；只在第二个口、只在时钟守卫通过之后执行一次，停止设备再启动不重复。日志前缀 `disp.audio:`，每行一个寄存器，读完落盘。
- 配置按 `platform.md` 的"配置顺序"第 2～8 步写 14 笔，第 1 步的 `0x040` 不写，以清 FIFO 代替复位；`0x82C` 只写、不读。打开条件（`CMU_STATUS` 的三路视频时钟与音频时钟、EDID 的 CTA 基本音频）不满足时一笔都不写，只写一行原因与取值。次序与取值见 [platform.md › 本项目的两个口写入](../platform.md#本项目的两个口写入)。
- 写完之后写两行：结论行写字符率、采样率、N、CTS 与写法（固定或测量）、所依据的表项；核对行回读 `0xE40`、`0xE44`，并只读该口 I2S 的三个 MCLK 选择器，判定 MCLK 是否是 12.288 MHz 的链（流的采样率是否是 48 kHz）。格式见同一节。
- 第一个口的音频寄存器读写经 `driver/dispout_hdmiqp.c` 的音频访问入口逐笔过 hdmi0 白名单；被拒的那一笔不访问，整次配置判失败。`FirstPortModeset` 为 0 时一个音频偏移都不访问。
- 第一个口在不换模式的提交之后也要配置：固件不开第一个口的音频包，沿用固件时序、`layer only` 与 `no register written` 三种提交结果都不经换模式那一次配置。音频包没打开或字符率变了才配置，已按这个字符率打开时不写。判序与日志见 [platform.md › 第一个口的执行时机](../platform.md#第一个口的执行时机)。
- 字符率取链路计划的字符率：8 位输出等于像素时钟，10 位输出是像素时钟的 1.25 倍。
- 执行入口在 PASSIVE 调用，调用方持有 `Disp->Lock`，与控制器配置相同。
- 测试见 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：[HDMI 音频驱动](../audio-driver/README.md)（`DSP-AUD-DRV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [testing.md](testing.md)：主机单测与开发板验证的现状。
