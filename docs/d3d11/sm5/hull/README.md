---
id: D11-SM5-HULL
title: 外壳着色器的阶段
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_hs.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_priv.h
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTestHarness.c
  - mesa:src/gallium/auxiliary/nir/tgsi_to_nir.c
---
# 外壳着色器的阶段

把外壳着色器的声明与四个阶段折成一个 TGSI 外壳程序，处理没有控制点阶段时的隐式直通、细分因子与补丁常量的输出、带下标的输出写，以及编号输入与控制点读取。

## 职责

- 负责：hs_5_0 建成 `MESA_SHADER_TESS_CTRL`；4.x 的外壳程序回错。
- 负责：声明段的控制点数、域、划分方式、输出拓扑与最大细分因子；控制点输入与输出的声明；翻译末尾按外壳自己的声明发 `TES_*` 属性（真实管线的域着色器只声明域，划分方式与输出拓扑要从外壳的 NIR 取）。
- 负责：把控制点阶段、分叉阶段、合并阶段折进同一个 TGSI 程序，阶段之间的屏障，阶段实例数怎么分到调用上。
- 负责：没有控制点阶段时的隐式控制点直通。
- 负责：`SV_TessFactor`、`SV_InsideTessFactor` 与补丁常量的输出，按 DDI 补丁常量签名建的（寄存器, 分量）映射表；`dcl_indexrange` 与带下标的补丁常量读写。
- 负责：`vOutputControlPointID`、`vForkInstanceID`、`vJoinInstanceID`、`vPrim`；输入控制点与输出控制点的读取；合并阶段读先前阶段的补丁常量与细分因子。
- 不负责：域着色器的输入与细分参数，归[域着色器与细分参数](../domain/README.md)（`D11-SM5-DOM`）。
- 不负责：TGSI 到 NIR 的落地（补丁变量、细分因子的上限与取 2 的幂、域坐标），归[TGSI 到 NIR 的补充](../t2n/README.md)（`D11-SM5-T2N`）。
- 不负责：外壳着色器对象的建、删、绑与补丁绘制，归[曲面细分](../../tessellation/README.md)（`D11-TESS`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 声明段 | `D11-SM5-HULL-DECL` | 输入控制点数 1～32、输出控制点数 0～32；域、划分方式与输出拓扑的每个值；最大细分因子进属性；控制点输入与输出的声明 | `ShaderTGSI_hs.c` 的 `hs_dcl_input_control_point_count`、`hs_dcl_output_control_point_count`、`hs_dcl_tess_shape`、`Shader_tgsi_hs_dcl_input`、`Shader_tgsi_hs_dcl_output`；`ShaderParse.c` 的表项与位域解码 |
| 阶段折叠与实例数 | `D11-SM5-HULL-PHASE` | 四个阶段标记；控制点阶段之后与每个补丁阶段收尾的屏障；分叉与合并阶段的条件块；实例在调用之间轮流分配，实例数超过输出控制点个数时套循环 | 同文件 `hs_begin_patch_phase`、`hs_end_patch_phase`、`Shader_tgsi_hs_before_opcode`、`Shader_tgsi_hs_opcode`、`Shader_tgsi_hs_end` |
| 细分因子、补丁常量与带下标的读写 | `D11-SM5-HULL-FAC` | 十二个系统值到 `TESSOUTER`/`TESSINNER` 元素的排列表；以（寄存器, 分量）为键、数据取自补丁常量签名的映射表；`o#` 写、`vpc#` 读与两者的带下标形式都查表 | 同文件“补丁常量”一节：`hs_tess_factor_slot`、`hs_pc_from_signature`、`hs_pc_declare`、`hs_pc_add_range`、`hs_pc_store`、`hs_pc_read`、`Shader_tgsi_hs_patch_dst`、`Shader_tgsi_hs_dcl_output_siv`、`Shader_tgsi_hs_dcl_input_siv`、`Shader_tgsi_hs_dcl_index_range`、`Shader_tgsi_hs_after_opcode` |
| 编号输入与控制点读取 | `D11-SM5-HULL-INPUT` | 控制点编号、分叉与合并的实例号、`vPrim`、补丁常量输入、输入与输出控制点的读取 | 同文件 `Shader_tgsi_hs_src_operand`；`ShaderTGSI.c` 的 `translate_src_operand` 分派；`tgsi_to_nir.c` 的 `ttn_src_for_file_and_index` 把输出控制点的读落成输出变量数组上的一层下标 |
| 隐式控制点直通 | `D11-SM5-HULL-PASS` | 没有控制点阶段时，把每个已声明的输入控制点寄存器移到同下标、同语义的输出控制点 | 同文件 `hs_emit_implicit_control_point_passthrough` |

## 翻译链

