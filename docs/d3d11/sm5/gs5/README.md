---
id: D11-SM5-GS5
title: 几何着色器 5.0 指令
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_priv.h
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.h
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/auxiliary/nir/tgsi_to_nir.c
---
# 几何着色器 5.0 指令

把几何着色器 5.0 的实例编号、流声明与多流的发射、切断翻成 TGSI；前端不再拒实例数与非 0 流（panfrost 一侧的执行已接：实例数见几何着色器实例化，多流见[几何着色器实例化与多流](../../pipeline/gs-instancing-streams/README.md)）。

## 职责

- 负责：`dcl_gs_instance_count` 翻成 TGSI 属性 `GS_INVOCATIONS`，范围 1～32。
- 负责：`vGSInstanceID` 的声明与读取翻成 TGSI 系统值 `INVOCATIONID`。
- 负责：`dcl_stream`、`emit_stream`、`cut_stream`、`emitthancut_stream` 的流号翻成 TGSI `EMIT`、`ENDPRIM` 的流号；多流的输出声明（每个流各写一份 `dcl_stream` 与输出声明）不再回错。
- 负责：前端建几何着色器时扫出实例数记在着色器对象上（间接绘制按它核实例数上限）；实例数与非 0 流都不再拒。
- 不负责：解析层的表项与字段读入（流号操作数、实例数的尾部 DWORD），归[解析与操作码表](../parse/README.md)（`D11-SM5-PARSE`）。
- 不负责：TGSI 落成 NIR。`EMIT`、`ENDPRIM` 的 `stream_id`、`active_stream_mask` 与流号上限归[TGSI 到 NIR 的补充](../t2n/README.md)（`D11-SM5-T2N`）。
- 不负责：poly 的几何着色器改写（实例化展开、按流计数）与 panfrost 的执行；流输出的 DDI 声明与统计、实例数与多流的真实执行归[几何着色器实例化与多流](../../pipeline/gs-instancing-streams/README.md)（`D11-PIPE-GSIS`）。本模块只保证翻译出来的 TGSI 与 NIR 形状对，并且离线编译能过。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 实例数与实例编号 | `D11-SM5-GS5-INST` | `dcl_gs_instance_count` 的范围与属性；`vGSInstanceID` 的声明与读取；没声明就读的回错 | `ShaderTGSI_sm5.c` 的 `sm5_dcl_gs_instance_count`；`ShaderTGSI.c` 的 `dcl_gs_input` 与 `translate_src_operand`；`ShaderTGSI_priv.h` 的 `gs_instance_id` |
| 流声明与发射、切断 | `D11-SM5-GS5-STRM` | 流号操作数的校验；三条发射、切断指令落成带流号的 `EMIT`、`ENDPRIM`；`dcl_stream` 只核流号 | `ShaderTGSI_sm5.c` 的 `sm5_gs_stream`、`sm5_dcl_stream`、`sm5_gs_emit_cut`；`ShaderParse.c` 的表项与 `operand_type_is_zero_component` |
| 建着色器入口的实例数与流号 | `D11-SM5-GS5-REJ` | 实例数落成 `GS_INVOCATIONS` 属性，由驱动放大；实例数与流号的范围由翻译层核，前端不另扫字节码、不另判 | `ShaderTGSI_sm5.c` 的 `sm5_dcl_gs_instance_count`；`Shader.cpp` 的两个建几何着色器的入口 |

## 翻译链

| D3D 的部分 | 落成什么 |
|---|---|
| `dcl_gs_instance_count n` | `TGSI_PROPERTY_GS_INVOCATIONS = n`；`tgsi_to_nir` 落成 `nir->info.gs.invocations` |
| `dcl_input vGSInstanceID`（操作数类型 37、0 维下标） | `ureg_DECL_system_value(TGSI_SEMANTIC_INVOCATIONID, 0)` |
| 读 `vGSInstanceID` | 该 TGSI 系统值；`tgsi_to_nir` 落成 `load_invocation_id`，poly 的实例化改写按调用号给值 |
| `dcl_stream m<n>` | 不发指令，只核流号 0～3。TGSI 没有流寄存器，输出寄存器按 D3D 的输出下标声明 |
| `emit_stream m<n>` | `EMIT`，源 0 是立即数 n |
| `cut_stream m<n>` | `ENDPRIM`，源 0 是立即数 n |
| `emitthancut_stream m<n>` | 一条 `EMIT` 加一条 `ENDPRIM`，同一个 n |
| 多流的输出声明 | 每个流各写一份 `dcl_stream`、`dcl_outputtopology` 与输出声明；TGSI 里是同一个程序的输出，流的归属只由发射时的流号表达 |

