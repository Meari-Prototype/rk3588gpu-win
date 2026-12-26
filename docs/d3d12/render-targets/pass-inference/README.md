---
id: D12-RT-PASS
title: 渲染通道推断
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_fsc_rules.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_backend.h
---
# 渲染通道推断

分块渲染要推断渲染通道的起止、加载与存储（解析在通道结束之后单独执行）：D3D12 没有渲染通道，命令列表一侧按绑定的附件与录制的次序推断出开与关，经后端表的"绘制"一节交给 PanVK 一侧的动态渲染入口。

## 本目录的文件

- [design.md](design.md)：前端的推断规则（通道状态、开与结束的时机、渲染参数的计算、整视图清除的待清表），PanVK 一侧的动态渲染入口、附件与视图的来历、参数核对，以及后端表"绘制"一节的渲染参数换算。
- [reference.md](reference.md)：通道状态与四个入口、渲染参数的取值、与命令列表和后端表两方的接口、日志行。
- [testing.md](testing.md)：电脑上的单测与上板时要核对的项。
- [troubleshooting.md](troubleshooting.md)：开发板上出过的问题、原因与处理。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[纹理与格式](../../textures/README.md)（`D12-TEX`）、[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
<!-- docs-tree:deps:end -->
