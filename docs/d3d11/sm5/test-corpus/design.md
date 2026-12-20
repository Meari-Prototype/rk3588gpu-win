# 测试基座与语料的设计

本文件写测试基座与语料的工作原理、各微模块的流程与设计选择。

## 概述

D3D 的字节码在单测里经过与开发板相同的一条链：前端翻成 TGSI，`tgsi_to_nir` 落成 NIR，`nir_validate_shader` 校验，panfrost v10 编成 Mali 指令。四步都在内存里完成，不建真实设备，也不经过内核驱动。

| 环节 | 输入 | 输出 | 失败时 |
|---|---|---|---|
| 前端翻译 | 字节码的 DWORD 数组 | TGSI 令牌 | 记下第一条原因，返回空 |
| `tgsi_to_nir` | TGSI 令牌 | NIR | 记下原因，返回空 |
| panfrost v10 | NIR | Mali 指令与摘要 | 字节数为 0 |

一次整链共用四个结构，都在 `ShaderTestHarness.h` 里：

- `struct chain_result`：一次整链的全部结果，含阶段、TGSI 与 NIR 的统计、失败原因、三个输出的常量值、panfrost 的结果与几何着色器的结果。
- `struct tgsi_stats`：临时数组个数、相对下标的读写次数、立即数相对读次数，以及相对下标的临时寄存器不在数组里的次数。
- `struct nir_stats`：间接读写、输出写入、循环深度、纹理与系统值一类计数。
- `struct pan_result`：二进制字节数、TLS 大小、寄存器数、指令数、二进制摘要与系统值统计。

各微模块的配合：`HARN` 提供假屏与统计，`PAN` 做最后一步编译，`CHAIN` 按顺序调用各步。测试一侧，`TOK`、`DECL`、`DFLD`、`OPTAB` 用合成 token 流核解析结果；`BITS`、`REJ`、`SAMP`、`CS`、`TGSM`、`UAVRD`、`UAVWR`、`ATOM` 核翻译后的 NIR 与 TGSI；`SPRB` 提供只到 NIR 的探针，`SPTK` 与 `CS` 的构造函数拼手写流；`CORP` 存期望，`RUN` 运行整链回归。

依赖的原因：

- 依赖 `D11-SM5-FRAME`：整链第一步是 `ShaderTGSI.c` 的 `Shader_tgsi_translate`，失败时还要读 `dx10_shader_fatal_reason`。这两个入口不存在时整链无法实现，一条用例也无法运行。
- 依赖 `UMC-CC`：整链最后一步是 `pan_shader_compile`。编译器不可用时每条用例都停在 NIR，无法判断一条语料是否翻译成功。

## D11-SM5-CORP-PICK 语料的取舍

### 触发条件

新增或删除语料时。

### 规则

- 语料按指令形状收，不按程序收。同一形状只留一份，用自写的 HLSL 写出这个形状。
- 仓库不收录第三方程序的着色器字节码。生成脚本仍能收 `.dxbc`（取 DXBC 容器的 `SHEX`/`SHDR` 段，原始记号直接用），供本地复现时临时使用；提交进仓库的只有自写 HLSL。
- 取回第三方程序的字节码是为了查明它用了哪个形状。形状查明之后，按该形状写一份 HLSL 覆盖同一条路径，原件不留在仓库。

### 原因

- 本驱动要开源，第三方程序的着色器字节码不能再分发。因此查形状时可以用取回的字节码，入库前删掉，用自写的 HLSL 替换。
- 只有自写 HLSL 时，形状与取值范围都由本仓库决定，语料可以随翻译器一起评审。

### 算术指令写深度输出的两条

`ps_depth_div` 与 `ps_depth_dot` 覆盖的是"写深度输出的指令不是 `mov`"这一条路径：翻译器把目的改成 `POSITION.z`、源取 `.x`，除 `mov` 以外的操作码记一次警告后仍按表翻译，因此这类形状必须有用例，否则这条路径只在第三方程序上才会被走到。

