# 运行时电源组件的设计

本文件写整个 GPU（组件 0、节点 0）的运行时电源：开关与取值、组件 0 的报告与系统请求、切换工作项与完成协议、整卡运行时下电与上电及失败处理、活跃引用、驱动自管的空闲下电、断电期间各入口的处置、与整卡复位和硬件调度的互斥、生命周期、诊断读数与板上负载，以及状态表、锁与 IRQL。系统规则的原文见 [platform.md](platform.md)；开关、常量、日志行与计数见 [reference.md](reference.md)。

## 概述

组件 0 的 F1 是"整个 GPU 温断电"：引擎挂起（能运行的组挂起保留、用户 AS 槽解绑）、停 MCU、AS0 停用、L2 下电、整卡断电，固件段、AS0 页表、内存池与镜像副本都保留，`HwState` 记 `OFF_KEPT`。F0 是温重启：上电、软复位、重拷固件段、启动 MCU，挂起保留的组按 `RESUME` 绑回。两步都调用现有的 `GpuPowerSuspendLocked` 与 `GpuWarmResumeLocked`（`driver/device.c`），本模块不另写上下电序列，也不写任何 PMU、CRU 或 GPU 寄存器位。

开关 `Parameters\GpuRtpm` 选三种模式：

| 模式 | 组件 0 对系统 | 谁决定 F 状态 | 活跃引用 |
|---|---|---|---|
| 0（缺省） | 与没有本模块时相同 | — | 什么都不做 |
| 1 | 报两个 F 状态 | 系统下发 | `DxgkCbSetPowerComponentActive` / `Idle` |
| 2 | 照旧只报 F0 | 驱动自己判空闲 | 计数；组件在 F1 时唤醒并等 F0 |

| 微模块 | 做什么 | 是否写寄存器 |
|---|---|---|
| `KMD-PWR-RTPM-CALC` | 开关的模式、F 状态的取值、组件 0 的应答、报告数的调整、请求入参、一次切换的动作判定 | 否 |
| `KMD-PWR-RTPM-EXEC` | 整卡运行时下电与上电，失败处理 | 是（经现有的温断电与温重启） |
| `KMD-PWR-RTPM-FST` | 组件 0 的报告、系统请求、切换工作项、完成协议、生命周期 | 是（经执行体） |
| `KMD-PWR-RTPM-REF` | 活跃引用 | 否（需要时经切换工作项） |
| `KMD-PWR-RTPM-IDLE` | 驱动自管的空闲计时器、空闲边沿与取消、F1 期间到达的提交 | 否（经切换工作项） |
| `KMD-PWR-RTPM-GATE` | 断电期间各入口的归类与放行、整卡复位与切换的互斥、F1 期间的整卡复位、硬件调度的四个 DDI | 否 |

## KMD-PWR-RTPM-CALC 纯判定与取值

纯逻辑在 `driver/gpu_rtpm_calc.h`：只计算、不访问硬件、不取锁、不包含 WDK 头，驱动与主机单测（`test/hosttest_core.c` 的 `KMD-PWR-RTPM calc`、`plan`、`comp`、`idle`、`gate` 五节）用同一份。它只包含 `driver/rtpm_common.h`（模式、组件项 `RKG_RTPM_COMP`、F 状态的结构 `RKG_RTPM_FSTATE` 与组件标志）与 `driver/vid_ids.h`（节点 0 的节点序与表示"没有引擎"的引擎数），不包含视频头；开关换算复用 `driver/video_rtpm_calc.h` 的 `RkgVidRtpmModePlan`，调用方 `driver/gpu_rtpm.c` 经 `rk3588gpu.h` 拿到它。

### 组件 0 的应答

- 组件表里组件 0 的表项在三种模式下都不改：`StateCount` 1、`Flags` 0、节点 0、名字 `GPU CSF`。视频与显示的代码都按"`StateCount` 小于 2"跳过组件 0，表项不变时它们一行都不用改。
- 模式 1 时组件 0 对系统的应答由 `RkgGpuRtpmComp0` 给出：`StateCount` 2、`Flags` `0x6`（`DriverCompletesFStateTransition` 与 `TransitionTo_F0_OnDx`）；两个 F 状态的取值由 `RkgGpuRtpmFState` 给出。`POWERCOMPONENTINFO`（`RkgQaiPowerComponentInfo`）对组件序 0 用这两份，映射（`DXGK_POWER_COMPONENT_ENGINE`、节点 0）、名字与 GUID 照旧取表项。
- 组件类型保持 `ENGINE`：节点 0 是引擎，规则要求一个引擎至多一个组件、组件映射到引擎，系统才能按引擎判忙闲。本板系统不下发 F1 一事由模式 2 解决，不靠改类型。
- 置 `TransitionTo_F0_OnDx`：D3 之前系统先把组件带回 F0。驱动另在 D3 之前自己检查一次（见"生命周期"），两层都成立时 D3 与 D0 的编排只面对"硬件在运行"。

### 报告数的调整

`RkgGpuRtpmCompMerge`（内部调 `RkgGpuRtpmReport`）在合表（`RkgRtpmCompBuildAll`）之后、发布节点数之前执行：

| 情形 | 组件数 | 报告数 |
|---|---|---|
| 模式不是 1 | 不变 | 不变 |
| 模式 1，合表的报告数不为 0（`VideoRtpm` 或 `DisplayRtpm` 为 1） | 不变 | 不变 |
| 模式 1，合表的报告数为 0、组件数为 0（`VideoRtpm` 0） | 1（补建组件 0 的表项，取值与合表建出的组件 0 逐字段相同） | 1 |
| 模式 1，合表的报告数为 0、组件数不为 0（`VideoRtpm` 2：表照建、不报告） | 不变 | 1 |

- 显示组件序不受影响：报告数为 0 时一定没有显示组件。
- 能力位 `DRIVERCAPS.SupportRuntimePowerManagement` 仍是"报告数不为 0"，模式 1 时恒为真。

### 请求入参

`RkgGpuRtpmRequestPlan(Mode, F)`：模式 1 时 F0、F1 合法，其余越界；模式 0 与 2 回 `PASS`，交回现有的 `RkgFStateRequestPlan`（组件 0 状态数 1：F0 收下不动作、其余参数无效），行为与没有本模块时相同。

### 一次切换的动作判定

`RkgGpuRtpmPlan(Cur, Want, Stopping, Tdr, EngState, HwState, Refs, Busy)` 返回九种动作之一，次序固定：

1. 停止中 → `REFUSE_STOPPING`。
2. `Cur` 或 `Want` 不是 0、1 → `REFUSE_STATE`（表外入参不动作；系统请求照样完成一次，拒绝行写出原值）。
3. 已在目标 → `NONE`。
4. 要 F1：整卡复位进行中 → `REFUSE_TDR`；引擎不是 `READY` 或 `HwState` 不是 `FW_RUNNING` → `REFUSE_STATE`；活跃引用数不为 0 → `REFUSE_REF`；忙 → `REFUSE_BUSY`；否则 `DOWN`。
5. 要 F0：整卡复位进行中 → `DEFER_TDR`；否则 `UP`。

拒绝与推迟都不动硬件。写法与视频组件的 `RkgVidRtpmPlan` 相同。

"忙"由切换工作项在判定之前取（`gpuRtpmBusy`，`driver/gpu_rtpm.c`），两条提交路径各一项，另加一项"等系统复位"：

| 路径 | 字段 | 含义 |
|---|---|---|
| 内核态提交 | `Eng->RetireCount`（`RetireLock` 下读） | 节点 0 退役表的项数：提交时追加、fence 上报时摘下，不为 0 即有未退役的提交（含待发链上的作业） |
| 硬件调度 | 每个组队列（`QueuePath` 为 `GROUP`）的 `RKG_HWQ.Staged` 与 `RKG_QUEUE.HwqHeld`（`DevListLock` 下遍历，字段用互锁读） | 待发表上的作业数；驱动已收下、尚未释放的作业数。无组队列（系统、GDI 上下文）不计：它们的提交由 CPU 执行，断电期间仍然执行（"KMD-PWR-RTPM-GATE"的入口归类表） |
| 等系统复位 | `GpuRtpm.HwResetWait`（互锁读） | 1 = 驱动已向系统报 `GPU_ENGINE_TIMEOUT`，系统的单引擎复位（`ResetHwEngine` → `ResumeHwEngine`）或整卡复位尚未完成，见"KMD-PWR-RTPM-GATE"的"上报引擎超时之后" |

## KMD-PWR-RTPM-EXEC 整卡运行时下电与上电

执行体在 `driver/device.c`，调用者持 `CtlLock`、PASSIVE。

### 为什么不用 D3 与 D0 的编排

`GpuAdapterPowerDownLocked` / `GpuAdapterPowerUpLocked` 另做视频单元下电与上电、TDR 收回、选档线程暂停与失败时的冷拆除。运行时路径只做"选档线程停止换档 → `GpuPowerSuspendLocked`"与"`GpuWarmResumeLocked` → 选档线程继续"：

- 视频单元在各自的电源域里，与 `PD_GPU` 无关，不调 `RkgVidLifeDown` / `Up`。
- 整卡复位进行中时判定已经拒绝 F1，不调 `RkgTdrAbandon`。
- 显示与扫描光圈经 VOP2 与它自己的 IOMMU，不经 Mali，不动显示。
- 选档线程暂停时温控取样一并停止（`docs/kmd/power/thermal/README.md`："D3 期间选档线程不读温度也不调档"），F1 期间同样如此，回到 F0 后到期即调整一次。

### 下电 `GpuRtpmPowerOffLocked`

1. `HwState` 为 `OFF_KEPT` 且 `Eng->RtpmOff` 为 1：已在 F1，只记 `Cur` = F1。
2. 置 `Eng->RtpmOff` = 1、`GpuDvfsPause`、`GpuPowerSuspendLocked(Dev, "gpu rtpm F1", &Step)`。
3. 成功：`Cur` = F1、`ToF1` 加一、记 `LastDownUs`，写一行切换行。
4. 失败按下一节处理。

### 下电失败的处理

与 D3 不同，运行时路径失败时不冷拆除、不终止组：

| 失败在哪一步 | 状态 | 处理 | 结果 |
|---|---|---|---|
| 第 1 步（引擎挂起），或前提不成立（`StepOut` 为 `RK3588GPU_STEP_STATE`） | `RkgEngineSuspend` 自己的回退已把引擎改回 `READY`，硬件没动过 | 清 `RtpmOff`、`GpuDvfsResume`；写一行 `W`（步骤名与状态码） | 组件留在 F0，计 `Fail` |
| 第 2～4 步（停 MCU、AS0 停用、L2 下电、整卡断电） | MCU 已停或状态不确定 | 写一行 `E`；`HwOn` 仍为 1 时先 `GpuSetHwOn(FALSE)`；补做 `GpuPowerDown`；成功时置 `OFF_KEPT` 再走温重启，失败时直接冷 bringup | 组件留在 F0，计 `Fail` |

- `GpuPowerDown` 在已断电时不重复写序列：成功断电后它把 `PowerPath` 置 `NONE`，再调用时走"没有上电路径"一支，只写一行 `I`；驱动路径的 `GpuPowerSeqOff` 自己读 PMU 的 `0x290` 判"已断电"，已断电时不写断电序列，只再写一次关门。
- 先关 `HwOn` 的原因：第 2、3 步失败时 `HwOn` 还是 1，ISR、DPC 与持 `HwRundown` 的入口会继续读写寄存器；整卡断电之后的寄存器访问会使整机停止响应。`GpuSetHwOn(FALSE)` 经同步例程清标志并等 `HwRundown` 排空。

