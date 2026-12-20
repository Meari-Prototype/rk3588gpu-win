# 条件渲染的设计

本文件写谓词在 GPU 上怎样读、跳过录哪些指令、哪些命令被包住、哪些不受影响、meta 与预编译内核怎样处理、次级命令缓冲怎样继承，以及屏障与 D3D12 的两个覆盖标志。测试见 [testing.md](testing.md)。

## 概述

条件渲染的状态在命令缓冲上（`struct panvk_cond_render_state`，`csf/panvk_cond_render.h`）：`enabled` 为真表示本命令缓冲自己设了谓词，`inherited` 为真表示谓词来自主命令缓冲，`addr` 是谓词缓冲的 GPU 地址，`exec_cond` 是执行条件（`NEQUAL` 表示非零执行，`EQUAL` 表示零执行）。两个 Vulkan 入口只改这份状态，不录指令。

作业由 GPU 执行，决定某次作业是否发出的值在设备内存里，CPU 读不到，也无法提前判断。因此跳过必须在命令流里做：每次发作业之前读一次谓词，按它跳过。三项都关着时（谓词、继承、D3D12 的间接执行守卫），包装不录任何指令，命令流与没有这段代码时逐字相同。

规范允许实现自选读法："Some implementations may latch the value of the predicate upon beginning conditional rendering while others may read it before every rendering command." [参考: ext-src/vulkan-docs/chapters/drawing.adoc:2238]。本驱动取后一种。

## 谓词的读取

`panvk_per_arch(CmdBeginConditionalRenderingEXT)`（`csf/panvk_vX_cmd_cond_render.c`）做三件事：把 `buffer` 与 `offset` 换算成 GPU 地址写进 `addr`（`panvk_buffer_gpu_ptr`），把 `enabled` 置真，按反转位取执行条件。`panvk_per_arch(CmdEndConditionalRenderingEXT)` 只把 `enabled` 清掉。开始已经开着、结束没有开着都是应用的错误用法，Vulkan 的合法使用规则要求应用不这样调，两处用 `assert` 固定下来。

| 规范规则 | 原文 | 本驱动的做法 |
|---|---|---|
| 读多少位 | "If the 32-bit value at offset in buffer memory is zero, then the rendering commands are discarded, otherwise they are executed as normal." [参考: ext-src/vulkan-docs/chapters/drawing.adoc:2165] | 只读 `addr` 处的一个 32 位字（`cs_load32_to`），不读相邻字 [参考: src/panfrost/vulkan/csf/panvk_cond_render.h:91] |
| 非零即执行 | 同上 | 执行条件取 `NEQUAL`，谓词为零时跳过 |
| 反转 | "if the 32-bit predicate read from buffer memory at offset is zero, the rendering commands are not discarded, and if non zero, then they are discarded." [参考: ext-src/vulkan-docs/chapters/drawing.adoc:2271] | `VK_CONDITIONAL_RENDERING_INVERTED_BIT_EXT` 时执行条件取 `EQUAL` |

只读 32 位是判据的一部分：谓词缓冲里相邻的字可能有别的值。探针的第 6 项把偏移 8 处写成 0、偏移 12 处写成 1，然后按偏移 8 开始条件渲染；读成一个 64 位值会得到非零结果、错误地执行，只读一个 32 位字才跳过。见 [testing.md](testing.md) 的探针表。

谓词在每段被包住的作业之前读一次，取到的是那一刻的值。同一段里的多条作业因此各读各的当前值，与"每次渲染命令之前重读"一致。这也是谓词可由同一命令缓冲里的传输命令改写的前提：写与读之间的先后由屏障给出（见下文"屏障"）。

## 跳过的指令序列

`panvk_cond_render_begin` 按状态录下列指令：

| 次序 | 自己设的谓词 | 继承的谓词 |
|---|---|---|
| 1 | 把 `addr` 写进 64 位暂存寄存器（`MOVE48`/`MOVE64`） | 无 |
| 2 | 从该地址读一个 32 位字进 32 位暂存寄存器（`LOAD_MULTIPLE`，掩码一个字） | 从子队列上下文寄存器加 `cond_render_flag` 的偏移读 32 位 |
| 3 | 等这次读完成（`WAIT`，等 load/store 计分板） | 同左 |
| 4 | 按执行条件的反开条件块（`BRANCH`，偏移在闭合时回填） | 同左；执行条件固定为 `NEQUAL`，分支的条件因此固定为 `EQUAL` |

