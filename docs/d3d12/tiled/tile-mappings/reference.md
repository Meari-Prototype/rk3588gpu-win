# 块映射的参考

上级：[块映射](README.md)。解析、差分、队列次序与堆的生命周期见 [design.md](design.md)。

## 入口与函数

| 函数 | 文件 | 说明 |
|---|---|---|
| `d3d12_queue_update_tile_mappings` | `d3d12_queue_area.c` | 命令队列表下标 3（`PFND3D12DDI_UPDATETILEMAPPINGS`，`APIENTRY`）：写入参行，再调 `d3d12_tile_map_update` |
| `d3d12_queue_copy_tile_mappings` | `d3d12_queue_area.c` | 命令队列表下标 4（`PFND3D12DDI_COPYTILEMAPPINGS`，`APIENTRY`）：写入参行，再调 `d3d12_tile_map_copy` |
| `d3d12_tile_map_update` | `d3d12_tile_map.c` | 区域与范围解析、堆的核对、目标表，交给 `d3d12_tile_map_apply` |
| `d3d12_tile_map_copy` | `d3d12_tile_map.c` | 源与目的各自展开区域、拷出源映射、核堆的类别，交给 `d3d12_tile_map_apply` |
| `d3d12_tile_map_apply` | `d3d12_tile_map.c` | 打包段整体检查、差分、在本队列提交锁内交出、写表与反向计数、记驻留表待写并在本队列上写入、失败恢复。返回 `S_OK`、`E_INVALIDARG` 或后端的返回码 |
| `d3d12_tile_map_heap_destroy` | `d3d12_tile_map.c` | 拆堆时把映射表里指向该堆的块改成 NULL，当场绑回零页或挂回待做链表；不返回值，调用方随后仍放内存 |
| `d3d12_heap_tiles_add`、`d3d12_heap_tiles_remove` | `d3d12_heap.c` | 反向计数的加减；调用方持 `reserved_lock`，函数内取堆的 `tile_lock`。减时表里没有该资源则不减，块数不够减则按实际减，两种不一致各写一行原因 |
| `d3d12_heap_tile_refs_take` | `d3d12_heap.c` | 拆堆时取下反向记录，计数清 0 |
| `d3d12_heap_mapped_tiles` | `d3d12_heap.c` | 原子读被映射的块数 |

驻留表的记录与写入（`d3d12_reserved_residency_mark_locked`、`d3d12_reserved_residency_flush`）由保留资源模块提供，见[保留资源的参考](../reserved/reference.md)。

块级解析的纯函数在 `d3d12_tile_rules.h`：`d3d12_tile_plan_update`、`d3d12_tile_resolve_region`、`d3d12_tile_validate_region`、`d3d12_tile_expand_region`、`d3d12_tile_range_flag_valid`、`d3d12_tile_mapping_flags_valid`、`d3d12_tile_check_packed`。

## 结构

### struct d3d12_tile_update

`d3d12_tile_plan_update` 的输出，每块至多一项（`SKIP` 不产生）：

| 字段 | 内容 |
|---|---|
| `resource_tile` | 资源块号 |
| `heap_tile` | 堆内块号（`mapped` 为假时为 0） |
| `mapped` | 真：映到 `heap_tile`；假：映为 NULL |

### struct d3d12_heap_tile_ref

堆的反向记录一项：`resource`（保留资源）与 `tiles`（它映到本堆的块数），经 `next` 成链。

## 标志

| 枚举 | 取值 | 本模块的处理 |
|---|---|---|
| `D3D12DDI_TILE_RANGE_FLAG_NONE` | 0 | 映到连续的堆块 |
| `D3D12DDI_TILE_RANGE_FLAG_NULL` | 0x1 | 映为 NULL |
| `D3D12DDI_TILE_RANGE_FLAG_SKIP` | 0x2 | 保持调用前的映射 |
| `D3D12DDI_TILE_RANGE_FLAG_REUSE_SINGLE_TILE` | 0x4 | 映到同一块 |
| `D3D12DDI_TILE_MAPPING_FLAG_NO_HAZARD` | 0x1 | 收下，不改变队列次序 |

枚举与结构的定义见 [SDK: um/d3d12umddi.h:613-670]；两个队列入口的原型见 [SDK: um/d3d12umddi.h:1852-1873]。

## 日志行

