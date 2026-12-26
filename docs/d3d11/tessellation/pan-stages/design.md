# panfrost 的外壳与域阶段的设计

本文件写 Mali 一侧怎样打开外壳（TCS，hull）与域（TES，domain）两个阶段：能力位为什么只在 v10 且 `RK_GS` 不为 0 时报、七个 pipe 钩子各收什么、编译为什么推迟到绘制，以及建状态时留下的对象怎样交给编译与派发两部分。入口的取值、日志行与逐项对照 asahi 的表见[参考](reference.md)。

## 概述

Mali 没有细分单元，也没有 TCS / TES 这两个着色器阶段：本项目的 panfrost 编译器只有顶点、片元、几何（经改写）与计算。两个阶段因此与几何着色器采用同一条路径——由 `src/poly` 把 NIR 改写：外壳改成计算程序，域改成一个读参数缓冲的顶点程序（IDVS）。改写与编译都在绘制时按各自的键做，本模块把屏的口子开起来、把状态对象建起来，并编译两个阶段的硬件变体（外壳的计算变体见 `D11-TESS-PAN-CS` 一节，域的硬件变体见 `D11-TESS-PAN-DS` 一节）；域的软件变体与派发链不在本节。

| 环节 | 做什么 | 代码 |
|---|---|---|
| 判定 | 开关（v10 且 `RK_GS` 不为 0）、每补丁控制点数与声明取值的边界 | `pan_tess_caps.h`（纯逻辑，单测与驱动共用） |
| 屏 | 两个阶段的着色器能力与细分相关的屏能力 | `pan_screen.c` 的 `panfrost_init_shader_caps`、`panfrost_init_screen_caps` |
| 上下文 | 七个钩子：两个建、两个绑、两个删与 `set_patch_vertices` | `pan_tess.c` |
| 状态对象 | 声明与编译产物：外壳的计算变体（`D11-TESS-PAN-CS` 已接）、域的硬件变体（`D11-TESS-PAN-DS` 已接）、域的软件变体（`D11-TESS-PAN-SW` 已接）与给外壳供控制点的软件顶点变体的键 | `pan_tess.h` 的 `panfrost_tess_programs`，挂在 `panfrost_uncompiled_shader::tess` 上 |
| 外壳计算程序 | `nir_lower_io` → `poly_nir_lower_tcs` → 计算程序 → `panfrost_compile_one_variant` 一套，按（外壳，输入控制点数）缓存 | `pan_tess.h` 的 `panfrost_tcs_compile_nir`（NIR 一侧，单测离线调用）、`pan_tess.c` 的 `panfrost_tcs_compile`（带缓存的入口） |
| 域硬件变体 | `nir_lower_io` →（像素着色器读图元编号时补一条补丁号输出）→ `poly_nir_lower_tes(nir, true)` → 点大小写挪槽 → 按顶点程序（IDVS）编，编译时删去像素着色器不读的寄存器另写份，按（编译键，点模式，读图元编号）缓存 | `pan_tess.h` 的 `panfrost_tes_compile_nir`、`panfrost_nir_strip_register_mirrors`（NIR 一侧，单测离线调用）；补丁号输出与点大小挪槽是 `src/panfrost/compiler/pan_nir_poly.h` 的 `pan_nir_add_primitive_id_output`、`pan_nir_move_point_size_after_outputs`、`pan_tess.c` 的 `panfrost_tes_compile`（带缓存的入口） |
| 域软件变体 | `nir_lower_io` → `poly_nir_lower_tes(nir, false)` → `poly_nir_lower_vs_before_gs` → 越界线程判断 → 按非 IDVS 的顶点程序编，按域缓存 | `pan_tess.h` 的 `panfrost_tes_sw_compile_nir`（NIR 一侧，单测离线调用）、`pan_tess.c` 的 `panfrost_tes_compile_sw`（带缓存的入口） |
| 内部指令 | poly 改写后剩下的 `*_poly` 指令的驱动侧落法与细分参数指针系统值 | `pan_nir_lower_sysvals.c` 的 `panfrost_nir_lower_poly_intrinsics`（与几何着色器各段共用的入口） |

## D11-TESS-PAN-CAPS 两个阶段的能力位

### 触发条件

建屏时填能力位（`panfrost_init_shader_caps` 与 `panfrost_init_screen_caps`）。这两个阶段之前落到 `panfrost_init_shader_caps` 的 `default` 分支被跳过，着色器能力全 0；屏能力里没有细分相关的三项。

### 流程

1. 定开关：架构号到 `PAN_TESS_ARCH_MIN`（10）且 `RK_GS` 的字符串不等于 `"0"`。判定在 `pan_tess_enabled`，屏的填法与上下文的挂钩子都调它。
2. 着色器能力：在既有循环里为 `MESA_SHADER_TESS_CTRL` 与 `MESA_SHADER_TESS_EVAL` 开一个分支——开关关就 `continue`（保持全 0），开就照本驱动其它阶段的同一套填法填。`max_instructions` 非 0 就是前端认定的"屏有这一阶段"（`Shader.cpp` 的阶段能力判定）。
3. 屏能力：开关开时补三项（`max_shader_patch_varyings`、`glsl_tess_levels_as_inputs`、`supported_prim_modes` 与 `_with_restart` 里的 `MESA_PRIM_PATCHES`）。
4. 副作用一项按阶段分，四项与顶点、几何阶段同一口径：外壳改写成计算程序，与计算同等待遇（64 个图像槽、32 个着色器缓冲槽）；域改写成 IDVS 的顶点程序，写内存时会重复写，因此写内存的域由绘制选路改走细分链之后的几何链——域的软件变体作几何链第一步，一个索引一次调用，写每个域点一次（见[细分接几何着色器](../tess-gs-so/design.md)的"写内存的域"与 `pan_sidefx.h`）。几何着色器模拟关着时四个阶段都报 0：没有几何链可走。细分接几何着色器时细分链只执行一遍（前缀和写的输出绘制参数由几何链的 setup 内核在 GPU 上接着读），外壳与域的写各执行一次。

### 约束

