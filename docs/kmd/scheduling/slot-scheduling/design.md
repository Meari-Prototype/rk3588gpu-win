# 槽位调度的设计

本文件写槽表、绑槽、档位与固件优先级、换出与轮转，以及锁与并发规则。

## 概述

固件按 CSG 槽位调度。本板 8 个槽位，驱动用静态表 `Eng->Slots[8]` 表示。

- 槽数在引擎启动时算定：`min(min(group_num, 31), 16)`，再限到静态表的 8（`RkgEngineStart`）。
- 每个槽项记录占用它的组、该槽的 CSG input/output 指针、各 CS 的 input/output 指针。
- 槽项只在 `SchedLock` 下读写。CSG/CS 接口页也只在持 `HwGate` 共享和 `SchedLock` 时写。
- 组用 `Slot` 记录自己所在的槽，`-1` 表示离槽。
- 一个槽同一时刻只放一个组。绑槽时槽持一个组引用，解绑时放掉。
- 组的状态有 `CREATED`、`ACTIVE`、`SUSPENDED`、`TERMINATED`、`DEAD`。只有 `ACTIVE` 的组能执行作业。
- `RkgGroupCanAccept` 接受 `CREATED`、`ACTIVE`、`SUSPENDED`。换出期间到达的提交排进待发队列，不当作错误。
- 只有 WDDM 组会被换出。Escape 建的组在提交路径上要求 `ACTIVE`，换出后没人把它绑回去。

## KMD-SCH-SLOT-BIND 绑槽与启动

### 触发条件

调度线程每轮在引擎 `READY` 且硬件可用时调 `RkgSchedBindWaitingLocked`，遍历 `Eng->WddmGroups`。可绑的条件：

- 不在槽、状态为 `CREATED` 或 `SUSPENDED`、未销毁、有作业或冻结中的作业、没有被抢占保留的提交。
- 预留区上级项已全部链接，且根表物理地址非 0。不满足时记一次 `W`，作业留在待发队列，每 10 ms 重试。

取组次序按 rank（档位 × 2 + 排最前）：REALTIME 5、FOCUS 4、MEDIUM 2、LOW 0，从 5 起逐级往下扫；同 rank 按 `WddmGroups` 链序。

每轮最多发起一次换出动作：一个空闲组，或一个 VM 的在槽组整组。`SuspendTried` 在一次绑槽扫描内只置一次。

### 流程

1. 从槽 0 起找第一个空槽。没有空槽返回 `STATUS_DEVICE_BUSY`。
2. 绑槽先激活地址空间。AS 用完时 `RkgVmActive` 返回 `STATUS_DEVICE_BUSY`，驱动计入 `bind_as_full`。
3. 绑槽后每个队列的门铃号按槽号计算（见[命令环与门铃](../rings/README.md)），槽持组引用，`CsgSlotsUsed` 加一。
4. 启动前算固件优先级，再做一次优先级重排。本组所在槽由重排函数带终值，不重复写。
5. 挂起过的组发 `RESUME`，新组发 `START`。两者都做全量编程，再经 CSG 批量请求（`RKG_CSG_UPD_CTX`，[参考: linux/panthor/panthor_sched.c:1932-2007]）登记状态域与 `ENDPOINT_CONFIG`、写一次门铃寄存器、等 ack，上限 100 ms（`RkgCsgStartLocked`）。确认了状态域的槽按 ack 同步组状态；固件回了不认识的状态值时只排复位，组状态不变。
6. 成功时记 `SlotStart`，作为时间片的起点。START 和 RESUME 都重置它。
7. 固件回了 `TERMINATED` 时解绑。没回 ack 时组留在槽里，等复位时统一解绑，避免释放固件仍可能访问的内核 BO。
8. 启动失败的其他情况把组标成已销毁，待发作业带错完成。

全量编程（`RkgCsgSlotProgLocked`）先逐个队列写 CS 槽参数，再写允许的 compute、fragment、other 核掩码、endpoint 需求（核数与固件优先级）、配置（AS 号），然后写挂起缓冲与受保护挂起缓冲、ack 中断掩码，最后翻队列门铃请求。状态请求不在全量编程里写：START 写状态域与 `ENDPOINT_CONFIG`，SUSPEND 只写状态域。

### 未绑槽作业的看护

作业进了不在槽上的组之后，绑槽不依赖下一次提交或中断：

1. 组开始等绑槽时记 `RKG_GROUP.UnboundSince`：提交进不在槽的组时记；没经提交路径就开始等的组（例如轮转冻结的组）从
   绑槽扫描的那一轮起算。组已在槽、没有作业、被系统挂起或被抢占扣着时清 0。
2. 每轮绑槽扫描结束时，`RkgBindWatchPublish` 发布仍在等的组里等得最久的那个（组号与起点），有组在等时布置一次性定时器。
3. 定时器 DPC（`RkgBindWatchDpc`）不拿锁，只读发布值，按纯函数 `RkgBindWatchPlan`（`driver/hwq_calc.c`）判定：
   - 没等满 `RKG_BIND_WATCH_MS`（500 ms）：到满的时刻再布置；
   - 等满：叫醒调度线程（唤醒位 `RKG_WAKE_BINDWATCH`），每 500 ms 再叫醒一次；同一次等待第一次超限时写一行 `W`；
   - 引擎不在可绑槽的状态（不是 `READY`、已判死、整卡复位窗口里）：不写、不叫醒、不再布置。恢复后调度线程第一轮绑槽
     扫描重新发布并布置。
4. 那一行写组、已等时长、空闲槽数、调度线程最近一次醒来距今多久与唤醒位、正在做的步骤（`RKG_ENGINE.SchedPhase`）与
   在这一步停了多久。调度线程本身停住时，这一行写出它停在哪一步。
5. 引擎停止时发布值清 0；驱动卸载时先停用看护（`BindWatchArmed` = 2），再取消定时器、等 DPC 执行完毕后再取消一次。

### 调度线程不做文件 I/O

调度线程每轮结束时把新日志落盘的方式由纯函数 `RkgSchedPersistPlan`（`driver/hwq_calc.c`）判定：

