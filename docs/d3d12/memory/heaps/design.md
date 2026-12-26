# 堆的设计

本文件写堆描述的校验与取值规则，以及堆对象怎样建、怎样拆。纯函数的接口与拒绝的原因短语见 [reference.md](reference.md)。

## 概述

D3D12 运行时经 `pfnCreateHeapAndResource` 传入 `D3D12DDIARG_CREATEHEAP_0001`，字段依次是 `ByteSize`、`Alignment`、`MemoryPool`、`CPUPageProperty`、`Flags`、`CreationNodeMask` 与 `VisibleNodeMask` [SDK: um/d3d12umddi.h:319-328]。堆的属性由这个描述决定：大小、内存池、CPU 页属性、用途与节点。

`src/panfrost/d3d12/d3d12_heap_rules.h` 收下与设备无关的判定，调用方拿结果去建运行时分配与 PanVK 内存对象。纯函数不建对象、不做系统调用、不写日志；拒绝时把字段名、该字段的原值与原因短语交给调用方。

## 校验规则

校验次序固定：`ByteSize`、`Alignment`、`MemoryPool`、`CPUPageProperty`、`Flags`、`CreationNodeMask`、`VisibleNodeMask`。一处的拒绝不再看后面的字段。`ByteSize` 取整回绕回 `E_OUTOFMEMORY`，其余拒绝都回 `E_INVALIDARG`。

| 字段 | 接受的取值 | 拒绝原因（`reason`） | 依据 |
|---|---|---|---|
| `ByteSize` | 非 0，且加 64 KiB 取整余数不回绕 | `is zero`；`rounding to 64 KiB overflows` | 大小为 0 的堆没有内容；取整回绕后的结果不能用于分配 [推断] |
| `Alignment` | 0、65536、4194304 | `is not 0, 65536 or 4194304` | 头文件没有给 `Alignment` 的取值集合，D3D12 的堆对齐只有缺省 64 KiB 与 4 MiB 两档 [推断] |
| `MemoryPool` | 0（`D3D12DDI_MEMORY_POOL_L0`）、1（`L1`） | `is not D3D12DDI_MEMORY_POOL_L0 or L1` | [SDK: um/d3d12umddi.h:301-305] |
| `CPUPageProperty` | 0（`NOT_AVAILABLE`）、1（`WRITE_COMBINE`）、2（`WRITE_BACK`） | `is not D3D12DDI_CPU_PAGE_PROPERTY_NOT_AVAILABLE, WRITE_COMBINE or WRITE_BACK` | [SDK: um/d3d12umddi.h:294-299] |
| `Flags` | 0 与 0x2、0x4、0x8、0x10、0x20、0x40、0x80 的任意组合 | `has unknown bits` | 已知位见 [SDK: um/d3d12umddi.h:314-324]；`COHERENT_SYSTEMWIDE`（0x8）与 `PRIMARY`（0x10）收下的依据见"设计选择"；`0115_IMPLICIT`（0x80）见下一段 |
| `CreationNodeMask` | 0、1 | `is not 0 or 1` | 本驱动只有一个节点（节点 0），与能力的节点号口径相同 |
| `VisibleNodeMask` | 0、1 | `is not 0 or 1` | 同上 |

- `Flags` 只查头文件里没有的位。`PRIMARY`（0x10）收下：这一位表示堆放交换链缓冲，缓冲的形状与格式要同一次调用交下的资源描述，判断归可显示资源（[可显示资源的判定与建法](../../present/displayable/design.md)），堆描述的校验只看得到堆。
- `0115_IMPLICIT`（0x80）收下。DDI 0115 起运行时给提交资源的隐含堆带这一位，应用建 `ID3D12Heap` 时连带的堆不带 [SDK: um/d3d12umddi.h:323]、[参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:225-234]。这一位只用来区分两种"堆描述与资源描述都非空"的调用：带它的是提交资源（堆是运行时替应用建的隐含堆），不带的是应用建的堆与覆盖整个堆的缓冲。判定在 `d3d12_resource.c` 的 `d3d12_resource_resolve_placement`：放置资源的基资源必须是后一种（应用建的堆连带的覆盖缓冲），带这一位的提交缓冲按原因 `the base resource is a committed resource (its heap has D3D12DDI_HEAP_FLAG_0115_IMPLICIT), the base resource must be the buffer created with an explicit heap` 拒绝（建入口回 `E_INVALIDARG`）。0115 之前的运行时上两种调用长得一样，驱动按 `with_heap` 收下，不按这一位判。这一位不改分配粒度：隐含堆的 4 KiB 粒度属于紧密对齐（`D12-TEX`），本模块的分配仍按 64 KiB 取整。
- `COHERENT_SYSTEMWIDE`（0x8）收下。开发板实测：运行时给每个 CPU 能映射的堆（`CPUPageProperty` 为 1 或 2，即上传堆与回读堆）都带这一位，`Flags` 是 0x2e；CPU 不能映射的堆是 0x26。拒绝这一位时上传堆与回读堆都无法创建，建入口回 `E_INVALIDARG` 后运行时移除设备。本硬件是统一内存，CPU 的映射与 GPU 访问的是同一组物理页，映射一律写合并，CPU 写入的内容不经另外的同步即对 GPU 可见，这一位不要求驱动多做什么 [推断]。
- 字段的原值按 `unsigned long long` 交给调用方；`Flags` 的原值是整份标志值，不只不合格的那一位。
- `ByteSize` 取整回绕（大于 `UINT64_MAX - 65535`）回 `E_OUTOFMEMORY`，不回 `E_INVALIDARG`。理由有两条。第一，这样的大小没有设备放得下，与"放不进地址堆"是同一类回答，两处同码。第二，开发板实测运行时交下过 `ByteSize=18446744073709551615`（`UINT64_MAX`），而建入口回 `E_INVALIDARG` 时运行时移除设备，同一进程之后的调用都得到 `0x887a0005`。
- `ByteSize` 的来源：运行时建堆时附带一份缓冲描述，先向驱动查这个缓冲的分配信息，再由分配信息合成出一个大小填进 `ByteSize`。合成失败时这个大小是 `UINT64_MAX`。分配信息的两个附加数据对齐填 0 时每次合成都失败，开发板上曾因此每次建堆都交下 `UINT64_MAX`；两个对齐填 1 之后，`ByteSize` 等于附带的缓冲的 `Width` 按 64 KiB 取整的结果。合成的规则与依据见 [缓冲资源](../buffers/design.md) 的"运行时怎样合成大小"与"运行时建堆时附带的缓冲描述"。微软的只计算示例驱动把 `ByteSize` 直接当作分配大小 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Heap.cpp:24]。
- 堆描述被拒时，日志在第一个不合格的字段之后写出整份堆描述与运行时堆资源句柄。

