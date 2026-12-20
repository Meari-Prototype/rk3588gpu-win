# 多视口与裁剪数组的设计

本文件写视口记录与按号取值、硬件裁剪框与深度范围的并集、视口号占 varying 固定槽、片元阶段逐视口裁剪，以及这些做法的设计选择。

术语见 [多视口与裁剪数组](README.md)（`VK-RAST-VPORT`）的术语表。以下文件都指 `mesa/src/mesa-26.0.8/src/panfrost/` 下：`vulkan/panvk_viewport_array.c`、`vulkan/panvk_viewport_array.h`、`vulkan/panvk_viewport_array_nir.h`、`vulkan/panvk_polygon_mode_gs.c`、`vulkan/panvk_vX_shader.c`、`vulkan/panvk_vX_cmd_draw.c`、`vulkan/csf/panvk_vX_cmd_draw.c`、`vulkan/panvk_shader.h`、`compiler/bifrost/bifrost_compile.c`。

## 概述

Mali 没有视口结构，视口变换由编译器在顶点着色器里做。`nir_lower_viewport_transform` 把 `gl_Position` 按 `load_viewport_scale` 缩放、按 `load_viewport_offset` 平移（`bifrost_compile.c`）。这两个固有量平时来自图形 sysval 里 0 号视口的一组数（`panvk_vX_shader.c`）。

裁剪框寄存器 `SCISSOR_BOX` 只有一组。深度夹取寄存器 `LOW_DEPTH_CLAMP` 与 `HIGH_DEPTH_CLAMP` 各一个（`genxml/v10.xml`）。多个视口不能整套交给硬件。

四个微模块的分工：

- 视口数组与视口变换（`VK-RAST-VPORT-ARR`）建表、写地址并让顶点着色器按号取值。
- 硬件裁剪框与深度夹取（`VK-RAST-VPORT-HW`）把多个视口折成硬件能接受的一组值。
- 固定槽与视口号补写（`VK-RAST-VPORT-SLOT`）保证顶点端与片元端对同一个 varying 用同一个槽。
- 片元阶段逐视口裁剪（`VK-RAST-VPORT-FS`）补上硬件并集裁不掉的部分。

设备能力只在这四个微模块之上报一次：`multiViewport` 真、`maxViewports` 16、`viewportSubPixelBits` 8、`viewportBoundsRange` 保持 `{INT16_MIN, INT16_MAX}`。开关是 `panvk_has_geometry_shaders()`：架构是 v10 且 `RK_VK_GS` 不是 `0`。`maxViewports` 报到 16，因为报告值不能超过运行时视口动态状态数组的长度（`vk_limits.h` 的 `MESA_VK_MAX_VIEWPORTS`）。`viewportSubPixelBits` 取 8，与同一结构里的 `subPixelPrecisionBits` 同值；视口变换在顶点着色器里按浮点算，8 位对应 1/256 像素 `[推断]`。v9 及以前、v12 及以后报假与 1。

## VK-RAST-VPORT-ARR 视口数组与视口变换

### 触发条件

顶点、域或几何着色器写了 `gl_ViewportIndex`，或者应用绑定了多个视口时，绘制准备按需建立视口数组并写两条 sysval。编译期的后处理只在打开 `multiViewport` 时运行。

### 记录格式

一条记录 32 字节：前 16 字节放 scale，后 16 字节放 offset（`panvk_viewport_array.h` 的 `PANVK_VIEWPORT_ARRAY_ENTRY_SIZE`、`_SCALE_OFFSET`、`_OFFSET_OFFSET`）。

| 记录内偏移 | 内容 |
|---|---|
| 0 | `scale.x`、`scale.y`、`scale.z`、空分量 |
| 16 | `offset.x`、`offset.y`、`offset.z`、空分量 |

- 八个分量都是 32 位浮点，第四个分量不用。
- 着色器按 16 字节整条读一次，取前三个分量（`panvk_viewport_array.c` 的 `lower_viewport_load`）。
- 两个半条各按 16 字节对齐，数组按 16 字节对齐分配（`panvk_vX_cmd_draw.c`）。

x 与 y 的算式与 0 号视口那组 sysval 相同：`scale.x` 是宽的一半，`scale.y` 是高的一半；`offset.x` 是宽的一半加 x，`offset.y` 是高的一半加 y。z 的两个分量按深度约定分两种：`depth_clip_negative_one_to_one` 为真时缩放是 `(z1-z0)/2`、偏移是 `(z0+z1)/2`，否则缩放是 `z1-z0`、偏移是 `z0`。

深度范围先套一个下限：开深度裁剪、且 `|maxDepth - minDepth|` 小于 `PANVK_MIN_DEPTH_CLIP_RANGE`（37.7E-06）时，以原来的中心把范围扩大到 37.7E-06 宽（`panvk_viewport_depth_range`）。不套下限时，两者相等的范围会让深度裁剪失效。

### 数组的地址与分配

两个图形 sysval 指向这张表（`panvk_shader.h`）：

| 字段 | 位宽 | 含义 |
|---|---|---|
| `viewport_array.addr` | 64 | 数组的设备地址 |
| `viewport_array.count` | 32 | 活动视口个数 |

数组按"活动视口个数 × 32 字节"在命令缓冲内存里分配。要不要分配由纯函数 `panvk_viewport_array_needed` 判定，两项任一成立就分配：

- 视口多于一个。
- 这次绘制会运行的某个阶段有变体读数组地址。

读者的查法（`panvk_vX_cmd_draw.c`）：对命令缓冲里绑着的顶点、外壳、域、几何、片元着色器，逐个变体查它用到的 sysval 位图里有没有 `viewport_array.addr`，有就把这个阶段记进读者掩码。位图是编译结果，哪个变体读数组由它直接给出。驱动不按绘制路径的形状推断"哪个变体是硬件顶点阶段"：

