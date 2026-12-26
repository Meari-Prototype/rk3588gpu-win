# Bundle 的设计

本文件写 Bundle 怎样在 CPU 侧记录、在直接列表上重放：命令包与块链、状态门与四处接线、允许与不允许的入口、继承规则与重放的次序，以及设计选择。表项、命令包布局与日志行见 [reference.md](reference.md)。

## 职责划分

Bundle 是 D3D12 的一类命令列表：它不提交到队列，只能被直接列表用 `ExecuteBundle` 执行。本驱动因此不给 Bundle 建 PanVK 命令缓冲，录制的产物是 CPU 内存里的命令包：

| 部分 | 做什么 | 位置 |
|---|---|---|
| 建立、复位、关闭、销毁 | 建列表时建出空的命令包对象；复位清空命令包、保留块；关闭冻结；销毁释放块 | `src/panfrost/d3d12/d3d12_cmd_list.c` |
| 录制入口 | 允许的调用把参数的一份副本追加成命令包；不允许的调用写一行原因、不录 | `d3d12_cmd_list_state.c` 的分派与 `src/panfrost/d3d12/d3d12_cmd_bundle.c` 的各录制函数 |
| 命令包与块链 | 按 256 KiB 的块增长，包按 8 字节对齐，遍历按块内的长度 | `d3d12_cmd_bundle.c` |
| 重放 | 直接列表的 `pfnExecuteBundle` 按包次序调与直接列表相同的内部函数 | `d3d12_cmd_bundle.c` 的 `d3d12_cmd_bundle_execute` |
| 表项 | 建列表的 `Type` 收 0 与 1；命令列表表下标 15 装重放入口 | `d3d12_cmd_rules.h`、`d3d12_cmd_area.c` |

Bundle 与直接列表用同一张命令列表函数表，录制入口按列表的 `Type` 分派，因此两者共用状态门与参数核对。

## 命令包与块链

命令包存在 Bundle 列表自己的 CPU 内存里，不从 PanVK 的命令池取。原因：Bundle 不需要命令缓冲，关闭之后的内容只供重放读；从池里取会把 Bundle 的寿命绑到池与队列上。

- 每块 256 KiB，包按 8 字节对齐，与 vkd3d-proton 的块大小与对齐相同 [参考: ext-src\vkd3d-proton\libs\vkd3d\vkd3d_private.h:3620-3621]。一次录制的包常有上千个，块让追加的代价与包数无关。
- 包不跨块：当前块放不下时用下一块，块链都放不下时新建一块；比一块大的包按它的大小单独占一块。
- 块的内存跨复位复用：复位把每块的已用长度归零，块数与块链保留。代价：峰值之后内存不随录制规模回落。
- 销毁一次释放全部块，并核对建的块数与释放的块数。
- 命令包只存参数的副本：根常量数组、顶点缓冲视图数组、描述符堆数组、立即写入数组都在追加之前复制。Bundle 关闭之后、重放之前应用可以改自己的数组，录下的内容不受影响。

命令包的头是 32 位类型与 32 位总长度（含头，按 8 字节向上取整）；参数紧跟其后，布局由类型决定，带数组的类型把个数放在头里、数组紧随结构之后。

## 状态与四处接线

Bundle 对象有三个状态：录制中、已关闭、出错。命令列表的四态（已建、录制、已关闭、出错）与转换表由 `d3d12_cmd_rules.h` 回答，Bundle 的状态随四处驱动：

| 时机 | 列表状态 | Bundle 状态 | 其他 |
|---|---|---|---|
| 建立 | 已建 | 已关闭 | 块链为空；不取命令缓冲 |
| 复位 | 录制 | 录制中 | 块保留、包的已用长度归零、包数清零 |
| 关闭 | 已关闭 | 已关闭 | 命令包留到重放，不结束命令缓冲、不录全局屏障 |
| 录制中出错 | 出错 | 出错 | 已录的包保留，之后的追加被拒 |
| 出错之后关闭 | 已关闭 | 已关闭 | 可提交对象的 `closed` 保持假，之后可以复位 |
| 销毁 | — | 已关闭 | 释放全部块、计数清零 |

