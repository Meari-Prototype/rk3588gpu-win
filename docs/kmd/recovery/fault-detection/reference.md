# 故障检测的接口与开关

本文写故障检测的注册表开关、复位原因码、日志行、计数器、诊断入口与超时常量。

## 1. 注册表开关

| 名称 | 取值 | 缺省 | 生效时机 | 说明 |
|---|---|---|---|---|
| `Parameters\JobTimeoutMs` | 100～600000，单位 ms | 5000 | StartDevice 读一次 | 队列无进展的判定阈值（`GpuReadStartParams`） |
| `Parameters\StallKickMs` | `REG_DWORD`，0 = 关 | 10 | StartDevice 读一次 | 队列停滞时写全局门铃寄存器的周期（`GpuReadStartParams`） |
| `Parameters\LiveLog` | 0 / 1 | 0 | 驱动加载时读一次 | 日志文件是否打开；见[内核日志](../../diagnostics/kernel-log/README.md) |

- 看门狗周期没有注册表开关，固定为 12000 ms（`RKG_WATCHDOG_MS`）；当前值经 `rkgpu_device_info.watchdog_ms` 只读报出。
- 100 ms 级的 ack 与命令超时是编译期常量，不能调。

## 2. 复位原因码

| 值 | 名称 | 谁产生 | 处理 |
|---|---|---|---|
| 0 | `RKGPU_RESET_NONE` | 初值 | — |
| 1 | `RKGPU_RESET_PING_TIMEOUT` | 看门狗 ping 失败 | 判死 |
| 2 | `RKGPU_RESET_CSG_ACK_TIMEOUT` | CSG 请求 ack 超时、ack 状态坏 | 判死 |
| 3 | `RKGPU_RESET_FLUSH_TIMEOUT` | 清缓存超时 | 判死 |
| 4 | `RKGPU_RESET_AS_TIMEOUT` | AS 命令超时 | 判死 |
| 5 | `RKGPU_RESET_CS_UNRECOVERABLE` | `CS_FATAL` 类型 `0x41` | 判死 |
| 6 | `RKGPU_RESET_MCU_FAULT` | AS0 页错误 | 判死 |
| 7 | `RKGPU_RESET_MANUAL` | `ENGINE_CTL` 的 `RESET` | 调度线程慢复位 |
| 8 | `RKGPU_RESET_TDR` | VidSch 自己判的超时 | TDR 用 |
| 9 | `RKGPU_RESET_ENGINE` | 单引擎复位成功 | 只记原因 |

- 1～6 号只置 `Faulted`，不置 `ResetPending`。
- 8 号不在 `rkgpu_uapi.h` 的枚举里，只在驱动内部使用（`driver/render.h` 的 `RKGPU_RESET_TDR`）。
- `FaultReason` 保存 1～6 号原因，供 TDR 的 ②③ 使用（`RkgDxgkResetFromTimeout`）。

## 3. 日志行

