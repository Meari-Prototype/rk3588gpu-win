---
id: VID-D11V-B10
title: 10 位输出
paths:
  - mesa:src/rockchip/vcore/VideoB10State.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoB10Nir.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCore.h
  - mesa:src/rockchip/vcore/VideoFormat.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCore.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoSubmit.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoB10.cpp
---
# 10 位输出

VDPU381 的 10 位解码结果只有 RK 紧凑 10 位，D3D11 的 HEVC Main10 与 VP9 profile 2 要 P010。驱动让解码单元写进 P010 解码纹理每层末尾的紧凑区，每帧解完在设备的 3D 上下文上用片元着色器把紧凑区转成 P010。

- P010 解码纹理每层的紧凑区与 `BIND_DECODER` 收 P010（布局见 [视频格式资源接口参考](../formats/reference.md)）；纯逻辑与 CPU 参照拆包（`VideoB10State.h`）；转换片元着色器的 NIR（`VideoB10Nir.h`）与转换的公共层（`VideoCore.h` 的 `VideoCoreB10Convert`：两次绘制、状态对象、画前画后的状态保存与还原）；同步；解码路径的公共入口（`VideoB10TargetPlanes`）与 D3D11 的转换入口（`VideoB10ConvertAfterDecode`）；HEVC Main10 与 VP9 profile 2 的结束帧经共用的收尾入口调用它们，能力表对这两个 profile 只报 P010。开发板结果见 [10 位输出的测试](testing.md)。设计见 [10 位输出的设计](design.md)，接口见 [10 位输出接口参考](reference.md)，测试见 [10 位输出的测试](testing.md)。

## 职责

- P010 解码纹理的紧凑区：位置、行距与位深，交给解码寄存器库作输出与参考地址。
- 每帧解完把紧凑区转成 P010 的两个平面：10 位源写 `v << 6`，8 位源（HEVC Main10 解码器收到 8 位码流时紧凑区按 NV12 写）写 `v << 8`。
- 转换前后应用的 pipe 状态完全还原；同步：3D 等视频，CPU 访问 P010 前等 3D。

## 边界

- 布局公式归视频格式资源（`VID-D11V-FMT`，`VideoFormatLayout.h`）。
- 能力表与按 profile 报 P010 归能力（`VID-D11V-CAPS`）；HEVC 与 VP9 的结束帧归提交（`VID-D11V-SUB`），它们调用本模块的入口。
- AV1 的 10 位输出由后处理器直出 P010，不经本模块。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->
