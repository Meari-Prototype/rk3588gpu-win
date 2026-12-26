# 纹理的建图像参数与子资源布局规则

本文件写纹理在交给 PanVK 之前的三组规则：描述到建图像参数的换算、允许的布局类别的挑选、对齐与分配信息的合成，以及子资源下标的算法。这些规则是一组纯函数，在 mesa 的 `src/panfrost/d3d12/d3d12_layout_rules.h`；描述的逐项校验在 texture-resources/design.md（`d3d12_texture_rules.h`）。函数不分配内存，不写日志，不加锁。

布局、修饰符与大小由 PanVK 决定：前端把描述换算成建图像参数，经后端表"纹理"一节交给 PanVK（[图像互通](../image-interop/README.md) 的接口），PanVK 交回修饰符、平面数与各子资源的偏移和字节数。跨 API 共享的纹理例外：修饰符取 PanVK 查询时交回的那一个，打开方按描述块或头部记下的修饰符重建（下文"显式修饰符路线"）。本文件回答的只是 D3D12 规则能回答的部分；两边的回答在建资源时逐项相符（分配信息的查询连线与对照见 [纹理资源](../texture-resources/design.md) 的"五个资源查询"与 [testing.md](testing.md)）。视频平面格式（NV12、P010）是另一个例外：布局由前端按公共层的公式定、经显式修饰符交给 PanVK，见下文"视频线性路线"与[视频资源](../../../video/d3d12-video/resources/design.md)。

## 建图像参数

`d3d12_layout_rules_image_params(desc, layout_mask, out)` 把描述（`D3D12DDIARG_CREATERESOURCE_0109`）换算成 `struct d3d12_image_params`：类型、pipe 格式、宽高、深或层、mip、采样数、用途位、建立标志位、允许的布局类别与可转换格式表。pipe 格式按 `d3d12_format_resource_pipe` 回答（formats/design.md 的"资源格式"），随深度模板标志切换；其余字段原样换算，`MipLevels` 经 `d3d12_texture_rules_mip_levels` 解析（0 按完整链，texture-resources/design.md 的"完整链"；纹理的规则头与纹理对象都调这一个函数）。缓冲不换算：描述校验已把缓冲拒绝（texture-resources/design.md 的"校验"）。

视频平面格式（NV12、P010）的建图像参数另走 `d3d12_layout_rules_video_params(desc, recon_slice_bytes, out)`：先按上面的换算取得用途位与建立标志位，再换成视频线性路线（下一节），另加建立标志 `MUTABLE_FORMAT` 与 `EXTENDED_USAGE`，可转换格式表取公共层 `vfmtFindView` 的全部视图格式，行距、两个平面的偏移、平面数与层距取公共层布局 `vfmtComputeD3d12Layout`（两个平面同一行距，层数为 1 时层距为 0）。编码只供参考资源的重建帧字节数由调用方按编码库求好后传入（`recon_slice_bytes`），层距放大成"公共层层大小与重建帧字节数的较大者"。建法、限制与建成后的核对见[视频资源](../../../video/d3d12-video/resources/design.md)。

用途位的换算：

| 描述的标志 | 建图像参数的用途位 |
|---|---|
| 恒有 | `TRANSFER_SRC` 与 `TRANSFER_DST`：建资源与回收都要拷贝路线 |
| `SHADER_RESOURCE`（0x10，"允许着色器读"） | `SAMPLED` |
| `RENDER_TARGET` | `COLOR_ATTACHMENT` |
| `DEPTH_STENCIL` | `DEPTH_STENCIL_ATTACHMENT` |
| `UNORDERED_ACCESS`（0x80） | `STORAGE`；带此标志的纹理在格式有颜色附件特性、且不是深度模板资源、不是压缩格式时另加 `COLOR_ATTACHMENT` |
| 其余已知位（跨适配器、视频等） | 没有对应的用途位；校验已把不属于本驱动的位拒绝 |

