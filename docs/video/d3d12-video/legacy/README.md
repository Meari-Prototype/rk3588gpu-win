---
id: VID-D12V-LEGCY
title: 旧格式与 JPEG 解码
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_dec_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_dec_record.c
  - mesa:src/panfrost/d3d12/d3d12_video_dec_exec.c
  - mesa:src/panfrost/d3d12/d3d12_video_dec_core.cpp
  - mesa:src/panfrost/d3d12/d3d12_video_backend.h
  - mesa:src/panfrost/d3d12/d3d12_video_queue_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_video_queue_rules.h
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/d3d12/d3d12_video_deferred.c
  - mesa:src/panfrost/d3d12/d3d12_internal_shader.h
  - mesa:src/panfrost/d3d12/d3d12_format_support.c
  - mesa:src/panfrost/d3d12/d3d12_video_rules.h
  - mesa:src/panfrost/d3d12/d3d12_video_caps.c
  - mesa:src/rockchip/vcore/VideoLegacyState.h
  - mesa:src/rockchip/vcore/VideoJpegState.h
  - mesa:src/rockchip/vcore/vcore_decode.cpp
  - mesa:src/rockchip/vcore/vcore_decode_legacy.cpp
  - mesa:src/rockchip/vcore/vcore_decode_jpeg.cpp
---
# 旧格式与 JPEG 解码

D3D12 视频的 MPEG-1/2、MPEG-4 Part 2、VP8、MJPEG 与 JPEG 解码。

## 职责

- 负责：VDPU121 的六种旧格式与 rkjpegd 的六种 JPEG 格式在 D3D12 一侧的录制与执行接点。接点包含帧参数的结构与份数、格式到两个队列角色的映射、参考的处理、原生缓冲到应用表面的拷贝、JPEG 的输出目标与 4:0:0 的色度填充，以及 VDPU121 的作业计数口。
- 负责：报出的解码 profile 与其输出格式的格式能力回答一致。每个报出的 profile 的每个解码输出格式都包含 `DECODER_OUTPUT` 位；YUY2 的该位仅在设备报出 JPEG 4:2:2 的两行之一时置位。
- 不负责：解码队列的上下文组、角色与延后段，归[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）。
- 不负责：解码器与解码器堆的对象、`DecodeFrame` 的录制骨架、参考改记与结果码，归[视频解码](../decoder/README.md)（`VID-D12V-DEC`）；本模块填旧格式与 JPEG 的分支与接点。
- 不负责：profile 计划与能力回答的其余部分，归 [D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）；格式支持位的其余部分归[视频资源](../resources/README.md)（`VID-D12V-RES`）。
- 不负责：旧格式与 JPEG 的缓冲集合、结束帧、寄存器库与跨帧状态。这些在公共层 `src/rockchip/vcore/`，D3D11 与 D3D9 已验证，见[旧格式解码](../../d3d11-video/legacy/design.md)与 [JPEG 解码](../../d3d11-video/jpeg/design.md)。
- 不负责：探针的 `-vdeclegacy` 与 `-vdecjpeg` 两组，归 [D3D12 视频探针](../../testing/d3d12probe-video/README.md)。

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`，公共层在 `src/rockchip/vcore/`。

| 文件 | 内容 |
|---|---|
| `d3d12_video_dec_rules.h` | 十八个格式号与格式名、四份帧参数结构的大小、帧参数核对、格式到两个队列角色、结局码到解码状态、宏块数 |
| `d3d12_video_dec_record.c` | `pfnDecodeFrame` 的帧参数录制，含霍夫曼表的副本 |
| `d3d12_video_dec_exec.c` | 执行前的角色核对：两个角色都在队列的上下文组里才进公共层 |
| `d3d12_video_dec_core.cpp` | 堆按格式取角色、旧格式的参考与原生缓冲、原生缓冲的拷贝、MPEG-4 的整块拷贝、JPEG 的输出目标与色度填充、VDPU121 的计数口 |
| `d3d12_video_backend.h` | 视频子表的 `v121_counts` 项与七项计数的结构 |
| `d3d12_video_queue_panvk.c` | `v121_counts` 的实现：经 kmod 的视频一层读 `0xE08` |
| `d3d12_video_queue_rules.h` | 解码队列计划中的 `SHADOW_LEG`、`SHADOW_JPG` 两项与 `MAIN` 的取法 |
| `d3d12_video_backend.h`、`d3d12_queue.c`、`d3d12_video_deferred.c` | 两个新角色的名字、作业栅栏与工作线程的提交核对 |
| `internal_shaders/video_copy_rows.comp`、`d3d12_internal_shader.h`、`.c` | 按行整字拷贝的内部计算着色器与它的推常量 |
| `d3d12_format_support.c`、`d3d12_video_rules.h`、`d3d12_video_caps.c` | 三类判定的 `decode_yuy2_reported` 与 YUY2 的 `DECODER_OUTPUT` 位 |
| `VideoLegacyState.h`、`VideoJpegState.h`、`vcore_decode.cpp`、`vcore_decode_legacy.cpp`、`vcore_decode_jpeg.cpp` | 公共层（两种格式的结束帧在 `vcore_decode_legacy.cpp`、`vcore_decode_jpeg.cpp`）：缓冲集合规则、原生布局、等关键帧、复位窗口的补提、JPEG 的输出描述。本模块不改，仅填接点 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：十二个格式的队列角色、堆与参考、帧参数、原生缓冲的拷贝、JPEG 的输出与色度填充、VDPU121 的计数口、格式能力的一致、限制与设计选择。
- [reference.md](reference.md)：格式名、原因短词、日志行的原文、对外的函数与结构。
- [testing.md](testing.md)：单测程序与覆盖、真实输入、命令、探针、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：输出异常的现象、原因与处理。
