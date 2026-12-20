# DXGI 表的装表与呈现区的入口

本文件写 DXGI 三版表的大小与项数、呈现区的装表、`pfnGetGammaCaps`、`pfnCheckPresentDurationSupport` 与 `pfnTrimResidencySet` 三项的取值与做法、`pfnSetDisplayMode`、`pfnSetResourcePriority` 与 `pfnQueryResourceResidency` 三项把分配交给运行时的做法、四个让出与收回入口把资源数组照原样换成资源对象后转交核心表实现的做法、三个多平面叠加入口的回答与去向、八个 D3D12 不经过的入口，以及上板要核实的项。

## 概述

D3D12 的呈现与 Blt 经命令列表表的 `pfnPresent` 与 `pfnBlt`，DXGI 表提供运行时在 D3D12 下还会查询到的能力与资源管理项。DXGI 表在 DDI 上是独立的一张表（表类型 3），运行时要用时才交给驱动；开发板实测运行时到建交换链缓冲失败为止没有要这张表。

十三个入口按做法分四类。前三项是纯回答：只读入参、写输出参数，不改驱动状态，不调用运行时的回调。显示模式、资源优先级与资源驻留三项解引用设备对象取内核回调表，把资源所在堆的分配句柄经 `pfnSetDisplayModeCb`、`pfnSetPriorityCb` 与 `pfnQueryResidencyCb` 交给 dxgkrnl。四个让出与收回入口把资源数组照原样换成资源对象，转交设备核心表的让出与收回实现。三个多平面叠加入口里，能力查询按名字从 gdi32 取内核入口查询每源的叠加能力，组能力与能力查询共用同一次内核查询，组 0 回平面数、两个倍率与换算后的能力位，颜色空间核对回 `Supported=FALSE`（[直接翻转与多平面能力](../direct-flip/design.md)）。十三个入口占用的表位置在两个版本上同号：`pfnGetGammaCaps`（1）、`pfnSetDisplayMode`（2）、`pfnSetResourcePriority`（3）、`pfnQueryResourceResidency`（4）、`pfnOfferResources`/`pfnOfferResources1`（9）、`pfnReclaimResources`（10）、`pfnGetMultiplaneOverlayCaps`（11）、`pfnGetMultiplaneOverlayGroupCaps`（12）、`pfnCheckPresentDurationSupport`（17）、`pfnTrimResidencySet`（18）、`pfnCheckMultiplaneOverlayColorSpaceSupport`（19）；`pfnReclaimResources1` 只在 1.5 与 1.6.1 表上，占位置 21。

另有八个 D3D12 不经过的入口（`pfnPresent`、`pfnPresent1`、`pfnPresentMultiplaneOverlay`、`pfnPresentMultiplaneOverlay1`、`pfnBlt`、`pfnBlt1`、`pfnResolveSharedResource`、`pfnRotateResourceIdentities`），写原因回 `DXGI_DDI_ERR_UNSUPPORTED`。1.4 表余下两项（两个保留项）与 1.6.1 表的同样两项保持填桩后的指针。

## 表的版本与项数

| 表 | 结构 | 项数 | 大小 | 依据 |
|---|---|---|---|---|
| 1.4 | `DXGI1_4_DDI_BASE_FUNCTIONS` | 21 | 168 字节 | [SDK: um/dxgiddi.h:737-760] |
| 1.5 | `DXGI1_5_DDI_BASE_FUNCTIONS` | 22 | 176 字节 | [SDK: um/dxgiddi.h:767-791] |
| 1.6.1 | `DXGI1_6_1_DDI_BASE_FUNCTIONS` | 22 | 176 字节 | [SDK: um/dxgiddi.h:798-822] |

本驱动只报 0110，运行时给的 176 字节表按 1.6.1 填（1.5 与 1.6.1 大小相同而槽 16、20 的原型不同）。按大小认版本的做法与理由见[填表的次序与按区](../../loading/ddi-tables/design.md)（`D12-LOAD-DDI`）。

## 装表

呈现区的填表函数是 `d3d12_present_area.c` 的 `d3d12_ddi_area_present`，在十个区的固定次序里最后调用。它按 `struct d3d12_ddi_tables` 里 DXGI 的两个指针各判一次非空：1.4 的指针非空时装 1.4 的表，1.6.1 的指针非空时装 1.6.1 的表；1.5 的指针填表时不设，本区不判它。一次填表只有一张表，两个分支不会同时进。

两个版本同名且原型相同的项共用一个实现，因此两个分支装同一批函数指针。原型不同的项各有一个实现：`pfnPresent1` 与 `pfnPresentMultiplaneOverlay1` 在 1.6.1 表上收的结构带旋转提示（槽 16、20，[SDK: um/dxgiddi.h:798-822]）；槽 14 的 `pfnPresentMultiplaneOverlay` 两版表收同一个结构；槽 9 在 1.4 是 `pfnOfferResources`、在 1.6.1 是 `pfnOfferResources1`（多一个 `Flags`）；`pfnReclaimResources1` 只有 1.6.1 表有。

DXGI 表的其余项保持填桩后的指针，运行时调用时写出 `ddi stub:` 一行并回 `E_NOTIMPL`；1.4 表余两项、1.6.1 表余两项，都是两个保留项。

## 伽马能力

`pfnGetGammaCaps` 把四个标量与 1025 个控制点位置写进 `pArgs->pGammaCapabilities`：

| 字段 | 取值 | 理由 |
|---|---|---|
| `ScaleAndOffsetSupported` | `TRUE` | 报的是 `DXGI_1` 斜坡，带 `Scale` 与 `Offset`；内核换算时先作用在输入上再查曲线 |
| `MinConvertedValue` | 0.0 | 换算后的取值范围是 [0, 1]，对应 10 位表项的满量程 |
| `MaxConvertedValue` | 1.0 | 同上 |
| `NumGammaControlPoints` | 1025 | 控制点含 0 与 1 两个端点 |
| `ControlPointPositions[i]` | `i / 1024` | 位置的分母是区间数 1024；内核的伽马表是 1024 项 10 位表，相邻两个控制点之间的一段对应表里的一项 |

系统的控制点数组容量是 1025（[SDK: shared/dxgitype.h:50-57]），驱动在编译期核对点数与容量相等。运行中容量意外偏小时不写任何位置，`NumGammaControlPoints` 写 0，写一行原因并返回 `E_INVALIDARG`，避免运行时读到没写过的位置。

取值与 D3D 用户态驱动相同：两边的 `DXGI_1` 斜坡点数、位置公式与换算范围一并取自 `DxgiFns.cpp` 的 `_GetGammaCaps` 与 `GammaCaps.h`。

## 自定义呈现时长

`pfnCheckPresentDurationSupport` 的请求字段是 `DesiredPresentDuration`，回答是两个"最接近"的时长（[SDK: um/dxgiddi.h:492-499]）。答案在 GPU 内核驱动：入口把 `VidPnSourceId` 与 `DesiredPresentDuration` 原样经 kmod 的渲染类 Escape `0xC42`（载荷 `RKG_PRESENT_DURATION_QUERY`，24 字节）交给内核，内核按本源的链路能力与正在扫描的时序回两个最接近的可达时长与原因码，入口原样写回。取不到内核的回答时（没有 kmod 设备、通道失败、信封被拒）两个最接近值都写 0，原因写进日志；运行时的做法是两个值都为 0 时按不支持处理、改用常规的 `Present`。

