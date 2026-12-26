---
id: VID-D11V-LEGCY
title: 旧格式解码
paths:
  - mesa:src/rockchip/vcore/vcore_decode.cpp
  - mesa:src/rockchip/vcore/vcore_decode_legacy.cpp
  - mesa:src/rockchip/vcore/vcore_decode_legacy_test.cpp
  - mesa:src/rockchip/vcore/VideoNativeState_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoNativeNir_test.c
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCore.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCoreDecodeOps.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoKmod.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_video.c
  - mesa:src/gallium/frontends/d3d10umd/video/VideoSubmit.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoState.h
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoResource.cpp
  - mesa:src/rockchip/vcore/VideoCaps_test.cpp
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_video.h
---
# 旧格式解码

VDPU121 的 MPEG-1/2、MPEG-4 Part 2、VP8 解码：解码器状态、按表面号的原生缓冲，原生布局经 3D 拷贝到应用表面；D3D11 与 DXVA2 两侧接入。

- 文档状态：现状。设计见 [design.md](design.md)，日志与计数见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 职责

- 负责：
  - VDPU121 六种旧格式（MPEG-2、MPEG-1、MPEG-2 与 1、MPEG-4 Part 2 Simple 与 Advanced Simple、VP8）的解码器状态纯逻辑：缓冲集合规则、图像参数的归一读取、按 DXVA 表面号的表面表、"等关键帧"、块大小与组库输入（`VideoLegacyState.h`）。
  - 公共层的一段：按表面号懒建的原生缓冲、VP8 分段图与 MPEG-4 直接模式缓冲、作业槽辅助块、堆大小上界、旧格式的结束帧（调寄存器库出写表、提交、N-VOP 的 3D 拷贝、VP8 关键帧前的 CPU 等待）（`vcore_decode_priv.h` 的 `CoreLegacy`，`vcore_decode.cpp` 的建块与原生缓冲，`vcore_decode_legacy.cpp` 的 `core_end_frame_legacy`）。
  - 原生布局拷贝的纯逻辑与片段着色器：线性字节下标、CPU 参照取样、两次绘制的规划、texel buffer 的取样（`VideoNativeState.h`、`VideoNativeNir.h`）。
  - 3D 上下文上的拷贝：状态对象、两次绘制（R8 亮度、R8G8 色度）、应用 3D 状态的保存与恢复、计数与日志（`VideoCore.cpp` 的 `VideoCoreNativeCopy`）。
  - 两个接口的接线：D3D11（建解码器按 `CodecHomeUnit` 取主上下文、提交缓冲的旧格式落点、两个回调）与 D3D9 的 DXVA2（同三条，见 [../dxva2/decode/design.md](../../dxva2/decode/design.md) 的"旧格式的接入"）。
  - 能力表的旧格式事实：主上下文单元、可用性（只看本单元有节点）、`ConfigBitstreamRaw`、缓冲类型与大小、尺寸界（`VideoCaps.h`）；六行报出与否随可用性判定。
- 不负责：
  - 寄存器库与写表算式（`src/rockchip/vcodec/`，[解码寄存器库](../../decode-regs/README.md)）。
  - JPEG（rkjpegd）解码，见 [JPEG 解码](../jpeg/README.md)。
  - D3D12 的解码接线（未写；能力计划经公共层同一份，VDPU121 没有节点时六行不进 D3D12 的报出集合）。
  - 探针的 `-d3d11legacy`、`-d3d9mpeg2`、`-d3d9mpeg1`、`-d3d9mpeg4`、`-d3d9vp8`、`-d3d11mf`、`-d3d9mf` 组（[解码探针](../../testing/vdecprobe/README.md)）。

## 代码位置

mesa 树（`mesa/src/` 下）的文件清单：

