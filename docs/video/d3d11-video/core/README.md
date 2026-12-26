---
id: VID-D11V-CORE
title: 视频前端公共层
paths:
  - mesa:src/rockchip/vcore/VideoFormat.h
  - mesa:src/rockchip/vcore/VideoDecoderState.h
  - mesa:src/rockchip/vcore/VideoHevcState.h
  - mesa:src/rockchip/vcore/VideoVp9State.h
  - mesa:src/rockchip/vcore/VideoAv1State.h
  - mesa:src/rockchip/vcore/VideoCaps.h
  - mesa:src/rockchip/vcore/VideoProcessorState.h
  - mesa:src/rockchip/vcore/VideoB10State.h
  - mesa:src/rockchip/vcore/vcore_state.h
  - mesa:src/rockchip/vcore/vcore_decode.h
  - mesa:src/rockchip/vcore/vcore_decode.cpp
  - mesa:src/rockchip/vcore/vcore_decode_priv.h
  - mesa:src/rockchip/vcore/vcore_decode_endframe.cpp
  - mesa:src/rockchip/vcore/vcore_decode_test.h
  - mesa:src/rockchip/vcore/vcore_c.h
  - mesa:src/rockchip/vcore/vcore_c.cpp
  - mesa:meson.build
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_video_core.h
  - mesa:src/gallium/frontends/d3d10umd/video/Video.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoInternal.h
  - mesa:src/rockchip/vcore/VideoFormatLayout.h
---
# 视频前端公共层

与 D3D 无关的格式布局、profile 计划、解码组库与视频处理状态，D3D9、D3D11、D3D12 共用。

公共层是一份不认识 D3D 与 gallium 的代码：视频格式的布局与换算、四种编码的解码器跨帧状态、
能力表与 profile 计划、视频处理器状态、10 位输出的紧凑区布局、`0xE08` 的读数与能力汇总行，
另有按接点表工作的解码器公共层，以及一套给 C 前端用的外壳。

三侧这样使用它：

- D3D11 的视频接口（`VideoDecoder.cpp`、`VideoSubmit.cpp`）与 D3D9 的 DXVA2 解码
  （`D3D9VideoDecode.cpp`）各自把 DDI 入参换成本层的输入。判定、建块、组库输入、提交与日志行
  仅有公共层一份（`vcore_decode.cpp`，结束帧按格式分在 `vcore_decode_<格式>.cpp`）；两侧的接点实现在 `VideoCoreDecodeOps.cpp` 里合成一份，每一项
  就是各自那一处 pipe 与 kmod 调用。
- D3D12 的视频前端是 C：按 C 调 `vcore_c.h` 的四组入口，接点表用 `VideoCoreOps`，不必认识
  C++ 对象。
- 三侧读 `0xE08` 与拼能力汇总行都经 `vcore_state.h`，信封、门槛与拼法各仅有一处。

代码在 mesa 源码树的 `src/rockchip/vcore/`（静态库 `rkvcore`）。kmod 视频一层的 C 实现在
`src/panfrost/lib/kmod/pan_wddm_kmod_video_core.c`，接口与口径在本模块的文档里说明。

## 职责

- 负责：三侧共用的纯逻辑（格式布局、四种编码的解码器状态、能力与 profile 计划、视频处理
  状态、`0xE08` 读数、能力汇总行）；按接点表解耦的解码器公共层；给 C 前端的四组外壳；
  kmod 视频一层的 C 实现与它的日志回调口径。
- 不负责：D3D 各版本的 DDI 入口与能力回答（归 D3D11 视频接口的各小模块、D3D12 视频、
  D3D9 视频）；寄存器库的写表构造（归解码寄存器库的各小模块）；kmod 的单步入口与传输表
  （归帧提交与同步及其中的 kmod 一层）；接点表的 D3D 一侧实现（归 D3D11 与 D3D9 的调用点）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `VideoFormat.h` | 视频格式的平面构成、视图格式兼容表、映射起点、拷贝框拆分与格式支持位。 |
| `VideoFormatLayout.h` | 布局公式：`vfmtFillLayout`、`vfmtComputeLayout`、`vfmtComputeD3d12Layout`、`vfmtLayoutWithPitch`。 |
| `VideoDecoderState.h` | 表面号表、库的 128 项表面表、作业槽环、一帧缓冲集合与提交描述。 |
| `VideoHevcState.h`、`VideoVp9State.h`、`VideoAv1State.h` | 三种格式的跨帧状态：缓冲集合、块布局、组库输入与失败后的恢复规则。 |
| `VideoCaps.h` | profile 表、每行报不报的判定、专利开关、节点映射、解码尺寸界与像素率界。 |
| `VideoProcessorState.h` | 视频处理的格式表、能力、滤镜范围、颜色空间对照与格式转换核对。 |
| `VideoB10State.h` | P010 解码纹理紧凑区给解码单元的地址与行距、每层两次绘制的规划、CPU 参照拆包。 |
| `vcore_state.h` | `0xE08` 的请求与读数、能力汇总行的拼法，三侧同一份。 |
| `vcore_decode.h`、`vcore_decode.cpp`、`vcore_decode_priv.h`、`vcore_decode_endframe.cpp` | 解码器公共层：接点表 `VideoCoreOps`、建块与拆、开始帧选作业槽、一帧的收尾；结束帧的入口 `VideoCoreDecEndFrame` 在 `vcore_decode_endframe.cpp`，按格式分派到 `vcore_decode_h264.cpp`、`_hevc.cpp`、`_vp9.cpp`、`_av1.cpp`（[解码器状态](../decoder/README.md)）与 `_legacy.cpp`、`_jpeg.cpp`（[旧格式](../legacy/README.md)、[JPEG](../jpeg/README.md)）；八份共用的跨帧状态、工具与入口原型在私有头 `vcore_decode_priv.h`。 |
| `vcore_c.h`、`vcore_c.cpp` | C 外壳：能力、视频处理、解码器与格式布局四组入口。 |
| `meson.build` | 静态库 `rkvcore`、依赖 `idep_rkvcore` 与 19 个单测的登记（三个公共层单测 `rkvcore_decode`、`rkvcore_decode_legacy`、`rkvcore_decode_jpeg` 共用测试头 `vcore_decode_test.h`）。 |
| `src/panfrost/lib/kmod/pan_wddm_kmod_video_core.h`、`.c` | kmod 视频一层：节点上下文的建与拆、32 位映射、节点间接力、写表提交、CPU 等栅栏。 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[旧格式解码](../legacy/README.md)（`VID-D11V-LEGCY`）、[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块，职责、代码位置与文件清单。
- [design.md](design.md)：库的边界与包含路径、接点表、kmod 的 C 层、日志回调、C 外壳、构建次序与设计选择。
- [reference.md](reference.md)：kmod 的 C 层入口、接点表成员与 C 外壳入口逐项说明。
- [testing.md](testing.md)：单测清单与末行、可执行文件的目录与验证记录。
