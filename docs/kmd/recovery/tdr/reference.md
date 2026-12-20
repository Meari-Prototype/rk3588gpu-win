# TDR 复位与重启的接口与日志

本文写 TDR 的 DDI 契约、日志行、计数器与诊断入口。

## 1. DDI 一览

五个 TDR 入口与 `CollectDbgInfo` 都在 `DRIVER_INITIALIZATION_DATA` 里挂接。

| DDI | IRQL | 入参 | 驱动的行为 | 返回 |
|---|---|---|---|---|
| `DxgkDdiQueryDependentEngineGroup` | PASSIVE | `DXGKARG_QUERYDEPENDENTENGINEGROUP` | 回 `DependentNodeOrdinalMask = 0x1`，单节点 | `STATUS_SUCCESS` |
| `DxgkDdiQueryEngineStatus` | PASSIVE | `DXGK_ENGINESTATUS` | 按最老未完成队列的停滞时间判有无进展；引擎 `Faulted` 时恒回无响应 | `STATUS_SUCCESS` |
| `DxgkDdiResetEngine` | PASSIVE | `DXGKARG_RESETENGINE` | 开关关时只记日志、恒返回失败，让 Windows 升级整卡复位；开关开时见[单引擎复位](../engine-reset/README.md) | `STATUS_UNSUCCESSFUL` 或 `STATUS_SUCCESS` |
| `DxgkDdiResetFromTimeout` | PASSIVE | 适配器句柄 | 复位步骤 ①～⑦（`RkgResetSteps`），`HwGate` 独占只在本 DDI 内持有 | 恒 `STATUS_SUCCESS` |
| `DxgkDdiRestartFromTimeout` | PASSIVE | 适配器句柄 | 复位步骤 ⑧、补报 fence | 恒 `STATUS_SUCCESS` |
| `DxgkDdiCollectDbgInfo` | 任意 | `DXGKARG_COLLECTDBGINFO` | 日志快照；详见[复位诊断信息](../reset-diagnostics/README.md) | `STATUS_SUCCESS` |

- 句柄为空的入口回 `STATUS_INVALID_PARAMETER`；`ResetFromTimeout` 与 `RestartFromTimeout` 对空句柄也返回成功。
- `QueryDependentEngineGroup` 的 mask 表示“复位节点 0 会连带哪些节点”。本驱动只有一个节点。

## 2. 各 DDI 的要点

### 2.1 QueryEngineStatus

- 取所有在槽组里最老的 `LastProgress`，算停滞毫秒数（`RkgSchedEngineResponsive`）。
- 没有未完成作业时回有响应。
- 停滞超过 `JobTimeoutMs` 回无响应。
- 引擎 `Faulted` 时恒回无响应，日志注明原因。
- `EngineStatus.Value` 恒 0。

### 2.2 ResetFromTimeout

- 已有 TDR 在跑时直接返回成功，不再动作。
- 原因取 `FaultReason`（引擎已判死）或 `RKGPU_RESET_TDR`。
- 引擎不是 `READY` 时不做硬件步骤。
- 硬件状态不是 `FW_RUNNING` 时不动中断屏蔽，改走 LOST 分支。

### 2.3 RestartFromTimeout

- 没有 `ResetFromTimeout` 在前时只记警告，仍做 fence 补报。
- 引擎状态在 TDR 窗口内被改成别的值时保留该值，不重布看门狗。
- 补报后清退役表，`tdr_flushed` 计数增加。

### 2.4 ResetEngine

- 开关关时只记录节点号、引擎号和返回码。
- 开关开时的做法见[单引擎复位](../engine-reset/README.md)。

### 2.5 手动慢复位

- `ENGINE_CTL` 的 `RESET` 调 `RkgResetManual`，由它排一次慢复位并等结果。等待的判据是 `ResetCount` 变化。
- 结果码：成功 `STATUS_SUCCESS`，引擎 LOST 回 `STATUS_DEVICE_HARDWARE_ERROR`，等待中引擎被停回 `STATUS_INVALID_DEVICE_STATE`，到时限回 `STATUS_TIMEOUT`。