| 绘制 | 读数组的变体 |
|---|---|
| 顶点着色器写非常量视口号，没有细分与几何着色器 | 顶点着色器的硬件变体 |
| 有细分、没有几何着色器，域着色器写视口号 | 域着色器的硬件变体 |
| 应用几何着色器写视口号 | 几何着色器的 rast 段 |
| 内部直通几何着色器（流输出、邻接拓扑、写内存的顶点阶段） | 直通着色器的 rast 段：移动过来的视口号槽在几何段里是 `per_vertex_input`，不再是常量 0 |
| 多边形模式几何着色器 | 主段按布局偏移读视口缩放，rast 段做视口变换 |

元操作的绘制只有顶点与片元两个阶段：应用绑着的外壳、域、几何着色器留在命令缓冲状态里，不参加这次绘制，判定时去掉这三个阶段的读者（`panvk_viewport_array_draw_stages`）。

遗漏任何一个读者时，分配被跳过，地址留 0，着色器按 0 地址访问全局内存，GPU 页错误，应用收到设备丢失。多算一个读者只多分配一条 32 字节的记录，判定因此取"任何绑着的变体读了就分配"。

分配与两个 sysval 只在两种绘制上做：活动视口（视口个数或视口数组，见"动态状态与管线切换时的重算"）或深度相关动态状态变脏的那一次，以及换绑着色器的那一次（绑定外壳、域、几何着色器与内部几何着色器都置顶点着色器脏位）。每次绘制之后全部脏位清掉，状态变了才重新置上（`panvk_vX_cmd_draw.c`、`panvk_cmd_draw.h`）。原因是一段脏位判断管着这一整段，而"新绑的着色器写了视口号"只有顶点着色器的脏位能反映；只看视口的脏位会遗漏换绑，地址留 0 时着色器按 0 地址读全局内存。

有读者的绘制分配不到内存时，命令缓冲进错误（`VK_ERROR_OUT_OF_DEVICE_MEMORY`，提交时报告给应用），日志写活动视口个数，不把留空的地址交给着色器。`set_gfx_sysval` 先比旧值，不同才写并置脏位，两次绘制之间状态没变就不多出指令（`panvk_cmd_draw.h`）。

### 按视口号取 scale 与 offset

编译期做一步后处理。写了 `gl_ViewportIndex` 的顶点着色器，`load_viewport_scale` 与 `load_viewport_offset` 换成全局内存读。地址是数组地址加"视口号 × 32"，再加半条在记录里的偏移；一次读四个 32 位分量，取前三个。做法只有编译器里的一份（`src/panfrost/compiler/pan_nir_lower_viewport_index.c` 的 `pan_nir_lower_viewport_index`），Vulkan 驱动与 gallium 驱动共用；Vulkan 驱动只给出数组地址与活动视口个数两项 sysval 的读法（`panvk_viewport_array.c` 的 `panvk_nir_lower_viewport_index`）。这一步排在编译器的后处理之后、图形 sysval 的降级之前（`panvk_vX_shader.c`）。

视口号的来源由编译器的次序保证。后处理（`bifrost_postprocess_nir`）在做视口变换之前调 `pan_nir_order_position_after_viewport_index`：把位置与视口号两项输出改成"临时变量加程序末尾的一次写"，末尾先写视口号、再写位置。视口变换插在位置的写之前，读视口参数时视口号一定已经求得，与视口号的计算方式无关：常数、实例号、分支里的几条写、`load_ssbo` 或纹理读出的值都一样。按视口号取数用的就是末尾那条视口号写的源值。

后处理在视口变换之后还有两步改动输出的写，取数要顺着它们留下的 `mov` 取值：

- `pan_nir_lower_noperspective_vs` 在程序写了普通 varying（`VARYING_SLOT_VAR0` 起）时，把位置写之前的输出写都挪到位置写之后。视口号的写因此排到了两条视口读之后。
- `pan_nir_lower_store_component` 在每条输出写之前插一条重拼源的指令；视口号只有一个分量，这条指令是 `mov`。它就插在挪过的视口号写之前，也在两条视口读之后。
- Vulkan 驱动在取数之前不做 `nir_opt_copy_prop`（`panvk_vX_shader.c` 的 `panvk_compile_nir`），这条 `mov` 留到取数时。视口号写的源因此总是排在两条读之后的 `mov`，源本身是标量还是向量的一个分量都一样。
- 取数时视口号写的源不先于某条读，就顺着 `mov`（`nir_scalar_chase_movs`）找到它的来源；来源先于读时，在第一条读之前取同一个分量，两条读都用它（`pan_nir_lower_viewport_index.c` 的 `lower_viewport_load`）。`mov` 不改值，取到的就是程序写入的视口号。

一致性测试里写视口号的三种程序都是这一形态：

| 程序 | 用例 | 视口号 |
|---|---|---|
| 顶点着色器 | `draw.*.shader_viewport_index.vertex_shader_N`、`fragment_shader_N` | `gl_VertexIndex / 6` [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/draw/vktDrawShaderViewportIndexTests.cpp:432] |
| 域着色器的硬件变体（poly 改成的顶点程序） | `draw.*.shader_viewport_index.tessellation_shader_N` | `gl_PrimitiveID / 2` [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/draw/vktDrawShaderViewportIndexTests.cpp:569] |
| 几何着色器的 rast 段 | `dynamic_state.*.vp_state.viewport_array` | `int(round(gl_in[i].gl_Position.z * 3.0))`，rast 段按本线程要输出的顶点号用 `bcsel` 选出 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/data/vulkan/dynamic_state/ViewportArray.geom:13] |

三种程序都写一个普通 varying（`out_color`），后处理之后视口号写的源都是排在两条读之后的 `mov`。取数只认"写的源先于读"时，三种程序的两条读都留成 0 号视口，日志写下面第三条约束里的那一行；开发板实测的程序名是 `(unnamed)`（顶点着色器的 NIR 没有名字时日志写这一串）与 `gs rast`。这时视口变换按 0 号视口做，片元阶段仍按视口号取自己的裁剪框，视口号不为 0 的图元画进 0 号视口、再被自己那一号的框裁掉，结果图不对。

