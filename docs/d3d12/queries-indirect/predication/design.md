# 预测的设计

本文件写 D3D12 谓词的录制规则：哪些命令受谓词控制、谓词值怎样在设置时快照、解析成的 32 位值是什么意思、每个被预测的入口在什么位置开与关区间、哪些入口让 meta 操作同样受控、谓词开着时整视图清除走哪条路径、谓词从哪来以及它需要哪条屏障，最后写本驱动与参考实现的不同之处与运行时一侧的实测。接口见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 被预测与不被预测的命令

D3D12 的规定原文：被预测的操作是 `DrawInstanced`、`DrawIndexedInstanced`、`Dispatch`、`CopyTextureRegion`、`CopyBufferRegion`、`CopyResource`、`CopyTiles`、`ResolveSubresource`、`ClearDepthStencilView`、`ClearRenderTargetView`、`ClearUnorderedAccessViewUint`、`ClearUnorderedAccessViewFloat` 与 `ExecuteIndirect`；`ExecuteBundle` 本身不被预测，Bundle 里的上述操作被预测；`ResolveQueryData`、`BeginQuery` 与 `EndQuery` 不被预测 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/predication.md:46-64]。本驱动另把 `ResolveSubresourceRegion` 按 `ResolveSubresource` 处理 [推断]：两者都解析一段多采样样本。

| 类别 | 命令 | 谓词怎么生效 |
|---|---|---|
| 预测 | 非索引与带索引绘制、派发、`ExecuteIndirect` | 入口在核完参数之后开区间，自己的命令录完关区间 |
| 预测 | 两种纹理清除（整视图与带矩形）、缓冲 UAV 清除、纹理与资源的拷贝、两种解析 | 同上；meta 一侧的覆盖由 `cover_meta` 决定 |
| 不预测 | `ResolveQueryData`、`BeginQuery`、`EndQuery`、屏障两种、`WriteBufferImmediate`、`AtomicCopyBufferRegion`、`DiscardResource`、`ExecuteBundle` 本身、`SetPredication` 本身 | 不套区间 |
| 不预测 | 驱动的内部操作：遮挡查询的汇集与二值解析、待清的兑现、谓词解析本身 | 都在区间之外 |

`ExecuteBundle` 不在自己的区间里：重放时 Bundle 里的每个被预测入口各自套区间，Bundle 自己的列表对象没有谓词状态。列表的谓词归调用方：直接列表在开始时没有谓词（`d3d12_cmd_list_predicate_clear` 在复位与销毁时清空），计算与复制两类列表同样收 `pfnSetPredication`，三类列表共用一份状态。

## 快照与解析

谓词是应用缓冲里的一段 64 位值，`D3D12_PREDICATION_OP_EQUAL_ZERO` 表示"全部 64 位为零时其后的命令不执行"，`NOT_EQUAL_ZERO` 表示"至少一位非零时不执行" [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_predication_op.md]。规范要求设置时快照：GPU 执行到 `SetPredication` 时就取定值，应用之后改写原缓冲不影响已设的谓词 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/predication.md:29]。Vulkan 的条件渲染允许实现每次命令前重读谓词缓冲，不能依赖它快照，因此驱动不把应用缓冲直接交给条件渲染。

`pfnSetPredication` 先取目标：资源句柄为空时经 `d3d12_cmd_list_bind_target` 核录制态，只清掉列表的谓词，不结束开着的通道、不录命令；非空时经 `d3d12_cmd_list_dispatch_target` 取目标（结束开着的通道并兑现待清，与 `d3d12_cmd_list_recording_target` 同一份规则，另交出列表对象）。之后在录制时录一次内部计算着色器 `predicate_resolve`：从应用缓冲的 GPU 地址读两个 32 位字（不要求 `shaderInt64`），按操作写一个 32 位结果到命令池的临时缓冲，0 表示不执行、1 表示执行。解析之后录一条屏障（计算着色器写到条件渲染读）。快照因此在 GPU 执行到这条命令时取得，应用之后改写原缓冲只影响下一次 `SetPredication`。

真值表 [参考: ext-src/vkd3d-proton/libs/vkd3d/shaders/cs_resolve_predicate.comp]：

