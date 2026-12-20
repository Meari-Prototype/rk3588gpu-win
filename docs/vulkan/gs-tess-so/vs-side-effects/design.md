# 有副作用的顶点阶段的设计

本文件写为什么把写内存或用了子组运算的顶点阶段改为在计算上执行、编译时多编哪一份变体、绘制时怎样选路，以及多视图渲染通道里的做法。

- 文档号：`VK-GTS-VSSE`。

## 概述

v10 的硬件顶点着色会为无效索引投机执行。顶点着色器不写内存时，多执行的调用只影响性能，结果被丢弃。写存储缓冲、做原子或写存储图像时，多执行就是错的：写多、计数偏大、图像落在错误的像素。

本模块在应用打开 `vertexPipelineStoresAndAtomics` 时，把这种顶点着色器改为在计算上执行：管线编译时多编一份软件变体，绘制时绑一个不带流输出的内部直通几何着色器，派发链的第一步执行这份变体。域着色器用同一套规则：它的硬件变体也是 IDVS 的顶点着色器，软件变体由细分链之后的几何链第一步派发。编译与绘制用同一个判断，在 `panvk_vs_sidefx.h` 与 `panvk_tess.h` 里，驱动与离线单测共用。用了结果取决于通道组成的子组运算的顶点与域着色器经过同一条路，见下文"子组运算"一节。

## 依赖

- 依赖[几何着色器模拟](../geometry/README.md)（`VK-GTS-GEOM`）的直通几何着色器与派发链：本模块只决定绑不绑，绑定、键与派发都在那边。它完成之前本模块无法在开发板上验证。
- 依赖[几何着色器模拟](../geometry/README.md)的软件顶点着色器：副作用只执行一遍，靠的是它按派发网格取顶点号。
- 被测试程序 `vkgeom -sidefx` 的顶点段两项依赖。

## 为什么改走计算路径

顶点着色由 IDVS 的硬件完成，硬件按索引范围发起顶点着色，索引无效的顶点也会运行 [参考: src/util/driconf.h:636-638]。