复位只在已建与已关闭态接受，录制中复位被拒；已建与已关闭态的关闭被拒。转换表与直接列表相同，Bundle 不另写一套。

复位不取命令缓冲，运行时给的录制器与目标池只写进关键行：运行时会为 Bundle 分配器设目标池，这一行让开发板上看得出它是否设了。

## 允许与不允许的入口

编程指南的调用表把部分命令列表 API 列为 Bundle 上有效，并另列一张不允许的清单 [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\recording-command-lists-and-bundles.md:217-283]、[参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\recording-command-lists-and-bundles.md:285-307]。

Bundle 上有效、且本驱动在直接列表上已实现的调用录成命令包，共 33 种：`DrawInstanced`、`DrawIndexedInstanced`、`Dispatch`、`ExecuteIndirect`、`IASetPrimitiveTopology`、`IASetVertexBuffers`、`IASetIndexBuffer`、`IASetIndexBufferStripCutValue`、`OMSetBlendFactor`、`OMSetDepthBounds`、`OMSetStencilRef`、`OMSetFrontAndBackStencilRef`、`RSSetDepthBias`、`SetViewInstanceMask`、`SetPipelineState`、`SetDescriptorHeaps`、`SetGraphicsRootSignature`、`SetGraphicsRootDescriptorTable`、`SetGraphicsRoot32BitConstant`、`SetGraphicsRoot32BitConstants`、`SetGraphicsRootConstantBufferView`、`SetGraphicsRootShaderResourceView`、`SetGraphicsRootUnorderedAccessView`、计算一侧的同样七项根入口、`WriteBufferImmediate`、`SetPipelineState1` 与 `DispatchRays`。`OMSetDepthBounds` 的两个界限在执行完 Bundle 之后留在直接列表上，Bundle 开始时不复位（见[深度范围测试的设计](../../advanced/depth-bounds/design.md)的"Bundle 继承"）。

编程指南的原话说，下面这些调用不允许出现在 Bundle 上，运行时丢弃它们、调试层报错："The following command list API calls are not allowed on command lists created with type: D3D12_COMMAND_LIST_TYPE_BUNDLE: Any Clear method, Any Copy method, DiscardResource, ExecuteBundle, ResourceBarrier, ResolveSubresource, SetPredication, BeginQuery, EndQuery, SOSetTargets, OMSetRenderTargets, RSSetViewports, RSSetScissorRects" 与 "If any of these APIs are called on a bundle, the runtime will drop the call." [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\recording-command-lists-and-bundles.md:289-307]。本驱动在录制入口的公共解析里按入口名查一张允许表：不在表里的入口写一行原因、不录，列表留在录制态。设标记与清根参数也不在允许表里，同样写原因不录。

`SetDescriptorHeaps` 可以在 Bundle 上调用，但 Bundle 的堆要与调用方的堆相同 [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\recording-command-lists-and-bundles.md:305]。录制时不核对（句柄只是副本），重放时把每个堆与调用方当前的两个堆比较，不同时写原因、跳过这一条。

编程指南列为有效、而本驱动在直接列表上仍是桩的入口，Bundle 上仍然是桩：`RSSetShadingRate`、`RSSetShadingRateImage` 与 `SetSamplePositions`。这些入口本身不录命令，走到桩就写桩行并返回，Bundle 与直接列表上的表现相同。

光线追踪的两项各录成一个命令包：`SetPipelineState1` 存状态对象句柄，`DispatchRays` 存整份派发描述（与 DDI 的结构同长）。重放经与直接列表共用的两个入口，因此两处的表现相同。

## 重放

`ExecuteBundle` 只出现在直接列表上：调用方是 Bundle 时写原因、不重放。被执行的对象须是建出的、已关闭的 Bundle；录制中或出错态的对象写原因、不重放。

重放的步骤：

