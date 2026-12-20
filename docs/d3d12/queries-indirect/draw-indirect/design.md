# 间接绘制的设计

本文件写绘制命令签名与间接执行：签名描述什么、签名收哪些参数与校验次序、签名对象存的参数表与私有内存、四个只读查询、改列表状态的签名交给哪一支、`pfnExecuteIndirect` 的两支、图形一支的次序、参数缓冲的区间公式与样例、计数与上限、资源状态、Bundle 的限制，以及 1088 的取值。接口见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 命令签名描述什么

命令签名说明参数缓冲里每条命令的排布：每条占多少字节、依次是哪几种参数、与哪个根签名对应。建立参数是 `D3D12DDIARG_CREATE_COMMAND_SIGNATURE_0001`：`ByteStride` 是每条命令的字节步长，`NumArgumentDescs` 与 `pArgumentDescs` 是参数的个数与描述数组，`hRootSignature` 是对应的根签名，`NodeMask` 是节点掩码 [SDK: um/d3d12umddi.h:2455-2462]。三种动作参数各占一条命令的最后一项：

| 动作参数 | 取值 | 一条命令的字节数 |
|---|---|---|
| `D3D12DDI_INDIRECT_ARGUMENT_TYPE_DRAW` | 0 | 16（`D3D12DDI_DRAW_ARGUMENTS`） |
| `D3D12DDI_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED` | 1 | 20（`D3D12DDI_DRAW_INDEXED_ARGUMENTS`） |
| `D3D12DDI_INDIRECT_ARGUMENT_TYPE_DISPATCH` | 2 | 12（`D3D12DDI_DISPATCH_ARGUMENTS`） |

## 本驱动收哪些签名

签名必须恰好有一个绘制、带索引绘制或派发参数，动作参数排在最后；前面可以带改列表状态的参数：根常量、三种根视图、顶点缓冲视图、索引缓冲视图与递增常量。规范要求带索引缓冲参数时动作必须是带索引绘制、派发签名不能改顶点与索引缓冲，`ByteStride` 是 4 的倍数且装得下全部参数 [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:394-443]。校验次序固定，一处的拒绝不再看后面的字段：

1. 参数指针与描述数组指针。
2. 逐个参数的类型是 `D3D12DDI_INDIRECT_ARGUMENT_TYPE` 的取值，否则 `E_INVALIDARG`。
3. 参数个数为 0、或超过 128，回 `E_INVALIDARG`。
4. 动作参数多于一个回 `E_INVALIDARG`；一个也没有回 `E_INVALIDARG`（签名必须描述恰好一次绘制或派发）；恰有一个时它必须排在最后。
5. 索引缓冲参数要求动作是带索引绘制；派发类动作与网格派发的签名不带顶点与索引缓冲参数，否则 `E_INVALIDARG`。
6. 光线追踪派发回 `E_NOTIMPL`（归[高级能力与不支持项](../../advanced/README.md)）；网格派发归图形签名收下，动作参数 12 字节。
7. 逐项核对改列表状态的参数，六类拒绝：改根参数而没有根签名、根参数下标越过根签名、根参数类型不符、根常量的个数为 0 或范围越过该根参数（递增常量同理）、第二个递增常量或第二个索引缓冲、顶点槽不小于 32 或同一槽出现两次。各类返回 `E_INVALIDARG`，原因短语见 [reference.md](reference.md) 的拒绝表。
8. `ByteStride` 小于一条命令的字节数或不是 4 的倍数，回 `E_INVALIDARG`。只有动作参数时原因短语按动作分别写 `is smaller than 16`、`is smaller than 20`、`is smaller than 12`；带状态参数时写 `is smaller than the command bytes`。
9. `NodeMask` 不是 0 与 1，回 `E_INVALIDARG`。

根签名可以不带：只有动作参数、或只改顶点与索引缓冲绑定的签名都不读根签名。改根参数的签名必须带根签名，校验按它的布局核对下标、类型与范围；布局由建签名处抄成只读视图，纯函数不读根签名对象。根参数下标的升序、范围重叠与同一根参数重复由运行时保证，这里不核。布局与根参数下标归[描述符与根签名](../../binding/README.md)。

## 参数表与私有内存

签名对象存整张参数表。每个表项是 `struct d3d12_indirect_arg_entry`：类型、在一条命令里的偏移、在参数缓冲里占的字节数、槽号或根参数下标、根常量的目的偏移与 32 位值个数。参数按描述数组的次序紧密排布，前一个的大小就是后一个的偏移，参数之间没有对齐填充（规范写作 tightly packed）[参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:394-443]。

对象另记种类（图形或计算）、动作参数的类型与偏移、一条命令的字节数、步长、根签名句柄与参数个数。种类由动作参数决定：绘制、带索引绘制与网格派发是图形签名，派发类动作是计算签名；D3D12 规范要求一个签名要么是绘制、要么是派发，因此种类只有两种。

