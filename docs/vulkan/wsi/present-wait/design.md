# 呈现标识与等待的设计

本文件写一帧完成的三种来源、呈现环与延迟记账、限速、单取者规则、停滞判定与等待的判定次序。

## 概述

状态都挂在交换链上，判定函数在 `wsi_common_win32_pwait.h` 里。

| 字段 | 内容 |
|---|---|
| `pwait_source` | 一帧完成的依据，建链时定下：`LATENCY`、`FRAME_STATS`、`IMMEDIATE` |
| `present_progress_mutex`、`present_progress_cond` | 保护下面各项的一把锁与一个条件变量；等待线程与呈现线程都在这上面等 |
| `pulling` | 是否有一个线程正在取帧延迟等待对象的置位 |
| `latency` | 四个 32 位计数：最大延迟 `n`、呈现计数 `presented`、置位计数 `retired`、多余置位 `spurious` |
| `ring` | 容量 16 的呈现环，把呈现标识映射到链内的键 |
| `completed`、`last_pushed`、`last_progress_ns` | 已完成的最大标识、入列过的最大标识、最近一次进展的时刻 |
| `stats_count`、`stats_count_valid` | `FRAME_STATS` 来源最近读到的 `PresentCount` |
| `latency_event` | 帧延迟等待对象的句柄，建链时取、销毁时关 |
| `latency_throttle` | 这条链是否限流：带帧延迟等待对象的合成链为真，建链时由 `wsi_win32_comp_pacing_for` 定下，之后只读、不加锁 |

三种来源：

| 来源 | 用在 | 一帧完成的依据 |
|---|---|---|
| `LATENCY` | 启用呈现等待、带帧延迟等待对象的合成链 | 第 n 次置位到来，第 n 次成功的 `Present1` 完成 |
| `FRAME_STATS` | 启用呈现等待的独占链、没开呈现等待的合成链、退回不带标志的合成链，以及 dozen 的 DXGI 路线（只在启用等待时取统计） | `PresentCount` 到达这一帧的 `GetLastPresentCount`（没开呈现等待的链不登记完成） |
| `IMMEDIATE` | 软件路线 | 呈现返回 |

合成链的限流与来源分开，建链时由 `wsi_win32_comp_pacing_for(present_wait, waitable_ok)` 一次定下（`waitable_ok` 指带标志建链、取 `IDXGISwapChain2`、设最大延迟、取句柄四步都成功）：

| 启用呈现等待 | 等待对象建成 | 限流（`latency_throttle`） | 来源 |
|---|---|---|---|
| 是 | 是 | 是 | `LATENCY` |
| 否 | 是 | 是 | `FRAME_STATS` |
| 是 | 否 | 否 | `FRAME_STATS` |
| 否 | 否 | 否 | `FRAME_STATS` |

没开呈现等待的限流链只做延迟记账，不往呈现环里压标识，`completed` 与 `last_pushed` 恒为 0；等待入口在这种链上判定第 4 条（目标尚未入列）先命中，停滞那一条轮不到，结局见 `wsi_win32_pwait_off_outcome`。限流的目的是让 `Present1` 不在共用即时上下文的锁里阻塞：不带标志的链在 DXGI 呈现队列满时 `Present1` 要在锁里等一个刷新周期，同一设备上其它链的拷贝与查询跟着等。

