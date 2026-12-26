---
id: KMD-SCH-PRMT
title: 抢占
paths:
  - driver/ddi.c
  - driver/ddi_submit.c
  - driver/ddi_misc.c
  - driver/submit.c
  - driver/group.c
  - driver/preemptplan.h
  - driver/qai.c
  - driver/render.h
---
# 抢占

Windows 发抢占请求时，驱动让出节点：切下没完成的提交，挂起仍在执行它们的组，组离槽后才应答。VidSch 重提交被抢占的包时，驱动让它们接着执行。

## 职责

- 应答 `DxgkDdiPreemptCommand`。DDI 只记请求号、置请求位、唤醒调度线程（`RkgDxgkPreemptCommand`）。
- 调度线程取走请求（`RkgSchedPreemptTake`）：切点之前的完成先报，切点之后的提交保留在所属组上；对仍在槽上执行被切下提交的组发 CSG `SUSPEND`。
- 这些组都离槽之后报 `DMA_PREEMPTED`。挂起 900 ms 仍未确认时改为终止该组，节点暂停完成与抢占上报，等待系统复位。
- `DMA_PREEMPTED` 带 `PreemptionFenceId` 和 `LastCompletedFenceId`。
- 认领 VidSch 带 `Resubmission` 的重提交：核对内容散列，不建新作业、不重写环。
- 分页包单独保留在引擎上，重提交时不再执行。
- 记录抢占计数和日志。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 组的 START、SUSPEND、RESUME、TERMINATE 序列，CSG 门铃寄存器与 ack 等待 | [槽位调度与优先级](../slot-scheduling/README.md) |
| 组的挂槽、换出、时间片轮转、AS 轮转 | [槽位调度与优先级](../slot-scheduling/README.md) |
| 命令环写入、作业指令、队列门铃寄存器 | [命令环与门铃](../rings/README.md) |
| 退役表结构、连续完成上报、fence 单调性 | [完成上报与栅栏](../fences/README.md) |
| 挂起缓冲等内核 BO 的分配与释放 | [内核缓冲与 tiler 堆](../../memory/kernel-buffers/README.md) |
| 页错误的解码、杀组与 `DMA_PAGE_FAULTED` 上报 | [页错误处理](../../recovery/page-faults/README.md) |
| 整卡复位、重启与 TDR 时序 | [TDR 复位与重启](../../recovery/tdr/README.md) |
| `DxgkDdiCancelCommand` | 本驱动不支持：恒返回 `STATUS_NOT_SUPPORTED`（`RkgDxgkCancelCommand`） |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi.c`、`driver/ddi_submit.c`、`driver/ddi_misc.c` | `RkgDxgkPreemptCommand`（`ddi_submit.c`）；`RkgDxgkCancelCommand` 桩（`ddi_misc.c`）；DDI 包装与挂表（`ddi.c`）。 |
| `driver/submit.c` | `RkgSchedPreemptRequest`、`RkgSchedPreemptTake`、保留项认领、分页包认领、抢占计数。 |
| `driver/group.c` | 挂起请求记录（`RkgCsgSuspendRequestLocked`、`RkgSchedSuspendPollLocked`）、`RkgGroupHeldBlocked`、RESUME 时的恢复、终止时丢弃保留项。 |
| `driver/preemptplan.h` | 抢占的应答时机的纯判定。 |
| `driver/qai.c` | `SchedulingCaps` 与 `PreemptionCaps`（抢占粒度）。 |
| `driver/render.h` | 退役表项、组与引擎的抢占字段、`RKG_WSTAT` 计数。 |

## 依赖

- 依赖：调度线程与退役表（`driver/submit.c`）；CSG 挂起序列与组状态（`driver/group.c`）；`HwGate` 与 `SchedLock` 的锁序（`driver/wddmif.h`）；CSF 固件的 CSG 状态机。
- 被依赖：`RkgWddmSubmit` 在带 `Resubmission` 时先调认领。
- 被依赖：调度线程主循环在推入之前处理抢占请求。
- 被依赖：绑槽判断跳过被保留的组。
- 被依赖：复位前把带保留工作的不在槽组计入 groups lost。
- 被依赖：TDR Restart 清退役表、撤掉等待中的抢占、清空保留的分页包。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 两条路径的流程、保留与认领、恢复与收尾、锁与并发、设计选择。 |
| [reference.md](reference.md) | DDI、能力位、注册表开关、日志行、计数器。 |
| [platform.md](platform.md) | 本模块的用法与开发板实测值；CSG 挂起与恢复的硬件行为见外部文档；抢占粒度、VidSch 的规则。 |
| [testing.md](testing.md) | 测试工具、判据、验证记录、未覆盖项。 |
| [troubleshooting.md](troubleshooting.md) | 挂起超时、挂起期间遇到 CS 致命错误、重提交重复执行等现象的查法。 |

## 术语

| 术语 | 指代 |
|---|---|
| 抢占请求 | `DxgkDdiPreemptCommand` 的一次调用，带 `PreemptionFenceId` |
| 中途抢占 | 切下未完成的提交保留在组上、挂起仍在执行它们的组的处理方式 |
| 保留 | 把退役表项从表里摘出，挂到组的 `HeldList` 或引擎的 `HeldPaging`，等重提交认领 |
| 认领 | 重提交到来时，把保留项换上新 fence id 放回退役表，不新建作业 |
| 切点 | 中途抢占时退役表里最后一个已报完成的项之后的位置 |
| 挂起缓冲 | 固件保存 CS 现场的 GPU 内存，组的两个 BO 由 `SuspendBuf`、`ProtmSuspendBuf` 指向 |
| VidSch | Windows 的 GPU 调度器，运行在 dxgkrnl 中 |
