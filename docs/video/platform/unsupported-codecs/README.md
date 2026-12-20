---
id: VID-PLAT-NOHW
title: 硬件没有的编解码格式
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_caps.c
state: 不实施
---
# 硬件没有的编解码格式

硬件确实没有的只有 AV1 与 VP9 编码（VEPU580 只做 HEVC Main 与 H.264 High）；VC-1、
H.263、AVS2 解码与 H.264 的 4:2:2 输出是硬件有、本驱动没做，一并登记在这里，能力查询
同样不报。H.264 的 10 位与单色（4:0:0）已做，不在本表。

## 职责

- 负责：登记两类格式——硬件没有的 AV1 与 VP9 编码，以及硬件有、本驱动不支持的 VC-1、H.263、AVS2 解码与 H.264 的 4:2:2 输出；说明能力查询不报这些格式与 profile。依据：TRM 5.1.1 的单元特性表（VDPU121 列 VP8 ver2、VC-1 Simple/Main/Advanced、MPEG-4 SP/ASP、MPEG-2、MPEG-1、H.263 Profile0；VDPU381 列 H.265、H.264、VP9、AVS2；VEPU580 只列 HEVC Main 与 H.264 High）。
- 不负责：其余 profile、格式与开关的计划，归 D3D11 的函数表与能力（`VID-D11V-CAPS`）与 D3D12 的视频接口（`VID-D12V-DDI`）。
- 不负责：硬件支持的格式与尺寸界，归各解码与编码寄存器模块。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/gallium/frontends/d3d10umd/VideoCaps.h` | D3D11 的 profile 计划不列这些格式与 profile |
| `mesa/src/panfrost/d3d12/d3d12_video_caps.c` | D3D12 的能力查询不报这些格式与 profile |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L3 | `VID-TEST-APPS:regress-d3d12` 的 `d3d12` 一步 | 能力查询报出的解码 profile 与编码格式 | `d3d12probe -vcaps` |

开发板实测：D3D12 能力查询（`d3d12probe -vcaps`）报 18 个解码 profile：`H264`、`HEVC_MAIN`、`HEVC_MAIN10`、`VP9`、`VP9_10BIT_PROFILE2`、`AV1_PROFILE0`、MPEG-1/2、MPEG-4 Part 2 两种、`VP8` 与 JPEG、MJPEG 各三种采样；没有 VC-1、H.263、AVS2。H.264 报一个 VLD profile（`D3D11_DECODER_PROFILE_H264_VLD_NOFGT`），这一个 GUID 收 NV12 与 P010 两种输出格式：8 位码流写 NV12，10 位码流写 P010，单色（4:0:0）写 NV12 并把色度平面填 0x80——Windows 的 H.264 解码 profile 表里没有 High10 的 GUID，位深不进 GUID [SDK: um/d3d11.h、um/dxva.h 的 10.0.26100 版]。4:2:2 与 4:4:4 不报：4:2:2 的解码输出没做，4:4:4 硬件没有。编码只有 H.264 与 HEVC 报 `supported=1`，AV1 报 `supported=0`，VP9 不在编码表里。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
