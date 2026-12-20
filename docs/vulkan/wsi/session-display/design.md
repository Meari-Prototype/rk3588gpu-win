# 桌面会话中的显示的设计

本文件写软件路线的呈现流程、两条显示路径的区别与会话引起的限制。

## 概述

软件路线的每一步都在 CPU 上完成，GPU 只负责把交换链图像拷进主机可见的缓冲。选择哪条路线由设备级选路决定，见[硬件呈现](../hw-present/design.md)。

呈现的入口是 `wsi_win32_queue_present` 的软件分支。它读图像的 `base.cpu_map`（主机可见缓冲）与 `sw.ppvBits`（DIB 的位），逐行拷过去，再用 `StretchBlt` 画到窗口 DC。

依赖 [窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）：呈现的入口是这条链的呈现函数里的软件分支，图像来自该模块的取图像。依赖 [命令执行](../../commands/README.md)（`VK-CMD`）：呈现提交里的 blit 命令与栅栏由该模块的队列提交完成。原因是这两处不可用时，软件路线无法在开发板上验证。硬件路线不可用时本模块仍可用，因此不依赖 [硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）。

## 一帧从 vkQueuePresentKHR 到窗口

前提：应用已建 Win32 表面与交换链（见[窗口表面与交换链](../swapchain/README.md)），取到一张图像并渲染完成，调 `vkQueuePresentKHR`。

| 序 | 谁在执行 | 做什么 |
|---|---|---|
| 1 | GPU | 呈现提交里携带 blit 命令，用 `CmdCopyImageToBuffer` 把交换链图像拷进主机可见的缓冲 `[参考: src/vulkan/wsi/wsi_common.c:2168]` |
| 2 | CPU | 等这张图像的栅栏 |
| 3 | CPU | 逐行 `memcpy`，把缓冲拷进这张图像的 DIB |
| 4 | CPU | `StretchBlt` 把 DIB 画到窗口 DC；win32k 把它写进窗口的重定向表面 `[推断]` |
| 5 | dwm | 在 GPU 上合成桌面 `[推断]` |
| 6 | 显示输出 | dwm 合成后由 GPU 内核驱动翻页上屏 |

一帧有一次 GPU 拷贝、一次 CPU 等待和两次 CPU 拷贝（`memcpy` 与 `StretchBlt` 各一次）。

### 栅栏在 WSI 里等

公共层只在 `wsi->sw` 为真时替各条交换链等栅栏 `[参考: src/vulkan/wsi/wsi_common.c:1782]`。硬件路线的建立让 `wsi->sw` 为假，因此 `wsi_win32_queue_present` 在软件分支里补上同一个等待，参数与公共层那次相同。

- 强制软件路线时 `wsi->sw` 为真，公共层已经等过一次，WSI 在这里不再等第二次。
- 这个等待丢弃返回值，与公共层一样不把结果转成 `VK_ERROR_DEVICE_LOST`。
- 因此采用软件路线时的调用序列、参数与结果与强制软件路线时一致。

### 画到窗口与失败

`StretchBlt` 返回假时，`wsi_win32_queue_present` 先取 `GetLastError`，再用 `IsWindow` 查窗口是否还在，然后由纯函数 `wsi_win32_sw_present_result`（`wsi_common.h`）决定这一帧的返回值。

| `StretchBlt` | 窗口 | 会话 | 返回值 | 链的状态 |
|---|---|---|---|---|
| 成功 | 不看 | 不看 | `VK_SUCCESS` | 可用 |
| 失败 | 还在 | 不能呈现（会话 0，或会话号取不到） | `VK_SUCCESS`，这一帧丢弃 | 可用，下一帧仍然可以取图像与呈现 |
| 失败 | 已销毁 | 不看 | `VK_ERROR_SURFACE_LOST_KHR` | 记下这个值，此后取图像直接返回它 |
| 失败 | 还在 | 能呈现 | `VK_ERROR_SURFACE_LOST_KHR` | 同上 |

- 会话 0 里丢弃而不报错的原因：会话 0 没有交互桌面，GDI 拒绝向窗口 DC 画，这与窗口最小化或被遮挡相同，没有画面可上屏不是错误。硬件路线对 `DXGI_STATUS_OCCLUDED` 的处理与此一致。
- 不返回 `VK_ERROR_MEMORY_MAP_FAILED`：它不在 `vkQueuePresentKHR` 规定的返回值里，应用无法据此恢复。
- 每次失败写一行日志，丢帧与表面丢失分开计数，每类只写第 1 次、第 10 次与 100 的倍数次：

  ```
  wsi: present: StretchBlt to the window DC failed: hwnd <句柄> (exists <0|1>), window DC <句柄>, session <会话号>, GetLastError <错误码>, swapchain <宽>x<高>; <结果> (this reason <次数> times)
  ```

  `<结果>` 是 `this session cannot present, the frame is dropped and vkQueuePresentKHR returns VK_SUCCESS`，或 `vkQueuePresentKHR returns VK_ERROR_SURFACE_LOST_KHR and the swapchain stays in that state`。

`StretchBlt` 立即返回，不等垂直同步。向应用报告的呈现模式只有 FIFO，限速来自取图像：每张图像交回之前必须等它空闲，因此帧率由上一帧的 GPU 拷贝与 CPU 拷贝决定，不受垂直同步约束。板上 1080p 的软件路线帧率是 87.56 帧/秒，超过 60，说明呈现不等垂直同步 （开发板实测）。

## 格式的限制

软件路线只接受 8 位格式的交换链，也就是 8 位的 `B8G8R8A8_SRGB` 与 `B8G8R8A8_UNORM`。软件路线的拷贝是按行 `memcpy`，每行 `width * 4` 字节，DIB 也是 32 位；10 位与 FP16 的交换链画面拷进来之后颜色错误。因此：

- 建链时选路就是软件（会话 0、`MESA_VK_WSI_DEBUG=sw`）而格式不是两行 8 位格式之一时，`vkCreateSwapchainKHR` 返回 `VK_ERROR_INITIALIZATION_FAILED`，写一行格式、色彩空间、选路原因与会话号。
- 硬件路线建链失败时，8 位格式退回软件路线重建；非 8 位格式不回退，同样返回这个码，并写一行失败的那一步与返回码。

格式表与这两行的判定见 [HDR 与 10 位交换链](../hdr/design.md)。

## 两条显示路径

dwm 之后有两条路径：旧的路径由虚拟显示器驱动读回、转交 HDMI 显示驱动；现在的路径由 GPU 内核驱动翻页。旧路径已退役，只在回退驱动包里可用。

| 项 | 旧路径（已退役） | 现在的路径 |
|---|---|---|
| dwm 之后 | 虚拟显示器驱动读回，转交 HDMI 显示驱动 | GPU 内核驱动翻页 |
| 帧率上限 | 30 帧/秒 | 跟随刷新率 |

Vulkan 驱动这一段两条路径相同，因此软件路线的代码不受这个变化影响。

## 会话的限制

| 会话 | 结果 |
|---|---|
| 会话 0（ssh 或无交互桌面的服务会话） | `StretchBlt` 返回假、`GetLastError` 为 5 （开发板实测）。这一帧丢弃，`vkQueuePresentKHR` 返回 `VK_SUCCESS`，链继续可用；画面不到任何屏幕 |
| 会话 1（交互桌面） | 呈现可用。经 zink 的双缓冲窗口程序 `SwapBuffers` 返回真，一次 1.526 ms （开发板实测） |

要看到画面的呈现类测试在会话 1 里执行，做法见[testing.md](testing.md)。只核调用序列与返回值、不看画面的测试（例如 Vulkan 一致性测试的 `dEQP-VK.wsi.win32.swapchain.*`）可以在会话 0 里执行：建链、取图像、GPU 拷贝、栅栏等待与 `memcpy` 仍然进行，只有最后的 `StretchBlt` 被丢弃。会话号由 `wsi_win32_session_id` 用 `ProcessIdToSessionId` 取，取不到时记 -1；-1 与 0 都按不能呈现处理，选路因此退回软件路线。

## 并发与加锁

- 都在用户态，IRQL 是 `PASSIVE_LEVEL`。
- 软件分支不持 `acquire_mutex` 做拷贝：置图像空闲的 `wsi_win32_set_image_idle` 自己取锁并广播条件变量，拷贝在锁外完成。
- 同一个窗口 DC 由一条链独占，链在建立时调用一次 `GetDC`，销毁时调用 `ReleaseDC`。多条链同时画同一个窗口时不额外加锁 `[推断]`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 软件路线保留 GDI 的 `StretchBlt`，不做零拷贝 | 状态是合成交换链的后备缓冲取不到共享句柄，`GetSharedHandle` 与 `CreateSharedHandle` 都返回 `0x80070057`。因此在会话 1 也只有窗口 DC 能画 | 直接导入合成交换链的缓冲，或经 Presentation API 交帧；两条都要求缓冲可共享，条件不具备 | （开发板实测） |
| 需要软件路线时用环境变量 `MESA_VK_WSI_DEBUG=sw`，驱动侧的 `sw_device` 传假 | 状态是 `sw_device` 为真时公共层替每条链在 CPU 上等栅栏，会话 1 无法采用硬件路线；该状态下 1080p 每帧 CPU 9.2 ms，呈现平均 11.1 ms。因此驱动传假，WSI 按选路决定路线，并在软件分支补同一个栅栏等待；硬件路线每帧 CPU 1.25 ms | 保持 `sw_device` 为真、另在 WSI 里开一条硬件路线；那样公共层的等待会在硬件路线上重复一次 | （开发板实测）、（开发板实测） |

## 术语

术语见[术语表](../../../project/glossary.md)（`PRJ-GLO`）。
