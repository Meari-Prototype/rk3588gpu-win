# panfrost 的外壳与域阶段的测试

本文件写 panfrost 一侧两个阶段的能力判定与钩子的单元测试、本机能够运行到什么程度与开发板上要验的项。判定与取值见[参考](reference.md)，理由见[设计](design.md)。

## 单元测试

`pan_tess_caps`（`src/gallium/drivers/panfrost/pan_tess_caps_test.c`）。判定的五个纯函数都在 `pan_tess_caps.h`，只依赖标准头，单测直接包含它，与驱动用的是同一份。x64 档注册在两处：`src/gallium/drivers/panfrost/meson.build`（启用 gallium panfrost 的档）与 `src/panfrost/lib/kmod/meson.build`（默认 x64 档不进 gallium panfrost 目录，用 `not with_gallium_panfrost` 避免同名注册两次），套件 `panfrost`。

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d11-tess-x64
` | 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| `RK_GS` 的关闭判定 | `NULL`、`"0"`、`""`、`"1"`、`"2"`、`"00"`、`"0x0"`、`" 0"`、`"0 "`、`"off"` 逐值 | 只有整串 `0` 关闭；其余一律打开，与几何着色器已有的读取口径一致 |
| 架构下界 | 架构号 0、1、4、5、6、7、8、9 关闭；10、11、12、13、14、255 打开（`RK_GS` 不设与设 `1` 各一遍） | 细分要用的计算派发链与 IDVS 绘制都在 v10 的 CSF 路径上 |
| 两个开关不分叉 | 架构 0～15 × `RK_GS` 的五种取值，逐个与 `arch >= 10 且 RK_GS 不为 0` 这条算式比 | 细分与几何着色器共用软件顶点着色器与派发链，关一个等于关另一条路 |
| 每补丁控制点数 | 0；1～32 逐值；33、64、65、255、256、`0xFFFFFFFF` | 0 是"非补丁拓扑"（前端每次设拓扑都调）；1～32 是 D3D11 的补丁拓扑段；越界不夹到 32 |
| 外壳声明的输出控制点数 | 0、1～32 逐值、33、64、255、`0xFFFFFFFF` | 0～32 可用（0 是 D3D11 功能规范第 22.3.19 节允许的"外壳不输出控制点"）；33 以上没有可夹的合法值 |
| 声明的域（SDK 逐值） | SDK 头 `D3D11_SB_TESSELLATOR_DOMAIN_*` 逐值：`UNDEFINED`(0)、`ISOLINE`(1)、`TRI`(2)、`QUAD`(3)、保留值（4 起，WDK 头的 `RESERVED4`），另加 255 与 `0xFFFFFFFF` | 前端落成 NIR 的 `_primitive_mode`：`ISOLINE`→3（等值线内核）、`TRI`→1（三角）、`QUAD`→2（四边形）；`UNDEFINED` 与保留值在翻译层回错、到不了 NIR。0（未指定）放行——外壳没声明域时 NIR 为 0，在建状态处拒 0 会拒掉这种程序；没有内核的取值由 `T11` 的参数换算拒绝并写原因，本卡只保证不越界存取 |
| 声明的划分（SDK 逐值） | SDK 头 `D3D11_SB_TESSELLATOR_PARTITIONING_*` 逐值：`UNDEFINED`(0)、`INTEGER`(1)、`POW2`(2)、`FRACTIONAL_ODD`(3)、`FRACTIONAL_EVEN`(4)、保留值（5、6），另加 255 与 `0xFFFFFFFF` | 前端落成 NIR 的 `spacing`（`gl_tess_spacing`）：整数与 2 的幂→等值(1)、奇分数→2、偶分数→3；0～3 全枚举放行，4 以上在建状态拒绝并写原因；SDK 的 `UNDEFINED`(0) 与保留值（5、6）在外壳经翻译层回错、到不了 NIR，域一路的字节码不声明划分，前端按 D3D 缺省（整数划分）发等值；归 `T11` 的是 NIR `UNSPECIFIED`(0)（外壳没声明划分时）未指定时按域取缺省的换算 |
| 声明的输出拓扑（SDK 逐值） | SDK 头 `D3D11_SB_TESSELLATOR_OUTPUT_*` 逐值：`UNDEFINED`(0)、`POINT`(1)、`LINE`(2)、`TRIANGLE_CW`(3)、`TRIANGLE_CCW`(4)、保留值（5） | 前端落成 NIR 的 `point_mode`（点模式 1）与 `ccw`（顺时针 0、逆时针 1），`LINE` 不发属性；两个落点都是 0/1 位段、没有越界取值，本卡不设边界函数，落到绘制图元与绕向的换算见[域着色器绘制](../ds-draw/design.md)的“输出拓扑与绕向” |
| 与 asahi 对照的几个数 | `PAN_TESS_MAX_SHADER_PATCH_VARYINGS` 是 32；补丁控制点上界与它同值 | 与 `agx_init_screen_caps` 报的 `max_shader_patch_varyings` 同值，两边都是 D3D11 的补丁常量寄存器数 |

枚举名与取值取自 SDK 头（`subprojects/DirectX-Headers-1.0` 的 `D3D12TokenizedProgramFormat.hpp`；WDK 的 `d3d11TokenizedProgramFormat.hpp` 是同名枚举，在最后一个具名值之后还有保留值，测试一并输入）。每个 SDK 值落到 NIR 哪个字段与取值的映射写在测试的逐组注释里。

钩子本身（`create / bind / delete_tcs_state`、`create / bind / delete_tes_state`、`set_patch_vertices`）要 pipe 上下文，本机没有能够执行细分的设备，不在单测里运行：建状态经过的那条翻译与 `tgsi_to_nir` 链由着色器侧的单测覆盖（[外壳着色器 › 测试](../../sm5/hull/testing.md)、[域着色器 › 测试](../../sm5/domain/testing.md)），两个阶段经 `src/poly` 改写后编过 panfrost v10 由 `ShaderTestHarness.c` 的 `compile_tcs_panfrost`、`compile_tes_panfrost` 覆盖。

## poly 内部指令的单元测试

`pan_tess_poly`（`src/gallium/drivers/panfrost/pan_tess_poly_test.c`）核两个阶段经 `src/poly` 改写后 poly 内部指令的落法。两个阶段各按驱动同序走一遍——外壳 `poly_nir_lower_tcs`、域 `poly_nir_lower_tes(nir, true)`，然后共用的 `panfrost_nir_lower_poly_intrinsics` 与 `panfrost_nir_lower_sysvals`（`panfrost_shader_compile` 里那两步的次序）——每层断言还剩哪几个 `*_poly` 指令名，末层断言一条不剩（`panfrost_gs_unsupported_intrinsic` 按剩下的 `*_poly` 指令判建失败，那条界线就是编译进 bifrost 前的落点）。NIR 按 poly 认的形态手工搭（`nir_lower_io` 之后的 intrinsic 形状），声明值取真实语料：外壳 4 个输出控制点（探针 `tess_cp` 的 4 控制点补丁）、整数划分级别 4、三角域（探针 `tess_winding`）。

| 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| 外壳 | `poly_nir_lower_tcs` 之后剩 `load_tess_param_buffer_poly`、`load_vertex_param_buffer_poly`、`load_vs_outputs_poly` 三条；驱动侧两层之后一条不剩 | 系统值恰两个（vertex 与 tess 参数指针），各落成 sysval UBO 的 64 位读（UBO 号 `PAN_UBO_SYSVALS`、偏移 = 槽号 × 16）；`vs_outputs` 在 poly 侧 `poly_nir_lower_sysvals` 已落成对顶点参数缓冲的读 |
| 域 | `poly_nir_lower_tes(nir, true)` 之后只剩 `load_tess_param_buffer_poly`，且 `info.stage` 已换成顶点程序（`vs.tes_poly`）；驱动侧两层之后一条不剩 | 系统值恰一个（tess 参数指针），落成 sysval UBO 的 64 位读 |

`*_poly` 内部指令的全集（`nir_intrinsics.py` 的 11 条）列在测试文件头，逐条双向核：`expect_poly_names` 先核期望的名字都在、再核没有多出来的——外壳与域改写后不该出现的 8 条（几何参数、统计地址、只读汇点、ro_to_rw、输入拓扑、select_vertex、emit_primitive、索引大小）由同一断言守着。全集与两个阶段各自的落点见[设计](design.md)的"`*_poly` 内部指令的全集与落点"一表。两个阶段改写后的整链编译（含 fork/merge 语料）由 `ShaderTestHarness.c` 覆盖；这里核驱动侧的落法，不进 bifrost。注册与 `pan_tess_caps` 同两处（启用 gallium panfrost 的档在 `src/gallium/drivers/panfrost/meson.build`，默认 x64 档在 `src/panfrost/lib/kmod/meson.build`，`not with_gallium_panfrost` 避免撞名），套件 `panfrost`。

## 外壳与域的编译函数的单元测试

`pan_tess_compile`（`src/gallium/drivers/panfrost/pan_tess_compile_test.c`）核驱动侧的三个编译函数：走 `panfrost_tcs_compile_nir`（pan_tess.h 的静态函数，编译入口 `panfrost_tcs_compile` 的 NIR 一侧，驱动与单测同一份），断言阶段与工作组宽度、输出布局与因子槽落点，末段照 `panfrost_shader_compile` 对计算程序的次序（preprocess、sysval、资源序号、纹理晚降）编过 panfrost v10（GPU 号与本板同值 0xa8670000，Mali-G610）；域的硬件变体走 `panfrost_tes_compile_nir`（编译入口 `panfrost_tes_compile` 的 NIR 一侧），三种域 × 点模式开关各编一遍，断言阶段与 `info.vs.tes_poly`、点大小写的槽、输出与 poly 内部指令、sysval，末段照图形阶段的次序（preprocess、早期纹理降低、后处理、sysval、资源序号、纹理晚降）编过 v10，并核 `info.vs.idvs`；域的软件变体走 `panfrost_tes_sw_compile_nir`（编译入口 `panfrost_tes_compile_sw` 的 NIR 一侧），三种域各一遍，断言阶段与输出形态（全局写）、行号与越界线程判断的取数、poly 内部指令与 sysval，末段按 `no_idvs` 编过 v10 并核 `info.vs.idvs` 为假。带缓存的编译入口 `panfrost_tcs_compile`、`panfrost_tes_compile`、`panfrost_tes_compile_sw` 要 pipe 上下文，本机没有能执行细分的设备，不在单测里运行。NIR 按 poly 认的形态手工搭（`nir_lower_io` 之后的 intrinsic 形态；程序没有变量，三个编译函数开头的 `nir_lower_io` 什么也不做——变量形态的 io 降低由 `compile_tcs_panfrost`、`compile_tes_panfrost` 一系用真实语料覆盖）。外壳的控制点阶段读自己的控制点、写逐顶点输出，补丁级写因子、补丁常量；外壳的声明值取真实语料：输出控制点 4（探针 `tess_cp` 的 4 控制点补丁），边界 1 与 32（D3D11 的 `D3D11_HS_MAX_OUTPUT_CONTROL_POINT_COUNT`），整数划分级别 4、三角域（探针 `tess_winding`）。域用例三种域各取三角、四边形、等值线，点模式各一遍；软件变体的三组不分点模式（poly 只在硬件变体里补点大小写）。

| 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| 阶段与工作组宽度 | 输出控制点 1、4、32 各编一遍 | 改写后 stage 是计算程序，工作组 `输出控制点数 × 1 × 1`（poly 把调用号落在组内线程号上，见[设计](design.md)的 `D11-TESS-PAN-CS`） |
| 输出布局 | 同上三个 | `per_vertex_outputs` 恰 VAR0 一位；`output_stride` = (6 + 4×补丁常量槽数 + 4×输出控制点数×逐顶点槽数) 字节（56 / 104 / 552） |
| 因子槽落点 | 8 条写 tess 参数缓冲：outer 4 条标量写、inner 2 条、补丁常量 1 条、逐顶点输出 1 条 vec4 | 折叠后每条 `store_global` 的地址常量逐槽对上[外壳着色器](../../sm5/hull/design.md)整链表：outer 落每补丁第 0～3 个 float、inner 第 4、5 个、补丁常量第 6 个、逐顶点第 10 个（第 6 + 4×补丁常量槽数）起，槽外的落点判失败 |
| 外壳的 poly 内部指令收干净 | 同上三个 | 共用的驱动侧降低后活着的 `*_poly` 恰好两个参数指针（按名字集合核，参数指针按使用点各发一条）；sysval 降低与 dce 之后一条不剩 |
| 外壳产物编过 v10 | 同上三个 | sysval 表恰两个参数指针（vertex 与 tess）；`pan_shader_compile` 编出非空二进制 |
| 域的阶段与属性 | 三角、四边形、等值线三种域 × 点模式开关，共 6 组 | 改写后 stage 是顶点程序、`info.vs.tes_poly` 为真（IDVS 的顶点着色器）；位置与 varying 两个输出槽不变 |
| 域的点大小写 | 同上 6 组 | 图元模式没有点大小写；点模式恰一条，槽号 = 其它输出占到的末端（`base + num_slots` 的最大值，4）、`num_slots` 为 1、源类型 float32（不挪槽会与位置合并、触发位宽断言） |
| 域的 poly 内部指令与 sysval | 同上 6 组 | 改写后只剩 `load_tess_param_buffer_poly`；驱动侧降低与 dce 之后一条不剩；sysval 恰一个 tess 参数指针，另两条是图形后处理加的视口缩放与偏移 |
| 域产物编过 v10 | 同上 6 组 | `pan_shader_compile` 编出非空二进制，`info.vs.idvs` 为真（按 IDVS 编） |
| 域软件变体的形态 | 三种域各一遍（`panfrost_tes_sw_compile_nir`） | 阶段是普通的顶点程序（不置 `info.vs.tes_poly`）；`store_output` 一条不剩、写顶点输出缓冲的 `store_global` 恰两条（位置与 varying）；有全局调用号的读（输出行号）与原始顶点号的读（越界线程判断） |
| 域软件变体的内部指令与 sysval | 同上 3 组 | `*_poly` 只剩 tess 与 vertex 两个参数指针，驱动侧两层之后一条不剩；sysval 恰两条（两个参数指针），没有视口缩放与偏移（输出是全局写，视口变换归几何链的 rast 段） |
| 顶点着色器软件变体的源 NIR | 只写 `SV_Position` 的顶点程序（设想的最小形态）：先克隆、再对原程序做 `pan_postprocess_nir`，另从后处理过的程序再克隆一份 | 后处理过的程序有视口缩放的读（`load_viewport_scale`）；后处理之前的克隆没有——建 CSO 时保存 `vs_sw_nir` 的位置；后处理之后的克隆仍带着它（改前接外壳那份软件变体的取法） |
| 域硬件变体的编译键 | 16 个视口槽、域不写视口号（`opt_vp16_ds`）；单视口、片段着色器读层号、noperspective 掩码 0x2 | 键经 `panfrost_vs_key_link` 填：多视口位、层号副本位与 noperspective 掩码原样进键，软件变体键与 XFB 位不置 |
| 域软件变体的产物 | 同上 3 组 | 按 `no_idvs` 编出非空二进制，`info.vs.idvs` 为假——与硬件变体那一组的断言相反，也就是键 `sw_before_gs` / `sw_before_tcs` 在编译里的作用 |

注册与 `pan_tess_poly` 同两处（启用 gallium panfrost 的档在 `src/gallium/drivers/panfrost/meson.build`，默认 x64 档在 `src/panfrost/lib/kmod/meson.build`），套件 `panfrost`。与整链的分工：`ShaderTestHarness.c` 的 `compile_tcs_panfrost`（x64t 档）拿真实语料（含 fork/merge）编过 panfrost v10 并断言工作组宽度，`compile_tes_panfrost` 拿域语料编过 v10，这里核驱动侧编译函数的产物与槽落点，两条链共用同一个 NIR 一侧函数之外的口径以 `panfrost_tcs_compile_nir`、`panfrost_tes_compile_nir`、`panfrost_tes_sw_compile_nir` 的次序为准。带缓存的三个入口（`panfrost_tcs_compile`、`panfrost_tes_compile`、`panfrost_tes_compile_sw`）与 `panfrost_gs_compile_vs_sw` 都要 pipe 上下文，不在单测里运行；给外壳供控制点的那份软件顶点变体的 NIR 形态由 `d3d10umd_shader_test --vs-sw` 的离线编译用例覆盖（公共自测 6）。逐顶点输出区上按控制点读输出（`vocp`）的槽与控制点输出的写是否同一个、写是否排在读之前，由 d3d10umd 的 `run_hs_output_cp_read_tests` 用真实字节码核（[外壳着色器 › 测试](../../sm5/hull/testing.md)）；这条测试的 NIR 是手工搭的，不含这条读。

## 按寄存器号对接与补输出写的单元测试

阶段之间按寄存器号对接（机制见[域着色器绘制 › 输出与像素输入按寄存器号对接](../ds-draw/design.md#输出与像素输入按寄存器号对接)）。真实输入取开发板与 WARP 的实测：`tess_raster` 的域把位置写在 `o0`、`TU/TV/TW` 写在 `o1.xyz`，像素把 `v0.xy` 当普通输入读，参照把位置送进 `v0`；SubD11 的域 `o0`～`o4` 是普通输出、`o5` 是位置，像素读 `v0`～`v4`。

| 用例 | 覆盖什么 | 判据 |
|---|---|---|
| `pan_tess_compile` 的 `run_tes_register_mirror_case` | `tess_raster` 的槽号；另写份 `VAR0` | `panfrost_vs_key_mirror_strip`：像素读 `v0` 时为 0、只读 `v1` 或没有像素着色器时为 0x1；按它删后，读 `v0` 时 `VAR0` 的写留下（`mask 0xf`），只读 `v1` 时删去且 `outputs_written` 清掉 `VAR0`；域自己的 `VAR1`（`mask 0x7`）都不动 |
| `pan_tess_compile` 的 `run_tes_domain_owns_register0_case` | SubD11 的槽号；另写份 `VAR5` | 删去的掩码是 0x20；`VAR0` 只有域自己那一条、`VAR5` 没有写；整条编过 v10，产物的 varying 表里 `VAR0`～`VAR4` 各一项 |
| `pan_tess_vary` | 补输出写取槽号的 `pan_nir_output_slot_end`（`src/panfrost/compiler/pan_nir_poly.h`） | SubD11 的域六条写各占一槽时末端 6；设想的 8 个裁剪距离数组排在最后、base 3、`num_slots` 2 时末端 5；常量偏移越过 `num_slots` 时按偏移算 |

前端一侧的另写表由 d3d10umd 的 `ShaderTGSI_test`（`test_register_mirrors`）用开发板落盘的两份实测字节码核：`o0` 位置、`o3` 裁剪与剔除距离，表是 0x9，流输出按寄存器 0 找到的仍是 POSITION 那一个输出。编译一层由同一单测的 `test_register_mirror_strip` 核：开发板判据的布局（`o0` 裁剪距离、`o1` 位置，另写 `VAR0` 与 `VAR1`）照 `panfrost_shader_compile` 对顶点着色器的做法编，`mirror_strip` 为 0x2 时光栅化变体删去 `VAR1`、留下 `VAR0`，为 0 时两份都留；软件变体（几何着色器与外壳之前两种键编的是同一份 NIR）两份都留。本档（`with_gallium_panfrost`）注册在 `src/gallium/drivers/panfrost/meson.build`，套件 `panfrost`。带缓存入口要 pipe 上下文，不在单测里运行。

## 内部绘制保存阶段的单元测试

`pan_blit_save`（`src/gallium/drivers/panfrost/pan_blit_save_test.c`）核 `pan_blit_save.h` 的 `pan_blitter_save_shader_stages`，即 `panfrost_blitter_save` 调用的同一个内联函数。替身仅取 u_blitter 的三处行为，逐字取自 `u_blitter.c`：建上下文时四个保存槽填占位值、恢复之前的保存检查、按屏幕能力恢复外壳与域并重置保存槽。注册在 `src/gallium/drivers/panfrost/meson.build` 的 x64 测试块（启用 gallium panfrost 的着色器单测档），默认 x64 档不注册，套件 `panfrost`：

```
meson test -C mesa\build\d11-tess-x64t pan_blit_save --print-errorlogs
` | 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| 功能等级 10_1 的进程 | 屏幕报告外壳与域（`max_instructions` 16384），进程只绑顶点着色器（dwm、`d3d11probe` 的形态） | 保存检查通过；保存与恢复的外壳、域都是 NULL；只保存顶点与几何的对比用的写法检查不通过、外壳保存槽仍是占位值 |
| 功能等级 11_0 的进程 | 外壳、域与几何着色器都绑着时做清除或读回 | 保存检查通过；恢复的是原有的外壳与域；恢复之后保存槽回到占位值，第二次内部绘制重新保存后检查仍通过；对比用的写法检查不通过 |
| 屏幕不报告外壳与域 | `max_instructions` 为 0（v10 以下或 `RK_GS=0`）；另一组仅报告几何阶段 | 两种写法检查都通过；恢复不改动外壳与域的绑定；仅报告几何阶段时几何阶段的保存同样不缺 |

真实输入取自开发板：屏幕报告外壳与域阶段之后，`dwm.exe`、`d3d11probe` 与 `fl11probe` 第一次内部拷贝都中止在 `!ctx->has_tessellation || ctx->base.saved_tcs != INVALID_PTR`。

## 本机自测

panfrost 一侧在本机不能执行细分：电脑上没有 Mali 设备，软件屏 softpipe 没有外壳与域这两个阶段。本机因此只核三件事——能够编译、离线编译的结果不变、已有行为不变。

| 项 | 判据 |
|---|---|
| 能力位与开关的边界 | `pan_tess_caps` 全过（上一节的用例组） |
| poly 内部指令的落法 | `pan_tess_poly` 全过（上一节的用例组） |
| 外壳计算程序的编译函数 | `pan_tess_compile` 的外壳用例组全过（上一节的用例组） |
| 域硬件变体的编译函数 | `pan_tess_compile` 的域用例组全过：三种域 × 点模式开关共 6 组编过 v10，点模式的点大小写落在其它输出之后、按 IDVS 编 |
| 输出按寄存器号对接 | `pan_tess_compile` 的两条另写份用例通过：像素读的寄存器留下、不读的删去，域自己的输出不动；`pan_tess_vary` 全过 |
| 域软件变体的编译函数 | `pan_tess_compile` 的软件变体用例组全过：三种域各一遍，输出改成写顶点输出缓冲、按非 IDVS 编 |
| 内部绘制保存的阶段 | `pan_blit_save` 全过（上一节的用例组） |
| ARM64 的用户态驱动 | 退出码 0、`FAILED` 行 0 条，改动与新建的文件 0 警告 |
| 离线着色器档 | `d3d10umd_shader` 与 `d3d10umd_shader_sm5` 都过，与改动前同数 |
| 桌面合成的着色器重放 | 开发板实测取到的 59 个 `.dxbc` 的 `bin_hash` 与基线逐条相同——开关打开会改能力位与着色器能力循环里放行两个阶段，非补丁绘制不能受影响 |
| 几何着色器与流输出 | 现有单测与离线编译用例结果不变（`RK_GS` 的关闭判定与 `screen->gs_enabled` 共用一条算式） |

## 开发板测试

在开发板上按[探针 › 曲面细分](../../validation/probe-tess-gs/README.md)的 `-tess` 组验，不设 `RK_UMD_ALLOW`（放行条目已被忽略）与 `RK_UMD_FL11`（缺省就报 11_1）。与本小模块直接相关的两项：

1. 开关打开时（v10 且没设 `RK_GS=0`）外壳与域能建起来：`CreateHullShader` / `CreateDomainShader` 不成，探针的整组按 SKIP 规则记 SKIP，日志里要看到是屏拒绝还是翻译拒绝。
2. `RK_GS=0` 时两个阶段的入口全部拒绝（能力位全 0、钩子为空），补丁拓扑的绘制不画并写原因，其余绘制与上一包相同。
3. 能力位打开时内部绘制不中止：热更新之后应用程序日志没有 `dwm.exe` 的事件 1000；开关不设（功能等级 10_1）时 `d3d11probe` 缺省套、`-gs`、`-fl101` 通过；开关打开时 `fl11probe -pipe`、`-sm5`、`-tess` 不以 `0xC0000409` 退出，日志里没有 `saved_tcs != INVALID_PTR` 的断言。

细分的执行结果（域、划分、输出拓扑、带索引与实例化、接几何着色器与流输出）在派发链接上之后一起验，判据在[补丁派发链](../dispatch-chain/README.md)与[域着色器绘制](../ds-draw/README.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-05 | 0.0.1105.2029 | 能力位打开后每个 D3D10/11 进程第一次内部拷贝断言失败：`dwm.exe` 崩溃（事件 1000，异常代码 `0xc0000409`，出错模块 `rk3588gpu_umd_arm64.dll`）；开关不设时 `d3d11probe` 缺省套、`-gs`、`-fl101` 中止在 `clear + staging readback`；开关打开时 `fl11probe -pipe`、`-sm5`、`-tess` 以 `0xC0000409` 退出，断言 `!ctx->has_tessellation \|
| 2026-11-07 | 30.0.1107.1908 | 未通过：开关开时两个架构 `fl11probe -tess` 都是 `pass=8 fail=6 skip=0`，没有断言；失败的六项与上一个包相同，`tess_raster` 变为 `px (0,0) ch 0: got 0x02 want 0x00`。按语义序号改号的那一版**执行到了**（两架构探针输出（驱动标准错误）各 2 行 `generic output slots renumbered (VAR1->VAR0, VAR2->VAR2)`，像素 `1 inputs`；`30-umd-tess-*.log` 是 0 行）；本机同版本 WARP 打印参照像素，确认参照按寄存器号把域的位置送到 `v0`。改为位置复制，未上板 |
| 2026-11-08 | 30.0.1108.649 | 通过：开关打开时 `fl11probe -tess` ARM64、x64 都是 `RESULT pass=14 fail=0`，缺省模式 `pass=47 fail=0`，断言 0 |
| 2026-11-23 | 30.0.1123.1710 | 通过：`fl11probe -tess` ARM64、x64 都是 `RESULT pass=14 fail=0 skip=0` |