- 非 v10 不报：这两个阶段的执行要靠计算派发链（`pan_csf.c` 的 `csf_launch_gs_compute` 一支）与 IDVS 的绘制（`csf_launch_gs_rast` 的 `draw_params` 一支），都在 v10 的 CSF 路径上；更早的架构在本项目的 Windows 构建里根本不编（`meson.build` 的 `panfrost_versions`），报出去只有一条不能执行的路。
- `RK_GS=0` 不报，也不另设一个细分开关：两个阶段与几何着色器的模拟共用软件顶点着色器（`pan_gs.c` 的 `panfrost_gs_compile_vs_sw`，给外壳供控制点的那一遍与细分的顶点软件变体是同一份）与计算派发链（同一批段与段间等待）。关掉几何着色器就是关掉这条链，细分单独打开只能得到"能建着色器、画不出来"的状态，探针与开发板上都没法解释。
- 建状态钩子与能力位必须同一开关：前端把"钩子为空"和"该阶段 `max_instructions` 为 0"两种情况都判成屏没有这个阶段，两者不一致时报出的原因就指不到真正缺的那一半。
- 报 `MESA_PRIM_PATCHES` 只随开关，不随前端的功能等级：10_1 下运行时不调外壳与域的入口，也就不会有补丁拓扑的绘制。这一位对 OpenGL 一侧的可见性在本项目的 Windows 构建里没有消费者（构建里 panfrost 不挂 GL 上下文）；日后要在本驱动开 GL 的细分时，连同 `set_tess_state` 与 GLSL 的因子写路一起重新核这一位。
- 补丁拓扑不进现有绘制路径：`panfrost_draw_vbo` 入口把它整类分流给 `panfrost_tess_draw_vbo`（`pan_cmdstream_tess.c`），不进 `csf_emit_draw_state` 经 `pan_draw_mode` 取硬件图元模式的那一支——`pan_cmdstream.h` 只列了点、线、三角形几族（`pan_jm.c` 的 JM 一支同），`MESA_PRIM_PATCHES` 落到 `UNREACHABLE`（调试版断言、发行版未定义行为）。分流之后不接的形态（细分开关没开、间接绘制、绑着流输出目标而几何槽里没有带流输出声明的着色器、缺哪只着色器）由 `pan_tess_draw_skip` 整次不画并限次写原因，逐条见[补丁派发链](../dispatch-chain/reference.md)的拒绝与日志表；其余绘制的发射逐项不变。开关关时前端在建外壳处已拒绝，补丁绘制到不了这里，判定不用看开关。
- 报告两个阶段之后，u_blitter 的内部绘制要求调用方保存外壳与域着色器。u_blitter 按 `shader_caps[MESA_SHADER_TESS_CTRL].max_instructions` 非 0 判定屏幕有这两个阶段（`util_blitter_create`）。当屏幕有这两个阶段时，每次清除、拷贝与缩放在绘制矩形之前解绑外壳与域，绘制之后按调用方保存的值恢复；没有保存时断言失败（`blitter_check_saved_vertex_states`）。能力位不随功能等级变化，功能等级 10_1 的进程（包括 dwm）同样受这一条约束。因此，`pan_blit.c` 的 `panfrost_blitter_save` 每次一并保存顶点、外壳、域与几何四个阶段（`pan_blit_save.h` 的 `pan_blitter_save_shader_stages`），恢复的是内部绘制之前的绑定。panfrost 调用 `util_blitter_*` 绘制的四处都经过它：`panfrost_clear` 的四边形清除、`panfrost_clear_depth_stencil`、`panfrost_clear_render_target` 与 `panfrost_blit_no_afbc_legalization`。四个阶段总是全部保存，不按屏幕能力分支：屏幕不报告某个阶段时，u_blitter 不读取也不恢复对应的保存值。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两个阶段照本驱动其它阶段同一套填法，不另写一份表 | 改写后的外壳是计算程序、域是顶点程序，寄存器与指令上限与本驱动已有的两类程序同源；单独一份表要长期维护两份 | 抄 asahi 的每一项数值：两边同一个字段有四处不同值（`cont_supported`、`fp16_const_buffers`、`max_texture_samplers`、域的 `max_shader_buffers`），抄过来等于把 asahi 的驱动约束搬进本驱动 | 逐项对照与差异见[参考](reference.md)的"着色器能力位" |
| 外壳与域都报可写的缓冲与图像，与顶点、几何阶段同值 | 两阶段只有在能写时才需要这些槽：外壳写成计算程序、域写成软件变体后，写都只执行一遍；不报等于把功能等级 11_1 要求的阶段资源留空 | 域继续报 0：功能等级 11_1 要求各阶段有可读写资源，而域已有执行路径 | `pan_screen.c` 的 `panfrost_init_shader_caps`；`pan_sidefx.h` 的域选路 |
| 细分相关的屏能力随开关一起报，开关关时三项回到改动前的值 | 与几何着色器的 `max_geometry_output_vertices` 一组同一做法：开关关时屏的能力与改动前逐位相同 | 常开：`supported_prim_modes` 里的 `MESA_PRIM_PATCHES` 会让屏外的消费者（GL 状态跟踪器）以为补丁可用 | `pan_screen.c` 的 `screen->gs_enabled` 一支 |

## D11-TESS-PAN-STATE 状态对象与七个钩子

### 触发条件

前端在 `CreateHullShader` / `CreateDomainShader` 里调 `create_tcs_state` / `create_tes_state`（`Shader.cpp`），绑定时调 `bind_tcs_state` / `bind_tes_state`（`HsSetShader` / `DsSetShader`），销毁时按着色器对象上记的阶段调 `delete_tcs_state` / `delete_tes_state`；`IaSetTopology` 每次设拓扑都调 `set_patch_vertices`（非补丁拓扑传 0）。

### 流程

1. 建状态：TGSI 先过 `tgsi_to_nir`；核四件事——阶段与本钩子相符、声明的域取值在 `PAN_TESS_MAX_PRIMITIVE_MODE` 之内、声明的划分取值在 `PAN_TESS_MAX_SPACING` 之内、外壳的输出控制点数在 0～32 之内（0 是 D3D11 允许的"外壳不输出控制点"：功能规范第 22.3.19 节 `dcl_output_control_point_count {0..32}`）。过了就分配 `panfrost_uncompiled_shader`（`panfrost_alloc_shader`，同时算 NIR 的摘要给磁盘缓存）、把 NIR 挂到它下面、再挂一个 `panfrost_tess_programs`，把四个声明值与输出控制点数记进去。返回状态对象。
2. 绑状态：记 `ctx->uncompiled[阶段]`，`ctx->prog[阶段]` 置空，置该阶段的 `PAN_DIRTY_STAGE_SHADER`。
3. 删状态：还绑着就先当解绑（连 `prog[]` 一起清，它指进 CSO 里的变体数组），再释放 `panfrost_tess_programs` 里的编译产物，最后走共用的 `panfrost_delete_shader_state`。
4. `set_patch_vertices`：1～32 存进 `ctx->patch_vertices`；0 是"非补丁拓扑"，也存；33 以上写原因并存 0。

### 约束

