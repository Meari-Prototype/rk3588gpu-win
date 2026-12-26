# 硬件翻转队列的外部规则

本文件写 WDK 对硬件翻转队列的规则、VOP2 只能深一级排队的事实，以及两者的出处。本模块自己的做法写在 [design.md](design.md)。

## 系统的规则

系统从 WDDM 3.0 起支持基本硬件翻转队列：系统把多个未来帧连同目标时刻一起交给驱动，驱动在显示控制器上排队 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue]`。

| 规则 | 原文或结论 | 出处 |
|---|---|---|
| 协商 | 支持硬件翻转队列的驱动必须在设备启动时用 `DXGK_FEATURE_HWFLIPQUEUE` 调 `DXGKCB_QUERYFEATURESUPPORT`；只有回调成功且 `Enable` 为真才能使用 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] |
| 声明的深度 | 驱动应把 `MaxHwQueuedFlips` 设为大于 1 的值；`HwQueuedFlipCaps` 目前留给系统用，驱动不应使用 | 同上 |
| 前提 | 正式发布的驱动要打开硬件调度（HAGS），基本硬件翻转队列才能启用 | 同上 |
| 时刻的单位 | 系统用 `KeQueryPerformanceCounter` 的 CPU 计数传目标帧时刻，也按同一单位解释实际帧时刻 | 同上 |
| 时刻的单调 | 一次翻页请求里每一个多平面叠加平面的目标时刻，都不小于该平面已排队的目标时刻 | 同上 |
| 按时刻执行 | 驱动应按"系统正好在 `TargetFlipTime` 提交了同一次调用、同样的标志与参数"处理 | 同上 |
| 多个已到时 | 有多个项已到期时，显示队列取最近入队的已到期项显示，其余按取消处理，日志条目的时间戳写 `DXGK_HWFLIPQUEUE_TIMESTAMP_CANCELLED` | 同上 |
| 重试 | 队列里有未处理的翻页而排不进硬件时返回 `STATUS_RETRY` 并把 `HwFlipQueueDrainNeeded` 置 1；要等全部平面时同时置 `HwFlipQueueDrainAllPlanes`；在设备中断级重交时 `PrePresentNeeded` 置 0。在没有待处理的翻页时仍返回 `STATUS_RETRY`，系统视为无效参数 | 同上 |
| 深度的含义 | `MaxHwQueuedFlips` 只反映简单地址翻页的最大排队数；更复杂的翻页（例如改平面配置）用 `STATUS_RETRY` 机制 | 同上 |
| 中断目标 | 目标为 `UINT64_MAX` 表示此后不需要中断，为 0 表示每个垂直同步都要；其它取值下，当前扫描的编号不小于目标时上报；多平面时任一层要求就上报。`DxgkDdiSetInterruptTargetPresentId` 在设备中断级调用，必须总是返回成功 | 同上；[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setinterrupttargetpresentid] |
| 两段式关中断 | 最后一个平面把目标设为 `UINT64_MAX` 时，驱动关中断但保留相位（`DXGK_VSYNC_DISABLE_KEEP_PHASE`）；约两个周期后系统再以 `DXGK_VSYNC_DISABLE_NO_PHASE` 调 `ControlInterrupt` | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] |
| 取消 | 已经送进显示硬件的一笔按通常方式完成；还在队列里的项可以同步取消，`PresentIdCancelled` 写这一段的第一项。同步取消的范围必须连续，并包含驱动最后收到的编号；成组的多平面翻页各平面的处理必须相同。`DxgkDdiCancelFlips` 返回 `STATUS_NOT_IMPLEMENTED` 时系统改调 `DxgkDdiCancelQueuedFlips`，后者必须总是返回成功 | 同上；[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_cancelflips]；[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_cancelqueuedflips] |
| 日志缓冲 | 系统在某层第一次翻页之前给出日志缓冲；没有未完成的请求时可以销毁，之后再给新的。日志是环形缓冲，写完最后一项之后回到第 0 项。`LogBufferAddress` 为 `NULL` 时这个 DDI 必须返回 `STATUS_SUCCESS`。`DxgkDdiSetFlipQueueLogBuffer` 在 PASSIVE 调用 | 同上；[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setflipqueuelogbuffer] |
| 日志条目 | `PresentTimestamp` 为 `DXGK_HWFLIPQUEUE_TIMESTAMP_CANCELLED`（0）表示这一笔被取消、从未显示；大于 0 表示扫描开始的时间 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_flipqueue_log_entry] |
| 日志的更新时机 | 最晚在"需要中断的那一笔的垂直同步处理"与"系统显式调 `DxgkDdiUpdateFlipQueueLog`"两者中较早的一个。后者在设备中断级、与第 3 版设扫描地址同一同步类，必须总是返回成功 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue]；[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_updateflipqueuelog] |
| 完成上报 | 类型 18（`DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3`）的 `VidPnTargetId` 与 `PhysicalAdapterMask` 与第 2 版同义；每层一项 `{LayerIndex, FirstFreeFlipQueueLogEntryIndex}` | 同上 |
| 模式切换与电源 | 系统保证在模式切换或关显示器之前，队列里已排队的翻页已经完成或取消 | 同上 |
| 时刻伴随所有翻页 | 适配器启用硬件翻转队列之后，所有翻页调用都带时间戳；系统忽略 `MaxQueuedMultiPlaneOverlayFlipVSync` | 同上 |
| 呈现时长 | 系统只在前面的翻页完成之后，才提交带新 `Duration` 的翻页 | 同上 |
| 间隔换算时刻 | `TargetFlipTime = PreviousFlipStartVSyncTime + (PreviousFlipPresentInterval * FixedRefreshRate) - (FixedRefreshRate / 2)`，式中 `FixedRefreshRate` 是一帧的长度 | 同上 |

## 系统允许 `HWFLIPQUEUE` 的条件

驱动在 `StartDevice` 里向系统查询能否打开 `DXGK_FEATURE_HWFLIPQUEUE`，系统只回答允许或不允许。本节写系统按什么回答、本系统版本上的回答，以及区分原因要取的读数。

### 查询的两条路

| 项 | 内容 | 出处 |
|---|---|---|
| 特性号 | `DXGK_FEATURE_HWFLIPQUEUE` 是驱动类（类别 0）的第 1 号，特性号的数值是 1；注册表覆盖的子键名按十进制写，即 `1` | [SDK: shared/d3dukmdt.h:2100、2124-2125、2130、2209] |
| 版本 | 头文件没有按特性定义的版本宏。特性的版本区间由系统的描述表与驱动的回答协商；文档的调试器样例表里 `HWFLIPQUEUE` 是 `Supported Yes`、版本区间 1～1、`Negotiate`，样例没有写出系统版本 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/querying-wddm-feature-support-and-enablement.md:189-205] |
| 3.0 档的路 | `DxgkCbQueryFeatureSupport`：驱动传入 `DriverSupportState`，系统只回 `Enabled`。系统怎样决定，文档只写"based on a number of factors"；从 WDDM 3.2 起这个回调由系统特性接口取代 | [SDK: shared/d3dkmdt.h:2145-2163]；[SDK: shared/d3dkmddi.h:10184-10195]（`DXGKARGCB_QUERYFEATURESUPPORT`）；[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkcb_queryfeaturesupport.md:47、63] |
| 3.2 档的路 | 系统特性接口的 `IsFeatureEnabled` 回 `Enabled`、`Version`、`KnownFeature`、`SupportedByDriver`、`SupportedOnCurrentConfig`；系统另经驱动的 `QueryFeatureSupport` 查询驱动支持，入参带 `AllowExperimental`。驱动经 `DxgkDdiQueryInterface(GUID_WDDM_INTERFACE_FEATURE)` 交出 `DXGKDDI_FEATURE_INTERFACE`，`QueryFeatureSupport` 是其中的函数；这几个类型与 GUID 在头文件里都只在 `DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_2` 时定义，WDK 文档写这一套查询从 WDDM 3.2 起提供 | [SDK: shared/d3dukmdt.h:2248-2265]；[SDK: shared/d3dkmddi.h:10746-10754]（`DXGKARG_QUERYFEATURESUPPORT` 的 `AllowExperimental`）；[SDK: km/dispmprt.h:429-459、1389、1586-1596、1656]；[SDK: shared/d3dkmddi.h:10439、11225]；[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/querying-wddm-feature-support-and-enablement.md:18、91-116] |
| 驱动不交出特性接口时 | 系统在 `StartDevice` 之前先向驱动要 `GUID_WDDM_INTERFACE_FEATURE` 第 2 版，失败再要第 1 版，都失败时装一个只认 0～5 号旧标志的回退桩；对驱动的要求是至少实现第 1 版。1 号 `HWFLIPQUEUE` 在 0～5 号之内。旧标志从哪里来（例如是否取驱动经 `DxgkCbQueryFeatureSupport` 报的支持状态）、回退桩对 1 号回答什么，反汇编记录都没有写出，查不到 | dxgkrnl 反汇编，见[驱动类特性的通用判定](../../../external/dxgkrnl/adapter-startup.md#驱动类特性的通用判定)的"驱动特性接口与实验特性校验"一行 |
| 本驱动交出特性接口的级别 | 只有级别 32 编入特性接口：`driver/feature.c` 的 `RkgFeatureQuerySupport`、`RkgFeatureProvideInterface` 在 `#if RKG_DDI_LEVEL >= 32` 内，`driver/ddi_misc.c` 的 `RkgDxgkQueryInterface` 也只在同一条件下认 `GUID_WDDM_INTERFACE_FEATURE`。级别 30 的驱动对这个 GUID 返回不支持。系统是否因此装上一行的回退桩未判定 [推断]：反汇编记录只写了查询次序，没有写系统对 3.0 档驱动是否同样来要这个 GUID；能判定的读数是开发板日志里有没有这个 GUID 的查询行（见下文"可能的原因"表第 3 行） | `driver/feature.c`、`driver/ddi_misc.c` |
| 驱动的支持状态 | `DXGK_FEATURE_SUPPORT_EXPERIMENTAL`（1）、`STABLE`（2）、`ALWAYS_ON`（3，驱动离开该特性不能工作）；不支持的特性不调这个回调 | [SDK: shared/d3dkmdt.h:2147-2163] |
| 本驱动的取值 | 3.0 档恒报 `STABLE`（`RkgFeatureQueryOsEnabled`，`driver/feature.c`）。这一路系统只回 `Enabled`；日志行 `feature: … ver <v> known <k> drv <d> cfg <c> via qfs` 的四项由驱动填写（`ver`、`known`、`drv` 恒为 1，`cfg` 等于 `Enabled`），不是系统的回答 | `RkgFeatureProbe`（`driver/feature_calc.c`） |

