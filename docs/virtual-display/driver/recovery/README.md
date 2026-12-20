---
id: VDP-DRV-RECOV
title: GPU 重启恢复与失败保护
paths:
  - idd/idd_render_policy.h
  - idd/rk3588idd.cpp
  - idd/test/idd_render_policy_test.cpp
  - idd/test/run.ps1
---
# GPU 重启恢复与失败保护

本模块在 GPU 适配器消失、取帧反复失败或桌面长时间没有第一帧时保住桌面。它按分级状态机决定用哪个渲染适配器，并在必要时报严重错误、回收宿主进程。

## 职责

- 负责：为交换链选渲染适配器：本 GPU、WARP，或报严重错误由 UMDF 换宿主进程。
- 负责：按失败次数、GPU 实例数、放弃次数与跨宿主记录决定何时进入下一阶段。
- 负责：桌面长时间取不到第一帧时回收宿主进程，让 UMDF 起一个新的。
- 不负责：显示器对象与 ID，归[显示器报告](../monitors/README.md)（`VDP-DRV-MON`）。
- 不负责：取帧与交还的循环，归[交换链处理](../swapchain/README.md)（`VDP-DRV-SWAP`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 分级状态机 | `VDP-DRV-RECOV-STAGE` | Gpu → Warp → Critical 三个阶段；派链回调的动作；唯一的放弃计数；换宿主名额 | `idd/idd_render_policy.h` 的 `RecoveryPolicy`；`idd/rk3588idd.cpp` 的 `AssignSwapChain`、`RequestRenderAdapter`、`ReportCritical` |
| GPU 实例账本与渲染适配器 | `VDP-DRV-RECOV-GPU` | 本 GPU 与 WARP 的识别；记一个宿主进程接收过几个 GPU 实例；新实例出现时改记并换渲染适配器 | `idd/idd_render_policy.h` 的 `GpuInstanceBook`；`idd/rk3588idd.cpp` 的 `FindOurGpuLuid`、`IsOurGpuLuid`、`FindWarpLuid` |
| 取帧失败计数 | `VDP-DRV-RECOV-FAIL` | 判定一次取帧线程退出算不算失败；按渲染适配器计数；系统收回交换链不算失败 | `idd/idd_render_policy.h` 的 `ClassifySwapChainExit`、`RenderFailureBudget` |
| 停滞看门狗与跨宿主记录 | `VDP-DRV-RECOV-WATCH` | 计时多久没有首帧；跨宿主记录（连续几个宿主没取到首帧、换过几次宿主）的读写 | `idd/idd_render_policy.h` 的 `StallWatch`、`HostRecord`、`EffectiveRecycles`；`idd/rk3588idd.cpp` 的 `WatchdogTick`、`ReadHostRecord`、`WriteHostRecord` |

## 分级状态机

依据是 learn "EvtIddCxMonitorAssignSwapChain Error Handling"一页"Suggested approach"一节的分级表 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/idd-evtiddcxmonitorassignswapchain-error-handling.md:27-65]：

| 当前渲染适配器 | 连续失败过多时 |
|---|---|
| 硬件适配器 | 用 DXGI 找软件适配器，调 `IddCxAdapterSetRenderAdapter` 改用它 |
| 软件适配器 | 调 `IddCxReportCriticalError` |

单次 DirectX 错误按同一页的做法交给系统重试：派链回调回 `STATUS_GRAPHICS_INDIRECT_DISPLAY_ABANDON_SWAPCHAIN`，或取帧中途删除交换链。

本驱动按这张表分三个阶段，每个宿主进程从 Gpu 阶段开始（跨宿主记录要求时从 Warp 开始）：

| 阶段 | 含义 | 派链回调的动作 |
|---|---|---|
| Gpu | 用硬件渲染适配器：本 GPU，或系统给的其它硬件适配器 | 接收；进入 Warp 的条件见下表 |
| Warp | 已请求软件适配器（WARP） | 渲染适配器是 WARP 时接收；系统仍派硬件适配器时按"等待改派"放弃，不再请求 WARP |
| Critical | 已报严重错误，或换宿主名额用完而放弃 | 一律接收，不再放弃 |

