# 硬件呈现的测试

本文件写硬件路线的主机单测、板上检查清单与验证记录。

## 单元测试

选路与每帧路径的判定都是纯函数，主机上不需要 D3D11 设备与窗口就能传入各种输入。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `wsi_win32_route` | 预判、建立计划、完整判定、原因枚举与步骤表 | `meson test -C <构建目录> wsi_win32_route -v` |
| `wsi_win32_present` | 呈现模式到同步间隔、客户区尺寸到返回码、`Present1` 返回值到 `VkResult`、帧序核对（后备缓冲序号、呈现次数、帧统计）与两行诊断日志的配套 | `meson test -C <构建目录> wsi_win32_present -v` |
| `wsi_win32_copy_wait` | 等拷贝完成：栅栏事件一路的判定与每轮等待时长，退回轮询一路的每轮处理（完成、继续等、超时、设备丢失、查询失败）与让出方式 | `meson test -C <构建目录> wsi_win32_copy_wait -v` |

三个程序在 `src/panfrost/vulkan/tests/` 下，只在 x86_64 主机上注册；在 `src/panfrost/vulkan/tests/meson.build` 里登记。ARM64 上只做交叉编译，不运行单测。加 `-v` 才看得到程序自己输出的 `all checks passed`。

同一个构建目录里另有三个组的测试，覆盖格式与色彩空间、呈现标识与等待、全屏独占的判定。改到 `wsi_common_win32.cpp` 的建链与呈现路径时一并运行，覆盖内容与命令见 [HDR 与 10 位交换链的测试](../hdr/testing.md)、[呈现标识与等待的测试](../present-wait/testing.md)与[全屏独占的测试](../fullscreen-exclusive/testing.md)。dozen 的 DXGI 路线同样按帧统计判一帧完成（`wsi_win32_create_chain` 给它置 `FRAME_STATS`），只在启用呈现等待时取统计。

`wsi_win32_route` 覆盖的输入：

- 强制软件路线；会话 0；会话号 -1；没报告 LUID；没有挂接导入回调。
- 建 DXGI 工厂失败与按 LUID 找不到适配器；建 DirectComposition 设备失败；建 D3D11 设备失败；WARP。
- 建合成交换链失败（含会话 0 的 `0x887a0022` 与会话 1 的 `0x80070057`）；建 DirectComposition 目标失败；建共享纹理失败；取 NT 句柄失败；导入失败的两种返回码。
- 全部成功；两条顺序用例，用来确认排在前面的条件命中后后面的失败不再报告。
- 每个原因枚举都有一条原因文字；建立计划按原因枚举逐值输入一遍，含越界的 `WSI_WIN32_REASON_COUNT`。
- 板上原文三条按原样作为输入：会话 1 的导入回调为空、会话 0、会话 1 的强制软件路线 （开发板实测）。
- 返回码取 SDK 的真常量：`HRESULT` 取 Win32 文档的值，`VkResult` 取 `vulkan_core.h` 的枚举。

`wsi_win32_present` 覆盖的输入：

- `VkPresentModeKHR` 的每个取值，另加 `VK_PRESENT_MODE_MAX_ENUM_KHR`；交换链允许撕裂与不允许撕裂两种输入各传入一遍。
- 客户区与链尺寸：尺寸相同、只有宽不同、只有高不同、两边都不同、客户区 0×0、只有一边是 0、取客户区失败。真实输入取板上的两次运行：按 1920×1080 建链而客户区是 1920×1061，以及 256×256 的窗口 （开发板实测）。
- `Present1` 的返回值：`S_OK`、`DXGI_STATUS_OCCLUDED`、`DXGI_ERROR_DEVICE_REMOVED`、`DXGI_ERROR_DEVICE_RESET`、`E_OUTOFMEMORY`，以及 `DXGI_ERROR_INVALID_CALL`。
- 帧序核对：缓冲数 2 与 3 各一组，后备缓冲序号 0→1→0→1 与 0→1→2→0 正常、0→0 与 1→1 跳号、3 个缓冲时 0→2 跳号；上一帧 `Present1` 返回设备移除与遮挡状态之后的一帧；缓冲数由 2 变 3 的一帧；`GetLastPresentCount` 前进 1、前进 2、取不到；帧统计 `PresentCount` 5→5 与 5→4；第一帧；另按开发板实测的 900 帧、2 张图像（`vkswap` 三次运行都是 `2 images`）逐帧喂一遍。两行诊断日志的配套另喂：每个判定值一条原因文字、两两不同；原因计数只在第 1、10 次与 100 的倍数次写。

