# 管线状态的设计

本文件写管线状态的工作原理、流程与设计选择。

## 概述

D3D 的每类状态对象建时翻译一次成 `pipe_*_state`，再建成 CSO。`Device`（`State.h`）保存当前绑定与各类状态的变体指针；绘制前按当前帧缓冲决定绑哪份变体。

## 状态对象与 gallium 的对应

| D3D 对象 | 私有结构 | 交给 gallium 的 | 翻译时机 |
|---|---|---|---|
| 输入布局 | `ElementLayout`，内含 `cso_velems_state` | CSO 的顶点元素状态 | `CreateElementLayout` |
| 顶点缓冲绑定 | `Device::vertex_buffers[]`、`vertex_strides[]` | `cso_set_vertex_buffers` | 绘制前 |
| 索引缓冲绑定 | `Device::index_buffer`、`index_size`、`restart_index`、`ib_offset` | `pipe_draw_info.index`，不经 CSO | 每次绘制 |
| 图元拓扑 | `Device::primitive` | `pipe_draw_info.mode` | 每次绘制 |
| 视口、裁剪框 | 无 | `set_viewport_states`、`set_scissor_states` | 调用时 |
| 光栅化态 | `RasterizerState`，两份 CSO | `bind_rasterizer_state` | 建时建两份 |
| 深度模板态 | `DepthStencilState`，最多三份 CSO | `bind_depth_stencil_alpha_state` | 建时建 |
| 混合态 | `BlendState`，一份 CSO | `bind_blend_state`，另设混合颜色与采样掩码 | 建时 |
| 采样器 | `SamplerState`，一份 CSO | `create_sampler_state` | 建时 |

- 视口、裁剪框、采样掩码是动态状态，没有 CSO（`State.h`）。

## 输入装配

### 输入布局

- 每个元素的 `InputRegister` 作 `velems` 的下标，`InputSlot` 作顶点缓冲号，`AlignedByteOffset` 作偏移（`InputAssembly.cpp`）。
- 元素数取最大 `InputRegister` 加 1。编号不连续时只输出一行 `gap`，空槽的格式保持 0。
- 逐顶点数据给 `instance_divisor = 0`；逐实例数据给步进率。步进率为 0 时给 `~0`，让数据不推进，并记一行不支持。
- 步长不在这里定。`velems` 的 `src_stride` 在绘制前按当前顶点缓冲补上，再一起提交（`Draw.cpp`）。

### 顶点缓冲

- 绑定时记下每槽的步长与偏移，并置两个变更位（`InputAssembly.cpp`）。
- 未绑的槽改指一块 4 KiB 全零缓冲，步长 0，D3D 读到 0（`InputAssembly.cpp`、`Device.cpp`）。
- 不用 user 指针：只有驱动报告 `caps.user_vertex_buffers` 时 user 指针才合法。panfrost 发射顶点缓冲时断言它不是 user 指针（`pan_cmdstream.c`）。
- 一块缓冲当流输出目标绑在 0 号槽时，同时记成 `DrawAuto` 的源。0 号槽换绑别的缓冲就清空（`InputAssembly.cpp`）。

### 索引缓冲与拓扑

- 索引格式只收 `R16_UINT` 与 `R32_UINT`，同时定重启索引 `0xffff` 与 `0xffffffff`（`InputAssembly.cpp`）。
- 索引缓冲不经 CSO 绑定，每次绘制填进 `pipe_draw_info.index.resource`；绑定时给的偏移折进起始索引（`Draw.cpp`）。
- 图元重启恒开。D3D 对带索引的绘制一律以切断索引分段，见 [D3D 运行时 › 绘制与流输出的 DDI 约定](../../../external/d3d-runtime/draw-ddi.md)（`Draw.cpp`）。
- 没绑索引缓冲又调带索引的绘制时，临时建一块全零索引缓冲，画出退化图元（`Draw.cpp`）。
- 拓扑 `UNDEFINED` 记成 `MESA_PRIM_COUNT`。绘制入口有断言，画之前就停（`InputAssembly.cpp`、`Draw.cpp`）。

### 绘制前提交

1. 解析不带几何着色器的流输出，绑上对应的顶点着色器（`Draw.cpp`）。
2. 绑顶点元素状态，同时把步长填进 `velems`。
3. 元素状态换了就再绑一次顶点缓冲。gallium 要求绑元素状态后重绑缓冲。