| 条件 | 动作 |
|---|---|
| 硬件适配器上真失败到 4 次 | 进入 Warp：请求 WARP，回 ABANDON |
| 本 GPU 的新实例，且本宿主的 GPU 实例名额已用完 | 进入 Warp：请求 WARP，回 ABANDON |
| WARP 上真失败到 4 次 | 进入 Critical |
| 要请求 WARP，但没有可用的软件适配器（没找到 WARP，或 `NoSetRenderAdapter` = 1） | 进入 Critical；不调 `IddCxAdapterSetRenderAdapter` |
| 同一台已连续回 3 次 ABANDON，又要放弃，渲染适配器是硬件适配器且在 Gpu 阶段 | 进入 Warp：请求 WARP，回 ABANDON；各台的放弃计数清零 |
| 同一台已连续回 3 次 ABANDON，又要放弃，渲染适配器是 WARP | 进入 Critical |
| 已在 Warp 阶段、系统还没有把这台改派到 WARP（等待改派），自请求起不满 30 秒 | 回 ABANDON；不计失败、不计放弃上限、不再请求 WARP |
| 等待改派满 30 秒，派来的链仍在硬件适配器上 | 进入 Critical（改用软件适配器没有生效） |
| 停滞看门狗到期（60 秒没有首帧） | 进入 Critical |
| 渲染适配器上建不了 D3D 设备（不改在别的适配器上建） | 记一次失败，回 ABANDON；失败够数时按上面几行进入下一阶段 |
| 取帧线程无法启动 | 回 ABANDON（计入放弃次数，到上限时按上面几行处理） |

- 进入 Critical 时受换宿主名额约束：30 分钟内最多 2 次。名额内先写跨宿主记录，再调 `IddCxReportCriticalError`，UMDF 结束本宿主并起一个新的；名额用完时写 `RECOVER_GIVEUP`，此后仍然接收交换链取帧。两种情形都不回 ABANDON 以外的错误码：派链回调回其它错误码时宿主进程被结束，进入约 5 秒一轮的重启循环（开发板实测；参考页与 IddCx.h 都没有写这一行为）。
- `IddCxReportCriticalError` 的主码按原因区分：0x10 停滞、0x11 WARP 上也连续失败、0x12 没有可用的软件适配器、0x13 放弃次数到上限、0x14 请求 WARP 满 30 秒系统仍派硬件适配器；次码是窗口内的第几次换宿主。IddCx 把主码加 0x100 后交给 WER [SDK: iddcx/1.10/IddCx.h:2735-2747]。
- 放弃计数全驱动只有一组，按台记（每台一个），所有回 ABANDON 的原因共用；某台的链取到首帧时清零这一台。请求 WARP 的那次放弃与等待改派期间的放弃不计入。按台记的原因：4 台在新 GPU 实例上几乎同时派链时，各台各放弃一次只是一次换 WARP，不是连续失败。上限 3 是本驱动为避免无限放弃循环设的，IddCx.h 与 learn 文档都没有规定放弃次数的上限。
- 等待改派：请求 WARP 之后，系统要几秒才把交换链重建到 WARP 上（开发板实测 1 台约 3.8 秒、4 台约 4.5 秒，其间每台在旧 GPU 上又派链两次）。这段时间派到硬件适配器上的链只放弃，不算失败；WARP 上的失败计数只由派在 WARP 上的链增加。时限 30 秒无参考，依据是上面的实测值，并短于停滞看门狗的 60 秒。细节见 [design.md](design.md) 的"等待改派"。
- 全驱动只有 `RequestRenderAdapter` 一处调 `IddCxAdapterSetRenderAdapter`，各次请求依次进行。目标没有变时状态机不再请求：一个宿主进程里请求 WARP 只有一次。依据：IddCx.h 写这个函数设的是首选项，调用时系统会尝试把现有交换链重建到指定的适配器上 [SDK: iddcx/1.10/IddCx.h:2803-2814, 4394-4407]，参考页分级表第一行也只要求调一次。当前阶段已不要这个目标（Gpu 阶段才请求本 GPU，Warp 阶段才请求 WARP，Critical 阶段不再改）、`NoSetRenderAdapter` = 1、目标适配器不在 DXGI 列表里、函数在本 IddCx 版本不可用（`IDD_IS_FUNCTION_AVAILABLE`）时不调，写一行原因；同一原因只写第一次。
- 失败注入：软件键 `InjectWarpDeviceFailures` = N（N 大于 0）时，每次适配器初始化之后，WARP 上接下来 N 次建好的 D3D 设备按失败处理，走与真实失败相同的入口。只用于在开发板上验证"WARP 上失败 → 报严重错误 → 换宿主"的路径，缺省不存在即关；`install-idd.ps1` 安装时删掉它。用法见 [testing.md](testing.md) 的第 7 步与[安装选项](../../config/install-options/README.md)的"设备软件键"。

