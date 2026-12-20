# 用户态叠加呈现的设计

本文件写三个叠加入口各查询什么、开关怎样判、能力怎么折、核对怎么回答、呈现怎么交，以及有关的设计选择。

## 概述

三个入口共用一套纯逻辑（`MpoPresent.h`）与一份开关。能力与核对的答案都来自内核：用户态只把 DXGI 的结构折算成内核的结构，再把内核的答案折回 DXGI。呈现把每平面的分配句柄装成数组交给运行时回调。

## 三个入口各查询什么

DXGI 1.2 表在 11.1 接口上就填了四个叠加槽（`Device.cpp` 的 `CreateDevice`）。本模块改其中三个，第四个（`pfnGetMultiplaneOverlayFilterRange`）仍是没有文档的占位槽，回 `E_NOTIMPL`。

| 入口 | 本模块的回答 |
|---|---|
| `pfnGetMultiplaneOverlayCaps` | 内核的每源能力折成 `MaxPlanes` 与能力组数（`CapsFor`） |
| `pfnCheckMultiplaneOverlaySupport` | 内核第 3 版核对的 `Supported`（`CheckSupportedFor`） |
| `pfnPresentMultiplaneOverlay` | 每平面一个分配句柄，交 `pfnPresentMultiplaneOverlayCb`（`BuildPresentList`） |

## 开关

开关的描述是 `MpoPresent.h` 的 `MPO_SWITCH`，判定在 `UmdPolicy.h` 的 `EvaluateProcessSwitch`，读取在 `DxgiFns.cpp` 的 `d3d10umd_mpo_enabled`（经 `ReadProcessSwitch`）。写法和 GPU 交帧的开关相同：环境变量 → 固定路径 → DLL 同目录，任一处关即关；每进程第一次需要时读一次，开与关都记一行。

| 来源 | 取值 | 结果 |
|---|---|---|
| 环境变量 `RK_UMD_MPO` | 恰好 `0` | 关；`1` 或别的值等同缺省 |
| `C:\rock5t\rk_umd_mpo_off.txt` | 存在且不是目录 | 关 |
| DLL 同目录的 `rk_umd_mpo_off.txt` | 存在且不是目录 | 关 |
| 三处都没有 | — | 开（缺省） |

- 开关关时三个入口的行为与回退档逐项相同：能力 0 个平面、核对 `Supported=FALSE`、呈现回 `DXGI_DDI_ERR_UNSUPPORTED`；格式能力位也不报。
- 开关开着不等于能用：内核的 `Mpo` 为 0 时，内核报 1 个平面（只有桌面），核对只放行单平面；两个以上平面由内核返回不支持。内核开关缺省 1，按每口的池回答。

## 能力怎么折

内核的 `D3DKMT_GET_MULTIPLANE_OVERLAY_CAPS` 有六个出参 [SDK: shared/d3dkmthk.h:1363-1374]。折算规则：

| 条件 | `MaxPlanes` | `NumCapabilityGroups` |
|---|---|---|
| 开关关 | 0 | 0 |
| 内核调用未成功（NTSTATUS 非 0） | 0 | 0 |
| 内核返回 `MaxPlanes` = 0 或 `MaxRGBPlanes` = 0 | 0 | 0 |
| 其余 | `MaxPlanes`，超过 8 截到 8 | `MaxYUVPlanes` 大于 0 时 2 组，否则 1 组 |

