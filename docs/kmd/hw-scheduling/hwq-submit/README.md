---
id: KMD-HWS-SUB
title: 硬件队列提交与进度栅栏
paths:
  - driver/hwq.c
  - driver/hwq_exec.c
  - driver/sched_int.h
  - driver/submit.c
  - driver/hwq.h
  - driver/hwq_calc.c
  - driver/ddi.c
  - driver/ddi_submit.c
  - driver/report.c
  - driver/paging.c
  - driver/group.c
  - driver/host_gdi.h
  - driver/render.h
  - driver/rk3588gpu.h
  - test/hosttest_core.c
  - test/hosttest_sched.c
  - test/sched/hosttest_sched.h
  - test/sched/test_susp.c
  - test/sched/test_hwqsub.c
  - test/sched/test_reset.c
  - test/run-sched.ps1
---
# 硬件队列提交与进度栅栏

本模块把系统的硬件队列提交接进现有提交路径。`SubmitCommandToHwQueue` 的 IRQL 不高于 `DISPATCH`：有组的队列把作业挂进该队列的自旋锁待发表，调度线程照现有路径写环、写队列门铃寄存器；无组队列（系统上下文、GDI 空上下文）由 CPU 执行私有命令表或一条 blt/fill 记录。作业退完时，驱动把 64 位进度值原子写到系统提供的内核映射，再报完成中断。

## 职责

