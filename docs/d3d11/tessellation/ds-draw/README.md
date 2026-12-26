---
id: D11-TESS-DS
title: 域着色器绘制
paths:
  - mesa:src/gallium/drivers/panfrost/pan_tess_chain.h
  - mesa:src/poly/cl/tessellator.h
  - mesa:src/gallium/auxiliary/tessellator/tessellator.hpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_hs.c
  - mesa:src/gallium/auxiliary/tessellator/tessellator.cpp
  - mesa:src/gallium/frontends/d3d10umd/Rasterizer.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9StateConvert.h
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/poly/nir/poly_nir_lower_tess.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_tess.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_gs.c
  - mesa:src/poly/geometry.h
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
---
# 域着色器绘制

域着色器当顶点着色器使用，按生成的索引绘制；输出拓扑与绕向、图元编号、调用数统计。

## 职责

- 负责：把域着色器当顶点着色器使用，按派发链生成的索引绘制。
- 负责：输出拓扑与绕向落成的绘制图元、面朝向位与点大小。
- 负责：图元编号与调用数的统计。
- 依赖：`D11-TESS-CHAIN`（补丁派发链）。绘制用的索引与域坐标由派发链生成。

## 文档

- [设计](design.md)：四种输出拓扑落成的绘制图元、面朝向位与点大小的换算、图元编号的交付方式、五个统计字段的累加与换算，以及设计选择。
- [参考](reference.md)：进入条件、绘制状态的入参与出参、只有 GPU 知道的计数、统计字段、日志行与代码位置。
- [测试](testing.md)：单测的用例组、真实输入、探针读数、本机自测与开发板测试的判据。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
