# 驱动入口与 DDI 表的接口说明

本文件是 DDI 表的索引：每个 DDI 挂在哪个函数上、由哪个模块实现、写在哪份文档。行为不在这里写。

## 接口版本

| 项 | 值 |
|---|---|
| 表里的版本字段 | `Init.Version`，取编译期的 `DXGKDDI_INTERFACE_VERSION` |
| 级别与版本值 | 27 = `0xC004`（2.7）、29 = `0xE003`、30 = `0xF003`、31 = `0x10004`、32 = `0x11007`；2.8 不提供 |
| 编译期检查 | 每档一条 `C_ASSERT(DXGKDDI_INTERFACE_VERSION == 本档值)`，加初始化表大小与该档新增槽位的起点；另有两条锁住已有槽位的偏移 |
| 初始化表大小 | 2.7 `1232`、2.9 `1264`、3.0 `1296`、3.1 `1376`、3.2 `1544` 字节 |
| 该档新增槽位的起点 | 2.9 的 `SetFlipQueueLogBuffer` 在 `1232`、3.0 的 `SetAllocationBackingStore` 在 `1264`、3.1 的 `CreateNativeFence` 在 `1296`、3.2 的 `CreateMemoryBasis` 在 `1376` |
| 已有槽位的偏移 | `SubmitCommand` `208`、`CollectDiagnosticInfo` `1208`、`ControlInterrupt3` `1224`，五档相同 |
| 定义来源 | `driver/rk3588gpu.vcxproj` 的属性 `RkgDdiLevel` 展开成 `DXGKDDI_INTERFACE_VERSION` 与 `RKG_DDI_LEVEL`；`driver/ddilevel.h` 在缺这两个宏时按级别回退，供单独编译一个文件时用 |
| 生效时机 | 驱动加载时一次 |

- 级别与取值对照的完整说明见[接口版本升级与特性接口](../ddi-upgrade/reference.md)。

## A 类（37 项）

