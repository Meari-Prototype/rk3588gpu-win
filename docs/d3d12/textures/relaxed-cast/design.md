# 可转换格式列表的设计

本文件写建资源时交来的可转换格式表（`NumCastableFormats`、`pCastableFormats`）在驱动里的核对、用途的并集与 `EXTENDED_USAGE`、表里的格式与资源格式的 AFBC 压缩模式不同时的取舍，以及 `RelaxedFormatCastingSupported` 一项。表建出的 Vulkan 格式列表见 [图像互通](../image-interop/reference.md) 的"可转换格式表与格式列表"；压缩资源的非压缩视图的级数与层数见 [纹理视图](../texture-views/design.md) 的"校验"。

## 表的合法范围

`d3d12_layout_rules_castable_valid`（`src/panfrost/d3d12/d3d12_layout_rules.h`）核一张表，收下回真，拒绝时交出表里的下标、格式与原因（表指针为空或用途的并集不足时交出字段名）。判定次序固定：

1. `NumCastableFormats` 为 0：不核对，与不带表的资源相同。
2. 表非空而 `pCastableFormats` 为空：拒绝。
3. 缓冲：表的每一项都必须是 `DXGI_FORMAT_UNKNOWN`，否则拒绝。运行时允许给缓冲交一份没有意义的表，vkd3d-proton 同样收下并只接受 `UNKNOWN` [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3221-3227]。
4. 纹理逐项：格式表里没有的取值拒绝；两平面视频格式（`d3d12_format_is_video_planar`）拒绝；无类型格式收下，但不进 Vulkan 的格式列表（无类型格式不能建视图）。
5. 单元大小：资源格式压缩时，表内的压缩格式块字节须相同、非压缩格式的元素字节须等于资源格式的块字节；资源格式非压缩时，表内不得有压缩格式，元素字节须相同。块几何由 `d3d12_texture_rules_block_geometry` 回答（[纹理资源](../texture-resources/design.md) 的"最细一级 mip 的字节数"）。
6. 用途：资源带 `ALLOW_RENDER_TARGET`、`ALLOW_UNORDERED_ACCESS` 或 `ALLOW_DEPTH_STENCIL` 时，资源格式与表内有类型格式的用途并集须含对应用途，否则拒绝。用途位的判法见下一节。

表的合法范围的依据是 VulkanOn12.md 的 "Format List Casting" 一节：表可以为空；可以含单元大小与资源格式相同的非压缩格式；不收平面格式；资源格式非压缩时表内只能是非压缩格式 [参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:139-149]。第 5、6 步的顺序与取舍照 vkd3d-proton 的 `d3d12_resource_validate_usage` [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3179-3278]。

拒绝行由建立与分配信息两个入口写出（`d3d12_texture.c`）：对象是 `pCastableFormats[<i>]`（或表指针、资源格式）、取值与格式名、原因、资源的格式与标志，以及 `E_INVALIDARG`；分配信息入口把后果写成 `ResourceDataSize is written as UINT64_MAX`。同一原因只写第一次。缓冲的表在 `d3d12_resource_rules.h` 的缓冲描述校验里核对，拒绝行由缓冲描述那一行写出。

## 用途的并集与 EXTENDED_USAGE

用途位只用格式表回答，不查后端（`d3d12_layout_rules_format_usage_mask`）：

- 颜色附件：`d3d12_format_rtv_pipe` 能换出颜色格式；
- 深度模板附件：`d3d12_format_dsv` 有深度模板格式；
- 存储图像：有视图格式、不是无类型格式、不是压缩格式、不是 `R24G8` 与 `R32G8X24` 两个深度模板族、不是两平面视频格式，且 pipe 格式不是 sRGB（`util_format_is_srgb`）。前五条与驱动回答 UAV 两位时的 Mali 图像格式规则同口径（[格式表](../formats/design.md) 的"格式支持位"）；sRGB 一条来自 Vulkan 的格式支持表：sRGB 格式没有存储图像特性。

资源格式本身缺少用途所需的特性、而表内有格式满足时，建图像参数另带 `D3D12_IMAGE_CREATE_EXTENDED_USAGE`（与 `VK_IMAGE_CREATE_EXTENDED_USAGE_BIT` 相等）。这一位让 Vulkan 的可建查询不按资源格式过滤用途，用途由视图格式满足。它只对描述自带的可转换格式表加：不带表时格式列表由格式转换表按族补出，建图像参数与加入可转换格式表之前相同。后端（`d3d12_texture_panvk.c`）另按 PanVK 交回的格式特性判断一次，两处不冲突：前端按格式表、后端按真实特性，任一为真即加这一位。

