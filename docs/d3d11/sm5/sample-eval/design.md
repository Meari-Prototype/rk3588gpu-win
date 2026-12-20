# 采样、导数与插值的设计

本文件写导数、四点收集、插值位置、覆盖输入与深度输出的流程、约束与设计选择。

## 概述

本组三个微模块都在分派入口 `Shader_tgsi_sm5_opcode` 的 `case` 里起步。前两个在 `ShaderTGSI_sm5.c` 发出纹理与插值指令；第三个改的是 `ShaderTGSI.c` 的声明与输出路径。三处失败都只留第一条原因，整条着色器作废。

依赖的原因：

- 依赖[翻译框架](../framework/README.md)（`D11-SM5-FRAME`）：框架没有提供分派入口时，程序不会进入本组的 `case`。
- 依赖[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/sm4/README.md)（`D3D-SHD-SM4`）：本组用它的采样视图表、操作数翻译与常量缓冲槽 15 的声明。这些不可用时本组发不出纹理指令。
- 依赖[TGSI 到 NIR 的补充](../t2n/README.md)（`D11-SM5-T2N`）：三条 `INTERP_*`、带阴影目标的 `SAMPLE_C` 与缓冲 `txs` 在 `tgsi_to_nir` 一侧的落法由它维护。没有这些落法，本组的指令过不了 `tgsi_to_nir`。
- 依赖[Mali 编译器](../../../umd-common/shader-compiler/compiler/README.md)（`UMC-CC-COMP`）：语料要求 panfrost 编出非空二进制。编译链不通时无法判定语料通过。

## D11-SM5-SAMP-DERIV 导数与属性插值

### 触发条件

分派入口读到四条 `deriv_*` 或三条 `eval_*` 时进入本节。

### 指令

| D3D 指令 | 语义 | TGSI | NIR |
|---|---|---|---|
| `deriv_rtx_coarse` | 每 2x2 四元组一次的 x 向导数 | `DDX` | `nir_intrinsic_ddx` |
| `deriv_rtx_fine` | 每像素一次的 x 向导数 | `DDX_FINE` | `nir_intrinsic_ddx_fine` |
| `deriv_rty_coarse` | 每 2x2 四元组一次的 y 向导数 | `DDY` | `nir_intrinsic_ddy` |
| `deriv_rty_fine` | 每像素一次的 y 向导数 | `DDY_FINE` | `nir_intrinsic_ddy_fine` |
| `eval_centroid` | 在质心位置插值 | `INTERP_CENTROID` | `nir_intrinsic_interp_deref_at_centroid` |
| `eval_sample_index` | 在指定采样位置插值 | `INTERP_SAMPLE` | `nir_intrinsic_interp_deref_at_sample` |
| `eval_snapped` | 在像素中心加偏移处插值 | `INTERP_OFFSET` | `nir_intrinsic_interp_deref_at_offset` |

### 流程

1. `emit_deriv` 按 x 或 y、粗或细选一条 TGSI 操作码，发一条指令。目的写掩码由操作数翻译层带到 `dst`。
2. `sm5_eval_input_operand` 检查源 0 是已声明的 `INPUT` 寄存器，且已换成 `TGSI_FILE_INPUT`。下标可以是立即数，也可以带相对下标（`v[r0.x + n]`）：规范规定 `dcl_indexRange` 同样适用于 eval* 对输入的引用 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 16.5.1 节与 22.4.24、22.4.25]`。带相对下标时，基址到最后一个已声明输入之间的寄存器都要是普通输入寄存器（与 `ShaderTGSI.c` 的 `translate_input_indirect` 同一规则）。不满足就回错。
3. 三条 `eval_*` 把源 0 的寄存器本身作为第一个源发出，不做普通取数（`sm5_eval_emit`）。带相对下标时，`tgsi_to_nir` 的 `INTERP_*` 不收间接源，所以对范围里的每个输入各发一条 `INTERP_*`，再按下标 `USEQ` 加 `UCMP` 选，最后按源 0 的修饰符写目的。
4. `tgsi_to_nir` 为源 0 直接建输入变量的 deref，再发对应的 `interp_deref_at_*`，不先按声明位置取一次值。`nir_lower_io` 再把它换成 `load_barycentric_*` 与 `load_interpolated_input`。
5. 源上的 swizzle 与取负、取绝对值在得到插值结果之后应用，与 GLSL 的 `interpolateAt*` 一致。
6. `emit_eval_snapped` 的偏移只取 U、V 两个分量的低 4 位，按 4 位有符号数解释 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 22.4.25 eval_snapped，"Only the least significant 4 bits of the first two components (U, V) of pixelOffset are used"]`：立即数在翻译时按 `((v & 0xf) ^ 8) - 8` 截后折成 float 常量；来自寄存器或常量缓冲时先发 `IBFE(raw, 0, 4)`，再 `I2F`、乘 0.0625。

