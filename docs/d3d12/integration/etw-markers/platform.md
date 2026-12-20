# ETW 与标记的外部规则

本文件写分配日志与 GPU 时间标记的系统规则：provider 与负载、何时输出、D3D12 驱动句柄的口径、批量标记与历史缓冲的要求，以及本驱动要满足的条件。本模块怎么做见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

每条按"系统的行为、对驱动的要求、依据、判定"写，判定分三档：

- `原文`：资料直接写明。
- `推断`：资料没有直接写明，依据一列写推断链。
- `没有依据`：查过的资料里都没有。

## 分配日志的系统规则

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 1 | provider 与事件 | provider 是 `Microsoft-Windows-D3DUmdLogging`（GUID `a688ee40-d8d9-4736-b6f9-6b74935ba3b1`），三个事件：1 `MapAllocation`（Start）、2 `RundownAllocation`（DC_Start）、3 `UnmapAllocation`（Stop）。三者共用版本 0、通道 `0x10`、级别 0、任务 1 与关键字 `0x8000000000000001`。 | 用户态驱动注册 provider，建映射时写事件 1，解除时写事件 3，会话要求 rundown 时每个现存映射写一条事件 2。 | `[SDK: um/umdetw.h:12-13、22-43]` | 原文 |
| 2 | 负载 | 40 字节紧排：`hD3DAllocation`、`hDxgAllocation`、`Offset`、`Size`、`Usage`、`Semantic`。`Usage` 位 0 是 `Packed`，位 1 是 `Renamed`；`Semantic` 0 是 D3D 资源，5～`0xFFFF` 驱动自定。 | 六个字段按原值写；解除映射时传与建立映射时相同的参数。 | `[SDK: um/umdprovider.h:151-159]`、`[网页: learn UMDEtwLogUnmapAllocation]` | 原文 |
| 3 | 何时输出 | 资源占用一个分配时写事件 1；资源打包进更大的分配时置 `Packed`，`Offset` 与 `Size` 写资源在其中的范围；销毁资源或分配改作他用时写事件 3，参数同建立时。 | 一块分配上有多个对象时，用 `Packed` 与偏移、范围区分；属主写应用可见的对象。 | [D3D 运行时的分配日志](../../../external/d3d-runtime/README.md)的"何时输出" | 原文 |
| 4 | D3D12 的 `hD3DAllocation` | 说明只写 D3D10 的口径：`CreateResource` 的 `hResource`。D3D12 的堆是 `D3D12DDI_HHEAP`，资源是 `D3D12DDI_HRESOURCE`，两者都由运行时给私有内存，驱动句柄就是 `pDrvPrivate`。 | 属主取运行时私有内存里那个对象的地址。 | 说明页只写 D3D10 的口径，D3D12 的句柄结构见 `[SDK: um/d3d12umddi.h]` | 推断 |
| 5 | 注册与 rundown | provider 按进程注册；注册之后任何时候都可能收到 `CAPTURE_STATE` 要求 rundown。 | 登记表在整个进程里维护，不能只在某一次会话里维护；注销前把表清空。 | `[SDK: um/umdetw.h]`、[诊断事件的设计](../../../kmd/diagnostics/etw/design.md)的"用户态驱动的分配日志" | 原文 |

## 标记与历史缓冲

