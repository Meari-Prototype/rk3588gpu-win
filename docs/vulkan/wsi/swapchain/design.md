# 窗口表面与交换链的设计

本文件写 Win32 表面、交换链结构、取图像与提交的工作原理。

## 概述

四个结构体在 `wsi_common_win32.cpp` 里，按生命周期从长到短排列。

| 结构体 | 归属 | 主要内容 |
|---|---|---|
| `wsi_win32` | 每个物理设备一份，`wsi_win32_init_wsi` 分配 | DXGI 工厂、DirectComposition 设备、设备级的即时上下文 `struct wsi_win32_d3d11_ctx`、设备级选路的结果、一把保护设备级建立的锁、格式查询用的 DXGI 工厂与它的锁 |
| `wsi_win32_surface` | 每个 `VkSurfaceKHR` 一份 | 窗口句柄与实例句柄、DirectComposition 的目标与视觉、当前绑定的交换链、当前的窗口交换链（全屏独占） |
| `wsi_win32_swapchain` | 每条交换链一份 | 两个交换链接口指针 `dxgi` 与 `dxgi11`、这条链的即时上下文指针 `ctx`、格式表的行号 `color_row`、HDR 元数据的副本、图像数组、取图像的锁与条件变量、呈现等待的记账、全屏独占的状态、链的状态与尺寸、窗口 DC |
| `wsi_win32_image` | 每条交换链的每张图像一份 | 图像的公共部分、状态、软件路线的兼容 DC 与 32 位 DIB、D3D11 路线的共享纹理与拷贝完成查询 |

`dxgi` 与 `dxgi11` 决定这条链采用哪条呈现路线：`dxgi` 非空是 dozen 的 D3D12 路线，`dxgi11` 非空是硬件呈现的 D3D11 路线，两个都空是软件路线。三条路线的取图像与呈现都从同一组入口进入，对外行为一致。

