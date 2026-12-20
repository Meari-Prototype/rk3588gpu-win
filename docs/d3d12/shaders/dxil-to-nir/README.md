---
id: D12-DXIL-NIR
title: DXIL 转 NIR
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.h
  - mesa:src/panfrost/d3d12/d3d12_gfx_shader_key.h
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c
---
# DXIL 转 NIR

把 DXIL 程序的位码译成 SPIR-V，并给出编译后的入口名与工作组大小。SPIR-V 再交由编译接入，转成 NIR。

DXIL 程序：从程序头开始的着色器代码。运行时把这一段传入驱动。

位码：程序头之后、以 `BC` `C0` `DE` 开头的 LLVM 位码。翻译库读的是这一段，不是整个 DXBC 容器。

## 职责

- 负责：调用翻译库，把 `d3d12_dxil_program_read` 接受的位码译成 SPIR-V。
- 负责：顶点与像素两阶段的翻译入口 `d3d12_shader_dxil_translate_gfx`。两阶段与计算阶段共用同一套选项；顶点设输入的 vertex input 映射与输出映射，像素设输入映射，位置号表来自[图形阶段编译](../../gfx-shaders/stage-compile/README.md)的变体键。`SV_Position` 由翻译库发成 Vulkan 的内建变量，像素的 `SV_Target` 位置号是语义索引，两者都不经位置号回调。两阶段与计算阶段一样按根签名映射资源，转换前仍拒绝本段不处理的系统值，见该文档的"不支持的写法"。
- 负责：复制 SPIR-V 与编译后的入口名。调用方释放这两份内存。
- 负责：读出计算着色器的工作组三维。图形阶段没有工作组，三个维度回 0。
- 负责：SRV、UAV、CBV 与采样器四个重映射回调。四类都按根签名把资源落到翻译库的绑定（缓冲类与纹理的规则见[资源访问降低](../resource-lowering/README.md)，采样器与可见性匹配见[图形资源访问降低](../../gfx-shaders/gfx-lowering/README.md)），没有根参数覆盖、越过范围或类别不符时写出原因拒绝。
- 负责：把根描述符的个数与根常量段的字数交给翻译库，推常量按三段声明。
- 负责：环境变量 `RK_D3D12_DUMP_SHADERS` 的值恰为 `1` 时，把 DXIL 程序与 SPIR-V 写成二进制文件。
- 不负责：把 SPIR-V 转成 NIR。那一步归 [编译接入](../compile-hook/README.md)（`D12-DXIL-HOOK`）。
- 不负责：映射规则本身的定义（四套布局、堆内下标、拒绝条件）。那一步归 [资源访问降低（计算）](../resource-lowering/README.md)（`D12-DXIL-LOWER`）。
- 不负责：读取程序头。那一步归 [DXIL 容器](../dxil-container/README.md)（`D12-DXIL-CONT`）。

当回调没有安装时，翻译库把寄存器空间当作描述符集，把寄存器号当作绑定。带资源的着色器可以译完，绑定与根签名不一致。因此四个回调都安装好：四类都按根签名映射；没有根参数覆盖、越过范围或类别不符时写出原因并拒绝。

步骤、选项与落盘见 [design.md](design.md)。函数、日志行与文件名见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | 一次翻译、四个资源回调、落盘、图形两阶段的入口与拒绝 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.h` | `d3d12_shader_dxil_translate`、`d3d12_shader_dxil_translate_gfx` 与结果结构 |
| mesa 的 `src/panfrost/d3d12/d3d12_gfx_shader_key.h` | 图形阶段的变体键：阶段、点拓扑、输入输出的位置号表与比较函数（纯数据） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c` | 单测 |
| mesa 的 `src/panfrost/d3d12/tests/dxil/` | 语料的 HLSL 与生成脚本，图形阶段十四份 |

`d3d12_shader_dxil.c` 编进静态库 `d3d12umd_fe`。驱动入口不调用 `d3d12_shader_dxil_translate`，链接器不把这个编译单元收进 `rk3588gpu_umd12.dll`。导出仍然是 `OpenAdapter12` 一项。单测可执行文件调用该函数，并链接翻译库。

## 本目录的文件

- [design.md](design.md)：翻译步骤、选项（八个恒设、三个按设备能力打开）、波大小核对、四个回调、落盘开关、设计选择。
- [reference.md](reference.md)：函数、日志行、落盘文件名、选项取值。
- [testing.md](testing.md)：单测输入与核对。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）、[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）、[绑定层级 3 与着色器模型 6.x](../../sm6/README.md)（`D12-SM6`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 翻译库 | dxil-spirv。它把 DXIL 位码译成 SPIR-V |
| 工作组 | 计算着色器一次调度的线程数，三个维度 |
| 种类 | 翻译库的资源种类，例如原始缓冲、类型化缓冲、常量缓冲 |
| 空间 | HLSL 的 `space`，寄存器空间 |
| 寄存器 | HLSL 的 `register` 序号，例如 `u0` 的 0 |
