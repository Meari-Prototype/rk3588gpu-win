---
id: KMD-RCV-DET
title: 故障检测
paths:
  - driver/reset.c
  - driver/iface.c
  - driver/group.c
  - driver/vm.c
  - driver/submit.c
  - driver/killplan.h
  - driver/hwq_calc.c
  - driver/jobtimeout.h
  - driver/ddi_tdr.c
  - driver/hw.c
  - driver/render.h
---
# 故障检测

引擎运行时，驱动持续检查固件应答、命令确认和队列进展。检查失败时它把引擎判死，停止上报完成，等 Windows 的 TDR 复位。

## 职责

- 每 12 s 向固件发一次 ping，100 ms 内没有 ack 就判死引擎（`RkgWatchdogRun`、`GpuIfacePing`）。
- 等 CSG 状态、端点配置和状态刷新请求的 ack，超时 100 ms（`RkgCsgWaitAcks`、`RkgCsgStartLocked`）。
- 等清缓存和 AS 命令完成，超时都是 100 ms（`RkgAsWaitReady`、`RkgFlushCaches`）。
- 读 CS 的 fatal 与 fault 事件，读 CSG 的固件进展计时器事件（`RkgSchedProcessEventsLocked`）。
- 软件调度的 CSG 挂起超时导致未完成提交被丢弃时，终止任务组，暂停节点的完成与抢占上报，等 Windows 发起 TDR。Windows 根据单引擎复位的中止栅栏范围标记设备丢失。复位失败时升级整卡复位。
- 连续挂起不设最小间隔：上一次单引擎复位成功之后不久又挂起，照样先走单引擎复位，应用收到 `device_hung`，DRED 有节点；连续挂起由 Windows 的每进程上限处理，固件不应答 ping 或受害组的 `TERMINATE` 时复位返回失败，升级整卡复位。`d3d12probe -hang` 的两个适配器背靠背各挂起一次，软件调度与硬件调度下都是两次单引擎复位，末行 `RESULT pass=18 fail=0 exit=0`（判据见 [testing.md](testing.md) 第 7、8 步）。
- 按队列进展判作业超时，超时就杀组；队列停滞时写全局门铃寄存器（`RkgSchedCheckTimeoutsLocked`、`RkgGroupKillLocked`）。
- 驱动杀组之后让系统知道这批工作被丢弃了：所有杀组点经 `RkgGroupKillLocked` 并给出原因，按 `RkgKillReportPlan` 判定，硬件调度下报 `GPU_ENGINE_TIMEOUT`、由 `ResetHwEngine` 作废硬件上下文（作废之前带错退役的作业不写进度栅栏，应用读不到挂死的提交"已完成"），软件调度下报 `DMA_PAGE_FAULTED`（地址 0、厂商码 2），应用收到设备移除（[design.md](design.md) 第 3.4 节）。
- 把 1～6 号原因记为“引擎判死”（`Faulted`），此后不再推作业、不再报完成（`RkgResetRequest`）。
- 回答引擎有没有进展，供 VidSch 判断是否进 TDR（`RkgSchedEngineResponsive`、`RkgDxgkQueryEngineStatus`）。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 复位 ①～⑧ 的步骤、TDR 的两个 DDI、复位后的 fence 补报 | [TDR 复位与重启](../tdr/README.md) |
| MCU 停、清缓存、软复位、L2 上电、CRU 硬复位的寄存器序列 | [复位与缓存维护](../../hw-access/reset-cache/README.md) |
| 用户 AS 页错误的解码、杀组与 `DMA_PAGE_FAULTED` 上报 | [页错误处理](../page-faults/README.md) |
| 组的槽位、TERMINATE、作业带错完成 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md)、[上下文与任务组](../../scheduling/contexts/README.md) |
| fence 的退役与 `DMA_COMPLETED` 上报 | [完成上报与栅栏](../../scheduling/fences/README.md) |
| 手动复位、故障注入、诊断计数 | [诊断计数与故障注入](../../diagnostics/counters-fault-injection/README.md) |
| 日志环、日志文件与注册表 `SavedLog` | [内核日志](../../diagnostics/kernel-log/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/reset.c` | 看门狗定时器与 ping 流程、`RkgResetRequest`、`RkgResetReasonName`。 |
| `driver/iface.c` | `GpuIfacePing`：翻 `GLB_PING`、写全局门铃寄存器、等 ack。 |
| `driver/group.c` | `RkgCsgWaitAcks`、`RkgSchedProcessEventsLocked`、固件进展计时器、`RkgGroupKillLocked`（杀组的唯一入口，带原因）。 |
| `driver/vm.c` | 清缓存与 AS 命令的超时；AS0 页错误转成原因 6。 |
| `driver/submit.c` | `RkgRetireSuspendTimeoutLocked` 暂停节点上报；`RkgSchedCheckTimeoutsLocked` 的队列进展、在槽与离槽组的作业超时、停滞门铃；`RkgSchedEngineResponsive`；`Faulted` 门；杀组之后的上报准备（`RkgSchedKillReportLocked`）、锁外补报（`RkgSchedTimeoutReportFlush`）与杀组故障的上报（`RkgReportTrackFaultLocked`）。 |
| `driver/killplan.h` | 杀组原因 `RKG_KILL_CAUSE` 与上报判定 `RkgKillReportPlan` 的接口；判定的实体在 `driver/hwq_calc.c`。 |
| `driver/jobtimeout.h` | 作业超时的纯判定：离槽时计时停不停（`RkgJobTimeoutKeepsRunning`）、离槽组到期（`RkgJobTimeoutOffSlotDue`）、每次检查里状态刷新请求做什么（`RkgJobTimeoutStatusStep`）、截止时间与挂起请求在途的加回；硬件调度下到期时的改判（`RkgJobTimeoutCsExecuting`、`RkgJobTimeoutExpiryPlan`、`RkgJobTimeoutProbePassed`）。 |
| `driver/ddi_tdr.c` | `RkgDxgkQueryEngineStatus` 的返回值与日志。 |
| `driver/hw.c` | `GpuDumpState`：失败时导出寄存器和固件接口现场。 |
| `driver/render.h` | 超时常量、`Faulted`、`FaultReason`、`ResetPending` 字段、唤醒原因位；组的 `KillFault`、`KillCause`，退役项的杀组故障 `RKG_TRACK_FAULT_KILL`，厂商码 `RKG_FAULT_CODE_GROUP_KILLED`。 |

## 依赖

- 依赖：`driver/iface.c` 的 ping 与 ack 等待；`driver/hw.c` 的寄存器读写与 `GpuDumpState`；`driver/group.c` 的 CSG 接口与组状态；`driver/vm.c` 的 AS 命令；`driver/engine.c` 的调度线程与唤醒事件。
- 被依赖：`driver/submit.c` 的调度线程主循环；`driver/group.c` 与 `driver/vm.c` 的超时点；`driver/ddi_tdr.c` 的 TDR 与 `QueryEngineStatus`；`driver/escape.c` 的故障注入。

## 本目录的文件

- [design.md](design.md)：检测点、看门狗、队列超时、判死状态、与 TDR 的衔接、并发与锁、设计选择。
- [reference.md](reference.md)：注册表开关、原因码、日志行、计数器、诊断入口、超时常量。
- [platform.md](platform.md)：本模块的请求应答做法、Windows 的接手规则、板上实测值；事件与阻塞原因见外部文档。
- [testing.md](testing.md)：开发板测试步骤、判据、验证记录、未覆盖项。
- [troubleshooting.md](troubleshooting.md)：现象、原因、查法、处理。

## 术语

| 术语 | 指代 |
|---|---|
| 看门狗 | `RkgWatchdogRun` 的 12 s 定时器与一次固件 ping |
| ping | 翻 `GLB_PING` 请求位、写全局门铃寄存器（doorbell 0）、等固件翻 ack 位 |
| ack | 固件在接口页里回的确认位 |
| 队列进展 | 未完成队列的 `output.extract` 或完成 seqno 前进 |
| 作业超时 | 未完成队列超过 `JobTimeoutMs` 没有进展 |
| 停滞门铃 | 队列阻塞时每 `StallKickMs` 写一次全局门铃寄存器（doorbell 0），让固件重查同步等待 |
| 判死 | 置 `Eng->Faulted`，引擎不再推作业、不再报完成 |
| VidSch | Windows 的 GPU 调度器，运行在 dxgkrnl 中 |
