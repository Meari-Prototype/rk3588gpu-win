# 渲染通道推断的设计

本文件写渲染通道推断（`D12-RT-PASS`）的设计：前端的推断规则（通道状态、开与结束的时机、渲染参数的计算、整视图清除的待清表），PanVK 一侧的动态渲染入口与参数核对，以及后端表"绘制"一节的渲染参数换算。

## 概述

D3D12 的常用路径没有渲染通道。应用的命令列表把状态设置、清除、绘制与拷贝按任意次序录在一起：渲染目标与深度模板由 `OMSetRenderTargets` 绑定，清除与绘制各自是独立的命令。12_x 另有显式的渲染通道接口（`BeginRenderPass` 与 `EndRenderPass`），它由[渲染通道接口](../../cmd-12x/render-pass-ddi/README.md)（`D12-X12-RPASS`）处理，与本模块共用同一份通道状态与绑定快照：显式通道在入口处开，中途被屏障等断开之后的重开按本模块的推断规则做。

PanVK 在分块渲染 GPU 上画到附件时走渲染通道：通道内的绘制省去每次绘制的预载与写回带宽，通道由 Vulkan 1.3 动态渲染的 `vkCmdBeginRendering` 与 `vkCmdEndRendering` 括起（PanVK 报告 `KHR_dynamic_rendering`）。因此 D3D12 前端要推断：什么时候开通道、开在哪些附件上、加载与存储用什么方式、什么时候结束；推断出的结果经后端表的"绘制"一节交给 PanVK 一侧。

## 前端

前端实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_pass.c`（声明与通道状态在同目录 `d3d12_cmd_pass.h`），通道状态内嵌在命令列表对象里。通道状态记五项：通道开着与否、开通道时的附件快照、待清表、已交给后端的强制采样数、当前通道里是否已经绘制过。附件快照与渲染目标绑定快照是同一结构（`d3d12_cmd_rt.h` 的 `struct d3d12_cmd_rt_targets`），按需堆分配——首次开通道时分配（多数只做计算的列表不付这一份），复位清内容不释放，销毁释放；通道开着时快照非空，比较与取附件都从它来。待清表见下面的"待清"。

### 开与结束的时机

| 时机 | 行为 |
|---|---|
| 绘制一侧的开通道请求 | 绘制前按当前的绑定快照（[渲染目标绑定](../rt-binding/design.md)）开通道：绑定与快照相同就不动；不同先结束再按当前绑定开；没开直接开。开通道前并入待清（下面的"待清"） |
| 显式通道 | `pfnBeginRenderPass` 先经公共解析结束开着的推断通道并兑现待清，再按应用的开始与结束访问开通道；`pfnEndRenderPass` 结束它并解析。规则见[渲染通道接口的设计](../../cmd-12x/render-pass-ddi/design.md) |
| 公共解析与关闭 | 拷贝、屏障、派发、立即写入、时间戳等写入命令缓冲的录制入口经 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_recording_target` 与 `d3d12_cmd_list_dispatch_target` 取设备与命令缓冲，两个解析在返回真之前结束开着的通道并兑现全部待清——这些命令不能落在通道里，被清的子资源要被它们读或写时清除必须已经落在前面。`pfnCloseCommandList` 在录全屏障之前结束开着的通道并兑现待清（屏障让之前的写对后面的命令可见）；出错态的关闭仍结束开着的通道，但不再兑现待清（待清丢掉） |
| 复位与销毁 | 复位把通道视为已关（新命令缓冲里没有通道），快照清内容不释放，待清只清个数不释放（旧录制已在关闭时兑现或随出错态作废）；销毁释放快照与待清表 |

只存状态的入口（根参数十六项、设渲染目标、设堆、设管线状态）不经公共解析，也不结束通道：它们不影响当前命令缓冲里开着的通道，设渲染目标只改下一次开通道请求按哪个绑定比较。

经后端表 `cmd_begin_rendering` 开通道的调用不止 `d3d12_cmd_pass_open_for_binding` 一处：视图实例化的绘制经它的掩码版本 `d3d12_cmd_pass_open_for_binding_mask`（原入口是掩码 0 的包装），显式通道经 `d3d12_cmd_pass_open_explicit`；另有直接调后端的两处：清除入口的 `rt_clear_begin_pass`（`d3d12_cmd_rt.c`，两种清除与丢弃开的小通道）与待清兑现的 `cmd_pass_pending_execute`（`d3d12_cmd_pass.c`，兑现一项待清）。遮挡查询的"通道已开"钩子挂在 `d3d12_cmd_pass_open_for_binding_mask` 的两个出口与 `d3d12_cmd_pass_open_explicit` 各一次。两处清除小通道不挂：清除小通道里没有经过深度模板测试的样本，遮挡计数不受影响；挂上时每次清除多开一段、多占命令池一个查询槽、汇集时多复制一次，而这一段的计数恒为 0。两处都经 `d3d12_cmd_pass_end` 结束，"通道将关"钩子仍然生效。限制：这两处以后改成在通道里录绘制（例如以绘制实现清除）时，必须同样挂"通道已开"钩子。规则见[遮挡查询的设计](../../queries-indirect/occlusion/design.md)的"两处清除小通道不挂钩子"。"通道将关"的钩子有两个使用方，次序固定：先是流输出的 `d3d12_cmd_so_pass_close`（变换反馈在这里结束、写回计数缓冲），再是遮挡查询的 `d3d12_cmd_query_pass_close`（已开始的段在这里结束）；两者都在后端结束通道之前，任一失败时通道保持开着。规则见[流输出的设计](../../gs-tess-so/stream-output/design.md)的"变换反馈的开始与结束"。

