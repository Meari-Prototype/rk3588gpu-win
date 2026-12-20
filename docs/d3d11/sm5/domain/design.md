# 域着色器与细分参数的设计

本文件写域着色器的声明段、域坐标与控制点输入、补丁常量与细分因子输入、四个 TES 属性的换算流程、约束与设计选择。

## 概述

域着色器没有阶段：一段声明之后是直线指令流，末尾一个 `ret`。翻译状态与外壳共用 `ShaderTGSI_hs.c` 的 `struct hs_xlate`（挂在 `Shader_xlate.hs` 上，每次翻译分配），由 `is_domain` 分开两边的规则：控制点数与三个细分枚举是两边各声明一份的同一批操作码，控制点编号、阶段实例号与最大细分因子只属于外壳。

各微模块的配合顺序：`D11-SM5-DOM-DECL` 读声明段并换算四个属性；`D11-SM5-DOM-INPUT` 处理域坐标、控制点、补丁常量与细分因子输入。依赖的原因：

- 依赖[翻译框架](../framework/README.md)（`D11-SM5-FRAME`）：框架放行 ds_5.0 并把声明操作码分派进来；没有它程序不会进入本模块。
- 依赖[解析与操作码表](../parse/README.md)（`D11-SM5-PARSE`）：三个细分声明、控制点数、`dcl_input`、`dcl_input_siv` 与十二个因子系统值要能解析。
- 依赖[TGSI 到 NIR 的补充](../t2n/README.md)（`D11-SM5-T2N`）：`TESSCOORD`、补丁级输入、`TESSOUTER`/`TESSINNER` 的分量数组与四个 `TES_*` 属性在 `tgsi_to_nir` 一侧维护；没有这些落法，本模块发的 TGSI 过不了 `tgsi_to_nir`。

## D11-SM5-DOM-DECL 声明段与细分参数

### 触发条件

翻译域着色器时读到 `dcl_input_control_point_count`、`dcl_tess_domain`、`dcl_tess_partitioning`、`dcl_tess_output_primitive`，以及翻译末尾的 `Shader_tgsi_hs_end`。

### 流程

1. 输入控制点数 1～32，超限回错并写取值。它只用于核对控制点输入声明，TGSI 没有对应的属性：域的控制点输入在 NIR 里是 32 个控制点的数组，由 `tgsi_to_nir` 按最大补丁宽度声明。
2. 域 1～3、划分方式 1～4、输出拓扑 1～4，`UNDEFINED` 与保留值回错。域字段只有两位，4 编不进记号；划分方式与输出拓扑是三位，5～7 是保留值。
3. 域必须有。缺 `dcl_tess_domain` 时翻译回错写原因：`tgsi_to_nir` 对 `TES_PRIM_MODE` 是逐个属性查表、缺省值为 0，域 0 会被它判成非法（`invalid tessellation primitive 0`），原因不如在翻译层写清楚。
4. 划分方式与输出拓扑可以缺省。真实字节码就是这个形状：fxc 编出的 ds_5_0 只声明域，划分方式与输出拓扑写在 hull 里。
5. 翻译末尾按已声明的项发属性：

| 声明 | 取值 | 属性 |
|---|---|---|
| 域 | 等值线（1） | `TES_PRIM_MODE` = `MESA_PRIM_LINES` |
| 域 | 三角（2） | `TES_PRIM_MODE` = `MESA_PRIM_TRIANGLES` |
| 域 | 四边形（3） | `TES_PRIM_MODE` = `MESA_PRIM_QUADS` |
| 划分方式 | 整数（1）、2 的幂（2） | `TES_SPACING` = `PIPE_TESS_SPACING_EQUAL` |
| 划分方式 | 奇分数（3） | `TES_SPACING` = `PIPE_TESS_SPACING_FRACTIONAL_ODD` |
| 划分方式 | 偶分数（4） | `TES_SPACING` = `PIPE_TESS_SPACING_FRACTIONAL_EVEN` |
| 划分方式 | 没声明 | `TES_SPACING` = `PIPE_TESS_SPACING_EQUAL` |
| 输出拓扑 | 点（1） | `TES_POINT_MODE` = 1 |
| 输出拓扑 | 线（2） | 不发属性 |
| 输出拓扑 | 三角顺时针（3） | `TES_VERTEX_ORDER_CW` = 1 |
| 输出拓扑 | 三角逆时针（4） | `TES_VERTEX_ORDER_CW` = 0 |
| 输出拓扑 | 没声明 | 不发属性 |

### 约束

