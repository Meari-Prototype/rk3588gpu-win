---
id: D12-GSH
title: 图形着色器
paths: []
---
# 图形着色器

图形着色器的路径是：DXBC 容器取出字节码与签名，经 dxbc-spirv 翻成 SPIR-V，再进 NIR。顶点输入、阶段链接与插值、像素着色器系统值、阶段编译与资源访问降低各有分工。它们补上图形阶段特有的输入输出。共用数据：绑定约定与 dxil-spirv 一致，根签名布局来自[描述符与根签名](../binding/README.md)。五个阶段的变体键与编译缓存由[缓存与管线库](../cache/README.md)留存。资源访问降低的层级 2 规则与[绑定层级 3 与着色器模型 6.x](../sm6/README.md)的层级 3 规则衔接。边界：DXIL 与计算管线归[DXIL 着色器与计算管线](../shaders/README.md)；几何、细分与流输出的模拟归[几何、细分与流输出接线](../gs-tess-so/README.md)。上述功能在 D3D12 驱动里已由下级模块提供：顶点输入、阶段链接与插值、像素着色器系统值、阶段编译与资源访问降低都已接入图形管线状态与绘制。

## 下级模块

<!-- docs-tree:begin -->
- [DXBC 容器与签名](dxbc-container/README.md)（`D12-GSH-DXBC`）：DXBC 容器的着色器与签名部件。
- [DXBC 翻译接入](dxbc-spirv/README.md)（`D12-GSH-DBSPV`）：并入外部翻译库 dxbc-spirv，绑定约定与 dxil-spirv 一致。
- [顶点输入](input-layout/README.md)（`D12-GSH-INPUT`）：输入布局、格式、步进率与顶点号、实例号的基值。
- [阶段链接与插值](linkage/README.md)（`D12-GSH-LINK`）：各阶段按语义与寄存器匹配；插值方式；裁剪与剔除距离的映射。
- [像素着色器系统值](ps-sysvals/README.md)（`D12-GSH-PSSV`）：覆盖掩码、深度输出、模板参考值、采样号等系统值；提前深度。
- [图形阶段编译](stage-compile/README.md)（`D12-GSH-COMP`）：五个图形阶段的翻译选项与变体键。
- [图形资源访问降低与绑定层级 2](gfx-lowering/README.md)（`D12-GSH-LOWER`）：纹理、采样器与类型化 UAV 的降低；层级 2 的越界与空描述符。
<!-- docs-tree:end -->
