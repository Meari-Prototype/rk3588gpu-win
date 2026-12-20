# 显示器报告的设计

- 文档号：`VDP-DRV-MON`。

本文件写虚拟显示器的槽位与标识、到达与离开、每台的模式副本与设计选择。

## 概述

驱动一次最多报 4 台虚拟显示器，每台占一个槽。槽号、台号与连接器号是同一个数；每台有自己的显示器对象、EDID 副本与模式副本。台数由 `Count` 决定，什么时候报告由启用策略决定；进入对账后，本模块负责把"每槽到达 / 离开"落到 IddCx 的对象上。

## VDP-DRV-MON-SLOT 槽位与标识

### 触发条件

- 适配器初始化时上报能力：`MaxMonitorsSupported` 固定 4，传输类型为 HDMI 类。
- 每台创建时按台号生成标识与 EDID。

### 流程

1. 适配器初始化 `InitAdapter` 报 `MaxMonitorsSupported = kSlotCount`（4），遥测友好名 `RK3588 Virtual Monitor`。初始化是异步的：`IddCxAdapterInitAsync` 返回后，完成回调 `IddAdapterInitFinished` 从适配器对象的上下文取设备上下文，因此调用返回后先存适配器句柄与上下文指针，再写日志，次序与微软示例相同 [参考: Windows-driver-samples/video/IndirectDisplay/IddSampleDriver/Driver.cpp:524-536]。
2. `CreateMonitor` 按台号取 ContainerId、连接器号与 EDID：`ConnectorIndex = Slot`，`MonitorType` 为 HDMI，`MonitorDescription` 为 128 字节 EDID。
3. ContainerId 用 4 个固定 GUID，前 15 字节相同，末字节为 `0x50 + 台号`。固定值让 Windows 按显示器集合恢复存过的拓扑。
4. EDID 的序列号是台号 + 1，显示器名是 `RK3588 VMon`、`RK3588 VMon 2`～`RK3588 VMon 4`。台号越界时按最近的边界处理。
5. 每台的显示器上下文保存台号、创建时的模式与 EDID。三个模式回调只读这份副本，不再读设备级的 `Mode`。

- `idd/ccd-topo.ps1` 的 `$IddContainers` 必须与驱动里的 4 个 ContainerId 一致，否则无法识别台号。
- `MaxMonitorsSupported` 固定 4 是能力上限；未报的槽在系统看来是"没接"，不是"上报了但没信号"。

### 并发与加锁

- IRQL：显示器创建与离开在对账工作（PASSIVE）。IddCx 的到达 / 离开没有 IRQL 限制。
- 槽位句柄用原子指针保存，对账工作与模式回调可以并发读。
- 每台的模式副本在创建时写入，之后不变；定时器线程改配置不修改已在场的台。

## VDP-DRV-MON-LIFE 到达与离开

### 触发条件

- 对账给出每槽动作时：初始化、连接掩码变化、配置变化。
- 显示器对象创建或离开。

### 流程

