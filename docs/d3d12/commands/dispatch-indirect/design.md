# 间接派发的设计

本文件写间接派发的两侧。命令签名一侧：D3D12 的命令签名描述什么、本驱动收哪些签名、建立时的校验与拒绝、签名对象与参数表、按区填表。执行一侧：命令列表表的 `pfnExecuteIndirect`（下标 16）怎样按签名种类分派、两个缓冲的核对与区间、派发签名与光线追踪派发签名怎样逐条展开，以及有计数缓冲时怎样先改写进命令池的临时缓冲。文件末节是 1088 能力查询的取值。

## 命令签名描述什么

D3D12 的间接执行让应用把每条命令的参数放在一个缓冲里，命令签名说明每条命令在这一段内存里的排布：每条命令占多少字节、里面依次是哪几种参数，以及这些参数对应哪一个根签名。DDI 侧的建立参数是 `D3D12DDIARG_CREATE_COMMAND_SIGNATURE_0001`：`ByteStride` 是每条命令的字节步长，`NumArgumentDescs` 与 `pArgumentDescs` 是参数的个数与描述数组，`hRootSignature` 是与参数里的根参数下标对应的根签名，`NodeMask` 是节点掩码 [SDK: um/d3d12umddi.h:2455-2462]。参数描述 `D3D12DDI_INDIRECT_ARGUMENT_DESC` 只有一个类型 `Type` 与一个联合体，联合体按类型给出各参数自己的字段（顶点缓冲槽号、根参数下标等）[SDK: um/d3d12umddi.h:2413-2453]。

参数类型有十二个 [SDK: um/d3d12umddi.h:2397-2411]。其中三个是动作参数，占一条命令的最后一项：绘制（`D3D12DDI_INDIRECT_ARGUMENT_TYPE_DRAW`，0）16 字节、带索引绘制（`DRAW_INDEXED`，1）20 字节、派发（`DISPATCH`，2）12 字节。参数按描述数组的次序紧密排布，参数之间没有对齐填充（规范写作 tightly packed）[参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:394-443]。

## 本驱动收哪些签名

本驱动收五种动作参数与全部改列表状态的参数：恰好一个绘制、带索引绘制、派发、光线追踪派发或网格派发参数，动作参数排在最后；前面的根常量、三种根视图、顶点与索引缓冲视图、递增常量按签名带的根签名核对之后收下。规范要求恰好一个绘制或派发参数、带索引缓冲参数时动作必须是带索引绘制、派发签名不能改顶点与索引缓冲 [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:394-443]。参数类型与归属：

| 参数类型 | 取值 | 归属 |
|---|---|---|
| `DRAW`、`DRAW_INDEXED`、`DISPATCH` | 0～2 | 本模块收下；图形签名的执行归[间接绘制](../../queries-indirect/draw-indirect/README.md)（`D12-QRY-INDIR`），派发签名由本模块逐条展开 |
| `VERTEX_BUFFER_VIEW`、`INDEX_BUFFER_VIEW` | 3、4 | 收下；执行时写顶点缓冲的驱动集或索引缓冲的寄存器，归[间接执行的状态参数](../../cmd-12x/indirect-state/README.md)（`D12-X12-ISTAT`） |
| `CONSTANT`、`CONSTANT_BUFFER_VIEW`、`SHADER_RESOURCE_VIEW`、`UNORDERED_ACCESS_VIEW` | 5～8 | 收下；执行时写推常量块，归同一模块 |
| `DISPATCH_RAYS` | 9 | 收下；一条命令是一份 `D3D12DDIARG_DISPATCH_RAYS_0054`（104 字节：四块着色器表的地址、大小与步长，三个维度），与派发、网格派发互斥，用计算根签名。执行归[光线追踪](../../advanced/raytracing/design.md)（`D12-ADV-RT`）：后端表的 `cmd_trace_rays_indirect2` 落到 `vkCmdTraceRaysIndirect2KHR` |
| `DISPATCH_MESH` | 10 | 网格派发，归图形签名收下，动作参数 12 字节；执行归[间接绘制](../../queries-indirect/draw-indirect/README.md)与[网格与放大着色器](../../advanced/mesh-shaders/design.md)（`D12-ADV-MESH`） |
| `INCREMENTING_CONSTANT` | 11 | 收下；层级 1.1 的递增常量，归同一模块 |