| D3D 的部分 | 落成什么 |
|---|---|
| `hs_decls` 起的声明段 | 输出控制点数进 `TGSI_PROPERTY_TCS_VERTICES_OUT`；2 的幂划分按整数划分处理，不发 `TGSI_PROPERTY_TCS_TESS_FACTOR_ROUND_TO_POW2`；最大细分因子按浮点位形进 `TGSI_PROPERTY_TCS_TESS_FACTOR_MAX`；控制点输入、输出各声明一个 TGSI 输入、输出（控制点输入按控制点下标读） |
| `hs_control_point_phase` | 阶段标记本身不发指令；阶段里的指令在调用号上运行，每个调用写自己那一份输出控制点 |
| `hs_fork_phase`、`hs_join_phase` | 一个条件块：调用号小于实例数才执行；实例数超过输出控制点个数时再套一层循环，实例号每次加输出控制点个数；收尾发一条屏障 |
| `dcl_output_siv` 带十二个细分因子系统值 | 按排列表落到 `TESSOUTER.xyzw` 或 `TESSINNER.xy`，再由 `tgsi_to_nir` 落成 `tess_level_outer[4]`、`tess_level_inner[2]`（排列表见 [design.md](design.md)） |
| 补丁阶段里的普通 `dcl_output` | `TGSI_SEMANTIC_PATCH`，语义下标是 D3D 输出寄存器号；`tgsi_to_nir` 落成 `VARYING_SLOT_PATCH0 + #` |
| `dcl_indexrange` 与 `o[r + 基址]`、`vpc[r + 基址]` | 范围只登记一种。写：目的先写临时寄存器，下标先快照，指令之后对范围里的每个寄存器发 `UIF(下标 == #)`，按映射表逐分量落点；读：对范围里的每个寄存器比较下标，按分量 `UCMP` 选 |
| `vOutputControlPointID` | `TGSI_SEMANTIC_INVOCATIONID`（`gl_InvocationID`） |
| `vForkInstanceID`、`vJoinInstanceID` | 阶段实例号临时寄存器（从调用号起算，循环每轮加输出控制点个数） |
| `vPrim` | `TGSI_SEMANTIC_PRIMID` |
| 补丁常量输入 `vpc#` | 查映射表：读先前阶段写出的 `TGSI_SEMANTIC_PATCH` 与 `TESSOUTER`/`TESSINNER` 输出，`tgsi_to_nir` 落成对外壳输出的载入 |
| 输出控制点 `vocp[cp][reg]` | TGSI 输出源加控制点维度下标；`tgsi_to_nir` 落成输出变量数组上的一层下标，`poly_nir_lower_tcs` 再改成读 tess 参数缓冲的逐顶点输出区，与控制点阶段的写同一个槽 |
| 没有 `hs_control_point_phase` | 第一个补丁阶段之前按 DDI 输入、输出签名补直通：输出签名的每个条目 `mov o[i].掩码, v[i][调用号]`，随后一条屏障；先核输入、输出控制点数相等。输出签名为空或 0 个输出控制点时不补（[design.md](design.md) 的隐式直通一节） |

- 调用号在 TGSI 里是 `TGSI_SEMANTIC_INVOCATIONID`，也就是 GL 的 `gl_InvocationID`。
- 控制点阶段的输出要在补丁阶段可见，因此控制点阶段之后、第一个补丁阶段之前发一条屏障；每个补丁阶段收尾再发一条。
- 属性与声明都经 `ureg` 发；`ureg_set_any_inout_decl_range` 打开后才允许声明任意输出范围。
- 控制点输出与补丁阶段的输出分开存：前者走 `Shader_xlate.outputs[]`，后者走补丁常量映射表（`hs_xlate.pc_map`），同一个 D3D 输出下标在两种用途间不会串味。
- 输出控制点的按控制点读（`vocp`）：控制点阶段的输出在写出处按调用号落进输出变量，补丁阶段按控制点下标读同一个变量；整链经 `poly_nir_lower_tcs` 改成读 tess 参数缓冲的逐顶点输出区，读与写落在同一个槽（见 [design.md](design.md) 的"整链"一节，用例见 [testing.md](testing.md) 的 `run_hs_output_cp_read_tests`）。

## 回错

原因都用英文，带声明名与取值。同一个着色器只留第一条。

