# VidPN 与模式校验

- 文档号：`EXT-DXG-VIDPN`。

本文件写 VidPn 组的成组约束，以及系统对目标模式和监视器源模式的校验。每条写条件、系统的行为、对驱动的要求和依据。本文件的事实除标注外来自 dxgkrnl 的反汇编，句中写明函数名；映像版本见 [README](README.md#映像版本)。

## 组 DDI 的成组约束

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| VSync 组要么全实现、要么两个都不实现 | 只计算适配器之外的显示适配器 | `KMDDOD_INITIALIZATION_DATA` 的页 Remarks 把 `ControlInterrupt`、`GetScanLine`、`InterruptRoutine`、`DpcRoutine` 绑成一组：支持 VSync 就四个都实现；不支持就 `ControlInterrupt` 与 `GetScanLine` 都必须留 NULL | 做垂直同步就四件一起做；不做就把那两个留 NULL | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/ns-dispmprt-_kmddod_initialization_data]` |
| 挂 `ControlInterrupt` 就等于声明有硬件垂直同步 | `DRIVER_INITIALIZATION_DATA.DxgkDdiControlInterrupt` 非 NULL | dxgkrnl 的 `SupportHWVSync` 只看这个指针非 0，不看别处 | 挂上后要满足下面两条频率校验 | `—` |
| 不挂 `ControlInterrupt` 的代价 | 该指针为 NULL | 模式校验放过"频率未指定"，但适配器仍要过渲染 DDI 检查 | 只计算适配器可以不挂；显示适配器不挂会被 `ADAPTER_RENDER::CreateRenderCore` 拒，见 [adapter-startup.md](adapter-startup.md#渲染%20DDI%20必须齐) | `—` |

- 已退役的旧 HDMI 显示驱动按 KMDOD 约束把 `ControlInterrupt` 与 `GetScanLine` 置 NULL，因此它能报告未指定的频率。

## 目标模式的频率校验

| 项 | 内容 |
|---|---|
| 条件 | 目标模式的 `VSyncFreq`、`HSyncFreq`、`PixelRate` 全为 `NOTSPECIFIED`；适配器挂了 `ControlInterrupt`（适配器对象里记的这个 DDI 指针非 0）；另一个参与判断的全局字节为 0 |
| 系统的行为 | dxgkrnl 的 `DXGK_VIDPNTARGETMODESET_INTERFACE_V1_IMPL::AddModeImpl` 把 `0xC01E030A`（`STATUS_GRAPHICS_INVALID_FREQUENCY`）装进返回值并在失败出口返回，同时记事件 `0x5D2`。目标模式加不进模式集，VidPn 校验失败、没有提交 |
| 对驱动的要求 | 目标模式要带完整时序：总尺寸、有效区、刷新率、行频、像素时钟、扫描顺序。三个频率不能留 `NOTSPECIFIED` |
| 依据 | `—` |

- 那个全局字节的用途没有查到。它为 0 时按上面失败 `[推断]`。
- 同样是"频率未指定"，挂了 `ControlInterrupt` 的适配器被拒，不挂的旧驱动能过。差别就在这一条。

## 填了频率之后还要过的检查

| 项 | 内容 |
|---|---|
| 条件 | 目标模式包含三个频率值 |
| 系统的行为 | `AddModeImpl` 在 `SupportHWVSync` 为真时放行；随后要求行频与像素时钟已指定、`VSyncFreqDivider`（`+0x38` 位 3～8）为 0、两个保留位置为 `0xFFFFFFFF`。再由 `DMMVIDPNTARGETMODE::Initialize` 调 `_ValidateDdiVideoSignalModeInfo` 核范围 |
| 对驱动的要求 | 填的值要落进这些范围，见下表 |
| 依据 | `—` |

| 字段 | 系统接受的范围 |
|---|---|
| 刷新率 | ≥ 5 Hz。上限未查到 |
| 行频 | ≥ 1000 Hz。上限未查到 |
| 像素时钟 | ≥ 1 MHz |
| 总尺寸、有效区 | 两个方向都 ≥ 100 |
| 扫描顺序 | 1～3 |

- CEA-861 的 1080p60（2200×1125、148.5 MHz、67.5 kHz、60 Hz）全部满足。
- 驱动侧另设的上限不是系统的要求，见[垂直同步的 platform](../../display/scanout/vsync/platform.md)。
- 刷新率可以从实测的帧长换算。本驱动把 166666 与 166667 两种周期都视为 60 Hz（`RkgDispCalcRefreshHz`，`driver/dispout_calc.c`）。

## 监视器源模式与目标模式的对应

| 项 | 内容 |
|---|---|
| 条件 | 监视器源模式与目标模式填的尺寸、行距、格式或时序不一致 |
| 系统的行为 | 系统认为该目标模式没有可用的监视器模式，模式配对失败 |
| 对驱动的要求 | 两边填同一组值：总尺寸、有效区、两个频率、像素时钟、扫描顺序 |
| 依据 | `[推断]` |

- 系统侧的判据没有查到反汇编，只有开发板上的现象与驱动的写法。本驱动的填法见[模式设置](../../display/topology/mode-set/README.md)。
- 推荐监视器源模式时，源模式集与目标模式集要同时提供尺寸与行距。

## 提交路径对待目标 DDI 的方式

| 项 | 内容 |
|---|---|
| 条件 | 驱动没有挂 `DxgkDdiSetTargetGamma`，VidPn 提交时系统要更新 gamma 斜坡 |
| 系统的行为 | 提交路径 `VIDPN_MGR::SetTimingsFromVidPn` 传空斜坡后直接返回成功，不进 DDI |
| 对驱动的要求 | 可以不实现。只有显式请求 gamma 的路径才会调到它，那条路径把失败原样返回 |
| 依据 | `—` |

- 另外三个调用点：`UpdateTargetLinkTrainingStatus`、`DmmUpdateGammaRampOnVidPnSource` 与一个源报告里函数名被截断的目标路径函数。
- 不挂与挂上之后的行为差别、以及其余缺省桩的容忍性，见 [other.md](other.md)。

## 复制拓扑

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 复制 = 一个源接两个目标 | CCD 的复制组要落到硬件 VidPn | `DmmConvertDWMCloneToUnpinnedHardwareCloneOnSource` 取每个源仅有的那条路径，先 `UnpinPathModalityFromSource`，再把其余源的目标路径删掉、按第一个源重新加进拓扑 | 拓扑里允许同一源两条路径；驱动自己要求两条路径已 pin 的目标有效区相同（本阶段同分辨率），不同就按不支持拒绝 | `—` |
| 复制组不比较模式 | 两条路径组成一个复制组 | `IsValidCloneGroup` 只比较同组路径的适配器与源号，不比较源模式、目标模式与缩放 | 两个目标各报自己显示器模式表的目标模式集与监视器源模式集；复制源只给一个"显示器分辨率"列表（源模式集），本阶段取两张表的交集，交集为空取目标 0 的表 | `—`，依据见[复制模式 › 系统规则](../../display/hdmi/clone-mode/design.md#系统规则) |
| `IsSupportedVidPn` 只做校验 | `FormalizeVidPnChange` 取得候选 VidPn | 先调 `DdiIsSupportedVidPn`；返回"支持"后，只有调用方要求枚举时才调 `EnumVidPnCofuncModality`，否则直接返回成功 | 候选里目标模式没 pin（`tgt 0x0`）是正常的，不能因此返回"不支持"；也不能把"支持"当成模式已定 | `—` |
| 复制需要两个可见目标 | 当前 VidPn 里只有一个目标有路径 | 系统只校验复制候选（`is supported`），不调枚举与提交。开发板实测：只有 `0->1` 一条路径时，`/clone` 反复校验 `0->1` + `0->0`（`tgt 0x0`）后没有提交 | 先把第二个目标接进拓扑（例如扩展里的 `1->0`），复制才有两个目标可提交 | `[推断]` |

- 复制候选的两条路径在板上是 `rot 1`（已 pin）与 `rot 254`（未 pin），目标 0 的模式是 `0x0`。`IsSupportedVidPn` 接受这种候选，后续枚举与提交由调用方的标志决定（开发板实测）。
- 驱动侧对复制还加一条两条路径都已 pin 的内容旋转必须相同（两个目标共用一块主表面，旋转由系统合成进主表面）；这是驱动的校验，不是系统的（系统的 `IsValidCloneGroup` 不看旋转）。

## 已保存拓扑与推荐 DDI

| 项 | 内容 |
|---|---|
| 条件 | 系统保存过拓扑，开机时恢复它 |
| 系统的行为 | 不调 `DxgkDdiRecommendFunctionalVidPn`，直接把保存的 VidPn 交给 `IsSupportedVidPn` 与 `CommitVidPn`；没有保存的拓扑时才要一张功能 VidPn |
| 对驱动的要求 | 不能假设 `RecommendFunctionalVidPn` 一定被调；Commit 要按实际路径逐条记账（源、目标、模式），垂直同步按实际目标号上报 |
| 依据 | 开发板实测 |

- 开发板实测：开机日志里没有任何 `disp.vidpn: recommend functional` 行；25.990989 的 Commit 直接是 `1 path(s)`，即系统保存的"仅目标 1"（`0->1`）。`driver/ddi.c` 的挂接本身没有问题，是系统采用了恢复路径。
- 31.359 起的 `2 path(s)` 行是 `IsSupportedVidPn` 的候选校验，不是 Commit。`path 0->0 … tgt 0x0` 表示这条候选路径没有 pin 目标模式；`IsSupportedVidPn` 只校验字段与拓扑，不要求候选已 pin 模式，因此返回"支持"（本驱动的校验在 `RkgDispIsSupportedVidPn`，`driver/dispout_vidpn.c`）。
- 31.609974 的最终 Commit 仍只记源 0 一条路径；候选里的 `0->0` 没有进入最终 VidPn，也没有硬件动作。
- 因此"没有调用 `RecommendFunctionalVidPn`""`0->0` 的目标是 `0x0`""Commit 只记 1 条路径"是三件不同的事：恢复路径、未 pin 的候选、实际提交的单路径。

## 提交失败

硬件设不上新 VidPn 要求的模式时，`DxgkDdiCommitVidPn` 返回什么、系统随后怎样处理。

### 文档与头文件的规定

| 规则 | 条件 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 返回值 | 提交没有完成 | 成功返回 `STATUS_SUCCESS`；否则返回合适的 NTSTATUS，文档举的例子是 `STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY` | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_commitvidpn]` |
| 头文件注释里的返回值 | 同上 | 注释列三类：`STATUS_SUCCESS`；`STATUS_NO_MEMORY`（分配不到内存）；系统经 `DXGDDI_VIDPN*` 接口可能返回的"参数无效"一类 `STATUS_GRAPHICS_*`，注释说这一类只应在开发期出现，出现即说明驱动或系统有错 | `[SDK: d3dkmddi.h:6883-6892]` |
| 整张 VidPn 是单事务 | `AffectedVidPnSourceId` = `D3DDDI_ID_ALL` | "the entire new VidPN must be made active or the entire current VidPN must remain active"：要么新 VidPn 整张生效，要么当前 VidPn 整张保持生效 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_commitvidpn]` |
| 只提交一个源 | `AffectedVidPnSourceId` 是某个源号 | 只更新从这个源出发的路径的模式；其余路径在新旧 VidPn 里相同，不用看 | 同上 |
| 输出没接显示器 | `MonitorConnectivityChecks` = `D3DKMDT_MCC_ENFORCE`，新拓扑里有输出没接显示器 | "must leave the currently active VidPN in place and return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY" | 同上 |
| 设不出路径要求的取值 | 驱动支持不了路径上要求的缩放 | `DxgkDdiCommitVidPn` 返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`；缩放是 `ASPECTRATIOCENTEREDMAX` 或 `CUSTOM` 而驱动不支持时，系统随后改用缺省缩放 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ns-d3dkmdt-_d3dkmdt_vidpn_present_path_transformation]` |
| `0xC01E0306` 的含义 | — | `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`："Specified VidPN modality is not supported (e.g. at least two of the pinned modes are not cofunctional)." | `[SDK: ntstatus.h:17588-17595]` |

- 文档没有专门写"硬件设不上 pin 住的模式"返回哪一个码。最接近的是上面"设不出路径要求的取值"一行：驱动做不到路径要求的那一组取值（modality），返回 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED` `[推断]`。
- `[SDK: …]` 的头文件取自 WDK NuGet 包 10.0.26100.6584（`Microsoft.Windows.WDK.ARM64`，`c\Include\10.0.26100.0\shared\d3dkmddi.h`）与 SDK NuGet 包 10.0.26100.1（`Microsoft.Windows.SDK.CPP`，`shared\ntstatus.h`），即驱动编译用的两个包。

