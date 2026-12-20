# GPU 重启恢复与失败保护的设计

- 文档号：`VDP-DRV-RECOV`。

本文件写分级状态机、GPU 实例账本、取帧失败计数、停滞看门狗、跨宿主记录与设计选择。

## 概述

恢复与失败保护是一个分级状态机，代码在 `idd/idd_render_policy.h` 的 `RecoveryPolicy`。阶段按 learn "EvtIddCxMonitorAssignSwapChain Error Handling"一页的分级表划分 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/idd-evtiddcxmonitorassignswapchain-error-handling.md:27-65]：硬件渲染适配器上连续失败过多时改用软件适配器（WARP），软件适配器上连续失败过多时报严重错误。状态机的输入有六个：取帧线程退出的分类、新 GPU 实例（GPU 实例名额）、放弃次数、请求 WARP 之后等系统改派的时长、停滞看门狗到期、宿主启动时读到的跨宿主记录。派链回调、取帧线程与看门狗只把事件交给状态机，执行它给出的动作。

## VDP-DRV-RECOV-STAGE 分级状态机

### 触发条件

- 派链回调收到交换链（`RecoveryPolicy::OnAssign`）。
- 派链回调里在渲染适配器上建不了 D3D 设备（`OnNoDevice`；参考页：派链回调里的 DirectX 错误回 ABANDON，本驱动不改在别的适配器上建设备），或取帧线程无法启动（`OnThreadStartFailed`）。
- 取帧线程退出（`OnExit`）、取到首帧（`OnFirstFrame`）。
- 停滞看门狗到期（`OnStall`）。
- 适配器初始化读到跨宿主记录（`OnHostStart`）。

### 流程

1. 派链回调先在锁内一次取齐本 GPU 与 WARP 的 LUID，得出状态机的输入：渲染适配器是不是 WARP、是不是本 GPU、能不能改用软件适配器（找到了 WARP、`NoSetRenderAdapter` 不为 1、`IddCxAdapterSetRenderAdapter` 可用）。
2. `OnAssign` 按阶段给出动作：
   - Critical 阶段：接收。
   - 渲染适配器是 WARP：WARP 上的失败计数到 4 次时进入 Critical，否则接收。正在等待改派时，这一条结束等待（见下文"等待改派"）。
   - 渲染适配器是硬件适配器且已在 Warp 阶段：按等待改派处理，不再请求 WARP。
   - 本 GPU 的新实例且名额已用完、或本适配器上的失败计数到 4 次：进入 Warp（请求 WARP 并放弃）。
   - 本 GPU 的新实例：记一个实例，接收。
   - 其它：接收。
3. "进入 Warp"在没有可用的软件适配器时改为进入 Critical，不调 `IddCxAdapterSetRenderAdapter`。
4. 进入 Warp 时各台的放弃计数清零，请求 WARP 的那次放弃不计入，等待改派从这一刻起算。
5. 其余每次放弃先查这一台的放弃计数。已连续放弃 3 次即"连续失败过多"，按参考页分级表处理当前阶段：渲染适配器是硬件适配器且在 Gpu 阶段时进入 Warp（放弃上限不越过表的第一行）；渲染适配器是 WARP 时进入 Critical。
6. 进入 Critical 时查换宿主名额：30 分钟内已换 2 次时动作为 `GiveUp`（写 `RECOVER_GIVEUP`，然后仍然接收）；否则动作为 `ReportCritical`，记一次换宿主。
7. 派链回调执行动作：`AbandonToWarp` 调 `RequestRenderAdapter(WARP)` 后回 ABANDON；`Abandon` 直接回 ABANDON；`ReportCritical` 先写跨宿主记录，再调 `IddCxReportCriticalError`，它返回时（宿主未被结束）这一条回 ABANDON；`GiveUp` 与接收建设备、起取帧线程。回 ABANDON 时交换链不归本驱动，不删。
8. 建设备失败、线程无法启动时，状态机再给一次动作；Critical 阶段这两种情形也只能回 ABANDON，因为没有设备或线程无法接收。失败注入开关判为失败的建设备走同一入口（`OnNoDevice`）。

- 放弃计数全驱动只有一组（`RecoveryPolicy::abandons`，每台一个，派链回调把台号放进 `AssignInput::slot`），失败计数、GPU 实例名额、建设备失败、线程无法启动几种原因共用；某台的链取到首帧时清零这一台。参考页说的是监视交换链的失败循环 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/idd-evtiddcxmonitorassignswapchain-error-handling.md:57]；按宿主记时，4 台在新 GPU 实例上几乎同时派链，一次换 WARP 就会用完放弃次数。