1. 经公共解析核对调用方的状态，取出列表对象。
2. 把调用方的拓扑类型置为未定义并置拓扑脏位：Bundle 不继承调用方的拓扑类型（下面"继承规则"）。同时把调用方的视图实例掩码置 0：Bundle 也不继承掩码，缺省 0 使带掩码标志的管线在 Bundle 没设掩码时一个视图都不选。调用方还没有分配绘制状态（从未存过输入装配或动态状态参数）时无需动作，重放里存这两项的那一条会分配它。调用方的管线状态不动：Bundle 开始执行时是哪一份，运行时已经录成 Bundle 里的包，重放到调用方即生效。
3. 从头遍历命令包，按类型调与直接列表相同的内部函数（各入口跳过录制判断之后的那一段，直接写命令缓冲或只存状态）。参数与次序与录制时相同。
4. 命令包里出现本版本没有的类型时写原因并停止重放。之后的状态与录制时不再一致，跳过该条并继续会录出错位的命令。
5. 重放结束时在详细档写一行 `pfnExecuteBundle`（调用方列表、Bundle、重放的包数，见 [reference.md](reference.md) 的日志行）。缺省档不写：命令包每帧可以执行成千上万次。

重放不改 Bundle 本身，同一个 Bundle 可以被多次执行、被多张直接列表执行。重放结束时什么都不恢复，调用方的状态就是重放留下的状态。

## 继承规则

编程指南对管线状态继承的原文有两处。

管线状态对象设的那一部分状态不被继承：

> For the graphics pipeline states that are set using PSOs, none of these states are inherited by either direct command lists or bundles. The initial graphics pipeline state for both direct command lists and bundles is set at creation time with the **ID3D12PipelineState** parameter to **ID3D12Device::CreateCommandList**. If no PSO is specified in the call, a default initial state is used.

[参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\managing-graphics-pipeline-state-in-direct3d-12.md:54]

其余状态由 Bundle 继承，拓扑除外；Bundle 里设的状态留在调用方：

> Bundles inherit all graphics pipeline state that is not set with PSOs except for the primitive topology type. The primitive topology is always set to D3D12_PRIMITIVE_TOPOLOGY_TYPE_UNDEFINED when a bundle begins executing. Any state that is set within a bundle (the PSO itself, non-PSO-based state, and resource bindings) affects the state of its parent direct command list.

[参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\managing-graphics-pipeline-state-in-direct3d-12.md:58]

据此，各项状态在 Bundle 开始执行时与执行之后的取值：

| 状态 | Bundle 开始执行时 | 执行之后调用方的值 |
|---|---|---|
| 管线状态（着色器、输入布局、光栅化、深度模板、混合等） | 不继承调用方的：是建列表时给的那一份，没有给时是运行时的缺省初始状态 | Bundle 里设过时是 Bundle 设的；没有设时仍是开始执行时的那一份 |
| 图元拓扑 | 不继承，置为未定义 | Bundle 里设过时是 Bundle 设的；没有设时仍是未定义 |
| 视口、裁剪框 | 继承调用方的 | 不变：这两个入口在 Bundle 上不允许调用（运行时丢弃） |
| 混合系数、模板参考值、顶点与索引缓冲 | 继承调用方的 | Bundle 里改过的留在调用方 |
| 根签名与根参数 | 继承调用方的 | Bundle 里改过的留在调用方 |
| 视图实例掩码 | 不继承，从缺省的 0 开始 | Bundle 里设过的带出到调用方；没有设过时留在 0 |

根签名与根参数的继承另有一句："Bundles inherit the command list's root signature bindings … If a bundle needs to change some of the inherited root signature bindings, it must first set the root signature to be the same as the calling command list (the inherited bindings do not become stale)." [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\using-a-root-signature.md:37]

视图实例掩码的规则出自视图实例化规范，并说明与管线状态的继承语义相同：

> Bundles do not inherit the view instance mask in from the caller, and the state starts at the default of 0. … View instance mask state set by a bundle does leak back out to the caller after the bundle completes. These inheritance semantics are similar to PSOs.

