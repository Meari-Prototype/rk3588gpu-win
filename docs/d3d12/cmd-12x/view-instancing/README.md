---
id: D12-X12-VINST
title: 视图实例化
paths:
  - mesa:src/panfrost/d3d12/d3d12_vinst_rules.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx_check.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_bundle.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_query.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_device.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/panfrost/vulkan/panvk_device.h
  - mesa:src/panfrost/vulkan/panvk_viewport_array.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_viewport_array.h
---
# 视图实例化

视图实例化与实例掩码：一条管线状态的多个视图各画进数组的一层，绘制时按掩码选视图。本驱动报层级 1。

## 职责

- 负责：命令列表表的 `pfnSetViewInstanceMask`（下标 57）——存 32 位掩码、复位为 0、置图形脏（管线状态带掩码标志时下一次绘制重选变体）、Bundle 上录成命令包。
- 负责：建图形管线状态时把 `D3D12DDI_VIEW_INSTANCING_DESC` 换成一份计划：层掩码、视图号表、视口表、要不要写视口号、变体份数与各变体的视图掩码、第一条错误，以及按变体逐个编译各段着色器。
- 负责：绘制一侧的有效层掩码与变体选择、把视图掩码交给开通道与图形状态、附件层数不够时写原因并跳过。
- 负责：视图带自己的视口号时，PanVK 编译顶点段按视图取视口记录（按设备打开，见 [design.md](design.md) 的"按视图选视口"）。
- 负责：多视图通道里分段查询的连续槽数（按通道视图掩码的位数取 N 个连续槽）。
- 不负责：Vulkan 多视图通道本身的语义与 PanVK 按掩码降低多视图，见 [platform.md](platform.md)。
- 不负责：管线状态的其余字段与各段着色器的编译，归[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)（`D12-PSO-GPSO`）与[图形阶段编译](../../gfx-shaders/stage-compile/README.md)（`D12-GSH-COMP`）。
- 不负责：`ViewInstancingTier` 的回答与建设备之后的核对，归[加载与设备的能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）。
- 边界：视图实例化只在图形管线状态上生效。`ViewInstanceCount` 为 0 的管线状态与不带视图实例化的管线状态逐条相同（规范规定个数 0 等同 1，见 [platform.md](platform.md)）。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`，PanVK 一侧相对 `src/panfrost/vulkan/`。

| 文件 | 内容 |
|---|---|
| `d3d12_vinst_rules.h` | 纯函数（header-only，`static inline`）：计划、层掩码、两张表、变体份数与下标、有效层掩码 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c`、`src/panfrost/d3d12/d3d12_pipeline_gfx_check.c`、`d3d12_pipeline_gfx.h` | 建管线状态收视图实例化：判定（`d3d12_pipeline_gfx_check.c`）、按变体编译、存摘要、缓存排除 |
| `d3d12_shader_dxil.c`、`.h` | 翻译选项 `add_view_instancing_options`：号 1、号 2 与占位的元描述符 |
| `d3d12_draw_types.h`（`d3d12_device.h` 包含它） | 前端结构 `struct d3d12_gfx_view_instancing`、两个特化常量号、渲染参数的 `view_mask` |
| `d3d12_cmd_draw.c`、`.h` | `pfnSetViewInstanceMask`、有效掩码与变体选择、层数核对 |
| `d3d12_cmd_pass.c`、`.h` | 开通道的视图掩码（`d3d12_cmd_pass_open_for_binding_mask`） |
| `d3d12_cmd_bundle.c`、`.h` | 掩码的命令包；重放开始时把调用方的掩码置 0 |
| `d3d12_cmd_query.c` | 多视图通道里的连续查询槽 |
| `d3d12_cmd_list_state.c` | Bundle 的允许清单 |
| `panvk_d3d12_draw.c`、`panvk_d3d12_gfx_shader.c` | 开通道收视图掩码、图形编译收视图掩码与特化信息 |
| `panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_device.h`、`panvk_d3d12_api_shader.h`、`panvk_d3d12_api_draw.h`） | 启用特性的名单与读回结构 |
| `panvk_d3d12_device.c` | 建内部逻辑设备时打开"按视图取视口号" |
| `panvk_device.h` | 设备的"按视图取视口号"一位（`per_view_viewport_index`） |
| `panvk_viewport_array.c`、`panvk_vX_shader.c` | 把设备的这一位作为 `per_view` 实参交给视口降低（说明在 `panvk_viewport_array.h`） |
| `../compiler/pan_nir_lower_viewport_index.c` | PanVK 编译器的视口降低 `pan_nir_lower_viewport_index`：`per_view` 为真时走按视图的一段（Vulkan 驱动与 D3D12 驱动共用） |
| `tests/d3d12_vinst_rules_test.c` | 规则头的单测（`D12-X12-VINST (rules)`） |
| `../vulkan/tests/panvk_viewport_array_test.c` | 视口降低的单测，用例 13、14 是多视图里按视图取视口号（套件 `panfrost`） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_backend.h` | 设备后端表的 cmd 子表 `struct d3d12_cmd_backend`：本模块的 `cmd_begin_rendering`、`cmd_bind_gfx_shaders`、`cmd_draw_indirect`、`cmd_draw_indirect_state`、`cmd_set_gfx_state`、`cmd_set_stencil_reference` |

## 本目录的文件

- [design.md](design.md)：多视图的做法、判定次序、两张表的位布局与样例、变体、有效掩码、按视图选视口、Bundle 的继承、分段查询的连续槽、多视图表达不了的三类形态的逐视图展开。
- [reference.md](reference.md)：表项与结构、计划的字段、两个特化常量号、全部原因行与详细行、`ViewInstancingTier` 与能力位。
- [platform.md](platform.md)：Vulkan 多视图的规则、PanVK 的能力报告、按掩码降低多视图与按视图的视口号、翻译库的选项、层级的含义。
- [testing.md](testing.md)：两个单测的分组、视口按视图生效的编译用例、探针 `-x12` 的视图实例化五项与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->