### 等待改派

已请求 WARP、系统还没有把交换链派到 WARP 上，是 Warp 阶段里单独的一段（`RecoveryPolicy::wait`，类型 `WarpWait`）。开发板实测：请求之后系统约 3.8 秒（1 台）、约 4.5 秒（4 台）才改派，其间每台仍在旧 GPU 上派链两次。

1. 开始：从 Gpu 阶段进入 Warp 时；宿主启动即从 Warp 开始时（`OnHostStart`）；改派到达之后系统又把某台派到硬件适配器上时，从这一次重新开始。
2. 等待期间派到硬件适配器上的链：回 ABANDON（原因 `waiting-for-software-adapter`）。这次放弃不计失败，不计这一台的放弃上限，不再调 `IddCxAdapterSetRenderAdapter`（目标仍是 WARP）。失败计数不切到这个硬件适配器上，WARP 上已记的次数保持。
3. 同一台在一次等待中只写第一次的原因行，之后只计数。
4. 结束：第一条派在 WARP 上的链。写 `RECOVER_WARP_ARRIVED`：台号、自请求起等了多久、其间各台合计放弃了几次。
5. 超时：自开始起满 30 秒，派来的链仍在硬件适配器上，即"改用软件适配器没有生效"，进入 Critical：主码 0x14 `software-adapter-not-applied`，原因 `still-on-hardware-adapter`。行里写已等多久与放弃次数。
6. 系统在等待期间完全不派链时，由停滞看门狗（60 秒）处理：每次放弃都会开始看门狗计时（已在计时时不重新开始）。
- 全驱动只有 `IndirectDeviceContext::RequestRenderAdapter` 调 `IddCxAdapterSetRenderAdapter`：适配器初始化、新 GPU 实例、轮询的"晚找到"、进入 Warp 都经过它。目标没有变时状态机不再给出请求：一个宿主进程里请求 WARP 只有一次（进入 Warp 时，或宿主启动即从 Warp 开始时）。
- 阈值全部定义在 `idd/idd_render_policy.h` 开头一处，来源见"设计选择"。

### 设备往返

设备离开 D0 再进入时，适配器重建，交换链与首选渲染适配器都属于旧适配器。`OnD0Exit` 在复位看门狗计时状态的同一处、同一把 `m_PolicyLock` 下调 `RecoveryPolicy::OnAdapterReinit`，按以下两组字段处理：

- 复位：阶段回到 Gpu、失败预算清零（`luid` 与 `failures`）、4 台的放弃计数全部清零、等改派的一段清空。
- 保留：GPU 实例账本（`instances`、`lastGpu`、`perHost`）、`hostArmed`、跨宿主记录（下一次 `OnHostStart` 重新读入并覆盖）。

理由：前四项记的是旧适配器上的交换链与首选渲染适配器，系统已随旧适配器收回这些交换链；新适配器要在报显示器之前重新设首选渲染适配器（见"本 GPU 与 WARP 的识别"一节），所以从 Gpu 阶段起，再由 `OnHostStart` 按跨宿主记录决定是否直接从 Warp 开始。GPU 实例名额按宿主进程记（一个宿主进程最多接收 3 个 GPU 实例），D0 往返没有换宿主，账本保留；`hostArmed` 记"本宿主已在本 GPU 上记过一次没取到首帧"，同样按宿主有效，保留后新适配器上的链不会重复记一次。

- 复位放在 D0 退出、各台的取帧线程都已退出、定时器与对账都已停下之后，与看门狗计时的复位同一处：读者看一处就知道 D0 往返清掉了什么。适配器初始化完成时不复位——第一次初始化时这些字段本来都是缺省值。
- 写一行 `D0_EXIT recovery reset for the next adapter: stage <复位前的阶段> -> Gpu, render failures <次数> -> 0, abandons <四台的次数> -> 0, warp wait <是否在等改派> -> 0; kept: GPU instances <实例数> (per host <名额>), host armed <是否已记过>; config generation <代号> -> 0`，放在 `D0_EXIT done` 之前。
- 配置代号 `CfgGen` 也在同一处归 0：它属于这个适配器上报的那份配置，初始化完成时写第 0 代，新适配器重新从 0 计。此时定时器与对账都已停下，没有别的线程读写它。

### 并发与加锁