| DDI 表字段 | 挂的函数 | 实现文件 | 文档 |
|---|---|---|---|
| `DxgkDdiAddDevice` | `RkgLogAddDevice` | `device.c` | [启动、停止与撤销](../start-stop/README.md) |
| `DxgkDdiStartDevice` | `RkgLogStartDevice` | `device.c` | [启动、停止与撤销](../start-stop/README.md) |
| `DxgkDdiStopDevice` | `RkgLogStopDevice` | `device.c` | [启动、停止与撤销](../start-stop/README.md) |
| `DxgkDdiRemoveDevice` | `RkgLogRemoveDevice` | `device.c` | [启动、停止与撤销](../start-stop/README.md) |
| `DxgkDdiUnload` | `RkgDxgkUnload`（不套包装） | `device.c` | [启动、停止与撤销](../start-stop/README.md) |
| `DxgkDdiResetDevice` | `RkgDxgkResetDevice`（不套包装） | `device.c` | [启动、停止与撤销](../start-stop/README.md) |
| `DxgkDdiSetPowerState` | `RkgLogSetPowerState` | `device.c` | [设备电源状态](../../power/device-power-states/README.md) |
| `DxgkDdiInterruptRoutine` | `RkgDxgkInterruptRoutine`（不套包装） | `hw.c` | [中断与 DPC](../../hw-access/interrupts/README.md) |
| `DxgkDdiDpcRoutine` | `RkgDxgkDpcRoutine`（不套包装） | `hw.c` | [中断与 DPC](../../hw-access/interrupts/README.md) |
| `DxgkDdiQueryAdapterInfo` | `RkgDxgkQueryAdapterInfo`（自己记日志） | `qai.c` | [适配器能力报告](../adapter-caps/README.md) |
| `DxgkDdiCreateProcess` | `RkgLogCreateProcess` | `paging.c` | [进程地址空间](../../memory/process-vm/README.md) |
| `DxgkDdiDestroyProcess` | `RkgLogDestroyProcess` | `ddi.c`（前半在 `paging.c` 的 `RkgPgDestroyBegin`） | [进程地址空间](../../memory/process-vm/README.md) |
| `DxgkDdiCreateDevice` | `RkgLogCreateDevice` | `ddi.c` | [上下文与任务组](../../scheduling/contexts/README.md) |
| `DxgkDdiDestroyDevice` | `RkgLogDestroyDevice` | `ddi.c` | [上下文与任务组](../../scheduling/contexts/README.md) |
| `DxgkDdiCreateContext` | `RkgLogCreateContext` | `ddi.c` | [上下文与任务组](../../scheduling/contexts/README.md) |
| `DxgkDdiDestroyContext` | `RkgLogDestroyContext` | `ddi.c` | [上下文与任务组](../../scheduling/contexts/README.md) |
| `DxgkDdiSubmitCommandVirtual` | `RkgLogSubmitCommandVirtual` | `ddi.c` | [调度与提交](../../scheduling/README.md) |
| `DxgkDdiPreemptCommand` | `RkgLogPreemptCommand` | `ddi.c` | [抢占](../../scheduling/preemption/README.md) |
| `DxgkDdiCreateAllocation` | `RkgLogCreateAllocation` | `alloc.c` | [分配与共享](../../memory/allocations/README.md) |
| `DxgkDdiDestroyAllocation` | `RkgLogDestroyAllocation` | `alloc.c` | [分配与共享](../../memory/allocations/README.md) |
| `DxgkDdiDescribeAllocation` | `RkgLogDescribeAllocation` | `alloc.c` | [分配与共享](../../memory/allocations/README.md) |
| `DxgkDdiOpenAllocation` | `RkgLogOpenAllocation` | `alloc.c` | [分配与共享](../../memory/allocations/README.md) |
| `DxgkDdiCloseAllocation` | `RkgLogCloseAllocation` | `alloc.c` | [分配与共享](../../memory/allocations/README.md) |
| `DxgkDdiBuildPagingBuffer` | `RkgLogBuildPagingBuffer` | `paging.c` | [GPU 页表与分页操作](../../memory/page-tables/README.md) |
| `DxgkDdiSetRootPageTable` | `RkgDxgkSetRootPageTable`（不套包装） | `paging.c` | [GPU 页表与分页操作](../../memory/page-tables/README.md) |
| `DxgkDdiGetRootPageTableSize` | `RkgDxgkGetRootPageTableSize`（不套包装） | `paging.c` | [GPU 页表与分页操作](../../memory/page-tables/README.md) |
| `DxgkDdiResetFromTimeout` | `RkgLogResetFromTimeout` | `ddi.c` | [TDR 复位与重启](../../recovery/tdr/README.md) |
| `DxgkDdiRestartFromTimeout` | `RkgLogRestartFromTimeout` | `ddi.c` | [TDR 复位与重启](../../recovery/tdr/README.md) |
| `DxgkDdiCollectDbgInfo` | `RkgLogCollectDbgInfo` | `ddi.c` | [复位诊断信息](../../recovery/reset-diagnostics/README.md) |
| `DxgkDdiCollectDiagnosticInfo` | `RkgLogCollectDiagnosticInfo` | `device.c` | [ETW 事件与诊断报告](../../diagnostics/etw/README.md) |
| `DxgkDdiQueryDiagnosticTypesSupport`（只计算变体不挂） | `RkgDxgkQueryDiagnosticTypesSupport`（不套包装） | `diagrep.c` | [诊断报告](../../diagnostics/diag-report/README.md) |
| `DxgkDdiControlDiagnosticReporting`（只计算变体不挂） | `RkgDxgkControlDiagnosticReporting`（不套包装） | `diagrep.c` | [诊断报告](../../diagnostics/diag-report/README.md) |
| `DxgkDdiQueryDependentEngineGroup` | `RkgLogQueryDependentEngineGroup` | `ddi.c` | [TDR 复位与重启](../../recovery/tdr/README.md) |
| `DxgkDdiQueryEngineStatus` | `RkgLogQueryEngineStatus` | `ddi.c` | [TDR 复位与重启](../../recovery/tdr/README.md) |
| `DxgkDdiResetEngine` | `RkgLogResetEngine` | `ddi.c` | [单引擎复位](../../recovery/engine-reset/README.md) |
| `DxgkDdiEscape` | `RkgLogEscape` | `escape.c` | [用户态接口](../../uapi/README.md) |
| `DxgkDdiGetNodeMetadata` | `RkgLogGetNodeMetadata` | `ddi.c` | [适配器能力报告](../adapter-caps/README.md) |