| 操作 | 源值（64 位） | 解析结果（32 位） | 其后的命令 |
|---|---|---|---|
| `EQUAL_ZERO` | `0x0000000000000000` | 0 | 跳过 |
| `EQUAL_ZERO` | 其余取值（含 `0x0000000100000000`） | 1 | 执行 |
| `NOT_EQUAL_ZERO` | `0x0000000000000000` | 1 | 执行 |
| `NOT_EQUAL_ZERO` | 其余取值（含 `0x0000000100000000`） | 0 | 跳过 |

推常量三项：`src` 是 64 位源值的 GPU 地址（资源地址加 `AlignedBufferOffset`）、`dst` 是解析结果的 GPU 地址、`invert` 为 0 对应 `EQUAL_ZERO`、非 0 对应 `NOT_EQUAL_ZERO`。着色器写 `dst = ((src 两个 32 位字都为 0) != (invert != 0)) ? 0u : 1u`。一次派发一个线程、一组。

## 谓词区间

两个区间函数在 `d3d12_cmd_predicate.c`：`d3d12_cmd_predicate_begin` 在列表有谓词且不是 Bundle 时，经后端表的 `cmd_set_predicate` 把临时缓冲与偏移设上，`cover_meta` 一并交下去，返回是否设上；`d3d12_cmd_predicate_end` 在设上过时经同一项传空缓冲清掉。列表没有谓词、是 Bundle 或后端失败时 `begin` 返回假，入口仍然录命令（没有任何谓词）。后端失败按 `d3d12_cmd_list_backend_failed` 处理。

区间的规则：

1. 位置在入口取到录制目标、处理过 Bundle 并核完参数之后，入口自己的命令之前；每个出口都关掉区间（原函数体移进同文件的静态函数，入口只做"取目标 → 开区间 → 调静态函数 → 关区间"）。
2. 区间里不结束入口之外开的渲染通道。拷贝、解析与 UAV 清除的入口取目标时已经结束开着的通道；绘制与 `ExecuteIndirect` 的图形一支可能在区间里结束上一个通道，因此它们与渲染目标、深度模板清除一样不让 meta 操作受谓词控制（`cover_meta` 假）。
3. 谓词不开时区间函数不调后端，各入口录进命令缓冲的内容与没有谓词时逐条相同。

各入口的 `cover_meta`：

| 入口 | 命令列表表下标 | `cover_meta` | 理由 |
|---|---|---|---|
| `pfnDrawInstanced`、`pfnDrawIndexedInstanced` | 2、3 | 假 | 区间里可能结束上一个通道；绘制本身受条件渲染控制 |
| `pfnDispatch` | 4 | 假 | 派发不发 meta 操作 |
| `pfnExecuteIndirect` | 16 | 假 | 图形一支与绘制相同；派发一支的展开由条件渲染跳过 |
| `pfnClearRenderTargetView`、`pfnClearDepthStencilView` | 7、8 | 假 | `ClearAttachments` 本身受条件渲染控制 |
| 两种 `pfnClearUnorderedAccessView` | 5、6 | 真 | 缓冲 UAV 清除与整张清颜色图像经 meta 的计算或图形作业，谓词需要覆盖它们 |
| `pfnCopyTextureRegion` | 10 | 真 | 纹理与缓冲、图像与图像之间的拷贝经 meta |
| `pfnResourceCopy`、`pfnCopyBufferRegion` | 11、13 | 真 | 资源拷贝可能经 meta |
| `pfnResourceResolveSubresource`、`pfnResourceResolveSubresourceRegion` | 14、54 | 真 | 解析经 meta 的图形作业 |

| `pfnCopyTiles` | 12 | 假 | 逐块拷贝直接录进命令缓冲，不发 meta 操作；谓词区间只包住拷贝（[块拷贝的设计](../../tiled/copy-tiles/design.md)） |

## meta 覆盖

PanVK 的图形 meta 以 `LOAD_OP_DONT_CARE` 开通道 [参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_meta_clear.c:482]、[参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_meta_copy_fill_update.c:1497]、[参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_meta_blit_resolve.c:644]。只让绘制受条件渲染控制时，被跳过的片元作业仍把未定义的瓦片内容写回目的，目的会被改成垃圾。因此 PanVK 的命令缓冲状态加一位 `cover_meta`，`pfnSetPredication` 经 D3D12 一侧的入口设它：