## 失败计数

本驱动按渲染适配器记交换链的失败次数，换渲染适配器时清零。只记真失败：系统收回交换链不记。处理线程退出时按下表判定：

| 处理线程怎样退出 | 计数 |
|---|---|
| 退出前已收到停止请求（UNASSIGN、新 ASSIGN、显示器离开） | 不记 |
| 取到过帧且活过 10 秒 | 清零 |
| 退出码不是失败码 | 不记 |
| `0x887a0026`（`DXGI_ERROR_ACCESS_LOST`，交换链已被系统收回），D3D 设备完好 | 不记 |
| `0x887a0026`，D3D 设备已移除（`GetDeviceRemovedReason` 为失败码） | 记一次 |
| 其它失败码：设备移除、设备挂起、系统内存帧失败等 | 记一次 |

- 旧渲染适配器上的线程晚退出时，结果不记到新适配器上。
- 系统一直收回交换链、一直取不到帧时，计数不记，由停滞看门狗处理。
- `0x887a0026` 在 4 台虚拟显示器到达时会出现两次，都是系统重配拓扑时收回交换链：一次是每台到达后系统先派链、几毫秒内又收回；一次是 4 台都到达后系统一次收回所有正在取帧的链。两处的 D3D 设备都完好。这两类退出不记失败，避免 4 台在约 1 秒内记满 4 次而退回 WARP。

## GPU 适配器更换

GPU 设备重启、驱动升级或启动失败后恢复时，GPU 适配器先消失，再以新的 LUID 出现。本驱动按以下规则处理：

1. 交换链分配到新的 GPU 实例时，本驱动把它记为"本驱动的 GPU"；仍在 Gpu 阶段时把首选渲染适配器改为它。
2. 一个宿主进程最多在 3 个 GPU 实例上接收交换链。上限由软件键 `GpuInstancesPerHost` 决定，缺省 3，0 表示不限。
3. 第 4 个 GPU 实例出现时，进入 Warp 阶段：请求 WARP，放弃该交换链；系统随后在 WARP 上重建。
4. 此后该宿主进程只用 WARP，直到虚拟显示器设备重启或宿主进程更换。
5. 初始化没找到 GPU、轮询时找到，且未报过显示器：一并记为渲染适配器；仍在 Gpu 阶段时请求它。已有显示器时只更新 0xE03 用的 LUID。
6. 0xE03 用的 LUID 单独记，与渲染适配器的账本分开。通道失败或从未找到时，每个轮询周期最多重新枚举一次。

### 现状与限制

- GPU 在同一宿主进程的交换链下第 4 次被移除后，本驱动不再收到交换链，dwm 反复崩溃。机制未确认。
- 上限 3 有效：移除次数只在交换链位于被移除的 GPU 上时累计；交换链在 WARP 上时，GPU 被移除不累计。
- 只更换宿主进程即可恢复。累积的状态在宿主进程中。
- 未确认：该状态属于 Windows（IddCx、D3D 运行时等），还是属于宿主进程加载的 D3D 用户态驱动。
- 上限不能改为 0：关闭上限后，第 4 次移除使桌面中断约 70 秒，由停滞看门狗恢复。
- 已排除旧的首选渲染适配器：关闭上限时，首选渲染适配器每次都改为新 GPU，第 4 次仍出现。
- 同一现象的两次记录形态不同：一次此后没有新的派链；另一次各交换链反复 `SET_DEVICE … hr=0x887a0026`、取不到首帧，约 70 秒后宿主进程重启。两者按派链回调的返回值与日志可以分开，见[测试](testing.md)的验证记录与"定案证据"第 1 步。

### 本驱动没有"不再接收"的分支

系统把交换链派给本驱动的回调里，能让系统此后不再派链的只有两件事：回调的返回值，以及本驱动是否还握着上一条链。两处都写日志，没有静默丢弃的分支：