带 UAV 标志的纹理另加 `COLOR_ATTACHMENT` 是为了[纹理 UAV 清除](../../draw/texture-uav-clear/design.md)：带矩形的清除要把图像临时当颜色附件绑定，而用途在建图像时定下。判据与渲染目标一致（`d3d12_format_rtv_pipe` 能换出 pipe 格式）；深度模板资源与压缩格式各自另判，它们的格式表没有可作渲染目标的取值。格式没有颜色附件特性时不加、不报错，带矩形的清除由前端写原因跳过，整张清除走传输方向不受影响。布局类别掩码不因这一位改变：`d3d12_layout_rules_layout_mask` 只看标志里的渲染目标与深度模板两位。

用途位的取值与 Vulkan 的 `VkImageUsageFlags` 相等 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2714-2719]，建立标志位的取值与 `VkImageCreateFlags` 相等 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2673-2677]。本头文件不引 Vulkan 的头，前端适配文件（`d3d12_texture_panvk.c`）用 `static_assert` 逐位核对相等。

建立标志位的换算：

| 条件 | 建立标志位与附带数据 |
|---|---|
| 颜色资源：资源格式加上资源可用的视图格式（下一节）里的有类型格式不止一种 | `MUTABLE_FORMAT`，可转换格式表取那张视图格式表 |
| 同上，资源格式是压缩格式且表里有非压缩格式 | 另加 `BLOCK_TEXEL_VIEW_COMPATIBLE`（`1<<7`） |
| 深度模板资源（带 `DEPTH_STENCIL`）与 `R24G8`、`R32G8X24` 两族的资源，描述格式是无类型格式 | `MUTABLE_FORMAT`，可转换格式表取族内全部成员 |
| 二维、层数不少于 6、宽高相等、单采样 | `CUBE_COMPATIBLE` |
| 三维、带 `RENDER_TARGET` 或 `UNORDERED_ACCESS` | `2D_ARRAY_COMPATIBLE` |

`MUTABLE_FORMAT` 与可转换格式表交给 PanVK 后按 Vulkan 的格式列表传给图像建立（[图像互通](../image-interop/reference.md) 的"可转换格式表与格式列表"）：列表先放资源格式本身，再放表里的有类型格式，去重；去重后超过 10 种时不挂列表，图像只带 `MUTABLE_FORMAT`，不截断也不拒绝（与 vkd3d-proton 满表时的做法相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:363-367]）。深度模板图像不带列表。立方兼容的层数条件是不少于 6：立方视图可以从任一面起、跨 6 的倍数个面，面范围由视图规则核对；补单采样条件，与 vkd3d-proton 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:866-869]；三维的 2D 数组兼容位也与它的条件相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:988-1002]。

描述里的两个指针：`pCastableFormats` 由纹理对象复制保存，资源描述副本指向这份副本，视图规则按它核对视图格式，纹理销毁时释放；`pRowMajorLayout` 的行距与片距按 [CPU 访问纹理](../texture-cpu-access/design.md) 的"行主序描述"核对，不存进纹理对象。

## 资源可用的视图格式

一个颜色资源可以建哪些格式的视图由一个函数回答：`d3d12_layout_rules_view_formats(desc, &formats, &count)`，建图像的格式列表与视图规则（[纹理视图](../texture-views/design.md)的"校验"第 6 条，经 `d3d12_layout_rules_view_format_allowed`）都用它，二者不各写一套。做法照 vkd3d-proton 的 `vkd3d_get_castable_format_compatibility_list` 与 `vkd3d_get_format_compatibility_list` [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:311-427]：