### 上电 `GpuRtpmPowerOnLocked`

1. `HwState` 不是 `OFF_KEPT`：已在 F0，清 `RtpmOff`、记 `Cur` = F0。
2. `GpuWarmResumeLocked(Dev, "gpu rtpm F0", &WStep)`；成功时 `ToF0` 加一。
3. 温重启失败：照 `GpuAdapterPowerUpLocked` 的回退，`GpuTeardownLocked(ColdLost = TRUE)` 收回保留的内存，再 `GpuBringupLocked` 冷 bringup（经过启动恢复）；写一行 `E`，计 `Fail`。冷 bringup 之后旧组按冷丢失处理，这是唯一会让应用丢上下文的情形，与 D0 温重启失败时相同。
4. 不论结果，清 `RtpmOff`、`Cur` = F0，记 `LastUpUs` 与 `MaxUpUs`。最终成功时 `GpuClockLogActual` 与 `GpuDvfsResume`。
5. 冷 bringup 也失败时 `HwState` 按现有规则落到 `BROKEN` 或停在失败的那一步；组件仍记 F0，此后的判定按"`HwState` 不是 `FW_RUNNING`"拒绝 F1。

每条运行时路径里的 `GpuTeardownLocked` 之后都紧跟 `GpuBringupLocked`。

### 温重启的耗时

组件 0 声明的 F1 `TransitionLatency` 按温重启的实测最长耗时取（取值见 [reference.md](reference.md)"常量与取值"）。`DXGK_POWER_RUNTIME_STATE` 的定义：`TransitionLatency` 是"the time the component takes to return to the F0 state" `[SDK: shared/d3dkmddi.h 的 DXGK_POWER_RUNTIME_STATE]`，声明值不得小于实际耗时。

开发板实测最长的一次温重启 155475 µs，各段（日志时间戳之差）：

| 段 | 耗时 | 之前的日志写穿 |
|---|---|---|
| 进入温重启 → 上电前读 PMU 与 CRU（P0） | 16.4 ms | `GpuWarmResumeLocked` 开头的 `GpuLogPersistIfOpen` |
| 选上电路径 → 时钟切换（P1、P2） | 17.7 ms | `driver/acpi.c` 上电开始处 |
| 时钟 → 电源域上电（P3，PMU 轮询 2 次） | 21.1 ms | `GpuPowerSeqOn` 的"电源域切换" |
| P3 → 撤总线空闲（P4，轮询 1 次） | 19.0 ms | `GpuPowerSeqOn` 的"GPU 总线接入" |
| 第一次读 GPU 寄存器 → 读回 `GPU_ID` | 20.3 ms | `driver/acpi.c` 第一次读之前 |
| 软复位 | 13.5 ms | `GpuOpReset` 写 `GPU_CMD` 之前 |
| AS0 页表恢复（`AS_COMMAND UPDATE` → 读回） | 14.4 ms | `GpuAs0Enable` |
| 重拷固件段、`MCU_CONTROL = AUTO` → MCU 启动（MCU 自报 122 µs） | 15.5 ms | `driver/fw.c` 启动 MCU 之前 |
| 全局接口初始化 → 配置请求确认 | 16.2 ms | `driver/iface.c` 发配置请求之前 |

- 9 段合计约 154 ms，几乎全部是风险点之前的日志写穿（`GpuLogPersist`：开关 `LiveLog` 为 1 时把新日志同步写进日志文件）。发行缺省为 0、不落盘；下面这组读数取自开发板上安装脚本把 `LiveLog` 写成 1 的配置。硬件本身很快：MCU 启动约 120 µs，电源域与总线的轮询 1～2 次完成，时钟切换与页表恢复各只有几次寄存器写。
- 写穿的耗时随存储的负载变化，同一块板上每处 5～21 ms：同一组里 47686 µs 的一次各段约 5 ms，100166 µs 的一次各段约 11 ms，155475 µs 的一次各段约 16 ms。耗时由写穿的次数（9 次）与每次的存储延迟决定，不是偶发的单步长尾；按温重启 342 次那组实测（最长 76608 µs）取的声明值 154 ms低于这一结构下可以出现的耗时。
- 按段核对：每一段的起点都是一次 `GpuLogPersist` 或 `GpuLogPersistIfOpen`，段内的轮询都在 1～2 次之内完成，没有按时钟节拍睡眠的等待。
- 上面这张表与 2 倍的声明值都是切换路径还在同步写穿时的读数。声明值按全部实测里的最长值取 2 倍，不随下一条改动。
- 运行时切换不在持 `CtlLock` 时同步写穿（推翻了原先"不在运行时路径上去掉写穿"的取舍）。切换工作项的 `gpuRtpmDo`（`driver/gpu_rtpm.c`）在温断电、温重启前后经 `GpuLogDeferSyncEnter` / `GpuLogDeferSyncLeave` 进出"本线程推迟同步落盘"（`driver/log.c`）：期内本线程沿途的 `GpuLogPersist`、`GpuLogPersistIfOpen` 不拿文件锁 `mFileMutex`、不访问文件，只叫醒落盘线程；落盘线程还没建（驱动加载后约 10 s 内）时什么都不做，同 `GpuLogPersistStep`。这 9 处调用本身不改，判断在 `log.c` 的落盘入口按当前线程做。
  - 依据（2026-12-24 开发板实测，第一次在只插 SD 卡的系统上跑这一组）：无负载 64 次上电里 1 次超过 311 ms（892 ms）；后台有写负载时 8 次里 7 次超过 311 ms，最长 4.92 s。每次慢上电多出来的时间 99.98% 以上在同步写穿里，等文件锁、写、刷盘三段都出现过秒级；各硬件步骤扣掉写穿都不到 2 ms。下电一侧 `GpuMcuHaltAndDisable` 那一处写穿最长 4.89 s，又让排在它后面的一次上电在队列里等了 3.1 s。
  - 主要理由：写负载下一次上电过了 2 s，系统判超时、整卡复位（`CollectDbgInfo reason 0x141` → `0x117`），不只是超出 311 ms 的预算。切换期间持 `CtlLock`，提交方都在等；写穿在 SD 卡上没有上界。视频组件的运行期切换、调度线程与慢复位早已按"锁内只叫醒落盘线程"改过，整卡这一处是剩下的例外。
  - 失败分支照常同步写穿：`GpuRtpmUpLocked` 温重启失败转冷 bringup 之前、`GpuRtpmPowerOffLocked` 第 2～4 步失败的回退之前先出推迟期，失败现场正是要落盘的时候。`stop` 的同步唤醒（`RkgGpuRtpmSuspend`）、D0/D3、开机 bringup、电源循环 Escape、整卡复位都不经 `gpuRtpmDo`，照常同步写穿；逐步落盘（残留状态时 `GpuLogSetStepPersist(TRUE)`）打开时推迟期内也照常同步写穿。
  - 代价：运行时切换的成功路径上若整机停止响应，日志文件可能缺最后不到 1 s 的行（落盘线程每秒醒一次，或环里攒够 128 KB 时被叫醒）。
  - 按修前读数扣掉写穿，正常上电应只剩约 2 ms 的硬件步骤（无负载时修前中位数 29 ms，其中写穿占 94%）。回归片是 `KMD-PWR-RTPM:idlegap-sdload`（写负载下 32 轮，见 [testing.md](testing.md)）。

### 引擎挂起与恢复的"运行时电源"一支

`RkgEngineSuspend` 与 `RkgEngineResume`（`driver/engine.c`）在 `Eng->RtpmOff` 为 1 时：

- 挂起只换一行日志（`engine: suspended for the runtime power off ...`），步骤不变：先置 `SUSPENDED`，再排空 `Eng->Rundown`，挂起全部能运行的组。
- 整个下电做完、组件到 F1 之后，切换工作项调 `RkgEngineRtpmRundownOpen` 重开 rundown（引擎仍是 `SUSPENDED`）：只读缓存或只改内存的入口在断电期间仍然进入（见"KMD-PWR-RTPM-GATE"）。下电第 2～4 步进行期间 rundown 仍是收掉的，入口照旧被拒。
- 恢复在置 `READY` 之前取一次 rundown：取得到说明断电完成时已重开（此时可能有在途的只读入口持着引用），只放掉、不再重开；取不到（下电第 2～4 步失败之后的温重启）仍然重开。
- 换一行日志（`engine: resumed for the runtime power on ...`）。

`RtpmOff` 为 0 时两函数逐字不变。

`RkgSchedSuspendAllLocked`（`driver/group.c`）挂起能运行的组、终止不能运行的组；另有一种情形对能运行的组发 `TERMINATE`：组所在进程的预留区已不可达（挂起门判 `RKG_RG_KEEP_UNMAPPED`，进程正在拆除），挂起会让固件把 tiler 堆上下文写回已不可达的预留区。

## KMD-PWR-RTPM-FST 组件 0 的报告、系统请求与完成协议

### 开关与报告

- 开关在 `RkgVidNodesSet`（`driver/qai.c`）里与 `VideoRtpm`、`DisplayRtpm` 同处读一次（`RkgGpuRtpmSwitchRead`）：三个开关共同决定组件表与报告数，必须同处同次读。一次启动设备之内不变，回到 D0 不重读。
- 合表之后按 `RkgGpuRtpmCompMerge` 改组件数与报告数，组件表与报告数在发布节点数之前写好（与视频同一约束）。
- 模式不为 0 时写一行启动行；模式 0 不写。

### 系统请求（模式 1）

- `RkgDxgkSetPowerComponentFState`（`driver/rtpm_hub.c`）在计数之后、`RkgFStateRequestPlan` 之前分派：组件序 0 且报告数不为 0 时调 `RkgGpuRtpmRequestPlan`。越界回 `STATUS_INVALID_PARAMETER` 并写一行 `W`（只写第一次）；合法时经登记表（`GPU_DEVICE.RtpmHub.Sinks`）交 `RkgGpuRtpmSysRequest`（`driver/gpu_rtpm.c`），返回 `STATUS_SUCCESS`；`PASS` 时照旧往下走。不进视频的工作项。
- `RkgGpuRtpmSysRequest` 不高于 `DISPATCH`，不取 `CtlLock`、不访问硬件、不等待：在 `GpuRtpmK.Lock` 下记 `SysTarget` 与 `SysPending`，没有排着的工作项时排一次，否则置 `Requeue`。没有工作项或正在停止时，在返回之前同步调一次完成回调并写一行 `W`（只写第一次）。
- 控制请求不另写：GPU 一侧读 `driver/rtpm_hub.c` 的控制请求 DDI 记下的 `Dev->RtpmHub.PmState`（1 准备启动、2 已启动、3 已停止）。

### 切换工作项

组件 0 用自己的一个 `IO_WORKITEM`（`GpuRtpmK.Work`，模式不为 0 时启动设备分配），在 PASSIVE 执行。工作项以本驱动的驱动对象作 `IoObject`（`RkgDispDriverObject()`，`ExAllocatePool2` 加 `IoInitializeWorkItem`，排队用 `IoQueueWorkItemEx`）：工作项在排队或正在执行时系统为这个对象保持一份引用，例程返回之前本驱动映像不会被卸载；ACPI 的物理设备对象不行，它不是本驱动的对象。

