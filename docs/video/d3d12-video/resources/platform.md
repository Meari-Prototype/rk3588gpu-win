# 视频资源的平台事实

本文件写 D3D12 对平面视频格式与只供参考资源的规则原文、运行时交出视频设备的条件，以及参考实现 vkd3d-proton 对平面格式的做法。本模块自己的设计见 [design.md](design.md)。

## 平面子资源

子采样 YCbCr 格式的纹理有平面，每个平面有自己的子资源号。规则的原文 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/subresources.md:54]：

> Sub-sampled YCbCr supports arrays and has planes, but does not support mipmaps.

每个平面有自己的子资源号是 D3D12 相对 D3D11 的变化 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/subresources.md:58]：

> each plane received its own subresource ID

子资源号 = `MipSlice + ArraySlice × MipLevels + PlaneSlice × MipLevels × ArraySize` [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/subresources.md:72-75]。`MipLevels` 只收 1 时它退化为"层号加平面号 × 层数"：三层的视频纹理的六个子资源号依次是三个层的亮度平面与三个层的色度平面。前端换算子资源下标的算式（`d3d12_layout_rules_subresource_split`）就是这一条。

## Tier 1 的参考资源

解码 Tier 1 对参考资源的要求 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ne-d3d12umddi-d3d12ddi_video_decode_tier_0020.md]：

> The reference resources are allocated by the application as a D3D12 texture array. The driver does not receive explicit hints that the allocation targets video scenarios

对本模块的含义：应用按普通纹理数组分配参考帧，驱动收不到"这是参考帧"的提示，NV12、P010 的纹理一律按解码布局排（对齐高度取 64 行），解码只供参考资源的布局与普通纹理相同。本驱动不置 `REFERENCE_ONLY_ALLOCATIONS_REQUIRED`（解码能力回答的取值），应用不必为参考帧专门申请标志。

## 编码重建帧

编码的只供参考资源规范 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_ReadableReconpic.md:25]：

> When the driver does NOT report this flag, `D3D12_RESOURCE_FLAG_VIDEO_ENCODE_REFERENCE_ONLY` is still mandatory as usual

重建帧与输入帧的要求 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_ReadableReconpic.md:27]：两者 "must be the same `DXGI_FORMAT`, dimensions"。本驱动不报"可读重建帧"位，`VIDEO_ENCODE_REFERENCE_ONLY` 的资源照建；编码只收 NV12 输入，因此这一标志的资源也只收 NV12。每层另留重建帧区（见 [design.md](design.md) 的"两种只供参考的资源"）。

## 运行时交出视频设备的条件

应用第一次取 `ID3D12VideoDevice` 时，运行时启用 VIDEO 特性、填七张视频表、查能力，最后查解码输出格式 NV12（DXGI 格式 103）与 P010（DXGI 格式 104）的格式支持；回答 0 时运行时随即拆掉设备，应用得 `E_NOINTERFACE`。次序与依据见[视频接口的平台事实](../ddi/platform.md)的"运行时交出视频设备的条件"。

本模块与它的关系：格式支持的视频位（`d3d12_format_support_video_bits`）使这两格的回答非 0。报出解码与处理（实验开关加解码开关）时，NV12 的回答含 `0x20 | 0x40 | 0x80`，P010 含 `0x20 | 0x80`；再加编码开关时 NV12 另含 `0x1000`。三类都不报（缺省）时视频位为 0，运行时仍不交出视频设备。

## vkd3d-proton 的平面格式做法

参考：vkd3d-proton 的格式表、格式支持与拷贝足迹 [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c]。

- NV12、P010 建成一个多平面的 Vulkan 图像，每个平面一个子资源 [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:140-143]；布局由 Vulkan 驱动自选，前端不指定平面偏移与层距。
- P010 映到 16 位容器的多平面格式："P010 and P016 are functionally equivalent, there is no way to interpret data as R10X6 in D3D" [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:141-143]。
- 格式支持对平面格式照报 `TEXTURE2D` 与着色器用途位："Rendering and shader usage features are not set for typeless formats, but they are reported for video formats for some reason" [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4382-4384]；特性取可转换格式的并入（`vk_format_features_castable` [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:827-870]）。
- 缓冲与图像之间的拷贝按平面的"拷贝足迹格式"描述缓冲：NV12 的两个平面是 `R8_TYPELESS` 与 `R8G8_TYPELESS`，P010 是 `R16_TYPELESS` 与 `R16G16_TYPELESS`（`nv12_copy_footprints` 与 `p016_copy_footprints` [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:36-46]）。

与它不同之处：布局由本驱动按公共层定、经显式修饰符交给 PanVK；视频位按三类判定报出；编码的只供参考资源按重建帧布局放大每层。理由见 [design.md](design.md) 的"设计选择"。
