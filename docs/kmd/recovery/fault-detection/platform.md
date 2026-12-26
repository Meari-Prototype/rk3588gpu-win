# 故障检测的外部行为

本文写本模块用到的固件请求应答做法、Windows 侧的接手规则与板上实测值。事件位、异常码与阻塞原因的编码见外部文档。

## 1. 固件接口的请求与应答

- 全局接口的请求位、应答位、`GLB_PING`（bit8）与 JOB 的 `GLOBAL_IF` 见 [CSF 固件格式与接口 › 全局接口](../../../external/mali-g610/firmware-csf.md#全局接口)。
- 本模块写全局门铃寄存器（doorbell 0）后直接轮询 ack，不依赖中断（`GpuIfacePing`）。
- CSG 的请求与应答都在槽的接口页里；状态域与两个请求位的定义见 [CSF 固件格式与接口 › CSG 接口](../../../external/mali-g610/firmware-csf.md#CSG%20接口)。
- CSG 的 ack 等待节奏：先忙等约 2 ms，之后每 1 ms 轮询，总上限 100 ms。acked 位不全时状态域整个不算（`RkgCsgWaitAcks`）。
- 固件不会因为 CPU 改了同步对象而重查挂起的 `SYNC_WAIT`，但会因全局门铃寄存器重查（`RkgSchedCheckTimeoutsLocked`）。

## 2. CS 的事件与状态

- CS 的事件位、异常类型、阻塞原因与 scoreboard 位图的定义见 [异常与故障码 › CS 的事件](../../../external/mali-g610/faults.md#CS%20的事件)与同文件的 [异常与故障码 › CS 的阻塞原因](../../../external/mali-g610/faults.md#CS%20的阻塞原因)。
- 命令环的输出区给出 `extract`。驱动用它判断队列有没有前进（`RkgQueueCheckCompletionLocked`）。
- 固件的进展计时器由驱动在全局初始化时按 [定时器字段](../../../external/mali-g610/firmware-csf.md#定时器字段)的固定值写入（`GpuIfaceGlobalInit`）。
- 到期时固件给 CSG 发的进展事件见同节。固件把配置值换算成多少秒由固件决定，未在板上确认 `[推断]`。
- AS0 的页错误表示 MCU 的地址空间出错，按整机故障处理（`driver/vm.c` 的 `RkgVmFaultsTake`，由 `driver/group.c` 的 `RkgSchedHandleMmuFaults` 调）。

## 3. Windows 侧的接手规则

- 判死后 fence 不推进，VidSch 进 TDR（`RkgSchedThread` 的 `Faulted` 门）。
- 队列被判为 `SYNC_WAIT` 阻塞且 `status_scoreboards` 为 0 时不续期：到期照样按作业超时杀组。组被换出时，这样的队列在整组都空闲或阻塞时计时不停，离槽组同样到期，与 panthor 的 `group_is_idle` 同口径（`RkgJobTimeoutKeepsRunning`）。
- 杀组只终止这个组：未完成作业带 `STATUS_IO_TIMEOUT`、待发作业带 `STATUS_CANCELLED` 按序退役，GPU 端 syncobj 写成最后的 seqno、status = `~0`，因此 `DestroyContext` 不再等它的完成事件（`RkgGroupKillLocked`）。桌面静止时系统仍先按 `TdrDelay`（2 s）判超时；作业超时是第二道（5 s）。
- 桌面在 GPU 上合成时的完整链条见 [TDR 复位与重启 › 桌面在 GPU 上合成时的抢占](../tdr/platform.md#5.%20桌面在%20GPU%20上合成时的抢占)。
- 系统规则见 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)，诊断调用与缓冲见[复位诊断信息](../reset-diagnostics/README.md)。

## 4. 板上实测

| 项 | 值 |
|---|---|
| 看门狗周期 | 相邻两次 ping 相隔 12.000 s |
| ping 的 ack 延迟 | 37～40 µs，由中断唤醒 |
| ping 超时 | 没有在板上真实触发过；只走过故障注入 |
| 引擎判死到 `ResetFromTimeout` | 约 3.8 s（注入 226.72 s，复位 230.51 s） |
| 判死时的复位原因 | `pre-reset (reason 1) … (no terminate: FW unresponsive)` |
| 判死标志的清除 | `engine fault flag cleared by RestartFromTimeout` |
| 作业超时 | 一行 `sched: job timeout: group <g> queue <q> … blocked reason <r> scoreboards <s>, waited <ms> ms, deadline <t> (100 ns); killing the group`；同一组只写一次 |
| 桌面有活动时的作业超时 | 组里只有一个队列、`SYNC_WAIT` 无 scoreboard：约 5 s 后杀组，fence 带错退役，没有超时恢复 |
| 停滞门铃 | 第 1 次在无进展 23 ms 时写，第 64 次在 1022 ms 时写 |
| CSG ack 超时 | 没有在板上触发过 |
| 清缓存、AS 命令超时 | 没有在板上触发过 |
| 固件进展计时器事件 | 没有在板上观察到 |
| AS0 页错误 | 没有在板上触发过 |
| `CS_FATAL` | 只在页错误测试里见过 `exception 0x48`，不是 `0x41` |
