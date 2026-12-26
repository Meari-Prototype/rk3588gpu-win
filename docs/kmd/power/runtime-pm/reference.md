# 运行时电源组件的参考

本文件写开关、常量、组件 0 的取值、日志行与计数，以及 `gpudiag state` 的组件 0 一行与 `kmtsmoke -idlegap` 的输出。原理与锁见 [design.md](design.md)，系统规则见 [platform.md](platform.md)。

## 开关 `GpuRtpm`

| 项 | 值 |
|---|---|
| 位置 | `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\GpuRtpm` |
| 类型 | `REG_DWORD` |
| 取值 | 0 = 不做；1 = 组件 0 向系统报两个 F 状态，F 状态由系统下发；2 = 驱动自管（组件 0 对系统只报 F0，驱动自己判空闲） |
| 缺省 | 0 |
| 生效时机 | 启动设备时在 `RkgVidNodesSet` 里读一次；回到 D0 不重读 |

| 读到什么 | 取值 | 日志 |
|---|---|---|
| `REG_DWORD` 0、1、2 | 原值 | 无 |
| `REG_DWORD` 其它值 | 0 | 一行 `W` 带取值，只写第一次 |
| 值存在但读不出来（不是 `REG_DWORD`、长度超过 4 字节） | 0 | 一行 `W` 带状态码，只写第一次 |
| 值或 `Parameters` 键不存在 | 0 | 无 |

开关为 0 时组件表、两种查询的应答、能力位、两个运行时电源 DDI、温断电与温重启、D3 与 D0 与日志都与没有本模块时相同。

## 常量与取值

常量在 `driver/gpu_rtpm_calc.h`。

| 常量 | 值 | 来由 |
|---|---|---|
| F0 的 `TransitionLatency`、`ResidencyRequirement` | 0、0 | 规则：F0 时为 0 |
| F0 的 `NominalPower` | 996360 µW | Linux 能量模型 P = C·f·V²：C = 2982（`rk3588-base.dtsi` GPU 节点的 `dynamic-power-coefficient`）、f = 594 MHz（本驱动缺省频率）、V = 0.750 V（UEFI 设的电压），取整数部分 |
| F1 的 `TransitionLatency` | 3110000（100 ns，即 311 ms） | 实测基线：驱动自管、内核态提交一组的 150 次温重启中的最大值 155475 µs（硬件调度一组最长 119695 µs），取 2 倍向上取整到 1 ms。声明值不得小于实际回到 F0 的时间；这组基线测于切换路径还同步写穿的时候，那时温重启的耗时主要是 9 处日志写穿、随存储的负载变化，2 倍是给它留的余量。运行时切换现在只叫醒落盘线程，`stop` 的同步唤醒与 D0 温重启仍同步写穿，取值不变（耗时的构成见 [design.md](design.md)"温重启的耗时"） |
| F1 的 `ResidencyRequirement` | 1410000（100 ns，即 141 ms） | 实测基线：一次下电加一次上电的耗时，取温断电与温重启各 342 次的一组实测里的最长温断电 64100 µs 与最长温重启 76608 µs 之和，向上取整到 1 ms（两段期间不省电，停留短于它不值得） |
| F1 的 `NominalPower` | 0 µW | 整卡断电 |
| 组件 0 的标志（模式 1） | `0x6` | `DriverCompletesFStateTransition` 与 `TransitionTo_F0_OnDx` |
| 驱动自管的空闲时长 | 200 ms（相对到期时间 −2000000，100 ns） | 瑞芯微 RK3588 Mali 驱动的缺省断电延时 200 ms（`ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/platform/rk/mali_kbase_config_rk.c` 的 `kbase_platform_rk_init` 与 `rk_pm_callback_power_off`）；不小于 F1 的 `ResidencyRequirement`；见 [design.md](design.md)"空闲时长" |
| 模式 2 取引用时等 F0 的上限 | 622 ms | F1 的 `TransitionLatency` 的 2 倍 |
| 工作项取 `CtlLock` 的上限 | 2 s | 与电源循环测试同一上限 |
| 停止一侧等"已排队"归零的上限 | 1 s（每 1 ms 一轮） | 与视频组件同一上限 |
| 整卡复位等切换的上限 `RKG_GPU_RTPM_TDR_WAIT_MS` | 3000 ms（`RKG_TDR_RTPM_QUIESCE_MS` 的别名；按 `GpuNowUs` 截止时刻判，按静默事件醒） | `TdrDdiDelay` 缺省 5 s 减去复位自身的步骤约 1.6 s，向下取整到 1 s。与视频节点切换的一段（`RkgVidRtpmTdrWait`）在 `RkgRtpmHubTdrQuiesce` 里共用同一个截止时刻（本次整卡复位的 `Tdr.T0` + 3000 ms），两段合计不超过它。切换全程超时的逐项求和 17000 ms（14150 ms 加互斥分支 840 ms、时钟节拍超出量约 1017 ms）只作对照记录；见 [design.md](design.md)"与整卡复位的互斥" |
| 乙类入口复核时取 `CtlLock` 的上限 | 2 s | 与工作项取 `CtlLock` 同一上限 |

