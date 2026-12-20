# 让出与收回的参考

上级：[让出与收回](README.md)。设计取舍见 [design.md](design.md)。

## DDI 入口

两个入口在 `src/panfrost/d3d12/d3d12_memory_area.c` 的 memory 一区装进设备核心表，实现在 `d3d12_residency.c`。

| 表项（`D3D12DDI_DEVICE_FUNCS_CORE_0109`） | 签名 | 行为 |
|---|---|---|
| `pfnOfferResources` | `HRESULT (D3D12DDI_HDEVICE, const D3D12DDIARG_OFFERRESOURCES *)` | 对象换算成分配并去重后，先记 BO 已让出，再调 `pfnOfferAllocationsCb(hRTDevice, &D3D12DDICB_OFFERALLOCATIONS)`；`Priority` 原样 |
| `pfnReclaimResources` | `HRESULT (D3D12DDI_HDEVICE, D3D12DDIARG_RECLAIMRESOURCES_0001 *)` | 同样换算与去重后，调 `pfnReclaimAllocations2Cb(hRTDevice, pRTPagingQueue[0], &D3D12DDICB_RECLAIMALLOCATIONS2)`；逐对象回填 `pDiscarded`，回填栅栏值与等待位 |
| `d3d12_residency_reclaim_sync` | `HRESULT (const char *entry, D3D12DDI_HDEVICE, UINT, const D3D12DDI_HANDLE_AND_TYPE *, BOOL *)` | DXGI 表的收回用：同一份换算与去重后，调内核回调表的 `pfnReclaimAllocationsCb(hRTDevice.handle, &D3DDDICB_RECLAIMALLOCATIONS)`（同步，没有分页队列与栅栏值）；只有成功码算受理，`E_PENDING` 按失败处理 |
| `d3d12_residency_offer_as` | `HRESULT (const char *entry, D3D12DDI_HDEVICE, const D3D12DDIARG_OFFERRESOURCES *)` | 同 `pfnOfferResources`，原因行署名 `entry`（DXGI 表的让出用） |

参数结构见 [SDK: um/d3d12umddi.h:534-554] 与 [SDK: um/d3d12umddi.h:1847-1850]。核心层回调见 [SDK: um/d3d12umddi.h:2542-2551]。

## 核心层的两个结构

| 结构 | 用在 | 字段 |
|---|---|---|
| `D3D12DDICB_OFFERALLOCATIONS` | `pfnOfferAllocationsCb` | `NumAllocations`、`HandleList`、`Priority` [SDK: um/d3dumddi.h:3755-3760] |
| `D3D12DDICB_RECLAIMALLOCATIONS2` | `pfnReclaimAllocations2Cb` | `NumAllocations`、`HandleList`、`pDiscarded`、`PagingFenceValue` [SDK: um/d3dumddi.h:3762-3769] |

驱动填的取值：

| 字段 | 取值 | 理由 |
|---|---|---|
| `NumAllocations` | 去重后的分配数 | 核心层按分配计费 |
| `HandleList` | 换算出的分配句柄数组 | 堆取自身分配，缓冲资源取所在堆的分配 |
| `Priority` | `pDesc->Priority` 原样 | 优先级由运行时解释，驱动只判取值范围 |
| `pDiscarded` | 去重后的分配数个 `BOOL` | 回调逐分配写；驱动再按对象对应关系回填 |
| `PagingFenceValue` | 由回调写出 | `S_OK` 与 `E_PENDING` 时驱动把它交回运行时 |

对象与分配的对应关系另存一份（每个对象落在去重后的第几项），供 `pDiscarded` 回填。

## 对象类型