`wsi_win32_copy_wait` 覆盖的输入：

- `GetData` 的返回值：`S_OK`、`S_FALSE`、`DXGI_ERROR_DEVICE_REMOVED`、`DXGI_ERROR_DEVICE_HUNG`、`DXGI_ERROR_DEVICE_RESET`、`DXGI_ERROR_DRIVER_INTERNAL_ERROR`、`E_INVALIDARG`，以及一个未定义的正值。
- `GetDeviceRemovedReason` 的返回值：`S_OK`、上述四个设备移除类错误码与 `DXGI_ERROR_INVALID_CALL`，以及一个未定义的失败值。
- 已等待的时间取开发板实测值：1080p 一次拷贝平均 1.129 ms、最大 5.95 ms；计算派发 565 ms 与约 2 s（2.023 s 时系统进入超时恢复）。另加 100 ms + 1 ns 与 60 s：100 ms + 1 ns 位于 100 ms 边界之外 1 ns，核对等待没有 100 ms 这类固定上限；60 s 核对很长的等待同样不判超时。设备正常、不限时时这些时长都判继续等。
- 应用的截止时刻：之前、恰好到达、之后，以及 `timeout` 为 0；设备已移除时优先判设备丢失。
- 栅栏事件一路（正常路径）：`GetCompletedValue` 到没到这一次拷贝的值、`WaitForSingleObject` 的三个返回值、同一批设备移除返回值与时刻，判定同轮询一路的口径；每轮内核等待的时长取剩余时间 1 ns、1.129 ms、14.275 ms、恰好 100 ms、100 ms + 1 ns、565 ms，以及到点与过点（返回 0，不再等）。
- 轮询那一路（无法创建栅栏时的退路）的让出方式：已等待不到 2 ms 时 250 µs、从 2 ms 起 500 µs，边界两侧各测一次，任何时刻都不返回 0。

同一个仓库里另有三组测试覆盖导入侧，板上出现过的数值作为输入：

| 组名 | 覆盖内容 |
|---|---|
| `panvk_ext_mem_win32` | `allocationSize` 与共享分配按页比较：1920×1061 的 8151040 对 8148480 通过；多 1 字节、多 1 页、1920×1080 装进 1920×1061 的分配都拒绝 |
| `pan_wddm_kmod_share_open` | 1920×1061 的纹理导入后 BO 是 0x7C6000 字节；放 BO 只关一次打开句柄，不调用 GPU 地址的入口 |
| `pan_wddm_kmod_va_resv` | 按板上 vkswap 的映射序列重放：不预留时在 0xFFF1C000 失败，与板上相同；预留后 D3D11 设备的映射全在 1 GiB 以下。假的 VidMm 按板上实测的释放规则判释放：预留里的卸载不调用释放，那一段仍是预留 |

## 开发板测试

前提：驱动包已安装，窗口在第一个口的桌面上；需要呈现的步骤在会话 1 里执行。

1. 在会话 1 运行交换链测试程序，共 1800 帧。

   ```
   vkswap -show -frames 1800 -size 1920x1080
   ```

   结果：`RESULT pass exit=0`，`STATS` 行里 `d3d11=yes dcomp=yes`。

2. 查输出里设备级那一行。

   结果：`wsi: device: present path d3d11, reason: none, step result 0x00000000, session 1 (this reason 1 times)`，出现在 `vkCreateSwapchainKHR` 的位置。

3. 查导入成功的一行，并确认没有 `vkAllocateMemory import rejected`，也没有 `wsi: swapchain: present path software`。

   结果：有一行 `MESA: info: OpenResourceFromNtHandle: imported <宽>x<高> pitch <行距> size <字节数> format 87 (...)`。这一行只在第 1、10 次与 100 的倍数次写，交换链有几张图像就导入几次。

