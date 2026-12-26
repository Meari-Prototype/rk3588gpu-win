# 时间戳查询的设计

本文件写时间戳查询的规则：两类时间戳堆的校验规则与对象生命周期（前半），以及命令列表一方的 `BeginQuery`、`EndQuery` 与 `ResolveQueryData` 的时间戳一路（后半）。查询堆的接口收在 mesa 的 `src/panfrost/d3d12/d3d12_query_heap.h`（三个设备核心表项与建立参数校验的纯函数）与 `d3d12_query_heap.c`（对象）；命令三项的接口收在同目录 `d3d12_cmd_query.h` 与 `d3d12_cmd_query.c`；按区填表在 `d3d12_query_area.c`（设备核心表下标 68～70 与命令列表表下标 20～22 都由 queries 一区写入）。参数结构 `D3D12DDIARG_CREATE_QUERY_HEAP_0001`（`Type`、`Count`、`NodeMask`）见 [SDK: um/d3d12umddi.h:2301-2306]，查询堆类型枚举见 [SDK: um/d3d12umddi.h:2269-2278]，三个原型见 [SDK: um/d3d12umddi.h:2348-2350]，设备核心表成员见 [SDK: um/d3d12umddi.h:3153-3155]；命令三个原型的类型是 `PFND3D12DDI_BEGIN_END_QUERY_0003`（`QueryType` 在下标之前，[SDK: um/d3d12umddi.h:2989]）与 `PFND3D12DDI_RESOLVE_QUERY_DATA`（[SDK: um/d3d12umddi.h:2354-2362]）。

查询堆的驻留、逐出、让出与收回按栅栏的做法跳过（背后是 kmod 的内部分配，见[驻留的设计](../../memory/residency/design.md)）；时间基与[队列的时间戳](../../queues/timestamps/design.md)同源，命令一方不另换算。

## 本驱动收哪些查询堆

本文件写其中的两类时间戳堆：`TIMESTAMP`（1）与 `COPY_QUEUE_TIMESTAMP`（5）[SDK: um/d3d12umddi.h:2271-2276]。每类各对应内部逻辑设备上的一个 `VK_QUERY_TYPE_TIMESTAMP` 查询池，经设备后端表的 `query_pool_create` 与 `query_pool_destroy` 建拆（PanVK 一侧的入口见 `panvk_d3d12.h`（子头 `panvk_d3d12_api_cmd.h`）的"命令"一节与[内部接口](../../backend/internal-api/design.md)的"命令"一节），另有一块 `Count × 8` 字节的内联缓冲，存每个下标已结束的时间戳（见"结束与解析"）。两类共用同一个 Vulkan 查询类型：复制队列时间戳与普通时间戳在录制与解析上没有差别，差别只在运行时建堆时声明的队列。同一个建堆入口还收遮挡、流输出统计、视频解码统计与两类管线统计，它们的建立规则与查询录制分别归[查询、预测与间接绘制](../../queries-indirect/README.md)与[流输出](../../gs-tess-so/stream-output/README.md)，不在本文件。

运行时（`D3D12Core.dll`）的 `CreateQueryHeap` 在调用驱动之前先核对两条，任何一条不满足都抛 `E_INVALIDARG`（0x80070057），驱动的 `pfnCalcPrivateQueryHeapSize` 与 `pfnCreateQueryHeap` 不被调用，驱动日志没有任何一行 （依据是电脑上 x64 运行时 10.0.26100.9549 的反汇编，与开发板实测相符）[推断]：

