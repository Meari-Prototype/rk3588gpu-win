# 管线统计的参考

上级：[管线统计](README.md)。判定与理由见 [design.md](design.md)；堆的建立与解析的区间核对见[查询解析的参考](../query-resolve/reference.md)；两个开始与结束入口的公共规则见[时间戳查询的参考](../../commands/timestamp-queries/reference.md)。

## 表项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_query.c`（`query_stats_begin` 与 `query_stats_end`），声明在同目录 `d3d12_cmd_query.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 20 与 21。两个入口没有返回值。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnBeginQuery`（下标 20） | 列表、堆、`QueryType`、`StartIndex` | 查询类型只收 `PIPELINE_STATISTICS` 与 `PIPELINE_STATISTICS1`，堆须是同名的一类；`StartIndex` 不小于堆的 `QueryCount`、类型与堆不对应，各写一行原因、跳过；否则把堆记进列表，经 `cmd_begin_query` 在一个下标上录开始（`precise` 为假、`reset` 为真） |
| `pfnEndQuery`（下标 21） | 列表、堆、`QueryType`、`EndIndex` | 类型与堆的核对同上；`EndIndex` 越界写一行原因、跳过；否则把堆记进列表，经 `cmd_end_query` 录结束（不复位） |

两个入口经 `d3d12_cmd_list_recording_target` 取设备与命令缓冲，取用会结束开着的渲染通道。堆的后端查询池经 `d3d12_query_heap_backend_pool` 取得，按不透明指针交给后端表。

## 启用特性

内部逻辑设备启用三项特性，各一项的作用：

| 特性 | 所在的 Vulkan 结构 | 用途 |
|---|---|---|
| `occlusionQueryPrecise` | `VkPhysicalDeviceFeatures` | 遮挡查询带 `VK_QUERY_CONTROL_PRECISE_BIT` 时 PanVK 按逐个样本计数（[遮挡查询的设计](../occlusion/design.md)） |
| `pipelineStatisticsQuery` | `VkPhysicalDeviceFeatures` | 建统计查询池；启用之后 PanVK 在片元着色器里编进统计计数 |
| `hostQueryReset` | `VkPhysicalDeviceVulkan12Features` | 主机一侧复位查询池（`vkResetQueryPool`），命令池的虚拟遮挡查询池用它 |

取法与其余特性相同：物理设备报告为真才启用；报告里没有的写一行原因、不启用，设备照建。三项都在内部逻辑设备上，前端经后端表按堆的类型与建池的结果间接使用。规则见[设备模式的设计](../../backend/device-mode/design.md)的"启用特性"。

## 后端项

| 后端项 | 用途 |
|---|---|
| `query_pool_create` | 两类统计堆各建一个统计池：查询类型 `D3D12_QUERY_KIND_PIPELINE_STATISTICS`（1），统计位 `0x7ff` |
| `query_pool_destroy` | 拆堆时拆池 |
| `cmd_begin_query` | 开始：`precise` 假、`reset` 真 |
| `cmd_end_query` | 结束：不复位 |
| `cmd_copy_query_results` | 解析：管线统计步长 88，管线统计 1 步长 112 |
| `cmd_fill_buffer` | 管线统计 1 的解析先把目的区间填 0 |
| `cmd_barrier` | 管线统计 1 的填 0 与复制之间一次屏障；二值遮挡另有两次，见[遮挡查询的参考](../occlusion/reference.md) |

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 开始成功（详细开关） | `pipeline statistics query begun: heap <堆> type=<取值> index=<n> pool <池>` |
| 结束成功（详细开关） | `pipeline statistics query ended: heap <堆> type=<取值> index=<n> pool <池>` |
| 开始或结束的下标越界 | `pfnBeginQuery: command list <地址>: StartIndex=<n> is outside the query heap <堆> (count=<n>), the call is ignored`；`pfnEndQuery` 的同一行写 `EndIndex=<n>` |
| 类型与堆不对应 | `QueryType=<取值> does not match query heap <堆> of type <取值>, the call is ignored` |
| 查询类型不在本入口收的范围 | `QueryType=<取值> is not handled by this entry (timestamp, occlusion and pipeline statistics queries only), the call is ignored` |
| 后端缺失 | `this build has no begin query backend, the pipeline statistics query of heap <堆> index <n> is not started, report E_FAIL (0x80004005)`；结束的同一行写 `no end query backend` |
| 后端失败 | `backend cmd_begin_query returned HRESULT 0x<码> (heap <堆>, index=<n>, precise=0, reset=1), the pipeline statistics query is not started`；`backend cmd_end_query returned ...` |
| 内部设备没有启用 `pipelineStatisticsQuery`（PanVK 一侧） | `panvk_d3d12: query pool create rejected: the internal logical device does not enable pipelineStatisticsQuery (logical device <地址>, count <n>, statistics 0x<掩码>); no pool was built` |

单测覆盖的开始、结束、解析与启用特性见 [testing.md](testing.md)。