## 3. 日志行

日志前缀是 `tdr:`、`reset:`、`sched:`。另有 DDI 包装行 `ddi: <名字> -> 0x%08x`。

| 级别 | 文本 | 含义 |
|---|---|---|
| `E` | `tdr: ResetFromTimeout: engine %ld, HwState %s, fence submitted %ld completed %ld` | TDR 进入时的现场 |
| `W` | `tdr: ResetFromTimeout while a TDR is already active (stage %u): nothing more done` | 重入的 TDR，被忽略 |
| `W` | `tdr: engine READY but HwState %s: interrupt masks left alone, reset will take the LOST path` | 硬件不在运行态，跳过屏蔽操作 |
| `E` | `reset: MCU halt + soft reset failed 0x%08x (HwState %s): pulsing a CRU SRST_GPU hard reset and retrying once` | TDR 路径上 ④ 失败，改走 CRU 硬复位 |
| `E` | `reset: MCU halt + soft reset failed 0x%08x (HwState %s): the engine goes LOST` | ④ 失败（TDR 路径上是硬复位后仍失败），引擎将进入 LOST |
| `W` | `tdr: ResetFromTimeout done in %llu us (stage %u, failed %u, hard reset %u): groups terminated, in-flight work failed, GPU reset and firmware reloaded, scheduling waits for RestartFromTimeout` | ①～⑦ 结束；`stage` 是停在哪一步（正常为 7），`hard reset` 表示走过 CRU |
| `W` | `tdr: ResetFromTimeout: engine became %ld while waiting for HwGate: hardware steps skipped` | 等锁期间引擎被停 |
| `W` | `tdr: ResetFromTimeout: engine %ld (not READY): nothing to reset, hardware steps skipped` | 进入时引擎不是 `READY` |
| `W` | `tdr: RestartFromTimeout: stage %u, failed %u, hard reset %u, HwState %s` | ⑧ 的入口现场 |
| `E` | `reset: firmware reload failed 0x%08x (HwState %s): the engine goes LOST` | ⑥ 失败（TDR 与慢复位同一行） |
| `W` | `tdr: RestartFromTimeout: ResetFromTimeout skipped the hardware steps (entry state %ld): nothing to restart` | 前一阶段没做硬件步骤，这里也不做 |
| `W` | `tdr: engine state became %ld during the TDR window: left as-is (no watchdog restart)` | 状态被 `ENGINE_CTL` 改过，不覆盖 |
| `I` | `tdr: engine fault flag cleared by RestartFromTimeout` | 判死标志被复位清掉 |
| `W` | `tdr: RestartFromTimeout done (%llu us since reset): fence submitted %ld completed %ld` | TDR 结束与补报后的 fence |
| `W` | `sched: pre-reset (reason %u): %ld groups lost%s` | 复位前失效的组数；两种写法：只有在槽组，或带 `(<n> on a slot + <m> off slot with held work)`；后缀按原因定、不按“发了几个终止”定：` (no terminate on CSG mask 0x%02lx: CSG ack timeout, left to the reset)` 表示原因 2 且有按槽的账（掩码里的槽没应答、不发 `TERMINATE`，其余槽照常终止；账覆盖全部在槽槽也是这一句）；` (no terminate: FW unresponsive)` 表示整个固件不在（原因 1、6，或原因 2 但没有按槽的账），一个槽都没发 |
| `W` | `sched: pre-reset group %u CSG %u: culprit\|innocent\|fatal (timedout %u fatal 0x%x innocent %u, in-flight %u, terminate %u)` | 逐组判定 |
| `W` | `sched: pre-reset group %u not on a slot (was suspended\|created): dead, pending jobs completed with error` | 不在槽的组被收掉 |
| `W` | `sched: pre-reset group %u off slot (was suspended\|created): held-mid-packet\|held-unstarted (…, held %lu)` | 不在槽但扣着提交的组，计入 `groups lost` |
| `I` | `sched: post-reset (%s)` | ⑦ 的补做清槽结束 |
| `W` | `tdr: retire table flushed (%lu entries) after reporting fence %ld as completed` | 补报与清表的条数 |
| `W` | `tdr: engine marked LOST (was reset by ResetFromTimeout, never restarted)` | 拆除路径收回未完成的 TDR |
| `W` | `tdr: %s while a TDR is still active (stage %u, …): engine %ld, TDR state cleared before teardown` | `RkgTdrAbandon` 的收尾行 |
| `W` | `tdr: ResetEngine node %u engine %u -> STATUS_UNSUCCESSFUL (…): escalate to adapter reset` | 单引擎复位返回失败；同一条件之后写 `D` 级并带次数 |
| `W` | `reset: requested (%s)` | 手动慢复位入队 |
| `W` | `reset: begin (%s), HwState %s, %ld CSG slots used` | 慢复位开始 |
| `W` | `reset: done in %llu us (%s), engine READY, reset_count %lld` | 慢复位成功 |
| `E` | `reset: FAILED after %llu us: engine LOST, HwState %s; close all render programs, then gpudiag engine stop and bring the GPU up again` | 慢复位失败 |
| `W` | `reset: engine is stopping, reset dropped` / `reset: engine %ld, reset dropped` | 慢复位因引擎停止或状态不对而放弃 |
| `W` | `reset: manual reset dropped before taking CtlLock: an adapter reset (TDR) is in progress (field Tdr.Active %ld, ResetPending 1 -> 0); the adapter reset decides the engine state` | 慢复位在取 `CtlLock` 之前放弃：整卡复位已经开始，这一次请求作废，`ResetPending` 清回 0（不留着，否则此后手动复位排不进、看门狗不再 ping） |
| `W` | `reset: dropped after taking HwGate: engine %ld, field Tdr.Active %ld (…)` | 慢复位取得 `HwGate` 独占之后放弃：整卡复位已经开始，或引擎已不是 `READY` |
| `I` | `reset: engine fault flag cleared by the reset (%s)` | 慢复位清掉判死标志 |

