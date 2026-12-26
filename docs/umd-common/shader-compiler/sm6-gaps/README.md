---
id: UMC-CC-SM6
title: 着色器模型 6.x 的编译缺口
paths:
  - mesa:src/panfrost/d3d12/tests/dxil/gen_dxil_corpus.py
  - mesa:src/panfrost/vulkan/panvk_vs_sidefx.h
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/panfrost/vulkan/panvk_shader_variants.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/poly/nir/poly_nir_lower_gs.c
  - mesa:src/panfrost/compiler/bifrost/bifrost_compile.c
  - mesa:src/panfrost/compiler/pan_nir.h
  - mesa:src/panfrost/d3d12/d3d12_sm_rules.h
  - mesa:src/compiler/spirv/spirv_to_nir.c
  - mesa:src/compiler/spirv/vtn_constants.c
  - mesa:src/compiler/spirv/vtn_alu.c
  - mesa:src/compiler/spirv/vtn_glsl450.c
  - mesa:src/compiler/spirv/vtn_subgroup.c
  - mesa:src/compiler/spirv/vtn_private.h
  - mesa:src/compiler/spirv/vtn_variables.c
  - mesa:src/compiler/spirv/vtn_cmat.c
  - mesa:src/compiler/spirv/vtn_cfg.c
  - mesa:src/compiler/spirv/vtn_structured_cfg.c
  - mesa:src/compiler/spirv/vtn_opencl.c
  - mesa:src/compiler/spirv/nir_spirv.h
  - mesa:src/compiler/spirv/spirv2nir.c
  - mesa:src/compiler/spirv/spirv.h
  - mesa:src/compiler/spirv/spirv.core.grammar.json
  - mesa:src/compiler/nir/nir_opt_loop_fuse.c
  - mesa:src/compiler/nir/nir.h
  - mesa:src/compiler/nir/nir_lower_printf.c
  - mesa:src/compiler/nir/nir_lower_var_copies.c
  - mesa:src/vulkan/registry/vk.xml
  - mesa:src/compiler/spirv/tests/long_vector.cpp
  - mesa:src/compiler/nir/tests/opt_loop_fuse_tests.cpp
  - mesa:src/panfrost/vulkan/tests/panvk_spv_to_pnir_test.c
  - mesa/tests/tools/fp16-stats.py
---
# 着色器模型 6.x 的编译缺口

本模块写 D3D12 着色器模型 6.x 用到、而 Mali 编译与 PanVK 原先缺少的四项：类型化资源上的 64 位原子、顶点等图形阶段里的子组运算、FP16 语料的编译产出，以及 SPIR-V 长向量的编译支持。长向量一项：SPIR-V 前端把 5～1024 个分量的向量降成数组与逐分量循环，NIR 的循环合并把相邻的逐分量循环合成一个，Mali 编译器的优化循环调用循环合并，PanVK 向应用与 D3D12 前端报告 `VK_EXT_shader_long_vector`。

长向量：分量数为 1 或 5～1024 的 SPIR-V 向量，由能力 `LongVectorEXT`（5425）与扩展 `SPV_EXT_long_vector` 声明，可用 `OpTypeVector` 或 `OpTypeVectorIdEXT`（5288，分量数取常量）定义。HLSL 着色器模型 6.9 的长向量经翻译库译成这种 SPIR-V。

## 职责