依赖 [Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）与 [命令执行](../../commands/README.md)（`VK-CMD`）：交换链图像的内存、缓冲与栅栏由前者分配，呈现的 blit 命令由后者提交。原因是这两处不可用时，建交换链与呈现都无法在开发板上验证。

## 表面与能力

`wsi_CreateWin32SurfaceKHR` 只记录 `hinstance` 与 `hwnd`，不查询窗口的状态，分配失败时返回 `VK_ERROR_OUT_OF_HOST_MEMORY`。窗口销毁时由应用负责，WSI 只在 `wsi_win32_surface_destroy` 里放掉表面持有的目标与视觉。

`wsi_win32_surface_get_capabilities` 每次都调用 `GetClientRect` 取当前客户区作为 `currentExtent`。当取不到客户区时，窗口已经销毁，函数返回 `VK_ERROR_SURFACE_LOST_KHR`。

格式表五行，由 `wsi_win32_surface_format_rows` 按三个条件过滤：硬件呈现路线、实例启用了 `VK_EXT_swapchain_colorspace`、窗口所在的显示器打开 HDR。前两行是 8 位的 `B8G8R8A8_SRGB` 与 `B8G8R8A8_UNORM`，任何时候都报；第三行是 10 位的 SDR，只要求硬件路线；第四、五行是 HDR10 与 scRGB，三个条件都要。`wsi_device` 的 `force_bgra8_unorm_first` 为真时只把前两行换次序，应用通常取到 `UNORM`。取值与判定见 [HDR 与 10 位交换链](../hdr/design.md)。

呈现模式按路线分两组。`wsi_win32_surface_get_present_modes` 在驱动注册了 `get_d3d12_command_queue`、且 `wsi_device` 的 `sw` 为假时（dozen 的 D3D12 路线）报告 `IMMEDIATE`、`MAILBOX`、`FIFO` 三项；其余情形由纯函数 `wsi_win32_present_modes_for_route` 按"本表面走不走硬件呈现路线"选表：硬件路线报 `FIFO` 与 `FIFO_LATEST_READY` 两项，软件路线只报 `FIFO`。硬件路线可用与否用建链选路的同一组条件判（`wsi_win32_hw_expected`：设备级建立做过时取它的结果，否则按预判的强制软件路径、会话号、设备 LUID 与导入回调），不另写一套判定。硬件路线只报这两项：合成交换链建链时不带 `ALLOW_TEARING`，`IMMEDIATE` 与 `MAILBOX` 依赖的立刻交帧与撕裂在这条链上没有依据。

`wsi_win32_surface_get_capabilities2` 在 `KHR` 与 `EXT` 的结构里补三项：`presentId2Supported` 与 `presentWait2Supported` 取设备扩展的同一判定，`fullScreenExclusiveSupported` 取这一时刻的独占能力。前两项见[呈现标识与等待](../present-wait/README.md)，后一项见[全屏独占](../fullscreen-exclusive/README.md)。

## 交换链的建立

`wsi_win32_surface_create_swapchain` 的入口先查格式表：`imageFormat` 与 `imageColorSpace` 不在表里时写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED`（dozen 的 D3D12 路线不查）。之后调 `wsi_win32_ensure_present` 做设备级选路（见[硬件呈现](../hw-present/design.md)），再按 `fullScreenExclusive` 与显示器选链的种类（见[全屏独占](../fullscreen-exclusive/design.md)）。

1. 种类是窗口交换链时，先处理表面上已有的窗口交换链：接管、让它退休，或按 `VK_ERROR_NATIVE_WINDOW_IN_USE_KHR` 拒绝。
2. 选路结果采用 D3D11 路线时，先调 `wsi_win32_create_chain`，参数表示这条链采用硬件路线。成功时直接返回。
3. 硬件路线失败时：窗口交换链直接返回失败；8 位格式用同一份代码按软件路线重建这条链；非 8 位格式写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED`。
4. 选路结果是软件路线时，8 位格式直接按软件路线建链，非 8 位格式同样被拒。

按软件路线建链时，图像参数是 CPU 图像类型。图像本身在设备内存，另配一块主机可见、带缓存的线性缓冲作拷贝目标，行距取 `linear_stride` `[参考: src/vulkan/wsi/wsi_common.c:2503]`。`wsi_win32_image_init` 再为每张图像建一个与窗口兼容的 DC 和 32 位 DIB，位图的底在 `ppvBits`，行距记在 `bmp_row_pitch`。

### 软件路线的映射与释放

软件路线每张图像持有的主机侧对象在建链时建好，在销毁时释放，呈现时不新建也不映射。因此映射与 GDI 对象的个数只随图像数变化，不随呈现次数增长。

| 对象 | 个数 | 建立 | 释放 |
|---|---|---|---|
| 线性缓冲的映射 `cpu_map` | 每张图像 1 个 | 建图像时对缓冲的内存调用一次 `MapMemory` `[参考: src/vulkan/wsi/wsi_common.c:2481]` | `wsi_destroy_image` 调用 `UnmapMemory` |
| 拷贝命令缓冲 | 每张图像、每个队列族 1 个 | 建图像时录好 `CmdCopyImageToBuffer`，每次呈现提交同一个 | `wsi_destroy_image` |
| 兼容 DC 与 32 位 DIB | 每张图像各 1 个 | `wsi_win32_image_init` | `wsi_win32_image_finish` 调用 `DeleteDC` 与 `DeleteObject` |
| 窗口 DC `chain_dc` | 每条链 1 个 | 第一张图像初始化时调用一次 `GetDC` | `wsi_win32_swapchain_destroy` 调用一次 `ReleaseDC` |

兼容 DC 或 DIB 建不成时，`wsi_win32_image_init` 放掉这张图像已建的部分，写一行日志（窗口句柄、两个 DC、位图句柄、尺寸与 `GetLastError`），`vkCreateSwapchainKHR` 返回 `VK_ERROR_OUT_OF_HOST_MEMORY`。原因是没有位图的图像在呈现时会向空指针拷贝。

`wsi_win32_swapchain_destroy` 可以在 `wsi_swapchain_init` 没有执行完的链上安全收尾：`base_inited` 只在初始化成功后置真，`base.image_count` 只计建成的图像，`chain_dc` 与 `surface` 都按空跳过。

## 取图像

每张图像有三个状态：`WSI_IMAGE_IDLE` 空闲、`WSI_IMAGE_DRAWING` 已由应用持有、`WSI_IMAGE_QUEUED` 已提交呈现。

`wsi_win32_acquire_next_image` 先检查链的状态：链的状态不是 `VK_SUCCESS` 时直接返回该状态，不再分配图像。之后按路线分成两支。

- 软件路线与硬件呈现路线共用一支：`wsi_win32_acquire_idle_cpu_image` 持 `acquire_mutex` 找一张空闲图像。没有空闲图像时按超时值在 `acquire_cond` 条件变量上等，超时返回 `VK_TIMEOUT`，条件变量出错返回 `VK_ERROR_OUT_OF_DATE_KHR`。
- dozen 的 DXGI 路线用 `GetCurrentBackBufferIndex` 选图像，再用图像自己的栅栏等应用上一次的使用结束。

## 提交

`wsi_win32_queue_present` 校验图像序号与状态后，按 `dxgi`、`dxgi11`、两者都空三个分支转到 `wsi_win32_queue_present_dxgi`、`wsi_win32_queue_present_d3d11` 或软件路线的逐行 `memcpy` 加 `StretchBlt`。被接管的退休窗口链没有可拷的位图，按链状态返回。

公共层把 `VkPresentIdKHR` 或 `VkPresentId2KHR` 里的标识解析出来，作为 `present_id` 交给呈现入口；入口不解析 `pNext`。标识 0 表示这一帧没有标识。带全屏独占的窗口链在呈现之前另判一次独占，判定与丢失的报告见[全屏独占](../fullscreen-exclusive/design.md)；带等待对象标志的链在取后备缓冲之前限速，见[呈现标识与等待](../present-wait/design.md)。

dozen 的 DXGI 路线与窗口交换链一样按 DXGI 帧统计判一帧完成：`wsi_win32_create_chain` 给它置 `FRAME_STATS`，只在启用呈现等待时取统计。

软件路线的 `StretchBlt` 失败时，这一帧的返回值由 `wsi_win32_sw_present_result` 决定，见[桌面会话中的显示](../session-display/design.md)：会话 0 里丢弃这一帧并返回 `VK_SUCCESS`，窗口已销毁或其它失败返回 `VK_ERROR_SURFACE_LOST_KHR`。软件路线启用了呈现等待时，呈现返回之后把这一帧按完成登记。

提交这一步不再插入队列级的同步。同步点是图像自己的栅栏。应用在提交时向 WSI 提供一份栅栏，WSI 在呈现前确认它已置位，见[桌面会话中的显示](../session-display/design.md)与[硬件呈现](../hw-present/design.md)。

## 呈现模式与逐帧换模式

呈现模式到 DXGI 交帧节奏的映射是 `wsi_common.h` 的纯函数 `wsi_win32_present_sync_for_mode`：`FIFO` 与 `FIFO_RELAXED` 用 `SyncInterval` 1，`IMMEDIATE`、`MAILBOX` 与 `FIFO_LATEST_READY` 用 0，撕裂只在 `IMMEDIATE` 且交换链带 `ALLOW_TEARING` 时打开。`FIFO_LATEST_READY` 另在交帧之前等本帧的 D3D11 拷贝完成（映射表里的"等拷贝"一项，见[硬件呈现](../hw-present/design.md)的 `VK-WSI-HWP-SYNC`）；其余模式这一项为假。建链时 `wsi_win32_present_state_init` 把模式、撕裂能力、节奏与是否等拷贝算一次，缓存在 `wsi_win32_swapchain.present`；两条 DXGI 呈现路径（`wsi_win32_queue_present_d3d11` 与 `wsi_win32_queue_present_dxgi`）都取 `chain->present.sync` 交帧，不再各自按模式推。

撕裂能力来自建链时 DXGI 交换链的 `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`，建链之后不能改。三处建链的取值：硬件路线的合成交换链（`wsi_win32_create_composition_swapchain_once`）与全屏独占的窗口链的 Flags 都不带撕裂（前者只带帧延迟等待对象），软件路线不经过 DXGI；只有 dozen 的 D3D12 路线按建链时的 `IMMEDIATE` 打开它（`wsi_win32_surface_create_swapchain_dxgi`）。

`wsi_win32_set_present_mode` 接在公共层的逐帧换模式上。公共层只在应用给了 `VkSwapchainPresentModeInfoKHR`、`MESA_VK_WSI_PRESENT_MODE` 未设时对每一帧调它 `[参考: src/vulkan/wsi/wsi_common.c:1759-1762]`；后端不实现这一项时逐帧换模式没有效果。它用 `wsi_win32_present_state_switch_mode` 换成新的模式并重算节奏：换成 `IMMEDIATE` 时立刻交帧，交换链没带撕裂标志时不传 `DXGI_PRESENT_ALLOW_TEARING`（传了且建链没带标志时 `Present1` 回 `DXGI_ERROR_INVALID_CALL`），所以不撕裂；换成 `FIFO_LATEST_READY` 时立刻交帧并在交帧前等拷贝，同样不撕裂；换回 `FIFO` 时恢复等垂直同步。软件路线的链换到 `FIFO_LATEST_READY` 时按 `FIFO`：这一项只在硬件路线报出，与建链退回软件路线时同一处理，第一次写一行日志。

建链时退回软件路线的 `FIFO_LATEST_READY` 链同样按 `FIFO` 呈现：`wsi_win32_create_chain` 在硬件链的两条路线都不可用时把链上的呈现模式改成 `FIFO`，再算交帧节奏，并写一行英文日志、此后计数。呈现模式表报出这项与建链失败之间隔着设备级建立的结果，所以应用可能拿到一条模式表里有、实际退回软件路线的链。

## 图像释放、呈现栅栏与延迟分配

三条行为都由公共层实现，后端的接口只做各自路线的那一步。

| 项 | 公共层 | Win32 后端 | 结论 |
|---|---|---|---|
| 释放图像 | `wsi_ReleaseSwapchainImagesKHR` 把图像标为未取得，再调 `swapchain->release_images` `[参考: src/vulkan/wsi/wsi_common.c:1149-1165]` | `wsi_win32_release_images` 校验后把图像置回 `WSI_IMAGE_IDLE` | 两条路线同一个入口：释放的图像回到取图像用的空闲集合（`wsi_win32_find_idle_image`），硬件路线取图像时先等上一次拷贝完成；不碰 DXGI 后备缓冲，也不碰 D3D11 的拷贝完成查询（`copy_done` 与 `copy_pending`），复制完成的状态不受影响 |
| 呈现栅栏 | 把 `VkSwapchainPresentFenceInfoKHR` 的每张图像栅栏加进该图像的信号集合，与图像自己的栅栏一起在交帧的提交末尾置位 `[参考: src/vulkan/wsi/wsi_common.c:1600-1604]` | 不单独置位：每帧的呈现走同一次提交 | 两条路线都由公共层同一次提交置位；D3D11 拷贝在提交之后，不在呈现栅栏的覆盖范围 |
| 延迟分配 | 读 `VK_SWAPCHAIN_CREATE_DEFERRED_MEMORY_ALLOCATION_BIT_KHR` 但不入账，建链时照常分配 `[参考: src/vulkan/wsi/wsi_common.c:1068-1070]` | `wsi_win32_image_init` 在建链时分配图像与它的主机侧对象 | 规范这一位是 may，建链时就分配合法；图像数与内存不随呈现次数增长 |
| 缩放 | 不解析 `VkSwapchainPresentScalingCreateInfoKHR` | `wsi_win32_surface_get_capabilities2` 的 `VK_STRUCTURE_TYPE_SURFACE_PRESENT_SCALING_CAPABILITIES_KHR` 分支把 `supportedPresentScaling` 与两项 `presentGravity` 置 0，两个 extent 照表面能力报 | 表面报 `supportedPresentScaling = 0`，规范允许不支持应用定义缩放 `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:3309]`；按规范应用只能给全 0（`scalingBehavior` 是支持的方法或 0，特性未启用时三项都是 0），非 0 是调用方的错误用法，本驱动不检测 |

硬件路线下一次取图像时先等上一次的 D3D11 拷贝完成（`wsi_win32_wait_copy_done`，见[硬件呈现](../hw-present/design.md)）；软件路线释放的图像下一次呈现仍按 `cpu_map` 逐行拷贝。两者都不重新分配、不重建映射。

## 私有数据与调试名

`VkSwapchainKHR` 与 `VkSurfaceKHR` 的句柄由 WSI 公共层分配，不是 `vk_object_base`，句柄里没有放私有数据（`VK_EXT_private_data`）与调试名的位置。运行时把它们放在逻辑设备的两张表里，都以句柄的地址作键 `[参考: src/vulkan/runtime/vk_object.c:193]`。

| 表 | 内容 | 锁 | 写入的入口 |
|---|---|---|---|
| `vk_device.swapchain_private` | 每个句柄一棵稀疏数组，按私有数据槽的序号取 64 位值 | `swapchain_private_mtx` | `vkSetPrivateData`、`vkGetPrivateData`，对象类型是交换链或表面 |
| `vk_device.swapchain_name` | 每个句柄一个名字串 | `swapchain_name_mtx` | `vkSetDebugUtilsObjectNameEXT`，对象类型是表面 |

- 两把锁由 `vk_device_init` 在每个平台上初始化，由 `vk_device_finish` 销毁，两张表也在 `vk_device_finish` 里释放。上游只在 Android 上初始化 `swapchain_private_mtx`，而取锁的代码在每个平台上都执行 `[参考: src/vulkan/runtime/vk_object.c:273]`。Windows 的 `mtx_t` 是 `CRITICAL_SECTION`，对全零的 `CRITICAL_SECTION` 调用 `EnterCriticalSection` 会访问空指针，进程以 `0xC0000005` 结束；Linux 上全零的互斥量恰好可用，因此上游没有暴露这个问题。
- 交换链销毁时，`wsi_DestroySwapchainKHR` 调用 `vk_device_forget_swapchain_private_data` 删掉这个句柄的那一项。原因是句柄的地址会分给下一条交换链，不删时新链在同一个槽上读到上一条链留下的值，而规定的初值是 0。
- 表面是实例级对象，销毁时不经过逻辑设备，它在表里的项留到逻辑设备销毁。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 三条呈现路线（dozen 的 D3D12、D3D11 硬件、软件）从同一组入口进入 | 对外行为一致，取图像、提交与释放共用公共流程，路线只决定取图像与交帧的具体实现 | 每条路线各写一套取图像与释放 | `wsi_win32_swapchain` |
| 硬件路线只报 `FIFO` 与 `FIFO_LATEST_READY` | 合成交换链建链时不带 `ALLOW_TEARING`，`IMMEDIATE` 与 `MAILBOX` 依赖的立刻交帧与撕裂在这条链上没有依据 | 报 `IMMEDIATE`、`MAILBOX`：建链没带撕裂标志，`Present1` 回 `DXGI_ERROR_INVALID_CALL` | `wsi_win32_present_modes_for_route` |
| 8 位格式的硬件路线失败时按软件路线重建，非 8 位格式返回 `VK_ERROR_INITIALIZATION_FAILED` | 软件路线只有 32 位 DIB 逐行拷贝，10 位与 FP16 的内容会变成错误的颜色 | 所有格式都退回软件路线 | `wsi_win32_create_chain` |
| `VK_SWAPCHAIN_CREATE_DEFERRED_MEMORY_ALLOCATION_BIT_KHR` 只收下、建链时分配 | 规范把这一位定为 may，建链时就分配合法；图像数与内存不随呈现次数增长 | 按位推迟分配：要另管图像生命周期 | `wsi_win32_image_init` |
| `FIFO_LATEST_READY` 在交帧之前等本帧的 D3D11 拷贝完成，不撕裂 | 这一项只表示不等垂直同步，拷贝没完成就交帧会读到上一帧 | 与 `IMMEDIATE` 同样立刻交帧：会读到未完成的拷贝 | `wsi_win32_present_sync_for_mode`、`wsi_win32_wait_copy_done` |
| 逐帧换模式在 `wsi_win32_set_present_mode` 里重算节奏 | 公共层只在应用给了 `VkSwapchainPresentModeInfoKHR` 时逐帧调用，后端换模式后取图像与交帧都要按新模式算 | 各呈现路径每次按模式现推 | `wsi_win32_present_state_switch_mode` |
| 软件路线保留逐行 `memcpy` 与 `StretchBlt`，不做零拷贝 | 合成交换链的后备缓冲取不到共享句柄，`GetSharedHandle` 与 `CreateSharedHandle` 都回 `0x80070057` | 直接导入后备缓冲：条件不具备 | `wsi_win32_queue_present` |

## 并发与加锁

- 都在用户态，IRQL 是 `PASSIVE_LEVEL`。
- `wsi_win32_swapchain.acquire_mutex` 与对应的条件变量保护一条链的图像状态与空闲等待。只在软件路线的取图像与置空闲处持有。
- `wsi_win32.present_mutex` 保护设备级建立只做一次。几个线程可能同时建第一条链，先取到锁的线程做建立，其余线程等它做完。
- `struct wsi_win32_d3d11_ctx.mutex` 串行化即时上下文的每次调用；`refs` 是原子引用计数，设备级那份由 WSI 持有，每条链建链时加一份、销毁时放一份。全屏独占的窗口链换用各自私有的上下文，`protected_mt` 为真时不取这把锁。
- `wsi_win32_swapchain.present_progress_mutex` 保护呈现等待的记账与呈现环，见[呈现标识与等待](../present-wait/design.md)。持它时不取别的锁、不调 DXGI、不等句柄。
- `wsi_win32_swapchain.fse_mutex` 只保护这条链的全屏状态与 `ResizeBuffers`，见[全屏独占](../fullscreen-exclusive/design.md)。它与 `present_progress_mutex` 同时持有时先取 `fse_mutex`。
- `vk_device.swapchain_private_mtx` 与 `swapchain_name_mtx` 各保护一张以句柄地址作键的表，只在读写私有数据、设调试名与交换链销毁时短暂持有，不与上面几把锁嵌套。
- `acquire_cond` 唤醒与状态改变在同一把锁里，因此取到图像的线程看到的 `WSI_IMAGE_DRAWING` 一定是它自己那次转换。

## 术语

术语见[术语表](../../../project/glossary.md)（`PRJ-GLO`）。
