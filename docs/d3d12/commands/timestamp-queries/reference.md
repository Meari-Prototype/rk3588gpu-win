# 时间戳查询的参考

上级：[时间戳查询](README.md)。判定与校验规则见 [design.md](design.md)；录制态核对与错误回报见[命令列表](../command-lists/reference.md)。

## 表项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_query_heap.c`（堆对象，接口在 `d3d12_query_heap.h`）与同目录 `d3d12_cmd_query.c`（命令三项，接口在 `d3d12_cmd_query.h`）；queries 一区的填表在 `d3d12_query_area.c` 的 `d3d12_ddi_area_queries`，写入 0109 设备核心表的下标 68～70 与 0108 命令列表表的下标 20～22。命令三项没有返回值：参数不合法写一行原因、跳过这一次调用（不进入出错态）；录制中后端缺失与失败进入出错态并经 `pfnSetCommandListErrorCb` 报一次（[命令列表](../command-lists/reference.md)）。公共的录制态核对在 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_recording_target`，后端失败的回报在同一个文件的 `d3d12_cmd_list_backend_failed`。堆对象对命令一方只交几个只读查询：`d3d12_query_heap_backend_pool`（后端查询池句柄）、`d3d12_query_heap_query_count`（查询个数）、`d3d12_query_heap_type`（建立类型）与内联缓冲两项（`d3d12_query_heap_inline_buffer` 与 `_address`，遮挡、流输出统计与两类时间戳堆都有，见[查询解析的参考](../../queries-indirect/query-resolve/reference.md)），以及时间戳堆的"已结束"位图两项（`d3d12_query_heap_mark_ended` 置位、`d3d12_query_heap_first_unended` 找区间里第一个没有结束过的下标，只用于日志）；池与缓冲都按不透明指针传回后端表。时间戳的结束与解析由 `d3d12_cmd_query.h` 的 `d3d12_cmd_query_timestamp_end` 与 `d3d12_cmd_query_timestamp_resolve` 录制，3D 列表与视频列表共用，后端各项由 `d3d12_cmd_query_timestamp_backend_ready` 核对。初始化的认领另有两个函数（`d3d12_query_heap.h`）：`d3d12_query_heap_needs_init`（录制时读标志，命令列表的 `d3d12_cmd_list_track_query_heap` 据此决定是否记下堆）与 `d3d12_query_heap_claim_init`（提交时原子换成"已认领"，返回真的调用方负责初始化），规则见 [design.md](design.md) 的"查询池的初始化"。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnCalcPrivateQueryHeapSize`、`pfnCreateQueryHeap`（_0001）、`pfnDestroyQueryHeap`（下标 68～70） | 设备、`D3D12DDIARG_CREATE_QUERY_HEAP_0001`、堆句柄 | 校验规则与生命周期见 [design.md](design.md)；校验纯函数 `d3d12_query_heap_desc_valid` 在 `d3d12_query_heap.h` |
| `pfnBeginQuery`（_0003，下标 20） | 列表、堆、`QueryType`、下标 | 时间戳堆上没有开始阶段：写原因、忽略；遮挡与管线统计的开始由 `D12-QRY` 录制 |
| `pfnEndQuery`（_0003，下标 21） | 列表、堆、`QueryType`、下标 | `QueryType` 为 TIMESTAMP（两类时间戳堆同用）；下标越过堆的 `Count` 写原因、忽略；经后端表录三条：`cmd_write_timestamp`（"先复位这一个查询再写"）、`cmd_copy_query_results`（这一个下标进内联缓冲，步长 8、64 位、等待）、`cmd_barrier`（传输写 → 传输读写）；不把堆记进列表 |
| `pfnResolveQueryData`（下标 22） | 列表、堆、`QueryType`、`StartElement`、`ElementCount`、目的缓冲句柄、`DestinationOffset` | `QueryType` 为 TIMESTAMP；`ElementCount` 为 0 什么也不录；起始下标加个数、目的偏移加"结果字节数 × 个数"各按 64 位核对；目的必须是建出的缓冲、偏移按 8 字节对齐；经后端表录两条：`cmd_copy_buffer`（内联缓冲的 `[8×StartElement, 8×(StartElement+ElementCount))` 进目的缓冲）、`cmd_barrier`（传输读 → 传输写）；不把堆记进列表 |

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 堆建成与销毁 | `pfnCreateQueryHeap: query heap <地址> created: type <T>, count <n>` / `pfnDestroyQueryHeap: ... destroyed: ...`；第一次写关键行，之后只在详细开关下写 |
| 堆参数拒绝 | `pfnCreateQueryHeap: query heap desc rejected: <字段>=<取值> (<原因短语>), return HRESULT 0x<码>`；同一原因只写第一次 |
| 时间戳写成功（详细开关） | `pfnEndQuery: command list <地址>: timestamp written and copied into the inline buffer: heap <堆> index=<n>` |
| 解析到没有结束过的下标 | `pfnResolveQueryData: command list <地址>: the resolve of timestamp query heap <堆> range [<起>, <止>) includes index <n> that has never been ended in this process; it resolves to 0`；同一原因只写第一次 |
| 解析成功（详细开关） | `pfnResolveQueryData: command list <地址>: resolved <n> result(s): heap <池> first=<n>, buffer <缓冲> offset=<n>` |
| 个数 0（详细开关） | `pfnResolveQueryData: ... element count 0, nothing recorded` |
| 下标越界 | `pfnEndQuery: ... EndIndex=<n> is outside the query heap (count=<n>), the call is ignored`；同一原因只写第一次 |
| 查询类型不是时间戳 | 时间戳堆上收到其它查询类型：`QueryType=<取值> is not a timestamp query type (D12-QRY), the call is ignored`；同一原因只写第一次 |
| 时间戳的 BeginQuery | `pfnBeginQuery: ... QueryType=TIMESTAMP: a timestamp query has no begin phase, the call is ignored`；同一原因只写第一次 |
| 堆句柄为空或没有建出 | `query heap handle is NULL, the call is skipped` / `query heap <地址> is not a created query heap, the call is skipped`；同一原因只写第一次 |
| 解析的拒绝 | `StartElement=<n> plus ElementCount=<n> exceeds the query heap (count=<n>)`、`hDrvDestinationBuffer handle is NULL`、`is not a created buffer (buffer is NULL)`、`DestinationOffset=<n> is not 8-byte aligned`、`DestinationOffset=<n> plus <n> bytes (<n> results) exceeds the resource size=<n>`，各带 `the resolve is skipped`；同一原因只写第一次 |
| 记下堆时主机内存不足 | `<入口>: command list <地址>: cannot track query heap <地址>: no host memory for <n> entries, HRESULT 0x8007000e`；随后按后端失败进入出错态并经 `pfnSetCommandListErrorCb` 报 `E_OUTOFMEMORY` 一次 |
| 提交时初始化 | 时间戳堆不再出现这两行（不需要首次提交的初始化），只有两类管线统计堆会有；行的格式见[提交的参考](../../queues/submission/reference.md)的"日志行"（`query heap <地址> initialized at the front of submission point <点>`、`query heap <地址> (<n> queries) was not initialized`） |
| 后端缺失或失败 | `this build has no query command backend (write timestamp, copy query results and barrier are needed)`、`this build has no buffer copy or barrier backend (copy buffer=<0/1>, barrier=<0/1>)`、`<那一步> failed with HRESULT 0x<值> (...)`（那一步是 `backend cmd_write_timestamp`、`backend cmd_copy_query_results`、`backend cmd_copy_buffer` 或 `backend cmd_barrier`），`the timestamp/resolve is not recorded`；进入出错态并经 `pfnSetCommandListErrorCb` 报一次；PanVK 一侧的原因行见[命令缓冲接入的参考](../cmdbuf-hook/reference.md) |

## 电脑上的检查

单测 `D12-CMD-TSQ (query heap)`（mesa 的 `src/panfrost/d3d12/tests/d3d12_query_heap_test.c`，假后端与假运行时）：前半建拆两类查询堆并核对建拆参数与失败收尾，后半在录制中的列表上调三个命令入口。覆盖的用例见 [testing.md](testing.md)。
