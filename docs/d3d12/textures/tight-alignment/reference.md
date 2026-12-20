# 紧密放置对齐的参考

上级：[紧密放置对齐](README.md)。规则与取舍见 [design.md](design.md)。

## 纯函数

规则在 `src/panfrost/d3d12/d3d12_resource_rules.h` 与 `d3d12_layout_rules.h`（header-only，`static inline`），不写日志、不加锁。拒绝时把字段名、原值与原因短语写进 `struct d3d12_resource_rules_error` 或 `struct d3d12_texture_rules_error`。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_resource_rules_tight` | 资源描述 | 1 收紧／0 不收紧 | 带 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`、不带 `CROSS_ADAPTER`、`Layout` 不是两种 64 KiB 平铺布局 |
| `d3d12_resource_allocation_info` | 资源描述、`AlignmentRestriction`、输出 | 无 | 缓冲的分配信息。收紧时数据大小等于 `Width`、数据对齐 `max(限制, 256)`；`Width` 与限制的取值按"缓冲"规则回答；限制为 0 或非 2 的幂时写 `UINT64_MAX` |
| `d3d12_resource_placement_size` | 资源描述 | 分配大小 | 收紧时 `align(Width, 256)`，否则 `align(Width, 64 KiB)` |
| `d3d12_resource_placement_alignment` | 资源描述 | 偏移对齐 | 收紧时 256，否则 64 KiB |
| `d3d12_resource_placement_valid` | 偏移、分配大小、偏移对齐、堆类别、堆标志、堆大小、错误结构 | 1 收下／0 拒绝 | 依次核对偏移对齐、偏移加大小不超过堆、堆的类别位；原因短语按对齐取值写 `is not 256 B aligned` 或 `is not 64 KiB aligned` |
| `d3d12_layout_rules_alignment` | 资源描述、mip 0 字节数、`AlignmentRestriction` | 纹理对齐 | 收紧时非多重采样在限制不大于 4096 时按小资源那一支判，多重采样在限制不大于 65536 时按 64 KiB 那一支判；结果取与限制的较大者。视频平面格式仍回 64 KiB |

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT` | 0x8000 | 运行时只在能力 1089 报告支持之后交来这一位 [SDK: um/d3d12umddi.h:396] |
| `D3D12_RESOURCE_TIGHT_PLACEMENT_ALIGNMENT` | 256 | 紧密缓冲的取整与偏移对齐；放置缓冲的对齐上限 [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:58-69] |
| `D3D12_RESOURCE_PLACEMENT_ALIGNMENT` | 65536 | 不收紧时的取整与对齐 |
| `D3D12_RESOURCE_COMMITTED_TIGHT_ALIGNMENT` | 4096 | 紧密提交缓冲的分配信息对齐（`d3d12_resource.c` 内的常量）[参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:71-85] |
| `D3D12_LAYOUT_ALIGNMENT_SMALL` | 4096 | 小资源纹理的对齐 |
| `D3D12_LAYOUT_ALIGNMENT_DEFAULT` | 65536 | 纹理的缺省与多重采样小资源的对齐 |
| `D3D12_LAYOUT_ALIGNMENT_MSAA` | 4194304 | 大尺寸多重采样纹理的对齐 |
| `D3D12DDICAPS_TYPE_TIGHT_ALIGNMENT_TIER_0111` | 1089 | 紧密对齐的层级 |
| `D3D12DDI_TIGHT_ALIGNMENT_TIER_1` | 1 | 缓冲支持紧密对齐 [SDK: um/d3d12umddi.h:13847-13851] |

## 能力

| 类型 | 结构 | 回答 |
|---|---|---|
| 1089 | `D3D12DDI_TIGHT_ALIGNMENT_TIER_DATA_0111` | `SupportTier=1`（`D3D12DDI_TIGHT_ALIGNMENT_TIER_1`） |
| 1090 | `D3D12DDI_GUID_TEXTURE_LAYOUT_TIER_DATA_0111` | `GuidTextureLayoutTier=0`（`NOT_SUPPORTED`） |
| 1092 | `D3D12DDI_GUID_TEXTURE_LAYOUT_GUID_SUPPORT_DATA_0111` | `GuidSupported=FALSE` |

## 资源的分配信息

| 入口 | 缓冲的回答 |
|---|---|
| `pfnCheckResourceAllocationInfo` | 按描述与 `AlignmentRestriction` 回答；限制不是 2 的幂时写 `UINT64_MAX` 并写原因 |
| `pfnCheckExistingResourceAllocationInfo` | 按对象里记下的对齐回答，与建立时相同：不收紧 65536、紧密的放置缓冲 256、紧密的提交缓冲 4096 |

纹理的已建资源回答取建立时记下的放置对齐（非多重采样 4096、多重采样 65536），见[纹理布局的参考](../layouts/reference.md)。

## 日志行

| 时机 | 行 |
|---|---|
| 缓冲建成 | `pfnCreateHeapAndResource: buffer <缓冲> created in heap <堆>: offset=…, size=…, Width=…, Flags=0x…, tight=<0 或 1>, GPU address=0x…, hAllocation=0x…, InitialBarrierLayout=…`。`tight=1` 表示按紧密对齐回答分配信息与放置 |
| 分配信息的答复 | `pfnCheckResourceAllocationInfo: buffer Width=… -> ResourceDataSize=… ResourceDataAlignment=… AdditionalDataHeaderAlignment=… AdditionalDataAlignment=… Layout=…, runtime SizeInBytes=…`。收紧时 `ResourceDataSize` 等于 `Width`、`ResourceDataAlignment` 是 `max(限制, 256)` |
| 限制不是 2 的幂 | `pfnCheckResourceAllocationInfo: buffer allocation info rejected: AlignmentRestriction=<十进制> is not a power of two (0 fails this check too), Width=<十进制> Flags=0x<8 位十六进制>, the runtime cannot synthesize a heap for this alignment, ResourceDataSize is written as UINT64_MAX (0xffffffffffffffff)`。同一原因只写第一次 |
| 放置偏移不合格 | `pfnCreateHeapAndResource: buffer placement rejected: ReuseBufferGPUVA.BaseAddress.UMD.Offset=<十进制> (is not 256 B aligned), ...`；偏移加分配大小越过堆尾时原因短语是 `offset plus size exceeds the heap` |
| 能力的回答 | `pfnGetCaps: Type=1089 DataSize=4 answer=SupportTier=1 (TIER_1)` |

纹理的分配信息只在详细开关打开时写一行（`d3d12_texture.c`）；纹理的拒绝行按纹理模块的日志行写。