- `cover_meta` 为真时，`meta_compute_start` 与 `meta_gfx_start` 不关掉条件渲染；为假时它们保存状态、关掉条件渲染，结束时恢复。
- 图形 meta 开通道时把 `DONT_CARE` 当 `LOAD`：预载目的内容，被跳过时原内容原样写回；不跳过时绘制覆盖整个渲染区域，结果与 `DONT_CARE` 相同。换算在 `att_set_clear_preload` 一处。
- meta 里遇到 `LOAD_OP_CLEAR` 时写一行原因、仍然执行。PanVK 的图形 meta 不应出现 `CLEAR`；出现了说明某条路径不再满足上面的前提，日志供排查。

代价：谓词开着时每次图形 meta 多一次目的内容预载。谓词不开时这条换算不生效，命令流与改前逐条相同。

## 谓词开着时的整视图清除

渲染目标与深度模板的整视图清除在谓词开着时不能记成待清，也不能开 `LOAD_OP_CLEAR` 的小通道：待清会在谓词之外兑现，`LOAD_OP_CLEAR` 的小通道在谓词开着时会把清除值写进目的而不管谓词。两条路径都会让被跳过的清除仍然生效。

因此列表有谓词、且是整视图时，`rt_clear_record` 把这次清除按"带一个覆盖整个视图的矩形"处理：`x`、`y` 为 0，宽高取该 mip 尺寸，层数取视图记录的层数；随后走带矩形的分支，即 `LOAD` 通道加通道内的 `ClearAttachments`。后者本身受条件渲染控制，谓词跳过时目的不变。待清表里因此没有谓词开着时录下的项。

这条分支要给那个矩形分配一格。分配失败时写一行原因并跳过这一次清除，不退回记待清：谓词之外兑现的待清会让被跳过的清除生效，与谓词的含义相反。原因行写出命令列表、视图、尺寸、层数与分配的那一格，按"拒绝要写原因"写对象与取值 [推断]。

## 谓词的来源与屏障

D3D12 没有谓词查询 [参考: ext-src/DirectX-Specs/d3d/CounterAndQueries.md:242-243]。应用的谓词值通常是遮挡查询或流输出统计查询的结果：翻译层用一个计算着色器把查询结果写成 64 位布尔，再以 `NOT_EQUAL_ZERO` 或 `EQUAL_ZERO` 调 `SetPredication` [参考: ext-src/D3D12TranslationLayer/src/Query.cpp:838-880]、[参考: ext-src/D3D12TranslationLayer/src/Query.cpp:1181-1189]。流输出溢出是"`PrimitivesStorageNeeded` 的差大于 `NumPrimitivesWritten` 的差" [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:20.4.10]。

应用写谓词缓冲的着色器或拷贝在 `UNORDERED_ACCESS` 或 `COPY_DEST` 状态，读它的解析着色器在 `PREDICATION` 状态；后者在 D3D12 的状态表里与 `INDIRECT_ARGUMENT` 同一个值，前端的障碍规则头把这两个名字都映射到 `D3D12_BARRIER_RESOURCE_STATE_INDIRECT_ARGUMENT`（`d3d12_barrier_rules.h`）。前端的阶段与访问常量因此给条件渲染各一位：`D3D12_CMD_STAGE_CONDITIONAL_RENDERING` 与 `D3D12_CMD_ACCESS_CONDITIONAL_RENDERING_READ`，取值等于 `VK_PIPELINE_STAGE_2_CONDITIONAL_RENDERING_BIT_EXT` 与 `VK_ACCESS_2_CONDITIONAL_RENDERING_READ_BIT_EXT`，由编译期断言核对。应用按 D3D12 的规则录 `UNORDERED_ACCESS → PREDICATION` 或 `COPY_DEST → PREDICATION` 的屏障，换算之后就是解析着色器读之前的那条屏障。

