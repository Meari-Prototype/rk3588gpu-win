# 上下文挂起恢复与引擎复位的设计

本文件写挂起与恢复怎样让组离开、回到 CSG 槽，ack 与超时怎样收尾，挂起完成中断带哪个句柄，一次性开关 `HwSch` = 2 怎样工作，以及硬件调度下的引擎复位与恢复比单引擎复位多做什么。

## 概述

| DDI | 谁在等 | 驱动做什么 | 结果 |
|---|---|---|---|
| `SuspendContext` | 系统等完成中断 | 在槽且预留区可达时发 CSG `SUSPEND`；不可达时推迟；离槽组只置标记 | `STATUS_PENDING` 或 `STATUS_SUCCESS`；确认后报 `SUSPEND_CONTEXT_COMPLETED`，带建上下文时系统给的运行时句柄 |
| `ResumeContext` | 不等 | 清标记，叫醒调度线程 | `STATUS_SUCCESS`；有作业的组下一次绑槽按 `RESUME` 接回 |
| `ResetHwEngine` | 系统等返回 | 判死原因是固件 ping 超时或 CSG 应答超时时在本 DDI 内自行复位，其余调单引擎复位核心；复位后作废受影响组的硬件上下文 | `STATUS_SUCCESS` 或 `STATUS_UNSUCCESSFUL` |
| `ResumeHwEngine` | 系统等返回 | 判条件、ping 固件、叫醒调度线程 | 同上 |

