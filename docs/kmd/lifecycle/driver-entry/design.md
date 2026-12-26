# 驱动入口与 DDI 表的设计

本文件写 `DriverEntry` 的步骤顺序、表的四段划分、诊断包装与桩的行为，以及这些选择的理由。DDI 的清单见 [reference.md](reference.md)。

## 概述

`DriverEntry` 只做三件事：读开关、填表、交表。表是 `DRIVER_INITIALIZATION_DATA`，布局随 `DXGKDDI_INTERFACE_VERSION` 变；表里的每一项是一个函数指针，系统按表分发调用。驱动侧的实现分散在 `driver/` 的多个文件里，`driver/ddi.c` 只负责把名字对上、把日志加上。

三处编译期常量决定表的内容：`RKG_DDI_LEVEL`（级别）、`RKG_MCDM`（变体）、显示开关（运行期读一次）。级别与变体在编译期定，显示开关在 `DriverEntry` 开头读，交表之后不再变。

## KMD-LC-ENTRY-TABLE 挂表与版本声明

### 触发条件

系统加载 `.sys` 时调一次 `DriverEntry`。此后分发表归 dxgkrnl，本函数返回。

### 流程

| 步 | 做什么 | 为什么在这个位置 |
|---|---|---|
| 1 | `GpuLogInit(RegistryPath)`：存服务键路径、读 `LiveLog` | 后面每一步都可能失败，失败要能记日志；`StartDevice` 读 `Parameters` 也用这份路径 |
| 2 | `RkgEtwInit` 注册自己的 ETW provider | 注册要 PASSIVE，也要先有日志才能记失败。失败只写一行 `W`，驱动仍然加载 |
| 3 | `RkgDispWantedAtLoad`：读 `Parameters\GpuDisplay` 与启动项标记 `RKGPUDISPLAY` | 挂不挂显示 DDI 必须在交表之前定。`StartDevice` 不再改表，改开关要重载驱动 |
| 4 | `RkgHwSchReadSwitch`、`RkgNewDdiStubsReadSwitch`、`RkgFeatureReadSwitch` | 三个开关都决定表或特性回答，同样要在交表之前读 |
| 5 | 清零整张表，填 `Init.Version` | 清零让不挂的项成为 NULL；版本决定系统按哪个布局读表 |
| 6 | 挂 A 类 37 项与 B 类 13 项 | 普通变体全挂。只计算变体少挂三项：A 类的两个诊断报告 DDI 与 B 类的 `NotifyAcpiEvent` |
| 7 | 显示开关为真时挂显示 DDI：24 个无条件项，缺省另加 `SetTimingsFromVidPn` 与两个连接变化 DDI（共 27 项）；`GetPostCompositionCaps`、周期帧通知的两个 DDI 按各自开关挂 | 只有显示开关打开才挂，关闭时表与不开显示时逐项相同。只计算变体的显示开关恒为假，另不挂 `NotifyAcpiEvent`、`NotifyFocusPresent` 与两个诊断报告 DDI（MCDM 实现指南），见[构建变体的设计](../build-variants/design.md) |
| 8 | 不编 `RKG_MCDM` 时挂三个变体桩 | 非只计算适配器要求这三项非 NULL，缺则系统拒绝建渲染内核对象 |
| 9 | `Parameters\HwSch` 为 1 时挂硬件调度一族的 14 个 DDI，3.2 档另挂 `CollectDbgInfo2` | 这些入口要求系统先允许硬件调度，开关为 1 时才声明 |
| 10 | 按级别挂 2.9、3.0 与 3.2 的新槽位 | 槽位只在编译级别里存在。3.0 的 `SetAllocationBackingStore`、`CreateCpuEvent`、`DestroyCpuEvent` 已实现，级别够就挂；其余七个是记录桩，开关 `NewDdiStubs` 为 1 才挂 |
| 11 | `DxgkInitialize` | 交给系统后分发表由 dxgkrnl 接管，本函数返回 |
| 12 | 记首行日志，`GpuLogPersist` | 首行日志带级别名字、接口版本、变体与 ABI；`LiveLog` 打开时首次落盘 |

