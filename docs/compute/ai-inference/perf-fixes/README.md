---
id: CMP-AI-PERF
title: 计算性能修复
paths:
  - mesa:src/panfrost/compiler/bifrost/bifrost_compile.c
  - mesa:src/panfrost/compiler/pan_nir_dump.h
  - mesa:src/panfrost/compiler/pan_nir_dump.c
  - mesa:src/panfrost/compiler/pan_nir_replay.c
  - mesa:src/panfrost/compiler/bifrost/test/test-nir-replay.c
  - mesa:src/panfrost/compiler/pan_compiler.h
  - mesa:src/panfrost/compiler/bifrost/bi_ra.c
  - mesa:src/panfrost/compiler/bifrost/bi_spill_ssa.c
  - mesa:src/panfrost/compiler/bifrost/bi_repair_ssa.c
  - mesa:src/panfrost/compiler/bifrost/bi_reindex_ssa.c
  - mesa:src/panfrost/compiler/bifrost/bi_spill_check.c
  - mesa:src/panfrost/compiler/bifrost/test/test-out-of-ssa.c
  - mesa:src/panfrost/compiler/bifrost/test/test-spill-ssa.c
  - mesa:src/panfrost/compiler/bifrost/bi_iterator_schedule.c
  - mesa:src/panfrost/compiler/bifrost/bi_pressure_schedule.c
  - mesa:src/panfrost/compiler/pan_compiler.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_offline.h
  - mesa:src/panfrost/vulkan/panvk_offline.c
  - mesa:src/panfrost/vulkan/panvk_spv_to_pnir.c
  - mesa:src/panfrost/vulkan/tests/panvk_spv_to_pnir_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_precomp_info_test.c
---
# 计算性能修复

把推理基准暴露出的 Vulkan 驱动计算性能问题改掉，并记录没改的原因。

## 职责

- 负责：Mali 编译器（mesa 的 panfrost 编译器）里计算着色器的指令选择与降级规则。改的两处是子组操作：掩码是常量的 32 位 `shuffle_xor`（子组归约靠它蝶形展开）不降成逐车道的循环，直接发跨车道指令 `CLPER`；通用 shuffle 与 16 位 shuffle 按下标的形态编成 `CLPER` 加立即数车道号。子组归约的改动在开发板上验证过。
- 负责：单个派发的 GPU 时间超过系统超时（2 s）时把长派发拆成多次提交。改在 Vulkan 驱动一侧：按速率估时，估计超过 500 ms 时按线性工作组序切成多片，每片一段、每段单独一个提交包。规则见 [Vulkan 命令执行 › 计算](../../../vulkan/commands/compute/design.md)（`VK-CMD-COMP`），开关与日志行见同模块的 [reference.md](../../../vulkan/commands/compute/reference.md)。
- 负责：矩阵乘着色器的寄存器溢出。已改八处，包括逐次溢出时按循环深度与读写次数加权选溢出对象、SSA 预溢出按值的宽度存取、压力调度的读依赖，以及走进逐次溢出的着色器按五种做法各编一遍取优；八处合在一起，开发板上读提示词（`pp512`）比改动前快约 85%，生成的文本相同（开发板实测）。编译器里没有改的几处（逐次溢出时同一个块只取回一次、首次适配着色、`gemm_sg` 按下标的已知位只枚举可能的车道）按读数排了先后，收益上限与风险见 [design.md](design.md)。
- 不负责：算力、带宽与逐算子的测量方法，归板上基准与对照（`CMP-AI-BENCH`）。
- 不负责：llama.cpp 为 Mali 选择哪个着色器变体，那是框架侧的做法，本模块只记录板上测量到的差值。

llama.cpp 对没有单独调优的厂商缺省用 8 位整数点积版矩阵向量乘（MMVQ）。在本板上，关闭 MMVQ 后生成速度从 3.45 token/s 涨到 6.01 token/s；这一项属框架侧，未改（开发板实测）。

## 已知限制