1. `ApplySlotPlan` 先对所有要离开的槽调 `Retire`，把它们标为离开中。前一台离开会改拓扑，系统可能给后面仍在离开流程中的台重派交换链；这些派链不再起线程，交换链留给各自的 `IddCxMonitorDeparture` 回收。
2. 再逐步执行：离开调用 `DepartMonitor`，到达调用 `CreateMonitor`。对账已把离开排在前面、按下标从大到小，到达按下标从小到大。每一步之前读一次设备的 D0 状态：D0 退出已开始就停在这里，写一行 `VMON reconcile stopped: D0 exit has begun after <已执行的步数> of <总步数> slot steps (<跳过的步数> skipped; the D0 exit clears the remaining slots without IddCx calls)`，被跳过的槽由 D0 退出清空，见下文"设备离开 D0 与再进入"。
3. `DepartMonitor` 先写 `MONITOR_STOP`，停取帧线程并等它退出；再写 `MONITOR_DEPART begin`，调用 `IddCxMonitorDeparture`。调用后显示器对象作废，下次到达重新创建。
4. `CreateMonitor` 用新的对象与 EDID 调 `IddCxMonitorCreate` 与 `IddCxMonitorArrival`。任一步失败只让该槽空着，写返回码与该槽的去向。到达的输出结构先清零；`IddCxMonitorArrival` 失败时 `MONITOR_ARRIVE` 行只写返回码与台号，不写未填写的 `OsAdapterLuid` 与 `OsTargetId`。
5. 到达失败的那台只清本驱动的槽位：不调 `IddCxMonitorDeparture`，不调 `WdfObjectDelete`，也不调其它 IddCx 函数。它从来没有到达，系统没有给它派交换链，也没有取帧线程；显示器对象是适配器的子对象，随适配器释放，释放时析构写一行 `MONITOR_CLEANUP slot=<n> processing_thread=0 …`。依据：`IddCxMonitorDeparture` 用于报一台已到达的显示器被拔下，调用后对象作废 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/iddcx-objects.md:53]；适配器在 UMDF 设备停止之前有效 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/iddcx-objects.md:32]，子对象随父对象释放是 WDF 对象模型的通常做法 [推断]；三个 IddCx 页都没有写到达失败时如何处置对象 [参考: ext-src/ms-ddi-iddcx-monitor/nf-iddcx-iddcxmonitorcreate.md:67-69]、[参考: ext-src/ms-ddi-iddcx-monitor/nf-iddcx-iddcxmonitorarrival.md:63-65]、[参考: ext-src/ms-ddi-iddcx-monitor/nf-iddcx-iddcxmonitordeparture.md:59-61]。到达失败的一行是 `MONITOR_ARRIVE slot=<n> failed: IddCxMonitorArrival returned 0x<返回码> (the monitor never arrived: it is not departed and its object is released with the adapter; the slot stays empty until the next reconcile)`。

- 到达失败不把整组算成"没报"：`reported` 仍表示"按 `Count` 该报的这几台"，单台失败不改这个事实。
- 重建时旧对象全部离开，新对象按新 `Mode` 重新生成 EDID；已在场的台不会读到改了一半的配置。
- 未查到的一点：失败的那台留着对象时，下一次对账对同一个槽再调 `IddCxMonitorCreate` 是否与同一个连接器号冲突。成功与否都由日志看出：成功照常到达，失败写 `MONITOR_CREATE slot=<n> failed` 与返回码，槽位照旧空着。

### 设备离开 D0 与再进入

设备停用、移除或睡眠时，WDF 调 `EvtDeviceD0Exit`（[SDK: wdf/umdf/2.25/wdfdevice.h:828-837]），本驱动在 `IddDeviceD0Exit` → `OnD0Exit` 里按以下顺序拆除：

