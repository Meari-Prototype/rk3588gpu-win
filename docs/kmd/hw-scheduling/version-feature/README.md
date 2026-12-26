---
id: KMD-HWS-VER
title: 接口版本与特性握手
paths:
  - driver/ddi.c
  - driver/ddi_ctx.c
  - driver/ddi_misc.c
  - driver/qai.c
  - driver/device.c
  - driver/feature.c
  - driver/feature.h
  - driver/feature_calc.c
  - driver/render.h
  - driver/hwq.h
  - driver/hwq_calc.c
  - driver/rk3588gpu.vcxproj
  - test/hosttest_core.c
  - tools/kmtprobe.c
  - test/compile-kernel-one.ps1
---
# 接口版本与特性握手

Windows 的硬件调度（HAGS）要求驱动报 WDDM 2.7 以上。本模块管三件事：声明接口版本、读开关 `HwSch`（缺省报告支持，写 0 关）决定要不要声明硬件调度、向系统询问它允不允许。声明之后，节点元数据的三个位由本模块填。

## 职责

- 声明接口版本。生成驱动包用的缺省级别是 30（WDDM 3.0、接口版本 `0xF003`）；直接编工程不传级别时，工程文件的缺省同样是 30。其余档由 `-DdiLevel` 选 27、29、31、32，五档都由 `driver/ddi.c` 的 `C_ASSERT` 锁死。
- 在 `DRIVERCAPS` 与 `WDDMDEVICECAPS` 两处报与级别对应的 `DXGKDDI_WDDMv*`：30 档是 `0x3000`，29 档是 `0x2900`，32 档是 `0x3200`，27 档是 `0x2700`（`driver/qai.c` 的两处 `WDDMVersion`，值取 `driver/ddilevel.h` 的 `RkgDdiLevelWddmVersion`）。
- 核对 2.7 带来的结构变化，让现有应答不受影响。差量见下文"2.7 的结构差"。
- 日志里打出版本：`loaded` 行、`add device` 行、`start device` 行都写出当前级别名字，`loaded` 行与 `start device` 行另写出驱动声明的接口版本值。
- 读开关 `HwSch`：`DriverEntry` 在 `DxgkInitialize` 之前先读服务键的持久状态键，没有再读 `Parameters` 下的同名 DWORD（`driver/feature.c` 的 `RkgHwSchReadSwitch`）。没有这个值或写 1 时按缺省报告支持（询问系统、系统允许时声明）；写 0 才关。读到 2 是一次性打开：驱动把 0 写回持久状态键，这一次加载按 1 处理；`Parameters` 里的 2 不改。注册值到判定用的取值的换算在 `driver/hwq_calc.c` 的 `RkgHwSchRegMap`，归一在同文件的 `RkgHwSchNormalize`。一次性开关的写回与失败处理见[上下文挂起恢复与引擎复位](../suspend-reset/README.md)的"开关 HwSch"一节。
- 向系统询问：没有这个值、开关取值 1、2 或 3 时，`StartDevice` 调 `RkgFeatureQueryOsEnabled`（`driver/device.c` 的 `GpuHwSchHandshake`）。3.2 档采用系统特性接口，取不到时按编译级别退回 `qfs`（2.9 起）或 `ife`（2.7），并写一行 `feature: HWSCH os enabled <0|1> … via <路>`。
- 声明支持：没有这个值或开关取值 1、2（一次性开关已写回 0）且系统允许时，仅在节点 0（`GPU CSF`）的节点元数据报 `ContextSchedulingSupported` = 1、`RingBufferFenceRelease` = 1、`MaxInFlightHwQueueBuffers` = 0（`driver/ddi_misc.c` 的 `GetNodeMetadata` 调 `RkgHwSchNodeFlags`）`[SDK: shared/d3dkmdt.h:1969-2000]`。视频节点（节点 1 起）的三个调度标志位恒报 0，按 WDDM 混合调度继续由驱动软件调度（见[节点与上下文](../../../video/engine/nodes/design.md)）。
- 这个位还有第二个作用：系统看到节点声明了上下文调度后，会拒绝不带 `HwQueueSupported` 的用户态上下文（`D3DKMTCreateContextVirtual` 返回 `0xC0000001`）。用户态驱动因此必须按系统是否打开硬件调度给 `D3DKMT_CREATECONTEXTVIRTUAL.Flags` 补 `0x10`，条件见[硬件上下文与硬件队列](../hw-queues/README.md)的"用户态建上下文的系统条件"。
- 用户态核对：`kmtprobe -wddm27caps` 用 `D3DKMTQueryAdapterInfo` 读 `D3DKMT_WDDM_2_7_CAPS`，打印系统一侧的三个位。用法见 [内核测试工具](../../../testing/board/kmt-tools/README.md)。

