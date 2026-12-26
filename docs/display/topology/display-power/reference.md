# 显示控制器电源组件的参考

本文件写开关、组件取值、日志行与计数器的含义。

## 注册表开关

| 开关 | 取值 | 缺省 | 生效时机 | 用法 |
|---|---|---|---|---|
| `Parameters\DisplayRtpm` | DWORD；1 = 报告显示组件，0 = 不报告 | 0 | 启动设备时读一次（`RkgDispReadRawSwitch`），原始值保存在 `Disp->Pwr.Rtpm` | 其它值按 0 处理，合表时写一行 `W`（对象、取值、组件数）。`GpuDisplay` 为 0 时按 0 传入；`VideoRtpm` 为缺省 2 或 0（驱动自管）时为保住视频按需表而不挂显示组件，当前仅在 `VideoRtpm = 1` 时报告 |
| `Parameters\VideoRtpm` | 0 关（0xE08 回填 0，仍按需上下电）、1 报告、2 驱动自管 | 2 | 启动设备时读一次 | 决定显示组件接在视频建出的组件之后（1）还是保留视频驱动自管表而不挂显示组件（0 或 2） |

两个开关都只在启动设备时读，改后要重载驱动。组件数在一次启动设备之内不变。

## 组件取值

| 项 | 值 |
|---|---|
| 类型 | `DXGK_POWER_COMPONENT_OTHER` = 5 |
| 映射 | 联合体全 0 |
| `Node` | `0xFFFFFFFF`（联合体全 0，不用节点序） |
| `StateCount` | 2 |
| `Flags` | `DriverCompletesFStateTransition` |
| `Name` | `Display controller`（名字编号 `0x40`） |
| GUID | `29c0d041-9f99-4620-bc91-343982996410` |
| `ProviderCount` | 0 |
| F0 | `TransitionLatency` 0、`ResidencyRequirement` 0、`NominalPower` 200 000 µW |
| F1 | `TransitionLatency` 12 000 000、`ResidencyRequirement` 10 000 000、`NominalPower` 0 |

F1 的两个时间以 100 ns 为单位：1.2 s 与 1 s。常量在 `driver/rtpm_common.h`（`RKG_RTPM_DISPLAY_*`）。

## 两种查询

| 查询 | 回答 |
|---|---|
| `NUMPOWERCOMPONENTS` | 合表后的报告的组件数。`DisplayRtpm` 不是 1 时与没有显示组件时相同 |
| `POWERCOMPONENTINFO` | 按组件序回答。显示组件序上填 `ComponentType = DXGK_POWER_COMPONENT_OTHER`、映射的联合体全 0、两个 F 状态、标志、名字与 GUID。组件序不小于报告数或入参长度不够时按视频模块的既有规则返回 `STATUS_INVALID_PARAMETER` 并写原因 |
| `SupportRuntimePowerManagement` | 报告的组件数不为 0 |

## 日志

