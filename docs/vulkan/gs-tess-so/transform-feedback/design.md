# 变换反馈的设计

本文件写变换反馈的绑定、偏移槽、Begin 与 End 的拷贝、每次绘制的截断与推进、流输出查询与按字节数绘制，以及设计选择。

- 文档号：`VK-GTS-XFB`。

Mali 没有变换反馈硬件。本项目照 Asahi 的做法：把顶点或几何着色器的输出当几何着色器的输出，由 poly 的 rast 段写进应用的缓冲，偏移由 pre-GS 段在 GPU 上推进 [参考: src/asahi/vulkan/hk_cmd_draw.c:1158-1188、:3886-3962]。

## 概述

流的图形状态里存三样东西：能力是否活动、四个绑定的地址与字节数、四个偏移槽的地址。

| 字段 | 谁写 | 谁读 |
|---|---|---|
| `active` | `vkCmdBeginTransformFeedbackEXT`、`vkCmdEndTransformFeedbackEXT` | 每次绘制填几何参数时 |
| `bufs[4].addr`、`.size` | `vkCmdBindTransformFeedbackBuffersEXT` | 每次绘制填几何参数时 |
| `offsets` | Begin 与 End 的计数缓冲拷贝（GPU 写） | pre-GS 读并推进；rast 读 pre-GS 写回的 `xfb_base` 与 `xfb_verts` |

rast 不读偏移槽：偏移在 pre-GS 里加到基址上，rast 只用写回的基址与顶点上限。

每个流输出绑定一个 `u32` 偏移槽，四个绑定共四个，放在命令缓冲内存里，第一次用到 Begin 或 End 时才分。放到命令缓冲内存而不是设备级的 heap 里，有三个理由：每个命令缓冲各一份，互不影响；地址在录制期就定下来，可以写进参数缓冲；它的读写与绘制的先后由同一条命令流保证。

布局与 Asahi 相近，字段名不同：本项目用 `gfx->xfb.bufs[]` 与 `gfx->xfb.offsets`，Asahi 用 `gfx->xfb` 与 `gfx->xfb_offsets`，便于以后对照排障 [参考: src/asahi/vulkan/hk_cmd_draw.c:3890-3899]。

## 依赖

- 依赖[几何着色器模拟](../geometry/README.md)（`VK-GTS-GEOM`）：流输出由它的 rast 段写、偏移由它的 pre-GS 段推进；没有应用几何着色器时还要它生成并绑定内部直通几何着色器。它完成之前本模块无法在开发板上验证。
- 依赖 Vulkan 命令执行（`VK-CMD`）：Begin 与 End 要往顶点/分块命令流里录装载与存储指令，并靠它的屏障等计算写完。
- 被管线统计查询（`VK-GTS-STATS`）与被测试程序 `vkgeom` 的 `-xfb` 组依赖：前者的多报告查询与可用位和流输出查询共用一套代码。

## VK-GTS-XFB-BIND 绑定、偏移槽与 Begin/End

### 触发条件

当应用调用 `vkCmdBindTransformFeedbackBuffersEXT`、`vkCmdBeginTransformFeedbackEXT` 或 `vkCmdEndTransformFeedbackEXT` 时。

### 绑定

`vkCmdBindTransformFeedbackBuffersEXT` 给每个绑定算两样东西：

1. 地址：`VkBuffer` 的设备地址加绑定时给的偏移。
2. 字节数：`pSizes[i]`；给 `VK_WHOLE_SIZE` 或 `pSizes` 为空时取 `VkBuffer` 大小减去偏移。再按 `VkBuffer` 的大小截断。

`poly_geometry_params.xfb_size` 是 32 位，公开的上限就是 `UINT32_MAX`，超出的部分截掉。

绑定缓冲计算出的范围非 0、但没有设备地址，或计数缓冲没有设备地址时，这一路按"写丢弃"处理。丢弃时 `xfb_skip_bad_buffer` 限次写一行英文日志（对象、绑定号、地址、大小）。绑定范围是 0 是应用合法的"不捕获"，不写日志。绑定缓冲与计数缓冲两类原因各记一个计数器：每类前 4 次、之后每 1024 次。

