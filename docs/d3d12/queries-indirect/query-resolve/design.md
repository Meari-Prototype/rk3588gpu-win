# 查询解析的设计

本文件写查询堆的建立规则与查询结果的解析：收哪些堆、遮挡堆为什么用一块缓冲、两类统计堆背后的查询池、规则头里的对照表与结果大小、五路解析、汇集表的格式与时机，以及各设计选择的理由。注册与日志见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 收哪些堆

查询堆的建立类型与查询类型是两个枚举。本模块的建堆路径收七类堆；视频解码统计堆（类型 4）的缓冲由本模块建出，查询的录制与解析归[视频辅助命令](../../../video/d3d12-video/aux-commands/README.md)。七类堆每一类背后各有一种对象（`d3d12_query_heap.c` 的 `struct d3d12_query_heap`）：

| 堆类型 | 背后对象 | 归哪个小模块 |
|---|---|---|
| `TIMESTAMP`（1）、`COPY_QUEUE_TIMESTAMP`（5） | 内部逻辑设备上的 `VK_QUERY_TYPE_TIMESTAMP` 查询池（写时间戳的地方），另有一块 `Count × 8` 字节的内联缓冲（存已结束的时间戳，与遮挡堆同一路径、建堆时清零） | [时间戳查询](../../commands/timestamp-queries/README.md) |
| `OCCLUSION`（0） | 一块 `Count × 8` 字节的缓冲，驱动自己建在一块内部堆上 | 本模块与[遮挡查询](../occlusion/README.md) |
| `SO_STATISTICS`（3） | 一块 `Count × 16` 字节的缓冲，与遮挡堆同一路径 | 本模块与[流输出](../../gs-tess-so/stream-output/README.md) |
| `VIDEO_DECODE_STATISTICS`（4） | 一块 `Count × 32` 字节的缓冲，每项 `D3D12DDI_QUERY_DATA_VIDEO_DECODE_STATISTICS_0022` 的四个字段 | 本模块建堆与缓冲；查询的录制与解析归[视频辅助命令](../../../video/d3d12-video/aux-commands/README.md) |
| `PIPELINE_STATISTICS`（2）、`PIPELINE_STATISTICS1`（7） | `VK_QUERY_TYPE_PIPELINE_STATISTICS` 查询池，统计位前 11 位全开；`PIPELINE_STATISTICS1` 在启用 `meshShaderQueries` 时另加两位，并另建一个 `VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT` 池 | 本模块与[管线统计](../pipeline-stats/README.md) |

流输出统计（3）收下：背后是一块 `Count × 16` 字节的内联缓冲，建法与遮挡堆相同，堆建立时要求内部设备报变换反馈查询；四种查询的开始、结束、汇集与解析见[流输出](../../gs-tess-so/stream-output/README.md)（`D12-GTS-SO`）。视频解码统计（4）收下：背后是一块 `Count × 32` 字节的内联缓冲，建法与遮挡堆相同，CPU 映射保持到拆堆；每项是 `D3D12DDI_QUERY_DATA_VIDEO_DECODE_STATISTICS_0022` 的四个字段，CPU 一侧写这一项、视频解码的伴随段按 GPU 地址读它，查询的录制与解析归[视频辅助命令](../../../video/d3d12-video/aux-commands/README.md)。枚举跳过的 6 与 8 及更大的取值不是查询堆类型，返回 `E_INVALIDARG`。

`Count` 为 0 返回 `E_INVALIDARG`，`NodeMask` 只收 0 与 1（单适配器）。校验次序固定：参数指针、`Type`、`Count`、`NodeMask`；一处的拒绝不再看后面的字段。

运行时在核心级与普通级设备上不让应用建 `TIMESTAMP` 与 `VIDEO_DECODE_STATISTICS` 以外的堆，规则见[时间戳查询的设计](../../commands/timestamp-queries/design.md)的"本驱动收哪些查询堆"。因此本模块收的遮挡堆、流输出统计堆与两类统计堆只在驱动报 11_0 及以上等级时出现，驱动不按等级另拒。

## 遮挡堆背后的缓冲

遮挡堆不对应 Vulkan 查询池。堆背后是一块 `Count × 8` 字节的缓冲，每个下标一项 `uint64`（通过深度模板测试的样本数）：