组上的系统挂起字段是四个：`SuspOsSuspended`（挂起标记）、`SuspOsCtx`（完成中断要带的运行时句柄）、`SuspOsFence`（挂起栅栏）、
`SuspOsResume`（完成之前收到恢复）。"有一笔系统挂起待完成"不在组上，看组所在槽的挂起请求记录（`RKG_CSG_SLOT.Susp`）的
`RKG_SUSP_OS` 位；发出时刻为 0 表示预留区不可达、尚未发请求。记录与换出、轮转、抢占共用，规则见
[槽位调度的设计](../../scheduling/slot-scheduling/design.md#suspend-序列与挂起请求记录)。绑定扫描看 `SuspOsSuspended`。日志里的上下文写驱动句柄，
取组上的 `SchedLogContext`（建上下文时回给系统的那个句柄，与系统调这两个 DDI 时给的句柄相同）。

## KMD-HWS-SUSP-CTX 上下文的挂起与恢复

### 触发条件

当系统调 `SuspendContext` 或 `ResumeContext`（都在 `PASSIVE`），或调度线程每轮推进挂起请求时，进入这一节。

### 流程

1. 句柄解析：先按 `RKG_HWCTX` 的魔数认，再按 `RKG_CONTEXT` 的魔数认。两种都认；不认识或属于另一适配器时返回 `STATUS_NOT_IMPLEMENTED`（`RkgHwqDdiReturn` 的换算）并写原因。句柄认得但没有组（系统上下文、GDI 空上下文）时按"已经不在运行列表上"返回成功，每个 DDI 只写第一次。认得的句柄同时取出建上下文时系统给的运行时句柄：`RKG_CONTEXT` 的 `hRtContext`（`DXGKARG_CREATECONTEXT.hContext` 的入参）、`RKG_HWCTX` 的 `hRtHwContext`（`DXGKARG_CREATEHWCONTEXT.hHwContext` 的入参），交给发送路径。
2. 现场判定：`RkgHwqSuspendPlan` 按四个输入定动作，判定顺序是"已有系统挂起待完成""已挂起""是否在槽"：

| 输入 | 动作 | 结果 |
|---|---|---|
| 已有系统挂起待完成（记录上有 `RKG_SUSP_OS` 位，已发或推迟） | 不重发 | `STATUS_PENDING`；新栅栏更大时改记新栅栏，完成时报较大的那个 |
| 已挂起 | 只返回成功 | 不重复置标记 |
| 不在槽 | 置标记 | `STATUS_SUCCESS` |
| 在槽、换出或抢占已发出 `SUSPEND` | 置 `RKG_SUSP_OS` 位，并入那一笔 | `STATUS_PENDING` |
| 在槽、预留区不可达 | 只置 `RKG_SUSP_OS` 位，不发请求 | `STATUS_PENDING` |
| 在槽、预留区可达 | 置位并发 CSG `SUSPEND` | `STATUS_PENDING` |

3. 发送路径：持 `HwGate` 共享与 `SchedLock`。硬件不可用、引擎不在 `READY` 或已判死、组已不是 `ACTIVE` 时不发，按已挂起收、返回成功：判死期间调度线程不处理固件事件，发出去的请求等不到处理。其余在槽组记下运行时句柄与栅栏，经 `RkgCsgSuspendRequestLocked` 置 `RKG_SUSP_OS` 位：已有 `SUSPEND` 在途时并入；否则先过 `RkgGroupSuspendGateLocked`（原因 `RKG_RG_CAUSE_OSSUSP`），可达时只改这个槽 CSG 输入页的状态域为 `SUSPEND`、不改 `prog`，写 CSG 门铃寄存器，记发出时刻；不可达时只置位。返回 `STATUS_PENDING`，放锁后叫醒调度线程（`RKG_WAKE_SUSPEND`）。
4. 推进与收尾：调度线程每轮在 `SchedLock` 下推进全部槽的记录（`RkgSchedSuspendPollLocked`）。推迟中的系统挂起按 `RkgResvOsSuspendDeferPlan` 判定：

   | 条件（按此顺序） | 动作 |
   |---|---|
   | 组不是 `ACTIVE` | 清 `RKG_SUSP_OS` 位，报完成；槽留给原来的收尾路径 |
   | 推迟期间已调 `ResumeContext` | 清位、报完成；组留在槽上运行，不再挂起 |
   | 预留区已可达 | 发出 `SUSPEND`，之后按已发出的请求推进 |
   | 其余 | 继续等；调度线程等事件的上限是 10 ms |

   已发出的请求按槽位调度的统一规则推进：确认后同步组状态、收残留事件、解绑离槽、重排在槽组的固件优先级，再报完成中断
   （`RkgCsgSuspReportLocked`）。先解绑、后报完成；唯一例外是系统已在推迟期间调 `ResumeContext`，此时上下文已恢复，组留在槽上
   `[推断]`。重排只跳过确实有状态转换在途的槽，推迟的组没有挂起状态转换，不排除。优先级重排规则见
   [优先级带与调度属性](../priority-bands/design.md)的“取槽次序与焦点让出”。
5. 完成中断：`RkgHwqReportSuspendCompleted` 先按 `RkgHwqSuspendReportPlan` 判定，再经 `RkgNotifyInterrupt` 的同步例程报 `DXGK_INTERRUPT_SUSPEND_CONTEXT_COMPLETED`，`hContext` 填运行时句柄，栅栏填记下的栅栏。返回三种结果：送出去了、被引擎复位窗口压住（组上置待补报标记，`ResumeHwEngine` 关窗之后补报）、按计划不报。细节见下一节"完成中断的句柄"。
6. 上限与致命错误：固件确认上限是 4100 ms（kbase 等 CSG 挂起用的 `csg_suspend_timeout_ms`：固件 4000 ms 加主机余量 100 ms，`RKG_CSG_SUSPEND_TIMEOUT_US`）[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mali_kbase_config_defaults.h:282-302]，与换出、抢占同一个值。槽上有待处理的 CS 致命错误或故障时只终止这个 CSG，组的包带错完成，引擎照旧可用；到上限仍未确认时照 `panthor_sched_suspend` 改为终止这个 CSG，TERMINATE 也不确认时排复位（原因 `CSG_ACK_TIMEOUT`）[参考: linux/panthor/panthor_sched.c:2849-2902]。组终止并解绑后同样报挂起完成：组已不在 GPU 上执行，满足"挂起"的含义，不报的话系统再也等不到这次挂起。TERMINATE 不确认、组留槽等复位时不报：引擎已判死，复位作废这些硬件上下文。
7. 恢复：`ResumeContext` 在 `SchedLock` 下清挂起标记。系统挂起尚未完成时只记恢复意图（`SuspOsResume`）；完成时仍然解绑、报完成，但不置挂起标记，下一轮绑定扫描按 `RESUME` 把组接回。挂起仍在推迟时同样记恢复意图，调度线程随后清位、报完成，组留在槽上，无需等一笔尚未发送的请求。没有在等完成时同时清句柄与栅栏。放锁后叫醒调度线程。
8. 等完成期间不修改这个组：绑定扫描跳过有挂起标记的组；换出、按 VM 整组换出与向环里写作业都跳过有挂起请求的组。中途抢占并入同一笔请求，不重发。推迟期间同样不向环里写新作业，但固件优先级重排不跳过该槽，因为尚未开始挂起状态转换。

### 完成中断的句柄

系统在中断级解析 `SUSPEND_CONTEXT_COMPLETED` 的 `hContext`，把它当作系统自己的对象，不当作驱动句柄。依据是 dxgmms2.sys（10.0.26100.9444）的反汇编：

- `VidSchDdiNotifyInterruptWorker` 遇到类型 17（`SUSPEND_CONTEXT_COMPLETED`）且适配器打开了硬件调度时，调 `VidSchiProcessIsrSuspendContextCompleted`。
- 后者从 `hContext` 指向的句柄对象取出调度器的上下文对象，再由它取出节点与节点序号，然后把调度器上下文与栅栏挂进 DPC 队列。挂进之前先查节点的复位状态：适配器节点位图里该节点的位为 1、或节点状态字为 1 时静默丢弃；状态字为 2（`ResetHwEngine` 成功返回之后、系统调 `ResumeHwEngine` 之前）时蓝屏 `0x119`（子码 `0x10`），规则见 [TDR 与引擎复位 › 硬件调度下的复位窗口与整卡收尾](../../../external/dxgkrnl/tdr.md#硬件调度下的复位窗口与整卡收尾)。
- DPC 里的 `VidSchiProcessSuspendContextCompletedDpc` 把报来的栅栏与这个上下文最近一次请求的栅栏、上一次报来的栅栏比较：不大于上一次报来的栅栏时忽略；大于请求的栅栏时蓝屏 `0x119`（子码 `0x11`）；其余记下进度，等于请求的栅栏时这次挂起完成，小于时系统继续等。
- 句柄对象里的调度器上下文由 `VidSchiCreateHwContextInternal` 写入：系统为每个上下文分配一个 16 字节的句柄对象，依次存系统的上下文对象与调度器的上下文对象。驱动报 WDDM 2.5 以上时，这个句柄对象就是建上下文时系统交给驱动的运行时句柄（dxgkrnl.sys 同一版本的 `DXGCONTEXT::Initialize` 把它作为 `DXGKARG_CREATECONTEXT.hContext` 的入参，析构时释放它）。

因此完成中断必须带运行时句柄。带驱动句柄时，系统在驱动对象里存调度器上下文的位置读到的是本驱动的设备指针，再在设备对象里存节点的位置读到 `DXGKRNL_INTERFACE` 开头的 `Size` 与 `Version` 两个 32 位字段，拼成的值不是有效地址（开发板实测接口 `Size` 576、`Version` 0x11007，拼出 `0x0001100700000240`），在中断级访问它，整机复位。`CreateHwContext` 建的上下文按同一规则带 `hRtHwContext` `[推断]`：反汇编里没有 `DXGCONTEXT` 的路径同样分配 16 字节句柄对象并把调度器上下文写进去，但没有在开发板上走过。

`RkgHwqSuspendReportPlan` 按以下顺序判定，只有最后一行报：

| 条件 | 判定 | 原因 |
|---|---|---|
| 组的 `Destroyed` 已置 | 不报，写 `W` | `DestroyContext` 之后系统释放句柄对象，中断级会读到已释放的内存 |
| 运行时句柄为空 | 不报，写 `E` | 系统会读地址 8 |
| 运行时句柄等于驱动句柄 | 不报，写 `E` | 取错了句柄，系统会读非法地址 |
| 其余 | 报 | — |

不报时这次挂起停在"已发、未完成"，由系统的超时检测收尾，代价远小于在中断级读非法地址。整卡复位与上下文作废时不必补报：系统在 `VidSchiRundownHardwareContext` 里自己把在途的挂起请求按完成了结，之后晚到的同值上报被 `VidSchiProcessSuspendContextCompletedDpc` 忽略。

引擎复位窗口里的挂起完成由上报门控（`RkgHwqWinPlan`，见[硬件队列提交与进度栅栏 › 引擎复位窗口里的上报](../hwq-submit/design.md#引擎复位窗口里的上报)）压住：窗口里报出的 `SUSPEND_CONTEXT_COMPLETED` 会被系统静默丢弃，或在节点状态字为 2 时以 `0x119`（子码 `0x10`）终止系统。可能落进窗口的上报点是 `driver/group.c` 的 `RkgGroupKillLocked`（它只在 `Eng->Tdr.Active` 为 0 时报，这一条件不覆盖引擎复位窗口）、`RkgCsgSuspendStepLocked` 与 `RkgSchedOsDeferStepLocked`，三处都经 `RkgHwqReportSuspendCompleted`，门控只有一处。被压住时的收尾：函数回 `RKG_HWQ_SUSP_OUT_GATED`，并按组编号（`RKG_GROUP.Handle`，0x1000 加组序号，一次驱动加载内不复用）记进 `driver/hwq.c` 的待补报表（16 格，表满只计数）；`ResumeHwEngine` 一进入、关掉该节点的窗口之后（`driver/hwq.c` 的 `RkgHwqWinReplaySusp`）在 `SchedLock` 下按表找组，逐组按 `RkgHwqWinSuspendReplayPlan` 重判，找到的组再走一遍 `RkgHwqSuspendReportPlan`：报的补报一次，组已不在册、已销毁、没有运行时句柄、句柄取错的不报并写一行原因。同一窗口里后续的挂起完成由门控自己计数，不再逐条写日志。前两次报之前先写一行 `reporting SUSPEND_CONTEXT_COMPLETED with the runtime handle …` 并落盘一次日志：报这一步出事时，日志文件的最后一行就是它。落盘在调度线程持 `HwGate` 共享与 `SchedLock` 时做，只拿日志文件的互斥体与日志环的自旋锁，锁序不变。

补报只在 `ResumeHwEngine` 进入时做，不在中断级做：系统在调这个 DDI 之前已把节点的复位状态写回 0、重新允许该引擎的中断，补报经同一门控（窗口已关），仍然送出 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resumehwengine.md:64]。整卡复位不补报：系统在 `VidSchiRundownHardwareContext` 里自己把在途的挂起请求按完成了结；`ResetFromTimeout`、`StopDevice`、`StartDevice` 三个入口的 `RkgHwqWinAbandonAll` 关窗口时一并丢掉压住的挂起完成。补报的栅栏是组上记的最近一次请求，与系统同值时 `VidSchiProcessSuspendContextCompletedDpc` 忽略，因此补报不会引发 `0x119`（子码 `0x11`）。

### 并发与加锁

- IRQL：两个 DDI 都在 `PASSIVE`；ack 与超时处理在调度线程，同样是 `PASSIVE`。
- 锁：DDI 按 `HwGate` 共享 → `SchedLock` 的顺序拿锁，只改接口页的状态域与组上的挂起字段；ack 处理在 `SchedLock` 下。DDI 不在门铃寄存器上等 ack，因此不会占着 `SchedLock` 空转。
- 完成中断在调度线程持 `HwGate` 共享与 `SchedLock` 时报，经 `DxgkCbSynchronizeExecution` 进入同步例程（DIRQL）调 `DxgkCbNotifyInterrupt` 与 `DxgkCbQueueDpc`。系统在同步例程里只读运行时句柄指向的对象，DPC 里也不回调驱动；系统一侧不等本驱动的锁，锁序不受影响。
- 没有中断到来也能超时：调度线程等事件的上限压到 10 ms，已发请求的截止时刻并入主循环的下次唤醒时刻。推迟的挂起也靠这 10 ms 上限重查预留区，不启动 ack 超时。

## 一次性开关 HwSch = 2

打开硬件调度出问题时，若问题让整机复位，持久的开关 `HwSch` = 1 会让每次开机都再复位一次；不加载驱动开机又会停在开机画面。一次性开关让复位后的下一次开机自动回到关闭状态。

1. `DriverEntry` 读开关：持久状态键里写回的值只在 `Parameters` 仍是 2 时作数，否则删掉它、读 `Parameters`（`driver/feature.c` 的 `RkgHwSchReadSwitch`，读取用 `log.c` 的 `GpuRegQueryULongSwitchEx`）；作数时写一行 `hwsch: Parameters\HwSch 2 is held at …`。
2. `RkgHwSchRegMap`（`driver/hwq_calc.c`）把注册表值换算成内部开关值。读到 2 时要求先写回：
   - 打开持久状态键（`DriverRegKeyPersistentState`，`KEY_SET_VALUE`），写 `HwSch` = 0（`REG_DWORD`），再 `ZwFlushKey`。参数键按系统规定只读，驱动不改它；参数键仍是 2 时读取以持久状态为准，因此写回的 0 覆盖参数键里的 2。
   - 写成功：这一次驱动加载按 1 处理，挂硬件调度一族 DDI，`StartDevice` 询问系统并声明。刷盘失败只写 `W`：值已在内存的注册表里，由系统的延迟写落盘；落盘之前整机复位时，下次开机仍会读到 2。
   - 写失败：按 0 处理，写一行 `W` 带打开与写入的状态。宁可这一次不打开，也不留下复位后反复复位的可能。
3. 读到 3 时换算成内部的 2（只询问系统、不声明）。注册表的 0、1、非法值原样交给 `RkgHwSchPlan`，判定与改动前相同；没有这个值或写 0 时不写注册表、不记日志。
4. "这一次"指这一次驱动加载：重启 GPU 设备会卸载并重新加载驱动，`DriverEntry` 再读到的是持久状态键里的 0，硬件调度随之关闭。要再打开，在参数键里写 1；或先把参数键改成别的值并重载一次驱动（写回的 0 随之删掉），再写 2。

## KMD-HWS-SUSP-ENG 引擎复位与恢复

### 触发条件

当系统在硬件调度下调 `ResetHwEngine` 或 `ResumeHwEngine`（都在 `PASSIVE`，节点 0、引擎 0），或 3.2 级别下 `CollectDbgInfo2` 收到引擎超时的 TDR 载荷时，进入这一节。

### 流程

1. 两个 DDI 共用一条拒绝门：节点或引擎序不是 0 / 0 返回 `STATUS_INVALID_PARAMETER`；引擎没有声明硬件调度时返回失败（槽位本来不该挂）。两处都写设备、节点与引擎序，同一原因只写第一次。
2. `ResetHwEngine` 先取各硬件队列的栅栏现场（`RkgHwqResetHwEngineFences`，见下文[栅栏现场与阻塞项](#栅栏现场与阻塞项)），再按纯函数 `RkgHwqResetHwSelfPlan`（`driver/hwq_calc.c`）分两支：
   - 引擎已判死、原因是固件 ping 超时（原因 1）或 CSG 应答超时（原因 2）、引擎 `READY` 且没有整卡 TDR：单引擎复位核心要 PING 固件（100 ms）与对受害组等 `TERMINATE` 的 ack（100 ms），这两条原因下固件都不应答，两步都等不到、恒返回失败，交出去只会升级整卡复位（实测后果见下文[硬件调度下的复位调用约定](#硬件调度下的复位调用约定)）。这一支由驱动在本 DDI 内自行复位（`RkgHwqResetHwSelf`）：`HwGate` 独占之下先快照带硬件上下文、尚未终止的组（主因与连带位的判定和终止路径同一条：复位前已置 `Timedout` / `Fatal` 的组是主因，无法识别时一律按主因），再执行与整卡 TDR 同一份的 `RkgResetSteps`（原因取判死原因，②③ 对 ping 超时与 MCU 页错误一个槽都不发 `TERMINATE`，对原因 2 只跳过记了账的槽），⑧ 屏蔽恢复、计数、回 `READY`、起看门狗，清退役表（单引擎复位核心第 9 步同一份）后放门、唤醒调度线程，返回成功。骨架与 `RkgResetRun` / `ResetFromTimeout` 同款，不取 `CtlLock`：`HwGate` 独占在本 DDI 手里，取 `CtlLock` 会与慢复位的次序反序。
   - 其余（没判死、原因 3..6、引擎 `OFF` / `LOST`、整卡 TDR 进行中）照旧调单引擎复位的核心 `RkgEngineResetRun`（`driver/engreset.c`）：`READY`、没有判死、没有整卡 TDR、固件 ping 100 ms、快照、终止受害组、清退役表、唤醒调度线程。两次复位之间不设最小间隔：上一次单引擎复位成功之后不久又挂起，仍然走这一支；连续挂起交给系统的每进程上限，固件不应答 ping 或受害组的 `TERMINATE` 时核心返回失败，系统升级整卡复位。CSG 的 `TERMINATE`、锁序（`HwGate` 独占 → `SchedLock` → `RetireLock`）与 100 ms ack 超时全部沿用。硬件队列的作业不进退役表，快照另按组把"CS 队列还有未完成作业"补成一项，受害组才找得到。
3. 复位体返回失败时一个回调都不调，直接把状态交回系统：系统升级整卡复位（开发板实测：`ResetHwEngine` 返回 `STATUS_UNSUCCESSFUL` 之后系统调 `ResetFromTimeout`，两次注入都是）。升级之前系统把已交出的提交按完成收尾——替它们写进度栅栏（开发板实测：同一笔系统上下文提交在 `ResetHwEngine` 的现场表里栅栏读 `4294969267`、系统已提交 `4294969268`，复位窗口里驱动执行它时栅栏已是 `4294969268`）。dxgmms2 的反汇编给出同一结论：`VidSchiReportHwHang` 判定要整卡恢复后调 `VidSchiCompleteAllPendingCommand`，由 `VidSchiRundownHardwareContext` 替已交出的包写进度栅栏（不执行包里登记的栅栏写入）、把在途的挂起请求按完成了结，都在系统调 `ResetFromTimeout` 之前。被复位的设备在整卡复位后判丢失（开发板实测：复位前打开的设备再调用返回 `DEVICE_REMOVED`）。细节见 [TDR 与引擎复位 › 硬件调度下的复位窗口与整卡收尾](../../../external/dxgkrnl/tdr.md#硬件调度下的复位窗口与整卡收尾)。
4. 复位成功后，对受害表里的每个组调纯函数 `RkgHwqResetInvalidatePlan`（`driver/hwq_calc.c`），输入是复位来源、组是否被终止、组有没有记下系统的上下文句柄与旁观者标记。判定次序：
   1. 组没有被终止 → 不作废：`ResumeHwEngine` 之后它仍然参与调度，作废它会让无关的应用收到设备移除。受害表里只有已终止的组，这一档是防御。
   2. 组没有记下上下文句柄 → 不作废，写一行 `W hwq: reset hw engine node 0: group <g> (<来源>) not invalidated: no OS context handle recorded …`（自行复位一支没有句柄的组只计数，汇总写一行）。
   3. 其余作废。复位来源是"系统直接调 `ResetHwEngine`、组由这一次复位终止"时，连带位取组的 `Innocent`：复位前已置 `Timedout`、或已判致命错误的组是主因，不带连带位；其余受害组（包括还有未完成作业的）带 `CollateralDamage`。来源是"驱动的作业超时先杀了组"时一律按主因。

   结论与复位由谁触发无关：系统先判超时直接调 `ResetHwEngine`，与驱动的作业超时杀组后报 `GPU_ENGINE_TIMEOUT` 再由系统调 `ResetHwEngine`，被终止的组都作废。自行复位一支的快照超出容量（32 组）时只计数：超出组的上下文不作废，系统在 `ResumeHwEngine` 之前不向它们提交，它们死组上的提交按现有规则带错退役并照序推进栅栏。
5. 作废用 `Dev->Iface.DxgkCbInvalidateHwContext`，入参是适配器句柄、组上记的上下文句柄（见下文[作废用的上下文句柄](#作废用的上下文句柄)）与连带位，在 `SchedLock` 与 `HwGate` 之外调。成功时写一行 `I … hw context <句柄> (group <g>, <来源>) invalidated as …`。回调表里没有这一项、或回调返回失败时写 `E` 行、计数，最后返回 `STATUS_UNSUCCESSFUL`，由系统整卡复位。逐项调完之后、写汇总行之前结算复位核心与驱动杀组暂扣的进度栅栏：作废成功的组丢弃，这一次取受害表之后才被杀的组留到下一次，其余补写，见[硬件队列提交与进度栅栏 › 要作废硬件上下文的组的进度栅栏](../hwq-submit/design.md#要作废硬件上下文的组的进度栅栏)。
6. 最后写一行汇总：终止的组数、作废的上下文数、失败数、被拒那一笔栅栏仍没到的队列数（只作诊断）与栅栏现场表这一次是写了还是只计数。
7. `ResumeHwEngine` 的判定用 `RkgHwqResumePlan`，条件是硬件调度已声明、引擎 `READY`、硬件可用（`RkgSchedHwOk`）、没有判死、没有整卡 TDR。第一次判定不拿锁，`HwGate` 独占之后用硬件可用的真实值再判一次，最后 ping 固件 100 ms。判过就在 `SchedLock` 下数一遍在册组与在槽组（只进日志），放锁后叫醒调度线程。判不过时写一行 `W` 带原因与五项取值，返回 `STATUS_UNSUCCESSFUL`。
8. `ResumeHwEngine` 不改动组：在槽组保持不动，有作业的离槽组按槽位调度重新绑槽。
9. TDR 载荷：`RkgHwqTdrPlan` 只在硬件调度已声明、TDR 类型是引擎超时（6）、载荷装得下 `DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT` 时读。系统的 [in] 字段只读：节点、引擎、两个 fence 与两个计数原样写进日志；`hContext` 写 NULL，因为硬件调度下由系统按进度栅栏判哪个上下文超时，驱动不能可靠判断。载荷小于要求时写一行 `W` 说明大小与类型。29 与 30 级别没有 `CollectDbgInfo2` 与这个载荷。

### 硬件调度下的复位调用约定

系统在硬件调度下的引擎超时恢复按 WDK 的约定走"上报 → 引擎级复位 → 升级整卡复位"三层；下表按环节写系统的行为与依据，分"确证"（说明页、头文件或开发板实测原文）与 `[推断]`。

| 环节 | 系统的行为 | 依据 |
|---|---|---|
| 引擎超时的入口 | 驱动报 `DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT`（节点 0、引擎 0）等于请系统复位引擎，载荷只有节点与引擎序号 | [SDK: shared/d3dkmddi.h:1148-1152]；报出后由系统调 `ResetHwEngine` |
| 引擎级恢复 | `ResetHwEngine` 成功后系统重新打开引擎中断并调 `ResumeHwEngine`；驱动要在 `ResetHwEngine` 里对受复位影响的全部运行上下文调 `DxgkCbInvalidateHwContext`，系统把它们所在设备置成出错、不再提交 | [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md、nc-d3dkmddi-dxgkddi_resumehwengine.md]。开发板实测（`kmtsmoke -Hang` 由系统超时触发）：`reset hw engine node 0: 1 group(s) terminated, 0 hw context(s) invalidated, 0 failed` 之后 `ResumeHwEngine`，停设备计数 `ResetHwEngine=1 ResumeHwEngine=1`，段末关机正常 |
| 升级整卡复位 | `ResetHwEngine` 返回失败时系统改调 `ResetFromTimeout` | 开发板实测：`W tdr: ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL (engine faulted (reason 1)): escalate to adapter reset`，随后 `I ddi: ResetFromTimeout -> 0x00000000` |
| 升级前的收尾 | 系统在升级之前把已交出的提交按完成收尾：替它们写进度栅栏，不执行包里登记的栅栏写入；在途的挂起请求同样按完成收尾 | 开发板实测：同一笔系统上下文提交在 `ResetHwEngine` 的现场表里栅栏读 `4294969267`（系统已提交 `4294969268`），复位窗口里执行那一笔时栅栏已是 `4294969268`。dxgmms2 反汇编：`VidSchiReportHwHang` → `VidSchiCompleteAllPendingCommand` → `VidSchiRundownHardwareContext`（`VidSchiSimulateProgressFenceCompletion`），在 dxgkrnl 调 `ResetFromTimeout` 之前 |
| 清理与重启 | `ResetFromTimeout` 返回后系统进清理期（转移长度 0 的分页、解映射），清完才调 `RestartFromTimeout` | [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:19-38] |
| 清理期在硬件调度下的实测 | 升级后的清理期无法完成：系统的第一笔清理分页一直没作为提交送到驱动，`RestartFromTimeout` 不再被调。内核日志在 `ResetFromTimeout -> 0x00000000` 之后只剩 `load` 与 `disp.irq` 行（一次观察到 878 s），`present id` 不再变；驱动的 `BuildPagingBuffer` 记录建了（退役前 `pg scanseg #3..#10 -> record` 行；就绪后光圈映射走 `MAP_APERTURE_SEGMENT`）但没有对应的提交行。dxgkrnl 的 ETW 里能看到清理期第一笔分页入队（`VidMmOpInvalidateAllVirtualAddresses` 的 `PagingQueuePacket` Start）而没有后续处理。停在哪一步的 OS 内部原因 `[推断]`：等待停在系统一侧的分页管线里，驱动写的任何栅栏都对应不到没送到的那笔分页 | 开发板实测（两次注入，`HwSch` = 2；ETW 用 `tracerpt` 解码，会话照 `tools/board/dflip-trace.ps1` 的 DxgKrnl 一路；此前的转储判读见[排障](troubleshooting.md)） |

两条由此确定的规则：

- 判死原因 1 与原因 2 的引擎不由 `ResetHwEngine` 返回失败、升级为整卡复位，在本 DDI 内自行复位（流程第 2 步第一支）。依据：升级后的清理期无法完成、系统不调用 `RestartFromTimeout`、之后关机时停止响应（上表末行）；引擎级恢复不经过清理期，没有这一段（上表第 2 行）。
- 系统已替它写完栅栏的暂存提交不再执行（[整卡复位的清理期](#整卡复位的清理期) 第 3 条）。依据：升级之前系统替提交写栅栏（上表第 4 行）；照旧执行会在复位后的 GPU 上执行已作废上下文的分页记录，还给系统已完成的值补报一次重复的 `MONITORED_FENCE_SIGNALED`（开发板实测：`value 4294969268 not written, the fence is already 4294969268 (out of order or repeated)`）。

驱动杀组（作业超时、挂起超时、固件进展计时器、命令流致命错误等）经过这条约定的全程：杀组函数置"待作废"标记（`RKG_GROUP.PendInvalidate`，判定是 `RkgKillReportPlan`，硬件调度一支调 `RkgHwqJobTimeoutPlan`）并报一次 `GPU_ENGINE_TIMEOUT`；`ResetHwEngine` 把带标记的组补进受害组快照、一律算主因（连带位 0），作废成功后清标记。杀掉的组已 `TERMINATED`、没有未完成作业，进不了复位核心自己的快照——不加这一步，它的硬件上下文永远没有人作废：开发板实测（`HwSch` = 2），组 4185 被杀之后 75 秒里系统没有判超时、没有调 `ResetHwEngine`，约 3480 笔后续提交被当场写栅栏丢弃，应用获得的设备移除原因一直是 `S_OK`。链路与作废窗口里到达提交的处理见[故障检测 › 驱动杀组之后的上报](../../recovery/fault-detection/design.md#34-驱动杀组之后的上报)。

现行设计里原本标 `[推断]` 的两条前提在本节核实：

- "核心返回失败时……系统接着做整卡复位"：确证（上表第 3 行）；"会自己作废全部上下文"收敛为上表第 4 行：系统替已交出的提交写栅栏、把在途的挂起请求按完成收尾（开发板实测与 dxgmms2 反汇编），被复位的设备在整卡复位后判丢失。
- "整卡复位的清理期 `Tdr.Active` 时一律执行"无组队列的暂存提交：不成立——复位前已暂存、系统已完成的提交要丢弃，见[整卡复位的清理期](#整卡复位的清理期) 第 3 条。

### 作废用的上下文句柄

`DxgkCbInvalidateHwContext` 的 `hHwContext` 是"DXG assigned value for the context that was passed to DxgkDdiCreateContext" [SDK: shared/d3dkmddi.h:8302-8309]，说明页写法相同 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkargcb_invalidatehwcontext.md:51-53]：即 `DXGKARG_CREATECONTEXT.hContext` 的入参（运行时句柄）[SDK: shared/d3dkmddi.h:1583-1592]。上下文经 `CreateHwContext` 建出时取 `DXGKARG_CREATEHWCONTEXT.hHwContext` 的入参 [SDK: shared/d3dkmddi.h:1622-1624]。两种都不是驱动回给系统的句柄。

- 记在组上（`RKG_GROUP.hHwContext`）。`CreateHwContext` 建组时记它的入参；`CreateContext` 带 `HwQueueSupported` 建出的上下文，在它上面建第一条硬件队列时记 `RKG_CONTEXT.hRtContext`（`driver/hwq.c` 的 `RkgHwqRecordInvalidateHandle`，判定是纯函数 `RkgHwqInvalidateHandlePlan`）。只有带硬件队列的上下文才会有作业被复位终止，因此在建硬件队列时记。
- 判定次序：组已有句柄 → 不改；运行时句柄为空 → 不记；运行时句柄等于驱动句柄（取错了句柄）→ 不记；其余记下。不记时写一行 `W hwq: context <c> (group <g>): no hw context handle recorded for DxgkCbInvalidateHwContext: field hRtContext …, driver handle …: <原因>`，同一原因只写第一次；记下时写 `I hwq: context <c> (group <g>): hw context handle for DxgkCbInvalidateHwContext = runtime context handle <句柄> …`（前 32 次 `I`，之后 `D`）。
- 写在 `SchedLock` 下：引擎复位的受害组快照、作业超时杀组的判定与页错误的归属都在 `SchedLock` 下读它。
- 同一个句柄还用于作业超时杀组（`RkgHwqJobTimeoutPlan` 的"组带硬件上下文"）与页错误上报找不到肇事作业时的 `FaultedHwContext`（页错误载荷的这一字段同样是系统的上下文句柄 `[推断]`：头文件只声明了这一字段，没有写明取哪一个句柄）。
- 开发板实测（`HwSch` = 2）：整段硬件调度的日志里系统一次也没有调 `CreateHwContext`，应用的上下文全部经 `CreateContext`（`Flags` 0x14，带 `HwQueueSupported`）建出，再在它上面建硬件队列。系统先判超时（挂住约 2.3 秒）直接调 `ResetHwEngine`，组 4114 终止为主因，而组上没有句柄，日志 `reset hw engine node 0: group 4114 has no hw context …`、`1 group(s) terminated, 0 hw context(s) invalidated`；`after the job failed` 共 4019 行：2 行在 `ResetHwEngine` 执行期间（复位核心带错退役组里的作业），4017 行在 `ResumeHwEngine` 之后——系统继续向这个上下文提交，之后 60 秒里到达的提交被当场带错退役、写栅栏并上报，应用取得的设备移除原因是 `S_OK`。

被作废之后系统把上下文所在设备标成出错、不再向它提交 [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md]，已交出的提交由系统写进度栅栏并完成（dxgmms2.sys 10.0.26100.9444 的 `VidSchInvalidateHwContext` → `VidSchMarkDeviceAsError`，反汇编结论，见[硬件队列提交](../hwq-submit/design.md#KMD-HWS-SUB-STAGE%20提交入队与作业交接)第 2 步）。复位时驱动手里那个组的作业仍由复位核心带错退役、写进度栅栏：开发板实测是 2 笔（两个栅栏各 1 笔），写在 `ResetHwEngine` 返回之前。它们与引擎复位窗口的关系见[硬件队列提交 › 引擎复位窗口里的上报](../hwq-submit/design.md#引擎复位窗口里的上报)。

### 栅栏现场与阻塞项

系统在硬件调度下判引擎挂住，是因为某个硬件队列的进度栅栏在等一笔已经交出的提交：转储里的栈是 `VidSchiCheckHwProgress` → `VidSchiResetEngines` → `VidSchiResetHwEngine`（dxgmms2.sys 10.0.26100.9444）。`ResetHwEngine` 成功返回后系统紧接着调 `ResumeHwEngine`；等的那一笔仍不完成时，系统约 3 s 后再判挂住，循环不停。开发板实测：一笔呈现提交被拒之后，15 min 以上每约 3 s 一轮 `ResetHwEngine` / `ResumeHwEngine`，复位核心每轮都报 `nothing outstanding`。复位核心看的是节点的退役表与组的未完成作业，看不到驱动手里已经没有的那一笔。

1. 现场：每次 `ResetHwEngine` 都在复位核心之前逐个硬件队列取现场（`RkgHwqResetHwEngineFences`；无组队列在前，上限 16 行，超出的只计数）。栅栏内存按最近一笔提交给的写地址读（`RKG_HWQ.LastFenceCpuVa`，三条提交路径都记；无组队列没有时用驱动映射），建队列给的只读映射不用。每条队列取栅栏内存值、驱动最后完成并写入的值（有组队列 `RKG_QUEUE.HwqLastDone`，无组队列 `LastExecutedValue`）、系统最后提交的值（`RKG_HWQ.LastSubmittedValue`）、暂存数、推进值、驱动手里未释放的作业数（`RKG_QUEUE.HwqHeld`），以及最近一笔被拒的提交：进度值、栅栏地址、地址处现在的值与被拒次数（`RKG_HWQ.RefusedValue`、`RefusedFenceCpuVa`、`RefusedCount`，提交返回失败时记下）。
2. 阻塞项的判定是纯函数 `RkgHwqHangPlan`，只判有组队列；无组队列（系统、GDI 上下文）只列现场：

   | 档 | 条件（按此顺序） | 动作 |
   |---|---|---|
   | 被拒（`REFUSED`） | 最近被拒的那一笔栅栏地址可读，地址处的值小于它的进度值 | 只进现场表作诊断，不作废 |
   | 在手（`BUSY`） | 驱动手里还有这条队列的作业 | 不动，交给复位核心：未完成的作业随组终止带错退役，退役时写栅栏 |
   | 无（`NONE`） | 其余 | 不动 |

   - 被拒一档先判，因为被拒的提交不在驱动手里。提交返回 `STATUS_INVALID_PARAMETER` 之后系统自己把设备标成出错、替这笔提交写栅栏（见[硬件队列提交](../hwq-submit/design.md#KMD-HWS-SUB-STAGE%20提交入队与作业交接)第 2 步），地址处的值已经到位，不算阻塞。系统确实收尾这一点在开发板上未验证，因此这一档只作诊断，不参与作废决策。
   - 驱动手里已没有作业、最后完成值仍落后的情形不单列：收下之后的硬件队列作业只经回收路径（`RkgJobRetire`，写栅栏）释放；没经回收路径就释放时 `RkgJobFree` 断言、计数并写 `E` 行 `hwq: job … freed without being retired`。
   - 在手数的先后：收下提交时先加一、再挂待发表、最后抬 `LastSubmittedValue`；回收路径先抬 `HwqLastDone`，作业释放时再减一。现场按"收下的最大值 → 在手数 → 最后完成值"的次序读，不拿 `SchedLock`。
3. 作废：被拒那一笔要由上下文作废来了结时，做法是 `DxgkCbInvalidateHwContext`（下面是查到的系统行为，驱动当前不做）。`DxgkCbInvalidateHwContext` 的 `hHwContext` 是建上下文时系统交给驱动的那个值 [SDK: shared/d3dkmddi.h:8302-8309]。dxgkrnl 的 `DxgkInvalidateHwContextCB` 读这个句柄 `+8` 处的调度器上下文，交给 dxgmms2 的 `VidSchInvalidateHwContext`；后者调 `VidSchMarkDeviceAsError`（原因 7），设备标成出错，其中的 `VidSchiRundownHardwareContext` 对已交出的提交按 `VidSchiSimulateProgressFenceCompletion` 写进度栅栏并完成（dxgkrnl.sys、dxgmms2.sys 10.0.26100.9444 的反汇编）。系统等的那一笔因此完成，本次复位之后不再判挂住；应用收到设备移除，其余上下文正常运行 `[推断]`：这条路径在开发板上未验证。
4. 日志：同一现场只在第一次写全表，之后只计数。现场的指纹（`RkgHwqHangSigStep`，取每条队列的地址与各项取值）与上一次写出的表相同时不写表；现场变了、或这是整卡复位之后的第一次时写一行表头与每条队列一行。被拒那一行行尾写 `<- the refused submission's fence <进度值> has not arrived (<档名>; diagnostic only)`。汇总行带这类队列数与这一次的表是写了还是只计数。
5. 锁：`SysRunLock` → `DevListLock` → 各队列的 `SubLock`（只为成对读被拒的那一笔），调用方不持 `HwGate` 与 `SchedLock`。`DevListLock`（`DISPATCH`）下只抄地址与计数，放锁之后在 `PASSIVE` 读栅栏内存：栅栏内存不保证能在 `DISPATCH` 读。拆队列同样持 `SysRunLock`，读的时候队列与栅栏内存仍有效。

### 整卡复位的清理期

整卡 TDR 由系统的两个 DDI 完成，分工见 [TDR 复位与重启的设计](../../recovery/tdr/design.md)：`ResetFromTimeout` 在本 DDI 内持 `HwGate` 独占做完全部硬件步骤，返回前放门；`RestartFromTimeout` 只恢复调度。两者之间是系统的清理期：`Eng->Tdr.Active` 是 1、`Eng->State` 是 `RESETTING`，GPU 已复位、固件已重载。

1. 收尾路径与活跃 DDI 取 `HwGate` 共享（`RkgHwGateShared`，`driver/render.h`）时正常等门：独占只在 `ResetFromTimeout` 执行期间持有，等待有界。进程收尾链（`DestroyContext`、`DestroyAllocation`／`CloseAllocation`、`DestroyProcess`、KBO 解映射）在清理期仍能取得门；复位之后全部组都已离槽（DEAD），收尾只做离槽组的终止后处理。
2. 提交（`RkgWddmSubmit`）在清理期仍正常入队、登记退役表，不推入：`RkgPsSubmitRoute` 在 `State != READY` 时不返回 `PUSH`。这些作业在 `RestartFromTimeout` 之后才可能执行；系统在重启阶段把它们当作已完成（`RkgRetireTdrRestart` 补报并清表）。
3. 无组队列（系统 / GDI 上下文）上的提交正常执行：内联路径在提交 DDI 里执行；暂存的提交由调度线程执行，是否执行由纯函数 `RkgHwqSysRunPlan`（`driver/hwq_calc.c`）判，`Tdr.Active` 时一律执行。系统在清理期发转移长度 0 的分页包，并在 `PurgeSegments` → `QueueSystemCommandAndWait` → `WaitForFence` 里等它们的进度栅栏，栅栏不推进它就不调 `RestartFromTimeout` [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:26-38]。
   复位窗口里有一档例外（纯函数 `RkgHwqSysStalePlan`，同一文件）：提交在 `ResetFromTimeout` 开始之前就暂存（暂存时刻早于 `Eng->Tdr.T0`）、而栅栏内存已不小于它的值时，系统已在升级整卡复位之前替它完成（见[硬件调度下的复位调用约定](#硬件调度下的复位调用约定)），这一笔丢弃——不执行分页记录、不写栅栏、不报中断，限次写一行 `hwq: system context submit fence <值> dropped: the OS already completed it (fence <现值>) before the adapter reset; its paging records are not executed`。栅栏内存经 `RkgHwqFencePeek`（`driver/hwq.c`）读，值比较与栅栏写入的 `RkgHwqProgressAdvance` 同一条（64 位直比）。清理期到达的提交不受影响，正常执行。
   丢弃的提交里经 `SignalMonitoredFence` 登记的内核栅栏写入同样不执行、不补写。系统了结这些包时只写进度栅栏，不执行其中登记的栅栏写入；系统处理自己没有执行的包（提交 DDI 失败）也是这样，等待者靠设备置错时把同步对象置为恒有信号放行。升级之后到清理结束，VidMm 不再把栅栏写入交给驱动，自己发信号，清理期里不会有新的登记落进被丢弃的包。依据见 [TDR 与引擎复位 › 硬件调度下的复位窗口与整卡收尾](../../../external/dxgkrnl/tdr.md#硬件调度下的复位窗口与整卡收尾)。限制：系统设备（分页进程）自己的 monitored fence 在整卡复位中有没有等待者，没有追到 `[推断]`。
   引擎判死期间调度线程不执行无组队列上暂存的提交（分页记录要写寄存器，固件已判无响应），它们留在待发表上。`ResetFromTimeout` 在放门、关掉引擎复位窗口之后叫醒调度线程（`RkgEngineWake`），这些提交在清理期一开始就按本条处理；不叫醒时要等下一笔提交到达，或调度线程睡满 `RKG_SCHED_IDLE_WAKE_MS`（10 s）。
4. 进度栅栏只在一笔提交执行完之后写，写值只增不减；值已经到位时这一笔的完成照样上报（`RkgHwqProgressSignal`）。没有执行的提交不写值，也不替它报完成。
5. 调度线程看到 `Tdr.Active` 时不处理复位请求、页错误位与抢占请求（复位前的现场），加锁段因状态不是 `READY` 跳过；释放链与退役表仍正常推进。

限制：若系统既不调重启阶段也不停用适配器，驱动不自己结束清理期；引擎停在 `RESETTING`，提交只入队，硬件状态留给之后的复位或停引擎。

### 作业在复位前后的归属与回收

一个作业同一时刻只挂在一条链表上（`RKG_JOB.Owner` 记挂在哪条链上）。回收对每个作业只做一次；回收时若作业还在链表上，由回收路径摘这一次（`driver/submit.c` 的 `RkgJobRetire`，判定是纯函数 `RkgHwqReclaimPlan`，`driver/hwq_calc.c`）：

| 归属 | 作业在哪 | 谁可以回收 |
|---|---|---|
| `QUEUE` | 组的待发链 / 未完成作业链（`Queue->Pending` / `InFlight`） | 调度线程持 `SchedLock`：先摘一次，再回收 |
| `HWQ` | 硬件队列的待发表（`RKG_HWQ.Subs`） | 只有排空与拆队列能摘（持 `SubLock`）；回收拒绝这一档 |
| `BATCH` | 排空 / 拆除路径已经摘到本地批 | 该路径直接回收，不再访问链表 |
| `NONE` | 不在任何链表上（从未挂链，或已经回收） | 拒绝第二次回收，写一次原因，之后只计数 |

整卡复位第一阶段（`RkgSchedPreReset` → `RkgGroupTermPostLocked` → `RkgQueueFailJobsLocked`）只回收已经进了组的待发链 / 未完成作业链的作业；还留在 `RKG_HWQ.Subs` 上的作业不属于它。复位后的调度线程排空（`RkgHwqDrainSubmitLocked`）在 `SubLock` 下把待发表上的作业摘到本地批：组还能收活时挂进待发链（归属改回 `QUEUE`），组已被复位带错终止时按复位定下的错误当场回收（超时 → `STATUS_IO_TIMEOUT`，致命队列 → `STATUS_INVALID_PARAMETER`，其余 `STATUS_CANCELLED`）。两边处理的作业集合不相交，因此同一个作业只经过一条回收路径。改动前排空先用 `RemoveHeadList` 从本地批摘下、`RkgJobRetire` 又无条件 `RemoveEntryList`；本地批上的链表项已经离开链表，第二次摘除在开发板上记蓝屏 `0x139` 参数 3（`LIST_ENTRY` 重复摘除）。

复位后的第一次排空写一行 `hwq: first drain after the reset: <n> job(s) from the hardware queue staged lists (RKG_HWQ.Subs), <m> already failed with the reset's error (reset reason <r>, stage <s>); every job is reclaimed once`：`n` 是排空处理的作业数，来源是待发表；`m` 是其中所属组已被复位带错终止的个数。每轮复位用 `ResetFromTimeout` 记下的 `Tdr.T0` 作代号（纯函数 `RkgHwqDrainFirstPlan`，`driver/hwq_calc.c`）：重启成功后 `Tdr.Stage` 恒为 8，只用 `Stage` 会让第二次及以后的复位不再写这一行。拒绝回收（作业还挂在待发表上，或已经回收过）写一行原因，同一原因只写第一次，之后只计数。

关闭硬件调度时没有硬件队列与待发表（建队列 DDI 不挂表，`DevList` / `CtxList` 上也没有 `RKG_HWQ`），排空遍历是空表、不写上面这一行；普通提交的作业仍只在 `Queue->Pending` / `InFlight` 上，归属恒为 `QUEUE`，回收仍是"摘一次、回收一次"，与改动前相同。共用函数 `RkgHwqReclaimPlan` 对 `QUEUE` 返回"摘一次"，正是旧写法唯一的路径（旧写法无条件摘一次），因此关闭硬件调度时的提交与复位行为不变。

### 并发与加锁

- IRQL：四个入口与 `CollectDbgInfo2` 都在 `PASSIVE`。
- 复位的锁序由单引擎复位核心负责：`HwGate` 独占 → `SchedLock` → `RetireLock`。作废回调在核心返回之后调，那时核心已放锁。
- `ResumeHwEngine` 持 `HwGate` 独占做第二次判定与 ping；数组时另拿 `SchedLock`，放锁之后再唤醒调度线程。
- 受害组快照是栈上的数组（上限 `RKG_ER_VICTIM_OUT_CAP`），复位期间不分配内存。
- 收尾路径的取门：在 `PASSIVE` 下经 `RkgHwGateShared` 等门，等待期间不持任何其它锁；全部独占者都在一个调用内持门，因此收尾路径一律能取得门、在硬件上终止组。
- 整卡 TDR 清理期的调度线程：无组队列的暂存提交在 `PASSIVE` 下拿 `SysRunLock` 与 `PagingLock`（锁序 L1.5）执行，不持 `SchedLock` 与 `HwGate`；`SysRunLock` 是 L1.5，不能与 `HwGate`（L2）反序。

### 整个 GPU 断电期间的四个 DDI

整个 GPU 的运行时电源把 GPU 温断电期间（引擎 `SUSPENDED`、`HwState` 为 `OFF_KEPT`、组全部离槽），四个 DDI 都走现有的"引擎不在 `READY`"或"不在槽"一支，不访问寄存器与门铃、不唤醒 GPU、不改返回值：`SuspendContext` 不发 CSG 请求、按已挂起收，回 `STATUS_SUCCESS`；`ResumeContext` 只记恢复意图，回 `STATUS_SUCCESS`；`ResetHwEngine` 的进度栅栏作废只改内存，单引擎复位核心在第 2 步按 `RKG_ER_FAIL_STATE` 退出，回 `STATUS_UNSUCCESSFUL`；`ResumeHwEngine` 按硬件不可用写一行原因，回 `STATUS_UNSUCCESSFUL`。它们不取 `CtlLock`，与切换工作项不同时访问硬件的依据是引擎状态与 `HwGate`：温断电在取 `HwGate` 独占之前置 `SUSPENDED`，温重启持 `HwGate` 独占、硬件全部起来之后才置回 `READY`，四个 DDI 都在 `HwGate` 下读引擎状态。见[运行时电源组件的设计](../../power/runtime-pm/design.md)的 `KMD-PWR-RTPM-GATE`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 挂起 DDI 不在门铃寄存器上等 ack | 开发板实测确认要 41～255 ms，DDI 等它会拖住系统线程，也让 `SchedLock` 空转。因此发完请求就返回 `STATUS_PENDING`，ack 由调度线程收 | 在 DDI 里忙等 ack | `driver/group.c` 的 `RkgGroupSuspendContext` |
| 离槽的组直接返回成功并置标记 | 离槽的组没有正在运行的 CS，固件无从挂起；把它当"已移出运行列表"处理，恢复后随 `RESUME` 接着执行 | 离槽也发一次 CSG 请求 | `driver/hwq_calc.c` 的 `RkgHwqSuspendPlan` |
| 系统挂起与换出、抢占共用一份挂起请求记录与一条推进规则 | 同一个槽同一时刻只有一次状态转换；各路径各记一个在途标志时互相让路的特例越积越多 | 系统挂起单独记请求与截止时刻 | `driver/group.c` 的 `RkgSchedSuspendPollLocked`、`[参考: linux/panthor/panthor_sched.c:2849-2902]` |
| 组终止离槽后报挂起完成，TERMINATE 不确认时不报 | 终止离槽的组已不在 GPU 上，满足"挂起"的含义，不报系统就一直等；TERMINATE 不确认时引擎已判死，复位会作废这些硬件上下文 | 致命错误与超时一律不报 | `driver/group.c` 的 `RkgCsgSuspReportLocked` |
| 等 ack 期间不换出、不轮转、不推入 | 这些路径都会重写 CSG 状态或环，抢在同一次 ack 上会让挂起请求丢失应答 | 仍然参与调度 | `driver/group.c` 的绑定扫描与换出判定 |
| 恢复意图在等 ack 时另记 | ack 到达后要先完成挂起、再按 `RESUME` 接回；直接清标记会让这一笔 ack 无人处理 | 恢复时直接清掉请求 | `driver/group.c` 的 `RkgGroupResumeContext` |
| 挂起确认后的重排跳过还在等 ack 的槽（挂起请求记录在途，不论发起方） | 那些槽的固件状态转换尚未完成，同一个 `req` 里的 `ENDPOINT_CONFIG` 得不到确认（开发板实测：两笔挂起在 85 与 52 µs 内确认，随后对其中一个槽的端点配置等满 100 ms），这一笔按 ack 超时排整卡复位。跳过的槽在解绑后的重排里得到同一组取值 | 把整次重排推迟到全部挂起收尾之后 | `driver/hwq_calc.c` 的 `RkgHwqReorderPlan` |
| 整卡 TDR 的清理期里正常执行无组队列的提交，值已到位也报完成；不写没有对应提交的值 | 系统在清理期等这些提交的进度栅栏，栅栏不推进就不调重启阶段；值早就在栅栏内存里时（重复、乱序完成）不报，系统就不再送下一笔分页包（退役前板上实测：值 `4294968765` 已在、两笔都没有报，之后 6 行退役前 `pg scanseg` 记录之后没有任何提交）。写一个没有对应提交的值会让系统把没有执行的清理分页当成已完成 | 清理期里不执行；或把栅栏推进一个不对应任何提交的值让系统的等待通过 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:26-38]`、`driver/hwq_calc.c` 的 `RkgHwqSysRunPlan`、`driver/hwq.c` 的 `RkgHwqProgressSignal` |
| 复位窗口里丢弃系统已替它完成的暂存提交（复位前暂存、栅栏内存已不小于提交值），其余照旧执行 | 系统在升级整卡复位之前替已交出的提交写栅栏（开发板实测：同一笔提交现场表里读 `4294969267`、复位窗口里已是 `4294969268`）；照旧执行会在复位后的 GPU 上执行已作废上下文的分页记录，还给已完成的值补报一次重复的完成通知（开发板实测：`out of order or repeated`）。系统了结这些包时同样不执行其中登记的栅栏写入（dxgmms2 的 `VidSchiSimulateProgressFenceCompletion` 只写进度栅栏），丢弃之后的状态与系统自己的了结一致。丢弃的判据是纯函数，比较与栅栏写入同一条 | 只按"栅栏已到位"丢弃（清理期到达的提交值也可能已在，那一档必须执行：系统在等它）；或在 `ResetFromTimeout` 末尾替系统补写栅栏（写没有对应提交的值有上面一行的同一个问题）；或丢弃之后补写包里登记的栅栏（等于告诉系统没有执行的分页已完成，系统自己从不这样做） | `driver/hwq_calc.c` 的 `RkgHwqSysStalePlan`、`driver/hwq_exec.c` 的 `RkgHwqRunSystemQueue` |
| 判死原因 1 的 `ResetHwEngine` 不返回失败，在本 DDI 内执行与整卡复位同一份的复位步骤，再作废硬件上下文，返回成功 | 单引擎复位核心对判死引擎要 PING 固件并等 `TERMINATE` 的 ack，固件无响应时恒返回失败；失败升级的整卡复位在硬件调度下清理期无法完成、系统不再调 `RestartFromTimeout`、关机时停止响应（开发板实测两次注入）。引擎级恢复不经过清理期：开发板实测引擎级复位后关机正常 | 对判死引擎保留"返回失败、交系统整卡复位"；或在 `ResetFromTimeout` / `RestartFromTimeout` 里另设法结束清理期（系统的等待在它自己的分页管线里，驱动无法从这两条路解） | `driver/hwq_calc.c` 的 `RkgHwqResetHwSelfPlan`、`driver/hwq.c` 的 `RkgDxgkResetHwEngine`；说明页约定见 `nc-d3dkmddi-dxgkddi_resethwengine.md` |
| 注入故障与看门狗共用同一条上报规则，注入后立刻报 `GPU_ENGINE_TIMEOUT` | 不报时系统要等自己的超时检测（开发板实测判死到复位等了 29 s，整段没有 `GPU_ENGINE_TIMEOUT` 行）；上报之后系统何时调 `ResetHwEngine`，WDK 没有写明（查不到）。开发板实测：整卡超时注入时，`GPU_ENGINE_TIMEOUT` 到 `ResetHwEngine` 约 36.7 s（500.142946 s 到 536.815102 s）；单队列停止推进时，驱动没有上报 `GPU_ENGINE_TIMEOUT`，系统在该队列最后一次推进约 2.3 s 后直接调 `ResetHwEngine` | 注入维持"只置判死、等 VidSch TDR" | `driver/hwq_calc.c` 的 `RkgHwqInjectReportPlan`、`driver/engine.c` 的注入一支 |
| 完成中断带运行时句柄 | 系统在中断级把 `hContext` 当作自己的句柄对象解析；带驱动句柄时读非法地址，整机复位 | 带 `SuspendContext` 入参里的驱动句柄 | dxgmms2.sys 的 `VidSchiProcessIsrSuspendContextCompleted` 反汇编；`driver/hwq_calc.c` 的 `RkgHwqSuspendReportPlan` |
| 已销毁、没有运行时句柄、句柄取错时不报 | 这几种情况报出去，系统都会在中断级读无效内存；不报只让这次挂起等到系统的超时检测 | 照报 | `driver/hwq_calc.c` 的 `RkgHwqSuspendReportPlan` |
| 前两次报之前落盘 | 报这一步出事时整机复位，`I` 行来不及落盘；先落盘才能从文件最后一行判断停在哪一步 | 不落盘，靠每秒一次的定时落盘 | `driver/hwq.c` 的 `RkgHwqReportSuspendCompleted` |
| 引擎判死或不在 `READY` 时不发挂起 | 判死期间调度线程不处理固件事件，请求等不到处理，系统一直等到超时检测 | 照发 | `driver/group.c` 的 `RkgGroupSuspendContext` |
| 等 ack 时再来的挂起改报较大的栅栏 | 系统按"报的栅栏等于最近请求的栅栏"判完成，报旧栅栏系统会一直等 | 只报第一笔的栅栏 | dxgmms2.sys 的 `VidSchiProcessSuspendContextCompletedDpc` 反汇编 |
| 写回 0 不成功时按 0 处理 | 一次性开关的作用是复位后不再打开；注册值仍是 2 时这一点保证不了 | 写回不成功也按 1 处理 | `driver/hwq_calc.c` 的 `RkgHwSchRegMap` |
| "只询问"放在 3 | 2 用作一次性开关；"只询问、不声明"仍用于核对系统的答复，保留下来，换到 3 | 取消"只询问" | `driver/hwq_calc.c` 的 `RkgHwSchRegMap` |
| 被拒那一笔的栅栏没到只作诊断，不作废上下文；不单列"驱动手里没有作业而栅栏落后" | 系统在被拒之后自己收尾的反汇编结论没有上板验证；后一种只在作业没经回收路径释放时出现，改在释放处断言 | 按主因作废所属上下文（作废的依据没有上板验证） | `driver/hwq_calc.c` 的 `RkgHwqHangPlan`、`driver/submit.c` 的 `RkgJobFree` |
| `ResetHwEngine` 每次都取栅栏现场，现场不变时只计数 | 只在整卡复位之后写一次时，没有整卡复位的循环里一行都没有，判不出系统在等哪条队列；每次都写又会让约 3 s 一轮的复位把日志占满 | 只在整卡复位后写一次；每次都写全表 | 拒绝与复位路径写出原因并限频；`driver/hwq_exec.c` 的 `RkgHwqResetHwEngineFences` |
| 被复位终止的组一律作废其上下文，不论复位由系统直接触发还是由驱动的作业超时触发；组没记下系统的上下文句柄时不调回调、写原因 | WDK 要求 `ResetHwEngine` 作废受复位影响的全部运行上下文，系统据此把设备标成出错、不再提交；不作废时系统继续向死组提交，应用收不到设备移除（开发板实测：系统先判超时，组 4114 终止而作废 0 个）。没有句柄就没有可交给回调的对象 | 只作废作业超时杀掉的组（遗漏系统先判超时这一支）；对没有句柄的组拿驱动句柄调回调（系统会把驱动对象当作自己的上下文解析） | `driver/hwq_calc.c` 的 `RkgHwqResetInvalidatePlan`；[SDK: nc-d3dkmddi-dxgkddi_resethwengine.md] |
| `CreateContext` 带 `HwQueueSupported` 的上下文在建第一条硬件队列时把运行时句柄记成组的上下文句柄 | 回调的 `hHwContext` 就是交给 `DxgkDdiCreateContext` 的那个句柄 [SDK: shared/d3dkmddi.h:8302-8309]；开发板实测系统不调 `CreateHwContext`，只在那里记句柄时组的句柄恒为空 | 在建上下文时记（没挂硬件队列的上下文不会有作业被复位终止）；只认 `CreateHwContext` 的句柄 | `driver/hwq_calc.c` 的 `RkgHwqInvalidateHandlePlan`、`driver/hwq.c` 的 `RkgHwqRecordInvalidateHandle` |
| 无法识别主因时一律按主因处理 | 没有组预先置 `Timedout` 时无法区分主因与旁观者；把旁观者当主因只是少一个连带标记，不会作废错的对象 | 无法识别时全部标连带 | `driver/hwq_calc.c` 的 `RkgHwqResetCtxPlan` |
| `ResumeHwEngine` 不改动组 | 在槽组本来就在运行，被作废的上下文由系统重建；驱动只唤醒调度线程，让离槽组按槽位调度重新绑槽 | 恢复时重新绑全部组 | `driver/hwq.c` 的 `RkgDxgkResumeHwEngine` |
| TDR 载荷的 `hContext` 留 NULL | 硬件调度下由系统按进度栅栏判哪个上下文超时，驱动不能可靠判断；写一个猜测的句柄会让系统作废错的对象 | 填进度值最小的那个上下文 | `driver/ddi_tdr.c` 的 `RkgDxgkCollectDbgInfo2` |
| 回收前作业必须先离开链表，`RkgJobRetire` 对同一作业只回收一次 | 排空把作业从待发表摘到本地批之后，旧写法在 `RkgJobRetire` 里又 `RemoveEntryList` 一次，链表项已经离开链表，第二次摘除触发 VRF 的链表校验（开发板 `0x139` 参数 3，栈在 `RkgJobRetire`）。归属写在 `RKG_JOB.Owner`，`BATCH` / `NONE` 不再摘链，同一作业第二次回收写原因并拒绝 | 继续让 `RkgJobRetire` 无条件摘链，只在排空的调用点判断"这次要不要摘" | `driver/submit.c` 的 `RkgJobRetire` 与 `driver/hwq_exec.c` 的 `RkgHwqDrainSubmitLocked`；`driver/hwq_calc.c` 的 `RkgHwqReclaimPlan` |