- 设备的最高功能等级是 `1_0_CORE`（0x1000）或 `1_0_GENERIC`（0x100）时，只收 `TIMESTAMP`（1）与 `VIDEO_DECODE_STATISTICS`（4）两类堆；其余类型（含 `COPY_QUEUE_TIMESTAMP`）由调试层报 `D3D12_MESSAGE_ID_COMPUTE_ONLY_DEVICE_OPERATION_UNSUPPORTED`（1157）[SDK: um/d3d12sdklayers.h:3087]。等级取驱动报告的最高等级，与应用建设备时给的最低等级无关（电脑上以 `1_0_CORE` 为最低等级在 12_2 的适配器上建设备，这一条不触发）。
- 类型是 `COPY_QUEUE_TIMESTAMP` 时，1006 回答的 `CopyQueueTimestampQueriesSupported` 须为真，否则报 `D3D12_MESSAGE_ID_CREATEQUERY_HEAP_COPY_QUEUE_TIMESTAMPS_NOT_SUPPORTED`（1079）[SDK: um/d3d12sdklayers.h:3009]。应用经 `D3D12_FEATURE_D3D12_OPTIONS3` 读到的是同一个值。

因此复制队列时间戳只在驱动报 11_0 及以上等级时可用：不设 `RK_D3D12_LEVEL` 时按逐项判定报出最高等级（开发板上是 11_1），开关 `RK_D3D12_LEVEL` 只作上限，取 `11_0` 时截到 11_0，两者都可用；核心级与普通级上驱动无法让这类堆建出，1006 的 `CopyQueueTimestampQueriesSupported` 在这两个等级报假，应用据此不去建这类堆，规则见[能力回答的设计](../../loading/caps/design.md)。开发板实测：核心级设备上这一字段报真时，建 `COPY_QUEUE_TIMESTAMP` 堆回 0x80070057，驱动日志只有 `TIMESTAMP` 堆的建成行。驱动的建堆入口对两类时间戳的处理与等级无关。

头文件里定义的其余查询堆类型由同一个入口建立：遮挡（0）、流输出统计（3）、视频解码统计（4）、管线统计（2）与管线统计 1（7）。遮挡与两类管线统计的查询录制见[查询解析的设计](../../queries-indirect/query-resolve/design.md)；流输出统计的四种查询归[流输出](../../gs-tess-so/stream-output/README.md)（`D12-GTS-SO`）。枚举跳过的取值（6）与 8 及更大的取值不是查询堆类型，写原因、返回 `E_INVALIDARG`。

## 校验规则

建查询堆的参数是 `Type`、`Count` 与 `NodeMask`（`D3D12DDIARG_CREATE_QUERY_HEAP_0001`）。校验次序固定：参数指针、`Type`、`Count`、`NodeMask`；一处的拒绝不再看后面的字段。校验是纯函数（`d3d12_query_heap.h` 的 `d3d12_query_heap_desc_valid`），不做系统调用、不写日志；拒绝时把字段名、该字段的原值、原因短语与调用方返回的 `HRESULT` 交给调用方。

| 字段 | 接受的取值 | 拒绝原因（`reason`） | 返回码 |
|---|---|---|---|
| 参数指针 | 非空 | `is NULL` | `E_INVALIDARG` |
| `Type` | 1（`TIMESTAMP`）、5（`COPY_QUEUE_TIMESTAMP`）；0（遮挡）、2（管线统计）、3（流输出统计）、4（视频解码统计）、7（管线统计 1）由同一个入口接受，各自的建立规则见[查询解析的设计](../../queries-indirect/query-resolve/design.md)与[流输出](../../gs-tess-so/stream-output/README.md) | 七类之外的取值写 `is not a D3D12DDI_QUERY_HEAP_TYPE value` | `E_INVALIDARG` |
| `Count` | 不为 0 | `is 0` | `E_INVALIDARG` |
| `NodeMask` | 0、1 | `is not 0 or 1` | `E_INVALIDARG` |

- `pfnCalcPrivateQueryHeapSize` 不校验这些字段：返回值装不下错误码，参数是否可用由随后的 `pfnCreateQueryHeap` 判定；描述指针为空时写一行原因并返回 0。
- 拒绝时调用方写一行对象、字段与取值，返回错误结构里的 `HRESULT`；同一原因仅在第一次出现时写出，此后仅计数。
- `Count` 没有上限校验：`Vulkan` 查询池的 `queryCount` 前置条件只有非 0，上限由建池的 `VkResult` 回报。
- `NodeMask` 只收 0 与 1：本驱动单适配器（与命令列表、命令签名的 `NodeMask` 同规则）。