### 通道结束后的附件写入屏障

每个渲染通道经后端结束之后，`d3d12_cmd_pass_end` 立刻按结束的通道的附件快照录一条全局内存屏障（后端表的 `cmd_barrier`），再交还调用方。各入口开的通道（绘制一侧、显式通道、两种清除的小通道、待清的兑现）都经 `d3d12_cmd_pass_end` 结束，因此每两个相邻通道之间都有这条屏障。

| 结束的通道的附件 | 源阶段与访问 | 目的阶段与访问 |
|---|---|---|
| 有颜色附件（颜色槽里有非空视图） | `COLOR_ATTACHMENT_OUTPUT`，`COLOR_ATTACHMENT_WRITE` | `COLOR_ATTACHMENT_OUTPUT`，`COLOR_ATTACHMENT_READ` 与 `COLOR_ATTACHMENT_WRITE` |
| 有深度模板附件 | `EARLY_FRAGMENT_TESTS` 与 `LATE_FRAGMENT_TESTS`，`DEPTH_STENCIL_ATTACHMENT_WRITE` | 同两个阶段，`DEPTH_STENCIL_ATTACHMENT_READ` 与 `DEPTH_STENCIL_ATTACHMENT_WRITE` |
| 两者都有 | 两行按位或 | 两行按位或 |
| 都没有（无附件通道） | 不录 | 不录 |

原因：D3D12 里同一个渲染目标或深度模板视图上先后的清除与绘制按录制次序生效，应用不插屏障；Vulkan 的两个渲染通道之间没有这种隐含次序。PanVK 在 CSF 上把每个通道的分块作业排进同一条片元队列，后一个作业不等前一个完成，只有屏障让片元队列等待自己之前的作业（mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` 的 `collect_cs_deps`：源与目的都含片元阶段时等待片元队列的全部迭代记分板）。没有这条屏障时，后一个通道以 `LOAD` 预载的附件可能读到前一个通道还没有写回的内容。开发板实测：D3D9On12 先以带整幅矩形的 `ClearDepthStencilView` 清深度（开 `LOAD` 的小通道清后结束），紧接着按同一深度模板视图绘制，两者之间应用没有屏障，深度测试按清除之前的深度判定，红、绿两个三角形都没有写出。屏障的阶段与访问掩码取自 vkd3d-proton 在分块 GPU（含 PanVK）上每个渲染通道结束后的屏障 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:3656-3700]（`d3d12_command_list_sync_tiler_renderpass_writes`）；按驱动号打开这一项的名单含 `VK_DRIVER_ID_MESA_PANVK` [参考: ext-src/vkd3d-proton/libs/vkd3d/device_workarounds.c:1230-1245]。

与 vkd3d-proton 不同之处有两条：

- 本驱动的屏障不带 `VK_DEPENDENCY_BY_REGION_BIT`：后端表的 `cmd_barrier` 只交四个掩码，不交依赖标志。PanVK 只在通道开着时按这个标志改用帧缓冲屏障（`collect_cs_deps` 判 `cmdbuf->state.gfx.render.tiler`），这条屏障录在通道结束之后，带不带这个标志结果相同 `[推断]`。
- 本驱动没有 resolve 一支：vkd3d-proton 在通道带深度或模板的 resolve 时把颜色输出阶段也加进屏障；本驱动开的通道不带 resolve，解析由显式通道结束时单独录制，规则见[渲染通道接口的设计](../../cmd-12x/render-pass-ddi/design.md)。

性能影响：每个有附件的通道结束后，片元队列都要等它之前的全部作业完成（PanVK 对片元阶段到片元阶段的依赖等待全部迭代记分板）；目的访问含颜色与深度模板的读，PanVK 还会让只读 L1 缓存失效一次（mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` 的 `add_memory_dependency`）。一帧里渲染通道多的应用，相邻通道的片元作业因此串行执行，不再重叠。vkd3d-proton 在同一位置的注释写明了改进方向：有了正确的渲染通道挂起与恢复（suspend/resume）之后，分块 GPU 上也可以省掉这条屏障 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6135]。

屏障失败按后端失败处理（列表进入出错态并报一次），此时通道已经结束、记为已关，强制采样数仍然归 0，`d3d12_cmd_pass_end` 回假。