| 级别 | 文本 | 含义 |
|---|---|---|
| `D` | `watchdog: ping req %08x ack %08x acked after %llu us (by irq\|poll)` | 一次 ping 成功 |
| `E` | `watchdog: ping req … TIMEOUT …` | 一次 ping 失败 |
| `E` | `watchdog: FW ping timeout (0x…), scheduling a reset` | 看门狗排复位（原因 1） |
| `E` | `reset: <原因>: engine faulted, completions stopped, waiting for the VidSch TDR` | 引擎判死，第一次置位时记 |
| `W` | `reset: requested (<原因>)` | 手动复位入队 |
| `E` | `sched: CSG %u %s request timed out (acked %08x)` | CSG 启动或恢复的 ack 超时 |
| `E` | `sched: CSG %u status update request timed out` | 状态刷新 ack 超时 |
| `W` | `sched: CSG %u terminate request not acked in %u ms (group %u): <判读>; req %08x ack %08x status_state %08x doorbell req %08x ack %08x CS doorbell req %08x ack %08x hw on %u iface ready %u faulted %u; clearing the slot's events and retrying once (%u ms)` | TERMINATE 第一次没确认：判读（`RkgErCsgAckVerdict`）与那一刻的现场。收走这个槽的事件位、重翻门铃再发一次 |
| `E` | `sched: CSG %u terminate request timed out (group %u): <判读>, waited %llu us, kept in slot until reset` | 杀组时 TERMINATE 两次都没确认，升级成判死。判读取值：`doorbell still pending (the firmware has not taken the request yet)`（门铃未被固件取走：`doorbell req` 的这一位与 `ack` 不同）、`doorbell taken (req bit == ack bit) but the state field did not change`（门铃已被取走、状态域没变：这一位与 `ack` 相同）、`events still unacked on that slot`（事件位没取走）、`the hardware is not running`（硬件不在跑或引擎已判死）。门铃是翻位信号：响门铃把 req 位写成与 ack 相反，固件取走一次才把 ack 抄成同一个值（`driver/csffw.c` 的 `CsfToggleReqs`；参考 `ref/linux/panthor/panthor_fw.h` 的事件位定义、`panthor_fw.c` 的 `panthor_fw_csg_wait_acks`） |
| `I` | `sched: CSG %u terminate ack detail: req %08x ack %08x status_state %08x; doorbell req %08x ack %08x; CS doorbell req %08x ack %08x; unacked events %08x; hw on %u iface ready %u faulted %u` | 与上一行同一时刻的原始读数 |
| `I` | `sched: CSG %u terminate confirmed on retry #%u (group %u), %llu us after the first attempt` | 重发的那一次确认了：组当场离槽，不判死 |
| `I` | `sched: CSG %u terminate pre-request: ack state %u (%s) req %08x ack %08x; drain %s in %llu us, unacked req bits: %s; status_state %08x, the drain waited up to %u ms` | 发 TERMINATE 之前的那一刻：`ack` 的状态域与名字（`2 (SUSPEND)` = 固件上一次接受的是挂起）、该槽的 `req`/`ack`、把状态域以外的请求位收干净的结论（`clean` / `timed out`）与耗时 µs、仍未应答的位（按名字枚举，`none` = 收干净了）、`status_state`。这一段是按参考实现补齐的前置步骤（panthor 离槽前先做一次 STATUS_UPDATE 往返、kbase 离槽前先收 SYNC_UPDATE），不是已证实的根因 |
| `I` | `sched: CSG %u TERMINATE on a group parked in SUSPEND (group %u): RESUME %s after %llu us, then TERMINATE` | 请求之前那一刻 `ack` 的状态域是 `SUSPEND`：先写 `RESUME` 等它的 ack，再写 `TERMINATE`（定因见下一条）。`acked` / `not acked` 是 RESUME 那一步的结论，后面跟的是它花了多少 µs |
| `I` | `X-T497 term-attempt slot=%u group=%u try=%u req %08x ack %08x state req=%s ack=%s unacked req bits: %s; status_state %08x doorbell %08x/%08x slot doorbell %08x/%08x hw on %u iface ready %u faulted %u` | TERMINATE 超时那一刻的整槽读数（长期留下的那一行；次序探针的第二行与每种次序的结论行已按定因删掉）。`try` 是第几次写：1 = 首次（100 ms）、2 = 20 ms 重发之后。门铃是翻位信号，`doorbell req` 的这一位与 `ack` 相同 = 固件已经取走了这次请求。板上三份超时的签名是 `state req=TERMINATE ack=SUSPEND` + `status_state 00000001`（IS_IDLE）+ 门铃两位相同：门铃送到了、固件没做这次转换——所以终止前要先 RESUME（开发板实测：先恢复再终止 194 µs 应答；先等空闲再终止 20.8 ms 仍不应答） |
| `E` | `sched: invalid state %u on CSG %u` | 固件回的状态值非法 |
| `W` | `sched: CS_FATAL group %u CSG %u CS %u: exception 0x%x data 0x%x info 0x%llx` | 命令流致命事件 |
| `W` | `sched: CS_FATAL group %u CSG %u deferred by the test hook (%u ms)` | 测试钩子第一次压住致命错误（事件位保持未确认） |
| `I` | `sched: CS_FATAL group %u CSG %u deferral expired without a suspend, processing it now` | 到时限仍未遇到挂起，按原路径处理 |
| `W` | `sched: CS_FAULT group %u CSG %u CS %u: …` | 命令流故障事件，不判死 |
| `W` | `sched: CSG %u progress timeout (group %u)` | 固件进展计时器到期 |
| `I` | `sched: group %u killed (destroyed %u timedout %u fatal_queues %08x) cause %s, report %s` | 杀组完成。`cause` 是杀组原因（`job timeout`、`suspend timeout`、`firmware progress timer`、`CS fatal error`、`suspended with a pending CS fault`、`tiler heap growth failed`、`hw queue could not be stopped`、`bind or start failed`、`page fault`、`context destroyed`、`virtual machine closed`），`report` 是杀组之后的上报（`none`、`none (no hw context)`、`GPU_ENGINE_TIMEOUT`、`DMA_PAGE_FAULTED`），规则见 [design.md](design.md) 第 3.4 节 |
| `E` | `hwq: GPU_ENGINE_TIMEOUT (node 0 engine 0): group killed by the driver (%s) (engine timeout #%ld)` | 硬件调度下杀组之后的锁外补报；括号里是这次补报所覆盖的第一个杀组原因 |
| `W` | `sched: %s: group %u has no hw context (legacy or bookkeeping-only, hwsch %u): the OS is not asked to invalidate one and no GPU_ENGINE_TIMEOUT is reported, existing rules apply (no-context #%ld)` | 硬件调度下被杀的组没有硬件上下文，开头是杀组原因；第一次写出，之后只计数 |
| `W` | `hwq: reset hw engine node 0: %u group(s) killed by the driver (timeout or job error) wait for their hw context to be invalidated, added to the victim list as culprits` | `ResetHwEngine` 把带"待作废"标记的被杀组补进受害组快照 |
| `W` | `killed: DMA_PAGE_FAULTED fence %u: the group was killed by the driver (%s), its work was dropped (vendor code %u, va 0, no reset requested; fence source: %s, original fence %u), process %p` | 软件调度下杀组故障到退役表头、报出 `DMA_PAGE_FAULTED`；来源是失败作业的退役项、认领保留项的重提交或这个上下文的下一次提交 |
| `W` | `killed: wddm group %u (context %p) was killed by the driver (%s) with no submission left to carry the error: DMA_PAGE_FAULTED goes out with the next submission of the context (no-submission kill #%ld)` | 软件调度下被杀的组没有带退役项的作业，故障记给下一次提交 |
| `I` | `sched: stall kick #%ld: doorbell 0 (group %u queue %u no progress for %llu ms; firmware re-evaluates SYNC_WAIT)` | 第 1 次与每第 64 次停滞门铃 |
| `W` | `sched: job timeout: group %u CSG %ld|off slot queue %u seqno … extract … insert …, blocked reason %u scoreboards %08x, idle %02x blocked %02x, waited %llu ms, suspends %u, deadline %llu (100 ns); killing the group` | 作业超时，随后杀组；同一个组只写一次 |
| `W` | `sched: job timeout diag #%ld: CSG %lu group %u[ (timed out)] state %u fw prio %u: ep_req %08llx status_ep_cur %08x status_ep_req %08x resource_dep %08x status_state %08x, in-flight queues %02lx, suspend in flight %u, refreshed %u` | 作业超时的端点行，每个在槽 CSG 一行，写在杀组行之前。`(timed out)` 标出超时组；`in-flight queues` 是有未完成作业的队列的位掩码；`refreshed 1` 只出现在超时组所在的槽（超时检查刚发过 `CSG_STATUS_UPDATE`），别的槽是 `refreshed 0`，取值是固件上一次刷新时的 |
| `W` | `sched: job timeout diag #%ld: group %u CS %lu: req_resource %08x blocked reason %u scoreboards %08x status_wait %08x cmd_ptr %llx, extract %llx insert %llx` | 作业超时的命令流行，紧跟所属 CSG 的端点行，每个有未完成作业的 CS 一行 |
| `W` | `sched: job timeout diag #%ld: group %u queue %lu since its last progress: in slot %llu ms = runnable %llu ms + suspend request in flight %llu ms (%llu ms of it not counted against the timeout), %lu suspends; CS instruction pointer between suspends: moved %lu unchanged %lu (last %llx); deadline renewed %lu time(s) while another queue of the group could run, %lu time(s) while another group held the endpoint, preemption probe passed %lu time(s)` | 作业超时的构成行，超时队列一行。括号里是挂起请求在途的时长中已经加回剩余超时的部分，上限是一份 `JobTimeoutMs`；末尾三个数是自最近一次进展以来硬件调度下到期没判死的次数（依次是 `SYNC_WAIT` 按组续期、等资源续期、抢占探测确认；[design.md](design.md) 第 3.7 节） |
| `I` | `sched: job timeout: group %u CSG %lu queue %lu waits in SYNC_WAIT with no progress for %llu ms while queue(s) %02lx of the same group can still run (in flight %02lx, idle %02lx, blocked %02lx, executing %02lx): progress is judged per group, deadline renewed by %lu ms, renewal %lu of this queue (renewal #%ld)` | 硬件调度下到期的队列在 `SYNC_WAIT`、同组还有能运行的队列：续一份超时，不杀组。前 8 次与之后每 64 次写 |
| `I` | `sched: job timeout: group %u CSG %lu queue %lu waits for an engine resource (blocked reason %u) with no progress for %llu ms while no CS of the group executes and group %u on a slot holds the endpoint (status_ep_cur %08lx) and keeps moving: the wait is legitimate queueing behind that group, deadline renewed by %lu ms, resource renewal %lu of 6 of this queue (renewal #%ld)` | 硬件调度下到期的队列自己在等引擎资源（阻塞原因 5）、本组没有 CS 在执行、另一个在槽组占着端点并有进展：续一份超时，不杀组。`group %u` 与 `status_ep_cur` 是占着端点的那个组与它的 `CSG_STATUS_EP_CURRENT`。连续第 7 次到期不再续期、照旧杀组。前 8 次与之后每 64 次写 |
| `W` | `sched: job timeout: group %u CSG %lu queue %lu still waits for an engine resource (blocked reason %u) after %lu resource renewal(s) of at most 6 (group %u on a slot holds the endpoint, status_ep_cur %08lx): the wait has used up its budget, the group is killed (#%ld)` | 等资源的续期已用满上限（`RKG_JT_RES_RENEW_MAX` 6 次、30 s）：到期时不再续期，随后杀组（杀组行本身照旧写）。写在杀组行与诊断行之前，前 8 次与之后每 64 次写 |
| `I` | `sched: job timeout probe: group %u CSG %lu queue %lu no progress for %llu ms while CS %02lx execute(s) (endpoints in use, waiting on scoreboards): SUSPEND sent\|merged into the pending request\|held (tiler OOM reply) as a preemption probe instead of killing the group (origin %02lx); acked within %u ms = not hung, new deadlines; not acked = suspend timeout, the group is killed (probe #%ld)` | 硬件调度下到期、组里有 CS 在执行：发抢占探测。前 8 次与之后每 64 次写 |
| `I` | `sched: job timeout probe passed: group %u left CSG %lu %llu us after the SUSPEND, it can be preempted and is not hung; queues %02lx keep their work and get a new %lu ms timeout from the resume, the group goes back on a slot (pass #%ld)` | 抢占探测确认，紧跟 `sched: group … suspended: … origin` 带 0x10 的一行。探测不确认时是 `suspend request not acked (… origin` 带 0x10 `…, limit 1700000 us)`，随后杀组行的原因是 `suspend timeout` |
| `W` | `sched: job timeout: group %u CSG %lu has CS %02lx executing but the reservation of process %p is not linked: a SUSPEND would write the CS state back into it, so no preemption probe; the group is killed (#%ld)` | 硬件调度下到期、组里有 CS 在执行，但挂起门不开：照旧杀组 |
| `W` | `vm: AS%u AS_ACTIVE bit stuck (AS_STATUS %08x), reset scheduled` | AS 命令超时（原因 4） |
| `E` | `vm: flush caches (GPU_CMD %08x) TIMEOUT, rawstat … status …, reset scheduled` | 清缓存超时（原因 3） |
| `I`/`W` | `ddi: QueryEngineStatus node %u engine %u: responsive %u (oldest in-flight queue idle %lu ms, job timeout %u ms…)` | 引擎响应查询的回答 |
| `W` | `ddi: <DDI 名> -> 0x…` | DDI 返回失败时才记 |

