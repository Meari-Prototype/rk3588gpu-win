# 槽位调度的接口与日志

## 供其它模块调用的函数

| 函数 | 作用 | 调用者 | 说明 |
|---|---|---|---|
| `RkgSchedBindWaitingLocked` | 给有作业的离槽组找槽、绑槽、启动 | 调度线程每轮 | 返回 TRUE 表示还有组在等槽。需要 `HwGate` 共享加 `SchedLock`。 |
| `RkgSchedProcessEventsLocked` | 处理全部在槽组的固件事件，再杀掉不能运行的组 | 调度线程每轮 | 也处理进度超时与残留事件。 |
| `RkgSchedTilerOom` | 处理待应答的 tiler OOM | 调度线程，锁外 | 内部按槽取走 OOM 位，再逐个分配堆。 |
| `RkgGroupKillLocked` | 终止组、解绑、作业带错完成 | 销毁上下文、页错误杀组、事件处理 | 在槽且 `ACTIVE` 时发 TERMINATE 并等 ack；不在槽时只做终止后处理。 |
| `RkgGroupKillVm` | 杀掉某个 VM 的全部在槽组 | 调度线程处理页错误 | 杀组前取回肇事包 fence。 |
| `RkgGroupVmUnlinked` | 预留区脱链时处理某个 VM 的在槽组：空闲的挂起离槽；已发挂起先等原 ack | 分页路径的驱逐钩子（不持锁或只持 `PagingLock`） | 已发请求只等、不收，上限 100 ms。三个出参：挂起离槽数、因有未完成作业留槽数、因其它原因留槽数。 |
| `RkgGroupSuspendGateLocked` | 判定换出、抢占、系统挂起或断电挂起能否写回 CS 现场 | 各挂起路径，持 `SchedLock` | 仅 `RKG_RG_SUSPEND` 允许发 SUSPEND；按原因记录预留区不可达日志。 |
| `RkgBindWatchPublish` | 发布等得最久的未绑槽组，有组在等时布置看护定时器 | `RkgSchedBindWaitingLocked` 每轮末尾 | 持 `SchedLock`；起点为 0 表示没有组在等。 |
| `RkgGroupCanAccept` | 组现在能不能收作业 | 提交路径 | `CREATED`、`ACTIVE`、`SUSPENDED` 都能收。 |
| `RkgCsgStatusUpdateAsyncLocked` | 请求固件刷新各 CS 状态（异步） | 作业超时检查 | 发出不等；下一轮看确认，确认后同步阻塞与空闲位；超过 100 ms 未确认判引擎无响应。 |
| `RkgSchedKillAll` | 引擎停止时收掉全部组 | 引擎停止 | 在槽组尽力 TERMINATE；不在槽的 `CREATED`/`SUSPENDED` 组也终止。 |
| `RkgSchedPreReset` | 复位前收掉在槽组与挂起组 | 复位流程 | ping 超时与 MCU 页错误一个槽都不发 TERMINATE；CSG 应答超时只跳过记了账的槽（`Eng->CsgAckTimeoutMask`）。 |
| `RkgSchedPostReset` | 复位后的清槽 | 复位流程 | 作为最后的处理，不访问硬件。 |

## 注册表开关

四项都在启动设备时读一次，改后要重启设备才生效（`driver/device.c`）。

| 名称 | 类型 | 缺省值 | 取值与作用 |
|---|---|---|---|
| `TimeSliceMs` | DWORD | 50 | 时间片长度，单位 ms。0 关闭轮转，只保留空闲换出。 |
| `FwPrioReorder` | DWORD | 1 | 非 0：HIGH 组参与固件优先级重排。0：不重排，HIGH 按 MEDIUM 档算。 |
| `PriorityProcesses` | REG_MULTI_SZ | 无（只有内建的 `dwm.exe`） | 额外按 HIGH 档调度的进程映像文件名，不分大小写。总字节数上限 1024。 |
| `OomSuspendTestUs` | DWORD | 0 | 诊断注入开关：非 0 时每次回 0 块之后忙等这么多微秒，再对这个组请求一次挂起（发起方 0x80），照样经过 tiler OOM 回复前后的暂缓（见[设计](design.md)的"tiler OOM 回复前后的挂起暂缓"）。上限 5000，超出与不是 DWORD 的值按 0 并写原因。只在回归切片与排障时打开。 |

