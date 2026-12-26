# 细分模拟的设计

本文件写细分模拟的工作原理：外壳着色器与域着色器编成什么、细分信息存在哪里、细分器用的缓冲怎么分配。

- 文档号：`VK-GTS-TESS`。

## 概述

Mali GPU 没有细分硬件。本项目把细分拆成三段，分别在计算程序或硬件顶点着色器上运行：

| 段 | 由谁编译 | 运行在 | 做什么 |
|---|---|---|---|
| 外壳着色器（TCS） | 驱动，从应用的 SPIR-V | 计算程序 | 每个输出控制点一次调用、一个工作组处理一个补丁；写控制点、补丁常量与细分级别 |
| 细分器 | libpan 预编译内核，包装 `src/poly` | 计算程序 | 按细分级别计算每个补丁的域点与索引 |
| 域着色器（TES） | 驱动，从应用的 SPIR-V | 硬件顶点着色器或计算程序 | 对每个域点算位置与 varying |

三段共用 `src/poly` 的数据结构与一块 poly heap。外壳与域着色器之间、域着色器与细分器之间不直接传递数据：三段都读 `poly_tess_params` 里的地址，写各自该写的缓冲。本文件写驱动侧的编译：两个阶段编成什么、细分信息怎么存、堆怎么分配。派发链的次序与绑定见 [README.md](README.md) 的"直接绘制的细分链""间接与带计数的间接绘制"两节与 [reference.md](reference.md)。

## 依赖

- 依赖 Vulkan 命令执行（`VK-CMD`）：三段都录在顶点/分块子队列的命令流上，要它提供命令流、屏障与子队列提交。
- 与[几何着色器模拟](../geometry/design.md)共用两样东西：软件顶点着色器（外壳的输入是它写的控制点），以及设备上的 poly heap。细分接几何着色器时，域着色器的软件变体把输出写进同一份顶点输出缓冲，几何链从那里继续。
- 细分器内核、前缀和与间接绘制 setup 内核在 `src/panfrost/libpan/tessellation.cl`，预编译产物在 `mesa/pregen/`。

## VK-GTS-TESS-INFO 细分信息与输出布局

外壳与域着色器各存一份静态信息，编译着色器时填，绘制时用来填 `poly_tess_params`。定义在 `panvk_tess.h` [参考: src/panfrost/vulkan/panvk_tess.h:24-36]。

| 字段 | 取值来源 | 用途 |
|---|---|---|
| `mode` | 外壳或域着色器的执行模式：三角形、四边形、等值线 | 细分器选三个域函数之一；编译期决定 `gl_TessCoord` 的 z |
| `spacing` | 外壳或域着色器的执行模式：等距、分数偶数、分数奇数 | 细分器的间隔方式 |
| `points` | 外壳或域着色器是否声明 `point_mode` | 画点还是画图元；硬件变体写 `gl_PointSize` |
| `ccw` | 外壳或域着色器的绕向 | 与域原点异或后填 `poly_tess_params::ccw`：细分接几何链按它换三角形的索引，光栅路径按它翻正面判法 |
| `output_patch_size` | 外壳着色器的 `layout(vertices = N) out` | 输出补丁顶点数，也是外壳的工作组宽度 |
| `per_vertex_outputs` | `poly_tcs_per_vertex_outputs()`，逐顶点输出的位图 | 外壳输出缓冲每行的分量数 |
| `output_stride` | `poly_tcs_output_stride()`，每个补丁的字节数 | 外壳输出缓冲的步长 |
| `nr_patch_outputs` | `patch_outputs_written` 的最高位 | 补丁常量占的槽数 |

要点：

- 域、间隔、绕向与点模式可以写在外壳与域着色器中的任一个里（Vulkan 允许两个阶段中的任一个声明这几项，HLSL 的写法是全写在外壳着色器上），管线内两份取并集。外壳与域着色器各存一份静态信息，没声明的那个阶段这一份是零值（未指定）。合并用 `panvk_tess_info_merge`：逐字段取有值的那一份，零值表示未指定。点模式与绕向是布尔值、没有"未指定"的取值，两份取或；Vulkan 要求两边声明时一致，因此不会出现相反的取值 [参考: src/panfrost/vulkan/panvk_tess.h:52-75]。
- 编译期也要合并值：`poly_nir_lower_tes` 读的是域着色器自己的 NIR，这几项是"未指定"时 `gl_TessCoord` 的 z 按非三角形算成 0、点模式不补 `gl_PointSize`。管线编译时在编译域着色器之前把外壳着色器的一份并进域着色器的 NIR（`panvk_tess_merge_nir_info`，`compile_shaders` 里调一次），两个阶段、编译期与绘制期因此用同一份值 [参考: src/panfrost/vulkan/panvk_tess.h:77-105；src/panfrost/vulkan/panvk_vX_shader.c 的 `compile_shaders`]。
- 合并值用到的地方：
  - 编译期：`poly_nir_lower_tes` 里的 `nir_lower_tess_coord_z`（三角形域 z = 1 − x − y，其余域 z = 0）与点模式的点大小补写。合并只写进域着色器的那一份：`panvk_tess_merge_nir_info` 改的是域着色器的 NIR，`panvk_tess_info_fill` 随后取这一份存下来，随管道缓存序列化。外壳着色器的一份保留自己声明的取值（未声明时为零值），没有改写。
  - 绘制期：先按 `panvk_tess_info_merge` 把外壳与域着色器两份存下来的信息再合并一次，得合并值；用它填 `poly_tess_params` 的 `partitioning`、`points_mode`、`isolines` 与 `ccw`（`panvk_tess_fill_direct_params`），选细分器内核（`cmd_tess_launch_chain`），定细分输出的图元（`cmd_tess_output_prim`），以及光栅路径的正面判法（`prepare_dcd`，见"域原点与绕向"一节）。
- 取值的时机是在描述符降低之后、poly 降低之前。`panvk_lower_nir` 末尾的 `nir_shader_gather_info` 才得出 `outputs_written` 与 `patch_outputs_written` 的取值；poly 的降低会把逐顶点输出改成全局写，域着色器的一份还会被清掉。两者之间是唯一能取全的位置 [参考: src/panfrost/vulkan/panvk_vX_shader.c:1700-1707、:1766-1770]。
- 补丁控制点数（`patchControlPoints`，即输入补丁大小）是动态状态，不在着色器里。外壳着色器的 `gl_PatchVerticesIn` 降成读 `poly_tess_params::input_patch_size`，域着色器的 `gl_PatchVerticesIn` 读 `output_patch_size` [参考: src/panfrost/vulkan/panvk_cmd_tess_params.h:243-247]。
- 细分级别也是运行时的值：应用写 `gl_TessLevelOuter`/`gl_TessLevelInner`（或由外壳着色器算），外壳把它们写进每个补丁那一段的开头（细分级别 4+2 个字），细分器在那里读。编译期只保证这几条写原样落到缓冲里，取整与钳到 64 由细分器做。
- 这些字段随着色器序列化，逐字段写字节，不整块拷贝结构体：结构体的补齐字节随编译器变，整块拷贝会让管道缓存里不同编译器产生的二进制读错。反序列化后绘制时能用同一套函数填 `poly_tess_params` [参考: src/panfrost/vulkan/panvk_tess.h:131-163]。

## VK-GTS-TESS-COMPILE 两个阶段的编译

### 外壳着色器

编成一个计算程序，次序与几何着色器的各段相同：描述符与推常量降低一次，I/O 降到 intrinsic，`poly_nir_lower_tcs` 把逐顶点输出、补丁常量与细分级别改成对 `poly_tess_params` 的全局写，`panvk_nir_lower_poly_to_compute` 把阶段改成计算并设工作组大小，最后降掉剩下的 `*_poly` 内部指令 [参考: src/panfrost/vulkan/panvk_vX_shader.c:1689-1721]。