### 系统的判定

| 条件 | 内容 | 出处 |
|---|---|---|
| 判定次序 | 系统依次核对：系统侧支持、驱动支持、当前配置支持、版本交集、依赖支持，全部成立后再核对依赖已启用与配置启用位；任一项不成立都回 `Enabled` = 0 | dxgkrnl 反汇编，见[驱动类特性的打开判定](../../../external/dxgkrnl/adapter-startup.md#驱动类特性的打开判定) |
| 系统侧支持 | 系统按特性号单独判定：有的特性查询分级发布的功能开关，有的特性在代码里写死 0 或 1；注册表覆盖改不了这一项 | 同上 |
| 依赖 | 文档列出有依赖的特性是 `USER_MODE_SUBMISSION`、`HWSCH`、`NATIVE_FENCE`，依赖"hardcoded at compile time by the OS"；`HWFLIPQUEUE` 不在其中。反汇编记录写 0 号与 37 号的依赖数为 0、只有 4 号 `USER_MODE_SUBMISSION` 依赖 0 号与 37 号，与文档的列表不一致；1 号的依赖数没有单独写出 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/querying-wddm-feature-support-and-enablement.md:77-89]；dxgkrnl 反汇编，同上 |
| 硬件调度 | 正式发布的驱动要打开硬件调度，系统才允许基本硬件翻转队列。这是文档写的系统要求，不在静态依赖表里；本驱动只在硬件调度生效后才询问 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:85] |
| 实验与稳定 | 是否允许实验特性由系统按特性分别规定，内部开发版对全部特性允许，预发布版可能只对部分特性允许；正式版的缺省由构建分支决定。文档的样例在硬件翻转队列试做阶段报 `EXPERIMENTAL` | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/querying-wddm-feature-support-and-enablement.md:168-176、671-686]；[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:65-83] |
| 报 `STABLE` 的影响 | 系统只在"驱动报实验状态而 `AllowExperimental` 为 0"时拒绝；报 `STABLE` 不经这一项。改报 `EXPERIMENTAL` 只会多一个被拒的条件，在正式版上还要另设 `AllowExperimental` = 1 [推断] | dxgkrnl 反汇编（3.2 档接口一路），同上；3.0 档一路沿用同一规则是推断 |
| 注册表覆盖 | 适配器软件键 `…\<设备号>\Features\<十进制特性号>` 下的 `Enabled`（DWORD，0 或 1；WDK 文档写"Overrides OS support for the feature"，只覆盖系统一侧的支持，不强制打开）、`MinVersion` 与 `MaxVersion`（只能收窄）、`AllowExperimental`（DWORD，0 或 1）。只用于开发与测试，驱动的 INF 不得写这些键 | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/querying-wddm-feature-support-and-enablement.md:126-176] |
| 覆盖的范围 | 反汇编所见：`Enabled` 只改配置启用位，改不了系统侧支持；改了软件键之后，要移除并重新添加设备（例如重启 GPU 设备）才重建特性数据库 | dxgkrnl 反汇编，同上 |
| 两种说法不一致 | 上两行对 `Enabled` 的作用说法相反：WDK 文档说它覆盖系统侧支持，反汇编记录说它只改配置启用位、改不了系统侧支持。本文不判哪一方为准，两种都保留为待区分：按 WDK 文档，系统侧支持为 0 时设 `Enabled` = 1 能使回答变为 1；按反汇编，只有缺省启用位为 0 时才能。能区分的证据是 dxgkrnl 配置函数里 `Enabled` 写入的是哪个字段（反汇编，映像见 [dxgkrnl 与 dxgmms2](../../../external/dxgkrnl/README.md)） | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/querying-wddm-feature-support-and-enablement.md:140-142]；dxgkrnl 反汇编，同上 |

