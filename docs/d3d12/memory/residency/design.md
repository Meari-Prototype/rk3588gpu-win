# 驻留的设计

本文件写应用级驻留与逐出怎样把 D3D12 对象换成核心层分配、走哪一套分页队列，以及输出与失败的处理。接口与拒绝的原因短语见 [reference.md](reference.md)。

## 概述

D3D12 运行时用 `pfnMakeResident` 表示“这些对象马上要用，请让它们驻留”，用 `pfnEvict` 表示“这些对象暂时不用，可以逐出”。两个入口收的都是 `D3D12DDI_HANDLE_AND_TYPE` 数组：每个元素是一个对象句柄与它的类型 [SDK: um/d3d12umddi.h:494-526]。核心层只认分配句柄，因此驱动先把对象换算成背后的分配，再去重，最后交给运行时的分页回调。

`pfnMakeResident` 的输入输出结构是 `D3D12DDIARG_MAKERESIDENT_0001`：适配器个数、运行时分页队列数组、对象数组、驻留旗标、分页栅栏值输出与等待位。`pfnEvict` 的结构是 `D3D12DDIARG_EVICT`：对象数组与逐出旗标 [SDK: um/d3d12umddi.h:494-526]。核心层的两个回调是 `PFND3D12DDI_MAKERESIDENT_CB` 与 `PFND3D12DDI_EVICT_CB`，第二参分别是运行时分页队列与 `D3DDDICB_EVICT` [SDK: um/d3d12umddi.h:2531-2540]。

## 两套分页队列

| 用途 | 分页队列 | 经过 |
|---|---|---|
| 应用的驻留与逐出 | 运行时给的 `pRTPagingQueue[0]`（`D3D12DDI_HRTPAGINGQUEUE`） | 前端直调核心层 `pfnMakeResidentCb`、`pfnEvictCb` |
| kmod 第一次映射内部 BO 时的驻留 | kmod 经设备回调表自建的内核分页队列 | 设备回调表的 `pfnMakeResidentCb`（[PanVK 后端接口](../../backend/README.md)） |

两套队列不是同一个对象，分页栅栏值不能混用。本模块只用第一套：`D3DDDI_MAKERESIDENT.hPagingQueue` 填 0，分页队列句柄单独作为回调的第二参交出；参考实现同样如此 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12DeviceDDI.cpp:790-890]。

### 驻留归属

VidMm 对同一个设备上的同一个分配只有一个驻留计数，不区分分页队列：每次 `MakeResident` 加一，每次 `Evict` 减一，减到 0 才可逐出、才从进程用量里扣除 [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\residency-overview.md:19-23]。两套队列若对同一个分配各取一次引用，应用的一次 `Evict` 只减到 1，分配一直驻留到销毁，应用无法靠逐出降低用量。因此每个分配的驻留只归一方：

| BO | 驻留归谁 | 第一次 GPU 映射时 kmod 的动作 |
|---|---|---|
| 运行时建的堆（`pfnCreateHeapAndResource` 带运行时堆句柄的一支：应用建的堆、提交资源的隐式堆、交换链缓冲的 `PRIMARY` 堆） | 运行时 | 不驻留 |
| 运行时打开的堆（`pfnOpenHeapAndResource`：共享堆与资源、已有系统内存堆） | 运行时 | 不驻留 |
| 着色器可见描述符堆的内嵌内存堆 | 运行时（驻留与逐出把描述符堆换成这块分配） | 不驻留 |
| 驱动内部的堆与 kmod 自建的 BO（命令池、查询池、根签名的静态采样器内存、视频编解码堆的内部块、着色器与命令流） | kmod | `pfnMakeResidentCb` 一次，引用随分配销毁归还 |

