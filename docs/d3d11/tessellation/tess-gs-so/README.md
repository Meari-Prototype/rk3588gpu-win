---
id: D11-TESS-TGSO
title: 与几何着色器、流输出的组合
paths:
  - mesa:src/gallium/drivers/panfrost/pan_tess_chain.h
  - mesa:src/gallium/drivers/panfrost/pan_tess_chain_test.c
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_tess.c
  - mesa:src/gallium/drivers/panfrost/pan_tess_params.h
  - mesa:src/gallium/drivers/panfrost/pan_tess_params_test.c
  - mesa:src/gallium/drivers/panfrost/pan_tess.c
  - mesa:src/gallium/drivers/panfrost/pan_context.h
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_precomp.c
  - mesa:src/gallium/drivers/panfrost/pan_gs.h
  - mesa:src/panfrost/compiler/pan_nir_poly.c
  - mesa:src/gallium/drivers/panfrost/pan_gs_tess_so_test.c
  - mesa:src/gallium/drivers/panfrost/pan_tess_cull.h
  - mesa:src/gallium/drivers/panfrost/pan_tess_cull_test.c
  - mesa:src/gallium/drivers/panfrost/pan_so_stats.h
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/drivers/panfrost/pan_so_stats_test.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/TessShaderPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
---
# 与几何着色器、流输出的组合

有几何着色器时，细分链的输出接进几何着色器链：两条链在同一批次里依次派发，几何链按细分链写在 GPU 上的输出绘制参数接着画，数量不回到 CPU。

## 职责

- 负责：有几何着色器时，把细分链的输出接进几何链。细分链五段之后，几何链的 setup 内核读前缀和写的输出绘制参数，在 GPU 上算网格、从细分 heap 分缓冲，各级按它写的工作组数派发（[设计](design.md)第一节）。
- 负责：几何链的计划收"输入是细分输出"这一种（`panfrost_gs_input` 的 `from_tess`）：数量在 GPU 内存里，实例数取 1，索引由域软件变体按调用号自己取。
- 负责：几何着色器的输入图元取细分输出的图元（点、线、三角形），与它的输入图元声明不符时整次不画并限次写原因；两个取值在 CPU 上都已定，派发细分链之前先判。
- 负责：流输出。写入口是几何链（应用的几何着色器，或域着色器字节码建的只做流输出对象的内部直通几何着色器），截断与偏移由 pre-GS 在 GPU 上推进（`offset_buf`，偏移只有这一份）；绑着目标而几何槽里没有含声明的对象时按功能规范 14.6 节忽略那些目标仍然画；声明用到而没绑目标的槽按已满的缓冲处理。
- 负责：没有渲染目标时的处置：画面全被剪掉时这一笔写得出去流输出、或光栅化之前的某一级写外部内存、或管线统计查询正在计数，就仍要派发计算段，三样都没有才整笔不画（与不带细分的几何着色器绘制共用 `pan_tess_cull_decide`）。
- 负责：间接补丁绘制与 `DrawAuto`：参数在 GPU 上，setup 内核算补丁数与缓冲（[设计](design.md)的"间接补丁绘制"）；`DrawAuto` 的顶点数由命令流按偏移槽算好写成一条间接绘制命令。
- 负责：统计。补丁绘制的 `IAVertices`、`VSInvocations`、`HSInvocations` 与补丁拓扑的 `IAPrimitives` 由输入装配统计内核在 GPU 上加；`DSInvocations` 与两个 C 计数由 GPU 累加，查询的 Begin / End 由命令流拷快照。
- 现状：没有几何着色器时的六段派发链不变（[派发链](../dispatch-chain/README.md)）。有几何着色器时第 6 段（域硬件变体的 rast 段）换成几何链。
- 现状：未接的项见[设计](design.md)的"未接的项"。
- 依赖：`D11-TESS-DS`（域着色器绘制）。两种组合都以域着色器的执行为基础。
- 依赖：`D3D-GSSO`（几何着色器与流输出）。几何着色器的模拟与流输出由它提供，本模块只改它的输入来源。

## 代码位置

