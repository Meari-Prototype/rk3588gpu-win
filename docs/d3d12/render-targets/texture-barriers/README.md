---
id: D12-RT-TBAR
title: 纹理屏障
paths:
  - mesa:src/panfrost/d3d12/d3d12_barrier_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_barrier.c
---
# 纹理屏障

纹理的状态转换、子资源下标与图形状态的阶段与访问换算。

## 本目录的文件

- [design.md](design.md)：纹理的转换屏障、子资源下标的判定、状态位到阶段与访问的换算表（含图形状态的改动前后对照）、别名与拆分屏障。
- [reference.md](reference.md)：子资源判定的纯函数、换算表的取值、日志行。
- [testing.md](testing.md)：电脑上的单测与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[纹理与格式](../../textures/README.md)（`D12-TEX`）、[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
<!-- docs-tree:deps:end -->
