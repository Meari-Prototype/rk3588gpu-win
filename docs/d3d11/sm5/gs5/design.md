# 几何着色器 5.0 指令的设计

本文件写实例数与实例编号、流声明与发射切断两部分的流程、约束与设计选择；末节写建着色器入口怎样拿到实例数。

## 概述

D3D 的几何着色器 5.0 在 4.x 之上加了三样东西：实例数（`[instance(n)]`）、实例编号输入 `vGSInstanceID`，以及 4 个输出流（`PointStream` 之外的多个流、`RestartStrip` 带流号）。TGSI 没有"流"这个寄存器：流号只出现在 `EMIT`、`ENDPRIM` 的源 0，实例编号是系统值 `INVOCATIONID`，实例数是一个程序属性。

| 层 | 做什么 | 代码 |
|---|---|---|
| 解析 | 表项放开五条指令；`STREAM` 操作数按 0 分量读；实例数读操作码记号后面的 DWORD | `ShaderParse.c` |
| 翻译 | 实例数发属性、实例编号声明成系统值、流号进 `EMIT`、`ENDPRIM`；范围与形状回错 | `ShaderTGSI_sm5.c`、`ShaderTGSI.c` |
| NIR | `EMIT`、`ENDPRIM` 的流号落成 `stream_id`，上限 4，算 `active_stream_mask` | `tgsi_to_nir.c`（`D11-SM5-T2N`） |
| 前端 | 实例数随翻译元数据记在着色器上（间接绘制按它核上限）；实例数与非 0 流都收下，执行在 panfrost 一侧（`D11-PIPE-GSIS`） | `Shader.cpp` |

依赖的原因：

- 依赖[翻译框架](../framework/README.md)（`D11-SM5-FRAME`）：框架把 SM5 操作码分派进 `Shader_tgsi_sm5_opcode`，放行 gs_5.0。
- 依赖[解析与操作码表](../parse/README.md)（`D11-SM5-PARSE`）：表项、`STREAM` 操作数与实例数的尾部 DWORD 由解析层给。
- 依赖[TGSI 到 NIR 的补充](../t2n/README.md)（`D11-SM5-T2N`）：`EMIT`、`ENDPRIM` 的流号在 `tgsi_to_nir` 里落成 `stream_id`；只认立即数 0 时多流的 TGSI 会在那里回错。
- 被[几何着色器实例化与多流](../../pipeline/gs-instancing-streams/README.md)（`D11-PIPE-GSIS`）依赖：那边接 panfrost 的执行（实例循环、按流写各自的流输出缓冲、各流分别截断、索引布局的流号位与 `RasterizedStream`）。

## D11-SM5-GS5-INST 实例数与实例编号

### 触发条件

翻译几何着色器时读到 `dcl_gs_instance_count`、`dcl_input vGSInstanceID`（操作数类型 37、0 维下标），或读 `vGSInstanceID` 的指令。

### 流程

1. `dcl_gs_instance_count` 的个数在操作码记号后面的 DWORD（指令总长 2），解析层读进 `opcode.specific.dcl_gs_instance_count`。
2. 翻译核范围 1～32，然后发 `TGSI_PROPERTY_GS_INVOCATIONS`。`tgsi_to_nir` 按属性写 `nir->info.gs.invocations`。
3. `dcl_input vGSInstanceID` 声明 `TGSI_SEMANTIC_INVOCATIONID`，只声明一次；读它的源操作数取这个系统值。
4. `tgsi_to_nir` 把它落成 `load_invocation_id`；poly 的实例化改写改成计算程序并按调用号给值，实例数大于 1 时把函数体包成循环（`poly_nir_lower_gs.c` 的 `lower_gs_instancing`）。

### 约束

- 实例数 0 与大于 32 是坏输入（`D3D11_GS_MAX_INSTANCE_COUNT` 是 32），回错写取值。0 不能当成"没声明"：D3D 的缺省是 1，声明成 0 的字节码本身就是坏的。
- 0 维下标的几何着色器输入只有 `vPrim` 与 `vGSInstanceID` 两个。`dcl_gs_input` 按操作数类型分派，其它类型回错。这条处理在 `ShaderTGSI.c` 的公共操作数路径上，`vGSInstanceID` 的声明与读取都经过它。
- 翻译层不因为实例数大于 1 回错。离线编译要能核多实例的拆法（单元测试用 4 个实例的语料），拒绝放在前端。
- 实例数与外壳的分叉阶段实例数不是一回事：外壳的实例数按输出控制点分到调用上，几何着色器的实例数让整个程序运行多遍。

## D11-SM5-GS5-STRM 流声明与发射、切断

