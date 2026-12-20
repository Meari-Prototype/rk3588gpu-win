# 驻留的参考

上级：[驻留](README.md)。设计取舍见 [design.md](design.md)。

## DDI 入口

两个入口在 `src/panfrost/d3d12/d3d12_memory_area.c` 的 memory 一区装进设备核心表，实现在 `d3d12_residency.c`。

| 表项（`D3D12DDI_DEVICE_FUNCS_CORE_0109`） | 签名 | 行为 |
|---|---|---|
| `pfnMakeResident` | `HRESULT (D3D12DDI_HDEVICE, D3D12DDIARG_MAKERESIDENT_0001 *)` | 对象换算成分配并去重后，调 `pfnMakeResidentCb(hRTDevice, pRTPagingQueue[0], &D3DDDI_MAKERESIDENT)`；`hPagingQueue` 填 0、`PriorityList` 为空、`Flags` 原样 |
| `pfnEvict` | `HRESULT (D3D12DDI_HDEVICE, const D3D12DDIARG_EVICT *)` | 同样换算与去重后，调 `pfnEvictCb(hRTDevice, &D3DDDICB_EVICT)`；`Flags` 原样 |

参考实现的写法见 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12DeviceDDI.cpp:790-890] 与 `:891-985`。

## 核心层的两个结构

| 结构 | 用在 | 字段 |
|---|---|---|
| `D3DDDI_MAKERESIDENT` | `pfnMakeResidentCb` | `hPagingQueue`、`NumAllocations`、`AllocationList`、`PriorityList`、`Flags`、`PagingFenceValue`、`NumBytesToTrim` [SDK: shared/d3dukmdt.h:1475-1489] |
| `D3DDDICB_EVICT` | `pfnEvictCb` | `NumAllocations`、`AllocationList`、`Flags`、`NumBytesToTrim` [SDK: um/d3dumddi.h:3830-3836] |

驱动填的取值：

| 字段 | 取值 | 理由 |
|---|---|---|
| `D3DDDI_MAKERESIDENT.hPagingQueue` | 0 | 运行时的分页队列单独作为回调的第二参交出，与参考实现一致 |
| `NumAllocations` | 去重后的分配数 | 核心层按分配计费 |
| `AllocationList` | 换算出的分配句柄数组 | 堆取自身分配，缓冲资源取所在堆的分配 |
| `D3DDDI_MAKERESIDENT.PriorityList` | `NULL` | 0109 设备核心表没有驻留优先级项，运行时不给每个对象的优先级 |
| `Flags` | `pDesc->Flags` 原样 | 旗标由运行时解释 |
| `PagingFenceValue` | 由回调写出 | `S_OK` 与 `E_PENDING` 时驱动把它交回运行时 |
| `NumBytesToTrim` | 由回调写出 | 只在失败时记录进日志 |

## 对象类型