私有内存是 `sizeof(struct d3d12_cmd_signature) + NumArgumentDescs × sizeof(struct d3d12_indirect_arg_entry)`，`pfnCalcPrivateCommandSignatureSize` 按 `NumArgumentDescs` 算，`pArgs` 为空回 0。参数个数的上限取 128：根参数最多 64 个、顶点槽 32 个、索引缓冲 1 个、递增常量 1 个、动作参数 1 个，合计 99 [推断]，取 128 留出余量；超过上限的签名建立时拒绝，私有内存也按上限算。

改列表状态的参数已经收下，参数表按全部 12 种参数类型写好；对象与私有内存的大小只随参数个数变化，与参数类型无关。

## 改列表状态的签名

执行一侧按"签名改不改列表状态"分派，四个只读查询回答这件事：

- `d3d12_cmd_signature_changes_state` 为真时，图形签名交[间接执行的状态参数](../../cmd-12x/indirect-state/design.md)（`D12-X12-ISTAT`）逐条展开：按签名与列表的图形根签名算补丁表，经带覆盖参数的绘制前准备之后交后端表的 `cmd_draw_indirect_state`；动作参数是 `DISPATCH_MESH` 时后端换成 `cmd_draw_mesh_indirect_state`。
- 不改状态的图形签名仍走一次 `cmd_draw_indirect`，条数在 GPU 上循环；网格派发走 `cmd_draw_mesh_indirect`（有计数缓冲时是 `cmd_draw_mesh_indirect_count`）。
- 层级 1.0 已经包含根常量、三种根视图、顶点缓冲与索引缓冲这些状态参数；层级 1.1 在 1.0 之上只多出递增常量一项 [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:592-604]。两类签名都由同一张补丁表处理，递增常量是表里的一种项。
- 对象、参数表与私有内存大小不变：参数表已经为每个状态参数记下槽号或根参数下标、目的偏移与个数。

## 执行一侧的两支

`pfnExecuteIndirect` 的入参是签名句柄、最多展开的条数 `MaxCommandCount`、参数缓冲与计数缓冲；两个缓冲都用缓冲放置结构给出（资源句柄加偏移），计数缓冲的资源句柄为空表示没有计数缓冲。处理次序：

