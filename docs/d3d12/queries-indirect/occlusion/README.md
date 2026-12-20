---
id: D12-QRY-OCC
title: 遮挡查询
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_query.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_query.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_pool.c
  - mesa:src/panfrost/d3d12/d3d12_query_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_clear.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
---
# 遮挡查询

遮挡与二值遮挡查询：一次查询跨过驱动推断出的多个渲染通道时按段录制，关闭列表与解析之前把各段的结果求和写进查询堆背后的缓冲。四种流输出统计查询用同一套分段与汇集，区别在查询池的种类、流号与一项结果的字段数，归[流输出](../../gs-tess-so/stream-output/README.md)。

## 职责与边界

- 负责：命令列表表的 `pfnBeginQuery` 与 `pfnEndQuery`（下标 20、21）收 `OCCLUSION` 与 `BINARY_OCCLUSION` 两种查询，堆须是遮挡堆。实现收在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_query.c`，接口与两张表在 `d3d12_cmd_query.h`。
- 负责：给查询分段，同一组开着的查询共用一段（后端每组同一时刻只有一个计数目标），在集合变动与渲染通道将关时结束共用段、在每次绘制前开新段（每一段里至少一次绘制）；列表关闭时结束尚未结束的查询，并把各段汇集进堆的缓冲。
- 负责：命令池持有的虚拟查询池，按查询种类分两组：遮挡组给遮挡与二值遮挡，变换反馈组给四种流输出统计（每池 256 个槽）。入口是 `d3d12_cmd_pool_query_slot`（`d3d12_cmd_pool.c`），命令池复位与销毁时两组随之复位与拆除。
- 负责：堆建立类型与查询类型的对应、段与槽的数目核对。对应表的纯函数在 `d3d12_query_rules.h`（`d3d12_query_type_matches_heap`）。
- 负责：流输出统计的分段。四种流输出统计查询与遮挡用同一套共用段与钩子，区别是按流号（查询类型减 `STREAM0`）各成一组、查询池取变换反馈池、开始时交流号、一项结果两个字段。规则见[流输出的设计](../../gs-tess-so/stream-output/design.md)的"流输出统计"。
- 不负责：遮挡堆对象与它背后那块缓冲的建立、销毁与清零，归[查询解析](../query-resolve/README.md)。
- 不负责：结果复制到应用缓冲的区间核对与二值归一，归[查询解析](../query-resolve/README.md)。
- 不负责：时间戳与管线统计的开始与结束，归[时间戳查询](../../commands/timestamp-queries/README.md)与[管线统计](../pipeline-stats/README.md)。三个入口按查询类型分别处理，本模块写其中的遮挡与二值遮挡。

## 依赖与被依赖

- 依赖[内部接口](../../backend/internal-api/README.md)的后端表：查询池的建立、主机复位与销毁，查询的开始与结束，查询结果的复制，缓冲拷贝、缓冲更新与屏障，内部计算着色器的派发。
- 依赖[渲染通道推断](../../render-targets/pass-inference/design.md)：通道开与关的两个钩子由它调用。
- 被[查询解析](../query-resolve/README.md)依赖：解析遮挡与二值遮挡时先汇集，再复制或归一。

## 本目录的文件

- [design.md](design.md)：同时开着的查询为什么共用一段、组与共用段、通道钩子、段与槽、关闭时的收尾、汇集的时机、设计选择与理由。
- [reference.md](reference.md)：两个表项的判定、两张表的结构、后端项、只读查询与日志行。
- [testing.md](testing.md)：单测分组与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

