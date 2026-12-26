---
id: KMD-HWS-SUSP
title: 上下文挂起恢复与引擎复位
paths:
  - driver/hwq.c
  - driver/hwq_calc.c
  - driver/hwq.h
  - driver/group.c
  - driver/submit.c
  - driver/hwq_exec.c
  - driver/engreset.c
  - driver/ddi.c
  - driver/ddi_tdr.c
  - driver/feature.c
  - driver/render.h
  - driver/rk3588gpu.h
  - test/hosttest_sched.c
  - test/sched/hosttest_sched.h
  - test/sched/test_hwqsub.c
  - test/sched/test_reset.c
  - test/run-sched.ps1
  - test/hosttest_core.c
---
# 上下文挂起恢复与引擎复位

本模块实现系统挂起与恢复单个上下文，以及硬件调度下的引擎复位与恢复。`SuspendContext` 把一个上下文移出运行列表，`ResumeContext` 把它加回；`ResetHwEngine` 复用单引擎复位并作废受影响的硬件上下文，`ResumeHwEngine` 恢复其余上下文的调度。本驱动的上下文是一个任务组，组在 CSG 槽上运行；挂起就是让组离槽，恢复就是把它排回绑定扫描。

## 职责

- `SuspendContext`：核对句柄，按组的现场决定直接返回成功还是发 CSG `SUSPEND` 并返回 `STATUS_PENDING`。入参是上下文句柄与系统传入的挂起栅栏 `contextSuspendFence` `[SDK: shared/d3dkmddi.h:5522-5542]`。
- `ResumeContext`：清组上的挂起标记，叫醒调度线程；有作业的组下一轮按 `RESUME` 绑回槽 `[SDK: shared/d3dkmddi.h:5544-5560]`。
- 挂起确认后报 `DXGK_INTERRUPT_SUSPEND_CONTEXT_COMPLETED`，带挂起栅栏与建上下文时系统给的运行时句柄 `[SDK: shared/d3dkmddi.h:1154-1158]`。系统在中断级把这个句柄当作自己的对象解析，带驱动句柄会整机复位，见 [design.md](design.md) 的"完成中断的句柄"。
- 一次性开关：`HwSch` = 2 时驱动加载先把持久状态键里的值写回 0，这一次加载按 1 打开硬件调度，见"开关 HwSch"一节。
- 两个 DDI 不在固件门铃寄存器上等 ack：发完请求就返回，ack、解绑与完成中断都由调度线程处理。因此 `SuspendContext` 不会被固件拖住；系统挂起与换出、抢占共用槽上的一份挂起请求记录与同一条推进规则（固件确认上限 4100 ms，到上限改为终止这个 CSG），见[槽位调度的设计](../../scheduling/slot-scheduling/design.md#suspend-序列与挂起请求记录)。
- `ResetHwEngine`：节点 0 的引擎复位，步骤、锁序与超时沿用[单引擎复位](../../recovery/engine-reset/README.md)，另加两件硬件调度特有的事：
  - 复位核心之前逐个硬件队列取栅栏现场（按最近一笔提交给的写地址在 `PASSIVE` 读），现场变了才写全表，不变时只计数；被拒那一笔的栅栏没到的队列在表里标出，只作诊断；
  - 对本次终止的每个组，有硬件上下文时调 `DxgkCbInvalidateHwContext`；
- `ResumeHwEngine`：判过就唤醒调度线程，在槽组保持不动，有作业的离槽组按槽位调度重新绑槽。
- 3.2 级别下 `CollectDbgInfo2` 读系统传入的引擎超时 TDR 载荷并写进日志，`hContext` 留 NULL。
- 整卡复位的清理期（`ResetFromTimeout` 返回到 `RestartFromTimeout`）：`HwGate` 只在 `ResetFromTimeout` 内持有，收尾路径仍然等门；提交只入队不推入，无组队列的提交仍然执行（`RkgHwqSysRunPlan`）。
- 四个 DDI 各占 `Dev->Diag.HwDdi[]` 的一项，进 `stop device: ddi counts` 汇总行。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 上下文的挂起与恢复 | `KMD-HWS-SUSP-CTX` | 两个 DDI 的入口与句柄解析、四种现场与返回值、发 CSG 请求、ack 与超时、完成中断及其句柄、恢复意图 | `driver/hwq.c` 的 `RkgDxgkSuspendContext`、`RkgDxgkResumeContext`、`RkgHwGroupFromContext`、`RkgHwqReportSuspendCompleted`；`driver/group.c` 的 `RkgGroupSuspendContext`、`RkgGroupResumeContext`、`RkgCsgSuspendRequestLocked`、`RkgSchedSuspendPollLocked`、`RkgCsgSuspendPlanLocked`；`driver/hwq_calc.c` 的 `RkgHwqSuspendPlan`、`RkgHwqSuspendActionName`、`RkgHwqSuspendReportPlan`、`RkgHwqSuspendReportName` |
| 引擎复位与恢复 | `KMD-HWS-SUSP-ENG` | 两个 DDI 的入口与节点核对、硬件队列的栅栏现场与阻塞项、复位核心的调用、受害组的硬件上下文作废、恢复的五档判定与固件 ping、TDR 载荷的读取 | `driver/hwq.c` 的 `RkgDxgkResetHwEngine`、`RkgDxgkResumeHwEngine`、`RkgHwqHwEngineNodeOk`、`RkgHwqResumeHwFailed`、`RkgHwqNoteRefused`；`driver/hwq_exec.c` 的 `RkgHwqResetHwEngineFences`、`RkgHwqHangRowFill`；`driver/hwq_calc.c` 的 `RkgHwqResetCtxPlan`、`RkgHwqHangPlan`、`RkgHwqHangKindName`、`RkgHwqHangSigStep`、`RkgHwqResumePlan`、`RkgHwqResumeReasonName`、`RkgHwqTdrPlan`；`driver/engreset.c` 的 `RkgEngineResetRun`；`driver/ddi_tdr.c` 的 `RkgDxgkCollectDbgInfo2` |

`RkgEngineResetRun`（`driver/engreset.c`）约 340 行，是复用[单引擎复位](../../recovery/engine-reset/README.md)的 KMD-RCV-ENG-RUN 微模块的核心；本模块的代码量只算自己的部分，不含这段核心。

## 四种现场与返回值

| 现场 | 动作 | 返回 |
|---|---|---|
| 已有一笔挂起在等 ack | 不重复发 | `STATUS_PENDING` |
| 组已挂起 | 只返回成功，不重复置标记 | `STATUS_SUCCESS` |
| 组离槽（含带着冻结的未完成作业） | 不访问硬件，置挂起标记 | `STATUS_SUCCESS` |
| 组在槽（含空闲） | 发 CSG `SUSPEND` | `STATUS_PENDING` |
| 硬件不可用、引擎不在 `READY` 或已判死，或组已不是 `ACTIVE` | 不发送，按已挂起收 | `STATUS_SUCCESS` |
| 系统 / GDI 上下文（没有组） | 按"已经不在运行列表上"收，每个 DDI 只写第一次 | `STATUS_SUCCESS` |

- 组在槽空闲也要发：固件只有在 CSG 状态为 `SUSPEND` 之后才保证不再改动这个槽的接口页。
- 离槽的组没有正在运行的 CS，固件无从挂起，因此直接返回成功并置标记。带着冻结作业的组也按这一条收：作业留在各队列的未完成链上，`ResumeContext` 之后随 `RESUME` 接着执行。
- 已有一笔在等 ack 时系统又调一次：不重发，栅栏更大时改记新栅栏，完成中断报较大的那个。系统按"报的栅栏等于最近请求的栅栏"判完成。两次挂起之间系统调过 `ResumeContext` 时，组上记下的"完成前已恢复"在这一次调用里清掉：最近的请求是挂起，在途的那笔确认时组保持挂起（`RKG_HWQ_SUSP_PLAN.ClearResume`）。

## 开关 HwSch

`HwSch` 是开关，缺省没有这个值：先读服务键的持久状态键，没有再读 `Parameters` 下的同名 `REG_DWORD`。驱动只在 `DriverEntry` 读一次，改了要重新加载驱动（重启 GPU 设备）。询问系统与声明支持的规则见[接口版本与特性握手](../version-feature/README.md)。

| 取值 | 含义 | 驱动对注册值做什么 |
|---|---|---|
| 没有，或 0 | 关闭：不挂硬件调度一族 DDI，不询问系统 | 不写，不记日志 |
| 1 | 打开：询问系统，系统允许时声明并挂表；每次加载都生效 | 不写 |
| 2 | 一次性打开：这一次驱动加载按 1 处理 | 先把持久状态键里的同名值写回 0 并刷盘；写不进去时这一次按 0 处理 |
| 3 | 只询问系统并记日志，不声明、不挂表 | 不写 |
| 其它 | 按 0 处理，写一行 `W` 说明取值 | 不写 |

- 持久状态键里写回的 0 只在参数键（`Parameters`）仍是 2 时作数；参数键改成别的值或删掉之后，下一次驱动加载删掉这个 0、按参数键走。写回落在持久状态键，参数键按系统规定只读、驱动不改它。
- 用 2 试硬件调度：整机复位后下一次开机读到的是 0，硬件调度保持关闭，不必在别的系统里改驱动文件。重启 GPU 设备同样回到关闭。
- 写回之后刷盘失败时只写一行 `W`：值已在内存里的注册表，由系统的延迟写落盘；落盘之前整机复位，下次开机仍会读到 2。
- 查开关是否已写回：服务键下带 `HwSch` 的子键里应为 `0x0`（驱动写在 `IoOpenDriverRegistryKey` 的持久状态键，`Parameters` 里管理员写的 2 不改）。参数键仍是 2 而写回的 0 作数时，驱动加载写一行 `hwsch: Parameters\HwSch 2 is held at 0 by the persistent state …`。要再试一次 2，把参数键改成别的值并重载一次驱动，再写 2（或直接删掉持久状态键里的 `HwSch`）。
- 开发板判据的运行器组末把 `Parameters\HwSch` 改回原值并重启 GPU 设备，这一次加载删掉写回的 0，下一批写 2 仍然按一次性打开（不删的话这个 0 会一直遮住参数键，之后各批写的 2 与 1 都不生效）。`board-checks.psd1` 的 `cleanup` 切片删持久状态键里的同名值，仍可用来手工清理。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 组的 START、SUSPEND、RESUME、TERMINATE 序列、CSG 门铃寄存器与 ack 等待 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md) |
| 中途抢占时挂起未完成组、保留与认领 | [抢占](../../scheduling/preemption/README.md) |
| 上下文句柄与任务组的创建、销毁 | [上下文与任务组](../../scheduling/contexts/README.md) |
| 断电前挂起全部在槽组 | [任务组的全部挂起与恢复](../../hibernate/group-suspend/README.md) |
| 单引擎复位的步骤、受害组、`LastAbortedFenceId` 与开关 `EngineReset` | [单引擎复位](../../recovery/engine-reset/README.md) |
| 整卡 TDR 与整卡重启 | [故障与恢复](../../recovery/README.md) |
| 开关 `HwSch` 的询问、声明与 DDI 挂表（一次性开关的写回在本模块） | [接口版本与特性握手](../version-feature/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/hwq.c` | 四个 DDI 的入口、句柄解析（含运行时句柄）与拒绝日志、完成中断上报与上报前落盘、作废回调 |
| `driver/hwq_calc.c` | 四种现场定动作的纯函数与动作名；完成中断的句柄判定；`HwSch` 注册值的换算（`RkgHwSchRegMap`）；作废判定、恢复判定与原因名、TDR 类型与载荷判定 |
| `driver/hwq.h` | `RKG_HWQ_SUSP_*`、`RKG_HWQ_SUSP_PLAN`、`RKG_HWQ_SUSP_RPT_*`、`RKG_HWSCH_REG_*`、`RKG_HWSCH_MAP_*`、`RKG_HWQ_RESET_*`、`RKG_HWQ_HANG_*`（栅栏现场的分类与报告）、`RKG_HWQ_RESUME_*`、`RKG_HWQ_TDR_*`、`RKG_HWQ_TD_*` 与四个 DDI 的原型、计数槽位 8～11；`RKG_HWQ` 的被拒记录 `RefusedValue`、`RefusedFenceCpuVa`、`RefusedCount` |
| `driver/group.c` | 发请求与恢复、调度线程的 ack 与超时处理、绑定扫描跳过被系统挂起的组、受害组终止时记下硬件上下文句柄、超时的收尾判定 |
| `driver/submit.c` | 调度线程每轮调用 ack 处理、等 ack 时缩短等待、不向等 ack 的组推入、中途抢占跳过这些组；硬件队列作业的在手计数（释放时减一） |
| `driver/hwq_exec.c` | `ResetHwEngine` 的栅栏现场表（`RkgHwqResetHwEngineFences`）；硬件队列作业的在手计数（收下时加一） |
| `driver/feature.c` | `RkgHwSchReadSwitch` 读开关、一次性开关写回 0（`RkgHwSchWriteBackZero`） |
| `driver/engreset.c` | 单引擎复位核心 `RkgEngineResetRun`（两个入口共用，快照补硬件调度的未完成项） |
| `driver/ddi.c`、`driver/ddi_tdr.c` | `ddi.c` 在 `HwSch` 换算后为 1 时挂四个 DDI；`ddi_tdr.c` 的 `CollectDbgInfo2` 读 TDR 载荷 |
| `driver/render.h` | 组上的六个挂起字段与硬件上下文句柄；受害组快照与复位核心的原型；`RKG_QUEUE` 的 `HwqLastDone` 与 `HwqHeld` |
| `driver/rk3588gpu.h` | 硬件调度 DDI 计数槽 |
| `test/hosttest_sched.c`、`test/sched/hosttest_sched.h` | `hosttest_sched` 骨架与共用头；由 `test/run-sched.ps1` 编译运行 |
| `test/sched/test_hwqsub.c` | `KMD-HWS-SUSP-ENG stuck hw queue`：栅栏现场的三档分类（开发板实测的被拒呈现提交）、判定顺序、无组队列不判、栅栏现场指纹（另含 `inject report and hw engine self reset`、`stale system submit drop`） |
| `test/sched/test_reset.c` | `invalidate terminated groups on ResetHwEngine`、`suspend completions and hw queue page faults in the engine reset window` |
| `test/hosttest_core.c` | KMD-HWS-SUSP：四种现场、离槽带冻结作业、两个标志同时为 1、动作名、两个 DDI 的名字与计数槽；KMD-HWS-SUSP：作废的两档、恢复的五档与判定顺序、TDR 类型与载荷判定；H52：完成中断的句柄判定（开发板实测的两个句柄）、`HwSch` 注册值的换算与写回；H58：复位窗口里收尾路径的簿记判定（Tdr.Active = 1、State RESETTING、组 4113 在槽 5 ACTIVE 用 stage 2，组 4112 离槽用 stage 4，Faulted = 1） |

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `hwq: suspend context <p> (group <u>): already off the run list (in slot <u>, in-flight <u>) -> STATUS_SUCCESS (suspend #<n>)` | `I` | 离槽或已挂起，直接返回成功 |
| `hwq: suspend context <p> (group <u>): CSG <u> suspend sent\|joins the request already sent (in-flight <u>, fence <llu>, rt <p>, origin <掩码>, firmware limit <llu> ms) -> STATUS_PENDING (suspend #<n>)` | `I` | 发了 CSG 请求，或并入换出、抢占已发出的那一笔；`rt` 是完成中断要带的运行时句柄，应等于建上下文那一行的 `rt` |
| `hwq: suspend context <p> (group <u>): CSG <u> suspend deferred (in-flight <u>, fence <llu>, rt <p>): the reservation is not linked -> STATUS_PENDING (defer #<n>)` | `I` | 预留区不可达，只记请求、不发；调度线程在重新可达时发出（`deferred suspend sent`） |
| `hwq: suspend context <p> (group <u>): a suspend is already pending on CSG <u> (sent <u>, origin <掩码>, fence <llu>, now <llu>)[, the resume recorded in between is dropped]; not resent -> STATUS_PENDING` | `I` | 重复调用，不重发；`now` 是完成时要报的栅栏；方括号一段表示两次挂起之间有过一次 `ResumeContext`，它的恢复意图已作废 |
| `hwq: suspend context <p> (group <u>): engine state <ld>, faulted <ld>, hw ok <u>, group state <u>, slot <ld>; no CSG request sent, marked suspended (suspend #<n>)` | `W` | 硬件不可用、引擎不在 `READY` 或已判死、组已不是 `ACTIVE`，按已挂起收 |
| `hwq: suspend context <p> (group <u>): reporting SUSPEND_CONTEXT_COMPLETED with the runtime handle <p>, fence <llu> (report #<n>, log persisted before the report)` | `I` | 前两次报之前写这一行并落盘；日志文件停在这一行表示报这一步出了事 |
| `hwq: suspend context <p> (group <u>): <去向> (fence <llu>, rt <p>, sent <u>, <llu> us after the request)[ then resumed before the completion]; SUSPEND_CONTEXT_COMPLETED reported\|not reported` | `I` | 组离槽后报完成。去向：`suspended`（确认挂起）、`terminated while its suspend was pending`（挂起时发现 CS 故障或到上限改为终止）、`deferred suspend completed …`（推迟中被恢复或组已不在执行）、`suspended for the power-down` 等 |
| `hwq: suspend context <p> (group <u>, rt <p>, fence <llu>): <原因>; SUSPEND_CONTEXT_COMPLETED not reported, the OS timeout detection finishes this suspend (not reported #<n>)` | `W`／`E` | 判定不报：上下文已销毁（`W`）；没有运行时句柄或句柄等于驱动句柄（`E`） |
| `hwsch: switch 2 from Parameters\HwSch: one-shot: written back to 0, switch 1 for this driver load (set 0x<…>, flush 0x<…>)` | `I`／`W` | 一次性开关已写回 0；刷盘失败时升 `W` 并说明复位可能仍读到 2 |
| `hwsch: switch 2 from Parameters\HwSch: one-shot: writing 0 back failed, switch 0 (open 0x<…>, set 0x<…>); hardware scheduling stays off so that a reset cannot repeat on the next boot` | `W` | 一次性开关写不回 0，这一次不打开 |
| `sched: CSG <u> suspend request not acked (group <u>, origin <掩码>, field Ack <x> req <x>, <llu> us, limit <llu> us): escalated to terminate this CSG` | `E` | 到固件确认上限，改为终止这个 CSG；之后报完成 |
| `hwq: resume context <p> (group <u>): <原因>; scheduler thread wakes and rebinds it if it has work (resume #<n>)` | `I` | 恢复；原因三种：清了标记、等 ack 时记下已恢复、本来没有挂起 |
| `hwq: suspend context on device <p>: handle <p> is not a live context of this device -> STATUS_NOT_IMPLEMENTED`；`hwq: resume context …` 同款 | `W` | 句柄不认识，每个 DDI 每种原因只写第一次 |
| `hwq: suspend context <p> (<hw context\|context>, no WDDM group: system / GDI context): nothing on the run list, fence <llu> -> STATUS_SUCCESS`；`hwq: resume context …` 同款 | `I` | 没有组的上下文，每个 DDI 只写第一次 |
| `hwq: reset hw engine node 0: hw context <p> (group <u>) invalidated, collateral <u> -> STATUS_SUCCESS` | `I` | 一个受影响的硬件上下文作废成功；连带位 1 表示旁观者 |
| `hwq: reset hw engine node 0: group <u> has no hw context (legacy or bookkeeping-only context), nothing to invalidate` | `I` | 旧式上下文与只建簿记的上下文不调回调 |
| `hwq: ResetHwEngine: <first engine reset request after the adapter reset\|hw queue fence state changed since the last table> (Tdr.T0 <llu>, stage <u>): <n> hw queue(s), <m> listed, <k> refused fence(s) behind, previous table seen <r> more time(s); per queue: …` | `W` | 栅栏现场表头：整卡复位后的第一次，或现场与上一次写出的表不同；`r` 是上一张表之后现场不变、只计数的次数 |
| `hwq: ResetHwEngine: queue <p> group <u> cs <d> path <u>: fence <p> current <llu>, driver wrote <llu>, OS submitted <llu>, staged <ld>, slack <llu>, held <ld>, refused <llu> at <p> (now <llu>, <n> refusal(s))[ <- …]` | `W` | 一条硬件队列的现场；`held` 是驱动手里未释放的作业数，`refused … (now …)` 是最近被拒的那一笔与它的栅栏地址处现在的值 |
| `… <- the refused submission's fence <llu> has not arrived (refused submission, its fence never arrived; diagnostic only)` | `W` | 被拒那一笔的栅栏仍没到：系统没有替它收尾。只作诊断，驱动不作废上下文 |
| `hwq: reset hw engine node 0: <n> group(s) terminated, <m> hw context(s) invalidated, <k> failed; <a> hw queue(s) whose refused submission's fence never arrived (diagnostic only), fence table <written\|unchanged, only counted> (unchanged #<r>)[: escalate to adapter reset]` | `W`／`E` | 本次复位的汇总 |
| `hwq: reset hw engine node 0: hw context <p> (group <u>) invalidate failed (collateral <u>) -> 0x<…>; escalate to adapter reset` | `E` | 作废回调返回失败 |
| `hwq: resume hw engine node 0: <n> live group(s), <m> on CSG slots (<k> free), ping 100 ms ok; scheduler woken, the remaining contexts keep running under slot scheduling` | `I` | 恢复成功，调度线程被叫醒 |
| `hwq: resume hw engine on device <p>: <原因> (engine state <ld>, HwState <s>, HwOn <u>, faulted <ld> reason <u>, Tdr.Active <ld>) -> STATUS_UNSUCCESSFUL: escalate to adapter reset` | `W` | 恢复判不过；原因六种之一，同一原因只写第一次 |
| `ddi: CollectDbgInfo2 TDR payload: OS reported <n> pending suspend request(s), <m> ready interactive hw queue(s), node <u> engine <u>, completed fence <llu>, submitted fence <llu>; hContext left NULL (hardware scheduling)` | `I` | 3.2 级别下读并记录系统传入的 TDR 载荷 |

## 拒绝与失败

每个硬件调度 DDI 的出口都经 `RkgHwqDdiReturn`（`driver/hwq_calc.c`）换成 dxgkrnl 包装函数认可的值：`SuspendContext`
认可 `STATUS_SUCCESS`、`STATUS_NOT_IMPLEMENTED`、`STATUS_PENDING`，`ResumeContext` 认可前两个，集合以外的失败换成
`STATUS_NOT_IMPLEMENTED`；`ResetHwEngine` 的包装函数不核返回值，原样返回（dxgkrnl.sys 10.0.26100.9444 的反汇编，各包装函数的
地址写在 `driver/hwq.h` 的 `RkgHwqDdiReturn` 声明处）。下表写的是换算之后的返回值，日志写的也是它。

| 情形 | 返回 | 日志写的对象、字段与取值 |
|---|---|---|
| 适配器句柄或入参为空 | `STATUS_NOT_IMPLEMENTED` | 不写日志（其它 DDI 同款） |
| 上下文句柄不认识，或属于另一适配器 | `STATUS_NOT_IMPLEMENTED` | 设备指针、句柄值；每个 DDI 同一原因只写第一次，之后每 64 次一行计数 |
| 上下文没有任务组 | `STATUS_SUCCESS` | 句柄、句柄类型；挂起另写栅栏值；每个 DDI 只写第一次 |
| 发请求时引擎不在运行 | `STATUS_SUCCESS` | 组、引擎状态、判死标志、组状态、槽号 |
| 挂起到固件确认上限仍没确认 | 那次调用返回 `STATUS_PENDING`；这个 CSG 改为终止，组离槽后报完成 | 组、槽号、发起方、`Ack` 与 `Req`、等待微秒数与上限 |
| 完成中断判定不报（已销毁、没有运行时句柄、句柄取错） | 那次调用返回过 `STATUS_PENDING`，之后没有结果；由系统的超时检测收尾 | 驱动句柄、组、运行时句柄、栅栏、原因 |
| 一次性开关写不回 0 | 这一次驱动加载按 0 处理 | 打开与写入的状态 |
| 引擎复位的核心返回失败（开关 `EngineReset` 关、不在 `READY`、判死、整卡 TDR、固件 ping 超时、受害组 `TERMINATE` 不应答、有分页包） | `STATUS_UNSUCCESSFUL` | 单引擎复位那几行 `W`，条件与取值见[单引擎复位](../../recovery/engine-reset/README.md)；系统按整卡复位处理 |
| 作废回调返回失败，或回调表里没有 `DxgkCbInvalidateHwContext` | `STATUS_UNSUCCESSFUL` | 组编号、硬件上下文句柄、连带位、返回码 |
| `ResumeHwEngine` 判不过 | `STATUS_NOT_IMPLEMENTED` | 设备、原因、引擎状态、`HwState`、`HwOn`、判死标志与原因、`Tdr.Active` |
| 节点或引擎序不是 0 / 0 | `ResetHwEngine` 返回 `STATUS_INVALID_PARAMETER`，`ResumeHwEngine` 返回 `STATUS_NOT_IMPLEMENTED` | 两个 DDI 共用一条拒绝门，写设备、节点与引擎序；同一原因只写第一次 |

## 测试

- 主机单测：`pwsh -NoProfile -File test\run-core.ps1`。KMD-HWS-SUSP 覆盖四种现场与动作名，KMD-HWS-SUSP 覆盖作废的两档、恢复的五档、TDR 类型与载荷判定，H52 覆盖完成中断的句柄判定与 `HwSch` 注册值的换算，KMD-HWS-SUSP 覆盖挂起确认后重排跳过的槽，H58 覆盖复位窗口里收尾路径的簿记判定（在槽组用 stage 2，离槽组用 stage 4）。`test\run-sched.ps1` 另覆盖引擎复位窗口里的挂起完成与硬件队列页错误：窗口里压住、关窗之后按组重判补报（`RkgHwqWinSuspendReplayPlan`），页错误只留第一笔载荷。测试细节与开发板判据见 [testing.md](testing.md)。
- 开发板实测（级别 30、开关 1）：系统对一个没有组的上下文调 `SuspendContext`，驱动返回 `STATUS_SUCCESS` 并写 `suspend context <p> (context, no WDDM group: system / GDI context): nothing on the run list, fence 1`；随后调 `ResumeContext`，同样返回成功。
- 开发板实测（级别 30、开关 1，完成中断仍带驱动句柄时）：系统在开机 33～38 秒第一次挂起一个在槽上的有组上下文（栅栏 1），驱动发出 CSG `SUSPEND` 返回 `STATUS_PENDING` 后整机复位，没有转储；两次开机相同。原因见 [design.md](design.md) 的"完成中断的句柄"。带运行时句柄之后的挂起完成、恢复与有组上下文的完整往返未上板。
- 主机单测：`pwsh -NoProfile -File test\run-sched.ps1` 的 `KMD-HWS-SUSP-ENG stuck hw queue` 覆盖栅栏现场的分类与指纹。
- 开发板实测（`HwSch` = 2，一笔呈现提交被拒、返回 `STATUS_NOT_IMPLEMENTED` 之后）：约 4 s 后系统 `QueryDependentEngineGroup`、`CollectDbgInfo reason 0x141`，随即调 `ResetHwEngine`，成功返回后 2～5 ms 调 `ResumeHwEngine`；此后约每 3 s 一对，15 min 以上不停。复位核心每轮报 `nothing outstanding`、没有终止任何组；调用时引擎没有判死（复位核心的判死检查通过）。阻塞项一档只作诊断、不作废；被拒之后系统是否替那笔提交写栅栏，在开发板上未验证。

## 依赖

- 依赖：[槽位调度与优先级](../../scheduling/slot-scheduling/README.md)的绑槽、解绑、`SchedLock` 与 CSG ack 等待。
- 依赖：[单引擎复位](../../recovery/engine-reset/README.md)的核心 `RkgEngineResetRun`（`driver/engreset.c`）与 100 ms ping。
- 依赖：[硬件上下文与硬件队列](../hw-queues/README.md)的 `RKG_HWCTX` 与组上的硬件上下文句柄。
- 被依赖：[故障与恢复](../../recovery/README.md)的引擎复位路径在硬件调度下经本模块作废上下文。

## 本目录的文件

- [design.md](design.md)：挂起与恢复的现场、ack 与超时、完成中断的句柄、一次性开关、引擎复位与作废回调、恢复判定、复位时的栅栏现场、整卡复位窗口里的进程与设备收尾、设计选择。
- [troubleshooting.md](troubleshooting.md)：整机复位时日志能说明到哪一步，挂起、挂起后的重排与复位后进程 / 设备收尾相关的日志现象与处理。
- [testing.md](testing.md)：主机单测 KMD-HWS-SUSP／KMD-HWS-SUSP／H52／KMD-HWS-SUSP 的覆盖、两条开发板测试路线、验证记录。

## 术语

| 术语 | 指代 |
|---|---|
| 挂起栅栏 | 系统在 `SuspendContext` 入参里给的值，完成中断原样带回 |
| 运行时句柄 | 建上下文时系统交给驱动的句柄（`DXGKARG_CREATECONTEXT.hContext`、`DXGKARG_CREATEHWCONTEXT.hHwContext` 的入参），指向系统自己的对象；驱动回给系统的是另一个句柄（驱动句柄） |
| 一次性开关 | `HwSch` = 2：驱动加载时写回 0，只对这一次加载打开硬件调度 |
| 挂起请求 | 写到 CSG 输入页状态域的 `SUSPEND`，固件确认后组离开槽 |
| 连带位 | `DXGK_INVALIDATEHWCONTEXTFLAGS.CollateralDamage`：1 表示这个上下文不是挂死的主因，只是受牵连 |
| 引擎复位 | `ResetHwEngine` 与 `ResumeHwEngine` 这一对；本驱动复用单引擎复位 |
| 阻塞项 | 系统在等的进度栅栏没有人会写的有组硬件队列：最近被拒的那一笔栅栏没到（只作诊断）。判定档见 `driver/hwq.h` 的 `RKG_HWQ_HANG_*`，阻塞项是其中的 `RKG_HWQ_HANG_REFUSED` |
| 栅栏现场 | `ResetHwEngine` 时逐个硬件队列取的栅栏内存值、驱动写过的值、系统提交的值与在手作业数，写成一张表 |
| 挂起标记 | 组上的 `SuspOsSuspended`；置上时绑定扫描跳过这个组 |
| 运行列表 | 系统维护的可调度上下文集合；本驱动用在槽组与离槽组的待发作业实现 |
