# 命令列表的设计

本文件写命令列表建立参数与复位参数的校验规则、列表四个状态的转换表、命令掩码常量、列表对象的生命周期、计算根参数的两份状态与错误回报。判定收在 `src/panfrost/d3d12/d3d12_cmd_rules.h`：纯函数不做系统调用、不写日志；拒绝时把字段名、该字段的原值、原因短语与调用方返回的 `HRESULT` 交给调用方。接口与日志行见 [reference.md](reference.md)；0040 起的 DDI 模型与运行时的调用次序见 [platform.md](platform.md)。

## 建立参数的校验规则

建命令列表的参数是 `Type`、`QueueFlags`、`ID`、`CommandListFlags` 与 `NodeMask`（`D3D12DDIARG_CREATE_COMMAND_LIST_0040`）[SDK: um/d3d12umddi.h:6615-6621]。校验次序固定：参数指针、`Type`、`QueueFlags`、`CommandListFlags`、`NodeMask`；一处的拒绝不再看后面的字段。`ID` 是运行时的标识，不校验。

| 字段 | 接受的取值 | 拒绝原因（`reason`） | 返回码 |
|---|---|---|---|
| `Type` | 0（`D3D12DDI_COMMAND_LIST_TYPE_DIRECT`）与 1（`D3D12DDI_COMMAND_LIST_TYPE_BUNDLE`） | `is not D3D12DDI_COMMAND_LIST_TYPE_DIRECT` | `E_INVALIDARG` |
| `QueueFlags` | 0x1～0x7：3D、COMPUTE、COPY 三位的任意非空组合；或恰有一个视频位（0x10 解码、0x20 视频处理、0x40 编码），可带其余三类位 | 同命令录制器（见[命令分配器的设计](../allocators/design.md)的"校验规则（命令录制器）"） | `E_INVALIDARG` |
| `CommandListFlags` | 0、`0x1`、`0x2`、`0x3`：记下，0x1 决定这一步建不建历史缓冲 | `has unknown bits` | `E_INVALIDARG` |
| `NodeMask` | 0、1 | `is not 0 or 1` | `E_INVALIDARG` |

- 列表的类型只有直接（DIRECT）与 Bundle 两种；计算列表与复制列表由 `QueueFlags` 区分 [SDK: um/d3d12umddi.h:1425-1428]。两种类型都建：Bundle 与直接列表共用同一张命令列表表与状态门，但不建 PanVK 命令缓冲，录制的产物是列表自己的命令包，由直接列表的 `ExecuteBundle` 按次序重放（[Bundle 的设计](../../draw/bundles/design.md)）。
- `QueueFlags` 是能力集，一个取值里可以同时有三类位中的几位；列表的队列类型取其中最高的一位（3D 高于 COMPUTE，COMPUTE 高于 COPY），由 `d3d12_queue_flags_type` 给出（见[命令队列的设计](../../queues/command-queues/design.md)的"队列类型"）。开发板实测：计算队列与计算列表的 `QueueFlags` 都是 0x6。列表对象记下原值，建成行写原值；建成行按队列类型各写第一次，之后只在详细开关下写。
- `CommandListFlags` 的两位是 `ENABLE_MARKERS`（0x1）与 `ENABLE_FULLPIPELINE_MARKERS`（0x2）[SDK: um/d3d12umddi.h:790-794]。两位都记进列表对象；只有 0x1 参与标记的判定：判定为开时这张列表建自己的历史缓冲并记标记（[ETW 标记的设计](../../integration/etw-markers/design.md)的"列表一侧的资源与生命周期"），只带 0x2 按不带标记处理。
- 拒绝时调用方写一行对象、字段与取值，返回错误结构里的 `HRESULT`；同一原因仅在第一次出现时写出，此后仅计数。

## 复位参数的校验规则

复位命令列表的参数是 `hDrvCommandRecorder`、`ID` 与 `CommandListFlags`（`D3D12DDIARG_RESETCOMMANDLIST_0040`）[SDK: um/d3d12umddi.h:6538-6542]。

| 判定 | 接受的取值 | 拒绝原因（`reason`） | 返回码 |
|---|---|---|---|
| `CommandListFlags` | 0、`0x1`、`0x2`、`0x3`：记下，0x1 决定这一步建不建历史缓冲 | `has unknown bits` | `E_INVALIDARG` |