- IRQL：派链回调、取帧线程、看门狗定时器（都在 PASSIVE）。
- 状态机、看门狗计时状态与本 GPU、WARP 的 LUID 都由 `m_PolicyLock` 保护。4 台的派链回调可能并发；持锁时不调 IddCx、不写日志、不写文件。
- 执行动作（调 IddCx、写日志、写跨宿主记录文件）都在 `m_PolicyLock` 之外。
- 派链回调给出"新的 GPU 实例"时，在同一段 `m_PolicyLock` 里把"本 GPU"的 LUID 改为它；别台的取帧线程按"本 GPU"判跨宿主计数，不会在记账与改写之间读到旧 LUID。
- `RequestRenderAdapter` 的全部调用经专用锁 `m_SetRenderLock` 串行（锁序 `m_SetRenderLock` → `m_PolicyLock`）：在锁内按当前阶段重核目标（Gpu 阶段才请求本 GPU，Warp 阶段才请求 WARP，Critical 阶段不再改首选）、取目标 LUID，再调 `IddCxAdapterSetRenderAdapter`。后决定的请求一定后到达 IddCx，按旧阶段决定的本 GPU 请求不会盖掉别台刚发出的 WARP 请求。持这把锁调 IddCx 的依据：IddCx.h 中 `IDARG_IN_ADAPTERSETRENDERADAPTER` 的注释说它是首选项 [SDK: iddcx/1.10/IddCx.h:2806-2812]，开发板实测在派链回调里调用后约 10 ms 返回、系统约 3.6 s 后才再派链；由此判断这个调用不等派链回调 [推断]。

## VDP-DRV-RECOV-GPU GPU 实例账本与渲染适配器

### 触发条件

- 系统给某台显示器派交换链时，驱动收到 `RenderAdapterLuid`。

### 流程

1. 判断 `RenderAdapterLuid` 是不是本 GPU 的渲染适配器（判据见下文"本 GPU 与 WARP 的识别"）。`NoSetRenderAdapter` 只控制要不要调 `IddCxAdapterSetRenderAdapter`，不改变这个判断。
2. `GpuInstanceBook` 用 LUID 判断是不是新实例：同一 LUID 重复派链、TDR、dwm 重启都不算新实例；渲染适配器是 WARP 时不记。
3. 新实例且名额（`GpuInstancesPerHost`，缺省 3，0 表示不限）已用完：状态机进入 Warp，被放弃的实例不记。
4. 其它新实例：记一个实例，并在同一临界区里把"本 GPU"改为它；仍在 Gpu 阶段时把首选渲染适配器改为它（`RequestRenderAdapter` 在锁内重核阶段），写 `RENDER_REBIND`。LUID 没变时写 `GPU_INSTANCE`。

- 交换链在 WARP 上时，GPU 被移除不累计实例数；因此上限 3 时，第 4 次移除不会触及本宿主的交换链。
- 进入 Warp 后不再改回 GPU，直到宿主进程更换或虚拟显示器设备重启。

### 本 GPU 与 WARP 的识别

全驱动只有一份判据，代码在 `idd/rk3588idd.cpp` 的 `FindOurGpuLuid`、`IsOurGpuLuid`、`FindWarpLuid`。适配器初始化选卡、派链回调判断渲染适配器、0xE03 轮询找适配器三处都调用它们。

- 本 GPU 的候选：不带软件标志，D3DKMT 适配器类型为渲染适配器（`RenderSupported` 为 1，`IndirectDisplayDevice`、`ComputeOnly`、`SoftwareDevice` 为 0），且按它的 LUID 发 `0xE03 DISP_STATE` 读回本驱动的信封：回包有效（魔数 `RKG2`、码 `0xE03`、出参 200 字节、版本 1 或 2），或信封里带着本驱动的拒绝码（GPU 复位、判坏时处理函数照样写信封）。不看 DXGI 描述：描述是 INF 里的设备名，改名不影响认卡。D3DKMT 类型用来排除描述撞名的显示专用适配器与 IDD 适配器；类型查询失败时只按 `0xE03` 判。别家驱动不认这个私有 Escape，要么回错，要么不写缓冲，请求里的结果码与出参长度都是 0，核对不过。
- D3DKMT 类型查询失败时，该适配器只按 DXGI 判为候选。
- 本 GPU 是 DXGI 枚举顺序中的第一个候选。D3DKMT 查询失败的候选与核过的候选同等对待，不另设优先级。理由：三处调用无论枚举顺序如何都得到同一个 LUID；若核过的优先，查询失败的适配器排在前面时，派链回调与 0xE03 轮询会各认一个。
- `IsOurGpuLuid` 重新枚举一遍，与第一个候选比较。派链回调收到的 LUID 不是已记下的本 GPU 时用它判断，GPU 重启后的新实例由此认出。
- WARP：DXGI 描述为 `Microsoft Basic Render Driver` 且带软件标志，取枚举顺序中的第一个。
- 适配器初始化只把每个 DXGI 适配器写一行 `ADAPTER_ENUM`，结论写 `RENDER_SELECT`。