### 约束

- 普通取数已按声明时的插值位置取过一次值，再拿它去插值没有意义。因此源 0 必须写寄存器本身。
- 常量（flat）输入在所有采样位置是同一个值，三条指令都直接返回按声明位置取的值。
- 输入是间接寻址、不是四分量浮点变量、或着色器不是像素阶段时，`tgsi_to_nir` 回错并返回空，不中止进程。
- D3D 的 `eval_snapped` 偏移是 `int2`，单位 1/16 像素，截位之后取值 -8..7（例如 9 截成 -7，-9 截成 7）。TGSI 的偏移是 `float2`，单位像素，相对像素中心。
- 1/16 是 2 的负四次幂，-8..7 除以 16 在二进制浮点里都能精确表示；乘 0.0625 同样精确，没有舍入。
- panfrost 把 `float2` 偏移换成 8:8 定点位置：先加 0.5，再乘 256 取整。1/16 的整数倍是 16/256，正好落在网格上。
- 插值本身按输入声明的模式走：`linear` 是透视校正，`linear_noperspective` 是线性，`constant` 取常量值。

## D11-SM5-SAMP-GATH 四点收集与缓冲尺寸

### 触发条件

分派入口读到 `gather4_c`、`gather4_po`、`gather4_po_c` 或 `bufinfo` 时进入本节。

### 源顺序与落法

| D3D 指令 | D3D 源顺序 | TGSI |
|---|---|---|
| `gather4_c` | `dst, coord, t#, s#, compare` | 四源 `SAMPLE_C`，目标写阴影类型 |
| `gather4_po` | `dst, coord, offset, t#, s#` | `GATHER4`，偏移走 `TexOffsets` 的临时寄存器 |
| `gather4_po_c` | `dst, coord, offset, t#, s#, compare` | 四源 `SAMPLE_C`，目标写阴影类型，另带寄存器偏移 |

### 流程

1. `emit_gather4` 先核资源与采样器两个源的类型，再核资源号在 `SHADER_MAX_RESOURCES` 之内；目的为空时直接返回。
2. 翻译坐标、资源与采样器三个源操作数。接口成员纹理没有 `dcl_resource`，它的采样视图声明（目标与四个分量的返回类型）在这一步按指令的扩展记号登记进 `sx->resources[]`，所以取资源目标必须排在这之后。
3. 按 `sx->resources[]` 里的纹理目标核 `gather4` 是否可用，只收 2D、2D 数组、立方体与立方体数组；不支持时回错，原因行与改动前相同。
4. 比较形式用 `sm5_shadow_texture_target` 换成 `SHADOW2D`、`SHADOW2D_ARRAY`、`SHADOWCUBE` 或 `SHADOWCUBE_ARRAY` 之一，再加一个比较值源，共四个源。
5. 偏移来自操作数时先按规范只取每个偏移的低 6 位、按有符号数解释（-32..31）`[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:21197-21198，22.4.4]`：`.xy` 发 `IBFE(offset, 0, 6)` 进临时寄存器，`.zw` 置 0，`TexOffsets` 指向它；dxbc-spirv 同样先 `SBitExtract(offset, 0, 6)` `[参考: ext-src/dxbc-spirv/dxbc/dxbc_converter.cpp:2452-2457]`。偏移是立即数时直接用 `ureg_imm3i` 建一个立即数寄存器。
6. `emit_bufinfo` 把 UAV 与原始、结构化 SRV 转给可读写资源模块；有类型缓冲用 `SVIEWINFO` 取尺寸。
7. `SVIEWINFO` 的结果只取 `.x`，再广播到四个分量。`tgsi_to_nir` 把它落成 `nir_texop_txs`，`sampler_dim` 是 `GLSL_SAMPLER_DIM_BUF`。

### 约束

