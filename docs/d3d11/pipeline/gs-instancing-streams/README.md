---
id: D11-PIPE-GSIS
title: 几何着色器实例化与多流
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c
  - mesa:src/poly/nir/poly_nir_lower_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/GsStreamPolicy.h
  - mesa:src/gallium/drivers/panfrost/pan_gs.h
  - mesa:src/gallium/drivers/panfrost/pan_context.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/GsStreamPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/QueryPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Query.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Query.h
  - mesa:src/gallium/drivers/panfrost/pan_context.c
---
# 几何着色器实例化与多流

几何着色器的模拟支持实例与 4 个流；流输出按流号声明与统计。

## 职责

- 负责：几何着色器的模拟支持实例化与 4 个流。
- 负责：流输出按流号声明与统计。
- 依赖：`D3D-GSSO`（几何着色器与流输出）。模拟与流输出的主体在它那里，本模块只补实例与多流。

## 现状

实例化（`[instance(n)]`，n 为 1～32）已接：

- 建着色器不再拒实例数大于 1（前端不再拒流号，见 [几何着色器 5.0 指令](../../sm5/gs5/README.md)）；声明的实例数由翻译层落成 `GS_INVOCATIONS` 属性，前端不另记。
- 模拟侧按声明个数放大：程序体按实例包循环、派发大小、输出索引缓冲与流输出写入都随之放大，做法见 [design.md](design.md) 的 D11-PIPE-GSIS-INST。
- 32 个实例的上限只针对声明的实例数；绘制参数里的实例数不在前端核，见 [design.md](design.md) 的 D11-PIPE-GSIS-LIMIT。

多流（4 个流）已接：

- 建着色器不再拒非 0 流：字节码里 `EMIT`、`ENDPRIM` 的流号由翻译层核 0～3（越界在翻译时报错写取值，见 [几何着色器 5.0 指令](../../sm5/gs5/README.md)），模拟按流执行，做法见 [design.md](design.md) 的 D11-PIPE-GSIS-MULTI。
- 11.0 建带流输出的几何着色器（`CreateGeometryShaderWithStreamOutput11_1`）收下每条声明的流号、各缓冲的步长与 `RasterizedStream`（含 `D3D11_SO_NO_RASTERIZED_STREAM` = 都不光栅化）；同一缓冲只收一条流，违反时拒绝并写取值。
- 流输出按流写各自的缓冲、各流分别截断；只有流 0 的几何着色器，索引布局与流输出写入与多流接入前逐值相同。

按流的统计与溢出查询已接：

- 11.0 的 `CreateQuery` 收下四个流各自的统计（`D3D11DDI_QUERY_STREAMOUTPUTSTATS_STREAM0..3`）与溢出谓词（`STREAMOVERFLOWPREDICATE_STREAM0..3`），翻成 gallium 按流号的查询；"任一流溢出"（非流号的溢出谓词）用 gallium 的任一流谓词。不认识的查询类型拒绝并写取值。
- 逐值的翻译判定与拒绝见 [design.md](design.md) 的 D11-PIPE-GSIS-QUERY。

原理与设计选择见 [design.md](design.md)；声明判定、查询翻译与日志行见 [reference.md](reference.md)；测试与验证记录见 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
