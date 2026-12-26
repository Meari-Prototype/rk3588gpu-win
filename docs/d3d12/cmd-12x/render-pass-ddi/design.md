# 渲染通道接口的设计

本文件写显式渲染通道两个入口的判定次序与理由：上光栅与槽位、加载方式与清除值、深度模板的面、显式通道与推断的关系、存储一律 `STORE` 与解析的位置、挂起与恢复、不受谓词控制。判定在 mesa 的 `src/panfrost/d3d12/d3d12_rpass_rules.h`（纯函数，header-only），按计划操作命令列表在 `src/panfrost/d3d12/d3d12_cmd_rpass.c` 与 `d3d12_cmd_pass.c`。

两个入口的 DDI 原型、计划结构、日志行见 [reference.md](reference.md)；运行时对层级与表的核对、通道里允许与不允许的命令见 [platform.md](platform.md)；推断的一侧（没有显式通道时按绑定开通道）见[渲染通道推断的设计](../../render-targets/pass-inference/design.md)。

## 入口的次序

`pfnBeginRenderPass` 的次序固定：

1. 写关键行（渲染目标个数、标志、各项的开始与结束类型），只在第一次调用时写。
2. 经 `d3d12_cmd_list_dispatch_target` 取列表、设备与当前命令缓冲。这一步按转换表核对录制态，并结束开着的推断通道、兑现全部待清——这些命令与清除不能落在通道里。
3. 只对图形队列的直接列表有效：计算与拷贝列表写一行原因、忽略。Bundle 由公共解析拒绝（运行时不把这一项交给 Bundle）。
4. 已有一个显式通道未结束时，写一行原因，先按 `pfnEndRenderPass` 的规则收掉旧的（挂起的结束不解析），再按这一次的输入继续。
5. 深度模板句柄先读一次视图记录：取格式的平面数（`d3d12_format_plane_count`）决定模板面是否存在，取 DSV 的只读标志。句柄不在 DSV 堆里或记录为空时这一面按没有深度模板处理、通道仍然开，并写一行原因。带 `BIND_READ_ONLY_DEPTH`（0x8）或 `BIND_READ_ONLY_STENCIL`（0x10）而 DSV 没有对应的只读标志时，写一行原因并把这一位从交给规则头的标志里去掉。
6. 规则头出计划（`d3d12_rpass_plan_make`）。计划出错时写一行原因（原因短语、字段名、下标与取值、个数与标志）并忽略这一次调用；未知标志位只写一行，仍然开通道。
7. 按上光栅的颜色描述符建绑定快照，装成列表的当前绑定（`d3d12_cmd_rt_targets_fill`，与设渲染目标同一处建法）。分配失败写一行原因，这一次请求不成立。
8. 立刻开 Vulkan 渲染（`d3d12_cmd_pass_open_explicit`）：渲染参数仍由绑定快照算（与绘制一侧的开通道请求同一份规则），再按计划改各颜色槽与深度模板两面的加载方式与清除值、去掉不挂的面。开失败按后端失败处理。
9. 记下显式状态（激活、挂起、两面是否挂、标志原值）与解析清单的深拷贝。

`pfnEndRenderPass` 的次序：

1. 经公共解析取列表（它已结束开着的 Vulkan 渲染，通道状态记为已关）。没有显式通道时写一行原因、忽略，不进入出错态。
2. 写关键行（清单项数与标志），只在第一次调用时写。
3. 结束 Vulkan 渲染（已关时是空操作，防御保留）——失败时状态留着，关闭时的收尾再结束一次。
4. 不带挂起位时按清单逐项、逐子资源调 `d3d12_cmd_resolve_record`，谓词区间不开。
5. 清空绑定快照（渲染目标与深度模板视图不传播出通道）、显式状态与清单。

## 上光栅与槽位

开始访问决定一张附件是否上光栅，规则照规格原文（`RenderPasses.md` 第 607～640 行）：

> Surfaces listed in BeginPass in the following access modes will be bound for raster/depth/stencil, as if OMSetRenderTargets() was called at BeginRenderPass()

[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:611-621]