### Begin 与 End

Begin 把应用的计数缓冲读进偏移槽，没给的槽填 0（Vulkan 规定没给计数缓冲时按 0 字节偏移算）。End 把槽写回给了的计数缓冲，没给的不动。

Asahi 用一个计算内核（`libagx_copy_xfb_counters`）做这件事 [参考: src/asahi/vulkan/hk_cmd_draw.c:3886-3940]；libpan 没有这个内核，本项目改用命令流的装载与存储指令（`xfb_copy_word`、`xfb_copy_counters`）。槽只有四个，指令数固定且很少，不值得为它加一个内核。

三条次序要求：

- 装载的结果要进存储、地址寄存器要改写，因此每次装载后等一次 LS 记分板。
- Begin 的写在 pre-GS 读之前要让只读缓存失效。拷贝之后把 `gs_compute_unsynced` 置上，下一次派发前的屏障负责等计算与失效缓存。
- End 的读发生在 pre-GS 写之后：先补一次计算屏障（等这条命令流的全部 iter 槽、清 LSC、失效其它只读缓存），再读槽。

状态按命令缓冲记：执行次级命令缓冲时不继承主命令缓冲的变换反馈状态，因此应用要在需要写流输出的命令缓冲里自己 Begin 与 End。

### 屏障与子队列

顶点/分块子队列的阶段里包含 `VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT`，带这个阶段的屏障因此会生成等待。计算或传输写计数缓冲之后，顶点/分块子队列等它们。rast 写流输出缓冲之后，计算子队列等顶点/分块子队列。片段子队列按原有规则本来就在它之后。

`VK_ACCESS_TRANSFORM_FEEDBACK_*` 的读写也随这个阶段进入缓存维护的判断。设备侧之间不需要额外刷新：命令流的装载与存储走 LS 缓存，着色器的全局写走 LS 与 L2，二者与 L2 一致。End 之后由主机读计数缓冲时，按设备到主机的方向清 L2 与 LS 缓存。

## VK-GTS-XFB-DRAW 每次绘制的截断与推进

### 参数缓冲

绘制准备时，`gs_params_set_xfb` 把四个绑定与偏移槽填进 `poly_geometry_params`：

| 字段 | 填什么 |
|---|---|
| `xfb_base_original[i]` | 绑定的设备地址；没绑时填只读汇点 `PAN_SHADER_OOB_ADDRESS` |
| `xfb_size[i]` | 绑定的字节数；没绑时 0 |
| `xfb_offs_ptrs[i]` | 偏移槽的地址（`offsets + i × 4`） |

变换反馈没活动时这三项保持汇点：基址写丢弃、大小 0、偏移槽指向可写汇点。因此流水线带流输出信息、但应用没开始变换反馈时，绘制正常进行，一个顶点也不写。

填法与 Asahi 的 `hk_upload_geometry_params` 相同：四个缓冲都填，不看这次着色器写哪几路。poly 只按编译期定下的 `buffers_written` 遍历，多填的项不读。

### 流程

每次绘制的次序：

1. 软件顶点着色器把顶点输出写进顶点输出缓冲。`gl_Position` 写的是裁剪坐标，视口变换只在 rast 上做；写成窗口坐标时，几何着色器转写的位置就是像素坐标，见[排障](troubleshooting.md)。
2. 有数量未知的输出时，count 段写每个输入图元输出几个图元，前缀和就地求和。
3. pre-GS 一个线程：读偏移槽，算这次能写几个整图元，把上限写进 `xfb_verts`，再把偏移槽往里加上这次写掉的字节数。
4. 主 GS 写输出索引缓冲（动态形状）。
5. rast 的 IDVS 逐个输出顶点重新执行几何着色器，按 `xfb_verts` 判写不写，把顶点写进 `xfb_base`（基址加偏移）。

第 2～3 步由 poly 的 `xfb` 标志触发，与几何统计共用；只打开几何统计、没有流输出时这三段照发。

### 只写整图元

