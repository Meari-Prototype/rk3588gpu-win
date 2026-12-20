---
id: D12-RT-CLEAR
title: 清除与丢弃
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.c
  - mesa:src/panfrost/d3d12/d3d12_draw_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_pass.c
  - mesa:src/panfrost/d3d12/d3d12_texture_view.c
  - mesa:src/panfrost/d3d12/d3d12_layout_rules.h
  - mesa:src/panfrost/d3d12/d3d12_format.h
---
# 清除与丢弃

渲染目标与深度模板的清除（带矩形）、整视图清除推迟并入下一个渲染通道、`DiscardResource` 的整子资源丢弃。

## 本目录的文件

- [design.md](design.md)：三个表项的判定次序、清除值的换算、矩形与该 mip 尺寸的求交、通道内清、推迟与开小通道三条路径、整视图清除推迟的条件与安全性、丢弃按清零的做法与视图格式的选取、深度模板的面与只读标志。
- [reference.md](reference.md)：三个表项、与命令列表和渲染通道两方的接口、日志行。
- [testing.md](testing.md)：电脑上的单测与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[纹理与格式](../../textures/README.md)（`D12-TEX`）、[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
<!-- docs-tree:deps:end -->
