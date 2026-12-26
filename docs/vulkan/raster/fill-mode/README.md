---
id: VK-RAST-FILL
title: 线框与点填充
paths:
  - mesa:src/panfrost/vulkan/panvk_polygon_mode_gs.h
  - mesa:src/panfrost/vulkan/panvk_polygon_mode_gs.c
  - mesa:src/panfrost/vulkan/panvk_shader.h
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/panfrost/vulkan/panvk_shader_variants.h
  - mesa:src/panfrost/vulkan/panvk_device.h
  - mesa:src/panfrost/vulkan/panvk_vX_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_internal_gs.c
  - mesa:src/panfrost/vulkan/panvk_instance.h
  - mesa:src/panfrost/vulkan/panvk_instance.c
  - mesa:src/panfrost/vulkan/panvk_polygon_mode_draw.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs_trace.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/libpan/geometry.cl
  - mesa:src/poly/prim.h
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/tests/panvk_polygon_mode_gs_test.c
  - mesa:src/panfrost/vulkan/meson.build
  - mesa:src/panfrost/vulkan/tests/meson.build
---
# 线框与点填充

上级：[光栅化补齐](../README.md)。

Mali 没有填充模式。应用把 `polygonMode` 设成 `VK_POLYGON_MODE_LINE`（线框）或 `VK_POLYGON_MODE_POINT`（点填充）时，按内部直通几何着色器同一套机制生成一个"多边形模式几何着色器"：输入三角形，算屏幕朝向，按剔除状态剔除，按原三角形给输出顶点的深度加深度偏移，输出线或点。线模式把三条边画成一条线带加图元重启，按应用给出的顶点序走；`PANVK_DEBUG` 含 `polygon_mode_line_list` 时改画三条独立的线段（线段列表），供开发板对照。三角形朝向作为平面插值输出，片元着色器在多边形模式打开时用它当 `gl_FrontFacing`。

## 职责

