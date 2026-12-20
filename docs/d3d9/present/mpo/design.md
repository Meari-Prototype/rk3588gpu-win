# 直接翻转、叠加与呈现时长的设计

本文件写四个入口与两类能力各判什么、按什么次序判、与 D3D11 一侧共用的部分在哪里，以及有关的设计选择。入口的行为与日志见 [reference.md](reference.md)。

## 概述

四个入口分三类：两个查询入口（`CheckDirectFlipSupport`、`CheckMultiPlaneOverlaySupport`）只回答"能不能"，一个呈现入口（`PresentMultiPlaneOverlay`）把这一帧的平面交给运行时，一个只写两个出参（`CheckPresentDurationSupport`）。两类能力（类型 47 每源叠加能力、类型 49 叠加能力组）由同一个 `pfnGetCaps` 回答。

D3D9 的入口只做两件事：把 `D3DDDI` 的结构换成两个前端共用的输入，把共用函数的答案换回出参。判定（次序、平面上限、格式白名单、能力折算、直接翻转的条件与原因串）只在 `D3D9Mpo.h`、`MpoPresent.h` 与 `pan_wddm_display.h` 三处；内核查询只在 `MpoKernel.cpp`。D3D11 一侧的叠加入口用同一份 `MpoPresent.h`、`pan_wddm_display.h` 与 `MpoKernel.cpp`，两个前端因此对同一个显示源给出同一组答案。

## 四个入口各做什么

| 入口 | 本模块的回答 |
|---|---|
| `CheckDirectFlipSupport` | 两份资源能不能不拷贝直接翻页，写进 `Supported` |
| `CheckMultiPlaneOverlaySupport` | 平面表能不能被内核放行，写进 `Supported` |
| `PresentMultiPlaneOverlay` | 把每个开着的平面的分配句柄与子资源号交给 `pfnPresentMultiPlaneOverlayCb` |
| `CheckPresentDurationSupport` | 经 Escape `0xC42` 取内核的回答，写两个最接近的可达时长 |

## 开关

开关是进程开关 `RK_UMD_MPO`，与 D3D11 一侧同一个：描述在 `MpoPresent.h` 的 `MPO_SWITCH`，读取在 `DxgiFns.cpp` 的 `d3d10umd_mpo_enabled`（经 `ReadProcessSwitch`）。来源依次是环境变量、固定路径 `C:\rock5t\rk_umd_mpo_off.txt`、DLL 同目录的 `rk_umd_mpo_off.txt`，任一处判关即关；每进程第一次需要时读一次，开与关都记一行。取值的写法见 [reference.md](reference.md)。

- 两个前端共用一个开关：同一个 GPU、同一个内核驱动、同一个合成器下，两边答案不同会让 dwm 与应用按两套能力走。
- 对开关的依赖分入口：类型 47 与 49 在开关关时返回 `E_NOTIMPL`；叠加核对在开关关时返回 `S_OK`、`Supported=FALSE`；叠加呈现返回 `E_NOTIMPL`。直接翻转询问与呈现时长不看这个开关：前者的资源条件由 `pan_wddm_dflip_check` 判，后者的答案由内核按本源的链路能力给。
- 开关开着不等于能用：内核的 `Mpo` 为 0 时内核报 1 个平面（只有桌面），能力与核对按内核的答案转。内核开关的档位见[多平面叠加](../../../display/mpo/README.md)。

## 能力类型 47、49、48

`pfnGetCaps` 是适配器入口，按 `D3DDDICAPS_TYPE` 路由（`D3D9Adapter.cpp` 的 `D3D9GetCaps`）。类型 47、48 是 WIN8 档起的枚举值，类型 49 是 WDDM1_3 档起的：

