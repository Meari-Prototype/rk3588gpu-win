---
id: UMC-CC
title: Mali 着色器编译
paths: []
---
# Mali 着色器编译

上级：[用户态公共层](../README.md)。

Mali 着色器有两条来路：应用着色器在驱动进程里现场编译，libpan 与 libpoly 的内部着色器在构建前预编译。[Mali 编译器](compiler/README.md)（`UMC-CC-COMP`）是两条路共用的编译器；[预编译着色器](precompiled/README.md)（`UMC-CC-PRE`）管预编译产物。

SPIR-V 长向量（5～1024 个分量）在进入 Mali 编译器之前由 SPIR-V 前端降成数组与逐分量循环，Mali 编译器的优化循环再用 NIR 的循环合并把相邻的逐分量循环合成一个，见[着色器模型 6.x 的编译缺口](sm6-gaps/README.md)（`UMC-CC-SM6`）。

编译结果在 Windows 上还有一个去处：D3D9、Vulkan 与 OpenGL 打开 mesa 的磁盘着色器缓存之后，编译结果存进每用户目录，换驱动包后旧条目不命中，见[磁盘着色器缓存](disk-cache/README.md)（`UMC-CC-DISK`）。

## 从 NIR 到 Mali 指令

应用着色器以 NIR 进入编译器：Vulkan 驱动与 D3D 用户态驱动的着色器都经它编译。D3D 的 TGSI 着色器先由 gallium 的 tgsi_to_nir 翻成 NIR，翻译归 D3D 用户态驱动文档，本模块只管 NIR 之后。

1. NIR pass：本项目为 D3D 语义加了 `pan_nir_lower_vertex_id_zero_base`（改写 `SV_VertexID`），并加了 Vulkan 与 D3D 共用的多视口一组 pass（视口号先于位置的输出次序、按视口号取视口参数、片元按视口号判框）。见[编译器 › 本项目改了什么](compiler/README.md#本项目改了什么)。
2. 后端编译：Bifrost 或 Valhall 后端把 NIR 编成 Mali 指令。除 Windows 可移植部分外，本项目改了寄存器分配、溢出、调度与 Valhall 上 shuffle 的编法，并加了溢出自检、着色器转储与重放工具；各项与说明所在的位置见[编译器 › 本项目改了什么](compiler/README.md#本项目改了什么)，测试见 [testing.md](compiler/testing.md)。

预编译着色器的内核是 OpenCL C，入口不同：`mesa_clc` 先把它编成 SPIR-V，`panfrost_compile` 再调同一个 Mali 编译器编出机器码。这一步不在 Windows 上发生，见下一节。

## 预编译产物在构建里怎样生效

Windows 构建关掉 LLVM，编不出 `mesa_clc`，libpan 与 libpoly 的内核不能在 Windows 上现场编译。做法是把这一步挪到构建之前：

1. 生成：在 Linux 容器里运行 `mesa/pregen/regen.sh`。先用同一份源码编出 `mesa_clc`、`vtn_bindgen2`、`panfrost_compile` 三个主机工具，再把内核源编成 SPIR-V、NIR 构建代码与 Mali 机器码。见[预编译着色器 › 怎样重新生成](precompiled/README.md#怎样重新生成)。
2. 构建：`mesa/build.ps1` 缺省档传 `-Dpan-precomp-dir=<mesa/pregen>`，meson 把产物当源文件编进静态库，现场编译的 custom_target 全部跳过，也不再要求主机有 OpenCL 工具，见 `mesa/build.ps1` 的 `$Pregen` 与 `src/panfrost/libpan/meson.build`。
3. 消费：PanVK 链 libpan；gallium panfrost（D3D 用户态驱动的后端）链 libpan 与 libpoly。见[预编译着色器 › 构建时怎样被用上](precompiled/README.md#构建时怎样被用上)。

运行时只用架构 10 的产物，对应开发板的 Mali-G610；8 个架构都出是跟随上游 meson 的固定循环。见[预编译着色器 › 对应哪几代 GPU](precompiled/README.md#对应哪几代%20GPU)。

## 两个小模块怎样互相牵动

预编译产物的机器码由 `panfrost_compile` 调 [Mali 编译器](compiler/README.md)编出，编译器的输出变化会改变 `libpan_shaders_v<arch>.c` 的内容，见 `src/panfrost/clc/meson.build` 与 `src/panfrost/libpan/meson.build`。因此改了编译器、换了 mesa 版本或改了 `.cl` 内核源，都要重出预编译产物，判据见[预编译着色器 › 什么时候重新生成](precompiled/README.md#什么时候重新生成)。

## 下级模块

<!-- docs-tree:begin -->
- [Mali 编译器](compiler/README.md)（`UMC-CC-COMP`）：把 NIR 编译为 Mali 指令。
- [预编译着色器](precompiled/README.md)（`UMC-CC-PRE`）：预先生成 libpan 和 libpoly 内部着色器，构建时不需要 OpenCL 编译器。
- [磁盘着色器缓存](disk-cache/README.md)（`UMC-CC-DISK`）：在 Windows 上打开 mesa 的磁盘着色器缓存（上游在 Windows 上没有实现）：存放目录、大小上限、按驱动版本失效。D3D9、Vulkan 与 OpenGL 用它；D3D10/11 与 D3D12 用运行时的着色器缓存。
- [着色器模型 6.x 的编译缺口](sm6-gaps/README.md)（`UMC-CC-SM6`）：D3D12 着色器模型 6.x 用到的长向量（着色器模型 6.9）、图像 64 位原子、顶点阶段子组与 FP16 代码质量。
<!-- docs-tree:end -->