- 分支的条件是"跳过"的条件。执行条件为 `NEQUAL` 时，谓词为零才跳转，越过被包住的整段；反转时相反。因此自己设的谓词每次发作业多四条指令，继承时三条（没有写地址那一条）。
- 偏移由条件块闭合处回填，落在被包住的最后一条指令之后；被包住的段里有循环时，跳转越过整个循环（含回跳）。
- 两个暂存寄存器的号由调用处给出。缺省是 16 号存 32 位值、14 号存 64 位地址 [参考: src/panfrost/vulkan/csf/panvk_cmd_buffer.h:755]。被包住的作业会写一批暂存寄存器，这两个号在每一处的条件跳转之前必须不承载别的内容，因此逐处另选。本模块各处用的号：绘制与间接绘制的 `emit_idvs` 用 13/14，帧缓冲屏障的全屏绘制缺省用 16/14（间接路径里用 13/14），派发用 16/14，几何段的计算作业用 13/14，预编译内核用 13/14。D3D12 的间接执行另有一套，见 [CSF 条件与循环辅助的设计](../../../d3d12/queries-indirect/csf-helpers/design.md)。

同步对象、子系统计数、缓存冲洗与迭代计分板的记账都留在包装之外。这些指令推进各子队列的计数；跳过后别的子队列会一直等到不存在的作业。被跳过的作业留下的延后同步仍然执行，它等的计分板槽里没有作业，立即完成。

代价：条数由计数缓冲给出时（`vkCmdDraw[Indexed]IndirectCount`），循环本身照旧执行。谓词为零时省掉的是每一轮的 `RUN_IDVS` 作业，取计数、装绘制参数与推进游标仍然做一遍。

## 被包住的命令

规范列出的受控命令由注册表生成；同一节写明 "Other rendering commands remain unaffected by conditional rendering." [参考: ext-src/vulkan-docs/chapters/drawing.adoc:2102、:2104]。规范树 `xml/vk.xml` 里带 `conditionalrendering="true"` 的命令共 37 条 [参考: ext-src/vulkan-docs/xml/vk.xml:15592]。本驱动源码树的注册表是较早的快照，共 29 条 [参考: src/vulkan/registry/vk.xml:14310]，少掉的 8 条全部属于 `VK_KHR_device_address_commands`：`vkCmdDrawIndirect2KHR`、`vkCmdDrawIndexedIndirect2KHR`、`vkCmdDrawIndirectCount2KHR`、`vkCmdDrawIndexedIndirectCount2KHR`、`vkCmdDispatchIndirect2KHR`、`vkCmdDrawIndirectByteCount2EXT`、`vkCmdDrawMeshTasksIndirect2EXT`、`vkCmdDrawMeshTasksIndirectCount2EXT`。37 条中本驱动不报告的共 26 条：上述 8 条，以及分属多绘 `VK_EXT_multi_draw`、簇剔除 `VK_HUAWEI_cluster_culling_shader`、自定义解析 `VK_EXT_custom_resolve`、设备生成的命令 `VK_NV_device_generated_commands` 与 `VK_EXT_device_generated_commands`、网格着色 `VK_NV_mesh_shader` 与 `VK_EXT_mesh_shader`、`VK_AMDX_shader_enqueue`、`VK_QCOM_tile_shading`、`VK_ARM_data_graph` 的 18 条，因此不适用。

其余 11 条是当前可报告的受影响命令，逐个都有包装：

