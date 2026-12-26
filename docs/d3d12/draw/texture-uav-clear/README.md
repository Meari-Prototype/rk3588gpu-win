---
id: D12-DRAW-TUCLR
title: 纹理 UAV 清除
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_clear.c
  - mesa:src/panfrost/d3d12/d3d12_uav_clear_rules.h
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
  - mesa:src/panfrost/d3d12/d3d12_draw_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_meta.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
---
# 纹理 UAV 清除

带 UAV 标志的纹理的清除：整张一次清，带矩形时在通道里按矩形清。

## 本目录的文件

- [design.md](design.md)：两种清除的分支、清除值按视图格式的换算、矩形的小通道、颜色附件用途与设计选择。
- [reference.md](reference.md)：两个表项、视图参数的读法、后端表的整张清除项、小通道的参数、与两方的接口、日志行与拒绝项。
- [testing.md](testing.md)：电脑上的用例与开发板上的 `draw_uavclr` 判据。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）、[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：[高级能力与不支持项](../../advanced/README.md)（`D12-ADV`）、[12_x 命令与状态扩展](../../cmd-12x/README.md)（`D12-X12`）、[几何、细分与流输出接线](../../gs-tess-so/README.md)（`D12-GTS`）、[系统组件验证](../../system-layers/README.md)（`D12-LAYR`）
<!-- docs-tree:deps:end -->
