---
id: UMC-CC-COMP
title: Mali 编译器
paths:
  - mesa:src/panfrost/compiler/pan_nir.h
---
# Mali 编译器

上级：[Mali 着色器编译](../README.md)。

把应用着色器的 NIR 编译成 Mali 指令。Vulkan 驱动、D3D 用户态驱动与 OpenCL 的应用着色器都经它编译；[预编译着色器](../precompiled/README.md)重出时也用它。

## 代码位置

mesa 源码树（`mesa/src/mesa-26.0.8/`，本项目的改动在派生仓库 `rk3588gpu-mesa`）下的 `src/panfrost/compiler/`。Bifrost 后端在 `bifrost/`，Valhall 后端在其子目录 `bifrost/valhall/`，Midgard 在 `midgard/`。公共 NIR pass 直接放本目录（`pan_nir_*.c`），声明在 `pan_nir.h`。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 编译器里本项目没有改的算法与优化 | 上游 mesa，不展开，见上游 `src/panfrost/compiler/` |
| libpan、libpoly 内部着色器的生成与消费 | [预编译着色器](../precompiled/README.md) |
| 流输出的选路（经几何链写缓冲） | D3D 用户态驱动的流输出部分 |
| D3D 着色器到 NIR 的翻译（`SV_VertexID` 等） | D3D 用户态驱动的着色器翻译部分（gallium 的 tgsi_to_nir） |
| 视口数组与逐视口裁剪框数组的内存写入、两项系统值的上传 | 各驱动：Vulkan 驱动的[视口与裁剪](../../../vulkan/raster/viewports/README.md)，gallium 驱动的 `pan_cmdstream.c` |

## 本项目改了什么

分五类。前两类逐项见 [design.md](design.md)；16 位降低与长向量的循环合并两类的条件、做法与读数见[着色器模型 6.x 编译缺口的设计](../sm6-gaps/design.md)；寄存器分配一类的做法、读数与设计选择写在[计算性能修复的设计](../../../compute/ai-inference/perf-fixes/design.md)，下面列出各项与它所在的小节。

可移植性与 D3D 需要的 NIR pass：

- MSVC ABI 下的位域类型：`BI_BF(...)` / `BI_INDEX_BF(...)` 宏，见 `bifrost/bifrost.h`。
- POSIX 可移植：`<err.h>` 与 `alloca` 的头按平台处理。
- `pan_nir_lower_vertex_id_zero_base`（`SV_VertexID`）。
- 梯度采样的采样器偏置：Valhall 求梯度描述的 `TEX_GRADIENT` 不置 `lod_bias_disable`，见 `bifrost/bifrost_compile.c` 的 `bi_emit_tex_valhall`。

几何着色器模拟的 poly 胶水与内部直通几何着色器（`pan_nir_poly.c`），Vulkan 与 gallium 两个驱动共用：

- poly 改写后的程序改成计算阶段（`pan_nir_lower_poly_to_compute`）、按参数缓冲里的网格丢掉多出来的线程（`pan_nir_guard_poly_threads`）、补齐 rast 程序 `store_output` 的 base、分量类型与槽数（`pan_nir_fixup_rast_outputs`，16 位槽掩码 gallium 传空）、rast 的内存写只在 IDVS 的位置段执行（`pan_nir_guard_rast_writes`）。
- 内部直通几何着色器的生成（`pan_nir_passthrough_gs`，移植自 Asahi 的 `hk_nir_passthrough_gs`）：每个输入图元原样输出一个同形图元，源阶段不写位置时补 NaN 位置。
- 硬件 XFB 程序的降低（`pan_nir_lower_xfb`）按 `nir_xfb_info` 的字节步长算地址，`store_output` 的分量不为 0 时按差值取源通道。

多视口（`pan_nir_lower_viewport_index.c`），Vulkan 与 gallium 两个驱动共用：

- 后处理在视口变换之前把视口号的写排在位置的写之前（`pan_nir_order_position_after_viewport_index`）。
- 视口变换的两条系统值读换成按视口号从视口数组取（`pan_nir_lower_viewport_index`），片元着色器按视口号判该视口的裁剪框（`pan_nir_lower_fs_viewport_scissor`），越界规则只有 `pan_nir_viewport_array_index` 一份。

16 位降低（做法、选项与读数见[着色器模型 6.x 编译缺口的设计](../sm6-gaps/design.md)的"FP16 的编译产出"）：

