# 几何着色器模拟的设计

本文件写几何着色器模拟的工作原理、各微模块的流程、并发规则与设计选择。

- 文档号：`VK-GTS-GEOM`。

## 概述

`src/poly` 把应用的几何着色器改写成四段程序，驱动按[派发链](../README.md#派发链的六步)的次序派发。四段都只看自己的输入：主 GS 与 count 从 `poly_vertex_params` / `poly_geometry_params` 读网格与缓冲地址，主 GS 写输出索引缓冲或数量；pre-GS 只读写这两个参数缓冲（流输出偏移与统计）；rast 只认 poly 写进 rast 自己的输出、索引缓冲与 `poly_geometry_params`。

I/O 降低与四段拆分写在 `panvk_nir_lower_gs.c`，各段通用的内部指令降低写在 `panvk_nir_lower_poly.c`。

## 依赖

- 依赖 Vulkan 命令执行（`VK-CMD`）：派发链要往顶点/分块命令流里录计算与 IDVS，需要它提供命令流、屏障与子队列提交。它完成之前本模块无法在开发板上验证。
- 变换反馈、管线统计查询与有副作用的顶点着色器依赖本模块，原因写在那三个小模块的 design.md。

## VK-GTS-GEOM-CHAIN 派发链与段序

### 流程

当绘制绑了几何着色器、或绑了内部直通几何着色器时，命令流按以下次序发作业：

1. 软件顶点着色器：`cmd_gs_launch_compute` 按（顶点数，实例数，1）× 工作组 1×1×1 派发。
2. count：只在 `gsi->xfb || gs_stats || clip_stats` 时发，工作组 64×1×1，网格是（每实例输入图元数，实例数，1）。数量固定时 poly 编出空二进制，`cmd_gs_launch_compute` 不派发。
3. 前缀和：只在 `gsi->prefix_sum` 时发，libpan 的 `panlib_gs_prefix_sum`，每个 count 字一个工作组，就地把 count 缓冲改成前缀和。
4. pre-GS：1×1×1，一个线程。
5. 主 GS：工作组 64×1×1，网格同 count。
6. rast：由应用的绘制入口在计算之后发 `RUN_IDVS`，画的是 GS 的输出图元。

一个输入图元都没有、且不是间接绘制时，整条链与 rast 都不发。

上面第 2、5 步的网格（count、主 GS）把实例数放在 y 维。实例数超过 65535（Vulkan 的 `maxComputeWorkGroupCount` 每维都是这个上限）时折成 y、z 两维：y 维放 `min(实例数, 65535)`，z 维放 `⌈实例数 ÷ 65535⌉`；着色器按 `实例号 = 工作组号的 y + 工作组号的 z × 65535` 还原，图元号仍取工作组号的 x。没有折时（`poly_geometry_params::grid[1]` 不超过 65535，网格的 z 维是 1）还原式只有工作组号的 y，z 项被选择丢弃、不参与结果。折出来的网格比实例数多出至多 65534 个实例，落在最后一层，着色器按实例号不小于实例数整段返回挡掉。折法与还原式是 `src/poly/geometry.h` 的 `poly_wg_fold_y` 与 `poly_wg_unfold_y`，“折过”的判断量在 `poly_nir_lower_gs` 的 `load_instance_id` 与 `guard_gs_instances` 里读 `poly_geometry_params::grid[1]`（取值是实例数，超过 65535 即折过），与[细分链的派发网格](../tessellation/design.md#VK-GTS-TESS-GRID%20派发网格的实例数上限)同一套。

第 1 步的软件顶点着色器不折网格：直接绘制的实例数超过 65535 时按实例分成几次派发，每次不超过 65535 个实例，见“VK-GTS-GEOM-SWVS 软件顶点着色器”一节的“实例数超过 65535”。

间接绘制与细分接几何着色器时，三段的工作组数由 setup 内核在 GPU 上写，仍是（x，实例数，1），不折也不分次：实例数超过 65535 时 y 维越界、那部分实例不运行。改它要动预编译内核并重出 `mesa/pregen/`。

三个布尔量决定 count、前缀和与 pre-GS 三段发不发：

- `gsi->xfb`：几何着色器带流输出信息。
- `gs_stats`：绑的是应用自己的几何着色器，且打开了几何或裁剪四项统计中的任一项。判据是 `gsi->xfb || gs_stats || clip_stats`。
- `clip_stats`：绑的是内部直通几何着色器，且打开了裁剪两项。有几何着色器时输入装配的内核不再数裁剪两项，它们只能由 pre-GS 按输出图元数写。

第 5 步的主 GS 在静态形状且没有副作用时被 poly 折掉，二进制为空时 `cmd_gs_launch_compute` 不派发。

### rast 的绘制

第 6 步画的是 GS 的输出图元，不按应用绑定的输入拓扑画。`TILER_FLAGS` 的 `draw_mode` 按 rast 段的输出图元取。索引类型按 poly 的形状取：

| 形状 | rast 的索引 |
|---|---|
| 动态形状 | 主 GS 写的 u32 输出索引缓冲 |
| 静态索引形状 | 命令缓冲里拷好的 u8 静态索引 |
| 静态按图元、静态按实例 | 不带索引 |

有索引与无索引、实例化、起始实例都在第 1 步与第 6 步生效。软件顶点着色器按索引缓冲取顶点号，实例号取自派发网格的 y。索引缓冲的地址在直接绘制时已加上首个索引。rast 的实例数由 poly 按形状算好：动态形状为 1，用主 GS 写的索引逐图元画；静态形状按每实例图元数与实例数展开。

图元重启位按 rast 的形状取，与应用的设置无关：

| 形状 | 图元重启 | 理由 |
|---|---|---|
| 动态形状 | 开 | 主 GS 在 u32 输出索引缓冲里用 -1 分隔条带、填空槽 |
| 静态索引 | 开 | u8 静态拓扑里的分隔是 0xFF |
| 静态按图元、静态按实例 | 关 | 不带索引，不取索引 |

没有几何着色器时照应用的动态状态。开了图元重启，IDVS 才把索引类型的全 1 当分隔；关着时全 1 被当成顶点号，rast 解出的实例号接近 2^28，读顶点输出缓冲越界。判定是公共头里的纯函数 `panvk_idvs_primitive_restart`。gallium 与 Asahi 的 Vulkan 驱动同样按形状开。

### 重心坐标与按顶点取值的展开

`struct poly_gs_debug` 的 `barycentric` 与 `per_vertex_slots` 两项任一不为缺省时，rast 段改为按图元展开。两项都为缺省时生成的 rast NIR 逐字不变。

- 绘制形状：无索引的三角形、线或点列表，每个图元画 `mesa_vertices_per_prim` 个顶点；实例数是图元调用数（实例号 × 每实例图元数）。rast 顶点号 `v` 换成图元号 `p = v / n` 与角号 `k = v % n`，再按 poly 写的索引缓冲与 Vulkan 的次序表取这个角对应的几何着色器输出顶点号 [参考: ext-src/vulkan-docs/chapters/primsrast.adoc:2474-2510]。条带的奇数图元按 `i, i+2, i+1` 取；图元重启按索引缓冲里的重启值切开。线与点缺的角取有效顶点里下标最大的一个 [参考: ext-src/vulkan-docs/chapters/primsrast.adoc:2436-2446]。展开后顶点号不变，超出实际图元数的角把位置的 w 写 NaN，硬件不画它。
- 重心坐标：规范把这一项定义为对三个角取值 `(1,0,0)`、`(0,1,0)`、`(0,0,1)` 的属性做插值，`BaryCoordKHR` 用透视插值、`BaryCoordNoPerspKHR` 用线性插值 [参考: ext-src/vulkan-docs/chapters/primsrast.adoc:2536-2548]。rast 的角 `k` 写第 `k` 个单位向量；线的第 2 个分量恒为 0，点恒为 `(1,0,0)`。重心坐标占两个槽（透视、线性各一）：Valhall 只能按槽选平直或透视插值，一个槽装不下两种方式；线性的那一个由顶点段乘 W、片元段除 W 实现。
- 按顶点取值：`per_vertex_slots` 里的每个槽 `L` 再占两个高端空闲槽 `L'`、`L''`。每个 rast 顶点都写三份——图元三个角的输出顶点在槽 `L` 上的值，分别写进 `L`、`L'`、`L''`。三个 rast 顶点写同一组值，片元段按平直插值读，无论 provoking 顶点是哪一个，读到的都是同一组原值。
- 槽的分配：纯函数 `panvk_bary_assign_slots` 在 rast 段与片元段各调一次，结果相同。输入是前一阶段写的输出槽、片元段读的输入槽与按顶点读的槽，从 `VARYING_SLOT_VAR31` 往下取既不被前一阶段写、也不被片元段读的槽。槽不够时返回失败，建管线写一行原因并拒绝（原因写缺几个槽与已用的槽）。槽表随 `poly_gs_debug` 交给 poly，rast 段与片元段用同一份。
- 片元段的降低：`panvk_nir_lower_fs_bary` 在 `nir_lower_io` 之后把 `load_barycentric_coord_*` 换成对应位置（像素中心、质心、按采样、按偏移）的插值读，把按顶点读换成三个平直读并按顶点号选。插值由硬件按同一 varying 的方式完成；按顶点的值经平直插值原样传到片元段，保留全部位。
- 选路：片元段读这两类输入时，绘制经 rast 段。没有应用几何着色器时绑内部直通几何着色器；有细分时接在细分链之后；有应用几何着色器时用它的 rast 变体。多边形模式不是 `FILL` 时规范说重心坐标未定义，照多边形模式原有的走法。着色器对象（`VK_EXT_shader_object`）本驱动不支持，只有图形管线路径。
- 次序表与 provoking 顶点：展开固定用首顶点次序表，因此物理设备的 `triStripVertexOrderIndependentOfProvokingVertex` 报 `VK_TRUE`。last-vertex 表的奇数条带一行只在属性为假时适用 [参考: ext-src/vulkan-docs/chapters/limits.adoc:4879-4887]、[参考: ext-src/vulkan-docs/chapters/primsrast.adoc:2497-2510]。
- 代价：读重心坐标或按顶点取值的每一笔绘制都经过几何链，顶点着色器改为在计算上执行，多几段派发，性能低于普通绘制。
- 限制：图形管线库分段编译时，应用几何着色器的 rast 不带宽功能（有限次原因行），结果按无重心坐标处理。

### 多视图渲染通道

多视图渲染通道（`viewMask` 不为 0）里绑了几何着色器的绘制，每个视图发一遍：派发链的各段与 rast 各发一次，视图掩码有几位就发几遍。入口是 `csf/panvk_vX_cmd_draw.c` 的 `draw_per_view`，直接绘制与间接绘制共用；拆不拆、每一遍的取值是 `panvk_view_index.h` 里的纯函数。

| 项 | 没有几何链的多视图绘制 | 绑了几何着色器的多视图绘制 |
|---|---|---|
| 顶点着色器 | 硬件变体：`nir_lower_multiview` 把函数体放进按视图的循环，每个视图写一份位置 | 软件变体：不做按视图的循环，每一遍在计算上执行一次，输出照单视图的布局写进顶点输出缓冲 |
| `gl_ViewIndex` | 循环变量 | 图形 sysval 的 `vs_sw.view_index`，绘制准备按这一遍的视图填 |
| `TILER_FLAGS` 的 `view_mask` | 渲染通道的视图掩码 | 这一遍的视图的一位 |
| rast 段 | 不涉及 | 与非多视图渲染里的是同一份程序，每一遍写一份位置 |

- 理由：rast 段只写一份位置，`view_mask` 有多位时 tiler 按位各取一份。只留一位时 tiler 取一份位置，图元进入编号等于视图号的层（多视图的帧缓冲每个视图一层），片元着色器的 `gl_ViewIndex` 取层号 [推断]。
- 每一遍与应用连续发的两次绘制一样，各自准备参数缓冲、发屏障。按输入算的查询计数（输入装配、顶点调用、图元生成）只在第一遍记，口径与不拆的多视图绘制相同。
- 最后一遍之后，入口把几何着色器的状态置脏，下一次绘制把 `view_mask` 写回渲染通道的掩码。
- 设备不报 `multiviewGeometryShader` 与 `multiviewTessellationShader`，走到这里的只有内部直通几何着色器：顶点着色器写内存，或输入是邻接拓扑。多边形模式几何着色器在多视图渲染通道里不绑。

### 线宽

图元大小寄存器（v10 的 60 号 IDVS 寄存器 PRIMITIVE_SIZE）在画线时写线宽。它的低 32 位是图元大小，硬件画线时把它当线宽读；点图元用它放默认点大小，三角形不读它。

有几何着色器时按 rast 段的输出拓扑判线，没有时按应用的输入拓扑判，与点图元的判定同一写法。判定是公共头里的纯函数 `panvk_idvs_needs_line_width`。硬件每次画线都要线宽：gallium 每次绘制都写这个寄存器，非点图元写线宽。

## VK-GTS-GEOM-RES 计算资源与屏障

### 计算资源

几何各段、软件顶点着色器和统计内核在顶点/分块子队列上发 `RUN_COMPUTE`，这条子队列要持有计算资源。

- `REQ_RESOURCE` 按整个掩码申请：置位的资源申请并持有，没置位的不申请。PanVK 在一条子队列第一次用到某种资源的那次提交前，执行一条只有这一条指令的流，之后一直持有。
- 报 `geometryShader` 的设备，为顶点/分块子队列录两条流：0 号申请 IDVS 与分块，1 号再加计算。两条相隔 64 字节，因为 GPU 内核要求流的起点 64 字节对齐。
- 提交时 `panvk_req_resource_mask` 按命令流用到的资源和已经持有的资源计算出新掩码；`panvk_req_resource_stream_index` 选出该执行的流。新掩码含计算资源时执行 1 号流。已经持有的资源不降：先几何、后普通绘制时，不会再执行 0 号流把计算资源放掉。
- 不用这几项能力的程序，顶点/分块命令流里没有 `RUN_COMPUTE`，执行的仍是 0 号流，申请的资源与起点相同。

只把计算资源记进记账用的掩码、仍执行 0 号流时，顶点/分块流上的第一个 `RUN_COMPUTE` 一直等不到资源，片元流等它的分块完成，计算流等片元流，整组被作业超时杀掉。现象与查法见[排障](troubleshooting.md)。

### 屏障

计算写与后面的计算或 IDVS 读之间，等这条流的全部 iter 槽、清 LSC、失效其它只读缓存。等全部槽而不读当前槽号：iter 槽每换一次渲染通道就前进一格，派发链可能在 `prepare_draw` 之前发出，只等新槽会等错。这个等待只等本流更早发出的作业，不等别的队列。

发的位置：每次计算派发之前、每次 `RUN_IDVS` 之前，直接绘制与间接绘制各补一次；没发过计算时不发任何指令。代价是已在执行的 IDVS 都要等完。

### 应用屏障与子队列

应用的屏障、事件与时间戳按阶段找子队列。每条子队列有一份阶段掩码，源阶段或目的阶段落在哪几份掩码里，就在哪几条子队列之间生成等待。一个阶段位不在任何掩码里时，屏障两侧都换算出 0 条子队列，什么都不等。

顶点/分块子队列的阶段掩码含间接参数、输入装配、顶点着色器、变换反馈、几何着色器与细分两段：几何着色器的四段与软件顶点着色器都在这条子队列上执行，细分模拟的各段也是。掩码由 `panvk_cmd_gs_params.h` 的纯函数 `panvk_vertex_tiler_stages` 给出，`csf/panvk_cmd_buffer.h` 的 `panvk_get_subqueue_stages` 取它。

源阶段为几何着色器、目的阶段为传输的屏障（例如几何着色器写图像，随后用 `vkCmdCopyImageToBuffer` 读回）按以下次序等待，与顶点着色器写图像时相同：

1. 顶点/分块子队列等自己的全部 iter 槽，含 rast 的 IDVS 作业，再推进自己的同步对象。
2. 计算子队列上的拷贝等这个同步对象。

掩码缺几何着色器时，这条屏障不等任何子队列，拷贝与 rast 同时执行，可能读到 rast 写完之前的内容。现象与查法见[排障](troubleshooting.md)。

### 几何着色器里的图像访问

- 图像写与存储缓冲写只在主 GS（计算作业）里执行一遍，count 段与 rast 段里的这类写由 poly 去掉（见[应用的内存写只在主 GS 生效](#应用的内存写只在主%20GS%20生效)）。主 GS 在 rast 之前派发，几何着色器写的图像在主 GS 的计算作业完成时已经写完，读它的命令要按顶点/分块子队列等。
- 三维图像的坐标与其它阶段的写法相同：x、y 合成一对 16 位整数作第一个操作数，z 放第二个操作数（`bifrost_compile.c` 的 `va_emit_image_coord`）。读用 `LD_TEX`，写用 `LEA_TEX` 加 `ST_CVT`。
- 四段共用一张资源表，图像描述符与顶点着色器读到的相同（见[资源表](#资源表)）。

### 暂存寄存器

v10 的计算暂存寄存器 0～39 号与 IDVS 的同一批完全重叠。重叠的项有资源表、推常量、SPD、TSD、全局属性偏移、绘制参数、DCD2 与索引缓冲大小。因此每发一次计算，`cmd_gs_compute_reset_idvs` 就把对应的图形状态全部置脏：资源表、两份推常量、SPD、TSD、索引缓冲与 DCD2。

同一次绘制在发 IDVS 前重发这些状态：直接复用 `prepare_vs`、`prepare_fs`、`prepare_push_uniforms` 与 `prepare_dcd`，因此会重建 VS/FS 的驱动集、FS 的资源表与 DCD0/1/2；每次 GS 绘制多三份命令缓冲分配，正确性不受影响。32～37 号的绘制参数每次绘制都写，不需要脏位。寄存器号与脏位对应见 [platform.md](platform.md)。

## VK-GTS-GEOM-HEAP heap、汇点与直接绘制参数

### heap

poly heap 每条 GPU 队列一块，大小 64 MiB。结构是 `struct poly_heap`：`base` 是 GPU 地址，`bottom` 是已用字节数，`size` 是总大小。堆在队列创建时分配（`csf/panvk_vX_gpu_queue.c` 的 `init_queue_poly_heap`），队列销毁时释放；描述符与本体的地址写进该队列每条子队列的上下文（`struct panvk_cs_subqueue_context` 的 `poly_heap_state` 与 `poly_heap_buffer`，排在 `cond_render_flag` 之后，8 字节对齐）。

内核与参数块引用的不是队列侧的那份描述符，而是各命令缓冲自己在命令缓冲内存里的一个 `struct poly_heap` 单元：录制期第一次用到时分出（`cmd_poly_heap_cell`），CPU 填 `base` 为 0、`bottom` 为 0、`size` 为整块。录制期不知道命令缓冲会在哪条队列上执行，堆地址因此到执行期才定：清零命令流用 `cs_load64` 从 `cs_subqueue_ctx_reg` 按字段偏移装出 `poly_heap_buffer`，把单元的 `base` 补写成执行队列堆的起点，再清单元的 `bottom`。细分的 `poly_tess_params` 还带一份堆起点（`patch_coord_buffer`），同样在派发链开头从子队列上下文补写；图元重启与细分接几何链时 setup 内核入参里的索引起点也这样补写（setup 内核因此改在 `csf/panvk_vX_cmd_gs.c` 里手工派发，其余预编译内核不变）。

heap 只给 GPU 用，CPU 不在里面分块。堆是每条 GPU 队列一块：对 Vulkan 应用，图形队列族仍只报告一条队列；D3D12 在同一台内部逻辑设备上为每条命令队列各建一条 GPU 队列、各用各的堆，多条队列并发画几何、细分或多边形模式时互不覆盖。同一条队列上的提交仍然串行，没有两个命令缓冲在这条队列上同时执行的情形。每队列一块的代价是每条队列常驻 64 MiB（不画几何的队列也占着一块），接受这个代价换取多队列并发时互不覆盖。heap 上的块从写入到最后一次被读之间不被之后的分配覆盖，靠的是“分块之前先等”：

- 从 heap 分块的绘制（间接绘制、图元重启、细分的每一笔绘制）在派发链开头先等顶点/分块子队列的全部 iter 槽，再由命令流把堆描述符单元的 `bottom` 清零并把 `base` 补写成执行队列堆的起点，然后才分块。等到的既有同一命令缓冲里前一笔绘制的 rast，也有同一条队列上前一次提交留下的 rast。
- 直接绘制的几何链（不是间接绘制、不带图元重启）不从 heap 分块：计数、输出索引与顶点输出缓冲都在命令缓冲内存里。主命令缓冲第一次用到 heap 时由命令流在顶点/分块子队列上清一次单元的 `bottom` 并补写 `base`，清之前不等；这次清零只写单元的两个字段、不写 heap 的内容，之后要分块的绘制各自先等再清。
- 次级命令缓冲记录时不发“第一次用到”的那次清零；执行用过 heap 的次级命令缓冲之前，主命令缓冲按次级的单元补这一次，同样不等。单元在次级录制期照分：内核与参数块要它的地址，`base` 到执行期才补写；次级没留下单元（记录中断）时，执行侧改用主命令缓冲自己的单元补这一次，不另报错。分发与清零的判定收在 `csf/panvk_poly_heap.h` 的 `panvk_poly_heap_init_plan` 与 `panvk_poly_heap_exec_plan`，主机单测 `panvk_poly_heap` 覆盖。次级命令缓冲里从 heap 分块的绘制与主命令缓冲里一样，各自先等再清。

各种情形的逐项结论见[细分模拟的设计](../tessellation/design.md#heap%20上数据的生命周期)。

间接绘制与图元重启在 GPU 上从 heap 分块，每次绘制都要从 0 开始：这两类绘制在派发链开头再清一次 `bottom`，带计数的间接绘制把派发链录成循环，因此循环里每次绘制各清一次。清零前先等这条命令流执行完上一次绘制（含 rast 读 heap 上的索引缓冲），否则会抹掉上一次还在读的块。上一次的分配不会累积到下一次，单次绘制的用量就是整块 heap。代价是这两类绘制多一次全命令流的等待。

几何链的两个内核（`panlib_gs_unroll_restart` 与 `panlib_gs_setup_indirect`）分配失败不 abort：它们把这次绘制的网格与数量清零，并在 `bottom` 置最高位，不中止 GPU 作业。细分器每个补丁的域点分配不是这样：它走 `src/poly/cl/tessellator.h` 的 `poly_heap_alloc_points()`，堆用尽时 `printf` 加 `abort`，见[细分模拟的设计](../tessellation/design.md)。CPU 在录制时读不到这个位，因此只有数量在 CPU 上的绘制（带图元重启的直接绘制）能在录制时计算出用量上界：`gs_heap_bound_ok` 按展开后的索引数算上限（`unroll` 内核按 `max_prims × per_prim` 分配，重启只会让实际数量变小），再用这个数量算 count 缓冲、顶点输出缓冲与输出索引缓冲，超过 64 MiB 就丢弃这次绘制并限次写日志。间接绘制的数量在 GPU 上，CPU 不算；内核清零这次绘制，日志与查法见[排障](troubleshooting.md)。

### 汇点

| 汇点 | 地址 | 用途 |
|---|---|---|
| 只读汇点 | `PAN_SHADER_OOB_ADDRESS`（`0x8000000000000000`） | 硬件读得 0、写被丢弃。非索引绘制的索引缓冲、未启用的流输出基址、没启用的统计计数器用它 |
| 可写汇点 | 设备级一页 `poly_sink`，建设备时清零 | 统计计数、流输出计数与溢出标志写这里，谁也不读 |

可写汇点一页由设备持有，所有命令缓冲共用。清零只做一次，之后只写不读。

### 直接绘制的参数缓冲

直接绘制的两个参数缓冲由 CPU 填，字段与 hk 的 `hk_upload_vertex_params`、`hk_upload_geometry_params` 相同：

- `poly_vertex_params`：`grid` 是（顶点数，实例数，1）× 工作组 1×1×1，`verts_per_instance` 是顶点数，`outputs` 是软件顶点着色器的输出位。带索引时 `index_buffer` 加上首个索引、`index_buffer_range_el` 是剩下的元素数；非索引或范围用完时填只读汇点，不填 0。软件顶点着色器按 1×1×1 派发，因此这里的工作组大小与几何各段的 64 不同。`grid` 写的是整笔绘制的数量；实例数超过 65535 时软件顶点着色器按实例分成几次派发，每次的派发网格只含这一次的实例，见“VK-GTS-GEOM-SWVS 软件顶点着色器”一节。
- `poly_geometry_params`：`grid` 是（每实例输入图元数，实例数，1）× 工作组 64×1×1，`input_primitives` 是两者之积，`input_topology` 是输入图元，`count_buffer_stride` 是 `count_words × 4`。实例数超过 65535 时网格折成 y、z 两维，见"派发链与段序"一节。

命令缓冲内存里按 CPU 计算出的字节数分四块：

| 缓冲 | 大小 | 何时分 |
|---|---|---|
| count 缓冲 | 有前缀和时 `input_primitives × stride`，没有前缀和时 16 字节 | `count_words > 0` |
| 输出索引缓冲 | `rast 索引数 × 4` | 动态形状 |
| 静态索引缓冲 | `max_indices × 4` | 静态索引形状；拷 `max_indices` 个 U8 索引 |
| 顶点输出缓冲 | `顶点数 × 实例数 × 输出个数 × 16` | 软件顶点着色器有输出 |

乘积先按 64 位算。任一项超过 32 位就让调用方丢弃这次绘制，并限次写日志；日志写该项的名称与 64 位取值。32 位截断会让 poly 读到别的缓冲，地址错了就是页错误。直接绘制的 8 种 32 位溢出与 3 种 heap 相关的丢弃原因见[排障](troubleshooting.md)。

## VK-GTS-GEOM-IND 间接绘制与图元重启

应用的绘制数量在间接缓冲里时，CPU 不知道顶点数、实例数与输出量。两个参数缓冲、两个工作组数与图元重启展开后的索引都由 GPU 填。

### 流程

1. 图元重启：`panlib_gs_unroll_restart` 按应用原来的拓扑把索引展开成列表图元，写进从 heap 分的一块；输出的 5 字绘制命令放命令缓冲内存，其中首个索引是这一块里索引区相对 heap 起点的偏移。索引地址、首个索引与范围取自应用绑定的索引缓冲；重启值是索引大小的全 1（0xFF、0xFFFF、0xFFFFFFFF）。展开后 setup 内核与各段改用分解后的拓扑（例如三角形带换成三角形列表）。

   展开按重启值把索引分成段，每一段单独按应用的拓扑分解，段内的图元号从 0 计；三角形带的奇数号三角形为保持绕向对调两个顶点（`src/poly/prim.h` 的 `poly_map_vertex_in_tri_strip`）。展开后的图元按段的先后连续排列，各段读到的图元号是展开后的序号，段内的奇偶看不出来。内核的入参 `swapped_flags` 不为 0 时，另为每个展开出来的图元存一个字节的对调标志：标志区紧贴在索引区之前，与索引区是同一次分配，按 16 字节取整，展开后第 p 个图元的标志在索引区起点之前第 p + 1 个字节（`poly_unrolled_swapped_flag_address`）。只有线框画三角形带时驱动才传 1，用法见[线框与点填充的设计](../../raster/fill-mode/design.md)的"图元重启打开的索引三角形带"一节；传 0 时不分配标志区，展开结果与分配的大小都与没有这个入参时相同。
2. setup：`panlib_gs_setup_indirect` 读绘制命令，填两个参数缓冲（网格、顶点输出缓冲、count 缓冲、输出索引缓冲与 rast 的绘制参数）与两个 `VkDispatchIndirectCommand`（软件 VS 与几何各段的工作组数）。输入是未细分的补丁时按入参 `verts_per_patch`（每个补丁的控制点数）算图元数，见"VK-GTS-GEOM-PATCH 补丁输入"。非索引绘制不读索引地址时用只读汇点，不填 0。驱动这一侧的入参结构与预编译头里的内核入参逐字段相同，`panvk_gs_fill_setup_args` 复制后按内核对齐。
3. 软件 VS、count、主 GS 的工作组数从内存装：`cmd_gs_launch_compute` 在屏障之后才用 `cs_load_to` 装 `JOB_SIZE_*`，读到的是这次绘制的网格，不用 `RUN_COMPUTE_INDIRECT`。pre-GS 仍是 1×1×1。
4. rast 的前两个字 `INDEX_COUNT`、`INSTANCE_COUNT` 从 `poly_geometry_params.draw` 装；索引形状再装第三个字 `INDEX_OFFSET`，非索引形状写 0，写法照 gallium 的 `csf_launch_gs_rast`。动态形状的索引缓冲指向 heap 起点、大小是 64 MiB，首个索引是 setup 内核分的偏移；静态索引形状用命令缓冲里的 U8 拓扑；其余形状不索引。

绘制命令由命令流从应用的间接缓冲拷进命令缓冲内存（5 个字），参数缓冲只有一份，每次绘制复用。复用要求上一次的 rast 先读完，因此循环开始前把 `gs_compute_unsynced` 置上：循环体里第一段计算前的屏障会等全部 iter 槽，含上一次的 IDVS。

### 起始顶点

间接绘制把命令里的起始顶点补进软件顶点着色器的推常量：带索引时是第 4 个字（`vertexOffset`），不带索引时是第 3 个字（`firstVertex`）。软件顶点着色器的顶点号 = 索引缓冲第 x 项（不带索引时是 x）+ 起始顶点，起始顶点是推常量 `vs.first_vertex`；间接绘制时 CPU 把它按 0 打包，setup 内核也不读命令的这一字（poly 的约定是间接命令的第 4、5 字按 0；不带索引时 setup 内核不读第 3 个字）。

派发链在发软件顶点着色器之前，从命令副本把这一字装出来、写进推常量；判定是公共头里的纯函数 `panvk_gs_sw_vs_vertex_base_word`。直接绘制的推常量由 CPU 按 `draw->vertex.base` 打包，不用补。写法照非几何路径从 IDVS 的 VERTEX_OFFSET 补 FAU 的做法。图元重启读的也是命令副本：展开内核把命令的第 4 个字原样带进展开结果。

不补 firstVertex 时，同一次间接绘制里 firstVertex 不为 0 的命令也从 0 号顶点取。没有应用几何着色器的邻接拓扑同样经过这条路（内部直通几何着色器）：CTS `dEQP-VK.draw.*.basic_draw.draw_indirect` 带邻接图元的 `_multi_command` 与 `_multi_command_multi_draw` 第二条命令的 firstVertex 是随机值，3 条画错（`difference` 2.76～6257）；只有一条 firstVertex 为 0 的命令的 `_single_command` 与带索引的同名用例通过（开发板实测）。

### 带计数的间接绘制

循环次数是 `maxDrawCount`，次数用 16 号暂存寄存器（循环体用 0～12 与 17 号，16 号留给循环计数）；游标与剩余绘制数放命令缓冲内存，因为循环体每次都会重写暂存寄存器。剩余绘制数是 `min(计数缓冲里的数量, maxDrawCount)`，每绘制减 1；到 0 以后各次用 `cs_if` 跳过，不发作业。

### 限制

各段（软件顶点着色器、应用几何着色器的 count、pre-GS、主 GS 与 rast）里的 `vs.base_instance` 在间接绘制时从命令缓冲内存里的命令副本补：带索引的命令取第 5 个字（`firstInstance`），不带索引的命令取第 4 个字，判定是 `panvk_cmd_gs_params.h` 的 `panvk_gs_indirect_first_instance_word`，由 `csf/panvk_vX_cmd_gs.c` 的 `gs_launch_chain_segments` 写进各段推常量（只写读这个 sysval 的段）。这条只覆盖 `gl_InstanceIndex`（`nir_lower_system_values` 的 sysval 路径）；软件顶点着色器写顶点输出缓冲的行号也用从 0 数的实例号（`poly_nir_lower_gs.c` 的 `lower_vs_before_gs`），不读这次补的 `vs.base_instance`。仍按 0 的两条：

- 软件顶点着色器按实例取的顶点属性：属性描述符的偏移在 `csf/panvk_vX_cmd_draw.c` 的 `emit_vs_attrib` 按 CPU 侧的 `base_instance * stride` 打包，间接绘制时这个值为 0；普通非几何路径在 GPU 上按 IDVS 的 `INSTANCE_OFFSET` 修正描述符，几何链的软件顶点着色器没有对应的修正（`gs_launch_chain_segments` 只补推常量）。
- 间接细分（接不接几何着色器都一样）：细分前缀和写出的输出绘制参数后两个字固定写 0（`src/panfrost/libpan/tessellation.cl` 的 `panlib_tess_prefix_sum` 写 `desc[4]` 处），细分 setup 内核 `panlib_tess_setup_indirect` 只读命令的头三个字，`emit_tess_rast_idvs` 也把 `INSTANCE_OFFSET` 写 0，所以细分路径的起始实例仍从 0 起。

上板判据见 [testing.md](testing.md) 的 `gs-indirect-inst`（非索引与带索引两笔，只证明实例号路径）；逐实例属性的间接绘制与间接细分的起始实例待补用例。排障见 [troubleshooting.md](troubleshooting.md) 的"间接绘制的顶点位置整体偏移"。

## VK-GTS-GEOM-BIND 绑定、资源表与推常量

图形状态里有一份几何着色器状态：绑定的着色器、四段共用的资源表、四段各自的推常量地址。绑定时把几何着色器、顶点着色器、顶点推常量三个脏位置起来：有几何着色器时，顶点侧的资源表、SPD 与推常量都来自 rast 段，顶点着色器自己的那份不再使用。

元操作（清屏、拷贝、解析）内部绑的图形管线没有几何阶段。运行时的绑定循环只为 `vk_device_supports_stage` 为真的阶段调 `cmd_bind_shaders`，几何阶段归 `features->geometryShader`。该能力在 v10 上报 `true` 后这段开始走到；`RK_VK_GS=0` 或 v12、v13 上仍为假，几何阶段不传给绑定。元操作期间不改应用的绑定，元操作的绘制按没有几何着色器走，结束后应用的状态不变。

### 资源表

资源表四段共用一张，只在绑定的几何着色器或描述符状态变了时重建。描述符降低在 poly 拆段之前做一次，四段的收集结果相同；资源表按四段集合掩码的并集建，某一段将来单独多用一个集合也不会漏项。推送描述符的集合掩码同样把几何着色器的并进去。

驱动集（资源表第 0 项）只有 0 号的哑采样器和紧随其后的动态缓冲：几何着色器没有顶点属性，也没有 varying 描述符。0 号的取法与描述符降低时一致，动态缓冲从 1 号起。

几何链取描述符的方式与其它阶段相同，没有自己的一份描述符拷贝：

- 资源表的第 n + 1 项指向绘制时绑定的第 n 个描述符集的描述符内存。`vkUpdateDescriptorSets` 的写入与复制直接改这块内存，先更新后绑定、先绑定后更新两种次序下，四段读到的都是更新后的描述符。
- 可变类型（`VK_DESCRIPTOR_TYPE_MUTABLE_EXT`）的绑定在描述符降低里按缓冲的地址格式处理（`panvk_vX_nir_lower_descriptors.c` 的 `addr_format_for_type`），统一缓冲与存储缓冲在 v9 及以上是同一种格式；四段按着色器里声明的类型读这一项。
- 存储缓冲与统一缓冲的访问降成带资源句柄的 `load_ubo`、`load_ssbo`、`store_ssbo`、`ssbo_atomic` 与 `ssbo_atomic_swap`，句柄是（资源表号，表内下标）。这几条指令在 poly 拆段之前生成，四段里是同一批指令的副本。

### 推常量

四段推常量每绘制重打包一次，地址按段存在 `gfx.gs.push_uniforms`；段号用变体序号：rast 是 0、主 GS 是 1、count 是 2、pre-GS 是 3。rast 的那份每绘制写进 `VERTEX_FAU`，高 8 位是这一段的 FAU 个数。因为地址每绘制都变，有几何着色器时顶点推常量每绘制都置脏。

主 GS、count、pre-GS 的 `info.stage` 是计算，rast 是顶点。打包按变体上的 `is_poly_gs` 选图形 sysval 与几何着色器的槽，不按 `info.stage` 选，也不与顶点着色器共用推常量。一段程序实际用到的 sysval 加用户推常量不超过 64 个 FAU（`FAU_WORD_COUNT`），超过时构建里的断言报错。

### rast 的取法

有几何着色器时，`prepare_vs` 取 rast 变体的 SPD 与资源表，SPD 按拓扑选：点列（有 GS 时按 GS 输出图元判）取点用的一份，其余取三角形用的一份。顶点驱动集照样备好，软件顶点着色器要读顶点属性；rast 不读它。

`TILER_FLAGS` 里有三位按着色器输出判，有几何着色器时都按 rast 段的输出判：

| 位 | 判据 |
|---|---|
| 层号使能 | rast 写了 `VARYING_SLOT_LAYER` |
| 图元号 | rast 写了图元号，且片段着色器读了图元号 |
| 点大小的数组格式 | rast 在点图元下写点大小；有 GS 时点列按 GS 输出图元判 |

视图与 varying 缓冲的大小也按 rast 的输出个数算。点列按 GS 输出图元判；rast 写了点大小时，不再写 1.0 的默认图元大小。

绘制准备只写资源表、推常量与顶点侧的寄存器。四段程序的派发次序、rast 的绘制、参数缓冲与 heap 的使用由派发链负责。

## VK-GTS-GEOM-PASS 直通几何着色器

有的情形要把顶点着色器改为在计算上执行、再由 rast 画，而应用没有几何着色器。常见的有四种：没有几何着色器的流输出、邻接拓扑、写可读写资源的顶点着色器、线框与点填充。驱动为这些情形生成一个内部几何着色器，把每个输入图元原样输出，NIR 生成照 Asahi 的 `hk_nir_passthrough_gs.c` [参考: src/asahi/vulkan/hk_nir_passthrough_gs.c:15-112]。

四种都经过这一套机制：直通几何着色器由 `panvk_passthrough_gs.c` 生成，多边形模式那一份另做一份文件、键与缓存方式相同。流输出与邻接两处的键带流输出信息，写内存的顶点着色器一处不带；多边形模式几何着色器的键在顶点或域着色器带流输出时带流输出信息，这时由它管捕获，不再绑直通几何着色器（见[应用几何着色器的多边形模式变体](#应用几何着色器的多边形模式变体)末尾的"没有应用几何着色器时"）。

### 键与缓存

内部几何着色器按着色器键缓存，整个设备一份。键里有四项，改动其中任何一项都编一份新的：

| 键里的项 | 决定什么 |
|---|---|
| 输入图元（分解后） | 输入顶点数；输出图元：点出点、线出线带、三角形出三角带 |
| 源阶段的输出位 | 移动哪些输出。取顶点（有细分时是域）着色器软件变体的输出位，即写进顶点输出缓冲的那一份；软件变体没有二进制时取硬件变体的。两种源阶段、两种内部几何着色器同一个取法（`panvk_internal_gs_source_outputs`） |
| 裁剪与剔除距离个数 | 两项按合在一起的数组移动，槽数按个数算 |
| 流输出信息与各缓冲步长 | 直通几何着色器带不带流输出、按什么步长写 |

录制绘制时第一次遇到某个键才编译。查找与编译都持设备级的锁（`panvk_device.passthrough_gs.lock`），两条命令缓冲同时遇到同一个键时只编一次。键里的流输出信息是变长的。存放时只拷用到的项与各缓冲的表，没用的字节保持 0，因此同一个键计算出的哈希不变。

### 绑定规则

四条：

- 应用绑了几何着色器时什么都不做。元操作内部绑的图形管线没有几何阶段，也不处理。
- 没有应用几何着色器、而顶点着色器带流输出信息或输入拓扑是邻接时，生成并绑上直通几何着色器；多边形模式是 LINE 或 POINT、绘制选了内部多边形模式几何着色器时除外（它自己带流输出、自己处理邻接三角形）。绑上以后与有应用几何着色器的绘制经过同一条派发链。邻接拓扑只在应用打开 `geometryShader` 时算：Vulkan 规定没有这项能力的设备不能使用四种邻接拓扑。
- 顶点着色器写内存、应用又打开了 `vertexPipelineStoresAndAtomics` 时，绑直通几何着色器（见[有副作用的顶点着色器](../vs-side-effects/design.md)）：不带流输出；顶点着色器同时带流输出时，绑的是带流输出的那一份。多视图渲染通道里照绑，绘制每个视图发一遍（见[多视图渲染通道](#多视图渲染通道)）。
- 上一次绑了、这次不需要时解绑，后续绘制回到硬件的顶点着色器。

这次判断在每次绘制的开头由 `cmd_gs_bind_passthrough` 做，只读几个标志。不用流输出、邻接与顶点阶段副作用的绘制，命令流与没有这套机制时相同。多边形模式几何着色器先选，直通几何着色器随后，两者共用一个绑定槽；多边形模式占着槽时 `cmd_gs_bind_passthrough` 直接返回。

邻接图元只输出属于图元的顶点：线取第 1、2 个输入顶点，三角形取第 0、2、4 个，其余是邻接信息。

### 绑定判据与软件变体判据是同一个算式

绑了直通几何着色器，派发链的第一步就是顶点着色器的软件变体。软件变体是管线编译时编的，绑不绑是绘制时判的，两处必须对得上：绑了而软件变体没有编时，第一步不派发，顶点输出缓冲没有人写，rast 段从汇点页的同一处读每个顶点的输出，图元画不出来或画错。

两处因此调用 `panvk_tess.h` 的同一个算式 `panvk_vs_chain_needed`。它列出顶点着色器的输出要经软件变体写进顶点输出缓冲的五种用途，任何一种成立就返回真：

| 用途 | 编译时填（`panvk_vs_sw_variant_needed`） | 绘制时填（`panvk_vs_passthrough_needed`） |
|---|---|---|
| 下一阶段是外壳或几何着色器 | 管线里的下一阶段 | 恒为假：这种绘制不由直通几何着色器接 |
| 流输出 | 顶点着色器带流输出信息 | 同一份流输出信息的输出个数不为 0 |
| 多边形模式是线框或点 | 应用打开 `fillModeNonSolid` | 恒为假：由多边形模式几何着色器接 |
| 顶点着色器写内存 | 应用打开 `vertexPipelineStoresAndAtomics` 且着色器写内存 | 同左，且选路结果是绑直通几何着色器 |
| 邻接拓扑 | 应用打开 `geometryShader` | 应用打开 `geometryShader` 且这次绘制的拓扑是邻接 |

多边形模式与拓扑是绘制时的动态状态，着色器对象也没有管线，编译时不知道它们的取值；这两项在编译时按应用打开的能力填。绘制时的每一项都不大于编译时的对应项，绘制时要绑的，软件变体一定编了。增加一种用途时在 `panvk_vs_chain_needed` 加一个参数，两处调用都必须填。

代价：打开 `geometryShader` 的设备上，每个顶点着色器都多编一个软件变体。不用于绘制时只是编译期多一份，硬件变体的二进制与命令流不变。

域着色器的两处判据（`panvk_tes_sw_variant_needed` 与 `cmd_gs_bind_passthrough` 的域着色器分支）只有流输出与写内存两种用途，两处的条件相同。

### 统计口径

直通几何着色器不算应用的几何着色器，几何统计不累加（照 hk 的 `api_gs`）。`api_gs` 是图形 sysval，绘制时按绑的着色器取，内部直通几何着色器算 0；着色器只给几何调用与几何图元两项读它。只打开几何两项、绑的又是直通几何着色器时，驱动不发 count 与 pre-GS 三段。带流输出、或直通 GS 下启用了裁剪两项时，这三段仍要发：带流输出是为了截断与推进流输出偏移；裁剪两项是因为有 GS 时输入装配的内核不再数它们。这时 pre-GS 收到的 `api_gs` 为 0，几何调用与几何图元的地址换成汇点，裁剪两项仍然写。

### 生成失败

内部着色器编不出来时，这次绘制丢弃，并限次写一行英文日志。日志写命令缓冲、输入图元、顶点着色器输出个数、流输出个数、裁剪与剔除距离个数。

### 邻接拓扑

应用绑了几何着色器时，邻接输入进几何路径，rast 按 GS 的输出拓扑画。没有应用几何着色器时，驱动绑内部直通几何着色器：线列表邻接与线条带邻接输出线带，三角形列表邻接与三角形条带邻接输出三角带，只取属于图元的输入顶点。`translate_prim_topology` 也为四种邻接拓扑留了分支，只避免落到 `UNREACHABLE`：genxml 的 Draw Mode 没有邻接取值，按去掉邻接后的模式画，画面不正确；正常绘制由直通几何着色器接，走不到这一支。只有应用没打开 `geometryShader` 又使用邻接拓扑时（规范不允许）才走到这一支。

## VK-GTS-GEOM-PATCH 补丁输入（每图元 N 个顶点）

D3D12 允许没有细分时把补丁拓扑送几何段或直送流输出（D3D11.3 功能规范 11.8.1.1～11.8.1.2）。Vulkan 没有这种用法：几何段的输入图元只有五种，补丁列表只在有细分时合法。几何模拟按"每图元 N 个顶点"（N 为 1～32）接下这两种用法，只经 D3D12 内部设备的编译入口与绘制使用，Vulkan 应用走不到。无参考：Asahi 与 gallium 的几何模拟都没有补丁输入。

- 几何着色器的输入：`info.gs.input_primitive` 为 `MESA_PRIM_PATCHES`、`info.gs.vertices_in` 为 N（`shader_info` 的 `vertices_in` 因此是 6 位）。D3D12 的编译入口 `panvk_d3d12_internal_gfx_shader_compile` 按 `struct panvk_d3d12_gfx_state` 的 `geometry_input_patch_vertices` 设这两项：SPIR-V 没有补丁输入的执行模式，翻译库对补丁输入的几何段不写输入图元，`spirv_to_nir` 之后 `vertices_in` 为 0，编译入口据此核对两边一致。
- 取顶点：poly 的 `vertex_id_for_topology_class` 对 `MESA_PRIM_PATCHES` 取"图元号 × N + 顶点号"，与列表图元同一取法；N 是编译时常量，poly 把它记进 `poly_gs_info::patch_vertices`（随着色器二进制序列化，布局快照随之变化）。D3D12 前端保证绘制的补丁控制点数相同；PanVK 自己在直接绘制时也核：动态状态 `ts.patch_control_points` 与 `patch_vertices` 不同时 `panvk_gs_fill_direct_params` 回 `PANVK_GS_DIRECT_PATCH_VERTICES`，丢弃这次绘制并限次写 `the patch control point count (value) differs from the input patch size the geometry shader was compiled for`（值是绘制的控制点数），不越界读顶点输出缓冲。
- 这条路依赖 `spirv_to_nir` 的宽松：`spirv-val` 对没有输入图元执行模式的几何段判非法（"Geometry execution model entry points must specify exactly one of InputPoints, InputLines, InputLinesAdjacency, Triangles or InputTrianglesAdjacency execution modes."），`spirv_to_nir` 不核这一条。`d3d12_gfx_shader_compile_test` 的 `case_geometry_patch_input` 锁定这一点。
- 每实例的输入图元数：直接绘制（CPU 算）与间接绘制（GPU 上的 setup 内核算）用同一个函数 `poly_decomposed_prims_for_vertices_with_tess`（`src/poly/geometry.h`）：补丁按"顶点数 / 补丁控制点数"取整，余下不足一个补丁的顶点不画；控制点数为 0 时 0 个图元；其余拓扑等于 `u_decomposed_prims_for_vertices`。网格、输入图元数与 rast 的数量由 `poly_geometry_params_set_grid` 按这个图元数设（`poly_geometry_params_set_draw` 先按顶点数计算图元数再调用它，非补丁拓扑的结果不变），`input_topology` 仍记补丁。补丁控制点数取动态状态 `ts.patch_control_points`。多边形模式选路的 `panvk_gs_direct_draw_rast_fits` 用同一函数。
- 直通几何着色器（补丁直送流输出）：键的输入图元是 `MESA_PRIM_PATCHES`，`patch_vertices` 记 N（放在键里原有的填隙，不是补丁时键的字节不变）；生成器 `pan_nir_passthrough_gs` 按点依次输出补丁的 N 个控制点，`vertices_out` 为 N。控制点数不在 1～32 时按编不出丢弃绘制，日志写控制点数。
- 补丁直送流输出的记账：D3D11.3 功能规范 11.8.1.2 要求只写整补丁、放不下的补丁整个丢弃，WARP 的 `SO_STATISTICS` 也按补丁计。直通几何着色器的输出图元是点，poly 的 pre-GS 认出这种内部直通几何着色器，按每图元 N 个顶点、每次调用 1 块补丁记账，缓冲放不下一整块补丁时这块不写，两个计数按补丁计；做法见[变换反馈的设计](../transform-feedback/design.md)的"只写整图元"。`panvk_passthrough_gs_test` 的 `test_patch_xfb_patch_accounting` 核对。
- 输入装配统计：补丁列表都给统计内核交补丁控制点数（不再只在有细分时），内核按顶点数除以它算图元数。
- 间接绘制：setup 内核 `panlib_gs_setup_indirect` 的入参末尾有每个补丁的控制点数 `verts_per_patch`（输入是补丁时为 1～32，其余拓扑为 0、内核不读），内核按上一条的函数算每实例的图元数。PanVK 的入参结构 `panvk_gs_setup_args` 与预编译头里的 `panlib_gs_setup_indirect_args` 逐字段相同；预编译头的结构是 `PACKED`（92 字节），PanVK 一侧按 `uint64_t` 对齐有 4 字节尾部填充，推常量按 `PANVK_GS_SETUP_ARGS_SIZE`（92）拷。`gs_prepare_gpu_params` 与直接绘制一样核对动态的控制点数与 `poly_gs_info::patch_vertices`，不同时按 `PANVK_GS_DIRECT_PATCH_VERTICES` 丢弃并写原因。gallium 的几何路径没有未细分的补丁输入，入参填 0。
- 补丁列表不开图元重启：PanVK 报 `primitiveTopologyPatchListRestart` 为假，`gs_prepare_gpu_params` 对补丁输入不走展开内核（展开内核不认补丁），即使动态状态打开了重启也按不重启画。

## VK-GTS-GEOM-LOWER 四段拆分、NIR 降低与编译次序

### 四段

poly 把应用的几何着色器改写成四段：

| 段 | 阶段 | 派发 | 做什么 |
|---|---|---|---|
| 主 GS | 计算 | 网格（图元，实例），工作组 64×1×1；实例数超过 65535 时折成 y、z 两维 | 执行一遍几何着色器，把每个输出图元的顶点号写进输出索引缓冲，或只数数量 |
| count | 计算 | 同上 | 每个输入图元写出几个图元 |
| pre-GS | 计算 | 1×1×1 | 算流输出能写几个整图元、推进偏移、累加几何与裁剪统计 |
| rast | 硬件 VS（IDVS） | 按输出索引缓冲绘制 | 逐个输出顶点重新执行几何着色器，选出该顶点该写的输出 |

前置的顶点着色器另编一个软件变体，见下一节。

### 为什么要再降一遍

poly 的输出是 NIR，里面还有四类东西 bifrost 不认：

| 留下的东西 | 处理 | 理由 |
|---|---|---|
| `load_vs_outputs_poly`、`load_index_size_poly` | 改成读 `poly_vertex_params` | 它们只是参数缓冲里的字段 |
| `load_ro_sink_address_poly` | 取 `PAN_SHADER_OOB_ADDRESS` | 只读汇点：硬件读得 0、写被丢弃 |
| `ro_to_rw_poly` | 原样返回源地址 | 同上，PanVK 不需要换成 scratch 页 |
| 线程号越界 | 整个程序包进 `if (x < grid[0] && y < grid[1])` | poly 的网格按线程数算，`RUN_COMPUTE` 按整组派发，多出来的线程要挡掉 |
| 实例号越界（折网格多出来的最后一层） | 计数段与主段整个程序包进 `if (实例号 < grid[1])`，折过时实例号按 y、z 两维还原 | 实例数超过 65535 时这两段的网格折成 y、z 两维，最后一层比实例数多出至多 65534 个；多出来的调用会多写计数或输出图元。“折过”的判断量是 `poly_geometry_params::grid[1] > 65535`（`poly_nir_lower_gs`）；没有折时还原式只有工作组号的 y（z 项被选择丢弃、不参与结果），这条比较恒成立。软件顶点着色器不折网格，没有这一层 |

两条动态状态与三个地址不在这一步降，留给驱动的 sysval 降低：`load_provoking_last`、`load_rasterization_stream` 来自 Vulkan 的动态状态；两个参数缓冲与统计缓冲的地址由命令缓冲在绘制时填。各 `*_poly` 内部指令与 sysval 字段的对应见 [reference.md](reference.md)。

降低的入口是 `panvk_nir_lower_poly_intrinsics` 与 `panvk_nir_lower_poly_to_compute`，越界线程由 `panvk_nir_guard_poly_threads` 挡。降完之后四段程序里没有 `*_poly` 内部指令，离线单测对四段逐条核对。

### rast 在 IDVS 下的修正

- 输出修正：poly 直接造的 `store_output` 只带 location（base 为 0、`num_slots` 为 0、没有分量类型）。bifrost 要 `num_slots`、按位置排的 base，以及 32 位或 16 位的分量类型。层号、视口号、图元号只留 `.x`：bifrost 对这三个字段要求单分量。实现在 `panvk_nir_fixup_rast_outputs`。
- 流输出写只在位置段执行：rast 的 `store_global` 不写 shader output，IDVS 的位置段与 varying 段会各执行一遍。同一个顶点会写两次、偏移按两倍推进。因此把 `store_global` 包进 `load_shader_output_pan` 的位置段位里，varying 段随常量折叠消失。
- 几何着色器自己的内存写不在 rast 段执行：应用的写只在主 GS 里执行一遍，rast 段里的由 poly 去掉，见[应用的内存写只在主 GS 生效](#应用的内存写只在主%20GS%20生效)。
- 16 位输出：poly 的输出临时变量是 32 位的。几何着色器写 16 位值的槽，在交给 poly 之前放宽成 32 位；rast 段写硬件 varying 时，这些槽取低 16 位写回，分量类型为 `float16` 或 `uint16`。见下面的"16 位输入输出"与"内部几何着色器的 16 位槽"。

### 16 位输入输出

poly 只按 32 位处理阶段之间的内存读写：写顶点输出缓冲断言值是 32 位，输出临时变量用 32 位的未定义向量拼接，读写按每个分量 4 字节定址。当几何着色器、软件顶点着色器、外壳或域着色器读写 16 位的接口变量时，编译管线在 poly 里断言失败，进程以 `0xC0000409` 退出（开发板实测）。

因此，驱动在交给 poly 之前把这些 16 位读写放宽到 32 位：写之前按位零扩展，读按 32 位读、再取低 16 位（`panvk_nir_widen_io16`）。几何着色器在 `panvk_nir_lower_gs` 里先记下写 16 位值的槽、再放宽，rast 段的输出修正把这些槽收窄回 16 位。各阶段放宽哪一侧、收窄的理由与限制见[图形的设计](../../commands/graphics/design.md#阶段之间的%2016%20位输入输出)。

### 内部几何着色器的 16 位槽

驱动生成的两种内部几何着色器（本文件的直通几何着色器与[多边形模式几何着色器](../../raster/fill-mode/design.md)）不走上面的 collect 一路：它们搬哪些槽、每个槽按多少位搬，是驱动在生成时自己决定的。顶点（或域）着色器写 16 位向量的槽，只有那个阶段的硬件变体的 varying 输出表里才有记录，因此两种键里各带一份"16 位槽"掩码：

| 环节 | 做什么 | 位置 |
|---|---|---|
| 绘制准备 | 按顶点（或域）着色器硬件变体的 `info.varyings.output[]` 算掩码：扫整张表，格式的分量为 16 位就是 16 位槽。这张表把 16 位整数也记成浮点格式（`pan_nir_collect_varyings.c` 的 auto32 判断，`varying_format` 只命中 16 位 `FLOAT`），因此掩码里的 16 位槽都记成浮点。点大小要从掩码里去掉，理由见下 | `panvk_io16.h` 的 `panvk_io16_slots_from_varyings` 与 `panvk_tess.h` 的 `panvk_poly_buffer_io16_slots`，调用处 `csf/panvk_vX_cmd_gs.c` 的四处 |
| 键 | 掩码进 `panvk_passthrough_gs_key` 与 `panvk_polygon_mode_gs_key` 的哈希与比较，掩码不同的绘制用不同的着色器 | 两个键所在的头文件 |
| 生成 | 16 位槽按 16 位读、按 16 位写（浮点 `float16`、整数 `uint16`），其余槽按 32 位。上一行的掩码只带浮点，这两种着色器实际只写 `float16`；`uint16` 那一支在下一行收窄应用几何着色器的槽时用到 | `panvk_nir_passthrough_gs`、`panvk_nir_polygon_mode_gs` 的复制循环 |
| 之后 | 与应用的几何着色器相同：交给 poly 之前放宽成 32 位，rast 段按记下的槽收窄回 16 位 | `panvk_nir_lower_gs` |

掩码扫整张表，不按 `output_count` 划范围：表的下标是输出的驱动位置，位置这类内置输出占前面的下标，而 v9+ 的 `output_count` 只数一般 varying 的槽（`pan_compiler.c` 的 `pan_shader_update_info` 重写）。按 `[0, output_count)` 扫时 `vkgfx` 的 `io16poly`/`io16store` 把掩码算成 0x0（开发板实测：`output_count` 1、掩码 0x0，扫到的唯一一项是 `VARYING_SLOT_POS`，`VAR0` 的 16 位项在下标 1）。

点大小不进掩码。顶点（或域）着色器写 `gl_PointSize` 时，硬件变体的 varying 表把它记成 `R16F`：后端（bifrost 的 `nir_lower_point_size`）先用 32 位常量把点大小夹到不小于 1，再转成 f16 写进硬件 varying；而软件变体写进顶点输出缓冲的是 32 位浮点。掩码含这一位时，生成器与 rast 段按 16 位搬点大小，后端夹取时 16 位的值与 32 位常量混在一个算式里，`nir_builder.c` 第 98 行的 `src_bit_size == bit_size` 断言中止进程；即使不中止，按 16 位读 32 位的缓冲也只得低半字。`panvk_poly_buffer_io16_slots` 因此去掉这一位，两种内部几何着色器把点大小按 32 位搬，rast 段按 32 位写，后端仍然夹取并收窄成 f16。

四处调用点都调用这一个函数：直通几何着色器的顶点着色器分支（没有几何着色器的邻接拓扑、写内存的顶点着色器、没有几何着色器的流输出）与域着色器分支（细分点模式），多边形模式几何着色器的两个分支同理。三条模拟路径都有点大小这一位，见[排障](troubleshooting.md#13-写点大小的着色器走内部几何着色器时进程中止nir-位宽断言)。应用不写 `gl_PointSize`、poly 也不补时，键里本来就没有这一位。

不这么做的结果：顶点着色器写 `f16vec4` 输出、绘制又绑了这两种着色器之一时，rast 段按 32 位写这个槽，片元着色器按 F16 读，从分量 1 起读到错位的半字；标量碰巧还对。16 位向量与标量在片元读回时差一位就足够区分，`vkgfx` 的 `io16poly` 与 `io16store` 两条子测试各覆盖一种内部几何着色器。见[图形的设计](../../commands/graphics/design.md#驱动内部的两种几何着色器)。

四处取值一致才算这条路通了：掩码（上表第 1 行）、生成器的读写位宽（第 3 行）、rast 段收窄时用的槽表与分量类型（第 4 行，`panvk_nir_collect_io16_outputs` 与 `panvk_io16_rast_src_type`）、片元着色器读 F16 的布局（`pan_nir_collect_varyings` 的 varying 输入表）。varying 缓冲的槽号与起始字节只由固定槽数与 location 决定，与位宽无关。四处之间只要有一处按别的位宽算，片元着色器读到的就是错位的半字。逐处的取值来源、单测覆盖的范围，以及单测到不了的硬件一侧（varying 段写 F16 与片元取 varying 是否按同一个 16 位布局解释）见[图形的设计](../../commands/graphics/design.md#16%20位槽在四处的取值)。

### 应用的内存写只在主 GS 生效

count 段、主 GS 与 rast 段是同一个几何着色器的几遍执行：count 段只数每个输入图元发出多少顶点与图元，主 GS 执行一遍几何着色器、把输出图元的顶点号写进输出索引缓冲，rast 段为每个输出顶点重新执行一遍。应用的内存写（存储缓冲写、图像写、原子）只在主 GS 里生效：主 GS 是计算作业，每次调用恰好执行一遍，与发出多少图元无关——一个图元都不发出的调用也仍然执行，poly 不再为写内存的着色器补 dummy 图元；越界线程由 `panvk_nir_guard_poly_threads` 挡掉（见[副作用的执行条件](#副作用的执行条件)）。count 段与 rast 段里的同一批写由 poly 在拆段时去掉，三段合起来每次调用执行一遍。

| 段 | 调用位置 | 去掉什么 |
|---|---|---|
| rast 段 | 克隆之后先把结果被用到的原子换成读转交区（见[原子返回值的转交](#原子返回值的转交)）；`lower_to_gs_rast` 之后、生成流输出写之前去写 | 应用的全部内存写；结果被用到的原子换成主 GS 那一遍的返回值（调用方不打开转交时换成 0） |
| count 段 | `create_geometry_count_shader`：从拆段前的着色器克隆并去掉输出之后，生成数量写之前 | 应用的全部内存写，结果没有使用者的原子 |
| 主 GS | 不去；rast 克隆之后紧接着在结果被用到的原子后面加一条写转交区 | 应用的写原样留下，就是在这一段执行 |

主 GS 不去写之后，静态形状的主 GS 不再被 poly 的静态拓扑优化整个折成空程序（空的主 GS 只在没有内存写、也没有要转交的原子与子组结果时才有），驱动按二进制非空派发。`src/poly` 由 Vulkan 驱动与 OpenGL 驱动共用，两边的几何着色器都经过这一步。

判据与做法：

- 一条指令算不算应用的内存写，看它是否写外部内存（`nir_intrinsic_writes_external_memory`），不按指令逐个列，rast 段与 count 段的去写用同一个判据。存储缓冲写在 v9 及以上是 `store_ssbo`（地址是资源句柄加偏移），经缓冲设备地址的写是 `store_global`，离线单测里还有 deref 形式；逐个列时遗漏一种，那一种写就留在段里多执行一遍，控制它的原子也因结果仍被用到而留下。
- poly 自己的写与应用的写是同几种指令（主 GS 写输出索引缓冲与 rast 段的流输出写是 `store_global`，count 段的数量写是 `store_global` 或 `global_atomic`），不靠指令种类区分，靠次序：count 段在生成数量写之前去写，rast 段在生成流输出写之前去写，主 GS 不去写。
- count 段的去写（`strip_app_side_effects`）反复执行四件事直到没有变化：去掉应用的写与结果没有使用者的原子、去掉无用指令、把两边取值相同的 phi 换成它的取值、去掉空分支。要换 phi 的原因：写删掉之后分支汇合处可能留着两边取值相同的 phi，带 phi 的空分支不会被当作死代码删掉，分支的条件（原子的结果）就一直算被用到。
- count 段先去掉输出（`store_output` 与发出图元的内部指令），再去写：只被输出用到的原子结果因此也算没有使用者。
- rast 段的去写（`strip_rast_app_writes`）一条调用去掉全部应用的写。结果被用到的原子在这之前已经换成读转交区；剩下的（调用方不打开转交，或结果不是 32、64 位标量）把结果换成 0。没有内存写的几何着色器（含驱动内部的直通与多边形模式几何着色器）在这一步没有指令可改，rast 的 NIR 逐字不变。

count 段只在发出的数量不是常数时存在，并且只在带流输出或打开几何、裁剪统计的绘制里派发（见[派发链与段序](#VK-GTS-GEOM-CHAIN%20派发链与段序)）。每次调用发出固定数量的几何着色器没有 count 段，即使它有内存写：内存写可以让形状变动态（例如发出顶点在原子结果的分支之后，poly 数不出常数个索引），但 count 段只看各流发出的图元数，每次调用发出的数量固定时它仍是常数，count 段照样不存在。

不去掉时的现象：应用的写留在 count 段或 rast 段里时，按所在段多执行——count 段在派发它的绘制里多执行一遍，rast 段按输出顶点重复，IDVS 被 GPU 整次重新执行时更多且次数没有上限（见[副作用的执行条件](#副作用的执行条件)）。用原子比较交换保证“整次绘制只执行一次”的着色器对此最敏感：同一次绘制里各段先后执行同一句比较交换，只有先执行的段换得成功，受它保护的读写跟着落在先执行的段里，不受保护的原子按所在段多计。离线单测 `gs mutable ssbo` 拿 CTS `dEQP-VK.binding_model.mutable_descriptor.single.storage_buffer.*.geom` 的几何着色器核对三类写只在主 GS 里、count 段与 rast 段一条不剩，见[测试](testing.md#离线单测)。

限制：结果仍被用到的原子留在 count 段里，例如原子的结果决定发出几个顶点。这类原子删不得（删了结果没有来源，发出的数量就算不出），派发 count 段的绘制里它比主 GS 多执行一遍。rast 段里它不执行，返回值从转交区读回主 GS 那一遍的值（见[原子返回值的转交](#原子返回值的转交)）。受这类原子的结果控制的存储与图像写在两个段里仍然去掉，只有主 GS 里的原子与写执行。

### 原子返回值的转交

几何着色器常把原子的返回值经输出交给片元着色器，例如 `geom_out = atomicAdd(counter[i], 1u);`。rast 段为每个输出顶点重新执行几何着色器、计算这个输出，却不能再执行原子（见上一节）。原子换成常数时，所有调用的输出都是同一个值，CTS `dEQP-VK.glsl.opaque_type_indexing.atomic_counter.*_geometry` 要求 64 次调用在同一个计数器上取得互不相同的返回值，开发板上因此报 "Duplicate result value from counter 0. Value 0 found 64 times."。

做法：主 GS 把返回值写进一块转交区，rast 段在同一位置读回。输出与内存里的计数来自同一次原子，原子每次调用仍只执行一遍；rast 被 GPU 整次重新执行时只是多读几次，结果不变。

| 项 | 内容 | 位置 |
|---|---|---|
| 开关 | `poly_gs_debug::forward_atomic_results`，原子与子组结果共用。PanVK 与 gallium 都打开；没有要转交的结果时 `atomic_result_words` 为 0，生成的 NIR 与没有这项时相同 | `panvk_nir_lower_gs.c` 的 `panvk_nir_lower_gs_debug`；gallium `pan_gs.c` 的 `panfrost_gs_lower_nir` |
| 哪些原子 | 写外部内存、有结果、结果有使用者、结果是 32 或 64 位标量 | `poly_nir_lower_gs.c` 的 `is_forwarded_atomic` |
| 哪些子组运算 | 结果取决于通道组成、有结果、结果有使用者；集合与 PanVK 的 `panvk_intrinsic_is_lane_dependent` 相同，见下文"子组结果的转交" | `is_forwarded_lane_op` |
| 每次调用的字数 | 各条结果的字数之和：分量数 ×（64 位时 2，否则 1）；循环里的结果按 32 次计（几何着色器实例化最多 32 份）；上限 1024 个字，原子与子组结果合计，超出时编译写一行警告。写进 `poly_gs_info::atomic_result_words`，0 表示不转交 | `count_forwarded_result_words` |
| 地址 | 转交区起点 + (调用号 × 每次调用的字数 + 序号) × 4。调用号是实例号 × 每实例图元数 + 图元号，主 GS 与 rast 算法相同；序号是本次调用里已执行的转交结果占的字数，随执行递增，原子与子组结果按指令次序共用 | `atomic_result_slot` |
| 主 GS | 每条转交的原子或子组运算之后，地址合法时把结果写进转交区；布尔与 8、16 位的结果扩成 32 位写 | `forward_results_main` |
| rast 段 | 每条转交的原子或子组运算换成"地址合法时读转交区，否则取 0"，读回的值收窄回原位宽；之后的去写看不到它 | `forward_results_rast` |
| 地址合法 | 转交区放得下全部调用（`bottom` + 调用数 × 字数 × 4 不超过 `size`，`bottom` 带溢出位时不成立）、调用号在网格内（rast 另核图元号与实例号，挡住 fence 顶点与填充槽）、序号加字数不超过每次调用的字数 | `atomic_result_slot` |

转交区由 `poly_geometry_params::atomic_results_heap` 指向的一个 `poly_heap` 描述：转交区从 `base + bottom` 起，到 `size` 为止。poly 在主 GS 与 rast 里按这三个字段在执行时计算地址，驱动只填这一个字段：

- 直接绘制：`cmd_gs_upload_direct_params` 调 `gs_alloc_atomic_results`，在命令缓冲内存里分一块，开头 16 字节是 `bottom` 为 0 的 `poly_heap`，之后是 调用数 × 字数 × 4 字节（由 `panvk_gs_fill_direct_params` 计算，超过 32 位时按 `PANVK_GS_DIRECT_ATOMIC_RESULTS` 写原因并丢弃这次绘制）。区内不清零：rast 只读主 GS 这次写过的位置。
- 数量在 GPU 上的绘制（间接、图元重启、细分接几何着色器）：`gs_set_atomic_results_heap` 填设备 heap 的状态地址。转交区紧接在 setup 内核的分配之后，不推进 `bottom`；这次绘制之后没有别的分配，下一次从 heap 分块的绘制先等这次的 rast 执行完再清 `bottom`。带图元重启的直接绘制在 CPU 上核 heap 用量时把转交区一并计入（`gs_heap_bound_ok`）。heap 剩余空间放不下时 poly 不转交，rast 读到 0。

gallium 也只填这一个字段：数量已知的绘制从每批几何 heap 切一块并建 `bottom = 0` 的描述符；数量在 GPU 上的绘制复用本批细分 heap 的描述符，并在 rast 后记等待，防止下一笔分配提前覆盖。字节数、换批与屏障规则见 [gallium 的原子返回值转交区](../../../d3d-umd/gs-so/gs-compile/design.md#原子返回值转交区)。

主 GS 与 rast 收集到的必须是同一组结果：rast 从拆段前的着色器克隆之后、`lower_to_gs_rast` 改输出之前换原子与子组运算；主 GS 在 rast 克隆之后紧接着加写，中间没有别的改动。序号随执行递增而不按指令编号，循环里的原子每转一次占一个新位置。

限制：

- 控制流还取决于本次调用读到的存储缓冲内容时，主 GS 与 rast 可能读到不同的内容（中间有别的调用写过），两边走的分支不同，序号会错开。这是把几何着色器拆成两遍执行的限制。
- 循环里的原子或子组运算执行次数超过 32 次、或每次调用的字数超过 1024 时，超出的那几条在 rast 里取 0。字数超过 1024 时编译写一行 `poly GS ... forwarded atomic/subgroup results need <n> words per invocation, limit is 1024; results beyond the limit read as 0 in the rasterization stage`。
- 结果只流进本调用自己的存储写时（`buf[atomicAdd(n, 1u)] = v;`）也转交：主 GS 多一条写，rast 里读回的值随着那条存储写一起被去掉。

### 子组结果的转交

rast 段为每个输出顶点重新执行几何着色器。主 GS 是 64×1×1 工作组的计算作业，rast 段是 IDVS 的位置段，同一次调用在两边落在不同的子组与通道上，rast 段重新计算的 ballot、reduce、通道号与主 GS 不同。Vulkan CTS 子组测试的 framebuffer 变体在几何阶段把子组结果写进输出、由片元读回，两者不同时判为失败。因此，结果取决于通道组成的子组运算按原子返回值的做法转交：主 GS 执行一次并写进转交区，rast 段读回同一结果。

- 计入的运算：带 `NIR_INTRINSIC_SUBGROUP` 语义的 intrinsic，以及读通道号、五个子组掩码、子组号与子组个数的系统值；不计入常量 `load_subgroup_size`。poly 收到的几何着色器已经降过系统值，不再识别系统值变量。集合与 PanVK 的 `panvk_intrinsic_is_lane_dependent`（`panvk_vs_sidefx.h`）相同；poly 由两个驱动共用，不能包含 PanVK 的头文件，两处各写一份，改一处时另一处同样改。
- count 段不转交：count 段与主 GS 用同一个工作组形状、同一套调用号（`calc_unrolled_id`）与同一个派发网格，count 段又是主 GS 去掉输出与内存写后的副本，第 k 次调用在两段落在同一个子组的同一个通道上，结果相同。由子组结果决定发出几个顶点时，count 段自己计算的数量与主 GS 一致。
- gallium 同样打开 `forward_atomic_results`，几何着色器的子组结果同样转交。
- 有子组运算的几何着色器因此报告子组阶段，阶段位的取值见[着色器模型 6.x 的编译缺口](../../../umd-common/shader-compiler/sm6-gaps/reference.md)（`UMC-CC-SM6`）。

### 副作用的执行条件

几何着色器里写存储缓冲、写图像、做原子这几类操作有副作用。这几类写每次调用只执行一遍，位置在主 GS：主 GS 是计算作业，一个线程是一次调用，越界线程由 `panvk_nir_guard_poly_threads` 挡掉，折网格多出来的实例由 `guard_gs_instances` 挡掉（见[为什么要再降一遍](#为什么要再降一遍)）。写的执行与发出几个图元无关，poly 因此不再为写内存的着色器补 dummy 图元。

rast 段为每个输出顶点重新执行一遍几何着色器，还会为索引缓冲里的填充槽（动态形状）或 IDVS 的 fence 顶点（静态形状）执行，IDVS 本身也可能被 GPU 整次重新执行；带统计的绘制里 count 段再执行一遍。这几类写留在 rast 段或 count 段里就会成倍执行，poly 在拆段时把它们去掉（`src/poly/nir/poly_nir_lower_gs.c`）：rast 段由 `strip_rast_app_writes` 全部去掉，结果被用到的原子换成从转交区读回主 GS 那一遍的返回值（见[原子返回值的转交](#原子返回值的转交)；越界调用不发出图元，读不到时取的 0 不会被任何有效输出读取）；count 段由 `strip_app_side_effects` 去掉，结果仍被用到的原子删不得（结果决定发出几个顶点时数量算不出），派发 count 段的绘制里它比主 GS 多执行一遍，是已知限制。

去掉之后 rast 段里还在执行的只有流输出写，它有自己的 `live` 条件（`create_gs_rast_shader`）：图元号与实例号都在网格内、且这个顶点落在本调用发出的某条条带里（`in_emitted_prim`）。条带那一项挡的是条带基、条带长度这些“没落进条带时是未定义值”的变量，流输出的地址公式要读它们。

rast 段的内存写还有一层位置段守卫：不写 shader output 的内存写在 IDVS 的位置段与 varying 段会各执行一遍，包进位置段条件后只在位置段执行。PanVK 一侧是 `panvk_nir_lower_poly.c` 的 `panvk_nir_guard_rast_writes`，gallium 一侧共用同一个判断（`pan_nir_poly.c` 的 `pan_nir_guard_rast_writes`，`pan_gs.c` 调用）。D3D 一侧的几何着色器没有可读写资源，走不到这段。

### 应用几何着色器的多边形模式变体

多边形模式（`VK_POLYGON_MODE_LINE`、`VK_POLYGON_MODE_POINT`）作用于光栅化前最后一个阶段输出的多边形："These modes affect only the final rasterization of polygons: in particular, a polygon's vertices are shaded and the polygon is clipped and possibly culled before these modes are applied." [参考: ext-src\vulkan-docs\chapters\primsrast.adoc:3642-3644]。有几何着色器时，多边形是几何着色器输出的三角形带拼成的三角形："The vertices output by the geometry shader are assembled into points, lines, or triangles based on the output primitive type and the resulting primitives are then further processed as described in [primsrast]" [参考: ext-src\vulkan-docs\chapters\geometry.adoc:90-92]。

没有应用几何着色器时，驱动在顶点（或域）着色器之后接一个内部多边形模式几何着色器（见[线框与点填充](../../raster/fill-mode/design.md)）。应用绑了几何着色器时这条路接不上：几何段之后没有第二个几何段。rast 段（硬件顶点着色器）每个输出顶点单独执行，无法获得同一三角形另外两个顶点的位置，也不能在那里按三角形剔除。驱动因此把同一套换法并进应用几何着色器本身，另编一份变体：

1. 换法在 I/O 降成 `store_output`、16 位输出放宽成 32 位之后、poly 拆段之前并进去（`panvk_nir_lower_gs.c` 的 `panvk_nir_lower_gs_debug`，换法本身是 `panvk_polygon_mode_gs.c` 的 `panvk_nir_lower_gs_polygon_mode`）。
2. 应用的每条 `store_output` 改为写"当前顶点"的一组局部变量；每次 `emit_vertex` 时，同一条带里已有两个顶点就得到一个三角形：
   - 朝向与剔除按三角形的绕向算：偶数号三角形按 (前前一个, 前一个, 当前)，奇数号三角形按 (前一个, 前前一个, 当前)（`panvk_polygon_mode_strip_winding_vertex`）；
   - 剔除距离也按三角形判：某个剔除距离在三个顶点上都小于 0 时剔除整个三角形（"If the cull distance for any enabled cull half-space is negative for all of the vertices of the primitive under consideration, the primitive is discarded." [参考: ext-src\vulkan-docs\chapters\vertexpostproc.adoc:920-922]），读的是剔除插值量槽（见[裁剪与剔除距离](../../raster/clip-cull/design.md)）；没被剔除的三角形换出的顶点把剔除插值量写成 1.0，换出的线与点不再按各自的端点判。判法是纯函数 `panvk_polygon_mode_tri_cull_distance_culled`，着色器里同一算式；
   - 没被剔除的三角形按应用的顶点序换成线带 v0 v1 v2 v0（`PANVK_DEBUG` 含 `polygon_mode_line_list` 时换成线段列表）或三个点，写朝向输出与加过深度偏移的位置，点模式的点大小写 1.0，每个三角形之后结束一条条带；其余输出照应用写的搬，同一个槽里各分量按写它的那条 `store_output` 的类型写回；
   - 视口号取三角形 provoking 顶点的（条带三角形取第一个时是前前一个，取最后一个时是当前）；
   - 片元着色器声明为平直（`Flat`）的输出在换出的每个顶点上都取三角形 provoking 顶点的值，见下面的"平直输出"；
   - 最后三个顶点的记录往前挪一格。
   应用的 `end_primitive` 改为把条带计数清零。
3. 朝向算式、剔除（含剔除距离）、深度偏移与输出写法与内部多边形模式几何着色器是同一份代码（`triangle_facing`、`tri_cull_distance_culled`、`store_cull_inside_ones`、`biased_positions`、`store_polygon_mode_vertex`），读同一组图形 sysval（`panvk_vX_shader_variants.c` 的 `polygon_mode_gs_layout`）。
4. 换出的几何着色器输出线带、线段列表或点，最多输出顶点数是原来的三角形数乘每个三角形的输出顶点数（`panvk_polygon_mode_app_gs_vertices_out`），实例化时 poly 再乘调用数。不带流输出时剔除在运行时，poly 拆出的形状总是动态索引；带流输出时每个三角形都发出（见下面的"带流输出"），每次调用发出的数量是常数时形状可以是静态的。线带每个三角形恰好一条 4 个顶点的条带，拆段时告诉 poly 每条带不少于 4 个顶点（`poly_gs_debug::min_strip_vertices`，取值 `panvk_polygon_mode_app_gs_strip_vertices`），每个三角形的索引槽是 4 个索引加 1 个重启，而不是按"每条带 2 个顶点"的最坏情形留 6 个。

无参考：Asahi 的硬件有填充模式，多边形模式直接写进光栅状态 [参考: src/asahi/vulkan/hk_cmd_draw.c:1931-1942、:2413]，没有这条路径；poly 也没有对应的换法。上面的做法按规范原文与 PanVK 的内部多边形模式几何着色器推出。

编译与挂载：

- 应用打开 `fillModeNonSolid`、多边形模式可能不是 FILL（Vulkan 恒为真，D3D12 按管线状态）、几何着色器输出三角形带、只写 0 号流时（带不带流输出都一样），编几何着色器的同时编 LINE 与 POINT 两份变体（`panvk_polygon_mode_app_gs_variants_needed`；`panvk_vX_shader_variants.c` 的 `compile_polygon_mode_gs_variant`）。多边形模式是绘制时的动态状态，编译时不知道，因此两份都编。
- 驱动内部的直通几何着色器与多边形模式几何着色器不编变体（按 NIR 名字 `PANVK_PASSTHROUGH_GS_NAME`、`PANVK_POLYGON_MODE_GS_NAME` 认）：绑它们时多边形模式已由内部多边形模式几何着色器处理或按填充画，变体永远用不到。
- 变体是一个几何着色器对象，挂在应用几何着色器的 `polygon_mode_variants` 上，随它上传与销毁。变体的 `is_polygon_mode` 为真、`is_passthrough` 为假，`polygon_mode_parent` 指回应用几何着色器：资源表、推常量与几何统计照应用的几何着色器算；关硬件剔除、关硬件深度偏移、片元着色器的朝向开关与线模式的扩展位置 FIFO 与内部多边形模式几何着色器相同。
- 变体只编自己的 rast 与主 GS 两段。count 与 pre-GS 两段数的是换法之前的三角形，与应用几何着色器的那两段逐位相同，不另编、不另存：`panvk_shader_gs_variant` 对变体取这两段时返回应用几何着色器的那两段，推常量打包、资源表的集合掩码与 sysval 的读者判断都经它取；count 缓冲的布局也取应用几何着色器的。几何统计的几何图元数、裁剪统计与图元生成查询因此数的是换法之前的三角形，与规范的"多边形模式在剔除之后生效"一致；变体自己拆出的 count 与 pre-GS 丢掉。
- 序列化：几何着色器的二进制在四个变体之后多一个字节的有无掩码，随后按位序每份变体写自己的 `poly_gs_info` 与 rast、主 GS 两段；阶段号、编译环境、距离个数与 count、pre-GS 两段不重复写，读回时从应用几何着色器取（`panvk_vX_shader.c` 的 `deserialize_polygon_mode_variant`）。格式变化时递增 `PANVK_SHADER_BINARY_FORMAT_VERSION`。
- 换法并不进去时不挂变体，编译时写一行 `gets no polygon mode … variant: the polygon mode lowering refused it, <原因> (output slot <槽号>, value <取值>)`，原因是没写位置、某条 `store_output` 的槽偏移不是常量、写了 32 位以外的输出（取值是位宽）、槽号不小于 64，或用了 0 号以外的流（`enum panvk_polygon_mode_app_gs_lower`）。换法并进去了而 poly 拆不开时写 `poly_nir_lower_gs failed on the lowered shader`，带每次调用的输出顶点数与调用数。

绘制时的选路（`csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_polygon_mode`，结论是纯函数 `panvk_polygon_mode_route`）：

| 应用几何着色器 | 多边形模式是 LINE 或 POINT 时 |
|---|---|
| 输出点或线 | 不进选路：多边形模式对点与线不起作用 |
| 输出三角形带、没有变体 | 按填充画，写原因 `the bound application geometry shader has no polygon mode variant` |
| 输出三角形带、有变体 | 绑定槽换成对应模式的变体，有无细分、直接与间接绘制、带不带流输出相同 |

模式回到 FILL 或这次绘制不选路时，绑定槽换回应用的几何着色器（`polygon_mode_unbind`）。图元重启的对调标志只给内部多边形模式几何着色器存与读，变体不读。

光栅化段的索引放不放得下 32 位。换法让每个输入图元写的索引变多，索引数与索引值都可能超出 32 位，而应用的几何着色器（或没有几何着色器时）不超：

- 动态索引形状下，主 GS 写的索引值是 (展开后的图元号 × 索引值跨度 + 输出顶点号) × 流号乘数 + 流号，展开后的图元号是 (实例号 << primitives_log2) + 图元号 [参考: src/poly/nir/poly_nir_lower_gs.c 的 calc_unrolled_index_id 与 src/poly/geometry.h 的 poly_write_strip]。跨度是输出顶点数（实例化时乘调用数）取整到 2 的幂，记在 `poly_gs_info::index_value_stride`（含流号乘数）。最大索引值是 ((实例数 - 1) × 2^primitives_log2 + 每实例图元数) × 跨度 - 1，要小于重启值 0xffffffff（`panvk_cmd_gs_params.h` 的 `panvk_gs_index_value_end64`）。变体的跨度最多是应用几何着色器的 4 倍（输出 2 的幂个顶点的三角形带）；每实例图元数与输出顶点数两次取整到 2 的幂，索引值可能比索引数（每图元索引槽数 × 图元数 × 实例数）先超限。
- 数量在 CPU 上的直接绘制（没有细分、不是间接）：`cmd_gs_bind_polygon_mode` 在绑变体或内部多边形模式几何着色器之前按这次绘制的顶点数与实例数判（`panvk_gs_direct_draw_rast_fits`，图元数按没有图元重启算，是上界），放不下时这次绘制按填充画，写一行 `drawn filled: with the … geometry shader … the rasterization index value exceeds 32 bits (value …; shape …, … index slot(s) per input primitive, index value stride …, vertices …, instances …)`（索引数超限时是 `rasterization index count exceeds 32 bits`）。不论绑哪个几何着色器都放不下的绘制由 `panvk_gs_fill_direct_params` 丢弃并写原因，两处用同一个判断（`panvk_gs_rast_indices_fit`）。
- 数量在 GPU 上的绘制（间接、细分接几何链）不判索引值，由 heap 的大小保证：输出索引缓冲从 64 MiB 的 heap 里分，索引数不超过 2^24，索引值上界不超过索引数的 16 倍（`csf/panvk_vX_cmd_gs.c` 的 `static_assert`）。

代价：

- 编译：输出三角形带的几何着色器在打开 `fillModeNonSolid` 时多编两份 rast 与主 GS。
- 绘制：索引槽按换出的最多输出顶点数分，rast 段为每个输出顶点重新执行一遍换过的几何着色器。

平直输出：规范的平直着色取图元 provoking 顶点的值（"The output values assigned are those of the provoking vertex of the primitive." [参考: ext-src\vulkan-docs\chapters\vertexpostproc.adoc:735-738]），多边形模式只影响最后的光栅化（primsrast.adoc:3642-3644）。换出的三条边与三个点因此都取三角形 provoking 顶点的值，而不是各条边自己的 provoking 顶点。哪些槽是平直的由片元着色器的输入修饰决定，换法编译时不知道，做法是运行时选源顶点：

- 片元着色器编译时记下声明为 `Flat` 的输入槽（`panvk_fs_flat_input_slots`，按 `VARYING_SLOT` 编号的 64 位掩码），存在片元段变体的 `fs.flat_inputs`，随着色器序列化（格式版本随之递增）；
- 绘制时这个掩码交给几何链的 `poly_geometry_params::flat_outputs`（`csf/panvk_vX_cmd_draw.c` 与间接细分接几何链的 `cmd_tess_gs_prepare_indirect_params`，取值 `panvk_cmd_fs_flat_inputs`）；
- 换法读它（`nir_load_flat_mask`，poly 在主 GS 与 rast 里都降成几何参数缓冲的读取），掩码里置位的槽取 provoking 顶点（取第一个时是前前一个，取最后一个时是当前）的值，其余槽取输出顶点自己的那个顶点（纯函数 `panvk_polygon_mode_flat_corner`）。内部多边形模式几何着色器用同一个函数，provoking 顶点在它的输入次序里是第 0 个或第 2 个（带邻接时第 0 个或第 4 个）。

带流输出：流输出在光栅化之前，捕获的是几何着色器输出的三角形；多边形模式只改光栅化。换法与 poly 分工如下，流输出的写仍在 rast 段（poly 的做法不变），只是按三角形记账与写：

1. 换法仍把每个三角形换成一条 4 个顶点的线带或 3 个点，另有三处不同（`panvk_nir_lower_gs_polygon_mode` 在几何着色器带流输出信息时）：被剔除的三角形（朝向或剔除距离）也发出，位置的 w 写成 NaN，硬件不画它，与 poly 丢弃非光栅化流的顶点同一做法；三个顶点按流输出的次序发出——规范按三角形带分解出的三角形写，第 i 个三角形取第一个顶点为 provoking 时是 (i, i+1+i%2, i+2-i%2)，取最后一个时是 (i+i%2, i+1-i%2, i+2)（`panvk_polygon_mode_xfb_strip_vertex`，与 `src/poly/prim.h` 的 `poly_map_vertex_in_tri_strip` 同一映射），线带的第 4 个顶点回到第 1 个；流输出信息捕获位置（或点模式下的点大小）时，这一项改指原值槽 `PANVK_POLYGON_MODE_XFB_SHADOW_POS`（`VARYING_SLOT_TEX6`，点大小是 `TEX7`），换法往那里写换法之前的值：换法给位置的 z 加了深度偏移、把点大小写成 1.0，流输出要的是原值。
2. poly 拆段时按 `poly_gs_debug` 的三项处理（`src/poly/nir/poly_nir_lower_gs.c`）：`xfb_polygon_mode_triangles` 为真时每条线带的前 3 个顶点（点每 3 个）算一个流输出三角形，计数（`emit_primitive` 的流输出图元数）、pre-GS 的每图元顶点数（3）与 rast 的写地址（三角形号 × 3 + 三角形内序号，第 4 个顶点不写）都按三角形；`xfb_only_outputs` 里的原值槽只写进流输出，不交给光栅化，rast 的 `outputs_written` 去掉它们；`count_layout` 给出应用几何着色器的计数布局，rast 按它读计数缓冲。
3. 变体的 count 与 pre-GS 两段本来就取应用几何着色器的（见上面的"编译与挂载"），流输出的偏移、截断与查询按换法之前的三角形算；变体的 rast 读计数缓冲时必须用同一份布局（每条流的静态图元数、计数缓冲里的序号）。为此应用几何着色器拆段时 poly 把它数出的布局交出来（`poly_gs_debug::count_layout_out`，存在 `panvk_gs_nir::count_layout`），编变体时交回给 poly（`compile_polygon_mode_gs_variant` 的 `parent_count_layout`）。两边数出的三角形数相同：应用几何着色器每条带 L 个顶点记 L - 2 个图元，变体每个三角形一条带、记 1 个。
4. 线段列表的对照做法（`polygon_mode_line_list`）不用于带流输出的几何着色器：poly 按每条线带的前 3 个顶点认三角形。

5. 被流输出捕获、又被片元着色器声明为平直的槽：流输出要每个顶点自己的值，光栅化要原三角形 provoking 顶点的值，一个槽装不下两种值；哪些槽平直要到绘制时才知道。做法是：被捕获的其余单槽输出（位置与点大小以外，裁剪与剔除距离除外）在编译时按槽号从小到大各分一个原值槽 `VARYING_SLOT_TEX0`～`TEX5`（`PANVK_POLYGON_MODE_XFB_SHADOW_GENERIC_FIRST`，共 6 个），流输出信息的这一项改指原值槽，换法往原值槽写各顶点自己的值，原槽仍按平直取 provoking 顶点的值（`xfb_redirect_to_shadows`）。这 8 个原值槽 SPIR-V 着色器写不到，都在 `xfb_only_outputs` 里，不交给光栅化。被捕获的一般槽多于 6 个时，余下的槽退回不按平直取值（流输出仍对，光栅化按换出的各条边自己的 provoking 顶点取值），驱动写一行 `panvk: polygon mode: <对象> <模式>: transform feedback captures output slot <槽号>, but all 6 shadow slot(s) for captured outputs are in use; …`，同一原因只写第一次。

无参考：Asahi 的硬件有填充模式，poly 没有这条路径；做法按规范"流输出在光栅化之前、多边形模式只改光栅化"推出。离线单测 `panvk_polygon_mode_gs_test` 的 `test_app_gs_xfb` 核对换出的顶点次序、被剔除三角形的 NaN、原值槽，以及拆段后应用几何着色器与变体都数出每次调用 3 个三角形；`test_app_gs_xfb_flat` 核对同一个槽既被捕获又平直时，原值槽是各顶点自己的值、线带三条边的平直值都是 provoking 顶点的值。

没有应用几何着色器、顶点或域着色器带流输出时，内部多边形模式几何着色器同时管捕获，做法与上面的变体相同：

- 键（`panvk_polygon_mode_gs_key`）在模式、图元、输出位、距离个数之后带流输出各缓冲的步长与流输出信息，随输出个数变长（`panvk_polygon_mode_gs_key_set_xfb`，取顶点或域着色器上存的那一份，同直通几何着色器）。没有流输出时哈希与比较只算到输入图元为止，键的字节与改前相同；存放按 `panvk_polygon_mode_gs_key_alloc_size` 分配。
- 生成器（`panvk_nir_polygon_mode_gs`）把流输出信息拷进着色器；每个三角形都发出，被剔除的位置 w 写 NaN；捕获位置、点模式下的点大小与其余单槽输出的项改指原值槽，另写原值（同上第 5 条）；三个顶点按读到的输入次序发出。读到的次序就是流输出的次序：三角形带的奇数号三角形 poly 已按规范的分解次序换过，与直通几何着色器捕获的次序相同。线带因此不换回应用顶点序，带的奇数号三角形三条边的方向与不带流输出时相反；开发板实测两种顶点序画出的图像相同。线段列表的对照做法不用（同第 4 条）。
- 拆段时编译入口按编译入参的种类认出它（`panvk_vX_internal_gs.c` 的 `get_polygon_mode_gs` 经 `panvk_per_arch(compile_internal_gs)` 传 `PANVK_INTERNAL_GS_POLYGON_MODE`，直通几何着色器传 `PANVK_INTERNAL_GS_PASSTHROUGH`；不按着色器名字认，应用的着色器可以起同样的名字），设 `panvk_gs_lower_debug::polygon_mode_gs`，带流输出时给 poly 同样的 `xfb_polygon_mode_triangles` 与 `xfb_only_outputs`。它的 count、pre-GS 与 rast 由同一次拆段得到，计数布局取它自己的；每次调用恰好发出 1 个三角形，数量是常数，形状可以是静态的。
- 绘制时 `cmd_gs_bind_polygon_mode` 的选路不再看流输出：顶点与域着色器两支都由 `bind_polygon_mode_gs_from` 建键、编译与绑定。

离线单测 `panvk_polygon_mode_gs_test` 的 `test_vs_xfb` 核对键、生成出的顶点次序与原值槽、被剔除三角形的 NaN、被捕获与没被捕获的平直槽的取值（被捕获的平直槽光栅化取 provoking 顶点、原值槽取各顶点自己的值），`test_xfb_shadow_shortage` 核对 7 个被捕获的平直槽只有前 6 个分到原值槽、第 7 个退回不按平直取值，以及拆段后每次调用记 1 个三角形（不给 `polygon_mode_gs` 时 poly 记 3 条线段）；`vkgeom -gs` 的 `gs-polymode-vsxfb` 在板上核对捕获与图像。

仍按填充画、不在本节范围的一类：

- 多视图：设备不报 `multiviewGeometryShader`，应用几何着色器不会出现在多视图渲染通道里；没有应用几何着色器的多视图绘制仍按填充画，原因在[线框与点填充](../../raster/fill-mode/README.md)。

间接与带计数的间接绘制不另成一类：变体是普通的几何链，间接路径仍然适用。

### 编译次序

几何着色器的编译分三步：

1. 描述符降低与推常量的显式 I/O 在 poly 拆段之前做一次。资源表只建一份，复制给四个变体；四段共用同一份已经降低的取数。
2. 顶点 I/O 降低：`load_input` 变成 `load_per_vertex_input`，`store_output` 保持原样。poly 按 varying 位置拼输入地址，按 location 排输出。
3. poly 拆成四段，各段再改成编译前的形态：

| 段 | 阶段 | 编译前处理 |
|---|---|---|
| 主 GS | 计算 | 改计算阶段，工作组 64×1×1；挡越界线程；降 `*_poly` 内部指令 |
| count | 计算 | 同主 GS；静态数量时不存在，不派发 |
| pre-GS | 计算 | 工作组 1×1×1；降 `*_poly` 内部指令 |
| rast | 硬件 VS（IDVS） | 修输出字段；流输出写包进位置段；再执行一遍预处理把 poly 新建的临时变量降成 SSA |

顶点着色器编两个变体：

- 硬件变体 `PANVK_VS_VARIANT_HW` 总是编，没有片段着色器时也用它。
- 软件变体 `PANVK_VS_VARIANT_SW` 在下一阶段有外壳或几何着色器、顶点着色器自己带流输出信息、应用打开 `fillModeNonSolid`、应用打开 `geometryShader`（邻接拓扑可能出现），或顶点着色器写内存且能力打开时编（最后一条见[有副作用的顶点着色器](../vs-side-effects/design.md)）。判据 `panvk_vs_sw_variant_needed` 与绘制时绑不绑直通几何着色器的判据是同一个算式，见"绑定判据与软件变体判据是同一个算式"一节。

序列化与反序列化带上顶点着色器的两个变体、几何着色器的四个变体、几何着色器的多边形模式变体（只有 rast 与主 GS 两段，见上一节），以及着色器上的 `poly_gs_info`。读回的着色器变体个数与刚刚编译出的相同。几何着色器的空段（静态数量的 count、静态形状折掉的主 GS）也照样序列化，二进制长度为 0。

## VK-GTS-GEOM-SWVS 软件顶点着色器

### 取数

PanVK 的属性取数已经是 `load_attribute_pan(顶点号, 实例号, 偏移)`，顶点号与实例号是两个显式操作数。软件变体换这两个号：顶点号 = 索引缓冲第 x 项 + 起始顶点（非索引绘制就是 x），实例号 = 线程 y + 这一次派发的实例基数。取表不用重写。改写入口是 `panvk_nir_lower_vs_sw`；非 IDVS 的软件变体没有硬件顶点号，驱动只把 `load_vertex_id_zero_base` 换成原始线程号（`lower_vs_sw_row`）；实例号由 poly 的 `poly_nir_lower_sw_vs` 换成线程 y，驱动在它之前给每条实例号加上实例基数（图形 sysval 的 `vs_sw.instance_base`，只派发一次的绘制是 0）。

派发位置（线程号 x）不是行号本身。poly 在 `lower_vs_before_gs` 里按 `实例号 × 每实例顶点数 + 顶点号` 算顶点输出缓冲的行号。

### 实例数超过 65535

派发网格每维最多 65535 个工作组。直接绘制的实例数超过这个数时，软件变体按实例分成几次 `RUN_COMPUTE`（`csf/panvk_vX_cmd_gs.c` 的 `cmd_launch_sw_vs`，分法是 `panvk_cmd_gs_params.h` 的纯函数 `panvk_sw_vs_chunk`）：

| 项 | 取值 |
|---|---|
| 派发次数 | ⌈实例数 ÷ 65535⌉ |
| 第 i 次（从 0 起）的网格 | （顶点数，min(65535, 实例数 − 65535 × i)，1） |
| 第 i 次的实例基数 | 65535 × i，写在这一次自己那份推常量的 `vs_sw.instance_base` 里 |
| 程序里的实例号 | 线程 y + 实例基数 |

- 第一次派发用派发链已经打包好的那份推常量（基数 0）；之后每一次换基数重新打包一份，不改写已经交给硬件的推常量。实例数不超过 65535 的绘制只有一次派发，命令流与不分次时相同。
- 各次派发写顶点输出缓冲里不同的行（行号 = 实例号 × 每实例顶点数 + 顶点号）。`gl_InstanceIndex` 与逐实例属性取到的也是加过基数的实例号。
- 细分链与几何链的直接绘制都调用这个函数。
- 某一次的推常量打包失败时丢弃这次绘制，写一行日志，见[排障](troubleshooting.md)。
- `RK_VK_TESS_DIAG=1` 时，分成多次派发的绘制写一行 `panvk: sw vs diag:`，给出顶点数、实例数与派发次数；只派发一次的绘制不写。

软件变体不能像计数段与主段那样把实例数折进网格的 z 维。它按 VERTEX 阶段编、由 `RUN_COMPUTE` 执行，硬件给顶点阶段程序的两个号是顶点号与实例号两个寄存器（r60、r61），在计算作业里就是线程号的 x 与 y；工作组号的三个寄存器（r57～r59）只在计算阶段的程序里是工作组号，而后端对 `load_workgroup_id` 不分阶段都取这三个寄存器。开发板实测两处：

| 驱动的做法 | 现象 |
|---|---|
| 软件变体、外壳着色器、计数段与主段都把“线程 y + 工作组号的 z × 65535”无条件编进程序 | 实例数为 1 的细分绘制里，判像素的项整片清屏、只判计数的项通过：外壳着色器（计算阶段）仍然写出细分级别，软件变体写的顶点输出缓冲是空的；几何链的绘制同样画错 |
| 只在实例数超过 65535 时采用那一式 | 实例数不超过 65535 的绘制恢复；524288 个实例的细分绘制一个图元都没有，没有任何故障 |

两处都是软件变体按那一式得到的实例号不小于实例数，整段被挡掉，顶点输出缓冲没有人写 [推断]：没有读到 r59 的取值，两处现象只能由它不是 0 解释。单测 `panvk_nir_lower_poly` 的 `test_sw_vs_instance_chunks` 核对软件变体的程序里没有 `load_workgroup_id`、按 v10 编出的程序不预载 r57～r59。

间接绘制的实例数在 GPU 上，软件变体只派发一次、基数是 0：实例数超过 65535 时 y 维越界，多出来的实例不运行。

### 逐实例属性

Valhall 的属性描述符用 `Frequency` 字段（硬件内部叫 ID select）选按哪个操作数取，用 `Attribute type` 把号换算成元素 [参考: src/panfrost/genxml/v10.xml 的 Attribute]。逐实例属性（`VK_VERTEX_INPUT_RATE_INSTANCE`）在两条路上写法不同，驱动集因此备两份，逐顶点属性两份相同：

| 除数 | 硬件顶点阶段（按实例号取） | 软件变体（按顶点号取） | 元素号 |
|---|---|---|---|
| 0 | `1D`，步长写 0 | 同左，`Frequency` 写 `Vertex` | 恒为第一项 |
| 1 | `1D POT Divisor`，`Divisor R` 为 0 | `1D`，`Frequency` 写 `Vertex` | 实例号 |
| 2 的幂 | `1D POT Divisor`，`Divisor R` 是除数的以 2 为底的对数 | 同左，`Frequency` 写 `Vertex` | 实例号 >> `Divisor R` |
| 其余 | `1D NPOT Divisor` | 同左，`Frequency` 写 `Vertex` | 倒数乘法 |

- 软件变体里，每条 `load_attribute_pan` 的顶点号操作数换成"这个属性取自按实例前进的绑定 ? 实例号 : 顶点号"。哪些属性按实例前进由绘制准备写进图形 sysval 的 `vs.instance_attribs`（第 i 位对应第 i 个属性），着色器按这个掩码选（`panvk_nir_lower_vs_sw_instance_attribs`）。硬件顶点阶段的程序不读这个字。
- 软件变体那一份驱动集与硬件那一份同时生成，只在绑了几何着色器的绘制上生成（`csf/panvk_vX_cmd_draw.c` 的 `prepare_vs_driver_set`）；派发链给软件变体建资源表时用它。
- "第一个实例号 × 步长"在 CPU 上加进描述符的偏移，硬件只管"实例号 ÷ 除数"（`emit_vs_attrib`）。两份相同。
- 为什么软件变体不按实例号取：按实例号取的描述符给软件变体用时，第 2 个实例起取不到自己那一项。除数 1 写 `1D` 或写 `1D POT Divisor`、移位 0，结果相同：CTS `dEQP-VK.geometry.instanced` 实例数 2、4、8 的 12 条与 `vkgeom` `gs-inst-attr` 失败，实例数 1 的通过（开发板实测）。同样的点列表与几何着色器、只把属性改成按顶点取并用 `gl_InstanceIndex` 错开位置的 `gs-inst-points` 通过；驱动对这两项的处理只差属性描述符。按顶点号取的属性在 `RUN_COMPUTE` 下逐线程取对，带索引、多顶点的几何用例都过（开发板实测）。
- 硬件为什么在 `RUN_COMPUTE` 下按实例号取错，没有查清：编出的 `LD_ATTR` 的实例号操作数是线程 y（r61）；gallium 的 D3D10 几何路径用同样的编码，实例号操作数同样来自线程 y，开发板上取对了 [推断]。上板时 `vkgeom` 的 `gs-inst-diag` 逐实例打印几何段收到的实例号与取到的项，见 [testing.md](testing.md)。
- 除数 0 与 1 换成按顶点号取之后，只用到已在开发板上证过的组合（`1D` 按顶点号取）。除数大于 1 时，按顶点号取的 `1D POT Divisor` 与 `1D NPOT Divisor` 是否同样换算，没有开发板用例 [推断]。
- 选编码的是纯函数 `panvk_instance_attrib_get`（`panvk_cmd_gs_params.h`），单测 `panvk_cmd_gs_params` 的 `test_instance_attrib` 按两条路各算一遍元素号与规范比；`panvk_nir_lower_poly` 的 `test_sw_vs_instance_attribs` 用 `vkgeom` 的 `inst_vs.vert` 核对操作数的替换。

### 输出与后处理

软件变体分两步降，中间隔着 `pan_postprocess_nir`：

1. 后处理之前，输出改写进顶点输出缓冲（`store_output` 变成 `store_global`，`panvk_nir_lower_vs_sw_outputs`）。
2. 后处理之后，`load_input` 降成 `load_attribute_pan`，再换顶点号与实例号、换行号、挡越界线程。

第 1 步必须在后处理之前。后处理对 VERTEX 阶段做三件只该在硬件 VS 上做的事：视口变换、点大小夹取、noperspective 乘 w。改写之后程序里没有 `store_output`，三件事都不发生，缓冲里的 `gl_Position` 保持裁剪坐标；它们留给 rast 段做一次。次序反过来时，缓冲里是窗口坐标，几何段读到像素坐标，rast 又变换一次，图元落到画布外；带几何着色器的流输出也写进像素坐标。gallium 的 `panfrost_gs_vs_sw_nir` 同样先改输出、再后处理。驱动与离线单测都调 `panvk_nir_postprocess`，次序只写在这个函数里。

读索引缓冲的分支按 `poly_vertex_params::index_size_B` 判断，非索引绘制（该字段为 0）不会访问索引地址。参数填法上仍要求非索引绘制的 `index_buffer` 填只读汇点而不是 0：gallium 在开发板上遇到过读地址 0 的页错误。

没有流输出时 rast 不写 `store_global`。有流输出时 rast 写数据、pre-GS 推进偏移，两种情形分工相同：有应用几何着色器时，rast 段重新执行应用 GS 并写流输出；没有应用 GS 时，驱动编一个直通几何着色器，由它的 rast 段写。软件顶点着色器在两种情形下都不写流输出。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 通用降低新建文件写在 PanVK 里，照 gallium `pan_gs.c` 的语义 | 两个驱动共用同一份 `src/poly`，改一处要动 gallium | 把辅助函数抽到 `src/poly` 共用：要动 poly | `pan_gs.c` |
| 软件 VS 编成 VERTEX 阶段、`no_idvs` | bifrost 只在非 IDVS 下认原始顶点号；gallium 的同一做法已在开发板上运行通过 | 编成计算阶段：`load_raw_vertex_id_pan` 在 IDVS 下不可用 | `bifrost_compile.c` |
| 只读汇点取 `PAN_SHADER_OOB_ADDRESS`，`ro_to_rw_poly` 原样返回 | 硬件读得 0、写被丢弃，不需要另备页 | 照 Asahi 换成 scratch 页 | [参考: src/panfrost/compiler/pan_compiler.h:36] |
| 两个动态状态与三个地址留给 sysval | Vulkan 的 provoking vertex 模式与光栅化流号是动态状态，地址每绘制都变 | 编译期内联成常数：D3D 一侧可以，Vulkan 不行 | [参考: src/asahi/vulkan/hk_nir_lower_descriptors.c:424-467] |
| 软件 VS 的输出在 `pan_postprocess_nir` 之前改写进顶点输出缓冲 | 视口变换、点大小夹取与 noperspective 只该在硬件 VS（rast）上做一次 | 后处理之后再改写：缓冲里是窗口坐标，几何段与流输出都读错 | `pan_gs.c`、`panvk_vX_shader.c` |
| rast 的图元重启按形状开 | 带索引的两种形状用全 1 分隔条带 | 有几何着色器时一律关：全 1 被当成顶点号，越界读 | `pan_gs.c`、`panvk_cmd_gs_params.h` |
| 线宽按 rast 段的输出拓扑写 | 有几何着色器时画的是 rast 段的图元，线输出要写线宽 | 只按应用的输入拓扑判：输入三角形、输出线带时不写，v10 的线宽保持 0，整条线画不出来 | 开发板实测 |
| 间接绘制由命令流把起始顶点补进软件顶点着色器的推常量：带索引时是 vertexOffset，不带索引时是 firstVertex | 软件顶点着色器的顶点号 = 索引值（不带索引时是 x）+ 起始顶点，间接绘制时 CPU 按 0 打包推常量，setup 内核又不读命令的这一字 | 改 libpan 的 setup 内核读这个字：poly 参数缓冲里没有起始顶点的位置，要动 `src/panfrost/libpan` 与预编译产物 | 开发板实测 |
| 几何着色器与细分两段的阶段位算顶点/分块子队列 | 这几段都在这条子队列上执行，屏障要等这条子队列 | 不列入任何子队列：以它们为源阶段或目的阶段的屏障什么都不等，几何着色器写图像、随后拷贝读回的内容不对 | 开发板实测 |
| 16 位接口变量的读写在交给 poly 之前放宽到 32 位，rast 段写硬件 varying 时收窄回 16 位 | poly 只按 32 位处理阶段之间的内存读写；片元着色器单独编译，按 F16 读 16 位输入 | 改 `src/poly` 支持 16 位：poly 由 gallium 与 PanVK 共用 | `poly_nir_lower_gs.c` 的 `lower_vs_before_gs` 与 `lower_store_to_var`、开发板实测 |
| 软件变体另用一份驱动集，逐实例属性按顶点号取 | 按实例号取时第 2 个实例起取不到自己那一项；按顶点号取已在开发板上证明可行 | 沿用硬件顶点阶段那一份驱动集：开发板上实例数 2、4、8 都失败 | 开发板实测 |
| 结果被用到的原子只在主 GS 执行，返回值经转交区交给 rast | 原子每次调用只执行一遍，rast 的输出又与内存里的计数来自同一次原子；IDVS 整次重新执行时 rast 只多读几次 | 照上游把应用的写与原子留在 rast：每个输出顶点执行一遍，IDVS 整次重新执行时次数没有上限，曲面细分不变性一组的副作用计数超出；rast 里把结果换成 0：返回值经输出交出的着色器全部取得 0 | 上游 poly 先从未降低的几何着色器克隆出 rast 段，再由 `strip_side_effect_from_main` 在主 GS 里去掉写与结果未被用到的原子，rast 段保留全部写与原子 [参考: ext-src/mesa-main/src/poly/nir/poly_nir_lower_gs.c:634-665、:1357、:1374-1383]；开发板实测 |
| 结果取决于通道组成的子组运算按原子返回值的做法转交，两类共用序号与上限 | rast 段重算的子组结果与主 GS 不同；同一问题已有做法，不另起机制 | 照 Honeykrisp 不转交：rast 段里由子组得出的输出值可能与主 GS 不同 | [参考: ext-src/mesa-main/src/asahi/vulkan/hk_physical_device.c:845-846] |
| poly heap 每条 GPU 队列一块，建队列时分配；设备级堆删除，堆地址执行时从子队列上下文装载 | D3D12 在同一台内部逻辑设备上为每条命令队列建一条 GPU 队列，设备级堆在两条直接队列并发画线框或细分时，一条队列的清零与分块会覆盖另一条仍在读取的块（画错，索引越界时页错误）。堆地址执行期才定，命令缓冲录一次即可在任一条队列上执行；建队列时分配使地址在队列存在期间稳定。每条队列常驻 64 MiB（不画几何的队列也占一块），接受这个代价 | 设备级一块堆加"只给第一条直接队列启用多边形模式几何链"的特例：其余队列按填充画，报告了 `fillModeNonSolid` 却画不成线框是行为缺口。堆按命令缓冲各分一块：一张命令缓冲 64 MiB 的内存放大不可接受，同一命令缓冲在两条队列并发执行时仍共用一块。首次有命令缓冲用到时再分配：分配时机要挂在提交路径上扫命令缓冲，录制的丢弃原因也带不回执行队列 | Asahi 只有设备级一块，注释要求访问 heap 的命令流串行执行 [参考: ext-src/mesa-main/src/asahi/vulkan/hk_device.h:87-92]；图形队列族对 Vulkan 应用仍只报 1 条队列（照 Asahi），D3D12 的多条队列不经 queueCount [参考: ext-src/mesa-main/src/asahi/vulkan/hk_physical_device.c:1355-1360] |

## 术语

| 术语 | 含义 |
|---|---|
| poly | mesa 的 `src/poly`，从 Asahi 抽出的几何着色器与细分的计算模拟库 |
| hk | Asahi 的 Vulkan 驱动（Honeykrisp），代码在 `src/asahi/vulkan/` |
| 主 GS、count、pre-GS、rast | poly 把几何着色器拆成的四段 |
| 软件顶点着色器 | 顶点着色器的计算变体，把输出写进缓冲，给后面的几何阶段读 |
| heap | 几何各段在 GPU 上切缓冲用的一块显存 |
| setup 内核 | `panlib_gs_setup_indirect`，从绘制命令算两个参数缓冲与工作组数 |
| unroll 内核 | `panlib_gs_unroll_restart`，把带图元重启的索引展开成列表 |
| IDVS | Mali 的按索引顶点着色：位置段先执行，图元可见时再执行 varying 段 |