### 本系统版本上的回答

开发板实测（Windows 11 IoT 企业版 LTSC，Build 26100.ge_release.240331-1435，测试模式；驱动级别 3.0，走 `qfs`，`DriverSupportState` = 2，`HwSch` = 1、`HwFlipQueue` = 1）：

| 特性 | 系统回答 |
|---|---|
| `HWSCH` | `Enabled` = 1（`hwsch: switch 1, os allows 1 (query ok 1)`） |
| `KMD_SIGNAL_CPU_EVENT`、`SHARE_BACKING_STORE_WITH_KMD` | `Enabled` = 1 |
| `HWFLIPQUEUE` | `Enabled` = 0，回调成功（`feature: HWFLIPQUEUE os enabled 0 ver 1 known 1 drv 1 cfg 0 via qfs`） |

声明行因此写 `hardware flip queue not declared: os does not allow HWFLIPQUEUE (HwFlipQueue 1, hardware scheduling 1, os allows 0, mpo caps 1, level 3.0)`。

### 结论

已判定：

- 按 WDK 文档，驱动一侧的询问符合要求：在 `StartDevice` 里、硬件调度已获允许之后、以第 1 号特性询问，回调成功；`HWFLIPQUEUE` 没有文档列出的静态依赖；文档没有一项要求改报支持状态。这一条只按 WDK 文档判，不含反汇编记录对驱动特性接口的要求（见下文"推断"的第一条）。
- 回答出自系统的判定：回调本身成功，回 `Enabled` = 0。
- 级别 30 的驱动没有交出特性接口：`DxgkDdiQueryInterface(GUID_WDDM_INTERFACE_FEATURE)` 返回不支持（`driver/ddi_misc.c` 的 `RkgDxgkQueryInterface`）。这一条只是驱动一侧的事实。

