---
id: VK-GTS-STATS
title: 管线统计查询
paths:
  - mesa:src/panfrost/vulkan/panvk_query_pool.h
  - mesa:src/panfrost/vulkan/panvk_vX_query_pool.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_query.c
  - mesa:src/panfrost/vulkan/panvk_query_copy.h
  - mesa:src/panfrost/vulkan/tests/panvk_query_copy_test.c
  - mesa:src/panfrost/vulkan/csf/panvk_cmd_buffer.h
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/panfrost/vulkan/panvk_shader_variants.h
  - mesa:src/panfrost/vulkan/panvk_nir_lower_poly.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/panvk_cmd_gs_params.h
  - mesa:src/panfrost/libpan/draw_helper.cl
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_tess.c
  - mesa:src/panfrost/vulkan/panvk_cmd_tess_params.h
  - mesa:src/panfrost/libpan/statistics.cl
  - mesa:src/panfrost/libpan/tessellation.cl
  - mesa:src/poly/cl/tessellator.h
  - mesa:src/poly/geometry.h
---
# 管线统计查询

管线统计查询（`VK_QUERY_TYPE_PIPELINE_STATISTICS`）数一段命令期间各管线阶段做了多少活。Vulkan 有 11 个核心计数器，本项目数 11 个：输入装配顶点、输入装配图元、顶点调用、几何调用、几何图元、裁剪调用、裁剪图元、片元调用、细分控制着色器补丁数、细分求值着色器调用、计算调用 [SDK: include/vulkan/vulkan_core.h:2868-2878]。

每条结果里的计数器个数与次序由查询池创建时的标志位决定：启用的位按 `VkQueryPipelineStatisticFlagBits` 的位序压缩排列，没启用的位不占位置。

## 职责