- 承载它的内部堆由驱动自己建（`d3d12_heap_create`）：`L0`、CPU 页属性写合并、放缓冲、单节点，大小是 `Count × 8`。
- 缓冲经后端表的 `buffer_create` 建在内部堆上，堆对象记下缓冲句柄、GPU 地址与承载它的内部堆。
- 建好之后映射一次，把整段清零，再解除映射。清零之后每个下标在被查询写入之前解析都读到 0，二值遮挡的解析对 0 写 0。
- 销毁时先拆缓冲、再拆内部堆、最后释放内部堆对象的内存。

当 `Count × 8` 放不进 `SIZE_T` 时（32 位目标上的极长缓冲），这条缓冲无法创建。因此建堆时按 `SIZE_T` 核对，超出时返回 `E_OUTOFMEMORY` 并写原因。

缓冲的映射、建缓冲与建堆各有一类失败。三类失败按相反次序拆掉已建的对象，再返回失败：映射失败拆缓冲与内部堆，建缓冲失败拆内部堆，建堆失败只释放堆对象的内存。每一类写一行对象、字段与取值。

遮挡堆不参与首次提交初始化（`d3d12_query_heap_needs_init` 对遮挡堆返回假）：建堆时缓冲已清零，没有要初始化的查询池。

两类时间戳堆的内联缓冲采用同一条路径（每项 8 字节，原因行里的堆类型名写 `timestamp` 或 `copy queue timestamp`），建在查询池之前；查询池建立失败时随之拆掉。时间戳堆同样不参与首次提交初始化，结束与解析见下面"五路解析"的时间戳一行。

## 两类统计堆背后的查询池

两类统计堆各建一个 `VK_QUERY_TYPE_PIPELINE_STATISTICS` 查询池：`PIPELINE_STATISTICS` 的统计位取前 11 位全开（`D3D12_QUERY_STAT_ALL`，`0x7ff`）；`PIPELINE_STATISTICS1` 在内部设备启用 `meshShaderQueries` 时取 13 位（`0x1fff`），并另建一个 `VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT` 池，槽数相同。11 个统计位与 `D3D12_QUERY_DATA_PIPELINE_STATISTICS` 的 11 个字段、Vulkan 的统计位一一对应，复制结果时 Vulkan 从低位到高位写出；多出的两位落在结果的第 11、12 个 `UINT64`（偏移 88、96），网格图元从另一个池复制到偏移 104。

后端建池失败时前端返回 `E_NOTIMPL` 并写原因。内部逻辑设备没有启用 `pipelineStatisticsQuery` 时也按这一条处理：PanVK 在那种设备上不建统计池。`PIPELINE_STATISTICS1` 的网格图元池与多出的两位另要 `meshShaderQueries`，没有启用时两个池都无法创建，前端退回 11 位并写一次原因。运行时据此认为这一类不支持，不会把原因视为参数无效。

两类统计堆在第一次被提交的列表引用时初始化查询池，由提交入口认领，后端在那一批最前面整池复位，再逐下标空开空关一次（机制见[时间戳查询的设计](../../commands/timestamp-queries/design.md)的"查询池的初始化"；七类堆里只有这两类用它）。`PIPELINE_STATISTICS1` 的堆初始化两个池。

## 规则头

`d3d12_query_rules.h` 是 header-only 的纯函数头，不写日志、不改状态：

| 名字 | 内容 |
|---|---|
| `d3d12_query_type_matches_heap` | 堆建立类型能收哪些查询类型：遮挡堆收遮挡与二值遮挡，两类时间戳堆收时间戳，两类统计堆各收同名的一种；流输出统计堆收四种流，视频解码统计堆收一种；表外取值一律对不上 |
| `d3d12_query_result_size` | 一项结果的字节数：遮挡、二值遮挡与时间戳 8，流输出统计 16（两个 `UINT64`），管线统计 88（11 个 `UINT64`），管线统计 1 112；其余 0 |
| `D3D12_QUERY_STAT_*` | 11 个统计位的位常量，位号与两个统计结构的字段次序一致 |
| `D3D12_QUERY_STAT_ALL` | 统计池要计的全部分项，前 11 位全开 |

