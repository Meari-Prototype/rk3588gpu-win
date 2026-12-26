# 图像互通的设计

本文件写 D3D12 纹理落到 PanVK 图像上的做法：布局与修饰符怎样由 PanVK 决定、可建怎样判定、查询与建立怎样走同一套判定、子资源信息的口径、AFBC 头部区间怎样交，以及失败收尾。五个入口的声明与调用规则在 `panvk_d3d12.h`（子头 `panvk_d3d12_api_texture.h`）的"纹理"一节，逐项列表见[内部接口的参考](../../backend/internal-api/reference.md)。

mesa 路径相对 `mesa/src/mesa-26.0.8`。

## 分层

前端按 D3D12 规则校验与换算（layouts/design.md），布局、修饰符与大小由 PanVK 决定：PanVK 一侧的 `panvk_image_init` 按它自己的修饰符选择路线挑出修饰符，再经 `pan_image_layout_init` 计算各子资源的偏移与字节数 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:698-728]。本模块（`panvk_d3d12_image.c`）是 PanVK 一侧对 D3D12 前端的五个入口：查询、建立、销毁、子资源与格式能力。前端只经 `panvk_d3d12.h` 调它们，不读 PanVK 对象的字段（internal-api/design.md 的"只读约定"）。

## 修饰符的路线

六个掩码挑选 `panvk_image_get_mod` 的路线：三个标准掩码（layouts/design.md 的"布局类别"）各对应下表的一条，两个可显示掩码与视频线性掩码的修饰符由本模块指定 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:348-380]：

| 掩码 | tiling | PanVK 走的路线 |
|---|---|---|
| 三类全允许 | `VK_IMAGE_TILING_OPTIMAL` | 缺省路线：按 PanVK 支持的修饰符次序挑第一个可用的，可以选中 AFBC |
| 仅线性 | `VK_IMAGE_TILING_LINEAR` | 一维图像与线性 tiling 一律线性（`panvk_image_can_use_mod` 的强制线性分支） |
| 不允许 AFBC | `VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT` | 修饰符列表 `{u-interleaved, 线性}`：在列表内挑，线性是最后的候选 |
| 可显示 AFBC（`DISPLAYABLE_AFBC`） | `VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT` | 修饰符列表只有一项 `{AFBC 16×16、SPARSE、YTR}`（`0x0800000000000051`） |
| 可显示线性（`DISPLAYABLE_LINEAR`） | `VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT` | 显式线性修饰符，行距取建图像参数的 `row_pitch`（`VkImageDrmFormatModifierExplicitCreateInfoEXT` 的一个平面） |
| 视频线性（`VIDEO_LINEAR`） | `VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT` | 显式线性修饰符描述两个平面：每个平面的偏移、两个平面共用的行距与层距都取建图像参数（层数为 1 时层距写 0）；形状、格式与参数的核对见[视频资源](../../../video/d3d12-video/resources/design.md) |

两个可显示掩码的形状、格式与 AFBC 资格判定见 [layouts/design.md](../layouts/design.md) 的"可显示路线"；视频线性掩码的判定在 `panvk_d3d12_image.c` 的 `panvk_d3d12_image_video_check`（显式修饰符存在、线性、平面数等于格式的平面数、多层时每个平面有层距；形状二维、单 mip、单采样、多平面颜色格式），不合时按原因登记一次并拒绝，到不了 PanVK 只有 `assert` 的修饰符选择路。

掩码只收这六个取值；调用方给的 `VkImageCreateInfo` 里 tiling 只是占位，本模块按掩码改写副本的 tiling，不修改调用方的结构。

按修饰符列表建图像不要求启用 `VK_EXT_image_drm_format_modifier`：内部入口不经 Vulkan 加载器，直接调 PanVK 的 `panvk_CreateImage`（internal-api/design.md 的"设备一节"同款做法），PanVK 的修饰符选择只读 `pNext` 链上的 `VkImageDrmFormatModifierListCreateInfoEXT` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:354-372]，不查逻辑设备启用了哪些扩展；该结构在 `vulkan_core.h` 里定义 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:694-695]，C 与 C++ 都能编。

