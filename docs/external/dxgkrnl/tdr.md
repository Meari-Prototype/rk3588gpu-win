# TDR 与引擎复位

- 文档号：`EXT-DXG-TDR`。

本文件写 Windows 的超时检测与恢复（TDR）对内核驱动的规则：阶段、调用约束、注册表键、fence 契约、单引擎复位，以及硬件调度下的复位窗口与整卡收尾。每条写条件、系统的行为、对驱动的要求和依据。"进展与抢占"、"翻页队列超时"、"单引擎复位"与"硬件调度下的复位窗口与整卡收尾"四节的事实除标注外来自 dxgmms2 的反汇编与转储（映像版本见 [README](README.md#映像版本)），句中写明函数名。

TDR 进行中仍会调哪些 DDI、`CollectDbgInfo` 的 IRQL 见下文[期间仍会来的调用](#期间仍会来的调用)。提交、抢占与完成上报见 [调度、提交与完成](scheduling.md)。

## 阶段

| 阶段 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 检测 | 节点在 `TdrDelay` 内没有进展 | 先发 `DxgkDdiPreemptCommand` | 按抢占规则应答，见 [调度、提交与完成](scheduling.md#抢占) | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/thread-synchronization-and-tdr]` |
| 诊断 | 判定挂死 | 调 `DxgkDdiCollectDbgInfo`，`Reason` 是蓝屏码，提供 `pBuffer` 与 `BufferSize`。TDR 原因下要求驱动可分页、在 PASSIVE 运行 | 不能假设一定在 PASSIVE，见[期间仍会来的调用](#期间仍会来的调用)。缓冲是分页内存 | `[SDK: d3dkmddi.h:5836-5855]` |
| 单引擎 | 驱动报告了 `SupportPerEngineTDR` | 先调 `DxgkDdiResetEngine` | 实现见下文[单引擎复位](#单引擎复位)。返回失败即升级整卡复位 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8]` |
| 整卡停止 | 进入整卡复位 | 调 `DxgkDdiResetFromTimeout`，由它复位 GPU；调用期间没有别的线程在驱动里（运行时电源的两个 DDI 除外），应用也不能访问帧缓冲。返回时 GPU 不得再读写内存；返回失败即蓝屏 | 在这个 DDI 里做完复位：停掉 GPU、固件与全部槽 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:19-22]`、`[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_resetfromtimeout]` |
| 清理 | `ResetFromTimeout` 返回后 | 驱动的大部分函数可以再被调用。系统清理不再需要的资源：发 `Operation = DXGK_OPERATION_TRANSFER`、`Transfer.Size = 0` 的分页包（内存段里的分配被驱逐），或 `DXGK_OPERATION_UNMAP_APERTURE_SEGMENT`（aperture 段），再释放 swizzling 区间 | 这些调用期间除非绝对必要不访问 GPU；驱动在这一段处于常态，不持跨 DDI 的锁 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:26-36]` |
| 重启 | 清理完成 | 调 `DxgkDdiRestartFromTimeout`，通知驱动清理已完成、系统将恢复用这块适配器渲染 | 恢复调度；末尾把 last completed 推进到 last submitted | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:38]` |
| 结束 | 重启完成 | 复位前打开的上下文全判丢失，旧设备句柄失效：再调用返回 `0xC00002B6`（`DEVICE_REMOVED`） | 用户态按设备丢失处理，重开设备 | 开发板实测 |

## 判死的前提

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 节点上要有未完成的提交 | 节点没有已提交、未完成的作业 | 系统没有可判"无进展"的对象，超时检测不会启动 | 要验判死路径，注入故障之后必须有人提交作业 | `—` |
| 判死的对象是 fence | 一次提交的 fence 一直不完成 | 到 `TdrDelay` 就进上面的阶段表 | "没有提交"时不会有超时来收尾 | `—` |

- 板上例子：注入故障后 `kmtsmoke` 提交一次作业，约 2.2 s 后 TDR 到来（开发板实测）。

## 进展与抢占

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 按节点标记计时 | 每轮检测 | dxgmms2 的 `VidSchiCheckHwProgress` 逐个节点调 `VidSchiCheckNodeTimeout`；后者读节点的进展标记（64 位），与前一轮检测记下的快照比较 | `—` | `—` |
| 阈值是 `TdrDelay` | 标记没变 | 用"当前时刻 − 最后进展时刻"与 `TdrDelay × 10,000,000`（100 ns 单位）比较；时刻取自 `KUSER_SHARED_DATA.TickCount`，阈值取自全局 TDR 配置 `g_TdrConfig` 的一个字段。该字段按 `TdrDelay` 解释：缺省 2000 ms 与板上 2.23 s 相符 `[推断]` | `—` | `—` |
| 抢占完成计入进展 | 一次 `DMA_PREEMPTED` 处理完 | 完成抢占的 DPC（`VidSchiProcessDpcPreemptedPacket`）把抢占记录里的一个 64 位值写进同一标记；值变了就从当前时刻重新计 `TdrDelay`。该值随每次抢占递增 `[推断]` | 驱动可以按抢占规则一直应答；系统不会因抢占次数多判死 | `—` |
| 判超时的条件 | 标记在 `TdrDelay` 内没变 | 节点上还有未完成的包（节点的未完成包计数非 0）、没在复位、没有已判超时或待决 TDR 时，进单引擎复位或整卡 TDR | `—` | `—` |
| 抢占没有次数上限 | 只被抢占、从不完成 | `VidSchiCheckPreemptionTargetTimeout` 只看每节点的抢占截止时间；到点就 `VidSchiSubmitPreemptionCommand`，没有计数器 | `—` | `—` |
| 次数限制只管真 TDR | `TdrLimitTime` 窗口内 | 第 6 次 TDR 蓝屏 0x117；单引擎超时不入这个计数，另有每进程限制 0x142 | `—` | `—` |

- 板上对照：同一条 `kmtsmoke -Timeout 10000 -Hang -HoldMs 3000`，桌面静止时 2234 ms 判超时（`preempt=11 reset_engine=1`）；开着任务管理器时 10015 ms 不判（`preempt` 144→156、`reset_engine=0`）；只开第一个口时 10000 ms 不判（`preempt=52`；开发板实测）。
- 结论：一直能被抢占、命令流从不前进的任务没有触发点。判超时看的是"节点标记有没有变"，不是"任务有没有做完" `[推断]`。
- 上下文销毁也经过这条检查：`VidSchTerminateContext` 里的 `VidSchFlushContext` 以 `TdrDelay/2` 为一片等完成事件，每片调一次 `VidSchiCheckHwProgress`；不判超时就一直等待。

## 翻页队列超时

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 翻页队列也参与进度检查 | 有已提交、未完成的翻页项 | `VidSchiCheckHwProgress` 调 `VidSchiCheckFlipQueueTimeout`；返回非 0 就进 `VidSchiReportHwHang`，不再等节点 fence。转储栈：`VidSchiCheckHwProgress` → `VidSchiReportHwHang` | 翻页完成不只靠 GPU 节点 fence；驱动要按系统规则持续上报 `CRTC_VSYNC` | 开发板实测 |
| 翻页项靠垂直同步完成 | 驱动返回成功之后 | 下一次 `CRTC_VSYNC` 的目标号与地址都匹配（比对在 dxgmms2 的 `VidSchiProcessIsrVSync` 与 `VidSchiIsExpectedVSyncCookie`），才推进这次翻页 | `VidPnTargetId` 必须等于翻页项的目标号；复制时同一源接两个目标要各上报一张 | `—` |
| 目标号不对的后果 | cookie 的目标号非 0 且与通知的 `VidPnTargetId` 不等 | `VidSchiIsExpectedVSyncCookie` 返回 0，这张翻页永远不完成；到时限后整卡 TDR | 不要恒上报目标 0；按 Commit 记下的目标位图逐目标上报 | `—` |

- 复制/仅目标 1 的复现：`32.368` 起有 Present，`34.410532` 起每 3～6 秒一次 `0x117`，之后出现 `0x116`；第二次转储是 `VIDEO_TDR_FAILURE (116)`。两次栈相同，都从 `VidSchiCheckHwProgress` 进 `VidSchiReportHwHang`（开发板实测）。
- 同时 `ResetFromTimeout` 输出 `fence submitted 215 completed 215`：GPU 节点的 fence 全都完成了，未完成的是源 0 的翻页队列，因此不能只看"fence 有没有完成"判断显示路径是否健康（开发板实测）。
- 单口新路径同样有 Present 但从不 TDR；复制/仅目标 1 才复现，差别在目标 1 的翻页等的是目标 1 的 `CRTC_VSYNC`（开发板实测）。

## 调用约束

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 与其它 DDI 互斥 | TDR 的两个 DDI | 除运行时电源的 DDI 外，与所有 KMD 函数同步调用 | 不要自己再取跨 DDI 的互斥锁 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/thread-synchronization-and-tdr]` |
| ISR 与 DPC 仍会来 | 复位期间 | 中断与 DPC 不被挡住 | 复位路径要能处理中途到来的中断，共享状态要挡住 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/thread-synchronization-and-tdr]` |
| 时限 | 每次 DDI 调用 | 线程必须在 `TdrDdiDelay` 内离开驱动，超时蓝屏 0x116 | 复位预算要小于 5 s | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-registry-keys]` |
| 返回失败即蓝屏 | `ResetFromTimeout` 返回非成功 | 系统直接 bugcheck，没有更细的码 | 硬件失败与 DDI 返回值要分开处理 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_resetfromtimeout]` |

## 期间仍会来的调用

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 进行中仍会调 DDI | TDR 进行到复位阶段 | `ResetEngine` 与 `ResetFromTimeout` 之间仍放行 `DestroyContext` 等 DDI。板上：两次 TDR 的窗口里 `DestroyDevice`、`DestroyContext`、alive 探测的 `CreateDevice` 都被调过 | 这些入口要能处理"正在复位"的状态 | 开发板实测 |
| 调用串行 | 同一适配器上的 `CollectDbgInfo` | 系统一次只调一个 | 不用为并发调用加锁 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/threading-and-synchronization-zero-level]` |
| `CollectDbgInfo` 的 IRQL | TDR 第 1 阶段 | 调 `DxgkDdiCollectDbgInfo`，提供分页缓冲。头文件标 PASSIVE，微软的文档仍把它归零级同步，可以在任何时刻与高 IRQL 调；TDR 原因下要求驱动可分页、在 PASSIVE 运行 | 不能假设一定在 PASSIVE | `[SDK: d3dkmddi.h:5836-5855][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_collectdbginfo]` |

- 板上两次都在 PASSIVE。一次蓝屏显示的 IRQL 2 按日志判为日志环自旋锁造成的锁内 IRQL，不是这个 DDI 的入口 IRQL `[推断]`。

## 注册表键

系统键都在 `HKLM\System\CurrentControlSet\Control\GraphicsDrivers`，驱动不读，也不经 DDI 传给驱动 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-registry-keys]`。

| 键 | 缺省 | 含义 |
|---|---|---|
| `TdrLevel` | 3 | 0 = 关闭检测；1 = 只蓝屏；2 = RecoverVGA（未实现）；3 = 恢复 |
| `TdrDelay` | 2 s | 判定超时的等待时间 |
| `TdrDdiDelay` | 5 s | 驱动必须在此时间内离开 DDI，超时蓝屏 0x116 |
| `TdrLimitTime` | 60 s | 统计窗口 |
| `TdrLimitCount` | 5 | 窗口内第 6 次 TDR 蓝屏 0x117 |
| `TdrDebugMode` | 2 | 0 = 断进调试器；1 = 忽略超时；2 = 恢复且不打断；3 = 无条件恢复 |

## fence 契约

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 重启后推进 fence | 整卡复位重启 | 要求所有节点的 last completed 推进到 last submitted | 补报一次 `DMA_COMPLETED`，再清驱动自己的未完成记录 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/thread-synchronization-and-tdr]` |
| 分页包会重放 | TDR 之后 | 含 `Flags.Resubmission` 的分页包按原 fence 重放 | 记录必须幂等，见 [分页、段与 GPU 地址](paging-segments.md#分页包) | `[SDK: d3dkmddi.h:4320]` |
| 牵涉分页包就升级 | `ResetEngine` 会影响到分页包 | 系统改用整卡复位 | 单引擎复位不能动分页资源 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8]` |

## 单引擎复位

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 声明与实现绑定 | 驱动置 `SupportPerEngineTDR` | 系统先调 `ResetEngine`。置了这一位就必须实现 `QueryDependentEngineGroup`、`QueryEngineStatus`、`ResetEngine`，且 `CollectDbgInfo` 要支持 Level 0 | 三个 DDI 都要挂并能工作 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8]` |
| 节点成组 | 调 `QueryDependentEngineGroup` | 系统按 `DependentNodeOrdinalMask` 决定连带复位哪些节点 | 单节点驱动只上报自己的节点 | `[SDK: d3dkmddi.h:8198-8207]` |
| `LastAbortedFenceId` 的范围 | `ResetEngine` 返回成功 | 返回值必须落在最后完成到最后提交之间，越界蓝屏 0x119、参数 0xA | 返回时硬件不得再执行 ≤ `LastAbortedFenceId` 的包；更大的包会被系统重提交，因此也不得已经执行过 | `[SDK: d3dkmddi.h:8242-8247]` |
| 失败即升级 | `ResetEngine` 返回失败 | 系统改用整卡 `ResetFromTimeout`，TDR 类型记 9（`ENGINE_TIMEOUT_PROMOTED`） | 返回 `STATUS_UNSUCCESSFUL` 是合法做法，两条路都要能用 | `[SDK: d3dkmddi.h:10963]` |
| 谁来调 | 节点超时 | 两条检测路径都调：`VidSchiCheckHwProgress` 与 `VidSchWaitForCompletionEvent`，各自先 `VidSchiPrepareToResetEngine` 再 `VidSchiResetEngines`。板上每次 TDR 有两次 `ResetEngine`，分属哪条未查到 | `—` | 开发板实测 |
| 不调的情况 | 节点含页错误或无效 fence 标记 | 直接整卡复位，类型 10 或 11 | `—` | `[SDK: d3dkmddi.h:10964-10965]` |
| 不调的情况 | `SupportPerEngineTDR` 为 0、TDR 关闭、`QueryDependentEngineGroup` 失败、抢占依赖节点后已有整卡 TDR 挂起 | `VidSchiPrepareToResetEngine` 返回假，升级整卡（类型 9）。VidSch 全局数据里有一份取自 DRIVERCAPS 的 `SupportPerEngineTDR` 副本（按 `DXGK_DRIVERCAPS` 布局推断） `[推断]` | `—` | `—` |
| 不调的情况 | 快照时硬件队列为空且无引擎页错误 | 不调 DDI，按成功处理，`LastAbortedFenceId` 取最后完成值 | `—` | `—` |
| 调之前 | 每次 | 在 DIRQL 同步例程里取快照（`VidSchiSetNodeResettingStateAtISR`、`VidSchiResetEngine`）：节点置"复位中"（此后该节点的中断被忽略），记最后完成、最后提交与硬件队列头尾；再 `KeFlushQueuedDpcs`。主节点建 TDR 记录并取一次诊断信息（`0x141`） | 返回前上报的 `DMA_COMPLETED` 不被采信 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8]` |
| 返回成功后的检查 | `LastAbortedFenceId` 不在 [最后完成, 最后提交] 内（32 位回绕比较） | 蓝屏 0x119，参数 1 = 0xA | 取值必须落在快照的区间里 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8]` |
| 同节点其他上下文 | 返回成功 | 从队头逐个看硬件队列里 fence ≤ `LastAbortedFenceId` 的包（`VidSchiMarkDevicesInError`、`VidSchiResetEngines`）：渲染包的所属设备标错（设备丢失，原因 7）；遇到分页包或含特定标志位的设备，改用整卡复位。fence 更大的包按抢占处理，渲染包换新 fence 重提交，分页包按原 fence 重提交 | 只有 (最后完成, `LastAbortedFenceId`] 里有包的设备会丢；没有包在里面的设备不受影响 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8]` |
| 返回成功后的硬件状态 | 返回时 | 系统把节点的最后完成值直接置为 `LastAbortedFenceId`，不等驱动上报 | 复位已完成、硬件队列已空、节点能收新包；驱动自己的最后完成值也要置为它，此后不得再上报 ≤ 它的 fence | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_resetengine]` |
| 返回失败 | 返回非成功 | 仍按 `LastAbortedFenceId` = 最后提交标错设备，然后整卡复位 | `—` | `—` |
| 次数限制 | 单引擎超时（0x141） | 不计入整卡 TDR 的 `TdrLimitCount`（`TdrHistoryIsLimitExhausted`）；同一进程累计过多时系统拦下该进程的 GPU 访问（0x142） | `—` | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/timeout-detection-and-recovery]` |
| 并发 | `ResetEngine` | 属 GPU 调度类一级同步：不与 `SubmitCommand`、`PreemptCommand`、`BuildPagingBuffer`、`QueryEngineStatus` 并发；可与零级 DDI（`CreateContext`、`DestroyContext`、`CollectDbgInfo` 等）、ISR、DPC 并发 | 驱动自己的调度线程也要挡住 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/threading-and-synchronization-first-level][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/threading-and-synchronization-zero-level]` |
| `CollectDbgInfo` 零级 | 置了 `SupportPerEngineTDR` | `CollectDbgInfo` 必须支持零级同步，原因 0x117、0x141 时可分页、在 PASSIVE | 可能与其他零级调用同时进入，共用的暂存区要防重入 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_collectdbginfo][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8]` |
| 硬件队列深度 | DRIVERCAPS `SchedulingCaps.HwQueuePacketCap` | `VidSchInitializeAdapter` 在该值为 0 时取 14，上限 14 | 本驱动报告 0 | `[SDK: d3dkmddi.h:2016]` |

- 本节来自 dxgmms2 的反汇编，映像版本见 [README](README.md#映像版本)。函数名来自公共符号，结构字段没有类型信息。
- WDDM 的"引擎"指多 GPU 链接适配器里的物理适配器，单 GPU 恒为 0；复位粒度是节点 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8]`。
- 本驱动的复位实现见[引擎复位](../../kmd/recovery/engine-reset/README.md)。

