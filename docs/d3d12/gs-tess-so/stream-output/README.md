---
id: D12-GTS-SO
title: 流输出
paths:
  - mesa:src/panfrost/d3d12/d3d12_so_rules.h
  - mesa:src/panfrost/d3d12/d3d12_shader.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx_check.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_so.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.c
  - mesa:src/panfrost/d3d12/d3d12_barrier_rules.h
  - mesa:src/panfrost/d3d12/d3d12_ebar_rules.h
  - mesa:src/panfrost/d3d12/d3d12_query_heap.c
  - mesa:src/panfrost/d3d12/d3d12_query_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_pool.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_query.c
  - mesa:src/panfrost/d3d12/internal_shaders/query_gather.comp
  - mesa:src/panfrost/vulkan/panvk_d3d12_xfb.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_cmd.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
---
# 流输出

流输出把图形着色器写出的顶点数据按应用的声明抄进应用的缓冲：带流输出声明的着色器对象、图形管线状态收下的声明与流输出表、捕获窗口与填充大小的绑定、变换反馈的开始与结束、查询堆里的流输出统计、屏障的阶段与访问位。

## 职责

- 负责：设备核心表的 `pfnCalcPrivateGeometryShaderWithStreamOutput` 与 `pfnCreateGeometryShaderWithStreamOutput`。两者与其余建着色器入口共用一份实现，收顶点（1）、几何（2）与域（4）三种程序头的字节码，把声明、原样的步长条数与 `RasterizedStream` 复制进对象；对象比普通着色器多一段流输出段。查询入口是 `d3d12_shader_get_stream_output`。
- 负责：图形管线状态的流输出判定。在顶点、几何、域三个句柄里找带流输出的对象、定源阶段与取字节码的句柄（`d3d12_so_route`），按 D3D11.3 功能规范的声明规则校验并计算流输出表（`d3d12_so_validate`、`d3d12_so_plan_build`），把表交给编译；`RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM` 时去掉片元段并置光栅化丢弃，为 1～3 时把流号交 Vulkan 的光栅化流号结构。
- 负责：命令列表表的 `pfnSOSetTargets`（下标 47）与三个录制钩子。捕获窗口的四个槽、填充大小所在的计数缓冲、变换反馈的开始与结束（换管线状态之前、`SOSetTargets` 时、通道将关）都在命令列表一侧；后端的绑定、开始与结束三项经后端表调用。
- 负责：流输出统计。查询堆收 `SO_STATISTICS`，背后是 `Count × 16` 字节的内联缓冲；`BeginQuery`、`EndQuery` 与解析收 `SO_STATISTICS_STREAM0`～`STREAM3`，跨渲染通道按段累加后由汇集着色器写回缓冲。
- 负责：传统屏障的 `D3D12DDI_RESOURCE_STATE_STREAM_OUT` 与增强屏障的 `D3D12DDI_BARRIER_ACCESS_STREAM_OUTPUT` 换算成变换反馈的阶段与三位访问位；三位访问要求这一侧等变换反馈阶段，由屏障的合成补上。
- 不负责：几何段与细分段的编译与链接、系统值的翻译。归[几何着色器](../geometry/README.md)与[外壳与域着色器](../tessellation/README.md)；本模块只决定流输出加在哪一段、按哪一段的输出签名算表。
- 不负责：Vulkan 一侧变换反馈的实现（变换反馈缓冲的绑定、开始与结束、`nir_xfb_info` 的降低与瓦片读写）。归 Vulkan 驱动（`VK-GTS-XFB`）；本模块经 `panvk_d3d12.h` 的入口调用它。
- 不负责：工作图的 `D3D12DDI_STATE_SUBOBJECT_TYPE_STREAM_OUTPUT`。归工作图与通用程序模块。
- 不负责：谓词本身。D3D12 没有流输出溢出查询，应用按解析出的两个字段自行比较，谓词归[预测](../../queries-indirect/predication/README.md)。

