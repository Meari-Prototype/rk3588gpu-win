# 虚拟模式与合成后参数

- 文档号：`EXT-DXG-VMODE`。

本文件写 dxgkrnl 怎样处理驱动的 `VirtualModeSupport` 能力位、怎样判定一个源处在虚拟模式、系统经哪些途径让源进入虚拟模式，以及合成后参数在呈现、核对、独立翻页与光标四处的处理。
每条写条件、系统的行为与对驱动的影响。本文件的事实除标注外来自 dxgkrnl 的反汇编，句中写明函数名；映像版本见 [README](README.md#映像版本)。
本驱动的取舍见[合成后缩放的设计](../../display/mpo/post-composition/design.md)。

术语：

- 虚拟模式：桌面分辨率（会话视图里的显示模式）与 VidPn 源模式不同，源模式与时序不变，由合成一侧把桌面缩放到源模式。
- DWM 复制：每条路径各用一个源，由 dwm 把同一桌面画进每个源；与之相对的硬件复制是一个源接两个目标。
- 合成后参数：第 3 版核对与呈现里每个源附带的一项整幅变换（翻转位、源矩形、目标矩形、旋转）[SDK: d3dkmddi.h:6514-6534]。

## 能力位的读取

`DXGK_DISPLAY_DRIVERCAPS_EXTENSION` 的 bit1 是 `VirtualModeSupport`（`0x2`）[SDK: d3dkmddi.h:2792-2828]。内核把类型 16 的应答存一份副本在 `ADAPTER_DISPLAY` 里，下文称"能力扩展副本"。

| 读者 | 条件 | 行为 |
|---|---|---|
| `ADAPTER_DISPLAY::Initialize` | 适配器标志 bit10 置位（下一节） | 取 `VirtualModeSupport`；注册表 `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` 下的 DWORD `ForceEnableDWMClone` 存在时以它为准。结果同时写入两个标志："DWM 复制可用"与"虚拟拓扑可用"。高通适配器且 DDI 接口版本低于 WDDM 2.2 时两项直接置 1，与本驱动无关 |
| `ADAPTER_DISPLAY::Initialize` | 适配器标志 bit10 清零，且驱动声明了 `VirtualModeSupport` | 适配器初始化失败，返回 `0xC0000059`，triage 文字 `Force to stop DWM clone supported adapter (…) due to target ID does not support DWM clone` |
| `ADAPTER_DISPLAY::Initialize` | 适配器标志 bit10 清零，未声明 | 两个标志都为 0 |
| `DXGADAPTER::QueryWDDM1_3Caps` | 查询类型 22 `KMTQAITYPE_WDDM_1_3_CAPS` | `SupportVirtualModes`（bit4）取能力扩展副本的 bit1 [SDK: shared/d3dkmdt.h:1933-1949] |
| `QueryDriverCapsExt` | 查询类型 32 `KMTQAITYPE_DRIVERCAPS_EXT` | `VirtualModeSupport` 取能力扩展副本的 bit1，`Usb4MonitorSupport` 取 bit6 [SDK: shared/d3dkmdt.h:2357-2369] |

- "DWM 复制可用""虚拟拓扑可用"两个名称按 triage 文字与注册表值名推断 `[推断]`。

### 适配器标志 bit10：子设备号的高 8 位

- `DpiFdoEnumChildDevices` 对每个 `TypeVideoOutput` 子设备调 `DxgkDWCloneCheckTargetID(ChildUid)`，把结果逐个相与。
- `DxgkDWCloneCheckTargetID` 返回 `(ChildUid & 0xFF000000) == 0`。
- `DpiGetAdapterInfo` 把这个结果写成适配器信息标志的 bit10（`0x400`），`ADAPTER_DISPLAY::Initialize` 读的就是这一位。
- 因此，声明 `VirtualModeSupport` 的驱动，全部视频输出子设备的 `ChildUid` 高 8 位必须为 0，否则适配器无法启动。
  本驱动的 `ChildUid` 是 0 与 1（`RkgDispQueryChildRelations`，`driver/dispout_child.c`）。

## 虚拟模式能力的使用者

"DWM 复制可用"为 1 时下列函数改变行为。表中"未确认"表示仅查到读点，没有查明行为。

| 函数 | "DWM 复制可用"为 1 时 |
|---|---|
| `DxgkGetAdapterDefaultScaling` | 直接返回 4（`ASPECTRATIOCENTEREDMAX`），不查 `VIDPN_MGR::GetAdapterDefaultScaling` |
| `ADAPTER_DISPLAY::ForceIHVScaling` | "虚拟拓扑可用"为 1 且"DWM 复制可用"为 0 时才返回真，即只有虚拟拓扑、没有 DWM 复制时才强制由驱动缩放 |
| `EnforceDriverModelScalingPolicy`、`_EnforceDriverModelScalingPolicy` | 直接返回，不执行按驱动模型版本改缩放的策略 |
| `DxgkQueryMonitorTypeLockHeld` | 按两个标志与监视器的"虚拟模式已禁用"状态（`MonitorIsMonitorVirtualModeDisabled`）给出每个目标的三位标志。`ConvertVidPnPathToPathDescription` 把它写进路径描述的"支持虚拟模式"字节；`IsVirtualModeSupported` 取这一字节判定路径支持虚拟模式，`IsValidCloneGroup` 用它分组；`ConvertPathModalityToDisplayConfig` 把它交给 CCD 一侧 |
| `BTL_TOPOLOGY_CONSTRUCTOR::_ConstructClone` | 允许 DWM 复制；为 0 时只用硬件复制（见[复制模式的设计](../../display/hdmi/clone-mode/design.md)） |
| `OBTAIN_MODES_ON_SOURCE` | 给 `_AddMode` 传另一档参数。参数含义：未确认 |
| `ADAPTER_DISPLAY::CreateCddAllocations` | 跳过按旋转 90°/270° 计算影子面大小的分支。用途：未确认 |
| `BTL_TOPOLOGY_CONSTRUCTOR::_DetermineDefaultTopology` | 仅对内置面板的目标改变缺省拓扑；HDMI 目标与它无关 |
| `SetPointerShapeForDisplaySource`、`SetPointerPositionForDisplaySource` | 有读点。行为：未确认（合成后参数对光标的影响见"光标"一节） |
| `DpiMiracastQueryMiracastSupportForFDO` | 不读"DWM 复制可用"，读"虚拟拓扑可用"：为 1 时把 Miracast 支持查询输出的第 0 字节置 1；为 0 且强制模式为缺省时整个查询返回 `STATUS_NOT_SUPPORTED`（`0xC00000BB`） |

- "虚拟拓扑可用"另有一个不在显示路径上的读者：Miracast 支持查询。`DpiMiracastQueryMiracastSupportForFDO` 把它写进查询输出的第 0 字节；
  它为 0 且强制模式为缺省时，`DxgkMiracastQueryMiracastSupportInternal` 返回 `0xC00000BB`，查询类型 33 与 `netsh wlan show drivers` 的显卡一项据此判"不支持"。
  查询类型 33 由 `DxgkQueryAdapterInfoImpl` 调这个函数：返回 `0xC00000BB` 时给 `NOT_SUPPORTED`（0），否则按输出给 `IHV`（1）或 `MS`（2）。
  查询按全系统给一个回答：处理函数只交出输出缓冲区，函数自己找会话的渲染适配器。链与开发板读数见[系统 Miracast 栈的接入](../../display/miracast/inbox-stack/platform.md#显卡一侧的判定)。
- 路径描述的"支持虚拟模式"字节就是 `DISPLAYCONFIG_PATH_SUPPORT_VIRTUAL_MODE` 的来源：dxgkrnl `ConvertPathModalityToDisplayConfig` 把它抄进 win32k 内部路径里的对应字节，
  user32 `QueryDisplayConfig` 在这一字节非 0 时给路径置 `0x8`（user32 的映像见"进入虚拟模式的途径"一节）。该标志的公开含义："the path supports virtual modes"
  [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/relationship-of-mode-information-to-path-information.md:15-25]。
- 跨适配器复制要求虚拟模式：`HandleMonitorArrival` 在恢复的拓扑要求跨适配器复制、而适配器不支持虚拟模式时，把新显示器按扩展加入，
  triage 文字 `The persisted topology requires cross-adapter clone support however it does not support Virtual Mode. Therefore the new monitor will be added in extend mode.`。它读的是哪一项状态：未确认。
- 用户态取能力的入口有两个：查询类型 22 与 32。哪一个组件据此列出虚拟模式的分辨率：未查到（本机没有 win32kbase 与 dwm 的反汇编）。

## 虚拟模式的判定

- `ADAPTER_DISPLAY::IsInVirtualMode(源)` 逐源判：会话视图的属主计数大于 1，或 `ADAPTER_DISPLAY::IsIdenticalMode` 为假（会话视图的模式与源模式不同），即为虚拟模式。源号为 −1 或 −3 时判全部源。
- `CCD_TOPOLOGY::ApplyTopologyOnAdapter` 在源的拓扑变化之后调 `ADAPTER_DISPLAY::SetCurrentVirtualMode(源, NULL)` 清除该源的虚拟模式。
- `DxgkCddEnable` 仅在 `IsIdenticalMode` 为真时复用显示专用驱动的影子面；`DxgkCddPresentOnScreen` 在调用方给的影子面尺寸与会话视图的虚拟模式尺寸不符时返回失败。

## 进入虚拟模式的途径

本节写系统在什么条件下让一个源的会话视图模式与源模式不同。除 dxgkrnl 外还用到三个映像：

- win32kbase.sys（ARM64）：开发板映像，与 dxgkrnl 同批。
- user32.dll（x64）：电脑上的映像，版本与开发板不同。开发板的 user32 本机没有；两者对同一组公开结构的处理按相同推断 `[推断]`。
- SettingsHandlers_Display.dll（x64）：电脑上的映像，没有符号，只按导入表与调用处传的标志值判断。

### 会话视图的模式从哪里来

- `CCD_TOPOLOGY::ApplyTopologyOnAdapter` 逐源处理：
  - 拓扑变化的源：调 `SetCurrentVirtualMode(源, NULL)` 清除。这是 `SetCurrentVirtualMode` 唯一的直接调用。
  - 其余要更新的源：设时序之前把路径描述里的桌面区域写进源对象 `DISPLAY_SOURCE` 的桌面区域，与旧值不同时记下这个源；
    `DmmSetTimingsOnAdapter` 之后取 `ADAPTER_DISPLAY::GetDisplayModeInfo`（源模式），把宽高换成路径描述里的桌面大小（路径旋转 90°/270° 时对调），
    写成会话视图的模式。这一段是 `SetCurrentVirtualMode` 的内联写法，也是 dxgkrnl 里写入非空模式的唯一一处。
- `ADAPTER_DISPLAY::IsIdenticalMode` 为真要同时满足：会话视图模式的宽高等于源模式的宽高，源的旋转为恒等，源的桌面区域等于 (0, 0, 源宽, 源高)。
- `CCD_TOPOLOGY::ApplyTopology` 的调用方有两个：`DxgkApplyPathsModality`（win32k 交来的拓扑）与 `DisableDWMVirtualModeOnVidPnSource`（见下表 DXGI 一行）。

路径描述的这三项与 CCD 一侧逐项对应。表中"路径描述"是 dxgkrnl 的 `D3DKMT_PATHMODALITY_DESCRIPTOR` 里的项；win32k 的内部路径 `DISPLAYCONFIG_PATH_INFO_INTERNAL` 存同样三项，逐项转换。
三处转换是 dxgkrnl `ConvertPathModalityToDisplayConfig`（查询）、win32kbase `ConvertDisplayConfigPathIntoExistingPathModalityAtIdx`（设置），以及 user32 的查询与设置。

| CCD 一侧（带虚拟模式标志） | 路径描述 | 内核用途 |
|---|---|---|
| 源模式（`sourceModeInfoIdx` 指向的 infoType 1）的宽高 | 桌面大小 | 会话视图的宽高，即桌面分辨率 |
| `DesktopImageRegion` | 桌面区域 | 源对象 `DISPLAY_SOURCE` 的桌面区域 |
| `PathSourceSize` | 源模式大小 | VidPn 源模式的宽高 |
| `DesktopImageClip` | 内部路径与路径描述都不存；查询时报 (0, 0, 桌面宽, 桌面高) | — |

- 结构与下标的拆法见 [SDK: um/wingdi.h:2924-2929]、[SDK: um/wingdi.h:2950-2985]；路径标志 `0x8` 见 [SDK: um/wingdi.h:3018]。
- user32 `SetDisplayConfig` 只在带 `SDC_VIRTUAL_MODE_AWARE`（`0x8000`）[SDK: um/wingdi.h:3357] 时读桌面图像信息，并逐项检查：infoType 为 3，`id` 与 `adapterId` 等于路径的目标；
  `DesktopImageClip` 等于 (0, 0, 源模式宽, 源模式高)；`DesktopImageRegion` 非空且在 (0, 0, `PathSourceSize`) 之内。
  不合时返回 `STATUS_INVALID_PARAMETER_4`，经 `RtlNtStatusToDosError` 交给调用方，按惯例为 `ERROR_INVALID_PARAMETER` `[推断]`。
- user32 `QueryDisplayConfig` 带 `QDC_VIRTUAL_MODE_AWARE`（`0x10`）[SDK: um/wingdi.h:3333] 时按上表反向填写，源模式报桌面分辨率。电脑上（NVIDIA 适配器）实测：路径标志 `0x9`，三项与上表一致。
- 名称"桌面大小""桌面区域"按 dxgkrnl 的函数名 `MakeCloneGroupContentResolutionValid`、`EnsureContentRegionAndDWMClipBoxAreValid` 与 CCD 的字段名推断 `[推断]`。

### 各途径的条件与结果

| 途径 | 系统的处理 | 结果 | 确认程度 |
|---|---|---|---|
| `SetDisplayConfig` 带 `SDC_VIRTUAL_MODE_AWARE` 与桌面图像信息 | 源模式的宽高进路径描述的桌面大小，`PathSourceSize` 进源模式大小，`DesktopImageRegion` 进桌面区域；`ApplyTopologyOnAdapter` 按上一小节写会话视图 | 两者不同即进入虚拟模式：VidPn 源模式与时序取 `PathSourceSize` 与目标模式，桌面取源模式 | 转换与写入反汇编确认（user32 是电脑上的映像）；开发板未实测 |
| `ChangeDisplaySettingsEx` | `CDS_JOURNAL::_FillPathDescriptor` 把 DEVMODE 的宽高同时写进路径描述的桌面大小与源模式大小；请求（`D3DKMT_AUGMENT_CDSJ`）的标志 bit4 置位时只写桌面大小，哪个调用方置这一位：未查明。请求的标志 bit3 置位时，`BTL_CDS_JOURNAL_TOPOLOGY_CONSTRUCTOR::AugmentTopology` 先调 `CCD_TOPOLOGY::DisableDWMCloneAndDWMVirtualMode` | 不进虚拟模式；系统采用路径缩放 | 反汇编确认；开发板实测（切换到 1280×720：源 1280×720、时序 1920×1080） |
| 设置页改分辨率 | SettingsHandlers_Display.dll 只导入 `SetDisplayConfig` 与 `QueryDisplayConfig`，不导入 `ChangeDisplaySettingsEx`；查询标志 `0x2`、`0x4`，设置标志 `0x2a0`、`0xa0`，都不带虚拟模式标志。user32 在不带 `SDC_VIRTUAL_MODE_AWARE` 时，仅对内部查询（类型 −13）两位都置位的路径把源模式同时交作 VidPn 源模式，其余路径只交桌面大小 | 交不了桌面图像信息；VidPn 源模式由系统选时是否与桌面不同：未查明 | 标志反汇编确认（电脑上的映像）；结果未确认，内部查询两位的含义未查明 |
| DXGI 全屏独占换分辨率（`SetFullscreenState`、`ResizeTarget`） | dxgi.dll（开发板映像）导入 `ChangeDisplaySettingsExW`，不导入 `SetDisplayConfig`；按名取 `D3DKMTSetVidPnSourceOwner1`。`DxgkSetVidPnSourceOwner` 在 `DisableDWMVirtualMode` 位 [SDK: shared/d3dkmthk.h:4172-4185] 置位且只有一个源时调 `DisableDWMVirtualModeOnVidPnSource`：取当前拓扑，`DisableDWMCloneAndDWMVirtualMode` 把该源的复制组改成硬件复制、"支持虚拟模式"字节清零、源模式改成桌面大小，再 `Functionalize` 与 `ApplyTopology` | 不进虚拟模式；占有源时可以退出虚拟模式 | 内核一侧反汇编确认；dxgi 换模式走 `ChangeDisplaySettingsExW`、占有时是否置该位：推断（dxgi 没有符号） |
| DWM 复制，两个口分辨率不同 | `CCD_TOPOLOGY::MakeCloneGroupContentResolutionValid` 按组内各路径的桌面区域求一个共同的桌面大小（取最小的宽、高，跳过内置面板与 `DxgkIsVirtualizationDisabledForTarget` 判为禁用的目标），写进组内每条路径的桌面大小；调用者已钉住另一桌面大小的路径不改写，在路径描述里记一个冲突位 | 各路径保留自己的源模式；源模式与共同桌面大小不同的路径进入虚拟模式 | 写入反汇编确认；进入虚拟模式按上一小节推出 |
| 与内置虚拟显示器的跨适配器复制 | 跨适配器只能 DWM 复制，复制组的处理同上一行。系统恢复跨适配器复制的拓扑时要求虚拟模式支持（"虚拟模式能力的使用者"一节的 `HandleMonitorArrival`） | 两个适配器各自保留源模式，桌面大小共用；与之不同的一侧进入虚拟模式 | 推断；公开文档：远程间接显示驱动置 `IDDCX_ADAPTER_FLAGS_USE_SMALLEST_MODE` "ensures that virtual modes are not used" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/iddcx1.4-updates-for-remote-idds.md:32] |
| 恢复保存的拓扑 | `CCD_TOPOLOGY::RetrievePersisted` 调 `_CheckResolvedTopologyForVirtualModeConsistency`：路径描述的"支持虚拟模式"字节为 0 的路径，桌面大小与源模式不同时把源模式改成桌面大小，并清掉桌面区域 | 不支持虚拟模式的路径不会从数据库恢复出虚拟模式 | 反汇编确认 |

- 用户态让单个源进入虚拟模式、且可以指定桌面分辨率的途径，查到的只有第一行。开发板工具 `tools/board/display-mode.ps1` 的 `-Desktop` 形态按第一行实现。
- 不声明 `VirtualModeSupport` 时，第一行的请求会得到什么回答：未确认。可能的回答是 user32 或 win32kbase 拒绝，或内核把源模式改成桌面大小（路径缩放）。
- 示例代码里，虚拟模式复制在不指定分辨率时只给相同的 `cloneGroupId`，并把桌面图像信息的下标写成无效，由系统计算
  [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/ccd-example-code.md:139-205]。

## 合成后参数：呈现

dwm 经 `D3DKMTPresentMultiPlaneOverlay3` 交来 `pPostComposition`（偏移 `0x28`）[SDK: shared/d3dkmthk.h:1196-1216、:1308-1330]。
`DXGCONTEXT::PresentMultiPlaneOverlay3` 依次判下列条件，任一不合返回 `STATUS_INVALID_PARAMETER`（`0xC000000D`）：

| 条件 | 说明 |
|---|---|
| `Flags.Value` 为 0 | 垂直翻转、水平翻转与保留位都不收 |
| `Rotation` 为 1 | 仅收 `D3DDDI_ROTATION_IDENTITY` |
| 源矩形与目标矩形都非空 | `left < right`、`top < bottom` |
| 目标矩形在源模式之内 | `left ≥ 0`、`top ≥ 0`、`right ≤ 模式宽`、`bottom ≤ 模式高`。源矩形不与模式比较 |
| 适配器支持多平面，渲染与显示是同一适配器，第 3 版 DDI 可用（`DXGADAPTER` 里的"第 3 版 DDI 可用"标志） | 否则不收合成后参数 |
| 每个平面的裁剪矩形在"虚拟模式矩形"之内 | 虚拟模式矩形是合成后参数的源矩形；没有合成后参数时是整幅模式。不合时 triage 文字 `Clip rect is outside of virtual mode rect` |

- 模式宽高取自 `ADAPTER_DISPLAY::GetDisplayModeInfo(源)` 的前两个字段；按宽、高读这两个字段是推断，依据是右边界与第一个字段比、下边界与第二个字段比 `[推断]`。
- 内核仅在源矩形不等于 (0, 0, 模式宽, 模式高) 时把这一源记为"合成后缩放生效"，目标矩形不参与这一判定。
  记录在源对象 `DISPLAY_SOURCE`（`ADAPTER_DISPLAY` 里每源一项）的三个字段：生效标志、源宽、源高，由 `UpdatePostComposition` 写入。
- 三项任一变化、且功能开关 `Feature_DesktopDWMCursor` 关着时，`UpdatePostComposition` 排一个工作项，调 `DxgkRedrawCursorForPostCompositon` 重画光标。
- 呈现路径没有把缩放比与能力倍率比较的代码（仅读了合成后参数这一段）。
- 翻页 DDI 的 `DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3.pPostComposition` 由 dxgmms2 从翻页项填写 [SDK: d3dkmddi.h:6542-6557]；它与呈现时的取值是否逐项相同：未确认（没有读 dxgmms2）。

## 合成后参数：核对

- `DxgkCheckMultiPlaneOverlaySupport3` 要求 `PostCompositionCount` 不超过 16（`D3DKMDT_MAX_VIDPN_SOURCES`），否则返回 `STATUS_INVALID_PARAMETER`
  [SDK: shared/d3dukmdt.h:1129-1130]。
- `DXGDEVICE::CheckMultiPlaneOverlaySupport3` 对每一项调 `DISPLAY_SOURCE::SetQueryPostCompositionStateUnsafe` 记下源矩形与目标矩形。
- `CallCheckMultiPlaneOverlaySupport3DDI` 把 `Flags` 的两个翻转位、源矩形、目标矩形与 `Rotation` 原样抄进 `DXGK_MULTIPLANE_OVERLAY_POST_COMPOSITION_WITH_SOURCE`，交给驱动 [SDK: d3dkmddi.h:6789-6803]。
- 因此核对里可以出现翻转与旋转，呈现里不会出现：两者的取值范围不同。

## 合成后参数：内核为独立翻页合成

- `ADAPTER_DISPLAY::DetermineScalingCapabilities(源)` 在 `DmmInitializeAdapter` 与 `VIDPN_MGR::SetTimingsFromVidPn` 里调用，写 `DISPLAY_SOURCE` 的"合成后拉伸"标志。
- 这个标志为 1 的条件：多平面的拉伸不可用（`GetMultiPlaneOverlayCaps` 失败、`MaxRGBPlanes` 为 1、`StretchRGB` 为 0 或 `MaxStretchFactor` 为 1.0 之一），且 `ADAPTER_DISPLAY::GetPostCompositionCaps` 给出的放大倍率大于 1.0。
- `GetPostCompositionCaps` 先把两个倍率写成 1.0；仅在支持多平面、驱动安装了 `DxgkDdiGetPostCompositionCaps`、源在用时才调驱动。
- `PrepareIndependentFlipToken` 在 `ADAPTER_DISPLAY::GetPostCompositionStretching(源)`（读这个标志）为真、分配不是 YUV、开着的平面不超过 1 个时，
  按 `CheckAndUpdateMultiPlaneOverlayFromInternalState` 求出的矩形与应用的矩形比较；两者不同就由内核生成一项合成后参数放进翻页令牌，并调 `UpdatePostComposition`。
- 结论：驱动报告可用的多平面拉伸时，内核不为独立翻页生成合成后参数，即使驱动安装了 `DxgkDdiGetPostCompositionCaps`。

## 合成后参数：光标

- `SetPointerShapeForDisplaySource` 与 `SetPointerPositionForDisplaySource` 在合成后缩放的生效标志为 1 时，以记下的源宽、源高（旋转 90°/270° 时对调）作为光标坐标系的宽高，
  与会话视图（`SESSION_VIEW` 里的矩形）比较；两者相同时不缩放光标的形状与位置。
- 生效标志为 0 时改用源的桌面区域与会话视图比较，两者不同时由内核缩放光标的形状与位置。
- 由此推断：合成后缩放生效时，驱动收到的光标形状与位置是缩放之前的坐标，硬件要把光标与其余平面一起做合成后缩放 `[推断]`。
  SDK 对 `Plane0ForVirtualModeOnly` 的注释同一口径："Stretching plane 0 will also stretch the HW cursor and should only be used for virtual mode support" [SDK: d3dkmddi.h:6688]。

## 两个相关查询类型

| 查询类型 | 内核的回答 | 驱动能否影响 |
|---|---|---|
| 40 `KMTQAITYPE_PANELFITTER_SUPPORT` | 返回 `DXGADAPTER` 里的面板缩放标志。`DXGADAPTER::ReadConfig` 把它写成与"第 3 版 DDI 可用"标志相同的值 | 间接：取决于是否安装第 3 版设扫描地址与接口版本 |
| 46 `KMTQAITYPE_MULTIPLANEOVERLAY_STRETCH_SUPPORT` | `Update` = 1 时写 `ADAPTER_RENDER` 里每源一个字节的拉伸支持表；`Update` = 0 时返回"支持多平面且该字节非 0" [SDK: shared/d3dkmthk.h:1378-1383] | 不能：取值由调用方写入 |
