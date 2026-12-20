# 自动颜色管理的平台事实

本文件写 Windows 11 的自动颜色管理（Auto Color Management，下称 ACM）在本项目的系统版本与硬件上怎样被判出来、打开之后系统向驱动下发什么，以及本驱动现有的取值。结论写在 [design.md](design.md)。

- 文档号：`DSP-HDR-ACM`。
- 依据：dxgkrnl.sys 10.0.26100.9444（ARM64）的反汇编。换系统版本后条件要重新核对。
- 广色域（Wide Color Gamut，下称 WCG）与 ACM 用同一套判定：ACM 是"在 SDR 显示器上打开高级颜色"的名字，判定与下发链路与 HDR 共用。

## 广色域能力怎样判出来

类型 15（`GET_ADVANCED_COLOR_INFO_2`）的 `wideColorSupported` 与 ACM 开关的可选性都来自同一个布尔。`MonitorIsMonitorAndDriverWCGCapable` 核对监视器对象后把它交给 `MonitorColorState::GetMonitorAndLinkWcgCapable`（另有一个不带原因码的重载）判定，三个条件全成立才为真：

| 顺序 | 条件 | 取值来源 | 反汇编 |
|---|---|---|---|
| 1 | 驱动声明的广色域能力，或监视器组件的覆盖值 | `DXGK_MONITORLINKINFO.Capabilities` 位 1（`WideColorSpace`，`0x2`）[SDK: shared/d3dkmdt.h:2395]；为 0 时再查询监视器组件 `OverrideWCGCapabilities`（GUID `E55026B6-496B-4ACC-B371-A1211D829ABD`） | `MonitorColorState::WcgDriverCapsSet`：`Capabilities` 位 1 置位时直接回真，否则两次虚调用，任一为真也算成立 |
| 2 | 监视器被认定为"Microsoft 批准的 ACM 支持" | `MonitorColorState` 里记录这一认定的一个字节（下称 ACM 认定字节），由 `SetWcgPolicySupported` 写入 | 读 ACM 认定字节，为 0 即失败 |
| 3 | 驱动声明了广色域扫描能力 | `ColorTransformCaps` 位 3（`0x8`，`Transform_3x4Matrix_WideColor`）[SDK: d3dkmddi.h:1889-1917] | 读驱动报的 `ColorTransformCaps`，测位 3 |

- 第 2 条的值来自监视器组件（`IMonitorComponent`）的命名值，`MonitorColorState::OnFunctionDriverArrival` 在函数驱动到场时查询 `MicrosoftApprovedAcmSupport`，另要求一次虚调用返回的版本值不小于 `0xBB8`，把结果写进 ACM 认定字节；同一处还会查 `EnableIntegratedPanelAcmByDefault`（内置屏）与 `AutoColorManagementEnabled`。这一串是监视器与系统的策略，驱动不能设置。
- 失败时原因码写在第三个出参里，按位或起来（依据：`GetMonitorAndLinkWcgCapable` 的反汇编）：

| 位 | 含义 |
|---|---|
| 0x2 | `Capabilities` 位 1 没有置位，且监视器组件没有覆盖值 |
| 0x4 | ACM 认定字节为 0，即监视器未被认定为 Microsoft 批准的 ACM 支持 |
| 0x8 | `ColorTransformCaps` 位 3（`0x8`）没有置位 |
| 0x1 | 前三条都成立而 `WcgDriverCapsSet` 仍为假时写入，即驱动侧没有登记色彩能力对象 |

- 原因码只出现在反汇编里，本机没有符号与源码，`MonitorAndLinkWCGIncapableReason` 的成员名与位义未查到。查过的词是 `MonitorAndLinkWCGIncapableReason`、`WCGIncapable`、`WcgDriverCapsSet`，目录是 `docs/external/dxgkrnl/` 与 `docs/display/`。

## 用户开关与系统动作

