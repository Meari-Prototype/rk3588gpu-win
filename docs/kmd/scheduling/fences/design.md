# 完成上报与栅栏的设计

本文件写完成上报的内部结构：退役表怎样排序、上报怎样保证单调、锁与 IRQL 的规则，以及这样做的理由。

## 概述

WDDM 运行时的完成链只有一条：dxgkrnl 给每次提交一个 `SubmissionFenceId`，驱动把提交登记进退役表，作业完成后按序上报 `DMA_COMPLETED`。驱动不自己分配 fence 编号，也不写 monitored fence 的值。

驱动内没有作业 fence、syncobj 与 CPU 等待：作业之间的依赖由 VidSch 在提交之前解决，`SubmitCommandVirtual` 到达时依赖已经满足。

## KMD-SCH-FENCE-RET 退役表与完成上报

### 触发条件

当调度线程扫到作业完成、作业带错完成、分页包或空包在提交线程里同步完成、或 TDR 重启时，进入这条链。

### 流程

退役表 `Eng->RetireList` 按提交顺序串起 `RKG_FENCE_TRACK`。一次提交一项，项里 `Remaining` 是未完成的子队列作业数，`Ref` 是表 1 个加每个作业 1 个（`RkgTrackAlloc`）。

1. 完成判定读组内存里每队列的 64 位 seqno，按未完成表顺序把 `seqno ≥ 作业 seqno` 的作业退役（`RkgQueueCheckCompletionLocked`）。
2. 每退役一个作业，`RkgTrackJobDone` 原子减该项的 `Remaining`；归零时叫醒调度线程。
3. `RkgRetireAdvanceLocked` 只从表头弹连续完成的项。没有故障项时上报其中最大的 fence；有故障项（页错误、冷丢失或杀组）时按 `RkgPsRetireReportPlan` 原位上报：故障项之前的项先报一次完成，再报故障，最后报这一批最后一个 fence（已被故障抬到时不重报）。先完成的后项不会越序上报。
4. 项的 `FirstError` 只进日志，fence 仍按完成上报，节点才继续前进。
5. 分页包和空包在调用者里同步执行完。表空时当场上报；表不空时登记为"已完成"的项压在表尾，等前面的项报完再一起报（`RkgRetireCompleteNow`）。
6. 分页包会带 `Flags.Resubmission` 按原 fence 重放，因此完成登记必须幂等，同一个 fence 不能重复上报 `[SDK: d3dkmddi.h:4320]`。

上报前再查一次单调性：`FenceId` 不大于最后上报值时不报，记 `W`（每节点上报器 `RkgReportCompleted`，判定在 `driver/wddmif.h` 的 `RkgFenceReportCompleted`）。上报器每个节点一把最低层自旋锁 `Dev->ReportLock[节点序]`：读最后上报值、判单调、上报、写回在锁内一步完成；三种通知的载荷都由上报器按该节点填写，节点 0 与视频节点（1、2）各有自己的最后上报值。

最后上报值 `Dev->LastCompletedFenceId` 由两种上报共同推进：`DMA_COMPLETED`，以及页错误上报 `DMA_PAGE_FAULTED`。系统处理页错误时先按 `FaultedFenceId` 把这个节点的完成值抬上去（`VidSchiProcessIsrCompletedPacket`），之后驱动报更小的编号就判 `0x119` 子类型 1。页错误报哪个号见下一节。

上报路径：`RkgReportDmaCompleted`（`RkgReportCompleted` 节点 0 的包装）经 `RkgNotifyInterrupt` 调 `RkgDxgkSynchronize`；同步例程里调 `DxgkCbNotifyInterrupt` 和 `DxgkCbQueueDpc`，DPC 末尾调 `DxgkCbNotifyDpc`（`driver/report.c`、`driver/hw.c`）。

TDR 时清退役表与保留的分页包；补报规则与完整流程见 [TDR 复位与重启的设计](../../recovery/tdr/design.md)。抢占先报完已完成的 `DMA_COMPLETED`，表空了才报 `DMA_PREEMPTED`。