其余的判定：

- 参数个数为 0：没有可执行的命令，回 `E_INVALIDARG`；多于 128：参数表放不下，回 `E_INVALIDARG`。
- 动作参数多于一个，或一个也没有：签名描述不了恰好一次绘制或派发，回 `E_INVALIDARG`。动作参数不排在最后也回 `E_INVALIDARG`。
- 有索引缓冲参数而动作不是带索引绘制回 `E_INVALIDARG`；派发类动作与网格派发的签名带顶点或索引缓冲参数也回 `E_INVALIDARG`。
- 改根参数的项逐项核对：签名没有带根签名、根参数下标越过根签名、根参数类型不符、根常量的个数为 0 或范围越过该根参数、第二个递增常量，都回 `E_INVALIDARG`。根参数下标的升序、范围重叠与同一根参数重复由运行时保证，这里不核。
- 顶点槽不小于 32、同一顶点槽出现两次、第二个索引缓冲，回 `E_INVALIDARG`。
- 步长小于一条命令的字节数回 `E_INVALIDARG`：只有动作参数时原因短语按动作分别写 `is smaller than 16`、`is smaller than 20`、`is smaller than 12`、`is smaller than 104`；带状态参数时写 `is smaller than the command bytes`。步长不是 4 的倍数也回 `E_INVALIDARG`。步长大于一条命令收下（应用可以在每条命令后面留出别的数据）。
- `NodeMask` 只收 0 与 1（本驱动只有一张适配器的一个节点），其余回 `E_INVALIDARG`。
- 根签名可以不带：只有动作参数、或只改顶点与索引缓冲绑定的签名不读根签名；改根参数的签名必须带，校验按它的布局核对下标、类型与范围。布局与根参数下标归[描述符与根签名](../../binding/README.md)（`D12-BIND`）。
- 描述数组指针为空而个数非 0：回 `E_INVALIDARG`。

校验收在 mesa 的 `src/panfrost/d3d12/d3d12_indirect_rules.h`（纯函数，不做系统调用、不写日志）：拒绝时把字段名、原值、原因短语与 `HRESULT` 交给调用方，逐一列在 [reference.md](reference.md) 的拒绝表。次序固定：参数指针、描述数组指针、逐个参数的类型、参数个数、动作参数的个数与位置、索引缓冲与派发签名的配合（光线追踪派发与网格派发都按各自的类收下）、改列表状态的参数、步长、节点掩码；一处的拒绝不再看后面的字段。

## 签名对象与参数表

签名对象就地构造在运行时给的私有内存里（`pfnCalcPrivateCommandSignatureSize` 回 `sizeof(struct d3d12_cmd_signature) + NumArgumentDescs × sizeof(struct d3d12_indirect_arg_entry)`，`pArgs` 为空回 0），只有 CPU 一侧的数据：魔数、设备指针、步长、根签名句柄、种类、动作参数的类型与偏移、一条命令的字节数、参数个数与整张参数表。每个表项记类型、在一条命令里的偏移、在参数缓冲里占的字节数、槽号或根参数下标、根常量的目的偏移与 32 位值个数。种类按动作参数分三值：绘制类与网格派发记图形签名，派发记计算签名，光线追踪派发记光追派发。执行一侧按种类选入口：图形签名交间接绘制，计算签名交计算的间接派发，光追派发交光追管线的间接派发。

参数个数的上限取 128：根参数最多 64 个、顶点槽 32 个、索引缓冲 1 个、递增常量 1 个、动作参数 1 个，合计 99 [推断]，取 128 留出余量。参数表的算法与对象布局按全部 12 种参数类型写好，对象与私有内存的大小只随参数个数变化。

