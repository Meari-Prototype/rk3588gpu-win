# 让出与收回的设计

本文件写让出与收回怎样把 D3D12 对象换成核心层分配、按什么次序改 BO 状态与调运行时的核心层回调，以及失败时的回滚与已让出的堆的处理。接口、取值与日志行见 [reference.md](reference.md)。

## 概述

运行时用 `pfnOfferResources` 表示“这些对象暂时不用，可以把显存让给别的进程”，用 `pfnReclaimResources` 表示“这些对象马上要用，请收回来”；收回时每个对象还要回答内容是否已被丢弃。两个入口收的都是 `D3D12DDI_HANDLE_AND_TYPE` 数组 [SDK: um/d3d12umddi.h:534-554]。核心层只认分配句柄，因此驱动先把对象换算成背后的分配并去重，再交给运行时的核心层回调。

让出与收回与[驻留](../residency/README.md)共用同一张对象类型表与同一次换算（表的"让出与收回"一列）：堆取自身建出时的分配，缓冲与纹理资源取所在堆的分配；同一个分配只交一次。差别在输出：收回要逐对象回填 `pDiscarded`，换算同时记下每个对象落在去重后的第几项。

DXGI 表的四个让出与收回入口（`pfnOfferResources`、`pfnOfferResources1`、`pfnReclaimResources`、`pfnReclaimResources1`）把资源数组照原样换成资源对象（`D3D12DDI_HT_0012_RESOURCE`）的数组，再转交本模块的让出与收回实现（`d3d12_residency_offer_as` 与 `d3d12_residency_reclaim_sync`，入口名作第一个参数，原因行以它开头），换算、对象与优先级的核对、BO 与堆的已让出位与日志因此只有这一处。DXGI 的收回没有分页队列，也不能把分页栅栏值交还调用方，因此 `d3d12_residency_reclaim_sync` 与 `pfnReclaimResources` 共用同一份实现，只把回调换成内核回调表的同步 `pfnReclaimAllocationsCb`（`D3DDDICB_RECLAIMALLOCATIONS`，没有分页队列与栅栏值 [SDK: um/d3dumddi.h:3736-3742]）；这个回调回 `E_PENDING` 时按失败处理，不清已让出位（[DXGI 函数表](../../present/dxgi-ddi/design.md)的"收回"）。

## 两套分页队列

| 用途 | 分页队列 | 经过 |
|---|---|---|
| 应用的让出与收回 | 让出没有分页队列，收回用运行时给的 `pRTPagingQueue[0]` | 前端直调核心层 `pfnOfferAllocationsCb`、`pfnReclaimAllocations2Cb` |
| kmod 第一次映射内部 BO 时的驻留（运行时的堆不由 kmod 驻留，见[驻留](../residency/design.md)的"驻留归属"） | kmod 经设备回调表自建的内核分页队列 | 设备回调表的 `pfnMakeResidentCb`（[PanVK 后端接口](../../backend/README.md)） |

两套队列不是同一个对象，分页栅栏值不能混用：

- 让出没有分页队列。核心层 `pfnOfferAllocationsCb` 的第二参只有分配数组与 `Priority`。
- 收回的分页队列是 `pRTPagingQueue[0]`，核心层写出的 `PagingFenceValue` 由驱动交还运行时；驱动不另外等，也不把它记进 kmod 的 VM 分页点（那是 kmod 自己的内核分页队列）。
- kmod 这一侧只更新 BO 的已让出位与驻留记账，不再经传输调一次内核：VidMm 那一侧已经由运行时的核心层回调处理过。

## 对象换算与去重

| 对象类型 | 取值 | 换算出 | 拒绝条件 |
|---|---|---|---|
| `D3D12DDI_HT_HEAP` | 25 | 堆自身建出时的核心层分配 | 堆没有建出、分配句柄为 0 |
| `D3D12DDI_HT_0012_RESOURCE` | 34 | 缓冲或纹理所在堆的核心层分配 | 资源没有建出、所在堆没有分配 |
| `D3D12DDI_HT_DESCRIPTOR_HEAP` | 24 | 不交出，跳过 | 描述符堆没有建出 |
| `D3D12DDI_HT_FENCE`、`D3D12DDI_HT_QUERY_HEAP` | 23、27 | 没有可交的分配，跳过 | 句柄为空 |
| `D3D12DDI_HT_COMMAND_ALLOCATOR`、`D3D12DDI_HT_0040_COMMAND_POOL`、`D3D12DDI_HT_PIPELINE_STATE`、`D3D12DDI_HT_COMMAND_SIGNATURE` | 20、40、21、28 | 背后是 kmod 的内部分配，跳过 | 句柄为空 |
| 其他类型 | — | — | 命令队列（19）、命令列表（22）与表外的取值 |

- 资源不持有分配，显存与它的分配归所在的堆（[缓冲资源](../buffers/README.md)），因此资源与它的堆换算出同一个句柄。
- 去重按分配句柄：同一个堆重复列出、资源与它的堆一起列出，都只交一次。核心层按分配计费与分页 [推断]。
- 收回另记每个对象落在去重后的第几项。核心层对去重后的分配逐项写出丢弃结果，驱动按这份对应关系回填每个对象的 `pDiscarded`：重复的对象得到同一个结果。

## 让出的次序

