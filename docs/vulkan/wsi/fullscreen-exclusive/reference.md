# 全屏独占的参考

本文件写接口与错误码、DXGI 的取值、日志行与原因表、开发板事实。

## 接口

| 接口 | 参数与返回值 | 说明 |
|---|---|---|
| `vkGetPhysicalDeviceSurfaceCapabilities2KHR` | 链上的 `VkSurfaceCapabilitiesFullScreenExclusiveEXT` | 报 `fullScreenExclusiveSupported`；显示器取 `VkSurfaceFullScreenExclusiveWin32InfoEXT::hmonitor`，缺这个结构时取窗口所在的显示器 |
| `vkGetPhysicalDeviceSurfacePresentModes2EXT` | 表面与呈现模式数组 | 与 `vkGetPhysicalDeviceSurfacePresentModesKHR` 返回同一组 |
| `vkGetDeviceGroupSurfacePresentModes2EXT` | 表面与模式位 | 只返回 `VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR` |
| `vkAcquireFullScreenExclusiveModeEXT` | 设备与交换链 | 只对应用控制的窗口交换链有效；失败可以再试 |
| `vkReleaseFullScreenExclusiveModeEXT` | 同上 | 放掉独占之后，这条链的呈现返回 `VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT` |

建链时的两个结构：`VkSurfaceFullScreenExclusiveInfoEXT` 挂在 `VkSwapchainCreateInfoKHR` 的 `pNext`，`VkSurfaceFullScreenExclusiveWin32InfoEXT` 挂在它的 `pNext`。缺后者时按窗口所在的显示器处理。

## 错误码

| 接口 | 规范列出的返回值 | 本实现另加 |
|---|---|---|
| `vkAcquireFullScreenExclusiveModeEXT` | `OUT_OF_HOST_MEMORY`、`OUT_OF_DEVICE_MEMORY`、`INITIALIZATION_FAILED`、`SURFACE_LOST_KHR` | 无。设备移除时返回 `INITIALIZATION_FAILED`，并把链状态记 `VK_ERROR_DEVICE_LOST` |
| `vkReleaseFullScreenExclusiveModeEXT` | `OUT_OF_HOST_MEMORY`、`OUT_OF_DEVICE_MEMORY`、`SURFACE_LOST_KHR`、`UNKNOWN`、`VALIDATION_FAILED` | 无 `INITIALIZATION_FAILED`；除窗口已经不在之外，其余失败只写日志并返回 `VK_SUCCESS` |
| `vkCreateSwapchainKHR` | `INITIALIZATION_FAILED` 等 | 选链失败、图像尺寸与显示器不符、窗口交换链建链失败都返回 `INITIALIZATION_FAILED` |
| `vkQueuePresentKHR` | `VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT` | 只作为这一帧的结果，不记链状态 |

## DXGI 的取值

| 名称 | 取值 | 用在 |
|---|---|---|
| `DXGI_ERROR_INVALID_CALL` | `0x887A0001` | 切换后不调 `ResizeBuffers` 时 `Present1` 的返回码；合成交换链 `SetFullscreenState(TRUE)` 的返回码 |
| `DXGI_STATUS_MODE_CHANGE_IN_PROGRESS` | `0x087A0008` | 成功类状态码；`SetFullscreenState` 返回它时立刻记下已取得 |
| `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE` | `0x887A0022` | 窗口被遮挡、没有键盘焦点或别的程序已全屏时 `SetFullscreenState` 的返回码 |
| `DXGI_ERROR_DEVICE_REMOVED`、`_HUNG`、`_RESET` | `0x887A0005`、`0x887A0006`、`0x887A0007` | 设备移除类失败，链状态记 `VK_ERROR_DEVICE_LOST` |
| `E_OUTOFMEMORY` | `0x8007000E` | 取得时按 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 返回 |
| `DXGI_MWA_NO_WINDOW_CHANGES`、`DXGI_MWA_NO_ALT_ENTER` | 1、2 | `MakeWindowAssociation` 的两个标志 |

## 开发板事实

| # | 事实 |
|---|---|
| F5 | 合成交换链 `SetFullscreenState(TRUE)` 返回 `0x887A0001`，`GetContainingOutput` 返回 `0x887A0004`：合成交换链进不了全屏 |
| F6 | `FLIP_DISCARD` 与 `FLIP_SEQUENTIAL` 窗口交换链 `SetFullscreenState(TRUE)` 都成功，进入 188～207 ms、退出 149～164 ms。切换后不调 `ResizeBuffers` 时 `Present1` 返回 `0x887A0001`，调之后成功。独占下帧统计：轮询 1 ms 的 20 帧全等不到，`DwmFlush` 20 帧全等到（平均 32 ms）。另一窗口取得前台时 `GetFullscreenState` 立即为 0，`Present1` 返回 `0x887A0001`；不在前台时 `SetFullscreenState(TRUE)` 也返回 0 |
| F7 | 同一窗口先绑 DirectComposition 再建窗口交换链：能建。视觉内容没有清空时画面属于视觉（截图取点约 (27,27,29)），清空并提交后属于窗口链（约 (31,30,36)） |
| F8 | 窗口交换链释放之后立即在同一窗口再建一条：直接建就成功，不需要 `ClearState` 加 `Flush`（释放时引用数为 0）；加了也能建 |
| F9 | 窗口交换链建过并释放之后，同一窗口再绑合成交换链能显示 |