- 启动日志会打印开关状态：`start device: ... fw prio reorder %lu, priority processes %lu bytes`；`OomSuspendTestUs` 另写一行 `start device: tiler OOM test suspend %lu us (OomSuspendTestUs; 0 = off, …; every SUSPEND is held around a TILER_OOM reply for at most %u us)`，取 0 时是 `I`，否则是 `W`。
- MCDM 变体的服务名是 `rk3588gpuc`，注册表键在 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpuc\Parameters`（`driver/rk3588gpu-mcdm.inf`）。

## 日志行

| 日志 | 含义 |
|---|---|
| `prio map: process %p image %wZ -> HIGH` | 进程映像名命中 HIGH 映射。 |
| `sched: wddm group %u bound: CSG %ld AS%ld fw prio %u, root %llx from %s, ring0 %llx syncobjs %llx (reservation linked)` | 组绑槽并启动成功。 |
| `sched: wddm group %u has work but cannot bind yet: ...` | 预留区未全部链接或根表未到，每组只打一次。 |
| `sched: wddm group %u bind deferred 0x%08x (no free CSG slot / AS, or root not recorded yet); retried every round` | 槽满或 AS 满，下一轮再试。 |
| `sched: wddm group %u bind/start failed 0x%08x (slot %ld state %u)` | 绑槽或启动失败；组在槽时后面带 `kept in slot until reset`。 |
| `sched: group %u suspended: CSG %u AS %ld, ack %llu us` | 换出成功，带 ack 耗时。 |
| `sched: group %u resumed: CSG %lu AS %ld fw prio %u, ack %llu us` | 换入成功，可能换了槽号与 AS 号。 |
| `sched: CSG %u suspend request failed (...), kept in slot until reset` | SUSPEND 没确认，组留在槽里，后续排复位。 |
| `sched: CSG %u %s request timed out (acked %08x)` | START 或 RESUME 没在 100 ms 内确认。 |
| `sched: CSG %u did not %s (state ack %u)` | ack 到了但状态不是 START/RESUME。 |
| `sched: evicted vm %u (process %p) for AS: %u group(s) suspended, AS %ld to LRU, %llu us` | AS 满，按 VM 整组换出成功。 |
| `sched: rotate: group %u out of CSG %u (AS %ld tier %u in-slot %llu ms frozen %u) for group %u` | 时间片轮转换出一个忙组。 |
| `sched: rotate vm %u (process %p) for AS: %u group(s) suspended (tier %u in-slot %llu ms frozen %u), AS %ld to LRU, %llu us` | AS 轮转，按 VM 整组换出。 |
| `sched: fw prio reorder: %s` | 重排后的槽号与固件优先级，格式 `槽:值`。 |
| `sched: fw prio reorder ack timeout (sent %02x unacked %02x), kept in slots until reset` | 重排未确认，排复位，组留槽。 |
| `sched: wddm group %u: job unbound for %llu ms (limit %u ms): %ld of %u CSG slots free; scheduler last woke %llu ms ago (wake bits 0x%lx), now %s for %llu ms; scheduler woken, rechecked every %u ms while the job waits` | `W`。未绑槽看护：这个组的作业等绑槽已超过 500 ms。同一次等待只写一行。`now` 之后是调度线程正在做的步骤，见下表。 |
| `sched: group %u (vm %u) kept on CSG %lu after the reservation unlink: %lu job(s) in flight; a GPU access to the reservation raises an MMU fault and the page-fault path marks the group FATAL_FAULT` | `W`。预留区脱链时组有未完成作业，留在槽上。 |
| `sched: group %u (vm %u) kept on CSG %lu after the reservation unlink: …` | `I`。预留区脱链时组留在槽上的其它原因：已有挂起请求、不是 WDDM 组，或门与硬件不可用、挂起没有发出（`no suspend sent`）。 |
| `sched: group %u (vm %u) on CSG %lu skipped as a swap-out candidate: the reservation of process %p is not linked, …` | 换出挂起门拒绝；组留在槽上，等销毁或重新链接。每个原因前 8 次与此后每 256 次写一行。 |
| `preempt: group %u (vm %u) on CSG %lu cannot be suspended: the reservation of process %p is not linked; no SUSPEND sent; the retire table is already cut, the cut-off packets of this group run to completion and DMA_PREEMPTED does not wait for it (#%ld)` | 抢占挂起门拒绝；退役表此前已切好，这个组留在槽上把被切下的包执行到完成，不计入等待的组数，`DMA_PREEMPTED` 不等它。 |
| `hwq: group %u (vm %u) on CSG %lu cannot be suspended: the reservation of process %p is not linked; no SUSPEND sent, …` | 系统挂起门拒绝；请求进入推迟状态。 |
| `hwq: suspend context %p (group %u): CSG %u suspend deferred (… no ack deadline) -> STATUS_PENDING (defer #%ld)` | 系统挂起已记录运行时句柄与栅栏，但尚未发请求，也没有 ack 截止时刻。 |
| `sched: group %u (vm %u) on CSG %lu waiting for the already-sent %s suspend ack before the reservation unlink (limit %u ms)` | 脱链等待抢占或系统路径已发的挂起确认，不重发、不收 ack。 |
| `sched: group %u (vm %u) on CSG %lu waited %llu us for the already-sent %s suspend ack before the reservation unlink; continuing without collecting the ack` | `W`。脱链等待达到 100 ms 仍未确认；分页仍然继续，原发起路径处理该请求。 |
| `hwq: suspend context %p (group %u): CSG %u deferred suspend completed by ResumeContext … group left on the slot; SUSPEND_CONTEXT_COMPLETED %s` | 推迟期间系统已恢复上下文；清请求后报完成，组留在槽上运行。 |
| `sched: group %u CSG %lu SUSPEND (origin %02lx) held: queue %lu, %s (hold #%ld)` | `I`。tiler OOM 回复前后暂缓：原因是 `the firmware has not taken the doorbell of the last TILER_OOM reply`（门铃没确认）或 `incremental rendering after its no-chunk TILER_OOM reply is still running`（回 0 块之后增量渲染没结束），或两者。前 8 次与此后每 64 次写一行。 |
| `sched: group %u CSG %lu held SUSPEND (origin %02lx) sent after %llu us: queue %lu TILER_OOM pending %u, job progress %u, doorbell pending %u (released #%ld)` | `I`。暂缓的条件解除、发出；三项是那条队列此刻的输入：再报了 TILER_OOM、作业完成过、门铃未确认。前 8 次与此后每 64 次写一行。 |
| `sched: group %u CSG %lu SUSPEND (origin %02lx) held %llu us, the cap of %u us: sent while queue %lu still waits (%s; cap #%ld)` | `W`。暂缓到 100 ms 上限，照发。第 1 次与此后每 64 次写一行。 |
| `sched: TILER_OOM group %u CSG %ld CS %u not replied: a SUSPEND (origin %02lx) is in flight, …` | `I`。挂起在途时不回复；分到的块还回堆，事件随解绑作废，恢复后固件再报。前 8 次与此后每 64 次写一行。 |
| `sched: oom suspend test #%ld: group %u CSG %lu SUSPEND requested %lu us after the no-chunk TILER_OOM reply: %s` | `I`。诊断注入开关 `OomSuspendTestUs` 发了一次挂起请求，`sent` 是当场写出，`held` 是进了暂缓。前 8 次与此后每 64 次写一行。 |
| `sched: the round took %llu us (limit %u ms): stopped in "%s" for %llu us, the wake was %llu us late (woke why 0x%lx); %lu slow round(s) so far, a line every %u ms for rounds of this size` | `W`。调度线程的一轮超过 `RKG_SCHED_STALL_MS`（500 ms）：行里是该轮的时长、最久的一步与在这一步停了多久、醒来比等待到期晚了多少、该轮的唤醒位、到这一行为止的慢轮数。同量级的慢轮每 `RKG_SCHED_STALL_LOG_MS`（10 s）一行，更长的一轮（新纪录）不受限速。判定 `RkgSchedStallPlan` |

未绑槽看护行里调度线程的步骤（`RKG_ENGINE.SchedPhase`）：

| 步骤的英文原文 | 含义 |
|---|---|
| `waiting for a wake` | 等唤醒或超时 |
| `taking events, page faults and the preempt request` | 取事件、页错误与抢占摘包 |
| `taking HwGate and SchedLock, or binding and pushing under them` | 等 `HwGate` 与 `SchedLock`，或持锁处理事件、绑槽与推入 |
| `no-group submissions and retire reports` | 无组队列的提交与退役上报 |
| `tiler OOM, group release, watchdog and counters` | tiler OOM、组释放、看门狗与计数行 |
| `log persist at the end of the round` | 轮末的日志落盘 |

调度线程的唤醒位里，`0x800`（`RKG_WAKE_BINDWATCH`）表示未绑槽看护到期。

## 计数器

计数器只进日志，不升 `0xE01` 的 ABI。汇总行由调度线程在 persist 点打印。

| 字段 | 含义 |
|---|---|
| `bind` | 绑槽并成功启动的次数。 |
| `wait` | 有作业但绑不上槽的组数，每组只计一次；原因可能是预留区或根表未就绪，也可能是槽或 AS 满。 |
| `fail` | 绑槽或启动失败的次数。 |
| `suspend` | SUSPEND 确认并解绑成功的次数。 |
| `timeout` | SUSPEND 没确认的次数，组留槽并排复位。 |
| `resume` | RESUME 确认、组回 `ACTIVE` 的次数。 |
| `evict_for_as` | 按 VM 整组换出、腾出 AS 的次数。 |
| `bind_as_full` | 找到空槽但 AS 满的次数。 |
| `prio_reorder` | 固件优先级重排的次数，含回到现公式的那次。 |
| `prio_map` | 映像名命中 HIGH 映射的上下文数。 |
| `rotate` | 时间片轮转换出单个组的次数。 |
| `rotate_vm` | AS 轮转按 VM 整组换出的次数。 |
| `frozen_max` | 一次换出时冻结的作业数最大值。 |
| `stop_offslot` | 引擎停止时收掉的、不在槽的 `CREATED`/`SUSPENDED` 组数。 |
| `reorder_skip` | 系统抢占确认离槽时省掉的固件优先级重排次数（见 design.md 的"固件优先级公式与重排"的例外）。 |
| `slot_kept` | 被系统抢占的组回槽时真的回到原槽的次数（`KeepSlot`）。 |

离槽等待另有一行 `sched offslot (<原因>): submit <n> back <n> us <n> max <n> idle_keep <n> slot_kept <n> reorder_skip <n>`，
与上面这行分开打：`GPU_LOG_LINE_MAX` 是 512 字符，而板上实测 `sched counts` 原本被截在 510 字符（完整格式串约 601），
加进去的字段永远打不出来；同一原因把 `mid_*` 与 `held_paging`/`susp_escalate` 挪到 `sched mid (<原因>): …` 一行。
`submit` 是落在不在槽的组上的提交笔数（一段等待只计第一笔）、`back` 是其中的组真的回到槽上的次数、`us`／`max` 是等待时长
的累计与最长一次。一段等待的起算在提交入口（不持 `SchedLock`，用 `InterlockedCompareExchange64`）与绑槽扫描（持 `SchedLock`）
两处都计数，清账只在绑上 / RESUME 成功时取走，因此 `back` 不会大于 `submit`。

## 查询字段

- `DEVICE_INFO` 的 `csg_slots_total` 是槽位总数，`csg_slots_used` 是当前占用的槽数。
- `DEV_QUERY` 的 `CSIF_INFO` 给出 `csg_slot_count`、`cs_slot_count` 等固件能力值。
- `DEV_QUERY` 的 `GROUP_PRIORITIES_INFO` 当前只报 LOW 和 MEDIUM 可用的位图，没有跟上 HIGH 的放开。
- 组状态查询 `GROUP_GET_STATE`（`0xC0A`）：驱动按 `hContext` 找到组，回三个状态位（`TIMEDOUT` 0x1、`FATAL_FAULT` 0x2、`INNOCENT` 0x4）与有致命错误的队列掩码 `fatal_queues`；字段与校验见[渲染类 Escape 的 0xC0A GROUP_GET_STATE](../../uapi/render-escapes/reference.md#0xC0A%20GROUP_GET_STATE)。
