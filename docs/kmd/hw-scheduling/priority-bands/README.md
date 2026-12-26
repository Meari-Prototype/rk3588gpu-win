---
id: KMD-HWS-PRIO
title: 优先级带与调度属性
paths:
  - driver/hwq.c
  - driver/hwq_calc.c
  - driver/hwq.h
  - driver/group.c
  - driver/render.h
  - driver/ddi.c
  - test/hosttest_core.c
---
# 优先级带与调度属性

本模块实现硬件调度一族的三个 DDI：`SetupPriorityBands`、`NotifyFocusPresent`、`SetContextSchedulingProperties`。系统提供的四个优先级带映射到本驱动已有的三个档位，量子与宽限期换算成时间片；焦点出现时让调度线程做一次让出检查。三个 DDI 只在 `HwSch` 为 1 时挂表，判定是纯函数（内核与主机单测编同一份），落到组上的动作在 `driver/group.c`。

## 职责

- `SetupPriorityBands`：把四个带的三组参数（带间宽限期、带内进程量子、带内进程宽限期，100 ns 单位）与 `targetNormalBandPercentage` 存进引擎。
- `SetContextSchedulingProperties`：核上下文句柄与带号，把带映射到档位，把 REALTIME 级别与进程内优先级钳到合法范围，把量子与两个宽限期换算成时间片，写到上下文的任务组上。
- `NotifyFocusPresent`：置焦点标志并叫醒调度线程；调度线程下一次唤醒时做一次让出检查，只有高档（含 REALTIME）等槽组享受一次不看时间片等待的轮转。
- 取槽次序按档位与"排最前"排：`RkgGroupRank` 把档位与排最前合成一个次序键，绑定扫描按它从高到低依次进行。
- 在槽组有高档时按次序重排固件优先级（`RkgSchedFwPrioReorderLocked`），没有高档时用原公式，逐槽取值与原来相同。
- 三个 DDI 各占 `Dev->Diag.HwDdi[]` 的一项，进 `stop device: ddi counts` 汇总行。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 优先级带与调度属性 | `KMD-HWS-PRIO-BAND` | 三个 DDI 的入口与拒绝日志、带参数保存、带号到档位、量子与宽限期换算、写组的调度字段 | `driver/hwq.c` 的 `RkgDxgkSetupPriorityBands`、`RkgDxgkSetContextSchedulingProperties`、`RkgHwqBandRejectGate`；`driver/hwq_calc.c` 的 `RkgHwqBandSliceMs`、`RkgHwqBandTier`、`RkgHwqBandTargetPct`、`RkgHwqBandPlan`、`RkgHwqBandName`、`RkgHwqBandReasonName`；`driver/group.c` 的 `RkgGroupSetScheduling`、`RkgGroupSliceMs`、`RkgGroupGraceMs` |
| 取槽次序与焦点让出 | `KMD-HWS-PRIO-FOCUS` | 次序键、绑定扫描的次序、固件优先级重排（含挂起在途的槽不写配置）、焦点标志与让出检查 | `driver/hwq.c` 的 `RkgDxgkNotifyFocusPresent`；`driver/hwq_calc.c` 的 `RkgHwqGroupRank`、`RkgHwqReorderPlan`；`driver/group.c` 的 `RkgGroupRank`、`RkgGroupTier`、`RkgFwPrioFormula`、`RkgSchedFwPrioReorderLocked`、`RkgSchedBindWaitingLocked`、`RkgSchedRotateLocked` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 取槽之外的换出、时间片与固件优先级的其余规则 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md) |
| 上下文句柄与任务组的创建、销毁 | [上下文与任务组](../../scheduling/contexts/README.md) |
| 开关 `HwSch` 与 DDI 挂表 | [接口版本与特性握手](../version-feature/README.md) |
| 硬件队列的提交与进度栅栏 | [硬件队列提交与进度栅栏](../hwq-submit/README.md) |
| 带参数的注册表开关 | 无：三个 DDI 的入参只来自系统，不读注册表 |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/hwq.c` | 三个 DDI 的入口、句柄解析与拒绝日志 |
| `driver/hwq_calc.c` | `RkgHwqBandSliceMs`、`RkgHwqBandTier`、`RkgHwqBandTargetPct`、`RkgHwqBandPlan`、`RkgHwqBandName`、`RkgHwqBandReasonName`、`RkgHwqGroupRank`、`RkgHwqReorderPlan` |
| `driver/hwq.h` | `RKG_HWQ_BAND_*`、`RKG_HWQ_TIER_*`、`RKG_HWQ_RT_LEVEL_MAX`、`RKG_HWQ_INPROC_MIN/MAX`、`RKG_HWQ_SLICE_MAX_MS`、`RKG_HWQ_GROUP_RANK_COUNT`、`RKG_HWQ_REORDER_*`、`RKG_HWQ_BAND_PLAN`、`RKG_HWQ_REORDER_PLAN`、三个 DDI 的原型与计数槽位 5～7 |
| `driver/group.c` | `RkgGroupSetScheduling`、`RkgGroupTier`、`RkgGroupRank`、`RkgGroupSliceMs`、`RkgGroupGraceMs`、`RkgFwPrioFormula`、`RkgSchedFwPrioReorderLocked`、`RkgSchedBindWaitingLocked`、`RkgSchedRotateLocked` |
| `driver/render.h` | 组的 `Band`、`RtFront`、`RtLevel`、`InProcPrio`、`BandSliceMs`、`BandGraceMs`；引擎的带参数与 `FocusPresent`、`FocusYield`、`FocusChecks`、`FocusSkipped` |
| `driver/ddi.c` | `HwSch` 为 1 时挂三个 DDI |
| `test/hosttest_core.c` | KMD-HWS-PRIO：带 0～3 与 4、REALTIME 级别 0/31/32、进程内优先级 -7/+7/-8/+8、量子 0、边界与极大值、带缺省与宽限期取大；H57：重排的目标值、要写的槽、挂起在途的槽、原公式、`SkipSlot`、入参不合格 |

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `hwq: priority bands from the OS: grace …/…/…/…, quantum …, process grace … (100 ns); target normal band <u>%` | `I` | 系统提供的四个带参数，按 IDLE、NORMAL、FOCUS、REALTIME 排 |
| `hwq: priority bands: targetNormalBandPercentage <u> is outside 0..50, clamped to <u> …` | `W` | 目标占比越界，钳到 50 |
| `hwq: context <p> (group <u>): band <u> <name> -> tier <u> (<low\|medium\|high>[, frontmost]), quantum <llu> x100ns -> slice <u> ms, grace same <llu> / lower <llu> x100ns -> <u> ms, rt level <u>, in-process <l> …` | `I` | 每个上下文落到哪一档、时间片多少；组在槽时末尾写 `takes effect on the next bind` |
| `hwq: set context scheduling … -> STATUS_NOT_IMPLEMENTED (the priority band is not 0..3)`；`hwq: set context scheduling on device <p>: context <p> is not a live context of this device …` | `W`，每种原因只写第一次 | 带号不认识；上下文句柄不认识。之后每种原因每 64 次写一行计数 |
| `hwq: set context scheduling on context <p> (owner kind <u>): no WDDM group (system / GDI context), band <u> <name> recorded in the log only …` | `I`，只写第一次 | 系统上下文与 GDI 空上下文没有组，只记录，返回成功 |
| `hwq: focus present: the scheduler thread does one yield check now (focus #<n>)` | `I`，前 8 次 | 系统通知焦点出现 |
| `sched: focus present: yield check #<n> rotated one in-slot group out without waiting a time slice` | `I` | 让出检查把一个在槽组换了出去 |
| `sched: focus present: yield check #<n> found nothing to rotate … (skip #<n>)` | 首次与每 1024 次一行 `D`，行尾 `(skip #<n>)` 是累计数（[内核日志](../../diagnostics/kernel-log/reference.md)的“限频的行”） | 没有可让的对象，计数加一 |
| `sched: fw prio reorder: <槽号>:<目标值> …` | `I` | 一次重排里各在槽组的目标值，按槽号升序；有槽因挂起在等 ack 没有写时行末写 `(CSG <槽号> not written: its suspend request is still waiting for the ack; …)` |
| `sched: fw prio reorder ack timeout (sent <%02x> unacked <%02x>), kept in slots until reset` | `E` | 端点配置没在 100 ms 内确认，两个掩码写明发了哪些槽、哪些没有确认；随后排整卡复位 |

## 测试

- 主机单测：`pwsh -NoProfile -File test\run-core.ps1`。KMD-HWS-PRIO 按带号、两个级别、量子与宽限期的各档取值核对判定与换算。
- 开发板实测（级别 30、开关 1）：系统调用 `SetupPriorityBands` 一次，四个带的宽限期是 `0/0/10000/0`，量子是 `50000/50000/10000/20000`，带内进程宽限期是 `20000/20000/30000/50000`（100 ns），`targetNormalBandPercentage` 是 10。系统随后对没有组的上下文多次调用 `SetContextSchedulingProperties`（带 3，REALTIME），驱动只记录并返回成功。
- 没有被系统调用过：`NotifyFocusPresent`，以及有组上下文上的 `SetContextSchedulingProperties`。这两个 DDI 的调用时机与频率未查到，见[设计](design.md)的触发条件。

## 依赖

- 依赖：[槽位调度与优先级](../../scheduling/slot-scheduling/README.md)的档位、绑槽、轮转与固件优先级。
- 依赖：[上下文与任务组](../../scheduling/contexts/README.md)的 `RKG_CONTEXT.Group`，以及[硬件上下文与硬件队列](../hw-queues/README.md)的 `RKG_HWCTX.Group`。
- 被依赖：无。

## 本目录的文件

- [design.md](design.md)：带参数与属性的换算、取槽次序、固件优先级重排、焦点让出、设计选择。
- [troubleshooting.md](troubleshooting.md)：重排的 ack 超时、挂起与重排抢同一个槽、日志时间戳与报告耗时的差别。
- [testing.md](testing.md)：主机单测 KMD-HWS-PRIO 与 H57 的覆盖、开发板测试步骤、验证记录。

## 术语

| 术语 | 指代 |
|---|---|
| 带 | Windows 的四档优先级类别：IDLE、NORMAL、FOCUS、REALTIME |
| 档位 | 本驱动的三档：LOW、MEDIUM、HIGH |
| 量子 | 一个上下文连续占用 GPU 的时间上限（系统按 100 ns 给） |
| 宽限期 | 被换出之前至少还要运行的时长 |
| 次序键 | 档位乘 2 加"排最前"：REALTIME 5、FOCUS 4、MEDIUM 2、LOW 0 |
| 让出检查 | 焦点出现时，调度线程立刻检查有没有高档等槽组可以把低档在槽组换出去 |
