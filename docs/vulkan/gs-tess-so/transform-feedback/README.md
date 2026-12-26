---
id: VK-GTS-XFB
title: 变换反馈
paths:
  - mesa:src/panfrost/vulkan/panvk_cmd_draw.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_xfb.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_trace.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_query.c
  - mesa:src/panfrost/vulkan/panvk_vX_query_pool.c
  - mesa:src/panfrost/vulkan/panvk_query_pool.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/poly/nir/poly_nir_lower_gs.c
  - mesa:src/poly/cl/geometry.cl
  - mesa:src/panfrost/libpan/statistics.cl
---
# 变换反馈

变换反馈（`VK_EXT_transform_feedback`）把顶点或几何着色器发出的顶点按发出顺序写进应用绑定的缓冲，同时维护每个流已经写了多少字节。偏移在 GPU 上推进：应用的计数缓冲由 Begin 读进命令缓冲里的偏移槽，End 再拷回去。流输出查询与按字节数绘制也采用这条几何路径：查询的两个计数器由 pre-GS 累加，按字节数绘制的顶点数由 libpan 内核在 GPU 上算。

## 职责

- 实现 `vkCmdBindTransformFeedbackBuffersEXT`、`vkCmdBeginTransformFeedbackEXT`、`vkCmdEndTransformFeedbackEXT`。
- 把四个流输出绑定的地址与字节数、四个偏移槽的地址交给几何路径的参数缓冲。
- 没有应用几何着色器时，为带流输出信息的顶点着色器绑内部直通几何着色器，经过同一条派发链。
- 实现 `VK_QUERY_TYPE_TRANSFORM_FEEDBACK_STREAM_EXT`：每个流一条查询，结果有两个值，先写进缓冲的图元数，再需要的图元数。
- 实现 `vkCmdDrawIndirectByteCountEXT`：按计数缓冲的字节数与 `vertexStride` 计算出顶点数再画。
- 只写整图元：缓冲剩余空间放不下一个整图元时，这个图元一个顶点也不写。
- 不负责：几何着色器的拆段与派发，归[几何着色器模拟](../geometry/README.md)（`VK-GTS-GEOM`）。
- 不负责：直通几何着色器的键、缓存与绑定，归[几何着色器模拟](../geometry/design.md)（`VK-GTS-GEOM-PASS`）；本模块只要求它在带流输出时生成。
- 不负责：查询池的通用生命周期与结果复制，归[管线统计查询](../pipeline-stats/README.md)（`VK-GTS-STATS`）；本模块只定义流输出查询的两个报告。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 绑定、偏移槽与 Begin/End | `VK-GTS-XFB-BIND` | 绑定的地址与字节数、偏移槽的分配、Begin/End 用命令流读写计数缓冲 | `csf/panvk_vX_cmd_xfb.c` 的 `CmdBindTransformFeedbackBuffersEXT`、`xfb_skip_bad_buffer`、`xfb_copy_counters`、`panvk_cmd_begin_end_xfb`；`panvk_cmd_draw.h` 的 `xfb` 状态 |
| 每次绘制的截断与推进 | `VK-GTS-XFB-DRAW` | 参数缓冲里的四个绑定与偏移槽、pre-GS 截断到整图元、rast 只在位置段写 | `csf/panvk_vX_cmd_gs.c` 的 `gs_params_set_xfb`；`src/poly/cl/geometry.cl` 的 pre-GS；`src/poly/nir/poly_nir_lower_gs.c` 的 rast 写流输出 |
| 流输出查询与按字节数绘制 | `VK-GTS-XFB-QUERY` | 两个报告的清零、累加、可用位；按字节数绘制的顶点数内核 | `csf/panvk_vX_cmd_query.c` 的 `panvk_cmd_begin_xfb_query`、`panvk_cmd_end_xfb_query`；`panvk_vX_query_pool.c`；`src/panfrost/libpan/statistics.cl` 的 `panlib_xfb_draw_byte_count`；`csf/panvk_vX_cmd_draw.c` 的 `CmdDrawIndirectByteCountEXT` |

## 代码位置

| 位置 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_cmd_draw.h` | 流的图形状态：四个绑定、偏移槽地址、每个流的查询报告地址 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c` | 三个绑定入口点；计数缓冲与偏移槽的拷贝；几何参数里填流输出字段与查询报告地址 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_query.c` | 流输出查询的 Begin 与 End：清报告、等计算写完、置可用位 |
| `src/panfrost/vulkan/panvk_vX_query_pool.c`、`panvk_query_pool.h` | 查询池每条两个报告；CPU 读回两个结果，次序在头文件里 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | `vkCmdDrawIndirectByteCountEXT`；每次绘制打包 provoking vertex 模式与光栅化流号 |
| `src/poly/nir/poly_nir_lower_gs.c` | rast 段写流输出；只在真正发出的顶点上写 |
| `src/poly/cl/geometry.cl` | pre-GS 截断到整图元、推进偏移槽、累加查询的计数器 |
| `src/panfrost/libpan/statistics.cl` | 按字节数绘制的顶点数公式 |

## 能力与限制

| 项 | 现状 |
|---|---|
| `transformFeedback`、`geometryStreams` | v10 报 `true`；`RK_VK_GS=0`、v12、v13 报 `false` |
| `maxTransformFeedbackStreams` / `maxTransformFeedbackBuffers` | 4 / 4，能力关掉时为 0 |
| `maxTransformFeedbackBufferSize` / `maxTransformFeedbackStreamDataSize` / `maxTransformFeedbackBufferDataSize` / `maxTransformFeedbackBufferDataStride` | `UINT32_MAX` / 2048 / 512 / 2048，能力关掉时为 0 |
| `transformFeedbackQueries` | v10 报 `true`；`RK_VK_GS=0`、v12、v13 报 `false` |
| `transformFeedbackDraw` | v10 报 `true`；`RK_VK_GS=0`、v12、v13 报 `false` |
| `transformFeedbackStreamsLinesTriangles`、`transformFeedbackRasterizationStreamSelect` | 随能力打开 |
| `transformFeedbackPreservesProvokingVertex` | `false`，见 [design.md](design.md) 的限制 |

限制值照 Asahi 的 Vulkan 驱动 [参考: src/asahi/vulkan/hk_physical_device.c:997-1007]。与多视图渲染通道同用是规范禁止的组合，不涉及。

变换反馈与几何着色器一起报，因为两条路都要几何路径才能写：没有应用几何着色器时驱动绑内部直通几何着色器。流输出查询与按字节数绘制也依赖同一套计数缓冲与几何参数。因此 `RK_VK_GS=0` 时扩展的全部特性一起关掉。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）、[几何、细分与流输出接线](../../../d3d12/gs-tess-so/README.md)（`D12-GTS`）、[图形](../../commands/graphics/README.md)（`VK-CMD-GFX`）
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panfrost` 套件 | 本模块的主机单测 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost` |
| L3 | `VK-GTS-XFB:xfb` | 开发板切片（流输出组） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-GTS-XFB:xfb` |

## 本目录的文件

- [design.md](design.md)：绑定与偏移槽、Begin/End 的拷贝、每次绘制的截断与推进、流输出查询、按字节数绘制、设计选择、限制。
- [testing.md](testing.md)：测试程序 `vkgeom` 的 `-xfb` 组、在电脑上运行、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：写进缓冲的值不对时的查法。