上游把这个能力留给 v13 及以上：v13 起硬件不再投机引用无效索引，能力位由 driconf 的 `pan_enable_vertex_pipeline_stores_atomics` 控制，缺省关；说明里写明老一代硬件不能这么做 [参考: src/util/driconf.h:636-638]。本驱动在 v10 上也报这一位：顶点阶段写内存时走本文这条计算路径，几何着色器自己的内存写只在主 GS 里执行一遍（见[几何着色器模拟的副作用条件](../geometry/design.md#副作用的执行条件)）。

走计算路径之后，顶点调用的个数由派发网格决定，不再由硬件的索引范围决定：

| 绘制 | 派发网格 | 顶点调用数 |
|---|---|---|
| 非索引 | （顶点数，实例数，1） | 顶点数 × 实例数 |
| 带索引 | （索引数，实例数，1） | 索引数 × 实例数 |

带索引时一个顶点被两个索引引用就执行两次。规范允许实现按索引逐个调用，也允许只对不同的索引调用一次 [网页: https://registry.khronos.org/vulkan/specs/latest/man/html/VkPhysicalDeviceFeatures.html]。本驱动按索引逐个调用，`vkgeom -sidefx` 的带索引用例因此按范围判。

## 编译：多编一份软件变体

两个条件都成立才编：

| 条件 | 从哪来 |
|---|---|
| 应用打开了 `vertexPipelineStoresAndAtomics` | `compile_shaders` 传下来的 `enabled_features` |
| 这个阶段写内存 | NIR 的 `nir_shader_info::writes_memory`：存储缓冲写、原子、图像写都置这一位 |

`writes_memory` 只在上面能力打开时才收集与保存。理由有两条。

`spirv_to_nir` 不收集这一位，驱动在 `panvk_lower_nir` 末尾才收集一次，而多编变体的判断在它之前。能力没报时应用打不开它，不收集就让这一位恒为假，编译路径与没有这套机制时逐条相同。

变体是 `PANVK_VS_VARIANT_SW`（域着色器是 `PANVK_TES_VARIANT_SW`），按 `VERTEX` 阶段、非 IDVS 编（`no_idvs`）。派发链第一步用 `RUN_COMPUTE` 按工作组 1×1×1 发它。

其他情形也编同一份软件变体，与本模块无关：下一阶段有几何着色器、顶点着色器带流输出、应用打开了 `fillModeNonSolid`。域着色器的软件变体另有两条理由：下一阶段有几何着色器、自己带流输出。

## 绘制：选路

选路在 `cmd_gs_bind_passthrough`，每次绘制在生成直通几何着色器之前调一次。判断是 `panvk_vs_sidefx.h` 的 `panvk_vs_compute_route_needed`，与编译时"要不要多编软件变体"是同一个函数：要绑的绘制，软件变体一定编了。顶点着色器与域着色器各有一支，判据相同，分别传自己的 `writes_memory`、`uses_lane_ops` 与本阶段是否在 `subgroupSupportedStages` 里。下表是写内存一项；子组一项为真时同样绑直通几何着色器。

| 能力位 | 写内存 | 走哪条路 |
|---|---|---|
| 关 | — | 硬件阶段，与没有这套机制时相同 |
| 开 | 否 | 硬件阶段，与没有这套机制时相同 |
| 开 | 是 | 绑不带流输出的直通几何着色器，这个阶段走计算 |

渲染通道是不是多视图、这个阶段写不写位置，都不是选路的输入。多视图渲染通道里绑上以后每个视图发一遍（见[多视图渲染通道](#多视图渲染通道)）；不写位置时图元不画（见[不写位置的顶点阶段](#不写位置的顶点阶段)）。

绑上直通几何着色器以后，与"应用有几何着色器"的绘制经过同一条派发链。软件变体写顶点输出缓冲，rast 段逐个输出顶点重新执行几何着色器，硬件画它输出的图元。

几种相邻情形：

- 应用绑了几何着色器：本模块什么都不做。应用的几何链第一步本来就是软件变体，顶点调用按派发网格走，副作用已经正确。管线里同时有域着色器与应用的几何着色器时，几何链的第一步是域着色器的软件变体，域着色器的副作用同样已经在计算路径上。
- 顶点着色器带流输出：直通几何着色器照旧带流输出，副作用同样在计算路径上执行。
- 应用打开 `fillModeNonSolid` 且多边形模式是 LINE 或 POINT：绑定槽由多边形模式几何着色器占着，`cmd_gs_bind_passthrough` 直接返回。那套链的第一步同样是软件变体，副作用照样只执行一遍。
- 应用用细分：细分链的第一步本来就是软件顶点着色器，应用顶点着色器的副作用已经在计算路径上；域着色器写内存时由细分链之后的几何链接手（见下一节）。
- 元命令内部绑的图形管线：不选路。

应用建设备时打开这一位，写内存的顶点阶段就走计算路径。没打开时不多编变体、不改路，二进制与命令流与没有这套机制时相同。例外是多视图渲染通道：那里硬件变体另有一次 `nir_lower_returns`（见[多视图渲染通道](#多视图渲染通道)），它在 `view_mask` 非零时都做，与这一位无关。

## 子组运算

顶点或域着色器用了结果取决于通道组成的子组运算时，硬件顶点阶段有两个问题：投机执行的无效索引也占通道；IDVS 把同一份程序拆成位置段与 varying 段两次执行，两次的通道组成可以不同。上游因此不在顶点阶段报告子组 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_physical_device.c:1061-1068]。在计算上执行时，一个通道对应一个真实的顶点调用，结果按计算着色器的子组规则确定。

| 条件 | 从哪来 |
|---|---|
| 物理设备报告的 `subgroupSupportedStages` 含本阶段（顶点看顶点位，域看细分求值位） | `phys_dev->vk.properties`；仅在几何链可用时含这两个阶段 |
| 本阶段用了结果取决于通道组成的子组运算 | `panvk_nir_uses_lane_dependent_subgroup_ops`，在 `panvk_lower_nir` 之前、收集 `writes_memory` 的同一处判断，结果存为 `uses_lane_ops` |

- 两个条件都成立时为真（`panvk_vs_lane_ops_sw_variant_needed`），与写内存一项取"或"后交给编译与绘制两处（`panvk_vs_compute_route_needed`）。没有子组运算的着色器这一项为假，变体个数与二进制不变。
- `uses_lane_ops` 仅在阶段位含本阶段时置真。阶段位不含时它保持假，着色器按硬件顶点阶段编，读回到阶段位含本阶段的进程里也不会去找没编的软件变体。`subgroupSupportedStages` 是编译环境的一项，进 `pipelineCacheUUID`、`shaderBinaryUUID`、着色器缓存键与导出的二进制。
- 这一项不看 `vertexPipelineStoresAndAtomics`：子组运算不是副作用，应用不需要打开这个能力。
- 计入哪些运算、阶段位的取值与降级日志见[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/design.md)（`UMC-CC-SM6`）。

## 不写位置的顶点阶段

顶点（或域）着色器可以一次都不写 `gl_Position`。这时图元的位置是未定义值，驱动要按"画不出图元"处理，分三处：

| 处 | 做什么 | 位置 |
|---|---|---|
| 直通几何着色器 | 源阶段不写位置时给每个输出顶点补一个 NaN 位置，`outputs_written` 加上位置位、`inputs_read` 不加 | `panvk_passthrough_gs.c` 的 `panvk_nir_passthrough_gs` |
| 绘制 | 硬件顶点阶段不写位置时不发 rast，改发一次全屏屏障绘制（`cmd_fb_barrier`），让 tiler 覆盖整个渲染区域。例外：几何着色器带流输出信息时 rast 照发、屏障绘制照补，因为捕获是 rast 段写的（见[变换反馈的"不写位置时"](../transform-feedback/design.md#不写位置时)） | `csf/panvk_vX_cmd_draw.c` 的 `panvk_cmd_draw`、`pre_raster_writes_position`；`panvk_cmd_gs_params.h` 的 `panvk_gs_rast_needed` |
| 多视图 | 与写位置时相同，每个视图发一遍派发链：副作用按视图、按顶点各执行一次。每一遍都不发 rast，各补一次全屏屏障绘制 | `csf/panvk_vX_cmd_draw.c` 的 `draw_per_view`、`panvk_view_index.h` |

补 NaN 位置的理由有两条：一是仍发 rast 的绘制里，源阶段不写位置时 rast 段没有位置可写，位置 FIFO 里没有合法写，tiler 报 `DATA_INVALID_FAULT`；二是读未写的位置槽会画出未定义图元。NaN 位置被光栅化器丢弃，图元一个都不产生。

两条路各管一段，设备丢失的归因按路径分开。直接绘制不发 rast：`panvk_cmd_draw` 判出不写位置后直接返回，只补一次全屏屏障绘制，位置 FIFO 里因此没有写，也没有 rast 去读它，设备丢失靠"不发 rast"避开，与 NaN 位置无关（开发板实测，np1 与 np4 的单视图 v0 是直接绘制，改前设备丢失，改后不再出现）。间接绘制不改路（见下文），仍发 rast，NaN 位置管的是这一段：直通几何着色器的 rast 段有合法位置可写，读到的也是 NaN，图元被光栅化器丢弃。直接绘制里带流输出的直通几何着色器也发 rast，同样靠这份 NaN 位置。

不发 rast 的理由是清屏色：PanVK 的清屏是渲染目标描述符里的 tile 清屏位，只有 tiler 发出的 tile 才写回。一个图元都没覆盖时没有任何 tile 写回，帧缓冲保持分配时的内容而不是清屏色，判据要求整幅是清屏色的用例因此失败（开发板实测，86 条 `Unexpected color found at pixel (0, 0)`）。全屏屏障绘制的 DCD 读写掩码都是 0，只让 tiler 覆盖整个渲染区域、不写任何像素，各 tile 按描述符的清屏位清成清屏色并写回；同一子通道里先前绘制写下的内容不受影响。

判据取最后一个光栅化前阶段：应用绑了几何着色器时是它的 rast 段，有细分时是域着色器的硬件变体，其余是顶点着色器的硬件变体。内部两种几何着色器（直通与多边形模式）只搬源阶段的位置，源阶段不写时按源阶段判。

间接绘制与带计数的间接绘制不按这一位改路。`writes_position` 取自着色器变体（`outputs_written`），录制期就能判，与绘制参数在不在 GPU 上无关；不改路的原因是这三条间接路径各自是独立的函数：有几何着色器时走 `panvk_cmd_draw_gs_indirect`，有细分时走 `panvk_cmd_draw_tess_indirect`，其余走 `panvk_cmd_draw_indirect` 里的普通 IDVS 分支。本次没有改这三处，间接绘制的行为与改前相同。

## 域着色器

域着色器的硬件变体由 `poly_nir_lower_tes` 改成 `VERTEX` 阶段，作 IDVS 的顶点着色器，与顶点着色器同一类投机执行。因此写内存时按同样的规则改走计算路径：

1. 编译时多编一份 `PANVK_TES_VARIANT_SW`。判据是 `panvk_tes_sw_variant_needed` 的四个理由：下一阶段有几何着色器、自己带流输出、应用打开了 `fillModeNonSolid` 且绘制时多边形模式可能不是填充、要在计算上执行（写内存一项或子组一项成立）。
2. 绘制时 `cmd_gs_bind_passthrough` 的域着色器分支按 `panvk_vs_compute_route_needed` 选路。要改路时绑不带流输出的直通几何着色器，键里的输入图元取细分输出图元（点、线或三角形，不是应用的补丁列表），输出位取域着色器软件变体的 `outputs_written`。
3. 细分链照发（软件顶点着色器写控制点、外壳着色器、细分器），之后几何链的第一步是域着色器的软件变体：网格取细分器写的索引数，一个索引一次调用，副作用每个域点只执行一次。

域着色器写内存、应用又绑了几何着色器时不需要额外绑直通几何着色器：几何链的第一步本来就是域着色器的软件变体。间接绘制的细分链没有与几何链串起来，这类绘制被丢弃并限次写原因日志（见[细分模拟的限制](../tessellation/README.md#间接细分接几何着色器)）。

## 多视图渲染通道

多视图渲染通道里，写内存的顶点阶段的选路与单视图渲染通道里相同：绑直通几何着色器，软件变体在计算上执行。这样的绘制每个视图发一遍，机制属于几何链，见[几何着色器模拟的多视图渲染通道](../geometry/design.md#多视图渲染通道)。对本模块有三点：

| 项 | 做法 | 位置 |
|---|---|---|
| 副作用的次数 | 软件变体不做按视图的循环，函数体只有一份；每一遍派发一次，网格是（顶点数，实例数，1）。副作用因此按视图、按顶点各执行一次 | `panvk_view_index.h` 的 `panvk_vs_variant_loops_views`、`panvk_gs_view_passes` |
| `gl_ViewIndex` | 软件变体读图形 sysval 的 `vs_sw.view_index`，绘制准备按这一遍的视图填 | `panvk_view_index.h` 的 `panvk_nir_lower_sw_view_index`；`panvk_vX_cmd_draw.c` 的 `cmd_prepare_draw_sysvals` |
| 位置 | rast 段每一遍写一份位置，这一遍的 `view_mask` 只留这个视图的一位 | `csf/panvk_vX_cmd_draw.c` 的 `set_tiler_idvs_flags` |

不用硬件顶点着色器的原因：硬件为 3 个顶点的绘制发起 4 次顶点着色，每个视图的计数是 4（开发板实测，一致性测试 `pipeline.*.no_position.*.ssbo_writes.{multiview,device_index_as_view_index}.v1` 的原文是 `got 4 but expected 3`）。

硬件变体仍然编，多视图降低也仍然做：没有几何链的多视图绘制用硬件变体一次画完，写内存的顶点着色器的硬件变体不被执行，驱动只读它的输出位与 varying 表。降低之前先调 `nir_lower_returns`，删掉函数末块的 `return`。不先降 return 时，末块以 `return` 结尾的着色器把函数体插回循环会触发 `src/compiler/nir/nir_control_flow.c` 的 `stitch_blocks` 断言（调试构建），发布构建里静默删掉循环的增量与回边。

上游在 `nir_lower_multiview` 之前有一条断言，要求着色器不写内存。应用打开 `vertexPipelineStoresAndAtomics` 之后，写内存的顶点着色器在多视图渲染通道里是合法组合，这条断言因此在本模块生效时跳过；`nir_lower_multiview` 本身不看写内存，跳过的只是断言。

域着色器的多视图组合被能力位挡住：设备不报 `multiviewTessellationShader`，应用无法创建这样的管线。域着色器的软件变体同样从 sysval 读视图号，绘制同样每个视图发一遍，但硬件变体没有多视图降低，这一组合没有验证。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 写内存的顶点着色器改为在计算上执行，绑不带流输出的直通几何着色器 | v10 的硬件顶点着色会为无效索引投机执行，写内存时多执行就是错；软件变体按派发网格调用，每个顶点每个实例一次 | 在硬件顶点阶段挡越界调用：索引范围由硬件发起，挡不住 | [参考: src/util/driconf.h:636-638]；开发板实测 |
| 只在应用打开 `vertexPipelineStoresAndAtomics` 时收集 `writes_memory` 并多编变体 | 不打开能力的程序编出的二进制与命令流不变 | 无条件收集与多编：二进制变大，编译路径多一条分支 | `panvk_vX_shader.c` |
| 多视图渲染通道里绑了几何着色器的绘制每个视图发一遍，软件变体不做按视图的循环 | 副作用按视图、按顶点各执行一次；rast 段与单视图渲染里的是同一份程序，选路不用区分多视图与写不写位置 | 走硬件顶点着色器：每个视图多执行一次（开发板实测 4，应为 3）。在软件变体里循环并让 rast 段写每视图位置：顶点输出缓冲、直通几何着色器与 rast 段都要另有一套每视图的布局 | `panvk_view_index.h`、`csf/panvk_vX_cmd_draw.c`；开发板实测 |
| 不写位置时不发 rast，改发一次全屏屏障绘制 | 清屏是 tile 清屏位，没有 tile 写回时帧缓冲保持分配时的内容而不是清屏色；屏障绘制只让 tiler 覆盖整个渲染区域、不写像素，先前绘制的内容不受影响 | 用 `CmdClearAttachments` 补清屏：会擦掉同一子通道里先前绘制写下的内容 | `csf/panvk_vX_cmd_draw.c`；开发板实测 |
| 直通几何着色器给不写位置的源阶段补 NaN 位置 | 位置 FIFO 没有合法写时 tiler 报 `DATA_INVALID_FAULT`；NaN 位置被光栅化器丢弃，图元不产生 | 让 rast 段读未写的位置槽：画出未定义图元 | `panvk_passthrough_gs.c`；`src/poly/nir/poly_nir_lower_gs.c` |
| 硬件变体的多视图降低之前先调 `nir_lower_returns` | 末块以 `return` 结尾的着色器把函数体插回按视图的循环时，`stitch_blocks` 在调试构建里断言、发布构建里静默丢掉循环；先删 return，循环完整保留 | 改 `src/compiler/nir` 的 `stitch_blocks`：不在本模块的范围内 | `panvk_vX_shader.c`；开发板实测 |
| 域着色器写内存时按同一套选路，绑直通几何着色器并让域着色器软件变体在几何链第一步执行 | 域着色器的硬件变体也是 IDVS 的顶点着色器，投机执行同样会多执行副作用；细分链与几何链已经能首尾相接 | 另写一条细分专用的计算路径：要复制外壳与细分器的派发次序 | `csf/panvk_vX_cmd_gs.c`、`panvk_tess.h` |
| 用了结果取决于通道组成的子组运算的顶点与域着色器经过同一条路，两项取"或" | 硬件顶点阶段的投机执行与两段拆分使子组结果没有保证；编译与绘制共用一个纯函数，选路不另起一套 | 报告顶点阶段、仍按 IDVS 编：投机执行的通道与两段的通道组成被子组运算看到 | [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_physical_device.c:1061-1068] |
| 间接细分的域着色器写内存时不改路，丢弃并写原因 | 间接细分与几何链的输入量都在 GPU 上，两条链没有串起来；静默走硬件会算错副作用 | 静默走硬件域着色器：副作用多执行且应用查不出来 | `csf/panvk_vX_cmd_draw.c`、`csf/panvk_vX_cmd_gs.c` |

## 术语

术语见[术语表](../../../project/glossary.md)（`PRJ-GLO`）。