1. 在 `GpuRtpmK.Lock` 内核对"停止中"，为真就直接收尾（停止一侧在取 `CtlLock` 之前等"已排队"归零）。
2. 按 2 s 上限取 `CtlLock`（与电源循环测试同一上限）。取不到时写一行 `W`（只写第一次）、留着请求、置 `Requeue`，收尾时再排。
3. 取到后记下本线程（`GpuRtpmK.WorkThread`），重查"停止中"，依次处理：
   - "要打开"（`WantOn`，目标 F0，来源 `ref <来由>` 或 `submit`）；
   - 系统请求（`SysPending`，来源 `system`）；
   - "要关闭"（`WantDown`，目标 F1，来源 `idle`；只在模式 2 处理）。
4. 每一项先调 `gpuRtpmDecide`：以互锁操作写 `Switching`，再读 `Tdr.Active`；取"忙"；在 `GpuRtpmK.Lock` 下取引用数并交 `RkgGpuRtpmPlan`；判到 `DOWN` 时在同一段临界区里清"在 F0"事件。`DOWN` 调 `GpuRtpmPowerOffLocked`、`UP` 调 `GpuRtpmPowerOnLocked`，做完清 `Switching`，组件回到 F0 时置"在 F0"事件。其余动作清 `Switching`、不动硬件，拒绝与推迟写一行 `W`。
5. 系统请求做了动作（含拒绝、已在目标、表外入参）时先在锁下清 `SysPending`；`DEFER_TDR` 与 `REFUSE_STOPPING` 留着。
6. 放掉 `CtlLock` 之后调完成回调，最后在锁下清 `Queued`；有 `Requeue` 时再排一次。

"要打开"先于系统请求：系统要 F1 而同时有引用或作业时，先回到 F0，再按此刻的引用与作业判定，按 `REFUSE_REF` 或 `REFUSE_BUSY` 拒绝，系统请求照样完成一次。

### 完成协议

- 每一次系统请求恰好调一次 `DxgkCbCompleteFStateTransition(DeviceHandle, 0)`：做了下电或上电、拒绝、已在目标都算完成；"整卡复位推迟"与"设备正在停止"两种不在工作项里调，前者由整卡复位结束之后的再排完成，后者由停止设备一侧补调。
- 完成回调在放掉全部驱动锁之后调；工作项先清 `SysPending`、再调回调：系统可能在回调返回之后立刻下发下一次切换，那时标记必须已是 0。
- 停止设备（`RkgGpuRtpmStopComplete`）：停工作项之后，`SysPending` 为 1 时，电源管理状态不是"已停止"就补调一次并写一行 `I`；已收到 `STOPPED` 时只清标记并写一行 `W`。判定是 `wddmif.h` 的 `RkgRtpmStopPlan`，与视频组件同一份。

### 与整卡复位的互斥

`DxgkDdiResetFromTimeout` 可与两个运行时电源 DDI 同时调用，整卡复位不取 `CtlLock`。本模块用一对标志：切换工作项在每次判定之前先以互锁操作写 `GpuRtpm.Switching`，再读 `Tdr.Active`；整卡复位一侧在已置 `Tdr.Active` 之后、取 `HwGate` 独占之前读 `Switching` 直到归零。整卡复位一侧的等待、等待上限与 F1 期间的整卡复位见"KMD-PWR-RTPM-GATE"。推迟的 F0 留在 `SysPending` 或 `WantOn`，`RkgDxgkRestartFromTimeout` 清掉 `Tdr.Active` 之后调 `RkgGpuRtpmKick` 再排。

### 生命周期

| 时机 | 调用 | 做什么 |
|---|---|---|
| 启动设备：`RkgVidNodesSet` 之后 | `RkgGpuRtpmInit` | 初始化锁与"在 F0"事件（只一次）；清请求、"停止中"、引用数与 `RtpmOff`；`Cur` = F0；模式 2 时初始化空闲计时器与 DPC（只一次）；模式不为 0 时分配工作项（只分配一次，`IoObject` 是本驱动的驱动对象），驱动对象没有登记或分配失败写一行 `W`；模式 2 布置一次空闲计时器 |
| D3 分支、停止设备与关机（`GpuShutdownTeardown`）、电源循环测试：取 `CtlLock` 之前，紧挨 `RkgVidRtpmSuspend` | `RkgGpuRtpmSuspend(Dev, Entry)` | 置"停止中"；取消空闲计时器并 `KeFlushQueuedDpcs`；每 1 ms 读一次"已排队"，至多 1 s；取 `CtlLock`，在锁内判 `Cur` 为 F1（或 `HwState` 为 `OFF_KEPT` 且 `RtpmOff` 为 1）时同步调 `GpuRtpmPowerOnLocked`（来源 `stop`）；模式不为 0 时写一行入口行（见下文"入口行"）；放锁后置"在 F0" |
| 停止设备：`RkgVidRtpmStopComplete` 之后 | `RkgGpuRtpmStopComplete` | 补调完成回调（见"完成协议"） |
| D0 编排成功之后（`GpuAdapterPowerUpLocked`）、电源循环测试两处"没有断电" | `RkgGpuRtpmResume` | `Cur` = F0、清"停止中"、置"在 F0"；有留着的请求时 `RkgGpuRtpmKick`；模式 2 布置一次空闲计时器 |
| 拆除（`GpuReleaseHwLocked`） | `RkgGpuRtpmFree` | 置"停止中"，取消空闲计时器并排空 DPC，再等一次"已排队"归零，释放工作项；等不到时不释放 |

