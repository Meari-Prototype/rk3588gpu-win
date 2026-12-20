# 缓冲资源的参考

上级：[缓冲资源](README.md)。校验规则与取值见 [design.md](design.md)。

## 纯函数

全部在 `src/panfrost/d3d12/d3d12_resource_rules.h`（header-only，`static inline`），只依赖 `d3d12umddi.h` 的类型，不依赖 PanVK 与 kmod。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_resource_buffer_desc_valid` | `const D3D12DDIARG_CREATERESOURCE_0109 *`，可选的 `struct d3d12_resource_rules_error *` | 收下 1，拒绝 0 | 按固定次序校验十个字段（末一项是可转换格式表）；拒绝时把第一个不合格的字段名、原值与原因短语写进错误结构。`CreateAtVirtualAddress` 不校验 |
| `d3d12_resource_initial_barrier_layout` | 缓冲描述 | 屏障布局的原值 | 不参与校验；调用方在取值不是 `UNDEFINED` 时记一行 |
| `d3d12_resource_size_rounded` | `uint64_t` 字节数 | 按 64 KiB 向上取整的字节数 | 调用前先用上一个函数校验，`Width` 超出上限的取值不进来 |
| `d3d12_resource_rules_tight` | 资源描述 | 收紧 1，不收紧 0 | 带 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`、不带 `CROSS_ADAPTER`、`Layout` 不是两种 64 KiB 平铺布局 |
| `d3d12_resource_placement_size` | 资源描述 | 分配大小 | 收紧时 `align(Width, 256)`，否则按 64 KiB 取整 |
| `d3d12_resource_placement_alignment` | 资源描述 | 放置偏移的对齐 | 收紧时 256，否则 65536 |
| `d3d12_resource_allocation_info_init` | 输出 `D3D12DDI_RESOURCE_ALLOCATION_INFO_0022 *` | 无 | 分配信息的初值：全部清零，两个附加数据对齐填 1。缓冲、纹理与无法给出的各个分支都先调它 |
| `d3d12_resource_allocation_info_unsupported` | 输出 `D3D12DDI_RESOURCE_ALLOCATION_INFO_0022 *` | 无 | 无法给出时的回答：初值之上只把 `ResourceDataSize` 写成 `UINT64_MAX` |
| `d3d12_resource_allocation_info` | 缓冲描述、`AlignmentRestriction`、输出 `D3D12DDI_RESOURCE_ALLOCATION_INFO_0022 *` | 无 | 初值之上填数据大小、数据对齐与布局。不收紧时数据大小按 64 KiB 取整、对齐 65536；收紧时数据大小等于 `Width`、对齐 `max(限制, 256)`；限制为 0 或非 2 的幂时只写 `ResourceDataSize = UINT64_MAX` |
| `d3d12_resource_allocation_info_api_size` | `const D3D12DDI_RESOURCE_ALLOCATION_INFO_0022 *`、`uint64_t` 对齐下限、可选的 `uint64_t *` 对齐输出 | 运行时合成出的 `SizeInBytes`；合成失败回 `UINT64_MAX` | 照[运行时的合成规则](design.md#运行时怎样合成大小)计算；对齐输出不论成败都写合成的 `Alignment` |
| `d3d12_resource_placement_category` | `const D3D12DDIARG_CREATERESOURCE_0109 *` | 三类堆类别之一 | 缓冲归缓冲类；带 `RENDER_TARGET` 或 `DEPTH_STENCIL` 标志的纹理归 RT_DS 纹理类；其余纹理归普通纹理类。缓冲的放置入口也经它取类别 |
| `d3d12_resource_heap_allows_category` | 堆的 `D3D12DDI_HEAP_FLAGS`、资源类别，可选错误结构 | 放得 1，放不得 0 | 缓冲要 `BUFFERS`，普通纹理要 `NON_RT_DS_TEXTURES`，RT_DS 纹理要 `RT_DS_TEXTURES`；另两类的位不影响判定 |
| `d3d12_resource_placement_valid` | 偏移、分配大小、偏移对齐、资源类别、堆的标志、堆的大小，可选错误结构 | 放得下 1，放不下 0 | 偏移按给定的对齐核对（256 或 64 KiB），偏移加大小不超过堆，堆的类别位放这一类资源 |
| `d3d12_resource_gpu_va` | 堆的 GPU 地址、偏移 | 缓冲的 GPU 地址 | 堆的地址加偏移 |

GPU 地址模块的 `d3d12_resource_clip_reserved_range` 在同一头文件里，见 [GPU 地址的参考](../gpu-va/reference.md)。

辅助函数 `d3d12_resource_rules_reject` 记一次拒绝；调用方只需要判定、不写日志时，错误结构可以传空。

## 缓冲对象的入口

声明在 `src/panfrost/d3d12/d3d12_resource.h`，实现在同名 `.c` 文件。入口经 `d3d12_memory_area.c` 装进设备核心表，与运行时采用同一个入口。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_resource_private_size` | 无 | 缓冲对象的私有内存字节数 | `pfnCalcPrivateHeapAndResourceSizes` 的资源部分 |
| `d3d12_resource_create` | 设备、堆句柄、资源描述、是否与堆一起建、受保护会话、资源句柄 | `HRESULT` | 缓冲与纹理、与堆一起建和放置共用的建立入口。与堆一起建时在刚建出的堆的偏移 0 上建；放置时堆取 `hHeap`，`hHeap` 为空时取基资源 `ReuseBufferGPUVA.BaseAddress.UMD.hResource` 所在的堆，偏移取 `ReuseBufferGPUVA.BaseAddress.UMD.Offset` |
| `d3d12_resource_destroy` | 设备、资源句柄 | 无 | 从堆的资源链上摘下；缓冲没有自己的后端对象（VkBuffer 归堆），纹理放 PanVK 图像；对象没建出、或已被堆的拆除入口拆掉时不动作 |
| `d3d12_resource_destroy_all_in_heap` | 设备、堆对象 | 无 | 堆的拆除入口在放内存对象之前调用：把仍挂在堆上的资源逐个拆掉并置成零值；链为空时不动作 |
| `d3d12_resource_is_created` | 缓冲对象 | 真/假 | 缓冲句柄非空即为已建出 |
| `d3d12_resource_desc` | 缓冲对象 | 描述副本或 NULL | 没建出时回 NULL |
| `d3d12_resource_size`、`d3d12_resource_offset`、`d3d12_resource_address` | 缓冲对象 | 分配大小、放置偏移、GPU 地址 | 没建出时回 0 |
| `d3d12_resource_allocation` | 缓冲对象 | 所在堆的 `D3DKMT_HANDLE` | 显存不在缓冲上 |
| `d3d12_resource_backend_buffer` | 缓冲对象、偏移输出（可以为空） | 所在堆的 VkBuffer（不透明指针）；`*out_offset` 是缓冲在其中的起始偏移 | 录制入口（缓冲拷贝、UAV 清除、间接执行、查询解析、纹理拷贝）交给后端表的偏移一律加上 `*out_offset`；没建出或不是缓冲时回 `NULL`、偏移 0 |

返回码：受保护会话非空、缓冲描述任何字段不合格、堆没有建出、放置偏移不合格都回 `E_INVALIDARG`；`ResourceType` 不是 `D3D12DDI_RT_BUFFER` 时由纹理模块建立，本入口回该模块交回的 `HRESULT`；后端建缓冲失败回它的 `HRESULT`；后端没有建缓冲入口回 `E_FAIL`。

## 资源查询的入口

五个查询声明在同一个头文件、实现在同一个 `.c` 文件，由 `d3d12_memory_area.c` 装进设备核心表。行为见 [design.md](design.md) 的"资源查询"。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_resource_check_virtual_address` | 设备、资源句柄 | `D3D12DDI_GPU_VIRTUAL_ADDRESS` | 缓冲的 GPU 地址；纹理与没建出时回 0 |
| `d3d12_resource_check_allocation_info` | 设备、资源描述、优化标志、对齐限制、可见节点掩码、输出指针 | 无（写输出） | 缓冲按[分配信息](design.md#分配信息)填；纹理交纹理模块按布局回答（保留纹理按 0 字节、64 KiB 对齐）；描述为空或缓冲不合格时 `ResourceDataSize` 写 `UINT64_MAX` |
| `d3d12_resource_check_existing_allocation_info` | 设备、资源句柄、输出指针 | 无（写输出） | 缓冲从描述副本与建立时记下的对齐按分配信息填，与建立时相同（不收紧 65536、紧密的放置缓冲 256、紧密的提交缓冲 4096）；纹理交纹理模块按建立时记下的布局、大小与对齐回答；没建出时 `ResourceDataSize` 写 `UINT64_MAX` |
| `d3d12_resource_check_subresource_info` | 设备、资源句柄、子资源编号、输出指针 | 无（写输出） | 缓冲只有子资源 0，输出全 0；纹理交纹理模块按布局类别回答（下标拆成平面、mip 与层）；子资源编号越界或没建出时输出全 0 并写原因 |
| `d3d12_resource_check_allocation_handle` | 设备、资源句柄 | `D3DKMT_HANDLE` | 缓冲所在堆的 `hAllocation`；纹理与没建出时回 0 |

分配信息无法给出时的 `ResourceDataSize` 取值是 `UINT64_MAX`（`0xFFFFFFFFFFFFFFFF`），两个附加数据对齐是 1，其余字段为 0。运行时照这份回答合成出的大小也是 `UINT64_MAX`。

## 日志行

| 时机 | 行 |
|---|---|
| 建成 | `pfnCreateHeapAndResource: buffer <缓冲> created in heap <堆>: offset=…, size=…, Width=…, Flags=0x…, tight=<0 或 1>, GPU address=0x…, hAllocation=0x…, InitialBarrierLayout=…` |
| 销毁 | `pfnDestroyHeapAndResource: buffer <缓冲> destroyed: heap <堆>, offset=…, size=…, GPU address=0x…` |
| 堆先于资源被拆 | `pfnDestroyHeapAndResource: heap <堆> is destroyed while resource <资源> (ResourceType=<n> offset=<十进制> size=<十进制>) is still in it; the resource is released first, a later destroy call for it does nothing`，随后是该资源的销毁行 |
| 分配信息的答复 | `pfnCheckResourceAllocationInfo: buffer Width=<十进制> -> ResourceDataSize=<十进制> ResourceDataAlignment=<十进制> AdditionalDataHeaderAlignment=<n> AdditionalDataAlignment=<n> Layout=<n>, runtime SizeInBytes=<十进制>`。进程里第一次回答写成关键行，之后只在详细开关打开时写。`runtime SizeInBytes` 是 `d3d12_resource_allocation_info_api_size` 的结果（对齐下限取 0）。无法给出的描述不写这一行 |
| 紧密对齐的限制不合格 | `pfnCheckResourceAllocationInfo: buffer allocation info rejected: AlignmentRestriction=<十进制> is not a power of two (0 fails this check too), Width=<十进制> Flags=0x<8 位十六进制>, the runtime cannot synthesize a heap for this alignment, ResourceDataSize is written as UINT64_MAX (0xffffffffffffffff)`。同一原因只写第一次 |
| 地址的答复 | `pfnCheckResourceVirtualAddress: buffer <缓冲> in heap <堆> offset=<十进制> -> GPU address=0x<16 位十六进制>`。进程里第一次回答写成关键行，之后只在详细开关打开时写。应用经 `GetGPUVirtualAddress` 读到的地址只来自这个入口的返回值；运行时判定缓冲不能被 GPU 按地址访问时不调它（[design.md](design.md) 的"地址怎样交给运行时"），此时没有这一行 |
| 放置时找不到堆 | `pfnCreateHeapAndResource: resource placement rejected: <原因>; ResourceType=<n> Width=<十进制>, hHeap=<指针>, ReuseBufferGPUVA.BaseAddress.UMD.hResource=<指针> Offset=<十进制>, base resource ResourceType=<n> created together with its heap=yes/no, return E_INVALIDARG (0x80070057)`。原因是四句之一：`hHeap is NULL and the base resource is NULL, no heap is named`、`hHeap is not a created heap`、`the base resource is not a created resource`、`the base resource is not a buffer created together with its heap`。缓冲与纹理共用这一行 |
| 拒绝 | `pfnCreateHeapAndResource: buffer desc rejected: <字段>=<原值> (<原因>), return E_INVALIDARG (0x80070057)`；放置不合格时写 `buffer placement rejected: <字段>=<原值> (<原因>), Width=<十进制>, heap=<堆> size=<堆的大小>, hHeap=<指针>, ReuseBufferGPUVA.BaseAddress.UMD.hResource=<指针>, return E_INVALIDARG (0x80070057)`；纹理描述的拒绝行归纹理模块（`d3d12_texture.c`） |
| 查询拒绝 | `pfnCheck…: invalid argument: …`（句柄的私有内存为空、输出指针为空）、`resource <对象> is not a created buffer (buffer is NULL), …`、`Subresource=<值> (a buffer has only subresource 0), …`；纹理的分配信息与子资源信息交纹理模块回答，不写 `textures are not implemented` 一类行；分配信息无法给出时行尾写 `ResourceDataSize is written as UINT64_MAX (0xffffffffffffffff)`，其余查询写 `return 0` 或 `subresource info is written as 0` |

同一原因只写第一次，其后由日志模块计数。后端交回的缓冲地址与计算值不同时写一行，仍以堆地址加偏移为准。

## 接受的取值

| 字段 | 取值 |
|---|---|
| `ResourceType` | 1（`D3D12DDI_RT_BUFFER`） |
| `Width` | 1 至 4294967295 |
| `Height` | 1 |
| `DepthOrArraySize` | 1 |
| `MipLevels` | 1 |
| `Format` | 0（`DXGI_FORMAT_UNKNOWN`） |
| `SampleDesc.Count`、`SampleDesc.Quality` | 1、0 |
| `Layout` | 1（`D3D12DDI_TL_ROW_MAJOR`） |
| `Flags` | 0 与头文件里定义过的位的任意组合，采样器反馈位（0x800）除外；另收紧密对齐位 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`（0x8000） |
| `CreateAtVirtualAddress` | 任意值；纯函数不校验。非 0 时堆与缓冲建在这个地址上，判定见[堆的设计](../heaps/design.md)的"按给定地址建堆" |
| `InitialBarrierLayout` | 任意值；不拒绝，由调用方记取值 |

## 拒绝的字段与原因

| 字段名（`field`） | 原值（`value`） | 原因短语（`reason`） |
|---|---|---|
| `desc` | 0 | `is NULL` |
| `ResourceType` | `ResourceType` | `is not D3D12DDI_RT_BUFFER` |
| `Width` | `Width` | `is not in 1..0xFFFF0000 (UINT32_MAX, the single VkBuffer limit, rounded down to 64 KiB)` |
| `Height` | `Height` | `is not 1` |
| `DepthOrArraySize` | `DepthOrArraySize` | `is not 1` |
| `MipLevels` | `MipLevels` | `is not 1` |
| `Format` | `Format` | `is not DXGI_FORMAT_UNKNOWN` |
| `SampleDesc.Count` | `SampleDesc.Count` | `is not 1` |
| `SampleDesc.Quality` | `SampleDesc.Quality` | `is not 0` |
| `Layout` | `Layout` | `is not D3D12DDI_TL_ROW_MAJOR` |
| `Flags` | 整份标志值 | `has unknown bits` |
| `ReuseBufferGPUVA.BaseAddress.UMD.Offset` | 偏移 | `is not 64 KiB aligned` |
| `ReuseBufferGPUVA.BaseAddress.UMD.Offset` | 偏移 | `offset plus size exceeds the heap` |
| `heap Flags` | 整份标志值 | `does not have D3D12DDI_HEAP_FLAG_BUFFERS` |
| `CreateAtVirtualAddress` | 给定的 GPU 地址（16 位十六进制） | `does not match the heap address 0x<16 位> + HeapOffset <偏移>`（放置缓冲；由资源入口在解析出堆与偏移之后判，不经纯函数，日志行以 `pfnCreateHeapAndResource: create at GPU VA rejected:` 开头，回 `E_INVALIDARG`） |

缓冲不因非 0 的 `CreateAtVirtualAddress` 被纯函数拒绝。给定地址的拒绝行由建堆入口与资源入口写出（地址不对齐、在地址堆之外、取址失败、放置缓冲的堆地址加偏移不等于给定地址），原文见[抓帧与回放的驱动支持的参考](../../integration/capture-replay/reference.md)的"日志行"。

- 校验次序固定，一条描述只有第一个不合格的字段被写出；放置偏移的三项次序是对齐、越界、堆标志。
- 本头文件不写日志。建缓冲入口实现后，由调用方按"对象、字段与取值"写一行，例如 `buffer desc rejected: Width=0 (is not in 1..0xFFFF0000 (UINT32_MAX, the single VkBuffer limit, rounded down to 64 KiB)), return E_INVALIDARG (0x80070057)`；同一原因只写第一次。

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12_RESOURCE_SIZE_GRANULARITY` | 65536 | 缓冲分配大小的取整粒度（64 KiB） |
| `D3D12_RESOURCE_PLACEMENT_ALIGNMENT` | 65536 | 放置偏移与数据对齐（64 KiB） |
| `D3D12_RESOURCE_MAX_WIDTH` | 4294967295 | `Width` 的上限，同 PanVK 的 `PANVK_MAX_BUFFER_SIZE` |
| `D3D12_RESOURCE_FLAGS_KNOWN` | 0x3FFF | 头文件里定义过的资源标志位之和（0x1 至 0x2000） |
| `D3D12_RESOURCE_ADDITIONAL_DATA_ALIGNMENT` | 1 | 分配信息里两个附加数据对齐的取值 |
| `D3D12_RESOURCE_ALLOCATION_INFO_UNSUPPORTED` | `UINT64_MAX` | 分配信息无法给出时写进 `ResourceDataSize` 的取值 |
