# 接口版本的取值与切换

本文件写驱动声明的接口级别：五个级别各报什么值、怎么选、编译期核对哪几条、十个追加槽位、3.2 特性接口与系统侧查询、日志里怎么看。

## 五个级别

| 级别 | WDDM | 接口版本 | `WDDMVersion` | 名字 |
|---|---|---|---|---|
| 27 | 2.7 | `0xC004` | `0x2700` | `2.7` |
| 29 | 2.9 | `0xE003` | `0x2900` | `2.9` |
| 30 | 3.0 | `0xF003` | `0x3000` | `3.0` |
| 31 | 3.1 | `0x10004` | `0x3100` | `3.1` |
| 32 | 3.2 | `0x11007` | `0x3200` | `3.2` |

- 2.8 不提供，级别 28 与 2.8 的接口版本 `0xD001` 都不认。级别是 27、29、30、31、32 这五个数。
- `WDDMVersion` 取自 `DXGKDDI_WDDMv2_7` 到 `DXGKDDI_WDDMv3_2` 五个枚举值。
- 不认识的级别在编译期就停：`driver/ddilevel.h` 报 `#error`。

## 怎么选级别

| 入口 | 写法 | 缺省 |
|---|---|---|
| `tools\build.ps1` | `pwsh -NoProfile -File tools\build.ps1 -DdiLevel 32` | `30` |
| 直接编工程 | `/p:RkgDdiLevel=32` | `30` |
| 单独编一个文件 | 不传，取 `driver/ddilevel.h` 的缺省 | `27` |

