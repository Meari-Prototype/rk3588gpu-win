---
id: VID-D11V-JPEG
title: JPEG 解码
paths:
  - mesa:src/rockchip/vcore/VideoJpegState.h
  - mesa:src/rockchip/vcore/VideoCaps.h
  - mesa:src/rockchip/vcore/VideoDecoderState.h
  - mesa:src/rockchip/vcore/vcore_decode.cpp
  - mesa:src/rockchip/vcore/vcore_decode_jpeg.cpp
  - mesa:src/rockchip/vcore/vcore_decode.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoDecoder.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoSubmit.cpp
  - mesa:src/rockchip/vcore/VideoJpegState_test.cpp
  - mesa:src/rockchip/vcore/vcore_decode_jpeg_test.cpp
---
# JPEG 解码

rkjpegd 的六个 MJPEG/JPEG profile：霍夫曼表缓冲，直接写 NV12 与 YUY2，4:0:0 的色度填充。

## 职责

- 负责：六个解码 profile 的解码接入，即 `MJPEG_VLD_420`、`MJPEG_VLD_422`、`MJPEG_VLD_444`、`JPEG_VLD_420`、`JPEG_VLD_422`、`JPEG_VLD_444`，以及能力表表尾对应六行的取值：GUID、四类缓冲、尺寸界 16～4096 与码流的上界。
- 负责：一帧的缓冲集合规则：图像参数、量化矩阵、霍夫曼表与码流四类；量化矩阵与霍夫曼表可缺，带了至多一份；本格式没有片控制缓冲，带了按不收的类型拒绝（`JpegBufferSetRule`）。
- 负责：由解码 profile 定采样格式，不信图像参数；按输出目标的地址、行距与格式填库的四项输出描述并先核对齐；填组库输入（`JpegSampling`、`JpegOutputDesc`、`PrepareJpegBuild`）。
- 负责：建解码器的四个作业槽与结束帧的次序；4:0:0 图的色度平面在提交之前经 3D 上下文填成 `0x80`。
- 负责：D3D11 一侧的接线：收缓冲（霍夫曼表按 DDI 类型 10 收，片控制按不收的类型拒绝）、输出视图收 NV12 与 YUY2、输出目标与按单元的栅栏。
- 不负责：rkjpegd 的寄存器映像、写表校验与量化表、霍夫曼表的算式，归[解码寄存器库 › JPEG](../../decode-regs/jpeg/README.md)（`VID-REG-JPEG`）。
- 不负责：解码器公共层的作业槽、CPU 映射、同步与收尾的通用部分，归[视频前端公共层](../core/README.md)（`VID-D11V-CORE`）。
- 不负责：能力表的报出规则、开关读取与能力汇总行，归[函数表与能力](../caps/README.md)（`VID-D11V-CAPS`）；本模块只给表尾六行的取值。
- 不负责：系统组件（相机管线、Media Foundation、WIC）是否经这些 profile 解码，见 [平台事实](platform.md)。

## 代码位置

代码在 mesa 源码树（`rk3588gpu` 分支）：纯逻辑与解码器公共层在 `src/rockchip/vcore/`，D3D11 的接线在 `src/gallium/frontends/d3d10umd/`。