规则头用 SDK 的两个统计结构 `D3D12DDI_QUERY_DATA_PIPELINE_STATISTICS` 与 `_STATISTICS1` 的字段名写偏移断言：第 n 个字段的偏移等于 `8 × n`，两个结构的大小分别是 88 与 112 [SDK: um/d3d12.h:4527-4558]。前端不引 Vulkan 头，位常量与 `VkQueryPipelineStatisticFlagBits` 的相等由 `d3d12_cmd_panvk.c` 的编译期断言核对。

## 解析的入口与区间核对

`pfnResolveQueryData`（命令列表表下标 22）收时间戳、遮挡、二值遮挡、四种流输出统计与两类管线统计。公共次序：

1. 经 `d3d12_cmd_list_recording_target` 核对录制态、取设备与命令缓冲，并结束开着的渲染通道（解析的命令不能落在通道里）。
2. 核对堆：句柄为空或对象没有建出写一行原因、跳过；查询类型与堆的建立类型不对应写一行原因、跳过。时间戳堆上的非时间戳查询保持原来的原因行（`is not a timestamp query type (D12-QRY)`）。
3. `ElementCount` 为 0 时什么也不录，也不写原因。
4. 区间按 64 位算：`StartElement` 加 `ElementCount` 越过堆的 `Count`，写一行原因、跳过。
5. 目的是建出的缓冲：句柄为空、对象没有建出、资源类型不是缓冲、后端缓冲为空，各写一行原因、跳过。
6. 目的偏移按 8 字节对齐；目的区间按该项查询的字节数算，`DestinationOffset` 加 `ElementCount × 结果字节数` 越过缓冲时写一行原因、跳过。三个量都化成 64 位再比较，偏移接近 2^64 时第一个比较就拒绝。
7. 时间戳以外的各路把堆记进列表的查询堆表（只有两类统计堆真正记下），然后按查询类型采用五路解析之一。

## 五路解析

时间戳一路的规则归[时间戳查询](../../commands/timestamp-queries/README.md)，列在表的第一行以便对照；其余五路归本模块。

| 查询类型 | 录制的命令 |
|---|---|
| 时间戳 | `cmd_copy_buffer` 把堆的内联缓冲的 `[8×StartElement, 8×(StartElement+ElementCount))` 整段复制进目的缓冲的 `DestinationOffset` 处，再屏障（传输读 → 传输写）。内联缓冲由 `EndQuery` 写入（写池、带 `WAIT` 复制这一项、屏障），没有结束过的下标因建堆清零而得 0；区间里有本进程从没有结束过的下标时写一行原因。规则与依据见[时间戳查询的设计](../../commands/timestamp-queries/design.md)的"结束与解析" |
| 遮挡 | 先汇集（见下节），再用 `cmd_copy_buffer` 把堆缓冲的 `[8×StartElement, 8×(StartElement+ElementCount))` 整段复制进目的缓冲的 `DestinationOffset` 处 |
| 二值遮挡 | 先汇集，再屏障（传输写 → 计算读），派发内部着色器 `query_binary`，再屏障（计算写 → 传输读写与计算读写）。着色器把每项按"非 0 即 1"归一，写 8 字节进目的缓冲 |
| 流输出统计 | 先汇集，再用 `cmd_copy_buffer` 把堆缓冲的 `[16×StartElement, 16×(StartElement+ElementCount))` 整段复制进目的缓冲的 `DestinationOffset` 处。一项是 `NumPrimitivesWritten` 与 `PrimitivesStorageNeeded` 两个 64 位值 |
| 管线统计 | `cmd_copy_query_results`，步长 88 |
| 管线统计 1 | `cmd_fill_buffer` 把目的区间填 0，屏障（传输写 → 传输写），再按步长 112 从统计池复制（13 位时每项写 104 字节，含 `ASInvocations` 与 `MSInvocations`），最后从网格图元池按同一步长、目的偏移加 104 复制 8 字节 |

二值遮挡的着色器要目的缓冲的 GPU 地址（资源建出时记下，包含它在堆里的放置偏移）；堆缓冲的地址在建立时记下。目的地址为 0 时写一行原因、跳过。

管线统计 1 的目的区间按 112 字节算：一项结果占 112 字节，统计池没有写到的项与没有来源的网格图元项先填 0，读到的取值确定。

## 汇集

