---
id: D11-SM5-T2N
title: TGSI 到 NIR 的补充
paths:
  - mesa:src/gallium/auxiliary/nir/tgsi_to_nir.c
  - mesa:src/gallium/include/pipe/p_shader_tokens.h
  - mesa:src/gallium/auxiliary/tgsi/tgsi_strings.c
  - mesa:src/gallium/auxiliary/tgsi/tgsi_ureg.c
  - mesa:src/gallium/auxiliary/tgsi/tgsi_ureg.h
---
# TGSI 到 NIR 的补充

把 D3D 前端发出的、上游 `tgsi_to_nir` 不认的 TGSI 形式补进 `tgsi_to_nir.c`。

## 职责

- 负责：`LOAD` 与 `STORE` 在缓冲、图像与组内共享内存三种资源上落成 NIR 的载入与写入。
- 负责：`RESQ` 落成图像的尺寸查询。
- 负责：10 条 TGSI 原子落成图像、共享内存与着色器缓冲的 NIR 原子。
- 负责：`BARRIER` 与 `MEMBAR` 落成 `nir_barrier`，写明执行范围、内存范围、内存类别与获取释放语义；`MEMBAR` 只在线程组同步位上带执行范围。
- 负责：三条 `INTERP_*` 落成按质心、按采样与按偏移的插值。
- 负责：覆盖输入、提前深度测试与两个细分因子属性落成 NIR 的对应字段。
- 负责：像素着色器读位置输入时，按着色器要的像素中心与驱动原生给的像素中心补差值：D3D 要半像素中心，panfrost v6 及以后只给整数中心，`.xy` 加 0.5。
- 负责：外壳着色器写细分因子时，按 `dcl_hs_max_tessfactor` 的浮点位形夹上限；划分方式是 2 的幂时，把正的因子向上取到 2 的幂，非正的归零。
- 负责：外壳与域的补丁变量：`TESSINNER`、`TESSOUTER` 在 NIR 里是紧凑的标量数组（外 4、内 2），`PATCH` 是补丁级 vec4；外壳的控制点输出按控制点个数声明数组；域的补丁输入与域坐标（`TESSCOORD`）。
- 负责：外壳按控制点读输出（`vocp[cp][reg]`）：控制点下标落成输出变量数组上的一层下标，之后由 poly 的改写读 tess 参数缓冲的逐顶点输出区；合并阶段读分叉阶段写出的细分因子。
- 负责：输出寄存器的写：外壳的每次写直接落成输出变量上的 `store_deref`；寄存器相对下标的写在候选输出上逐个条件写，各阶段共用。
- 负责：控制点与顶点下标的夹取（几何着色器输入、外壳与域的控制点），常量下标越界回错。
- 负责：`resinfo`（`SVIEWINFO`）的越界 mip 归零；取数指令与 `resinfo`、`sampleinfo`、`samplepos` 的相对下标采样视图落成 `texture_offset`，按能落到的槽登记。
- 负责：像素位置的按采样插值（系统值形式），一分量系统值补成四分量。
- 负责：解析之前的输入校验与带取值的回错原因，失败原因按线程保存。
- 负责：图像 intrinsic 换成图像下标形式，并把取数与写入的数据类型落进 intrinsic。
- 负责：几何着色器的 `EMIT`、`ENDPRIM` 落成 `emit_vertex`、`end_primitive`，源 0 的流号落成 `stream_id`（0～3，越界回错写取值）；`active_stream_mask` 由 `nir_gather_info` 从它算。
- 不负责：生成 TGSI。操作码到 TGSI 的映射归[翻译框架](../framework/README.md)（`D11-SM5-FRAME`）与各指令组。本模块只处理已经成形的 TGSI。
- 不负责：NIR 之后的优化与 Mali 编译，归[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）。
- 不负责：采样在 NIR 的落地，归[着色器模型 4.0 与 4.1 的翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。本模块不新写采样。
- 不负责：外壳与域的字节码翻译与 DDI 入口。本模块只接住翻译器发出的 TGSI 形式。
- 现有的 `ttn_sample` 一族覆盖 13 条采样与取数指令：`SAMPLE`、`SAMPLE_B`、`SAMPLE_C`、`SAMPLE_C_LZ`、`SAMPLE_D`、`SAMPLE_L`、`SAMPLE_I`、`SAMPLE_I_MS`、`GATHER4`、`LOD`、`SVIEWINFO`、`SAMPLE_INFO`、`SAMPLE_POS`。
- 例外：`SAMPLE_C` 的指令目标不是 `TGSI_TEXTURE_UNKNOWN` 时，现有的 `ttn_sample` 按 `tg4` 处理，结果是四点的比较值，`component` 保持 0。普通 `SAMPLE_C` 的目标由 D3D 前端写成 `UNKNOWN`，仍落成 `nir_texop_tex`。
- 子程序（`BGNSUB`、`ENDSUB`、`CAL`）与接口的相对资源下标已支持，做法见[子程序](../subroutines/design.md)。外壳与域的字节码翻译不在本模块。
- 不支持：外壳的 TGSI 输出数组声明，以及标量语义与紧凑裁剪距离的控制点输出；按质心的系统值位置仍取像素中心。这些回错或写明取法，见 [design.md](design.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 内存指令 | `D11-SM5-T2N-MEM` | 三种资源上的载入、写入与尺寸查询；图像 intrinsic 换成下标形式 | `tgsi_to_nir.c` 的 `ttn_mem`、`ttn_emit_instruction` 的内存操作码组、`ttn_emit_declaration` 的 `TGSI_FILE_MEMORY` 分支、`ttn_get_src` 的资源文件表、`ttn_image_index_form` |
| 输出寄存器的写 | `D11-SM5-T2N-OUT` | 各阶段的输出写；外壳输出直接写变量；相对下标的候选条件写；细分因子与补丁常量的写 | `tgsi_to_nir.c` 的 `ttn_store_output_dst`、`ttn_store_output_reg`、`ttn_store_output_candidates`、`ttn_store_tess_level`、`ttn_store_patch_output`、`ttn_add_output_stores` |
| 资源查询与相对下标资源 | `D11-SM5-T2N-RES` | `resinfo` 的越界 mip；相对下标的采样视图与采样器的登记 | `tgsi_to_nir.c` 的 `ttn_sviewinfo`、`ttn_mark_indirect_sviews`、`ttn_mark_indirect_samplers` |
| 输入校验与回错 | `D11-SM5-T2N-CHK` | 解析之前的操作数与声明校验；回错原因；按线程保存的失败原因 | `tgsi_to_nir.c` 的 `ttn_validate_tgsi`、`ttn_check_register`、`ttn_failf`、`tgsi_to_nir_last_error`、`tgsi_to_nir_reason` |
| 原子与屏障 | `D11-SM5-T2N-ATOM` | 10 条原子落成三种目标的 NIR 原子；`BARRIER` 与 `MEMBAR` 落成屏障 | `tgsi_to_nir.c` 的 `ttn_atomic_op`、`ttn_mem` 的原子分支、`ttn_barrier`、`ttn_membar`、`TGSI_OPCODE_MEMBAR` 分支 |
| 插值、覆盖输入与属性 | `D11-SM5-T2N-INTRP` | 三条 `INTERP_*`、覆盖输入、提前深度测试、两个细分因子属性与任意输入输出范围；片元位置的像素中心；细分因子的上限与取 2 的幂；外壳与域的补丁变量、控制点数组、域坐标；外壳里覆盖输出的屏障 | `tgsi_to_nir.c` 的 `ttn_interp_deref`、`ttn_frag_coord_center`、`ttn_get_src` 的 `INTERP_SAMPLE` 源类型、`TGSI_SEMANTIC_SAMPLEMASK` 的载入与输出、`TGSI_PROPERTY_FS_EARLY_DEPTH_STENCIL`、`TGSI_PROPERTY_TCS_VERTICES_OUT` 与 `TCS_TESS_FACTOR_*`、`TES_*` 属性分支、`ttn_emit_declaration` 的补丁变量声明、`ttn_frag_position`、`ttn_vertex_index`、`ttn_load_tess_levels`、`ttn_src_for_file_and_index` 的系统值分支与输出分支（按控制点读输出）、`ttn_barrier`；`p_shader_tokens.h`、`tgsi_strings.c`、`tgsi_ureg.c`、`tgsi_ureg.h` 的增量 |

- `EMIT`、`ENDPRIM` 的流号（`ttn_emit_instruction` 的发射、切断分支）随[几何着色器 5.0 指令](../gs5/README.md)（`D11-SM5-GS5`）维护，不单列微模块。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c` | 本模块的全部 NIR 落地 |
| `mesa/src/mesa-26.0.8/src/gallium/include/pipe/p_shader_tokens.h` | 两个细分因子属性的枚举 |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_strings.c` | 两个属性的名字，顺序与枚举一致 |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_ureg.c`、`tgsi_ureg.h` | `ureg_set_any_inout_decl_range` 及其原型 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 每个微模块的触发条件、流程与约束，合入与不合入 virtio-win-mesa 增量的取舍 |
| [testing.md](testing.md) | NIR 落法的单测用例、开发板测试与验证记录 |
