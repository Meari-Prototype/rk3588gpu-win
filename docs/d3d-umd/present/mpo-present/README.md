---
id: D3D-PRES-MPO
title: 用户态叠加呈现
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/MpoPresent.h
  - mesa:src/panfrost/win32_umd_common/pan_wddm_display.h
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/MpoKernel.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/MpoKernel.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/MpoPresent_test.cpp
---
# 用户态叠加呈现

本模块把 DXGI 1.2 表起的三个多平面叠加入口与 1.4 表起的 `pfnPresentMultiplaneOverlay1` 接到运行时与内核：回答每源的叠加能力、逐平面核对属性、把各平面的分配句柄交给 `pfnPresentMultiplaneOverlayCb`。叠加平面接受三种 RGB 格式族与两种视频格式（NV12、YUY2）。叠加窗口怎么排、翻页怎么写、完成怎么报都在内核一侧，见[多平面叠加](../../../display/mpo/README.md)。

1.4 表起的 `pfnPresentMultiplaneOverlay1` 转成 1.2 的结构后走同一入口，取舍见[WDDM 2.x 接口表的设计](../../../d3d11/optional/ddi-2-x/design.md#DXGI%20基础函数表)。

## 职责

| 项 | 做什么 |
|---|---|
| 回答叠加能力 | `pfnGetMultiplaneOverlayCaps` 查询内核 `D3DKMTGetMultiPlaneOverlayCaps`，报 `MaxPlanes`（上限 8）与能力组数（内核报告 YUV 平面时报 2 组） |
| 逐平面核对 | `pfnCheckMultiplaneOverlaySupport` 把 DXGI 的平面属性折成内核第 3 版属性，查询 `D3DKMTCheckMultiPlaneOverlaySupport3`，按它的 `Supported` 回答 |
| 呈现 | `pfnPresentMultiplaneOverlay` 先把这一帧的渲染冲出去，再按平面表填每平面一个分配句柄，调 `pfnPresentMultiplaneOverlayCb` |
| 报格式能力位 | 11.x 设备的 `CheckFormatSupport` 对 B8G8R8A8、B8G8R8X8、R8G8B8A8 三族与 NV12、YUY2 报 `MULTIPLANE_OVERLAY` 位 |
| 叠加颜色空间 | 1.4 表的 `pfnCheckMultiplaneOverlayColorSpaceSupport` 按格式与颜色空间的收下集合回答；核对与呈现按 1.2 平面属性的 `YCbCrFlags` 或 1.4 的 `ColorSpace` 定每平面的颜色空间 |
| 取不到内核回答 | 能力报 0 个平面、核对返回不支持，日志写原因、缺的导出名与 NTSTATUS |

- 能力与核对都按内核回答。本驱动自己的多平面开关是内核的 `Mpo`，缺省 1：内核按每口的层池报告平面数，核对按池放行，最多三个平面；`Mpo` = 0 时每源 1 个平面，仅放行单平面。档位表见[多平面叠加 › 开关与档位](../../../display/mpo/README.md#开关与档位)。本模块照内核的答案转。
- 两种平面：RGB 与视频格式 NV12、YUY2。能力照内核的 `MaxPlanes` 报（它含 YUV 平面），能力组按内核的 `MaxYUVPlanes` 分：组 0 是 RGB 平面，组 1 是 YUV 平面（平面数与能力位各按内核的 `MaxRGBPlanes`、`MaxYUVPlanes` 换算，内核没报 `StretchYUV` 时组 1 的放大倍率为 1.0）。1.2 的平面属性只带 `YCbCrFlags`，核对与呈现按同一处换算定 YUV 平面的颜色空间；核对与呈现都不带 `STATIC_CHECK`（这一位只在 WDDM 3.0 起定义，本驱动报 2.6）。
- DXGI 1.3 表起有 `pfnGetMultiplaneOverlayGroupCaps`：与能力查询同一次内核查询，组 0 与组 1 回平面数、两个倍率与按 SDK 头换算的能力位（规则与 D3D12 用户态驱动共用，mesa 的 `src/panfrost/win32_umd_common/pan_wddm_display.h`）。缺省 2.6 接口取得 1.6.1 表，运行时没有调用这一入口（开发板实测：日志里没有 `GetMultiplaneOverlayGroupCaps` 行）；接口档关闭时取得 1.2 表，没有这一槽。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 叠加窗口的布局、读通道号、混合器、翻页与完成上报 | [多平面叠加](../../../display/mpo/README.md) |
| 每源报几个平面、核对只放行几个平面（内核开关 `Mpo`） | [能力与核对](../../../display/mpo/caps-check/README.md) |
| 平面的 YUV 矩阵选择、扫描格式、色度地址（内核） | [多平面叠加](../../../display/mpo/README.md) |
| 平面属性的含义与谁送来（运行时的 DXGI 呈现链） | [呈现与 DXGI](../README.md) |
| 分配句柄怎么来、资源怎么建 | [资源与上传](../../resources/resources-upload/README.md) |

## 代码位置

| 内容 | 位置 |
|---|---|
| 纯逻辑：开关、能力折算、格式位、平面换算、叠加颜色空间、呈现清单 | `MpoPresent.h` |
| 能力的 YUV 折算、叠加格式表与颜色空间收下集合（与 D3D12 用户态驱动共用） | `src/panfrost/win32_umd_common/pan_wddm_display.h` |
| 开关读取 | `DxgiFns.cpp` 的 `d3d10umd_mpo_enabled`（经 `ReadProcessSwitch`） |
| 内核查询（与 D3D9 一侧共用） | `MpoKernel.cpp`、`MpoKernel.h` 的 `MpoKmtFnsResolve`、`MpoKernelCaps`、`MpoKernelCheck3` |
| 三个入口 | `DxgiFns.cpp` 的 `_GetMultiplaneOverlayCaps`、`_CheckMultiplaneOverlaySupport`、`_PresentMultiplaneOverlay` |
| 格式能力位 | `Device.cpp` 的 `CheckFormatSupport` |
| 1.2 / 1.3 表的叠加槽 | `Device.cpp` 的 `CreateDevice` |
| 1.4 表的叠加呈现入口：转成 1.2 的结构后走同一个呈现实现 | `DxgiFns.cpp` 的 `_PresentMultiplaneOverlay1` |
| 1.4 表的叠加槽 | `DxgiFns.cpp` 的 `FillDxgiBaseFunctions` |
| 单测 | `MpoPresent_test.cpp` |

代码在 mesa 源码树的 `src/gallium/frontends/d3d10umd/`。

## 依赖与被依赖

- 依赖：gdi32 的 `D3DKMTOpenAdapterFromLuid`、`D3DKMTCreateDevice`、`D3DKMTDestroyDevice`、`D3DKMTCloseAdapter`、`D3DKMTCheckMultiPlaneOverlaySupport3`、`D3DKMTGetMultiPlaneOverlayCaps`（按名字动态取）；运行时的 `pfnPresentMultiplaneOverlayCb`。
- 依赖：要查询的适配器由 kmod 的 `pan_wddm_kmod_find_display_adapter` 给出（本驱动的、带显示源的那一台，[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)）；本设备 LUID 在 UMD 内取不到（回调传输建的 kmod 设备 `hAdapter`、`hDevice` 恒 0）。
- 依赖：资源带着 KMT 分配句柄（`Resource` 的 `hAllocation`，共享与主表面那条路）。
- 被依赖：应用与 dwm 经 `IDXGIOutput3::CheckOverlaySupport` 查询叠加，经叠加呈现入口交帧。缺省 2.6 接口下，运行时调用 1.4 表的 `pfnPresentMultiplaneOverlay1`，转入同一入口。内核的多平面翻页收到的是本模块交出的分配（[推断]）。
- 被依赖：[直接翻转、叠加与呈现时长](../../../d3d9/present/mpo/README.md)（D3D9 一侧）调 `MpoPresent.h` 的能力折算、属性换算与呈现清单，调 `pan_wddm_display.h` 的直接翻转与组能力规则，内核查询走 `MpoKernel.cpp`。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 日志 `GetMultiplaneOverlayCaps #n: reporting 0 planes` | 开关关、内核开关 `Mpo` 为 0、缺 gdi32 导出、或调用失败 | 看同一行的 `switch`、`nt=`、原因里的导出名与 `mpo switch:` 首行 | 先开内核注册表 `Mpo`；导出名指向的那个入口在这台系统上没有，叠加这条路不可用 |
| 能力报 0 个平面，原因 `kmod found no display adapter of this driver` | kmod 没有识别出本驱动带显示源的适配器 | 看 kmod 的 `pan_wddm_kmod: no display adapter of this driver` 行：`seen:` 之后逐台写下标、LUID、类型值、识别结论（`ours`、`display-only`、`indirect`、`not ours`）与 `NumOfSources` | 识别结论不是本驱动时查适配器类型查询与私有应答；是本驱动而 `NumOfSources=0` 时查内核报的显示源 |
| 日志 `CheckMultiplaneOverlaySupport #n: Supported=FALSE` | 内核返回不支持或调用失败 | 看行里的 `kernel Supported`、`FailingPlane`、`nt=` | 按内核日志的拒绝原因查平面属性；`Mpo` = 0 且两个以上平面时这是正常结果 |
| 核对行 `Supported=FALSE, plane N … SubResourceIndex=M` | 平面属性给了非 0 的子资源号，呈现那边同样会拒 | 看行里的平面号与 `SubResourceIndex` | 应用每个平面用整个资源（子资源恒为 0） |
| 核对行 `Supported=FALSE, plane N … YCbCrFlags=0x…` | 平面属性把 `YCbCrFlags` 设成 xvYCC 或未定义的位，换不出颜色空间；呈现按同一口径拒绝 | 看行里的平面号、`YCbCrFlags` 与 `format` | 应用改用不带 xvYCC 的标志 |
| 呈现行 `PresentMultiplaneOverlay #n: plane order differs from layer order …` | 平面表里开着的平面层号与数组下标不同：只提叠加层（dwm 只换应用缓冲时平面表一项、层号 1），或不按层号排 | 看行尾每个平面的层号与 `hAllocation`、行里的 `hr`；对照内核同一时刻的第 3 版翻页行的层号与地址 | 不是故障，分配照平面表的次序交出；`hr` 非 0，或内核那一层的地址不是这个应用缓冲时，把两边原文一起报 |
| 日志 `PresentMultiplaneOverlay #n: DXGI_DDI_ERR_UNSUPPORTED, …plane N…` | 开着的平面没有分配句柄、子资源号不是 0、没有回调、或没有运行时上下文 | 看行里的 `plane`、`layer`、`hResource`、`hAllocation`、`SubResourceIndex` | 应用要用可显示资源（经共享路径建、带分配句柄）；子资源恒为 0 |
| 日志 `PresentMultiplaneOverlay #n: DXGI_DDI_ERR_UNSUPPORTED, the plane's ycbcr flags carry xvYCC or an undefined bit…` | 1.2 平面属性把 `YCbCrFlags` 设成 xvYCC 或未定义的位，换不出颜色空间 | 看行里的 `format` 与 `YCbCrFlags` | 应用改用不带 xvYCC 的标志；DWM 改由视频处理器合成这一帧 |
| 日志 `CheckMultiplaneOverlayColorSpaceSupport #n: Supported=FALSE` | 格式与颜色空间的组合不在收下集合里（RGB 三族收 0 与 12，NV12、YUY2 收 5、6、7、8、13、16），或格式不是叠加格式 | 看行里的 `Format` 与 `ColorSpace`，原因写在行尾 | 应用按收下集合改颜色空间；P010、AYUV 不能叠 |
| dwm 把全屏程序的缓冲放上叠加层后约 0.1～0.3 秒退出独立翻转，销毁并重建设备与主表面，屏上黑帧，约每 1.5 秒一轮 | 这一路的呈现返回了失败：dwm 把叠加呈现的失败记成 `MILERR_NO_HARDWARE_DEVICE`（`0x8898008D`），拆掉硬件设备重建（开发板实测） | dwm 的用户态日志：`PresentMultiplaneOverlay #n: DXGI_DDI_ERR_UNSUPPORTED …` 之后紧跟 `PresentGpu totals at DestroyDevice`；事件记录：`OVERLAY_PRESENT/Start` 与 `Present_OverlayPlane` 之后没有 `DxgkPresentMultiPlaneOverlay3`，`Present_MPO` 的第 6 个字段是 `0x8898008D`，随后 `IndependentFlipTransition Entering=false` 与 `HWDEVICE/Stop` | 按拒绝行的原因查；呈现回调本身失败时看 `PresentMultiplaneOverlayCb FAILED` 行的 `hr` |
| 核对行 `mpo kernel: CheckMultiPlaneOverlaySupport3 nt=0xc0000008 STATUS_INVALID_HANDLE …` | `STATUS_INVALID_HANDLE`：内核不认识这次调用里的某个句柄。两个句柄本驱动都没有正品：核对用的 KMT 设备是现建的（运行时那个的 KMT 句柄在 UMD 内取不到），`hResource` 位置交的是分配句柄 | 看行里的 `nt=`、`kmt_hDevice=`、`plane0_hResource=` | 不是平面属性不合（那是 `nt=0` 加 `kernel Supported=0`）；这一行就是判据，含义见 [design.md](design.md) 的"没做与未验证" |
| 从未出现 `PresentMultiplaneOverlayCb` 行，但核对回 TRUE | 运行时没走叠加呈现（dwm 的叠加策略看不到） | 看应用侧 `IDXGISwapChainMedia::GetFrameStatisticsMedia` 的模式 | 系统侧的行为，驱动侧无可改 |

## 本目录的文件

- [design.md](design.md)：开关、能力折算、核对与呈现的步骤、设计选择与没做的部分。
- [reference.md](reference.md)：开关、日志行与返回码。
- [testing.md](testing.md)：单元测试与开发板判据。