| 命令 | 入口 | 包装点 | 包住的范围 | 位置 |
|---|---|---|---|---|
| `vkCmdDraw` | `panvk_per_arch(CmdDraw)` | `emit_idvs` 的包装 | 整段 `RUN_IDVS`（含按 tiler 描述符的多层循环与发出之后的拨回），以及顶点着色器不写位置时补的全屏屏障绘制 | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5067、:3709、:4539] |
| `vkCmdDrawIndexed` | `panvk_per_arch(CmdDrawIndexed)` | 同上 | 同上 | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5095] |
| `vkCmdDrawIndirect` | `panvk_per_arch(CmdDrawIndirect)` | 先置绘制期间的预编译标志，循环每轮经 `emit_idvs` | 每轮一次 `RUN_IDVS` | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5432、:5425、:5391] |
| `vkCmdDrawIndexedIndirect` | `panvk_per_arch(CmdDrawIndexedIndirect)` | 同上 | 同上 | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5452] |
| `vkCmdDrawIndirectCount` | `panvk_per_arch(CmdDrawIndirectCount)` | 计数读取与循环，每轮经 `emit_idvs` | 每轮一次 `RUN_IDVS` | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5473、:5283] |
| `vkCmdDrawIndexedIndirectCount` | `panvk_per_arch(CmdDrawIndexedIndirectCount)` | 同上 | 同上 | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5500] |
| `vkCmdDrawIndirectByteCountEXT` | `panvk_per_arch(CmdDrawIndirectByteCountEXT)` | 覆盖从预处理之前开始、到间接绘制结束才恢复 | 生成绘制命令的预处理内核，以及随后那次间接绘制的 `RUN_IDVS` | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5559、:5590、:5593] |
| `vkCmdDispatch` | 公共层转成 `vkCmdDispatchBase` | 经下面一行 | 同下面一行 | [参考: src/vulkan/runtime/vk_command_buffer.c:184] |
| `vkCmdDispatchBase` | `panvk_per_arch(CmdDispatchBase)` | `cmd_dispatch_job` 的包装 | 一次 `RUN_COMPUTE`（拆片之后是每一批） | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c:852、:389] |
| `vkCmdDispatchIndirect` | `panvk_per_arch(CmdDispatchIndirect)` | 同上 | 同上 | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c:889] |
| `vkCmdClearAttachments` | `panvk_per_arch(CmdClearAttachments)` | 开始时关谓词、发出清除之前恢复 | 清除录出的绘制，经绘制路径的包装 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:359、:388] |

绘制命令的其它内部作业不在这张表里，但同样受控：几何段的计算作业有自己的包装 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:277]；细分、几何与流输出的派发经派发路径的包装；录制期间发出的预编译内核经下一节的包装。清除附件（`vkCmdClearAttachments`）是唯一入口在 meta 文件里的受控命令。

## 不受影响的命令

下列命令在谓词开着时仍执行，目标内容不变。规范要求它们不受条件渲染影响；拷贝、清除与查询这些 meta 命令靠 meta 的开始处
关掉谓词，光追的三条命令走的是抑制位（表最后一行）。

| 命令 | 入口 | 为什么仍然执行 | 位置 |
|---|---|---|---|
| `vkCmdBlitImage`、`vkCmdBlitImage2` | `panvk_per_arch(CmdBlitImage2)` | `meta_gfx_start` 关掉谓词与继承，结束时恢复 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:331] |
| `vkCmdResolveImage`、`vkCmdResolveImage2` | `panvk_per_arch(CmdResolveImage2)` | 同上 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:345] |
| `vkCmdClearDepthStencilImage` | `panvk_per_arch(CmdClearDepthStencilImage)` | 同上 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:396] |
| `vkCmdClearColorImage` | `panvk_per_arch(CmdClearColorImage)` | 同上 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:415] |
| `vkCmdCopyBuffer`、`vkCmdCopyBuffer2` | `panvk_per_arch(CmdCopyBuffer2)` | 同上 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:434] |
| `vkCmdCopyBufferToImage`、`vkCmdCopyBufferToImage2` | `panvk_per_arch(CmdCopyBufferToImage2)` | 同上；图形路径与计算路径都关着谓词 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:522] |
| `vkCmdCopyImageToBuffer`、`vkCmdCopyImageToBuffer2` | `panvk_per_arch(CmdCopyImageToBuffer2)` | 同上 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:563] |
| `vkCmdCopyImage`、`vkCmdCopyImage2` | `panvk_per_arch(CmdCopyImage2)` | 同上 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:687] |
| `vkCmdFillBuffer` | `panvk_per_arch(CmdFillBuffer)` | 同上 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:582] |
| `vkCmdUpdateBuffer` | `panvk_per_arch(CmdUpdateBuffer)` | 同上 | [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:598] |
| `vkCmdBeginQuery`、`vkCmdEndQuery`、`vkCmdWriteTimestamp` 及其索引与 `2` 形式 | `CmdBeginQueryIndexedEXT`、`CmdEndQueryIndexedEXT`、`CmdWriteTimestamp2` | 查询命令不在受控清单里，不套包装 | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_query.c:1236、:1275、:1313] |
| `vkCmdResetQueryPool`、`vkCmdCopyQueryPoolResults` | 同名入口 | 同上；它们的预编译内核也不受控制 | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_query.c:1202、:1324] |
| `vkCmdTraceRaysKHR`、`vkCmdTraceRaysIndirectKHR`、`vkCmdTraceRaysIndirect2KHR` | `panvk_per_arch(CmdTraceRays*)` → `panvk_rt_dispatch` | 借道计算派发落地，派发期间把 `state.cond_render.suppressed` 置真，包装一条指令也不录（不是靠 meta 关谓词）；`vk.xml` 里这三条标 `conditionalrendering="false"` | [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_trace_rays.c:521] |