请求的时长不在用户态判定，它与源号原样转交、原样进日志。`VidPnSourceId` 未初始化的取值是 `D3DDDI_ID_UNINITIALIZED`（[SDK: shared/d3dukmdt.h:1111]）。换算与原因串在 `d3d12_present_rules.h` 的 `d3d12_present_duration_support`；原因码的英文名与内核 `RkgVrrCalcPdurReasonName` 同值。

## 驻留集修剪

`pfnTrimResidencySet` 的入参是 `TrimFlags` 与 `NumBytesToTrim`（[SDK: um/dxgiddi.h:534-539]）。`TrimFlags` 的三个位是 `PeriodicTrim`（位 0）、`RestartPeriodicTrim`（位 1）与 `TrimToBudget`（位 2），其余 29 位保留（[SDK: shared/d3dukmdt.h:1505-1523]）。

本驱动收下这条请求但不做事，返回 `S_OK`：D3D12 的驻留由应用经 `MakeResident` 与 `Evict` 管理，驱动没有驻留集，内核按预算分页，因此没有可修剪的条目。返回"不支持"会让运行时把这条常规路径当成故障。

三个位与保留位只进日志，不改任何状态。保留位非零时照样收下并在日志里写出取值：头文件把他位标为保留，但拒绝会改变运行的路径，而没有依据说明这些位一定不会出现。

## 显示模式

`pfnSetDisplayMode` 把交换链缓冲所在的分配交给显示控制器扫描。入参是 `hDevice`、`hResource` 与 `SubResourceIndex` 三个字段（[SDK: um/dxgiddi.h:116-121]），占表位置 2（[SDK: um/dxgiddi.h:741-743]）。做法照 D3D 用户态驱动的 `_SetDisplayMode`（`DxgiFns.cpp`）：把分配句柄填进 `D3DDDICB_SETDISPLAYMODE`，经 `pfnSetDisplayModeCb` 交给 dxgkrnl（[SDK: um/d3dumddi.h:3500-3504]、[:4311-4312]）。

一个资源只有一条分配（所在堆的那一个），子资源 0 就是它；其余子资源没有独立的分配句柄。因此可扫描的资源须是可显示资源，且子资源为 0。

| 检查 | 不满足时返回 | 写出的字段与取值 |
|---|---|---|
| `pArgs` 非空 | `E_INVALIDARG` | — |
| `hDevice` 非空 | `E_INVALIDARG` | `SubResourceIndex` |
| `hResource` 非空 | `E_INVALIDARG` | `hResource=0` |
| 资源已建出 | `E_INVALIDARG` | `ResourceType=0` |
| 资源是可显示资源 | `DXGI_DDI_ERR_UNSUPPORTED` | `ResourceType`、堆 `Flags` |
| 所在堆有分配句柄 | `DXGI_DDI_ERR_UNSUPPORTED` | 堆 `Flags`、`hAllocation=0` |
| `SubResourceIndex` 为 0 | `DXGI_DDI_ERR_UNSUPPORTED` | `SubResourceIndex` |
| `pfnSetDisplayModeCb` 非空 | `DXGI_DDI_ERR_UNSUPPORTED` | `hDevice`、`hResource` |

码的取舍与 D3D 用户态驱动的同名分支一致：资源为空回 `E_INVALIDARG`，取不到分配句柄与子资源不为 0 回 `DXGI_DDI_ERR_UNSUPPORTED`（0x887B0002，[SDK: shared/winerror.h:59351]）。可显示资源、堆的分配句柄与计划都取自建交换链缓冲时写成的那一份（[可显示资源](../displayable/design.md)），本入口只读。

出参 `PrivateDriverFormatAttribute` 每次调用前清零：它由回调与内核写，调用失败时运行时会读它，上一次调用留下的值不能带进这一次。回调失败时原样返回它的 `HRESULT` 并写一行；成功时写一行分配句柄。两行的前 8 次都写全文，之后只计数。回调的返回值可能是内核的 `NTSTATUS`（例如 `0xC01E0004`），也可能是一般的 `HRESULT`（例如 `0x80070057`），驱动都不改写。

## 资源优先级

`pfnSetResourcePriority` 的入参是 `hDevice`、`hResource` 与 `Priority`（[SDK: um/dxgiddi.h:123-128]），占表位置 3。资源只有一个分配，因此填 `D3DDDICB_SETPRIORITY` 时 `hResource` 为空、`NumAllocations` 为 1、`HandleList` 指向那个分配句柄、`pPriorities` 指向优先级（[SDK: um/d3dumddi.h:3457-3463]），经 `pfnSetPriorityCb` 交给 dxgkrnl（[SDK: um/d3dumddi.h:4503]）。`hResource` 非空时运行时按资源找分配、不看句柄表；走句柄表这一路要把 `hResource` 留空。

优先级原样交出、不改写、不夹取：DXGI 的优先级与分配优先级是同一组数。`DXGI_RESOURCE_PRIORITY_MINIMUM`、`_LOW`、`_NORMAL`、`_HIGH`、`_MAXIMUM` 依次是 `0x28000000`、`0x50000000`、`0x78000000`、`0xA0000000`、`0xC8000000`（[SDK: shared/dxgi.h:240-248]），`D3DDDI_ALLOCATIONPRIORITY_*` 的五档取值相同（[SDK: shared/d3dukmdt.h:2077-2081]），因此不需要换算。五档之间与之外的取值同样交下去，日志写出原值。

| 检查 | 不满足时返回 |
|---|---|
| `pArgs`、`hDevice` 与 `hResource` 非空 | `E_INVALIDARG` |
| 所在堆有分配句柄 | `DXGI_DDI_ERR_UNSUPPORTED` |
| `pfnSetPriorityCb` 非空 | `DXGI_DDI_ERR_UNSUPPORTED` |
| 回调成功 | 回调失败时原样返回它的 `HRESULT` |

## 资源驻留

`pfnQueryResourceResidency` 的入参是 `pResources`、`pStatus` 与 `Resources` 三项（[SDK: um/dxgiddi.h:130-136]），占表位置 4。逐个资源取其所在堆的分配句柄，填 `D3DDDICB_QUERYRESIDENCY`（`hResource` 为空、`NumAllocations` 为 1、`HandleList` 指向那个分配句柄、`pResidencyStatus` 指向一个局部变量），经 `pfnQueryResidencyCb` 查询（[SDK: um/d3dumddi.h:3472-3478]、[:4504]）。

| 回调的回答 `D3DDDI_RESIDENCYSTATUS` | 写进 `pStatus` 的 `DXGI_DDI_RESIDENCY` |
|---|---|
| `RESIDENTINGPUMEMORY`（1） | `FULLY_RESIDENT`（1） |
| `RESIDENTINSHAREDMEMORY`（2） | `RESIDENT_IN_SHARED_MEMORY`（2） |
| `NOTRESIDENT`（3） | `EVICTED_TO_DISK`（3） |
| 表外取值 | `EVICTED_TO_DISK`（3），并写一行原因 |