## 开关 HwSch 与特性握手

`HwSch` 是开关：先读服务键的持久状态键，没有再读 `Parameters` 下的同名 DWORD。驱动只在 `DriverEntry` 读它一次，之后要重载驱动。没有这个值或写 1 时按缺省报告支持（DDI 表挂上、`StartDevice` 询问系统、系统允许时声明）；写 0 才是关。读到 2 后驱动把 0 写回持久状态键，这一次加载按 1 处理；`Parameters` 里的 2 不改。`StartDevice` 取同一份值，不重新读注册表。DDI 表也由这个值决定：缺省、取值 1、已写回 0 的 2 时挂硬件调度一族的 14 项，其余取值全部保持 NULL，见[硬件调度](../README.md)的开关与挂表。

| 取值 | 询问系统 | 声明支持 | 挂硬件调度 DDI | 说明 |
|---|---|---|---|---|
| 没有这个值 | 是 | 系统允许时 | 是 | 缺省：报告支持。写 0 才是关。INF 写 1，与这只差一个显式值 |
| 0 | 否 | 否 | 否 | 显式关闭。DDI 表、节点元数据与 `CreateContext` 与没有这个模块时相同 |
| 1 | 是 | 系统允许时 | 是 | 每次加载都打开 |
| 2 | 是 | 系统允许时 | 是 | 一次性打开：驱动先把注册值写回 0，这一次加载按 1 处理；写不进去时这一次按 0 处理 |
| 3 | 是 | 否 | 否 | 只把系统回答记进日志，用来探查本机允不允许 |
| 其它值 | 否 | 否 | 否 | 按 0 处理，并写一行 `W` 写出取值 |

判定由 `driver/hwq_calc.c` 的纯函数 `RkgHwSchPlan` 给出，主机单测按同一个函数核对。判定顺序固定为开关、查询是否成功、系统回答；查询失败时系统回答不采用，原因单列 `the OS feature query failed`。

| 判定结果 | 声明支持 | 日志 |
|---|---|---|
| 开关为 0 | 否 | 不写。DDI 表、节点元数据与 `CreateContext` 与没有这个模块时相同 |
| 没有这个值 | 是（系统允许时） | `I hwsch: no Parameters\HwSch (default): start device asks the OS and declares hardware scheduling if the OS allows it; write 0 to turn it off …`，随后与开关 1 相同 |
| 开关值不在 0、1、2、3 | 否 | `W hwsch: switch <v> from Parameters\HwSch is not 0, 1, 2 or 3 -> treated as 0 …` |
| 开关 3 | 否 | `I feature: HWSCH os enabled <0\|1> …`、`I hwsch: switch <v>, os allows <0\|1> (query ok <0\|1>)`、`I hwsch: hardware scheduling not declared: switch 3: query the OS only, no support declared` |
| 开关 1、系统允许 | 是 | 上面两行加 `I hwsch: hardware scheduling declared on node 0 …`。开关 2 已写回 0 时与开关 1 相同 |
| 开关 1、系统不允许 | 否 | 上面两行加 `… not declared: the OS does not allow hardware scheduling` |
| 开关 1、查询失败 | 否 | `W feature: HWSCH not enabled: the <路> query failed (status 0x<c000…>) …` 与 `W hwsch: switch 1, os allows 0 (query ok 0)` 与 `… not declared: the OS feature query failed` |

