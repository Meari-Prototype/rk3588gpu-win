---
id: D12-QRY-STATS
title: 管线统计
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_query.c
  - mesa:src/panfrost/d3d12/d3d12_query_rules.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_cmd.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
---
# 管线统计

D3D12 的管线统计查询落到 PanVK 的 `VK_QUERY_TYPE_PIPELINE_STATISTICS` 查询池：两类统计堆的建立与首次提交初始化、`pfnBeginQuery` 与 `pfnEndQuery` 的开始与结束。

## 职责与边界

- 负责：`pfnBeginQuery` 与 `pfnEndQuery`（下标 20、21）收 `PIPELINE_STATISTICS` 与 `PIPELINE_STATISTICS1`；堆须是对应的统计堆。实现收在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_query.c` 的 `query_stats_begin` 与 `query_stats_end`。
- 负责：两类统计堆背后的 PanVK 统计查询池建立时取的统计位（`PIPELINE_STATISTICS` 前 11 位全开；`PIPELINE_STATISTICS1` 在启用 `meshShaderQueries` 时取 13 位，另建一个网格图元生成查询池）与首次提交初始化的动作（整池复位后逐下标空开空关）。
- 负责：内部逻辑设备启用 `pipelineStatisticsQuery` 之后 PanVK 在片元着色器里编进的统计代码，以及未启用时建统计池被拒的规则；`PIPELINE_STATISTICS1` 另要 `meshShaderQueries`。
- 不负责：`pfnResolveQueryData` 的区间核对与统计结果的复制，归[查询解析](../query-resolve/README.md)。统计一步的步长与管线统计 1 的填 0 写在那个模块。
- 不负责：时间戳的开始与结束，归[时间戳查询](../../commands/timestamp-queries/README.md)。三个入口按查询类型分别处理，本模块写其中的两类管线统计。
- 不负责：能力回答里的功能等级与 `CopyQueueTimestampQueriesSupported`，归[能力回答的设计](../../loading/caps/design.md)。

## 依赖与被依赖

- 依赖[内部接口](../../backend/internal-api/README.md)的后端表：查询池的建立、主机复位与销毁，查询的开始与结束，查询结果的复制。
- 依赖[设备模式](../../backend/device-mode/design.md)的"启用特性"：内部逻辑设备的 `pipelineStatisticsQuery` 启用位。
- 被[查询解析](../query-resolve/README.md)依赖：解析两类统计查询时按一项结果的字节数复制。

## 本目录的文件

- [design.md](design.md)：两类统计堆背后的池、统计位、首次提交初始化、开始与结束的录法、启用特性的影响与设计选择。
- [reference.md](reference.md)：两个表项的判定、启用特性、后端项与日志行。
- [testing.md](testing.md)：单测分组与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

