# 遮挡查询的设计

本文件写遮挡与二值遮挡查询的录制规则：一次查询为什么按段录制、同时开着的多个查询为什么共用一段、组与共用段、渲染通道的两个钩子、段与槽的来源、列表关闭时的收尾与汇集的时机，以及各设计选择的理由。四种流输出统计查询与遮挡共用这套分段与汇集，差别在查询池的种类、流号、分组与一项结果的字段数，见"组与共用段"与"段与槽的来源"两节。查询堆与规则的接口见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 为什么按段录制

Vulkan 要求一个查询在渲染通道内开始，就必须在同一通道内结束。D3D12 的一次遮挡查询可以跨过驱动推断出的多个渲染通道：绘制之间插入一次拷贝或屏障，通道就结束，之后的绘制又开一个通道。

当在每个 `BeginQuery` 与 `EndQuery` 处结束渲染通道时，瓦片式 GPU 每次都要把整块瓦片写回显存、再重新载入。一帧几十到几百次遮挡查询时，这一次写回与载入的开销不可接受。

因此，查询的结果按"段"录制：通道开着的一段记在一个 Vulkan 查询槽上，通道结束这一段就结束；下一次进通道时另取一个槽成为新的一段。列表关闭与解析之前，各段的结果按目的下标求和后写进查询堆背后的缓冲。分段与汇集的做法照 vkd3d-proton 对遮挡堆的处理：通道钩子在 `d3d12_command_list_handle_active_queries`，汇集的表与派发在 `d3d12_command_list_gather_pending_queries`，三个入口与解析在 `d3d12_command_list_BeginQuery`、`_EndQuery`、`_ResolveQueryData` 与 `d3d12_command_list_execute_query_resolve` [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:5015-5135、5223、17356-17645]。与它的不同见下一节。

代价：一块查询堆缓冲、一组由命令池持有的 Vulkan 查询池，以及两次汇集用的屏障与一次计算着色器派发。

## 同时开着的多个查询共用一段

D3D12 允许一张列表里同时开着多个遮挡与二值遮挡查询（例如上游测试 `test_virtual_queries` 在两个堆上同时开六个）。本驱动的后端在一个命令缓冲里同一时刻只有一个遮挡计数目标：

- PanVK 的 `panvk_cmd_begin_occlusion_query` 把命令缓冲状态里唯一的 `occlusion_query.ptr`、`syncobj` 与 `mode` 换成这一个查询，`panvk_cmd_end_occlusion_query` 把它们清成 `MALI_OCCLUSION_MODE_DISABLED` [参考: mesa src/panfrost/vulkan/csf/panvk_vX_cmd_query.c 的 panvk_cmd_begin_occlusion_query、panvk_cmd_end_occlusion_query]。Mali 的绘制描述里也只有一个遮挡计数地址。同时开两个 Vulkan 遮挡查询时只有最后开的那个在计数，结束任何一个都把计数关掉。
- 变换反馈查询同样每个流只有一个报告地址：`panvk_cmd_begin_xfb_query` 写 `cmd->state.gfx.xfb.query[stream]`，`panvk_cmd_end_xfb_query` 把它清成 0 [参考: 同一文件的 panvk_cmd_begin_xfb_query、panvk_cmd_end_xfb_query]。
- Vulkan 本身也不允许：同一命令缓冲里不得有同类型的另一个查询在活动（VUID-vkCmdBeginQuery-queryPool-01922）；带流号的查询为同一流号不得同时活动（VUID-vkCmdBeginQueryIndexedEXT-queryPool-04753）[参考: ext-src/vulkan-docs/chapters/queries.adoc:862-865、950-954]。

vkd3d-proton 的虚拟查询按"每个 D3D12 查询各自一段"开 Vulkan 查询 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:15261-15435]，依赖驱动容忍同类型查询同时活动；它的测试在这一段前后静音的正是 `01922` [参考: ext-src/vkd3d-proton/tests/d3d12_query.c:701、725]。本驱动的后端不容忍，因此开着的查询按组共用一段：每组任何时刻至多一段 Vulkan 查询在活动，由组里当时开着的全部查询共用；汇集一步不变，仍按目的下标求和。