列表选得到修饰符，到不了 PanVK 只有 `assert` 的路（`panvk_image_get_mod_from_list` 选不到时只有断言 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:323-346]）：三条列表路线收到的格式都是单平面的（两个平面的视频格式走视频线性掩码的显式修饰符路线，不经列表；它在描述校验处收下，见[视频资源](../../../video/d3d12-video/resources/design.md)），块文本视图兼容位从不设置，u-interleaved 对这些输入可用；再不行列表里的线性作为最后的候选——PanVK 对线性 tiling 与最优 tiling 的格式特性回答相同（`panvk_GetPhysicalDeviceFormatProperties2` 的两栏同值），最优 tiling 判可建时线性必可建。

## 可建判定

查询与建立都先判可建，再动手：

1. 经 `panvk_GetPhysicalDeviceImageFormatProperties2` 判格式与用途位（`get_image_format_properties` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:1178-1421]）。不可建时写原因、返回 `VK_ERROR_FORMAT_NOT_SUPPORTED`。掩码去 AFBC 的路线按最优 tiling 判：物理设备查询对修饰符 tiling 只回答线性（AFBC 要 `PANVK_DEBUG(WSI_AFBC)` 才回答，u-interleaved 不回答 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:1256-1280]），而 u-interleaved 与线性是列表内的两项，最优 tiling 判可建即列表路线可建。视频线性路线按线性 tiling 判：它建的显式线性图像与线性 tiling 是同一份布局，PanVK 对线性 tiling 回答的就是这一条。
2. 把调用方给的宽、高、深、mip、层数与采样数逐项对照查询回答的上限与采样数掩码，超界同样返回 `VK_ERROR_FORMAT_NOT_SUPPORTED` 并写原因。这一步挡住 PanVK 自己不查的取值：`panvk_image_init` 对尺寸不设防，`panvk_GetDeviceImageMemoryRequirements` 甚至不检查它的返回值 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:1105-1128]。
3. `panvk_image_init` 的返回值每次都检查（`panvk_GetDeviceImageSubresourceLayoutKHR` 的临时图像写法不检查 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:990-1002]，本模块按同一写法，但不省略返回值的检查）。

`panvk_CreateImage` 超过 `UINT32_MAX` 字节回 `VK_ERROR_OUT_OF_DEVICE_MEMORY` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:830-841]，本模块原样交回，前端折算成 `E_OUTOFMEMORY`；32 位大小字段的核对在前端（texture-resources/design.md）。

## 查询

查询按 `panvk_GetDeviceImageSubresourceLayoutKHR` 的写法建一个栈上的临时 `struct panvk_image`：`vk_image_init` 初始化基对象，`panvk_image_init` 算修饰符与布局，回答之后 `vk_image_finish` 收掉 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:995-1001]。不建 Vulkan 对象、不占内存。

- 大小与对齐取 PanVK 的 `panvk_GetImageMemoryRequirements2`：临时图像建好布局之后，把它的地址当句柄传入，做法同 `panvk_GetDeviceImageMemoryRequirements` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:1150-1173]。本模块不另写大小与对齐的算式。PanVK 对非稀疏、非 DISJOINT 的图像回答各平面合起来的总字节数（`panvk_image_get_total_size`），对齐是 4096 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:1080-1114]。带模板的深度格式自 v9 起拆成两个平面（`get_plane_count` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:120-147]），第二平面的起点是第一平面的大小，总字节数即两平面之和。
- D3D12 一侧的对齐分支（4 KiB、64 KiB、4 MiB）在 layouts/design.md，与这里的对齐不是同一个量：本模块回答的是 PanVK 建出的图像对内存对象的要求。
- 布局类别由选出的修饰符判：AFBC 修饰符归 AFBC，`DRM_FORMAT_MOD_ARM_16X16_BLOCK_U_INTERLEAVED` 归 u-interleaved，其余（缺省路线下即线性）归线性。AFRC 只在显式修饰符路线出现，本模块不采用那条路。

## 显式层距

显式修饰符路线的层距经 `panvk_image_init_layouts` 落位：调用方给的 `VkSubresourceLayout.arrayPitch` 交给 panfrost 布局库的 `wsi_array_stride_B`（与行距的 `wsi_row_pitch_B` 同一处），布局库按它排每层的起点。Vulkan 只要求层数大于 1 时给层距，单层时通常为 0，布局库按 0 视为没有显式层距；panfrost 的布局库对"层数大于 1 而没有显式层距"判输入不可信（`pan_image_layout_init` 回假）。`panvk_image_get_explicit_mod` 的单层断言因此放宽成"层数为 1 或每个平面都给了层距"，多层显式布局另断言每个平面的层距非 0。视频平面格式的多层纹理按这一条给层距（[视频资源](../../../video/d3d12-video/resources/design.md)的"建图像"）。

