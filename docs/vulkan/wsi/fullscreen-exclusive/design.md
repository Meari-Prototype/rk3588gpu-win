# 全屏独占的设计

本文件写独占有哪一种、建哪一种链、私有上下文的原因、锁的边界、取得与丢失的判定、旧链到新链的接管，以及独占对软件路线画面的影响。

## 概述

独占只用在一个取值上：`VK_FULL_SCREEN_EXCLUSIVE_APPLICATION_CONTROLLED_EXT`。这一类链是窗口交换链（`CreateSwapChainForHwnd`、`FLIP_DISCARD`、不带 `ALLOW_MODE_SWITCH`），由应用经 Vulkan 入口进出独占。`DEFAULT`、`ALLOWED`、`DISALLOWED` 仍建合成交换链，盖满屏幕的窗口由系统做独立翻转，效果相同而没有切换的黑屏。

| 链的种类 | 建链入口 | 呈现 | 能否进独占 |
|---|---|---|---|
| `COMPOSITION` | `CreateSwapChainForComposition` | 合成交换链经 DirectComposition 交给 dwm | 不能，DXGI 拒绝 |
| `WINDOW` | `CreateSwapChainForHwnd` | 窗口交换链直接交给 DXGI 上屏 | 能，应用控制 |

链的种类建链时定下，记在链上（`fse_kind`），之后不再变。呈现入口按种类分支：合成链走 DirectComposition 的视觉，窗口交换链没有视觉，画面直接上屏。

全屏独占的实现在上游 mesa 无参考：上游 Win32 后端没有这部分代码。做法按 Vulkan 规范与 DXGI 文档设计：切换之前清掉后备缓冲的引用、切换之后调 `ResizeBuffers`、建链之后关闭窗口关联、全屏状态下不得释放交换链、全屏下的 `Present1` 会等窗口的消息线程（`[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:3092]`、`[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-setfullscreenstate]`、`[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-resizebuffers]`、`[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgifactory-makewindowassociation]`）。

