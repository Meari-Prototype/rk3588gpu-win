# 优先级带与固件优先级重排的排障

本文件写本模块出现过的现象、原因、检查方法与处理。现象一列按日志原文写。

## 先看哪几行

调度线程每次重排写一行 `I`，格式是 `sched: fw prio reorder: <槽号>:<目标值> …`，按槽号升序，槽上没有组时不写。没有槽要写时这一行不出现。重排对某个槽的请求在 100 ms 内没有得到确认时，紧接一行 `E`，随后排整卡复位。

有 CSG `SUSPEND` 在等 ack 的槽不参与这次重排，这一行末尾写成 `(CSG <槽号> not written: its suspend request is still waiting for the ack; the priority follows when the group leaves the slot)`。

这一行只在至少一个槽的目标值与当前值不同时出现。全部在槽组的目标值都等于当前值、只有被跳过的槽不同时，`Plan.WriteMask` 为 0，`driver/group.c` 提前返回，整行不打印（跳过本身仍然生效）。

## 现象、原因与处理

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `sched: fw prio reorder: 0:13 1:15 2:14 3:12 5:11` 紧接 `sched: fw prio reorder ack timeout (sent 20 unacked 20), kept in slots until reset`，随后 `reset: CSG ack timeout: engine faulted, completions stopped, waiting for the VidSch TDR` | 重排给一个正在做 CSG `SUSPEND` 状态转换的槽写了 `ENDPOINT_CONFIG`（`sent`／`unacked` 两个掩码只有这一个槽的位）。固件在状态转换完成前不确认端点配置，等满 100 ms 后按 ack 超时收 | `unacked` 掩码里的槽号；同一轮前面的 `hwq: suspend context … CSG <槽号> suspend sent (…)`；`hwq: suspend context … CSG <槽号> suspended …` 里报的耗时（微秒级说明挂起本身很快确认，100 ms 花在重排的 ack 等待上） | 当前版本不给这种槽写端点配置，重排在一个槽确认挂起后解绑时再做。见到这一行时按上面的方式核对是不是旧版本 |
| `sched: fw prio reorder: 0:13 1:15 2:14 3:12 5:10 (CSG 5 not written: its suspend request is still waiting for the ack; the priority follows when the group leaves the slot)` | 正常：槽 5 的挂起请求在等 ack，这次重排跳过它，其余槽仍然写。槽 3 的当前值是 11、目标 12，所以这一行出现；槽 5 的组在这个 ack 收尾时解绑，解绑后的重排不必再写 | 前一行的 `suspend sent` 与随后的 `suspended … acked 1`；槽 3 的当前值（11）与这一行报的目标值（12） | 不用处理。若这个槽一直没有 `suspended` 行，按[上下文挂起恢复的排障](../suspend-reset/troubleshooting.md)查挂起为什么不确认 |
| `hwq: suspend context <p> (group <u>): CSG 4 suspended (fence 1, rt <p>, acked 1, 85 us after the request)` 与它前面的 `suspend sent` 行在日志时间里相隔约 100 ms | 两行的时间戳不是同一件事的起点与终点。挂起在 85 µs 内已确认；这一行在解绑之后才写，而解绑与重排在同一个函数调用里，重排对别的槽等 ack 花掉约 100 ms | 这一行报的微秒数就是请求到确认的时长；时间戳的间隔是同一轮里后面那次 ack 等待 | 不用处理。要核对挂起本身的时长时，看这一行里的数字，不看两行时间戳之差 |
| 在槽有高档组，日志里没有 `sched: fw prio reorder` 行 | 同上：每槽的目标值与当前值都相同，没有槽要写，因此不写这一行、也不敲 CSG 门铃。没有高档组时的常态就是这样 | 引擎的 `FwPrioReorder` 取值（`Parameters\FwPrioReorder`，缺省 1）；在槽组的档位（`hwq: set context scheduling … -> tier 2 (high)`） | 不用处理。逐槽取值与没有硬件调度时相同 |
| 一次重排里多个槽 `unacked`，且都没有 `suspend sent` 行 | 固件整体不再处理 CSG 请求（MCU 已停或已挂死） | 前面的 `mcu:`、`fw:`、`glb:` 行；`RkgSchedHwOk` 为假之前是否已判死 | 由整卡复位收尾。按[故障与恢复](../../recovery/README.md)查固件为什么停止处理请求 |

## 判断顺序

1. 看 `unacked` 掩码里有几个槽（掩码为十六进制，`0x20` 才是槽 5）。只有一个槽，且这个槽有 `suspend sent` 行：挂起与重排抢同一个 `req`。
2. 看这一行报的微秒数。个位数到百微秒：挂起本身正常，超时来自重排的 ack 等待。
3. 看同一个槽前后有没有 `suspended … acked 1`。有：挂起确认了，只是报完成的行被重排的等待推迟。
4. 两行时间戳相差约 100 ms 而报的微秒数是微秒级：同一次调度线程的循环里有一次 100 ms 的 ack 等待，位置在挂起收尾与报完成之间。