- 输入：软件顶点着色器写进顶点输出缓冲的控制点。地址按 varying 位置拼（`poly_load_per_vertex_input`），输入个数由 `poly_vertex_params` 的 `outputs` 位图给。
- 输出：`poly_tess_params::tcs_buffer` 里的每个补丁一段，布局是细分级别 4+2 个字、补丁常量、逐顶点输出（`src/poly/geometry.h` 的 `poly_tcs_out_offs_el`）。每段的字节数就是上表的 `output_stride`，绘制时填进 `poly_tess_params::tcs_stride_el`（按 4 字节字算）。
- 工作组大小取输出补丁顶点数：poly 用工作组内的线程号当调用号（`load_invocation_id`），每个工作组处理一个补丁。宽度不等于输出补丁顶点数时调用号错位。派发网格按补丁数与实例数计算工作组数，实例数超过 65535 时折成 y、z 两维，见[派发网格的实例数上限](#VK-GTS-TESS-GRID%20派发网格的实例数上限)。
- 调用之间的屏障：`barrier()` 降成工作组范围的屏障，后端编成 `BARRIER` 指令。同一补丁的全部调用都执行到这里才继续，之后的读能看到其它调用在它之前写的逐顶点输出与补丁输出。`poly_nir_lower_tcs` 保留这条屏障，把执行范围与内存范围都设为工作组、内存模式设为按地址访问的全局内存：外壳输出缓冲按地址读写，后端合并相邻读写的那一趟（`nir_opt_load_store_vectorize`）按这个模式在屏障处断开。输出补丁只有 1 个控制点时没有别的调用，屏障去掉。
- 屏障不能按“一个补丁装得进一个子组”去掉：Mali 的子组最多 16 个线程（`src/panfrost/compiler/pan_compiler.h` 的 `pan_subgroup_size`），输出补丁最多 32 个控制点。去掉之后，一个调用读到的是不是其它调用已经写过的值只取决于硬件的调度次序，同一个程序大多数时候画对、偶尔画错，见[排障](troubleshooting.md#同一进程连续运行很多用例之后偶发画错或进程退出)。派发外壳着色器时不许硬件合并工作组（`COMPUTE_SIZE_WORKGROUP` 的 `allow_merging_workgroups` 为假）。
- 为什么编成计算：外壳着色器要读写其它调用的输出，硬件顶点着色器没有这个能力。

### 域着色器：硬件变体

`poly_nir_lower_tes(nir, true)` 把 NIR 改成硬件顶点着色器：阶段改成 VERTEX，`info.vs.tes_poly` 置上 [参考: src/panfrost/vulkan/panvk_vX_shader.c:1827]。它读 `poly_tess_params`：

- `gl_TessCoord` 读 `patch_coord_buffer`（细分器写的域点，8 字节一个）；
- 控制点与补丁常量读外壳输出缓冲（`poly_tes_in_address`）；
- `gl_PrimitiveID` 读 `patch_coord_buffer` 对应的补丁号；
- 剩下的就是普通顶点输出，由 IDVS 按细分器给的 u32 索引画。

点模式下 poly 会补一条 `gl_PointSize = 1.0` 的输出写（点模式取外壳与域着色器合并后的值，只在外壳着色器里声明时也算）。这条写由 poly 在 I/O 降低之后插入，没有驱动位置（`base` 为 0），会与 `gl_Position` 的槽重合：`pan_nir_lower_store_component` 按 `base + offset` 合并同一个槽的写，点大小随后被转成 16 位，与位置的 32 位混在一个向量里要触发位宽断言。驱动在编译前（`src/panfrost/compiler/pan_nir_poly.h` 的 `pan_nir_move_point_size_after_outputs`，与 D3D11 驱动共用）把这条写的驱动位置挪到其它输出占用的驱动位置之后（每条写占 `[base, base + num_slots)`，取其中最大的末端），并补上 `num_slots` 与 32 位浮点的分量类型；一个其它输出都没有时取 0，点大小就是唯一的输出，varying 表的 0 号下标不留空项。

细分之后、没有几何段时，片元段读到的 `gl_PrimitiveID` 是补丁号：tiler 按 `primitive_index_override`（`csf/panvk_vX_cmd_draw.c`，取值为"顶点着色器槽里的那份着色器写 `VARYING_SLOT_PRIMITIVE_ID` 且片元段读图元号"）把硬件变体写的图元号装进片元段读到的那一位。硬件变体因此在片元段读图元号时多写一条输出：`compile_shaders` 倒序编译、片元段先编，编完取片元段变体的 `info.fs.reads_primitive_id`（绘制时装 tiler 两位用的是同一个值），交给域段的编译；域段在 I/O 降低之后调 `pan_nir_add_primitive_id_output`（`pan_nir_poly.h`，与 D3D11 驱动共用）：下一阶段不含几何段时在两个变体分开之前调，两个变体都带这条输出；下一阶段同时含几何段与片元段时在变体循环里只对硬件变体的克隆调，排在 `poly_nir_lower_tes` 之前。这条写在入口末尾写 `load_primitive_id`（单分量、uint32），随后的 `poly_nir_lower_tes` 把它落成补丁号。同一批编译里没有片元段时（着色器对象、图形管线库的前光栅化段、静态打开光栅化丢弃的管线）不知道片元段读不读，按读处理。只有在域段可能直接接片元段时才写：下一阶段含片元段，或着色器对象的 `nextStage` 为 0。下一阶段只有几何段时不写：片元段读的是几何段转交的图元号，由 poly 给软件变体写的那一条负责。着色器对象的 `nextStage` 可以同时含几何段与片元段，绘制时不绑几何段就用硬件变体直接接片元段；这时补丁号只补进硬件变体，软件变体仍由 poly 写给几何段，不重复补。poly 给软件变体写补丁号看 `info.next_stage`，它由 `compile_shader_variants` 的域段一支按 `next_stage_mask` 是否含几何段置上。

这条写的驱动位置取 `pan_nir_next_output_base`：排在已有输出写占用的驱动位置之后。后端的 `pan_nir_lower_store_component` 按 `base + 偏移` 把同槽的写并成一条四分量写；补丁号的写与 `gl_Position` 同槽时，两条并成一条以 `PRIMITIVE_ID` 为语义的四分量写，bifrost 对这一槽的输出写要求单分量、32 位（`bifrost_compile.c` 的 `bi_emit_store_vary`），断言中止进程。判断片元段读不读图元号不能读编译之前的 NIR：`spirv_to_nir` 与 Vulkan 运行时都不收集 `info.inputs_read` 与 `info.system_values_read`，`panvk_lower_nir` 末尾才收集，编译之前读到的总是 0。

点大小在硬件变体里始终按 32 位浮点交给后端：后端（bifrost 的 `nir_lower_point_size`）先用 32 位常量把点大小夹到不小于 1，再转成 f16 写进硬件 varying。应用自己写 `gl_PointSize` 时，软件变体把它按 32 位浮点写进顶点输出缓冲，硬件变体的 varying 表却把它记成 `R16F`（后端收窄的那一份），细分链之后的内部几何着色器（直通与多边形模式）按这张表算 16 位槽掩码，于是把点大小按 16 位搬、rast 段按 16 位写；后端随后用 32 位常量夹取，触发同一个位宽断言，进程中止。两种内部几何着色器的键里因此去掉点大小这一位（`panvk_poly_buffer_io16_slots`），其余 16 位 varying 仍按 16 位搬。顶点着色器写点大小的三条路（没有几何着色器的邻接拓扑、写内存的顶点着色器、没有几何着色器的流输出）用同一个函数，见[几何着色器模拟的设计](../geometry/design.md#内部几何着色器的-16-位槽)。应用不写 `gl_PointSize` 时（poly 只在硬件变体里补那条写），软件变体一个点大小输出都没有，键里不含这一位，本条不起作用 [参考: src/panfrost/vulkan/panvk_tess.h:197-241；src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2797、:2834、:2985、:3065]。

多视图渲染通道里不做多视图降低：`multiviewTessellationShader` 不报，带细分的多视图渲染通道不在支持范围内。

### 域原点与绕向：原点只改绕向的解释，不改域坐标

应用把域原点设成 `LOWER_LEFT`（`VkPipelineTessellationDomainOriginStateCreateInfo`）时，规范只改 `VertexOrderCw` 与 `VertexOrderCcw` 的解释："This enum affects how the VertexOrderCw and VertexOrderCcw tessellation execution modes are interpreted, since the winding is defined relative to the orientation of the domain" [参考: ext-src/vulkan-docs/chapters/tessellation.adoc:644-646]。两种原点下 `gl_TessCoord` 的取值与细分级别到边的分配都相同：规范的两张域参数化图只把 v 轴的画法翻过来，角上的坐标值与边上的 OL0～OL3 标注不变 [参考: ext-src/vulkan-docs/chapters/tessellation.adoc:130-145]。三角形域因此不需要另行镜像重心坐标，`src/poly/nir/poly_nir_lower_tess.c` 的 `load_tess_coord_xy` 原样返回细分器写的域点。

绕向按 (u,v) 空间的带符号面积 a 判：域原点 `UPPER_LEFT` 时 a 为负是逆时针、为正是顺时针，`LOWER_LEFT` 时相反 [参考: ext-src/vulkan-docs/chapters/tessellation.adoc:251-264]。细分器生成的三角形在域空间里朝向固定（a 为正），需要的次序是"声明的绕向"与"域原点"的异或：两者相同时用细分器的原次序，不同时把三角形的第 2、3 个顶点交换。这个纯函数是 `panvk_tess_winding_swap`，也就是 `poly_tess_params::ccw`；点模式与等值线域没有三角形，取假 [参考: src/panfrost/vulkan/panvk_tess.h:260-279；src/panfrost/vulkan/panvk_cmd_tess_params.h:250-262]。

两条路用同一个值，只翻一次：

- 细分接几何链：`poly_load_tes_index` 按 `ccw` 换索引缓冲里每个三角形的第 2、3 个索引，几何段按换过的次序取域着色器写出的顶点 [参考: src/poly/cl/tessellation.cl:37-53]。
- 光栅路径：索引缓冲由细分器写在 poly heap 上，驱动改不了它，因此在 DCD 的 `front_face_ccw` 上翻一次（`csf/panvk_vX_cmd_draw.c` 的 `prepare_dcd`）[参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:2572-2596、:2729-2733]。硬件按屏幕朝向判面，翻正面判法与交换两个顶点等价：背面剔除与 `gl_FrontFacing` 都对。绑了几何阶段（应用的或内部的）时索引次序已经由上一支换过，这一支不再翻。

参考实现同样只翻绕向、不改坐标：Asahi 把 `front_face_ccw` 与 `info.ccw ^ (域原点为 LOWER_LEFT)` 异或，`poly_tess_params::ccw` 也按这个值填；RADV 只改 `VGT_TF_PARAM` 的 TOPOLOGY；Intel 只改 `3DSTATE_TE` 的 OutputTopology；lavapipe 只翻 `info.tess.ccw` [参考: src/asahi/vulkan/hk_cmd_draw.c:2477-2488、:1275-1279；src/amd/vulkan/radv_cmd_buffer.c:6176-6182；src/intel/vulkan_hasvk/genX_pipeline.c:1414-1425；src/gallium/frontends/lavapipe/lvp_pipeline.c:851-858]。

`poly_tess_params` 末尾的 `flip_v` 因此是保留字：细分器内核与降低后的域着色器都不读它，Vulkan 路径写 0。留着它只为不改结构体的字节布局（预编译的细分器内核与 gallium 的 D3D 路径按这份布局编）。

板上 `vkgeom` 的绕向用例在 T14 之前两个域原点都剔除，见[排障](troubleshooting.md#域原点两个方向都剔除)。

细分与多边形模式（`VK_POLYGON_MODE_LINE`/`POINT`）同用走细分接几何链：多边形模式几何着色器的输入是细分器生成的三角形，逐顶点输入是域着色器软件变体写出的输出，屏幕朝向在几何段里现算。等值线域与点模式细分的输出是线与点，多边形模式对它们不起作用。选路是纯函数 `panvk_polygon_mode_route` [参考: src/panfrost/vulkan/panvk_polygon_mode_gs.h:110-171]；域着色器因此与顶点着色器一样，在应用打开 `fillModeNonSolid` 时也要编一份软件变体（多边形模式是绘制时的动态状态，管线编译时不知道）。

直接与间接绘制都采用这条接法。间接与带计数的间接绘制在细分派发链执行完第 5 段之后不画：细分前缀和写的输出绘制参数（五个字）当作几何链的输入绘制命令，几何链的 setup 内核按间接路径从它取数量，索引缓冲取 heap 里的 u32 索引，第一段是域着色器的软件变体；带计数的间接绘制在循环里逐笔发这两条链（`csf/panvk_vX_cmd_draw.c` 的 `emit_tess_indirect_draw`，几何链入口是 `cmd_tess_gs_launch_chain_indirect`）。选路因此不区分直接与间接：`panvk_polygon_mode_route` 没有绘制来源参数，细分输出三角形、填充模式是线框或点的间接绘制同样绑多边形模式几何着色器（做法照 Asahi 的 `hk_draw`：细分链的输出是一笔间接带索引绘制，几何链的 setup 从它取数量）。

### 域着色器：软件变体

下一阶段有几何着色器、域着色器自己带流输出信息、应用打开 `fillModeNonSolid`（细分接多边形模式的几何链，见上一节），或域着色器写内存时编 [参考: src/panfrost/vulkan/panvk_tess.h:180-192；src/panfrost/vulkan/panvk_vX_shader.c:1804-1818]。做法与软件顶点着色器相同：

1. `poly_nir_lower_tes(nir, false)` 留在域阶段，把域坐标、控制点与补丁号改成读 `poly_tess_params`；
2. `poly_nir_lower_vs_before_gs` 把输出写改成写 `poly_vertex_params::output_buffer`。域阶段的每实例顶点数取 0，行号就是派发位置（全局调用号 x，即线程 x）；细分器写的 u32 索引缓冲只用于取控制点输入，不参与行号；
3. 阶段改成 VERTEX，按非 IDVS 编，由 `RUN_COMPUTE` 派发，工作组 1×1×1。

写进缓冲的是裁剪坐标：输出改写排在 `pan_postprocess_nir` 之前，视口变换、点大小夹取与 noperspective 乘 w 留给之后接的几何链或 rast 段。流输出信息从这一份清掉：有几何着色器或流输出时由内部直通几何着色器写 [参考: src/panfrost/vulkan/panvk_vX_shader.c:1822-1836]。

没有应用的几何着色器、域着色器带流输出或写内存而绑内部直通几何着色器时，键里的裁剪与剔除距离个数取域着色器声明的个数，流输出信息与步长也取编译时存下的那一份：与顶点着色器同一处从 NIR 收集，随管道缓存序列化。少存流输出信息时，绑定选路把域着色器当成没有流输出，直通几何着色器绑不上，流输出缓冲与查询什么都不写（板上 `tess-xfb` 的现象，见[排障](troubleshooting.md#细分加流输出什么都不捕获)）[参考: src/panfrost/vulkan/panvk_vX_shader.c:1746-1774、:2392-2428；src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2910-2931]。

### 顶点着色器的软件变体

顶点着色器在下一阶段是外壳着色器或几何着色器、自己带流输出信息、应用打开 `fillModeNonSolid`，或顶点着色器写内存时编软件变体（判据是 `panvk_vs_sw_variant_needed`）[参考: src/panfrost/vulkan/panvk_tess.h:165-176]。外壳着色器的输入就是软件顶点着色器写的控制点；不编它，外壳着色器读到的是上一份缓冲里的旧值。

判据都是编译期的标志：管线编译时不知道应用会不会在绘制时把多边形模式设成线框或点，也不知道间接绘制的数量，因此按能力位与下一阶段编。不满足条件的绘制不多编任何东西。

### 裁剪与剔除距离

裁剪与剔除距离在 SPIR-V 里是 `gl_PerVertex` 块里的紧凑标量数组（`float gl_ClipDistance[N]`、`float gl_CullDistance[N]`）。外壳着色器的输入与输出、域着色器的输入还多一层逐调用或逐顶点的数组（`gl_out[gl_InvocationID].gl_ClipDistance[i]`、`gl_in[i].gl_ClipDistance[j]`）。驱动在编译这两个阶段时、`panvk_lower_nir` 之前调 `panvk_nir_lower_clip_cull_distance_to_vec4s`，与顶点、几何阶段同一处：把紧凑数组换成 CLIP_DIST0/1（裁剪）与 CULL_DIST0/1（剔除）两组 vec4 槽，逐调用数组保留 [参考: src/panfrost/vulkan/panvk_vX_shader.c:1711、:1824；src/panfrost/vulkan/panvk_clip_cull.c:148]。

不降时进程中止。poly 把外壳着色器改成计算程序、把域着色器改成顶点（硬件变体）或计算（软件变体）之后，`nir_is_arrayed_io` 只认外壳、域、几何（以及 mesh）几个阶段，不再把这两层数组当成逐调用数组；`nir_validate` 的 compact 检查要求数组元素是标量，二维数组的元素是数组，`glsl_type_is_scalar(type)` 因此失败 [参考: src/compiler/nir/nir_lower_io.c:67-102；src/compiler/nir/nir_validate.c:1649]。断言在阶段改完之后第一趟带校验的 NIR 降低里触发，两个阶段相同：`panvk_compile_nir` 开头的 `panvk_nir_postprocess` → `pan_postprocess_nir` → `bifrost_postprocess_nir`，其中第一处 `NIR_PASS` 是 `nir_opt_sink` [参考: src/panfrost/vulkan/panvk_vX_shader.c:1001；src/panfrost/compiler/pan_compiler.c:66-72；src/panfrost/compiler/bifrost/bifrost_compile.c:6540、:6549]。

两组槽的布局与顶点、几何阶段相同：

| 阶段 | 输出 | 输入 |
|---|---|---|
| 外壳着色器 | 逐顶点输出：CLIP_DIST0/1 与 CULL_DIST0/1 各占一个槽，按 `poly_tcs_per_vertex_outputs` 的位图排进外壳输出缓冲 | 从软件顶点着色器的顶点输出缓冲按 location 取 |
| 域着色器 | 硬件变体写硬件 varying，软件变体写顶点输出缓冲 | 从外壳输出缓冲按 location 取 |

逐顶点输出的位图因此带上距离的槽：外壳输出缓冲的每补丁字节数（`output_stride`）与域着色器取控制点的地址都按它算。外壳着色器的输入是软件顶点着色器写的控制点，顶点阶段已经按同一套槽降低过，两边按 location 对上。

片元着色器判距离用的个数（`fs_clip_cull.clip_count`、`cull_count`）取最后一个几何前端阶段声明的个数，按几何、域、顶点着色器的次序取第一个绑定了的（`panvk_clip_cull.h` 的 `panvk_clip_cull_count_stage`，绘制准备 `panvk_vX_cmd_draw.c` 的 `get_clip_cull_count_shader`）。有细分、没有几何着色器时取域着色器的：硬件顶点阶段运行的是域着色器的硬件变体，顶点着色器写不写距离、声明几个都不影响。域着色器的两个个数在编译时从 NIR 存进 `panvk_shader`，随管道缓存序列化（`panvk_vX_shader.c` 的 `panvk_shader_serialize` 与 `panvk_deserialize_shader`）；几何着色器的两个个数同样序列化，读回的几何着色器才能给片元着色器填个数。

剔除距离另有一份插值量。域着色器是细分管线里最后一个写 varying 的阶段，由它调 `panvk_nir_lower_vs_cull_distances`，把"距离 ≥ 0 ? 1 : 0"写进 PANVK_CULL_INSIDE_SLOT0/1；片元着色器按这两个槽判剔除（判法与顶点、几何阶段相同，见[裁剪与剔除距离](../../raster/clip-cull/design.md)）。外壳着色器不写这一份：它的剔除距离只经外壳输出缓冲传给域着色器，插值量没有读者。域着色器不写 `gl_CullDistance` 时规范说该值未定义，这两个槽里是 varying 缓冲的旧值。

硬件变体与软件变体共用同一份距离降低：两个变体在 poly 降低之前从同一份 NIR 克隆，距离的 vec4 槽、剔除插值量与逐顶点输出的位置都相同。

## VK-GTS-TESS-GRID 派发网格的实例数上限

细分链与几何链的各计算段都把实例数放在派发网格的 y 维。Vulkan 报的 `maxComputeWorkGroupCount` 每维都是 65535（`panvk_vX_physical_device.c` 的报值），实例数超过 65535 时网格越界：超过 65535 的那一部分实例不运行，外壳着色器因此没有为其余补丁写细分级别，细分器读到未初始化的级别，循环取到异常值，整卡超时（见[排障](troubleshooting.md#整卡超时（TDR%20复位）)）。

外壳着色器与几何链的计数段、主段把网格折成 y、z 两维。顶点着色器的软件变体不折：它按 VERTEX 阶段编，读不到工作组号，实例数超过 65535 时按实例分成几次派发，每次的实例基数写在各自的推常量里，见[几何着色器模拟的设计](../geometry/design.md)“VK-GTS-GEOM-SWVS 软件顶点着色器”一节的“实例数超过 65535”。

各段的逻辑网格与实际派发：

| 段 | 逻辑网格 | 实际派发 |
|---|---|---|
| 软件顶点着色器 | （顶点数，实例数，1） | 分 ⌈实例数 ÷ 65535⌉ 次，第 i 次（从 0 起）是（顶点数，min(65535, 实例数 − 65535 × i)，1） |
| 外壳着色器 | （每实例补丁数，实例数，1） | （每实例补丁数，min(实例数, 65535)，⌈实例数 ÷ 65535⌉） |
| 几何链计数段、主段 | （⌈每实例图元数 ÷ 64⌉，实例数，1） | （⌈每实例图元数 ÷ 64⌉，min(实例数, 65535)，⌈实例数 ÷ 65535⌉） |
| 细分器 COUNT、WITH_COUNTS | （⌈补丁数 ÷ 64⌉，1，1） | 不变 |
| 细分前缀和、pre-GS | （1，1，1） | 不变 |

折法是纯函数 `poly_wg_fold_y`（`src/poly/geometry.h`），着色器一侧按 `poly_wg_unfold_y` 还原。还原式是：

```
实例号 = 工作组号的 y + 工作组号的 z × 65535      （网格折过时）
实例号 = 工作组号的 y                            （网格没有折时）
补丁号 = 实例号 × 每实例补丁数 + 工作组号的 x
```

折网格的各段里，哪一式生效由逻辑实例数在运行时决定（实例数绘制时才定，程序按管线编一次），“折过”的判断量各段不同：

| 段 | 判断量 | 位置 |
|---|---|---|
| 外壳着色器 | `nr_patches > 65535 × patches_per_instance`（64 位比较） | `poly_nir_lower_tess` 的 `tcs_wg_folded`（`poly_nir_guard_tcs_patches` 用它算补丁号） |
| 几何链计数段、主段 | `poly_geometry_params::grid[1] > 65535` | `poly_nir_lower_gs` 的 `load_instance_id` 与 `guard_gs_instances` |

两式都编进程序、按判断量选择：网格没有折时选中的是只有工作组号的 y 的那一式，z 项被选择丢弃、不参与结果，结果与折法引入之前相同（多一条恒成立的比较与一次乘加）。

y 维放实例号的低位、z 维放高位，两段拼回来是唯一的，因此还原出的实例号覆盖 0～实例数−1、不重复。折出来的网格覆盖 min(实例数, 65535) × ⌈实例数 ÷ 65535⌉ 个实例，比实例数多出至多 65534 个，全部落在最后一层：着色器按实例号不小于实例数整段返回（外壳着色器按补丁号不小于补丁数），多出来的工作组不写任何缓冲。

- 外壳着色器的还原与挡法在 `poly_nir_lower_tess` 的 `tcs_instance_id` 与 `poly_nir_guard_tcs_patches`，几何链计数段与主段在 `poly_nir_lower_gs` 的 `load_instance_id` 与 `guard_gs_instances`。
- 每实例的补丁数、顶点数或图元数（x 维）不折：它由应用的数量决定，与实例数无关。它超过 65535 时同样越界，本表没有处理。
- 间接绘制时三段的工作组数由 setup 内核（`panlib_tess_setup_indirect`、`panlib_gs_setup_indirect`）在 GPU 上写，仍是（x，实例数，1），不折，软件顶点着色器也只派发一次。实例数超过 65535 时这一路的 y 维越界、多出来的实例不运行：改它要动预编译内核并重出 `mesa/pregen/`。
- 细分器的网格是（补丁数 ÷ 64，1，1），补丁数超过 4,194,240 时 x 维越界；折它要改 `tessellation.cl` 的三个域内核，同样要重出 `mesa/pregen/`。域着色器软件变体的网格取细分器写出的输出绘制参数：x 是索引数，y 与 z 恒为 1（`out_draws` 的描述字 `desc[1] = 1`），没有实例维，也就不存在越界与折。

## 空绘制

直接绘制的顶点数不足一个补丁（每实例补丁数 = 顶点数 ÷ 补丁控制点数，结果为 0），或实例数为 0 时，这次绘制没有补丁可画。这是合法的绘制，不是失败。

- 参数缓冲仍然填写（`panvk_tess_fill_direct_params` 返回成功，每实例补丁数与补丁总数都是 0）。
- 派发链与 rast 都不发：`cmd_tess_launch_chain` 在最前面返回，等待、heap 清零、软件顶点着色器、外壳着色器与细分器都不发。返回时命令缓冲的状态与一次普通绘制在发 rast 之前相同。
- 不写丢弃日志。判定是 `panvk_tess_direct_draw_is_empty`（`panvk_cmd_tess_params.h`），派发链与绘制入口用同一个函数。绘制入口只在派发链返回失败且不是空绘制时写 `draw on command buffer … dropped: the tessellation dispatch chain could not be set up`。
- 几何着色器的直接绘制同样处理：输入图元数为 0（例如三角形的顶点数不足 3）或实例数为 0 时不写丢弃日志（`panvk_cmd_gs_params.h` 的 `panvk_gs_direct_draw_is_empty`）。数量在 GPU 上的绘制（间接绘制、图元重启）CPU 判不出，按有图元处理。细分接几何着色器的直接绘制按补丁数判。
- 派发链里真正的失败各写一行原因：heap 无法创建（`tess_heap_skip`）；软件顶点着色器的资源表或推常量准备不出来（`tess_prepare_skip`，写哪一块与返回码）；软件顶点着色器分次派发时推常量准备不出来（`sw_vs_chunk_skip`）。

一致性测试 `dEQP-VK.tessellation.misc_draw.triangles_no_patches` 与 `quads_no_patches` 就是这种绘制：2 个顶点、1 个实例，补丁控制点数是 3 与 4 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/tessellation/vktTessellationMiscDrawTests.cpp:1350、:1411-1414]。

## 域着色器不写位置的绘制

域着色器什么都不写（例如空的 `main`）时，后端在 IDVS 的位置段为空时连 varying 段也不编，硬件变体是空二进制，SPD 不分配。这样的绘制没有图元可画，但不能整次跳过：

- 顶点着色器的软件变体与外壳着色器在细分派发链里按计算作业执行，它们写的存储缓冲、原子与图像是应用可见的结果。规范写明外壳着色器对补丁里的每个输出顶点至少调用一次，不以后面的阶段有没有输出为条件："A tessellation control shader is invoked at least once for each _output_ vertex in a patch." [参考: ext-src\vulkan-docs\chapters\shaders.adoc:2820-2821]。
- 绘制入口的跳过判据 `panvk_draw_skip_without_vs`（`panvk_cmd_gs_params.h`）在绑了域着色器时一律返回"不跳过"。外壳着色器写不写内存没有随着色器序列化，管道缓存读回的外壳着色器判不出这一位，判据因此不区分外壳着色器写不写内存。
- 直接绘制（`panvk_cmd_draw_bound`）与间接绘制（`emit_tess_indirect_draw`）照发派发链；硬件变体不写位置时不发 rast，改发一次全屏屏障绘制，让帧缓冲保持清屏色，理由与几何着色器、顶点着色器不写位置时相同（`panvk_vX_cmd_draw.c` 的 `pre_raster_writes_position`）。
- 域着色器自己写内存时按副作用绑内部直通几何着色器，走几何链，不经过这里。

一致性测试 `dEQP-VK.pipeline.no_queues.pipeline_cache.tessctrl` 是这种绘制：外壳着色器 `layout (vertices = 32) out`，每个调用在纹理按边框色取到白色时向存储缓冲的 `gl_PatchVerticesIn * gl_PrimitiveID + gl_InvocationID` 写 1.0；域着色器是空的 `main`；补丁控制点数 32，`vkCmdDraw` 画 128 个顶点（4 个补丁），回读 128 个值都要是 1.0，否则写一行 `failed` 判失败 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/pipeline/vktPipelineNoQueuesTests.cpp:323-325、:361-362、:469-488、:1122-1126、:1656-1662、:1693-1705、:1762-1767]。用例先在没有队列的设备上建管线、写管道缓存，再在有队列的设备上从缓存建管线并绘制；没有队列的设备只用来编译，失败与队列和管道缓存无关。按空二进制跳过时外壳着色器一次都不执行，回读全是用例填的随机值，开发板实测日志一行 `draw on command buffer … skipped: the hardware variant of the tessellation evaluation shader has no binary (it writes no position) …; vertices 128, instances 1`。

## VK-GTS-TESS-MULTIPATCH 一次绘制多个补丁

一笔绘制里有多个补丁时，各补丁的细分级别相同就该生成相同的域点与图元。这条不变性由两段共同保证，两段的分工与查法如下。

**细分器一侧（每补丁的取数）**。每个补丁的域点、坐标分配表与索引基址都只由补丁号决定：

| 项 | 取法 | 位置 |
|---|---|---|
| 域点的 heap 偏移 | `poly_heap_alloc_points` 从 `heap->bottom` 原子分，写进 `coord_allocs[patch]` | `src/poly/cl/tessellator.h` |
| 索引在索引缓冲里的起点 | `poly_draw` 取前缀和后的 `counts[patch - 1]`，补丁 0 取 0 | 同上 |
| 索引里的补丁号 | `index = patch * POLY_TES_PATCH_ID_STRIDE + 补丁内号`（`POLY_TES_PATCH_ID_STRIDE` 是 8192） | 同上、`src/poly/geometry.h` |
| 域着色器取域点 | `patch = raw_id / 8192`、`vtx = raw_id % 8192`，地址 = `patch_coord_buffer + (coord_allocs[patch] + vtx) × 8` | `src/poly/cl/tessellation.cl` 的 `poly_load_tess_coord` |
| `gl_PrimitiveID` | `(raw_id / 8192) % patches_per_instance` | 同文件的 `poly_tes_patch_id` |

CPU 上按 GPU 上的次序（COUNT 全部补丁 → 前缀和 → WITH_COUNTS 全部补丁 → 按位置取索引再取域点）运行两个级别相同的补丁，两个补丁的域坐标逐个相同；每个补丁写出的索引数等于 `counts[patch]`，不越出自己的区间。单测 `panvk_tess_dump` 的 `test_two_patches` 用这份参照核对三角形域、等距间隔、级别 4 的两个补丁：索引 0～71 是 0 号补丁（域点从元素 72 起），72～143 是 1 号补丁（索引值 0x2000 起，域点从元素 92 起），两半读出的坐标逐个相同。

**几何链一侧（每补丁的副作用）**。细分接几何着色器时，域着色器的软件变体按细分器写出的索引数派发，一笔绘制里的所有补丁在同一个索引缓冲里展开；几何着色器按 `prim × 3 + vert` 读顶点输出行，行号就是细分器输出的位置。因此每个补丁的图元各读自己那几行，两个补丁的域坐标相同就生成相同的图元。

这条不变性还要求几何着色器自己的内存写每次调用恰好执行一遍：不变性用例的几何着色器按 `int i = atomicAdd(count, 1); buf[i] = ...;` 写每个图元的记录，多执行一遍就多一条记录，少执行就缺一条。poly 把应用的写只留在主 GS（计算作业，每次调用一遍），count 段与 rast 段里去掉（`src/poly/nir/poly_nir_lower_gs.c` 的 `strip_app_side_effects` 与 `strip_rast_app_writes`）。rast 为每个输出顶点重新执行几何着色器，还会为索引缓冲里的填充槽与 IDVS 的 fence 顶点执行，IDVS 本身也可能被 GPU 整次重新执行；写不在 rast 里，这些都不再影响记录数。理由与限制见[几何着色器模拟的设计](../geometry/design.md#副作用的执行条件)。

分号的原子与按号写的记录执行次数不一致时（例如原子执行了、写被挡掉），缓冲里留下一条永远不写的空记录（全 0），读回时是一条 `gl_TessCoord` 为 (0,0,0) 的图元。三角形域直接看得出来：`gl_TessCoord.z` 是 `1 - y - x`，(0,0,0) 不是合法的域点。四边形域的坐标集合看不出差别（(0,0,0) 与 (0,0) 角点重合），但按图元比较的用例（`primitive_set` 一类）仍会多一个图元，仍然失败：开发板上 `primitive_set.quads_equal_spacing_ccw/_cw`、`triangle_set`、`inner_triangle_set`、`outer_triangle_set` 的 `quads_equal_spacing` 都失败，失败原文与三角形域相同。点模式也不是一律通过：`primitive_set.triangles_*_point_mode` 失败，`primitive_set.quads_equal_spacing_*_point_mode` 通过；等值线域的用例通过。查法见[排障](troubleshooting.md#一次绘制多个补丁时域坐标不同)。

## VK-GTS-TESS-EDGECTX 细分器内核按边取上下文

三角形域与四边形域的细分器要给每条边算一份固定点上下元数据（`TESS_FACTOR_CONTEXT`：半细分级别的点数、拆分点、内插每一半要用的倒数与小数部分），之后按边、按环逐点调用 `PlacePointIn1D` 插值。`src/poly/cl/tessellator.h` 给每条外环边（三角形域三条、四边形域四条）与四边形域的两条内环轴各存一份具名变量，不存成按边下标的数组（`outsideTessFactorCtx[TRI_EDGES]`，四边形域还有 `insideTessFactorCtx[QUAD_AXES]`）：数组写法在 CPU 上成立，在本板的 GPU 上不成立。按数组下标取用时，预编译内核汇编里取 `outsideTessFactorCtx[edge].<字段>` 的线程栈地址是这样算的：

```
LSHIFT_OR.i32   <edge*4>            ; edge 乘 4
IADD_IMM.i32    <...>, 476          ; 加数组的栈偏移
RSHIFT_OR.v4i8  <...>               ; 按字节右移 2 位（应为 32 位右移）
LSHIFT_OR.i32   <...>, 16
IADD.u32        tls_ptr, <...>      ; 栈指针加一个运行时计算的偏移
LOAD.i32.tl     ...
```

写这一份元数据用的偏移是常量（`STORE … offset:1904/1920/1936`，即三条边的同一个字段），按数组下标读却落到运行时计算的一段上：读的是从未写过的线程栈槽，五个字段全是 0。同一函数里其它按边下标的数组（`numPointsForOutsideEdge[]` 这类 `int` 数组）编成 32 位移位，地址对，只有结构体数组读错。

原因是这一段在 NIR 里的地址计算成了 64 位：变量下标的结构体数组先 `pack_64_2x32_split` 再 `ushr` 64 位，Bifrost 后端把这条 64 位移位编成了按字节移位的 `RSHIFT_OR.v4i8`，下标的值大于 255 时结果就错。这条缺陷在后端（`src/panfrost/compiler/`），本模块不改它，改的是细分器内核的写法。

取某条边的上下文时，按值赋给一个局部变量再交给 `PlacePointIn1D`；`StitchTransition` 要的半细分级别的点数也按边取一个值。所有读的偏移因此都是编译期常量（汇编里是 `byte_offset:<常量>` 的 `LOAD`），两个内核里 `RSHIFT_OR.v4i8` 的条数是 0（按数组下标取用时三角形域 24 条、四边形域 68 条）。

算法与取值不变：同一个细分器在 CPU 上按 vkgeom 的场景运行，与[测试](testing.md)的参照逐值相同、错像素为 0。各场景的量：三角形域级别 4 是 72 个索引、坐标分配表 36、heap 用到 448 字节；四边形域级别 4 是 96、48、592；四边形域级别 5.4（点模式那一笔）是 216、108、1264；三角形域级别 5.4 是 162 个索引。

两个内核因此在每个边循环里多一份上下文副本，私有数组是 3200 字节（三角形域）与 5568 字节（四边形域），每线程栈仍是 4 KiB 与 8 KiB，见"VK-GTS-TESS-TLS 细分器的线程栈"一节。

## VK-GTS-TESS-HEAP heap 与溢出

细分三段与几何链共用所在队列的那一块 poly heap（64 MiB，每条 GPU 队列一块，只给 GPU 用）[参考: src/panfrost/vulkan/panvk_device.h:46]。外壳输出缓冲、域点坐标、计数与索引缓冲都在里面分；堆的归属与地址的取法见[几何链的 heap 一节](../geometry/design.md#heap)。

分配有三条路，溢出行为不同：

| 分配 | 走哪个函数 | 堆用尽时 |
|---|---|---|
| setup 内核分的外壳输出缓冲、坐标分配表、计数与顶点输出缓冲 | libpan 的 `pan_tess_heap_alloc_offs` | 不 abort。失败的分配撤回，在 `heap->bottom` 置最高位，之后这次绘制的分配一律失败；setup 内核把这次绘制的网格与数量清零，绘制被丢弃。TCS 补丁统计只在没丢绘制时累加 [参考: src/panfrost/libpan/tessellation.cl:64-107、:205-227] |
| 前缀和给 WITH_COUNTS 段分的索引缓冲 | libpan 的 `pan_tess_heap_alloc_offs` | 同上，这次绘制丢弃 [参考: src/panfrost/libpan/tessellation.cl:369-382] |
| 每个补丁的域点（WITH_COUNTS 模式） | `src/poly/cl/tessellator.h` 的 `poly_heap_alloc_points()`，最终是 `src/poly/geometry.h` 的 `poly_heap_alloc_offs()` | 不再 `printf` + `abort`：放不下时撤回这次加、在 `heap->bottom` 置 `POLY_HEAP_OVERFLOW`，并把这次绘制的输出绘制参数（`out_draws` 的五个字）清零，后面的段看到 0 个索引与实例、这次绘制丢弃；域点写进 heap 基址（可写、不触发页错误），没有段会读 [参考: src/poly/cl/tessellator.h:192-209] |

第三行从 `src/poly` 带过来时是 `printf` + `abort`。改后的判据是 `heap->bottom` 的最高位：一旦置上，这次绘制的后续分配一律失败（`src/poly/cl/restart.h` 的展开与 `src/poly/geometry.h` 的几何 setup 同样据此丢弃绘制：展开结果的数量写 0，几何 setup 清零网格与数量）。`abort` 只结束这一个 GPU 调用、驱动读不到 printf 缓冲，所以也不能按它写日志；丢弃之后剩余各段读到的是清零的网格与数量，不画任何图元。主机单测在 `panvk_tessellator_host_test` 的 `test_heap_overflow` 里核对溢出位与清零的输出绘制参数，见[测试](../geometry/testing.md)。

因此一个补丁的域点分配必须放得下：用量随补丁数与细分级别的平方增长（三角形域级别 n 的点数是 (n+1)(n+2)/2，四边形域是 (n+1)²，等值线域是 (n+1) × 线数），再乘 8 字节，加上索引缓冲的 4 字节每索引。应用可以给到 32 个控制点、级别 64，单个补丁就能到几十 KB；命令缓冲里同时有几个这样的补丁时，64 MiB 也可能不够。丢弃日志与查法见[排障](../geometry/troubleshooting.md)与模块的测试文档。

### 一笔直接绘制的用量

直接绘制的细分链只有两种块在 heap 上，其余都在命令缓冲内存里：

| 块 | 在哪里 | 大小（字节） |
|---|---|---|
| 顶点输出缓冲 | 命令缓冲内存 | 顶点数 × 实例数 × 软件顶点着色器的输出个数 × 16 |
| 外壳输出缓冲 | 命令缓冲内存 | 补丁数 × 每补丁字数 × 4；每补丁字数 = 6（外层 4 个、内层 2 个细分级别）+ 补丁常量槽数 × 4 + 输出补丁顶点数 × 逐顶点输出个数 × 4 |
| 坐标分配表、计数 | 命令缓冲内存 | 各是补丁数 × 4 |
| 输出绘制参数 | 命令缓冲内存 | 20 |
| 索引缓冲 | heap，前缀和分 | 全部补丁的索引数之和 × 4 |
| 域点 | heap，细分器逐补丁分 | 每个出图元的补丁：域点数 × 8，按 16 字节向上取整；级别为 0 的补丁不分 |

heap 的用量因此只随出图元的补丁增长，实例数与补丁数本身不占 heap。例：一次绘制 524288 个实例，每实例一个 4 控制点的四边形补丁、逐顶点输出只有位置，其中 65536 个补丁级别 1（每个 4 个域点、6 个索引），其余级别 0（一致性测试 `dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug`，开发板实测的分配与下表逐项相同）：

| 块 | 字节数 |
|---|---|
| 顶点输出缓冲（3 个输出） | 4 × 524288 × 3 × 16 = 100,663,296 |
| 外壳输出缓冲（每补丁 22 个字） | 524288 × 88 = 46,137,344 |
| 坐标分配表、计数、输出绘制参数 | 2,097,152 + 2,097,152 + 20 |
| heap 上的索引缓冲 | 65536 × 6 × 4 = 1,572,864 |
| heap 上的域点 | 65536 × 32 = 2,097,152 |

heap 上合计 3,670,016 字节，是 64 MiB 的 5.5%。命令缓冲内存里的两次分配分别是 100,663,296 字节与 50,331,668 字节。

间接绘制不同：外壳输出缓冲、坐标分配表、计数与顶点输出缓冲都由 setup 内核从 heap 分，同样的数量用间接绘制时放不下，这次绘制被清零。

### 间接绘制被丢弃时的软件顶点着色器网格

setup 内核丢弃一次间接绘制（heap 放不下，或某项尺寸超过 32 位）时，把 `poly_vertex_params` 的 `grid` 清零、顶点输出缓冲指向 heap 基址，外壳与细分器的工作组数清零 [参考: src/panfrost/libpan/tessellation.cl 的 pan_tess_drop_draw]。软件顶点着色器的派发网格与越界保护都取自这个 `grid`，命令流按以下次序发（`csf/panvk_vX_cmd_tess.c` 的 `cmd_tess_launch_chain_indirect`）：

1. 派发 setup 内核之前，命令流把命令副本的前两个字（数量、实例数）写进 `grid`，并等存储完成。
2. 派发 setup 内核。`RUN_COMPUTE` 不挡住命令流：派发之后发出的存储与内核的写没有先后。存储在派发之前完成，内核的清零就一定在它之后。
3. 派发软件顶点着色器之前，先等 setup 内核写完（`cmd_gs_compute_barrier`），再把 `grid` 拷进派发网格 `vs_grid`，z 维写 1。

结果：

- 没有丢弃时，`grid` 是第 1 步写的数量与实例数，派发网格是（数量，实例数，1），一个线程对应一个顶点。
- 丢弃时，派发网格是 0，软件顶点着色器一个线程都不运行。越界保护（`panvk_nir_guard_poly_threads` 按 `grid` 挡线程）同样读到 0。
- 第 1 步的存储若排在内核之后，`grid` 会回到原数量：软件顶点着色器按数量 × 实例数 × 输出个数 × 16 字节往 heap 基址写，而丢弃本来就是因为用量超过 heap，写出 64 MiB 之外。上面的次序排除了这种情形。

### heap 上数据的生命周期

heap 上的块从写入到最后一次被读之间不会被之后的分配覆盖。保证它的是“分块之前先等”，不是清零的次数：

- 从 heap 分块的只有四处：细分直接绘制的前缀和与 WITH_COUNTS 段、细分间接绘制的 setup 内核、几何链的间接绘制与图元重启（`panlib_gs_unroll_restart`、`panlib_gs_setup_indirect`）、细分接几何着色器时几何链的 setup 内核。前三处在链首先置 `gs_compute_unsynced`、发 `cmd_gs_compute_barrier`，再清 `bottom`；第四处接在同一笔绘制的细分链之后往下分，不再清。
- `cmd_gs_compute_barrier` 等顶点/分块子队列的全部 iter 槽。这条子队列上的 `RUN_COMPUTE` 与 `RUN_IDVS` 都记在 iter 槽上，计分板属于子队列、跨提交延续，因此等到的既有同一命令缓冲里前一笔绘制的 rast，也有同一条队列上前一次提交留下的 rast。
- 读 heap 的只有这条子队列上的作业：细分器与几何各段读写索引、域点与计数，rast 的 `RUN_IDVS` 读索引缓冲，域着色器的硬件变体读域点。片元作业不读 heap。
- poly heap 是每条 GPU 队列一块：对 Vulkan 应用，图形队列族仍只报告一条队列；D3D12 在同一台内部逻辑设备上为每条命令队列各建一条 GPU 队列、各用各的堆。提交在同一条队列上串行，没有两个命令缓冲在这条队列上同时执行的情形。

各种情形的结论：

| 情形 | 结论 |
|---|---|
| 同一命令缓冲里多笔细分或间接绘制 | 后一笔清零前等全部 iter 槽，含前一笔的 rast |
| 同一条队列前后两次提交 | 后一次提交的第一笔分块同样先等，槽上是前一次提交的作业 |
| 直接绘制的几何链（不是间接绘制、不带图元重启） | 第一次用到时清一次 `bottom`，清之前不等。这一笔不从 heap 分块（计数、输出索引与顶点输出缓冲都在命令缓冲内存里），清零只写 `bottom`、不写 heap 的内容；之后要分块的绘制各自先等再清 |
| 次级命令缓冲 | 次级里的细分与间接绘制各自发屏障与清零；主命令缓冲在执行次级命令缓冲前补的那一次清零不等，理由同上一行 |
| 换渲染通道、渲染通道挂起与恢复 | iter 槽前进一格；等的是全部 iter 槽，不依赖当前槽号 |
| 带计数的间接绘制 | 循环体里每次绘制各等各清 |

代价是每笔细分绘制多一次全命令流的等待：前一笔的 rast 没有执行完，后一笔的细分链不开始。

## VK-GTS-TESS-TLS 细分器的线程栈

三角形域与四边形域的细分器内核要用线程栈（TLS）：`src/poly` 的细分器把上下文结构与几组小数组放在私有内存里，寄存器也不够用。预编译程序信息里的 `tls_size` 是三角形域 3600 字节、四边形域 6032 字节，按 16 字节对齐再取 2 的幂后，每线程栈是 4 KiB 与 8 KiB。等值线域、前缀和与间接绘制 setup 三个内核不用线程栈 [参考: mesa/pregen/libpan_shaders_v10.c 各程序数组开头的 `pan_shader_info`]。

`tls_size` 由两部分组成：私有数组 3200 字节（三角形域）与 5568 字节（四边形域），其余是寄存器溢出（400 与 464 字节）。私有数组按每个 32 位元素占 16 字节排布，这是编译器为 packed 寻址做的对齐：packed 寻址下一次读写不能跨 16 字节边界 [参考: src/panfrost/compiler/bifrost/bifrost_compile.c 的 `nir_lower_vars_to_scratch` 一段注释]。两个内核编出的线程栈读写全是 32 位，没有跨 16 字节边界的访问；细分器读错上下文的地址来自动态地址的移位（把 64 位右移编成了按字节右移），不是跨边界的问题，见"VK-GTS-TESS-EDGECTX 细分器内核按边取上下文"一节。核对方法：用 `mesa/pregen/regen.sh` 文件头写的容器与源码包编出 `panfrost_compile`，设 `BIFROST_MESA_DEBUG=shaders,internal` 对 `mesa/pregen/libpan_v10.spv` 重编，打印的 NIR 头部是 `scratch:` 字节数，汇编里线程栈读写以 `thread_local_pointer` 为基址；重编出的机器码数组与 `mesa/pregen/libpan_shaders_v10.c` 逐字节相同（只有程序表的变量名随库名参数变）。

### 线程栈的布局

线程栈是命令池共用的一块缓冲，在 `vkEndCommandBuffer` 的 `emit_tls` 里按这个命令缓冲里各着色器 `tls_size` 的最大值分配。布局由硬件决定：

1. 按核号分区。核号取 `shader_present` 的位号，本板是 0、2、16、18。核号为 c 的核用基址 + c × 分区大小起的一段。整块因此按核号范围（最高位号 + 1 = 19）分配；没有核的那些分区不会被访问。
2. 分区大小 = 每线程栈 × 每核 TLS 实例数。
3. 分区内按 packed 寻址（`pan_emit_tls` 固定选这种）：每 16 字节一行，一行里依次放各线程槽的这 16 字节。栈偏移 o、线程槽 t 的地址是"分区起点 + (o ÷ 16) × 实例数 × 16 + t × 16 + o mod 16" [推断]。

每核 TLS 实例数与上游 PanVK 相同，取 libpanfrost 的 `pan_query_thread_tls_alloc`，各架构一样 [参考: ext-src\mesa-main\src\panfrost\vulkan\csf\panvk_vX_cmd_buffer.c:54-57]。v10 起没有 `THREAD_TLS_ALLOC` 寄存器，这个值取每核最大线程数 [参考: ext-src\mesa-main\src\panfrost\lib\kmod\panthor_kmod.c:160-164]，本板 `THREAD_MAX_THREADS` 是 2048（开发板实测：内核驱动启动日志的线程寄存器 `thread 00000800 00000400 00000400 04010000`）。整块等于 `pan_get_total_stack_size` 的结果：每线程 4 KiB 时 152 MiB，8 KiB 时 304 MiB。硬件按这个数分区有开发板实测支持，见下文"核实每核实例数（已撤回）"一节。取值与换算在 `panvk_tls_layout.h`，`emit_tls` 用它分配；`RK_VK_TLS_INSTANCES_PER_CORE` 只供开发板上对照。

实例数只决定 TLS 块够不够大，与细分画错无关（画错的原因是细分器内核读上下文，见"VK-GTS-TESS-EDGECTX 细分器内核按边取上下文"一节）：每核实例数取 2048、4096、8192 三种时，三角形域都是同样 440 个像素错，四边形域那一项读域点坐标的页错误地址都相同（开发板实测，见[排障](troubleshooting.md)）。这三种是只换每核实例数、不固定核号的实验；固定核号、换核掩码的三种设置是另一组实验，见"核实每核实例数（已撤回）"一节。

曾按开发板上的一次故障推断硬件按每核 4096 个实例（每核最大线程数的 2 倍）分区，这条推断已经撤回 [推断]：

| 项 | 取值 |
|---|---|
| 那次提交的 TLS 块 | `[0x1F1A00000, 0x1FB200000)`，0x9800000 字节，即每线程 4 KiB × 2048 × 19：内核日志里这次提交之前新建的一块，大小只与线程栈的公式相符（开发板实测，ARM64 与 x64 两个进程相同） |
| 出错地址 | ARM64 进程 `0x2020C6C00`，x64 进程 `0x2020C3000`；都是读，`exception 0xc1`，越过本进程 GPU 地址窗口 `[0x100000000, 0x200000000)` 的上界（开发板实测） |
| 按 4096 个实例换算 | 两个地址都落在 16 号核的分区，栈偏移都是 1728 字节（小于出错那次的 `tls_size` 3328），线程槽分别是 1728 与 768，都是 64 线程工作组的首个线程 |
| 按 2048 个实例换算 | 核号是 32，本板没有；改按每线程 8 KiB 换算使它落在 16 号核时，栈偏移是 3456，超出 `tls_size` |
| 栈偏移 1728 是什么 | 三角形域内核私有数组里的一个 16 字节槽，内核有对它的读写（按本节前面写的方法重编核对） |
| 用 `RK_VK_TLS_INSTANCES_PER_CORE=2048` 覆盖的一次 | 三角形域那块 TLS 又建在 `[0x1F1A00000, 0x1FB200000)`，与出错那次相同，这一次细分器没有页错误（开发板实测） |

地址的高 32 位是 2，只能来自硬件给每个线程的栈指针：Valhall 的着色器算栈地址时只把偏移加在栈指针的低 32 位上，不进位 [参考: src/panfrost/compiler/bifrost/bifrost_compile.c 的 `bi_handle_segment`]。着色器本身算错偏移时，高 32 位保持 1。两个进程的出错地址只差线程槽，栈偏移相同，与同一条读栈指令在不同线程上出错一致。

这条推断已撤回：把计算作业限定在 16 号核、改用 2048 个实例运行，三角形域没有出现读线程栈的页错误（三种设置的结果见下一节）。硬件若按每核 4096 个实例分区，16 号核的分区起点在块基址 + 256 MiB 处，按 2048 个实例分配的那块只有 152 MiB，16 号核上的细分器一访问线程栈就越界。实测没有越界，因此那两个地址无法用每核实例数解释，原因未查明。

因此不按 4096 个实例多分一倍。多分的代价是共用块翻倍：三角形域一块 304 MiB（4 KiB × 4096 × 19），四边形域与每线程 8 KiB 的光追管线 608 MiB；块按命令池见过的最大需求分配并保留到命令池重置或销毁。按 2 倍分配时，D3D12 光追探针的 32 位进程在一块 608 MiB 存活期间再建一块，`D3DKMTCreateAllocation2` 回 `0xC01E0100`（开发板实测，同样时序的 ARM64 与 x64 进程不失败），见[光线追踪的设计](../../../d3d12/advanced/raytracing/design.md#栈大小与栈容量)。

### 核实每核实例数（已撤回）

工作组落在哪个核上不固定，只看有没有页错误定不了论。把计算作业限定在 16 号核上再比两种实例数：Mesa 的配置项 `pan_compute_core_mask` 可以用同名环境变量设置，取值是核号位图，与 `shader_present` 相与后用作计算作业的核掩码 [参考: src/panfrost/vulkan/panvk_physical_device.c 的 `get_core_mask`；src/util/xmlconfig.c 读环境变量的一段]。三种设置各运行一次（都设 `RK_VK_TESS_DIAG=1`）。这一组实验固定核号（16 号或 0 号）、换核掩码，与上一节"每核实例数取 2048、4096、8192"那组只换实例数、不固定核号的实验不是一回事：

| 设置 | 三角形域 | 四边形域 | 读线程栈的页错误 |
|---|---|---|---|
| `pan_compute_core_mask=65536`、`RK_VK_TLS_INSTANCES_PER_CORE=2048` | 440 个像素错 | 2025 个像素错 | 没有 |
| `pan_compute_core_mask=65536`、每核 4096 个实例 | 440 个像素错 | 2025 个像素错 | 没有 |
| `pan_compute_core_mask=1`、`RK_VK_TLS_INSTANCES_PER_CORE=2048` | 440 个像素错 | 2025 个像素错 | 没有 |

三次唯一的页错误都是第 4 项 `tess-point-equal` 读域点坐标的 `0x9FB311100`（开发板实测）。块基址取同一次运行的 `panvk: TLS diag:` 行；内核驱动建组的日志行写出实际用的计算核掩码（`masks c <掩码>`），前两次是 `10000`、第三次是 `1`。

第一次设置是决定性的：按每核 4096 个实例的分区，16 号核的分区落在块基址 + 256 MiB 之后，而按 2048 个实例分配的那块只有 152 MiB，16 号核上的线程栈访问必然越界。实测没有页错误，故"硬件按每核 4096 个实例分区"的推断撤回。

### 诊断开关

| 环境变量 | 取值 | 作用 |
|---|---|---|
| `RK_VK_TESS_DIAG` | `1` 或 `2` 打开，`0` 与不设关闭；其它写法忽略并写一行 `panvk: RK_VK_TESS_DIAG="<值>" ignored:` | `1`：每个用到线程栈的命令缓冲在结束时写一行 `panvk: TLS diag:`：块的地址区间与字节数、各着色器 `tls_size` 的最大值、每线程栈、每核实例数、每核最大线程数、核号范围、`shader_present`，以及每个有核的核号的分区区间。每笔带工作组共享内存的派发写一行 `panvk: WLS diag:`：块的地址区间与字节数、每工作组的共享内存字节数、每核实例数与描述符编码出的一档、核号范围、`shader_present` 与各核分区（`panvk_tls_layout.h` 的 `panvk_wls_*`，与 TLS 同一类按核分区）。每笔细分直接绘制写一行 `panvk: tess diag:`：顶点数、实例数、补丁数，`poly_tess_params`、外壳输出缓冲、坐标分配表、计数、输出绘制参数的地址与字节数，poly heap 描述符的地址与 heap 的区间，以及这次要发的细分器内核名与它的 `tls_size`。三种行各自前 16 次、之后每 1024 次写一行。`2`：在 `1` 之外再拷细分器输出快照，见下一节；六段来源少一段时只写一行跳过的原因，不发拷贝 |
| `RK_VK_TLS_DIAG_ALL` | `1` 打开，其余关闭 | 关掉上面三种块诊断行与新增的 `panvk: VA diag:` 行的「前 16 次、之后每 1024 次」采样：每一次交出 TLS 块、每一次交出 WLS 块、每一次 GPU VA 分配与释放各写一行（`panvk: VA diag: alloc <用途> [起, 止) 字节数; GPU VA used … largest free …`，释放为 `panvk: VA diag: free [起, 止) 字节数`）。用途：页错误落在第 16 次之后时，块的采样行早已不写，地址对不上任何一块；打开它就按地址回查「这块是谁交出的、离最近的块尾差多少」。它不改变 `RK_VK_TESS_DIAG` 的级别（后者仍决定写不写块诊断），两者叠着用 |
| `RK_VK_TLS_INSTANCES_PER_CORE` | 十进制整数，1～65536 | 覆盖每核 TLS 实例数，供开发板上对照；不设时取 `pan_query_thread_tls_alloc`（每核最大线程数，与上游相同）。写法不对时忽略，并写一行 `panvk: RK_VK_TLS_INSTANCES_PER_CORE="<值>" ignored:` |

两个变量在第一次分配线程栈或第一次细分绘制时读一次，进程内不再变。设了才各写一行说明取到的值。间接绘制的各块在 GPU 上分配，`tess diag` 行与快照只管地址在 CPU 这一侧备好的绘制。

### 细分器输出快照

`RK_VK_TESS_DIAG=2` 时，每笔走细分链的绘制在细分器 WITH_COUNTS 段之后、rast 之前，由顶点/分块命令流把细分器的输出拷进命令缓冲内存里的一块快照（591 个字，2364 字节），命令缓冲重置或销毁时写成日志。用途是分开两类问题：细分器写出的索引与域点不对，还是细分器写对了、域着色器或 rast 取错了。快照在 rast 之前拷，rast 页错误、设备丢失的那一笔也留得下：Vulkan 规定重置与销毁时命令缓冲不在执行中，这时快照已经写完或停在丢失前。

| 快照内容 | 字数 |
|---|---|
| poly heap 描述符：基址、`bottom`（已用字节）、`size` | 4 |
| 输出绘制参数：索引数、实例数、首个索引、顶点偏移、首个实例 | 5 |
| 计数（已是包含式前缀和），按补丁数拷 | 最多 16 |
| 坐标分配表：从表头拷到这段命令缓冲内存的末尾（输出绘制参数之后）。补丁数少时，表后面的计数与输出绘制参数也拷进来 | 最多 16 |
| 这次绘制的 `poly_tess_params`（35 个字，末尾的 `flip_v` 是保留字） | 35 |
| heap 起点的 512 个字：前缀和分的索引缓冲与细分器分的域点都在这里 | 512 |

坐标分配表多拷、`poly_tess_params` 整份拷，是为了解读坏索引：索引的补丁号越过分配表时，域着色器读的是表后面的字。直接绘制时紧跟分配表的依次是计数、输出绘制参数与 `poly_tess_params`，补丁号 8 在一个补丁的绘制里正好读到 `poly_tess_params` 的第一个字（heap 描述符地址的低 32 位）。

拷之前先等计算写完并清缓存（与段间屏障相同），拷完清一次 L2，CPU 从命令缓冲内存里读得到。录制时整块预填 `0xdeadbeef`，没拷到的字保持这个值。每个命令缓冲最多留 4 份，进程内前 16 笔、之后每 1024 笔拷一次。布局与解读在 `panvk_tess_dump.h`，六段拷贝的来源、快照字号与字数由同文件的 `panvk_tess_dump_copy_plan` 按地址算出，发命令在 `csf/panvk_vX_cmd_tess.c` 的 `tess_dump_emit`。

哪些绘制拷得出来：走细分链的绘制都有快照，包括管线里没有几何阶段的直接细分绘制，以及细分接几何着色器的绘制（细分输出是三角形时的线框与点填充）。六段来源都来自细分链的参数上传（`csf/panvk_vX_cmd_tess.c` 的 `cmd_tess_upload_direct_params`）：直接绘制把它填进 `panvk_tess_draw_addrs` 交给派发链；接几何链时 `cmd_gs_prepare_gpu_params` 把同一份整份存进 `panvk_gs_draw_addrs::tess`，由 `cmd_gs_launch_chain` 交给 `csf/panvk_vX_cmd_tess.c` 的 `cmd_tess_launch_chain` [参考: src/panfrost/vulkan/panvk_cmd_gs.h 的 `panvk_gs_draw_addrs`；csf/panvk_vX_cmd_gs.c 的 `cmd_gs_prepare_gpu_params` 与 `cmd_gs_launch_chain`]。

这一份必须整份传。只带 `poly_tess_params` 与两个补丁数、其余五段留 0 时，命令流按 0 去读，GPU 在地址 0 缺页，整笔绘制连同画面一起丢（`VK_ERROR_DEVICE_LOST`，内核日志 `unhandled page fault in AS<n> at va 0000000000000000`，随后三条流各一行 `CS_FATAL … exception 0x48`）。因此六段来源缺任何一段时，转储一段拷贝都不发，写一行 `panvk: tess dump #<序号> on command buffer <地址> skipped: the <缺的段> address is 0, so this draw has nothing to copy (the tess chain addresses were not all passed to the chain)`，这一笔照常画。缺的是哪一段按固定次序报第一个：poly heap descriptor、output draw parameters、patch counts、coordinate allocations、poly_tess_params、poly heap start。

间接绘制的外壳输出缓冲、坐标分配表与计数由 `panlib_tess_setup_indirect` 在 GPU 上从 heap 分配，录制时 CPU 不知道这三段的地址，因此这类绘制没有快照。

每份快照写成下列几行，都以 `panvk: tess dump #<序号>:` 开头：

| 行 | 内容 |
|---|---|
| 头一行 | 命令缓冲、域、补丁数、`poly_tess_params` 的地址（与 `tess diag` 行对照）与其中的 heap 字段、heap 描述符、输出绘制参数、计数、坐标分配表那一段（十六进制） |
| `indices <起>-<止> of <总数>:` | 索引原值，每行 16 个，最多 256 个；总数是输出绘制参数的第 1 个字 |
| `index <i> = 0x<值> (patch <p>, vertex <v>) reads its domain point at 0x<地址> (coordinate allocation 0x<值>), outside the snapshot` | 索引指向的域点在快照之外，最多 4 行（与下一种合计）；地址是域着色器读坐标的地址，可与内核日志的页错误地址对照 |
| `index <i> = 0x<值> (patch <p>, vertex <v>) reads its coordinate allocation at 0x<地址>, outside the snapshot` | 补丁号读到的分配表位置既不在分配表那一段、也不在 `poly_tess_params` 里 |
| `index 0 reads its domain point at 0x<地址>` | 第一个索引的读坐标地址 |
| `patch 0 domain points <起>-<止> (heap element <分配表值> + vertex):` | 0 号补丁被索引引用到的域点，按 1/65536 换成小数，每行 8 个，最多 64 个 |
| `the snapshot was never written` | 头 9 个字都是预填值：命令流没有执行到拷贝那一步 |

有一笔没有快照时另写一行 `panvk: tess dump #<序号> on command buffer <地址> skipped: the <段> address is 0, so this draw has nothing to copy (the tess chain addresses were not all passed to the chain)`：六段来源少一段（见上一段），这一笔没有可拷的内容。

读坐标的地址 = heap 基址 + (坐标分配表的值 + 补丁内域点号) × 8，下标在 32 位里相加 [参考: src/poly/cl/tessellation.cl 的 `poly_load_tess_coord`]。三角形域与四边形域正确时的快照内容见[测试](testing.md)的"细分器输出快照的参照"。

### 读线程栈的页错误

页错误地址比 TLS 块的末尾高、又不在别的缓冲里时，按下列步骤换算：

1. 从 `panvk: TLS diag:` 行取块的基址、每线程栈与每核实例数。
2. 偏移 = 出错地址 − 基址。核号 = 偏移 ÷ 分区大小；分区内偏移 = 偏移 mod 分区大小；栈偏移 = (分区内偏移 ÷ (实例数 × 16)) × 16 + 分区内偏移 mod 16；线程槽 = (分区内偏移 mod (实例数 × 16)) ÷ 16。`panvk_tls_locate` 做的就是这一步，单测用开发板上的两个地址核对过。
3. 核号不在 `shader_present` 里，或栈偏移不小于那个内核的 `tls_size`，说明分区与硬件不符：用 `RK_VK_TLS_INSTANCES_PER_CORE` 换一个实例数重新运行，看页错误是否消失。只有一个工作组的内核每次落在哪个核上不固定，比较时用 `pan_compute_core_mask` 固定核号，见"核实每核实例数（已撤回）"。
4. 出错地址不在任何线程栈块附近、高 32 位又不是 1 或 2 时，先按[排障](troubleshooting.md)查是不是域着色器读域点坐标的地址。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 外壳着色器编成计算程序，工作组宽度取输出补丁顶点数 | poly 用工作组内的线程号当调用号，外壳要读写其它调用的输出，硬件顶点着色器没有这个能力 | 编成顶点着色器：调用之间看不到彼此的写 | `poly_nir_lower_tcs`、`src/poly/cl/tessellator.h` |
| 域着色器的硬件变体作 IDVS 的顶点着色器 | 细分器已经写出每个域点的索引，IDVS 直接按索引画；位置与 varying 的取法就是硬件顶点着色器 | 全部走软件变体：每个域点多一次计算派发，裁剪与 varying 复用都要自己做一遍 | `poly_nir_lower_tes(nir, true)` |
| 域着色器的软件变体按软件顶点着色器编（非 IDVS 的 VERTEX 阶段、`RUN_COMPUTE`） | 与几何链的软件顶点着色器同一套，取数、行号与后处理次序都能复用 | 另写一个计算变体：要重做输出改写与后处理次序 | [几何着色器模拟的软件顶点着色器](../geometry/design.md) |
| 细分信息与输出布局存在着色器上并序列化 | 绘制时填 `poly_tess_params` 要用，而 NIR 在编译框架返回后已释放；管道缓存命中后读回的着色器也要能填 | 每次绘制从 NIR 重取：NIR 已经没了 | `panvk_tess_info_fill`、`panvk_tess_serialize` |
| 外壳与域着色器各存一份信息，合并取有值的那一份 | 管线里可能只有一个阶段声明了域、间隔与绕向，外壳着色器的那一份是零值 | 只让域着色器存：外壳阶段与域阶段可能分开编译（`EXT_graphics_pipeline_library`） | `panvk_tess_info_merge` |
| 点大小写的槽号在编译前挪到已有输出之后 | poly 在 I/O 降低之后才插这条写，没有驱动位置，会与位置重叠 | 让 poly 插在 I/O 降低之前：要改 `src/poly` | `pan_nir_move_point_size_after_outputs`、`pan_nir_lower_store_component` |
| 补丁号输出在 I/O 降低之后补，片元段读不读取编出的片元段变体 | I/O 降低之前没有 `store_output` 可数，取不出已占用的驱动位置；编译之前的 NIR 没有收集输入信息，编出的变体里有，且与绘制时装 tiler 两位的是同一个值 | 编译之前对片元段 NIR 调 `nir_shader_gather_info`：会改片元段 NIR 的信息，不带细分的管线也受影响 | `pan_nir_add_primitive_id_output`、`compile_shaders` |
| 外壳与域着色器不挡越界线程 | 派发网格按补丁数与域点数精确计算，工作组大小与调用数一致；实例数超过 65535 时网格折成 y、z 两维，只有最后一层多出来的工作组按实例号挡掉 | 按几何各段包一层 `if`：每次多几条判断，且外壳的工作组宽度必须等于输出补丁顶点数 | `poly_nir_lower_tcs`、`poly_nir_lower_tes`、`poly_nir_guard_tcs_patches` |
| 线程栈的每核实例数取每核最大线程数，与上游相同 | 固定 16 号核与 0 号核、用 2048 个实例运行细分组都没有读线程栈的页错误，硬件若按更多的实例分区，固定 16 号核那次必然越界（开发板实测）；多分一倍时 32 位进程建不出第二块 608 MiB（开发板实测：D3D12 光追探针 `0xC01E0100`） | 取 2 倍余量：没有硬件依据，共用块翻倍；只给有核的四个分区建映射（块 64 MiB）：要改命令池共用块的建法与释放，改动面大 | `panvk_tls_instances_per_core`；[参考: ext-src\mesa-main\src\panfrost\vulkan\csf\panvk_vX_cmd_buffer.c:54-57]、开发板实测 |
| 绕向按声明的绕向与域原点异或，细分接几何链换索引、光栅路径翻正面判法 | 域原点只改绕向的解释，不改域坐标（规范原话与参考实现都如此）；细分器的索引缓冲在 poly heap 上，驱动改不了，硬件只有正面判法这一个绕向开关；两条路用同一个 `ccw`，只翻一次 | 在域着色器里按域原点镜像域坐标：三角形域的重心坐标不能只按 1 − v 镜像，且会改掉 `gl_TessCoord` 与级别到边的分配；改细分器写索引：要动预编译内核并重出 `mesa/pregen/` | `panvk_tess_winding_swap`、`poly_tess_params::ccw`、`csf/panvk_vX_cmd_draw.c` 的 `prepare_dcd`、`poly_load_tes_index` |
| 图形队列族只报 1 条队列 | poly heap 每条 GPU 队列一块，堆地址在执行时从子队列上下文装载，多条队列各用各的堆、互不覆盖；同一条队列上提交仍然串行，清零与分块只等本队列的计分板 | 设备级一块 heap：D3D12 的两条直接队列并发画细分时，一条队列的清零与分块会覆盖另一条仍在读取的索引与域点 | Asahi 只有设备级一块，注释要求访问 heap 的命令流串行执行 [参考: src/asahi/vulkan/hk_device.h:87-92]；图形队列族对 Vulkan 应用仍只报 1 条队列（照 Asahi），D3D12 的多条队列不经 queueCount [参考: src/asahi/vulkan/hk_physical_device.c:1311-1316] |

## 术语

| 术语 | 含义 |
|---|---|
| poly | mesa 的 `src/poly`，从 Asahi 抽出的几何着色器与细分的计算模拟库 |
| hk | Asahi 的 Vulkan 驱动（Honeykrisp），代码在 `src/asahi/vulkan/` |
| `poly_tess_params` | 细分三段共用的参数缓冲：heap、外壳输出缓冲、域点坐标、计数、索引缓冲、补丁大小与间隔方式 |
| 外壳输出缓冲 | TCS 写、细分器与域着色器读的每补丁一段缓冲，开头是细分级别 |
| 域点 | 细分器为每个补丁计算出的点，8 字节一个（两个 16.16 定点） |
| 硬件变体 / 软件变体 | 域着色器的两个编法：作 IDVS 的顶点着色器，或写成软件顶点着色器的计算形态 |
| 软件顶点着色器 | 顶点着色器的计算变体，把输出写进顶点输出缓冲，给后面的外壳或几何阶段读 |
| IDVS | Mali 的按索引顶点着色：位置段先运行，图元可见时再运行 varying 段 |
| heap | 几何与细分各段在 GPU 上切缓冲用的一块显存 |
| setup 内核 | `panlib_tess_setup_indirect`，间接绘制时从 heap 分缓冲并写各段的工作组数 |
| 线程栈（TLS） | 着色器的私有内存与寄存器溢出，按核号与线程槽分区，命令池共用一块 |
| 每核 TLS 实例数 | 线程栈每个核号分区里的线程槽数；分区大小 = 每线程栈 × 实例数 |