- 没有输入布局时也绑一份 0 元素的顶点元素状态，不留空。panfrost 每次绘制都解引用它（`Draw.cpp`）。

## 视口与裁剪框

- 换算：`scale = (w/2, -h/2, MaxDepth - MinDepth)`，`translate = (w/2 + x, h/2 + y, MinDepth)`（`Rasterizer.cpp`）。
- `scale[1]` 取负，因为 D3D 的视口以左上角为原点、y 向下。
- z 用 `MinDepth` 与 `MaxDepth` 两个字段，D3D 的深度范围因此落在 [0, 1] 内。
- 裁剪框的负坐标钳到 0，gallium 的裁剪框是无符号。
- 个数按 `caps.max_viewports` 与 `PIPE_MAX_VIEWPORTS`（16）的较小值截断；`Num + Clear` 为 0 时整个调用不交给驱动。截断或跳过时记一行，没有这一行说明传入的个数都在上限内。
- 驱动按槽存两套状态各 16 组：起始槽与个数夹到 0～15 号槽，超出 16 个的部分丢掉。0 组时按 0 号槽算，与只有一组状态时相同。
- 硬件只有一组裁剪框 `SCISSOR_BOX` 与一组深度夹取 `LOW_DEPTH_CLAMP`、`HIGH_DEPTH_CLAMP`。多个视口时驱动对每个活动视口算"视口矩形 ∩ 该视口的裁剪框"并截到帧缓冲，取所有视口的并集写进裁剪框；深度范围同样取并集。
- 并集是外包络，不是每个视口自己的框：某个视口的图元落在别的视口的框里时硬件不裁它。逐视口裁剪尚未接上：片元程序还没有按视口号判各视口自己的框，多视口配不同裁剪框时按并集裁；接上后由片元阶段按视口号裁剪。各视口深度范围不同又开了深度夹取时，图元按所有视口的并集夹，与 D3D 按所属视口夹的要求不同；各视口范围相同时没有这个差别。
- 能力只在 v10 且几何着色器模拟开着时报 16 个，其余情况报 1 个（`caps.max_viewports`）。多视口的静态判定是纯函数，放在 `pan_viewport_array.h`。

### 视口变换按号取值

Mali 没有视口结构，视口变换由编译器在顶点程序里做（`nir_lower_viewport_transform`），读的是 0 号视口的 `scale` 与 `offset` 两条系统值。顶点程序写 `SV_ViewportArrayIndex` 时每片图元的视口可以不同，改成按视口号取值。取数的写法在编译器的 `pan_nir_lower_viewport_index.c`（Vulkan 驱动与本驱动共用一份），本驱动只给出数组地址与条数两项的读法（`pan_shader.c` 的 `panfrost_nir_lower_vs_viewport_sysvals`）：

- 批次内存里一张视口数组，每个槽一条 32 字节记录：前 16 字节是 `scale` 的三个分量，后 16 字节是 `translate` 的三个分量，两个第 4 分量留空（`pan_viewport_array.h`）。记录的个数取绘制取槽的个数，即视口与裁剪框两套状态的较大者；记录里的视口按各自的个数夹。
- 两个系统值：数组的设备地址与活动视口个数（`PAN_SYSVAL_VIEWPORT_ARRAY_ADDR`、`PAN_SYSVAL_VIEWPORT_ARRAY_COUNT`，各自独立的系统值类型，随视口状态失效）。活动个数是实际设过的视口个数；视口号不小于它时按 0 号视口取，D3D 把越界行为留给实现（`pan_viewport_array_index`）。裁剪框个数不参与这个上界。
- 编译器把视口变换的 `load_viewport_scale` / `load_viewport_offset` 换成"数组地址 + 视口号 × 32 + 半条偏移"的全局读，一次读 16 字节取前三个分量。视口号是常量 0 的程序仍读原来那组系统值；不写视口号的程序一条指令都不改。为此写视口号的光栅化顶点程序分两步降系统值：先降除这两条读以外的全部（`panfrost_nir_lower_sysvals_keep_viewport`），编译器换完之后再补降剩下的（`panfrost_nir_lower_sysvals_late`）。
- 应用写视口号的次序可能在写位置之后：编译器的后处理（`bifrost_postprocess_nir` 调 `pan_nir_order_position_after_viewport_index`）先把视口号的写排在位置的写之前，视口号无论怎样计算都先于两条读。
- 深度范围不套 PanVK 的 37.7E-06 下限。D3D 的视口把 NDC 的 z 映射到 `[MinDepth, MaxDepth]`，两者相等时整片图元落在同一个深度上是合法结果；套下限会把单视口时的取值改掉。
- 只有一个视口且着色器不写视口号时：不分配数组、不加系统值，命令流与着色器都与改前相同。