| 语料 | fxc 编出的指令 | 覆盖什么 |
|---|---|---|
| `ps_depth_div` | `div oDepth, v1.z, v1.w` | 除法写深度输出；与取回的程序同一形状 |
| `ps_depth_dot` | `dp3_sat oDepth, v1.xyzx, v2.xyzx` | 点积读源的全部分量、饱和照原指令 |

## D11-SM5-CORP-HARN 假屏与结果统计

### 触发条件

单测程序启动时调一次 `init_screen`；每次整链在翻译之后调 `scan_tgsi`，在 `tgsi_to_nir` 之后调 `scan_nir`。

### 流程

1. `init_screen` 只填 `tgsi_to_nir` 会读的字段：三个 `fs_*_is_sysval`、计算阶段以内各阶段的 `shader_caps.integers`，以及 `nir_options`。`nir_options` 取 `pan_get_nir_shader_compiler_options(10)`。
2. `scan_tgsi` 先按声明记下含 `ArrayID` 的临时数组区间，再逐条指令核相对下标的临时寄存器是否落在这些区间里。不在区间里时累加 `bad_temp_ind`。
3. `scan_nir` 按函数与基本块遍历，统计间接 load/store、输出写入、输入读取、循环深度与 `continue`，以及纹理、插值、图像、屏障、共享内存一类计数。
4. `nir_output_value` 取输出变量上一次 `store_deref` 的值，常量折叠后返回四个分量。`nir_output_input` 判这个值是否直接来自某个输入的整体读，是则返回该输入的位置。
5. `glsl_type_size` 按 GLSL 类型返回字节数，供 `nir_lower_io` 使用。

### 约束