- 负责：类型化资源（类型化缓冲与纹理，格式 `R32G32_UINT`）上的 64 位原子从翻译库的 `R64ui` 图像到 Mali 的 `ATOM_RETURN.i64` 的编译路径，以及前端不另建 R64 视图的两项前提。
- 负责：顶点、外壳、域、几何四个阶段里结果取决于通道组成的子组运算：判断、顶点与域着色器改在计算上执行、几何着色器子组结果的转交、`subgroupSupportedStages` 的取值与降级日志。
- 负责：16 位运算的语料、统计方法与读数，以及纹理与图像结果的 16 位折叠（`bi_opt_16bit_tex_image`）。
- 负责：顶点着色器与片元着色器在同一批里编译时 mediump 浮点 varying 的 16 位读写：选槽规则、两段与软件变体用同一组槽，以及它对 D3D12 按段缓存配对的影响。
- 负责：SPIR-V 前端（`src/compiler/spirv/`）对 `LongVectorEXT` 的解析与降低：类型、常量、组合操作、ALU、GLSL.std.450、子组操作、图像坐标、函数调用、`DebugPrintf`。
- 负责：NIR 的循环合并 `nir_opt_loop_fuse`，以及它在 Mali 优化循环 `bi_optimize_loop_nir` 里的位置。
- 负责：PanVK 报告的长向量扩展、特性与属性（`VK_EXT_shader_long_vector`、`longVector`、`maxVectorComponents`），以及交给 SPIR-V 前端的分量数上限。
- 负责：前端的两项选项 `native_vector_sizes_mask` 与 `max_vector_components` 的取值。
- 负责：SPIR-V 前端对 `SPV_EXT_shader_invocation_reorder` 与 `SPV_EXT_opacity_micromap` 的处理：命中对象的类型与存储类、各指令换成的内建、能力与执行模式。
- 负责：前端补进的 SPIR-V 头与文法、Vulkan 头 1.4.337 与 `vtn_constants.c` 的拆分，这三项是长向量的前置。
- 不负责：1004 各字段的回答规则与原因行的归属，归[16 位与 64 位运算](../../../d3d12/sm6/int64-fp16/README.md)（`D12-SM6-I64`）与[着色器模型报告](../../../d3d12/sm6/sm-caps/README.md)（`D12-SM6-CAPS`）；本目录仅写与编译路径对应的取值。
- 不负责：着色器模型 6.9 的判定、1012 的列表与 D3D12 内部设备启用长向量，归[着色器模型 6.9](../../../d3d12/sm6/sm69/README.md)（`D12-SM6-SM69`）；内部设备的启用名单归[后端设备模式](../../../d3d12/backend/device-mode/README.md)（`D12-PVK-DEV`）。
- 不负责：DXIL 到 SPIR-V 的翻译（翻译库何时发出长向量），归[DXIL 转 NIR](../../../d3d12/shaders/dxil-to-nir/README.md)（`D12-DXIL-NIR`）。
- 不负责：后端的寄存器分配、调度与指令选择，归[Mali 编译器](../compiler/README.md)（`UMC-CC-COMP`）；长向量不引入新的 Mali 指令。
- 不负责：顶点阶段改在计算上执行的派发链、直通几何着色器与写内存一项的选路，归[有副作用的顶点阶段](../../../vulkan/gs-tess-so/vs-side-effects/README.md)（`VK-GTS-VSSE`）与[几何着色器模拟](../../../vulkan/gs-tess-so/geometry/README.md)（`VK-GTS-GEOM`）。
- 不负责：探针 `-sm6` 的程序与输出格式，归[探针：12_x](../../../d3d12/testing/probe-12x/README.md)（`D12-TEST-P12X`）；`vkcompute -longvec` 的写法与判据原文，归[计算的测试](../../../vulkan/commands/compute/testing.md)。

## 边界

