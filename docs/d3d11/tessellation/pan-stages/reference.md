# panfrost 的外壳与域阶段的参考

本文件写 panfrost 一侧外壳（TCS）与域（TES）两个阶段的开关、能力位、pipe 钩子与日志行。为什么这样开、对象怎样留给后面的编译与派发见[设计](design.md)。

## 开关

只有一个：`RK_GS`，与几何着色器共用。口径同[几何着色器的编译](../../../d3d-umd/gs-so/gs-compile/README.md)的"开关"一节。

| 条件 | 结果 |
|---|---|
| Mali v10 及以上且 `RK_GS` 没设或不等于字符串 `0` | 报两个阶段的着色器能力与细分相关的屏能力；挂七个 pipe 钩子 |
| 架构低于 v10 | 能力位全 0，钩子不挂 |
| `RK_GS=0` | 能力位全 0，钩子不挂，与几何着色器一起关 |

判定是 `pan_tess_caps.h` 的纯函数 `pan_tess_enabled(arch, rk_gs)`，`rk_gs` 是 `os_get_option("RK_GS")` 的原样返回值；只有整串等于 `0` 才算关（`""`、`"00"`、`"0x0"`、`" 0"` 都不关），与几何着色器的读取口径同一个函数。屏填能力位（`pan_screen.c` 的 `panfrost_init_shader_caps`、`panfrost_init_screen_caps`）与上下文挂钩子（`pan_tess.c` 的 `panfrost_tess_context_init`）都经 `panfrost_tess_enabled` 采用这一条判定，不会出现"已上报能力位而钩子未挂"的状态。

## 着色器能力位

`panfrost_init_shader_caps` 的循环覆盖到 `MESA_SHADER_COMPUTE`，外壳与域在循环里由开关放行后，与其它阶段同一套填法。逐项对照 asahi 的 `agx_init_shader_caps`（六个阶段用同一组数）。

