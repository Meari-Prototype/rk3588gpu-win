---
id: VID-D11V-SUB
title: 帧提交与同步
paths:
  - mesa:src/rockchip/vcore/vcore_decode.h
  - mesa:src/rockchip/vcore/vcore_decode.cpp
  - mesa:src/rockchip/vcore/vcore_decode_endframe.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCore.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCore.cpp
  - mesa:src/rockchip/vcore/vcore_state.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCoreVp.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCoreVp.cpp
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_video_core.c
  - mesa:src/gallium/frontends/d3d10umd/video/VideoKmod.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoDecoder.cpp
  - mesa:src/gallium/drivers/panfrost/pan_wddm_video.c
  - mesa:src/gallium/drivers/panfrost/pan_wddm_video.h
---
# 帧提交与同步

开始帧、提交缓冲、结束帧；调寄存器库，经视频上下文提交，与 3D 上下文用监视栅栏同步。

- 开始帧（接输出视图、拒内容密钥与未结束的上一帧、选作业槽）、三个提交缓冲入口（描述归一、加密通路与越界拒绝、四类缓冲的复制与记账）与结束帧（复核缓冲集合、更新表面号表、出写表、经视频上下文提交）已就位；三个方向的同步与设备丢失的两路判定也已完成；VP9 与 AV1 的结束帧按格式分流，AV1 提交到节点 2 并接力到节点 1 的视频栅栏，见 [帧提交与同步的设计](design.md)。开发板结果见 [帧提交与同步的测试](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->