- `DxgkInitialize` 失败时注销 ETW provider：分发表没有建立，系统不会调 `Unload`。
- 首行日志的版本串来自 `GPU_DRIVER_VERSION`，ABI 号来自 `RKGPU_WDDM_ABI_VERSION`。

### 表的四段

| 段 | 项数 | 挂什么 |
|---|---|---|
| A 类 | 37（只计算变体 35） | 生命周期、中断、能力查询、分配、分页、提交、TDR、Escape、节点元数据、`CollectDiagnosticInfo`、诊断报告（只计算变体不挂） |
| B 类 | 13（只计算变体 12） | 子设备、标准分配、时钟校准、稳定电源状态、虚拟机数据、视频请求、ETW、接口查询、取消命令、ACPI 事件（只计算变体不挂） |
| 显示 | 27（`SetTimings` 写 0 时 24） | VidPn、扫描、翻页、光标、开机画面与蓝屏、监视器、多平面叠加 |
| 三个变体桩 | 3 | `SubmitCommand`、`ControlInterrupt`、`Present`，只在不编 `RKG_MCDM` 时挂 |
| 硬件调度 | 14（3.2 档 15） | 开关 `HwSch` 为 1 时挂；文档在[硬件调度](../../hw-scheduling/README.md) |
| 新级别记录桩 | 0、4、8 或 10 | 2.9、3.0 与 3.2 在表尾追加的槽位。27 档一个都不存在，29 档有四个，30、31 档有八个，32 档有十个。30～32 档的三个已实现槽位恒挂，其余开关 `NewDdiStubs` 为 1 才挂 |