三条约束：

- 视口号恒为常数 0（含驱动补写的 0）时，次序与取数都不做，仍读 0 号视口的 sysval。
- 位置或视口号的写不是常量偏移 0、32 位（视口号另须是一个分量）时，次序不改，取数不做，日志写一行原因。
- 顺着 `mov` 找到的来源也不先于某条读时（次序被后面的某一步打乱），那一条不换、仍读 0 号视口，日志写一行 `pan: vertex shader <名字>: a viewport scale/offset load is not dominated by the viewport index (compiler output order broken); that load keeps viewport 0 (#<n>)`（每进程前 8 次，此后每 64 次一行）。这是编译器的缺陷，现有流水线里不出现。

视口号不小于活动视口个数时按 0 号视口取。降出来的 NIR 先按无符号数比一次"视口号 < 活动视口个数"，条件为假时选 0。规范把这种情况留给实现决定，本项目取 0 号视口。

这条规则只有一份实现：编译器的 `pan_nir_viewport_array_index`。按视口号取数的三处都调它：顶点阶段的视口变换、片元阶段的逐视口裁剪框（都在编译器的 `pan_nir_lower_viewport_index.c`）、多边形模式几何着色器的视口缩放（`panvk_polygon_mode_gs.c` 经 `panvk_viewport_array_nir.h` 的 `panvk_nir_viewport_array_index` 调它）。越界的视口号因此在各阶段落到同一个视口。`panvk_viewport_array.h` 的 `panvk_viewport_array_index` 是同一条规则的 C 写法，供单测对照。

## VK-RAST-VPORT-HW 硬件裁剪框与深度夹取

### 一次绘制的裁剪框只算一份

每个活动视口的裁剪框是"视口矩形 ∩ 该视口的裁剪框"。一次绘制的全部裁剪框由 `panvk_viewport_scissor_state_init` 算成一个 `panvk_viewport_scissor_state`（`panvk_viewport_array.h`），驱动用到裁剪框的三处都从它取：

| 字段 | 内容 | 用在哪里 |
|---|---|---|
| `boxes` | 每个活动视口一条闭区间 `min_x`、`min_y`、`max_x`、`max_y` | 片元着色器读的逐视口数组（`panvk_vX_cmd_draw.c`） |
| `nonempty_mask` | 第 i 位为 1 表示第 i 个视口的框里有像素 | 全部为空时两面剔除（`csf/panvk_vX_cmd_draw.c` 的 `prepare_dcd`）；有空框时打开片元着色器的逐视口判断 |
| `hw_box` | 有像素的那些框的并集 | 硬件 `SCISSOR_BOX`（`csf/panvk_vX_cmd_draw.c` 的 `prepare_vp`） |

一条框的算式是 `panvk_viewport_scissor_box`：

- 视口的高可以为负，取 y 与 y+height 的最小值与最大值。
- 视口矩形与裁剪框都取整数部分，两者都按右开、下开求交。
- 交集的四个角夹到 `[0, 65536]`，再把上界减 1 成闭区间，结果在硬件寄存器的 16 位无符号范围内。
- 交集里没有像素时函数返回假，框写成 `min` 为 1、`max` 为 0 的反向框。

### 没有像素的交集

三种状态的交集没有像素：视口与自己的裁剪框只共一条边（左半视口配右半裁剪框）或完全错开；视口的宽或高取整后为 0；裁剪框的宽或高为 0。规范要求这样的视口一个片元都不产生。

空交集不能收成一个像素宽的闭区间。闭区间 `[32, 32]` 表示第 32 列有像素，落在公共边上的图元会在这一列画出颜色。空交集按下面三条处理：

- 逐视口数组里写反向框。片元着色器的判断是"像素小于 `min` 或大于 `max` 就丢弃"，四个比较都是无符号的，对 `min` 1、`max` 0 恒成立，这个视口的片元全部丢弃。
- 空的框不参加硬件并集。它不该放进任何像素，参加并集会把硬件框扩到它的角上。
- 全部活动视口的框都为空时（`panvk_viewport_scissor_culls_all`），硬件框写 `(0, 0)` 一格，同时 `prepare_dcd` 把正反两面都剔除，这一格里不留覆盖。硬件的面剔除不区分图元类型，点与线同样被剔除 `[推断]`。多边形模式几何着色器平时关掉的硬件剔除，在这种绘制上也打开。位置段仍然执行，流输出、查询与顶点阶段的内存写不受影响。

硬件 `SCISSOR_BOX` 不写反向框：反向框送进 `RUN_IDVS` 时，位置段里的流输出一条都不写（开发板实测，OpenGL 与 D3D 驱动的同一处置见 `src/gallium/drivers/panfrost/pan_fb_size.h` 的 `pan_fb_scissor_box`）。

### 硬件裁剪框写有像素的框的并集

`hw_box` 是有像素的那些框的并集（`prepare_vp`）。只有一个视口、框里有像素时，并集就是那一个框。

并集是外包络，不是每个视口自己的框。某个视口的图元落在别的视口的框里时，硬件不裁它。各视口自己的框要按视口号在片元着色器里判。

### 动态状态与管线切换时的重算

视口与裁剪框是动态状态，绑定管线时运行时把管线的静态值写进同一份动态状态。驱动不区分值来自 `vkCmdSetViewportWithCount`、`vkCmdSetScissorWithCount` 还是管线，只看脏位：

| 判定 | 置上的条件 | 按它重算的内容 |
|---|---|---|
| `panvk_viewports_dirty` | 视口个数或视口数组的脏位 | 0 号视口的 sysval、视口数组与 `viewport_array.count`、深度夹取寄存器 |
| `panvk_viewport_scissors_dirty` | 上一行，或裁剪框个数、裁剪框数组的脏位 | 硬件 `SCISSOR_BOX`、逐视口裁剪框数组与 `fs_viewport_scissor.count`、两面剔除（`DCD0`） |

