# 调度、提交与完成

- 文档号：`EXT-DXG-SCHED`。

本文件写 VidSch 与 dxgkrnl 在提交、提交顺序、上下文优先级、抢占、完成上报、页错误上报和调度日志缓冲上的规则。每条写条件、系统的行为、对驱动的要求和依据。

TDR 与单引擎复位见 [TDR 与引擎复位](tdr.md)，中断与 DPC 见 [README 的中断与 DPC 的系统规则](README.md#中断与%20DPC%20的系统规则)。

## 提交入口

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 虚拟提交是唯一入口 | 普通上下文、分页包、空包 | 在 PASSIVE 调 `DxgkDdiSubmitCommandVirtual` | 实现虚拟入口。物理模式的 `DxgkDdiSubmitCommand` 在渲染路径上收不到调用 | `[SDK: d3dkmddi.h:5218-5245]` |
| 私有数据分两段 | 一次提交 | `pDmaBufferPrivateData` 的开头是用户态驱动的私有数据，长度是 `DmaBufferUmdPrivateDataSize`；其后是内核驱动的部分。整块缓冲按 `ContextInfo.DmaBufferPrivateDataSize` 分配 | 按两个长度切缓冲。用户态段的内部布局由 DDI 双方约定，系统不解释 | `[SDK: d3dkmddi.h:5223-5225]` |
| 没有 DMA 的包也来 | 带 Present 类标志，或 `DmaBufferSize` 为 0，或没有用户态私有数据 | 系统照样调这个 DDI；这次提交的 `SubmissionFenceId` 占一个完成点 | 按空包按序完成，不能跳过不上报 | `[推断]` |

- 多轮上板都没有观察到物理模式 `DxgkDdiSubmitCommand` 的调用；本驱动的物理入口挂桩返回 `STATUS_NOT_SUPPORTED`（`driver/ddi_disp.c` 的 `RkgDxgkSubmitCommandStub`），提交路径见[调度与提交](../../kmd/scheduling/README.md)。
- DMA 缓冲是进程 GPU VA 上的指令流，系统不提供 CPU 指针。分页包的执行与重放见 [分页、段与 GPU 地址](paging-segments.md#分页包)。

## 提交顺序与未完成上限

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 单节点串行提交 | 节点 0 | VidSch 按顺序交包：前一个上下文的 fence 满足后才调下一个 `SubmitCommandVirtual`。GPU 侧的等待也由 VidSch 在提交前暂缓后续提交来实现 | 驱动看到的流已经排好，不必自己处理跨上下文依赖 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/context-monitoring]`、开发板实测 |
| 未完成的包最多 2 个 | 驱动报告 `SchedulingCaps.HwQueuePacketCap = 0` | 板上观察：忙等作业占住节点时，VidSch 向驱动交 2 个包后停止提交，改发抢占，其余包排在它自己的队列里 | 按自己的环空间限流，不依赖这个上限 | 开发板实测 |
| 提交 DDI 里不能等 | 任意提交 | 系统在 PASSIVE 同步调；同节点的后续提交要等它返回 | 只入队并唤醒自己的工作线程，不等 GPU 事件 | `[SDK: d3dkmddi.h:5218-5245]` |

## 上下文优先级

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| WDDM 2.6 收不到优先级 | 驱动报告 WDDM 2.6 | 用户态的 `D3DKMTSetContextSchedulingPriority` 只改 VidSch 的排序与抢占时机，不落内核驱动的 DDI | 内核驱动看不到上下文优先级；要分级只能按自己的判据 | `[SDK: dispmprt.h:3017-3042][SDK: d3dkmddi.h:11183-11192][推断]` |
| 改优先级的 DDI 在 3.2 | 系统改了非硬件调度上下文的优先级 | 调 `DxgkDdiNotifyContextPriorityChange`，传 `SchedulingPriority` 0～31 与 `InProcessPriority` 0/1。该 DDI 在 WDDM 3.2 的接口块里 | 报告 2.6 的驱动不挂，也收不到 | `[SDK: dispmprt.h:3017-3042][SDK: d3dkmddi.h:11183-11192]` |
| 调度属性属硬件调度 | 驱动报告硬件调度能力 | `DxgkDdiSetContextSchedulingProperties` 与 `SetupPriorityBands`、`NotifyFocusPresent`、`SuspendContext` 在 WDDM 2.4 的接口块里，属同一组 | 报告 2.6 软件调度的驱动不挂这一组，VidSch 不会调 | `[SDK: dispmprt.h:2953][推断]` |

## 硬件队列与原生栅栏

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| HAGS 可选 | 驱动不报告 `DXGK_FEATURE_HWSCH` | 系统不要求实现这一族特性。HAGS 要 WDDM 2.7 驱动加符合微软协议的 GPU 侧调度器 | 报告 2.6 的驱动整组不实现 | `[SDK: d3dkmddi.h:1512-1544][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/querying-wddm-feature-support-and-enablement]` |
| 原生栅栏从 3.1 起 | 驱动达到 WDDM 3.2（包含全部 8 个原生栅栏 DDI 槽位与特性接口），且系统特性数据库判定 `DXGK_FEATURE_NATIVE_FENCE`（37 号）为启用 | 所核对版本的 dxgkrnl 在系统侧支持判定中对 37 号硬编码返回 0，不在物理适配器上启用；当系统版本启用 37 号且驱动置位 `SchedulingCaps.NativeGpuFence` 时，初始化阶段查询 `DXGKQAITYPE_NATIVE_FENCE_CAPS`，运行期开放原生栅栏与用户态提交 | 驱动在 `DxgkDdiStartDevice` 中先经特性接口查询 37 号是否启用，仅在系统返回启用且 8 个原生栅栏 DDI 挂接齐全时置位 `SchedulingCaps.NativeGpuFence`；系统未启用时不得置位，否则适配器初始化返回 `STATUS_INVALID_PARAMETER`；无需升级第 2 版特性接口，也不要依赖 `Features\37\Enabled` 强制启用 | 见 [adapter-startup.md 的驱动类特性的打开判定](adapter-startup.md#驱动类特性的打开判定)、`[SDK: dispmprt.h:2879-2913][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/native-gpu-fence-objects]` |
| 硬件调度 DDI 的返回值过滤 | 驱动的 DDI 返回认可集合以外的值 | dxgkrnl 的包装函数记一条 triage 事件（0x40000 类）后把原值交回。各包装函数的认可集合：`SetContextSchedulingProperties` 与 `ResumeContext` 认 `STATUS_SUCCESS`、`STATUS_NOT_IMPLEMENTED`；`SuspendContext` 另认 `STATUS_PENDING`；`ResetHwEngine` 不比较返回值；`SignalMonitoredFence` 认 `SUCCESS`、`NOT_IMPLEMENTED`、`INVALID_HANDLE`、`NO_MEMORY`、`ILLEGAL_INSTRUCTION`、`PRIVILEGED_INSTRUCTION`、`INSUFFICIENT_RESOURCES` 与三个 `0xC01E` 段的值 | 集合以外的失败换成 `STATUS_NOT_IMPLEMENTED` 再返回，不触发这条事件；`DestroyHwQueue` 一律回成功 | dxgkrnl 各包装函数的反汇编 |

## 抢占

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| DDI 标 DISPATCH | 收到抢占请求 | `DxgkDdiPreemptCommand` 头文件标 DISPATCH。驱动报告 `SchedulingCaps.LowIrqlPreemptCommand = 1`（本驱动在 `driver/qai.c` 里报告）后，系统可以在低 IRQL 调 | 报告了这一位就按低 IRQL 写：只做原子操作与唤醒 | `[SDK: d3dkmddi.h:4419-4428]` |
| 必须上报抢占完成 | 抢占请求 | VidSch 等 `DXGK_INTERRUPT_DMA_PREEMPTED`。板上观察：忙等作业让抢占发不出完成时，约 2 s 后 VidSch 进 TDR（`CollectDbgInfo`，原因 0x141） | 不能只记录日志不上报 | `[SDK: d3dkmddi.h:1014-1020]`、开发板实测 |
| 上报的字段 | 报告 `DMA_PREEMPTED` | `DmaPreempted{PreemptionFenceId, LastCompletedFenceId, NodeOrdinal, EngineOrdinal}`；`LastCompletedFenceId` 是抢占前最后完成的提交号 | 填已报出的最后完成值，不填抢占请求号 | `[SDK: d3dkmddi.h:1014-1020]` |
| 重提交的标记 | 抢占后同一个包再交回来 | `Flags.Resubmission` 表示这个包因先前的抢占被重新提交，它是第 8 位（`0x80`） | 要能识别原包，或按新包重做而不重复执行 | `[SDK: d3dkmddi.h:4320]`、开发板实测 |

- 板上一例：fence 4 被撤回，`DMA_PREEMPTED` 上报 last completed 3；重提交的包是 fence 5、`flags 0x80`。因此，重提交会得到新的、更大的 fence 号（开发板实测）。
- 本驱动的抢占处理见[抢占](../../kmd/scheduling/preemption/README.md)。

## 完成上报

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| fence 号由系统分配 | 每次提交 | `SubmissionFenceId` 由系统分配，节点 0 全局单调，分页包在同一序列里。板上日志里 fence 号随提交递增 | 直接用入参编号，不自编号 | `[SDK: d3dkmddi.h:5226]`、开发板实测 |
| 只上报连续完成的最大值 | 多个提交乱序完成 | 系统按节点记最后完成值。节点 0 的最后完成值参与单引擎复位时 `LastAbortedFenceId` 的区间检查，越界蓝屏 0x119；重复或倒退的完成值会破坏这份记录 | 只上报连续完成的最大值；本驱动的做法见[完成上报与栅栏](../../kmd/scheduling/fences/README.md) | `[SDK: d3dkmddi.h:5226][SDK: d3dkmddi.h:8242-8247][推断]` |
| 完成通知的字段 | 报告 `DXGK_INTERRUPT_DMA_COMPLETED` | `DmaCompleted{SubmissionFenceId, NodeOrdinal, EngineOrdinal}` | 节点与引擎序号都填 0 | `[SDK: d3dkmddi.h:1008-1013]` |
| 上报路径 | 完成、抢占与页错误的通知 | 必须经 `DxgkCbSynchronizeExecution`；同步例程里调 `DxgkCbNotifyInterrupt`，紧接着调 `DxgkCbQueueDpc`，DPC 末尾调 `DxgkCbNotifyDpc` | 不在 DPC 或任意线程里直接调 `DxgkCbNotifyInterrupt`；同步例程的调用 IRQL 不高于 DISPATCH | `[SDK: dispmprt.h:1774-1780][SDK: d3dkmddi.h:1212-1227]` |
| monitored fence 由系统推进 | 用户态调 `SignalSynchronizationObjectFromGpu` | 该调用不进内核驱动。系统在前序提交完成后，把该上下文的 fence 推进到用户态传入的值并唤醒等待者 | 只报告 `DMA_COMPLETED`，不写 fence 值 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/context-monitoring]` |
| 等待与 CPU 信号在系统里 | 用户态等 fence，或从 CPU 发信号 | `WaitForSynchronizationObjectFromCpu`、`WaitForSynchronizationObjectFromGpu` 都在 dxgkrnl 里处理；GPU 等待期间 VidSch 暂缓该上下文的后续提交 | 不实现这些 DDI | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/context-monitoring]` |
| TDR 后要补报 | 整卡复位重启完成 | 系统要求节点 0 的 last completed 推进到 last submitted，否则节点一直等 | 在重启末尾补报一次 `DMA_COMPLETED`；复位流程见[TDR](../../kmd/recovery/tdr/README.md) | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8]` |