- 建状态不编译。本阶段的编译产物要按绘制时的键才定得下来：外壳的键含输入控制点数（同一份外壳代码在每个补丁控制点数不同的拓扑下各编一个变体，键与存放见 `D11-TESS-PAN-CS` 的"缓存"），域的硬件变体含点模式（点模式下 poly 多补一条点大小写，键与存放见 `D11-TESS-PAN-DS` 的"缓存"）；输出拓扑与绕向只决定绘制图元与绕向，不进编译的键。与几何着色器"建状态时不收编译产物"同一理由。因此 `ctx->prog[阶段]` 恒为空，凡是按 `prog[]` 走的逻辑（栈大小、资源表阶段选择）都不会误把这两个阶段当成已经编好。
- 声明在建状态时读一次，不在绘制时再从 NIR 读：两个阶段往下编成计算程序或 IDVS 顶点程序那一步会把 `info.stage` 换掉并连带清掉 `info.tess`（外壳是 `panfrost_nir_lower_poly_to_compute` 的 `memset(&info.cs)`，域是 `poly_nir_lower_tes(nir, true)` 的 `memset(&info.vs)`，见[域着色器](../../sm5/domain/design.md)的"整链"一节），那些步之后的 NIR 里这些值就没了。`poly_nir_lower_tcs` 本身只换 poly 的内部指令，不动 stage 也不清 `info.tess`——外壳的输出掩码与 `tcs_vertices_out` 在它之后还要读（次序见 `D11-TESS-PAN-CS` 的编译步骤）。asahi 也在建状态时把同一组值抄进 `agx_uncompiled_shader::tess`。
- 输出控制点数超过 32 时不回落到 32：它决定外壳计算程序的工作组宽度与输出缓冲的步长（`poly_tcs_output_stride`），夹值会让工作组按错误的大小运行，画错比建不成难查。
- 越界的每补丁控制点数存 0，不夹到 32：后面的派发按它算每实例补丁数与外壳网格，夹值等于按另一套大小分配缓冲。存 0 时派发计划回 `PAN_TESS_PLAN_INPUT_CP_COUNT`（"0 是非补丁拓扑的记号，但一次补丁绘制没有可用的控制点数"），整笔不画并把原因与取值写进日志，见[补丁派发链](../dispatch-chain/reference.md)的拒绝与日志表。
- 建状态失败回 `NULL`，真实原因进日志。前端把建着色器入口的失败统一报成 `E_OUTOFMEMORY`：`CreateHullShader` 与 `CreateDomainShader` 只能返回这一个码，取值与写原因的做法见[外壳与域着色器的接口](../ddi/design.md)的"建与删"一节。
- 直接给 NIR（`PIPE_SHADER_IR_NIR`）时不释放它：所有权在前端。只有本函数用 `tgsi_to_nir` 造出来的那份由本函数释放。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两个阶段共用 `panfrost_create_tess_state`，阶段作参数 | 建状态的动作（翻译、核声明、挂对象）两个阶段完全一样，只有期望的阶段与外壳的一条声明检查不同 | 照 asahi 那样四个入口都指到同一个 `agx_create_shader_state`：asahi 的状态对象自己带变体表，本驱动的状态对象是 `panfrost_uncompiled_shader`，两个阶段的产物形态不同（一个计算、一个顶点），要分开记 | asahi 的 `agx_create_shader_state` 与 `agx_state.c` 的 `agx_uncompiled_shader::tess` |
| 产物指针放在 `panfrost_uncompiled_shader::tess`，与 GS 的 `::gs` 同一位置 | 变体的释放、磁盘缓存与 BO 引用都按 CSO 走；与几何着色器同一形状，编译与派发接产物时不必再引一条生命周期 | 让外壳与域各自维护一张全局键表：CSO 销毁后表项要单独回收，多一份生命周期 | `pan_context.h` 的 `panfrost_uncompiled_shader::gs` |
| `set_patch_vertices` 只记值，不换算 | 与 asahi 的 `agx_set_patch_vertices` 同做法；换算（每实例补丁数、外壳网格）要连着实例数与索引一起算，那是派发计划的一部分 | 在这里算补丁数：无法取得绘制参数，且非补丁拓扑也每次设拓扑都调进来 | asahi 的 `agx_set_patch_vertices` |

## D11-TESS-PAN-POLY poly 的参数指针与内部指令

### 触发条件

两个阶段的程序经 `src/poly` 改写（外壳 `poly_nir_lower_tcs`、域 `poly_nir_lower_tes`）后，NIR 里还留着 poly 的内部指令：细分参数缓冲的指针，以及与几何着色器共用的一批落法（只读汇点、provoking last、光栅化流、ro_to_rw）。这些指令 bifrost 不认（`panfrost_gs_unsupported_intrinsic` 按剩下的 `*_poly` 指令判建失败），编译前要由驱动落掉。几何着色器的各段从接上几何着色器编译起就在做同一件事（`pan_gs.c` 的 `panfrost_gs_lower_poly_intrinsics`，只对 GS 各段调）；外壳与域的共用入口与细分参数指针系统值也由这一节描述。

### 流程

1. 参数指针系统值：`load_tess_param_buffer_poly` 在 `pan_nir_lower_sysvals.c` 的 `sysval_for_intrinsic` 落成 `PAN_SYSVAL_POLY_TESS_PARAMS`（`pan_context.h`，紧挨 vertex、geometry 两个），值取 `panfrost_context::poly.tess_params`。上传在 `pan_cmdstream.c` 的 `panfrost_upload_sysvals`：`PAN_SYSVAL_POLY_TESS_PARAMS` 有自己的一条 case，读 `batch->ctx->poly.tess_params`；这一项标成每笔绘制都脏（`pan_helpers.c` 的脏表按 `PAN_DIRTY_PARAMS`），地址由细分派发链的准备一步在派发读它的各段之前填，带上这条 sysval 的程序读到的是这一笔的地址。
2. 共用的驱动侧降低：`panfrost_nir_lower_poly_intrinsics`（定义在 `pan_nir_lower_sysvals.c`，声明在 `pan_context.h`）。五步与原来的函数逐条相同：`poly_nir_lower_sysvals`（顶点输出掩码与索引大小落成对顶点参数缓冲的读）、`nir_inline_sysval` 两条（只读汇点 = `PAN_SHADER_OOB_ADDRESS`、provoking last = 0）、`lower_rasterization_stream_poly`（读顶点参数缓冲的保留字）、`lower_ro_to_rw`（原样返回）。几何着色器的五个调用点（主 GS、count、pre-GS、rast、软件顶点）改调同一入口，其余不动。
3. 五个改写直调、不经 `NIR_PASS`：进度没人看（原函数把进度丢掉），而 `NIR_PASS` 的展开总带一个只写不读的进度变量（宏在进度分支自带 `UNUSED bool _`，第一个实参写成 `_` 时赋值就落在它上头），本档 clang 对它照样报 `set but not used`。直调在行为上等价：`NIR_PASS` 的其余展开（按名字跳过、打印、改写后校验）都是调试设施，两个阶段的单测在每层改写后自己调 `nir_validate_shader`；`NIR_PASS_V` 在本树的 `nir.h` 里没有。

### `*_poly` 内部指令的全集与落点

