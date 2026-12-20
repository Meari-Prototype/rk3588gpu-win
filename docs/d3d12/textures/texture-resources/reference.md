# 纹理资源的参考

上级：[纹理资源](README.md)。校验规则、对象与取舍见 [design.md](design.md)。

## 纯函数

全部在 `src/panfrost/d3d12/d3d12_texture_rules.h`（header-only，`static inline`），只依赖 `d3d12umddi.h` 与 `d3d12_format.h` 的回答，不依赖 PanVK 与 kmod。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_texture_rules_desc_valid` | 描述，可选的 `struct d3d12_texture_rules_error *` | 收下 1，拒绝 0 | 按固定次序校验 `ResourceType`、`Width`、`Height`、`DepthOrArraySize`、`MipLevels`、`Layout`、`Flags`、`CreateAtVirtualAddress` |
| `d3d12_texture_rules_layer_count` | 描述 | 数组层数 | 三维回 1，其余取 `DepthOrArraySize` |
| `d3d12_texture_rules_subresource_count` | 描述 | `uint64_t` 子资源个数 | mip × 层 × 平面，按 64 位算 |
| `d3d12_texture_rules_full_mip_count` | 宽、高、深 | 级数 | `floor(log2(最宽一边)) + 1` |
| `d3d12_texture_rules_block_geometry` | DXGI 格式、深度模板标志、输出 | 无 | 一个块的字节数与块宽高 |
| `d3d12_texture_rules_mip0_bytes` | 格式、深度模板标志、宽、高 | `uint64_t` | 最细一级 mip 一个 slice 的字节数 |
| `d3d12_texture_rules_size_in_bounds` | `uint64_t` 字节数，可选错误结构 | 收下 1，超限 0 | 超过 32 位大小字段时回 `E_OUTOFMEMORY` |

辅助函数 `d3d12_texture_rules_reject` 记一次拒绝；只需要判定、不写日志时错误结构可以传空。

## 纹理对象的入口

声明在 `src/panfrost/d3d12/d3d12_texture.h`，实现在同名 `.c` 文件。资源对象与缓冲共用 `struct d3d12_resource`（`d3d12_resource.h`），纹理字段是其中的 `struct d3d12_texture_state`。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_texture_is_created` | 纹理字段 | 真/假 | 图像句柄非空即为已建出 |
| `d3d12_texture_create_at` | 设备、堆、描述、是否提交、偏移、资源对象 | `HRESULT` | 校验、查询、放置校验、建图像并绑定，填资源对象与纹理字段 |
| `d3d12_texture_destroy` | 设备、资源对象 | 无 | 释放 PanVK 图像；没建出时不动作 |

`pfnCreateHeapAndResource` 的资源部分由资源模块的 `d3d12_resource_create` 完成：它先取堆与偏移（与堆一起建时是刚建出的堆、偏移 0；放置时经 `hHeap` 或基资源解析，规则见[堆](../../memory/heaps/design.md) 的"放置资源怎样指明堆"，找不到堆时写 `resource placement rejected:` 一行并回 `E_INVALIDARG`），再按 `ResourceType` 分派到 `d3d12_texture_create_at`，建成的纹理挂到堆的资源链上；`pfnDestroyHeapAndResource` 的资源分支按资源类型分派到 `d3d12_texture_destroy`。`d3d12_resource_private_size` 回答两类资源共用的对象大小。

## 资源查询的入口