- 描述带可转换格式表（`NumCastableFormats` 非 0）时取这张表；可以含资源格式族外的格式。无类型的资源格式带表时同样只按表（vkd3d-proton 有表时不再取转换表 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:831-841]）。
- 没有表时取格式转换表的一行（`d3d12_layout_rules_cast_row`），取自 vkd3d-proton 的 `dxgi_format_compatibility_list` [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:186-575]：无类型格式转成族内全部有类型成员；`FLOAT` 不转；整数（`UINT`、`SINT`）与同族的规格化格式互转；`UNORM` 与 `_SRGB` 互转；`UNORM` 与 `SNORM` 不互转。`R11G11B10_FLOAT`、`R9G9B9E5_SHAREDEXP`、`A8_UNORM` 与深度格式没有行，只能以资源格式本身建视图。例如已定型的 `R8G8B8A8_UNORM` 可以建 `UINT`、`SINT`、`_SRGB` 的视图，图像因此带 `MUTABLE_FORMAT` 与格式列表 `{UNORM, UINT, SINT, SRGB}`。
- 带 `ALLOW_UNORDERED_ACCESS` 的 32 位无类型资源（`R10G10B10A2`、`R8G8B8A8`、`B8G8R8A8`、`B8G8R8X8`、`R16G16`、`R32` 六个无类型格式）另可建 `R32_UINT`、`R32_SINT`、`R32_FLOAT` 的视图（D3D11 功能规范 5.3.9.5，vkd3d-proton [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:394-401]）。
- 两种来源都不含资源格式本身：资源格式总可以建视图。
- 深度模板资源与 `R24G8`、`R32G8X24` 两族的资源不经这个函数：视图按资源格式的深度代表建，视图规则按格式族核对。

描述自带的可转换格式表在建图像参数与视图格式之前核对（`d3d12_layout_rules_castable_valid`，同一头文件），次序固定：`NumCastableFormats` 为 0 时不核对；表非空而 `pCastableFormats` 为空时拒绝；缓冲的表只收 `DXGI_FORMAT_UNKNOWN`；纹理逐项核对表外格式、两个平面视频格式与无类型格式（无类型格式收下，但不进格式列表），再核对表项与资源格式的单元大小；资源带渲染目标、无序访问或深度模板位时，最后核对资源格式与表内有类型格式的用途并集。资源格式本身缺少用途所需的特性而表内有格式满足时，`d3d12_layout_rules_image_params` 另加 `D3D12_IMAGE_CREATE_EXTENDED_USAGE`（`1u << 8`，与 `VK_IMAGE_CREATE_EXTENDED_USAGE_BIT` 相等）。核对的次序、原因串与这一位的取舍见 [可转换格式列表](../relaxed-cast/design.md)。

可显示资源的线性路线另带一项行距：`row_pitch`，单位字节，由可显示计划按格式的每像素字节计算并按 256 字节对齐（[可显示资源](../../present/displayable/design.md) 的"行距与最小分配大小"）。换算入口把它填 0。PanVK 仅在可显示资源的线性路线读这一字段；其余掩码的行距由 PanVK 按格式与宽度选择。

## 布局类别

PanVK 选出的修饰符归三类，掩码的每一位是一类：

| 类别 | 含义 |
|---|---|
| 线性 | `VK_IMAGE_TILING_LINEAR` 的行主序布局 |
| u-interleaved | 非 AFBC 的最优 tiling（Mali 的 u-interleaved） |
| AFBC | AFBC 压缩（含头部） |

`d3d12_layout_rules_layout_mask(desc, committed, heap_cpu_visible)` 按放置方式与堆的 CPU 属性回答允许的掩码：