推断（适用范围写明）：

- 系统对级别 30 的驱动同样来要 `GUID_WDDM_INTERFACE_FEATURE`、要不到时装只认 0～5 号旧标志的回退桩 [推断]。依据只有反汇编记录的查询次序与"均失败则安装回退桩"（见上文"驱动不交出特性接口时"一行），记录没有写这一次序是否对 3.0 档驱动同样执行。前半已由开发板读数证实（系统对级别 30 的驱动先要第 2 版、再要第 1 版，见下文"开发板读数"）；系统是否因此装回退桩、回退桩是否就是被拒的原因，仍未判定。

- 报 `STABLE` 不是被拒的原因 [推断]。依据只有 3.2 档特性接口一路的反汇编：实验状态的核对只针对报实验状态的驱动（[驱动类特性的通用判定](../../../external/dxgkrnl/adapter-startup.md#驱动类特性的通用判定)的"驱动特性接口与实验特性校验"一行）。本驱动走的 3.0 档 `DxgkCbQueryFeatureSupport` 一路没有反汇编记录，沿用同一规则是推断；这一条在 3.2 档一路成立，在 3.0 档一路未判定。

可能的原因，与能区分它们的下一项读数：

| 原因 | 现象 | 区分的读数 |
|---|---|---|
| 系统侧支持对 1 号回 0（写死，或分级发布的功能开关在本版本关着） | 按反汇编，注册表覆盖后仍为 0；按 WDK 文档，`Features\1\Enabled` = 1 之后回 1（两种说法见上文"两种说法不一致"一行）。3.2 档的 `IsFeatureEnabled` 预计回 `KnownFeature` 1、`SupportedByDriver` 1、`SupportedOnCurrentConfig` 1、`Enabled` 0 [推断] | dxgkrnl 的系统侧支持判定函数对 1 号的分支（反汇编，映像见 [dxgkrnl 与 dxgmms2](../../../external/dxgkrnl/README.md)）；开发板上 `Features\1\Enabled` = 1 之后的回答 |
| 描述表里 1 号的缺省启用位为 0 | 设 `Features\1\Enabled` = 1 并重启 GPU 设备后回 1 | 同上两项 |
| 3.0 档一路另有条件（交出接口、查询路径与 WDDM 版本三者未分开） | 级别 30 为 0，级别 32 为 1。级别 32 同时改了三样：交出特性接口、驱动的查询从 `DxgkCbQueryFeatureSupport`（`qfs`）改走系统特性接口（`iface`）、WDDM 版本从 3.0 升到 3.2。回 1 只说明三者之一或其组合起作用，不能单归因到"不交出特性接口" | 级别 30 的开发板日志：驱动对每次接口查询写一行 I 级的 `ddi: QueryInterface {94bb3993-c6c3-4da7-8949-a1138232e759} (WDDM feature) version <v> size <s> uid 0x<u> -> 0xc00000bb: not provided`（`driver/ddi.c` 的 `RkgLogQueryInterface`，接口名与原因取自 `driver/qiname.h` 的名表；`0xc00000bb` 是 `STATUS_NOT_SUPPORTED`）。日志里有这一行，说明系统对 3.0 档驱动也来要特性接口，`version` 一项是系统要的版本；没有这一行，说明系统在这一档不来要，回退桩一说不适用。级别 32 的驱动包在同一开关下的 `feature: HWFLIPQUEUE … via iface` 行，以及系统查询驱动时的 `feature: QueryFeatureSupport HWFLIPQUEUE (id 1) allow experimental <0\|1>` 行；见 [testing.md 第 3 步](testing.md#系统不允许%20`HWFLIPQUEUE`%20时的取证)。要把三者分开，见下文"在级别 30 交出特性接口的做法" |

开发板读数（级别 30，`HwSch` = 1、`HwFlipQueue` = 1；每改一次软件键后重启 GPU 设备再读）：

| 软件键 `Features\1` | `feature: HWFLIPQUEUE` 行 | `ddi: QueryInterface {94bb3993-…} (WDDM feature)` 行 |
|---|---|---|
| 不存在 | `os enabled 0 ver 1 known 1 drv 1 cfg 0 via qfs` | `version 2 size 56 … -> 0xc00000bb: not provided`，随后 `version 1 size 48 … -> 0xc00000bb: not provided` |
| `Enabled` = 1 | 同上 | 同上 |
| `Enabled` = 1、`AllowExperimental` = 1 | 同上 | 同上 |
| 删除后 | 同上 | 同上 |

- 四次的声明行都是 `hardware flip queue not declared: os does not allow HWFLIPQUEUE (HwFlipQueue 1, hardware scheduling 1, os allows 0, mpo caps 1, level 3.0)`。
- `Features\1\Enabled` = 1 与 `AllowExperimental` = 1 都改不了系统的回答。这与反汇编的说法一致（`Enabled` 改不了系统侧支持），与 WDK 文档"Overrides OS support"的说法不一致。上表第 2 行（缺省启用位为 0）不成立。
- 系统对 3.0 档驱动同样来要 `GUID_WDDM_INTERFACE_FEATURE`，先要第 2 版、再要第 1 版，次序与反汇编记录相同；驱动两次都回 `STATUS_NOT_SUPPORTED`。
- 结论：在级别 30 上，系统侧对 1 号的支持为 0，注册表覆盖无法改变。余下的路是驱动升到接口级别 3.2（上表第 3 行的级别 32 一路）。

本机参考查不到：

- 系统侧支持判定对 1 号的取值、描述表里 1 号的缺省启用位与版本区间：反汇编记录只写了 0、3、5、32、37 号。
- 回退桩对 1 号的回答，以及系统对 3.0 档驱动是否同样去要 `GUID_WDDM_INTERFACE_FEATURE`：反汇编记录只写了查询次序与"只认 0～5 号旧标志"。1 号在 0～5 号之内，但旧标志从哪里来查不到。后一项已由开发板读数判定：系统对 3.0 档驱动同样来要（见上文"开发板读数"）。
- 3.0 档驱动交出特性接口是否被允许（待查：系统是否接受 3.0 档驱动交出该接口）：WDK 文档写这一套查询从 WDDM 3.2 起提供，头文件只在 `DXGKDDI_INTERFACE_VERSION` 不低于 3.2 时定义这些类型与 GUID；文档与头文件都没有写 3.0 档驱动交出时系统怎样处理。

### 在级别 30 交出特性接口的做法

本节写怎样只改"交出特性接口"一样、把上表第 3 行的三者分开。这是推断的做法 [推断]，没有编译与上板验证；系统是否接受 3.0 档驱动交出该接口待查（见上一节），不得当作已可行。

- 头文件的限制：下列类型与 GUID 只在 `DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_2` 时定义，级别 30 编译时不可见。
  - `GUID_WDDM_INTERFACE_FEATURE` [SDK: km/dispmprt.h:429-459]；`DXGK_FEATURE_INTERFACE_VERSION_1` 与 `DXGKDDI_FEATURE_INTERFACE` [SDK: km/dispmprt.h:1389、1572、1586-1596、1656]。
  - `DXGKARG_QUERYFEATURESUPPORT`、`DXGKDDI_QUERYFEATURESUPPORT`、`DXGKARG_QUERYFEATUREINTERFACE`、`DXGKDDI_QUERYFEATUREINTERFACE` [SDK: shared/d3dkmddi.h:10439、10746-10767、10823-10843、11225]；指针类型 `PDXGKDDI_QUERYFEATURESUPPORT`、`PDXGKDDI_QUERYFEATUREINTERFACE` [SDK: shared/d3dkmddi.h:11489-11498]。
  - `DXGK_FEATURE_VERSION`（`UINT16`）[SDK: shared/d3dukmdt.h:2246-2248]。`DXGK_FEATURE_ID` 在 WDDM 2.6 的条件内 [SDK: shared/d3dukmdt.h:2096、2239]，级别 30 可见。
- 要改的 `#if`：`driver/feature.c` 开头 `#include <initguid.h>` 一处、"编译期核对"一段、`RkgFeatureQuerySupport`、`RkgFeatureQueryInterface` 与 `RkgFeatureProvideInterface` 所在的一段，各为 `#if RKG_DDI_LEVEL >= 32`；`driver/ddi_misc.c` 的 `RkgDxgkQueryInterface` 里认 `GUID_WDDM_INTERFACE_FEATURE` 的一处同样为 `#if RKG_DDI_LEVEL >= 32`。这几处放宽到级别 30。驱动向系统取特性接口、按 `iface` 查询的一段不放宽，级别 30 仍按 `qfs` 查询，WDDM 版本仍为 3.0：三样里只改交出接口一样。
- 本地定义：级别低于 32 时，在一个本项目的头文件里以本项目前缀另取名字（避免与头文件同名），按上列头文件逐字段定义同布局的结构与函数类型：特性版本（`UINT16`）、查询支持的入出参（`FeatureId`、`MinSupportedVersion`、`MaxSupportedVersion`、`AllowExperimental`、`SupportedByDriver`、`SupportedOnCurrentConfig`）、查询接口的入出参（`FeatureId`、`Version`、`InterfaceSize`、`Interface`）、两个函数类型与接口结构（`Size`、`Version`、`Context`、`InterfaceReference`、`InterfaceDereference`、`QueryFeatureSupport`、`QueryFeatureInterface`）；GUID 用 `DEFINE_GUID` 按 [SDK: km/dispmprt.h:429-459] 的值另起名字定义一次。级别 32 时这些名字直接取头文件的类型。
- 布局核对（`C_ASSERT`）：两档都核对按 ARM64 自然对齐计算的绝对值：接口结构 48 字节（`driver/feature.h` 的 `RKG_FEATURE_INTERFACE_SIZE_V1`），`QueryFeatureSupport` 偏移 32、`QueryFeatureInterface` 偏移 40；查询支持的入出参 12 字节，`AllowExperimental`、`SupportedByDriver`、`SupportedOnCurrentConfig` 偏移 8、9、10；查询接口的入出参 16 字节，`InterfaceSize` 偏移 6、`Interface` 偏移 8。级别 32 另核对本地类型与头文件类型的 `sizeof` 与逐字段 `FIELD_OFFSET` 相等，保证两档用的是同一份布局。绝对值按对齐规则计算，以编译时的 `C_ASSERT` 为准。
- 待查：系统是否接受 3.0 档驱动交出该接口。依据缺口：WDK 文档与头文件没有写 3.0 档驱动交出时系统怎样处理（见上一节）；开发板上能看到的是级别 30 的 `ddi: QueryInterface … (WDDM feature)` 行的返回值由 `0xc00000bb` 变为 0 之后，`feature: QueryFeatureSupport HWFLIPQUEUE (id 1) …` 行是否出现。
- 正式版对 1 号的 `AllowExperimental` 缺省值：文档写"branch-defined"。
- 正式发布的驱动之外（测试签名）是否放宽硬件调度这一前提：文档只写"isn't officially supported"。

## VOP2 的排队深度

VOP2 的配置寄存器是两套（Ping-Pong）：一帧内写的配置在下一次垂直同步生效。

| 事实 | 含义 | 出处 |
|---|---|---|
| 两套配置 | VOP 的配置寄存器是乒乓配置：一帧里写下的配置在下一个帧开始生效 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:698-711] |
| 提交位 | `SYS_CTRL_REG_CFG_DONE` 的 `reg_load_global0_en`～`global3_en`：写这一寄存器把镜像寄存器拷进实际寄存器，此后每帧开始时更新 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:4277-4400] |
| 端口中断 | `SYS_CTRL_PORT0_INTR_EN`（`0xA0`）bit5 `intr_en_fs_field`、bit0 `intr_en_fs`；状态寄存器 bit5 是场开始中断状态、bit0 是帧开始中断状态 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:6597-6732] |