| 字段 | 本驱动报的值 | asahi 报的值 | 对照的项与同值的理由 |
|---|---|---|---|
| `max_instructions`、`max_alu_instructions`、`max_tex_instructions`、`max_tex_indirections` | 16384 | 16384 | asahi 同文件四项同一数 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/asahi/agx_pipe.c:1909-1910]`。两边都是"编译器不设实际上限"的任意值，`max_instructions` 为 0 才是"屏没有这个阶段"的编码 |
| `max_control_flow_depth` | 1024 | 1024 | asahi `:1912`。同为任意值，两个阶段的循环与分支由 `tgsi_to_nir` 翻成 NIR 的控制流，深度上限只挡翻译层入口的自检 |
| `max_inputs` | 32 | 32 | asahi 非顶点阶段是 32 `[参考: 同文件 :1914]`。本驱动按架构取 `arch >= 9` 的 32，而这两个阶段只在 v10 及以上报，同值 |
| `max_outputs` | 32（`PIPE_MAX_ATTRIBS`） | 32 | asahi 非片元、非顶点阶段是 32 `[参考: 同文件 :1920-1922]`。两边都是 32：D3D11 每阶段的输出寄存器是 o0～o31 |
| `max_temps` | 256 | 256 | asahi `:1924`。同为 `GL_MAX_PROGRAM_TEMPORARIES_ARB` 的 256 |
| `max_const_buffer0_size` | 16 KiB 浮点数 | 同 | asahi `:1926`。同一表达式，常量缓冲 0 的大小上限 |
| `max_const_buffers` | 16（`PAN_MAX_CONST_BUFFERS`） | 16 | asahi `:1928`。同值，且都够 SM5 每阶段 14 个 API 常量缓冲加类实例缓冲 |
| `indirect_temp_addr` | 真（`arch >= 6`） | 真 | asahi `:1932`。v10 上是同一答案 |
| `indirect_const_addr` | 真 | 真 | asahi `:1933` |
| `integers` | 真 | 真 | asahi `:1934`。`tgsi_to_nir` 按这一位决定整数指令能不能翻出来，两个阶段都要 |
| `fp16`、`glsl_16bit_consts` | 真（除非 `PAN_DBG_NOFP16`） | 真（除非 `AGX_DBG_NO16`） | asahi `:1936`。同一个排障开关形状 |
| `fp16_derivatives` | 真（`arch >= 6`） | 真 | asahi `:1936`。v10 上同一答案 |
| `glsl_16bit_load_dst` | 真 | 真 | asahi `:1942` |
| `int16` | 假 | 假 | asahi `:1938`。两边都因编译器没做完而关 |
| `max_texture_samplers` | 32（`PIPE_MAX_SAMPLERS`） | 16 | asahi `:1952` 取 16，本驱动与其它阶段同一值取 `PIPE_MAX_SAMPLERS`。这一项不是细分特有的差别：本驱动六个阶段都是 32，PanVK 与 Rusticl 在本项目设备上按 32 用已经过验证 |
| `max_sampler_views` | `PIPE_MAX_SHADER_SAMPLER_VIEWS` | 同一常量 | asahi `:1954`。同一常量，同值 |
| `supported_irs` | NIR | NIR | asahi `:1956`。两个阶段进来的只有 NIR（前端 `tgsi_to_nir` 之后） |
| `max_shader_buffers` | 两个阶段都 `PIPE_MAX_SHADER_BUFFERS`（32） | 两个阶段都 `PIPE_MAX_SHADER_BUFFERS`（32） | asahi `:1958`。外壳同"有副作用"的一类（改写成计算程序）；域写内存时走细分链之后的几何链（软件变体作第一步），写只执行一遍，因此与顶点、几何阶段同值。见[设计](design.md)的 `D11-TESS-PAN-CAPS` 流程第 4 条 |
| `max_shader_images` | 两个阶段都 `PIPE_MAX_SHADER_IMAGES` | 两个阶段都 `PIPE_MAX_SHADER_IMAGES` | asahi `:1960`。同上一条的分法 |
| `cont_supported` | 假 | 真 | asahi `:1930`。本驱动六个阶段都不设这一位（不只这两个阶段），是驱动整体的口径，不因细分单独打开 |
| `fp16_const_buffers` | 真（`arch >= 6`） | 假 | asahi `:1941` 因 GLSL 编译器的问题关闭。本驱动的这两个阶段的输入来自 SM5 字节码，不走 GLSL；沿用本驱动其它阶段的同一值 |

## 细分相关的屏能力

`panfrost_init_screen_caps` 里随同一开关报三项，逐项对照 asahi 的 `agx_init_screen_caps`。

| 字段 | 本驱动报的值 | asahi | 对照的项与理由 |
|---|---|---|---|
| `max_shader_patch_varyings` | 32（`PAN_TESS_MAX_SHADER_PATCH_VARYINGS`） | 32 `[参考: 同文件 :2159]` | 补丁常量（外壳输出给域的 o0～o31）的个数上限，两边都是 D3D11 的补丁常量寄存器数 |
| `glsl_tess_levels_as_inputs` | 真 | 真 `[参考: 同文件 :2019]` | 细分因子与补丁常量按输入读。与本驱动的实际改法一致：外壳写的因子槽、域从 tess 参数缓冲的因子槽读，见[域着色器](../../sm5/domain/design.md)的"整链"一节 |
| `supported_prim_modes`、`supported_prim_modes_with_restart` | 加上 `MESA_PRIM_PATCHES` | 两项都带 `MESA_PRIM_PATCHES` `[参考: 同文件 :2174-2184]` | 补丁拓扑随两个阶段一起报。`with_restart` 也带上与本驱动其它拓扑同一写法，asahi 同样带上 |
| `tes_layer_viewport` | 真（v10 且几何模拟开着） | 真 `[参考: 同文件 :2189]` | asahi 的这项与紧邻的 `vs_layer_viewport`（`:2188`）是一对：域改写成顶点程序后走 VS 的层与视口输出。本驱动两项都在 v10 且几何模拟开着时报真，与 `max_viewports` 同一条件；域带流输出时由 `pan_gs.c` 的内部直通几何着色器补搬这两个输出，见[任意阶段写视口与渲染目标下标](../../optional/vp-rt-index/design.md) |
| `query_pipeline_statistics_single` | 不报 | asahi 报真 `[参考: 同文件 :2115]` | 调用数统计已由[域着色器绘制](../ds-draw/design.md)（`D11-TESS-DS`）接上，但仍不报：这一位只被 mesa 的 GL 状态跟踪与 `ARB_pipeline_statistics_query` 读（`src/mesa/state_tracker/`、`src/mesa/main/queryobj.c`），D3D 前端不读它（`grep query_pipeline_statistics_single` 在 `frontends/d3d10umd/` 无命中），GL 一路不由本项目使用 |

## pipe 钩子

`panfrost_tess_context_init`（`pan_tess.c`，由 `panfrost_shader_context_init` 调用）挂七个：

| 钩子 | 实现 | 做什么 |
|---|---|---|
| `create_tcs_state` | `panfrost_create_tess_state(…, MESA_SHADER_TESS_CTRL)` | TGSI 先过 `tgsi_to_nir`，核阶段与声明（域、划分与外壳的输出控制点数），建 `panfrost_uncompiled_shader` 并挂 `panfrost_tess_programs`。不编译 |
| `create_tes_state` | 同上，阶段是 `MESA_SHADER_TESS_EVAL` | 同上 |
| `bind_tcs_state` / `bind_tes_state` | `panfrost_bind_tess_state` | 记 `ctx->uncompiled[阶段]`，`ctx->prog[阶段]` 恒为空，置该阶段的 `PAN_DIRTY_STAGE_SHADER`。与 `panfrost_bind_gs_state` 同一形状 |
| `delete_tcs_state` / `delete_tes_state` | `panfrost_delete_tess_state` | 绑着时先当解绑，释放 `panfrost_tess_programs` 里的编译产物，再走 `panfrost_delete_shader_state` |
| `set_patch_vertices` | `panfrost_set_patch_vertices` | 每补丁控制点数记在 `ctx->patch_vertices`（对照 asahi 的 `agx_set_patch_vertices`）。0 是"非补丁拓扑"；1～32 存下；33 以上写原因并存 0 |

开关关时七个都不挂：前端的建入口判 `create_tcs_state` 为空与该阶段 `max_instructions` 为 0，回 `E_OUTOFMEMORY` 并写原因；`IaSetTopology` 判 `set_patch_vertices` 为空时只在补丁拓扑写一行原因。

## poly 的参数指针系统值与内部指令的落法

两个阶段的程序经 `src/poly` 改写后还剩的 poly 内部指令，由驱动侧两层落掉，次序与 `panfrost_shader_compile` 对其它程序相同（`pan_shader.c` 的 `panfrost_nir_lower_sysvals` 一步之前多一道）：先 `panfrost_nir_lower_poly_intrinsics`（`pan_nir_lower_sysvals.c`，几何着色器各段与两个阶段共用的入口，`pan_gs.c` 的主 GS、count、pre-GS、rast、软件顶点五处也调它），再 `panfrost_nir_lower_sysvals`。参数指针系统值三个同处（`pan_context.h`）：

| sysval | NIR 指令 | 值的来源 |
|---|---|---|
| `PAN_SYSVAL_POLY_VERTEX_PARAMS`（21） | `load_vertex_param_buffer_poly` | `panfrost_context::poly.vertex_params`，几何着色器的绘制接线单派发前填 |
| `PAN_SYSVAL_POLY_GEOMETRY_PARAMS`（22） | `load_geometry_param_buffer_poly` | `panfrost_context::poly.geometry_params`，同上 |
| `PAN_SYSVAL_POLY_TESS_PARAMS`（24） | `load_tess_param_buffer_poly` | `panfrost_context::poly.tess_params`，由细分派发链的准备（`panfrost_tess_chain_vs_hull` 的填参数一步）在派发读它的各段之前填；上传 case 在 `pan_cmdstream.c` 的 `panfrost_upload_sysvals`，脏表条目在 `pan_helpers.c` |

`panfrost_nir_lower_poly_intrinsics` 五步的取值与理由（顶点输出掩码与索引大小落成对顶点参数缓冲的读、只读汇点 = `PAN_SHADER_OOB_ADDRESS`、provoking last = 常数 0、光栅化流 = 顶点参数缓冲的保留字、ro_to_rw 原样返回）见 `pan_nir_lower_sysvals.c` 的逐条注释，与 `pan_gs.c` 里原来的 `panfrost_gs_lower_poly_intrinsics` 逐条相同；五个改写直调、不经 `NIR_PASS` 的原因见[设计](design.md)的 `D11-TESS-PAN-POLY` 流程第 3 条。`load_input_topology_poly`、`select_vertex_poly`、`emit_primitive_poly`、`load_index_size_poly` 四条只在 poly 拆出的几何着色器各段里发，两个阶段改写后没有；全集（11 条）与两个阶段各自的落点见[设计](design.md)的"`*_poly` 内部指令的全集与落点"一表。

## 日志行

程序输出的字符串用英文。建状态成功一行、失败一行、`set_patch_vertices` 的越界一行，都是"前 16 次全写，之后每 64 次一行"（与 `panfrost_gs_log_draw` 同一口径）。失败一行的前导名写实际收到的阶段：收不到 NIR 时与钩子同名；钩子与阶段不符的那一种失败，前导名是实际阶段、后面再写钩子的期望阶段，一行读得出差在哪儿。

```
panfrost: tess ctrl shader #3 created: primitive mode 0, spacing 0, point mode 0, ccw 0, 3 output control points; not compiled yet (compiled at draw)
panfrost: tess ctrl shader #4 NOT created (failure 2): the output control point count is out of range - hook is for stage tess ctrl, NIR stage is tess ctrl, declared primitive mode 0, declared output control points 0
panfrost: set_patch_vertices #1 got 33 control points per patch, outside 1..32 - stored as 0 (no usable patch size), patch draws are skipped
panfrost: draw with patch topology (MESA_PRIM_PATCHES = 14) skipped: the tessellation stages are not enabled (v10+ with RK_GS only) (8 vertices x 1 instances; #1 of this kind)
```

第二行的 `NOT created` 是建状态失败：前端把它报成 `E_OUTOFMEMORY`，真实原因在这一行里（阶段、序号、哪个字段、收到的取值）。第四行是细分两阶段没开（架构低于 v10，或 `RK_GS=0`）时补丁绘制的跳过行，由 `pan_cmdstream_tess.c` 的 `pan_tess_draw_skip` 写：原因、拓扑取值、数量与序号，头 4 次与之后每 1024 次一行；其余不接的形态见[补丁派发链](../dispatch-chain/reference.md)的拒绝与日志表。

两行建状态日志里的 `primitive mode` 是 NIR 的 `_primitive_mode`——这个字段是外壳声明的域（外壳与域各声明一份，`ShaderTGSI_hs.c` 的 `hs_emit_tes_properties` 按各自的声明发 `TGSI_PROPERTY_TES_PRIM_MODE`，`tgsi_to_nir` 对两个阶段都收），不是输出拓扑；两行因此是同一个值。输出拓扑与绕向不在这个字段，在 `point mode` 与 `ccw` 两个位段（同一函数的 point mode 与 winding 分支发出，外壳与域各发一份），落到绘制图元与绕向的换算见[域着色器绘制](../ds-draw/design.md)的“输出拓扑与绕向”。

## 外壳计算变体的编译

编译入口 `panfrost_tcs_compile`（pan_tess.c）每次现编一个变体（缓存命中不进日志）。键越界（每补丁控制点数不在 1～32）拒绝一行；编成一行，前 16 个变体各一行、之后每 64 个一行（与建状态日志同一口径）。绘制接线在派发外壳之前调它；电脑上没有能执行细分的设备，这三行只在开发板上随 `-tess` 组出现：

```
panfrost: tess ctrl shader #5: no compute variant for 0 control points per patch, outside 1..32 (patch draws are skipped)
panfrost: tess ctrl shader #5: compute variant for 4 input control points (workgroup 4 x 1 x 1) compiled: 32 regs
panfrost: tess ctrl shader #5: compute variant for 4 input control points (workgroup 4 x 1 x 1) compiled to an empty binary (nothing to dispatch or draw)
```

第二行是正常编译：工作组宽度 = 外壳声明的输出控制点数，输出 0 个控制点时为 1（依据见[设计](design.md)的 `D11-TESS-PAN-CS`），寄存器数取自编译产物。第三行是外壳一个输出都没有时的空二进制——不是失败，与 VS 软件变体同一口径，派发侧按 `bin.gpu == 0` 不派发。

## 域硬件变体的编译

编译入口 `panfrost_tes_compile`（pan_tess.c）按（编译键，点模式，像素着色器读图元编号）缓存，命中不进日志；编译键含寄存器另写份的去留。绘制接线在接几何链那条路之外调它（绑定了几何着色器时走软件变体，见下一节）。每编一份一行，空二进制另有一种写法，限次口径同前几节（前 16 个变体各一行、之后每 64 个一行）。电脑上没有能执行细分的设备，这几行只在开发板上随 `-tess` 组出现：

```
panfrost: tess eval shader #6: hardware variant for the polygon output topology (noperspective 0x0, multi-viewport 0, layer copy 0) compiled: 24 regs
panfrost: tess eval shader #6: hardware variant for the point output topology with the patch id output (noperspective 0x2, multi-viewport 0, layer copy 0) compiled: 25 regs
panfrost: tess eval shader #6: hardware variant for the polygon output topology (noperspective 0x0, multi-viewport 0, layer copy 0) compiled to an empty binary (nothing to dispatch or draw)
panfrost: tess eval shader #6: domain position copied to the pixel generic register 0 (2 components; pixel generic inputs first VAR0, 1 inputs); reason: the domain position also written to the pixel generic register 0
panfrost: tess eval shader #6: generic registers kept as declared (pixel generic inputs first VAR0, 1 inputs); reason: the pixel shader reads register 0 but the domain shader writes no position
```

第一行是图元输出的那一份；点模式的那一份另编（poly 在它里面补点大小写），像素着色器读 `SV_PrimitiveID` 时还多一条补丁号的 flat 输出，后缀就是第二行那句 `with the patch id output`（落法见[域着色器绘制](../ds-draw/design.md)的“输出拓扑与绕向”与“像素着色器读到的 SV_PrimitiveID”）。括号里是编译键的几项（片段着色器的 noperspective 输入掩码，按 VAR0 起算；多视口变体；层号副本；`register mirrors` 是前端交的另写表、`dropped` 是这一份删去的另写份，都按寄存器号起算），与普通顶点着色器同一取法。寄存器数取自编译产物（`work_reg_count`）。第三行是域一个输出都没有时的空二进制——不是失败，是这一份没有可发的 IDVS 程序，绘制侧按 `bin.gpu == 0` 整笔不画，另写一行原因（`tessellation draw skipped: domain shader #%u has no hardware variant binary (nothing to draw)`，头 16 次与之后每 64 次）。空二进制这一行与编成那一行的说明相同。

## 域软件变体的编译

编译入口 `panfrost_tes_compile_sw`（pan_tess.c）按域缓存一份，命中不进日志。编成一行、编成空二进制一行，限次口径同前几节。绘制接线在接几何链之前调它；电脑上没有能执行细分的设备，这两行只在开发板上随 `-tess` 组出现：

```
panfrost: tess eval shader #7: software variant for a following geometry shader (2 outputs to the vertex output buffer) compiled: 24 regs
panfrost: tess eval shader #7: software variant for a following geometry shader (0 outputs to the vertex output buffer) compiled to an empty binary (nothing to dispatch or draw)
```

输出个数取软件变体的输出掩码（`poly_nir_lower_vs_before_gs` 排顶点输出缓冲用的那一份）——输出写进顶点输出缓冲的槽数。这一份不随点模式分两份：poly 只在硬件变体里补点大小写，一份覆盖点与图元两种输出拓扑（见[设计](design.md)的 `D11-TESS-PAN-SW`）。第二行是域一个输出都没有时的空二进制，几何链按 `bin.gpu == 0` 不派发。

## 给外壳供控制点的软件顶点变体

顶点着色器的两份软件变体各写一行，按下一阶段写 `hull shader` 或 `geometry shader`（`pan_gs.c` 的 `panfrost_gs_compile_vs_sw`；槽 `vs_sw_tcs` 键 `sw_before_tcs`、槽 `vs_sw` 键 `sw_before_gs`）。接几何着色器的那一份在建 CSO 时编；接外壳的那一份在第一次细分绘制时编，两份都从建 CSO 时保存的同一份未后处理 NIR 克隆，各占一个槽：

```
panfrost: vertex shader #9: software variant for a following hull shader compiled: 24 regs 30 instrs, 2 outputs to the vertex output buffer
panfrost: vertex shader: no software variant for a following MESA_SHADER_TESS_EVAL (stage 2, source NIR kept); only hull and geometry shaders use one, compiled from the NIR kept at CSO creation (not compiled)
```

第二行是下一阶段既不是外壳也不是几何着色器、或没有保存源 NIR（`RK_GS=0` 建的 CSO 写 `not kept`）时的拒绝（阶段名与取值原样写出，前端不会走到这里，防的是驱动内部接错）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/drivers/panfrost/pan_tess.c` | 七个钩子、`panfrost_tess_enabled`、`panfrost_tess_context_init`、`panfrost_tess_free_programs`、外壳计算变体的编译入口 `panfrost_tcs_compile`（缓存 + `panfrost_compile_one_variant`）、域的编译入口 `panfrost_tes_compile` 与 `panfrost_tes_compile_sw`（缓存 + `panfrost_compile_one_variant`；三种变体的编成日志共用 `panfrost_tess_log_variant`）、`RK_TESS_FACTORS` 的因子读回 `panfrost_tess_log_factors`（批次交出并完成之后调） |
| `src/gallium/drivers/panfrost/pan_tess.h` | `panfrost_tess_programs`（声明与编译产物的落点，`cs[]` 按输入控制点数下标、`vs_hw` 是按键追加的表（`struct panfrost_tes_hw_variant`：编译键、点模式、像素着色器读图元编号）、`cs_sw` 是软件变体）、NIR 一侧的编译函数 `panfrost_tcs_compile_nir`、`panfrost_tes_compile_nir`、`panfrost_tes_sw_compile_nir`（静态函数，单测离线调用）、删寄存器另写份的 `panfrost_nir_strip_register_mirrors`、`panfrost_tcs_layout`、`pan_tess_varying_fixed_mask`、对外函数声明 |
| `src/gallium/drivers/panfrost/pan_tess_plan.h` | 每笔补丁绘制的计划（纯函数，尺寸核对调与 PanVK 共用的 `src/panfrost/lib/pan_tess_draw.h`）|
| `src/gallium/drivers/panfrost/pan_tess_caps.h` | 开关判定、每补丁控制点数与声明取值的边界、与 asahi 对照的几个数（纯逻辑，单测与驱动共用） |
| `src/gallium/drivers/panfrost/pan_screen.c` | `panfrost_init_shader_caps` 的两个阶段与 `panfrost_init_screen_caps` 的三项屏能力 |
| `src/gallium/drivers/panfrost/pan_shader.c` | `panfrost_shader_context_init` 末尾调 `panfrost_tess_context_init`；`panfrost_shader_compile` 按 `sw_before_gs` / `sw_before_tcs` 两个键置 `no_idvs` |
| `src/gallium/drivers/panfrost/pan_context.h` | `panfrost_uncompiled_shader::tess`、`panfrost_context::patch_vertices`、`panfrost_context::poly.tess_params`、`PAN_SYSVAL_POLY_TESS_PARAMS`、`panfrost_nir_lower_poly_intrinsics` 与 `panfrost_gs_compile_vs_sw` 的声明、`panfrost_vs_key` 的两个软件变体键、`panfrost_uncompiled_shader` 的 `vs_sw` / `vs_sw_tcs` 两个槽与源 NIR `vs_sw_nir`、顶点程序键的 `panfrost_vs_key_link` 与 `panfrost_build_vs_key` 的声明 |
| `src/gallium/drivers/panfrost/pan_nir_lower_sysvals.c` | `panfrost_nir_lower_poly_intrinsics`（poly 内部指令的驱动侧降低，几何着色器各段与两个阶段共用）与参数指针、统计地址的 sysval 映射 |
| `src/gallium/drivers/panfrost/pan_gs.c` | 共用降低的五个调用点（主 GS、count、pre-GS、rast、软件顶点；几何着色器一侧）、`panfrost_compile_one_variant`（只编一个变体的 CSO，几何链各段、外壳与域共用）、`panfrost_gs_compile_vs_sw`（软件顶点变体的两个槽：下一阶段是外壳或几何着色器） |
| `src/gallium/drivers/panfrost/pan_gs.h` | `panfrost_nir_lower_poly_to_compute`（poly 改写后转计算程序，主 GS、count 与外壳共用；原 pan_gs.c 的 static `panfrost_gs_to_compute`）、`panfrost_gs_guard_threads`（越界线程判断，几何着色器各段与两份软件顶点变体共用，内联）、`panfrost_compile_one_variant` 的声明 |
| `src/gallium/drivers/panfrost/pan_blit_save.h` | `pan_blitter_save_shader_stages`：u_blitter 内部绘制之前保存顶点、外壳、域与几何四个阶段（纯逻辑，单测与驱动共用）；调用在 `pan_blit.c` 的 `panfrost_blitter_save` |
| `src/gallium/drivers/panfrost/pan_tess_caps_test.c` | 单元测试（`pan_tess_caps`） |
| `src/gallium/drivers/panfrost/pan_blit_save_test.c` | 单元测试（`pan_blit_save`，屏幕报告外壳与域时，保存的状态通过 u_blitter 的检查、恢复的是原有绑定） |
| `src/gallium/drivers/panfrost/pan_tess_poly_test.c` | 单元测试（`pan_tess_poly`，两个阶段 poly 内部指令的落法） |
| `src/gallium/drivers/panfrost/pan_tess_compile_test.c` | 单元测试（`pan_tess_compile`，外壳计算程序与域两个变体的驱动侧编译函数） |
| `src/gallium/drivers/panfrost/pan_tess_vary_test.c` | 单元测试（`pan_tess_vary`，补输出写取驱动位置的 `pan_nir_output_slot_end`） |