| 不在范围的内容 | 原因与依据 |
|---|---|
| 四元组运算在像素与计算以外阶段的支持（`subgroupQuadOperationsInAllStages` 保持假） | D3D 的四元组波操作仅用于像素着色器与计算着色器："Quad wave intrinsics are available only in pixel and compute shaders." [参考: ext-src/DirectXShaderCompiler.wiki/Wave-Intrinsics.md:17] |
| 上游 mesa 新后端 Kraid 的 16 位改进 | 上游这一类规则带 `is_kraid` 条件，仅在新后端打开，例如 `f2u16`、`f2i16` 的改写 [参考: ext-src/mesa-main/src/panfrost/compiler/bifrost/bifrost_nir_algebraic.py:84-85]；`nir_lower_mediump_vars` 上游同样仅在 Kraid 上调用，注释写明旧后端上可能变慢 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_shader.c:503-512]。本驱动使用 Bifrost/Valhall 后端 |
| 单独编译的顶点着色器或片元着色器（着色器对象、图形管线库分段编译）的 mediump varying 降到 16 位 | 槽的位宽要由两段共同决定：片元着色器选槽，顶点着色器按同一组槽写。单独编译时另一段不在同一批里，无从得知它按什么位宽读写，这两类编译因此仍按 32 位写、按 32 位读 |
| 批里有外壳、域或几何着色器时的 mediump varying 降到 16 位；域着色器与几何着色器 rast 段的 mediump 输出降到 16 位 | 这时片元着色器读的是域着色器或 rast 段写的值，这两段按 32 位写 mediump 输出。上游对 rast 段也降 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_shader.c:1674-1677]，本驱动不降，理由见 [design.md](design.md) 的"顶点输出的 16 位 varying" |
| 平直插值、当纹理坐标用、按 noperspective 插值的 mediump varying 降到 16 位 | 平直 varying 与纹理坐标按 `bi_fp32_varying_mask` 的规则保持 32 位；noperspective 的值在顶点着色器里先乘以 w 再写出，按 16 位写时乘积超过 65504 会溢出成无穷大。说明见 [design.md](design.md) |

## 代码位置

路径相对 mesa 源码根目录。