| 类型 | 入参 `pInfo` | 出参 `pData` | 大小 |
|---|---|---|---|
| 47 `D3DDDICAPS_GET_MULTIPLANE_OVERLAY_CAPS` | `D3DDDI_VIDEO_PRESENT_SOURCE_ID` | `D3DDDI_MULTIPLANE_OVERLAY_CAPS`（`MaxPlanes`、`NumCapabilityGroups`） | 8 字节 |
| 48 `D3DDDICAPS_GET_MULTIPLANE_OVERLAY_FILTER_RANGE` | 无 | 无 | — |
| 49 `D3DDDICAPS_GET_MULTIPLANE_OVERLAY_GROUP_CAPS` | `D3DDDI_MULTIPLANE_OVERLAY_GROUP_CAPS_INPUT`（`VidPnSourceId`、`GroupIndex`） | `D3DDDI_MULTIPLANE_OVERLAY_GROUP_CAPS`（`NumPlanes`、两个倍率、`OverlayCaps`） | 16 字节 |

[SDK: um/d3dumddi.h:2133-2143]，结构见 [SDK: um/d3dumddi.h:2652-2686]。

判定次序（`D3D9MpoCapsQuery`、`D3D9MpoGroupCapsQuery`，纯函数在 `D3D9Mpo.h` 的 `D3D9MpoCapsAnswer`、`D3D9MpoGroupCapsAnswer`）：

1. `pData` 为空：返回 `E_INVALIDARG`，写类型与 `DataSize`。
2. `DataSize` 不等于出参结构的大小：返回 `E_INVALIDARG`，写类型、`DataSize` 与期望值。
3. `pInfo` 为空：返回 `E_INVALIDARG`。
4. 开关关：返回 `E_NOTIMPL`，写原因、类型与显示源。
5. 查询内核能力（打开本驱动的显示源适配器，调 `D3DKMTGetMultiPlaneOverlayCaps`）。查询失败或内核报 0 个平面：返回 `E_NOTIMPL`，写原因、缺的 gdi32 导出名、`nt=` 与内核的平面数。
6. 类型 49 另判 `GroupIndex` 不小于能力组数：返回 `E_INVALIDARG`，写组号与组数。
7. 其余按 `MpoPresent.h` 的 `CapsFor`、`GroupCapsFor` 填出参，返回 `S_OK`。

- 不支持时返回 `E_NOTIMPL` 是 DDI 页的要求："If the PFND3DDDI_GETCAPS function is called with this value for Type and the driver does not support multiplane overlays, the driver should return an error code" [参考: ext-src\ms-ddi-d3d9-mpo-opt\ne-d3dumddi-_d3dddicaps_type.md]。`pfnGetCaps` 是适配器入口，不走设备错误那条路，返回错误码不会留到下一次 `Present`。
- 类型 48 在 DDI 页的说明是 "Reserved for system use"，驱动不应实现；写一行原因后返回 `E_NOTIMPL`，日志的记号位与未知类型共用。
- 组能力的三个数值与能力位：组 0 是 RGB 平面（`NumPlanes` 取 `min(MaxRGBPlanes, 8)`），组 1 是 YUV 平面（内核报告 `MaxYUVPlanes` 才有）；倍率取内核原值，内核没报 `StretchYUV` 时组 1 的放大倍率为 1.0。能力位从内核的 `D3DKMT_MULTIPLANE_OVERLAY_CAPS.OverlayCaps` 换成 D3DDDI 的位：`ROTATION` 0x1、`VERTICAL_FLIP` 0x2、`HORIZONTAL_FLIP` 0x4、`DEINTERLACE` 0x8、`RGB` 0x10、`YUV` 0x20、`BILINEAR_FILTER` 0x40、`HIGH_FILTER` 0x100。内核不报 `DEINTERLACE`，这一位恒不出现；D3DDDI 的枚举里没有 DXGI 的"旋转但不独立翻转""共享""立即""只在虚拟模式下用平面 0"四项，这四位丢掉。
- 8 个平面是 `D3DKMT_MAX_MULTIPLANE_OVERLAY_PLANES` 的上限，能力与核对用同一个上限。

## 核对怎么回答