`src/compiler/nir/nir_intrinsics.py` 里 poly 的内部指令共 11 条。两个阶段改写后各剩哪几条、驱动侧落成什么（全集逐条核的单测见[测试](testing.md)的 `pan_tess_poly`）：

| 指令 | 发在哪儿 | 外壳改写后 | 域改写后（硬件变体） | 驱动侧落成什么 |
|---|---|---|---|---|
| `load_tess_param_buffer_poly` | 外壳与域的改写都留 | 有 | 有 | sysval `PAN_SYSVAL_POLY_TESS_PARAMS` |
| `load_vertex_param_buffer_poly` | 外壳改写留（控制点输入与输出地址） | 有 | 没有 | sysval `PAN_SYSVAL_POLY_VERTEX_PARAMS` |
| `load_vs_outputs_poly` | 外壳改写留（读控制点要的输出掩码） | 有 | 没有 | poly 侧 `poly_nir_lower_sysvals` 落成对顶点参数缓冲的读 |
| `load_geometry_param_buffer_poly`、`load_stat_query_address_poly`、`load_ro_sink_address_poly`、`ro_to_rw_poly` | 只在 poly 拆出的几何着色器各段里发 | 没有 | 没有 | 前两条落 sysval，后两条由共用的降低内联/原样返回 |
| `load_input_topology_poly`、`select_vertex_poly`、`emit_primitive_poly`、`load_index_size_poly` | 同上 | 没有 | 没有 | 归几何着色器路径既有的落法，不经本节 |

### 约束

- 几何着色器路径的行为不变：抽出的函数与原来的逐条相同，`pan_gs.c` 只改调用的名字。五段程序（主 GS、count、pre-GS、rast、软件顶点）的编译产物与改动前相同由两道自测守着：着色器单测档的两个程序、dwm 的 59 个 `bin_hash` 基线。
- 外壳与域的编译入口（`D11-TESS-PAN-CS`、`D11-TESS-PAN-DS`）在各自的改写之后调共用入口（编译推迟到绘制，建状态不编译）；本节只把降低与系统值接好，用单测把两个阶段改写后每层的落法定下来。
- `poly.tess_params` 只有地址一项是每笔绘制不同的：上传 case 在本节接，地址由派发链在派发之前填，分工见下面"编译与派发的落点"一表。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 抽共用入口，两边调 | 外壳与域改写后剩下的指令与几何着色器各段同一批，落法逐条相同；复制一份要长期同步两处 | 给两个阶段另写一份降低：落法一改（例如光栅化流换取法）就要改两处 | `pan_gs.c` 的 `panfrost_gs_lower_poly_intrinsics` 与它的五个调用点 |
| 参数指针落成 sysval，与 vertex、geometry 同一取法 | 上传路径、sysval UBO 布局与绘制接线单的填法是现成的一套，新阶段只是多一个槽 | 像 `ShaderTestHarness.c` 那样把地址换成常量：那是单测的替身，驱动里没有真实地址可换 | `pan_cmdstream.c` 的 `panfrost_upload_sysvals` 既有两个 POLY 参数 case |
| 直调五个改写，不用 `NIR_PASS(_, …)` | 进度确实是死的；`NIR_PASS` 的壳在本档 clang 上每处调用多一条 `set but not used` 噪声 | 留着 `NIR_PASS(_, …)` 报噪声：外壳与域是本节新接的调用点，噪声不该从新行里出 | `nir.h` 的 `NIR_PASS` 宏（进度分支自带 `UNUSED bool _`） |

## D11-TESS-PAN-CS 外壳编成计算程序

### 触发条件

编译入口 `panfrost_tcs_compile`（pan_tess.c）按（外壳，输入控制点数）返回外壳的计算变体，没有就现编。绘制接线在派发外壳前调它：外壳每补丁一个工作组，每补丁控制点数取上下文的 `patch_vertices`。编译入口以函数形式就位：NIR 一侧（`pan_tess.h` 的 `panfrost_tcs_compile_nir`）由单测离线调用；带缓存的入口要 pipe 上下文，本机没有能执行细分的设备，接上派发之前不进绘制路径。

### 流程

NIR 一侧（`panfrost_tcs_compile_nir`，pan_tess.h 的静态函数；次序与 d3d10umd 着色器单测的整链 `tess_lower_tcs` 一致，那一段单测改不了驱动函数、靠同一份静态函数对齐）：

1. `nir_lower_io`：poly 只认 intrinsic 形式的输入输出。
2. `poly_nir_lower_tcs`：外壳改成计算程序（直调，不经 `NIR_PASS`，口径同 `D11-TESS-PAN-POLY`）。
3. 布局：`poly_tcs_per_vertex_outputs` 与 `poly_tcs_output_stride` 读 info 的输出掩码——poly 改写后这些字段还在，清 info 之前取；值记进 `panfrost_tess_programs` 的 `per_vertex_outputs` / `output_stride`（与变体个数无关，编一次就是这组值），补丁派发计划分配 tess 参数缓冲时用。补丁常量槽数在 poly 改写之前取（`util_last_bit(patch_outputs_written)`，与 Vulkan 侧 `panvk_tess_info_fill` 同一时机与取法），记进 `patch_constants`，填 `poly_tess_params::tcs_patch_constants`。
4. `panfrost_nir_lower_poly_to_compute`（pan_gs.h，原 pan_gs.c 的 static `panfrost_gs_to_compute`，几何着色器主 GS 与 count 调的同一份）：stage 换 COMPUTE、清 info.tess（与 info.cs 同联合体）。工作组宽度 = 外壳声明的输出控制点数（`nir->info.tess.tcs_vertices_out`；输出 0 个控制点时取 1，这一个线程写细分因子与补丁常量）：poly 把调用号落在组内线程号上（`lower_tcs_impl` 的 `load_invocation_id` 一支）、补丁号落在工作组编号上，一个补丁一个工作组，宽度不是输出控制点数时调用号就错位；d3d10umd 着色器单测的 `compile_tcs_panfrost` 断言 `workgroup[0]` 等于声明的输出控制点数，同一依据。
5. `panfrost_nir_lower_poly_intrinsics`：poly 内部指令的驱动侧降低（共用的入口，先于 `panfrost_nir_lower_sysvals`——后者在 `panfrost_shader_compile` 里）。

bifrost 一侧走 `panfrost_compile_one_variant`（pan_gs.c，声明在 pan_gs.h；几何链各段与域的两种变体共用）：`panfrost_shader_get` 对计算程序自己补 preprocess、纹理早期降低、postprocess 与 sysval 降低，编出缺省 key 的一个变体，NIR 用完即丢。

#### 直通外壳的控制点输出