| 类型（`D3D12DDI_HANDLETYPE`） | 取值 | 处理 |
|---|---|---|
| `D3D12DDI_HT_HEAP` | 25 | 换算成堆自身的核心层分配 |
| `D3D12DDI_HT_0012_RESOURCE` | 34 | 换算成缓冲或纹理所在堆的核心层分配 |
| `D3D12DDI_HT_DESCRIPTOR_HEAP` | 24 | 驻留与逐出：着色器可见堆换成内嵌堆的分配，没有分配的跳过。让出与收回：一律跳过，收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_FENCE` | 23 | 没有分配，四个入口都跳过；收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_QUERY_HEAP` | 27 | 没有可交给核心层的分配，四个入口都跳过；收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_COMMAND_ALLOCATOR`、`D3D12DDI_HT_0040_COMMAND_POOL` | 20、40 | 背后是 kmod 的内部分配，四个入口都跳过，不解引用句柄 |
| `D3D12DDI_HT_PIPELINE_STATE` | 21 | 同上 |
| `D3D12DDI_HT_COMMAND_SIGNATURE` | 28 | 同上 |
| `D3D12DDI_HT_0020_VIDEO_DECODER` | 30 | 驻留与逐出：核对建出标记后成功，名下没有块，换算出 0 个分配。让出与收回：跳过，收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_0020_VIDEO_PROCESSOR` | 32 | 没有对象实现，四个入口都跳过，不解引用句柄；收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_0032_VIDEO_DECODER_HEAP` | 39 | 驻留与逐出：核对建出标记后，交出名下已建出的紧凑参考面的分配；还没有建出任何一块时换算出 0 个分配。让出与收回：跳过，收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_0053_VIDEO_MOTION_ESTIMATOR` | 45 | 没有对象实现，四个入口都跳过，不解引用句柄；收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_0053_VIDEO_MOTION_VECTOR_HEAP` | 46 | 没有对象实现，四个入口都跳过，不解引用句柄；收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_0080_VIDEO_ENCODER` | 48 | 驻留与逐出：核对建出标记后成功，名下没有块，换算出 0 个分配。让出与收回：跳过，收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_0080_VIDEO_ENCODER_HEAP` | 49 | 驻留与逐出：核对建出标记后，交出名下已建出的输入副本面、POC 类型 2 暂存与元数据暂存的分配；还没有建出任何一块时换算出 0 个分配。让出与收回：跳过，收回时 `pDiscarded` 为 `FALSE` |
| `D3D12DDI_HT_COMMAND_QUEUE` | 19 | 写原因，回 `E_INVALIDARG` |
| 其他（含 `D3D12DDI_HT_COMMAND_LIST`、管线库、状态对象与枚举之外的取值） | — | 写原因，回 `E_INVALIDARG` |

类型取值见 [SDK: um/d3d12umddi.h:331-369]。

## 接受的取值

| 字段 | 取值 |
|---|---|
| `NumAdapters` | 1；0 与 2 以上都拒绝 |
| `pRTPagingQueue` | 非空，取第 0 项 |
| `pPagingFenceValue` | 非空 |
| `NumObjects` | 0 或任意非 0 值；换算出 0 个分配时不调核心层 |
| `pObjects` | `NumObjects` 非 0 时非空；句柄非空 |
| 对象类型 | "对象类型"表中处理一栏不是"回 `E_INVALIDARG`"的各行 |
| 对象状态 | 堆、资源与描述符堆已建出，堆与资源的分配句柄非 0；跳过的类型只核句柄非空 |
| `Flags` | 任意取值原样交给核心层 |

## 输出

| 情形 | `*pPagingFenceValue` | `WaitMask` |
|---|---|---|
| 回调回 `S_OK` | 回调写出的分页栅栏值 | 0 |
| 回调回 `E_PENDING` | 回调写出的分页栅栏值 | 1 |
| 回调回其他失败 | 不改 | 不改 |
| 换算出 0 个分配 | 0 | 0 |

`pfnEvict` 只把回调的返回值交回，没有栅栏值输出。

## 拒绝的原因

| 情形 | 日志内容 |
|---|---|
| `hDevice` 为空 | `<入口>: invalid argument: hDevice is NULL` |
| 描述为空 | `<入口>: invalid argument: pDesc is NULL` |
| 适配器个数不对 | `NumAdapters=<取值>` |
| 分页队列为空 | `pRTPagingQueue is NULL for NumAdapters=1` |
| 分页栅栏值输出为空 | `pPagingFenceValue is NULL for NumAdapters=1` |
| 对象数组为空 | `NumObjects=<取值> but pObjects is NULL` |
| 对象句柄为空 | `<入口>: invalid argument: object <序号> Type=<取值> (<名称>) handle=0000000000000000 is a NULL handle` |
| 类型在表外 | `object <序号> Type=<取值> (unhandled type) handle=<句柄> is not a heap, a resource, a descriptor heap, a fence, a query heap, a command allocator, a pipeline state or a command signature` |
| 堆没有建出 | `object <序号> Type=25 (heap) handle=<句柄> has not been created (hAllocation=0)` |
| 描述符堆没有建出 | `object <序号> Type=24 (descriptor heap) handle=<句柄> has not been created` |
| 资源没有建出 | `object <序号> Type=34 (resource) handle=<句柄> has not been created` |
| 视频对象没有建出 | `object <序号> Type=<取值> (<名称>) handle=<句柄> has not been created`；`<名称>` 为 `video decoder`（30）、`video decoder heap`（39）、`video encoder`（48）或 `video encoder heap`（49） |
| 对象没有分配 | `object <序号> Type=<取值> (<名称>) handle=<句柄> has no allocation` |
| 数组分配失败 | `NumObjects=<取值> does not fit the object arrays` / `HeapAlloc failed for NumObjects=<取值>` |
| 回调表缺项 | `<入口>: the core layer callbacks have no <回调名>, NumObjects=<取值> is not processed` |
| 回调失败 | `pfnMakeResidentCb failed for <分配数> allocations (HRESULT 0x…, NumBytesToTrim=…)` |

## 日志行

| 触发 | 关键内容 |
|---|---|
| 第一次驻留 | `pfnMakeResident: <对象数> objects map to <分配数> allocations, made resident through the runtime paging queue pRTPagingQueue[0]=<句柄>, hPagingQueue in D3DDDI_MAKERESIDENT is 0, Flags=0x…, the driver does not wait` |
| 第一次逐出 | `pfnEvict: <对象数> objects map to <分配数> allocations, evicted through the runtime core layer, Flags=0x…, kmod is not called` |
| kmod：驻留归运行时的 BO 第一次映射（只写第一次） | `pan_wddm_kmod: allocation handle=0x<x> size=<字节> is made resident by the D3D12 runtime (PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY), the first GPU mapping takes no residency reference (later cases are not logged)` |
| kmod：内部 BO 第一次映射时驻留（只写第一次） | `pan_wddm_kmod: the first GPU mapping of internal allocation handle=0x<x> size=<字节> takes a residency reference through the kmod paging queue, it is released when the allocation is destroyed (later cases are not logged)` |
| kmod：取过驻留引用的 BO 放掉（只写第一次） | `pan_wddm_kmod: allocation handle=0x<x> size=<字节> is released by kmod, the residency reference taken at its first GPU mapping is dropped when the allocation is destroyed or its open handle is closed (later cases are not logged)` |
| 换算出 0 个分配（没有对象，或只有跳过的对象） | `<入口>: NumObjects=<对象数> map to 0 allocations (fences and query heaps have no allocation for the core layer; descriptor heaps without an allocation, command allocators, pipeline states and command signatures are skipped), nothing is passed to the core layer`；驻留与收回另带 `, *pPagingFenceValue=0 and WaitMask=0` |

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12DDI_HT_HEAP` | 25 | 堆的对象类型 |
| `D3D12DDI_HT_0012_RESOURCE` | 34 | 资源的对象类型 |

没有本模块自有的常量：换算用的数组按 `NumObjects` 动态分配。