`CheckMultiPlaneOverlaySupport` 的判定次序（`D3D9CheckMultiPlaneOverlaySupport`，逐平面检查在 `D3D9Mpo.h` 的 `D3D9MpoCheckPlanes`）：

1. `hDevice` 或 `data` 为空：返回 `E_INVALIDARG`。`Supported` 先写 `FALSE`。
2. 开关关：`Supported=FALSE`，返回 `S_OK`，写开关来源、显示源与平面数。
3. 设备已判丢失：返回 `D3DDDIERR_DEVICEREMOVED`、`Supported=FALSE`（设备状态门 `D3D9_STATE_GATE`）。
4. 平面数不在 1～8，或平面数为正而平面表为空：`Supported=FALSE`，`S_OK`，写原因与取值。
5. 逐平面取资源与该子资源的分配：资源不存在、`SubResourceIndex` 不小于该资源的子资源数、该子资源所在的资源没有 KMT 分配，任一不合就整次按 `Supported=FALSE` 回答，写平面号、资源句柄、子资源号、子资源数与分配句柄。`YCbCrFlags` 换不出颜色空间同样整次不支持，写平面号、标志与格式，不调内核。
6. 把平面表换成内核第 3 版属性（下表），平面号按数组次序填 `LayerIndex`；`hResource` 交该子资源的分配句柄 [推断]。
7. 调 `D3DKMTCheckMultiPlaneOverlaySupport3`。`Supported` = 开关开、内核调用成功（`nt == 0`）且内核返回真（`MpoPresent.h` 的 `CheckSupportedFor`）；日志写 `nt=`、内核的 `Supported`、`FailingPlane` 与 `TryAgain`。
8. 取不到内核回答时（缺 gdi32 导出、适配器或 KMT 设备打不开）：`Supported=FALSE`，`S_OK`，写原因与 `nt=`。

属性折算逐项（`D3D9Mpo.h` 的 `D3D9MpoAttrToShared`）：

| 字段 | 折法 |
|---|---|
| `Flags` | 只保留 `VERTICAL_FLIP`、`HORIZONTAL_FLIP` 两位（`CheckFlagsFor`）。内核另有 `STATIC_CHECK`，不带 |
| `Rotation` | 0（头里没有这个取值，"未定"）落成 `D3DDDI_ROTATION_IDENTITY`；1～4 原样；更大落成恒等并置越界标记（`KernelRotation`） |
| `Blend` | 0 不透明、1 预乘，原样；更大落成不透明并置越界标记（`KernelBlend`） |
| `StretchQuality` | 1（双线性）与 2（更高）原样；0（未定）与其余落成双线性并置越界标记（`KernelStretchQuality`） |
| `ColorSpace` | RGB 平面写 `RGB_FULL_G22_NONE_P709`（0）；NV12、YUY2 平面按 `YCbCrFlags` 换算（`ColorSpaceFromPlaneAttributes`），换不出来整次拒绝 |
| `SDRWhiteLevel` | 1000（80 尼特的缺省倍数） |
| 源、目的、裁剪矩形与脏矩形 | 原样抄进内核结构 |
| 视频帧格式 | 第 3 版属性没有这个字段，取值不影响换算 |

- 越界取值的标记只进日志（调用点按采样写一行），不改变判定：这三项是运行时可能送来的"未定"，按缺省处理比拒绝更符合设备错误的规则。
- 不带 `STATIC_CHECK`（0x4）：这一位只在 WDDM 3.0 起定义，本驱动报的接口是 2.6，dxgkrnl 可能按非法位返回 `STATUS_INVALID_PARAMETER`。
- 平面数的上限、格式白名单与原因串都在共用函数里；D3D9 入口没有另写一份。

## 呈现怎么交

`PresentMultiPlaneOverlay` 的判定次序（`D3D9PresentMultiPlaneOverlay`，呈现清单在 `D3D9Mpo.h` 的 `D3D9MpoPresentList` 与 `MpoPresent.h` 的 `BuildPresentList`）：

