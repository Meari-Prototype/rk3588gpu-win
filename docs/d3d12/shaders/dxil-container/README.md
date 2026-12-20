---
id: D12-DXIL-CONT
title: DXIL 容器
paths:
  - mesa:src/panfrost/d3d12/d3d12_dxil_program.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_trace.h
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_program_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_corpus.h
---
# DXIL 容器

从运行时传入的着色器代码读出 DXIL 程序头：类型、着色器模型、DXIL 版本、位码的位置与长度，以及运行时给出的哈希。另判定计算阶段的工作组与共享内存上限。

DXIL 程序：从程序头开始的着色器代码。运行时把这一段传入驱动。

DXBC 容器：以 `DXBC` 开头的容器。其中名为 `DXIL` 的部分装着一段 DXIL 程序。

## 职责

- 负责：识别直接传入的 DXIL 程序，以及容器里的 `DXIL` 部分。读出类型、着色器模型（6.0～6.9）、DXIL 版本、位码指针与长度。复制运行时给出的 16 字节哈希。
- 负责：拒绝空指针、不合法的程序头或长度、类型与入口不符、着色器模型不在 6.0～6.9 之内、位码不是 `BC` `C0` `DE`。原因串写出对象、字段与取值。
- 负责：两种程序头的分路。只有 DXBC 令牌流（直接传入，或容器里没有 `DXIL` 部分而只有 `SHEX`/`SHDR` 部分）时，交给 [DXBC 容器与签名](../../gfx-shaders/dxbc-container/README.md)的读法识别与接受，本模块只核对种类与入口。
- 不负责：资源的根参数覆盖与按类别的个数。翻译入口的四个回调在转换时核对并累计（[DXIL 转 NIR](../dxil-to-nir/README.md)），每段程序只解析一次。
- 负责：计算阶段的上限。`d3d12_dxil_program_check_limits` 判定工作组的三个维度、三个维度的乘积与共享内存字节数。
- 不负责：把位码译成 SPIR-V。那一步归 [DXIL 转 NIR](../dxil-to-nir/README.md)（`D12-DXIL-NIR`）。
- 不负责：按根签名映射资源。映射规则归 [资源访问降低（计算）](../resource-lowering/README.md)（`D12-DXIL-LOWER`），本模块只调用它的纯函数核对覆盖。
- 限制：上限判定不写日志。

程序头的字段、类型码与原因串见 [reference.md](reference.md)。读取步骤、资源的覆盖与个数、上限的判定次序见 [design.md](design.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_program.h` | 程序头的纯函数 `d3d12_dxil_program_read`；上限的纯函数 `d3d12_dxil_program_check_limits` |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_trace.h` | `d3d12_shader_code_read_info`：程序头与容器的长度 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxil_program_test.c` | 程序头与上限的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c` | 翻译的单测，含按类别的资源个数 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxil_corpus.h` | 单测用的 DXIL 程序 |

程序头的纯函数不写日志，也不调用运行时的错误回调，调用方把原因串写入日志。

## 本目录的文件

- [design.md](design.md)：读取步骤、拒绝次序、位码指针的归属、设计选择。
- [reference.md](reference.md)：程序头布局、类型码、着色器模型、函数与原因串。
- [testing.md](testing.md)：语料的来历，以及程序头单测的输入与命令。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）、[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）、[绑定层级 3 与着色器模型 6.x](../../sm6/README.md)（`D12-SM6`）
<!-- docs-tree:deps:end -->