- 创建、复位、销毁查询池。每条结果的报告个数等于启用的计数器个数。
- 挂上 `vkCmdBeginQuery`、`vkCmdEndQuery`、`vkCmdResetQueryPool`、`vkCmdCopyQueryPoolResults`、`vkGetQueryPoolResults` 五个入口点的统计查询分支。
- 按启用位压缩寻址：第 i 个计数器的地址是基址加 8 乘以比它低的启用位数。没启用的计数器指空地址，写被丢弃。
- 数输入装配顶点、输入装配图元、顶点调用，用 libpan 的预编译内核在绘制时累加；带图元重启时只数不是重启值的索引。
- 没有几何着色器时，裁剪调用与裁剪图元按输入图元数累加；有几何着色器时由几何路径的 pre-GS 段写。
- 数几何调用、几何图元：有应用的几何着色器时由 pre-GS 段累加。内部直通几何着色器不算，几何两项写汇点。
- 数片元调用：编进片元着色器，按 `popcount(sample_mask_in)` 原子加；只在应用打开 `pipelineStatisticsQuery` 时编进。这个计数器的刷缓存与置可用位排在片元作业之后，发在片元子队列上。
- 数计算调用：直接派发在命令流里加常数，间接派发由 libpan 内核乘工作组大小。
- 数细分控制着色器补丁数：直接绘制在命令流里加"每实例补丁数 × 实例数"；间接绘制由细分 setup 内核在取得补丁数后累加。管线里没有外壳着色器时这一项是 0。
- 数细分求值着色器调用：地址经 `poly_tess_params::statistic` 交给细分器，由它在分配每个补丁的域点时原子累加；直接与间接绘制走同一处。
- 多视图渲染通道里，第一条结果之外的结果写 0 并置可用位。
- 不负责：几何、裁剪两项在着色器一侧的写入时机，归[几何着色器模拟](../geometry/README.md)（`VK-GTS-GEOM`）；本模块只定义计数器口径与地址。
- 不负责：细分两个计数器的写入时机在细分链里的位置，归[细分模拟](../tessellation/README.md)（`VK-GTS-TESS`）；本模块只定义口径与地址。
- 图元生成查询（`VK_QUERY_TYPE_PRIMITIVES_GENERATED_EXT`，`VK_EXT_primitives_generated_query`）：数最后一个光栅化前阶段产生的图元，按顶点流分开。它不是管线统计的 11 个计数器之一，口径与接法见 [design.md](design.md) 的"图元生成查询"。
- 不负责：查询池里时间戳、遮挡与流输出查询的实现，归相应的模块；本模块共用它们的结果复制与可用位代码。
- 不负责：查询之间的同步。Begin 与 End 之间的工作要按 Vulkan 规范自己排序。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 查询池、结果布局与寻址 | `VK-GTS-STATS-POOL` | 池子的创建校验、报告个数、压缩寻址算式、CPU 读回 | `panvk_query_pool.h`；`panvk_vX_query_pool.c`；`panvk_nir_lower_poly.c` 的 `panvk_nir_stat_query_address` |
| 输入装配、顶点与计算调用 | `VK-GTS-STATS-IA` | 绘制前用 libpan 内核累加输入装配两项与顶点调用，派发时累加计算调用 | `csf/panvk_vX_cmd_draw.c` 的绘制准备；`csf/panvk_vX_cmd_dispatch.c`；`panvk_cmd_gs_params.h` 的 `panvk_pipeline_stat_addr`、`panvk_dispatch_plan_get`；`src/panfrost/libpan/statistics.cl` |
| 几何、裁剪与片元调用 | `VK-GTS-STATS-GSFS` | pre-GS 写几何两项与有几何着色器时的裁剪两项，片元着色器原子加片元调用 | `src/poly/cl/geometry.cl`；`panvk_nir_lower_poly.c` 的 `panvk_nir_lower_fs_stats`；`panvk_vX_shader.c` 的编入条件 |
| 细分两项 | `VK-GTS-STATS-TESS` | 外壳补丁数按补丁数 × 实例数累加（直接绘制走命令流，间接绘制走 setup 内核）；域着色器调用数由细分器分配域点时原子加 | `csf/panvk_vX_cmd_tess.c` 的 `cmd_tess_launch_chain`、`cmd_tess_launch_chain_indirect`、`cmd_tess_upload_indirect_params`；`panvk_cmd_tess_params.h` 的 `panvk_tess_fill_direct_params`；`src/poly/cl/tessellator.h` 的 `poly_heap_alloc_points`；`src/panfrost/libpan/tessellation.cl` 的 `panlib_tess_setup_indirect` |
| 任务与网格调用 | `VK-GTS-STATS-MESH` | 任务着色器调用数（位 11）与网格着色器调用数（位 12）与核心十一项共用结果布局与压缩寻址；位 13 拒绝创建 | `csf/panvk_vX_cmd_mesh.c` 的两位计数；`panvk_query_pool.h` 的支持位与结果布局 |
| Begin/End、复位、复制与可用位 | `VK-GTS-STATS-LIFE` | 两条收尾路径、片元收尾链、多报告循环、多视图、复制结果的字宽与可用位 | `csf/panvk_vX_cmd_query.c` 的 `panvk_cmd_begin_stats_query`、`panvk_cmd_end_stats_query`、`panvk_cmd_reset_queries`、`panvk_copy_query_results`、`panvk_cmd_signal_stats_available_on_fragment`；`panvk_query_copy.h` |

## 代码位置