- 进 D3、停止设备与电源循环测试之前组件在 F1 时先同步回到 F0，原路径都按"硬件在运行"写，不为 `OFF_KEPT` 另写分支（与视频组件置 `TransitionTo_F0_OnDx` 同一理由）。规则依据："If the requested state is equal to PowerDeviceD1, PowerDeviceD2, or PowerDeviceD3, DxgkDdiSetPowerState saves any context that will later be required to bring the device back to PowerDeviceD0 and then places the device in the requested state." `[参考: ext-src/ms-ddi-pofx-setpowerstate/nc-dispmprt-dxgkddi_set_power_state.md:78]`；`TransitionTo_F0_OnDx`："the Windows power management framework will place a registered power component into the F0 power state during device power state (Dx) transitions" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_power_component_flags.md:67]`。模式 1 时系统按这一标志先下发 F0，驱动的同步唤醒是第二层；模式 2 时组件 0 对系统只报 F0，系统不知道它在 F1，只有驱动这一层。
- 入口行：`RkgGpuRtpmSuspend` 的参数 `Entry` 是调用入口的名字（`power D3`、`stop device`、`shutdown`、`remove device (no StopDevice before)`、`escape POWER_CYCLE`）。模式不为 0 时每次都在 `CtlLock` 下写一行 `I`：组件在 F1 时写进入时的 `HwState`、`RtpmOff`、引擎状态，唤醒之后的 F 状态、`HwState`、引擎状态、状态码与耗时；组件在 F0 时写"不需要唤醒"与进入时的三项。开发板实测：重启 GPU 设备时，系统在停止设备之前约 150 ms 先有一次桌面提交把 GPU 唤醒（来源 `submit`），停止设备进入时组件已在 F0；电源循环测试的提交线程每 50 ms 提交一次，进入时组件同样在 F0。入口行写明这一次走的是哪一支，板上判据据此区分"同步唤醒已执行"与"进入时已在 F0"。
- 停止一侧的次序：置"停止中"、取消空闲计时器并排空 DPC、等"已排队"归零、取 `CtlLock` 同步回到 F0、置"在 F0"事件；停止设备再调 `RkgGpuRtpmStopComplete` 补调留着的完成回调。停止一侧不等取引用的线程：模式 2 在等"在 F0"事件的线程在置事件时醒来，或在 622 ms 上限到时按拒绝返回；模式 1 的取引用线程阻塞在 `DxgkCbSetPowerComponentActive` 里，由系统让它返回，停止一侧不等它。
- 空闲计时器与停止的竞争照视频组件：DPC 在 `GpuRtpmK.Lock` 下核"停止中"、置"要关闭"并排工作项，与停止一侧的"置停止中"在同一把锁的同一临界区里。停止一侧置起之后 DPC 不再排队；`KeFlushQueuedDpcs` 排空已排队的 DPC；别的处理器上已越过核对的那一次已经置了"已排队"，由随后的等待收住。
- 次序由两把锁保证。"停止中"在 `GpuRtpmK.Lock` 下置位，`RkgGpuRtpmSysRequest` 与模式 2 的 `HwRef` 在同一把锁下核对它，置位之后不再排工作项：此后到达的系统请求在 DDI 返回之前同步完成，模式 2 的引用不再置"要打开"。同步上电在 `CtlLock` 下判定与执行，切换工作项也持 `CtlLock` 做下电与上电，两者不会交叠；锁内读到的 `Cur`、`HwState` 与 `RtpmOff` 是工作项做完之后的值。不在锁外判的原因：一次 F1 切换可能长于 1 s（组挂起等固件确认的上限 `RKG_CSG_SUSPEND_TIMEOUT_US` 为 4100 ms），等满上限时工作项可能仍持 `CtlLock` 在断电，锁外读到的 F0 不可信。

## KMD-PWR-RTPM-REF 活跃引用

`RkgGpuRtpmHwRef(Dev, Why)` 与 `RkgGpuRtpmHwUnref(Dev, Why)`（`driver/gpu_rtpm.c`），只在 PASSIVE 调用。返回 `STATUS_SUCCESS` 时调用方可以访问硬件，此后配一次 `Unref`；返回失败时不访问硬件、不配 `Unref`，并按拒绝写原因。

| 模式 | `HwRef` | `HwUnref` |
|---|---|---|
| 0 | 什么都不做，返回成功 | 什么都不做 |
| 1 | 引用数加一；电源管理状态为"已启动"时调 `DxgkCbSetPowerComponentActive(DeviceHandle, 0)` 并计 `WddmActive`（Active 返回时组件已在 F0） | 引用数减一；只给调过 Active 的次数配 `DxgkCbSetPowerComponentIdle`，"已停止"之后不调 |
| 2 | 在 `GpuRtpmK.Lock` 下引用数加一并读"在 F0"事件；不在 F0 时置 `WantOn`、排工作项，在锁外等事件，上限 622 ms；超时写一行 `E`、退回计数、回 `STATUS_DEVICE_BUSY` | 在锁下引用数减一 |

- 引用数不为 0 时判定拒绝 F1（`REFUSE_REF`）。引用数加一与"读事件"在同一段临界区里，判定 `DOWN` 与"清事件"也在同一段临界区里：判定之前已计上的引用让判定拒绝 F1，判定之后计上的引用看到事件已清、置"要打开"并等。
- 取放次序（硬约束）：活跃引用在取任何驱动锁（`CtlLock`、`HwGate`、`Eng->Rundown`、`Disp->Lock`、自旋锁）之前取，在放掉它们之后放。上电的工作项要取 `CtlLock` 与 `HwGate` 独占、`RkgEngineSuspend` 要收 `Eng->Rundown`，持着它们等 F0 会互相等待。
- F 状态 DDI、电源 IRP、DPC、ISR 与切换工作项里不取活跃引用：说明页规定 F 状态 DDI 返回之前不调 Active；Active 一直阻塞，直至系统下发 F0，F0 又要切换工作项执行，在工作项里取会自己等自己。`HwRef` 与 `HwUnref` 在 IRQL 不是 PASSIVE 或调用线程是切换工作项时写一行 `E`（只写第一次），`HwRef` 返回 `STATUS_INVALID_DEVICE_STATE`、不动作。
- 模式 1 在"已启动"之前取的引用不调 Active，也不计 `WddmActive`；之后配的 `Unref` 不调 Idle。

## KMD-PWR-RTPM-IDLE 驱动自管的空闲下电

只在模式 2 做。模式 0 与 1 下本节的函数一笔都不写（模式 1 由系统判空闲）。

### 空闲判定

纯函数 `RkgGpuRtpmIdleArm(Mode, Cur, Busy, Refs, Stopping)`（`driver/gpu_rtpm_calc.h`）：模式 2、组件在 F0、不忙、活跃引用为 0、不在停止中时回 1，其余回 0。"忙"与切换判定同一份（`gpuRtpmBusy`）：节点 0 退役表的项数、组队列的待发表与未释放作业、等系统复位（`HwResetWait`）。

### 计时器

- 一个通知型 `KTIMER` 与一个 `KDPC`（`GpuRtpmK.IdleTimer`、`IdleDpc`），模式 2 时在第一次启动设备时初始化，之后复用。到期时间是相对 200 ms（`RKG_GPU_RTPM_IDLE_DUE` = −2000000，单位 100 ns），取值与理由见下一节"空闲时长"。
- 空闲边沿 `RkgGpuRtpmIdleEdge`（不高于 `DISPATCH`，调用者不持 `RetireLock` 与 `DevListLock`）：`IdleArmed` 为 0 且 `RkgGpuRtpmIdleArm` 为 1 时以互锁操作置 `IdleArmed`，再 `KeSetTimer`。已布置时不再布置，到期时间不推后。
- 空闲边沿的调用点：
  - 调度线程每一轮退役推进（`RkgRetireAdvance`）之后（`driver/submit.c` 的 `RkgSchedThreadMain`，PASSIVE、不持锁）。两条提交路径的退役都在这个线程里推进：内核态提交的 fence 经退役表上报，硬件队列的作业在这个线程里完成并释放。调度线程空闲时至多每 10 s（`RKG_SCHED_IDLE_WAKE_MS`）醒一次，因此一次到期被拒之后至多 10 s 有下一次边沿。引擎挂起与判死时调度线程走各自的分支，不到这里。
  - 模式 2 的活跃引用放掉时（`RkgGpuRtpmHwUnref`，调用方已放掉全部驱动锁）。
  - 启动设备（`RkgGpuRtpmInit` 末尾）与回到 D0（`RkgGpuRtpmResume` 末尾）各一次：一直不用的 GPU 也会断电。
- 取消 `RkgGpuRtpmIdleCancel`（不高于 `DISPATCH`）：`KeCancelTimer`，清 `IdleArmed` 与 `WantDown`。调用点：内核态提交受理之后（`RkgWddmSubmit` 放掉 `HwGate` 与 `SchedLock` 之后）、组队列的硬件队列提交成功之后（`RkgDxgkSubmitCommandToHwQueue`；无组队列的提交不取消）、模式 2 取活跃引用时。取消与到期竞争时由工作项的判定收住：那一刻作业已入队，按 `REFUSE_BUSY` 拒绝、不重新布置。
- 到期 DPC `gpuRtpmIdleDpc`：在 `GpuRtpmK.Lock` 下清 `IdleArmed`；不在停止中、有工作项、模式 2 时置 `WantDown` 并排工作项（已排着时置 `Requeue`）。不取 `CtlLock`、不访问硬件。
- 工作项按 `RkgGpuRtpmPlan`（目标 F1，来源 `idle`）处理。拒绝时不重新布置：拒绝说明刚有作业、引用或复位，之后自然有下一次空闲边沿。

### 空闲时长

全部提交退役、没有活跃引用之后空闲 200 ms（`RKG_GPU_RTPM_IDLE_MS`）才断电。

- 出处：瑞芯微 RK3588 的 Mali 驱动（kbase 的 `platform/rk`）在 kbase 判出 GPU 空闲、调平台的断电回调之后，再延时 `delay_ms` 才真正断电，缺省 200 ms，设备树属性 `power-off-delay-ms` 可改 `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/platform/rk/mali_kbase_config_rk.c:141-144、303-310]`。同一驱动的通用平台（`platform/devicetree`）自动挂起延时为 100 ms `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/platform/devicetree/mali_kbase_config_platform.h:47]`；panthor 为 50 ms `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_device.c:296]`。取 SoC 厂商为同一块 GPU 定的值。
- 与 F1 的 `ResidencyRequirement`（141 ms，"值回票价的最短停留"）的关系：空闲时长不小于它。按"已空闲多久、预计还会空闲多久"的通常做法，已空闲 200 ms 的 GPU 预计还会空闲不少于停留要求，断电才省电。50 ms 比本板一次下电加上电（温断电与温重启各 342 次那组实测最长约 141 ms）还短，空闲稍长于 50 ms 的间歇负载每次都要付出整段上下电。
- 与系统的关系：模式 2 下组件 0 对系统只报 F0，系统不判这个组件的空闲，也不下发 F1，空闲迟滞全部由本计时器决定；模式 1 下 F 状态由系统决定，本计时器不布置，系统据 `TransitionLatency` 与 `ResidencyRequirement` 选 F 状态 `[参考: ext-src/ms-ddi-pofx-setpowerstate/component-level-power-management.md:24-27]`。本板没有电源引擎插件，开发板实测模式 1 下系统没有下发 F1，因此不能把迟滞交给系统。
- 桌面持续合成（帧间隔远小于 200 ms）时 GPU 不断电。开发板实测硬件调度打开、桌面空闲时约每秒有一次桌面提交：两次提交之间的空闲（约 0.9 s）长于空闲时长与停留要求之和，按定义断电仍然省电，结果是每秒一次下电与上电；每次上电使那一帧晚约 35 ms 显示。要连这类低频更新也不断电，空闲时长须大于 1 s，没有查到这样取值的参考实现，不采用。

### F1 期间到达的提交

- 内核态提交（`RkgWddmSubmit`）与组队列的硬件队列提交（`RkgDxgkSubmitCommandToHwQueue`；无组队列的提交不唤醒，见入口归类表）在作业入队之后以互锁操作读 `Eng->RtpmOff`，为 1 时调 `RkgGpuRtpmSubmitInF1`：计 `ArrivedInF1`，第一次写一行（模式 1 为 `W`：系统没有先把组件带回 F0；模式 2 为 `I`），再调 `RkgGpuRtpmWantOn` 置"要打开"、排工作项（不高于 `DISPATCH`、不等待）。
- 作业照旧入队、不推入：内核态提交按 `RkgPsSubmitRoute` 的"已挂起"一档只入队；硬件队列的作业留在待发表，调度线程在引擎 `SUSPENDED` 时不拉待发表、不绑槽、不推入。上电后引擎回到 `READY`，调度线程按 `RESUME` 绑回组再推。
- 判定与置 `RtpmOff` 之间受理的提交看到 `RtpmOff` 为 0，不置"要打开"。工作项做完下电之后复核一次"忙"（`gpuRtpmRun` 的最后一步）：提交一侧先入队、后读 `RtpmOff`，下电一侧先置 `RtpmOff`、后读"忙"，两边都是互锁操作，至少一边看到对方。看到忙就置"要打开"与 `Requeue`、计 `Recheck`，本工作项收尾时再排一次，立即上电。

## KMD-PWR-RTPM-GATE 断电期间的入口、整卡复位与硬件调度

### 归类规则

组件在 F1 期间（`HwState` 为 `OFF_KEPT`、`Eng->RtpmOff` 为 1、引擎 `SUSPENDED`，不在 D3）可能到达、并可能读写 GPU 寄存器或给 MCU 发请求的入口，归为三类之一：

| 类 | 判据 | 处置 |
|---|---|---|
| 甲 | 只读缓存或只改内存 | 仍然放行，不唤醒 |
| 乙 | 要硬件，调用方在 PASSIVE 且允许等待 | 在调用链最外层、取任何驱动锁之前取活跃引用（唤醒并等 F0），返回之前放 |
| 丙 | 要硬件，调用方高于 PASSIVE 或不许等待（DPC、ISR、Level 0 的 Escape、不高于 `DISPATCH` 的 DDI） | 现有 `HwRundown`、`HwOn`、`HwGate` 加引擎状态的保护已使它断电时不访问寄存器的，记"已保护"；需要硬件的另置一次"要打开"，按原返回值拒绝并写原因（对象、`HwState`、模式与 F 状态），同一入口只写第一次 |

`DxgkDdiEscape` 在 PASSIVE 调用。Level 0 的 Escape 一般按丙类处理；用户态驱动建设备必经、又要读寄存器的 `0xC00` `DEV_QUERY TIMESTAMP_INFO` 是例外，归乙类（拒绝会使用户态驱动无法创建设备）。

诊断读数类入口（只为观察而读寄存器）按甲或丙处理，不唤醒：唤醒会让判据看不到 F1。它们在断电时的回答沿用现有的"不可读"写法。

### 入口放行判定与 rundown

- 纯函数 `RkgGpuRtpmEntryGate(EngState, RundownCompleted, RtpmOff)`（`driver/gpu_rtpm_calc.h`）：`RtpmOff` 为 1 且引擎 `SUSPENDED` 时，rundown 可取回 `RKG_PS_GATE_OK_RTPM_OFF`（放行），已收掉回 `RKG_PS_GATE_REF_RUNDOWN`（下电或上电正在进行）；其余输入直接调 `RkgPsEntryGate`，结果逐值相同。结果码 `RKG_PS_GATE_OK_RTPM_OFF`（3）在 `driver/pwrsave.h`，`RkgPsEntryGate` 自己不返回它。
- 两个入口改调它：`RkgEngineQueryInfo`（`driver/engine.c`，`DEV_QUERY` 的 Escape 与 QAI 两条路共用）与 `RkgEscEngineEnter`（`driver/escape.c`，`DEV_QUERY`、`TILER_HEAP_CREATE`、`TILER_HEAP_DESTROY`）。`OK_RTPM_OFF` 按放行处理。
- 引擎 `Eng->Rundown` 的收放次序：

| 时刻 | 引擎状态 | rundown | 入口 |
|---|---|---|---|
| 下电第 1 步开始（`RkgEngineSuspend`） | 置 `SUSPENDED` | 排空并收掉 | 拒绝（`REF_RUNDOWN`） |
| 下电第 2～4 步（停 MCU、关 AS0、L2 下电、断电） | `SUSPENDED` | 收掉 | 拒绝；Escape 的 `DEV_QUERY` 先等这次切换结束再判一次（见"已知行为"） |
| 下电完成（组件到 F1；`RkgEngineRtpmRundownOpen`，持 `CtlLock`） | `SUSPENDED` | 重开 | 放行（`OK_RTPM_OFF`） |
| 上电（`GpuWarmResumeLocked` → `RkgEngineResume`，持 `CtlLock` 与 `HwGate` 独占） | 置 `READY` 之前不变 | 已开，不重开；下电失败之后的温重启仍然重开 | 放行 |
| 上电完成 | `READY` | 开 | 放行（`OK`） |

- 重开放在整个下电做完之后：第 2～4 步不持 `HwGate`，期间放行的入口只有引擎状态一道保护。下电完成时 `HwOn` 已为 0，放行的甲类入口里会访问硬件的那一支都由 `HwOn` 或引擎状态挡住（见下表）。
- `RkgEngineRundownRefused` 的那一行（`engine: <入口> entry refused: state is ... but the rundown is completed`）在下电或上电进行期间也可能写出，它全局只写第一次。

### 乙类入口取引用之后的复核

模式 1 的 `DxgkCbSetPowerComponentActive` 返回、模式 2 的等"在 F0"返回，都只说明组件已在 F0；驱动的切换工作项可能在这之后、调用方访问硬件之前仍在一次切换的中间（例如模式 2 等满上限的边界、模式 1 系统下发 F0 与工作项做完之间）。乙类入口经 `RkgGpuRtpmHwEnter` 与 `RkgGpuRtpmHwLeave`（`driver/gpu_rtpm.c`）取放：

1. 取活跃引用。失败时写一行 `W`（原因 `REF`），返回失败（`STATUS_DEVICE_BUSY` 或 `STATUS_INVALID_DEVICE_STATE`）。
2. 按 2 s 上限取 `CtlLock`，在锁下核 `Eng->RtpmOff` 为 0 且 `HwState` 不是 `OFF_KEPT`，放锁。切换工作项持 `CtlLock` 做完整个下电或上电，取到锁时没有切换在进行；引用在手，此后的判定拒绝 F1，硬件在调用方用完之前一直在。
3. 取不到锁或复核不成立：放掉引用，写一行 `W`（原因 `RECHECK`），返回 `STATUS_DEVICE_BUSY`，调用方不访问硬件。

两种原因的去重位按入口分开（`RKG_GPU_RTPM_ENTRY_REF(B)`、`RKG_GPU_RTPM_ENTRY_RECHECK(B)`，`B` 为 `RKG_GPU_RTPM_B_QAI_TIMESTAMP`、`RKG_GPU_RTPM_B_ESC_TIMESTAMP`、`RKG_GPU_RTPM_B_ENGINE_CTL`）：每个乙类入口的每种原因各写第一次，一个入口先被拒不会让另一个入口的第一次拒绝只计数。调用方另写自己的拒绝行（Escape 经分发层的拒绝格，QAI 一支写 `qai: UMDRIVERPRIVATE DEV_QUERY ... refused`）。

访问寄存器的那一步另有入口自己的保护（例如 `RkgQueryTimestamp` 在 `HwGate` 共享下再核 `READY` 与 `HwOn`），复核不替代它。模式 0 时 `HwEnter` 与 `HwLeave` 什么都不做。

### 入口归类表

查证范围：`driver/` 下调用 `GpuRd`、`GpuWr`、`GpuRd64`、`GpuWr64` 与门铃写入的函数所在的文件，以及它们在 `ddi.c`、`qai.c`、`escape.c`、`submit.c`、`group.c`、`hwq.c`、`paging.c` 里的调用者；计时器与线程；硬件调度的四个 DDI。

| 入口 | 文件 | 调用方与 IRQL | 访问什么 | 现有保护 | 类 | 本模块的处置 |
|---|---|---|---|---|---|---|
| `DEV_QUERY` 的 `GPU_INFO`、`CSIF_INFO`、`GROUP_PRIORITIES_INFO`（Escape 与 QAI） | `engine.c` 的 `RkgEngineQueryInfo` | Escape（Level 0）与 QueryAdapterInfo，PASSIVE | 只读缓存（`Eng->GpuInfo`、`Eng->Csif`） | `Eng->Rundown` 与引擎状态 | 甲 | 放行判定改为 `RkgGpuRtpmEntryGate`，断电完成后放行 |
| `DEV_QUERY` 的 `TIMESTAMP_INFO`（Escape） | `escape.c` 的 `RkgEscRender` → `RkgEscEngineEnter` → `engine.c` 的 `RkgIo_PANTHOR_DEV_QUERY` → `RkgEngineQueryInfo` → `RkgQueryTimestamp` | Escape `0xC00`（Level 0），PASSIVE；分发层到 `RkgEscRender` 的这一支不持驱动锁、rundown 与自旋锁（`RkgDeviceLookup` 的 `DevListLock` 在返回前已放） | 读 `GPU_TIMESTAMP`、`GPU_TIMESTAMP_OFFSET` | `HwGate` 共享下核 `READY` 与 `HwOn` | 乙 | 用户态驱动的设备属性全部经这个 Escape 取，建设备时执行四条 `DEV_QUERY`（含 `TIMESTAMP_INFO`），任一条失败即判适配器不可用、建设备失败（[设备与内存的设计](../../../umd-common/kmod-win/device-memory/design.md)），因此唤醒而不拒绝。`RkgEscEngineEnter` 之前按查询类型调 `RkgGpuRtpmHwEnter`（唤醒、等 F0、复核），返回之前 `HwLeave`；取不到时按 `HwEnter` 的返回值拒绝，写分发层的拒绝行（自己的原因格，不与引擎状态的拒绝共用）与 `HwEnter` 的一行 `W`。`pointer` 为 0（只查询尺寸）时不读时间戳、不唤醒，与缓存查询一样处理（panthor 的 `panthor_ioctl_dev_query` 在 `pointer` 为 0 时同样只回尺寸，`ref/linux/panthor/panthor_drv.c`） |
| `DEV_QUERY` 的 `TIMESTAMP_INFO`（QAI） | `qai.c` 的 `RkgQaiUmdPrivate` → `RkgEngineQueryInfo` → `RkgQueryTimestamp` | QueryAdapterInfo，PASSIVE，本驱动不持锁。查到的规则：`DxgkDdiQueryAdapterInfo` 在 PASSIVE 调用 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_queryadapterinfo.md:22]`，属同步级别 0（可重入）`[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-zero-level.md:13、44]`，可与 `DxgkDdiSetPowerState` 同时调用，"This allows the system to avoid waking up a device from a low power state when DxgkDdiQueryAdapterInfo is called" `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:40]`；`DxgkCbSetPowerComponentActive` 在 PASSIVE 调用，调用期间驱动可能在另一线程收到 `DxgkDdiSetPowerComponentFState` `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkcb_setpowercomponentactive.md:25、65]`，F 状态 DDI 返回之前不得调它 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddisetpowercomponentfstate.md:72]`。未查到：系统调用 QueryAdapterInfo 时自己持什么锁，以及在 QueryAdapterInfo 里调 `DxgkCbSetPowerComponentActive`（模式 1 在这里调）是否允许。搜索过的词：`QueryAdapterInfo`、`SetPowerComponentActive`、`synchroniz`、`lock`、`thread`、`IRQL`；搜索过的目录：`ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/`、`ext-src/windows-driver-docs/windows-driver-docs-pr/display/` | 同上 | 同上 | 乙 | 用户态驱动不经过这一支（见上一行），它只供系统与诊断工具。调用之前 `RkgGpuRtpmHwEnter`，返回之前 `HwLeave`；取不到时按 `HwEnter` 的返回值拒绝，写一行 `W`（`qai: UMDRIVERPRIVATE DEV_QUERY ... refused`，只写第一次） |
| `TILER_HEAP_CREATE`、`TILER_HEAP_DESTROY` | `escape.c` → `engine.c` 的堆处理 | Escape（Level 0），PASSIVE | 只改内存；清缓存只在 VM 绑着 AS 时做（断电时用户 AS 已全部解绑） | `Eng->Rundown`、AS 绑定 | 甲 | 放行判定改为 `RkgGpuRtpmEntryGate` |
| `VM_GET_STATE`、`GROUP_GET_STATE`、`VERSION`、`DEVICE_INFO` | `escape.c`、`engine.c` | Escape 与 QAI，PASSIVE | 只读簿记与缓存 | 不经引擎入口 | 甲 | 无 |
| `ENGINE_CTL`（START、STOP、RESET、FAULT_INJECT、DEFER_FATAL） | `escape.c` 的 `RkgEscRender` → `engine.c` 的 `RkgIo_ENGINE_CTL` | Escape（管理级、Level 2，允许等），PASSIVE，分发层不持锁 | 引擎启停、复位与故障注入，都要硬件 | RESET 及以上要 `READY`；START、STOP 只取 `CtlLock` | 乙 | 调用之前 `RkgGpuRtpmHwEnter`，返回之前 `HwLeave`；取不到写拒绝行并返回失败。不接入时 F1 期间的 STOP 会把引擎置 `OFF`，而 `HwState` 仍是 `OFF_KEPT` |
| `NODEPERFDATA`、`ADAPTERPERFDATA`、`ADAPTERPERFDATA_CAPS` | `qai.c` | QueryAdapterInfo，PASSIVE | 只读缓存（频率、负载、温度取样的结果） | 无 | 甲 | 无；断电期间回最后一次取样的值 |
| `CalibrateGpuClock` | `ddi_misc.c` → `engine.c` 的 `RkgEngineReadTimestamp` | DDI，不高于 `DISPATCH` | 读 `GPU_TIMESTAMP` | `HwRundown` 与 `HwOn`，不可读时回 `STATUS_DEVICE_NOT_READY` | 丙（已保护） | `RtpmOff` 为 1 时置一次"要打开"，按同一返回值拒绝并写一行 `W`（入口 `CALIBRATE`） |
| `QueryEngineStatus` | `ddi_tdr.c` | DDI | 只读软件计数 | 无 | 甲 | 无 |
| 建上下文：`CreateContext` 的普通上下文（`RkgCreateUserContext`）与 `CreateHwContext` | `ddi_ctx.c`、`hwq.c` → `group.c` 的 `RkgGroupCreateWddmEx` | DDI，PASSIVE `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_createcontext.md:25]` | 核缓存的 `Eng->GpuInfo` 与 CSIF；建组的簿记、挂起缓冲、同步对象、环与接口页（内核 BO 映射只写页表内存，AS 命令由 `RkgVmHwDecide` 在引擎 `SUSPENDED` 或 `HwOn` 为 0 时判 `HALTED` 挡住）；新组处于 `CREATED`、不绑槽 | 引擎状态（起点只放行 `READY` 与 `RESETTING`） | 甲 | 放行判定改为纯函数 `RkgGpuRtpmCtxCreateOk`：引擎 `READY`、`RESETTING`，或 `RtpmOff` 为 1 且 `SUSPENDED` 时放行，不唤醒；D3 的挂起（`RtpmOff` 为 0）照旧回 `STATUS_DEVICE_NOT_READY`。不接入时用户态驱动建设备（`DEV_QUERY TIMESTAMP_INFO` 唤醒）之后空闲 50 ms 即断电，随后的建上下文被拒，应用收到设备移除（开发板实测：`d3d12probe -compute` 16 项中 14 项 `0x887a0005`，`kmtsmoke` 的 `create_context_virtual` 回 `0xC00000A3`）。作业随后提交时唤醒，新组在上电之后由调度线程绑槽 |
| `PreemptCommand` | `ddi_submit.c` → `submit.c` | DDI，不高于 `DISPATCH` | 只记请求、叫醒调度线程；切表与挂起在调度线程的 `READY` 一支做 | 引擎状态 | 甲 | 无；上电后由调度线程应答 |
| 硬件队列的增删 | `group.c` 的 `RkgGroupAddHwQueue`、`RkgGroupRemoveHwQueue` | DDI，PASSIVE | 组在槽时写 CSG 接口 | 只在 `Slot` 不小于 0 且 `RkgSchedHwOk`（`HwOn`、不是 `BROKEN`、接口就绪）时写；F1 期间组都不在槽 | 甲 | 无 |
| 内核态分页与 VM 映射 | `paging.c`、`vm.c` | 调度线程与 DDI，PASSIVE | 改页表内存；AS 命令只对绑着的 AS 发 | `RkgVmHwDecide`：`HwOn` 为 0 或引擎 `SUSPENDED`、`OFF` 时判 `HALTED`，不发 AS 命令 | 甲 | 无 |
| 无组队列的提交（硬件调度下系统上下文的分页命令表、GDI 上下文的 blt 记录） | `hwq.c` 的 `RkgDxgkSubmitCommandToHwQueue` 入队；`hwq_exec.c` 的 `RkgHwqRunSystemSubmits` 执行 | 入队在 DDI（不高于 `DISPATCH`）；执行在调度线程，PASSIVE | CPU 执行：分页记录改页表内存，其中刷新与启用 AS 的命令经 `RkgVmHwDecide`（引擎 `SUSPENDED` 或 `HwOn` 为 0 时判 `HALTED`，只改簿记；断电期间用户 AS 都已解绑，`FLUSH_TLB` 走"没有绑 AS"一支）；光圈段的 MAP/UNMAP 写 VOP2 的页表；blt 记录由 CPU 拷贝。都不经 Mali。内核态提交路径的同一批分页记录在断电期间本来就在 DDI 里当场执行、不唤醒（开发板实测：F1 期间连续写出 `pg flush_tlb ... not bound to an AS, nothing to do` 与 `paging fence ... executed`，唤醒来自其后的渲染提交） | `RkgVmHwDecide`；`RkgHwqSysRunPlan` | 甲 | 不唤醒、不取消空闲计时器、不计入"忙"；`RkgHwqSysRunPlan` 加输入 `RtpmOff`，`RtpmOff` 为 1 且引擎 `SUSPENDED` 时执行（原因 `RTPM_OFF`），调度线程的"引擎已挂起"一支在 `RtpmOff` 为 1 时执行它们。D3 的挂起照旧不执行。开发板实测：硬件调度打开时只含两条分页记录的系统提交唤醒过 GPU（`system submit #7135` 之后 `F1 -> F0 ... (submit)`，60 ms 后又断电） |
| 内核态提交 `SubmitCommandVirtual` | `submit.c` 的 `RkgWddmSubmit` | DDI，PASSIVE | 引擎 `SUSPENDED` 时只入队 | `HwGate` 共享、`RkgPsSubmitRoute` | 丙（不访问硬件，需要唤醒） | 取消空闲计时器；`RtpmOff` 为 1 时 `RkgGpuRtpmSubmitInF1` |
| 硬件队列提交 `SubmitCommandToHwQueue` | `hwq.c` | DDI，不高于 `DISPATCH` | 只进待发表 | 调度线程在 `SUSPENDED` 时不拉待发表 | 丙（不访问硬件，需要唤醒） | 同上 |
| 中断服务例程 | `hw.c` 的 `RkgDxgkInterruptRoutine` | ISR | 读写中断寄存器 | `HwOn` 为 0 时不读寄存器 | 丙（已保护） | 无 |
| 中断 DPC | `hw.c` 的 `GpuIrqDpcLine` 与转发的引擎处理 | DPC | 读写寄存器 | `HwRundown` | 丙（已保护） | 无 |
| 调度线程 | `submit.c` 的 `RkgSchedThreadMain` | 系统线程，PASSIVE | 绑槽、推入、页错误、抢占 | 引擎 `SUSPENDED` 一支不访问寄存器，只收释放链 | 丙（已保护） | 退役推进之后接空闲边沿 |
| 看门狗 | `reset.c` 的 `RkgWatchdogRun`、`RkgWatchdogDpc` | 调度线程；DPC 只叫醒线程 | 发 ping 请求 | 挂起时停看门狗；`RkgWatchdogRun` 要 `READY`、`HwGate` 共享与 `HwOn` | 丙（已保护） | 无 |
| 绑槽等待的计时器 | `submit.c` 的 `RkgBindWatchDpc` | DPC | 只叫醒调度线程 | — | 甲 | 无 |
| 选档线程与温控取样 | `GpuDvfsThreadMain` | 系统线程 | 换档写频率、读温度 | 下电之前 `GpuDvfsPause`，上电之后才继续 | 丙（已保护） | 无（执行体已接） |
| `GPU_CLOCK`（运行时改频率） | `escape.c` → `GpuClockSetRuntime` | Escape，PASSIVE | 写时钟 | `CtlLock` 下按 `HwState` 拒绝 | 丙（已保护） | 无 |
| 诊断读数：`GET_STATE`、`READ_REG`、`AS_DUMP`、`MCU_READ`、`HWC_SAMPLE`、`IRQ_TEST`、`PING`、`ACPI_EVAL`、`READ_PHYS` | `escape.c`、`hw.c` | Escape，PASSIVE | 读寄存器或给 MCU 发请求 | `GET_STATE` 只读 PMU 状态；`READ_REG`、`AS_DUMP` 经 `HwRundown`（不可读时回 `STATUS_DEVICE_NOT_READY`）；`MCU_READ` 与 `IRQ_TEST` 按 `HwState` 判；`HWC_SAMPLE` 要 `HwOn` 且 `FW_RUNNING`；`PING`、`ACPI_EVAL` 经各自的门 | 丙（已保护），诊断读数 | 不唤醒；断电时按现有的"不可读"或拒绝回答 |
| 诊断写入：`WRITE_REG`、`WRITE_PHYS` | `escape.c` | Escape，PASSIVE | 写寄存器或物理内存 | 引擎不是 `OFF` 时拒绝（F1 期间引擎是 `SUSPENDED`） | 丙（已保护） | 无 |
| 硬件调度的四个 DDI | `hwq.c`、`group.c` | DDI，PASSIVE | 见"硬件调度的四个 DDI" | 引擎状态与 `HwGate` | 丙（已保护） | 无 |

