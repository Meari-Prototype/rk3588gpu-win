# 增强屏障的设计

本文件写命令列表表 `pfnBarrier`（下标 68，`_0094` 版原型）的规则：四类屏障项的逐项判定、同步与访问的换算、布局与队列的相容、拆分对的两半、丢弃的记下与处理，以及一次调用合成一条全局屏障交后端。判定在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_ebar.c`（入口）与同目录的 `d3d12_ebar_rules.h`（纯函数，header-only）；参数结构 `D3D12DDIARG_BARRIER_0094` 与四个联合成员、屏障类型、同步与访问枚举、布局枚举、子资源区间见 [SDK: um/d3d12umddi.h:10595-10752、:11268-11301]，表项原型见 [SDK: um/d3d12umddi.h:13380]。前端不含 Vulkan 头：后端一条 `VkMemoryBarrier2` 由 PanVK 一侧的 `panvk_d3d12_internal_cmd_barrier` 录下。

录制态的核对、开着的渲染通道怎样结束、后端失败的回报见[命令列表的设计](../../commands/command-lists/design.md)；阶段与访问常量的取值见[命令缓冲接入的设计](../../commands/cmdbuf-hook/design.md)；传统屏障的同类规则见[缓冲与全局屏障的设计](../../commands/buffer-barriers/design.md)。

## 入口与公共次序

`pfnBarrier` 一次收 `NumBarriers` 个屏障项，次序固定：

1. 经 `d3d12_cmd_list_dispatch_target` 核对录制态，取列表、设备与当前命令缓冲，并取列表建立时的 `QueueFlags`（换算与布局相容要按列表的队列类型判定）。这一步结束开着的渲染通道，并兑现全部待清零。已建、已关闭的列表写一行原因、跳过整次调用；出错态按"忽略"接受。
2. `NumBarriers` 为 0 时什么也不录，只写详细行。
3. `pBarriers` 为空而 `NumBarriers` 非 0 时写一行原因、跳过整次调用；不进入出错态。
4. 逐项判定（见"判定次序"）。一个项被拒只跳过该项，其余项仍然处理。
5. 合成条数非 0 时经设备后端表的 `cmd_barrier` 录一条全局屏障；为 0 时什么也不录。
6. 按项的次序处理第 4 步记下的丢弃，合成条数为 0 时仍然处理。计算与复制列表在第一次确有 AFBC 头部填充之前录一条全阶段屏障，再逐子资源、逐 Z 片写零；直接列表仍记待清零。
7. 全部丢弃处理完且确有填充时录一条同样的全阶段屏障。后端缺失或失败时进入出错态，经 `pfnSetCommandListErrorCb` 报一次，不再处理剩余丢弃，也不录后屏障。

## 判定次序

每一项按下表的次序判定，写完的原因行在 [reference.md](reference.md) 的"原因行"一节。

| 次序 | 判定 | 不合规时 |
|---|---|---|
| 1 | `Type` 在 `D3D12DDI_BARRIER_TYPE` 的 0～3 之内 | 写一行原因、跳过该项 |
| 2 | 纹理项与缓冲项的资源须是建出的对象，且类别与屏障类型相符（纹理项要纹理，缓冲项要缓冲） | 写一行原因、跳过该项 |
| 3 | 拆分：`SyncBefore` 与 `SyncAfter` 都是 `SPLIT` 的项互相矛盾；全局屏障的任一侧为 `SPLIT` 不合规 | 写一行原因、跳过该项 |
| 4 | 丢弃：纹理项的 `Flags` 含 `DISCARD` 时按 `LayoutBefore`、区间与资源标志判定 | 见"丢弃"；不影响屏障本身的合成 |
| 5 | 同步换阶段、访问换访问；`Sync NONE` 与 `Access NO_ACCESS` 的配对 | 表外的位、视频位、混置与配对各写一次原因，仍然换算 |
| 6 | 纹理项的两个布局各查一次（不认识、与列表的队列类型不符），子资源区间核越界 | 各写一行原因，仍然并入 |
| 7 | 区间屏障固定按全部阶段的内存写到读写；`Flags` 的已知位之外 | 写一行原因，仍然并入 |

- 区间屏障的资源可以为空，判定不看资源与子资源区间；`Range.Begin` 与 `Range.End` 只写进详细行，不参与掩码。
- 拆分前半（`SyncAfter` 为 `SPLIT`）的项不录：详细行在末尾写 `(split begin, deferred)`，这一项不计入合成；它的丢弃仍然在第 4 步记下，并按项的次序处理。
- 拆分后半（`SyncBefore` 为 `SPLIT`）的项源阶段按全部阶段，源访问仍然换算。
- 通过第 1～3 步判定并进入换算的每一项都写一行详细行，写 `Type`、同步与访问的四个原值、两个布局、子资源区间的六个字段、字节区间与合成出的四个掩码。
- 访问掩码里的 `ACCESS_STREAM_OUTPUT` 换成变换反馈的三位访问（写流输出缓冲、读计数缓冲、写计数缓冲）。这三位要求这一侧的阶段里有变换反馈，由合成补上：这一侧已经点了光栅化前的着色器时另加间接绘制阶段（[流输出的设计](../../gs-tess-so/stream-output/design.md)的"屏障"）。传统路径的状态位本身已带这两个阶段，补阶段对它是幂等的。
- 详细行打印的是补阶段之前的掩码，与送给后端的掩码差一个变换反馈阶段（增强的一侧可能还差间接绘制阶段）。按日志核对时以送给后端的掩码为准。

## 一次调用合成一条全局屏障

合法项的四个掩码经 `d3d12_barrier_combine_add`（`d3d12_barrier_rules.h`）按位或进同一个合成，`full_count` 记计入的项数；`full_count` 非 0 时只调一次后端表的 `cmd_barrier`，PanVK 一侧录一条 `VkMemoryBarrier2`。按资源逐个发屏障与这一条全局屏障在 PanVK 上效果相同：

- 本驱动的图像布局多数写 `VK_IMAGE_LAYOUT_GENERAL`：`d3d12_draw_panvk.c` 的文件头只把这一点限于纹理拷贝三项，呈现与拷贝也让源、目的布局都写 `GENERAL`。例外是两面都只读的 DSV 与单独只读的深度面：`d3d12_panvk_draw_ds_layout` 在两面都挂着且都只读时写 `VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL`，深度一面单独只读时写 `VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL`；模板一面单独只读没有对应的只读布局，仍写 `GENERAL`。
- PanVK 的布局变换处理函数对任何变换都返回空（`src/panfrost/vulkan/panvk_vX_cmd_meta.c` 的 `panvk_get_image_layout_transition_handler`，两个分支都 `return (struct panvk_image_layout_transition_handler){0};`），只读深度或模板布局的变换同样如此，它的阶段与访问因此都是 0。
- 缓冲屏障与图像屏障的阶段与访问在 `csf/panvk_vX_cmd_buffer.c` 的 `add_cs_deps` 里与全局屏障同在 `collect_cs_deps` 一处：三者的 `srcStageMask`、`srcAccessMask` 与目的一侧按同一套规则收进子队列依赖。

因此本模块不加按资源的后端项，也不把 D3D12 的布局换算成 `VkImageLayout`。代价：屏障按整机内存等待与冲刷，比按资源精确等待宽；在本驱动的用法下多等的部分不出现在关键路径上。

## 布局表

`d3d12_ebar_layout_info` 按规格"Command Queue Layout Compatibility"一节逐行收 37 行（0～31 与 `0x80000000`～`0x80000003`，`UNDEFINED` 另行一行），每个值给出三项：是否认识、是否为内部布局、哪些队列类型可用。`d3d12_ebar_layout_queue_ok` 按列表的队列类型取一位判定相容。

- `UNDEFINED`（`0xFFFFFFFF`）不在规格的队列表里，表示不关心的初始布局，任何队列类型都收下。
- `PRESENT` 与 `COMMON` 同为 0，按 `COMMON` 一行处理，三类队列都可用。
- 图形专用布局（`RENDER_TARGET`、`DEPTH_STENCIL_WRITE`、`DEPTH_STENCIL_READ`、`RESOLVE_SOURCE`、`RESOLVE_DEST`、`SHADING_RATE_SOURCE`）只在直接列表上可用；`DIRECT_QUEUE_*` 六个同样只在直接列表上可用。
- `UNORDERED_ACCESS`、`SHADER_RESOURCE`、`COPY_SOURCE`、`COPY_DEST` 与 `GENERIC_READ` 在直接与计算列表上可用；`COMPUTE_QUEUE_*` 六个只在计算列表上可用。复制列表收 `COMMON`（另有 `UNDEFINED` 与 `LEGACY_*`）。
- `LEGACY_*` 五个是运行时内部换算的产物，任何队列类型都收下、不写原因。
- 三类视频布局（解码、处理、编码各两个）只属于视频队列；本驱动的三类列表上没有视频队列，因此这些布局始终写一行"与队列不符"的原因。`VIDEO_QUEUE_COMMON` 不在规格的三张队列表里，按三种视频队列记。
- 表外的取值不认识，写一行原因，屏障仍然并入。

布局与队列不符只写原因、仍然并入：本驱动上布局不影响内存内容，丢掉同步会造成读写竞争。运行时对公开 API 的布局已校验过（不合法的布局会被移除命令列表，见 [platform.md](platform.md) 的"报能力位之后传统屏障不再进驱动"），驱动看到的不符多半来自运行时的内部换算。

## 拆分屏障

`d3d12_ebar_split_plan` 按两侧的 `SPLIT` 位给出四种结果：

| 结果 | 两侧 | 处理 |
|---|---|---|
| 非拆分 | 两侧都不含 `SPLIT` | 按完整屏障合成 |
| 前半 | `SyncAfter` 含 `SPLIT` | 不录，详细行写 `(split begin, deferred)` |
| 后半 | `SyncBefore` 含 `SPLIT` | 源阶段按 `ALL_COMMANDS`，源访问仍然换算，按完整屏障合成 |
| 矛盾 | 两侧都含 `SPLIT` | 写一行原因、跳过该项 |

全局屏障任一侧含 `SPLIT` 时写一行原因、跳过该项：规格规定全局屏障不能用 `SPLIT` 拆开。

## 丢弃

纹理项的 `Flags` 含 `D3D12_TEXTURE_BARRIER_FLAG_DISCARD` 时，满足下面全部条件才记下一个丢弃项；判定放在拆分判定之后，两侧都是 `SPLIT` 的项已经整项跳过，不记丢弃也不写丢弃的原因。

1. 资源含 `D3D12DDI_RESOURCE_FLAG_0003_RENDER_TARGET` 或 `D3D12DDI_RESOURCE_FLAG_0003_DEPTH_STENCIL`。
2. `LayoutBefore` 是 `UNDEFINED`。不是 `UNDEFINED` 时写一行原因、忽略这一位（规格规定 `DISCARD` 只能与 `UNDEFINED` 同用）。
3. 子资源区间合法。越界的项不交给丢弃，越界的原因由判定次序第 6 步写。

不含 RT 或 DS 标志的纹理只写详细行：这类纹理没有可清附件的压缩元数据。

记下的丢弃项按屏障项的次序、区间内子资源的次序处理，在交完合成屏障之后，与屏障的调用次序一致；合成条数为 0 时仍然处理。

- 直接列表：每个子资源调 `d3d12_cmd_rt_discard_subresource`（与 `pfnDiscardResource` 的逐子资源循环共用同一个静态助手 `rt_discard_subresource`），记为待清零。面位、槽位与清零取值只有一份规则。这一助手返回假时，这一项剩下的子资源不再处理，下一项仍然处理。
- 计算与复制列表：先查 `d3d12_texture_afbc_header_range`，没有头部时跳过且不写原因。确有头部时查 `d3d12_texture_afbc_header_slices`，再经 `d3d12_resource_heap` 与 `d3d12_heap_whole_buffer` 取覆盖整个堆的 VkBuffer。第一段偏移是资源放置偏移加头部偏移，三维纹理按 `depth_pitch` 逐 Z 片递增。段数不可用、堆没有整块 VkBuffer、偏移或大小或片距不是 4 的倍数时，各写一次原因并仅跳过当前子资源。
- 第一次确有填充之前，录一条由 `D3D12_BARRIER_ALL_SRC_STAGES`、`D3D12_BARRIER_ALL_SRC_ACCESS`、`D3D12_BARRIER_ALL_DST_STAGES`、`D3D12_BARRIER_ALL_DST_ACCESS` 组成的全阶段屏障，保证别名资源先前的写完成。随后逐段调 `cmd_fill_buffer` 写 0，每一段写详细行。全部丢弃处理完且没有出错时，再录一条同样的屏障，让应用之后的读写看到填充。一次调用至多各一条前、后屏障。
- `cmd_barrier` 或 `cmd_fill_buffer` 缺失、前后屏障失败、任一填充失败时，写一次原因、列表进入出错态，整次调用不再处理剩余丢弃，也不录后屏障。堆或纹理查询不能用与未对齐只跳过当前子资源，不进入出错态；后续屏障项与其他丢弃仍处理。提交纹理与放置纹理使用同一条写零路径。
- 单子资源区间（`NumMipLevels` 为 0 的单个下标）直接取区间给出的下标；全部与三段区间按下标公式 `d3d12_layout_rules_subresource_index` 展开，mip 最快、平面最慢。
- 丢弃项的数组按 `NumBarriers` 一次分配；分配失败写一行原因，这一次调用的丢弃都不做，屏障仍然合成。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 三组屏障与区间屏障在一次调用里合成一条全局内存屏障，经已有的后端表项 `cmd_barrier` 交下去；纹理的布局不换算 | 图像布局多数写 `GENERAL`，两面都只读的 DSV 与单独只读的深度面写只读布局；PanVK 的布局变换处理函数对任何变换都返回空，缓冲与图像屏障的阶段与访问在 `add_cs_deps` 里与全局屏障同在 `collect_cs_deps` 一处；按资源发与一条全局屏障效果相同，不加后端项 | 按资源发 `VkImageMemoryBarrier2` 或 `VkBufferMemoryBarrier2`；把布局换算成 `VkImageLayout` | `d3d12_draw_panvk.c` 的 `d3d12_panvk_draw_ds_layout`、`src/panfrost/vulkan/panvk_vX_cmd_meta.c` 的 `panvk_get_image_layout_transition_handler`、`csf/panvk_vX_cmd_buffer.c` 的 `add_cs_deps` |
| 布局与队列不符、子资源区间越界、同步或访问有表外的位时不丢同步：写一行原因，同步与访问仍然并入（表外的同步位按全部阶段，表外的访问位按内存读写） | 本驱动上布局不影响内存内容，丢掉同步会造成读写竞争；运行时对公开 API 的布局已校验，驱动看到的不合规项多半来自运行时的内部换算，宁可多等也不少等 | 不符时跳过该条；表外值跳过 | [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:572]（不合法的布局移除命令列表） |
| 直接列表的丢弃复用整子资源待清零；计算与复制列表经 `d3d12_heap_whole_buffer` 与已有 `cmd_fill_buffer` 只把 AFBC 头部写零，三维按 `d3d12_texture_afbc_header_slices` 逐 Z 片，第一次填充前与全部填充后各一条全阶段屏障 | 规格要求 `DISCARD` 初始化压缩元数据，全零 AFBC 头部是纯色编码；前屏障处理别名资源旧写的写后写次序，后屏障公开填充结果；整块 VkBuffer 按需建立，不改变建堆路径与放置缓冲的地址登记；三维逐片与上游一致 | 新增按图像清元数据的后端项（改动面大，PanVK 还要为图像内存临时建 VkBuffer）；把 `UNDEFINED` 布局变换交给 PanVK（其处理函数为空且会改变所有 Vulkan 应用）；整张清颜色（不能覆盖深度模板且代价更大）；只清第一个 Z 片（三维会留下旧头部） | 驱动文档的元数据义务 [网页: https://learn.microsoft.com/windows-hardware/drivers/display/enhanced-barriers]；规格 `Barrier Ordering` [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:518]；RADV 的 `radv_init_color_image_metadata`、`radv_fill_image`；上游 `panfrost_resource_init_afbc_headers` |
| 拆分屏障照 vkd3d-proton：前半不录，后半的源阶段按 `ALL_COMMANDS`；全局屏障含 `SPLIT` 整项跳过并写原因 | 规格允许驱动在开头与结束之间任何时候完成；本驱动没有布局变换，结束时做完全部同步最简单 | 前半也录一次屏障（两次等待）；全局屏障按后半处理 | [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:715-741]（拆分屏障的两半与跨越 `ExecuteCommandLists` 的规则）、[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:22152-22159、22457-22459、22610-22612] |