## 对象与生命周期

堆对象就地构造在运行时给的私有内存（句柄的 `pDrvPrivate`）里，本模块不另行分配对象本身；时间戳堆的对象记魔数、设备指针、后端查询池句柄、建堆时收下的 `Type`、`Count`、内联缓冲（缓冲句柄、GPU 地址与承载它的内部堆），以及"已结束"位图（每个下标一位，只用于日志，见"日志行"）。"已认领初始化"标志只有两类管线统计堆用（见"查询池的初始化"）。`pfnCalcPrivateQueryHeapSize` 返回对象字节数，与堆描述无关。

时间戳堆的建立次序：校验参数 → 在主机上分配"已结束"位图（每 32 个下标一个 `LONG`，全 0）→ 建内联缓冲（与遮挡堆同一条路径：驱动自建的内部堆，`L0`、CPU 页属性写合并、放缓冲、单节点，映射一次、把 `Count × 8` 字节清零、解除映射，见[查询解析的设计](../../queries-indirect/query-resolve/design.md)的"遮挡堆背后的缓冲"）→ 经后端表的 `query_pool_create` 在内部逻辑设备上建 `VK_QUERY_TYPE_TIMESTAMP` 查询池 → 填对象并写一行建成行。任何一步失败都按相反次序拆掉前面建的对象，再返回那一步的 `HRESULT`：位图分配失败回 `E_OUTOFMEMORY`；内联缓冲的建堆、建缓冲或映射失败回它的 `HRESULT`（原因行写出堆的类型名 `timestamp` 或 `copy queue timestamp`）；后端建池失败时先再调一次后端的 `query_pool_destroy` 收尾（后端对空池什么也不做，后端侧的建与拆调用因此总是成对，单测按调用次数核对相等），再拆内联缓冲、释放位图。校验失败的路径上对象保持零值，运行时随后调销毁入口时只写一行原因，不再向后端转发。

销毁经后端表的 `query_pool_destroy` 拆查询池，再拆内联缓冲（先拆缓冲、再拆内部堆、最后释放内部堆对象的内存）、释放位图。命令列表一方按下标写时间戳与解析结果时经后端表按不透明指针传回堆，不解引用堆对象：堆对象对命令一方只交几个只读查询（后端查询池句柄、查询个数、建立类型、内联缓冲与它的 GPU 地址，以及"已结束"位图的置位与查找，`d3d12_query_heap.h` 末尾）。

堆不记五类未释放计数（销毁设备的未释放行格式不变）：建出与拆掉是否配对由单测按后端调用次数核对。

## 结束与解析

时间戳堆的结果存在堆的内联缓冲里，查询池只是写时间戳的地方：

1. `EndQuery`（下标 i）录三条命令（`d3d12_cmd_query.c` 的 `d3d12_cmd_query_timestamp_end`）：
   1. `cmd_write_timestamp`：PanVK 一侧先在命令缓冲里复位这一个下标（`vkCmdResetQueryPool(i, 1)`），再按阶段 ALL_COMMANDS 写时间戳。
   2. `cmd_copy_query_results`：把这一个下标复制进内联缓冲的 `i × 8` 处，1 项、步长 8，PanVK 一侧固定带 `VK_QUERY_RESULT_WAIT_BIT` 与 `VK_QUERY_RESULT_64_BIT`。
   3. `cmd_barrier`：传输写 → 传输读写，把这次复制接到之后的解析读与下一次结束的复制写。
   成功后在堆的"已结束"位图里置下标 i。

   带 `WAIT` 的复制在 PanVK 上不会一直等待：复制之前，每个子队列先等本子队列的 LS 槽（存储操作）完成，第 1 步写下的时间戳因此已经写完 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/csf/panvk_vX_cmd_query.c:580-639]。随后的复制着色器不轮询可用位，按各子队列写下的值直接计算结果与可用性 [参考: mesa/src/mesa-26.0.8/src/panfrost/libpan/query_pool.cl:56-92]。
