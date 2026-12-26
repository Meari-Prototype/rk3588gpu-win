---
id: D11-SM5-DOM
title: 域着色器与细分参数
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_hs.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_priv.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTestHarness.c
  - mesa:src/gallium/auxiliary/nir/tgsi_to_nir.c
---
# 域着色器与细分参数

把域着色器（ds_5_0）的域坐标、输入控制点、补丁常量与细分因子输入翻成 TGSI，并把域、划分方式与输出拓扑换算成 TES 属性。

## 职责

- 负责：ds_5_0 建成 `MESA_SHADER_TESS_EVAL`；4.x 的域着色器回错。
- 负责：域坐标 `SV_DomainLocation` 落成 TGSI 的 `TESSCOORD` 系统值。
- 负责：按控制点编号读输入控制点（立即数与相对下标），控制点数与 `dcl_input_control_point_count` 核对。
- 负责：补丁常量输入 `dcl_input vpc#` 与细分因子输入 `dcl_input_siv vpc#.x`：与外壳同一张（寄存器, 分量）映射表，数据取自 DDI 补丁常量签名，补丁常量落 `TGSI_SEMANTIC_PATCH` 输入，因子按与外壳写因子同一张排列表落到 `TESSOUTER`/`TESSINNER` 的元素；`vpc[r + 基址]` 的带下标读。
- 负责：域、划分方式（含 2 的幂）、输出拓扑与绕向换算成 `TES_PRIM_MODE`、`TES_SPACING`、`TES_POINT_MODE`、`TES_VERTEX_ORDER_CW`。
- 负责：缺 `dcl_tess_domain` 时回错并写原因。
- 不负责：外壳着色器的声明、阶段与细分因子输出，归[外壳着色器的阶段](../hull/README.md)（`D11-SM5-HULL`）。
- 不负责：TGSI 到 NIR 的落地（`TESSCOORD`、`TESSOUTER`/`TESSINNER`、`PATCH`、四个 `TES_*` 属性），归[TGSI 到 NIR 的补充](../t2n/README.md)（`D11-SM5-T2N`）。
- 不负责：域着色器对象的建、删、绑与补丁绘制，归[曲面细分](../../tessellation/README.md)（`D11-TESS`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 声明段与细分参数 | `D11-SM5-DOM-DECL` | 输入控制点数 1～32；域 1～3、划分方式 1～4、输出拓扑 1～4 的每个值与保留值；域必需、另两项可缺省；四个 `TES_*` 属性 | `ShaderTGSI_hs.c` 的 `hs_dcl_tess_shape`、`hs_emit_tes_properties`、`Shader_tgsi_hs_opcode`、`Shader_tgsi_hs_end` |
| 域输入 | `D11-SM5-DOM-INPUT` | 域坐标、按控制点编号读输入控制点（立即数与相对下标）、补丁常量输入、细分因子输入的排列表 | 同文件 `hs_tess_coord`、`Shader_tgsi_hs_dcl_input`、`Shader_tgsi_hs_dcl_input_siv`、`Shader_tgsi_hs_src_operand`；`ShaderTGSI.c` 的 `translate_src_operand` 分派 |

- 这两个微模块随本模块一起新加；此前本模块的文档是占位。

## 翻译链

| D3D 的部分 | 落成什么 |
|---|---|
| 程序头 ds_5_0 | `MESA_SHADER_TESS_EVAL`；ds_4_x 回错 |
| `dcl_input_control_point_count` | 只核 1～32 并与控制点输入声明对照；TGSI 没有对应的属性 |
| `dcl_tess_domain` | `TES_PRIM_MODE`：等值线 → `MESA_PRIM_LINES`，三角 → `MESA_PRIM_TRIANGLES`，四边形 → `MESA_PRIM_QUADS` |
| `dcl_tess_partitioning` | `TES_SPACING`：整数与 2 的幂 → 等值间隔，奇分数 → 奇分数，偶分数 → 偶分数；没声明时按等值间隔 |
| `dcl_tess_output_primitive` | 点 → `TES_POINT_MODE` 为 1；三角顺时针 → `TES_VERTEX_ORDER_CW` 为 1，逆时针 → 为 0；线不发属性 |
| `dcl_input vDomain` | `TGSI_SEMANTIC_TESSCOORD` 系统值，`tgsi_to_nir` 落成 `nir_load_tess_coord` |
| `dcl_input v[控制点数][寄存器]`（操作数类型 0 或 25） | 一个 TGSI 输入寄存器，按控制点读时源带维度下标；`tgsi_to_nir` 落成控制点数组的一层 |
| `dcl_input vpc#`（操作数类型 27） | 补丁常量映射表里的补丁常量分量，落 `TGSI_SEMANTIC_PATCH` 输入，语义下标是 D3D 的补丁寄存器号 |
| `dcl_input_siv vpc#.x, <因子系统值>` | 映射表里的因子分量，落 `TESSOUTER`/`TESSINNER` 的一个元素，按下表映射；同一个寄存器的 `.x` 是因子、其余分量是补丁常量时按分量拼出寄存器的值 |
| `dcl_indexrange vpc#` 与 `vpc[r + 基址]` | 对范围里的每个寄存器比较下标，按分量选 |
| `dcl_output o#`、`dcl_output_siv o#, <系统值>` | 走 SM4 的通用输出声明：普通输出是 `GENERIC`（下标是寄存器号），系统值是 `POSITION` 一类 |

