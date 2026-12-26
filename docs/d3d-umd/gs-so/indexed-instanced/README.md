---
id: D3D-GSSO-INST
title: 带索引、实例化与 DrawAuto
paths:
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_sidefx.h
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/panfrost/libpan/geometry.cl
  - mesa:src/poly/nir/poly_nir_lower_gs.c
  - mesa:src/gallium/frontends/d3d10umd/Draw.cpp
  - mesa:src/gallium/frontends/d3d10umd/InputAssembly.cpp
---
# 带索引、实例化与 DrawAuto

绑定几何着色器时，有索引的绘制由 GPU 从应用的索引缓冲取索引，图元重启在 GPU 上展开；实例化把各级网格按实例数放大；`DrawAuto` 转换成一次非索引直接绘制。

## 职责

- 负责：把这次绘制的索引缓冲（起始索引处的 GPU 地址、索引宽度、可用项数）交给顶点着色器的软件变体，由它在 GPU 上取索引。
- 负责：图元重启（切断索引）在 GPU 上展开成列表。
- 负责：软件变体与主 GS 的网格 y、rast 的实例数按实例数放大；每实例属性从起始实例号起取元素。
- 负责：`DrawAuto` 按流输出写入量得出顶点数，转换成一次非索引直接绘制，经过同一条链。
- 不负责：四段程序的编译、派发链与各级网格的算法，归[几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`）。
- 不负责：流输出的声明、目标、统计与顶点数算法，归[流输出](../stream-output/README.md)（`D3D-GSSO-SO`）。
- 不负责：邻接图元的取顶点与没有几何着色器时的处理，归[邻接图元](../adjacency/README.md)（`D3D-GSSO-ADJ`）。
- 不负责：索引格式与基准顶点的 D3D 规则，见 [platform.md](platform.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| GPU 取索引与图元重启展开 | `D3D-GSSO-INST-IXRD` | 软件变体按索引缓冲取索引；带重启时 libpan 的展开内核与 setup 内核在 GPU 上展开并改写参数缓冲 | `pan_gs.c` 的 `panfrost_gs_vs_sw_nir`、`pan_gs_index_buffer`、`panfrost_gs_plan_upload`；`pan_sidefx.h` 的 `pan_gs_input_assembly`；`pan_csf.c` 的 `csf_gs_unroll_restart`；`InputAssembly.cpp` 的 `IaSetIndexBuffer` |
| 实例化与实例号 | `D3D-GSSO-INST-GRID` | 放大各级网格，每实例属性从起始实例号起取元素 | `poly_nir_lower_gs.c` 的 `lower_gs_instancing`；`InputAssembly.cpp` 的 `CreateElementLayout`、`IaSetVertexBuffers`；`Draw.cpp` 的 `DrawInstanced`、`DrawIndexedInstanced` |
| DrawAuto | `D3D-GSSO-INST-AUTO` | 按流输出目标的写入量得出顶点数，转换成一次非索引直接绘制 | `pan_cmdstream.c` 的 `panfrost_draw_auto_count`；`pan_cmdstream_gs.c` 的 `panfrost_gs_draw_vbo`；`pan_context.c` 的 `panfrost_streamout_sync_offset`；`Draw.cpp` 的 `DrawAuto` |

## 取索引

软件变体的顶点号 = 索引缓冲第 x 项（x 是派发线程号）+ 基准顶点，按 32 位无符号回绕，与没有几何着色器时顶点着色器看到的号相同。不带索引时顶点号 = x + 起始顶点。代码在 `pan_gs.c` 的 `panfrost_gs_vs_sw_nir`（照 PanVK 与 poly 的 `poly_nir_lower_sw_vs`）。

| 项 | 内容 |
|---|---|
| 索引缓冲 | 应用的索引缓冲在起始索引处的 GPU 地址，填进顶点参数缓冲的 `index_buffer`；`index_size_B` 是 1、2 或 4；`index_buffer_range_el` 是从起始索引起的可用项数。用户索引上传到批内存池 |
| 谁读 | 顶点着色器的软件变体，`poly_load_index_buffer` 按宽度取；`poly_load_index` 对越界的索引读第 0 项以免越界访问，结果置 0（功能规范 8.19.2 节"the return is 0"）。起始索引越过缓冲末尾时地址指只读零页，读到 0 |
| 基准顶点 | 软件变体加 `load_first_vertex`：带索引时驱动填基准顶点，不带索引时填起始顶点；派发时属性偏移（`GLOBAL_ATTRIBUTE_OFFSET`）为 0。`SV_VertexID` 就是这个顶点号 |
| 依赖 | 索引缓冲记读访问（`panfrost_batch_read_rsrc`），写它的批次排在前面；CPU 不读索引缓冲，同一批里 GPU 刚写过的索引缓冲照常画 |

## 条带与切断索引

- 切断索引的值由 D3D 用户态驱动按索引格式定：16 位 `0xFFFF`、32 位 `0xFFFFFFFF`。代码在 `InputAssembly.cpp` 的 `IaSetIndexBuffer`。D3D 的带索引绘制恒置 `primitive_restart`。
- 不认重启时几何链按原拓扑取行：软件变体每个索引执行一次，主 GS 与 rast 按条带的窗口与奇偶取顶点（poly 的 `vertex_id_for_topology_class`）。
- 认重启时先由 libpan 的 `panlib_gs_unroll_restart` 在 GPU 上按切断值切段、每段按原拓扑取窗，展开成分解后的列表拓扑（线带→线列表，三角形带与扇→三角形列表，两种邻接条带→邻接列表），D3D 恒首顶点为激发顶点；再由 `panlib_gs_setup_indirect` 按展开后的数量改写两个参数缓冲。代码在 `pan_csf.c` 的 `csf_gs_unroll_restart`。
- CPU 只知道上界：不带切断时的图元数 × 每图元顶点数（`pan_sidefx.h` 的 `pan_gs_input_assembly`）。各级派发与缓冲按上界取，实际数量在 GPU 上，多出来的线程由越界判断按参数缓冲里的网格丢掉。本笔的四块缓冲（展开后的索引、count、顶点输出与输出索引）由两个内核在每批 heap 里为本笔切出的一段内分配。
- 展开后软件变体按展开出的每个位置执行一次。D3D11 功能规范 9.2 节只要求 IA 产生的每个顶点在缓存未命中时调用一次，展开后的调用数符合规范。

## 实例化

| 级 | 网格或数量 |
|---|---|
| 软件变体 | （位置数，实例数），工作组 1×1×1 |
| 主 GS | （图元数，实例数），工作组 64 |
| rast | 数量与实例数按形状定：动态拓扑把实例折进顶点数，静态形状把图元与实例折进实例数 |

- 每实例属性的元素号 = 起始实例号 + 实例号 / 步进率。
- 起始实例号乘步长加在每实例属性描述符的偏移上（`pan_cmdstream.c` 的 `panfrost_emit_vertex_data`），软件变体取属性时只给实例号。
- `SV_InstanceID` 与输出行号取派发线程的实例号，不受起始实例号影响。
- `SV_PrimitiveID` 取实例内的图元号；主 GS 取线程号。
- rast 的图元号按形状拆出：动态拓扑从顶点号里的索引编码拆出，静态形状从硬件实例号拆出。
- 动态拓扑的索引编码要放得进 32 位，跨度按实例数、图元数与输出顶点数相乘核对。

## DrawAuto

顶点数的算法与没有几何着色器时相同：`(目标已写到的字节 − 顶点缓冲 0 的偏移) / 步长`，见[流输出](../stream-output/design.md)（`D3D-GSSO-SO-TGT`）。本模块多做一步：计算出的顶点数当作一次非索引直接绘制，经过同一条几何着色器链。代码在 `pan_cmdstream_gs.c` 的 `panfrost_gs_draw_vbo`。

- 顶点数为 0 时不绘制。
- 几何着色器路径的偏移在 GPU 上，计算之前先由 `panfrost_streamout_sync_offset` 读回 CPU，这一步会等 GPU。
- 日志在绘制行里带 `DrawAuto (vertex count N from stream output)`。
- 另有一行 `DrawAuto with a geometry shader: N vertices (...)`，前 3 次各一条。

## 日志里这几项的样子

有索引的绘制在 `GS draw` 行里多一段，括号内依次是索引位数、起始索引、基准顶点、索引缓冲地址与可用项数；带重启时另写切断值与展开的上界：

```
indexed (16-bit, start 2, bias -1, index buffer 0x1000040 8 usable indices, primitive restart 0xffff unrolled on the GPU into at most 12 triangles vertices)
```

`DrawAuto` 的有索引情形在段尾再标 `, DrawAuto`。实例数在主句的 `x N instances (start M)` 里。其余字段与限次见[几何着色器编译与直接绘制](../gs-compile/reference.md)的"日志行"一节。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/drivers/panfrost/pan_gs.c` | 软件变体取索引、索引缓冲的地址与项数、各级网格与实例数、带重启时的 heap 段 |
| `src/gallium/drivers/panfrost/pan_sidefx.h` | `pan_gs_input_assembly`：输入拓扑、派发数与展开的上界 |
| `src/gallium/drivers/panfrost/pan_cmdstream.c` | 软件变体的派发、`first_vertex` 与属性偏移、`DrawAuto` |
| `src/gallium/drivers/panfrost/pan_csf.c` | `csf_gs_unroll_restart`：展开内核与 setup 内核的派发；顶点状态里的起始实例 |
| `src/panfrost/libpan/geometry.cl` | `panlib_gs_unroll_restart`、`panlib_gs_setup_indirect` |
| `src/poly/nir/poly_nir_lower_gs.c` | `lower_gs_instancing` 的实例号与图元号 |
| `src/gallium/frontends/d3d10umd/Draw.cpp` | `DrawIndexed`、`DrawInstanced`、`DrawIndexedInstanced`、`DrawAuto` |
| `src/gallium/frontends/d3d10umd/InputAssembly.cpp` | 索引格式与切断值、每实例步进、`DrawAuto` 只取 0 号槽 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[着色器翻译](../../shader-translation/README.md)（`D3D-SHD`）
被依赖：[绘制与管线扩展](../../../d3d11/pipeline/README.md)（`D11-PIPE`）、[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：索引为什么在 GPU 上取、图元重启为什么在 GPU 上展开、起始实例号为什么加在属性描述符的偏移上。
- [platform.md](platform.md)：D3D 运行时对索引、实例与 `DrawAuto` 的规则。
- [testing.md](testing.md)：探针覆盖的内容与开发板验证记录。
- [troubleshooting.md](troubleshooting.md)：有索引的画不出、实例数据错位时的检查方法。
