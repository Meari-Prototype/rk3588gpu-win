# 管线统计的设计

本文件写两类管线统计查询在驱动里的做法：堆背后的查询池与统计位、首次提交初始化、开始与结束为什么在渲染通道外、结果的字节数，以及启用 `pipelineStatisticsQuery` 的代价与设计选择。表项与日志见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 两类堆与两个查询类型

D3D12 的管线统计有两个查询类型，各对应一种堆：

| 堆类型 | 查询类型 | 一项结果 |
|---|---|---|
| `PIPELINE_STATISTICS`（堆类型 2） | `PIPELINE_STATISTICS`（查询类型 3） | 11 个 `UINT64`（88 字节） |
| `PIPELINE_STATISTICS1`（堆类型 7） | `PIPELINE_STATISTICS1`（查询类型 10） | 112 字节：前 11 个 `UINT64` 与统计计数对应，之后三项是放大与网格着色器的计数 |

堆类型与查询类型是两个枚举，取值不同：`PIPELINE_STATISTICS1` 作为堆类型是 7、作为查询类型是 10；枚举跳过的 9 不是任何一类取值 [SDK: um/d3d12umddi.h:2277、2282-2291]。

两类堆背后各是内部逻辑设备上的一个 `VK_QUERY_TYPE_PIPELINE_STATISTICS` 查询池：`PIPELINE_STATISTICS` 的统计位取前 11 位全开（`d3d12_query_rules.h` 的 `D3D12_QUERY_STAT_ALL`）；`PIPELINE_STATISTICS1` 在内部设备启用 `meshShaderQueries` 时取前 13 位（`D3D12_QUERY_STAT_ALL_MESH_SHADER`，加任务与网格调用数两位）。Vulkan 的统计位从低位到高位逐项计数，`vkCmdCopyQueryPoolResults` 按位从低到高把计数写进结果 [参考: ext-src/vulkan-docs/chapters/queries.adoc:1217-1220、2088]；D3D12 的 11 个字段与它一一对应，字段偏移是 `8 × 位号`（规则头里的偏移断言核对）。

`PIPELINE_STATISTICS1` 的后三项：`ASInvocations` 与 `MSInvocations` 是上面两位，按位序落在结果的偏移 88 与 96；`MSPrimitives` 在 Vulkan 里不是管线统计的一位，而是独立的查询类型 `VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT`，因此这类堆另建一个这种类型的查询池，槽数相同，解析时单独复制到偏移 104。两个池的开始与结束各录一次，解析先填 0、插屏障，再从统计池按 112 字节的步长复制（13 位时每项写 104 字节），最后从网格图元池按同一步长、目的偏移加 104 复制 8 字节。内部设备没有启用 `meshShaderQueries` 时两个池都无法创建：统计池退回 11 位，三项按 0 解析，写一次原因。`PIPELINE_STATISTICS` 堆与解析不变。

统计位为什么全开：D3D12 的 `QueryType` 只说"管线统计"，应用在解析之后按字段取值，驱动事先不知道应用会读哪几项。只开其中几项时，没开的项复制出来是缺的。

## 首次提交初始化

统计池建成后每个下标处于 Vulkan 的"未初始化"状态，带 `VK_QUERY_RESULT_WAIT_BIT` 复制它违反 VUID-vkCmdCopyQueryPoolResults-None-09402。时间戳堆与统计堆因此都在第一次被提交的列表引用时初始化：

1. 录制：`pfnBeginQuery`、`pfnEndQuery` 与 `pfnResolveQueryData` 在录进命令缓冲之前把堆记进列表的查询堆表。同一个堆在一次录制里只记一次。
2. 提交：队列的提交入口按列表次序对每个记下的堆调 `d3d12_query_heap_claim_init`；原子地把标志换成"已认领"，换出 0 的调用方才初始化。
3. 初始化：后端在本批最前面放一条队列自有的命令缓冲，对池 `vkCmdResetQueryPool(0, Count)`，再对每个下标空开空关一次（`CmdBeginQuery` 与 `CmdEndQuery`，控制位 0）。空的开始与结束让每个下标都产生一份可复制的结果，数值是 0。

