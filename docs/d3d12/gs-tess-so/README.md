---
id: D12-GTS
title: 几何、细分与流输出接线
paths: []
---
# 几何、细分与流输出接线

Mali-G610 没有几何着色器、细分单元与流输出硬件，这组小模块把三者接到 PanVK 的计算模拟路径上。几何着色器由[几何着色器](geometry/README.md)提供：图形管线状态收几何句柄，几何段随顶点、外壳、域与片元各段一次编译并链接，几何段由 PanVK 降成计算作业。外壳与域着色器的接线归[外壳与域着色器](tessellation/README.md)：三种细分入口的对象与三组签名、细分规则头、管线状态的判定、补丁拓扑的绘制；流输出归[流输出](stream-output/README.md)：带流输出声明的顶点、几何与域程序、四个缓冲的捕获窗口与填充大小、流输出统计。多视口与裁剪距离由[多视口与裁剪距离](viewports-clip/README.md)提供：视口与裁剪框的有效上限按内部设备的多视口能力截到 16，1006 的视口号与层号输出能力位按适配器的硬件事实与几何着色器开关回答，裁剪与剔除距离经同一模拟路径生效。共用数据：模拟路径依赖[图形着色器](../gfx-shaders/README.md)的阶段编译与[DXIL 着色器与计算管线](../shaders/README.md)的计算派发。多视口的视口数据与[绘制、拷贝与 Bundle](../draw/README.md)的动态状态共用。边界：硬件没有这些单元这一事实写在[加载与设备](../loading/README.md)的能力缺口里；Vulkan 侧的模拟实现归 Vulkan 驱动。未细分的补丁作几何段输入归[几何着色器](geometry/README.md)，直送流输出归[流输出](stream-output/README.md)；两者的间接绘制仍不画（见几何着色器的设计）。

## 下级模块

<!-- docs-tree:begin -->
- [几何着色器](geometry/README.md)（`D12-GTS-GEOM`）：带几何着色器的管线交给 PanVK 的模拟路径；实例化与层号、视口号输出。
- [外壳与域着色器](tessellation/README.md)（`D12-GTS-TESS`）：外壳与域着色器的接线：控制点数、划分方式与输出拓扑。
- [流输出](stream-output/README.md)（`D12-GTS-SO`）：带流输出声明的几何着色器、流输出目标与填充大小、流输出统计。
- [多视口与裁剪距离](viewports-clip/README.md)（`D12-GTS-VPCLP`）：16 个视口与裁剪框；裁剪与剔除距离。
<!-- docs-tree:end -->
