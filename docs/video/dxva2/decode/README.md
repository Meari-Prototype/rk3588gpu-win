---
id: VID-D9V-DEC
title: DXVA2 解码
paths:
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoDecode.cpp
  - mesa:src/rockchip/vcore/VideoCaps.h
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoCaps.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoCaps.h
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoState.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCore.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_video_core.c
  - mesa:src/rockchip/vcore/vcore_decode.h
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9Video.h
  - mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoResource.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoSubmit.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCoreDecodeOps.cpp
---
# DXVA2 解码

D3D9 设备函数表的解码项与视频类能力查询。解码设备按 GUID 收 H.264、HEVC、VP9 与 AV1 Main，解码目标可以是 NV12 或 P010；H.264、HEVC 与 VP9 在节点 1（VDPU381）上解码，AV1 在节点 2（VDPU981）上解码，10 位目标（P010）的紧凑区在 3D 上下文上转成 P010 的两个平面。

- 文档状态：现状（解码路径）。设计见 [解码设备与帧的设计](design.md)，测试见 [解码设备与帧的测试](testing.md)；能力与格式见 [解码能力与格式](reference.md)，开发板结果见 testing.md 的验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与适配器](../../../d3d9/loading/README.md)（`D9-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
