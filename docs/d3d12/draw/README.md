---
id: D12-DRAW
title: 绘制、拷贝与 Bundle
paths: []
---
# 绘制、拷贝与 Bundle

绘制与输入装配、动态状态、纹理拷贝、纹理 UAV 清除与 Bundle 是图形命令的执行侧。绘制前由动态状态设视口、裁剪框与混合系数，输入装配读顶点与索引缓冲。纹理拷贝与 UAV 清除改资源内容。Bundle 在 CPU 侧记录、执行时重放，继承调用方的根签名、根参数与资源绑定，不继承管线状态、图元拓扑与视图实例掩码（[Bundle](bundles/README.md)）。共用数据：绘制用的图形管线状态与根参数来自[图形管线状态](../gfx-pipelines/README.md)。纹理拷贝与 UAV 清除要遵守[纹理与格式](../textures/README.md)的布局。屏障规则见[渲染目标与渲染通道](../render-targets/README.md)。边界：命令列表的创建与记录归[命令列表与计算命令](../commands/README.md)；呈现归[呈现与 DXGI](../present/README.md)。上述五类命令的执行侧都已实现，各自的现状见下级模块的 `README.md`。

## 下级模块

<!-- docs-tree:begin -->
- [绘制与输入装配](draws/README.md)（`D12-DRAW-DRAW`）：两种绘制；顶点与索引缓冲、拓扑与条带切断。
- [动态状态](dynamic-state/README.md)（`D12-DRAW-DYN`）：视口、裁剪框、混合系数、模板参考值与深度偏移。
- [纹理拷贝](texture-copy/README.md)（`D12-DRAW-TCOPY`）：缓冲与纹理、纹理之间、BC 格式与深度模板平面的拷贝。
- [纹理 UAV 清除](texture-uav-clear/README.md)（`D12-DRAW-TUCLR`）：纹理的 UAV 清除。
- [Bundle](bundles/README.md)（`D12-DRAW-BNDL`）：Bundle 在 CPU 侧记录，执行时重放；继承规则。
<!-- docs-tree:end -->