### 渲染参数的计算

开通道的渲染参数从绑定快照计算，经后端表的 `cmd_begin_rendering` 交下去（换算见下面的"后端表与转接"）：

| 项 | 取值 | 理由 |
|---|---|---|
| 颜色附件 | 按 `OMSetRenderTargets` 的槽位排列，个数是绑定快照的槽位数；空槽的视图为空、照占一个附件位 | D3D12 的槽位即附件位，空槽传空视图由 PanVK 一侧收下 |
| 加载与存储 | 加载一律 `LOAD`，存储一律 `STORE`（存储不经参数交，换算写定）；并入待清的颜色槽与深度模板面改为 `LOAD_OP_CLEAR` 并带该附件的清除值（见"待清"） | `LOAD` 不用清除值，清除值字段写 0；并入的清除随开通道一次完成 |
| 深度与模板 | 按 DSV 格式的平面挂：两平面的格式（R24G8 与 R32G8X24 两族）两面都挂，单平面的格式只挂深度一面；只读标志是 DSV 记录里的原值（0x1 只读深度、0x2 只读模板） | 与纹理一节 DSV 视图的 aspect 同一规则（视图的 aspect 按视图格式的平面数），挂载的面不超出视图的 aspect；格式没有的面挂上就是无效的渲染信息 |
| 渲染区域 | 非空附件（颜色槽与深度模板槽）该 mip 尺寸的最小值，起点 0；没有非空附件时取设备的帧缓冲上限（16384×16384） | 照 vkd3d-proton 的帧缓冲尺寸算法（`libs/vkd3d/command.c` 的 `d3d12_command_list_recompute_fb_size`：从设备上限起逐附件取最小）；空槽不参与，避免一次空槽绑定把区域缩成 0 |
| 层数 | 非空附件层数的最小值。没有附件时，绘制一侧开的通道按绑定的管线取：管线写层号（最后一个光栅前阶段输出 `SV_RenderTargetArrayIndex`）或带视图实例化时取设备上限（256），否则取 1。显式通道同一规则：`BeginRenderPass` 处按不写层号开（1 层），之后的绘制按管线结束再开。不带管线的开通道请求没有附件时取设备上限，由下一次绘制按管线纠正 | 有附件时照 vkd3d-proton（`maxFramebufferLayers` 起逐附件取最小）；没有附件时与 vkd3d-proton 不同，见下面的"无附件通道的层数" |
| 视图掩码 | 推断的通道为 0（单视图）；视图实例化的绘制按有效层掩码重开通道，掩码非 0 时层数由掩码决定，`layerCount` 不读 | 多视图通道的规则见[视图实例化的设计](../../cmd-12x/view-instancing/design.md) |

设备的帧缓冲上限按常量取（`d3d12_cmd_pass.h` 的 `D3D12_CMD_PASS_FB_MAX_EXTENT` 与 `D3D12_CMD_PASS_FB_MAX_LAYERS`）：PanVK 一侧的取值是编译期常量（`src/panfrost/vulkan/panvk_vX_physical_device.c` 的 `maxFramebufferWidth` 与 `maxFramebufferHeight` 为 `1 << 14`、`maxFramebufferLayers` 为 256），前端经后端表取不到运行时上限，按同值定义；两侧之一改动时同步改这两个常量。

### 无附件通道的层数

vkd3d-proton 在没有附件时把渲染区域与层数都取设备上限 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:15176-15200]。本驱动的渲染区域照它取上限，层数改为按绑定的管线取（`d3d12_cmd_pass.h` 的 `d3d12_cmd_pass_draw_layer_count`）：

| 绑定的管线 | 通道层数 |
|---|---|
| 不写层号，也不带视图实例化 | 1 |
| 最后一个光栅前阶段（几何段，否则域段，否则顶点段）的输出签名里有 `SV_RenderTargetArrayIndex` | 256 |
| 带视图实例化（摘要的 `view_count` 非 0） | 256 |

- 管线是否写层号取图形管线状态摘要的 `writes_layer`（`d3d12_pipeline_gfx.h`），建立时按最后一个光栅前阶段的输出签名副本判定（`SystemValue` 为 4，`D3D10_SB_NAME_RENDER_TARGET_ARRAY_INDEX`）。
- 开着的无附件通道的层数与这一次绘制要的不同时，按"绑定不同"处理：先结束再开，加载一律 `LOAD`。有附件时层数随附件定下，不按管线切分。
- 推断与显式两种通道用同一规则，规则只在三处：层数的判定 `d3d12_cmd_pass_draw_layer_count`（`d3d12_cmd_pass.c`），层数是否相同 `cmd_pass_layers_same`（同一文件），管线是否写层号 `d3d12_cmd_draw.c` 的 `layered`（`writes_layer` 或视图个数非 0）。
- 显式通道在 `BeginRenderPass` 处开，那时还不知道之后绑的管线：层数按不写层号取（有附件时是附件层数，没有附件时是 1）。之后每次绘制按绑定的管线计算要的层数，与开着的通道不同时结束这次 Vulkan 渲染、以要的层数重开；显式状态（显式标志、挂载的深度与模板面）不变，强制采样数照旧不交。初值不看开通道时绑定的管线：通道一层看不到管线状态，由绘制处统一纠正，判定只在一处。没有附件时结束再开不涉及任何附件的加载与存储，对 D3D12 的结果没有可见影响。重开的过程见[显式渲染通道的设计](../../cmd-12x/render-pass-ddi/design.md)。
- 逐视图展开的绘制判层号越界（`d3d12_cmd_draw.c`）用同一个取值。带视图实例化的管线没有附件时取上限，判定结果与改动前相同。

