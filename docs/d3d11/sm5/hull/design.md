# 外壳着色器的阶段的设计

本文件写外壳着色器的声明、阶段折叠、实例分配、隐式直通、细分因子与补丁常量的输出、带下标的输出写以及编号输入与控制点读取的流程、约束与设计选择。

## 概述

D3D 的外壳着色器是一段声明后面最多三个阶段：控制点阶段、分叉阶段、合并阶段。TGSI 只有一个外壳程序，因此三个阶段折进同一个程序的指令流：

| 阶段 | 在 TGSI 里的形状 |
|---|---|
| 控制点阶段 | 不加条件，直接在调用号上运行；每个调用写自己那一份控制点输出 |
| 分叉阶段、合并阶段 | `UIF(调用号 < 实例数) { … }`，实例数大于输出控制点个数时里面再套一层 `BGNLOOP`；收尾 `ENDIF` 加 `BARRIER` |

阶段里的 `ret`、`retc` 只结束本阶段的本实例：含阶段内返回的外壳另外给每个阶段体包一层单趟循环，返回发成 `BRK`，见下文 `D11-SM5-HULL-PHASE` 的"约束"。

翻译状态是 `ShaderTGSI_hs.c` 的 `struct hs_xlate`，挂在 `Shader_xlate.hs` 上，每次翻译由 `Shader_tgsi_hs_begin` 分配并清零。声明段的输入控制点数随翻译元数据（`Shader_tgsi_info.input_control_points`）交出。状态分五类：声明段读出的补丁形状（控制点数、域、划分方式、输出拓扑）、当前阶段（是否挂起、是否打开、实例数、是否循环）、隐式直通的状态（输入控制点是否按签名声明）、补丁常量映射表（细分因子与补丁常量的落点、`dcl_indexrange` 登记的范围、本条指令挂起的写）、DDI 签名。

各微模块的配合顺序：`D11-SM5-HULL-DECL` 读声明并发属性；`D11-SM5-HULL-PHASE` 按阶段标记开合条件块与屏障；`D11-SM5-HULL-FAC` 处理补丁阶段的输出与带下标的写；`D11-SM5-HULL-INPUT` 处理编号输入与控制点读取；`D11-SM5-HULL-PASS` 在翻译末尾按已声明的输入补输出。依赖的原因：

- 依赖[翻译框架](../framework/README.md)（`D11-SM5-FRAME`）：框架放行 hs_5.0 并把外壳的阶段操作码分派进来；没有它程序不会进入本模块。
- 依赖[解析与操作码表](../parse/README.md)（`D11-SM5-PARSE`）：阶段标记、8 个声明、`dcl_indexrange` 与十二个细分因子系统值要能解析，位域与尾部 DWORD 由解析器填好。
- 依赖[TGSI 到 NIR 的补充](../t2n/README.md)（`D11-SM5-T2N`）：控制点输入输出的数组形状、补丁变量、细分因子的上限在 `tgsi_to_nir` 一侧维护；没有这些落法，本模块发的 TGSI 过不了 `tgsi_to_nir`。

## D11-SM5-HULL-DECL 声明段

### 触发条件

翻译外壳程序时读到 `hs_decls` 之后的操作码：`dcl_input_control_point_count`、`dcl_output_control_point_count`、`dcl_tess_domain`、`dcl_tess_partitioning`、`dcl_tess_output_primitive`、`dcl_hs_max_tessfactor`，以及 `dcl_input`、`dcl_input_siv`、`dcl_output`、`dcl_output_siv`。

### 流程

