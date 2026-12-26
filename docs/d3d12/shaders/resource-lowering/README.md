---
id: D12-DXIL-LOWER
title: 资源访问降低（计算）
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/d3d12/d3d12_dxil_bindings.h
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_bindings_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_compile_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_kmod.c
---
# 资源访问降低（计算）

翻译库的绑定约定接到根签名布局与 PanVK 的资源表。

D3D12 的计算着色器经翻译库把资源访问统一改成描述符堆里的下标：每张资源表给一个堆内起点，着色器按"表偏移 + 表内起点 + 寄存器偏移"取下标。这一节在 PanVK 一侧建出这套绑定用的四套描述符集布局（第 3 套是当前根签名的静态采样器集合），并把四套交给编译入口。描述符堆的内存、视图的填写与硬件资源表的绑定归[描述符与根签名](../../binding/README.md)（`D12-BIND`）。

## 职责

- 负责：`panvk_d3d12_internal_binding_layouts_create`，建四套描述符集布局：第 0 套是 CBV/SRV/UAV 堆，第 1 套是采样器堆，第 2 套是与堆同下标的辅助数组，第 3 套是当前根签名的静态采样器集合（2032 个绑定，绑定 i 是 1 个采样器）。
- 负责：`panvk_d3d12_internal_binding_layouts_destroy`，收回这四套布局。
- 负责：建每一套之前经设备的 `GetDescriptorSetLayoutSupport` 核对；不支持时写套号、类型与个数并失败。
- 负责：规定辅助数组每个下标的字节位置，以及三个翻译库选项（`BINDLESS_TYPED_BUFFER_OFFSETS`、`BINDLESS_OFFSET_BUFFER_LAYOUT`、`PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING`）的取值与单位。
- 负责：四个重映射回调按映射规则把 SRV、UAV、CBV 落到翻译库的绑定（表里的 SRV 与 UAV 另给辅助数组的偏移与计数器绑定）；没有覆盖、越界与类别不符时写原因拒绝；推常量按三段把根描述符个数与根常量字数交给翻译库。
- 不负责：把 DXIL 译成 SPIR-V 本身。归 [DXIL 转 NIR](../dxil-to-nir/README.md)（`D12-DXIL-NIR`）与[编译接入](../compile-hook/README.md)（`D12-DXIL-HOOK`）。
- 不负责：描述符堆的内存、描述符的拷贝与硬件资源表的绑定。归[描述符与根签名](../../binding/README.md)（`D12-BIND`）。
- 不负责：纹理与采样器的降低、静态采样器。归图形着色器（`D12-GSH`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_shader.c` | 四套布局的建拆入口与支持核对、辅助数组的布局、第 3 套静态采样器集合的布局 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_shader.h`） | "着色器"一节：`struct panvk_d3d12_binding_layouts` 与两个原型，编译入口的布局参数 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_bindings.h` | 资源到翻译库绑定的映射规则（纯函数）：三类根参数、堆里的描述符类型、辅助数组的偏移与计数器绑定、拒绝原因；辅助数组的字节位置与选项取值 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | 四个重映射回调（调用映射规则）、三个辅助数组选项、推常量两个设置入口与拒绝日志 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxil_bindings_test.c` | 单测：各类别与种类、空间 0 与 1、寄存器边界、无界范围、拒绝、与根签名两个序号查询的对齐、辅助数组的绑定与字节位置 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c` | 单测（第 21 项）：步长 2 字节的半精度结构化缓冲按开发板实测的根签名形状翻译，读第 2 套的偏移数组 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_compile_test.c` | 单测：四套布局能建能拆、第 3 套绑定 i 的描述符位置、1,000,000 个可变类型描述符被接受、编译入口收四套、带资源与带计数器与带静态采样器的语料编成非空二进制 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_kmod.c`、`.h` | 单测共用的假 kmod 设备 |

四套布局的建与拆经设备分发表（`device->vk.dispatch_table`）进 PanVK 按架构的入口，本节的代码不引用带架构后缀的符号。

## 本目录的文件

- [design.md](design.md)：为什么用四套布局、四套的取值、辅助数组的字节位置与翻译库在堆模式下读它的位置、资源到翻译库绑定的映射表与拒绝、四个回调与推常量的接线、设计选择。
- [reference.md](reference.md)：两个入口的参数与返回、四套布局的数值、辅助数组的字节表与选项取值、回调填的成员、日志行。
- [testing.md](testing.md)：单测的输入与核对、验证记录。
- [troubleshooting.md](troubleshooting.md)：绑定映射导致的翻译失败，按现象、原因、怎么查与处理记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）、[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）、[绑定层级 3 与着色器模型 6.x](../../sm6/README.md)（`D12-SM6`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 堆 | 描述符堆。CBV、SRV、UAV 与采样器都放在里面，着色器按堆内下标取 |
| 可变类型描述符 | `VK_DESCRIPTOR_TYPE_MUTABLE_EXT`。同一个绑定里的元素可以是几种描述符类型之一 |
| 辅助数组 | 第 2 套 0 号绑定的一个 SSBO。每个堆内下标一项，携带那一项的偏移、元素个数与 UAV 计数器地址 |
| 表偏移 | 一张资源表在堆里的起点，编译期作为根常量的一段交给着色器 |
| 推常量 | 编译期交给 GPU 的常量区。根常量、根描述符与表偏移都按它交给着色器 |