### 触发条件

`dcl_stream`、`emit_stream`、`cut_stream`、`emitthancut_stream` 四条指令，各带一个流号操作数。

### 流程

1. 流号是操作数的一维立即数下标：操作数类型 `STREAM`（16）、0 分量、一维立即数下标。解析层把它当普通的源操作数读，`opcode.src[0].base.index[0].imm` 就是流号，不需要单独的字段。
2. 翻译核流号 0～3，然后：
   - `emit_stream` 发 `EMIT`，源 0 是立即数流号；
   - `cut_stream` 发 `ENDPRIM`，源 0 同上；
   - `emitthancut_stream` 两条都发；
   - `dcl_stream` 不发指令。
3. `tgsi_to_nir` 把两条指令的流号原样写进 `nir_emit_vertex`、`nir_end_primitive` 的 `stream_id`，`nir_gather_info` 累加出 `active_stream_mask`。
4. poly 的几何着色器改写按流分别计数（`emit_primitive(state, stream)`），把"除了 0 号流还有别的流"报成 `poly_gs_info.multistream`，并在光栅化那一侧只保留 `rasterization_stream` 的顶点（其余把位置分量置成 NaN）。

### 约束

- 流号是立即数。D3D 的格式本身就是立即数；不是立即数（或操作数类型不是 `STREAM`）时回错写形状，不回落到 0 号流：错着发 `EMIT` 会把顶点写到不该去的流。
- 流号上限 4（0～3）。D3D 与 GL 都是 4 条流，同号同义。
- `dcl_stream` 不发指令，也不在翻译状态里记"这个流声明过"。输出寄存器按 D3D 的输出下标声明（`o0` 一类），多个流共用同一个输出寄存器，流的归属由发射时的流号表达；TGSI 里重复声明同一个输出（每个流各一份 `dcl_output_siv`）由 `tgsi_to_nir` 合并成同一个输出变量。
- `tgsi_to_nir` 里 `EMIT`、`ENDPRIM` 按流号落成 NIR；只认立即数 0 时多流的 TGSI 无法落成 NIR（`geometry shader stream other than 0`），也就谈不上离线编译。

## D11-SM5-GS5-REJ 建着色器入口的实例数与流号

1. 实例数由翻译层落成 `TGSI_PROPERTY_GS_INVOCATIONS`（`ShaderTGSI_sm5.c` 的 `sm5_dcl_gs_instance_count`），驱动按它放大；前端不另扫字节码，也不在着色器对象上另记实例数。
2. 实例数 1～32 与流号 0～3 由翻译层核，越界在翻译时报错写取值，见 D11-SM5-GS5-INST 与 D11-SM5-GS5-STRM。`CreateGeometryShader` 与 `CreateGeometryShaderWithStreamOutput` 对实例数与流号不另判。

### 约束

- 流输出声明一侧的判定（声明的流号、`RasterizedStream` 的越界）在 `GsStreamPolicy.h`，拒绝写明对象、字段与取值；建着色器的入口报 `E_OUTOFMEMORY`（D3D10 的建着色器入口只允许这个错误码，别的会让运行时移除设备）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 流号当普通源操作数读，不新增 `specific.stream` 字段 | 解析器已经把 `STREAM` 读成一维立即数下标，翻译直接取；少一个字段、少一处赋值 | 照 virtio-win-mesa 另写 `parse_stream_operand` 存进 `specific.stream`：[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/ShaderParse.c:509-526] | 本项目 `ShaderParse.c` 操作数循环的既有形状 |
| 实例数在翻译层照发属性，不在翻译层拒绝 | 离线编译能核多实例的拆法，panfrost 一侧执行实例化 | 翻译层直接对实例数大于 1 回错：离线编译就核不了实例化 | `run_gs5_corpus_tests` 的实例 4 语料整链过 `poly_nir_lower_gs` 与 panfrost 编译 |
| `tgsi_to_nir` 接受 0～3 的流号，不再只认 0 | 多流的 TGSI 必须落成 `stream_id`；GL 的 4 条流与 D3D 同号 | 在 `tgsi_to_nir` 里继续只认 0、把多流的语料记成回错：这里的整链判据不成立 | `nir_emit_vertex` 的 `STREAM_ID` 下标；`poly_nir_lower_gs.c` 的多流计数 |
| `dcl_stream` 不发指令、不记状态 | TGSI 没有流声明；输出寄存器与流无关，流号只在发射时用 | 为每个流造一个 TGSI 输出别名：`tgsi_to_nir` 会把它们当成不同的输出，位置输出会被拆开 | `tgsi_to_nir.c` 的输出声明按语义与下标合并 |
