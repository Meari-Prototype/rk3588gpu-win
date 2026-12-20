# 从已有内存建堆的参考

上级：[从已有内存建堆](README.md)。调用次序、来源与结论见 [design.md](design.md)。

## DDI 入口

两个入口在 `src/panfrost/d3d12/d3d12_memory_area.c` 里装进设备核心表的 memory 一区，打开逻辑在 `d3d12_shared.c` 与 `d3d12_heap.c` [SDK: um/d3d12umddi.h:3157-3158]。

| 表项 | 签名要点 | 行为 |
|---|---|---|
| `pfnCalcPrivateOpenedHeapAndResourceSizes` | 收 `D3D12DDIARG_OPENHEAP_0003`，回堆与资源的私有内存大小 | 堆部分回堆对象的大小，资源部分回资源对象的大小；资源级私有数据由运行时另送 |
| `pfnOpenHeapAndResource` | 收 `D3D12DDIARG_OPENHEAP_0003`、堆句柄、运行时堆资源句柄、资源句柄 | 认出跨适配器标准分配后按计划打开；没有资源描述时只打开堆；拒绝一律返回 `E_OUTOFMEMORY` |

`D3D12DDIARG_OPENHEAP_0003` 的字段是 `NumAllocations`、`pOpenAllocationInfo`、`hKMResource`、`pPrivateDriverData`、`PrivateDriverDataSize` 与 `InitialResourceState` [SDK: um/d3d12umddi.h:494-502]。

## 打开入参

开发板实测（运行时打开一个 131072 字节的已有内存堆）：

| 字段 | 取值 |
|---|---|
| `NumAllocations` | 1 |
| `pOpenAllocationInfo[0].hAllocation` | 内核分配句柄，开发板实测如 `0x800010c0` |
| `pOpenAllocationInfo[0].PrivateDriverDataSize` | 88 |
| `pOpenAllocationInfo[0].pPrivateDriverData` | 内核驱动写的 `RKG_STD_ALLOC_PRIV` |
| `PrivateDriverDataSize`（资源级） | 0 |
| `hKMResource` | 内核资源句柄，随每次打开不同 |
| 受保护资源会话 | 空 |

## 分配私有数据

第一项分配私有数据是 88 字节的 `RKG_STD_ALLOC_PRIV`（结构定义在 `driver/stdalloc.h`），用户态驱动包含同一份头文件。判定按下面的次序：

| 项 | 接受的取值 |
|---|---|
| 长度 | 恰好 88 |
| 前 48 字节 | 合格的 `RKG_ALLOC_PRIV2`，`StdMagic` 为 `'RKGS'` |
| 类型 | 4（GDI 表面） |
| 子类型 | 7 或 8（跨适配器） |
| 格式 | 0（`UNKNOWN`） |
| 高 | 1 |
| 宽 | 非 0 的 4 KiB 整数倍；`Pitch` 与 `RKG_ALLOC_PRIV2.Size` 都等于宽 |
| 分配私有标志 | 不带 `NO_CPU_VISIBLE` 与 `SCANOUT` |

任一项不满足时返回 `E_OUTOFMEMORY`。判定直接调内核驱动的 `RkgStdIsCrossAdapter` 与 `RkgStdIsCrossAdapterHeap`，用户态与内核对同一份私有数据得出相同结论。

## 打开计划

用户态驱动打开时填的堆描述（不是应用从 `GetDesc` 看到的描述）：

| 项 | 取值 | 理由 |
|---|---|---|
| 大小 | `RKG_ALLOC_PRIV2.Size` | 分配的真实字节数 |
| 对齐 | 65536 | D3D12 的缺省放置对齐 |
| 内存池 | `D3D12DDI_MEMORY_POOL_L0` | 后备是应用的系统内存 |
| CPU 页属性 | `D3D12DDI_CPU_PAGE_PROPERTY_WRITE_BACK` | 已有内存可由 CPU 访问；映射入口按写合并映射 |
| 堆标志 | `D3D12DDI_HEAP_FLAG_BUFFERS` | 跨适配器堆只放缓冲 |
| 资源 | 宽 = 堆大小的缓冲，行主序，带 `CROSS_ADAPTER` | 运行时给了资源级私有内存时在偏移 0 建它 |

## 应用看到的堆描述

`ID3D12Heap::GetDesc` 的取值由运行时给出，开发板实测（WARP 同值）：