- 8 是 `D3DKMT_MAX_MULTIPLANE_OVERLAY_PLANES` [SDK: shared/d3dkmthk.h:976]。
- 内核的 `MaxPlanes` 含 YUV 平面。本模块的叠加平面有 RGB 与 NV12、YUY2 两种，都能做，能力照 `MaxPlanes` 报。
- 能力组是平面类型：组 0 是 RGB 平面，组 1 是 YUV 平面。内核报告了 YUV 平面（`MaxYUVPlanes` 大于 0）才有组 1。
- 组能力槽从 DXGI 1.3 表起才有 [SDK: um/dxgiddi.h:305-347]；`pfnGetMultiplaneOverlayGroupCaps` 与能力查询经 `MpoKernelCaps` 做同一次内核查询：
  - 组 0 的 `NumPlanes` 是 `min(MaxRGBPlanes, 8)`，`OverlayCaps` 由内核 `D3DKMT_MULTIPLANE_OVERLAY_CAPS` 按位换成 `DXGI_DDI_MULTIPLANE_OVERLAY_FEATURE_CAPS` 并加 `RGB`（内核报 0x54 时为 0xA2）。
  - 组 1 的 `NumPlanes` 是 `min(MaxYUVPlanes, 8)`，`OverlayCaps` 是同一份换算再加 `YUV`（内核报 0x54 时为 0xE2）。内核没有报 `StretchYUV` 时这个组的平面不能拉伸，`MaxStretchFactor` 写 1.0；`MaxShrinkFactor` 仍取内核原值。
  - 两个组的 `StereoCaps` 为 0；组号越界、开关关或没有能力组时五项为 0 并写原因。
  - 换算表见 [D3D12 的直接翻转与多平面能力](../../../d3d12/present/direct-flip/design.md)的"组能力"一节，两个驱动共用 `pan_wddm_display.h` 的 `pan_wddm_mpo_caps_for_yuv` 与 `pan_wddm_mpo_group_caps_for_yuv`。
