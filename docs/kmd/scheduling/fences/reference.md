# 完成上报与栅栏的接口

本文件写完成上报的日志行和计数器。完成上报没有 DDI，走 `DxgkCbNotifyInterrupt` 回调 `[SDK: d3dkmddi.h:687-743、:1003-1015]`。

## 完成上报的日志行

| 日志 | 级别 | 含义 |
|---|---|---|
| `retire: DMA_COMPLETED fence %u (%lu entr%s popped, last %u, %lu left, report #%ld)` | `I`（前 32 次且非分页）或 `D` | 从表头弹出了连续完成的项并上报 `fence`。这一批没有故障项时 `fence` 等于 `last`（最大的一项）；有故障项时故障之前的那一段先报，`fence` 小于 `last` |
| `retire: fence %u finished with error 0x%08x (...)` | `W` | 该项有作业带错完成，fence 仍按完成上报 |
| `retire: fence %u appended after fence %u (submission order != fence order)` | `W` | 新项不在表尾项之后，表序与 fence 序不一致 |
| `retire: %s fence %u executed while %lu earlier submission(s) are still in flight (...)` | 前 8 次 `W`，之后 `D` | 分页包或空包已同步完成，但前面还有未完成的普通提交，完成上报要等 |
| `retire: %s fence %u: no memory for a retire entry, reported out of order (...)` | `E` | 分不到表项，只能越序上报 |
| `ddi: node %u DMA_COMPLETED fence %u is not after the last reported %ld: not reported` | `W` | 重复或倒退的 fence，被单调性检查拒绝。页错误上报把最后上报值抬上去之后，一个更早提交的组完成时也命中这一行 |
| `ddi: notify interrupt type %d before StartDevice: dropped` | `E` | 回调表未就绪，事件丢弃 |
| `ddi: DxgkCbSynchronizeExecution failed: interrupt type %d not reported` | `E` | 同步例程没执行，事件丢弃 |
| `tdr: retire table flushed (%lu entries) after reporting fence %ld as completed` | `W` | TDR 重启补报最后提交后清表 |
| `preempt: DMA_PREEMPTED preemption fence %u, last completed %u` | `I` | 退役表清空后报抢占完成 |

## 计数器

| 字段 | 含义 |
|---|---|
| `Dev->LastSubmittedFenceId` | 最后提交的 fence，只前进 |
| `Dev->LastCompletedFenceId` | 最后成功上报给系统的 fence：`DMA_COMPLETED` 与页错误上报（`DMA_PAGE_FAULTED`）共用；上报失败时不更新 |
| `Eng->RetireCount` | 退役表当前项数 |
| `Eng->WStat.Retired` | 已弹出的表项总数 |
| `Eng->WStat.Reports` | `DMA_COMPLETED` 上报次数 |
| `Eng->WStat.PreemptReported` | `DMA_PREEMPTED` 上报次数 |
| `Eng->WStat.TdrFlushed` | TDR 清掉的表项与保留的分页项总数 |
| `Eng->WStat.PagingWhileInflight` | 分页包在还有普通提交未完成时完成的次数 |
| `Eng->WStat.MidResubmits`、`MidSkips`、`MidDrops` | 中途抢占：认领、跳过执行、放弃的包数 |