- 依据：D3D12 的可驻留对象（堆、提交资源、描述符堆、查询堆）在建立时由运行时驻留，应用一次 `Evict` 即可逐出 [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12device-makeresident.md:94]；带 `D3D12_HEAP_FLAG_CREATE_NOT_RESIDENT` 的堆由应用自己在使用前驻留 [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\ne-d3d12-d3d12_heap_flags.md:100-104]。微软样例只驻留没有运行时堆句柄（`m_hRTHeap.handle == nullptr`）的驱动内部堆，运行时的堆由运行时管理 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12Heap.cpp:87-107]。
- 开发板实测：提交资源建成之后、着色器可见描述符堆建成之后，运行时各调一次 `pfnMakeResident`，交下 1 个对象、换算出 1 个分配，`Flags=0x1`（`CantTrimFurther`）。
- 已有系统内存堆（`OpenExistingHeapFromAddress` 与运行时的自动面包屑缓冲，经 `pfnOpenHeapAndResource` 打开）同属 `ID3D12Heap`，按上一条由运行时在打开时驻留 `[推断]`；它的后备是应用已有的系统内存，驻留计数只决定 GPU 映射是否有效。若运行时不驻留它，GPU 第一次立即写入就会访问不驻留的分配；上板核对项见 [DRED 的测试](../../integration/dred/testing.md)的"取证"第 5 条。
- 归属由前端在建 BO 时给出：导入时带 `PAN_KMOD_BO_FLAG_RUNTIME_RESIDENCY`（后端表 `memory_import` 的 `runtime_residency` 参数；`memory_open` 一律带）。kmod 只看这个标志，不认识 D3D12 的对象。带这个标志的 BO 第一次映射不调 `pfnMakeResidentCb`，也不进 kmod 的共享分配驻留管理；让出与收回之后再映射同样不驻留。
- 建堆到运行时驻留之间没有 GPU 访问这块分配：建堆、建提交资源与建描述符堆的入口里没有提交。描述符堆的内嵌内存由 CPU 清零（经 `Lock2` 映射），不经 GPU；纹理 AFBC 头部的清零记在应用的命令列表里，随应用的提交执行，那时运行时已经驻留；驱动内部的提交（视频的工作队列）只在应用提交之后发生。系统内存后备、可放光圈段的分配在不驻留时可以 `Lock2` [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\allocation-usage-tracking.md:34-43]，本驱动的普通分配放第 1 段（光圈段）。
- 视频编解码堆的内部块由驱动经内部的堆建出，解码堆的块在第一次执行时才建，运行时建立时的那次驻留不包含它们；这些块一律由 kmod 驻留。驻留与逐出入口把这些块交给核心层时，计数在 1 与 2 之间变化，应用逐出不释放这些块。

## 对象换算与去重

四个入口（驻留、逐出、让出、收回）共用一次换算：按对象类型查一张表，一遍得出去重后的分配数组、每个分配背后的堆与每个对象落在去重后的第几项。表有两列，一列用于驻留与逐出，一列用于让出与收回。这与参考实现相同：一遍 switch 换算，不另做整批预判 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12DeviceDDI.cpp:813-885]。

| 对象类型 | 取值 | 驻留与逐出 | 让出与收回 | 拒绝条件 |
|---|---|---|---|---|
| `D3D12DDI_HT_HEAP` | 25 | 堆自身建出时的核心层分配（`d3d12_heap_allocation`） | 同左 | 堆没有建出、分配句柄为 0 |
| `D3D12DDI_HT_0012_RESOURCE` | 34 | 缓冲或纹理所在堆的核心层分配（`d3d12_resource_allocation`） | 同左 | 资源没有建出、所在堆没有分配 |
| `D3D12DDI_HT_DESCRIPTOR_HEAP` | 24 | 着色器可见堆取内嵌内存堆的分配；CPU 侧堆、RTV、DSV 没有分配，跳过 | 不交出，跳过 | 描述符堆没有建出 |
| `D3D12DDI_HT_FENCE` | 23 | 没有分配，跳过 | 跳过 | 句柄为空 |
| `D3D12DDI_HT_QUERY_HEAP` | 27 | 没有可交给核心层的分配，跳过 | 跳过 | 句柄为空 |
| `D3D12DDI_HT_COMMAND_ALLOCATOR`、`D3D12DDI_HT_0040_COMMAND_POOL` | 20、40 | 跳过 | 跳过 | 句柄为空 |
| `D3D12DDI_HT_PIPELINE_STATE` | 21 | 跳过 | 跳过 | 句柄为空 |
| `D3D12DDI_HT_COMMAND_SIGNATURE` | 28 | 跳过 | 跳过 | 句柄为空 |
| 其他类型 | — | — | — | 命令队列（19）、命令列表（22）、管线库、状态对象与枚举之外的取值 |

