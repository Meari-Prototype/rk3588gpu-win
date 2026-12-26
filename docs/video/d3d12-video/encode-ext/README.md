---
id: VID-D12V-ENCX
title: 编码扩展
paths:
  - mesa:src/rockchip/venc/venc_roi.c
  - mesa:src/rockchip/venc/venc_h264_frame.c
  - mesa:src/rockchip/venc/venc_h265_frame.c
  - mesa:src/panfrost/d3d12/d3d12_video_enc_map.c
  - mesa:src/panfrost/d3d12/d3d12_video_enc_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_enc_layout.h
  - mesa:src/panfrost/d3d12/d3d12_video_enc.c
  - mesa:src/panfrost/d3d12/d3d12_video_enc_exec.c
  - mesa:src/panfrost/d3d12/d3d12_video_caps.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_video.c
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_video.h
  - driver/video_venc_hw.c
  - driver/escape.c
  - mesa/tests/d3d12probe/d3d12probe_venc.h
---
# 编码扩展

QP 图（相对与绝对）与基础统计元数据的实现，以及编码扩展四项功能的能力答复。

## 职责

- 负责：QP 图的能力答复、录制时的核对与复制、执行时生成 ROI 配置块并交给编码核。
- 负责：ROI 配置块在编码器堆里的宿主，即第四块内部块与两槽的取还。
- 负责：编码元数据的帧内与帧间块数（`IntraCodingUnitsCount`、`InterCodingUnitsCount`）。
- 负责：编码扩展四项（QP 图、可选元数据、可读重建帧、子区域通知）的能力答复与依据。
- 不负责：ROI 配置块的格式（位、z 序、大小），归编码库 `src/rockchip/venc/venc_roi.c`，位表与下标见[H.264 编码库的参考](../../encode/h264-regs/reference.md)第 10 节与[HEVC 编码库的参考](../../encode/hevc-regs/reference.md)第 13 节。
- 不负责：编码结果的寄存器读回与 Escape 0xE0A 的出参，归[编码单元的内核部分](../../encode/kernel/README.md)（`VID-ENC-KERN`）。
- 不负责：码率控制本身（CQP、CBR、VBR 与单帧超标重编），归[视频编码](../encoder/README.md)（`VID-D12V-ENC`）与[码率控制](../../encode/rate-control/README.md)（`VID-ENC-RC`）。本模块只给固定 QP 路径提供帧 QP 与八个区的 QP 上下限。
- 不负责：视频队列、命令记录与执行器框架，归[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）。
- 不负责：编码能力 15 类的分派与答复格式，归[D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）。本模块只提供 QP 图与统计相关的支持位、限值与判定。

## 代码位置

代码分三处：D3D12 用户态驱动在 mesa 的 `src/panfrost/d3d12/`，配置块的格式在编码库，结果读回在 GPU 内核驱动。

| 文件 | 内容 |
|---|---|
| `src/rockchip/venc/venc_roi.c`、`.h` | ROI 配置块的大小与生成；格式只在这里写一次 |
| `src/rockchip/venc/venc_h264_frame.c`、`venc_h265_frame.c` | 写表的 ROI 段：两块地址、两个使能与八个区的 QP 上下限 |
| `src/panfrost/d3d12/d3d12_video_enc_map.c`、`.h` | QP 图的项数核对与 `ABSOLUTE_QP_MAP` 的换算 |
| `src/panfrost/d3d12/d3d12_video_enc_rules.h` | 期望项数、QP 图的核对、支持位与码率标志的判定 |
| `src/panfrost/d3d12/d3d12_video_enc_layout.h` | 一槽 ROI 配置块的布局、编码器堆的 L0 字节数 |
| `src/panfrost/d3d12/d3d12_video_enc.c`、`.h` | 录制时核对并复制 QP 图；编码器堆的第四块与两槽的取还；只读查询 |
| `src/panfrost/d3d12/d3d12_video_enc_exec.c` | 执行时取槽、生成配置块、写屏障、交给写表；统计的换算 |
| `src/panfrost/d3d12/d3d12_video_caps.c` | 编码能力的答复（第 36、39、41、45 类） |
| `src/panfrost/lib/kmod/pan_wddm_kmod_video.c`、`.h` | 0xE0A 取编码结果，出参 96 字节 |
| `driver/rk3588gpu_wddm.h`、`driver/rk3588gpu_wddm_video.h`、`driver/video_venc_hw.c`、`driver/escape.c` | 内核的结果项版本 3 与 0xE0A 按出参容量写 |
| `mesa/tests/d3d12probe/d3d12probe_venc.h` | 探针里本模块新增的五项 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：能力答复与依据、QP 图的录制与执行、ROI 配置块、编码器堆的第四块、内核结果项版本 3、统计元数据的换算、设计选择与限制。
- [platform.md](platform.md)：VEPU580 的 ROI 寄存器与配置块格式、规范对 QP 图与六项统计的原文、重建帧与 SSE 寄存器的硬件事实。
- [reference.md](reference.md)：QP 图的核对与拒绝、项数算式、配置块与两槽的大小表、0xE0A 版本 3 的布局、统计的掩码与日志行。
- [testing.md](testing.md)：单测程序与覆盖、探针里本模块新增的五项、开发板判据与判读、验证记录。
