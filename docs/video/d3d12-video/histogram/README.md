---
id: VID-D12V-HIST
title: 解码直方图与解码时转换
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_dec_post_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_dec_post.c
  - mesa:src/panfrost/d3d12/d3d12_video_dec_core.cpp
  - mesa:src/panfrost/d3d12/d3d12_video_dec_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_dec_record.c
  - mesa:src/panfrost/d3d12/d3d12_video_caps.c
  - mesa:src/panfrost/d3d12/d3d12_internal_shader.h
  - mesa:src/panfrost/d3d12/d3d12_internal_shader.c
  - mesa:src/panfrost/d3d12/d3d12_internal_spirv.h
---
# 解码直方图与解码时转换

解码直方图与解码时格式转换的能力查询与执行；解码单元不出直方图、不缩放，在 GPU 上做。

## 职责

- 负责：类 3（`DECODE_CONVERSION_SUPPORT`）与类 18（`DECODE_HISTOGRAM`）的能力回答，以及 `DECODE_SUPPORT` 的 `POST_PROCESSING_SUPPORTED` 配置位。回答与录制一帧时的核对取同一份判定（`d3d12_video_dec_post_rules.h`）。
- 负责：直方图能力的三个取值（分量位、分箱数、计数位深）与一个分量在解码原生输出里的几何（平面号、每行样本数、行数、样本的字节数与步长、平面内起点、分箱前的右移位数）。
- 负责：工作线程上的后处理入口。直方图按给了缓冲的分量清零与累计；解码时转换按临时拼出的处理器描述派背景、一层与输出四趟。
- 负责：转换用的后处理块，以及参考纹理为空时解码写入的堆内原生面。两块都建在解码器堆上，与堆同寿命。
- 负责：直方图着色器 `dec_histogram`、它的推常量结构与着色器表项。
- 不负责：解码本身、10 位的紧凑面转换，以及 `pfnDecodeFrame` 的录制（参数副本、记录与拒绝行的写出），归[视频解码](../decoder/README.md)（`VID-D12V-DEC`）。
- 不负责：解码器堆的对象、堆锁与作业槽，归视频解码。
- 不负责：颜色、缩放与色度的换算，以及视频处理的三份着色器，归[视频处理](../video-processor/README.md)（`VID-D12V-VP`）。本模块只按临时处理器描述调 `d3d12_video_vp_build_params` 并派发它的趟。
- 不负责：能力回答表的分派与设备视频表，归 [D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）。
- 不负责：NV12 与 P010 的行距、平面偏移与对齐高度，归[视频资源](../resources/README.md)（`VID-D12V-RES`）。
- 不负责：视频队列与工作线程本身，归[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）。

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_video_dec_post_rules.h` | 纯逻辑：直方图能力与几何、转换的输入格式、输出格式、颜色空间结论、输出宽高与放大的判定、原因短词、常量 |
| `d3d12_video_dec_post.c` | 工作线程上的后处理入口：直方图的清零与累计、解码时转换的派发、关键行与原因行 |
| `d3d12_video_dec_core.cpp` | 后处理块与堆内原生面的建立、扩大与释放（与解码器堆同在） |
| `d3d12_video_dec_rules.h` | 录制一帧时对直方图与转换的核对（含 `hist-offset`、`hist-align`、`hist-size` 三项偏移核对）、`post` 阶段到解码状态的映射 |
| `d3d12_video_dec_record.c` | `pfnDecodeFrame` 把转换参数与四个直方图缓冲拷进命令记录 |
| `d3d12_video_dec.h` | 命令记录的转换与直方图字段、堆上的两块记录、对外函数 |
| `d3d12_video_caps.c` | 类 3 与类 18 的回答函数、`DECODE_SUPPORT` 的配置位 |
| `internal_shaders/dec_histogram.comp` | 直方图着色器，清零与累计两种模式 |
| `d3d12_internal_shader.h`、`d3d12_internal_shader.c` | 推常量结构 `d3d12_internal_dec_hist_push` 与着色器表项 |
| `internal_shaders/gen_internal_spirv.py`、`d3d12_internal_spirv.h` | 着色器的生成器与生成的码流头 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：直方图的口径、解码时转换、执行的位置与次序、两块内存、着色器与推常量、设计选择。
- [reference.md](reference.md)：两个能力回答与配置位、原因短词表、日志行原文、对外函数。
- [testing.md](testing.md)：单测程序与覆盖、探针、命令、电脑上的检查、验证记录。
- [troubleshooting.md](troubleshooting.md)：出错时的现象、原因与处理。