统计：26 行，甲 11 行、乙 3 行、丙 12 行（丙类里记"已保护"的 10 行）。本模块改动的 11 行：甲类的三处放行判定（`DEV_QUERY` 的缓存查询、`TILER_HEAP`、建上下文）与无组队列的提交；三个乙类入口取引用（两条路的 `TIMESTAMP_INFO`、`ENGINE_CTL`）；丙类的 `CalibrateGpuClock`（唤醒与拒绝行）、两条提交路径（唤醒）、调度线程（空闲边沿）。其余 15 行不改。建上下文一行是开发板上发现的遗漏：起点归类时只查了读写寄存器的入口，没有查"按引擎不是 `READY` 拒绝"的入口。查漏的范围：`driver/` 下按 `Eng->State` 不是 `READY` 拒绝调用方的判断（`ddi.c`、`hwq.c`、`engine.c`、`group.c`、`reset.c`、`submit.c`），其余各处都是访问硬件之前的保护，已在表内。

用户态驱动反复查询时间戳（每次都重新读取，见 [设备与内存的设计](../../../umd-common/kmod-win/device-memory/design.md)）：每一次查询取一次活跃引用，查询期间 GPU 不会进入 F1，查完之后重新计空闲时长。panthor 的 `panthor_query_timestamp_info` 同样先唤醒设备。