## 空闲计时器（模式 2）

| 项 | 值 |
|---|---|
| 对象 | `GpuRtpmK.IdleTimer`（`KTIMER`，`NotificationTimer`）、`GpuRtpmK.IdleDpc` |
| 到期时间 | 相对 200 ms（`KeSetTimer` 的 −2000000，100 ns） |
| 布置 | 调度线程每一轮退役推进之后、最后一个活跃引用放掉时、启动设备与回到 D0 各一次；只在 `IdleArmed` 为 0 且 `RkgGpuRtpmIdleArm` 为 1 时布置 |
| 取消 | 内核态提交受理、组队列的硬件队列提交成功（无组队列的提交不取消）、模式 2 取活跃引用；停止一侧另加 `KeFlushQueuedDpcs` |
| 到期 | DPC 置 `WantDown`、排切换工作项（来源 `idle`） |

没有 PEP 时 F 状态的几个数值只供系统参考。

## 组件 0 的取值

| 项 | 组件表里的表项（三种模式） | 模式 1 时对系统的应答（`POWERCOMPONENTINFO`） |
|---|---|---|
| `StateCount` | 1 | 2 |
| `States[0]`（F0） | — | 0、0、996360 |
| `States[1]`（F1） | — | 3110000、1410000、0 |
| `Flags` | 0 | `0x6` |
| `ComponentMapping` | `DXGK_POWER_COMPONENT_ENGINE`、节点 0 | 同左 |
| `ComponentGuid`、`ComponentName` | 节点 0 的 GUID、`GPU CSF` | 同左 |
| `ProviderCount` | 0 | 0 |

模式 1 时报告数：合表的报告数不为 0 时不变；为 0 时置 1（组件数原为 0 时补建组件 0 的表项）。模式 0 与 2 时报告数不变。

## 一次切换的动作

| 动作 | 名字（日志） | 动硬件 | 系统请求完成回调 |
|---|---|---|---|
| `NONE` | `none` | 否 | 调 |
| `DOWN` | `power off` | 温断电 | 调 |
| `UP` | `power on` | 温重启 | 调 |
| `REFUSE_STOPPING` | `the device is stopping` | 否 | 停止设备一侧补调 |
| `REFUSE_TDR` | `an adapter reset is active` | 否 | 调 |
| `REFUSE_STATE` | `the engine or the hardware is not in the required state` | 否 | 调 |
| `REFUSE_REF` | `an active reference is held` | 否 | 调 |
| `REFUSE_BUSY` | `submissions are not retired` | 否 | 调 |
| `DEFER_TDR` | `deferred until the adapter reset ends` | 否 | 整卡复位结束之后再排时调 |

## 日志行

