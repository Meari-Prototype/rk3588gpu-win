# 视频资源的参考

本文件写视频纹理的布局行与各拒绝行的原文、格式支持的视频位表、期望布局表，以及对外函数与结构的清单。设计与依据见 [design.md](design.md) 与 [platform.md](platform.md)。

## 布局行

每张视频纹理建成时写一行：

```
video texture <资源指针> format=<NV12|P010|YUY2|AYUV> <宽>x<高> layers=<层数> kind=<plain|decode-ref|encode-ref> row_pitch=<字节> aligned_height=<行数> plane1_offset=<字节> slice=<字节> array_stride=<字节> total=<字节>
```

编码只供参考的纹理（`kind=encode-ref`）在末尾多一段 `recon_slice=<字节>`。字段含义：

| 字段 | 含义 |
|---|---|
| `format`、`<宽>x<高>`、`layers` | 描述里的格式、宽高与数组层数 |
| `kind` | 种类：`plain` 是普通纹理，`decode-ref` 是解码只供参考，`encode-ref` 是编码只供参考（`D3D12_VIDEO_RES_KIND_*`） |
| `row_pitch` | 各平面共用的行距 |
| `aligned_height` | 布局用的对齐高度（`align(Height, 64)`） |
| `plane1_offset` | 平面 1（色度）在层内的起点，等于亮度平面的字节数；打包格式（YUY2、AYUV）没有平面 1，写 0 |
| `slice` | 一层的字节数；`encode-ref` 是公共层层大小与重建帧字节数的较大者 |
| `array_stride` | 层距；单层为 0 |
| `total` | 整份分配的字节数（层距乘层数，单层就是一层） |
| `recon_slice` | 重建帧一层的字节数；只对 `encode-ref` 写出 |

每个（格式、宽高、层数、种类）组合只写第一次，之后只计数：同一部影片每帧建一张同尺寸的纹理时不会占满日志。上板按这一行与期望布局表逐项比对。

32 位映射的行：

| 日志行（原文） | 含义 |
|---|---|
| `d3d12_heap_video_va32: heap <堆> hAllocation=0x<句柄> mapped <字节> at 32-bit video address 0x<地址>` | 一个堆第一次映射成功；地址 4 GiB 以内 |
| `d3d12_heap_video_va32: mapping heap <堆> hAllocation=0x<句柄> bytes=<字节> to a 32-bit video address failed (HRESULT 0x<码>)` | 映射失败；不缓存，下一次调用重试 |
| `d3d12_heap_video_va32: this build has no video map backend, heap <堆> hAllocation=0x<句柄> gets no 32-bit video address` | 后端没有视频子表；回 `E_FAIL` |
| `d3d12_video_res_va32: heap <堆> video address 0x<地址> plus the offset 0x<偏移> of resource <资源> exceeds 32 bits, return E_INVALIDARG (0x80070057)` | 堆的映射加资源的偏移越出 32 位 |
| `pfnDestroyHeapAndResource: this build has no video unmap backend, the 32-bit video address 0x<地址> of heap <堆> is not unmapped` | 拆堆时后端没有解映射一项 |

## 拒绝行

各拒绝写对象（描述、格式、宽高与标志）与字段的原值，同一原因只写第一次。拒绝一律回 `E_INVALIDARG`，行首是入口名。

| 拒绝（原文片段） | 出现条件 |
|---|---|
| `a video texture is 2D` / `has 1 mip level (0 means the full chain)` / `is single-sampled` | 描述限制：类型、mip 级数、采样数（四种视频格式同一组） |
| `is odd: a video format has an even width` / `an even height` | 宽或高为奇数；按子采样核对——4:2:0 宽高都核、4:2:2（YUY2）只核宽、4:4:4（AYUV）不核 |
| `is not UNDEFINED or ROW_MAJOR: a video texture is row-major (its layout is fixed by the driver)` | 视频格式的 `Layout` 不是 `UNDEFINED` 或 `ROW_MAJOR`（建立入口的通用 `Layout` 一段先按原值拒绝两种 64 KiB 平铺与设备自选布局） |
| `a video texture has no depth-stencil flag` | 带深度模板位 |
| `combines the video decode and the video encode reference-only flags` | 两个只供参考标志同给 |
| `the video decode reference-only flag is only supported on NV12 and P010` / `the video encode reference-only flag is only supported on NV12` | 只供参考的格式界 |
| `a video decode reference-only texture has no ALLOW_RENDER_TARGET flag`（编码的同形行） | 只供参考的资源带渲染目标位 |
| `a video decode reference-only texture has no ALLOW_UNORDERED_ACCESS flag`（编码的同形行） | 只供参考的资源带 UAV 位 |
| `a video decode reference-only texture has no SIMULTANEOUS_ACCESS flag`（编码的同形行） | 只供参考的资源带同时访问位 |
| `the encoder library rejects this size for the recon frame: ... reason=<短名> (code <号>)` | 编码库不接受这个宽高（尺寸界、行距）；建立入口回 `E_INVALIDARG`，分配信息入口把大小写 `UINT64_MAX` |
| `a video planar texture needs the image subresource and destroy backends, this build has ...` | 后端缺子资源或销毁一项；回 `E_FAIL` |

