---
id: D11-TESS-CHAIN
title: 补丁派发链
paths:
  - mesa:src/gallium/drivers/panfrost/pan_tess_plan.h
  - mesa:src/panfrost/lib/pan_tess_draw.h
  - mesa:src/gallium/drivers/panfrost/pan_tess.c
  - mesa:src/gallium/drivers/panfrost/pan_tess.h
  - mesa:src/gallium/drivers/panfrost/pan_context.h
  - mesa:src/gallium/drivers/panfrost/pan_tess_plan_test.c
  - mesa:src/gallium/drivers/panfrost/pan_tess_params.h
  - mesa:src/gallium/drivers/panfrost/pan_tess_chain.h
  - mesa:src/gallium/drivers/panfrost/pan_tess_chain_test.c
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_csf.h
  - mesa:src/gallium/drivers/panfrost/pan_index_range.h
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_tess.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_gs.c
---
# 补丁派发链

顶点、外壳、数图元、前缀和、写索引与域坐标的计算派发链。

## 职责

- 负责：每笔补丁绘制的计划：每实例补丁数、补丁总数、各缓冲的字节数与三段网格。
- 负责：六段派发依次完成：软件顶点、外壳、数图元、前缀和、写索引与写域坐标、域着色器绘制。
- 现状：每笔绘制的计划由 `pan_tess_plan.h` 的纯函数给出，驱动入口是 `pan_tess.c` 的 `panfrost_tess_plan_draw`（[设计](design.md)的"每笔绘制的计划"一节）。
- 现状：顶点与外壳两段已接成入口——`pan_tess.c` 的 `panfrost_tess_chain_vs_hull` 备好五块缓冲与两份参数，`pan_csf.c` 的 `csf_launch_tess_vs_hull` 派发两段（[设计](design.md)的"顶点与外壳两段"一节）。
- 现状：细分器三段已接成入口——`pan_csf.c` 的 `csf_launch_tess_tessellator` 依次派发细分器计数、前缀和、细分器写域点（[设计](design.md)的"细分器三段"一节）。
- 现状：绘制已接线——`panfrost_draw_vbo` 把 `MESA_PRIM_PATCHES` 整类分流到 `pan_cmdstream_tess.c` 的 `panfrost_tess_draw_vbo`：带索引或不带索引、直接绘制（含实例化与起始实例）、没有流输出的形态六段走满（rast 段即第 6 段的域着色器绘制，见[设计](design.md)的"rast 段"一节），光栅化被丢弃与域硬件变体为空二进制时整笔不画；有几何着色器时每笔分两遍、第 6 段换成几何链（[细分接几何着色器](../tess-gs-so/README.md)）；绑着流输出目标而几何槽里没有带流输出声明的着色器时整次不画并限次写原因（[设计](design.md)的"绘制接线"一节）。
- 现状：带索引的补丁绘制由 GPU 取索引——软件顶点参数指应用索引缓冲在起始索引处的 GPU 地址与可用项数，软件顶点着色器按派发线程号取索引、再加基准顶点；CPU 不读索引缓冲，越界的索引读到 0（[设计](design.md)的"带索引的取数"一节）。
- 依赖：`D11-TESS-TESS`（细分器内核与预编译）。每个补丁切成哪些图元由细分器提供。
- 依赖：`D11-TESS-PAN`（外壳的计算变体与输出布局）。计划里的输出控制点数与输出步长取自外壳的编译产物。
- 依赖：`D11-CS`（计算着色器）。派发链本身是一次次计算派发。

## 代码位置

| 内容 | 位置 |
|---|---|
| 每笔绘制的计划（纯函数） | mesa `src/gallium/drivers/panfrost/pan_tess_plan.h`；补丁数与四块参数缓冲的尺寸、划分与绕向的换算与 PanVK 共用 `src/panfrost/lib/pan_tess_draw.h` |
| 计划入口（取上下文与外壳的取值、拒绝时写原因） | mesa `pan_tess.c` 的 `panfrost_tess_plan_draw`，声明在 `pan_tess.h` 与 `pan_context.h` |
| 计划的单测 | mesa `pan_tess_plan_test.c` |
| 参数换算（计划之外，由声明选出内核并填静态字段） | mesa `pan_tess_params.h` |
| 两段参数的填法（纯函数：`poly_vertex_params` 与 `poly_tess_params`） | mesa `pan_tess_chain.h`，单测 `pan_tess_chain_test.c` |
| 两段的准备（分配五块缓冲、上传参数、记 sysval 地址） | mesa `pan_tess.c` 的 `panfrost_tess_chain_vs_hull`，声明在 `pan_context.h` |
| 本笔的线程栈块（派发前取一次，按架构编译） | mesa `pan_csf.c` 的 `GENX(csf_tess_take_stack)`，声明在 `pan_csf.h` |
| 带索引的取数（索引缓冲的 GPU 地址与可用项数、用户索引上传） | mesa `pan_tess.c` 的 `panfrost_tess_index_buffer`，填参数在 `pan_tess_chain.h` 的 `pan_tess_chain_fill_vertex_params`，越界规则在 `pan_index_range.h` |
| 两段的派发（按架构编译） | mesa `pan_csf.c` 的 `csf_launch_tess_vs_hull`，声明在 `pan_csf.h` |
| 细分器三段的派发（计数 → 前缀和 → 写域点，按架构编译） | mesa `pan_csf.c` 的 `csf_launch_tess_tessellator`，声明在 `pan_csf.h` |
| 细分器内核的派发包装 | mesa `pan_csf.c` 的 `GENX(panfrost_tess_launch_kernel)` 与 `GENX(panfrost_tess_launch_prefix_sum)`，声明在 `pan_tess.h` |
| 绘制接线（补丁拓扑分流、形态检查、五段派发的调用） | mesa `pan_cmdstream_tess.c` 的 `panfrost_tess_draw_vbo` 与 `panfrost_tess_single_draw` |

## 文档

- [设计](design.md)：每笔绘制的计划的取值、网格与设计选择，顶点与外壳两段、细分器三段的派发与段间等待，绘制接线的形态与次序，以及域取域而其余取外壳 NIR 的交接口径。
- [参考](reference.md)：输入、输出字段、结论与代码位置。
- [测试](testing.md)：单测的用例组、真实输入与结果。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
