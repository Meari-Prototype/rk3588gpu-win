# 图像互通的参考

上级：[图像互通](README.md)。设计原理、修饰符路线与所有权见 [design.md](design.md)，PanVK 一侧五个入口的完整签名、调用条件与所有权见[内部接口的参考](../../backend/internal-api/reference.md)的"纹理一节的接口"。

## 后端表的五项

函数指针在 `struct d3d12_device_backend`（mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h`），实现在 `src/panfrost/d3d12/d3d12_texture_panvk.c`，由 `d3d12_device_panvk.c` 填进 `d3d12_device_backend_panvk`。签名与 PanVK 一侧的五个入口对应：图像的句柄类型不同，按 `void *` 传递（PanVK 的 `VkImage`），前端只存与传，不解引用；格式能力一项的格式按 `uint32_t` 传 `enum pipe_format` 的数值，本结构不引格式表。

| 项 | 入参要点 | 交出 | 返回 |
|---|---|---|---|
| `image_query` | 建图像参数、输出 | 大小、对齐（4096）、布局类别与平面数 | 成功 `S_OK`；内存不足 `E_OUTOFMEMORY`；其余失败 `E_FAIL` |
| `image_create` | 建图像参数、内存对象、偏移、两个输出 | 图像句柄、GPU 地址（内存对象的地址加偏移） | 同上 |
| `image_destroy` | 图像句柄 | 无 | 无 |
| `image_subresource` | 图像句柄、平面、mip、层、输出 | 偏移、大小、行距、片距、层距与 AFBC 头部区间 | 成功 `S_OK`；失败 `E_FAIL` |
| `format_features` | pipe 格式的数值、输出 | 最优与线性 tiling 的特性位、缓冲的特性位、二维最优图像的采样数掩码 | 成功 `S_OK`；失败 `E_FAIL` |

- 返回码在 `d3d12_texture_panvk.c` 里折算：`VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 折算成 `E_OUTOFMEMORY`，其余非 `VK_SUCCESS` 折算成 `E_FAIL`，规则见[内部接口的返回码](../../backend/internal-api/reference.md)。
- 内部逻辑设备为空时写一行 `d3d12_panvk_<入口>: cannot use the internal PanVK device: …` 并回 `E_FAIL`；同一入口只写第一次。
- 建图像参数为空、格式没有 Vulkan 对应项、资源类型不是三种纹理之一时，本文件写原因并回 `E_FAIL`。
- 格式能力一项的输出为空、pipe 格式的数值越出 `enum pipe_format` 时同样写原因并回 `E_FAIL`；格式没有 Vulkan 对应项（`VK_FORMAT_UNDEFINED`）不是拒绝，四组量都为 0。
- 其余拒绝的原因由 PanVK 一侧写出：可建判定（格式、尺寸、mip、层数、采样数）返回 `VK_ERROR_FORMAT_NOT_SUPPORTED`，偏移加图像大小超过内存对象或参数为空返回 `VK_ERROR_INITIALIZATION_FAILED`，建图像与绑定失败原样返回它的 `VkResult`。列表见 [design.md](design.md) 的"失败与返回码"。
- 五项在建设备之后、拆逻辑设备之前调用；图像在内存对象之前拆。五项不加锁，同一图像的建、查、拆由调用方串行化。

## 三个信息结构

`struct d3d12_texture_info`、`struct d3d12_texture_subresource_info` 与 `struct d3d12_format_features` 在 `d3d12_device.h`，字段与 PanVK 的 `struct panvk_d3d12_image_info`、`struct panvk_d3d12_subresource_info`、`struct panvk_d3d12_format_features` 一一对应，语义见[内部接口的参考](../../backend/internal-api/reference.md)的"纹理一节的接口"。

| 结构 | 字段 |
|---|---|
| `d3d12_texture_info` | `size`、`alignment`、`layout`（单个布局类别位）、`plane_count` |
| `d3d12_texture_subresource_info` | `offset`、`size`、`row_pitch`、`depth_pitch`、`array_pitch`、`afbc_header_offset`、`afbc_header_size` |
| `d3d12_format_features` | `optimal_tiling`、`linear_tiling`、`buffer`（三组 `VkFormatFeatureFlags2` 的位）、`sample_counts`（二维最优图像的采样数掩码） |

## 建图像参数的换算

`struct d3d12_image_params`（`d3d12_layout_rules.h`）装进 `VkImageCreateInfo` 的规则：