- 用户态用 `DISPLAYCONFIG_DEVICE_INFO_SET_WCG_STATE`（类型 17）打开或关闭 ACM [SDK: um/wingdi.h:3050、3258-3271]；`tools/board/advcolor.ps1 -Wcg on` 走的就是这个类型（[板载脚本说明](../../../testing/helpers/board-scripts/README.md)）。读数在类型 15 的 `wideColorSupported`、`wideColorUserEnabled` 与 `activeColorMode`（1 = WCG）[SDK: um/wingdi.h:3212-3241]。
- 类型 17 的处理最终落到 `MonitorEnableDisableWcg`：读监视器对象，比较 `MonitorColorState` 里的 WCG 开启标志与请求值，不同则调 `SetWcgEnabled` 写入，再通知父对象与监视器组件。`MonitorIsWcgEnabled` 读的就是这个标志。
- 开关只有在 `advancedColorSupported` 为 1 时才可选；该位要求（HDR 能力或 WCG 能力）且目标独占一个源，条件见 [高级颜色与 HDR 的判定](../../../external/dxgkrnl/advanced-color.md#两个读数的条件)。能力为 0 时系统的 SET 被拒，读数保持 `wideColorUserEnabled=0`。
- 开关生效后系统重新提交一次显示配置：`VIDPN_MGR::SetTimingsFromVidPn` 按[时序提交的两个 DDI](../../topology/set-timings/design.md) 的五个条件选 `DxgkDdiSetTimingsFromVidPn` 或 `DxgkDdiCommitVidPn`。走前者时输出的色彩空间是 `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_G22_P709_WCG`（30）[SDK: shared/d3dukmdt.h:986]；`SetTimings` 为 1（缺省）时驱动才能在 `DXGK_SET_TIMING_PATH_INFO.OutputWireColorSpace` 里读到它。
- BML 选色彩空间时在 `BmlPreparePathOrderAndVidPn` 里调用 `MonitorIsWcgEnabled` 与 `MonitorIsMonitorAndDriverWCGCapable`，据此决定这次提交用哪种线路色彩空间；同一函数还调用 `MonitorIsHdrEnabled` 与 `IsHdrAllowedOnVidPnPath` 做 HDR 一侧的判定。

## 主表面像素格式与线路

- 系统判定"源像素格式是否支持广色域"的谓词是 `SourcePixelFormatSupportsWCG`：只认 `D3DDDIFMT_A16B16G16R16`（36）与 `D3DDDIFMT_A16B16G16R16F`（113）两种格式 [SDK: shared/d3dukmdt.h:817、882]，其余一律为假。`SourcePixelFormatSupportsHDR` 与它是同一份代码（链接器把同形的函数合并）。
- 10 位整数格式归另一个谓词 `SourcePixelFormatSupportsSDRHighBpp`：认 `D3DDDIFMT_A2B10G10R10`（31）与 `D3DDDIFMT_A2R10G10B10`（35）[SDK: shared/d3dukmdt.h:812、816]。也就是说，10 位主表面在系统眼里是"高色深 SDR"，不是广色域。
- 广色域与 ACM 的主表面是 16 位精度：官方文档写明打开高级颜色后 DWM 用 IEEE 半精度浮点（FP16）合成 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range]，官方博客写明 ACM 打开后 DWM 的合成改用 FP16 [网页: https://devblogs.microsoft.com/directx/auto-color-management/]。
- 系统给广色域色彩空间配的主表面像素格式：`ADAPTER_DISPLAY::DetermineHdrPixelFormatFromColorSpace` 对 `G22_P709_WCG`（30）返回 `DISPLAYCONFIG_HDR_PIXEL_FORMAT` 的 3，该枚举不在公开头文件里，取值 3 对应的内存格式没有直接的符号可查。`BmlPixelFormatMatchHdrPixelFormat` 按这一枚举核对 `D3DDDIFORMAT`，其中 FP16 走一支，10 位与 8 位走另一支。
- 驱动没有能扫描这两种格式的硬件通路：本驱动的 `HdrFP16ScanoutSupport` 恒为 0，VOP2 的扫描格式只有 8 位与 10 位 RGB 与 YUV（[HDR10 信令](../hdr10-signaling/README.md#开关与能力位)）。

## 打开之后系统调的 DDI

| 顺序 | DDI | 内容 | 依据 |
|---|---|---|---|
| 1 | `DxgkDdiSetTimingsFromVidPn` 或 `DxgkDdiCommitVidPn` | 重新提交，线路色彩空间 `G22_P709_WCG`（30） | 本文件上面"用户开关与系统动作" |
| 2 | `DxgkDdiSetTargetAdjustedColorimetry` 或 `…2` | 监视器的原色、白点、亮度与 SDR 白点 | `MonitorColorState::SendAdjustedHDRParamsToDriver` 经 `KernelDriver::SetTargetAdjustedColorimetry`、`DpiSetTargetAdjustedColorimetry` 下发；第二版的参数比第一版多 SDR 白点 [SDK: km/dispmprt.h:2419-2490、2927、2970] |
| 3 | `DxgkDdiSetTargetGamma` | 颜色矩阵（类型 4，或系统内部按第 2 版合成后仍按类型 4 送） | `MonitorGammaState::_SetColorSpaceTransform` 选"能力最高的类型"后转换；该类型来自 `_GetMostCapableColorSpaceTransform`，只看 `ColorTransformCaps` 位 2（`0x4`）与位 0（`0x1`），分别返回类型 4 与类型 2 |

- SDR 白点：`SendAdjustedHDRParamsToDriver` 先调 `_IsColorSpaceHdr`；非 HDR 时取 1000，HDR 时取 `MonitorColorState` 里记录的 SDR 白点值，经一次乘加换算后填进结构；该字段的单位与 SDK 定义未查到（本机 WDK 没有 km 头目录）。触发点是 `OnOutputColorspaceUpdated`、`SetSDRWhiteLevel`、`OnBrightnessNitsUpdated` 与 `_ReevaluateColorAndLuminanceSources`。
- 类型 5（`MATRIX_V2`）：`_GetMostCapableColorSpaceTransform` 不会返回类型 5，系统把第 2 版矩阵用 `ConvertToMatrix_3x4` 转成 3×4 再交给驱动 [推断]，依据是 `ConvertToMatrix_3x4` 与 `ConvertToMatrix_V2` 的方向与 `_SetColorSpaceTransform` 的调用顺序。
- 类型 31（`QUERYTARGETGAMMACAPS`）：只被 `MonitorColorState::_QueryColorSpaceTransformCaps` 使用，调用方是 `MonitorGetColorPipelineState`、`MonitorGetColorPipelineState2` 与 `MonitorGammaState::OnIoctl`，即新的颜色管线状态查询；下发矩阵的链路不经过它，因此 ACM 不要求实现类型 31。
- 接口版本：ACM 要求 WDDM 3.0 及以上的驱动 [网页: https://devblogs.microsoft.com/directx/auto-color-management/]；本驱动按 3.0 生成驱动包（`tools\build.ps1` 的 `-DdiLevel` 缺省 30），这一条满足。

## 监视器组件的命名值

`MonitorColorState` 用一组字符串向监视器组件取值或写值，`SetWcgEnabled`、`SetWcgPolicySupported`、`OnFunctionDriverArrival` 与 `WcgDriverCapsSet` 都引用它们。反汇编里出现的名字：

| 名字 | 引用它的函数 | 用途 |
|---|---|---|
| `AutoColorManagementEnabled` | `SetWcgEnabled`、`OnInitialized`、`OnFunctionDriverArrival` | WCG 用户开关的值 |
| `AutoColorManagementSupported` | `SetWcgPolicySupported`、`OnInitialized` | ACM 支持策略的值 |
| `MicrosoftApprovedAcmSupport` | `OnFunctionDriverArrival` | ACM 认定字节的来源 |
| `OverrideWCGCapabilities` | `WcgDriverCapsSet` | 调试用的广色域能力覆盖 |
| `EnableIntegratedPanelAcmByDefault` | `OnFunctionDriverArrival` | 内置屏缺省值 |
| `AdvancedColorEnabled`、`SDRWhiteLevel`、`DefaultExternalSdrWhiteLevel`、`DefaultIntegratedSdrWhiteLevel`、`PreferHighBpcInSdr`、`ExternalBrightnessEnabled` | — | 同一组件的其它值 |

- `AcmSupport`、`AcmByDefault` 在二进制里只是上表两个名字的后缀（编译器合并同尾字符串），没有独立的引用点；`ACMCapable`、`ACMIncapableReason` 未查到。查过的词是 `ACMCapable`、`ACMIncapableReason`、`AcmSupport`、`AcmByDefault`、`AutoColorManagementSupported`，范围是 dxgkrnl.sys 的代码段与只读数据段。
- 这些值由谁落盘（PnP 注册表、监视器 INF 还是监视器驱动）未查到：dxgkrnl 只经组件接口按名字读写。查过的函数是 `MonitorColorState::OnInitialized`、`OnFunctionDriverArrival`、`SetWcgPolicySupported`，目录是 `docs/external/dxgkrnl/`。
- 开发预览期的全局开关：`HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` 下建 `REG_DWORD` 值 `EnableAcmSupportDeveloperPreview` = 1，可对全部 SDR 显示器打开 ACM，之后要断开再重连显示器 [网页: https://devblogs.microsoft.com/directx/auto-color-management/]。这是给应用开发者用的开关，不是消费级做法。

## 本驱动的现状对照

| 项 | 本驱动 | 对 ACM 的影响 |
|---|---|---|
| `MonitorLinkInfo.Capabilities` 位 1（`WideColorSpace`） | `HdrCaps` 为 1（缺省）且该目标有 EDID、EDID 的 CTA 色度块声明 BT.2020 或 xvYCC 时置位（`RkgDispCalcMonitorLinkCaps`，`driver/dispout_calc.c`；`RkgDispUpdateMonitorLinkInfo`，`driver/dispout_vidpn.c`） | 第 1 条成立 |
| `ColorTransformCaps` | 报 `Gamma_Rgb256x3x16` 与 `Gamma_Dxgi1`（`0x1`、`0x2`，`driver/qai.c`）；开关 `ColorTransform` 为 1（缺省）时另报 `Transform_3x4Matrix`（`0x4`），由 CTM 接入实现（见[色彩变换矩阵](../color-transform/README.md)） | 缺位 3（`0x8`），第 3 条不成立 |
| 监视器认定的 ACM 支持 | 驱动不能设置 | 第 2 条在 Pixio 上是否成立要上板读 |
| `DxgkDdiSetTargetAdjustedColorimetry` | 没有挂接（`driver/ddi.c` 的显示 DDI 表里只有 `DxgkDdiSetTargetGamma` 与 `DxgkDdiSetTargetContentType`） | 系统的调用落到缺省桩，返回不支持 |
| `HdrFP16ScanoutSupport` | 恒 0；VOP2 不能扫描 FP16 | 广色域色彩空间的主表面无法扫描 |
| 类型 31 | 返回 `STATUS_NOT_SUPPORTED` | 不影响矩阵下发，只影响颜色管线状态查询 |

- 由此解释开发板上的读数：`HdrCaps` 为 1 时 Pixio 的 `wideColorSupported` 报 0。三条门槛里第 1 条能成立，第 3 条缺 `ColorTransformCaps` 位 3，第 2 条在外部 HDMI 显示器上多半为 0，任一条不成立即为 0。
- 报 `Transform_3x4Matrix`（`0x4`）只影响 SDR 下的色彩变换矩阵与类型 4 的下发，不改变广色域与 ACM 的判定；两者不是同一位。

## 待核实

- `DISPLAYCONFIG_HDR_PIXEL_FORMAT` 的 3 是否就是 16 位（FP16）主表面：枚举不在公开头文件里，反汇编只给出取值与分支。
- `MonitorAndLinkWCGIncapableReason` 的完整成员名与位义，以及原因码 1 的实际含义。
- 监视器组件的命名值落在哪一处持久存储，外部 HDMI 显示器上 `MicrosoftApprovedAcmSupport` 的取值。
- 类型 4 与 `SetTargetAdjustedColorimetry` 的先后顺序：两处的触发点不同，没有共同的调用者。