## 光栅化

| D3D 字段 | gallium 字段 | 处理 |
|---|---|---|
| `CullMode` | `cull_face` | 三种值直接对应；其它值断言 |
| `FillMode` | `fill_front`、`fill_back` | 两面同值 |
| `FrontCounterClockwise` | `front_ccw` | 原样 |
| `ScissorEnable` | `scissor` | 原样 |
| `AntialiasedLineEnable` | `line_smooth` | 原样 |
| `DepthBias` | `offset_units` | 整数转 float |
| `SlopeScaledDepthBias` | `offset_scale` | 原样 |
| `DepthBiasClamp` | `offset_clamp` | 原样 |
| `DepthClipEnable` | `depth_clip_near`、`depth_clip_far` | 两面同值 |
| `MultisampleEnable` | 不用 | 见下 |

- 翻译在 `Rasterizer.cpp`。固定字段：`flatshade_first = 1`（D3D 的激发顶点是第一个）、`half_pixel_center = 1`、`bottom_edge_rule = 0`、`clip_halfz = 1`、`depth_clamp = 1`、点按四边形光栅化、点大小与线宽 1。
- `MultisampleEnable` 不看。10.1 起它只管线段抗锯齿，多重采样目标上的三角形恒按多重采样光栅化。
- 10.1 设备另建一份 `multisample = 1` 的 CSO；无法创建时退回原 CSO。
- 选哪份看帧缓冲的采样数：取第一个有纹理的颜色缓冲的采样数，没有时取深度模板的，最小 1 [参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_framebuffer.c:220-253]。
- 绑定时机：`SetRasterizerState` 强制绑；`SetRenderTargets` 只在选中的变体变了才重绑（`Rasterizer.cpp`、`OutputMerger.cpp`）。
- 深度偏移的单位：`DepthBias` 原样转 float，panfrost 对定点深度格式再乘 2（`pan_cmdstream.c`）。
- 深度偏移的开关：`DepthBias` 与 `SlopeScaledDepthBias` 任一非 0 时置 `offset_tri` 与 `offset_line`；两者都为 0 时不偏移，`DepthBiasClamp` 单独非 0 不算（`Rasterizer.cpp`）。
- 深度偏移只作用于三角形，按线框画的三角形同样作用，线与点图元不加 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13577-13578]。Valhall 的深度模板描述符只有一个 `depth_bias_enable`，不区分图元，panfrost 在每次绘制时按到达光栅化的图元（几何着色器、曲面细分之后）给出这一位（`pan_depth_bias.h` 的 `pan_depth_bias_enable`）：
  - 三角形：取 `offset_tri`。
  - 线与点：一律不开。真正的线、点图元按功能规范不加；线框与点填充展开出来的线与点由展开用的几何着色器按原三角形算好偏移、加在输出顶点的深度上（见下文"线框与点填充"），偏移只加一次。几何着色器模拟关着（`RK_GS=0`）时填充模式为 LINE 或 POINT 的三角形按实心画，仍是三角形，照 `offset_tri`。
  - 光栅状态不变、只换图元类别时，开关也可能变化，`panfrost_update_active_prim` 在开关变化时置 `PAN_DIRTY_ZS` 使深度模板描述符重发；`panfrost_gs_bound_draw` 与 `panfrost_tess_draw_pass` 的光栅遍前后也各置一次。
  - D3D9 前端只置 `offset_tri`，D3D10/11 前端另置 `offset_line`；panfrost 不看 `offset_line`、`offset_point`，两个前端的结果相同。

## 线框与点填充

