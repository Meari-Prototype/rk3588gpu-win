---
id: VK-WSI-SWAP
title: 窗口表面与交换链
paths:
  - mesa:src/vulkan/wsi/wsi_common_win32.cpp
  - mesa:src/vulkan/wsi/wsi_common.c
  - mesa:src/vulkan/wsi/meson.build
  - mesa:src/vulkan/wsi/wsi_common_drm.c
  - mesa:src/panfrost/vulkan/panvk_wsi.c
---
# 窗口表面与交换链

本模块提供 `VK_KHR_win32_surface` 与 `VK_KHR_swapchain`：从窗口句柄建表面，向应用报告表面能力，建交换链，取图像与提交。

## 职责

- 负责：建 Win32 表面、报告表面能力与格式、建交换链、分配交换链图像的容器。
- 负责：取图像、把呈现请求转到路线各自的呈现函数。
- 不负责：画面怎样到窗口，归[桌面会话中的显示](../session-display/README.md)（`VK-WSI-SESS`）与[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）。
- 不负责：图像、缓冲与栅栏的分配，归[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）；拷贝命令的提交归[命令执行](../../commands/README.md)（`VK-CMD`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 源码 `src/vulkan/wsi/wsi_common_win32.cpp` | 表面、能力、格式、呈现模式、交换链建立与销毁、取图像、软件路线的呈现 |
| mesa 源码 `src/vulkan/wsi/wsi_common.c` | 图像配置、blit、队列提交与呈现的公共部分。上游代码，本项目没有改 |
| mesa 源码 `src/vulkan/wsi/meson.build` | Windows 上不编 `wsi_common_drm.c`，也不定义 `HAVE_LIBDRM`。本项目补丁 |
| mesa 源码 `src/panfrost/vulkan/panvk_wsi.c` | Vulkan 驱动的接线：`panvk_wsi_init` 传 `sw_device` 为假，`can_present_on_device` 在 Windows 上恒为真 |

## 向应用报告的表面能力

两条呈现路线报告的值相同，见 `wsi_win32_surface_get_capabilities`、`wsi_win32_surface_get_formats` 与 `wsi_win32_surface_get_present_modes`。

| 项 | 值 |
|---|---|
| 图像数 | 最少 1；没有 `get_d3d12_command_queue` 回调时（本项目的 Vulkan 驱动）不设上限，有该回调时（dozen）上下限都是 2 |
| 当前尺寸 | 窗口客户区的大小；取不到时返回 `VK_ERROR_SURFACE_LOST_KHR` |
| 格式与色彩空间 | 五行，次序固定：`B8G8R8A8_SRGB` 与 `SRGB_NONLINEAR_KHR`、`B8G8R8A8_UNORM` 与 `SRGB_NONLINEAR_KHR` 两行任何时候都报；`A2B10G10R10_UNORM_PACK32` 与 `SRGB_NONLINEAR_KHR` 要求硬件路线；同一 10 位格式配 `HDR10_ST2084_EXT`、`R16G16B16A16_SFLOAT` 配 `EXTENDED_SRGB_LINEAR_EXT` 两个还要实例启用 `VK_EXT_swapchain_colorspace` 且窗口所在的显示器打开 HDR |
| 呈现模式 | 硬件呈现路线可用时 `FIFO` 与 `FIFO_LATEST_READY` 两项；软件路线只有 `FIFO`。dozen 有 `IMMEDIATE`、`MAILBOX`、`FIFO` 三种 |
| 变换 | 只有 `VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR` |
| 合成 alpha | `OPAQUE`、`PRE_MULTIPLIED`、`POST_MULTIPLIED` 三种 |
| 数组层数 | 1 |
| 支持的用途 | `wsi_caps_get_image_usage` 的返回值；物理设备支持 `VK_EXT_attachment_feedback_loop_layout` 时再加该位 |

一帧完成的来源：窗口交换链（全屏独占）、退回不带等待对象的合成链与 dozen 的 DXGI 路线按 DXGI 帧统计；dozen 的路线只在启用呈现等待时取统计。

`vkGetPhysicalDeviceSurfaceCapabilities2KHR` 的 `pNext` 链上另有三个结构：

| 结构 | 项 | 取值 |
|---|---|---|
| `VkSurfaceCapabilitiesPresentId2KHR` | `presentId2Supported` | 与设备扩展 `VK_KHR_present_id2` 同一判定 |
| `VkSurfaceCapabilitiesPresentWait2KHR` | `presentWait2Supported` | 与设备扩展 `VK_KHR_present_wait2` 同一判定 |
| `VkSurfaceCapabilitiesFullScreenExclusiveEXT` | `fullScreenExclusiveSupported` | 硬件路线可用、在用户会话里、能找到应用给的显示器且它属于本适配器时为真 |

其余 `pNext` 结构：

- `VkSurfaceProtectedCapabilitiesKHR` 不支持保护内容。
- `VkSurfacePresentScalingCapabilitiesKHR` 不支持缩放（`wsi_win32_surface_get_capabilities2` 的 `VK_STRUCTURE_TYPE_SURFACE_PRESENT_SCALING_CAPABILITIES_KHR` 分支）：`supportedPresentScaling` 与两项 `presentGravity` 都是 0，`minScaledImageExtent` 与 `maxScaledImageExtent` 照表面能力的上下限报告。规范允许不支持缩放。
- `VkSurfacePresentModeCompatibilityKHR` 的兼容组由 `wsi_common.h` 的纯函数 `wsi_win32_present_mode_compat_for_mode` 算，输入是 `VkSurfacePresentModeKHR` 给的模式与"本表面走不走硬件呈现路线"两项。硬件路线上 `FIFO` 与 `FIFO_LATEST_READY` 互相兼容，其余模式只报自身；软件路线只有 `FIFO` 一项。

交换链维护扩展的行为：实例扩展 `VK_KHR_surface_maintenance1` 与 `VK_EXT_surface_maintenance1` 报告，设备扩展 `VK_KHR_swapchain_maintenance1` 与 `VK_EXT_swapchain_maintenance1` 报告，与上游 mesa 的 panvk 相同 [参考: ext-src\mesa-main\src\panfrost\vulkan\panvk_instance.c:106-107]。KHR 一代在 Vulkan 1.4.321 加入，由 1.3.237 加入的 EXT 一代提升而来，结构、枚举与入口一一对应、取值相同 [参考: ext-src\vulkan-docs\ChangeLog.adoc:2150-2175、:5749-5777]。应用经加载器看到哪一代，取决于加载器的版本。开发板实测：系统的加载器 `vulkan-1.dll` 1.3.300.0（实例版本 1.3.301）列给应用 14 个实例扩展，其中没有 `VK_KHR_surface_maintenance1`。驱动的实例扩展表（`panvk_instance.c` 的 `panvk_instance_extensions`）在 Windows 上有 13 项、两代都在。加载器自己实现 `VK_KHR_portability_enumeration` 与 `VK_LUNARG_direct_driver_loading` 两个实例扩展 [参考: ext-src\khr-vulkan-loader-win\docs\LoaderDriverInterface.md:553-570、:1496-1499]，13 项去掉 KHR 一代再加这两项正好是 14 个（该文档取自加载器主线，1.3.300 同样有这两项是按版本推断的）。加载器源码里去掉这一项的位置未查到（本地的加载器参考只有 `loader_windows.c`），按版本先后推断是加载器不认识 1.4.321 才有的名字 [推断]。驱动一侧不需要改：在这样的加载器上，应用用 EXT 一代的名字，行为与 KHR 一代相同。`vkswap -maint1` 按加载器列出的一代选名字，并写出加载器的实例版本与两代名字各列没列出（见 [testing.md](testing.md)）。`vkReleaseSwapchainImagesKHR` 把还回的图像置为空闲：公共层的 `wsi_ReleaseSwapchainImagesKHR` 调后端的 `wsi_win32_release_images`，两条路线都回到取图像用的空闲集合。`VkSwapchainPresentFenceInfoKHR` 的栅栏由公共层与每张图像自己的栅栏一起在提交末尾置位。`VkSwapchainPresentModeInfoKHR` 逐帧换模式时后端更新链上的模式与交帧节奏。`VK_SWAPCHAIN_CREATE_DEFERRED_MEMORY_ALLOCATION_BIT_KHR` 被公共层忽略，建链时就把图像内存分配好（规范写的是 may）。`VkSwapchainPresentScalingCreateInfoKHR` 不被解析：表面报告不支持缩放，按规范只能给全 0，非 0 是调用方的错误用法。细节见 [design.md](design.md)。

扩展：实例扩展 `VK_KHR_get_surface_capabilities2`、`VK_KHR_surface_maintenance1`、`VK_EXT_surface_maintenance1` 与 `VK_EXT_swapchain_colorspace` 都报告；设备扩展 `VK_KHR_present_id`、`VK_KHR_present_id2`、`VK_KHR_present_wait`、`VK_KHR_present_wait2`、`VK_EXT_full_screen_exclusive` 与 `VK_EXT_hdr_metadata` 都报告。呈现标识与等待见[呈现标识与等待](../present-wait/README.md)，色彩空间见 [HDR 与 10 位交换链](../hdr/README.md)，全屏独占见[全屏独占](../fullscreen-exclusive/README.md)。

板上核对的结果与上表一致：格式 50（`B8G8R8A8_SRGB`）与 44（`B8G8R8A8_UNORM`），呈现模式只有 FIFO，按 256×256 的窗口建的链取到 2 张图像 （开发板实测）。这两次运行的显示器没有打开 HDR，因此只有前两行。这次核对在报告 `FIFO_LATEST_READY` 之前，硬件路线现在报 FIFO 与 FIFO_LATEST_READY 两项、兼容组为这两项。

硬件路线建立失败、退回软件路线的链如果请求的是 `FIFO_LATEST_READY`，按 `FIFO` 呈现：进程第一次写一行英文日志（链地址、原因），此后只计数。

## 接口与开关

| 接口 | 参数与返回值 | 说明 |
|---|---|---|
| `vkCreateWin32SurfaceKHR` | `VkWin32SurfaceCreateInfoKHR` 的 `hinstance` 与 `hwnd` | 只记录这两个句柄，不查询窗口状态 |
| `vkGetPhysicalDeviceWin32PresentationSupportKHR` | 队列族序号；返回队列族是否支持 blit | 由 `queue_supports_blit` 决定 |
| `vkGetPhysicalDeviceSurfaceCapabilitiesKHR` | 见上一节 | — |
| `vkGetPhysicalDeviceSurfaceCapabilities2KHR` | 见上一节 | 另按 `pNext` 链报告呈现标识 2、呈现等待 2 与全屏独占三项 |
| `vkGetPhysicalDeviceSurfaceFormatsKHR` | 见上一节 | — |
| `vkGetPhysicalDeviceSurfacePresentModesKHR` | 见上一节 | — |
| `vkGetPhysicalDeviceSurfacePresentModes2EXT` | 与上面同一个入口 | 返回同一组呈现模式 |
| `vkGetDeviceGroupSurfacePresentModes2EXT` | 返回 `VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR` | 与 `vkGetDeviceGroupSurfacePresentModesKHR` 相同 |
| `vkGetPhysicalDeviceSurfacePresentRectsKHR` | 返回一个 `UINT32_MAX` 的矩形 | 表示不知道区域 |
| `vkCreateSwapchainKHR` | `VkSwapchainCreateInfoKHR` | 第一次调用时做设备级选路，见[硬件呈现](../hw-present/design.md)；格式与色彩空间要在这张表里，`fullScreenExclusive` 与 `hmonitor` 决定链的种类 |
| `vkAcquireNextImageKHR` | 超时值；返回下一个可用图像的序号或 `VK_TIMEOUT` | 软件路线在条件变量上等，D3D11 路线等图像的栅栏 |
| `vkQueuePresentKHR` | `VkPresentInfoKHR` | 转到路线各自的呈现函数；带全屏独占的链另有丢失的返回码 |

| 名称 | 取值 | 缺省 | 生效时机 | 说明 |
|---|---|---|---|---|
| `MESA_VK_WSI_DEBUG` | 逗号分隔的调试串，`sw` 是其中一个 | 不设 | 建 WSI 时读一次 | `sw` 强制软件路线；`buffer` 强制 buffer blit。取值的解析在 `wsi_common.c` |

## 测试

`mesa/tests/vkswap/vkswap.c` 是主机上执行的窗口测试程序：建隐藏窗口，查询表面支持、能力、格式与呈现模式，建一个 2 张图像的 FIFO 交换链，呈现 3 帧。

- 会话 0 里呈现会失败，这种环境下只判建链之前的各步。
- 板上运行时的完整步骤与结果见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）、[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）
被依赖：[OpenGL 转换与窗口](../../../opengl/zink/README.md)（`GL-ZINK`）、[桌面会话中的显示](../session-display/README.md)（`VK-WSI-SESS`）、[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `wsi_win32_present` | 呈现模式兼容组与逐帧换模式的单测 | `meson test -C <构建目录> wsi_win32_present -v` |
| L3 | `VK-WSI-SWAP:maint1` | 开发板切片（maintenance1） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-WSI-SWAP:maint1` |
| L3 | `VK-WSI-SWAP:latest-ready` | 开发板切片（FIFO_LATEST_READY） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-WSI-SWAP:latest-ready` |

## 本目录的文件

- [design.md](design.md)：表面、能力、交换链图像、取图像与提交的实现，以及并发规则。