## B 类（13 项）

B 类多数只返回一个固定码。挂上它们是为了进 DDI 计数与失败日志。

| DDI 表字段 | 挂的函数 | 实现文件 | 文档 |
|---|---|---|---|
| `DxgkDdiQueryChildRelations` | `RkgLogQueryChildRelations` | `ddi.c` | [子设备与连接状态](../../../display/topology/child-devices/README.md) |
| `DxgkDdiQueryChildStatus` | `RkgLogQueryChildStatus` | `ddi.c` | [子设备与连接状态](../../../display/topology/child-devices/README.md) |
| `DxgkDdiQueryDeviceDescriptor` | `RkgLogQueryDeviceDescriptor` | `ddi.c` | [子设备与连接状态](../../../display/topology/child-devices/README.md) |
| `DxgkDdiGetStandardAllocationDriverData` | `RkgLogGetStandardAllocationDriverData` | `alloc.c` | [标准分配](../../memory/standard-allocations/README.md) |
| `DxgkDdiCalibrateGpuClock` | `RkgLogCalibrateGpuClock` | `ddi.c` | [性能数据与时钟校准](../../diagnostics/perf-data/README.md) |
| `DxgkDdiFormatHistoryBuffer` | `RkgLogFormatHistoryBuffer` | `ddi.c` | [性能数据与时钟校准](../../diagnostics/perf-data/README.md) |
| `DxgkDdiSetStablePowerState` | `RkgDxgkSetStablePowerState`（不套包装） | `ddi_misc.c` | [运行频率](../../power/clock-rate/README.md) |
| `DxgkDdiSetVirtualMachineData` | `RkgLogSetVirtualMachineData` | `ddi.c` | [虚拟化](../../../virtualization/kmd-pv/caps/README.md) |
| `DxgkDdiDispatchIoRequest` | `RkgLogDispatchIoRequest` | `ddi.c` | [显示输出](../../../display/README.md) |
| `DxgkDdiControlEtwLogging` | `RkgDxgkControlEtwLogging`（不套包装） | `ddi_misc.c` | [ETW 事件与诊断报告](../../diagnostics/etw/README.md) |
| `DxgkDdiQueryInterface` | `RkgLogQueryInterface` | `ddi.c` | [接口版本升级与特性接口](../ddi-upgrade/README.md)、[受保护内容](../../../display/protected/README.md) |
| `DxgkDdiCancelCommand` | `RkgLogCancelCommand` | `ddi.c` | [调度与提交](../../scheduling/README.md) |
| `DxgkDdiNotifyAcpiEvent`（只计算变体不挂） | `RkgLogNotifyAcpiEvent` | `ddi.c` | [GPU 电源管理](../../power/README.md) |

## 显示 DDI（缺省 27 项，显示开关打开才挂；24 个无条件项加缺省挂上的 `DxgkDdiSetTimingsFromVidPn` 与两个连接变化 DDI。`SetTimings` 写 0 时 `DxgkDdiSetTimingsFromVidPn` 与两个连接变化 DDI 都不挂，共 24 项）

实现在 `driver/dispout_*.c`，各 DDI 的归属写在显示输出的对应小模块。