- 复位只查 `CommandListFlags`，不比对录制器与列表的 `QueueFlags`。复位参数里的 `CommandListFlags` 也决定这一次录制记不记标记：带 0x1 时清标记计数、写开始时间戳，资源不重建（[ETW 标记的设计](../../integration/etw-markers/design.md)）。微软 compute-only 示例驱动的 Reset 只从录制器取目标池，命令缓冲按列表自己的 `QueueFlags` 取 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandList.cpp:51-86]；分配器与列表类型的配对由运行时在 API 层核对（vkd3d-proton 在 API 层查 `allocator_impl->type != list->type`）[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:7256-7260]。开发板实测：运行时给计算列表（0x6）的录制器是 0x7，两边原值不同。
- 复位成功的一行写两边的原值，按列表的队列类型各写第一次：运行时给每类列表的录制器什么取值，从这一行读出（[reference.md](reference.md)的"日志行"）。
- 录制器当前没有目标池是对象状态，不在这份判定里：由命令池一方拒绝。
- 复位从录制器当前的目标命令池取用命令缓冲并重新开始录制；关闭后旧命令缓冲留在池里，不复用。

## 状态转换

命令列表有四个状态：已建（对象建成、还没有命令缓冲）、录制、已关闭、出错。出错指录制中后端失败、错误已经报告一次，列表仍在录制中；已关闭指命令缓冲已经结束，这一次录制有没有出错记在可提交对象的 `closed` 上（无错关闭才为真）。规则照 vkd3d-proton：开始录制只看"是否在录制中"，Close 无论录制中有没有出错都结束命令缓冲、离开录制 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6880-6911、7262-7266]。转换表收在 `d3d12_cmd_rules.h`，四个状态与四个事件的全部组合如下：

| 状态＼事件 | 复位 | 录制入口 | 关闭 | 后端失败 |
|---|---|---|---|---|
| 已建 | 进入录制 | 拒绝 | 拒绝 | 拒绝 |
| 录制 | 拒绝 | 保持录制 | 进入已关闭 | 进入出错 |
| 已关闭 | 进入录制 | 拒绝 | 拒绝 | 拒绝 |
| 出错 | 拒绝 | 忽略（保持出错） | 进入已关闭 | 拒绝 |

- 复位事件是 `pfnResetCommandList`；录制入口是命令列表表里向命令缓冲写入的各项（派发、拷贝、屏障等）；关闭事件是 `pfnCloseCommandList`；后端失败只在录制入口执行期间发生。
- 转换表函数接受时写出下一状态；拒绝时调用方写一行原因，状态不变，下一状态不写。
- 出错态的录制入口按"忽略"接受：状态仍是出错，调用方看下一状态即可判断这一次调用没有产生效果。错误只经 `pfnSetCommandListErrorCb`（运行时命令列表句柄与 `HRESULT`）报告一次，此后的录制入口不再报告。
- 出错态的关闭不录屏障，命令缓冲还没有结束时仍结束它，进入已关闭态；`closed` 保持假，提交据此整批拒绝。之后可以复位、重新录制，复位成功时错误标记清零。
- 录制态与出错态都还在录制中，复位被拒：写一行原因，并经 `pfnSetCommandListErrorCb` 报 `E_FAIL`（vkd3d-proton 的 Reset 对录制中的列表回 `E_FAIL`）。入口没有返回值，不报运行时就不知道复位没有发生。
- 已建的列表在第一次复位之前没有命令缓冲，此时的录制入口被拒绝；表外的状态值与事件值一律拒绝。

## 阶段与访问掩码

命令后端项（屏障、拷贝等经设备后端表调用的各项）的阶段与访问参数是 64 位掩码。常量 `D3D12_CMD_STAGE_*` 与 `D3D12_CMD_ACCESS_*` 收在 `d3d12_cmd_rules.h`，取值与 Vulkan 的 `VkPipelineStageFlagBits2`、`VkAccessFlagBits2`（`include/vulkan/vulkan_core.h`）逐位相同；PanVK 一侧的实现以编译期断言核对相等。掩码按原样交给 Vulkan 的屏障入口，不经过换算。视频、光线追踪等扩展位本驱动用不到，没有定义。

## 列表对象的生命周期