依赖 [硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）：链上的字段由该模块的建链与每帧呈现路径填写，本模块只提供判定与状态。依赖 mesa 公共层：`present_wait_enabled`、时间线信号量与 `VkPresentIdKHR` 的解析都在那里。原因：公共层在呈现前的提交里把时间线的值推到 `present_id`，等待入口先等这个信号量，再按本模块的判定循环。

## VK-WSI-PWAIT-RING 呈现环与键

### 触发条件

呈现成功且这一帧带非 0 的标识时入列一次；等待线程与取置位的线程在每次进展时退回一次。

### 流程

键是链内的 32 位呈现计数，会回绕；呈现标识是 64 位，只增不减。环把标识映射到键。

1. `wsi_win32_pwait_key_reached` 按 `(int32_t)(done - want) >= 0` 判到达：两个计数相差不到 2^31 时这个差值就是先后关系，相差更远的取值只能来自回绕，按回绕后的先后判仍然正确。
2. 入列（`wsi_win32_pwait_ring_push`）：标识为 0 不入列（0 表示没有标识，等待方也不会等它）；环满时丢掉最旧的一项，把它的标识记进 `dropped_upto`（取最大）；新项接在队尾。
3. 退回（`wsi_win32_pwait_ring_retire`）：从队头起把键已经到达的项连续弹出，返回其中最大的标识。退回至少一项时把 `dropped_upto` 并入返回值并清掉：被挤掉的项一定比环里的项先完成。一项也没有退回时 `dropped_upto` 留着，等下一次有进展再并入。

环的容量取 16。开发板读数里不等待地呈现 100 次，中途最多积压 38 次置位没有取（读数 L2），也没有丢；限速之下未完成的帧不超过最大延迟 3，环不会满。16 与 DXVK 对 `SetMaximumFrameLatency` 的上限相同。

### 并发与加锁

- 入列与退回都在 `present_progress_mutex` 里。入列与退回在同一处持有，等待方看到的 `completed` 与 `last_pushed` 是同一时刻的一对。
- 纯函数本身没有锁，不读全局状态。

## VK-WSI-PWAIT-LAT 延迟记账与限速

### 触发条件

- 记账：呈现线程在每次 `Present1` 之前登记一次（限流的链，即 `latency_throttle` 为真），取置位的线程在每次置位时登记一次。
- 限速：`queue_present_d3d11` 里，等完这张图像上一次的拷贝之后、取后备缓冲之前（两次取即时上下文的锁之前），所有限流的链都做，与是否启用呈现等待无关。

限速与单取者在上游 mesa 无参考：上游 Win32 后端没有等待对象与记账的代码，x11 后端按事件描述符转发，也没有按信号量限速的做法。限速与单取者按开发板读数 L1～L5 与 DXVK 的信号量语义设计：一条链一个信号量，建链时计数为最大延迟（`[参考: ext-src/dxvk/src/d3d11/d3d11_swapchain.cpp:599]`），每次成功的 `Present1` 释放一次（`[参考: ext-src/dxvk/src/d3d11/d3d11_swapchain.cpp:721]`）。

### 流程

记账的四个数：

| 操作 | 效果 |
|---|---|
| `wsi_win32_latency_present` | `presented` 加一，返回值是这一帧的键 |
| `wsi_win32_latency_unpresent` | `Present1` 失败时退回：有未完成帧时 `presented` 减一，下一次呈现取得同一个键 |
| `wsi_win32_latency_signal` | 有未完成帧时 `retired` 加一，否则记一次多余置位 |
| `wsi_win32_latency_resync` | 停滞放行：把 `retired` 推到 `presented`，返回放弃的帧数 |

未完成的帧数是 `presented - retired`，两个 32 位计数相减按无符号回绕，与逐次加一的差相同。能不能再呈现一帧，看未完成数是否小于最大延迟 `n`。

最大延迟 `n = MIN2(缓冲数, 3)`，缓冲数为 0 时取 1：

- 不带等待对象标志的链用设备缺省的最大帧延迟 3，与不带标志的链相同。
- 缓冲数少于 3 时取缓冲数。取 0 会让限速永远放不出帧。

建链时取初始置位：`SetMaximumFrameLatency` 之后信号量为 1，设 `N` 再增加 `N-1` 次，因此建链之后取尽 `n` 次。开发板读数 L1 是这个规律（`N` 为 1、3、16 时加 0、2、15）。取到的次数与 `n` 不同时写一行，不影响成败。

置位与呈现按次序一一对应，因此置位次数就是离开 DXGI 队列的帧数。读数：

- L2：不等待地呈现 100 次，置位总数恰好 100，中途最多积压 38 次没有取，也没有丢。
- L4：`SyncInterval` 为 0 的 20 次呈现同样置位 20 次，被替代的帧也置位。
- L5：窗口最小化、隐藏、视觉与链解绑时，10 次呈现各等到 10 次，超时 0，多余 0。

带这个标志的链 `Present1` 不再隐式限速（读数 L3：60 帧在 31～160 ms 内全部返回，其后 600 ms 才置位 36～37 次）。排队深度因此由这里限住：

1. 未完成的帧少于 `n` 时放行。
2. 否则取一轮置位（单取者规则见下），每轮最多 100 ms，循环到放行或链状态变成错误。
3. 距最近一次进展满 2 s 仍未放行时，把 `retired` 推到 `presented` 并写一行带放弃帧数的日志，然后放行。呈现线程因此不会永久停住。

限速放在取后备缓冲之前，因此 `Present1` 不在即时上下文的锁里阻塞。所有合成链都带等待对象并在这里限速，同进程里多个窗口的拷贝、查询与呈现不再陪一条链的 `Present1` 等一个刷新周期；只有建链退回不带标志的链仍由 DXGI 隐式限速。限速不持 `ctx->mutex`，也不持 `acquire_mutex`。没开呈现等待的链上，取置位的只有呈现线程（等待入口在这种链上不取置位），单取者规则照样成立。

### 单取者

帧延迟等待对象是信号量：两个线程各自等同一个信号量时，置位会被一个线程取走，另一个一直等下去。因此规则是同一时刻只有一个线程取：

1. 在 `present_progress_mutex` 下看 `pulling`：为假时本线程置真、放锁；为真时在条件变量上等一片（最多 100 ms），放锁返回。
2. 取者放锁之后调 `WaitForSingleObject`，每次最多 100 ms；取到一个之后再用 0 超时把积压的置位一并取走。
3. 取者加锁记账：按取到的次数调 `signal`，退回呈现环，更新最近进展，清 `pulling`，广播条件变量。取者离开前必定清标志并广播，由别的线程接手。
4. 持 `present_progress_mutex` 时不取别的锁、不调 DXGI、不等句柄：等句柄与 DXGI 调用都在锁外。

`WaitForSingleObject` 返回 `WAIT_FAILED` 时写一行，这一次按没有进展处理。

### 并发与加锁

- 记账的每一步在 `present_progress_mutex` 里，一次加锁完成。
- 限速循环每轮放锁、调取置位、再加锁，等待方因此看得到新的 `retired`。

## VK-WSI-PWAIT-WAIT 来源推进与等待判定

### 触发条件

应用调 `vkWaitForPresentKHR` 或 `vkWaitForPresent2KHR`。两个入口共用 `wsi_win32_wait_for_present`。

来源推进与等待判定在上游 mesa 无参考：上游 Win32 后端没有一帧完成的依据。判定按开发板读数 L1～L5（等待对象）与 F3、F4、F6（帧统计）设计；信号量的取法见 DXVK 的 `CreateFrameLatencyEvent`（`[参考: ext-src/dxvk/src/d3d11/d3d11_swapchain.cpp:599]`）。

### 流程

1. 按应用的超时算截止时刻（`wsi_win32_pwait_deadline`）。和不大于 `INT64_MAX` 才算有效；超过或溢出时为不限时。DXVK 的呈现线程以 `UINT64_MAX` 作超时调用等待入口，这一情形必须不溢出。
2. 链启用了呈现等待时，先在 `wsi_swapchain_wait_for_present_semaphore` 上用剩余时间等时间线。公共层在呈现前的提交里把它的值推到 `present_id`。超时也继续往下走，由判定给出结果。
   链没有启用时（一代没有打开 `presentWait` 特性；二代建链没带 `VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR`），这是应用违反有效用法（`VUID-vkWaitForPresentKHR-presentWait-06234`、`VUID-vkWaitForPresent2KHR-None-10816`），规范对结果没有规定 `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:8394]` `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:8529]`。呈现路径不登记这条链的完成，判定仍按下面的次序进行，通常等到截止时刻返回 `VK_TIMEOUT`；入口写一行原因（见日志一节），返回值不变。
3. 之后每轮：在锁里取一对快照；判窗口状态；按规则判定一次；没有结果时按来源推进一轮再判。

一轮判定的次序（`wsi_win32_pwait_judge`）：

| 序 | 条件 | 结果 |
|---|---|---|
| 1 | 链状态是设备丢失、表面丢失、链过期、主机或设备内存不足 | 原值返回 |
| 2 | `completed >= target` | `VK_SUCCESS` |
| 3 | 窗口已销毁 | `VK_ERROR_SURFACE_LOST_KHR` |
| 4 | 目标还没有入列 | 截止未到时继续等，到了返回 `VK_TIMEOUT` |
| 5 | 来源是 `FRAME_STATS`、窗口最小化或客户区为空 | `VK_SUCCESS`（独占链最小化之后不会再上屏，等同被替代） |
| 6 | 停滞（2 s 没有进展）且目标已入列 | `VK_SUCCESS`，写一行 |
| 7 | 截止已到 | `VK_TIMEOUT` |
| 8 | 其它 | 继续等 |

第 2 条排在第 3 条之前：目标已完成就先报成功，窗口此后销毁不影响这一帧。第 5 条不适用于 `LATENCY`：合成链最小化时等待对象照样置位（读数 L5）。独占链被接管之后 DXGI 交换链已经移走，等待入口按链状态返回，不在这里永久等。

每轮的等待时长按剩余时间向上取整到毫秒，上限 100 ms；剩余为 0 时不再等，下一轮判定给出超时。长度由 `wsi_win32_pwait_slice_ms` 算：先取整再比较上限，避免"剩余加 999999"在剩余接近 `UINT64_MAX` 时溢出。

来源推进：

- `LATENCY`：取一轮置位。置位在锁外等，记账在锁里，见上一节。
- `FRAME_STATS`：取一次 `GetFrameStatistics`；没有新计数时让出。`PresentCount` 变化时退回呈现环、更新已完成与最近进展，并把未完成的帧按已完成处理（这一来源不限速，两个计数只用于判停滞与写日志）。`FIFO_LATEST_READY` 的链另有一步，见下一小节。
- `IMMEDIATE`，或目标还没有入列：在条件变量上等一片，呈现线程入列后广播。

### 被丢弃的帧

`FIFO_LATEST_READY` 的链用同步间隔 0，DXGI 在有更新的帧排队时丢弃这一帧 `[参考: ext-src/ms-dxgi-swapchain/nf-dxgi-idxgiswapchain-present.md:70]`。帧统计的 `PresentCount` 只计上屏的图像，被丢弃的 `Present` 仍计入 `GetLastPresentCount`（呈现环的键），两个计数从此相差被丢弃的帧数，被丢弃帧的键永远等不到 `PresentCount`。规范写每个垂直同步把队首起连续已就绪的请求出队、显示最后一个、其余丢弃 `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:4497]`；被丢弃的帧在其后的帧上屏时已算完成，等它不得挂住。因此统计一推进就退回当时已入列的全部项：`wsi_win32_pwait_stats_retire_key` 对 `FIFO_LATEST_READY` 返回已入列的最大键（`wsi_win32_pwait_ring_newest_key`），其余模式仍返回 `PresentCount`。

三种来源在帧被丢弃时的处理：

| 来源 | 帧被丢弃时 |
|---|---|
| `LATENCY` | 置位与呈现一一对应，被替代的帧同样置位（读数 L4），等待按置位计数退回，不改 |
| `FRAME_STATS` | 被丢弃帧的键等不到 `PresentCount`，统计推进时按已入列的最大键退回 |
| `IMMEDIATE` | 软件路线；`FIFO_LATEST_READY` 不在软件路线报出，不涉及 |

限速对这一模式不按垂直同步节拍：`FIFO_LATEST_READY` 的链 `Present1` 用间隔 0，不随垂直同步阻塞，但带帧延迟等待对象的链仍由 `wsi_win32_latency_throttle` 限住排队深度，它等的是置位（读数 L4：间隔 0 的 20 次呈现同样置位 20 次），不按垂直同步节拍。vkd3d-proton 出于同一理由不对这一模式做按帧节拍的等待 `[参考: ext-src/vkd3d-proton/libs/vkd3d/swapchain.c:58]`。

统计推进是在 `GetFrameStatistics` 读回之后、持 `present_progress_mutex` 时判的，退回的最大键包含读回时已入列的帧；与"其后上屏的那一帧"最多相差一次轮询间隔。参考里没有规定帧统计与具体呈现请求的对应关系 [推断]。

`FRAME_STATS` 的读法与让出：

1. `wsi_win32_stats_read` 在 `present_progress_mutex` 里取交换链指针并加引用，锁外只持即时上下文的锁调一次 `GetFrameStatistics`。取不到锁时按这一次没有新计数处理：全屏下 `Present1` 可能等窗口的消息线程，应用在消息线程上调等待入口时，阻塞取锁会与呈现线程互相等待。
2. `DXGI_ERROR_FRAME_STATISTICS_DISJOINT` 不算失败，只让这一次没有新计数。开发板实测第一次调用就是这个值（读数 F3）。
3. 没有新计数时让出：剩余时间不足 20 ms 时睡到截止时刻；否则调 `DwmFlush`（运行时从 `dwmapi.dll` 取），取不到时 `Sleep(8)`。

`DwmFlush` 是必要的：开发板读数里，复制模式下每帧轮询 1 ms 等 20 帧有 10 帧在 400 ms 内等不到；改用 `DwmFlush` 60 帧全等到，平均 32.8 ms（读数 F3）。窗口最小化、被另一窗口完全遮挡时 `Present1` 仍返回 `S_OK`，`PresentCount` 却停住，`DwmFlush` 无用（读数 F4），由判定第 5 条按完成处理。独占链不能用等待对象，`PresentCount` 加 `DwmFlush` 在独占下 20 帧全等到（读数 F6，平均 32 ms）。窗口在扩展的第二台屏且 HDR 打开时 `DwmFlush` 60 帧有 56 帧等不到，`PresentCount` 停住（读数 F3）：这一情形由第 5 条与停滞放行完成。

`FRAME_STATS` 的键是这一帧的 `GetLastPresentCount`，与帧统计的 `PresentCount` 同一坐标。这一对应关系只在同步间隔 1 的链上成立：`FIFO_LATEST_READY` 的链用间隔 0，被 DXGI 丢弃的帧计入 `GetLastPresentCount` 而不计入 `PresentCount`（见"被丢弃的帧"一节）。这个调用在释放即时上下文的锁之前做；返回 0 表示还没有成功的呈现，不能当键，这一帧不入列，等待由停滞放行完成。失败时同样不入列并写一行。

`IMMEDIATE` 来源在呈现返回之后登记：`presented` 与 `retired` 一起加一，`completed` 取这一帧的标识，广播。会话 0 丢帧（链状态仍为成功）同样推进：那一帧没有显示，但等待不得挂住。

窗口状态由 `wsi_win32_pwait_window_state` 判：窗口句柄非空且 `IsWindow` 为真；`IsIconic` 为真或客户区宽高为 0 时按最小化处理；窗口不存在按已销毁处理。

### 并发与加锁

- IRQL 是 `PASSIVE_LEVEL`。
- 持 `present_progress_mutex` 时只读写链上的字段：不取别的锁、不调 DXGI、不等句柄。
- 即时上下文的锁与 `present_progress_mutex` 不嵌套：`GetFrameStatistics` 与 `GetLastPresentCount` 在后者之外的短暂持有里做。
- 规范允许等待期间其它线程继续使用同一条交换链（销毁除外）。等待线程不持有 `acquire_mutex`，呈现线程仍然取图像与呈现。

## VK-WSI-PWAIT-LOG 日志

### 触发条件

停滞放行、限速放行、多余置位、建链退回不带标志、取初始置位的次数不符、等句柄失败、取统计失败、在没有开启呈现等待的链上等待各写一行。

### 流程

每行的字段是链地址、原因、步骤、`presented`、`retired`、目标标识、窗口状态、次数与返回码。原因文字与格式见 [reference.md](reference.md)。同一原因只写第一次、第 10 次与 100 的倍数次；在没有开启呈现等待的链上等待一行按每条链计次（链上的 `pwait_off_calls`），其余原因按进程计次。每帧都经过的路径不写日志。

### 并发与加锁

计数是函数内的静态变量，用 `p_atomic_inc_return`（`util/u_atomic.h`）原子自增，次数不会重复；写日志不加锁，行与行之间的先后不固定。这个计数只用于避免日志被重复行占满。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 合成链用帧延迟等待对象计数作完成依据 | 状态是等待对象在全部取过的情形下每次置位恰好对应一次成功的 `Present1`，读数 L2、L4、L5 在可见、最小化、被遮挡、扩展屏上都成立。因此置位次数就是离开 DXGI 队列的帧数 | 全部用 `PresentCount` | `[参考: ext-src/dxvk/src/d3d11/d3d11_swapchain.cpp:237]` |
| 独占链用 `PresentCount` 加 `DwmFlush` | 状态是 DXGI 的帧延迟等待对象标志在全屏下不受支持，而 `PresentCount` 加 `DwmFlush` 在独占下 20 帧全等到。因此独占链按帧统计判完成 | 独占链也带等待对象标志 | `[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgi/ne-dxgi-dxgi_swap_chain_flag]` |
| 所有合成链都带等待对象标志并由驱动限速 | 状态是带这个标志时 `Present1` 不再隐式等待（读数 L3），排队深度会随应用的呈现速度增长；不带标志的链 `Present1` 在呈现队列满时于共用即时上下文的锁里阻塞约一个刷新周期。因此所有合成链都带标志，在取后备缓冲之前（取锁之前）等到未完成的帧少于最大延迟，呈现等待只决定完成来源 | 不限速；只给启用呈现等待的链带标志；把 `Present1` 移出即时上下文的锁；每条窗口链建私有 D3D11 设备 | `[参考: ext-src/dxvk/src/d3d11/d3d11_swapchain.cpp:727]` |
| 同一时刻只有一个线程取等待对象的置位 | 状态是信号量只能被一个线程取走，两个线程各自等同一个信号量时另一个会一直等下去。因此用 `pulling` 标志与条件变量让出取者的位置，取者离开前清标志并广播 | 每个等待线程各建一个事件；用事件转发线程 | `[参考: src/vulkan/wsi/wsi_common_x11.c:2493]` |
| 2 s 没有进展按完成处理 | 状态是规范把呈现与上屏的时间关系留给实现，读数里没有出现过需要等 2 s 的情形；DXVK 的呈现线程以无限超时等待。因此这一条只防挂住，放行时写一行带计数的日志 | 严格等到应用的截止时刻 | `[参考: ext-src/dxvk/src/dxvk/dxvk_presenter.cpp:2165]` |
| 被丢弃的帧在其后的帧上屏时按完成处理 | 状态是 `FIFO_LATEST_READY` 用间隔 0 时 DXGI 丢弃的帧不计入 `PresentCount`，按键等会挂住；规范规定这些请求被丢弃、最后一个出队的上屏。因此统计一推进就退回当时已入列的全部项 | 按 `PresentCount` 等；等到停滞放行 | `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:4497]`、`[参考: ext-src/ms-dxgi-swapchain/nf-dxgi-idxgiswapchain-present.md:70]` |
| 本体另开三个规则头，判定写成纯函数 | 状态是判定要覆盖回绕、环满、八条次序与截止溢出，主机单测要能直接传入开发板读数。因此判定放进 `wsi_common_win32_pwait.h`，调用点不另加条件 | 判定写进 `wsi_common_win32.cpp`（单测要建设备）；写进 `wsi_common.h`（那是上游共用头） | `[推断]` |
