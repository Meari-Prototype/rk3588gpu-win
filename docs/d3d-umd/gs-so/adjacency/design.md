# 邻接图元的设计

本文件写邻接图元两条路的做法与理由。职责与拓扑表见 [README.md](README.md)。

## 概述

邻接顶点只有几何着色器读得到，光栅化只用图元本身的顶点。硬件按点、线、三角形三类图元光栅化，没有含邻接顶点的绘制模式。因此带邻接拓扑的绘制一律经过几何链（[几何着色器编译与直接绘制](../gs-compile/README.md)，`D3D-GSSO-GS`），输入装配在软件里按原拓扑做：

| 情形 | 几何槽里是 | 输入装配 |
|---|---|---|
| 有几何着色器 | 应用的几何着色器 | poly 按拓扑类取 4 个或 6 个顶点号 |
| 没有几何着色器 | 内部直通几何着色器（照 Asahi hk 与 PanVK） | 同上；直通程序只把图元本身的顶点送出 |

## 输入装配

1. 有索引时软件顶点变体按 GPU 取索引（[带索引、实例化与 DrawAuto](../indexed-instanced/README.md) 的 `D3D-GSSO-INST-IXRD`），不认重启时输入拓扑保留原样，行号与 poly 的取顶点公式对上。
2. 顶点着色器的软件变体每个索引（或顶点位置）执行一次，邻接顶点也执行一遍顶点着色器。
3. 主 GS 的网格 x 是图元数，取顶点时按它计算首末图元。
4. 认图元重启时（D3D 的带索引绘制恒认），libpan 的展开内核在 GPU 上按切断值切段、每段按条带取窗，展开成邻接列表（`LINES_ADJACENCY` 或 `TRIANGLES_ADJACENCY`），拓扑换成邻接列表。

### 为什么不在 CPU 上拆

条带每个图元的 6 个顶点在顶点序列里互相重叠，按邻接列表拆要复制顶点；取窗交给 poly，有索引与无索引共用一套。CPU 不读索引缓冲，同一批里 GPU 刚写过的索引缓冲也照常画。

## 没有几何着色器时

当这次绘制没绑几何着色器、拓扑含邻接顶点时，`panfrost_draw_vbo`（`pan_cmdstream.c`）按 `pan_sidefx.h` 的 `pan_sidefx_route`（输入多一项"拓扑带邻接"）绑一份内部直通几何着色器（`pan_gs.c` 的 `panfrost_gs_passthrough_state`，按分解后的图元 `LINES_ADJACENCY` 或 `TRIANGLES_ADJACENCY` 各建一份、缓存在顶点着色器 CSO 上），再走应用绑了几何着色器时的同一条链。直通程序由共用生成器 `pan_nir_passthrough_gs`（`src/panfrost/compiler/pan_nir_poly.c`）生成：线邻接输出第 1、2 个顶点，三角形邻接输出第 0、2、4 个顶点，其余是邻接信息，不输出。

几何着色器模拟关着（`RK_GS=0`）时没有几何链可走，带邻接拓扑又没有几何着色器的绘制整笔不画，写一行 `draw with adjacency topology … and no geometry shader skipped: geometry shader emulation is off (RK_GS=0)`（前 4 次与之后每 1024 次）；直接与间接绘制都在这一处拒绝，间接绘制的顶点数写 0（参数在 GPU 缓冲里，不读）。不另做不依赖几何着色器模拟的路径：Mali 没有邻接图元，去掉邻接顶点要么在 CPU 上拆表（读索引缓冲，同批 GPU 刚写过的索引读不到），要么在 GPU 上取窗，后者就是几何链本身。asahi 同样没有硬件邻接图元，对不带几何着色器的邻接绘制一律绑直通几何着色器 `[参考: mesa 树 src/gallium/drivers/asahi/agx_state.c 中 "Rendering adjacency requires a GS, add a passthrough" 一段]`。几何着色器模拟缺省打开，`RK_GS=0` 只是出问题时的回退开关（`pan_screen.c` 读取开关处的注释），这种绘制在回退下不画是已知的取舍。

## 依赖的原因

- 依赖 `src/poly` 的取顶点与取窗（无文档号）：表项号按 poly 的公式排，公式改了表也要改。
- 依赖[几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`）的四段程序与派发链：第一条路没有自己的派发代码。
- 依赖内部直通几何着色器（`src/panfrost/compiler/pan_nir_poly.c`，与 PanVK 共用）：没有几何着色器时由它送出图元。
- 被[可变输出数量的流输出与邻接条带重启](../variable-so-restart/README.md)（`D3D-GSSO-VSO`）依赖：邻接条带的切断展开按本模块的取窗规则排表。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 邻接拓扑一律经几何链，按原拓扑在 GPU 上取顶点 | 四种拓扑的窗口与奇偶 poly 已有实现，有索引与无索引共用一套；CPU 不读索引 | CPU 拆表（要等写索引缓冲的批次、要复制条带的重叠顶点） | `src/poly/cl/geometry.cl` 的 `poly_vertex_id_for_line_adj_class`、`poly_vertex_id_for_tri_adj_class`；`src/poly/prim.h` 的 `poly_vertex_id_for_tri_strip_adj` |
| 没有几何着色器时绑内部直通几何着色器 | 照 Asahi hk 与 PanVK：硬件没有邻接图元，直通程序取出图元本身的顶点 | CPU 上丢弃邻接顶点、换成非邻接拓扑重画（单独一份取索引代码） | `pan_sidefx.h` 的 `pan_sidefx_route`；`src/panfrost/compiler/pan_nir_poly.c` 的 `pan_nir_passthrough_gs` |
| 邻接条带的切断在 GPU 上展开成邻接列表 | 条带的奇偶序要从段首重新计算，取窗与切断互相影响；展开后的数量只有 GPU 知道 | CPU 读索引后展开 | libpan 的 `panlib_gs_unroll_restart`；`pan_csf.c` 的 `csf_gs_unroll_restart` |