- llama.cpp 为 Mali 选择的着色器变体不改：这是框架侧的选择，改框架会与上游分叉。缺省的 8 位整数点积版矩阵向量乘（MMVQ）与为 Mali 选寄存器更少的矩阵乘分块都属框架侧，本模块只记录测量到的差值。
- 推理速度不设超过 CPU 的目标：GPU 的速度以 llama.cpp 固定基准指标跟踪，基线（中位数）是 GPU `pp512` 11.07 token/s、`tg128` 3.51 token/s，CPU 8 核 `pp512` 94.97 token/s、`tg128` 15.37 token/s（开发板实测）。测法：模型 Qwen2.5-1.5B-Instruct Q4_0，llama.cpp 0.7.0 的 `llama-bench -t 8 -p 512 -n 128 -b 2048 -ub 512 -fa auto -r 5`（GPU 档加 `-ngl 99`，CPU 档加 `-ngl 0 -dev none`），GPU 固定 594 MHz，每项取 5 次采样的中位数。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bifrost_compile.c` | `bi_lower_subgroups_filter`：判定哪些子组内在指令按原规则降级（16 位与 32 位、至多 4 个 32 位字的 `shuffle` 与掩码是常量的 `shuffle_xor` 放过）；`bi_shuffle_shape` 与 `bi_emit_shuffle`：按下标形态选 `CLPER` 的车道操作与车道号；`bi_emit_intrinsic` 的 `nir_intrinsic_shuffle_xor` 分支：发 `CLPER`；`bifrost_postprocess_nir`：把过滤函数传入 `nir_lower_subgroups` |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/pan_nir_dump.h` | 着色器转储的文件格式：魔数、版本、编译输入的字段表 `PAN_NIR_DUMP_FIELDS`（写入与读入共用）、读回的结构 `struct pan_nir_dump` |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/pan_nir_dump.c` | `pan_nir_dump_dir`：读环境变量 `PAN_NIR_DUMP_DIR`，只读一次；`pan_nir_dump_serialize`：编译之前把编译输入与 NIR 写成文件内容；`pan_nir_dump_save`：按二进制散列命名写文件并追加 `index.txt`；`pan_nir_dump_read`、`pan_nir_dump_deserialize`：读回并还原 NIR；`write_def_indices`、`restore_def_indices`：存与填回 NIR 的 SSA 编号，编译结果与它有关；`pan_nir_dump_replay`：读回、重编并算散列，重放工具与单测都只调这一个函数 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/pan_nir_replay.c` | 重放工具 `pan_nir_replay`：`collect_dir` 逐层收集 `.pnir` 文件；`replay_file` 重编一个文件并写一行 CSV；`on_crash`、`resume_in_new_process`：编译器中止后另起进程处理其余文件；`finish` 写汇总行并定退出码。用法与输出见[板上基准与对照的参考](../bench/reference.md)的"重放工具 pan_nir_replay"一节 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/test/test-nir-replay.c` | 单测 `pan_nir_replay`：`build_simple_shader` 与 `build_spill_loop_shader` 造两个计算着色器，后一个在循环里同时有 80 个以上 32 位值、必然溢出；`lower_for_compile`、`test_compile_inputs` 备好编译输入；`dump_and_replay` 存转储、读回重编并核对；`check_spill_identities` 核溢出细分统计的恒等式，`check_spill_detail` 另核这个着色器特有的性质；`build_spill_loop_shader` 的第三个参数不为 0 时造出 `replay-spill-cold`（循环外另有一批只写一次、读一次的值），`check_spill_choice` 用它核逐次溢出选中的全是循环外的值；环境变量 `BIFROST_MESA_DEBUG` 含 `nossara` 时只做这两项（测试 `pan_nir_replay_nossara`）；`check_rejects` 核改坏的转储；`check_tool` 核重放工具的输出与退出码；`check_real_sample` 读入真实样本并重编，随寄存器分配规则变化的期望值集中在 `real_sample_expect` |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/test/60797e2e3a47bc64.pnir` | 单测的真实样本：llama.cpp 读提示词用的矩阵乘管线 `matmul_q4_0_q8_1_1` 的转储，由驱动的编译路径写出，文件名是造转储时二进制的散列 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/pan_compiler.h` | 溢出细分统计的字段表 `PAN_SPILL_STATS_FIELDS` 与 `struct pan_spill_stats`：结构体、`statsfull` 的 `Spill detail:` 一行、重放工具的 CSV 列与单测的比较都由这张表生成；`struct pan_compile_inputs` 的 `spill_stats`：调用者取细分计数用的输出缓冲（两项，驱动不取时为 NULL），不放在 `struct pan_shader_info` 里，以免与预编译内核产物的头部布局不一致。各项的定义见[板上基准与对照的参考](../bench/reference.md)的"溢出的细分统计"一节 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bi_ra.c` | 寄存器分配 `bi_register_allocate`；`bi_load_tl`、`bi_store_tl`：发线程栈访存并在指令上记来源（`enum bi_tl_origin`，定义在同目录的 `compiler.h`）；`bi_choose_spill_node`：分配失败后按 `enum bi_spill_rule` 的两种规则之一选溢出对象；`bi_spill_register`：把选中的值存进线程栈并在每次读之前取回，并数块内重复取回；`bi_allocate_with_spilling`：按一种规则逐次溢出直到分配成功；`bi_allocate_best_spilling`：两种规则各做一遍，留下溢出代价小的一遍；`bi_ir_state_clone`、`bi_ir_state_swap`、`bi_ir_state_free_instrs`：保存、换回与丢弃几遍之间的指令与状态（`struct bi_ir_state`，三处取优共用），`bi_ir_state_same_instrs` 判两份程序逐条相同；`bi_allocate_from_ssa`：从预溢出之后走到分配完成的一遍，`bi_register_allocate` 按"给取回起新名字"与"不起新名字"各调一次、留下溢出代价小的一遍，代价超过 `cost_limit` 时放弃；`bi_out_of_ssa`：出 SSA，`bi_propagate_phi_copy` 做 phi 的块内替换，调试构建里 `bi_check_single_register_phis` 核对 phi 只占一个寄存器，`bi_lower_memory_phis`、`bi_emit_mem_phi_copies` 把目的在线程栈里的 phi 在进入的边上取后即存；`bi_tl_access_cost`：一条线程栈访存的代价，选溢出对象与统计共用；`bi_gather_spill_stats`：分配结束后按来源与循环深度数线程栈访存，得到溢出代价与细分，带断言的构建里核对恒等式 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bi_spill_ssa.c` | SSA 预溢出 `bi_spill_ssa`；`insert_spill`、`insert_reload`、`insert_coupling_code` 给存取记来源、数到场重算；`spill_words`、`bi_index_as_mem`：存与取按值的宽度做，每个值在线程栈里按宽度占一段；`compute_w_entry_loop_header` 数循环头入口处没能留在寄存器里的值 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bi_repair_ssa.c`、`bi_reindex_ssa.c` | 回移自上游 Mesa 26.3。`bi_repair_ssa`：预溢出之后给各次取回起新名字；`repair_coalesce_new_phis`（本地加的）把新加的 phi 并掉，汇合到一起的定义共用一个名字；`bi_reindex_ssa`：把值编号压紧 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bi_spill_check.c` | 溢出代码的自检，`BIFROST_MESA_DEBUG=spillcheck` 时由 `bi_register_allocate` 调用。`bi_spill_check_begin` 给指令编号并记下操作数；`bi_spill_check_run` 把原程序与现在的程序放在一起做前向数据流分析，核对每条原指令的源所在位置的值号 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/test/test-out-of-ssa.c` | 单测 `bifrost_out_of_ssa`：phi 的块内替换、目的在线程栈里的 phi；`sim_block` 把一个块里的线程栈存取执行一遍，核边上的拷贝得到的值 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/test/test-spill-ssa.c` | 单测 `bifrost_spill_ssa`：预溢出按值的宽度存取，`bi_repair_ssa` 的三种情形（不汇合、汇合之后又读、循环里取回） |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bifrost_compile.c`（取优部分） | `bi_alloc_configs`：走进逐次溢出的着色器各编一遍的五种做法（`struct bi_alloc_config`，定义在同目录的 `compiler.h`）；`bi_alloc_configs_distinct`、`bifrost_alloc_pass_count`：按调试选项去掉实际相同的做法；`bi_pass_better`：比较两遍的线程数、溢出代价与指令数；`bi_schedule_and_allocate_best`：从调度之前的起点各编一遍、剪枝并留下最好的一遍。规则见 [design.md](design.md) 的"走进逐次溢出的着色器按几种做法各编一遍" |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bi_iterator_schedule.c`、`bi_pressure_schedule.c` | 寄存器分配之前的两步调度。`phi_src_is_simple_iterator` 的 `counters_only`：只移计数；`pressure_schedule_block` 按 `struct bi_alloc_config` 的 `pressure_excess_first`、`pressure_chain_reads` 换掉两处次序的规则；`create_dag`：访存之间的依赖 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bifrost_compile.c`（溢出统计部分） | `bi_calc_block_loop_depths`：求每个块的循环深度，选溢出对象的加权、溢出代价与细分的分档共用；`report_spill_detail`：写 `statsfull` 的 `Spill detail:` 一行；`bi_compile_variant`：把细分拷进 `pan_compile_inputs` 的 `spill_stats` 所指的缓冲 |
| `mesa/src/mesa-26.0.8/src/panfrost/compiler/pan_compiler.c` | `pan_shader_compile`：设了 `PAN_NIR_DUMP_DIR` 时在编译前后调用上面的写入函数。文件格式与日志行见[板上基准与对照的参考](../bench/reference.md)的"着色器转储"一节 |
| `mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_shader.c`、`panvk_vX_shader_variants.c`（编译函数的拆分） | `panvk_per_arch(compile_shader_variants)`（在 `panvk_vX_shader.c`，内部调 `panvk_vX_shader_variants.c` 的 `compile_shader_variants_kind`）：把一个阶段的 NIR 降低并编出各变体的二进制，不上传到设备内存；`panvk_compile_shader` 调它之后再上传。驱动与下面的转储工具共用这一个函数 |
| `mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_offline.h`、`panvk_offline.c` | 离线设备：没有 GPU 时给着色器编译路径用的一组设备对象。`panvk_per_arch(offline_init)` 按 GPU 参数填物理设备的扩展、特性与属性，用的是驱动建物理设备时的同一组函数；`panvk_per_arch(offline_stage_to_nir)` 把一个阶段的 SPIR-V 变成驱动的编译函数收到的那份 NIR（运行时的转换、驱动的预处理、NIR 序列化后读回） |
| `mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_spv_to_pnir.c` | 转储工具 `panvk_spv_to_pnir`：`note_read` 读旁注；`reflect_bindings` 按 SPIR-V 声明取绑定；`create_set_layouts` 用驱动的入口建描述符集布局；`run_note` 编一个管线并写 `pipelines.txt`；`print_device_info` 写设备信息。用法、旁注格式与拒绝原因见[板上基准与对照的参考](../bench/reference.md)的"转储工具 panvk_spv_to_pnir"一节 |
| `mesa/src/mesa-26.0.8/src/panfrost/vulkan/tests/panvk_spv_to_pnir_test.c` | 单测 `panvk_spv_to_pnir`：对内嵌的一份计算着色器运行工具，核对二进制散列、转储读回重编、被拒绝的旁注与设备信息 |
| `mesa/src/mesa-26.0.8/src/panfrost/vulkan/tests/panvk_precomp_info_test.c` | 单测 `panvk_precomp_info`：按驱动的读法读每个 v10 预编译内核的头部，核对阶段、工作组大小与二进制字节数，细分三角形域与查询结果拷贝两个内核的读数与产物文件相同；`struct pan_shader_info` 的大小变了而产物没有重新生成时不通过 |

