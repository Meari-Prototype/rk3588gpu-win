---
id: VK-WSI-SESS
title: 桌面会话中的显示
paths:
  - mesa:src/vulkan/wsi/wsi_common_win32.cpp
  - mesa:src/vulkan/wsi/wsi_common.c
---
# 桌面会话中的显示

本模块把交换链的图像显示到窗口：用 GDI 的 `StretchBlt` 画到窗口 DC，再由 dwm 合成上屏。

## 职责

- 负责：软件路线的呈现，即从交换链图像拷到主机可见缓冲、再拷进 DIB、最后画到窗口 DC 的全过程。
- 负责：会话对呈现的限制，以及呈现类测试要在哪个会话里执行。
- 不负责：会话 1 的 D3D11 路线，归[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）；选路判成软件路线时才由本模块呈现。
- 不负责：交换链本身的建立与取图像，归[窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）。
- 不负责：dwm 之后的显示路径，归[显示输出](../../../display/README.md)（`DSP`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 源码 `src/vulkan/wsi/wsi_common_win32.cpp` | `wsi_win32_queue_present` 的软件路线分支、`wsi_win32_image_init` 里的兼容 DC 与 DIB |
| mesa 源码 `src/vulkan/wsi/wsi_common.c` | 呈现提交里的 blit 命令、公共层的栅栏等待。上游代码，本项目没有改 |

## 会话 0 下的行为

会话 0 是服务会话（经 ssh 或计划任务启动的进程），没有交互桌面。

- 选路：设备级选路判成软件路线，标准错误有一行 `wsi: device: present path software, reason: session 0 cannot present`。
- 建链与取图像：与会话 1 的软件路线相同，窗口 DC、兼容 DC 与 DIB 都能建成。
- 呈现：GPU 拷贝、栅栏等待与 `memcpy` 仍然进行；最后的 `StretchBlt` 返回假（开发板实测 `GetLastError` 为 5）。这一帧丢弃，`vkQueuePresentKHR` 返回 `VK_SUCCESS`，链继续可用。标准错误有一行 `wsi: present: StretchBlt to the window DC failed: … the frame is dropped and vkQueuePresentKHR returns VK_SUCCESS`，同一原因只写第 1 次、第 10 次与 100 的倍数次。
- 画面：不到任何屏幕。要看到画面的测试在会话 1 里执行。
- 私有数据：`VK_EXT_private_data` 对交换链句柄的读写与会话无关，见[窗口表面与交换链的设计](../swapchain/design.md)。

返回值的判定表见[design.md](design.md)。

## 与 Vulkan 驱动的关系

与 Vulkan 驱动的关系只有一处：`panvk_wsi_init` 向 `wsi_device_options` 传 `sw_device` 为假，因此公共层不再无条件等栅栏，等栅栏的位置见[design.md](design.md)。需要用软件路线复现时，设环境变量 `MESA_VK_WSI_DEBUG=sw`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）、[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）、[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）
被依赖：[OpenGL 转换与窗口](../../../opengl/zink/README.md)（`GL-ZINK`）
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `wsi_win32_present` | 会话 0 的软件呈现与丢帧判定的单测 | `meson test -C <构建目录> wsi_win32_present -v` |

## 本目录的文件

- [design.md](design.md)：一帧的软件呈现流程、两条显示路径的区别、会话的限制与设计选择。
- [testing.md](testing.md)：上板测试的做法与验证记录。
