---
id: VID-PLAT-DIAG
title: 诊断
paths:
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_video.h
  - driver/escape.c
  - driver/video_hw.c
  - driver/video_av1_hw.c
  - driver/video_venc_hw.c
  - driver/video_calc.h
  - driver/video_av1_calc.h
  - tools/gpudiag.ps1
---
# 诊断

本模块向开发者与测试脚本提供视频单元的诊断入口：按需探测（上电、读寄存器、下电）、`gpudiag video` 命令、驱动日志行，以及计数与 ETW 事件。

- 文档状态：接口、设计、测试判据与开发板验证记录都已写。设计与归属见 [design.md](design.md)，测试判据见 [testing.md](testing.md)。

## 职责

- 负责：Escape `VIDEO_PROBE` 的入参、出参、权限与返回值；`gpudiag video probe` 的打包、循环与解码输出；视频平台各模块日志行的格式。
- 负责：视频状态的只读 Escape（`0xE08`）、视频计数与三个 ETW 事件（`VideoJobFailed`、`VideoEngineReset`、`VideoMmuFault`）——三者的归属、读法、事件逐字段说明与开发板判据见 [design.md](design.md) 与 [testing.md](testing.md)；事件挂在 GPU 内核驱动的 ETW provider（`KMD-DIAG-ETW`）上。
- 不负责：上电、下电的步骤与两项判定，归[电源域与时钟](../power-clock/README.md)（`VID-PLAT-PWR`）。
- 不负责：IOMMU 寄存器的含义与允许读的寄存器，归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)（`VID-MMU-RKMMU`）。
- 不负责：Escape 信封、码表与权限检查的公共机制，归 GPU 内核驱动的[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/README.md)（`KMD-DIAG-DESC`）。

## 按需探测

开发者用 `gpudiag video probe <模式> [次数] [单元号]`（Escape `VIDEO_PROBE`）按需为 vdec0 或 AV1 上电，整个过程在一次 Escape 请求内完成，不在启动设备时自动执行。单元号缺省 0 = vdec0，2 = AV1（解码器与它的 VSI IOMMU；模式 2 对 AV1 可用，它先做 AV1 复位与 VSI 分页的关闭再打开）。入口 `RkgVidProbe` 在 `driver/video_hw.c`，五个单元号（0、2、3、4）都经它，按单元描述分发到各单元的探测体；Escape 的分发点是 `driver/escape.c` 的 `RkgEscVideoProbe`；码、结构与返回值见 [reference.md](reference.md)。

- 探测在 `PASSIVE_LEVEL`、持 `CtlLock` 下运行：上电、下电与 GPU 自己写 PMU、CRU 互斥（[电源域与时钟的设计](../power-clock/design.md)的"并发与加锁"）。
- 探测开始、每个写 PMU 与写 VSI 窗口的步骤之前都把日志落盘（`GpuLogPersist`）；整机停止响应时，日志文件的最后一行是出错前的动作。
- 模式 0 上电后立即下电，不访问该单元的寄存器；模式 1 在两者之间读寄存器——单元 0 是产品号与两组 IOMMU（[rk-iommu 的"只读探测"](../../iommu/rk-iommu/README.md#只读探测)的 11 个），单元 2 是 AV1 的 `swreg0`、`swreg1` 与 VSI 的三个寄存器（只读 Linux 在同一状态下读过的寄存器，[platform.md 的"访问规则"](../platform.md#访问规则)）；只读，读之前先落盘。单元 2 的上电次序是 vdec0 的上电序列在前、AV1 的在后，下电反序。
- 快照随出参返回：vdec0 的三行（上电前、上电后、下电后）两个单元都填，单元 2 另有三行 AV1 快照（同一时刻）；上电与下电之间读的寄存器先做"能否访问"判定（[电源域与时钟的设计](../power-clock/design.md)，AV1 的判定在 `video_av1_calc.h`）。
- 上电失败后的回退也失败、或下电失败时，单元 0 与单元 2 的状态记为"失效"（各单元自己的状态，经三个单元同一个上电与下电入口），之后的探测按 `STATUS_INVALID_DEVICE_STATE` 拒绝，直到设备重新启动；单元 3、4 的探测走两核的组合表，回退或下电失败只写一行 `E`，电源状态由下一次探测的判定核对。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/rk3588gpu_wddm.h`、`driver/rk3588gpu_wddm_video.h` | 码表的 `VIDEO_PROBE` 一行、入参与出参结构 |
| `driver/escape.c` | `VIDEO_PROBE` 的分发分支 `RkgEscVideoProbe`（全部单元交给 `RkgVidProbe`） |
| `driver/video_hw.c` | 探测的唯一入口 `RkgVidProbe`：先拷入参、清出参，入参校验，按单元描述分发；公共段（加锁、开始行、上电前快照、vdec0 的上电与下电、结果行）、拒绝原因行 `RkgVidProbeRefuseLog`、失败点进出参 `RkgVidProbeFillFail` / `RkgVidProbeFillChk`；单元 0 的探测体 `vidVdec0ProbeBody` |
| `driver/video_av1_hw.c` | 单元 2 的探测体 `vidAv1ProbeBody`（夹在 vdec0 的上电与下电之间：AV1 的上电、判定、复位、读数与下电）与收尾 `vidAv1ProbeAfter`（AV1 的下电后快照） |
| `driver/video_venc_hw.c` | 单元 3、4 的探测体 `vidVencProbeBody`（入口判定、两核的上电、判定、软复位与分页、读数、反序下电与快照） |
| `driver/video_calc.h` | 入口的入参判定 `RkgVidProbeInOk`（单元号收 0、2、3、4，模式，主机单测用同一份） |
| `driver/video_av1_calc.h` | 单元 2 的读数表、读数判定 `RkgVidAv1ProbeReadsOk`、读数进出参 `RkgVidAv1ProbeFillOut` 与模式判定 `RkgVidAv1ProbeModeOk`（主机单测用同一份） |
| `tools/gpudiag.ps1` | `video probe` 命令 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：按需探测、视频状态 Escape、计数与三个 ETW 事件的归属、用途与读法；事件与日志行的对应。
- [reference.md](reference.md)：Escape `VIDEO_PROBE` 的码、入参、出参与返回值，`gpudiag video probe` 的用法与输出，视频平台的日志行。
- [testing.md](testing.md)：三个 ETW 事件字段填写的主机单测与开发板判据，验证记录。