- `TGSI` 的 `TES_SPACING` 属性缺省是 0，`tgsi_to_nir` 把 0 读成奇分数间隔；D3D 的缺省划分是整数，因此没声明划分方式时由翻译层补等值间隔，不能留给缺省值。
- 2 的幂划分在域里按等值间隔：D3D11 的固定功能细分器把 2 的幂划分当作整数划分（微软参考细分器 `tessellator.cpp` 的 `TessellateTriDomain`、`TessellateQuadDomain`），外壳也不改因子（见[外壳着色器的阶段](../hull/design.md)）。外壳与域都不发 `TCS_TESS_FACTOR_ROUND_TO_POW2`。
- 输出拓扑没声明时不发绕向：没声明时不发 `TES_VERTEX_ORDER_CW`，`tgsi_to_nir` 按 `ccw = !value` 把缺省的 0 读成逆时针。这只是域 NIR 的缺省：D3D 的 `outputtopology` 是外壳属性，没有缺省；真实管线的输出拓扑按外壳的 NIR 取，不看域的这一项。
- 这些属性是给 `tgsi_to_nir` 与后续的消费方（`src/poly` 的细分器）读的；域程序的 TGSI 令牌本身不执行。

## D11-SM5-DOM-INPUT 域输入

### 触发条件

域着色器里读这些操作数：域坐标（类型 28）、输入控制点（类型 0 与 25）、补丁常量（类型 27）；以及对应的 `dcl_input`、`dcl_input_siv` 声明。

### 流程

| 输入 | D3D 操作数类型 | 落成什么 |
|---|---|---|
| `vDomain`（`SV_DomainLocation`） | 28 | `TGSI_SEMANTIC_TESSCOORD` 系统值，按需声明一次；`tgsi_to_nir` 落成 `nir_load_tess_coord` |
| 输入控制点 `v[控制点][寄存器]` | 0、25 | 一个 TGSI 输入寄存器；读时源带控制点维度下标（立即数或相对下标），`tgsi_to_nir` 落成控制点数组的一层。代码里的声明不带系统值名字；按域的 DDI 输入签名同一寄存器的条目配对语义（条目带名字用它，`UNDEFINED` 或没有条目用 `GENERIC`）——域的输入签名就是外壳输出签名那一份接口，两边按同一名字对上 |
| 补丁常量 `vpc#` | 27 | 查补丁常量映射表（与外壳同一份代码，见[外壳着色器的设计](../hull/design.md)的 `D11-SM5-HULL-FAC`）：补丁常量分量是 `TGSI_SEMANTIC_PATCH` 输入，语义下标是寄存器号，`tgsi_to_nir` 落成 `VARYING_SLOT_PATCH0 + #` |
| 细分因子 `vpc#.x` | 27（`dcl_input_siv`） | 映射表里的因子分量，`TESSOUTER`/`TESSINNER` 的一个元素，见下表 |

映射表的数据只取自 DDI 补丁常量签名（域的创建入口给的 `pPatchConstantSignature`），字节码声明只核对；补丁常量段为空时，声明了 `vpc` 的域回错，原因写出这一段的条数；不带签名翻译域时回错。读取：寄存器的分量都是补丁常量时直接读 `PATCH` 输入；只有 `.x` 一个因子时读那个元素；混排时按分量拼进临时寄存器。`vpc[r + 基址]` 按 `dcl_indexrange vpc#` 的范围对每个寄存器比较下标、按分量选，规范规定 `dcl_indexRange` 同样适用于 `vpc` 的读。

- 细分因子输入的映射与外壳写因子用的是同一个函数 `hs_tess_factor_slot`：

| 域 | D3D 声明（系统值名字与值） | 落成 |
|---|---|---|
| 三角 | `FINAL_TRI_U_EQ_0_EDGE_TESSFACTOR` (17) | `TESSOUTER.x` |
| 三角 | `FINAL_TRI_V_EQ_0_EDGE_TESSFACTOR` (18) | `TESSOUTER.y` |
| 三角 | `FINAL_TRI_W_EQ_0_EDGE_TESSFACTOR` (19) | `TESSOUTER.z` |
| 三角 | `FINAL_TRI_INSIDE_TESSFACTOR` (20) | `TESSINNER.x` |
| 四边形 | `FINAL_QUAD_U_EQ_0_EDGE_TESSFACTOR` (11) | `TESSOUTER.x` |
| 四边形 | `FINAL_QUAD_V_EQ_0_EDGE_TESSFACTOR` (12) | `TESSOUTER.y` |
| 四边形 | `FINAL_QUAD_U_EQ_1_EDGE_TESSFACTOR` (13) | `TESSOUTER.z` |
| 四边形 | `FINAL_QUAD_V_EQ_1_EDGE_TESSFACTOR` (14) | `TESSOUTER.w` |
| 四边形 | `FINAL_QUAD_U_INSIDE_TESSFACTOR` (15) | `TESSINNER.x` |
| 四边形 | `FINAL_QUAD_V_INSIDE_TESSFACTOR` (16) | `TESSINNER.y` |
| 等值线 | `FINAL_LINE_DENSITY_TESSFACTOR` (22) | `TESSOUTER.x` |
| 等值线 | `FINAL_LINE_DETAIL_TESSFACTOR` (21) | `TESSOUTER.y` |