## 压缩资源的非压缩视图

压缩格式的资源转成非压缩格式的视图时，视图只许一级 mip、一层：Vulkan 规定这样的视图 `MipLevels` 与 `ArraySize` 都为 1 [参考: ext-src/DirectX-Specs/d3d/VulkanOn12.md:145]；PanVK 对这种视图把宽高按块换算，并断言视图只有一级（`src/panfrost/lib/pan_texture.c`）。核对在视图规则里，见 [纹理视图](../texture-views/design.md) 的"校验"。

## AFBC 与 u-interleaved

D3D12 的资源可以带一张可转换格式表，表里的每一项都按同一份资源内存建视图。AFBC 资源的读写要求每个视图格式与资源格式有同一个 AFBC 压缩模式：模式不同时，同一位宽的格式（例如 RGBA8 与 `R32_UINT`）不是同一种压缩数据的解释，按表内格式读写会把压缩数据解释成别的像素，或按错误的面载荷取地址。

压缩模式由 panfrost 公共层的 `pan_afbc_format` 按架构与 pipe 格式求出：sRGB 先换成线性格式，v9 及以后再把任意类型归到 UNORM 之后取值 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_afbc.h:497-607]。因此 `UNORM`、`_SRGB`、`UINT`、`SINT`、`SNORM` 的同位宽格式是同一个模式，同族互转仍可用 AFBC；`R32_UINT` 一类没有压缩模式的格式与任何 AFBC 模式都不同。

PanVK 一侧的判定在 `panvk_d3d12_image.c` 的 `panvk_d3d12_image_afbc_view_modes_bad`，只对可变格式的颜色图像成立，按建图像参数上的 `VkImageFormatListCreateInfo` 逐项比较：

1. pNext 链上有格式列表时，每一项与资源格式的压缩模式相同才可用 AFBC。压缩模式不同时返回一句原因，写出该项的 VkFormat 与两个压缩模式。可显示 AFBC 与显式修饰符两条路线把它写进日志，全允许掩码这条路只改修饰符，不写日志。
2. 没有格式列表时不用 AFBC：压缩模式只能从列表得知，表外格式的视图可能落在另一种模式上。前端装不下格式列表（去重后的格式超过十条）时只带可变位，这一条覆盖这种描述。
3. 深度模板图像不受这一条限制：前端不把深度族的格式列表交给 Vulkan，族内互转由视图规则核对（[纹理视图](../texture-views/design.md)）。

不满足时按掩码分两种处理：

- 全允许掩码改按去 AFBC 的修饰符列表 `{u-interleaved, 线性}` 建，与不允许 AFBC 的掩码同一份；查询与建立经同一个函数决定修饰符，两者的大小相同。
- 可显示 AFBC 掩码写原因拒绝，前端把这块纹理按普通布局重建（[共享资源的创建](../../sharing/shared-resources/design.md) 的创建一节）；跨 API 共享的描述块因此不带这一资源。

依据：gallium panfrost 的 `pan_legalize_format` 对 AFBC 资源按另一种格式使用时以同一条件判定，模式不同就把资源就地转成 u-interleaved，避免采样与渲染读写到错误的数据 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_resource.c:4257-4300]。D3D12 没有就地转换的时机，判定只能放在建图像时；压缩模式由 panfrost 公共层定，前端不另写一份格式模式表。

## 能力

能力 `D3D12DDICAPS_TYPE_OPTIONS_0090`（`D3D12DDI_OPTIONS_DATA_0090`，一个 `BOOL`）的 `RelaxedFormatCastingSupported` 回答真：表的核对、建图像参数的 Vulkan 格式列表与 `EXTENDED_USAGE` 都已实现，与 vkd3d-proton 恒报真相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9540]。同一个判定是 `D3D12DDICAPS_TYPE_OPTIONS_0093`（1079）的 `AdvancedTextureOpsSupported` 的三条前提之一，也是 `D3D12DDICAPS_TYPE_SHADER_MODEL_6_8_OPTIONS_0110`（1091）的 `SampleCmpGradientAndBiasSupported` 的前提；1077 回答真之后，1079 按最高档不低于 6.7、`maintenance8` 已启用与两个采样数掩码的覆盖关系回答，1091 按最高档不低于 6.8 与 1079 为真回答（[着色器模型 6.7](../../sm6/sm67/design.md) 的"1079 的两项"）。