## 组与共用段

分段查询分五组：遮挡与二值遮挡一组；四种流输出统计按流号（查询类型减 `STREAM0`）各一组。组的集合是这一组里开着的查询（活动查询表里属于这一组的项）。

集合每变一次，先结束这一组的当前段；新段只在绘制前开：

| 时机 | 动作 |
|---|---|
| `pfnBeginQuery` | 结束组的当前段（若有），把新查询加进组；不开段 |
| `pfnEndQuery` | 结束组的当前段（若有）；这次查询从没有被任何一段覆盖过时记一项零项；把它移出组；不开段 |
| 通道"已开"钩子（每次绘制前的开通道请求都调用） | 每个非空且没有在活动的段的组开一段新的；已有活动段的组不动 |
| 通道"将关"钩子 | 每组结束当前段 |

段结束时，组里每条查询各在待汇集表里记一项（同一池与槽、各自的堆与下标），并记下"已被覆盖"。集合在一段期间不变（每次变动之前都先结束段），因此组里每条查询都从这一段开始起就开着，这一段期间的每次绘制都计进它。

段延到绘制前开，每一段里因此至少有一次绘制。理由是 PanVK 结束遮挡查询的一条路径：`panvk_cmd_end_occlusion_query` 对段内已有绘制的查询（`render.oq.last` 等于这个查询）交给通道结束时收尾；段内没有绘制时走通道外的结束路径，那条路径先 `assert(cmd->state.gfx.render.view_mask == 0)`，再只给首槽置可用 [参考: mesa src/panfrost/vulkan/csf/panvk_vX_cmd_query.c:634-641 与其后的 cs_sync32_set]。多视图通道里断言失败；本驱动生成驱动包时的构建档是 `debugoptimized` 加 `b_ndebug=if-release`，断言在生成的驱动包里生效。去掉断言也不行：其余槽从不置可用，汇集时带 `WAIT` 的结果复制永远等不到。`BeginQuery` 或 `EndQuery` 时开段，下一次集合变动又在任何绘制之前到来时，就会出现段内没有绘制的结束。

`pfnBeginQuery` 与 `pfnEndQuery` 落在通道外时只改集合。一次查询从没有被任何一段覆盖过（全程在通道外，或在通道里开了随即结束、中间没有绘制）时，`pfnEndQuery` 在待汇集表里记一项零项：池为空、槽为 0。汇集不为它复制结果，它在汇集表里的个数为 0，`query_gather` 对个数 0 写 0，照样覆盖写这个下标，不留堆缓冲里上一次的结果。零项不录"开始随即结束"的空段，原因同上：那正是段内没有绘制的结束。待汇集表的入表、同下标作废（按堆与下标，不看池）与排序（空池排在前）对零项仍然适用。

共用段的状态存在活动查询的表项里（`d3d12_cmd_query.h` 的 `struct d3d12_cmd_query_active` 的 `state`、`pool`、`slot`、`slot_count`），组里每条查询存同一份，组的第一条代表这一组。段只在组非空时存在；列表复位清掉活动查询的个数，段随之作废，不另占命令列表对象的内存。段的两态（`enum d3d12_cmd_query_state`）：

| 状态 | 含义 |
|---|---|
| `RESET`（已复位） | 组里没有在活动的段：通道外，或集合刚变、新段尚未开始 |
| `STARTED`（已开始） | 组的共用段已开始，命令缓冲里录过 `cmd_begin_query` |

遮挡组的段一律按精确计数开（`precise` 为真）：同一段可能同时服务遮挡与二值遮挡，二值遮挡的解析经 `query_binary` 把非 0 归成 1，精确计数对它同样正确。流输出统计组的段 `precise` 为假。

上游 `test_virtual_queries` 的调用序列（两堆各四项，三次绘制，第三次不通过深度测试）在改前与改后的录制如下（电脑上的单测按 PanVK 的语义从假后端的调用序列推出，见 [testing.md](testing.md)）：

