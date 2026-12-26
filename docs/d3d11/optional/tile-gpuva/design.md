# 平铺资源的 GPU 地址更新 › 设计

本文写平铺资源的页表更新：一次调用里操作的形状、两路内核入口、128 项的分块、监视栅栏的次序，以及回调不可用时的退路。映射表与块到地址段的换算分别在[平铺映射与拷贝](../tile-mapping/README.md)（`D11-OPT-TMAP`）与[平铺块布局](../tiled-objects/README.md)（`D11-OPT-TILE`），本文从"已经知道每个块要映到哪一段地址"开始。

## 要解决的问题

平铺资源的一个 64 KiB 块在 Mali 的布局里是若干段不连续的 GPU 地址（U 形交错的逐行地址，见 `docs/external/mali-g610/paging.md` 与 `TileLayout.h` 的块到地址段换算）。`UpdateTileMappings` 改变块与平铺池分配的对应关系之后，这些地址的页表项要跟着改。改页表不能打断正在使用旧映射的绘制，也不能让下一次绘制看到只改了一半的映射。

D3D 运行时提供的入口是一次提交一批操作：同一次调用里的操作按提交次序执行，可以互相覆盖；目的地址都必须属于同一段预留，COPY 的源地址属于另一段预留。驱动把一批操作交给内核，由视频内存管理器排到渲染上下文之后执行。

## 操作

一次更新的操作是下面四种之一，字段照 WDK 的 `D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION` [SDK: shared/d3dukmdt.h:1550-1586]：

| 操作 | 字段 | 含义 |
|---|---|---|
| `MAP` | 目的地址、长度、分配句柄、分配内偏移、分配范围长度 | 把一段地址映到分配的一段，读写保护 |
| `MAP_PROTECT` | 同 `MAP`，另加保护位与驱动保护值 | 映射并指定保护 |
| `UNMAP` | 目的地址、长度、保护位 | 放回零态或 NoAccess 态 |
| `COPY` | 源地址、长度、目的地址 | 把源地址的页表项拷到目的地址 |

约束 [SDK: shared/d3dukmdt.h:1550-1586]、[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dddi_updategpuvirtualaddress_operation]：

- 地址与长度按字节，4 KiB 对齐。
- `AllocationSizeInBytes` 为 0 时按 `SizeInBytes`；小于 `SizeInBytes` 时重复映射，`SizeInBytes` 必须是它的整数倍。开发板实测的重复映射是 64 KiB 的分配范围映到 512 KiB 的地址，CS 对第 5 个 64 KiB 的写落回同一块分配。
- `COPY` 的源地址与目的地址都必须是预留态，两段可以相交。
- 同一次调用的目的地址属于同一段预留；`COPY` 的源地址属于另一段预留。这是系统对 `pfnUpdateGpuVirtualAddressCb` 的要求 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb]。

## 两路内核入口

用户态驱动没有内核句柄，传输层按后端给出三条实现（`pan_wddm_xport.h` 的 `update_gpu_virtual_address`）：

| 路径 | 入口 | 上下文 | 结构 |
|---|---|---|---|
| 回调 | `pfnUpdateGpuVirtualAddressCb` | 32 位组 id 换成运行时上下文 HANDLE | `D3DDDICB_UPDATEGPUVIRTUALADDRESS` [SDK: um/d3dumddi.h:3956-3974] |
| KMT | `D3DKMTUpdateGpuVirtualAddress` | 本模块打开的上下文句柄（32 位） | `D3DKMT_UPDATEGPUVIRTUALADDRESS` [SDK: shared/d3dkmthk.h:5153-5172] |
| dxcore（Linux 来宾） | `libdxcore.so` 的 `D3DKMTUpdateGpuVirtualAddress`（可选导出） | 同 KMT | 同 KMT，来宾档的结构在 `pan_wddm_abi_alloc.h` |

回调传输的 `hContext` 是运行时上下文句柄，指针宽；传进传输层的是前端的 32 位组 id，经 `pan_wddm_xport_d3dddi.c` 的组句柄映射换回运行时的 HANDLE。KMT 传输的上下文句柄是 `D3DKMT_HANDLE`，直接截断写入。两条路的结构都从同一份中立操作逐字段转换（`pan_wddm_update_va_op_to_ddi`），`hDevice` 只有 KMT 侧用。

## 分块与栅栏次序

内核一次接受的操作数有上限；排队的页表更新超过 128 项时，调用线程被阻塞 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb]。本驱动按 128 项一块，每块一次调用：

1. 调用方把待执行的批次提交到渲染上下文，并在该上下文把监视栅栏信号到 N。页表更新排在 N 之后执行。
2. 第 1 块用 `FenceValue = N` 提交；分页上下文完成后把栅栏信号到 N+1。
3. 第 2 块之前等 N+1，再用 `FenceValue = N+1` 提交；完成后信号到 N+2。后续块同理。
4. 最后一块完成后等它的 N+块数，返回已经处理到的栅栏点。下一批的 `FenceValue` 取这个点；若在下一批之前又提交了新的渲染批次，新批次的信号值取该点加一。

