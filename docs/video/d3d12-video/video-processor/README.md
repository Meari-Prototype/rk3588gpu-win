---
id: VID-D12V-VP
title: 视频处理
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_vp.h
  - mesa:src/panfrost/d3d12/d3d12_video_vp.c
  - mesa:src/panfrost/d3d12/d3d12_video_vp_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_vp_state.cpp
  - mesa:src/rockchip/vcore/VideoProcessorState.h
  - mesa:src/panfrost/d3d12/d3d12_video_vp_record.c
  - mesa:src/panfrost/d3d12/d3d12_video_vp_route.c
  - mesa:src/panfrost/d3d12/internal_shaders/vp_layer.comp
  - mesa:src/panfrost/d3d12/internal_shaders/vp_output.comp
  - mesa:src/panfrost/d3d12/d3d12_internal_spirv.h
---
# 视频处理

处理器对象与 `ProcessFrame`：用 PanVK 的内部计算着色器做颜色、缩放、旋转、镜像、平面 alpha 与 bob 去隔行；RGA3、IEP2 的硬件路径经分流接入点接入。

设备视频表的建参大小、建与拆三项已实现，建参核对与 `PROCESS_SUPPORT` 的回答调同一个判定函数。处理列表的 `pfnProcessFrame` 已实现：每帧核对之后经分流接入点选路，本模块选 PanVK 计算路径，把非线性输入的暂存、背景、各层、`SOURCE_STREAM` 的 alpha、输出与非线性输出的复制回录进处理列表的 PanVK 命令缓冲。输入九种与输出六种，颜色空间、缩放、旋转、镜像、色度采样位置、bob、平面 alpha 与像素 alpha、四种 alpha 填充与四项滤镜的换算取 `VideoProcessorState.h` 的同一组函数。视频处理命令已实现，`D3D12_VIDEO_IMPLEMENTED_PROCESS` 为 1，不设实验开关时这一类按能力报出（处理的能力恒真）。设计见 [视频处理器的设计](design.md)，接口与参数表见 [视频处理器参考](reference.md)。

## 职责