两侧三个取值的含义一一对应（[SDK: um/d3dumddi.h:3465-3470]、[SDK: um/dxgiddi.h:41-46]）。表外取值按"不在"回答：运行时会据此把资源重新变成驻留，比回一个无效值更不容易让应用停住 [推断]。

出参每次先清零，只写查到的项。没有分配的资源（句柄为空、没有建出、所在堆没有分配）按"不在"回答并写一行原因。回调失败时原样返回它的 `HRESULT`，其后的项保持 0：返回码已经说明这次查询没有做完，运行时不按剩下的项判定驻留。

`Resources` 为 0 时不调查询、回 `S_OK`；非 0 时 `pResources` 与 `pStatus` 都必须非空，任一为空回 `E_INVALIDARG`。

## 让出与收回

运行时用让出表示"这些资源暂时不用、可以把显存让给别的进程"，用收回表示"马上要用、请收回来"。DXGI 表上是四个入口：1.4 表的 `pfnOfferResources` 与 `pfnReclaimResources`，1.6.1 表的 `pfnOfferResources1`、`pfnReclaimResources` 与 `pfnReclaimResources1`（[SDK: um/dxgiddi.h:737-822]）。

做法分两步：先把 DXGI 的资源数组照原样换成资源对象的数组，再转交设备核心表的让出与收回实现（`d3d12_residency_offer_as` 与收回一侧的同名实现）。资源到所在堆的分配、去重、对象的拒绝、优先级的核对、BO 的已让出位与核心层回调都只在[让出与收回](../../memory/offer-reclaim/design.md)（`D12-MEM-OFFER`）一处；入口名作参数交下去，核心层写的原因行以 DXGI 的入口名开头，看得出调用来自哪张表的哪个入口。本模块只负责句柄解释、资源数组的检查与两边的参数形状不一致处的补齐。

| 对象 | 换成 | 说明 |
|---|---|---|
| `pResources[i]` | `D3D12DDI_HANDLE_AND_TYPE`（`Type` 为 `D3D12DDI_HT_0012_RESOURCE`，`Handle` 为句柄原值） | DXGI 句柄按本驱动 `struct d3d12_resource *` 解释；第 i 个对象就是第 i 个资源，核心层原因行里的对象序号即资源序号。资源换成所在堆的分配用核心层类型表的资源一行，同一个资源列出两次只交一次 |

参数检查与拒绝：

| 检查 | 不满足时返回 | 写出的字段与取值 |
|---|---|---|
| `pArgs` 非空 | `E_INVALIDARG` | — |
| `hDevice` 非空 | `E_INVALIDARG` | `Resources`、`Priority` |
| `Resources` 非 0 时 `pResources` 非空 | `E_INVALIDARG` | `Resources` |
| 对象数组的字节数不溢出 | `E_OUTOFMEMORY` | `Resources` |

其余检查由核心层的实现做，原因行以 DXGI 的入口名开头：让出的 `Priority` 在 1～4、每个资源句柄非空、每个资源已建出、每个资源有分配（[让出与收回](../../memory/offer-reclaim/design.md)）。

任一对象不合格就整批拒绝，核心层一次也不调。核心层与后端的失败码原样返回。

### 让出

`Priority` 是 `D3DDDI_OFFER_PRIORITY`：`NONE`（0）表示不让出，`LOW`（1）到 `AUTO`（4）是四个让出档位（[SDK: shared/d3dukmdt.h:493-500]）。0 与越界值由核心层的让出实现挡下并写原因，与 D3D 用户态驱动 `_OfferResources` 的取舍相同：越界值交给 VidMm 会回 `0xC000000D`，先挡下才能写出是哪个字段不对。

`pfnOfferResources1` 另收 `Flags`（`D3DDDI_OFFER_FLAGS`，[SDK: shared/d3dukmdt.h:1700-1711]）。位 0 是 `AllowDecommit`，其余 31 位保留。`AllowDecommit` 让 VidMm 丢掉分配的内容、把提交退回未提交状态；本驱动的让出经运行时的核心层回调，让出的是 BO 的 CPU 映射与驻留记账，没有这一步，因此这一位只进日志、不改做法。保留位非零时照样收下：头文件把他位标为保留，但没有依据说明运行时不会置位。

### 收回

DXGI 的两个收回入口只有资源数组、结果数组与资源数三项（[SDK: um/dxgiddi.h:292-297]、[:609-616]），没有分页队列，也没有交还分页栅栏值的出参。设备核心表的 `pfnReclaimResources` 用的 `pfnReclaimAllocations2Cb` 要一个分页队列（参数标 `_In_`，[SDK: um/d3d12umddi.h:2542-2545]），回 `E_PENDING` 时调用方须等分页栅栏值之后才能使用内容；DXGI 这条路径两者都给不出。因此 DXGI 的收回经设备核心表一侧的同步实现 `d3d12_residency_reclaim_sync`，调内核回调表（`pKTCallbacks`）的 `pfnReclaimAllocationsCb`：`D3DDDICB_RECLAIMALLOCATIONS` 只有句柄表、丢弃结果与分配数，没有分页队列与栅栏值，回调返回时收回已经完成（[SDK: um/d3dumddi.h:3736-3742]、[:4525]）。对象换算、去重、拒绝与 BO 和堆的已让出位与 `pfnReclaimResources` 是同一份实现，只是调的回调不同。

| 回调的返回 | 处理 |
|---|---|
| 成功码 | 清 BO 与堆的已让出位，按去重的对应关系写结果数组 |
| `E_PENDING` | 按失败处理：同步回调没有分页栅栏值，调用方无从等待；不写结果、不清已让出位，原样返回。kmod 的回调传输对这个回调的 `E_PENDING` 同样按失败处理 |
| 其余失败码 | 不写结果、不清已让出位，原样返回 |
| 回调表没有 `pfnReclaimAllocationsCb` | 写原因回 `E_FAIL`，不退到带分页队列的回调 |

DXGI 的结果数组可选；为空时入口用一块临时数组接住，收回照样做。

结果逐对象回填，按去重后的对应关系复制（重复的资源得到同一个结果）：

| 表 | 结果数组 | 写出的取值 |
|---|---|---|
| 1.4 | `BOOL *pDiscarded` | `TRUE`（内容已丢弃）或 `FALSE` |
| 1.6.1 | `D3DDDI_RECLAIM_RESULT *pResults` | `DISCARDED`（1）或 `OK`（0）（[SDK: shared/d3dukmdt.h:1718-1723]） |

`NOT_COMMITTED`（2）不写：本驱动的分配都建在 VidMm 上、一直是已提交状态。回调返回成功码时才写结果数组，失败时不改结果，返回它的 `HRESULT`：内容是否已换入不确定，写一个结果会让应用以为内容完好。

`Resources` 为 0 时不交核心层、回 `S_OK`。

## 命令列表的 Blt

命令列表表下标 18 的 `pfnBlt` 把源资源一个子资源里的矩形写进目的资源一个子资源里的矩形。它不在 DXGI 表上，但同属呈现区：由 `d3d12_present_area.c` 装上，实现是 `d3d12_present.c` 的 `d3d12_present_blt`。D3D12 API 没有对应的方法，这一项是运行时为交换链内部使用的 DDI；D3D11On12 的 DXGI 一侧 `Device::BltImpl` 是同类的上层用法 `[参考: ext-src\D3D11On12\src\present.cpp:191]`。

