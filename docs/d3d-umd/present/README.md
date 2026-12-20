---
id: D3D-PRES
title: 呈现与 DXGI
paths: []
---
# 呈现与 DXGI

本中模块管一帧从 `Present` 交出去：整帧的路线判定、三个交帧入口、窗口的 GPU 拷贝与 GDI 读回、交换链缓冲的身份轮换、可扫描主表面与叠加呈现。五个小模块按帧的来源与交换链类型分工：[flip 与合成交换链](flip-swapchain/README.md)管 Flip 帧与合成交换链，[blit 交换链](blt-swapchain/README.md)管窗口 BitBlt 交换链，[主表面与切换显示模式](primary-mode/README.md)管系统直接扫描的主表面，[AFBC 主表面](afbc-primary/README.md)管可显示资源的 AFBC 布局，[用户态叠加呈现](mpo-present/README.md)管多平面叠加入口。这里写一帧从 `Present` 到交给 dwm 的全过程与各小模块共用的规则。

## 一帧从 Present 到交给 dwm

1. 应用调 `Present`，运行时调驱动的 `_Present`（`DxgiFns.cpp`）。
2. 设备已丢失时直接回 `D3DDDIERR_DEVICEREMOVED`，不交帧。
3. 先冲一次批，把渲染提交。
4. 判路线。`UmdPolicy.h` 的纯函数 `DecidePresentRoute` 按硬件档、有无目的资源、`Flags.Flip`、源是不是 flip 模型缓冲、合成路线的回退开关、源是不是共享面、`pDXGIContext` 是否不透明、源是不是 BitBlt 模型缓冲，以及窗口、客户区尺寸、格式、关闭开关与拷贝程序状态给出路线；次序是软件档 → 有目的资源 → Flip → 合成交换链 → 不透明上下文的共享面 → 其余（Blt）。各条路线的条件见[flip 与合成交换链](flip-swapchain/design.md)与[blit 交换链](blt-swapchain/design.md)。
5. 交帧，按路线分六条：
   - 软件档：`flush_frontbuffer`，与上游相同。
   - 有目的资源的帧：GPU 拷到目的资源，不交帧。见[blit 交换链](blt-swapchain/README.md)。
   - Flip 帧：`PresentCbSubmit`（Flip 路）把源资源的 KMT 分配句柄与渲染上下文交给 `pfnPresentCb`。见[flip 与合成交换链](flip-swapchain/README.md)。
   - 源是 flip 模型或合成交换链缓冲：`PresentCbSubmit`（合成路），同样交 `pfnPresentCb`。
   - 源是共享面且 `pDXGIContext` 不透明（1.4 起的表，WDDM 2.0 起的接口）：同样经 `PresentCbSubmit` 交 `pfnPresentCb`，窗口与合成由运行时与 dwm 负责。见[flip 与合成交换链 › 共享面的帧交给运行时](flip-swapchain/design.md#共享面的帧交给运行时)。
   - BitBlt 模型后备缓冲且选路六项条件全满足：`PresentCbSubmit`（Blt 路）交 `pfnPresentCb`，内核按上下文里的登记在应用队列上执行拷贝流；条件不满足或已登记不上时 `PresentGdiBlt` 读回后备缓冲，用 GDI 画到窗口。见[blit 交换链](blt-swapchain/README.md)。
6. 交帧后做设备丢失检查点。见[设备丢失](../gallium/device-lost/README.md)。
7. flip 路线的帧由 dwm 从共享分配取走、合成上屏。dwm 与应用的行为见 [dwm 与应用](../../external/apps-dwm/README.md)，合成后上屏见 [flip 类 Present](../../display/present/flip-present/README.md)。
8. 交换链轮换。交帧后运行时另调 `RotateResourceIdentities`，驱动在槽之间交换缓冲身份（`DxgiFns.cpp` 的 `_RotateResourceIdentities`、`Rotate.cpp`）。见[flip 与合成交换链 › 职责](flip-swapchain/README.md#职责)。

主表面的帧不经这条交帧路：系统直接扫描主表面的分配。识别、标记与 `SetDisplayMode` 见[主表面与切换显示模式](primary-mode/README.md)。

## 入口的参数与设备句柄

运行时的 DXGI 基础函数表入口从参数结构里取 `hDevice`，空句柄或已拆掉的设备都会传下来。驱动在动任何设备成员之前先判：参数结构指针为空回 `E_INVALIDARG`；取不到设备也回 `E_INVALIDARG`，并写一行原因（入口名、字段 `hDevice` 与取值），每个入口一个计数器，同一原因只在第一次写全（`DxgiFns.cpp` 的 `RejectNullDevice`）。

- 这样判的入口：`PresentSurface`（`_Present` 与 `_Present1` 都经它）、`_SetDisplayMode`、`RotateByCopy` 与 `_RotateResourceIdentities`、`BltCommon`（`_Blt` 与 `_Blt1` 共用）、`_ResolveSharedResource`、`_OfferResources`、`_ReclaimResources`、`_ReclaimResources1`、`_CheckMultiplaneOverlaySupport`、`PresentMultiplaneOverlayCommon`（`_PresentMultiplaneOverlay`、`_PresentMultiplaneOverlay1` 与 1.6.1 的入口都经它）、`_TrimResidencySet`。
- `BltCommon` 的设备为空这一条并进 `_Blt` / `_Blt1` 的失败行：`Blt FAILED #<n>: hDevice=0x<句柄> has no device hr=0x80070057 …`。
- 由入口转交的包装入口（`_Present1_6_1`、`_PresentMultiplaneOverlay1_6_1`、`_OfferResources1`）自己不取设备：参数结构与设备都由它转交的那个入口判，不重复判。
- `_CheckPresentDurationSupport` 不解引用设备：设备为空时按"拿不到内核通道"回答 `S_OK`（`UmdPolicy.h` 的 `PresentDurationAnswerFor`）。

## 各小模块共用什么

| 共用 | 说明 | 写在哪 |
|---|---|---|
| 路线判定 | 一个纯函数判全部路线，PC 单测覆盖 | [flip 与合成交换链](flip-swapchain/design.md) |
| 交不出去时 | 交不出去时有窗口退 GDI 读回；共享面回 `S_OK`（不透明上下文下交帧回调回错时回那个错）；其余回 `DXGI_DDI_ERR_UNSUPPORTED` | [flip 与合成交换链](flip-swapchain/design.md) |
| 交帧前的同步 | 经共享资源的屏障等 GPU 画完 | [跨进程共享资源](../resources/shared-resources/README.md) |
| 设备丢失检查点 | 交帧后统一查一次 | [设备丢失](../gallium/device-lost/README.md) |
| 分配句柄 | 交帧与主表面切换都用资源的 KMT 分配句柄，由共享与主表面那条自建分配的路取得 | [资源与上传](../resources/resources-upload/README.md) |

排障入口：交帧与轮换见[flip 与合成交换链 › 排障](flip-swapchain/README.md#排障)与[blit 交换链 › 排障](blt-swapchain/README.md#排障)，主表面见[主表面与切换显示模式 › 排障](primary-mode/README.md#排障)。

## 下级模块

<!-- docs-tree:begin -->
- [flip 与合成交换链](flip-swapchain/README.md)（`D3D-PRES-FLIP`）：画面交给 dwm；交换链轮换时只交换缓冲身份。
- [blit 交换链](blt-swapchain/README.md)（`D3D-PRES-BLT`）：窗口程序 blit 交换链的显示。
- [主表面与切换显示模式](primary-mode/README.md)（`D3D-PRES-PRIM`）：创建可扫描的主表面，实现 SetDisplayMode。
- [AFBC 主表面](afbc-primary/README.md)（`D3D-PRES-AFBC`）：主表面与可显示资源显式建成 16×16、SPARSE、YTR 的 AFBC；panfrost 的 AFBC 渲染、采样与解压已有，改前端的选择、私有数据与拷贝路线。
- [用户态叠加呈现](mpo-present/README.md)（`D3D-PRES-MPO`）：多平面叠加呈现经 DXGI 1.2 的入口转到运行时回调，叠加能力与核对转内核（RGB）。
- [截屏与录屏](screen-capture/README.md)（`D3D-PRES-CAPT`）：桌面复制与 Windows.Graphics.Capture 在直接翻转、独立翻转与多平面叠加打开时截到完整画面；测试程序与开发板判据。
- [扫描变换与前缓冲渲染](scanout-transform/README.md)（`D3D-PRES-SCANX`）：WDDM 2.6 的 QueryScanoutCaps 与 PrepareScanoutTransformation 报出扫描时能做的变换，支持前缓冲渲染。
- [解码交换链](decode-swapchain/README.md)（`D3D-PRES-DSWAP`）：DXGI 解码交换链：视频解码输出直接呈现，经叠加平面缩放与转换颜色空间。
<!-- docs-tree:end -->

立体主表面：Flip 帧置 FlipStereo；PreferRight/TemporaryMono 只在 Flip 时转成 flip-only 位。立体分配到单目分配的 Blt 按 PreferRight 或源子资源 1 置 BltStereoUseRight。见[立体 3D](../../display/topology/stereo/design.md)。
