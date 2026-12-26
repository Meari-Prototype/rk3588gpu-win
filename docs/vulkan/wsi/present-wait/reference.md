# 呈现标识与等待的参考

本文件写接口、扩展与能力、日志行与原因表、开发板读数。

## 接口

| 接口 | 参数与返回值 | 说明 |
|---|---|---|
| `vkWaitForPresentKHR` | 交换链、`presentId`、`timeout`（纳秒） | 等到这个标识完成，或超时返回 `VK_TIMEOUT`；规范允许其它线程同时使用这条链 |
| `vkWaitForPresent2KHR` | 上面三项，另加 `pPresentWait2Info` | 与一代共用同一个实现；二代的结构不解析 |
| `vkQueuePresentKHR` | `VkPresentIdKHR` 或 `VkPresentId2KHR` 在 `pNext` 链上 | 公共层解析，把标识传到本模块的呈现入口 |

一代与二代的结构共用一个编号空间：同一条链上非 0 的标识必须大于此前给过的值，0 表示没有标识。

`timeout` 为 `UINT64_MAX` 时不溢出，按不限时处理。应用等一个比自己已经呈现过的标识小的值时立即成功；等一个还没有入列的标识时，等到截止时刻或停滞放行。

## 扩展与能力

| 项 | 取值 | 条件 |
|---|---|---|
| 设备扩展 `VK_KHR_present_id` | 报告 | 只在 Windows |
| 设备扩展 `VK_KHR_present_wait` | 报告 | 只在 Windows |
| 设备扩展 `VK_KHR_present_id2`、`VK_KHR_present_wait2` | 报告 | 各平台 |
| 特性 `presentId`、`presentWait` | 真 | 只在 Windows |
| 特性 `presentId2`、`presentWait2` | 真 | 各平台 |
| `VkSurfaceCapabilitiesPresentId2KHR::presentId2Supported` | 真 | 与设备扩展 `KHR_present_id2` 同一判定 |
| `VkSurfaceCapabilitiesPresentWait2KHR::presentWait2Supported` | 真 | 与设备扩展 `KHR_present_wait2` 同一判定 |

扩展依赖实例扩展 `VK_KHR_get_surface_capabilities2`，本驱动在两个平台上都报告它。二代的四个报告项由设备级与表面级取同一判定，不会出现扩展报告而能力项为假的情况。

## DXGI 的取值

| 名称 | 取值 | 用在 |
|---|---|---|
| `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT` | 64 | 硬件路线所有合成链的建链参数（与是否启用呈现等待无关；等待对象建不出时退回 0） |
| `DXGI_ERROR_FRAME_STATISTICS_DISJOINT` | `0x887A000B` | `GetFrameStatistics` 的返回值；不算失败，只让这一次没有新计数 |
| `DXGI_STATUS_OCCLUDED` | `0x087A0001` | `Present1` 视为已交出，按成功记账 |

标志的取值见 `[SDK: shared/dxgi.h:284]`，错误码见 `[SDK: shared/winerror.h:59425]`。

## 开发板读数

读数取自 60 Hz 输出上的探针程序，合成链与窗口链都用 3 个缓冲；方法见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）的 `-wsicaps` 一节。

### 帧延迟等待对象

| # | 读数 |
|---|---|
| L1 | 建链后信号量为 1；`SetMaximumFrameLatency(N)` 再加 `N-1`（`N` 为 1、3、16 时加 0、2、15） |
| L2 | 不等待地呈现 100 次，置位总数恰好 100（`N=1`、3、16 的合成链与 `N=1` 的窗口链四组）；中途最多积压 38 次置位没有取，也没有丢 |
| L3 | 带这个标志时 `Present1` 不限速：60 帧在 31～160 ms 内全部返回，其后 600 ms 才置位 36～37 次 |
| L4 | `SyncInterval` 为 0 的 20 次呈现也置位 20 次（被替代的帧同样置位） |
| L5 | 窗口最小化、隐藏、视觉与链解绑时，10 次呈现各等到 10 次，超时 0，多余 0 |

等待时间：复制模式下窗口可见 60 帧，合成链超时 0、平均 14.8 ms，窗口链 15.9 ms；最小化与被盖住各 20 帧同样超时 0；扩展模式下在第二台屏上可见 60 帧，合成链 14.9 ms、窗口链 16.5 ms。

### 帧统计