## 建立与绑定

建立走同一套判定，然后 `panvk_CreateImage`、核对大小、`panvk_BindImageMemory2`：

1. `panvk_CreateImage`（内部直调，不经加载器）。图像对象由 PanVK 分配，修饰符与布局在 `panvk_image_init` 里定下。
2. 大小与内存对象核对：图像大小同样取 `panvk_GetImageMemoryRequirements2` 的回答；偏移加图像大小不超过内存对象的大小，算法与建缓冲入口相同。超界写原因、返回 `VK_ERROR_INITIALIZATION_FAILED`，先销毁已经建出的图像。
3. `panvk_BindImageMemory2` 按偏移绑 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:1370-1424]。D3D12 堆的内存对象不在 Windows 档的导入表里，绑定时不会触发按导入行距重建布局的那条路。绑定失败先销毁图像，再返回它的 `VkResult`。
4. GPU 地址取绑定后的平面 0 起点，等于内存对象的地址加偏移，与缓冲的口径一致。

一个图像只绑一次，销毁之前不重绑（与内存一节的缓冲相同）。销毁调 `panvk_DestroyImage`，不改变内存对象；图像引用内存对象的存储。

## 子资源的口径

子资源入口按平面、mip 与层号回答一个子资源的布局。偏移、大小、行距、片距与层距取 PanVK 的 `panvk_GetImageSubresourceLayout2` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:1025-1033]，本模块不另写算式；前端的平面号换成 aspect 传入（见本节末的平面编号）。PanVK 的口径：

- 偏移是子资源数据在图像里的偏移（相对图像的起点，不含图像在内存对象里的偏移），层距乘层号计入；三维图像只有一层。
- 行距：线性与 u-interleaved 取切片布局的行距；AFBC 的行距按超级块 payload 计（PanVK 的 WSI 行距口径 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_mod.c:33-52]）。PanVK 的每个平面是一张单平面的 `pan_image`（只填 `planes[0]`），`get_image_subresource_layout` 因此按平面下标 0 调 `pan_image_get_wsi_row_pitch` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:984-993]；那一助手断言平面下标小于逐平面图像自己的格式平面数 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_image.h:233-243]，按图像级下标传时带模板的深度格式的模板平面（S8，下标 1）不满足断言。
- 片距：线性与 u-interleaved 取相邻 Z 片的间距（二维多重采样是相邻采样面的间距）；AFBC 取 `afbc.surface_stride_B`。
- 层距：`array_stride_B` 原值。

AFBC 时另交头部区间（Vulkan 的子资源布局没有这一量，由本模块按切片的头部大小算）：起点就是子资源的起点（头部先于载荷），字节数从起点到载荷起点，按 `pan_afbc_body_offset` 对头部大小向上取整到载荷对齐 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_afbc.h:383-388]，与渲染目标那一档取 AFBC 头部与载荷偏移的算式相同 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_desc.c:190-209]。全零的头部是合法的纯色编码 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_afbc.h:104-135]，把这一段清零，整个子资源变成颜色 0 的纯色块；清掉头部之后的垫（已含在字节数里）无副作用。三维图像的子资源不区分 Z 片，头部区间按第一个 Z 片交，其余 Z 片的头部按片距推进；这与渲染目标按 Z 片绑头部的算式一致 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_texture.c:562-583]。非 AFBC 的子资源两个头部字段都是 0。

平面编号：0 是颜色或深度平面，带模板的深度格式的模板平面在末位。换成 aspect 时使 `panvk_plane_index` 换回同一下标：深度格式的平面 0 按 `DEPTH`、其余平面按 `STENCIL`（`panvk_plane_index` 对模板位回答末位）；只有模板的格式按 `STENCIL`；多平面颜色格式按 `PLANE_n`；其余按 `COLOR`。平面、mip 与层号越界按参数不合法拒绝。

## 失败与返回码