填充模式为 LINE（D3D10/11 的 `D3D10_DDI_FILL_WIREFRAME`、D3D9 的 `D3DFILL_WIREFRAME`）或 POINT（D3D9 的 `D3DFILL_POINT`）、送光栅化的是三角形的绘制，panfrost 把每个三角形展开成线带 v0 v1 v2 v0 或三个点 v0、v1、v2 再光栅化（v10 的图元描述符没有填充模式字段）。两面的填充模式不同时按其中非实心的一种画两面，LINE 优先（`pan_sidefx.h` 的 `pan_polygon_fill_mode`；两个 D3D 前端两面总是同值）。下文的"线框"同时指两种填充模式。展开由一份几何着色器做（`pan_polygon_mode_gs.c`），按来源分两种：

- 多边形模式几何着色器（照 PanVK 的 `panvk_polygon_mode_gs.c`）：没有应用几何着色器时，输入是顶点着色器的输出（三角形，或带邻接的三角形只取第 0、2、4 个顶点）；细分输出三角形而几何槽为空或是只做流输出的对象时，输入是域着色器的输出，域的软件变体作几何链第一步（照 PanVK 的 `PANVK_PM_SOURCE_TES`）。
- 线框几何着色器（无参考，PanVK 与 asahi 都没有这一项）：应用几何着色器输出三角形带时，由它改写而来（`panfrost_gs_wireframe_nir`）。应用的程序照旧执行，`store_output` 改写进当前顶点的局部变量，每次 `EmitVertex` 推进两项历史，条带里凑满三个顶点就按条带的绕向取出这个三角形（第 k 个三角形 k 为奇数时前两个顶点对调），做与多边形模式几何着色器同一份展开；`CutVertex` 清零条带的顶点数。只留 `RasterizedStream` 那一条流。功能规范 15.13 节写明线框的三角形带与逐个画其中的三角形没有区别。

两种展开共用一份逐三角形的做法（`pm_emit_triangle_polygon`）：剔除、深度偏移与正反面都在着色器里按原三角形算；点填充原样搬来源写的点大小（PanVK 固定 1.0，因为它不报 `polygonModePointSize`），来源没写时取光栅化状态的 `point_size`；面积为 0 的三角形按背面处理（功能规范 15.11.1 节），只在剔除背面时不画。展开用的几何着色器按（来源，光栅化状态的键，输入图元，流）缓存在来源的 CSO 上（`pan_gs.c` 的 `panfrost_gs_polygon_mode_state`），无法创建时写原因并按实心画。

- 正反面：线与点的 `SV_IsFrontFace` 恒为正面，按线框画的三角形的线例外，按实心光栅化这个三角形时的朝向给（D3D11.3 功能规范 15.12 节）。硬件对线图元恒给正面，因此片段着色器读正反面时，几何着色器给每个输出顶点另写原三角形的朝向（固定槽 `VARYING_SLOT_FACE`，`pan_gs.h` 的 `PAN_POLYGON_FACING_SLOT`，正面 1、背面 0），这一笔的片段着色器按片元键的 `polygon_facing` 编一个改读这个槽的变体（`pan_tess.h` 的 `panfrost_nir_lower_fs_polygon_facing`）。片段着色器不读正反面时两侧一条指令都不加。槽号与做法同 PanVK。
- 顶点序：多边形模式几何着色器的输出按几何链读到的顶点序，三角形带的奇数号三角形（含图元重启之后的段）读到的是 poly 对调过的次序，与应用给出的次序相反。不按 PanVK 的对调标志换回：线带首尾相接，每个顶点都是一条边的起点和另一条边的终点，按 D3D11 的线光栅化规则覆盖的像素与方向无关；PanVK 在开发板上对照过两种次序，画出的图像相同 `[参考: mesa 树 src/panfrost/vulkan/panvk_polygon_mode_gs.c 的 line_strip_input_order 前的注释]`。
- 多视口：有向面积的符号与斜率深度偏移的屏幕空间斜率取 0 号视口的缩放（`nir_load_viewport_scale`）。各视口的宽高同号时朝向与视口无关；斜率偏移在各视口大小不同时按 0 号视口的缩放算，与按图元所在视口算有差别。PanVK 按第一个顶点的视口号取该视口的参数；gallium 的几何链没有逐视口的缩放可读。与 WARP 的对照方法见 testing.md。

### 一遍还是两遍