| 级别 | 原文 | 何时 |
|---|---|---|
| `I` | `gpu rtpm: start: mode <m> (GpuRtpm <v>), component 0 <reported with 2 F states\|reports F0 only>, idle <ms> ms` | 启动设备，模式不为 0；`idle` 在模式 2 时为 200，其余为 0 |
| `I` | `gpu rtpm: component 0 F<a> -> F<b>: <ok\|fail step <名> 0x<hex>> in <us> us (<system\|idle\|submit\|ref <来由>\|stop>), <k> group(s) kept` | 每次切换都写，不设条数上限（每次切换另有温断电或温重启的十余行步骤日志，这一行不是日志量的来源；板上判据按它数切换次数、核来源与次序）；失败时 F<b> 写组件实际停在的状态 |
| `W` | `gpu rtpm: component 0 F<a> -> F<b> (<来源>) <refused\|deferred> (<动作名>): stopping <0\|1>, adapter reset <0\|1>, engine <n>, HwState <名> (<n>), active references <n>, busy <0\|1> (retire table <n>, hardware queues <n>, engine reset awaited <0\|1>), mode <m> ...` | 拒绝与推迟，同一动作只写第一次 |
| `W` | `gpu rtpm: component 0 F0 -> F1 failed at step '<名>' status 0x<hex> (...): the hardware was not touched, the component stays in F0 and no group is terminated` | 下电第 1 步失败 |
| `E` | `gpu rtpm: component 0 F0 -> F1 failed at step '<名>' status 0x<hex> (HwState <名>, HwOn <n>): powering the GPU off and bringing it back with the warm resume; the component stays in F0` | 下电第 2～4 步失败 |
| `E` | `<why>: warm resume FAILED at <步骤> status 0x<hex>: reclaiming the kept memory before the cold bringup; the kept groups are lost` | 温重启失败 |
| `W`/`E` | `<why>: cold bringup after the runtime power path <OK\|FAILED> (status 0x<hex>), HwState <名>, engine <n>` | 冷 bringup 回退之后 |
| `W` | `gpu rtpm: SetPowerComponentFState: component 0: F state <n> is not below the state count 2 ...` | 系统请求越界，只写第一次 |
| `W` | `gpu rtpm: SetPowerComponentFState: component 0 F<n>: no work item ... the transition completes synchronously ...` | 没有工作项或正在停止，只写第一次 |
| `W` | `gpu rtpm: the switch work item could not take CtlLock in 2000 ms ...` | 工作项取不到 `CtlLock`，只写第一次 |
| `W` | `gpu rtpm: no driver object registered by DriverEntry (RkgDispDriverObject() = NULL, mode <n>): no switch work item ...` | `DriverEntry` 没有登记本驱动的驱动对象（只有主机单测走到这一支）：不分配工作项，只写第一次 |
| `W` | `gpu rtpm: the switch work item could not be allocated (mode <n>, driver object <指针>) ...` | 工作项分配失败，只写第一次 |
| `W` | `gpu rtpm: the switch work item is still queued after 1000 ms ...` | 停止一侧等不到工作项退出 |
| `I` | `gpu rtpm: component 0 completes the F state transition left pending at stop device ...` | 停止设备补调完成回调 |
| `W` | `gpu rtpm: component 0 drops the F state transition left pending at stop device ...` | 已收到 `STOPPED`，只清标记 |
| `E` | `gpu rtpm: active reference (<来由>): component 0 is not in F0 after 622 ms ... -> STATUS_DEVICE_BUSY` | 模式 2 等 F0 超时，只写第一次 |
| `I` | `gpu rtpm: <入口>: component 0 was in F1 at entry (HwState <名>, RtpmOff <n>, engine <n>): woken synchronously before it, now F<n> (HwState <名>, engine <n>), status 0x<hex> in <us> us` | 进 D3、停止设备、关机与电源循环测试之前组件在 F1，同步唤醒之后；`<入口>` 为 `power D3`、`stop device`、`shutdown`、`remove device (no StopDevice before)`、`escape POWER_CYCLE`。紧挨着它的前面另有一行来源为 `stop` 的切换行 |
| `I` | `gpu rtpm: <入口>: component 0 already in F0 at entry (HwState <名>, RtpmOff <n>, engine <n>): no wake needed` | 同上的入口，组件已在 F0；模式 0 不写 |
| `E` | `gpu rtpm: <active reference\|active reference release> (<来由>) called at IRQL <n>[ from the switch work item] ...` | 活跃引用的调用方不合规，只写第一次 |
| `W` | `gpu rtpm: Parameters\GpuRtpm ...` | 开关取值越界或类型不符，各只写第一次 |
| `I` | `engine: suspended for the runtime power off (...)`、`engine: resumed for the runtime power on (...)` | 引擎挂起与恢复的"运行时电源"一支 |
| `I` | `engine: rundown reopened after the runtime power off: entries that only read cached data or change memory pass while the GPU is off (...)` | 下电完成后重开引擎 rundown |
| `I`/`W` | `gpu rtpm: a submission (<kernel-mode submit\|hardware queue submit>) arrived while component 0 is in F<n> (...): <the system did not bring the component back to F0 first\|the driver manages the idle power off>; the job is queued and the GPU is powered on ...` | F1 期间受理的第一次提交；模式 1 为 `W`、模式 2 为 `I`，之后只计数 |
| `W` | `gpu rtpm: <入口> refused while the GPU is powered off by the runtime power -> 0x<hex>: HwState <名> (<n>), RtpmOff <n>, engine <n>, mode <m>, component 0 F<n> ...` | 断电期间入口按拒绝返回；入口为 `CalibrateGpuClock`、乙类入口取引用失败与复核不成立（`<来由>` 为 `QAI DEV_QUERY TIMESTAMP_INFO`、`escape DEV_QUERY TIMESTAMP_INFO`、`engine_ctl`）；每个入口的每种原因各只写第一次 |
| `I` | `gpu rtpm: GPU_ENGINE_TIMEOUT reported (mode <m>, component 0 F<n>): no runtime power off until ResumeHwEngine succeeds or RestartFromTimeout ends (later reports are only counted)` | 硬件调度下驱动向系统报引擎超时；之后到单引擎复位做完（或整卡复位结束）之前判定按"忙"拒绝 F1；只写第一次，模式 0 不写 |
| `W` | `gpu rtpm: adapter reset waited <us> us for the component 0 switch to F<n> (<来源>) to end; now F<n>, HwState <名>, engine <n>` | 整卡复位等到了切换做完 |
| `E` | `gpu rtpm: adapter reset waited <us> us (shared adapter reset budget 3000 ms) and the component 0 switch to F<n> (<来源>) is still running (...): the reset continues` | 整卡复位等满上限 |
| `W` | `gpu rtpm: adapter reset while component 0 is in F1 (engine <n>, HwState <名>): no register is touched, <n> kept group(s) are not terminated, <n> job(s) on <n> group(s) arrived in F1 are discarded (<n> taken from the hardware queue staged lists; ...) ...` | 整卡复位落在 F1 期间；丢弃的作业含从硬件队列待发表摘下的 |
| `W` | `engine_ctl` 的 Escape 拒绝行：`the GPU is powered off by the runtime power and did not come back to F0 (status 0x<hex>, HwState <名>)` | `ENGINE_CTL` 取活跃引用失败 |
| `W` | `DEV_QUERY` 的 Escape 拒绝行：`DEV_QUERY TIMESTAMP_INFO: the GPU is powered off by the runtime power and did not come back to F0 (status 0x<hex>, HwState <名>)` | Escape 的时间戳查询取活跃引用失败 |
| `W` | `qai: UMDRIVERPRIVATE DEV_QUERY type <n> (TIMESTAMP_INFO) refused -> 0x<hex>: the GPU is powered off by the runtime power and did not come back to F0 (HwState <名>); later refusals are only counted` | QAI 的时间戳查询取活跃引用失败，只写第一次 |

