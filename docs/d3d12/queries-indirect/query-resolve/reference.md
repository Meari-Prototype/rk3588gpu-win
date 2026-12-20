# 查询解析的参考

上级：[查询解析](README.md)。判定与理由见 [design.md](design.md)；时间戳特有的规则见[时间戳查询的参考](../../commands/timestamp-queries/reference.md)，遮挡查询的分段见[遮挡查询的参考](../occlusion/reference.md)。

## 表项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_query_heap.c`（堆对象，接口在 `d3d12_query_heap.h`）与同目录 `d3d12_cmd_query.c`（解析入口）；`queries` 一区的填表在 `d3d12_query_area.c` 的 `d3d12_ddi_area_queries`，写入 0109 设备核心表的下标 68～70 与 0108 命令列表表的下标 22。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnCalcPrivateQueryHeapSize`、`pfnCreateQueryHeap`（_0001）、`pfnDestroyQueryHeap`（下标 68～70） | 设备、`D3D12DDIARG_CREATE_QUERY_HEAP_0001`、堆句柄 | 校验规则与各类型的背后对象见 [design.md](design.md)；校验纯函数是 `d3d12_query_heap.h` 的 `d3d12_query_heap_desc_valid` |
| `pfnResolveQueryData`（下标 22，`PFND3D12DDI_RESOLVE_QUERY_DATA`） | 列表、堆、`QueryType`、`StartElement`、`ElementCount`、目的缓冲句柄、`DestinationOffset` | 收时间戳、遮挡、二值遮挡、两类管线统计与四种流输出统计；区间、对齐与目的缓冲的核对见下面的判定表；其中非时间戳的各路见本文件的解析表，时间戳一路见[时间戳查询的参考](../../commands/timestamp-queries/reference.md) |

建堆的类型与结果：

| 堆类型 | 收下的查询类型 | 背后对象 | 首次提交初始化 |
|---|---|---|---|
| `OCCLUSION`（堆类型 0） | `OCCLUSION`（查询类型 0）、`BINARY_OCCLUSION`（1） | `Count × 8` 字节的缓冲 | 不需要 |
| `TIMESTAMP`（堆类型 1）、`COPY_QUEUE_TIMESTAMP`（5） | `TIMESTAMP`（查询类型 2） | `VK_QUERY_TYPE_TIMESTAMP` 池与 `Count × 8` 字节的内联缓冲（与遮挡堆同一路径） | 不需要（解析只读建堆时清零的内联缓冲） |
| `PIPELINE_STATISTICS`（堆类型 2） | `PIPELINE_STATISTICS`（查询类型 3） | `VK_QUERY_TYPE_PIPELINE_STATISTICS` 池，统计位 `0x7ff` | 整池复位后逐下标空开空关 |
| `PIPELINE_STATISTICS1`（堆类型 7） | `PIPELINE_STATISTICS1`（查询类型 10） | `VK_QUERY_TYPE_PIPELINE_STATISTICS` 池（启用 `meshShaderQueries` 时统计位 `0x1fff`）与一个 `VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT` 池 | 两个池各整池复位后逐下标空开空关 |
| `SO_STATISTICS`（堆类型 3） | 四种流输出统计（查询类型 4～7） | `Count × 16` 字节的缓冲，与遮挡堆同一路径 | 不需要 |
| `VIDEO_DECODE_STATISTICS`（堆类型 4） | 视频解码统计（查询类型 8） | `Count × 32` 字节的缓冲，CPU 映射保持到拆堆 | 不需要 |

堆类型与查询类型是两个枚举，取值不同（`PIPELINE_STATISTICS1` 作为堆类型是 7、作为查询类型是 10）；枚举跳过的 9 不是任何一类取值 [SDK: um/d3d12umddi.h:2277、2282-2291]。

一项结果的字节数（`d3d12_query_rules.h` 的 `d3d12_query_result_size`）：