### 原型与字段

```c
typedef VOID ( APIENTRY* PFND3D12DDI_BLT ) ( D3D12DDI_HCOMMANDLIST, _In_ CONST D3D12DDIARG_BLT* );
```

`[SDK: um/d3d12umddi.h:1790]`；结构 `D3D12DDIARG_BLT` 在 `[SDK: um/d3d12umddi.h:1606-1622]`：

| 字段 | 类型 | 含义 |
|---|---|---|
| `hDstResource`、`DstSubresource` | `D3D12DDI_HRESOURCE`、`UINT` | 目的资源与子资源下标 |
| `DstLeft`、`DstTop`、`DstRight`、`DstBottom` | `UINT` | 目的矩形，右边与下边不含 |
| `hSrcResource`、`SrcSubresource` | `D3D12DDI_HRESOURCE`、`UINT` | 源资源与子资源下标 |
| `SrcLeft`、`SrcTop`、`SrcRight`、`SrcBottom` | `UINT` | 源矩形，右边与下边不含 |
| `Flags` | `DXGI_DDI_ARG_BLT_FLAGS` | 联合：位 `Resolve`（0x1）、`Convert`（0x2）、`Stretch`（0x4）、`Present`（0x8），其余 28 位保留，整值 `Value` `[SDK: um/dxgiddi.h:228-242]` |
| `Rotate` | `DXGI_DDI_MODE_ROTATION` | `UNSPECIFIED`（0）、`IDENTITY`（1）、`ROTATE90`（2）、`ROTATE180`（3）、`ROTATE270`（4）`[SDK: um/dxgiddi.h:177-181]` |

DDI 说明页只有用途一句（"The Blt function copies the contents of a source surface to a destination surface."）与两个参数的说明，Remarks 为空，没有判定规则 `[参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3d12umddi\nc-d3d12umddi-pfnd3d12ddi_blt.md]`；`D3D12DDIARG_BLT` 与两个 `dxgiddi` 类型没有说明页。下面的判定规则因此由本驱动按 Vulkan 的有效性要求与参考实现定出。

### 三条路与判定次序

入口先核 `pArgs` 非空，写关键行，经命令列表的公共解析取设备与命令缓冲（Bundle 与已关闭的列表在那里被拒；开着的渲染通道在这里结束，待清在这里兑现），再核两端句柄：句柄为空、对象没有建出、不是一维、二维或三维纹理，或没有后端图像时拒绝。两端通过后由纯函数 `d3d12_present_rules.h` 的 `d3d12_present_blt_plan_make` 按下面的次序判定，先命中的一条决定结果：

1. 旋转不是 `UNSPECIFIED` 或 `IDENTITY` → 拒绝（`blt rotation`）。
2. `Flags.Value` 的保留位（`~0xF`）非 0 → 拒绝（`blt reserved flags`）。
3. 任一端不是二维纹理 → 拒绝（`blt dimension`）。
4. 两端子资源下标拆成平面、mip 与层（`d3d12_tcopy_rules.h` 的 `d3d12_tcopy_subresource_plan`），下标越界或描述的 mip 级数、层数、平面数为 0 → 拒绝（`blt subresource`）。
5. 源矩形须左小于右、上小于下且落在源子资源的 mip 尺寸之内，否则拒绝（`blt source rect`）；目的同理（`blt destination rect`）。
6. 同一资源、同一子资源且两个矩形相交 → 拒绝（`blt overlap`）。
7. 源多采样、目的单采样：两个矩形尺寸不同，或两端格式不在同一格式族（不属于任何族时格式不同）→ 拒绝（`blt resolve with stretch or conversion`）；源格式是纯整数或不是颜色平面 → 拒绝（`blt resolve of an integer format`）；否则走**解析**。
8. 采样数不等的其余情形 → 拒绝（`blt sample count`）。两端都多采样时，同尺寸同格式走**拷贝**，否则同样拒绝。
9. 两端单采样、同尺寸同格式 → 走**拷贝**。
10. 其余走 **blit**：任一端不是颜色平面 → 拒绝（`blt depth stencil stretch or conversion`）；两端有一端是纯整数而两端的有符号与无符号类别不同 → 拒绝（`blt integer class mismatch`）；源没有 `BLIT_SRC` 特性 → 拒绝（`blt source format cannot be blitted`）；目的没有 `BLIT_DST` 特性 → 拒绝（`blt destination format cannot be blitted`）；源是整数格式时用点采样，否则用线性过滤；要线性而源没有 `SAMPLED_IMAGE_FILTER_LINEAR` 特性时降为点采样。

三条路落到后端表的三项，区域都只有一个、层数 1、z 取 0 与 1：

| 路 | 后端表项 | 区域 |
|---|---|---|
| 拷贝 | "绘制"一节的 `cmd_copy_image` | 两端子资源，偏移取两个矩形的左上角，尺寸取源矩形的宽高 |
| blit | "呈现"一节的 `cmd_blit_image` | 两端子资源与两个矩形的角点，加过滤方式 |
| 解析 | "绘制"一节的 `cmd_resolve_image` | 子资源、偏移与尺寸同拷贝；方式 `AVERAGE`，模板方式 `NONE`，转换位 0 |

### Vulkan 的有效性规则

blit 一路落到 `vkCmdBlitImage2`，格式与特性的规则照 Vulkan 的有效用法 `[参考: ext-src\vulkan-docs\chapters\commonvalidity\blit_image_common.adoc]`。这份文件在 `vkCmdBlitImage` 与 `VkBlitImageInfo2` 两个 refpage 下各被引用一次，VUID 的全名是 `VUID-vkCmdBlitImage-*` 或 `VUID-VkBlitImageInfo2-*`，下表只写后缀：

| 规则 | VUID 后缀 | 本驱动的做法 |
|---|---|---|
| 同一图像时源与目的区域不得重叠 | `pRegions-00217`（第 7 行） | 判定第 6 步拒绝；拷贝与解析同样不收重叠 |
| 深度模板格式两端须完全相同，且只能用 `VK_FILTER_NEAREST` | `srcImage-00231`、`srcImage-00232`（第 88、98 行） | 更严：深度模板一律不走 blit，同格式同尺寸的走拷贝，其余拒绝 |
| 有符号整数的另一端也须是有符号整数，无符号同理 | `srcImage-00229`、`srcImage-00230`（第 80、84 行） | 判定第 10 步的类别核对 |
| 两端都须单采样 | `srcImage-00233`、`dstImage-00234`（第 101、104 行） | 多采样只走拷贝或解析，不走 blit |
| 源格式须有 `BLIT_SRC`，目的须有 `BLIT_DST`；线性过滤要求源有 `SAMPLED_IMAGE_FILTER_LINEAR` | `srcImage-01999`、`dstImage-02000`、`filter-02001`（第 11、50、107 行） | 缺前两位时拒绝；缺线性过滤位时降为点采样。整数格式没有线性过滤特性，因此整数一律点采样 |

