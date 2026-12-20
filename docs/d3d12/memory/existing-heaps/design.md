# 从已有内存建堆的设计

本文件写两种打开 API 的完整路径：运行时怎样建标准分配、用户态驱动怎样打开、打开出的堆是什么、缓冲怎样放进去、驻留归谁，以及缓存一致性的结论。接口、私有数据与日志行见 [reference.md](reference.md)。

## 概述

`ID3D12Device3::OpenExistingHeapFromAddress` 与 `OpenExistingHeapFromFileMapping` 把应用已经提交的一段系统内存交给运行时，运行时把它包成一个 `ID3D12Heap`。这块堆覆盖整段内存（"wraps the entire VirtualAlloc region"），可以放放置资源 [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12device3-openexistingheapfromaddress.md:3]。

运行时经 KMT 建一个类型为 `EXISTINGHEAP` 的标准分配，再以 `pfnOpenHeapAndResource` 把它交给用户态驱动。已有内存的地址由运行时经 `D3DDDI_ALLOCATIONINFO2.pSystemMem` 交给 dxgkrnl，内核驱动的入参里没有这个地址，因此内核驱动不报 `ExistingSysMem`（[标准分配的设计](../../../kmd/memory/standard-allocations/design.md)的"建分配时的标志"）。

## 调用次序