两个判定是 `panvk_viewport_array.h` 里的函数，`panvk_cmd_draw.h` 的宏 `gfx_viewports_dirty` 与 `gfx_viewport_scissors_dirty` 把命令缓冲的脏位图传给它们。三处取自同一份 `panvk_viewport_scissor_state` 的内容按同一个判定重算，不会各自停在不同绘制的框上。

视口个数与视口数组是两个脏位，两个都要看。运行时设置视口时只比较这次设置覆盖的那几项（`src/vulkan/runtime/vk_graphics_state.c` 的 `SET_DYN_ARRAY`）。应用先设两个视口、换成一个（内容是原来的 0 号）、再换回原来的两个时，后两次只有视口个数的脏位置上，视口数组的脏位不置。只看数组脏位时，驱动沿用上一次绘制的视口个数：1 个换成 2 个之后，视口号 1 被当作越界落到 0 号视口。

逐视口裁剪框数组还在换绑顶点或片元着色器的绘制上重写：要不要视口数组、片元着色器读不读 `fs_viewport_scissor` 都随着色器变。每次绘制之后全部脏位清掉，状态没变的绘制不重算，命令流里不多出指令。

### 深度夹取与深度裁剪：寄存器写并集，片元阶段按所属视口再判一次

驱动对每个活动视口取深度范围，套 `panvk_viewport_depth_range` 的同一个下限。倒置的范围按小到大换过来。所有视口的最小值与最大值写进 `LOW_DEPTH_CLAMP` 与 `HIGH_DEPTH_CLAMP`（`prepare_vp`，取自 `panvk_viewport_depth_state` 的 `union_lo`、`union_hi`）。视口变换在顶点着色器里读到的深度范围也套同一个下限，两处一致（`panvk_vX_cmd_draw.c`）。

规范要求夹取用片元所属视口的范围，不是所有视口的并集：

> If `VkPipelineRasterizationStateCreateInfo::depthClampEnable` is enabled, z_f is clamped to [z_min, z_max], where z_min = min(n,f), z_max = max(n,f), and n and f are the `minDepth` and `maxDepth` depth range values of the viewport used by this fragment, respectively.
>
> 出处：原文见 `ext-src/vulkan-docs/chapters/fragops.adoc:1857`（Vulkan 规范 "Depth Clamping and Range Adjustment" 一节；源文件里的 `[eq]#...#` 标记改成下标写法，其余逐字）。

硬件只有一组夹取寄存器，装不下每个视口一对范围。并集不比任何一个视口自己的范围更紧：并集夹取放过的深度值可能超出所属视口的范围，得到的深度与规范不同。所以各视口范围不同时，片元着色器按视口号取所属视口的 `[lo, hi]` 再夹一次（`panvk_nir_lower_fs_viewport_depth_clamp`）：

- 寄存器仍写并集，不做得更紧。两处相叠时结果等于只按所属视口夹：所属视口的范围是并集的子集，先按并集夹、再按子集夹与直接按子集夹相同。
- 各视口范围相同、或只有一个视口时不要第二道，只写寄存器，零开销。
- 深度裁剪开着（`depthClampEnable` 为假）时没有夹取，同一条路改为按视口号丢弃，见下一节。

阵列与开关：每个活动视口一条 8 字节记录（`lo`、`hi` 两个 32 位浮点，`PANVK_FS_VIEWPORT_DEPTH_ENTRY_SIZE`），写在命令缓冲内存里，地址、活动视口个数与模式字走三个图形 sysval（`fs_viewport_depth_clamp.addr`、`.count`、`.clip_mode`，`panvk_shader.h`）。`count` 为 0 表示这次绘制不按视口号判，片元着色器整段跳过；`clip_mode` 为 0 时夹、非 0 时丢弃。写不写由 `panvk_fs_viewport_depth_mode`（活动视口多于一个、各视口范围不同；两个方向都要）与"绑的片元着色器读这几个字"一起定，与逐视口裁剪框那段同一个写法与同一条判脏路（`panvk_vX_cmd_draw.c`）。

片元着色器里那一段（编译器的 `pan_nir_lower_fs_viewport_depth_clamp`）：

1. 程序自己写深度时，每条深度输出写改成写一个临时变量；程序没写深度时在末尾补"深度 = 插值深度"（`load_frag_coord` 的 z）。
2. 在末尾的 `if (count != 0)` 里按视口号取记录（越界按 0 号视口，与另外两处同一条规则），再按模式字分两支：为 0 时把深度值先夹上界、再夹下界（NaN 也落回范围里），写回临时变量；非 0 时两个方向都比"小于"，落在本视口范围之外的片元丢弃（置 `uses_discard`）。
3. 末尾写一条深度输出。程序自己写深度时这一条取代原来的写，只此一条。

`count` 为 0 时整段只多两次推常量读与一条比较，深度值原样写出。

#### 深度裁剪：并集之外的裁掉了，并集与所属视口之间的没有

深度裁剪打开时硬件按 `[union_lo, union_hi]` 裁。规范要求按本视口的 `[minDepth, maxDepth]` 裁（Vulkan "Primitive Clipping" 一节与 `VK_EXT_depth_clip_enable`：深度裁剪打开时图元按 `0 ≤ z_c ≤ w_c` 裁，换到窗口坐标就是深度落在本视口的范围里）。各视口范围不同时，落在本视口范围之外、却还在并集里的图元逃过了硬件，`raster-vport-depthclamp` 第二笔（视口 0 深度范围 `[0, 0.5]`、视口 1 `[0.5, 1]`，顶点 z 1.5）里视口 0 那半的深度 0.75 就是这样画出红色：并集 `[0, 1]` 放过它，深度测试 LESS 对清成 1.0 的深度也通过。