`per_vertex_outputs` 为 0 的外壳没有控制点区：步长只剩六个因子字，域的控制点读数（`poly_tes_in_address`）落到补丁常量区或下一补丁的因子上。这一形状来自 fxc——纯直通外壳（输出控制点逐个等于输入控制点、补丁常量函数又不读输入补丁）的控制点阶段被整个优化掉，字节码连一条输入声明都不剩，驱动补的隐式直通没有可搬的对象。开发板实测：这一类外壳步长 24 字节（探针 tess_domain_so 一组外壳），`tess_primid` 的逐实例字读到下一补丁的因子 4.0f，`tess_idx` 的控制点和字读到别的区。

修法在前端补直通：`ShaderTGSI_hs.c` 的隐式直通只按 DDI 输入、输出签名声明并搬（输出签名正是域要读的控制点集合），搬数恢复之后 `per_vertex_outputs` 与步长回到按声明的形状（开发板实测缺控制点区的 24 字节对应外壳回到 72 字节）。语义的完整写法在外壳着色器的翻译文档（`docs/d3d11/sm5/hull/design.md` 的 `D11-SM5-HULL-PASS`）。

### 因子槽落点对照（hull 的"整链"一节）

`poly_nir_lower_tcs` 的实际输出（poly_nir_lower_tess.c 的 `lower_tcs_impl`，槽算式是 poly/geometry.h 的 `poly_tcs_out_offs_el`）与[外壳着色器](../../sm5/hull/design.md)的"整链：经 src/poly 改成计算程序"一节逐项一致，没有要改 `src/poly` 的情形：

| hull/design.md 的整链表 | poly 实际落点 |
|---|---|
| 控制点输入从前一级顶点程序的输出缓冲读 | `tcs_load_input`：基址 = 展开调用号 × 运行时的 `input_patch_size`（tess 参数缓冲），经 `poly_load_per_vertex_input` 读；留 `load_vs_outputs_poly` 与顶点参数指针 |
| 控制点输出写 tess 参数缓冲的逐顶点输出区 | `store_per_vertex_output`：第 `6 + 4×补丁常量槽数 + 4×控制点×逐顶点槽数 + 槽内序` 个 float 起 |
| 输出控制点读 `vocp` 与控制点输出的写同一片 | `load_per_vertex_output` 也经 `tcs_out_addr`：控制点那一项取源维度里的控制点号，其余算式与写相同，因此读的槽 = 写的槽 + 控制点号 × 4 × 逐顶点输出槽数（`poly_tcs_out_offs_el` 里的 `4 * vtx_id * util_bitcount64(vtx_out_mask)`，单位是 float） |
| 补丁常量输出写补丁常量区 | 第 `6 + 4×槽位` 个 float 起 |
| 细分因子写每补丁开头的 outer[0..3]、inner[0..1] | `TESS_LEVEL_OUTER` → 第 0 个 float 起、`TESS_LEVEL_INNER` → 第 4 个起，分量号即偏移：`tess_level_outer[i]` = 第 i 个 float、`tess_level_inner[i]` = 第 4+i 个 |
| 屏障删掉 | `nir_intrinsic_barrier` 整条替换删除 |
| 调用号 = 组内线程号、补丁号 = 工作组编号 | `load_invocation_id` → `load_local_invocation_id.x`（输出控制点 1 时常数 0）、`load_primitive_id` → `load_workgroup_id.x` |
| 补丁常量输入从 tess 参数缓冲读回 | `load_output`（tgsi_to_nir 把补丁常量输入指到同一输出）→ `tcs_out_addr` + `load_global` |
| 四个指针换成真实地址 | tess 与 vertex 参数指针降成 sysval（`D11-TESS-PAN-POLY`）；`load_vs_outputs_poly` 落成对顶点参数缓冲的读；几何参数指针不出现在外壳里 |

单测 `pan_tess_compile`（[测试](testing.md)）按 1、4、32 个输出控制点逐槽核（因子 0～5、补丁常量 6、逐顶点在 `6 + 4×补丁常量数` 起），因子槽的整链编译（含 fork/merge 语料、三种域 × 四种划分）由 `compile_tcs_panfrost` 一系守着。

### 缓存

变体按（外壳，输入控制点数）缓存，落在状态对象上：`panfrost_tess_programs` 挂在哪份外壳 CSO 上是键的前一半，每补丁控制点数（1～32）是后一半、直接作 `cs[]` 的下标；命中复用、未命中现编。编译产物本身不烘每补丁控制点数——poly 把控制点输入的取数落在运行时读 tess 参数缓冲的 `input_patch_size`，工作组宽度来自声明的输出控制点数；键保留输入控制点数是让编译与派发两侧的键同形（派发侧按同一对值取网格与缓冲大小）。

### 约束

- 输入控制点数 1～32 之外回 `NULL` 并写原因：0 是"非补丁拓扑"（pipe 每次设拓扑都调 `set_patch_vertices`），没有可派发的外壳；33 以上的取值先被 `set_patch_vertices` 判成 0 存下，正常路径到不了编译入口。
- 变体表不持锁：绘制与建状态在同一线程（本项目前端一个设备一个上下文），与 `panfrost_compile_one_variant` 建 GS 各程序时同一口径。
- 布局与输入控制点数无关：`per_vertex_outputs` / `output_stride` 只按改写后 NIR 的输出掩码算，编几个变体都是同一组值，每次编译覆盖写。
- 二进制为空不是编译失败：外壳一个输出都没有时编出来是空的，与 VS 软件变体同一口径（`bin.gpu == 0`，派发侧不派发），编译行照记。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| NIR 一侧放 pan_tess.h 的静态函数 | 纯 NIR 进 NIR 出，单测与驱动用同一份（pan_tess_caps.h 的先例）；pan_tess.c 拖着 pipe 钩子与上下文，单测编不动整个文件 | 函数放 pan_tess.c、单测只测各步：直调的次序本身是本张的口径，测散了测不出"同一次序" | pan_tess_poly_test.c 按驱动同序逐层走的先例 |
| `panfrost_nir_lower_poly_to_compute` 从 pan_gs.c 抽进 pan_gs.h | 几何着色器主 GS / count 与外壳共用同一段（stage 换 COMPUTE、清 info、设工作组），函数体逐行不变；放头文件让驱动、单测与离线着色器档用同一份 | 外壳自己写一份：清 info 的字段一变（info 是联合体）就要改两处 | pan_gs.c 的 static `panfrost_gs_to_compute`；panvk 的 `panvk_nir_lower_poly_to_compute` 是同一段函数体（panvk_nir_lower_poly.c） |
| 只编一个变体的 CSO 一处实现（`panfrost_compile_one_variant`，带键参数） | 外壳计算变体、域的两种变体与几何链各段的 bifrost 一侧都是这套（alloc_shader + 按键编一个变体 + NIR 用完即丢），各写一份要长期同步 | 外壳照 panfrost_create_compute_state 另走一遍：那是 pipe 的 create_compute_state 钩子，收 pipe_shader_state；外壳手里是改写过的 NIR | pan_gs.c 该函数的原注释与函数体 |
| 变体表用输入控制点数直接作下标（`cs[33]`） | 输入控制点数 1～32 是 D3D 的封闭集合，定长数组无分配、释放随 CSO 一次走完 | 键值对动态数组或哈希表：多一份增长与查找代码，换来一个上界已知的稀疏表 | `PAN_TESS_MAX_PATCH_VERTICES`（pan_tess_caps.h） |