- 假屏只有 `pipe_screen` 的字段，没有 `create_*` 钩子。整链不建真实设备，单测在没装驱动的电脑上也能运行。
- `bad_temp_ind` 是 4.x 修过的缺陷的判据：相对寻址的临时寄存器不在含 `ArrayID` 的数组里时，`tgsi_to_nir` 会读到别的寄存器，见[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。

## D11-SM5-CORP-PAN panfrost 编译

### 触发条件

整链在 `tgsi_to_nir` 之后，图形阶段调 `compile_panfrost`，计算阶段调 `compile_panfrost_variant`。

### 流程

1. 像素阶段写 `FRAG_RESULT_COLOR` 时先调 `nir_lower_fragcolor`，按是否双源混合取 1 或 8。
2. 依次调 `pan_preprocess_nir`、`pan_nir_lower_texture_early` 与 `nir_lower_io`。
3. 顶点阶段在 postprocess 之前克隆一份软件变体（`panfrost_gs_vs_sw_nir`），两份各自 postprocess 与编译。
4. 调 `pan_postprocess_nir` 与 `panfrost_nir_retype_tgsi_vs_inputs`。
5. `compile_panfrost_variant_ex` 再克隆一份，按阶段补字段：像素阶段填 `fixed_varying_mask`，双源混合时调 `panfrost_nir_lower_tgsi_dual_src`；顶点阶段填 `no_idvs`，有流输出时补三步流输出处理；计算阶段补预处理与后处理。
6. `panfrost_nir_lower_sysvals` 之后，逐个系统值调 `panfrost_sysval_dirty_flags` 查表。表里没有的类型计入 `sysvals_unknown`。
7. 调 `panfrost_nir_lower_res_indices`、`pan_nir_lower_texture_late`，再调 `pan_shader_compile`。
8. 结果记字节数、TLS 大小、寄存器数、指令数与二进制摘要。摘要经 `_mesa_sha1_compute` 计算，这版 mesa 里实际是 BLAKE3。

### 约束

- `first_ubo_is_default_ubo` 未置时直接返回 false 并写一行提示。原样调下去会在 `pan_shader_compile` 的断言处终止进程。
- `sysvals_unknown` 不为 0 时整链记一次 `CHECK` 失败。板上同一个系统值会让进程中止。

## D11-SM5-CORP-CHAIN 整链与几何着色器管线

### 触发条件

每条用例、每条语料各调一次 `run_chain`，传入名字与字节码数组。

### 流程

1. 从第一个 DWORD 取阶段，调 `Shader_tgsi_translate`。返回空时记 `xlate_failed` 与 `dx10_shader_fatal_reason()`，整链结束。
2. `scan_tgsi` 之后调 `tgsi_to_nir`。返回空时记 `nir_failed` 与 `tgsi_to_nir_last_error()`，整链结束。
3. `nir_validate_shader` 与 `scan_nir`。像素阶段与顶点阶段另取三个输出的常量值与来源。
4. 计算阶段输出线程组、屏障条数与内存范围，再调 `compile_panfrost_variant`。
5. 几何阶段先 `scan_gs` 记语义，再 `run_gs_pipeline` 执行通用处理，然后 `compile_gs_panfrost` 经 poly 拆成几个程序，`format_gs_programs` 拼出每个程序的一行。通用处理那一段的两步由 `pan_gs.c` 的 `panfrost_gs_prepare_nir` 与 `panfrost_gs_lower_nir` 提供。
6. 其余阶段调 `compile_panfrost`。顶点阶段按 `g_vs_sw` 另编一份软件变体。
7. 编完再调一次 `nir_validate_shader`，确认后处理没有破坏 NIR。

### 约束

- 整链只在失败处返回，不抛出异常。失败原因一律写进 `struct chain_result`。
- 几何阶段的成功判据含四条：没有剩下的 `emit`、流号都是 0、有 `emit` 时生成了计数形式、读了输入时生成了逐顶点读。

## D11-SM5-CORP-TOK token 流构造与操作数解析

### 触发条件

`run_operand_type_tests`、`run_component_selection_tests` 与 `run_operand_index_tests` 各拼一条 `mov` 指令，再调 `Shader_parse_opcode`。

### 流程

1. `test_stream_init` 写版本记号与总长，`test_insn_token` 写指令头。
2. 三个操作数构造函数各写一种形状：4 分量含写掩码、0 或 1 分量、4 分量无 swizzle。
3. `parse_one_insn` 解析这一条，返回 `Shader_parse_opcode` 的结果。
4. 操作数类型从 0 到 `D3D11_SB_OPERAND_TYPE_CYCLE_COUNTER` 各当一次目的操作数，逐个核类型、分量数、选择方式、下标维度与表示、扩展位与最小精度。
5. 分量选择核四种写法：写掩码、swizzle、select-1、1 分量与 0 分量；另核 4 分量立即数。
6. 下标核三种表示：立即数 32 位、相对、立即数加相对。64 位表示记原因并置 `unsupported`。

### 约束

- 一次解析只留第一条原因，后续失败不覆盖。
- 每条解析完都调 `Shader_opcode_free`，立即数常量缓冲声明复制出来的数据随之释放。

## D11-SM5-CORP-DECL 资源与 UAV 声明

### 触发条件

`run_resource_tests` 与 `run_uav_flag_tests` 各拼一条声明指令。

### 流程

1. 资源维度 0 到 31 各来一次。1 到 12 识别，0 与 13 以上记原因并置 `unsupported`。
2. 资源返回类型 0 到 15 各来一次：1 到 7 与 9 识别，0、8、10 到 15 回错。四个分量各自存进解析结果。
3. 有类型、原始与结构化 UAV 各来一遍，标志取四种组合：无、`glc`、保留位 17、保留位 23。
4. 逐个核 `dcl_uav_counter`、`dcl_structured_stride` 与保留位的回错。

### 约束

- 保留位与 `glc`、计数标志分开判。保留位非零时回错，不静默通过。

## D11-SM5-CORP-DFLD 声明字段与扩展记号

### 触发条件

读到 `dcl_thread_group`、`dcl_global_flags`、`dcl_tgsm_*`、`dcl_output` 的 SM5 形态，或读到有扩展记号的指令时。

### 流程

1. 8 个全局标志位各来一次，逐个核解析结果里的对应字段。
2. 核 `dcl_thread_group` 的三维，以及 `dcl_tgsm_*` 的字节数与结构步长。
3. `run_corpus_field_tests` 用 `find_corpus_opcode` 从真实语料里取声明，核线程组 8,4,2、UAV 计数标志、TGSM 大小、覆盖输入、`oDepthGE` 与双精度标志。
4. `run_extended_token_tests` 核 `ld` 的三个扩展记号与立即数偏移 (1, −1, 0)，再核 `dcl_global_flags` 里的两个双精度位。

### 约束

- 手写流与真实语料核的是同一套解析字段。两边不一致时至少一边失败，不会同时通过。

## D11-SM5-CORP-OPTAB 操作码表

### 触发条件

`run_opcode_table_tests` 从 0 遍历到表尾，每个值拼一条流解析一次。

### 流程

1. 表内的值必须解析成功；第二部分的项（外壳、域、几何着色器 5.0 的流与接口、GS 实例数）按类别回错。
2. 表外的值（`D3D10_SB_NUM_OPCODES`、加 1、300、2047）必须回错，原因含编号。
3. 保留项只记原因、不置 `unsupported`，由翻译层回错。
4. `abort` 与 `debug_break` 按名字与编号回错。
5. 一条流里放两条坏指令时，只核第一条原因。

### 约束

- 表尾取 WDK 头 `d3d11TokenizedProgramFormat.hpp` 的 `D3D10_SB_NUM_OPCODES`。测试核它为 236，头文件升级后这条先报。

## D11-SM5-CORP-BITS 位运算与转换的值级用例

### 触发条件

`run_bits_tests` 逐条拼一个只有一条指令的像素着色器，运行整链。

### 流程

1. `gen_bits_shader` 写版本、`dcl_output`、`dcl_temps`、目标指令与 `ret`，末尾回填总长。
2. `check_bits_shader` 运行整链，核 `o0`（必要时 `o1`）在 `tgsi_to_nir` 之后折成的常量，四个分量逐个比。
3. 用例覆盖 `countbits`、`bfrev`、`firstbit_hi/lo/shi`、`ubfe`、`ibfe`、`bfi`、`swapc`、`uaddc`、`usubb`、`f16tof32`、`f32tof16`、`rcp` 与 `msad`。
4. 边界取值含位宽 0、偏移 32 及以上、负数与次正规数。

### 约束

- fxc 不一定发出位宽 0、偏移 32 及以上这类形状。因此，这一组用手写流。真实语料的值级覆盖在 `bits_*` 四条。

## D11-SM5-CORP-REJ 双精度与调试指令回错

### 触发条件

`run_reject_opcode_tests` 逐条拼一条双精度或调试指令。

### 流程

1. 19 条双精度指令与 `abort`、`debug_break` 各拼一条流，操作数个数照解析表。
2. 每条核三件事：翻译返回空、原因里有操作码名、原因里有括号包住的编号。

### 约束

- Mali-G610 没有 FP64，双精度指令一律回错，不做降级翻译。

## D11-SM5-CORP-SPRB 采样探针

### 触发条件

需要核翻译结果而不只看成败时，调 `probe_nir`。

### 流程

1. `probe_nir` 只调 `Shader_tgsi_translate` 与 `tgsi_to_nir`，不经过 panfrost。
2. `scan_bufinfo_tgsi` 从 TGSI 记号里取 `SVIEWINFO` 之后的那条指令与立即数。原始缓冲的换算是 `UMUL 4`，结构化的是 `UDIV` 步长除以 4。
3. `scan_counter_tgsi` 从 TGSI 取 `ATOMUADD` 的缓冲槽、增减量与返回值的形状。
4. `struct sample_probe` 按类别记计数、槽位、格式、维度与常量坐标。

### 约束

- 探针只读 NIR 与 TGSI，不改着色器，也不编译。

## D11-SM5-CORP-SPTK 采样用例的 token 构造

### 触发条件

`run_sample_eval_tests` 要拼语料里没有的形状时，用这一组的构造函数。

### 流程

1. `sp_put`、`sp_i_begin`、`sp_i_end` 拼指令并在末尾回填长度。
2. `sp_dcl_resource`、`sp_dcl_sampler`、`sp_dcl_input_ps`、`sp_dcl_output`、`sp_dcl_output_depth`、`sp_dcl_temps` 拼声明。
3. `sp_imm1`、`sp_imm4u`、`sp_src`、`sp_dst`、`sp_dst_0d` 拼操作数。`sp_dst_0d` 用于 0 分量的目的，例如两个深度输出。
4. `gen_bufinfo_on_texture`、`gen_gather_c_on_3d`、`gen_eval_centroid_on_temp`、`gen_two_depth_outputs`、`gen_indexed_depth_output` 各拼一条完整的非法或边界用例。
5. `sp_finish` 回填总长并补 `ret`。

### 约束

- 手写流只补语料里没有的非法与边界形状。正常形状一律用真实语料，判据落在语料上。

## D11-SM5-CORP-SAMP 导数、采样与插值的用例

### 触发条件

`run_sample_eval_tests` 逐条取语料或拼手写流。

### 流程

1. 导数：`sample_deriv` 的粗、细两种，核 NIR 的 intrinsic 名字与条数。假屏的 `nir_options` 含 `scalarize_ddx`，2 分量的导数各拆成两条。
2. gather：比较值、分量选择、立即数偏移与寄存器偏移分别核。偏移来源分两种，立即数经扩展记号，寄存器取自 `TEXCOORD` 输入。
3. 取数偏移：`sample_load_offset` 核 `txf` 的偏移来源与常量值。
4. 插值：质心、采样位置与 1/16 像素的 snapped 偏移各核一次，含偏移来自寄存器的形态。
5. 覆盖输入核 `load_sample_mask_in`；`oDepthGE` 与 `oDepthLE` 核深度布局；`forceEarlyDepthStencil` 核提前深度标志。

### 约束

- 导数与采样不能常量折叠。因此，这一组核 NIR 与 TGSI 的落法，不核输出值。

## D11-SM5-CORP-CS 计算阶段的用例

### 触发条件

`run_cs_tests` 逐条取语料或拼手写流。

### 流程

1. `cs_begin`、`cs_end`、`cs_put` 拼计算程序；`cs_dcl_input`、`cs_dcl_temps`、`cs_dcl_thread_group`、`cs_sync`、`cs_if_nz`、`cs_endif`、`cs_ret` 拼声明与流控。
2. 线程编号：手写流核四类编号的 NIR 系统值与 panfrost 编过，`cs_id_src` 决定取哪一类；`cs_thread_ids` 语料核算式落在 `imul`、`iadd` 与 `ishl` 上。
3. 线程组：手写的 8,4,2 与 `cs_numthreads1024` 各核一次 `workgroup_size`。
4. 同步：16 种标志组合逐条核屏障的执行范围、内存范围与内存类别。
5. 回错：`cs_4_0`、线程组超限与非法输入各核一次原因。

### 约束

- 线程编号与 `sync` 用手写流。语料的第一条拦路在 UAV 声明，真实语料的整链覆盖在 `UAVRD`、`UAVWR` 与 `ATOM`。

## D11-SM5-CORP-TGSM 组内共享内存的用例

### 触发条件

`run_cs_tgsm_tests` 逐条拼含 `g#` 的计算程序。

### 流程

1. `cs_dcl_tgsm_raw` 拼原始声明，`sp_dcl_tgsm_structured` 拼结构化声明。
2. `cs_put_tgsm_dst` 与 `cs_put_tgsm_dst0` 拼读写的目的操作数。
3. 原始声明核 `load_shared`、`store_shared` 与常量字节偏移。
4. 结构化声明核步长换算后的字下标。
5. 原子：有返回值与无返回值各一遍，核 `shared_atomic` 与 `shared_atomic_swap` 的条数。
6. 总量核 32 KiB 上限与槽位上限；两次声明核 `shared_size` 的累加。

### 约束

- 32 KiB 是 Mali-G610 的上限。`shared_size` 与 panfrost 的 `wls_size` 都按这个上限核。

## D11-SM5-CORP-UAVRD 可读写资源的读取用例

### 触发条件

`run_uav_tests` 的前半，逐条取语料或拼手写流。

### 流程

1. 有类型 UAV：`ps_uav_read` 的一条 `ld_uav_typed` 核 `image_loads`、槽位、格式与维度。
2. 原始与结构化：`ps_uav_raw_read` 的 `ld_raw`、`ld_structured` 与 `bufinfo` 核字下标与 `SVIEWINFO` 之后的换算。
3. 缓冲 SRV：`vs_buffers` 在顶点阶段经缓冲采样视图的 `txf` 取数；`vs_bufinfo` 核两条 `txs` 与两种换算。
4. 手写流补四种形状：步长 8、`yzwx` 取数的字下标、`glc` 标志、计数标志。
5. 回错核六种：顶点阶段读 UAV、未声明的槽位、越界槽位、步长不是 4 的倍数、资源类型与指令不符、`bufinfo` 用在纹理 UAV 上。

### 约束

- 外壳与域阶段没有图像槽，读 UAV 一律回错；顶点与几何阶段从 11_1 起放行（`vs_uav_read`、`gs_uav_read` 用例）。原因里写阶段与槽位。

## D11-SM5-CORP-UAVWR 可读写资源的写入用例

### 触发条件

`run_uav_tests` 的后半，逐条取语料或拼手写流。

### 流程

1. `ps_uav_write` 与 `cs_rwtexture` 的有类型写入核 `image_store` 的条数、槽位、格式与维度。
2. `cs_raw_buffer` 的 `store_raw` 核写掩码按 32 位字拆成的条数。
3. 结构化写入核步长换算，四个分量逐字写成四条。
4. 手写流补两种形状：写掩码 `.xy` 的原始写入，含 `glc` 与计数标志的写入。
5. 回错核六种：写 `t#`、种类不符、掩码有空洞、有类型掩码不是 `.xyzw`、写原始 UAV 用有类型指令、写未声明的槽位。

### 约束

- 写掩码只允许无空隙的 `.x`、`.xy`、`.xyz`、`.xyzw`。有空隙时回错，不按原样写入。

## D11-SM5-CORP-ATOM 原子与计数器

### 触发条件

`run_uav_atomic_tests` 逐条取语料或拼手写流。

### 流程

1. 9 条 `atomic_*` 与 10 条 `imm_atomic_*` 在四种目标上组成矩阵：有类型、原始、结构化与组内共享内存。语料覆盖一部分，手写流补剩下的格子。
2. `scan_atomic_matrix` 解析每条原子的目标种类，与 NIR 的 `image_atomic`、`ssbo_atomic`、`shared_atomic` 计数逐项对。
3. `cmpxchg` 核比较值与写入值的次序。
4. 计数器：`imm_atomic_alloc` 与 `imm_atomic_consume` 核着色器缓冲槽、增减方向与返回值的形状。`consume` 的新值由 `UADD` 加 `~0u` 得到。
5. 回错核七种，含在 SRV 上做原子与在错误的目标上做原子。

### 约束

- 计数器落在着色器缓冲槽，不在图像槽。槽位上限与图像槽分开核。

## D11-SM5-CORP-EXPT 语料期望表

### 触发条件

每条语料运行之前与之后，`run_corpus_tests` 调 `find_expectation`。

### 流程

1. `expectations` 按文件名排序，每条记四件事：名字、类别、要核的子串、当前结果的原因。
2. 类别有三种：整链通过、回错、中止。回错要核原因里的子串，中止要核断言行里的原因。
3. `find_shader` 在 `SM5_CORPUS_COUNT` 项里按名字找语料，`find_expectation` 按名字找期望。
4. `stage_of` 从模型名取阶段，只用于输出；`hs_`、`ds_` 与其余阶段一样有名字。

### 约束

- 语料改名或删掉时表必须跟着改。期望表里多出来的名字在开始前就报失败。
- 每条的"当前结果的原因"是这一版翻译器的实际结果，不是目标结果。期望表随翻译结果一起更新；语料先有覆盖，后面的翻译有回归判据。

## D11-SM5-CORP-RUN 整链回归与单测入口

### 触发条件

`main` 无参数时运行全部用例；有 `--corpus <名字>` 时是子进程模式，只运行一条语料。

### 流程

1. `main` 先关掉 WER 与 abort 对话框，断言失败直接以退出码 3 结束。
2. 子进程模式调 `run_corpus_child`：把输出重定向到日志，运行整链，写一行 `CORPUS-RESULT`。
3. `run_corpus_tests` 为每条语料起一个子进程，用 `read_log` 读回日志，`classify_log` 分成四种：通过、回错、中止、崩溃。
4. 按期望表比对。类别或原因不符时输出文件名、阶段与原因，并累加 `unexpected`。
5. `run_parse_only_tests` 只解析每条语料到末尾，核游标停在末尾。解析原因为空的是干净解析；原因非空时要求这条语料在期望表里是非通过，且原因含 `unsupported opcode`。77 条都解析到底；判据要求解析干净，出现未登记的解析错误即失败。
6. `run_program_type_tests` 核外壳、域与 `cs_4_0` 回错，原因里有阶段名。
7. `run_parse_error_reason_tests` 核解析原因并进翻译原因，且函数返回后仍可读。
8. 末尾输出 `PASSED` 或 `FAILED` 与失败数，失败数不为 0 时退出码为 1。

### 约束

- 每条语料起一个子进程，代价是每条多一次进程启动。换来的是断言中止只影响那一条，父进程仍能按断言行分类。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 假屏只填 `tgsi_to_nir` 会读的字段 | 单测在电脑上运行，不加载驱动，也不建真实设备。填全 `pipe_screen` 会引入设备与内核的依赖，测试在没装驱动的电脑上无法运行。因此只填能力位与 `nir_options`，整链仍然能到 `pan_shader_compile`。 | 建真实 panfrost 设备 | `init_screen` |
| 两个单测程序共用一份基座 | 两份假屏与两条整链会各自演化，同一个着色器在两个程序里的结果可能不同。因此假屏、整链与结果结构放进 `ShaderTestHarness.c`，用例与判据留在各自的 `*_test.c`。 | 每个程序各留一份 | `ShaderTestHarness.h` 的文件头注释 |
| 每条语料起一个子进程 | 解析器与翻译器遇到不支持的形态会断言中止，进程以退出码 3 结束。子进程隔离后，一条语料的中止不会影响整轮测试，父进程还能从日志里取断言行分类。代价：每条语料多一次进程启动。 | 在同一进程里运行完全部语料 | `run_corpus_tests`、`classify_log` |
| 期望表逐条登记，缺一条就失败 | 语料改名、删掉或新增时，没有期望的语料会静默通过。因此开始前核表里的每个名字都有对应文件，运行完再核每条语料都有期望。 | 只核有期望的语料 | `run_corpus_tests` 的两处核对 |
| 语料由 fxc 编成头文件并提交进 git | 单测只读 `ShaderSM5_corpus.h`，不读 HLSL，也不要求本机装 fxc。生成按文件名排序、数字格式固定，连续运行两次逐字节相同，`-Check` 能在提交前发现头文件过期。 | 单测启动时调 fxc | `gen-sm5corpus.ps1` |
| fxc 发不出的形状用手写 token 流补 | 位宽 0、偏移 32 及以上、多目的、越界槽位这类形状，fxc 不一定发出。因此用 WDK 的 `ENCODE_*` 宏拼流，正常形状仍用真实语料。 | 只用语料 | `run_bits_tests` 上方的注释 |
| 期望表按实际结果登记 | 期望表写当前翻译器的实际结果，不是目标结果；翻译能力变化时同步改表，使每条语料都有回归判据。 | 等翻译做完再加语料 | `ShaderSM5_test.c` 的 `expectations` |
| `model=` 与 `group=` 只在 SM5 与计算阶段加 | 4.x 的 `RESULT` 行要与 59 个 dwm 着色器的基线逐字节相同。字段只在模型主版本为 5 及以上时加，SM4 的行不变。 | 所有阶段都加字段 | `ShaderTGSI_test.c` 的 `RESULT` 行 |