展开只给光栅化用：流输出与光栅化是两条互不影响的路（功能规范 14.7 节），流输出记的是展开之前的图元。展开那一遍因此不写流输出（展开用的几何着色器没有流输出声明），也不计管线统计。遍数由 `pan_sidefx.h` 的 `pan_wireframe_passes` 定：

| 情形 | 遍数 |
|---|---|
| 不是线框三角形 | 照常画 |
| 几何着色器模拟关着（`RK_GS=0`） | 按实心画，限次写 `panfrost: fill mode <LINE 或 POINT> not applied, triangles drawn solid: geometry shader emulation is off (RK_GS=0)` |
| 有流输出（顶点着色器的流输出、应用几何着色器带声明、几何槽里是只做流输出的对象），或应用几何着色器写外部内存，或应用几何着色器而管线统计查询进行中 | 两遍：捕获遍照常走几何链、只丢弃光栅化（`ctx->wireframe_capture`），写流输出、内存写与统计；光栅遍绑展开用的几何着色器画线，摘下管线统计查询 |
| 其余 | 一遍：只画展开的一遍 |

两遍时几何链之前的阶段（顶点、外壳、域）在两遍里各执行一次，它们写外部内存时写会多一次，限次写一行 `panfrost: wireframe draw with stream output, side effects or a statistics query drawn in two passes: the <阶段> memory writes run once in each pass`。线框几何着色器去掉了结果不被读的内存写，结果被读的原子留着、在两遍里各执行一次。推断依据：两遍各自的结果与一遍画出的结果在流输出、内存写、统计与像素上逐项相同，只有上面这两类写多一次。只有到达光栅化的三角形受填充模式影响（功能规范 15.13 节），输出线或点的几何着色器不在此列。

## 深度模板

- 字段对应：`DepthEnable` → `depth_enabled`，`DepthFunc` → `depth_func`，`StencilEnable` → 两个面的 `enabled`，两个面的比较函数与三个模板操作逐个对应（`OutputMerger.cpp`）。
- `depth_writemask = DepthEnable && DepthWriteMask`。D3D 关掉深度测试时也不写深度。
- 模板读写掩码两个面共用同一份。
- 一个 D3D 深度模板态最多建三份 CSO：原状态、关模板、关深度和模板。用不上的部分直接复用原句柄。
- 绑定时按当前深度模板视图选：

| 条件 | 交给驱动的 CSO |
|---|---|
| 没绑视图 | 关深度和模板 |
| 视图格式没有模板分量 | 关模板 |
| 其它 | 原状态 |

- 为什么在前端屏蔽：panfrost 不看帧缓冲有没有深度附件，`depth_func` 与 `depth_writemask` 直接进命令流。st/mesa 用同一口径：附件有深度位才开测试 [参考: mesa/src/mesa-26.0.8/src/mesa/state_tracker/st_atom_depth.c:85-101]。
- 模板参考值两个面同值（`OutputMerger.cpp`）。

## 混合