1. 堆的 `CPUPageProperty` 不是 `NOT_AVAILABLE` 时仅允许线性。线性布局的子资源信息就是 CPU 读写的全部参数，不必向运行时描述 u-interleaved 的交错图案（规则与子资源信息见 [CPU 访问纹理](../texture-cpu-access/design.md)）。堆能不能被 CPU 映射按 heap 规则回答 [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_heap_rules.h:168-174]。线性图像无法创建的描述（深度模板、多重采样）由建立入口按 `d3d12_layout_rules_cpu_visible_unsupported` 拒绝，写出原因。
2. 应用显式要的行主序描述（`Layout` 为 `ROW_MAJOR` 且带 `pRowMajorLayout`）按线性建，提交与放置一样。运行时交了 `pRowMajorLayout` 时行距取它的 `RowPitch`，建图像走显式线性修饰符（`D3D12_IMAGE_LAYOUT_MASK_EXPLICIT_MODIFIER` 掩码、线性修饰符与 `row_pitch`）。不带 `pRowMajorLayout` 的同一 `Layout` 值是运行时按分配信息回答填回的，不按这一条走：它按下面的普通规则选布局（提交纹理三类全允许，放置且不带 RT、DS 的纹理去掉 AFBC），原因是运行时只填 `Layout`、不填布局表（[CPU 访问纹理](../texture-cpu-access/design.md) 的"分配信息的布局"）。片距由行距与块行数得出，不按 `SlicePitch` 填充。行距与片距的求法、WDK 的形状约束见 [CPU 访问纹理](../texture-cpu-access/design.md) 的"行主序描述"。
3. 放置且不带 RT、DS 标志的纹理去掉 AFBC：放置资源的内存可能是别名留下的旧数据，旧 AFBC 头部里的载荷偏移会使 GPU 读到资源以外的地址；提交资源的内存是新分配的，后备页由 VidMm 分配并清零 [参考: docs/kmd/memory/allocations/README.md:19]，全零的 AFBC 头部是合法的纯色编码 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_afbc.h:104-135]，开发板上没有读过新分配的内容 [推断]；带 RT、DS 的放置资源由应用先清除、丢弃或拷贝再用，头部在那一步写成有效。别名与放置的完整规则见 [放置与别名](../placed-aliasing/design.md)。
4. 其余（提交纹理、带 RT 或 DS 标志的放置纹理）三类全允许，由 PanVK 按它的修饰符选择路线挑一种。

掩码交到 PanVK 一侧后的用法：全允许时按缺省修饰符路线建（`VK_IMAGE_TILING_OPTIMAL`），仅线性时按线性 tiling 建，去掉 AFBC 时按修饰符列表 `{u-interleaved, 线性}` 建（见 [图像互通](../image-interop/README.md)）。行主序描述带 `pRowMajorLayout` 时，计划与建立把掩码换成 `D3D12_IMAGE_LAYOUT_MASK_EXPLICIT_MODIFIER`、修饰符取线性、`row_pitch` 取 `RowPitch`（见上面第 2 条；两处用同一个求行距与片距的函数）。

AFBC 另有一条按格式列表的条件：可变格式的颜色图像，格式列表里的每一项都要与资源格式有同一个 AFBC 压缩模式。压缩模式由 panfrost 公共层的 `pan_afbc_format` 按架构与 pipe 格式求出，sRGB 先换成线性格式、v9 及以后再把任意类型归到 UNORM：`UNORM`、`_SRGB`、`UINT`、`SINT`、`SNORM` 的同位宽成员因此是同一个模式，同族互转仍可用 AFBC；`R32_UINT` 一类没有压缩模式，与 RGBA8 资源放不进同一个 AFBC 面，可转换格式表里有它时这一资源不用 AFBC。没有格式列表时同样不用 AFBC：压缩模式只能从列表得知，前端装不下格式列表（去重后的格式超过十条）时只带可变位。全允许掩码在这种情况下改按去 AFBC 的修饰符列表建，查询与建立因此选出同一个修饰符与大小。原因：压缩模式不同时按表内格式读写会把压缩数据解释成别的像素，或按错误的面载荷取地址；gallium panfrost 的 `pan_legalize_format` 以同一条件把 AFBC 资源就地转成 u-interleaved [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_resource.c:4257-4300]，D3D12 没有就地转换的时机，只能在建图像时定。深度模板图像不带格式列表（前端不把深度族的格式列表交给 Vulkan），族内互转由视图规则核对，不受这条影响。判定与格式列表的来源见 [可转换格式列表](../relaxed-cast/design.md) 的"AFBC 与 u-interleaved"。

### 可显示路线

可显示资源（呈现区的交换链缓冲）用另外两个掩码：修饰符由前端指定，PanVK 不自己选择，显示控制器才能按它扫描（[可显示资源](../../present/displayable/design.md) 的"计划"）。两者是整值比较的路线，不是类别集合，因此不落在上面三个类别位上：

