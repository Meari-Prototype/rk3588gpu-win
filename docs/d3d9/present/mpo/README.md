---
id: D9-PRES-MPO
title: 直接翻转、叠加与呈现时长
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Mpo.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Mpo.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/MpoKernel.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/MpoKernel.h
  - mesa:src/gallium/frontends/d3d10umd/common/MpoPresent.h
  - mesa:src/panfrost/win32_umd_common/pan_wddm_display.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Alloc.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Mpo_test.cpp
  - mesa:src/panfrost/lib/kmod/meson.build
---
# 直接翻转、叠加与呈现时长

D3D9 的四个呈现入口与 `pfnGetCaps` 的两个叠加能力类型。四个入口是 `CheckDirectFlipSupport`（直接翻转询问）、`CheckMultiPlaneOverlaySupport`（逐平面叠加核对）、`PresentMultiPlaneOverlay`（叠加呈现）与 `CheckPresentDurationSupport`（呈现时长）；两个能力类型是 47（每源叠加能力）与 49（叠加能力组）。

本模块把 D3D9 的结构与两个前端共用的判定接起来：入口只把 `D3DDDI` 的结构换成共用函数的输入，再把答案换回出参；判定与原因串只有一份，在 `MpoPresent.h` 与 `pan_wddm_display.h`，内核查询在 `MpoKernel.cpp`，与 D3D11 一侧的叠加入口同一套。叠加窗口怎样排、翻页怎样写、完成怎样上报都在内核一侧，见[多平面叠加](../../../display/mpo/README.md)。

## 职责

| 项 | 做什么 |
|---|---|
| 能力类型 47 | `pfnGetCaps` 查询本驱动显示源的内核能力（`D3DKMTGetMultiPlaneOverlayCaps`），回答 `MaxPlanes` 与 `NumCapabilityGroups`（`D3D9MpoCapsQuery`，折算在 `MpoPresent.h` 的 `CapsFor`） |
| 能力类型 49 | 同一份内核能力按组号回答 `NumPlanes`、两个拉伸倍率与 `OverlayCaps`（`D3D9MpoGroupCapsQuery`，换算在 `pan_wddm_display.h` 的 `pan_wddm_mpo_group_caps_for_yuv`） |
| 能力类型 48 | 系统保留的类型，写一行原因后返回 `E_NOTIMPL` |
| 直接翻转询问 | `CheckDirectFlipSupport` 取两份资源的快照，按 `pan_wddm_dflip_check` 的回答写 `Supported` |
| 逐平面核对 | `CheckMultiPlaneOverlaySupport` 逐平面取资源与该子资源的分配，换成内核第 3 版属性后调 `D3DKMTCheckMultiPlaneOverlaySupport3`（`MpoKernelCheck3`） |
| 叠加呈现 | `PresentMultiPlaneOverlay` 先冲一次批，再按平面表把每个开着的平面的分配与子资源号交给 `pfnPresentMultiPlaneOverlayCb` |
| 呈现时长 | `CheckPresentDurationSupport` 把源号与请求的时长经 kmod 的 Escape `0xC42` 转给内核，两个最接近的可达时长原样写回并返回 `S_OK`；取不到时两个值写 0 |

- 能力类型 45、46、50、51（架构信息、着色器最小精度、简单实例化、标记能力）归[能力与格式表](../../loading/caps/README.md)。
- 四个可选资源入口（`Discard`、`UpdateSubresourceUP`、`SetConvolutionKernelMono`、`ComposeRects`）归[可选资源入口](../../resources/optional/README.md)。

## 谁会调这四个入口

- `CheckDirectFlipSupport` 由 dwm 调。DDI 页写明 "the DWM will not call this function if the hardware supports a Direct3D device driver interface (DDI) that is greater than version 9.3. However, any Microsoft Direct3D 9 driver should implement this function" [参考: ext-src\ms-ddi-d3d9-mpo-opt\nc-d3dumddi-pfnd3dddi_checkdirectflipsupport.md]。本 GPU 上 dwm 用 D3D11 设备，走 D3D11 一侧的同名入口（[用户态叠加呈现](../../../d3d-umd/present/mpo-present/README.md)）。
- 功能等级 9_x 的 D3D11 设备与 DXGI 对象经 10Level9 层落到 D3D9 驱动接口 [推断]：`IDXGIOutput2::SupportsOverlays` 落到能力类型 47，`IDXGIOutput3::CheckOverlaySupport` 落到 `CheckMultiPlaneOverlaySupport`，`IDXGISwapChainMedia::CheckPresentDurationSupport` 落到同名入口。功能等级 9_3 的设备是否真的落到 D3D9 接口尚未在开发板上核实；探针 `d3d9probe -mpo` 用 9_3 与 11_x 两个 D3D11 设备对照这三项的答案，见 [testing.md](testing.md)。
- `PresentMultiPlaneOverlay` 只由合成器调。D3D9Ex 的 `ComposeRects` 与 `SetConvolutionKernelMono` 是应用直接调的 API，不经过本模块。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 叠加窗口、读通道、混合器、多平面翻页与完成上报 | [多平面叠加](../../../display/mpo/README.md) |
| 每源几个平面、核对只放行几个平面（内核开关 `Mpo`） | [多平面能力与核对](../../../display/mpo/caps-check/README.md) |
| D3D11 一侧的同名入口与叠加颜色空间 | [用户态叠加呈现](../../../d3d-umd/present/mpo-present/README.md) |
| 资源的建毁与子资源的分配句柄 | [资源与分配](../../resources/alloc/README.md) |
| 函数表的填表与未实现桩 | [设备与状态](../../device/README.md) |
| 设备丢失与移除的状态机 | [设备丢失与移除](../device-lost/README.md) |
| 四个可选资源入口 | [可选资源入口](../../resources/optional/README.md) |

