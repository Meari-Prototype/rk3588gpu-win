# DRED 与页错误信息的设计

本文件写自动面包屑这一半：驱动只提供立即写入、节点与计数由运行时管理、探针怎样核对"最后完成的一项"。外部规则见 [device-removed/platform.md](../device-removed/platform.md) 的"应用经 API 看到什么"一节，测试见 [testing.md](testing.md)。

## 概述

DRED（Device Removed Extended Data）是应用在设备移除之后取回诊断数据的接口。本模块写其中的自动面包屑：运行时为每张图形命令列表记一条命令历史，设备移除被检出后经 `ID3D12DeviceRemovedExtendedData::GetAutoBreadcrumbsOutput` 交给应用，应用据此知道 GPU 卡在哪一项操作上。

驱动一侧没有登记节点、设置开关或写计数的入口。驱动能做的只有一件事：把命令流按录制次序执行完，其中包含运行时要求立即写入的 4 字节标记。因此本模块的"设计"只在两点上：立即写入怎样录，以及哪些事明确归运行时。

- 设置 DRED 的入口是 `D3D12GetDebugInterface`，由应用在建设备之前调用。说明页写 "You should configure all DRED settings before you create a Direct3D 12 device"（`nn-d3d12-id3d12deviceremovedextendeddatasettings.md` 第 51 行）。驱动不读也不写这些设置。
- 数据的读取入口是 `ID3D12DeviceRemovedExtendedData`，应用从设备上 `QueryInterface` 得到。设备未处于移除状态时 `GetAutoBreadcrumbsOutput` 返回 `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`（`0x887A0022`）；没有开启自动面包屑时返回 `DXGI_ERROR_UNSUPPORTED`（`nf-d3d12-id3d12deviceremovedextendeddata-getautobreadcrumbsoutput.md` 第 62 行）。

## 驱动只靠立即写入

`pfnWriteBufferImmediate`（`d3d12_cmd_copy.c` 的 `d3d12_cmd_list_write_buffer_immediate`）把每个参数写成一次 4 字节的缓冲写入，经后端表的 `cmd_update_buffer` 录进命令缓冲：

- 一次写 4 字节。目的只有 GPU 地址，经设备的地址查找表找到所在的缓冲与偏移；地址不在任何建出的缓冲里、或这 4 字节越过缓冲末尾时跳过这一项并写一行原因。
- 三个模式取自 `D3D12DDI_WRITEBUFFERIMMEDIATE_MODE_0032`：`DEFAULT`、`MARKER_IN`、`MARKER_OUT`。模式在三个取值之外时跳过这一项。`pModes` 为空时按 `DEFAULT`。
- `MARKER_OUT` 先录一条全局屏障再写：这一项之前的命令全部完成，写入对后续命令与 CPU 都可见。依据是这个模式的用途是标出一段命令的结束。
- `DEFAULT` 与 `MARKER_IN` 按录制次序写，不插屏障。
- Bundle 里的立即写入录成命令包，重放时经同一个入口逐条核对，与直接列表上的效果相同。

驱动不合并、不延迟这些写入：面包屑的粒度要与运行时记下的操作一一对应，合并之后"最后完成的一项"就对不上。后端表的 `cmd_update_buffer` 在录制时同步复制数据，调用返回之后参数数组归调用方。

## 面包屑由运行时插入与读回

| 谁做 | 做什么 |
|---|---|
| 运行时 | 为每张图形命令列表建一个 `D3D12_AUTO_BREADCRUMB_NODE`，记在与之关联的命令分配器里（`ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 50 行）。命令列表录制的每个操作在命令历史 `pCommandHistory` 里占一项，操作码取 `D3D12_AUTO_BREADCRUMB_OP`（`DISPATCH` 是 6，`COPYBUFFERREGION` 是 7，`RESOURCEBARRIER` 是 15） |
| 运行时 | 设备移除被检出后，把仍未完成的 GPU 工作所在命令列表的节点串成链表，经 `GetAutoBreadcrumbsOutput` 交出（同一说明页第 50 行）；`pCommandListDebugNameA` 与 `pCommandListDebugNameW` 是应用给命令列表起的名字的 ANSI 与宽字符两种形式，各自"若有"才填 |
| 运行时 | `*pLastBreadcrumbValue` 是已完成的面包屑条数；按说明，最后一个完成的操作在它的下标 `(*pLastBreadcrumbValue - 1)` 处（`ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 84 行） |
| 驱动 | 按录制次序执行命令流，包括驱动自己录的立即写入与运行时要求的标记；不建节点、不改计数、不读输出 |

