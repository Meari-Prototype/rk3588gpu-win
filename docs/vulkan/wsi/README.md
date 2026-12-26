---
id: VK-WSI
title: Vulkan 窗口显示与应用验证
paths: []
---
# Vulkan 窗口显示与应用验证

本模块管 Vulkan 的窗口呈现：Win32 表面与交换链、画面怎样到窗口、用实际的程序验收。

## 小模块之间的配合

七个小模块各管一段。[窗口表面与交换链](swapchain/README.md)（`VK-WSI-SWAP`）提供 `VK_KHR_win32_surface` 与 `VK_KHR_swapchain`。画面到窗口有两条路线：软件路线归[桌面会话中的显示](session-display/README.md)（`VK-WSI-SESS`），D3D11 路线归[硬件呈现](hw-present/README.md)（`VK-WSI-HWP`）。[HDR 与 10 位交换链](hdr/README.md)（`VK-WSI-HDR`）决定这一条链的格式与色彩空间。[呈现标识与等待](present-wait/README.md)（`VK-WSI-PWAIT`）决定一帧何时算完成。[全屏独占](fullscreen-exclusive/README.md)（`VK-WSI-FSE`）把应用控制的独占全屏接到窗口交换链上。[实际应用](apps/README.md)（`VK-WSI-APPS`）用真实的程序验收其余小模块。

下面只写跨小模块的配合与共用数据，各小模块自己的机制见各自的 `design.md`。

- 选路结果由几个小模块共用。选路在第一次建交换链时判定一次，结果存在 WSI 的对象里，后续建链直接使用；判定的一项输入是 Vulkan 驱动有没有挂接按 NT 句柄导入 D3D11 纹理的回调。格式查询也按它决定报告哪几行，查询早于第一次建链，那时按预判。
- 格式表的行号记在交换链上，建链、每帧呈现与元数据转交都按这一行取 DXGI 的格式与色彩空间。共享纹理的格式也取这一行：10 位的每像素字节数与 8 位相同，FP16 是它的两倍。
- 一帧完成的来源（帧延迟等待对象、DXGI 帧统计、呈现返回）建链时定下，记在交换链上；窗口交换链（全屏独占）、没开呈现等待的合成链、退回不带等待对象的合成链与 dozen 的 DXGI 路线用帧统计，dozen 的路线只在启用等待时取统计。硬件路线的合成链不论是否启用呈现等待都带帧延迟等待对象，由驱动在取即时上下文的锁之前限流，`Present1` 在锁里不再阻塞；呈现等待只决定完成来源。
- 交换链图像的类型随路线变化，但向应用报告的能力相同。因此应用不需要知道当前采用哪条路线。
- 退回软件路线时，硬件路线先解除窗口的 DirectComposition 绑定。视觉树的内容仍是这条交换链的画面时，软件路线用 `StretchBlt` 画出的画面不会出现在窗口上。
- 两条路线的呈现从同一处进入。交换链对象持有 `dxgi` 与 `dxgi11` 两个指针，呈现函数按非空的那个选择实现，两个都空时采用软件路线。
- 软件路线的呈现实现是 mesa 的公共 WSI 层，本项目的 Vulkan 驱动只提供接线（`sw_device` 为假）与导入回调。公共层的这一部分在本项目里没有改动。
- 软件路线只接受 8 位格式：10 位与 FP16 的交换链在软件路线上建链失败，不退回软件路线。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 显存、图像、栅栏 | [Vulkan 设备与内存](../device-memory/README.md)（`VK-DEV`） |
| 拷贝命令的提交 | [命令执行](../commands/README.md)（`VK-CMD`） |
| dwm 之后的显示路径 | [显示输出](../../display/README.md)（`DSP`） |
| OpenGL 窗口 | zink 的 kopper 复用本模块的交换链，见 [OpenGL 窗口显示](../../opengl/zink/window/README.md)（`GL-ZINK-WIN`） |

## 下级模块

<!-- docs-tree:begin -->
- [窗口表面与交换链](swapchain/README.md)（`VK-WSI-SWAP`）：Win32 窗口表面、交换链、获取图像和提交。
- [桌面会话中的显示](session-display/README.md)（`VK-WSI-SESS`）：在桌面会话中把交换链画面显示到窗口。
- [硬件呈现](hw-present/README.md)（`VK-WSI-HWP`）：Vulkan 交换链图像经 D3D11 共享纹理与合成交换链交给 dwm，画面不经 CPU 拷贝。
- [实际应用](apps/README.md)（`VK-WSI-APPS`）：用实际的 Vulkan 应用验证。
- [HDR 与 10 位交换链](hdr/README.md)（`VK-WSI-HDR`）：HDR10 ST2084、scRGB 色彩空间，A2B10G10R10 与 FP16 格式，HDR 元数据转交 DXGI。
- [呈现标识与等待](present-wait/README.md)（`VK-WSI-PWAIT`）：present_id、present_id2、present_wait、present_wait2 在 Win32 交换链上。
- [全屏独占](fullscreen-exclusive/README.md)（`VK-WSI-FSE`）：VK_EXT_full_screen_exclusive。
<!-- docs-tree:end -->