1. `hDevice` 或 `data` 为空：返回 `E_INVALIDARG`。
2. 开关关：返回 `E_NOTIMPL`，写开关来源、显示源与平面数。D3D9 没有 `DXGI_DDI_ERR_UNSUPPORTED`，不支持的情形用 `E_NOTIMPL`。
3. 设备已判丢失：返回 `D3DDDIERR_DEVICEREMOVED`。
4. 进 `pipe_lock`，过设备状态门。
5. 按平面表逐平面取资源与该子资源的分配，交 `D3D9MpoCheckPlanes` 检查（次序同上一节）。检查只覆盖开着的平面：没开着的平面不必有资源，按一组通过检查的空项填。任一不合格就整次拒绝，返回 `E_INVALIDARG`，写原因、平面号、层号、资源句柄、子资源号与分配句柄。
6. 建呈现清单（`BuildPresentList`）：开着的平面必须有分配，子资源号必须是 0（D3D9 一侧的子资源号已由上一层的检查核过，清单恒按 0 交）。层号不判、也不按层号重排，分配按平面表次序排；没开着的平面分配写 0。
7. 运行时没给 `pfnPresentMultiPlaneOverlayCb`，或 pipe 的运行时上下文句柄取不到：返回 `E_NOTIMPL`，写原因。
8. 冲一次批（`D3D9MpoFlushLabeled`）：各平面的资源都在同一个 pipe 上，一次 `flush` 把这一帧的渲染一起交出去，与 `D3D9Present1` 交帧前的那次同一口径。
9. 填 `D3DDDICB_PRESENTMULTIPLANEOVERLAY`：`hContext` 是渲染用的运行时上下文，`BroadcastContextCount` 为 0，`AllocationInfoCount` = 平面数，每项一个分配句柄与该平面的 `SubResourceIndex` 原值。
10. 调回调，成功与失败各一条限频行；平面表里有开着的平面层号不等于下标时另写一行每个平面的层号与分配句柄。
11. 返回回调的 HRESULT；`D3D9DeviceFailureResult` 再查一次设备状态，整卡复位已记下时换成 `D3DDDIERR_DEVICEREMOVED`。

- `Flags`、`FlipInterval` 与 `Reserved` 只记日志：回调结构没有这三项，翻页间隔与立即翻页标志由运行时送进内核的呈现结构 [SDK: um/d3dumddi.h:3800-3813]。
- 层号（`LayerIndex`）不判、不重排：回调结构只有分配数组、没有层号，运行时按数组下标把分配配回平面表，层号由内核的多平面翻页判。dwm 只换叠加层时平面表只有一项、层号 1。D3D11 一侧的同一处口径与开发板证据见[用户态叠加呈现的设计](../../../d3d-umd/present/mpo-present/design.md)。
- 一次不合格的呈现整笔不交，与内核多平面翻页"任一平面不合整次拒绝、一笔不写"同一口径。

## 直接翻转怎么判

`CheckDirectFlipSupport` 取两份资源的快照（`D3D9Mpo.cpp` 的 `D3D9DirectFlipSnapshot`），按 `pan_wddm_dflip_check` 判，入口把结论写进 `Supported` 并返回 `S_OK`（设备丢失除外）。

| 快照字段 | 取法 |
|---|---|
| `present` | 资源句柄非空 |
| `has_allocation` | 第 0 个子资源的分配句柄非 0 |
| `format` | `D3D9Alloc.h` 的 `format_to_dxgi` 把 `D3DDDIFORMAT` 换成的 DXGI 值；换不出时为 0 |
| `mip_levels` | D3D9 资源对象的 `mip_levels`（与 D3D11 一侧取 `MipLevels` 同一口径） |
| `width`、`height`、`array_size`、`samples`、`target` | 该资源的 pipe 资源 mip0：`width0`、`height0`、`array_size`、`nr_samples`、`target` |
| `modifier` | `ResourceModifierOf`，与 D3D11 一侧的 `DirectFlipSnapshot` 同一处 |
| `pitch` | `resource_get_param` 取 `PIPE_RESOURCE_PARAM_STRIDE`；取不到为 0 |

