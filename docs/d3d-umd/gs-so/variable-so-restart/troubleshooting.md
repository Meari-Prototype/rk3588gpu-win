# 可变输出数量的流输出与邻接条带重启的排障

本文件写两级没派发、条带重启没展开、缓冲写满时的检查方法。

先运行探针 `d3d11probe -gs`，看 `gs_so_dynamic` 与 `gs_adj_strip_restart` 两项；再看日志里的 `GS draw` 行。

## 现象与处理

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `GS draw` 行里同时出现 `count shader not dispatched (static counts)` 与 `prefix sum not dispatched (no counts)`，而几何着色器的输出数量本该可变 | 两种情形都记这一串：数量在编译时已知，没有 count 着色器；或数量可变但不写流输出，有 count 着色器而没人读计数 | 看 `geometry shader #N compiled` 行的 count 一段：`none (static counts)` 是没有 count 着色器，给出寄存器与指令数是有；再看这次绘制的 `GS draw` 行有没有 `stream output slots` 段 | 这是正常行为。后一种情形的统计见下一行 |
| 日志 `geometry shader #N has a count shader but no stream output; the count shader and the prefix sum are not dispatched` | 输出数量可变，但不写流输出，没人读 count 缓冲 | 这条只输出一次 | 这是正常行为。管线统计里 GSPrimitives 与 C 两个字段记 0，GSInvocations 仍然统计，字段口径见[查询](../../pipeline/queries/README.md)（`D3D-PIPE-QRY`）的"管线统计的字段"一节 |
| 输出数量可变并写流输出，缓冲里个别顶点错，计数与画面都对 | 两类来源：一个图元也没发的调用补的 dummy 图元；IDVS 位置段多执行的 fence 顶点 | 见[几何着色器加流输出](../gs-with-so/troubleshooting.md)的现象表与流输出写记录 | 驱动只在有真正的内存副作用时补 dummy；rast 只为本调用发出的顶点写缓冲。代码在 `poly_nir_lower_gs.c` 的 `has_memory_side_effects` 与 `create_gs_rast_shader` |
| `GS draw` 行里没有 `primitive restart 0x… unrolled on the GPU` 一段 | 绘制不带索引，或没有置图元重启 | 看 `GS draw` 行里的 `indexed (…)` 一段 | 只在带索引、置了图元重启的几何链绘制上展开。代码在 `pan_gs.c` 的 `panfrost_gs_plan_upload` 与 `pan_csf.c` 的 `csf_gs_setup` |
| 邻接条带多画出一条图元，或两段连成一条 | 整段展开，切断处没断开；或段内奇偶没从段首重数 | 展开日志里的图元数；按每段各自的顶点数计算应得几个 | 每段单独展开，段内图元号从 0 重新计算。代码在 poly 的 `poly_unroll_restart`（`src/poly/cl/restart.h`），由 libpan 的 `panlib_gs_unroll_restart` 调 |
| `SO_STATISTICS` 的 written 小于 needed，缓冲尾部的哨兵值还在 | 缓冲放不下，只写整图元 | 两个数与缓冲大小 | 这是正常截断。加大缓冲，或减少每次调用的输出 |

## 确认展开了

带索引、置了图元重启的几何链绘制，`GS draw` 行里有这一段：

```
; indexed (16-bit, start 0, bias 0, index buffer 0x... 17 usable indices, primitive restart 0xffff unrolled on the GPU into at most 24 MESA_PRIM_TRIANGLES_ADJACENCY vertices)
```

- 代码在 `pan_gs.c` 写 `GS draw` 行的一段。
- `usable indices` 是索引缓冲从起点起可读的项数，越界的索引读 0。
- `at most` 后是 CPU 按索引数给的上界与展开后的输入拓扑；实际的数量由展开内核在 GPU 上写，CPU 不读回。间接绘制在末尾另有 `, indirect`。
- 没有应用几何着色器的邻接绘制经内部直通几何着色器，同样写这一行。