四个只读查询回答执行一侧要用的分类：是否改列表状态、改写了哪些顶点槽、是否带索引缓冲、是否带递增常量。查询按参数表扫描，对象不加字段。

没有后端对象、没有后端调用，因此也没有失败收尾；建立失败时对象已清零，随后运行时的 `pfnDestroyCommandSignature` 什么也不做。签名不记五类未释放计数，销毁设备的未释放行格式不变；建出与拆掉是否配对由单测按建成行与销毁行核对。

建成行与销毁行第一次写关键行，之后只在 `RK_D3D12_VERBOSE` 打开时写（应用会建大量签名）：

```
pfnCreateCommandSignature: command signature <地址> created: byte stride <步长>, command bytes <一条命令字节数>, kind <graphics|compute|raytracing>, root signature <地址>, state arguments <个数>
pfnDestroyCommandSignature: command signature <地址> destroyed: byte stride <步长>, command bytes <一条命令字节数>, kind <graphics|compute|raytracing>
```

每个拒绝写出对象、字段与取值，同一原因只在第一次写出、之后计数。

## 执行一侧：pfnExecuteIndirect

命令列表表的 `pfnExecuteIndirect`（下标 16）的入参是签名句柄、最多展开的条数 `MaxCommandCount`、参数缓冲与计数缓冲。两个缓冲都用 `D3D12DDIARG_BUFFER_PLACEMENT` 给出：`BaseAddress.UMD` 是一个资源句柄与一个偏移（子资源偏移，缓冲只有 0 号子资源）[SDK: um/d3d12umddi.h:435-447]、[SDK: um/d3d12umddi.h:2468-2474]。计数缓冲的资源句柄为空表示没有计数缓冲。

处理次序固定：

1. 先看签名再取录制目标：图形签名用 `d3d12_cmd_list_draw_target`（不结束开着的渲染通道）；派发签名与不是建出对象的签名用 `d3d12_cmd_list_dispatch_target`（先结束通道并兑现待清）。Bundle 上签名句柄只按不透明指针存下，按派发一侧取目标。
2. Bundle 上把签名、最大次数与两个放置录成一个命令包；重放时走同一个入口逐项核对。
3. 签名须是建出的对象，否则写一行原因、跳过。
4. `MaxCommandCount` 为 0 什么也不做：不核对缓冲、不绑定、不录命令（详细日志写一行）。
5. 参数缓冲：资源须是建出的缓冲、后端缓冲非空；偏移按 4 字节对齐；区间按 `(MaxCommandCount - 1) × 步长 + 一条命令的字节数` 核对（下一节）；资源的 GPU 地址加偏移不回绕。
6. 计数缓冲（有的话）：同样的资源核对；偏移按 4 字节对齐；偏移加 4 字节不越过 `Width`。
7. 图形签名：`d3d12_cmd_draw_prepare` 核对并刷新绘制前的状态，再开谓词区间、录一次后端表的 `cmd_draw_indirect`、关区间（[间接绘制](../../queries-indirect/draw-indirect/design.md)）。
8. 派发签名：计算准备的核对，与[派发](../dispatch/design.md)共用 `d3d12_cmd_compute_check`；随后逐条录 `cmd_dispatch_indirect`，或经内部着色器改写再从临时缓冲展开。签名改列表状态时改交补丁表一支，见下面的"改列表状态的派发签名"。
9. 光线追踪派发签名（种类记光追派发，与计算签名用同一个计算根签名）：列表的当前管线状态须是 `pfnSetPipelineState1` 设的光追管线状态对象，否则写一行原因、跳过；随后开谓词区间，有计数缓冲时先经内部着色器改写进临时缓冲，再做一次光追准备（上传计算根参数到光追绑定点、绑管线、设栈大小），最后逐条录后端表的 `cmd_trace_rays_indirect2`。签名改列表状态时交后端的 `cmd_trace_rays_indirect_state`，见下面的"改列表状态的派发签名"。