判定次序与原因串（`pan_wddm_display.h` 的 `pan_wddm_dflip_check`）：

| 次序 | 条件 | 日志里的 `reason` |
|---|---|---|
| 1 | 任一份资源的句柄为空 | `no resource handle` |
| 2 | 任一份资源没有 KMT 分配 | `resource carries no KMT allocation` |
| 3 | 任一份资源不是二维纹理 | `not a 2D texture` |
| 4 | 任一份资源的 mip 级数不是 1 | `mip levels != 1` |
| 5 | 任一份资源的层数不是 1 | `array size != 1` |
| 6 | 任一份资源是多采样 | `multisampled` |
| 7 | 两份资源的宽高不同 | `width/height differ` |
| 8 | 两份资源的格式不同 | `format differs` |
| 9 | 两份资源的修饰符不同（线性与 AFBC） | `modifier differs (linear vs AFBC)` |
| 10 | 行距为 0，或两份资源的行距不同 | `pitch differs or is unknown` |
| 11 | 格式在当前布局下不能扫描 | `format is not scannable with this layout (10-bit needs AFBC)` |
| 12 | `CheckDirectFlipFlags` 带 `D3DDDI_CHECKDIRECTFLIP_IMMEDIATE`（0x1） | `immediate flip requested (this driver has no immediate flip)` |
| 13 | 以上都不成立 | `compatible`（`Supported=TRUE`） |

- 能扫描的格式是六个 32 位 RGB 格式（线性与 AFBC 都行），`R10G10B10A2_UNORM` 只在 AFBC 时能扫描；其余格式一律不能，换不出 DXGI 值的格式因此按"不能扫描"拒绝。
- 不判资源是不是主表面：运行时只拿交换链缓冲来查询。
- 快照读 pipe 资源的行距，与绘制线程共用同一张屏，这一步进 `pipe_lock`。核对只读资源表里已有的字段与分配句柄，不调 pipe，只过设备状态门（只读一个复位标记）。

## 呈现时长

`CheckPresentDurationSupport` 把源号与请求的时长原样经 kmod 的渲染类 Escape `0xC42`（载荷 `RKG_PRESENT_DURATION_QUERY`）交给内核，内核按本源的链路能力与正在扫描的时序回两个最接近的可达时长与原因码，入口把它们原样写进 `ClosestSmallerDuration` 与 `ClosestLargerDuration`，返回 `S_OK`；`data` 为空时返回 `E_INVALIDARG`。DDI 页要求这个入口一律返回成功："The driver should always return a success code" [参考: ext-src\ms-ddi-d3d9-mpo-opt\nc-d3dumddi-pfnd3dddi_checkpresentdurationsupport.md]。取不到内核的回答时（屏上没有 kmod 设备、通道失败、信封被拒）两个值都写 0 并把原因写进日志行；两个值都为 0 时运行时按不支持处理、走常规呈现。判定与原因串在 `UmdPolicy.h` 的 `PresentDurationAnswerFor`，与 D3D11 一侧的 `_CheckPresentDurationSupport` 同一口径。窗口化与全屏的帧节奏由运行时的呈现间隔与内核的翻页决定，见[窗口呈现](../windowed/README.md)与[全屏独占与换模式](../fullscreen/README.md)。

## 与 D3D11 一侧共用的部分