| 文件 | 内容 |
|---|---|
| `src/rockchip/vcore/VideoJpegState.h` | 纯逻辑：缓冲集合规则 `JpegBufferSetRule`、采样 `JpegSampling`、输出描述 `JpegOutputDesc`、组库输入 `PrepareJpegBuild`、落点容量 `JpegSubmitBufferCapacity` |
| `src/rockchip/vcore/VideoCaps.h` | 表尾六个 profile 行：GUID、四类缓冲、尺寸界 16～4096、码流按 4096 × 4096 的固定上界 |
| `src/rockchip/vcore/VideoDecoderState.h` | 共用的缓冲集合核对 `CheckBufferSet`，与规则里本格式另用的 `huffSize`、`noSlice` 两项 |
| `src/rockchip/vcore/vcore_decode.cpp` | 建解码器 `core_build_jpeg`（四个作业槽各一块码流与一块 4,096 字节辅助块） |
| `src/rockchip/vcore/vcore_decode_jpeg.cpp` | 结束帧 `core_end_frame_jpeg_body`、色度填充的调用 |
| `src/rockchip/vcore/vcore_decode.h` | 回调表 `VideoCoreOps` 的色度填充项 `chroma_fill` |
| `src/gallium/frontends/d3d10umd/video/VideoDecoder.cpp` | 收缓冲：按解码器的格式判类型与落点 |
| `src/gallium/frontends/d3d10umd/video/VideoSubmit.cpp` | 输出视图（NV12 与 YUY2）、输出目标与按单元的栅栏 |
| `src/rockchip/vcore/VideoJpegState_test.cpp`、`src/rockchip/vcore/vcore_decode_jpeg_test.cpp` | 主机单测，见 [测试](testing.md) |

- 来源与许可：按 MIT 新写。

## 设计

一帧解码的四件事（采样格式、缓冲集合、输出描述、组库输入）都在纯逻辑头里判定，拒绝时只交出字段名与取值。输出直接写应用表面，没有私有原生缓冲、表面号与参考帧，也没有跨帧状态，每帧独立。色度填充排在 `sync_before` 之前，使填充先于视频作业执行。

- 判定值与取值：见[参考](reference.md)。
- 规则与理由、设计选择：见[设计](design.md)。
- 六个 profile 与系统组件之间的事实：见[平台事实](platform.md)。

## 接口与开关

| 名称 | 类别 | 取值与缺省值 | 生效时机 | 说明 |
|---|---|---|---|---|
| `VideoJpeg` | 注册表开关 | `REG_DWORD`；0 = 不为 rkjpegd 上电（缺省值），1 = 上电；取值 2 被写回 0 | 下一次 D0 | rkjpegd 上电后节点元数据里出现 `RKJPEGD` 节点，六个 profile 才报出；见[注册表参考](../../../kmd/diagnostics/registry/reference.md) |
| 六个解码 profile | 接口 | `D3D11_DECODER_PROFILE_MJPEG_VLD_*` 与 `_JPEG_VLD_*` 的 GUID | 应用查询解码能力时（`GetVideoDecoderProfile`） | 六行排在表的末尾；4:2:2 的两行另报 YUY2 作第二种输出 |
| `video: EndFrame jpeg …` | 日志行 | — | 每帧结束帧 | 完成、拒绝与失败各行的原文见[参考](reference.md)第 6 节 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `d3d10umd_video_jpeg_state` | 规则、缓冲集合、采样、输出描述的布局、组库输入 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target d3d10umd_video_jpeg_state_test` |
| L2 | `rkvcore_decode_jpeg` | 建块与结束帧的次序，含 JPEG 一帧、缺色度填充回调的拒绝与填充回调的次数 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target rkvcore_decode_jpeg_test` |
| L3 | `vdecprobe-arm64.exe -d3d11caps -d3d11jpeg` | 十四项：经 D3D11 解十张图与两种输出，读回与直接提交逐字节相同 | 见[解码探针的测试](../../testing/vdecprobe/testing.md) |

两组的构建与运行步骤、判据与开发板上的读法见[测试](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[旧格式解码](../legacy/README.md)（`VID-D11V-LEGCY`）
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块的职责、代码位置、接口与开关、验证。
- [design.md](design.md)：解码器状态、公共层的块与结束帧、D3D11 的接线、设计选择。
- [reference.md](reference.md)：缓冲规则与结构大小、六个 profile 的采样与输出、输出的布局与对齐要求、库的原因码、组库输入的取值、日志行。
- [platform.md](platform.md)：六个 profile 与系统组件之间的事实，电脑上查明的系统解码器行为，开发板上的读法。
- [testing.md](testing.md)：电脑上的单测与开发板上的判据。