1. 输入控制点数 1～32，输出控制点数 0～32，超限回错并写取值。规范允许外壳不输出控制点 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:19990-20003，22.3.19 dcl_output_control_point_count]`。输出控制点数同时进 `TGSI_PROPERTY_TCS_VERTICES_OUT`：`tgsi_to_nir` 按它声明输出控制点数组。
2. 域 1～3、划分方式 1～4、输出拓扑 1～4，`UNDEFINED` 与保留值回错。2 的幂划分按整数划分处理，不发 `TGSI_PROPERTY_TCS_TESS_FACTOR_ROUND_TO_POW2`，外壳不改因子（原因见本节"约束"）。翻译末尾把这三个声明按外壳自己的取值发成 `TES_PRIM_MODE`、`TES_SPACING`、`TES_VERTEX_ORDER_CW`、`TES_POINT_MODE`（真实管线的域着色器只声明域，下游从外壳的 NIR 取划分方式与输出拓扑）。
3. `dcl_hs_max_tessfactor` 的值是按浮点位形存的 DWORD，原样进 `TGSI_PROPERTY_TCS_TESS_FACTOR_MAX`；上限由 `tgsi_to_nir` 在写细分因子时夹，越界按 64。
4. 控制点输入是 `dcl_input v[控制点数][寄存器]`（操作数类型 `INPUT` 或 `INPUT_CONTROL_POINT`）。同一个寄存器在后面的阶段再声明一次只扩大"用到的分量"，不换寄存器：控制点内容不变，TGSI 的一个输入寄存器就是整个 vec4。
5. 控制点输出是 `dcl_output o[寄存器]`（操作数类型 `OUTPUT` 或 `OUTPUT_CONTROL_POINT`），按寄存器下标声明一个 TGSI 输出；代码里的声明不带系统值名字，有 DDI 签名时按输出签名同一寄存器的条目配对语义（条目带名字用它，`UNDEFINED` 或没有条目用 `GENERIC`）。补丁阶段里的普通 `dcl_output` 是补丁常量，见 `D11-SM5-HULL-FAC`。

### 约束

- 控制点输入声明里的控制点数与 `dcl_input_control_point_count` 不一致时回错：两个数都写进原因。
- 同一个输入寄存器两次声明成不同的系统值（一个是 `SV_Position`、另一个不是）时回错。
- D3D11 的固定功能细分器把 2 的幂划分当作整数划分：微软参考细分器在三角域与四边形域的细分函数里把两者一起向上取整到整数（`src/gallium/auxiliary/tessellator/tessellator.cpp` 的 `TessellateTriDomain`、`TessellateQuadDomain`，注释 "pow2 or integer, round to next int (hw doesn't care about pow2 distinction)"）。参照设备 WARP 上 2 的幂划分的产出点数也与整数划分相同。当外壳把因子取到 2 的幂时，产出的图元会多于参照设备：开发板实测 `fl11probe -tess` 的 `tess_domain_so tri/pow2/fac-distinct` 出 246 条流输出记录，WARP 出 135 条。因此外壳不改因子，域按等值间隔细分。
- 域、划分方式与输出拓扑在外壳和域里各声明一份。外壳这一份除本程序的属性外，还在翻译末尾按自己的声明发 `TES_*` 属性进自己的 NIR：真实管线的域着色器只声明域，下游取划分方式与输出拓扑要看外壳的 NIR。域程序那边按域自己的声明发同一组属性（没声明划分时按 D3D 的缺省发等值间隔）。
- 分叉与合并阶段里声明的输出是补丁常量，不属于本微模块。

## D11-SM5-HULL-PHASE 阶段折叠与实例数

### 触发条件

读到 `hs_control_point_phase`、`hs_fork_phase`、`hs_join_phase`、`dcl_hs_fork_phase_instance_count`、`dcl_hs_join_phase_instance_count` 时进入本节；另一路是主翻译循环里每条指令进翻译之前的挂钩，用来按默认实例数打开挂起的阶段。

### 流程

1. `hs_control_point_phase`：只记下"有控制点阶段"。它在分叉或合并阶段之后出现、或出现两次都回错。
2. `hs_fork_phase`、`hs_join_phase`：先收掉上一个阶段，控制点阶段之后补一条屏障，然后把阶段挂起。挂起的阶段不发任何指令。
3. 阶段里的第一条指令决定实例数：`dcl_hs_fork_phase_instance_count` 或 `dcl_hs_join_phase_instance_count` 按声明的个数打开，其它指令按 1 个实例打开。这样不会先发一个空条件块和一条多余的屏障。
4. 打开阶段：`实例号 = 调用号`；`UIF(调用号 < 实例数)`；实例数大于调用个数时再 `BGNLOOP`。调用个数是输出控制点数，0 个输出控制点时按 1 个调用（`hs_invocations`）：补丁常量函数仍要每补丁执行一次（D3D11 功能规范 22.3.19）；GL 与 Vulkan 没有 0 个输出控制点，NIR 的 `tcs_vertices_out` 为 0 时的调用个数没有参考，按 1 个推断。panfrost 的直接绘制与间接绘制都按 1 个线程派发外壳（[补丁形态](../../tessellation/patch-forms/design.md)）。
5. 收尾：循环里先 `实例号 += 调用个数`，到声明的实例数就 `BRK`；然后 `ENDLOOP`、`ENDIF`、`BARRIER`。
6. 翻译末尾把最后挂起的阶段按 1 个实例打开再收掉，保证条件块与屏障成对。

### 约束

- 实例数 1～32。实例数声明不是阶段里的第一条指令时回错：D3D 要求它是阶段的第一条。
- 实例数声明写进另一种阶段（分叉阶段里写合并的实例数）时回错。
- 实例号用临时寄存器存，循环每轮加调用个数；它不交还给 `ureg`，后续指令不会把它当空闲寄存器复用。
- 屏障的条数：每个补丁阶段收尾一条；有控制点阶段时它之后再加一条；没有控制点阶段而隐式直通复制了输出时，直通之后再加一条。外壳程序的阶段里不发 `TGSI_RET`：D3D 的每个阶段以 `ret` 结束，原样发出会在 `tgsi_to_nir` 里变成 `nir_jump_return`，把后面的屏障与补丁阶段全变成死代码（`hs_cp_fork` 的 NIR 屏障曾因此从 2 掉到 0）。单测核外壳 TGSI 的 `RET` 为 0，且 `hs_cp_fork` 过 `tgsi_to_nir` 后仍有屏障。子程序（`label` 与 `call`）里的 `ret` 照发：它只从子程序返回到调用处，不影响主程序里的阶段与屏障；不发时子程序里条件块中的 `ret` 后面的指令会照样执行。
- 阶段里的 `ret`、`retc` 只结束本阶段的本实例（D3D11 功能规范第 11660～11662 行 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:11660-11662]`）。阶段折叠在同一个主程序里，直接发 `RET` 会结束整个外壳程序，因此改成跳出阶段体的单趟循环：
  1. 主翻译循环之前先用一份解析器副本扫一遍令牌流（`ShaderTGSI.c` 的 `shader_has_phase_return`），问"子程序之外有没有阶段内的返回"：任一 `retc`；`if`、`loop`、`switch` 嵌套里的 `ret`；不在嵌套里、后面的操作码又不是阶段标记（`hs_control_point_phase`、`hs_fork_phase`、`hs_join_phase`）或 `label`（或已到流末尾）的 `ret`。第一个 `label` 之后是子程序体，扫到就停。没有阶段内返回的外壳不包循环，TGSI 与改动前逐条相同。
  2. 有阶段内返回时，每个阶段体外面包一层单趟循环：`BGNLOOP`，把返回标记（按需声明的临时寄存器，只用 `.x`）写 0，阶段体，`BRK`，`ENDLOOP`。控制点阶段的循环从 `hs_control_point_phase` 之后到控制点屏障之前，分叉与合并阶段的在 `hs_begin_patch_phase` 打开的实例循环之内、`hs_end_patch_phase` 之前（实例号的推进与出口判断在它之外，所以返回只结束本实例）。阶段的屏障都在循环之外。
  3. 阶段体里、`loop`/`switch` 深度为 0 时的返回：`ret` 发 `BRK`，`retc` 发 `UIF 条件`、`BRK`、`ENDIF`（`retc_z` 先取反，与其它条件指令同一写法）。阶段收尾的那条 `ret`（后面紧跟下一个阶段标记、`label` 或已到流末尾）不发 `BRK`：它由阶段体收尾的那条 `BRK` 完成，跳到的正是同一个地方，预扫描也按这一条把它排除在阶段内返回之外，两边同一口径。深度不为 0 时先把返回标记写成全 1 再 `BRK`；每个 `ENDLOOP`、`ENDSWITCH` 关掉一层带返回的结构之后紧跟 `UIF 返回标记`、`BRK`、`ENDIF`，逐层往外传到阶段的单趟循环。`switch` 与 `loop` 同样计层：`tgsi_to_nir` 把 `SWITCH` 翻成只执行一次的循环，`BRK` 结束的是最内层的循环或 `switch`。层数与"这一层里有返回"由 `ShaderTGSI_hs.c` 的 `hs_flow_open`、`hs_flow_close` 在每条指令前后维护，返回本身由 `Shader_tgsi_hs_phase_return` 发；阶段收尾 `ret` 的判定由 `ShaderTGSI.c` 的 `shader_ret_ends_phase` 看下一个操作码。
  4. 子程序里的 `ret`、`retc` 不变，仍是 TGSI `RET`（返回调用方）。
  5. 域着色器只有一个程序，不走上面的循环：子程序之外、`if`/`loop`/`switch` 嵌套里的 `ret` 发 `RET`（`tgsi_to_nir` 在每个主程序 `RET` 之前存输出）；深度为 0 的末尾那一条不发。深度由主翻译循环按 `if`、`loop`、`switch` 计数。
  参考 dxbc-spirv 把每个阶段建成一个函数、`ret` 从函数返回 `[参考: ext-src/dxbc-spirv/dxbc/dxbc_converter.cpp:724-786，2964-2986]`，效果相同。不照搬函数结构的原因：TGSI 的子程序必须整体排在主程序指令之外（`src/gallium/auxiliary/nir/tgsi_to_nir.c` 的 `ttn_enter_subroutine` 只在第一个 `BGNSUB` 处记一次主程序构建器，`ENDSUB` 时恢复到那个位置），阶段体排在主程序之外要两遍翻译，而阶段体是按字节码次序一边解析一边发的。
