# 平铺资源的 GPU 地址更新 › 接口

本文件写页表更新的接口：中性结构、操作字段、传输层入口、检查与拒绝、栅栏与退路的返回值和日志。原理与次序见 [design.md](design.md)；工具与单测见 [testing.md](testing.md)。

## 用户态入口

```c
int
pan_kmod_vm_update_va(struct pan_kmod_vm *vm,
                      const struct pan_kmod_va_update *update,
                      uint64_t *out_done_fence);
```

定义在 `src/panfrost/lib/kmod/pan_kmod.h`，由 `pan_wddm_kmod.c` 的 `wddm_vm_update_va` 实现。返回 0 表示本批操作已按下面的次序处理完（`DoNotWait` 时只排队）。`*out_done_fence` 是已经处理到的栅栏点：下一批的 `FenceValue` 取这个点，若先提交新的渲染批次，则该批的信号值取 `out_done + 1`。返回 -1 表示拒绝或失败，原因由入口写一行。后端没有实现这个入口时（Linux 的 DRM 后端）返回 -1。

## 前端入口

`pfnUpdateTileMappings` 由 `src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp` 的 `TiledUpdateTileMappings` 实现。它把 DDI 结构逐字段拷进 `TileMapping.h` 的中性结构，调 `UpdateTileMappings` 写映射表，再对每条块级结果调 `ResourceTileAddressSegments` 取地址段，最后调下面这个入口：

```c
struct panfrost_tile_va_op {
   uint64_t va;            /* 绝对 GPU 地址 */
   uint64_t size;          /* 段长，4 KiB 对齐 */
   uint64_t alloc_size;    /* 0 = 与 size 相同；否则是重复映射的分配范围 */
   uint64_t alloc_offset;  /* 分配内偏移 */
   uint32_t mapped;        /* 0 = 占位分配 */
};

int panfrost_wddm_tile_update_va(struct pipe_context *pctx,
                                 struct pipe_resource *tiled_res,
                                 struct pipe_resource *pool_res,
                                 const struct panfrost_tile_va_op *ops,
                                 uint32_t op_count, bool no_overwrite,
                                 uint64_t *out_done);
```

定义在 `pan_context.h`，实现在 `pan_context.c`。`no_overwrite` 为真时不先提交待执行批次；返回 0 时 `*out_done` 是处理到的栅栏点，入口把它写回上下文的提交点。映射表在页表更新失败时恢复原状，前端经 `pfnSetErrorCb` 回 `E_OUTOFMEMORY` 并写对象、字段与取值。

NULL 映射用每个渲染上下文一块 64 KiB 的占位分配（`panfrost_bo_create` 的 `PAN_BO_INVISIBLE` 分配）。资源建立时 `TiledResourceFinishCreate` 用一次重复映射覆盖整个预留段：`size` 是段长、`alloc_size` 是 64 KiB、`alloc_offset` 是 0。

资源销毁时 `Resource.cpp` 调 `panfrost_wddm_tile_wait_idle`：提交、上下文栅栏、VM 时间线、分页队列依次到点后才放资源。

`pfnCopyTileMappings` 由 `Tiled.cpp` 的 `TiledCopyTileMappings` 实现：源与目的各重算一份布局，`TileMapping.h` 的 `CopyTileMappings` 写目的表，再按目的资源生成同一形状的页表操作。一次更新里指向不同池分配的块按分配分组，逐组调 `panfrost_wddm_tile_update_va`。

## 屏障与让出/收回

| 入口 | 实现 | 做法 |
|---|---|---|
| `pfnTiledResourceBarrier` | `Tiled.cpp` 的 `TiledResourceBarrier` | `PlanTileBarrier` 给出"先提交、再内存屏障"；提交用 `pipe->flush`，屏障用 `pipe->memory_barrier(PIPE_BARRIER_ALL)`。不做逐块跟踪。 |
| `pfnOfferResources` | `DxgiFns.cpp` 的 `_OfferResources` → `TiledPoolOffer` | 平铺池按全部分配让出；平铺资源本身跳过（身份分配只承载地址）。 |
| `pfnReclaimResources` | `DxgiFns.cpp` 的 `ReclaimResourcesCommon` → `TiledPoolReclaim` | 平铺池逐块分配收回，任一块丢弃就把池写成已丢弃；平铺资源写内容完好。 |

`TiledPoolAllocationCount` 只进日志。池的分配表与引用计数见 [平铺池与平铺资源](../tiled-objects/reference.md) 的"平铺池的分配表"。

## 操作结构

`struct pan_kmod_va_update_op` 是 WDK 结构的中立形状。地址与长度都按字节：