理由：

- 平铺架构上平铺器为通道的每一层建分块列表，平铺器堆的占用随层数线性增长。开发板实测，256 层的无附件通道上一次 6 个顶点的绘制就用满了 64 块（128 MiB）平铺器堆，随后设备移除；排障见[图形命令的排障](../../../vulkan/commands/graphics/troubleshooting.md)。
- 不写层号的管线只画进第 0 层：Vulkan 规范原文是 "If the last active pre-rasterization shader stage shader entry point's interface does not include a variable decorated with code:Layer, then the first layer is used" [参考: ext-src/vulkan-docs/chapters/interfaces.adoc:3679-3682]。没有附件时结果只来自片元着色器的 UAV 写入，层数取 1 不改变结果。像素范围由视口与裁剪矩形决定（D3D11.3 功能规范 3.5.6.4："the viewport/scissor identify the pixel dimensions" [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:1262]），因此渲染区域保持上限。
- 写层号的管线保持上限：规范对越界层号只写 may，"If the code:Layer value is less than 0 or greater than or equal to the number of layers in the framebuffer, then primitives may: still be rasterized, fragment shaders may: be executed" [参考: ext-src/vulkan-docs/chapters/interfaces.adoc:3687-3690]。层数取 1 时，写进其余层的片元不保证执行，它们的 UAV 写入可能丢失。

### 强制采样数的切分

一个渲染通道只有一个强制采样数：PanVK 按通道开始时的取值写帧缓冲描述符、采样位置表与绘制描述符，通道开成之后收到不同的取值会写一行原因并保留通道里的取值。绘制一侧在开通道请求里带上管线状态的计划（`d3d12_fsc_rules.h` 的 `plan.forced`），规则如下：

| 情形 | 行为 |
|---|---|
| 通道里还没有绘制 | 把取值改成这一次的，不切分。刚开的通道与由清除、待清兑现开过的通道都属于这一种 |
| 取值与通道里已用的相同（含都是 0） | 不重复下发，直接开通道 |
| 取值不同且通道里已绘制过 | 结束当前通道（存储一律 `STORE`），按同一组附件以加载方式（`LOAD`）重开，再下发新的取值；结束与重开都在 `cmd_begin_rendering` 之前完成 |
| 显式渲染通道 | 不切分，也不下发取值，通道里沿用开始时的取值；取值不同时写一行原因（命令列表、旧值、新值），同一对取值只写一次 |

- 无附件的管线状态计划 `forced` 为 0，因此不会因它切分。
- 通道结束时取值归 0；之后由清除、待清兑现或显式通道开的通道不继承上一个通道的取值。
- 第一次切分写一行 `rendering pass split on ForcedSampleCount <旧值> -> <新值>`，之后同一对取值只在详细开关下写；显式通道的原因行原文见[功能等级 11_1 的参考](../../loading/feature-level-11-1/reference.md)的"日志行"。
- 切分多一次开通道与一次加载，换取同一通道里各绘制按自己的取值生效。规则见[功能等级 11_1 的设计](../../loading/feature-level-11-1/design.md)的"渲染通道的切分"。

### 待清

整视图的清除（[清除与丢弃](../clears/design.md)）可以不开小通道，先记进命令列表的待清表，在下一个绑定了该视图的通道里按 `LOAD_OP_CLEAR` 开（并入加载），或在兑现点开小通道一次清掉。Mali 是分块渲染：通道开始按附件的加载方式决定每个分块从显存预载（`LOAD`）还是直接填清除值（`CLEAR`），清除并入通道开头就省掉一次整幅写回（立即清除的小通道）与一次整幅预载（之后按 `LOAD` 开的通道）。D3D12 整子资源的清除完全替换旧内容，推迟到通道开头一次完成不改变结果 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:219-226]。做法与 vkd3d-proton 的推迟清除相同（`libs/vkd3d/command.c` 的 `d3d12_command_list_defer_attachment_clear`、`d3d12_command_list_flush_clears` 与 `d3d12_command_list_execute_deferred_clear` [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:15458-15525、5807-5841、5748-5753]）。

