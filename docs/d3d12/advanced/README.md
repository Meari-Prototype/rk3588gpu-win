---
id: D12-ADV
title: 高级能力与不支持项
paths: []
---
# 高级能力与不支持项

本模块汇总 D3D12 中硬件不直接支持的可选能力，统一决定每项能力报告什么、哪些能力改用计算模拟。下级模块各自写一项能力的条件与做法；这里写它们共用的前提与边界。能力位最终由[加载与设备](../loading/README.md)的能力查询入口对外回答，本模块只给每一项的结论。

改用着色器模拟的几项是光线追踪、网格着色器、采样器反馈与深度范围测试。光线追踪已实现层级 1.1：加速结构、内联光线查询、光追管线、追加、间接派发、`GeometryIndex()`、两个跳过图元的光线标志、管线配置 1 与工具可视化都由计算着色器与驱动代码完成，后端报光追管线时回答 1.2，没有测试开关，见[光线追踪](raytracing/README.md)。网格着色器已实现：网格与放大两段可建图形管线，`DispatchMesh`、间接执行的网格派发与 `PIPELINE_STATISTICS1` 的三项计数可用，内部设备启用网格特性时 `MeshShaderTier` 报 10，见[网格与放大着色器](mesh-shaders/README.md)。光线追踪与网格着色的计算派发建在[几何、细分与流输出接线](../gs-tess-so/README.md)提供的计算派发上；采样器反馈的转码走[命令派发](../commands/dispatch/design.md)的内部计算着色器。间接执行来自[查询、预测与间接绘制](../queries-indirect/README.md)。

不模拟、直接报告不支持的是可变速率着色、保守光栅化、光栅化有序视图与双精度。工作图、元命令与多节点同样报告不支持。几何、细分与流输出已经实现。采样器反馈报层级 0.9（两种反馈图、着色器写入、清除、拷贝、丢弃与转码已实现）；深度范围测试报支持，在片元着色器的序言里读已存深度判定；受保护内容只如实回答会话能力不支持，建资源与命令列表入口写原因拒绝；三维平铺资源不报层级 3，原因是 Mali 的布局无法按标准三维块映射。

除已实现的几项外，其余各项报告不支持，能力查询入口按各下级模块的结论回答。

## 下级模块

<!-- docs-tree:begin -->
- [光线追踪](raytracing/README.md)（`D12-ADV-RT`）：硬件没有，用计算模拟；性能低于有专用硬件的显卡。
- [网格与放大着色器](mesh-shaders/README.md)（`D12-ADV-MESH`）：硬件没有，用计算模拟，思路同几何着色器。
- [可变速率着色](vrs/README.md)（`D12-ADV-VRS`）：硬件没有；按全速率着色冒充不符合规范。
- [采样器反馈](sampler-feedback/README.md)（`D12-ADV-SFB`）：在着色器里模拟。
- [保守光栅化](conservative-raster/README.md)（`D12-ADV-CRAST`）：硬件没有这种光栅化模式，不报。
- [光栅化有序视图](rov/README.md)（`D12-ADV-ROV`）：硬件没有片元互锁，不报。
- [深度范围测试](depth-bounds/README.md)（`D12-ADV-DBND`）：用计算或着色器模拟。
- [双精度](fp64/README.md)（`D12-ADV-FP64`）：硬件没有 FP64，软件模拟太慢，与 D3D11 同样不报。
- [三维平铺资源](tiled-3d/README.md)（`D12-ADV-TIL3D`）：三维标准块在 Mali 的两种纹理布局里都凑不成 4 KiB 整页，无法按块映射；上游 PanVK 的结论相同。
- [工作图与通用程序](work-graphs/README.md)（`D12-ADV-WG`）：没有 GPU 端调度。
- [元命令](metacommands/README.md)（`D12-ADV-META`）：只给厂商专用算子用。
- [受保护内容](protected/README.md)（`D12-ADV-PROT`）：受保护资源会话能力如实报告不支持并写原因；真正的内容保护做不到。
- [多节点与跨适配器](multi-adapter/README.md)（`D12-ADV-MADPT`）：单 GPU，不适用。
- [线性代数与协作向量](linear-algebra/README.md)（`D12-ADV-LINAL`）：波内矩阵乘与协作向量要 Mali 第 11 代起的硬件，Mali-G610 是第 10 代。
<!-- docs-tree:end -->
