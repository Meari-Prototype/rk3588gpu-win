---
id: D12-PSO
title: 图形管线状态
paths: []
---
# 图形管线状态

图形管线状态把状态对象、渲染目标格式、采样描述与图元拓扑合成一个图形 PSO。状态对象是混合、深度模板与光栅化。绘制时可见的资源由图形根参数与各阶段 UAV 决定。共用数据：图形 PSO 汇总各状态对象；图形根参数的布局来自[描述符与根签名](../binding/README.md)。渲染目标格式与多重采样描述来自[纹理与格式](../textures/README.md)。边界：着色器的翻译与阶段链接归[图形着色器](../gfx-shaders/README.md)。渲染目标的绑定与屏障归[渲染目标与渲染通道](../render-targets/README.md)。管线缓存归[缓存与管线库](../cache/README.md)。本模块的状态对象、图形 PSO 组装与图形根参数都已实现。

## 下级模块

<!-- docs-tree:begin -->
- [状态对象](state-objects/README.md)（`D12-PSO-STOBJ`）：混合、深度模板、光栅化三种状态对象的建删。
- [混合与逻辑运算](blend/README.md)（`D12-PSO-BLEND`）：独立混合、双源、逻辑运算、alpha 转覆盖与写掩码。
- [光栅化](rasterizer/README.md)（`D12-PSO-RAST`）：填充与剔除、深度偏移与裁剪、线光栅化方式、强制采样数。
- [深度模板](depth-stencil/README.md)（`D12-PSO-DS`）：深度比较与写入，正反面模板与读写掩码。
- [图形 PSO 组装](graphics-pso/README.md)（`D12-PSO-GPSO`）：图形管线状态：渲染目标格式、采样描述、条带切断值与图元拓扑类型。
- [图形根参数](gfx-root-args/README.md)（`D12-PSO-GRARG`）：图形根参数，按阶段可见性上传。
- [所有阶段的 UAV](uav-all-stages/README.md)（`D12-PSO-UAVS`）：有副作用的顶点阶段选计算路径。
<!-- docs-tree:end -->