1. 把看门狗的计时状态记为"显示路径不活动"（此后取帧线程出错退出不开始停滞计时，见[恢复](../recovery/design.md)的停滞看门狗一节）。停 2 秒定时器，等对账与 0xE03 采样两项工作做完；停看门狗定时器。此后没有别的线程改槽位、调 `IddCxMonitorCreate` 或 `IddCxMonitorDeparture`。等工作时排队而未开始的那一项被取消，不再运行（[网页: https://learn.microsoft.com/windows/win32/api/threadpoolapiset/nf-threadpoolapiset-waitforthreadpoolworkcallbacks] 的 `fCancelPendingCallbacks`），被取消的一项不会清掉自己的"进行中"标记。等完之后两项的标记都复位（`PollWork::Reset`）；不复位时 D0 再进入后对账不再派出。对账与采样看到 `OnD0Exit` 第一行置下的 D0 状态即停（见下文），所以这里最多等它们正在进行的一步。
2. 取空 4 个槽。对每台在场的显示器调 `Retire`：标为离开中，向取帧线程发停止请求（停止方 depart），不等。
3. 逐台 `StopForDeparture`：等线程退出。停止方是 depart，线程不删交换链。
4. 等交给设备上下文、尚未退出的取帧线程。
5. `VmonState::OnD0Exit` 清掉"已报"、0xE03 的序号与待到达；看门狗的计时状态清零；恢复状态机的适配器级状态复位——阶段回到 Gpu、失败预算清零、各台放弃计数清零、等改派的一段清空，宿主级状态（GPU 实例账本、本宿主已记过一次的标记、跨宿主记录）保留；配置代号归 0；适配器句柄置空。复位与看门狗计时在同一处、同一把 `m_PolicyLock` 下完成，理由与保留哪些字段见[恢复](../recovery/design.md)的"设备往返"一节。
6. 写一行 `D0_EXIT recovery reset for the next adapter: stage <复位前的阶段> -> Gpu, render failures <复位前的次数> -> 0, abandons <复位前四台的次数> -> 0, warp wait <复位前是否在等改派> -> 0; kept: GPU instances <已接收的实例数> (per host <名额>), host armed <本宿主是否已记过>; config generation <复位前的代号> -> 0`，写出复位前后的值。
7. 写 `D0_EXIT done`：清了几个槽、等了几条交出的线程。

- 第 1 步要等对账工作结束：对账访问槽位与 IddCx 显示器对象，不等就与第 2 步的清槽并发。D0 退出等驱动自己派出的工作结束是 WDF 驱动的通常做法 [推断]。等待前写一行 `D0_EXIT target=… (reconcile running=…, 0xE03 sample running=…) … waiting`，等完写 `D0_EXIT … stopped after <毫秒> ms`；卡住时开发板日志能看出 D0 退出停在这一步。
- 对账与采样见到退出即停。`OnD0Exit` 的第一行把 D0 状态置为"退出中"，早于第 1 步停定时器与等工作，两项工作之后读到的就是这个值：
  - 对账工作（`VmonApplyWork`）整项不做，写一行 `VMON reconcile skipped: D0 exit has begun (no config apply, no 0xE03 decision, no IddCx call)`。
  - 已经开始的对账在等本周期 0xE03 读数的那一段之后看到退出就返回，写一行 `VMON reconcile stopped: D0 exit has begun while waiting for the 0xE03 sample (no 0xE03 decision, no render adapter request, no IddCx call)`。这一段之后是首选渲染适配器请求与按连接掩码的到达、离开。
  - 执行槽位计划时每一步之前看一次 D0 状态，见到退出就停，写一行 `VMON reconcile stopped: D0 exit has begun after <已执行的步数> of <总步数> slot steps (<跳过的步数> skipped; the D0 exit clears the remaining slots without IddCx calls)`。
  - 采样工作（`VmonSample`）不开新的 D3DKMT 往返，只把这一项标成结束并通知对账，写一行 `VMON 0xE03 sample skipped: D0 exit has begun (no D3DKMT open or escape)`。
  因此 D0 退出最多等它们正在进行的一步。被跳过的离开：这台已标为离开中，槽里仍是它的句柄，第 2、3 步照常对它发停止请求并等线程退出，不调 IddCx；被跳过的到达：槽保持空，下一次 D0 进入的 `FinishInit` 按配置重新报。每项工作同一时刻至多一项在运行（`PollWork`），一次 D0 退出里每条新行至多出现一次。
- D0 退出属于反射器计时的关键请求：电源请求是关键请求，宿主为它启动内部计时器，缺省 60 秒 [参考: ext-src/ms-learn-umdf-power-timeouts/how-umdf-enforces-time-outs.md:16]；驱动在朝完成推进时反射器延长时限 [参考: ext-src/ms-learn-umdf-power-timeouts/how-umdf-enforces-time-outs.md:18]。超时之后反射器生成 WER 报告、结束宿主进程并尝试重启设备 [参考: ext-src/ms-learn-umdf-power-timeouts/how-umdf-enforces-time-outs.md:20]；未完成的 I/O 以 `STATUS_DRIVER_PROCESS_TERMINATED` 完成，设备被重启或停用 [参考: ext-src/ms-learn-umdf-power-timeouts/how-umdf-handles-driver-failures.md:22-23]、[参考: ext-src/ms-learn-umdf-power-timeouts/how-umdf-handles-driver-failures.md:48]。`EvtDeviceD0Exit` 是框架处理离开 D0 的电源请求时调的回调 [参考: ext-src/ms-learn-umdf-power-timeouts/a-device-enters-a-low-power-state-umdf.md:22-30]。停止码 `0x9F` 的参数 1 = 0x3 是"设备对象阻塞一个 IRP 太久"，该页没有写这一种的时限 [参考: ext-src/ms-learn-umdf-power-timeouts/bug-check-0x9f--driver-power-state-failure.md:30]；UMDF 驱动卡在 D0 退出时先到的是反射器 60 秒的宿主超时，结果是宿主被结束、设备重启，不是停止码 [推断]。
- 本驱动不给这些等待设超时，改为保证被等的工作在退出信号之后有界地结束。理由：超时之后只能带着仍在运行的线程与工作返回，没有参考说明这样安全——取帧线程与对账都用设备上下文与旧适配器的 IddCx 对象，D0 退出返回后下一次 D0 进入复用同一个设备上下文、建新适配器，留着它们运行就与新适配器的初始化并发。官方样例同样无限等待取帧线程 [参考: Windows-driver-samples/video/IndirectDisplay/IddSampleDriver/Driver.cpp:333-342]。逐项的上界：
  - 取帧线程：每轮开头看停止请求，等帧最多 16 ms（首次 100 ms）加一次 IddCx 取帧调用；退出路径只取 `m_PolicyLock` 的短临界区并写日志。
  - 对账：正在进行的一步，即一次 `IddCxMonitorDeparture`，或一次 `IddCxMonitorCreate` 加 `IddCxMonitorArrival`，或等这一台交出的取帧线程退出；等本周期 0xE03 读数最多 500 ms。
  - 采样：一次 D3DKMT 往返（打开适配器与 Escape）。
  - IddCx 与 D3DKMT 单次调用的上界由系统组件决定，未查到文档；IddCx 在电源转换中是否阻塞离开，也未查到文档。
- 拆除时不对旧的适配器与显示器句柄调 IddCx，不调 `IddCxMonitorDeparture`。
- 下一次 `EvtDeviceD0Entry` 重新 `InitAdapter`；`IddAdapterInitFinished` 重新选卡、读配置，`FinishInit` 按 Presence 重新报一组，并重新启动定时器与看门狗。
- 上述做法照样例 `IddSampleDriver`：每次 D0Entry 重新初始化适配器，每次初始化完成重新报显示器 [参考: Windows-driver-samples/video/IndirectDisplay/IddSampleDriver/Driver.cpp:267-277]。IddCx 在 D0 退出再进入时是否保留旧的适配器与显示器，未查到文档。`iddcx-objects.md` 只写适配器在 UMDF 设备停止之前有效 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/iddcx-objects.md:32]。
- 第 2 步用 WDF 取显示器对象的上下文，前提是显示器对象此时仍有效：显示器是适配器的子对象，D0 退出早于设备停止 [推断]。
- 派链回调交出旧线程时，取走与登记到设备上下文在显示器的 `m_ThreadLock` 同一临界区里完成（锁序 `m_ThreadLock` → `m_HandOffLock`）。第 2 步对每台取过一次 `m_ThreadLock`，此前交出的线程都已登记，第 4 步必然等到；此后再交出的只能是第 3 步已等它退出的线程。D0 退出返回时没有取帧线程在运行。
- 显示器对象的清理回调在这之后运行时，这台已没有线程，清理回调的"交给设备上下文"只作最后保护。清理回调写一行 `MONITOR_CLEANUP slot=<n> processing_thread=<0|1> d0=<in-d0|exiting|exited>`：`d0` 是设备当时处在 D0 退出的哪一步（`OnD0Exit` 开头记为 `exiting`，写 `D0_EXIT done` 之前记为 `exited`，`D0Entry` 记回 `in-d0`），作为清理与 D0 退出先后的直接证据。设备上下文析构时同样再等一次交出的线程，用于设备未经 D0 退出就被清理的情形（清理回调与派链回调里不能等线程：开发板实测会死锁）。