### 系统收到失败之后

| 条件 | dxgkrnl 的行为 | 对驱动的要求 |
|---|---|---|
| 驱动返回成功 | `VIDPN_MGR::CommitVidPn` 调 `VIDPN_MGR::CacheVidPnToBeComitted`，把这张 VidPn 记成已提交（下面那次重新提交成功时，先记一条阶段 3 的诊断包） | 只在硬件真的按新 VidPn 出图时返回成功 |
| 驱动返回失败（下一行的两个码之外） | `VIDPN_MGR::CommitVidPn` 记一条阶段 4 的诊断包，把状态原样返回，不调 `CacheVidPnToBeComitted`：系统记录的已提交 VidPn 仍是上一张 | 硬件留在（或回到）上一张 VidPn 的模式，驱动的记账也保持上一张 |
| 驱动返回 `0xC01E0300`（`STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY`）或 `0xC01E0338`（`STATUS_GRAPHICS_MONITOR_NOT_CONNECTED`） | 两个码走同一条分支：`MonitorConnectivityChecks` 原为 `D3DKMDT_MCC_ENFORCE`、调用方给了一个标志、`MonitorGetNumConnectedMonitor` 数出只接着 1 台显示器时，改成 `D3DKMDT_MCC_IGNORE` 再调一次 `DdiCommitVidPn`；条件不满足时同上一行 | 硬件设不上模式时不用这两个码，免得系统拿同一张 VidPn 再提交一次 |
| 上一层按源提交 | `VIDPN_MGR::CommitVidPnOnAdapter` 从上一次提交的 VidPn 建一张工作 VidPn（`CreateClientVidPnFromLastClientCommitedVidPn`），按源逐个处理，一个源失败时重试一次，再失败就删掉这个源的路径、接着处理下一个源；过程见下一节 | 一次只提交一个源也要按单事务处理：这个源的路径整组生效或整组保持 |