- 名字与 WDK 头一致 `[SDK: um/d3d11TokenizedProgramFormat.hpp:2074-2085]`；排列的外因见 `docs/d3d11/sm5/hull/design.md` 的"细分因子的排列"一节。
- 因子输入的声明掩码必须是 `.x`：D3D 的因子是标量，fxc 对每个因子写一个 `vpc#.x`。
- 输出走 SM4 的通用路径：普通 `dcl_output o#` 落成 `GENERIC`（语义下标是寄存器号），`dcl_output_siv` 落成系统值（`SV_Position` → `POSITION`）。

### 约束

- `vDomain` 不能带下标；控制点输入必须是两维（`[控制点][寄存器]`）。
- 控制点输入声明的控制点数与 `dcl_input_control_point_count` 不一致时回错，两个数都写进原因。
- 同一个输入寄存器两次声明成不同的系统值时回错。同一个寄存器在后面的声明里扩大用到的分量只合并掩码。
- 补丁常量与细分因子共用 D3D 的补丁寄存器号：同一个寄存器可以 `.x` 是因子、其余分量是补丁常量；同一个分量声明成两种落点时回错（`declared twice`）。补丁常量在域里是 PATCH 语义的输入，细分因子是 `TESSOUTER`/`TESSINNER` 的元素。
- 只属于外壳的输入（`vOutputControlPointID`、`vForkInstanceID`、`vJoinInstanceID`、输出控制点）在域里回错，原因写 `only the hull stage allows it`。
- 域程序不发 `TGSI_RET`。D3D 的域字节码只以末尾一个 `ret` 结束；`tgsi_to_nir` 在每个 `RET` 之前也补输出存储（`ttn_add_output_stores`），照发 `ret` 也能写出 `o#`，只是多一份重复的输出存储，外加 `TGSI_OPCODE_RET` 翻译时套上的一个 `if (true)` 分支。不发时只剩指令流收尾处那一份存储；参考实现照发，效果相同。单测核 TGSI 的 `RET` 为 0，且输出变量上仍有存储。

## 整链：经 `src/poly` 改成读缓冲的顶点程序

panfrost 的编译器没有 TES 阶段，域程序翻成 TGSI 之后还要经 `poly_nir_lower_tes(tes, true)` 改成顶点程序，再交 panfrost 的顶点编译：

| 部分 | 改写之后 |
|---|---|
| 域坐标 `TESSCOORD` | 从 tess 参数缓冲的坐标缓冲读两个定点数，再除以 65536 换成浮点 |
| 控制点输入 | 从 tess 参数缓冲的逐顶点输出区读，顶点编号由硬件给（`load_vertex_id`） |
| 补丁常量与细分因子输入 | 从 tess 参数缓冲的补丁常量区与因子槽读 |
| `load_patch_vertices_in` | 从 tess 参数的输出补丁长度读 |
| `load_primitive_id` | 补丁号从顶点编号算（`poly_tes_patch_id`） |
| 输出 | 保持 `store_output`，按顶点程序的输出走 |
| 点模式 | poly 补一条 `gl_PointSize = 1.0` 的输出写；驱动在编译前把它的槽挪到其它输出之后（`src/panfrost/compiler/pan_nir_poly.h` 的 `pan_nir_move_point_size_after_outputs`），否则与位置的槽合并时 32 位与 16 位的写触发位宽断言 |