[参考: ext-src\DirectX-Specs\d3d\ViewInstancing.md:190-195]

视图实例掩码这一条运行时不录包：开发板实测的 Bundle 里没有设缺省掩码的包（Bundle 的包数总比应用录的次数多两个，就是设初始管线状态与拓扑未定义这两条，见下文的实测），置 0 只能由驱动在重放开始时做。执行之后调用方的掩码留在 0、不恢复执行之前的值：规范说这一条的继承语义与管线状态对象相同，而 Bundle 开始执行时的管线状态与拓扑就是执行之后调用方的值。电脑上实测（取值见 [testing.md](testing.md) 的"验证记录"），NVIDIA GeForce RTX 4070 SUPER 的三个 LUID 与 Intel UHD Graphics 770 都是这样：Bundle 里不设掩码的绘制不出图，没设掩码的 Bundle 执行之后调用方也不出图，Bundle 里设了掩码之后调用方随后的绘制与 Bundle 里那次绘制相同。WARP 不同：命令包继承调用方的掩码，没设掩码的命令包执行之后调用方的掩码不变。本驱动按规范与硬件驱动的做法。

管线状态与拓扑这两条由运行时落实，驱动照办重放的包。开发板实测（探针 `-x12` 的 `opt_bundle`，两个适配器相同；驱动日志原文、驱动包与日期见 [testing.md](testing.md) 的"验证记录"）：应用的 Bundle 只录了一次 `RSSetDepthBias(-1000, 0, 0)`，运行时在 Bundle 开头另录了两个包，设缺省初始的管线状态与未定义的拓扑。那份缺省初始管线状态是运行时建设备之后自己建的（只有顶点段、没有像素着色器、`rasterized=none`），运行时在每张新建直接列表的复位之后也把它设上。执行之后调用方的管线状态是这一份、拓扑未定义，调用方随后的绘制按"拓扑未设"跳过。

运行时在每张 Bundle 开头都录这两个包，与应用自己录了什么无关：`bundle close` 的包数 = 应用录的次数 + 2。开发板实测四处，应用录 4、5、5、1 次，关闭时的包数依次是 `6 packets`、`7 packets`、`7 packets`、`3 packets`（两个适配器相同；日志文件名、日期与原文见 [testing.md](testing.md) 的"验证记录"）。因此探针 `draw_bundle` 与 `draw_bundle_create` 的 `6 packets` 是应用在 Bundle 里录的 4 次调用（设管线状态、三角形列表、1 个顶点缓冲视图、一次绘制；建列表时给了初始管线状态）加这 2 个包。

本驱动的落实：

- Bundle 不维护自己的状态：录制的入口只把参数存成命令包，不看列表里的根签名、管线状态与拓扑。
- 重放调用的就是直接列表的内部函数，因此 Bundle 里设过的状态落在调用方，之后调用方的命令按这些状态执行。
- 管线状态：重放开始时不动调用方的管线状态，以运行时录进 Bundle 的包为准（上文的开发板实测）。执行之后调用方要绘制，用的是 Bundle 里设过的那一份，Bundle 没有设时是开始执行时的那一份。
- 重放开始时把调用方的拓扑置为未定义并置拓扑脏位，与运行时录的那一条同一效果，运行时没有录时也成立。Bundle 里没有设拓扑时其中的绘制按"拓扑未设"拒绝；设了拓扑时按命令包重设，并留在调用方。
- 重放开始时把调用方的视图实例掩码置 0，不存执行之前的值。Bundle 里设过掩码时调用方是 Bundle 设的值，没有设过时留在 0。规则见[视图实例化的设计](../../cmd-12x/view-instancing/design.md)的"Bundle 的继承"。
- Bundle 里没有重设根签名时，绘制用调用方的根签名与根参数；重设了别的根签名时，之后的绘制按调用方的根签名摘要核对，不通过时拒绝（见[绘制与输入装配的设计](../draws/design.md)的拒绝项）。