| 目的下标 | 开着期间的绘制 | 改前计进的绘制 | 改前读数（与开发板相同） | 改后计进的绘制 | 改后读数 |
|---|---|---|---|---|---|
| 二值 0、1、2、3 | 1 2、无、1、2 3 | 无、无、无、无 | 0、0、0、0 | 1 2、无、1、2 3 | 1、0、1、1 |
| 遮挡 0、1、2、3 | 1 2、无、1、2 3 | 1、无、无、2 | 307200、0、0、307200 | 1 2、无、1、2 3 | 614400、0、307200、307200 |

改前每次通道开时各查询各开一段，只有最后开的那一段在计数，任何时刻最多有 4 个 `cmd_begin_query` 未配对；改后任何时刻至多一个，三次绘制前各开一段（共 3 次开始、3 次结束），两堆的 1 号全程在通道外、各记一项零项。

## 两张表

命令列表对象内嵌两张表（`d3d12_cmd_query.h` 的 `struct d3d12_cmd_query_tables`）：

| 表 | 每项 | 用途 |
|---|---|---|
| 活动查询 `active` | 堆、下标、开始时的查询类型、所在组的共用段（两态、池、首槽、槽数）、是否已被覆盖 | 尚未 `EndQuery` 的查询，即各组的集合；通道钩子按它开始与结束各组的段 |
| 待汇集的段 `pending` | 堆、下标、池、槽 | 已结束、尚未写进堆缓冲的段；一段对组里每条查询各一项；池为空的是零项（没有被任何一段覆盖过的查询，汇集不复制、写 0）；汇集之后清空 |

两张表都按需堆分配，列表复位时清个数不释放，销毁时释放。表的容量按 4、8、16…翻倍，主机内存不足时按后端失败处理：进入出错态并经 `pfnSetCommandListErrorCb` 报一次。活动查询表没有固定上限，组的大小只受主机内存限制。

同一张列表里对同一个 `(堆, 下标)` 再次 `pfnBeginQuery` 时，先丢弃这张列表里该下标尚未汇集的段：后一次查询覆盖前一次的结果，D3D12 的 `BeginQuery` 使这一下标的计数从 0 起算（第二次开始之后的结果只含第二次的样本）[推断]。旧段占的槽留在池里，池复位时整池收回。

## 段与槽的来源

遮挡堆与流输出统计堆背后都没有 Vulkan 查询池。段的槽在开段时由命令池持有的虚拟查询池给出（`d3d12_cmd_pool.c` 的 `d3d12_cmd_pool_query_slot` 取一个槽，`d3d12_cmd_pool_query_slot_run` 取 N 个连续槽），按查询种类分两种池：

- 遮挡池给遮挡组，查询池的类型是 `VK_QUERY_TYPE_OCCLUSION`。
- 变换反馈池给四个流输出统计组，查询池的类型是 `VK_QUERY_TYPE_TRANSFORM_FEEDBACK_STREAM_EXT`；开始与结束时带上组的流号，一项结果两个字段。
- 两种各每池 256 个槽，按池的次序线性给出；一个池用完时经后端新建这一种的一个池，并在主机上整池复位之后从它的第 0 槽给出。
- 多视图通道（视图实例化的绘制开的通道，掩码非 0）里一段占 N 个连续槽，N 是通道视图掩码的位数：Vulkan 规定多视图通道里的一次查询从首槽起按视图写 N 个连续下标，只占一个槽会写坏相邻的槽。N 个槽必须来自同一个池，池里剩余的连续槽不够时另建一个池、不跨池拼。段结束时这 N 个槽对组里每条查询各进待汇集表，汇集按（堆，下标）分组求和，结果是各视图的计数之和。段只由绘制前的"通道已开"钩子在通道开着时开，开段时总能读到通道的掩码；通道换掩码要先结束再开，"将关"钩子已把段结束，因此段的槽数总与它所在通道的掩码相符。零项不占槽。规则见[视图实例化的设计](../../cmd-12x/view-instancing/design.md)的"分段查询的连续槽"。
- 命令池复位时各种池在主机上整池复位，下一次分配从第一个池的第 0 槽重新开始；命令池销毁时逐一拆掉。
- 取不到槽时写一行原因（组号、组里开着的查询条数、槽数与返回码），按后端失败处理，不静默丢计数。