- 细分因子输入的排列表与外壳写因子用的是同一张（见 [design.md](design.md) 与 `docs/d3d11/sm5/hull/design.md` 的"细分因子的排列"一节）：三角 `o0..o2` 是 `outer.xyz`、`o3` 是 `inner.x`；四边形 `o0..o3` 是 `outer.xyzw`、`o4`/`o5` 是 `inner.xy`；等值线 `o0` 是 `outer.x`（density）、`o1` 是 `outer.y`（detail）。
- 域着色器不发 `TGSI_RET`：它的字节码只有末尾一个 `ret`。`tgsi_to_nir` 在 `RET` 之前也补输出存储，照发的输出同样写得出，只是多一份重复的存储和一个 `if (true)` 分支；不发时只剩收尾处那一份。
- 四个属性在翻译末尾发，不在声明处发：声明可以分散在模板常量之前，末尾一处发不必处理同一声明出现两次时的取值先后。

## 回错

原因都用英文，带声明名与取值。同一个着色器只留第一条。

| 情形 | 原因（示例） |
|---|---|
| 程序类型是 4.x | `domain shader 4.0 is not supported (5.0 only)` |
| 没有 `dcl_tess_domain` | `domain shader without dcl_tess_domain (149): the tessellation domain must be declared` |
| 域是 `UNDEFINED` | `dcl_tess_domain (149) with domain 0: must be 1..3 (isoline, tri, quad)` |
| 划分方式、输出拓扑是 `UNDEFINED` 或保留值 | `dcl_tess_partitioning (150) with partitioning 5: must be 1..4 (integer, pow2, fractional odd, fractional even)` |
| 控制点数不在 1～32 | `dcl_input_control_point_count (147) with count 0: must be 1..32` |
| 控制点输入声明的控制点数不一致 | `domain input register declared for 4 control points, dcl_input_control_point_count says 3` |
| 因子输入的系统值不是十二个之一 | `domain shader patch constant vpc0.x with system value 1: it is not a tessellation factor` |
| 因子输入的掩码不是 `.x` | `domain shader tessellation factor vpc0 declared with mask 0x3 and system value 17: factors are scalar (.x)` |
| 同一个 `vpc#` 分量声明成两种落点 | `domain shader patch constant vpc0.x is declared twice, first as an edge tessellation factor (system value 17), then as an edge tessellation factor (system value 18)` |
| 补丁常量没声明就读 | `domain shader patch constant vpc5 read without dcl_input vpc5` |
| `vDomain` 带下标 | `vDomain declared with index dimension 1: it takes no index` |
| 只属于外壳的项出现在域里 | `dcl_output_control_point_count (148) in a domain shader (type 4): only the hull stage allows it` |
| 外壳在补丁阶段之外声明 `vpc` | `hull shader declares vpc0 outside a fork or join phase: patch constants belong to the patch phases` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_hs.c` | 域的声明段、四个 `TES_*` 属性、域坐标、控制点与补丁常量输入、细分因子输入；与外壳共用翻译状态（`Shader_xlate.hs`） |
| 同目录 `ShaderTGSI.c` | 程序类型放行 ds_5.0；`DCL_INPUT`、`DCL_INPUT_SIV` 的域分支；`INPUT_DOMAIN_POINT` 源的分派；域不发 `RET` |
| 同目录 `ShaderTGSI_priv.h` | 本模块的入口声明（`Shader_tgsi_hs_dcl_input_siv` 等） |
| 同目录 `ShaderSM5_test.c` | 本模块的用例：三个枚举的逐值与保留值、`TES_*` 属性与 NIR 的 tess 信息、域坐标、控制点读（立即数与相对下标）、补丁常量、因子输入的排列表（TGSI 与 poly 改写后两层）、回错 |
| 同目录 `ShaderTestHarness.c` | 整链：`compile_tes_panfrost` 把域经 `poly_nir_lower_tes` 改成读缓冲的顶点程序（先 `nir_lower_io`，后把 poly 的缓冲指针换成常量），再按顶点程序进 panfrost |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c` | `TESSCOORD`、补丁级输入、四个 `TES_*` 属性落成 NIR；由[TGSI 到 NIR 的补充](../t2n/README.md)维护 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：两个微模块的触发条件、流程与约束，属性的换算表，设计选择。
- [testing.md](testing.md)：用例、判据、语料结果、开发板测试与验证记录。