步骤与理由见 [design.md](design.md)。DDI 的结构、规则与限制见 [platform.md](platform.md)。接口、日志行与后端项见 [reference.md](reference.md)。测试见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_so_rules.h` | 规则头：常量、声明校验、流输出表的换算、管线状态的路由、`RasterizedStream` 的两个读法 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader.c`、`.h` | 带流输出的着色器对象、私有内存布局、`d3d12_shader_get_stream_output`、建成行 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | 两个带流输出的建着色器入口装进设备核心表 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c`、`src/panfrost/d3d12/d3d12_pipeline_gfx_check.c`、`d3d12_pipeline_gfx.h` | 路由、校验（`d3d12_pipeline_gfx_check.c`）、表的构建、根签名一位的检查、片元段的取舍、光栅化流号、缓存与管线库的排除、`so=` 建成行、流输出摘要 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_so.c`、`.h` | `pfnSOSetTargets`、捕获窗口的地址换算、三个录制钩子、列表上的流输出状态 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_area.c` | `pfnSOSetTargets` 装进命令列表表 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c` | 绘制准备里的两处调用（换管线状态之前、绑定管线状态之后） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_pass.c` | 通道将关的钩子，排在遮挡查询的钩子之前 |
| mesa 的 `src/panfrost/d3d12/d3d12_barrier_rules.h`、`d3d12_ebar_rules.h` | 变换反馈的阶段与三位访问位、按访问位补阶段 |
| mesa 的 `src/panfrost/d3d12/d3d12_query_heap.c`、`d3d12_query_rules.h` | `SO_STATISTICS` 堆的内联缓冲、四种查询类型与结果大小 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_pool.c` | 命令池按种类的查询池（遮挡与变换反馈两组） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_query.c` | 四种流输出统计查询的开始、结束、汇集与解析 |
| mesa 的 `src/panfrost/d3d12/internal_shaders/query_gather.comp` | 汇集着色器：每字段求和后覆盖写，按推常量的字段数循环 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_xfb.c` | 按流输出表在 NIR 上建 `nir_xfb_info` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_draw.c`、`panvk_d3d12_cmd.c` | 变换反馈缓冲的绑定、开始与结束，带流号的查询 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c` | 启用两项特性与 `VK_EXT_transform_feedback`、图形能力的十一项、空槽的 16 字节缓冲 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | 图形编译入口收流输出表 |
| mesa 的 `src/panfrost/d3d12/tests/` | 规则头、管线状态、命令列表、查询堆、PanVK 一侧与真编译的单测，逐项见 [testing.md](testing.md) |

## 本目录的文件

- [design.md](design.md)：流输出表的来历与换算、校验的判定次序、管线状态的路由、变换反馈的开始与结束、不光栅化与光栅化流号、缓存、流输出统计的分段与汇集、屏障、设计选择。
- [platform.md](platform.md)：DDI 的结构与常量、D3D11.3 规范的声明与溢出规则、填充大小的位宽与对齐、运行时一侧的规则与开发板实测、限制。
- [reference.md](reference.md)：三个 DDI 入口、建对象与建管线状态的日志行、后端表的项、PanVK 一侧的入口、启用特性与图形能力字段、查询的规则。
- [testing.md](testing.md)：单测名与覆盖内容、探针的六项子测试、开发板上要核对的项、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）
被依赖：无
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 流输出声明 | 运行时随带流输出的着色器对象交来的一张表，每条是流号、缓冲槽、寄存器号与四位掩码 |
| 间隔条目 | 寄存器号为 `0xffffffff` 的声明。只推进缓冲内的偏移，不写数据，缓冲里那几个字节保持原值 |
| 流输出表 | 本驱动把声明与源阶段的输出签名换成的一项一项"缓冲、字节偏移、流号、目标、位置号或系统值下标、第一个分量、分量个数"（`struct d3d12_so_plan`） |
| 源阶段 | 流输出加在哪一段：顶点、几何或域。没有几何段而有外壳与域段时是域段 |
| 句柄位置 | 带流输出的着色器对象落在哪个句柄：顶点、几何或域。它决定取字节码与签名的那一份 |
| 捕获窗口 | `SOSetTargets` 设给一个槽的 `BufferLocation`、`SizeInBytes` 与 `BufferFilledSizeLocation`，已换成堆的后端缓冲、偏移与截断后的大小 |
| 填充大小 | 一个槽已经写出的字节数，放在计数缓冲的 4 字节里；D3D12 没有 `DrawAuto`，应用自己读它换算间接参数 |
| 不光栅化 | `RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM`：哪条流都不送光栅化，管线不带片元段 |
| 光栅化流号 | `RasterizedStream` 为 1～3 时送去光栅化的那一条流 |
| 变换反馈 | Vulkan 的 `VK_EXT_transform_feedback`。PanVK 把流输出缓冲的写与计数推进做在瓦片读写路径上 |
| 流输出统计 | `SO_STATISTICS` 堆与四种流输出统计查询；一项结果是写出的图元数与需要的图元数两个 64 位值 |
| 字段数 | 一项查询结果有几个 64 位字段：遮挡 1、流输出统计 2。汇集着色器按它循环 |