建成后核对不符的行（回 `E_FAIL`，拆掉刚建的图像）：

| 拒绝（原文片段） | 出现条件 |
|---|---|
| `querying the layout of video texture plane <n> failed`（另有一行 `layer 1`） | 取 PanVK 的子资源布局失败 |
| `the video layout of format <号>, <宽>x<高> cannot be produced: plane <n> offset is <值>, the layout asks <值>` | 平面偏移不一致 |
| `... plane <n> row pitch is <值>, the layout asks <值>` | 行距不一致 |
| `... plane <n> layer pitch is <值>, the layout asks <值>` | 层距不一致 |
| `... plane <n> layer 1 offset is <值>, the layout asks <值>` | 第 1 层的偏移不一致 |

## 视频位表

`pfnCheckFormatSupport` 的四个视频位按本设备的三类判定给出（`d3d12_format_support_video_bits`）。D3D11 与 D3D12 共有的三位取值相同（WDK 头的 `D3D12DDI_FORMAT_SUPPORT_*` 与公共层的 `VfmtSupportBits`，单测按同一个数核对）。

| 格式 | `DECODER_OUTPUT` 0x20 | `VIDEO_PROCESSOR_INPUT` 0x80 | `VIDEO_PROCESSOR_OUTPUT` 0x40 | `VIDEO_ENCODER` 0x1000 |
|---|---|---|---|---|
| NV12 | 报出解码时 | 报出处理时 | 报出处理时 | 报出编码时 |
| P010 | 报出解码时 | 报出处理时 | 不报 | 不报 |
| YUY2 | 报出解码且报出 JPEG 4:2:2 两行之一时 | 报出处理时 | 不报 | 不报 |
| AYUV | 不报 | 报出处理时 | 不报 | 不报 |
| R16G16B16A16_FLOAT、R10G10B10A2_UNORM、R8G8B8A8_UNORM、B8G8R8A8_UNORM、B8G8R8X8_UNORM | 不报 | 报出处理时 | 报出处理时 | 不报 |
| 其余格式 | 不报 | 不报 | 不报 | 不报 |

- 解码输出位与视频处理两位分别取公共层的单一入口：`vfmtIsDecoderOutputForDevice` 的两个实参取三类判定的 `decode_reported` 与 `decode_yuy2_reported`（后者是"本设备报出了收 YUY2 的解码 profile"，仅 MJPEG/JPEG 4:2:2 两行），与 `vcore_c_vp_format_support_bits`（视频处理格式表）。三个类别均未报告的设备上视频位全为 0；解码报出而 JPEG 4:2:2 不报时 YUY2 不带解码输出位。
- `CAPTURE` 位不报。普通位（采样、渲染目标等）不含视频位，两处按位或；NV12 与 P010 的普通位另并进各平面视图格式的图像特性。

## 期望布局表

`vfmtComputeD3d12Layout` 对四种格式、七种尺寸的取值（单层）：

| 格式 | 尺寸 | 行距 | 对齐高度 | 平面 1 偏移 | 层大小 |
|---|---|---|---|---|---|
| NV12 | 64×64 | 256 | 64 | 16384 | 24576 |
| NV12 | 176×144 | 256 | 192 | 49152 | 73728 |
| NV12 | 320×240 | 512 | 256 | 131072 | 196608 |
| NV12 | 1920×1080 | 2048 | 1088 | 2228224 | 3342336 |
| NV12 | 4096×2304 | 4096 | 2304 | 9437184 | 14155776 |
| P010 | 64×64 | 256 | 64 | 16384 | 24576 |
| P010 | 176×144 | 512 | 192 | 98304 | 147456 |
| P010 | 1920×1080 | 3840 | 1088 | 4177920 | 6266880 |
| P010 | 3840×2160 | 7680 | 2176 | 16711680 | 25067520 |
| YUY2 | 64×64 | 256 | 64 | 0 | 16384 |
| YUY2 | 1920×1080 | 3840 | 1088 | 0 | 4177920 |
| AYUV | 64×64 | 256 | 64 | 0 | 16384 |
| AYUV | 1920×1080 | 7680 | 1088 | 0 | 8355840 |