表与容量：待清表是 `d3d12_cmd_pass.h` 的 `struct d3d12_cmd_pass_pending`，容量 16（`D3D12_CMD_PASS_MAX_PENDING_CLEARS`：8 个颜色槽加深度模板槽之外留出余量；表满时全部兑现再记新的，不丢清除）。一项待清是 `struct d3d12_cmd_pass_clear`：被清视图的 56 字节记录、颜色或深度模板的区分、要清的面（颜色恒为 COLOR；深度模板为 DEPTH、STENCIL 或两者）与清除值（颜色是按位存放的四个 32 位字）。表按需堆分配——约 1.4 KB，命令列表对象在运行时给的固定大小私有内存里放不下；复位清个数不释放，销毁释放。

判定：两条记录是否"同一视图"是 view、resource、format、mip、base_layer、layer_count、plane 七项相等（`d3d12_cmd_pass.h` 的 `d3d12_cmd_pass_record_same`；flags 是 DSV 的只读标志，不参与——同一个子资源的只读与可写 DSV 是同一个附件）；是否"子资源重叠"是 resource 相等且非 0、mip 相等、层区间相交（`d3d12_cmd_pass_record_overlap`；平面不参与，DSV 记录的 plane 恒为 0，深度与模板两面在同一个视图里；层区间按 64 位算，覆盖回绕）。不按视图句柄作身份：真驱动里同一组视图参数只有缓存的一个视图，但同一个子资源的只读与可写 DSV 是同一个视图（只读标志不进视图参数），单测的假后端又给所有视图交回同一个句柄，句柄分不出不同的子资源，因此按记录的字段比较。

推迟（`d3d12_cmd_pass_defer_clear`，把一项整视图清除记进表，按次序做五步）：

1. 开着的通道的附件与这次清除的子资源重叠时，先结束通道：清除要排在之后的绘制之前，开着的通道里后面的绘制会写同一子资源。
2. 表里有与这次清除重叠而不是同一视图的项时，先兑现旧的：先清的先兑现，保住次序。
3. 表里有同一视图的项时合并成一项：颜色整份换成新的清除值；深度模板按面并（新项带哪一面才换哪一面的清除值）；记录换成新的（取新的只读标志）。
4. 表满时全部兑现再记新的，不丢清除。
5. 否则追加到表尾。

待清表分配失败返回假，清除入口照旧立即清除；其余结果都返回真（途中后端失败时列表已进出错态，按已处理返回真）。

兑现（`d3d12_cmd_pass_flush_pending`）：先结束开着的通道，再按记下的次序逐项开只含该视图、`LOAD_OP_CLEAR` 的小通道随即结束，渲染参数与两种清除开小通道的逐字段相同。成功或没有待清返回真、表清空；任一步后端失败返回假、表清空（列表已进出错态，表里剩下的清除没有去处）。

兑现全部待清的时机有三个：

1. 公共解析：两个公共解析在结束开着的通道之后兑现全部待清。
2. 关闭：`pfnCloseCommandList` 在录全屏障之前兑现全部待清。
3. 开通道：与新附件子资源重叠而不能并入的项在开通道之前兑现（下面的并入，即"兑现"类）。

另有两处在推迟时兑现一部分：推迟的第 2 步兑现与新清除重叠的旧项，第 4 步在表满时兑现全部。出错态的关闭调 `d3d12_cmd_pass_drop_pending` 丢掉全部待清、不调后端；复位只清个数。

立即执行的清除之前兑现重叠的项（`d3d12_cmd_pass_flush_overlapping`）：两种清除与丢弃不能推迟时（带矩形，或整视图而待清表分配失败），录制流程 `rt_clear_record`（`d3d12_cmd_rt.c`）在开小通道之前调用它，兑现与本次清除"子资源重叠且要清的面有交集"的项（包括同一视图的项），其余按原次序留在表里。规则如下：

- 判定是纯函数 `d3d12_cmd_pass_pending_overlaps`（`d3d12_cmd_pass.h`）：输入是待清项的记录与面、本次清除的记录与面；子资源重叠按上面的 `d3d12_cmd_pass_record_overlap`，面按位与非 0。同一 DSV 只挂着深度（面 0x2）时，只清模板（面 0x4）的立即清除不兑现它，深度与模板一起清时兑现。
- 有要兑现的项时先结束开着的通道（兑现要开新的通道），再按表的次序逐项兑现；表里的项互不重叠（推迟的第 2、3 步保证），兑现的项与留下的项之间没有次序依赖。没有要兑现的项时不调后端、不结束通道。
- 每兑现一项在详细开关下写一行，行首是触发的入口名，例如 `pfnClearRenderTargetView: command list <p>: deferred clear of view <p> executed before an immediate clear of the same subresources (view <p>, aspects 0x1)`；它在该项的 `executed with a single-attachment pass` 行之后、本次清除的 `cleared with a single-attachment pass` 行之前。
- 任一步后端失败时表清空、列表已进出错态，本次清除不再录。
- 视图是开着的通道的附件时（通道内清），表里没有与它重叠的项：推迟的第 1 步在重叠时先结束通道，开通道时重叠的项已并入或兑现。因此通道内清不调本函数。

