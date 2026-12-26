# 抢占的设计

## 1. 入口与分流

- `RkgDxgkPreemptCommand` 遇到 `hAdapter` 或 `pPreemptCommand` 为空时返回 `STATUS_INVALID_PARAMETER`。
- 按节点序分派（`driver/wddmif.h` 的纯函数 `RkgPreemptRoute`）：节点 0 走下面的 3D 路径；上报给系统的视频节点（1 = vdec0，2 = AV1）交 `driver/vid_mcore.c` 的 `RkgVidPreempt`，在该引擎当前作业结束时应答，见[视频作业 › 抢占](../../../video/engine/jobs/design.md#抢占)；节点序不小于上报给系统的节点数时返回 `STATUS_INVALID_PARAMETER`，第一次写出节点序与节点数。抢占应答的载荷属于请求所在的节点 `[SDK: shared/d3dkmddi.h:1015-1020]`，节点 2 的请求不进 3D 的调度线程。
- 三种节点完成通知（`DMA_COMPLETED`、`DMA_PREEMPTED`、`DMA_PAGE_FAULTED`）只经 `driver/report.c` 的每节点上报器 `RkgReportCompleted`、`RkgReportPreempted`、`RkgReportPageFaulted` 送出：`DMA_PREEMPTED` 的 `LastCompletedFenceId` 由上报器在该节点的上报锁内取该节点的最后上报值。
- 引擎有调度线程且状态不是 `OFF` 时，DDI 只做一件事：调 `RkgSchedPreemptRequest` 记请求，然后写日志、返回成功。`RkgSchedPreemptRequest` 在 `RetireLock` 下成组记 `PreemptReqGen`（= 当前 `PreemptGen`）、`PreemptFenceId` 并置 `PreemptReq`，放锁后计 `WStat.PreemptReq`、唤醒调度线程。
- 单引擎复位清表时 `PreemptGen` 加一，并撤掉等待中与未取走的抢占。请求带的是复位前的代数，取请求处会丢弃它并写一行日志；复位之后的新请求带的就是新代数，能正常取走。
- 这条路径只取 `EvtLock` 自旋锁和 `KeSetEvent`，可在 DISPATCH 调用。
- 引擎没有调度线程或在 `OFF` 时，节点上不可能有未完成包 `[推断]`。DDI 在 `RetireLock` 下经上报器当场报 `DMA_PREEMPTED`，`LastCompletedFenceId` 取节点 0 的当前已报值。
- 调度线程在推入作业之前调 `RkgSchedPreemptTake`（第 2 节）。
- 引擎已判死或正在 TDR 时，调度线程跳过该轮，不收抢占请求。
- 等 TDR Restart 时由 `RkgRetireTdrRestart` 撤掉等待中的抢占。

## 2. 切表与挂起

抢占只有一条路径（`RkgSchedPreemptTake`，`driver/submit.c`）。应答的含义是 `LastCompletedFenceId` 之后的包已被抢占、不在硬件上执行 `[SDK: shared/d3dkmddi.h:1017]`，系统要求驱动向 GPU 请求中途抢占 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-preemption.md:62]`。因此被切下的包仍在执行时，驱动先让它们所在的组离槽，再应答。

### 2.1 取请求

- 在 `RetireLock` 下成组取走 `PreemptReq`、`PreemptFenceId` 与 `PreemptReqGen`：号与代数属于同一次请求。置 `PreemptWaiting` 时把取走的号记进 `PreemptWaitFenceId`，`DMA_PREEMPTED` 报这个值；等组离槽期间到达的新请求只改请求一侧的三项，不改已在等的应答：它被取走时前一次已应答的，另报一次；前一次还在等的，两次合并成一条应答、报后取走的号（日志 `preempt: request <F> arrived while an earlier one was still waiting`）。请求带的代数不等于当前 `PreemptGen` 时丢掉请求并写日志（请求的 fence、`PreemptGen` 的当前值与请求值）。
- 取 `HwGate` 共享与 `SchedLock` 后再核一次代数，变了就放锁、丢掉请求。
- 引擎 `READY`、硬件可用且未判死时先收一次完成，做完的作业按完成上报，不必保留（不放进 `HeldList`）。

### 2.2 切退役表

- 取 `RetireLock`，推进一次完成上报：只报连续完成的段。表里剩下的项全部摘出，一项不撤回。
- 摘出的项从尾往头落位。每项插到目标链表头，因此每个链表都是本次切下的项在前、在这之前保留的项在后，各自保持原序。
- 真分页包放进 `Eng->HeldPaging`，置 `Held`，计 `held_paging`。
- 普通提交按"弱指针 + 组编号"找组，避免组已释放或地址复用。组已销毁或不能再收活时，项直接丢弃，不报 fence。例外：组被判死而没销毁、这一项带页错误时照样保留（`RkgPfCutHold`，`driver/pfplan.h`），故障等重提交的新号上报，见[完成上报与栅栏 › 节点 0 的页错误上报](../fences/design.md#kmd-sch-fence-pf-节点-0-的页错误上报)。
- 其余项放进组的 `HeldList`，置 `Held` 并加 `HeldCount`。每项按 `Remaining`、`Started` 计入已完成、部分执行或未开始三类。

### 2.3 挂起仍在执行被切下包的组

- 在槽、`ACTIVE` 的 WDDM 组，未完成的作业里有被切下的包（`RkgGroupHeldInFlight`）时，判定 `RkgPreemptSuspendWanted`（`driver/preemptplan.h`）要求挂起。没有被切下的包仍在执行的组不停：系统知道它在执行。
- 对这样的组在槽的挂起请求记录上置 `RKG_SUSP_PREEMPT`：SUSPEND 尚未发出时先过挂起门（`RkgGroupSuspendGateLocked`，原因 `RKG_RG_CAUSE_PREEMPT`）再发；换出、系统挂起已发出时只并入。发出即返回，不等确认。记录与推进规则见[槽位调度的设计](../slot-scheduling/design.md#suspend-序列与挂起请求记录)。
- 组刚回复过 TILER_OOM 时 SUSPEND 先暂缓（等固件确认带回复的 CS 门铃；回 0 块之后另等这个 CS 再报 TILER_OOM 或作业完成；最长 100 ms），调度线程逐轮重判后发出，`DMA_PREEMPTED` 照样等它离槽。规则见[槽位调度的设计](../slot-scheduling/design.md)的"tiler OOM 回复前后的挂起暂缓"。
- 预留区不可达的组不能挂起（挂起时固件把 CS 现场写回预留区，不可达时写回是页错误），留在槽上执行到完成；挂起门写出原因行，应答不等它。
- 带 `RKG_SUSP_PREEMPT` 位的请求数记在 `Eng->PreemptSuspWaits`：记录上第一次出现这个位时加一（`RkgSuspRequestPlan`，再来的抢占只并入），清记录时减一（`RkgSuspClearWaitDelta`）。清记录只在解绑里做，组确认离槽、挂起时发现 CS 故障而终止、升级为终止、复位清槽都经过解绑，加减因此成对；`TERMINATE` 也不确认、组留在槽上时记录与计数保留到复位解绑。
- 已经离槽、未完成的作业冻结在挂起缓冲里的组置 `MidHeld`，计 `mid_suspend`。
- 一处读数口径（rtperf 片的读数）：硬件调度下 8x8 构建的第一遍中位只高约 105 µs、min 只高 9.6 µs（+0.8%），
  是少数样本被拖慢而不是整组抬高；64x64 的 min 高 138 µs（≈18 次派发 × 7.5 µs），支持"每派发固定开销"。
  判读这两档时不要把两种情况混成"第一遍整组抬高"。
- 抢占确认离槽时记下原槽（`RKG_GROUP.KeepSlot`）：VidSch 的重提交九成马上回来，回原槽意味着固件优先级与门铃号不变，
  恢复只需一次 RESUME ack（计 `slot_kept`）。这一趟也不写固件优先级重排（计 `reorder_skip`）：回槽那次绑槽自带的
  全量重排会把它写回来，省掉的是离槽这一趟往返（回程的 RESUME ack 照付）。留在槽上的组沿用陈旧但唯一的值，相对次序与抢占能力不变。
  `SUSPENDED ⇒ 不在槽` 的不变式没动，原槽只是"优先取回"的偏好：组没回来时槽仍可给别人（`RkgOomDropPickSlot`
  在所有空槽都被预留时照样取空槽），等槽组不会因此饿死。
- 引擎不可用时（不在 `READY`、硬件不可用、已判死）不发 SUSPEND：组不在执行，或即将由复位终止。

### 2.4 作业的位置

- 已上环的作业留在各队列未完成表 `InFlight`。组挂起之后现场冻在挂起缓冲里；挂起确认之前做完的作业从未完成表移除，所属提交的 fence 等认领时再报。
- 没上环的作业留在待发表。推入时遇到 `Held` 的作业就停，后面的也不越过。
- 挂起请求在途的组，新提交只入队、不推环；抢占请求未处理完时，新提交只入队，不就地推入。

### 2.5 应答之后的分页包

应答时被切下包的组都已离槽：确认离槽，或挂起时发现 CS 故障而终止（第 3 节）。随后系统执行分页包，改被抢占的包所属进程的页表，或在 CPU 上读写显存内容，这时没有"被抢占而仍在执行"的组，分页记录执行前不再另行挂起。

- 预留区不可达的组不能挂起（2.3 节），留在槽上执行到完成，与分页包并行；分页记录执行前同样不能挂起它。
- 被扣着的组离槽之后，绑槽步骤不放它回槽（`RkgGroupHeldBlocked`），等重提交认领后 RESUME（第 4 节）。

## 3. 应答

- 发出请求之后在 `RetireLock` 下置 `PreemptWaiting`、记下这次请求的代数（`PreemptWaitGen`），再推进一次完成上报。
- `RkgRetireAdvanceLocked` 每次推进都按 `RkgPreemptAnswerReady` 判：有等待中的抢占、退役表已空、`PreemptSuspWaits` 为 0 时报 `DMA_PREEMPTED`，`LastCompletedFenceId` 由节点 0 的上报器取最后上报的完成值。
- 不用挂起任何组时当场应答；要挂起时由调度线程在组离槽那一轮末尾的退役表推进报出。
- 带抢占位的挂起请求等确认到两个截止时刻的晚者（`RkgSuspPreemptAnswerUs`）：请求之后 900 ms（`RKG_PREEMPT_ANSWER_LIMIT_US`），与节点 0 上次报出完成或抢占完成之后 1.7 s（`RKG_PREEMPT_PROGRESS_LIMIT_US`，进展时刻记在 `GPU_DEVICE.Node0ProgressAt`）。系统判超时看节点的进展标记，标记 `TdrDelay`（2 s）不变才复位：轮转抢占紧跟在进展之后，窗口约 2 s；节点已无进展时发出的超时抢占约 1 s 后复位，仍按 900 ms。两个时刻都过了仍未确认时终止该 CSG，暂停节点的完成与抢占上报，由 VidSch 超时恢复；已扣下的提交仍在系统的硬件队列里。开发板实测的正常确认时长为 41226～255245 µs，cts-rtp 的深递归光追在 4 个进程轮转时成功的确认最长 828 ms。请求因 tiler OOM 暂缓过时，900 ms 一份扣掉暂缓的时长（`RkgSuspPreemptLimitAfterHold`），系统的抢占窗口从请求到达算起。
- 同时到达的多个请求只报一次 `DMA_PREEMPTED`，用最新的请求号。
- 日志：`preempt: request <F>: held <p> partial / <n> not started / <d> already done / <g> paging, <x> dropped; <s> group(s) asked to suspend, <k> kept running (reservation not linked); DMA_PREEMPTED goes out when they are off their slots`，随后 `preempt: DMA_PREEMPTED preemption fence <F>, last completed <L>`。

## 4. 重提交与认领

- `RkgWddmSubmit` 在 `Resubmission` 且认领成功时直接返回成功。
- 内容的散列是 FNV-1a 64，输入为各子队列的队列号、流地址、流长度、`LatestFlush`，再加队列数。
- 认领只比组 `HeldList` 的头一项，因为 VidSch 按上下文原序重提交。
- 散列对上时：摘出该项，`Held` 清除，作业改记新 fence id。
- 该项换上新 fence id 回到退役表尾，`LastSubmittedFenceId` 只前进。
- 不建新作业，不重写环，已执行的作业不再执行。
- 早已完成的项当场按序报完成，计 `mid_skip`。
- 认领后推进退役表并唤醒调度线程。调度线程让不再被保留的组回槽，并推入待发作业。
- 散列对不上时放弃组里全部保留项，本次按新包处理。
- 组里没有保留项时也按新包处理，并记一条 `W`。
- 不带 `Resubmission` 的新包到来时，组里还有保留项就全部放弃。
- 放弃的项不报 fence。作业正常执行完或随组终止带错完成。放弃的保留项里有带页错误的项时，第一份故障改记到组上（`RKG_GROUP.PfNext`），由本次提交接过，按本次的号上报。
- 被判死而没销毁的组（页错误杀组之后）同样认领：保留项换上新号进退役表，作业已带错完成，不再执行；带页错误的项到表头时按新号报 `DMA_PAGE_FAULTED`。原因与规则见[完成上报与栅栏 › 节点 0 的页错误上报](../fences/design.md#kmd-sch-fence-pf-节点-0-的页错误上报)。
- 认领到的保留项自己没带故障、组上记着给下一次提交的页错误（`PfNext`）时，由这一项接过，按认领的新号上报。
- 分页包经另一条路径：执行前调 `RkgRetirePagingResubmit`。
- 带 `Resubmission` 且有保留的分页包时，认领头一项，不再执行，并以新 fence 登记完成。
- 不带 `Resubmission` 的新分页包到来时，保留的分页包全部放弃。
- 已执行的分页包不能重放，重放会盖掉切点之后其他包已写的结果。

## 5. 恢复

- `RkgGroupHeldBlocked` 判断一个组的活是否全是保留项：作业全属保留项，且待发表头也是保留项。
- 处于这种状态的组，`RkgSchedBindWaitingLocked` 不绑槽。
- 认领到最早一项后，该组不再被挡，调度线程绑槽并走 RESUME。
- RESUME 成功时清 `MidHeld`，计 `mid_resume`。
- 离槽时 CS 槽置 STOP，队列保存剩余的超时时间；RESUME 回槽后从剩余时间接着算，离槽的时长不计入 `JobTimeoutMs`（规则见第 7 节）。

## 6. 收尾

- 组终止时，保留项随组作废，`MidHeld` 的组计 `mid_abandon`。例外：组没销毁、保留项里有带页错误的项时整表留着，等重提交认领（`RkgPfHeldKeep`）；上下文销毁、整卡复位、引擎停止与冷重装时再放掉，带页错误的每项写一行 `released without DMA_PAGE_FAULTED`，写明上下文、原号、故障地址与原因。
- 复位前，不在槽但 `HeldCount != 0` 的组计入 groups lost。
- 分类标签：`held-mid-packet` 表示作业冻在挂起缓冲里，`held-unstarted` 表示只保留着未开始的提交。
- 汇总行分别报在槽组数量和带保留工作的不在槽组数量。
- TDR Restart 把 `LastCompletedFenceId` 推进到 `LastSubmittedFenceId`，清退役表，撤掉等待中的抢占。
- 单引擎复位清表撤掉等待中的抢占与未取走的请求，并让 `PreemptGen` 加一。
- 报 `DMA_PREEMPTED` 之前核 `PreemptWaitGen` 与 `PreemptGen`。不等就清 `PreemptWaiting`、计 `PreemptDropped` 并写日志，这次不报。
- TDR Restart 同时清空 `HeldPaging`，每项计一次 `mid_drop`。
- D3 或引擎停止时，不在槽的组置 `TERMINATED`，终止后处理丢弃保留项。

## 7. 锁、IRQL 与执行线程

- 锁序：`HwGate`(L2) → `SchedLock`(L5) → `RetireLock`（最低层自旋锁）。
- `SchedLock` 是 KMUTEX。它保护槽表、组状态、队列 FIFO、未完成表、环与 CSG/CS 接口区。
- `RetireLock` 保护节点 0 的退役表与三种中断上报。持它时只拿每节点的上报锁 `Dev->ReportLock[节点序]`；上报锁是最低层的锁，持它时只经同步例程上报。
- `PreemptCommand` 在 DISPATCH 或更低 IRQL 执行。它只做原子操作和 `KeSetEvent`。
- 调度线程是系统线程，在 PASSIVE 运行。抢占的切退役表、发挂起请求与上报在这里做。
- 挂起请求不持锁等待：发出即返回，调度线程每轮在 `SchedLock` 下推进。在途时调度线程至少每 2 ms 一轮，ack 到达也会触发 JOB 中断叫醒它。
- 挂起在途时别的路径仍然进入 `SchedLock`：完成扫描、CSG 事件处理、作业超时、绑槽与推入。在途的槽不写 `ENDPOINT_CONFIG` 与 `STATUS_UPDATE`，不被换出另选，组的新作业不推环（判据 `RkgSuspInFlight`，`driver/suspack.h`）。
- 离槽的时长不计入作业超时：离槽时（`RkgCsSlotResetLocked`）保存队列剩余的超时时间，回槽（`RkgCsSlotProgLocked`）从剩余时间接着算，见[故障检测 › 队列与作业超时](../../recovery/fault-detection/design.md#3-队列与作业超时)。挂起请求在途的时长（SUSPEND 已发出、固件还没有确认）同样不计入，累计上限一份 `JobTimeoutMs`。
- TDR 复位在 `ResetFromTimeout` 内持 `HwGate` 独占，调度线程在取门处等它返回；复位先把在槽组终止并解绑，等确认的组因此不会挡住复位。
- 挂起失败后的致命错误收尾在同一把 `SchedLock` 下做：读 CS 事件、应答、发 TERMINATE、收尾都不新拿锁，也不在 DIRQL 下等待。
- 认领与提交的顺序都是 `HwGate` 共享 → `SchedLock` → `RetireLock`。
- `DMA_PREEMPTED` 与 `DMA_COMPLETED` 在同一把 `RetireLock` 下上报，先报完成、后报抢占。
- 上报经同步例程调 `DxgkCbNotifyInterrupt`，随后 `DxgkCbQueueDpc`。

## 8. 挂起等待与 CS 致命错误

挂起请求发出之后，调度线程每轮读一次确认与 CS 事件位，判定在纯函数 `RkgErSuspendPlan`（`driver/engreset_calc.c`）里：

| 条件 | 结果 | 做什么 |
|---|---|---|
| 有 CS 致命错误或故障，且组还在槽上（`ACTIVE`）或挂起已确认（`SUSPENDED`） | `RKG_ER_SUSPEND_FATAL` | 应答 CS 事件（固件在事件没应答时不处理 CSG 状态请求），再按杀组路径终止这个 CSG；组的包带错完成；组离槽后按发起方收尾，抢占照样应答，不判引擎死 |
| 整卡 TDR 在进行，或引擎已判死 | `RKG_ER_SUSPEND_RESET` | 不再推进；复位清槽时清记录 |
| 没有故障、挂起已确认 | `RKG_ER_SUSPEND_OK` | 收残留事件、解绑、离槽，按发起方收尾 |
| 没有故障、挂起没确认、没到上限 | `RKG_ER_SUSPEND_WAIT` | 下一轮再查 |
| 没有故障、挂起没确认、到上限 | `RKG_ER_SUSPEND_ESCALATE` | 照 `panthor_sched_suspend` 终止这个 CSG（升级前仍能运行的组标为连带）；TERMINATE 也不确认时杀组路径排复位、组留槽 `[参考: linux/panthor/panthor_sched.c:2849-2902]` |

- 上限：固件确认上限 4100 ms（kbase 等 CSG 挂起用的 `csg_suspend_timeout_ms`：固件 4000 ms 加主机余量 100 ms，`driver/suspack.h`）；带抢占位的请求取它与 900 ms 回报期限的小者。
- 判据是 CS 的 req/ack 事件位（`CSF_CS_FATAL`、`CSF_CS_FAULT`），与中断收尾同一判法。CS 输出的 `Fatal` / `Fault` 字段不单独参与判定：它可能是上一次的旧值，单独看会把好组判成致命错误。
- CSG 的 `cs_irq` 位也不参与判定：它同时承载 `TILER_OOM` 等可恢复事件。
- 挂起已确认、同时有致命错误时组已离槽，终止只做簿记（与单引擎复位里"已挂起的受害组只做簿记"同口径）。
- 日志：`W sched: CSG <n> suspend ended (group <G>, <status> acked <mask> state <s>, <us> us) with a pending fatal error|fault on CS <c> (exception <e> data <d> info <i>): fatal finish this CSG only, treat it as yielded`。随后的 `W sched: CS_FATAL …` 与 `I sched: group <G> killed …` 给出既有细节。
- 异常类型 0x41（`CS_UNRECOVERABLE`）仍由事件处理排整卡复位；挂起推进随后看到引擎判死，走等 TDR 那条路。
- 单 CSG 的 TERMINATE 在事件已应答后能确认：开发板实测，`CS_FATAL` 行之后 116 µs 就杀掉了这个组，没有超时行。
- 主机单测在 `test/hosttest_core.c` 的 H14 组（挂起没确认加致命错误、开发板实测 0xC00000B5、acked 0、state 1、exception 0x4a、114238 µs 没确认继续等、到上限升级）与 `mid-suspend-wait` 组（开发板实测的 41226、80995、105883、111489、147442、255245 µs 都不判引擎无响应；到上限与回报期限升级；TDR 与判死交给复位）。

复现手段：`kmtsmoke -FatalPreempt`（`tools/kmtsmoke.c`）。

- 上下文 0 交一条自调用 `CALL` 流：`MOV48 r92:r93,<本流地址>`、`MOV32 r94,24`、`CALL r92:r93,r94`。`CALL` 的目标就是流首，每层再 `CALL` 一次，调用栈溢出，异常 0x4a。
- 上下文 1 先交 4 个"等放行字"的包：第一个占住 GPU，其余排在 VidSch 里，VidSch 因此要对当前组发抢占请求。
- 交完肇事流后观察 3 s：覆盖 VidSch 的量子、100 ms 挂起超时、`TdrDelay` 2 s 与随后的整卡复位。然后写放行字、收完竞争组的包，再提交一条正常流，证明这个组还能用。
- 判据不在工具末行。看驱动日志里本组的 `CS_FATAL` 是否紧挨着 `CSG n suspend ended ... with a pending fatal error`。工具只打事实行 `SMOKE-44`：`fatal_stream`、`fatal_blocker_submit`、`fatal_blocker_start`、`fatal_submit`、`fatal_window`、`fatal_ddi`、`fatal_drain`、`fatal_post`、`fatal_release`、`fatal_summary`。
- 末行：设备与竞争组都还在记 `RESULT PASS`；设备已丢记 `RESULT INFO`。退出码 0（工具自身出错才是 1）。
- 用法、输出行与板上命令见 [内核测试工具 › 致命错误遇到挂起（-FatalPreempt）](../../../testing/board/kmt-tools/README.md#致命错误遇到挂起（-FatalPreempt）)。

## 9. 已知限制

- 长任务测试用命令流循环。着色器任务的挂起只经日常桌面与浏览器覆盖，没有专门的板上判据。
- 假设 VidSch 对每个上下文按原序重提交，且重提交先于该上下文的新包。不成立时会放弃保留项，可能重复执行。
- 同一组有多个已上环的保留项时，认领到最早一项就 RESUME，后面的项会在自己的重提交到来前跟着执行。
- 应答要等被切下包的组离槽：开发板实测着色器任务的确认要 41～255 ms，深递归光追的单个工作组可到 0.8 s 以上，这段时间系统不能提交抢占者的包。过了回报期限（见第 3 节，最长为进展之后 1.7 s）的组被升级为终止，丢掉这个组的包。单个工作组超过系统的 `TdrDelay` 时无法在期限内离槽，只能由应用拆小工作量或调大 `TdrDelay`。
- 预留区不可达的组不挂起，留在槽上执行。分页记录改写它的地址空间时它可能访问到已解除的映射，由页错误路径处理。
- 复位时被挂起的停止响应的组在诊断接口里仍标为"无辜"。这只影响诊断 Escape 的组状态。
- 分页包被抢占后的重提交路径没有被 `-LongMs` 覆盖，测试期间没有分页包。
- 挂起在途时终止这个组（销毁上下文、进程退出、页错误杀组）仍对同一个槽发 `TERMINATE` 并等 100 ms，与升级为终止是同一条路。
- 抢占应答时机的主机用例在 `preempt answer after the suspend`，挂起记录判据与上限换算在 `suspend request record`；调度线程与分页执行线程的交错靠开发板判据。

## 10. 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 切下没完成的包等重提交认领 | 长包被抢占后经重提交接着算完成。别的上下文持续提交、调度抢占不断推进进展标记时，长包不会因自身时长被判停止响应；节点上只有这一个包时仍按 `TdrDelay` 复位，见[系统侧的复位条件](#11.%20系统侧的复位条件) | 只撤未上环的包，长任务只能等 TDR | 维护者决定 |
| 抢占只有一条路径：对仍在执行被切下包的组发 SUSPEND，组离槽后才应答 | `DmaPreempted.LastCompletedFenceId` 的含义是之后的包已被抢占、不在执行；系统要求向 GPU 请求中途抢占。应答之后包仍在执行时，分页包与调度决定都建立在错误的前提上 | 应答时不挂起、只在分页记录执行前补挂起；保留注册表开关回到"只撤未上环的包"的路径 | `[SDK: shared/d3dkmddi.h:1017]`、`[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-preemption.md:62]` |
| 报告图元边界与 dispatch 边界（200） | 固件在命令流指令之间挂起，DMA 缓冲可在 draw 与 dispatch 之间切开 | 报三角形或线程组档：本板未验证 | `driver/qai.c`、`[推断]` |
| 用组内原序加内容散列认领重提交 | 头文件没定义重提交 fence 号与原包的关系 | 按 fence 号认原包 | 维护者决定 |
| 保留项保留原作业，只换 fence id | 作业的现场在挂起缓冲里，重建作业会丢现场 | 作废后按新包重建 | 维护者决定 |
| 已执行的分页包记在 `HeldPaging`，重提交时不执行 | 重放会盖掉切点之后其他包已写的结果 | 按原记录重放 | 维护者决定 |
| 挂起请求一律异步，固件确认上限按 kbase 换算，到上限升级为终止这个 CSG | 固件对着色器任务要 41～255 ms 才确认，100 ms 就判死会误判并丢掉整卡；参考的做法是挂起超时只终止这一个组 | 一律判引擎死；一直持锁等到确认 | 开发板实测、`[参考: linux/panthor/panthor_sched.c:2849-2902]` |
| 抢占的挂起确认期限取请求后 900 ms 与节点进展后 1.7 s 的晚者，到期终止并交系统复位 | 固件能确认 `TERMINATE` 时可释放槽；保留系统队列中的提交，供系统标记受影响设备。只按请求算 900 ms 时，cts-rtp 上 5 次升级有 4 次仍在请求后 2.17～2.29 s 复位，提前终止丢掉了本来能跑完的组 | 当场应答，系统会把已丢的包重新提交；只按请求算 900 ms | [故障检测的设计](../../recovery/fault-detection/design.md#3.5%20软件调度的挂起超时) |
| 挂起失败但有待处理的 CS 致命错误或故障时，终止这个 CSG 而不判引擎死 | 出错的组不能继续运行；固件对 CSG 的 TERMINATE 能确认，同一块板上别的组正常完成。判整卡会把旁观者的设备一起丢掉 | 一律判引擎死、等整卡复位；等固件确认这个 SUSPEND | 开发板实测 |
| 分页记录执行前不另行挂起组 | 应答要等被切下包的组都离槽（确认或有 CS 故障时终止），应答之后没有被抢占而仍在执行的组；挂起不了的组（预留区不可达）分页前同样挂起不了 | 分页记录执行前再挂起受影响、被抢占而仍在执行的组 | 本节第 2.3 与第 3 节 |
| 挂起请求在途的时长不计入作业超时，累计加回量以一份超时为限 | 这段时间里固件在停这个组，命令流不前进；上限保证没有进展的队列在槽上最多两份超时就到期 | 计入（panthor 的口径：开发板上一个组每个周期能运行 0.5 ms、挂起在途 62 ms，5 s 后被终止）；不设上限（接连的挂起可以把判定无限推后） | 开发板实测 |
| 多个抢占请求合并报一次 | VidSch 只等一个 `DMA_PREEMPTED`，报最新请求号即可 | 每个请求各报一次 | 维护者决定 |
| Blt 呈现记录与普通记录一样应答中途挂起，恢复时不重写环 | 记录里没有挂起之后不能接着执行的步骤；开发板上记录不完成的原因在记录本身（命令流没有申请计算资源），不在挂起与恢复，见第 12 节 | 这类记录在记录边界才应答（记录不完成时应答要等到 900 ms 回报期限、终止这个组）；恢复时重写环（重复执行已执行的指令，且不能让记录完成） | 开发板实测、第 12 节 |

## 11. 系统侧的复位条件

抢占请求有两个来源，驱动无法区分，两个来源的应答方式相同。

| 来源 | 触发条件 | 驱动应答之后 |
|---|---|---|
| 调度抢占 | 有别的上下文要用这个节点，`VidSchiCheckPreemptionTargetTimeout` 检查的每节点截止时间到点 | 完成上报与这次 `DMA_PREEMPTED` 都推进节点的进展标记，超时计时从此刻重新开始 |
| 超时恢复的第一步 | 节点在 `TdrDelay` 内没有进展 | 系统等抢占完成（最多约 1 s）后再复位节点，与抢占成功与否无关 |

- 系统在进入超时恢复之前先发一次抢占，微软文档写"Guarantees that preemption requests are sent to the GPU before it initiates a Timeout Detection and Recovery (TDR) process" `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/gpu-preemption]`。先抢占是为了取得干净的切点，使 `LastAbortedFenceId` 之前的提交都不再执行。
- 表中约 1 s 是系统发出抢占后等驱动报 `DMA_PREEMPTED` 的上限（[调度、提交与完成](../../../external/dxgkrnl/scheduling.md)）`[推断]`。本例从抢占到 `ResetEngine` 是 172 ms，其中报 `DMA_PREEMPTED` 用了 63 ms。`QueryDependentEngineGroup` 页的 500 ms 属于另一阶段：系统在复位流程里等驱动完成全部依赖节点的抢占 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_querydependentenginegroup]`，两者不要混用。
- 入参是 `PreemptionFenceId`、`NodeOrdinal`、`EngineOrdinal` 与 `Flags` 四个字段 `[SDK: d3dkmddi.h:4409-4412]`，都不含来源信息：`DXGK_PREEMPTCOMMANDFLAGS` 的 32 位全为保留 `[SDK: d3dkmddi.h:4393-4403]`。因此驱动无法区分两个来源，也不应对两个来源作不同处理。
- 因此 `DMA_PREEMPTED` 只对调度抢占起取消超时的作用。超时恢复里的那次抢占报得再快，复位仍然继续。
- 开发板实测：提交 fence 6899 之后 2.023 s 系统调 `QueryDependentEngineGroup`，84 µs 后调 `PreemptCommand`，398 µs 后调 `CollectDbgInfo`，原因 `0x141`（`VIDEO_ENGINE_TIMEOUT_DETECTED` `[SDK: bugcodes.h:3241]`）。准备复位与采集诊断信息的两个调用与抢占落在同一毫秒内。微软文档写"The GPU scheduler calls DxgkDdiQueryDependentEngineGroup every time it calls DxgkDdiResetEngine." `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_querydependentenginegroup]`，即系统在准备复位时才查询依赖节点，说明复位在发出抢占时已经决定。驱动在 63 ms 后报 `DMA_PREEMPTED`（挂起确认 54811 µs），系统 109 ms 后调 `ResetEngine`，本驱动的 `ResetEngine` 在 66 µs 内返回。
- 这 109 ms 全部在系统侧，用于排空排队中的 DPC、取硬件队列与 fence 的快照、由复位线程调 DDI 等步骤；各占多少未逐条核实 `[推断]`。
- 复位时 `LastAbortedFenceId` 取最后提交的 fence，该范围内的组按肇事组终止，组的保留项随之丢弃，系统不重提交。规则见[单引擎复位](../../../external/dxgkrnl/tdr.md#单引擎复位)。
- 上报的粒度不引起这类复位。`PreemptionCaps` 的两个值说明驱动能停在哪里，系统据此安排抢占时机；更细的粒度改善的是别的上下文的等待时间 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/gpu-preemption]`。本驱动报的 200（dispatch 边界）没有超出固件的能力：最坏情况下固件要等当前的 dispatch 执行完才停，停点仍在两条指令之间。开发板上命令流循环（不运行着色器）的挂起确认在 448 µs 以内；着色器任务的确认要 41～111 ms，说明固件要等正在执行的任务到达可停点。这次计算包的确认是 54811 µs，与固件在 dispatch 边界停下相符；停点是否更细未验证，因此不报 300 `[推断]`。开发板实测。
- 上报的字段合规，见[上报字段](reference.md#上报字段)。`PreemptionFenceId` 是系统传入的抢占请求号（`[SDK: d3dkmddi.h:1016]` 写的是 "submission id of preemption request"），`LastCompletedFenceId` 是抢占前最后上报的完成值（`[SDK: d3dkmddi.h:1017]`）。开发板实测两个值为 83 与 6898，与最后提交的 fence 6899 相邻。
- 结论：一个提交在 GPU 上连续执行超过 `TdrDelay`（缺省 2 s），而这段时间里节点上既没有完成、也没有调度抢占时，系统必定复位节点。限制：驱动侧无法避免。推进节点进展标记的只有完成上报与 `DMA_PREEMPTED`，驱动没有 DDI 能在这段时间里报告进展。
- 使长包不被判超时只有驱动以外的两条路：
  - 提交方拆小派发，使单个提交的 GPU 时间短于 `TdrDelay`。
  - 建上下文时置 `DisableGpuTimeout`（`[SDK: d3dukmdt.h:682]`，位值 0x4；D3D12 的对应物是按队列的 `D3D12_COMMAND_QUEUE_FLAG_DISABLE_GPU_TIMEOUT`）。置位后系统改为调 `QueryEngineStatus` 判断进展、不直接复位 `[推断]`；`QueryEngineStatus` 返回无响应时系统仍会复位。该位由 D3D 用户态驱动在 `CreateContext` 时传入；本项目的 Vulkan 用户态驱动建上下文时把 `Flags.Value` 置 0（`pan_wddm_kmod_group_create`，`mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_kmod_submit.c`），即不置这一位。本板未验证。
- 对照一：同一条 `kmtsmoke -LongMs 6000` 的命令流长包连续运行 9029 ms 而不复位，原因是第二个上下文持续压这个节点，调度抢占不断推进进展标记。开发板实测。
- 对照二：另一轮同一条命令的长包运行 9143 ms，9 s 里 `preempt 430`、`mid_suspend 292`，平均每 21 ms 一次调度抢占，进展标记一直被推进。开发板实测。
- benchncnn 一轮的 `preempt` 计数从 83 增到 92，期间 9 次调度抢占都报完成、没有复位；llama.cpp 那一轮的第 83 次是超时恢复自己发出的抢占，两轮不是同一计数区间。开发板实测。
- 同一块板上挂死的任务在桌面静止时 2234 ms 判超时、桌面有活动时 10015 ms 不判，差别同样在于有没有调度抢占。开发板实测。

## 12. Blt 呈现记录与中途挂起

Blt 呈现记录是 `DxgkDdiPresent` 在普通上下文的 DMA 缓冲里写的作业（参数块、一条 `REQ_RESOURCE`、每个子矩形四条指令，`CALL` 用户态登记的拷贝模板流），见 [Blt 呈现 › 每帧 GPU 拷贝路线](../../../display/present/blt-present/design.md#DSP-PRES-BLT-GPU%20每帧%20GPU%20拷贝路线)。它在抢占、挂起与重提交上与普通渲染记录经过同一条路径：`RkgPreemptSuspendWanted` 不按记录类别区分，挂起之后组从停下的地方继续，认领时不重写环。

### 12.1 挂起之后能否接着执行

逐项对照记录的写入点与认领条件（`RkgWddmReclaim`）：

| 记录里的内容 | 挂起之后 | 依据 |
|---|---|---|
| 参数块与指令区 | 在这次 Present 的 DMA 缓冲里。包被抢占后系统按原序重提交同一个 DMA 缓冲（日志里重提交的 `dma va` 与原包相同），内容不变，认领时内容散列对得上 | `RkgSubSig` 的散列；开发板实测每次 `takes over held fence` |
| 环序言（`MOV48`、`MOV32`、`CALL`，`CALL` 返回后 `SYNC_ADD64` 写本队列的同步对象） | 与普通记录相同。完成信号写在队列的同步对象上，不依赖环位置，也不依赖 CPU 在提交时写的一次性状态 | `driver/jobseq.c` 的 `JsPrepare` |
| 内核写的 `MOV48`（参数块地址、模板流地址）、`MOV32`（模板流长度）与 `CALL` | 寄存器与 `CALL` 的返回位置属于命令流现场，挂起时由固件写进挂起缓冲，恢复时取回；普通记录的环序言同样依赖这一点 | 第 2.3、5 节 |
| 拷贝模板流（装载参数块的三个字、`RUN_COMPUTE`、等端点、写回缓存） | 不等内核写的同步对象，不读 CPU 一侧的一次性状态 | 用户态的模板流构造（`pan_present_kit_cs.h`） |
| 硬件调度下 `SignalMonitoredFence` 追加的写值指令 | 只在硬件队列路径上有；软件调度的这类记录不经过它 | `driver/hwq.c` |

结论：记录里没有挂起之后不能接着执行的步骤，"接着执行、不重写环"对这类记录同样成立。

### 12.2 开发板上的现象与原因

- 现象：D3D9On12 的探针（会话 1，`RK_D3D12=1`）每次运行都在第一帧呈现后约 2 s 复位节点。第一条 Blt 呈现记录（`submit … flags 0x2 … (handled as present blt record)`）推环后一直没有完成；之后约每 16 ms 来一次调度抢占，组每次都确认离槽（ack 86～393 µs）、被重提交认领、回槽，日志是一串 `takes over held fence … (partially executed …)`。最后一次回槽之后没有别的上下文提交，系统不再发调度抢占，`TdrDelay` 到期后复位。开发板实测。
- 记录在第一次抢占之前就没有完成：八次运行里，从推环到第一次挂起分别是 2.2、6.0、7.7、11.0、13.2、15.4、17.0、19.0 ms，这段时间组一直在槽上、引擎上几乎没有别的工作；同一进程一次 256×256 的计算派发在 GPU 上只用 108 µs。开发板实测。因此复位不是中途挂起引起的，抢占只是因为这个包执行得太久。
- 日志里的 `partially executed` 只说明作业已经上环（`Started` 在推环时加一），不说明命令流已经执行到哪里。
- 原因：登记拷贝模板的是 PanVK 的 D3D12 用户态驱动，登记的队列是 0 号，即 PanVK 的顶点与分块子队列。这条子队列只申请 IDVS 与分块资源 `[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c:359-370]`；模板流用 `RUN_COMPUTE` 做拷贝，命令流没有申请计算资源时 `RUN_COMPUTE` 一直等待，不报故障。本项目的 PanVK 曾在几何绘制上遇到同一现象：子队列没有申请计算资源时第一次几何绘制就停住。D3D10/11 与 D3D9 用户态驱动（panfrost）每批开头申请全部四种资源 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_csf.c:410-411]`，因此同一条路线在它们的上下文上能完成。
- 处理：内核在指令区开头写一条 `REQ_RESOURCE`，申请计算、分块与 IDVS，见 Blt 呈现的设计。挂起与恢复不改。

### 12.3 为什么不在记录边界应答

- 记录边界应答（`RkgPreemptSuspendWanted` 对这类记录回"等到记录结束"）只在记录里有挂起之后不能接着执行的步骤时才有用；12.1 节查明没有这样的步骤。
- 记录不能完成时，边界应答会让 `DMA_PREEMPTED` 等到 900 ms 的回报期限、把这个组升级为终止，比现在更早丢掉应用的设备，也挡住系统对节点 0 的调度。
- 恢复时重写环会让模板流从头再执行一次已执行的部分；对记录本身不完成的情况也没有帮助。