| 掩码 | 取值 | 修饰符路线 |
|---|---|---|
| `D3D12_IMAGE_LAYOUT_MASK_DISPLAYABLE_AFBC` | 8 | 修饰符列表仅含 AFBC 16×16、SPARSE、YTR（`0x0800000000000051`），格式须是显示控制器能按 AFBC 扫描的 8 位或 10 位 RGB |
| `D3D12_IMAGE_LAYOUT_MASK_DISPLAYABLE_LINEAR` | 16 | 显式线性修饰符，行距取建图像参数的 `row_pitch`（前端适配文件把它转交成 `VkImageDrmFormatModifierExplicitCreateInfoEXT` 的一个平面） |

`R16G16B16A16_FLOAT` 不用 AFBC 路线：可显示计划为它选择线性路线（[可显示资源](../../present/displayable/design.md) 的"布局类别"）。

AFBC 路线仅对显示控制器能扫描的格式成立：8 位的 `B8G8R8A8`、`R8G8B8A8` 与 10 位的 `R10G10B10A2`，连同它们的 sRGB 成员，与内核建分配时的判定 `RkgSurfAfbcFormatOk` 同一口径。这一路线另要求 `panvk_image_can_use_afbc` 的回答成立：格式可压缩、设备报告 AFBC、用途里没有存储与主机拷贝、可变格式在 v9 及以后、不带稀疏位，且没有打开 `NO_AFBC` 调试开关；可变格式的格式列表还要满足"布局类别"一节的压缩模式条件，不满足时写原因拒绝。tiling 与维度的条件由这两条路线与形状判定满足。

两条路线都仅收二维、单 mip、单层、单采样、颜色格式的描述：内核的可显示分配只描述这一形状（`RKG_SURF_PRIV` 的 mip、层与采样数都是 1）。形状、格式或资格不合时，查询与建立都写原因返回失败，PanVK 那两条仅含 assert 的修饰符选择路因此不被调用（AFBC 路线的列表只有一项，选不中时那一入口 assert）。这些拒绝（显式修饰符参数不全、形状不合、AFBC 资格不成立）按原因串登记：查询与建立两个入口各一张表，每种原因各写第一次，之后只计数；前端的 `displayable query failed` 行按布局与返回码分开登记。

判定与转交的代码在前端适配文件 `d3d12_texture_panvk.c`（行距的转交、两侧取值的 `static_assert`）与 PanVK 一侧的 `panvk_d3d12_image.c`（形状、格式与显式修饰符的判定、两条修饰符路线）；掩码取值在 `d3d12_layout_rules.h` 与 `panvk_d3d12.h`（子头 `panvk_d3d12_api_texture.h`）各一份，取值相同。

### 显式修饰符路线

跨 API 共享的纹理按描述块或头部记下的修饰符重建，修饰符取 PanVK 在查询时交回的那一个。这条路线用 `D3D12_IMAGE_LAYOUT_MASK_EXPLICIT_MODIFIER`（取值 `1u << 6`），同样是整值比较的路线：

- 线性且带行距时按显式线性修饰符建（`VkImageDrmFormatModifierExplicitCreateInfoEXT` 的一个平面），行距取建图像参数的 `row_pitch`；只有单 mip、单层生效。
- 其余按只含这一个修饰符的列表建（`VkImageDrmFormatModifierListCreateInfoEXT`）。
- 只收线性、AFBC 0x51 与 16x16 交错三种。描述块不携带其它修饰符；打开方的描述块核对与这一条同口径，修饰符与格式不配时写原因拒绝。
- 创建方按这条路线重建的纹理用于提交纹理的建成后核对：查询与建立共用同一份修饰符与行距，建成后修饰符与大小必须与计划相同。
- 掩码与另外两条整值路线一样不落在三个类别位上；`d3d12_layout_rules.h` 与 `panvk_d3d12.h`（子头 `panvk_d3d12_api_texture.h`）各一份，取值相同。

### 视频线性路线