列表对象就地构造在运行时给的私有内存（句柄的 `pDrvPrivate`）里，本模块不另行分配对象本身。对象记魔数，销毁与状态查询据此判断是否建出；建立失败的路径上对象保持零值，运行时随后调销毁入口时只写一行原因。

对象以可提交对象（`struct d3d12_queue_submittable`，`d3d12_queue.h`）为首成员：提交入口把句柄的 `pDrvPrivate` 直接当作该结构读，逐张校验后把命令缓冲交给队列。可提交对象承载四样：魔数；`closed`（只在无错关闭后为真）；类型与 `QueueFlags`（提交时按队列类型与队列配对）；`cmdbufs` 指向对象内一个单元素数组、`cmdbuf_count` 为 1（一张列表一条命令缓冲）；`query_heaps` 与 `query_heap_count` 是这次录制里 `BeginQuery`、`EndQuery` 与 `ResolveQueryData` 用到、当时还没有初始化、需要首次提交初始化的查询堆，即两类管线统计堆（经 `d3d12_cmd_list_track_query_heap` 记下，同一个堆只记一次，复位清空、销毁释放；提交时据此初始化，见[时间戳查询](../timestamp-queries/design.md)的"查询池的初始化"）。时间戳堆与内联堆不需要这一步，不记进这张表。建立之后 `closed` 为假、条数为 0：未关闭与没有命令缓冲的列表整批拒绝（[提交](../../queues/submission/design.md)）。

建立次序：`pfnCalcPrivateCommandListSize` 回对象字节数 → `pfnCreateCommandList` 校验参数（[design.md](design.md)"校验规则"）→ 对象就地构造（状态"已建"）→ 经适配器的只读查询取 0 号命令列表表的运行时表句柄，调运行时的 `pfnSetCommandListDDITableCb(hRTCommandList, 句柄)` 选表 → 写一行建成行。运行时按表号 0 填命令列表表（开发板实测 `TableNum=0`、`TableSize=600`）；句柄为空时不调回调，写一行原因。运行时在 `D3D12CreateDevice` 结束时就关适配器，设备此后仍建命令列表：设备存活期间持有适配器对象的一个引用（[设备创建与销毁](../../loading/device/design.md)的"设备对象"、[适配器入口](../../loading/adapter/design.md)的"适配器对象的生存期"），适配器在填表时把句柄记进自己的对象，`CloseAdapter` 之后这次只读查询读到的对象仍然有效。

复位与关闭经命令池一方的三个入口（[命令分配器](../allocators/design.md)的"命令缓冲的归属"）：

- 复位（转换表接受时）：取录制器的目标池，经 `d3d12_cmd_pool_acquire` 取用命令缓冲并开始录制；成功后进入录制态，`cmdbufs` 指向当前命令缓冲，列表记下这个池。根参数的两份状态跟着复位走（见[下节](#计算根参数的两份状态)）。失败（录制中复位、录制器没有目标池、参数不合格、同一池已在给另一张列表录制、后端取用失败）时状态不变，原因写一行并经 `pfnSetCommandListErrorCb` 回报 `E_FAIL`、`E_INVALIDARG` 或后端的 `HRESULT`。
- 关闭（录制态与出错态）：录制态先经后端表的 `cmd_barrier` 录一条全局屏障（取值见下节），再经 `d3d12_cmd_pool_recording_end` 结束命令缓冲（只结束一次，失败时进入出错态），进入已关闭态；无错时置 `closed`。结束之后列表不再持有池指针（照 vkd3d-proton 关闭时清 `list->allocator`）[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6896-6901]：池只在录制期间被列表引用。
- 销毁（任何状态）：还在录制中时经 `d3d12_cmd_pool_release_recording` 只解除登记，命令缓冲不交还——录制到一半的命令缓冲留在池的"已用"链表，由池复位或池销毁收尾。已关闭的列表不持有池指针，池先于列表销毁时，列表销毁不读池对象。
- 池先于列表销毁（录制中）：池一方调 `d3d12_cmd_list_pool_destroyed`，列表丢掉池与命令缓冲的指针（命令缓冲随池收回，可提交对象 0 条）、渲染通道视为已关、录制态进入出错态。这一路不经回调上报：应用违反了分配器的生命周期，vkd3d-proton 在同一处只清列表一侧的指针 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:2635-2642]；写一行原因。此后的关闭不再结束命令缓冲，复位从录制器当时的目标池重新取用。