- `intr_en_*` 只是中断开关，时序由 VP 的时序与待机位控制。位名与用途见[垂直同步中断的硬件事实](../vsync/platform.md#中断位)。
- 驱动在帧开始（场）中断里读 `REG_CFG_DONE`，本口位已清才把这一笔记成生效。做法照 Linux `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2347-2358]`。
- TRM 没有写帧开始（场）中断在一帧的第几行触发。本模块把这次中断取到的计数记作新一帧开始扫描的时刻 [推断]，误差不超过一帧的消隐期。
- TRM 也没有写镜像寄存器要在帧开始之前多久写完：`reg_load_global*_en` 只写"此后每帧开始时更新"，没有给写入到锁存之间需要的时间 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:4277-4400]。因此写入离帧开始很近时是否赶上当次锁存只能实测。开发板实测里写入在帧开始之后约 0.1 ms 的翻页都在下一次帧开始显示，驱动侧晚为 0（见下节）。

结论：硬件只能深一级排队，系统提前交来的未来帧只能由驱动保存。本模块的队列是驱动侧的软件队列，没有参考实现：Linux 主线一次 atomic 提交写一笔 `CFG_DONE`，帧开始时发完成事件 `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2020-2038]`。

## 开发板实测值

| 项目 | 值 |
|---|---|
| `QueryPerformanceFrequency` | 24000000（24 MHz，`Stopwatch.Frequency` 同样报 24000000） |
| 同步频率 | 14.94 s 增 898 次，约 60.1 次/秒 |
| 1080p60 一帧的计数 | 400000（24 MHz ÷ 60） |
| 按实测折算的一帧计数 | 399287（898 帧 14.94 秒） |
| 没声明时第 3 版调用的 `TargetFlipTime` 与 `Duration` | 都是 0 |
| 打开硬件调度后的第 3 版平面行 | `ctx 1`、`hContext` 为 0、`max immediate line 4294967295` |
| 原始参数行的 `target flip time` | 118376834508（一笔），相邻三笔按 399998 个计数等距 |
| 已声明硬件翻转队列时系统交来第 3 版翻页的时刻 | 目标所在的那次帧开始之后约 0.1 ms（约 2400 个计数，第 4 笔 1743）；目标比那次帧开始早约 198500 个计数（约半帧） |
| 第 3 版入口的 IRQL | 11（设备中断级） |
| 确认时刻减按写入时刻推出的下一次帧开始 | −7～+42 个计数 |
| 一个设备实例的已显示笔数与两项晚 | 源 0 层 0：已显示 156，系统交来晚 28，驱动侧晚 0；源 0 层 1：280、184、0；源 1 层 0：201、59、0 |
| `d3d11probe -hwfq` 间隔 2 的一段 | 队列入队与回放各 95 笔、全部按时显示；只在中断目标到达的那一帧上报类型 18 时，探针的显示间隔核对 1/95 合格 |

