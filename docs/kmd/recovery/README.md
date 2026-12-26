---
id: KMD-RCV
title: 故障与恢复
paths: []
---
# 故障与恢复

GPU 的故障按影响范围分三级处理：任务组、引擎、整卡。检测路径只记录状态，不复位硬件；正常路径的整卡复位由 Windows 的超时检测与恢复（TDR）发起，判定超时的是 dxgkrnl 里的 GPU 调度器 VidSch；`ENGINE` 属性的手动慢复位走同一套步骤。本文写五个小模块之间的交接与共用的数据，各模块内部的细节见各自的文档。

## 处理分级

| 级别 | 什么时候 | 驱动做什么 | 之后 | 代码 |
|---|---|---|---|---|
| 任务组 | 队列超过作业超时没有进展 | 杀掉该组，正在执行与待发的作业带错完成 | fence 继续退役，设备继续用 | `RkgSchedCheckTimeoutsLocked`（`driver/submit.c`）、`RkgGroupKillLocked`（`driver/group.c`） |
| 任务组 | 用户地址空间页错误 | 关该 AS、杀该 VM 在槽的组、上报 `DMA_PAGE_FAULTED` 或 `HWQUEUE_PAGE_FAULTED` | 出错的 AS 关闭，该 VM 的其余组继续；AS 下次激活时清故障位并重新启用 | `RkgSchedHandleMmuFaults`（`driver/group.c`，读现场、关 AS 在 `driver/vm.c` 的 `RkgVmFaultsTake`）、`RkgSchedReportFaults`（`driver/submit.c`） |
| 引擎 | 固件无应答、命令超时、命令流不可恢复、AS0 页错误 | 只置 `Faulted`，停止推环与上报完成 | 等 TDR | `RkgResetRequest`（`driver/reset.c`） |
| 引擎 | 单个节点超时，开关 `EngineReset` 非 0 | 只终止有未完成包的任务组，固件不重载 | 没出错的进程与组继续用 | `RkgDxgkResetEngine`（`driver/ddi_tdr.c`）、`RkgEngineResetRun`（`driver/engreset.c`） |
| 整卡 | VidSch 判超时，或引擎判死后升级 | 两个 DDI 做复位 ①～⑧ | 全部上下文失效，设备句柄作废 | `RkgDxgkResetFromTimeout`、`RkgDxgkRestartFromTimeout`（`driver/ddi_tdr.c`） |