- `GpuDumpState` 在 ping 超时时追加 4～5 行 `W dump (watchdog ping timeout): …`，内容是 MCU、GPU、中断、故障寄存器和固件接口页。

## 4. 计数器

| 计数器 | 位置 | 含义 |
|---|---|---|
| `reset_count` | `rkgpu_device_info.reset_count` | 成功复位次数 |
| `last_reset_reason` | `rkgpu_device_info.last_reset_reason` | 最近一次复位原因 |
| `watchdog_ms` | `rkgpu_device_info.watchdog_ms` | 看门狗周期 |
| `job_timeout_ms` | `rkgpu_device_info.job_timeout_ms` | 作业超时 |
| `StallKicks` | `RKG_ENGINE` | 累计写了几次停滞门铃，只进日志 |
| DDI 计数 | `GPU_DEVICE.Diag.Ddi[]` | 每个 DDI 入口被调次数，StopDevice 开头打成一行 |

## 5. 诊断入口

- `gpudiag engine info` 读 `rkgpu_device_info`，其中 `resets` 与 `last reason` 来自上面的两个计数器。
- `ENGINE_CTL`（Escape）的 `RKGPU_ENGINE_OP_FAULT_INJECT`（op 4）按入参原因调 `RkgResetRequest`，用来在板上走判死路径。
- 故障注入只接受 READY 引擎与原因 1～6；`flags` 必须为 0。
- `ENGINE_CTL` 的 `RKGPU_ENGINE_OP_DEFER_FATAL`（op 5）是只供测试的推迟钩子：入参 `timeout_ms` 是推迟毫秒数（1～500，超范围回 `STATUS_INVALID_PARAMETER`），一次性推迟调度线程读到的下一个 CS 致命错误；闸门同 op 4（管理级 + Level 2、READY 引擎、`flags` = 0）。设定与到期处理见[单引擎复位 › 做法与开关](../engine-reset/README.md#做法与开关)。

## 6. 超时常量

| 项 | 值 | 用途 |
|---|---|---|
| `RKG_WATCHDOG_MS` | 12000 ms | 看门狗周期 |
| `GPU_TIMEOUT_PING_MS` | 100 ms | 等 ping 的 ack |
| `RKG_CSG_ACK_TIMEOUT_MS` | 100 ms | 等 CSG 的 ack |
| `RkgHwqFwTimeoutMs(RKG_HWQ_FW_TIMEOUT_LOWEST_KHZ)` | 3030 ms | 拆在槽硬件队列时等 `CS_ACK` 到 `START`、`STOP`（kbase 的 `CSF_FIRMWARE_TIMEOUT` 按 198 MHz 换算，见[硬件队列 › 拆除](../../hw-scheduling/hw-queues/design.md)） |
| `GPU_TIMEOUT_FLUSH_MS` | 100 ms | 等清缓存完成 |
| `GPU_TIMEOUT_AS_US` | 100000 µs | 等 AS 命令完成 |
| `RKG_JOB_TIMEOUT_MS` | 5000 ms | 队列无进展 |
| `RKG_STALL_KICK_MS` | 10 ms | 停滞门铃周期 |
| `RKG_RESET_CTL_POLL_MS` | 20 ms | 慢复位等 `CtlLock` 的每轮超时 |
| `RKG_RESET_MANUAL_POLL_MS` | 10 ms | 手动复位查结果的间隔 |
