# 带索引、实例化与 DrawAuto 的排障

本文件写这三种绘制形态常见现象的原因、检查方法与处理。

先看探针 `d3d11probe -gs` 的对应项，再看 `GS draw` 行。整次跳过与地址 0 的页错误见[几何着色器编译与直接绘制 › 排障](../gs-compile/troubleshooting.md)。

## 现象与处理

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `GS gs_instanced: px(35,42) got 0,0,0,0 want 15,240,0,255 (area 2)`，同一项的其他区域正常 | 每实例属性的元素号没加起始实例号。实例 0 取到诱饵值（移出画面），实例 1 取到第一项，平移 0.9 的那个三角形变黑 | `GS draw` 行的 `x 2 instances (start 1)` 与实例缓冲的排布；再看软件变体里取每实例属性的那段 | 起始实例号乘步长加在属性描述符的偏移上，元素号 = 起始实例号 + 实例号 / 步进率。代码在 `pan_cmdstream.c` 的 `panfrost_emit_vertex_data`。 |
| 有索引的项画不出，日志没有跳过行 | 索引缓冲地址、宽度或可用项数不对，或基准顶点没加上 | `GS draw` 行的 `indexed (N-bit, start S, bias B, index buffer 0x… N usable indices …)`：地址应是索引缓冲的基址加起始索引 × 宽度；带重启时看 `unrolled on the GPU into at most …` 的上界 | 地址与项数由 `pan_gs.c` 的 `pan_gs_index_buffer` 算，基准顶点由软件变体加（`panfrost_gs_vs_sw_nir` 的 `load_first_vertex`，驱动在 `pan_cmdstream_gs.c` 的 `panfrost_gs_dispatch_chain` 填 `first_vertex`） |
| 实例化绘制的图元号在每个实例里接着数，颜色与实例 0 不同 | 图元号没按实例重数 | 主 GS 与 rast 的图元号来源 | 图元号取每个实例内的线程号；rast 按形状拆，动态拓扑从顶点号里的索引编码拆出，静态形状从硬件实例号拆出。代码在 `poly_nir_lower_gs.c` 的 `create_gs_rast_shader` |
| 有索引的绘制，末尾的图元取到索引值 0 加基准顶点的那个顶点 | 索引段越过索引缓冲末尾：可用项数按缓冲剩余算，`poly_load_index` 对越界的索引读第 0 项以免越界访问，结果置 0 | `GS draw` 行的 `usable indices`、这次的索引数与索引缓冲大小 | 查起始索引与缓冲大小。越界的绘制运行时本应拦下 |