`Flags.DoNotWait` 为 1 时不等待栅栏：各块直接按 N、N+1、N+2 排队，分页上下文按队列次序完成。调用方返回的完成点是排到最后的块，但它没有等这些块执行完。

一块里的操作按数组次序执行，可以互相覆盖；分块只在 128 项处切开，不改变块内的次序。

`UpdateTileMappings` 的 `Flags` 带 `NO_OVERWRITE`（0x1）时不提交待执行批次：调用方承诺本次覆盖的块没有被它们使用。不带时先提交，页表更新排在它们之后。两种情况都在返回前等完成点。完成后本上下文的提交点取这个完成点，下一批的信号值从它加一，否则下一批的信号落在已经到达的点上，等它就看不到本批完成。

## 前端接法

`pfnUpdateTileMappings` 与 `pfnCopyTileMappings` 的实现分三段，每段只做一件事：

1. `TileMapping.h` 的 `UpdateTileMappings`（或 `CopyTileMappings`）把区域与范围解析成块级结果，写进每个资源一张的映射表。每条结果是资源块号与它的新映射（NULL，或平铺池某次分配的第几块）。
2. `Tiled.cpp` 的 `TiledApplyMappingChange` 逐块比较调用前后两张表，对不同的块调 `TileMapping.h` 的 `ResourceTileAddressSegments` 把资源块号换成它在 GPU 地址上的段（见下一节"块到地址段"），再调整池分配的引用计数（见 [平铺映射与拷贝](../tile-mapping/design.md) 的"映射变化的应用"）。
3. `pan_context.c` 的 `panfrost_wddm_tile_update_va` 把段换成 `pan_kmod_va_update_op`，按上面的次序调 `pan_kmod_vm_update_va`。映射到池块时用池分配的句柄与块内偏移；NULL 时用占位分配。

源与目的可以重叠，换池时目的表先清空。

## 块到地址段

一个标准块在 U 形交错布局里是若干段：块覆盖的每个微块行是一段连续地址，段长 = 微块字节数 × 块的微块列数；4 个采样时每个采样平面各有一份同样的行分段。打包部分的块是从第一个打包 mip 起连续的一段 64 KiB。每段在池块里的偏移按段长累加，与 PanVK 的稀疏绑定同一口径。

段的地址取 panfrost 实际排出的布局，前端不复写 panfrost 的布局公式。建表时 `TiledQueryImageLayout` 经 gallium 的 `resource_get_param` 取：

| 参数 | 取法 | 用途 |
|---|---|---|
| `PIPE_RESOURCE_PARAM_OFFSET` | 第 0 层，逐级 | 该级起点 |
| `PIPE_RESOURCE_PARAM_STRIDE` | 第 0 层，逐级 | 乘微块高（非压缩 16 行像素，BC 4 行块）得微块行距 |
| `PIPE_RESOURCE_PARAM_LAYER_STRIDE` | 一次 | 第 n 层的起点 = n × 层距 + 该级起点 |

gallium 的接口没有采样平面步长。panfrost 把多重采样排成以采样号为 z 的三维纹理 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_mod.c:551-559]，前端逐级取它的私有查询 `panfrost_resource_gpu_va_sample_stride`（`pan_resource_level_layout` 的 `surface_stride_B`），原样用，不按公式推；建立时核对相邻级不重叠。

预留段长由 `panfrost_resource_create_gpu_va` 按自己排出的布局定（布局字节数向上取整到 64 KiB），前端经 `panfrost_wddm_tile_reservation_size` 取。块号空间在建立之后定：`TiledResourceFinishCreate` 取实际布局，按 `PackedBytesFromImageLayout` 算打包块数，再在铺占位映射之前调 `CheckTiledImageLayout`，逐级核对实际布局与块号空间：

- 标准 mip 的起点在 64 KiB 边界上，微块行距是 4 KiB 的整数倍且放得下一行的块；
- 采样平面步长放得下该级的全部微块行，每一级的末尾不越过下一级的起点；
- 打包段从 64 KiB 边界起，整条链的末尾不超出打包块数 × 64 KiB；
- 多层资源的层距是 64 KiB 的整数倍且不小于一层；全部层不超出 panfrost 的预留段长。

任一条不成立时写一行 `CreateTiledResource #n: REJECT resource=… field=layout value=<判定号>: … mip <级号> field=<字段> value=<实际值> limit=<界限>`，资源按建立失败拒绝。`resource_get_param` 取不到这几个参数时同样拒绝，原因写参数名与级号。

