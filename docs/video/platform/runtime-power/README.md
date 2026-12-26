---
id: VID-PLAT-RTPM
title: 运行时电源
paths:
  - driver/video_rtpm_calc.h
  - driver/rtpm_common.h
  - driver/video.h
  - driver/video_hw.c
  - driver/qai.c
  - driver/rtpm_hub.c
---
# 运行时电源

空闲时断电源域、按需上电；每个视频引擎报一个电源组件。

- 文档状态：设计。

## 职责

- 负责：开关 `VideoRtpm` 的读取与换算；按节点表建组件表；`NUMPOWERCOMPONENTS` 与 `POWERCOMPONENTINFO` 两种查询与 `DRIVERCAPS.SupportRuntimePowerManagement`；每个视频节点的 F 状态（F0、F1）与组件的名字、GUID；节点的下电与上电；系统请求的 F 状态切换与完成回调；驱动自管的空闲下电；`VIDEO_STATE` 的运行时电源段。
- 不负责：各单元上电链与下电链的步骤表与写序，归[电源域与时钟](../power-clock/README.md)（`VID-PLAT-PWR`）。本模块调用各单元的链，不改写值。
- 不负责：解码核的软复位与硬复位，归[复位](../reset/README.md)（`VID-PLAT-RST`）。本模块在节点下电与上电时经过单元的链，复位由链自己完成。
- 不负责：作业的排队、启动、完成与清队列，归[作业执行与完成](../../engine/jobs/design.md)（`VID-ENG-JOB`）。本模块只在 F 状态下改变它们的清队列与启动规则。
- 不负责：P 状态与调频，以及整个 GPU 的运行时断电，归[运行时电源组件](../../../kmd/power/runtime-pm/README.md)（`KMD-PWR-RTPM`）。本模块给节点 0 建一个只有 F0 的组件表项，不改 3D 的行为；开关 `GpuRtpm` 为 1 时组件 0 对系统的应答与它的 F 状态请求归运行时电源组件。
- 不负责：显示控制器的组件（开关 `DisplayRtpm` 为 1 时接在视频的组件表之后，由 `RkgRtpmCompBuildAll` 合表）。它的取值、活跃引用与 F 状态归[显示控制器电源组件](../../../display/topology/display-power/README.md)（`DSP-TOP-PWR`）；本模块只把该组件序上的请求交给显示一侧。
- 不负责：组件状态与计数的对外读取与工具命令，归[诊断](../diagnostics/README.md)（`VID-PLAT-DIAG`）。

## 组成

| 微模块 | 文档号 | 职责 | 函数 | 代码 |
|---|---|---|---|---|
| 组件表与两种查询 | `VID-PLAT-RTPM-COMP` | 开关的换算与拒绝；按节点表建组件表；能力位与两种查询的应答；`POWERCOMPONENTINFO` 的输入检查与结构填写；一次切换的动作判定与驱动自管的空闲判定（纯函数） | `RkgVidRtpmModePlan`、`RkgVidRtpmCompBuild`、`RkgVidRtpmCapsOn`、`RkgVidRtpmPlan`、`RkgVidRtpmIdleArm`、`RkgVidRtpmFState`、`RkgVidRtpmPcCheck`、`RkgVidRtpmCompText`、`RkgVidRtpmCompGuid`（纯函数）；`RkgVidRtpmSwitchRead`、`RkgQaiNumPowerComponents`、`RkgQaiPowerComponentInfo`（驱动侧）；`RkgRtpmHubBuild` 的建表与启动日志（`RkgVidNodesSet` 在发布节点数之前调用） | `driver/video_rtpm_calc.h`、`driver/video_hw.c`、`driver/qai.c`、`driver/rtpm_hub.c` |

## 代码位置

本模块的代码在 `driver/`。

| 文件 | 内容 |
|---|---|
| `driver/video_rtpm_calc.h` | 纯逻辑：容量与开关取值、F 状态的取值、组件的标志、动作判定的八种动作、`POWERCOMPONENTINFO` 的入参判定、组件的名字与 GUID、建表函数（组件表 `RKG_RTPM_TAB` 在 `driver/rtpm_common.h`；组件项 `RKG_VID_RTPM_COMP` 是 `driver/rtpm_common.h` 的 `RKG_RTPM_COMP` 的别名）。只计算、不访问硬件、不取锁，主机单测直接包含本文件 |
| `driver/rtpm_common.h` | 与视频无关的公共部分：开关的三档模式、F0/F1 的状态序、组件标志、组件的名字编号与种类、组件项 `RKG_RTPM_COMP`、组件表 `RKG_RTPM_TAB` 与 F 状态的结构 `RKG_RTPM_FSTATE`、显示组件的常量与 `RkgDispPwrComp`；`driver/video_rtpm_calc.h` 给改了名的几项留了 `RKG_VID_RTPM_*` 的别名 |
| `driver/video.h` | `GPU_VIDEO` 的 `Rtpm*` 一段：开关的读出值 `RtpmMode` 与开关拒绝的去重位（组件表、报告的组件数与两种查询拒绝的计数在 `GPU_DEVICE` 的 `RtpmHub`）；开关读取函数的声明 |
| `driver/video_hw.c` | 开关 `Parameters\VideoRtpm` 的读取与拒绝行（`RkgVidRtpmSwitchRead`） |
| `driver/qai.c` | `RkgVidNodesSet` 里读开关、在发布节点数之前调 `RkgRtpmHubBuild`；`RkgQaiDriverCaps` 的能力位；`RkgQaiNumPowerComponents` 与 `RkgQaiPowerComponentInfo`；组件结构的编译期断言与查询分派 |
| `driver/rtpm_hub.c` | 组件表的建立与启动日志（`RkgRtpmHubBuild`，表在 `GPU_DEVICE.RtpmHub.Tab`）；两个运行时电源 DDI 的入参判定、计数与分派（视频组件经登记表调 `driver/video_rtpm.c` 的 `RkgVidRtpmSysRequest`）；两种查询拒绝的计数在 `RtpmHub` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）
<!-- docs-tree:deps:end -->

- 依赖 GPU 内核驱动的 `CtlLock`、`GpuLog` 与注册表读取（`log.c` 的 `GpuRegOpenParameters`、`GpuRegQueryULong`）。
- 依赖[电源域与时钟](../power-clock/design.md)的单元描述与各单元的链：节点的下电与上电按单元的链执行。

## 本目录的文件

- [design.md](design.md)：组件表与两种查询、节点的下电与上电、F 状态与完成协议、驱动自管、状态表、锁与 IRQL。
- [reference.md](reference.md)：开关 `VideoRtpm`、常量与取值、组件表、组件的名字与 GUID、`POWERCOMPONENTINFO` 的字段、日志行与计数。
- [platform.md](platform.md)：WDDM 运行时电源的外部规则，每条附说明页原文。