1. `hDevice` 非空；描述非空；`NumObjects` 非 0 时 `pObjects` 非空。
2. `Priority` 在 1～4。
3. 一遍换算与去重；任一对象不合格就整批拒绝，核心层一次也不调。
4. 换算出 0 个分配时直接回 `S_OK`，不调核心层，也不查回调与后端。
5. 核心层回调表有 `pfnOfferAllocationsCb`，后端有让出入口；每个对象背后的堆的映射计数为 0。
6. 对去重后的每个堆，把 BO 记为已让出：丢整块 BO 的 CPU 映射、置已让出位、作废驻留记账。记下哪些是这次刚让出的。
7. 调 `pfnOfferAllocationsCb`，`Priority` 原样。
8. 回调成功之后把这些堆标成已让出；此后 `pfnMapHeap` 回 `E_INVALIDARG`，直到收回。

第 6 步在第 7 步之前，是为了让核心层调用期间引用这些分配的提交被 kmod 拒绝：VidMm 可能已经丢弃或挪走内容，再提交会读到无效内容。

第 7 步失败时把第 6 步里这次刚让出的 BO 恢复为未让出，返回回调的 HRESULT。本来就让出的 BO 不恢复：那样会让先前的一次成功让出失效。

## 收回的次序

1. `hDevice` 非空；描述非空；`NumObjects` 非 0 时 `pObjects` 非空。
2. `NumAdapters` 为 1；`pRTPagingQueue`、`pPagingFenceValue` 非空；`NumObjects` 非 0 时 `pDiscarded` 非空。
3. 一遍换算与去重，记下每个对象落在去重后的第几项；任一对象不合格就整批拒绝。
4. 换算出 0 个分配时不调核心层，`*pPagingFenceValue` 写 0、`WaitMask` 写 0、每个对象的 `pDiscarded` 写 `FALSE`，回 `S_OK`。
5. 核心层回调表有 `pfnReclaimAllocations2Cb`，后端有收回入口。
6. 调 `pfnReclaimAllocations2Cb`（第二参 `pRTPagingQueue[0]`），逐分配写出的丢弃结果与分页栅栏值。
7. 回调回 `S_OK` 或 `E_PENDING`：把分页栅栏值写进 `*pPagingFenceValue`、`WaitMask` 写 0 或 1；按去重对应关系把丢弃结果回填到每个对象的 `pDiscarded`（跳过的对象写 `FALSE`）；对去重后的每个堆把 BO 记为未让出。某个堆的已让出位无法清除（kmod 返回失败，只在 BO 不是 WDDM BO 或内存对象没有 BO 时发生）时，其余的堆仍然清除，最后回 `E_FAIL` 并写出失败的个数与第一个失败的堆；输出已经写出。VidMm 一侧已经收回，清得掉的堆都要清，否则它们之后不能映射、提交被 kmod 拒绝。
8. 其余失败：不改分页栅栏值、`WaitMask` 与 `pDiscarded`，也不清已让出位，返回回调的 HRESULT。内容是否已经换入不确定，调用方按“仍已让出”处理最安全。

第 8 步不清已让出位的原因：收回失败时内容可能与 VidMm 的换入赛跑，提交被 kmod 拒绝比读到无效内容更安全。

## 已让出的堆

- `pfnMapHeap` 在堆的已让出标记为真时写原因并回 `E_INVALIDARG`：kmod 让出时丢掉了整块 BO 的 `Lock2` 映射，先前交回的 CPU 指针已经失效。
- 收回成功之后清掉标记，`pfnMapHeap` 重新可用；映射会重新 `Lock2`。
- 让出之前要求映射计数为 0：还有 CPU 映射的堆不让出，否则应用手里的指针会在不知不觉中失效。映射计数与标记都在堆对象的同一把锁里改（[CPU 映射与缓存属性](../cpu-access/README.md)）。

## 范围与不支持项

- 描述符堆一律不让出、也不按分配收回，返回成功。着色器可见堆从建成到销毁一直映射着，按“有映射的堆”拒绝会让整批失败；让出只是提示。每台设备第一次跳过时写一行 `descriptor heap <地址> is not offered (it stays mapped for descriptor writes)`，其后只计数。收回时该对象的 `pDiscarded` 写 `FALSE`。一批里只有跳过的对象时不调核心层，也不依赖回调与后端是否存在。换算细节见[驻留](../residency/design.md)。
- 命令队列（19）、命令列表（22）与表外的类型写原因并回 `E_INVALIDARG`。
- 让出与收回只处理分配。应用级驻留与逐出是另一对入口（[驻留](../residency/README.md)），两者都走运行时的分页队列，但一个是 `pfnMakeResidentCb`/`pfnEvictCb`，另一个是 `pfnOfferAllocationsCb`/`pfnReclaimAllocations2Cb`。
- 打开共享堆（`pfnOpenHeapAndResource`）的让出与收回已接上：打开的堆与资源按它的分配句柄走与创建堆相同的分配路径，见[共享资源的设计](../../sharing/shared-resources/design.md)的"打开的判定与还原"。

## 日志

- 每次拒绝写一行：入口名、对象序号、类型与句柄，或字段名与原值（`Priority`、映射计数、`NumAdapters` 等）。同一原因只写第一次，之后计数。
- 第一次让出与第一次收回各写一行：对象数、去重后的分配数，说明走的是运行时的核心层回调、kmod 只改 BO 状态、没有第二次内核调用。收回那行另写分页队列句柄。
- 核心层回调失败时写一行，带返回码；让出失败另写一行说明刚让出的 BO 已回滚，收回失败说明 BO 保持已让出。