### 并发与加锁

- IRQL：派链回调（PASSIVE）。账本在 `m_PolicyLock` 下改。
- `m_OurLuid`、`m_bOurFound`、`m_WarpLuid`、`m_bWarpFound` 的读写都持 `m_PolicyLock`。派链回调用 `SnapshotAdapters` 一次取齐四个字段：4 台的派链回调可能并发，轮询的"晚找到"也会改它们。

## VDP-DRV-RECOV-FAIL 取帧失败计数

### 触发条件

- 取帧线程退出时，把退出码、D3D 设备移除原因、是否收到停止请求、是否取到过帧、活了多久交给 `ClassifySwapChainExit`。

### 流程

1. `ClassifySwapChainExit` 判定：
   - 收到停止请求：`Ignore`。
   - 取到过帧且活过 10 秒：`Reset`。
   - 退出码不是失败码（最高位为 0）：`Ignore`。
   - `0x887a0026` 且 D3D 设备完好：`Ignore`。
   - 其它：`Count`。
2. `RenderFailureBudget::OnExit` 按渲染适配器记账：换过渲染适配器时，旧线程的退出不记到新适配器上；`Reset` 清零，`Count` 在未满 4 次时加 1。
3. 派链时发现渲染适配器变了就从 0 重计。
4. 计数到 4 次后，下一次派链按状态机进入下一阶段。

- `0x887a0026` 且设备完好是系统重配拓扑时收回交换链，不是失败。开发板上 4 台到达时会出现两次这样的收回。
- 系统一直收回、一直收不到帧时，计数一直是 0，由停滞看门狗作为最后的处理。

### 并发与加锁

- IRQL：取帧线程退出路径（PASSIVE）。
- 计数与看门狗共用 `m_PolicyLock`；4 台的交换链线程可能同时退出、同时记账，计数在锁内完成。

## VDP-DRV-RECOV-WATCH 停滞看门狗与跨宿主记录

### 触发条件

- 显示路径由不活动变为活动，且没有交换链取帧。
- 交换链出错退出。
- 本驱动放弃一条交换链。
- 宿主进程启动（适配器初始化）。

### 流程

1. `StallWatch` 记录路径是否活动、几条链取到过首帧、是否在计时、计时起点与最近一条链结束的时刻。
2. 开始计时：路径变活动且没有取帧链；或交换链出错退出、当前未计时；或本驱动放弃一条交换链。计时跨过之后的派链，直到有交换链取到首帧。
3. 停止计时：任一链取到首帧；路径变为不活动；系统收回一条取到过帧的交换链（与它结束相隔不超过 1 秒）。路径不活动时，链结束与放弃都不开始计时。
4. 设备离开 D0 时，`OnD0Exit` 先在 `m_PolicyLock` 下按"路径不活动"报一次，再停看门狗定时器。D0 退出期间取帧线程因交换链被收回而出错退出，不开始计时，也不写 `WATCHDOG armed`。
5. 计时满 60 秒且路径活动、没有取帧链时，`WatchdogTick` 调 `OnStall`，状态机进入 Critical（名额内报严重错误，主码 0x10）。已在 Critical 时不再动作。
6. 跨宿主记录 `host_state.txt`：宿主启动时读入；本 GPU 上的链进取帧循环之前每宿主记一次 `hosts_without_frame`，在本 GPU 上取到首帧时清零；记录的 GPU 是本 GPU 且连续 3 个宿主没取到首帧时，新宿主从 Warp 开始。换宿主时先把次数与时刻写进同一个文件，再调 `IddCxReportCriticalError`。

- 看门狗不看帧间隔：桌面静止时 Windows 不提交新帧，取帧长时间回 `E_PENDING` 是正常的。
- 多台时按条计：一台的链结束不会清掉另外几台的取帧状态。
- 换宿主次数距上一次满 30 分钟，或 `GetTickCount64` 比记录的时刻小（开发板重启过），作废。