## 计数

计数在 `GPU_DEVICE.GpuRtpm`（`RKG_GPU_RTPM`）。

| 字段 | 含义 |
|---|---|
| `ToF1`、`ToF0` | 成功温断电、成功温重启的次数（冷 bringup 回退不计入 `ToF0`） |
| `Refused[]` | 按动作计的拒绝与推迟次数 |
| `Fail` | 下电或上电失败的次数 |
| `LastDownUs`、`LastUpUs`、`MaxUpUs` | 最近一次下电、上电的耗时与历次上电的最大耗时（µs） |
| `ArrivedInF1` | F1 期间到达的提交数 |
| `Refs`、`WddmActive` | 活跃引用数；模式 1 已调 Active 而未配 Idle 的次数 |
| `HwResetWait`、`HwResetWaits` | 1 = 已报 `GPU_ENGINE_TIMEOUT`、系统的复位尚未完成（判定按"忙"拒绝 F1）；置过的次数 |
| `WorkFail`、`LockBusy`、`DdiBadF`、`DdiSync`、`StopCall`、`StopDrop`、`RefMisuse`、`RefTimeout` | 各原因的次数（与上表同名的日志行只写第一次） |
| `IdleArmed` | 1 = 空闲计时器已布置，未到期且未取消 |
| `InF1Shown` | F1 期间到达的提交已写过一行 |
| `Recheck` | 下电完成后发现期间到达了作业、立即再上电的次数 |
| `TdrWaits`、`TdrWaitTimeout` | 整卡复位等到过切换的次数、等满上限的次数 |
| `TdrInF1`、`TdrDropped` | 落在 F1 期间的整卡复位次数、因此丢弃的待发作业数（累计） |
| `EntryRefused`、`EntryShown` | 断电期间入口按拒绝返回的次数、各入口拒绝行的去重位 |