| 字段 | 对应的 DDI 字段 | 说明 |
|---|---|---|
| `type` | `OperationType` | `PAN_KMOD_VA_UPDATE_MAP`、`_UNMAP`、`_COPY`、`_MAP_PROTECT`，取值与 DDI 的枚举相同 |
| `va.start` | `Map.BaseAddress`、`MapProtect.BaseAddress`、`Unmap.BaseAddress`、`Copy.DestAddress` | 目的地址 |
| `va.size` | `SizeInBytes` | 长度 |
| `map.bo` | `hAllocation` | 映射到的分配；入口读它的 WDDM 分配句柄 |
| `map.offset` | `AllocationOffsetInBytes` | 分配内偏移 |
| `map.alloc_size` | `AllocationSizeInBytes` | 重复块的长度；0 表示与 `va.size` 相同 |
| `protect.write`、`.execute`、`.zero`、`.no_access` | `Protection` 的四个位 | `MAP_PROTECT` 与 `UNMAP` 用 |
| `protect.driver_protection` | `DriverProtection` | `MAP_PROTECT` 用；`MAP` 恒 0 |
| `copy.source` | `Copy.SourceAddress` | `COPY` 的源地址 |

`struct pan_kmod_va_update` 是一次调用：

| 字段 | 说明 |
|---|---|
| `ops`、`op_count` | 操作数组与条数；条数为 0 时不调内核，完成值原样返回 |
| `segment` | 目的地址所属的预留段；所有目的地址必须落在 `[start, start + size)` |
| `copy_source` | `COPY` 源地址所属的预留段；没有 `COPY` 时可以全 0 |
| `hcontext` | 渲染上下文句柄：回调传输是 32 位组 id，KMT 传输是 `D3DKMT` 上下文句柄 |
| `fence_handle` | 渲染上下文的监视栅栏对象 |
| `fence_value` | 渲染上下文已经信号到的值 N |
| `fence_cpu_va` | 栅栏值的 CPU 只读映射；可以为 NULL，此时等待进内核 |
| `do_not_wait` | 对应 `Flags.DoNotWait`：只排队，不等栅栏 |

## 检查与拒绝

入口逐项检查，第一处不合法即拒绝并写一行，对象是操作下标、类型、字段与取值：

| 检查 | 合法值 |
|---|---|
| `type` | 四个枚举之一；更大的值按表外取值拒绝 |
| `va.start`、`va.size` | 非 0、4 KiB 对齐、`start + size` 不回绕 |
| 目的地址 | 完全落在 `segment` 里 |
| `map.bo` | 非 NULL；`offset`、`alloc_size` 4 KiB 对齐 |
| `map.alloc_size` | 不大于 `va.size`；`va.size` 必须是它的整数倍 |
| 分配范围 | `offset + (alloc_size 或 va.size)` 不超出分配的 `size` |
| `copy.source` | 4 KiB 对齐、不回绕、完全落在 `copy_source` 里 |
| `hcontext`、`fence_handle` | 都为非 0；空批也要给出 |
| `FenceValue + 操作数` | 不回绕 64 位 |

`COPY` 在立即退路里还要再拒绝一次：源地址的映射不在操作数组里，立即路径没有可拷贝的页表项。

## 传输层入口

`struct pan_wddm_xport` 的表尾：

```c
NTSTATUS (*update_gpu_virtual_address)(
   void *ctx, const struct pan_wddm_update_va_args *args);
```

`pan_wddm_update_va_args` 的字段是 `hdevice`、`hcontext`、`ops`、`op_count`、`fence_handle`、`fence_value` 与 `do_not_wait`。`hdevice` 只有 KMT 侧用。两条实现：

| 传输 | 做法 |
|---|---|
| `pan_wddm_xport_kmt.c` | 把中立操作转成 `D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION`，填 `D3DKMT_UPDATEGPUVIRTUALADDRESS` 后调 `D3DKMTUpdateGpuVirtualAddress` |
| `pan_wddm_xport_dxcore.c` | 同 KMT 传输，调 `libdxcore.so` 的 `D3DKMTUpdateGpuVirtualAddress`；缺这个导出时回 `STATUS_NOT_SUPPORTED` 并写一次原因 |
| `pan_wddm_xport_d3dddi.c` | 把 32 位组 id 换成运行时上下文 HANDLE，填 `D3DDDICB_UPDATEGPUVIRTUALADDRESS` 后调 `pfnUpdateGpuVirtualAddressCb`；回调为空或组 id 未登记时拒绝 |

`pan_wddm_update_va_op_to_ddi` 是两个 Windows 传输共用的字段转换（实现在 `pan_wddm_kmod.c`）。D3D12 的传输 `pan_wddm_xport_d3d12.c` 不另写实现，表项把上下文换成回调传输的上下文后调回调传输的这一项。Linux 来宾的 `pan_wddm_xport_dxcore.c` 没有这个导出，表项为 NULL。

## 128 项与栅栏

`PAN_WDDM_UPDATE_VA_MAX_OPS` 是 128。入口按 128 项一块：