4. 设 `MESA_VK_WSI_DEBUG=sw` 再运行一次，确认退回软件路线仍通过。

   结果：`wsi: device: present path software, reason: MESA_VK_WSI_DEBUG=sw forces the software path`，`STATS` 行里 `d3d11=no dcomp=no`，`RESULT pass exit=0`。

5. 查退出阶段的内核与 umd 日志。

   结果：没有 `Assertion failed`、没有 `D3DKMTMapGpuVirtualAddress failed`、没有 `D3DKMTFreeGpuVirtualAddress failed`。

6. 在会话 0 运行两次缓冲的共享纹理互操作程序。

   ```
   vkinterop
   ```

   结果：五项测试全部 `PASS`，`RESULT` 行的 `exit=0`，`tiling=linear`。

7. 看 `STATS` 行的帧率与每帧 CPU 时间。

   结果：帧率接近显示器刷新率（FIFO 按同步间隔 1 交帧），每帧 CPU 时间明显低于软件路线。

8. 多窗口并发呈现与长时间计算同时进行。在会话 1 同时启动两个 `vkcube` 窗口（两个进程），运行 60 秒；其间运行一次 `llama-bench -p 512 -n 0`。`vkcube` 画面是缓慢旋转的立方体，不闪烁。

   结果：两个 `vkcube` 都没有以 `VK_ERROR_DEVICE_LOST` 退出；标准错误里没有 `the D3D11 device is removed`；内核日志没有引擎复位与页错误。可以出现 `still pending, waiting until it completes or the device is removed`，表示拷贝排在计算派发之后，属于正常排队。

   同一进程内多条交换链在不同线程上同时呈现才会并发使用同一个即时上下文。两个 `vkcube` 进程各有自己的 WSI 设备，只验证长时间排队不再被报成设备丢失；锁本身要用一个进程内两个窗口、两个线程各自呈现的程序验证，运行数分钟，判据是没有崩溃、没有设备丢失，D3D11 调试层打开时没有线程冲突的报告。本包的 `vkswap -twowin` 是这个程序：两个并排窗口、两条线程各呈现自己的链，画面是固定深灰背景加一个 48×48 慢速平移灰块（`docs/testing/board/graphics-probes/README.md` 的 `-twowin` 一行）。上板跑 `mesa\tests\out\arm64\vkswap.exe -twowin -frames 18000`（60 Hz 上约 5 分钟），末行 `RESULT twowin windows=2 threads=2 frames=18000 failures=0 exit=0`，另看内核日志没有 `VK_ERROR_DEVICE_LOST` 与页错误。锁里的等待另有切片 `twowin-lock`：驱动包里的 `vkswap -twowin -images 4 -frames 1800` 打开 `MESA_VK_WSI_DEBUG=t450`，判两条链 `pres=lock` 一段的 p99，见下一节。

## 开发板判据

判据文件是 [board-checks.psd1](board-checks.psd1)。上一节的八步落在 `path`、`interop`、`concurrency`、`twowin-lock` 与 `cts-wsi` 五个切片里，`resize` 判窗口改尺寸之后呈现的返回码：