- `GATHER4` 在 TGSI 的元数据里只有三个源，四源的比较形式直接发会触发 `tgsi_ureg` 的源个数断言。因此借用四源的 `SAMPLE_C`。
- `tgsi_to_nir` 只在指令目标不是 `TGSI_TEXTURE_UNKNOWN` 时把 `SAMPLE_C` 当 `nir_texop_tg4`。D3D10 风格的普通 `SAMPLE_C` 把目标统一写成 `UNKNOWN`，仍走 `nir_texop_tex`。
- 读哪个通道由采样器操作数的 `.x` 决定，`tgsi_to_nir` 把它放进 `nir_tex_instr::component`。比较形式的四个分量都是比较结果，`component` 保持 0。
- 语料 `sample_gather_components` 同时做 `GatherGreen`、`GatherBlue`、`GatherAlpha` 三次收集，`component` 是 1、2、3，`component` 位掩码是 0xe。
- 采样器的比较函数来自采样器状态，翻译层不选比较运算。panfrost 把比较值放进 `SHADOW` 寄存器，支持 `tg4` 加比较。
- 资源目标的取法排在翻译源操作数之后。接口成员的纹理没有 `dcl_resource`，目标与返回类型由翻译资源操作数时按指令的扩展记号登记；先取时槽上还是 0（`TGSI_TEXTURE_BUFFER`），`gather4`、`gather4_c`、`gather4_po`、`gather4_po_c` 都会误报 "texture target 0 ... is not supported"。有 `dcl_resource` 的普通纹理两种次序结果相同。
- 比较形式对 3D、缓冲、多重采样纹理回错。
- 坐标由 `SV_Position` 算出时，结果依赖片元位置的像素中心。像素 (x, y) 的 `SV_Position.xy` 是 (x + 0.5, y + 0.5)，`xy / 尺寸` 落在纹素中心，2x2 收集的基准纹素是 (x, y)。panfrost 只原生给整数像素坐标，差的 0.5 由 `tgsi_to_nir` 补（见[TGSI 到 NIR 的补充](../t2n/design.md)的"插值、覆盖输入与属性"一节）；少补时坐标落在纹素角上，基准纹素偏到 (x - 1, y - 1)。
- 限制：当着色器在软件屏（`RK_D3D10_SW=1`，电脑上的 `-swdll`）上运行时，`gather4_c` 与 `gather4_po_c` 的结果与 WARP 不同。软件屏是 softpipe，直接用 `tgsi_exec` 执行前端发出的 TGSI，不经过 `tgsi_to_nir` `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/softpipe/sp_state_shader.c:137]`。带阴影目标的 `SAMPLE_C` 是本模块与 `tgsi_to_nir` 之间的约定，`tgsi_exec` 把它当普通的比较采样，四个分量是 (比较结果, 比较结果, 比较结果, 1) `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_exec.c:5598]` `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/softpipe/sp_tex_sample.c:2877]`。`tgsi_exec` 的 `GATHER4` 固定不做比较 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_exec.c:5614]`，也没有别的 TGSI 指令能同时收集与比较。另外 `tgsi_exec` 只取 2x2 像素组第 0 个像素的 `TexOffsets` 给整组用 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_exec.c:1956]`，偏移随像素变化时其余 3 个像素的偏移也不对。要在软件屏上对上，需要改 `tgsi_exec` 与 softpipe，不在本模块。开发板上的路径经过 `tgsi_to_nir` 与 panfrost，不受这条限制。
- `gather4_po`、`gather4_po_c` 的偏移可以是变量：fxc 把变量偏移编成 `gather4_po_indexable` 与 `gather4_po_c_indexable`。`sample` 系列的偏移仍必须是 -8..7 的整数字面量，写成变量时 fxc 报 `X4566`。
- TGSI `TexOffsets` 的结构是 `File`、`Index` 与三个 swizzle，可以指向立即数寄存器，也可以指向临时寄存器。`tgsi_to_nir` 按这些字段取源，不区分常量与寄存器。
- D3D 对有类型缓冲的 `bufinfo` 四个分量都给元素个数，因此把 `.x` 广播到四个分量。原始与结构化 SRV 也走同一个 `SVIEWINFO`，再换算成字节数或结构数。
- 有类型缓冲走采样视图的 `SVIEWINFO`，不声明缓冲图像，也不发 `RESQ`。panfrost 对 `PIPE_BUFFER` 的 `txs` 用 `u.buf.size / blocksize` 算元素个数。

## D11-SM5-SAMP-COVDP 覆盖输入与深度输出

### 触发条件

像素着色器声明覆盖输入、声明深度输出，或全局标志带 `forceEarlyDepthStencil` 时进入本节。

### 流程

