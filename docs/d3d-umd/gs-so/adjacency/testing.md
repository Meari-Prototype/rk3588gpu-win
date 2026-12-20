# 邻接图元的测试

本文件写单元测试、探针覆盖的内容与开发板验证记录。

## 单元测试

邻接输入的翻译由离线编译测试覆盖。`d3d10umd_shader_test`（`ShaderTGSI_test.c`）的参数为空时执行内置用例，其中 `gs_adjacency` 声明 6 个输入顶点的三角形邻接，核对翻出的输入图元是 `TRIANGLES_ADJACENCY`、`emit` 6 次、`cut` 2 次。

## 开发板测试

`mesa/tests/d3d11probe/d3d11probe.c` 的 `-gs` 组。每项画在 64×64 渲染目标上，读回按矩形区域逐像素核对。

| 项 | 判据 |
|---|---|
| `gs_adjacency` | `TRIANGLELIST_ADJ` 两个图元。几何着色器分别画出图元顶点（v0/v2/v4）与邻接顶点（v1/v3/v5）组成的三角形，四个三角形的颜色与位置逐个核对 |
| `gs_adj_nogs` | 同一组顶点，只有顶点与像素着色器。图元顶点的两个三角形必须画出，邻接顶点的三角形与中间十字必须为空 |
| `gs_adj_strip_restart` | 有索引的 `TRIANGLESTRIP_ADJ`，索引中间一个 `0xFFFF`。两段各画出一个四边形，共两个；切断处的空隙与放邻接顶点的顶部带必须为空 |

- `gs_adj_nogs` 经内部直通几何着色器画出，要几何着色器模拟开着；设 `RK_GS=0` 时这一项整笔不画（日志 `draw with adjacency topology … geometry shader emulation is off (RK_GS=0)`），记失败。
- `gs_adjacency` 与 `gs_adj_strip_restart` 要有几何着色器才能执行。设 `RK_GS=0` 时它们无法创建几何着色器，记失败。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-20 | 0.0.1020.1546 | `-gs` 19/19：`gs_adjacency`、`gs_adj_nogs` 通过，`fault 0` |
| 2026-10-22 | 0.0.1022.137 | `gs_adjacency`、`gs_adj_nogs`、`gs_adj_strip_restart` 三项通过；同一轮 21 项全过 |