| 开始访问 | 颜色附件 | 深度或模板面 |
|---|---|---|
| `DISCARD`、`PRESERVE`、`CLEAR` | 上光栅 | 上光栅 |
| `PRESERVE_LOCAL_RENDER` | 上光栅 | 上光栅 |
| `PRESERVE_LOCAL_SRV` | 不上光栅 | 带该面的只读标志时上光栅，否则不上 |
| `PRESERVE_LOCAL_UAV`、`NO_ACCESS` | 不上光栅 | 不上光栅 |

上光栅的颜色附件按在描述数组里出现的次序、不留空位排成槽位 0、1……，槽位 i 对应管线状态的渲染目标槽位 i。规格第 640 行的例子：五项里第 2、4 项上光栅，对应管线状态的槽位 0、1。本驱动的计划里，`color[i].desc_index` 是槽位 i 在描述数组里的下标，建快照时按它取描述符。

深度与模板两面各自判：一面 `NO_ACCESS`、另一面上光栅时 DSV 照绑、只开一面（`RenderPasses.md` 第 366～373 行）。DSV 的格式没有模板面（单平面格式）时模板一面不挂，它的结束访问也不进解析清单。

不上光栅的附件仍要按它的开始访问准备内容（例如 `DISCARD` 表示内容可以丢弃）：本驱动不为它做任何动作，也不把它挂进通道。代价：`DISCARD` 不省掉一次写回，`PRESERVE_LOCAL_*` 的局部优化不生效。限制：层级 1 不要求用 `PRESERVE_LOCAL_*` 的 `AdditionalWidth` 与 `AdditionalHeight`（`RenderPasses.md` 第 711～738 行只把它们列为可以进行的优化），本驱动不用它们。

## 加载方式与清除值

上光栅的附件按开始访问取加载方式：

| 开始访问 | 加载方式 |
|---|---|
| `DISCARD` | `DONT_CARE` |
| `CLEAR` | `CLEAR`，带应用的清除值 |
| 其余上光栅的取值 | `LOAD` |

带恢复位（`RESUMING_PASS`，0x2）时全部取 `LOAD`，不看开始访问。恢复的通道从内存取回挂起时留在附件里的内容（`RenderPasses.md` 第 558～582 行）。

清除值与通道里有没有绘制无关：规格写明"This clear occurs whether or not the resource is interacted with any further in the Render Pass"（第 352～360 行），因此 `CLEAR` 的附件即使通道里不画也按清除值加载。颜色清除值照 `ClearValue.Color` 的四个浮点逐位复制；深度与模板的清除值取各自开始访问里的 `DepthStencil.Depth` 与 `.Stencil`，只在对应的面挂上且加载方式为 `CLEAR` 时有效。

加载方式的常量与 `VkAttachmentLoadOp` 的取值相等（`d3d12_draw_types.h` 的 `D3D12_DRAW_LOAD_OP_*`），换算处不作映射。

## 存储一律 STORE

各附件的存储方式一律 `STORE`，计划里不记结束访问的存储方式。理由按"状态、结果、做法"三项写：

- 当显式通道中途被屏障、查询、立即写入这类命令断开时（规格允许这些命令落在通道里，`RenderPasses.md` 第 254～300 行），通道会结束一次并在下一次绘制前按绑定重开。
- 重开时只能按 `LOAD` 取回内容：Vulkan 的附件加载方式在开通道时就要定，本驱动不为同一附件保留两份内容。
- 因此存储方式必须在开通道时就写成不会丢内容的取值。`STORE` 在任何情形下都保住通道里写进的内容；按结束访问取 `DONT_CARE` 会在断开时丢掉已经写入的内容。
- 做法：换算处写定 `STORE`；`DISCARD` 与 `NO_ACCESS` 的结束访问因此不省写回。

代价：结束访问为 `DISCARD` 的附件多一次写回，`PRESERVE_LOCAL_*` 的片上解析不用。

另一种做法是按结束访问取 `DONT_CARE`、把解析挂在附件上（分块渲染的原生收益最大）。本驱动无法保证显式通道不被断开，因此不采用。

## 解析的位置

结束访问为 `RESOLVE` 的项在 `EndRenderPass` 里做，位置在最后一次结束 Vulkan 渲染之后：

