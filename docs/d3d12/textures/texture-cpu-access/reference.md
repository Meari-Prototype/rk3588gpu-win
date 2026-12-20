# CPU 访问纹理的参考

上级：[CPU 访问纹理](README.md)。规则与取舍见 [design.md](design.md)，运行时的规则见 [platform.md](platform.md)。

## 纯函数

行主序描述的行距与片距校验在 `src/panfrost/d3d12/d3d12_layout_rules.h`（header-only，`static inline`），不写日志、不加锁；拒绝时把字段名、原值与原因短语写进 `struct d3d12_texture_rules_error`（`d3d12_texture_rules.h`）。

| 函数 | 入参 | 返回值 | 说明 | 调用方 |
|---|---|---|---|---|
| `d3d12_layout_rules_row_major_valid` | 描述、错误结构（可为空） | 1 收下／0 拒绝 | `pRowMajorLayout` 为空时直接收下；非空时核 `Layout`、维度、mip、层数、采样数、DS 标志、资源格式、行距与片距 | 纹理建立入口、单测 |
| `d3d12_layout_rules_alloc_masks` | 描述、三个掩码的数组 | 掩码个数（1～3） | 带 DS 标志的描述不把 CPU 可见堆的仅线性掩码计入 | 分配信息查询 |

- 校验次序与原因串见 [design.md](design.md) 的"行主序描述"；行距与片距的门槛按 `d3d12_texture_rules_block_geometry` 的块字节与块宽高算。
- `d3d12_layout_rules_row_major_valid` 只核对描述；图像的实际布局由建立入口在图像建出之后用后端子资源入口核对（[design.md](design.md) 的"行主序描述"）。

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12_LAYOUT_ROW_MAJOR_MAX_ELEMENT_SIZE` | 16 | 1003 的 `MaxElementSize`：资源格式的最大块字节 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_mod.c:617-691] |
| `D3D12_LAYOUT_ROW_MAJOR_BASE_OFFSET_ALIGNMENT` | 64 | 1003 的 `BaseOffsetAlignment`：显式线性布局的子资源偏移对齐 |
| `D3D12_LAYOUT_ROW_MAJOR_PITCH_ALIGNMENT` | 64 | 1003 的 `PitchAlignment`，同时是行距的校验门槛 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_layout.h:175-231] |
| `D3D12_LAYOUT_ROW_MAJOR_DEPTH_PITCH_ALIGNMENT` | 64 | 1003 的 `DepthPitchAlignment`，同时是片距的校验门槛 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_mod.c:617-691] |
| `D3D12_IMAGE_LAYOUT_MASK_LINEAR_ONLY` | 线性一位 | CPU 可见堆与行主序描述交到 PanVK 的布局类别掩码（[纹理布局](../layouts/README.md)） |

## 子资源信息

`d3d12_texture_check_subresource_info` 在 `src/panfrost/d3d12/d3d12_texture.c`，声明在 `d3d12_texture.h`；资源模块把 `pfnCheckSubresourceInfo` 的纹理分支交给它。

| 项 | 内容 |
|---|---|
| 入参 | 设备、已建的纹理资源、子资源下标、输出结构 |
| 子资源下标 | `mip + 层 × MipLevels + 平面 × MipLevels × 层数`，三维的层数为 1；越界时写原因、输出全 0 |
| 线性布局 | 偏移、行距（`RowStride`）与片距（`DepthStride`）来自后端交回的子资源布局；层距已并入偏移 |
| u-interleaved、AFBC | 只写偏移，行距与片距写 0；原因见 [design.md](design.md) 的"CPU 可见堆上的纹理" |
| 后端缺席或查询失败 | 写原因、输出全 0 |

## 日志行

所有拒绝都写对象、字段与取值；同一原因只写第一次，之后只计数。

| 日志行 | 何时写 |
|---|---|
| `pfnCreateHeapAndResource: texture in heap <地址> rejected: format <号>, <宽>x<高>, SampleDesc.Count=<采样数>, Flags=0x<位>: the texture is a depth-stencil texture: the D3D12 runtime does not create depth-stencil textures in a CPU-mappable heap, the heap's CPUPageProperty=<值>, return E_NOTIMPL (0x80000001)` | CPU 可见堆上的深度模板纹理 |
| `pfnCreateHeapAndResource: texture in heap <地址> rejected: format <号>, <宽>x<高>, SampleDesc.Count=<采样数>, Flags=0x<位>: the texture is multisampled: a CPU-mappable heap holds linear textures only and a linear image has 1 sample, the heap's CPUPageProperty=<值>, return E_NOTIMPL (0x80000001)` | CPU 可见堆上的多重采样纹理 |
| `pfnMapHeap: heap <地址> hAllocation=0x<句柄> -> CPU pointer <指针> (map count <n>)`（第一次映射另写 `size=<字节数>, CPUPageProperty=<值>`） | 详细开关：交给运行时的映射指针 |
| `pfnCheckSubresourceInfo: CPU view of texture <对象> Subresource=<下标> (plane=<平面>, mip=<级>, layer=<层>): heap CPU pointer <指针> + texture offset <偏移> + subresource offset <偏移> = <地址>, row stride <行距>, depth stride <片距>, <n> bytes scanned, <n> nonzero; row 0: [<8 字节>], row 1: [<8 字节>], row <末行>: [<8 字节>]` | 详细开关，仅线性布局：驱动一侧按子资源信息看到的映射内存（扫描这个子资源的全部字节，三维时含全部片，最多 16 MiB；扫描时持有堆的映射锁，运行时不能同时解除映射）；堆没有映射时写 `heap <地址> is not mapped, nothing is read`。读法见 [testing.md](testing.md) 的"开发板上的检查" |
| `pfnCheckResourceAllocationInfo: texture format <号> (<pipe 格式>), <宽>x<高>x<深或层>, mips <级数>, samples <采样数>, Flags=0x<位>: layout mask 0x1 (CPU-visible heap): <原因>, the texture cannot be placed in a CPU-visible heap; the allocation info covers the other placements` | 详细开关：仅线性掩码的查询失败被跳过（不是拒绝），它交回的大小不计入分配信息，这一描述的 `Layout` 写 `UNDEFINED`；原因是 `the backend query failed (HRESULT 0x<值>)`、`the backend returned an unusable result (size=<字节>, planes=<n>, layout=0x<类别>)` 或 `the image alignment=<字节> is larger than the placement alignment=<字节>`。PanVK 一侧为这次查询写的 `panvk_d3d12: image not buildable: layout mask 0x1 (linear tiling), …` 与其余掩码分开计数，不占后者第一次写原因的机会，见[内部接口的参考](../../backend/internal-api/reference.md)的日志表 |
| `pfnCreateHeapAndResource: texture desc rejected: ResourceType=<类型>, <字段>=<值> (<原因>), return 0x80070057` | 行主序描述的行距或片距不合格（字段是 `pRowMajorLayout->RowPitch`、`pRowMajorLayout->SlicePitch` 或其它的描述字段） |
| `pfnCreateHeapAndResource: the row-major layout of format <号>, <宽>x<高> cannot be produced: the image has row pitch <字节> and slice pitch <字节>, the resource desc asks RowPitch=<字节> and SlicePitch=<字节>, the image is destroyed and the texture is not created, return E_NOTIMPL (0x80000001)` | 图像的实际线性布局与描述要求的行距或片距不同 |
| `pfnCreateHeapAndResource: querying the layout of a row-major texture failed: ... , the image is destroyed and the texture is not created, return 0x<码>` | 行主序描述的子资源查询失败 |
| `pfnGetCaps: Type=1000 DataSize=<大小> answer=<摘要>` | 1000 每版第一次回答：12 字节的摘要是 `layouts=0 swizzles=0 64KB_swizzle=FALSE (no row-major field in this version)`，16 字节是 `layouts=0 swizzles=0 row_major=FALSE 64KB_swizzle=FALSE` |
| `pfnGetCaps: Type=1060 DataSize=20 answer=layouts=0 swizzles=0 row_major=FALSE 64KB_swizzle=FALSE` | 1060 的结构形式第一次回答（11_0 及以上等级建设备时） |
| `pfnGetCaps: Type=1003 DataSize=20 answer=MaxElementSize=16 BaseOffsetAlignment=64 PitchAlignment=64 DepthPitchAlignment=64 flags=0` | 1003 第一次回答 |
| `pfnGetCaps: Type=1003 pInfo=<NULL\|set> layout=<值> functional unit=<值> ... answer the row-major subcaps` | 1003 的 `pInfo` 为空、布局不是行主序或功能单元超出枚举（同一类型只写第一次） |

1000、1003 与 1060 的详细行在 `RK_D3D12_VERBOSE` 打开时每次写，摘要是同一段文本（[能力回答的参考](../../loading/caps/reference.md)）。