汇集把列表里已结束的各段求和写进各查询堆的缓冲（`d3d12_cmd_query_gather`）。待汇集表为空时什么也不做。遮挡与二值遮挡的一项是一个 8 字节的样本数，四种流输出统计的一项是两个 8 字节（写出的图元数与需要的图元数）；堆按建立类型定字段数（遮挡 1、流输出统计 2），汇集与解析都按它算每段结果的字节数。

1. 待汇集表按 `(堆, 下标, 池, 槽)` 排序。指针的次序不重要，重要的是同一堆的项相邻、同一下标的段按池与槽排好。
2. 每一段的结果复制进命令池临时缓冲的一段：遮挡一段 8 字节，流输出统计一段 16 字节，`cmd_copy_query_results` 的步长按字段数取 8 或 16。同一池连续的槽合成一次复制。
3. 上传汇集表：一项 16 字节，字段是目的下标、首个结果号、结果个数、补足 16 字节的末字（填 0）。单次上传不超过 65536 字节，超出分段；表项 16 字节，上限是它的整数倍，分段之后每段都是完整的表项。同一张列表里有两个待汇集的堆时，每组结果区的起点按该组内的段数推进。
4. 屏障：传输写 → 计算读。
5. 按堆各派发一次 `query_gather`：推常量是各段结果的地址、这一堆的汇集表地址、堆缓冲的地址、表项数与字段数；每个表项一个线程，把该项的各段按字段逐个求和后覆盖写进堆缓冲的该下标。
6. 屏障：计算写 → 传输读写与计算读写。
7. 清空待汇集表。

汇集的时机有两处：列表关闭时，以及遮挡堆或流输出统计堆的解析之前。解析可能在另一张列表里录（例如下一帧），记在列表上的段到那时已经没有了，因此关闭时先汇集。

同一下标在一张列表里再次 `BeginQuery` 时，旧段已被丢弃（见[遮挡查询的设计](../occlusion/design.md)），因此汇集的写是覆盖而不是累加。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 遮挡堆背后用一块缓冲，不用 Vulkan 遮挡查询池 | 一次查询跨多个通道时要在通道之间求和，缓冲由汇集着色器按目的下标写，解析时整段复制或归一；堆的缓冲随建堆清零，没有要初始化的池 | 每段记在一个池里、解析时再按堆求和的映射表（解析常在另一张列表里，映射表到那时已经没有了） | [参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:1939] |
| 二值遮挡的解析经内部着色器归一 | Vulkan 的遮挡查询给出样本数，D3D12 的二值结果只能是 0 或 1；同一个堆两种查询共用 | 复制之后在主机上归一（结果要等 GPU 完成）、或每项多记一次二值查询 | 本文"五路解析" |
| 管线统计 1 先填 0 再按步长 112 复制，网格图元一项另从一个池复制 | 网格图元不是 Vulkan 的管线统计位；统计池没有计到的项与没有来源的网格图元项靠填充确定 | 复制后补三项（结果已写出，要再录一次填充）；把网格图元写入统计池的某一位 | [SDK: um/d3d12.h:4542-4558]；Vulkan 的 `VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT` |
| 统计池无法创建时返回 `E_NOTIMPL` | 多半是内部设备没有启用 `pipelineStatisticsQuery`（`PIPELINE_STATISTICS1` 另可能是 `meshShaderQueries`）；运行时据此认为这一类不支持，而不是参数无效 | 返回后端的 `HRESULT`（运行时按参数无效处理） | 本文"两类统计堆背后的查询池" |
| 解析一律在渲染通道外录 | 本驱动的录制入口经公共解析结束通道，解析的命令不能落在通道里 | vkd3d-proton 的通道内延迟解析（需要另一套状态机） | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:17414] |
| 遮挡堆不用首次提交初始化 | 建堆时缓冲已清零，每个下标都可复制 | 首次提交时初始化（多一批命令，且没有可写的值） | 本文"遮挡堆背后的缓冲" |
| 时间戳堆另建一块内联缓冲，采用遮挡堆的同一条路径 | 解析只复制建堆时清零的缓冲，没有结束过的下标得 0，与 Windows 上的驱动和 WARP 一致；不需要首次提交初始化 | 照 vkd3d-proton 首次提交时逐下标写时间戳（没有结束过的下标解析出那一时刻） | [时间戳查询的设计](../../commands/timestamp-queries/design.md)的"结束与解析" |