复位在主机上做（`query_pool_reset`，Vulkan 的 `vkResetQueryPool`），不在命令缓冲里录。Vulkan 要求查询在开始之前复位：池建成后每个下标处于未初始化状态 [参考: ext-src/vulkan-docs/chapters/queries.adoc:577]。主机复位要求该区间的已提交命令全部完成（VUID-vkResetQueryPool-firstQuery-02741），并要求内部逻辑设备启用 `hostQueryReset`（VUID-vkResetQueryPool-None-02665）[参考: ext-src/vulkan-docs/chapters/queries.adoc:697-704]。命令池在新建池与命令池复位之后整池复位，这时这一池的列表都已结束录制或已随池复位，池上没有已提交而仍在执行的命令。段的槽由这个池给出，因此 `cmd_begin_query` 的 `reset` 参数对分段查询一律为假。

遮挡组的段带精确位（`VK_QUERY_CONTROL_PRECISE_BIT`），按硬件逐个样本统计。Vulkan 规定：没有启用 `occlusionQueryPrecise`，或查询池的类型不是 `VK_QUERY_TYPE_OCCLUSION` 时，`flags` 不得含这一位（VUID-vkCmdBeginQuery-queryType-00800）[参考: ext-src/vulkan-docs/chapters/commonvalidity/query_begin_common.adoc:35-39]；特性的含义见 [参考: ext-src/vulkan-docs/chapters/features.adoc:470]。

## 两个表项

`pfnBeginQuery`（分段查询）：

1. 经 `d3d12_cmd_list_draw_target` 核对录制态并取设备与命令缓冲。这个取用不结束开着的通道：通道开着正是查询要累积的场合。
2. 核对堆：句柄为空或对象没有建出写一行原因、跳过；查询类型与堆的建立类型不对应写一行原因、跳过；`StartIndex` 不小于堆的 `QueryCount` 写一行原因、跳过。
3. 该 `(堆, 下标)` 已经在活动查询表里时写一行原因、跳过。
4. 丢弃这张列表里该下标尚未汇集的段；结束所在组的共用段（组里已开着的查询各记一项待汇集）；追加一条活动查询（状态 `RESET`、没有被覆盖过）。
5. 不开段：新段由下一次绘制前的"通道已开"钩子开。

`pfnEndQuery`（分段查询）：

1. 同样经 `d3d12_cmd_list_draw_target` 取用，不结束通道；核对堆、查询类型与下标。
2. 在活动查询表里找不到 `(堆, 下标)` 时写一行原因、跳过。
3. 结束所在组（按开始时记下的类型）的共用段，这次查询与组里其余开着的查询各记一项待汇集。
4. 这次查询从没有被任何一段覆盖过时，在待汇集表里记一项零项（池为空）。
5. 删去活动查询；不开段，组里还开着的查询由下一次绘制前的钩子开新段。

## 渲染通道的两个钩子

两个钩子由[渲染通道推断](../../render-targets/pass-inference/design.md)的通道代码调用，声明在 `d3d12_cmd_query.h`：

| 钩子 | 调用点 | 动作 |
|---|---|---|
| "通道已开" `d3d12_cmd_query_pass_open` | `d3d12_cmd_pass_open_for_binding_mask`、`d3d12_cmd_pass_open_for_draw` 与 `d3d12_cmd_pass_open_explicit` 开成或沿用通道的出口 | 每个非空的组：共用段没有开始时从命令池取 N 个连续槽（N 是这次开通道的视图掩码的位数，单视图为 1）并开始；已经开始的不动（绑定相同、通道已经开着的请求每次绘制都走到这里） |
| "通道将关" `d3d12_cmd_query_pass_close` | `d3d12_cmd_pass_end` 调后端结束之前 | 每组已经开始的共用段结束，组里每条查询各记一项待汇集 |