- 缺省是 30，不是 32：32 档下 dwm 改走 DDisplay 输出路径；开发板已验证 32 档开机能出桌面，见 [testing.md](testing.md) 的验证记录。详见 [design.md](design.md#缺省级别为什么是%2030)。
- `tools\build.ps1` 只认五个值，其它值在脚本开头就停。
- 工程把级别展开成两个编译宏：`DXGKDDI_INTERFACE_VERSION`（头文件据此选布局）与 `RKG_DDI_LEVEL`（`driver/ddilevel.h` 据此选值）。
- 级别不在五档里时，`RkgCheckDdiLevel` 目标在编译前报错，不编出版本不明的驱动。
- 改了级别要重编驱动、重新生成驱动包；运行期不协商。

## 编译期检查

| 检查 | 值 |
|---|---|
| `Init.Version` 等于当前级别的接口版本 | 五档各一条 |
| `DRIVER_INITIALIZATION_DATA` 的大小 | 2.7 `1232`、2.9 `1264`、3.0 `1296`、3.1 `1376`、3.2 `1544` |
| 该档新增槽位的起点 | 2.9 的 `SetFlipQueueLogBuffer` 在 `1232`、3.0 的 `SetAllocationBackingStore` 在 `1264`、3.1 的 `CreateNativeFence` 在 `1296`、3.2 的 `CreateMemoryBasis` 在 `1376` |
| 已有槽位的偏移不变 | `SubmitCommand` `208`、`CollectDiagnosticInfo` `1208`、`ControlInterrupt3` `1224`，五档相同 |
| `DRIVERCAPS` 的大小 | 2.7 `584`；2.9 起 `592`（末尾加 `MaxHwQueuedFlips` 与 `HwQueuedFlipCaps`） |
| `DRIVERCAPS.WDDMVersion` 的偏移 | 五档都是 `336` |
| `PHYSICALADAPTERCAPS` 与 `QUERYSEGMENT4` 的输出 | `32`、`40`、`96` 字节，五档相同 |

- 后四档只在初始化表末尾追加槽位，已有的项一个偏移都不动。
- 头文件改了上面任一条，构建就编不过。这时要按同一份头文件重新量出取值再改，不要估一个数填上。

## 2.9、3.0 与 3.2 追加的槽位

2.9 在 `DRIVER_INITIALIZATION_DATA` 末尾加四项，3.0 再加四项，3.2 再加两项。三个 3.0 槽位已有真实现，级别够就恒挂；其余七个槽位在开关后面：缺省不挂，系统看到的是 NULL，等于声明不支持。其中五个翻转队列槽位在开关 `Parameters\HwFlipQueue` 为 1 时挂实体。

| 级别 | 槽位 | 最高 IRQL | 本驱动的处理 |
|---|---|---|---|
| 2.9 | `DxgkDdiSetFlipQueueLogBuffer` | PASSIVE | 开关 `HwFlipQueue` = 1 时挂实体；否则记录桩：第一次写原因，之后只计数 |
| 2.9 | `DxgkDdiUpdateFlipQueueLog` | 设备中断级 | 开关 `HwFlipQueue` = 1 时挂实体；否则记录桩：只计数 |
| 2.9 | `DxgkDdiCancelQueuedFlips` | 设备中断级 | 开关 `HwFlipQueue` = 1 时挂实体；否则记录桩：只计数 |
| 2.9 | `DxgkDdiSetInterruptTargetPresentId` | 设备中断级 | 开关 `HwFlipQueue` = 1 时挂实体；否则记录桩：只计数 |
| 3.0 | `DxgkDdiSetAllocationBackingStore` | PASSIVE | 已实现（`driver/bstor.c`）：恒挂，见[与内核共享后备存储](../../memory/shared-backing-store/README.md) |
| 3.0 | `DxgkDdiCreateCpuEvent` | PASSIVE | 已实现（`driver/cpuev.c`）：恒挂，见[内核态 CPU 事件](../../uapi/cpu-event/README.md) |
| 3.0 | `DxgkDdiDestroyCpuEvent` | PASSIVE | 已实现（`driver/cpuev.c`）：恒挂，见[内核态 CPU 事件](../../uapi/cpu-event/README.md) |
| 3.0 | `DxgkDdiCancelFlips` | 设备中断级 | 开关 `HwFlipQueue` = 1 时挂实体；否则记录桩：只计数 |
| 3.2 | `DxgkDdiNotifyContextPriorityChange` | PASSIVE | 记录桩：记录上下文与两个优先级，返回成功 |
| 3.2 | `DxgkDdiResetDisplayEngine` | PASSIVE | 记录桩：写原因与入参，返回 `STATUS_NOT_SUPPORTED`；开关 `DisplayEngineReset` 为 1 且显示 DDI 已挂时改挂实体（`RkgDispResetDisplayEngine`，见[显示引擎复位](../../../display/topology/display-reset/README.md)） |

- 三个已实现的槽位在系统没有打开对应特性时返回 `STATUS_NOT_SUPPORTED` 并写原因，参数不合格时返回 `STATUS_INVALID_PARAMETER`；特性打开后按各自的契约工作。
- 2.9 的四项与 3.0 的 `CancelFlips` 在开关 `Parameters\HwFlipQueue` 为 1 时挂实体（[硬件翻转队列](../../../display/scanout/hw-flip-queue/README.md)）：为 1 时 `DriverEntry` 在记录桩之后覆盖同一批槽位，并写一行挂表行。否则这五项返回 `STATUS_NOT_SUPPORTED`：它们属于一个驱动缺省不声明的特性，挂上它们只为查明系统在哪个级别会调哪一项。
- 3.2 的两项按系统语义处理：`NotifyContextPriorityChange` 通知的是非硬件调度上下文的优先级变化，本驱动的软件调度不用这个值，只记录；`ResetDisplayEngine` 在开关 `DisplayEngineReset` 为 0 时是记录桩，返回不支持；为 1 时挂实体，做一次显示引擎复位。
- 设备中断级的四项在桩里只做一次原子加。不写日志、不拿锁、不访问分页内存；调用次数只在 `ddi counts` 行看得出来。
- 十个槽位在两个变体都按同一个判定挂：它们不属于只计算适配器豁免的那三项。
- 挂哪几个由级别与开关一起定：槽位存在要求编译级别不低于引入它的级别；已实现的三个 3.0 槽位（`SetAllocationBackingStore`、`CreateCpuEvent`、`DestroyCpuEvent`）不看 `NewDdiStubs`，其余新槽位仍要开关等于 1 才挂记录桩；五个翻转队列槽位在 `HwFlipQueue` = 1 时改挂实体，不看 `NewDdiStubs`。判定是纯函数 `RkgDdiNewSlotExists`、`RkgDdiNewSlotHooked` 与 `RkgHwfqCalcHook`，与主机单测共用一份。
- 编译级别低于引入级别时，头文件里没有这个字段，挂表的那一段也用 `#if` 去掉，27 档与 2.9 档都编得出来。
- 每个槽位一个计数，进 `Dev->Diag.NewDdi[]`。`stop device` 的 `ddi counts` 行按槽位名打出来，例如 `SetFlipQueueLogBuffer=3`。这一组不并进 `RKG_DDI_*`：那张表的长度是对用户态诊断 Escape 的接口。
- `DxgkDdiControlInterrupt3` 仍不挂。没有它时 `DRIVERCAPS.MiscCaps.IndependentVidPnVSyncControl` 必须为 0，否则系统让适配器初始化失败。

## 开关 `NewDdiStubs`

| 项 | 值 |
|---|---|
| 位置 | 服务键 `Parameters\NewDdiStubs`，`REG_DWORD` |
| 取值 | 0 = 不挂（缺省）；1 = 挂上编译级别里已有的记录桩 |
| 其它值 | 按 0 处理，写一行 `W` 说明取值 |
| 何时读 | `DriverEntry`，在 `DxgkInitialize` 之前，与 `HwSch`、`GpuDisplay` 同一个位置 |
| 生效时机 | 驱动加载时；改后要重载驱动 |
| 日志 | 开关为 1 时一行 `I`：级别名字与挂上几个（十分之几）；为 0 时不记 |

- 开关只影响挂表与计数，不置任何能力位、不改任何返回码：没挂时系统按缺省桩处理，挂上时返回 `STATUS_NOT_SUPPORTED`。

## 3.2 特性接口

系统在驱动加载后、`StartDevice` 之前调 `DxgkDdiQueryInterface`，`InterfaceType` 是 `GUID_WDDM_INTERFACE_FEATURE`。开发板实测系统先要 2 版（56 字节）、再要 1 版（48 字节），两次都在 `StartDevice` 之前。

驱动交出 `DXGKDDI_FEATURE_INTERFACE` 的 1 版：

| 字段 | 填什么 |
|---|---|
| `Size` | 48（本结构在 64 位上的大小） |
| `Version` | 1 |
| `Context` | 适配器上下文（`AddDevice` 交出的指针） |
| `InterfaceReference` / `InterfaceDereference` | 空操作函数 |
| `QueryFeatureSupport` / `QueryFeatureInterface` | `driver/feature.c` 的两个实现 |

回答规则：

| 情形 | 返回码 | 日志 |
|---|---|---|
| `GUID_WDDM_INTERFACE_FEATURE`，版本 1，缓冲不小于 48 字节 | 成功，交出函数表 | 第一次一行 `I`，带上下文与两个开关 |
| 同一个 GUID，版本不是 1 | `STATUS_NOT_SUPPORTED` | 第一次一行 `W`：请求的版本与大小、只支持 1 版 |
| 同一个 GUID，版本 1，缓冲为 NULL 或小于 48 字节 | `STATUS_BUFFER_TOO_SMALL` | 第一次一行 `W`：缓冲地址与大小 |
| 其它 GUID | `STATUS_NOT_SUPPORTED` | 不写新日志 |

`QueryFeatureSupport` 与 `QueryFeatureInterface` 的回答：

| 情形 | `QueryFeatureSupport` | `QueryFeatureInterface` |
|---|---|---|
| 特性号不在表里 | `STATUS_INVALID_PARAMETER`（先清出参） | `STATUS_UNSUCCESSFUL` |
| 表里但不报支持 | 成功，两位为 0、版本 0～0 | `STATUS_UNSUCCESSFUL` |
| 报支持、版本 1 | 成功，两位为 1、版本 1～1 | 成功，`InterfaceSize` = 0 |
| 报支持、版本不是 1 | 不适用 | `STATUS_UNSUCCESSFUL` |

- 特性号：驱动类特性的 0～5 与 31～37 共 13 个，数值等于 `DXGK_DRIVER_FEATURE_*`；系统类特性的号在高 4 位，保留号与系统类都不在表里。
- 报支持的特性：`HWSCH`（0）要求开关 `Parameters\HwSch` 等于 1；`NATIVE_FENCE`（37）要求开关 `Parameters\FeatureProbe` 的位 0 为 1；`HWFLIPQUEUE`（1）要求开关 `Parameters\HwFlipQueue` 为 1 且本模块就绪（`RKG_HWFQ_READY`）；`KMD_SIGNAL_CPU_EVENT`（3）与 `SHARE_BACKING_STORE_WITH_KMD`（5）是驱动已实现的特性，不看开关、恒报支持（版本 1～1，`SupportedByDriver` 与 `SupportedOnCurrentConfig` 都为 1）。其余 8 个不报。
- 报支持时 `SupportedOnCurrentConfig` 同时为真，最小与最大版本都是 1。表里没有实验特性；实验特性只在 `AllowExperimental` 为真时报支持。
- `QueryFeatureInterface` 的入参没有 `AllowExperimental`，查询时按允许处理。
- 特性接口只在编译级别 32 档编入。2.7～3.1 档的 `QueryInterface` 只对名表里由本驱动交出的接口交出接口（I2C 两版、被动散热与显示诊断接口 `{962639F3-…}`），其余 GUID 返回 `STATUS_NOT_SUPPORTED`；32 档另交出特性接口。

## 3.0 新增的项与本驱动的处理

| 项 | 本驱动的处理 |
|---|---|
| 初始化表 4 个槽位：`SetAllocationBackingStore`、`CreateCpuEvent`、`DestroyCpuEvent`、`CancelFlips` | 前三个已实现：30、31、32 档恒挂，不看 `NewDdiStubs`（`SetAllocationBackingStore` 见[与内核共享后备存储](../../memory/shared-backing-store/README.md)，两个 CPU 事件的槽见[内核态 CPU 事件](../../uapi/cpu-event/README.md)）。`CancelFlips` 缺省不挂，开关 `NewDdiStubs` 为 1 时挂记录桩。级别不低于 3.0 且开关 `Parameters\HwFlipQueue` 为 1 时，硬件翻转队列的五个槽位（设日志缓冲、更新日志、取消队列中的翻页、设中断目标、`CancelFlips`）挂实体；同一级别下，`NewDdiStubs` 的记录桩只在 `HwFlipQueue` 为 0 时出现。开发板实测现包 3.0 档挂桩后四个都没被调 |
| `DXGK_DRIVERCAPS.MiscCaps.DisplayableSupport` | 显示打开、`vop_mmu` 就绪（光圈段可用）且开关 `Displayable` 非 0 时报 1，否则 0（取值见[适配器能力报告](../adapter-caps/reference.md)） |
| `DXGK_DISPLAY_DRIVERCAPS_EXTENSION.SupportUsb4Targets` | 0（类型 16 整个回 0） |
| `DXGK_ALLOCATIONINFO.Flags2` | 私有数据带 `RKG_ALLOC_PRIV_F_SHARE_KMD` 且判定通过时置 `0x1`（`ShareBackingStoreWithKmd`），其余位 0；不带这一位的分配不写，保持 0 |
| `DXGK_SETVIDPNSOURCEADDRESS_OUTPUT_FLAGS` 的三个 `HwFlipQueueDrain*` 位 | 声明硬件翻转队列后按 `0x2`、`0x6` 置 `HwFlipQueueDrainNeeded`、`HwFlipQueueDrainAllPlanes`；`PrePresentNeeded` 与 `HwFlipQueueDrainAllSources` 恒 0 |
| 连接变化的 USB4 字段、`DXGKARGCB_SIGNALEVENT.CpuEventObject` | 不用（本驱动不报连接变化，不由内核驱动唤醒 CPU 事件） |
| 查询类型 | 3.0 没有新增类型：34、35 属于 2.9，36 起属于 3.1、3.2。47 号 `64BITONLYCAPS` 不带级别条件，2.9 同样查询、同样返回不支持，桌面正常 |
| 回调 | `dispmprt.h` 的 3.0 段只有上面 4 个槽位，没有新回调 |
| 特性号 `HWFLIPQUEUE`（1）、`KMD_SIGNAL_CPU_EVENT`（3）、`SHARE_BACKING_STORE_WITH_KMD`（5） | 1 号在开关 `Parameters\HwFlipQueue` 为 1 且模块就绪时报支持（版本 1～1，当前配置支持），否则与其余行一样不支持；3、5 两号在特性表里恒报支持（版本 1～1）。`StartDevice` 对 3、5 各向系统查询一次允不允许打开，结果存 `GPU_DEVICE` 的 `CpuEv.OsEnabled`、`Bstor.OsEnabled`，能力位 `RKGPU_CAP_KMD_CPU_EVENT`、`RKGPU_CAP_SHARE_BACKING_STORE` 按它置；2.7 档没有这些槽位，不查询、两位恒 0。特性接口只读 `DriverEntry` 记下的三个开关（`HwSch`、`FeatureProbe`、`HwFlipQueue`）；1 号另看常量 `RKG_HWFQ_READY` |
| 用户态查询 `KMTQAITYPE_WDDM_3_0_CAPS`（77） | 由系统按上面两项合成：`DisplayableSupported` 随 `MiscCaps.DisplayableSupport` 报；两个翻转队列字段取系统的翻转队列状态，声明硬件翻转队列后为支持 |

- 系统按版本分支的三处与本驱动的关系：接口版本大于 `0xF000` 时系统才拷 3.0 的三个槽位，不小于 `0xF003` 才拷 `CancelFlips`；`WDDMVersion` 不小于 `0x3000` 时 `Flags2` 必须小于 `0x40`；低于 `0x3000` 时系统清掉驱动报的 `SupportUsb4Targets`。这三处里，槽位只在 30、31、32 档挂（`SetAllocationBackingStore` 已实现），`Flags2` 只有带新位的分配为 `0x1`，`SupportUsb4Targets` 恒 0。

## 系统侧的特性查询

3.2 档的 `StartDevice` 获得回调表之后取系统一侧的特性接口：`Size` 为 48 字节、`Version` 为 `DXGK_FEATURE_INTERFACE_VERSION_1`，用 `DxgkCbQueryServices(DeviceHandle, DxgkServicesFeature, &Interface)` 取。之后用它的 `IsFeatureEnabled(DeviceHandle, &Args)` 查询，结果在 `DXGK_ISFEATUREENABLED_RESULT` 的 `Enabled`、`Version`、`KnownFeature`、`SupportedByDriver`、`SupportedOnCurrentConfig` 五个字段。

| 编译级别 | 用的接口 | 系统答复 | 日志里的路 |
|---|---|---|---|
| 32，且取接口成功 | `DXGK_FEATURE_INTERFACE.IsFeatureEnabled` | 上面五个字段 | `iface` |
| 32 取接口失败，或 29、30、31 | `DxgkCbQueryFeatureSupport`，`DriverSupportState` 传 2 | `DXGKARGCB_QUERYFEATURESUPPORT.Enabled` | `qfs` |
| 27 | `DxgkCbIsFeatureEnabled` | `DXGKARGCB_ISFEATUREENABLED.Enabled` | `ife` |

- 每次查询写一行固定格式：`feature: <特性名> os enabled <0|1> ver <v> known <0|1> drv <0|1> cfg <0|1> via <iface|qfs|ife>`。不允许或调用失败时再写一行原因；同一原因只写第一次。
- `iface` 一路的四项取自系统结果；`qfs` 按 `DriverSupportState` 传 2 询问，`drv` 报 1、`ver` 报 1；`ife` 没有支持级别，`drv` 取本驱动特性表的值、`ver` 报 0。两种退回路的 `known` 都报 1，因为查询的都是本驱动表里的特性。
- 取不到系统接口时写一行 `W`，带 `DxgkCbQueryServices` 的返回码、接口版本与大小。
- `qfs` 的 `DriverSupportState` 固定传 2。开关 `HwSch` 为 3 只询问、不声明支持，但这一路会把"稳定支持"告诉系统；系统若因此打开硬件调度而驱动没有挂队列 DDI，适配器可能无法启动。这个开关只用于排查 [推断]。

## 开关 `FeatureProbe`

| 项 | 值 |
|---|---|
| 位置 | 服务键 `Parameters\FeatureProbe`，`REG_DWORD` |
| 取值 | 0 = 只按 `HwSch` 报 `HWSCH`（缺省）；1 = 再多报 `NATIVE_FENCE` 支持 |
| 其它值 | 按 0 处理，写一行 `W` 说明取值 |
| 何时读 | `DriverEntry`，在 `DxgkInitialize` 之前，与 `HwSch`、`NewDdiStubs` 同一个位置 |
| 生效时机 | 驱动加载时；改后要重载驱动 |
| 日志 | 写 1 时一行 `I`；写 0 或不写时没有这一行 |

- 开关只改特性表与查询日志：不置任何能力位、不挂任何 DDI。
- 它只在本驱动一侧声明"我实现了这个特性"。系统是否打开仍由系统决定：位 0 为 1 时，`StartDevice` 用系统侧查询入口查询一次 `NATIVE_FENCE`，日志是 `feature: NATIVE_FENCE os enabled <0|1> … via <路>`。

## 启动与特性日志

| 行 | 级别 | 含义 |
|---|---|---|
| `rk3588gpu <版本> loaded (WDDM <名字> interface 0x<接口版本> <display\|render-only>[, MCDM variant], ABI <n>): DxgkInitialize 0x<状态码>` | 成功 `I`，失败 `E` | 表已交出。`WDDM` 后面是级别名字，`interface` 后面是声明的接口版本。`interface` 版本之后一项写这次加载是否挂接显示 DDI：挂接时写 `display`，不挂接时写 `render-only` |
| `add device: PDO <指针> -> adapter <指针> (rk3588gpu <版本>, WDDM <名字>)` | `I` | 适配器对象已建。级别名字取自 `RkgDdiLevelName(RKG_DDI_LEVEL)` |
| `start device: rk3588gpu <版本> (WDDM <名字>, driver interface version 0x<接口版本>), LUID …, dxgkrnl interface version 0x<系统版本> size <字节数>, HwState <状态>` | `I` | 同一次启动里驱动声明的级别与系统传进来的 dxgkrnl 接口版本并排 |
| `feature: <特性名> os enabled <0\|1> ver <v> known <0\|1> drv <0\|1> cfg <0\|1> via <iface\|qfs\|ife>` | `I` | 系统侧的一次特性查询。`via` 写明走的是哪条路 |
| `feature: <特性名> not enabled: <原因>` | 查询失败 `W`，系统不允许 `I` | 同一原因只写第一次 |
| `wddm3: kmd cpu event <on\|off>, share backing store <on\|off>` | `I` | `StartDevice` 对 `KMD_SIGNAL_CPU_EVENT`（3）、`SHARE_BACKING_STORE_WITH_KMD`（5）各向系统查询一次之后的汇总。2.7 档不查询这两个特性，两项都是 `off` |
| `ddi: QueryInterface feature interface version 1 (<n> bytes) handed out: context <指针>, HwSch <0\|1>, FeatureProbe 0x<值>` | `I` | 3.2 档交出特性接口，每次加载一行 |
| `ddi: QueryInterface feature interface: version <v> size <n> requested -> STATUS_NOT_SUPPORTED (…)` | `W` | 系统要的版本不是 1 |
| `feature: QueryFeatureSupport <名字> (id <号>) allow experimental <0\|1> -> supported / not supported (…)` | `I` | 每个特性第一次被查询时一行。不报支持时括号里写原因 |
| `feature: QueryFeatureInterface <名字> (id <号>) version <v> -> success / STATUS_UNSUCCESSFUL (…)` | `I` / `W` | 特性第一次被查询某个版本时一行。成功时 `InterfaceSize` 为 0 |
| `ddi: CreateContext refused: device <指针> rt context <指针> Flags 0x<值> has TestContext=1: …` | `W` | 内核建上下文标志 `DXGK_CREATECONTEXTFLAGS.TestContext` 被拒绝。这个位自接口 3.2 起才有，这一行只在 3.2 档出现；3.0 档收到 `0x20` 位时该位属 `Reserved`，驱动按普通上下文建成，`CreateContext device` 行的 `flags` 带 `0x20`。同一原因只写第一次 |
| `pg operation <号> (<名字>) #<次数>: not expected (logged, treated as no-op)` | 前 4 次 `W`，之后 `D` | 未知分页操作按空操作完成，日志带操作号与名字 |

- `kmtsmoke -TestContext` 建一个 `Flags.TestContext = 1` 的上下文，期望按驱动版本分两种：3.2 档触发上面的拒绝行；3.0 档建成普通上下文并能销毁。之后工具再建一个普通上下文核对设备仍可用。系统不替驱动拒绝这个标志，把它放进内核结构的 `0x20` 位交给驱动（开发板实测：3.0 档收到 `flags 0x24`）。判据见[接口版本的测试](testing.md)的"`TestContext` 的处理"一节。
- 开发板上系统交给 `StartDevice` 的 dxgkrnl 接口版本是 `0x11007`、结构 480 字节，比驱动声明的高时系统按驱动声明的版本行事。开发板实测。
- `StartDevice` 之前两个能力位都是 0：`rk3588gpu_uapi.h` 的 `RKGPU_CAP_KMD_CPU_EVENT`（bit 6）与 `RKGPU_CAP_SHARE_BACKING_STORE`（bit 7）只在对应的 `OsEnabled` 为 1 时置，`VERSION` 的 `caps` 按它们填。
- 回归脚本按 `WDDM <名字>` 核对装上的是哪一档：`run-stage2-t4b.ps1` 的 `T4b-W` 拿 `loaded` 行与 `start device:` 行对 `-ExpectWddm`（缺省 `3.0`，与 `tools\build.ps1`、工程文件一致）。名字取 `RkgDdiLevelName`，不认识的级别返回 `?`。