- 第 1 块用 `FenceValue = N`，完成时栅栏到 N+1；第 2 块之前等 N+1，用 N+1 提交；最后等 N+块数。
- 回调路与 KMT 路共用这一套次序；两条路的结构都由同一个转换函数生成。
- `out_done_fence` 是已经处理到的栅栏点；下一批的 `FenceValue` 取该点。若在下一批之前先提交了新的渲染批次，运行时把栅栏信号到 `out_done + 1`，下一批就用这个值。
- `do_not_wait` 为 1 时按 N、N+1、N+2 直接排队，全程不等待；返回的完成点是排到最后的块。
- 排队超过 128 项时系统会阻塞调用线程，分块把每次系统调用的操作数保持在 128 以内。

## 退路

传输层没有 `update_gpu_virtual_address` 入口，或更新调用返回非 0 时：

| 情况 | 做法 |
|---|---|
| 入口为空 | 写一行原因，等渲染栅栏 N，按立即映射重放全部操作 |
| 第 1 块失败 | 写一行原因，等渲染栅栏 N，重放全部操作 |
| 后面的块失败 | 已成功的块不回滚；等最后一个完成点，只重放失败块及其后的操作 |
| `do_not_wait` 时失败或入口为空 | 拒绝：立即路径要先等 GPU 空闲，`DoNotWait` 下不能保证 |
| 操作里有 `COPY` | 拒绝：立即路径无法获得源地址的映射表 |

立即映射用 `MapGpuVirtualAddress`：`MAP` / `MAP_PROTECT` 按目标保护映射，`UNMAP` 按 NoAccess 重新映射，重复块按 `AllocationSizeInBytes` 逐块映射；首次映射的分配做 `MakeResident`。每个操作（含它的全部重复块）映射完后等一次分页队列的栅栏，取这一批映射回的最大分页点。

## 日志

日志是程序输出，用英文。每条拒绝与失败写对象、字段与取值，同一原因只在第一次写全文，之后只计数：

| 日志 | 含义 |
|---|---|
| `page table update refused (object=operation index=... field=... value=...)` | 参数不合法，写出操作下标、字段与取值 |
| `transport has no page table update entry ...; falling back to immediate mappings` | 回调不可用，写出段、操作数与栅栏值 |
| `page table update failed (object=segment [...] field=Operations ... nt=...)` | 更新调用返回失败，写出段、操作数组、块内操作数、首操作下标与栅栏值 |
| `immediate GPU VA map in the page table update fallback failed ...` | 立即映射失败，写出分配句柄、地址、长度、偏移与返回码 |
| `page table update fallback cannot replay COPY ...` | 退路遇到 `COPY`，写出源地址、目的地址与长度 |
| `page table update refused (object=entry field=update_gpu_virtual_address value=NULL, Flags.DoNotWait=1)` | `DoNotWait` 下没有回调，无法走立即退路 |

## 代码位置

| 内容 | 位置 |
|---|---|
| `pfnUpdateTileMappings` 的前端入口、映射表与块到地址段 | `src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp` 的 `TiledUpdateTileMappings`、`TileMapping.h` 的 `UpdateTileMappings`、`ResourceTileAddressSegments` |
| `pfnCopyTileMappings` 的前端入口 | `src/gallium/frontends/d3d10umd/d3d11/Tiled.cpp` 的 `TiledCopyTileMappings`、`TileMapping.h` 的 `CopyTileMappings` |
| `pfnCopyTiles`、`pfnUpdateTiles` | 同文件的 `TiledCopyTiles`、`TiledUpdateTiles`（不改页表，经 CPU 按 64 KiB 块拷贝） |
| `pfnTiledResourceBarrier` | 同文件的 `TiledResourceBarrier`、`TileMapping.h` 的 `PlanTileBarrier` |
| 平铺池的让出与收回 | 同文件的 `TiledPoolOffer`、`TiledPoolReclaim`、`TiledPoolAllocationCount`；`DxgiFns.cpp` 的 `_OfferResources`、`ReclaimResourcesCommon` |
| 块级操作到页表更新、占位分配、销毁等待 | `src/gallium/drivers/panfrost/pan_context.c` 的 `panfrost_wddm_tile_update_va`、`panfrost_tile_placeholder`、`panfrost_wddm_tile_wait_idle` |
| 用户态入口与立即退路 | `src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `wddm_vm_update_va`、`wddm_va_update_fallback` |
| 中立结构与操作 | `src/panfrost/lib/kmod/pan_kmod.h` |
| 传输层表项与参数 | `src/panfrost/lib/kmod/pan_wddm_xport.h` |
| 回调传输 | `src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c` |
| KMT 传输 | `src/panfrost/lib/kmod/pan_wddm_xport_kmt.c` |
| 单测 | `src/panfrost/lib/kmod/pan_wddm_kmod_update_va_test.c` |
