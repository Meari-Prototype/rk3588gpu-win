---
id: VK-RAST-VPORT
title: 多视口与裁剪数组
paths:
  - mesa:src/panfrost/vulkan/panvk_viewport_array.h
  - mesa:src/panfrost/vulkan/panvk_viewport_array.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/panfrost/vulkan/panvk_shader_variants.h
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/panvk_cmd_draw.h
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_shader.h
  - mesa:src/panfrost/vulkan/tests/panvk_viewport_array_test.c
  - mesa:src/panfrost/vulkan/meson.build
  - mesa:src/panfrost/vulkan/tests/meson.build
---
# 多视口与裁剪数组

上级：[光栅化补齐](../README.md)。

本模块让一次绘制用多个视口。视口变换在顶点着色器里按视口号选，硬件收到的裁剪框与深度范围是所有活动视口的并集，各视口自己的裁剪框在片元着色器里判。

## 职责

- 负责：视口数组的记录格式、分配与地址。
- 负责：写了视口号的顶点着色器的视口变换参数，以及视口号越界时的取值。
- 负责：硬件裁剪框与深度夹取写所有活动视口的并集。
- 负责：片元着色器里按视口号取该视口的裁剪框、框外丢弃的代码，以及它读的数组。
- 负责：多视口相关的设备能力：`multiViewport`、`maxViewports` 与两个视口限值。
- 不负责：裁剪与剔除距离，归[裁剪与剔除距离](../clip-cull/README.md)（`VK-RAST-CLIP`）。
- 不负责：线框与点填充，归[线框与点填充](../fill-mode/README.md)（`VK-RAST-FILL`）。
- 不负责：层号与视口号的输出，归[着色器输出层号与视口号](../layer-viewport-output/README.md)（`VK-RAST-LVOUT`）。
- 不负责：采样位置，归[采样位置](../sample-locations/README.md)（`VK-RAST-SLOC`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 视口数组与视口变换 | `VK-RAST-VPORT-ARR` | 记录格式、数组的分配与两条 sysval、按视口号取 scale 与 offset、越界取值、深度范围下限 | 编译器 `pan_nir_lower_viewport_index.c` 的 `pan_nir_order_position_after_viewport_index` 与 `pan_nir_lower_viewport_index`；`panvk_viewport_array.c` 的 `panvk_nir_lower_viewport_index`（两项 sysval 的读法）；`panvk_viewport_array.h` 的 `panvk_viewport_array_index`、`panvk_viewport_depth_range`；`panvk_vX_cmd_draw.c` 的绘制准备 |
| 硬件裁剪框与深度夹取 | `VK-RAST-VPORT-HW` | 一次绘制的全部裁剪框（逐视口框、硬件并集、空交集）、逐视口深度范围与它们的并集、坐标夹取、全部为空时两面剔除、视口与裁剪框的判脏、不用硬件裁剪框数组 | `csf/panvk_vX_cmd_draw.c` 的 `prepare_vp`、`prepare_dcd`；`panvk_viewport_array.h` 的 `panvk_viewport_scissor_box`、`panvk_viewport_scissor_state_init`、`panvk_viewport_scissor_culls_all`、`panvk_viewport_depth_state_init`、`panvk_viewports_dirty`、`panvk_viewport_scissors_dirty` |
| 固定槽与视口号补写 | `VK-RAST-VPORT-SLOT` | 视口号进 varying 固定槽的掩码与槽数、没写视口号的顶点、域、几何着色器补写视口号 0、Bifrost 链接占位 | `panvk_viewport_array.h` 的 `panvk_fixed_varying_mask`、`panvk_varying_slot_count`；`panvk_viewport_array.c` 的 `panvk_nir_init_viewport_index`；`panvk_vX_shader.c` |
| 片元阶段逐视口裁剪与深度夹取 | `VK-RAST-VPORT-FS` | 片元着色器按视口号读裁剪框并丢弃、按视口号夹深度、它读的两组 sysval、逐视口裁剪框与深度范围两张数组的写入 | 编译器的 `pan_nir_lower_fs_viewport_scissor`；`panvk_viewport_array.c` 的 `panvk_nir_lower_fs_viewport_scissor`、`panvk_nir_lower_fs_viewport_depth_clamp`（视口号输入与两类 sysval 的读法）；`panvk_viewport_array.h` 的 `panvk_fs_viewport_scissor_needed`、`panvk_fs_viewport_depth_clamp_needed`；`panvk_vX_cmd_draw.c` 的绘制准备 |

