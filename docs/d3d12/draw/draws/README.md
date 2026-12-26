---
id: D12-DRAW-DRAW
title: 绘制与输入装配
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_cmd_shader.c
  - mesa:src/panfrost/d3d12/d3d12_draw_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.h
  - mesa:src/panfrost/d3d12/d3d12_draw_rules.h
  - mesa:src/panfrost/d3d12/d3d12_va_map.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
  - mesa:src/panfrost/d3d12/d3d12_device_panvk.c
---
# 绘制与输入装配

两种绘制；顶点与索引缓冲、拓扑与条带切断，以及绘制前的刷新次序。

## 本目录的文件

- [design.md](design.md)：PanVK 一侧的绑定图形各段、设图形状态、设补丁控制点数、输入装配与两类绘制、十二项动态状态、参数核对，命令列表一侧的输入装配状态、规则头与两类绘制的刷新次序（含条带切断随索引格式重算），以及后端表"绘制"一节的转接。
- [reference.md](reference.md)：输入装配的三个入口与两类绘制的两个入口、状态字段与访问器、刷新次序与条带切断的重算时机、派生值、规则头的函数与结果、按入口列出的日志行、与其它入口的关系。
- [testing.md](testing.md)：电脑上的三个用例（规则头逐值、输入装配三项、两类绘制）与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）、[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：[高级能力与不支持项](../../advanced/README.md)（`D12-ADV`）、[12_x 命令与状态扩展](../../cmd-12x/README.md)（`D12-X12`）、[几何、细分与流输出接线](../../gs-tess-so/README.md)（`D12-GTS`）、[系统组件验证](../../system-layers/README.md)（`D12-LAYR`）
<!-- docs-tree:deps:end -->