## D11-TESS-PAN-DS 域编成 IDVS 顶点程序

### 触发条件

编译入口 `panfrost_tes_compile`（`pan_tess.c`）按（编译键，点模式，像素着色器读图元编号）返回域的硬件变体，没有就现编；编译键含寄存器另写份的去留（`mirror_strip`）。绘制接线在画补丁前调它：细分器已经写出每个域点的 u32 索引，IDVS 按索引画，顶点编号就是索引值。编译入口以函数形式就位：NIR 一侧（`pan_tess.h` 的 `panfrost_tes_compile_nir`）由单测离线调用；带缓存的入口要 pipe 上下文，本机没有能执行细分的设备，不在单测里运行——rast 段（[补丁派发链](../dispatch-chain/README.md)）派发域着色器绘制之前调它，点模式取绑定的外壳声明的输出拓扑，读图元编号取绑定的像素着色器读不读 `SV_PrimitiveID`，另写份的去留取绑定的像素着色器读的通用输入，编译产物二进制为空时整笔不画并限次写原因。

### 流程

NIR 一侧（`panfrost_tes_compile_nir`，pan_tess.h 的静态函数；与 d3d10umd 着色器单测的整链 `tess_lower_tes` 一致）：

1. 点模式：D3D 的域字节码只声明域（`dcl_tess_domain`），输出拓扑由外壳的 `dcl_tess_output_primitive` 声明；点模式因此由调用方给，编译入口置进 `info.tess.point_mode`（NIR 自己声明了也保留）。
2. `nir_lower_io`：poly 只认 intrinsic 形式的输入输出。
3. 域的输出与像素的输入按寄存器号对接：前端已把带系统值的寄存器另写到 `GENERIC[r]`，编译光栅化变体时（`panfrost_shader_compile`）删去像素着色器不读的那几份（机制见[域着色器绘制 › 输出与像素输入按寄存器号对接](../ds-draw/design.md#输出与像素输入按寄存器号对接)）。本函数不改这些输出。
4. `poly_nir_lower_tes(tes, true)`：直调，不经 `NIR_PASS`（口径同 `D11-TESS-PAN-POLY`）。阶段换成 VERTEX、置 `info.vs.tes_poly`；域坐标、控制点、补丁常量与因子改成读 tess 参数缓冲（落点见[域着色器](../../sm5/domain/design.md)的"整链"一节），补丁号从顶点编号算，输出保持 `store_output`。
5. 点大小写挪槽（`pan_nir_move_point_size_after_outputs`，见下一节）。
6. `panfrost_nir_lower_poly_intrinsics`：poly 内部指令的驱动侧降低。域改写后只剩 tess 参数指针一条。

绑定的像素着色器读 `SV_PrimitiveID` 时，`nir_lower_io` 与 poly 改写之间多一步：`pan_nir_add_primitive_id_output` 补一条补丁号的 flat 输出写，随 poly 的改写落成补丁号，tiler 把它装进片段阶段读的图元编号寄存器——图元编号的完整落法（tiler 两位、vary 槽算式、位置流格式）见[域着色器绘制](../ds-draw/design.md)。编译入口按（编译键，点模式，读图元编号）缓存；这一步只是多一条输出，其余流程不变。

之后补图形阶段的建时后半段：`pan_preprocess_nir`、`pan_nir_lower_texture_early`、`pan_postprocess_nir`，再按顶点程序编（`panfrost_shader_get` 出一个缺省 key 的变体，`pan_shader_info::vs.idvs` 为真）。这几步不能省——`panfrost_shader_compile` 只替计算程序补 preprocess / postprocess，图形阶段由 `panfrost_create_shader_state` 在 CSO 建时做；这里的 NIR 是绘制时现改出来的。poly 之后 NIR 里已没有变量形式的输入输出，建时那一串里的 `nir_lower_io` 与 TGSI 输入改型都是空转，不必再做。

### 点模式下的点大小写

点模式下 poly 调 `nir_lower_default_point_size` 补一条 `gl_PointSize = 1.0` 的输出写。这条写在 I/O 降低之后插入，驱动位置（`base`）为 0，与 `gl_Position` 占的槽重合；`pan_nir_lower_store_component` 按 `base + offset` 合并同一个槽的写，后处理又把点大小转成 16 位，与位置的 32 位混在一个向量里要触发位宽断言。`pan_nir_move_point_size_after_outputs` 因此在编译前把点大小写的槽号挪到其它输出占到的位置之后，并把 `num_slots` 置 1、源类型补成 32 位浮点（新插入的写没有源类型，后处理按它换算）；没有其它输出时取 0（取 1 会在 varying 表的 0 号下标留一个空项）。

驱动补的输出写（补丁号、点大小）取槽号用同一个函数 `pan_nir_next_output_base`：每条已有的 `store_output` 占 `[base, base + num_slots)`，常量偏移越过 `num_slots` 时按偏移算（`pan_nir_output_slot_end`），新写取其中最大的末端。这三个函数在 `src/panfrost/compiler/pan_nir_poly.h`，与 Vulkan 驱动的域着色器硬件变体共用一份。必须计 `num_slots`：`pan_nir_collect_varyings` 按 `base + 偏移` 作下标，数组输出（例如合成数组的裁剪距离占两槽）排在最后时，按 `base + 1` 取的新写会与数组的第二槽同下标、后写的覆盖前一项。

### 缓存

变体按（编译键，点模式，像素着色器读图元编号）缓存（`panfrost_tess_programs::vs_hw` 是追加的表，项见 `struct panfrost_tes_hw_variant`）。编译键与普通顶点着色器同一取法（`pan_shader.c` 的 `panfrost_build_vs_key`，经 `pan_context.h` 的 `panfrost_vs_key_link` 填三项）：片段着色器的 noperspective 输入掩码（编译时内联进 `load_noperspective_varyings_pan`，域一侧与像素一侧按同一个掩码处理 w）、多视口变体、片段着色器读层号时写层号副本，另由 `panfrost_build_vs_key` 填寄存器另写份的去留（`mirror_strip`）；整份键按字节比较，键以后加的项自动参与比较。没有绑片段着色器时三项按没有读者取。点模式决定 poly 补不补那条点大小写，读图元编号决定多不多那条补丁号的 flat 输出（图元编号的落法见[域着色器绘制](../ds-draw/design.md)）。不同像素着色器读的寄存器可以不同，固定几份会复用错变体。这些键都取自绘制状态——点模式取自外壳声明的输出拓扑，读图元编号与另写份的去留取绑定的像素着色器——同一份域代码配不同管线的各取自己那一份。输出拓扑与绕向不影响编译产物，只决定绘制图元与绕向（归[域着色器绘制](../ds-draw/README.md)），不进键。

### 约束

- 点模式只在硬件变体里补：poly 只在改成硬件顶点程序（`to_hw_vs`）时调 `nir_lower_default_point_size`。软件变体（细分接几何着色器与流输出时用，见 `D11-TESS-PAN-SW`）的输出由几何链的光栅化处理点，不补点大小写。
- 二进制为空不是编译失败：域一个输出都没有时编出来是空的，绘制侧按 `bin.gpu == 0` 不画，编译行照记。
- 变体表不持锁：绘制与建状态在同一线程，与外壳的变体表同一口径。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| NIR 一侧放 pan_tess.h 的静态函数 | 与外壳同一形状：纯 NIR 进 NIR 出，单测与驱动用同一份 | 放 pan_tess.c 里只测各步：直调的次序本身是本节的口径 | `panfrost_tcs_compile_nir` 的先例 |
| 点模式作编译入口的参数 | D3D 的 `ds_5_0` 只声明域，输出拓扑（含点模式）由外壳声明；同一份域代码在不同外壳下可以是点输出或图元输出 | 从域 NIR 的 `info.tess.point_mode` 取：D3D 一路它恒为 0，点模式永远不生效 | `ShaderTGSI_hs.c` 的 `hs_emit_tes_properties`（属性按外壳的声明发） |
| 预处理与后处理放在带缓存的入口里 | `panfrost_shader_compile` 只替计算程序做这几步；域是绘制时现改出来的顶点程序，没有 CSO 建时的那一遍 | 挪进 NIR 一侧的静态函数：那要多带一个架构参数，只是把同一件事换个位置 | `panfrost_create_shader_state` 的次序，`pan_shader.c` 对计算阶段的分支 |
| 变体按（编译键，点模式，读图元编号）缓存 | 编译键与普通顶点着色器同一个入口取，不另抄字段（另抄时 noperspective 掩码漏过一次，插值错），含寄存器另写份的去留；点模式与读图元编号各自决定一条输出写（点大小写、补丁号）；各类键各决定一部分产物，按需各编一次；与外壳按输入控制点数缓存同一做法 | 只留一份或固定几份：共享域、不同输出拓扑、不同像素着色器的管线之间会取到另一份程序 | `pan_tess_programs::cs[]` 的缓存先例 |

## D11-TESS-PAN-SW 软件变体

### 触发条件

两条链要软件变体：

- 域的软件变体在细分接几何着色器或流输出时用。细分器写出的是 u32 索引而不是索引缓冲，域点的坐标也只有 GPU 知道，硬件变体那条 IDVS 绘制接不上几何链；改走"域的输出先写进顶点输出缓冲、几何链按索引读"的软件顶点路径。
- 给外壳供控制点的顶点着色器也用软件顶点路径：外壳的计算程序从顶点输出缓冲读控制点输入，那一份由前置顶点着色器的软件变体写。

域的编译入口 `panfrost_tes_compile_sw`（`pan_tess.c`）按域返回这一份，没有就现编；绘制接线在接几何链之前调（派发链接上之前不进绘制路径）。顶点着色器那一份的编译入口是既有的 `panfrost_gs_compile_vs_sw`（`pan_gs.c`），本模块给它加一种键。

### 流程

域软件变体的 NIR 一侧（`panfrost_tes_sw_compile_nir`，`pan_tess.h` 的静态函数；次序与 Vulkan 侧的域一支相同）：

1. `nir_lower_io`：poly 只认 intrinsic 形式的输入输出。
2. `poly_nir_lower_tes(tes, false)`：留在域阶段。域坐标、控制点、补丁常量与因子改成读 tess 参数缓冲，顶点编号改成按全局调用号读细分器写出的 u32 索引（`lower_tes_indexing`）。
3. `poly_nir_lower_vs_before_gs`：输出写改成写顶点输出缓冲的全局写。**必须在阶段还是域时调**——poly 按 `info.stage` 选输出行号：阶段是顶点时用顶点号乘每实例顶点数再加实例号，其余用全局调用号、每实例顶点数取 0。软件变体一个索引一个线程，取的是后者。
4. 阶段换 `VERTEX` 并清 `info.vs`：这一步清掉的是域留下的 `info.tess`（与 `info.vs` 同联合体），poly 已经把它读走。之后的编译按非 IDVS 的顶点程序做。
5. `panfrost_gs_guard_threads`（`pan_gs.h` 的静态函数）：多出来的线程丢掉。panfrost 按整个工作组派发，网格按线程数算，线程数不是工作组大小的整数倍时最后一组有多余的线程，它们会写到顶点输出缓冲之外。网格取自顶点参数缓冲，派发侧填。
6. `panfrost_nir_lower_poly_intrinsics`：poly 内部指令的驱动侧降低（直调，口径同 `D11-TESS-PAN-POLY`）。

之后由带缓存的入口补 `pan_preprocess_nir`、`pan_nir_lower_texture_early`、`pan_postprocess_nir`，再按顶点程序编：与硬件变体同一套（理由见 `D11-TESS-PAN-DS` 的设计选择），键用 `panfrost_vs_key::sw_before_gs`——这个键的含义是"输出进顶点输出缓冲、按计算作业派发"，前置顶点着色器与域的软件变体共用。变体缓存在 `panfrost_tess_programs::cs_sw` 一格。

顶点着色器那一份（`panfrost_gs_compile_vs_sw`）：

1. 源 NIR 在建 CSO 时保存（`panfrost_uncompiled_shader::vs_sw_nir`）：`pan_postprocess_nir` 之前克隆，做 `poly_nir_lower_vs_before_gs` 与取顶点的降低。两份软件变体都从它克隆编，不从已后处理的 NIR 重做——顶点阶段的后处理做视口变换、点大小转 16 位与 noperspective 输出乘 w，这些只属于硬件变体，软件变体写进顶点输出缓冲的位置要是裁剪空间原值。
2. 收一个表示下一阶段的参数，按它选槽与键：`MESA_SHADER_TESS_CTRL`（外壳）用槽 `vs_sw_tcs`、键 `sw_before_tcs`，`MESA_SHADER_GEOMETRY`（几何着色器）用槽 `vs_sw`、键 `sw_before_gs`。两个键在编译时只影响两处——`panfrost_shader_compile` 的 `inputs.no_idvs`（与流输出程序同一条路），以及磁盘缓存的键。两份 NIR 相同。
3. 下一阶段不是这两个、或没有保存的源 NIR（`RK_GS=0` 建的 CSO）时不编，写原因（收到的阶段名与取值）。
4. 每个槽编一次、之后复用，两个槽互不替换。接几何链的那一份在建 CSO 时编；接外壳的那一份在第一次细分绘制时编（`D11-TESS-CHAIN`）。

### 约束

- 输出保持裁剪空间：`pan_postprocess_nir` 里的视口变换只认 `store_output`，软件变体全是 `store_global`，对它不起作用。位置原样留在裁剪空间，视口变换由几何链的 rast 段做。单测据此核软件的 sysval 只有两个参数指针（没有视口缩放与偏移两条）。
- 点模式不进软件变体的键：poly 只在硬件变体里补点大小写，一份软件变体覆盖点与图元两种输出拓扑。
- 软件变体的输出掩码是域自己的 `info.outputs_written`（`poly_nir_lower_vs_before_gs` 取它排缓冲，poly 改写不改它）。派发侧填 `poly_vertex_params.outputs` 时读 CSO 上留着的那份域 NIR（`panfrost_uncompiled_shader::nir`），不另存一份。
- 越界线程判断（`panfrost_gs_guard_threads`）放在 `pan_gs.h` 内联：驱动与单测（`pan_tess_compile_test.c`）用同一份，那份单测只链 `libpanfrost_compiler` 与 `libpoly_nir`，不链 `pan_gs.c`。
- 空二进制不是编译失败：域一个输出都没有时软件变体编出来是空的，几何链按 `bin.gpu == 0` 不派发，与顶点着色器软件变体同一口径，日志照记。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 域的软件变体与两个硬件变体同一形状（`pan_tess.h` 出 NIR 一侧、`pan_tess.c` 出带缓存的入口） | 纯 NIR 进 NIR 出，驱动与单测共用同一份；预处理与后处理只有编码上下文的一侧做得了 | 把整条链放进 `pan_tess.c`：单测要拉进 pipe 钩子与上下文才能编 | `panfrost_tes_compile_nir` 的先例 |
| 顶点着色器那一份另立键 `sw_before_tcs` | 同一个顶点着色器的产物有两条用途，键分开了磁盘缓存与"是否已编过"的判定才准；沿用 `sw_before_gs` 会把"给外壳的"当成"给几何着色器的"直接复用 | 只留一个布尔：一个 CSO 同时接几何着色器与外壳（两条管线）时后编的一份会覆盖前一份的键，取用时分不清 | `panfrost_disk_cache_retrieve` 按 `panfrost_shader_key` 取条目 |
| 两条用途各一个槽，都从后处理之前保存的 NIR 编 | 同一个顶点着色器先接细分、再接几何着色器时两份都要在；从已后处理的 NIR 重编会带上视口变换，外壳读到的控制点位置是屏幕坐标 | 一个槽、换键时先释放再编：两条用途交替时反复重编，且接外壳那份只能从已后处理的 NIR 现做 | `panfrost_create_shader_state` 里 XFB 程序在后处理之前克隆的先例 |
| 越界线程判断搬进 `pan_gs.h` 内联 | 两份软件变体（顶点着色器与域）都要它，单测也要；`pan_tess_compile_test` 不链 `pan_gs.c` | 在 `pan_tess.h` 里再写一份：网格偏移与判据有两处，改一处要同步另一处 | `panfrost_nir_lower_poly_to_compute` 从 `pan_gs.c` 搬进 `pan_gs.h` 的先例 |

## 编译与派发的落点

`panfrost_tess_programs` 与 `panfrost_context::poly.tess_params` 是本模块编译与派发两部分的落点。`panfrost_tess_programs` 在建状态时挂上、挂在 CSO 上随它销毁，里面的编译产物在绘制时按各自的键填（`cs` 按输入控制点数、`vs_hw` 按（编译键，点模式，像素着色器读图元编号）、`cs_sw` 一份）；`poly.tess_params` 的地址每笔绘制都不同，由派发链在派发之前填。

| 项 | 谁填 | 填什么 |
|---|---|---|
| `pan_tess_caps.h` 的边界判定 | 本文件的能力位与钩子两节 | 已定：开关、每补丁控制点数、声明的域、声明的划分、输出控制点数 |
| `create / bind / delete` 六个钩子与 `set_patch_vertices` | 本文件的 `D11-TESS-PAN-STATE` | 已接 |
| `poly.tess_params` | NIR 侧的系统值与上传 case 在本节接（`D11-TESS-PAN-POLY`）；每笔的地址由派发链填 | tess 参数缓冲的 GPU 地址，与既有的 `vertex_params`、`geometry_params` 同一取法；派发前填，sysval 上传读它 |
| `cs` | 外壳编成计算程序的部分（本文件的 `D11-TESS-PAN-CS`） | 已填：`poly_nir_lower_tcs` 之后按（外壳，输入控制点数）缓存的计算变体，输入控制点数直接作 `cs[]` 的下标（1～32） |
| `vs_hw` | 域的硬件变体的部分（本文件的 `D11-TESS-PAN-DS`） | 已填：`poly_nir_lower_tes(nir, true)` 之后的 IDVS 顶点程序，按（编译键，点模式，像素着色器读图元编号）缓存（追加的表） |
| `cs_sw` | 域的软件变体（本文件的 `D11-TESS-PAN-SW`） | 已填：`poly_nir_lower_tes(nir, false)` 加 `poly_nir_lower_vs_before_gs` 之后按非 IDVS 的顶点程序编的一份（细分接几何着色器与流输出时用）；给外壳供控制点的顶点软件变体记在 `panfrost_uncompiled_shader::vs_sw_tcs` 上，按 `sw_before_tcs` 编 |
| `per_vertex_outputs`、`output_stride`、`patch_constants` | 外壳编译（本文件的 `D11-TESS-PAN-CS`） | 已填：编第一个变体时从改写过的 NIR 算（`poly_tcs_per_vertex_outputs` / `poly_tcs_output_stride`）——逐顶点输出的位图，与每个补丁在 tess 参数缓冲里占的字节步长（因子 6 个 float + 补丁常量 + 逐顶点输出）；补丁派发计划分配 tess 参数缓冲时用 |

## 本小模块没有的部分

整条补丁派发链不在这里：细分内核与预编译产物见[细分器内核与预编译](../tessellator/README.md)（`D11-TESS-TESS`），派发链见[补丁派发链](../dispatch-chain/README.md)（`D11-TESS-CHAIN`）。细分器内核复用 Vulkan 细分的那一份（`mesa/pregen/` 的五个预编译程序），本模块不包新的 libpan 层。两个软件变体的绘制接线也不在这里：域的软件变体在接几何链时调，给外壳供控制点的那一份在派发外壳之前调，两处都是派发链的部分。