| 切片 | 判什么 | 判据 |
|---|---|---|
| `path` | 第 1～5 与第 7 步：硬件路线 1800 帧、强制软件路线一遍 | 硬件路线：设备级选路行 `present path d3d11, reason: none`；导入行 `OpenResourceFromNtHandle: imported …`；没有 `vkAllocateMemory import rejected`，没有链级退回软件路线；`RESULT pass exit=0`；`STATS` 的 `mode=FIFO`、`d3d11=yes dcomp=yes`；帧率不低于 55，每帧 CPU 时间小于 2 ms。软件路线：设备级选路行以 `MESA_VK_WSI_DEBUG=sw` 为原因；`STATS` 的 `d3d11=no dcomp=no`；`RESULT pass exit=0`；每帧 CPU 时间不低于硬件路线那一条 `STATS` 的 `cpu_per_frame_ms` 加 0.5 ms（两行各由该步的 Capture 取成切片级变量，判据 `sw.cpu` 判差值，不再写硬编码下限）。两遍都没有 `Assertion failed` 与两个 `D3DKMT` 地址入口的失败行，内核日志没有 E 行、页错误与超时恢复 |
| `interop` | 第 6 步：会话 0 的共享纹理互操作 | 五条 `TEST … PASS`；末行 `RESULT pass=5 fail=0 exit=0 … tiling=linear`；内核日志干净 |
| `concurrency` | 第 8 步：多窗口并发呈现 | 两个 `vkswap -show` 都 `RESULT pass exit=0`；都没有 `VK_ERROR_DEVICE_LOST`；都没有 `the D3D11 device is removed`；内核日志没有引擎复位与页错误 |
| `twowin-lock` | 第 8 步末段的同进程两窗口两线程：会话 1 里 `vkswap -twowin -images 4 -frames 1800`，打开 `MESA_VK_WSI_DEBUG=t450`，量共用即时上下文的锁等待 | 末行 `RESULT twowin windows=2 threads=2 frames=1800 failures=0 exit=0`；设备级选路行 `present path d3d11, reason: none` 恰好一行，没有链级退回软件路线；没有 `rebuilding the composition swapchain without the frame latency waitable object`（两条链都带等待对象建成）与 `the throttle released frames after 2 s without progress`；两条链销毁时各一行 `X-T450 pres=lock at=destroy`（少于两行判失败），每行的 `p99_us` 不超过 2000（暂定，见下面的说明）；`pres=lock` 与 `pres=present1` 两段的分布只记录；没有 `Assertion failed` 与两个 `D3DKMT` 地址入口的失败行；内核日志干净 |
| `cts-wsi` | 注册表写的会话 1 的 WSI 一致性测试，整组在盖板下运行 | 盖板在 CTS 开始之前已在屏上（`COVER-SHOWN cts-wsi`），CTS 结束之后才撤去（`COVER-REMOVED cts-wsi`）；CTS 的 `dEQP-VK.wsi.win32.swapchain.*` 整组没有 `Fail`、`Crash`、`Timeout`、`ResourceError`、`InternalError` 与 `DeviceLost`；`render.10swapchains`、`render.2swapchains2`、`render.device_group` 与 `private_data.min_image_count`、`private_data.image_format`、`private_data.composite_alpha` 都是 `Pass`；组证据里有一条交换链的 `present path d3d11, reason: none`，证明这一遍走的是硬件路线；运行器退出码 0；内核日志干净 |
| `resize` | 窗口改尺寸之后的呈现：会话 1 里 `vkswap -show -frames 600 -size 600x400` 走硬件路线，窗口出现 3 s 后由同一步的 pwsh 经 `SetWindowPos` 把窗口宽高各缩 64 像素一次 | 驱动写一行 `wsi: present: the window client area is <客户区>, the swapchain is <链>, returning VK_SUBOPTIMAL_KHR (this reason 1 times)`，客户区取改尺寸之后读回的值，链取 `vkswap` 打出的 `currentExtent`；设备级选路行 `present path d3d11, reason: none`；`vkswap` 照常跑完，`RESULT pass exit=0`、退出码 0；没有 `Assertion failed` 与两个 `D3DKMT` 地址入口的失败行；内核日志干净 |