- 条件块带 TGSI 标签：`ureg_UIF` 的标签修补到这一支的 `ENDIF`（`ShaderTGSI_priv.h` 的 `Shader_tgsi_uif_begin`、`Shader_tgsi_uif_end` 一对）。`tgsi_to_nir` 不读标签，但软件屏的 `tgsi_exec` 在条件为假时跳到标签，留 0 会跳回指令 0，条件栈越压越深直到断言（`tgsi_exec.c` 的 `CondStackTop`）。外壳在软件屏上不执行（DDI 还不收），修补是为了与接口分派用同一套写法。循环（`ureg_BGNLOOP`、`ureg_ENDLOOP`）的标签仍然传空：`tgsi_to_nir` 不读它，`tgsi_exec` 的循环按运行时记下的 `BGNLOOP` 位置跳回，也不读它；SM4 的 `if`、`else` 与条件指令同样给 `UIF`、`ELSE` 修补标签。

## D11-SM5-HULL-FAC 细分因子、补丁常量与带下标的读写

### 触发条件

补丁阶段里读到四类东西：`dcl_output_siv` 带十二个细分因子系统值之一；普通 `dcl_output`（补丁常量）；`dcl_input` 与 `dcl_input_siv` 声明的 `vpc#`（合并阶段读补丁常量与细分因子）；`dcl_indexrange` 与带下标的读写 `o[r + 基址]`、`vpc[r + 基址]`。补丁阶段内写 `o#` 的指令与读 `vpc#` 的指令都经过这里。