- 声明支持后，节点 0 的三个位由 `RkgHwSchNodeFlags` 填（`driver/hwq_calc.c`），视频节点（节点 1 起）在 `GetNodeMetadata` 中三个位恒为 0（软件调度，不建硬件队列，建上下文若误带 `HwQueueSupported` 由 `RkgCreateVideoContext` 拒绝并返回 `STATUS_NOT_SUPPORTED`）。`MaxInFlightHwQueueBuffers` 报 0：微软文档说这个字段是硬件调度器交给内核驱动的最多命令缓冲数，0 表示不设上限 `[网页: learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ns-d3dkmdt-_dxgk_nodemetadata_flags（"A value of zero indicates no limit"）][SDK: shared/d3dkmdt.h:1989]`。
- 没声明支持时三个位全 0，节点元数据与升版本之前相同。
- 硬件调度 DDI 挂在缺省（没有这个值）、开关 1 与已写回 0 的开关 2 上。开关为 0、3 或写回 0 失败的 2 时 `CreateContext` 遇到 `HwQueueSupported` 返回 `STATUS_NOT_SUPPORTED`，日志写出开关、系统回答与声明状态三项（`driver/ddi_ctx.c` 的 `RkgCreateUserContext`、`RkgCreateNullContext`）。
- 缺省报告：驱动不再用开关决定"要不要报支持"。缺省（`Parameters\HwSch` 没有这个值，INF 写的是 1）就向系统报支持并询问，写 0 才是不报、不问。
- 握手与缺省启用位：参与握手的是驱动类特性 `DXGK_FEATURE_HWSCH`（`DXGK_DRIVER_FEATURE_HWSCH` 的宏，`DXGK_FEATURE_ID` 的低 28 位是 `DXGK_DRIVER_FEATURE_*` 的号）`[SDK: shared/d3dukmdt.h 的 DXGK_DRIVER_FEATURE、DXGK_FEATURE_ID]`。3.2 档驱动在 `DXGKDDI_FEATURE_INTERFACE.QueryFeatureSupport`（入参 `DXGKARG_QUERYFEATURESUPPORT`）里回答支持与版本；2.9～3.1 档调 `DxgkCbQueryFeatureSupport`（`DXGKARGCB_QUERYFEATURESUPPORT`），参数 `DriverSupportState` 写 2；2.7 档调 `DxgkCbIsFeatureEnabled`，三条路见下一节。
- 报的支持级别是 `DXGK_FEATURE_SUPPORT_STABLE`（2），不是 `DXGK_FEATURE_SUPPORT_ALWAYS_ON`（3）：前者表示驱动支持、由系统设置与系统策略决定是否打开；后者表示驱动离开这个特性就不能工作，会盖住系统设置。这一档的四个取值是 `DXGK_FEATURE_SUPPORT_ALWAYS_OFF`、`_EXPERIMENTAL`、`_STABLE`、`_ALWAYS_ON` `[SDK: shared/d3dkmdt.h 的 DXGK_FEATURE_SUPPORT_*]`。
- "缺省是否启用"由握手给出，驱动不自定：系统按自己的缺省策略把结论放在 `D3DKMT_WDDM_2_7_CAPS.HwSchEnabledByDefault`，当前是否打开放在同结构的 `HwSchEnabled`（2.9 起同一结论对应 `D3DKMT_WDDM_2_9_CAPS.HwSchSupportState` 与 `HwSchEnabled`）`[SDK: shared/d3dkmdt.h 的 D3DKMT_WDDM_2_7_CAPS、D3DKMT_WDDM_2_9_CAPS]`。驱动只在系统回 `Enabled = TRUE` 时启用 `HwSchActive` `[SDK: shared/d3dukmdt.h 的 DXGK_FEATURE_ID（"only enable the feature if the OS returned Enabled=TRUE"）]`。
- 系统文档：`ext-src/windows-driver-docs/windows-driver-docs-pr/display/querying-wddm-feature-support-and-enablement.md` 第 91～97 行（握手与 `DXGKDDI_FEATURE_INTERFACE`）、第 99～116 行（三条查询与 `DXGK_ISFEATUREENABLED_RESULT`）、第 140～142 行（`Features\<id>\Enabled` 只覆盖系统一侧的支持，驱动一侧的握手仍要做）、第 233～250 行（`!dxgkdx.feature state` 的 `Enabled` / `Driver` / `Config` 三列）。
- 用户态读同一结论：`kmtprobe -wddm27caps`、`kmtprobe -wddmcaps` 打 `HwSchSupported`、`HwSchEnabled`、`HwSchEnabledByDefault` 与 2.9 的 `HwSchSupportState`。切片 `KMD-HWS-VER:default-on` 只用读数之间的关系判（声明了就该 `HwSchEnabled=1`、节点 0 报 `sched 1/1/0`；系统不允许就该 `HwSchEnabled=0`、节点 0 报 `0/0/0`），不写死这台机器上系统会怎么开。

