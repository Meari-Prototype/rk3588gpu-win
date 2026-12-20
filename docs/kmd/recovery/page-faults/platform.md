# 页错误的外部行为

本文留本模块的上报口径、dxgkrnl 的页错误通知要求与板上证据。MMU 故障状态字的编码见 [异常与故障码](../../../external/mali-g610/faults.md#MMU%20故障状态)。

## 1. Mali-G610 的故障状态

MMU 中断的故障位、`INT_CLEAR` 的用法与 AS0 的语义见[进程地址空间的外部行为](../../memory/process-vm/platform.md#MMU%20中断)。故障状态字的位、访问类型、异常码与硬件级换算见 [异常与故障码 › MMU 故障状态](../../../external/mali-g610/faults.md#MMU%20故障状态)。

- 走表级与上报层级的关系见同一节；本模块按叶 = 0 换算为 `3 - 硬件级`。
- 状态为 0 时按 `W` 记录。多半是中断测试写 `RAWSTAT` 触发的，不是真页错误。
- 故障地址与附加信息的寄存器见 [异常与故障码 › MMU 故障状态](../../../external/mali-g610/faults.md#MMU%20故障状态)。

## 2. dxgkrnl 的页错误通知

- 通知类型 `DXGK_INTERRUPT_DMA_PAGE_FAULTED` = 9，`DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED` 见 [SDK: d3dkmddi.h:705]。
- 上报路径与 IRQL 见 [中断与 DPC 的系统规则](../../../external/dxgkrnl/README.md#中断与%20DPC%20的系统规则)。
- `DmaPageFaulted` 的字段定义见 [SDK: d3dkmddi.h:1062-1078]。本项目的填法见 [reference.md](reference.md#1.%20页错误上报的字段)。
- `FaultedFenceId` 确定不了时，置 `DXGK_PAGE_FAULT_FENCE_INVALID`。[SDK: d3dkmddi.h:1065-1066]
- `PageFaultFlags` 的位：`WRITE` = 0x1、`FENCE_INVALID` = 0x2、`ADAPTER_RESET_REQUIRED` = 0x4、`ENGINE_RESET_REQUIRED` = 0x8、`FATAL_HARDWARE_ERROR` = 0x10、`IOMMU` = 0x20、`HW_CONTEXT_VALID` = 0x40、`PROCESS_HANDLE_VALID` = 0x80。[SDK: shared/d3dkmdt.h:2309-2330]
- 后两位的含义是“归不到硬件队列，但归得到硬件上下文 / 进程”：`HW_CONTEXT_VALID` 只在置了 `FENCE_INVALID` 时用，联合体里放硬件上下文；`PROCESS_HANDLE_VALID` 同理放进程句柄。[SDK: shared/d3dkmddi.h:1116-1121]
- 系统侧的判定以系统反汇编 `dxgmms2!VidSchiProcessHwQueuePageFaultedDpc` 为准，头文件只说明各标志的含义：那条 DPC 先测 `FENCE_INVALID`（0x2），置了才往下走；再测 `HW_CONTEXT_VALID`（0x40）、`ADAPTER_RESET_REQUIRED`（0x4）与 `ENGINE_RESET_REQUIRED`（0x8），置了 `FENCE_INVALID` 且这三位都不置时记 `0x119`（`VIDEO_SCHEDULER_INTERNAL_ERROR`）子类型 `0xD` 并进入出错处理；`FENCE_INVALID` 未置时整段判定不执行。`PROCESS_HANDLE_VALID`（0x80）不进这条判定，它只决定联合体取哪个对象。开发板实测：那一轮硬件调度下驱动仍报 `DMA_PAGE_FAULTED`，`PageFaultFlags` 只有 `FENCE_INVALID`（0x2），`HW_CONTEXT_VALID` 与 `ADAPTER_RESET_REQUIRED`、`ENGINE_RESET_REQUIRED` 都不置，正落在这条判定上（见第 3 节）。
- `FaultedVirtualAddress` 为 0 表示故障另有原因，此时看 `FaultErrorCode`。[SDK: d3dkmddi.h:1071]
- `FaultErrorCode`：`IsDeviceSpecificCode` 为 0 时，低 31 位取 `DXGK_GENERAL_ERROR_CODE`。页错误 = 0，非法指令 = 1。[SDK: d3dkmdt.h:2331-2355]
- `FaultedProcessHandle` 是 `DxgkDdiCreateProcess` 的 `hDxgkProcess`；不明时为 NULL。[SDK: d3dkmddi.h:1076-1077]
- 三个“未知”值：`DXGK_PRIMITIVE_API_SEQUENCE_NUMBER_UNKNOWN` = `ULONGLONG_MAX`，`DXGK_BIND_TABLE_ENTRY_UNKNOWN` = `UINT_MAX`，`DXGK_RENDER_PIPELINE_STAGE_UNKNOWN` = 0。[SDK: d3dkmdt.h:2371-2372][SDK: d3dkmdt.h:2299]
- `PageTableLevel` 的定义只说“出错操作所描述的页表级”，没有说 0 是叶还是根。[SDK: d3dkmddi.h:1074]
- 记录 `0x119` 之后系统是只把进程置错，还是一定复位引擎，未查到。
- 不带复位标志时，驱动已经自己杀掉出错的组，系统侧的后续由 TDR 或设备移除决定 `[推断]`。

## 3. 开发板实测

| 项 | 值 |
|---|---|
| translation fault，叶级 | `status 7cd002c3`，exception `0xc3`，access 2（read），`PageTableLevel` 0 |
| translation fault，根级 | `status 04c003c0`，exception `0xc0`，access 3（write），`PageTableLevel` 3 |
| execute 的权限故障 | `status 000001cb`，exception `0xcb`，access 1（execute），`PageTableLevel` 0（硬件走表级 3） |
| AS0 页错误 | 未在板上触发 |
| 单次用户 AS 页错误后的设备 | `alive_probe` 全 SUCCESS，后续正常链 PASS |
| 硬件调度下的页错误 | 驱动报 `DMA_PAGE_FAULTED`（`fence 0 (FENCE_INVALID)`，`process` 是 VM 进程的 `hDxgkProcess`）之后，系统以 `0x119`（`VIDEO_SCHEDULER_INTERNAL_ERROR`）子类型 `0xD` 终止；四处参数是 `0xD`、`0x2`、该 `hDxgkProcess`、故障地址 `0x111000`，栈上有 `dxgmms2!VidSchiProcessHwQueuePageFaultedDpc` |
| 硬件队列的故障（`HWQUEUE_PAGE_FAULTED`） | 未在板上触发 |