| 类型（`D3D12DDI_HANDLETYPE`） | 取值 | 处理 |
|---|---|---|
| `D3D12DDI_HT_HEAP` | 25 | 换算成堆自身的核心层分配 |
| `D3D12DDI_HT_0012_RESOURCE` | 34 | 换算成缓冲所在堆的核心层分配 |
| `D3D12DDI_HT_DESCRIPTOR_HEAP` | 24 | 跳过，不交给核心层。收回时 `pDiscarded` 为 `FALSE`。每台设备第一次写 `descriptor heap <地址> is not offered (it stays mapped for descriptor writes)` |
| `D3D12DDI_HT_QUERY_HEAP` | 27 | 写原因，回 `E_INVALIDARG` |
| `D3D12DDI_HT_COMMAND_QUEUE` | 19 | 写原因，回 `E_INVALIDARG` |
| 其他 | — | 写原因，回 `E_INVALIDARG` |

类型取值见 [SDK: um/d3d12umddi.h:331-369]。

## 接受的取值

| 字段 | 取值 |
|---|---|
| `pfnOfferResources.Priority` | `D3DDDI_OFFER_PRIORITY_LOW`（1）到 `_AUTO`（4）；`NONE`（0）与 5 以上拒绝 [SDK: shared/d3dukmdt.h:493-500] |
| `pfnOfferResources.NumObjects` | 0 或任意非 0 值；0 时不调核心层 |
| `pfnOfferResources.pObjects` | `NumObjects` 非 0 时非空；句柄非空 |
| `pfnReclaimResources.NumAdapters` | 1；0 与 2 以上都拒绝 |
| `pfnReclaimResources.pRTPagingQueue` | 非空，取第 0 项 |
| `pfnReclaimResources.NumObjects` | 0 或任意非 0 值；0 时不调核心层 |
| `pfnReclaimResources.pObjects` | `NumObjects` 非 0 时非空；句柄非空 |
| `pfnReclaimResources.pDiscarded` | `NumObjects` 非 0 时非空 |
| `pfnReclaimResources.pPagingFenceValue` | 非空 |
| 对象类型 | 25（堆）、34（缓冲资源） |
| 对象状态 | 已建出，分配句柄非 0 |
| 堆的映射计数 | 让出时为 0 |

## 输出

| 情形 | `*pPagingFenceValue` | `WaitMask` | `pDiscarded[]` |
|---|---|---|---|
| 收回回调回 `S_OK` | 回调写出的分页栅栏值 | 0 | 回调的逐分配结果，按对象对应关系回填 |
| 收回回调回 `E_PENDING` | 回调写出的分页栅栏值 | 1 | 同上 |
| 收回回调回其他失败 | 不改 | 不改 | 不改 |
| `NumObjects` 为 0 | 0 | 0 | 不改 |

让出没有输出：返回核心层回调的 HRESULT。

## kmod 的两个入口

实现在 `src/panfrost/lib/kmod/pan_wddm_kmod.c`，声明在 `pan_wddm_kmod.h`。

| 入口 | 作用 | 与 `pan_wddm_kmod_bo_offer` 的差别 |
|---|---|---|
| `pan_wddm_kmod_bo_mark_offered` | 丢整块 BO 的 `Lock2` 映射、置已让出位、作废驻留记账；回“这次刚让出 / 本来就让出 / 失败” | 不调 `offer_allocations`：VidMm 那一侧已经由运行时的核心层回调处理过 |
| `pan_wddm_kmod_bo_mark_reclaimed` | 清已让出位、作废驻留记账 | 不调 `reclaim_allocations`，也不把栅栏记进 VM 的分页点：D3D12 的收回栅栏属于运行时分页队列 |

`pan_wddm_kmod_bo_mark_offered` 的三个结果（`enum pan_wddm_kmod_offer_mark_result`）：`NEW` 是这次刚让出，`ALREADY` 是本来就让出，`FAILED` 是参数不合法或不是 WDDM 后端。让出失败时驱动按 `NEW` 回滚。

两个入口都按“同一个原因只写第一次”写参数不合法的原因行。

## 拒绝的原因