| # | 读数 |
|---|---|
| F3 | `PresentCount` 与 `GetLastPresentCount` 是同一计数。第一次 `GetFrameStatistics` 返回 `0x887A000B`，第二帧起成功，落后 1～5 帧。停止呈现 100 ms 后最后一帧仍不计（`PresentCount` 89、最后 90），靠时间要 357～482 ms；每帧轮询 1 ms 等 20 帧有 10 帧在 400 ms 内等不到；改用 `DwmFlush` 60 帧全等到，平均 32.8 ms。窗口在扩展的第二台屏且 HDR 打开时，`DwmFlush` 60 帧有 56 帧等不到，`PresentCount` 停住，并混入两个屏的刷新计数 |
| F4 | 窗口最小化、被另一窗口完全遮挡时 `Present1` 都返回 `S_OK`（没有 `OCCLUDED`）；`PresentCount` 停住：各 20 帧里 19 帧在 400 ms 内等不到，`DwmFlush` 无用 |
| F6 | `FLIP_DISCARD` 窗口交换链在独占下，轮询 1 ms 的 20 帧全等不到；`DwmFlush` 20 帧全等到，平均 32 ms。另一窗口取得前台时 `GetFullscreenState` 立即为假，`Present1` 返回 `0x887A0001` |

## 日志行

日志写在进程的标准错误，原因文字用英文。格式：

```
wsi: present: swapchain <链地址> present wait: <原因文字>, <步骤>; presented <次数>, retired <次数>, target present id <标识>, window <状态>, count <次数>, result 0x<返回码> (this reason <次数> times)
```

| 字段 | 含义 |
|---|---|
| 链地址 | 交换链对象的地址 |
| 原因文字 | 见下表 |
| 步骤 | 这一行在做什么，例如 `the wait returns`、`the next frame is presented`、`latency signal` |
| presented、retired | 当时两个计数的值，单位是帧 |
| target present id | 等待方要等的标识；与这个原因无关时写 0 |
| window | `normal`、`minimized or empty client area` 或 `destroyed` |
| count | 与这个原因有关的次数，例如放弃的帧数、取到的置位次数、多余置位次数 |
| result | 那一步的返回码，没有返回码时写 0 |
| this reason N times | 这条原因在本进程里累计出现的次数 |

| 原因文字 | 出现条件 | `count` 的含义 |
|---|---|---|
| `no present progress for 2 s, treating the outstanding frames as complete` | 等待线程按停滞放行返回成功 | 当时未完成的帧数 |
| `the throttle released frames after 2 s without progress` | 限速环节停滞放行 | 放弃的帧数 |
| `a signal arrived with no outstanding frame` | 没有未完成帧时取到置位（迟到或停滞之后到达） | 多余置位的次数 |
| `rebuilding the composition swapchain without the frame latency waitable object` | 建链时取 `IDXGISwapChain2`、设最大延迟或取句柄失败，改为不带标志重建；或带标志建链本身失败（步骤写那一次失败的一步与返回码）、不带标志建成。不带标志也建不成时不写这一行 | 最大延迟 `N` |
| `draining the initial frame latency waitable object signals` | 建链时取尽的次数与 `N` 不同 | 取到的次数 |
| `WaitForSingleObject on the frame latency waitable object failed, treating the round as no progress` | 等句柄返回 `WAIT_FAILED` | 0 |
| `GetFrameStatistics did not give a present count, treating the round as no new count` | `GetFrameStatistics` 返回其它失败（`DISJOINT` 不写这一行） | 0 |
`result` 对第 4～7 条是那一步的 `HRESULT`；其余三条写 0。

在没有开启呈现等待的链上调等待入口（一代没有打开 `presentWait` 特性，或二代建链没带 `VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR`）时另写一行，格式不同：

```
wsi: present: swapchain <链地址> present wait: swapchain created without present wait (presentWait feature off and no VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR), completion is not tracked; <结局>; target present id <标识>, timeout <纳秒> ns (this reason <次数> times on this swapchain)
```

次数按每条链计：每条链第 1、10 次与 100 的倍数次写，其余只计数。这种链的呈现路径不登记完成，返回值与判定不变，`<结局>` 按这一次的入参写三种之一：

| 结局 | 条件 |
|---|---|
| `present id 0 counts as complete, the wait returns VK_SUCCESS at once` | 目标标识为 0 |
| `the timeout sets no deadline, the wait returns only when the window is destroyed or the swapchain fails` | 超时不限时（例如 `UINT64_MAX`） |
| `the wait returns VK_TIMEOUT at its deadline` | 其余 |