2. `ResolveQueryData`（`StartElement` 起 `ElementCount` 项）录两条命令（`d3d12_cmd_query_timestamp_resolve`）：
   1. `cmd_copy_buffer`：把内联缓冲的 `[StartElement × 8, (StartElement + ElementCount) × 8)` 复制进目的缓冲的 `DestinationOffset` 处（加资源在堆里的放置偏移）。
   2. `cmd_barrier`：传输读 → 传输写。解析读内联缓冲之后，下一次 `EndQuery` 的复制会写同一位置，两者之间要有执行依赖。
3. 两步都不把堆记进列表：时间戳堆不需要首次提交的初始化（`d3d12_query_heap_needs_init` 对两类时间戳堆回假）。查询池里的下标只在 `EndQuery` 里先复位、再写、再复制出来，从不复制没有写过的下标，因此不违反 VUID-vkCmdCopyQueryPoolResults-None-09402 [参考: ext-src/vulkan-docs/chapters/queries.adoc:1929-1931]。

没有结束过的下标解析为 0：内联缓冲建堆时清零，没有 `EndQuery` 就没有复制写进这一项。规范对这种解析写的是未定义行为（`ResolveQueryData` 的 Remarks："or that have been uninitialized, results in undefined behavior"，[参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12graphicscommandlist-resolvequerydata.md]），规范不要求 0。取 0 是为了与 Windows 上的驱动一致：上游测试 `test_resolve_non_issued_query_data` 在 Windows 上要求下标 1、2 读到 0（`todo ok(!timestamps[1])`、`todo ok(!timestamps[2])`，[参考: ext-src/vkd3d-proton/tests/d3d12_query.c:427-475]；`todo` 在 Windows 上按普通 `ok` 判，[参考: ext-src/vkd3d-proton/include/private/vkd3d_test.h:178]），WARP 上这一条通过。

与 vkd3d-proton 不同之处：vkd3d-proton 在堆第一次被提交时给时间戳池的每个下标写一次当时的时间戳（[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:25117-25145]），解析直接复制查询池，没有结束过的下标解析出那一时刻；它在 Linux 上把上面两条记作 `todo`，即它自己也不满足。按这种做法，没有结束过的下标解析出首次提交时的时间戳，不是 0。

不取的做法：

- 只复位、不写，复制时不带 `WAIT`：Vulkan 不带 `WAIT` 时只写已可用的查询，前面命令写的时间戳在复制执行时不一定已可用，已结束的下标也可能读成 0 [Vulkan 规范，本机无原文]。
- 另记一张"已结束"标志、解析时按标志清零：清零要用计算着色器，而复制队列的列表也解析时间戳（`COPY_QUEUE_TIMESTAMP`）。本驱动的复制队列与图形队列同在 PanVK 的 GPU 族（图形、计算、传输三种能力，`panvk_physical_device.c` 的队列族表），但复制列表不录计算派发。

视频列表（解码、编码）的 `EndQuery` 与 `ResolveQueryData` 调同一对函数，录进伴随段的命令缓冲（[视频辅助命令的设计](../../../video/d3d12-video/aux-commands/design.md)的"时间戳"）；同一个堆可以在视频列表上结束、在 3D 列表上解析，两边读写的都是这块内联缓冲。

## 查询池的初始化

本节的机制只有两类管线统计堆用；时间戳堆不初始化（见上一节），三类内联堆没有查询池。机制写在这里，是因为认领与提交一侧的代码由时间戳查询最先引入，[管线统计的设计](../../queries-indirect/pipeline-stats/design.md)引用这一节。

