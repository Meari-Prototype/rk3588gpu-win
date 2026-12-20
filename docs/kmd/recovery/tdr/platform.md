# TDR 的外部规则与板上时序

本文写本模块用到的 Windows TDR 阶段、调用约束、注册表键、板上时序，以及桌面在 GPU 上合成时的抢占链。

## 1. TDR 的阶段

TDR 的阶段、调用约束、注册表键与单引擎复位的系统规则见 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)。本节只留本模块的入口与板上时序。

- Windows 的 TDR 只有一条入口：先 `ResetFromTimeout` 做 ①～⑦，再 `RestartFromTimeout` 只做 ⑧ 并补报。
- 诊断阶段调 `CollectDbgInfo`，调法与 IRQL 见 [TDR 与引擎复位 › 期间仍会来的调用](../../../external/dxgkrnl/tdr.md#期间仍会来的调用)；本模块的处理见[复位诊断信息](../reset-diagnostics/README.md)。

## 2. 调用约束

系统侧的约束见以下四处，本模块不重复：

- 与其它 DDI 互斥、ISR 与 DPC 仍会来、`TdrDdiDelay` 5 s 的时限、返回失败即蓝屏，见 [TDR 与引擎复位 › 调用约束](../../../external/dxgkrnl/tdr.md#调用约束)。
- 期间仍调其它 DDI、`CollectDbgInfo` 的 IRQL、`ResetEngine` 失败后的走法，见 [TDR 与引擎复位 › 期间仍会来的调用](../../../external/dxgkrnl/tdr.md#期间仍会来的调用)。
- 分页包会被重放，见 [分页、段与 GPU 地址 › 分页包](../../../external/dxgkrnl/paging-segments.md#分页包)。
- 单引擎复位的条件与失败升级，见 [TDR 与引擎复位 › 单引擎复位](../../../external/dxgkrnl/tdr.md#单引擎复位)。

本模块自己的约束：`HwGate` 只在 `ResetFromTimeout` 内持有，两个 DDI 之间放开，驱动处于常态；复位期间不修改退役表；复位影响到分页包时由系统升级成整卡复位。

## 3. 注册表键

系统键的取值、含义与统计窗口见 [TDR 与引擎复位 › 注册表键](../../../external/dxgkrnl/tdr.md#注册表键)。

- 这些键不进 INF，驱动也不读。开发板测试用系统缺省值。
- 调大 `TdrDelay` 会让挂死更晚被发现，只在长计算调试时用。

## 4. 板上实测

| 项 | 值 |
|---|---|
| 从提交到 TDR | 约 2.0～2.2 s（`TdrDelay` 2 s，另加抢占等待） |
| `ResetFromTimeout` | 4.6～21.1 ms，随 `TERMINATE` 的组数增长 |
| `RestartFromTimeout` | 22.9～40.5 ms，其中 MCU 启动约 100 µs |
| `ResetEngine` 次数 | 每次 TDR 调 2 次，都返回失败 |
| 诊断原因码 | 先 `0x141`，再 `0x117` |
| CRU 硬复位 | 从未走到（日志 `hard reset 0`） |
| TDR 后的旧设备 | 所有复位前打开的 hDevice 回 `0xC00002B6` |
| 组数 | 4 个上下文挂死一个时，3 个连带、1 个主因，`4 groups lost` |

- TDR 复位的是整张卡：GPU、MCU、全部 CSG 槽。复位对这两部分的影响见 [GPU 寄存器 › 复位对寄存器的影响](../../../external/mali-g610/registers.md#复位对寄存器的影响)。板上每次复位后所有上下文都失效。
- 本模块没有自己的寄存器操作。④ 与 ⑥ 的寄存器序列见[复位与缓存维护](../../hw-access/reset-cache/README.md)。

## 5. 桌面在 GPU 上合成时的抢占

新显示路径上 dwm 在 Mali 上合成；另一个程序（任务管理器、浏览器）也在提交时，VidSch 会不停抢占挂死的组。每次抢占驱动都按下列步骤应答，系统看到的是“抢占成功”。

| 阶段 | 驱动做什么 | 日志 |
|---|---|---|
| 收到 `PreemptCommand` | 记下请求、抢占代数与 fence，置请求位并唤醒调度线程；DDI 立即返回 | `I ddi: preempt fence <f> node 0: request handed to the scheduler` |
| 给未完成作业的窗口 | 持 `SchedLock` 忙等最多 300 µs，让短包自然完成 | — |
| 挂起 | 对在槽 WDDM 组置 CSG `SUSPEND`、写 CSG 门铃寄存器、等 ack ≤100 ms；CS 现场进挂起缓冲，组离槽，未完成作业留在 `InFlight` | `I sched: group <g> suspended: CSG <s> AS <a>, ack <us>`；`I preempt: wddm group <g> held mid-packet: …` |
| 确认 | 报 `DMA_PREEMPTED{PreemptionFenceId, LastCompletedFenceId}`；`LastCompleted` 是抢占前最后完成的提交号；保留的提交进组的 `HeldList` | `I preempt: DMA_PREEMPTED preemption fence <f>, last completed <c>` |
| 重提交 | 系统带 `Flags.Resubmission`（0x80）与新 fence 交回；驱动认领保留的项，不建新作业、不重写环 | `I preempt: resubmission fence <f+1> on wddm group <g> takes over held fence <f>` |
| 恢复 | 组重进槽走 `RESUME`，从挂起处继续；重新绑定 CSG、AS 与环 | `I sched: group <g> resumed …`；`I preempt: wddm group <g> resumed after mid-packet preemption` |

- 开发板实测：一次停止响应（`kmtsmoke -Hang`，桌面开着任务管理器）时，group 4106 在 5 ms 内被挂起、恢复 6 次，每次 ack 55～78 µs；DDI 的 `preempt` 计数在 3 s 里从 144 涨到 156。
- 系统据此认为节点一直在进展：每次抢占完成都会推进进展标记，见 [TDR 与引擎复位 › 进展与抢占](../../../external/dxgkrnl/tdr.md#进展与抢占)。
- 驱动自己的作为最后的处理仍会收尾：队列被判为 `SYNC_WAIT` 阻塞且 `status_scoreboards` 为 0 时，只有同组还有能运行的队列才续期；整组都阻塞或空闲时让截止时间到期，按作业超时杀组。挂起再恢复不重置截止时间（从 `LastProgress` 接着算）。详见[故障检测 › 队列与作业超时](../fault-detection/design.md#3.%20队列与作业超时)。
- 因此每次停止响应仍会在第 1 次写环后满 5 s 时杀掉这个组，写 `W sched: job timeout: group 4106 queue 0 … waited 5000 ms, deadline …`；系统一直看到抢占成功也不影响这条路径。
- 桌面静止时系统仍先按 `TdrDelay`（2 s）判超时（约 2.2 s），作业超时是第二道。
