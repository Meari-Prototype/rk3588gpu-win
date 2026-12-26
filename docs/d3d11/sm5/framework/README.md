---
id: D11-SM5-FRAME
title: 翻译框架
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_priv.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
---
# 翻译框架

把 SM 5.0 与 11.1 的操作码传入独立文件的分派入口，按程序类型决定放行还是回错，并把翻译失败的第一条原因写进日志。

## 职责

- 负责：共用的翻译状态。`struct Shader_xlate` 与它用到的 `Shader_call`、`Shader_label`、`Shader_resource`、`SHADER_MAX_*` 容量放在 `ShaderTGSI_priv.h`，主翻译函数与各 SM5 文件用同一份。
- 负责：判定哪些操作码采用 SM5 分派。编号 113 及以后采用分派；4.x 的最后一条是 111（`sample_info`），112 是 10.1 的保留项。
- 负责：分派入口 `Shader_tgsi_sm5_opcode`。返回 true 表示已翻成 TGSI，返回 false 表示已记下原因。
- 负责：按程序类型放行。VS、PS、GS 的 4.x 与 5.0 采用原路径，CS 放行 4.0、4.1 与 5.0，HS 放行 5.0（声明与阶段折进 TGSI 外壳程序，见[外壳着色器的阶段](../hull/README.md)），DS 放行 5.0。
- 负责：失败原因。解析层的原因原样转出，没有分派的组写 `no translation dispatch ...`。
- 不负责：具体指令翻成什么 TGSI，归[位运算与类型转换](../bits/README.md)（`D11-SM5-BITS`）、[采样、导数与插值](../sample-eval/README.md)（`D11-SM5-SAMP`）、[计算阶段与组内共享内存](../compute-stage/README.md)（`D11-SM5-CS`）、[可读写资源的声明与读取](../uav-load/README.md)（`D11-SM5-ULOAD`）与[可读写资源的写入与原子](../uav-store-atomic/README.md)（`D11-SM5-UATOM`）。
- 不负责：token 流的拆解与操作码表，归[解析与操作码表](../parse/README.md)（`D11-SM5-PARSE`）。
- 不负责：`tgsi_to_nir` 一侧的支持，归[TGSI 到 NIR 的补充](../t2n/README.md)（`D11-SM5-T2N`）。
- 不负责：4.x 的翻译，归[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/sm4/README.md)（`D3D-SHD-SM4`）。

## 按程序类型放行

| 程序类型 | 放行的版本 | 结果 |
|---|---|---|
| 像素（PS） | 4.0、4.1、5.0 | 采用原路径，建 `MESA_SHADER_FRAGMENT` |
| 顶点（VS） | 4.0、4.1、5.0 | 采用原路径，建 `MESA_SHADER_VERTEX` |
| 几何（GS） | 4.0、4.1、5.0 | 采用原路径，建 `MESA_SHADER_GEOMETRY` |
| 计算（CS） | 4.0、4.1、5.0 | 建 `MESA_SHADER_COMPUTE`，指令由 SM5 分派处理；4.2 等其它版本回错。cs_4_x 是 vs_4_x 的指令集加计算着色器的线程编号输入、一个 UAV、原始与结构化缓冲、结构化的组内共享内存与 `sync`，操作码与编码都是 cs_5_0 已有的，翻译与 cs_5_0 相同 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 18.7.2.5 节]。11_0 设备同样收 cs_4_x：DXSDK 的 NBodyGravityCS11、HDRToneMappingCS11 与 ComputeShaderSort11 只编 cs_4_0 |
| 外壳（HS） | 5.0 | 建 `MESA_SHADER_TESS_CTRL`，声明与阶段交给 `ShaderTGSI_hs.c`；4.x 回错 |
| 域（DS） | 5.0 | 建 `MESA_SHADER_TESS_EVAL`，输入与三个细分声明交给 `ShaderTGSI_hs.c`；4.x 回错 |
| 其它 | — | 回错并写类型值 |

## 失败原因

三类来源，日志里只留第一条：

| 来源 | 原因原文示例 | 写在哪 |
|---|---|---|
| 解析器：无法识别、保留项、第二部分的项、坏形状 | `unsupported opcode D3D11_SB_OPCODE_ABORT (207) in ps_5_0: abort and debug_break are debug opcodes and are not supported` | `parser->error`，翻译器经 `SHADER_FATAL_FMT` 交给 `dx10_shader_fatal`（它保存原因的拷贝） |
| 解析器已读懂、翻译层没有对应分派 | `no translation dispatch for SM5 opcode <名字> (<编号>) yet` | `ShaderTGSI_sm5.c` 的 `sm5_reject_not_dispatched` |
| 程序类型或版本不放行 | `compute shader 4.2 is not supported (4.0, 4.1 and 5.0 only)`、`hull shader 4.0 is not supported (5.0 only)` | `Shader_tgsi_translate` 的头部 `switch` |

- 只记第一条原因，同时输出一行 `XXX` 与一行 `shader translation failure`，并把字节码落盘（`ShaderDump.cpp` 的 `dx10_shader_fatal`）。后续失败不覆盖第一条的文字。
- 原因文字用英文。
- 计算着色器里的 `dcl_input vThreadID` 一类声明是 4.x 的操作码携带 5.0 的操作数类型，由计算阶段模块处理。四个线程编号之外的操作数类型回错，原因写操作码编号与操作数类型。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_priv.h` | 共用翻译状态 `Shader_xlate`；`Shader_call`、`Shader_label`、`Shader_resource`；`Shader_tgsi_opcode_is_sm5`；分派入口与操作数翻译入口的声明；`SHADER_FATAL` 宏 |
| 同目录 `ShaderTGSI_sm5.c` | 分派入口 `Shader_tgsi_sm5_opcode` 的 `switch` 骨架；操作码名字表；`sm5_reject_not_dispatched`、`sm5_reject`、`sm5_dst_operand` |
| 同目录 `ShaderTGSI.c` | 主翻译函数 `Shader_tgsi_translate`：头部按程序类型放行、SM5 分派、失败原因取解析器的第一条 |
| 同目录 `ShaderSM5_test.c` | 程序类型回错与语料的用例。代码与判据归[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：共用状态、分派入口、程序类型放行与失败原因，设计选择。
- [testing.md](testing.md)：程序类型与整链的单测用例、开发板测试与验证记录。