已知行为：

- 空闲判定因"忙"以外的原因拒绝（整卡复位进行中、引擎不是 `READY`、活跃引用不为 0）之后，不由判定一侧重新布置计时器，由调度线程下一轮的空闲边沿再布置（引用不为 0 的情形另在引用放掉时布置）；重试的周期因此受调度线程醒来的频率限制，调度线程空闲时至多每 10 s 醒一次。
- 下电第 2～4 步进行期间引擎的 rundown 是收掉的（见"入口放行判定与 rundown"）。Escape 的 `DEV_QUERY`（用户态驱动建设备时的 `GPU_INFO` 等查询）在这一段到达时不立即拒绝：`RkgEscEngineEnter` 按纯函数 `RkgGpuRtpmEntryWaitSwitch`（`RtpmOff` 为 1、引擎 `SUSPENDED`、rundown 已收掉时回 1）判出切换进行中，不持任何驱动锁地按 2 s 上限取一次 `CtlLock` 再立即放掉（切换工作项持 `CtlLock` 做完整个下电或上电，取到即说明这次切换已结束；一次正常切换约 20～31 ms），然后重判一次放行。不唤醒 GPU。重判仍不放行时返回 `STATUS_INVALID_DEVICE_STATE`，在分发层的拒绝格写一行 `W`（已等时长、`CtlLock` 是否取到、引擎状态、`RtpmOff`、rundown 的状态），同一原因只写第一次。QAI 一条路（`RkgEngineQueryInfo`）不等，这一段内照旧拒绝。

### 与整卡复位的互斥