| # | 要点 | 系统的行为 | 对驱动的要求 | 依据 | 判定 |
|---|---|---|---|---|---|
| 6 | 列表的标记位 | 运行时在 `pfnCreateCommandList` 里给 `CommandListFlags`：`ENABLE_MARKERS`（0x1）表示这张列表要记标记，`ENABLE_FULLPIPELINE_MARKERS`（0x2）表示开始时间戳在命令开始处写。 | 两位都要能收下；没有 `ENABLE_MARKERS` 的列表按普通路径录制与提交。 | `[SDK: um/d3d12umddi.h:790-794]` | 原文 |
| 7 | `pfnSetMarker` 的参数 | 运行时在列表上调 `pfnSetMarker(hCommandList, UINT64)`；低 32 位是逐次递增的 API 序号，高 32 位是本列表的 `FirstAPISequenceNumberHigh`，高位变化时另起一段。 | 序号数组按调用次序追加，时间戳写进本列表的历史缓冲。 | `[SDK: um/d3d12umddi.h:1883]`、[D3D12 命令列表的设计](../../commands/command-lists/design.md) | 原文 |
| 8 | 批量标记模式 | 一次 `ExecuteCommandLists` 交多张带标记的列表时，驱动须按批量标记模式提交，每个列表一项 `D3DDDI_BATCHEDMARKERDATA`（`hRTCommandListHandle`、`FirstAPISequenceNumberHigh`、低 32 位数组）；历史缓冲句柄进 `HistoryBufferArray`。 | 多列表提交一律按 `D3DDDIMLT_BATCHED` 交；`hRTCommandListHandle` 取建列表时运行时的句柄。 | 驱动 DDI 的说明；`D3DDDI_BATCHEDMARKERDATA` 的字段见 `[SDK: um/d3dumddi.h]` | 原文 |
| 9 | 能力 1071 | 批量标记能力按 `BOOL` 回答。报真表示驱动能在一次提交里交多张带标记的列表。 | 报真之前，标记录制、历史缓冲与批量提交都要成立。 | `[SDK: um/d3d12umddi.h]` 的 `D3D12DDICAPS_TYPE_0073_SUPPORT_BATCHED_MARKERS` | 原文 |
| 10 | 历史缓冲的精度 | 系统在适配器启动时查询类型 10，每节点 4 字节；精度只接受 0 与 32～64，1～31 或大于 64 使适配器启动失败。精度 0 的节点由系统改调 `DxgkDdiFormatHistoryBuffer`。 | 用户态驱动只是在精度非 0 时才有可用位；内核驱动须报每个节点 64 并实现格式化。 | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_historybufferprecision.md:59-68]` | 原文 |
| 11 | 历史缓冲的分配 | 分配要带 `HistoryBuffer`（`0x4000`）与 `CpuVisible`（`0x1`）标志，只放光圈段；GPU 侧不缓存，用户态在最后一个时间戳之后不需要清理缓存。 | 用户态为每张带 `ENABLE_MARKERS` 的列表建一个历史缓冲，大小与布局按[历史缓冲的布局与分配](../../../kmd/diagnostics/perf-data/reference.md)。 | dxgmms2 建分配时的核对（[性能数据的平台规则](../../../kmd/diagnostics/perf-data/platform.md)的"建分配时系统对标志的核对"） | 原文 |
| 12 | 时间戳的次序 | 历史缓冲的前两项是本次提交的开始与结束时间戳，其后按调用次序每个标记一项；开始与结束两个时间戳不论 `ENABLE_FULLPIPELINE_MARKERS` 都要写。 | 标记的时间戳按调用次序写；开始时间戳在命令开始处或标记处按标志写。 | [历史缓冲的布局与分配](../../../kmd/diagnostics/perf-data/reference.md) | 原文 |
| 13 | 系统的设备开关 | 设备要先经 `D3DKMT_ESCAPE_HISTORY_BUFFER_STATUS` 得到 `Enabled` = 1；这个开关只在有 ETW 会话打开 `Microsoft-Windows-DxgKrnl` 的 `0x4000` 关键字时才回 1。没有开关时系统在驱动建成分配之后回滚，返回 `0xC0000001`。 | 建历史缓冲之前先确认开关；开关为 0 时不建。 | [性能数据的平台规则](../../../kmd/diagnostics/perf-data/platform.md)的"设备开关怎样打开" | 原文 |
| 14 | 时间戳怎样进 ETW | 系统在提交时核对历史缓冲（`HistoryBuffer` 位与驻留计数不小于 2），在 DMA 包完成的 DPC 里读时间戳，按 `Microsoft-Windows-DxgKrnl` 的关键字 `0x4000` 写 ETW。 | 用户态只负责写时间戳；读出与写 ETW 由系统做。 | [性能数据的平台规则](../../../kmd/diagnostics/perf-data/platform.md)的"何时调格式化、传什么" | 原文 |
| 15 | 硬件调度 | 硬件调度（`HwSch` = 1）时 D3D12 的提交走硬件队列，历史缓冲经 `pfnSubmitHistorySequenceCb` 交，内核驱动不参与这一路。 | 本驱动不报硬件调度，这一路不在本模块的范围。 | [性能数据的平台规则](../../../kmd/diagnostics/perf-data/platform.md)的"硬件调度时的提交" | 原文 |
| 16 | 历史缓冲的容量与格式化 | GPU 内核驱动报每个节点 64 条标记，实现时间戳格式化与历史缓冲分配，`RKGPU_CAP_HISTORY_BUFFER` 能力位常置。 | 用户态按这个容量建历史缓冲，不另报容量。 | [性能数据的参考](../../../kmd/diagnostics/perf-data/reference.md) | 原文 |
