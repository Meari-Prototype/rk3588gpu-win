# 运行时电源的平台规则

本文件写本模块用到的系统规则（每条附说明页原文与出处）与本模块的结论。运行时电源的总体规则——能力位为真才查询、组件数与组件信息、P 状态表、谁判空闲——另见[运行时电源组件](../../../external/dxgkrnl/adapter-startup.md#运行时电源组件)。

## 本模块用到的规则

说明页在 `ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3dkmddi\`（下表写文件名）与 `ext-src\windows-driver-docs\windows-driver-docs-pr\display\`。

| 规则 | 原文 | 出处 |
|---|---|---|
| 能力位为真才调用 F 状态 DDI | "The operating system calls *DxgkDdiSetPowerComponentFState* only if the display miniport driver indicates support by setting DXGK_DRIVERCAPS.SupportRuntimePowerManagement to TRUE." | `nc-d3dkmddi-dxgkddisetpowercomponentfstate.md` |
| F 状态 DDI 的 IRQL 与并发 | `req.irql: <=DISPATCH_LEVEL`；"This function can be called simultaneously from multiple execution threads. However, only one thread at a time can call this function to control a particular  component." | 同上 |
| 断电前保存现场 | "When the display miniport driver transitions a power component from the F0 (fully on) state to another F-state, it should save the context needed to later restore the component back to the F0 state." | 同上 |
| F 状态 DDI 里不调 Active | "To avoid a possible deadlock, do not call the DxgkCbSetPowerComponentActive function until this function has returned." | 同上 |
| 完成回调 | "When this member is set, the driver must call this function either synchronously or asynchronously. Conversely, if this member is not set, the driver should not call this function."；"If DXGK_POWER_COMPONENT_FLAGS.DriverCompletesFStateTransition has been set but the driver does not call this function, deadlocks might occur." | `nc-d3dkmddi-dxgkcb_completefstatetransition.md` |
| 内核态提交时引擎的忙闲由系统判 | "In traditional kernel-mode work submission, *Dxgkrnl* is in charge of submitting new commands to the HWQueue and monitoring completion interrupts from KMD. For this reason, *Dxgkrnl* has a complete view of when an engine is active and idle." | `user-mode-work-submission.md:98` |
| 驱动可以给任何组件取引用 | "A display miniport driver calls **DXGKCB_SETPOWERCOMPONENTACTIVE** to access a power component. After this function returns, the display miniport driver can change the component's hardware settings."，`req.irql: PASSIVE_LEVEL`；"The display miniport driver can call this function for any type of power component, even if the DirectX graphics kernel subsystem manages the idle state of the component."；"Each call to this function must be paired with a call to the DXGKCB_SETPOWERCOMPONENTACTIVE function." | `nc-d3dkmddi-dxgkcb_setpowercomponentactive.md`、`nc-d3dkmddi-dxgkcb_setpowercomponentidle.md` |
| 引用计数与 F 状态 | "When this function is called, the active reference count of the component is increased by 1. The Power Management Framework maintains the reference count and places the component into a lower F-state only when the reference count becomes zero." | `nc-d3dkmddi-dxgkcb_setpowercomponentactive.md` |
| 一个引擎一个组件 | "An engine can have only one power component assigned." | `ne-d3dkmddi-_dxgk_power_component_type.md` |
| F 状态取值的单位与次序 | `TransitionLatency`、`ResidencyRequirement` 以 100 ns 计，F0 时为 0；`NominalPower` 以 µW 计，F0 时不为 0；"a deeper F-state (higher F-value) will use less power and take longer to return to the latent F0 state." | `ns-d3dkmddi-_dxgk_power_runtime_state.md` |
| 与整卡复位同时调用 | "*DxgkDdiResetFromTimeout* is called synchronously with any other KMD function, except for the runtime power management functions *DxgkDdiSetPowerComponentFState* and *DxgkDdiPowerRuntimeControlRequest*." | `thread-synchronization-and-tdr.md` |
| 控制请求的 GUID | `STARTED`："After this function has been called with this GUID, the display miniport driver can call any power runtime functions."；`STOPPED`："… the display miniport driver should not call any power runtime functions." | `nc-d3dkmddi-dxgkddipowerruntimecontrolrequest.md` |
| 只计算变体 | 组件数大于 0 时必须支持 `DXGKQAITYPE_POWERCOMPONENTINFO`；`DXGKQAITYPE_POWERCOMPONENTPSTATEINFO` 不得支持 | `mcdm-implementation-guidelines.md` |

组件标志的位 [SDK: shared/d3dkmddi.h 的 `DXGK_POWER_COMPONENT_FLAGS`]：bit 0 `Reserved0`、bit 1 `DriverCompletesFStateTransition`、bit 2 `TransitionTo_F0_OnDx`、bit 3 `NoDebounce`、bit 4 `ActiveInD3`。驱动构建所用的 WDK 26100（`Microsoft.Windows.WDK.ARM64.10.0.26100.6584`）与 WDK 28000 的这一结构、`DXGK_POWER_RUNTIME_STATE` 与三个回调的声明逐行相同。

## 本模块的结论

| 结论 | 依据 |
|---|---|
| 能力位在报告的组件数非 0 时为真。`GpuRtpm` 为 1 时报告数至少为 1，能力位恒为真；为 0 或 2 时报告数与能力位与没有本模块时相同 | `driver/qai.c` 的 `RkgQaiDriverCaps`、`RkgVidNodesSet`；`driver/gpu_rtpm_calc.h` 的 `RkgGpuRtpmReport` |
| `GpuRtpm` 为 1 时组件 0 对系统报两个 F 状态与标志 `0x6`；组件表里的表项仍是一个 F 状态、标志 0 | `driver/qai.c` 的 `RkgQaiPowerComponentInfo`；`RkgGpuRtpmComp0` |
| 组件 0 置 `DriverCompletesFStateTransition`：F 状态 DDI 不高于 `DISPATCH`，温断电要停 MCU 与轮询 PMU，只能在工作项里异步完成，每一次请求恰好调一次完成回调 | 上表"F 状态 DDI 的 IRQL 与并发"与"完成回调"两条 |
| 组件 0 置 `TransitionTo_F0_OnDx`：D3 之前系统先把组件带回 F0；驱动在 D3 之前另行检查一次，F1 时同步温重启 | `ns-d3dkmddi-_dxgk_power_component_flags.md`；`driver/gpu_rtpm.c` 的 `RkgGpuRtpmSuspend` |
| 组件类型保持 `ENGINE`、映射到节点 0：节点 0 是引擎，一个引擎只能有一个组件，组件映射到引擎时系统才能按引擎判忙闲（内核态提交时引擎的忙闲由系统判）。本板系统不下发 F1 一事由驱动自管（`GpuRtpm` 为 2）解决，不靠改成 `OTHER` | 上表"一个引擎一个组件""内核态提交时引擎的忙闲由系统判" |
| 驱动自己取活跃引用要在 PASSIVE、在 F 状态 DDI 之外，且每次 Active 配一次 Idle；`STARTED` 之前、`STOPPED` 之后不调 | 上表"驱动可以给任何组件取引用""F 状态 DDI 里不调 Active""控制请求的 GUID" |
| 两个运行时电源 DDI 可与整卡复位同时进来：切换与整卡复位之间用一对标志互斥，不靠锁 | 上表"与整卡复位同时调用" |
| 本板没有电源引擎插件（PEP）：`VideoRtpm` 为 1 时系统对视频的三个 `ENGINE` 组件从不下发 F1；整个 GPU 真正省电靠驱动自管（`GpuRtpm` 为 2） | 开发板实测，见[视频运行时电源的测试](../../../video/platform/runtime-power/testing.md) |
| 温断电停 MCU、断整卡电，温重启重装固件段、启动 MCU 之后，挂起保留的组接着执行：组挂起状态跨 MCU 重启可以恢复 | 开发板实测：电源循环测试的温模式运行 3 轮，每轮 `hw=5/3`、保留的组不少于 1 个，恢复后按 `RESUME` 绑回，另一个线程在同一上下文上持续提交，同步对象序号单调、作业结果正确（[电源循环测试的验证记录](../../hibernate/power-cycle-test/testing.md)）；组挂起一侧保留 4 个组、解绑 3 个 AS 槽，恢复后组按 `RESUME` 绑回（[组挂起保留的验证记录](../../hibernate/group-suspend/testing.md)）；一次温循环 `suspend 20229 us`、`off 104091 us`、`resume 31459 us`（[电源循环测试的参考](../../hibernate/power-cycle-test/reference.md)）。本功能下由开发板判据第 4 条再验一次 |
| P 状态信息（类型 9）的查询始终落到缺省分支，返回 `STATUS_NOT_SUPPORTED`；MCDM 变体要求它不被支持 | `driver/qai.c` 的查询分派；上表"只计算变体" |
| 按什么负载选 P 档没有公开文档，负载判据只能自己采集 | [推断] |

## 与 D3 的关系

- 运行时电源的 F 状态与设备的 D3 是两套机制。D3 由 `DxgkDdiSetPowerState` 处理，见[设备电源状态](../device-power-states/README.md)。
- 两者共用同一份温断电与温重启（`GpuPowerSuspendLocked`、`GpuWarmResumeLocked`），但运行时路径不走 D3 与 D0 的编排，失败时也不冷拆除，见 [design.md](design.md) 的 `KMD-PWR-RTPM-EXEC`。
- 运行时电源的 DDI 与 TDR 的两个 DDI 不同步调用，见[TDR 的调用约束](../../../external/dxgkrnl/tdr.md#调用约束)。切换工作项与拆除之间靠 `CtlLock` 互斥。