视频平面格式（NV12、P010）用另一个掩码：`D3D12_IMAGE_LAYOUT_MASK_VIDEO_LINEAR`（取值 `1u << 5`），同样是整值比较的路线。修饰符是显式线性，描述两个平面：`VkSubresourceLayout` 的两项各带该平面在层内的偏移与两个平面共用的行距，层距（`arrayPitch`）多层时给出；三项都取公共层的布局，前端适配文件转交。视频单元按“每层亮度后接色度”取参考帧，PanVK 的自然布局把两个平面各自成段，因此这条路线的偏移、行距与层距都由前端指定。PanVK 一侧的形状、参数核对与可建判定见[图像互通](../image-interop/design.md)，建法与建成后的核对见[视频资源](../../../video/d3d12-video/resources/design.md)。

## 对齐与分配信息

对齐按 `d3d12_layout_rules_alignment(desc, mip0_bytes, alignment_restriction)` 回答，三个答案对应 D3D12 的三个放置对齐 [SDK: um/d3d12.h:801]、[SDK: um/d3d12.h:805]、[SDK: um/d3d12.h:1255]：

| 采样数 | 条件 | 对齐 |
|---|---|---|
| 1 | `AlignmentRestriction` 为 4096、不带 RT 与 DS、mip 0 不超过 64 KiB | 4 KiB |
| 1 | 其余 | 64 KiB |
| 大于 1 | `AlignmentRestriction` 为 65536、mip 0 不超过 4 MiB | 64 KiB |
| 大于 1 | 其余 | 4 MiB |

`AlignmentRestriction` 是运行时经 `pfnCheckResourceAllocationInfo` 给的值 [SDK: um/d3d12umddi.h:4782-4784]。mip 0 的字节数是最细一级 mip 一个 slice 的字节数，由调用方用 `d3d12_texture_rules_mip0_bytes` 计算（texture-resources/design.md 的"最细一级 mip 的字节数"）。门槛的取法与 vkd3d-proton 的小资源判定一致：RT、DS 与多重采样不做 4 KiB 对齐，slice 大小按 `Width × Height × 块字节 ÷ 块面积` 估计 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3075-3092]。视频平面格式一律回答 64 KiB：布局按 64 行取齐排，色度起点与层距都是 64 KiB 的整数倍，4 KiB 的小资源对齐放不下这份布局；而且平面格式的元素字节数是 0，mip 0 的字节数也按 0 回答，按门槛会误落 4 KiB 分支。

分配信息（`D3D12DDI_RESOURCE_ALLOCATION_INFO_0022` [SDK: um/d3d12umddi.h:4769-4780]）按 `d3d12_layout_rules_alloc_info` 合成：