查询池建成后每个下标处于 Vulkan 的"未初始化"状态。带 `VK_QUERY_RESULT_WAIT_BIT` 复制未初始化的下标违反 VUID-vkCmdCopyQueryPoolResults-None-09402 [参考: ext-src/vulkan-docs/chapters/queries.adoc:1929-1931]，而 D3D12 允许解析从未结束过的下标（结果未定义）。本驱动照 vkd3d-proton 的做法，在堆第一次被提交的列表引用时初始化整个池，建池时不初始化（建池时没有可提交的队列）：

1. 录制：管线统计的 `BeginQuery`、`EndQuery` 与 `ResolveQueryData` 在录进命令缓冲之前调 `d3d12_cmd_list_track_query_heap`。堆还没有被认领时（`d3d12_query_heap_needs_init`），把它记进列表的查询堆表，同一个堆在一次录制里只记一次；记下的堆经可提交对象的 `query_heaps` 交给提交入口。列表复位时清空这张表，销毁时释放 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6520-6530、17499、17631]。
2. 提交：`pfnExecuteCommandLists` 在队列的锁内按列表次序对每个记下的堆调 `d3d12_query_heap_claim_init`。它把标志原子地换成 1，换出 0 的调用方才把这个堆的后端查询池放进本批的初始化名单 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:25191-25193]。同一个堆被同一批的几张列表引用、或被两条队列同时提交时，只有一方换出 0，只初始化一次。
3. 初始化：后端在本批最前面放一条队列自有的命令缓冲，对名单上的每个池 `vkCmdResetQueryPool(0, Count)`，再对每个下标空开空关一次（`vkCmdBeginQuery` 与 `vkCmdEndQuery`，控制位 0）[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:25117-25139]，然后才是应用的命令缓冲。复位对之后引用同一查询的命令定义执行依赖 [参考: ext-src/vulkan-docs/chapters/queries.adoc:608-620]，本批随后的开始与结束按提交次序排在初始化之后。命令缓冲的轮转与回收见[提交的设计](../../queues/submission/design.md)的"查询池初始化的命令缓冲"。

此后带等待的复制对从未写过的下标读到的是初始化时写下的空结果。不需要 `hostQueryReset`：主机复位之后查询是"不可用"，带等待复制从未写过的下标按规范要一直等，仍要逐下标写一次。

- PanVK 一侧的初始化入口（`panvk_d3d12_internal_cmd_init_query_pool`）对时间戳池仍按下标写一次时间戳（阶段取 `VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT`，参考的 NONE 在 PanVK 的 `CmdWriteTimestamp2` 上断言失败），前端不再把时间戳池交给它。
- 初始化或这一批提交失败时，整批按提交失败处理（[提交的设计](../../queues/submission/design.md)的"失败时的行为"），一批写一行：前 4 个堆与各自的下标数、堆的总数、返回码，以及认领是否撤回。后端回 `E_OUTOFMEMORY` 时这一批没有交到 GPU（Vulkan 规定提交回内存不足时不影响所引用的对象 [参考: ext-src/vulkan-docs/chapters/queries.adoc:1929-1931]），运行时也不移除设备，本批认领到的堆逐个撤回（`d3d12_query_heap_release_init`），之后的提交重新认领并初始化；不撤回时之后的提交都不再初始化它，解析未写过的下标读到池内存的旧内容。设备移除一类的失败不撤回，之后不会再有提交。
- 认领时刻与参考不同。vkd3d-proton 在提交线程里认领，排在前面的 Wait 一直阻塞，直至对应的信号已提交 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:26347、24753-24800]，认领按 GPU 的执行次序。本驱动没有提交线程，在 `pfnExecuteCommandLists` 调用时认领；跨队列的 GPU 等待由内核处理，调用次序可以与执行次序相反。触发条件：队列 A 先 `Wait` 一个栅栏、再交只解析堆 H 的列表（A 认领 H），队列 B 之后交写 H 的列表、再 `Signal` 那个栅栏。这时 A 的整池初始化在 GPU 上排在 B 的写入之后，B 写下的时间戳被清掉。
- 录制时只读一次标志、不加内存序：读到"还没有认领"而提交时已被别的队列认领，提交时的原子交换返回假，这个堆被跳过。