F5 与 F6 的取值见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）的 `-wsicaps` 一节；判定窗口是否前台、有无键盘焦点是取得的前提。

## 日志行

日志写在进程的标准错误，原因文字用英文。选链与建链失败的行：

```
wsi: swapchain <链地址> full screen exclusive: <原因文字>, step <步骤>, hwnd <窗口句柄>, monitor <显示器句柄>, HRESULT 0x<返回码>, VkResult <取值>[, <细节>] (this reason <次数> times)
```

取得与放掉的行另写两步的返回码、窗口是否前台、有无键盘焦点：

```
wsi: swapchain <链地址> full screen exclusive: <原因文字>, step <步骤>, hwnd <窗口句柄>, monitor <显示器句柄>, HRESULT 0x<SetFullscreenState 的返回码>, VkResult <取值>, SetFullscreenState 0x<返回码>, ResizeBuffers 0x<返回码>, foreground <yes|no|unknown>, keyboard focus <yes|no|unknown>[, <细节>] (this reason <次数> times)
```

还没有走到那两步时，两步的返回码写 `not called`。取不到前台或焦点时写 `unknown`，不让日志本身失败。`HRESULT` 一栏对取得与放掉是第一步的返回码。

| 原因文字 | 出现条件 |
|---|---|
| `the swapchain is a window swapchain for exclusive full-screen` | 建成窗口交换链 |
| `the swapchain is a composition swapchain` | 建合成交换链（链上带了 `VkSurfaceFullScreenExclusiveInfoEXT` 时另写一行） |
| `no monitor: the Win32Info is missing and the window has none` | 缺 Win32Info 且窗口没有显示器 |
| `the hardware present route is not available` | 硬件路线不可用而取值是应用控制 |
| `the monitor has no DXGI output on this adapter` | 显示器在本适配器上没有输出 |
| `the image extent differs from the monitor rectangle` | 图像尺寸与显示器矩形的宽高不同 |
| `building the window swapchain failed` | 建窗口交换链的某一步失败，细节写出那一步与参数 |
| `the window already has a window swapchain and oldSwapchain is VK_NULL_HANDLE` | 同一窗口已有窗口交换链，没有给 `oldSwapchain` |
| `oldSwapchain is not the window swapchain of this surface` | 给的 `oldSwapchain` 不是那一条 |
| `the swapchain is not an application controlled window swapchain` | 取得或放掉的对象不是应用控制的窗口交换链 |
| `the swapchain is retired or has no DXGI swapchain` | 链已被接管或已退休 |
| `the window of the swapchain is gone` | 窗口已经不存在 |
| `the swapchain device is lost` | 链状态是设备丢失 |
| `the swapchain already holds exclusive full-screen` | 重复取得 |
| `acquire full-screen exclusive mode` | 取得（成功与失败各一个键） |
| `the acquire failed and the rollback to windowed succeeded` | 取得失败后回滚成功 |
| `the acquire failed and the rollback to windowed failed` | 取得失败后回滚失败 |
| `the swapchain does not hold exclusive full-screen` | 放掉的链没有持有独占；或呈现前判定用的键（见下两行） |
| `SetFullscreenState(FALSE) failed, the swapchain is still treated as full-screen` | 放掉时没有退出全屏，标志保留 |
| `SetFullscreenState(FALSE) succeeded but ResizeBuffers failed, the swapchain is windowed` | 已退出全屏，后备缓冲没换回窗口尺寸 |
| `release full-screen exclusive mode` | 放掉成功 |
| `present lost full-screen exclusive mode before Present1` | 呈现前判定为假 |
| `present lost full-screen exclusive mode after Present1` | `Present1` 返回 `0x887A0001` 且复判为假 |
| `take over the window swapchain of the old swapchain` | 接管成立 |
| `GetFullscreenState failed, treating the swapchain as still full-screen` | 呈现前取不到全屏状态，仍然呈现 |
| `GetFullscreenState failed at destroy, treating the swapchain as possibly full-screen` | 销毁时取不到全屏状态，退出一次 |
| `SetFullscreenState(FALSE) failed at destroy, the swapchain may still be full-screen` | 销毁时退出失败 |

取得、放掉与两种丢失的 `VkResult` 一栏分别是这次的返回值、`VK_SUCCESS` 或 `VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT`。细节一栏由各行按自己的原因拼：链建不起来时写窗口、取值、`hw_ok`、`output_found`、图像尺寸、显示器矩形宽高与显示器句柄；取得失败时写 `dxgi11` 指针与两个标志，或显示器句柄。