- 分支条件里"调用方给的标志"是 `VIDPN_MGR::CommitVidPn` 的第 6 个参数，用途未查到。

### 一个源提交失败之后的重试

`VIDPN_MGR::CommitVidPnOnAdapter` 对每个源分两步做：

1. 藏起这个源（`ADAPTER_DISPLAY::SetVidPnSourceVisibility`），需要时撤掉它在工作 VidPn 里的路径并调 `VIDPN_MGR::CommitVidPn` 提交一次。
2. 撤掉这个源的全部路径，按请求的 VidPn 加回路径并钉住模式（`VIDPN_MGR::AddUnpinnedPathToVidPnTopology`、`VIDPN_MGR::PinModalityOnPathInVidPnTopology`），建 CDD 主表面（`ADAPTER_DISPLAY::CreateCddAllocations`），再调 `VIDPN_MGR::CommitVidPn`。

第 2 步的提交失败时：

| 第几次失败 | dxgkrnl 的行为 |
|---|---|
| 第一次 | `ADAPTER_DISPLAY::DestroyCddAllocations` 销毁刚建的主表面，记一个诊断码点（`DxgkLogCodePointPacket`，类型 `0x61`），置"已重试"标志，从第 1 步重做这个源：第 1 步撤掉这个源的路径提交一次，驱动收到 0 条路径的 VidPn；第 2 步按同一份请求再提交一次同一个模式 |
| 第二次 | 失败码记进逐源的表，置这个源的失败位；失败码是 `0xC01E0338` 或 `0xC01E0300` 时另置结果（`DMM_SET_TIMING_RESULT`）的 bit0。随后 `DMMVIDPNTOPOLOGY::RemoveAllPathsFromSource` 删掉这个源的路径，接着处理下一个源。函数最后返回 `STATUS_SUCCESS` |