同一条路因此也管裁剪一侧，与夹取共用同一份逐视口数组、同一个视口号 varying 与同一组 sysval，只在模式字上分开：`clip_mode` 非 0 时把深度落在本视口 `[lo, hi]` 之外的片元丢弃，深度值不改写（规范要求的是裁掉，不是夹到边界上）。

#### 性能代价：写深度的着色器没有提前深度测试与 FPK

补写的那条深度输出让 `writes_depth` 置上（`pan_compiler.c`），后端据此关掉提前深度测试与 FPK（`can_early_z`、`can_fpk`），深度与模板的更新改成着色之后（`MALI_PIXEL_KILL_FORCE_LATE`）。这份代价在本模块里已经付过：打开 `multiViewport` 的片元着色器都因逐视口裁剪带上丢弃（`uses_discard`），`can_early_z` 与 `can_fpk` 本来就是假（见[裁剪与剔除距离](../clip-cull/design.md)的"性能代价：深度与模板的提前更新和 FPK"）。补写深度因此只多一条深度源（`EMIT_ZS` 多带一个 z）与夹取那几条指令。

适用判据：只有"活动视口多于一个、各视口深度范围不同"的绘制在运行时执行这一道；其中开夹取的夹、开裁剪的丢弃。其余绘制的管线上仍有这段代码与这条深度输出，但 `count` 为 0，不读数组、不改深度值。

#### 不做第二份片元着色器二进制的原因

本可以用编译期的一位区分"要逐视口夹取"的片元着色器，省掉这条深度输出。没有这样做：

- 片元阶段只有一个变体（`panvk_shader_num_variants`），再编一份要新增一条"子着色器挂在父着色器上"的路（照 `polygon_mode_variants` 的写法），并把它带进序列化、管线缓存的键与创建路径。
- 那份二进制要在每个绑定的片元着色器上都编：应用打开 `multiViewport` 时（DXVK 与 vkd3d-proton 建设备时打开 `[推断]`）片元着色器的编译时间翻倍，而收益只有上面那一条深度输出——早在本模块打开逐视口裁剪时，提前深度测试与 FPK 就已经用不了。
- 运行时的开关与逐视口裁剪框那段同一个写法（`count` 为 0 整段跳过），照抄现成的判脏与 sysval 填写，命令流不变。

#### 剩下的限制

- 程序用 `EarlyFragmentTests` 时后端把片元写深度整条丢掉（`pan_nir_lower_fs_outputs_widen`），夹了或丢了都没有用：此时这一段不做，深度仍按并集判。
- 按样本写深度（写掩码不是第 0 位）与打包成 16 位的深度写不认：那一条不换，日志写一行 `pan: fragment shader <名字>: a depth output store is not a single 32-bit component at offset 0 ... depth keeps the range of all viewports`（每进程前 8 次，此后每 64 次一行），深度仍按并集判。
- 深度范围数组分配不到时个数留 0：片元着色器整段跳过，深度按并集判（与视口数组、逐视口裁剪框数组分配失败同一个处置，第一次写日志）。

### 不用硬件裁剪框数组的原因

v10 的原语标志里有一位 `Scissor array enable`（`genxml/v10.xml`）。数组的存放格式与硬件按哪个号选框未查到。搜过的词：`scissor_array`、`Scissor array`、`viewport index`、`VARYING_SLOT_VIEWPORT`。搜过的目录：`src/panfrost/genxml/`、`src/panfrost/compiler/`、`src/panfrost/lib/`、`src/panfrost/vulkan/`、`src/gallium/drivers/panfrost/`。只有一处解码器注释写着：裁剪框改成数组指针时，低 56 位是地址，高 8 位是个数（`genxml/decode_csf.c`）。元素的格式与选框规则没有查到。

本模块的改法只在 v10 那一支。v12 及以后按单个视口写 `VIEWPORT_HIGH`、`VIEWPORT_LOW` 的一段没有改（`csf/panvk_vX_cmd_draw.c`）。

## VK-RAST-VPORT-SLOT 固定槽与视口号补写

### 视口号占 varying 缓冲的固定槽

编译器排 varying 缓冲的规则是"特殊槽在前、一般槽在后"，每个槽 16 字节。特殊槽的字节偏移是 `16 × popcount(mask & BITFIELD_MASK(槽号))`；一般槽的字节偏移是 `16 × (popcount(mask) + 槽号 - VARYING_SLOT_VAR0)`。`mask` 取自 `pan_compile_inputs.fixed_varying_mask`（`bifrost_compile.c`、`pan_compiler.h`）。

`mask` 为 0 时视口号（槽号 23）与 `VARYING_SLOT_VAR0`（槽号 32）都算到偏移 0，两者撞车，打开 `multiViewport` 时要把视口号放进固定槽。

- 规则是一行判断：打开 `multiViewport` 时返回 `VARYING_BIT_VIEWPORT`，否则返回 0（`panvk_fixed_varying_mask`）。
- 顶点与片元两个阶段用同一个返回值，不看各阶段写了或读了什么（`panvk_vX_shader.c`）。原因见下文"片元着色器单独编译"。

只打开 `multiViewport`、没打开裁剪与剔除能力时的偏移：

| varying | 槽号 | 缓冲内偏移 |
|---|---|---|
| 视口号 `VARYING_SLOT_VIEWPORT` | 0 | 0～15 |
| `VARYING_SLOT_VAR0` | 1 | 16～31 |
| `VARYING_SLOT_VAR1` | 2 | 32～47 |

同时打开 `shaderClipDistance` 或 `shaderCullDistance` 时，`CLIP_DIST0` 与 `CLIP_DIST1` 两个槽排在视口号前面，视口号挪到槽 2。裁剪与剔除能力打开时的槽次序表在[裁剪与剔除距离的设计](../clip-cull/design.md)的"固定槽"一节。