PanVK 一侧的 blit 入口只核对象非空、布局、子资源范围、矩形落在 mip 尺寸之内与过滤方式的取值（[内部接口的设计](../../backend/internal-api/design.md)的"呈现一节"），上表的规则都在前端核对。

### 特性位的取法

三个特性位与 `VkFormatFeatureFlags2` 同值：`BLIT_SRC` 是 0x400，`BLIT_DST` 是 0x800，`SAMPLED_IMAGE_FILTER_LINEAR` 是 0x1000（`d3d12_present_rules.h` 的 `D3D12_PRESENT_BLT_FEATURE_*`）。`d3d12_present.c` 的 `present_blt_features` 按下面的次序取一端的特性位：

- pipe 格式取 `d3d12_format_resource_pipe(Format, 描述带 DEPTH_STENCIL 标志)`，与建图像用的同一个。
- 经后端表纹理一节的 `format_features` 查这个格式的三组特性位；纹理选中的布局是线性（`D3D12_IMAGE_LAYOUT_LINEAR`）时取 `linear_tiling`，否则取 `optimal_tiling`。
- 后端没有这一项或查询失败时记 0，blit 一路随之按"格式不能 blit"拒绝。

### 旋转只收 0 与 1

`UNSPECIFIED`（0）与 `IDENTITY`（1）都表示不旋转：D3D 用户态驱动的 `BltCommon`（上游原件中为 `_Blt`）同样把这两个取值都收下，其余回"不支持" `[参考: mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/DxgiFns.cpp:1416-1418]`。90°、180° 与 270° 三种旋转与表外取值拒绝：后端的拷贝、blit 与解析三项都没有旋转这一维。

### 拒绝与错误回报

全部拒绝（`pArgs` 为空、两端资源不合要求、判定拒绝）都写一行原因并调 `d3d12_cmd_list_backend_failed(hCommandList, E_INVALIDARG)`：命令列表进入出错态，经运行时的 `pfnSetCommandListErrorCb` 报一次，与 `pfnPresent` 的参数错误同一做法。后端缺这一项报 `E_FAIL`，后端失败报后端回的 `HRESULT`。原因行写两端的资源、格式、采样数、子资源、矩形、特性位，以及 `Flags` 与 `Rotate`，同一原因只写第一次。

### 提示位不参与判定

路径按两端资源的实际属性（采样数、格式、矩形尺寸）判，`Flags` 的 `Resolve`、`Convert`、`Stretch`、`Present` 四位不参与判定，只核保留位为 0。运行时给的提示位与实际属性矛盾时以实际属性为准 `[推断：DDI 头与说明页都没有写提示位与实际属性冲突时的规则]`。

### 日志

| 行（原文） | 时机 |
|---|---|
| `pfnBlt: command list <p>: hSrcResource=<p> SrcSubresource=<u> src=[<l>,<t>,<r>,<b>] hDstResource=<p> DstSubresource=<u> dst=[<l>,<t>,<r>,<b>] Flags=0x<x> Rotate=<u>` | 关键行：每个进程第一次调用，之后只在详细开关下写 |
| `pfnBlt: invalid argument: pArgs is NULL (field pArgs), command list <p>, the blt is not recorded, report E_INVALIDARG (0x80070057)` | `pArgs` 为空，只写第一次 |
| `pfnBlt: invalid argument: <source 或 destination> resource <p> is not a created texture (field h<Src 或 Dst>Resource), command list <p>, the blt is not recorded, report E_INVALIDARG (0x80070057)` | 一端句柄不合要求，每端只写第一次 |
| `pfnBlt: <原因>: source <p> format=<u> samples=<u> subresource=<u> rect=[<l>,<t>,<r>,<b>] features=0x<llx>, destination <p> format=<u> samples=<u> subresource=<u> rect=[<l>,<t>,<r>,<b>] features=0x<llx>, Flags=0x<x> Rotate=<u>, command list <p>, the blt is not recorded, report E_INVALIDARG (0x80070057)` | 判定拒绝；`<原因>` 是上面判定次序里括号中的 14 个短语之一（`d3d12_present_blt_error_name`），每个原因只写第一次 |
| `pfnBlt: source format <u> has no linear filter feature (features 0x<llx>), the stretch uses point sampling` | 线性过滤降为点采样，只写第一次 |
| `pfnBlt: this build has no <cmd_copy_image、cmd_blit_image 或 cmd_resolve_image> backend, the blt on command list <p> is not recorded, report E_FAIL (0x80004005)` | 后端缺项，只写第一次 |
| `pfnBlt: command list <p>: backend <项名> returned HRESULT 0x<8 位>, the blt is not recorded` | 后端失败，只写第一次 |
| `pfnBlt: command list <p>: <copy、blit 或 resolve> recorded: source <p> subresource <u>, destination <p> subresource <u>, filter <u>` | 录成，详细开关下写 |

公共解析对 Bundle 与已关闭列表写的原因行以入口名 `pfnBlt` 开头，行文见[命令列表](../../commands/command-lists/README.md)。

## D3D12 不经过的入口

八个入口写原因回 `DXGI_DDI_ERR_UNSUPPORTED`（0x887B0002，[SDK: shared/winerror.h:59351]）。原因行写入口名、`hDevice` 与去向 "D3D12 presents through the command list pfnPresent"，每个入口只写第一次。

| 表位置 | 1.4 表 | 1.6.1 表 | 不经过的理由 |
|---|---|---|---|
| 0 | `pfnPresent` | `pfnPresent` | D3D12 的呈现经命令列表表的 `pfnPresent`（[flip 呈现](../flip-present/README.md)），这一项的参数里没有命令队列，驱动无从决定上下文 [推断] |
| 5 | `pfnRotateResourceIdentities` | `pfnRotateResourceIdentities` | D3D12 的交换链只有翻页模型、按下标取缓冲，不轮换资源身份 [推断] |
| 6 | `pfnBlt` | `pfnBlt` | 同 `pfnPresent`：D3D12 的 Blt 经命令列表表的 `pfnBlt`，见上面的"命令列表的 Blt" |
| 7 | `pfnResolveSharedResource` | `pfnResolveSharedResource` | 共享资源的解析在 D3D12 经命令列表的解码与拷贝，DXGI 这一项在打开共享资源之后由 D3D11 运行时调用 |
| 8 | `pfnBlt1` | `pfnBlt1` | 同 `pfnBlt` |
| 14 | `pfnPresentMultiplaneOverlay` | `pfnPresentMultiplaneOverlay` | 多平面叠加的呈现在 D3D12 也经命令列表的 `pfnPresent`；这一项没有命令队列 |
| 16 | `pfnPresent1` | `pfnPresent1` | 同 `pfnPresent`；1.6.1 表另收旋转提示 |
| 20 | `pfnPresentMultiplaneOverlay1` | `pfnPresentMultiplaneOverlay1` | 同 `pfnPresentMultiplaneOverlay` |

日志显示运行时调用其中任何一项时，说明 D3D12 下确实经过这条路径，需要按命令列表那一侧实现。

## 多平面能力

三个叠加入口占表位置 11、12 与 19（[SDK: um/dxgiddi.h:737-760]），1.4 与 1.6.1 两版表同名同原型，共用一个实现。