- 负责：设备视频表的 `pfnCalcPrivateVideoProcessorSize`、`pfnCreateVideoProcessor`、`pfnDestroyVideoProcessor`。建参按能力逐项核对，第一处不合即返回 `E_INVALIDARG` 并写原因。
- 负责：处理列表的 `pfnProcessFrame`。每帧核对入参，经分流接入点选路，取每个面的平面信息，把颜色与几何的换算结果录进处理列表背后的 PanVK 命令缓冲。
- 负责：把处理器描述与一帧的参数换成每层的参数块与输出的参数块。颜色矩阵、仿射、裁剪框、平面地址与行距、场号、平面 alpha、背景色都在参数块里。
- 负责：三份内部计算着色器 `vp_background`、`vp_layer`、`vp_output`，它们的参数块、推常量、格式码与工作组数。
- 负责：非线性的面与命令分配器临时缓冲之间的暂存复制。非线性的面只出现在 RGB 纹理上。
- 不负责：处理列表的建、关、复位、屏障、标记与列表一级的桩，归[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）。
- 不负责：NV12 与 P010 的布局、平面偏移与平面复制，归[视频资源](../resources/README.md)（`VID-D12V-RES`）；RGB 纹理的子资源偏移、行距与布局类别归纹理模块。
- 不负责：分流到 RGA3、IEP2 的硬件路径与它自己的录制入口。本模块提供接入点，本模块只返回 PanVK。
- 不负责：处理队列的谓词与查询，归[视频辅助命令](../aux-commands/README.md)（`VID-D12V-AUX`）。
- 不负责：编码与解码的帧；设备视频表的其余成员与"已实现"常量，归 [D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）。

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_video_vp.h` | 处理器对象、平面与绘制计划的结构、三个 DDI 入口、换算与录制入口、分流接口、共用的格式对判定 |
| `d3d12_video_vp.c` | 三个 DDI 入口与建参核对 |
| `d3d12_video_vp_rules.h` | 纯逻辑：建参与每帧核对的函数、原因短词、格式码、两份参数块与静态断言、组数、打包与拆包的参照 |
| `d3d12_video_vp_state.cpp` | 描述与每帧参数换成 `VideoProcessorState.h` 的状态，填两份参数块 |
| `d3d12_video_vp_record.c` | `pfnProcessFrame`：核对、分流、平面信息、暂存、临时缓冲、派发与屏障 |
| `d3d12_video_vp_route.c` | 分流接入点，本模块只返回 PanVK |
| `internal_shaders/vp_background.comp`、`vp_layer.comp`、`vp_output.comp` | 三份内部计算着色器 |
| `internal_shaders/gen_internal_spirv.py`、`d3d12_internal_spirv.h` | 着色器的生成器与生成的码流头 |

颜色与几何的纯逻辑不复制一份：格式表、颜色空间对照、矩形与朝向、色度采样位置、bob、alpha 填充与滤镜都取 `src/rockchip/vcore/VideoProcessorState.h`（[视频前端公共层](../../d3d11-video/core/README.md)）。D3D11 视频处理器的同一组规则见[视频处理器的设计](../../d3d11-video/video-processor/design.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `d3d12_video_vp_rules_test` | 建参与每帧核对、格式对判定与原因短词、格式码与两份参数块 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -DriverDir driver -Target d3d12_video_vp_rules_test` |
| L2 | `d3d12_video_vp_test` | 设备视频表三项、描述与每帧参数换成参数块、`pfnProcessFrame` 的录制序列 | 同一条命令换 `-Target d3d12_video_vp_test` |
| L3 | 探针 `-vproc` | 十六项端到端录制与逐块中心比对 | `d3d12probe.exe -vproc`，步骤与读数见 [testing.md](testing.md) |

## 排障

每帧第一次录制时，每种（输入格式、输出格式、路由、输出是否经暂存、是否 bob）写一行：

```
video: ProcessFrame route=panvk streams=<路数> in=<格式码…> out=<格式码> target=<宽>x<高> staged_in=<路数> staged_out=<0|1> bob=<0|1>
```

拒绝行以 `pfnProcessFrame: reject field=<短词>` 开头，字段的取值与流号在同一行；建参的拒绝行以 `pfnCreateVideoProcessor: reject field=<短词>` 开头。拒绝行同一原因只写第一次；"收下但没有生效"与裁剪的行同一个处理器各写第一次。原因短词见 [视频处理器参考](reference.md) 的"建参与录制的拒绝"。

| 现象 | 原因 | 处理 |
|---|---|---|
| `pfnProcessFrame` 返回 `E_INVALIDARG`，日志有 `reject field=input-format value=<资源格式> described=<描述格式>` | 这一帧给的资源格式与该路描述的格式不同 | 核对应用给 `CreateVideoProcessor` 的输入格式与这一帧的输入纹理；运行时不接受不合的帧 |
| 日志有 `reject field=orientation value=<朝向>` | 这一帧给了非缺省的朝向，而该路描述没有置 `EnableOrientation` | 应用建处理器时置 `EnableOrientation` |
| 日志有 `reject field=alpha-blending` | 这一帧置了 `AlphaBlending.Enable`，而该路描述没有置 `EnableAlphaBlending` | 应用建处理器时置 `EnableAlphaBlending` |
| 日志有 `reject field=filter` 或 `field=luma-key`、`field=reference-frames`、`field=auto-processing`、`field=deinterlace` | 建参要求了能力不报的项 | 应用按 `PROCESS_SUPPORT` 的回答建处理器 |
| 日志有 `not-applied field=target-rect value=…`，列表没有进入出错态，这一帧没有命令 | 目标矩形整块落在输出面之外 | 应用改目标矩形；这一帧按不绘制处理 |
| 日志有 `not-applied field=color-space value=… stream=<号>` | 2.0 版色彩空间的类型与所在侧的格式不符，按该格式的缺省画 | 应用改颜色空间；画面按格式缺省颜色空间出现 |
| 日志有 `not-applied field=AlphaFillMode value=<模式>` | 输出没有 alpha 通道（NV12），要写的 alpha 小于 1 | 改用 `OPAQUE`，或接受 NV12 输出按不透明显示 |
| 日志有 `not-applied field=DeinterlaceMode value=0x0` | 这一帧是隔行，而该路描述没有开 BOB，按逐行画 | 应用建处理器时置 `DeinterlaceMode` 为 BOB |
| 日志有 `clamp field=FilterLevels value=<取值> index=<下标>` | 这一帧的滤镜取值越界，裁到范围 | 应用按 `PROCESS_SUPPORT` 报的范围填级别 |
| 日志有 `route=<值> is not implemented in this build`，列表进入出错态 | 分流接入点返回了本模块不实现的去向 | 本模块只有 PanVK；接到硬件分流后按那一路的录制入口处理 |
| 日志有 `pfnProcessFrame: command list <指针> has no command pool`，或 `could not provide <字节数> bytes` | 处理列表没有命令分配器，或临时缓冲不够 | 核对列表建在命令分配器上；核对一帧的中间缓冲与暂存大小 |
| 日志有 `route=panvk` 行，`staged_out=1` | 输出纹理被选成非线性布局，输出经暂存再复制回 | 正常情形；板上的组合记录在 [测试](testing.md) 的验证记录里 |

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：分层与文件、访问方式与暂存、每帧的派发次序、参数块与格式码、颜色与几何的换算链、alpha、bob、滤镜、分流接入点、设计选择。
- [reference.md](reference.md)：入口、日志关键行的原文、原因短词、格式码表、两份参数块的字段表、推常量与工作组数。
- [testing.md](testing.md)：单测程序与覆盖、真实输入、命令、电脑上的检查、验证记录。