## 代码位置

| 内容 | 位置 |
|---|---|
| 纯逻辑：平面属性换算、核对前的资源检查、呈现清单、能力与组能力的答案、直接翻转快照 | `D3D9Mpo.h` |
| 四个入口、能力类型 47 与 49 的系统侧 | `D3D9Mpo.cpp` 的 `D3D9CheckDirectFlipSupport`、`D3D9CheckMultiPlaneOverlaySupport`、`D3D9PresentMultiPlaneOverlay`、`D3D9CheckPresentDurationSupport`、`D3D9MpoCapsQuery`、`D3D9MpoGroupCapsQuery` |
| 内核查询（与 D3D11 一侧共用） | `MpoKernel.cpp`、`MpoKernel.h` 的 `MpoKmtFnsResolve`、`MpoKernelCaps`、`MpoKernelCheck3` |
| 能力折算、属性换算与呈现清单（与 D3D11 一侧共用） | `MpoPresent.h` 的 `CapsFor`、`GroupCapsFor`、`CheckSupportedFor`、`BuildPresentList`、`ColorSpaceFromPlaneAttributes` |
| 直接翻转与组能力的规则（与 D3D11、D3D12 一侧共用） | `src/panfrost/win32_umd_common/pan_wddm_display.h` 的 `pan_wddm_dflip_check`、`pan_wddm_mpo_group_caps_for` |
| 能力类型的路由 | `D3D9Adapter.cpp` 的 `D3D9GetCaps` |
| `D3DDDIFORMAT` 到 DXGI 格式的换算 | `D3D9Alloc.h` 的 `format_to_dxgi` |
| 处置表 | `D3D9FuncTable.h` |
| 单测 | `D3D9Mpo_test.cpp`，注册在 `src/panfrost/lib/kmod/meson.build` |