| 判定 | 条件 | 做法 |
|---|---|---|
| `NONE` | 没有新内容，也没有被限速挡下的内容 | 不做 |
| `DEFER` | 没到限速周期且新内容里没有 `W`/`E` 行 | 记下到期时刻，到期再判 |
| `KICK` | 到期或有 `W`/`E` 行，落盘线程正在运行 | `GpuLogPersistAsync` 只置位落盘事件，调度线程不访问文件 |
| `SYNC` | 同上，落盘线程尚未建立（驱动加载后约 10 s 内） | 同步调 `GpuLogPersistIfOpen`（文件没开时不开） |

原因：写穿文件的一次写入加刷盘在开发板上可以阻塞数秒。开发板实测（OpenCL Math 组）：调度线程停了约 3.3 秒，期间刚换出
的组收到一笔提交、没有绑槽；12 秒一次的看门狗 ping 晚了 1.7 秒，抢占请求晚 1.2 秒才处理，系统随后按超时复位引擎、
终止该组。

### 调度线程的停顿计时

一轮从醒来（`KeWaitForMultipleObjects` 返回）算到轮末落盘返回之后，落盘这一步也计在内：开发板上的 3.3 秒停顿就发生在它里面，
停住期间刚换出的组拿不到槽、看门狗 ping 与抢占请求都晚 1 秒以上。超过 `RKG_SCHED_STALL_MS`（500 ms）的一轮由纯函数
`RkgSchedStallPlan`（`driver/hwq_calc.c`）判为慢轮，调度线程写一行 `W`：

- 该轮从醒来到现在多久；
- 醒来比等待到期晚了多少：这是「线程本身没在跑」（中断、别的线程、被换下 CPU），与「哪一步慢」区分开；
- 该轮最久的一步（`RKG_SCHED_PHASE_*` 的英文原文，与未绑槽看护行同一份）与在这一步停了多久；落盘这一步在内；
- 该轮的唤醒原因位（`RKG_WAKE_*`，与 `RKG_ENGINE.SchedWokeWhy` 同值）；
- 到这一行为止超过上限的轮数。

同量级的慢轮按 `RKG_SCHED_STALL_LOG_MS`（10 s）限速，比已经写过的最长一轮更长的一轮（新纪录）不受限速；超过上限的轮数不受
限速、全部计入。步骤用时由 `RkgSchedStep` 在每次换步骤时累积，判定与计数都是调度线程的局部变量，不新增 `RKG_ENGINE` 的字段。

### 调度线程上会停住的点