- 上面几条 `reset:` 行的原因是名字，取值来自 `RkgResetReasonName`：`none`、`ping timeout`、`CSG ack timeout`、`flush timeout`、`AS timeout`、`CS unrecoverable`、`MCU fault`、`manual`、`TDR`。9（单引擎复位）没有名字，显示 `?`。

## 4. 计数器

- Escape `0xE01` 的 `ddi[]` 按 `RKGPU_DIAG_*` 的顺序记每个 DDI 被调次数，包括 TDR 的五个入口与 `CollectDbgInfo`。
- Escape `0xC80` 的 `reset_count` 与 `last_reset_reason` 取自引擎。`reset_count` 只在复位成功时加 1，`last_reset_reason` 每次复位都更新。
- `last_reset_reason` 用 `RKGPU_RESET_*`；TDR 自身的原因是 8，引擎判死引发的 TDR 用原 `FaultReason`。
- `tdr_flushed` 在调度计数汇总行里，表示 TDR 清掉的退役表项（含保留的分页包）。

## 5. 注册表开关

- 本模块没有自己的注册表开关。`TdrDelay`、`TdrDdiDelay` 等是 Windows 的键，见 [TDR 与引擎复位 › 注册表键](../../../external/dxgkrnl/tdr.md#注册表键)。
- 开发板测试没有改这些键，用系统缺省值。

## 6. 诊断入口

- `ENGINE_CTL`（Escape）的 `FAULT_INJECT` 子操作用来制造“引擎判死等 TDR”的现场。原因取 1～6，只对 `READY` 引擎有效。
- 手动复位走 `ENGINE_CTL` 的 `RESET`，由 `RkgResetManual` 轮询等结果，等的是 `ResetCount` 变化。详见[诊断计数与故障注入](../../diagnostics/counters-fault-injection/README.md)。
