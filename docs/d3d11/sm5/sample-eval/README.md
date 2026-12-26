---
id: D11-SM5-SAMP
title: 采样、导数与插值
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_priv.h
  - mesa:src/gallium/auxiliary/nir/tgsi_to_nir.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
---
# 采样、导数与插值

把 SM 5.0 的粗细导数、`gather4` 的三个变体、有类型缓冲的尺寸、三种 `eval_*` 插值、覆盖输入与保守深度输出翻成 TGSI。

## 职责

- 负责：`deriv_rtx_coarse`、`deriv_rtx_fine`、`deriv_rty_coarse`、`deriv_rty_fine` 四条导数。
- 负责：`gather4_c`、`gather4_po`、`gather4_po_c`，含比较值与寄存器偏移。读哪个通道由采样器操作数的 swizzle 决定，覆盖红、绿、蓝、透明四个通道。
- 负责：`eval_centroid`、`eval_sample_index`、`eval_snapped` 三种插值位置。
- 负责：有类型缓冲 SRV 的 `bufinfo`。
- 负责：`vCoverage` 覆盖输入、`oDepthGE`、`oDepthLE` 保守深度输出，以及 `[earlydepthstencil]`。
- 不负责：`sample` 一族、`ld`、`resinfo` 与 4.1 的 `lod`、`gather4`、`sampleinfo`、`samplepos`。这些在 4.x 已实现并上板，见[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。
- 不负责：原始与结构化缓冲 SRV 的 `bufinfo`、UAV 的尺寸，归[可读写资源的声明与读取](../uav-load/README.md)（`D11-SM5-ULOAD`）。
- 不负责：采样器对象与采样状态的绑定，归[管线状态](../../../d3d-umd/pipeline/state/README.md)（`D3D-PIPE-STATE`）。本模块只决定发出哪条纹理指令。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 导数与属性插值 | `D11-SM5-SAMP-DERIV` | 四条导数；三条 `eval_*` 的输入检查与偏移换算 | `ShaderTGSI_sm5.c` 的 `emit_deriv`、`sm5_eval_input_operand`、`emit_eval_centroid`、`emit_eval_sample_index`、`emit_eval_snapped` |
| 四点收集与缓冲尺寸 | `D11-SM5-SAMP-GATH` | `gather4` 三变体的源顺序、阴影目标与偏移；有类型缓冲的 `bufinfo` | 同文件 `emit_gather4`、`emit_bufinfo`、`sm5_gather_target_supported`、`sm5_shadow_texture_target` |
| 覆盖输入与深度输出 | `D11-SM5-SAMP-COVDP` | 覆盖输入的声明与读取；三种深度输出互斥；提前深度标志 | `ShaderTGSI.c` 的 `get_sample_mask`、`is_depth_output_type`、`dcl_ps_input` 的覆盖输入分支、`DCL_OUTPUT` 的深度分支、`DCL_GLOBAL_FLAGS` 的提前深度分支 |

## 回错边界

| 来源 | 条件 | 原因原文的写法 |
|---|---|---|
| `bufinfo` | 资源操作数不是 SRV 也不是 UAV | `bufinfo on operand type 2: only buffer SRVs and buffer UAVs are translated` |
| `bufinfo` | SRV 不是缓冲 | `bufinfo on resource 0: only buffers are translated yet (texture target 2)` |
| `gather4*` | 资源不是 2D、2D 数组、立方体或立方体数组 | `D3D11_SB_OPCODE_GATHER4_C: texture target 3 of resource 0 is not supported` |
| `eval_*` | 源 0 不是已声明、下标为立即数的像素输入寄存器 | `<操作码名>: source 0 is not a declared pixel shader input register with an immediate index` |
| 深度输出 | 声明第二种深度输出 | `more than one depth output declared ...` |
| 深度输出 | 声明或写操作数带下标 | `depth output declared with index dimension <n>` |

- 以上都只记第一条原因，着色器最后整条作废。不断言，不中止进程。
- 声明处回错后，写该输出的指令再回错一次并返回临时寄存器，最终原因保留声明处那一条。
- 资源号越过 `SHADER_MAX_RESOURCES` 时回错，不越界读 `sx->resources`。

## 测试

- `run_sample_eval_tests`（`ShaderSM5_test.c`）共 20 个用例：15 条 fxc 语料核 NIR 并运行 panfrost 编译，5 条手写的回错边界。
- NIR 判据：四条导数 intrinsic 的条数；`nir_texop_tg4` 的 `is_shadow`、`component`、`nir_tex_src_comparator` 与 `nir_tex_src_offset`；偏移用 `nir_src_is_const` 分辨常量与寄存器；`bufinfo` 看 `nir_texop_txs` 的缓冲维度。
- 寄存器偏移的语料 `sample_gather_po`、`sample_gather_po_c` 把 `TEXCOORD` 输入的偏移直接传给 `GatherRed`、`GatherCmp`。`tgsi_to_nir` 之后偏移是输入变量的 `load_deref`，优化折不成常量，正好用来证明偏移来自寄存器。
- 插值判据：三条 `interp_deref_at_*` 的条数；采样号取数值 1；`eval_snapped` 的立即数偏移在 NIR 里是常量 0.0625 与 -0.0625，(9, -9) 截位后是 -0.4375 与 0.4375（`run_eval_offset_tests`）；`eval_centroid` 读 `v[r0.x + 0]`（v0～v2 已声明）时有 3 条质心插值；`gather4_po` 的寄存器偏移经 `IBFE`。
- 接口成员纹理上的 `gather4`（`run_iface_gather_tests`）两条手写 token 流，资源操作数是 `t0[rN.x + 0]`：`gather4_c` 核翻译成功、采样视图声明的目标是 2D、`SAMPLE_C` 的指令目标是 `SHADOW2D`，`tgsi_to_nir` 之后有一条 `is_shadow` 的 `tg4`；`gather4_po` 核 `TexOffsets` 一项来自临时寄存器，写它的 `IBFE` 取低 6 位。成员纹理没有 `dcl_resource`，目标由翻译源操作数时登记，这两条固定住"先翻译源操作数再取资源类型"的次序。
- 覆盖与深度判据：`load_sample_mask_in` 至少一条；`info.fs.depth_layout` 为 `GREATER` 或 `LESS`；`[earlydepthstencil]` 的 `info.fs.early_fragment_tests` 为真。
- 每条语料都运行整链，要求 panfrost 出非空二进制。语料 `sample_deriv`、`sample_gather_cmp`、`sample_gather_components`、`sample_gather_offset`、`sample_gather_po`、`sample_gather_po_c`、`sample_load_offset`、`sample_buf_dims`、`ps_eval_centroid_sample`、`ps_eval_snapped`、`ps_eval_snapped_reg`、`ps_coverage`、`ps_depth_ge`、`ps_depth_le`、`ps_earlydepth` 都整链通过。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c` | 本组的 `case`；`emit_deriv`、`emit_gather4`、`emit_bufinfo`、`sm5_eval_input_operand`、`emit_eval_centroid`、`emit_eval_sample_index`、`emit_eval_snapped`、`sm5_gather_target_supported`、`sm5_shadow_texture_target` |
| 同目录 `ShaderTGSI.c` | `get_sample_mask`、`is_depth_output_type`、`dcl_ps_input` 的覆盖输入分支、`DCL_OUTPUT` 的三种深度输出、`DCL_GLOBAL_FLAGS` 的提前深度属性、覆盖输入的取数 |
| 同目录 `ShaderTGSI_priv.h` | `struct Shader_xlate` 的覆盖输入与深度输出状态、`SHADER_MAX_RESOURCES` |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c` | 三条 `INTERP_*` 的落法；带阴影目标的 `SAMPLE_C` 发 `nir_texop_tg4`；`GATHER4` 的分量选择与 `TexOffsets`；`SVIEWINFO` 的缓冲 `txs`；`SAMPLEMASK` 系统值；深度布局与提前深度两个属性 |
| 同目录 `ShaderSM5_test.c` | NIR 统计、手写 token 流的拼装、`run_sample_eval_tests`、`run_iface_gather_tests`、语料期望表 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：每个微模块的流程与约束，设计选择。
