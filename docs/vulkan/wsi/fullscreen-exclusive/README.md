---
id: VK-WSI-FSE
title: 全屏独占
paths:
  - mesa:src/vulkan/wsi/wsi_common_win32_fse.h
  - mesa:include/vulkan/vulkan_core.h
  - mesa:src/vulkan/wsi/wsi_common_win32.cpp
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/tests/wsi_win32_fse_test.c
---
# 全屏独占

本模块实现 `VK_EXT_full_screen_exclusive` 的应用控制独占全屏：`VK_FULL_SCREEN_EXCLUSIVE_APPLICATION_CONTROLLED_EXT` 的交换链是盖满显示器的窗口交换链，应用用 `vkAcquireFullScreenExclusiveModeEXT` 与 `vkReleaseFullScreenExclusiveModeEXT` 进出独占，丢失由 `vkQueuePresentKHR` 返回。

其余三个 `VkFullScreenExclusiveEXT` 取值仍建合成交换链：合成交换链不能进全屏，DXGI 拒绝 `SetFullscreenState`。窗口交换链由 DXGI 直接上屏，不进 dwm 合成；每帧的画面仍是共享纹理加 `CopyResource`。

## 职责

- 负责：报告这一次的独占能不能用（表面能力 `fullScreenExclusiveSupported`）。
- 负责：按 `fullScreenExclusive` 的取值与建链条件选链的种类：合成交换链、窗口交换链，或建链失败。
- 负责：建窗口交换链：私有的 D3D11 设备与即时上下文、`CreateSwapChainForHwnd`、色彩空间、窗口关联。
- 负责：取得与放掉独占、呈现前的独占判定、丢失的报告、旧链到新链的接管、销毁前退出全屏。
- 负责：`vkGetPhysicalDeviceSurfacePresentModes2EXT` 与 `vkGetDeviceGroupSurfacePresentModes2EXT` 两个第 2 版查询入口，以及设备扩展。
- 不负责：共享纹理与每帧的拷贝，归[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）。
- 不负责：换显示模式与显示器自身的状态，归[显示输出](../../../display/README.md)（`DSP`）。
- 不负责：`VkSurfaceFullScreenExclusiveInfoEXT` 与 `VkSurfaceFullScreenExclusiveWin32InfoEXT` 的结构校验，归 mesa 公共层。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 能力与建链种类 | `VK-WSI-FSE-CAPS` | 四个条件位、选链的次序、显示器与适配器的对应 | `wsi_common_win32_fse.h` 的 `wsi_win32_fse_supported`、`wsi_win32_fse_kind`；`wsi_common_win32.cpp` 的 `wsi_win32_fse_supported_for`、`wsi_win32_fse_output_find` |
| 窗口交换链与私有上下文 | `VK-WSI-FSE-CHAIN` | 私有 D3D11 设备与即时上下文、`CreateSwapChainForHwnd`、色彩空间、窗口关联、旧链交接 | `wsi_common_win32.cpp` 的 `wsi_win32_create_window_swapchain`、`wsi_win32_ctx_create` |
| 取得、放掉与丢失 | `VK-WSI-FSE-MODE` | 取得的两步与回滚、放掉、呈现前的判定、呈现后的复判 | 同文件的 `wsi_win32_fse_acquire_result`、`wsi_win32_fse_release_result`、`wsi_win32_fse_present_check`；`wsi_common_win32.cpp` 的 `wsi_AcquireFullScreenExclusiveModeEXT`、`wsi_ReleaseFullScreenExclusiveModeEXT` |
| 接管与销毁 | `VK-WSI-FSE-TAKE` | 旧链到新链的接管、旧链退休、销毁前退出全屏 | 同文件的 `wsi_win32_fse_takeover`；`wsi_common_win32.cpp` 的 `wsi_win32_create_window_swapchain`、`wsi_win32_fse_retire_window_chain`、`wsi_win32_swapchain_destroy` |
| 日志 | `VK-WSI-FSE-LOG` | 选链、取得、回滚、放掉、丢失、接管、销毁各一行 | `wsi_common_win32.cpp` 的 `wsi_win32_log_fse`、`wsi_win32_log_fse_steps` |

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 源码 `src/vulkan/wsi/wsi_common_win32_fse.h` | 能力、选链、取得与放掉的结果、呈现前判定、接管的纯函数。只依赖 `vulkan_core.h` |
| mesa 源码 `src/vulkan/wsi/wsi_common_win32.cpp` | 表面能力项、建窗口交换链、两个入口、呈现前的判定、接管与销毁、日志 |
| mesa 源码 `src/panfrost/vulkan/panvk_vX_physical_device.c` | 设备扩展 `.EXT_full_screen_exclusive` |
| mesa 源码 `src/panfrost/vulkan/tests/wsi_win32_fse_test.c` | 主机单测 |

## 边界

- 只有硬件呈现路线能用独占全屏。软件路线（会话 0、`MESA_VK_WSI_DEBUG=sw`）进不了独占，能力项为假。
- 只支持应用控制的一种：DXGI 自己响应 Alt+Enter 会让应用绕过 Vulkan 入口，因此建链之后关闭窗口关联的这一项。
- 换显示模式是应用的责任，本模块建链不带 `ALLOW_MODE_SWITCH`，也不改显示器的模式。
- 独占链的 DXGI 交换链与私有上下文归这条链；同一窗口同时只能有一条翻转模型交换链，第二条按 `VK_ERROR_NATIVE_WINDOW_IN_USE_KHR` 拒绝，或用 `oldSwapchain` 接管。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `wsi_win32_fse`、`wsi_win32_route`、`wsi_win32_present`、`wsi_win32_copy_wait` | 全屏独占选链与接管的单测 | `meson test -C <构建目录> wsi_win32_fse wsi_win32_route wsi_win32_present wsi_win32_copy_wait -v` |

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：能力、选链、私有上下文、取得与丢失、接管的原理与设计选择。
- [reference.md](reference.md)：接口、错误码、日志行与原因表、开发板事实。
- [testing.md](testing.md)：主机单测、可见画面、开发板判据与验证记录。