| 共用项 | 位置 | D3D9 一侧怎么用 |
|---|---|---|
| 内核查询 | `MpoKernel.cpp`、`MpoKernel.h` 的 `MpoKmtFnsResolve`、`MpoKernelCaps`、`MpoKernelCheck3` | 能力类型 47、49 与核对直接调；适配器选择、缺导出处理与采样日志因此两个前端相同 |
| 能力折算 | `MpoPresent.h` 的 `CapsFor`、`GroupCapsFor` | 类型 47、49 只把 D3DDDI 的位换成 DXGI 的位（组能力），数值不另算 |
| 核对结果的合成 | `MpoPresent.h` 的 `CheckSupportedFor` | `Supported` = 开关开、内核调用成功且内核返回真 |
| 平面属性换算 | `MpoPresent.h` 的 `CheckFlagsFor`、`KernelRotation`、`KernelBlend`、`KernelStretchQuality`、`ColorSpaceFromPlaneAttributes`、`SdrWhiteLevelDefault` | 逐个枚举调同名函数，越界取值的落法与标记在 `D3D9Mpo.h` |
| 呈现清单 | `MpoPresent.h` 的 `BuildPresentList` | 换成共用输入后调它；D3D9 一侧另带每个平面的子资源号原值填回调 |
| 直接翻转规则 | `pan_wddm_display.h` 的 `pan_wddm_dflip_check`、`pan_wddm_dflip_reason_name` | 快照换成 `pan_wddm_dflip_resource` 后调它，原因串直接用 |
| 组能力规则 | `pan_wddm_display.h` 的 `pan_wddm_mpo_group_caps_for_yuv` | 类型 49 的数值与能力位都从它来 |
| 叠加格式与颜色空间 | `pan_wddm_display.h` 的 `pan_wddm_mpo_overlay_format_yuv`、`pan_wddm_mpo_color_space_from_ycbcr_flags` | 颜色空间换算与格式判断同一份 |

## 子资源号为什么按 (hResource, SubResourceIndex) 取

D3D11 一侧的呈现清单只收 0 号子资源，因为 D3D11 的资源只有一个分配。D3D9 的资源不是这样：交换链缓冲可以是同一资源的多个子资源，D3D9 的资源表为每个子资源各记一项（`D3D9SubResource`），本驱动的创建路径给同一资源的全部子资源填同一个分配句柄（`D3D9CreateOwnAllocResource`）。

因此 D3D9 一侧按 `(hResource, SubResourceIndex)` 取"该子资源的分配"：

- 子资源号对照该资源的子资源数核范围（`D3D9MpoCheckPlanes`），越界整次拒绝。
- 呈现清单照平面原值把子资源号带进 `AllocationInfo`；D3D9 一侧交给 `BuildPresentList` 的子资源号恒为 0，共用函数的"子资源号必须是 0"那条在 D3D9 路径上因此不可达，范围检查由本模块自己做。
- 没开着的平面不交分配、子资源号写 0。