依赖 [硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）：每帧的共享纹理与 `CopyResource` 两个种类共用，两种链的呈现都走 `wsi_win32_queue_present_d3d11`。依赖 mesa 公共层的两个第 2 版查询入口的接线。原因：独占链只是换了一种 DXGI 交换链与一份私有的即时上下文，画面通道不变。

## VK-WSI-FSE-CAPS 能力与建链种类

### 触发条件

- 能力项在 `vkGetPhysicalDeviceSurfaceCapabilities2KHR` 的 `VkSurfaceCapabilitiesFullScreenExclusiveEXT` 链上报告，每次查询时现取。
- 选链的种类在 `wsi_win32_surface_create_swapchain` 的入口，每次建链时判。

### 流程

能力由四个条件都成立才为真（`wsi_win32_fse_supported`）：

| 条件 | 取法 |
|---|---|
| 硬件呈现路线可用 | 与格式查询同一判定（设备级建立做过时取选路结果，否则按预判） |
| 当前在用户会话里 | 进程会话号大于 0 |
| 找到一个显示器 | 取 `VkSurfaceFullScreenExclusiveWin32InfoEXT::hmonitor`；缺这个结构时取 `MonitorFromWindow(MONITOR_DEFAULTTONEAREST)` |
| 这个显示器属于本适配器的输出 | 按物理设备报的 LUID 找 DXGI 适配器，枚举它的输出，找 `DXGI_OUTPUT_DESC.Monitor` 等于这个显示器的那个 |

前三项不成立时不再枚举输出。能力不因独占增加，只报这一项。

选链的次序固定（`wsi_win32_fse_kind`）：

1. 取值不是 `APPLICATION_CONTROLLED`（含越界的值）：合成交换链。
2. 硬件路线不可用，或应用的显示器找不到：建链失败 `VK_ERROR_INITIALIZATION_FAILED`。
3. 图像尺寸与显示器矩形的宽高不同：同一个失败码。
4. 其余：窗口交换链。

缺 `VkSurfaceFullScreenExclusiveWin32InfoEXT` 时，调用方先用窗口所在的显示器补上，因此 `has_win32_info` 不改变结论。规范要求应用提供这个结构，缺了也不崩溃。

失败时写一行原因：`fullScreenExclusive` 的取值、`hw_ok`、`output_found`、图像尺寸、显示器矩形宽高与显示器句柄。

### 并发与加锁

- 能力与选链的判定是纯函数，没有锁。
- 枚举输出在 `color_mutex` 里，与格式查询共用格式查询的那个 DXGI 工厂。

## VK-WSI-FSE-CHAIN 窗口交换链与私有上下文

### 触发条件

选链结果是窗口交换链时，在 `wsi_win32_create_chain` 里建。新建与接管两种。

### 流程

私有上下文的原因：`SetFullscreenState` 与 `ResizeBuffers` 会等窗口的消息线程。设备级那份即时上下文由全部交换链共用，在一次全屏切换里阻塞它，其它链的拷贝与查询会跟着停；而窗口线程若正在等这把锁，两方互相等待。因此每条窗口交换链建一份私有的 D3D11 设备与即时上下文，打开 `ID3D11Multithread::SetMultithreadProtected`，串行化在 D3D11 运行时内部。

新建（不接管）的步骤：

1. 按 LUID 找适配器，建私有的 D3D11 设备与即时上下文。设备是 WARP 时失败：软件渲染不该进独占全屏。
2. 查询 `ID3D11Multithread`，调 `SetMultithreadProtected(TRUE)`。取不到这个接口或设置失败时建链失败：这是独占链的前提，没有它就没有可用的锁。
3. 填 `DXGI_SWAP_CHAIN_DESC1`：格式取格式表里这一行，缓冲数 `MAX2(minImageCount, 2)`（flip 模型至少要 2 个），`FLIP_DISCARD`、`DXGI_USAGE_RENDER_TARGET_OUTPUT`、`DXGI_SCALING_STRETCH`、`Flags` 0、`DXGI_ALPHA_MODE_UNSPECIFIED`（窗口交换链的 alpha 模式必须是不指定）。
4. 调 `CreateSwapChainForHwnd`，把结果查询成 `IDXGISwapChain3`。`DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT` 不带：这个标志在全屏下不受支持。
5. 行 3、4 的格式按合成链同一做法设置色彩空间：先 `CheckColorSpaceSupport` 只记日志，再 `SetColorSpace1`，失败时建链失败。
6. 用交换链的 `GetParent` 取工厂，调 `MakeWindowAssociation(hwnd, NO_WINDOW_CHANGES | NO_ALT_ENTER)`。独占只由 Vulkan 入口控制，DXGI 自己响应 Alt+Enter 会绕过它，应用就不知道独占已经丢失。
7. 一帧完成的来源记 `FRAME_STATS`：窗口交换链没有等待对象，按 DXGI 帧统计判完成，由 DXGI 限速。

建链之前，表面上若还挂着 DirectComposition 的视觉，先解除绑定：视觉的内容盖住窗口链的画面时，截图看到的是旧链的画面。

任一步失败都返回 `VK_ERROR_INITIALIZATION_FAILED` 并写一行失败的那一步与返回码。窗口交换链不退回软件路线：软件路线进不了独占，退回之后应用控制的全屏也没有了。

同一窗口同时只能有一条翻转模型交换链。表面记着当前的窗口交换链（`window_swapchain`）：

- 已有窗口链、没有给 `oldSwapchain`：返回 `VK_ERROR_NATIVE_WINDOW_IN_USE_KHR`。
- 已有窗口链、`oldSwapchain` 不是那一条：同一个返回码。
- 旧链确实持有独占、同一表面、新旧都是窗口链：接管，见下一节。
- 其余：让旧链退休（退出独占、放掉 DXGI 交换链、`ClearState` 加 `Flush`），再建一条新的。旧链的取图像与呈现此后按 `VK_ERROR_OUT_OF_DATE_KHR` 返回。

`ClearState` 加 `Flush` 是翻转模型交换链释放之后的强制销毁：DXGI 文档写明放掉一条翻转模型链之后，必须在同一窗口再建链之前强制销毁，否则下次建链失败。释放放在前面，`Flush` 把延迟销毁推完。

### 并发与加锁

- 建链的调用线程上逐张建立，不取额外的锁。
- 私有上下文的 `protected_mt` 为真，`wsi_win32_ctx_lock` 与 `unlock` 不取锁。

## VK-WSI-FSE-MODE 取得、放掉与丢失

### 触发条件

- 取得：应用调 `vkAcquireFullScreenExclusiveModeEXT`。
- 放掉：应用调 `vkReleaseFullScreenExclusiveModeEXT`。
- 丢失：呈现前判定为假，或 `Present1` 返回 `DXGI_ERROR_INVALID_CALL` 之后复判为假。

### 流程

取得只对 `COMPOSITION` 以外的窗口链有效，按下面的次序判：

| 序 | 条件 | 结果 |
|---|---|---|
| 1 | 链不是窗口交换链 | `VK_ERROR_INITIALIZATION_FAILED` |
| 2 | 链已退休，或没有 DXGI 交换链 | `VK_ERROR_INITIALIZATION_FAILED` |
| 3 | 窗口已经不存在 | `VK_ERROR_SURFACE_LOST_KHR` |
| 4 | 链状态是设备丢失 | `VK_ERROR_INITIALIZATION_FAILED` |
| 5 | 链已经持有独占 | `VK_SUCCESS`，不再切换（规范把重复取得列为有效用法错误） |
| 6 | 应用的显示器在本适配器上没有输出 | `VK_ERROR_INITIALIZATION_FAILED` |

之后在链自己的 `fse_mutex` 里：

1. 在私有上下文上调 `ClearState`：切换之前保证后备缓冲没有直接被引用的地方，否则 `ResizeBuffers` 返回 `DXGI_ERROR_INVALID_CALL`。
2. 调 `SetFullscreenState(TRUE, output)`。返回 `S_OK` 或 `DXGI_STATUS_MODE_CHANGE_IN_PROGRESS`（`0x087A0008`，成功类状态码）时立刻把 `fse_acquired` 置真：DXGI 已经进入或正在进入全屏，标志要与实际状态一致，后面的步骤失败也必须在销毁与放掉时能退出全屏。
3. 返回 `S_OK` 时才调 `ResizeBuffers`：切换还在进行时后备缓冲尚未换成显示器尺寸，这时呈现会失败（开发板实测切换后不调 `ResizeBuffers` 时 `Present1` 返回 `0x887A0001`）。
4. 结果由 `wsi_win32_fse_acquire_result` 定：两步都是 `S_OK` 才算成功；设备移除、复位、挂起时返回 `VK_ERROR_INITIALIZATION_FAILED` 并要求链状态记 `VK_ERROR_DEVICE_LOST`（这个入口的错误码里没有设备丢失）；`E_OUTOFMEMORY` 返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`；其余失败返回 `VK_ERROR_INITIALIZATION_FAILED`。设备丢失优先于内存不足：设备已经不在，内存错误没有意义。
5. 整体失败而 DXGI 已经进入或正在进入全屏时，回滚一次 `SetFullscreenState(FALSE)`。回滚成功才清标志；回滚失败保留为真，让放掉与销毁还能再退一次。

放掉只对窗口链有效：窗口已经不在时返回 `VK_ERROR_SURFACE_LOST_KHR`；链没有持有独占时只写一行并返回成功。之后同样在 `fse_mutex` 里：

1. `ClearState`，调 `SetFullscreenState(FALSE, NULL)`，再调 `ResizeBuffers`（回到窗口尺寸、格式与缓冲数）。
2. 只有第一步返回 `S_OK` 才清 `fse_acquired`。第二步失败而第一步成功时标志也清掉：已经退出全屏，只是后备缓冲没换回窗口尺寸，下一次取得会再调一次。
3. 第一步失败时保留标志并写一行：窗口最小化、被遮挡或别的程序在前台时 DXGI 返回 `NOT_CURRENTLY_AVAILABLE`，这时全屏并没有退出。
4. 返回值：窗口在时 `VK_SUCCESS`，其余失败只写日志。规范给这个入口列的错误码里没有 `VK_ERROR_INITIALIZATION_FAILED`，失败返回它会让应用无从处理。

呈现前的判定（`wsi_win32_fse_present_check`）在取后备缓冲之前做，合成链总是放行：

1. 没有取得独占：不呈现，这一帧返回 `VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT`。
2. 已取得而 `GetFullscreenState` 为假：独占被别人抢走了，同样不呈现，并清掉链上的"已取得"，应用可以再取得。
3. 查询本身失败：按仍持有处理，仍然呈现，写一行原因。开发板实测另一个窗口取得前台时 `GetFullscreenState` 立即为假、`Present1` 返回 `0x887A0001`；查询失败时宁可多呈现一帧也不错杀独占。

`VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT` 只作为这一帧的结果，不记链状态：应用再取得独占之后，取图像不应因这一帧的丢失而失败。

判定通过之后、`Present1` 之前丢掉独占的一瞬：`Present1` 返回 `DXGI_ERROR_INVALID_CALL`。这时再查一次 `GetFullscreenState`，为假则按丢失处理（同样的返回码，不记链状态），并在私有上下文上 `ClearState` 加 `Flush`，避免这一帧的拷贝留到下一次 `ResizeBuffers` 之后。

### 并发与加锁

- 取得、放掉、摧毁前的退出各只持这条链自己的 `fse_mutex`，不持任何跨链的锁。`SetFullscreenState` 与 `ResizeBuffers` 都要等窗口的消息线程，持跨链的锁会拖住别的链。
- 呈现前的判定与 `Present1` 在呈现线程上，不持 `fse_mutex`。
- 日志在放锁之后写：拼日志要查前台窗口与键盘焦点，不能在锁里做。

## VK-WSI-FSE-TAKE 接管与销毁

### 触发条件

新建的窗口链的 `oldSwapchain` 是同一表面的当前窗口链、且旧链确实持有独占时接管。链被接管或退休时，销毁要跳过已移走的对象。

### 流程

接管的步骤：

1. 在旧链的 `fse_mutex` 与 `present_progress_mutex` 里把 `dxgi11` 与 `ctx` 移到新链，`fse_acquired` 转给新链，旧链记 `fse_retired`、状态记 `VK_ERROR_OUT_OF_DATE_KHR`。呈现线程可能在读帧统计，等待线程可能正在判定，两把锁都要。
2. 在移过来的交换链上调 `ResizeBuffers`，换成新链的尺寸、格式与缓冲数。
3. 新链已经持有独占，应用不用再调 `vkAcquireFullScreenExclusiveModeEXT`。规范写旧链有独占时先放掉、新链自动取得，接管同时满足这一条与"同一窗口只能有一条翻转模型链"。

退休的步骤：退出全屏、放掉 DXGI 交换链、`ClearState` 加 `Flush`，在链上记 `fse_retired` 并把 `status` 置 `VK_ERROR_OUT_OF_DATE_KHR`（`wsi_win32_fse_retire_window_chain`）。被接管的退休链没有 DXGI 交换链，这几步按空跳过；它的交换链图像仍在销毁时按 `ID3D11Device` 的方法放掉。表面上的 `window_swapchain` 由调用方置空（`wsi_win32_surface_create_swapchain`）；`current_swapchain` 由解绑（`wsi_win32_surface_unbind_dcomp`）与销毁（`wsi_win32_swapchain_destroy`）清。

销毁的顺序：

1. 窗口链且还有 DXGI 交换链时，在 `fse_mutex` 里读一次 `GetFullscreenState`。为真则调 `SetFullscreenState(FALSE)`：DXGI 文档写明全屏状态下不得释放交换链。查询失败时按可能还在全屏处理，退出一次（窗口状态下这一步返回 `S_OK`，没有副作用）。退出成功才清标志；失败保留标志并写一行。
2. 逐张放交换链图像与它们的共享纹理、事件查询。
3. 放 DXGI 交换链；窗口链之后再 `ClearState` 加 `Flush`。
4. 关帧延迟等待对象的句柄，销毁锁与条件变量，最后放掉这条链那份即时上下文的引用。

销毁只读 `GetFullscreenState` 的实际读数，不只依赖 `fse_acquired`：取得的两步之一失败时 DXGI 可能已经进了全屏而标志为假，反过来标志为真时 DXGI 也可能已经退出。

### 独占对软件路线画面的影响

DXGI 文档写明，一个窗口建过翻转模型的交换链之后，运行库忽略其它 bitblt 模型与 GDI 的内容更新。因此同一个窗口曾经建过窗口交换链、之后改用软件路线时，画到窗口 DC 的内容可能不出现在屏幕上。合成的视觉被解绑、窗口交换链被释放之后，窗口的重定向表面仍由 dwm 合成，这一条不会因为释放而恢复。需要软件路线的画面时，窗口不要建过窗口交换链。

### 并发与加锁

- 接管在旧链的两把锁里改它的状态与指针，顺序是先 `fse_mutex` 后 `present_progress_mutex`。
- 退休同样按这个顺序取旧链的两把锁。
- 销毁在链已经不再被应用使用时执行，各把锁按上面的顺序短暂持有。

## VK-WSI-FSE-LOG 日志

### 触发条件

选链、建链失败、取得、回滚、放掉、丢失、接管、销毁各写一行。

### 流程

计数按原因分键：建链的四条失败原因各一个键，取得与放掉的每一步各一个键，丢失的三种情形各一个键。同一原因只写第一次、第 10 次与 100 的倍数次。每行的字段是链地址、原因、步骤、窗口、显示器、`HRESULT`、`VkResult` 与补充的细节；取得与放掉的行另写两步的返回码与窗口是否前台、有无键盘焦点。格式与原因表见 [reference.md](reference.md)。

### 并发与加锁

计数是文件级的静态数组，写入不加锁。这个计数只用于避免日志被重复行占满。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只有 `APPLICATION_CONTROLLED` 建窗口交换链，其余取值仍用合成交换链 | 状态是盖满屏幕的窗口由系统做独立翻转，效果相同而没有切换的黑屏；规范对 `ALLOWED` 只写 "may use"。因此只有应用控制的一种进出独占 | `ALLOWED` 也自动进独占 | `[推断]` |
| 独占链用 `FLIP_DISCARD`、不带 `ALLOW_MODE_SWITCH` | 状态是开发板实测 `FLIP_DISCARD` 窗口链 `SetFullscreenState(TRUE)` 成功，每帧整幅 `CopyResource`，不需要保留上一帧；规范写明换显示模式是应用的责任。因此按这两项建链 | `FLIP_SEQUENTIAL`；带 `ALLOW_MODE_SWITCH` | `[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/nf-dxgi1_2-idxgifactory2-createswapchainforhwnd]` |
| 每条独占链一份私有的 D3D11 设备与即时上下文 | 状态是全屏切换与全屏下的 `Present1` 会向窗口发消息，在全部链共用的即时上下文锁内做会与窗口线程互相等待。因此私有上下文打开 `ID3D11Multithread` 保护，切换不等别的链 | 共用一份设备，切换时不持锁（即时上下文会被并发使用） | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3darticles/direct3d-10-graphics-programming-guide/dxgi]` |
| 全屏切换与 `ResizeBuffers` 只持链自己的 `fse_mutex` | 状态是这两步都要等窗口的消息线程，持任何跨链的锁都会拖住别的链的呈现。因此切换的锁只用这条链自己的 | 持 `context_mutex` 或 `acquire_mutex` 做切换 | `[推断]` |
| 建链之后关闭窗口关联的 `ALT_ENTER` 与窗口变化 | 状态是 DXGI 自己响应 Alt+Enter 会绕过应用的 Vulkan 入口，应用就不知道独占已经丢失。因此在交换链的工厂上调 `MakeWindowAssociation` | 不调；让 DXGI 处理 Alt+Enter | `[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgifactory-makewindowassociation]` |
| 新链用 `oldSwapchain` 接管旧链的独占 | 状态是同一窗口同时只能有一条翻转模型交换链，规范写旧链有独占时新链自动取得。因此把 DXGI 交换链与私有上下文移给新链，再 `ResizeBuffers` | 先放掉旧链再建新链（同一窗口上两条链的交接期无法避免）；等应用自己再调取得 | `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:5946]` |