- 因子、运算与写掩码逐字段翻译成 gallium 的混合描述；方程在各目标之间的分配与 `IndependentBlendEnable` 见[多目标混合](../mrt-dual-source/design.md#多目标混合)。
- `MIN` 与 `MAX` 两种运算不看因子，四个因子一律给 ONE（`OutputMerger.cpp`）。
- `RenderTargetWriteMask` 直接作颜色写掩码；`AlphaToCoverageEnable` 直接给 `alpha_to_coverage`。
- 混合颜色与采样掩码在 `SetBlendState` 里一起设。
- 双源因子与 `max_rt` 见[多渲染目标与双源混合](../mrt-dual-source/design.md)。

## 采样器

- 采样器在 `Shader.cpp`，沿用上游 d3d10umd 前端。D3D 的立方体无缝过滤恒开；各向异性、比较过滤、LOD 钳制、边框色逐项对应。
- 1 位纹理过滤器未实现，记一行不支持，按普通过滤处理。
- 采样器按着色器阶段的槽位绑定，与常量缓冲同一条入口。

## 绑定的槽上限截断

绑定类入口是 void，回不了错；运行时的 D3D 接口按 `_In_range_` 约定只送每阶段的合法槽位与个数，这里的截断是防御。越界的个数没有槽可放：常量缓冲越过 13 会盖掉驱动自用的两个隐藏槽（14 是接口隐藏常量缓冲，15 是 rasterizer 采样数），采样器、资源视图与流输出目标会写出 `Device` 上的绑定表之外（发布构建里原来的断言不生效）。

| 入口 | 上限 | 落点 | 做法 |
|---|---|---|---|
| `SetShaderResources`（VS / PS / GS / CS 共用，外壳与域走同一函数） | 128（`MAX_SRV_SLOTS`） | `Device::sampler_views[阶段]` | 按起槽与上限截住个数，界内的照绑 |
| `SetSamplers`（同上） | 16（`MAX_SAMPLER_SLOTS`） | `Device::samplers[阶段]` | 同上 |
| `SetConstantBuffers`（10.x）与 `SetConstantBuffersRange`（11.x） | 14（`MAX_CB_SLOTS`） | pipe 的常量缓冲槽 | 同上；11.1 是运行时缺省选的接口，两代入口都截 |
| `SoSetTargets` | 4（`MAX_SO_SLOTS`） | `Device::so_targets[]` | 两步：先按上限截要绑的个数，再按剩下的槽位截紧跟其后要清的个数 |

- 上限取 SDK 头 d3d11.h 的 `COMMONSHADER_*_SLOT_COUNT` 与 `D3D11_SO_BUFFER_SLOT_COUNT`（4，与 `PIPE_MAX_SO_BUFFERS` 同值）`[SDK: um/d3d11.h:370、:408、:418、:959]`，常量在 `TessShaderPolicy.h`。
- 判定是纯函数 `CheckSlotRange`、`CheckSoTargets`（`TessShaderPolicy.h`，单测 `d3d10umd_tess_shader` 逐值核，见[测试](testing.md)），入口只写日志。
- 原因行写入口名、pipe 阶段名（流输出没有阶段）与收到的起点、个数、上限，每个入口一个限频计数（`d3d10umd_log_slot`：前 3 次全写，之后每 1024 次一行）。界内时一个字节都不多写，也没有这一行。
- 外壳与域的入口在 `Shader.cpp` 的另一处先按同一份上限截过一次；它们走进这几个公共函数时个数一定在界内，不重复写原因。

## 换绑与销毁

- 销毁状态对象时，把 `Device` 上指向它的指针清空。`SetRenderTargets` 之后不会再用已释放的对象选变体（`OutputMerger.cpp`、`Rasterizer.cpp`）。
- 变体只在另建过时才删，否则会重复删同一个 CSO。

## 依赖的原因

本模块没有划分微模块，六类状态的翻译与绑定共用 `State.h` 的 `Device` 与各入口文件，彼此之间不算依赖。

依赖 [panfrost 的 Windows 后端](../../gallium/panfrost-win/README.md)（`D3D-GAL-PANF`）的屏与 CSO：视口个数的上限取自屏幕能力，光栅化态、深度模板态、混合态与采样器最终要建成 panfrost 能用的 CSO。当屏与 CSO 还没有建起来时，`caps.max_viewports` 取不到，状态也绑不上驱动。因此本模块的截断与变体选择按该模块给出的屏与 CSO 做；缺了它，各类状态的绑定无法在开发板上验证。

对 [多渲染目标与双源混合](../mrt-dual-source/README.md)（`D3D-PIPE-MRT`）的依赖未确认：深度模板态与光栅化态的变体在 `SetRenderTargets` 之后按帧缓冲与视图选，帧缓冲由该模块组装。两者的代码同在前端，是否算依赖未确认。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 深度模板的屏蔽放在前端 | 当没绑深度附件却仍开深度测试时，tile 深度从 0 起、片元被 early-ZS 丢弃。因此按视图有没有深度附件在前端屏蔽，与 gallium 的惯例和 st/mesa 同口径一致；panfrost 的 blitter 会保存并恢复深度模板 CSO 指针 | 在 panfrost 里按帧缓冲屏蔽 | `pan_cmdstream.c` 不看深度附件；[参考: mesa/src/mesa-26.0.8/src/mesa/state_tracker/st_atom_depth.c:85-101] |
| 视口与裁剪框按屏幕能力截断，驱动存 16 组 | 前端按 `caps.max_viewports` 与 `PIPE_MAX_VIEWPORTS`（16）的较小值截断，0 个时不调驱动；驱动接受任意起始槽与 0～16 个，超出 16 个或起始槽越界的部分丢掉，不再断言。v10 且几何着色器模拟开着时报 16，其余报 1 | 让前端不受上限约束、直接把全部槽交给驱动 | `Rasterizer.cpp` 的 `clamp_viewport_count`；`pan_context.c` 的 set 入口；`pan_screen.c` 的 `caps.max_viewports` |
| 硬件裁剪框与深度夹取写所有活动视口的并集 | 硬件只有一组裁剪框与一组深度夹取；并集不会裁掉任何视口的图元。逐视口裁剪尚未接上，接上后由片元着色器按视口号判各视口自己的框 | 只写 0 号视口的框；放弃深度夹取 | `pan_cmdstream.c` 的 `panfrost_emit_viewport`；`pan_viewport_array.h` |
| 视口变换按号取值用批次里的视口数组加两个系统值 | 视口号是逐图元的值，0 号视口那组系统值不够用；记录 32 字节、两个半条各 16 字节，顶点程序一次读半条取三个分量，单视口时与原来那组系统值逐值相同 | 每个视口各写一组系统值（硬件只认一组）；在片元阶段反算视口 | `pan_cmdstream.c` 的 `panfrost_upload_viewport_array`；编译器的 `pan_nir_lower_viewport_index.c`；`pan_shader.c` 的 `panfrost_nir_lower_vs_viewport_sysvals`；`pan_viewport_array.h` |
| 写视口号的顶点程序先做输出到临时变量 | 应用写视口号的次序可能在写位置之后，按位置写出的那一刻取不到它；末尾拷贝时视口号一定已经算好 | 按位置写出的次序取视口号，取不到就退回 0 号视口 | `pan_shader.c` 的建状态入口；`pan_viewport_array.h` |
| 视口的深度范围不套 Vulkan 一侧的 37.7E-06 下限 | D3D 的视口把 z 映射到 `[MinDepth, MaxDepth]`，两者相等时整片图元落在同一个深度上是合法结果；套下限会改掉单视口时的取值，与"单视口逐值不变"冲突 | 照 PanVK 套下限 | `pan_viewport_array.h` 的 `pan_viewport_array_record`；[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_viewport_array.h:170-203] |
| 未绑的顶点缓冲槽指全零缓冲 | 当槽填静态 user 指针时，panfrost 发射顶点缓冲的断言失败。因此改指一块 4 KiB 全零缓冲，步长 0，D3D 读到 0 | 保留静态 user 指针 | `pan_cmdstream.c` 断言非 user 指针 |
| 光栅化态建两份，绑定时选 | 当建状态时还不知道会绑几个采样目标，单采样路径不多绑任何东西。因此建单采样与多重采样两份 CSO，绑定时按采样数选 | 绑定时按采样数重建状态 | `Rasterizer.cpp` |
| 输入布局推迟到绘制前提交 | 当绑输入布局时还不知道会配哪块顶点缓冲，步长无法确定。因此在绘制前按当前顶点缓冲补步长再一起提交 | 建布局时就定步长 | `Draw.cpp` |
| 绑定的个数按每阶段的槽上限截断，不只留断言 | 断言只在调试构建生效；发布构建里越界的个数会盖掉隐藏常量缓冲槽或写出 `Device` 上的绑定表。截断不改界内的绑定 | 只留断言；越界整批不绑 | SDK 头 d3d11.h 的 `_In_range_`、`COMMONSHADER_*_SLOT_COUNT` 与 `D3D11_SO_BUFFER_SLOT_COUNT`；`TessShaderPolicy.h` |
| 两代常量缓冲入口（`SetConstantBuffers` 与 `SetConstantBuffersRange`）都截 | 11.1 是运行时缺省选的接口；只截 10.x 那条路径时，11.1 的越界个数照样盖掉槽 14 与 15 | 只截 10.x 的一条 | `Shader.cpp` 的两个入口 |
| 流输出目标的两步截断放纯逻辑头（`CheckSoTargets`） | 绑与清不重叠也不留空：清的起槽是绑完的下一个槽。两步要能逐值单测，放进入口就只能靠日志验收 | 在入口里各算一遍 | `TessShaderPolicy.h` 的 `CheckSoTargets` |