- 资源不持有分配，显存与它的分配归所在的堆（[缓冲资源](../buffers/README.md)），因此资源与它的堆换算出的是同一个句柄。缓冲与纹理同一条路径。
- 栅栏由运行时自己建、自己用，驱动只保存对象；它背后没有分配（[栅栏](../../queues/fences/README.md)）。
- 查询堆背后是 kmod 的内部分配：查询池由 kmod 建出，它在第一次映射时经设备回调表驻留（"两套分页队列"表的第二行）。本模块无法取得可交给核心层的分配句柄（[时间戳查询](../../commands/timestamp-queries/design.md)）。
- 命令分配器（0040 版起运行时交下的是命令池）、管线状态与命令签名同样是 `ID3D12Pageable`，应用可以把它们交给 `MakeResident`。它们背后要么没有分配，要么是命令池与着色器的 kmod 内部分配，本模块不交给核心层，跳过；跳过的对象不解引用句柄。vkd3d-proton 的驻留同样只处理堆与资源，其余对象不报错 [参考: ext-src\vkd3d-proton\libs\vkd3d\device.c:7041-7066]。
- 着色器可见的 CBV/SRV/UAV 堆与采样器堆按内嵌内存堆的分配参加 `pfnMakeResident` 与 `pfnEvict`，与堆、缓冲资源按同一个分配句柄去重。
- 让出与收回不交出任何描述符堆。着色器可见堆从建成到销毁一直映射着。按"有映射的堆"拒绝会让整批失败。让出只是提示，不让出仍是合法结果。每台设备第一次跳过时写一行 `descriptor heap <地址> is not offered (it stays mapped for descriptor writes)`，其后只计数。"第一次"的标志是设备对象的 `log_dheap_not_offered`，由 0 改 1 成功的那次写，随设备建立清零。
- 收回时跳过的对象的 `pDiscarded` 写 `FALSE`。
- 去重按分配句柄：同一个堆重复列出、资源与它的堆一起列出、两个不同的对象换算出同一个句柄，都只交一次。核心层按分配计费与分页，交重复的句柄会被重复计账 [推断]。
- 换算用的数组一次在堆上分配（`HeapAlloc`），入口返回前释放。`NumObjects` 乘每对象字节数溢出或内存不足时回 `E_OUTOFMEMORY`。

## 入口流程

四个入口的次序相同：

1. `hDevice` 非空；描述非空；`NumObjects` 非 0 时 `pObjects` 非空。
2. 各入口自己的字段：驻留与收回查 `NumAdapters` 为 1、`pRTPagingQueue` 非空、`pPagingFenceValue` 非空；让出查 `Priority` 在 1～4；收回另查 `NumObjects` 非 0 时 `pDiscarded` 非空。
3. 一遍换算与去重；任一对象不合格就整批拒绝，核心层一次也不调。
4. 换算出的分配数为 0 时按"没有对象"返回（见下节），不查核心层回调与后端。
5. 核心层回调表有对应的回调（让出与收回另要后端的让出、收回入口）；没有时回 `E_FAIL`，写原因。
6. 让出另查每个分配背后的堆的映射计数，不为 0 时拒绝（[让出与收回](../offer-reclaim/design.md)）。
7. 调核心层回调。

第 1～3 步不合格回 `E_INVALIDARG`，第 5 步回 `E_FAIL`，并写出对象、字段与取值。拒绝时不会部分处理：一个对象不合格，整批对象都不交出。

## 输出与等待