| 情形 | 原因（示例） |
|---|---|
| 输入控制点数、阶段实例数不在 1～32，输出控制点数不在 0～32 | `dcl_input_control_point_count (147) with count 0: must be 1..32` |
| 域、划分方式、输出拓扑是 `UNDEFINED` 或保留值 | `dcl_tess_domain (149) with domain 0: must be 1..3 (isoline, tri, quad)` |
| 实例数声明不在阶段的第一条，或写进了另一种阶段 | `hull shader fork or join phase instance count 2: it must be the first instruction of a fork or join phase` |
| 实例数声明在输出控制点个数之前 | `hull shader fork phase with instance count 2: the output control point count must be declared first` |
| 程序类型是 4.x | `hull shader 4.0 is not supported (5.0 only)` |
| 没有控制点阶段，也没有输出控制点个数 | `hull shader without a control point phase must declare dcl_output_control_point_count` |
| 细分因子写在控制点阶段 | `hull shader tessellation factor output with system value 20 outside a fork or join phase` |
| 细分因子的写掩码不是 `.x` | `hull shader tessellation factor output o0 declared with mask 0x3: factors are scalar (.x)` |
| 声明的分量与补丁常量签名不一致 | `hull shader declares o4.y as a patch constant (system value 0); the patch constant signature has nothing there (6 entries in that section)` |
| 不带 DDI 签名翻译外壳 | `hull shader (type 3) translated without the DDI tessellation I/O signatures: the input, output and patch constant sections are required` |
| 同一分量既是因子又是补丁常量 | `hull shader output o0.x is declared both as an edge tessellation factor and as a patch constant in the same component` |
| 补丁阶段写不在映射表里的分量 | `hull shader writes o5.y in a fork or join phase, but it is not a declared patch constant or tessellation factor` |
| 读没有声明的 `vpc` | `hull shader patch constant vpc4 read without dcl_input vpc4` |
| 没有控制点阶段、输入输出控制点数不等 | `hull shader without a control point phase: the implicit passthrough needs as many input control points (2) as output control points (3)` |
| 没声明就写输出、没声明就读 `vPrim` | `output register o[2] written without a dcl_output ...`、`vPrim read without dcl_input vPrim`。这两条由原来的断言改成回错，覆盖所有着色器阶段 |
| 补丁阶段带相对下标的写，基址不在 `dcl_indexrange` 范围里 | `hull shader writes o[r + 0] in a fork or join phase without a dcl_indexrange that covers o0` |

### 不翻译的写法

- 补丁阶段的输出带系统值但不是细分因子（例如补丁常量上的 `SV_PrimitiveID`）：`hull shader patch constant oN.x with system value M: it is not a tessellation factor`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_hs.c` | 本模块的全部翻译：声明、阶段折叠、实例分配、隐式直通、细分因子与补丁常量、带下标的输出写、编号输入与控制点读取；`hs_emit_tes_properties`（翻译末尾按外壳自己的声明发 `TES_PRIM_MODE` / `TES_SPACING` / `TES_POINT_MODE` / `TES_VERTEX_ORDER_CW`，外壳与域各发一份）；外壳与域的翻译状态（`Shader_xlate.hs`） |
| 同目录 `ShaderTGSI.c` | 程序类型放行 hs_5.0；SM5 分派按程序类型把外壳的声明与阶段交给 `ShaderTGSI_hs.c`；每条指令进翻译前的阶段打开、翻完之后的带下标输出写展开；`DCL_INPUT`、`DCL_INPUT_SIV`、`DCL_OUTPUT`、`DCL_OUTPUT_SIV`、`DCL_INDEX_RANGE` 的外壳分支；输出目的操作数的写掩码换算与带下标分支；编号输入与控制点读取的源分派；翻译收尾 |
| 同目录 `ShaderTGSI_priv.h` | 本模块的入口声明与"是不是外壳阶段操作码"的判断；相对下标源操作数的入口 |
| 同目录 `ShaderParse.c`、`ShaderParse.h` | 113～116、147～154 的表项；控制点数、域、划分方式与输出拓扑的位域；最大细分因子与阶段实例数的尾部 DWORD；`dcl_indexrange` 的输出寄存器与个数 |
| 同目录 `ShaderSM5_test.c` | 本模块的用例：阶段折叠、隐式直通、细分因子排列表（TGSI、NIR 与 poly 改写后三层）、补丁常量输出与输入、带下标的输出写、四个编号输入、控制点读取（`run_hs_output_cp_read_tests`）、控制点数与三个枚举的逐值、按外壳声明发的四个 `TES_*` 属性（`run_hs_tess_property_tests`）、文件头带 DDI 签名时的隐式直通配对（`run_tess_signature_tests`） |
| 同目录 `ShaderTestHarness.c` | 整链：`compile_tcs_panfrost` 把外壳经 `poly_nir_lower_tcs` 改成计算程序（先 `nir_lower_io`，后把 poly 的缓冲指针换成常量），再按计算程序进 panfrost；`tess_factor_slot` 读改写后地址里的因子槽 |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c` | 外壳的补丁变量、控制点输入输出数组、按控制点读输出（`vocp`）、细分因子的上限；由[TGSI 到 NIR 的补充](../t2n/README.md)维护 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：微模块的触发条件、流程与约束，阶段折叠的形状，细分因子排列表。
- [testing.md](testing.md)：用例、判据、语料结果、开发板测试与验证记录。