已建（第一次复位之前）的列表没有命令缓冲，此时调到的录制入口与关闭按转换表拒绝。

## 视频命令列表

三种视频命令列表按 `QueueFlags` 的队列类型分派，四态与转换表与 3D 列表相同：

- 解码与编码列表是独立对象（`d3d12_video_list.c`、`d3d12_video_list.h`，魔数 `VLST`），以可提交对象为首成员，就地构造在运行时给的私有内存里。`pfnCalcPrivateCommandListSize` 对这两类返回 3D 对象与视频对象中较大的字节数。
- 解码与编码列表的录制结果不是 PanVK 命令缓冲，而是命令分配器 CPU 内存区里的一串记录（`d3d12_video_cmd.h`）。列表只记第一条、最后一条与条数；复位清这三项与当前伴随段，不清内存区，因此执行之后、GPU 完成之前可以复位列表，上一次的记录保持有效到池复位。
- 伴随段的命令缓冲属于分配器：录制时第一次取用时开一段，上一条记录不是伴随段时再开一段，关闭时结束仍开着的那一段。列表不交还命令缓冲；池复位与池销毁是仅有的回收点。池先于列表销毁时，分配器调 `d3d12_video_list_pool_destroyed`，列表丢掉池与记录的指针并进入出错态，不经回调上报。
- 处理列表仍由本文件的 3D 列表对象承载，背后是一条 PanVK 命令缓冲，建列表时选处理列表表。关闭、复位、丢弃、标记、资源屏障与增强屏障六项直接装 3D 列表表的同名实现。
- 三张列表表的受保护会话与两个扩展命令共用 `d3d12_video_list_cmds.c` 的实现，按对象魔数分派到视频列表或 3D 列表的出错路径。列表一级的 11 个永久桩（三张表各两个视频扩展命令、编码表另有运动估计与运动矢量解析、三张表各一项受保护会话）调到时置列表错误 `E_NOTIMPL` 并写成员名，同一张列表的同一段录制只报第一次。受保护会话的空句柄是规范要求的"写非受保护资源之前"的调用，接受且不写日志。
- 建列表时经适配器的只读查询取这一类列表表的运行时表句柄，调 `pfnSetCommandListDDITableCb` 选表。三张视频列表表的表号在开发板上都是 0；句柄为空时不调回调、写一行原因，列表仍然建成。

列表的队列类型由 `d3d12_video_list_queue_type` 返回那一个视频位（去掉附带的 3D、计算、复制位），提交一侧按它与队列的类型配对。完整设计见[视频队列与执行的设计](../../../video/d3d12-video/queue/design.md)。

## 文件划分与钩子表

命令列表对象的实现分在两个文件，对象本身在两者共用的私有头里：

| 文件 | 内容 |
|---|---|
| `d3d12_cmd_list.c` | 生命周期（建、拆、复位、关闭）与选表；命令列表表里的设管线状态、设标记、设受保护资源会话、`SetDescriptorHeaps`、计算与图形根参数十四项与 `ClearRootArguments`；待建批的可写指针 `d3d12_cmd_list_rt_batch_rw`；钩子表的实例 |
| `d3d12_cmd_list_state.c` | 状态层：录制入口的状态解析（`cmd_list_record_target` 与四个对外解析函数）与 Bundle 的允许清单、出错上报（`d3d12_cmd_list_enter_error`、`d3d12_cmd_list_report_error`、`d3d12_cmd_list_backend_failed`）、查询堆与保留资源的记账、待建批的冲刷、列表内容的访问器、池销毁时的收尾与视频处理硬件段 |
| `d3d12_cmd_list_state.h` | 私有头，只给上面两个文件包含：魔数与 `struct d3d12_cmd_list`、钩子表 `struct d3d12_cmd_list_hooks`、两边共用的五个小助手（`static inline`，不写日志） |

为什么分：命令池、谓词、内部着色器、标记、队列与视频处理这些核心文件经状态层取列表、报后端失败；状态层若点名调用渲染通道、显式通道、光追构建、命令包与绘制（这几个录制模块又调回核心文件），核心文件就经它把录制模块拉进同一个文件级调用环。状态层单独成文件，对录制模块的调用改经钩子表，依赖倒过来：状态层只知道"这一步要结束通道、要复位"，由哪个模块做由生命周期一侧在建列表时告诉它。

