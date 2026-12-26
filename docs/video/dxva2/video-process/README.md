---
id: VID-D9V-VP
title: DXVA2 视频处理与 DXVA-HD
paths:
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoProcess.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoState.h
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoCaps.h
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoState_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoCaps_test.cpp
---
# DXVA2 视频处理与 DXVA-HD

增强型视频渲染器用的视频处理与 DXVA-HD 设备。

- 文档状态：部分。视频处理能力与格式、设备与绘制、子流与去隔行已写（[视频处理能力与格式](reference.md)、[视频处理设备与绘制的设计](design.md)）；DXVA-HD 的六个能力类型与 `Caps3` 的位已写（[视频处理能力与格式](reference.md)第 11 节），DXVA-HD 的处理器、状态与绘制已写（[视频处理设备与绘制的设计](design.md)的"DXVA-HD 的处理器与状态"），测试见[视频处理与 DXVA-HD 的测试](testing.md)。视频处理的 6 个函数表成员都有实现，绘制最多 8 路（主流加 7 个子流），bob 设备按场取行；DXVA-HD 的 7 个函数表成员都有实现，绘制按保存的 blt 状态与流状态换处理状态。

## 职责

- 负责：D3D9 的 DXVA2 视频处理设备，`pfnCreateVideoProcessDevice` 起的 6 个函数表成员；设备的建立与拆除、一帧的打开与关闭、渲染目标的设置、`VideoProcessBlt` 的入参核对与绘制。DXVA-HD 的 7 个入口（`pfnCreateVideoProcessor` 起）与 `VideoProcessBltHD` 也在本模块。
- 负责：DXVA2 与 DXVA-HD 的入参与状态到公共绘制层参数的换算，以及拒绝原因行。
- 不负责：设备 GUID、格式、操作位、ProcAmp 与滤镜范围的取值，归[视频处理能力与格式](reference.md)。
- 不负责：公共绘制层的颜色换算、缩放与叠层，归 D3D11 视频处理器的执行层；本模块只调用。
- 不负责：解码与 D3D11 的视频处理器入口。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/gallium/frontends/d3d10umd/video/D3D9VideoProcess.cpp` | DXVA2 的 6 个入口与 DXVA-HD 的 7 个入口、设备的建立与拆除、绘制 |
| `mesa/src/gallium/frontends/d3d10umd/video/D3D9VideoState.h` | 入参核对、DXVA2 与 DXVA-HD 状态到绘制参数的换算、拒绝原因短词 |
| `mesa/src/gallium/frontends/d3d10umd/video/D3D9VideoCaps.h` | 设备 GUID、输出与子流格式、操作位、ProcAmp 与滤镜范围 |
| `mesa/src/gallium/frontends/d3d10umd/video/D3D9VideoState_test.cpp`、`D3D9VideoCaps_test.cpp` | 主机单测 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `d3d10umd_d3d9_video_state` 第 25～27、30 组与 `d3d10umd_d3d9_functable` | 入参核对与参数换算、DXVA-HD 的状态归类与换算、隔行输入、函数表处置 | `pwsh -NoProfile -File mesa\build.ps1 -D3d10umd -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录>` |
| L3 | 探针 `-d3d9vp`、`-dxvahd` | DXVA2 与 DXVA-HD 的绘制、容差与拒绝行；开发板上 `-d3d9vp` 10 项、`-dxvahd` 13 项全过（开发板实测） | `vdecprobe.exe -d3d9vp`、`vdecprobe.exe -dxvahd` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与适配器](../../../d3d9/loading/README.md)（`D9-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