### 并发与加锁

- IRQL：看门狗定时器每秒一次，在 `m_PolicyLock` 下读状态并让状态机给出动作；写跨宿主记录、写日志与调 IddCx 在锁外。
- 跨宿主记录在锁内取一份，锁外写整份文件。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 日期 | 依据 |
|---|---|---|---|---|
| 失败恢复是一个分级状态机：Gpu → Warp → Critical | 参考页的分级表只有两级：硬件适配器上连续失败改软件适配器，软件适配器上连续失败报严重错误。一个状态机持有全部计数，派链回调只执行动作。 | 按开发板现象各加一套计数与判断：6 套计数、6 处 `IddCxAdapterSetRenderAdapter`，开关判断互不一致，同一宿主最多可回 6 次放弃。 | 2026-11-15 | learn "EvtIddCxMonitorAssignSwapChain Error Handling" |
| 软件适配器上也连续失败时报严重错误，受换宿主名额约束；名额用完写 `RECOVER_GIVEUP` 后仍然接收取帧 | 参考页第二行要求软件适配器阶段报严重错误；名额（30 分钟内 2 次）保证不会出现宿主进程反复重启。仍然接收而不返回错误码：派链回调回 ABANDON 以外的错误码时宿主进程被结束，进入约 5 秒一轮的重启循环（开发板实测；参考页与 IddCx.h 都没有写这一行为）。 | 停车（接收交换链但不建设备、不取帧，看门狗不再换宿主）：与参考页第二行相反，停车的那台永久没有画面。 | 2026-11-15 | learn "EvtIddCxMonitorAssignSwapChain Error Handling"；开发板实测 |
| 放弃计数只有一组，按台记，上限 3，这台取到首帧清零；到上限时 Gpu 阶段进入 Warp，WARP 上进入 Critical | 避免无限放弃循环（参考页称之为 endless loop），且不越过分级表第一行。IddCx.h 与 learn 文档都没有规定放弃次数的上限；3 是本驱动设的，数值沿用开发板上调定的值。按台记是因为参考页监视的是交换链的失败循环，4 台同时派链不是连续失败。 | 两套放弃计数各限 3 次；按宿主记一个计数（4 台时一次换 WARP 即用完）。 | 2026-11-15 | 开发板实测；learn "EvtIddCxMonitorAssignSwapChain Error Handling" |
| "已请求 WARP、系统还没有改派"单独处理：这段时间硬件适配器上的派链回 ABANDON，不计失败、不计放弃上限，只受 30 秒等待时限约束；超时报严重错误，主码 0x14 | 这些派链不是失败：系统只是还没有按新的首选重建交换链（开发板实测改派要 3.8 秒、4.5 秒，其间每台在旧 GPU 上派链两次）。计入放弃上限时每台用掉 3 次中的 2 次，系统再多派一次就会在 WARP 一帧都没试过时报严重错误。超时单列主码，与 WARP 上建设备或取帧失败（0x11）分开。 | 调大放弃上限：只推迟问题，派链次数仍决定结局；共用放弃计数（原做法）。 | 2026-11-15 | learn "EvtIddCxMonitorAssignSwapChain Error Handling"；开发板实测 |
| 目标没有变时不重复调 `IddCxAdapterSetRenderAdapter` | IddCx.h 写这个函数设的是首选项，调用时系统会尝试把现有交换链重建到指定的适配器上 [SDK: iddcx/1.10/IddCx.h:2803-2814, 4394-4407]；参考页分级表第一行只要求调一次。两处都没有要求系统改派之前反复调用。 | 等待期间每次派链再调一次（原做法：4 台时一次换 WARP 调 4 次，目标相同）。 | 2026-11-15 | IddCx.h；learn "EvtIddCxMonitorAssignSwapChain Error Handling" |
| 等待改派的时限取 30 秒 | 无参考：IddCx.h 与 learn 文档都没有写改派要多久。开发板实测 3.8 秒（1 台）、4.5 秒（4 台，最后一次放弃之后 4.4 秒）；30 秒留足余量，并短于停滞看门狗的 60 秒，系统一直派硬件适配器时先由这里判出。 | 不设时限：系统一直派硬件适配器时要靠看门狗，而看门狗只在没有派链时计时有意义。 | 2026-11-15 | 开发板实测 |
| 改派到达后系统又派回硬件适配器时，重新开始等待改派，不再调用 | 首选仍是 WARP，目标没有变；IddCx.h 写系统可以另选适配器。重新计时后仍受 30 秒时限约束。 | 每次再调一次。 | 2026-11-15 | [推断] |
| D0 退出开头把看门狗的计时状态记为"路径不活动" | D0 退出时本适配器的显示路径断电；开发板实测 D0 退出期间取帧线程因交换链被收回而自行出错退出，旧做法在看门狗停下之后仍写了 `WATCHDOG armed`。 | 看门狗停下之后再清零计时状态：不改原因，日志仍有误导。 | 2026-11-15 | 开发板实测；IddCx.h 中 COMMIT_MODES 的注释 |
| D0 退出时复位恢复状态机的适配器级状态（阶段、失败预算、各台放弃计数、等改派的一段）与配置代号，保留 GPU 实例账本、`hostArmed` 与跨宿主记录 | 前四项记的是旧适配器上的交换链与首选渲染适配器，旧交换链已随适配器收回；新适配器要在报显示器之前重新设首选渲染适配器，因此从 Gpu 阶段起，再由 `OnHostStart` 按跨宿主记录决定是否直接从 Warp 开始。后三项按宿主进程记，D0 往返没有换宿主。 | 不复位：D0 退出前已在 Warp 时新宿主仍按 Warp 请求软件适配器，原因写成跨宿主名额用完；已在 Critical 时新适配器没有首选渲染适配器；配置代号接着旧值加 1，与"初始化完成是第 0 代"的说法冲突。 | 2026-12-03 | 无参考，本驱动的设计 |
| 失败注入开关 `InjectWarpDeviceFailures`（软件键，缺省不存在即关） | 开发板上没有别的办法让 WARP 上建设备失败，"WARP 上失败 → 报严重错误 → 换宿主 → 新宿主首帧"这条路径无法验证。注入只把 WARP 上建好的设备判为失败，走与真实失败相同的 `OnNoDevice`。 | 用调试器改返回值：不能在每个新宿主上重复。 | 2026-11-15 | 无参考，本驱动的设计 |
| 没有可用的软件适配器时直接进入 Critical，不调 `IddCxAdapterSetRenderAdapter` | 参考页分级表第一行的前提是找得到软件适配器，表里没有写找不到时怎么办；下一级就是报严重错误。开发板实测第 4 个 GPU 实例之后只有换宿主能恢复，报严重错误正是换宿主。`{0,0}` 只表示"没有首选" [SDK: iddcx/1.10/IddCx.h:2806-2812]，不是请求软件适配器。 | 传 `{0,0}`；或继续在第 4 个 GPU 实例上接收。 | 2026-11-15 | [推断]；开发板实测 |
| 一个宿主进程最多接收 3 个 GPU 实例，第 4 个起改 WARP | 移除次数只在交换链位于被移除的 GPU 上时累计；交换链改到 WARP 后，第 4 次移除不会触及本宿主的交换链。 | 不设上限：第 4 次移除后本驱动不再收到交换链，dwm 反复崩溃，桌面中断约 70 秒。 | 2026-10-17 | 开发板实测 |
| 同一渲染适配器真失败 4 次进入下一阶段 | 参考页的示例判据是"1 分钟内 5 次"；4 次是开发板上调定的现值。 | — | 2026-10-28 | 开发板实测 |
| 系统收回交换链的 `0x887a0026` 不算失败 | 4 台到达时系统会收回刚派的链，设备完好；算失败会让 4 台在约 1 秒内退回 WARP。 | 所有非停止退出都记失败：4 台无法稳定工作。 | 2026-10-28 | 开发板实测 |
| 停滞看门狗 60 秒没有首帧才换宿主 | 开发板上正常的 GPU 移除恢复最长约 34 秒；25 秒会在正常恢复中途换宿主。 | 25 秒：正常恢复会被打断。 | 2026-10-17 | 开发板实测 |
| 30 分钟内最多换 2 次宿主；连续 3 个宿主没取到首帧时新宿主从 WARP 开始 | UMDF 最多重启 5 次；2 + 3 = 5，不超过名额，给真崩溃留余量。 | 每次都换：UMDF 名额耗尽后宿主被停用。 | 2026-10-17 | 维护者决定 |
| 跨宿主的两项计数合为一个文件 `host_state.txt` | 两项都是状态机的跨宿主输入，一次读入、一次写出。 | 两个文件分别读写。 | 2026-11-15 | 无参考，本驱动的设计 |