| 情形 | 日志内容 |
|---|---|
| `hDevice` 为空 | `<入口>: invalid argument: hDevice is NULL` |
| 描述为空 | `<入口>: invalid argument: pDesc is NULL` |
| 让出的优先级不在 1～4 | `Priority=<取值>, the accepted range is D3DDDI_OFFER_PRIORITY_LOW (1) to D3DDDI_OFFER_PRIORITY_AUTO (4)` |
| 适配器个数不对 | `NumAdapters=<取值>` |
| 分页队列为空 | `pRTPagingQueue is NULL for NumAdapters=1` |
| 分页栅栏值输出为空 | `pPagingFenceValue is NULL for NumAdapters=1` |
| 丢弃结果数组为空 | `NumObjects=<取值> but pDiscarded is NULL` |
| 对象数组为空 | `NumObjects=<取值> but pObjects is NULL` |
| 对象句柄为空 | `object <序号> Type=<取值> (<名称>) handle=0000000000000000 is a NULL handle` |
| 类型在表外 | `object <序号> Type=<取值> (unhandled type) handle=<句柄> is not a heap, a resource, a descriptor heap, a fence, a query heap, a command allocator, a pipeline state or a command signature` |
| 堆没有建出 | `object <序号> Type=25 (heap) handle=<句柄> has not been created (hAllocation=0)` |
| 资源没有建出 | `object <序号> Type=34 (resource) handle=<句柄> has not been created` |
| 堆还在映射中 | `object <序号> Type=<取值> heap=<句柄> hAllocation=<取值> map count=<取值> is not 0` |
| 已让出的堆再映射 | `heap <句柄> hAllocation=<取值> is offered to VidMm, its CPU mapping was dropped` |
| 句柄数组分配失败 | `NumObjects=<取值> does not fit the object arrays` |
| 回调表缺项 | `no pfnOfferAllocationsCb` / `no pfnReclaimAllocations2Cb` |
| 后端缺项 | `no memory offer backend` / `no memory reclaim backend` |
| 让出入口把 BO 记为已让出失败 | `marking hAllocation=<取值> heap=<句柄> offered failed` |
| 核心层让出回调失败 | `pfnOfferAllocationsCb failed for <分配数> allocations` |
| 核心层收回回调失败 | `pfnReclaimAllocations2Cb failed for <分配数> allocations, the BOs stay offered` |
| 同步收回回调失败（DXGI 表，含 `E_PENDING`） | `<DXGI 入口名>: pfnReclaimAllocationsCb failed for <分配数> allocations (HRESULT 0x<x>), the BOs stay offered` |
| 同步收回的回调表缺项 | `<DXGI 入口名>: the runtime device callbacks (pKTCallbacks) have no pfnReclaimAllocationsCb, NumObjects=<取值> is not processed` |
| 清 BO 的已让出位失败 | `clearing the offered state failed for <失败数> of <分配数> allocations (first hAllocation=<取值> heap=<句柄>), those heaps stay offered, the others are cleared, return E_FAIL (0x80004005)` |

## 日志行

| 触发 | 关键内容 |
|---|---|
| 第一次让出 | `pfnOfferResources: <对象数> objects map to <分配数> allocations, offered through the runtime core layer with Priority=<取值>, the BO state is marked in kmod without a kernel call` |
| 第一次收回 | `pfnReclaimResources: <对象数> objects map to <分配数> allocations, reclaimed through the runtime paging queue pRTPagingQueue[0]=<句柄>, the BO state is cleared in kmod without a kernel call and the paging fence is returned to the runtime` |
| 换算出 0 个分配（没有对象，或只有跳过的对象） | `<入口>: NumObjects=<对象数> map to 0 allocations (...), nothing is passed to the core layer`；收回另带 `, *pPagingFenceValue=0 and WaitMask=0` |

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12DDI_HT_HEAP` | 25 | 堆的对象类型 |
| `D3D12DDI_HT_0012_RESOURCE` | 34 | 资源的对象类型 |
| `D3DDDI_OFFER_PRIORITY_LOW` | 1 | 接受的最小优先级 |
| `D3DDDI_OFFER_PRIORITY_AUTO` | 4 | 接受的最大优先级 |

没有本模块自有的常量：分配句柄、对象序号与丢弃结果数组都按 `NumObjects` 动态分配。
