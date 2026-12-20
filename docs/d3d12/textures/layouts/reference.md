# 纹理布局的参考

上级：[纹理布局](README.md)。规则与取舍见 [design.md](design.md)。

## 纯函数

全部在 `src/panfrost/d3d12/d3d12_layout_rules.h`（header-only，`static inline`）。不分配内存、不写日志、不加锁；只依赖 DDI 头（经 `d3d12_adapter.h`）、`d3d12_format.h` 的格式换算与 `d3d12_texture_rules.h` 的完整链级数，不引 PanVK 与 kmod 的头。

| 函数 | 入参 | 返回值 | 说明 | 调用方 |
|---|---|---|---|---|
| `d3d12_layout_rules_image_params` | 描述、布局类别掩码、`struct d3d12_image_params *` | 无 | 描述换算成建图像参数（用途位、建立标志位与可转换格式表） | 建立入口、分配信息查询 |
| `d3d12_layout_rules_view_formats` | 描述、`const DXGI_FORMAT **`、`unsigned *` | 无 | 资源可用的视图格式（可转换格式表或格式转换表的一行，不含资源格式本身） | 建图像参数、视图规则 |
| `d3d12_layout_rules_view_format_allowed` | 描述、视图格式 | `bool` | 视图格式是资源格式本身或在上一项的表里 | 视图规则 |
| `d3d12_layout_rules_layout_mask` | 描述、是否提交、堆能否被 CPU 映射 | 掩码 | 按放置方式与堆的 CPU 属性挑允许的布局类别 | 建立入口、`_alloc_masks` |
| `d3d12_layout_rules_alloc_masks` | 描述、`unsigned masks[3]` | 个数（1～3） | 三种放置方式各一个掩码，相同的只回一次 | 分配信息查询 |
| `d3d12_layout_rules_alignment` | 描述、mip 0 字节数、`AlignmentRestriction` | 4096、65536 或 4194304 | 分配对齐 | 建立入口（按较小的一组核对放置偏移）、分配信息查询 |
| `d3d12_layout_rules_alloc_info` | 描述、最大查询大小、对齐、`D3D12DDI_RESOURCE_ALLOCATION_INFO_0022 *` | 无 | 大小按对齐向上取整，对齐与布局写进分配信息 | 分配信息查询 |
| `d3d12_layout_rules_subresource_index` | mip 级数、层数、mip、层、平面 | `uint64_t` 下标 | `mip + 层 × 级数 + 平面 × 级数 × 层数` | 后续的拷贝、屏障与视图模块 |
| `d3d12_layout_rules_subresource_split` | 下标、mip 级数、层数、三个 `unsigned *` | 无 | 分解出 mip、层与平面 | 子资源信息查询 |
| `d3d12_layout_rules_row_major_valid` | 描述、错误结构（可为空） | 1 收下／0 拒绝 | 行主序描述的行距与片距；规则归 [CPU 访问纹理](../texture-cpu-access/reference.md) | 纹理建立入口 |

- 掩码类函数都按收下的描述回答；调用前先经 `d3d12_texture_rules_desc_valid` 校验。
- `_alignment` 的 mip 0 字节数由调用方用 `d3d12_texture_rules_mip0_bytes` 算，本头文件不重算（[纹理资源](../texture-resources/reference.md)）。

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12_IMAGE_USAGE_TRANSFER_SRC`、`_TRANSFER_DST`、`_SAMPLED`、`_STORAGE`、`_COLOR_ATTACHMENT`、`_DEPTH_STENCIL_ATTACHMENT` | `1<<0`～`1<<5` | 用途位，与 `VkImageUsageFlags` 相等 |
| `D3D12_IMAGE_CREATE_MUTABLE_FORMAT`、`_CUBE_COMPATIBLE`、`_2D_ARRAY_COMPATIBLE`、`_BLOCK_TEXEL_VIEW_COMPATIBLE` | `1<<3`、`1<<4`、`1<<5`、`1<<7` | 建立标志位，与 `VkImageCreateFlags` 相等 |
| `D3D12_IMAGE_LAYOUT_LINEAR`、`_U_INTERLEAVED`、`_AFBC` | `1<<0`、`1<<1`、`1<<2` | 布局类别的掩码位 |
| `D3D12_IMAGE_LAYOUT_MASK_ALL` | 三位全置 | 提交纹理与带 RT、DS 的放置纹理 |
| `D3D12_IMAGE_LAYOUT_MASK_NO_AFBC` | 线性与 u-interleaved | 不带 RT、DS 的放置纹理 |
| `D3D12_IMAGE_LAYOUT_MASK_LINEAR_ONLY` | 线性 | CPU 可见堆与行主序描述 |
| `D3D12_IMAGE_LAYOUT_MASK_DISPLAYABLE_AFBC` | `1<<3` | 可显示资源的 AFBC 路线：修饰符列表只有 AFBC 16×16、SPARSE、YTR 一项 |
| `D3D12_IMAGE_LAYOUT_MASK_DISPLAYABLE_LINEAR` | `1<<4` | 可显示资源的线性路线：显式线性修饰符，行距取建图像参数的 `row_pitch` |
| `D3D12_LAYOUT_ALIGNMENT_SMALL`、`_DEFAULT`、`_MSAA` | 4096、65536、4194304 | 三个放置对齐 [SDK: um/d3d12.h:1255]、[SDK: um/d3d12.h:805]、[SDK: um/d3d12.h:801] |
| `D3D12_LAYOUT_SMALL_MIP0_MAX`、`_MSAA_SMALL_MIP0_MAX` | 64 KiB、4 MiB | 两个对齐分支的 mip 0 门槛 |

## 日志行

本模块不写日志：函数只回答取值，拒绝与日志由调用方（[纹理资源](../texture-resources/reference.md) 的入口）写。
