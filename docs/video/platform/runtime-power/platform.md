# 运行时电源的外部规则

本文件写 WDDM 运行时电源对驱动的要求：组件与节点的对应、组件的字段、F 状态的取值、两种查询、能力位与谁判空闲。本模块的取值、组件表与日志见 [reference.md](reference.md)；DDI 的调用约定与完成协议见 [设计](design.md) 与 DDI 的说明页。

说明页都在本机的 Windows 驱动文档副本里（`ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3dkmddi\`、`ext-src\windows-driver-docs\windows-driver-docs-pr\display\`），文件名写在各条的原因里。

## 组件与节点

- 一个引擎至多一个电源组件（`ns-d3dkmddi-_dxgk_power_component_mapping.md`）："Multiple power components should not be mapped to the same engine (node), to the same memory segment, or to the same VidPN source or target. A power component can be used with only one engine, memory segment, or VidPN source." [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_power_component_mapping]
- 同一个枚举页对 `DXGK_POWER_COMPONENT_ENGINE` 写"An engine can have only one power component assigned." [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ne-d3dkmddi-_dxgk_power_component_type]
- 每个组件必须映射到引擎、显示、内存段或类似部件，系统按这些部件判空闲（`ns-d3dkmddi-_dxgk_power_runtime_component.md`）："Each power component must be mapped to an engine, a display, a memory segment, or another similar device component. The DirectX graphics kernel subsystem detects the idle state of engines, displays, and memory segments." [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_power_runtime_component]
- 规则没有要求每个节点都必须有组件，也没有禁止给一个节点报只有一个 F 状态的组件。本驱动给节点 0 报一个只有 F0 的组件，其后每个视频节点一个组件：节点 0 因此不会被请求 F1，3D 的行为不变。
- 组件的 GUID 交给 PEP（同上）："A GUID that identifies the power component. This GUID is used by the Power Engine Plug-in (PEP)." 名字只给性能分析工具（同上）："A name for the power component. This name is used by GPU profiling tools and is not passed to the PEP."
- `Providers` 是"先要活跃的其它组件"（同上）："Defines the number of other power components that need to be active before this power component becomes active." 本驱动的组件之间没有先后依赖，填 0。
- F 状态的个数由 `StateCount` 给（同上）："Defines the number of idle states (F-states) for the power component."；上限 `DXGK_MAX_F_STATES` 是 8 [SDK: shared/d3dkmddi.h:3420-3427]。

## F 状态的取值

- `TransitionLatency` 以 100 ns 计（`ns-d3dkmddi-_dxgk_power_runtime_state.md`）："The amount of time, in 100-nanosecond units, that the component takes to return to the F0 state. This value should be zero for the F0 state." [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_power_runtime_state]
- `ResidencyRequirement` 也以 100 ns 计（同上）："The minimal amount of time, in 100-nanosecond units, that is required to spend in this F-state to make it worthwhile. This value should be zero for the F0 state."
- `NominalPower` 以 µW 计（同上）："The power draw, in microwatt units, of the component in this F-state. This value should not be zero for the F0 state."
- 越深的 F 状态越省电、回来越久（同上）："F-states in hardware must be defined such that a deeper F-state (higher F-value) will use less power and take longer to return to the latent F0 state."
- 本驱动的取值：F0 为 0、0、100000；F1 为 198 ms、100 ms、0。F1 的 `TransitionLatency` 取开发板实测 vdec0 上电链最长耗时 98.713 ms 的 2 倍；`ResidencyRequirement` 与驱动自管的空闲时长取 100 ms。

## 两种查询

- 类型 6（`ne-d3dkmddi-_dxgk_queryadapterinfotype.md`）："The display miniport should provide a UINT value that specifies the number of power components that it uses." [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ne-d3dkmddi-_dxgk_queryadapterinfotype]
- 类型 7（同一页）："The KMD should populate a DXGK_POWER_RUNTIME_COMPONENT structure with information about the *n*th power component, where *n* is the component index specified by DXGKARG_QUERYADAPTERINFO.pInputData in a call to DxgkDdiQueryAdapterInfo."
- 能力位为真时必须实现两个 DDI（`ns-d3dkmddi-_dxgk_drivercaps.md`）："If this member is set, the display miniport driver must implement the DxgkDdiSetPowerComponentFState and DxgkDdiPowerRuntimeControlRequest functions." [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_drivercaps]
- 能力位为真时 `MaxOverlayPlanes` 另有一句（同页）："If SupportRuntimePowerManagement is TRUE, the display miniport driver should set MaxOverlayPlanes to the maximum number of overlay planes that can be simultaneously displayed on a single output, including the primary surface, that it can support." 这一句说的是显示一侧的平面数（含主平面），本驱动的组件都是引擎，且 3.2 档已经总报一个平面，因此不改 `MaxOverlayPlanes`。
- MCDM 变体（`mcdm-implementation-guidelines.md`）："If the number of power components reported is greater than zero, the following DXGK_QUERYADAPTERINFOTYPE must be supported: DXGKQAITYPE_POWERCOMPONENTINFO"；`DXGKQAITYPE_POWERCOMPONENTPSTATEINFO` 列在同一页的 "The following DXGK_QUERYADAPTERINFOTYPE must not be supported" 之下。两个变体都照此实现：类型 7 按组件表回答，类型 9 不回答。 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/mcdm-implementation-guidelines]
- 类型 7 的入参在开发板上没有收到过：能力位为真之前系统不查询这组类型。入参的边界值按 `UINT` 在主机单测里逐值核对。

## DDI 与回调的规则

- `DxgkDdiSetPowerComponentFState` 的 IRQL 不高于 `DISPATCH`（`nc-d3dkmddi-dxgkddisetpowercomponentfstate.md`）："req.irql: <=DISPATCH_LEVEL"；同一页："This function can be called simultaneously from multiple execution threads. However, only one thread at a time can call this function to control a particular  component."，以及 "The operating system guarantees that this function follows the zero level synchronization mode"。
- 系统只在能力位为真时调它（同一页）："The operating system calls *DxgkDdiSetPowerComponentFState* only if the display miniport driver indicates support by setting DXGK_DRIVERCAPS.SupportRuntimePowerManagement to TRUE."。
- 完成回调（`nc-d3dkmddi-dxgkcb_completefstatetransition.md`）："When this member is set, the driver must call this function either synchronously or asynchronously. Conversely, if this member is not set, the driver should not call this function."；"If DXGK_POWER_COMPONENT_FLAGS.DriverCompletesFStateTransition has been set but the driver does not call this function, deadlocks might occur."。回调的 IRQL 不高于 `DISPATCH`，第一个参数是启动设备时取得的 `DeviceHandle`。
- 两个 DDI 是唯一能与 `DxgkDdiResetFromTimeout` 同时调用的入口（`thread-synchronization-and-tdr.md`）："*DxgkDdiResetFromTimeout* is called synchronously with any other KMD function, except for the runtime power management functions *DxgkDdiSetPowerComponentFState* and *DxgkDdiPowerRuntimeControlRequest*."。本驱动因此自己用"切换中"与 `Tdr.Active` 一对标志互斥，不靠 `CtlLock`。
- 控制请求（`nc-d3dkmddi-dxgkddipowerruntimecontrolrequest.md`）：IRQL 不高于 `DISPATCH`，可由多个线程同时调用；三个 GUID 的含义：`PREPARE_TO_START` "Used after the DirectX graphics kernel subsystem registers the device for runtime power management, but before the device is started."；`STARTED` "After this function has been called with this GUID, the display miniport driver can call any power runtime functions."；`STOPPED` "Used immediately before the DirectX graphics kernel subsystem unregisters the device for runtime power management. After this function has been called with this GUID, the display miniport driver should not call any power runtime functions."。GUID 的值在 `shared/d3dkmddi.h` 的 `DEFINE_GUID` 里（`PREPARE_TO_START` 为 `CBA549D4-CF3A-445C-9468-2383FD523116`、`STARTED` 为 `6C929C1D-7D76-4538-93AD-449DC9FDC239`、`STOPPED` 为 `0A9D9621-BC21-4DD4-A0FC-D976E428F738`）。
- 本驱动的视频组件不调用 `DxgkCbSetPowerComponentActive`/`Idle`；`Parameters\DisplayRtpm` 为 1 时，显示控制器的组件由[显示控制器电源组件](../../../display/topology/display-power/README.md)在点亮路径取活跃引用、两个口与目标 2 都关时放掉；适配器回 D0 的电源 IRP 里不取（设备回到 D0 之前组件激活不了，阻塞的激活与 D0 互相等待），回 D0 的点亮推到 IRP 返回之后的工作项。说明页的死锁提示（`nc-d3dkmddi-dxgkddisetpowercomponentfstate.md`）："To avoid a possible deadlock, do not call the DxgkCbSetPowerComponentActive function until this function has returned."。

## 谁判空闲

- 内核态提交时引擎的忙闲由 dxgkrnl 掌握（`user-mode-work-submission.md`）："In traditional kernel-mode work submission, *Dxgkrnl* is in charge of submitting new commands to the HWQueue and monitoring completion interrupts from KMD. For this reason, *Dxgkrnl* has a complete view of when an engine is active and idle." [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/user-mode-work-submission] 因此引擎组件的空闲由系统判，驱动不调 `DxgkCbSetPowerComponentActive` 与 `DxgkCbSetPowerComponentIdle`。
- 没有 PEP 的平台上系统多久下发一次 F1、是否下发，说明页没有写；`ns-d3dkmddi-_dxgk_power_component_flags.md` 的 `NoDebounce` 一项在页面上没有说明文字。开关为 2 的驱动自管在没有 F1 时仍能省电 [推断]。

## 能力位为假时

- 能力位为假时系统不查询类型 6、7，也不调运行时电源的 DDI；类型 7 落到未知类型，返回 `STATUS_NOT_SUPPORTED`，与没有运行时电源时逐笔相同。
- 开关为 0（缺省）与开关为 2（驱动自管、不报告）都落到这一支；开关为 0 时启动日志也不再写运行时电源的行。
