# 命令环与门铃的排障

现象按日志原文查。环、门铃寄存器与同步对象的状态都在内核日志里。

## 先看哪几行

1. 确认提交到达：找同一 fence 的 `ddi: submit fence %u ...`。
2. 确认入队结果：找 `submit: fence %u on wddm group %u ...`，看是当场推入、留给调度线程，还是没绑槽。这一行限频（首次与每 1024 次一行，行尾 `(queued submit #n)`，见[内核日志](../../diagnostics/kernel-log/reference.md)的“限频的行”），单个 fence 多半找不到它。
3. 确认推入：找 `sched: fence %u -> group %u CSG %ld CS %u: seqno ... (push #N)`。这一行前 32 次每次都写，之后每 1024 次一行：单个 fence 找不到它不说明没推，看采样行的 `#N` 是否前进，以及 `sched counts` 里 `pushed` 与 `submit` 之差。
4. 确认完成：找 `retire: DMA_COMPLETED fence %u ...`；没有就按下表查。

## 推送行怎么读

- `ring [起, 止)` 是相对环起点的单调字节偏移，不是 GPU 地址。
- `sync` 是该队列同步对象的 GPU 地址，等于绑槽行的 `syncobjs` 加队列号乘 16。
- `doorbell` 由槽号加 1 得到，不是队列号。
- `(push #N)` 是设备累计推入数，含空流标记，不按队列分开；限频省掉的行照样计数，两条采样行的 `#N` 之差就是这段时间的推入数。

## 现象与处理

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 提交返回成功，推入不前进 | 组未绑槽，或引擎不就绪、已判死、有待处理抢占 | `sched counts` 里 `submit` 在涨而 `pushed` 不动（两者之差越拉越大），或 `(push #N)` 采样行的 `#N` 停住；再看 `sched: wddm group ... has work but cannot bind yet`，以及（采样到的）`submit: fence ... queued (not bound yet...)` 或 `queued on CSG ... (push left to the scheduler)` | 等调度线程绑槽；持续不绑查根表与预留区（绑槽条件见[槽位调度与优先级](../slot-scheduling/README.md)） |
| `pushed`（或采样行的 `#N`）在前进，但 `retire:` 不前进 | 固件没执行，或 extract 停在某个作业上 | 看 `sched counts` 的 `retired`/`reports` 是否停住；到期后看 `sched: job timeout` 与 `CSG_STATUS_UPDATE` 的结果 | 归[故障检测](../../recovery/fault-detection/README.md)；必要时等 TDR |
| 出现 `sched: job timeout`，`blocked reason` 是 `SYNC_WAIT` 且 `scoreboards` 非 0 | 真超时：固件没有等到 scoreboard | 看 `sched: job timeout ... scoreboards %08x` | 按[故障检测](../../recovery/fault-detection/README.md)查；驱动会杀组 |
| 同一组各队列的 `sync` 地址不是每队列加 16 | 同步对象 BO 大小或队列号算错 | 对照 `sched: wddm group ... bound` 的 `syncobjs` 与各 push 行的 `sync` | 核对 `QueueCount × 16` 的 BO 与 `QueueIndex` |
| 重提交之后作业执行了两次 | 中途抢占的认领失败，按新包重写了一次环 | 找 `preempt: resubmission ... takes over held fence` 与 `ring not rewritten`；找不到就看 `preempt: ... does not match held fence` | 归[抢占](../preemption/README.md)：核对重提交顺序与私有数据 |
| 取指异常、环里像有半条指令 | 写环、写 insert、写门铃寄存器之间的屏障顺序被破坏 | 代码路径只应在写完后统一做屏障、写 insert、写门铃寄存器 | 核对 `GpuBarrier` 与 `GpuRingDoorbell` 的先后；两处都在 `SchedLock` 内 |

> 注意：`output.extract` 由固件写，驱动不能写。用诊断工具读接口页时不要写 output 区。
