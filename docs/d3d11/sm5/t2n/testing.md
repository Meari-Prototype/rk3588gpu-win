# TGSI 到 NIR 的补充的测试

本文件写 `tgsi_to_nir` 补充的单元测试、开发板测试与验证记录。用例在 `d3d10umd_shader_sm5` 里，共用基座见[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`）。

## 单元测试

先按测试基座编 `-Dbuild-tests=true` 且含 panfrost 的 x64 档，再运行：

```
meson test -C mesa\build\d3d10-x64 d3d10umd_shader_sm5
```

除 `run_tess_nir_tests` 外，每个用例经 `run_chain` 经过同一条链：TGSI → `tgsi_to_nir` → `nir_validate_shader` → panfrost v10 编译 → 再次 `nir_validate_shader`。`run_tess_nir_tests` 只走 `tgsi_to_nir` 与 `nir_validate_shader`：外壳与域的整链（`poly_nir_lower_tcs`、`poly_nir_lower_tes` 与 panfrost v10 编译）不在本用例里，由[外壳](../hull/testing.md)与[域](../domain/testing.md)那两处的整链用例走。判据读 NIR 的 intrinsic、系统值与属性，不只核成败。

| 用例 | 覆盖什么 | 判据 |
|---|---|---|
| `run_cs_tests` | 线程组大小、四类线程编号、`sync` 的 16 种标志组合 | `workgroup_size` 与系统值正确；屏障的执行范围、内存范围与内存类别逐位对应标志 |
| `run_cs_tgsm_tests` | 组内共享内存的声明、读、写、原子与 32 KiB 上限 | `load_shared` / `store_shared` / `shared_atomic` / `shared_atomic_swap` 的种类与条数正确；`shared_size` 为 32768；超限回错 |
| `run_uav_tests` | 三种 UAV 的读取与写入、缓冲 SRV 的取数 | `image_load`、`image_store`、`image_size` 的槽位、格式、维度与分量数正确；图像走下标形式 |
| `run_uav_atomic_tests` | 19 条原子在四种目标上的矩阵 | `image_atomic`、`ssbo_atomic`、`shared_atomic` 与交换的条数、类型正确；比较值与写入值次序正确 |
| `run_sample_eval_tests` | 三条 `INTERP_*`、覆盖输入、提前深度测试与两个细分因子属性 | NIR 的插值模式与位置正确；覆盖输入落成系统值；提前深度标志进属性 |
| `run_pixel_value_tests` | 片元位置的像素中心：与探针 `sm5_call`、`sm5_gather` 同一份 HLSL 的语料 `call_probe_branch`、`sample_gather_po_c_pixel`，以及 `MOV OUT[0], IN[0]`（位置）的 TGSI 程序在属性两种取值 × caps 三种组合下的 6 个用例 | 把 `load_frag_coord` 换成整数像素坐标后折叠：`call_probe_branch` 在像素 (0,0) 输出 `(1, 1, 0, 1)`、在 (40,0) 输出 `(81, 2, 0, 1)`；`sample_gather_po_c_pixel` 在像素 (15,29) 的 `tg4` 坐标是 `(15.5/64, 29.5/64)`、偏移 `(1, 1)`，在 (0,0) 是 `(0.5/64, 0.5/64)`、偏移 `(0, 0)`；6 个用例的 `.xy` 差值依次是 +0.5、0、0、0、-0.5、0 |
| `run_tess_nir_tests` | 细分因子的上限与取 2 的幂；外壳的补丁输出与控制点输出数组；域的补丁输入、细分因子输入与域坐标；外壳的屏障；`TES_PRIM_MODE`、`TES_SPACING`、绕向与点模式的每个值 | 因子逐分量等于下表的值；变量是补丁级、紧凑、分量个数对；补丁输出只写一次并进 `patch_outputs_written`，`patch_inputs_read` 的位对；控制点输出按调用号写；屏障的内存范围含 `nir_var_shader_out`；`info.tess` 的域、划分、绕向与点模式逐值对；非法的域值与划分号回错且原因带取值 |

- 77 条语料中 76 条经本模块走到整链通过；`reject_double` 在翻译层按计划回错、不到 `tgsi_to_nir`；没有中止。逐条结果见[测试基座与语料](../test-corpus/testing.md)。
- 无指令的着色器在 panfrost 出 0 字节，记 `pan=empty`，不记失败。
- `nir_validate_shader` 在 `tgsi_to_nir` 之后与 panfrost 的 pass 之后各运行一次，破坏 NIR 的形状会被捕获。
- 外壳与域的字节码翻译不在本用例里（归[外壳](../hull/README.md)与[域](../domain/README.md)），`run_tess_nir_tests` 直接建 TGSI 令牌（`ureg_create`，`MESA_SHADER_TESS_CTRL` / `MESA_SHADER_TESS_EVAL`），绕过字节码翻译，只核 NIR 落地。令牌归 `ureg` 所有，先 `tgsi_to_nir` 再 `ureg_destroy`。

### 细分因子的上限与取 2 的幂

写四分量外因子，逐分量核存的常量（`run_tess_nir_tests` 的 `check_tess_factor_values`）：

| 用例 | 属性 max | pow2 | 写入 | 应得 |
|---|---|---|---|---|
| `tess_outer_max` | 4 | 关 | 1.5, 2.5, 3.5, 4.5 | 1.5, 2.5, 3.5, 4.0 |
| `tess_outer_pow2` | 没写 | 开 | 0.5, 2.5, 0.0, -1.0 | 1.0, 4.0, 0.0, 0.0 |
| `tess_outer_pow2_max4` | 4 | 开 | 5.0, 100.0, 3.0, 4.0 | 4.0, 4.0, 4.0, 4.0 |
| `tess_outer_max_oor` | 128（越界） | 关 | 100.0, 1.0, 2.0, 3.0 | 64.0, 1.0, 2.0, 3.0 |
| `tess_outer_max_low` | 0.5（越界） | 关 | 同上一行 | 同上一行 |
| `tess_inner_pow2` | 8 | 开 | -1.0, 9.5 | 0.0, 8.0（内因子只有两个分量） |
| `tess_outer_nan` | 没写 | 关 | 0.0, -1.0, NaN（位形 `0x7FC00000`）, 4.0 | 0.0, -1.0, NaN, 4.0（NaN 不被夹成 64；取值与探针 `tess_cull` 四个补丁的第 0 条外边因子相同） |

- 因子非常量时（`check_tess_factor_form`，因子取自外壳输入的第 0 个控制点），核 NIR 里有 `fmin`、`fmax`、`fexp2`、`fceil`、`flog2` 与 `bcsel`，且存的不是常量。
- `check_tcs_barrier` 核外壳的屏障带 `nir_var_shader_out`；`check_domain_inputs` 核 `info.tess` 的域是四边形、划分是奇分数、绕向顺时针、点模式置位，以及 `patch_inputs_read` 只记 PATCH3；`check_domain_properties` 把三种域、三种划分、绕向 0/1 与点模式 0/1 各输入一遍，非法的域值与划分号回错；`check_patch_input_zero` 核 PATCH0 输入放行并记进 `patch_inputs_read` 的第 0 位。

### 转换一侧的单测

`tgsi_to_nir_txd_test`（`src/gallium/auxiliary/nir/tgsi_to_nir_test.c`）用 TGSI 文本翻译，核 NIR 的形状与回错原因。多数用例经 `tgsi_to_nir_noscreen` 翻译，只核解析后的 NIR，不经屏、不做收尾优化；只在有屏时出现的路径（系统值形式的位置、域着色器输出改临时变量、`tgsi_to_nir_reason` 的缓冲区）经一个假屏走 `tgsi_to_nir_reason`，含收尾优化。假屏的能力取 panfrost 的取值：位置、正反面与点坐标是系统值，只原生给整数像素中心。随测试基座的 x64 档一起构建，`meson test` 运行。

| 用例 | 覆盖什么 | 判据 |
|---|---|---|
| `vs_relative_output` | 顶点着色器 `OUT[ADDR + 1]`，不在 TGSI 数组里 | 没有 `store_reg_indirect`；两个候选输出各一个条件写 |
| `hs_relative_output` | 外壳控制点输出的相对下标写与一条细分因子写 | 两个控制点输出各存一次、控制点下标不是常量（调用号）；因子存一次；`store_reg` 只剩写地址寄存器那一条 |
| `hs_factor_indexed_multi`、`vs_2d_output` | 带下标的多分量因子写；顶点着色器的 2D 输出写 | 回错，原因含写掩码规则与"只有外壳控制点输出带 2D 下标" |
| `hs_patch_indirect_write` | 外壳带相对下标的补丁常量写 | 回错，原因含 `indirect write to patch output 1` |
| `hs_output_cp_oob`、`hs_read_factors` | 读控制点输出的常量下标越界；合并阶段读细分因子 | 回错写 `vertex index 5 out of range (3 vertices)`；因子数组四个元素各载入一次 |
| `ps_resinfo`、`ps_indirect_resinfo`、`ps_indirect_sampleinfo`、`ps_indirect_samplepos`、`ps_indirect_sample` | `SVIEWINFO` 的越界 mip；相对下标的 `SVIEWINFO`、`SAMPLE_INFO`、`SAMPLE_POS`；相对下标取数的 t#、s# | 有 `lod >= levels` 的比较；相对下标的 `SVIEWINFO` 的 `txs` 与 `query_levels` 各带一个 `texture_offset`，`textures_used` 从基址 2 登记到 127；两条多重采样查询的 `texture_samples` 带 `texture_offset`；`textures_used` 登记到 128、`samplers_used` 登记到 16 |
| `ps_samplemask_yyyy` | `SAMPLEMASK`、`SAMPLEID` 在 `.y`、`.w` 上读 | 过 `nir_validate_shader` |
| `hs_dynamic_cp`、`ds_dynamic_cp` | 外壳与域按动态控制点下标读输入 | 一条 `load_patch_vertices_in`、两条 `umin`（夹到补丁的控制点数与数组长度） |
| `cs_membar_0x*` | `MEMBAR` 的 0 与 `TGSI_MEMBAR_*` 每一位，另加线程组同步与共享内存的组合 | 只有线程组同步位带工作组执行范围；内存类别逐位对应 |
| `ps_undeclared_sview`、`ps_sample_without_sampler`、`ps_after_failure` | 输入校验；失败原因的清空 | 回错写寄存器号与声明的最大号、写应有的寄存器文件；失败之后的一次成功翻译 `tgsi_to_nir_last_error` 为 NULL |
| `ps_tex_without_sampler`、`ps_txd_without_sampler`、`ps_txq_without_sampler`、`ps_txq_indirect_sampler` | 旧式取数与 `TXQ` 的采样器操作数是临时寄存器；`TXQ` 的采样器带相对下标 | 回错写指令号、操作码、源号与应有的 `SAMP` 文件；相对下标回错写 `TXQ on SAMP[0]` |
| `vs_generic_32`、`ps_mixed_return_types`、`ps_depth_layout_9`、`vs_input_16`、`vs_input_31`、`vs_input_32` | 声明一侧的回错与 32 个顶点输入 | 前四条原因分别写 `GENERIC has 32 slots`、采样视图的返回类型不同、`FS_DEPTH_LAYOUT` 的取值 9；`IN[16]`、`IN[31]` 翻译成功，`location` 为 `VERT_ATTRIB_GENERIC0` 加寄存器号、`driver_location` 为寄存器号；`IN[32]` 回错，原因含 `past the 32 vertex attributes` |
| `ps_pos_sample`、`ps_pos_center` | 经假屏：系统值形式的位置按采样与按像素中心插值 | 按采样时置 `uses_sample_shading`、有 `load_sample_pos`；按像素中心时两者都没有 |
| `ds_early_return` | 经假屏：域着色器写两个输出后在 `IF` 里 `RET` | 输出的存只在出口各一次（共 2 条），都不在控制流里 |
| `ps_bad_reason`、`ps_bad_truncated` | 经假屏：`tgsi_to_nir_reason` 的缓冲区 | 成功时（`ps_pos_sample`）缓冲区是空串；失败时写原因；16 字节的缓冲区截成原因的前 15 字节 |

### 驱动一侧：相对下标的尺寸与采样数查询

`pan_nir_lower_sysvals_test`（`src/gallium/drivers/panfrost/pan_nir_lower_sysvals_test.c`，`panfrost` 套件）用 NIR 构造查询，核 panfrost 的系统值降低：

| 用例 | 判据 |
|---|---|
| `constant` | 常量下标的 `txs`、`query_levels`、`texture_samples` 落到按槽号的 `TEXTURE_SIZE`、`TEXTURE_SAMPLES`，不读表 |
| 六条带动态偏移的查询（二维、二维数组、三维、立方体数组的 `txs`，二维数组的 `query_levels`，多重采样的 `texture_samples`） | 各落到 `TEXTURE_SIZE_TABLE`（id 只带维度与是否数组）或 `TEXTURE_SAMPLES_TABLE`；查询指令不剩，每条一个 `load_global_constant` |
| `mixed` | 常量下标与动态下标各一条，两种系统值都在表里；照驱动的次序编过 v10，二进制非空 |

表的取值一侧由 `pan_txs_table_test`（`src/gallium/drivers/panfrost/pan_txs_table_test.c`，`panfrost` 套件）核。一格的取值、表的填法与分配不到表时交给着色器的两项是 `pan_txs_table.h` 的纯函数，驱动的 `pan_cmdstream.c` 上传这三类系统值时调同一组函数：

| 用例 | 判据 |
|---|---|
| 没有绑定 | 视图为 `NULL`、视图没有资源时尺寸格四个分量与采样数都是 0 |
| 逐类视图 | 一维、二维、三维按起始级缩小（缩到 1 以下按 1）；数组层数取视图的层范围，不取资源的 `array_size`；立方体数组的层范围按 6 面换算成立方体数；立方体资源上的二维数组视图按面数报；`w` 是视图的 mip 级数；单采样视图的采样数是 1，4 倍视图是 4 |
| 缓冲 | 一维纹素缓冲的宽是元素数，夹到调用方给的硬件上限；缓冲上的二维图像取视图的宽高、1 级 mip |
| 每个资源目标 | `pipe_texture_target` 的每个取值各一遍，维度 1～3、数组与否：未声明的分量为 0，数组层数落在第 `dim` 个分量 |
| 表 | 3 个槽、中间一个没有绑定时条数 3、空槽全 0、不写过第 3 条；没有绑定视图时一条全 0；分配到时交表的地址与条数，分配不到时地址为 `PAN_SHADER_OOB_ADDRESS`、条数 0（查询读 0） |

## 开发板测试

功能等级缺省报 11_1（`RK_UMD_FL11=0` 退到 10_1），报 11_x 的进程会送 SM5 字节码，本模块的补充路径在那些进程里执行。上板另核 4.x 路径不变，做法见[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | 0.0.1027.1942 | 回归 0 失败；`d3d11probe` 缺省套与 `-fl101`、`-gs`、`-so` 全过；开机后 17 份用户态驱动日志里着色器翻译失败行 0 条 |