| 内容 | 位置 |
|---|---|
| 输入图元与几何着色器的声明是否相符 | mesa `pan_tess_chain.h` 的 `pan_tess_gs_input_matches`（单测 `pan_tess_chain_test.c`），拒绝在 `pan_gs.c` 的 `panfrost_gs_tess_input_agrees`：`pan_cmdstream_tess.c` 的 `panfrost_tess_draw_vbo` 调一次，`pan_gs.c` 的 `panfrost_gs_plan_init` 再调一次 |
| 细分输出的绕向 | mesa `pan_tess_params.h` 的 `pan_tess_fill_static_params`（单测 `pan_tess_params_test.c`），取值在 `pan_tess.c` 的 `panfrost_tess_chain_vs_hull` 的 `decl.ccw` |
| 一笔补丁绘制的接线（细分链接 rast 段或几何链、直接与间接） | mesa `pan_cmdstream_tess.c` 的 `panfrost_tess_draw_vbo` 与 `panfrost_tess_single_draw` |
| 几何链的计划（数量在 GPU 内存里时的 `dynamic`）与参数上传 | mesa `pan_gs.c` 的 `panfrost_gs_plan_init`、`panfrost_gs_plan_upload`，声明在 `pan_context.h` |
| 几何链的 setup 内核与动态网格的派发 | mesa `pan_csf.c` 的 `csf_gs_setup`、`csf_launch_gs_compute`（`grid_addr`）；派发本体 `pan_cmdstream_gs.c` 的 `panfrost_gs_dispatch_chain` |
| 间接补丁绘制的 setup 内核与动态网格 | mesa `pan_tess.c` 的 `panfrost_tess_chain_vs_hull`（`indirect_draw`），`pan_csf.c` 的 `csf_launch_tess_vs_hull`、`csf_launch_tess_tessellator`、`csf_patch_sw_vs_draw_params`，`pan_precomp.c` 的动态网格一支 |
| 域着色器字节码建的流输出对象：内部直通几何着色器的生成与按图元缓存 | mesa `pan_gs.h` 的 `panfrost_gs_passthrough_nir`（共用生成器 `src/panfrost/compiler/pan_nir_poly.c` 的 `pan_nir_passthrough_gs`），`pan_gs.c` 的 `panfrost_gs_tess_passthrough`、`pan_gs_passthrough_get`，单测 `pan_gs_tess_so_test.c` |
| 画面全被剪掉时的跳过判据 | mesa `pan_tess_cull.h` 的 `pan_tess_cull_written_so_slots`、`pan_tess_cull_decide`，单测 `pan_tess_cull_test.c` |
| 流输出统计与溢出谓词的换算，`DrawAuto` 的顶点数 | mesa `pan_so_stats.h`，查询快照在 `pan_context.c` 的 `panfrost_query_gpu_snapshot`，`DrawAuto` 的命令在 `pan_csf.c` 的 `csf_emit_drawauto_args`，单测 `pan_so_stats_test.c` |
| 间接绘制的唯一回退 | mesa `pan_cmdstream_gs.c` 的 `panfrost_draw_indirect_fallback` |
| 空字节码建的只做流输出对象在绘制时的来源（域或顶点着色器）与"域 + 流输出"几何状态 | mesa `d3d10umd/d3d11/TessShaderPolicy.h` 的 `SoPassthroughFeed`（单测 `TessShaderPolicy_test.cpp` 第 9 组），`Shader.cpp` 的 `ShaderResolveStreamOutVs` 与 `CreateStreamOutVariant`，缓存字段在 `State.h` 的 `Shader::so_ds_handle` 与 `Device::so_gs_bound` |

## 文档

- [设计](design.md)：两条链在 GPU 上的接法、几何着色器看到的输入、写内存的域、流输出、间接补丁绘制、统计口径与未接的项。
- [参考](reference.md)：开关、几何链的输入与计划里的取值、内部直通几何着色器的取值、日志行与代码位置。
- [测试](testing.md)：单测目标的用例组、真实输入、探针读数、本机自测与开发板测试的判据。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