`CLPER` 一条指令取 `lane_id ^ 掩码` 车道的值，位段与车道操作定义在 Mali 编译器的指令表 `ISA.xml` 里 `[参考: src/panfrost/compiler/bifrost/valhall/ISA.xml]`。求精细导数的代码已经用这条指令，见同文件的 `bi_clper`。

## 测试

判据分电脑与开发板两段：

- 电脑：编两档 DLL，运行 `vkcompute`、`vkgfx`、`vkmini` 三个测试程序，全过才算。着色器编译统计逐行对照——加上 `BIFROST_MESA_DEBUG=nolatsched` 时，生成用到的 13 个着色器的周期、线程数、溢出与填充应与改动前逐行相同；不带它时只有归约与 shuffle 几段不同。`bifrost_shuffle`（panfrost 套件）反汇编核 `CLPER` 与 `CSEL` 的条数、车道操作、子组大小与车道号。`pan_nir_replay`（panfrost 套件）核着色器转储写入后读回重编的二进制与统计相同、改坏的转储被拒绝；改寄存器分配前后用重放工具在同一批转储上逐个对照，步骤见 [板上基准与对照](../bench/testing.md) 的"着色器转储与电脑上的重放"。
- 开发板：`clinterop` 之外的推理基准运行 64 token，文本与改动前逐字节相同；`vkcompute` 的子组核对 1024 个线程 0 处不符；一次 16 车道的 `subgroupAdd` 归约从 297.8 ns 降到 2.95 ns（开发板实测）。推理速度的采用门槛是 5%，见 [design.md](design.md) 的"设计选择"。

推理速度按上面"已知限制"里的 llama.cpp 基线跟踪，本模块不设超过 CPU 的目标。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../../vulkan/commands/README.md)（`VK-CMD`）、[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：慢在哪里、已改的两处、没改的两项、试验后没有采用的做法、是否 Windows 特有。