| DDI 表字段 | 文档 |
|---|---|
| `DxgkDdiIsSupportedVidPn` | [VidPn 与模式枚举](../../../display/topology/vidpn/README.md) |
| `DxgkDdiEnumVidPnCofuncModality` | [VidPn 与模式枚举](../../../display/topology/vidpn/README.md) |
| `DxgkDdiRecommendFunctionalVidPn` | [VidPn 与模式枚举](../../../display/topology/vidpn/README.md) |
| `DxgkDdiSetVidPnSourceVisibility` | [翻页](../../../display/scanout/flip/README.md) |
| `DxgkDdiCommitVidPn` | [模式设置](../../../display/topology/mode-set/README.md) |
| `DxgkDdiUpdateActiveVidPnPresentPath` | [屏幕旋转](../../../display/topology/rotation/README.md) |
| `DxgkDdiQueryVidPnHWCapability` | [VidPn 与模式枚举](../../../display/topology/vidpn/README.md) |
| `DxgkDdiRecommendMonitorModes` | [EDID 读取与解析](../../../display/monitors/edid/README.md) |
| `DxgkDdiSetVidPnSourceAddress` | [翻页](../../../display/scanout/flip/README.md) |
| `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay` | [多平面叠加](../../../display/mpo/plane-flip/README.md) |
| `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3` | [多平面叠加](../../../display/mpo/plane-flip/README.md) |
| `DxgkDdiGetScanLine` | [扫描行查询](../../../display/scanout/scanline/README.md) |
| `DxgkDdiSetPointerPosition` | [硬件光标](../../../display/scanout/cursor/README.md) |
| `DxgkDdiSetPointerShape` | [硬件光标](../../../display/scanout/cursor/README.md) |
| `DxgkDdiSystemDisplayEnable` | [接管开机画面](../../../display/boot-bugcheck/boot-takeover/README.md) |
| `DxgkDdiSystemDisplayWrite` | [蓝屏画面](../../../display/boot-bugcheck/bugcheck-screen/README.md) |
| `DxgkDdiStopDeviceAndReleasePostDisplayOwnership` | [停机交回](../../../display/boot-bugcheck/stop-handback/README.md) |
| `DxgkDdiGetChildContainerId` | [显示器容器 ID](../../../display/monitors/container-id/README.md) |
| `DxgkDdiUpdateMonitorLinkInfo` | [显示器管理](../../../display/monitors/README.md) |
| `DxgkDdiControlModeBehavior` | [HDR10 信令](../../../display/hdr/hdr10-signaling/README.md) |
| `DxgkDdiSetTargetGamma` | [Gamma 斜坡接口](../../../display/color/gamma-ramp/README.md) |
| `DxgkDdiGetMultiPlaneOverlayCaps` | [能力与配置核对](../../../display/mpo/caps-check/README.md) |
| `DxgkDdiCheckMultiPlaneOverlaySupport3` | [能力与配置核对](../../../display/mpo/caps-check/README.md) |
| `DxgkDdiSetTimingsFromVidPn` | [时序提交新接口](../../../display/topology/set-timings/README.md) |

- `SetTargetGamma` 随显示段一起挂。系统只在 `DRIVERCAPS.ColorTransformCaps` 的 `Gamma_Rgb256x3x16` 与 `Gamma_Dxgi1` 两位置位后才送斜坡；这两位的条件是显示开着、Gamma 窗口已映射、`Parameters\GammaLut` 不为 0。
- `SetTimingsFromVidPn` 在 `Parameters\SetTimings` 的取值非 0 时挂（与 `GpuDisplay` 同处读，缺省 1；注册表写 0 时不挂）。挂上后系统在判定成立时只调它，不再调 `CommitVidPn`；入口复用 `CommitVidPn` 的本体，不进 DDI 计数。
- `RKG_DDI_*` 只列 16 个显示项。`SetVidPnSourceAddressWithMultiPlaneOverlay`、`SetVidPnSourceAddressWithMultiPlaneOverlay3`、`UpdateMonitorLinkInfo`、`ControlModeBehavior`、`SetTargetGamma`、`GetMultiPlaneOverlayCaps`、`CheckMultiPlaneOverlaySupport3` 与 `SetTimingsFromVidPn` 不进 DDI 计数，`RkgDdiNames` 里也没有它们的名字。
- `ControlModeBehavior` 属于 WDDM 2.1 的槽位块：两级构建（`RkgDdiLevel` 30 = `0xF003`、32 = `0x11007`）都登记，不加条件编译。

## 硬件调度（开关 `HwSch` = 1 时挂）

