# 接口版本升级与特性接口的设计

本文件写级别怎么落到三个消费点、级别决定的四处行为、3.2 特性接口的回答规则与系统侧查询的退回链。取值与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 概述

级别是一个编译期数字：27、29、30、31、32。它只出现在 `driver/ddilevel.h` 的一张表里，三个消费点都从这张表取值：初始化表的版本字段、两处 `WDDMVersion`、日志里的名字。按级别分叉的判定也写成纯函数，与主机单测共用同一份代码。

3.2 档另有两块：驱动回答系统对特性接口的询问，以及驱动反向查询系统允不允许打开某个特性。两块都由纯函数决定，`driver/feature.c` 只负责调 WDK 回调、写日志。

## KMD-LC-UPG-LEVEL 级别与按级别的取值

### 触发条件

级别在编译时由构建属性定：`tools\build.ps1 -DdiLevel` 透传成 `/p:RkgDdiLevel`，工程文件把它展开成 `DXGKDDI_INTERFACE_VERSION` 与 `RKG_DDI_LEVEL` 两个宏。单独编译一个文件时没有这两个宏，`driver/ddilevel.h` 按缺省级别 27 回退。

### 流程

| 消费点 | 取值 | 代码 |
|---|---|---|
| 初始化表的版本字段 | `Init.Version = DXGKDDI_INTERFACE_VERSION` | `driver/ddi.c` 的 `DriverEntry` |
| `DRIVERCAPS.WDDMVersion` | `RkgDdiLevelWddmVersion(RKG_DDI_LEVEL)` | `driver/qai.c` 的 `RkgQaiDriverCaps` |
| `WDDMDEVICECAPS.WDDMVersion` | 同上 | `driver/qai.c` 的 `RkgQaiWddmDeviceCaps` |
| 日志里的级别名 | `RkgDdiLevelName(RKG_DDI_LEVEL)`，不认识的级别返回 `?` | `driver/ddi.c`、`driver/device.c` |
| 表尾槽位是否存在 | `RkgDdiNewSlotExists` | 见下一节 |
| 34～46 的回答方式 | `RkgQaiAnswerInfo` | 见[适配器能力报告](../adapter-caps/reference.md#2.6%202.9～3.2%20的新类型%2034～46) |
| 用户态主表面报不报 `CpuVisible` | `RkgDdiLevelAllocCpuVisible` | `driver/alloc.c` 的建分配 |
| 适配器能力报不报多平面叠加 | `RkgDispCalcMpoDriverCaps`：3.2 档起不论开关 `Mpo` 都报 `SupportMultiPlaneOverlay`，叠加池不够两个平面时只报桌面一个平面 | `driver/qai.c` 的 `RkgQaiDriverCaps`；规则见[多平面叠加的能力与核对](../../../display/mpo/caps-check/README.md) |

编译期用 `C_ASSERT` 锁住三件事：每档的接口版本值、初始化表大小、该档新增槽位的起点；另锁两个已有槽位的偏移（`SubmitCommand` 208、`CollectDiagnosticInfo` 1208），2.7 档另锁 `ControlInterrupt3` 1224。头文件一改就编不过。

### 用户态主表面的 `CpuVisible`

当级别对应的 `WDDMVersion` 不小于 `0x3000`、分配带 `F_SCANOUT`、原值为 1、且读/写段集合里没有光圈段时，上报给系统的 `CpuVisible` 改为 0，第一次改报时内核日志写一行原因。

- 为什么可以不报：主表面只由 GPU 渲染、由显示控制器扫描、由内核态位块传输按物理地址读写，用不到 CPU 映射。不报 `CpuVisible` 时，"CPU 可见的分配必须含光圈段"这条检查不适用；集合不含光圈段，"光圈段里的分配必须报 `CpuVisible`"那条也不适用。
- 不改的分配：CDD 的标准主表面带系统内部的 Primary 位，本就豁免；测试分配 `F_SCANOUT_TEST` 要用 Lock2 写样式，必须 CPU 可见；其余分配的段集合含第 1 段（光圈段），不受这条规则约束。
- 2.7、2.9 档不进入这个函数，行为与不开这条规则时相同。
- 副作用：用户态驱动仍把主表面记作 CPU 可见。它对主表面只走 GPU 拷贝；只有 CPU 拷贝的退路（打开 `cpucopy` 开关，或格式不能走 GPU 拷贝）会映射失败并写日志 [推断]。

### 缺省级别为什么是 30

- 30 档报 `0xF003`，`WDDMVersion` 为 `0x3000`。`tools\build.ps1` 与工程文件的缺省都是 30，与开发板上生成驱动包用的级别一致。
- 32 档下 dwm 改走 DDisplay 输出路径：建 D3D11 功能等级 11_0 以上的设备，先核对单平面，再经第 3 版多平面入口翻页。开发板上 32 档早先黑屏（dwm 不送帧），现在开机出桌面、第 3 版翻页正常，见 [testing.md 的验证记录](testing.md#验证记录)。缺省仍是 30：32 档还没有跑完整的显示与图形回归，切换缺省级别另行决定。判读步骤见 [testing.md](testing.md#级别%2032%20的显示路径)。
- 2.9 档的 `WDDMVersion` 是 `0x2900`，系统不要求 3.0 档的显示路径，也不做 3.0 起的分配检查。

## KMD-LC-UPG-SLOT 新级别槽位与记录桩

### 触发条件

2.9、3.0 与 3.2 在 `DRIVER_INITIALIZATION_DATA` 末尾追加槽位。槽位是否存在由编译级别定；挂不挂由开关 `Parameters\NewDdiStubs` 定。硬件翻转队列的五个槽位另由开关 `Parameters\HwFlipQueue` 定。

### 流程

1. `DriverEntry` 调 `RkgNewDdiStubsReadSwitch` 读开关：只有 1 算打开，其它数值按 0 处理并写一行 `W`。
2. 按编译级别用 `#if` 包住三组挂表：2.9 起四项、3.0 起四项、3.2 两项。
3. 每一项用 `RkgDdiNewSlotHooked(级别, 开关, 槽位)` 判：已实现的 3.0 槽位（`SetAllocationBackingStore` 等）不看 `NewDdiStubs`，编译级别里有这个槽位就挂；其余新槽位仍要开关等于 1 且编译级别里有这个槽位才挂记录桩。
4. 挂上之后，系统调到的是记录桩：计数、按需写一次原因。
5. 2.9 的四项与 3.0 的 `CancelFlips` 另由开关 `Parameters\HwFlipQueue` 决定：为 1 且级别不低于 3.0 时，`DriverEntry` 在记录桩之后把同一批槽位覆盖成实体（`driver/dispout_hwfq.c`），并写一行挂表行；否则保持记录桩。

- 缺省不挂时槽位是 NULL，系统按"不支持"处理，与挂一个返回 `STATUS_NOT_SUPPORTED` 的桩在功能上等价。
- 缺省不挂的代价是查不出系统究竟在哪个级别调哪一项。开关让一次上板就能知道系统有没有访问这些入口，不必先改代码。
- 2.9 的四项与 3.0 的 `CancelFlips` 在开关 `Parameters\HwFlipQueue` 为 1 时挂实体（[硬件翻转队列](../../../display/scanout/hw-flip-queue/README.md)）；否则是记录桩，返回 `STATUS_NOT_SUPPORTED`：它们属于一个驱动缺省不声明的特性。3.0 的另外三项（`SetAllocationBackingStore`、`CreateCpuEvent`、`DestroyCpuEvent`）已有真实现，级别够就恒挂，不在桩的范围内。
- 3.2 的 `NotifyContextPriorityChange` 记录上下文与两个优先级后返回成功：系统只是通知，不需要驱动拒绝。`ResetDisplayEngine` 在开关 `DisplayEngineReset` 为 0 时写原因并返回不支持；为 1 且显示 DDI 已挂时改挂实体，见[显示引擎复位](../../../display/topology/display-reset/README.md)（`DSP-TOP-RST`）。
- 设备中断级的四项在桩里只做一次原子加：日志在设备中断级可能拿锁、访问分页内存，不能在桩里写。
- 计数单独占一组 `Diag.NewDdi[]`，不并进 `Diag.Ddi[]`：后者的长度 64 是对用户态诊断 Escape 的接口，加项会改 ABI。
- 3.1 追加的十个槽位与 3.2 追加的其余十九项都不挂，也不在开关范围内。`DxgkDdiControlInterrupt3` 仍不挂：没有它时 `DRIVERCAPS.MiscCaps.IndependentVidPnVSyncControl` 必须为 0。

## KMD-LC-UPG-FEAT 特性表与两个查询

### 触发条件

系统在驱动加载之后、`StartDevice` 之前调 `DxgkDdiQueryInterface`，`InterfaceType` 是 `GUID_WDDM_INTERFACE_FEATURE`。开发板实测系统先要 2 版（56 字节），再要 1 版（48 字节），两次都在 `StartDevice` 之前。

### 流程

1. 版本不是 1 时返回 `STATUS_NOT_SUPPORTED`，第一次写一行原因，带请求的版本与大小。
2. 版本是 1 但缓冲为 NULL 或小于 48 字节时返回 `STATUS_BUFFER_TOO_SMALL`，第一次写一行原因。
3. 版本是 1 且缓冲够大时清零结构，填 `Size`、`Version`、`Context`、两个引用函数与两个查询函数，第一次写一行 `I`。
4. `QueryFeatureSupport` 与 `QueryFeatureInterface` 按纯函数的特性表回答。

- 只答 1 版：头文件只有 1 版的结构，没有 2 版。按 1 版的布局解释 2 版请求会把函数指针填到系统不认识的位置。
- `Context` 填 `AddDevice` 交出的适配器指针。`AddDevice` 在 `StartDevice` 之前就被调用，系统提前来要接口时这个指针有效。查询只读 `DriverEntry` 记下的三个开关，不读引擎、不访问寄存器、不分配、不拿锁。
- 特性表有 13 行：驱动类特性的 0～5 与 31～37。系统类特性的号在高 4 位，保留号不在表里；两类都不回答。
- 五行会报支持：`HWSCH`（0）要求开关 `Parameters\HwSch` 等于 1，`NATIVE_FENCE`（37）要求开关 `Parameters\FeatureProbe` 的位 0 为 1；`KMD_SIGNAL_CPU_EVENT`（3）与 `SHARE_BACKING_STORE_WITH_KMD`（5）是驱动已实现的特性，不看开关、恒报支持（版本 1～1）。`HWFLIPQUEUE`（1）另要求开关 `Parameters\HwFlipQueue` 等于 1 且本模块就绪（`dispout_hwfq.h` 的 `RKG_HWFQ_READY`）；未就绪时不报支持，回答与其余 8 行相同。
- 其余 8 行回答不支持、版本 0～0。
- 报支持时最小与最大版本都是 1，`SupportedOnCurrentConfig` 同时为真。
- 表里没有实验特性。规则仍按头文件实现：实验特性只在 `AllowExperimental` 为真时报支持。
- 两个查询的出参先清成不支持再按表填：系统会复用同一块入出参数，残留上一次的回答会让它误判。
- `QueryFeatureInterface` 的入参没有 `AllowExperimental`，查询时按允许处理。
- 本驱动没有给任何特性提供接口，成功时 `InterfaceSize` 为 0。
- 特性接口只在编译级别 32 档编入。2.7～3.1 档的 `QueryInterface` 对任何 GUID 都返回 `STATUS_NOT_SUPPORTED`。

## KMD-LC-UPG-OSQ 系统侧特性查询

### 触发条件

`StartDevice` 获得回调表之后取一次系统特性接口；之后每次查询特性（硬件调度握手、`NATIVE_FENCE` 探查、开关 `HwFlipQueue` 为 1 且硬件调度生效时的 `HWFLIPQUEUE` 查询，以及 3.0 档起的 `KMD_SIGNAL_CPU_EVENT`、`SHARE_BACKING_STORE_WITH_KMD` 两次查询）都经过这个入口。

### 流程

| 顺序 | 条件 | 用的接口 | 系统答复的字段 |
|---|---|---|---|
| 1 | 编译级别 32，且 `DxgkCbQueryServices(DxgkServicesFeature)` 成功 | `DXGK_FEATURE_INTERFACE.IsFeatureEnabled` | `Enabled`、`Version`、`KnownFeature`、`SupportedByDriver`、`SupportedOnCurrentConfig` |
| 2 | 没有系统接口，编译级别 29～32 | `DxgkCbQueryFeatureSupport`，`DriverSupportState` 传 2 | `Enabled` |
| 3 | 编译级别 27 | `DxgkCbIsFeatureEnabled` | `Enabled` |

- 系统接口在 `StartDevice` 获得回调表之后取一次，`Size` 为 48、`Version` 为 1。取失败只写一行原因，之后每次查询按表选路。
- 选路与答复整理是纯函数 `RkgFeatureRoute`、`RkgFeatureProbe`，不引用 WDK 头。主机单测 `H40` 按三条路乘"允许、不允许、调用失败"逐格核对。
- 调用失败时系统答复不可信，`OsEnabled` 与四项都按 0 处理。硬件调度的判定据此走"查询失败"这一支，不会写成"系统不允许"。
- `iface` 一路的四项取自系统结果；`qfs` 一路按 `DriverSupportState = 2` 询问，`drv` 与 `ver` 都报 1；`ife` 一路没有支持级别，`drv` 取本驱动特性表的值、`ver` 报 0。两种退回路的 `known` 都报 1，因为问的都是本驱动表里的特性。
- 每次查询写一行固定格式，带 `via` 路名。不允许或调用失败时再写一行原因，同一原因只写第一次。
- `qfs` 一路的 `DriverSupportState` 固定传 2。开关 `HwSch` 为 3 时驱动只询问、不声明支持，但这一路会把"稳定支持"告诉系统；系统若因此打开硬件调度而驱动没有挂队列 DDI，适配器可能无法启动。这个开关只用于排查 [推断]。
- `FeatureProbe` 的位 0 为 1 时，`StartDevice` 用同一个入口问一次 `NATIVE_FENCE`。开关只改特性表与查询日志：不置任何能力位、不挂任何 DDI。
- 开关 `HwFlipQueue` 为 1 且硬件调度已生效时，`StartDevice` 在握手之后用同一个入口查询一次 `HWFLIPQUEUE`，结果存 `GPU_DEVICE` 的 `Hwfq.OsAllows`；开关为 0 或硬件调度未生效时不查询，开关为 1 而硬件调度未生效时写一行原因。声明与上报见[硬件翻转队列](../../../display/scanout/hw-flip-queue/design.md)。
- `KMD_SIGNAL_CPU_EVENT`（3）与 `SHARE_BACKING_STORE_WITH_KMD`（5）在 3.0 档起各用同一个入口向系统查询一次：`StartDevice` 在硬件调度握手之后调用，结果存 `GPU_DEVICE` 的 `CpuEv.OsEnabled`、`Bstor.OsEnabled`，并把 `RKGPU_CAP_KMD_CPU_EVENT`、`RKGPU_CAP_SHARE_BACKING_STORE` 两个能力位按结果置。2.7 档没有这三个槽位，两项恒为关，不查询。驱动必须自己守"先向系统查询、系统允许才置能力位、之后才对外提供功能"的次序：系统在调这两个特性的 DDI 之前不核它们是否打开。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 级别到值的对照只有一份 | 三个消费点取同一张表，改级别不会漏改一处 | 每个消费点各写一份对照 | 代码 |
| 缺省级别取 30 | 30 档在开发板上桌面正常；32 档的 DDisplay 路径要 11_0，用户态驱动还报不出来 | 缺省 32：开机黑屏 | 开发板实测 |
| 只答特性接口 1 版 | 头文件没有 2 版结构，按 1 版布局填会错位 | 按 1 版结构回答 2 版请求 | `[SDK: km/dispmprt.h:1572-1596]` |
| `Context` 填适配器指针 | 系统提前来问时 `AddDevice` 已交回上下文，查询不需要引擎 | 另建一个只给查询用的上下文 | 代码 |
| 特性表写成不依赖 WDK 头的纯函数 | 主机单测能逐格核对；WDK 结构只在 3.2 的编译块里可见 | 表写在 `feature.c` 里，只能在 32 档编 | 代码 |
| 2.7～3.1 档整段不编特性接口 | 结构在低级别不存在；老包的行为必须与不编时相同 | 低级别也编一段空实现 | 代码 |
| 同一原因只写第一次 | 系统会反复问同一批特性，逐次写会刷屏 | 每次查询都写一行 | 代码 |
| 系统侧查询先走特性接口，再按级别退回 | 3.2 的结果多出四项，能查出系统为何不打开；老系统只有旧回调 | 只保留旧回调，不看新字段 | 代码 |
| 三条路的判定写成纯函数 | 没有 WDK 头也能逐格单测；上板前就能核对退回链 | 把分支写在 `StartDevice` 里 | 代码 |
| 就绪后主表面放光圈段 1、报 `CpuVisible = 1` | 光圈段是系统内存，分配天然对 CPU 可见；dxgmms2 拒绝 CPU 可见但段集合不含光圈段的分配，dwm 主表面带 ManagedPrimary 不豁免；主表面用不到 CPU 映射 | 集合加普通系统内存段并保留 `CpuVisible`：VidMm 可能把主表面放进非光圈段，显示控制器扫不到 IOVA | 代码 |
| 遇到 `TestContext` 拒绝并写原因 | 内核态测试特性本驱动没声明；悄悄接受会让系统以为测试上下文可用 | 忽略这个位、按普通上下文建 | 代码 |
| 新槽位缺省不挂，用开关换成记录桩 | 空槽位最接近"不支持"；开关让一次上板就能查出系统调不调这几项 | 缺省就挂返回 `STATUS_NOT_SUPPORTED` 的桩 | 代码 |
