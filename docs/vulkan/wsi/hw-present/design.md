# 硬件呈现的设计

本文件写硬件路线的七个微模块、它们的并发规则与设计选择。

## 概述

硬件路线的状态分三层存放。

| 位置 | 字段 | 内容 |
|---|---|---|
| `wsi_win32.d3d11` | `ctx` | 设备级的即时上下文 `struct wsi_win32_d3d11_ctx`：D3D11 设备、即时上下文、串行化的锁、原子引用计数、是否打开了 `ID3D11Multithread` 保护、分配器指针 |
| 同上 | `steps`、`route`、`session_id`、`luid_valid` | 设备级各步的返回码、选路结果、进程会话号、适配器 LUID 是否有效 |
| `wsi_win32` | `present_mutex`、`present_inited` | 保护设备级建立只做一次 |
| 同上 | `color_factory`、`color_mutex` | 格式查询用的 DXGI 工厂与它的锁，见 [HDR 与 10 位交换链](../hdr/design.md) |
| `wsi_win32_swapchain` | `ctx` | 这条链用的即时上下文：建链时加一份引用，销毁的最后一步放掉；全屏独占的窗口链是它自己私有的那一份 |
| 同上 | `dxgi11`、`hw_steps`、`base_inited`、`color_row` | 合成交换链、建链期间各步的返回码指针、公共层初始化是否成功、格式表的行号 |
| 同上 | `hdr_metadata`、`hdr_metadata_dirty` | `vkSetHdrMetadataEXT` 给的副本与是否尚未转交 |
| 同上 | `dxgi11_buffer_count`、`frame_seq`、`last_frame`、`frame_order_counts` | 合成交换链的缓冲数与逐帧诊断的记录，见[每帧呈现](#VK-WSI-HWP-FRAME%20每帧呈现)的"两个诊断开关" |
| 同上 | `pwait_source`、`present_progress_mutex` 等 | 呈现等待的记账与呈现环，见[呈现标识与等待](../present-wait/design.md) |
| 同上 | `fse_kind`、`fse_acquired`、`fse_mutex` 等 | 全屏独占的状态，见[全屏独占](../fullscreen-exclusive/design.md) |
| `wsi_win32_image.d3d11` | `texture`、`copy_done`、`copy_pending` | 这张图像的共享纹理、拷贝完成的事件查询、是否存在未确认的拷贝 |
| `wsi_win32_surface` | `target`、`visual`、`current_swapchain`、`window_swapchain` | 窗口的 DirectComposition 目标与视觉、当前绑定的交换链、当前的窗口交换链 |

一次建链的顺序是：`wsi_win32_surface_create_swapchain` 调 `wsi_win32_ensure_present`（设备级建立与选路）。选路结果采用 D3D11 路线时再调 `wsi_win32_create_chain`（合成交换链、绑定、图像参数、逐张建图），成功后返回。任一步失败则解除绑定、销毁这条链，再由同一份代码按软件路线重建；10 位与 FP16 的链不退回软件路线，见 [HDR 与 10 位交换链](../hdr/design.md)。

链的种类在 `wsi_win32_create_chain` 之前定下：`VK_FULL_SCREEN_EXCLUSIVE_APPLICATION_CONTROLLED_EXT` 建窗口交换链（`CreateSwapChainForHwnd`，没有 DirectComposition 的视觉），其余取值建合成交换链。两种情况每帧的拷贝与呈现走同一个函数，见[全屏独占](../fullscreen-exclusive/design.md)。

依赖 [窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）：设备级建立在第一次建链时做，交换链图像的参数也在公共层建图之前改。依赖 [显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）：NT 句柄的导入与按页比较在 `panvk_AllocateMemory` 的 `VK_KHR_external_memory_win32` 分支。依赖 D3D 用户态驱动的 [flip 与合成交换链](../../../d3d-umd/present/flip-swapchain/README.md)（`D3D-PRES-FLIP`）：合成交换链、共享纹理与 GPU 上的拷贝都在该模块。原因是这三处任一不可用时，硬件路线无法在开发板上验证，只能退回软件路线。

## VK-WSI-HWP-ROUTE 选路判定

### 触发条件

两处调用：设备级在第一次建交换链时判一次，日志的对象名是 `device`；链级在硬件路线建链失败后判一次，日志的对象名是 `swapchain`。调用点不另加条件，传入的都是实际值。

### 流程

判定分两步。`wsi_win32_precheck_present_route` 只看不依赖 D3D 设备的四项；`wsi_win32_decide_present_route` 先调预判，预判通过后按步骤表取第一个非零的返回码。

步骤表的每一项是 `int32_t`，0 表示成功或没有执行这一步。判定按下表的顺序取第一个命中的条件，排在前面的条件命中后，后面的失败不再报告。

| 序 | 条件 | 路线 | 原因枚举 | 记下的返回码 |
|---|---|---|---|---|
| 1 | 强制软件路线（`MESA_VK_WSI_DEBUG=sw`） | 软件 | `WSI_WIN32_REASON_FORCED_SOFTWARE` | 0 |
| 2 | 会话号不大于 0（0 或查不到的 -1） | 软件 | `WSI_WIN32_REASON_SESSION0` | 会话号 |
| 3 | 物理设备没报告适配器 LUID | 软件 | `WSI_WIN32_REASON_NO_DEVICE_LUID` | 0 |
| 4 | 驱动没有挂接导入 D3D11 纹理的回调 | 软件 | `WSI_WIN32_REASON_NO_VULKAN_IMPORT` | 0 |
| 5 | 建 DXGI 工厂失败，或按 LUID 找不到适配器 | 软件 | `WSI_WIN32_REASON_DXGI_FACTORY` | `HRESULT` |
| 6 | 建 DirectComposition 设备失败 | 软件 | `WSI_WIN32_REASON_DCOMP` | `HRESULT` |
| 7 | 建 D3D11 设备失败 | 软件 | `WSI_WIN32_REASON_D3D11_DEVICE` | `HRESULT` |
| 8 | 适配器返回的是 WARP 设备 | 软件 | `WSI_WIN32_REASON_WARP` | 0 |
| 9 | 建合成交换链失败 | 软件 | `WSI_WIN32_REASON_COMPOSITION_SWAPCHAIN` | `HRESULT`；会话 0 是 `0x887a0022` `[SDK: winerror.h:59462]` |
| 10 | 建 DirectComposition 目标、视觉或提交失败 | 软件 | `WSI_WIN32_REASON_DCOMP_TARGET` | `HRESULT` |
| 11 | 建 D3D11 共享纹理失败 | 软件 | `WSI_WIN32_REASON_SHARED_TEXTURE` | `HRESULT` |
| 12 | 取共享纹理的 NT 句柄失败 | 软件 | `WSI_WIN32_REASON_SHARED_HANDLE` | `HRESULT` |
| 13 | Vulkan 侧按 NT 句柄导入失败 | 软件 | `WSI_WIN32_REASON_VULKAN_IMPORT` | `VkResult`（负值） |
| 14 | 以上都不命中 | D3D11 | `WSI_WIN32_REASON_NONE` | 0 |

`wsi_win32_present_plan_for` 按预判的原因与驱动类型决定设备级建立要建哪几样。

| 情形 | DXGI 工厂 | DirectComposition 设备 | D3D11 设备 |
|---|---|---|---|
| 强制软件路线 | 不建 | 不建 | 不建 |
| 预判通过 | 建，并按 LUID 找适配器 | 建 | 建 |
| 预判不过，驱动没有 `get_d3d12_command_queue`（本项目的 Vulkan 驱动） | 不建 | 不建 | 不建 |
| 预判不过，驱动注册了 `get_d3d12_command_queue`（dozen） | 建 | 建 | 不建 |

预判通过时返回的原因是 `WSI_WIN32_REASON_NONE`，路线仍是软件；路线要等各步建完才可能是 D3D11。因此预判的返回值只能用来决定建什么，不能用来决定路线。

### 并发与加锁

- 三个函数都是 `static inline` 的纯函数，没有锁，也不访问全局状态。
- 单测直接传入输入，不需要 D3D11 设备与窗口。

## VK-WSI-HWP-SETUP 设备级建立

### 触发条件

第一次建交换链时。之后 `present_inited` 为真，不再重复。

第一次建链时做、而不是建 WSI 时做，原因有两个。

1. 驱动在 `wsi_device_init` 返回之后才挂接导入回调。`wsi_device_init` 先把整个 `wsi_device` 清零，再调 `wsi_win32_init_wsi`；在里面判，导入回调永远是空的 `[参考: src/vulkan/wsi/wsi_common.c:230]`。
2. 只做计算、不建交换链的进程不该为呈现建 D3D11 设备。设备级建立不在枚举物理设备时做：那会让 `vkEnumeratePhysicalDevices` 耗时约 2216 ms （开发板实测）。

### 流程

`wsi_win32_ensure_present` 取 `present_mutex`，`present_inited` 为假时调 `wsi_win32_init_present` 并置真，然后释放锁。

`wsi_win32_init_present` 的顺序如下。

1. 清空步骤表，取进程会话号，取物理设备的适配器 LUID。
2. 调预判，再按 `wsi_win32_present_plan_for` 定建哪几样。
3. 要建 DXGI 工厂时调 `dxgi_get_factory`；预判通过时再用 `wsi_win32_find_adapter` 按 LUID 枚举适配器，找不到时把 `DXGI_ERROR_NOT_FOUND` 记进 `steps->dxgi_factory`。
4. 要建 DirectComposition 设备时调 `dcomp_get_device`。这一步与适配器查找解耦：找不到 LUID 只影响 `steps->dxgi_factory`，DirectComposition 设备照样建，因为 dozen 的 D3D12 路线也要它。
5. 适配器找到、且 DirectComposition 设备建成时，调 `wsi_win32_ctx_create` 建那一份即时上下文（内部调 `wsi_win32_create_d3d11_device` 建设备并判 WARP），引用计数从 1 开始。
6. 放掉适配器。
7. 调 `wsi_win32_decide_present_route` 得路线。
8. 路线不是 D3D11 时放掉这一份引用（没有链时它就是最后一份，归零时放掉设备与上下文），DXGI 工厂与 DirectComposition 设备保留。
9. 调 `wsi_win32_log_route` 写一行。

任何一步失败都不让建链本身失败：返回码只记进步骤表，路线由选路决定。会话 0 与失败退回都要能继续使用软件路线。

### 工厂与 D3D11 设备

- `dxgi_get_factory` 与 `dcomp_get_device` 都用 `LoadLibraryA` 加 `GetProcAddress` 取入口，不链接 `dxgi.lib` 与 `dcomp.lib`。
- `wsi_win32_create_d3d11_device` 同样动态取 `d3d11.dll` 的 `D3D11CreateDevice`。设备建好后不调用 `FreeLibrary`：COM 对象的虚表在模块里。
- 功能等级按 10_1、10_0 依次尝试，传显式适配器时驱动类型必须是 `D3D_DRIVER_TYPE_UNKNOWN`。
- WARP 判定以设备自己的适配器为准：适配器的 `Flags` 含 `DXGI_ADAPTER_FLAG_SOFTWARE`，或厂商号是 `0x1414`。`QueryInterface` 取不到 `IDXGIDevice`、或 `GetAdapter` 失败时判不出类型，按 WARP 处理。

### 并发与加锁

- IRQL 是 `PASSIVE_LEVEL`。
- `present_mutex` 只保护 `present_inited` 与建立过程。`present_inited` 置真之后 `dxgi` 与 `d3d11` 两段不再修改，读它们不取锁。
- 建立过程中建、放设备与即时上下文时还没有交换链使用它们，不取上下文的锁。

## VK-WSI-HWP-COMP 合成交换链与绑定

### 触发条件

硬件路线建链时先做这两步。任一步失败就不再建图像，直接交出半成品由调用方退回软件路线。

### 流程

`wsi_win32_create_composition_swapchain` 建合成交换链。

1. 把 `VkCompositeAlphaFlagBitsKHR` 映射成 `DXGI_ALPHA_MODE`：`OPAQUE` 到 `IGNORE`、`PRE_MULTIPLIED` 到 `PREMULTIPLIED`、`POST_MULTIPLIED` 到 `STRAIGHT`，其余到 `UNSPECIFIED`。
2. 填 `DXGI_SWAP_CHAIN_DESC1`：格式取格式表里这一行（行 0、1 是 `DXGI_FORMAT_B8G8R8A8_UNORM`，10 位是 `R10G10B10A2_UNORM`，FP16 是 `R16G16B16A16_FLOAT`），用途 `DXGI_USAGE_RENDER_TARGET_OUTPUT`，缓冲数是 `MAX2(minImageCount, 2)`，交换效果 `FLIP_SEQUENTIAL`。`Flags` 恒带 `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT`，与是否启用呈现等待无关：带这个标志的链每帧在取即时上下文的锁之前限流，`Present1` 在锁里不再阻塞。带标志建链、取 `IDXGISwapChain2`、设最大延迟或取句柄任一步失败时，退回 0 重建；0 也建不成时与不带标志建链失败相同，调用方退回软件路线。见[呈现标识与等待](../present-wait/design.md)。
3. 以 D3D11 设备为 `IUnknown` 调 `CreateSwapChainForComposition`，把结果查询成 `IDXGISwapChain3` 存进 `chain->dxgi11`。
4. 行 3、4 的格式再设置色彩空间：`CheckColorSpaceSupport` 只记日志，`SetColorSpace1` 失败时这两步建链失败。做法见 [HDR 与 10 位交换链](../hdr/design.md)。

缓冲数取 `MAX2(minImageCount, 2)` 的原因是 flip 模型至少要有 2 个缓冲。Vulkan 侧的图像数不必与它相同：每帧的 `CopyResource` 从第几张图像拷进哪个后备缓冲由 DXGI 的当前后备缓冲序号决定。

`wsi_win32_surface_bind_dcomp` 把交换链绑到窗口。

1. 窗口还没有目标时调 `CreateTargetForHwnd`。
2. 窗口还没有视觉时依次调 `CreateVisual`、`SetRoot`、`SetContent`、`Commit`，并把这条链记成 `current_swapchain`。
3. 已经有视觉时什么都不做，只返回成功。换链要等内容切换在新链第一次呈现之后做，否则窗口会闪白，见[VK-WSI-HWP-FRAME](#VK-WSI-HWP-FRAME%20每帧呈现)。

`wsi_win32_surface_unbind_dcomp` 解除绑定：视觉存在时 `SetContent(NULL)`、`Commit`、放掉视觉并置空；目标存在时放掉并置空；最后把 `current_swapchain` 置空。

解除绑定是退回软件路线前的必做步骤。软件路线只用 `GetDC` 加 `StretchBlt` 画窗口，视觉树的内容还是这条交换链的画面时，dwm 合成的仍然是那张画面。目标与视觉一起放掉并置空，下一次硬件路线建链或 dozen 的 DXGI 路线绑定时重新建立这四样。

### 并发与加锁

- IRQL 是 `PASSIVE_LEVEL`。
- DirectComposition 的调用都在建链或呈现的调用线程上，不加额外的锁。同一条链的呈现本来就排在应用自己的队列提交之后。

## VK-WSI-HWP-IMP 交换链图像与句柄导入

### 触发条件

硬件路线建链时，公共层为每张图像调一次 `wsi_win32_create_d3d11_image_mem`。

### 流程

建立之前先改图像参数：布局改成 `VK_IMAGE_TILING_LINEAR`，`pNext` 指向 `VkExternalMemoryImageCreateInfo` 且句柄类型是 `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT`，并把建内存的回调换成 `wsi_win32_create_d3d11_image_mem`。图像类型沿用 dozen 的 DXGI 类型，因为它不配 blit，也没有 CPU 映射。

`wsi_win32_create_d3d11_image_mem` 的顺序如下。

1. 用 `CreateTexture2D` 建共享纹理：格式取格式表里这一行，用途 `RENDER_TARGET | SHADER_RESOURCE`，`MiscFlags` 同时置 `D3D11_RESOURCE_MISC_SHARED` 与 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE`。
2. 查询成 `IDXGIResource1`，调 `CreateSharedHandle` 取 NT 句柄，读权限与写权限都传。
3. 调导入回调 `import_image_memory_d3d11`，参数是图像、建立信息、句柄、分配器与输出的内存。
4. 立即 `CloseHandle`。Vulkan 侧的内存自己不拥有底层分配，句柄的引用由导入方持有，释放内存时放掉的是那一份。
5. 失败时任一步都先调 `wsi_win32_image_release_texture` 放掉刚建的纹理再返回。

第 5 步不能省。建纹理之后的任一步失败时，这张图像还没有计入 `base.image_count`，链的销毁不会遍历它；不放就会每次失败建链时遗漏一张纹理（1080p 约 8 MB）。

共享纹理按行格式建：10 位每像素 4 字节，行距与 8 位相同；FP16 每像素 8 字节，行距是它的两倍。行距按 256 字节取整：

| 行 | DXGI 格式 | 每像素字节 | 1920×1080 的行距 | 1920×1080 按页取整后的大小 |
|---|---|---|---|---|
| 0、1 | `B8G8R8A8_UNORM` | 4 | 7680 | 8294400 |
| 2、3 | `R10G10B10A2_UNORM` | 4 | 7680 | 8294400 |
| 4 | `R16G16B16A16_FLOAT` | 8 | 15360 | 16588800 |

导入一侧按纹理的格式核对行距，格式不对时导入被拒。D3D 用户态驱动按共享资源建线性纹理，行距 256 字节对齐，资源级与分配级的私有数据供 kmod 取行距。

驱动侧的 `panvk_wsi_import_image_memory_d3d11` 只负责计算导入要的参数。

1. 用 `GetImageMemoryRequirements` 取这张图像的内存需求。
2. 在满足 `memoryTypeBits` 的类型里挑第一个设备本地的，没有就取第一个可绑的。
3. 组 `VkImportMemoryWin32HandleInfoKHR`，句柄类型是 `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT`；`allocationSize` 取图像的内存需求，`pNext` 指向上面那个结构。
4. 调 `AllocateMemory` 完成导入。

真正的导入判定与 BO 的取得在 `panvk_AllocateMemory` 的 `VK_KHR_external_memory_win32` 分支。那里按页核对大小：`allocationSize` 大于共享分配按 4 KiB 取整后的值就拒绝，并写一行原因。细节见[显存与地址映射](../../device-memory/memory/README.md)（`VK-DEV-MEM`）。

### 并发与加锁

- IRQL 是 `PASSIVE_LEVEL`。
- 建链期间逐张建立，由调用线程串行。`CreateTexture2D`、`CreateQuery` 是 `ID3D11Device` 的方法，可以多线程调用，不取锁 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/overviews-direct3d-11-render-multi-thread-intro]`。
- 纹理与事件查询的所有权在 `wsi_win32_image`，随链的销毁放掉。放纹理（`wsi_win32_image_release_texture`）、放事件查询与放交换链都在上下文的锁里做：最后一个引用放掉时 D3D11 运行时可能要从即时上下文解除这些对象 `[推断]`，而其它链可能正在另一个线程上使用即时上下文。

## VK-WSI-HWP-FRAME 每帧呈现

### 触发条件

应用调 `vkQueuePresentKHR`，且这条链的 `dxgi11` 非空。

### 流程

`wsi_win32_queue_present_d3d11` 按下面的顺序做完一帧。

1. 被接管的退休窗口链没有 DXGI 交换链：图像置空闲，按链状态返回（状态不是错误时返回 `VK_ERROR_OUT_OF_DATE_KHR`），不访问 DXGI。
2. 在 CPU 上等这张图像的 Vulkan 栅栏。拷贝之前必须确认 Vulkan 侧已经写完这张图像；等不到返回 `VK_ERROR_DEVICE_LOST`。
3. 再调一次 `wsi_win32_wait_copy_done`，不限时（截止时刻传 `OS_TIMEOUT_INFINITE`）。取图像时已经等过一次，这是第二次保护；查询已完成时立即返回。设备已移除时把 `VK_ERROR_DEVICE_LOST` 记进链的状态、置图像空闲并返回。
4. 这条链带帧延迟等待对象（所有建成的合成链，建链退回不带标志的除外）时限速：等到未完成的帧少于最大延迟。限速在取后备缓冲之前，也就是两次取即时上下文的锁之前，见[呈现标识与等待](../present-wait/design.md)。
5. 链是窗口交换链时判一次独占：没有取得、或已被别人抢走时不调 `Present1`，图像放回空闲，这一帧返回 `VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT`。判定见[全屏独占](../fullscreen-exclusive/design.md)。
6. 用 `GetCurrentBackBufferIndex` 与 `GetBuffer` 取交换链的当前后备缓冲。失败时写一行原因、把链的状态记成 `VK_ERROR_OUT_OF_DATE_KHR` 并返回，此后取图像也返回这个状态。
7. 取即时上下文的锁，用 `CopyResource` 把这张图像的共享纹理拷进后备缓冲，随后放掉后备缓冲的引用。
8. 仍在同一次持锁里为这次拷贝插一个事件标记：每张图像在建链时建一个 `D3D11_QUERY_EVENT`，这里调 `End` 并把 `copy_pending` 置真，然后释放锁。
9. 视觉的当前内容不是这条链时，调 `SetContent` 与 `Commit` 换过去。新链建好之后第一次呈现时做这一步，避免窗口闪白。
10. 按呈现模式定同步间隔与撕裂标志。限流的链在呈现之前取这一帧的键；没有未完成帧时记下最近进展的时刻，停滞判定从这一帧入列开始算。
11. 再取一次即时上下文的锁：应用给了新的 HDR 元数据时先转交，再调 `Present1`；来源是 `FRAME_STATS` 时在同一次持锁里取这一帧的 `GetLastPresentCount`。转交见 [HDR 与 10 位交换链](../hdr/design.md)。
12. `Present1` 返回 `DXGI_ERROR_INVALID_CALL` 而链是窗口交换链时，再查一次全屏状态：为假则按丢失处理，并在私有上下文上 `ClearState` 加 `Flush`。
13. 把 `Present1` 的返回值转成 `VkResult`；是其它失败时写一行原因。
14. 链启用呈现等待或限流时入列与记账：成功的帧把标识、键与入列时刻压进呈现环，失败的帧退回键；限流的链在同一次持锁里退回一次呈现环，启用呈现等待、不限流的 `FRAME_STATS` 链把未完成的帧按已完成处理；广播条件变量。没开呈现等待的限流链只记账、不入列，呈现环一直为空。启用呈现等待的链这一帧没有键时不入列并写一行。
15. 转换结果是成功时，再查窗口客户区与链的尺寸，见[VK-WSI-HWP-SYNC](#VK-WSI-HWP-SYNC%20呈现模式与尺寸返回码)。
16. 硬错误（既不是成功也不是 `VK_SUBOPTIMAL_KHR` 或全屏独占丢失）记进链的状态，后两者只作为这一帧的结果返回。
17. 置这张图像空闲。

`VK_SUBOPTIMAL_KHR` 不能留在链上：链的状态不是 `VK_SUCCESS` 时取图像直接返回该状态，把 `VK_SUBOPTIMAL_KHR` 留在链上会让应用改一次窗口尺寸之后再取不到图像。

### 图像复用前等上一次拷贝完成

`CopyResource` 是异步的：`Present1` 交出去之后，D3D11 驱动还在读这张共享纹理。图像交回应用之前必须确认那次读已结束，否则应用的写入会与驱动的读重叠。

- 等待点在取图像：`wsi_win32_acquire_next_image` 取到图像之后、返回给应用之前调 `wsi_win32_wait_copy_done`。没拷贝过的图像 `copy_pending` 为假，函数自己跳过；软件路线的图像都是这种，硬件路线的图像在还没有呈现过时也是这种。
- 等法是等栅栏事件（栅栏可用时的正常路径）：`CopyResource` 之后紧接着在同一份上下文锁里 `ID3D11DeviceContext4::Signal` 链共用的 `ID3D11Fence`，值逐次加一；等待方用 `ID3D11Fence::SetEventOnCompletion` 把这一次的值登记到本图像的事件句柄上，`WaitForSingleObject` 等一次，等待期间不占 CPU。算完成的依据是 `ID3D11Fence::GetCompletedValue` 到了这一次的值，被事件叫醒之后也复查一次，事件上残留的一次置位只多走一轮。
- 每轮的处理由纯函数 `wsi_win32_copy_wait_fence_judge` 决定，输入是完成值到没到、`WaitForSingleObject` 的返回值、`ID3D11Device::GetDeviceRemovedReason` 的返回值（完成值到了时不查）、当前时刻与截止时刻：完成值到了 → 清 `copy_pending` 返回 `VK_SUCCESS`；设备已移除 → 写一行原因返回 `VK_ERROR_DEVICE_LOST`；`WAIT_FAILED` → 只少这一道保护，写一行原因按完成返回；未完成且到了截止时刻 → `VK_TIMEOUT`，`copy_pending` 保持为真；其余 → 继续等。
- 无法创建栅栏（Windows 10 1809 以前的设备，`ID3D11Device5` 或 `ID3D11DeviceContext4` 取不到、`CreateFence` 失败）时退回轮询事件查询：驱动在拷贝完成时把事件查询置位，`GetData` 不阻塞，返回 `S_FALSE` 表示未完成，每次 `GetData` 只在上下文的锁里调用一次。这一路的每轮处理由纯函数 `wsi_win32_copy_wait_judge` 决定，输入是 `GetData` 的返回值、`GetDeviceRemovedReason` 的返回值（`GetData` 返回 `S_OK` 时不查）、当前时刻与截止时刻。判定按下表的顺序取第一个命中的条件。

| 序 | 条件 | 处理 |
|---|---|---|
| 1 | `GetData` 返回 `S_OK` | 拷贝已完成：清 `copy_pending`，返回 `VK_SUCCESS` |
| 2 | `GetDeviceRemovedReason` 返回失败值 | 设备已移除：清 `copy_pending`，写一行原因，返回 `VK_ERROR_DEVICE_LOST` |
| 3 | `GetData` 返回 `DXGI_ERROR_DEVICE_REMOVED`、`DXGI_ERROR_DEVICE_HUNG`、`DXGI_ERROR_DEVICE_RESET` 或 `DXGI_ERROR_DRIVER_INTERNAL_ERROR` | 同第 2 行 |
| 4 | `GetData` 返回其它失败值 | 查询本身失败：清 `copy_pending`，写一行原因，按完成返回 `VK_SUCCESS`，只少这一道保护 |
| 5 | 未完成，当前时刻不早于截止时刻 | 写一行原因，返回 `VK_TIMEOUT`；`copy_pending` 保持为真，下次取到这张图像时再等 |
| 6 | 其它 | 继续等 |

- 错误码的取值见 `[SDK: winerror.h:59387、:59396、:59406、:59444]`。`GetDeviceRemovedReason` 在设备未移除时返回 `S_OK` `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-getdeviceremovedreason]`。
- 等待不按时长判设备丢失。拷贝与同一块 GPU 上其它上下文的作业排队执行。本项目的计算负载单次派发可达数百毫秒到约 2 s（开发板实测 565 ms 与约 2 s），排在这类派发之后的拷贝要等同样长的时间，这是正常排队。GPU 真挂死时，系统在节点 `TdrDelay`（缺省 2 s）内没有进展后做超时恢复并移除设备，见 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)，第 2、3 行随之命中，等待结束。
- 截止时刻：取图像时是应用传入的 `timeout` 换算出的绝对时刻，与等空闲图像共用；呈现时是 `OS_TIMEOUT_INFINITE`，不限时，与同一函数里等 Vulkan 栅栏的写法相同。
- 栅栏一路每一轮内核等待的时长由 `wsi_win32_copy_wait_fence_slice_ms` 决定：到截止时刻为止的剩余时间向上取整，最少 1 ms，上限 100 ms（与呈现等待一轮的上限相同）；不限时按上限等，这一段只用来复查设备移除；到点返回 0，不再等。截止时刻在取图像时由应用给，在呈现路径上是无限，所以一次呈现只有一轮等待：改成等栅栏事件之前按 250/500 µs 轮询 `GetData`，一次呈现几十次 `SetWaitableTimer` 加 `WaitForSingleObject`，开发板上每帧 CPU 2.899 ms、呈现调用平均 3.016 ms（判据小于 2 ms）。
- 退回轮询时每轮查询之间的等待由 `wsi_win32_copy_wait_sleep_us` 决定：已等待不到 2 ms 时等 250 µs，从 2 ms 起等 500 µs，任何时刻都不空转。等待用高精度可等待计时器（`CreateWaitableTimerExW` 加 `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`），不受系统计时器分辨率（缺省约 15.6 ms）影响 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-createwaitabletimerexw]`；计时器建不成时退回 `Sleep(1)`。板上 1080p 一次拷贝平均 1.129 ms、最大 5.95 ms （开发板实测）。拷贝写交换链后备缓冲，提交带 `WrittenPrimaries`，系统要等 dwm 放开这张缓冲才执行，最多约一帧：板上取图像平均等 14.3 ms。
- 已等待满 `WSI_WIN32_COPY_WAIT_SLOW_NS`（2 s，取 `TdrDelay` 的缺省值）而设备仍未移除时，这次等待写一行"仍在等待"，然后继续等。这一行用于排查呈现卡顿，不改变结果。每次等待的耗时与轮数另由 `wsi_win32_log_copy_wait_done` 计数：第 1、10 次与每 1000 次、以及一轮以上时写一行 `wsi: present: copy waited <微秒> us in <轮数> <fence event|event query poll> wait(s)`。
- 取图像时没有等到（`VK_TIMEOUT` 或 `VK_ERROR_DEVICE_LOST`）时，这张图像没有交给应用，`wsi_win32_acquire_next_image` 把它放回空闲。`timeout` 为 0 时把 `VK_TIMEOUT` 改成 `VK_NOT_READY`，这是 Vulkan 对 `vkAcquireNextImageKHR` 的规定。`VK_ERROR_DEVICE_LOST` 同时记进链的状态。
- 栅栏与事件句柄没建成（`CreateFence` 或 `CreateEventW` 失败）时退回上一段的轮询；查询也与事件句柄都没建成时只少这一道保护：呈现前的栅栏等待还在，画面不受影响；失败原因各写一行日志。

### 三个诊断开关

`MESA_VK_WSI_DEBUG` 里的 `frames`、`copysync` 与 `t450` 只改这一段的行为，缺省都不生效：三项的判断都在每帧路径的入口之后，缺省时这一段的调用与没有这三个开关时逐条相同。

`t450` 按调用记这一段每帧的耗时分布：等这张图像的 Vulkan 栅栏、等上一次拷贝、取后备缓冲、取即时上下文的锁、`CopyResource`、同步令牌、`SetContent` 加 `Commit`、HDR 元数据、`Present1`、帧记录那两次 DXGI 计数，各一段，另有一段是这一段的总时间；公共层另记两段（每帧开头的节流等待、把应用的信号量换成图像栅栏的那次零命令缓冲提交）。累加用固定格数的直方图（每格 50 微秒、覆盖 0 到 16 毫秒，最后一格是溢出格），每 600 帧与链销毁时各打一组 `X-T450 pres=<段名> at=<帧数|destroy|common> avg_us=… p50_us=… p99_us=… max_us=… n=…`。均值与最大值是精确值，p50 与 p99 按最近秩法报所在那一格的格下界（误差不超过一格），落在溢出格时报实测最大值。开关关着时这些读点一次钟都不取。取百分位的纯函数是 `wsi_win32_t450_add` / `_avg` / `_pct`（`wsi_common.h`），主机单测在 `src/panfrost/vulkan/tests/wsi_win32_t450_test.c`。

加这一项的原因：判据只看一个 `cpu_per_frame_ms`，这一个数超了看不出时间落在哪一段；`present_us` 只切得出 `Present1` 的份额，拷贝、同步令牌与那两次公共层动作都看不见。开这一项的回答方式是把探针的 `seg=present` 减去驱动器侧的 `total`，再减去公共层的两段，剩下的才是公共层的记账。

`frames` 在 `Present1` 之后写一行帧记录，并与上一帧的记录比一次帧序。记录下来的六项是：拷贝之前的 `GetCurrentBackBufferIndex`、合成交换链的缓冲数、`Present1` 的返回值、`GetLastPresentCount`、`GetFrameStatistics` 的三项与这一帧的时刻。后两项与 `Present1` 在同一次持锁里取，因此取到的都是调用之后的值。比对由纯函数 `wsi_win32_frame_order_judge`（`wsi_common.h`）做，判定次序与原因文字见 [reference.md](reference.md) 的"帧记录与帧序"。

加这一行的原因：这一段的正常与不正常在帧率、`present_*_ms` 与内核提交数上看不出来，只有把每帧的后备缓冲序号与两个呈现计数按次序排开，才能看出"dwm 与 WSI 看到的是不是同一串帧"。它每帧多取两次 DXGI 计数，所以与 `t450` 同开时量出来的门槛会偏高，定门槛的那几次只开 `t450`。

`copysync` 插在第 8 步（`End(copy_done)` 并释放即时上下文的锁）之后、第 9 步（`SetContent` 与 `Commit`）之前：对这张图像调一次 `wsi_win32_wait_copy_done`，等到这次 `CopyResource` 在 GPU 上完成再往下走。设备移除时按现有的处理把 `VK_ERROR_DEVICE_LOST` 记进链的状态、置图像空闲并返回。

- 等待不在即时上下文的锁里：`wsi_win32_wait_copy_done` 每轮只持锁查一次 `GetData`，让出与睡眠都在锁外。
- 它不是修法。交帧之后的同步按 DXGI 的约定由系统与驱动保证（应用 `Present1` 之后 GPU 先完成应用的渲染，dwm 在下一个垂直同步合成），因此这一段正常不需要在交帧之前等拷贝；开关的用途只是回答"dwm 是不是读到了没写完的后备缓冲"这一个问题，代价是每帧多一次 CPU 等待。查明之后若这一项能消除回退，修法在交帧或提交路径上，不在这里。
- 进程第一次生效时写一行，说明它做了什么。

### 并发与加锁

- IRQL 是 `PASSIVE_LEVEL`。
- `acquire_mutex` 只保护图像状态与空闲等待，拷贝与 `Present1` 在它外面执行，呈现线程不会让取图像线程跟着停。
- 锁的顺序：持上下文的锁时不取 `acquire_mutex`，也不调 Vulkan 的入口；持 `present_progress_mutex` 时不取上下文的锁。几把锁不嵌套。

### 即时上下文的锁

设备级的即时上下文只有一份（`wsi_win32.d3d11.ctx`），这个 WSI 设备上的所有交换链共用；全屏独占的窗口交换链换用各自私有的那一份。上下文收在 `struct wsi_win32_d3d11_ctx` 里：

| 字段 | 内容 |
|---|---|
| `device`、`context` | D3D11 设备与即时上下文 |
| `mutex` | 串行化即时上下文每次调用的锁 |
| `refs` | 原子引用计数。设备级那份由 WSI 持有一份，每条链建链时加一份，归零的那一次才放上下文、设备、销毁锁并释放结构本身 |
| `protected_mt` | 建设备时是否打开了 `ID3D11Multithread::SetMultithreadProtected`。为真时即时上下文自己串行化，调用与放对象都不取锁；现在的窗口交换链是这种 |
| `alloc` | 归零时释放结构本身用的分配器 |

`wsi_win32_ctx_lock` 与 `wsi_win32_ctx_unlock` 在 `protected_mt` 为真时不取锁。Vulkan 只要求同一条交换链的调用由应用做外部同步，不同窗口的交换链可以在不同线程上同时呈现与取图像。即时上下文不能被多个线程同时调用，`ID3D11Device` 的方法可以 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/overviews-direct3d-11-render-multi-thread-intro]`。因此共用的上下文由它自己的锁串行化下列九处调用。

| 序 | 调用 | 位置 | 持锁范围 |
|---|---|---|---|
| 1 | `CreateSwapChainForComposition` | `wsi_win32_create_composition_swapchain_once` | 单次调用 |
| 2 | 放带等待对象标志的合成交换链（退回不带标志时重建；带标志建链本身失败、已取到接口时也先放掉再重建） | `wsi_win32_create_composition_swapchain` | 单次调用 |
| 3 | `GetData` | `wsi_win32_wait_copy_done` | 每轮单次调用，轮询之间的让出与睡眠在锁外 |
| 4 | `GetFrameStatistics` | `wsi_win32_stats_read` | 单次调用；用 `mtx_trylock`，取不到时按没有新计数 |
| 5 | `CopyResource`、放后备缓冲、`End` | `wsi_win32_queue_present_d3d11` | 三个调用一次持锁 |
| 6 | 转交 HDR 元数据、`Present1`、`GetLastPresentCount` | 同上 | 一次持锁。`Present1` 在插入的命令里刷新即时上下文 `[推断]`，`SetHDRMetaData` 与取计数与它同一次 |
| 7 | 放合成交换链或窗口交换链 | `wsi_win32_swapchain_destroy` | 单次调用 |
| 8 | 放共享纹理 | `wsi_win32_image_release_texture` | 单次调用 |
| 9 | 放事件查询 | `wsi_win32_image_finish` | 单次调用 |

- 不在锁里等待拷贝完成。合成链都带帧延迟等待对象，每帧在取锁之前由 `wsi_win32_latency_throttle` 限住排队深度，`Present1` 在锁里只做一次不阻塞的入列。只有建链退回不带标志的链（等待对象建不出时）仍可能在锁里停留较久：呈现队列已满时 `Present1` 一直等到有空位，FIFO 下约一个垂直同步周期，其间其它链的拷贝与查询跟着等。`Present1` 不能移出锁外，否则会与其它链并发使用即时上下文。同进程两窗口的锁等待由开发板切片 `VK-WSI-HWP:twowin-lock` 量，见 [testing.md](testing.md)。
- `GetData` 不带 `D3D11_ASYNC_GETDATA_DONOTFLUSH`，即时上下文里积压的命令由它在锁里提交。
- `ClearState` 与 `Flush` 在窗口交换链释放、退休、取得、放掉全屏时调用。`Present1` 返回 `DXGI_ERROR_INVALID_CALL` 且复判为假时也调用（`wsi_win32_queue_present_d3d11`），这一次在 `ctx` 锁内。
- 释放窗口交换链时，放 DXGI 交换链在 `ctx` 锁内（`wsi_win32_swapchain_destroy`），其后的 `ClearState` 不取锁。取得（`wsi_AcquireFullScreenExclusiveModeEXT`）、放掉（`wsi_ReleaseFullScreenExclusiveModeEXT`）与退休（`wsi_win32_fse_retire_window_chain`）的 `ClearState` 同样不取这把锁，私有上下文靠 `ID3D11Multithread` 串行化。见[全屏独占](../fullscreen-exclusive/design.md)。
- 设备级建立与 `wsi_win32_finish_wsi` 建、放设备与即时上下文时没有交换链在用，不取这把锁。
- 窗口交换链的私有上下文打开了 `ID3D11Multithread` 保护，这九处调用在它上面都不取锁；串行化在 D3D11 运行时内部。
- 这把锁的正确性无法在主机上测试：主机单测不建 D3D11 设备。上板的验证方法见 [testing.md](testing.md) 的"开发板测试"第 8 步。

## VK-WSI-HWP-SYNC 呈现模式与尺寸返回码

### 触发条件

`Present1` 之前计算同步间隔，`Present1` 成功之后查尺寸。

### 流程

`wsi_win32_present_sync_for_mode` 把 Vulkan 呈现模式映射成 DXGI 的两档节奏。

| 呈现模式 | 同步间隔 | `DXGI_PRESENT_ALLOW_TEARING` | 交帧前等拷贝 | 理由 |
|---|---|---|---|---|
| `VK_PRESENT_MODE_FIFO_KHR` | 1 | 不传 | 否 | 每帧等一次垂直同步，不撕裂 |
| `VK_PRESENT_MODE_FIFO_RELAXED_KHR` | 1 | 不传 | 否 | "错过一次垂直同步就不等"在 DXGI 没有对应，按 FIFO 处理，优先不撕裂 |
| `VK_PRESENT_MODE_IMMEDIATE_KHR` | 0 | 交换链允许撕裂时才传 | 否 | 立刻交 |
| `VK_PRESENT_MODE_MAILBOX_KHR` | 0 | 不传 | 否 | "只留最新一帧"在 DXGI 没有对应，用间隔 0 近似：不等垂直同步、不撕裂 |
| `VK_PRESENT_MODE_FIFO_LATEST_READY_KHR` | 0 | 不传 | 是 | 间隔 0 在 flip 模型下是"有更新的帧排队时丢弃这一帧"，对应规范的"每个垂直同步把连续已就绪的请求出队、显示最后一个"；不撕裂时 dwm 在垂直同步时合成。等拷贝让 DXGI 看到的请求都已就绪 |
| 其它（含两种共享呈现模式） | 1 | 不传 | 否 | WSI 不把这几种报告给应用，遇到按 FIFO 处理 |

`FIFO_LATEST_READY` 的语义见 `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:4472]`；间隔 0 的丢弃行为见`[参考: ext-src/ms-dxgi-swapchain/nf-dxgi-idxgiswapchain-present.md:70]`（"Cancel the remaining time on the previously presented frame and discard this frame if a newer frame is queued"）。两者的差别只在"就绪"：DXGI 不看请求是否就绪，所以交帧之前等本帧的 D3D11 拷贝完成。等待与 `MESA_VK_WSI_DEBUG=copysync` 的诊断开关共用同一个等待点（`wsi_win32_queue_present_d3d11`），在即时上下文的锁外；代价是这一模式每帧多一次 CPU 等待（拷贝很短）。无上游后端实现：mesa 上游的 Win32 后端没有 `FIFO_LATEST_READY`，vkd3d-proton 把它看作 FIFO 与 MAILBOX 的混合且不在垂直同步边界阻塞（`[参考: ext-src/vkd3d-proton/libs/vkd3d/swapchain.c:56]`）。

撕裂要两处同时打开：建链时置 `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING` 标志，呈现时传 `DXGI_PRESENT_ALLOW_TEARING` 标志。只在呈现这一处设置时 `Present1` 返回 `DXGI_ERROR_INVALID_CALL` `[SDK: dxgi.h:289、:1791]`。本项目的合成交换链建链时 `Flags` 不带 `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`（至多带帧延迟等待对象标志），因此调用点传"不允许撕裂"，呈现标志永远是 0。

呈现模式取自 `chain->base.present_mode`，也就是建链时 `VkSwapchainCreateInfoKHR::presentMode` 的值；调用点不另加条件。

`wsi_win32_present_result_for_hr` 把 `Present1` 的返回值映射成 `VkResult`。

| 返回值 | `VkResult` |
|---|---|
| `S_OK` | `VK_SUCCESS` |
| `DXGI_STATUS_OCCLUDED`（`0x087A0001`） | `VK_SUCCESS`，窗口被遮挡，这一帧视为已交出 |
| `DXGI_ERROR_DEVICE_REMOVED` | `VK_ERROR_DEVICE_LOST` |
| `DXGI_ERROR_DEVICE_RESET` | `VK_ERROR_DEVICE_LOST` |
| `E_OUTOFMEMORY` | `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| 其它失败 | `VK_ERROR_OUT_OF_HOST_MEMORY` |
| 其它非失败状态 | `VK_SUCCESS` |

上表的取值见 `[SDK: winerror.h:59282、:59351、:59387、:59406、:30435]`。

`wsi_win32_present_extent_result` 按窗口客户区与链的尺寸定返回码。

| 情形 | 返回码 | 理由 |
|---|---|---|
| 客户区与链的宽高都相同 | `VK_SUCCESS` | 尺寸没变 |
| 客户区宽或高不同 | `VK_SUBOPTIMAL_KHR` | 后备缓冲按建链尺寸建，dwm 把画面拉伸上屏，链还能用；返回这个码让应用重建 |
| 客户区的宽或高是 0（最小化） | `VK_SUCCESS` | 没有画面要上屏；返回 `VK_SUBOPTIMAL_KHR` 会让应用每帧重建交换链 |
| `GetClientRect` 失败（窗口已销毁） | `VK_ERROR_OUT_OF_DATE_KHR` | 这条链再用也没有意义 |

取客户区在 `wsi_win32_present_extent` 里做，尺寸不同时写一行日志。硬错误优先：`Present1` 已经返回设备移除或显存不足时不再看尺寸。

### 并发与加锁

三个判定都是纯函数，没有锁。`wsi_win32_present_extent` 只调 `GetClientRect`，在呈现线程上执行。

## VK-WSI-HWP-LOG 日志与原因计数

### 触发条件

选路完成时写一行；每帧路径上出问题时写一行。

### 流程

选路与退回各写一行到进程的标准错误：设备级一行、链级退回一行。同一原因只写第一次，之后只计数。

- 计数是进程级的一份，按原因分，不按对象分。设备级已经写过一条原因之后，链级的同原因退回只加到同一个计数上。
- 第 10 次与 100 的倍数次再写一行，并附带累计次数。
- 计数没有清零的地方，随进程退出消失。
- 原因文字用英文：程序输出经 ssh 传回时中文会乱码。

每帧路径上有四类问题与改尺寸各写一行，写法相同：同一个原因第一次写全，第 10 次与 100 的倍数次再写。

行的格式、全部原因文字与字段含义见[reference.md](reference.md)。

### 并发与加锁

- IRQL 是 `PASSIVE_LEVEL`。
- 计数是函数内的静态变量，写入不加锁。多个线程同时命中同一个原因时，次数可能重复 `[推断]`；这个计数只用于避免刷屏，不影响判定。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 交换链图像与 D3D11 设备共享，由 DXGI 合成交换链交给 dwm | 状态是合成交换链与 NT 共享句柄两个底座都已在板上验证。因此这条路线只增加一次 GPU 拷贝，没有 CPU 拷贝，且不依赖 dwm 之后的显示路径 | 把 dozen 的 DXGI 路径改成配 D3D11 设备；由 Vulkan 驱动直接调 D3DKMT 的呈现接口；在 B 之上再加 Presentation API；只减少软件路线的一次拷贝 | （开发板实测） |
| 设备级建立推迟到第一次建交换链，并先用四项预判 | 状态是驱动在 `wsi_device_init` 返回后才挂接导入回调，在其中判定时回调永远是空的；判之前建好又销毁的 D3D11 设备还触发了 GPU 内核驱动的页表问题。因此改为第一次建链时判定，先预判、不过就不建设备 | 在 `wsi_win32_init_wsi` 里建立与判定；在 `vkEnumeratePhysicalDevices` 时建立 | （开发板实测） |
| 图像复用保护用 `D3D11_QUERY_EVENT`，轮询不设时长上限，只按设备移除判丢失 | 状态是 `CopyResource` 异步，`Present1` 之后驱动还在读共享纹理；拷贝与长时间的计算派发排队执行，等数秒是正常的，而 GPU 真挂死时系统做超时恢复并移除设备。因此在取图像之后轮询事件，按 `GetDeviceRemovedReason` 判丢失，取图像按应用的 `timeout` 返回 `VK_TIMEOUT` | 每次呈现都等垂直同步；用 CPU 阻塞式 `GetData`；固定 100 ms 上限后按设备丢失返回（把正常排队报成设备丢失） | （开发板实测） |
| 即时上下文用 WSI 自己的锁串行化 | 状态是所有交换链共用一个即时上下文，多个窗口可以在不同线程上同时呈现。因此每次调用即时上下文都取它自己的锁，只覆盖单次调用。全屏独占的窗口链改用私有的上下文并打开 `SetMultithreadProtected`：切换全屏要等窗口的消息线程，不能与别的链共用一个锁 | 让全部上下文都在 D3D11 运行时内部串行化（持锁范围无法在本项目的代码与文档中写明）；等拷贝的整段持锁 | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/overviews-direct3d-11-render-multi-thread-intro]` |
| 零拷贝的两种变体暂不做 | 状态是合成交换链的后备缓冲取不到共享句柄，`GetSharedHandle` 与 `CreateSharedHandle` 都返回 `0x80070057` `[SDK: winerror.h:30444]`。因此直接导入后备缓冲与 Presentation API 两条都要等这个能力 | 先做零拷贝再定路线 | （开发板实测） |
| 导入失败的每一步先放掉刚建的共享纹理 | 状态是建纹理之后的任一步失败时这张图像还没有计入 `base.image_count`，链的销毁不会遍历它。因此在失败返回前放掉纹理，避免每次失败建链时遗漏一张（1080p 约 8 MB） | 由链的销毁统一释放；遗漏的纹理在进程退出时随设备释放 | （开发板实测） |

## 术语

术语见[术语表](../../../project/glossary.md)（`PRJ-GLO`）。