## 入参行

`pfnCalcPrivateHeapAndResourceSizes` 与 `pfnCreateHeapAndResource` 每次调用写一行全部入参：堆描述的地址与七个字段，资源描述的地址与 `ResourceType`、`Width`、`Flags`、`Layout`，运行时堆资源句柄、资源句柄与受保护资源会话。某一份描述为空时那一段只写 `NULL`。行的原文见 [reference.md](reference.md) 的"日志行"。

- 进程里第一次调用写成关键行，之后只在详细开关打开时写：建堆是频繁的调用，每次都写会占满日志。
- 入参行在校验之前写。拒绝行只有第一个不合格的字段；要判断运行时这一次调用是只建堆、提交资源还是放置资源，以及堆的大小与资源描述是否对得上，需要两份描述的全部字段。

## 堆的用途与类型混放

堆的 `Flags` 里三个类别位说明这个堆能放哪类资源：`BUFFERS`（0x4）放缓冲，`NON_RT_DS_TEXTURES`（0x2）放不带渲染目标与深度模板标志的纹理，`RT_DS_TEXTURES`（0x20）放带这两个标志之一的纹理 [SDK: um/d3d12umddi.h:307-317]。校验只要求每一位在头文件里，三位可以与 `0041_DENY_L0_DEMOTION` 任意组合。

设备能力的 1006 报 `ResourceHeapTier=2`（[能力回答](../../loading/caps/design.md) 的 1006 一行）。层级 2 的含义是同一个堆可以同时带几个类别位，混放缓冲与两类纹理；只带一位的堆只放对应的那一类资源 [推断]。放置资源的入口按资源的类别核对堆里有没有需要的那一位：缓冲要 `BUFFERS`，普通纹理要 `NON_RT_DS_TEXTURES`，带 RT 或 DS 的纹理要 `RT_DS_TEXTURES`；另一类的位在不在不影响判定。类别怎么定、三类资源在同一个堆上怎样放、别名资源怎样共用偏移，见 [放置与别名](../../textures/placed-aliasing/design.md)。

- 堆的类别位不限制 `MemoryPool`、`CPUPageProperty` 与大小：一个堆可以既放缓冲又放纹理，两类的页属性与堆大小都按"校验规则"的表。
- 运行时不按类别位分堆：层级 2 的驱动要接受一个堆放三类资源，应用只按用途建一个堆时也照收 [推断]。

## 大小与对齐

- 分配大小：`ByteSize` 按 64 KiB 向上取整。D3D12 的堆粒度是 64 KiB [推断]，取整后的大小同时用于运行时分配、GPU 地址长度与 PanVK 内存对象，三处取同一个值。
- GPU 地址对齐：`Alignment` 为 4 MiB 的堆取 4 MiB 对齐，0 与 64 KiB 的堆取 64 KiB。`Alignment=0` 是缺省，D3D12 按 64 KiB 处理 [推断]。
- 运行时分配的对齐与 GPU 地址对齐是两件事：前者是内核分配的页对齐，后者是 PanVK 的地址分配器在逻辑设备地址堆（应用堆是数据窗，其余是首窗）里取地址时的对齐。分配私有数据里的 `Alignment` 填 0（4 KiB），GPU 地址对齐另由调用方传给地址分配器。

## 分配私有数据

`pfnAllocateCb` 的参数有两级私有数据 [SDK: um/d3d12umddi.h:4828-4849]：资源一级是 `D3D12DDICB_ALLOCATE_0022` 的 `pPrivateDriverData`，每条分配一级是 `D3D12DDI_ALLOCATION_INFO_0022` 的 `pPrivateDriverData`。普通堆把 `RKG_ALLOC_PRIV2` 放在每条分配一级；资源一级写 200 字节的共享私有数据：前 56 字节是头部 `RKG_SURF_PRIV`，后 144 字节是描述块。

- 内核驱动建分配时逐条读每条分配一级的私有数据（主仓库 `driver/alloc.c` 的 `RkgAllocParsePriv`），读不到就拒绝整次建分配。
- 资源一级的私有数据分两段（[共享堆与资源](../../sharing/shared-resources/design.md)）：前 56 字节是头部 `RKG_SURF_PRIV`，在二维、单采样、堆的 `CPUPageProperty` 为 `NOT_AVAILABLE`、修饰符为线性的纹理上有效（任意 mip 与层），AFBC 0x51 只在单 mip、单层时有效；线性单 mip、单层与 AFBC 0x51 另过一次 `RkgSurfValidate`，不过时头部写 0。缓冲、一维与三维纹理、多重采样、u-interleaved、AFBC 的其它变体、CPU 可映射堆上的纹理的头部全 0。后 144 字节是描述块，记堆描述、资源描述与布局。内核建分配时只读前 56 字节（同文件的 `RkgAllocNoteSurf`）：全 0 时写一行限频的"not described"后仍然建。描述块由另一个进程的 D3D12 驱动或 D3D 用户态驱动还原堆与资源，内核不读。
- kmod 自己建 BO 时同样只填每条分配一级 [参考: mesa/src/panfrost/lib/kmod/pan_wddm_kmod.c:1120-1127]。

内核驱动对每条分配的私有数据按下面的次序核对，不合格回 `STATUS_INVALID_PARAMETER`，运行时把它作为 `E_INVALIDARG` 交给 `pfnAllocateCb` 的调用方（开发板实测）：

| 次序 | 规则 | 内核日志里的原因 |
|---|---|---|
| 1 | 指针非空，长度不小于 `RKG_ALLOC_PRIV`（32 字节） | `no RKG_ALLOC_PRIV private data` |
| 2 | `Magic` 是 `RKG_ALLOC_PRIV_MAGIC` | `bad magic` |
| 3 | `Version` 不是 1 | `version 1 carries no size (use RKG_ALLOC_PRIV2, shared header section 13)` |
| 4 | `Version` 是 2，且长度不小于 `RKG_ALLOC_PRIV2`（48 字节） | `unknown version or short version-2 data` |
| 5 | `Size` 非 0，且按 4 KiB 取整不回绕 | `size 0 or too large` |
| 6 | `Alignment` 为 0，或是不小于 4 KiB 的 2 的幂 | `alignment not 0 or a power of two >= 4 KiB` |
| 7 | `Reserved` 为 0 | `reserved field not 0` |