| 步 | 谁调谁 | 入参要点 | 依据 |
|---|---|---|---|
| 1 | 运行时 → `D3DKMTCreateAllocation` | `Flags.StandardAllocation = 1`，`pStandardAllocation->Type = D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP`，`ExistingHeapData.Size` = 字节数；已有内存的地址在 `D3DDDI_ALLOCATIONINFO2.pSystemMem` | [SDK: shared/d3dkmthk.h:1514-1550、:1573、:1608-1640]；[SDK: shared/d3dukmdt.h:395] |
| 2 | dxgkrnl → 内核驱动的 `DxgkDdiGetStandardAllocationDriverData`（两趟）、`DxgkDdiCreateAllocation` | GDI 表面、子类型 7、宽 = 字节数、高 1、格式 0；内核驱动回 88 B 的分配私有数据、资源级私有数据 0 B | 开发板实测（`type 4 131072x1 fmt 0 gdi type 7`）；[标准分配的设计](../../../kmd/memory/standard-allocations/design.md#跨适配器分配) |
| 3 | 运行时 → 用户态驱动的 `pfnCalcPrivateOpenedHeapAndResourceSizes`、`pfnOpenHeapAndResource` | `D3D12DDIARG_OPENHEAP_0003`：`NumAllocations = 1`，`pOpenAllocationInfo[0]` 带分配句柄与第 2 步的 88 B，资源级私有数据 0 B；没有堆描述 | [SDK: um/d3d12umddi.h:484-492、:6864-6866]；开发板实测（`resource private data valid size=0; allocation private data size=88`） |
| 4 | 运行时驻留打开的堆 | 对象是打开的堆（`D3D12DDI_HT_HEAP`），换算成它的分配句柄；驻留计数只决定 GPU 映射是否有效 | 可驻留对象在建立时由运行时驻留 [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12device-makeresident.md:94]；打开的堆同属 `ID3D12Heap` [推断] |
| 5 | 运行时 → `pfnCreateHeapAndResource`（只有资源描述） | 在打开的堆上放置缓冲；`hHeap` 是打开的堆，或基资源是第 3 步带资源私有内存时建的覆盖整个堆的缓冲 | 开发板实测（偏移 0 与 65536 各建一个放置缓冲，`place0_hr=0`、`place1_hr=0`）；放置的两种方式见[缓冲资源](../../memory/buffers/README.md) |
| 6 | 运行时 → `pfnWriteBufferImmediate` | DRED 的自动面包屑每张命令列表录 `MARKER_IN`、`MARKER_OUT`，目的地址落在第 5 步的缓冲里 | [DRED 的设计](../../integration/dred/design.md) |
| 7 | 设备移除之后，运行时用 CPU 读已有内存 | 不经驱动 | 已有堆的说明："The created heap can persist even in the event of a GPU-fault or device-removed scenario" [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12device3-openexistingheapfromaddress.md:3] |

第 2、3 步的私有数据长度在开发板上逐项核对过；第 5 步的两个放置缓冲与释放次序已在探针上核对；第 7 步（设备移除后运行时用 CPU 读已有内存）未上板核对。

## 三种内存来源

| 来源 | 取得内存的方式 | `OpenExistingHeapFromAddress` 的入参 |
|---|---|---|
| 写回缓存 | `VirtualAlloc(NULL, 131072, MEM_COMMIT \| MEM_RESERVE, PAGE_READWRITE)` | 段的基地址 |
| 写合并 | 同上，保护属性加 `PAGE_WRITECOMBINE` | 段的基地址 |
| 匿名文件映射 | `CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 131072, NULL)` 加 `MapViewOfFile` | 文件映射句柄，用 `OpenExistingHeapFromFileMapping` |

三种来源在打开之前都由应用经自己的地址写入两段图样；打开之后按同一套步骤放置缓冲、GPU 读、GPU 写与映射读回。

## 打开出的堆

应用从 `ID3D12Heap::GetDesc` 看到的描述由运行时给出，不是驱动在 `pfnOpenHeapAndResource` 里填的。开发板实测（11_0，WARP 同值）：

| 来源 | `desc_type` | `desc_cpu` | `desc_pool` | `desc_flags` | `desc_size` |
|---|---|---|---|---|---|
| 写回缓存 | 4（`CUSTOM`） | 3（`WRITE_BACK`） | 1（`L0`） | `0x421` | 131072 |
| 写合并 | 4（`CUSTOM`） | 2（`WRITE_COMBINE`） | 1（`L0`） | `0x421` | 131072 |
| 匿名文件映射 | 4（`CUSTOM`） | 3（`WRITE_BACK`） | 1（`L0`） | `0x421` | 131072 |

- `0x421` 是 `SHARED`（0x1）、`SHARED_CROSS_ADAPTER`（0x20）与 `ALLOW_SHADER_ATOMICS`（0x400）的组合。跨适配器堆必须是共享堆 [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\shared-heaps.md:50-56]。
- 驱动自己的打开计划是 L0、`WRITE_BACK`、只放缓冲（`BUFFERS`）；DDI 上没有堆描述，计划只在驱动内部使用（[reference.md](reference.md)的"打开计划"）。
- 与 vkd3d-proton 的软件实现相比，本运行时的描述多了 `ALLOW_SHADER_ATOMICS`，且没有把"只放缓冲"写成拒绝位；vkd3d-proton 对同一 API 用 `ALLOW_ONLY_BUFFERS | SHARED | SHARED_CROSS_ADAPTER`（0xE1）、`WRITE_BACK`、L0 [参考: ext-src\vkd3d-proton\libs\vkd3d\device.c:7568-7577]。

## 放置缓冲

跨适配器堆上只能放带 `D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER` 的资源 [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\shared-heaps.md:55]。开发板实测：偏移 0 与 65536 的 64 KiB 放置缓冲都建成（`place0_hr=0`、`place1_hr=0`）；不带该标志的放置缓冲由运行时返回 `0x80070057`，不进入驱动。堆的 `BUFFERS` 标志由驱动内部的打开计划决定，放置纹理不在本路径上。

## 映射与 CPU 指针

- 探针经 `ID3D12Resource::Map` 读回偏移 0 的放置缓冲，映射指针与应用的地址相同（`map_same=1`）时，说明运行时把应用这段系统内存交给了核心层，驱动的映射落在同一批页面上 [推断]。写回缓存与写合并两种 `VirtualAlloc` 来源都是 `map_same=1`。
- 匿名文件映射的来源是 `map_same=0`；应用读的是自己的视图，驱动的映射落在同一条节对象的另一个视图地址上 [推断]。内容仍一致。

## 驻留归属

- 打开的堆背后的 BO 带 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY`：kmod 第一次映射不取驻留引用，驻留由运行时在建立时取得（[驻留的设计](../residency/design.md)的"驻留归属"）。
- 开发板实测：`pfnMakeResident` 的第一次调用是 `NumObjects=0`，换算出 0 个分配；之后有一次交下 1 个对象。驱动不按打开的堆另取驻留引用。

## 缓存一致性与 ExistingSysMem 的结论

- 开发板实测（11_0，两个架构相同）：三种来源的 GPU 读都得到应用写的内容（`gpu_read_fnv0=0x22389dc5`、`gpu_read_fnv1=0x0b789dc5`），GPU 写都落到应用的地址上（`gpu_write_fnv0=0x83d09dc5`、`gpu_write_fnv1=0x41f29dc5`），两个方向的 `mismatch` 都是 0。
- 内核日志对这块分配建出跨适配器堆，报 `flags2 5`（`cpuvis 1 cached 1 permanent-sysmem 0`）与私有标志 4（GPU 不经缓存）；没有 `-> 0xc000000d`。dxgmms2 接受 `Cached = 1`，内容核对全部通过。
- 本平台 GPU 与 CPU 缓存不一致，但写回缓存的来源与写合并的来源都一致。CPU 缓存由 VidMm 对 `Cached` 分配在适当的时候清理 [参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3dkmddi\ns-d3dkmddi-_dxgk_allocationinfoflags_wddm2_0.md:69-77]；具体在哪些时刻清理没有文档，结论以开发板实测为准。
- 因此内核驱动不需要为已有内存堆另报 `ExistingSysMem`：GPU 读与 GPU 写两个方向都与应用的内存一致，后备就是应用这段内存。

## 路径之外的项

- 页错误信息（`page_fault`）归内核驱动的页错误上报，不经这条路径。
- 保留（平铺）资源的描述、复制与更新归[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）；本路径打开的堆只放缓冲。
- 跨适配器纹理与有格式的标准分配归[资源共享与互操作](../../sharing/shared-resources/design.md)（`D12-SHR`）；本路径只处理格式 `UNKNOWN` 的堆。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 认出跨适配器标准分配后按 L0、`WRITE_BACK`、只放缓冲打开 | 后备是应用的系统内存；运行时给出的描述按来源而定：写回缓存与匿名文件映射来源为 `WRITE_BACK`，写合并来源为 `WRITE_COMBINE`；内存池都是 L0，类型都是 `CUSTOM`（`Type=4`）；跨适配器堆只放缓冲 | 把这类分配交给普通共享堆的打开判定（会按纹理或资源的规则拒绝） | 开发板实测；[参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\shared-heaps.md:54] |
| 判定直接调内核驱动的同一份 `RkgStdIsCrossAdapterHeap` | 用户态与内核必须对同一组私有数据得出相同结论，否则打开与建分配分道 | 用户态另写一份判定（两份规则会漂移） | 开发板实测；`driver/stdalloc.h` |
| 内核驱动不报 `ExistingSysMem` | 内核驱动的入参里没有已有内存的地址；实测三种来源的内容双向一致 | 报 `ExistingSysMem` 让 VidMm 换后备（没有地址可报，且实测无需） | 开发板实测；[SDK: shared/d3dukmdt.h:426] |
| 打开的堆由运行时驻留 | 堆由运行时建立并交给驱动，驱动无法获得应用的驻留时机；kmod 再取一次引用会让应用的一次逐出减不到 0 | kmod 第一次映射时驻留（引用多一份） | [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\residency-overview.md:19-23]；[驻留的设计](../residency/design.md) |
| 打开的堆只放缓冲 | 跨适配器堆的判定按格式 `UNKNOWN` 受理，纹理有格式，经过另一条路径 | 在本路径放开纹理（纹理的布局与提交归纹理模块） | 开发板实测；[资源共享与互操作](../../sharing/shared-resources/design.md) |
