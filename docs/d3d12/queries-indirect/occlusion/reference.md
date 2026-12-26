# 遮挡查询的参考

上级：[遮挡查询](README.md)。判定与理由见 [design.md](design.md)；查询堆的只读查询与结果大小见[查询解析的参考](../query-resolve/reference.md)；渲染通道的两个钩子的调用点见[渲染通道推断的设计](../../render-targets/pass-inference/design.md)。

## 表项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_query.c`，声明在同目录 `d3d12_cmd_query.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 20 与 21。两个入口没有返回值：参数不合法写一行原因、跳过这一次调用（不进入出错态）；录制中后端缺失与失败进入出错态并经 `pfnSetCommandListErrorCb` 报一次。

两个入口共用 `PFND3D12DDI_BEGIN_END_QUERY_0003` 的原型，查询类型写在下标之前 [SDK: um/d3d12umddi.h:2989]。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnBeginQuery`（下标 20） | 列表、堆、`QueryType`、`StartIndex` | 查询类型只收 `OCCLUSION`（0）与 `BINARY_OCCLUSION`（1），堆须是遮挡堆；`StartIndex` 不小于堆的 `QueryCount`、该 `(堆, 下标)` 已经活动、类型与堆不对应，各写一行原因、跳过；否则丢弃该下标尚未汇集的段、结束所在组的共用段、追加一条活动查询；不开段（段由绘制前的"通道已开"钩子开） |
| `pfnEndQuery`（下标 21） | 列表、堆、`QueryType`、`EndIndex` | 类型与堆的核对同上；找不到 `(堆, 下标)` 的活动查询写一行原因、跳过；结束所在组的共用段（组里每条查询各进一项待汇集），没有被任何一段覆盖过的在待汇集表里记一项零项（池为空），删去活动查询；不开段 |

两个入口经 `d3d12_cmd_list_draw_target` 取设备与命令缓冲，不结束开着的渲染通道。堆按不透明指针经 `d3d12_query_heap.h` 的只读查询核对与取用：`d3d12_query_heap_is_created`、`d3d12_query_heap_type`、`d3d12_query_heap_query_count`、`d3d12_query_heap_backend_pool`。

## 两张表与钩子

两张表与共用段的两态定义在 `d3d12_cmd_query.h`：

| 名字 | 内容 |
|---|---|
| `enum d3d12_cmd_query_state` | 组的共用段的两态：`D3D12_CMD_QUERY_STATE_RESET`（没有在活动的段）、`_STARTED`（段已开始） |
| `struct d3d12_cmd_query_active` | 堆、下标、开始时的查询类型（组与流号按它取）、所在组的共用段（`state`、`pool`、`slot`、`slot_count`，组里每条存同一份）、`covered`（是否已被至少一段覆盖） |
| `struct d3d12_cmd_query_pending` | 堆、下标、池、槽 |
| `struct d3d12_cmd_query_tables` | 活动查询表、待汇集表与最近一次汇集上传的表（`gather_entries`） |

四个对外入口：

| 接口 | 调用方 | 说明 |
|---|---|---|
| `d3d12_cmd_query_pass_open` | `d3d12_cmd_pass_open_for_binding_mask`、`d3d12_cmd_pass_open_for_draw` 与 `d3d12_cmd_pass_open_explicit` 开成或沿用通道的出口 | 每个非空的组：共用段没有开始时按通道的掩码取槽并开始；已经开始的不动 |
| `d3d12_cmd_query_pass_close` | `d3d12_cmd_pass_end` 调后端结束之前 | 每组结束已开始的共用段，组里每条查询各进一项待汇集 |
| `d3d12_cmd_query_close` | `d3d12_cmd_list_close`，在结束通道与兑现待清之后、全局屏障之前 | 结束各组的共用段与未结束的查询（没有被覆盖过的记零项）并汇集 |
| `d3d12_cmd_query_gather` | 关闭时与遮挡堆的 `pfnResolveQueryData` 之前 | 把待汇集的段求和写进各堆的缓冲 |

命令列表一方交出两张表与命令池的入口：`d3d12_cmd_list_query_tables`（`d3d12_cmd_list_state.c`）、`d3d12_cmd_list_pool`（同文件）、`d3d12_cmd_list_pass_rw`（同文件，取通道状态以判断通道是否开着）。

## 命令池的查询槽

| 接口 | 说明 |
|---|---|
| `d3d12_cmd_pool_query_slot`（`d3d12_cmd_pool.c`） | 取一个槽，交回后端的查询池与槽在该池里的下标；当前池用完时新建一个并整池复位 |
| `d3d12_cmd_pool_query_pool_count`、`d3d12_cmd_pool_query_slots` | 只读查询：查询池的个数、本次复位以来给出的槽数 |

槽数是每池 256 个（`D3D12_CMD_QUERY_POOL_SLOTS`）。

## 后端项

| 后端项 | 遮挡查询用它做什么 |
|---|---|
| `query_pool_create` | 新建一个命令池的虚拟查询池：查询类型 `D3D12_QUERY_KIND_OCCLUSION`（0），统计位 0 |
| `query_pool_reset` | 新建池之后、命令池复位之后整池复位（首下标 0、个数 256） |
| `query_pool_destroy` | 命令池销毁时拆池 |
| `cmd_begin_query` | 开始一段：`precise` 对遮挡组（遮挡与二值遮挡共用）一律为真、对流输出统计组为假，`reset` 一律为假，`stream` 取组的流号 |
| `cmd_end_query` | 结束一段；每组任何时刻至多一段未结束 |
| `cmd_copy_query_results` | 汇集时把每一段的结果复制进命令池的临时缓冲，步长 8 |
| `cmd_update_buffer` | 汇集时上传汇集表，单次不超过 65536 字节，超出分段 |
| `cmd_barrier` | 汇集前后各一次：传输写 → 计算读，计算写 → 传输读写与计算读写 |
| `cmd_copy_buffer` | 遮挡的解析：把堆缓冲的一段整段复制进目的缓冲 |
| 内部着色器 `query_gather` | 汇集：按表把各段求和后覆盖写进堆缓冲的该下标 |
| 内部着色器 `query_binary` | 二值遮挡的解析：把堆缓冲的值按非 0 归一成 1 写进目的缓冲 |

## 日志行

成功的录制只在详细开关下写一行；每一类拒绝写一行全文（对象、字段与取值），同一原因只在第一次写出、之后计数。

| 触发 | 日志行的关键内容 |
|---|---|
| 开始成功（详细开关） | `pfnBeginQuery: command list <地址>: query begun: heap <堆> type=<n> index=<n> group <n> (<n> open quer(ies))` |
| 开始一段（详细开关） | `query segment started: group <n> pool <池> slot=<n> (<n> slot(s)) precise=<0 或 1> stream=<n>, shared by <n> open quer(ies)` |
| 结束一段（详细开关） | `query segment ended: group <n> pool <池> slot=<n> (<n> slot(s)) shared by <n> open quer(ies), <n> segment(s) pending` |
| 记零项（详细开关） | `zero query item recorded for heap <堆> type=<n> index=<n> (not covered by any segment)` |
| 结束成功（详细开关） | `pfnEndQuery: command list <地址>: query ended: heap <堆> type=<n> index=<n> group <n> (<n> open quer(ies) left), <n> segment(s) pending` |
| 汇集（详细开关） | `gathered <n> query segment(s) into <n> heap entr(ies)` |
| `StartIndex` 或 `EndIndex` 越界 | `pfnBeginQuery: command list <地址>: StartIndex=<n> is outside the query heap <堆> (count=<n>), the call is ignored`；`pfnEndQuery` 的同一行写 `EndIndex=<n>` |
| 该下标已经活动 | `pfnBeginQuery: command list <地址>: query heap <堆> index=<n> is already active, the call is ignored` |
| 结束没有开始的查询 | `pfnEndQuery: command list <地址>: query heap <堆> index=<n> has no active query, the call is ignored` |
| 类型与堆不对应 | `QueryType=<取值> does not match query heap <堆> of type <取值>, the call is ignored` |
| 关闭时未结束 | `<入口>: command list <地址>: occlusion query heap <堆> index=<n> was not ended before close, it is ended now` |
| 堆句柄为空或没有建出 | `query heap handle is NULL, the call is skipped` / `query heap <堆> is not a created query heap, the call is skipped` |
| 命令池取不到槽 | `command list <地址>: command pool could not serve <n> consecutive query slot(s) of kind <n> for the query segment of group <n> (<n> open quer(ies)): HRESULT 0x<码>, the segment is not started` |
| 后端失败 | `backend cmd_begin_query returned HRESULT 0x<码> (...)`, `backend cmd_end_query returned ...`, `backend cmd_copy_query_results returned ...` 等，行尾写这一次的录制没有完成；进入出错态并经 `pfnSetCommandListErrorCb` 报一次 |
| 主机的表放不下 | `cannot grow the active query table to <n> entries` / `cannot grow the pending query table to <n> entries`，写 `HRESULT 0x8007000e` |