| 查询类型 | 字节数 |
|---|---|
| `OCCLUSION`、`BINARY_OCCLUSION`、`TIMESTAMP` | 8 |
| `PIPELINE_STATISTICS` | 88（11 个 `UINT64`） |
| `PIPELINE_STATISTICS1` | 112（在前 11 个 `UINT64` 之后多三项） |
| 四种流输出统计（查询类型 4～7） | 16（两个 `UINT64`） |
| 视频解码统计（查询类型 8） | 32（`D3D12DDI_QUERY_DATA_VIDEO_DECODE_STATISTICS_0022` 的四个字段） |
| 表外取值 | 0（解析按"类型与堆不对应"拒绝） |

堆对象的只读查询（`d3d12_query_heap.h` 末尾）：

| 接口 | 交出 |
|---|---|
| `d3d12_query_heap_type` | 建立时收下的 `Type` |
| `d3d12_query_heap_query_count` | 建立时收下的 `Count` |
| `d3d12_query_heap_backend_pool` | 后端查询池句柄；内联堆为 NULL |
| `d3d12_query_heap_inline_buffer`、`d3d12_query_heap_inline_address` | 遮挡堆与流输出统计堆的内联缓冲与 GPU 地址；其余堆为 NULL 与 0 |
| `d3d12_query_heap_video_decode_stats_buffer`、`d3d12_query_heap_video_decode_stats_address` | 视频解码统计堆的缓冲与 GPU 地址；其余堆为 NULL 与 0 |
| `d3d12_query_heap_video_decode_stats_cpu` | 视频解码统计堆缓冲的 CPU 映射（建堆时映射一次、保持到拆堆，每项 32 字节）；其余堆为 NULL |
| `d3d12_query_heap_needs_init`、`d3d12_query_heap_claim_init`、`d3d12_query_heap_release_init` | 首次提交初始化的认领；三类内联堆都不参与 |

## 解析入口的判定

| 判定 | 处理 |
|---|---|
| `ElementCount` 为 0 | 什么也不录，不写原因（详细开关下写一行） |
| `QueryType` 与堆的建立类型不对应 | 写一行原因、跳过 |
| `StartElement` 加 `ElementCount` 越过堆的 `Count` | 写一行原因、跳过 |
| 目的句柄为空、对象没有建出、资源类型不是缓冲、后端缓冲为空 | 各写一行原因、跳过 |
| `DestinationOffset` 不是 8 的倍数 | 写一行原因、跳过 |
| `DestinationOffset` 加 `ElementCount × 结果字节数` 越过缓冲 | 写一行原因、跳过 |