没有活动查询时两个钩子什么也不录：后端收到的调用序列与没有遮挡查询时逐条相同。钩子的失败按后端失败处理，进入出错态并报一次；"通道将关"失败时通道保持开着，调用方按结束失败处理。

"通道已开"钩子另有两个不在绘制前的调用点：`d3d12_cmd_pass_open_explicit`（`BeginRenderPass` 开显式通道）与经 `d3d12_cmd_pass_open_for_binding` 开的 UAV 清除小通道（`d3d12_cmd_clear.c`）。两处开的都是单视图通道（掩码 0），在那里开的段即使段内没有绘制，PanVK 的通道外结束路径在单视图下仍然给唯一的槽置可用，不触发多视图断言。多视图通道只由视图实例化的绘制经 `d3d12_cmd_pass_open_for_draw` 开，其中的段都在绘制前开。

## 两处清除小通道不挂钩子

经后端表 `cmd_begin_rendering` 开通道的调用除上表的入口之外还有两处，它们直接调后端、自己写通道已开的标志：`d3d12_cmd_rt.c` 的 `rt_clear_begin_pass`（两种清除与丢弃开的小通道）与 `d3d12_cmd_pass.c` 的 `cmd_pass_pending_execute`（兑现一项待清）。

这两处不挂"通道已开"钩子。清除小通道里没有经过深度模板测试的样本，遮挡计数不受影响。挂上钩子时，每次清除都多开一段、多占命令池一个查询槽、汇集时多复制一次，而这一段的计数恒为 0。

进入这两处之前通道都已结束：这时各组的共用段都已经由"通道将关"钩子结束。两处都经 `d3d12_cmd_pass_end` 结束，"通道将关"钩子仍然生效。

限制：这两处以后改成在通道里录绘制（例如以绘制实现清除）时，必须同时挂"通道已开"钩子。

## 列表关闭时的收尾与汇集

`pfnCloseCommandList` 在结束通道、兑现待清之后、录全局屏障之前调 `d3d12_cmd_query_close`（`d3d12_cmd_list.c` 的 `d3d12_cmd_list_close`）。次序是结束通道 → 兑现待清 → 结束各组的共用段与未结束的查询并汇集 → 全局屏障。

关闭时先结束各组的共用段；还活动的查询（没有 `EndQuery`）按 `pfnEndQuery` 的规则结束（没有被覆盖过的记零项），并写一行原因（`... was not ended before close, it is ended now`），随后删去。查完活动查询表之后汇集待汇集的段。出错态的关闭仍经 `d3d12_cmd_pass_end` 结束开着的通道，但不再录查询的结束、汇集与关闭前的全局屏障；待汇集表随列表复位作废。