代码在 mesa 源码树的 `src/gallium/frontends/d3d10umd/`。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 日志 `D3D9Mpo caps rejected owner=d3d9 reason=the overlay switch is off … -> E_NOTIMPL` | 进程开关 `RK_UMD_MPO` 关着，能力类型 47、49 都按不支持回答 | 看同一行的 `type=`、`source=` 与日志开头的开关行 | 开关关就是不要叠加；能力查询按不支持回答，叠加核对与呈现同样按不支持处理 |
| 同一原因的行被写成 `reason=the kernel overlay caps query failed` 或 `reason=the kernel reports no overlay plane` | 内核查询失败（缺 gdi32 导出、找不到本驱动的显示源、`D3DKMTGetMultiPlaneOverlayCaps` 返回错误）或内核报 0 个平面（内核开关 `Mpo` 为 0） | 看行里的 `detail=`、`nt=`、`kernel_call_ok=`、`max_planes=` | 按 `detail=` 指向的导出名或适配器查；`Mpo` 为 0 时叠加不可用，属内核配置 |
| 日志 `D3D9Mpo direct flip #n: Supported=FALSE reason=format differs` 或 `reason=format is not scannable with this layout (10-bit needs AFBC)` | 两份资源的格式不同，或格式在当前布局下不能扫描（能扫描的只有六个 32 位 RGB 格式，加 AFBC 布局的 `R10G10B10A2_UNORM`） | 看行里两份快照的 `fmt=`、`mod=`、`pitch=` | 应用与 dwm 用同一格式的交换链缓冲；不是故障时这一行说明走普通呈现 |
| 日志 `D3D9Mpo direct flip #n: Supported=FALSE reason=pitch differs or is unknown` | 行距取不到（0）或两份资源行距不同 | 看两份快照的 `pitch=` | 行距由分配布局决定，不能改；两份资源要用同一种布局 |
| 日志 `D3D9Mpo direct flip #n: Supported=FALSE reason=mip levels != 1` 或 `array size != 1` 或 `multisampled` | 资源有 mip 链、多个层或多重采样，不能直接翻页 | 看行里的 `mip=`、`array=`、`samples=` | 交换链缓冲按单级、单层、单采样建 |
| 日志 `D3D9Mpo check rejected … reason=subresource-out-of-range` | 平面的 `SubResourceIndex` 不小于该资源的子资源数 | 看行里的 `plane=`、`sub=`、`sub_count=`、`hResource=` | 平面用该资源里存在的子资源；子资源号为面号 × mip 级数 + mip，带 mip 的立方体贴图每面占 `mip_levels` 个子资源号 |
| 日志 `D3D9Mpo check rejected … reason=no-allocation` | 该子资源所在的资源没有 KMT 分配（资源不是可显示的，或分配已释放） | 看行里的 `allocation=0x0`、`hResource=` | 平面要用经共享路径建出的可显示资源；见[资源与分配](../../resources/alloc/README.md) |
| 日志 `D3D9Mpo check rejected … reason=ycbcr-flags` | YUV 平面的 `YCbCrFlags` 带 xvYCC 或未定义的位，换不出颜色空间 | 看行里的 `ycbcr=` 与平面格式 | 应用改用不带 xvYCC 的标志；DWM 改由视频处理器合成这一帧 |
| 日志 `D3D9Mpo check #n: … Supported=FALSE kernel_supported=1 nt=0xc0000008` | `STATUS_INVALID_HANDLE`：内核不认识这次调用里的某个句柄。核对用的 KMT 设备是现建的（不是运行时那个），`hResource` 位置交的是分配句柄 | 先看同一时刻的 `mpo kernel: CheckMultiPlaneOverlaySupport3 nt=0x… … kmt_hDevice=0x… plane0_hResource=0x…` 一行（与 D3D11 一侧共用 `MpoKernel.cpp`），再看本行的 `device=` | 不是平面属性不合；这一行就是判据，两个正品句柄在 UMD 内都取不到，见 [design.md](design.md) 的"没做与未验证" |
| 日志 `D3D9Mpo present rejected … -> E_INVALIDARG` | 平面表里有不合格的平面：子资源号越界、资源没有分配或 `YCbCrFlags` 换不出颜色空间 | 看行里的 `reason=`、`plane=`、`layer=`、`sub=`、`allocation=` | 按原因改平面表；一次不合格的呈现整笔不交 |
| 日志 `D3D9Mpo present rejected … reason=pfnPresentMultiPlaneOverlayCb is NULL` 或 `reason=no runtime hContext for the pipe context … -> E_NOTIMPL` | 运行时没给叠加呈现回调，或 pipe 的运行时上下文句柄取不到 | 看行里的 `rt_device=`、`pipe=` | 系统或上下文一侧的状态；驱动侧无可改 |
| 日志 `D3D9Mpo present cb FAILED #n: hr=0x…` | 回调拒绝了这一帧 | 看行里的 `hr=`、`AllocationInfoCount=`、`VidPnSourceId=` | 按 `hr` 查运行时与内核的拒绝；驱动把同一个码交回运行时 |
| 日志 `D3D9Mpo present #n: plane order differs from layer order …` | 平面表里开着的平面的层号与数组下标不同（dwm 只换叠加层时只有一项、层号 1） | 看行尾每个平面的 `layer`、`enabled`、`allocation`，并与内核同一时刻的翻页行对照 | 不是故障：层号不参与判定，分配按平面表次序交出 |
| 日志 `D3D9Mpo present duration #n: … -> smaller=… larger=… reason=…` | 入口把查询转给了内核，行里是内核的回答与原因 | 看 `reason=`：`ok` 是有可达时长；`target not capable` 一类是链路不支持可变刷新率；`no wddm kmod device`、`escape send failed`、`escape refused` 是取不到回答，此时两个值都写 0 | 两个值都为 0 时应用按 0 处理、运行时走常规呈现，不是故障；`escape` 失败时按行里的 `nt=`、`status=` 查运行时与内核的拒绝 |
| 日志 `GetCaps: type=48 (D3DDDICAPS_GET_MULTIPLANE_OVERLAY_FILTER_RANGE) is reserved for system use … -> E_NOTIMPL` | 运行时查询了系统保留的类型 | 看行里的 `size=`、`pData=` | 不是故障；这一类型按 DDI 页不实现 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与传输](../../resources/README.md)（`D9-RES`）、[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：四个入口与两类能力的判定次序、与 D3D11 一侧共用的部分、子资源号的取舍、设计选择。
- [reference.md](reference.md)：开关、日志行与返回码。
- [testing.md](testing.md)：单测、探针与开发板判据。

## 术语

| 术语 | 定义 |
|---|---|
| 每源叠加能力 | 一个显示源最多能叠几个平面、分几个能力组（`D3DDDI_MULTIPLANE_OVERLAY_CAPS`） |
| 能力组 | 按平面类型分的一组能力：组 0 是 RGB 平面，组 1 是 YUV 平面 |
| 直接翻转 | 应用与 dwm 的交换链缓冲不拷贝，由内核直接换扫描地址 |
| 平面属性 | 叠加平面的源、目的、裁剪、旋转、混合、拉伸质量与颜色空间 |
| 呈现时长 | 一帧希望保持多久；驱动回答最接近的可选档 |

其余术语见[上级文档](../README.md#术语)。
