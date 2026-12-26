---
id: VK-GTS-GEOM
title: 几何着色器模拟
paths:
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_trace.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_tess.c
  - mesa:src/panfrost/vulkan/csf/panvk_cmd_gs_priv.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_poly_heap.c
  - mesa:src/panfrost/vulkan/panvk_cmd_gs_params.h
  - mesa:src/panfrost/vulkan/panvk_nir_lower_poly.c
  - mesa:src/panfrost/compiler/pan_nir_poly.c
  - mesa:src/panfrost/vulkan/panvk_passthrough_gs.c
  - mesa:src/panfrost/vulkan/panvk_vX_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_internal_gs.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/poly/nir/poly_nir_lower_gs.c
  - mesa:src/poly/cl/geometry.cl
---
# 几何着色器模拟

Mali GPU 没有几何着色器硬件。本模块用 `src/poly` 把应用的几何着色器改写成四段程序，在计算与 IDVS 上运行；应用的绘制命令在最后一段由硬件顶点着色器接。

## 职责

- 负责：把应用的几何着色器拆成主 GS、count、pre-GS、rast 四段，并降到 v10 能编译的形态。
- 负责：为应用没有几何着色器的情形生成内部直通几何着色器（流输出、邻接拓扑、顶点阶段写内存、多边形模式）。
- 负责：应用几何着色器的多边形模式变体：线框与点模式下把换法并进应用几何着色器，按它输出的三角形剔除并画成线或点（见[设计](design.md#应用几何着色器的多边形模式变体)）。
- 负责：软件顶点着色器的取数与逐实例属性编码。
- 负责：派发链的段序、各段的派发网格、GPU 侧 heap 与汇点、直接绘制的参数缓冲。
- 负责：间接绘制与图元重启的参数由 setup 内核在 GPU 上填，以及派发链开头的 heap 清零。
- 负责：计算资源申请、计算与后续读之间的等待、暂存寄存器的置脏。
- 不负责：外壳与域着色器，归[细分模拟](../tessellation/README.md)（`VK-GTS-TESS`）。
- 不负责：流输出绑定的状态与 Begin/End，归[变换反馈](../transform-feedback/README.md)（`VK-GTS-XFB`）；本模块只负责 rast 段把顶点写进缓冲。
- 不负责：管线统计的计数器口径与查询生命周期，归[管线统计查询](../pipeline-stats/README.md)（`VK-GTS-STATS`）；本模块只负责 pre-GS 写几何与裁剪两项。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 派发链与段序 | `VK-GTS-GEOM-CHAIN` | 六段的次序、哪些段派发、rast 的绘制参数、输出索引的类型与图元重启 | `csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_launch_chain`、`cmd_gs_launch_compute`、`get_task_axis_and_increment`；`csf/panvk_vX_cmd_draw.c` 的绘制入口 |
| 计算资源与屏障 | `VK-GTS-GEOM-RES` | 顶点/分块子队列的两条 `REQ_RESOURCE` 流、计算与后续读之间的等待、暂存寄存器的置脏 | `csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_compute_barrier`、`cmd_gs_compute_reset_idvs`；`csf/panvk_vX_gpu_queue.c` 的建流与选流；`panvk_cmd_gs_params.h` 的 `panvk_req_resource_mask`、`panvk_req_resource_stream_index` |
| heap 与直接绘制参数 | `VK-GTS-GEOM-HEAP` | 每条 GPU 队列一块的 poly heap 与各命令缓冲自己的堆描述符单元、两种汇点、直接绘制的两个参数缓冲与四块内存 | `csf/panvk_vX_gpu_queue.c` 的 `init_queue_poly_heap`、`cleanup_queue_poly_heap`；`csf/panvk_vX_cmd_poly_heap.c` 的 `cmd_init_poly_heap`、`cmd_poly_heap_cell`；`csf/panvk_poly_heap.h` 的 `panvk_poly_heap_init_plan`、`panvk_poly_heap_exec_plan`；`csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_upload_direct_params`、`gs_params_set_sinks`、`gs_heap_bound_ok`；`panvk_cmd_gs_params.h` 的 `panvk_gs_fill_direct_params` |
| 间接绘制与图元重启 | `VK-GTS-GEOM-IND` | setup 内核填参数与工作组数、图元重启展开、带计数的间接绘制循环、补起始顶点 | `csf/panvk_vX_cmd_gs.c` 的 `cmd_gs_prepare_gpu_params`、`cmd_gs_launch_chain`；`panvk_cmd_gs.h`、`panvk_cmd_gs_indirect.h`；`src/panfrost/libpan/geometry.cl` |
| 绑定、资源表与推常量 | `VK-GTS-GEOM-BIND` | 四段共用的资源表、每段的推常量、有几何着色器时顶点侧取自 rast 段的状态 | `csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_passthrough`；`csf/panvk_vX_cmd_draw.c` 的 `prepare_vs`、`prepare_push_uniforms`、`prepare_dcd`、`prepare_index_buffer`、`update_tls` |
| 直通几何着色器 | `VK-GTS-GEOM-PASS` | 为没有应用几何着色器的情形生成、缓存并绑定内部直通几何着色器，按输入图元原样输出 | `panvk_passthrough_gs.c` 的 `panvk_passthrough_gs_key_init`、`panvk_nir_passthrough_gs`；`panvk_vX_internal_gs.c` 的 `get_passthrough_gs`；`csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_passthrough`、`cmd_gs_bind_polygon_mode` |
| NIR 降低与编译次序 | `VK-GTS-GEOM-LOWER` | 四段的降低、rast 的输出修正与副作用条件、软件变体与后处理的先后 | `panvk_nir_lower_poly.c` 的 `panvk_nir_lower_poly_intrinsics`、`panvk_nir_lower_poly_to_compute`、`panvk_nir_guard_poly_threads`、`panvk_nir_fixup_rast_outputs`、`panvk_nir_guard_rast_writes`、`panvk_nir_postprocess`；`panvk_nir_lower_gs.c` |
| 软件顶点着色器 | `VK-GTS-GEOM-SWVS` | 按索引缓冲取顶点号、按实例号取实例、逐实例属性按顶点号取、软件变体的驱动集 | `panvk_nir_lower_poly.c` 的 `panvk_nir_lower_vs_sw`、`panvk_nir_lower_vs_sw_outputs`、`panvk_nir_lower_vs_sw_instance_attribs`；`panvk_cmd_gs_params.h` 的 `panvk_instance_attrib_get`；`csf/panvk_vX_cmd_draw.c` 的 `prepare_vs_driver_set`；`panvk_vX_shader.c` 的软件变体编译 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c` | 派发链、heap 分块、直接与间接参数、绑定内部几何着色器、变换反馈入口点 |
| `src/panfrost/vulkan/panvk_cmd_gs_params.h` | 派发链与参数缓冲的纯函数：尺寸检查、压缩统计地址、逐实例属性编码、图元重启与线宽判定、资源掩码 |
| `src/panfrost/vulkan/panvk_nir_lower_poly.c` | 四段共用的 NIR 降低与软件顶点着色器的改写；越界线程、计算阶段的形态、rast 输出补齐与写守卫转调 `src/panfrost/compiler/pan_nir_poly.c`（与 gallium 共用） |
| `src/panfrost/vulkan/panvk_passthrough_gs.c` | 内部直通几何着色器的键；NIR 生成转调 `pan_nir_poly.c` 的 `pan_nir_passthrough_gs`（与 gallium 共用） |
| `src/panfrost/vulkan/panvk_vX_device.c` | 汇点页、直通几何着色器缓存 |
| `src/poly/nir/poly_nir_lower_gs.c`、`src/poly/cl/geometry.cl` | 上游 poly 的拆段、rast 写流输出、pre-GS 截断与计数 |

## 能力、限制与开关

只有 v10 报几何着色器；v12、v13 能编过但不报。打开的总开关是环境变量 `RK_VK_GS`，建物理设备时读一次并写一行日志。本模块相关的项：

| 项 | 现状 | 说明 |
|---|---|---|
| `geometryShader` | v10 报 `true`，`RK_VK_GS=0` 时 `false` | 只在 v10 支持；v12、v13 不报 |
| `shaderTessellationAndGeometryPointSize` | 同上 | 与几何着色器一起开关 |
| `maxGeometryShaderInvocations`、`maxGeometryInputComponents`、`maxGeometryOutputComponents`、`maxGeometryOutputVertices`、`maxGeometryTotalOutputComponents` | 32、128、128、1024、1024，能力关掉时为 0 | 限制值照 Asahi 的 Vulkan 驱动；输出分量用本驱动的 `maxVertexOutputComponents` |
| `VK_EXT_transform_feedback` | 扩展表项与 `transformFeedback`、`geometryStreams` 两项特性都随能力开关；`RK_VK_GS=0` 时都不报 | 见[变换反馈](../transform-feedback/README.md) |
| `transformFeedbackDraw`、`transformFeedbackQueries` | 随总开关打开 | 见[变换反馈](../transform-feedback/README.md) |
| `pipelineStatisticsQuery` | v10 报 `true`，`RK_VK_GS=0` 时 `false`；9 个计数器都已接上 | 细分两项不在内，见[管线统计查询](../pipeline-stats/README.md) |
| `multiviewGeometryShader` | `false` | 不做，原因见下 |

`multiviewGeometryShader` 不报的原因：应用几何着色器的各段读 `gl_ViewIndex` 没有取法。多视图渲染通道里绑了几何着色器的绘制每个视图发一遍（见[设计的多视图渲染通道](design.md#多视图渲染通道)），这一遍的视图号只接进了顶点与域着色器的软件变体；应用几何着色器的 count、pre-GS、主 GS 与 rast 四段没有接，也没有开发板用例。内部直通几何着色器不读视图号，多视图渲染通道里仍然使用。

能力与开关的代码在 `panvk_vX_physical_device.c`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）、[几何、细分与流输出接线](../../../d3d12/gs-tess-so/README.md)（`D12-GTS`）、[图形](../../commands/graphics/README.md)（`VK-CMD-GFX`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：六段的派发与各微模块的工作原理、设计选择。
- [reference.md](reference.md)：图形 sysval 字段、`*_poly` 内部指令的对应、统计地址算式、推常量打包、开关与日志。
- [platform.md](platform.md)：v10 的 IDVS 与计算暂存寄存器、脏位、计算资源、线程本地存储。
- [testing.md](testing.md)：测试程序 `vkgeom` 的几何组、离线单测、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：丢弃日志的读法、各原因的查法、上板出过的问题。
