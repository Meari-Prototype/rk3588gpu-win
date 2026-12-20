---
id: D3D-GSSO-ADJ
title: 邻接图元
paths:
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_sidefx.h
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
  - mesa:src/panfrost/compiler/pan_nir_poly.c
  - mesa:src/poly/cl/geometry.cl
  - mesa:src/poly/prim.h
  - mesa:src/panfrost/libpan/geometry.cl
  - mesa:src/compiler/shader_enums.h
  - mesa:src/gallium/frontends/d3d10umd/InputAssembly.cpp
---
# 邻接图元

邻接图元的顶点里混着不属于图元的邻接顶点。带邻接拓扑的绘制一律经过几何链：有几何着色器时把这些顶点一起交给它；没有时绑内部直通几何着色器，只送出图元本身的顶点。

## 职责

- 负责：有几何着色器时按绘制拓扑给出每个图元的 4 个或 6 个顶点号，邻接顶点也进顶点着色器。
- 负责：没有几何着色器时绑内部直通几何着色器，只送出图元顶点。
- 负责：邻接条带含切断索引时在 GPU 上按段展开成邻接列表。
- 不负责：四段程序的编译、派发链与各级网格，归[几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`）。
- 不负责：非邻接拓扑的拆表、实例化与 `DrawAuto`，归[带索引、实例化与 DrawAuto](../indexed-instanced/README.md)（`D3D-GSSO-INST`）。
- 不负责：邻接条带的切断展开算法，归[可变输出数量的流输出与邻接条带重启](../variable-so-restart/README.md)（`D3D-GSSO-VSO`）。
- 不负责：D3D 运行时对邻接图元的规则与 Mali 一侧的事实，见 [platform.md](platform.md)。

## 两条路

`panfrost_draw_vbo`（`pan_cmdstream.c`）按 `pan_sidefx.h` 的 `pan_sidefx_route` 选路：

| 条件 | 处理 |
|---|---|
| 绑着几何着色器 | 几何链按原拓扑在 GPU 上取索引，poly 按拓扑类取 4 个或 6 个顶点号 |
| 没绑几何着色器、几何着色器模拟开着 | 绑内部直通几何着色器，走同一条几何链 |
| 没绑几何着色器、模拟关着（`RK_GS=0`） | 整笔不画并写原因 |

两条路的做法与理由见 [design.md](design.md)。

## 四种拓扑

| D3D 拓扑 | mesa 拓扑 | 每图元顶点 | 图元数（V 为顶点数） | 几何着色器取的顶点号 |
|---|---|---|---|---|
| `LINELIST_ADJ` | `LINES_ADJACENCY` | 4 | V ÷ 4 | 图元号 × 4 + 顶点号 |
| `LINESTRIP_ADJ` | `LINE_STRIP_ADJACENCY` | 4 | V − 3，V 小于 4 时为 0 | 图元号 + 顶点号 |
| `TRIANGLELIST_ADJ` | `TRIANGLES_ADJACENCY` | 6 | V ÷ 6 | 图元号 × 6 + 顶点号 |
| `TRIANGLESTRIP_ADJ` | `TRIANGLE_STRIP_ADJACENCY` | 6 | 1 + (V − 6) ÷ 2，V 小于 6 时为 0 | 按首图元、末图元与奇偶取窗 |

- 图元数按顶点数换算，除法向下取整 `[参考: src/compiler/shader_enums.h:1409-1416]`。
- 前三类的顶点号由 `poly_vertex_id_for_line_adj_class` 与 `poly_vertex_id_for_tri_adj_class` 给出 `[参考: src/poly/cl/geometry.cl:106-126]`。
- 三角形带邻接的窗口由 `poly_vertex_id_for_tri_strip_adj`（`src/poly/prim.h`）给出：首图元、末图元、奇偶三种情形各取不同的 6 个顶点。
- D3D 拓扑到 mesa 拓扑的映射在 `InputAssembly.cpp` 的 `IaSetTopology`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/drivers/panfrost/pan_cmdstream.c` | `panfrost_draw_vbo` 里的选路、`panfrost_gs_passthrough_draw` |
| `src/gallium/drivers/panfrost/pan_sidefx.h` | `pan_sidefx_route`（带邻接的输入）与 `pan_gs_input_assembly` |
| `src/gallium/drivers/panfrost/pan_gs.c` | `panfrost_gs_passthrough_state`：按分解后的图元取内部直通几何着色器；`panfrost_gs_draw_supported` 的拓扑一致性检查 |
| `src/panfrost/compiler/pan_nir_poly.c` | `pan_nir_passthrough_gs`：直通程序只送出图元本身的顶点 |
| `src/poly/cl/geometry.cl` | `poly_vertex_id_for_line_adj_class`、`poly_vertex_id_for_tri_adj_class`：按拓扑类取 4 个或 6 个顶点号 |
| `src/poly/prim.h` | `poly_vertex_id_for_tri_strip_adj`：三角形带邻接的取窗 |
| `src/panfrost/libpan/geometry.cl` | `panlib_gs_unroll_restart`：邻接条带按段展开 |
| `src/compiler/shader_enums.h` | `u_decomposed_prims_for_vertices` 的图元数换算，`u_decomposed_prim` 的条带转列表 |
| `src/gallium/frontends/d3d10umd/InputAssembly.cpp` | `IaSetTopology`：D3D 拓扑到 mesa 拓扑 |

文件路径相对 `mesa/src/mesa-26.0.8/`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[着色器翻译](../../shader-translation/README.md)（`D3D-SHD`）
被依赖：[绘制与管线扩展](../../../d3d11/pipeline/README.md)（`D11-PIPE`）、[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：两条路的做法、为什么原样收索引、为什么在 CPU 上换拓扑、设计选择。
- [platform.md](platform.md)：D3D 运行时对邻接图元的规则，Mali-G610 一侧的实现事实。
- [testing.md](testing.md)：单元测试、探针覆盖的内容与开发板验证记录。