## 命令列表一方的三项

命令列表表的 `pfnBeginQuery`、`pfnEndQuery`（_0003 版原型，`QueryType` 在下标之前）与 `pfnResolveQueryData` 由 queries 一区写进下标 20～22，实现收在 `d3d12_cmd_query.c`。三个入口的公共次序：经命令列表的录制入口核对（只在录制态起作用，四态见[命令列表](../command-lists/design.md)）→ 堆按不透明指针核对（句柄为空或对象没有建出写一行原因、跳过）→ 查询类型 → 下标或区间 → 后端各项核对 → 经后端表录制（时间戳一路见"结束与解析"，不把堆记进列表）。参数不合法写一行原因、忽略这一次调用，不进入出错态；后端缺失与后端失败按录制中的失败处理：进入出错态并经 `pfnSetCommandListErrorCb` 报一次。

命令列表一方的三项服务九种查询类型（时间戳、遮挡、二值遮挡、两类管线统计与四种流输出统计）。本文件只写时间戳一路：`QueryType` 为 `TIMESTAMP`（2）时按下面的表处理。其余八种查询类型各由对应的模块录制：遮挡与二值遮挡归[遮挡查询](../../queries-indirect/occlusion/design.md)，两类管线统计归[管线统计](../../queries-indirect/pipeline-stats/design.md)，四种流输出统计归[流输出](../../gs-tess-so/stream-output/README.md)。时间戳堆上收到的非时间戳查询写原因、忽略，原因行沿用 `is not a timestamp query type (D12-QRY)`（时间戳用例的期望不变）。视频解码统计的查询归视频解码模块，本入口按"查询类型与堆不对应"写原因、忽略。两类时间戳堆（TIMESTAMP 与 COPY_QUEUE_TIMESTAMP）背后是同一种查询池与内联缓冲，命令一方不区分堆类型。

| 入口 | 判定 | 处理 |
|---|---|---|
| `pfnBeginQuery` | `QueryType` 为 TIMESTAMP | 时间戳查询没有开始阶段：写原因、忽略 |
| `pfnBeginQuery` | 其余 `QueryType` | 在时间戳堆上写原因、忽略；遮挡堆与统计堆上的开始另由 `D12-QRY` 录制 |
| `pfnEndQuery` | `QueryType` 为 TIMESTAMP，下标小于堆的 `Count` | 录三条："先复位这一个查询再写时间戳"（`cmd_write_timestamp`，阶段固定 ALL_COMMANDS，PanVK 一侧做）、这一个下标复制进内联缓冲（`cmd_copy_query_results`，`WAIT` 与 64 位）、传输写到传输读写的屏障；见"结束与解析" |
| `pfnEndQuery` | 下标大于等于 `Count` | 写原因、忽略 |
| `pfnResolveQueryData` | `QueryType` 为 TIMESTAMP，`StartElement` 加 `ElementCount` 不超过 `Count`，目的是建出的缓冲，`DestinationOffset` 是 8 的倍数且偏移加 8×`ElementCount` 不越过目的缓冲 | 录两条：内联缓冲的一段经 `cmd_copy_buffer` 复制进目的缓冲、传输读到传输写的屏障；区间里没有结束过的下标解析为 0 |
| `pfnResolveQueryData` | `ElementCount` 为 0 | 什么也不录（不是拒绝，不写原因行） |
| `pfnResolveQueryData` | 区间、目的或对齐不合上一行 | 写一行原因、跳过，列表不进出错态。目的的核对分四条，各写一行：句柄为空、对象没有建出、资源类型不是缓冲（建出的纹理没有后端缓冲，行里写 `ResourceType` 的取值）、后端缓冲为空；与间接执行取参数缓冲同一写法 |

