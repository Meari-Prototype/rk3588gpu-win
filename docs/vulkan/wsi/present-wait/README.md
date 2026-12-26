---
id: VK-WSI-PWAIT
title: 呈现标识与等待
paths:
  - mesa:src/vulkan/wsi/wsi_common_win32_pwait.h
  - mesa:include/vulkan/vulkan_core.h
  - mesa:src/vulkan/wsi/wsi_common_win32.cpp
  - mesa:src/vulkan/wsi/wsi_common.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/tests/wsi_win32_pwait_test.c
---
# 呈现标识与等待

本模块在 Win32 交换链上实现 `VK_KHR_present_id`、`VK_KHR_present_id2`、`VK_KHR_present_wait` 与 `VK_KHR_present_wait2`：应用给每一帧一个呈现标识，驱动在帧离开 DXGI 队列之后让 `vkWaitForPresentKHR` 与 `vkWaitForPresent2KHR` 返回。

一帧完成的依据有三种来源，建链时定下：启用呈现等待的合成链按帧延迟等待对象的置位计数，启用呈现等待的独占链按 DXGI 帧统计的 `PresentCount`，软件路线呈现返回即完成。限流与完成来源分开：硬件路线的合成链不论是否启用呈现等待都带帧延迟等待对象，由驱动在取即时上下文的锁之前限流，排队深度与不带标志时相同，`Present1` 在锁里不再阻塞；呈现等待只决定一帧完成的来源。

## 职责

- 负责：把呈现标识映射到链内的呈现计数，登记每一帧的入列与完成。
- 负责：硬件路线所有合成链的帧延迟等待对象：建链时带标志、设最大延迟、取句柄、销毁时关句柄；等待对象建不出时退回不带标志的链。
- 负责：带等待对象标志的链的限速（排队深度由驱动自己限住，与是否启用呈现等待无关），以及合成链的限流与来源两项取值（`wsi_win32_comp_pacing_for`）。
- 负责：`vkWaitForPresentKHR` 与 `vkWaitForPresent2KHR` 的等待、截止时刻、停滞放行与窗口状态处理。
- 负责：报告四个设备扩展与四个特性位、两个表面能力项。
- 不负责：`vkQueuePresentKHR` 的入口与 `VkPresentIdKHR`、`VkPresentId2KHR` 的解析，归 mesa 公共层；本模块从呈现入口取得 `present_id`。
- 不负责：公共层的时间线信号量，归 mesa 公共层（`wsi_swapchain_wait_for_present_semaphore` 等它）。
- 不负责：交换链的建立与呈现的其余部分，归[窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）与[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 呈现环与键 | `VK-WSI-PWAIT-RING` | 32 位键的回绕比较、容量 16 的呈现环、被挤掉的标识 | `wsi_common_win32_pwait.h` 的 `wsi_win32_pwait_key_reached`、`wsi_win32_pwait_ring_init`、`wsi_win32_pwait_ring_push`、`wsi_win32_pwait_ring_retire` |
| 延迟记账与限速 | `VK-WSI-PWAIT-LAT` | 呈现与置位计数、最大延迟、停滞放行、单取者 | 同文件的 `wsi_win32_latency_*` 各函数、`wsi_win32_pwait_stalled`；`wsi_common_win32.cpp` 的 `wsi_win32_latency_pull`、`wsi_win32_latency_throttle` |
| 来源推进与等待判定 | `VK-WSI-PWAIT-WAIT` | 三种来源、一轮判定的八条次序、截止时刻、帧统计与 `DwmFlush` | 同文件的 `wsi_win32_pwait_judge`、`wsi_win32_pwait_deadline`、`wsi_win32_pwait_slice_ms`、`wsi_win32_pwait_stats_status`；`wsi_common_win32.cpp` 的 `wsi_win32_wait_for_present`、`wsi_win32_stats_read`、`wsi_win32_stats_advance`、`wsi_win32_stats_round`、`wsi_win32_dwm_flush` |
| 日志 | `VK-WSI-PWAIT-LOG` | 停滞、限速放行、多余置位、建链退回、取初始置位、等句柄失败、取统计失败 | `wsi_common_win32.cpp` 的 `wsi_win32_log_pwait` |

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 源码 `src/vulkan/wsi/wsi_common_win32_pwait.h` | 键比较、呈现环、延迟记账、停滞、来源枚举、一轮判定、截止时刻与一轮等待的毫秒数。纯函数，只依赖 `vulkan_core.h` 与 C 标准头 |
| mesa 源码 `src/vulkan/wsi/wsi_common_win32.cpp` | 链上的记账字段、建链带等待对象、限速、呈现入列、等待入口、日志 |
| mesa 源码 `src/vulkan/wsi/wsi_common.c` | 按 `present_wait_enabled` 建时间线信号量，在呈现前的提交里置位；`wsi_swapchain_wait_for_present_semaphore`。上游代码 |
| mesa 源码 `src/panfrost/vulkan/panvk_vX_physical_device.c` | 四个设备扩展与四个特性位 |
| mesa 源码 `src/panfrost/vulkan/tests/wsi_win32_pwait_test.c` | 主机单测 |

## 边界

- 本体只在 Win32 后端。一代的两个扩展只在 Windows 报告；二代的两个各平台都报，其它后端没有实现等待。
- `VK_KHR_swapchain_maintenance1` 与呈现模式的扩展不在本模块，归[窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）。硬件路线现在报告 `FIFO` 与 `FIFO_LATEST_READY` 两项，软件路线只报 `FIFO`；`FIFO_LATEST_READY` 的链用同步间隔 0，DXGI 丢弃的帧在其后的帧上屏时由本模块按已完成处理，见 [design.md](design.md) 的"被丢弃的帧"。
- 呈现标识只用于这一条链的等待，不影响调度的顺序；标识之间的先后由应用保证。
- 独占链不能用帧延迟等待对象，这是 DXGI 的限制：带那个标志的链在全屏下不受支持。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `wsi_win32_pwait`、`wsi_win32_route`、`wsi_win32_present`、`wsi_win32_copy_wait` | 呈现等待与选路的单测 | `meson test -C <构建目录> wsi_win32_pwait wsi_win32_route wsi_win32_present wsi_win32_copy_wait -v` |

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：三种来源、记账、限速、单取者、停滞判定与设计选择。
- [reference.md](reference.md)：接口、日志行与原因表、开发板读数。
- [testing.md](testing.md)：主机单测、可见画面、开发板判据与验证记录。