缓冲放不下一个整图元时，这个图元一个顶点也不写：pre-GS 按 `(缓冲大小 + 步长 - 输出末尾偏移 - 当前偏移) / (步长 × 每图元顶点数)` 算能写几个整图元（`src/poly/geometry.h` 的 `poly_xfb_buffer_prims_fit`），rast 按这个上限判每个顶点。依据：Vulkan 规范 "If there is less space remaining in any of the transform feedback buffers than the size of all of the vertex data for that primitive based on the XfbStride for that XfbBuffer then no vertex data of that primitive is recorded in any transform feedback buffer" [参考: ext-src/vulkan-docs/chapters/vertexpostproc.adoc:186-192]。

每图元顶点数是几何着色器输出图元的顶点数（点 1、线 2、三角形 3）。例外是未细分的补丁直送流输出（只来自 D3D12 前端，Vulkan 的补丁列表必须配细分）：内部直通几何着色器（`info.internal` 为真）把每块补丁的 N 个控制点按点依次发出，`poly_nir_lower_gs` 的 `xfb_patch_passthrough_vertices` 认出这种着色器后，pre-GS 按每图元 N 个顶点、每次调用 1 块补丁记账。缓冲放不下一整块补丁时这块一个控制点也不写，写入计数与需要计数都按补丁计（D3D11.3 功能规范 11.8.1.2 "only complete patches get written out; if there is not enough room to store a complete patch, it is discarded" [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:12399-12401]）。rast 写的位置不变，第 k 次调用的第 j 个控制点写在第 k × N + j 个顶点。应用的几何着色器以补丁为输入时照它的输出图元记账。其余拓扑的 pre-GS 与改前逐字相同。

fence 顶点与重启值、填充槽都不写：rast 先判顶点是否落在本调用真正发出的图元里，再判顶点号是否在上限内。这一条在 `src/poly` 里，本项目不另外处理。

### 只在位置段写一次

rast 编成 IDVS 的位置段与 varying 段，两段执行同一份程序。流输出的全局写只为位置段执行，varying 段被常量折掉；不做这一条，每个顶点会写两遍。gallium 的 `pan_gs.c` 用同样的判断。

### 计数缓冲

带流输出的绘制不需要清 count 缓冲。poly 规定"数量未知且带流输出"才用前缀和，而前缀和用的 count 缓冲是每绘制单独分的。直接绘制在命令缓冲内存里分。间接绘制从 heap 分，循环里每次绘制前 heap 清零。

没有流输出、只有几何统计时共用的那块 16 字节原子计数与流输出无关：带计数的间接绘制里它在循环各次之间累加，由统计那一张按绘制分开或清零。

### 没有几何着色器时