| 情形 | 返回 |
|---|---|
| 参数为空、掩码不是六个取值之一、下标越界 | `VK_ERROR_INITIALIZATION_FAILED`，写原因 |
| 可建判定不过（格式、尺寸、mip、层数、采样数） | `VK_ERROR_FORMAT_NOT_SUPPORTED`，写原因 |
| 视频线性掩码的参数或形状不合（无显式修饰符、平面数不符、多层没有层距、形状不是二维单 mip 单采样的多平面颜色格式） | `VK_ERROR_INITIALIZATION_FAILED`（参数）或 `VK_ERROR_FORMAT_NOT_SUPPORTED`（形状），写原因 |
| 偏移加图像大小超过内存对象 | `VK_ERROR_INITIALIZATION_FAILED`，写原因 |
| `panvk_image_init`、`panvk_CreateImage`、`panvk_BindImageMemory2` 失败 | 原样返回它的 `VkResult`，写原因 |

- 建立失败不留对象：核对大小或绑定失败先销毁图像；查询失败什么都不留（临时图像本来就未建成）。
- 每个原因写对象、字段与取值；同一原因只写第一次，之后计数。
- `VK_ERROR_FORMAT_NOT_SUPPORTED` 在前端折算成什么由前端适配决定（例如 CPU 可见堆上的深度模板纹理按 vkd3d-proton 的口径回 `E_NOTIMPL` [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:751-755]）；本模块不折算（internal-api/design.md 的"返回码"）。

## 所有权与次序

- 建成的图像归调用方，用销毁入口拆；拆图像不拆内存对象。图像要在内存对象之前拆。
- 查询不改所有权、不建对象；子资源入口只读图像，图像在销毁之后不再可用。
- 五个入口不加锁；同一图像的建、查、拆由调用方串行化。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 参数收 `VkImageCreateInfo` 与布局类别掩码 | 前端把描述换成 Vulkan 的结构后交来，PanVK 一侧不再另立一套参数结构 | 交前端的 `d3d12_image_params`（那是前端的建图像参数，换算成 `VkImageCreateInfo` 是前端适配的事） | `[推断]` |
| 掩码去 AFBC 时按修饰符列表建，线性是最后的候选 | 列表里的线性使修饰符选择选得到，到不了 PanVK 只有断言的路 | 逐个修饰符显式指定（前端要挑修饰符，越过了"布局由 PanVK 决定"的分层） | `[推断]` |
| 修饰符列表不要求启用 `VK_EXT_image_drm_format_modifier` | 内部入口直调 PanVK，没有加载器做扩展校验；PanVK 的选择代码只读 `pNext` | 先在内部逻辑设备上启用该扩展（改内部设备的建设备参数，牵连 Vulkan 驱动那一档的能力回答） | `[推断]` |
| 可建判定对去 AFBC 的路线按最优 tiling 查 | 物理设备查询对修饰符 tiling 只回答线性；最优与线性的格式特性回答相同，判可建等价 | 对列表里每个修饰符各查一次（查询对 u-interleaved 一律回答不可建，会把建得出的图像拒掉） | `[推断]` |
| 大小、对齐、子资源信息全取自 PanVK 的布局 | 布局只有一份：分配信息、建立结果与子资源信息天然一致 | 前端按 panfrost 的布局公式自算（两份公式会分叉，别名与 AFBC 的规则要重复一遍） | `[推断]` |
| 大小、对齐与子资源布局只经 PanVK 的两个入口取 | 算式只有 PanVK 一份，PanVK 修改布局算法时本模块的回答随之一起变 | 在本模块按同一算式另写一份（两份会分叉，前端的大小与子资源偏移随之错） | `[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_image.c:1080-1114、:1025-1033]` |
| 头部区间到载荷起点（含垫） | 清零这一段即整个子资源变成颜色 0，垫被清没有副作用；别名安全分析按同一段 | 只报头部的有效字节（清零后垫里可能有旧数据被当成头部的延伸读） | `[推断]` |
| 三维的头部区间按第一个 Z 片交 | D3D12 的子资源不分 Z 片；其余 Z 片的头部按片距可达，与渲染目标按 Z 片绑头部的算式一致 | 报覆盖全部 Z 片的一段（中间会盖住载荷，区间不再是"头部"） | `[推断]` |