被否决的做法是照 D3D11 一侧只收 0：子资源号不是 0 的叠加核对一律返回不支持，与交帧路径对同一份资源的处理不一致。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 判定只有一份，D3D9 入口只做结构换算 | 两个前端在同一个 GPU、同一个内核驱动与同一个合成器下，答案不同会让 dwm 与应用按两套能力走 | D3D9 一侧另写平面数上限、格式白名单与原因串 | `D3D9Mpo.h` 文件头；`MpoPresent.h`；`pan_wddm_display.h` |
| 与 D3D11 一侧共用同一个进程开关 `RK_UMD_MPO` | 同一个进程里的两个前端对同一块 GPU 的能力应当同时开关，便于两侧对照 | D3D9 另设一个开关 | `DxgiFns.cpp` 的 `d3d10umd_mpo_enabled` |
| 能力类型 47、49 不支持时返回 `E_NOTIMPL` | DDI 页要求不支持叠加时返回错误码；`pfnGetCaps` 是适配器入口，不经过设备错误那条路 | 照 D3D11 一侧返回成功、平面数写 0 | [参考: ext-src\ms-ddi-d3d9-mpo-opt\ne-d3dumddi-_d3dddicaps_type.md] |
| 三个查询入口在正常输入上返回 `S_OK`，答案写进出参 | 设备入口的失败码会留成设备错误，下一次 `Present` 直接交给应用、不调驱动 | 不支持时返回 `E_NOTIMPL` 或 `E_INVALIDARG` | [窗口呈现](../windowed/README.md)；[设备与状态](../../device/README.md) |
| 平面按 `(hResource, SubResourceIndex)` 取分配 | D3D9 的交换链缓冲可以是同一资源的多个子资源，本驱动给每个子资源填同一个分配；只收 0 会把多子资源资源的叠加一律拒掉 | 照 D3D11 一侧只收 0 | `D3D9Private.h` 的 `D3D9SubResource::allocation`；`D3D9Mpo.h` 文件头 |
| 直接翻转按共用规则判、原因串直接用 | 与 D3D11 一侧同一张格式表与同一套条件，避免两个前端对同一对交换链给出不同结论 | 用户态另写一份条件 | `pan_wddm_display.h` 的 `pan_wddm_dflip_check` |
| 呈现时长的答案取自内核、入口一律返回成功 | 时序与链路能力只在 GPU 内核驱动里；DDI 页要求一律成功 | 用户态按显示器刷新率算一个档 | [参考: ext-src\ms-ddi-d3d9-mpo-opt\nc-d3dumddi-pfnd3dddi_checkpresentdurationsupport.md] |
| 层号不判、分配按平面表次序交 | 回调只收分配数组，层号由运行时与内核配对；dwm 只换叠加层时平面表一项、层号 1，拒绝它会让 dwm 拆设备重建 | 层号不等于下标就拒绝；按层号重排 | [SDK: um/d3dumddi.h:3800-3813]；[用户态叠加呈现](../../../d3d-umd/present/mpo-present/design.md) |
| 类型 48 写原因后返回 `E_NOTIMPL` | 这一类型在 DDI 页里是系统保留，驱动不应实现 | 按普通能力类型填一组值 | [参考: ext-src\ms-ddi-d3d9-mpo-opt\ne-d3dumddi-_d3dddicaps_type.md] |

## 没做与未验证

- 未验证：功能等级 9_3 的 D3D11 设备是否真的落到 D3D9 驱动接口。落不到时探针 `-mpo` 的前三项只作环境门，入口本身的行为不受影响。
- 未验证，两侧都缺句柄：核对时按分配句柄交 `hResource`。UMD 手里只有分配句柄，没有运行时的资源句柄——kmod 只在带 `CreateResource` 的建法（可共享分配）上收资源句柄（`pan_wddm_kmod.c` 的 `wbo->h_kmt_resource`），普通分配没有可交的资源句柄。核对用的 KMT 设备也是 `D3DKMTCreateDevice` 现建的，与平面交的分配不同源；运行时那个设备的 KMT 句柄在 UMD 内取不到（回调传输建的 kmod 设备把 `hAdapter`、`hDevice` 恒留 0，见 `pan_wddm_kmod.h` 的 `pan_wddm_kmod_dev_create_from_rt`），所以"改用运行时设备句柄核对"做不到。D3D9 一侧与 D3D11 一侧共用 `MpoKernel.cpp`，内核调用失败时写同一行 `mpo kernel: CheckMultiPlaneOverlaySupport3 nt=0x… <短名> … kmt_hDevice=0x… plane0_hResource=0x…`（短名与提示句在 `MpoPresent.h` 的 `CheckNtName`／`CheckNtHint`）；`0xC0000008`（`STATUS_INVALID_HANDLE`）是这条路唯一可能的结果，含义是"内核不认识这次调用里的某个句柄"，不是平面属性不合（属性不合是 `nt=0` 加内核 `Supported=FALSE`）。
- 未验证：D3D9 一侧的叠加呈现整条路。开发板上 dwm 走 D3D11 一侧，`PresentMultiPlaneOverlay` 由合成器调；探针 `-mpo` 不交帧，只能核对能力与呈现时长的答案。
- 没做：D3D9 一侧不实现叠加颜色空间核对（1.4 表的 `pfnCheckMultiplaneOverlayColorSpaceSupport`，D3D9 的 DDI 没有这个入口），YUV 平面的颜色空间只按平面属性的 `YCbCrFlags` 换算。