1.0 形式的拷贝与 blit 由公共层转成 2 形式再进上面的入口（`vk_common_CmdCopyBuffer`、`vk_common_CmdBlitImage`），因此同一个入口覆盖两种形式 [参考: src/vulkan/runtime/vk_cmd_copy.c:189]。

## meta 与预编译内核

`meta_compute_start` 与 `meta_gfx_start`（`panvk_vX_cmd_meta.c`）在进入时保存条件渲染状态；`meta_compute_end` 与 `meta_gfx_end` 结束时恢复。

- 默认行为：保存之后把 `enabled` 与 `inherited` 清掉 [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:146、:243]。meta 的作业因此仍然执行。原因是这些命令不在受控清单里：跳过之后目标内容与谓词有关，应用无从预知。
- `vkCmdClearAttachments` 例外：它在 `meta_gfx_start` 之后立刻把状态恢复成保存的那一份 [参考: src/panfrost/vulkan/panvk_vX_cmd_meta.c:388]，再发清除。清除录出的绘制因此受谓词控制；`meta_gfx_end` 结束时再恢复一次同一份状态，结果不变。
- D3D12 的覆盖：`cond_render_cover_meta` 为真时开始处不关谓词，meta 的作业同样按谓词跳过。这一位的含义与取值见下文"D3D12 的两个覆盖标志"。

绘制与派发在录制期间发出的预编译内核（输入装配与顶点调用的统计、图元生成查询、几何与细分的准备、计算调用统计）也受谓词控制，由 `cond_render_cover_precomp` 决定：

- 四个入口在录制期间置这一位、退出时恢复原值：`panvk_cmd_draw`、`panvk_cmd_draw_indirect`、`panvk_per_arch(CmdDrawIndirectByteCountEXT)`、`cmd_dispatch` [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4404、:5425、:5590 与 src/panfrost/vulkan/csf/panvk_vX_cmd_dispatch.c:845]。
- 预编译内核的唯一出口 `dispatch_precomp` 在这一位为真时包住自己的 `RUN_COMPUTE` [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_precomp.c:183]。同步与等待留在包装之外。
- 理由是这些内核为这次绘制或派发做准备：谓词为零时这次绘制不发生，准备工作若照发，输入装配的统计与图元生成查询的计数会被改写。
- 查询的复制与复位不置这一位，它们的预编译内核仍然执行。这与"查询命令不受条件渲染影响"一致。
- `vkCmdDrawIndirectByteCountEXT` 的覆盖从预处理之前开始、到间接绘制结束才恢复 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5590]，因此生成绘制命令的内核与随后的间接绘制同时受控。

## 次级命令缓冲的继承

启用 `inheritedConditionalRendering` 之后，主命令缓冲可以在条件渲染区间里执行次级命令缓冲。次级命令缓冲须在继承信息里挂 `VkCommandBufferInheritanceConditionalRenderingInfoEXT` 并把 `conditionalRenderingEnable` 置真。规范写明：该字段为 `VK_TRUE` 时，次级命令缓冲无论主命令缓冲有没有活动的条件渲染都可以执行；为 `VK_FALSE` 时主命令缓冲不得有活动的条件渲染 [参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:1295]。

本驱动的做法分三步：

1. 开始命令缓冲时清空条件渲染状态 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c:1308]。次级命令缓冲读到继承信息里 `conditionalRenderingEnable` 为真，才把 `inherited` 置真 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c:1314]。
2. 次级命令缓冲每次发作业之前，包装走"继承"分支：从子队列上下文寄存器加 `cond_render_flag` 的偏移读 32 位，非零即执行 [参考: src/panfrost/vulkan/csf/panvk_cond_render.h:94]。
3. 主命令缓冲执行次级命令缓冲时，先按自己的谓词把可执行值写进各子队列上下文的 `cond_render_flag` [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c:1392]：调用方有直接谓词时把谓词解析成 0 或 1、反转的翻成非零，没有谓词时写 1。调用方自己也继承时不重写，由更外层写。

