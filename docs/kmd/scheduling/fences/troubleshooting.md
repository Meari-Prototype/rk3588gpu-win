# 完成上报与栅栏的排障

本文件写本模块出现过的现象、原因、检查方法和处理。现象一列按原样写日志。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `ddi: node 0 DMA_COMPLETED fence 12 is not after the last reported 15: not reported` | 上报值重复或倒退。可能是退役表里混进了旧项，或 TDR 后作业又完成了一次 | 看前后 `retire: DMA_COMPLETED` 与 `tdr: retire table flushed`；看 `sched counts` 的 `fence submitted/completed` | 驱动侧不重报，避免 VidSch 判 0x119。查清旧项来源后再上板 |
| `ddi: node 0 DMA_COMPLETED fence 12 is not after the last reported 15: not reported` 出现在 `pagefault:` 行之后 | 页错误上报把这个节点的最后上报值抬到了肇事 fence（15）；更早提交的组随后完成，编号更小（12） | 看同轮的 `pagefault:` 行与 `W pagefault: faulted fence … below the last reported …` 行 | 正常路径：那个编号系统已经算完成，不报才对。若同一窗口的系统蓝屏是 `0x119` 子类型 `1`，按[页错误 › 排障](../../recovery/page-faults/troubleshooting.md)查上报值 |
| 0x119 蓝屏或节点被判超时 | 完成上报遗漏，或 fence 不单调 | 日志里最后一次 `DMA_COMPLETED` 的编号；`Reports` 与 `Retired` 的差 | 查同步例程失败日志 `DxgkCbSynchronizeExecution failed`；遗漏上报的 fence 只能靠 TDR 恢复 |
| `retire: fence 12 appended after fence 15 (submission order != fence order)` | 新提交的 `SubmissionFenceId` 不大于表尾项。VidSch 对节点 0 应串行提交，出现这行说明假设不成立，或重提交复用了旧编号 | 看同窗口的 `ddi: submit fence` 与 `Flags.Resubmission`；看是哪个上下文 | 保留日志与复现步骤。连续上报会因此错位，需要按根因修提交顺序或编号来源 |
| `retire: paging fence 12: no memory for a retire entry, reported out of order (3 earlier still in flight)` | 退役表项的非分页池分配失败 | 看同时段的池使用与 `Retired`；`E` 行前后的 fence 编号 | 越序上报是最后的处理方式，可能触发 0x119。查非分页池泄漏；退役表项（`sizeof(RKG_FENCE_TRACK)`，x64 为 64 B）不应长期分不到 |
| `tdr: retire table flushed (4 entries) after reporting fence 20 as completed` | TDR 重启补报最后提交并清表，属预期 | 看前面的 `ResetFromTimeout` / `RestartFromTimeout` 与故障原因 | 正常路径，不用处理。若频繁出现，转 [故障与恢复](../../recovery/README.md) 查复位原因 |
| `retire: fence 12 finished with error 0xc0000120 (job failed / cancelled; ...)` | 作业被取消、杀组或 CS 故障 | 同窗口的 `group ... killed`、`cs fault`、`DMA_PREEMPTED` | fence 仍按完成上报，节点不阻塞。按错误码查真正原因：取消属抢占或拆除，`0xc0000120` 属组终止 |
| monitored fence 不推进，用户态驱动等到超时 | 驱动没报 `DMA_COMPLETED`，dxgkrnl 就不会推进 fence | 提交后有没有对应的 `retire: DMA_COMPLETED`；`ddi: submit fence N` 是否只打了日志没入队 | 先查提交是否被拒（`queueing failed`），再查作业是否一直没完成（`sched: fence ... seqno ...` 之后没有退役） |