| DDI 表字段 | 挂的函数 |
|---|---|
| `DxgkDdiCreateHwContext`、`DxgkDdiDestroyHwContext` | `RkgDxgkCreateHwContext`、`RkgDxgkDestroyHwContext` |
| `DxgkDdiCreateHwQueue`、`DxgkDdiDestroyHwQueue` | `RkgDxgkCreateHwQueue`、`RkgDxgkDestroyHwQueue` |
| `DxgkDdiSubmitCommandToHwQueue` | `RkgDxgkSubmitCommandToHwQueue` |
| `DxgkDdiSetupPriorityBands`、`DxgkDdiNotifyFocusPresent`、`DxgkDdiSetContextSchedulingProperties` | `RkgDxgkSetupPriorityBands`、`RkgDxgkNotifyFocusPresent`、`RkgDxgkSetContextSchedulingProperties` |
| `DxgkDdiSuspendContext`、`DxgkDdiResumeContext` | `RkgDxgkSuspendContext`、`RkgDxgkResumeContext` |
| `DxgkDdiResetHwEngine`、`DxgkDdiResumeHwEngine` | `RkgDxgkResetHwEngine`、`RkgDxgkResumeHwEngine` |
| `DxgkDdiSignalMonitoredFence` | `RkgDxgkSignalMonitoredFence` |
| `DxgkDdiSetSchedulingLogBuffer` | `RkgDxgkSetSchedulingLogBuffer` |
| `DxgkDdiCollectDbgInfo2`（3.2 档） | `RkgDxgkCollectDbgInfo2` |

- 这组入口的计数在 `Diag.HwDdi[]`，名字与判定在 `driver/hwq_calc.c`。行为见[硬件调度](../../hw-scheduling/README.md)。

## 三个变体桩（不编 `RKG_MCDM` 时挂）