不打开时驱动既不写也不读这个槽，一般 varying 的偏移与不打开这个能力时相同（`VAR0` 在 0～15）。

驱动按同一算式换算三处：

- 编译着色器时填掩码（`panvk_vX_shader.c`）。
- 绘制时发 varying 的属性描述符，偏移是 `1024 + 槽偏移`（`csf/panvk_vX_cmd_draw.c`）。
- 缓冲的槽数按槽号算：固定槽的个数加两个阶段里一般槽数的较大值，乘 16 是缓冲大小，写进 `VARY_SIZE`（同一文件）。v10 的 `output_count/input_count` 已经是一般 varying 的数量，固定槽排在 varying 表前部；不能用这两个数去扫描表的前几项，否则全能力开启时会把表尾的一般颜色遗漏。总槽数由 `panvk_varying_slot_count()` 统一计算，单测钉住"6 个固定槽 + 1 个一般槽 = 7"（`panvk_viewport_array_test.c`）。

只打开 `multiViewport` 时，只有视口号进固定槽，其它特殊 varying 按原样排一般槽，槽号与不打开这个能力时相同。Bifrost 的链接也按同一算式占位（`panvk_vX_shader.c` 的 `panvk_vX_shader_link`）；那条路上的 `multiViewport` 从不报告，占位为空，行为与不打开这个能力时相同。

### 没写视口号的着色器补写视口号 0

片元着色器按视口号槽里的值取裁剪框。视口多于一个时这段判断一定执行；槽里没人写时，片元着色器读到 varying 缓冲里的旧值，按别的视口的框丢弃片元。打开 `multiViewport` 时，驱动因此给每个可能是"最后一个写 varying 的阶段"的着色器补写视口号 0，自己写了视口号的程序不动（`panvk_nir_init_viewport_index`）：

| 着色器 | 补在哪里 | 谁把 0 写进 varying |
|---|---|---|
| 顶点着色器 | 入口块开头一条 | 没有细分与几何着色器时是它的硬件变体；软件变体的输出由内部几何着色器原样移动 |
| 域着色器 | 入口块开头一条 | 细分管线没有几何着色器时是它的硬件变体；软件变体的输出由内部几何着色器原样移动 |
| 几何着色器 | 每条发射顶点的指令之前各一条 | 它的 rast 段 |

- 输出是整型、平面插值。
- 外壳着色器不补：它的输出只进外壳输出缓冲。
- 几何着色器要逐个顶点补：发射一个顶点之后，输出变量的值未定义。
- 调用点排在 `nir_assign_io_var_locations` 与 I/O 降低之前：补的输出要先分到驱动位置，才计入 `varyings.output` 与缓冲的槽数。域着色器与几何着色器还要排在 poly 降低之前：poly 按 `outputs_written` 排顶点输出缓冲与 rast 段的输出（`panvk_vX_shader.c`）。

补写会把 `outputs_written` 的视口号位置位，但它不代表应用需要视口数组：

- 顶点着色器与域着色器的硬件变体：编译器看到视口号恒为常量 0，次序与取数都不做，保留原来的 0 号视口 sysval，不加 `viewport_array.addr/count` 读取与全局 load；应用写非常量视口号时才走数组（`pan_nir_lower_viewport_index`）。这条区分避免普通实例化、顶点属性除数与间接绘制被无关地改走数组路径。
- 几何着色器的 rast 段与内部几何着色器的 rast 段：视口号是从几何输出缓冲或顶点输出缓冲读回的值，不再是常量，视口变换读视口数组，按号取到 0 号视口。这种绘制要分配视口数组，片元着色器的逐视口判断在只有一个视口时也执行。

v10 上这一支走不到链接：v10 的 varying 属性描述符由绘制准备直接发，那里没有汇点逻辑（`csf/panvk_vX_cmd_draw.c`）；槽里能有值全靠上面的补写。"槽里没值时链接把片元着色器的这一项留成空格式 `PIPE_FORMAT_NONE`、属性描述符是汇点、读回 0"那一支只在 v6/v7 的 `link_shaders` 里，而那一档不报多视口，走不到本模块这段代码。

### 不用多视口的绘制

- 着色器：没写 `gl_ViewportIndex` 的程序，这一步返回"没有改动"。NIR、着色器二进制与两条视口 sysval 都不变。
- 命令流：视口只有 1 个、顶点着色器也没写视口号时，不分配数组，不写 `viewport_array.addr`，命令流里不多出指令。`viewport_array.count` 按原样写，值不变时不置脏位；没有着色器读这两个字段时也不写推常量。
- 寄存器：视口只有 1 个、框里有像素时，裁剪框与深度夹取的并集就是那一个视口的取值。框里没有像素时见"没有像素的交集"。
- varying 布局：掩码是 0，视口号不进固定槽，一般 varying 的槽号与不打开这些能力时相同。

## VK-RAST-VPORT-FS 片元阶段逐视口裁剪

### 触发条件

打开 `multiViewport` 时，`panvk_nir_lower_fs_clip_distances` 之外的另一段后处理 `panvk_nir_lower_fs_viewport_scissor` 编进片元着色器。这段代码在编译器的 `pan_nir_lower_fs_viewport_scissor`，与 gallium 驱动共用；Vulkan 驱动给出视口号输入变量与两项 sysval 的读法。运行时由 `fs_viewport_scissor.count` 决定这一次绘制走不走。

### 流程

硬件裁剪框是所有活动视口的并集。图元落在别的视口的框里时硬件不裁，片元着色器再按自己的视口号判一次。

编译器的 `pan_nir_lower_fs_viewport_scissor` 依次做这些：