单引擎复位的清表由 `RkgRetireEngineReset` 做：`RetireLock` 下清退役表、把最后完成值置为 `LastAbortedFenceId`、撤掉等待中与未取走的抢占，并让抢占代数 `PreemptGen` 加一。它不补报 `DMA_COMPLETED`，因为系统在返回成功后自己把节点的最后完成值置为 `LastAbortedFenceId`（依据是 `dxgkrnl.sys` 的反汇编：`VidSchiResetEngine` 在驱动返回成功之后更新该值）。它也不动 `HeldPaging`：调用者在见到未完成的分页包时已返回失败。抢占请求带代数，旧请求在取请求、拿锁后与报 `DMA_PREEMPTED` 之前三处核对，代数变了就丢掉。

### 并发与加锁

- 持 `RetireLock` 时只拿上报锁，上报在锁内经同步例程做，因此报出的 fence 单调。完成与页错误两种上报共用同一个最后上报值，判定全在 `RetireLock` 下做。
- `RetireLock` 是自旋锁，保护退役表、保留的分页包与三种中断上报；提交、分页与调度线程都会持有。
- 锁序固定为 `HwGate`（L2）→ `SchedLock`（L5）→ `RetireLock` → `Dev->ReportLock[节点序]`（叶子）。

## KMD-SCH-FENCE-PF 节点 0 的页错误上报

### 系统一侧的规则