- 结果：失败的源留在没有路径的状态，系统记下的已提交 VidPn 里没有它。`CommitVidPnOnAdapter` 里没有换回提交前 VidPn 的分支，之后也不再提交。返回码只决定结果的 bit0，不改变这个结果。
- 开发板实测（只接第一个口，1920×1080@60 换 1280×720@60，驱动返回 `0xC01E0306`）：驱动先收到失败的那一次提交，72 ms 后收到 0 条路径的提交（驱动返回成功），214 ms 后同一模式的第二次失败；之后只有 `IsSupportedVidPn` 与 `EnumVidPnCofuncModality` 的候选（1920×1080），没有提交。目标 0 不在拓扑里，画面全黑；`ChangeDisplaySettingsEx` 返回 `DISP_CHANGE_FAILED`（-1），之后对这台显示器的换模式请求都返回同一个值，驱动收不到提交。

### 时序提交里一条路径报链路配置失败之后

驱动实现了 `DxgkDdiSetTimingsFromVidPn` 时，硬件设不上模式的结果不经返回码报，而是在路径的 `TargetState.ConnectionStatus` 里报 `LinkConfigurationFailed`（`0xD`）。本节写系统收到 `0xD` 之后做什么。

文档的规定：

| 规则 | 原文 | 依据 |
|---|---|---|
| 返回码 | "The driver should always return a success code unless there is an error in the parameters or a failure to process the request. If the driver is unable to set one or more paths as requested, it should describe the condition using the output fields but still report success." | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_settimingsfromvidpn.md:67]` |
| `LinkConfigurationFailed` | "Indicates that link configuration has failed so the OS will need to retry SetTimingsFromVidPn after re-enumerating co-functional timings in order to find out the timings available based on the now completed configuration." | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_connection_status.md:95]` |

- 文档没有写系统在什么条件下重试、失败的源的可见性由谁恢复、`SetDisplayConfig` 返回失败之后由谁恢复先前的配置。本机的 WDK 文档（`ext-src/windows-driver-docs/windows-driver-docs-pr/display/` 的 `ccd-apis.md`、`setdisplayconfig-summary-and-scenarios.md`）里没有这几条；`SetDisplayConfig` 的接口页本机没有副本，没有核对。下面的行为来自反汇编与开发板实测。

dxgkrnl 的处理（`VIDPN_MGR::SetTimingsFromVidPn`，驱动返回成功）：

| 步骤 | 行为 |
|---|---|
| 逐路径判失败 | 路径的输出通过 `CheckDdiSetTimingsViolationOnPathInfo` 的核对、`ConnectionStatus` 为 `0xD` 时，把这条路径的源记成失败：逐源的状态码写 `0xC000013E`（`STATUS_LINK_FAILED`），失败源位图置这个源的位。判定只看 `ConnectionStatus`，不看 `VidPnPathUpdates`：没有变化的路径报 `0xD` 时它的源同样记成失败 |
| 结果的 bit1 | 调用来源的类型（`DmmSetTimingsOnAdapter` 的第 4 个参数）为 1 或 3 时清 0，其余取值才置 1。`CCD_TOPOLOGY::ApplyTopologyOnAdapter` 传 1，`DXGDEVICE::SetDisplayMode` 传 2。枚举名未查到 |
| 结果的 bit0 | 照抄驱动 `pResultsFlags` 的 `ConnectionStatusChanges` |
| 没有失败的源 | `ADAPTER_DISPLAY::SetVidPnSourceActive(源, 1, 模式)`，其中调 `SetVidPnSourceVisibility(源, 可见)`；目标走 `SetTargetActivated(1)` |
| 失败的源 | 跳过上一行。函数末尾按源收尾：`SetVidPnSourceActive(源, 0)`（其中调 `SetVidPnSourceVisibility(源, 不可见)`，不看原来的状态）、`DMMVIDPNTOPOLOGY::RemoveAllPathsFromSource`（删的是这次请求的 VidPn 里这个源的路径）、`ADAPTER_DISPLAY::DestroyCddAllocations`、`SetPartOfDesktop(源, 0)`、`SetVidPnPrimaryTarget(源, 无)`；它的目标走 `SetTargetActivated(0)` |
| 返回值 | `STATUS_SUCCESS`。回到 `DmmSetTimingsOnAdapter` 之后，这张已经删掉失败源路径的 VidPn 被记成已提交（`CacheLastClientCommittedVidPnRef`） |