`D3D12DDI_ALLOCATION_INFO_0022` 的其余字段（`pSystemMem`、`VidPnSourceId`、`Flags`、`GpuVirtualAddress`、`Priority`、`Reserved`）都取 0，内核驱动不读它们；`NumAllocations` 为 1。`primary` 档例外：`Flags` 置 `D3D12DDI_ALLOCATION_INFO_FLAGS_0022_PRIMARY`，`VidPnSourceId` 写 0（没有有效源号时的取值，规则在两个前端共用的 `pan_wddm_display.h` 的 `pan_wddm_display_primary_source_id`；[分配附加项](#primary-堆的两步建法)）。`hResource` 为空与非空内核驱动都收：非空时运行时为这次分配建一个内核资源，内核驱动按资源一级的前 56 字节判断有没有表面描述，全 0 时只写一行说明，照样建成；`PRIMARY` 堆的头部带表面描述，内核驱动按它记录表面。

`RKG_ALLOC_PRIV2`（主仓库 `driver/rk3588gpu_wddm.h` 第 13 节，48 字节）的填法：

| 字段 | 取值 | 说明 |
|---|---|---|
| `Base.Magic` | `RKG_ALLOC_PRIV_MAGIC`（`'AKGR'`） | 内核驱动按它认私有数据 |
| `Base.Version` | `RKG_ALLOC_PRIV_VERSION_2`（2） | 内核驱动只收 Version 2，Version 1 没有尺寸字段 |
| `Base.Flags` | `CPUPageProperty` 为 `NOT_AVAILABLE` 时 `RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE`，否则 0 | 不可见的堆不让内核把它当作 CPU 可见；另外两种页属性都允许映射。可显示资源另按分配附加项或上 `F_DISPLAYABLE` 等位（"PRIMARY 堆的两步建法"） |
| `Base.BoFlags`、`Base.ExclusiveVmSeq`、`Base.Label` | 0 | 本模块不用内核的独占 VM、标签与 BO 标志 |
| `Size` | 64 KiB 取整后的大小 | 内核按 4 KiB 向上取整后回 `DXGK_ALLOCATIONINFO.Size` |
| `Alignment` | 0 | 0 = 4 KiB；堆描述的 `Alignment` 是 GPU 地址对齐，不填在这里 |
| `Reserved` | 0 | 保留 |

## 内存对象的属性位

内存对象要的 Vulkan 属性位按 `CPUPageProperty` 决定，数值同 `VkMemoryPropertyFlagBits`（`DEVICE_LOCAL` 0x1、`HOST_VISIBLE` 0x2、`HOST_COHERENT` 0x4）[参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2760-2764]：

| `CPUPageProperty` | 属性位 | 理由 |
|---|---|---|
| `NOT_AVAILABLE` | `DEVICE_LOCAL` | 堆不对 CPU 映射，PanVK 的 0 号内存类型只有这一位 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:326-329] |
| `WRITE_COMBINE`、`WRITE_BACK` | `DEVICE_LOCAL \| HOST_VISIBLE \| HOST_COHERENT` | 能映射；PanVK 的最后一个内存类型带这三位 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:358-363] |

- 不要求 `HOST_CACHED`：本驱动的 CPU 映射只有写合并，kmod 不报也不支持 `PAN_KMOD_BO_FLAG_WB_MMAP`，缓存属性与页属性无关（[CPU 映射与缓存属性](../cpu-access/README.md)）。
- kmod 按内核报的一致性取 `is_io_coherent`，本平台不 IO 一致，PanVK 的内存类型只有 `DEVICE_LOCAL`（0x1）与 `DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT`（0x7）两个，上面两组属性位各选到其中之一，arm64、x86 与 amd64 实体相同。设备 IO 一致时上游另有一个同时带 `HOST_CACHED` 的类型排在前面，它也满足上面三位；挑选时取第一个满足要求的类型即可。

## 地址堆的容纳判定

`d3d12_heap_fits_address_range` 判定大小与对齐给定的堆能否放进 `[起点, 起点 + 长度)`：先把起点抬到对齐的整数倍，再核对剩余长度不小于堆大小。只比较大小是不够的——起点没有对齐时会先抬掉一段。

开发板实测的首窗地址堆是 `[0x102000000, 0x200000000)`，长 `0xFE000000`，起点与长度都是 4 MiB 的整数倍。因此一个 4 MiB 对齐、`0xFE000000` 字节的内部堆恰好放得下；`0xFE000001` 字节的取整后是 `0xFE010000`，放不下，由建堆入口回 `E_OUTOFMEMORY` 并写一行原因（堆大小、对齐与地址堆区间，见 [GPU 地址](../gpu-va/design.md)的"地址取用"）。地址堆区间由后端表的 `address_range` 读出；读不到时跳过判定，由导入入口的地址分配失败拒绝。

运行时交下的应用堆（带运行时堆句柄、不按给定地址建）的地址从数据窗取（[GPU 地址](../gpu-va/design.md)的"两个地址堆与分界判据"），容纳判定随之改口径：后端表的 `address_stats` 回真且 `data_window_size` 非 0 时，用 `d3d12_heap_fits_app_range` 按"放得进一个数据窗"判（`data_window_size` 是每窗可用的 `0xFFFF0000`），比首窗大、比一个数据窗小的应用堆建得出；`data_window_size` 为 0（退路单窗、没有预留入口）或后端没有这一项时退回首窗判定。驱动自建的堆照旧按首窗判。放不下那一行末尾写按哪种口径判的（`checked against one data window of …` 或 `checked against the first-window GPU address heap of …`）与 `failure #<n>`，按前 8 次与 2 的幂次限频（[GPU 地址的参考](../gpu-va/reference.md)的"失败行、跨档行与建成行"）。

## 堆对象的建删