钩子表有 7 项，签名与被调函数逐字相同：

| 项 | 被调函数 | 状态层的调用时机 |
|---|---|---|
| `pass_end` | `d3d12_cmd_pass_end` | 结束渲染通道的解析（`end_pass` 为真）回列表之前、视频处理硬件段换命令缓冲之前 |
| `pass_flush_pending` | `d3d12_cmd_pass_flush_pending` | 紧接上一项，兑现全部待清 |
| `pass_reset` | `d3d12_cmd_pass_reset` | 换命令缓冲之后作废按命令缓冲记的状态、池销毁时 |
| `rpass_reset` | `d3d12_cmd_rpass_reset` | 池销毁时 |
| `rt_batch_clear` | `d3d12_rt_batch_clear` | 待建批交出之后、不能录而丢弃时、池销毁时 |
| `bundle_fail` | `d3d12_cmd_bundle_fail` | Bundle 列表进入出错态时 |
| `draw_dirty_graphics` | `d3d12_cmd_draw_dirty_graphics` | 换命令缓冲之后 |

表的实例是 `d3d12_cmd_list.c` 里的一份 `static const`，`pfnCreateCommandList` 清零对象之后、写魔数之前装进 `list->hooks`，此后不改；销毁不清它（魔数已清）。状态层的调用点不判空：只会走到已建出的列表。

约定：`d3d12_cmd_list_state.c` 不点名调用、也不取址任何录制模块的函数，也不调 `d3d12_cmd_list.c`；它只调命令池、根参数、查询堆、资源、保留资源与日志几个服务模块。要在状态层加一步调录制模块时加一项钩子，不点名调用；钩子表的实例不放进状态层（放进去仍是取址录制模块，依赖没有倒过来）。生命周期一侧照旧点名调各模块的复位与收尾。出错上报的两个函数在汇总行里的调用点名是 `d3d12_cmd_list_enter_error` 与 `d3d12_cmd_list_report_error`，原因键与正文不变。

## 录制入口的状态解析

录制入口的状态解析只有一份（`d3d12_cmd_list_state.c` 的 `cmd_list_record_target`）：取对象 → 按转换表核对录制态 → 出错态静默返回 → 按需结束开着的渲染通道 → 交出列表之前把光追构建的待建批一次交给后端（批量合并打开、批不为空时；见[光线追踪的设计](../../advanced/raytracing/design.md)的"批量合并"）。`Close` 同样先交出待建批，`Reset` 丢弃它；构建入口自己取列表时不交出，连续的构建因此攒在一批里。四个对外解析函数（声明在 `d3d12_cmd_list.h`）与设管线状态、设标记都调它，只在"结束不结束渲染通道"与"交出什么"上不同：

| 函数 | 结束渲染通道 | 交出 | 调用方 |
|---|---|---|---|
| `d3d12_cmd_list_bind_target` | 否 | 列表对象 | 只存状态的入口：根参数十六项、设渲染目标、输入装配三项、设管线状态、设标记 |
| `d3d12_cmd_list_recording_target` | 是 | 设备与当前命令缓冲 | 拷贝、查询、立即写入、清除、呈现等写入命令缓冲的入口 |
| `d3d12_cmd_list_dispatch_target` | 是 | 列表对象、设备与当前命令缓冲 | 派发、间接执行，以及要读列表 `QueueFlags` 的屏障 |
| `d3d12_cmd_list_draw_target` | 否 | 列表对象、设备与当前命令缓冲 | 两类绘制（绘制落在通道里） |

- 拒绝行以调用方交来的入口名开头（`<入口>: command list <地址> is <状态>, the call is rejected` 与 `<入口>: command list <地址> was not created (magic 0x<x>), the call is rejected`），"只写第一次"的调用点也是入口名：不同入口以同一原因被拒时各写一行，日志里看得出是哪个入口被拒。
- 关闭在录全屏障之前结束开着的渲染通道，复位把通道视为已关——推断规则见[渲染通道推断](../../render-targets/pass-inference/design.md)。

## 计算根参数的两份状态

