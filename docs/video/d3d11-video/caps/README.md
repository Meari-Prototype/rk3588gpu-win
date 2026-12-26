---
id: VID-D11V-CAPS
title: 函数表与能力
paths:
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCaps.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCapsWire.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCrypto.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoFuncs.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoDecoder.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoSubmit.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoProcessor.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoProcessorBlt.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoResource.cpp
---
# 函数表与能力

视频子对象、profile 枚举与解码格式核对。H.264、HEVC 开关缺省关，VP9、AV1 缺省开。VC-1、AVS2、AVS+、H.263 不报：硬件有、本驱动没做。H.264 报一个 VLD profile（`D3D11_DECODER_PROFILE_H264_VLD_NOFGT`），这一行收 NV12 与 P010 两种输出：8 位码流写 NV12，10 位码流写 P010，单色（4:0:0）写 NV12 并填色度 0x80——Windows 没有 H.264 High10 的标准 GUID，10 位因此不单占一行。4:2:2 不报（解码输出没做），4:4:4 不报（硬件没有）。

## 职责

- 负责：D3D11 视频子对象入口 `VideoRetrieveSubObject`、`VideoDevice` 随建设备的交出与拆离；五版视频函数表的登记、填表与去掉占位；能力与开关的九个入口、profile 计划与解码格式核对；加密与认证通道的现状回答。
- 不负责：解码器、资源、视频处理器与提交各组的实现，归同目录的解码、资源、视频处理器模块；本模块只回答能力与登记函数表。
- 不负责：D3D12 视频的能力与函数表，归 [D3D12 视频接口](../../d3d12-video/ddi/README.md)（`VID-D12V-DDI`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/rockchip/vcore/VideoCaps.h` | profile 计划与能力判定的纯逻辑（视频公共层） |
| `mesa/src/gallium/frontends/d3d10umd/video/VideoCaps.cpp`、`VideoCapsWire.h` | 开关读取、开关读数到种类的换算、能力汇总与九个能力入口 |
| `mesa/src/gallium/frontends/d3d10umd/video/VideoCrypto.cpp` | 加密、认证通道与内容保护的回答 |
| `mesa/src/gallium/frontends/d3d10umd/video/VideoFuncs.cpp` | 五版视频函数表的登记与填表 |
| `mesa/src/gallium/frontends/d3d10umd/video/VideoDecoder.cpp`、`VideoSubmit.cpp`、`VideoProcessor.cpp`、`VideoProcessorBlt.cpp`、`VideoResource.cpp` | 各组的入口接线 |
| `mesa/src/rockchip/vcore/VideoCaps_test.cpp` | 主机单测 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `VideoCaps_test`（`rkvcore` 套件） | profile 计划、开关读取与能力汇总、尺寸与缓冲信息、查询答复 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -Test -Suites rkvcore` |
| L3 | 探针 `-d3d11caps` | 十七项能力查询与内容保护的现状回答，切片尚未建立 | `vdecprobe.exe -d3d11caps` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->