| 参数 | 换算 |
|---|---|
| 资源类型 | 一维、二维、三维换 `VK_IMAGE_TYPE_1D`、`_2D`、`_3D`；`BUFFER` 与其他取值拒绝 |
| pipe 格式 | 经 `vk_format_from_pipe_format` 换 `VkFormat`；没有对应项（`VK_FORMAT_UNDEFINED`）时拒绝 |
| 宽、高、深或层 | 一维：宽取 `width`，高与深是 1，层数取 `depth_or_layers`；二维：高取 `height`，深是 1，层数取 `depth_or_layers`；三维：深取 `depth_or_layers`，层数是 1 |
| `mip_levels` | 原值；描述校验已把 0 解析成完整链 |
| `sample_count` | 原值转 `VkSampleCountFlagBits`（1、4、8、16 的取值相等）；2 采样由 PanVK 判不可建 |
| 用途位与建立标志位 | 原值转 `VkImageUsageFlags` 与 `VkImageCreateFlags`；取值相等由 `d3d12_texture_panvk.c` 的编译期断言逐位核对（布局类别三位、三个标准掩码与两个可显示掩码、六个用途位与三个建立标志位） |
| 布局类别掩码 | 不进 `VkImageCreateInfo`：随四个图像入口的参数交给 PanVK，PanVK 按它选修饰符路线（[design.md](design.md) 的"修饰符的路线"） |
| tiling | `VK_IMAGE_TILING_OPTIMAL` 作占位；PanVK 一侧按掩码改写副本，本文件不改调用方的参数 |
| 可转换格式表 | 颜色图像换成 `VkImageFormatListCreateInfo` 挂进 `pNext`（见下一节） |

- 尺寸上限在描述校验处（一维与二维 16384、三维 2048、数组 2048、mip 15）；宽度取自 32 位的描述字段，适配层不再检查上限。
- `VkImageCreateInfo` 与格式列表只在入口调用期间有效；建图像参数里的两个指针（可转换格式表与行主序布局）不存进纹理对象。

## 可转换格式表与格式列表

`MUTABLE_FORMAT` 的图像带一份可转换格式表（资源可用的视图格式，见[布局](../layouts/design.md)的"资源可用的视图格式"）。颜色图像把表换成 Vulkan 的格式列表：

1. 列表先放资源格式本身（以资源格式建的视图也必须在列表里，VUID-VkImageViewCreateInfo-pNext-01585）。
2. 表里的成员逐项经 `d3d12_format_resource_pipe(member, false)` 与 `d3d12_panvk_vk_format` 换成 `VkFormat`；无类型成员不能建视图，跳过（vkd3d-proton 同样跳过 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:326-339]）；换成 `VK_FORMAT_UNDEFINED` 的成员跳过。
3. 重复项只留一个。

- 条数上限是 10，与 vkd3d-proton 的 `VKD3D_MAX_COMPATIBLE_FORMAT_COUNT` 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:56]。去重后超过上限时不挂格式列表，图像只带 `MUTABLE_FORMAT`，不截断、不拒绝（详细开关打开时写一行 `d3d12_panvk_image_fill_ci: format <号> has more than 10 distinct view formats, the image is mutable without a format list`）。
- 深度模板图像不带格式列表：D3D12 的深度族里有 `R32_FLOAT`、`X24_TYPELESS_G8_UINT` 这类成员，换成 Vulkan 格式后不能全部与深度格式构成合法的视图格式列表。PanVK 建图像不读这个列表，视图的族内规则由前端的视图规则核对。
- 列表里只有资源格式一项（表里的成员全部被跳过或与资源格式相同）时不挂 `VkImageFormatListCreateInfo`，`MUTABLE_FORMAT` 位照旧设置。
- 扩展用途：带 `MUTABLE_FORMAT` 的图像，资源格式本身缺少用途所需的任一项格式特性时加 `VK_IMAGE_CREATE_EXTENDED_USAGE_BIT`，用途改由视图格式满足。四项用途与特性一一对应：采样对 `SAMPLED_IMAGE`、存储对 `STORAGE_IMAGE`、颜色附件对 `COLOR_ATTACHMENT`、深度模板附件对 `DEPTH_STENCIL_ATTACHMENT`。只查资源格式本身，不查表里的视图格式；特性按 PanVK 可建查询所用的 tiling 取：两条线性路线（仅线性掩码与可显示的线性路线）取 `linearTilingFeatures`，其余取 `optimalTilingFeatures`。规则与 vkd3d-proton 的 `vkd3d_format_needs_extended_usage` 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:619-638]，调用处同样只在可变格式的图像上加这一位 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:1061-1063]。不加时 PanVK 的可建查询按资源格式过滤用途，资源格式缺这一特性而视图格式有时会被判不可建。特性经 `panvk_d3d12_internal_format_features` 取，取不到时建图像参数换算失败。