- 表的计数表 `RKG_DDI_*` 只覆盖 A 类 34 项、B 类 13 项与显示 16 项，共 63 项。`CollectDiagnosticInfo`、两个诊断报告 DDI 与六个显示入口不在计数表里：那张表的长度是对用户态诊断 Escape 的接口，加项会改 ABI。
- B 类多数只返回一个固定码。挂上它们是为了进 DDI 计数与失败日志，不是因为有功能。
- 只计算变体不挂三个桩。系统为只计算适配器自填默认桩，并豁免 `ControlInterrupt` 与 `FlipOnVSyncMmIo`，见[只计算适配器的豁免](../../../external/dxgkrnl/adapter-startup.md#只计算适配器的豁免)。

### 不挂的项

- `QueryCurrentFence` 保持 NULL。KMT 版本不低于 2000 时系统豁免这一项。
- C 类其余项一律不挂。本驱动不提供 C 类对应的功能。
- 表清零之后再也没赋值的项一律为 NULL。系统对没挂的可选项用自己的缺省桩，容忍度各不相同，见[缺省桩与容忍性](../../../external/dxgkrnl/other.md#缺省桩与容忍性)。

## KMD-LC-ENTRY-WRAP 诊断包装

### 触发条件

系统按表调用某个入口。包装在原函数指针的位置，本体不变。

### 流程

1. 需要在本体改写之前取到的入参先存局部变量，例如 `hDevice`、`hContext` 与 `CreateDevice` 的 `Flags`。
2. 调本体，原样取得返回值。
3. 返回码不是成功时写一行 `ddi: <名字> -> 0x<状态码>`，然后原样返回。

- 名字取自 `RkgDdiNames`，与 `RKG_DDI_*` 下标一一对应。表里没有名字的下标输出 `?(下标)`。
- 包装不计数、不加锁、不分配。计数在本体入口里做。
- `StartDevice` 的包装另做一件事：本体成功之后调 `RkgDispIrqInit`，屏蔽并清 pending 后放行 VOP2 中断。失败只降级并记一行 `W`，不让 `StartDevice` 失败。
- `StopDevice` 的包装另做一件事：本体之前关 VOP2 场同步中断。显示上下文不存在时不访问寄存器。
- `SetPowerState` 的包装每次都记一行 `I`，带设备号、电源状态、动作与返回码。
- 返回 `VOID`、`SIZE_T`、`BOOLEAN` 的入口与 `QueryAdapterInfo` 不套包装：`Unload`、`ResetDevice`、`InterruptRoutine`、`DpcRoutine`、`SetRootPageTable`、`GetRootPageTableSize`、`SetStablePowerState`、`ControlEtwLogging`。`QueryAdapterInfo` 自己记日志。
- 三个变体桩与十个记录桩也不套包装：它们自己记日志或只计数。

## KMD-LC-ENTRY-STUB 桩

### 触发条件

系统调用一个本驱动没有实现的入口。缺省情况下这些槽位是 NULL，系统按"不支持"处理；挂上桩之后系统调到的是桩。

### 流程

| 桩 | 返回 | 记录 |
|---|---|---|
| `RkgDxgkSubmitCommandStub` | `STATUS_NOT_SUPPORTED` | 第一次写一行 `E`，带上下文、栅栏、标志与 DMA 区间 |
| `RkgDxgkControlInterruptStub` | 场同步类型且显示上下文存在时转给显示侧；其余 `STATUS_NOT_IMPLEMENTED` | 第一次写一行 `W` |
| `RkgDxgkPresentStub` | 翻转类呈现返回成功、不写 DMA；Blt 与颜色填充在应用上下文上返回不支持 | 第一次写一行，带呈现类别与矩形 |
| 2.9 的四个与 3.0 的 `CancelFlips` 共五个记录桩 | `STATUS_NOT_SUPPORTED` | PASSIVE 的第一次写一行原因与入参；设备中断级的只做一次原子加 |
| 3.2 的 `NotifyContextPriorityChange` | 成功 | 第一次写一行 `I`，带上下文与两个优先级 |
| 3.2 的 `ResetDisplayEngine` | `STATUS_NOT_SUPPORTED`（开关 `DisplayEngineReset` 为 0 时） | 第一次写一行 `W`，带入参标志与原因；为 1 时改挂实体，见[显示引擎复位](../../../display/topology/display-reset/README.md) |

- 桩只用于查明系统在哪个级别会调哪一项。`Present` 的翻转类返回成功是因为 `dwm` 的翻转帧经它进来，返回不支持会让系统停用显示源；呈现路径的完整规则见[内核侧呈现](../../../display/present/README.md)。
- 设备中断级的四项（`UpdateFlipQueueLog`、`CancelQueuedFlips`、`SetInterruptTargetPresentId`、`CancelFlips`）在桩里只做一次原子加。日志在设备中断级可能拿锁、访问分页内存，不能在桩里写。
- 记录桩的计数单独占一组 `Diag.NewDdi[]`，不并进 `Diag.Ddi[]`：后者的长度 64 是对用户态诊断 Escape 的接口，加项会改 ABI。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 接口版本用编译期常量，运行期不协商 | 表布局必须与系统读到的一致；不一致时系统按另一套布局解释同一个指针 | 运行期按系统版本改报值 | `[SDK: km/dispmprt.h:2690-2691]` |
| 级别由构建属性选，不写死一个版本 | 上板二分要同一份源码按级别各出一包；写死会改一处遗漏一处 | 每个级别维护一个分支 | 维护者决定 |
| 挂表前清零整表 | 漏挂的项是 NULL，不是未定义指针 | 逐项显式置 NULL | 代码 |
| 覆盖式诊断包装，不改本体 | 排障要看到每个入口的返回码；本体不动，行为不变 | 在各本体里加日志 | 代码 |
| 显示 DDI 按开关整段挂 | 关掉时表与不开显示时逐项相同，便于对比 | 始终挂显示 DDI，靠返回值降级 | 代码 |
| 三个桩只在显示变体挂 | 非只计算适配器要求这三项非 NULL，只计算变体由系统自填 | 两个变体都挂 | 维护者决定 |
| 新级别槽位缺省不挂，用开关换成记录桩 | 空槽位最接近"不支持"；开关让一次上板就能查出系统调不调这几项 | 缺省就挂返回 `STATUS_NOT_SUPPORTED` 的桩 | 代码 |
| 设备与上下文的簿记已拆入 `ddi_ctx.c`（原在 `ddi.c`） | 句柄就是驱动建的簿记对象，销毁要清残留上下文 | 另开文件放簿记 | 维护者决定（只搬代码、不改函数体） |
| 记录桩的计数单独一组 | `Diag.Ddi[]` 的长度是对用户态诊断 Escape 的接口，加项会改 ABI | 把十个槽位并进 `Diag.Ddi[]` | 代码 |
