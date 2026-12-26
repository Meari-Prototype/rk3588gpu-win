---
id: D12-DXIL-HOOK
title: 编译接入
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_compile_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_gfx_shader_compile_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_kmod.c
  - mesa:src/panfrost/vulkan/panvk_shader.h
  - mesa:src/panfrost/d3d12/d3d12_shader_backend.h
---
# 编译接入

把 SPIR-V 交给 PanVK 编译成 Mali 二进制，绕过着色器模块对象与管线对象。

D3D12 前端取得的是 SPIR-V 码流（由[DXIL 转 NIR](../dxil-to-nir/README.md)译出），不是 `VkShaderModule`。Vulkan 里把 SPIR-V 变成可执行的路径有两条：建模块再建管线，或扩展 `VK_EXT_shader_object` 的着色器对象。两条都要 Vulkan 对象与运行时状态，D3D12 前端一个也用不上。因此这一节直接调 PanVK 设备的 `shader_ops`：取 NIR 与 SPIR-V 选项、把码流译成 NIR、预处理、填编译信息、编译。这条路与 `vkCreateShadersEXT` 内部走的是同一组回调。

## 职责

- 负责：`panvk_d3d12_internal_shader_compile`，把一段 SPIR-V 编成 PanVK 的着色器对象，并回答二进制字节数、工作组三维与共享内存字节数。
- 负责：`panvk_d3d12_internal_shader_destroy`，放掉这个对象连同它占的 GPU 内存。
- 负责：`panvk_d3d12_internal_gfx_shader_compile`，把顶点段、可选的外壳与域两段（成对）、可选的几何段与可选的片元段的 SPIR-V 在同一次编译调用里编成一至五段 PanVK 着色器对象并链接；缺席的段不编。
- 负责：`panvk_d3d12_internal_gfx_shader_destroy`，按段放掉给出的各段对象。各段的编译步骤、链接与摘要见[图形阶段编译](../../gfx-shaders/stage-compile/README.md)（`D12-GSH-COMP`）。
- 负责：越界行为固定为存储缓冲与统一缓冲按 `robustBufferAccess`、图像按 `robustImageAccess` 编译，调用方不选择。两个编译入口相同。
- 负责：参数不合法、SPIR-V 译不成 NIR、链接或编译失败时各写一行原因（对象、字段与取值）。
- 不负责：把 DXIL 译成 SPIR-V。那一步归 [DXIL 转 NIR](../dxil-to-nir/README.md)（`D12-DXIL-NIR`）。
- 不负责：建描述符集布局与填写资源绑定。归[资源访问降低（计算）](../resource-lowering/README.md)（`D12-DXIL-LOWER`）。
- 不负责：管线状态对象与它保存着色器的时机。计算管线归[计算管线状态](../compute-pso/README.md)（`D12-DXIL-CPSO`），图形管线归[图形管线状态](../../gfx-pipelines/graphics-pso/README.md)（`D12-PSO-GPSO`）。

编译接入有两个入口：计算入口只收计算阶段的一段；图形入口收顶点段、可选的外壳与域两段（成对）、可选的几何段与片元段，一至五段在一次 `shader_ops->compile` 调用里链接，语法与 `vkCreateShadersEXT` 的链接阶段相同。网格着色器不在本模块；几何、外壳与域的接线归[几何着色器](../../gs-tess-so/geometry/README.md)与[外壳与域着色器](../../gs-tess-so/tessellation/README.md)。

步骤与理由见 [design.md](design.md)。函数、日志行与编译登记见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_shader.c` | 计算阶段的编译入口与销毁入口、五种拒绝与失败日志 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | 图形一至五段一起编与链接的入口、按段销毁入口、九种原因、十行拒绝与失败日志（每段的码流头各占一行） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_shader.h`） | "着色器"一节与"图形着色器"一节：六个原型、两个信息结构、图形状态子集 |
| mesa 的 `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | 只给 D3D12 的静态库 `d3d12_panvk_dev_shader`（含上面两份源文件，父级）；单测 `D12-DXIL-HOOK`、`D12-GSH-COMP` 的登记（`tests/meson.build`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_compile_test.c` | 计算阶段的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_gfx_shader_compile_test.c` | 图形一至五段的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_kmod.c`、`.h` | 单测共用的假 kmod 设备（内部设备的单测也用） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_backend.h` | 设备后端表的 shader 子表 `struct d3d12_shader_backend`：本模块的 `gfx_shader_compile`、`shader_compile` |

`panvk_d3d12_shader.c` 与 `panvk_d3d12_gfx_shader.c` 编进静态库 `d3d12_panvk_dev_shader`，不并进 `libpanvk`：Vulkan 驱动那一档的编译单元一个也不多。这个库与内部设备那份库一起链进 `rk3588gpu_umd12.dll` 与 D3D12 的单测。计算入口由前端的后端表调用，图形入口由图形管线状态的组装经同一后端表调用，两份源文件都在 DLL 里；库的导出仍只有 `OpenAdapter12`。

`panvk_shader.h` 不定义 `PAN_ARCH` 就报错，因此这份源文件单独编一份、带 `-DPAN_ARCH=10`。它读的字段在 v10、v12、v13 上偏移相同，理由与取值见 [design.md](design.md) 的"编译登记与 `PAN_ARCH`"。

## 本目录的文件

- [design.md](design.md)：为什么绕过着色器模块对象、计算阶段的编译步骤、图形一至五段的编译与链接、越界行为、入口名、空程序、所有权、编译登记与 `PAN_ARCH`、设计选择。
- [reference.md](reference.md)：各个入口的参数与返回、两个信息结构、日志行、编译登记、导出与大小。
- [testing.md](testing.md)：两个单测的输入与核对、假 kmod 设备、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）、[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）、[绑定层级 3 与着色器模型 6.x](../../sm6/README.md)（`D12-SM6`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 着色器对象 | PanVK 的 `struct panvk_shader`。编译产物：Mali 二进制已上传到 GPU 内存 |
| 变体 | 着色器对象里的 `struct panvk_shader_variant`。计算阶段与片元阶段各一个；顶点阶段有硬件与软件两个，摘要取硬件变体 |
| 链接 | 给出的各段在同一次编译调用里编：PanVK 按阶段次序倒着遍历，片元段的静态插值方式、外壳与域的执行模式在同一次调用里合到其余各段。PanVK 没有单独的链接入口 |
| 编译信息 | `struct vk_shader_compile_info`：阶段、NIR、鲁棒性状态、描述符集布局、推常量范围 |
| 空程序 | 一条指令也没有的着色器。Mesa 的打包器让它保持零字节 |
| 推常量 | 编译期交给 GPU 的常量区。这里按一条范围交给编译器，各段各一条 |