- 接收：`ASSIGN_SWAPCHAIN accepted, device on render-adapter … (exit)`。
- 交回系统：`ABANDON_SWAPCHAIN … (exit)`；从 Gpu 阶段进入 Warp 的那次是 `RENDER_FALLBACK_WARP + ABANDON_SWAPCHAIN … (exit)`。行内写渲染适配器、原因（`cause=`）、阶段、失败次数、GPU 实例数与本台放弃次数。
- 握着链：取帧线程没有退出时系统不派新链。线程退出路径写 `THREAD_EXIT`、`RUN exit` 与 `WDF_DELETE`（不删时写 `WDF_DELETE skipped … stopped_by=`）。

阶段机与账本不拒绝派链：

- Warp 阶段派到硬件适配器上的链一律回 ABANDON 并写原因行，等待上限 `kWarpSwitchWaitMs`（30 s）到点报严重错误（主码 0x14）。
- 进入 Critical 阶段或写 `RECOVER_GIVEUP` 之后一律接收。
- GPU 实例账本只在名额用满时把链交回系统。名额 0 时第 1 个到第 10 个实例都是 `AcceptNewGpu`，账本只影响"何时请求 WARP"，不影响是否接收。

### 状态落在哪一层

- 排除 GPU 内核驱动（dxgkrnl、KMD 驱动）：开发板重启 GPU 设备不恢复，内核里的状态随设备重建清掉。
- 排除 dwm：dwm 反复崩溃即反复重启，仍不恢复。
- 排除本驱动：见上一节。例外只有一处——派链回调或删交换链的调用在 IddCx 里不返回，那时由转储看栈（见[测试](testing.md)的"定案证据"）。日志里表现为 `(enter)` 行之后同一 `tid` 没有 `(exit)` 行。
- 剩下的都在宿主进程里：IddCx 的适配器、显示器、交换链对象与首选渲染适配器记录，D3D11 运行时，以及宿主进程里加载的 D3D 用户态驱动（本项目的 d3d10umd）。"换宿主进程即恢复"能指到的最细一层就是这三项。

## 跨宿主记录

- 文件 `C:\rock5t\idd\logs\host_state.txt`，四项：`gpu_luid`、`hosts_without_frame`、`recycles`、`recycle_tick_ms`。宿主进程启动（适配器初始化）时读入，变化时写整份文件。
- `hosts_without_frame`：本 GPU 上的链进取帧循环之前，每个宿主记一次；在本 GPU 上取到首帧时清零。先记后清，宿主在任何时刻被结束都已计上。记的 GPU 与 `gpu_luid` 不同时从 1 重计。
- 读到的 `gpu_luid` 是本次找到的本 GPU、且 `hosts_without_frame` 到 3 时，新宿主从 Warp 阶段开始。目的是不让宿主进程陷入"启动即失败"的循环，被 UMDF 停用。
- `recycles` 与 `recycle_tick_ms`：本驱动主动换宿主（`IddCxReportCriticalError`）的次数与最近一次的时刻（`GetTickCount64`）。距上一次满 30 分钟，或开发板重启过（`GetTickCount64` 比记录的时刻小），次数作废。
- `install-idd.ps1` 与 `uninstall-idd.ps1` 删除这个文件，以及旧版驱动写的 `host_budget.txt`、`host_recycle.txt`。

## 停滞看门狗

- 以下情况开始计时：交换链出错退出；本驱动放弃交换链；显示路径变为活动。
- 计时 60 秒内没有交换链取到第一帧时，状态机进入 Critical（换宿主名额内调 `IddCxReportCriticalError`）。UMDF 随后起新的宿主进程，效果与重启虚拟显示器设备相同。
- 看门狗不检查帧间隔。桌面静止时 Windows 不提交新帧，正在取帧的交换链不算停滞。
- 以下情况停止计时：取到第一帧；显示路径不活动（例如显示器关闭）；Windows 收回正在取帧的交换链。显示路径不活动时，交换链结束与放弃都不开始计时。
- 设备离开 D0 时先按"显示路径不活动"处理，再停看门狗。D0 退出期间取帧线程因交换链被收回而出错退出，不开始计时。
- 出错退出那条链取到过帧、且系统收回与它相隔不超过 1 秒时，按系统主动收回处理，解除计时。
- 多台虚拟显示器时按条计数：还有链在取帧时，一条链出错退出不开始计时。
- 已在 Critical 阶段时看门狗不再动作：一个宿主进程最多因停滞报一次。

## 日志