前缀是 `disp.pwr:`。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.pwr: display power component reported as component <k> (DisplayRtpm <v>, VideoRtpm <v>, components <n>)` | I | 启动设备时报告了显示组件。`k` 是组件序，`n` 是表里的组件数 |
| `disp.pwr: display power component not reported (DisplayRtpm <v>, VideoRtpm <v>, components <n>)` | I | 没有报告（开关不是 1，或没有显示上下文） |
| `disp.pwr: device <指针>: Parameters\DisplayRtpm value <v> is not 0 or 1: treated as 0, no display controller component is reported (VideoRtpm <v>, <n> component(s))` | W | 开关取值非法。只写第一次 |
| `disp.pwr: control started (DisplayRtpm <v>, display component index 0x<序>, active reference <taken\|already held>, idle <paired in the same call\|not called>)` | I | `STARTED` 的处理结果。全部输出都关时同一调用里先取后放 |
| `disp.pwr: control started at IRQL <n> (object display controller, PwrStarted 1, PwrStopped 0, PwrHeld <n>, component 0x<序>): the active reference is taken by the next light-up path (DxgkCbSetPowerComponentActive needs PASSIVE_LEVEL)` | W | 高于 PASSIVE 的 `STARTED`：只记状态，引用留给下一次点亮 |
| `disp.pwr: control stopped (display component index 0x<序>, the active reference <is paired here\|was not held>): no runtime power callback is called after this` | I | PASSIVE 的 `STOPPED`：当场配对之后记"已停" |
| `disp.pwr: control stopped at IRQL <n> (object display controller, PwrStopped 1, PwrStarted 0, PwrHeld <n>, component 0x<序>): a KMUTEX cannot be taken above PASSIVE_LEVEL, so the active reference is not paired and no runtime power callback is called after this` | W | 高于 PASSIVE 的 `STOPPED`：不配对、不调回调 |
| `disp.pwr: control <started\|stopped> (DisplayRtpm <v>, display component index 0x<序>: not reported, no power runtime callback is called)` | I | 没有报告组件时的控制请求：只记状态 |
| `disp.pwr: control <started\|stopped> on device <指针>, but there is no display context: ignored` | W | 没有显示上下文 |
| `disp.pwr: active (<来由>) waited <ms> ms` | I | 取到引用之后等到了"在 F0"。来由是调用点的英文标签（`port power on`、`commit vidpn`、`hpd link rebuild`、`display reset` 等） |
| `disp.pwr: active (<来由>): not called in the <adapter power irp\|F state ddi> (PwrHeld 0, PwrPdOff <n>, component 0x<序>): the light-up that needs F0 is queued to a work item that takes the reference after the irp returns` | I | 适配器回 D0 的电源 IRP 里没有持有引用：不调 `Active`，恢复排给工作项。之后应有同一来由（`power D0`）的 `active (power D0) waited <ms> ms` |
| `disp.pwr: power D0: the deferred light-up is already queued (PwrUpQueued 1): it runs once more when it finishes` | I | 上一次推迟的恢复仍在排队或执行时又回了一次 D0：合并，例程收尾时再走一遍 |
| `disp.pwr: power D0: the deferred light-up is not queued, the device is stopping (PwrStopping 1): the display stays as it is until the next start device` | W | 停设备进行中，不再排推迟的恢复 |
| `disp.pwr: power D0: no driver object registered by DriverEntry (RkgDispDriverObject() = NULL): the deferred light-up has no work item, the display is not re-taken over at this D0; the next child D0 or commit lights the ports` | W | `DriverEntry` 没有登记本驱动的驱动对象（只有主机单测走到这一支）：不分配工作项，本次 D0 不重新接管 |
| `disp.pwr: power D0: the deferred light-up work item could not be allocated (driver object <指针>): the display is not re-taken over at this D0; the next child D0 or commit lights the ports` | E | 推迟恢复的工作项分配失败。本次 D0 不重新接管 |
| `disp.pwr: stop device: the deferred power D0 light-up is still running after 4000 ms (PwrUpQueued 1, PwrHeld <n>): the stop waits until it exits` | W | 停设备等推迟的恢复超过 4 s：继续等，不在它仍在运行时拆除 |
| `disp.pwr: active (power D0): PwrLock is held by another thread in the adapter power irp (it may be waiting in DxgkCbSetPowerComponentActive for this D0): the light-up is queued to the work item without sampling PwrHeld (component 0x<序>)` | I | 回 D0 的电源 IRP 试取 `PwrLock` 没取到：不等，按推迟处置。持锁的一方可能是上一次推迟的恢复，它停在 `Active` 里等本次 D0 |
| `disp.pwr: active (power D0): not called, the adapter left D0 before the deferred light-up ran (PwrAdapterDown 1, PwrHeld <n>, component 0x<序>): nothing is written, the next D0 queues the light-up again` | I | 推迟的恢复执行时适配器已进 D3：不调 `Active`、不写寄存器，下一次回 D0 重新排 |
| `disp.pwr: power D3: the deferred power D0 light-up has been in DxgkCbSetPowerComponentActive for <ms> ms (PwrUpQueued 1, PwrUpInActive 1, PwrHeld <n>, waited <ms> ms in total): nothing is written yet, the D3 continues without it; when active returns it finds PwrAdapterDown 1 and writes nothing` | W | 适配器进 D3 时推迟的恢复停在 `Active` 里累计 4 s：它还没有写寄存器，D3 不再等；`Active` 返回时它判放弃 |
| `disp.pwr: power D3: the deferred power D0 light-up is still running outside DxgkCbSetPowerComponentActive after <ms> ms (PwrUpQueued 1, PwrUpInActive 0, PwrHeld <n>, PwrPdOff <n>): it may be writing display registers, the D3 waits until it exits` | W | 适配器进 D3 时推迟的恢复不在 `Active` 里、4 s 仍没退出：D3 继续等它退出（只写一次）。日志停在这一行时例程挂住了 |
| `disp.pwr: power D3: the deferred power D0 light-up exited after <ms> ms, the D3 continues` | I | 上一行之后例程退出，带 D3 一侧的总等待时间 |
| `disp.pwr: active (power D0) returned after the adapter left D0 (PwrAdapterDown 1, PwrHeld 1, component 0x<序>): nothing is written, the reference is kept and the next power D0 lights up in the irp` | I | 推迟的恢复调 `Active` 期间适配器进了 D3：不等 F0、不写寄存器，引用留着，下一次回 D0 的 IRP 判已持有、在 IRP 里点亮 |
| `disp.resume: power D0: acquire (in the power irp, the light-up is deferred): status 0x<值> w <宽> h <高> pitch <跨距> fmt <格式> pa 0x<地址> target <n> acpi <n>` | I | 推迟时在电源 IRP 里取的接管回执，只记日志。工作项不再取回执 |
| `disp.vidpn: visibility (power D0, after the power irp): source <n> was already set visible by the os: its planes are left to SetVidPnSourceVisibility` | I | 推迟的恢复结束时系统已打开这个源：不关它的平面 |
| `disp.pwr: active (<来由>): the display component is not in F0 after <ms> ms (PwrFApplied F<n>, component 0x<序>): the light-up continues and the window bind refuses while the window power domains are off` | E | 等 F0 超时（2 s）。点亮继续；窗口绑定核对自己会拒绝 |
| `disp.pwr: active (<来由>): the DxgkCbSetPowerComponentActive callback is <present\|not present> (device handle <指针>), component 0x<序>: the reference is recorded without the callback` | E | 系统没有给回调（不应发生）。引用只记在软件里 |
| `disp.pwr: display controller idle (<port 0 …, port 1 …, target 2 …>; <来由>, component 0x<序>): the active reference is released` | I | 放掉引用。三个字段各是 `off`、`no monitor`、`lit`、`connected, not lit` 之一 |
| `disp.pwr: display controller idle (<…>; <来由>): the DxgkCbSetPowerComponentIdle callback is <present\|not present> (device handle <指针>), component 0x<序>: the reference is cleared in software only` | E | 没有 Idle 回调（不应发生） |
| `disp.pwr: F<旧> -> F<新> done in <µs> us (SYS_PD_CTRL 0x<值>, SYS_STATUS0 0x<值>, <n> poll timeout(s))` | I | F0 完成：五个窗口电源域按五笔写 0（不看读回）。`<旧>` 是切换前的已生效状态 |
| `disp.pwr: F<旧> -> F1 done: the cluster power domains are off (switched off with the last port before its standby; SYS_PD_CTRL 0x<值>, SYS_STATUS0 0x<值>), nothing is written` | I | F1 完成：四个 Cluster 域已在关停最后一个口时关掉，F1 不写寄存器 |
| `disp.pwr: F<旧> -> F1 done: <the cluster power domains are on\|only some cluster power domains are off> (SYS_PD_CTRL 0x<值>, SYS_STATUS0 0x<值>, PwrPdOff <n>): nothing is written, a power down only takes effect on a frame start of an outputting video port and every port is in standby (this reason is logged once)` | I | F1 完成而域没关：不写寄存器（没有帧起点，写了不生效）。同一判定只写第一次 |
| `disp.pwr: <域>: SYS_STATUS0 bit 0x<位> did not become 0 after <次数> poll(s) (SYS_PD_CTRL 0x<值>, SYS_STATUS0 0x<值>, written 0x<值>): the next domain is written anyway (logged once per domain, later timeouts are counted)` | E | 开电时某一位轮询超时（每位最多 50 ms）。继续下一位，`PwrPdOff` 置 1；同一位只写第一次 |
| `disp.pwr: power on: the power down written for domains 0x<位> did not take effect within 50000 us (SYS_PD_CTRL 0x<值>, SYS_STATUS0 0x<值>, <n> poll(s)): the domains are written on anyway (this reason is logged once)` | W | 开电之前等本驱动写过的关电落定，50 ms 没等到；仍写 0 开电 |
| `disp.pwr: port <n> power off: cluster power domains 0x<位> off before the standby in <us> us (SYS_PD_CTRL 0x<值> -> 0x<值> with the port cfg_done of vp<n>, SYS_STATUS0 0x<值>, <n> poll(s))` | I | 关停最后一个出帧的口：窗口挂在本口上的 Cluster 域随本口 `CFG_DONE` 在帧起点关掉，随后写待机 |
| `disp.pwr: port <n> power off: no cluster power domain is switched off before the standby: <原因> (SYS_PD_CTRL 0x<值>, SYS_STATUS0 0x<值>, vp<n> outputting <n>, another port outputting <n>; this reason is logged once)` | I | 整次不关。原因是 `this video port is not outputting, a power down would never take effect`、`another video port is still outputting`；同一原因只写第一次。`DisplayRtpm` 不是 1 时不写这一行，也不动电源域 |
| `disp.pwr: port <n> power off: <域> is left on: <原因> (window attached to vp<n>, this port is vp<n>; SYS_PD_CTRL 0x<值>, SYS_STATUS0 0x<值>, OVL_PORT_SEL last written 0x<值>, cluster windows enabled 0x<值>; this reason is logged once for this domain)` | I | 某个 Cluster 域不关。原因是 `the cluster window is attached to another video port, whose frame start would be needed`、`the cluster window is still enabled`、`a child cluster domain stays on, the parent cluster 0 cannot go off first`；同一域同一原因只写第一次。本板缺省归属下 `cluster 0` 一行属正常 |
| `disp.pwr: port <n> power off: the power down 0x<值> (domains 0x<位>) with the port cfg_done could not be sent (vop2 mapped <n>, bad writes <n>): not polled, the domains are treated as on (PwrPdOff <n>; this reason is logged once)` | W | 关电位与 `CFG_DONE` 没能发出：不轮询，`PwrPdOff` 还原 |
| `disp.pwr: port <n> power off: cluster power domains 0x<位> did not switch off within 50000 us after the port cfg_done of vp<n> (SYS_PD_CTRL 0x<值>, written 0x<值>, SYS_STATUS0 0x<值>, want 0x<值>, <n> poll(s), OVL_PORT_SEL last written 0x<值>): the request is left as written and the standby is written; the next power on waits for it first (this reason is logged once, later timeouts are counted)` | W | 关电没在 50 ms 内生效：请求留着，待机仍然写；下一次开电先等它落定 |
| `disp.pwr: <来由>: window power domains on in <us> us (the F state record is not changed): SYS_PD_CTRL 0x<值> -> 0x<值>, SYS_STATUS0 0x<值>, <n> poll timeout(s)` | I/W | 点亮之前（来由 `port power on`、`commit vidpn` 等）、停设备（`stop device`）、复位（`display reset`）或关电超时之后（`cluster power down timed out`）打开五个域；有超时时为 W |
| `disp.pwr: F<n> requested on device <指针>, but the display component is not reported (index 0x<序>): the request completes without touching the hardware` | W | 系统请求一个没报告的组件（不应发生），仍完成一次 |
| `disp.pwr: F<n> requested on component 0x<序>, but the display component has only F0 and F1: the request completes without touching the hardware` | W | 状态号不是 F0/F1 |
| `disp.pwr: F<n> requested while the device is stopping (PwrStopping <n>): the request completes without touching the hardware` | W | 停设备期间到达的请求：当场完成 |
| `disp.pwr: F<n> requested at IRQL <n> before the work item was allocated: the request completes without touching the hardware (the work item is allocated on the PASSIVE start path and at STARTED)` | W | 工作项没有分配，而请求不在 PASSIVE：同步完成，不在请求路径上分配 |
| `disp.pwr: F<n>: the device is stopping, the transition completes without touching the hardware (PwrStopping <n>, SYS_PD_CTRL 0x<值>)` | W | 工作项开始执行时设备已在停止 |
| `disp.pwr: no driver object registered by DriverEntry (RkgDispDriverObject() = NULL): no F state work item, the system requests complete without touching the hardware (the same reason is only counted after this)` | W | `DriverEntry` 没有登记本驱动的驱动对象（只有主机单测走到这一支）：不分配工作项，之后每个请求同步完成 |
| `disp.pwr: the F state work item could not be allocated (driver object <指针>): the system requests complete without touching the hardware (the same reason is only counted after this)` | W | 工作项分配失败。之后每个请求同步完成，不写寄存器 |
| `disp.pwr: the F state work item is still queued after <ms> ms; it is not freed, the context teardown checks it again (PwrQueued <n>, PwrStopping 1)` | W | 停设备等不到工作项退出：不释放，拆除上下文时再核对一次 |
| `disp: context kept: the display F state work item has not exited (PwrQueued <n>), so the vop2 and port windows stay mapped and the context is leaked on purpose (display context leaks <n>)` | E | 拆除上下文时工作项仍在队列里或仍在执行：不解映射、不放上下文 |
| `disp.pwr: the device stops while the display component is in F1: the F state record is set back to F0 (PwrPdOff <n>, SYS_PD_CTRL 0x<值>, SYS_STATUS0 0x<值>)` | I | 停在 F1 时把记录改回 F0、置事件，不写寄存器。域关着时之前已有一行 `stop device: window power domains on …` |
| `disp.pwr: window block access skipped (<路径>): the cluster power domains are off or switching (SYS_PD_CTRL 0x<值>, PwrPdOff 1); the caller keeps its records only (reason logged once per path, later skips counted)` | I | Cluster 域关着时跳过窗口块。路径是 `cursor`、`color table`、`display state read`、`interrupt read-back`、`multi-plane`；每类只写第一次，DIRQL 的跳过不写 |
| `disp.pwr: window block access skipped (stop and write back, <来由>): window <号> (<名>) is in a power domain that is off (<原因>; SYS_STATUS0 0x<值>, SYS_PD_CTRL 0x<值>, PwrPdOff 1); the window does not scan, its registers are neither read nor written and it counts as closed (reason logged once, later skips counted)` | I | 停设备开电超时之后，快照写回（来由 `stop` 等）、桌面换回 ESMART2 或交回核对（`iommu handback`）遇到关着的 Cluster 域；只写第一次 |
| `disp.mode: port 0 item skipped (<来由>): block <n> slot <n> off 0x<偏移> …, the cluster power domain of this window is off: the window does not scan, the item is neither read nor written (block window 0x0); …` | W | 同上，快照写回跳过的 Cluster 项；计入写回那一行的 skipped，不算失败 |
| `disp pwr counts: active <n>, idle <n>, f1 <n>, f0 <n>, wait timeouts <n>, poll timeouts <n>` | I | 停设备的汇总行。只在报告了组件时写 |

## 计数器

| 计数器 | 含义 |
|---|---|
| `Disp->Pwr.PwrActiveCount` | 调出 `DxgkCbSetPowerComponentActive` 的次数 |
| `Disp->Pwr.PwrIdleCount` | 调出 `DxgkCbSetPowerComponentIdle` 的次数（含回调缺失时只记软件的那一次） |
| `Disp->Pwr.PwrF1Count` / `PwrF0Count` | 完成 F1 / F0 切换的次数（含域没关、只记录的那一次 F1） |
| `Disp->Pwr.PwrWaitTimeouts` | 等"在 F0"超时的次数 |
| `Disp->Pwr.PwrPollTimeouts` | 轮询 `SYS_STATUS0` 状态位超时的次数（开电的每一位，与关停时关电的那一次） |
| `Disp->Pwr.PwrWinSkips` | Cluster 域关着时跳过窗口块的次数（全部路径合计） |
| `Disp->Pwr.PwrWorkFail` | 工作项分配失败的次数（第一次写原因） |

`PwrActiveCount` 与 `PwrIdleCount` 在正常配对下相等。系统没有给 `Active` 回调时 `active` 不增而引用仍记在软件里，之后配对时 `idle` 仍增，因此 `idle` 可能比 `active` 多一；这一支写一行 `E`。