1. `ps_5_0` 的 `vCoverage` 由 fxc 编成 `dcl_input vCoverage`，操作数类型是 `D3D11_SB_OPERAND_TYPE_INPUT_COVERAGE_MASK`（35），没有 `v#` 下标 `[SDK: um/d3d11TokenizedProgramFormat.hpp:948]`。
2. `dcl_ps_input` 认这个操作数类型，经 `get_sample_mask` 声明一次 `TGSI_SEMANTIC_SAMPLEMASK` 系统值，不建普通输入变量。
3. 读覆盖输入时按系统值取数，`tgsi_to_nir` 落成 `nir_intrinsic_load_sample_mask_in`，返回整数。
4. `DCL_OUTPUT` 收到三种深度输出之一时声明 `POSITION.z` 一个输出。
5. `oDepthGE` 另发 `TGSI_PROPERTY_FS_DEPTH_LAYOUT = TGSI_FS_DEPTH_LAYOUT_GREATER`，`oDepthLE` 发 `TGSI_FS_DEPTH_LAYOUT_LESS`。
6. `dcl_globalFlags` 的 `forceEarlyDepthStencil` 位（1<<13）发 `TGSI_PROPERTY_FS_EARLY_DEPTH_STENCIL`。
7. 写深度输出的指令把目的改成 `POSITION.z`，把源取 `.x`。除 `mov` 以外的操作码记一次警告，仍按表翻译。

### 约束

- 三种深度输出共用 TGSI 的 `POSITION.z`，D3D 规定三者互斥。声明第二种时回错。
- 深度输出的声明与写操作数都只允许 0 维，带下标时回错。
- `tgsi_to_nir` 把两个属性分别放进 `info.fs.depth_layout` 与 `info.fs.early_fragment_tests`，前者的取值是 `FRAG_DEPTH_LAYOUT_GREATER` 与 `FRAG_DEPTH_LAYOUT_LESS`。
- panfrost 的提前深度选择不读 `depth_layout`，按自己的着色器分析决定提前或延后；布局属性只进 NIR 信息，不改变深度写入的结果 `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_earlyzs.c:53]`。
- `pan_earlyzs.c` 在 `early_fragment_tests` 置位时强制提前更新与提前剔除，并关掉延后的更新与剔除 `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_earlyzs.c:103]`。因此 `discard` 之前的深度写入按 D3D 的语义先生效。
- 覆盖输入在 panfrost 上走 `load_sample_mask_in` 分支，与 GL 的 `gl_SampleMaskIn` 同一条路。
- 提前深度标志只有 5.0 及以上有。翻译层按程序版本只对 5.0 生效，4.x 的翻译结果不变。
- 单采样目标上覆盖掩码是全 1 或 0；多重采样目标上按采样覆盖给出每一位。读覆盖不改变着色频率。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 比较形式的 gather 借用四源 `SAMPLE_C` | 当直接发四源 `GATHER4` 时，TGSI 的元数据只登记三个源，`tgsi_ureg` 在断言处终止进程。因此改发 `SAMPLE_C` 并把指令目标写成阴影类型，`tgsi_to_nir` 据此发 `nir_texop_tg4` 并带上比较值。代价：软件屏的 `tgsi_exec` 不认这个约定，比较形式的 gather 在软件屏上与 WARP 不同（见"约束"的限制一条）。 | 给 `GATHER4` 增加第四个源的元数据 | `emit_gather4`、`ttn_sample`（`tgsi_to_nir.c`） |
| 有类型缓冲的 `bufinfo` 走 `SVIEWINFO` | 当为取缓冲元素个数而声明缓冲图像时，多一个图像槽，还要走 `RESQ`。因此用采样视图的尺寸，panfrost 对缓冲的 `txs` 已有专门分支。 | 声明缓冲图像后发 `RESQ` | `emit_bufinfo` |
| `eval_snapped` 的立即数偏移在翻译时折成 float 常量 | 当把立即数留到运行期换算时，每条指令多两条 `I2F` 与 `MUL`。因此在翻译时算 `x / 16`，该除法在二进制浮点里精确。 | 立即数也走 `I2F` 与乘法 | `emit_eval_snapped` |
| 三种深度输出共用 `POSITION.z` | 当为 `oDepthGE`、`oDepthLE` 另建输出时，TGSI 没有第二个深度语义可用，后端也不认。因此三者共用一个输出，靠深度布局属性区分。 | 另建两个深度语义 | `is_depth_output_type`、`DCL_OUTPUT` 的深度分支 |
| 覆盖输入声明成系统值 | 当把 `vCoverage` 当普通输入变量声明时，它要占一个 `v#` 下标，而字节码里没有下标。因此声明一次 `SAMPLEMASK` 系统值，读取时按系统值取。 | 按 `v#` 声明普通输入 | `get_sample_mask`、`dcl_ps_input` |
| 提前深度标志只对 5.0 生效 | 当 4.x 的字节码带这一位时，它是非法输入。按版本放行后，4.x 的翻译结果不变，5.0 的 `[earlydepthstencil]` 才能生效。 | 不判版本，一律发属性 | `DCL_GLOBAL_FLAGS` 分支 `[SDK: um/d3d11TokenizedProgramFormat.hpp:1182]` |