列表对象内嵌根参数的两份状态（[描述符与根签名](../../binding/root-arguments/design.md)，接口在 `d3d12_cmd_root.h`）：堆状态 `struct d3d12_root_heaps`（当前的 CBV/SRV/UAV 堆与采样器堆、堆代数与推常量归属，计算与图形两个绑定点共用）与计算绑定点的 `struct d3d12_root_state`（根签名、推常量字、描述符表参数的原始 GPU 句柄、脏标记）。图形绑定点的 `struct d3d12_root_state` 与七个图形入口归图形根参数（[图形根参数](../../gfx-pipelines/gfx-root-args/design.md)），以同一写法内嵌在本对象里，复位与作废同下面的次序处理两个绑定点的各一份。

命令列表表的九项（下标 30、31、33、35、37、39、41、43、50：`pfnSetDescriptorHeaps`、`pfnSetComputeRootSignature`、`pfnSetComputeRootDescriptorTable`、`pfnSetComputeRoot32BitConstant`、`pfnSetComputeRoot32BitConstants`、`pfnSetComputeRootConstantBufferView`、`pfnSetComputeRootShaderResourceView`、`pfnSetComputeRootUnorderedAccessView`、`pfnClearRootArguments`）只做两件事：按转换表核对录制态（出错态忽略、其余拒绝），再把命令列表句柄换成这两份状态，调用 `d3d12_cmd_root.h` 里的设置函数。参数的校验、写原因与忽略都在那一侧，本模块不重复；九项不写命令缓冲，也不经过设备后端表。`pfnSetDescriptorHeaps` 与 `pfnClearRootArguments` 两项为两个绑定点共用，后者清计算与图形两份根参数状态；图形的 `SetGraphicsRoot*` 七项（下标 32、34、36、38、40、42、44）换成图形绑定点的状态后调通用设置函数，交出图形入口名（语义见[图形根参数](../../gfx-pipelines/gfx-root-args/design.md)）。

复位成功时根参数的三份状态先重置（`d3d12_cmd_root_reset`，回到全零的初始状态），再作废（`d3d12_cmd_root_invalidate`，两处脏标记置上、已上传的堆代数作废、推常量归属写成无）：取用的新命令缓冲里还没有绑定与推常量，下一次派发与绘制前要全部重新上传。复位失败的路径走不到这两步，各份状态保持原样。销毁时各份状态一并清零。

## 标记状态

列表对象另持一个标记状态的指针（`struct d3d12_marker_list_state *`，[ETW 标记的设计](../../integration/etw-markers/design.md)）：第一次带 `ENABLE_MARKERS` 进入录制时分配，里面的资源跟着列表，计数每次进入录制清零。指针为空表示这张列表没有进入过带标记的录制，`pfnSetMarker` 因此只写原来那一行。资源与计数的生命周期、标记数据的取出（`d3d12_cmd_list_marker_view`）都在那一节，本文件不重复。

## 关闭前的全局屏障

`pfnCloseCommandList` 在结束命令缓冲之前录一条全局内存屏障（经后端表的 `cmd_barrier`，一条 `VkMemoryBarrier2`）：

| 参数 | 取值 |
|---|---|
| 源阶段 | `D3D12_CMD_STAGE_ALL_COMMANDS` |
| 源访问 | `D3D12_CMD_ACCESS_MEMORY_WRITE` |
| 目的阶段 | `D3D12_CMD_STAGE_ALL_COMMANDS` 与 `D3D12_CMD_STAGE_HOST` |
| 目的访问 | `D3D12_CMD_ACCESS_MEMORY_READ`、`D3D12_CMD_ACCESS_MEMORY_WRITE` 与 `D3D12_CMD_ACCESS_HOST_READ` |

理由：两次 `ExecuteCommandLists` 之间资源状态退回 COMMON，前一批的写要对后一批与 CPU 可见；屏障放在这张列表的末尾而不放进提交路径，提交模块不改。开始录制的标志为 0：不设 `ONE_TIME_SUBMIT`（已关闭的列表可以多次执行），不设 `SIMULTANEOUS_USE`（D3D12 不允许同一张列表并发执行）。

代价：同一批提交里的列表之间因此串行——能力 1069（多条命令列表并行执行）据此回答假（[能力](../../loading/caps/design.md)）。

## 错误回报

