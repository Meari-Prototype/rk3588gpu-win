---
id: VID-ENG-NODE
title: 节点与上下文
paths:
  - driver/qai.c
  - driver/video_calc.h
  - driver/video_node_calc.h
  - driver/vid_ids.h
  - driver/ddi.c
  - driver/ddi_ctx.c
  - driver/ddi_misc.c
  - driver/ddi_submit.c
  - driver/ddi_tdr.c
  - driver/video_hw.c
  - driver/render.h
  - driver/video.h
---
# 节点与上下文

视频解码与编码节点、视频上下文、依赖引擎组与按节点的性能数据。

视频单元报告成 GPU 适配器上的节点 1 起：vdec0（`VDPU381`）、AV1（`VDPU981`）与编码核 0（`VEPU580`）按这个固定次序把在运行的单元编成连续的节点 1、2、3，跳过的单元不占号。节点 1、2 的类型是 `DXGK_ENGINE_TYPE_VIDEO_DECODE`，编码节点是 `DXGK_ENGINE_TYPE_VIDEO_ENCODE`。节点 0 仍是 3D，元数据、提交方式与完成上报均不变。

## 职责

- 在启动设备末尾确定节点数与每个节点序对应的单元，之后不变。报告 1～4：视频不可用时报告 1；在运行的视频单元依次占节点 1 起，某个单元没有起来时后面的单元往前移。
- 回答每个视频节点的元数据：类型、名字、`GpuMmuSupported`、调度标志位。
- 建上下文时按节点表受理视频节点，并按节点表给该节点序的单元号接受视频上下文私有数据；编码节点与 vdec0 共用每进程第 2 版的影子页表。
- 按节点回答依赖引擎组、引擎状态与性能数据（节点 0 与所有视频节点的频率取同一组值，共用 GPLL）。

## 边界

- 节点 1 的提交校验、执行与完成上报归[作业执行与完成](../jobs/README.md)；超时与复位归[超时与单引擎复位](../engine-reset/README.md)。
- 视频上下文私有数据的字段与校验归[视频提交格式](../submit-format/README.md)；本模块只按它的 magic、版本与单元号决定受理。
- 视频是否上电、`VideoEnable` 开关的取值与时机归[电源域与时钟](../../platform/power-clock/README.md)。
- 硬件调度生效时采用混合调度：节点 0 在 `GetNodeMetadata` 中报硬件调度标志位，视频节点恒报 0 并继续走软件调度与按需上电，不再抑制视频节点。
- 3D 节点的组、抢占与调度归[调度与提交](../../../kmd/scheduling/README.md)，本模块不修改。

## 代码位置

| 内容 | 位置 |
|---|---|
| 节点数 | `driver/video_hw.c` 的 `RkgVidNodes`（只读 `GPU_VIDEO` 的 `NodeCount`；建表在 `RkgVidNodeTableBuild`、发布在 `RkgVidNodeTablePublish`，都由 `driver/qai.c` 的 `RkgVidNodesSet` 在启动设备时调一次），`RkgQaiDriverCaps` 用它填 `NbAsymetricProcessingNodes` |
| 引擎号与节点序 | `driver/vid_ids.h` 的 `RKG_VID_ENGINE_*`（引擎号、引擎数、主引擎数与引擎号上界）与 `RKG_VID_NODE_3D` / `_DECODE` / `_AV1` / `_MAX` / `_COUNT_MAX`；核对次序与上界的静态断言在 `driver/video_node_calc.h`（经 `video_calc.h` 包含） |
| 节点表（节点序 → 引擎号、单元号、类型、名字） | `driver/video_node_calc.h` 的 `RkgVidNodeLayout`；只在取节点数时算一次，写进 `GPU_VIDEO` 后只读（`driver/video_hw.c` 的 `RkgVidNodeTableGet`） |
| 节点元数据、建上下文分流、依赖引擎组、引擎状态、时钟标定 | `driver/ddi_misc.c` 的 `RkgDxgkGetNodeMetadata`、`RkgDxgkCalibrateGpuClock`，`driver/ddi_ctx.c` 的 `RkgDxgkCreateContext` 与 `RkgCreateVideoContext`，`driver/ddi_tdr.c` 的 `RkgDxgkQueryDependentEngineGroup`、`RkgDxgkQueryEngineStatus` |
| 视频开关读取与节点数的关系 | `driver/video_hw.c` 的 `RkgVidSwitchesRead` 与各单元上电链：启动设备按开关建节点表，单元按需上电（软件调度与硬件调度一致） |
| 视频上下文的受理判定与状态 | 纯判定放 `driver/video_node_calc.h`（`RkgVidNodeCount`、`RkgVidNodeExists`、`RkgVidNodeUnit`、`RkgVidCtxAccept`、`RkgVidDepGroupMask`、`RkgVidEngineStatus`、`RkgVidCalibrateSupported`） |
| 上下文对象新增字段 | `driver/render.h` 的 `RKG_CONTEXT`（`Video`、`VidShadow`、`VidFence`） |
| 节点数、拒绝计数与视频上下文数 | `driver/video.h` 的 `GPU_VIDEO` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 节点数的确定时机、节点元数据的取值、建上下文的分流与拒绝、依赖引擎组、引擎状态与性能数据、并发规则、设计选择 |
| [reference.md](reference.md) | 节点表、建上下文与各查询接口的回答逐项说明、拒绝原因、日志行 |
| [testing.md](testing.md) | 单元测试的组名与覆盖、开发板判据 |
| [board-checks.psd1](board-checks.psd1) | 开发板判据切片（`VID-ENG-NODE:hwsch-nodes`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）、[调度与提交](../../../kmd/scheduling/README.md)（`KMD-SCH`）
被依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[硬件编码与 MFT](../../encode/README.md)（`VID-ENC`）、[视频测试与验证](../../testing/README.md)（`VID-TEST`）
<!-- docs-tree:deps:end -->
