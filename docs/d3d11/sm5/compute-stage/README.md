---
id: D11-SM5-CS
title: 计算阶段与组内共享内存
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_cs.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Compute.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ComputeState.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/auxiliary/nir/tgsi_to_nir.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTestHarness.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
---
# 计算阶段与组内共享内存

把 cs_5_0 与 cs_4_0、cs_4_1 的线程组声明、四个线程编号、`sync` 与组内共享内存翻成 TGSI 计算程序，再经 `tgsi_to_nir` 进 panfrost 的离线编译。

## 职责

- 负责：cs_5_0、cs_4_0 与 cs_4_1 建成 `MESA_SHADER_COMPUTE`，其它版本的计算程序回错。cs_4_x 的指令与操作数编码都是 cs_5_0 已有的，翻译相同；DXSDK 的 NBodyGravityCS11、HDRToneMappingCS11 与 ComputeShaderSort11 只编 cs_4_0，11_0 设备上同样要收。
- 负责：`dcl_thread_group` 的三个维度、每维与总数的上限核对。
- 负责：`vThreadIDInGroup`、`vThreadGroupID`、`vThreadID`、`vThreadIDInGroupFlattened` 四个线程编号。
- 负责：`sync` 的四个标志位与它们落成的屏障范围。
- 负责：组内共享内存的声明、布局、读写与原子，含 32 KiB 上限、按声明总长申请与地址夹取。
- 不负责：`dcl_uav_*`、`u#` 与 `t#` 上的读写与原子、追加与消耗计数器，归[可读写资源的声明与读取](../uav-load/README.md)（`D11-SM5-ULOAD`）与[可读写资源的写入与原子](../uav-store-atomic/README.md)（`D11-SM5-UATOM`）。
- 不负责：计算着色器对象的建、删、绑定与派发，归[计算着色器](../../compute/README.md)（`D11-CS`）。
- 不负责：按硬件再缩小线程组上限，归[线程组上限](../../compute/group-limits/README.md)（`D11-CS-LIMIT`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 线程组、线程编号与同步 | `D11-SM5-CS-THRD` | 程序类型与阶段检查；线程组的三个维度；四个线程编号的取值（两个算出的编号在程序顶层算一次）；`sync` 的屏障与图形阶段的 `sync_uglobal` | `ShaderTGSI_cs.c` 的 `struct cs_xlate`、`cs_compute_only`、`cs_block_id`、`cs_thread_id`、`cs_dispatch_id`、`cs_group_index`、`cs_opcode_is_declaration`、`Shader_tgsi_cs_before_opcode`、`Shader_tgsi_cs_dcl_input`、`Shader_tgsi_cs_input`、`Shader_tgsi_cs_dcl_thread_group`、`Shader_tgsi_cs_sync` |
| 共享内存的声明与布局 | `D11-SM5-CS-TGSMD` | 两种声明各占多少字节、`g#` 槽与基址、总量上限、声明总长 | 同文件 `cs_tgsm_slot`、`cs_tgsm_declared`、`cs_tgsm_memory`、`Shader_tgsi_cs_dcl_tgsm`、`Shader_tgsi_cs_shared_bytes`、`Shader_tgsi_cs_tgsm_target`；`Compute.cpp` 与 `ComputeState.h` 按声明总长申请 |
| 共享内存的读写 | `D11-SM5-CS-TGSMR` | `ld_raw`、`store_raw`、`ld_structured`、`store_structured` 的地址算法、分量拆分与地址夹取 | `ShaderTGSI_uav.c` 的 `mem_resolve`、`mem_base_address`、`mem_dword_address`、`Shader_tgsi_mem_ld`、`Shader_tgsi_mem_store`（与 `u#`、`t#` 共用） |
| 共享内存的原子 | `D11-SM5-CS-TGSMA` | `g#` 上的 9 条 `atomic_*`，以及除追加与消耗之外的 10 条 `imm_atomic_*` | `ShaderTGSI_uav.c` 的 `uav_atomic_tgsi_op`、`Shader_tgsi_mem_atomic`（与 `u#` 共用） |

## 测试

- `run_cs_tests` 与 `run_cs_tgsm_tests`（`ShaderSM5_test.c`）覆盖线程编号、1024x1x1 线程组、`sync` 的 16 种标志组合、组内共享内存的读写与原子，以及回错边界。
- 语料 `cs_thread_ids`、`cs_numthreads1024`、`cs_groupshared`、`cs_tgsm_32k`、`cs_tgsm_atomics`、`cs_40_groupshared` 整链通过，panfrost 编出非空二进制。`cs_40_groupshared` 是 cs_4_0：结构化缓冲读、`u0` 结构化写、组内共享内存与 `sync_g_t`，与 NBodyGravityCS11 的 `CSMain` 同一种写法。
- `run_program_type_tests` 核 cs_4_0、cs_4_1 的空程序放行，cs 4.2 回错。
- `cs_groupshared` 与 `cs_tgsm_32k` 各有一条写 `g#` 与一条写 `u0` 的 `store_structured`。单测核 NIR 里各 1 条 `store_shared` 与 1 条 `image_store`。
- `check_compute_nir_state` 核建计算着色器时 `shared_size` 与 `static_shared_mem` 取声明总长（64、48、32、16 字节四种声明）；`cs_tgsm_clamp` 核动态地址的 `UMIN` 与立即数地址的翻译时夹取；`cs_ids_in_branch` 核两个算出的编号在第一条 `UIF` 之前算。
- 组内共享内存的用例另用合成 token 流补边界：fxc 会把只写共享内存、结果不用的代码删掉。
- 线程组大小与屏障的判据：`nir->info.workgroup_size`、屏障的执行范围与内存范围、`nir->info.shared_size` 与 panfrost 的 `wls_size`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_cs.c` | 计算阶段的翻译：线程编号、线程组、`sync`、共享内存的声明；计算阶段的翻译状态（`Shader_xlate.cs`） |
| 同目录 `ShaderTGSI_uav.c` | `g#` 与 `u#`、`t#` 共用的原始、结构化读写与原子 |
| 同目录 `Compute.cpp`、`ComputeState.h` | 建计算着色器时按声明总长设 `shared_size` 与 `static_shared_mem` |
| 同目录 `ShaderTGSI_sm5.c` | 分派 `DCL_THREAD_GROUP`、`SYNC`、`DCL_TGSM_RAW`、`DCL_TGSM_STRUCTURED`、`LD_RAW`、`STORE_RAW`、`LD_STRUCTURED`、`STORE_STRUCTURED` 与 21 条原子；按目标操作数类型在 `g#` 与 `u#`、`t#` 之间选择 |
| 同目录 `ShaderTGSI.c` | 程序类型放行 cs_4_0、cs_4_1 与 cs_5_0；`DCL_INPUT` 的计算阶段分支；四个线程编号的源操作数分支；每次翻译开始清零计算阶段状态 |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c` | `MEMBAR` 的落法；共享内存声明时写 `nir->info.shared_size`；`TGSI_FILE_MEMORY` 的读写与原子落成共享内存 intrinsic |
| 同目录 `ShaderTestHarness.c` | 计算程序的整链：`tgsi_to_nir` 之后直接进 panfrost 的计算编译 |
| 同目录 `ShaderSM5_test.c` | 线程编号、线程组、`sync`、共享内存与回错边界的用例 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：每个微模块的流程与约束，设计选择。