一次更新里指向不同池分配的块按分配分组提交：`panfrost_wddm_tile_update_va` 一次只带一个池分配的资源句柄，分组后每块只出现一次，结果不变。NULL 映射单独一组，用占位分配。

前端在 `Tiled.cpp`，做 DDI 结构到中性结构的逐字段拷贝、生成页表操作、失败恢复与日志。页表更新失败时映射表恢复成调用前的样子（规格 5.9.5.4：失败时保持调用前的映射）。

## 拷贝与更新的次序

`pfnCopyTiles`、`pfnUpdateTiles` 不改映射表，只按当前映射拷贝数据 [规格 5.9.3.3]。它们经 CPU 做，与尚未完成的 GPU 工作的次序是：

- 不带 `NO_OVERWRITE` 时先调 `panfrost_wddm_tile_wait_idle`：提交待执行批次、等本上下文的栅栏、设备上各上下文记下的提交与分页队列，与销毁时的等待同一个函数（见"销毁时等空闲"）。等到点后 CPU 读写才看得到完整的旧内容。
- 带 `NO_OVERWRITE` 时不等待：应用承诺目的地址没有被尚未完成的 GPU 工作引用。
- 线性缓冲一侧用 `buffer_map`；平铺缓冲一侧直接映射平铺池的块（池块是线性布局）；平铺纹理一侧走暂存副本与 blit，`panfrost_ptr_map` 的读写等待由暂存路径负责。
- NULL 块读为 0、写丢弃，由映射表判定。

通用的数据搬运方法对平铺资源照常可用 [规格 5.9.3.3]：`CopyResource`、`CopySubresourceRegion` 与 `UpdateSubresource` 经驱动的 `resource_copy_region` 与映射入口，前端不把平铺资源记成 CPU 不可见、不另走分流。只有 GPU 地址的平铺纹理由驱动经暂存副本映射，平铺缓冲的映射与拷贝同样由驱动处理。建立时映射记录（`transfers`）在资源建成之后分配并检查，分配失败时放掉已建的资源（先等空闲再放预留段）并按 `E_OUTOFMEMORY` 写原因。
- 打包 mip 不能访问；区域里出现打包块时拒绝并写原因。

## NULL 与占位分配

Tier 1 下未映射块的读写未定义，但必须可访问、不产生页错误。NULL 映射落到每个渲染上下文一块 64 KiB 的占位分配（`panfrost_bo_create` 建的 `PAN_BO_INVISIBLE` 分配，第一次用到时建，上下文销毁时放）。

- 资源建立时用一次重复映射覆盖整个预留段：`SizeInBytes` 是整个段长，`AllocationSizeInBytes` 是 64 KiB。`kmtsmoke -UpdateVa` 的 `updva_repeat` 已在开发板上证明重复映射可用（开发板实测：64 KiB 的分配范围映到 512 KiB 的地址，CS 对第 5 个 64 KiB 的写落回同一分配，分配首字由 `0x77` 变为 `0x78`、状态字为 0，见 `testing.md` 第 3 节）；按重复映射做，不退回按 64 KiB 循环。
- 之后把某一块改成 NULL 时，按该块的地址段逐段映到占位块的对应偏移；段长之和是 64 KiB，偏移按段长累加。

## 销毁时等空闲

平铺资源销毁时，预留段要在所有用到它的 GPU 访问与页表更新都完成之后才放掉。`Resource.cpp` 的 `DestroyResource` 在放资源之前调 `panfrost_wddm_tile_wait_idle`，次序是：

1. 提交待执行批次（`pipe->flush`）。
2. 等本上下文的监视栅栏到当前提交点（`panfrost_wait_context_fence`）。
3. 逐个上下文等设备的平铺资源访问记录（`pan_bo_wddm.c` 的 `panfrost_device_wait_gpu_va_idle`）。平铺资源与平铺池的分配不在批次的 BO 表里，有平铺资源活着时，设备上每个上下文的每次成功提交都按写记进 `panfrost_device` 的 `gpu_va_sync`（与 BO 的访问记录同一种记法，每个上下文一项、记最后一点；`pan_csf_wddm.c` 的 `csf_attach_sync_points`）。每个上下文的提交栅栏到点即它此前的提交全部完成，这一步覆盖设备上其它上下文的提交。不用 VM 时间线：它被同 VM 的各上下文共用，读数随先完成的组前进，到点不代表别的上下文的前序提交已经完成。等待不设超时，失败只在设备丢失或栅栏读数饱和（TDR 之后）时发生，这时返回 `-EIO` 并写一行原因（`tiled resources: waiting for the submissions ... the caller frees the storage anyway`）。GPU 上已没有在跑的工作，销毁资源与放池段的调用方照常放掉存储（`Tiled.cpp` 的 `TiledPoolWaitBeforeFree` 与平铺资源销毁一段各写一行原因），拷贝平铺数据的 `CopyTiles`、`UpdateTiles` 回 `E_OUTOFMEMORY`。
4. 等分页队列的待同步点（`pan_wddm_kmod_vm_paging_point` 取点，`pan_wddm_fence_wait_from_cpu` 等）。没有待同步点时不等。