为什么写进子队列上下文而不重录次级命令缓冲：次级命令缓冲的记录只录一次，可以被多个主命令缓冲执行，每次执行时的谓词不同。执行时写一格的值由本次执行决定，次级命令缓冲的记录里只有读取。

代价：继承的次级命令缓冲每次发作业多一次 32 位读，读的是子队列上下文而不是应用的缓冲。

## 屏障

三条子队列的阶段掩码都含 `VK_PIPELINE_STAGE_2_CONDITIONAL_RENDERING_BIT_EXT`：顶点/分块子队列在 `panvk_vertex_tiler_stages` [参考: src/panfrost/vulkan/panvk_cmd_gs_params.h:1067]，片元与计算子队列在 `panvk_get_subqueue_stages` [参考: src/panfrost/vulkan/csf/panvk_cmd_buffer.h:1156]。因此应用以这个阶段为源或目的时，屏障会换算出子队列并生成等待 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c:446、:764]。

效果：写谓词缓冲的传输命令先完成，之后命令流才读它。谓词的写来自设备侧，落在 L2；命令流的读经 LS，与 L2 一致。代码不把条件渲染的读视为只读 L1 的访问，因此这条屏障生成等待，不冲洗缓存 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c:506]。探针第 9 项按这条路径把谓词写成 0 再派发，派发被跳过。

## D3D12 的两个覆盖标志

`cond_render_cover_meta` 为真时 meta 的作业也按谓词跳过，`cond_render_cover_precomp` 为真时预编译内核受控；前者由 D3D12 的设谓词入口置位，后者由本模块的绘制与派发入口置位，两者的含义与取值不变。D3D12 的预测怎样使用它们见 [CSF 条件与循环辅助](../../../d3d12/queries-indirect/csf-helpers/README.md)，本文件不重复。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两个入口不录指令，每次发作业之前包一段 | 区间可以跨渲染通道，也不必在每次状态变化处录指令；规范允许实现每条渲染命令之前重读谓词。谓词由 GPU 写时，CPU 侧的提前判断不成立 | 开始处录一次载入、结束处录一次清 | [参考: ext-src/vulkan-docs/chapters/drawing.adoc:2238] |
| 包装只包住发作业的指令，同步与计数留在外面 | 跳过后别的子队列会一直等到不存在的作业；被跳过作业的延后同步在空计分板上立即完成 | 整段函数一起跳过 | `panvk_vX_cmd_dispatch.c` 的 `cmd_dispatch_job` 注释 |
| 只读一个 32 位字 | 规范按 32 位值判定；读 64 位会受相邻字影响，偏移 8 开始、偏移 12 处为 1 时错误地执行 | 读 64 位，或按对齐读一个字对 | [参考: ext-src/vulkan-docs/chapters/drawing.adoc:2165] |
| 暂存寄存器逐处选 | 被包住的作业会写一批暂存寄存器，取值必须放在该处不被覆盖的号 | 固定一对号 | `csf/panvk_vX_cmd_draw.c` 的 `emit_idvs` 注释 |
| meta 默认关掉谓词，`vkCmdClearAttachments` 例外 | 受控清单不含拷贝、填充、清除与解析：跳过它们会让目标内容随谓词变化，应用无从预知。`vkCmdClearAttachments` 在清单里 | 一律让 meta 受谓词控制 | [参考: ext-src/vulkan-docs/chapters/drawing.adoc:2102、:2104] |
| 预编译内核在绘制与派发录制期间受控 | 这些内核为这次绘制或派发做准备；谓词为零时准备工作照发会改写统计与查询计数 | 一律包住预编译内核 | `csf/panvk_vX_cmd_precomp.c` 的 `dispatch_precomp` 注释 |
| 继承的谓词经子队列上下文的一格传入 | 次级命令缓冲只录一次、可被多个主命令缓冲执行，谓词每次执行不同 | 每次执行重录次级命令缓冲 | [参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:1295] |
| 条件渲染阶段计入三条子队列 | 谓词在三条子队列上都读；不计入掩码时，以它为源或目的的屏障换算出 0 条子队列，写谓词缓冲的传输不会被等 | 仅计入读谓词的那一条子队列 | 同文件 `panvk_get_subqueue_stages` 与 `panvk_vertex_tiler_stages` |