- 视频平面格式的大小与布局不按三种放置方式回答：大小取公共层布局的总大小（后端交回的更大时取后者）按对齐向上取整，与建立入口按同一份布局计算的分配大小相同；三种放置方式下建出的图像是同一份布局，只查视频线性一个掩码。布局是行主序，`Layout` 写 `ROW_MAJOR`（已建资源的分配信息同按这一分支回答）。编码只供参考的层大小按重建帧字节数放大，库拒绝宽高时大小按不支持回答（`UINT64_MAX`）并写原因行，见[视频资源](../../../video/d3d12-video/resources/design.md)。
- 大小：这一描述可能落到的每种放置方式（提交、放置、CPU 可见堆）各按对应掩码查询一次 PanVK，取最大者按对齐向上取整。`d3d12_layout_rules_alloc_masks` 回答要查询的掩码组，掩码相同的放置方式只查一次，仅线性掩码排在最后，不先验排除任何描述。仅线性掩码不是第一个掩码时，它的查询失败（后端回错、交回的量不可用或对齐过大）只说明这一描述不能放进 CPU 可见堆：跳过它，按其余掩码回答，详细开关下写一行原因；第一个掩码失败时整条描述写 `UINT64_MAX`。分配信息在建资源之前回答，必须覆盖之后任何放置方式下 PanVK 交回的大小 [推断]。因此分配信息的大小可以大于某一种放置方式实际用到的大小：256×256 的 `R8G8B8A8_UNORM` 回答 327680（AFBC），放在可映射堆上按线性建、用 262144（开发板实测）。
- 布局（`Layout`）按 `d3d12_layout_rules_alloc_layout` 回答，是运行时做 CPU 读写时用的交错图案 [推断]：行主序描述写 `ROW_MAJOR`；仅线性掩码的查询成功、不是深度模板或多重采样的描述写 `ROW_MAJOR`，不论形状（多级 mip、数组、三维与一维在 CPU 可见堆上按线性建，每个子资源都是行主序）；其余写描述的 `UNDEFINED`。分配信息的入参没有堆的属性，回答按"放在 CPU 可见堆上时的布局"给出。运行时把回答的 `ROW_MAJOR` 填进建立入口的描述，只填 `Layout`、不填 `pRowMajorLayout`：建立入口按布局表区分应用显式要的行主序描述（带表，仅线性）与运行时填回的值（不带表，按普通描述选布局），见 [CPU 访问纹理](../texture-cpu-access/design.md) 的"分配信息的布局"。已建资源的分配信息（`pfnCheckExistingResourceAllocationInfo`）按资源实际的布局类别回答：线性纹理写 `ROW_MAJOR`，默认堆上的 AFBC、u-interleaved 纹理写 `UNDEFINED`。
- 对齐写进 `ResourceDataAlignment`；附加数据的两个大小与两组交错转换填 0，两个附加数据对齐填 1。这几项由缓冲与纹理共用的 `d3d12_resource_allocation_info_init` 填：对齐填 0 时运行时合成不出资源的大小，每个纹理都无法创建（[缓冲资源](../../memory/buffers/design.md) 的"运行时怎样合成大小"）。纹理的数据大小已按数据对齐取整，运行时合成出的大小等于 `ResourceDataSize`。
- 取整后的大小由调用方经 `d3d12_texture_rules_size_in_bounds` 核对 32 位大小字段（texture-resources/design.md 的"大小上限"）。后端交回的对齐大于本条规则回答的对齐、或某个掩码的查询失败时，分配信息无法给出（运行时收到 `UINT64_MAX` 与原因行）。建立时 PanVK 交回的大小不超过分配信息：建立入口按放置对齐取整的大小不低于查询大小（[纹理资源](../texture-resources/design.md) 的"五个资源查询"）。

## 子资源下标

子资源下标与 mip、层、平面的互换按 `d3d12_layout_rules_subresource_index` 与 `d3d12_layout_rules_subresource_split`：

```
Subresource = mip + 层 × MipLevels + 平面 × MipLevels × 层数
```

mip 变化最快，平面最慢；层数对三维是 1（`d3d12_texture_rules_layer_count`）；平面 1 是带模板深度格式的模板平面或视频平面格式的色度平面，两平面的划分见 formats/design.md 的"平面数"。分解与 vkd3d-proton 的相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:2974-2984]。下标在子资源总个数（texture-resources/design.md 的"子资源个数"）之内时，分解与合成互逆；越界的下标由子资源信息的查询拒绝（[纹理资源](../texture-resources/design.md) 的"五个资源查询"）。

## 与其它模块的分工

