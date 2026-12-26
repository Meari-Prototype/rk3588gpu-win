# 抢占的对外接口与观测

## DDI

| 项 | 内容 |
|---|---|
| 函数 | `DxgkDdiPreemptCommand`，实现为 `RkgDxgkPreemptCommand` |
| 原型 | `NTSTATUS (HANDLE hAdapter, const DXGKARG_PREEMPTCOMMAND *)` |
| IRQL | 头文件标 DISPATCH。驱动报 `LowIrqlPreemptCommand = 1`，OS 可在低 IRQL 调。 |
| 入参 | `PreemptionFenceId`、`NodeOrdinal`、`EngineOrdinal`、`Flags`。前三个使用；`Flags` 未使用。 |
| 返回值 | 成功返回 `STATUS_SUCCESS`；`hAdapter` 或参数为空返回 `STATUS_INVALID_PARAMETER`。 |

- 引擎有调度线程且不在 `OFF` 时，函数只记请求并返回成功。`DMA_PREEMPTED` 由调度线程稍后报。
- 没有调度线程时，函数当场报 `DMA_PREEMPTED`。
- 调度线程路径上报的 `NodeOrdinal`、`EngineOrdinal` 固定为 0。同步路径抄入参。
- DDI 经 `RkgLogPreemptCommand` 包装后挂表。
- `DxgkDdiCancelCommand` 恒返回 `STATUS_NOT_SUPPORTED`，因为 `CancelCommandAware = 0`。

## 能力报告

| 字段 | 值 |
|---|---|
| `SchedulingCaps.PreemptionAware` | 1 |
| `SchedulingCaps.LowIrqlPreemptCommand` | 1 |
| `SchedulingCaps.CancelCommandAware` | 0 |
| `SchedulingCaps.HwQueuePacketCap` | 0 |
| `PreemptionCaps.GraphicsPreemptionGranularity` | 200（图元边界） |
| `PreemptionCaps.ComputePreemptionGranularity` | 200（dispatch 边界） |

- 枚举值 100、200 的定义见 `D3DKMDT_GRAPHICS_PREEMPTION_*` 与 `D3DKMDT_COMPUTE_PREEMPTION_*` `[SDK: d3dkmdt.h:1287-1305]`。
- 驱动不报三角形、线程组等更细的档，因为固件对正在执行的 `RUN_*` 的挂起粒度未在本板验证 `[推断]`。

## 日志行

| 级别 | 文本（占位符保留原文） | 含义 |
|---|---|---|
| I | `ddi: preempt fence %u node 0: request handed to the scheduler` | 节点 0 的请求已交给调度线程。 |
| I | `ddi: preempt fence %u node 0: engine not running, nothing in flight; DMA_PREEMPTED now (last completed %u)` | 节点 0 没有调度线程，当场报抢占完成。 |
| W | `ddi: preempt fence %u refused: field NodeOrdinal %u is not a reported node (node count %u) -> STATUS_INVALID_PARAMETER; ...` | 节点序不是报给系统的节点。只写第一次，之后计数。 |
| D、I | `vdec: preempt fence %u on node %u: ...` | 视频节点（1、2）的请求与应答，见[视频作业 › 参考](../../../video/engine/jobs/reference.md)。 |
| I | `preempt: request %u: held %lu partial / %lu not started / %lu already done / %lu paging, %lu dropped; %lu group(s) asked to suspend, %lu kept running (reservation not linked); DMA_PREEMPTED goes out when they are off their slots` | 切表与挂起的摘要。要挂起的组数为 0 时 `DMA_PREEMPTED` 随即报出。 |
| I | `preempt: DMA_PREEMPTED preemption fence %u, last completed %u` | 已发出 `DMA_PREEMPTED`。 |
| I | `preempt: wddm group %u held mid-packet: %lu submission(s) held, in-flight jobs frozen in the suspend buffer until the resubmission (mid_suspend #%ld)` | 组离槽（抢占时被挂起，或切表时已不在槽），未完成作业属于保留项。 |
| I | `preempt: wddm group %u resumed after mid-packet preemption (CSG %lu; mid_resume #%ld)` | 组回槽并从挂起处继续。 |
| I | `preempt: resubmission fence %u on wddm group %u takes over held fence %u (%s); %lu still held, no new job, ring not rewritten` | 重提交认领成功。括号内是 `already executed`、`partially executed` 或 `never started`；`partially executed` 之后写组的去向：`the group stayed on its CSG slot and keeps running`（组没有被挂起）或 `the group resumes where it was suspended`。 |
| W | `preempt: resubmission fence %u on wddm group %u: nothing held for it, queued as a new submission` | 带 `Resubmission` 但组里没有保留项。 |
| W | `preempt: resubmission fence %u on wddm group %u does not match held fence %u (signature): queued as a new submission` | 内容散列对不上，保留项已放弃。 |
| W | `preempt: wddm group %u: %lu held submission(s) (original fence %u..%u) dropped: %s` | 保留项被放弃，末项写原因。 |
| I | `preempt: paging resubmission fence %u takes over held paging fence %u: already executed before the preemption, completed in order without running again` | 认领保留的分页包，不再执行。 |
| W | `preempt: new paging fence %u arrived while %lu held paging submission(s) were never resubmitted: dropped (they were executed once already)` | 保留的分页包被放弃。 |
| W | `preempt: request %u arrived while %u was still waiting; one DMA_PREEMPTED (latest id) will be sent` | 多个请求合并，只报最新请求号。 |
| I | `sched: group %u suspended: CSG %u AS %ld, origin %02lx, ack %llu us` | 挂起确认、组离槽。`origin` 是发起方位图（0x08 抢占，0x10 作业超时的抢占探测，其余见槽位调度），`us` 是从发 SUSPEND 到确认的时长。 |
| E | `sched: CSG %u suspend request not acked (group %u, origin %02lx, field Ack %08x req %08x, %llu us, limit %llu us): escalated to terminate this CSG` | SUSPEND 到上限没确认、也没有待处理的 CS 故障：改为终止这个 CSG。带抢占位时上限是 900 ms。 |
| W | `sched: CSG %u suspend ended (group %u, 0x%08x acked %08x state %u, %llu us) with a pending fatal error\|fault on CS %u (exception 0x%x data 0x%x info 0x%llx): fatal finish this CSG only, treat it as yielded` | 挂起等待结束时这个槽有待处理的 CS 致命错误或故障：只终止这个 CSG，不判引擎死。随后是既有的 `CS_FATAL` / `CS_FAULT` 与 `group %u killed` 行。 |
| W | `sched: CSG %u suspend ended (group %u, origin %02lx, 0x%08x acked %08x state %u, %llu us) with a fault during probe suspend (the job timeout probe does not pass)\|suspend: CS_FAULT on CS mask %02lx while the SUSPEND was in flight (acknowledged by the event round before the check\|written by the residual event pass after the check; …): fatal finish this CSG only, the group is killed as suspended with a pending CS fault` | 挂起在途期间这个槽出过 `CS_FAULT`、判定时事件位已被应答（或判 OK 之后收残留事件时才写出）：同样只终止这个 CSG，杀组原因 `suspended with a pending CS fault`。带作业超时的抢占探测位（`origin` 含 0x10）时写 `probe suspend`，探测不算通过（开发板实测：死循环着色器的探测挂起期间各 CS 报 0x69 逐出超时）。各 CS 的异常码在之前的 `CS_FAULT` 行；判定在 `driver/suspack.h` 的"挂起在途期间的 CS 故障"。 |
| E | `sched: CSG %lu suspend stuck (group %u, …): <判读语>; MMU_INT_RAWSTAT …`（随后三行同前缀） | 挂起升级为终止之前读一次现场。首行给判读结果与 GPU 侧读数，第二行给 PMU 总线空闲应答与显示 IOMMU 状态，第三行给各 AS 的故障状态与在槽组，其后每个有未完成作业的队列一行给环位置与 CS 阻挡原因。判读语分五类：GPU 访问出错、GPU 总线口被请求空闲、显示 IOMMU 停在页错误、执行单元仍在跑、固件不应答。 |
| W | `sched: pre-reset group %u off slot (was %s): held-mid-packet\|held-unstarted (...)` | 复位时带保留工作的不在槽组，计入 groups lost。 |