原因：D3D12 命令列表里的操作按录制次序生效，`ClearRenderTargetView` 与 `ClearDepthStencilView` 与绘制同属渲染目标、深度模板的同步范围，同一队列里先后录的两次清除之间不需要屏障 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:310]；带矩形的清除只写矩形之内（"this takes a list of rects (an empty list clears the entire surface)" [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:2139-2144]）。先录的整视图清除若在后录的矩形清除之后才兑现，会把矩形区域盖成整视图的清除值。开发板实测：探针 `draw_clear` 先整张清底色、再清两个 16×16 的矩形，整视图清除在两次矩形清除之后兑现时 `mismatch=512`（正是两个矩形的像素数）。做法与 vkd3d-proton 相同：`d3d12_command_list_clear_attachment` 对带矩形的清除先调 `d3d12_command_list_flush_clears(list, resource, range)` 兑现重叠的推迟清除，再开通道清矩形 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:15572-15592、5807-5841]。不同之处：vkd3d-proton 以视图的全部面作本次的范围，本驱动以本次要清的面作范围，只清模板时挂着的深度清除继续等待并入。

并入（`cmd_pass_merge_pending`，`d3d12_cmd_pass_open_for_binding` 在算好渲染参数之后、开通道之前调用）：表里的项按与本次绑定的关系分三类——

| 类 | 条件 | 处理 |
|---|---|---|
| 并入 | 与本次绑定的附件是同一视图，且待清项的宽、高、层数等于渲染区域的宽、高与层数 | 该附件的加载方式改为 `LOAD_OP_CLEAR` 并带清除值，从表里删去 |
| 兑现 | 与本次绑定的任一非空附件子资源重叠而不能并入（含只读面：DSV 只读标志的面不能以清除开，这样的项按重叠兑现——待清项自己的记录可写，只读的清除在清除入口已被拒绝，不会出现在表里） | 开通道之前开只含该视图的小通道兑现 |
| 留下 | 其余 | 留在表里 |

并入按三遍处理：逐项判类（不改表）；按表的次序兑现全部"兑现"类（通道此时已关）；把全部"并入"类的加载方式与清除值写进渲染参数。留下的项按原次序前移，表里只留下它们。同一视图的项在推迟时已合并，表里不会有两项对上同一个附件。并入的条件取整个渲染区域与全部层，因为 `LOAD_OP_CLEAR` 只清渲染区域之内，而本驱动的渲染区域取全部非空附件该 mip 尺寸的最小值：只有覆盖整个区域与全部层的待清才清得全（条件照 vkd3d-proton 开通道时并入待清的 `d3d12_command_list_fuse_attachment_clear`：宽高与层数不等于帧缓冲的宽高与层数时不并入 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:5617-5638]）。

### 失败处理