第 8 步的两种情形：

- 没有计数缓冲：`MaxCommandCount` 次后端表的 `cmd_dispatch_indirect`，第 i 次读参数缓冲里偏移为参数缓冲偏移加 i × 步长的 12 字节。
- 有计数缓冲：先从命令池的临时缓冲分配 `MaxCommandCount` × 12 字节（对齐 4 字节），经内部计算着色器 `indirect_count` 按计数把参数改写进它（计数之外的条写 0,0,0），再录一条屏障：源是计算着色器写，目的是间接读。之后经与派发共用的 `d3d12_cmd_compute_apply` 上传根参数、绑定管线状态的编译结果，最后从临时缓冲展开同样的条数，第 i 次的偏移为临时缓冲偏移加 i × 12。

这一段的根参数上传与绑定必须放在内部着色器之后：派发助手绑了内部着色器、清空了列表的重绑记账并作废了根参数状态（[内部计算着色器](../dispatch/design.md)）；此前上传的推常量与绑定的着色器都不再有效。展开时绑着的必须是应用的着色器，间接派发才执行应用的计算。

第 9 步与第 8 步的差别：

- 一条命令是一份 `D3D12DDIARG_DISPATCH_RAYS_0054`（104 字节）：没有计数缓冲时逐条读参数缓冲里偏移为参数缓冲偏移加 i × 步长加动作偏移的 104 字节；有计数缓冲时临时缓冲按 `MaxCommandCount` × 104 字节分配，内部计算着色器 `indirect_rays_count` 按计数把前 `min(计数, MaxCommandCount)` 条整份 104 字节复制成连续的 104 字节（计数之外的条整条写 0，三个维度都是 0，后端按"组数为 0"不派发），展开时步长为 104。
- 屏障的目的阶段与访问多出光追着色器读：源是计算着色器写，目的是间接读与着色器读。
- 改写之后要重做光追准备：内部着色器改过命令缓冲里绑着的管线、作废了根参数状态，列表的光追重绑记账因此清空，随后的准备重新绑管线并重传根参数。
- 改列表状态的签名（根常量、三种根视图、递增常量）与计算签名同一套补丁表，改交后端的 `cmd_trace_rays_indirect_state`：PanVK 一侧按条先把本条命令的状态值补进光追绑定点在用的推常量块，再录一次间接光追派发（[间接执行的状态参数](../../cmd-12x/indirect-state/design.md)）。

交给后端的参数地址只要求 4 字节对齐：Vulkan 对这个地址的约束是 `indirectDeviceAddress` 按 4 的倍数 [参考: ext-src/vulkan-docs/chapters/commonvalidity/trace_rays_indirect_common.adoc:12-13]，物理设备一侧换算三个维度的内部着色器按 4 字节读，光追着色器按 64 位读四块表，两条路径都以 4 字节为前提。因此参数地址不必是 8 字节的倍数，本驱动不另拷一份对齐的副本。

谓词区间由入口在参数与状态核对之后开、录完展开之后关；区间里含内部着色器改写与屏障，谓词跳过时展开的派发不再执行。谓词不开时录进后端的调用与改前逐条相同。

参数不合法（签名、缓冲、偏移、越界、管线状态与根签名）写一行原因、忽略这一次调用，不进入出错态。后端的缺失与失败（临时缓冲分配、改写、屏障、上传、绑定、间接派发）按录制中的失败处理：进入出错态并经 `pfnSetCommandListErrorCb` 报一次，之后的其余命令不再录。

每个拒绝写出对象（命令列表、字段名）与取值，同一原因只在第一次写出、之后计数。执行成功只写一行详细日志：条数、步长、读的是参数缓冲还是临时缓冲、管线状态与编译结果（光追派发一支写出管线状态，改列表状态的光追签名另写一行）。

## 改列表状态的派发签名