### 细分因子的排列

D3D 的细分因子在字节码里是一串标量输出寄存器（`o#.x`），系统值名字指明是哪一条边或内部因子；TGSI 把它们打包成 `TESSOUTER` 一个 vec4 和 `TESSINNER` 一个 vec4（只用前两位），`tgsi_to_nir` 再落成 NIR 的 `tess_level_outer[4]` 与 `tess_level_inner[2]`。下表是这三种域 × 四种划分（整数、2 的幂、奇分数、偶分数）一律适用的对应；划分方式只影响细分器的取整（2 的幂与整数划分相同），不改排列；上限由 `TCS_TESS_FACTOR_MAX` 夹。

| 域 | D3D 输出寄存器 | D3D 系统值名字（WDK 值） | TGSI | NIR |
|---|---|---|---|---|
| 三角 | `o0.x` | `FINAL_TRI_U_EQ_0_EDGE_TESSFACTOR` (17) | `TESSOUTER.x` | `tess_level_outer[0]` |
| 三角 | `o1.x` | `FINAL_TRI_V_EQ_0_EDGE_TESSFACTOR` (18) | `TESSOUTER.y` | `tess_level_outer[1]` |
| 三角 | `o2.x` | `FINAL_TRI_W_EQ_0_EDGE_TESSFACTOR` (19) | `TESSOUTER.z` | `tess_level_outer[2]` |
| 三角 | `o3.x` | `FINAL_TRI_INSIDE_TESSFACTOR` (20) | `TESSINNER.x` | `tess_level_inner[0]` |
| 四边形 | `o0.x` | `FINAL_QUAD_U_EQ_0_EDGE_TESSFACTOR` (11) | `TESSOUTER.x` | `tess_level_outer[0]` |
| 四边形 | `o1.x` | `FINAL_QUAD_V_EQ_0_EDGE_TESSFACTOR` (12) | `TESSOUTER.y` | `tess_level_outer[1]` |
| 四边形 | `o2.x` | `FINAL_QUAD_U_EQ_1_EDGE_TESSFACTOR` (13) | `TESSOUTER.z` | `tess_level_outer[2]` |
| 四边形 | `o3.x` | `FINAL_QUAD_V_EQ_1_EDGE_TESSFACTOR` (14) | `TESSOUTER.w` | `tess_level_outer[3]` |
| 四边形 | `o4.x` | `FINAL_QUAD_U_INSIDE_TESSFACTOR` (15) | `TESSINNER.x` | `tess_level_inner[0]` |
| 四边形 | `o5.x` | `FINAL_QUAD_V_INSIDE_TESSFACTOR` (16) | `TESSINNER.y` | `tess_level_inner[1]` |
| 等值线 | `o0.x` | `FINAL_LINE_DENSITY_TESSFACTOR` (22) | `TESSOUTER.x` | `tess_level_outer[0]` |
| 等值线 | `o1.x` | `FINAL_LINE_DETAIL_TESSFACTOR` (21) | `TESSOUTER.y` | `tess_level_outer[1]` |

- 名字与 WDK 头 `d3d11TokenizedProgramFormat.hpp` 的 `D3D10_SB_NAME` 定义一致；NIR 一侧的排列由本项目的消费方定：`src/poly` 把 GL 语义的 `outer[0..3]`、`inner[0..1]` 依次交给微软参考细分器的 `Ueq0`、`Veq0`、`Ueq1`、`Veq1`、`U inside`、`V inside`（`src/gallium/auxiliary/tessellator/p_tessellator.cpp` 的 `Tessellate`），细分器从 `factors[0..3]` 取 outer、`factors[4..5]` 取 inner（同目录 `tessellator.cpp` 的 `CHWTessellator::QuadProcessTessFactors` 一组 Process 函数，`src/poly/cl/tessellator.h` 的 `poly_tess_tri/quad/isoline_process`）。两边的名字一一对应，因此 D3D 的 `U inside` 是 `inner.x`、`V inside` 是 `inner.y`。
- 与参考实现的一处不同：virtio-win-mesa 的 `tcs_tess_factor_writemask`（`ShaderTGSI.c`）把四边形的 `U inside` 落到 `TESSINNER.y`、`V inside` 落到 `.x`。它运行在 virgl 上；本项目的消费方是上面那份参考细分器，按 `x=U inside`、`y=V inside` 读，因此这里按 D3D 下标直接对应，不跟参考实现换位。单测 `hs_factor_table_quad` 逐位核（值 14 与 15 落在 `tess_level_inner[0]`、`[1]`）。
- `tgsi_to_nir` 把 `tess_level_outer` 固定声明成四个分量、`tess_level_inner` 固定两个分量，与域无关；没写的分量不产生 store。单测 `hs_factor_table_*` 核 NIR 层 store 的条数与下标，`hs_poly_factor_*` 再核一层：同一张表在 `poly_nir_lower_tcs` 之后仍然落在每补丁的第 0～3 个 float（outer）与第 4、5 个 float（inner），三种域 × 四种划分各一遍（见"整链"一节）。