| DDI 表字段 | 挂的函数 | 系统的要求 |
|---|---|---|
| `DxgkDdiSubmitCommand` | `RkgDxgkSubmitCommandStub` | 非只计算适配器要求非 NULL，见[渲染 DDI 必须齐](../../../external/dxgkrnl/adapter-startup.md#渲染%20DDI%20必须齐) |
| `DxgkDdiControlInterrupt` | `RkgDxgkControlInterruptStub` | 同上；只计算适配器豁免这一项 |
| `DxgkDdiPresent` | `RkgDxgkPresentStub` | 同上。翻转类呈现的返回码与计数归[flip 类 Present](../../../display/present/flip-present/README.md) |

## 2.9、3.0 与 3.2 追加的槽位（三个已实现的槽位级别够就挂，其余开关 `NewDdiStubs` 打开才挂）

| DDI 表字段 | 级别 | 挂的函数 | 做什么 |
|---|---|---|---|
| `DxgkDdiSetFlipQueueLogBuffer` | 2.9 | `RkgNewDdiSetFlipQueueLogBuffer` | 计数；第一次写 `W` 带源、层、条目数与缓冲地址 |
| `DxgkDdiUpdateFlipQueueLog` | 2.9 | `RkgNewDdiUpdateFlipQueueLog` | 只计数 |
| `DxgkDdiCancelQueuedFlips` | 2.9 | `RkgNewDdiCancelQueuedFlips` | 只计数 |
| `DxgkDdiSetInterruptTargetPresentId` | 2.9 | `RkgNewDdiSetInterruptTargetPresentId` | 只计数 |
| `DxgkDdiSetAllocationBackingStore` | 3.0 | `RkgDxgkSetAllocationBackingStore`（`driver/bstor.c`） | 已实现，30、31、32 档恒挂；规则见[与内核共享后备存储](../../memory/shared-backing-store/reference.md) |
| `DxgkDdiCreateCpuEvent` | 3.0 | `RkgDxgkCreateCpuEvent`（`driver/cpuev.c`） | 已实现，30、31、32 档恒挂；规则见[内核态 CPU 事件](../../uapi/cpu-event/reference.md) |
| `DxgkDdiDestroyCpuEvent` | 3.0 | `RkgDxgkDestroyCpuEvent`（`driver/cpuev.c`） | 已实现，30、31、32 档恒挂；规则见[内核态 CPU 事件](../../uapi/cpu-event/reference.md) |
| `DxgkDdiCancelFlips` | 3.0 | `RkgNewDdiCancelFlips` | 只计数 |
| `DxgkDdiNotifyContextPriorityChange` | 3.2 | `RkgNewDdiNotifyContextPriorityChange` | 计数；第一次写 `I` 带上下文与两个优先级；返回成功 |
| `DxgkDdiResetDisplayEngine` | 3.2 | `RkgNewDdiResetDisplayEngine`（开关 `DisplayEngineReset` 为 0 时；为 1 时是 `RkgDispResetDisplayEngine`） | 计数；第一次写 `W` 带入参标志与原因；返回不支持。实体做一次显示引擎复位 |

- 三个已实现的槽位不看开关 `NewDdiStubs`：系统没有打开对应特性时返回 `STATUS_NOT_SUPPORTED` 并写原因，参数不合格时返回 `STATUS_INVALID_PARAMETER`。
- 2.9 的四个桩与 3.0 的 `CancelFlips` 一律返回 `STATUS_NOT_SUPPORTED`。它们属于一个本驱动没声明的特性：硬件翻转队列。
- 3.2 的两项按系统语义处理：优先级通知只记录、返回成功；显示引擎复位在开关 `DisplayEngineReset` 为 0 时写原因并返回不支持，为 1 时挂实体。
- 十个槽位（含三个已实现的槽位）的调用次数都在 `Dev->Diag.NewDdi[]`，下标是 `RKG_DDI_NEWSLOT`。`stop device` 的 `diag: stop device: ddi counts:` 行把非零项按槽位名接在原有 DDI 计数后面，例如 `SetFlipQueueLogBuffer=3 UpdateFlipQueueLog=1`。
- 开关为 0 时 30、31、32 档只挂三个已实现的槽位，其余七项为 `NULL`；27 档与 29 档十项全为 `NULL`。

## 开关

| 开关 | 取值 | 缺省 | 在哪读 | 生效时机 |
|---|---|---|---|---|
| `RkgDdiLevel`（编译期属性） | `27`、`29`、`30`、`31`、`32`；`tools\build.ps1 -DdiLevel` 透传 | `tools\build.ps1` 与工程文件都是 `30` | `driver/rk3588gpu.vcxproj` | 编译时；改后要重新生成驱动包 |
| `Parameters\NewDdiStubs` | `REG_DWORD`；0 = 只挂三个已实现的 3.0 槽位，其余新槽位为 `NULL`；1 = 其余新槽位另挂记录桩；其它值按 0 处理并写原因 | 0 | `driver/ddi.c` 的 `RkgNewDdiStubsReadSwitch` | 驱动加载时读一次；改后要重载驱动 |
| `HwSch` | `REG_DWORD`；0 = 不声明，1 = 声明并询问系统，2 = 一次性打开（读到后把 0 写回持久状态键，这一次加载按 1 处理），3 = 只询问不声明；其它值按 0 处理并写原因。先读持久状态键、没有再读 `Parameters` | 0 | `driver/feature.c` 的 `RkgHwSchReadSwitch` | 驱动加载时读一次；改后要重载驱动 |
| `Parameters\FeatureProbe` | `REG_DWORD`；0 = 特性表只按 `HwSch` 报 `HWSCH`，1 = 额外声明 `NATIVE_FENCE` 支持并在 `StartDevice` 查询一次系统；其它值按 0 处理并写原因 | 0 | `driver/feature.c` | 驱动加载时读一次；改后要重载驱动 |
| `Parameters\GpuDisplay` | `REG_DWORD`，非 0 = 挂显示 DDI | 1 | `driver/dispout_core.c` | 驱动加载时读一次；改后要重载驱动 |
| `Parameters\SetTimings` | `REG_DWORD`，非 0 = 显示段挂 `DxgkDdiSetTimingsFromVidPn`，0 = 不挂 | 1 | `driver/dispout_core.c` | 驱动加载时读一次（与 `GpuDisplay` 同处）；改后要重载驱动 |
| 启动项标记 `RKGPUDISPLAY` | 出现在本次开机的 `SystemStartOptions` 里即按 1 走 | 无 | `driver/dispout_core.c` | 只管这次开机 |
| `RKG_MCDM`（编译期） | `/p:RkgMcdm=1` 时定义为 1 | 不定义 | `driver/rk3588gpu.vcxproj` | 编译时 |

- 显示开关的效果与日志见[显示源与 DDI 挂接](../../../display/topology/sources-ddi/README.md)；本表只记它决定挂表。
- 变体的其余差别见[构建变体](../build-variants/reference.md)。

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `rk3588gpu <版本> loaded (WDDM <名字> interface 0x<接口版本> <display\|render-only>[, MCDM variant], ABI <n>): DxgkInitialize 0x<状态码>` | 成功 `I`，失败 `E` | 表已交出。`WDDM` 后面是编译级别（2.7 / 2.9 / 3.0 / 3.1 / 3.2），`interface` 后面是声明的接口版本，`tools\build.ps1` 缺省的 30 档是 `0xf003`。`interface` 版本之后一项写这次加载是否挂接显示 DDI：挂接时写 `display`，不挂接时写 `render-only`。状态码非 0 时系统没有接管分发 |
| `ddi: switch 1 from Parameters\NewDdiStubs: the remaining new slots are hooked as recording stubs; the implemented slots are not affected by this switch (WDDM <名字>, <n> of 10; …)` | `I` | 记录桩已挂。`<n>` 是这个级别挂上的槽位数（含三个已实现的槽位）：27 档 0、29 档 4、30 与 31 档 8、32 档 10。开关为 0 时没有这一行 |
| `ddi: switch <值> from Parameters\NewDdiStubs is not 0 or 1 -> treated as 0 (…)` | `W` | 开关写了其它数值，按 0 处理 |
| `ddi: display DDIs hooked (GpuDisplay=1, <n> entries; reload the driver after changing the switch)` | `I` | 显示段已挂。`<n>` 按实际挂上的项数：24 个无条件项，加挂上的 `SetTimingsFromVidPn`、两个连接变化 DDI、`GetPostCompositionCaps` 与两个周期帧通知 DDI。缺省 27 项，`SetTimings` 写 0 时 24 项 |
| `ddi: hardware scheduling DDIs hooked (HwSch=1: …)` | `I` | 硬件调度一族已挂 |
| `ddi: <名字> -> 0x<状态码>` | `W` | 某个 A/B 类入口返回失败。名字表见 `RkgDdiNames` |
| `diag: stop device: ddi counts: … <槽位名>=<次数>` | `I` | 记录桩与硬件调度入口的调用次数接在原有 DDI 计数后面，只输出非零项 |
| `ddi: SubmitCommand #<n> … -> STATUS_NOT_SUPPORTED (only SubmitCommandVirtual)` | `E` | 变体桩被调，第一次一行 |
| `ddi: ControlInterrupt #<n> type <t> enable <n> -> STATUS_NOT_IMPLEMENTED (…)` | `W` | 变体桩被调，第一次一行 |
| `ddi: Present #<n> … -> STATUS_NOT_SUPPORTED (…)` 或 `… -> STATUS_SUCCESS (no DMA written; …)` | `W` 或 `I` | 变体桩被调，第一次一行，按呈现类别给返回码 |
| `ddi: <名字> … -> STATUS_NOT_SUPPORTED (…)` | 不支持 `W`，通知 `I` | PASSIVE 的记录桩第一次被调。写出入参里的对象与字段，之后只计数 |

- 首行日志的版本串来自 `GPU_DRIVER_VERSION`，ABI 号来自 `RKGPU_WDDM_ABI_VERSION`。
- 级别名字取自 `RkgDdiLevelName(RKG_DDI_LEVEL)`，不认识的级别返回 `?`。
- 同一次启动里 `start device:` 行也输出级别名字，旁边是系统传进来的 dxgkrnl 接口版本。
- 失败那一行在包装里记。本体返回成功时不留这一行。
