---
id: D11-SM5-BITS
title: 位运算与类型转换
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_priv.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
---
# 位运算与类型转换

把 SM 5.0 的位运算、位域、半精度与 32 位浮点的相互转换、按分量取倒数，以及 11.1 的字节差和翻成 TGSI。

## 职责

- 负责：`countbits`、`bfrev` 与 `firstbit_*` 三条，按 D3D 的计数方向换算结果。
- 负责：`ubfe`、`ibfe`、`bfi` 三条位域指令，位宽与偏移先取低 5 位。
- 负责：`swapc` 的条件交换，`uaddc`、`usubb` 的进位与借位。
- 负责：`rcp` 按分量展开，`f16tof32`、`f32tof16` 的位级换算。
- 负责：11.1 的 `msad` 按字节展开成整数运算。
- 负责：19 条双精度指令回错，原因写明硬件没有 FP64。
- 不负责：操作数的寄存器、立即数、swizzle 与修饰符的翻译。它与 4.x 共用一份实现，归[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/sm4/README.md)（`D3D-SHD-SM4`）。
- 不负责：分派入口、操作码名字表与"没有分派"的回错，归[翻译框架](../framework/README.md)（`D11-SM5-FRAME`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 位域与条件交换 | `D11-SM5-BITS-FIELD` | `countbits`、`bfrev`、`firstbit_lo`、`firstbit_hi`、`firstbit_shi` 的位计数与位扫描；`ubfe`、`ibfe`、`bfi`、`swapc` | 同文件 `expand_firstbit_hi`、`emit_bfe`、`emit_bfi`、`emit_swapc`，分派中这九条的 `case` |
| 带进位加减与字节差和 | `D11-SM5-BITS-CARRY` | `uaddc`、`usubb` 的和、差与进位、借位；`msad` 的字节差和 | 同文件 `emit_uaddc`、`emit_usubb`、`emit_msad` |
| 浮点倒数与半精度转换 | `D11-SM5-BITS-FP16` | `rcp` 按分量取倒数；`f16tof32`、`f32tof16` 的位级换算 | 同文件 `emit_rcp`、`expand_f16tof32`、`expand_f32tof16` |

## 回错边界

| 来源 | 指令 | 原因原文的写法 |
|---|---|---|
| 本模块 | 11.0 的 12 条与 11.1 的 7 条双精度指令 | `double-precision opcode D3D11_SB_OPCODE_DADD (191) is not supported: the GPU has no FP64` |
| 解析层 | `abort`（207）、`debug_break`（208） | `unsupported opcode D3D11_SB_OPCODE_ABORT (207) in ps_5_0: abort and debug_break are debug opcodes and are not supported` |
| 分派入口 | 本组以外的 SM5 操作码 | `no translation dispatch for SM5 opcode <名字> (<编号>) yet` |
| 操作数翻译层 | 不认识的操作数类型 | 由共用层记原因，本模块不另写一套 |

- 双精度不拆成两条 32 位指令：Mali-G610 没有 FP64 单元，拆开只能得到近似结果。
- 每条原因都带操作码名与编号。一次翻译只留第一条原因，整条着色器作废。

## 测试

- `run_bits_tests`（`ShaderSM5_test.c`）共 54 个用例。每个用例拼一条 vs_5_0 程序，指令写临时寄存器，再写入 `SV_Position`。有两个目的的指令另把第二个目的写入 `VAR0`。
- 判据是 `tgsi_to_nir` 之后折叠出的 32 位常量，并要求 panfrost 编出非空二进制。
- 覆盖的边界：`firstbit_*` 的计数方向与无位可数时的 -1；位域指令的位宽 0、偏移 33、`ibfe` 的符号扩展、位宽 + 偏移超过 32（`bits_ibfe_past_bit31`、`bits_ubfe_past_bit31`、`bits_bfi_past_bit31`：位宽 16、偏移 24，应得 `0xffffff80`、`0x80`、`0xab345678`）；`swapc` 的条件 0 与非 0；`uaddc`、`usubb` 的进位、借位与模 2^32 结果；`f16tof32` 的正规、次正规、±0、±Inf、NaN；`f32tof16` 的向零舍入、次正规冲刷、±Inf、NaN；`rcp` 的 0、负数、±Inf；`msad` 的文档示例（字节码一层的 4 个窗口）、参考全 0、全 `0xff`、4 个分量的参考值各不相同；`bits_msad_fxc_shape` 按 fxc 编探针 `sm5_bits` 的原样形状（`msad r1.xyzw, r1.xxxx, r3.xyzw, r5.xyzw`，目的与参考值同寄存器）输入开发板上线程 0 的取值，应得 `{127, 50, 51, 51}`。
- 双精度与调试指令另有用例：19 条双精度操作码与 `abort`、`debug_break` 各拼一条单指令程序，核对回错类型与原因里的名字、编号。
- 语料 `bits_bfe_bfi`、`bits_count_reverse`、`bits_f16`、`bits_msad`、`bits_msad4_window` 整链通过；`bits_msad4_window` 与探针 `sm5_bits` 同一个 `msad4` 算式，`run_pixel_value_tests` 在像素 (0,0) 与 (1,0) 上核 4 个分量（`{127, 50, 51, 51}` 与 `{148, 81, 231, 381}`）；`reject_double` 回错，原因是 `double-precision opcode D3D11_SB_OPCODE_FTOD (202) is not supported: the GPU has no FP64`。语料的解析与整链见[测试基座与语料](../test-corpus/testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c` | 本组的 `case`；`expand_firstbit_hi`、`emit_bfe`、`emit_bfi`、`emit_swapc`、`emit_uaddc`、`emit_usubb`、`emit_rcp`、`expand_f16tof32`、`expand_f32tof16`、`emit_msad`、`sm5_reject_double` |
| 同目录 `ShaderTGSI.c` | 操作数翻译的两个导出入口 `Shader_tgsi_translate_dst`、`Shader_tgsi_translate_src` |
| 同目录 `ShaderTGSI_priv.h` | 导出入口的声明与 `enum dx10_opcode_format` |
| 同目录 `ShaderSM5_test.c` | 常量折叠用例、双精度与调试指令的回错用例、语料期望表 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：每个微模块的换算与流程，设计选择。