| 来源 | `Type` | `CPUPageProperty` | `MemoryPoolPreference` | `Flags` | `SizeInBytes` |
|---|---|---|---|---|---|
| `VirtualAlloc`，`PAGE_READWRITE` | 4 | 3 | 1 | `0x421` | 131072 |
| `VirtualAlloc`，`PAGE_READWRITE \| PAGE_WRITECOMBINE` | 4 | 2 | 1 | `0x421` | 131072 |
| 匿名文件映射 | 4 | 3 | 1 | `0x421` | 131072 |

`0x421` 是 `SHARED | SHARED_CROSS_ADAPTER | ALLOW_SHADER_ATOMICS`。

## 返回码

| 入口 | 结果 | 条件 |
|---|---|---|
| `pfnCalcPrivateOpenedHeapAndResourceSizes` | 两个大小 | 描述非空；描述为空的部分回 0 |
| `pfnOpenHeapAndResource` | `S_OK` | 打开成功 |
| `pfnOpenHeapAndResource` | `E_OUTOFMEMORY`（0x8007000e） | 私有数据不合格、堆描述不合格、受保护会话非空、私有内存为空、打开的资源没有描述、打开失败。打开的入口只允许这个错误码，其它错误码会让运行时移除设备 [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\handling-errors.md:15-17] |
| `pfnMapHeap`（打开的堆） | `S_OK` | 映射成功 |
| `pfnMapHeap`（打开的堆） | 后端或核心层的 HRESULT | 映射失败；按堆的 CPU 页属性核对，规则见[CPU 映射与缓存属性](../cpu-access/reference.md) |

## 日志行

| 触发 | 关键内容 |
|---|---|
| 打开前求大小 | `pfnCalcPrivateOpenedHeapAndResourceSizes: args: open heap desc <地址>; NumAllocations=<n>; hKMResource=0x…; resource private data <valid\|NULL> size=<n>; allocation private data size=<n>; protected session <valid\|NULL>` |
| 打开成功（第一次） | `pfnOpenHeapAndResource: opened: hAllocation=0x… hKMResource=0x… source=<来源> heap(ByteSize=… Flags=0x… MemoryPool=… CPUPageProperty=… GPU address=0x…) resource=<buffer\|texture\|none>(…) InitialResourceState=<n>` |
| 覆盖整个堆的缓冲建成 | `pfnOpenHeapAndResource: heap <地址> VkBuffer <地址> covers the whole heap: size=…, GPU address=0x…` |
| 打开成功（详细） | `pfnOpenHeapAndResource: heap <地址> opened: size=…, MemoryPool=…, CPUPageProperty=…, Flags=0x…, hAllocation=0x…, GPU address=0x…, the borrowed allocation is not released by this process` |
| 拒绝 | `pfnOpenHeapAndResource: opened heap rejected: hAllocation=0x… hKMResource=0x…: <字段>=<取值> (<原因>), NumAllocations=… PrivateDriverDataSize=…, allocation PrivateDriverDataSize=… magic=0x…, return E_OUTOFMEMORY (0x8007000e)` |

拒绝行写出对象（两个句柄）、字段、取值与原因；同一原因只写第一次。

## 探针的行

`d3d12probe -mem` 的三个子测试各一行（`mem_existing_wb`、`mem_existing_wc`、`mem_existing_map`）：

| 字段 | 含义 |
|---|---|
| `bytes` | 内存块的大小，131072 |
| `open_hr` | 打开 API 的返回值 |
| `desc_type`、`desc_cpu`、`desc_pool`、`desc_flags`、`desc_size` | `GetDesc` 的五个字段 |
| `place0_hr`、`place1_hr` | 偏移 0 与 65536 的放置缓冲的返回值 |
| `place_noxa_hr` | 不带 `ALLOW_CROSS_ADAPTER` 的放置缓冲的返回值，只记录 |
| `gpu_read_fnv0`、`gpu_read_fnv1` | GPU 读到的两段内容的 FNV-1a |
| `gpu_write_fnv0`、`gpu_write_fnv1` | GPU 写入之后应用地址上的两段内容的 FNV-1a |
| `gpu_read_mismatch`、`gpu_write_mismatch`、`first_bad` | 不一致字节数与第一处偏移 |
| `map_hr`、`map_same`、`map_fnv` | 映射返回值、映射指针是否等于应用的地址、映射读到的 FNV-1a |
| `judged` | 1 表示这一行参与判定；写合并来源打开失败时为 0，只记录 |

开发板实测（11_0）：三行的 `open_hr=0x00000000`、`place0_hr=0`、`place1_hr=0`、`place_noxa_hr=0x80070057`、两个 `mismatch=0`；`map_same` 在两种 `VirtualAlloc` 来源为 1，在文件映射来源为 0。

本模块没有开关，也不读环境变量。
