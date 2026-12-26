---
id: D11-TESS-PAN
title: panfrost 的外壳与域阶段
paths:
  - mesa:src/gallium/drivers/panfrost/pan_tess.c
  - mesa:src/gallium/drivers/panfrost/pan_blit_save.h
  - mesa:src/gallium/drivers/panfrost/pan_tess_caps.h
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/gallium/drivers/panfrost/pan_tess.h
  - mesa:src/panfrost/compiler/pan_nir_poly.h
  - mesa:src/gallium/drivers/panfrost/pan_nir_lower_sysvals.c
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/drivers/panfrost/pan_sidefx.h
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_tess.c
---
# panfrost 的外壳与域阶段

打开外壳与域两个阶段的能力位，并编译这两个阶段的各变体。

## 职责

- 负责：打开两个阶段的能力位；经 `src/poly` 改写，并编译各变体。
- 现状：外壳与域在 v10 且 `RK_GS` 不为 0 时报着色器能力与细分相关的屏能力，`create / bind / delete_tcs_state`、`create / bind / delete_tes_state`、`set_patch_vertices` 七个钩子已接（`pan_tess.c`）。开关与几何着色器共用 `RK_GS`，理由见[设计](design.md)。
- 现状：建状态只收 NIR 与声明，编译推迟到绘制，与几何着色器同一做法（`panfrost_create_tess_state` 不编译，产物记在 `panfrost_uncompiled_shader::tess` 上）。
- 现状：屏幕报告两个阶段之后，u_blitter 的内部绘制（清除、拷贝、缩放）在绘制矩形之前解绑外壳与域、之后按保存值恢复。`panfrost_blitter_save` 每次一并保存顶点、外壳、域与几何四个阶段（`pan_blit_save.h`，理由见[设计](design.md)的 `D11-TESS-PAN-CAPS` 约束）。
- 硬件没有细分单元：两个阶段经 `src/poly` 改写后是计算程序（外壳）与读参数缓冲的顶点程序（域）；genxml 里只有一个名为 Tess Vertex Pack 的格式 `[参考: mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml:278]`。
- 依赖：`D11-TESS-DDI`（外壳与域着色器的接口）。没有接口收下的着色器，能力位打开后无法编译。
- 依赖：`D11-SM5`（着色器模型 5.0 翻译）。两个阶段的变体由它翻译出的着色器编译。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
