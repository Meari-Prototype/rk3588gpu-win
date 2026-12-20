# 高级颜色与 HDR 的判定

系统对每个显示目标给出"支持高级颜色吗""支持 HDR 吗"两个读数，读数由用户态的 `DisplayConfigGetDeviceInfo` 取回。本文件写系统在内核里怎样计算这两个读数：函数、条件与每个条件的数据来源。

- 文档号：`EXT-DXG`。
- 事实除标注外来自 dxgkrnl 的反汇编，句中写明函数名；映像版本见 [README](README.md#映像版本)。换系统版本后条件要按新版本重新核。
- 用户态结构的大小与位序见 `[SDK: wingdi.h:3042-3048、3167-3186、3203-3236]`（`GET_ADVANCED_COLOR_INFO` 32 字节、`GET_ADVANCED_COLOR_INFO_2` 36 字节）；驱动侧结构见 `[SDK: d3dkmdt.h:2376-2432]`（`DXGK_MONITORLINKINFO` 与 `DXGK_MONITORLINKINFO_CAPABILITIES`）。

## 两个查询类型

| 类型 | 用户态结构 | 谁读 |
|---|---|---|
| 9 `GET_ADVANCED_COLOR_INFO` | 32 字节 | 所有 Windows |
| 15 `GET_ADVANCED_COLOR_INFO_2` | 36 字节 | Windows 11；能力字里另含 HDR 与广色域的四位 `[SDK: wingdi.h:3212-3236]` |

`tools/board/advcolor.ps1` 对每个活动目标各读一次这两个类型，读数就是本文档判定的结果。

## 调用链

用户态的 `DisplayConfigGetDeviceInfo`（user32.dll）把查询包交给 win32k 的系统调用，win32k 把包转进 dxgkrnl 的 CCD（客户端显示配置）代码；转发层不含判定条件 `[推断]`：dxgkrnl 收到的包就是用户态的 `DISPLAYCONFIG_DEVICE_INFO_HEADER` 原文（`+0x00` 类型、`+0x04` 大小、`+0x08` 适配器 LUID、`+0x10` 目标号），且类型 9/15 的判定全部在 dxgkrnl 内完成。

| 顺序 | 函数 | 含义 |
|---|---|---|
| 1 | `DxgkDisplayConfigDeviceInfo` | 入口。按包头的大小字段与 `DispConfigTypes::GetGetterTypeSize` 核对大小，不符时转到另一段代码再核一次，仍不符回 `0xC000000D` 一类 |
| 2 | `DxgkDisplayConfigDeviceInfoNoAdapter`（由入口调用） | 不需要适配器的类型（SET 一类，类型值为负）在这里处理；类型 9/15 不在其中，返回后由调用流程继续 |
| 3 | GET 处理器（没有公共符号） | 需要适配器的 GET 类型共用这一个处理器，查适配器与监视器 |
| 4 | 同上 | 类型 9 与 15 汇合到同一段判定，其余类型（如 10）另走 |
| 5 | 同上 | 判定完成后按类型分别组装 36 字节或 32 字节的应答 |

- win32k 一侧（`win32kbase.sys`、user32.dll）的映像不在本地，转发层没有反汇编核对；类型 9/15 的全部判定条件都在 dxgkrnl 的上述函数里，转发层不影响结论。取资料时在工作区按文件名与内容搜索过 `win32kbase`、`win32kfull`、`user32`、`DisplayConfigGetDeviceInfo`：没有 win32k 一侧的映像；工作区里的 `dwmcore.dll`（取自开发板的 `System32`）不在类型 9/15 的读路径上（读数由 `advcolor.ps1` 经 `DisplayConfigGetDeviceInfo` 直接取回，不经过 dwm）。

## 判定用的七个输入

类型 9/15 的判定在处理器内依次取下面七个值。前四个来自驱动经 DDI 报告给系统的内容，后三个是系统自己的状态或策略。

| 顺序 | 输入 | 取自 | 函数 |
|---|---|---|---|
| 1 | 目标是否独占一个源（克隆中的从目标记 1） | 系统的客户端 VidPn 拓扑 | 一个没有公共符号的函数：`DmmGetSourceConnectedToTargetInClientVidPn` 取该目标在客户端 VidPn 里的源，`DmmEnumClientVidPnPathTargetsFromSource` 发现同一源上还有别的目标时置位；再由 `ADAPTER_DISPLAY::GetSessionViewOwner` 取会话视图，视图里的一个计数大于 1 也置位（计数的含义未查明） |
| 2 | 监视器对象 `HDXGMONITOR` | 系统按 LUID 与目标号打开 | `MonitorGetMonitorHandle`，监视器实例由 `MONITOR_MGR::_GetMonitorInstance` 管理；打不开时整个查询回 `0xC0000225` |
| 3 | 监视器与链路的 HDR 能力（一个 DWORD，只有最低位进判定） | 驱动经 `DxgkDdiUpdateMonitorLinkInfo` 报的 `MonitorLinkInfo`，加上系统自己解析的显示器描述符 | `MonitorIsMonitorAndLinkHDRCapable` → `MonitorColorState@DxgMonitor::GetMonitorAndLinkHdrCapable`，细节见下节 |
| 4 | 监视器与驱动的广色域能力（布尔） | 同上，读 `MonitorLinkInfo` 的另一位 | `MonitorIsMonitorAndDriverWCGCapable` → `MonitorColorState::GetMonitorAndLinkWcgCapable` |
| 5 | HDR 用户开关、WCG 用户开关 | 监视器对象上由系统记录的状态（`SET_ADVANCED_COLOR_STATE`（类型 -9）与 HDR 的 SET 类型（-15）写入） | `MonitorIsHdrEnabled`、`MonitorIsWcgEnabled` |
| 6 | 目标当前线路格式与输出色彩空间 | 目标模式的 `D3DKMDT_WIRE_FORMAT_AND_PREFERENCE`（驱动在模式集里报）与系统记录的输出色彩空间 | 一个没有公共符号的函数：`DmmGetSourceConnectedToTargetInClientVidPn` 取源后调 `DmmGetCurrentWireFormatAndColorSpace` |
| 7 | 策略是否允许此目标开 HDR | 全局开关与按目标的策略 | `DmmIsHdrAllowedOnTarget`：`DXGGLOBAL` 里的 HDR 全局开关字节为 0 直接不允许；再用 `VIDPN_MGR::GetPathFromTargetInClientVidPn` 取该目标的路径，按 `DMMVIDPNPRESENTPATH::IsHdrAllowedOnVidPnPath` 判定 |

## HDR 能力怎样从 MonitorLinkInfo 得出

`MonitorIsMonitorAndLinkHDRCapable` 先检查监视器对象的"描述符已就绪"标志，把系统缓存的 12 字节 `DXGK_MONITORLINKINFO`（布局 `{UsageHints, Capabilities, DitheringSupport}`，缓存在监视器对象里，内容来自 `DxgkDdiUpdateMonitorLinkInfo` 的应答）抄到栈上，再交给 `GetMonitorAndLinkHdrCapable`。`Capabilities` 的位定义见 `[SDK: d3dkmdt.h:2390-2432]`。

`GetMonitorAndLinkHdrCapable` 按两步算：

| 顺序 | 条件 |
|---|---|
| 1 | 一次虚调用返回的版本值不小于 `0x9C4` 时走下面的判定，否则走同函数尾部的等价路径；两条路径都要求 `Capabilities` 位 2 |
| 2 | 取描述符色度数据（系统按 EDID/DisplayID 自行解析）：位 2 是广色域原色（x,vY），位 3 是 HDR 传递特性；两位全 0 时 HDR 能力直接为 0 |
| 3 | 取 `Capabilities`，测位 2（`HighColorSpace`，`0x4`）：为 0 时 HDR 能力置 0 |
| 4 | 位 2 为 1 时再查三个来源，任一成立即给 HDR 能力置位：两次虚调用，或 `MonitorColorState::EdidSupportsHDR`（读监视器对象上由描述符的 HDR 声明解析出的标志） |
| 5 | 产物的位 1 = 描述符位 2 且 `Capabilities` 位 9（`Hdr10Plus`，`0x200`） |
| 6 | 产物的位 2 = 描述符位 2 且 `Capabilities` 位 10（`DolbyVisionLowLatency`，`0x400`）且 `MonitorColorState` 里的一个字段非 0（含义未查明） |

- 判定真正消费的是产物的位 0（HDR 能力）；位 1、位 2 在类型 9/15 的读路径上没有被消费。
- 广色域能力（输入 4）同样从 `Capabilities` 出发：`MonitorColorState::WcgDriverCapsSet` 测 `Capabilities` 位 1（`WideColorSpace`，`0x2`）；为 1 时再要求 `MonitorColorState` 的 ACM 支持字节非 0（监视器被认定为 Microsoft 批准的 ACM 支持），并要求驱动的 `ColorTransformCaps` 位 3（`Transform_3x4Matrix_WideColor`，`0x8`）为 1，后者经一次虚调用取得。三个条件的判据、原因码与数据来源见[广色域与自动颜色管理的判定](#广色域与自动颜色管理的判定)。

## 两个读数的条件

应答的能力字在 `+0x14`，位序见 `[SDK: wingdi.h:3167-3186、3212-3236]`。把上节的四个布尔记为：HDR 能力（输入 3 的产物位 0）、广色域能力（输入 4）、HDR 用户开关与 WCG 用户开关（输入 5）、独占源（输入 1 为 0 时独占）。

| 位 | 字段（类型） | 条件 |
|---|---|---|
| 0 | `advancedColorSupported`（9 与 15） | （HDR 能力或广色域能力）且目标独占源 |
| 1 | `advancedColorEnabled`（9）/`advancedColorActive`（15） | 当前输出色彩空间或线路格式已是高级颜色（输入 6 的两个派生布尔任一为真） |
| 2 | `wideColorEnforced`（9；15 同槽保留） | 由两个用户开关、线路格式的广色域属性与两个能力合成，典型读数为 0 |
| 3 | `advancedColorForceDisabled`（9）/`advancedColorLimitedByPolicy`（15） | 策略不允许（`DmmIsHdrAllowedOnTarget` 取反） |
| 4 | `highDynamicRangeSupported`（15） | HDR 能力且目标独占源 |
| 5 | `highDynamicRangeUserEnabled`（15） | HDR 用户开关 |
| 6 | `wideColorSupported`（15） | 广色域能力且目标独占源 |
| 7 | `wideColorUserEnabled`（15） | WCG 用户开关 |
| — | `colorEncoding`（9 与 15，`+0x18`） | `ConvertDmmToDisplayConfigColorEncoding` 把系统记录的输出色彩空间转成枚举 |
| — | `bitsPerColorChannel`（9 与 15，`+0x1C`） | `GetColorDepthFromPickedWireFormat` 从选中的 `D3DKMDT_WIRE_FORMAT_AND_PREFERENCE` 取位深 |
| — | `activeColorMode`（15，`+0x20`） | 色彩空间为 HDR 记 2，线路格式为广色域记 1，否则 0 |

- 依据：dxgkrnl 的反汇编（GET 处理器的应答组装段）。
- 类型 9 的分支重复同样的公式，只填 32 字节结构里存在的字段。
- 两个用户开关（位 5、位 7）与两个能力（位 0、位 4、位 6）互不影响：能力为 0 时开关打不开（SET 类型被系统拒绝 `[推断]`），读数保持 `supported=0`、`hdrUserEnabled=0`。

## 对驱动的要求

| 要求 | 来源 | 系统用它判什么 |
|---|---|---|
| `DxgkDdiUpdateMonitorLinkInfo` 必须挂（不挂启动失败 `0xC00000BB`，见 [adapter-startup.md](adapter-startup.md#按返回码定位)） | `DXGK_MONITORLINKINFO` 的填空者 | 整条链 |
| `MonitorLinkInfo.Capabilities` 的位 2（`HighColorSpace`，`0x4`）：驱动支持在广色域之外按显示器传递特性输出（高级颜色扫描输出） | `[SDK: d3dkmdt.h:2396]`；注释见 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ns-d3dkmdt-_dxgk_monitorlinkinfo_capabilities] | `advancedColorSupported`、`highDynamicRangeSupported` |
| `MonitorLinkInfo.Capabilities` 的位 1（`WideColorSpace`，`0x2`）：驱动支持把源内容按显示器原色矩阵变换并发出相应信令 | `[SDK: d3dkmdt.h:2395]` | `advancedColorSupported`、`wideColorSupported` |
| 描述符的广色域原色与 HDR 声明由系统按显示器描述符自行解析，判定不经手驱动；本驱动的口是外部 HDMI，`QueryAdapterInfo` 类型 20（`DISPLAYID_DESCRIPTOR`）应答没有 DisplayID 描述符（`driver/qai.c`），系统退用 EDID 解析。开发板实测：Pixio 的 EDID 声明 BT.2020 与 ST2084，两台显示器的名字都已被系统解析出来 | 本文件"HDR 能力怎样从 MonitorLinkInfo 得出"第 2 步 | HDR 能力与广色域能力的入口 |
| 目标模式的 `WireFormatAndPreference` 照实报位深 | 输入 6 | `bitsPerColorChannel`、`colorEncoding`、`activeColorMode`、`advancedColorActive` |

- 查询适配器信息的类型 16（`DISPLAY_DRIVERCAPS_EXTENSION`，`HdrARGB10ScanoutSupport`、`Hdr10MetadataSupport` 所在）不在本判定链里：类型 9/15 的处理器从打开适配器到写完应答没有读它。扩展位另有用途，见 [adapter-startup.md](adapter-startup.md)。
- `DitheringSupport` 只用于抖动声明，与本文档的判定无关。

## 开发板读数的对照

开发板实测：两台显示器的读数都是 `supported=0`、`hdrSupported=0`、`wideColorSupported=0`，其余字段正常。逐条对照：

| 读数 | 本驱动的现状 | 结论 |
|---|---|---|
| `advancedColorSupported=0`、`highDynamicRangeSupported=0` | `RkgDispUpdateMonitorLinkInfo` 把 `Capabilities.Value` 清零（`driver/dispout_vidpn.c`），板上报 `link info: target N caps 0` | `Capabilities` 位 2（`HighColorSpace`）为 0，HDR 能力为 0 |
| `wideColorSupported=0` | 同上 | `Capabilities` 位 1（`WideColorSpace`）为 0，广色域能力为 0 |
| `limitedByPolicy=0`、`advancedColorForceDisabled=0` | 策略全局开关与拓扑检查通过 | 策略不是缺项 |
| `colorEncoding=RGB(0)`、`bitsPerColorChannel=8`、`activeColorMode=SDR(0)` | 模式表报告了线路格式位，系统选 RGB 8 位 | 线路格式读路正常，不是缺项 |
| `advancedColorActive=0`、两个用户开关位 0 | 能力为 0 时系统不接受 SET | 读数自洽，不是缺项 |

缺的一项是 `DxgkDdiUpdateMonitorLinkInfo` 没有置 `MonitorLinkInfo.Capabilities`：补上位 2（`HighColorSpace`）与位 1（`WideColorSpace`）后，EDID 带广色域原色与 HDR 声明的那台（Pixio）`advancedColorSupported` 与 `highDynamicRangeSupported` 应翻成 1，`wideColorSupported` 也应翻成 1（若仍为 0，缺的是文末"待核实"第二条的系统侧标志）；EDID 不带的那台（Linkr）三个读数都保持 0，因为 HDR 能力与广色域能力还有描述符这道门槛，Linkr 的 EDID 没有这两项声明。这也给出一个区分两台显示器的板上对照。改法与位置写在 [HDR10 信令](../../display/hdr/hdr10-signaling/README.md)的"系统要求"一节。

## 打开 HDR 时系统的调用

用户态用 `DisplayConfigSetDeviceInfo` 提交 `SET_ADVANCED_COLOR_STATE`（类型 10）与 `SET_HDR_STATE`（类型 16）打开 HDR。本节写这两个 SET 类型在 dxgkrnl 里的分派、系统随后触发的时序提交、类型 16 扩展位的作用，以及开关 `SetTimings` 对输出色彩空间下发的影响。事实除标注外来自 dxgkrnl 的反汇编（映像版本见 [README](README.md#映像版本)）。

### 调用顺序

| 顺序 | 动作 | 函数 | 结果 |
|---|---|---|---|
| 1 | SET 类型在不需要适配器的入口分派 | `DxgkDisplayConfigDeviceInfoNoAdapter`（由 `DxgkDisplayConfigDeviceInfo` 调用） | SET 类型在 dxgkrnl 内以负值分派；类型 9/15 的判定处理器不参与 |
| 2 | 把 HDR 风味、亮度策略与高级颜色参数写进监视器对象 | `MonitorSetHdrFlavor`、`MonitorSetHdrBrightnessPolicy`、`MonitorSetAdvancedColorParams` | 监视器对象上的 HDR 用户开关置位，供"判定用的七个输入"的输入 5（`MonitorIsHdrEnabled`）读取 |
| 3 | 记录适配器与监视器色彩状态上的 HDR 启用状态 | `ADAPTER_DISPLAY::SetHdrEnabled`、`MonitorColorState::SetHdrEnabled` | 写入 triage 码点 `0x17F6` 与 `0x17F7` |
| 4 | 重新套用显示配置，触发一次时序提交 | `VIDPN_MGR::SetTimingsFromVidPn` | 按[时序提交的两个 DDI](vidpn-modes.md#时序提交的两个%20DDI) 的五个条件，选择调用 `DxgkDdiSetTimingsFromVidPn` 或 `DxgkDdiCommitVidPn` |
| 5 | 提交成功后系统记录该目标的输出色彩空间与线路格式 | `DmmGetCurrentWireFormatAndColorSpace` | 应答的 `colorEncoding` 转为对应的编码；色彩空间为 HDR 时 `activeColorMode` 记 2 |

- `OutputWireColorSpace` 是 `DXGK_SET_TIMING_PATH_INFO` 的字段 `[SDK: d3dkmddi.h:9156-9219]`，只在调用 `DxgkDdiSetTimingsFromVidPn` 时传入；`DXGKARG_COMMITVIDPN` 没有色彩空间字段。字段的解码见[时序提交新接口的设计](../../display/topology/set-timings/design.md#路径信息换成提交计划的输入)。
- 开关 `SetTimings` 缺省为 1，驱动挂 `DxgkDdiSetTimingsFromVidPn`，从时序提交收到 `OutputWireColorSpace`。注册表把它写成 0 时 `DxgkDdiSetTimingsFromVidPn` 槽位为 `NULL`，系统在 `VIDPN_MGR::SetTimingsFromVidPn` 判定后调用 `DxgkDdiCommitVidPn`（[一次提交走哪条路](vidpn-modes.md#一次提交走哪条路)）。此时用户开关仍生效、`activeColorMode` 变为 2，但驱动从时序提交这一路收不到 `OutputWireColorSpace`：驱动按提交模式记账，不记录 `G2084_P2020`。开关的取值与回退见[时序提交新接口](../../display/topology/set-timings/README.md#开关与挂接)。
- 驱动在时序提交上返回失败时，系统把每条路径置 `ConnectionStatus` = `0xD`、`RecheckMPO` = 1；`0xC01E0300` 与 `0xC01E0338` 两个码另触发 `MCC_IGNORE` 重提交或子设备重新查询；两种提交路径都不换回提交前的 VidPn。见[系统收到失败之后](vidpn-modes.md#系统收到失败之后)。

### 类型 16 的扩展位

查询类型 16（`DISPLAY_DRIVERCAPS_EXTENSION`）的 `HdrARGB10ScanoutSupport`、`HdrFP16ScanoutSupport` 与 `Hdr10MetadataSupport` 不在类型 9/15 的判定链里：类型 9/15 的处理器从打开适配器到写完应答没有读这三位。它们声明驱动能扫描的 HDR 主表面格式与能否接收元数据 `[SDK: d3dkmddi.h:2792-2828]`。

| 位 | 作用 | 本驱动的取值 |
|---|---|---|
| `HdrARGB10ScanoutSupport` | 声明支持 10 位整数主表面扫描；系统据此按 10 位整数主表面组织 HDR 内容 `[推断]` | 开关 `HdrCaps` 为 1（缺省）时置位 |
| `HdrFP16ScanoutSupport` | 声明支持 FP16 主表面扫描；VOP2 不能扫描 FP16，本驱动恒为 0 | 恒 0 |
| `Hdr10MetadataSupport` | 接口 2.7 及以上时，决定 `pHDRMetaData` 是否随第 3 版设扫描地址下发 `[推断]` | 开关 `HdrCaps` 为 1（缺省）且接口 2.7 及以上时置位 |

本驱动的取值见 [HDR10 信令](../../display/hdr/hdr10-signaling/README.md#开关与能力位)。

- 两个扫描位都为 0 时，未查到系统据此直接拒绝 SET 的分支。查过的函数与词是 `DxgkDisplayConfigDeviceInfoNoAdapter`、`MonitorSetHdrFlavor`、`MonitorSetAdvancedColorParams`、`ADAPTER_DISPLAY::SetHdrEnabled`、`MonitorIsMonitorAndLinkHDRCapable`、`MonitorIsMonitorAndDriverWCGCapable`、类型 16 的读取点与 `HdrFP16ScanoutSupport`；目录是 `docs/external/dxgkrnl/` 与 `docs/display/hdr/`。类型 9/15 的判定链不读这三位，因此缺扫描能力不改变 `advancedColorSupported` 与 `highDynamicRangeSupported` 的读数。
- 类型 9/15 的判定与 SET 的受理不读源模式集的像素格式。类型 9/15 的七个输入里与格式有关的是目标模式的 `WireFormatAndPreference`；`bitsPerColorChannel` 也由 `GetColorDepthFromPickedWireFormat` 从线路格式得出。查过的函数与词是 `MonitorIsMonitorAndLinkHDRCapable`、`MonitorIsMonitorAndDriverWCGCapable`、`SetHdrEnabled`、`MonitorSetHdrFlavor`、`DxgkDisplayConfigDeviceInfoNoAdapter` 与源模式集 `Format` 的读取点；目录是 `docs/external/dxgkrnl/` 与 `docs/display/hdr/`。没有查到读取源模式集 `Format` 决定是否允许打开 HDR 的调用点。打开 HDR 之后系统重新套用显示配置，最佳模式逻辑在这一步核对源模式的像素格式：先按输出色彩空间定出 HDR 主表面像素格式，再用 `BmlPixelFormatMatchHdrPixelFormat` 比对，FP16 一档只认 113，10 位一档只认 31 或 35，依据见[自动颜色管理的平台事实](../../display/hdr/auto-color/platform.md#主表面像素格式与线路)。没有对得上的源模式时系统保持 SDR，一次提交也不发。因此 HDR 能用的目标要在源模式集里另报一份 31 的源模式，本驱动的条件与提交记账见 [10 位主表面扫描的设计](../../display/hdr/argb10-scanout/design.md)的"源模式"。

## 广色域与自动颜色管理的判定

自动颜色管理（Auto Color Management，ACM）是"在 SDR 显示器上打开高级颜色"。它与 HDR 共用高级颜色的判定链：两块能力都汇进 `advancedColorSupported`，ACM 打开之后另换线路色彩空间与主表面像素格式。用户态读 `GET_ADVANCED_COLOR_INFO_2`（类型 15）的 `wideColorSupported`、`wideColorUserEnabled` 与 `activeColorMode`，写 `SET_WCG_STATE`（类型 17）[SDK: um/wingdi.h:3050、3212-3241、3258-3271]。

### 广色域能力的三个条件

`MonitorIsMonitorAndDriverWCGCapable` 核对监视器对象后，把系统缓存的 12 字节 `DXGK_MONITORLINKINFO` 交给 `MonitorColorState::GetMonitorAndLinkWcgCapable`（另有不带原因码的重载）。三个条件全成立才为真：

| 顺序 | 条件 | 数据来源 | 判定 |
|---|---|---|---|
| 1 | 驱动声明广色域，或监视器组件给了覆盖值 | `Capabilities` 位 1（`WideColorSpace`，`0x2`）[SDK: d3dkmdt.h:2395]；为 0 时查询监视器组件的 `OverrideWCGCapabilities`（GUID `E55026B6-496B-4ACC-B371-A1211D829ABD`） | `MonitorColorState::WcgDriverCapsSet` 测 `Capabilities` 位 1；为 0 时两次虚调用，任一为真也成立 |
| 2 | 监视器被认定为 Microsoft 批准的 ACM 支持 | `MonitorColorState` 的 ACM 支持字节，由 `SetWcgPolicySupported` 写入 | 字节为 0 即失败 |
| 3 | 驱动声明广色域扫描能力 | `ColorTransformCaps` 位 3（`0x8`，`Transform_3x4Matrix_WideColor`）[SDK: d3dkmddi.h:1889-1917] | 测这一位 |

- 条件 2 的值来自监视器组件的命名值：`MonitorColorState::OnFunctionDriverArrival` 查 `MicrosoftApprovedAcmSupport`（另要求版本值不小于 `0xBB8`），经 `SetWcgPolicySupported` 写进 ACM 支持字节。同一函数还查 `EnableIntegratedPanelAcmByDefault`、`AutoColorManagementEnabled` 与 `AutoColorManagementSupported`。
- 失败原因按位或进第三个出参：`0x2` = 条件 1 不成立，`0x4` = 条件 2 不成立，`0x8` = 条件 3 不成立，`0x1` = 三条都成立而 `WcgDriverCapsSet` 仍为假的分支。原因枚举的成员名与位义未在映像里查到。
- `Capabilities` 位 1 与 `ColorTransformCaps` 位 3 是两位不同的能力：前者表示"驱动支持按显示器原色变换并发出相应信令"，后者表示"扫描广色域数据时能做 3×4 变换"。只报一位不足。

### 用户开关与随后的提交

- 类型 17 最终落到 `MonitorEnableDisableWcg`：比较 `MonitorColorState` 的 WCG 用户开关字节与请求值，不同则调 `SetWcgEnabled` 写位并通知父对象与监视器组件；`MonitorIsWcgEnabled` 读的就是这一字节。
- 开关生效后系统重新提交显示配置：`VIDPN_MGR::SetTimingsFromVidPn` 按[一次提交走哪条路](vidpn-modes.md#一次提交走哪条路)选 `DxgkDdiSetTimingsFromVidPn` 或 `DxgkDdiCommitVidPn`。输出色彩空间是 `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_G22_P709_WCG`（30）[SDK: shared/d3dukmdt.h:986]；只有走前者时驱动才在 `OutputWireColorSpace` 里读到它。
- BML 一侧在 `BmlPreparePathOrderAndVidPn` 里依次调 `MonitorIsHdrEnabled`、`IsHdrAllowedOnVidPnPath`、`MonitorIsMonitorAndDriverWCGCapable` 与 `MonitorIsWcgEnabled`，据此选这次提交的线路色彩空间。

### 主表面的像素格式

- `SourcePixelFormatSupportsWCG` 只认 `D3DDDIFMT_A16B16G16R16`（36）与 `D3DDDIFMT_A16B16G16R16F`（113）[SDK: shared/d3dukmdt.h:817、882]；`SourcePixelFormatSupportsHDR` 的代码与它相同，认的格式也相同。
- `SourcePixelFormatSupportsSDRHighBpp` 只认 `D3DDDIFMT_A2B10G10R10`（31）与 `D3DDDIFMT_A2R10G10B10`（35）[SDK: shared/d3dukmdt.h:812、816]。10 位整数主表面在系统眼里是"高色深 SDR"，不是广色域。
- `ADAPTER_DISPLAY::DetermineHdrPixelFormatFromColorSpace` 对 `G22_P709_WCG`（30）返回 `DISPLAYCONFIG_HDR_PIXEL_FORMAT` 的 3；该枚举不在公开头文件里，取值 3 对应的内存格式未查到。
- 官方文档写明高级颜色打开时 DWM 用 FP16 合成 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range]，ACM 打开后同样改用 FP16 [网页: https://devblogs.microsoft.com/directx/auto-color-management/]。

### 打开之后的下发

| 顺序 | 接口 | 内容 | 依据 |
|---|---|---|---|
| 1 | `DxgkDdiSetTimingsFromVidPn` 或 `DxgkDdiCommitVidPn` | 重新提交，线路色彩空间 30 | 本节"用户开关与随后的提交" |
| 2 | `DxgkDdiSetTargetAdjustedColorimetry` 或 `…2` | 原色、白点、亮度与 SDR 白点 | `MonitorColorState::SendAdjustedHDRParamsToDriver` → `KernelDriver::SetTargetAdjustedColorimetry` → `DpiSetTargetAdjustedColorimetry`；第二版多 SDR 白点 [SDK: km/dispmprt.h:2419-2490、2927、2970] |
| 3 | `DxgkDdiSetTargetGamma` | 类型 4 的 3×4 矩阵 | `MonitorGammaState::_SetColorSpaceTransform` 按 `_GetMostCapableColorSpaceTransform` 选出的类型转换 |

- `_GetMostCapableColorSpaceTransform` 只返回类型 4（`ColorTransformCaps` 位 2 为 1）或类型 2（位 0 为 1），不返回类型 5，因此第 2 版矩阵最终仍以类型 4 交给驱动 [推断]。
- 类型 31（`QUERYTARGETGAMMACAPS`）只被 `MonitorColorState::_QueryColorSpaceTransformCaps` 使用，调用方是 `MonitorGetColorPipelineState`、`MonitorGetColorPipelineState2` 与 `MonitorGammaState::OnIoctl`；下发矩阵不经过它。

### 与 HDR 的差别

| 项 | HDR | ACM |
|---|---|---|
| 用户入口 | 类型 10 `SET_ADVANCED_COLOR_STATE` 与类型 16 `SET_HDR_STATE` | 类型 17 `SET_WCG_STATE` |
| 驱动侧门槛 | `Capabilities` 位 2（`HighColorSpace`） | `Capabilities` 位 1（`WideColorSpace`）与 `ColorTransformCaps` 位 3 |
| 线路色彩空间 | `G2084_P2020`（12） | `G22_P709_WCG`（30） |
| 主表面 | 10 位整数（`HdrARGB10ScanoutSupport` 声明后）或 FP16 | 16 位整数或 FP16，无 10 位整数一档 |
| 监视器策略 | 描述符的 HDR 声明 | 监视器组件的 ACM 支持值 |

- 本项目的结论（本硬件做不到 ACM）与替代方案写在[自动颜色管理的设计](../../display/hdr/auto-color/design.md)。

## 待核实

- `GetMonitorAndLinkHdrCapable` 开头那次虚调用返回的版本值（阈值 `0x9C4`）对应哪个版本量：两条路径都要求 `Capabilities` 位 2，阈值只决定要不要描述符这道门槛，不影响结论。
- `DISPLAYCONFIG_HDR_PIXEL_FORMAT` 的 3 是否为 16 位主表面：枚举不在公开头文件里，反汇编只给出取值与分支。
- 监视器组件的命名值（`AutoColorManagementSupported`、`MicrosoftApprovedAcmSupport` 等）落在哪一处持久存储：dxgkrnl 只经组件接口按名字读写，写入方未追到。
- `DMMVIDPNPRESENTPATH::IsHdrAllowedOnVidPnPath` 内部读的策略项。
- 监视器对象里 `DXGK_MONITORLINKINFO` 缓存由哪一条调用链写入：`DXGMONITOR::_UpdateLinkInfo` → `KernelDriver::UpdateMonitorLinkInfo` → `ADAPTER_DISPLAY::DdiUpdateMonitorLinkInfo` 之后，写入点没有逐条核对，读出点（`MonitorIsMonitorAndLinkHDRCapable` 里）已核。
- 类型 9/15 之外，`MonitorGetAdvancedColorParams` 另被 `DxgkGetAdapterDeviceDesc` 与 `DxgkGetMonitorInternalInfo` 调用，服务于颜色空间转换一类查询；这两个函数经函数表被间接调用，调用方没有追到底，与本文件的判定无关。