- 规则头把每一项的解析参数（目的资源、目的子资源、目的坐标、源资源、源子资源、源矩形、格式、方式）记进计划，不带挂起位时进清单，次序为颜色（按描述下标的次序）、深度、模板。
- `BeginRenderPass` 把清单与每一项的子资源参数数组深拷贝一份：应用的数组在 `EndRenderPass` 之前可以改写，规则头记的是入口参数里的指针。
- `EndRenderPass` 结束 Vulkan 渲染之后，逐项、逐子资源调 `d3d12_cmd_resolve_record`。源矩形四个字段全 0 时交空指针表示整个子资源；格式与方式取参数里的原值。

与 vkd3d-proton 的差别：vkd3d-proton 在第一次绘制或结束通道时才开 Vulkan 渲染，本驱动在 `BeginRenderPass` 就开。理由：本驱动的通道推断以"开着的通道 + 绑定快照"为状态，开在入口处使显式通道与推断的绘制共用同一条重开路径，不必另记"欠着的清除"与"欠着的开通道"。代价：空通道多一次加载与一次写回。

解析的做法与 vkd3d-proton 不开 `tiler_suspend_resume_relax_load_store_op` 时相同：解析在通道之外单独录（`CmdResolveImage2`），不挂成通道末的解析附件。代价：分块渲染的片上解析不用；收益是解析与通道的开合无关，应用的解析调用与通道的结束次序不必核对。

## 挂起与恢复

规格的"Suspend and Resume"一节（`RenderPasses.md` 第 558～582 行）要求：挂起的通道必须是命令列表里最后一个通道，恢复的通道必须是下一个命令列表里第一个通道，二者之间没有 GPU 命令。按此，本驱动：

- 挂起的结束（`SUSPENDING_PASS`，0x1）不做解析，写一行详细行（清单项数、留给恢复通道的项数、标志）。挂起的位不进 Vulkan 的通道状态——Vulkan 的 `vkCmdEndRendering` 没有"挂起"这一语义，通道结束就是结束。
- 恢复的开始（`RESUMING_PASS`，0x2）全部按 `LOAD`，不看开始访问；深度模板按这一次输入判定的面挂（不沿用挂起通道的面）。
- 结束时规则头不把解析项收进清单；逻辑上的结束访问取最后一个不带挂起的通道，那一次的清单里有这几项。因此挂起与恢复两侧的解析清单不会各做一次。

规格写明"Unneeded suspend/resume will not cause any rendering issues"：不必要的挂起或恢复不改变画面。本驱动因此不对挂起与恢复的配对做核对，只按位改加载方式与解析。

## 不受谓词控制

D3D12 的条件渲染名单里没有渲染通道：`BeginRenderPass` 的清除与 `EndRenderPass` 的解析都不在条件渲染的控制范围内。

- 开通道的 `CLEAR` 加载本身就不在谓词区间里（它是通道的参数，不是一条受谓词控制的命令）。
- 解析经 `d3d12_cmd_resolve_record` 时谓词参数传假：这一路读都不读谓词状态，录进后端的调用与没有谓词时相同。
- 因此应用在打开谓词之后结束一个带解析的通道，解析仍然执行。依据是规格的谓词名单：受 `SetPredication` 控制的命令只有两类绘制、`Dispatch`、`CopySubresourceRegion`、`CopyResource`、`CopyTiles`、`ResolveSubresource`、四种清除与 `ExecuteIndirect`；`BeginRenderPass` 与 `EndRenderPass` 不在名单里，`ResolveQueryData`、`BeginQuery` 与 `EndQuery` 也不受控制 [参考: ext-src/DirectX-Specs/d3d/CountersAndQueries.md:494-525]。

## 显式通道与推断的关系

两者共用命令列表里的通道状态（`struct d3d12_cmd_pass`）与渲染目标绑定快照：