### 补丁常量映射表

外壳补丁阶段的输出、合并阶段的 `vpc#` 输入与域的 `vpc#` 输入是同一份接口：分叉、合并阶段的输出共用一组寄存器，合并阶段的 `vpc` 与分叉阶段的 `o#` 共用寄存器空间，细分因子也在这个空间里 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:11542-11550，19713-19716]`。`ShaderTGSI_hs.c` 的“补丁常量”一节按参考 dxbc-spirv 的做法 `[参考: ext-src/dxbc-spirv/dxbc/dxbc_io_map.cpp:2040-2070 寄存器规范化、2186-2200 签名选择、1047-1130 declareTessFactor、66-118 handleDclIndexRange]` 建一张以（寄存器, 分量）为键的表 `pc_map`：

| 分量 | 落点 |
|---|---|
| 系统值是细分因子 | `TESSOUTER` 或 `TESSINNER` 的一个元素，元素号见上一节的排列表 |
| 其余（补丁常量） | `TGSI_SEMANTIC_PATCH[寄存器]` 的同名分量，`tgsi_to_nir` 落成 `VARYING_SLOT_PATCH0 + 寄存器` |

表的数据只取自 DDI 补丁常量签名（`D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES::pPatchConstantSignature`，外壳与域的创建入口都给），与 dxbc-spirv 对补丁常量寄存器只取补丁常量签名相同 `[参考: ext-src/dxbc-spirv/dxbc/dxbc_io_map.cpp:2195-2211 selectSignature]`：

- 翻译开始时按签名建表。签名列出接口上的全部分量（包括字节码只在后面的阶段才声明、却已在一个范围里的寄存器）。
- 字节码的 `dcl_output`、`dcl_output_siv`、`dcl_input`、`dcl_input_siv` 与 `dcl_indexrange` 只与表核对，不往表里添。声明的分量与表里不一致时回错，原因写出补丁常量段的条数，例如 `hull shader declares o4.y as a patch constant (system value 0); the patch constant signature has nothing there (6 entries in that section)`。
- 补丁常量段为空时表是空的：不声明补丁常量的着色器正常翻译（域只在要读细分因子时才声明对应的 `vpc` `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:12614，12.2.2 节]`），声明了补丁常量的着色器按上一条回错。
- 段的条数不为 0 而条目指针为空时回错（`patch constant signature has 2 entries but no entry pointer`）。
- 不带签名翻译外壳或域时 `Shader_tgsi_hs_begin` 回错（`hull shader (type 3) translated without the DDI tessellation I/O signatures: the input, output and patch constant sections are required`），不按字节码的声明另推接口。

落点用到的 TGSI 寄存器第一次用到时声明：外壳是输出（`TESSOUTER`、`TESSINNER`、`PATCH[#]`），域是输入。同一个寄存器可以 `.x` 是因子、其余分量是补丁常量（探针 `tess_primid` 的外壳是 `dcl_output_siv o0.x` 加 `dcl_output o0.y`），两种落点各得一个 TGSI 寄存器。控制点输出在 `Shader_xlate.outputs[]`，与这张表不共用：同一个 D3D 输出下标在控制点阶段与补丁阶段表示不同的东西。

### 读写

写（`Shader_tgsi_hs_patch_dst`，`translate_dst_operand` 在补丁阶段遇到 `o#` 时先交给它）：

1. 目的换成临时寄存器，指令按 D3D 的写掩码写它。同一条指令对同一个目的操作数多次取目的时给同一个临时寄存器。
2. 立即数下标：写掩码的每个分量都要在表里，否则回错（`writes o5.y in a fork or join phase, but it is not a declared patch constant or tessellation factor`）。
3. 带下标（`o[r0.x + 基址]`）：基址要落在本阶段某个 `dcl_indexrange o#` 的范围里，否则回错；下标在指令之前快照（`UADD 下标 = r0.x + 基址`），同一条指令的另一个目的操作数可能覆盖下标所在的寄存器。
4. 指令收尾（`Shader_tgsi_hs_after_opcode`）按表搬：落 `PATCH` 的分量合成一条 `MOV`（分量不换位），因子逐个分量一条 `MOV` 到 `TESSOUTER`/`TESSINNER` 的元素，源取临时寄存器的同名分量。带下标的写对范围里的每个寄存器发 `UIF(下标 == #) { MOV … }`，表里没有的分量跳过。

读（`vpc#`，合并阶段与域）：

1. 寄存器的分量都落 `PATCH` 时直接读那个 `PATCH` 寄存器，分量不换位。
2. 只有 `.x` 一个因子时读那个元素，各分量都是它。
3. 因子与补丁常量混排时按分量拼进临时寄存器，表里没有的分量是 0。
4. 带下标（`vpc[r0.x + 基址]`）：基址要落在某个 `dcl_indexrange vpc#` 的范围里；对范围里的每个寄存器比较下标，按分量 `UCMP` 选，下标落在范围外时结果是 0。规范规定 `dcl_indexRange` 同样适用于 `vpc` 的读 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 22.3.30 dcl_indexRange]`。

外壳合并阶段读的是分叉阶段写出的输出（`tgsi_to_nir` 落成对外壳输出的载入）；读细分因子时读 `TESSOUTER`/`TESSINNER` 输出，拼成四分量的一侧在 `tgsi_to_nir`（[TGSI 到 NIR 的补充](../t2n/README.md)）。

`dcl_indexrange` 只登记外壳补丁阶段 `o#` 与 `vpc#` 上的范围；外壳的范围只在声明它的阶段里有效，每个补丁阶段打开时清空，域的范围对整个程序有效。输入控制点上的范围由通用的输入间接寻址处理（`ShaderTGSI.c` 的 `translate_input_indirect`）。