| 场合 | 行（开头部分） |
|---|---|
| 入参（第一次关键行，之后详细行） | `pfnUpdateTileMappings: args: queue=… resource=… regions=… coords=… sizes=… heap=… ranges=… flags_arr=… offsets=… counts=… flags=0x…`，其后 `region[i]: coord=… size=…` 与 `range[i]: flag=… offset=… count=…` 各行 |
| 入参 | `pfnCopyTileMappings: args: queue=… dst=… dst_coord=… src=… src_coord=… size=… flags=0x…` |
| 成功（第一次） | `<入口>: queue …, resource …: <n> tile(s) rebound (<i> image region(s), <o> opaque range(s)) after point …, done at point …` |
| 队列不对 | `<入口>: rejected: hCommandQueue … is not a created queue, nothing changed` |
| 设备已移除 | `<入口>: queue …: device … is removed, the mapping change of resource … is dropped` |
| 不是保留资源 | `… rejected: hResource … is <NULL\|not a reserved resource>, only reserved resources have tile mappings, nothing changed` |
| 标志 | `… rejected: Flags=0x… (contains unknown tile mapping flag bits), nothing changed` |
| 解析失败 | `… rejected at <region\|range\|call> <下标>: <字段>=<值> (<原因>); NumTiledResourceRegions=… NumRanges=…, resource has … tiles, nothing changed` |
| 堆缺失 | `… rejected: hHeap … is <NULL\|not a created heap\|a created heap without a memory object> while tile … is mapped to heap tile …, nothing changed` |
| 堆的类别 | `… (ResourceType=… Flags=…): rejected: heap … <字段>=… <原因>, nothing changed` |
| 堆块越界 | `… rejected: tile … is mapped to heap tile …, heap … has … tiles (… bytes), nothing changed` |
| 打包段 | `… mapping change rejected: <字段>=… (<原因>; … packed tiles per slice, … slices), nothing changed` |
| 视频队列 | `… mapping change rejected: the queue has a video context group, its last point is a segment number and cannot order a page table update; …` |
| 页表更新失败 | `… page table update of <n> tile(s) (first tile … to heap … tile …) after point … failed at <阶段> (HRESULT …)<, the tiles were bound back\|, binding the tiles back failed>, the mapping table is unchanged, <reporting\|reported> … via pfnSetErrorCb; the part already queued completes at point … (0: nothing queued; a bind back is ordered after it)` |
| `CopyTileMappings` 指针为空 | `… rejected: <pDstRegionStartCoord\|pSrcRegionStartCoord\|pRegionSize> is NULL, the API requires the start coordinates and the region size, nothing changed` |
| `CopyTileMappings` 区域 | `… <src\|dst> resource …: rejected: <src\|dst> region <字段>=… (<原因>); coord=(…) size=(…), resource has … tiles, nothing changed` |
| 写驻留表失败 | `<入口>: queue …, resource …: the page table update succeeded but writing the residency table failed (HRESULT …), the table is written at the next queue entry, <reporting\|reported> … via pfnSetErrorCb` |
| 拆堆，全部当场绑回 | `pfnDestroyHeapAndResource: heap … destroyed while … tile(s) of … reserved resource(s) still map to it (…); rebound on queue …: the tiles of … resource(s) are bound to their zero pages after point …, done at point …, then the heap memory is released` |
| 拆堆，有资源挂回待做链表 | `… still map to it (…); <no 3D, compute or copy queue\|binding the tiles back on the borrowed queue failed>, rebinding … resource(s) by their mapping tables at the next queue entry; … resource(s) bound back on the borrowed queue, … resource(s) skipped because they are being destroyed; the heap memory is released now, its GPU virtual addresses are reclaimed by the system` |
| 拆堆，某个资源绑回出错 | `pfnDestroyHeapAndResource: reserved resource …: binding … tile(s) back to the zero page on queue … after point … failed (HRESULT …; the part already queued completes at point …, 0: nothing queued), the resource is rebound by its mapping table at the next queue entry instead` |
| 反向计数不一致 | `d3d12_heap_tiles_remove: heap …: reserved resource … unmaps … tile(s) but the heap has no record for it; nothing removed, …`、`… unmaps … tile(s) but the heap records … for it; … removed, …` |

`<阶段>` 取 `the pending zero-page bindings`、`the backend, which has no sparse bind or no queue`、`this batch` 之一。拒绝行的去重键带上原因：同一拒绝点的不同原因各写第一次；写驻留表失败按"置移除"与"不置移除"、反向计数按两种不一致分键。