逐笔读数（源 0 层 1，名义帧长 400000；单位都是 `KeQueryPerformanceCounter` 的计数，取自同一次运行，开发板实测）：

| 笔 | 目标时刻 | 写入之后的第一次帧开始 | 确认时刻 | 帧长 | 写入离上一次帧开始 |
|---|---|---|---|---|---|
| 1 | 135889245154 | 135889702144 | 135889702186 | 399924 | 143108 |
| 2 | 135890431423 | 135890902231 | 135890902252 | 399987 | 129444 |
| 3 | 135891222591 | 135891702226 | 135891702219 | 399987 | 120610 |
| 4 | 135891503739 | 135892102199 | 135892102234 | 399980 | 1743 |
| 16 | 135896306458 | 135896902232 | 135896902260 | 399987 | — |

- 十六笔都是系统交来晚、没有一笔驱动侧晚：写入之后的第一次帧开始都晚于目标之后的第一次帧开始，确认都在写入之后的第一次帧开始。
- 第 4 笔起系统在帧开始之后约 0.1 ms 交来，目标比那次帧开始早半帧，符合间隔换算的式子：系统在垂直同步的 DPC 里处理完上一笔的完成，才交下一笔（[系统何时交下一笔](../../../external/dxgkrnl/flip-vsync.md#垂直同步的上报)）。
- 第 1～3 笔在一帧的中间交来（写入离上一次帧开始 120610～143108 个计数），目标都约等于写入时刻减半帧，即系统按"立即显示"给的目标 [推断]；按目标都要等到下一次帧开始，同样记系统交来晚。
