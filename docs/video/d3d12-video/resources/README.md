---
id: VID-D12V-RES
title: 视频资源
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_res.c
  - mesa:src/panfrost/d3d12/d3d12_video_backend.h
  - mesa:src/panfrost/d3d12/d3d12_video_res_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_video_enc_layout.h
  - mesa:src/panfrost/d3d12/d3d12_format_support.c
  - mesa:src/panfrost/d3d12/d3d12_video_caps.c
  - mesa:src/panfrost/d3d12/d3d12_texture_rules.h
  - mesa:src/panfrost/d3d12/d3d12_layout_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_texture_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_heap.c
  - mesa:src/rockchip/vcore/VideoFormat.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_image.c
  - mesa:src/panfrost/vulkan/panvk_image.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_texture.h
  - mesa:src/rockchip/vcore/VideoFormatLayout.h
  - mesa:src/panfrost/d3d12/d3d12_video_res.h
---
# 视频资源

四种视频格式进 D3D12 资源模型：NV12 与 P010 每张纹理建成一个两平面的线性多平面图像，YUY2 与 AYUV 建成单平面的线性图像（平面 0 的取样别名），行距、平面偏移与层距按公共层的布局公式定，建成后与 PanVK 交回的子资源布局逐项核对；平面视图与平面拷贝可用；格式支持按三类判定报视频位；带只供参考标志的解码与编码资源可以建出；堆的分配按需映射成 32 位视频地址。

## 职责

- 负责：视频格式（NV12、P010、YUY2、AYUV）的纹理描述限制、布局、建图像参数、建成后核对与布局行；两个只供参考标志的受理与校验；格式支持里视频位的判定。
- 负责：三种视频纹理（普通、解码只供参考、编码只供参考）的布局查询（`d3d12_video_res_layout_get`）。解码、编码与视频处理的模块按它取参考帧与输出面的地址。
- 负责：堆的 32 位视频地址（`d3d12_heap_video_va32` 与 `d3d12_video_res_va32`）：映射按堆缓存，资源的地址是堆的映射加自己在堆里的偏移。
- 不负责：平面构成、布局公式与视图兼容表，归[视频前端公共层](../../d3d11-video/core/README.md)（`VID-D11V-CORE`）：布局公式在 `VideoFormatLayout.h`，平面构成与视图兼容表在 `VideoFormat.h`；本模块不另写一份。
- 不负责：三类视频的报出判定，归[D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）；格式支持的视频位读它的判定（`d3d12_video_caps_classes`）。
- 不负责：格式表、建图像参数的通用换算、视图与拷贝的通用规则，归[格式表](../../../d3d12/textures/formats/README.md)（`D12-TEX-FMT`）、[纹理布局](../../../d3d12/textures/layouts/README.md)（`D12-TEX-LAYT`）、[纹理视图](../../../d3d12/textures/texture-views/README.md)（`D12-TEX-TVIEW`）与[纹理拷贝](../../../d3d12/draw/texture-copy/README.md)（`D12-DRAW-TCOPY`）；本模块在那些文档里各有一节。
- 不负责：堆对象的建立与拆除、后端表的接线，归[堆](../../../d3d12/memory/heaps/README.md)（`D12-MEM-HEAP`）与[内部接口](../../../d3d12/backend/internal-api/README.md)（`D12-PVK-API`）；本模块只加映射的缓存与解映射的次序、视频子表两项。
- 不负责：视频命令（解码、处理、编码）的提交与执行；32 位地址的用者（解码的码流、输出与参考，编码的输入、重建帧与码流）是那些模块。
- 不负责：探针，归[D3D12 视频探针](../../testing/d3d12probe-video/README.md)（`VID-TEST-D12V`）的 `-vres` 一组。

## 代码位置

代码在 mesa 的 `src/panfrost/d3d12/`（公共层的部分在 `src/rockchip/vcore/`）。

| 文件 | 内容 |
|---|---|
| `d3d12_video_res.c`、`.h` | 布局的填法与查询、种类的名字、资源的 32 位视频地址 |
| `d3d12_video_backend.h` | 后端表的视频子表：`map32` 与 `unmap32` 两项的调用条件与返回码 |
| `d3d12_video_res_panvk.c` | 视频子表的 PanVK 实现：经内核映射与解映射、按设备的视频命令缓冲 |
| `d3d12_video_enc_layout.h` | 重建帧一层的字节数（编码只供参考资源的层大小取大者之一） |
| `d3d12_format.c`、`.h` | 四种视频格式的判定（`d3d12_format_is_video`、`d3d12_format_is_video_planar`）与视图格式读哪个平面（`d3d12_format_video_plane`） |
| `d3d12_format_support.c`、`.h` | 格式支持的视频位（`d3d12_format_support_video_bits`）与平面视图格式特性的并入 |
| `d3d12_video_caps.c`、`.h` | 三类判定的对外入口（`d3d12_video_caps_classes`） |
| `d3d12_texture_rules.h` | 视频格式的描述限制与两个只供参考标志的校验 |
| `d3d12_layout_rules.h` | 视频格式的建图像参数（`d3d12_layout_rules_video_params`，打包格式的图像是平面 0 的取样别名）与对齐、分配信息的视频分支 |
| `d3d12_texture.c` | 建立入口的视频分支：分配大小、建成后按平面核对、布局记进纹理对象、布局行 |
| `d3d12_texture_panvk.c` | 显式修饰符转交成各平面的 `VkSubresourceLayout` |
| `d3d12_heap.c`、`.h` | 堆的 32 位视频地址缓存（`d3d12_heap_video_va32`）与拆堆时解映射 |
| `src/rockchip/vcore/VideoFormatLayout.h` | 公共层的布局公式（`vfmtComputeD3d12Layout`） |
| `src/panfrost/vulkan/panvk_d3d12_image.c`、`panvk_image.c`、`panvk_d3d12.h`、`panvk_d3d12_api_texture.h` | PanVK 一侧的视频线性掩码：参数与形状核对、显式层距（掩码位 `PANVK_D3D12_IMAGE_LAYOUT_MASK_VIDEO_LINEAR` 与线性掩码的拒绝计数在纹理子头 `panvk_d3d12_api_texture.h`，`panvk_d3d12.h` 包含它） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[D3D12 视频接口](../ddi/README.md)（`VID-D12V-DDI`）
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：[视频队列与执行](../queue/README.md)（`VID-D12V-QUE`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：走视频路线的格式、描述限制、布局、建图像与建成后核对、格式支持的视频位与普通位、两种只供参考的资源、32 位映射、设计选择。
- [platform.md](platform.md)：平面子资源与 Tier 1 的规则原文、编码重建帧的要求、运行时交出视频设备的条件、vkd3d-proton 的平面格式做法。
- [reference.md](reference.md)：布局行与各拒绝行的原文、视频位表、期望布局表、对外函数与结构的清单。
- [testing.md](testing.md)：单测的覆盖、`-vres` 的用法与判据、开发板步骤、验证记录。