| 入口 | 回答 |
|---|---|
| `pfnGetMultiplaneOverlayCaps` | 查询内核 `D3DKMTGetMultiPlaneOverlayCaps`，报 `min(MaxPlanes, MaxRGBPlanes)`（上限 8）与 1 个能力组；取不到内核回答时报 0 个平面、0 个能力组，写原因、缺的导出名与 NTSTATUS |
| `pfnGetMultiplaneOverlayGroupCaps` | 与能力查询共用同一次内核查询与同一份折算（`pan_wddm_display.h` 的 `pan_wddm_mpo_group_caps_for`）：组 0 回平面数、内核的两个倍率与按 SDK 头换算的能力位；组号不小于 1、内核查询失败或内核报 0 个 RGB 平面时出参全写 0 并写原因 |
| `pfnCheckMultiplaneOverlayColorSpaceSupport` | `Supported=FALSE` 并写一行原因 |

- 适配器与显示源的取法、平面数的折法、内核入口按名字从 gdi32 取的四个导出、源号范围，以及取不到内核回答的每种情形写哪些字段，都在[直接翻转与多平面能力](../direct-flip/design.md)的"多平面能力"。
- 三个入口的入参 `hDevice` 只进日志、不解引用设备对象：答案只与显示源、内核开关与硬件有关。
- `pfnCheckMultiplaneOverlaySupport` 只在 DXGI 1.2 表上；1.3 表起那一槽改成保留项（[SDK: um/dxgiddi.h:710-730]），本驱动要填的两版表里没有逐平面核对这一项。逐平面核对由内核在叠加翻页时做（[多平面叠加的能力与核对](../../../display/mpo/caps-check/README.md)）。
- 叠加呈现（`pfnPresentMultiplaneOverlay` 与 `pfnPresentMultiplaneOverlay1`）仍在不经过的八项里回"不支持"：D3D12 的呈现经命令列表表的 `pfnPresent`。

## 设备已移除

本表的入口不另判设备是否已移除，也不回 `D3DDDIERR_DEVICEREMOVED`。设备建成之后后端一直在，"后端不在"不是一个能出现的状态；真正的移除在提交失败时经 `pfnSetErrorCb` 上报（[队列的提交](../../queues/submission/design.md)），驱动没有把它锁存成设备级标志。这不会掩盖移除：设备移除之后，各入口调的运行时回调（`pfnSetDisplayModeCb`、`pfnSetPriorityCb`、`pfnQueryResidencyCb` 与让出、收回的回调）自己返回失败码，入口原样返回。

D3D 用户态驱动按真实的 `DeviceLost` 标志判。本驱动要照这样做，须在上报处锁存一个设备级标志，由 DXGI 表与核心表共用，不在 DXGI 表另立判据。

设备句柄为空是调用错误，回 `E_INVALIDARG`。

## 句柄

入参的 `hDevice` 是 `DXGI_DDI_HDEVICE`，类型是 `UINT_PTR`（[SDK: um/dxgiddi.h:37]），不是 D3D 用户态驱动的 DXGI 句柄。D3D12 的 DXGI 表由 D3D12 运行时调用，句柄按本驱动设备与资源对象的指针解释 [推断]。

纯回答的三项与三个多平面叠加入口不解引用设备对象，只把句柄原值写进关键行，上板按这一行核实运行时交来的句柄与 D3D12 的句柄相同。其余入口必须解引用：设备句柄给出内核回调表、运行时设备句柄与后端，资源句柄给出可显示计划、所在堆的分配句柄与所在的堆。两个句柄为空时都写原因回 `E_INVALIDARG`，不猜一个对象去读。

## 日志

| 入口 | 行 | 时机 |
|---|---|---|
| `pfnGetGammaCaps` | `pfnGetGammaCaps: ScaleAndOffsetSupported=<u> MinConvertedValue=<g> MaxConvertedValue=<g> NumGammaControlPoints=<u> ControlPointPositions=<u> at i/<u>, hDevice=<p>` | 每个进程第一次调用 |
| `pfnCheckPresentDurationSupport` | `pfnCheckPresentDurationSupport #<n>: VidPnSourceId=<u> DesiredPresentDuration=<u> -> ClosestSmallerDuration=<u> ClosestLargerDuration=<u> reason=<原因串> nt=0x<x> status=0x<x> hDevice=<p>` | 前 3 次全写，之后每 256 次一行 |
| `pfnTrimResidencySet` | `pfnTrimResidencySet: accepted, no residency set is tracked by the driver and nothing is evicted; TrimFlags=0x<x> PeriodicTrim=<u> RestartPeriodicTrim=<u> TrimToBudget=<u> Reserved=0x<x> NumBytesToTrim=<llu> hDevice=<p>` | 每个进程第一次调用 |
| `pfnSetDisplayMode` | `pfnSetDisplayMode: resource <p> is set for scanning: hPrimaryAllocation=0x<x> PrivateDriverFormatAttribute=0x<x> SubResourceIndex=<u> hRTDevice=<p>` | 前 8 次成功时 |
| `pfnSetDisplayMode` | `pfnSetDisplayMode: pfnSetDisplayModeCb failed: device <p> resource <p> hPrimaryAllocation=0x<x> PrivateDriverFormatAttribute=0x<x>, callback HRESULT 0x<x> is returned as is` | 前 8 次回调失败时 |
| `pfnSetResourcePriority` | `pfnSetResourcePriority: resource <p>: hAllocation=0x<x> Priority=<u>, hRTDevice=<p>` | 前 8 次成功时 |
| `pfnSetResourcePriority` | `pfnSetResourcePriority: pfnSetPriorityCb failed: device <p> resource <p> hAllocation=0x<x> Priority=<u>, callback HRESULT 0x<x> is returned as is` | 前 8 次回调失败时 |
| `pfnQueryResourceResidency` | `pfnQueryResourceResidency: <n> resource(s) queried: status[0]=<u> status[<n-1>]=<u> hRTDevice=<p>` | 前 8 次成功时 |
| `pfnQueryResourceResidency` | `pfnQueryResourceResidency: pfnQueryResidencyCb failed on resource <u>: device <p> hAllocation=0x<x>, callback HRESULT 0x<x> is returned as is, the remaining <n> resource(s) are not queried` | 前 8 次回调失败时 |
| `pfnQueryResourceResidency` | `pfnQueryResourceResidency: pfnQueryResidencyCb answered D3DDDI_RESIDENCYSTATUS <u> for resource <u> (hAllocation=0x<x>), which is not one of the three values; it is answered as not resident (field pResidencyStatus)` | 每个进程第一次 |
| `pfnOfferResources1` | `pfnOfferResources1: Flags=0x<x> (field Flags) AllowDecommit=<u> Reserved=0x<x>: the offer runs through the runtime core layer without the decommit step, the flags do not change it; Resources=<u> Priority=<u> hDevice=<p>` | 每个进程第一次调用 |
| `pfnReclaimResources`、`pfnReclaimResources1` | `pfnReclaimResources: <n> resource(s) reclaimed as their heaps through pfnReclaimAllocationsCb (synchronous, no paging fence), discarded=<u>, hDevice=<p>` | 每个进程第一次收回成功时 |
| `pfnReclaimResources`、`pfnReclaimResources1` | `pfnReclaimResources: pfnReclaimAllocationsCb failed for <n> allocations (HRESULT 0x<x>), the BOs stay offered, return 0x<x>` | 每个进程第一次回调失败时（含 `E_PENDING`） |
| 让出与收回的四个入口 | `pfnOfferResources1: invalid argument: Priority=<u>, the accepted range is D3DDDI_OFFER_PRIORITY_LOW (1) to D3DDDI_OFFER_PRIORITY_AUTO (4) ...`、`pfnReclaimResources: invalid argument: object <u> Type=<u> (resource) handle=<p> has not been created ...` 等（行首是 DXGI 的入口名，后两类由核心层的实现写出） | 资源数非 0 而数组为空、对象数组溢出、设备句柄为空；优先级越界、资源句柄为空、资源没有建出、资源没有分配；每个进程第一次，同一原因只写第一次 |
| 八个不经过的入口 | `pfnPresent: unsupported: hDevice=<p>, D3D12 presents through the command list pfnPresent, return DXGI_DDI_ERR_UNSUPPORTED (0x887b0002)` | 每个入口每个进程第一次 |
| `pfnGetMultiplaneOverlayCaps` | `pfnGetMultiplaneOverlayCaps: kernel max_planes=<u> max_rgb=<u> max_yuv=<u> overlay_caps=0x<x> stretch=<g> shrink=<g> -> MaxPlanes=<u> NumCapabilityGroups=<u> adapter sources=<u> VidPnSourceId=<u> hDevice=<p> (nt=0x<x>)` | 前 8 次回答成功时 |
| `pfnGetMultiplaneOverlayCaps` | `pfnGetMultiplaneOverlayCaps: reporting 0 planes: <原因> (nt=0x<x> …)` | 缺导出、枚举不到适配器、源号越界、打开适配器失败与内核查询失败各一次 |
| `pfnGetMultiplaneOverlayGroupCaps` | `pfnGetMultiplaneOverlayGroupCaps: kernel overlay_caps=0x<x> stretch=<g> shrink=<g> -> GroupIndex=<u> NumPlanes=<u> OverlayCaps=0x<x> StereoCaps=0x<x> VidPnSourceId=<u> hDevice=<p>` | 前 8 次回答成功时 |
| `pfnGetMultiplaneOverlayGroupCaps` | 内核查询的各种情形同能力查询（`reporting 0 planes: <原因>`）；另有 `0 planes: GroupIndex=<u> (field GroupIndex) is not below NumCapabilityGroups=1 …` 与 `0 planes: the kernel reports max_planes=<u> max_rgb=<u>, so there is no capability group …` | 每种原因每个进程第一次 |
| `pfnCheckMultiplaneOverlayColorSpaceSupport` | `pfnCheckMultiplaneOverlayColorSpaceSupport: unsupported: Format=<u> ColorSpace=<u> (field ColorSpace): … Supported is written FALSE (VidPnSourceId=<u> hDevice=<p>)` | 每个进程第一次调用 |
| 各入口的拒绝行 | `pfnSetDisplayMode: hResource is NULL (field hResource), SubResourceIndex=<u>, return E_INVALIDARG (0x80070057)` 等 | 入参或输出参数为空与拒绝时；每个进程第一次，同一原因只写第一次 |

