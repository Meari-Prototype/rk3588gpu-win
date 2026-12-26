---
id: D12-X12-OPT
title: 其它 12_x 选项
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_bundle.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/d3d12_rasterizer_vk.c
  - mesa:src/panfrost/d3d12/d3d12_draw_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
---
# 其它 12_x 选项

12_x 的三个动态状态与相关能力位：正反面分开的模板参考值、动态深度偏移与动态条带切断。

## 职责

- 负责：命令列表表的三个入口——`pfnOmSetFrontAndBackStencilRef`（70）、`pfnRSSetDepthBias`（71）、`pfnIASetIndexBufferStripCutValue`（72）：存状态、置脏、Bundle 上录成命令包。
- 负责：正反两面参考值的存法与刷新（两值相同时 PanVK 录一条 `FRONT_AND_BACK`，不同录两条）。
- 负责：深度偏移与条带切断作为动态状态的取值规则——"自上一次设管线状态以来列表设过就取列表的值，否则取管线状态的值"，以及换管线状态时清掉"设过"。
- 负责：三个入口在 0110 版本上的行为与 D3D12 的语义一致；能力位由运行时按版本回答，驱动不另行回答。
- 不负责：深度偏移随光栅化描述进入管线状态对象的那一份、条带切断随管线状态交下来的那一份，归[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)（`D12-PSO-GPSO`）与[光栅化状态](../../gfx-pipelines/rasterizer/README.md）。
- 不负责：模板参考值在绘制中的使用（模板测试的正反面比较），归[深度模板状态](../../gfx-pipelines/depth-stencil/README.md)。
- 不负责：其余动态状态的入口，归[动态状态](../../draw/dynamic-state/README.md)（`D12-DRAW-DYN`）与[绘制与输入装配](../../draw/draws/README.md)（`D12-DRAW-DRAW`）。
- 不负责：Bundle 的记录与重放机制，归 [Bundle](../../draw/bundles/README.md)（`D12-DRAW-BNDL`）；本模块只多录三种命令包。
- 边界：`pfnOmSetAlphaBlendFactor`（69）不在本模块的实施范围内。头文件在 0092 与 0095 版的命令列表表里把这一项注为 `// unused`，应用侧也没有对应的公开入口；命令列表表里这一项保持通用的桩。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_cmd_draw.c`、`.h` | 三个入口、`depth_bias_set`、`strip_cut_set` 与两个脏位、换管线状态时清"设过"、深度偏移与条带切断的有效值 |
| `d3d12_cmd_bundle.c`、`.h` | 三种命令包（27、28、29）与重放时调用的入口 |
| `d3d12_cmd_list_state.c` | Bundle 的允许清单（三个入口） |
| `d3d12_cmd_area.c` | 命令列表表的填表（下标 70、71、72） |
| `d3d12_rasterizer_vk.c` | 深度偏移开关的规则（常数项或斜率项非 0） |
| `d3d12_draw_rules.h` | 条带切断与索引格式的相符判定 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c` | 1006 的其余字段，供对照；三个动态状态的能力不由驱动回答 |
| `panvk_d3d12_draw.c`、`panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_draw.h`） | PanVK 一侧的三个入口与十二项动态状态清单 |
| `tests/d3d12_cmd_draw_test.c` | 三个入口与刷新的用例 |

## 本目录的文件

- [design.md](design.md)：三个动态状态的规则、版本即能力、十二项动态状态的理由、换管线状态时的恢复，以及设计选择。
- [reference.md](reference.md)：表项与结构、脏位、命令包布局、全部原因行与详细行、1006 的三位。
- [platform.md](platform.md)：Vulkan 对动态状态的语义、D3D12 的版本与能力位、Vulkan 的深度偏移约束。
- [testing.md](testing.md)：单测的分组、探针 `-x12` 的四项与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->