- 第 2 步的设备级那一行，判据 `hw.route` 只判存在与原因（`present path d3d11, reason: none`, `session 1`）；`vkswap` 的 `step()`（`mesa/tests/vkswap/vkswap.c`）会打印所调用的 API 名，API 位置另看输出里的步骤行，出现时机的判法见 README 排障一节。
- 第 7 步的两个门槛都有板上出处：帧率取验证记录里 1920x1080@60 的 59.87 与 59.89 帧/秒，门槛 55 是刷新率低 10% 以内；每帧 CPU 时间的软件路线判据改成相对比较（`sw.cpu`：`{sw_cpu} - {hw_cpu} >= 0.5`，两条读数由 `path` 切片里 `hw`、`sw` 两步的 Capture 从各自的 `STATS` 行取 `cpu_per_frame_ms`）：硬件路线仍旧取验证记录里 0.530 与 1.250 ms、门槛 2 ms；软件的相对门槛取自开发板实测——同包 `path/sw` 3.273 ms（fps 146.86），硬件路线用分段计时探针测过三次 1.806、1.762、2.179 ms（极差 0.417 ms），差值 1.094 ms，门槛 0.5 ms 留出 0.594 ms 余量。硬编码"不小于 5 ms"的旧写法会在软件路径被提速到 4.176 ms 与 4.601 ms 时判红；相对判据判的是"软件读回的 CPU 开销还在场"，读回退化时两条路线的差会缩到噪声以内。
- 第 8 步的 `vkcube` 不在开发板上，按验证记录的做法用两个并发的 `vkswap -show -frames 3600 -size 640x480` 代替，两个窗口约 140 秒。第 8 步里写的 `llama-bench` 与模型不在驱动包里，本切片不跑长时间计算；要复现排队时的 `still pending` 一行，需在同一时段另行运行。
- 第 8 步末段的两窗口两线程锁验证由 `twowin-lock` 切片做：`concurrency` 切片用两个进程各跑一条链，各有自己的 D3D11 设备，不共用这把锁；同一进程内两窗口两线程才共用设备级那一份即时上下文。`-images 4` 让应用能领先 4 帧，先碰到 DXGI 的 3 帧上限：图像数不超过 3 时取图像先等这张图像上一次的拷贝，节奏先卡在取图像上，不限流的链 `Present1` 未必在锁里阻塞。每帧两次取锁的等待都记在 t450 的 `lock` 一段（直方图每格 50 µs、覆盖 0～16 ms，落进溢出格时 p99 报实测最大值）。合成链都带帧延迟等待对象、在取锁之前限流之后，锁里只剩不阻塞的单次调用，门槛 2000 µs 取 60 Hz 刷新周期的八分之一；改前 `Present1` 可能在锁里阻塞约一个刷新周期，另一个窗口的 p99 预计接近 16 ms。门槛与 `Seconds = 100` 都是第一次上板之前的估计，按改前、改后两组读数重定。手动长跑 `vkswap -twowin -frames 18000` 仍按上一节第 8 步做。
- 会话 1 的 WSI 一致性测试无人值守运行。步骤先在主屏开驱动包根目录 `paint-screen.ps1 -Screen primary -Color 202020 -ReadyFile <文件>` 的静止深灰全屏置顶盖板（第一次显示就是深灰），等它写出就绪文件（最多 30 秒）才运行 CTS；CTS 结束、残留的 `deqp-vk` 进程结束之后停 1 秒再撤盖板。盖板显示不出来时不运行 CTS（`CTS-WSI-COVER-FAIL` 一行写原因），盖板在 CTS 结束之前自己退出时写 `COVER-ENDED-EARLY`，两种情形都判失败。盖板的脚本、参数、就绪信号与撤法同[应用验证的盖板](../../../video/testing/apps/design.md)；那边运行器在会话 0，经一次性交互计划任务把盖板转进会话 1，这一步本身在会话 1，直接以 `Start-Process -NoNewWindow` 起盖板，不另出控制台窗口。
- 盖板下用例的语义不变，判据不放宽。CTS 源码取 VK-GL-CTS 的标签 `vulkan-cts-1.4.4.2`（与板上产物同一提交）：win32 的用例窗口以 `WS_CLIPCHILDREN | WS_POPUP` 建、不带 `WS_VISIBLE` [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/platform/win32/tcuWin32Window.cpp:64-65]，只有 `setVisible` 与 `setMinimized` 调 `ShowWindow` [参考: VK-GL-CTS vulkan-cts-1.4.4.2/framework/platform/win32/tcuWin32Window.cpp:95-99,125-129]，而 `vktWsiSwapchainTests.cpp` 整份不调用 `setVisible`、`setForeground`、`setMinimized`，所以这 52 条的窗口始终隐藏、不在前台，也没有全屏独占；调这两个接口的全屏独占与 maintenance1 两组 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/wsi/vktWsiFullScreenExclusiveTests.cpp:317-322] [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/wsi/vktWsiMaintenance1Tests.cpp:349-352] 不在本组。win32 的链尺寸取 `currentExtent` [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/framework/vulkan/vkWsiUtil.cpp:120-123] [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/wsi/vktWsiSwapchainTests.cpp:1164-1165]，本项目的 Mesa 在 `wsi_common_win32.cpp` 的 `wsi_win32_surface_get_capabilities` 里按 `GetClientRect` 报它，与 Z 序和遮挡无关；`modify.resize` 在 win32 上不生成 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/wsi/vktWsiSwapchainTests.cpp:2764]。隐藏或被遮住的窗口呈现时 DXGI 回 `DXGI_STATUS_OCCLUDED`，Mesa 的 `wsi_win32_present_result_for_hr`（`wsi_common.h`）按成功返回；Mesa 的 WSI 不调 `ShowWindow`、`SetWindowPos`。
- 屏上的变化：步骤经常驻代理在会话 1 运行时，代理的控制台以 `-WindowStyle Hidden` 隐藏（`tools/board/lc/lc-agent-run.ps1` 的 `ensure`），步骤、盖板与 `run-deqp-vk.ps1` 共用它，`deqp-vk.exe` 以 `CreateNoWindow` 起，屏上只有盖板出现与撤去两次，相隔一分钟以上。代理不在、退回计划任务时，步骤开头另有一个深色、没有文字的控制台窗口；它不是置顶窗口，盖板在它出现 1 秒以后才起、盖在它上面，撤盖板 2 秒后它随步骤结束消失。任意 1 秒内至多 1 次变化，按 `slow` 记，不用 `-AllowFast`。
- 时长预算 `Seconds = 180` 是估计：会话 0 的整组实测 71.6 秒（其中 `simulate_oom.min_image_count` 47.4 秒），会话 1 的七条 `render` 用例按 60 Hz 的 FIFO 节拍约多 29 秒，另加 `deqp-vk` 启动与运行器约 10 秒、盖板开关约 10 秒、内核日志约 10 秒，合计约 130 秒；第一次上板后按实测改写。
- 用例范围与期望取自[桌面会话中的显示 › 会话 0 的一致性测试](../session-display/testing.md)；会话 0 的同一组此前是 52 条里 `Pass` 45、`NotSupported` 7，六条失败用例已在会话 0 通过，本次在会话 1 的硬件路线下复跑。CTS 产物事先放到开发板 `C:\cts` 下，找不到时切片记 `SKIP`（先查产物，再开盖板）。