- 判定入参：DMA 缓冲的地址对齐与长度、可选私有数据、进度栅栏号与内核 CPU 映射。判定是纯函数，内核与主机单测编同一份（`driver/hwq_calc.c` 的 `RkgHwqSubmitPlan`、`RkgHwqSysSubmitPlanVa`）。
- 提交：在自旋锁下把作业挂进该队列的待发表，再叫醒调度线程。这条路径只用自旋锁与原子操作，不等待、不拿 `KMUTEX` 或 `ERESOURCE`、不分配分页内存。
- 交给调度线程：摘下待发表，按提交顺序挂进该队列的待发链。组不能收活或队列号已拆时当场作废，进度栅栏仍然按序推进（`RkgHwqSubmitRoute`）。
- 推进度栅栏并报完成：作业完成、出错或作废时写值。只按序前进，64 位值用原子写；每一次完成都报 `DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED`（节点 0、引擎 0），值已经到位时只报不写。没有写地址时既不写也不报（`RkgHwqProgressSignal` 回 `FALSE`），驱动映射补建仍失败时这笔提交的栅栏一直不写，见下文日志行表的 `still not mapped` 一行。
- 系统上下文上的队列：由 CPU 执行私有命令表里的分页记录，执行完写进度栅栏并报同一个完成中断。
- GDI 空上下文上的队列：由 CPU 执行至多一条 blt/fill 记录，绝不执行分页命令表；只执行与 `DxgkDdiPresent` 登记逐字节相同的记录。
- 故障上报：硬件队列所在 VM 的页错误报 `DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED`；看门狗判超时报 `DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT`。
- 要作废硬件上下文的组的进度栅栏：`ResetHwEngine` 复位核心的受害组、驱动杀掉并报 `GPU_ENGINE_TIMEOUT` 的组，以及后者在作废之前收到的提交，作业带错退役时不写栅栏，暂扣到 `DxgkCbInvalidateHwContext` 的结果出来，作废成功丢弃、其余补写；作废之前拆队列时补写，整卡复位与重新启动时丢弃。应用在设备移除之前读不到挂死的提交"已完成"，见 [design.md](design.md#要作废硬件上下文的组的进度栅栏)。
- 内核提交的栅栏：`SignalMonitoredFence` 在分页与内核提交的私有命令表末尾追加一条写栅栏记录，并把它登记进驱动自己的登记表；执行线程执行到这条时按记录序号查表，只按登记的地址与值写，查不到或不一致时拒绝。
- 拆除：拆硬件队列或硬件上下文之前，先把这个队列里没有交给调度线程的提交作废。
- 计数：`SubmitCommandToHwQueue` 与 `SignalMonitoredFence` 各占 `Dev->Diag.HwDdi[]` 的一项，进 `stop device: ddi counts` 汇总行。

三种中断都经 `RkgNotifyInterrupt` 发出（`driver/report.c`）。它先经 `DxgkCbSynchronizeExecution` 进与 ISR 互斥的同步例程，再调 `DxgkCbNotifyInterrupt` 与 `DxgkCbQueueDpc`，DPC 末尾调 `DxgkCbNotifyDpc`。驱动不在 DPC 或任意线程里直接调 `NotifyInterrupt`。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 提交入队与作业交接 | `KMD-HWS-SUB-STAGE` | 入参判定、自旋锁待发表、叫醒调度线程、按提交顺序交给待发链、组不能收活时当场作废、拆队列前的作废；写环前的环空间判定（软件调度的作业用同一个判定） | `driver/hwq.c` 的 `RkgDxgkSubmitCommandToHwQueue`、`RkgHwqOwnerGroup`、`RkgHwQFromHandle`；`driver/hwq_calc.c` 的 `RkgHwqSubmitPlan`、`RkgHwqSubReasonName`、`RkgHwqSubmitRoute`、`RkgHwqRingPlan`、`RkgHwqRingJobStart`、`RkgHwqRingPlanName`；`driver/hwq_exec.c` 的 `RkgHwqSubmitToQueue`、`RkgHwqDrainSubmitLocked`、`RkgHwqDrainQueue`；`driver/submit.c` 的 `RkgRingAdmitLocked`、`RkgRingLimitNoteLocked` |
| 无组队列的执行 | `KMD-HWS-SUB-SYS` | 系统上下文的分页命令表、GDI 空上下文的 blt/fill 记录、写地址二选一、按 IRQL 分内联与暂存、`SysRunLock` 串行化 | `driver/hwq_exec.c` 的 `RkgHwqSubmitToSystemQueue`、`RkgHwqSubmitToGdiQueue`、`RkgHwqRunSystemQueue`、`RkgHwqRunGdiQueue`、`RkgHwqRunSystemSubmits`、`RkgHwqSysFenceResolve`、`RkgHwqExecGdiRecord`；`driver/sched_int.h` 的 `RkgHwqRaise64`；`driver/dispout_blt.c` 的 `RkgDispBltPresent` 里的登记调用；`driver/hwq.c` 的 `RkgHwqGdiRecRegister`、`RkgHwqGdiRecClaim`，与给显示文件的窄入口 `RkgGpuGdiRecRegister`、`RkgGpuCsParamRegs`（声明在 `driver/host_gdi.h`，前者转调 `RkgHwqGdiRecRegister`）；`driver/hwq_calc.c` 的 `RkgHwqSysSubmitRoute`、`RkgHwqSysSubmitPlanVa`、`RkgHwqGdiRecordPlan`、`RkgHwqGdiSealPut`、`RkgHwqGdiSealClaim` |
| 进度栅栏与故障上报 | `KMD-HWS-SUB-FENCE` | 64 位值按序写、完成中断、页错误归属、看门狗超时的判定与上报；引擎复位收尾受害组时进度栅栏的暂扣、丢弃与补写 | `driver/hwq.c` 的 `RkgHwqProgressSignal`、`RkgHwqReportPageFaulted`、`RkgHwqReportEngineTimeout`、`RkgHwqHoldArmGroup`、`RkgHwqHoldJob`、`RkgHwqHoldSettle`；`driver/hwq_calc.c` 的 `RkgHwqProgressAdvance`、`RkgHwqFaultPlan`、`RkgHwqFaultAttribute`、`RkgFaultCulpritPick`、`RkgHwqTimeoutPlan`、`RkgHwqHoldArmPlan`、`RkgHwqHoldRetire`、`RkgHwqHoldTake`、`RkgHwqHoldSettlePlan`；`driver/submit.c` 的 `RkgSchedFaultCulpritLocked`、`RkgHwqFaultPlanFor` 与退役路径上的写值调用；`driver/group.c` 的 `RkgSchedTerminateVictimsLocked` 里的暂扣标记 |
| 内核提交的栅栏 | `KMD-HWS-SUB-KFEN` | `SignalMonitoredFence` 追加写栅栏记录与 DMA 令牌、记录序号、登记表；执行端的解码、查表与写值 | `driver/hwq.c` 的 `RkgDxgkSignalMonitoredFence`、`RkgHwqFenceNextIndex`、`RkgHwqFenceRegister`、`RkgHwqFenceRecExecute`、`RkgHwqFenceRaise`；`driver/hwq_calc.c` 的 `RkgHwqFencePlan`、`RkgHwqFenceRecEncode`、`RkgHwqFenceRecDecode`、`RkgHwqProgressAdvance`（写值判定，与进度栅栏共用）、`RkgHwqFenceRaiseWith`（比较交换循环，读写经回调，与进度栅栏共用）、`RkgHwqFenceRecNextIndex`、`RkgHwqFenceReasonName`、`RkgHwqFenceSlotPut`、`RkgHwqFenceSlotClaim`、`RkgHwqFenceClaimName`；调用执行端的两处：`driver/paging.c` 的 `RkgPagingExecute` 的 `SIGNAL_MONITORED_FENCE` 分支、`driver/hwq_exec.c` 的 `RkgHwqExecGdiFences` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 硬件上下文与硬件队列的建毁、队列号分配、环与接口页 | [硬件上下文与硬件队列](../hw-queues/README.md) |
| 组的绑槽、换出、时间片、固件优先级 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md) |
| 写环、环空间、队列门铃寄存器、完成扫描、作业超时 | [命令环与门铃](../../scheduling/rings/README.md) |
| 引擎复位本身（`ResetHwEngine`、`ResumeHwEngine`） | [上下文挂起恢复与引擎复位](../suspend-reset/README.md) |
| 开关 `HwSch` 与 DDI 挂表 | [接口版本与特性握手](../version-feature/README.md) |
| 普通提交的退役表与 `DMA_COMPLETED` 上报 | [完成上报与栅栏](../../scheduling/fences/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/hwq.c` | `RkgDxgkSubmitCommandToHwQueue`（核句柄、计数、交 `hwq_exec.c`）、`RkgHwqProgressSignal`（比较交换写值并上报一次完成中断）、`RkgHwqReportPageFaulted`、`RkgHwqReportEngineTimeout`、`RkgDxgkSignalMonitoredFence`、拆队列与拆上下文前的作废调用 |
| `driver/hwq.h` | `RKG_HWQ` 的 `Queue`、`SubLock`、`Subs`、`Staged`、`FenceMapVa`、`FenceMdl`、`FencePending`；`RKG_HWQ_SUB_*`、`RKG_HWQ_FAULT_*`、`RKG_HWQ_FENCE_*` 常量与纯函数原型 |
| `driver/hwq_calc.c` | 纯判定（不带状态）：`RkgHwqSubmitPlan`、`RkgHwqSubmitRoute`、`RkgHwqRingPlan` 与 `RkgHwqRingJobStart`（写环前的环空间判定，两条调度路径共用）、`RkgHwqSysSubmitRoute`、`RkgHwqSysSubmitPlanVa`、`RkgHwqGdiRecordPlan`、`RkgHwqProgressAdvance`、`RkgHwqFaultPlan`、`RkgHwqFaultAttribute`（归属来源的优先级：肇事的硬件队列作业 → 组的硬件上下文）、`RkgFaultCulpritPick`（肇事作业的挑法）、`RkgHwqTimeoutPlan`、`RkgHwqFencePlan`、`RkgHwqFenceRecEncode/Decode/Same/NextIndex`、原因名 |
| `driver/hwq_exec.c` | 有组与无组队列的提交入口、调度线程的摘取与无组队列的执行、写地址补建、拆队列前作废、`ResetHwEngine` 的栅栏现场；`RkgHwqExecGdiRecord`：GDI 队列一笔提交的执行（与 `RkgSubmitNull` 同一条判定与清 magic） |
| `driver/sched_int.h` | 作业外壳 `RKG_JOB_X`、作业链表的成对操作、环取址与记账值的抬升（`RkgHwqRaise64`），`submit.c`、`group.c`、`hwq_exec.c`、`jtdiag.c` 共用 |
| `driver/submit.c` | 写环前的环空间判定与排队行（`RkgRingAdmitLocked`，软件调度的作业同样经过它）、写环后的到上限行（`RkgRingLimitNoteLocked`）、作业退役时的写值与上报（`RkgJobRetire`）、页错误归属（`RkgSchedFaultCulpritLocked`、`RkgHwqFaultPlanFor`）、看门狗超时上报 |
| `driver/ddi.c`、`driver/ddi_submit.c` | `ddi_submit.c` 的 `RkgSubmitNull` 调 GDI 执行端；`ddi.c` 在 `HwSch` 为 1 时挂两个 DDI |
| `driver/paging.c` | `RkgPagingExecute` 的 `SIGNAL_MONITORED_FENCE` 分支：交 `RkgHwqFenceRecExecute`，拒绝时计 `RKG_PGC_BAD` |
| `driver/group.c` | 页错误的处置入口 `RkgSchedHandleMmuFaults` 在杀组之前调 `RkgHwqFaultPlanFor` 取硬件队列肇事作业的归属（上报在 `submit.c`）；复位核心收尾受害组时 `RkgSchedTerminateVictimsLocked` 里的暂扣标记 |
| `driver/host_gdi.h` | 给显示文件的宿主窄头：`RkgGpuGdiRecRegister`（转调 `RkgHwqGdiRecRegister`）、`RkgGpuCsParamRegs` 与 `RKG_GPU_CS_PARAM_REGS` 的声明，实现在 `driver/hwq.c`；`driver/dispout_blt.c`、`driver/dispout_pblt.c` 只包含它，不包含 `hwq.h` |
| `driver/render.h` | `RKG_HWQ` 的原型声明；组的 `HwQList` 与作业链 |
| `driver/rk3588gpu.h` | `Diag.HwDdi[]` 的 14 槽 |
| `test/hosttest_core.c` | KMD-HWS-SUB：入参判定的各档取值、入队路由、乱序完成的写值顺序、计数名；KMD-HWS-SUB：页错误归属与看门狗超时的判定；KMD-HWS-SUB：写栅栏记录的编码解码往返、追加判定、写值顺序与序号回绕；H51：系统上下文与 GDI 上下文的归属、两个建队列地址都为 0 时的提交完成、写地址三选一与映射延后 |
| `test/hosttest_sched.c`、`test/sched/hosttest_sched.h` | `hosttest_sched` 的骨架（`Check`、`Section` 与 `main`）与共用头（用例原型与 `SUSP_SIM`）；由 `test/run-sched.ps1` 编译运行 |
| `test/sched/test_susp.c` | 写环前的环空间判定（`RkgHwqRingPlan`、`RkgHwqRingJobStart`）：开发板排队行逐行回放、取出点在作业中间、跨环尾、不合格输入，以及软件调度在环未接近满时的逐值对照 |
| `test/sched/test_hwqsub.c` | 写栅栏记录与 `'DBLT'` 记录的两张登记表（驱动生成的记录与伪造的记录） |
| `test/sched/test_reset.c` | 引擎复位收尾受害组时进度栅栏的暂扣与结算（作废成功、失败与没有结果） |

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `hwq: submit to hw queue <p> (group <u> cs <u>): progress fence <llu> dma <llx>+<u> flags 0x<x> flush <x>; <n> staged (submit #<n>)` | `I`（前 32 次），之后每 1024 次一行 `D`，行尾 `#n` 是累计数（限频见[内核日志](../../diagnostics/kernel-log/reference.md)的“限频的行”） | 提交收下并挂进待发表；`flags` 是入参 `Flags.Value` |
| `hwq: submit to hw queue <p>: … -> STATUS_INVALID_PARAMETER: <原因>` | `W`，每种原因只写第一次 | 入参不合格；行里有 DMA 地址与长度、`Flags.Value`、私有数据长度与字段、栅栏号与映射 |
| `hwq: same submission rejection, total <n>: <短原因>` | `W`，每 64 次 | 同一原因之后的重报 |
| `hwq: progress fence <llu> -> group <u> CSG <l> CS <u>: seqno <llu> ring [<llx>, <llx>) stream <llx>+<u> doorbell <u> (push #<n>)` | `I`（前 32 次），之后每 1024 次一行 `D`，行尾 `#n` 是累计数（限频见[内核日志](../../diagnostics/kernel-log/reference.md)的“限频的行”） | 作业写进环、写队列门铃寄存器 |
| `hwq: progress fence <llu> on group <u> CSG <l> CS <u> stays queued: insert <llx> extract <llx>, the job holding the extract starts at <llx>; insert - job start = <llu> of <u> ring bytes (insert - extract = <llu>), … (ring full #<n>)` | `I`（前 32 次），之后 `D`；每个作业只写一次 | 再写这个作业，"插入点 − 取出点所在作业的起点"就会达到环长：作业留在待发链上，取出点前进后再写。软件调度的作业写同样的一行，开头是 `sched: fence <u>` |
| `hwq: progress fence <llu> -> group <u> CSG <l> CS <u> fills the ring to its limit: insert <llx> extract <llx>, the job holding the extract starts at <llx>; insert - job start = <llu> of <u> ring bytes, … (ring limit #<n>)` | `I`（前 32 次），之后 `D` | 写环之后环已到上限，下一个作业要等取出点前进；软件调度的作业开头是 `sched: fence <u>`。出现 `CS_FATAL` 而没有排队行时，按出错前这一行核对写环时的插入点与取出点 |
| `hwq: progress fence <llu> on group <u> CSG <l> CS <u> not written to the ring: ring size <u>, insert <llx>, extract <llx>, job <u> bytes: <原因> (ring check #<n> for this reason)` | `W`，每种原因只写第一次，之后每 64 次一行 `D` | 环空间判定的输入不合格（取出点大于插入点、插入点 − 取出点超过环长、环长不是 2 的幂、插入点不是作业长度的倍数），作业不写环；软件调度的作业开头是 `sched: fence <u>` |
| `hwq: progress fence at <p>: <llu> written (was <llu>)…; MONITORED_FENCE_SIGNALED <reported\|NOT reported> (signal #<n>, report #<n>)` | `I`（前 32 次），之后 `D`；作业失败时 `W` | 进度值写进栅栏，完成中断送出去了 |
| `hwq: progress fence at <p>: value <llu> not written, the fence is already <llu> …` | `W`（前 8 次），之后 `D` | 乱序或重复的完成：值不写，完成中断照样上报（`skip #<n>`） |
| `hwq: <来源>: group <u> cs <u> progress fence at <p>: value <llu> held, not written …`；`… held value <llu> (<n> job(s), fence memory <llu> when held, <llu> before settling) <discarded\|written back\|dropped\|kept>: <原因>` | `W` | 暂扣一条队列的栅栏（来源 `reset hw engine`、`group killed by the driver`、`submission to a group killed by the driver`），`ResetHwEngine` 拿到作废结果之后结算；拆队列补写、整卡复位丢弃与不暂扣的原因行见 [design.md](design.md#要作废硬件上下文的组的进度栅栏) |
| `hwq: submission (progress fence <llu>) on group <u> cs <u> dropped: group can accept <0\|1>, queue alive <0\|1> …` | `W`（前 8 次），之后 `D` | 组不能收活或队列号已拆，当场作废 |
| `hwq: hw queue <p> (group <u> cs <u>) torn down: <n> staged submission(s) cancelled` | `I` | 拆队列前作废的待发提交数 |
| `hwq: submit to system context hw queue <p>: … (system submit #<n>)` | `I`（前 32 次），之后每 1024 次一行 `D`，行尾 `#n` 是累计数（限频见[内核日志](../../diagnostics/kernel-log/reference.md)的“限频的行”）；内联与暂存两种共用一个计数 | 系统上下文队列的提交收下；`executed inline` 或 `command table copied … staged` |
| `hwq: system context hw queue <p>: progress fence gpu va <llx> mapped by the driver's page tables (page pa <llx>) to <p>` | `I` | 建队列时延后的驱动映射在完成路径补建成，写地址就绪 |
| `hwq: system context hw queue <p>: progress fence gpu va <llx> still not mapped: <原因> (retry #<n>)` | `W`（前 8 次），之后 `D` | 补建仍失败：这笔提交的栅栏不写，系统等不到该值 |
| `hwq: submit to gdi context hw queue <p>: progress fence <llu> dma <llx>+<u> private <u> head <x>: blt record executed\|nothing to execute on the GDI queue … (gdi submit #<n>)` | `I`（前 32 次），之后 `D` | GDI 空上下文队列的提交收下并执行完（`PASSIVE` 内联）；更高 IRQL 另写 `copied (<n> bytes), <n> staged` |
| `hwq: gdi queue <p>: staged submission fence <llu> dma <llx>+<u> private <u> bytes: <结论> (gdi run #<n>)` | `D`（前 32 次） | 调度线程执行完一条暂存的 GDI 提交；执行失败时 `W` |
| `hwq: gdi submit fence <u>: blt/fill execution failed 0x<8x> (present counted as rejected)` | `W` | GDI 记录的 CPU 拷贝或填充失败（含下一行的拒绝，状态 `0xc000000d`）；提交结果不变，栅栏仍然推进 |
| `gdi submit from <null context\|gdi hw queue> <p> fence <u>: the 'DBLT' record was not written by DxgkDdiPresent or was changed afterwards (field Kind <u> OpCount <u> SrcVa <llx> DstVa <llx> DstPa <llx> hKmdProcess <llx>, <u>x<u> pitch <u>) -> blt/fill record not executed` | `W`，只写第一次，之后每 64 次一行 `gdi submit: same rejection, total <n>: …` | 私有数据里的 `'DBLT'` 记录与登记表里的任何一条都不相同，不执行 |
| `hwq: blt/fill record of context <p> registered over the oldest of 64 slots, which was never executed (overwritten #<n>); …` | `W`（前 8 次），之后每 64 次 | 登记覆盖了一条未执行的旧登记；旧记录之后到达会被拒绝 |
| `pagefault: HWQUEUE_PAGE_FAULTED AS<u> vm <u> va <llx> status <x> … progress fence <llu> rt hw queue <p> hw context <p>…` | `W` | 硬件队列的页错误上报；`(FENCE_INVALID)` 表示没有找到肇事作业、按组的硬件上下文上报，两个句柄里只有一个有效值 |
| `hwq: page fault attribution: AS<u> vm <u> va <llx>: no source (slots <u>, groups matched <u>, in-flight candidates <u>, culprit <s> rank <u>)…` 与随后的逐槽 `… slot <u> group <u> state <u> … cs <u>: …` | `D`（前 8 次） | 两条来源（肇事的硬件队列作业、组的硬件上下文）都没有；括号里是判定依据，逐槽行给出该 VM 的组与各队列表头的实际取值 |
| `hwq: HWQUEUE_PAGE_FAULTED va <llx> not reported: neither the faulting job … nor the group's hardware context is known…` | `W` | 没有能归属的对象，这一条没有上报 |
| `hwq: GPU_ENGINE_TIMEOUT (node 0 engine 0): FW ping watchdog (engine timeout #<n>)` | `E` | 看门狗判超时，报告了引擎超时中断 |
| `hwq: engine faulted by reason <u>: no GPU_ENGINE_TIMEOUT (hwsch <u>, faulted <l> -> <l>) …` | `W`，每种原因只写第一次 | 硬件调度下引擎因原因 2～6 判死；不报引擎超时，由系统的 TDR 接手 |
| `hwq: kernel fence #<n>: write <llu> to <p> (gpu va <llx>, type <u>) appended, <u> byte record + 8 byte token; hw queue <p>` | `I`（前 32 次），之后 `D` | `SignalMonitoredFence` 追加了一条写栅栏记录 |
| `hwq: kernel fence on grouped hw queue <p> (#<n>): GPU writes <llu> to gpu va <llx> (cpu <p>, type <u>) after the present copy; stream <llx>+<u> -> +<u>, 96 bytes of instructions appended` | `I`（前 32 次），之后 `D` | 有组队列上 `SignalMonitoredFence` 在呈现记录的命令流末尾追加了写值指令 |
| `hwq: signal monitored fence on grouped hw queue <p>: context <p> type <u>, fence gpu va <llx> value <llu>, private data <p>+<u> (magic … stream <llx>+<u>), DMA <p>+<u> (gpu va <llx>), cs regs <u>/<u>: <原因> -> 0x<状态码>` | `W`，每种原因只写第一次，之后每 64 次一行计数 | 有组队列上不能追加写值指令；`<原因>` 是 `RkgHwqFenceGpuReasonName` 的英文句子，`<状态码>` 是这次返回的值：DMA 余量不够时 `c01e0001`（`STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`），其余 `c00000bb`（`STATUS_NOT_SUPPORTED`） |
| `hwq: signal monitored fence: context <p> type <u>, fence gpu va <llx> cpu va <p> value <llu>, private data <p>+<u>, DMA <p>+<u>: <原因> -> 0x<状态码>` | `W`，每种原因只写第一次，之后每 64 次一行计数 | 拒绝；`<原因>` 是纯函数给的英文句子，`<状态码>` 是这次返回的值：私有数据或 DMA 余量不够时 `c01e0001`（`STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`），其余 `c000000d`（`STATUS_INVALID_PARAMETER`） |
| `hwq: kernel fence #<n> on context <p>: registry slot <u> still held a record that was never executed (overwritten #<n>; 256 slots); …` | `W`（前 8 次），之后每 64 次 | 登记覆盖了一条未执行的旧登记；旧记录之后到达会被拒绝，它的栅栏不推进 |
| `hwq: signal_monitored_fence #<n> from <来源> <p> submission <llu>: <llu> written at <llx> (was <llu>, gpu va <llx>)`；`… value <llu> not written, the fence is already <llu> (<llx>)`；`… already executed, value <llu> not written again` | `D`；写了的那一行首次与每 1024 次一行，行尾另有 ` (write #<n>)` 累计数（行首的 `#<n>` 是登记槽号）；不写与重放两行照常每次写 | 执行到写栅栏记录：写了；栅栏已到位不写；重放不写。`<来源>` 是 `paging command table`（提交号为 0）、`null context` 或 `gdi hw queue` |
| `hwq: signal_monitored_fence record from <来源> <p> submission <llu>: field Index <u> GpuVa <llx> CpuVa <llx> Value <llu> <原因> (slot <u> holds state <u> owner <llx> index <u> gpu va <llx> cpu va <llx> value <llu>) -> not executed, nothing written` | `W`，每种原因只写第一次，之后每 64 次一行计数 | 记录不是本驱动登记的（`not registered by SignalMonitoredFence`）或与登记不一致（`differs from the registered record`）；括号里是槽里的登记 |
| `hwq: signal_monitored_fence record from <来源> <p> submission <llu>: payload <u> bytes: <原因> -> not executed` | `W`，只写第一次，之后计数 | 载荷解码不合格（长度、保留位、CPU 地址） |

## 计数

- `SubmitCommandToHwQueue` 与 `SignalMonitoredFence` 的次数记在 `Diag.HwDdi[]` 的第 5 项与第 13 项，进 `stop device: ddi counts` 行（只写非零项）。这一组计数不进对用户态的 `0xE01` 接口。
- 三种中断的计数只进各自的日志行：完成中断的 `report #<n>`、页错误的 `hw queue fault #<n>`、引擎超时的 `engine timeout #<n>`。
- 页错误总数进 `sched counts (persist)` 行的 `pagefault` 一项，硬件队列的页错误也在其中。

## 测试

- 主机单测：`pwsh -NoProfile -File test\run-core.ps1`。KMD-HWS-SUB 覆盖入参判定、路由、乱序完成的写值顺序；KMD-HWS-SUB 覆盖页错误归属（肇事作业的挑法、来源的优先级、载荷）与超时判定；KMD-HWS-SUB 覆盖写栅栏记录的编码解码与序号回绕；H51 覆盖无组队列的提交与栅栏写地址。
- 主机单测：`pwsh -NoProfile -File test\run-sched.ps1`。`KMD-HWS-SUB-FENCE reset victim fence hold` 与 `KMD-HWS-SUB-FENCE killed group fence hold` 按开发板实测的组 4106、组 4111 三条队列回放暂扣与结算；`KMD-HWS-SUB-STAGE ring space` 与 `KMD-HWS-SUB-STAGE ring job start` 覆盖写环前的环空间判定，按开发板排队行的插入点与取出点逐行回放；`KMD-SCH-RING-PUSH ring space` 核对软件调度的判定在环未接近满时与改动前逐值相同；`KMD-HWS-SUB-KFEN fence registry` 与 `KMD-HWS-SUB-SYS gdi record registry` 覆盖两张登记表对驱动生成的记录与伪造的记录的判定。组名与输入见 [testing.md](testing.md)。
- 开发板实测（级别 30、开关 1）：`SubmitCommandToHwQueue` 共 3235 次；GDI 队列执行 10 次提交。系统上下文的分页包与 GDI 的 blt/fill 记录都在 `PASSIVE` 以上送来，日志写 `command table copied (80 bytes), 1 staged` 与 `copied (336 bytes), 1 staged`，由调度线程在 `PASSIVE` 执行。删掉开关后同一个 GDI 上下文回到 `flags 0x6`，不再有硬件队列。
- 未上板与未查到见下文。

## 未上板与未查到

- 系统调用 `SubmitCommandToHwQueue` 时送什么私有数据未查到。本模块按现有提交的 `RKG_SUB_PRIV` 语义接住长度 0（没有私有数据）与非 0 且合格的路，其余拒绝并写原因。
- 系统送 `SubmitCommandToHwQueue` 时 `Flags.Value` 取什么值未查到（`Paging` 位会不会置、23 位 `Reserved` 是否非 0）。本模块不判定、不拒绝，收下与拒绝的日志都记 `flags 0x…`。
- 硬件队列有没有空提交未查到。本模块对 `DmaBufferSize` 为 0 一律返回 `STATUS_INVALID_PARAMETER` `[推断]`。若系统确实这样送，这个作业永不完成，进度栅栏不推进，最后变成 TDR。上板观察：日志里有没有 `the DMA buffer size is 0` 的拒绝行，以及 `SubmitCommandToHwQueue` 的计数是否明显多于用户态提交数。
- 建队列给的 CPU 映射按 SDK 是只读映射 `[SDK: shared/d3dkmddi.h:1655]`，驱动不写它；写值用提交给的内核地址 `[SDK: shared/d3dkmddi.h:5259]`。两者是否同一块内存未确认，不影响做法。
- 进度栅栏的初值由系统给。本模块按"读当前值、只写更大的值"处理，不假设它是 0。
- 页错误上报的进度号取"杀组之前、本次要杀的槽上组未完成表头里进度值最小的硬件队列作业"，是推断的肇事者：GPU 的页错误不带队列号 `[推断]`。
- 完成中断只带节点与引擎序号，不带栅栏值：系统醒来读各队列的进度栅栏判完成。每次推进报一次，不合并 `[推断]`。
- `SignalMonitoredFence` 未在开发板上验证。系统对分页、GDI、Present blt 各调几次、三个内核提交类型各给什么 `hHwQueue`、`KernelSubmissionType` 取哪些值，都未查到。实现时按"每个上下文 64 KiB 私有数据、每次一条记录"接住，缓冲不足返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` 让系统换更大的缓冲重调。
- `SignalMonitoredFence` 的缓冲字段（`pDmaBuffer`、`DmaSize`、`pDmaBufferPrivateData`、`DmaBufferPrivateDataSize`、`MultipassOffset`）是不是 `[in/out]`，头文件没有注释，按 `BuildPagingBuffer` 的同名约定推断 `[推断]`。
- 不挂 `PresentToHwQueue`。没有挂这个 DDI 时系统的包装函数读到 DDI 槽为 NULL，返回 `STATUS_NOT_IMPLEMENTED`，`SubmitPresentWithDmaBuffer` 比较这个常量后回落到旧 Present 路；GDI 的呈现仍经旧 Present 与空提交路径，驱动在 Present 里把 blt/fill 记录写进私有数据，再由 GDI 硬件队列的提交执行。

## 依赖

- 依赖：[硬件上下文与硬件队列](../hw-queues/README.md)的 `RKG_HWQ`、队列号与进度栅栏映射。
- 依赖：[槽位调度与优先级](../../scheduling/slot-scheduling/README.md)的 `SchedLock`、组状态与绑槽；[命令环与门铃](../../scheduling/rings/README.md)的写环与门铃寄存器。
- 依赖：[完成上报与栅栏](../../scheduling/fences/README.md)的 `RkgNotifyInterrupt` 出口约定与作业退役时机。
- 被依赖：`kmtsmoke -hwqueue` 按本模块的私有数据格式提交并等进度栅栏；回归脚本的 `-HwSch` 档核对本模块的 DDI 计数。

## 本目录的文件

- [design.md](design.md)：四条提交路径、待发表与交接、写环与环满、进度栅栏的推进与上报、内核提交的栅栏记录、设计选择。
- [testing.md](testing.md)：主机单测的组名与输入、开发板测试步骤与验证记录。

## 术语

| 术语 | 指代 |
|---|---|
| 硬件队列 | Windows 硬件调度下的提交目标；有组时是组里的一个 CS 队列号，无组时只是簿记 |
| 进度栅栏 | 每个硬件队列一个监视栅栏；驱动把 64 位进度值写到系统提供的内核映射，系统按它判完成 |
| 待发表 | 每个硬件队列一条自旋锁保护的作业链，提交在 `DISPATCH` 下入，调度线程在 `SchedLock` 下摘 |
| 待发链 | `RKG_QUEUE.Pending`，普通提交与硬件队列提交共用，按先进先出推入 |
| 退役 | 作业从未完成表摘下并释放；硬件队列的作业在这时推进度栅栏 |
| 无组队列 | 系统上下文与 GDI 空上下文上的硬件队列，由 CPU 执行 |
