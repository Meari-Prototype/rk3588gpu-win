# 可转换格式列表的参考

上级：[可转换格式列表](README.md)。规则与取舍见 [design.md](design.md)。

## 函数与结构

| 名称 | 文件 | 说明 |
|---|---|---|
| `d3d12_layout_rules_castable_valid` | `src/panfrost/d3d12/d3d12_layout_rules.h` | 核对描述自带的可转换格式表。收下回 `true`；拒绝回 `false` 并填 `struct d3d12_layout_rules_castable_error` |
| `d3d12_layout_rules_format_usage_mask` | 同上 | 一个格式的用途掩码（颜色附件、存储图像、深度模板附件），只看格式表 |
| `d3d12_layout_rules_image_params` | 同上 | 描述换算成建图像参数；资源格式缺用途而表内有时加 `D3D12_IMAGE_CREATE_EXTENDED_USAGE` |
| `d3d12_resource_buffer_desc_valid` | `src/panfrost/d3d12/d3d12_resource_rules.h` | 缓冲的描述校验；缓冲的表只收 `DXGI_FORMAT_UNKNOWN` |
| `d3d12_texture_view_block_cast_range_valid` | `src/panfrost/d3d12/d3d12_texture_view_rules.h` | 压缩资源的非压缩视图只许一级 mip、一层（[纹理视图](../texture-views/reference.md)的"压缩资源的非压缩视图的范围"） |

`struct d3d12_layout_rules_castable_error` 的字段：

| 字段 | 内容 |
|---|---|
| `field` | 拒绝的对象不是表里的某一项时写成字段名：`pCastableFormats`（表指针为空）或 `Format`（用途的并集不足）；表里的某一项时为空 |
| `index` | 表里的下标；`field` 非空时无意义 |
| `format` | 拒绝对象的 DXGI 格式 |
| `pipe` | 拒绝对象的 pipe 格式，供日志写格式名；没有对应项时是 `PIPE_FORMAT_NONE` |
| `reason` | 英文原因短语，调用方直接写进日志行 |

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12_IMAGE_CREATE_EXTENDED_USAGE` | `1u << 8` | 用途由视图格式满足，与 `VK_IMAGE_CREATE_EXTENDED_USAGE_BIT` 相等（`d3d12_texture_panvk.c` 有编译期核对） |
| `D3D12_LAYOUT_USAGE_COLOR` | `1u << 0` | 颜色附件的用途位（内部掩码） |
| `D3D12_LAYOUT_USAGE_STORAGE` | `1u << 1` | 存储图像的用途位（内部掩码） |
| `D3D12_LAYOUT_USAGE_DEPTH_STENCIL` | `1u << 2` | 深度模板附件的用途位（内部掩码） |

## 原因短语

| 原因 | 触发的输入 |
|---|---|
| `is NULL while NumCastableFormats is not 0` | 表非空而指针为空 |
| `is not DXGI_FORMAT_UNKNOWN: a buffer's castable format list may only contain DXGI_FORMAT_UNKNOWN` | 缓冲的表里有别的取值 |
| `is not a DXGI format in the format table` | 表项的取值不在格式表里 |
| `is a planar video format` | 表项是 `NV12` 或 `P010` |
| `has no element or block size` | 表项没有元素或块的字节数（无法建出资源） |
| `has a block size that differs from the resource format's block size` | 压缩资源转压缩格式，块字节不同 |
| `has an element size that differs from the resource format's block size` | 压缩资源转非压缩格式，元素字节不等于块字节 |
| `is block-compressed while the resource format is not` | 非压缩资源的表里有压缩格式 |
| `has an element size that differs from the resource format's element size` | 非压缩资源转非压缩格式，元素字节不同 |
| `does not support every usage the resource flags require, and neither does any typed format in the castable format list (...)` | 资源格式与表的用途并集缺少资源标志要求的用途 |

## 日志行

两个入口各写一行，同一原因（原因串）只写第一次：

- 建立：`pfnCreateHeapAndResource: castable format list rejected: pCastableFormats[<i>]=<n> (<格式名>): <原因>; resource Format=<n> (<格式名>), Flags=0x<x>, NumCastableFormats=<n>, return E_INVALIDARG (0x80070057)`
- 分配信息：同上，入口名换成 `pfnCheckResourceAllocationInfo`，后果换成 `ResourceDataSize is written as UINT64_MAX (0xffffffffffffffff)`。

表指针为空或用途的并集不足时，对象写成 `pCastableFormats=<n> (<格式名>)` 或 `Format=<n> (<格式名>)`，没有下标。缓冲的拒绝行由缓冲描述那一行写出：`pfnCreateHeapAndResource: buffer desc rejected: <字段>=<取值> (<原因>), return E_INVALIDARG (0x80070057)`，字段名带下标。

## 与调用方的关系

- 建立入口在 `d3d12_texture_desc_check`（`d3d12_texture.c`）里核对，先于堆、后端与图像参数的任何使用；打开共享纹理的入口描述里没有表，不走核对。
- 分配信息入口在 `d3d12_texture_check_allocation_info` 里按同一函数核对，先于任何后端查询。
- 视图规则按纹理对象描述副本里的表核对视图格式（[纹理视图](../texture-views/design.md) 的"校验"第 6 条）；表外的格式不能作视图格式。