- 结果：报告了 `0xD` 的路径，它的源在系统的记录里没有路径、不活动；驱动只收到一次 `DxgkDdiSetVidPnSourceVisibility(不可见)`，没有 0 条路径的提交，也没有再次调用。按 `DxgkDdiCommitVidPn` 提交时的"先撤路径提交一次、再提交同一模式"在这条路上没有。
- 例外是单条路径：单路径、活动、调用来源类型为 1 或 3 且驱动报 `0xD` 时，系统把这条路径改成不活动后再调一次，见[时序提交的两个 DDI](#TargetState%20与%20ConnectionChangeId)。
- 提交之前的隐藏：有变化或被移除的源有源所有者时，系统在调驱动之前经 `ADAPTER_DISPLAY::DisablePrimaryOnDevice` 把它设为不可见；没有变化的源不动。
- "失败之后的两次隐藏来自失败源的收尾"是推断：依据是另一处候选调用点的条件不成立，以及开发板实测同一线程只有两次、顺序为源 0 再源 1 `[推断]`。

往上的各层（调用来源是用户态的 `SetDisplayConfig`）：

| 环节 | 行为 |
|---|---|
| `CCD_TOPOLOGY::ApplyTopologyOnAdapter` | 对失败的源调 `CCD_TOPOLOGY::MarkPathsApplyFailure`，把 `0xC000013E` 记到路径上；自己返回成功。没有换回提交前拓扑的调用 |
| `DmmHandleSetTimingsResult` | bit1 与 bit0 都为 0，什么都不做。bit1 为 1 时才调 `ADAPTER_DISPLAY::OnPathFailedOrInvalidate`（请求异步的显示切换，或更新 `WNF_DXGK_PATH_FAILED_OR_INVALIDATED_V2`） |
| `CCD_TOPOLOGY::ApplyTopologyWorker` | 有一个适配器返回非负就返回成功 |
| `CCD_TOPOLOGY::FinalizeTopologyOnAdapter` | 路径上记着失败时调 `DmmDisableAllFailurePathsOnAdapter`：从已提交的 VidPn 删掉这些源，再进一次 `VIDPN_MGR::SetTimingsFromVidPn`；位图全 0 时这一次提前返回，不调驱动 |
| win32kbase（`DrvSetDisplayConfig` 调用的一个没有符号名的函数） | 依次调 `DxgkApplyPathsModality`、`DrvChangeDisplaySettingsInternal`、`DxgkFinalizePathsModality`。中间一步建桌面设备时跳过记着失败的路径；这一步失败时状态写 `0xC0000001`（`STATUS_UNSUCCESSFUL`），用户态收到 `ERROR_GEN_FAILURE`（31） |
| win32kbase 的换拓扑重试 | 只在一个内部允许位为 1 时做：调用带内部标志位 1，且标志含 `0x88F`（`SDC_APPLY`、`SDC_USE_DATABASE_CURRENT`、`SDC_PATH_PERSIST_IF_REQUIRED` 等）。允许时按一张 6 项的表逐项换拓扑重试，最后调 `DrvChangeDisplayFallback`。应用带 `SDC_USE_SUPPLIED_DISPLAY_CONFIG` 的调用不满足，失败后没有恢复调用 |
| `xxxUserSetDisplayConfig` | 第一次失败、失败发生在套用之后、标志不含 `0x10000` 时，再调一次 `DrvSetDisplayConfig`（标志 `0x98F`，带内部标志位 1）；仍失败时调 `xxxUserResetDisplayDevice`，返回第一次的失败码 |

- 结论：应用用 `SetDisplayConfig` 套用自己给的配置而驱动报 `0xD` 时，系统不换回先前的配置，也不保证重试；失败的源停在不可见、没有路径的状态，直到下一次拓扑设置。系统自己按数据库套用配置时（显示器接上之后）带着内部允许位，失败后会换拓扑重试。
- 开发板实测（两台显示器、扩展；第一个口由 3840×2160 换 1280×720 时序失败，第二个口的路径没有变化；驱动两条路径都报告了 `0xD`）：驱动返回之后 0.2 ms 系统把源 0 设为不可见，15 ms 后把源 1 设为不可见（它在提交之前已被设为不可见）；112 ms 后另一个线程再把源 0 设为不可见一次；`SetDisplayConfig` 返回 `ERROR_GEN_FAILURE`；之后 145 s 没有时序提交、没有可见性调用，两台显示器都没有桌面，直到再套用一次拓扑。
- 开发板实测（显示器接上之后系统自己套用保存的配置，第一个口每次都失败）：系统在 0.7 s 内依次提交复制、扩展、只用目标 0、只用目标 1 四种拓扑，停在成功的那一种。
- 对驱动的要求：
  - 只给请求的模式没有生效的路径报 `0xD`。没有变化、仍然出图的路径报 `0xD` 时，它的显示器也随之没有画面。
  - 报告了 `0xD` 之后不能等系统撤路径的提交：系统不会送。驱动要按"这个源已被系统撤掉"处理，依据只有随后那一次不可见。
  - 让系统重新套用配置的路径仍是显示器的拔掉与接上，见下面的"让系统重新套用配置的路径"。
- 没有查明：
  - `DrvChangeDisplaySettingsInternal` 在全部路径被跳过时返回负值还是 1；它决定 `xxxUserSetDisplayConfig` 的第二次调用有没有发生。
  - 第二次调用发生时为什么没有走到驱动；开发板实测失败后约 0.1 s 有一组候选校验（`DxgkDdiIsSupportedVidPn`、`DxgkDdiEnumVidPnCofuncModality`），与它相符 `[推断]`。
  - 另一个线程那一次隐藏源 0 的调用点；`xxxUserResetDisplayDevice` 的内容；`WNF_DXGK_PATH_FAILED_OR_INVALIDATED_V2` 的订阅者；重试表各项的含义。
  - 只有失败的路径报 `0xD`、没有变化的路径报 `0xE` 时，win32kbase 建桌面设备那一步成不成功、`SetDisplayConfig` 返回什么，没有开发板实测；按上表，没有失败的源保持活动与可见 `[推断]`。

### 失败结果怎样往上报

| 环节 | 行为 |
|---|---|
| `DmmHandleSetTimingsResult` | `CCD_TOPOLOGY::ApplyTopologyOnAdapter` 在 `DmmSetTimingsOnAdapter` 之后调它。结果 bit1：`ADAPTER_DISPLAY::OnPathFailedOrInvalidate`，请求一次异步的显示切换；bit1 只在驱动实现了 `DxgkDdiSetTimingsFromVidPn` 的那条路（`SetTimingsFromVidPn`）上按失败的路径置，并且调用来源的类型为 1 或 3 时清 0（上一节），按 `DxgkDdiCommitVidPn` 提交的驱动走不到。结果 bit0：驱动没实现 `DxgkDdiSetTimingsFromVidPn` 时对适配器的设备对象调 `IoInvalidateDeviceRelations`（`BusRelations`），实现了时调 `DpIndicateConnectorChange`。两路都只让系统重新查询子设备或连接器，不换回 VidPn |
| `CCD_TOPOLOGY::MarkPathsApplyFailure` | 有源失败时把失败码记到这个源的路径上 |
| win32kbase | WDDM 适配器上 `ChangeDisplaySettingsEx` 由 `DrvChangeDisplaySettings` 转给 `DrvSetDisplayConfig`，经 dxgkrnl 交给 win32k 的接口调 `DxgkApplyPathsModality`（`DxgkWin32kQueryInterface` 填的接口表里与 `Get`、`Functionalize`、`Finalize`、`Persist` 同组的一项） |

- win32kbase 一栏的事实来自 win32kbase 的反汇编，映像与 dxgkrnl 同一批，版本见 [README](README.md#映像版本)。

### 让系统重新套用配置的路径

| 做法 | 结果 | 依据 |
|---|---|---|
| 驱动换返回码 | 只有 `0xC01E0300`、`0xC01E0338` 另有处理：`MCC_IGNORE` 重提交与结果 bit0 的子设备重新查询；两者都不换回上一张 VidPn | 上两节 |
| 驱动返回 `STATUS_SUCCESS` | `CacheVidPnToBeComitted` 把请求的 VidPn 记成已提交，`ChangeDisplaySettingsEx` 返回成功，系统查询到的是请求的模式，与硬件对不上 | 上一节"驱动返回成功"一行 |
| 用户态用 `SetDisplayConfig` 套用一次拓扑（`SDC_TOPOLOGY_SUPPLIED`、`SDC_ALLOW_CHANGES`、`SDC_APPLY`、`SDC_SAVE_TO_DATABASE`） | 开发板实测：目标 0 回到拓扑、1920×1080，有桌面。驱动不能代做 | `[网页: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setdisplayconfig]` |
| 显示器拔掉再接上（驱动报告子设备断开，再报告连接） | 系统接上时重新套用显示配置数据库里这组显示器的配置。开发板实测：第一个口模拟拔掉 20 s 再接回，系统自动把它放回拓扑并按保存的模式提交，有桌面 | `[推断]`，开发板实测 |
| 只再报一次"已连接"（连接态不变） | 系统按连接态的变化建、删监视器；连接态没变时不重新套用配置 | `[推断]` |

- 显示配置数据库里存的模式：`ChangeDisplaySettingsEx` 的 `dwflags` 为 0 时模式只动态改变，带 `CDS_UPDATEREGISTRY` 时才同时写进注册表 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsexw]`。所以接上时套用的是最后一次保存的模式，不一定是失败之前动态换上的那个 `[推断]`。
- 驱动能用的只有拔掉再接上这一条。本驱动的做法见[模式设置 › 提交失败](../../display/topology/mode-set/design.md#提交失败)与[提交失败之后的恢复](../../display/topology/mode-set/design.md#提交失败之后的恢复)。

## 开发板上的表现

| 现象 | 含义 | 证据 |
|---|---|---|
| `E disp.vidpn: enum: path 0->0 target modality failed 0xc01e030a`，之后没有 `disp.vidpn: commit` | 目标模式被上面那条频率校验拒了 | 开发板实测 |
| 填完整时序后 `disp.vidpn: commit: source 0 1920x1080 stride 7680 fmt 21 rot 1 -> visible 1` | 提交成功，路径上记下了模式 | 开发板实测 |
| `W disp.vidpn: target 0 has no takeover mode yet: using the VP2 timing 1920x1080` | 目标 0 还没有接管模式，按固件时序造一条 | 开发板实测 |
| 开机 `25.990989` 直接 `commit: … 1 path(s)`，没有 `recommend functional` 行 | 系统恢复了保存的"仅目标 1"拓扑，没有要功能 VidPn | 开发板实测 |
| `31.359903` 候选里有 `path 0->0 … tgt 0x0`，但 `31.609974` 的 Commit 仍是 `1 path(s)` | 候选路径没有 pin 目标模式，`IsSupportedVidPn` 只校验字段；它没有进入最终提交 | 开发板实测 |
| `is supported: 2 path(s)` 后面没有 `enum cofunc` 与 `commit` | 这次调用只是候选校验，调用方没有要求枚举；目标模式仍没 pin | 开发板实测 |
| `W disp.vidpn: is supported: clone paths 0->0 tgt 1920x1080 and 0->1 tgt 2560x1440 have different target modes` | 复制两条路径的目标模式不同，本驱动判不支持并写出两条路径、两个尺寸与状态码（`RkgDispIsSupportedVidPn`，`driver/dispout_vidpn.c`） | `—` |

- 提交行只有记账，没有硬件动作。写硬件在翻页与接管两处，见 [flip-vsync.md](flip-vsync.md)。
- 翻页与目标位图的配合（哪个源向哪个目标上报垂直同步）见 [flip-vsync.md 的垂直同步的上报](flip-vsync.md#垂直同步的上报)与[翻页](../../display/scanout/flip/README.md)。

## 时序提交的两个 DDI

本节写挂上 `DxgkDdiSetTimingsFromVidPn` 之后系统还调不调 `DxgkDdiCommitVidPn`、每条路径的输出字段怎样填、连接变化接口是不是必须挂，以及板上映像与反汇编所用映像是不是同一版本。事实来自 dxgkrnl 的反汇编，句中写明函数名。

### 一次提交走哪条路

系统把换模式、开关显示器、改拓扑与失败后的清理都收进 `VIDPN_MGR::SetTimingsFromVidPn`，再由它决定调新接口还是旧接口。

| 顺序 | 调用或判断 | 含义 |
|---|---|---|
| 1 | 调 `DXGADAPTER::DriverSupportSetTimingsFromVidPn` | 先判定驱动能不能走新接口 |
| 2 | 判定结果为 0 | 不能走时转到旧接口分支 |
| 3 | 显示对象（`ADAPTER_DISPLAY`）里的一个标志位，下称"旧接口标志" | 该位为 1 时也转到旧接口分支；写入点未查到（在工作区与参考资料里按 `UsingSetTimingsFromVidPn`、`DriverSupportSetTimingsFromVidPn` 搜索也没有结果） |
| 4 | 调 `ADAPTER_DISPLAY::DdiSetTimingsFromVidPn` | 走新接口，由它调驱动的 `DxgkDdiSetTimingsFromVidPn` |
| 5 | 第二次调 `ADAPTER_DISPLAY::DdiSetTimingsFromVidPn` | 单路径、活动、驱动报 `LinkConfigurationFailed` 时的再次调用，见"TargetState 与 ConnectionChangeId"一节 |
| 6 | 调 `VIDPN_MGR::CommitVidPnOnAdapter` | 旧接口分支的入口 |
| 7 | 调 `VIDPN_MGR::CommitVidPn` | `CommitVidPnOnAdapter` 按源提交，共四处 |
| 8 | 调 `ADAPTER_DISPLAY::DdiCommitVidPn` | `VIDPN_MGR::CommitVidPn` 的两个提交出口 |
| 9 | 取适配器记下的 `DxgkDdiCommitVidPn` 指针并调用 | `ADAPTER_DISPLAY::DdiCommitVidPn` 调驱动的 `DxgkDdiCommitVidPn` |
| 10 | 取适配器记下的 `DxgkDdiSetTimingsFromVidPn` 指针并调用 | `ADAPTER_DISPLAY::DdiSetTimingsFromVidPn` 调驱动的 `DxgkDdiSetTimingsFromVidPn` |

- 同一次提交只走一条路。当 `DriverSupportSetTimingsFromVidPn` 返回 1 且显示对象的旧接口标志为 0 时，系统调 `DxgkDdiSetTimingsFromVidPn`，不调 `DxgkDdiCommitVidPn`；否则走 `CommitVidPnOnAdapter` → `CommitVidPn` → `DdiCommitVidPn`。
- 在本映像里，`ADAPTER_DISPLAY::DdiCommitVidPn` 的调用者只有 `VIDPN_MGR::CommitVidPn`；`VIDPN_MGR::CommitVidPn` 的调用者只有 `VIDPN_MGR::CommitVidPnOnAdapter`；`CommitVidPnOnAdapter` 的调用者只有上面第 6 条这一处。整个映像里只有这一条调用链。
- 例外是第 5 条：驱动在成功返回时给单条活动路径报 `LinkConfigurationFailed`（0xD），系统会把这条路径改成不活动后再调一次新接口。这次仍不调 `DxgkDdiCommitVidPn`。
- 两处都挂也可以：`ADAPTER_DISPLAY::CreateDisplayCore` 只在驱动没有挂 `DxgkDdiCommitVidPn` 时要求 `DriverSupportSetTimingsFromVidPn` 成立。

### 驱动支持判定

`DXGADAPTER::DriverSupportSetTimingsFromVidPn` 逐项检查下面四条，全部成立才返回 1。

| 项 | 条件 |
|---|---|
| WDDM 版本 | 适配器记下的 WDDM 版本不小于 `0x2200`，即 `DXGKDDI_WDDMv2_2` `[SDK: d3dkmddi.h:2392]` |
| 驱动接口版本 | 适配器记下的驱动接口版本不小于 `0x7007`；这个值由 `DXGADAPTER::Initialize` 从驱动初始化数据抄入 |
| 新接口指针 | 适配器记下的 `DxgkDdiSetTimingsFromVidPn` 指针非 0 |
| 多平面地址接口 | 适配器有渲染对象时，适配器记下的 `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3` 指针必须非 0（`ADAPTER_DISPLAY_DdiSetVidPnSourceAddressWithMultiPlaneOverlay3` 取的是同一个指针） |

- `DXGADAPTER::UsingSetTimingsFromVidPn` 在上面的判定之外再要求显示对象的旧接口标志为 0。
- `DriverSupportSetTimingsFromVidPn` 不检查任何连接变化接口，见本节"连接变化接口"。

### 调用者

`VIDPN_MGR::SetTimingsFromVidPn` 的调用者共六处，换模式、显示器电源、拓扑与失败清理都在其中。

| 调用者 | 场景 |
|---|---|
| `DmmSetTimingsOnAdapter` | 由 `DXGDEVICE::SetDisplayMode` 与 `CCD_TOPOLOGY::ApplyTopologyOnAdapter` 调 |
| `DmmEnablePathsFromVidPnSource` | 打开一个源的路径 |
| `DmmPowerOnOffTargetsFromSourceIfNecessary` | 按源开关目标的电源 |
| `PowerOnOffVidPnTarget` | 开关单个目标 |
| `DmmRemovePathsFromVidPnSource` | 撤掉一个源的路径 |
| `DmmDisableAllFailurePathsOnAdapter` | 失败后清掉所有失败路径 |

### TargetState 与 ConnectionChangeId

每条路径的输出由 `VIDPN_MGR::CheckDdiSetTimingsViolationOnPathInfo` 核对。它只在 `UsingSetTimingsFromVidPn` 为真时工作，任一条不成立就记一个诊断码点并判这次调用违反约定。

| 项 | 规则 | 违反时的码点 |
|---|---|---|
| 前四个字段 | 输出的 `VidPnTargetId`、`OutputWireColorSpace`、`SelectedWireFormat`、`InputFlags` 与输入逐字相同 | `0x4A0` |
| `OutputFlags` | 只允许 `RecheckMPO`（位 0），其余 31 位为 0 | `0x4AD` |
| `TargetState` 保留位 | 位 31～28 为 0 | `0x4AD` |
| Glitch 保留字节 | `DiagnosticInfo` 的第 4 个字节为 0 | `0x4AD` |
| `ConnectionChangeId` | 必须非 0 | `0x4B6` |
| `ConnectionStatus` | `0xC`、`0xD`、`0xE` 之一，即 `LinkConfigurationStarted`、`LinkConfigurationFailed`、`LinkConfigurationSucceeded` `[SDK: d3dkmddi.h:8961-8974]` | `0x4C6` |
| 路径被移除 | 输入的 `VidPnPathUpdates` 为 `DXGK_PATH_UPDATE_REMOVED`（3）时只能报 `0xE` `[SDK: d3dkmddi.h:9102-9109]` | `0x4D3` |

- 系统按路径核对 `ConnectionStatus` 的取值：`VIDPN_MGR::SetTimingsFromVidPn` 在单路径、活动、客户端类型为 1 或 3 且驱动报 `0xD` 时，把这条路径的输入改成 `VidPnPathUpdates` = 1、`Active` = 0、`IgnoreConnectivity` = 1，再调一次 `DxgkDdiSetTimingsFromVidPn`。正常成功时应报 `0xE`，避免这次多余调用。
- `ConnectionChangeId` 在本映像里只校验非零，并写进诊断事件；没有查到与前一次的值比对的代码（在工作区与参考资料里按 `ConnectionChangeId`、`QueryConnectionChange` 搜索也没有结果）。文档要求状态未变时回前一次报告的状态与同一个 `ConnectionChangeId` `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_set_timing_path_info]`。
- 驱动返回失败（NTSTATUS 为负）时，系统自己改写每条路径的输出：`ConnectionStatus` 置 `0xD`，`OutputFlags` 置 1。驱动不需要在失败时填这些字段。
- 整体结果里的 `ConnectionStatusChanges`（位 0）由 `VIDPN_MGR::SetTimingsFromVidPn` 读取；为 1 时进入上面那条再次调用的分支。

### 连接变化接口

- 挂 `DxgkDdiSetTimingsFromVidPn` 不要求同时挂 `DxgkDdiQueryConnectionChange`。判定函数 `DXGADAPTER::DriverSupportSetTimingsFromVidPn` 只检查 WDDM 版本、驱动接口版本、新接口指针与多平面地址接口四项，`ADAPTER_DISPLAY::CreateDisplayCore` 也不检查连接变化接口。
- 设置时序与连接变化接口各自独立，系统只把两个连接变化槽位绑成一组：`DpiDxgkDdiQueryConnectionChange` 与 `DpiDxgkDdiDisplayDetectControl` 都按适配器连接变化标志里的"驱动实现"位分派；`DpiFdoStartAdapter` 只在驱动初始化数据里的 `DxgkDdiDisplayDetectControl` 与 `DxgkDdiQueryConnectionChange` 两个槽位都非 0 时保留这一位。这一位为 0 时两个接口都走系统自己的队列。
- 驱动实现这两个接口之后，`DxgkDdiQueryChildStatus` 不再被调；队列的取空由系统反复调 `DxgkDdiQueryConnectionChange` 完成，停止于 `STATUS_ALREADY_COMPLETE`。
- 本驱动按注册表开关 `Parameters\ConnChange` 决定挂不挂：挂着时队列与两个接口接管插拔上报，`TargetState` 的 `ConnectionChangeId` 按目标自己的连接变化编号给、状态未变时与上一次同号；开关为 0 或 `SetTimings` 不挂时不挂这两个接口，编号回到常量 1。
- 完整事实见[连接变化模型](connection-change.md)；本驱动的做法见[连接变化的设计](../../display/monitors/connector-change/design.md)。

### RecheckMPO 与 Glitch

- `RecheckMPO` 的文档含义是"这条路径有变化，系统需要再发一次 CheckMPO" `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_set_timing_path_info]`。本映像只在 `CheckDdiSetTimingsViolationOnPathInfo` 里校验保留位；在 `VIDPN_MGR::SetTimingsFromVidPn`、`VIDPN_MGR::CommitVidPnOnAdapter` 与 `DmmSetTimingsOnAdapter` 里没有查到读该位后改变行为的代码（搜索工作区与参考资料，词为 `RecheckMPO`、`OutputFlags`、`0x4AD`）。驱动置 0 或 1 都不会改变本映像对这次提交的处理；系统在 DDI 返回失败时自己把它置 1。
- `GlitchCause`、`GlitchEffect`、`GlitchDuration` 只用于诊断：`DiagnosticInfo`（路径的 `+0x30`）被读进诊断事件 `0x59`，同一处的 `0x58` 事件读 `ConnectionChangeId`。它们不改变时序与提交结果。枚举取值见 `[SDK: d3dkmddi.h:9116-9147]`；没有异常时填 `NONE`（`0xFF`），保留字节填 0。

### 映像与板上版本

- 反汇编所用映像的版本见 [README](README.md#映像版本)。
- 开发板实测：内核转储的 `IMAGE_VERSION` 与用户态崩溃记录的 `Sig[1].Value` 都与这个版本相同。
- 结论：板上的 dxgkrnl 与本节反汇编的映像版本相同，本节的条件对板上有效。