## `gpudiag state` 的组件 0 一行

开关不为 0 时，视频诊断出参（`VIDEO_STATE` 版本 7 起）运行时电源段的段 0 取自本模块，`gpudiag state` 照视频组件的格式打一行（填法与打印规则见 [design.md](design.md)"诊断"）：

```text
video_rtpm        mode <VideoRtpm> comps <n> pm <n> idle_ms <n> gpu_rtpm <GpuRtpm 模式>
video_rtpm        comp 0 node 0 F<x> to_f1 <n> to_f0 <n> refused <n> arrived <n> fail <n> down_us <n> up_us <n> max_up_us <n>
```

| 字段 | 取自 `GPU_DEVICE.GpuRtpm` |
|---|---|
| `F<x>` | `Cur`：0 = F0，1 = F1 |
| `to_f1`、`to_f0` | `ToF1`、`ToF0` |
| `refused` | `Refused[]` 各动作之和 |
| `arrived` | `ArrivedInF1` |
| `fail` | `Fail` |
| `down_us`、`up_us`、`max_up_us` | `LastDownUs`、`LastUpUs`、`MaxUpUs` |

- 头一行的前四项是视频的：`mode` 是 `VideoRtpm`，不是 `GpuRtpm`。末尾的 `gpu_rtpm` 是本模块的模式（0 关闭、1 由系统下发 F 状态、2 驱动按空闲自行断电），取自状态查询 `GET_STATE` 出参的 `GpuRtpmMode`，与启动行 `gpu rtpm: start: mode <m> ...` 的 `m` 相同。
- 视频开关为 0 或视频没有建出组件时，`gpu_rtpm` 不为 0 就打印组件 0 一行（还没有切换过时各项为 0）；`gpu_rtpm` 为 0 时这一行不出现。
- 运行 `gpudiag state` 不唤醒 GPU：F1 期间运行前后组件 0 都在 F1。

## `kmtsmoke -idlegap` 的输出

用法与字段见[内核测试工具](../../../testing/board/kmt-tools/README.md)"空闲间隔"一节。

```text
kmtsmoke-arm64.exe -idlegap <ms> [-Rounds <N>]
TEST idlegap <i> PASS|FAIL seq=<n> data=<n> wait_ms=<n> errors=<n>
RESULT pass=<p> fail=<f> exit=<e>
```

| 项 | 值 |
|---|---|
| `<ms>` | 1～10000；越界与缺值是用法错，退出码 2 |
| `<N>` | 1～32，缺省 10 |
| `wait_ms` | 每轮中作业从提交到完成的毫秒数；空闲中断了电时包含温重启的耗时 |
| 板上判据用的空闲 | 600 ms：空闲时长 200 ms 加实测最长温断电 64.1 ms，取 2 倍（528.2 ms）后向上取整到 100 ms |
