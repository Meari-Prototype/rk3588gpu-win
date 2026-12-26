---
id: D12-DRAW-TCOPY
title: 纹理拷贝
paths:
  - mesa:src/panfrost/d3d12/d3d12_tcopy_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_tcopy.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
  - mesa:src/panfrost/d3d12/d3d12_draw_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_present.h
---
# 纹理拷贝

缓冲与纹理、纹理之间、BC 格式与深度模板平面的拷贝。

## 本目录的文件

- [design.md](design.md)：职责划分、三项入口的判定与录制、图像布局的约定、区域参数的含义与设计选择。
- [reference.md](reference.md)：`CopyTextureRegion` 的表项与三种组合、三种布局、足迹换算、缓冲到纹理与纹理之间的计划、与命令列表和资源两方的接口、日志行。
- [testing.md](testing.md)：开发板判据（三种组合各由哪个子测试走到、判哪几行）与判据汇总表。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）、[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：[高级能力与不支持项](../../advanced/README.md)（`D12-ADV`）、[12_x 命令与状态扩展](../../cmd-12x/README.md)（`D12-X12`）、[几何、细分与流输出接线](../../gs-tess-so/README.md)（`D12-GTS`）、[系统组件验证](../../system-layers/README.md)（`D12-LAYR`）
<!-- docs-tree:deps:end -->