| 文件 | 内容 |
|---|---|
| `src/panfrost/d3d12/tests/dxil/` | 本模块的语料：`sm66_typed_i64_*` 五份、`sm60_wave_*` 五份、`fp16_*` 六份的 HLSL；生成器 `gen_dxil_corpus.py` |
| `src/panfrost/vulkan/panvk_vs_sidefx.h` | `panvk_nir_uses_lane_dependent_subgroup_ops`、`panvk_vs_lane_ops_sw_variant_needed`、`panvk_vs_compute_route_needed` |
| `src/panfrost/vulkan/panvk_vX_shader.c`、`panvk_vX_shader_variants.c` | `lane_ops_gather` 与降级日志、顶点与域着色器 `uses_lane_ops` 收集在 `panvk_vX_shader_variants.c`；`subgroupSupportedStages` 随编译环境进缓存键（`panvk_shader_get_compile_env`）、`compile_shaders` 与 `mediump_vary16_candidates`、`panvk_get_spirv_options` 在 `panvk_vX_shader.c` |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c` | 绘制时的选路（`cmd_gs_bind_passthrough`） |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | `subgroupSupportedStages` 的取值；长向量的扩展、特性与属性 |
| `src/poly/nir/poly_nir_lower_gs.c` | 几何着色器子组结果的转交（`is_lane_dependent_op`、`forward_results_main`、`forward_results_rast`） |
| `src/panfrost/compiler/bifrost/bifrost_compile.c` | `bi_opt_16bit_tex_image`；`bi_emit_image_store` 接受 16 位写数据；16 位 mediump varying 的三个函数 `pan_nir_mediump_vary16_vs_candidates`、`pan_nir_lower_mediump_vary16_fs`、`pan_nir_lower_mediump_vary16_vs`（声明在 `pan_nir.h`）；`bi_optimize_loop_nir` 调 `nir_opt_loop_fuse` |
| `src/panfrost/d3d12/d3d12_sm_rules.h` | 子组阶段的表值、`d3d12_sm_answer_typed_int64` |
| `src/compiler/spirv/spirv_to_nir.c` | `OpTypeVector` 与 `OpTypeVectorIdEXT` 的类型解析、`implemented_capabilities`、能力处理、组合操作、函数调用、逐分量框架 `vtn_handler_*` 与归约框架 `vtn_reduction_*` |
| `src/compiler/spirv/vtn_constants.c` | 常量处理（入口 `vtn_handle_constants`），含长向量常量 |
| `src/compiler/spirv/vtn_alu.c`、`vtn_glsl450.c`、`vtn_subgroup.c` | 逐分量的 ALU、GLSL.std.450 与子组操作；`OpDot`、`OpAll`、`OpAny`、几何运算的归约 |
| `src/compiler/spirv/vtn_private.h` | `vtn_base_type_long_vector`、`vtn_ssa_value` 的 `vtn_type`、两个框架的结构 |
| `src/compiler/spirv/vtn_variables.c`、`vtn_cmat.c`、`vtn_cfg.c`、`vtn_structured_cfg.c`、`vtn_opencl.c` | 局部值的读写保留 `vtn_type`；长向量的存取 |
| `src/compiler/spirv/nir_spirv.h`、`spirv2nir.c` | 两项选项；`spirv2nir` 在 Vulkan 环境下给 `max_vector_components = 1024` |
| `src/compiler/spirv/spirv.h`、`spirv.core.grammar.json` | SPIR-V 头与文法（含 5425 与 5288） |
| `src/compiler/nir/nir_opt_loop_fuse.c` | 循环合并 |
| `src/compiler/nir/nir.h` | `nir_opt_loop_fuse` 的声明；补进的 `nir_src_use_instr` 与 `nir_block_num_preds` |
| `src/compiler/nir/nir_lower_printf.c`、`nir_lower_var_copies.c` | printf 的数组参数；拆分的复制存储沿用目的地的访问限定 |
| `include/vulkan/`、`src/vulkan/registry/vk.xml` | Vulkan 头 1.4.337 |
| `src/compiler/spirv/tests/long_vector.cpp`、`src/compiler/nir/tests/opt_loop_fuse_tests.cpp`、`src/panfrost/vulkan/tests/panvk_spv_to_pnir_test.c` | 长向量与循环合并的单测 |

统计脚本在本仓库：`mesa/tests/tools/fp16-stats.py`。

## 依赖谁、被谁依赖

- 依赖 Vulkan 运行时：`vk_physical_device_get_spirv_capabilities` 按物理设备的特性填 SPIR-V 能力，`longVector` 为真时打开 `LongVectorEXT`。
- 被 D3D12 前端使用：内部逻辑设备启用长向量之后，翻译库发出的长向量 SPIR-V 经本模块编成 Mali 二进制，着色器模型判到 6.9。
- 被 Vulkan 应用使用：应用启用 `longVector` 之后，长向量着色器经本模块编译。

## 已知限制

- 经 Agility SDK 1.620 的 D3D12 运行时，着色器模型截到 6.8，D3D12 应用用不到长向量。这一版运行时要驱动在用户态接口上协商到 0120 档，才承认 1012 回答里的 6.9；协商到 0118 档时把 6.9 截到 6.8，不报错。定义 0120 档的 WDK 头文件还没有公开（WDK 10.0.28000 只定义到 0119 档），驱动最高报 0118 档。
- 驱动在 1012 中仍列出 6.9。系统自带的 D3D12 运行时（10.0.26100）的正式版表不含 6.9，报 6.8，与驱动无关。
- Vulkan 应用不受这两条影响：PanVK 仍报告 `VK_EXT_shader_long_vector`。
- 公开头文件取得后，0119、0120 两档一起加，6.9 的门槛改为 0120 档。

## 本目录的文件

- [design.md](design.md)：前三项的硬件查证、做法与设计选择；长向量的表示、逐分量与归约两个框架、能力的两道关、循环合并、数组下标降低的次序与阈值、着色器执行重排与不透明度微图的 SPIR-V 前端，与上游的差异，以及设计选择。
- [reference.md](reference.md)：1004 的字段与原因行、`subgroupSupportedStages` 的取值、日志行、两项 16 位降低的入口、统计脚本的用法；长向量前端的两项选项、PanVK 报告的扩展、特性与属性、失败信息原文、上游来源。
- [testing.md](testing.md)：单测覆盖的内容、探针六项的判据、FP16 的读数、长向量代码规模的测量、上板时要核对的项与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：[管线与绘制](../../../d3d-umd/pipeline/README.md)（`D3D-PIPE`）、[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）、[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）、[DXIL 着色器与计算管线](../../../d3d12/shaders/README.md)（`D12-DXIL`）、[着色器翻译](../../../d3d9/shaders/README.md)（`D9-SHD`）、[Vulkan 命令执行](../../../vulkan/commands/README.md)（`VK-CMD`）
<!-- docs-tree:deps:end -->