四步都用已有的栅栏与分页队列原语，不新增内核入口。等到点后 `Resource.cpp` 才 unref 资源：kmod 先销毁身份分配，再按预留起点整段 `Free`，段里漏下的映射一起放掉。`panfrost_bo_wait` 对身份分配是空操作（它没有挂过读写点），真正的等待在这一步。

## 屏障

`pfnTiledResourceBarrier` 只做两件事：提交待执行批次，再加一次内存屏障（`pipe->memory_barrier` 的 `PIPE_BARRIER_ALL`，panfrost 的实现是提交全部批次）。不做逐块跟踪：应用在同一个平铺池的内存经不同子资源或不同平铺资源读写时调用它，驱动不需要知道具体是哪几块 [规格 5.9.3.5]。屏障前后的句柄（资源、视图或 NULL）不影响驱动的动作；两次都是读时应用不必调用。

## 让出与收回

平铺池在应用让出显存时按全部分配处理：池状态里的每块分配都走资源级让出入口，优先级原样传到 VidMm；收回时逐块分配收回，任一块报内容已丢弃就把池的这一项写成已丢弃。池状态尚未建立（建好但从未映射、也从未调整过）时按建池时的那块分配处理。

平铺资源本身不让出：它的身份分配只承载 GPU 地址，没有可让出的内容；让出请求收下，但不把它当普通 BO 交给资源级入口。收回时平铺资源这一项写"内容完好"。

## 按段组

一段预留只属一个平铺资源的身份分配，一段不跨资源（见 `pan_wddm_kmod_bo_alloc_gpu_va` 的声明注）。一次调用里所有目的地址都落在同一个 `segment` 里；`COPY` 的源地址落在 `copy_source` 里。调用方按资源分组，每次只传一个资源的操作；入口逐项核对目的地址、源地址与段，落在段外就拒绝并写出操作下标、字段与取值。这样一次系统调用不会把两个资源的页表项混在一起，失败时也只需重放一个资源的操作。

## 回调不可用时的退路

页表更新的回调在运行时接口档较低时可能为空，运行时的回调也可能返回失败。两种情况都不静默失败：

- 传输层没有 `update_gpu_virtual_address` 入口（回调为空）时写一行原因，然后走立即映射；Linux 来宾的 dxcore 传输在 `libdxcore.so` 缺这个导出时回 `STATUS_NOT_SUPPORTED`，按调用失败走立即映射。
- 回调返回失败时，写一行原因（段、操作数组、块内操作数、首操作下标、`FenceValue` 与状态码），已成功的前几块不回滚，从失败的那一块起走立即映射。

立即映射的做法：

1. 先等渲染上下文把监视栅栏信号到最后一个已完成的点。这表示用到旧映射的绘制已经结束。
2. 按 `MAP` / `MAP_PROTECT` 调 `MapGpuVirtualAddress`，按 `UNMAP` 调 NoAccess 的同一入口；重复块按 `AllocationSizeInBytes` 逐块映射。首次映射的分配做 `MakeResident`。
3. 每个操作（含它的全部重复块）映射完后等一次分页队列的栅栏，取这一批映射回的最大分页点；下一次用到这段地址之前映射已经生效。

退路的代价是每次更新停一次 GPU，比回调路慢；`COPY` 在立即路径上没有源地址的映射表可拷，写一行原因后拒绝。`DoNotWait` 时退路无法保证 GPU 空闲，写一行原因后拒绝，不做立即映射。

开发板实测：`kmtsmoke -UpdateVa` 的六项（单块映射、八段行映射、重复映射、解除后重映射、段间拷贝、栅栏次序）在 KMT 路全部通过；预留区里按立即地址映射与 NoAccess 解除也已在开发板上验证（`docs/umd-common/kmod-win/device-memory/README.md` 的预留一节）。回调路尚未在开发板上运行。

## 内核驱动不改

本驱动的分页模式是 `DXGK_PAGETABLEUPDATE_CPU_VIRTUAL`。这种模式下 VidMm 不用 `CopyPageTableEntries`，推迟的更新用 `UpdatePageTable`，要求是 `UpdatePageTable` 能立即执行；本驱动的 `UpdatePageTable` 立即写 PTE，`PagingCompanionNodeId` 填 0。因此页表更新不需要改内核驱动，做法与依据见 `docs/kmd/memory/page-tables/design.md` 的 `KMD-MEM-PT-EMIT` 一节 [参考: driver/qai.c:729]、[参考: driver/ddi.c:592]。