日志按"只写一次再计数"：纯回答的三项每个进程第一次调用时写出取值行；显示模式、优先级与驻留的成功行与回调失败行前 8 次写全文（不同的回调返回值都要在板上看得到），之后只计数。让出与收回的拒绝行按入口分开计数；收回成功行带丢弃的个数与丢掉的栅栏值，供上板核对核心层真的回了 `S_OK`。多平面能力的三个入口里，能力查询与组能力的回答行各前 8 次写全文，五种取不到的情形各写一次原因，组能力另有组号越界与没有能力组两种原因各写一次，颜色空间核对写一行。计数汇总由 `CloseAdapter` 写出。拒绝行与原因行都带对象、字段名与取值。

## 待开发板确认

- 运行时在 D3D12 下会不会调用这十三项与那八个不经过的入口。开发板实测运行时在建交换链缓冲失败之前没有要 DXGI 表，取回的三张表里也没有 DXGI 表；上板打开详细日志后按上面的关键行核实，调用时把首次的句柄取值写进 `platform.md`。
- `pfnTrimResidencySet` 是否被调用，以及 `TrimFlags` 的实际取值。没有调用时这一项保持"收下不做事"；调用时按行里的三个位核对运行时的请求。
- `pfnCheckPresentDurationSupport` 的 `VidPnSourceId`、`DesiredPresentDuration` 与内核回的 `reason`。原因串是 `ok` 时内核给了可达时长；是 `target not capable` 一类时说明本源的链路不支持可变刷新率，答案仍是两个最接近的时长都为 0。运行时在 D3D12 下不调用这一项时，日志里没有这一行。
- `pfnSetDisplayMode` 的 `SubResourceIndex` 与 `PrivateDriverFormatAttribute`。前者非 0 说明运行时不按"一个资源一条分配"的约定调用；后者由内核写回，非 0 时说明内核认了一个私有格式属性 [推断]。同一时刻看内核日志有没有对应的 `SetVidPnSourceAddress`。
- `pfnSetResourcePriority` 的 `Priority` 实际取值，按成功行的 `Priority=` 核对是否为五档之一。
- `pfnQueryResourceResidency` 的调用时机与回调的回答。三个取值以外出现时按上面那一行核对内核一侧的驻留状态。
- 让出与收回的实际入口与 `Priority`、`Flags` 取值。1.6.1 表上运行时用 `pfnOfferResources1` 还是 `pfnOfferResources`、`AllowDecommit` 会不会置位，都以上板的第一行为准。
- WDDM 2.x 下 dxgkrnl 是否仍受理同步的 `pfnReclaimAllocationsCb`。上板看收回成功行 `reclaimed as their heaps through pfnReclaimAllocationsCb` 与失败行 `pfnReclaimAllocationsCb failed for … (HRESULT 0x…)` 中出现哪一行；只出现失败行时，改用 kmod 虚拟地址空间的分页队列（`hPagingQueue`）经 `pfnReclaimAllocations2Cb` 收回，并在 CPU 一侧等到分页栅栏值再返回。
- 多平面能力的三个入口会不会被调用，以及 `VidPnSourceId` 的实际取值。开发板实测运行时到建交换链缓冲失败为止没有要 DXGI 表；上板按 `pfnGetMultiplaneOverlayCaps` 的回答行与原因行核实，第一次调用时把 `hDevice` 与源号记下来。
- 内核在 `Mpo` 缺省 1 时对两个显示源各报几个平面。开发板实测取到的注册值里没有 `Mpo`（缺省 1），能力查询的实际回答在第一次上板时按 `kernel max_planes=` 行核对。
- `pfnGetMultiplaneOverlayGroupCaps` 会不会被调用。D3D 用户态驱动的开发板日志里没有这一行；本驱动的两版表都装了它，被调用时按行里的组号与源号核对。
- 运行时是否调用命令列表的 `pfnBlt`。在开发板上运行 `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -present`（等级缺省上限就是 11_0，也满足 `-present` 要的 11_0；命令里的开关只作上限，与缺省相同）。这一组有可见画面：固定底色的窗口，每帧整清同一底色，在固定的一行画一个移动的 32×32 绿色方块，不闪烁（见[图形探针](../../testing/probe-graphics/README.md)）。运行期间看驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log` 里有没有关键行 `pfnBlt: command list`。没有时记"运行时没有调用命令列表的 pfnBlt"，只保留同尺寸拷贝一路的另一种处理另行决定。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 六项与 DXGI 表的其余项都装在 `d3d12_present_area.c`，入口实现在 `d3d12_dxgi.c` | 区的填表与入口的实现分开，填表一眼能看出装了哪些项；入口实现在同一个文件里按入口分函数 | 把实现写进填表函数；每个入口一个文件 | — |
| 取值与标志位换算放在纯函数头 `d3d12_present_rules.h` | 纯函数不写日志、不读模块状态，x64 档在电脑上直接单测；规则与 D3D 用户态驱动的同名规则逐值对照 | 把取值写进入口函数，靠调用入口来测 | — |
| 伽马能力的点数与位置在编译期核对系统的数组容量 | 点数写错时越界写运行时给的数组；编译期核对让差异在构建时暴露 | 运行时判断容量，越界时截断 | [SDK: shared/dxgitype.h:50-57] |
| 自定义呈现时长的答案取自内核 | 时序与链路能力只在 GPU 内核驱动里，用户态只有源号与请求的时长；两个回答都由内核算，取不到时写 0 是运行时约定的"不支持" | 在用户态按显示器刷新率猜一个档；把请求的时长原样回填（运行时会以为驱动支持并据此排帧） | [SDK: um/dxgiddi.h:492-499] |
| 驻留集修剪收下不做事 | D3D12 的驻留由应用管理，驱动没有驻留集；返回不支持会改变运行的路径 | 回 `DXGI_DDI_ERR_UNSUPPORTED` | [推断] |
| 修剪标志的保留位非零时照样收下 | 没有依据说明保留位不会出现；拒绝会改变运行的路径，日志里写出取值即可查明 | 保留位非零时回 `E_INVALIDARG` | [SDK: shared/d3dukmdt.h:1505-1523]；[推断] |
| 纯回答的三项与三个多平面叠加入口只把句柄写进日志、不解引用 | D3D12 的 DXGI 表由 D3D12 运行时调用，句柄的取值没有资料；先按原值核实再决定用法 | 直接按设备对象指针解引用（句柄不对时会访问无效内存） | [推断] |
| 显示模式按资源对象与所在堆判，不用参数里没有的显示源号 | D3D12 的 DDI 只有资源与子资源两项；扫描的分配就是资源所在堆的那一条 | 按 `DXGI_DDI_ARG_SETDISPLAYMODE` 里不存在的字段猜一个显示源 | [SDK: um/dxgiddi.h:116-121] |
| 显示模式的拒绝分两个码 | 资源为空与对象没有建出是调用错误；取不到可扫描的分配是这条路径办不到，两者让运行时走的路不同 | 一律回 `E_INVALIDARG` | [SDK: um/d3dumddi.h:3500-3504] |
| 资源优先级原样交出 | `DXGI_RESOURCE_PRIORITY_*` 与 `D3DDDI_ALLOCATIONPRIORITY_*` 是同一组数 | 把取值夹到某个范围，或另做换算 | [SDK: shared/dxgi.h:240-248]；[SDK: shared/d3dukmdt.h:2077-2081] |
| 驻留的表外取值按"不在"回答 | 回一个无效值会让运行时按未定义的状态处理；按"不在"会让它把资源重新变成驻留 | 写 0 或原样回表外取值 | [SDK: um/dxgiddi.h:41-46]；[推断] |
| 不另判设备已移除 | 设备建成之后后端一直在，"后端不在"造不出来；移除之后运行时的回调自己返回失败码，入口原样返回 | 以"后端不在"判移除（死代码）；在 DXGI 表另立一个移除标志（应在上报处锁存、与核心表共用） | [SDK: um/d3dumddi.h:4716-4723] |
| 让出与收回把资源照原样作资源对象交给核心表的实现，入口名作参数 | 资源到分配的换算、去重、对象与优先级的核对、BO 的已让出位与失败回滚只在[让出与收回](../../memory/offer-reclaim/design.md)一处；入口名交下去后原因行看得出来源 | 在 DXGI 入口里先把资源换成堆、另核一遍优先级（两份规则，原因行署名核心入口） | [SDK: um/d3d12umddi.h:534-554] |
| 让出的 0 与越界优先级由核心层的实现挡下 | 越界值交给 VidMm 只回一个错误码，写不出是哪个字段不对；与 D3D 用户态驱动 `_OfferResources` 的取舍相同 | 原样交给运行时，靠 VidMm 拒绝 | [SDK: shared/d3dukmdt.h:493-500] |
| `AllowDecommit` 只进日志 | 本驱动的让出经运行时的核心层回调，没有把提交退回未提交状态这一步；按位改做法会与回调的实际行为不符 | 按这一位跳过让出 | [SDK: shared/d3dukmdt.h:1700-1711]；[推断] |
| 收回走同步的 `pfnReclaimAllocationsCb` | DXGI 表没有分页队列，也不能把分页栅栏值交还调用方；同步回调两者都不要，返回时内容已经换入 | 给 `pfnReclaimAllocations2Cb` 填空的分页队列（参数标 `_In_`；回 `E_PENDING` 时栅栏值被丢，内容可能尚未调入就被使用） | [SDK: um/d3d12umddi.h:2542-2545]；[SDK: um/d3dumddi.h:3736-3742] |
| 收回的结果只在回调成功时写 | 失败时内容是否已换入不确定；写一个结果会让应用以为内容完好 | 失败时按上一次的结果或全 `FALSE` 填写 | [让出与收回](../../memory/offer-reclaim/design.md) |
| 八个不经过的入口写原因回"不支持" | D3D12 的呈现与 Blt 经命令列表表的两项，DXGI 表的这些入口没有命令队列可以决定上下文；上板以日志核实运行时不调用 | 照 D3D 用户态驱动实现（要另找上下文与渲染上下文） | [推断] |
| 命令列表 Blt 的路径按两端资源的实际属性分派，不按 `Flags` 的提示位 | 采样数、格式与矩形尺寸决定后端能录哪一种命令；提示位与实际属性矛盾时按提示位走会录出无效的命令 | 按 `Resolve`、`Convert`、`Stretch` 位选路，或提示位与属性不符时拒绝 | DDI 头与说明页没有冲突时的规则 `[推断]` |
| 命令列表 Blt 的源格式没有线性过滤特性时降为点采样 | 拉伸结果仍正确，只是不平滑，比拒绝更接近应用的意图；线性过滤缺特性时按 `filter-02001` 不能交给 Vulkan | 拒绝这次 Blt | `[参考: ext-src\vulkan-docs\chapters\commonvalidity\blit_image_common.adoc:107]`；`[推断]` |
| 多平面能力的答案按内核回答、装在同一张 DXGI 表里 | 叠加能力在内核；运行时查的是 DXGI 表，装表的取舍在呈现区一处 | 另立一张表或另一个模块的入口 | [多平面叠加](../../../display/mpo/README.md) |
