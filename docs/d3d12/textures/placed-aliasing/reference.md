# 放置与别名的参考

上级：[放置与别名](README.md)。规则与取舍见 [design.md](design.md)。

## 纯函数

类别判定与放置校验在 `src/panfrost/d3d12/d3d12_resource_rules.h`（header-only，`static inline`），不写日志、不加锁；拒绝时把字段名、原值与原因短语写进 `struct d3d12_resource_rules_error`。

| 函数 | 入参 | 返回值 | 说明 | 调用方 |
|---|---|---|---|---|
| `d3d12_resource_placement_category` | 描述 | 类别号 | 缓冲、普通纹理、RT_DS 纹理三类之一 | 缓冲与纹理的放置入口 |
| `d3d12_resource_heap_allows_category` | 堆标志、类别号、错误结构 | 1 收下／0 拒绝 | 缓冲要 `BUFFERS`，普通纹理要 `NON_RT_DS_TEXTURES`，RT_DS 纹理要 `RT_DS_TEXTURES`；另两类位不影响 | `_placement_valid`、纹理入口 |
| `d3d12_resource_placement_valid` | 偏移、分配大小、类别号、堆标志、堆大小、错误结构 | 1 收下／0 拒绝 | 依次核对 64 KiB 对齐、偏移加大小不超过堆、堆的类别位 | 缓冲的放置入口 |

- 三个函数都按校验过的描述回答；表外的类别号由 `_heap_allows_category` 写原因拒绝。
- 纹理入口不用 64 KiB 的固定对齐：它按 PanVK 交回的大小与 `AlignmentRestriction` 算对齐（[纹理布局](../layouts/README.md)），第 1、2 步写在纹理入口里，第 3 步调 `_heap_allows_category`。

## 头部区间查询

`d3d12_texture_afbc_header_range` 在 `src/panfrost/d3d12/d3d12_texture.c`，声明在 `d3d12_texture.h`。

| 项 | 内容 |
|---|---|
| 入参 | 设备、已建的纹理资源、子资源下标、两个 `uint64_t *` 输出 |
| 返回 | 真：两个输出写头部区间（相对图像起点的偏移与字节数）；假：没有可用的头部，两个输出不写 |
| 区间口径 | 从子资源的起点到载荷起点（含为载荷对齐垫的部分），三维按第一个 Z 片（[图像互通](../image-interop/design.md) 的"子资源的口径"） |
| 返回假的情形 | 布局不是 AFBC（不调后端、不写原因）、后端交回零长度（视为没有头部，不写原因）、对象没建出、下标在子资源个数之外、后端缺席、后端查询失败、后端交回的区间不合口径（头部不从子资源起点开始、头部不小于子资源、子资源越过分配大小）、输出指针为空 |
| 调用方 | 屏障与清除模块：按区间清零头部即把子资源变成颜色 0 的纯色块；别名分析按同一段核对旧内存 |
| 日志 | 成功行只在详细开关下写；除"布局不是 AFBC"与"后端交回零长度"两种没有头部的情形外，其余情形各写一次原因（输出指针为空、对象没建出、下标越界、后端缺席、后端查询失败、后端交回的区间不合口径），写明对象、下标与判定用的取值或错误码，输出指针为空时写两个指针 |

## 头部片查询

`d3d12_texture_afbc_header_slices` 与头部区间查询在同一对源文件中，原型是 `bool d3d12_texture_afbc_header_slices(dev, resource, subresource, out_count, out_stride)`。

| 项 | 内容 |
|---|---|
| 返回 | 真：`out_count` 写段数、`out_stride` 写片距；假：首段不可用或三维片区间越界，两个输出不写 |
| 三维 | 段数是 `max(1, DepthOrArraySize >> mip)`，片距是 `depth_pitch`；首段由 `d3d12_texture_afbc_header_range` 给出 |
| 二维与数组 | 段数 1、片距 0 |
| 边界 | `afbc_header_offset + (count - 1) * stride + afbc_header_size` 不得超过 `offset + size`；乘法回绕同样拒绝 |
| 返回假的其他情形 | 输出指针为空、对象没建出、布局不是 AFBC、下标越界、后端缺席或查询失败、后端交回零长度或首段不合口径 |
| 越界原因行 | `d3d12_texture_afbc_header_slices: texture %p, Subresource=%u: %u slices of %llu bytes at offset=%llu with stride=%llu end past the subresource (offset=%llu, size=%llu), no slice count is written` |

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12DDI_HEAP_FLAG_NON_RT_DS_TEXTURES` | 0x2 | 不带 RT 与 DS 标志的纹理 |
| `D3D12DDI_HEAP_FLAG_BUFFERS` | 0x4 | 缓冲 |
| `D3D12DDI_HEAP_FLAG_RT_DS_TEXTURES` | 0x20 | 带 RT 或 DS 标志的纹理 [SDK: um/d3d12umddi.h:307-317] |
| `D3D12_IMAGE_LAYOUT_MASK_ALL` | 线性、u-interleaved、AFBC 三位全置 | 提交纹理与带 RT 或 DS 的放置纹理 |
| `D3D12_IMAGE_LAYOUT_MASK_NO_AFBC` | 线性、u-interleaved | 不带 RT 与 DS 的放置纹理 |
| `D3D12_IMAGE_LAYOUT_MASK_LINEAR_ONLY` | 线性 | CPU 可见堆与行主序描述（[纹理布局](../layouts/README.md)） |

## 日志行

类别有关的拒绝由放置入口写，字段名与原因短语取自上面三个纯函数：

- 缓冲：`pfnCreateHeapAndResource: buffer placement rejected: <字段>=<取值> (<原因>), ...`
- 纹理：`pfnCreateHeapAndResource: texture placement rejected: <字段>=<取值> (<原因>), heap=<地址> size=<字节数>, ...`

同一原因只写第一次，之后只计数。头部区间查询的失败行以 `d3d12_texture_afbc_header_range:` 开头，写明纹理地址、子资源下标与判定用的取值。
