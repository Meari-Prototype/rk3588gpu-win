# 堆的参考

上级：[堆](README.md)。校验规则与取值见 [design.md](design.md)。

## 纯函数

全部在 `src/panfrost/d3d12/d3d12_heap_rules.h`（header-only，`static inline`），只依赖 `d3d12umddi.h` 与主仓库 `driver/rk3588gpu_wddm.h` 的类型，不依赖 PanVK 与 kmod。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_heap_desc_valid` | `const D3D12DDIARG_CREATEHEAP_0001 *`，可选的 `struct d3d12_heap_rules_error *` | 收下 1，拒绝 0 | 按固定次序校验七个字段；拒绝时把第一个不合格的字段名、原值、原因短语与调用方要返回的 `HRESULT` 写进错误结构 |
| `d3d12_heap_desc_text` | 堆描述，输出缓冲与它的容量 | 输出缓冲 | 把七个字段写成 `ByteSize=<十进制> Alignment=<十进制> MemoryPool=<n> CPUPageProperty=<n> Flags=0x<x> CreationNodeMask=<n> VisibleNodeMask=<n>`；描述为空时写 `NULL`。入参行与拒绝行用它 |
| `d3d12_heap_size_rounded` | `uint64_t` 字节数 | 按 64 KiB 向上取整的字节数 | 调用前先用上一个函数校验，超过上限的取值不进来 |
| `d3d12_heap_gpu_va_alignment` | 堆描述 | 4 MiB 或 64 KiB | `Alignment` 为 4 MiB 时取 4 MiB，其余取 64 KiB |
| `d3d12_heap_cpu_visible` | 堆描述 | 1 或 0 | `CPUPageProperty` 为 `NOT_AVAILABLE` 时回 0 |
| `d3d12_heap_vk_memory_properties` | 堆描述 | Vulkan 属性位的掩码 | 不可见回 `DEVICE_LOCAL`；可见回 `DEVICE_LOCAL \| HOST_VISIBLE \| HOST_COHERENT` |
| `d3d12_heap_alloc_priv2` | 堆描述，输出 `RKG_ALLOC_PRIV2 *` | 无 | 逐字段填分配私有数据；可显示资源的附加项另由下一个函数叠加 |
| `d3d12_heap_alloc_priv2_extras` | `RKG_ALLOC_PRIV2 *`，可选的分配附加项 | 叠好之后的分配大小 | 附加项为空时一个字节也不改，返回 `priv->Size`；非空时把 `priv_flags` 或进 `Base.Flags`，大小取 `priv->Size` 与 `min_size` 的大者再按 4 KiB 向上取整 |
| `d3d12_heap_fits_address_range` | 堆大小、对齐、区间起点与长度（都是 `uint64_t`） | 放得下 1，放不下 0 | 大小为 0、对齐不是 2 的幂或区间回绕时回 0 |

辅助函数 `d3d12_heap_rules_reject` 记一次拒绝；调用方只需要判定、不写日志时，错误结构可以传空。

## DDI 入口

memory 一区的设备核心表项在 `src/panfrost/d3d12/d3d12_memory_area.c` 里装进，本模块的建删三个入口实现在 `d3d12_heap.c`。映射与解除映射两个入口见 [CPU 映射与缓存属性](../cpu-access/reference.md)。

| 表项（`D3D12DDI_DEVICE_FUNCS_CORE_0109`） | 行为 |
|---|---|
| `pfnCalcPrivateHeapAndResourceSizes` | 先写入参行（见"日志行"）。堆描述非空时 `Heap` 回堆对象的大小（`d3d12_heap_private_size`），为空（放置资源）时回 0；资源描述非空时 `Resource` 回资源对象的大小（`d3d12_resource_private_size`），为空时回 0 |
| `pfnCreateHeapAndResource` | 先写入参行。堆描述非空时建堆（`d3d12_heap_create`）；资源描述非空时由资源模块建资源（`d3d12_resource_create`）：堆描述非空就建在刚建出的堆的偏移 0 上，为空就是放置，堆经 `hHeap` 或基资源指明（[design.md](design.md) 的"放置资源怎样指明堆"）。资源失败时拆掉同一次调用里刚建的堆。两份描述都为空回 `E_INVALIDARG`。堆描述带 `PRIMARY` 时建堆只记下描述，分配由可显示资源的入口经 `d3d12_heap_create_displayable` 建出（"分配附加项与两步建法"）。资源描述非空且是运行时堆时，建堆之前由共享资源模块算计划并随分配附加项传入 200 字节资源级私有数据（[共享堆与资源](../../sharing/shared-resources/design.md)） |
| `pfnCalcPrivateOpenedHeapAndResourceSizes` | 先写入参行。堆部分回堆对象的大小，资源部分回资源对象的大小，与描述无关；两项与建时同一口径。实现在 `d3d12_memory_area.c`，原型是 `_0043` 版，声明与定义写 `APIENTRY` |
| `pfnOpenHeapAndResource` | 先清两级私有内存；受保护会话非空或堆私有内存为空时回 `E_OUTOFMEMORY`；其余交给共享资源模块的 `d3d12_shared_open`：按不可信输入还原堆与资源，用借来的分配建堆，再建缓冲或纹理。成功之后把运行时堆资源句柄交给堆对象（`d3d12_heap_adopt_open`）；打开的堆销毁时放掉内存对象，再按它调 `pfnDeallocateCb` 关本进程的这次打开（[共享堆与资源](../../sharing/shared-resources/design.md)的"打开的判定与还原"） |
| `pfnDestroyHeapAndResource` | 资源句柄非空时先拆资源；堆句柄非空时拆堆：先拆掉仍挂在堆上的资源，再释放内存对象、按所有权拆核心层分配、分配计数减一 |

## 堆对象

对象就地构造在运行时给的私有内存里，大小由 `d3d12_heap_private_size()` 回答。查询函数只读，供映射、地址与销毁等入口使用。

| 函数 | 返回值 |
|---|---|
| `d3d12_heap_is_created` | 堆对象已建出回 1，空指针或没有建出回 0；`PRIMARY` 堆的分配尚未建出时回 0 |
| `d3d12_heap_desc` | 建堆时收下的描述副本；没有建出时 `NULL`。分配尚未建出的 `PRIMARY` 堆仍然回答 |
| `d3d12_heap_allocation_pending` | 分配尚未建出回 1（`PRIMARY` 堆在建堆入口只记下了描述）；其余回 0 |
| `d3d12_heap_byte_size` | 分配大小（64 KiB 取整后）；没有建出时 0 |
| `d3d12_heap_allocation` | 核心层分配句柄；没有建出时 0 |
| `d3d12_heap_address` | GPU 地址；没有建出时 0 |
| `d3d12_heap_allocation_owned` | 分配已交给 kmod 的 owned 导入回 1，否则回 0；打开的堆回 0 |
| `d3d12_heap_is_opened` | 打开的堆回 1，其余回 0 |
| `d3d12_heap_resource_list` | 建在这个堆上的资源的链头，只由资源模块在它的锁里读写；没有建出时 `NULL` |
| `d3d12_heap_whole_buffer` | 供驱动按字节写堆内存的整块 VkBuffer。放缓冲的堆返回建堆时的对象；其余已建出分配的堆在 `fill_lock` 内按需建一个并复用，失败不缓存。按需对象不登记地址，堆空、分配未建出、超过上限、后端缺席或建立失败时写原因并返回 `NULL` |

## 分配附加项与两步建法

`PRIMARY` 堆的分配要带资源级表面描述、分配私有标志、分配的 `PRIMARY` 位与不小于计划的分配大小，这些由可显示计划得出（[可显示资源](../../present/displayable/reference.md) 的"结构字段"）。堆这一侧收在一个结构里，建堆入口与资源入口分两步完成。

| 结构 / 函数 | 内容 |
|---|---|
| `struct d3d12_heap_alloc_extras` | `resource_private_data` 与 `resource_private_data_size`（资源一级私有数据，200 字节：头部 56 字节加描述块 144 字节）、`priv_flags`（叠加进 `RKG_ALLOC_PRIV2.Base.Flags` 的位）、`allocation_primary`（置分配信息的 `PRIMARY` 位）、`vidpn_source_id`、`min_size`（分配大小的下限） |
| `d3d12_heap_create` | 堆描述带 `PRIMARY` 时校验堆描述、记下描述与运行时堆资源句柄、置"分配尚未建出"，写一行详细行，回 `S_OK`；不建分配 |
| `d3d12_heap_create_displayable` | 建第二步：清掉"分配尚未建出"，按分配附加项建核心层分配与内存对象。堆没有待建的分配、附加项为空、设备或私有内存为空时写原因回 `E_INVALIDARG`；核心层分配失败回它的 HRESULT；导入失败按一步建法的收尾 |

分配大小：64 KiB 取整后的 `ByteSize` 与 `min_size` 取大者，再按 4 KiB 向上取整。附加项传空时两级私有数据、标志与大小与驱动自建的堆相同（资源一级指针为空、长度 0）。

## 日志行

每个拒绝写出对象、字段与取值；同一原因的拒绝只写第一次，之后只计数（`D3D12_LOG_ONCE` 的口径见[日志](../../loading/logging/README.md)）。

两个入口的入参行每次调用各一行：进程里第一次调用写成关键行，之后只在详细开关（环境变量 `RK_D3D12_VERBOSE`）打开时写成详细行。某一份描述为空时，那一段只写 `NULL`，不写字段。入参行在一切校验之前写，被拒绝的调用也有。

| 触发 | 日志行的关键内容 |
|---|---|
| 私有内存为空 | `pfnCreateHeapAndResource: invalid argument: hHeap.pDrvPrivate is NULL, return E_INVALIDARG (0x80070057)` |
| 算大小的入参 | `pfnCalcPrivateHeapAndResourceSizes: args: heap desc <地址> ByteSize=<十进制> Alignment=<十进制> MemoryPool=<n> CPUPageProperty=<n> Flags=0x<x> CreationNodeMask=<n> VisibleNodeMask=<n>; resource desc <地址> ResourceType=<n> Width=<十进制> Flags=0x<x> Layout=<n>; protected session <地址或 NULL>` |
| 建堆与资源的入参 | `pfnCreateHeapAndResource: args: heap desc <同上>; hRTHeap=<地址>; resource desc <同上>; hResource=<地址>; protected session <地址或 NULL>` |
| 堆描述被拒 | `pfnCreateHeapAndResource: heap desc rejected: <字段>=<原值> (<原因短语>); heap desc ByteSize=… Alignment=… MemoryPool=… CPUPageProperty=… Flags=0x… CreationNodeMask=… VisibleNodeMask=…; hResource=<运行时堆资源句柄>, return <E_INVALIDARG (0x80070057) 或 E_OUTOFMEMORY (0x8007000e)>` |
| 两份描述都为空 | `pfnCreateHeapAndResource: heap desc is NULL and resource desc is NULL, there is nothing to create, return E_INVALIDARG (0x80070057)` |
| 放置时找不到堆 | `pfnCreateHeapAndResource: resource placement rejected: <原因>; ResourceType=<n> Width=<十进制>, hHeap=<指针>, ReuseBufferGPUVA.BaseAddress.UMD.hResource=<指针> Offset=<十进制>, base resource ResourceType=<n> created together with its heap=yes/no, return E_INVALIDARG (0x80070057)`。原因是下面四句之一：`hHeap is NULL and the base resource is NULL, no heap is named`、`hHeap is not a created heap`、`the base resource is not a created resource`、`the base resource is not a buffer created together with its heap`。基资源没有建出时它的 `ResourceType` 写 0。由资源模块写出 |
| 堆被拆时上面还有资源 | `pfnDestroyHeapAndResource: heap <对象> is destroyed while resource <对象> (ResourceType=<n> offset=<十进制> size=<十进制>) is still in it; the resource is released first, a later destroy call for it does nothing`，随后是该资源自己的销毁行 |
| 堆建成（分配尚未建出） | `pfnCreateHeapAndResource: heap <对象> waits for the resource of the same call: Flags=0x<x> has D3D12DDI_HEAP_FLAG_PRIMARY and the allocation carries the displayable surface description, hResource=<运行时堆资源句柄>`；详细行 |
| 第二步没有待建的分配 | `pfnCreateHeapAndResource: heap <对象> has no allocation pending (hAllocation=0x<x>), the displayable extras are not applied, return E_INVALIDARG (0x80070057)` |
| 第二步没有附加项 | `pfnCreateHeapAndResource: heap <对象> is a PRIMARY heap but the caller gave no allocation extras (resource private data, private flags and the size floor), the heap is not allocated, return E_INVALIDARG (0x80070057)` |
| 只建堆、没有资源描述的 `PRIMARY` 堆被拒绝 | `pfnCreateHeapAndResource: invalid argument: pResourceDesc=0 (a PRIMARY heap is created without a resource description): heap Flags=0x<x> ByteSize=<取值>, hRTHeap=<句柄>; the heap is not created, return E_INVALIDARG (0x80070057)` |
| 核心层分配失败 | `pfnCreateHeapAndResource: pfnAllocateCb failed for hResource=… size=… (HRESULT 0x…), no allocation was created, return 0x…` |
| 没有分配句柄 | `pfnCreateHeapAndResource: pfnAllocateCb returned S_OK but hAllocation is 0 (hResource=… size=…), return E_FAIL (0x80004005)` |
| 导入失败 | `pfnCreateHeapAndResource: importing hAllocation=… hResource=… size=… alignment=… failed (HRESULT 0x…, memory is NULL)` |
| 打开入口的入参 | `pfnCalcPrivateOpenedHeapAndResourceSizes: args: open heap desc <地址>; NumAllocations=<n>; hKMResource=0x<x>; resource private data <valid 或 NULL> size=<n>; allocation private data size=<n>; protected session <地址或 NULL>` |
| 打开的堆建成 | `pfnOpenHeapAndResource: opened: hAllocation=0x<x> hKMResource=0x<x> source=<description block 或 head> heap(ByteSize=… Flags=0x… MemoryPool=… CPUPageProperty=… GPU address=0x…) resource=<buffer、texture 或 none>(…) InitialResourceState=…`；详细行与拒绝行的原文见[共享堆与资源的参考](../../sharing/shared-resources/reference.md)的"日志行" |
| 建成 | `pfnCreateHeapAndResource: heap <对象> created: size=…, MemoryPool=…, CPUPageProperty=…, Flags=0x…, hAllocation=0x…, GPU address=0x…, hResource=…, allocation owned by kmod=yes/no, residency=runtime/kmod`（`residency` 是这块分配的驻留归谁，见[驻留](../residency/design.md)的"驻留归属"） |
| 销毁 | `pfnDestroyHeapAndResource: heap <对象> destroyed: size=…, hAllocation=0x…, GPU address=0x…, opened=yes/no, allocations=…, residency=runtime/kmod` |
| 按需建整块 VkBuffer 成功 | `d3d12_heap_whole_buffer: heap %p VkBuffer %p created over the whole heap for byte writes, not registered for address lookup: size=%llu, GPU address=0x%016llx` |
| 堆为空或分配未建出 | `d3d12_heap_whole_buffer: heap %p is not created or its allocation is pending, no VkBuffer is returned` |
| 超过 VkBuffer 上限 | `d3d12_heap_whole_buffer: heap %p allocates %llu bytes, more than the VkBuffer limit of %llu bytes, no VkBuffer is created` |
| 后端没有建缓冲入口 | `d3d12_heap_whole_buffer: this build has no buffer create backend, heap %p gets no VkBuffer` |
| 按需建缓冲失败 | `d3d12_heap_whole_buffer: creating the VkBuffer over heap %p size=%llu failed (HRESULT 0x%08x)` |

## 接受的取值

| 字段 | 取值 |
|---|---|
| `ByteSize` | 1 至 `UINT64_MAX - 65535`；按 64 KiB 取整 |
| `Alignment` | 0、65536、4194304 |
| `MemoryPool` | 0（`L0`）、1（`L1`） |
| `CPUPageProperty` | 0（`NOT_AVAILABLE`）、1（`WRITE_COMBINE`）、2（`WRITE_BACK`） |
| `Flags` | 0 与 0x2（`NON_RT_DS_TEXTURES`）、0x4（`BUFFERS`）、0x8（`COHERENT_SYSTEMWIDE`）、0x10（`PRIMARY`）、0x20（`RT_DS_TEXTURES`）、0x40（`0041_DENY_L0_DEMOTION`）的任意组合 |
| `CreationNodeMask`、`VisibleNodeMask` | 0、1 |

## 拒绝的字段与原因

| 字段名（`field`） | 原值（`value`） | 原因短语（`reason`） | 返回码（`hr`） |
|---|---|---|---|
| `desc` | 0 | `is NULL` | `E_INVALIDARG` |
| `ByteSize` | `ByteSize` | `is zero` | `E_INVALIDARG` |
| `ByteSize` | `ByteSize` | `rounding to 64 KiB overflows` | `E_OUTOFMEMORY` |
| `Alignment` | `Alignment` | `is not 0, 65536 or 4194304` | `E_INVALIDARG` |
| `MemoryPool` | `MemoryPool` | `is not D3D12DDI_MEMORY_POOL_L0 or L1` | `E_INVALIDARG` |
| `CPUPageProperty` | `CPUPageProperty` | `is not D3D12DDI_CPU_PAGE_PROPERTY_NOT_AVAILABLE, WRITE_COMBINE or WRITE_BACK` | `E_INVALIDARG` |
| `Flags` | 整份标志值 | `has unknown bits` | `E_INVALIDARG` |
| `CreationNodeMask` | `CreationNodeMask` | `is not 0 or 1` | `E_INVALIDARG` |
| `VisibleNodeMask` | `VisibleNodeMask` | `is not 0 or 1` | `E_INVALIDARG` |

- 校验次序固定，一条描述只有第一个不合格的字段被写出。
- `PRIMARY` 收下，不在本表：它在堆描述校验里通过，可显示资源的判定与拒绝在[可显示资源](../../present/displayable/reference.md)的"拒绝的字段与原因"，第一份描述为空时那一条也在那里。
- 本头文件不写日志。建堆入口由调用方按"对象、字段与取值"写一行，例如 `heap desc rejected: ByteSize=0 (is zero); heap desc ByteSize=0 Alignment=0 MemoryPool=1 CPUPageProperty=0 Flags=0x4 CreationNodeMask=1 VisibleNodeMask=1; hResource=…, return E_INVALIDARG (0x80070057)`；同一原因只写第一次。
- 堆放不进逻辑设备的地址堆时同样回 `E_OUTOFMEMORY`，那一行由容纳判定写出（[design.md](design.md) 的"地址堆的容纳判定"）。

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12_HEAP_SIZE_GRANULARITY` | 65536 | 分配大小的取整粒度（64 KiB） |
| `D3D12_HEAP_ALLOC_PAGE` | 4096 | 内核分配的页粒度；分配附加项叠好之后的大小按它向上取整 |
| `D3D12_HEAP_ALIGNMENT_64K` | 65536 | `Alignment` 的 64 KiB 档，也是缺省档的 GPU 地址对齐 |
| `D3D12_HEAP_ALIGNMENT_4M` | 4194304 | `Alignment` 的 4 MiB 档与 GPU 地址对齐 |
| `D3D12_HEAP_VK_MEMORY_DEVICE_LOCAL` | 0x1 | 内存对象属性位，同 `VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT` |
| `D3D12_HEAP_VK_MEMORY_HOST_VISIBLE` | 0x2 | 同上，`VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT` |
| `D3D12_HEAP_VK_MEMORY_HOST_COHERENT` | 0x4 | 同上，`VK_MEMORY_PROPERTY_HOST_COHERENT_BIT` |
| `D3D12_HEAP_DESC_TEXT_SIZE` | 192 | `d3d12_heap_desc_text` 的缓冲容量；七个字段取最大值时是 181 个字符 |
| `D3D12_HEAP_FLAGS_KNOWN` | 0x7E | 头文件里已知的六位之和（0x2、0x4、0x8、0x10、0x20、0x40） |
