# 邻接图元的外部规则

本文件写 D3D 运行时对邻接图元的规则，以及 Mali-G610 一侧的实现事实。本项目的做法见 [design.md](design.md)。

## D3D 运行时

| 规则 | 内容 | 依据 |
|---|---|---|
| 四种邻接拓扑 | 线列表、线带、三角形列表、三角形带各有含邻接顶点的枚举值，D3D10 的别名指向同一组 | `[SDK: um/d3dcommon.h:135-138、:177-180]`；`InputAssembly.cpp` 的 `IaSetTopology` |
| 邻接顶点只对几何着色器可见 | 光栅化只用图元本身的顶点；邻接顶点只有几何着色器读得到 | `src/panfrost/compiler/pan_nir_poly.c` 的 `pan_nir_passthrough_gs`（只送出图元顶点） |
| 三角形列表邻接交错排列 | 每 6 个顶点一组，第 0、2、4 个是图元顶点，第 1、3、5 个是邻接顶点 | `pan_nir_poly.c` 的 `pan_nir_passthrough_gs`；探针 `d3d11probe.c` 的 `gs_adjacency` |
| 三角形带邻接取窗 | 首图元、末图元、奇偶三种情形各取不同的 6 个顶点 | `poly_vertex_id_for_tri_strip_adj`（`src/poly/prim.h`） |
| 邻接条带可含切断索引 | 切断处断开成两条条带，每段自己重数奇偶，规则见 [D3D 运行时 › 绘制与流输出的 DDI 约定](../../../external/d3d-runtime/draw-ddi.md)；探针用 16 位 `0xFFFF` 构造这个情形 | 探针 `d3d11probe.c` 的 `gs_adj_strip_restart` |
| 邻接拓扑要与几何着色器声明的输入图元同类 | 条带邻接与列表邻接视为同类，声明列表邻接的几何着色器也接条带邻接的绘制 | `[参考: src/compiler/shader_enums.h:1449-1452]`；`pan_gs.c` 的 `panfrost_gs_draw_supported` |
| 没有几何着色器时仍然画图元 | D3D 的图元仍按图元顶点光栅化，邻接顶点不参与；驱动绑内部直通几何着色器，只送出图元顶点 | `pan_sidefx.h` 的 `pan_sidefx_route`；`pan_gs.c` 的 `panfrost_gs_passthrough_state` |

## Mali-G610 与 panfrost

| 事实 | 内容 | 依据 |
|---|---|---|
| 没有含邻接顶点的绘制模式 | 硬件按点、线、三角形三类图元光栅化，因此带邻接拓扑的绘制都经几何链 | `pan_cmdstream.c` 的 `panfrost_draw_vbo` |
| 几何着色器路径能接邻接 | 几何着色器的输入装配在软件里做，按拓扑类取 4 个或 6 个顶点，硬件不需要处理邻接 | `poly_vertex_id_for_line_adj_class`、`poly_vertex_id_for_tri_adj_class`（`src/poly/cl/geometry.cl`） |