fxc 产生的带下标写法：所有因子取同一个常量时，fxc 把逐个因子的写合成带实例数的分叉阶段，按 `vForkInstanceID` 写 `o[r0.x + 基址].x`（探针 `tess_primid`、`tess_inst`、`tess_indirect` 的外壳）；按分叉实例下标写的补丁常量数组，例如 SubD11 外壳的 `dcl_indexrange o6.x 8`、PNTriangles11 外壳的 `dcl_indexrange o0.yzw 4`（`o0.x`～`o2.x` 是边因子，`o0.yzw`～`o3.yzw` 是补丁常量）。SubD11 的 `SubDToBezierHS4444` 在一个分叉阶段里声明 `o14`、`o17`～`o19`，范围却是 `o14.x 6`，`o15`、`o16` 由后面的阶段声明：它们在补丁常量签名里，本来就在表里。范围盖到签名里没有的寄存器时，带下标的读写跳过那个寄存器（读出 0）。

### 约束

- 因子输出必须在补丁阶段里声明；写在控制点阶段回错（`outside a fork or join phase`）。`vpc#` 在外壳里同样只在补丁阶段声明与读。
- 因子是标量（`.x`）；声明的掩码不是单个分量时回错（`factors are scalar (.x)`），签名里的因子条目同样核。
- 同一个分量不能既是因子又是补丁常量，也不能是两个不同的因子：外壳的 `o#` 回错写 `in the same component`，`vpc#` 回错写 `declared twice`。
- 一条指令最多两个补丁常量目的（D3D 一条指令最多两个目的），一个阶段最多 32 个补丁常量范围；超过时回错。
- 补丁常量签名里只有细分因子带系统值；其它系统值回错写条目号、寄存器与取值。

## D11-SM5-HULL-INPUT 编号输入与控制点读取

### 触发条件

外壳程序里读这些操作数：控制点编号（类型 22）、分叉与合并的实例号（23、24）、`vPrim`（类型 11）、补丁常量（27）、输出控制点（26）；以及对应的 `dcl_input`/`dcl_input_siv` 声明。

### 流程

