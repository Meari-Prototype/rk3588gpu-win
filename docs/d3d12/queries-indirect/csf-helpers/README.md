---
id: D12-QRY-CSF
title: CSF 条件与循环辅助
paths:
  - mesa:src/panfrost/vulkan/csf/panvk_cond_render.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_cond_render.c
  - mesa:src/panfrost/vulkan/csf/panvk_cmd_buffer.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_meta.c
  - mesa:src/panfrost/vulkan/panvk_cmd_gs_params.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_predicate.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/tests/panvk_cond_render_test.c
---
# CSF 条件与循环辅助

命令流里的条件跳过包装、PanVK 的条件渲染状态，以及按缓冲计数循环的写法。

## 职责

- 负责：条件跳过的包装。谓词开着时，每次发作业之前录"载入 32 位谓词、按执行条件跳过整段"；谓词不开时一条指令也不录。包装住所有为绘制、派发与 meta 发出的 `RUN_IDVS`、`RUN_COMPUTE`、`RUN_FULLSCREEN`，含多层循环与间接绘制的整个循环，以及绘制与派发在录制期间发出的预编译内核。
- 负责：PanVK 条件渲染的状态与两个 Vulkan 入口（`CmdBeginConditionalRenderingEXT`、`CmdEndConditionalRenderingEXT`）、次级命令缓冲的继承、子队列的阶段映射。开始与结束都不录指令，只改命令缓冲的状态。
- 负责：meta 的关与恢复。谓词不覆盖 meta 时，`meta_compute_start` 与 `meta_gfx_start` 保存状态并关掉条件渲染，结束时恢复；`CmdClearAttachments` 恢复。
- 负责：PanVK 给 D3D12 用的设谓词入口 `panvk_d3d12_internal_cmd_set_predicate`。D3D12 前端不调 Vulkan 的两个入口，经这一项直接设同一份状态；谓词区间可以跨渲染通道的开与关。
- 负责：按缓冲计数循环的写法现状。PanVK 的间接绘制在 GPU 上取计数与条数上限的较小值（`cs_umin32`）并用 `cs_while` 循环；带计数缓冲的间接派发仍由前端逐条展开，不经命令流循环。
- 不负责：D3D12 的 `pfnSetPredication`、谓词状态与谓词区间，归[预测](../predication/README.md)（`D12-QRY-PRED`）。
- 不负责：间接绘制的签名与参数缓冲区间，归[间接绘制](../draw-indirect/README.md)（`D12-QRY-INDIR`）。
- 不负责：内部设备启用了哪些特性与扩展，归[设备模式](../../backend/device-mode/README.md)（`D12-PVK-DEV`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/vulkan/csf/panvk_cond_render.h` | 条件跳过的开始与结束帮助函数，只依赖命令流构造器 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_cond_render.c` | `CmdBeginConditionalRenderingEXT` 与 `CmdEndConditionalRenderingEXT` |
| mesa 的 `src/panfrost/vulkan/csf/panvk_cmd_buffer.h` | 命令缓冲上的条件渲染状态、`cond_render_flag`、包装宏、预编译内核的标志 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` | 命令缓冲的开始与复位、`CmdExecuteCommands` 写继承标志 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c`、`panvk_vX_cmd_dispatch.c`、`panvk_vX_cmd_gs.c`、`panvk_vX_cmd_precomp.c` | 各发作业处的包装与预编译内核的包装 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_cmd_meta.c` | meta 的关与恢复 |
| mesa 的 `src/panfrost/vulkan/panvk_cmd_gs_params.h`、`csf/panvk_cmd_buffer.h` | 三条子队列的阶段映射 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_predicate.c` | D3D12 一侧的设谓词入口与只读查询 |
| mesa 的 `src/panfrost/vulkan/panvk_vX_physical_device.c` | 扩展与两项特性的报告 |
| mesa 的 `src/panfrost/vulkan/tests/panvk_cond_render_test.c` | 单测 `panvk_cond_render_test` |

## 本目录的文件

- [design.md](design.md)：条件跳过的包装（包什么、不包什么与原因、每处用的暂存寄存器、预编译内核）、两个 Vulkan 入口与次级命令缓冲、D3D12 的设谓词入口、按缓冲计数循环的现状。
- [reference.md](reference.md)：包装的接口、三个 PanVK 入口与只读查询的原型、日志行、扩展与特性。
- [testing.md](testing.md)：单测、真后端用例、Vulkan 一侧的回归与开发板判据、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->