- `pfnMakeResident`：回调回 `S_OK` 时把 `D3DDDI_MAKERESIDENT.PagingFenceValue` 写进 `*pPagingFenceValue`、`WaitMask` 写 0；回 `E_PENDING` 时同样写栅栏值、`WaitMask` 写 1。其余失败不改这两个输出，与参考实现一致 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12DeviceDDI.cpp:870-890]。
- 驱动不另等分页：栅栏值与等待位交还运行时，由运行时在下一次提交前等待（[队列与同步](../../queues/README.md)）。
- `pfnEvict` 没有栅栏值输出，回调的返回值原样交回。
- 旗标原样交给回调：`D3DDDI_MAKERESIDENT_FLAGS` 的 `CantTrimFurther` 与 `MustSucceed` 由运行时解释；`D3DDDI_EVICT_FLAGS` 的 `EvictOnlyIfNecessary` 与 `NotWrittenTo` 相同。
- `D3DDDI_MAKERESIDENT.NumBytesToTrim` 由运行时在失败时写出；驱动只在日志里记录它，不用来决定返回值。
- 四个核心层回调（`pfnMakeResidentCb`、`pfnEvictCb`、`pfnOfferAllocationsCb`、`pfnReclaimAllocations2Cb`）与同步收回的 `pfnReclaimAllocationsCb` 返回五个移除码之一时，把设备标成已移除（`d3d12_device_note_callback_hr`），返回值与两个输出照旧（[设备移除与恢复](../../integration/device-removed/design.md)）。

## 没有对象

换算出的分配数为 0（`NumObjects` 为 0，或一批里全是跳过的对象）表示这一批没有要交给核心层的分配：

- `pfnMakeResident` 不调核心层，`*pPagingFenceValue` 写 0、`WaitMask` 写 0，回 `S_OK`。运行时据此知道没有分页要等。
- `pfnEvict` 与 `pfnOfferResources` 不调核心层，回 `S_OK`。
- `pfnReclaimResources` 不调核心层，栅栏值与等待位写 0，每个对象的 `pDiscarded` 写 `FALSE`，回 `S_OK`。
- 这一步在核对核心层回调与后端之前：没有 `pfnMakeResidentCb`、`pfnEvictCb`、`pfnOfferAllocationsCb`、`pfnReclaimAllocations2Cb`，或没有让出与收回后端的构建里，这种一批仍回 `S_OK`。

参考实现对换算后一条分配都没有的情况同样把栅栏值写 0、等待位写 0 [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12DeviceDDI.cpp:866-872]。

## 范围与不支持项

- 0109 版设备核心表没有驻留优先级项：`D3D12DDI_DEVICE_FUNCS_CORE_0109` 中没有 `pfnSetResidencyPriority`，运行时也不给每个对象的优先级。因此 `D3DDDI_MAKERESIDENT.PriorityList` 一律为空，本模块不保存、不查询驻留优先级。DXGI 表里的优先级与驻留查询归呈现区（`D12-PRES`）。
- 命令队列（19）与命令列表（22）不在表里，出现时写原因并回 `E_INVALIDARG`。参考实现对这两类同样回 `E_INVALIDARG` [参考: ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12DeviceDDI.cpp:854-862]；运行时会不会把命令队列交给驱动，没有开发板证据。
- 让出与收回的 BO 状态、映射计数与回滚归[让出与收回](../offer-reclaim/README.md)；对象换算与本模块共用同一张表。

## 日志

- 每次拒绝写一行：入口名、对象序号、类型、类型名与句柄，或字段名与原值；同一原因只写第一次，之后计数。四个入口按入口名分开登记，同一原因在每个入口各写一行。
- 换算出 0 个分配时写一行 `<入口>: NumObjects=<n> map to 0 allocations (...)`，写出跳过的对象类别。
- 第一次驻留与第一次逐出各写一行，说明走的是运行时的分页队列、不是 kmod 的内核分页队列，并写出对象数、去重后的分配数、队列句柄与旗标。
- 核心层回调失败时写一行，带返回码与 `NumBytesToTrim`。
- 驻留归属（"驻留归属"一节）：堆模块的建成行与销毁行末尾写 `residency=runtime` 或 `residency=kmod`，上板时按 `hAllocation` 对得上 ETW 的分配。kmod 各写第一次：带标志的 BO 第一次映射不驻留时写 `allocation handle=0x… size=… is made resident by the D3D12 runtime ..., the first GPU mapping takes no residency reference`；内部 BO 第一次映射驻留时写 `the first GPU mapping of internal allocation handle=0x… size=… takes a residency reference through the kmod paging queue ...`；这样的 BO 放掉时写 `allocation handle=0x… size=… is released by kmod, the residency reference taken at its first GPU mapping is dropped when the allocation is destroyed or its open handle is closed`。