声明在 `src/panfrost/d3d12/d3d12_texture.h`，由 `d3d12_resource.c` 的五个查询按资源类型分派。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_texture_check_allocation_info` | 设备、描述、`AlignmentRestriction`、`D3D12DDI_RESOURCE_ALLOCATION_INFO_0022 *` | 无 | `pfnCheckResourceAllocationInfo` 的纹理分支；每种放置方式各查询一次后端取最大者，无法给出时写 `UINT64_MAX` 与原因 |
| `d3d12_texture_check_existing_allocation_info` | 设备、资源对象、分配信息输出 | 无 | `pfnCheckExistingResourceAllocationInfo` 的纹理分支；按建立时记下的分配大小与对齐回答 |
| `d3d12_texture_check_subresource_info` | 设备、资源对象、子资源下标、`D3D12DDI_SUBRESOURCE_INFO *` | 无 | `pfnCheckSubresourceInfo` 的纹理分支；线性布局写偏移、行距与片距，u-interleaved 与 AFBC 只写偏移 |

纹理的虚拟地址查询（回 0）与分配句柄查询（取所在堆的 `D3DKMT_HANDLE`）由资源模块直接回答，没有单独的纹理入口。输出指针为空、对象没建出时的原因为各入口自己写（见下面的日志行）。

返回码：描述任何字段不合格回 rules 给出的 `HRESULT`（`E_INVALIDARG`，大小超限是 `E_OUTOFMEMORY`）；堆没有建出、放置偏移或堆的类别位不合格回 `E_INVALIDARG`；后端查询或建图像失败回它的 `HRESULT`（查询与建立共用的折算规则见 [后端表](../../backend/internal-api/reference.md)）；后端没有这一项回 `E_FAIL`。

## 纹理字段

| 字段 | 来源 | 说明 |
|---|---|---|
| `image` | 后端建立交回 | PanVK 图像句柄，不透明 |
| `format` | 描述 | 资源格式（DXGI 格式） |
| `plane_count` | 后端查询交回 | 平面数，带模板的深度格式为 2 |
| `layout` | 后端查询交回 | 布局类别，`D3D12_IMAGE_LAYOUT_LINEAR`、`_U_INTERLEAVED`、`_AFBC` 之一 |
| `sample_count`、`sample_quality` | 描述 | 采样数与质量档，供多重采样与渲染通道读取 |
| `sample_style` | `d3d12_texture_rules_sample_style` | 质量档归出的采样样式，`D3D12_TEXTURE_SAMPLE_STYLE_STANDARD` 或 `_CENTERED`，渲染通道按它设采样位置 |
| `subresource_count` | `d3d12_texture_rules_subresource_count` | mip × 层 × 平面，按 64 位算 |
| `allocation_alignment` | 建立时的放置对齐 | 分配信息与子资源查询按它回答，与建立时核对过的偏移一致 |
| `initial_barrier_layout` | 描述 | 初始屏障布局的原值 |

## 日志行

| 时机 | 行 |
|---|---|
| 建成 | `pfnCreateHeapAndResource: texture <对象> created in heap <堆>: type <1D\|2D\|3D>, <宽>x<高>x<深或层>, mips <级数>, samples <采样数>, format <DXGI 格式号> (<pipe 名>), layout <linear\|u-interleaved\|afbc>, planes <平面数>, offset=<偏移>, size=<分配大小>, alignment=<对齐>, Flags=0x<标志>, GPU address=0x<地址>, hAllocation=0x<句柄>` |
| 销毁 | `pfnDestroyHeapAndResource: texture <对象> destroyed: heap <堆>, offset=<偏移>, size=<分配大小>, GPU address=0x<地址>, format <DXGI 格式号>, samples <采样数>` |
| 拒绝 | `pfnCreateHeapAndResource: texture desc rejected: …`、`placing a texture requires a created heap: …`、`querying a texture in heap … failed: …`、`texture placement rejected: <字段>=<原值> (<原因>), …`、`creating a texture in heap … failed (HRESULT …, image is NULL), …`；大小超限写 `texture size rejected: size=<字节数> (exceeds the 32-bit texture size field)` |
| 分配信息（详细开关） | `pfnCheckResourceAllocationInfo: texture format <号>, <宽>x<高>x<深或层>, mips <级数>, samples <采样数>, Flags=0x<标志>, AlignmentRestriction=<值> -> size=<大小>, alignment=<对齐>, layout=<布局>, <n> layout mask(s) queried` |
| 已建资源的分配信息（详细开关） | `pfnCheckExistingResourceAllocationInfo: texture <对象>: format <号>, <宽>x<高>x<深或层>, mips <级数> (layout category 0x<掩码>) -> size=<大小>, alignment=<对齐>, Layout=<布局>` |
| 子资源信息（详细开关） | `pfnCheckSubresourceInfo: texture <对象>: Subresource=<下标> (plane=<平面>, mip=<mip>, layer=<层>), layout=<类别名> -> offset=<偏移>, row stride=<行距>, depth stride=<片距>` |
| 查询拒绝 | `pfnCheckResourceAllocationInfo: texture desc rejected: …`、`this build has no image query backend, …`、`querying a texture with layout mask 0x<掩码> failed: …`、`querying a texture with layout mask 0x<掩码> returned an unusable result: …`、`image alignment=<后端对齐> is larger than the placement alignment=<规则对齐>, …`、`texture size rejected: size=<字节数> (exceeds the 32-bit texture size field), …`、`pfnCheckExistingResourceAllocationInfo: resource <对象> is not a created texture …`、`pfnCheckSubresourceInfo: texture <对象>: Subresource=<下标> (the texture has <个数> subresources), …`、`pfnCheckSubresourceInfo: querying the layout of texture <对象> failed: Subresource=<下标> (plane=…, mip=…, layer=…), HRESULT …, …` |

- 分配信息无法给出时 `ResourceDataSize` 写 `UINT64_MAX`（`0xffffffffffffffff`），其余字段（含 `ResourceDataAlignment`）写 0。
- 虚拟地址查询对纹理回 0 且不写原因（纹理没有可用的 GPU 虚拟地址）；资源没建出时回 0 并写原因。
- 查询行只在详细开关 `RK_D3D12_VERBOSE` 打开时写；拒绝行每次第一个原因写全文，其后由日志模块计数。

同一原因只写第一次，其后由日志模块计数。后端交回的图像地址与计算值不同时写一行 `texture address differs`，仍以堆地址加偏移为准。每个拒绝行写出对象（堆、格式、尺寸或对象指针）、字段与取值。

## 拒绝的字段与原因

| 字段名（`field`） | 原值（`value`） | 原因短语（`reason`） |
|---|---|---|
| `desc` | 0 | `is NULL` |
| `ResourceType` | 类型取值 | `is not a texture type` / `with ALLOW_DEPTH_STENCIL is not supported` |
| `Width` | `Width` | `is not in 1..2048` / `is not in 1..16384` |
| `Height` | `Height` | `is not 1` / `is not in 1..2048` / `is not in 1..16384` |
| `DepthOrArraySize` | 取值 | `depth is not in 1..2048` / `array size is not in 1..2048` |
| `MipLevels` | 取值 | `exceeds the full mip chain` |
| `Layout` | 取值 | `is a 64 KiB tile swizzle layout` / `is a device-dependent swizzle layout` / `is not UNDEFINED or ROW_MAJOR` |
| `Flags` | 整份标志值 | `has unknown bits` 与各归属的原因串（跨适配器、视频、受保护内容、加速结构、RT 与 DS 的组合）；`SAMPLER_FEEDBACK` 对纹理收下：两种不透明格式与带这一位的描述交给反馈规则，普通格式带这一位在 `Format` 一项拒绝；缓冲带这一位在[缓冲](../../memory/buffers/reference.md)的 `Flags` 一项拒绝 |
| `CreateAtVirtualAddress` | 取值 | `is not 0 (only heaps and buffers can be created at a given GPU virtual address)` |
| `size` | 字节数 | `exceeds the 32-bit texture size field` |
| `ReuseBufferGPUVA.BaseAddress.UMD.Offset` | 偏移 | `is not aligned to the texture allocation alignment` / `offset plus size exceeds the heap` |
| `heap Flags` | 整份标志值 | `does not have D3D12DDI_HEAP_FLAG_NON_RT_DS_TEXTURES` / `does not have D3D12DDI_HEAP_FLAG_RT_DS_TEXTURES` |

校验次序固定，一条描述只有第一个不合格的字段被写出；放置校验的三项次序是对齐、越界、堆的类别位。

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12_TEXTURE_MAX_DIMENSION_1D`、`D3D12_TEXTURE_MAX_DIMENSION_2D` | 16384 | 一维与二维的宽高上限 |
| `D3D12_TEXTURE_MAX_DIMENSION_3D` | 2048 | 三维三边的上限 |
| `D3D12_TEXTURE_MAX_ARRAY_SIZE` | 2048 | 数组层数与三维深度的上限 |
| `D3D12_TEXTURE_MAX_SIZE` | 4294967295 | v10 的 32 位纹理大小字段 |
