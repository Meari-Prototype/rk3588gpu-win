---
id: D11-OPT-VPRT
title: 任意阶段写视口与渲染目标下标
paths:
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/gallium/drivers/panfrost/pan_shader.c
  - mesa:src/gallium/drivers/panfrost/pan_gs.h
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_gs_tess_so_test.c
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_csf_layers.h
  - mesa:src/gallium/drivers/panfrost/pan_ir_fbd.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
---
# 任意阶段写视口与渲染目标下标

顶点与域着色器写视口下标与渲染目标下标，并报告对应的能力位。

## 职责

- 负责：翻译顶点与域着色器里的 `SV_ViewportArrayIndex` 与 `SV_RenderTargetArrayIndex` 输出。两个系统值在字节码里是 `dcl_output_siv`，落成 TGSI 的 `VIEWPORT_INDEX` 与 `LAYER`，再落成 NIR 的 `VARYING_SLOT_VIEWPORT` 与 `VARYING_SLOT_LAYER`（`int`）。
- 负责：panfrost 报 `vs_layer_viewport` 与 `tes_layer_viewport`。层号由编译器写进扩展位置 FIFO；视口号由顶点程序按号取视口参数。
- 负责：域着色器带流输出时，内部直通几何着色器补搬这两个输出。`nir_create_passthrough_gs` 跳过 `LAYER` 与 `VIEW_INDEX`；`VIEWPORT` 本来就会搬，驱动仍把它一起改名，是为了让两个输出共用同一条临时槽路径。
- 负责：能力类型 152（`D3DWDDM2_0DDICAPS_D3D11_OPTIONS3`）的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` 按屏能力回答：缺省回答真，`RK_GS=0` 或软件屏时回答假。
- 负责：gallium panfrost 的分层命令流与分层批的增量渲染；tiler 堆用满时，异常处理程序逐层发片元任务并逐描述符交还堆块。
- 不负责：多视口数组、逐视口裁剪框与视口变换按号取值，归[管线状态 › 视口](../../../d3d-umd/pipeline/state/README.md)与[多视口与裁剪数组](../../../vulkan/raster/viewports/README.md)；本模块只接顶点与域阶段的两个输出。
- 不负责：分层的命令流、每 8 层一个 tiler 描述符与 256 层上限的绑定，归[着色器输出层号与视口号](../../../vulkan/raster/layer-viewport-output/README.md)；本模块在[设计](design.md)里只写层号与视口号越界时的取值。
- 依赖：`D3D-SHD`（着色器翻译）、`D3D-GSSO`（几何着色器与流输出）、`D11-TESS-TGSO`（域着色器写流输出）。

## 怎么接

- 翻译：`ShaderTGSI.c` 的 `translate_system_name` 把两个系统值名字映到 `TGSI_SEMANTIC_VIEWPORT_INDEX` 与 `TGSI_SEMANTIC_LAYER`；`DCL_OUTPUT_SIV` 的通用分支按声明的分量落成输出，顶点、域与几何阶段同一条路。`tgsi_to_nir` 把两个语义落成 `int` 输出。
- 后端：顶点程序写层号时编译器把它写进扩展位置 FIFO 的第 2 字节；写视口号时编译器的 `pan_nir_lower_viewport_index` 把视口变换的两条读改成按视口号从批次内的视口数组取（本驱动经 `pan_shader.c` 的 `panfrost_nir_lower_vs_viewport_sysvals` 给出数组地址与条数）。域着色器改写成硬件顶点程序后经过同一条路。
- 流输出：域着色器直接写流输出时，内部直通几何着色器由 `pan_gs.h` 的 `panfrost_gs_tess_so_nir` 生成；生成前把两个输出临时改名到空闲的通用槽，生成后改回系统值，见[设计](design.md)的"内部直通几何着色器"。
- 上报：panfrost 在 v10 且几何模拟开着时报 `vs_layer_viewport` 与 `tes_layer_viewport`。类型 152 按同一条件回答：几何模拟开着（缺省）时回 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer = TRUE`，`RK_GS=0` 时回 `FALSE` 并写一行原因；软件屏（`RK_D3D10_SW=1` 且不是 `pan10` 仿真）同类型 136 回 `FALSE`，原因行写 `software screen`。`GetCaps` 早于建设备，这时还没有屏；回答按 `pan_screen.c` 读的同一个开关推出（`X3Smoke.cpp` 的 `d3d10umd_rk_gs_enabled`）。

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/ShaderTGSI.c` | 两个系统值名字到 TGSI 语义的换算、`DCL_OUTPUT_SIV` 的落点 |
| `src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c` | 顶点与域（带与不带 DDI 签名）写两个下标的用例 |
| `src/gallium/drivers/panfrost/pan_screen.c` | `vs_layer_viewport`、`tes_layer_viewport` 的报出条件 |
| `src/gallium/drivers/panfrost/pan_shader.c` | 视口号按号取值（多视口） |
| `src/gallium/drivers/panfrost/pan_gs.h` | 内部直通几何着色器补搬两个输出 |
| `src/gallium/drivers/panfrost/pan_gs.c` | 补搬失败时的原因行 |
| `src/gallium/drivers/panfrost/pan_gs_tess_so_test.c` | 补搬的单测 |
| `src/gallium/drivers/panfrost/pan_csf.c` | tiler OOM 异常处理程序、备用 FBD 表与分层描述符回收 |
| `src/gallium/drivers/panfrost/pan_csf_layers.h` | 分层片元任务与逐 tiler 描述符回收的 CS 循环 |
| `src/gallium/drivers/panfrost/pan_ir_fbd.h` | 备用 FBD 的分层指针与 OOM 表填充 |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | 类型 152 的应答与运行时判据 |
| `src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp` | 应答与判据的逐值核对 |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` | 类型 152 应答的调用点 |

## 测试

单测、着色器单测、`bin_hash`、探针、开发板切片与判据汇总见[测试](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