## 硬件调度下的复位窗口与整卡收尾

本节写硬件调度节点上 `DxgkDdiResetHwEngine` 前后、以及升级为整卡复位时，系统怎样检查驱动的上报、怎样了结在途的工作。下文"节点状态字"指 dxgmms2 节点对象里记复位状态的 32 位字，"节点位图"指适配器对象上按节点一位的 `RTL_BITMAP`，"复位窗口"指节点状态字为 2 的一段。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 复位窗口的起止 | `DxgkDdiResetHwEngine` 返回成功 | `VidSchiResetHwEngine` 在节点自旋锁内把节点状态字置 2，再完成 TDR 恢复记录（`TdrCompleteRecoveryContext`）、用 `RtlClearBitEx` 清掉节点位图里该节点的位、把状态字写回 0，然后调驱动的 `DxgkDdiResumeHwEngine`。返回失败时不置 2，也不调 `ResumeHwEngine`，改走整卡复位 | 窗口落在驱动的 `ResetHwEngine` 返回之后、`ResumeHwEngine` 进入之前。`ResumeHwEngine` 进入时状态字已是 0，在入口补报不受检查 | dxgmms2 的反汇编、`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resethwengine.md:67]` |
| 完成类上报的检查 | 驱动经 `DxgkCbNotifyInterrupt` 上报类型 1、2、9、11、19 | `VidSchDdiNotifyInterruptWorker` 先查节点位图，该节点的位为 1 时静默丢弃；再读节点状态字：1 时静默丢弃，2 时蓝屏 0x119、子类型 0x10（驱动在引擎复位之后、系统恢复引擎之前上报了中断） | 窗口里不上报这几类 | dxgmms2 的反汇编、`[参考: ext-src/ms-learn-bugcheck-0x119/bug-check-0x119---video-scheduler-internal-error.md:43]` |
| 类型 12 与 17 同样检查 | 驱动上报 `HWQUEUE_PAGE_FAULTED`（12）或 `SUSPEND_CONTEXT_COMPLETED`（17） | 工作函数不判，交 ISR 处理函数 `VidSchiProcessIsrHwQueuePageFaulted`、`VidSchiProcessIsrSuspendContextCompleted`。两者各自查同一张节点位图与同一个状态字，判法与上一行相同：位为 1 或状态 1 时静默丢弃，状态 2 时蓝屏 0x119、子类型 0x10。类型 17 的节点由载荷里的上下文句柄找到 | 窗口里同样不上报这两类，留到 `ResumeHwEngine` 进入之后 | dxgmms2 的反汇编 |
| 不受窗口检查的类型 | 驱动上报 `SCHEDULING_LOG_INTERRUPT`（15）、`GPU_ENGINE_TIMEOUT`（16） | `VidSchiProcessIsrSchedulingLogFull`、`VidSchiProcessIsrGpuEngineTimeout` 不读节点状态字与节点位图 | 这两类在窗口里上报不触发子类型 0x10 | dxgmms2 的反汇编 |
| 只检查驱动的上报 | `VidSchDdiNotifyInterruptWorker` 的第三个入参 | 驱动经 `DxgkCbNotifyInterrupt` 上报时（`VidSchDdiNotifyInterrupt`）为 1；系统自己合成通知时（`VidSchiCallNotifyInterruptAtISR`，调用者有 `VidSchiCompletePendingCommandInNodeHwQueue`、`VidSchiForceTdr`）为 0。为 0 时类型 1、2、9、11、19 不查节点位图、不判状态 2 | 驱动的上报一律受检查 | dxgmms2 的反汇编 |
| 整卡复位不开窗口 | 升级为整卡复位 | 节点状态字只在 `VidSchiResetHwEngine` 的成功一支置 2，整卡复位的路径不置 2；`VidSchiReportHwHang` 判定要整卡恢复时用 `RtlClearAllBitsEx` 清空整张节点位图 | 整卡复位前后的上报不触发子类型 0x10 | dxgmms2 的反汇编 |
| 升级的路径 | 单引擎复位失败 | `VidSchiCheckHwProgress` 在 `VidSchiResetEngines` 失败后把原因记为 9，确认没有待决的 TDR 后进 `VidSchiReportHwHang`；dxgkrnl 随后由 `DXGADAPTER::PrepareToReset` 调 `DxgkDdiResetFromTimeout` | — | dxgmms2、dxgkrnl 的反汇编 |
| 升级前系统了结在途工作 | `VidSchiReportHwHang` 判定要整卡恢复（`TdrIsRecoveryRequired`） | 清空节点位图，置 VidMm 的停止委托标志（见下文"VidMm 何时把栅栏写入交给驱动"一行），调 `VidSchiCompleteAllPendingCommand`。硬件调度节点上由 `VidSchiRundownHardwareScheduledContexts` 对节点上每个硬件上下文调 `VidSchiRundownHardwareContext`：已交给驱动的包经 `VidSchiRundownHardwarePacket` 先 `VidSchiSimulateProgressFenceCompletion`（替它写硬件队列的进度栅栏，只增不减），再 `VidSchiCompleteHwQueuePacket`；尚未交出的包 `VidSchiReleasePacketToGpu`；有在途挂起请求的上下文，已完成的挂起栅栏置为请求值、减计数、调 `VidSchiCheckHwSchNodeProgress` 与 `VidSchiSignalRegisteredEvent`，与挂起完成的 DPC 同一套处理。这些都在 `DxgkDdiResetFromTimeout` 之前 | 整卡复位之后不补报已交出的包与在途挂起的完成；驱动写进度栅栏要用比较交换 | dxgmms2 的反汇编 |
| 了结时不执行包里登记的栅栏写入 | 被了结的包里有驱动经 `DxgkDdiSignalMonitoredFence` 登记的写入 | `VidSchiSimulateProgressFenceCompletion` 只写进度栅栏，不执行包里登记的 monitored fence 写入。系统处理没有执行的包一律如此：`SubmitPagingToHwQueue`、`SubmitRenderToHwQueue` 在提交 DDI 失败时先 `VidSchiMarkDeviceAsError`（原因 0x13），再模拟进度栅栏，同样不写登记的栅栏；被置错设备的同步对象由 `VidSchiSignalRegisteredSyncObjects` 经 `_VIDSCH_SYNC_OBJECT::SetToAlwaysSignaled` 置为恒有信号 | 不执行的包，不补写其中登记的栅栏 | dxgmms2 的反汇编、`[SDK: shared/d3dukmdt.h:1786-1788]` |
| VidMm 何时把栅栏写入交给驱动 | VidMm 收尾分页缓冲时要发 monitored fence 信号（`VIDMM_GLOBAL::SignalMonitoredFence`，调用者 `VIDMM_GLOBAL::EndPreparation`、`VIDMM_GLOBAL::FlushPagingBufferInternal`） | 硬件调度、且 VidMm 的停止委托标志为 0 时调驱动的 `DxgkDdiSignalMonitoredFence`；否则由 `EndPreparation` 自己发信号（`VidSchSignalSyncObjectsFromCpu` 或 `VidSchSignalSyncObjectsFromGpu`）。该标志在 `VidSchiReportHwHang` 判定整卡恢复时与 `VIDMM_GLOBAL` 析构时置 1，在 `VIDMM_GLOBAL::RestoreFromPurge` 清 0 | 从升级整卡复位到清理结束，驱动收不到新的栅栏写入登记；清理期里驱动手上的登记都早于升级 | dxgmms2 的反汇编 |
| 迟到的挂起完成 | 了结之后驱动又上报同一请求的 `SUSPEND_CONTEXT_COMPLETED` | `VidSchiProcessSuspendContextCompletedDpc` 在栅栏不大于已完成值时忽略，大于请求值时蓝屏 0x119、子类型 0x11 | 晚到的同值上报无害；不上报大于请求值的栅栏 | dxgmms2 的反汇编、`[参考: ext-src/ms-learn-bugcheck-0x119/bug-check-0x119---video-scheduler-internal-error.md:44]` |
| 作废的上下文 | 驱动调 `DxgkCbInvalidateHwContext` | `VidSchInvalidateHwContext` → `VidSchMarkDeviceAsError` → `VidSchiMarkDeviceAsError`：设备置错，该设备的硬件上下文按上面的 `VidSchiRundownHardwareContext` 了结，在途挂起同样按完成了结；再 `VidSchiSignalRegisteredSyncObjects`、`VidSchiNotifyDeviceRemoved` | 被作废的上下文不补报挂起完成 | dxgmms2 的反汇编 |

- 节点位图的置位：经 `RtlSetBitEx` 置这张位图的调用只在 `VidSchEscape` 里，其它写法没有逐条查；`ResetHwEngine` 执行期间驱动的上报是否被位图静默丢弃，未查明 `[推断]`。
- 系统设备（分页进程）在整卡了结中不经 `VidSchiMarkDeviceAsError`，它自己的 monitored fence 有没有等待者没有追到；用户设备在整卡复位后判丢失时，同步对象是否都经 `SetToAlwaysSignaled` 也没有逐条核 `[推断]`。
- 本驱动的复位窗口门控见[硬件队列提交与进度栅栏 › 引擎复位窗口里的上报](../../kmd/hw-scheduling/hwq-submit/design.md#引擎复位窗口里的上报)。