- 内核开关 `Mpo` 为 1（缺省）时，内核按每口的层池报告平面数（含桌面），最多 3 个（`driver/dispout_mpo.h` 的 `RKG_DISP_MPO_MAX_PLANES`）。层池只有桌面可用时报 1，例如硬件光标占着本口的叠加窗口（`driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoPool`）。`Mpo` = 0 时每源报 1 个平面。档位表见[多平面叠加 › 开关与档位](../../../display/mpo/README.md#开关与档位)。
- 第一个口（桌面窗口 CLUSTER2，池里有一个 Esmart 叠加窗口）的取值分两个：内核改动后的期望值为 `MaxPlanes 3 MaxRGBPlanes 3 MaxYUVPlanes 1 OverlayCaps 0x74`，折成 3 个平面、2 个能力组，组 0 是 3 个 RGB 平面（能力位 0xA2）、组 1 是 1 个 YUV 平面（能力位 0xE2）；开发板实测现值为 `MaxPlanes 3 MaxRGBPlanes 3 MaxYUVPlanes 0 OverlayCaps 0x54`（第二个口与缺省布局为 `MaxYUVPlanes 0 OverlayCaps 0x54`，`mpo caps:` 行），没有 YUV 平面，折成 1 个能力组，与改动之前逐项相同。
- 缺省 2.6 接口取得 1.6.1 表，表里有这一槽，开发板上运行时没有调用这一入口（开发板实测：日志里没有 `GetMultiplaneOverlayGroupCaps` 行）。出现这一行时按它核对组 0 与组 1 的回答。

## 核对怎么回答

1. 开关关：回 `Supported=FALSE`，日志写开关来源。设备已判丢失：回 `D3DDDIERR_DEVICEREMOVED`。平面数不在 1～8、平面表为空：回 `Supported=FALSE`，日志写原因与取值。
2. 逐个平面取资源，要求有 KMT 分配句柄；缺一个就整次返回不支持，日志写平面号、层号与句柄。子资源号不是 0 也整次返回不支持：呈现那边按同一口径拒绝，核对放行了也会在呈现被打回。
3. 把 DXGI 的属性折成内核第 3 版的属性，平面号按数组次序填层号。平面的 `YCbCrFlags` 换不出颜色空间（xvYCC 或未定义的位）时整次返回不支持，不调内核，日志写平面号、层号、`YCbCrFlags` 的取值与格式。
4. 由 kmod 的 `pan_wddm_kmod_find_display_adapter` 取本驱动带显示源的适配器；打开适配器、建一个 KMT 设备，调 `D3DKMTCheckMultiPlaneOverlaySupport3`，拆设备、关适配器。
5. `Supported` = 内核调用成功且内核返回真；日志写 NTSTATUS、内核的 `Supported`、`FailingPlane` 与 `TryAgain`。

属性折算逐项：

| 字段 | 折法 |
|---|---|
| `Flags` | 只保留垂直、水平翻转两位（`CheckFlagsFor`） |
| `Rotation` | DXGI 的 0（未指定）落成内核的恒等，1～4 原样（`KernelRotation`） |
| `Blend` | 0 不透明、1 预乘，原样（`KernelBlend`） |
| `ColorSpace` | RGB 平面写 `RGB_FULL_G22_NONE_P709`（0）；NV12、YUY2 平面按平面属性的 `YCbCrFlags` 换算，与呈现同一处（`ColorSpaceFromPlaneAttributes`） |
| `SDRWhiteLevel` | 固定 1000（80 尼特的缺省倍数） |
| `StretchQuality` | 0～2 原样，更大按 0（`KernelStretchQuality`） |
| 脏矩形、帧格式、立体 | 第 3 版属性没有这三类，都不带 |

- 不带 `STATIC_CHECK`（`0x4`）。这一位是"只判这一次、别锁住资源"，只在 WDDM 3.0 起定义 [SDK: shared/d3dkmthk.h:983-985]；本驱动报的接口是 2.6，dxgkrnl 可能按非法位回 `STATUS_INVALID_PARAMETER`。不带这一位时按普通核对处理（[推断]），属性仍然逐字段判。
- 内核要 `hResource` 是资源句柄；UMD 手里只有分配句柄（`Resource` 的 `hAllocation`），按它交（[推断]）。内核不认时回 `STATUS_INVALID_HANDLE`，日志里有一行带原值与短名（见"没做与未验证"）；板上以日志为准。

## 呈现怎么交

1. 开关关：回 `DXGI_DDI_ERR_UNSUPPORTED`，日志写开关来源。
2. 设备已判丢失：回 `D3DDDIERR_DEVICEREMOVED`。
3. 按平面表建呈现清单（`BuildPresentList`）：开着的平面必须有分配句柄，子资源号必须是 0。不合就整次拒绝，一笔都不交。
   - 层号（`pPresentPlanes[i].LayerIndex`）不判，也不按层号重排：`AllocationInfo[i]` 是 `pPresentPlanes[i]` 的分配。回调结构只有分配数组、没有层号 [SDK: um/dxgiddi.h:863-879]，运行时按数组下标把分配配回平面表，层号由运行时取自平面表交给内核：`D3DKMT_MULTIPLANE_OVERLAY` 带 `LayerIndex` [SDK: shared/d3dkmthk.h:1391-1397]，内核多平面翻页收到的平面也带层号，可以只提要换的层、可以不按层号排（见[多平面翻页的设计](../../../display/mpo/plane-flip/design.md#DSP-MPO-FLIP-TABLE%20一次翻页提哪些平面)）。按下标配对这一条没有文档 `[推断]`，上板判据见 [testing.md](testing.md)。
   - dwm 只换叠加层时平面表只有一项、层号 1（开发板实测：`PresentPlaneCount=1`，`plane 0 (layer 1)`）。这种呈现返回失败时，dwm 记 `MILERR_NO_HARDWARE_DEVICE`（`0x8898008D`），退出独立翻转并拆掉硬件设备重建，重建期间屏上是清零的主表面，约每 1.5 秒一轮（开发板实测）。层号越界、两个平面同一层由内核的多平面翻页判，按内核那一侧的口径报完成，不返回失败。
   - 平面表里有开着的平面层号不等于下标时，清单的 `layer_order_differs` 为真，调用点另写一行每个平面的层号与分配句柄（见 [reference.md](reference.md)）。
   - 每平面的颜色空间一并计算，供日志记下（叠加颜色空间一节）。RGB 平面写 0（全范围 G22 P709）。NV12、YUY2 按 1.2 平面属性的 `YCbCrFlags` 换算：限幅加 BT.709 是 8、限幅是 6、BT.709 是 9、两位都不带是 7；带 `xvYCC` 或未定义的位时换不出颜色空间，整次拒绝，日志写平面、层号、格式与 `YCbCrFlags` 的取值。1.4 的 `pfnPresentMultiplaneOverlay1` 的平面属性带 `ColorSpace`，给了就原样用（`ColorSpaceFromYcbcrFlags` 只在没有给的时候用）。
   - 没开着的平面占一个位置、句柄给 0。
4. 没有 `pfnPresentMultiplaneOverlayCb` 或没有运行时上下文：回 `DXGI_DDI_ERR_UNSUPPORTED`，日志写原因。
5. 冲一次批。各平面的资源都在同一个 pipe 上，一次 `flush` 把这一帧的渲染一起交出去，与 `_Present` 交 `pfnPresentCb` 之前的那次同一口径。
6. 填 `DXGIDDICB_PRESENT_MULTIPLANE_OVERLAY`：`pDXGIContext` 原样，`hContext` 是渲染用的运行时上下文，广播数 0，`AllocationInfoCount` = 平面数，每项一个分配句柄与子资源号 [SDK: um/dxgiddi.h:869-879]。
7. 调回调，成功记一行、失败记一行；`layer_order_differs` 为真时另记一行每个平面的层号与分配句柄；表里有开着的 YUV 平面时，按采样另记一行每平面的格式、`YCbCrFlags` 与计算出的颜色空间（内核的翻页只收分配句柄、不带颜色空间，这一行用来与系统送来的标志对照）。回它的 HRESULT，再查一次设备丢失。

## 格式能力位

11.x 设备的 `CheckFormatSupport` 在 11.1 那一段加一位 `MULTIPLANE_OVERLAY`（`0x8000`），运行时折成 `D3D11_FORMAT_SUPPORT2_MULTIPLANE_OVERLAY`（`0x4000`）[SDK: um/d3d10umddi.h:441]。对 B8G8R8A8、B8G8R8X8、R8G8B8A8 三族的九个成员（`OverlayFormat`）与视频格式 NV12、YUY2 报；P010、AYUV 与其余格式不报。

- 这一位只说格式本身。能不能叠由能力与核对按内核回答。
- 视频格式的叠加格式位由共用头 `pan_wddm_display.h` 的 `pan_wddm_mpo_overlay_format_yuv` 判断：Esmart 叠加窗口能扫 NV12（4:2:0 半平面）与 YUY2（打包 4:2:2）两种线性布局；P010 的 16 位样本与 AYUV 的打包 4:4:4 这个窗口读不了，内核的核对也拒。
- 10.x 设备不报，开关关时不报；这两种情况下的应答与没有这一位时逐位相同。判定只有一处：`MpoPresent.h` 的 `OverlayFormatSupportBit`（11.x 设备、开关开、`OverlayFormat` 三条都成立）。
- 视频格式在 `CheckFormatSupportCaps` 的视频格式分支里按 `VideoFormat.h` 回答并提前返回，叠加位在这一分支返回前或上，不经 11.1 那一段。11.x 设备、开关开时 NV12 为 `0x80E0`；YUY2 为 `0x80E0`，没有收 YUY2 的解码 profile 时为 `0x80C0`；P010、AYUV 不变。
- 系统怎样用这一位：D3D11 运行时只在格式带这一位时，把 `BIND_DECODER` 纹理自动建成共享的；DXGI 的解码交换链（`IDXGIFactoryMedia::CreateDecodeSwapChainForCompositionSurfaceHandle`）要为解码纹理建 NT 共享句柄交给 dwm，纹理不共享时回 `E_INVALIDARG`。`IDXGIOutput3::CheckOverlaySupport` 也取这一位。规则与依据见 [解码交换链的系统条件](../../../external/d3d-runtime/decode-swapchain.md)。
- 影响面：所有进程里 NV12、YUY2 的格式能力都带这一位；运行时在所有进程里把满足条件的 `BIND_DECODER` 纹理建成共享的；按 `CheckOverlaySupport` 选叠加路线的程序（例如浏览器）会改走 NV12 叠加或解码交换链；dwm 可能把这些 NV12 表面交给 YUV 叠加平面。要退回旧的应答时关叠加开关。

## 叠加颜色空间

1.4 表的 `pfnCheckMultiplaneOverlayColorSpaceSupport` 按一张收下集合回答，与内核逐平面判据的收下集合相同：

| 格式 | 收下的颜色空间 |
|---|---|
| B8G8R8A8、B8G8R8X8、R8G8B8A8 三族 | 0（全范围 G22 P709）、12（全范围 G2084 P2020） |
| NV12、YUY2 | 5、6、7、8、13、16 |
| 其余（含 P010、AYUV） | 都不收 |

- 取值与含义 [SDK: shared/d3dukmdt.h:938-966]：5 是全幅 BT.601 矩阵（原色 BT.709）、6 与 7 是限幅与全幅 BT.601、8 是限幅 BT.709、13 与 16 是 ST 2084 的 BT.2020（色度位置 LEFT 与 TOPLEFT）。
- 这一入口只说平面能不能用这个颜色空间。本次输出是 SDR 还是 HDR 由内核按当前输出判：SDR 输出收 5～8，HDR10 输出收 13、16，其余颜色空间由内核拒并写原因。
- 不收时回 `Supported=FALSE`，日志写格式、颜色空间与两类的收下集合。
- 1.2 的平面属性只带 `YCbCrFlags`，没有颜色空间字段：核对与呈现把同一份平面属性交给同一处换算（`ColorSpaceFromPlaneAttributes`），RGB 平面写 0、NV12 与 YUY2 平面按 `YCbCrFlags` 换算，见"呈现怎么交"第 3 条。

## 内核入口的取法

- 用到的 D3DKMT 入口按名字从 gdi32 取，不静态链接：这个 DLL 一直带着 `D3DKMT.cpp` 的桩，静态引用会落到桩上；没有这些导出的系统也要能退回"不支持"。
- 缺导出时日志写缺的那个名字。缺的不一定是两个叠加入口，也可能是 `D3DKMTOpenAdapterFromLuid` 或 `D3DKMTCreateDevice`。
- 函数表每进程只取一次，用 `InitOnceExecuteOnce` 做一次性初始化。D3D11 与 D3D9 两个前端、同一进程的几个设备都会来取，各设备的锁互不相干，几个线程可能同时第一次进来；后到的线程等第一个取完再读函数表，不会读到空表或半张表。缺导出也算取完，之后每次都回同一个缺的名字。一次性初始化本身失败时按缺导出处理，名字写 `(InitOnceExecuteOnce failed)`。
- 适配器的取法：UMD 内取不到本设备 LUID（回调传输建的 kmod 设备把 `hAdapter`、`hDevice` 恒留 0）。要查询的适配器由 kmod 的 `pan_wddm_kmod_find_display_adapter` 给出：枚举适配器，逐台按类型查询与私有应答头 `'QKGR'` 识别，取第一台识别为本驱动且 `NumOfSources` 不为 0 的；虚拟显示器的宿主（间接显示设备）与基本显示适配器带显示源也不取。D3D12 用户态驱动用同一个入口。kmod 的 KMT 传输按名字从 gdi32 取 `D3DKMTQueryAdapterInfo` 与 `D3DKMTCloseAdapter`：`D3DKMT.cpp` 无条件编译、d3d10umd 目标 `link_whole`，它的同名桩在本 DLL 里顶掉 gdi32 的导出，静态引用会落到桩上。找到时日志按采样打一行 `mpo kernel: display adapter luid=… NumOfSources=…`；找不到时能力报 0 个平面、核对返回不支持并写原因。
- 每次调用各开一次适配器，核对另建一个 KMT 设备，用完就拆。适配器重启后旧句柄会失效，缓存反而要判失效。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力与核对按内核回答 | 叠加窗口的布局与开关在内核，用户态不能另有一套答案 | 用户态按硬件猜一个数 | `MpoPresent.h` 的 `CapsFor`、`CheckSupportedFor` |
| 取不到内核回答就报没有 | 拒绝要写原因；假报能力会让系统按不存在的平面翻页 | 退回"支持单平面" | `DxgiFns.cpp` 的 `_GetMultiplaneOverlayCaps` |
| 能力报 `MaxPlanes` | 本模块的叠加平面有 RGB 与 NV12、YUY2 两种，`MaxPlanes` 已含 YUV 平面，两种都支持 | 取 `min(MaxPlanes, MaxRGBPlanes)`：内核报告 YUV 平面时按做不了少报 | `MpoPresent.h` 的 `CapsFor` |
| 能力组按内核的 `MaxYUVPlanes` 报 2 组 | 平面类型不同，能力不同：YUV 组没有 `StretchYUV` 时报不出拉伸，报 1 组会让系统按 RGB 的倍率拉伸 YUV 平面 | 恒报 1 组 | `[SDK: um/dxgiddi.h]` 的 `NumCapabilityGroups` |
| 组 0 的平面数取 `min(MaxRGBPlanes, 8)` | 组 0 是 RGB 平面，`MaxPlanes` 里含 YUV 平面 | 组 0 也报 `MaxPlanes` | `pan_wddm_display.h` 的 `pan_wddm_mpo_group_caps_for_yuv` |
| 核对不带 `STATIC_CHECK` | 这一位只在 WDDM 3.0 起定义，本驱动报 2.6，按非法位被拒的风险大于收益 | 带上"只判这一次" | `[SDK: shared/d3dkmthk.h:983-985]` |
| 两种平面都报 | VOP2 的 Esmart 叠加窗口能扫 NV12 与 YUY2，内核的核对与翻页已按平面分派窗口 | 只报 RGB | `[参考: driver/dispout_mpo_calc.c]` 的 `RkgDispCalcMpoYuvFormat` |
| 叠加颜色空间按一张收下集合回答 | 这一入口只说平面能不能用这个颜色空间，收下集合与内核逐平面判据相同，两端用同一组取值 | 恒返回不支持；或按当前输出再判一次 | `[SDK: shared/d3dukmdt.h]` 的 `D3DDDI_COLOR_SPACE_TYPE` |
| 1.2 的平面属性按 `YCbCrFlags` 换算颜色空间 | 1.2 的平面属性没有颜色空间字段，`YCbCrFlags` 的四位组合正好对应四种 SDR YUV 颜色空间；核对与呈现用同一处换算，两处对同一份属性给出同一个结论；xvYCC 没有对应的空间，拒绝并写原因 | 忽略标志、恒写 0；或把 xvYCC 当普通 YCbCr 处理 | `[SDK: um/dxgiddi.h:371-376]` |
| 任一平面不合就整次拒绝 | 与内核多平面翻页"任一平面不合整次拒绝、一笔不写"同一口径 | 只交合格的平面 | `MpoPresent.h` 的 `BuildPresentList` |
| 层号不判，分配照平面表的次序交 | 回调只收分配数组，层号由运行时取自平面表；dwm 只换叠加层时平面表一项、层号 1，拒绝它 dwm 就拆设备重建 | 层号不等于下标就拒绝：dwm 每次把应用缓冲放上叠加层后约 0.1～0.3 秒退出独立翻转并重建，屏上黑帧（开发板实测）；按层号重排：分配与平面表的其余字段错位 | `[SDK: um/dxgiddi.h:863-879]`；`[SDK: shared/d3dkmthk.h:1391-1397]`；开发板实测 |
| 格式位只给三种 RGB 族与两种视频格式 | 报告了的位要真能用；桌面与交换链是这三个族，叠加窗口能扫的视频格式只有 NV12 与 YUY2 | 所有 RGB 与 YUV 格式都报 | `MpoPresent.h` 的 `OverlayFormat` |
| 1.3 组能力入口与能力共用一次内核查询、按 SDK 头换算填实 | 两处用同一份回答才不矛盾；规则与 D3D12 用户态驱动共用一份 | 组能力恒回 0 个平面（与能力组矛盾） | `[SDK: um/dxgiddi.h:305-347]`、`[SDK: shared/d3dkmthk.h:1339-1361]` |

## 没做与未验证

- 没做：1.4 表的叠加颜色空间核对只按格式与颜色空间的组合回答，不按当前输出再判一次 SDR 与 HDR；输出的一侧由内核判。
- 未验证：UMD 按分配句柄交 `hResource` 时内核收不收。板上看 `CheckMultiplaneOverlaySupport` 行的 `nt=` 与 `kernel Supported`。
- 未验证，两侧都缺句柄：核对交上去的两个句柄本驱动都拿不到"正品"。
  - 设备：核对用的 KMT 设备是 `D3DKMTCreateDevice` 现建的，运行时那个设备的 KMT 句柄在 UMD 内取不到——回调传输建的 kmod 设备把 `hAdapter`、`hDevice` 恒留 0（`mesa/src/panfrost/lib/kmod/pan_wddm_kmod.h` 的 `pan_wddm_kmod_dev_create_from_rt` 与 `pan_wddm_kmod_dev_get_hdevice`）。回调第一实参给的 `hRTDevice` 是运行时的 DDI 设备句柄，不是 KMT 句柄，内核不接受它，所以"改用运行时设备句柄核对"做不到，不是没做。
  - 资源：内核要的 `hResource` 是资源句柄，UMD 只有分配句柄（`Resource` 的 `hAllocation`）。kmod 也只有一个来源拿到资源句柄——带 `CreateResource` 的建法（可共享分配）才收 `ca.hResource`（`pan_wddm_kmod.c` 的 `wbo->h_kmt_resource`），普通分配的建法不置这一位，内核也就不回资源句柄。
  - 因此 `0xC0000008`（`STATUS_INVALID_HANDLE`）是这条路唯一可能的结果，它说明"内核不认识这次调用里的某个句柄"，不是平面属性不合（属性不合是 `nt=0` 加内核的 `Supported=FALSE` 与 `FailingPlane`）。上板只看一行：`mpo kernel: CheckMultiPlaneOverlaySupport3 nt=0x… <短名> source=… planes=… kmt_hDevice=0x… plane0_hResource=0x…: <该看什么>`（`MpoKernel.cpp` 的 `MpoKernelCheck3`，短名与提示句在 `MpoPresent.h` 的 `CheckNtName`／`CheckNtHint`）。要真修好这条核对，得先让 UMD 拿到资源句柄（kmod 侧把 `hResource` 留下来并带进资源结构），那是 kmod 与两个前端的改动，不在本模块。
- dwm 经叠加呈现入口交帧：内核报告了多平面叠加（日志 `(Mpo 1)`）时，dwm 的每一帧都经 `pfnPresentMultiplaneOverlay`，日志有 `PresentMultiplaneOverlayCb ok` 行（开发板实测）。缺省 2.6 接口下运行时调 1.4 表起的 `pfnPresentMultiplaneOverlay1`，转成 1.2 结构后走同一入口（开发板实测：`PresentMultiplaneOverlay1 #1: converted to the 1.2 entry`）。
- 开发板实测：运行时按数组下标把 `AllocationInfo` 配回平面表，叠加层上的画面正确上屏。`d3d9probe -fsblack` 运行时，dwm 的用户态日志有 `plane order differs from layer order … hr=0x00000000 PresentPlaneCount=1 VidPnSourceId=1: [0] layer 1 enabled 1`。内核的单平面翻页行 `plane 0: layer 1 enabled 1 … window CLUSTER3 … addr da196000` 与 `da97f000` 交替，二者是程序的两份共享主表面。叠加打开期间读显示状态，得 `overlay CLUSTER3 … win_en 1 … window pa 0xDF899000, scanned pa 0xDF899000`，同一时刻 Linkr 截图是探针画的深灰。