| 位置 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_query_pool.h` | 支持的计数器位、每条结果的值个数、按启用位压缩的地址算式 |
| `src/panfrost/vulkan/panvk_vX_query_pool.c` | 查询池创建（报告个数与启用位校验）、CPU 读回结果与可用位 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_query.c` | Begin 与 End、复位、复制结果、置可用位；多报告查询的清零 |
| `src/panfrost/vulkan/panvk_query_copy.h` | 复制结果时一条结果的布局：字宽、可用位的偏移与宽度、结果值是否只在可用时写、一批的条数；遮挡、图元生成、流输出查询共用 |
| `src/panfrost/vulkan/tests/panvk_query_copy_test.c` | 上一行布局的主机单测 |
| `src/panfrost/vulkan/csf/panvk_cmd_buffer.h` | 命令缓冲状态里的进行中查询：结果基址与启用位 |
| `src/panfrost/vulkan/panvk_vX_shader.c` | 统计地址按启用位压缩寻址；片元着色器按能力打开编进片元调用计数 |
| `src/panfrost/vulkan/panvk_nir_lower_poly.c` | 统计地址算式与"几何两项看 api_gs"的条件；片元调用计数的 NIR |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | 绘制时的输入装配与顶点调用计数；没有几何着色器时的裁剪两项；图元生成查询按输入拓扑累加的一路（`update_prims_generated_query`） |
| `src/panfrost/vulkan/panvk_cmd_gs_params.h` | 图元生成查询的三个纯函数：计数来源、几何链的记账三段发不发、一个流的计数器接到哪里 |
| `src/panfrost/libpan/draw_helper.cl` | 图元生成查询的两个计数内核：`panlib_update_prims_generated_query_indirect`、`panlib_update_prims_generated_query_restart` |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c` | 派发时的计算调用计数 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c` | 细分的两个计数器：外壳补丁数的命令流加法与间接 setup 的入参，域着色器调用数的地址；图元生成查询接 poly 计数器、计数槽与细分一路的计数内核 |
| `src/panfrost/vulkan/panvk_cmd_tess_params.h` | 直接绘制的 `poly_tess_params::statistic` 填法 |
| `src/panfrost/libpan/statistics.cl` | 三个计数内核：`panlib_increment_ia`、`panlib_increment_ia_restart`、`panlib_increment_cs_invocations` |
| `src/panfrost/libpan/tessellation.cl` | `panlib_tess_setup_indirect` 累加外壳补丁数（补丁数 × 实例数） |
| `src/poly/cl/tessellator.h` | 细分器分配域点时原子加域着色器调用数 |
| `src/poly/geometry.h` | 内核共用的计数算式与"空指针不写"的规则 |

## 能力与限制

| 项 | 现状 |
|---|---|
| `pipelineStatisticsQuery` 特性 | v10 报 `true`，`RK_VK_GS=0` 时 `false`；11 个计数器都已接上 |
| 支持的计数器 | 位 0～12 接受创建（`0x1fff`：核心 11 位与任务、网格两位）；位 13（簇剔除）及以后拒绝创建；启用位为 0 也拒绝创建。日志写设备、字段取值与支持的位；同一个原因只写前 4 次，之后每 1024 次写一行 |
| 结果个数 | 每条约 1～13 个 64 位值，等于启用的位数；可用位在最后一个值之后 |
| 计数器位宽 | 每个计数器 32 位（poly 与 libpan 的计数都是 32 位），结果的高 32 位由 Begin 清零后一直为 0 |
| 片元调用计数 | 只在应用打开 `pipelineStatisticsQuery` 时编进片元着色器；不打开时二进制不变 |
| 多视图 | 第一个视图之外的结果写 0 并置可用位 |
| 图元生成查询 | v10 报 `VK_EXT_primitives_generated_query` 与 `primitivesGeneratedQuery`、`primitivesGeneratedQueryWithRasterizerDiscard`、`primitivesGeneratedQueryWithNonZeroStreams` 三个特性，`RK_VK_GS=0` 时都不报。应用的几何着色器按流数它输出的图元；只有细分时数细分器生成的图元；其余按输入拓扑数。计数在光栅化之前取，光栅化丢弃与不写位置都不影响。可以与同一个流上的流输出查询同时开 |
| 图元生成查询的位宽 | 32 位累加，结果的高 32 位由 Begin 清零后一直为 0 |
| 间接细分绘制加几何着色器 | 这类绘制整个被丢弃（见[细分模拟](../tessellation/README.md)），图元生成查询也不计数 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）、[几何、细分与流输出接线](../../../d3d12/gs-tess-so/README.md)（`D12-GTS`）、[图形](../../commands/graphics/README.md)（`VK-CMD-GFX`）
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panfrost` 套件 | 本模块的主机单测 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost` |
| L1 | `vkgeom -stats`、`-tess` 的 `tess-stats` | 统计组与细分两位 | `mesa\tests\out\x64\vkgeom.exe -stats -d <设备号> --validate` |

## 本目录的文件

- [design.md](design.md)：结果布局与寻址、状态归属、Begin 与 End、各计数器的累加位置、复位与复制、屏障与设计选择。
- [testing.md](testing.md)：测试程序 `vkgeom` 的 `-stats` 组、范围表、在电脑上运行、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：录制时断言、计算调用计数为 0、复位后复制读到可用位非 0 的查法；在开发板上不装包换用自己编的驱动。
