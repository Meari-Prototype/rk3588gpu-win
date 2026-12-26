---
id: D11-SM5-PARSE
title: 解析与操作码表
paths:
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.h
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
---
# 解析与操作码表

把 D3D 的字节码 token 流拆成逐条指令，按操作码表提供目的与源操作数的个数，并把 SM5 与 11.1 的操作数、扩展记号与声明字段填进解析结果。

## 职责

- 负责：SM 5.0、11.1 与 WDDM 1.3 反馈类的操作码常量与表项，编译期与 WDK 头的枚举名逐个同值核对。
- 负责：SM5 声明的专用字段：线程组、组内共享内存、UAV 的维度与标志、结构化步长、全局标志、同步范围。
- 负责：扩展操作码记号链的读取，以及 5.0 新增的资源维度与资源返回类型两种记号。
- 负责：SM5 新增操作数类型的含义与分量个数，允许 0 分量的类型，操作数类型与下标表示的校验。
- 负责：不支持的操作码在解析时回错。原因用英文，含阶段、版本、操作码名字与编号。
- 不负责：头部取指、操作数拆解、下标表示与坏输入的通用校验，归[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/sm4/README.md)（`D3D-SHD-SM4`）。本模块只写 5.0 与 11.1 加进去的部分。
- 不负责：指令到 TGSI 的映射，归[翻译框架](../framework/README.md)（`D11-SM5-FRAME`）与各指令组的小模块。
- 不负责：语义检查。资源格式与维度是否搭配、UAV 槽位、线程组上限、共享内存总量在翻译层检查。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 操作码表与常量 | `D11-SM5-PARSE-OPTAB` | 5.0 起的操作码常量、表项与编译期核对；表项提供目的与源个数、控制位标志与回错原因 | `ShaderParse.h` 的操作码常量；`ShaderParse.c` 的 `opcode_info` 的 5.0 段与 `static_assert` 段 |
| 声明字段 | `D11-SM5-PARSE-DCL` | 读声明的控制位与尾部字段，校验保留位，计算共享内存的字节数 | `ShaderParse.c` 的 `Shader_parse_opcode` 的声明分支与尾部字段段；`ShaderParse.h` 的 `dx10_global_flags`、`dx10_thread_group`、`dx10_tgsm` |
| 操作数类型 | `D11-SM5-PARSE-OPND` | 5.0 新增操作数类型的含义与分量个数；0 分量允许的类型；类型上限与下标表示的校验 | `ShaderParse.c` 的 `operand_type_is_zero_component`、`check_operand` |
| 扩展记号与资源类型 | `D11-SM5-PARSE-EXTOK` | 扩展操作码记号链；资源维度与四个分量返回类型的解码与校验 | `ShaderParse.c` 的 `parse_extended_opcode_tokens`、`check_resource_dimension`、`check_resource_return_types`、`parse_resource_return_type_token` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/ShaderParse.h` | 解析结果结构 `Shader_header`、`Shader_operand`、`Shader_opcode`；`dx10_global_flags`、`dx10_thread_group`、`dx10_tgsm`；操作码常量；错误缓冲 |
| 同目录 `ShaderParse.c` | 操作码表 `opcode_info` 与静态断言；`Shader_parse_init`；操作数与扩展记号的读取；`Shader_parse_opcode`；错误缓冲的写入与读取 |
| 同目录 `ShaderSM5_test.c` | 本模块的用例。代码与判据归[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：四个微模块的触发条件与流程，设计选择。
- [reference.md](reference.md)：操作数类型、扩展记号、声明字段、仍回错的操作码四张表。
- [testing.md](testing.md)：解析类的单测用例、开发板测试与验证记录。