顶点着色器带流输出信息（SPIR-V 的 `XfbBuffer`、`XfbStride`、`Offset` 装饰）时，驱动在录制绘制时生成并绑定内部直通几何着色器。这个着色器把每个输入图元原样输出，于是流输出也走同一套 rast 写。绑定规则见[几何着色器模拟的直通几何着色器](../geometry/design.md#VK-GTS-GEOM-PASS%20直通几何着色器)。

顶点着色器的软件变体在编译期多编一份：下一阶段是几何着色器、或顶点着色器自身带流输出信息时都编（全部条件见[几何着色器模拟的设计](../geometry/design.md)的"绑定判据与软件变体判据是同一个算式"一节）。因此没有几何着色器也能把顶点改为在计算上执行。

直通几何着色器不算应用的几何着色器，几何统计不累加；带流输出时 count 与 pre-GS 照发，为的是截断与推进偏移。

顶点着色器不写位置时硬件变体没有二进制，绘制仍然经过直通几何着色器，见下文"只有顶点着色器、只写流输出时"。

直通几何着色器搬哪些输出，取顶点（或域）着色器软件变体的输出位（`panvk_passthrough_gs.h` 的 `panvk_internal_gs_source_outputs`）。理由：直通几何着色器读的是软件变体写进顶点输出缓冲的值；缓冲里每个输出的槽号是"输出位掩码里比它低的位数"，写的一侧与绘制时填的 `poly_vertex_params.outputs` 用的都是软件变体的输出位，键取同一份三处才一致。顶点着色器与域着色器两种源阶段用同一个函数生成并绑定（`csf/panvk_vX_cmd_gs_bind.c` 的 `bind_passthrough_gs_from`），流输出信息取着色器编译时存下的那一份，键里带着全部流输出项的位置与偏移。

### 捕获裁剪距离与剔除距离

着色器可以把 `gl_ClipDistance` 与 `gl_CullDistance` 放进带 `xfb_offset` 的输出块。rast 段按流输出表（`nir_xfb_info`）捕获：表里每一项写明缓冲、字节偏移、输出位置与分量掩码，rast 段取这个位置上选中的顶点输出，把掩码里的分量写进缓冲（`src/poly/nir/poly_nir_lower_gs.c`）。表里的位置因此必须是着色器实际写这个输出的位置。

两种距离的位置在编译途中变过一次：

1. Vulkan 的通用层先把剔除距离并进裁剪距离的数组，剔除距离排在裁剪距离后面，再收集流输出表 [参考: src/vulkan/runtime/vk_nir.c 的 `vk_spirv_to_nir`]。表里第 i 个剔除距离记在 `CLIP_DIST0 + (裁剪个数 + i) / 4` 的第 `(裁剪个数 + i) % 4` 个分量。
2. 驱动把剔除距离换回独立的槽：第 i 个剔除距离在 `CULL_DIST0 + i / 4` 的第 `i % 4` 个分量，裁剪距离留在 `CLIP_DIST0/1`（见[裁剪与剔除距离的设计](../../raster/clip-cull/design.md)的"两组独立 vec4 槽"）。

第 2 步同时改流输出表（`panvk_clip_cull.c` 的 `restore_merged_cull_xfb`）：剔除距离的各项换成 `CULL_DIST0/1` 上的位置与分量，字节偏移不变；换算后分在两个剔除槽的项拆成两项。裁剪距离、点大小与其它输出的项不变。

三处用这张表，都取改过之后的：

| 用表的地方 | 取哪一份 |
|---|---|
| 应用的几何着色器 | 几何着色器自己的 NIR 上的表，距离降低排在 poly 拆段之前 |
| 顶点着色器带流输出、没有几何着色器 | 着色器对象上存的副本，直通几何着色器按它建键 |
| 域着色器带流输出、没有几何着色器 | 同上 |

着色器对象上的副本在距离降低之后才拷（`panvk_vX_shader_variants.c` 的 `panvk_shader_save_xfb_info`，顶点着色器与域着色器共用）。在距离降低之前拷，副本里剔除距离仍指向 `CLIP_DIST` 槽：只捕获剔除距离时这两个槽没有输出，同时捕获两种距离时读到的是裁剪距离那个槽里没有写过的分量，流输出缓冲里的剔除距离都是 0。

直通几何着色器对两组槽分别处理：`CLIP_DIST0/1` 与 `CULL_DIST0/1` 都在软件变体的输出位里，四个槽逐分量原样复制到同名输出。

### 不写位置时

流输出不要求着色器写 `gl_Position`：只写带 `xfb_offset` 的输出块的顶点着色器或几何着色器是合法的。这时没有图元可画，但捕获仍要写，而捕获是 rast 段写的。带流输出的几何着色器（应用的，或直通几何着色器）不写位置时 rast 段因此照发，判据是 `panvk_cmd_gs_params.h` 的 `panvk_gs_rast_needed`：

| 最后一个光栅化前阶段写位置 | 几何着色器带流输出信息 | rast 段 | 全屏屏障绘制 |
|---|---|---|---|
| 是 | 任意 | 发 | 不发 |
| 否 | 是 | 发 | 发 |
| 否 | 否 | 不发 | 发 |

不写位置时直通几何着色器给每个输出顶点补 NaN 位置，光栅化器不产生图元；全屏屏障绘制让帧缓冲保持清屏色，理由见[不写位置的顶点阶段](../vs-side-effects/design.md#不写位置的顶点阶段)。间接绘制不判这一条，rast 段总是发。

设 `RK_VK_TESS_DIAG=1` 时，这种绘制每次写一行 `panvk: xfb diag:`（前 16 次，之后每 1024 次一行），写命令缓冲、几何着色器是直通还是应用的、输入图元数、rast 段的索引数与实例数、变换反馈是否活动。

### 只有顶点着色器、只写流输出时

顶点着色器只写带 `xfb_offset` 的输出块、不写 `gl_Position`，管线里没有几何着色器，也可以没有片元着色器。CTS `dEQP-VK.transform_feedback.fuzz.*.vertex` 与 `random_vertex.*` 两组全是这种形状：点列表，`vkCmdDraw` 画 1 个顶点 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/transform_feedback/vktTransformFeedbackFuzzLayoutCase.cpp:1621-1653、:1835]。

这种着色器的两个变体不一样：

| 变体 | 二进制 | 理由 |
|---|---|---|
| 硬件变体（IDVS） | 空，着色器程序描述符不分配 | 后端在位置段为空时连 varying 段也不编 [参考: src/panfrost/compiler/bifrost/bifrost_compile.c 的 `bi_compile_variant`] |
| 软件变体（计算） | 非空 | 把输出块写进顶点输出缓冲 |

绘制入口（`csf/panvk_vX_cmd_draw.c` 的 `panvk_cmd_draw` 与 `panvk_cmd_draw_gs_indirect`）在硬件顶点阶段没有二进制时跳过整次绘制，判据是 `panvk_cmd_gs_params.h` 的 `panvk_draw_skip_without_vs`。它有三个输入，只有三项都为假才跳过：

| 输入 | 含义 | 为真时不跳过的理由 |
|---|---|---|
| `vs_hw_has_binary` | 硬件顶点阶段（有细分时是域着色器的硬件变体）有二进制 | 有图元可画 |
| `app_gs_bound` | 应用绑了几何着色器 | 图元由几何着色器生成，不用硬件顶点变体 |
| `sw_xfb_capture` | 最后一个光栅化前阶段带流输出信息，并且它的软件变体有二进制 | 捕获由软件变体与直通几何着色器的 rast 段完成，不用硬件顶点变体 |

第三项为真时，绘制接着绑直通几何着色器、走几何链：软件变体写顶点输出缓冲，count、前缀和与 pre-GS 算截断并推进偏移，rast 段照上一节的规则发出并把输出块写进应用的缓冲，最后补一次全屏屏障绘制。

元操作的绘制不绑直通几何着色器，第三项恒为假。

### 跳过与丢弃的日志

直接绘制与带几何着色器的间接绘制，每一条提前返回都限次写一行英文日志（每种原因前 4 次，之后每 1024 次一行）：

| 行首 | 级别 | 什么时候写 | 写什么 |
|---|---|---|---|
| `panvk: draw on command buffer … skipped: the hardware variant of the … shader has no binary` | info | 按 `panvk_draw_skip_without_vs` 跳过，着色器不带流输出 | 命令缓冲、阶段、顶点数、实例数 |
| `panvk: draw on command buffer … skipped: the … shader has N transform feedback output(s) but its software variant has no binary` | warning | 着色器带流输出信息而软件变体没有二进制 | 命令缓冲、阶段、流输出项数、软件变体字节数、顶点数、实例数 |
| `panvk: draw on command buffer … dropped: … could not be set up` | warning | 参数缓冲、绘制状态或派发链的某一步失败 | 命令缓冲、哪一步、`VkResult`、顶点数、实例数、索引大小 |

第一行是规范允许的结果：不写位置、也不捕获流输出的绘制没有可画的。后两行是驱动的问题。

### 流输出的写记录

环境变量 `RK_GS_XFB_TRACE`（设了且不是 `0`）打开流输出的写记录。只有 PanVK 读这个变量；rast 段写记录的代码在 poly 的 `poly_nir_lower_gs.c`（`write_xfb_trace`），gallium 的 D3D 驱动不打开它，也不读回。打开后：

1. 进程内第一次编几何着色器时写一行 `panvk: RK_GS_XFB_TRACE=…` 确认开关已读到。
2. 带流输出的几何着色器（应用的，或直通几何着色器）的 rast 段多编一段：每次尝试写流输出，不论写没写成，都往记录缓冲里留一条 20 个字的记录。
3. 变换反馈活动时的每次绘制在命令缓冲内存里分一块记录缓冲（192 条记录，覆盖 rast 顶点号 0～15），地址填进 `poly_geometry_params.xfb_trace`。进程内前 16 次这样的绘制记录，之后每 1024 次一次；每个命令缓冲最多 8 次。不记录的绘制把这个字段指向只读汇点、条数填 0：rast 段无条件读记录缓冲头里的绘制序号，地址必须可读。
4. 命令缓冲重置或销毁时读回并写日志（`csf/panvk_vX_cmd_gs_trace.c` 的 `cmd_xfb_trace_flush`）。这时命令缓冲不在执行中，记录已经写完。

每次绘制先写一行汇总，行首 `panvk: xfb trace #N: command buffer`：

| 字段 | 含义 |
|---|---|
| `xfb_base_original`、`xfb_size` | 驱动填给 pre-GS 的四个绑定的地址与字节数；没绑的是只读汇点 `0x8000000000000000` 与 0 |
| `xfb_verts`、`xfb_base` | pre-GS 写回的每条流的顶点上限、每个绑定加了偏移的基址 |
| `record(s)` | rast 段留下的记录条数 |
| `blocked by the live-vertex check` | 其中因顶点不属于本次调用发出的图元而被挡的条数 |
| `beyond xfb_verts` | 其中顶点号不小于顶点上限、被截断的条数 |

之后每条记录一行（最多 16 行）：写到第几个顶点、输出位置（`VARYING_SLOT_*` 的编号）、缓冲号、`accepted`、`blocked` 与要写的四个字（十六进制）。同一个 rast 顶点上，位置、0 号一般输出与其余输出各留一条；其余输出共用一条，只留最后写的那一个。

读法：

| 现象 | 结论 |
|---|---|
| 没有 `panvk: xfb trace` 行 | 这次绘制没有走几何链，或变换反馈没活动；看同一命令缓冲有没有 `skipped` 或 `dropped` 行 |
| 汇总行写 0 条记录 | rast 段没有为这次绘制执行流输出写：命令缓冲没有提交、rast 段没有发，或派发链停在它之前 |
| 有记录，`accepted 0` | 被截断：看汇总行的 `xfb_verts` 与 `xfb_size` |
| 有记录，`blocked 1` | 被 live 条件挡掉：顶点不在本次调用发出的图元里，或图元号、实例号越出网格 |
| 有记录，`accepted 1`、`blocked 0`，值是 0 | 写了，但顶点输出缓冲里读到的就是 0：查软件变体写的槽与直通几何着色器读的槽 |
| 有记录，`accepted 1`、`blocked 0`，值正确 | 已经写进 `xfb_base` 加偏移的地址；读回不对时查绑定的地址与缓存维护 |

开关关着时编出的程序与没有这套记录时相同，参数缓冲里的两个字段不被读。打开开关编出的着色器带着记录写，不要把这时保存的管线缓存交给不开开关的进程。

### provoking vertex 与光栅化流号

流输出的位置按 provoking vertex 的次序算，多流时 rast 只保留光栅化流号的顶点。两个值都按绘制从动态状态打包进推常量：

| sysval | 取值 |
|---|---|
| `rast.provoking_last` | `provokingVertexMode` 为 `VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT` 时 1，否则 0 |
| `rast.rasterization_stream` | `VkPipelineRasterizationStreamCreateInfoEXT` 的 `rasterizationStream` |

两个字段的填法在 `csf/panvk_vX_cmd_draw.c` 的绘制准备里；poly 一侧的读取在 `poly_nir_lower_gs.c`。

## VK-GTS-XFB-QUERY 流输出查询与按字节数绘制

### 流输出查询

`VK_QUERY_TYPE_TRANSFORM_FEEDBACK_STREAM_EXT` 的每条结果占两个 64 位报告：先写进缓冲的图元数，再需要的图元数 [参考: src/asahi/vulkan/hk_query_pool.c:58-60]。查询按流号区分，`vkCmdBeginQueryIndexedEXT` 的 `index` 就是流号；图元生成查询的 `index` 同样是流号，其它查询类型的 `index` 按规范必须是 0。

计数由 poly 的 pre-GS 写：`poly_geometry_params.xfb_prims_generated_counter[i]` 累加实际写进缓冲的图元数，`prims_generated_counter[i]` 累加需要的图元数，两者都是 32 位累加。报告是 64 位，poly 只写低半部分，上半部分由 Begin 清零。

绘制时两个地址这样填：

| 字段 | 填什么 |
|---|---|
| `xfb_prims_generated_counter[i]` | 报告地址 + 0，即写入的图元数 |
| `prims_generated_counter[i]` | 报告地址 + 8，即需要的图元数 |
| 没开查询的流 | 可写汇点，谁都不读 |

填法照 Asahi 的 `hk_upload_geometry_params`，在 `csf/panvk_vX_cmd_gs.c` 的 `gs_params_set_xfb_queries` 里 [参考: src/asahi/vulkan/hk_cmd_draw.c:1172-1185]。

`prims_generated_counter[i]` 还有一个读者：应用绑了几何着色器时，图元生成查询（`VK_QUERY_TYPE_PRIMITIVES_GENERATED_EXT`）读的也是这个流生成的图元数。同一个流上两种查询都开着时，这个字段指向命令缓冲内存里的计数槽，派发链末尾再由计数内核把槽里的数加到两份报告上，原因是 pre-GS 只往一个地址上加；只开流输出查询时仍按上表直接指向报告。接法是纯函数 `panvk_gs_prims_counter_plan`（`panvk_cmd_gs_params.h`），说明见[管线统计查询的设计](../pipeline-stats/design.md)的"图元生成查询"。`xfb_prims_generated_counter[i]` 只有流输出查询读，不经槽。

Begin 与 End 的次序：

1. Begin（`panvk_cmd_begin_xfb_query`）把报告地址记到图形状态的流号下，并在顶点/分块命令流上把两个报告清零。
2. 绘制时几何参数指向报告，pre-GS 累加两个计数。
3. End（`panvk_cmd_end_xfb_query`）先补一次计算屏障（等全部 iter 槽、清 LSC、失效只读缓存），再刷缓存、把可用位写成 1。这段收尾与图元生成查询共用（`panvk_cmd_end_vt_counter_query`）。

Begin 不用再等之前的计算：同一个流的上一条查询在 End 里等过全部 iter 槽，报告不会还在被写。

"需要的图元数"在变换反馈没活动时也累加；只有"写入的图元数"要求变换反馈活动、并且这一路的缓冲绑了范围非 0 的绑定。因此应用可以在没开始变换反馈时开查询，结果里写入数是 0。

CPU 读回（`vkGetQueryPoolResults`）与复制（`vkCmdCopyQueryPoolResults`）都按两个报告写两个值；带可用位的读取把可用位放在第三个结果槽。

### 按字节数绘制

`vkCmdDrawIndirectByteCountEXT` 的顶点数不来自绘制命令，按计数缓冲里的字节数算：

```
顶点数 = floor(max(0, 计数 - counterOffset) / vertexStride)
```

Asahi 的 Vulkan 驱动没有实现这一项，报 `transformFeedbackDraw = false` [参考: src/asahi/vulkan/hk_cmd_draw.c:3856-3863]。本项目用 libpan 的内核 `panlib_xfb_draw_byte_count` 在 GPU 上算，写成一份 `VkDrawIndirectCommand`（`firstVertex` 为 0，`firstInstance` 用应用的取值），再走普通的间接绘制路径：

1. 在命令缓冲内存里分 5 个字，即 `poly_indirect_draw` 的大小。内核只写前 4 个，第 5 个保持 0。
2. 内核经 `precomp_vt` 发在顶点/分块命令流上，一个工作组一个线程。
3. 发完补一次计算屏障：后面的绘制由命令流从这份绘制命令装寄存器，不等会读到旧值。
4. 按一次间接绘制交给原来的间接绘制路径。绑定了几何着色器时由 setup 内核读这份绘制命令，没有时由命令流装 IDVS 寄存器。

计数缓冲没有设备地址时丢弃这次绘制。丢弃时限次写一行英文日志，写对象（命令缓冲）、字段（计数缓冲偏移）与次数。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 偏移槽放命令缓冲内存 | 每个命令缓冲一份；地址录制期已知；与绘制的先后由同一条命令流保证 | 放设备级内存：两个命令缓冲会互相覆盖 | `panvk_cmd_draw.h` |
| Begin 与 End 用命令流读写 | libpan 没有拷贝内核，加一个只运行四个线程的内核不划算 | 新写一个 libpan 内核（要重出预编译产物） | `csf/panvk_vX_cmd_gs.c` |
| 偏移在 GPU 上推进 | 间接绘制与带计数的间接绘制的数量 CPU 不知道 | CPU 推进偏移（gallium 的做法）：无法取得数量 | `src/poly/cl/geometry.cl` |
| 没有应用几何着色器时绑直通几何着色器 | 流输出要 rast 才写得出，rast 又要按几何着色器编 | 顶点着色器另编一份直接写流输出的程序：偏移要在 GPU 上推进，做不到 | `csf/panvk_vX_cmd_gs.c` |
| 没绑的缓冲按只读汇点处理 | 页错误比丢写严重；规范允许没绑的流不捕获，按只读汇点丢弃、不写日志 | 照 Asahi 填地址 0：地址 0 的写是页错误 | `csf/panvk_vX_cmd_gs.c` |
| 每次绘制都填四个流输出字段 | 与 Asahi 一致，poly 只读编译期用到的项 | 只填这次着色器写的那几路：要按流掩码分支，收益为零 | [参考: src/asahi/vulkan/hk_cmd_draw.c:1158-1172] |
| 查询计数器复用几何参数 | pre-GS 已经在写同一条流上的计数，参数缓冲每绘制重填一次，不另加派发 | 单独的内核读计数缓冲再写查询：多一次派发与两次同步 | `csf/panvk_vX_cmd_gs.c` |
| 按字节数绘制用预编译内核算顶点数 | 计数缓冲的值可能来自上一次变换反馈，只有 GPU 知道 | CPU 读计数缓冲：要等 GPU 写完，打断录制 | `csf/panvk_vX_cmd_draw.c` |

## 限制

- 流输出查询的两个计数器、偏移槽都是 32 位。`maxTransformFeedbackBufferSize` 报 `UINT32_MAX`，超过部分截掉；单条查询的图元数超过 2^32 会绕回。
- `firstInstance` 走原有绘制路径的 base instance（软件顶点着色器读 sysval，非几何路径由命令流装 `INSTANCE_OFFSET`）。
- `transformFeedbackPreservesProvokingVertex` 报 `false`：本实现按每个绘制的 provoking vertex 模式算流输出位置，但没有开发板对照结果，先不承诺。CTS 里带变换反馈、又改 provoking vertex 模式的用例因此记"不支持"跳过 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/rasterization/vktRasterizationProvokingVertexTests.cpp:217-218]。
- 与多视图渲染通道同用是规范禁止的组合。
- 状态按命令缓冲记。执行次级命令缓冲时不继承主命令缓冲的变换反馈状态，因此应用要在需要写流输出的命令缓冲里自己 Begin 与 End。主命令缓冲执行完次级命令缓冲后，图形状态按规范作废（除渲染通道状态），这与 Asahi 相同。
- 四个流输出绑定的字节数按 32 位记，超过 `UINT32_MAX` 的部分截掉。

## 术语

| 术语 | 含义 |
|---|---|
| 偏移槽 | 命令缓冲里每个流输出绑定一个 `u32`，记这个绑定已写的字节数 |
| 计数缓冲 | 应用绑定的 `VkBuffer`，Begin 时读、End 时写，值就是偏移槽的内容 |
| 报告 | 查询池里每条结果的一项，8 字节；流输出查询每条有两个 |
| 按字节数绘制 | `vkCmdDrawIndirectByteCountEXT`：按计数缓冲的字节数算顶点数再画 |
| pre-GS | poly 的一段计算程序，算截断、推进偏移、累加统计与流输出计数 |
| rast | poly 的一段程序，作硬件顶点着色器逐个输出顶点重新执行几何着色器 |
| 直通几何着色器 | 驱动内部生成的几何着色器，把每个输入图元原样输出 |
| poly | mesa 的 `src/poly`，从 Asahi 抽出的几何着色器与细分的计算模拟库 |