- `RkgDxgkResetFromTimeout`（`driver/ddi_tdr.c`）在以互锁操作置 `Tdr.Active` 之后、停看门狗与取 `HwGate` 独占之前调 `RkgRtpmHubTdrQuiesce`（`driver/rtpm_hub.c`），截止时刻是本次整卡复位的 `Tdr.T0` + `RKG_TDR_RTPM_QUIESCE_MS`；hub 经登记表先调 `RkgGpuRtpmTdrWait`、再调视频的 `RkgVidRtpmTdrWait`，两段按同一个截止时刻等。组件 0 一段在模式为 0 或不在切换中时直接返回，否则等 `GPU_DEVICE.RtpmHub.Quiet[RKG_RTPM_DOM_GPU]`（通知事件，有信号 = 没有切换在进行；`GpuRtpm.Switching` 一律经 `RkgRtpmSwitchingSet` 写，置 1 先清事件、置 0 后置事件），按事件醒、不睡眠轮询，归零即返回；等到过写一行 `W`（耗时、切换的目标与来源），到截止时刻仍不归零写一行 `E` 并继续。切换工作项先写 `Switching`、后读 `Tdr.Active`，两边至少有一边看到对方：工作项看到复位时拒绝 F1（`REFUSE_TDR`）、推迟 F0（`DEFER_TDR`）。
- 等待放在取 `HwGate` 之前：温断电的第 2～4 步与温重启不持 `HwGate`，不等的话复位会与它们同时访问硬件；第 1 步持 `HwGate` 独占，复位反正要等它。复位一侧在等待期间不持任何驱动锁，切换工作项也不等复位，两边不会互相等待。
- 等待上限 `RKG_GPU_RTPM_TDR_WAIT_MS` 为 3000 ms，它就是整卡复位里两段"等切换结束"共用的预算 `RKG_TDR_RTPM_QUIESCE_MS`：视频一段紧接着组件 0 一段，也在取 `HwGate` 独占之前（视频的切换链不取 `HwGate`），按同一个截止时刻判超时，两段合计不超过 3000 ms；组件 0 一段等满之后视频一段一进去就到了截止时刻，只写 `E`、不再等。上限按截止时刻判、按事件醒，不按轮数、也不按睡眠取整：`GpuSleepMs(1)` 按时钟中断取整（缺省 15.625 ms），按 3000 轮计时最坏约 46.9 s。`DxgkDdiResetFromTimeout` 要在 `TdrDdiDelay`（缺省 5 s）之内返回，超时蓝屏 `0x116`（[TDR 与引擎复位 › 调用约束](../../../external/dxgkrnl/tdr.md#调用约束)）；复位自身的步骤约 1.6 s（[整卡复位的设计](../../recovery/tdr/design.md)"时间预算"）。5 s 减 1.6 s，向下取整到 1 s，得 3000 ms。一次正常切换约 20～31 ms（开发板实测的温循环：断电 20229 µs，上电 31459 µs），只有失败回退的长尾会超过上限。
- 等满之后复位继续，与仍在进行的切换不会同时访问硬件：
  - 切换路径里访问 Mali 寄存器的步骤分两种。下电第 1 步（`RkgEngineSuspend`）与上电的最后一步（`RkgEngineResume`）持 `HwGate` 独占；复位随后取 `HwGate` 独占，与这两步串行。
  - 其余步骤（下电第 2～4 步、温重启在 `RkgEngineResume` 之前的上电、软复位与装固件、失败回退的补断电、拆除与冷 bringup）不持 `HwGate`，期间引擎不是 `READY`：下电第 1 步一开始就置 `SUSPENDED`，拆除（`RkgEngineForceStop`）置 `OFF`，冷 bringup 只在硬件全部起来之后由 `RkgEngineStartLocked` 置回 `READY`，`RkgEngineResume` 在 `HwGate` 独占下置回 `READY`。复位在 `HwGate` 独占下以 CAS 从 `READY` 换到 `RESETTING`，引擎不是 `READY` 时走不访问硬件的一支（`RtpmOff` 为 1 时为下一节的 `RkgGpuRtpmTdrInF1`，只改内存）。
  - 引擎回到 `READY` 之后，切换路径只剩不访问 Mali 寄存器的收尾：读 CRU 的时钟寄存器写日志（`GpuClockLogActual`）、让选档线程继续（`GpuDvfsResume`）。
- 以下逐项求和只作对照记录：一次切换最长是"温断电第 4 步失败 → 补断电 → 温重启在最后一次有界等待失败 → 拆除 → 冷 bringup"。路径上各步的超时常量逐项取满：

| 段 | 步骤与常量 | ms |
|---|---|---|
| 温断电 | 组挂起确认 `RKG_CSG_SUSPEND_TIMEOUT_US`（全部槽共用一个截止时刻） | 4100 |
| 温断电 | 挂起之后清 L2 与 LSC `GPU_TIMEOUT_FLUSH_MS` | 100 |
| 温断电 | 挂起超时升级为终止的一批 `RKG_CSG_ACK_TIMEOUT_MS` | 100 |
| 温断电 | 7 个用户 AS 解绑：每个 AS 命令前后各等一次 `RKG_MW_TIMEOUT_US`，加一次清缓存 | 2100 |
| 温断电 | MCU 停到 HALT（`GPU_TIMEOUT_MCU_HALT_US`）、到 DISABLED（`GPU_TIMEOUT_MCU_DISABLE_MS`） | 1100 |
| 温断电 | AS0 停用 | 300 |
| 温断电 | L2 下电，3 次 `GPU_TIMEOUT_L2_US` | 60 |
| 温断电 | 断电序列，3 次 `PMU_TIMEOUT_US`（失败） | 30 |
| 补断电 | 断电序列，3 次 `PMU_TIMEOUT_US` | 30 |
| 温重启 | 上电序列 30、软复位 `GPU_TIMEOUT_RESET_MS` 100、L2 上电 40、AS0 启用 200、清缓存 100、MCU 启动 `GPU_TIMEOUT_MCU_BOOT_MS` 1000、配置请求确认 `GPU_TIMEOUT_CFG_ACK_MS` 100（失败）、停 MCU 之前关 AS0 300、HALT 1000、DISABLED 100 | 2970 |
| 拆除 | AS0 停用 300、L2 下电 60、断电序列 30 | 390 |
| 冷 bringup | 上电、软复位与 L2 上电 170、AS0 启用 200、MCU 启动 1000、配置请求确认 100（失败）、关 AS0 与停 MCU 1400 | 2870 |
| 合计 | | 14150 |

- 同一次运行里互斥的分支也全加上（优先级重排 100、两处性能计数器开启各 100、两处固件启动之前 L2 上电各 40、两次上电序列失败回退各 30、拆除的补救软复位 100、装固件失败时关 AS0 300），共 840 ms，得 14990 ms。睡眠式轮询每次可能按时钟节拍 15.625 ms 多睡一拍（路径上约 61 次），组挂起确认的两批各另有 32 ms 的定时唤醒，共约 1017 ms。合计向上取整到 1 s，得 17000 ms，大于 `TdrDdiDelay` 留给等待的余量，因此不用作上限。没有上限的等待（`Eng->Rundown`、`HwRundown`、`HwGate`、`SchedLock`、调度线程退出、日志文件锁）不计入。
- 推迟的 F0（系统请求或"要打开"）留着；`RkgDxgkRestartFromTimeout` 在 `RkgVidTdrRestart` 之后调 `RkgGpuRtpmKick` 再排，此时 `Tdr.Active` 已清。

### F1 期间的整卡复位

- 引擎 `SUSPENDED`、`HwState` 为 `OFF_KEPT`、`HwOn` 为 0：`ResetFromTimeout` 的引擎状态 CAS 只从 `READY` 换到 `RESETTING`，这时不成立，现有"引擎不是 `READY`"一支不访问寄存器。扫描光圈的关窗与显示的其余步骤仍然执行（它们在引擎判断之前，不经 Mali）。
- `SavedState` 为 `SUSPENDED` 且 `RtpmOff` 为 1 时改调 `RkgGpuRtpmTdrInF1`（持 `HwGate` 独占，再取 `SchedLock`）。F1 期间到达的作业在 F0 之后不得再执行：内核态提交的栅栏由 `RestartFromTimeout` 的 `RkgRetireTdrRestart` 补报为完成，系统已当它们完成。处置分两步，都复用引擎 `READY` 时整卡复位用的函数：
  1. `RkgHwqDrainSubmitLocked`：硬件队列待发表（`RKG_HWQ.Subs`）里调度线程尚未取下的作业摘到各队列的待发链；组不能收活或队列已拆的当场带错退役、推进度栅栏（写它自己的作废行）。引擎 `READY` 时这一步由复位之后调度线程的排空完成，那时组已被 `RkgSchedPreReset` 置 `DEAD`，作业全部带错退役；F1 期间组不终止，不在这里摘的话上电之后调度线程会仍然把它们拉下推入。它只摘有组的队列，系统上下文的无组队列（`SysHwQList`）不动；锁要求与调度线程那一处相同（持 `SchedLock`，内部只取 `DevListLock` 与各队列的 `SubLock`），这里另持 `HwGate` 独占。
  2. 逐组逐队列调 `RkgQueueFailJobsLocked`（未完成的带错、待发的 `STATUS_CANCELLED`，硬件队列的作业经 `RkgJobRetire` 推进度栅栏）。
  写一行 `W`（丢弃的作业数、涉及的组数、其中取自硬件队列待发表的个数、挂起保留的组数）。
- 挂起保留的组不终止，理由：引擎 `READY` 时 `RkgSchedPreReset` 把复位之前的组置 `DEAD`，是因为它们的待发与未完成作业的栅栏随后被当作完成补报，组留着会在复位之后绑槽或 `RESUME`，去执行系统早已当作完成的过期作业。F1 期间的组没有这种作业：F1 只在不忙时进入（退役表、硬件队列的待发表与未释放作业都为空），断电时组上没有未完成的作业，环里的作业都已执行完；F1 期间到达的作业已由上面两步全部退役。复位之后组上只剩复位之后的新提交，按 `RESUME` 绑回执行是正确的。复位也没有访问硬件，挂起缓冲里的组上下文仍然有效。
- `RestartFromTimeout` 的"`ResetFromTimeout` 跳过了硬件步骤"一支不改引擎状态，组件仍在 F1，下一次需要硬件时仍然温重启。

### 硬件调度的四个 DDI

四个 DDI 与 F 状态 DDI 之间没有系统保证的同步；F 状态工作项持 `CtlLock`，四个 DDI 不取 `CtlLock`。二者不同时访问硬件的依据是引擎状态与 `HwGate`：温断电在第 1 步取 `HwGate` 独占之前就把引擎置为 `SUSPENDED`；温重启在 `RkgEngineResume` 里持 `HwGate` 独占、硬件已全部起来之后才置回 `READY`；四个 DDI 都在 `HwGate` 共享或独占下读引擎状态，只在 `READY` 时访问硬件。

| DDI | 访问硬件之前所持的锁 | F1 期间走哪一支 | 返回值 |
|---|---|---|---|
| `SuspendContext`（`RkgDxgkSuspendContext` → `RkgGroupSuspendContext`） | `HwGate` 共享、`SchedLock` | 组不在槽（挂起时全部离槽）或引擎不在 `READY`：不发 CSG 请求，按已挂起收 | `STATUS_SUCCESS` |
| `ResumeContext`（`RkgDxgkResumeContext` → `RkgGroupResumeContext`） | `SchedLock` | 只记恢复意图，不访问硬件 | `STATUS_SUCCESS` |
| `ResetHwEngine`（`RkgDxgkResetHwEngine` → `RkgEngineResetRun`） | 单引擎复位核心取 `HwGate` 独占 | 进度栅栏的作废只改内存；引擎不在 `READY` 时核心在第 2 步按 `RKG_ER_FAIL_STATE` 退出，不访问寄存器 | `STATUS_UNSUCCESSFUL`（系统改走整卡复位，与"硬件不可用"一支相同） |
| `ResumeHwEngine`（`RkgDxgkResumeHwEngine`） | `HwGate` 独占 | `RkgHwqResumePlan` 判硬件不可用，写一行原因（引擎状态、`HwState`、`HwOn`），不 ping | `STATUS_UNSUCCESSFUL` |

四个 DDI 在 F1 期间都不唤醒、不改返回值。系统随后若改走整卡复位，按上一节处理。

### 上报引擎超时之后

硬件调度下，驱动自己判出作业超时（调度线程杀掉超时的组）或固件 ping 超时时，向系统报 `DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT`（`RkgHwqReportEngineTimeout`，`driver/hwq.c`），系统随后调 `ResetHwEngine` 与 `ResumeHwEngine`；`ResumeHwEngine` 失败时系统做整卡复位（"If the call fails, the OS will perform a full GPU reset." `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resumehwengine.md:60]`），`ResetHwEngine` 之后到 `ResumeHwEngine` 之前引擎不算恢复 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resethwengine.md:67]`。杀组之后组上的作业都已带错退役，"忙"的前两项都为 0，GPU 看起来空闲；这时断电，随后到达的两个 DDI 看到引擎 `SUSPENDED`，按上表回 `STATUS_UNSUCCESSFUL`，系统改走整卡复位，全部应用收到设备移除。开发板实测：上报之后 95 ms 空闲断电，又过 48 ms `ResetHwEngine` 到达，写 `tdr: ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL (engine state 4, HwState OFF_KEPT): escalate to adapter reset`。

- 上报之前置 `GpuRtpm.HwResetWait`（`RkgGpuRtpmHwResetAwait`），它是"忙"的第三项：判定按 `REFUSE_BUSY` 拒绝 F1，空闲边沿不布置计时器。第一次写一行 `I`。
- 清除（`RkgGpuRtpmHwResetDone`）有两处：`ResumeHwEngine` 成功返回之前（单引擎复位做完）；`RestartFromTimeout` 末尾、`RkgGpuRtpmKick` 之前（单引擎复位失败、系统改走整卡复位的情形）。`ResumeHwEngine` 失败时不清，系统随后整卡复位。启动设备时清零。
- 上报只在引擎 `READY` 时发生（调度线程的这一支与看门狗都要求 `READY`），F1 期间不会上报。判定已读过"忙"、尚未置 `RtpmOff` 时上报的那一刻，由下电之后的复核兜住：复核看到"忙"即置"要打开"并立即上电；这一窗口里到达的 `ResetHwEngine` 仍可能失败，系统改走整卡复位，与没有本模块时引擎复位失败的处理相同。
- 系统收到上报之后一直不调复位时，`HwResetWait` 一直为 1，GPU 不再运行时断电，只多耗电，不影响正确性；重启 GPU 设备后清零。开发板上见过上报到 `ResetHwEngine` 相隔 36.7 s（`driver/engine.c` 故障注入处的注释）。
- 内核态提交（硬件调度关闭）不报 `GPU_ENGINE_TIMEOUT`：系统按自己的 `TdrDelay` 判超时，那时作业仍在退役表里，判定按"忙"拒绝 F1。

## 诊断

### `gpudiag state` 的组件 0 一行

- 本模块的 F 状态与计数经视频诊断出参（Escape `0xE08` `VIDEO_STATE`，版本 7 起）的运行时电源段读出，出参的结构与大小不变。段序等于组件序，组件 0 是节点 0；视频的代码按"`StateCount` 小于 2"跳过组件 0，视频一侧这一段恒为 0，本模块借用它不会覆盖视频的读数。
- 填写：`driver/video_rtpm.c` 的 `RkgVidRtpmStateFill` 拷完视频的各段之后，开关 `GpuRtpm` 不为 0 时把段 0 改填 `GPU_DEVICE.GpuRtpm` 的值（`vidRtpmGpuSegFill`）。视频开关为 0、视频还没有建组件表时也填。

| 段 0 的字段 | 取自 |
|---|---|
| `Node` | 0（节点 0） |
| `FState` | `Cur` |
| `ToF1`、`ToF0` | 同名计数 |
| `Refused` | `Refused[]` 各动作之和（64 位求和再饱和到 32 位） |
| `ArrivedInF1`、`Fail` | 同名计数 |
| `LastDownUs`、`LastUpUs`、`MaxUpUs` | 同名耗时 |

- 读法：`ArrivedInF1` 由提交路径以互锁操作累加（PASSIVE 与 DISPATCH），其余字段由切换路径在 `CtlLock` 下写；诊断不取锁，逐项做对齐的 32 位读。每项是某一时刻的值，各项之间可能差一次切换；诊断只观察，不据此做判断。
- 不唤醒：`VIDEO_STATE` 只读驱动内存里的计数，不访问 GPU 寄存器，F1 期间读它不取活跃引用，组件仍停在 F1。`gpudiag state` 的其余读数在断电期间按"断电期间的入口"一节的诊断读数类处理（不唤醒，按现有的"不可读"或拒绝回答）。
- 出参的头四项（`RtpmMode`、`RtpmComps`、`RtpmPmState`、`RtpmIdleMs`）由视频的 `RkgVidRtpmStateFill` 填：`RtpmMode` 与 `RtpmIdleMs` 是视频的，`RtpmComps` 与 `RtpmPmState` 读 `GPU_DEVICE.RtpmHub`（组件表与控制请求记下的状态）。本模块的模式由状态查询（Escape `0x800` `GET_STATE`）出参 `rkgpu_esc_state` 偏移 296 的 `GpuRtpmMode` 给出：`driver/escape.c` 的 `GpuQueryState` 原样填 `GPU_DEVICE.GpuRtpm.Mode`（启动设备时写一次、此后只读，读时不取锁、不唤醒 GPU），取值 `RKGPU_ESC_GPU_RTPM_OFF`、`_WDDM`、`_DRIVER`（0、1、2）与 `RKG_GPU_RTPM_MODE_*` 相同，`escape.c` 有编译期断言。结构大小（328）与其余字段的偏移不变。
- `gpudiag state` 先发 `GET_STATE` 再发 `VIDEO_STATE`，在 `video_rtpm` 头一行末尾写 `gpu_rtpm <GpuRtpmMode>`。组件 0 一行的打印规则：视频开关不为 0 时照旧按组件数逐组件打印；按视频开关计算的行数为 0 时（视频开关为 0，或视频没有建出组件），`GpuRtpmMode` 不为 0、或段 0 的九项（`Node` 以外）有一项不为 0，就打组件 0 一行。`GpuRtpm` 为 0 时段 0 全为 0，只多出头一行末尾的 `gpu_rtpm 0`。

### `kmtsmoke -idlegap`

板上判据用的离屏负载：每轮一个作业、等它完成、核数据，再空闲给定的毫秒数（[内核测试工具](../../../testing/board/kmt-tools/README.md)"空闲间隔"一节）。空闲长于空闲时长 200 ms 加一次温断电的耗时，模式 2 下每一轮的空闲都会断电一次，下一轮的作业经提交唤醒温重启。工具不读本模块的状态，断电与上电由内核日志的切换行判。

## 状态与锁

| 数据 | 谁写 | 谁读 | 锁 |
|---|---|---|---|
| `GpuRtpm.Mode`、`RawValue`、`SwShown`；组件表与报告数 | 启动设备（`RkgVidNodesSet`，PASSIVE），一次 | 两种查询、F 状态 DDI、各入口 | 无：写一次之后只读 |
| `Cur`、`ToF1`、`ToF0`、`Refused[]`、`Fail`、`LastDownUs`、`LastUpUs`、`MaxUpUs` | 执行体（持 `CtlLock`、PASSIVE）；`Init` 与 `Resume` 写 `Cur` | 诊断、停止一侧 | 由 `CtlLock` 串行化 |
| `SysPending`、`SysTarget`、`WantOn`、`WantDown`、`Queued`、`Requeue`、`Stopping` | 两个 DDI、活跃引用、工作项、停止一侧 | 同上 | `GpuRtpmK.Lock`（自旋锁）；"核对停止中、置请求、置已排队、排工作项"在同一段临界区里 |
| 引用数 `Refs` | 模式 1 的 `HwRef` 在锁外以互锁操作加一；模式 2 的 `HwRef`、两种模式的 `HwUnref` 与 `Init` 在 `GpuRtpmK.Lock` 下以互锁操作加一、减一与清零 | 判定（在 `GpuRtpmK.Lock` 下读） | 互锁操作；模式 2 的加一与读"在 F0"事件在同一段临界区里 |
| "在 F0"事件 `GpuRtpmK.OnF0` | 判定 `DOWN` 时清（锁内）、回到 F0 时置 | 模式 2 的活跃引用 | 清与引用数的加一在同一把锁下 |
| `Switching` | 切换工作项、停止一侧的同步上电 | 整卡复位一侧 | 互锁操作；先写自己的、再读对方的 |
| `Eng->RtpmOff` | 执行体（持 `CtlLock`）、`Init` | 引擎挂起与恢复、入口放行、两条提交路径、整卡复位、`CalibrateGpuClock` | 互锁操作 |
| `Eng->Rundown` | 下电第 1 步收（`RkgEngineSuspend`）；下电完成后重开（`RkgEngineRtpmRundownOpen`）；上电时只在已收掉时重开（`RkgEngineResume`） | `RkgEngineQueryInfo`、`RkgEscEngineEnter` | 收与重开都持 `CtlLock`；次序见"入口放行判定与 rundown" |
| `IdleArmed`、空闲计时器与 DPC | 空闲边沿（以互锁操作置 1 之后 `KeSetTimer`）、取消（`KeCancelTimer` 之后清 0）、DPC（锁内清 0）、停止一侧 | 空闲边沿 | 互锁操作；DPC 的"核对停止中、置 `WantDown`、排工作项"在 `GpuRtpmK.Lock` 下 |
| `ArrivedInF1`、`InF1Shown`、`Recheck`、`TdrWaits`、`TdrWaitTimeout`、`TdrInF1`、`TdrDropped`、`EntryRefused`、`EntryShown` | 提交路径、工作项、整卡复位、各入口 | 诊断 | 互锁操作 |
| `GpuRtpmK.SwitchTo`、`SwitchSrc` | 切换工作项（做动作之前）、停止一侧的同步上电 | 整卡复位一侧（只在写日志时） | 无：只进日志 |
| `WddmActive` | 模式 1 的活跃引用 | 同上 | 互锁操作 |
| 工作项指针 `GpuRtpmK.Work` | 启动设备分配、拆除释放 | 两个 DDI、活跃引用、工作项收尾 | `GpuRtpmK.Lock` |
| 完成回调 | 工作项（放掉全部锁之后）、DDI 的同步那一支、停止设备 | — | 不持任何驱动锁 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 组件 0 的表项不改，对系统的应答另行给出 | 视频与显示的代码都按"`StateCount` 小于 2"跳过组件 0，表项不变时它们一行都不用改 | 把表项改成两个 F 状态，再逐处给视频与显示加"组件 0 例外" | `driver/video_rtpm_calc.h`、`driver/wddmif.h` 的现有判定 |
| 运行时下电失败时把 GPU 带回 F0，不冷拆除 | 运行时断电由空闲触发，冷拆除终止全部组，应用收到设备移除 | 照 D3 退回冷拆除 | panthor 快复位失败时改慢复位再试 |
| 组件类型保持 `ENGINE` | 节点 0 是引擎，系统按引擎判忙闲 | 改成 `OTHER` 让驱动自己判 | `ne-d3dkmddi-_dxgk_power_component_type.md`；本板没有 PEP 一事由模式 2 解决 |
| 表外的 `Cur` 与 `Want` 判 `REFUSE_STATE` | 表外入参不该发生；判成拒绝会写一行带原值的 `W`，系统请求照样完成一次 | 判 `NONE`（不写日志，看不出入参出错） | 拒绝写出对象、字段与取值的日志规则 |
| 空闲边沿接在调度线程的退役推进之后，已布置时不再布置 | 两条提交路径的退役都在调度线程里推进，一处覆盖；调度线程每一轮都经过这里，重复 `KeSetTimer` 会把到期时间一直推后 | 照视频在每次作业完成时布置、每次都推后 | 视频组件的 `RkgVidRtpmIdleEdge` 只在队列变空时调一次 |
| 断电完成后重开引擎 rundown，放行只读缓存的入口 | 不重开时 F1 期间全部引擎入口被拒，用户态驱动在 GPU 空闲时无法创建设备 | 断电期间全部拒绝，或每个入口都唤醒 | panthor 的设备查询只有时间戳一项先唤醒设备（`panthor_query_timestamp_info` 调 `panthor_device_resume_and_get`） |
| 乙类入口取到引用之后在 `CtlLock` 下复核 | 取引用返回只说明组件已在 F0，切换工作项可能仍在一次切换的中间 | 只信取引用的返回值 | 切换工作项持 `CtlLock` 做完整个下电或上电 |
| 整卡复位的等待上限取 3000 ms，等满之后继续 | `DxgkDdiResetFromTimeout` 要在 `TdrDdiDelay`（缺省 5 s）之内返回，复位自身约 1.6 s；一次正常切换约 20～31 ms，只有失败回退的长尾更长，等满之后复位与切换在 `HwGate` 与引擎状态上仍不会同时访问硬件 | 取切换全程各步超时之和（17000 ms，超过 `TdrDdiDelay`）；沿用视频的 1 s | "与整卡复位的互斥"一节 |
| 组件 0 的诊断读数借用视频诊断出参的段 0 | 视频一侧这一段恒为 0，出参的结构与大小不变 | 加出参字段或新码 | "诊断"一节 |
| F1 期间的整卡复位只丢弃待发作业，不终止挂起保留的组 | 挂起保留的组没有未完成的作业，上下文在挂起缓冲里，F0 之后可按 `RESUME` 继续 | 照引擎 `READY` 时终止全部组 | F1 只在不忙时进入 |
| "忙"取退役表项数与硬件队列的待发、未释放作业数 | 两条提交路径都覆盖，且都是现有字段，不新增计数 | 用 `JobsSubmitted` 与 `JobsCompleted` 之差（只在一条回收路径上加，不保证配对） | `driver/submit.c` 的追加与摘下点 |