1. 取视口号输入：位置 `VARYING_SLOT_VIEWPORT`、整型、平面插值。已有同槽输入时按原样用。
2. 读两个 sysval：活动视口个数按 32 位、数组地址按 64 位。
3. 个数为 0 时整段跳过，不动任何片元。
4. 视口号不小于个数时按 0 号视口取，与顶点阶段的取法相同。
5. 地址是"数组地址 + 视口号 × 16"，一次读四个 32 位整数。
6. 读片元自己的像素坐标（整数，原点左上），不用加了半个像素的插值坐标。
7. 像素落在 `[min_x, max_x] × [min_y, max_y]` 之外时丢弃。
8. 置 `fs.uses_discard`，后端据此走"片元可能被丢弃"的那条路。

两个 sysval 在图形 sysval 缓冲里的字段如下（`panvk_shader.h`）：

| 字段 | 位宽 | 含义 |
|---|---|---|
| `fs_viewport_scissor.addr` | 64 | 逐视口裁剪框数组的设备地址 |
| `fs_viewport_scissor.count` | 32 | 活动视口个数；0 表示这次绘制不做逐视口判断 |

两个字段的偏移由 `offsetof` 取，与结构体定义一致（`panvk_vX_shader.c`）。

绘制准备写这块数组（`panvk_vX_cmd_draw.c`）：

- 每个活动视口一条记录，16 字节，四个 32 位整数依次是 `min_x`、`min_y`、`max_x`、`max_y`，闭区间（`PANVK_FS_VIEWPORT_SCISSOR_ENTRY_SIZE`）。
- 内容是 `panvk_viewport_scissor_state` 的 `boxes`，与硬件 `SCISSOR_BOX` 取自同一次计算：有像素的框在 `[0, 65535]` 内，没有像素的框是 `min` 1、`max` 0 的反向框（见"没有像素的交集"）。
- 数组只在两个条件都成立时分配并写地址：绑的片元着色器读这个 sysval，且 `panvk_fs_viewport_scissor_needed` 为真。后者在两种情形下为真：这次绘制要用视口数组；或者有视口的框是空的。"要用视口数组"与上文视口数组的分配是同一个判定结果（`panvk_vX_cmd_draw.c` 的 `gfx_uses_viewport_array`，规则是 `panvk_viewport_array_needed`）：视口多于一个，或者这次绘制的某个阶段有变体实际读取 `viewport_array.addr`；不能只看 `outputs_written`，因为驱动补写的常量 0 也会置那一 bit。
- 个数写活动视口个数；没写数组时写 0。个数为 0 的绘制里片元着色器整段跳过。视口只有一个、没有阶段写视口号、框里有像素时，硬件框就是那一个视口的框，不需要逐视口判。
- 这一段按 `panvk_viewport_scissors_dirty` 加顶点、片元着色器的脏位重写，不与视口变换的 sysval 共用条件：应用只改裁剪框、不改视口时数组也要重写，否则片元着色器按上一次绘制的框丢弃。
- 记录编号就是视口号，越界按 0 号。
- `set_gfx_sysval` 先比旧值，不同才写并置脏位；没有着色器读这两个字段时不写推常量（`panvk_cmd_draw.h`）。

### 片元着色器单独编译

- PanVK 报 `VK_EXT_graphics_pipeline_library`，片元着色器可能与顶点着色器分开编，编译时不知道顶点阶段写了什么。
- 编不编这段只看设备的 `multiViewport` 能力位（`panvk_vX_shader.c`）。填 varying 掩码用的也是同一个能力位，两个阶段因此排出同一个布局。
- 开关不内联成常数：运行时按绘制填 sysval，一份二进制两种情形都能用。
- 预光栅化阶段没写视口号时，驱动在顶点、域或几何着色器里补写 0，片元着色器按 0 号视口判。
- 应用没打开 `multiViewport` 时这段不编进：两条 sysval 都不读，不加输入，不置 `uses_discard`。片元着色器的二进制与不打开 `multiViewport` 时的编法逐字节相同，单测核对。

### 性能代价：深度与模板的提前更新和 FPK

`uses_discard` 是编译期的静态位。应用打开 `multiViewport` 后，应用的每个片元着色器都带这一位，即使这次绘制只有一个视口、运行时的个数为 0：后端不能用 FPK（前向像素剔除），写深度、写模板或开着遮挡查询的绘制，深度与模板的更新一律改为着色之后（`MALI_PIXEL_KILL_FORCE_LATE`）；测试本身仍可提前。DXVK 与 vkd3d-proton 建设备时打开 `multiViewport` `[推断]`，这两层之上的所有写深度的绘制因此都付这份代价。机制、影响范围与上板测量方法与裁剪距离相同，见[裁剪与剔除距离](../clip-cull/design.md)的"性能代价：深度与模板的提前更新和 FPK"。

### 并发与加锁

- 编译期的后处理在着色器编译线程内进行，NIR 由该次编译独占。
- 绘制准备在命令缓冲录制线程内写命令流与描述符，由应用按 Vulkan 的外部同步保证串行。
- 能力位在建设备时读一次，之后只读。

## 依赖的原因