三层的层距等于层大小，总大小是层大小的 3 倍；单层的层距为 0。1280×720 与 320×240 的取值同公式推出（NV12 行距 1280 与 512，P010 行距 2560 与 768，YUY2 行距 2560 与 640，AYUV 行距 5120 与 1280）。打包格式只有平面 0（行距 = `align(宽 × 每像素字节, 256)`：YUY2 每像素 2 字节、AYUV 每像素 4 字节），平面 1 偏移写 0。上板时布局行与这张表逐项比。

## 函数与结构

对外的函数与结构（mesa 的 `src/panfrost/d3d12/`，公共层在 `src/rockchip/vcore/`）：

| 名字 | 位置 | 内容 |
|---|---|---|
| `D3D12_VIDEO_RES_KIND_PLAIN`、`_DECODE_REF`、`_ENCODE_REF` | `d3d12_video_res.h` | 三种种类的取值；建立入口按描述里的两个只供参考标志定 |
| `struct d3d12_video_res_layout` | 同上 | 一张视频纹理建出时的布局：格式、宽高、层数、种类、行距、对齐高度、两个平面偏移、层大小、层距（单层 0）、总大小与重建帧字节数 |
| `d3d12_video_res_layer_bytes(slice, recon)` | 同上 | 一层的字节数：公共层层大小与重建帧区取大者 |
| `struct d3d12_video_res_cache` | 同上 | 纹理对象记下的派生量；`d3d12_video_res_cache_set` 填 |
| `d3d12_video_res_layout_fill(format, w, h, layers, kind, out)` | `d3d12_video_res.c` | 按公共层布局填一份（两平面的与单平面打包的视频格式都收）；编码只供参考另求重建帧字节数，库拒绝宽高时回假 |
| `d3d12_video_res_layout_get(resource, out)` | 同上 | 一张建出的纹理记下的布局；不是视频格式或没建出时回假；只读，不加锁 |
| `d3d12_video_res_kind_name(kind)` | 同上 | 种类的名字（`plain`、`decode-ref`、`encode-ref`） |
| `d3d12_video_res_va32(dev, resource, out_va)` | 同上 | 资源的 32 位视频地址 = 所在堆的映射加自己在堆里的偏移 |
| `d3d12_heap_video_va32(dev, heap, out_va)` | `d3d12_heap.h` | 堆的 32 位视频地址：第一次被要时映射一次并缓存 |
| `struct d3d12_video_backend` | `d3d12_video_backend.h` | 后端表的视频子表：`map32` 与 `unmap32` 两项；装在设备后端表的 `video` 一项 |
| `d3d12_panvk_video_cmdbuf_destroy(dev)` | 同上 | 释放设备的视频命令缓冲（拆物理设备之前调用） |
| `d3d12_video_enc_recon_slice_bytes(w, h, out)` | `d3d12_video_enc_layout.h` | 重建帧一层的字节数；库拒绝宽高时回原因码 |
| `d3d12_format_is_video(format)` | `d3d12_format.h` | 是不是视频格式（NV12、P010、YUY2、AYUV 四种；两平面的与单平面打包的都算） |
| `d3d12_format_is_video_planar(format)` | `d3d12_format.h` | 是不是两个平面的视频格式（NV12、P010） |
| `d3d12_format_video_plane(format, view)` | 同上 | 这个视图格式读哪个平面（0、1）；不是两平面视频格式或视图格式不在表里时回 -1 |
| `d3d12_format_support_video_bits(format, classes)` | `d3d12_format_support.h` | 一个格式的四个视频位 |
| `d3d12_video_caps_classes(dev, out)` | `d3d12_video_caps.h` | 本设备的三类判定，与 `FEATURE_AREA`、VIDEO 扩展特性同一份 |
| `d3d12_texture_rules_video_planar_valid(desc, err)` | `d3d12_texture_rules.h` | 四种视频格式的描述限制（名字里的 planar 沿用两平面的叫法，单平面打包格式同一组规则） |
| `d3d12_layout_rules_video_params(desc, recon, out)` | `d3d12_layout_rules.h` | 视频格式的建图像参数（含编码只供参考的层距放大；打包格式的图像是平面 0 的取样别名） |
| `vfmtComputeD3d12Layout(info, w, h, layers, out)` | `src/rockchip/vcore/VideoFormatLayout.h` | D3D12 的布局公式（64 行对齐、无紧凑区），与 D3D11 的解码布局同一处公式 |
| `vfmtIsDecoderOutputForDevice(format, decode_reported, yuy2_reported)` | `src/rockchip/vcore/VideoFormat.h` | 判定一种格式在本设备上是否报告 `DECODER_OUTPUT` 位；D3D12 的两个实参取三类判定的 `decode_reported` 与 `decode_yuy2_reported` |