录制中的后端失败（录制入口的后端失败、关闭的屏障或结束命令缓冲失败）经 `pfnSetCommandListErrorCb(hRTCommandList, hr)` 回报（运行时命令列表句柄与 `HRESULT`，`D3D12DDI_HRTCOMMANDLIST` 在建列表时存进对象）：每张列表每次录制只报一次，此后的录制入口与关闭不再报；状态进入出错态并保持到关闭，关闭之后 `closed` 保持假，提交据此整批拒绝。出错态的关闭仍结束命令缓冲，只结束一次；出错态的录制入口按转换表"忽略"接受（状态与已存的管线状态指针、根参数的两份状态都不动）。关闭之后可以复位，复位成功时错误标记清零。

复位阶段的失败（录制中复位、录制器没有目标池、参数不合格、取用失败）每次都回报：运行时据此放弃这次复位或这张列表。回报回调缺失时只写一行原因，不改变本模块的状态。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `Type` 收 DIRECT 与 BUNDLE | Bundle 的语义是 CPU 侧记录、执行时重放，不建 PanVK 命令缓冲；两种类型共用一张命令列表表与状态门 | 对 `Type=1` 返回 `E_NOTIMPL`（运行时随即移除设备） | [SDK: um/d3d12umddi.h:1425-1429] |
| `CommandListFlags` 的 0x1 决定这一步按不按标记录制 | 标记是驱动应有的标准能力；只带 0x2 的列表按不带标记处理（"无参考"的语义一项） | 忽略标志、不建历史缓冲 | [SDK: um/d3d12umddi.h:790-794] |
| 四态全用一张转换表 | 录制入口、复位、关闭与后端失败都先查表再动作，状态的组合行为在一处核对 | 每个入口各自判断状态，遗漏出错态的组合 | [推断] |
| 出错的列表关闭后可以复位 | 一次后端失败不让列表永久失效；运行时与应用在 Close 之后仍可 Reset | 出错态不接受复位、列表只能销毁（复位被拒而运行时不知道，此后的录制全被忽略） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:6903-6911、7262-7266] |
| 复位不比对录制器与列表的 `QueueFlags` | DDI 没有规定两者的关系，示例驱动复位时不读录制器的 `QueueFlags`；配对由运行时在 API 层核对 | 按"录制器含列表的类型位"拒绝（运行时给出没有观测过的组合时拒绝合法复位并导致设备移除） | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandList.cpp:51-86] |
| 录制入口的状态解析只有一份 | 转换规则改动只改一处；拒绝行按入口名去重 | 每个解析函数各写一份核对（同一原因的拒绝互相吞掉） | [推断] |
| 掩码常量取 Vulkan 的取值 | 后端项把掩码按原样交给 Vulkan，两端一致即正确；编译期断言防止常量漂移 | 定义一套本驱动的取值再换算，多一层映射 | [推断] |
| 列表对象以可提交对象为首成员 | 提交入口不加转换地读命令列表（`D12-QUE` 定下的约定），没有运行时的类型字段可依赖 | 另建一张列表对象到可提交对象的映射表 | [SDK: um/d3d12umddi.h:1735-1739]、[队列与同步](../../queues/submission/design.md)的"可提交对象" |
| 建列表时调 `pfnSetCommandListDDITableCb` 选 0 号表 | 照微软示例驱动的做法；表句柄由适配器在填表时记下，运行时按表号 0 填表（开发板实测 `TableNum=0`） | 不调用（运行时是否仍然调本驱动的命令列表表项只能上板试）；句柄写进程级变量（多适配器时不对） | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandList.cpp:19-35] |
| 录制中的错误经 `pfnSetCommandListErrorCb` 报一次 | 回调带运行时命令列表句柄，运行时能定位列表；报一次防止同一张列表刷屏 | 经 `pfnSetErrorCb`（按设备报，运行时把整台设备记为出错） | [SDK: um/d3d12umddi.h:2585] |
| 关闭在列表末尾录一条全局屏障 | 两批命令之间资源状态退回 COMMON；放在列表末尾则提交路径不改 | 屏障放进 D12-QUE 的提交（每批追加一个屏障命令缓冲，改提交路径） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:162-210] |
| 列表复位与销毁不交还命令缓冲 | D3D12 允许列表执行之后、GPU 完成之前立即复位，旧命令缓冲可能仍在执行；回收归池的两个点 | 关闭时交还池（与立即复位冲突） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:2221-2272] |