- 因为计数与历史都由运行时维护，驱动一侧读不到"哪一项没完成"。驱动能查的只有设备的移除状态（[设备移除与恢复](../device-removed/README.md)）。因此本模块不提供自己的诊断接口。
- 驱动写出的立即写入来自应用经 `pfnWriteBufferImmediate` 交来的参数（`WriteBufferImmediate` 是应用可见的入口）。运行时按录制次序记录每项操作；驱动不另录面包屑。
- 名字与节点由运行时的分配器管：命令列表复位或释放之后，那一张列表的节点随之作废。驱动不看这些节点。
- 限制：承载面包屑的资源须位于系统内存，并在设备移除之后保留，运行时因此要求驱动支持 `D3D12_FEATURE_EXISTING_HEAPS`（[platform.md](platform.md)）。
- 已有堆的路径：运行时的自动面包屑缓冲与应用的 `ID3D12Device3::OpenExistingHeapFromAddress` 走同一个入口。运行时经 KMT 建一个类型为 `EXISTINGHEAP` 的标准分配，dxgkrnl 先以 GDI 表面、子类型 7（`TEXTURE_CROSSADAPTER`）、宽 = 字节数、高 1、格式 `UNKNOWN` 调用 GPU 内核驱动的 `DxgkDdiGetStandardAllocationDriverData`，再调 `DxgkDdiCreateAllocation`。
  - GPU 内核驱动把这一组请求当作跨适配器堆受理：行距 = 宽，大小 = 宽，建分配时报 `CpuVisible`、`Cached`，不报 `PermanentSysMem`，GPU 侧不经缓存映射。规则与依据见[标准分配的设计](../../../kmd/memory/standard-allocations/design.md#跨适配器分配)。
  - 已有内存的地址由运行时经 `D3DDDI_ALLOCATIONINFO2.pSystemMem` 交给 dxgkrnl，GPU 内核驱动的入参里没有这个地址，因此驱动不报 `ExistingSysMem`。
  - 用户态驱动自己建堆时 `D3D12DDI_ALLOCATION_INFO_0022` 的 `pSystemMem` 仍为空（`d3d12_heap.c` 的 `d3d12_heap_allocate`）；已有堆不经用户态驱动建分配，下一节写它怎样进入用户态驱动。

## 已有堆在用户态驱动里的路径

运行时建好标准分配之后，用户态驱动经 `pfnOpenHeapAndResource` 打开它。内核驱动把标准分配当跨适配器堆受理（[标准分配的设计](../../../kmd/memory/standard-allocations/design.md#跨适配器分配)）；用户态驱动认出 88 字节的 `RKG_STD_ALLOC_PRIV`，按 L0、`WRITE_BACK`、只放缓冲打开，在偏移 0 建一块覆盖整个堆的缓冲。

七步调用次序、三种内存来源、打开出的堆描述、放置缓冲的标志要求、驻留归属与缓存一致性的结论集中在[从已有内存建堆的设计](../../memory/existing-heaps/design.md)。本文件只用它的结论：面包屑的资源落在打开的堆上，驱动写出的立即写入按地址查找表命中那块缓冲，设备移除之后 CPU 直接读已有内存。

## 探针怎样核对"最后完成的一项"

探针 `d3d12probe` 的 `-hang` 组把一张名为 `d12p_hang_list` 的列表提交上去：拷进缓冲、转到 `UNORDERED_ACCESS`、派发一次 4096 次（`-dry`）或一直循环（开发板上）的计算着色器。设备移除之后，`breadcrumbs` 一步：

1. 从设备上 `QueryInterface` 取 `ID3D12DeviceRemovedExtendedData`，调 `GetAutoBreadcrumbsOutput`，取第一个节点指针。
2. 沿 `pNext` 逐个节点打印一行 `D12P-HANG a<n> node=<序号> …`：命令列表与队列的 A、W 两种名字（为空写 `(null)`）、`pCommandList` 与 `pCommandQueue` 是否为空、`BreadcrumbCount`、`pLastBreadcrumbValue` 是否为空及其值、历史的前 8 项、`last` 处的操作码。节点数以运行时交出的链表为准。
3. 按名字找这张列表的节点：`pCommandListDebugNameA` 等于 `d12p_hang_list`，或 `pCommandListDebugNameW` 等于 `L"d12p_hang_list"`，任一相等即是。探针经 `ID3D12Object::SetName` 起名，这个接口只收宽字符（参数是 `LPCWSTR Name`，[SDK: um\d3d12.h:1854]）；节点里另有 A 名字一项，因此两种都比较。
4. 取 `BreadcrumbCount` 与 `*pLastBreadcrumbValue`，再取 `pCommandHistory[*pLastBreadcrumbValue]` 处的操作码。没有找到节点时汇总行的 `count=0 last=0 op=-1` 是缺省值，不是从节点读出的；节点里的实际取值看第 2 步的节点行。
5. 判：输出成功、找到节点、`last` 不小于 1 且小于 `BreadcrumbCount`、那个操作码是 `DISPATCH`（6）。

第 5 条读的是"完成条数之后的第一项"。它之前的各项都已完成，这一项是没有完成的那次派发；因此探针的判据等价于"最后完成的一项落在死循环派发之前"。这不是驱动一侧的判据，而是探针按运行时的计数规则取数的方式。

`BreadcrumbCount` 是运行时录制时记下的历史条数，不由 GPU 写；GPU 写的只有 `*pLastBreadcrumbValue` 所指的计数（`ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 80、84 行）。因此"没有找到节点"不能由"GPU 的写入丢失"解释，要先看节点行里的名字。

带 `-dry` 时设备没有移除，`GetAutoBreadcrumbsOutput` 返回 `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`（`0x887A0022`），探针要求这一行出现，用来核对"未移除时取不到"这条规则。

### 应用移除设备（`-remove`）

`-hang -dry -remove` 在有界循环执行完、读回之后由应用移除设备，不需要让 GPU 停止响应，电脑上的 WARP 与开发板上都能运行：

1. 取 `ID3D12Device5`，调 `RemoveDevice`。说明页写这一调用使所有栅栏 Signal 到 `UINT64_MAX`（`nf-d3d12-id3d12device5-removedevice.md` 第 47、53 行），没有写之后 `GetDeviceRemovedReason` 的取值，因此 `removed_reason` 只打印。WARP 上实测为 `0x887A0005`。
2. `breadcrumbs` 只要求输出返回 `S_OK`（设备已进入移除状态，`nf-d3d12-id3d12deviceremovedextendeddata-getautobreadcrumbsoutput.md` 第 62 行），节点行与计数只打印、不判定。

不判节点与计数的原因：运行时只为检测到移除时"仍未完成"的 GPU 工作串节点（"the Direct3D 12 runtime links together the auto-breadcrumb nodes for any GPU work that is still outstanding"，`ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 50 行）。`-remove` 在列表执行完之后才移除设备，按这条规则输出里没有这张列表的节点，"找到节点且 `last == count`"没有依据。WARP 上实测为 `S_OK` 且 `nodes=0`。因此电脑上得不到 `d12p_hang_list` 的节点，核对不到按名字匹配这一步，A 与 W 两种名字各落在哪里要看开发板上的节点行。

不用"让队列等一个不 Signal 的栅栏、再交一次列表、然后移除"来造一个未完成的提交：`RemoveDevice` 把全部栅栏 Signal 到 `UINT64_MAX`（同一说明页第 47、53 行），被挡住的提交可能因此放行并执行完 [推断]；WARP 上实测这样做仍是 `nodes=0`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 驱动只提供立即写入，节点与计数全归运行时 | 运行时是唯一知道命令列表与分配器对应关系的一方，诊断数据要跨设备串成链表；驱动没有登记节点的入口，自己记一份只会与运行时的两份对不上 | 驱动自己维护命令历史与节点，经自定义接口交出 | `ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 50 行；`d3d12_cmd_list_write_buffer_immediate` |
| `MARKER_OUT` 先录一条全局屏障再写 | 这个模式的用途是标出一段命令的结束。不录屏障时写入可能排在前面的命令之前执行，"这一段已完成"的读数就不成立 | 三种模式一律按次序写 | `d3d12_cmd_copy.c` 的 `MARKER_OUT` 分支；`d3d12_cmd_list_write_buffer_immediate` |
| 立即写入逐条录制，不合并、不延迟 | 运行时按操作记一次历史，面包屑的粒度要与它一一对应；合并之后"最后完成的一项"落到合并后的项上 | 把同一张列表里的多次写入合成一条 | `pfnWriteBufferImmediate` 的参数是一组一次交出，逐项录制 |
| 探针按 A 或 W 名字找节点，并逐个打印运行时交出的节点 | 探针经只收宽字符的 `SetName` 起名（[SDK: um\d3d12.h:1854]），节点有 A、W 两种名字字段；只比 A 名字时，节点在而名字只在 W 一侧，就会报"没有找到"，汇总行的计数也只剩缺省值 | 只比 `pCommandListDebugNameA`；只打印找到的那个节点 | `ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 54～60 行（两种名字的字段） |
| `-remove` 只判取输出成功，节点与计数只打印 | 运行时只为检测到移除时仍未完成的 GPU 工作串节点，`-remove` 移除时列表已执行完，按说明不在输出里；WARP 上实测 `nodes=0` | 判"找到节点且 `last == count`" | `ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 50 行；`nf-d3d12-id3d12deviceremovedextendeddata-getautobreadcrumbsoutput.md` 第 62 行 |
| 驱动不读写 DRED 的设置 | 设置要在建设备之前由应用设好，驱动读到的是运行时处理之后的结果；驱动改它会让应用看不到自己设的取值 | 驱动在建设备时打开自动面包屑与页错误 | `nn-d3d12-id3d12deviceremovedextendeddatasettings.md` 第 51 行 |
| 立即写入只写进调用方给的地址，不另建面包屑缓冲 | 缓冲由运行时建，驱动不能替运行时选后备内存；驱动的职责是让标记按录制次序执行 | 驱动自建一块常驻的系统内存作面包屑缓冲 | 运行时要求驱动支持 `D3D12_FEATURE_EXISTING_HEAPS`（[platform.md](platform.md)）；缓冲经已有堆的标准分配建成，后备是运行时自己申请的内存 |