汇集的时机有两处：列表关闭时，以及遮挡堆与流输出统计堆的 `pfnResolveQueryData` 之前。解析常录在另一张列表里（例如下一帧），因此段的结果必须在关闭这张列表时先写进堆的缓冲。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 查询的结果按段录制，不在 `pfnBeginQuery` 与 `pfnEndQuery` 处结束渲染通道 | 瓦片式 GPU 每结束一次通道都要写回并重新载入整块瓦片，一帧几十到几百次查询时代价不可接受 | 在开始与结束处结束通道，一段记在一个槽上 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:5015-5135、17356-17645] |
| 同一组开着的查询共用一段，集合每变一次先结束当前段 | 后端一个命令缓冲里每组只有一个计数目标，同时开两个 Vulkan 查询时只有最后开的在计数、结束任何一个都关掉计数；Vulkan 同样不允许同类型（带流号的为同一流号）的两个查询同时活动 | 照 vkd3d-proton 每个 D3D12 查询各开一段（依赖驱动容忍同时活动） | [参考: mesa src/panfrost/vulkan/csf/panvk_vX_cmd_query.c 的 panvk_cmd_begin_occlusion_query、panvk_cmd_end_occlusion_query、panvk_cmd_begin_xfb_query]、[参考: ext-src/vulkan-docs/chapters/queries.adoc:862-865、950-954]、[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:15261-15435] |
| 流输出统计按流号各一组 | 后端每个流一个报告地址；不同流的查询可以同时活动，分组到流即可，不必与别的流互相打断 | 四个流合成一组 | [参考: 同上 panvk_cmd_begin_xfb_query]、[参考: ext-src/vulkan-docs/chapters/queries.adoc:950-954] |
| 没有被任何一段覆盖过的查询在 `EndQuery` 记一项零项（池为空，汇集个数 0、着色器写 0） | 汇集只覆盖写待汇集表里有项的下标；没有项时堆缓冲留着上一次的结果，解析会读到旧值。不录"开始随即结束"的空段：那是段内没有绘制的结束，PanVK 在多视图通道里断言失败、其余槽不置可用 | 补录一段空段；不录段、解析时按下标清零（要另一次计算派发或拷贝） | [参考: mesa src/panfrost/vulkan/csf/panvk_vX_cmd_query.c:634-641]、[推断] |
| 段的槽由命令池的虚拟查询池给出，池在新建与命令池复位之后整池主机复位 | Vulkan 要求查询在开始之前复位 [参考: ext-src/vulkan-docs/chapters/queries.adoc:577]；主机复位要求该区间的已提交命令全部完成（VUID-vkResetQueryPool-firstQuery-02741），命令池在新建与复位之后做整池复位时池上没有已提交而仍在执行的命令；命令缓冲里按区间复位要求区间里的查询都不处于活动状态（VUID-vkCmdResetQueryPool-None-02841），而列表一侧的段状态在录制点看不到 | 在 `cmd_begin_query` 里复位这一个槽 | [参考: ext-src/vulkan-docs/chapters/queries.adoc:577、648、697-704] |
| 段只由绘制前的"通道已开"钩子开，`BeginQuery`、`EndQuery` 与"将关"钩子只结束段并改集合 | 每一段里至少有一次绘制，PanVK 结束时走通道结束的收尾，不走段内没有绘制时的通道外路径（多视图通道里断言失败、只置首槽可用）；开段时掩码已知，不必事后作废重取 | 在 `BeginQuery` 与 `EndQuery` 处开段（下一次集合变动若在绘制之前，段内就没有绘制） | [参考: mesa src/panfrost/vulkan/csf/panvk_vX_cmd_query.c:634-641] |
| 同一下标再次开始时丢弃这张列表里尚未汇集的段 | D3D12 的 `BeginQuery` 使这个下标的计数从 0 起算，后一次查询覆盖前一次的结果；保留旧段会让求和结果包含两次查询 | 同一下标的各段累加 | [推断] |
| 两处清除小通道不挂"通道已开"钩子 | 清除小通道里没有经过深度模板测试的样本，计数不受影响；挂上时每次清除多开一段、结果恒为 0 | 三处都挂钩子 | 本文"两处清除小通道不挂钩子" |
| 关闭时未结束的查询按 `pfnEndQuery` 的规则结束并写一行原因 | 结果必须写进堆的缓冲，解析可能在另一张列表里；只写原因不结束会让这一段的结果永远缺 | 关闭时报错并丢弃这一段 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:5118-5135、6870]、[推断] |
| 遮挡组的段一律带精确位 | 同一段可能同时服务遮挡与二值遮挡，遮挡要逐个样本计数；二值遮挡的解析把非 0 归成 1，精确计数对它同样正确；没有启用 `occlusionQueryPrecise` 或查询池不是遮挡类型时不得带这一位（VUID-vkCmdBeginQuery-queryType-00800） | 二值遮挡不带精确位（共用段后同一段要服务两类查询，做不到） | [参考: ext-src/vulkan-docs/chapters/commonvalidity/query_begin_common.adoc:35-39]、[参考: ext-src/vulkan-docs/chapters/features.adoc:470] |