- 组级与引擎级的分界是能否指出具体责任方：作业超时和用户页错误只影响有关的组；判死表示固件或命令流整体不可信，此后所有组一起等复位（`RkgResetRequest`、`RkgSchedCheckTimeoutsLocked`）。
- 单引擎复位在开关 `EngineReset` 非 0 时生效：只终止有未完成包的任务组，其余组与设备继续用；开关写 0 时回 `STATUS_UNSUCCESSFUL`，系统升级成整卡复位，见[单引擎复位](engine-reset/README.md)。
- 系统给的时限决定谁先发现：VidSch 的 `TdrDelay` 是 2 s，短于驱动的作业超时 5 s（`RKG_JOB_TIMEOUT_MS`）。见 [TDR 与引擎复位 › 阶段](../../external/dxgkrnl/tdr.md#阶段)。

## 从发现故障到恢复

下表按顺序列出一次故障从被发现到设备恢复可用的全过程。“在哪”一列是执行体，“细节”一列指向各部分所在的文档。

| 顺序 | 发生什么 | 在哪 | 细节 |
|---|---|---|---|
| 1 | 看门狗定时器到期，DPC 只置唤醒位。 | 定时器 DPC | [故障检测](fault-detection/design.md) |
| 2 | 调度线程 ping 固件；100 ms 内没有 ack 就调 `RkgResetRequest`（原因 1）。 | 调度线程 | [故障检测](fault-detection/design.md) |
| 3 | 同一轮里处理 CSG 与 CS 事件、扫描完成、检查队列进展。 | 调度线程 | [故障检测](fault-detection/design.md) |
| 4 | CSG ack、清缓存、AS 命令在各自的等待点直接排原因 2～4；`CS_FATAL` 的 `0x41` 排原因 5。 | 调用点 | [故障检测 › 检测点](fault-detection/design.md#1.%20检测点) |
| 5 | 队列无进展时先只杀组；`TERMINATE` 的 ack 超时才升级成原因 2。 | 调度线程 | [故障检测 › 队列与作业超时](fault-detection/design.md#3.%20队列与作业超时) |
| 6 | 原因 1～6 只写 `FaultReason` 再置 `Faulted`，不排复位、不访问寄存器。 | 任意 IRQL | [故障检测 › 判死](fault-detection/design.md#4.%20判死) |
| 7 | 判死后调度线程只做释放，跳过页错误、事件、完成扫描、超时检查与推入。 | 调度线程 | [故障检测 › 判死](fault-detection/design.md#4.%20判死) |
| 8 | `QueryEngineStatus` 回无响应；VidSch 可能先发一次抢占。 | DDI 入口 | [TDR 复位与重启 › 接口](tdr/reference.md)、[抢占](../scheduling/preemption/README.md) |
| 9 | TDR 的诊断阶段取诊断信息，再调 `ResetEngine`；驱动返回失败后系统再取一次诊断信息。 | 系统调 DDI | [复位诊断信息](reset-diagnostics/README.md)、[单引擎复位](engine-reset/README.md) |
| 10 | `ResetFromTimeout` 做 ①～⑦：停看门狗、独占 `HwGate`、置 `RESETTING`、在槽组尽力 `TERMINATE`、判主因与连带、停 MCU 与软复位、收回 AS、重载固件、清空槽，返回前放 `HwGate`。 | TDR 线程 | [TDR 复位与重启 › 停止阶段](tdr/design.md) |
| 11 | 系统清分页包、解映射，期间驱动不访问 GPU。 | 系统 | [TDR 复位与重启 › 调用约束](tdr/platform.md) |
| 12 | `RestartFromTimeout` 做 ⑧：恢复屏蔽、置 READY 或 LOST、重布看门狗、清 `Faulted`，再补报 fence。 | TDR 线程 | [TDR 复位与重启 › 重启阶段](tdr/design.md) |
| 13 | 同一入口末尾补报 `DMA_COMPLETED` 到 `LastSubmittedFenceId`，清退役表，作废保留的分页包与等待中的抢占（`RkgRetireTdrRestart`）。 | TDR 线程 | [TDR 复位与重启 › 重启阶段](tdr/design.md) |
| 14 | 原在槽与不在槽的组都是 DEAD；旧设备句柄失效，用户态重开设备。 | 驱动与用户态 | [TDR 复位与重启 › 上下文与 fence](tdr/design.md) |

页错误另有一条分支：它不改 `Faulted`，因此设备继续可用；它只影响出错的 AS 和该 VM 在槽的组。处理顺序、锁与 IRQL 规则见[页错误处理 › 处理顺序](page-faults/design.md#1.%20处理顺序)。AS0 的故障没有可归属的进程，转成原因 6，回到判死路径（`driver/vm.c` 的 `RkgVmFaultsTake`）。

## 共用的数据

| 数据 | 谁写 | 谁读 | 作用 |
|---|---|---|---|
| `Eng->Faulted` | `RkgResetRequest` 置 1 | 调度线程、`QueryEngineStatus`、TDR 两 DDI | 引擎判死，停止进展 |
| `Eng->FaultReason` | `RkgResetRequest` 先写 | `ResetFromTimeout` 取作 ②③ 的原因 | 置 `Faulted` 时的原因 |
| `Eng->ResetPending`、`ResetReason` | `RkgResetRequest`，仅手动复位与内部慢复位 | 调度线程的 `RkgResetRun` | 排一次手动慢复位 |
| `Eng->Tdr`（`Active`、`Stage`、`Failed`、`Reason`、`HardReset`、`T0`、`SavedState`、`Vm`） | `ResetFromTimeout` | `RestartFromTimeout`、`RkgTdrAbandon`、调度线程读 `Active` | 两个 DDI 之间移动状态 |
| `Eng->State` | 复位与引擎启停 | DDI 入口、调度线程、`ENGINE` 属性的 IOCTL | `RESETTING` 是复位期间的并发门 |
| `Eng->LastResetReason` | 慢复位、TDR ⑧、`RkgTdrAbandon`、单引擎复位 | `CollectDbgInfo` 的 `BucketingKey` | 最近一次复位的原因 |
| `Dev->LastSubmittedFenceId`、`LastCompletedFenceId` | 提交与退役 | TDR 补报 | 补报的目标与当前值 |
| `Eng->RetireList` | 提交路径、调度线程 | TDR 补报、单引擎复位清表 | 未完成 fence 的退役表 |
| 组的 `State`、`Timedout`、`Innocent`、`FatalQueues` | 杀组与复位 ②③ | 调度线程、`GROUP_GET_STATE` | 组终态与主因、连带判定 |
| `GPU_DEVICE.DbgInfoStage`、`Eng->DbgInfoBusy` | StartDevice 分配 | `CollectDbgInfo` | 自旋锁下写非分页内存的中转区 |
| `RKG_FAULT_INFO` | `RkgVmFaultsTake`（`RkgSchedHandleMmuFaults` 调，肇事 fence 由 `RkgHwqFaultPlanFor` 回填） | `RkgSchedReportFaults` | 页错误现场与肇事 fence |

## 共用的规则

- 只有复位路径能写复位寄存器：它持 `HwGate` 独占。检测路径只拿共享，判死后不再访问寄存器（`RkgResetRun`、`RkgWatchdogRun`、`RkgSchedCheckTimeoutsLocked`）。
- 判死是一次性的：`Faulted` 的 0→1 只成功一次。清除只有四个出口：TDR ⑧、`RkgTdrAbandon`、引擎停止、手动慢复位（`RestartFromTimeout`、`RkgTdrAbandon`、`RkgResetRun`）。
- 复位 ①～⑧ 有两条调用路径：TDR 的两个 DDI，以及调度线程的手动慢复位。两者共用硬件助手，不共用控制流。
- 补报与硬件是否真复位无关：`RestartFromTimeout` 一律把 last completed 推到 last submitted（`RkgRetireTdrRestart`）。
- 两个 TDR DDI 不拿 `CtlLock`，靠 `Tdr.Active` 与 `SavedState` 传递状态；拆除入口先收回未完成的状态（`RkgTdrAbandon`）。
- 复位失败不返回失败：返回失败即蓝屏，失败只在驱动内记成 LOST（`RestartFromTimeout`、`RkgResetRun`）。
- 检测与判死只做原子操作与日志。落盘由复位路径与日志的持久化点做（`RkgResetRequest`、`RkgWatchdogRun`）。
- `ResetFromTimeout` 执行期间调度线程在取 `HwGate` 处等它返回；两段之间（系统清理期）不绑槽、不推作业，无组队列的提交与退役表照常推进（`RkgSchedThreadMain`）。
- 复位期间 ISR 与 DPC 仍会来；它们只做中断记账，交接的故障位作废（`RkgEngineOnIrq`）。

## 与其他中模块的交接

| 对方 | 交接内容 |
|---|---|
| [调度与提交](../scheduling/README.md) | 组的终止与终态、`InFlight` 表；fence 退役表与 `DMA_COMPLETED` 补报 |
| [硬件访问](../hw-access/README.md) | MMU 中断的故障位；软复位、硬复位与清缓存的寄存器序列 |
| [固件与 MCU](../firmware/README.md) | ping；MCU 停、固件重载与 CSG/CS 接口重映射 |
| [显存管理](../memory/README.md) | 用户 AS 的账面释放、故障 AS 的占槽与重新启用 |
| [设备生命周期](../lifecycle/README.md) | StopDevice、RemoveDevice、D3 拆除前收回未完成的 TDR |
| [诊断与日志](../diagnostics/README.md) | 日志环与落盘、DDI 计数、故障注入与手动复位入口 |

## 术语

| 术语 | 指代 | 详见 |
|---|---|---|
| 判死 | 置 `Faulted`，停止推环与上报完成，等 TDR | [故障检测](fault-detection/README.md) |
| 主因 / 连带 | 复位前已置 `Timedout` 或 `Fatal` 的组 / 其余受害组 | [TDR 复位与重启](tdr/README.md) |
| 补报 | 复位末尾把 last completed 推进到 last submitted | [完成上报与栅栏](../scheduling/fences/README.md) |
| 复位 ①～⑧ | 停看门狗到重布看门狗的八个步骤 | [TDR 复位与重启](tdr/design.md) |

## 下级模块

<!-- docs-tree:begin -->
- [故障检测](fault-detection/README.md)（`KMD-RCV-DET`）：检测固件无应答、命令超时和队列无进展。
- [页错误处理](page-faults/README.md)（`KMD-RCV-PF`）：终止出错进程的任务组，向 Windows 报告页错误。
- [TDR 复位与重启](tdr/README.md)（`KMD-RCV-TDR`）：整卡复位和重启，区分出错的上下文和无关的上下文。
- [单引擎复位](engine-reset/README.md)（`KMD-RCV-ENG`）：只复位出错的引擎，不复位整个适配器。
- [复位诊断信息](reset-diagnostics/README.md)（`KMD-RCV-DIAG`）：复位前经 CollectDbgInfo 提供日志。
<!-- docs-tree:end -->