## 系统侧查询的三条路

硬件调度只是这个查询的一个使用者。`StartDevice` 取得回调表后先调 `RkgFeatureGetSystemInterface`，再按下面的顺序选一条路查询（`driver/feature.c`）：

| 编译级别 | 用的接口 | 系统回答取哪个字段 | 日志里的路 |
|---|---|---|---|
| 32，且 `DxgkCbQueryServices(DxgkServicesFeature)` 成功 | `DXGK_FEATURE_INTERFACE.IsFeatureEnabled` | `DXGK_ISFEATUREENABLED_RESULT` 的 `Enabled`、`Version`、`KnownFeature`、`SupportedByDriver`、`SupportedOnCurrentConfig` | `iface` |
| 32 取不到接口，或 29、30、31 | `DxgkCbQueryFeatureSupport` | `DXGKARGCB_QUERYFEATURESUPPORT.Enabled` | `qfs` |
| 27 | `DxgkCbIsFeatureEnabled` | `DXGKARGCB_ISFEATUREENABLED.Enabled` | `ife` |

- 每次查询写一行固定格式：`feature: <特性名> os enabled <0|1> ver <v> known <0|1> drv <0|1> cfg <0|1> via <iface|qfs|ife>`。不允许或失败时再写一行原因，同一原因只写第一次（`driver/feature.c`）。
- 特性表有 13 行：驱动类特性的 0～5 与 31～37。五行会报支持：`HWSCH` 看归一后的开关是不是 1（没有这个值按 1）；`HWFLIPQUEUE` 看开关 `Parameters\HwFlipQueue` 为 1 且[硬件翻转队列](../../../display/scanout/hw-flip-queue/README.md)已就绪（`RKG_HWFQ_READY` 为 1）；`NATIVE_FENCE` 看开关 `FeatureProbe` 的位 0 为 1；`KMD_SIGNAL_CPU_EVENT` 与 `SHARE_BACKING_STORE_WITH_KMD` 是已实现的特性、恒报支持。`HWFLIPQUEUE` 不报支持时的原因是 `switch Parameters\HwFlipQueue is not 1 or the hardware flip queue is not ready`。
- `iface` 一路的 `known`、`drv`、`cfg`、`ver` 来自系统的结果结构；`qfs` 一路按 `DriverSupportState` = 2（stable）询问，因此 `drv` 报 1、`ver` 报 1；`ife` 一路没有支持级别，`drv` 取本驱动特性表的值、`ver` 报 0。两种退回路的 `known` 都报 1，因为问的都是本驱动表里的特性（`driver/feature_calc.c` 的 `RkgFeatureProbe`）。
- `qfs` 的 `DriverSupportState` 固定传 2。开关 3 只询问、不声明支持，但这一路会把 2 告诉系统；若系统因此打开硬件调度而驱动没有挂队列 DDI，适配器可能无法启动。这个开关只用于排查，测完删掉 `[推断]`。
- 取不到系统接口时写一行 `W`：`feature: DxgkCbQueryServices(DxgkServicesFeature) -> 0x<状态码> …`，写出返回码、接口版本与大小。
- 开关 `FeatureProbe` 的位 0 为 1 时，`StartDevice` 用同一个入口再查一次 `NATIVE_FENCE`，日志同样是上面那一行（`driver/device.c`）。
- 2.7 能用 `DxgkCbIsFeatureEnabled` 询问硬件调度。这个回调在 `DXGKRNL_INTERFACE` 的 2.6 接口块里，`DXGK_FEATURE_HWSCH` 也在同一版本块里定义 `[SDK: km/dispmprt.h:2157-2160][SDK: shared/d3dukmdt.h:2096、2129、2193]`。
- 头文件另有一句"驱动要调 `QueryFeatureSupport` 报告支持级别，只有系统回 `Enabled = TRUE` 才启用"。那个回调在 2.9 接口块 `[SDK: shared/d3dukmdt.h:2181-2186][SDK: km/dispmprt.h:2166-2167]`。3.2 起两者都由特性接口取代 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/querying-wddm-feature-support-and-enablement]`。
- 开发板实测（接口 2.7 档）：回调成功（状态 0），但缺省、设系统开关 `GraphicsDrivers\HwSchMode` = 2 并重启、设适配器软件键 `Features\0` 的 `Enabled` 与 `AllowExperimental` 为 1，三种设法下系统都回答 `os allows 0`；驱动问过这个特性后 `HwSchSupported` 就是 1，只询问、不声明节点能力时也是。步骤与原文见[本模块的测试](testing.md)。
- 开发板实测（接口 30 与 32 档）：设 `HwSch` = 1，系统回答允许（`os allows 1`），节点报三个位，硬件调度整条路径可用。这是本驱动实际工作的档位；缺省级别 30 与此一致。
- 系统不允许的原因，2.7 的回调只给一个 `Enabled`。3.2 的特性接口多给"系统认不认识这个特性""驱动是否支持""当前配置是否支持"三项，日志里的 `known`、`drv`、`cfg` 就是这三项。上板时先看这三个值再决定要不要查系统开关。

## 2.7 的结构差

| 结构 | 2.6 | 2.7 | 影响 |
|---|---|---|---|
| `DRIVER_INITIALIZATION_DATA` | 1224 字节 | 1232 字节 | 末尾多一项 `DxgkDdiControlInterrupt3`（偏移 1224），已有项的偏移一个不动 `[SDK: km/dispmprt.h:2983-2986]` |
| `DXGK_PHYSICALADAPTERCAPS` | 24 字节 | 32 字节 | 末尾多 `VirtualCopyNodeIndex`（偏移 24），4 字节字段补齐到 8 字节 `[SDK: shared/d3dkmddi.h:2214-2216]` |
| `DXGK_DRIVERCAPS` | 584 字节 | 584 字节 | `MiscCaps` 多一位 `IndependentVidPnVSyncControl`，`WDDMVersion` 仍在偏移 336 `[SDK: shared/d3dkmddi.h:2473-2474]` |
| `DXGK_VIDMMCAPS` | 同一大小 | 同一大小 | 多一位 `IoMmuSecureModeRequired` `[SDK: shared/d3dkmddi.h:2279-2280]` |
| `DXGK_QUERYSEGMENTOUT4`、`DXGK_SEGMENTDESCRIPTOR4` | 40 与 96 字节 | 40 与 96 字节 | 2.7 没有给它们加字段 |

- 两个结构大小变化的地方都靠开头清零填表：`DRIVER_INITIALIZATION_DATA` 在赋值之前 `RtlZeroMemory`，因此 `DxgkDdiControlInterrupt3` 是 NULL；`DXGK_PHYSICALADAPTERCAPS` 在应答之前 `RtlZeroMemory`，因此 `VirtualCopyNodeIndex` 为 0（`driver/ddi.c` 的 `DriverEntry`、`driver/qai.c` 的 `RkgQaiPhysicalAdapterCaps`）。
- `VirtualCopyNodeIndex` 为 0 不等于声明了一个虚拟拷贝引擎节点：有没有这个节点由 `DXGK_PHYSICALADAPTERFLAGS.VirtualCopyEngineSupported` 决定，本驱动不置这一位 `[SDK: shared/d3dkmddi.h:2181-2182]`。
- `DxgkDdiControlInterrupt3` 在 2.7 可选。系统只在驱动挂上它时才调用它；本驱动没挂，`ControlInterrupt` 仍然使用 `[SDK: shared/d3dkmddi.h:4565-4591]`。系统不要求 2.7 的显示适配器挂这一项：没挂时适配器正常启动，桌面正常，回归 0 失败。
- 这些大小与偏移由 `driver/` 里的 `C_ASSERT` 锁住：头文件一改，驱动编不过。主机单测再按镜像结构把初始化表、`PHYSICALADAPTERCAPS`、`QUERYSEGMENT4` 的输出与段描述计算一遍（`test/hosttest_core.c` 的 H34 一节）。`DXGK_DRIVERCAPS` 不镜像：它有二十多个子结构与位域，镜像要写上百行；它的 584 字节与 `WDDMVersion` 偏移 336 只在驱动构建的 `C_ASSERT` 里核对。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 硬件上下文与硬件队列的建毁 | [硬件上下文与硬件队列](../hw-queues/README.md) |
| 提交入队、进度栅栏、完成上报 | [硬件队列提交与进度栅栏](../hwq-submit/README.md) |
| 优先级带与调度属性 | [优先级带与调度属性](../priority-bands/README.md) |
| 能力查询的其余类型（内存段、页表格式、性能数据） | [适配器能力报告](../../lifecycle/adapter-caps/README.md) |
| DDI 表的其余项与挂表顺序 | [驱动入口与 DDI 表](../../lifecycle/driver-entry/README.md) |
| 组、槽位与时间片 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/ddi.c`、`driver/ddi_ctx.c`、`driver/ddi_misc.c` | 版本宏的回退定义、`C_ASSERT`、`Init.Version`、`loaded` 行与 `DriverEntry` 的挂表（`ddi.c`）；`GetNodeMetadata` 的三个位（`ddi_misc.c`）；`CreateContext` 的拒绝原因（`ddi_ctx.c`） |
| `driver/feature.c` | `RkgHwSchReadSwitch`（读开关）、`RkgHwSchLoadValue`（给 `DriverEntry` 与 `StartDevice` 取值） |
| `driver/qai.c` | 两处 `WDDMVersion`、结构大小的 `C_ASSERT`、`PHYSICALADAPTERCAPS` 的应答、`SchedulingCaps.HwQueuePacketCap` 报 0 |
| `driver/device.c` | `add device` 行与 `start device` 行的级别与版本；`GpuHwSchHandshake`（调 `RkgFeatureQueryOsEnabled`、置引擎标志）；`FeatureProbe` 位 0 时查一次 `NATIVE_FENCE` |
| `driver/feature.c`、`driver/feature.h`、`driver/feature_calc.c` | `RkgFeatureGetSystemInterface`（取系统特性接口）、`RkgFeatureQueryOsEnabled`（三条路与日志）；纯函数 `RkgFeatureRoute`、`RkgFeatureProbe`、`RkgFeatureViaName`，与驱动同一份，主机单测编同一个文件 |
| `driver/render.h` | 引擎的三个字段 `HwSch`、`HwSchOsAllows`、`HwSchActive` |
| `driver/hwq.h`、`driver/hwq_calc.c` | 开关的取值常量与原因码、`RkgHwSchPlan`、`RkgHwSchNormalize`、`RkgHwSchNodeFlags` |
| `driver/rk3588gpu.vcxproj` | `PreprocessorDefinitions` 里的 `DXGKDDI_INTERFACE_VERSION`（版本号的唯一来源）与新文件的条目 |
| `test/hosttest_core.c` | H34 一节的静态核对、KMD-HWS-VER 一节的开关与握手判定、H40 一节的三条查询路 |
| `tools/kmtprobe.c` | 子命令 `wddm27caps`：读 `D3DKMT_WDDM_2_7_CAPS` 的三个位 |