时间戳堆的第三步行法不同：逐下标写一次时间戳。按池类型分支在 PanVK 一侧的实现里（`panvk_d3d12_cmd.c` 的 `panvk_d3d12_internal_cmd_init_query_pool`），池的类型记在池对象上。

遮挡堆不初始化：它背后是一块缓冲，建堆时已清零。

## 开始与结束在渲染通道外

`pfnBeginQuery` 与 `pfnEndQuery` 对两类统计经 `d3d12_cmd_list_recording_target` 取设备与命令缓冲。这个取用会结束开着的渲染通道：开始与结束的命令与池的复位都要落在通道外。

- 开始：`cmd_begin_query` 传 `precise` 假、`reset` 真。Vulkan 要求开始之前复位，而 D3D12 没有单独的复位入口；因此在这一步先复位这一个下标再开始，复位在命令缓冲里录（`vkCmdResetQueryPool`）。不使用主机复位：堆的池可能还在 GPU 上被别的提交使用，主机复位要等那些查询完成。
- 结束：`cmd_end_query` 不复位。同一个下标在结束之后再次开始时才需要复位，由下一次开始做。

堆的初始化按列表与提交的次序记账：开始时把堆记进列表，提交时认领，与时间戳堆同一套。认领只发生一次，之后的解析都读到可用的结果。

## 启用 pipelineStatisticsQuery

D3D12 在 11_0 级要求管线统计查询，因此内部逻辑设备启用 `pipelineStatisticsQuery`（[设备模式](../../backend/device-mode/design.md)的"启用特性"第 39 项）。

启用之后 PanVK 在所有片元着色器里编进一段统计代码（`panvk_vX_shader.c` 读 `enabled_features->pipelineStatisticsQuery` 一处，调 `panvk_nir_lower_fs_stats`）：统计计数写向查询的地址，运行时按查询地址判断有没有统计查询在录。没有统计查询时只多一次比较。

代价：所有已上板的像素着色器二进制随之改变（片元段的指令多一段）。这一项的风险在驱动包上按 `d3d12probe.exe -draw` 回归核对（见 [testing.md](testing.md)）。

统计池无法创建时（内部设备没有启用这一项），PanVK 的建池入口写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED`；前端折算成 `E_NOTIMPL` 并写原因，见[查询解析的设计](../query-resolve/design.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 统计堆用自己的 PanVK 查询池，开始与结束在渲染通道外 | 管线统计查询少（多为调试与性能分析），每次结束一次通道的代价可以接受；池的语义与 D3D12 的统计查询一一对应 | 照遮挡查询按段录制、用汇集着色器求和 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:17466-17486、17506-17517] |
| 统计位前 11 位全开（管线统计 1 在启用 `meshShaderQueries` 时为 13 位） | 应用在解析之后按字段取值，驱动事先不知道要读哪几项 | 只开应用声明的那几项（D3D12 的建立参数里没有这个声明） | [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:10815] |
| 开始之前复位这一个下标、不用主机复位 | 堆的池可能还在 GPU 上被别的提交使用，主机复位要等它们完成 | 主机复位（`vkResetQueryPool` 要求该区间的已提交命令全部完成，且要求启用 `hostQueryReset`） | [参考: ext-src/vulkan-docs/chapters/queries.adoc:697-704] |
| 管线统计 1 先填 0 再按步长 112 复制，网格图元一项另从一个池复制 | 网格图元不是 Vulkan 的管线统计位，只能来自独立的查询池；先填 0 时池没有写到的项读到的取值确定 | 把 13 位按 112 的步长写出后不填；把网格图元写入统计池的某一位 | [SDK: um/d3d12.h:4542-4558]；Vulkan 的 `VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT` |
| 启用 `pipelineStatisticsQuery` | D3D12 在 11_0 级要求管线统计查询；统计代码按查询地址判断，没有统计查询时只多一次比较 | 不启用（统计堆与统计查询都无法创建） | 本文"启用 pipelineStatisticsQuery" |