- `path`、`concurrency`、`twowin-lock` 与 `resize` 的 `vkswap` 画面是固定深灰背景加一个 48×48 的灰块慢速平移（见[图形测试程序 › 可见模式的画面](../../../testing/board/graphics-probes/README.md#可见模式的画面)），`resize` 的窗口中途缩小一次；`interop` 不建窗口；这几片都无人值守。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.805 | 探针 `d3d11probe -presentcaps`：会话 0 建合成交换链返回 `0x887a0022`；会话 1 建成，后备缓冲取共享句柄返回 `0x80070057`；1080p 的 GPU 拷贝 20 次平均 1.129 ms、最大 5.950 ms，读回一致 |
| 2026-10-25 | — | x64 主机单测 45 项通过、0 失败，含 `wsi_win32_route`、`wsi_win32_present` 与上表三组导入侧测试 |
| 2026-10-25 | 0.0.1025.1357 | 会话 1 的设备级选路判成"驱动不导入共享纹理"，硬件路线没有启用；判之前建过又销毁的 D3D11 设备引出内核页表问题，`vkCreateDevice` 返回 `VK_ERROR_DEVICE_LOST` |
| 2026-10-25 | 0.0.1025.1357 | 强制软件路线通过：85.45 帧/秒，每帧 CPU 9.010 ms |
| 2026-10-25 | 0.0.1025.1456 | 会话 0 的 `vkinterop` 导入 256×256 共享纹理，5 项全过，`tiling=linear` |
| 2026-10-25 | 0.0.1025.1456 | 会话 1 的 `vkswap`：设备级采用 D3D11 路线；交换链图像导入被拒（`allocationSize` 大于共享分配），链级退回软件路线；录第一帧时命令流池的映射冲突，返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY` |
| 2026-10-25 | 0.0.1025.1552 | 预留成功；硬件路线 59.39 帧/秒、每帧 CPU 1.250 ms、呈现平均 16.240 ms，`d3d11=yes dcomp=yes`；拆除时释放命令流池返回 `0xC000000D`，断言中止 |
| 2026-10-25 | 0.0.1025.1552 | 会话 0 的 `vkinterop` 5 项全过；之后释放 `0xFFF60000` 返回 `0xC000000D`，断言中止 |
| 2026-10-25 | — | 会话 0 的实验程序查明 VidMm 的释放只接受块的起点；预留里的映射改为按 NoAccess 重新映射来解除，那一段仍属预留 |
| 2026-10-25 | 0.0.1025.1635 | 会话 0 的 `vkinterop` 退出码 0：释放预留里的映射不再断言中止 |
| 2026-10-25 | 0.0.1025.1732 | 会话 1 的 `vkswap` 硬件路线 1800 帧：59.87 帧/秒、每帧 CPU 0.530 ms、呈现平均 16.123 ms，`d3d11=yes dcomp=yes`，退出码 0；强制软件路线 83.23 帧/秒、每帧 CPU 9.688 ms，退出码 0 |
| 2026-11-14 | — | x64 主机单测 `wsi_win32_copy_wait` 通过；开发板测试第 8 步未运行 |
| 2026-11-25 | 30.0.1125.1350 | 回归满足：`vkswap -show -frames 1800 -size 1920x1080` `fps=59.89 present_avg_ms=16.054 d3d11=yes dcomp=yes`；`MESA_VK_WSI_DEBUG=sw` 通过；`wgltri` 各项 `PASS`；开发板上没有 `vkcube`，以两个并发 `vkswap -show` 窗口（各 3600 帧）代替，没有设备丢失与页错误；内核日志 E 行 0、故障 0。`d3d11probe -wsicaps -t 180000` `RESULT pass=3 fail=0`。各次运行标准错误里的 `ID3D12DeviceFactory::CreateDevice failed`（`dzn_device.c`）来自系统另装的 Microsoft Dozen ICD，不是本驱动 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-WSI-HWP[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

本模块自己的代码是 `wsi_common.h`、`wsi_common_win32.cpp` 与 `panvk_wsi.c`，三者本项目都改过。`d3d10umd` 的合成交换链交帧归 D3D 用户态驱动的模块；公共层的 `wsi_common.c` 是公共文件、其它 WSI 微模块也改它（本项目在其中有提交），写进 `源码` 行会让别的模块的改动牵连本模块、把本模块的上板读数判旧，两者都不写进 `源码` 行。判据文件的 `Paths` 另把 `wsi_common.c` 与 `wsi_common_win32_pwait.h` 列进来了：前者建交换链图像、调导入回调；后者是呈现等待（`VK-WSI-PWAIT`）的纯函数头，定合成链的限流，改它会改变每帧路径在取锁之前的限速。两者改动时都要重跑本模块的切片。

主机单测 `wsi_win32_route`、`wsi_win32_present` 与 `wsi_win32_copy_wait` 在 mesa 的 d12 x64 构建目录里运行：`meson test -C <构建目录> wsi_win32_route wsi_win32_present wsi_win32_copy_wait -v`。本表暂不列 `L2` 行，主机单测的覆盖写在上面“单元测试”一节。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/vulkan/wsi/wsi_common.h`、`mesa:src/vulkan/wsi/wsi_common_win32.cpp`、`mesa:src/panfrost/vulkan/panvk_wsi.c` | — |
| `path` | 切片 | `VK-WSI-HWP:path` | — |
| `interop` | 切片 | `VK-WSI-HWP:interop` | — |
| `concurrency` | 切片 | `VK-WSI-HWP:concurrency` | — |
| `twowin` | 切片 | `VK-WSI-HWP:twowin-lock` | — |
| `cts` | 切片 | `VK-WSI-HWP:cts-wsi` | — |
| `resize` | 切片 | `VK-WSI-HWP:resize` | — |