- 多重采样的采样数与质量档见 [多重采样](../msaa/design.md) 的"采样数与质量档"：本文件的"对齐与分配信息"只按采样数大于 1 走多重采样分支。
- AFBC 头部区间的只读查询见 [放置与别名](../placed-aliasing/design.md) 的"AFBC 头部区间的只读查询"。
- 行主序描述的行距与片距、CPU 可见堆上线性纹理的子资源信息与 1000、1003 的回答见 [CPU 访问纹理](../texture-cpu-access/design.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用途位与建立标志位在本头文件定义，取 Vulkan 的位值，不引 Vulkan 的头 | 纯函数头只依赖 DDI 与本模块的头，x64 档在电脑上单测；相等由前端适配文件的 `static_assert` 在编译期核对 | 直接引 `vulkan_core.h` | [推断] |
| 无类型格式按名字面判定（22 个取值的 switch） | 族回答不区分有无类型；经 `d3d12_format_to_pipe` 判 `PIPE_FORMAT_NONE` 会把深度 DXGI 格式与 `B8G8R8X8_UNORM` 一起误判 | 经 `d3d12_format_to_pipe` 的回答判 | [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_format.c:130-152] |
| 立方兼容的层数不少于 6，补单采样条件 | 立方视图可以从任一面起；Vulkan 的立方可兼容图像单采样，多重采样描述换上该位时图像建立会在 PanVK 一侧失败 | 层数取 6 的倍数；只核维度、层数与宽高 | [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:866-869] |
| 已定型格式也带格式列表 | D3D12 允许已定型资源按转换规则建族内另一格式的视图；不带 `MUTABLE_FORMAT` 时 PanVK 按单一格式挑修饰符，另一格式的视图不合法 | 视图规则对已定型资源只收资源格式本身 | [参考: ext-src/vkd3d-proton/libs/vkd3d/utils.c:186-575] |
| 对齐以 mip 0 字节数为输入，不在本头文件换算 | 对齐判定只看门槛；调用方与单测直接输入门槛值即可核各分支，mip 0 的算法只在 texture-resources 一处 | 在本头文件重算一次 slice 字节数 | [推断] |
| 分配信息按三种放置方式各查询一次取最大 | 分配信息在建资源之前、不知道堆的情况下回答，同一描述可有几种布局，须覆盖之后任何放置方式下 PanVK 交回的大小 | 只按当前放置方式查一次 | [推断] |
| 仅线性掩码照查，失败只说明不能放进 CPU 可见堆 | 能否建出线性图像由后端回答，前端不另写一份先验判定；跳过失败的仅线性掩码，分配信息按其余放置方式给出 | 先验地按深度模板、多重采样不查仅线性（判定与后端的回答可能不一致）；任一掩码失败就拒绝整条描述（4、8、16 采样全部无法创建） | 开发板实测 |
| `Layout` 按 CPU 可见堆上的布局回答 | 运行时只在 CPU 可见堆上做 CPU 读写，要的是那里的交错图案；分配信息查询不带堆，只能按描述回答 | 写 `UNDEFINED`（运行时无图案可用，CPU 读写落空）；按最大的那种布局回答（AFBC 不能用交错图案表达） | 开发板实测 |
| 不带 `pRowMajorLayout` 的 `ROW_MAJOR` 按普通描述选布局 | 运行时只把分配信息回答的 `Layout` 填回建立入口的描述，不填布局表；布局表只有应用声明行主序的二维描述才有 | 见到 `Layout=ROW_MAJOR` 即按线性建（默认堆上的颜色纹理失去 AFBC 与 u-interleaved） | 开发板实测；[参考: ext-src/ms-d3d12core-board/bin/system32/D3D12Core.dll（ARM64X 10.0.26100.9457）中 `CDevice::ComputeRowMajorLayout` 与其调用点的反汇编] |
| 掩码相同的放置方式只查询一次 | 查询是后端调用，去重省去同样的查询；行主序描述三种方式都只允许线性，只查一次 | 三种方式各查一次不去重 | [推断] |

## 术语

| 术语 | 定义 |
|---|---|
| 建图像参数 | 前端交给 PanVK 的 `struct d3d12_image_params`，建一个图像要的取值。 |
| 布局类别 | PanVK 修饰符的归组：线性、u-interleaved、AFBC。掩码的每一位是一类。 |
| 可显示路线 | 可显示资源的两个掩码：修饰符由前端指定（AFBC 16×16 或显式线性），显示控制器按它扫描。 |
| 显式修饰符路线 | 跨 API 共享的纹理按描述块记下的修饰符重建；线性带行距时显式落位，其余按只含一个修饰符的列表。 |
| slice | 一个平面在一级 mip 与一层上的字节数（texture-resources/design.md 的"最细一级 mip 的字节数"）。 |
| 完整链 | mip 级数取到最细一级为 1×1（texture-resources/design.md 的"完整链"）。 |
| 放置方式 | 描述落到哪类内存：提交（隐含堆）、放置（应用给的堆）、CPU 可见堆。 |