## 布局类别掩码的取值

三个类别掩码的数值与含义、单个类别位见[内部接口的参考](../../backend/internal-api/reference.md)的"纹理一节的接口"；取值相等由 `d3d12_texture_panvk.c` 的编译期断言核对。

| 掩码 | 取值 |
|---|---|
| 全允许 | 7（线性 1、u-interleaved 2、AFBC 4） |
| 不允许 AFBC | 3（线性 1、u-interleaved 2） |
| 仅线性 | 1（线性 1） |

## 复用的 PanVK 入口

| 入口 | 本模块怎样调用 | 作用 |
|---|---|---|
| `panvk_d3d12_internal_image_query` | 查询入口直接调用 | 不建图像回答大小、对齐、布局类别与平面数 |
| `panvk_d3d12_internal_image_create` | 建立入口直接调用，内存对象按不透明句柄转成 `VkDeviceMemory` | 建图像并绑定在偏移上，交出图像与 GPU 地址 |
| `panvk_d3d12_internal_image_destroy` | 销毁入口直接调用 | 销毁图像，不改变内存对象 |
| `panvk_d3d12_internal_image_subresource` | 子资源入口直接调用 | 读一个子资源的偏移、大小、行距、片距、层距与 AFBC 头部区间 |
| `panvk_d3d12_internal_format_features` | 格式能力入口直接调用 | 回答一个 Vulkan 格式的三组特性位与二维最优图像的采样数掩码 |

- 五个入口全在 `panvk_d3d12_image.c`，编进两份 PanVK 一侧的静态库中的 `libd3d12_panvk_dev`（[内部接口的设计](../../backend/internal-api/design.md)）。它们不在 `libpanvk` 里，Vulkan 驱动那一档的编译单元不因本模块增加。

## 日志行

| 日志行（原文的格式） | 含义 | 出现条件 |
|---|---|---|
| `<入口>: params is NULL, return E_FAIL (0x80004005)` | 建图像参数为空 | 只写第一次 |
| `<入口>: format <pipe 格式> has no Vulkan counterpart, type <资源类型>, width <宽>, height <高>, mips <级数>, samples <采样数>, return E_FAIL (0x80004005)` | pipe 格式没有 Vulkan 对应项 | 同上 |
| `<入口>: resource type <取值> is not a 1D, 2D or 3D texture, format <pipe 格式>, return E_FAIL (0x80004005)` | 资源类型不是纹理 | 同上 |
| `d3d12_panvk_image_fill_ci: format <号> has more than 10 distinct view formats, the image is mutable without a format list` | 可转换格式表去重后超过 10 项，图像只带 `MUTABLE_FORMAT`，不截断、不拒绝 | 详细开关打开时写一行 |
| `<入口>: out_info is NULL, device <…>, return E_FAIL (0x80004005)` | 查询入口的输出为空 | 同上 |
| `<入口>: out_image is <…>, out_address is <…>, memory is <…>, offset <…>, return E_FAIL (0x80004005)` | 建立入口的输出或内存对象为空 | 同上 |
| `<入口>: out_info is NULL, image <…>, plane <平面>, mip <级数>, layer <层>, return E_FAIL (0x80004005)` | 子资源入口的输出为空 | 同上 |
| `<入口>: out_info is NULL, device <…>, pipe format <…>, return E_FAIL (0x80004005)` | 格式能力入口的输出为空（对象是设备与 pipe 格式的取值） | 同上 |
| `<入口>: pipe format <取值> is outside enum pipe_format (0 to <上限>), return E_FAIL (0x80004005)` | pipe 格式的数值越出 `enum pipe_format`（对象是格式取值与合法范围的上限） | 同上 |
| `<入口>: cannot use the internal PanVK device: dev is <…>, logical device is <…>, return E_FAIL (0x80004005)` | 设备或内部逻辑设备为空 | 同上 |

- 行首的 `<入口>` 是 `d3d12_panvk_image_query`、`d3d12_panvk_image_create`、`d3d12_panvk_image_destroy`、`d3d12_panvk_image_subresource` 与 `d3d12_panvk_format_features` 之一。
- PanVK 一侧的原因行以 `panvk_d3d12:` 开头，见 [design.md](design.md) 的"失败与返回码"与[内部接口的参考](../../backend/internal-api/reference.md)的日志表。
- 同一原因仅写第一次，之后只计数，说明见[内部接口的设计](../../backend/internal-api/design.md)的"日志的分工"。