- 依赖编译器：视口变换那两条固有量由 `nir_lower_viewport_transform` 生成，剩下的由 `panvk_lower_sysvals` 降成 sysval（`panvk_vX_shader.c`）。
- 依赖编译器排 varying 缓冲：`bi_varying_base_bytes` 按 `pan_compile_inputs.fixed_varying_mask` 算槽偏移。驱动排缓冲的两处按同一算式，Bifrost 链接处只给视口号占位（`bifrost_compile.c`）。
- 依赖 Vulkan 运行时的视口动态状态：`maxViewports` 的上限是它的数组长度（`vk_limits.h` 的 `MESA_VK_MAX_VIEWPORTS`）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 各视口的裁剪框在片元着色器里按视口号判 | 硬件只有一组 `SCISSOR_BOX`；v10 的裁剪框数组格式与选框规则未查到，用不了 | 打开 `Scissor array enable`，由硬件按视口号选框 | `genxml/decode_csf.c` 的解码器注释；`genxml/v10.xml` |
| 硬件裁剪框与深度夹取写所有活动视口的并集 | 单组寄存器只能容纳一组值；并集不会裁掉任何视口的图元，剩下的逐视口判断由片元着色器补 | 只写 0 号视口的框；放弃深度夹取 | `csf/panvk_vX_cmd_draw.c` 的 `prepare_vp` |
| 视口号越界按 0 号视口取 | 规范把越界行为留给实现；取 0 号与顶点阶段选参数的规则一致，两处不会给出不同的视口 | 丢弃越界图元；按最后一个视口取 | `panvk_viewport_array.h` 的 `panvk_viewport_array_index` |
| 视口号进 varying 固定槽 | 掩码为 0 时槽号 23 与 `VARYING_SLOT_VAR0` 都算到偏移 0，顶点端写的视口号会盖住应用的第一个 varying | 把视口号留在一般 varying | `panvk_viewport_array.h` 的 `panvk_fixed_varying_mask`；`bifrost_compile.c` |
| 视口数组的分配条件按每个绑着的着色器的每个变体是否读数组地址判定 | 读者由编译结果给出：顶点着色器的硬件变体、域着色器的硬件变体、几何着色器的各段都可能是读者。按绘制路径逐种列举读者时，新增一种路径就要补一项，遗漏的那一种得到地址 0，GPU 页错误 | 只按顶点变体是否读地址判定；按顶点变体加几何着色器各段判定 | `panvk_viewport_array.h` 的 `panvk_viewport_array_needed`；`panvk_vX_cmd_draw.c` |
| 按视口号取下标的规则只写一份，三处调用 | 三处各写一份时，改一处会让同一个越界视口号在不同阶段落到不同的视口，单测也只能覆盖其中一份 | 顶点阶段、片元阶段、多边形模式几何着色器各写一份比较与选择 | 编译器的 `pan_nir_viewport_array_index` |
| 视口号先于位置由编译器的输出次序保证，按号取数只有编译器一份 | 视口变换插在位置的写之前；视口号写在位置之后、经内存读或分支求得时，取数之前视口号还没有定义。按出现的形态补"支配判定""重算""保留 0 号视口"的做法每次只覆盖一种写法，Vulkan 与 gallium 两份还会分叉 | 在已经改写好的视口变换里回填视口号；两个驱动各写一份 | `pan_nir_lower_viewport_index.c` 的 `pan_nir_order_position_after_viewport_index`、`pan_nir_lower_viewport_index` |
| 顶点、域、几何着色器没写视口号时补写 0 | 片元着色器按槽里的号判框，槽里要有值；写 varying 的阶段随管线不同（顶点着色器、域着色器、几何着色器的 rast 段），只补顶点着色器时细分与几何管线的槽没人写。顶点与域着色器补的常量 0 被 lowering 识别为空移动，不走数组路径 | 片元着色器缺输入时按 0 处理；只在顶点着色器里补 | `panvk_nir_init_viewport_index` |
| 没有像素的交集写成反向框，不进硬件并集；全部为空时硬件框写一格并两面剔除 | 规范要求空交集的视口不产生片元；一个像素宽的闭区间会在视口与裁剪框的公共边上画出一列或一行。硬件 `SCISSOR_BOX` 写反向框时位置段的流输出不写，硬件一侧因此用面剔除 | 宽或高为 0 时最大值不减 1，收成一个像素宽的闭区间；硬件 `SCISSOR_BOX` 写反向框；整次绘制不发 | `panvk_viewport_array.h` 的 `panvk_viewport_scissor_box`、`panvk_viewport_scissor_state`；`src/gallium/drivers/panfrost/pan_fb_size.h` 的 `pan_fb_scissor_box` |
| 硬件框、逐视口数组、两面剔除取自一次计算，按同一个判定重算 | 取整、求交、并集、夹取各写一遍时，两处的框会不同；各自判脏时，一处按新状态、另一处停在上一次绘制的状态 | 硬件并集与逐视口数组各写一个循环；逐视口数组与视口变换的 sysval 共用一个不含裁剪框的条件 | `panvk_viewport_array.h` 的 `panvk_viewport_scissor_state_init`、`panvk_viewport_scissors_dirty` |
| 活动视口的判脏同时看视口个数与视口数组两个脏位 | 运行时只比较这次设置覆盖的那几项，个数变了而这几项与数组里留着的旧值相同时只置个数的脏位 | 只看视口数组的脏位 | `panvk_viewport_array.h` 的 `panvk_viewports_dirty`；`src/vulkan/runtime/vk_graphics_state.c` 的 `SET_DYN_ARRAY` |
| 各视口深度范围不同又开着深度夹取时，在片元着色器里按视口号夹深度，硬件寄存器仍写并集 | 规范要求按片元所属视口的 `minDepth`/`maxDepth` 夹，硬件只有一组寄存器装不下每视口一对。并集不比任何一个视口自己的范围更紧，两处相叠时结果等于只按所属视口夹；范围相同或只有一个视口时不走第二道，零开销 | 只写并集（结果与规范不同）；只写 0 号视口的范围（别的视口的图元被夹错）；为这一位再编一份片元着色器二进制（片元阶段只有一个变体，要把子着色器的路径带进序列化与管线缓存；早在本模块打开逐视口裁剪时提前深度测试就已经用不了，收益只有一条深度输出） | 规范 "Depth Clamping and Range Adjustment" 一节；`panvk_viewport_depth_state`、`pan_nir_lower_fs_viewport_depth_clamp` |
| 深度范围套 37.7E-06 的下限 | `minDepth` 与 `maxDepth` 相等时缩放为 0，深度裁剪失效；以原中心扩到最小宽度可以保持裁剪行为 | 不处理相等的深度范围 | `panvk_viewport_depth_range` |

## 术语

术语见[术语表](../../../project/glossary.md)（`PRJ-GLO`）。