`SetPredication` 自己在解析之后录一条 `COMPUTE_SHADER`/`SHADER_WRITE → CONDITIONAL_RENDERING`/`CONDITIONAL_RENDERING_READ` 的屏障：解析结果在临时缓冲里，条件渲染在每条被预测的命令之前读它。

## 与参考实现的不同

vkd3d-proton 的 `SetPredication` 同样先结束已开始的条件渲染、从临时内存取 4 字节派发 `cs_resolve_predicate.comp`、录屏障、再以这 4 字节开始条件渲染；开通道之前与之后、`Close` 之前结束与重开条件渲染 [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:17670-17767]、[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:2118-2146]、[参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:8927-8930]。它的拷贝、解析与不在通道里的清除没有谓词代码，`ExecuteBundle` 上的 `SetPredication` 被忽略 [参考: ext-src/vkd3d-proton/libs/vkd3d/bundle.c:1220]。

本驱动有三处不同：

| 不同 | 本驱动 | vkd3d-proton | 理由 |
|---|---|---|---|
| 覆盖范围 | 绘制、派发、间接执行、拷贝、清除与解析全部受控 | 只预测绘制、派发、间接执行与通道里的 `ClearAttachments` | D3D12 的名单包含拷贝、清除与解析 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/predication.md:46-64]；PanVK 的拷贝与解析都经 meta 发成计算或图形作业，加一位 `cover_meta` 就能一并覆盖 |
| 区间的实现 | 每个入口在自己的命令之前设上 32 位值、之后清掉；区间可以跨渲染通道的开与关 | 以 Vulkan 的条件渲染区间为单位，开通道前后结束并重开 | PanVK 的条件渲染在开始与结束时不录指令，跨通道没有影响；而 Vulkan 的两个入口要求区间完整地在子通道里或通道外，每个被预测的命令各开一次区间最省状态 |
| 设备不支持条件渲染时 | 设备不支持 `VK_EXT_conditional_rendering` 时该列表不设谓词，被预测的入口仍然执行 | 改成间接命令，由计算着色器按谓词把参数写 0 | 内部设备在 v10 起报这个扩展；回退做法要在每次被预测的绘制之前插一次内部派发与屏障，瓦片式 GPU 上还要结束并重开通道，拷贝、清除与解析仍覆盖不到 |

## 1084 与运行时一侧的实测

能力 1084（`D3D12DDI_FEATURE_D3D12_PREDICATION_106`）仍回答 `Supported=FALSE`。WDK 的文档只写"查询驱动对预测的支持"，没有说明这一位控制什么 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ne-d3d12umddi-d3d12ddicaps_type.md:197-199]；vkd3d-proton 写明原生运行时对 `D3D12_FEATURE_PREDICATION` 返回 `E_NOTIMPL` [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:5495-5501]。这一位回答假不改变运行时是否把非空谓词交给驱动，驱动按自己的规则实现。

在电脑上用 WARP 设备运行的探针实测到三件运行时一侧的行为，写在这里供上板对照：

- 核心运行时拒绝在复制列表上调用 `SetPredication`：`pfnCloseCommandList` 返回 `0x80004005`，随后设备移除（`0x887a0001`）。驱动一侧三类列表都接受设谓词，收到时仍然解析与记录。
- 清谓词只能给 `EQUAL_ZERO`：资源句柄为空、`AlignedBufferOffset` 为 0 时，`Operation` 取 `NOT_EQUAL_ZERO` 被运行时判为非法；驱动对两种操作都按规则核对，运行时不交给驱动的那一种因此走不到。
- WARP 在谓词开着时连 `ResolveQueryData` 的结果也不写。规范里这三项不被预测 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/predication.md:46-64]；探针因此把查询录在谓词之外，避开这一处实现差异。本驱动的 `ResolveQueryData` 不在区间里，不受影响。

流输出统计一项另需两件事：图形管线状态的根签名带 `D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT`，统计缓冲的 `BufferFilledSize` 在查询开始之前清零。这两条属流输出一侧的约定，探针按它们建管线状态与缓冲。

开发板上的对应核对：运行时的驱动日志里有没有设谓词的关键行、有没有 `ddi stub: command list pfnSetPredication`；内部设备建成行的四项特性是否为 1。步骤见 [testing.md](testing.md)。