## 计数器

`sched counts (...)` 行与 `sched mid (...)` 行合起来输出以下字段（`mid_*`、`held_paging`、`susp_escalate`、
`mid_susp_ack_max` 在 `sched mid` 那一行；两行都在 `GPU_LOG_LINE_MAX`（512）以内），只进日志，`0xE01` 的诊断结构不变。

| 字段 | 含义 |
|---|---|
| `preempt` | 收到并交给调度线程的抢占请求数 |
| `removed` | 原路径从退役表摘掉的项数 |
| `reported` | 已发出的 `DMA_PREEMPTED` 数 |
| `mid_preempt` | 走中途抢占路径的请求数 |
| `mid_suspend` | 未完成作业属于保留项的组离槽的次数 |
| `mid_resume` | 上述组回槽的次数 |
| `mid_abandon` | 上述组没等到 RESUME 就被终止的次数 |
| `mid_resub` | 认领到保留项的重提交次数 |
| `mid_skip` | 认领时早已执行完、直接报完成的项数 |
| `mid_drop` | 保留项被丢弃的项数 |
| `susp_escalate` | 挂起到上限（固件确认上限，或抢占的 900 ms 回报期限）仍未确认、改为终止这个 CSG 的次数 |
| `mid_susp_ack_max` | 挂起确认时长最长的一次（µs） |
| `held_paging` | 当前保留在 `HeldPaging` 的分页包项数 |
| `reorder_skip` | 抢占确认离槽时省掉的固件优先级重排次数；离槽等待的读数在另一行 `sched offslot`（见[槽位调度](../slot-scheduling/reference.md#计数器)） |
| `slot_kept` | 被抢占的组回槽时真的回到原槽（`KeepSlot`）的次数。回到原槽＝固件优先级与门铃号不变，恢复只需一次 RESUME ack |

## 上报字段

| 字段 | 含义 |
|---|---|
| `DmaPreempted.PreemptionFenceId` | 调度线程取走的那次抢占请求的号（`RKG_ENGINE.PreemptWaitFenceId`）`[SDK: d3dkmddi.h:1016-1019]` |
| `DmaPreempted.LastCompletedFenceId` | 抢占前最后完成的提交号 `[SDK: d3dkmddi.h:1016-1017]` |
| `DmaPreempted.NodeOrdinal` | 请求所在的节点序（0 = 3D，1 = vdec0，2 = AV1） |
| `DmaPreempted.EngineOrdinal` | 本驱动固定 0 |

- 字段由 `driver/report.c` 的 `RkgReportPreempted` 填，`LastCompletedFenceId` 取该节点的最后上报值（节点 0 是 `LastCompletedFenceId`，节点 1、2 是该引擎的 `VidLastFence`），在该节点的上报锁内读取。
- 节点 0 的抢占完成与完成上报共用一把 `RetireLock`。先报 `DMA_COMPLETED`，后报 `DMA_PREEMPTED`。
- `DMA_COMPLETED` 拒绝不前进的 fence id，避免重复或倒退。
