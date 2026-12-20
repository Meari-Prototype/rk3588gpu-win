---
id: D12-QRY-RSLV
title: 查询解析
paths:
  - mesa:src/panfrost/d3d12/d3d12_query_heap.c
  - mesa:src/panfrost/d3d12/d3d12_query_heap.h
  - mesa:src/panfrost/d3d12/d3d12_query_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_query.c
  - mesa:src/panfrost/d3d12/internal_shaders/query_binary.comp
  - mesa:src/panfrost/d3d12/d3d12_internal_shader.c
---
# 查询解析

查询堆收哪些类型、每种查询的结果多大，以及 `pfnResolveQueryData` 把查询结果写进应用缓冲的规则。

## 职责与边界

- 负责：`pfnCreateQueryHeap` 收七类堆（`TIMESTAMP`、`COPY_QUEUE_TIMESTAMP`、`OCCLUSION`、`SO_STATISTICS`、`PIPELINE_STATISTICS`、`PIPELINE_STATISTICS1`、`VIDEO_DECODE_STATISTICS`），每类背后的缓冲与查询池由本模块建出；查询的录制与解析按种类归各自模块（四种流输出统计归[流输出](../../gs-tess-so/stream-output/README.md)，视频解码统计的查询归[视频辅助命令](../../../video/d3d12-video/aux-commands/README.md)）。分派到各小模块：时间戳两类归[时间戳查询](../../commands/timestamp-queries/README.md)，遮挡堆归本模块与[遮挡查询](../occlusion/README.md)，流输出统计堆归本模块与[流输出](../../gs-tess-so/stream-output/README.md)，两类管线统计堆归本模块与[管线统计](../pipeline-stats/README.md)。
- 负责：遮挡堆、流输出统计堆与视频解码统计堆背后的三块内联缓冲（`Count × 8`、`Count × 16` 与 `Count × 32` 字节）的建立、清零与销毁，视频解码统计堆的映射保持到拆堆；两类统计堆背后的 PanVK 统计查询池的建立与销毁。
- 负责：规则头 `d3d12_query_rules.h`（header-only 纯函数）：堆建立类型与查询类型的对应表、每种查询一项结果的字节数、11 个管线统计位的位常量与两个统计结构的偏移断言。
- 负责：`pfnResolveQueryData` 的参数核对与五路解析——遮挡整段复制、二值遮挡归一、流输出统计整段复制（一项 16 字节）、管线统计按步长 88 复制、管线统计 1 先填 0 再按步长 112 复制。
- 负责：遮挡查询的两张表与汇集所用的表项结构，见 `d3d12_cmd_query.h` 与 `d3d12_internal_shader.h`。
- 不负责：时间戳的结束与解析（写查询池、复制进内联缓冲、从内联缓冲解析），以及首次提交时初始化查询池的认领机制，归[时间戳查询](../../commands/timestamp-queries/README.md)。
- 不负责：遮挡查询的分段、通道钩子与命令池的查询槽，归[遮挡查询](../occlusion/README.md)。
- 不负责：能力回答里与查询有关的项与驱动功能等级的判定，归[能力回答的设计](../../loading/caps/design.md)。

## 代码位置

- 查询堆的对象与三个设备核心表项：`src/panfrost/d3d12/d3d12_query_heap.c`，接口在 `d3d12_query_heap.h`。
- 规则头：`src/panfrost/d3d12/d3d12_query_rules.h`。
- 解析入口：`src/panfrost/d3d12/d3d12_cmd_query.c` 的 `d3d12_cmd_list_resolve_query_data`。
- 二值归一的着色器：`src/panfrost/d3d12/internal_shaders/query_binary.comp`，派发助手在 `d3d12_internal_shader.c`。

## 本目录的文件

- [design.md](design.md)：收哪些堆、遮挡堆的缓冲、规则头、五路解析、汇集表的格式与时机、设计选择与理由。
- [reference.md](reference.md)：堆类型与结果大小、解析入口的判定、日志行与后端项。
- [testing.md](testing.md)：单测分组与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

