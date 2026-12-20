# 适配器启动与显示能力查询

- 文档号：`EXT-DXG-ADPT`。

本文件写系统在适配器启动时做的检查，以及 `QueryAdapterInfo` 对显示能力的要求。每条写条件、系统的行为、对驱动的要求和依据。检查顺序与失败码两节的事实除标注外来自 dxgkrnl 的反汇编，句中写明函数名；映像版本见 [README](README.md#映像版本)。

失败都以 DxgKrnl-Admin 事件 549 收场。原因码由 `DpiFdoStartAdapter` 的各检查点赋值，与返回码不是一一对应。

## 启动的检查顺序

顺序固定，先失败的先返回。下表是显示适配器会遇到的几处：

| 顺序 | 系统做什么 | 不满足时 |
|---|---|---|
| 1 | 查询 `DRIVERCAPS`，把 WDDM 版本换算成 KMT 版本存进适配器对象 | 版本低于 2600 会清 `MiscCaps.ComputeOnly`，下面几处按非只计算适配器处理 |
| 2 | 读 INF 的 `UserModeDriverName` | `0xC0000034`，原因 3 |
| 3 | 查询 `PHYSICALADAPTERCAPS`、`64BITONLYCAPS`。后者失败被容忍 | `—` |
| 4 | `CheckMcdmDdiOverall`：只在只计算适配器（`MiscCaps.ComputeOnly`）上执行 | `—` |
| 5 | `ADAPTER_RENDER::CreateRenderCore`：查渲染 DDI 与 `FlipCaps.FlipOnVSyncMmIo` | `0xC0000059` 或 `0xC000000D`，原因 3 |
| 6 | `ADAPTER_RENDER::Initialize`：先查询 `GPUMMUCAPS` | `—` |
| 7 | `ADAPTER_DISPLAY::CreateDisplayCore`：报告 0 个显示源时不建（下称显示内核对象） | `—` |
| 8 | `DxgkAddAdapter` 成功后的 POST 检查（`DpiFdoStartAdapter`） | `0xC01E0004`，原因 20（`0x14`） |
| 9 | `DpiFdoCreateRelatedObjects`：先 `DpiFdoInvalidateChildRelations`，再 `DmmInitializeAdapter`，最后 `DpiGdoCreateGdiObjects` | `0xC00000BB`，原因 11（`0xB`） |

- 第 7 步决定适配器有没有显示内核对象。只报告渲染、报告 0 个源的适配器没有它。
- 第 9 步的失败点在第一步：建监视器对象时调 `DxgkDdiUpdateMonitorLinkInfo`，见下文。

## 渲染 DDI 必须齐

| 项 | 内容 |
|---|---|
| 条件 | 适配器不是只计算的，且适配器对象的半虚拟化标志字节（只由 `InitializeParavirtualizedAdapter` 写）为 0；25 个渲染相关 DDI 里有 NULL |
| 系统的行为 | `ADAPTER_RENDER::CreateRenderCore` 记 triage `0x21A`「Not all the render relevant DDIs are NULL.」，返回 `0xC0000059`（`STATUS_REVISION_MISMATCH`）；事件 549 的原因 3 |
| 对驱动的要求 | 显示变体必须挂 `SubmitCommand`、`ControlInterrupt`、`Present`。三个都不能为空；返回什么码由驱动决定，`QueryCurrentFence` 在 KMT 版本 ≥ 2000 时可空 |
| 依据 | `—` |

- 检查在 `64BITONLYCAPS` 之后、`GPUMMUCAPS` 之前。因此失败时驱动日志里看不到 `GPUMMUCAPS`。
- 25 个 DDI 全为 NULL 是另一条路：系统按"只有显示、没有渲染"处理，不建渲染内核对象，不返回错误。
- 不要用"把显示变体也置 `MiscCaps.ComputeOnly`"绕过。那会把适配器做成只计算的，渲染内核对象由只计算那条路建。

## FlipOnVSyncMmIo 必须置位

| 项 | 内容 |
|---|---|
| 条件 | WDDM 版本 ≥ 2.0，非只计算适配器，`DRIVERCAPS.FlipCaps.FlipOnVSyncMmIo` 为 0 |
| 系统的行为 | `CreateRenderCore` 记 triage `0x2E4`「Driver reports WDDM version 2.0 or higher but does not support FlipOnVSyncMmIo cap.」，返回 `0xC000000D`（`STATUS_INVALID_PARAMETER`） |
| 对驱动的要求 | 置这一位。0 个显示源的适配器不会真的经过 MmIo 翻转，因此这一位只是声明 `[推断]` |
| 依据 | `—` |

- `CreateRenderCore` 的判据读适配器对象里存下的三项：WDDM 版本、`FlipCaps`、`ComputeOnly`。
- 同一函数里还有一条 WDDM 1.2 的强制项检查，条件是适配器对象里的 WDDM 1.2 强制项标志置位，见 [flip-vsync.md](flip-vsync.md#直接翻转与独立翻转的能力判定)。开发板上它没触发。

## 显示类 INF 必须写 UserModeDriverName

| 项 | 内容 |
|---|---|
| 条件 | 适配器不是只计算的、不是 VirtualGpuOnly，INF 里读不到 `UserModeDriverName` |
| 系统的行为 | `DXGADAPTER::Initialize` 在查询 `PHYSICALADAPTERCAPS` 之前记 triage `0x1C9D`「UMD name is missing and device is not compute only」，返回 `0xC0000034`（`STATUS_OBJECT_NAME_NOT_FOUND`）；事件 549 的原因 3 |
| 对驱动的要求 | INF 写 `UserModeDriverName` 与 `UserModeDriverNameWow`。系统只读名字，不在这里加载 DLL |
| 依据 | `—` |

- 只计算适配器不受这一条约束。
- 名字写成占位值也能过。D3D 运行时在这个适配器上建设备会失败，那是另一件事。

## POST 设备必须有显示内核对象

| 项 | 内容 |
|---|---|
| 条件 | 本适配器被选成 POST 设备，且适配器对象的"有显示内核对象"标志为 0，且不是 Xbox 设备族 |
| 系统的行为 | `DpiFdoStartAdapter` 返回 `0xC01E0004`（`STATUS_GRAPHICS_INVALID_DRIVER_MODEL`），事件 549 的原因 20（`0x14`），没有 triage 文字 |
| 对驱动的要求 | 要么做成有显示源的显示适配器，要么让设备不被选成 POST |
| 依据 | `—` |

POST 设备由 `DpiFdoDetectPostDevice` 选，依次判四条：

1. 设备属于 ComputeAccelerator 类：不是 POST，直接返回。
2. 总线是 VMBus，或设备族是 Xbox：是 POST。
3. 开机帧缓冲落在设备的 boot 资源里：是 POST。
4. 总线类型是 ACPI，且注册表 `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` 下的 `DisableAutoAcpiPostDeivce` 不存在或为 0：是 POST。

- 第 4 条的值名按二进制里的拼写是 `Deivce`，不是 `Device`。
- 值只在 `DpiAddDevice` 时读一次。写入后重启设备即可，不必重启系统。
- 这台开发板是 `ACPI\RKCP3005`，`_CRS` 只有 GPU 的 MMIO，不含 GOP 帧缓冲，因此经过第 4 条（开发板实测）。

## 基本显示驱动占住固件帧缓冲的两种情况

`ROOT\BasicDisplay`（服务 `BasicDisplay`，硬件 ID `ROOT\BASICDISPLAY`）是系统自带的回退显示驱动，dxgkrnl 内部叫 MSBDD fallback；它随系统的 `basicdisplay.inf` 一直在设备上，不是装本驱动时装上去的。`[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/microsoft-basic-display-driver]`

| 情况 | 条件 | 系统的行为 | 本驱动 `DxgkCbAcquirePostDisplayOwnership` 取得的 |
|---|---|---|---|
| 没有适配器被选成 POST | `DpiFdoDetectPostDevice` 的四条规则都不中 | dxgkrnl 用 `DpiAcquirePostDisplayInfoFromBgfx` 从系统的开机图形信息取到宽高、行距、地址填进 POST 槽，并把目标号写成 `-1` | 真实宽高与地址，目标号 `0xFFFFFFFF` |
| 本设备没被记成 POST 设备 | `DpiFdoIsPostDevice`（比较 POST 设备指针）为假，且适配器对象的"用 MSBDD 槽回答"标志为 0 | 回退驱动留在桌面上当主屏，本驱动的第一个口排在它后面 | 宽高、行距、地址全 0，目标号 `0xFFFFFFFF`，返回码仍是 `STATUS_SUCCESS` |

- 两种情况的目标号同为 `0xFFFFFFFF`，几何不同：前一种宽高是真实值，后一种全 0。把它们当成同一种"没有 POST 设备"会查错方向。
- 开发板实测，原地升级换映像那一次本驱动记的是全 0 那一种：`disp.post: acquire: status 0x00000000 w 0 h 0 pitch 0 fmt 0 pa 0x0000000000000000 target 4294967295 acpi 0`；同一台设备再重启一次以后是 `acquire: status 0x00000000 w 1920 h 1080 pitch 7680 fmt 22 pa 0x00000000e74d0000 target 0 acpi 0`，拓扑里也只剩本驱动一台适配器在 (0,0)。
- 宽度 0 时驱动按回退接管自己的初始模式（见[接管开机画面](../../display/boot-bugcheck/boot-takeover/README.md)），画面是对的，撤销回退这件事不在驱动这一侧。
- 本板的 `DisableAutoAcpiPostDeivce` 开机时为 0，`ROOT\BasicDisplay` 本身跳过 POST 检测。
- 这与冷开机还是 GPU 设备停过无关：冷开机后第一次查询（约 80 s）就有
  `\\.\DISPLAY1: secondary Microsoft Basic Display Driver, 1920x1080 @64Hz … pos=1920,0`（`query-boot.txt`）。
- 它的显示器是 `DISPLAY\DEFAULT_MONITOR\1&8713BCA&0&UID0`，适配器路径 `\\?\ROOT#BasicDisplay#0000`；
  系统对这组显示器保存的“扩展”是本驱动的目标 1 加它（`monitors.txt`、`topo-extend.txt`）（开发板实测）。
- 第一个口上看到的是它的桌面：只用第二台时目标 0 不在拓扑里，本驱动不写第一个口的扫描地址，第一个口一直扫描接管时读到的
  固件帧缓冲，基本显示驱动正好画在这块缓冲里（`board-copy/kernel-newpath-boot.log`）（开发板实测）。
- 退出条件：一个有显示内核对象的适配器被选成 POST 并启动。开关为 0 时 ACPI 显示适配器被选成 POST，Acquire 返回真实宽高，
  基本显示驱动退出显示角色（显示适配器 2 → 1）（开发板实测）。
  开发板实测，GPU 驱动被记成 POST 设备的那一次同样返回真实几何（`w 1920 h 1080 pitch 7680 fmt 22 target 0`）。
- 用 CCD 把它从活动拓扑里摘掉（`ccd-topo -Mode idd`）只是不显示它的桌面，适配器仍在（开发板实测）。

## 回退状态机

下面四节的事实来自 dxgkrnl 的反汇编，映像版本见 [README](README.md#映像版本)。开发板当次运行的版本可能与它不同，换系统版本后要重新核对。`DpGlobals` 是 dxgkrnl 的全局结构，下面按含义称呼它的字段。

`DpGlobals` 里的回退状态字是一个状态机，取值与写入者如下：

| 值 | 含义 | 谁写的 |
|---|---|---|
| 0 | 初始值 | 全局结构零初始化 |
| 1 | 不用回退：适配器启动线程改用 `DpiAcquirePostDisplayInfoFromBgfx` 重取的 POST 信息，并把 POST 槽整块拷进 MSBDD 槽 | `DpiFdoStartAdapterThreadImpl` |
| 2 | 未启用或已撤销 | `DpiDisableMsBddFallbackDriver`、`DpiFdoStopAdapter`、`DpiFdoStopDeviceAndReleasePostDisplayOwnership` |
| 3 | MSBDD 锚定设备自己启动（`DpiFdoIsMsBddAnchoredDevice` 为真，即 `ROOT\BasicDisplay` 在启动），同时清 MSBDD 槽并把其中的目标号写成 `-1` | `DpiFdoStartAdapter` |
| 4 | 回退已启用，MSBDD 槽已清零、目标号 `-1` | `DpiEnableMsBddFallbackDriver` |
| 5 | 回退已启用且撤销在途（回退状态字上 4→5 的比较并交换） | `DpiFdoStartAdapterThreadImpl` |

- 4 与 5 都算"已启用"：`DxgkIsMSBDDFallbackEnabled` 只认 `== 4`，撤销点接受 4 与 5。
- 读取点：`DpiFdoHandleStopDevice`（为 2 时才启用回退）、`DpiFdoStartAdapterThreadImpl`（∈{4,5} 才撤销、∈{1,2} 才在另一支路启用）、`DpiDisableMsBddFallbackDriverWorkItem`、`DpiEnableMsBddFallbackDriver`（把"当前是否为 1"作为布尔传给 dxgmms2 回调）、`DxgkStopAdapters` 与 `DpiFdoHandleSystemPower`（∈{1,2} 时调 `DpiKsrSetBootGraphicsInformation`）。
- 启用回退的唯一入口在 `DpiFdoHandleStopDevice`：停设备的这一次要求由回退驱动接管显示、`DpiFdoIsMsBddAnchoredDevice(device)`（设备等于记录的 MSBDD 锚定设备）为真、且回退状态字为 2 三条同时成立。同处还会清记录的 POST 设备与记录的 MSBDD 锚定设备：每次停设备之后这两条记录都要重新记回，没记回时下一次启动取得的几何是全 0。
- 撤销回退时 dxgkrnl 把调用者的 16 字节显示信息存进适配器对象，并用适配器对象里登记的 dxgmms2 回调把 MSBDD 槽交给 dxgmms2 —— 桌面与 (0,0) 的归属由 dxgmms2 依这两项决定，驱动侧没有"设为当前显示设备"的入口（`dxgkrnl` 导出与公开符号里查过 `DxgkSetCurrentDisplayDevice`、`SetCurrentDisplayDevice`、`PrimaryAdapter`、`DpiSetPostDevice`，未查到）。
- `DpGlobals` 里相关的其它字段：记录的 POST 设备（`DpiFdoIsPostDevice` 的唯一判据）、POST 显示信息数组（即 POST 槽）、记录的 MSBDD 锚定设备、MSBDD 显示信息数组（即 MSBDD 槽）、记录的 POST 适配器与 POST 设备上下文（Acquire 的准入门）、随 Acquire 第 3 出参回给调用者的低 4 位。

## 撤销回退的门

`DpiFdoHandleStartDevice` 在启动设备时排一个 work item，flags 只有两个来源：设备对象间接引用的一个字节（下称"未明字节"，身份与含义未查明）非 0，或 `DpiFdoIsMsBddAnchoredDevice(dev)`；成立时 flags = 2，否则 flags = 0。`DpiFdoStartAdapterThread` 把 flags 的位 0、位 1、位 2 分别作为"用 BGFX 重取"、"允许撤销"、"另一段定时逻辑"三个分支的参数传给 `DpiFdoStartAdapterThreadImpl`。

| 门（`DpiFdoStartAdapterThreadImpl`） | 条件 | 不满足时 |
|---|---|---|
| flags 位 0 | 为 0 才继续往下走 | 走"重取 POST 信息"的支路：回退状态字写 1，绕过撤销 |
| flags 位 1 | 非 0 才比较回退状态字 | 直接跳过，"回退状态字 ∈ {4,5}"这条判断根本没被执行 |
| 回退状态字 ∈ {4,5} | 成立才调 `DpiDisableMsBddFallbackDriver` | 回退保持启用 |

- `DpiIndirectStartAdapter` 排的 work item flags = 4（位 2），永不撤销；`DpiSessionCreateCallback` 传 0，等价于位 0 与位 1 都置，走写 1 的支路。
- 判定链的输入只有记录的 POST 设备与 MSBDD 锚定设备这两条记录、未明字节、总线类型 GUID、BGFX 帧缓冲与设备的 `_CRS`，以及注册表 `Control\GraphicsDrivers\DisableAutoAcpiPostDeivce`。`DXGK_START_INFO`、`DXGK_CAPINFO`、WDDM 版本与 `AdapterAttribute` 都不进入这条链：miniport 报出的能力位没有一处被这几处判定读到。
- 停机交回（`DpiFdoStopDeviceAndReleasePostDisplayOwnership`）的返回码与 `DXGK_DISPLAY_INFORMATION` 也不参与这条状态机：成功与失败两条支路在写回退状态字之前汇合，写入值是与返回码无关的常量 2。返回码只决定 POST 槽的内容——`STATUS_SUCCESS` 且宽度非 0 时保留真实几何，宽度 0 时目标号写 `-3`，失败时整槽清零并把目标号写 `-1`。
- 未定论：未明字节所在对象的身份与这个字节的语义没有查明。要闭环需要在开发板上取一次失败开机与一次恢复开机时 `DpGlobals` 里的两条设备记录、回退状态字与 work item 的 flags，本目录的依据不到这一项。

## `DpiAcquirePostDisplayOwnership` 给不给真实几何

- 准入门先过：调用者的适配器与设备必须等于 `DpGlobals` 里记录的 POST 适配器与 POST 设备上下文（由 `DpiFdoSetAdapterPowerState` 在被记成 POST 设备时写），不等时返回错误而不是全 0。
- 过了准入门以后，几何只给 `DpiFdoIsPostDevice(device)`（设备等于记录的 POST 设备）或适配器对象"用 MSBDD 槽回答"标志为真的一方：前者给 POST 槽，后者给 MSBDD 槽。两个都不成立时输出 32 字节全 0、目标号 `0xFFFFFFFF`、返回 `STATUS_SUCCESS`。
- 返回码区分不了这两种情况，驱动只能看宽度。开发板实测：`acquire: status 0x00000000 w 0 …` 与 `acquire: status 0x00000000 w 1920 …` 两次状态码相同。
- 适配器对象的"查过 POST 信息"标志在这里置位，它不是给驱动读的字段。

## 装包换映像那一次为什么不撤销

`install-gpu.ps1` 的 wddm 分支现在按 `Parameters\GpuDisplay` 判这个开关的目标值：显示配置（`GpuDisplay` 非 0，缺省）写成 0，只渲染配置才写成 1。显示配置下 `DpiAddDevice` 在 `add-driver` 期间读到 0，本设备被记成 POST 设备，同一次设备启动里撤销回退（第 3 步起的三行不再成立），升级只剩 `add-driver` 自己那一次设备重启。下面这张表是开关为 1 时的行为，旧版本脚本装包与只渲染配置走它。

| 步骤 | dxgkrnl 做的事 | 结果 |
|---|---|---|
| `add-driver /install` 期间（值为 1） | `DpiFdoDetectPostDevice` 的第 4 条规则（总线类型 GUID 是 `GUID_BUS_TYPE_ACPI` 时查这个键 `[SDK: shared/wdmguid.h:264]`）判"不是 POST" | 新设备没有被记成 POST 设备 |
| 新适配器启动 | `DpiFdoHandleStartDevice` 里 `DpiFdoIsPostDevice` 为假、也不是记录的 MSBDD 锚定设备 → work item flags = 0 | 撤销的三条门第一条就过不了，回退状态字停在 4 |
| 同一次 `DxgkDdiStartDevice` | `DpiAcquirePostDisplayOwnership` 既不是 POST 设备也没有"用 MSBDD 槽回答"标志 | Acquire 返回全 0，与本节上面的第二种情况是同一根因的两个症状 |
| 之后 `pnputil /restart-device`（值已写回 0） | 重新 add 时第 4 条判为 POST → 记成 POST 设备；启动时锚定 → flags = 2 → 回退状态字 4→5 的比较并交换 → `DpiDisableMsBddFallbackDriver` → 写 2 | 回退撤销，Acquire 返回真实几何（开发板实测） |

- 值只在 `DpiAddDevice` 时读一次。写入后重启设备即可，不必重启系统。
- 换映像那一次驱动侧没有办法改变结果：把 `DisableAutoAcpiPostDeivce` 提前写回 0 要驱动在停机交回里写全局 `Control\GraphicsDrivers` 键下的值，与该开关"装包期间不让别的 ACPI 显示设备抢 POST"的用途冲突。本项目的驱动不写这个全局键：它只写本驱动服务键的持久状态键（`IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState`，不在 `Parameters` 里）下的值（例如一次性开关 `HwSch` 写回 0、停机时写出的 `SavedLog`）与设备硬件键下的值（例如易失子键 `RkgVopMmuHandback` 下的 `Last`）；`Parameters` 只读，驱动不改它。
- 因此这件事由装包流程收尾，判据见[热更新流程与检查](../../install/hot-update/procedure/README.md)。

## 建显示器对象要求 UpdateMonitorLinkInfo

| 项 | 内容 |
|---|---|
| 条件 | 驱动初始化表里的 `DxgkDdiUpdateMonitorLinkInfo` 为 NULL，且监视器接口版本 ≥ `0x960` |
| 系统的行为 | 用缺省桩 `ADAPTER_DISPLAY::DefaultDdiUpdateMonitorLinkInfo`，它只返回 `0xC00000BB`；`_UpdateLinkInfo` 不再容忍，`DpiFdoCreateRelatedObjects` 失败，事件 549 的原因 11（`0xB`） |
| 对驱动的要求 | 挂 `DxgkDdiUpdateMonitorLinkInfo`，返回 `STATUS_SUCCESS`。没有 EDID 的外部 HDMI 报告零链路能力即可 |
| 依据 | 开发板实测 |

- 调用链：建监视器对象 → `_InitializeMonitorWithDriver` → `_UpdateLinkInfo` → `KernelDriver::UpdateMonitorLinkInfo` → `ADAPTER_DISPLAY::DdiUpdateMonitorLinkInfo`。
- 失败前最后一次 DDI 事件是 Function 5072，之后驱动再没有被调用（`etw-excerpt.txt`）（开发板实测）。
- 驱动未加载时系统的返回码是 `STATUS_NOT_SUPPORTED`，不是"这个 DDI 可选"的意思：版本值够高就不容忍。
- 这一处不通时进不了 `DmmInitializeAdapter` 与 `RecommendFunctionalVidPn`。

## 只计算适配器的豁免

| 项 | 内容 |
|---|---|
| 条件 | `DRIVERCAPS.MiscCaps.ComputeOnly` 为 1 |
| 系统的行为 | `CheckMcdmDdiOverall` 为 `Present`、`SubmitCommand` 填自带的默认桩（返回 `0xC00000BB`）；`ControlInterrupt` 与 `FlipOnVSyncMmIo` 两项检查都豁免 |
| 对驱动的要求 | 可加载或不加载。加载时由驱动自己返回错误或成功 |
| 依据 | `—` |

- `CheckMcdmDdiOverall` 对初始化表做两类检查（dxgkrnl 的反汇编，triage 文本从映像读出）。必需的 DDI 有 24 个，缺一个记一条「… is required.」并计一次错；错误数不为 0 时函数返回 `0xC0000059`，适配器初始化失败。只计算适配器用不到的 DDI 有 56 个，被挂上时记一条「… is not used.」，不计错，初始化继续。`CancelCommand` 按另一个条件归入两类之一，条件未核实。
- 「is not used」一类包含显示 DDI、`Present`、`ControlInterrupt`、`NotifyFocusPresent` 与两个诊断报告 DDI（`ControlDiagnosticReporting`、`QueryDiagnosticTypesSupport`）。`NotifyAcpiEvent` 不在这张检查表里。
- ComputeOnly 只在 KMT 版本 ≥ 2600 时保留，低于 2600 会被 `DXGADAPTER::Initialize` 清掉。
- 只计算适配器不进缺省枚举，`D3DKMTEnumAdapters2` 看不到它。

## 驱动类特性的打开判定

本节事实来自 dxgkrnl 与 dxgmms2 的反汇编，映像版本见 [README](README.md#映像版本)。驱动经 `DxgkCbQueryServices`（`DxgkServicesFeature`）取得 `DXGK_FEATURE_INTERFACE`（由 `DpQueryServices` 填入 `DpiIsFeatureEnabled2` 与 `DpiQueryFeatureInterface`），经 `DpiIsFeatureEnabled` 进入 `DxgkIsFeatureEnabled` 求值。适配器特性数据库由 `DpiFdoStartAdapter` 调用 `DpiFeatureStartDevice` 与 `DxgkCreateFeatureDatabase` 在 `DxgkDdiStartDevice` 之前创建，全局特性数据库由 `DpiInitializeGlobalState` 创建。

### 驱动类特性的通用判定

`DxgkIsFeatureEnabled` 的内部求值函数按固定顺序逐条核对以下条件，任一必选条件不成立均使 `DXGK_ISFEATUREENABLED_RESULT.Enabled` 与 `Version` 保持 0：

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 特性号位于描述表范围内 | dxgkrnl 按高 4 位类别与低 28 位序号查找 `g_FeatureDescriptorTables`；未命中时非来宾适配器直接返回 `KnownFeature = 0`；命中后置 `KnownFeature = 1` | 查询系统已定义的特性号；驱动类特性属于 0 类 | dxgkrnl 的反汇编、`[SDK: d3dukmdt.h:2100-2215]` |
| 适配器类特性须在适配器数据库查询 | 描述表全局位为 0 的特性若在全局数据库上查询，dxgkrnl 记录 triage 事件并返回 `STATUS_INVALID_PARAMETER` | 驱动调用 `IsFeatureEnabled` 时传入适配器对应的设备句柄 | dxgkrnl 的反汇编 |
| 系统侧支持判定为真 | dxgkrnl 先取描述表位 0 作为默认值，再由内部系统支持判定函数按特性号覆写（部分特性调用 WIL 分级特性 `Feature_*__private_IsEnabledDeviceUsageNoInline`，部分特性硬编码为 0 或 1）；返回 0 时最终合闸跳过置位 `Enabled` 与 `Version` | 驱动无法改变系统侧支持判定结果，须以实际查询结果为准 | dxgkrnl 的反汇编 |
| 配置初始化与注册表覆盖 | dxgkrnl 内部配置函数先按描述表填默认版本区间与启用位（0 号 `HWSCH` 另读取 `Control\GraphicsDrivers\HwSchMode`，不为 1 时默认启用），再读取 `<适配器软件键>\Features\<十进制特性号>` 下的 `Enabled`、`MinVersion`、`MaxVersion`、`AllowExperimental`；版本区间仅能收窄，`Enabled` 仅覆写配置启用位，不覆写前述系统侧支持结果 | 不要假设在注册表设置 `Features\<号>\Enabled = 1` 可以绕过系统侧不支持的特性 | dxgkrnl 的反汇编 |
| 静态依赖项全部支持且启用 | dxgkrnl 查找 `g_FeatureDependencyTables`，若依赖数非 0，逐项递归调用 `DxgkIsFeatureEnabled`（经过缓存），要求全部依赖同时满足内部支持位与 `Enabled` 位；依赖查询失败时记录 triage 事件并返回错误 | 实现存在依赖的特性时，须同时满足其全部依赖特性 | dxgkrnl 的反汇编 |
| 驱动特性接口与实验特性校验 | 描述表驱动位为 1 时，dxgkrnl 将配置中的 `AllowExperimental` 传入驱动查询回调；`DpiFeatureStartDevice` 先查询 `GUID_WDDM_INTERFACE_FEATURE` 第 2 版（56 字节），失败后回退第 1 版（48 字节），均失败则安装仅识别 0～5 号旧标志的回退桩；第 2 版多出的 `QueryFeatureSupport2` 可报告实验位，第 1 版 `QueryFeatureSupport` 恒将实验位清零；当 `AllowExperimental` 为 0 而驱动报告支持且为实验特性时，dxgkrnl 记录 triage 事件并返回 `STATUS_INVALID_PARAMETER` | 实现至少第 1 版 `GUID_WDDM_INTERFACE_FEATURE`；对非实验特性，第 1 版与第 2 版求值等价，无需升级第 2 版；未经系统允许时不报告实验特性 | dxgkrnl 的反汇编、`[SDK: dispmprt.h:1572-1597]` |
| 版本交集与最终合闸 | dxgkrnl 计算配置区间与驱动报告区间的交集，取上限为协商版本；先要求“依赖支持 ∧ 系统侧支持 ∧ 驱动支持 ∧ 当前配置支持 ∧ 版本交集非空”，成立后置内部支持位，再要求“依赖启用 ∧ 配置启用位为 1”，全成立后才置 `Result.Enabled = 1` 并写入 `Result.Version` | 驱动报告的版本区间须与系统区间存在交集，且 `SupportedByDriver` 与 `SupportedOnCurrentConfig` 均为 1 | dxgkrnl 的反汇编、`[SDK: d3dukmdt.h:2223-2238]` |
| 首次求值与缓存生命周期 | `DxgkCreateFeatureDatabase` 创建数据库时不预先求值；首次调用 `DxgkIsFeatureEnabled` 且 `KnownFeature = 1` 时将结果写入按类分配的缓存槽，此后内核调用均传入 `Flags = 0` 直接命中缓存；仅当 `DpiFdoResetFdo`（位于 `DpiAddDevice` 与 `DpiFdoHandleRemoveDevice`）或 `DpiFdoStartAdapter` 失败清理路径调用 `DpiFdoCleanupFeatureDatabase` 与 `DxgkDestroyFeatureDatabase` 时销毁数据库 | 驱动可在 `DxgkDdiStartDevice` 中主动查询特性；修改适配器软件键 `Features` 后须经过设备移除并重新添加（例如重启 GPU 设备）使数据库重建 | dxgkrnl 的反汇编 |

- 物理适配器的 `DxgkCreateFeatureDatabase` 虚拟化标志为 0，跳过虚拟化转发分支；仅来宾虚拟适配器或连接宿主的全局特性才进入宿主机协商路径。
- `DpiGetAdapterInfo` 在 `DxgkDdiStartDevice` 之后仅查询 33、`0x2D`（45）与 `0x31`（49）号特性，随后 `DXGADAPTER::Initialize` 经 `DXGADAPTER::QueryFeatureEnablement` 查询 0、1、4、32、37 号（0 号启用时追加查询 41 号）。

### 原生栅栏（37 号特性）特有的规则

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 37 号描述表与静态依赖 | `g_FeatureDescriptorTables` 中 37 号条目与 0 号 `HWSCH` 相同（版本 1～1、默认启用、适配器级、驱动特性）；`g_FeatureDependencyTables` 中 0 号与 37 号的静态依赖数均为 0，仅 4 号 `USER_MODE_SUBMISSION` 依赖 0 号与 37 号 | 不按静态依赖表反推 37 号与硬件调度的关系，驱动侧仍应以硬件调度生效为原生栅栏前提 | dxgkrnl 的反汇编 |
| 系统侧支持判定硬编码为 0 | 所核对版本 dxgkrnl 的内部系统支持判定函数对 32 号与 37 号无条件返回 0，不调用 WIL 分级特性，不读取注册表、测试签名、阻止列表、`HwSchMode` 或 dxgmms2 状态；因此物理适配器上 37 号的 `Enabled` 与 `Version` 恒为 0，设置 `Features\37\Enabled = 1` 亦无法启用 | 驱动须先查询 `IsFeatureEnabled(37)`，确认系统返回启用后再开放原生栅栏能力；在本系统版本下无法启用 37 号 | dxgkrnl 与 dxgmms2 的反汇编 |
| `SchedulingCaps.NativeGpuFence` 与 37 号一致性 | `DXGADAPTER::Initialize` 在“启动的检查顺序”第 4 步 `CheckMcdmDdiOverall` 之后、第 5 步 `ADAPTER_RENDER::CreateRenderCore` 之前调用 `QueryFeatureEnablement`；随后若 `DRIVERCAPS.SchedulingCaps.NativeGpuFence` 为 1 而 37 号未启用，记录 triage 事件「Driver reports NativeGpuFence cap when NativeFence feature is disabled, returning failure」并返回 `STATUS_INVALID_PARAMETER`（事件 549 原因 3）；两者均为 1 时立即调用 `DdiQueryAdapterInfo` 查询类型 37（`DXGKQAITYPE_NATIVE_FENCE_CAPS`，输出 56 字节），失败则中止初始化 | 仅在系统打开 37 号特性后置位 `NativeGpuFence`，并实现类型 37 查询；系统未打开时保持该位为 0 | dxgkrnl 的反汇编、`[SDK: d3dkmddi.h:1857、2020]` |
| 用户态能力与用户态提交核对 | `DxgkQueryAdapterInfoImpl` 回答 `KMTQAITYPE_WDDM_3_1_CAPS`、`NtDxgkCreateNativeFenceInternal` 与 `NtDxgkOpenNativeFenceFromNtHandleInternal` 均以 `SchedulingCaps.NativeGpuFence` 为准入门；`ADAPTER_RENDER::Initialize` 在节点声明 `UserModeSubmission` 时同样要求 `NativeGpuFence` 为 1 且 5 个 Doorbell DDI 非空 | 启用用户态提交前须先满足 `NativeGpuFence` 置位与 Doorbell DDI 完整 | dxgkrnl 的反汇编 |
| 系统侧特性接口与 `GetOSCaps` | `DpiQueryFeatureInterface` 经 `DxgkQueryFeatureOsInterface` 核对数据库配置项的启用位与版本范围（未先求值导致配置项未初始化时返回 `STATUS_UNSUCCESSFUL`），再自 `g_FeatureInterfaceTables` 返回 `DxgkFeatureNativeFence_GetOSCaps1`；所核对版本中该函数直接清零 `SupportOptimizedDefaultFenceType` 与 `SupportIntraGpuFenceType` 两位并返回 `STATUS_SUCCESS` | 先调用 `IsFeatureEnabled(37)` 确认启用与版本，再调用 `QueryFeatureInterface(37, 1)` 获取并调用 `GetOSCaps`，不预设任一系统能力位为 1 | dxgkrnl 的反汇编、`[SDK: d3dkmddi.h:10930-10950]` |
| 8 个原生栅栏 DDI 槽位校验 | `DpiGetAdapterInfo` 复制驱动初始化表中的 8 个原生栅栏 DDI 指针；特性求值、`DXGADAPTER::Initialize`、`CheckMcdmDdiOverall`、`ADAPTER_RENDER::CreateRenderCore` 与 `ADAPTER_RENDER::Initialize` 均不检查这 8 个槽位是否非空；空槽位在运行期由对应包装函数（例如 `ADAPTER_RENDER::DdiCreateNativeFence`）返回 `STATUS_NOT_IMPLEMENTED` | 求值 37 号前无需预挂 DDI，但置位 `NativeGpuFence` 前驱动应自行确认 8 个原生栅栏 DDI 挂接齐全 | dxgkrnl 的反汇编 |

- dxgkrnl 与 dxgmms2 中均存在无写者的全局变量 `g_NativeFenceDebugTest`（未初始化段，初值 0）；该变量不参与 `DxgkIsFeatureEnabled` 判定，仅在调试期跳过运行期部分门控。

## 启动失败之后

`StartDevice` 返回非成功即视为启动失败。系统随后的动作如下（开发板实测）：

| 系统做什么 | 观察 | 依据 |
|---|---|---|
| 不再调 `DxgkDdiStopDevice`，直接调 `DxgkDdiRemoveDevice` | 十个注入点都是 `ddi: StartDevice -> 0x…` 之后没有 `stop device:` 行，下一行是 `remove device:`（`board-startfail/p*-c01/inject.log` 与其中的 `summary.txt`） | 开发板实测 |
| 设备留在 PnP 错误态，设备管理器问题码 43，`pnp_problem_status` 为 0 | 十轮取到的设备状态相同（`board-startfail/summary.txt`） | 开发板实测 |
| 启动失败本身不蓝屏 | 十轮都执行完，日志与设备状态都取到 | 开发板实测 |
| 去掉失败的原因后 `pnputil /restart-device` 能让同一设备重新启动 | 十轮都记 `recovered=1`，之后冒烟测试通过 | 开发板实测 |

- 失败时已做的硬件动作要在 `StartDevice` 内撤销完，`StopDevice` 不会来。
- 问题码 43 是板上实测值。头文件与公开文档里没有"启动失败对应哪个问题码"的对照 `[推断]`。

## 能力查询的其它约束

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| `PHYSICALADAPTERCAPS` 的适配器句柄 | 驱动返回 `DxgkPhysicalAdapterHandle = 0` | VidMm 初始化时用空句柄去查 PnP 注册表键名，蓝屏 `0x7E` | 返回 StartDevice 存下的 `DXGKRNL_INTERFACE::DeviceHandle`；StartDevice 之前返回 `STATUS_DEVICE_NOT_READY` | 开发板实测 |
| `UMDRIVERPRIVATE` 是纯输出 | 类型 `KMTQAITYPE_UMDRIVERPRIVATE` | 交给驱动的 `pInputData` 是 NULL、`InputDataSize` 是 0，`pOutputData` 是清零的内核缓冲 | 用户态放进私有数据头的东西不会传进来。要按输出缓冲回答 | 开发板实测 |
| 不声明运行时电源管理就不查询 | `DRIVERCAPS.SupportRuntimePowerManagement = 0` | 不调 `PowerRuntimeControlRequest`，不查 `NUMPOWERCOMPONENTS` | 可以不实现 | 开发板实测 |
| 段描述符的步长 | 查询 `QUERYSEGMENT4` 的第二趟 | 入参为 0 时按结构大小回写；非 0 时按该步长写 | 按该步长写，超出结构的部分不写。退役前板上入参 104，本驱动结构 96 字节（退役前日志 `kernel-scanseg64.txt`） | 开发板实测 |

- `QUERYSEGMENT4` 的段与页表规则见 [paging-segments.md](paging-segments.md)。
- 查询哪些能力、什么时候查询，随 `DRIVERCAPS` 的声明变化。声明了才查询，没声明的不查询。

### 询问的时机

| 时机 | 查询了哪些类型 | 依据 |
|---|---|---|
| `AddDevice` 之后、`StartDevice` 之前 | 29 `WDDMDEVICECAPS` | 开发板实测 |
| `StartDevice` 之内 | 1、15、47、13、14 四次、26、27；随后取节点元数据，11 两趟、10 | 开发板实测 |
| `StartDevice` 之后建显示对象时 | 16，然后在 `QueryDeviceDescriptor` 之后查询 20 | 开发板实测 |
| 运行期 | 24 与 25 反复查询，不是只查一次 | 开发板实测 |
| 工具主动查询时 | 0 `UMDRIVERPRIVATE` | 开发板实测 |

- 板上两次开机（两个驱动版本）的先后一致：29 → 1 → 15 → 47 → 13 → 14 → 26 → 27 → `GetNodeMetadata` → 11 → 10 → 16 → 20（旧包 `exp-wddm2-1121.txt`，新包 `board-copy/kernel-newpath-boot1.log`；开发板实测）。旧包没被查询 16、20、26，其余各项的位置相同。
- 24/25 的周期未核实：一处记录写约每秒一次，另一处写约 90 ms 一次，板上两处证据也不一致（开发板实测）。
- 类型 0 只在用户态工具去查适配器私有信息时出现，启动序列里没有。

### 询问的入出长度

系统按 SDK 结构的大小分配输出缓冲，输入只提供用得上的那几个字节。启动时逐项的长度（开发板实测）：

| 类型 | 输入字节 | 输出字节 |
|---|---|---|
| 29 `WDDMDEVICECAPS` | 4 | 4 |
| 1 `DRIVERCAPS` | 0 | 584 |
| 15 `PHYSICALADAPTERCAPS` | 4 | 24 |
| 47 `64BITONLYCAPS` | 0 | 4 |
| 13 `GPUMMUCAPS` | 4 | 24 |
| 14 `PAGETABLELEVELDESC` | 4 | 20 |
| 26 `ADAPTERPERFDATA_CAPS` | 4 | 28 |
| 27 `GPUVERSION` | 4 | 128 |
| 11 `QUERYSEGMENT4` | 4 | 40 |
| 10 `HISTORYBUFFERPRECISION` | 4 | 4 × 节点数 |
| 16 `DISPLAY_DRIVERCAPS_EXTENSION` | 0 | 4 |
| 20 `DISPLAYID_DESCRIPTOR` | 4 | 16 |

- 第二趟 `QUERYSEGMENT4` 的步长是 104，比描述符结构 96 字节大；系统按 104 处理。
- 10 `HISTORYBUFFERPRECISION`：系统在 `ADAPTER_RENDER::Initialize` 里对每个物理适配器查询一次，输入是物理适配器号（4 字节），输出是每个节点 4 字节的精度位数，共 4 × 该物理适配器的节点数。系统只接受每个节点的精度为 0 或 32～64：报 1～31 或大于 64 时，`ADAPTER_RENDER::Initialize` 返回 `0xC0000182`，适配器启动失败。查询本身失败时启动继续；有节点报 0 时，系统在读历史缓冲时改调 `DxgkDdiFormatHistoryBuffer`。依据：dxgkrnl 的反汇编（`ADAPTER_RENDER::Initialize`）。
- 24/25/26 三个运行期的类型另有长度，见 [other.md 的诊断与性能数据](other.md#诊断与性能数据)。

## 启动与电源回调的 IRQL

| DDI | 系统的调用时机 | IRQL | 依据 |
|---|---|---|---|
| `DxgkDdiAddDevice`、`DxgkDdiStartDevice` | 建适配器对象、启动设备 | PASSIVE | `[SDK: dispmprt.h:2214-2230]` |
| `DxgkDdiSetPowerState` | 电源状态切换，含睡眠、休眠、关机前的 D3 与恢复时的 D0 | PASSIVE | `[SDK: dispmprt.h:2314-2324]` |
| `DxgkDdiStopDevice` | PnP 停止或移除 | PASSIVE | `[SDK: dispmprt.h:2234-2243]` |
| `DxgkDdiRemoveDevice` | 移除设备，最后释放适配器上下文 | PASSIVE | `[SDK: dispmprt.h:2245-2252]` |
| `DxgkDdiResetDevice` | 蓝屏与休眠前 | 头文件没有 IRQL 注记，这个时机可能在高 IRQL、中断已关 | `[SDK: dispmprt.h:2341-2346]` |

- 上电、下电与固件重装因此都在 PASSIVE 执行：可以等待、可以分配内存、可以读文件。
- `SetPowerState` 的 `DeviceUid` 为 `DISPLAY_ADAPTER_HW_ID`（`0xFFFFFFFF`）时指显示适配器本身 `[SDK: video.h:950][SDK: dispmprt.h:2317-2324]`。

## 运行时电源组件

适配器报告 `DRIVERCAPS.SupportRuntimePowerManagement` 为真，系统才会查询这组类型、调这组 DDI；报告假时整组不出现（开发板实测）。下表各条的行号都是本机没有 km 头目录时的转引。

| 项 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 组件数 | 能力位为真 | 查询 `QueryAdapterInfo` 的类型 6（`NUMPOWERCOMPONENTS`） | 返回组件数 | `[SDK: d3dkmddi.h:1809-1814]` |
| 组件信息 | 同上 | 逐个查询类型 7（`POWERCOMPONENTINFO`） | 每个组件报告类型与 F 状态表，最多 8 个 F 状态 | `[SDK: d3dkmddi.h:3427、:3613-3622]` |
| P 状态信息 | 同上 | 查询类型 9（`POWERCOMPONENTPSTATEINFO`） | 报告 P 状态表 | 同上 |
| F 状态切换 | 系统决定某个组件进某个 F 状态 | 调 `DxgkDdiSetPowerComponentFState`，IRQL 不高于 DISPATCH | 要等硬件收尾就置 `DriverCompletesFStateTransition`，做完再调 `DxgkCbCompleteFStateTransition` | `[SDK: d3dkmddi.h:8465-8473、:3599、:8581-8589]` |
| 控制请求 | 系统注册与注销运行时电源、PEP 交换信息 | 调 `DxgkDdiPowerRuntimeControlRequest`，IRQL 不高于 DISPATCH | 认三个 GUID（下表）；其它 GUID 回 `STATUS_NOT_SUPPORTED` | `[SDK: d3dkmddi.h:3481-3491、:8493-8506]` |
| 驱动要用硬件 | 组件已进低功耗 F 状态 | 调 `DxgkCbSetPowerComponentActive`，在 PASSIVE | 取得活跃状态之后才访问这个组件的硬件 | `[SDK: d3dkmddi.h:8519-8527]` |
| P 状态切换 | 系统要换频率档 | 调 `DxgkDdiSetPowerPState`，在 PASSIVE | 报告的档都要能设进去，频率表最多 32 档 | `[SDK: d3dkmddi.h:8479-8488、:3632-3660]` |

- 空闲由谁判：组件类型 `OTHER` 完全由驱动自己判；类型 `ENGINE` 由系统按该节点的任务队列判，ENGINE 一条未在板上验证 `[推断]`。
- 控制请求的三个 GUID（`shared/d3dkmddi.h` 的 `DEFINE_GUID`）：`GUID_DXGKDDI_POWER_MANAGEMENT_PREPARE_TO_START` 为 `CBA549D4-CF3A-445C-9468-2383FD523116`（系统注册运行时电源之后、设备启动之前）；`GUID_DXGKDDI_POWER_MANAGEMENT_STARTED` 为 `6C929C1D-7D76-4538-93AD-449DC9FDC239`（收到之后驱动可以调任何电源运行时函数）；`GUID_DXGKDDI_POWER_MANAGEMENT_STOPPED` 为 `0A9D9621-BC21-4DD4-A0FC-D976E428F738`（收到之后驱动不应再调电源运行时函数）。
- F 状态 DDI 的入参判定、完成回调的时机、控制请求的应答与本驱动的接法见[运行时电源的 DDI 与回调的规则](../../video/platform/runtime-power/platform.md)。
- 按什么负载选 P 档没有公开文档 `[推断]`。
- 不声明运行时电源管理时这组都不出现，驱动可以整组不实现（开发板实测）。

## 按返回码定位

| 返回码 | 事件 549 的原因 | 落在哪一条 |
|---|---|---|
| `0xC0000034` | 3 | INF 没有 `UserModeDriverName` |
| `0xC0000059` | 3 | 渲染 DDI 缺项 |
| `0xC000000D` | 3 | `FlipOnVSyncMmIo` 为 0 |
| `0xC01E0004` | 20（`0x14`） | 被选成 POST 设备，但没有显示内核对象 |
| `0xC00000BB` | 11（`0xB`） | 未挂 `UpdateMonitorLinkInfo` |
| `0x7E` 蓝屏 | `—` | `PHYSICALADAPTERCAPS` 的适配器句柄为 0 |

上表由 dxgkrnl `DpiFdoStartAdapter` 各检查点的反汇编与开发板上的事件 549 得到。

- 原因码只在已知的两三例上对应过，不是完整的枚举。
