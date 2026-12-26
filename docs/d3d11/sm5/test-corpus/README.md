---
id: D11-SM5-CORP
title: 测试基座与语料
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTestHarness.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTestHarness.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_corpus.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_test.c
  - mesa:meson.build
  - mesa/tests/tools/gen-sm5corpus.ps1
---
# 测试基座与语料

两个单测程序共用一条与开发板相同的翻译链，SM5 语料由 Windows SDK 的 fxc 编成字节码头文件。

## 职责

- 负责：假 `pipe_screen` 与整链。能力位、GPU ID 与 NIR 选项取 panfrost v10 的值，整链是 D3D 字节码 → TGSI → `tgsi_to_nir` → `nir_validate_shader` → panfrost v10 编译。
- 负责：SM5 的用例。按指令组核解析结果、TGSI 与 NIR 的落法，以及整链的成败。
- 负责：SM5 语料。`mesa/tests/sm5corpus/` 下 77 个 HLSL，按 `bits_*`、`call_*`、`cs_*`、`ds_*`、`gs5_*`、`hs_*`、`iface_*`、`ps_*`、`reject_*`、`sample_*`、`vs_*` 十一组覆盖 SM5 指令。另含用 fxc 生成字节码头文件的脚本与生成物 `ShaderSM5_corpus.h`。后加的六组（外壳、域、几何着色器 5.0、接口、子程序、`call_*`）都已整链通过，只剩 `reject_double` 按计划回错。
- 负责：语料期望表与子进程的运行方式。新增语料不登记期望、期望表里的名字没有对应文件，都算失败。
- 负责：离线普查工具的 SM5 部分。有文件参数时每个文件一行 `RESULT`，SM5 的行多 `model=`，计算阶段另多 `group=`。
- 不负责：翻译与解析，归[解析与操作码表](../parse/README.md)（`D11-SM5-PARSE`）与[翻译框架](../framework/README.md）（`D11-SM5-FRAME`）。本模块只调 `Shader_tgsi_translate` 与 `tgsi_to_nir`。
- 不负责：4.x 的用例与判据，归[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/sm4/README.md)（`D3D-SHD-SM4`）。
- 不负责：开发板上的判据。功能等级缺省报 11_1，报 11_x 的进程会送 SM5 字节码（`RK_UMD_FL11=0` 退到 10_1）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 假屏与结果统计 | `D11-SM5-CORP-HARN` | 建假 `pipe_screen`，统计 TGSI 与 NIR 的关键计数，取输出变量的常量值 | `ShaderTestHarness.c` 的 `init_screen`、`check_tgsi_reg`、`scan_tgsi`、`deref_is_indirect`、`scan_nir`、`nir_output_value`、`nir_output_input`、`glsl_type_size` |
| panfrost 编译 | `D11-SM5-CORP-PAN` | 按 panfrost 建着色器状态的步骤执行预处理与后处理，调 `pan_shader_compile`，记摘要与系统值 | `ShaderTestHarness.c` 的 `count_vs_input_types`、`count_fs_color_stores`、`compile_panfrost_variant_ex`、`compile_panfrost_variant`、`compile_panfrost`、`test_pan_instrs` |
| 整链与几何着色器管线 | `D11-SM5-CORP-CHAIN` | 串起翻译、`tgsi_to_nir`、校验与编译；几何着色器另经 poly 拆成几个程序 | `ShaderTestHarness.c` 的 `run_chain`、`stage_name`、`gs_classify`、`scan_gs`、`run_gs_pipeline`、`count_intrinsic_in`、`compile_gs_panfrost`、`format_gs_programs` |
| token 流构造与操作数解析 | `D11-SM5-CORP-TOK` | 用 WDK 的 `ENCODE_*` 宏拼一条指令，核操作数类型、分量选择与三种下标表示 | `ShaderSM5_test.c` 的 `test_stream_init`、`test_insn_token`、`test_dst_mask`、`test_dst_plain`、`test_src_plain`、`parse_one_insn`、`run_operand_type_tests`、`run_component_selection_tests`、`run_operand_index_tests` |
| 资源与 UAV 声明 | `D11-SM5-CORP-DECL` | 逐个值核资源维度、资源返回类型，以及 UAV 的 `glc`、计数标志与保留位 | `ShaderSM5_test.c` 的 `run_resource_tests`、`run_uav_flag_tests` |
| 声明字段与扩展记号 | `D11-SM5-CORP-DFLD` | 核 SM5 声明的专用字段、真实语料里的字段与扩展操作码记号 | `ShaderSM5_test.c` 的 `run_declaration_tests`、`run_corpus_field_tests`、`find_corpus_opcode`、`run_extended_token_tests` |
| 操作码表 | `D11-SM5-CORP-OPTAB` | 把表内每个操作码值解析一遍，核能否识别、按类别回错与只记第一条原因 | `ShaderSM5_test.c` 的 `run_opcode_table_tests`、`opcode_is_tile_feedback`、`opcode_is_second_part`、`opcode_is_debug`、`opcode_is_reserved` |
| 位运算与转换的值级用例 | `D11-SM5-CORP-BITS` | 手写 token 流运行整链，核常量折叠后的输出值 | `ShaderSM5_test.c` 的 `run_bits_tests`、`bits_put`、`bits_i_begin`、`bits_i_end`、`bits_dst`、`bits_imm`、`gen_bits_shader`、`check_bits_shader`、`fill4` |
| 双精度与调试指令回错 | `D11-SM5-CORP-REJ` | 逐条核 19 条双精度与 2 条调试指令回错，原因含名字与编号 | `ShaderSM5_test.c` 的 `run_reject_opcode_tests` |
| 采样探针 | `D11-SM5-CORP-SPRB` | 只翻译并过 `tgsi_to_nir`，统计导数、gather、取数、插值、图像与原子的落法 | `ShaderSM5_test.c` 的 `struct sample_probe`、`scan_bufinfo_tgsi`、`scan_counter_tgsi`、`probe_nir` |
| 采样用例的 token 构造 | `D11-SM5-CORP-SPTK` | 拼像素阶段的声明、取数与插值指令 | `ShaderSM5_test.c` 的 `sp_put`、`sp_i_begin`、`sp_i_end`、`sp_imm1`、`sp_imm4u`、`sp_dst_0d`、`sp_src`、`sp_dcl_resource`、`sp_dcl_sampler`、`sp_dcl_input_ps`、`sp_dcl_output`、`sp_dcl_temps`、`sp_dcl_output_depth`、`sp_finish`、`gen_bufinfo_on_texture`、`gen_gather_c_on_3d`、`gen_eval_centroid_on_temp`、`gen_two_depth_outputs`、`gen_indexed_depth_output` |
| 导数、采样与插值的用例 | `D11-SM5-CORP-SAMP` | 核两种导数、gather 的分量与偏移、三种插值位置、覆盖输入与保守深度输出 | `ShaderSM5_test.c` 的 `run_sample_eval_tests` |
| 计算阶段的用例 | `D11-SM5-CORP-CS` | 核线程组、四类线程编号、16 种 `sync` 标志与计算阶段的回错 | `ShaderSM5_test.c` 的 `cs_put`、`cs_begin`、`cs_end`、`cs_dcl_input`、`cs_dcl_temps`、`cs_dcl_thread_group`、`cs_sync`、`cs_id_src`、`cs_if_nz`、`cs_endif`、`cs_ret`、`gen_cs_thread_ids`、`gen_cs_thread_group_1024`、`gen_cs_sync`、`run_cs_tests` |
| 组内共享内存的用例 | `D11-SM5-CORP-TGSM` | 核原始与结构化声明、读写、原子、32 KiB 总量与槽位上限 | `ShaderSM5_test.c` 的 `cs_dcl_tgsm_raw`、`cs_put_tgsm_dst`、`cs_put_tgsm_dst0`、`gen_cs_tgsm_raw`、`gen_cs_tgsm_structured`、`gen_cs_tgsm_two_decls`、`gen_cs_tgsm_atomic_no_result`、`gen_cs_tgsm_atomic_result`、`run_cs_tgsm_tests` |
| 可读写资源的读取用例 | `D11-SM5-CORP-UAVRD` | 核三种 UAV 的声明与取数、缓冲 SRV 的 `txf` 与 `bufinfo`，以及坏输入回错 | `ShaderSM5_test.c` 的 `uav_prog_begin`、`uav_dcl_raw`、`uav_dcl_resource_raw`、`uav_ld_typed`、`uav_bufinfo`、`uav_output_temp`、`run_uav_tests` 的读取段 |
| 可读写资源的写入用例 | `D11-SM5-CORP-UAVWR` | 核三种写入的槽位、格式、坐标与写掩码拆分，以及坏输入回错 | `ShaderSM5_test.c` 的 `run_uav_tests` 的写入段 |
| 原子与计数器 | `D11-SM5-CORP-ATOM` | 核 19 条原子在四种目标上的矩阵、计数器的槽与增减方向 | `ShaderSM5_test.c` 的 `uav_atomic_ops`、`uav_atomic_op_index`、`scan_atomic_matrix`、`run_uav_atomic_tests` |
| 语料期望表 | `D11-SM5-CORP-EXPT` | 逐条登记 77 条语料的期望结果与原因 | `ShaderSM5_test.c` 的 `expectations`、`find_shader`、`find_expectation`、`stage_of` |
| 整链回归与单测入口 | `D11-SM5-CORP-RUN` | 每条语料起一个子进程运行整链并按期望表比对，另核只解析、程序类型放行与失败原因 | `ShaderSM5_test.c` 的 `run_parse_only_tests`、`run_corpus_child`、`read_log`、`classify_log`、`run_corpus_tests`、`run_program_type_tests`、`run_parse_error_reason_tests`、`main` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTestHarness.h` | `CHECK` 宏与 `g_failures`；`struct tgsi_stats`、`struct nir_stats`、`struct pan_result`、`struct gs_result`、`struct gs_pan_result`、`struct chain_result`；假屏、扫描、编译与整链的声明 |
| 同目录 `ShaderTestHarness.c` | 假 `pipe_screen`、TGSI 与 NIR 统计、panfrost 编译、整链与几何着色器管线 |
| 同目录 `ShaderSM5_test.c` | SM5 的用例、语料期望表、子进程的运行方式与单测入口 |
| 同目录 `ShaderSM5_corpus.h` | 生成物：77 条语料的名字、模型、入口与 32 位字数组，共 6,541 个字 |
| 同目录 `ShaderTGSI_test.c` | 离线普查工具的入口；4.x 的用例也在这一份里 |
| 同目录 `meson.build` | `d3d10umd_shader` 与 `d3d10umd_shader_sm5` 两个目标的注册与编入条件 |
| `mesa/tests/sm5corpus/` | 77 个 HLSL 源文件。第一行写 `// fxc: /T <模型> /E <入口>`，第二行写这条语料覆盖什么 |
| `mesa/tests/tools/gen-sm5corpus.ps1` | 调 fxc 生成 `ShaderSM5_corpus.h`；`-Check` 只比不写。除 HLSL 外也能收 `.dxbc`（取 DXBC 容器的 `SHEX`/`SHDR` 段），供本地复现第三方程序的字节码 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 每个微模块的触发条件与流程，整链各步的约束，设计选择 |
| [testing.md](testing.md) | 单测命令与用例组、77 条语料的当前结果、离线普查、开发板测试、验证记录 |
