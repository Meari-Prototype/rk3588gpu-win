---
id: D3D-PRES-DSWAP
title: 解码交换链
paths:
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyPresent_test.cpp
---
# 解码交换链

DXGI 解码交换链：视频解码输出直接呈现，经叠加平面缩放与转换颜色空间。

应用用 `IDXGIFactoryMedia::CreateDecodeSwapChainForCompositionSurfaceHandle` 在一份带 `D3D11_BIND_DECODER` 的视频格式纹理数组上建解码交换链，用 `IDXGIDecodeSwapChain::PresentBuffer(k, …)` 交数组的第 k 层。系统建解码交换链的条件见[外部组件：解码交换链](../../../external/d3d-runtime/decode-swapchain.md)。

## 职责

| 项 | 做什么 | 现状 |
|---|---|---|
| 让系统能建解码交换链 | 11.x 设备对 NV12、YUY2 的 `CheckFormatSupport` 报 `MULTIPLANE_OVERLAY` 位，运行时据此把解码纹理建成共享的；位的判定在[用户态叠加呈现](../mpo-present/README.md) | 已实现。开发板实测：NV12 回 `caps=0x80e0`，`CheckOverlaySupport(NV12)` 的 `flags=0x2`，交换链建成 |
| 合成路线交帧 | `PresentBuffer(k)` 到驱动的 `pfnPresent1` 时源是视频格式的纹理数组，`SrcSubResourceIndex` 为层号 k。驱动把整份分配交 `pfnPresentCb`，k 不为 0 时同样交 | 已实现，层号不为 0 的帧未在开发板上验证 |
| 叠加路线的数组层 | 合成进程把解码纹理的某一层作为叠加平面提交时，把层的偏移交给内核 | 未实现。叠加呈现对子资源号不为 0 的平面返回不支持，这一帧由合成进程改走合成 |

- 不负责：解码纹理的布局与分配（[资源与格式](../../resources/README.md)）；YUV 叠加平面的硬件扫描（[YUV 平面](../../../display/mpo/yuv-planes/README.md)）；探针 `d3d11probe -dswap`（[图形探针](../../../testing/board/graphics-probes/README.md)）。

## 合成路线交帧的层号

- `DXGIDDICB_PRESENT` 只有分配句柄，没有子资源字段 [SDK: um/dxgiddi.h 的 `DXGIDDICB_PRESENT`]。解码纹理的整个数组是一份分配，各层在分配里按层距排列。
- 驱动交整份分配，不传层号。依据：层号是运行时交给驱动的，运行时自己留有它；合成进程从运行时的呈现记录取层号 [推断]。开发板实测只覆盖第 0 层：合成进程打开 4 层的解码纹理，建的视频处理器输入视图从第 0 层起、共 1 层。
- 判定是 `UmdPolicy.h` 的纯函数 `PresentSubresourceOkFor`，次序：
  1. 源子资源号为 0，且没有目的或目的子资源号为 0：交。
  2. 有目的且目的子资源号不为 0：不交。
  3. 不是合成路线：不交。
  4. 源不是视频格式的纹理数组：不交，原因 `sub-resource index != 0 and the source is not a video texture array`。
  5. 源子资源号不小于层数 × mip 级数：不交，原因 `sub-resource index out of range`。
  6. 其余：交整份分配。
- 立体主表面的两个视图另有判定，不经这个函数。

## 日志

| 行 | 含义 |
|---|---|
| `PresentCb(comp): decode swap chain slice <k> of <n> presented as the whole allocation; the runtime carries the slice index (#… hSurface=… hAllocation=… slice-offset=… slice-size=… total=… fmt=…)` | 层号不为 0 的帧交出之前记一行，限频（前 3 次全记）。`slice-offset` 是这一层在分配里的字节偏移 |
| `PresentCb(comp) ok #…: … hSrcAllocation=… srcSub=<k> …` | 回调成功，`srcSub` 是层号 |
| `PresentCb(comp) skipped #…: <原因> (… srcSub=… dstSub=… MiscFlags=…)` | 没有交，原因见上一节 |

合成进程取到哪一层，看合成进程（dwm）日志里 `video: CreateVideoProcessorInputView format=103 … layers=<起始层>+<层数>` 的起始层是否随 `srcSub` 变化。

## 代码位置

mesa 树 `src/gallium/frontends/d3d10umd/`：

| 文件 | 内容 |
|---|---|
| `DxgiFns.cpp` | `PresentCbSubmit`：取源资源的层数，调判定，交 `pfnPresentCb`，记上表的日志 |
| `UmdPolicy.h` | `PresentSubresourceOkFor`：子资源判定的纯函数 |
| `UmdPolicyPresent_test.cpp` | 判定的单测，含开发板实测的输入（合成路线、4 层 NV12、子资源号 1） |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `d3d10umd_umd_policy_test` | 交帧路线与层号的取舍 | mesa 构建目录里的 `d3d10umd_umd_policy_test` |
| L3 | `D3D-PRES-DSWAP:slices` | 层号不为 0 的帧经合成路线交帧 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D3D-PRES-DSWAP:slices` |

- 单测：mesa 构建目标 `d3d10umd_umd_policy_test`，通过时末行 `UmdPolicy_test: all passed (<n> checks)`。
- 开发板：`d3d11probe -dswap -seconds 12 -display <序号>`。探针每 500 ms 交一层，持续 `-seconds` 给定的秒数；前 25 次交帧各打印一行，其后只打印失败的交帧，结束时打印一行 `dswap present total=<N> failed=<M>`。每行打印后即写出，输出重定向到文件时，`dswap present n=1` 一行出现即表示窗口已经显示。通过的读数：逐行打印的 `dswap present n=… slice=… hr=0x00000000`，`failed=0`，末行 `TEST dswap PASS`；探针进程日志没有 `PresentCb(comp) skipped`；合成进程日志的输入视图起始层随层号变化；屏上青绿方块的横坐标依次落在各层 `dswap slice k marker x=` 的位置。

- 开发板现状：交换链建成，第 0 层交帧成功、由合成进程合成；层号不为 0 的帧未在开发板上运行。开发板判据与切片见 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与格式](../../resources/README.md)（`D3D-RES`）、[内核侧呈现](../../../display/present/README.md)（`DSP-PRES`）
被依赖：[呈现与全屏](../../../d3d9/present/README.md)（`D9-PRES`）、[虚拟显示器驱动](../../../virtual-display/driver/README.md)（`VDP-DRV`）、[Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [testing.md](testing.md)：单测、开发板判据与判据汇总。