- 负责：多边形模式几何着色器的生成：键、屏幕朝向的算式、按剔除状态的丢弃、线与点的输出。
- 负责：三角形朝向输出的 varying 槽与固定槽掩码的排法。
- 负责：`cullMode` 与正面方向读的两个图形 sysval 字段。
- 负责：线框与点填充下的深度偏移：按原三角形的斜率与深度附件的最小可分辨差算偏移，加在输出顶点的深度上；这类绘制关闭硬件的深度偏移。
- 负责：绘制时什么时候绑这个几何着色器（选路）、两个 sysval 的填充、片元着色器的朝向开关。
- 负责：按输出图元取绘制模式、线宽与点大小；`fillModeNonSolid` 能力位。
- 不负责：直通几何着色器的派发链、heap 与计算段，归[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`）。
- 不负责：视口数组的格式与按视口号取参数，归[多视口与裁剪数组](../viewports/README.md)（`VK-RAST-VPORT`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 多边形模式几何着色器 | `VK-RAST-FILL-GS` | 键的哈希与比较、屏幕朝向算式、按剔除状态丢弃、深度偏移、线（线带或对照的线段列表）与点输出、线的顶点序、poly 拆出的动态形状 | `panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_gs_output_prim`、`panvk_polygon_mode_gs_output_corner`、`panvk_polygon_mode_gs_vertex_stride`；`panvk_polygon_mode_gs.c` 的 `panvk_polygon_mode_gs_key_init`、`load_viewport_params`、`screen_area_sign`、`depth_bias_offset`、`biased_position`、`line_strip_input_order`、`panvk_nir_polygon_mode_gs`、`move_outputs`；`panvk_polygon_mode_gs.h` 的 `panvk_polygon_mode_depth_bias_init`、`panvk_polygon_mode_odd_strip_vertex`、`panvk_polygon_mode_line_app_order`、`panvk_polygon_mode_swapped_flags`；`src/panfrost/libpan/geometry.cl` 的 `pan_gs_unroll_restart`（图元重启的索引带展开时另存对调标志） |
| 朝向槽与固定槽 | `VK-RAST-FILL-SLOT` | 朝向输出占 `VARYING_SLOT_FACE`、进固定槽掩码、绘制侧描述符加同一位 | `panvk_polygon_mode_gs.h` 的 `PANVK_POLYGON_MODE_GS_FACING_SLOT`、`panvk_polygon_mode_fixed_varying_mask`；`panvk_vX_shader.c`；`csf/panvk_vX_cmd_draw.c` |
| 绘制时的选路与输出图元 | `VK-RAST-FILL-DRAW` | 绑定条件、按填充画的日志、选路的诊断行、软件顶点变体、绘制模式与线宽、点大小、关闭硬件二次剔除与硬件深度偏移 | `csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_polygon_mode`、`polygon_mode_route_diag`、`cmd_gs_bind_passthrough`；`panvk_polygon_mode_gs.c` 的 `panvk_polygon_mode_diag_format`、`panvk_polygon_mode_diag_slot`；`csf/panvk_vX_cmd_draw.c` 的 `prepare_dcd`、`prepare_ds`；`panvk_vX_shader.c` |
| 片元朝向开关 | `VK-RAST-FILL-FS` | `gl_FrontFacing` 改成"开关 ? 朝向槽 : 硬件值"、开关 sysval 的填充 | `panvk_polygon_mode_gs.c` 的 `panvk_nir_lower_fs_polygon_facing`；`panvk_vX_cmd_draw.c` |

## 代码位置

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_polygon_mode_gs.h` | 键、朝向槽、固定槽掩码、sysval 布局、深度偏移参数按深度附件格式的取法、硬件剔除与硬件深度偏移的两个开关、生成与片元朝向开关的接口 |
| `src/panfrost/vulkan/panvk_polygon_mode_gs.c` | 键的哈希与比较；朝向算式、剔除、深度偏移、线与点输出的 NIR 生成；片元着色器 `gl_FrontFacing` 的朝向开关 |
| `src/panfrost/vulkan/panvk_shader.h` | 图形 sysval 里的 `polygon_mode`（cullMode 与正面方向）、`polygon_mode_depth_bias`（深度偏移的参数）、`polygon_mode_restart.swapped_flags`（展开内核存了对调标志的开关）与 `fs_polygon_mode.facing`（朝向开关）；着色器上的 `is_polygon_mode` 标志 |
| `src/panfrost/vulkan/panvk_vX_shader.c` | 固定槽掩码的 fillModeNonSolid 位；片元朝向开关的编译调用；软件顶点着色器变体在 fillModeNonSolid 打开时也编 |
| `src/panfrost/vulkan/panvk_device.h`、`panvk_vX_internal_gs.c` | 设备级按键缓存（`polygon_mode_gs`）与 `get_polygon_mode_gs`；选路诊断行已写过的状态组合位图 |
| `src/panfrost/vulkan/panvk_instance.h`、`panvk_instance.c` | 环境变量 `PANVK_DEBUG` 的 `polygon_mode` 一位：打开选路的诊断行；`polygon_mode_line_list` 一位：线模式改画线段列表；`polygon_mode_fifo_basic` 一位：线模式的位置 FIFO 格式退回 `Basic`；位置记录、绘制转储、对照变体与读回位置 FIFO 的各位（见 [testing.md](testing.md)） |
| `src/panfrost/vulkan/panvk_polygon_mode_draw.h` | 几何着色器输出图元到 `TILER_FLAGS` 的 `draw_mode` 的映射 `panvk_gs_rast_draw_mode`（绘制路径与离线单测共用）；绘制转储的布局 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_gs_bind.c`、`panvk_vX_cmd_gs.c` | 选路 `cmd_gs_bind_polygon_mode` 在 `panvk_vX_cmd_gs_bind.c`：绑定条件、按填充画的日志、与直通几何着色器的绑定槽共用；`cmd_gs_launch_chain` 发图元重启的展开内核时按 `panvk_polygon_mode_swapped_flags` 要对调标志，`gs_heap_bound_ok` 把标志区计入 heap 用量（在 `panvk_vX_cmd_gs.c`） |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | 绘制入口的选路调用；固定槽掩码与总槽数；绑定多边形模式 GS 时关闭 DCD 二次剔除与 `DEPTH_STENCIL` 描述符的深度偏移；绘制模式、线宽与点大小 |
| `src/panfrost/vulkan/panvk_vX_cmd_draw.c` | `cmd_prepare_draw_sysvals` 填剔除状态、深度偏移参数、对调标志的开关与朝向开关的 sysval |
| `src/panfrost/libpan/geometry.cl` | 图元重启的展开内核 `panlib_gs_unroll_restart`：入参 `swapped_flags` 不为 0 时为每个展开出来的图元另存一个字节的对调标志。改这个文件要重出预编译产物，见[预编译着色器](../../../umd-common/shader-compiler/precompiled/README.md) |
| `src/poly/prim.h` | 带的奇数号三角形的顶点映射 `poly_map_vertex_in_tri_strip`、对调标志的取值 `poly_tri_strip_prim_swapped` 与位置 `poly_unrolled_swapped_flag_address`；展开的 CPU 版 `poly_unroll_restart_swapped_cpu`（离线单测用它核展开的结果） |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | `fillModeNonSolid` 能力位 |
| `src/panfrost/vulkan/tests/panvk_polygon_mode_gs_test.c` | 离线单测，直接在 NIR 上运行同一段生成与拆段编译 |

单测由 `src/panfrost/vulkan/tests/meson.build` 注册为 `panvk_polygon_mode_gs`，只在 x86_64 主机、开了单测时编。

## 限制

- 与应用的几何着色器同用：本模块的几何着色器接不到应用几何段之后，换法并进应用几何着色器的一份变体（编几何着色器时一起编出 LINE、POINT 两份），按几何着色器输出的三角形剔除、换成线或点，有无细分相同，见[几何着色器模拟的设计](../../gs-tess-so/geometry/design.md#应用几何着色器的多边形模式变体)。应用几何着色器写多条顶点流时不编变体，按填充画并限次写一行日志（原因、模式、拓扑）；带流输出的几何着色器同样有变体，流输出捕获换法之前的三角形；输出点或线的几何着色器不进选路。
- 多视图渲染通道同用时同样按填充画并写日志：软件顶点着色器的多视图降低与几何链的配合未核对。这一条与"应用几何着色器没有变体"那一条合起来，是选路里按填充画的两种情形。没有应用几何着色器、顶点或域着色器带流输出时，内部多边形模式几何着色器带上流输出信息，按原三角形捕获（每图元 3 个顶点），光栅化换出的线或点；被流输出捕获、又被片元着色器声明为平直的槽，流输出捕获各顶点自己的值（捕获项改指一个只给流输出读的原值槽），光栅化仍取原三角形 provoking 顶点的值；原值槽共 6 个，被捕获的一般槽多于 6 个时，余下的槽在光栅化时按换出的各条边自己的 provoking 顶点取值，驱动写一行原因。带邻接的三角形正常画线框或点，只用三角形本身的三个顶点。
- 与应用的细分同用：直接与间接绘制都走细分接多边形模式的几何链，多边形模式的选路不区分直接与间接绘制，见[细分模拟的设计](../../gs-tess-so/tessellation/design.md#VK-GTS-TESS-COMPILE%20两个阶段的编译)与[细分模拟](../../gs-tess-so/tessellation/README.md)。
- 深度偏移加在裁剪之前的顶点深度上，与规范"偏移在裁剪之后"有三处出入：视口的 `minDepth` 等于 `maxDepth`（且没开深度裁剪）时窗口深度与顶点的 z 无关，偏移加不上；偏移后的深度超出视口深度范围时夹在范围的边界上，不是规范的 0 与 1；线跨过近平面或远平面时，夹持只作用在范围内的那个端点上。应用打开 `multiViewport` 时视口参数按第一个顶点的视口号取。算式见 [design.md](design.md) 的"深度偏移"一节。
- 线模式的位置 FIFO 格式取 `Extended`，与上游的 `Basic` 不同：`Basic` 下三角形带线框里一条接近竖直的边随同一次绘制里前面画过的顶点偏一列（CTS `dEQP-VK.rasterization.culling.back_triangle_strip_line` 与 `front_triangle_strip_reverse_line` 各 3 个错像素），`Extended` 下正确。两种格式的记录内容没有公开资料，偏差的机理未查明；扩展格式每个顶点的位置记录更大，只用在线模式的多边形模式绘制上。应用直接画的线、点与三角形仍按上游取，大多是 `Basic`，是否有同样的偏差未查明。`PANVK_DEBUG=polygon_mode_fifo_basic` 退回 `Basic`。依据与开发板事实见 [design.md](design.md) 的"线框的像素：三角形带与三角形列表的差别"与"位置 FIFO 格式"，上板判据见 [testing.md](testing.md)。
- 线框按应用给出的顶点序输出：三角形带的奇数号三角形与列表拓扑画同一个三角形时，交给硬件的三条边相同；图元重启打开的索引三角形带同样如此。
- 线框与点填充下，应用的平面插值属性不取原三角形的 provoking vertex 的值：线框的三条边各取三角形一个顶点的值（其中一条取到原三角形的 provoking vertex），点填充的三个点各取自己那个顶点的值。`gl_FrontFacing` 不受影响，它由几何着色器按原三角形算好、每个输出顶点写同一个值。
- 线框按边画、逐边硬件裁剪：跨近平面的三角形，近平面上新产生的切割边不画（硬件只裁线段，不补切边）。朝向对这类三角形按未裁剪投影的绕向算，与剔除同源自洽；与规范"裁剪后多边形的边界"的出入由 CTS（`dEQP-VK.clipping.` 带填充模式的用例）判。
- 距离槽经几何着色器移动的槽形沿用直通几何着色器的同一段搬法，GS 当生产者时 rast 段的槽形未核对，见[裁剪与剔除距离](../clip-cull/README.md)的"限制"一节；朝向槽自己的偏移已按编译器算式逐项核对（离线单测）。
- 打开 `fillModeNonSolid` 的设备上，每个顶点着色器多编一个软件变体（见 [design.md](design.md) 的"绘制时的选路"），不用于绘制时只是编译期多一份，硬件变体与命令流不变。

做法、算式与设计选择见 [design.md](design.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panfrost` 套件 | 本模块的主机单测 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost` |
| L3 | `VK-RAST-FILL:strip-cull` | 开发板切片（线带剔除） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-RAST-FILL:strip-cull` |
| L3 | `VK-RAST-FILL:cts` | 开发板切片（CTS） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-RAST-FILL:cts` |

## 本目录的文件

- 本文件：职责、组成、代码位置与限制。
- [design.md](design.md)：键、朝向算式、剔除、输出、带与列表的线框像素差别、选路、五项诊断与片元开关的做法与设计选择。
- [testing.md](testing.md)：离线单测的分组与用例，选路诊断行、位置记录、绘制转储、对照变体与读回位置 FIFO 的用法，`vkgeom -raster` 里填充模式的用例、判据与验证记录。