## 代码位置

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_viewport_array.h` | 记录格式、按号取记录的下标规则、深度范围的下限算式、固定 varying 槽的算式、一次绘制的全部裁剪框与判脏、后处理的接口 |
| `src/panfrost/vulkan/panvk_viewport_array.c` | 把两条视口 sysval 换成按数组读的 NIR 后处理；补写视口号为 0；片元着色器按视口号丢弃 |
| `src/panfrost/vulkan/panvk_vX_shader.c` | 填 `fixed_varying_mask`；顶点、域、几何着色器的补写与片元阶段的调用点；Bifrost 链接里给固定槽占位 |
| `src/panfrost/vulkan/panvk_vX_cmd_draw.c` | 填记录、分配数组、写两组 sysval（视口数组、逐视口裁剪框） |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | `prepare_vp`：裁剪框与深度夹取的并集；`prepare_dcd`：全部裁剪框为空时两面剔除；varying 缓冲的槽数与属性描述符偏移 |
| `src/panfrost/vulkan/panvk_cmd_draw.h` | 视口与裁剪框判脏的两个宏 |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | 多视口的四项能力与限值 |
| `src/panfrost/vulkan/panvk_shader.h` | 图形 sysval 里的 `viewport_array` 与 `fs_viewport_scissor` |
| `src/panfrost/vulkan/tests/panvk_viewport_array_test.c` | 离线单测，直接在 NIR 上运行同一个后处理 |

单测由 `src/panfrost/vulkan/tests/meson.build` 注册为 `panvk_viewport_array`，只在 x86_64 主机、开了单测时编。

## 限制

- 各视口的深度范围不同、又开了深度夹取时，片元着色器按视口号把深度值夹到所属视口的范围（见 design.md 的"深度夹取"一节），硬件那组寄存器仍写并集。程序用 `EarlyFragmentTests`、或深度写不是单个 32 位分量时不做第二道，深度按并集夹；深度范围数组分配不到时同样按并集夹。
- 视口数组或逐视口裁剪框数组分配失败时，只按硬件并集画，图元会落到别的视口的框里。两种失败各在第一次时写一条日志（命令缓冲对象、字段 `viewports` 或 `scissors`、活动视口个数），之后只计数。
- 裁剪框写进数组或寄存器前夹到 `[0, 65535]`。坐标超出这个范围时按端点夹，超出的像素不再被丢弃。
- 视口与自己的裁剪框没有公共像素时，这个视口不产生片元。全部活动视口都这样时，驱动靠硬件两面剔除与片元着色器的反向框挡住片元；应用没打开 `multiViewport` 时片元着色器里没有那段判断，只有两面剔除。两面剔除对点与线图元的效果没有在开发板上单独看过。
- 只有 v10 打开这一档能力。v9 及以前、v12 及以后报 `multiViewport` 为假、`maxViewports` 为 1，片元着色器那段代码也不存在。
- 一个图元只有一个视口号：按平面插值取图元的顶点值，同一图元的各个片元取到同一个号。
- 顶点阶段写视口号这条路已实现。几何阶段写视口号时这个槽的排法未在开发板上核对；`vkgeom -raster` 的 `-gs` 两项随多视口一起上板看。
- 应用的几何着色器没写视口号时，驱动补写的 0 经几何输出缓冲回到 rast 段，rast 段的视口变换读视口数组。打开 `multiViewport` 的应用里，这种绘制每次都分配视口数组，片元着色器的逐视口判断在只有一个视口时也执行。
- 本模块改了 varying 缓冲的固定槽布局。分层渲染、几何着色器与流输出这三项的槽号也可能随之变化，上板时要同时回归这三项。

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
| L2 | `panvk_viewport_array` | 视口与裁剪框的单测 | `meson test -C <构建目录> panvk_viewport_array` |
| L3 | `VK-RAST-VPORT:cts-vpindex` | 开发板切片（视口号一致性） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-RAST-VPORT:cts-vpindex` |
| L3 | `VK-RAST-VPORT:raster` | 开发板切片（多视口） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-RAST-VPORT:raster` |
| L3 | `VK-RAST-VPORT:cts-depthclamp-mv` | 开发板切片（多视口不同深度范围 + 深度夹取） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-RAST-VPORT:cts-depthclamp-mv` |

## 本目录的文件

- 本文件：职责、组成、代码位置与限制。
- [design.md](design.md)：视口记录与取值、固定槽、硬件并集与片元判框的做法与设计选择。
- [testing.md](testing.md)：离线单测的分组与用例，`vkgeom -raster` 里多视口的用例与判据，开发板切片、判据汇总与验证记录。

## 术语

| 术语 | 定义 |
|---|---|
| 视口号 | 图元所属的视口下标，应用通过 `gl_ViewportIndex` 写出 |
| 视口数组 | 命令缓冲内存里每个活动视口一条 scale/offset 记录的表 |
| 逐视口裁剪框 | 片元着色器按视口号取的四个整数，闭区间 |
| 固定槽 | 进 varying 缓冲固定槽掩码的特殊 varying |