| 前缀 | 含义 |
|---|---|
| `RENDER_SELECT` | 适配器初始化选渲染适配器时的判断，含是否找到本 GPU 与 WARP。 |
| `HOST_STATE` | 读跨宿主记录与起始阶段；`HOST_STATE write: … failed` 是落盘失败的原因。 |
| `SET_RENDER_ADAPTER <gpu\|warp> luid=<LUID> (<原因>)` | 调了 `IddCxAdapterSetRenderAdapter`。`SET_RENDER_ADAPTER … skipped (…)` 是不调的原因，同一原因只写第一次。 |
| `GPU_INSTANCE`、`RENDER_REBIND`、`GPU_REMOVED` | GPU 实例账本：第几个实例、改记为哪个、被移除。 |
| `RENDER_FALLBACK_WARP + ABANDON_SWAPCHAIN slot=<n>` | 进入 Warp：请求 WARP，放弃这条交换链。行里写渲染适配器、原因（`cause=`）、阶段、失败次数、GPU 实例数、放弃次数与等待改派的时限。 |
| `ABANDON_SWAPCHAIN slot=<n> … cause=waiting-for-software-adapter` | 等待改派期间放弃硬件适配器上的链：写自请求起已等多久、各台合计已放弃几次。同一台在一次等待中只写第一次，之后只计数。 |
| `RECOVER_WARP_ARRIVED` | 等待改派结束：第一条派在 WARP 上的链。写台号、自请求起等了多久、其间各台合计放弃了几次。 |
| `ABANDON_SWAPCHAIN #<n>` | 渲染适配器不变的放弃（建不了设备、线程无法启动）。 |
| `INJECT` | 失败注入开关：初始化时写取值（`InjectWarpDeviceFailures=<N>`）；每次判为失败写一行，含这次适配器初始化以来还剩几次。 || `SWAPCHAIN_RESULT` | 处理线程退出时的判定：`hr=`、`device_reason=`、`stopped=`、`had_frames=`，`budget=` 为 `count`、`reset` 或 `ignore`，`failures=` 是记完后的次数。 |
| `BUDGET_ARM`、`BUDGET_CLEAR`、`BUDGET_FALLBACK` | 跨宿主记录的 `hosts_without_frame`：本宿主记一次、取到首帧清零、新宿主从 Warp 开始。 |
| `RECOVER_RECYCLE` | 进入 Critical 并调 `IddCxReportCriticalError`：原因、主码与次码、窗口内第几次。派链回调里进入的，另写能否改用软件适配器的三项输入：`warp_found`、`no_set_render_adapter`、`set_render_available`（原因为 `no-software-adapter` 时据此看出哪一项不满足）；原因为 `software-adapter-not-applied` 时另写已等多久与放弃次数。 |
| `RECOVER_GIVEUP` | 进入 Critical 但换宿主名额已用完：不再换宿主，此后仍然接收。 |
| `WATCHDOG` | 看门狗起停与计时。 |

## 代码位置

| 内容 | 位置 |
|---|---|
| 纯函数与阈值：分级状态机、GPU 实例账本、失败计数、看门狗判定、换宿主名额、跨宿主记录 | `idd/idd_render_policy.h` |
| 驱动侧：适配器选择、派链回调执行状态机的动作、唯一的 `IddCxAdapterSetRenderAdapter`、`IddCxReportCriticalError`、看门狗、跨宿主记录文件 | `idd/rk3588idd.cpp` 的 `IddAdapterInitFinished`、`AssignSwapChain`、`RequestRenderAdapter`、`ReportCritical`、`WatchdogTick`、`ReadHostRecord`、`WriteHostRecord` |
| 单元测试 | `idd/test/idd_render_policy_test.cpp`，随 `pwsh -NoProfile -File idd\test\run.ps1` 运行 |

## 本目录的文件

- [design.md](design.md)：分级状态机、GPU 实例账本、失败计数、停滞看门狗、跨宿主记录与设计选择。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。

## 依赖与被依赖

- 依赖：GPU 内核驱动（GPU 设备重启时交换链出错）；D3D 用户态驱动（dwm 在 GPU 上建设备）。
- 被依赖：[交换链处理](../swapchain/README.md) 在出错退出、收不到交换链时靠本模块的判定决定接下来的动作。
- 软件键 `GpuInstancesPerHost` 的取值与影响见[GPU 适配器更换](#gpu-适配器更换)一节。