| 情形 | 行为 |
|---|---|
| `BeginRenderPass` | 公共解析结束开着的推断通道并兑现待清，再开显式通道。待清不并入显式通道：加载方式只由应用的开始访问决定 |
| 通道里被屏障、查询、立即写入等断开 | 那些命令经公共解析结束通道；下一次绘制前，绘制一侧按当前绑定重开，加载一律 `LOAD` |
| 断开后重开的面 | 按显式通道记下的两面挂（`explicit_depth`、`explicit_stencil`），不受 DSV 格式的平面数影响 |
| 通道里的视图掩码 | 显式通道在入口处开成单视图（掩码 0）；视图实例化的绘制把有效掩码计算出来之后，与开着的通道掩码不同就结束再按掩码重开 |
| 没有附件时的层数 | 入口处还不知道之后绑的管线，按不写层号开 1 层；之后每次绘制按绑定的管线计算要的层数（管线写层号或带视图实例化取 256，否则取 1），与开着的通道不同就结束这次 Vulkan 渲染、以要的层数重开，写一行 `explicit render pass without attachments reopened on layers <旧> -> <新>`。显式标志与记下的两面不变，强制采样数不交。有附件时层数随附件定下，不重开 |
| 通道里的矩形清除 | 多视图通道里先结束通道，再走清除自己的小通道（掩码 0） |
| `EndRenderPass` | 结束 Vulkan 渲染、解析、清空快照与状态；之后按推断开通道 |

没有附件时按管线结束再开的理由：平铺架构上平铺器为通道的每一层建分块列表，平铺器堆的占用随层数线性增长，256 层的无附件通道会把平铺器堆用满（开发板实测 64 块全部用完后设备移除）；不写层号的管线只画进 0 号层，取 1 不改变结果；没有附件时结束再开不涉及任何附件的加载与存储，对 D3D12 的结果没有可见影响。层数的判定与推断的通道同一处，见[渲染通道推断的设计](../../render-targets/pass-inference/design.md)的"无附件通道的层数"。挂起与恢复只看 `EndRenderPass` 与下一个 `BeginRenderPass` 的标志（`d3d12_cmd_rpass.c` 的 `rpass_finish` 在最后一次结束 Vulkan 渲染之后解析或跳过解析），与通道里结束再开几次无关；结束与重开经同一对"通道将关""通道已开"钩子，查询段仍然成对。

`EndRenderPass` 之后的绑定是空的（规格写明 RTV 与 DSV"are *not* propagated out to the Command List; they are in an undefined state following the Render Pass"，第 180～186 行），下一次绘制按新的绑定开通道。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 在 `BeginRenderPass` 立即开 Vulkan 渲染 | 推断以"开着的通道 + 绑定快照"为状态，开在入口处使显式通道与推断共用同一条重开路径，不必另记欠着的清除与开通道 | 到第一次绘制或 `EndRenderPass` 时才开（vkd3d-proton 的做法） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:20664-20950] |
| 存储一律 `STORE`，结束访问的存储方式不进计划 | 通道中途会被屏障、查询等断开，重开只能 `LOAD`，按 `DONT_CARE` 存会丢内容 | 按结束访问取 `DONT_CARE`，解析挂成通道末的解析附件 | [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:254-300、558-582] |
| 解析在最后一次结束 Vulkan 渲染之后逐项录 | 解析与通道的开合无关；应用的解析调用与通道的结束次序不必核对 | 解析挂成通道末的解析附件 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:20850-21000] |
| 解析清单与子资源参数深拷贝 | 应用在 `EndRenderPass` 之前可以改写传给 `BeginRenderPass` 的数组 | 只记指针 | 应用侧 API 的取值生命周期 |
| 挂起不做解析、恢复全部 `LOAD`，不对配对做核对 | 规格的挂起与恢复只要求两侧相接，不必要的挂起与恢复不改变画面 | 核对挂起与恢复的配对，不符时拒绝 | [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:558-582] |
| 解析不开谓词区间 | 渲染通道不在条件渲染的名单里，解析是通道结束的一部分 | 按 `ResolveSubresource` 的规则受谓词控制 | [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:212-250] |
| 只读标志的另一半条件由入口核（描述符必须是该面只读的 DSV） | 规则头只取得标志，取得不到描述符的记录；描述符的记录在入口处读一次 | 在规则头里读描述符记录（规则头是纯函数） | [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:366-373] |
