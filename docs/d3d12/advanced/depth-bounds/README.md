---
id: D12-ADV-DBND
title: 深度范围测试
paths:
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_depth_stencil_vk.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_bundle.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_shader.h
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/d3d12/tests/d3d12_depth_stencil_vk_test.c
---
# 深度范围测试

深度范围测试（depth bounds test）：当前深度缓冲里的值落在 [Min, Max] 内的样本通过，其余丢弃。本驱动报告 `DepthBoundsTestSupported = TRUE`，在片元着色器的序言里读已存深度做这项检查，不打开 Vulkan 的固定功能 `depthBoundsTestEnable`。

## 职责

- 负责：能力 1006 的 `DepthBoundsTestSupported` 回答。
- 负责：深度模板状态里的 `DepthBoundsTestEnable` 收下，以及 `OMSetDepthBounds` 的界限在命令列表上的状态。
- 负责：绘制前把界限经后端表交进命令缓冲；没有深度模板视图时让测试恒通过。
- 负责：片元着色器的序言（读已存深度、丢弃不通过的样本、多重采样合成覆盖掩码）与提前深度测试的取舍。
- 不负责：深度测试、深度写与模板的固定功能状态，归[深度模板](../../gfx-pipelines/depth-stencil/README.md)（`D12-PSO-DS`）。
- 不负责：命令列表的动态状态与刷新次序，归[动态状态](../../draw/dynamic-state/README.md)（`D12-DRAW-DYN`）与[绘制](../../draw/draws/README.md)。
- 不负责：Bundle 的命令包录制与重放，归[命令包](../../draw/bundles/README.md)（`D12-DRAW-BNDL`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c` | 1006 的 `DepthBoundsTestSupported` |
| mesa 的 `src/panfrost/d3d12/d3d12_depth_stencil_vk.c`、`.h` | 深度模板状态的开关收下 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c`、`.h` | `pfnOMSetDepthBounds`、界限的列表状态与绘制前的刷新 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_bundle.c`、`.h` | Bundle 的命令包与重放 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c` | 变体键、没有像素着色器时的空片元着色器、提前测试被去掉的原因行 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | 片元序言 |
| mesa 的 `src/panfrost/vulkan/panvk_shader.h` | 图形系统值末尾的两个界限 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_cmd_draw.c` | 绘制准备按脏位填两个界限 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_draw.c` | 设界限的 PanVK 入口 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_depth_stencil_vk_test.c` | 状态收下的单测 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-ADV-DBND` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：序言、界限的来路、提前深度测试的取舍与代价、无参考的依据、Bundle 继承与设计选择。
- [reference.md](reference.md)：DDI 入口、接受的取值、返回码与日志行。
- [testing.md](testing.md)：单测的用例、探针 `-dbt` 的步骤与开发板上的检查。
- [troubleshooting.md](troubleshooting.md)：已知故障的现象、原因与处理。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->
