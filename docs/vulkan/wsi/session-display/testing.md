# 桌面会话中的显示的测试

本文件写软件路线的上板做法与验证记录。

## 单元测试

两项都是电脑上运行的 x64 单测，由 mesa 的 `meson test` 运行，不需要开发板与窗口。

| 单测 | 源文件（mesa 源码） | 核对的内容 |
|---|---|---|
| `wsi_win32_present` | `src/panfrost/vulkan/tests/wsi_win32_present_test.c` | `wsi_win32_sw_present_result` 的判定表：`StretchBlt` 成功；会话 0 里失败而窗口还在（开发板实测的一组），返回 `VK_SUCCESS` 并标记丢帧；会话号取不到（-1）；窗口已销毁；会话 1 里失败。丢帧只与 `VK_SUCCESS` 一起出现。同一个可执行文件还核硬件路线的同步间隔、尺寸变化与 `Present1` 返回值三条判定 |
| `vk_swapchain_private_data` | `src/vulkan/runtime/tests/vk_swapchain_private_data_test.c` | 用 `vk_device_init` 建设备，照一致性测试 `dEQP-VK.wsi.win32.swapchain.private_data.*` 的调用序列，对交换链句柄与表面句柄各做 100 个槽、三轮的读、写、读回；交换链销毁后同一句柄地址读到 0；对表面设两次调试名。两把锁没有初始化时，这个进程在第一次读时以 `0xC0000005` 结束 |

## 开发板测试

1. 确认窗口在第一个口的桌面上，用显示拓扑脚本切到单屏或复制模式。

   结果：Linkr 截图里能看到窗口所在的桌面。

2. 在会话 1 里运行呈现测试程序。会话 1 用一次性计划任务进入，回归脚本的 `-Session1` 提供这个机制。

   ```
   vkswap -show -frames 300 -size 1920x1080
   ```

   结果：`RESULT pass exit=0`，`STATS` 行里 `mode=FIFO`、`d3d11=no dcomp=no`。

3. 设 `MESA_VK_WSI_DEBUG=sw` 再运行一次，确认设备级选路退回软件路线。

   ```
   $env:MESA_VK_WSI_DEBUG = 'sw'
   ```

   结果：输出里有一行 `wsi: device: present path software, reason: MESA_VK_WSI_DEBUG=sw forces the software path`。

4. 用 Linkr 截图核对画面内容。

   结果：窗口里是测试程序画的内容，不是空白或上一次的画面。

### 会话 0 的一致性测试

Vulkan 一致性测试经 `tools/cts/run-deqp-vk.ps1` 在会话 0 运行，交换链走软件路线并丢弃每一帧。

1. 运行 `dEQP-VK.wsi.win32.swapchain.*` 整组。

   结果：`render.10swapchains`、`render.2swapchains2`、`render.device_group` 与 `private_data.min_image_count`、`private_data.image_format`、`private_data.composite_alpha` 没有 `Fail` 与 `Crash`。

2. 读这一批的标准错误。

   结果：有 `wsi: present: StretchBlt to the window DC failed: …` 一行，其中 `session 0`、`exists 1`，结尾是 `the frame is dropped and vkQueuePresentKHR returns VK_SUCCESS`；没有以 `VK_ERROR_SURFACE_LOST_KHR` 结尾的同类行。`GetLastError` 的取值记进验证记录。

## 上板判据

- 会话 1 里 `vkswap` 的 `RESULT` 行是 `exit=0`。
- `STATS` 行的 `size` 与窗口客户区一致；窗口客户区比请求的尺寸小时，链按客户区建。
- 硬件路线的每帧 CPU 时间要低于同一程序在软件路线上的值。软件路线的基线见下面的验证记录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.805 | 软件路线 1080p 基线：87.56 帧/秒，每帧 CPU 9.167 ms，呈现平均 11.117 ms、最大 25.513 ms；呈现模式 FIFO，实际链尺寸 1920×1061。帧率超过 60，说明呈现不等垂直同步 |
| 2026-10-25 | 0.0.1025.1357 | 强制软件路线通过：85.45 帧/秒，每帧 CPU 9.010 ms，链尺寸 1920×1061 |
| 2026-10-25 | 0.0.1025.1456 | 强制软件路线通过：82.45 帧/秒，每帧 CPU 9.531 ms |
| 2026-11-12 | 30.0.1112.1216 | 会话 0 的 CTS：`wsi.win32.swapchain` 此前失败的 6 条（`render.10swapchains`、`render.2swapchains2`、`render.device_group` 与私有数据 3 条），4 个进程并行与逐条单独两遍都 `Pass`；整组 52 条 `Pass` 45、`NotSupported` 7（此前 `Fail` 5、`Crash` 5）。标准错误 127 行都是 `wsi: present: StretchBlt to the window DC failed: … session 0, GetLastError 5, swapchain 256x256; this session cannot present, the frame is dropped and vkQueuePresentKHR returns VK_SUCCESS` |
| 2026-11-25 | 30.0.1125.1350 | 会话 0 满足：格式表不列非 8 位格式，`vkswap -fmt rgb10` 与 `MESA_VK_WSI_DEBUG=sw` 的 `-fmt rgb10` 都是 `RESULT step=vkGetPhysicalDeviceSurfaceFormatsKHR result=surface-format-unsupported exit=4`；`-fmt bgra8` `RESULT pass` |

- 三次都用会话 1 的 `vkswap -show -frames 300 -size 1920x1080`，实际链尺寸是 1920×1061，因为桌面客户区比请求的高度小。
- 帧率是程序每秒的呈现次数，屏幕上的帧率另受显示路径的刷新率限制。
- `STATS` 行的原文与上板过程见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）。