开或结束失败按后端失败处理（`d3d12_cmd_list_backend_failed`）：列表进入出错态并经 `pfnSetCommandListErrorCb` 报一次。开失败通道保持已关（通道没有开成）；结束失败通道保持开着——命令缓冲里的通道还没有结束，出错态的关闭在结束命令缓冲之前再结束一次。快照的分配失败写一行原因、这一次开通道请求不成立（返回假，列表不进出错态）：快照在开通道之前备好，分配失败时通道还没有开。待清的兑现不同：兑现一项时后端缺失、快照分配失败与开通道失败都按后端失败处理（快照分配失败报告 `E_OUTOFMEMORY`），列表进入出错态，表清空（"待清"一节）；待清表本身分配失败返回假、清除入口立即清除，不进出错态。通道的开与关只在详细开关下写。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 附件快照整份比较（槽位数、深度模板的有无与全部槽位的记录逐字节比） | 记录由 `OMSetRenderTargets` 每次清零后整份重写，同一次绑定的记录逐字节相同；记录里的视图句柄相同即同一附件（同一组视图参数只有缓存的一个视图） | 只比视图句柄（空槽与槽位个数的变化遗漏） | `[推断]` |
| 快照与渲染目标绑定快照同一结构、按需堆分配 | 比较与取附件用同一份形状；约 520 字节不内嵌进列表对象（多数列表只做计算） | 比较用的精简快照（视图句柄与个数，省内存但比较规则要另写一份） | `[推断]` |
| 每个渲染通道结束后录附件写入屏障，收在 `d3d12_cmd_pass_end` 一处 | D3D12 对同一视图上先后的清除与绘制不要求屏障，Vulkan 的相邻通道之间没有隐含次序；所有入口开的通道都经这一处结束，不会漏 | 只在清除的小通道之后录（绘制通道之间、显式通道之后同样会预载前一个通道的附件）；靠应用的屏障（D3D9On12 这类映射层在清除与绘制之间不插屏障） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:3656-3700]；开发板实测 |
| 两个公共解析负责结束通道 | 结束的时机收在一处：拷贝、屏障、派发、立即写入、时间戳与解析等全部写入命令缓冲的入口都经过这两个解析，各自实现会漏 | 每个入口自己先结束通道（改到每一个入口，遗漏一处就是通道里录进非法命令） | `[推断]` |
| 结束失败通道保持开着 | 命令缓冲里的通道还没有结束；出错态的关闭在结束命令缓冲之前再结束一次，命令缓冲交得出去 | 结束失败就把通道记为已关（命令缓冲在通道里被结束，PanVK 一侧按无效命令处理） | `[推断]` |
| 整视图清除记进待清表 | 分块渲染省一次整幅写回与一次整幅预载；D3D12 整子资源的清除完全替换旧内容，推迟不改变结果 | 每次整视图清除开一条小通道 | [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:219-226]；[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:15458-15525]（`d3d12_command_list_defer_attachment_clear`） |
| "同一视图"与"子资源重叠"按记录的七项字段判定 | 同一个子资源的只读与可写 DSV 是同一个视图（只读标志不进视图参数）；单测的假后端给所有视图交回同一个句柄，句柄分不出不同的子资源 | 只比视图句柄 | `[推断]` |
| 并入的条件取整个渲染区域与全部层 | `LOAD_OP_CLEAR` 只清渲染区域之内，渲染区域取全部非空附件该 mip 尺寸的最小值：尺寸不合的待清并入会清不全 | 尺寸不合也并入 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:5617-5638]（`d3d12_command_list_fuse_attachment_clear`） |
| 不重叠的待清留在表里 | 被清的子资源此刻处在渲染目标或深度写状态；别的命令要读或写它必须先经公共解析，公共解析兑现全部待清，因此留在表里不会读到旧内容 | 开通道时把全部待清兑现（与本次绘制无关的清除提前执行，多付通道开合） | `[推断]` |
| 立即执行的清除之前只兑现子资源重叠且面有交集的项 | 命令按录制次序生效，先录的整视图清除必须落在后录的矩形清除之前；不重叠的项留在表里，保住并入下一个渲染通道的机会 | 立即清除之前兑现全部待清（与本次清除无关的项失去并入，多付通道开合）；不兑现（整视图清除盖掉矩形，开发板实测 `mismatch=512`） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:15572-15592]（`d3d12_command_list_clear_attachment`）；[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:310] |
| 待清表按需堆分配、复位清个数不释放 | 约 1.4 KB，命令列表对象的固定大小私有内存里放不下；复位时旧录制已兑现或作废，下一次录制复用这份内存 | 内嵌进列表对象；复位时释放 | `[推断]` |

## PanVK 一侧

PanVK 一侧收三个入口（实现在 mesa 的 `src/panfrost/vulkan/panvk_d3d12_draw.c`，声明与调用规则在 `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_draw.h`）的"绘制"一节）。三个入口都只往命令一节取出的正在录制的命令缓冲里录命令，经设备分发表走 PanVK 自己的动态渲染路径，不建 `VkRenderPass` 与 `VkFramebuffer`：

- `panvk_d3d12_internal_cmd_begin_rendering`：开一次通道。调用方换算好的 `VkRenderingInfo` 原样交给 `CmdBeginRendering`：颜色附件按 D3D12 的渲染目标槽位排列（空槽传空视图），深度与模板按 DSV 的平面挂；加载与存储的取值（`LOAD_OP_CLEAR`、`LOAD` 与 `STORE`）由调用方按推断结果换算。
- `panvk_d3d12_internal_cmd_end_rendering`：结束通道，经 `CmdEndRendering`。
- `panvk_d3d12_internal_cmd_clear_attachments`：通道内按矩形清附件，经 `CmdClearAttachments`。视图不是开着的通道的附件时，整视图、无矩形的清除由调用方按 `LOAD_OP_CLEAR` 的通道或待清处理，不经本入口；视图是附件时，调用方补一个整幅矩形后经本入口清。

附件的图像与视图来自纹理一节（`D12-TEX-TVIEW`）的建视图入口：RTV 与 DSV 记录交出的视图由调用方换进 `VkRenderingAttachmentInfo`。图像布局一律 `VK_IMAGE_LAYOUT_GENERAL`，只读深度模板用对应的只读布局（PanVK 不按布局做转换 `[推断]`）。

### 参数核对

开通道核对五条，有一条不合就写原因、返回 `VK_ERROR_INITIALIZATION_FAILED`、不录命令：

| 核对 | 合法的取值 | 原因 |
|---|---|---|
| 颜色附件个数 | 不超过 8 | D3D12 的渲染目标槽位上限（`OMSetRenderTargets` 的 `NumRenderTargetDescriptors` 最多 8） |
| 颜色附件数组 | 个数非 0 时非空 | 个数非 0 配空数组的组合 Vulkan 判无效，在录命令之前拦下；个数 0 配空数组与深度、模板的 NULL 是合法的无附件，不核 |
| 渲染区域 | 宽与高都非 0 | 空区域的通道没有内容可画 |
| 层数 | 不小于 1 | 一次渲染至少画一层（二维数组纹理的一层或三维纹理的一个 Z 片） |
| renderPass 一类的字段 | contents 一类标志为 0；`viewMask` 可以为非 0（视图实例化的多视图通道），非 0 时要启用 `multiview`、最高位小于 `maxMultiviewViewCount` | contents 标志用于挂起与恢复通道，本驱动不用（显式通道的挂起与恢复不进 Vulkan 的通道状态）；`viewMask` 的来源是本模块开通道时交的渲染参数 |