| 文件 | 内容 |
|---|---|
| `rockchip/vcore/VideoLegacyState.h` | 解码器状态纯逻辑：`LegacyBufferSetRule`、`MpegPicInfo`、`Mpeg4PicInfo`、`Vp8PicInfo`、表面表写入与清项、"等关键帧"（`LegacyAdmit`）、块大小（`LegacyBlockSizes`）、组库输入（`PrepareMpeg2Build`、`PrepareMpeg4Build`、`PrepareVp8Build`）、VDPU121 复位窗口内延迟完成的计数判定（`LegacyV121JobJudge`） |
| `rockchip/vcore/VideoLegacyState_test.cpp` | 上一行的单测（测名 `d3d10umd_video_legacy_state`） |
| `rockchip/vcore/vcore_decode_legacy_test.cpp` | 公共层旧格式一段的单测（测名 `rkvcore_decode_legacy`，与 `rkvcore_decode` 共用测试头 `vcore_decode_test.h`） |
| `rockchip/vcore/vcore_decode.h`、`vcore_decode.cpp`、`vcore_decode_priv.h`、`vcore_decode_legacy.cpp` | 公共层（结束帧在 `vcore_decode_legacy.cpp`，`CoreLegacy` 在私有头 `vcore_decode_priv.h`，其余在 `vcore_decode.cpp`）：`CoreLegacy` 状态、建立与释放、按表面号懒建的原生缓冲（`VideoCoreDecLegacyNativeFor`）、按号清项（`VideoCoreDecLegacyForget`）、堆大小上界、旧格式结束帧（`core_end_frame_legacy`）与复位窗口延迟完成的原位补提、回调表的两个拷贝项（`VideoCoreFrameSink::native_copy`、`block_copy`）与 VDPU121 计数采样接点（`VideoCoreOps::v121_counts`） |
| `rockchip/vcore/VideoNativeState.h`、`VideoNativeState_test.cpp` | 原生布局的线性字节下标、CPU 参照取样、两次绘制的规划与源大小核对（测名 `d3d10umd_video_native_state`） |
| `gallium/frontends/d3d10umd/video/VideoNativeNir.h`、`VideoNativeNir_test.c` | 亮度与色度两个片段着色器变体（texel buffer 的 `txf`，Pitch 与 ChromaOffset 经 0 号常量缓冲）（测名 `d3d10umd_video_native_nir`） |
| `gallium/frontends/d3d10umd/video/VideoCore.h`、`VideoCore.cpp`、`VideoCoreDecodeOps.cpp`、`VideoKmod.h` | 3D 上下文上的拷贝（`VideoCoreNativeCopy`、`VideoCoreNativeDestroy`、状态对象与计数）与 VDPU121 计数采样接点的前端接线 |
| `panfrost/lib/kmod/pan_wddm_kmod_video.h`、`pan_wddm_kmod_video.c` | 经 `0xE08` `VIDEO_STATE` 读取 VDPU121 段的七项作业计数快照（`pan_wddm_kmod_video_v121_counts_read`）与版本核对纯函数（测名 `pan_wddm_kmod_video`） |
| `gallium/frontends/d3d10umd/video/VideoDecoder.cpp`、`VideoSubmit.cpp` | D3D11 一侧：建解码器主上下文按 `CodecHomeUnit`、提交状态按格式的落点、输出视图层的平面别名、两个回调的实现、销毁输出视图按号清 |
| `gallium/frontends/d3d10umd/video/VideoResource.cpp` | D3D11 一侧：按层另导的单层平面别名（`VideoResourceLayerPlanes`） |
| `gallium/frontends/d3d10umd/video/D3D9VideoDecode.cpp`、`D3D9VideoState.h`、`D3D9VideoResource.cpp` | D3D9 一侧：建解码设备主上下文按 `CodecHomeUnit`、执行受理与拷贝按编码格式、结束帧按格式分派、两个回调的实现、解码目标的按层平面别名（`D3D9VideoResourceNativePlanes`）、解码目标销毁按号清 |
| `rockchip/vcore/VideoCaps.h`、`VideoCaps_test.cpp` | 能力表的旧格式事实：`CodecHomeUnit`、`CodecNodeAvailable` 的两支、`ConfigBitstreamRaw`、缓冲类型与大小、尺寸界；六行的 `libReady` 与报出次序 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[视频前端公共层](../core/README.md)（`VID-D11V-CORE`）
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[JPEG 解码](../jpeg/README.md)（`VID-D11V-JPEG`）、[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：设计（机制与取舍）。
- [reference.md](reference.md)：日志、计数与排查。
- [testing.md](testing.md)：单测覆盖与开发板判据。
