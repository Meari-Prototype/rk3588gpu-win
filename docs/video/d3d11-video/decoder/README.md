---
id: VID-D11V-DEC
title: 解码器与输出视图
paths:
  - mesa:src/rockchip/vcore/VideoDecoderState.h
  - mesa:src/rockchip/vcore/VideoAv1State.h
  - mesa:src/rockchip/vcore/VideoDecoderState_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoDecoder.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoSubmit.cpp
  - mesa:src/rockchip/vcore/VideoVp9State.h
  - mesa:src/rockchip/vcore/VideoVp9State_test.cpp
  - mesa:src/rockchip/vcore/VideoHevcState.h
  - mesa:src/rockchip/vcore/VideoHevcState_test.cpp
  - mesa:src/rockchip/vcore/VideoAv1State_test.cpp
  - mesa:src/rockchip/vcore/vcore_decode.h
  - mesa:src/rockchip/vcore/vcore_decode.cpp
  - mesa:src/rockchip/vcore/vcore_decode_endframe.cpp
  - mesa:src/rockchip/vcore/vcore_decode_h264.cpp
  - mesa:src/rockchip/vcore/vcore_decode_hevc.cpp
  - mesa:src/rockchip/vcore/vcore_decode_vp9.cpp
  - mesa:src/rockchip/vcore/vcore_decode_av1.cpp
---
# 解码器与输出视图

解码器建毁、输出视图、纹理数组片与参考表面跟踪。

- 文档状态：现状。已就位：`VideoDecoderState.h` 的表面号表（记入、查回、清项、提交标记）、由表与本帧图像参数构造库的 128 项表面表（缺项与无效参考的原因）、作业槽环的选槽与回收、一帧缓冲集合的核对（见 [解码器状态的设计](design.md)）；解码器的建与毁；解码器输出视图、表面的 32 位地址与每号一块的 colmv；开始帧与提交缓冲；结束帧与写表；VP9 与 AV1 的解码器建毁（AV1 另有节点 2 的视频上下文、每纹理号的内部参考表面与 CDF 副本，判定在 `VideoAv1State.h`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->
