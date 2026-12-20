---
id: VID-D12V-LUT
title: 视频处理查找表
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_lut_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_vp.c
  - mesa:src/panfrost/d3d12/d3d12_video_vp_record.c
  - mesa:src/panfrost/d3d12/d3d12_video_vp_state.cpp
  - mesa:src/panfrost/d3d12/d3d12_video_vp.h
  - mesa:src/panfrost/d3d12/d3d12_video_caps.c
  - mesa:src/panfrost/d3d12/d3d12_texture_rules.h
---
# 视频处理查找表

视频处理的一维、三维查找表：能力回答、建处理器与每帧的核对、表在 GPU 着色器上的执行。

## 职责

- 负责：类 52（`PROCESS_SUPPORT1`）的 `SupportLUT` 与类 53（`PROCESSOR_SIZE2`）对每路 `ConfigurationLUT` 的核对。查找表只在输入颜色空间是 `CUSTOM` 时回答，能力回答、建处理器与每帧录制取同一份纯逻辑（`d3d12_video_lut_rules.h`）。
- 负责：建处理器 `_0106` 与 `ProcessFrame` `_0106` 里查找表的部分：配置的存与核对、每帧三张表资源的核对、表拷进临时缓冲、查找表参数块。
- 负责：层着色器的复合级：输入映射、CSC、一维表（均匀间隔与按间隔曲线）、三维表（三线性与四面体）、输出映射。
- 负责：一维表、间隔曲线与三维表的格式、维度与暂存布局，以及两个表资源标志的维度要求。
- 不负责：处理器对象、层参数块与输出参数块的其余成员、每帧的派发次序与分流接入点，归[视频处理](../video-processor/README.md)（`VID-D12V-VP`）。本模块只加查找表的一段与它的参数块。
- 不负责：取样、缩放、旋转、镜像、混合、色度取样位置，以及复合级之后的原色与传输特性换算、编码半。这些取视频处理的同一组函数。混合的空间（输出一侧的线性光）由规范按复合级之后的阶段定，落点与代价记在本模块的 [design.md](design.md)"混合的空间"一节，代码仍在视频处理那一层的着色器里。
- 不负责：纹理的布局、已知位与子资源的拆分，归纹理模块（`D12-TEX-LAYT`）。本模块按普通纹理取表。
- 不负责：设备视频表、处理列表表与视频特性版本，归 [D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）。
- 不负责：解码直方图与解码时转换，归[解码直方图与解码时转换](../histogram/README.md)（`VID-D12V-HIST`）；探针 `-vlut` 归测试模块（`VID-TEST-D12V`）。

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_video_lut_rules.h` | 纯逻辑：表格式与格式码、配置核对、能力位、参数块与偏移、CSC 与两种表的 C 参照、输出一侧线性光上混合的 C 参照、暂存的行距与字节数 |
| `d3d12_video_vp.c` | `_0106` 建处理器入口、每路配置核对 `d3d12_video_vp_lut_stream_check`、复合级之后的输入一侧 `d3d12_video_lut_pair_input` |
| `d3d12_video_vp_record.c` | `ProcessFrame` `_0106` 的每帧核对、三张表的暂存、查找表参数块、关键行 |
| `d3d12_video_vp_state.cpp` | 走复合级的一路按 `ColorSpace3DLUTOutput` 构造解码半，色度取样位置取 `UpsampledChromaInput` |
| `d3d12_video_vp.h`、`internal_shaders/vp_layer.comp` | 每路查找表的两项换算入参；层着色器的复合级、它与中间缓冲在输出一侧线性光上的混合，以及参数块结构 |
| `d3d12_video_caps.c` | 类 52 与类 53 的回答 |
| `d3d12_texture_rules.h` | 两个表资源标志的已知位与维度要求 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `d3d12_video_lut_rules_test`（`d3d12-video` 套件） | 表的格式与格式码、配置核对的次序、参数块偏移、CSC 与两张表、输出一侧线性光上的混合、暂存尺寸 | `mesa\build.ps1 -D3d12 -Arch x64 -Target d3d12_video_lut_rules_test`，见 [testing.md](testing.md) 的"命令" |
| L3 | `VID-D12V-LUT:alpha-blend` | 包根 `d3d12probe -vproc` 的多路叠层与单路不变 | 在开发板上运行，见 [testing.md](testing.md) 的"开发板判据" |

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：复合级的位置与数据流、表资源与暂存、参数块、能力回答、两处核对、设计选择与限制。
- [reference.md](reference.md)：能力回答、原因短词、日志行原文、参数块偏移、格式与维度码、对外函数。
- [testing.md](testing.md)：单测程序与覆盖、探针、命令、电脑上的检查、开发板判据与验证记录。
- [board-checks.psd1](board-checks.psd1)：开发板判据的 `alpha-blend` 一片（`d3d12probe -vproc` 的多路叠层）。