目的偏移按 8 字节对齐：各项查询类型的一项结果都至少 8 字节，不对齐的偏移落不下。

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 堆建成与销毁 | `pfnCreateQueryHeap: query heap <地址> created: type <T>, count <n>` / `pfnDestroyQueryHeap: ... destroyed: ...`；每一类堆的第一次写关键行，之后只在详细开关下写 |
| 堆参数拒绝 | `pfnCreateQueryHeap: query heap desc rejected: <字段>=<取值> (<原因短语>), return HRESULT 0x<码>`；同一原因只写第一次 |
| 流输出统计堆而内部设备没有报变换反馈查询 | `pfnCreateQueryHeap: query heap <地址> (type <T>, count <n>) rejected: gfx_caps.xfb_queries=FALSE (transformFeedbackQueries is not enabled on the internal device), return E_NOTIMPL (0x80004001)` |
| 视频解码统计堆 | 建成行与销毁行各用 `created video decode statistics`、`destroyed video decode statistics` 作计数键；本模块的解析入口不收它的查询，写 `QueryType=<取值> is not handled by this entry (timestamp, occlusion, stream output statistics and pipeline statistics queries only), the resolve is skipped`，查询的录制与解析归[视频辅助命令](../../../video/d3d12-video/aux-commands/README.md) |
| 表外堆类型 | 原因短语 `is not a D3D12DDI_QUERY_HEAP_TYPE value` |
| 遮挡堆的内部堆、缓冲与映射失败 | `the internal heap of the occlusion query heap <堆> was not created (...)`、`the <n> byte buffer of the occlusion query heap <堆> was not created ...`、`mapping the internal heap <堆> of the occlusion query heap <堆> failed (...)` |
| 统计池无法创建 | `query heap <堆> not created: backend query_pool_create returned HRESULT 0x<码> (type <T>, count <n>, statistics 0x<掩码>), return 0x<码>`，返回 `E_NOTIMPL` |
| 解析成功（详细开关） | 时间戳：`resolved <n> result(s): heap <堆> first=<n>, buffer <缓冲> offset=<n>`（不带步长，与时间戳查询模块的原文一致）；两类管线统计：同一行在末后多写 `, stride=<n>`；遮挡：`resolved <n> occlusion result(s): ...`；二值遮挡：`resolved <n> binary occlusion result(s): ...`；流输出统计：`resolved <n> stream output statistics result(s): ...` |
| 解析的拒绝 | `StartElement=<n> plus ElementCount=<n> exceeds the query heap (count=<n>)`、`hDrvDestinationBuffer handle is NULL`、`is not a created buffer (buffer is NULL)`、`ResourceType=<取值> is not BUFFER (<取值>)`、`has no backend buffer`、`DestinationOffset=<n> is not 8-byte aligned`、`DestinationOffset=<n> plus <n> bytes (<n> results) exceeds the resource size=<n>`，各带 `the resolve is skipped`；同一原因只写第一次 |
| 类型与堆不对应 | `QueryType=<取值> does not match query heap <堆> of type <取值>, the call is ignored` 或时间戳堆上的旧原因 `is not a timestamp query type (D12-QRY)` |
| 遮挡堆没有缓冲 | `query heap <堆> has no occlusion result buffer (buffer <句柄>, GPU address 0x<地址>), the resolve is skipped` |
| 后端失败 | `backend cmd_copy_buffer returned ...`、`backend cmd_fill_buffer returned ...`、`backend cmd_copy_query_results returned ...`、`backend cmd_barrier returned ...`，行尾写这一次的解析没有完成；进入出错态并经 `pfnSetCommandListErrorCb` 报一次 |

## 后端项

| 后端项 | 用途 |
|---|---|
| `query_pool_create`、`query_pool_destroy` | 时间戳与统计两类堆的 PanVK 查询池；建池失败时再调一次拆池，使建与拆的调用成对 |
| `buffer_create`、`buffer_destroy` | 遮挡、流输出统计与两类时间戳堆背后的内联缓冲；缓冲建在驱动的内部堆上 |
| `cmd_copy_query_results` | 两类统计的解析；时间戳的结束把一个下标复制进内联缓冲；汇集时复制各段的结果 |
| `cmd_copy_buffer` | 遮挡、流输出统计与时间戳的解析 |
| `cmd_fill_buffer` | 管线统计 1 的解析先填 0 |
| `cmd_barrier` | 二值遮挡与管线统计 1 的前后各一次；时间戳的结束与解析之后各一次 |
| 内部着色器 `query_binary` | 二值遮挡的归一 |
| 内部着色器 `query_gather` | 遮挡与二值遮挡解析之前的汇集 |

二值遮挡的推常量由纯函数 `d3d12_cmd_query_binary_push`（`d3d12_cmd_query.h`）计算：源地址是堆缓冲的地址加 `8 × StartElement`，目的地址是资源的 GPU 地址加 `DestinationOffset`，项数是 `ElementCount`。三项按 64 位相加，起始下标接近 32 位上限时也不回绕。

## 电脑上的检查

单测 `D12-QRY-RSLV (rules)`（程序 `tests/d3d12_query_rules_test.c`）只 include 规则头逐值输入；查询堆与解析的用例在 `D12-CMD-TSQ (query heap)` 里（`tests/d3d12_query_heap_test.c`）。覆盖范围见 [testing.md](testing.md)。