- 流的数量是 4（`D3D11_SO_STREAM_COUNT`，`[SDK: um/d3d11.h:967]`），与 GL 的 `gl_StreamID` 同号同义。
- 实例数上限是 32（`D3D11_GS_MAX_INSTANCE_COUNT`，`[SDK: um/d3d11.h:693]`）。
- `tgsi_to_nir` 按每条 `EMIT`、`ENDPRIM` 的流号算 `nir->info.gs.active_stream_mask`；poly 的几何着色器改写按流分别计数、按声明的实例数展开，并把"写了非 0 流"报成 `poly_gs_info.multistream`。

## 回错

原因都用英文，带操作码名字、编号与取值。同一个着色器只留第一条。

| 情形 | 原因（示例） |
|---|---|
| 实例数是 0 或大于 32 | `dcl_gs_instance_count (206) with count 33: must be 1..32 (D3D11_GS_MAX_INSTANCE_COUNT)` |
| 流号不是 0～3 | `D3D11_SB_OPCODE_EMIT_STREAM (117): stream 4 does not exist, the geometry shader has 4 output streams (0..3)` |
| 流号操作数不是流号（类型不对、不是一维立即数下标） | `D3D11_SB_OPCODE_CUT_STREAM (118): the stream operand is operand type 0 with 1 index dimensions, want a stream number (operand type 16 with one immediate index)` |
| 读 `vGSInstanceID` 但没声明 | `vGSInstanceID read without dcl_input vGSInstanceID` |
| `vPrim` 或 `vGSInstanceID` 带下标 | `geometry shader input declaration with operand type 37 and 1 index dimensions: it takes no index` |
| 几何着色器的输入声明是别的 0 维操作数类型 | `geometry shader input declaration with operand type <类型> and 0 index dimensions is not translated` |

- `vGSInstanceID` 的声明原来断言必是 `vPrim`，实例编号的语料因此中止进程。现在按操作数类型分派，其余类型回错；`vPrim` 与 `vGSInstanceID` 带下标也回错（`takes no index`），不停在断言上。

## 建着色器入口的实例数与流号

`dcl_gs_instance_count` 的个数由翻译层落成 TGSI 的 `GS_INVOCATIONS` 属性，驱动按它放大；前端不另记实例数。实例数与非 0 流都收下，执行在 panfrost 一侧（按流写各自的流输出缓冲、各流分别截断、索引布局的流号位与 `RasterizedStream`，见[几何着色器实例化与多流](../../pipeline/gs-instancing-streams/README.md) 的 D11-PIPE-GSIS-MULTI）。实例数 1～32、流号 0～3 由翻译层核（越界在翻译时报错写取值），`CreateGeometryShader` 与 `CreateGeometryShaderWithStreamOutput` 对两者不另判。翻译失败时建着色器的错误码是 `pfnSetErrorCb(E_OUTOFMEMORY)`，原因同时进 `shader create failed` 那一行的 `reason=`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c` | 实例数的属性、流号的校验、三条发射与切断指令的翻译；操作码名字 |
| 同目录 `ShaderTGSI.c` | `vGSInstanceID` 的声明（`dcl_gs_input`）与读取（`translate_src_operand`）；0 维几何着色器输入的其它类型回错 |
| 同目录 `ShaderTGSI_priv.h` | 翻译状态里的 `gs_instance_id` |
| 同目录 `ShaderParse.c`、`ShaderParse.h` | 117～119、143、206 的表项；`STREAM` 操作数；实例数的尾部 DWORD |
| 同目录 `Shader.cpp` | 两个建几何着色器的入口 |
| 同目录 `ShaderSM5_test.c` | 本模块的用例：语料三条的整链、实例数与流号的回错边界、前端判定的语料输入、流 0 布局的等值与多流声明的 xfb_info 转换 |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c` | `EMIT`、`ENDPRIM` 的流号落成 `stream_id`、上限 4；由[TGSI 到 NIR 的补充](../t2n/README.md)维护 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：三个微模块的触发条件、流程与约束，翻译与前端拒绝分开的理由。
- [testing.md](testing.md)：用例、判据、语料结果、开发板测试与验证记录。
