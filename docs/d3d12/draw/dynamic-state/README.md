---
id: D12-DRAW-DYN
title: 动态状态
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
  - mesa:src/panfrost/d3d12/d3d12_rasterizer_vk.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.h
---
# 动态状态

视口、裁剪框、混合系数、模板参考值与深度偏移。

## 本目录的文件

- [design.md](design.md)：PanVK 一侧的五个入口、Y 翻转的换算位置、参数核对与设计选择；命令列表一侧的状态、缺省与刷新。
- [reference.md](reference.md)：命令列表一侧的四个入口、状态字段、刷新入口与日志行。
- [testing.md](testing.md)：电脑上的检查与上板核对。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）、[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：[高级能力与不支持项](../../advanced/README.md)（`D12-ADV`）、[12_x 命令与状态扩展](../../cmd-12x/README.md)（`D12-X12`）、[几何、细分与流输出接线](../../gs-tess-so/README.md)（`D12-GTS`）、[系统组件验证](../../system-layers/README.md)（`D12-LAYR`）
<!-- docs-tree:deps:end -->