memory 一区的设备核心表项在 `src/panfrost/d3d12/d3d12_memory_area.c` 里装进；本模块的建删三个入口实现在两处：纯函数在 `d3d12_heap_rules.h`，堆对象在 `d3d12_heap.c`；映射与解除映射两个入口也实现在 `d3d12_heap.c`，归[CPU 映射与缓存属性](../cpu-access/README.md)。`PRIMARY` 堆的分配另由可显示资源的入口经 `d3d12_heap_create_displayable` 建出（[PRIMARY 堆的两步建法](#primary-堆的两步建法)）。`pfnCreateHeapAndResource` 有三种用法：堆描述与资源描述都非空（堆与资源一起建）、只有堆描述（建堆）、只有资源描述（在已有堆上放置）。堆的部分由本模块完成，资源的部分由资源模块的 `d3d12_resource_create` 完成（[缓冲资源](../buffers/design.md) 的"缓冲对象"）；放置时怎样找到堆见下面的"放置资源怎样指明堆"。

### 私有内存与对象

堆对象就地构造在运行时给的私有内存（`D3D12DDI_HHEAP` 的 `pDrvPrivate`）里。`pfnCalcPrivateHeapAndResourceSizes` 的堆部分回 `sizeof(struct d3d12_heap)`，与堆描述无关：同一个值对所有堆都适用。堆描述为空（放置资源）时堆部分回 0。资源部分由资源模块回答。

对象字段是堆描述副本、取整后的大小、运行时堆资源句柄、核心层分配句柄、PanVK 内存对象、GPU 地址、"分配是否已交给 kmod"一位、"分配尚未建出"一位、"分配日志的属主由本模块设过"一位、放缓冲的堆的 VkBuffer 与它的查找表条目、按需建的整块 VkBuffer 与它的锁、32 位视频地址的映射与它的锁（[32 位视频映射](#32-位视频映射)），以及建在这个堆上的资源的链（[堆上的资源与拆除次序](#堆上的资源与拆除次序)）。打开的堆另有"打开"一位、分配私有标志与为空的所有权位（[共享堆与资源](../../sharing/shared-resources/design.md) 的"所有权与销毁"）。对象对模块外不透明，映射、地址与销毁等入口经 `d3d12_heap.h` 的查询函数读。

### 建立次序

1. 校验堆描述（[校验规则](#校验规则)），失败回 `E_INVALIDARG`；`ByteSize` 取整回绕时回 `E_OUTOFMEMORY`。
2. 判定堆放不放得进逻辑设备的地址堆（[地址堆的容纳判定](#地址堆的容纳判定)）：读后端表交来的地址堆区间，应用堆在数据窗口径下用 `d3d12_heap_fits_app_range` 按一个数据窗判，其余用 `d3d12_heap_fits_address_range` 按首窗判；放不下回 `E_OUTOFMEMORY` 并写一行原因，不建分配。后端读不到区间时跳过这一步。按给定地址建堆时改判地址本身（[按给定地址建堆](#按给定地址建堆)）：这一判定代替容纳判定。
3. 堆描述带 `D3D12DDI_HEAP_FLAG_PRIMARY` 时只记下描述与运行时堆资源句柄，把分配留给同一次调用的资源入口（[PRIMARY 堆的两步建法](#primary-堆的两步建法)）；其余堆继续下面的步骤。
4. 核心层 `pfnAllocateCb` 建一个分配：`NumAllocations` 为 1，`hResource` 填运行时堆资源句柄（驱动自己建的堆为空），`RKG_ALLOC_PRIV2` 放在这一条分配的私有数据里；资源一级是 200 字节的共享私有数据（普通堆头部全 0，`PRIMARY` 堆头部带计划的 `RKG_SURF_PRIV`），描述块接在头部之后（分配附加项，见[分配私有数据](#分配私有数据)与"PRIMARY 堆的两步建法"）。失败回它自己的 HRESULT，没有分配可收。
5. 后端导入为 PanVK 内存对象：大小取分配的大小，GPU 地址对齐取 `d3d12_heap_gpu_va_alignment`，Vulkan 属性位取 `d3d12_heap_vk_memory_properties`。后端表有 `memory_import_ex` 时经它导入：应用堆交 `app_data`（地址从数据窗取），其余交 `INTERNAL`（首窗），按给定地址建的堆另交地址；它交回地址来自哪本账与失败原因。BO 以 owned 方式归 kmod，最后一次放 BO 时 kmod 按运行时堆资源句柄拆分配。导入失败的那一行追加原因与两个地址堆的水位（[GPU 地址的参考](../gpu-va/reference.md)）；每次导入之后按两个地址堆的已用量写跨档行。
6. 建成的堆把三类对象里的分配计数加一，并写一行关键行（大小、内存池、CPU 页属性、标志、`hAllocation`、GPU 地址、运行时堆资源句柄、是否归 kmod，末尾 `GPU address heap=<first|data|pool|unknown>`）。
7. 放缓冲的堆另建 VkBuffer（[放缓冲的堆](#放缓冲的堆)）；`PRIMARY` 堆不建。

分配日志的属主在导入成功之后设：运行时建的堆（带运行时堆资源句柄）记成这个堆的驱动句柄，驱动自己建的堆（句柄为空）保持 0、用途按 kmod 的标签；打开的堆在打开成功之后记成打开出的堆。与堆一起建出的资源随后把同一块分配的属主改成本资源（[缓冲资源](../buffers/design.md) 的"分配日志的属主与放置记录"）。属主经设备后端表的 `memory_set_log_owner` 交给 PanVK 一侧；属主本身记在 kmod 的 BO 记录里，堆对象只存"设过属主"一位。

### 按给定地址建堆

D3D12 运行时按 GPU 地址回放时，能力 1087 报 `RecreateAtTier=1`，地址放在资源描述的 `CreateAtVirtualAddress` 里，堆描述没有地址字段 [SDK: um/d3d12umddi.h:319-328]。带非 0 地址的调用按下面的次序判定。资源类型与 `CreateAtVirtualAddress` 的判定在入口，早于建共享计划与建分配。地址本身的对齐与地址堆区间判定只在建分配（`pfnAllocateCb`）之前。

1. 资源类型不是缓冲：拒绝，原因短语写 `CreateAtVirtualAddress=0x… is set on a resource of type <类型号>; only heaps and buffers can be created at a given GPU virtual address`，回 `E_INVALIDARG`，不建堆。依据：非 0 地址只对堆与缓冲有效 [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:44]。`D3D12DDI_HEAP_FLAG_PRIMARY` 的堆只放纹理，已在建堆之前按这一条拒绝。
2. 缓冲且堆描述非空（提交缓冲，或应用建 `ID3D12Heap` 时连带建的覆盖整个堆的缓冲）：堆按这个地址建，缓冲在偏移 0，地址等于它。
3. 缓冲且堆描述为空（放置缓冲）：不取地址。解析出堆与偏移之后核对"堆的地址加偏移等于给定地址"，不等时拒绝，原因短语写 `CreateAtVirtualAddress=0x… does not match the heap address 0x… + HeapOffset <偏移>`，回 `E_INVALIDARG`（[放置资源怎样指明堆](#放置资源怎样指明堆)）。依据：放置资源的 GPU 地址必须等于给定地址 [参考: ext-src/DirectX-Specs/d3d/RecreateAtGpuva-public.md:46]。
4. 建堆入口按 `d3d12_heap_create_at_check` 判地址本身，两条都回 `E_INVALIDARG`：
   - 地址不是 GPU 地址对齐的整数倍（`Alignment` 为 4 MiB 时 4 MiB，其余 64 KiB）。原因短语写 `CreateAtVirtualAddress=0x… is not <对齐>-byte aligned`。
   - 地址加大小回绕、地址在地址堆之前，或末尾越过地址堆。原因短语写 `CreateAtVirtualAddress=0x… size 0x… is outside the device's GPU address heap 0x… + 0x…`。
5. 判定通过之后由后端按这个地址导入。地址已被占用或跨过预留范围时，后端取址失败：分配已由 `pfnAllocateCb` 建出，按导入失败的收尾拆掉，回 `E_INVALIDARG`，堆不交出去，不出页错误。

- 后端读不到地址堆区间时按原因拒绝：地址由运行时指定，没有区间判不出合不合法，不能由后端另选一个。
- 按给定地址建成的堆记下一位，详细开关下另写一行 `pfnCreateHeapAndResource: heap <地址> created at a given GPU address: create_at=1, address=0x…`；建成行的格式不变。
- 只建堆、资源描述为空时，这次调用里只有堆描述。只建堆时的地址来源没有参考：规范只在资源描述里给 `CreateAtVirtualAddress`，`D3D12DDIARG_CREATEHEAP_0001` 没有地址字段，WDK 头里 `TIER_1` 的注释也只提资源描述 [SDK: um/d3d12umddi.h:13397-13405]。本驱动按下面的推断处理 [推断]：应用建 `ID3D12Heap` 时运行时把堆描述与一份同宽的缓冲描述一起交下（"大小与对齐"一节与开发板实测），能放缓冲的堆因此总有一份缓冲描述，地址可以经它的 `CreateAtVirtualAddress` 交下；只放纹理的堆上没有任何对象有 GPU 地址（纹理没有 `GetGPUVirtualAddress`），资源描述为空的调用没有地址可读，驱动照普通堆建、地址自选。
- 开发板实测：只放纹理的堆（`D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES`）在 `SetNextAllocationAddress` 之后按地址重建时，两个硬件适配器上回放一侧取到的堆地址都与录制时相同。探针的 `tools_recreate_texheap`（[探针的 `-tools` 组](../../testing/probe-graphics/README.md)）在两个适配器上都打印 `test=tools_recreate_texheap stage=replay2 … want=0x00000001fffd0000 got_heap=0x00000001fffd0000 same=1 removed=0x00000000`，设备没有被移除。这次建堆的驱动日志入参行是 `pfnCreateHeapAndResource: args: heap desc … ByteSize=65536 Alignment=65536 MemoryPool=0 CPUPageProperty=0 Flags=0xa6 …`：`Flags` 是 CPU 不能映射的堆的 `0x26` 加 `D3D12DDI_HEAP_FLAG_0115_IMPLICIT`（`0x80`）。驱动只从资源描述的 `CreateAtVirtualAddress` 读地址，运行时预留的范围又不在自选地址的范围里，因此运行时对只放纹理的堆同样交下了带这个地址的缓冲描述 [推断]；堆按上面第 2 条建在给定地址上。

### PRIMARY 堆的两步建法

`D3D12DDI_HEAP_FLAG_PRIMARY`（0x10）表示这个堆放交换链缓冲。缓冲是不是可显示资源要同一次 `pfnCreateHeapAndResource` 交下的资源描述，堆描述的校验只看得到堆，因此这一位收下，判定与建法计划归可显示资源（[可显示资源的判定与建法](../../present/displayable/design.md)）。建法分两步：

1. `d3d12_heap_create` 校验堆描述、记下描述与运行时堆资源句柄，把对象的"分配尚未建出"位置位，写一行详细行（标志含 `PRIMARY`，分配要等同一次调用的资源描述），返回 `S_OK`。这一步不建分配：分配句柄仍为 0，`d3d12_heap_is_created` 回假，`d3d12_heap_allocation_pending` 回真，"分配尚未建出"期间 `d3d12_heap_desc` 仍然回答描述。
2. 可显示资源的入口算好计划之后调 `d3d12_heap_create_displayable`，带一份分配附加项。这一步清掉"分配尚未建出"，按上面第 4～6 步建分配与内存对象；建成行与一步建法相同。

分配附加项 `struct d3d12_heap_alloc_extras` 由可显示计划得出（[可显示资源](../../present/displayable/reference.md) 的"结构字段"）：

| 字段 | 作用 |
|---|---|
| `resource_private_data`、`resource_private_data_size` | 资源一级私有数据，指向计划的 200 字节（头部 56 字节加描述块 144 字节），长度是 200；写成 `D3D12DDICB_ALLOCATE_0022` 的 `pPrivateDriverData` 与 `PrivateDriverDataSize` |
| `priv_flags` | 叠加进 `RKG_ALLOC_PRIV2.Base.Flags` 的位，与按 CPU 页属性写的那一位或起来；缺省档为 0x21（`F_DISPLAYABLE` 与 `F_NO_CPU_VISIBLE`） |
| `allocation_primary` | 置 `D3D12DDI_ALLOCATION_INFO_0022.Flags` 的 `PRIMARY` 位 |
| `vidpn_source_id` | 写进 `VidPnSourceId`；四档都是 0（`primary` 档没有有效源号，按共用规则写 0） |
| `min_size` | 分配大小的下限，取可显示计划的最小分配大小与后端查询大小中的大者 |

分配大小的算法：先取 64 KiB 取整后的 `ByteSize`，与 `min_size` 取大者，再按 4 KiB 向上取整；`RKG_ALLOC_PRIV2.Size`、内存对象的大小与核心层分配的大小都用这个值。附加项传空时两级私有数据、标志与大小与驱动自建的堆相同（资源一级指针为空、长度 0，`Flags` 只有按 CPU 页属性写的那一位）。

设备、堆或附加项为空，或堆没有待建的分配时，`d3d12_heap_create_displayable` 写一行原因并回 `E_INVALIDARG`，分配不建。只建堆、没有资源描述的调用无法创建这份分配：`pfnCreateHeapAndResource` 在堆描述校验通过之后按可显示判定的同一条原因（`pResourceDesc=0 (a PRIMARY heap is created without a resource description)`）写一行，拆掉只记了描述的堆，回 `E_INVALIDARG`；内核与后端都不调，分配计数不变。

### 放缓冲的堆

运行时经 `pfnCreateHeapAndResource` 建的堆（`d3d12_heap_create_runtime`），`Flags` 含 `D3D12DDI_HEAP_FLAG_BUFFERS` 且分配已建出时，在整块内存上建一个 VkBuffer（偏移 0、大小为分配大小），并把 `[堆的 GPU 地址, 堆的 GPU 地址 + 分配大小)` 登记进设备的地址查找表（[GPU 地址](../gpu-va/design.md) 的"查找表"），写一行 `heap <地址> VkBuffer <句柄> covers the whole heap: size=<大小>, GPU address=<地址>`。堆里的缓冲资源都引用这个 VkBuffer 加自己的放置偏移，不另建、不另登记（[缓冲资源](../buffers/design.md) 的"缓冲对象"）。这与 vkd3d-proton 相同：放置缓冲从堆的分配里切出一段，地址表每块分配一条 [参考: ext-src\vkd3d-proton\libs\vkd3d\resource.c:4774-4786]、[参考: ext-src\vkd3d-proton\libs\vkd3d\memory.c:1269-1271]。

- 分配大小超过单个 VkBuffer 的上限 `D3D12_HEAP_MAX_BUFFER_SIZE`（`UINT32_MAX`，与 PanVK 的 `PANVK_MAX_BUFFER_SIZE` 同值）时无法建出，写出堆、`ByteSize`、分配大小、`Flags` 与上限，回 `E_OUTOFMEMORY`。后端建 VkBuffer 失败回它的 HRESULT，后端没有建缓冲入口回 `E_FAIL`。这几种失败都按"销毁次序"拆掉刚建的分配。只放纹理的堆不受这一条限制。
- 登记失败（条目内存不足）只写一行，堆仍然建成。
- 后端交回的 VkBuffer 地址与堆地址不同时写一行，以堆地址为准。
- 不建 VkBuffer 的堆：`Flags` 不含 `BUFFERS` 的堆；分配留给资源入口的 `PRIMARY` 堆（只放可显示纹理）；驱动自己经 `d3d12_heap_create` 建的内部堆（命令池的临时块、描述符堆与根签名的内嵌内存），它们的使用者各自建缓冲，应用不会按地址访问它们。例外是驱动第一次经 `d3d12_heap_whole_buffer` 要求按字节写堆内存时，不含 `BUFFERS` 的堆与已建出分配的 `PRIMARY` 堆会按下节按需建一个内部 VkBuffer。

### 整块 VkBuffer 的按需建立

`d3d12_heap_whole_buffer` 供驱动的录制入口按字节区间写堆内存，例如增强屏障在计算与复制列表上把 AFBC 头部写零。它不改变建堆时建哪些对象：

- 放缓冲的堆直接返回建堆时已有的 `heap->buffer`，不取新锁，也不再建对象。
- 其他已建出分配的堆第一次调用时，经 `buffer_create` 建偏移 0、大小为分配大小的 VkBuffer，存进 `fill_buffer`，之后返回同一个。`fill_lock` 独占保护检查与建立，几个列表录制线程同时使用一个堆时也只建一个。建立失败不缓存，下一次调用重试。
- 分配尚未建出的 `PRIMARY` 堆、空堆、超过 `D3D12_HEAP_MAX_BUFFER_SIZE` 的堆、后端缺席或建立失败时，写原因并返回 `NULL`。原因行写堆、大小、上限或 HRESULT。
- 按需对象不登记地址查找表，`d3d12_heap_backend_buffer` 的回答不变。应用不能借它放置缓冲，放置缓冲仍要求堆含 `BUFFERS`；这个对象仅供驱动自己按偏移写内存。
- 拆堆时先拆已有 `heap->buffer`，再拆 `fill_buffer`，最后释放内存对象。运行时拆堆时列表录制已不再使用堆，销毁路径不取 `fill_lock`。

### 32 位视频映射

视频单元只认 4 GiB 以下的地址。堆的分配经后端表视频子表的 `map32` 映射成一个 32 位视频地址（内核的 VidMm 在 32 位范围内自选起点），按堆缓存（`d3d12_heap_video_va32`）：

- 映射记在堆对象里（`va32`、`va32_bytes` 与 `va32_mapped` 三项加一把 `va32_lock`），第一次被要时映射一次，此后重复要交回同一个地址；映射的大小是堆的分配大小（`ByteSize` 取整后的值）：内核按整块分配映射，堆里的资源都落在这块里。
- 几个线程可以同时要同一个堆的地址，检查与映射在锁内串行化；映射失败不缓存（三个字段保持原样，下一次调用重试），第一次失败写一行原因（堆、分配句柄、字节数与返回码），同一原因只计数。
- 堆没有分配（`PRIMARY` 堆的两步建法没有走到第二步）时写原因回 `E_INVALIDARG`；后端没有视频子表时回 `E_FAIL`。
- 资源的 32 位地址是堆的映射加自己在堆里的偏移（`d3d12_video_res_va32`，缓冲与纹理都收，提交资源的偏移是 0）；地址加偏移超过 32 位时回 `E_INVALIDARG`。映射要的分页队列与同步对象由后端按设备建一块视频命令缓冲，映射与解映射的内核一步、命令缓冲的建与拆见[视频资源](../../../video/d3d12-video/resources/design.md)的"32 位视频映射"与[内部接口](../../backend/internal-api/reference.md)的视频一节。

### 内嵌 GPU 内存

描述符堆的着色器可见堆与根签名的静态采样器集合各在私有内存里内嵌一块 GPU 内存，经同一对函数建拆：

- `d3d12_heap_create_embedded`：堆对象就地构造在调用方给的存储里，堆描述固定为 L0 内存池、写合并、只放缓冲、节点 1、对齐 0，运行时堆资源句柄为空；经 `d3d12_heap_create` 建立、`d3d12_heap_map` 映射一次，把映射到的整块内存写成 0（全 0 是空描述符），交出映射指针。
- 失败按相反次序收尾：建立失败回 `d3d12_heap_create` 的 HRESULT；映射失败先销毁堆，回映射的 HRESULT；映射指针为空或映射大小放不进 `SIZE_T` 时先解除映射并销毁堆，回 `E_OUTOFMEMORY`。每种失败写一行，带调用方的入口名与持有内存的对象（例如 `pfnCreateDescriptorHeap: descriptor heap <地址> embedded heap create failed (HRESULT 0x<8 位>), <字节数> bytes`），调用方需要别的返回码时自行折算。
- `d3d12_heap_destroy_embedded`：解除映射，再销毁堆。映射保持到这一步。

### 失败收尾

- 校验失败、容纳判定失败与核心层分配失败：没有分配被建出，不调 `pfnDeallocateCb`。
- 导入在 BO 被 kmod 接管之前失败：分配还在核心层，本模块调 `pfnDeallocateCb` 收回（`hResource` 取运行时堆资源句柄，`HandleList` 是那一个分配句柄）。`hResource` 非空时运行时按资源释放、不看句柄表 [SDK: um/d3dumddi.h:4045-4051]；为空时按句柄表释放。两种情况都只有这一个分配，两项都填。
- 导入在 BO 被接管之后失败：PanVK 已经把 BO 放掉，kmod 随最后一次放 BO 拆分配，本模块不再调一次，避免拆两次。
- 后端用导入入口的 `out_allocation_owned` 回答属于哪一种：失败回假表示分配还归核心层，成功或接管之后回真。
- 核心层建分配与拆分配两个回调返回五个移除码之一时，把设备标成已移除（`d3d12_device_note_callback_hr`），返回值与原因行照旧（[设备移除与恢复](../../integration/device-removed/design.md)）。

`PRIMARY` 堆的失败点在两步之间与第二步之后（[可显示资源](../../present/displayable/design.md) 的"失败回收"）：

- 判定不过、后端缺席、后端查询失败或回答不可用：都在建分配之前返回，堆上还没有分配，"分配尚未建出"保持置位；建堆与资源入口随后拆这个堆时只清这一位，不再写行（原因已在失败处写过），不改变分配计数。
- 第二步的核心层分配失败或导入失败：与一步建法的收尾相同。
- 建图像失败或建成后核对不符：图像已拆，`pfnCreateHeapAndResource` 用刚建的堆调 `d3d12_heap_destroy`，分配按导入的所有权收回。

失败之后私有内存里的对象保持全零：运行时若仍调 `pfnDestroyHeapAndResource`，它看到分配句柄为 0，什么也不做。

### 销毁次序

1. 资源链上还有资源时，先把它们逐个拆掉并置成零值（`d3d12_resource_destroy_all_in_heap`）。运行时先拆资源、后拆堆时链是空的，这一步不动作。
2. 放缓冲的堆注销地址查找表的条目，再销毁建堆时的 VkBuffer；随后销毁按需建的整块 VkBuffer。注销在销毁之前：注销之后别的线程的查找不再交出它。
3. 被要过 32 位视频地址的堆在释放内存对象之前解映射（后端表视频子表的 `unmap32`）：视频作业按这段地址访问分配，内存对象放掉之后地址不再归这个堆；没有被要过的堆不调内核。调用前提由运行时保证：D3D12 规定应用在 GPU 用完（栅栏 signaling）之前不得拆堆。
4. 设过属主的堆在放掉内存对象之前把属主清 0：这块分配此后不再属于哪个堆、资源、描述符堆或查询堆。驱动自己建的内嵌堆一直是 0，不调这一项。
5. 后端释放内存对象（`memory_free`）。BO 归 kmod 时，kmod 在最后一次放 BO 时按运行时堆资源句柄拆分配。
6. 分配没归 kmod 时，本模块调核心层 `pfnDeallocateCb`。
7. 三类对象里的分配计数减一，写一行关键行（大小、`hAllocation`、GPU 地址与剩余分配数），随后把对象清零。

`hHeap` 为空、`hDevice` 为空或堆对象没有建出时不改变计数。

### 堆仍被保留资源映射时的销毁

保留资源的块可以映射到堆的 64 KiB 偏移上（[块映射](../../tiled/tile-mappings/README.md)）。堆对象记被映射的块数与映射到它的资源表，由块映射在改写映射表的同一段锁内加减。规范要求应用在拆堆之前不再访问映射到它的块；但页表项仍指向已放掉的分配时，GPU 的任何访问都会落到被复用的内存上，NULL 块也读不到 0。因此，被映射的块数不为 0 时，销毁次序的第 1 步之后、第 2 步之前调 `d3d12_tile_map_heap_destroy`：

1. 把每份资源映射表里指向本堆的块改成 NULL，计数清 0。
2. 能借到一条 3D、计算或复制队列时，在它的提交锁内把这些块当场绑回各资源的零页，等完成点。
3. 借不到队列或绑回出错时，资源挂回设备的待做链表，由下一个队列入口按映射表整份重绑。

之后仍按销毁次序的其余各步放掉堆的内存与核心层分配，内存不留到以后：释放分配要用运行时交下的堆资源句柄，`pfnDestroyHeapAndResource` 返回之后它不再有效。挂回待做链表的资源在重绑之前，这些块的地址处于系统收回分配后的状态；应用按规范在拆堆之后不再访问它们。

代价：拆堆时多一次绑定。原因行、锁次序与等待完成点的失败处理见[块映射的设计](../../tiled/tile-mappings/design.md)的"堆与映射的生命周期"。

## 放置资源怎样指明堆

放置资源的调用里堆描述为空，资源要建在一个已有的堆上。驱动收两种指法，由资源模块的同一个函数（`d3d12_resource.c` 的 `d3d12_resource_resolve_placement`）解析成"堆加偏移"，缓冲与纹理共用，之后的校验与建立只有一条路径：

| 指法 | 入参 | 堆 | 偏移 |
|---|---|---|---|
| 堆句柄 | `hHeap` 非空 | `hHeap` 指的堆，必须已经建出 | `ReuseBufferGPUVA.BaseAddress.UMD.Offset` |
| 基资源 | `hHeap` 为空，`ReuseBufferGPUVA.BaseAddress.UMD.hResource` 非空 [SDK: um/d3d12umddi.h:435-447] | 基资源所在的堆 | `ReuseBufferGPUVA.BaseAddress.UMD.Offset` |

- 开发板实测：运行时放置缓冲时用第二种。应用建 `ID3D12Heap` 时，运行时把堆描述与一份同宽的缓冲描述一起交下，驱动建堆并在偏移 0 上建一块覆盖整个堆的缓冲（下文称"与堆一起建出的缓冲"）。应用在这个堆上建放置缓冲时，`pfnCalcPrivateHeapAndResourceSizes` 与 `pfnCreateHeapAndResource` 的堆描述都为空，`hHeap` 与 `hRTHeap` 都为空，`ReuseBufferGPUVA.BaseAddress.UMD.hResource` 是那块缓冲的资源句柄，`Offset` 是应用给的堆内偏移。实测的一组取值：堆 131072 字节（`CPUPageProperty=1 Flags=0x2e`），放置缓冲 `Width=65536`、`Offset=0`。
- 基资源必须是与堆一起建出的缓冲。它在堆的偏移 0 上，相对它的偏移就是堆里的偏移。基资源没有建出、是纹理、或是放置在堆里的缓冲时拒绝。DDI 0115 起还要不是提交资源：基资源的堆描述带 `D3D12DDI_HEAP_FLAG_0115_IMPLICIT` 时它是提交资源的隐含堆，按原因拒绝（"校验规则"的 0x80 一段）。
- `hHeap` 非空时不读基资源句柄。运行时放置纹理时用哪一种指法没有实测；两种都能解析出堆。
- 两种指法都没有、`hHeap` 没有建出、基资源不合格时回 `E_INVALIDARG`，拒绝行写出两个句柄、偏移、宽度、资源类型与基资源的类型；偏移加大小超出堆时由放置校验拒绝，拒绝行同样写出这些原值（[缓冲资源的参考](../buffers/reference.md) 的"日志行"）。建入口回 `E_INVALIDARG` 时运行时移除设备（开发板实测）。
- 放置缓冲的 GPU 地址是堆的地址加偏移。运行时自己按"基资源的地址加偏移"计算放置缓冲的地址，不向驱动查询（[缓冲资源](../buffers/design.md) 的"地址怎样交给运行时"）；基资源的地址就是堆的地址，两边的结果相同。

## 堆上的资源与拆除次序

显存只归堆：堆对象持有核心层分配、PanVK 内存对象与放缓冲的堆的 VkBuffer。缓冲与纹理（与堆一起建出的、放置的）都不持有分配：缓冲是堆的 VkBuffer 里的一段，纹理是绑在堆的内存对象上的 PanVK 图像；资源对象里存着堆的指针。放置资源不引用基资源，基资源只在建立时用来找到堆。

堆对象带一条资源链，建在它上面的每个资源建成时挂上，拆除时摘下。拆除的次序不同，结果都是每个后端对象恰好放一次（缓冲没有自己的后端对象，堆的 VkBuffer 随堆放一次）：

| 次序 | 处理 |
|---|---|
| 先拆放置资源，再把堆与一起建出的缓冲一同拆（运行时的次序：放置资源拆除时只给资源句柄，拆 `ID3D12Heap` 时两个句柄都给） | 各资源从链上摘下（纹理放图像）；拆堆时链是空的 |
| 先拆与堆一起建出的缓冲，放置资源还在 | 放置资源不受影响：它们引用的是堆与堆的 VkBuffer，地址查找表里只有堆的一条 |
| 堆先拆，或堆与一起建出的缓冲一同拆时放置资源还在 | 堆的拆除入口先把链上的资源逐个拆掉（纹理放图像、写销毁行）并把资源对象置成零值，再注销地址、放 VkBuffer 与内存对象；写一行原因。运行时之后拆这些资源时看到零值，不动作 |

- 堆对象与资源对象的内存都归运行时。堆被拆后它的私有内存不再可用：资源不能留着堆的指针，"延后释放"也不能记在堆对象里。堆被拆时就地拆掉它上面的资源是唯一不留悬空指针的做法。
- 资源链、资源对象里的链结与资源的整个拆除过程由资源模块的一把进程级的锁保护。锁不放在堆对象里：拆资源的线程要靠这把锁得知自己已被堆的拆除入口拆掉，那时堆对象已经不在。
- 命令池的暂存块也经 `d3d12_heap_create` 建堆（不建堆的 VkBuffer），它上面的后端缓冲由命令池自己建、不是资源对象，不挂链，由命令池自己先拆。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 堆大小取整，不拒绝非 64 KiB 倍数的 `ByteSize` | 运行时可能传任意大小，取整后仍然是一个合法分配 | 拒绝非倍数（会把运行时的合法请求挡在外面） | [推断] |
| `Alignment=0` 按 64 KiB | D3D12 的缺省堆对齐是 64 KiB | 把 0 当非法值拒绝 | [推断] |
| 4 MiB 对齐的堆取 4 MiB 的 GPU 地址对齐，其余取 64 KiB | 堆描述里的对齐要求必须满足；其余按地址堆的粒度即可 | 一律 64 KiB（4 MiB 的堆可能落不到对齐处） | [推断] |
| 不要求 `HOST_CACHED` | CPU 映射只有写合并，要求缓存类型会挑不到类型 | 要求 `HOST_CACHED`（kmod 不支持 WB 映射） | [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_physical_device.c:344-354] |
| `RKG_ALLOC_PRIV2.Alignment` 填 0 | 堆描述的对齐是 GPU 地址对齐；内核分配 4 KiB 页对齐即可 | 把 `Alignment` 原样填给内核（把两件事混在一起） | 主仓库 `driver/rk3588gpu_wddm.h` 第 13 节；D3D10 先例的填法 [参考: mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/Resource.cpp:777] |
| 核心层分配只由一方拆：BO 归 kmod 时由 kmod，否则由前端 | 同一块分配拆两次会让内核收到两次释放；导入入口的 `out_allocation_owned` 已经回答归谁 | 不论所有权都在前端再调一次 `pfnDeallocateCb` | [参考: mesa/src/panfrost/vulkan/panvk_d3d12_memory.c:13-19] |
| 收下 `COHERENT_SYSTEMWIDE` | 运行时给每个 CPU 能映射的堆都带这一位；统一内存上 CPU 写入的内容对 GPU 直接可见 | 拒绝（上传堆与回读堆都无法创建，运行时移除设备） | 开发板实测：`CPUPageProperty` 为 1、2 的堆 `Flags=0x2e` |
| 收下 `PRIMARY`，把分配留给资源入口 | 交换链缓冲的形状与格式要同一次调用交下的资源描述，堆描述的校验只看得到堆；分配要带资源级表面描述、私有标志与分配的 `PRIMARY` 位，这些都要等资源描述 | 在堆描述校验里拒绝（看不到资源描述，合法的交换链缓冲也无法创建）；在堆上不带附加项建分配（内核与 dwm 无法获得表面描述） | 开发板实测：运行时建交换链缓冲时经 `pfnCreateHeapAndResource` 一次交下两份描述 |
| 两种指法先解析成"堆加偏移"，后面只有一条建立路径 | 与堆一起建、经堆句柄放置、经基资源放置三者的差别只在堆与偏移从哪里来 | 为每种指法各写一个建立入口（校验与建立的代码重复） | 开发板实测运行时放置缓冲时 `hHeap` 为空、给基资源 |
| 基资源只收与堆一起建出的缓冲 | 只有它在堆的偏移 0 上，相对它的偏移才等于堆里的偏移；运行时也只给这一种 | 任何缓冲都能当基资源（偏移要再加基资源的偏移，运行时没有这种用法） | 开发板实测；[推断] |
| 堆被拆时先拆掉它上面仍在的资源 | 堆对象的内存归运行时，拆后不能再被引用；资源置成零值后运行时再拆不动作，后端对象只放一次 | 给堆加引用计数、等最后一个资源拆掉再释放（堆对象的私有内存那时已被运行时收回）；不处理（资源里的堆指针悬空） | [推断] |
| 头文件里没有的 `Flags` 位一律拒绝 | 不静默丢弃运行时要求的行为，拒绝时写出整份标志值 | 忽略未知位 | 未知位可能表示本驱动没有实现的用途 |