- 版本号的来源只有一处：`rk3588gpu.vcxproj` 的预处理宏。`driver/ddi.c`、`driver/qai.c` 与 `driver/device.c` 各有一段 `#ifndef` 回退，供 `test/compile-kernel-one.ps1` 单独编译一个文件时使用。日志里打版本的地方都取这个宏，不另写常量。

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `rk3588gpu <版本> loaded (WDDM <名字> interface 0x<接口版本> <display\|render-only>[, MCDM variant], ABI <n>): DxgkInitialize 0x<状态码>` | 成功 `I`，失败 `E` | 表已交出。`WDDM` 后面是级别名字（缺省 3.0），`interface` 后面是驱动声明的接口版本（3.0 是 `0xf003`，2.9 是 `0xe003`，3.2 是 `0x11007`，2.7 是 `0xc004`）。`interface` 版本之后一项写这次加载是否挂接显示 DDI：挂接时写 `display`，不挂接时写 `render-only` |
| `add device: PDO <指针> -> adapter <指针> (rk3588gpu <版本>, WDDM <名字>)` | `I` | 适配器对象已建。级别名字取自 `RkgDdiLevelName(RKG_DDI_LEVEL)` |
| `start device: rk3588gpu <版本> (WDDM <名字>, driver interface version 0x<接口版本>), LUID <高>:<低>, dxgkrnl interface version 0x<系统版本> size <字节>, HwState <状态>` | `I` | 启动开始。前一个版本是驱动声明的，后一个 `dxgkrnl interface version` 是系统传进来的；开发板实测系统给 `0x11007`、`size 480` |
| `feature: <特性名> os enabled <0\|1> ver <v> known <0\|1> drv <0\|1> cfg <0\|1> via <iface\|qfs\|ife>` | `I` | 一次系统侧的特性查询。`via` 写明采用的是哪条路 |
| `feature: <特性名> not enabled: <原因>` | 查询失败 `W`，系统不允许 `I` | 同一原因只写第一次。失败时带状态码，不允许时带 `known` / `drv` / `cfg` |
| `hwsch: switch <v>, os allows <0\|1> (query ok <0\|1>)` | 查询成功 `I`，失败 `W` | 没有这个值、开关 1、2、3 时由 `StartDevice` 写。`<v>` 是 `RkgHwSchRegMap` 换算后的取值，一次性开关已写回 0 时为 1；`os allows` 是整理后的系统回答，`query ok` 是查询是否成功 |
| `hwsch: no Parameters\HwSch (default): start device asks the OS and declares hardware scheduling if the OS allows it; write 0 to turn it off …` | `I` | 没有这个值时由 `DriverEntry` 写，写出缺省按 1 处理 |
| `hwsch: Parameters\HwSch could not be read (0x<状态码>) -> treated as the default …` | `W` | 值读不出来（例如类型不是 `REG_DWORD`）。按缺省处理并写出状态码 |
| `hwsch: hardware scheduling declared on node 0 (ContextSchedulingSupported 1, RingBufferFenceRelease 1, MaxInFlightHwQueueBuffers 0)` | `I` | 已声明支持。此后 `GetNodeMetadata` 报这三个位 |
| `hwsch: hardware scheduling not declared: <原因>` | `I` | 询问了但没有声明。原因文字见"开关 HwSch 与特性握手"一节的表 |
| `hwsch: switch <v> from Parameters\HwSch is not 0, 1, 2 or 3 -> treated as 0 …` | `W` | 开关值非法。按 0 处理，DDI 表与没有这个开关时相同 |