深度偏移与条带切断的值随管线状态走：Bundle 里每一条设管线状态（应用录的，或运行时录在开头的那一条）都使两个值回到所设管线状态里的值；在其后调 `RSSetDepthBias` 或 `IASetIndexBufferStripCutValue`，值留在调用方；调用方在 Bundle 之后再设管线状态，又回到管线状态的值（见[其它 12_x 选项的设计](../../cmd-12x/options-12x/design.md)的"换管线状态时的恢复"）。

## ExecuteIndirect 的命令包

`ExecuteIndirect` 在 Bundle 上录成一个命令包：签名句柄、最大命令数、参数缓冲与计数缓冲两个放置的各字段。录制时不核对签名与缓冲，重放时走直接列表的同一个入口逐项核对，因此签名与缓冲的规则只有一份。

直接列表的间接执行按签名收绘制、带索引绘制、派发与网格派发四种动作参数（图形与计算两支各自展开，[间接绘制](../../queries-indirect/draw-indirect/design.md)）；同一个重放入口自然得到这些签名的间接执行，命令包的类型与布局不变。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 命令包放在 Bundle 自己的 CPU 内存，不从 PanVK 命令池取 | Bundle 不提交到队列，只要能在重放时按次序读；从池里取会把寿命绑到池与队列 | 给 Bundle 也取一条命令缓冲，重放时重放整条缓冲 | [推断] |
| 按 256 KiB 的块增长，包按 8 字节对齐 | 一次录制常有上千个包，追加的代价与包数无关；块跨复位复用 | 每个包单独分配 | [参考: ext-src\vkd3d-proton\libs\vkd3d\vkd3d_private.h:3620-3621] |
| 命令包只存参数副本 | Bundle 关闭之后、重放之前应用可以改自己的数组 | 存指向调用方数组的指针 | [推断] |
| 重放调直接列表的同一批内部函数 | 录制与重放的参数核对只有一份；Bundle 改过的状态自然留在调用方 | 重放时另走一套只读参数的命令编码 | [推断] |
| 重放开始把调用方的拓扑类型置为未定义 | 编程指南规定 Bundle 不继承拓扑类型 | 只清拓扑值、不改"已设"标志（Bundle 里没有设拓扑时绘制会误用调用方的拓扑） | [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\managing-graphics-pipeline-state-in-direct3d-12.md:58] |
| 管线状态不继承这一条不在重放开始时另做，以重放的包为准 | 运行时把建列表时给的管线状态（没有给时是缺省初始状态）录成 Bundle 里的包，重放照办就落到调用方；本驱动另建一份缺省管线状态，会与建列表时给了初始管线状态的情形冲突 | 重放开始时由驱动清掉或替换调用方的管线状态 | 开发板实测，见"继承规则" |
| Bundle 没设视图实例掩码时，执行之后调用方的掩码留在 0 | 规范写明掩码的继承语义与管线状态对象相同，Bundle 开始执行时的值就是执行之后调用方的值；电脑上实测 NVIDIA 与 Intel 的驱动都是这样 | 重放结束后恢复调用方执行之前的掩码（只有执行之后的值与 WARP 相同：WARP 的命令包在重放期间也继承调用方的掩码） | [参考: ext-src\DirectX-Specs\d3d\ViewInstancing.md:190-195]；电脑实测见 [testing.md](testing.md) |
| `pfnExecuteBundle` 只在详细档写一行 | 命令包每帧可以执行成千上万次，缺省档每次执行写一行会把日志刷满；详细档的一行写出重放之后调用方的状态（图元拓扑与视图实例掩码）与重放的包数 | 缺省档每次执行写一行关键行 | [推断] |
| 描述符堆在重放时与调用方比较 | 编程指南要求 Bundle 的堆与调用方相同；录制时不核对可以省一次读调用方状态 | 录制时比较（重放时调用方的堆可能已换） | [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\recording-command-lists-and-bundles.md:305] |
| 未知的命令包类型停止重放，不跳过 | 跳过之后的状态与录制时不再一致，剩余的命令会按错的状态执行 | 跳过未知包继续 | [推断] |