签名带根参数或递增常量时，派发参数与状态值可能来自不同的起点，前端算好两处之后交[间接执行的状态参数](../../cmd-12x/indirect-state/design.md)（`D12-X12-ISTAT`）：

- 没有计数缓冲：派发参数取参数缓冲里每条命令的动作参数，起点是命令起点加动作偏移（动作参数在一条命令里的字节偏移），步长是签名步长。
- 有计数缓冲：内部着色器改写时从命令起点加动作偏移读，展开的派发参数取临时缓冲、步长 12；状态值仍取参数缓冲里每条命令的起点与签名步长。
- 光线追踪派发的签名同这一套，只是动作参数与步长换成它自己的：没有计数缓冲时 104 字节的动作参数取命令起点加动作偏移、步长是签名步长（例如两项根常量加一条光追派发命令是 8 加 104，步长 112）；有计数缓冲时展开的步长是 104，状态值仍取参数缓冲里每条命令的起点与签名步长。
- 补丁表按列表当前的计算根签名换算（光线追踪派发也用计算根签名）；列表没有计算根签名或根参数的下标、类型、范围不符时写原因、跳过整次执行。
- 每一条命令的根参数与递增常量写进该条命令自己的推常量块，由 PanVK 的推常量钩子在同一条子队列上补。执行之后计算绑定点的推常量置脏。

## 参数缓冲的区间

所需字节数是执行一侧实际读到的最后一个字节之后的位置：`(MaxCommandCount - 1) × 步长 + 一条命令的字节数`。派发签名与网格派发签名的一条命令是 12 字节，光线追踪派发签名是 104，绘制与带索引绘制分别是 16 与 20；带状态参数时一条命令的字节数由参数表计算（例如根 UAV 加两个根常量加派发是 28，三个根视图加带索引绘制是 44，两项根常量加光追派发是 112），区间公式不变。规范允许步长大于参数，按 `MaxCommandCount × 步长` 核对会拒绝规范允许的调用 [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:323-350]。样例（派发签名）：

| `MaxCommandCount` | 步长 | 偏移 | 资源 `Width` | 所需字节数 | 结果 |
|---|---|---|---|---|---|
| 2 | 16 | 0 | 28 | 28 | 收下（按旧公式要 32，会拒绝） |
| 2 | 16 | 0 | 27 | 28 | 拒绝 |
| 2 | 12 | 4 | 28 | 24 | 收下 |

计数的实际条数是 `min(计数, MaxCommandCount)`，没有计数缓冲时恰为 `MaxCommandCount` [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:462-505]。计数缓冲只要 4 字节。两个偏移按 4 字节对齐；偏移加所需字节数按 64 位算，回绕与越过 `Width` 各写原因；资源起点的 GPU 地址加偏移也核回绕。

## 按区填表

indirect 一区写设备核心表的三个表项：`pfnCalcPrivateCommandSignatureSize`、`pfnCreateCommandSignature` 与 `pfnDestroyCommandSignature`（下标 71～73），以及命令列表表的间接执行一项（`pfnExecuteIndirect`，下标 16）。实现在 mesa 的 `src/panfrost/d3d12/d3d12_indirect_area.c`；签名对象与执行一侧分别在 `d3d12_cmd_signature.c` 与 `d3d12_cmd_indirect.c`。区表与填表次序见[函数表的设计](../../loading/ddi-tables/design.md)。

## 能力查询（1088）

`D3D12DDICAPS_TYPE_OPTIONS_0110` 的 `ExecuteIndirectTier` 报 `D3D12DDI_EXECUTE_INDIRECT_TIER_1_1`（11）[SDK: um/d3d12umddi.h:13659-13669]。层级 1.0 包含根常量、三种根视图、顶点与索引缓冲这些状态参数，1.1 在 1.0 之上只多出递增常量一项，两类签名都已执行，因此报 11。回答行见[能力回答的设计](../../loading/caps/design.md)的 1088 一行。
