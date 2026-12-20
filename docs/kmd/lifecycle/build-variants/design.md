# 构建变体的设计

本文件写为什么拆两个变体、同硬件 ID 怎么切换，以及 `RKG_MCDM` 改变了哪几条代码路径。

## 为什么拆成两个 INF

- 设备类写在 INF 里，是 INF 级的字段。两个变体的类不同，一个 INF 表达不了。
- 设备类决定系统怎么对待适配器：缺省枚举、类安装器、开机设备判定都按类分叉。这些规则见[适配器启动与显示能力查询](../../../external/dxgkrnl/adapter-startup.md)。
- 两个 INF 的服务名不同，两个包可以同时留在 DriverStore。同一个设备只有一个在运行。

## 同硬件 ID 的切换约束

- 两个 INF 报同一个硬件 ID `ACPI\RKCP3005`，区别在设备类与服务名。
- 系统不会自动挑对 INF。换变体必须显式强制换绑：`pnputil /add-driver <inf> /install`，设备仍停在另一个包上时再用 `UpdateDriverForPlugAndPlayDevicesW` 带 `INSTALLFLAG_FORCE` 绑一次（`tools\install-gpu.ps1` 的 `Install-DriverPackage`）。
- 普通变体的 `FeatureScore` 是 `0xD1`，只计算变体不写这个值。这个值只在同一个设备有多个匹配 INF 时参与排序；换变体不靠它，改由显式强制换绑完成，两者的做法互不影响。取值由 HLK 的 `Verify run from driver store support and file versioning` 定：只收 `0xD1`、`0xD0`、`0xCF`。
- 普通变体还有一条安装前提：全局开关 `DisableAutoAcpiPostDeivce` 要为 1。系统把 ACPI 总线上非 ComputeAccelerator 类的设备选成开机设备，只渲染适配器随即失败；这条开关只在 `AddDevice` 时读一次，写晚了照样失败。

## `RKG_MCDM` 改变的代码路径

| 位置 | `RKG_MCDM=1` 时 | 否则 |
|---|---|---|
| `DRIVERCAPS.MiscCaps.ComputeOnly` | 置 1 | 不置，改置 `FlipCaps.FlipOnVSyncMmIo` |
| `GetNodeMetadata` 的 `EngineType` | `DXGK_ENGINE_TYPE_OTHER` | `DXGK_ENGINE_TYPE_3D` |
| 三个变体桩 | 不编译、不挂 | 编译并挂 |
| 首行日志 | 变体说明写 `MCDM variant` | 不写 |
| 版本 IOCTL 的说明串 | 带 `MCDM` | 不带 |
| 版本资源的描述串 | `RK3588 GPU (MCDM compute-only)` | `RK3588 GPU` |
| 显示 DDI（显示段的 VidPn、扫描、光标、多平面叠加、Gamma 等）| 不挂：`RkgDispWantedAtLoad` 恒回假并写 `disp: MCDM variant: display DDIs are not provided`，`GpuDisplay` 开关与启动选项都不看 | 按 `GpuDisplay` 开关挂 |
| `DxgkDdiNotifyAcpiEvent` | 不挂 | 挂 |
| `DxgkDdiNotifyFocusPresent`（硬件调度打开时） | 不挂 | 挂 |
| 诊断报告的两个 DDI（`DxgkDdiQueryDiagnosticTypesSupport`、`DxgkDdiControlDiagnosticReporting`） | 两个都不挂 | 两个都挂 |
| 接口查询里的显示器 I2C 接口（两个 GUID） | 不提供：回 `STATUS_NOT_SUPPORTED`，第一次写一行 `W ddi: QueryInterface I2C {…}: … the compute-only variant has no display output and does not provide this interface` | 核对版本与大小后交出 |

- 只计算变体不挂的四类 DDI，依据是 MCDM 实现指南：`DxgkDdiControlDiagnosticReporting` 与前三类在 Prohibited functions 一节，`DxgkDdiQueryDiagnosticTypesSupport` 在只给 WDDM 1.x 驱动用的一节 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mcdm-implementation-guidelines.md:216-286]。
- 诊断报告的两个 DDI 必须同挂或同不挂：只挂一个时系统的适配器初始化失败。都不挂时系统填自带的缺省项，两个都不调。只计算适配器的初始化表里有这两项时，系统只各记一条内部记录，不拒绝启动。见[诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据)。
- 只计算变体没有显示输出，不建显示上下文，I2C 接口的两个收发入口没有可服务的显示器。
- 别的行为两变体相同。普通变体的显示 DDI 只由显示开关决定；挂上时启动日志 `ddi: display DDIs hooked (GpuDisplay=1, N entries …)` 的 N 按实际挂上的项数计：24 个无条件项，加 `SetTimingsFromVidPn`（`SetTimings` 非 0）、两个连接变化 DDI（`ConnChange` 非 0 且 `SetTimings` 挂着）、`GetPostCompositionCaps`（`PostComp` 为 1）与两个周期帧通知 DDI（`PeriodicFrame` 为 1）中挂上的。缺省 27 项；`SetTimings` 写 0 时 `SetTimingsFromVidPn` 与两个连接变化 DDI 一起不挂，共 24 项。
- `ComputeOnly` 只在系统把适配器识别为 WDDM 版本 2600 及以上时保留。低版本会被清掉，见[只计算适配器的豁免](../../../external/dxgkrnl/adapter-startup.md#只计算适配器的豁免)。

## 现在为什么两个变体都保留

- 显示侧补齐三个桩与开机设备开关之后，普通变体在开发板上能启动，常驻安装因此只装普通变体。
- 只计算变体是退路：显示侧出问题时改装它，D3D 与 Vulkan 的计算路径仍可用。
- 两个变体共用一份源码与一个工程，只靠编译开关分开。源码只有一份，两个变体不会漂移。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 一个工程加编译开关，不复制工程 | 源码只有一份，两个变体不会漂移 | 各建一个 `.vcxproj` | 代码 |
| 输出目录按变体分开 | 两个 `.sys` 要并存，不能互相覆盖 | 同一个输出目录，编完改名 | 代码 |
| 两个 INF 共用同一个硬件 ID | 同一个 ACPI 节点只有一个实例，靠显式换绑区分变体 | 加第二个 ACPI 节点或 `_UID` | 维护者决定 |
| 只计算变体不装 UMD | 这类适配器不进缺省枚举，D3D 运行时用不到 | 两个变体都装 | 维护者决定 |
| 普通变体安装前写 `DisableAutoAcpiPostDeivce` | 该值缺省时系统把本适配器选成开机设备，只渲染适配器随即失败 | 在 INF 里写这个值：卸载不删，`/w` 模式也不允许 | 开发板实测 |
| 换变体走显式强制换绑 | 两个 INF 的硬件 ID 相同，系统不会自动挑对 | 让系统按 FeatureScore 挑 | 维护者决定 |
| 常驻配置只装普通变体 | 常驻配置要在 GPU 上合成桌面 | 常驻配置也提供只计算变体 | 维护者决定 |
