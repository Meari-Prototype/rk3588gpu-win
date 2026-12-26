---
id: VID-D11V-FMT
title: 视频格式资源
paths:
  - mesa:src/rockchip/vcore/VideoFormat.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoResource.cpp
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/panfrost/lib/pan_layout.c
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/rockchip/vcore/VideoCaps.h
  - mesa:src/rockchip/vcore/VideoProcessorState.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Format.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCoreVp.cpp
  - mesa:src/panfrost/lib/kmod/pan_kmod.c
  - mesa:src/gallium/drivers/panfrost/pan_bo.c
  - driver/rk_yuv420_layout.h
  - driver/rk_yuv420_vectors.h
  - mesa:src/gallium/frontends/d3d10umd/video/VideoResourceSlot.h
  - mesa:src/rockchip/vcore/VideoFormatLayout.h
---
# 视频格式资源

NV12、P010、YUY2、AYUV 四种视频格式的平面构成、布局公式、视图格式兼容、映射起点与拷贝框拆分；CheckFormatSupport 位。解码缓冲资源。

- 文档状态：现状。已就位：`VideoFormat.h` 的四种格式元信息、视图兼容表、映射参数、拷贝框拆分与格式支持位，`VideoFormatLayout.h` 的布局公式（见 [布局与设计理由](design.md)、[接口参考](reference.md)）；建资源与初始数据的逐平面写入、平面视图、映射与拷贝已进入 `VideoResource.cpp`（`VideoResourceCreate`、`VideoViewResolve`、`VideoResourceMapFillRowDepth`、`VideoResourceCopy`、`VideoResourceCopyRegion`），平面按显式层距导入的路线在 `panfrost_resource_from_handle`（`pan_resource.c`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[解码寄存器库](../../decode-regs/README.md)（`VID-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：[D3D12 视频](../../d3d12-video/README.md)（`VID-D12V`）、[D3D9 视频](../../dxva2/README.md)（`VID-D9V`）
<!-- docs-tree:deps:end -->

## 排障

日志指 D3D 用户态驱动的日志。两项的原理见 [布局与设计理由](design.md) 的"建、毁、共享资源"一节。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 日志有 `video: surface 32-bit map failed (object=video surface field=hAllocation value=0x0 size=… fmt=103 …)`；建解码输出视图失败；开始帧写 `video: BeginFrame FAIL object=video decoder field=outputView.Map …`，一帧也解不出来。 | 解码表面的 `Resource::video` 没有记分配句柄。解码器把表面映射到视频单元一侧的 32 位地址时只读这个字段。建资源时只把句柄写进 `Resource::hAllocation` 的驱动有这个缺陷。 | 看同一进程的 `video: CreateResource #<序号>: … hAllocation=0x…` 一行。没有这一行，是驱动早于记句柄的修复；有这一行且句柄不为 0、映射仍失败时，看失败行的 `field`：`field=alloc` 是映射调用本身失败，不属本项。 | 换用建资源时把句柄同时记进 `Resource::video` 的驱动。修复后日志有 `video: surface mapped …`。 |
| 建带初始数据的 NV12 纹理时进程以 `0xC0000005` 退出（开发板实测：ARM64 与 x86 进程）；x64 进程不退出，色度的内容不是调用方给的数据。 | 驱动按分配的布局（行距按 256 取整、高度按 16 取整）在调用方的缓冲里找色度并决定行数，读到缓冲之外。调用方的缓冲按 `SysMemPitch × Height` 排，64×64、`SysMemPitch` 为 64 时共 6,144 字节，驱动从偏移 16,384 起读。 | 日志最后一条 `video: CreateResource #<序号>: …` 一行里 `init=1`，且 `src-pitch` 小于 `pitch`，或带 `decoder=1` 而高不是 16 的倍数。 | 换用按 `SysMemPitch` 与 `Height` 读初始数据的驱动（`VideoFormat.h` 的 `vfmtInitialDataPlane`）。`SysMemPitch` 为 0 或放不下一行时，驱动拒绝建资源并写 `reject object=video resource initial data field=SysMemPitch value=…`，由调用方改正。 |
