---
id: KMD-SCH-FENCE
title: 完成上报与栅栏
paths:
  - driver/submit.c
  - driver/ddi_submit.c
  - driver/report.c
  - driver/jobseq.c
  - driver/render.h
  - driver/wddmif.h
---
# 完成上报与栅栏

模块管节点 0 的完成链：一次 `SubmitCommandVirtual` 在退役表里占一项，作业全部完成后按提交顺序上报 `DMA_COMPLETED`。驱动内没有作业 fence 与 syncobj：作业之间的依赖由 VidSch 在提交之前解决，monitored fence 由 dxgkrnl 推进。

## 职责

- 扫描未完成作业的完成情况。读组里每队列的 64 位 seqno，`seqno ≥ 作业 seqno` 的作业按顺序退役（`RkgQueueCheckCompletionLocked`）。
- 维护节点 0 的 fence 退役表。一次提交一项，项内每个子队列一个作业；全部完成才算该项完成（`RkgTrackAlloc`、`RkgRetireAdvanceLocked`）。
- 只上报从表头起连续完成的最大 `SubmissionFenceId`。先完成的后项压着不报。
- 拒绝重复和倒退的 fence 值，保证上报单调。三种节点完成通知都经 `driver/report.c` 的每节点上报器送出（`RkgReportCompleted`、`RkgReportPreempted`、`RkgReportPageFaulted`；节点 0 的 `RkgReportDmaCompleted` 是包装）。
- TDR 时清退役表；补报与复位流程见 [TDR](../../recovery/tdr/README.md)（`RkgRetireTdrRestart`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 退役表与完成上报 | `KMD-SCH-FENCE-RET` | 表项的创建、作业完成计数、连续完成段的弹出与 `DMA_COMPLETED` 上报、单调性检查、TDR 清表与补报 | `driver/submit.c` 的 `RkgTrackAlloc`、`RkgTrackJobDone`、`RkgRetireAdvance`、`RkgRetireCompleteNow`、`RkgRetireTdrRestart`、`RkgRetireEngineReset`；`driver/report.c` 的 `RkgReportDmaCompleted`、`RkgNotifyInterrupt` |

## 边界

- 命令环的写入、seqno 分配和门铃寄存器归[命令环与门铃](../rings/README.md)。本模块只读环尾写出的 seqno。
- 组的创建、槽位和状态归[上下文与任务组](../contexts/README.md)与[槽位调度与优先级](../slot-scheduling/README.md)。本模块只按组读完成值、按组终止作业。
- 作业超时、页错误、TDR 和引擎复位归[故障与恢复](../../recovery/README.md)。本模块只按调用者的错误码完成作业、清表并补报。
- 抢占的决策与挂起/恢复归[抢占](../preemption/README.md)。本模块只把被丢弃包里的作业按 `STATUS_CANCELLED` 作废、不报完成，由 VidSch 重提交。
- Windows 的 monitored fence 由 dxgkrnl 推进，驱动不写 fence 值。见 [dxgkrnl 的其它规则](../../../external/dxgkrnl/other.md)和本目录 [platform.md](platform.md)。
- 分页包的 fence 由 VidSch 重放与推进，本模块只按退役表顺序上报。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/submit.c` | 完成扫描、作业退役、退役表（`RkgTrack*`、`RkgRetireAdvance`、`RkgRetireCompleteNow`、`RkgRetireTdrRestart`）、空流的完成判定 |
| `driver/report.c` | 中断上报原语 `RkgNotifyInterrupt`；每节点上报器 `RkgReportCompleted`、`RkgReportPreempted`、`RkgReportPageFaulted` 与包装 `RkgReportDmaCompleted` |
| `driver/jobseq.c` | 环尾的 `SYNC_ADD64`：GPU 写 seqno 的指令 |
| `driver/render.h` | `RKG_FENCE_TRACK`、`RetireLock`、函数原型 |
| `driver/wddmif.h` | 上报契约：调用者持 `RetireLock`、不超前于最后上报值；最后上报值由完成与页错误两种上报共用（`RkgFenceReportCompleted`、`RkgFenceReportFaulted`） |

## 依赖与被依赖

- 依赖 `SchedLock` 保护的队列未完成表：完成扫描由调度线程在 `SchedLock` 下调用。
- 依赖 `HwGate` 共享：提交路径先拿共享门再入队。
- 依赖 `RetireLock` 与 `RkgNotifyInterrupt` 的上报链。
- 依赖引擎的唤醒事件：`RKG_WAKE_FENCE` 只置位并叫醒调度线程（`RkgEngineWake`）。
- 被 `ddi_submit.c` 依赖，用于普通提交、分页包与空包的完成上报。
- 被抢占和 TDR 依赖，用于先报完成再报 `DMA_PREEMPTED`、TDR 后清表补报。

## 本目录的文件

- [design.md](design.md)：退役表与完成上报的流程、锁与 IRQL、设计选择。
- [reference.md](reference.md)：日志行与计数器。
- [platform.md](platform.md)：本模块读完成值的方式；seqno 的写入见外部文档；dxgkrnl 的完成上报与 monitored fence 规则。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：现象、原因、检查方法、处理。