- 纹理与图像结果的 16 位折叠（`bifrost_compile.c` 的 `bi_opt_16bit_tex_image`，第 10 代起）：结果仅转成 16 位浮点的采样与图像读直接按 F16 取结果；16 位数据扩宽后写图像的按 16 位寄存器格式写，`bi_emit_image_store` 为此接受 16 位写数据。整数结果、规定了 16 位舍入方式的着色器与 16 位纹理坐标不折叠。
- 顶点着色器输出的 16 位 varying（`bifrost_compile.c` 的 `pan_nir_mediump_vary16_vs_candidates`、`pan_nir_lower_mediump_vary16_fs`、`pan_nir_lower_mediump_vary16_vs`，由 `panvk_vX_shader.c` 的 `compile_shaders` 调用，第 10 代起）：顶点着色器与片元着色器在同一批里编译、批里没有外壳、域与几何着色器、顶点着色器不带流输出时，片元着色器先编，选出改按 16 位读的槽；顶点着色器的硬件与软件变体按同一组槽改按 16 位写。一个槽要降，须满足：顶点着色器在这个槽上的输出全是 mediump 32 位浮点，片元着色器每次读都是 mediump 32 位浮点，不是平直插值，不当纹理坐标，不按 noperspective 插值。单独编译的一段不降，仍按 32 位写、按 32 位读。D3D12 按段缓存的两段都命中时先判配对，位宽或 noperspective 掩码不符时重编（见[着色器缓存的设计](../../../d3d12/cache/shader-cache/design.md#两段的配对)）。

寄存器分配、溢出、调度与指令选择（约 5,500 行，各项在[计算性能修复的设计](../../../compute/ai-inference/perf-fixes/design.md)的"通用 shuffle 与寄存器溢出的现状"一节之下）：

- 逐次溢出的两种选法各做一遍、留下溢出代价小的一遍；各轮增量更新干涉；不限代价仍失败时写日志并中止（"逐次溢出选溢出对象的规则""寄存器分配的编译时间"）。
- SSA 预溢出按值的宽度存取，取回按是否汇合起新名字（回移上游的 `bi_repair_ssa`），线程栈段合用，循环头的入口集合先试做再定（"预溢出之后的衔接""预溢出时线程栈里的段的合用""预溢出时循环头的入口集合"）。
- 出 SSA：phi 的块内替换停在取回处，目的在线程栈里的 phi 在边上取后即存，phi 只占一个寄存器（"出 SSA 时 phi 的块内替换""出 SSA 时目的在线程栈里的 phi""出 SSA 时 phi 只占一个寄存器"）。
- 压力调度的访存依赖、循环计数调度只移纯运算（"压力调度的访存依赖""循环计数调度与只移计数的做法"）。
- 走进逐次溢出的着色器按五种做法各编一遍、留下最好的一遍（"走进逐次溢出的着色器按几种做法各编一遍"）。
- Valhall 上的 shuffle 与 `shuffle_xor` 按立即数车道号编成 `CLPER`，两者只有一份编法（"通用 shuffle"）。
- 编译结果与调试构建、IR 验证无关（"编译结果与调试构建无关"）。
- 诊断：溢出自检、溢出的细分统计、着色器转储与重放工具（"溢出代码的自检""溢出的细分统计"；转储与工具的用法见[板上基准与对照](../../../compute/ai-inference/bench/reference.md)的"着色器转储"与"重放工具 pan_nir_replay"）。

协作矩阵的乘加指令 `MMUL`（`valhall/ISA.xml` 的 f32、v2f16、v4s8、v4u8 四条，由 `bifrost_compile.c` 从 `cmat_muladd_pan` 发出）只在 v11 起有，v10 上协作矩阵在 NIR 一级降成子组洗牌加乘加，编译器收不到这条指令；寄存器分配要求结果寄存器不与乘法的两个操作数相同，累加数可以复用。

长向量的循环合并：

- `bi_optimize_loop_nir` 在 `nir_lower_vars_to_ssa` 之后调 NIR 的 `nir_opt_loop_fuse`，把 SPIR-V 长向量逐分量运算产生的相邻循环合成一个（"循环合并"一节）。没有长向量的着色器不产生可合并的循环，二进制不变。

## 调试开关与环境变量

| 名称 | 取值 | 作用 |
|---|---|---|
| `BIFROST_MESA_DEBUG` | 逗号分隔的选项，本项目加的有 `spillcheck`、`nossara`；上游的有 `spill`、`noidvs`、`novalidate` 等 | `spillcheck`：寄存器分配里核对溢出代码，并在逐次溢出的每一轮另从头分配一遍比对，不通过时写 `bi_spill_check:` 开头的行并中止；`nossara`：不做 SSA 预溢出。编译器在一个进程里只读一次 |
| `PAN_NIR_DUMP_DIR` | 目录 | 每次编译之前把编译输入与 NIR 存成 `<散列>.pnir`，供电脑上用 `pan_nir_replay` 重编。格式与日志见[板上基准与对照](../../../compute/ai-inference/bench/reference.md)的"着色器转储" |

## 本目录还有哪些文件

- [design.md](design.md)：可移植性改动、D3D 需要的两个 NIR pass 与多视口一组 pass 的做法。
- [testing.md](testing.md)：本模块的单测与重放工具。
