---
id: KMD-SCH
title: 调度与提交
paths: []
---
# 调度与提交

本模块把 dxgkrnl 的节点 0 提交变成 CSF 组里的作业，再把作业完成变成 fence 上报。五个下级模块各管一段。本文只写它们之间的配合：一次提交的全程、共用的数据结构和规则。模块内部的细节见各自文档。

## 一次提交的全过程

普通上下文的提交经过入口分流、登记、入队、上槽、推入、完成扫描和上报。下表按发生次序列出。

| 序 | 谁在运行 | 做什么 |
|---|---|---|
| 1 | dxgkrnl | 在节点 0 调 `SubmitCommandVirtual`，带 `SubmissionFenceId` 和 D3D 用户态驱动的私有数据。PASSIVE `[SDK: d3dkmddi.h:5236-5245]` |
| 2 | 提交线程 | 按 `Flags.Paging` 与上下文的 `System`、`Null` 分流；普通上下文进 `RkgSubmitUser`（`driver/ddi_submit.c`） |
| 3 | 提交线程 | 空包直接按序完成；其余校验 `RKG_SUB_PRIV` 后交 `RkgWddmSubmit`（`driver/ddi_submit.c`） |
| 4 | 提交线程 | 建一个退役表项和每个子队列一个作业；重提交先认领暂存的原提交（`driver/submit.c` 的 `RkgWddmSubmit`） |
| 5 | 提交线程 | 进 `SchedLock`：组里还有旧的暂存项时先放弃，新表项随后追加到表尾 |
| 6 | 提交线程 | 组能收就入各队列待发表 `Pending`；不能收则当场作废作业，fence 仍按序上报 |
| 7 | 提交线程 | 组在槽、引擎 `READY`、无待处理抢占且未判死时就地推入；否则交给调度线程 |
| 8 | 提交线程或调度线程 | 推入：非空流才写 128 B 并把 seqno 加一，作业进未完成表 `InFlight`；写环并写队列门铃寄存器，见[命令环与门铃](rings/README.md) |
| 9 | 调度线程 | 有作业但未绑槽的组先绑槽 START（挂起过的走 RESUME），同一轮再推入（`driver/group.c` 的 `RkgSchedBindWaitingLocked`） |
| 10 | 固件 | 取环执行用户态指令流，作业末尾写本队列的完成值 |
| 11 | ISR、DPC | 中断只当提示：ISR 读 `INT_STAT`、清位、排 DPC；DPC 把 JOB/MMU 位交给引擎并唤醒调度线程（`driver/hw.c`、`driver/engine.c` 的 `RkgEngineOnIrq`） |
| 12 | 调度线程 | 每轮先处理 CSG/CS 事件与完成扫描，再查超时、绑槽、推入（`driver/submit.c`） |
| 13 | 调度线程 | 完成扫描读 seqno，逐个退役作业；作业让表项 `Remaining` 减一，归零时叫醒调度线程（`RkgQueueCheckCompletionLocked`、`RkgTrackJobDone`） |
| 14 | 调度线程或提交线程 | 从表头弹出连续完成的项，只报其中最大的 fence；带错完成也报（`RkgRetireAdvance`） |
| 15 | 上报路径 | 查单调性后报 `DMA_COMPLETED`；同步例程送成功后才更新最后完成值（每节点上报器 `RkgReportCompleted`，节点 0 经包装 `RkgReportDmaCompleted`） |
| 16 | 同步例程、DPC、dxgkrnl | 完成上报经同步例程和 DPC 送出，随后 dxgkrnl 推进 monitored fence，见[完成上报的系统规则](../../external/dxgkrnl/scheduling.md#完成上报) |

```
SubmitCommandVirtual
  └─ RkgWddmSubmit：一个退役表项 + N 个作业
       ├─ 组在槽 → RkgQueuePushLocked：写环、写队列门铃寄存器
       └─ 组不在槽 → 调度线程绑槽后推入
            └─ 固件执行、写 seqno → 中断或每轮扫描
                 └─ 作业退役、表项归零 → RkgRetireAdvance
                      └─ DMA_COMPLETED → dxgkrnl 推进 monitored fence
```

第 4 步的表项就是这次提交在驱动里的唯一代表。`Remaining` 等于子队列作业数，全部归零才算这次提交完成。表尾追加按 VidSch 对节点 0 串行提交处理；顺序不符时记 `W`。

dxgkrnl 与 VidSch 看待完成上报的规则见[完成上报的系统规则](../../external/dxgkrnl/scheduling.md#完成上报)。

## 其它提交路径

下面几类提交在提交线程里同步完成，不建作业，也不走槽位和门铃寄存器。它们仍按 fence 顺序占一个完成点。

| 包 | 判定 | 在哪执行 |
|---|---|---|
| 普通上下文的空包 | `ContextSwitch`；或 DMA 与 D3D 用户态驱动的私有数据都为空；或 Present 类标志且二者之一为空 | 提交线程，`PagingLock` 下（`driver/ddi_submit.c` 的 `RkgSubmitUser`） |
| 空（GDI）上下文 | 上下文 `Null` 为真 | 提交线程；私有数据带 Blt / ColorFill 记录时由 CPU 执行 |
| 系统上下文空包 | `System` 为真，且 `ContextSwitch` 或 DMA 大小为 0 | 提交线程 |
| 分页包 | `Flags.Paging` 为真 | 提交线程，`PagingLock` 下逐条执行；重提交不重放 |
| 其余 | 系统上下文上的非空包、不认识的上下文 | 不执行 |

前四类调 `RkgRetireCompleteNow` 登记：退役表为空就当场上报，否则压一个已完成项在表尾，等前面的普通提交报完。最后一类返回 `STATUS_NOT_SUPPORTED`，不登记表项。

## 共用的数据结构

| 结构 | 归属 | 在流程里的作用 |
|---|---|---|
| `Eng->Slots[]`、`RKG_CSG_SLOT` | 引擎启动时算槽数并映射接口；槽位调度绑槽与解绑 | 决定门铃号、在槽组与完成扫描的范围（`driver/render.h`、`driver/engine.c`） |
| `Eng->WddmGroups` | 上下文建组时挂链、销毁时摘链 | 调度线程找未绑槽的组；抢占按它遍历（`driver/group.c`） |
| `RKG_GROUP.State`、`Slot` | 上下文建组；槽位调度改状态与槽 | 决定组能否收作业、能否运行、在哪扫描 |
| `RKG_GROUP.Queues`、`Syncobjs` | 建组时分配 | 环与 seqno 的所在；完成扫描按队列读 |
| `RKG_QUEUE.Pending`、`InFlight`、`Seqno`、`Insert`、`Deadline` | 建组时分配；命令环模块写 | 待发、正在执行、完成值、超时起点 |
| `RKG_JOB.Track`、`Seqno`、`RingStart/End`、`Empty` | `RkgWddmSubmit` 建，命令环模块填 | 作业完成时减表项；环区间定位出错作业 |
| `RKG_FENCE_TRACK` | `RkgWddmSubmit` 建，完成上报模块管表 | 一次提交的完成计数与上报值；抢占按它摘 |
| `Dev->LastSubmittedFenceId`、`LastCompletedFenceId` | 完成上报模块写 | 单调性检查、抢占上报、TDR 补报 |
| `Eng->RetireList`、`RetireLock` | 完成上报模块管 | 按提交顺序排队，表头连续才报 |
| `Eng->PreemptReq`、`PreemptWaiting`、`PreemptSuspWaits`、`HeldPaging` | 抢占 DDI 置请求，调度线程处理 | 决定提交能否就地推入、哪些项被保留、何时报 `DMA_PREEMPTED` |
| `RKG_GROUP.HeldList`、`HeldCount`、`MidHeld` | 抢占写，提交读 | 保留项等认领；绑槽跳过这样的组 |

提交路径、命令环与完成上报之间的交接只经过两个值：队列 seqno 和表项 `Remaining`。

- 完成只由 seqno 表示。命令环模块写 seqno，完成上报模块读 seqno，中间没有回调。
- 一次提交只有一个表项。作业只持有表项指针，完成时原子减 `Remaining`；归零就产生 fence。

## 共用的规则

- 锁序固定为 `HwGate`（L2）→ `SchedLock`（L5）→ `RetireLock`（叶子）。提交、调度线程与抢占都按这个顺序。全序只写在 `driver/wddmif.h` 第 10 节。
- 名字以 `Locked` 结尾、原型在头里的函数，入口各有一行持锁断言：`RkgLockAssertHeld`（`driver/rk3588gpu.h`，例外写在原型上的用 `RkgLockAssertHeldUnless`）核调用方持 `SchedLock` 等锁；原型写明要持 `HwGate` 的另加 `RkgHwGateAssertHeld` 或 `RkgHwGateAssertExclusive`（`driver/render.h`）。正式包不生成代码；DBG 构建用 `NT_ASSERT` 核（`KMUTEX` 看属主线程，`HwGate` 看 `ExIsResourceAcquired*Lite`）；主机 kshim 下查当前线程的持锁栈，没持报 `lock not held`、要独占却只共享持有报 `lock held shared`，都以 70 退出（`test/kshim/kshim_sync.c` 的 `kshim_lock_assert_held`）。
- 持 `RetireLock` 时不拿别的锁。三种中断上报都在锁内做，因此报出的 fence 单调。
- 提交 DDI 与调度线程都在 PASSIVE。ISR 在 DIRQL 只读 `INT_STAT`、清位、排 DPC；DPC 在 DISPATCH 对提交链只置位并唤醒。
- 等 CSG ack 时持 `SchedLock`，上限 100 ms；这段时间提交线程也被挡住。
- 完成判定只看内存。中断丢了也能靠每轮扫描补上。
- 上报只有一个出口 `RkgNotifyInterrupt`。哪些值能报、怎样保证单调，见[完成上报的系统规则](../../external/dxgkrnl/scheduling.md#完成上报)。
- fence 必须前进。组不能收作业、组终止、超时、页错误都让作业带错完成，fence 仍然按序上报。
- 驱动自己的槽位调度必须保持 VidSch 的提交顺序。软件调度路径收不到上下文优先级，VidSch 只用提交顺序与抢占表达它；绑槽与固件优先级按最老的未完成 `SubmissionFenceId` 排，不按组链序或槽号。
- 空流与空包都占完成点。空流不写环，以当前 seqno 作标记放进未完成表；空包在退役表里占一个已完成项。
- 重提交不建新作业。认领按组内原序和内容散列，只换 fence id，已执行的作业不再执行。
- 槽位改动会改 fence 的完成时刻。空闲换出不压退役表；轮转冻结正在执行的作业，fence 停在原地直到 RESUME。

## 抢占与故障对这条链的影响

| 情形 | 提交停在哪一段 | 对 fence 的影响 |
|---|---|---|
| 预留区未就绪，组绑不上槽 | `Pending` | 不报完成；绑槽、执行完后才报（`RkgSchedBindWaitingLocked`） |
| 组已死（TDR 后或已终止） | 入口 | 作业当场作废，fence 仍按序报 |
| 抢占，作业已上环 | `InFlight` | 表项进 `HeldList`；组在槽上时发 SUSPEND，确认离槽后才报 `DMA_PREEMPTED`，seqno 冻在挂起缓冲；认领后 RESUME，执行完按新 fence 报 |
| 抢占，作业未上环 | `Pending` | 表项进 `HeldList`，认领后才推入 |
| 作业超时 | `InFlight` | 杀组，作业带错完成，fence 照报 |
| 页错误 | `InFlight` | 杀该 VM 的组，先报 `DMA_PAGE_FAULTED` 再报 fence |
| 引擎判死 | 全链 | 不推、不扫描、不上报，等 VidSch 的 TDR |
| TDR 复位与重启 | 全链 | 复位阶段把在槽与不在槽的组置 `DEAD`；重启末尾补报到最后提交值并清退役表 |

这些路径不改变上报顺序：先报完成，再报抢占；页错误先报 `DMA_PAGE_FAULTED`，再退役被杀组的 fence。抢占的保留与认领见[抢占的设计](preemption/design.md#4.%20重提交与认领)，TDR 的补报与清表见[故障与恢复](../recovery/README.md)。

## 唤醒与节拍

| 唤醒源 | 谁设置 | 醒来后做什么 |
|---|---|---|
| 新提交入队 | `RkgWddmSubmit` 末尾 | 补推、绑槽 |
| JOB 或 MMU 中断 | DPC 里的 `RkgEngineOnIrq` | 处理 CSG/CS 事件、页错误、完成扫描 |
| 作业退役、fence 信号 | `RkgTrackJobDone` 归零 | 推进退役表、上报 |
| `PreemptCommand` | DDI 原子置位 | 处理抢占 |
| 作业截止、`StallKickMs`、绑槽 10 ms 轮询 | 调度线程自己算 | 超时检查、绑槽重试 |

调度线程等 `SchedWake` 与 `StopEvent`，超时取最近的截止时刻，最短 1 ms。中断没接上时，靠这个超时轮询仍能推进。

## 与硬件队列的关系

- 本模块按软件调度工作：VidSch 决定提交顺序，驱动最多用 8 个 CSG 槽轮流放组，实际槽数取固件能力与 8 的较小值（`driver/engine.c` 的 `RkgEngineStart`）。
- 本模块不支持硬件队列、硬件调度与原生栅栏。`CreateContext` 遇到 `Flags.HwQueueSupported` 时，只有硬件调度开关打开且系统允许才接受；否则返回 `STATUS_NOT_SUPPORTED`（`driver/ddi_ctx.c` 的 `RkgDxgkCreateContext`）。
- 硬件队列路径见[硬件调度](../hw-scheduling/README.md)。

## 术语

| 术语 | 指代 |
|---|---|
| 提交 | 一次 `SubmitCommandVirtual`，对应一个 `SubmissionFenceId` 和一个退役表项 |
| 退役表 | 节点 0 按提交顺序排列的待上报项，即 `Eng->RetireList` |
| 推入 | 把作业的指令写进命令环并写队列门铃寄存器 |
| 完成点 | 完成扫描可以跨过的位置：环里的 seqno，或退役表里的已完成项 |
| 认领 | 重提交到来时把保留的项换上新 fence 放回表 |
| 冻结 | 换出时组仍有正在执行的作业，作业留在固件挂起缓冲里 |

## 下级模块

<!-- docs-tree:begin -->
- [上下文与任务组](contexts/README.md)（`KMD-SCH-CTX`）：普通上下文对应一个任务组；系统上下文和 GDI 上下文按顺序直接完成。
- [命令环与门铃](rings/README.md)（`KMD-SCH-RING`）：把作业指令写入队列的命令环，再写门铃寄存器。
- [完成上报与栅栏](fences/README.md)（`KMD-SCH-FENCE`）：扫描作业完成情况，按顺序上报栅栏号。
- [槽位调度与优先级](slot-scheduling/README.md)（`KMD-SCH-SLOT`）：8 个硬件槽位的换入换出、时间片轮转和 dwm 高优先级。
- [抢占](preemption/README.md)（`KMD-SCH-PRMT`）：应答抢占请求，挂起执行中的任务组，重新提交时恢复。
<!-- docs-tree:end -->