- 系统提供的接口版本比驱动声明的高是正常的：系统按驱动声明的版本选结构布局与 DDI 槽位 `[推断]`。

## 依赖

- 依赖：`driver/rk3588gpu.vcxproj` 的版本宏；`DXGKDDI_WDDMv2_7` 等版本常量来自 SDK 头。
- 依赖：[调度与提交](../../scheduling/README.md)的节点 0 与 `GetNodeMetadata` 的调用时机。
- 被依赖：本中模块的其余小模块都以 2.7 为起点，都以 `HwSchActive` 作为是否生效的条件。
- 被依赖：`kmtprobe -wddm27caps` 读 `D3DKMT_WDDM_2_7_CAPS` 的三个能力位 `[SDK: shared/d3dkmdt.h:2128-2142]`。其中 `HwSchSupported` 由驱动有没有问过硬件调度决定，与节点能力无关；缺省就按 1 询问，所以缺省为 1（写 `Parameters\HwSch` = 0 才回到 0）。

## 本目录的文件

- [testing.md](testing.md)：主机单测的三节、开发板测试步骤与验证记录。
- [board-checks.psd1](board-checks.psd1)：切片 `default-on`（缺省状态读握手结果与节点 0 的调度属性）。

## 术语

| 术语 | 指代 |
|---|---|
| 接口版本 | 驱动在 `DRIVER_INITIALIZATION_DATA.Version` 里报的 `DXGKDDI_INTERFACE_VERSION`，2.7 为 `0xC004` |
| WDDMVersion | `DRIVERCAPS.WDDMVersion` 与 `WDDMDEVICECAPS.WDDMVersion`，2.7 为 `0x2700` |
| HAGS | Hardware Accelerated GPU Scheduling，Windows 的硬件加速 GPU 调度 |
| `HwSch` | 服务键 `Parameters` 下的 DWORD 开关，决定要不要向系统询问并声明硬件调度。取值 0、1、2 与"没有这个值"，见"开关 HwSch 与特性握手"一节 |