| 输入 | D3D 操作数类型 | 落成什么 |
|---|---|---|
| `vOutputControlPointID` | 22 | `TGSI_SEMANTIC_INVOCATIONID` 系统值（`gl_InvocationID`）。按需声明一次 |
| `vForkInstanceID`、`vJoinInstanceID` | 23、24 | 阶段打开时从调用号起算的临时寄存器（`hs_xlate.phase_instance_id`），循环里每轮加输出控制点个数 |
| `vPrim` | 11 | `TGSI_SEMANTIC_PRIMID` 系统值。`dcl_input vPrim` 只声明，读取走 SM4 已有的 `INPUT_PRIMITIVEID` 源路径 |
| 补丁常量 `vpc#` | 27 | 查补丁常量映射表（见 `D11-SM5-HULL-FAC`）：合并阶段读分叉阶段写出的补丁常量与细分因子输出，`tgsi_to_nir` 落成对外壳输出的载入，不另声明输入接口；立即数与带下标两种下标都收 |
| 输出控制点 `vocp[cp][reg]` | 26 | 控制点阶段输出的带控制点下标的源（TGSI 输出源 + 维度下标）。`tgsi_to_nir` 的 `ttn_src_for_file_and_index` 落成输出变量数组上的一层下标，`poly_nir_lower_tcs` 再改成从 tess 参数缓冲的逐顶点输出区读，见[整链](#整链经-srcpoly-改成计算程序)一节 |
| 输入控制点 `vicp[cp][reg]` | 25 | 与普通的两维输入寄存器同路（`ShaderTGSI.c` 的 `INPUT` 分支）。代码里的声明不带系统值名字；按 DDI 输入签名同一寄存器的条目配对语义（`UNDEFINED` 或没有条目用 `GENERIC`） |

### 约束

- 编号输入的下标维度必须是 0（没有下标）；`vicp`/`vocp` 必须是两维（`[控制点][寄存器]`），寄存器部分是立即数（fxc 只对控制点下标出相对寻址）。
- `dcl_input vicp[N][r]` 的 N 与 `dcl_input_control_point_count` 核对，`dcl_input vocp[M][r]` 的 M 与 `dcl_output_control_point_count` 核对，不等时回错写两个数。`vocp` 是控制点阶段写出的输出控制点（HLSL 的 `OutputPatch`），输入、输出控制点数可以不同（例如 3 个输入点扩成 16 个输出点）；dxbc-spirv 同样按输出控制点数给这个数组定长 `[参考: ext-src/dxbc-spirv/dxbc/dxbc_io_map.cpp 的 ControlPointOut 一支]`。
- `vForkInstanceID`、`vJoinInstanceID` 只在补丁阶段里有值；在阶段之外读回错。
- 读没有任何分量在补丁常量映射表里的 `vpc#` 时回错（`read without dcl_input vpc#`）。
- 输出控制点读要同号的输出控制点已声明：控制点阶段声明过，或隐式直通按输出签名声明过；没有时回错（`read without a dcl_output in the control point phase`）。
- 输出控制点的读必须带控制点下标：下标是立即数或带立即数基址的相对下标。TGSI 的源上没有维度下标时 `tgsi_to_nir` 回错（`tessellation output N read without a control point index`），输出寄存器带相对下标时同样回错（`relative output register read (output N)`）。理由：没有下标时说不清读的是哪个控制点。D3D 的字节码给三种控制点下标——立即数、相对、立即数加相对（寄存器那部分必须是立即数），`Shader_tgsi_hs_src_operand` 三种都落成 TGSI 的维度下标（相对下标经 `Shader_tgsi_relative_src`）。

## D11-SM5-HULL-PASS 隐式控制点直通

### 触发条件

整个程序没有 `hs_control_point_phase`，且输出控制点数不为 0。直通在第一个分叉或合并阶段标记处发出；程序里没有补丁阶段时在翻译末尾发出。

fxc 会把纯直通外壳的控制点阶段整个优化掉：输出控制点逐个等于输入控制点、补丁常量函数又不读输入补丁时，字节码里连一条输入声明都不剩（探针 `tess_domain_so` 一组外壳就是这个形状，开发板实测这一类外壳缺直通时 hull 输出步长是 24 字节——六个细分因子、一份控制点区都没有，域读控制点因此落到补丁常量区，`tess_primid` 的逐实例字读到下一补丁的因子 4.0f）。输出控制点的集合只能从输出签名拿。

### 流程

按参考 dxbc-spirv 的 `emitHsControlPointPhasePassthrough` `[参考: ext-src/dxbc-spirv/dxbc/dxbc_io_map.cpp:292-362]` 与它的发出位置 `[参考: ext-src/dxbc-spirv/dxbc/dxbc_converter.cpp:531-541]`，只用 DDI 输入、输出签名：

1. 输出签名没有条目时什么都不发：没有要搬的条目。
2. 核输入、输出控制点数相等，不等时回错写两个数（`the implicit passthrough needs as many input control points (2) as output control points (3)`）。
3. 输入签名的每个条目声明成输入控制点：语义取条目（`SV_Position` → `POSITION`，`UNDEFINED`、`SV_ClipDistance` 与 `SV_CullDistance` 落 `GENERIC[寄存器号]`），掩码取条目。字节码已声明同号输入时只并入分量；按签名声明的寄存器，后面阶段的 `dcl_input` 只并入分量，不再核系统值名字。
4. 输出签名的每个条目声明成输出控制点（语义同上），发一条 `MOV 输出控制点.掩码, 输入控制点[调用号]`，掩码取输出条目。输入签名没有这个寄存器时按输出条目声明输入：上一级按寄存器号给出同号的输出。
5. 发一条 `BARRIER`：补丁阶段读输出控制点（`vocp`）时看得到直通的结果。

### 约束

- 直通在程序顶层、第一个补丁阶段之前发，每个调用写自己那一份，不被阶段的条件块与循环包住；补丁阶段因此可以读 `vocp`（规范 10.9.3 允许分叉、合并阶段声明 `vocp`）。
- 输入寄存器必须是按控制点读的 TGSI 输入；同一个寄存器被合并进临时寄存器时回错。
- 0 个输出控制点时不补直通（规范 22.3.19）。驱动一侧放行 `tcs_vertices_out` 为 0 见 [panfrost 的细分阶段](../../tessellation/pan-stages/README.md)。
- 普通控制点输入与输出的系统值名字来自 DDI 的签名：代码里的声明不带名字（fxc 只写 `dcl_input v[..][..]`、`dcl_output o..`）。外壳与域的创建入口把 `D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES` 经带签名的翻译入口 `Shader_tgsi_translate_tess`（mesa `ShaderTGSI.h`）传进翻译层。签名只在创建调用期间有效，着色器对象上的拷贝见[外壳与域着色器接口](../../tessellation/ddi/design.md)（`D11-TESS-DDI`）。
- 直通发不发 `MOV` 决定外壳输出缓冲里有没有控制点区：输出签名的条目都有 `MOV` 时，`poly_tcs_per_vertex_outputs` 非 0，外壳输出步长在六个因子字之外每控制点每输出加四个字。开发板实测：缺直通的那一类外壳步长 24 字节，按输出签名补齐之后回到 72 字节。
- 控制点输出与补丁常量可能落在同一个 D3D 输出下标上。控制点输出走 `Shader_xlate.outputs[]`，细分因子与补丁常量走补丁常量映射表，两者不共用槽；补丁常量签名段不参与直通。

## 整链：经 `src/poly` 改成计算程序

panfrost 的编译器只有 VS、GS、FS、CS 四个阶段，没有 TCS（`bifrost_compile.c` 对 TCS 的 `load_invocation_id` 直接断言）。因此外壳程序翻成 TGSI 之后还要经 `poly_nir_lower_tcs` 改成计算程序，再交 panfrost 的计算编译：

| 部分 | 改写之后 |
|---|---|
| 控制点输入 `vicp` | 从前一级顶点程序的输出缓冲读（poly 的顶点输出指针 `load_vs_outputs_poly` 与顶点参数指针 `load_vertex_param_buffer_poly`） |
| 控制点输出 | 写 tess 参数缓冲的逐顶点输出区。写落在写出处（`tgsi_to_nir` 按调用号存进输出变量，不再收尾统一存），补丁阶段读到的是控制点阶段已经写出的值 |
| 输出控制点读 `vocp[cp][reg]` | `tgsi_to_nir` 落成输出变量数组上的一层下标（`load_per_vertex_output`），poly 改成从 tess 参数缓冲的逐顶点输出区读，与控制点输出的写同一个槽（`tcs_out_addr`） |
| 补丁常量输出 | 写 tess 参数缓冲的补丁常量区 |
| 细分因子输出 `TESSOUTER`/`TESSINNER` | 写 tess 参数缓冲的固定槽：每补丁开头 `outer[0..3]`、`inner[0..1]`（`src/poly/geometry.h` 的 `poly_tcs_out_offs_el`） |
| 屏障 | 删掉（一个补丁落在一个子组里，不需要屏障） |
| 调用号 `gl_InvocationID` | 组内线程号；补丁号 = 工作组编号 |
| 补丁常量输入 | 从 tess 参数缓冲读回 |
| 顶点参数、几何参数、tess 参数缓冲的地址 | poly 的四个指针 intrinsic，驱动换成真实地址（`PAN_SYSVAL_POLY_VERTEX_PARAMS` / `_GEOMETRY_PARAMS` / `_TESS_PARAMS`，绘制前填） |

- 因子槽与 [细分因子的排列](#细分因子的排列) 的 NIR 列一一对应：`tess_level_outer[i]` 落在每补丁的第 `i` 个 float，`tess_level_inner[i]` 落在第 `4 + i` 个。四种划分的因子值都直接写进去（只经最大细分因子的夹取），poly 只搬位置。
- 逐顶点输出区：每补丁开头 6 个 float 是因子、接着是补丁常量（每个 vec4）、再是每个控制点的逐顶点输出（`poly_tcs_out_offs_el`）。控制点输出的写与 `vocp` 的读都落在这一片：写按调用号、读按读数时给的控制点号，两者只有控制点那一项不同。写必须在读之前落到缓冲里，因此控制点输出在写出处就存（见 [D11-SM5-T2N 的设计](../t2n/design.md)），收尾不另存；读者是补丁阶段（分叉、合并）。
- 单元测试的 `compile_tcs_panfrost` 走的就是这两步：先 `nir_lower_io`（poly 只看 intrinsic 形式的输入输出），再 `poly_nir_lower_tcs`，然后把四个指针换成常量地址并按计算程序编译。单测不需要真实地址；因子落点核的是地址里的常量偏移，与地址取值无关。
- 驱动里这几个指针都从系统值来：tess 参数缓冲是 `PAN_SYSVAL_POLY_TESS_PARAMS`（值取 `poly.tess_params`，每条绘制一个地址，由细分派发链在派发之前填）；顶点输出缓冲在 `PAN_SYSVAL_POLY_VERTEX_PARAMS` 指的 `poly_vertex_params::output_buffer` 里，前一级顶点程序的输出掩码同一条的 `outputs`；几何参数是 `PAN_SYSVAL_POLY_GEOMETRY_PARAMS`。三处都是每条绘制都脏的项（`pan_helpers.c` 的脏表按 `PAN_DIRTY_PARAMS`）。
