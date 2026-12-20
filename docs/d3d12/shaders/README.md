---
id: D12-DXIL
title: DXIL 着色器与计算管线
paths: []
---
# DXIL 着色器与计算管线

DXIL 路径按顺序是：dxil-spirv 接入、容器、转 NIR、资源访问降低、编译接入、计算管线与 SM 6.0 能力。共用数据：绑定约定接到[描述符与根签名](../binding/README.md)的根签名布局与 PanVK 的资源表。编译结果由[缓存与管线库](../cache/README.md)留存。SM 6.0 的基线能力与[绑定层级 3 与着色器模型 6.x](../sm6/README.md)的报告衔接。边界：图形阶段的 DXBC 与输入输出归[图形着色器](../gfx-shaders/README.md)；NIR 到 Mali 指令的编译归用户态公共层。计算阶段与图形阶段的 DXIL 程序都按这条路径译成 SPIR-V：计算阶段已经能建成着色器与计算管线状态，1004 报 16 宽的波操作与 64 位整数；图形阶段的着色器对象、各段链接与管线状态归[图形着色器](../gfx-shaders/README.md)（`D12-GSH`），翻译入口是 `d3d12_shader_dxil_translate_gfx`。

## 下级模块

<!-- docs-tree:begin -->
- [dxil-spirv 接入](dxil-spirv/README.md)（`D12-DXIL-DXSPV`）：外部翻译库并入 mesa 子项目，三架构可编，登记许可。
- [DXIL 容器](dxil-container/README.md)（`D12-DXIL-CONT`）：DXIL 容器的各部件、特性位与哈希。
- [DXIL 转 NIR](dxil-to-nir/README.md)（`D12-DXIL-NIR`）：经 SPIR-V 进 NIR；失败写阶段与第一个不支持的操作。
- [资源访问降低（计算）](resource-lowering/README.md)（`D12-DXIL-LOWER`）：翻译库的绑定约定接到根签名布局与 PanVK 的资源表。
- [编译接入](compile-hook/README.md)（`D12-DXIL-HOOK`）：NIR 交 PanVK 编译，绕过着色器模块对象。
- [计算管线](compute-pso/README.md)（`D12-DXIL-CPSO`）：计算管线状态：工作组大小、共享内存与资源布局。
- [SM 6.0 能力](sm60/README.md)（`D12-DXIL-SM60`）：着色器能力与 SM 6.0 的回答；16 宽的波操作与 64 位整数。
<!-- docs-tree:end -->