规则与依据见[调度、提交与完成 › 页错误上报](../../../external/dxgkrnl/scheduling.md#页错误上报)。与驱动有关的四条：

- 软件调度节点上，`FaultedFenceId` 必须满足"节点最后完成值 ≤ 号 ≤ 最后提交值"，越界蓝屏 `0x119` 子类型 1。
- 系统从这个节点的硬件队列（已交给驱动、未完成的包）队头起逐个弹包，号不等的按已完成处理，停在号相等的包上，把它标为页错误、把它的设备置错。号在区间内而队列里没有这个包，同样蓝屏 `0x119` 子类型 1。
- 抢占应答之后，被抢占的包已移出系统的硬件队列，日后换新号重提交。报的号等于最后完成值时，系统什么也不做，故障丢失。
- 硬件调度节点上，类型 9（`DMA_PAGE_FAULTED`）不带 `FENCE_INVALID` 蓝屏 `0x119` 子类型 0xD；要报类型 12（`HWQUEUE_PAGE_FAULTED`），它不查号的区间。

因此驱动报出的类型 9 的号只取退役表头那一项：它之前的提交都已报完成，它本身已交给系统、没报完成。上报前再按"最后完成值 < 号 ≤ 最后提交值"查一次，不满足时不报，按完成报这个号，记一行 `E`。

### 判定

记到哪里、何时报、报哪个号由纯函数 `RkgPfPlan`（`driver/pfplan.h`）定，上报处只照它的输出做。输入是节点是不是硬件调度节点（已声明硬件调度，或肇事作业属于硬件队列）、肇事项的位置、节点的最后完成值与最后提交值。

| 节点 | 肇事项的位置 | 结果 | 报的号 |
|---|---|---|---|
| 硬件调度 | 任意 | 当场报类型 12 | 硬件队列的进度值与队列句柄；没有肇事作业时置 `FENCE_INVALID` 并载组的硬件上下文（`RkgHwqFaultPlan`） |
| 软件调度 | 退役表上 | 记到退役项上 | 这一项到表头时的号，即肇事提交的号 |
| 软件调度 | 被抢占保留（组的 `HeldList`） | 记到保留项上，不当场报 | 系统重提交这个包时的新号 |
| 软件调度 | 已不在任何表上 | 组被判死之后记给这个上下文的下一次提交，在那之前只写日志 | 下一次提交的号 |
| 软件调度 | 找不到肇事作业 | 不报，只写日志 | — |
| 硬件调度 | 退役表头的故障项 | 不报类型 9，按完成报 | — |

### 保留项上的故障

1. 抢占切下的包在组的 `HeldList` 上，原号已随 `DMA_PREEMPTED` 移出系统的硬件队列。页错误归属到这样的作业时，故障记在保留项上（`RkgFaultQueueOnTrackLocked`）。
2. 随后杀组。终止后处理（`RkgGroupTermPostLocked`）见到保留项里有带页错误的项、而组没销毁时，整表留着（`RkgPfHeldKeep`）；作业仍然带错完成。
3. 系统换新号重提交这个上下文被抢占的包时，`RkgWddmReclaim` 照原有的对应关系认领：带 `Resubmission`、同一个上下文的组、`HeldList` 的头一项、内容散列相同。项换上新号进退役表，作业已带错完成，包不再交给 GPU 执行。
4. 带故障的项到表头时按新号报 `DMA_PAGE_FAULTED`。新号在系统的硬件队列里，系统把它标为页错误并把设备置错；置错的是故障进程的这个设备，此后不可再用，同一进程新打开的设备不受影响（依据与读法见 `docs/d3d-umd/gallium/device-lost/`）。
5. 头一项散列对不上，或者不带 `Resubmission` 的新提交先到时，保留项整表放弃，其中第一份页错误改记到组上（`RKG_GROUP.PfNext`，见下一节），由这次提交接过，按这次提交的号报。这次提交属于同一个上下文，号同样在系统的硬件队列里。
6. 判死而没销毁的组上，退役表里带页错误的项被抢占切下时同样保留（`RkgPfCutHold`），按上面同样处理。

上下文销毁、整卡复位（含驱动内部复位）、引擎停止与冷重装时，带故障的保留项随之放掉，不上报，每项写一行 `W`：上下文、原号、故障地址与原因。单引擎复位时留着：系统之后仍换新号重提交，新号在最后提交值之后。

设备已被系统置错时（同一设备另一个上下文先报出了页错误，或者复位），系统在调用驱动之前丢弃这个设备的包，重提交不再到来。这时带故障的保留项一直留到上下文销毁，随终止后处理（`RkgGroupTermPostLocked`）或组释放（`RkgGroupFree`）放掉，写上面那一行。设备已在错误状态，这条故障不需要再报。

### 已不在任何表上的肇事项

这条路径只在一种现场走到：组还活着时保留项被放弃（重提交的内容散列对不上，或者不带 `Resubmission` 的新提交先到），项离开 `HeldList`，而它的作业仍在 GPU 上执行，随后出页错误。项的号既没报过完成，也不在系统的硬件队列里：系统已按被抢占处理，并且已经给重提交换了新号或不再重提交。复位清表之后组都已终止，不会再有正在执行的作业归属到被清掉的项。

这里不报原号（区间内而不在队，`0x119` 子类型 1），也不抬到最后完成值（系统忽略）。杀组之后，调度线程把故障记在组上（`RkgPfDeferToNext` 写 `RKG_GROUP.PfNext`）。组没被判死、已在销毁、已找不到或组上已记着一条时不记，只写日志。

`PfNext` 是组的一个状态，不是一个包，`HeldList` 上只有被抢占保留的包。这个上下文的下一次提交接过它（`RkgPfNextTakeLocked`，判定是 `pfplan.h` 的 `RkgPfNextTake`）：

- 重提交认领到的保留项自己没带故障时，由它接过，按认领的新号报。
- 新建的退役项没带故障时，由它接过，按这次提交的号报。
- 退役项已先记上冷丢失时不接，页错误留给再下一次提交。

上下文销毁、整卡复位、引擎停止与冷重装时，`PfNext` 随之放掉，写一行 `W`：`pagefault: fence <原号> of wddm group <组> (context <上下文>, process <进程>) carried a page fault at va <地址> for the next submission of the context: released without DMA_PAGE_FAULTED (<原因>)`。

### 在提交 DDI 内上报

认领或接过故障的项若进退役表时已在表头，`RkgWddmSubmit` 末尾的 `RkgRetireAdvance` 在提交 DDI 内报出 `DMA_PAGE_FAULTED`。系统在调用提交 DDI 之前已把这个包放进节点的硬件队列，调用时不持自旋锁，见[调度、提交与完成 › 页错误上报](../../../external/dxgkrnl/scheduling.md#页错误上报)的"在提交 DDI 内上报"一行。上报时驱动不持 `SchedLock` 与 `HwGate`，只持 `RetireLock`。

### 冷丢失

冷丢失的故障上报（`RkgRetireColdLostNow` 排出的一批）与页错误是同一种故障项，按同一条规则处理：到表头才报，报前同样按区间查，硬件调度节点上不报类型 9。

### 杀组

软件调度下驱动杀组（作业超时、固件进展计时器、命令流致命错误等）之后，组里第一个带退役项的作业的退役项记杀组故障（`RKG_TRACK_FAULT_KILL`，原因记在 `FaultLevel`），按页错误同一套规则处理：到表头才报，报前按区间查；被抢占保留时整表留到重提交、按新号报；组上没有可记的作业时记给下一次提交（`PfNext` 的种类是杀组，`RKG_PF_CARRY.Kind`），由它接过。载荷是地址 0、不置复位标志、厂商码 `RKG_FAULT_CODE_GROUP_KILLED`（值 2）。哪些原因要报、依据与日志见[故障检测 › 驱动杀组之后的上报](../../recovery/fault-detection/design.md#34-驱动杀组之后的上报)。

### 日志

- 归属时：`pagefault: page fault AS… fence <原号> …: <去向>`，去向是退役项、保留项或下一次提交。
- 认领或转交时：`pagefault: held fence <原号> … resubmitted as fence <新号>`，或 `pagefault: fence <新号> … takes over the page fault … of fence <原号>`。
- 上报时：`pagefault: DMA_PAGE_FAULTED fence <号> … (reported in retire order; fence source: <来源>, original fence <原号>; last completed <L>, last submitted <S>)`。来源是肇事作业的退役项、认领保留项的重提交，或这个上下文的下一次提交。
- 放掉时：保留项写 `pagefault: held fence <原号> of wddm group <组> (context <上下文>, process <进程>) carried a page fault at va <地址>: released without DMA_PAGE_FAULTED (<原因>)`；组上的 `PfNext` 写上一节那一行。
- 杀组故障的同类各行以 `killed:` 开头，括号里写杀组原因：认领 `killed: held fence <原号> of wddm group <组> carried the group-kill error (<杀组原因>): resubmitted as fence <新号> …`；转交 `killed: fence <新号> of wddm group <组> (context <上下文>) takes over the group-kill error (<杀组原因>) …`；上报 `killed: DMA_PAGE_FAULTED fence <号>: the group was killed by the driver (<杀组原因>) …`；放掉 `killed: held fence <原号> … carried the group-kill error (<杀组原因>): released without DMA_PAGE_FAULTED (<原因>)` 与 `killed: wddm group <组> … carried the group-kill error (<杀组原因>) for the next submission of the context: released without DMA_PAGE_FAULTED (<原因>)`。
- 表头不能报时：`E pagefault: faulted fence <号> (original fence <原号>) not reported as DMA_PAGE_FAULTED: <原因> …; reported as completed instead`。正常路径不出现。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只报连续完成的最大 fence | VidSch 要求节点 0 的完成值单调 | 谁先完成就报谁 | `driver/submit.c` 的 `RkgRetireAdvanceLocked` |
| 页错误上报与完成上报共用一个最后上报值 | 系统按 `FaultedFenceId` 抬节点完成值。只要两者各算一套，页错误被杀之后更早提交的组一完成就报出更小的编号，系统判 `0x119` 子类型 1 | 完成上报只跟完成上报比 | 系统反汇编 `dxgmms2!VidSchiVerifyDriverReportedFenceId`；开发板实测 `0x119` 子类型 1（`Arg2` 1874774、`Arg3` 1874775） |
| 被抢占保留的肇事项按重提交的新号上报 | 原号已随抢占应答移出系统的硬件队列，报原号是 `0x119` 子类型 1；抬到最后完成值会被系统忽略 | 当场按原号报；抬到已报的最大号 | 系统反汇编 `dxgmms2!VidSchiProcessIsrPreemptedPacket`、`VidSchiProcessIsrCompletedPacket`，见[调度、提交与完成 › 页错误上报](../../../external/dxgkrnl/scheduling.md#页错误上报) |
| 作业不建内部 fence | monitored fence 由 dxgkrnl 推进；提交完成由退役表上报 `DMA_COMPLETED`；依赖由 VidSch 在提交前解决 | 每个作业建 `Done` 再转报 | 维护者决定 |
| 带错完成也按完成上报 | 节点必须继续前进，错误只进日志 | 不报错误的 fence | `RkgRetireAdvanceLocked` |