清除与结束两个入口核对空指针与个数为 0。每个原因只写第一次、之后只计数，写法见[内部接口的设计](../../backend/internal-api/design.md)的"日志的分工"；日志行的原文见[内部接口的参考](../../backend/internal-api/reference.md)的"日志行"。

### PanVK 一侧的设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 动态渲染，不建 `VkRenderPass` 与 `VkFramebuffer` | D3D12 的附件随 `OMSetRenderTargets` 任意变化，预建对象要为每个组合缓存 | 建 `VkRenderPass` 与 `VkFramebuffer` | `[推断]` |
| 照收调用方换算好的 `VkRenderingInfo` | 加载、存储与清除值的换算归前端；PanVK 一侧不重复判定，两边的规则不会分叉 | 在 PanVK 一侧再核加载与存储的取值 | `[推断]` |
| 参数核对收在 PanVK 一侧 | 与"绑定""命令""纹理"三节的核对同一条路：调用方的编程错误在这里拦下并写原因 | 由调用方自行保证 | `[推断]` |

## 后端表与转接

前端不调 PanVK 一侧的函数：渲染通道的三项经设备后端表的"绘制"一节转接（后端表的这一节在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_backend.h` 的 `struct d3d12_cmd_backend`，换算在 `src/panfrost/d3d12/d3d12_draw_panvk.c`，原型与表项在 `d3d12_device_panvk.c`）。前端结构定义在 `d3d12_draw_types.h`（后端表"绘制"一节用它们，设备头 `d3d12_device.h` 包含它），换算把它们换成 PanVK 一侧收的 Vulkan 结构：

- `cmd_begin_rendering`：渲染参数换 `VkRenderingInfo`。`struct d3d12_draw_render_params` 按槽位带 8 个颜色附件（视图、加载方式 `D3D12_DRAW_LOAD_OP_*`、清除值）、深度模板视图与两面各一份"挂不挂、只读标志、加载方式与清除值"（`struct d3d12_draw_ds_face`）、渲染区域、层数与视图掩码。视图掩码非 0 时写进 `VkRenderingInfo.viewMask`，层数由掩码决定。换算规则：深度与模板两面各以自己的挂载标志为条件换成一个附件，视图非空而挂载标志为假的一面不进 `VkRenderingInfo`（前端按深度模板格式的平面交，格式没有的面不挂）；颜色附件的布局一律 `VK_IMAGE_LAYOUT_GENERAL`；只读的 DSV 面按两面的只读标志换只读布局（两面都挂着且都只读用深度模板只读布局，只有深度一面只读用深度只读布局，模板一面单独只读没有对应的取值，仍用 GENERAL `[推断：PanVK 不按布局做转换，布局只供运行时的有效性核对]`）；存储方式不经参数交，换算写定 `STORE`——D3D12 前端推断的通道存储一律 STORE，并入的清除只改加载方式（`LOAD_OP_CLEAR` 并带清除值），存储不变；加载方式的常量取值与 `VkAttachmentLoadOp` 相等，由 `d3d12_draw_panvk.c` 的编译期断言核对。换算的附件数组放栈上（颜色至多 8 项，深度与模板各一项，PanVK 一侧在调用内经分发表复制）。
- `cmd_end_rendering`、`cmd_clear_attachments`：后者把清除的附件换 `VkClearAttachment`（aspect 位沿用纹理一节的 `D3D12_IMAGE_ASPECT_*`，与 `VkImageAspectFlags` 相等）、矩形换 `VkClearRect`。附件与矩形的条数由调用方给出，没有换算处的上限，换算的数组在堆上分配；分配失败回 `E_OUTOFMEMORY` 并写一行原因。
- 返回码：成功 `S_OK`；内存不足折算成 `E_OUTOFMEMORY`，其余失败折算成 `E_FAIL`（规则见后端表的注释）。设备或内部逻辑设备缺席、渲染参数为空、颜色附件个数超过 8 槽在换算处拦下并写原因；其余参数核对在 PanVK 一侧（上面的"参数核对"），原因只写第一次。

单测两路核对：真后端表在假 kmod 设备建出的内部逻辑设备上走一遍（开通道、清两个矩形、结束，命令缓冲正常结束；设备缺席各入口拒绝），假后端逐字段核对收下的参数并注入一次开通道失败（用例在 `src/panfrost/d3d12/tests/d3d12_draw_panvk_cases.c`，随 `D12-PVK-DEV` 运行）。
