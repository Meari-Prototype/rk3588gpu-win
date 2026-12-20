# CPU 映射与缓存属性的参考

上级：[CPU 映射与缓存属性](README.md)。映射计数与写合并的取舍见 [design.md](design.md)。

## DDI 入口

两个入口在 `src/panfrost/d3d12/d3d12_memory_area.c` 里装进 `D3D12DDI_DEVICE_FUNCS_CORE_0109` 的 memory 一区，实现在 `d3d12_heap.c` [SDK: um/d3d12umddi.h:1820]、[SDK: um/d3d12umddi.h:13525-13526]。

| 表项 | 行为 |
|---|---|
| `pfnMapHeap` | 映射整个堆，在 `ppData` 交回 CPU 指针。重复映射交回第一次的指针并加计数；`NOT_AVAILABLE` 的堆回 `E_INVALIDARG`；后端失败回它的 HRESULT |
| `pfnUnmapHeap` | 映射计数减一；计数归 0 时调后端解除映射并清掉指针。没有映射过时写一行原因，不动作 |

## 映射状态

堆对象里的映射状态对外不透明，只有两个入口读写：

| 字段 | 含义 |
|---|---|
| 映射计数 | 已经映射、还没有解除的次数；0 表示未映射 |
| CPU 指针 | 第一次映射时后端交回的地址；未映射时为 `NULL` |

堆销毁时状态随对象一起清零。本模块不提供查询函数：应用从 `ppData` 获得指针，运行时不查询驱动的映射计数。

## 返回码

| 入口 | 结果 | 条件 |
|---|---|---|
| `pfnMapHeap` | `S_OK` | 映射成功，或重复映射 |
| `pfnMapHeap` | `E_INVALIDARG`（0x80070057） | 设备、私有内存或输出指针为空；堆没有建出；堆的 `CPUPageProperty` 为 `NOT_AVAILABLE` |
| `pfnMapHeap` | 后端或核心层的 HRESULT | 后端映射失败 |
| `pfnMapHeap` | `E_FAIL`（0x80004005） | 本构建没有映射后端；后端回 `S_OK` 但指针为空 |
| `pfnUnmapHeap` | 无返回值 | 计数减一；未映射时只写原因 |

## 日志行

每个拒绝写出对象、字段与取值；同一调用点的同一原因只写第一次，之后只计数（`D3D12_LOG_ONCE` 的口径见[日志](../../loading/logging/README.md)）。

| 触发 | 日志行的关键内容 |
|---|---|
| 设备为空 | `pfnMapHeap: invalid argument: hDevice is NULL, return E_INVALIDARG (0x80070057)` |
| 私有内存为空 | `pfnMapHeap: invalid argument: hHeap.pDrvPrivate is NULL, return E_INVALIDARG (0x80070057)` |
| 输出指针为空 | `pfnMapHeap: invalid argument: ppData is NULL, return E_INVALIDARG (0x80070057)` |
| 堆没有建出 | `pfnMapHeap: heap <对象> hAllocation=0 has not been created, return E_INVALIDARG (0x80070057)` |
| CPU 不可见 | `pfnMapHeap: heap <对象> hAllocation=0x… CPUPageProperty=0 (D3D12DDI_CPU_PAGE_PROPERTY_NOT_AVAILABLE), the heap is not CPU visible, return E_INVALIDARG (0x80070057)` |
| 没有映射后端 | `pfnMapHeap: this build has no memory map backend, heap <对象> hAllocation=0x… is not mapped, return E_FAIL (0x80004005)` |
| 映射失败 | `pfnMapHeap: mapping heap <对象> hAllocation=0x… failed (HRESULT 0x…), return 0x…` |
| 指针为空 | `pfnMapHeap: the memory map backend returned S_OK but the CPU pointer is NULL (heap <对象> hAllocation=0x…), return E_FAIL (0x80004005)` |
| `WRITE_BACK` 第一次映射 | `pfnMapHeap: heap <对象> hAllocation=0x… CPUPageProperty=2 (D3D12DDI_CPU_PAGE_PROPERTY_WRITE_BACK) is mapped write-combined: CPU writes are correct and CPU reads are slow, the kernel driver has no cached mapping` |
| 解除映射的空参数 | `pfnUnmapHeap: invalid argument: hDevice is NULL, the heap is not unmapped`；私有内存为空时同一句式 |
| 堆没有建出 | `pfnUnmapHeap: heap <对象> hAllocation=0 has not been created, nothing is unmapped` |
| 未映射 | `pfnUnmapHeap: heap <对象> hAllocation=0x… is not mapped (map count 0), nothing is unmapped` |
| 没有解除映射后端 | `pfnUnmapHeap: this build has no memory unmap backend, heap <对象> hAllocation=0x… keeps the CPU pointer, no cached mapping is released` |
| 解除映射失败 | `pfnUnmapHeap: unmapping heap <对象> hAllocation=0x… failed (HRESULT 0x…)` |

## 接受的取值

| 项 | 取值 |
|---|---|
| `CPUPageProperty`（能映射） | 1（`WRITE_COMBINE`）、2（`WRITE_BACK`） |
| `CPUPageProperty`（拒绝） | 0（`NOT_AVAILABLE`） |
| `ppData` | 非空，交回后端映射出的 CPU 指针 |
| 映射次数 | 同一个堆可以多次映射，每次对应一次解除映射 |

本模块没有开关，也不读环境变量。