### 并发与加锁

- IRQL：对账工作（PASSIVE）。
- 槽位句柄交换用原子操作；`CreateMonitor` 发现槽里已有句柄时直接返回。
- 离开时先并行发出所有停止请求，再逐台等线程退出，等待时间不按台数累加。

## VDP-DRV-MON-MODES 模式回调与每台的副本

### 触发条件

- 系统解析显示器描述、查询缺省模式或目标模式时。

### 流程

1. `IddParseMonitorDescription` 收到的是这台创建时写入的 EDID。它没有显示器对象，取不到上下文，只能解析传入的 128 字节：校验头、校验和、版本，再取第一个详细时序的宽、高与像素时钟。EDID 不认得时按缺省模式报，不让虚拟显示器因解析失败而没有模式。
2. `IddMonitorGetDefaultModes` 与 `IddMonitorQueryModes` 从显示器上下文取这台自己的模式副本。
3. 三个回调都调 `PlanModeList`：输入 0 只回个数；输入不够回 `STATUS_BUFFER_TOO_SMALL`，一项不写；输入够则填满整表。解析监视器描述与缺省模式回调另给出首选下标；目标模式回调没有首选下标。
4. 监视器模式与目标模式用同一对纯函数、同一种刷新率写法（整数与 `/1`），系统取交集不会漏项。