- 因子槽与上面 `D11-SM5-DOM-INPUT` 的因子输入映射表一致：`TESSOUTER.x/y/z/w` 是每补丁的第 0～3 个 float，`TESSINNER.x/y` 是第 4、5 个。单测 `ds_poly_factor_*` 把三种域 × 四种划分各跑一遍，核每个输出读的是表中那一槽。
- 阶段与属性：改写把 `info.stage` 换成 `VERTEX` 并置 `info.vs.tes_poly`，属性（`TES_PRIM_MODE`、`TES_SPACING`、`TES_POINT_MODE`、`TES_VERTEX_ORDER_CW`）在改写时读一次就丢掉，与 asahi、AGX 的做法相同。
- 点模式从外壳来：D3D 的 `ds_5_0` 只声明域（`dcl_tess_domain`），输出拓扑由外壳的 `dcl_tess_output_primitive` 声明（`ShaderTGSI_hs.c` 的 `hs_emit_tes_properties` 按外壳那一份发属性）；域 NIR 里的 `point_mode` 因此恒为 0。驱动侧编译入口 `panfrost_tes_compile` 把外壳声明的点模式作参数交给 `panfrost_tes_compile_nir`，置进 `info.tess.point_mode` 再调 `poly_nir_lower_tes`；硬件变体按（点模式，像素着色器读图元编号）缓存四份。
- 像素着色器读 `SV_PrimitiveID`（没有几何着色器）时，这一变体多写一条补丁号的 flat 输出，经 tiler 的图元编号机制交给片段阶段；落法见[域着色器绘制](../../tessellation/ds-draw/design.md)。
- 单元测试的 `compile_tes_panfrost` 走的就是这两步：先 `nir_lower_io`，再 `poly_nir_lower_tes`，然后把 poly 的参数缓冲指针换成常量地址按顶点程序编译。单测不需要真实地址；因子落点核的是地址里的常量偏移。
- 驱动侧的编译入口已接（`pan_tess.h` 的 `panfrost_tes_compile_nir` 与 `pan_tess.c` 的 `panfrost_tes_compile`，按点模式缓存，编译走 panfrost 的顶点路径）；真实的地址按补丁分配、由派发链在接几何链之前填 `poly.tess_params`（已接）。功能等级缺省报 11_1，运行时送 `ds_5_0`；`RK_UMD_FL11=0` 时退到 10_1，那时收不到。电脑上由单测与探针覆盖。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 域与外壳放在 `ShaderTGSI_hs.c` | 两个阶段的声明段是同一批操作码（147～151），控制点数与三个枚举两边各声明一份 | 另建 `ShaderTGSI_ds.c`，把同一批声明写两遍 | `[SDK: um/d3d11TokenizedProgramFormat.hpp:300-307]` |
| 细分因子输入与外壳写因子共用一个映射函数 | 两边必须一致，否则外壳写的因子与域读的因子对不上 | 各写一张表 | `本项目 ShaderTGSI_hs.c` 的 `hs_tess_factor_slot` |
| 属性在翻译末尾发 | 声明可以分散，末尾一处发不必处理同一声明两次的先后；与参考实现的 `emit_tessellation_properties` 同一时机 | 在声明处直接发属性 | `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/ShaderTGSI.c:6686]` |
| 缺 `dcl_tess_domain` 回错 | `tgsi_to_nir` 没有可用的缺省域，缺了它整条以 `invalid tessellation primitive 0` 失败 | 缺省成三角域 | `本项目 tgsi_to_nir.c` 的 `TGSI_PROPERTY_TES_PRIM_MODE` 分支 |
| 没声明划分方式时补等值间隔 | `tgsi_to_nir` 把属性缺省值 0 读成奇分数间隔；D3D 的缺省是整数 | 不发属性，让缺省值生效 | `本项目 tgsi_to_nir.c` 的 `TES_SPACING` 分支 |
| 2 的幂按等值间隔 | Vulkan 没有 2 的幂间隔；外壳已把因子取到 2 的幂 | 域里再造一种间隔 | `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/ShaderTGSI.c:3553]` |
| 输出拓扑没声明时不发绕向 | 没声明时不发 `TES_VERTEX_ORDER_CW`，`tgsi_to_nir` 按 `ccw = !value` 把缺省的 0 读成逆时针；这只是域 NIR 的缺省，真实管线的输出拓扑按外壳的 NIR 取，不看域的这一项 | 缺省成顺时针 | `[参考: 同文件 :3571-3582]` |
| 域不发 `RET` | 见上一条约束：少一份重复的输出存储和一个 `if (true)` 分支 | 照发 `ret`（参考实现的做法，输出同样写得出） | `本项目 tgsi_to_nir.c` 的 `ttn_add_output_stores` 与 `TGSI_OPCODE_RET` 分支 |
| 因子输入掩码必须是 `.x` | D3D 的因子是标量；多分量没有可落的位置 | 取第一个分量 | `本项目 ShaderTGSI.c` 的 `DCL_OUTPUT_SIV` 因子分支 |
