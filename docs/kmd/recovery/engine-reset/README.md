---
id: KMD-RCV-ENG
title: 单引擎复位
paths:
  - driver/ddi_tdr.c
  - driver/engreset.c
  - driver/engreset.h
  - driver/engreset_calc.c
  - driver/group.c
  - driver/submit.c
  - driver/iface.c
  - driver/hwq.c
  - driver/etw.c
  - driver/qai.c
  - driver/device.c
  - driver/reset.c
---
# 单引擎复位

本模块在开关 `EngineReset` 打开时只复位出错的引擎，不复位整个适配器；开关缺省开（没有这个值也按开），只有写 0 才关，关时 `ResetEngine` 恒返回失败，Windows 改为整卡复位。

## 职责

- 开关开：收到 `DxgkDdiResetEngine`（软件调度）或 `DxgkDdiResetHwEngine`（硬件调度）时只终止还有未完成包的任务组，把硬件交还调度器（`RkgDxgkResetEngine`、`RkgDxgkResetHwEngine`、`RkgEngineResetRun`）。
- 开关关：入口只记日志并回 `STATUS_UNSUCCESSFUL`，由系统升级到[整卡 TDR](../tdr/README.md)。
- 向 Windows 声明支持按引擎 TDR：`SupportPerEngineTDR = TRUE`（`driver/qai.c`）。
- 配合两个查询 DDI：`QueryDependentEngineGroup` 回单节点 mask，`QueryEngineStatus` 报有无进展。
- 判定写成纯函数（`driver/engreset_calc.c` 的 `RkgErPlan` 与 `RkgErSuspendPlan`），由驱动与主机单测共编。
- 硬件调度下复位后对受影响的硬件上下文调 `DxgkCbInvalidateHwContext`（`RkgHwqResetCtxPlan`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 判定与快照 | `KMD-RCV-ENG-PLAN` | 返回成功还是返回失败、`LastAbortedFenceId` 取哪个值、哪些组是受害组；退役表与保留表的快照、容量上限（两次复位之间不设最小间隔）；挂起等待结束时的收尾判定与测试钩子的推迟判定 | `driver/engreset_calc.c` 的 `RkgErPlan`、`RkgErFenceInWindow`、`RkgErVictimNeedsFinish`、`RkgErCountsReset`、`RkgErSuspendPlan`、`RkgErDeferVerdict`、`RkgErDeferSuspendTakes`；`driver/engreset.c` 的 `RkgErCountVictimCandidates`、快照段与 `RkgErFailLog` |
| 复位的执行 | `KMD-RCV-ENG-RUN` | 1～11 步：拿 `HwGate` 独占、PING、终止受害组并等 ack、清退役表、计数与收尾；硬件调度下同一段再加硬件上下文的失效 | `driver/engreset.c` 的 `RkgEngineResetRun`；`driver/ddi_tdr.c` 的 `RkgDxgkResetEngine`；`driver/group.c` 的 `RkgSchedTerminateVictimsLocked`；`driver/submit.c` 的 `RkgRetireEngineReset`；`driver/hwq.c` 的 `RkgDxgkResetHwEngine`、`RkgDxgkResumeHwEngine` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 整卡复位与重启、TDR 的两个 DDI | [TDR 复位与重启](../tdr/README.md) |
| 组的槽位、换入换出、抢占 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md)、[抢占](../../scheduling/preemption/README.md) |
| 组的终止、带错完成、上下文状态 | [上下文与任务组](../../scheduling/contexts/README.md) |
| fence 的退役与补报 | [完成上报与栅栏](../../scheduling/fences/README.md) |
| 软复位、硬复位、清缓存的寄存器序列 | [复位与缓存维护](../../hw-access/reset-cache/README.md) |
| 挂起等待遇到 CS 致命错误的判定与日志 | [抢占的设计 › 挂起等待与 CS 致命错误](../../scheduling/preemption/design.md#8.%20挂起等待与%20CS%20致命错误) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi_tdr.c` | `RkgDxgkResetEngine` 入口：计数后按节点分派，视频节点交 `RkgErResetVideoNode`（`vid_reset.c` 的 `RkgVidRecoverEngine`），其余交 `RkgEngineResetRun`。 |
| `driver/engreset.c` | `RkgEngineResetRun`：1～11 步（节点 0，`ResetEngine` 与 `ResetHwEngine` 共用）；`RkgErFailLog`：失败行与重复条件计数；“没有未完成包”的连续计数（`RkgErNothingStreakReset`）。 |
| `driver/engreset.h`、`driver/engreset_calc.c` | 纯判定 `RkgErPlan`、`RkgErSuspendPlan`、`RkgErDeferVerdict`、`RkgErDeferSuspendTakes`、`RkgErVictimNeedsFinish`、`RkgErCountsReset`。 |
| `driver/group.c` | 受害组终止 `RkgSchedTerminateVictimsLocked`：`TERMINATE`、等 ack、逐组收尾与逐组日志。 |
| `driver/submit.c` | 清表 `RkgRetireEngineReset`：清退役表、置最后完成、撤抢占、抢占代数加一。 |
| `driver/iface.c` | `GpuIfacePing`：第 4 步的 100 ms PING。 |
| `driver/hwq.c` | `RkgDxgkResetHwEngine`、`RkgDxgkResumeHwEngine`：硬件调度下的入口与硬件上下文失效。 |
| `driver/etw.c` | `RkgEtwResetEngine`：每次调用的成功与失败事件。 |
| `driver/qai.c` | `SupportPerEngineTDR` 的声明。 |
| `driver/device.c` | `GpuReadStartParams` 读开关 `EngineReset`。 |
| `driver/reset.c` | `RkgResetRequest`：复位与判死的单一入口；判死分支（`Faulted` 0→1）与 `RkgResetSteps` 入口（全部复位路径唯一的硬件步骤）各调一次 `RkgCpuEvPost(Eng->Dev, NULL, RKG_CPUEV_KIND_RESET, 0)`，注册了引擎复位 CPU 事件的对象由工作项随后置位（见[内核态 CPU 事件](../../uapi/cpu-event/design.md)的"置位路径"）。 |

## 依赖

- 依赖 `driver/iface.c` 的 `GpuIfacePing`；`driver/group.c` 的 `RkgCsgWaitAcks` 与 `RkgCsSlotResetLocked`；`driver/submit.c` 的退役表与抢占状态；`driver/vm.c` 的 AS 重新启用。
- 被依赖：`driver/hwq.c` 的硬件调度复位入口复用同一段执行；TDR 只作为失败后的升级路径。

## 做法与开关

- 开关 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\EngineReset`，`REG_DWORD`。没有或非 0 = 开（缺省）；写 0 = 关。StartDevice 读一次，与 `TimeSliceMs` 同处。完整取值见 [reference.md](reference.md#2.%20注册表开关)。
- 开时只终止还有未完成包的任务组，不停 MCU、不重载固件；`LastAbortedFenceId` 取最后提交的 fence。步骤、锁、失败条件与日志见 [design.md](design.md)。
- 硬件调度（`HwSch` = 1）下入口换成 `ResetHwEngine` 与 `ResumeHwEngine`：两者复用同一段复位（`RkgEngineResetRun`，步骤、锁序与超时不变），复位后对受影响的硬件上下文调 `DxgkCbInvalidateHwContext`（复位前已置 `Timedout` 的组是主因，不带连带位；其余受害组置连带位）。硬件队列的作业不进退役表，快照另按组把“CS 队列有正在执行的作业”补成一项，受害组才找得到。见[上下文挂起恢复与引擎复位](../../hw-scheduling/suspend-reset/README.md)。
- 关时回 `STATUS_UNSUCCESSFUL`，系统升级整卡复位；日志行与桩相同。
- 软件调度的挂起超时可能在复位前已终止任务组。该组作废的提交仍在 VidSch 的队列中，驱动保留节点最后提交值，由 `LastAbortedFenceId` 覆盖这些提交。若终止也未确认，固件可能仍访问组的资源，单引擎复位失败后由整卡复位收回。
- 不取“最老未完成包”作为 `LastAbortedFenceId`：系统会把 fence 更大的包按抢占重提交，并发 CSG 已经运行通过、只是未按序上报的包会再执行一次。
- 不设“节点 0 同时在 GPU 上的包数”上限：系统缺省最多给节点排 14 个包，板上多次复位时未完成的包都只有 0 或 1 个。
- 整卡恢复的驱动耗时约 30～60 ms（`ResetFromTimeout` 5～21 ms，`RestartFromTimeout` 23～40 ms）。它的代价不在这段时间，而在复位后所有进程的设备都丢失，包括空闲的 dwm。
- 回退：把 `EngineReset` 写成 0 并重启 GPU 设备，不用换驱动包。
- 中途抢占挂起组时，若 `SUSPEND` 不 ack 而这个槽有待处理的 CS 致命错误或故障，驱动只终止这个 CSG、不判引擎死，也不进 `ResetEngine`。判定与日志见[抢占的设计 › 挂起等待与 CS 致命错误](../../scheduling/preemption/design.md#8.%20挂起等待与%20CS%20致命错误)。
- 测试钩子 `ENGINE_CTL` 的 `RKGPU_ENGINE_OP_DEFER_FATAL`（op 5）：只供 `kmtsmoke -FatalPreempt` 复现“致命错误遇到挂起”用。不推迟时挂起请求每次都落在别的组上，两者从没在同一次挂起里相遇。设下后，调度线程读到的下一个 CS 致命错误先不处理（事件位保持未确认），最多推迟入参毫秒数（1～500，超范围回 `STATUS_INVALID_PARAMETER`）；推迟期间这个 CSG 进了挂起等待，等待结束由上一条的收尾判定按致命错误收尾；到时限仍未遇到挂起就按原路径立即处理。一次性，只推迟这一个组的这一次事件，别的组的事件仍然处理；设备停止、整卡复位时清掉设定。设定入口与故障注入 op 4 的闸门相同：管理级 + Level 2 由 `0xCC0` 码表在 Escape 分发层核，只有 READY 引擎可设。推迟判定在 `RkgErDeferVerdict`，状态、到期处理与清理在 `driver/group.c`。

## 系统要求

系统侧的规则见 [TDR 与引擎复位 › 单引擎复位](../../../external/dxgkrnl/tdr.md#单引擎复位)。本模块只留自己的取值与现状。

| 要求 | 本模块的取值 |
|---|---|
| 节点语义 | 只有一个节点，`DependentNodeOrdinalMask` 报 `0x1` |
| 现状 | 声明支持。开关开（缺省）时按节点 0 做单引擎复位；写 0 时回 `STATUS_UNSUCCESSFUL` 交整卡复位。例外：硬件调度下原因 1（固件 ping 超时）与原因 2（CSG 应答超时）由 `ResetHwEngine` 在 DDI 内自行复位，不看开关、不升级整卡复位，见 [reference.md](reference.md) |
| 引擎与节点 | WDDM 的“引擎”指多 GPU 链接适配器里的物理适配器，本板恒为 0；复位粒度是节点，节点 0 覆盖全部 CSG 槽 |
| `LastAbortedFenceId` | 取最后提交的 fence；系统只把有包落在 (最后完成, 它] 里的设备判丢失 |

## 已知的硬件能力

- GPU 是单节点，作业按 CSG 槽分给 8 个组（`RKG_MAX_CSG_SLOTS`）。
- 驱动能对单个 CSG 槽发 `TERMINATE`、等 ack、清 CS 槽，不访问其他槽（`RkgCsgWaitAcks`、`RkgCsSlotResetLocked`）。
- 不重启 MCU 时，最大恢复范围是终止出错的 CSG，其余 CSG 由固件正常调度；不需要重载固件，也不需要重建全局与其他 CSG 的接口。见 [CSF 固件格式与接口 › CSG 的终止与整卡复位](../../../external/mali-g610/firmware-csf.md#CSG%20的终止与整卡复位)。
- 已挂起、不在槽上的组没有固件状态要收，终止它只改簿记。
- CSG 的 `SUSPEND` 在组出了 CS 致命错误后不会确认：板上等满 114238 µs 状态域仍是一个值都没有。这种组用 `TERMINATE` 收，板上的对照现场能确认，也不影响别的组。
- 固件或硬件不可信时（CSG 请求不 ack、CSG 状态未知、命令流不可恢复、PING 不应答、清缓存或 AS 命令超时、AS0 页错误）必须整卡复位。例外：CSG 的 `SUSPEND` 不 ack、但这个槽有待处理的 CS 致命错误或故障时，只终止这个 CSG（见“做法与开关”最后两条）。
- 整卡有软复位与硬复位两级，序列见[复位与缓存维护](../../hw-access/reset-cache/README.md)。

## 未确认

- 固件不重发命令；终止一个组后，其余组的环指针与现场不变。依据是 panthor 的做法，没有固件文档 `[推断]`。
- 驱动的“最后提交”与系统快照里的“最后提交”是否总相等，未上板验证；不等时可能蓝屏 `0x119`。代码依据是两者都由同一类 DDI 推进，且这些 DDI 与 `ResetEngine` 不并发；驱动在返回成功前把最后完成、最后提交与最后中止三个值写进日志，上板可对账。中途抢占保留包、系统未采信 `DMA_PREEMPTED` 的情况尤其要看 `[推断]`。
- 本板是否需要单引擎复位才能通过 Windows 的认证项，未确认；运行时只要求 DDI 存在并能返回失败。
- 主机先应答 CS 致命错误之后，固件会不会确认同一个 CSG 的 `SUSPEND`，未确认：板上没有这一组数据，参考实现也不当这个用法用。驱动因此不等这个 ack，有致命错误就直接 `TERMINATE`。

## 本目录的文件

- [design.md](design.md)：两个微模块的做法、选组与 fence 的规则、并发与 IRQL、何时返回失败、设计选择。
- [reference.md](reference.md)：对外接口、注册表开关、原因码、计数器与日志行的含义。
- [testing.md](testing.md)：主机单测的覆盖范围、上板判据、验证记录。

## 术语

| 术语 | 指代 |
|---|---|
| 节点 | WDDM 的逻辑引擎实例；本驱动只有一个，节点 0 |
| 引擎 | `DXGKARG_RESETENGINE` 指的 `NodeOrdinal` + `EngineOrdinal` 组合 |
| CSG 槽 | 硬件里一个任务组的执行槽，共 8 个 |
| 整卡复位 | 停止整个 GPU、重载固件再启动 |
| 受害组 | 在退役表或保留表里有项、因而有未完成包的任务组 |
| 主因 | 复位前已置 `Timedout`、`Fatal` 或有 `FatalQueues` 的受害组 |
