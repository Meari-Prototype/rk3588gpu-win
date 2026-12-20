---
id: D12-RT-BIND
title: 渲染目标绑定
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.h
  - mesa:src/panfrost/d3d12/d3d12_descriptor_heap_rules.h
---
# 渲染目标绑定

从 CPU 侧堆取 RTV、DSV 绑定渲染目标：`OMSetRenderTargets` 把颜色槽与深度模板槽的 CPU 句柄换成记录，存进命令列表的绑定快照。

## 本目录的文件

- [design.md](design.md)：入口的句柄换算与核对规则、绑定快照的取值、拒绝与日志。
- [reference.md](reference.md)：命令列表表项、快照结构与访问器、与纹理视图和命令列表两方的接口、日志行。
- [testing.md](testing.md)：电脑上的单测与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[纹理与格式](../../textures/README.md)（`D12-TEX`）、[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
<!-- docs-tree:deps:end -->