| 点 | 判定 |
|---|---|
| 轮末落盘，落盘线程在跑 | 不阻塞：`GpuLogPersistAsync` 只置位事件 |
| 轮末落盘，落盘线程未建立（驱动加载后约 10 s） | 确实无上限：`GpuLogPersistIfOpen` 等 `mFileMutex`（`KMUTEX`，无超时）再 `ZwWriteFile` 加刷盘。有意保留：这一段里蓝屏时文件不能缺最后一段，前提是启动阶段没有换出与抢占。窗口之外不走这一支 |
| 风险点的写穿（`driver/reset.c` 的 `RkgResetRun`：取 `CtlLock` 之前与放锁之后各一次） | 仍然无上限，但不再在锁内：一次写穿要等 `mFileMutex`（`KMUTEX`，无超时）再 `ZwWriteFile` 加刷盘，这两次都跑在调度线程上。持 `CtlLock` 期间不做它（锁内只 `GpuLogPersistAsync`，不碰文件），因此等这把锁的提交与 `ENGINE_CTL` 不再被拖住；调度线程自己的停顿仍在，那 3.3 s 是否就落在它上面留开发板复核。落盘时机见[单引擎复位的设计 › 复位路径的落盘时机](../../recovery/engine-reset/design.md#复位路径的落盘时机) |
| 主循环的等待 | 有限时：最近的作业 deadline、落盘到期时刻、`RKG_SCHED_IDLE_WAKE_MS` 取最小，至少 1 ms |
| `SchedLock`（`RkgLockAcquire`，`KMUTEX` 不带超时）与 `HwGate` 共享（`ERESOURCE` 不带超时） | 接口层无上限，实际有限时：持锁段都有上界（CSG ack 100 ms、CS 的 START/STOP 确认按固件超时且等待期间放锁、复位步骤逐项限时）；复位持 `HwGate` 独占是设计使然 |
| 等固件：CSG 批量请求的 ack、CS 的 START/STOP 确认、看门狗 ping | 有限时：CSG 请求 100 ms（`RkgCsgWaitAcks` 的截止时刻），CS 确认按 `RkgHwqFwTimeoutMs` 且每 1 ms 放锁再看一次，ping 100 ms |
| 槽与组的等待：绑槽、挂起确认、换出与轮转 | 有限时：绑槽每轮重试、未绑槽看护每 500 ms 叫醒；挂起请求到上限升级为终止；换出与轮转发出即返回 |
| sleep：`KeDelayExecutionThread` / `KeStallExecutionProcessor` | 有限时：只在有截止时刻的等待循环里（先忙等约 2 ms，之后每 1 ms 一次）；`CtlLock` 的等待带超时并查 `StopEvent` |
| 系统回调：`RkgRetireAdvance` 的完成通知、页错误上报 | 外部，驱动无法限时：系统侧可能在 VidSch 内部等待；这类停放会被停顿行算进 `no-group submissions and retire reports` |

结论：持锁时的无上限阻塞已消掉——`reset.c` 风险点的两次写穿从 `CtlLock` 之内移到取锁之前与放锁之后，锁内只叫醒落盘线程
（`GpuLogPersistAsync`，不碰文件），等这把锁的提交与 `ENGINE_CTL` 不再被写穿拖住。调度线程自身的两次同步写穿仍在、
照样没有上界；加上「落盘线程没建的头 10 秒的同步落盘」（有意保留、窗口外不走），那 3.3 s 停顿要等开发板复核是否
就落在它上面。所以主机上只能做到「3.3 秒停顿可测」：再出现时日志里有慢轮行，指出是不是落盘这一步、停了多久、
醒来迟了多少；一次写穿为什么会花 3.3 秒（存储栈）留开发板复核。

### 并发与加锁

- 调用者持 `HwGate` 共享与 `SchedLock`。
- 改 CSG/CS 接口页或写门铃寄存器前先持 `HwGate` 共享，再持 `SchedLock`；顺序不能反。
- 看护的发布值（`BindWatchSince`、`BindWatchGroup`）只在 `SchedLock` 下写；DPC 只读，用 `Interlocked*` 访问。
- 等 ack 期间一直持 `SchedLock`，同步等待最长 100 ms；这段时间提交线程也被挡住。

## KMD-SCH-SLOT-PRIO 档位与固件优先级

### 档位

- 档位取值 LOW = 0、MEDIUM = 1、HIGH = 2。用户态私有数据里的 REALTIME = 3 一律拒绝。
- 系统经 `SetContextSchedulingProperties` 给 REALTIME 带时，映射到 HIGH 档并置"排最前"（组的 `RtFront`），取槽次序与固件优先级都排在同档前面；绑定扫描从 rank 5 起，REALTIME 组首轮就能取得槽（`RkgGroupSetScheduling`）。这个 DDI 只在硬件调度开关打开时挂表，映射见[优先级带与调度属性](../../hw-scheduling/priority-bands/README.md)。
- 用户态显式声明 HIGH 时要有 `SeIncreaseBasePriorityPrivilege`。映射得到 HIGH 的进程不过这道门。
- 档位只用于取槽次序、换出对象选择和固件优先级计算。

### 固件优先级公式与重排

- 不重排时：MEDIUM 与「开关关闭时的 HIGH」按 8 加 `7 − 槽号`，其余按 `7 − 槽号`（`RkgFwPrioFormula`）。
- 8 个槽下，LOW 落在 0～7，MEDIUM 落在 8～15，按槽号互不相同。
- 固件优先级是 4 位域，值域 0～15。固件接口 4.0 起用 64 位的 `endpoint_req`，更早的接口用 32 位。
- panthor 建议每个 CSG 槽用不同优先级。相同优先级的两组在资源重叠时可能让固件调度器死锁 `[参考: linux/panthor/panthor_sched.c:4120-4130]`。
- 本驱动按唯一值实现：在槽组按档位和槽号排序，从 15 递减分配。
- `FwPrioReorder` 非 0 且在槽有 HIGH 组时按排序法分配：每个槽的值 = 15 − 排在它前面的组数（`RkgSchedFwPrioReorderLocked`）。
- 排在前面指档位更高，或档位相同但 REALTIME 排最前，或两者相同但槽号更小。
- 只在值变化时改写该槽 `endpoint_req` 的优先级域，并在 CSG 批量请求里登记 `ENDPOINT_CONFIG`；全部登记完后统一写门铃寄存器，再逐槽等 ack。
- 没有 HIGH 组或值全没变时不发任何固件请求。8 个组以内只有绑槽与解绑的流量。
- ack 超时排复位，组留在槽里，按 CSG ack 超时口径处理。
- 绑槽、换出、杀组解绑后都会调一次重排，让在槽组回到正确值。
- 例外一处：系统抢占（`RKG_SUSP_PREEMPT`）确认离槽时不重排（`reorder_skip`）。这组会带重提交回到**同一个槽**
  （`KeepSlot`，见[抢占的设计](../preemption/design.md)），回槽那次绑槽自己会带一次全量重排，离槽时那一趟写完再写回来
  等于一次抢占多两次固件往返。留在槽上的组沿用"陈旧但唯一"的值：档位排序只比较相对次序，少写一次不改次序，
  也不产生重复值（离槽组的槽已空）。

### dwm 与白名单

- 创建普通上下文时按进程映像名判断：内建 `dwm.exe`，加 `Parameters\PriorityProcesses` 列出的名字，不分大小写（`RkgDxgkCreateContext`、`driver/device.c`）。
- 命中时把组优先级提到 HIGH，打一行 `prio map`，并计 `prio_map`。
- HIGH 组先拿槽；开关打开时，有 HIGH 组在槽就取得 15 附近的固件优先级。
- 低档等槽组不能把 HIGH 在槽组轮转出去。
- 虚拟机进程不按映像名映射：来宾里的 `dwm.exe` 在宿主看是 `vmmem`，映像名对不上，映射本来就不会命中。
- 软件调度路径（硬件调度开关关闭，缺省）下驱动收不到系统给的上下文优先级；HIGH 档只能按进程映像名判定。

## KMD-SCH-SLOT-EVICT 换出与轮转

### 判定顺序

绑槽返回 `BUSY` 时进入腾位置（`RkgSchedMakeRoomLocked`）：

- 先区分缺槽还是缺 AS：有空槽仍 `BUSY` 表示 AS 满。
- AS 满时按 VM 整组换出，或走 AS 轮转。腾一个槽没有用，因为该 VM 仍无法获得 AS。
- 槽满时先过门：等槽组的 VM 能取得 AS 才换单个空闲组。无法获得时换出也只腾槽不腾 AS，改为按 VM 换出。
- 能取得 AS 时选一个空闲在槽组换出。没有空闲组时进入时间片轮转。

### 选空闲组

- 候选只取 WDDM、能运行、档位不高于上限的在槽组。
- 空闲路径要求各队列的待发表与未完成表都为空。换出不压退役表，fence 语义不变。
- 「最近活动」取各队列 `LastProgress` 的最大值。值最小者先换出；从未运行过的组为 0，最先被换出。
- 档位低的先换出；同档再比最近活动。
- 取最大值而不是最小值：多队列组的闲置队列恒为 0，取最小值会让刚换入的组立刻又被换出。

### 按 VM 整组换出

- 候选 VM 的在槽组必须全部是 WDDM、能运行；空闲路径还要求各队列待发与未完成作业全空。只有全部换出，`ActiveCnt` 才会归零，AS 才进 LRU。
- 不选等槽组自己的 VM。它的 `ActiveCnt` 为 0，绑槽不会因为它返回 `BUSY`。
- VM 的档位取它在槽组的最高档位。选档位最低者；空闲路径同档取最近活动最老者；轮转路径同档取连续在槽最久者。
- 换出时给该 VM 的每个在槽组发一笔挂起请求（发起方 `RKG_SUSP_VM`），发出即返回。
- 各组确认后逐个解绑；全部离槽后 AS 进 LRU，等槽组下一次 `RkgVmActive` 回收。
- 轮转路径允许组有正在执行的作业，按冻结处理；一次整组换出计一次 `rotate_vm`。

### SUSPEND 序列与挂起请求记录

每个 CSG 槽一份挂起请求记录（`RKG_CSG_SLOT.Susp`，规则在 `driver/suspack.h`）：发起方位图、发出时刻、并入的抢占请求号。
要让槽上的组离槽的路径都只经这一处发请求（`RkgCsgSuspendRequestLocked`），推进与收尾只在 `RkgSchedSuspendPollLocked` 一处。
每一步做什么由 `driver/suspack.h` 的纯函数判定，`driver/group.c` 只按结果执行：`RkgSuspRequestPlan`（置位后的位图、写不写 SUSPEND、中途抢占的等待计数加不加）、`RkgSuspPollAct`（调度线程每轮对这个槽是不动、按推迟推进还是看确认）、`RkgSuspLimitUs`（确认上限）、`RkgSuspStepActs`（判定之后解绑、收尾、升级、终止哪几步）、`RkgSuspClearWaitDelta`（清记录时等待计数减不减）。

| 发起方位 | 值 | 路径 | 确认后的收尾 |
|---|---|---|---|
| `RKG_SUSP_SWAP` | 0x01 | 空闲换出腾槽 | 解绑 |
| `RKG_SUSP_ROTATE` | 0x02 | 时间片轮转 | 解绑（发出时已排到 `WddmGroups` 链尾） |
| `RKG_SUSP_VM` | 0x04 | 按 VM 整组换出腾 AS | 解绑，该 VM 全部离槽后 AS 进 LRU |
| `RKG_SUSP_PREEMPT` | 0x08 | 中途抢占 | 解绑；全部这类组离槽后报 `DMA_PREEMPTED` |
| `RKG_SUSP_PROBE` | 0x10 | 硬件调度下作业超时到期、组里有 CS 在执行时的抢占探测（[故障检测的设计](../../recovery/fault-detection/design.md#3.7%20硬件调度下作业超时到期的改判)） | 解绑；各队列按整份超时重算截止时间，组还有未完成作业，绑槽步骤随即 RESUME |
| `RKG_SUSP_OS` | 0x20 | 系统挂起（`SuspendContext`） | 解绑，再报 `SUSPEND_CONTEXT_COMPLETED` |
| `RKG_SUSP_UNLINK` | 0x40 | 预留区脱链 | 解绑 |
| `RKG_SUSP_TEST` | 0x80 | 诊断注入开关 `OomSuspendTestUs`：回 0 块之后按设定的延迟挂起一次（见下面的"tiler OOM 回复前后的挂起暂缓"） | 解绑；组还有未完成作业，绑槽步骤随即 RESUME |

- 发 SUSPEND 前不做全量编程。全量编程会重写运行中 CS 的环参数并翻队列门铃号。
- 只把 CSG 请求的状态域改成 SUSPEND，翻该槽的全局门铃位，记发出时刻，不等确认。已发出时，之后到达的发起方只并入位图，不重发。
- 系统挂起在预留区不可达时只置位、不发（发出时刻为 0），由调度线程在预留区重新可达、组离开 `ACTIVE` 或 `ResumeContext` 时推进。
- "挂起在途"只有一个判据 `RkgSuspInFlight`：有发起方且已发出。在途的槽不写 `ENDPOINT_CONFIG` 与 `STATUS_UPDATE`，组的新作业不推环；有请求（含推迟中）的组不被换出、轮转另选。
- 调度线程每轮推进全部记录，判定在 `engreset_calc.c` 的 `RkgErSuspendPlan`：

| 现场 | 结果 | 处理 |
|---|---|---|
| CS 事件位上有致命错误或故障，组 `ACTIVE` 或已 `SUSPENDED` | `FATAL` | 应答 CS 事件；已 `SUSPENDED` 时先解绑、按发起方收尾；再只终止这个 CSG，不判引擎死 |
| 整卡 TDR 在进行，或引擎已判死 | `RESET` | 不动，复位清槽时清记录 |
| 状态域确认为 SUSPEND | `OK` | 组置 `SUSPENDED`、各 CS 槽置 STOP，收残留事件，解绑，按发起方收尾，计 `suspend` |
| 没确认、没到上限 | `WAIT` | 下一轮再查（在途时至少每 2 ms 一轮，ack 也会触发 JOB 中断） |
| 没确认、到上限 | `ESCALATE` | 照 `panthor_sched_suspend` 终止这个 CSG：升级前还能跑的组标连带，组标超时，计 `susp_escalate` 与 `timeout`；TERMINATE 也不确认时杀组路径排复位、组留槽 |

- 固件确认上限取 kbase 等 CSG 挂起时用的 `csg_suspend_timeout_ms`：固件迭代器的挂起超时 `CSG_SUSPEND_TIMEOUT_FIRMWARE_MS` 4000 ms 加主机余量 `CSG_SUSPEND_TIMEOUT_HOST_ADDED_MS` 100 ms，共 4100 ms（`RKG_CSG_SUSPEND_TIMEOUT_US`）[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_config_defaults.h:282-302] [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_firmware.c:2409] [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:3563]。kbase 另有按周期数定义的 `CSF_CSG_SUSPEND_TIMEOUT_CYCLES`，等 CSG 挂起的路径不用它。kbase 用 `GLB_EVICTION_TIMER` 把 4000 ms 写给固件（`set_csg_suspend_timeout`）[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_firmware.c:1798-1825]，本驱动不写这个寄存器，固件按自己的缺省值。开发板实测的确认时长 41226～255245 µs 远在上限之内。
- 带 `RKG_SUSP_PREEMPT` 位的请求等确认 900 ms（`RKG_PREEMPT_ANSWER_LIMIT_US`）。到期仍未确认时升级为终止该 CSG。软件调度下若组还有系统队列里的提交，则暂停完成与抢占上报，等系统发起超时恢复。
- 带 `RKG_SUSP_PROBE` 位的请求等确认不超过 1.7 s（`RKG_SUSP_PROBE_LIMIT_US`，并进别的发起方的请求时同样按它）。到期仍未确认时升级为终止该 CSG，杀组原因 `suspend timeout`。
- 杀组时组若有挂起请求，组终止离槽后同样按发起方收尾：系统挂起报完成（组已不在 GPU 上，满足"挂起"的含义）。整卡复位与引擎停止清槽时只清记录，不报完成。

### 挂起门

CSG SUSPEND 会把 CS 现场写回组所在的 VM，其中 tiler 堆上下文位于进程的内核对象预留区。开发板实测的写回地址有
`0x211000`、`0x211080`、`0x2110c0`；预留区上级项无效时，这些写入触发根级页错误。因此，发送 SUSPEND 前必须在同一次
`SchedLock` 内经过 `RkgGroupSuspendGateLocked`：只有 `RkgProcessResvLinked` 表示预留区已链接，且 `RkgResvGroupDecide`
返回 `RKG_RG_SUSPEND`，调用方才发请求。

| 原因 | 预留区不可达时的处理 |
|---|---|
| 空闲换出、时间片轮转、按 VM 换出 | 不选这个组，组留在槽上 |
| 中途抢占 | 不发请求；退役表此前已经切好，这个组的包继续执行到完成，`DMA_PREEMPTED` 不等它 |
| 系统挂起 | 在记录上只置 `RKG_SUSP_OS` 位、不发请求，由调度线程在预留区重新可达时发出 |
| 断电前挂起全部在槽组 | 改发不写回 CS 现场的 TERMINATE，恢复后不 RESUME 这个组 |

换出、抢占与系统挂起分别计数；每个原因的前 8 次与此后每 256 次写日志。预留区可达时，各路径的选法、请求与完成顺序不变。
挂起门对所有会写回 CS 现场的路径生效：空闲换出腾槽、时间片轮转、按 VM 换出腾 AS、中途抢占与系统挂起。
- 换出与轮转在 `RKG_RG_CAUSE_SWAP` 下只看预留区可不可达（链接位是否全置）：不可达时返回"不发挂起"，组留在槽上，由 `DestroyContext` 的 TERMINATE 或由重新链接之后的正常调度处理完毕。
- 预留区脱链时，分页路径先清链接位、再调本模块的脱链处理（挂起没有在途作业的组），最后才写无效项；次序见[页表的排障](../../memory/page-tables/design.md#脱链的顺序)。
- 这条写回若发生在预留区已不可达之后，产生的是根级写页错误；系统在 `dxgmms2!VidSchiProcessHwQueuePageFaultedDpc` 判 `0x119` 子类型 `0xD` 并整机蓝屏。因此挂起门不能省，也不能在写无效项之后才挂起。

### tiler OOM 回复前后的挂起暂缓

各条路径要写 SUSPEND 时（`RkgCsgSuspendRequestLocked`）先过一道暂缓：组的某条队列刚回复过 TILER_OOM、固件可能还在处理这次回复时，只在记录上置发起方位、记第一次暂缓的时刻（`RKG_CSG_SUSP.HeldAt`），不写 SUSPEND；调度线程每轮（`RkgSchedSuspendPollLocked`）重判，条件解除时发出。判定是 `driver/suspack.h` 的 `RkgSuspOomWait` 与 `RkgSuspOomHoldAct`。

开发板现象：tiler 堆到上限（`2 of 2 chunks`、`1 render pass(es) in flight`、`0 fragment job(s) pending`，`vt_start 28 vt_end 27 frag_end 27`），驱动回 0 块，固件调用户态的 tiler OOM 异常处理程序做增量渲染。系统的抢占使驱动在回 0 块之后 116 µs（x86）与 379 µs（x64）对这个组发 SUSPEND，挂起与 RESUME 都确认，但组此后不再有任何 CS 事件，约 2 s 后系统复位节点；回 0 块之后 1035 µs（ARM64）与 2476 µs（x64）发出的挂起，恢复后照常继续（开发板实测）。回复本身与 panthor、kbase 相同（见[内核缓冲与 tiler 堆的设计](../../memory/kernel-buffers/design.md#增长与退回)）。固件在这一段里的状态没有公开文档，暂缓条件由开发板判读定下（四种做法的读数与取舍见[设计选择](#设计选择)）。

| 暂缓的条件（某条队列回复过 TILER_OOM，这个 CS 此后没有再报 TILER_OOM） | 对应的事实 |
|---|---|
| 固件未确认带回复的那次 CS 门铃（CSG 的 `DOORBELL_REQ` 与 `DOORBELL_ACK` 在这个 CS 的位上不同） | 挂起先于固件取走回复时回复会丢；开发板判读时注入挂起的时刻门铃都已确认，这一条没有成为暂缓的原因，它保护的是更早到来的挂起 `[推断]` |
| 最近一次回复是 0 块，此后环里的作业没有完成（环的取出点没变） | 增量渲染进行中的挂起恢复不了（开发板实测）；固件停在等内核回复的点上时可以挂起，kbase 写明恢复时固件把 `CS_ACK` 置成 `CS_REQ`、恢复后会再报 OOM `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:2065-2071]`，panthor 同一口径 `[参考: linux/panthor/panthor_sched.c:1598-1600]` |

- 另有一条：槽上有已发出、未确认的 SUSPEND 时，`RkgGroupProcessTilerOom` 不回复 TILER_OOM，事件随解绑作废，恢复后由固件再报。panthor 在调度锁内等挂起确认 `[参考: linux/panthor/panthor_sched.c:2482、1985]`，回复 OOM 要同一把锁 `[参考: linux/panthor/panthor_sched.c:1630]`；kbase 同样在调度锁内回复与等挂起确认 `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:2043]` `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_scheduler.c:5187-5194]`：两者都不会在挂起在途时回复。本驱动的挂起发出即返回，所以要显式判。
- `RkgGroupProcessTilerOom` 读游标时这个 CS 的 TILER_OOM 已不挂着（req 与 ack 的这一位相同，挂起再恢复时固件这样置）、组已不在运行或 VM 有过页错误时不处理：不分块、不写回复、不敲门铃，照 kbase 的 `kbase_queue_oom_event` [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:2049-2076]。分块与回复的其余做法见[内核缓冲与 tiler 堆的设计](../../memory/kernel-buffers/design.md)的"增长与退回"。
- 每条队列的输入：回复过 TILER_OOM（`RKG_QUEUE.OomReplyAt`）、最近一次是不是 0 块（`OomReplyNull`）、之后环的取出点变没变（与 `OomReplyExtract` 比，变了说明作业完成过）、CS 门铃请求与确认、这个 CS 的 TILER_OOM 事件位挂没挂着。组不在 `ACTIVE` 时不暂缓。
- 这个 CS 又报了 TILER_OOM 时两条都不再等：固件停在等内核回复的点上，可以挂起；事件位要等驱动应答（`CS_REQ` 与 `CS_ACK` 相同）之后固件才能再翻，又报说明上一次回复已被取走 `[推断]`；驱动处理这次事件时照 panthor 当场翻这个 CS 的门铃请求位，那一位不属于上一次回复。
- 再报 TILER_OOM 这个放行点在 TILER_OOM 的处理路径上也判一次：调度线程每轮的次序是处理事件、推进挂起记录、回复 OOM，事件在推进之后才到时，推进时看不到它；`RkgGroupProcessTilerOom` 在回复之前先按暂缓规则重判暂缓中的请求（系统挂起之外的发起方），发出去了就按"挂起在途"不回复。
- 暂缓最长 100 ms（`RKG_OOM_HOLD_CAP_US`），到时照发并写一行 `W`。依据：开发板上同一个增量渲染的批里相邻两次 TILER_OOM 最长相隔 12 ms，一次暂缓一般不超过它（开发板判读时暂缓 1099～4088 µs 后放行）；暂缓上限加开发板实测最长 255 ms 的挂起确认，仍在 900 ms 的抢占回报期限之内。
- 暂缓的请求不算"挂起在途"（发出时刻为 0），与推迟的系统挂起一样：组的新作业不推环、不被换出另选；`ENDPOINT_CONFIG` 与 `STATUS_UPDATE` 照常可写。带中途抢占位的请求，确认期限从 900 ms 里扣掉暂缓的时长（`RkgSuspPreemptLimitAfterHold`），系统的抢占窗口从请求到达算起。
- 暂缓期间组被终止（不在 `ACTIVE`）时不再发，记录留到杀组或复位解绑时清。
- 诊断注入开关 `Parameters\OomSuspendTestUs`（缺省 0 = 关）：每次回 0 块之后忙等设定的微秒数，再对这个组请求一次挂起（发起方 `RKG_SUSP_TEST`），照样经过暂缓。它把开发板上随机到来的抢占变成每个增量渲染周期都有一次，供 `D11-OPT-VPRT` 的回归切片 `ir-susp` 复现回复之后很快到来的挂起（判据与读数在[视口号与渲染目标层号的测试](../../../d3d11/optional/vp-rt-index/testing.md)）。忙等长于 WDK 对 `KeStallExecutionProcessor` 的建议（"typically to less than 50 microseconds" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-kestallexecutionprocessor.md:65]`），只在回归切片与排障时打开。

### 重进槽

- 换出的组有新作业，或还有冻结中的作业时，重新进入绑槽扫描。
- RESUME 做全量编程：CSG 配置写新的 AS 号，各 CS 写新的环参数和门铃号，endpoint 写新的优先级，挂起缓冲重新挂上。
- 换入可能分到不同的槽号和不同的 AS 号。
- 换成 RESUME 时计 `resume`，打 `group %u resumed`，再把 `SlotStart` 重置为当前时刻。
- 换出时 `RkgCsSlotResetLocked` 已把各队列的作业超时清 0，重进槽不需要另外重置。

### 预留区脱链时挂起空闲的组

进程退出时，VidMm 先回收全部用户映射、把通向内核对象预留区的 Level 3 项写成无效，之后才 `DestroyContext`；这时进程的组
仍在槽上，但没有在途作业。分页路径的驱逐钩子调 `RkgGroupVmUnlinked`（`driver/group.c`），按纯函数 `RkgResvGroupDecide`
（`driver/resvlink.h`）逐个处理该 VM 的在槽组：

| 组的状态 | 处理 |
|---|---|
| 已发 SUSPEND、尚未确认（任一发起方） | 并入这笔请求（置 `RKG_SUSP_UNLINK`），等它确认 |
| `ACTIVE`、能运行、没有在途作业的 WDDM 组 | 发挂起请求（`RKG_SUSP_UNLINK`），等确认后离槽，不判出错。之后有作业时，绑槽要等预留区重新链接 |
| 有在途作业 | 留在槽上。GPU 真访问预留区时 MMU 报页错误，由页错误路径判 `FATAL_FAULT` |
| 系统挂起处于推迟状态，尚未发 SUSPEND | 不等，留在槽上；等重新链接、`ResumeContext` 或组离开 `ACTIVE` |
| 不是 WDDM 组 | 留在槽上：离槽后没有路径再绑回 |
| 不是 `ACTIVE`，或已销毁、判死、判超时 | 不处理，由各自的路径完成 |

换出与轮转发出即返回，脱链不同：确认到达后固件的 CS 现场写回才完成，分页线程才能继续写无效项。所以 `RkgGroupVmUnlinked`
发出之后放开 `SchedLock` 每 1 ms 推进一次（`RkgGroupSuspWait`），全部离槽或到 1 s（抢占回报期限加 100 ms）时返回；
到上限仍未确认时写 `W` 行，分页线程仍然继续，那笔请求照固件上限由调度线程推进。

页错误路径不经这张表：MMU 上报该 VM 的页错误时，`ACTIVE` 的组一律判 `FATAL_FAULT`。锁序是 `PagingLock` → `HwGate` →
`SchedLock`，等待期间两把锁都放开。现象与日志见
[页表的排障](../../memory/page-tables/troubleshooting.md#进程退出时的预留区脱链)。

### 时间片轮转

- 只在真有组等槽、且空闲换出无解时启动。没有独立的定时器，节拍是调度线程的绑槽轮询。
- `TimeSliceMs` 缺省 50 ms，0 关闭轮转，回到只做空闲换出的行为。
- 上下文设了调度属性时用组自己的时间片（`BandSliceMs`，由量子换算）与宽限期（`BandGraceMs`，作为轮转前的最短连续在槽时间）；没设过用引擎的 `TimeSliceMs`。
- 第一次遇到全忙只记下 `WaitSince`。等槽满一个时间片仍无解才换出。
- `RotateDue` 保证一次换出后至少隔一个时间片才换下一个。
- 受害者必须连续在槽满一个时间片，且没有待应答的 tiler OOM。
- 受害者档位不高于等槽组。HIGH 等槽组可以挤掉 MEDIUM 或 LOW，反过来不行。
- 焦点出现（`NotifyFocusPresent`）后的第一次让出检查只对高档（含 REALTIME）等槽组不看 `WaitSince` 与 `RotateDue` 两道时间片门，可以把在槽的低档忙组立刻换出去；低档等槽组仍然等时间片，只放行一次。
- 同档取连续在槽最久者，即 `SlotStart` 最小者。
- 换出允许作业非空。作业冻在固件挂起缓冲里，换入后继续执行，fence 在那之后完成。
- 被换出的组挂到 `WddmGroups` 链尾，等槽组按链序轮转，避免刚换出的组下一轮抢回槽。
- AS 满且没有全空闲 VM 时按 VM 整组轮转，一次计一次 `rotate_vm`。
- 冻结会让 fence 推进暂停。上界约为等槽组数乘「时间片 + 10 ms 轮询」，要远小于 VidSch 的抢占等待时间。

## 锁、IRQL 与并发

- 槽表、组状态、队列链表、环、CSG/CS 接口区都由 `SchedLock` 保护。
- 调度线程进 `SchedLock` 前一定先拿 `HwGate` 共享。复位和引擎停止拿 `HwGate` 独占，再拿 `SchedLock`，不会与调度线程互等。
- CSG/CS 接口页只在 `HwGate` 加 `SchedLock` 下写。DPC 不访问它们。
- 所有函数都在 PASSIVE 或调度线程上下文运行，不在 DPC 里。同步等 ack 时用忙等加延时，不切换线程优先级。
- 挂起请求不持锁等待：发出即返回，调度线程每轮推进，在途时至少每 2 ms 一轮，ack 到达也会触发 JOB 中断叫醒调度线程。
- START、RESUME、重排与 TERMINATE 仍持 `SchedLock` 同步等 ack：先忙等约 2 ms，再按 1 ms 延时轮询到 100 ms。
- 换出、按 VM 换出、轮转都在 `SchedLock` 内完成，不再拿其他锁。AS 的锁在其内部按 `AsLock` 取。
- 计数用 `InterlockedIncrement` 维护，汇总行在调度线程的 persist 点打印。

## 与其它模块的衔接

- 抢占：VidSch 发抢占后，调度线程先切退役表，再给作业非空且通过挂起门的在槽组发 SUSPEND，走本模块的序列。预留区不可达时不发请求：这个组的包留在槽上执行到完成，`DMA_PREEMPTED` 不等它。被保留的提交在认领前不让组回槽。
- TDR：复位前把在槽组终止、解绑，并把不在槽的 `CREATED`/`SUSPENDED` 组一并置 `DEAD`、带错完成。槽表在复位后为空。
- 引擎停止：同样终止在槽组和不在槽的 `CREATED`/`SUSPENDED` 组，语义与 D3 一致。
- AS：绑槽调 `RkgVmActive`，解绑调 `RkgVmIdle`。AS 的分配与 LRU 归进程地址空间模块。
- fence：空闲换出不修改正在执行的作业；轮转冻结正在执行的作业，fence 在换入后完成。
- tiler OOM：带待应答 OOM 的组不参与轮转；组离槽时 OOM 位作废，换入后固件会重发。

## 系统上下文优先级与提交顺序

软件调度路径（`HwSch` 关闭，缺省）下驱动收不到系统给的上下文优先级。`D3DKMTSetContextSchedulingPriority` 只改 VidSch 的排序与抢占时机；`DxgkDdiSetContextSchedulingProperties` 只在硬件调度开关打开时挂表；`DxgkDdiNotifyContextPriorityChange` 在 WDDM 3.2 的接口块里 [SDK: d3dkmddi.h:11183-11192][SDK: dispmprt.h:3017-3042]。这些规则见[上下文优先级](../../../external/dxgkrnl/scheduling.md#上下文优先级)。VidSch 把优先级表达成两件事：先交高优先级上下文的包；低优先级上下文正在执行时发 `PreemptCommand` [参考: docs/external/dxgkrnl/scheduling.md#抢占]。驱动自己的槽位调度必须保持这个顺序。

现在的做法没有保持：

- `RkgSchedBindWaitingLocked` 在每个 rank 内按 `WddmGroups` 链序取组，`RkgGroupBindStartLocked` 从槽 0 起找空槽，`RkgFwPrioFormula` 按槽号给固件优先级。先创建的组先获得槽 0 和 MEDIUM 的最高值 15；后创建的组获得更高的槽号与更低的固件优先级。提交顺序与创建顺序不同时，固件先执行的是先创建的组。
- 没有作业的在槽组仍占着槽和固件优先级。新提交的组只能拿更低的优先级，直到空闲组被换出。

HLK 的 `TestHighPriorityOverLowPriority` 用两个同进程的 D3D11 上下文（两个组，私有数据的 `GroupPriority` 都是 MEDIUM `[推断]`；依据是 `pan_csf.c` 的 `get_panthor_group_priority` 在上下文没有 REALTIME、HIGH、LOW 标志时返回 MEDIUM，`pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_create` 把它写进 `priv.GroupPriority`）。它有两种可能的失败路径，本次失败属于哪条路径未确认，两条都未排除：

- 高优先级组的提交更早，但它的组创建得更晚。绑槽按链序，低优先级组先获得槽 0 和 15，高优先级组获得 14，固件先执行低优先级组。
- 高优先级组的提交更晚。VidSch 应发 `PreemptCommand`；驱动挂起低优先级组并把它扣在 `HeldList`，高优先级组是唯一可运行的组。判断优先级有没有落到 VidSch 时，先看高优先级组的提交号是否更小、绑槽顺序是否与提交顺序一致，再把 `PreemptCommand` 作为信号之一：没有它不能单独断定优先级没有落到 VidSch；有它但低优先级组仍先完成时，查挂起确认的时长与低优先级组的帧长。

本次 HLK 日志只有 `unexpected priority execution order`，没有驱动日志，无法区分两条路径。要确认属于哪一条，按[测试的抓日志要求](testing.md#未覆盖)在开发板上同时抓 `ddi: submit fence`、`sched: wddm group ... bound`、`preempt:` 与 `sched: fw prio reorder`，核对两个组的提交号与绑槽顺序。

第一条的修法：把“谁先执行”改成按最老的未完成提交排。

1. 每个组取各队列 `Pending` 与 `InFlight` 表头作业的最小 `SubmissionFenceId`（回绕安全比较，写法同 `RkgGroupKillVm`）。没有作业的组排最后。
2. `RkgSchedBindWaitingLocked` 在每个 rank 内按这个值升序绑槽，最老的提交先拿槽 0。
3. `RkgSchedFwPrioReorderLocked` 的重排条件从“在槽有 HIGH 组”扩展到“在槽组的最老提交顺序与当前固件优先级顺序不同”。`RkgHwqReorderPlan` 的排序键改为（rank 降序，最老提交升序，槽号升序），每槽取值 15 减前面的组数；没有作业的组排最后。这样后绑槽但提交更早的组也能获得更高的固件优先级。重排只在 `FwPrioReorder` 非 0 时生效（缺省 1；设 0 时不重排，仍用 `RkgFwPrioFormula`）。重排生效时不再保留 `RkgFwPrioFormula` 的 MEDIUM 8～15、LOW 0～7 区间，改为按名次从 15 连续递减；重排不生效时区间不变。
4. 没有作业的组不参与名次；全部没有作业时保持现公式，零固件流量。

抢占路径不需要改：`PreemptCommand` 挂起低优先级组后把它扣在 `HeldList`，`RkgGroupHeldBlocked` 不让它回槽，高优先级组因此是唯一可运行的组。修法只保证没有抢占时驱动也按 VidSch 的提交顺序执行。

绑槽日志要带这次用的最老提交号，重排日志要带每槽的提交号，下一次上板才能核对。主机单测用两组覆盖“后绑槽但提交更早的组获得 15”和“空闲组不占 15”。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 静态槽表，最多 8 项 | 固件接口的槽数与结构固定，表长只需覆盖本板 | 动态分配槽表 | `driver/render.h` 的 `RKG_MAX_CSG_SLOTS`、`RkgEngineStart` |
| 预留区脱链时挂起空闲的组，不按页错误杀组 | 脱链只说明预留区不可达，GPU 不一定访问它；进程退出的拆除顺序让每个进程退出都写 `FATAL_FAULT` 行，与真故障混在一起 | 按页错误杀组（开发板实测：OpenCL Math 每段 6 行 `FATAL_FAULT`，作业全部完成） | `RkgResvGroupDecide` |
| 未绑槽作业由 500 ms 看护定时器叫醒调度线程 | 绑槽只在调度线程每轮做；调度线程停住或没有新提交时作业一直不绑，fence 不推进 | 只靠提交与中断叫醒：调度线程被文件 I/O 阻塞时无人察觉 | `RkgBindWatchPlan` |
| 绑槽由调度线程做 | 创建时只建组和内核 BO，不绑槽；WDDM 组的绑槽要等组有作业，且预留区上级项全部链接、根表 PA 非 0 | 在 `CreateContext` 里绑槽启动 | 维护者决定 |
| 每轮最多发起一次换出动作 | 每轮只发起一次，避免重复扫描与反复换出 | 一轮换出多个空闲组 | 维护者决定 |
| 先换完全空闲的组，再轮转忙组 | 空闲换出不压退役表，fence 语义不变 | 一进入腾位置就冻结作业 | 维护者决定 |
| AS 满时按 VM 整组换出 | 只有一个 VM 的在槽组全部离槽，`ActiveCnt` 才归零，AS 才能进 LRU | 只换该 VM 的一个组 | 维护者决定 |
| 轮转允许冻结作业 | 忙组不冻结就无法给等槽组让位 | 只换空闲组 | 维护者决定 |
| 被换出的组排到链尾 | 等槽组按链序拿槽，排尾实现同档轮转 | 保留原链位置 | 维护者决定 |
| 优先级从 15 递减唯一分配 | 固件不建议两个槽同优先级，相同优先级可能死锁 | 固定档位区间 | `[参考: linux/panthor/panthor_sched.c:4120-4130]`、维护者决定 |
| 按映像名映射 HIGH | 软件调度路径下驱动收不到系统给的上下文优先级 | 等系统通知优先级 | 维护者决定 |
| 换出只针对 WDDM 组 | Escape 组的提交路径要求 `ACTIVE`，换出后没人绑回去 | Escape 组也参与换出 | `driver/group.c` 的 `RkgSchedPickSuspendLocked` |
| ack 超时后组留在槽里 | 固件可能还在访问接口页和挂起缓冲 | 超时也解绑并释放内核 BO | 维护者决定 |
| tiler OOM 回复前后暂缓 SUSPEND：等固件确认带回复的 CS 门铃；回 0 块之后另等这个 CS 再报 TILER_OOM 或环里的作业完成。挂起在途时不回复 TILER_OOM | 开发板上回 0 块之后 116 µs 与 379 µs 的挂起恢复后组再无进展、2 s 后复位，1035 µs 与 2476 µs 的照常；固件行为没有文档，四种做法各跑一次判定。开发板实测（ARM64，2048 KiB、上限 2 的堆，`-only opt_rtidx_ir`，每次回 0 块之后 200 µs 注入一次挂起）：不暂缓与只等门铃都是 `RESULT pass=2 fail=1 skip=0 exit=1`、`opt_rtidx_ir` 之后设备移除（`GetDeviceRemovedReason=0x887a0006`），第一次注入就停住，2.26 s 与 2.18 s 后 `tdr: ResetEngine node 0`（fences last completed 2299、last submitted 2301；2154、2156），只等门铃时没有暂缓行（注入时门铃已确认）；采用的做法 `pass=3 fail=0`、没有复位，写出的前 8 次暂缓原因都是增量渲染没结束，第一次在 1233 µs 后因作业完成放行，其后 7 次在 1099～4088 µs 后因再报 TILER_OOM 放行；只等作业完成也 `pass=3 fail=0`，但再报 TILER_OOM 不放行，一次暂缓长到 60416 µs。结论：停住与回复丢失无关，增量渲染进行中的挂起恢复不了，等回复的点上的挂起可以恢复（与 kbase 的说法相符），取暂缓最短的做法。挂起在途时不回复与 panthor、kbase 的锁内次序相同 | 不暂缓（开发板判读设备移除；改动之前 `tiler-shrink` 9 次运行 2 次设备移除）；只等门铃（同样设备移除）；回 0 块之后只等作业完成（判读通过，但暂缓长到 60 ms，带抢占位的请求要从 900 ms 的确认期限里扣掉）；只按经验延迟固定的毫秒数（增量渲染的周期 0.25～12 ms 不定，短周期时一直到不了延迟） | 开发板实测、`[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:2065-2071]`、`[参考: linux/panthor/panthor_sched.c:1598-1600、1630、2482]` |
| 挂起请求一律异步、每槽一份记录，到固件上限升级为终止 | 开发板实测确认要 41～255 ms，同步等 100 ms 会把慢当作引擎无响应、整卡复位；参考只有一份批量请求与一条升级规则 | 各路径各自的在途标志与上限、超时即判引擎死 | `[参考: linux/panthor/panthor_sched.c:2849-2902]`、kbase `csg_suspend_timeout_ms`（`CSG_SUSPEND_TIMEOUT_MS`） |