- 每台的模式副本在 `CreateMonitor` 时写入。配置在定时器线程里变化时，已在场的台仍按创建时的 EDID 报模式。
- 解析监视器描述的路径随 EDID 决定；没有 EDID 时系统才采用 `GetDefaultDescriptionModes`，这条路径保留作防御。

### 并发与加锁

- IRQL：IddCx 回调上下文（PASSIVE）。
- 只读每台的模式副本与传入的 EDID，不改共享状态，不需要加锁。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 4 个固定槽，槽号 = 台号 = 连接器号 | 台数变化时系统看到的连接器位置稳定，窗口与拓扑恢复有固定标识。 | 每次按需分配连接器号：台数增减后位置会跳，显示器集合恢复不稳。 | 维护者决定 |
| ContainerId 与 EDID 序列号固定 | Windows 按显示器集合恢复存过的拓扑，标识必须跨次数不变。 | 每次开机生成新 GUID：系统会当成新显示器，存过的位置与缩放失效。 | 维护者决定 |
| 每台保存自己的模式与 EDID 副本 | 配置变化时已在场的台仍按创建时的 EDID 报模式，不会读到改了一半的配置。 | 模式回调读设备级 `Mode`：配置在回调中途变化时同一台会报出不一致的模式。 | 维护者决定 |
| 到达失败只让该槽空着，不每 2 秒重试 | 每 2 秒重试会让日志刷屏；下一次对账（掩码或配置变化）自然会补。 | 每周期重试失败槽：持续失败时日志无法阅读。 | 维护者决定 |
| 到达失败只清槽位，不调 `IddCxMonitorDeparture`、不删对象 | 这台从来没到达：系统没有给它派交换链，没有取帧线程；离开是给已到达的显示器报"拔下"、调用后对象作废；对象是适配器的子对象，随适配器释放，不需要单独处置。 | 调 `IddCxMonitorDeparture`（对一台没到达的显示器报离开）；`WdfObjectDelete`（对象生命周期归 IddCx）。 | `IddCx.h`；`iddcx-objects.md` |
| D0 退出时停定时器与线程、清空槽位，不调 IddCx；D0 再进入时重新初始化适配器并重新报显示器 | 样例每次 D0Entry 重新初始化适配器；本驱动另有长寿命的定时器与槽位，不随 D0 退出清掉时，再进入后旧句柄留在槽里，新适配器上不报显示器。 | 只在设备上下文析构时停定时器：拆除期间对账工作仍可能对已销毁的显示器调 IddCx。 | 样例 IddSampleDriver；IddCx 对象在 D0 再进入时的去留未查到文档 |
| D0 退出的等待：对账与采样见到退出即停，`Join`、`StopVmonPoll` 与 `JoinHandedOff` 照旧无限等待，不加超时 | D0 退出是反射器计时的关键请求，缺省 60 秒，超时后反射器结束宿主并尝试重启设备；被等的工作在退出信号之后有界地结束，等待最多持续正在进行的一步，不需要驱动自己再计一次超时。 | 给这几处等待加超时、超时后放弃等待：超时之后要带着仍在运行的线程与工作返回，它们用设备上下文与旧适配器的 IddCx 对象，没有参考说明这样安全；官方样例同样无限等待取帧线程。 | `how-umdf-enforces-time-outs.md`；样例 IddSampleDriver |