## 页错误上报

本节写 `DXGK_INTERRUPT_DMA_PAGE_FAULTED`（类型 9）与 `DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED`（类型 12）的处理。dxgkrnl 的 `DxgNotifyInterruptCB` 只把通知转给 VidSch，判定都在 dxgmms2.sys 里；"依据"一栏写"dxgmms2 的反汇编"的，事实来自 dxgmms2 的反汇编，函数名来自公共符号，结构字段没有类型信息；映像版本见 [README](README.md#映像版本)。下文的"硬件队列"指 VidSch 为每个节点记的、已交给驱动而未完成的包，最多 16 项，按提交顺序排列。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 字段 | 报告 `DMA_PAGE_FAULTED` | `DmaPageFaulted{FaultedFenceId, FaultedPrimitiveAPISequenceNumber, FaultedPipelineStage, FaultedBindTableEntry, PageFaultFlags, FaultedVirtualAddress, NodeOrdinal, EngineOrdinal, PageTableLevel, FaultErrorCode, FaultedProcessHandle}`；肇事 fence 确定不了时置 `DXGK_PAGE_FAULT_FENCE_INVALID` | 没有名为 `PageFaultedFenceId` 的字段 | `[SDK: d3dkmddi.h:1063-1078]` |
| 各字段的用途 | `VidSchDdiNotifyInterruptWorker` 处理类型 9 | `NodeOrdinal` 与 `EngineOrdinal` 选节点；`PageFaultFlags` 先过 `VidSchiValidatePageFaultFlags`；`FaultedFenceId` 参与判定；故障地址、绘制序号、管线阶段、绑定表项与错误码拷进肇事上下文的故障记录并写 ETW；`PageTableLevel` 与 `FaultedProcessHandle` 只写 ETW | 节点与引擎序号填对；判定只看 fence 与标志 | dxgmms2 的反汇编 |
| 标志的合法性 | `PageFaultFlags` | 带 `FATAL_HARDWARE_ERROR` 蓝屏 0x119、子类型 0xC；`ADAPTER_RESET_REQUIRED` 与 `ENGINE_RESET_REQUIRED` 同时置、或值不小于 0x100，蓝屏 0x119、子类型 0xD | 两个复位位最多置一个 | `[SDK: d3dkmdt.h:2311-2324]`、dxgmms2 的反汇编 |
| fence 的区间 | 不带 `FENCE_INVALID` | `VidSchiVerifyDriverReportedFenceId` 要求 `FaultedFenceId` 落在 [节点最后完成值, 节点最后提交值]，越界蓝屏 0x119、子类型 1，Arg2 是报出的号、Arg3 是最后完成值 | 不报低于已报完成值或高于已提交值的号 | dxgmms2 的反汇编 |
| 先按完成处理 | 区间检查通过 | `VidSchiProcessIsrCompletedPacket` 从硬件队列的队头逐个弹包，fence 不等于 `FaultedFenceId` 的包一律按已完成处理，直到队头包的 fence 等于它；队列先弹空就蓝屏 0x119、子类型 1，Arg2 是报出的号、Arg3 是最后提交值 | 肇事包之前的提交确已完成之后才报，即按提交顺序报 | dxgmms2 的反汇编 |
| 队头即肇事包 | 停在肇事包上 | `VidSchiProcessIsrFaultedPacket` 不再比 fence，直接把队头包标为页错误，节点最后完成值置为它的 fence；DPC 里 `VidSchiMarkDeviceAsError` 把它所属的设备置错（原因 9）。队头包属于分页设备时蓝屏 0x119、子类型 5 | `FaultedFenceId` 必须是硬件队列里那个包当前的号 | dxgmms2 的反汇编 |
| 等于最后完成值即忽略 | `FaultedFenceId` 等于节点最后完成值 | 区间检查通过，但完成与页错误两步都在开头返回：没有包被标页错误，没有设备被置错，只写一条 ETW | 把号抬到已报的最大号再报，等于不报 | dxgmms2 的反汇编 |
| 已作被抢占交还的包 | 包的 fence 大于抢占应答的 `LastCompletedFenceId` | 应答处理时 `VidSchiProcessIsrPreemptedPacket` 已把这些包移出硬件队列、标为被抢占，日后换新的 fence 重提交。之后按原号报页错误：区间检查通过，完成那一步找不到它，把之后提交的包都按已完成弹出，最后蓝屏 0x119、子类型 1 | 不按原号报。等 VidSch 重提交这个包，按重提交的新号进完成顺序，轮到它时再按新号报 | dxgmms2 的反汇编 |
| 在提交 DDI 内上报 | 驱动在 `SubmitCommandVirtual` 里同步报这次提交的包（页错误或完成） | `VidSchiSendToExecutionQueue` 先写节点最后提交值，再把包放进硬件队列的队尾（与 `VidSchiProcessIsrCompletedPacket` 读的是同一个环），然后才调用提交 DDI。调用之前已放掉节点的排队自旋锁，IRQL 已降回进入时的值；类型 9 的 ISR 处理只用原子操作改环头与包状态，DPC 里取的排队自旋锁此时无人持有；DDI 返回后提交路径不再读写这个包 | 可以在提交 DDI 内按这次提交的号上报；号满足区间、它之前的提交都已报完成即可 | dxgmms2 的反汇编 |
| 设备置错之后的提交 | 包所属的设备已被 `VidSchiMarkDeviceAsError` 置错 | `VidSchiMarkDeviceAsError` 把原因写进设备对象的错误原因字段（推断）。`VidSchiSubmitRenderVirtualCommand` 在分配 DMA 包、调用驱动之前查这个字段与设备对象里另一个状态字段，任一非 0 就 `VidSchiDiscardQueuePacket` 丢弃这个包。被抢占的包由 `VidSchiCompleteRewindPacket` 退回上下文的待提交位置，重提交经过同一个函数（推断） | 设备置错之后，驱动收不到这个上下文的重提交与新提交；为它留着的故障只能在上下文销毁时放掉 | dxgmms2 的反汇编 |
| 带 `FENCE_INVALID` | 软件调度节点 | 载荷改成硬件队列页错误的格式交 DPC（`VidSchiProcessHwQueuePageFaultedDpc`）：按硬件上下文句柄归属须置 `HW_CONTEXT_VALID`；两者都没有、也没置复位位时蓝屏 0x119、子类型 0xD；置了复位位就请求单引擎或整卡复位 | 软件调度没有硬件上下文句柄，找不到肇事包时不发这条通知 | dxgmms2 的反汇编 |
| 硬件调度节点上的类型 9 | 节点是硬件调度节点 | 不带 `FENCE_INVALID` 当场蓝屏 0x119、子类型 0xD | 硬件调度下报 `HWQUEUE_PAGE_FAULTED` | dxgmms2 的反汇编 |
| 类型 12 的归属 | 报告 `HWQUEUE_PAGE_FAULTED` | 只在硬件调度节点上接受，否则蓝屏 0x119、子类型 0xD。不检查 fence 区间，不动节点的硬件队列与最后完成值；DPC 按 `FaultedHwQueue`（或带 `FENCE_INVALID` 与 `HW_CONTEXT_VALID` 时按 `FaultedHwContext`）找设备并置错。`FaultedFenceId`（硬件队列的进度 fence）只写 ETW | 硬件调度下没有上报顺序的约束，句柄必须有效 | `[SDK: d3dkmddi.h:1107-1132]`、dxgmms2 的反汇编 |

- 系统只在处理驱动报的页错误时把设备置错。被抢占的肇事包在等重提交期间，驱动没有报出这条页错误，它的设备通常不在错误状态，重提交仍然到来；设备已因别的原因被置错（同一设备另一个上下文的页错误、复位）时，重提交不再到来。设备对象里这两个字段的确切含义未查明：错误原因字段由 `VidSchiMarkDeviceAsError` 写入原因码，另一个状态字段的写入点没有逐条读。
- 抢占应答处理完之后，节点的最后完成值就是应答里的 `LastCompletedFenceId`；之后的页错误校验与这个值比较，没有另记"被抢占"的号。
- 单引擎复位的 `LastAbortedFenceId` 遵守同一条规则：必须是硬件队列里存在的 fence，或者最后完成值 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md:70-73]`。
- 区间检查与完成那一步的两处蓝屏，在 VidSch 全局的一个配置字节为 1 时改为置复位请求标志并丢弃通知。该字节取自适配器配置的一个位，含义未查到。开发板实测：页错误上报出过 0x119、子类型 1（Arg2 1874774、Arg3 1874775），说明本驱动运行时该字节为 0。
- 本驱动的页错误上报见[调度与提交 › 完成上报与栅栏 › 节点 0 的页错误上报](../../kmd/scheduling/fences/design.md#KMD-SCH-FENCE-PF%20节点%200%20的页错误上报)：软件调度的页错误记在故障项上，由 `submit.c` 的退役表按提交顺序在故障项到表头时报，号是那一项当时的号——肇事提交自己的号、认领被抢占保留项的重提交的新号，或接过故障的下一次提交的号；硬件调度下当场报 `HWQUEUE_PAGE_FAULTED`。

## 调度日志缓冲

本节写 `DxgkDdiSetSchedulingLogBuffer` 所给缓冲的生命周期：系统何时设置、何时更换、何时解除并释放。事实来自 dxgmms2 与 dxgkrnl 的反汇编，函数名来自公共符号；映像版本见 [README](README.md#映像版本)。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 设置 | 适配器初始化分页进程（`VIDMM_GLOBAL::VidMmInitializePagingProcess`），节点是硬件调度节点 | `VidSchiCreateNodeSchedulingLog` 分配缓冲、在头部写入条目数，经 dxgkrnl 的 `ADAPTER_RENDER::DdiSetSchedulingLogBuffer` 调驱动：节点与引擎序、条目数 2048、CPU 与 GPU 地址，`InterruptEntry` 取条目数的 3/4。开发板实测：2048 条、中断索引 1536 | 记下缓冲；这次调用在 `DxgkDdiStartDevice` 之后 | dxgmms2 的反汇编、`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_setschedulinglogbuffer.md:88]` |
| 返回值 | 驱动返回 | dxgkrnl 的包装函数在驱动没有挂这个 DDI 时返回 `STATUS_NOT_IMPLEMENTED`；返回值不是 `STATUS_SUCCESS`、`STATUS_NOT_IMPLEMENTED`、`STATUS_NO_MEMORY` 时记一条 triage 事件（0x40000 类）。`VidSchiCreateNodeSchedulingLog` 把 `STATUS_SUCCESS` 与 `STATUS_NOT_IMPLEMENTED` 都当作成功，换上新缓冲；其它失败释放新缓冲，节点继续用旧缓冲 | 接受时返回 `STATUS_SUCCESS` | dxgkrnl、dxgmms2 的反汇编 |
| 更换 | 驱动上报 `SCHEDULING_LOG_INTERRUPT` 且 VidSch 全局的一个标志位置位时，`VidSchDdiNotifyDpc` 排异步重建 `VidSchiAsyncReCreateSchedulingLog`（新缓冲 8192 条，标志不置时 2048 条）；`VidSchCaptureLogs` 也会排 | 经同一个 DDI 交新缓冲；DDI 成功返回后换上新缓冲、释放旧缓冲 | DDI 返回之前停止写旧缓冲，此后只写新缓冲 | dxgmms2 的反汇编、`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_setschedulinglogbuffer.md:86]` |
| 解除 | `VIDMM_GLOBAL` 析构（适配器拆除） | `VidSchiDestroyNodeSchedulingLog` 先等在途的异步操作，再调同一个 DDI：`NumberOfEntries` 0、`LogBufferCpuVa` NULL、`LogBufferGpuVa` 0、`InterruptEntry` 0；不看返回值，随即释放缓冲 | 接受这一组入参，丢掉旧指针，返回成功；此后不写 | dxgmms2 的反汇编 |
| 解除早于 `StopDevice` | 停用适配器 | dxgkrnl 的 `DpiFdoStopAdapter` 先调 `DpiRemoveAdapter` → `DxgkRemoveAdapter` → `DXGADAPTER::Stop` → `DXGADAPTER::Destroy` → `ADAPTER_RENDER::Destroy`（其中 `VidMmTerminateAdapter`、`VidSchTerminateAdapter`），之后才调 `DpiDxgkDdiStopDevice` | `DxgkDdiStopDevice` 进入时缓冲已释放；停设备的路径不得再写 | dxgkrnl 的反汇编 |
| 重新设置 | 启动适配器 | `DpiFdoStartAdapter` 先调 `DpiDxgkDdiStartDevice`，再调 `DxgkAddAdapter` 建适配器，之后才按上面的"设置"一行调 DDI；节点不是硬件调度节点时不调 | 新缓冲在 `StartDevice` 之后到来；不调时驱动手上不能留有上一次的指针 | dxgkrnl、dxgmms2 的反汇编 |
| 电源与 TDR 不更换 | D3 → D0、整卡 TDR | 不解除缓冲。`VIDMM_GLOBAL::RestoreFromPurge` → `VIDMM_GLOBAL::InitPagingProcessVaSpace` → `VidSchRecommitSchedulingLogs` → `VIDMM_SCH_LOG::RecommitSchLog` 只重新提交 GPU 地址的映射，CPU 地址不变，不再调 DDI | 保留指针，回到 D0 或复位之后继续写同一块缓冲 | dxgmms2 的反汇编 |

- 设置与解除都只对硬件调度节点，门控里另有一个不小于 2500 的版本字段，含义未查明。异步重建所看的全局标志位的来源未查明。
- 本驱动的做法见[调度日志](../../kmd/hw-scheduling/sched-log/README.md)。

## monitored fence 对象

用户态用 `D3DDDI_MONITORED_FENCE` 同步对象跨上下文等信号。上面完成上报表的信号与等待规则对它同样适用。

| 项 | 内容 | 依据 |
|---|---|---|
| 类型 | `D3DDDI_SYNCHRONIZATIONOBJECT_TYPE` 的 5 号，WDDM 2.0 起 | `[SDK: d3dukmdt.h:1393]` |
| 建法与三件套 | 出参三件套：`InitialFenceValue`、`FenceValueCPUVirtualAddress`（CPU 只读映射）、`FenceValueGPUVirtualAddress`（GPU 读写的映射）。置 `NoGPUAccess` 建时 fence 不进 GPU 地址空间，出参 GPU VA 恒 0，计数器恒按 64 位存。本项目 Vulkan 驱动的建法在 `pan_wddm_fence.h` | `[SDK: d3dukmdt.h:1790-1793、1866-1871]` |
| 计数器 | 64 位单调，初值由建立方在 `InitialFenceValue` 传入 | `[SDK: d3dukmdt.h:1866]` |
| TDR 饱和值 | 设备复位时系统把被复位上下文的 monitored fence 信号到最大值（`UINT64_MAX`），`NoSignalMaxValueOnTdr` 置位才免除。读到饱和值即按设备丢失处理 | `[SDK: d3dukmdt.h:1786-1788]` |
| 先等后信号被接受 | `WaitForSynchronizationObjectFromGpu` 先于信号提交被接受，VidSch 暂缓该上下文的后续提交，直到另一个 CPU 或 GPU 信号把 fence 推到值。板上用 monitored fence 验证通过 | 开发板实测 |

## 超时

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 先抢占再 TDR | 节点长时间不完成 | VidSch 先发抢占，等约 1 s。超过 `TdrDelay`（缺省 2 s）没有进展就进 TDR，见 [TDR 与引擎复位](tdr.md#注册表键)。板上一轮：提交后 2.0 s 收到 `PreemptCommand`，约 1 s 后 TDR 到来 | 等锁、等应答的时间要远小于 1 s，否则排在后面的 fence 会被判超时 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-registry-keys]`、开发板实测 |
| 驱动的作业超时轮不到 | 驱动自带作业超时 | VidSch 的抢占与 TDR 都更早到来 | 内核驱动自己的作业超时只作内部保护，见[故障检测](../../kmd/recovery/fault-detection/README.md) | 开发板实测 |