1. 先看签名再取录制目标。图形签名用 `d3d12_cmd_list_draw_target`（不结束开着的渲染通道，命令落在通道里）；派发签名与不是建出对象的签名用 `d3d12_cmd_list_dispatch_target`（先结束通道并兑现待清）。Bundle 上签名句柄只按不透明指针存下（应用可能给任意值），按派发一侧取目标，Bundle 没有要结束的通道。
2. Bundle：签名、最大次数与两个放置录成一个命令包，重放时走同一个入口逐项核对。
3. 签名须是建出的对象，否则写原因、跳过。
4. `MaxCommandCount` 为 0 什么也不做：不核对缓冲、不绑定、不录命令。
5. 参数缓冲：资源是建出的缓冲、后端缓冲非空、偏移按 4 字节对齐、区间不越界、GPU 地址加偏移不回绕。计数缓冲（有的话）同样核对，另外只要 4 字节。
6. 图形签名：`d3d12_cmd_draw_prepare` 核对并刷新绘制前的状态（通道可能在这里结束并重开，回真时通道开着），随后开谓词区间、录一次 `cmd_draw_indirect`（网格派发录 `cmd_draw_mesh_indirect` 或带计数的入口）、关区间。签名改列表状态时改由另一支执行：按补丁表逐条展开，绘制前的准备带覆盖参数，见[改列表状态的签名](#改列表状态的签名)。网格派发在录制之前核对列表上的管线状态是网格管线，与 `pfnDispatchMesh` 同一判定（见[网格与放大着色器](../../advanced/mesh-shaders/design.md)的"间接执行"）。
7. 派发签名：核对列表的管线状态与根签名摘要四项（与[派发](../../commands/dispatch/design.md)同一套核对），随后开谓词区间并展开条数：没有计数缓冲时逐条录 `cmd_dispatch_indirect`；有计数缓冲时经内部计算着色器 `indirect_count` 把计数之内的参数改写进命令池的临时缓冲、录一条屏障，再从临时缓冲展开。

参数不合法写一行原因、忽略这一次调用，不进入出错态；后端的缺失与失败按录制中的失败处理（进入出错态并经 `pfnSetCommandListErrorCb` 报一次）。图形一支的 `cmd_draw_indirect` 失败行写出 `indexed`、条数、步长与有无计数缓冲。

## 图形一支的次序

绘制签名的执行与一次直接绘制共用绘制前的准备：`d3d12_cmd_list_draw_target` 取目标（不结束通道）、Bundle 一步、签名核对、两个缓冲核对，之后是 `d3d12_cmd_draw_prepare`（管线状态、根签名摘要、拓扑、索引缓冲、采样数、顶点槽、开通道、绑着色器与状态、绑缓冲、动态状态、深度模板写入、根参数上传），最后录一次 `cmd_draw_indirect`。`indexed` 由动作参数决定；偏移是后端缓冲里的偏移（缓冲基址加 `ArgumentBuffer` 的偏移，计数缓冲同理）。

`cmd_draw_indirect` 的后端入口转给 PanVK 的 `panvk_d3d12_internal_cmd_draw_indirect`，它按 Vulkan 的合法使用核对步长、偏移与条数，再经设备分发表调 `CmdDrawIndirect`、`CmdDrawIndexedIndirect`、`CmdDrawIndirectCount` 或 `CmdDrawIndexedIndirectCount` 之一：

- 条数大于 1 要求内部逻辑设备启用 `multiDrawIndirect`；带计数缓冲要求 `drawIndirectCount`。
- 参数缓冲偏移与计数缓冲偏移按 4 字节对齐。
- 步长：带计数的入口无论条数都核；不带计数的入口只在条数大于 1 时核（条数为 1 时 Vulkan 忽略步长）。两处都要求 4 的倍数且不小于一条命令的结构（16 或 20 字节）。

## 参数缓冲的区间

所需字节数是执行一侧实际读到的最后一个字节之后的位置：`(MaxCommandCount - 1) × 步长 + 一条命令的字节数`。规范允许步长大于参数，按 `MaxCommandCount × 步长` 核对会拒绝规范允许的调用 [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:323-350]。样例：

| `MaxCommandCount` | 步长 | 一条命令 | 偏移 | 资源 `Width` | 所需字节数 | 结果 |
|---|---|---|---|---|---|---|
| 3 | 36 | 20 | 8 | 100 | 92 | 收下（按 `MaxCommandCount × 步长` 要 108，会拒绝） |
| 3 | 36 | 20 | 8 | 99 | 92 | 拒绝（92 加偏移 8 越过 99） |
| 4 | 20 | 16 | 0 | 76 | 76 | 收下（按旧公式要 80，会拒绝） |
| 4 | 20 | 16 | 0 | 75 | 76 | 拒绝 |
| 1 | 48 | 16 | 0 | 16 | 16 | 收下（只读一条，剩下的步长不读） |
| 2 | 16 | 12 | 0 | 28 | 28 | 收下（派发签名同样按这个公式） |
| 2 | 16 | 12 | 0 | 27 | 28 | 拒绝 |

计数缓冲只要 4 字节。两个偏移按 4 字节对齐；偏移加所需字节数按 64 位算，回绕与越过 `Width` 各写原因；资源起点的 GPU 地址加偏移也核回绕。

## 计数与上限

有计数缓冲时实际条数是 `min(计数, MaxCommandCount)`，没有时恰为 `MaxCommandCount` [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:462-505]。PanVK 的间接绘制入口在 GPU 上取较小值（`cs_umin32`）并用 `cs_while` 循环，计数为 0 时循环 0 次。`maxDrawIndirectCount` 在 v10 报 `UINT32_MAX`，条数是 32 位，不另设上限。

`MaxCommandCount` 为 0 时入口什么也不录。计数大于 `MaxCommandCount` 时按 `MaxCommandCount` 封顶。

## 资源状态

参数缓冲与计数缓冲由应用转到 `INDIRECT_ARGUMENT`。PanVK 在顶点分块子队列上读两者（`DRAW_INDIRECT` 阶段归这条子队列），前端的屏障换算已覆盖；执行的入口不再录屏障。执行之后运行时自己调 DDI 把签名改过的绑定复位 [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:549-568]。不改状态的图形一支不动绑定以外的列表状态；改列表状态的图形一支在执行之后把顶点缓冲、索引缓冲、拓扑与图形绑定点的推常量置脏，派发一支仍然上传根参数并绑定应用的着色器。

## Bundle

Bundle 里只允许不带计数缓冲、只有一个参数的签名 [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:536-545]。本驱动在 Bundle 上把签名、最大次数与两个放置录成一个命令包；重放时 `d3d12_cmd_list_execute_indirect` 按调用方列表的种类分派，并与直接调用一样逐项核对。Bundle 上不读签名句柄，也不按签名种类换目标（Bundle 自己的列表对象）。

## 能力查询（1088）

`D3D12DDICAPS_TYPE_OPTIONS_0110` 的 `ExecuteIndirectTier` 报 `D3D12DDI_EXECUTE_INDIRECT_TIER_1_1`（11）[SDK: um/d3d12umddi.h:13659-13669]。层级 1.0 的范围（绘制、带索引绘制、派发与改根参数、顶点与索引缓冲的状态参数）与 1.1 多出的递增常量都已执行，因此报 1.1。回答行见[能力回答的设计](../../loading/caps/design.md)的 1088 一行。
