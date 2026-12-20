# 主表面与切换显示模式的设计

本文件写可扫描主表面的判定、建分配时打的三个标记、切换显示模式的步骤，以及有关的设计选择。

## 概述

判定是一个纯函数，三个入参：建资源时有没有主表面描述、描述标志是多少、资源是不是共享资源。判定只在建分配时用一次，结果不存进资源；资源结构里只有分配句柄，没有记这个判定的字段。是主表面时给分配打三处标记，切换显示模式时把分配句柄交给运行时。

## 主表面的判定

| 条件 | 结果 |
|---|---|
| 没有主表面描述 | 不是可扫描主表面 |
| 有描述，标志不含 `0x8`（`DXGI_DDI_PRIMARY_INDIRECT`），资源不共享 | 是可扫描主表面 |
| 有描述，标志含 `0x8` | 不是，这份主表面由系统合成后经交帧呈现 |
| 有描述，不带间接，但资源是共享的 | 不按可扫描主表面建（私有标志不打 `F_SCANOUT`），格式能扫描时按共享可显示分配建（0x21）；`Flags.Primary` 照样置 |

- 标志里其它位不参与判定。`0x2`（`DXGI_DDI_PRIMARY_NONPREROTATED`）在单测里专门输入过，结果不变。
- 判定是 `UmdPolicy.h` 的 `SharedAllocPlanFor`：`Flags.Primary` 按 rosumd 的规则，带非间接主表面描述即置，与是否共享无关；共享与否只决定私有标志。共享分配在 dxgkrnl 里恒带 `Shareable` 内部位；`vop_mmu` 就绪后可上屏分配放光圈段 1、报 `CpuVisible = 1`，主表面与可扫描候选报 `AccessedPhysically`，共享可显示缓冲按 0x21 建。

## 建分配时打三个标记

主表面与共享资源共用同一条自建分配的路（`Resource.cpp` 的 `CreateSharedResource`）。是主表面时另加三处：

| 位置 | 内容 | 给谁看 |
|---|---|---|
| 分配私有数据 `RKG_ALLOC_PRIV2.Flags` | `RKG_ALLOC_PRIV_F_SCANOUT`（`0x8`）；不是主表面时为 0 | 内核驱动，据此选段，条件见 [platform.md](platform.md) |
| 分配信息 `Flags.Primary` | 置 1 | 运行时，据此认这份分配是主表面 |
| 分配信息 `VidPnSourceId` | 抄主表面描述里的源号 | 同上 |

- 间接主表面这三处都不设，走交帧那条路。
- 打标记之后记一行 `CreateSharedResource #n: scanout primary src N WxH hAllocation=0x…`，每个进程前 8 条全打。
- 这三位只在走分配路径的资源上出现。路径的前提：硬件档、两个分配回调齐全、2D 纹理、单 mip、单 array、采样数不大于 1。任一条不满足就退回设备分配，并记一行 `CreateResource #n: shared/primary falls back to device alloc: …`。

## 切换显示模式

运行时的 DXGI 函数表里这一项指向 `_SetDisplayMode`（`Device.cpp` 的 `CreateDevice`）。步骤：

1. 设备已判丢失就回 `D3DDDIERR_DEVICEREMOVED`，不调回调。
2. 资源句柄为空就回 `E_INVALIDARG`。
3. 子资源号不是 0，或资源没有分配句柄，就回 `DXGI_DDI_ERR_UNSUPPORTED`。
4. 运行时没给 `pfnSetDisplayModeCb` 也回 `DXGI_DDI_ERR_UNSUPPORTED`。
5. 把资源的分配句柄填进 `D3DDDICB_SETDISPLAYMODE.hPrimaryAllocation`，调回调，把它的返回值原样交回运行时。
6. 成功与失败各有一个限频计数器，各记一行。

- 交出去之前不 flush、不等 GPU。这一步只把分配句柄告诉运行时，画面内容由后续的呈现与翻页负责。
- 回调结构里没有源号。源号在建分配时随 `VidPnSourceId` 定下，切换时不能再选 [SDK: um/d3dumddi.h:3500-3504]。
- 本驱动一个资源只有一个分配，子资源 0 就是整个资源。
- 不核这份资源建的时候带没带主表面描述。任何有分配句柄的资源都会被交出去。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 可扫描主表面用私有标志 `F_SCANOUT` 让内核定段 | 内核只看分配私有数据；`Flags.Primary` 是驱动与运行时之间的字段，内核看不到 | 让内核读 `Flags.Primary` | `Resource.cpp`、`driver/alloc.c` |
| 判定写成纯函数 | 可以脱离设备与运行时在 PC 上测 | 写进建资源的流程里 | `UmdPolicy.h` 的 `SharedAllocPlanFor` |
| 共享资源不打 `F_SCANOUT` | dxgmms2 拒绝 `Shareable` + `CpuVisible` 且段集合含非光圈段的分配，按主表面建的共享分配正是这样 | 共享缓冲也打 `F_SCANOUT` | `UmdPolicy.h` 的 `SharedAllocPlanFor` |
| 子资源非 0 直接拒 | 没有每子资源的分配句柄，硬凑会交出错的分配 | 忽略子资源号照交 | `DxgiFns.cpp` 的 `_SetDisplayMode` |
| 失败回错、不假成功 | 假回 `S_OK` 时运行时不调回调，内核就没有地址可记 | 保持桩 | `DxgiFns.cpp` 的 `_SetDisplayMode` |
| 分配路径不满足就退回设备分配 | 资源本身可用，只是交不出分配句柄 | 拒绝建资源 | `Resource.cpp` 的 `CreateSharedResource` |

## 没实现

| 项 | 现状 |
|---|---|
| 切换显示模式本身 | 只把分配交给运行时，不改分辨率、刷新率与扫描线序。`ModeDesc` 只在详细日志里打出来，不参与任何判定 |
| 描述与资源是否一致 | 不核对主表面的尺寸、格式、刷新率、旋转与缩放是否等于 `ModeDesc` |
| 驱动标志 `DriverFlags` | 不写。上游写 `DXGI_DDI_PRIMARY_DRIVER_FLAG_NO_SCANOUT` 的那一段在 `#if 0` 里，从不执行。驱动因此从不排除这份资源作扫描主表面 |
| 私有格式属性 | 回调结构的 `PrivateDriverFormatAttribute` 是出参，驱动不回填，也不读回调失败时的值 [SDK: um/d3dumddi.h:3500-3504] |
| 立体主表面 | 描述里的 `DXGI_DDI_PRIMARY_STEREO` 不看，按普通主表面处理 [SDK: um/dxgiddi.h:208] |
| 旋转 | 描述里的 `DXGI_DDI_PRIMARY_NONPREROTATED` 不看，判定与不带这一位相同。屏幕方向的旋转归系统，见[flip 与合成交换链的外部规则](../flip-swapchain/platform.md) |
| 多重采样、多 mip、多 array 的主表面 | 退回设备分配，没有分配句柄，切换时回 `DXGI_DDI_ERR_UNSUPPORTED` |