越界判定按 64 位算：`StartElement` 加 `ElementCount` 与 `DestinationOffset` 加"一项结果的字节数 × `ElementCount`"都先化成 64 位再相加再比较，两个 32 位量的和不回绕；`DestinationOffset` 取到接近 2^64 的值时第一个比较（偏移不超过缓冲大小）就拒绝（验收要点"覆盖溢出"）。目的偏移按 8 字节对齐：五种查询类型的一项结果都至少 8 字节，不对齐的偏移落不下按该项结果大小复制的结果。时间戳一项是 8 字节，其余查询类型的字节数见[查询解析的参考](../../queries-indirect/query-resolve/reference.md)。

## 日志行

- 建成行：`pfnCreateQueryHeap: query heap <地址> created: type <T>, count <n>`；销毁行：`pfnDestroyQueryHeap: query heap <地址> destroyed: type <T>, count <n>`。两行按堆的类型各计第一次：`TIMESTAMP` 堆与 `COPY_QUEUE_TIMESTAMP` 堆的第一次各写关键行，之后只在详细开关下写（应用会建大量查询堆）。计数汇总行里 `COPY_QUEUE_TIMESTAMP` 堆的键是 `pfnCreateQueryHeap:created copy queue timestamp` 与 `pfnDestroyQueryHeap:destroyed copy queue timestamp`，`TIMESTAMP` 堆的键是 `created` 与 `destroyed`。
- 每个拒绝写出对象、字段与取值（`pfnCreateQueryHeap: query heap desc rejected: <字段>=<原值> (<原因短语>), return HRESULT 0x<返回码>`）；同一原因只在第一次写出、之后计数。
- 命令三项：成功的详细行 `pfnEndQuery: ... timestamp written and copied into the inline buffer: heap <堆> index=<n>` 与 `pfnResolveQueryData: ... resolved <n> result(s): heap <堆> first=<n>, buffer <缓冲> offset=<n>`，`<堆>` 是堆对象的地址，与建成行、销毁行的地址相同；`pfnResolveQueryData` 个数 0 只写详细行（`element count 0, nothing recorded`）。拒绝行写出对象、字段与取值（下标 `EndIndex=<n> is outside the query heap (count=<n>)`、类型 `QueryType=<取值> is not a timestamp query type (D12-QRY)`、对齐与区间同理）；同一原因只在第一次写出、之后计数。后端缺失与后端失败的行见[命令缓冲接入的参考](../cmdbuf-hook/reference.md)；时间戳一路的失败行写出失败的那一步（`backend cmd_write_timestamp`、`backend cmd_copy_query_results`、`backend cmd_copy_buffer` 或 `backend cmd_barrier`）：`pfnEndQuery: command list <列表>: <那一步> failed with HRESULT 0x<返回码> (heap <堆>, index=<n>), the timestamp is not recorded`。
- 解析的区间里有本进程从没有录过 `EndQuery` 的下标时写一行原因（同一原因只写第一次）：`pfnResolveQueryData: command list <列表>: the resolve of timestamp query heap <堆> range [<起>, <止>) includes index <n> that has never been ended in this process; it resolves to 0`。判定读堆上的"已结束"位图：3D 列表与视频列表的 `EndQuery` 都置位（多个线程同时置位用原子或），读不加锁；位图只用于这一行，不影响录制。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 时间戳的结果存在建堆时清零的内联缓冲里：`EndQuery` 写池后随即把这一个下标带 `WAIT` 复制进去，解析只复制内联缓冲 | 没有结束过的下标解析为 0，与 Windows 上的驱动和 WARP 一致；查询池从不复制没有写过的下标，不需要首次提交的初始化；复制队列的列表也能解析（只用传输命令） | 照 vkd3d-proton 在首次提交时逐下标写时间戳（没有结束过的下标解析出那一时刻）；复制时不带 `WAIT`（已结束的下标可能读成 0）；记"已结束"标志、解析时按标志清零（要计算着色器，复制列表不录派发） | [参考: ext-src/vkd3d-proton/tests/d3d12_query.c:427-475]、[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:25117-25145]、`ResolveQueryData` 的 Remarks |
| 解析之后录一道传输读到传输写的屏障 | 下一次 `EndQuery` 的复制写内联缓冲的同一位置，读与写之间要有执行依赖 | 不录（Vulkan 规则上读后写没有依赖；PanVK 上按 ALL_COMMANDS 写时间戳与带 `WAIT` 的复制实际可能串起来，但这只是实现的行为） | [推断] |
| 两类管线统计堆的查询池在第一次被提交引用时初始化：提交时原子认领，本批最前面整池复位并逐下标空开空关一次 | 带等待复制未初始化的下标违反 VUID-vkCmdCopyQueryPoolResults-None-09402；录制时不知道哪张列表先执行，提交时的原子认领保证同一个堆只初始化一次（认领按调用次序，与执行次序可能不同，见上文"认领时刻与参考不同"） | 建池时初始化（建池时没有可提交的队列）；建池时 `vkResetQueryPool` 主机复位（复位后的查询不可用，带等待复制仍要一直等）；录制时在列表开头初始化（多张列表各自初始化同一个堆，后执行的清掉先执行的结果） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6520-6530、25117-25139、25191-25193] |
| 两类时间戳堆各对应一个 `VK_QUERY_TYPE_TIMESTAMP` 查询池 | 复制队列时间戳与普通时间戳在录制与解析上没有差别，只有运行时建堆时声明的队列不同；一个 Vulkan 查询类型覆盖两类 | 为 `COPY_QUEUE_TIMESTAMP` 另造查询类型（Vulkan 没有对应的查询类型） | [SDK: um/d3d12umddi.h:2271-2276]、[推断] |
| `CopyQueueTimestampQueriesSupported` 按驱动等级回答，核心级与普通级报假 | 运行时在这两个等级的设备上不让建 `COPY_QUEUE_TIMESTAMP` 堆，报真只会让应用去建一个必定无法创建的堆 | 各等级都报真（核心级设备上应用按能力去建堆，得到 `E_INVALIDARG`，驱动日志没有任何一行） | 运行时反汇编 [推断]、开发板实测 |
| 建堆入口按类型分派，本文件只写两类时间戳 | 七类堆共用一个入口，各类的建立与查询录制规则写在对应的模块，本文件不重复 | 在时间戳模块里判定全部七类 | [SDK: um/d3d12umddi.h:2271-2278] |
| 表外取值回 `E_INVALIDARG` | 枚举跳过的 6 与 8 及更大值不是查询堆类型：参数无效，不是"暂不支持" | 一律 `E_NOTIMPL`（把无效参数说成暂不支持，应用的重试没有意义） | [SDK: um/d3d12umddi.h:2269-2278] |
| `Count` 为 0 回 `E_INVALIDARG` | 无法创建空查询池；Vulkan 的 `queryCount` 前置条件也是非 0，放到后端只会晚一步失败 | 收下 0、建一个 0 查询的池（`CreateQueryPool` 直接拒绝，错误落到后端一侧） | [推断] |
| 后端建池失败时再调一次后端拆池 | 后端对空池什么也不做，建与拆的调用总是成对，失败路径的记账由单测按次数核对 | 失败路径不调拆池（后端建与拆的次数差一次，无法按次数核对收尾） | [推断] |
| `pfnCalcPrivateQueryHeapSize` 不校验 `Type` 等字段 | 返回值装不下错误码；对象大小与堆描述无关，运行时随后必调 `pfnCreateQueryHeap`，那里逐字段拒绝 | 在算大小的入口拒绝（返回值装不下错误码，拒绝了运行时也无法获得原因） | [SDK: um/d3d12umddi.h:2348] |
| 堆不记五类未释放计数 | 未释放行的五类格式由开发板脚本按原文匹配，查询堆不属其中任何一类 | 新增一类计数 | [推断] |
