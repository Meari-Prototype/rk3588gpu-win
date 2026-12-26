# 页错误的处理设计

本文写一次 GPU 页错误从 MMU 中断到向 Windows 上报的过程，以及路径上的锁与 IRQL 规则。

## 1. 处理顺序

1. ISR 读三个 `INT_STAT`，向 `INT_CLEAR` 写回同样的位，中断线随即撤销（`RkgDxgkInterruptRoutine`）。
2. `RkgEngineOnIrq` 只保留低 16 位故障位，记进 `PendingMmu`，置 `RKG_WAKE_MMU` 并设事件。
3. DPC 读每个故障 AS 的 `AS_FAULTSTATUS` 与 `AS_FAULTADDRESS`，记 `mmu:` 行（`GpuLogAsFaults`）。中断位已清，状态仍可读。
4. 调度线程取事件，取走并清空 `PendingMmu`。
5. 整卡 TDR 进行中（`Tdr.Active`）时这一批故障位作废：`ResetFromTimeout` 已复位 GPU 并收回全部 AS。
6. 有内部复位原因时先复位，这一批故障位作废。
7. 引擎已判死时不处理用户 AS 的页错误，等 TDR 接管；AS0 的故障仍处理，只关掉它的中断屏蔽位（见第 2 节）。
8. 其余情况调 `driver/group.c` 的 `RkgSchedHandleMmuFaults`（处置次序见第 2 节），再报页错误，最后推进退役表。

## 2. 判定与关 AS

- 处置次序在 `driver/group.c` 的 `RkgSchedHandleMmuFaults`：取 `HwGate` 共享 → 引擎在运行且硬件可访问（`RkgVmFaultHwOk`），否则放门返回 → 现场扫描第 1 步（`RkgVmFaultScanVms` 取 VM 引用，`RkgVmPfScanClaim` 登记序号、读出错地址，`RkgGroupPfSceneLog` 写子队列现场；开关关时只清两个数组）→ 读现场、关 AS（`RkgVmFaultsTake`，`AsLock` 循环）→ 放 `HwGate` → 逐个故障 VM：归属行与现场扫描（`RkgVmFaultDiag`）→ 硬件队列归属（`RkgHwqFaultPlanFor`）→ 杀组（`RkgGroupKillVm`）→ 放 VM 引用 → 放现场扫描取的引用。
- `driver/vm.c` 只读寄存器、填现场、关 AS、写归属行与扫描行，不调 `group.c`、`submit.c`；这几个分段入口与处置入口的原型、锁与 IRQL 前提在 `driver/vmfault.h`。`RkgVmFaultsTake` 判定故障 AS、形成现场、把出错地址记在 VM 上并关闭该 AS，细节见[进程地址空间 › 页错误](../../memory/process-vm/design.md#KMD-MEM-VM-FAULT%20页错误)。
- AS0 的复位请求与 `RkgCpuEvPost` 留在 `RkgVmFaultsTake` 的 `AsLock` 循环里，不随处置次序上移：`RkgResetRequest` 只记第一次判死的原因，同一批里 AS0 的复位请求要排在别的 AS 停用超时（`GpuDevAsSendCmd` 的 `AS_TIMEOUT`）之前，`FaultReason` 才是 `MCU_FAULT`；CPU 事件的置位点要同时拿到 VM 与进程指针（见[内核态 CPU 事件](../../uapi/cpu-event/design.md)）。
- AS0 的故障表示 MCU 故障：关掉 MMU 中断屏蔽的 AS0 位，再排整机复位（原因 6），不进上报队列；AS0 位由慢复位⑧、TDR 重启⑧、`START`、硬件调度的引擎复位、温恢复与固件启动重新打开。
- 现场字段：AS、状态、地址、VM、进程句柄（`RKG_FAULT_INFO`）。进程的虚拟机归属与页错误计数也在这一步取好，上报在锁外，指针活不到那时。
- `UnhandledFault` 只置位和清除，当前没有读取方。

## 3. 肇事作业与终止任务组

- 归属在杀组之前取：杀组把在飞作业全部退役，杀完再扫在飞表就是空的。`RkgSchedHandleMmuFaults` 先调 `RkgHwqFaultPlanFor`，再调 `RkgGroupKillVm`；两处都经 `RkgSchedFaultCulpritLocked` 取同一个肇事作业。
- 候选只来自同 VM、在槽、`ACTIVE` 的组，每个队列一项。持 `HwGate` 且硬件可用时，先收这些槽的 CS 事件（`RkgCsgFaultEventsLocked`），再取候选。这与 panthor 在 VM 有未处理故障时先处理 CSG 中断相同 [参考: linux/panthor/panthor_sched.c:2135-2144]。
- 一个队列里的候选按以下次序取：
  1. `CS_FAULT` 事件已标错的作业。事件处理按"作业的环区间覆盖该 CS 的取出点"标错 [参考: linux/panthor/panthor_sched.c:1521-1555]。
  2. 没有 `CS_FAULT` 事件时，覆盖该 CS 当前取出点（`CS_RINGBUF_OUTPUT.extract`）的作业。
  3. 都没有时取在飞表头：panthor 在没有 CS 故障事件时判该组全部队列出错。
- 队列之间按纯函数 `RkgFaultCulpritPick` 挑：取出依据靠前的优先；同一依据的两个软件调度作业取提交 fence 早的（回绕安全比较）；其余按候选顺序。
- `RkgGroupKillVm` 自己拿 `HwGate` 共享与 `SchedLock`。该组全部队列标成 fatal，置 `Fatal`，记 `FATAL_FAULT` 行（含肇事 fence 与取出依据）。
- 同 VM 但不在槽的组不在这里终止。它们下次绑槽时重新启用 AS；映射仍错就再报一次。
- 发 `TERMINATE`、等 ack、带错完成作业与写同步对象见[调度与提交 › 上下文与任务组 › 组的终止后处理](../../scheduling/contexts/design.md#KMD-SCH-CTX-FREE%20销毁与故障收尾)。

肇事作业是软件调度的作业时，杀组返回它的 fence，回填进现场；否则返回 `FALSE`，上报时置 `FENCE_INVALID`。

## 4. 硬件队列的故障

- 已声明硬件调度（`HwSch` = 1）时，页错误一律报 `DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED`，不报 `DMA_PAGE_FAULTED`：系统在硬件调度下把这个通知交给处理硬件队列页错误的 DPC（`dxgmms2!VidSchiProcessHwQueuePageFaultedDpc`），那个 DPC 只认硬件队列载荷里的对象 [推断]。
- 硬件队列的作业的归属由 `RkgHwqFaultPlanFor` 在杀组之前取，来源按优先级两条：
  1. 肇事作业（见第 3 节）是硬件队列的作业：带着建队列时系统给的运行时队列句柄，载荷带它的进度栅栏号与队列句柄，不置 `FENCE_INVALID`。
  2. 该组的运行时硬件上下文句柄：改载它，并置 `FENCE_INVALID` 与 `HW_CONTEXT_VALID`，系统靠这个句柄把故障归到组上。联合体里只能放一样，因此这时不载队列句柄。
- 两样都没有时不报，先记一行 `D hwq: page fault attribution:`（AS、VM、va、槽数、匹配到的组数、候选数、肇事作业的取出依据），再逐槽记 `D`（槽里有组的各一行：组、状态、队列数、组的 VM 号；是本 VM 的组再逐队列给未完成表头），最后记一行 `W hwq:`，并计数。那个 DPC 在置了 `FENCE_INVALID`（0x2）、没有置 `HW_CONTEXT_VALID`（0x40）、复位位 `ADAPTER_RESET_REQUIRED`（0x4）与 `ENGINE_RESET_REQUIRED`（0x8）也没有置时，记录 `0x119`（`VIDEO_SCHEDULER_INTERNAL_ERROR`）子类型 `0xD` 并进入出错处理；`PROCESS_HANDLE_VALID`（0x80）不参与这条判定，它只决定联合体取哪个对象，置了也照样先记录。这条规则取自系统反汇编 `dxgmms2!VidSchiProcessHwQueuePageFaultedDpc`（只测 0x40、0x4、0x8 三位）与开发板实测（`PageFaultFlags` = 0x2）。
- 只有进度值与队列句柄两样都齐才算一条来源。缺一样就降一级：报一半的载荷系统判 `0x119` 子类型 `0xD`，与不报同样是蓝屏。
- 硬件调度关掉、也没有硬件队列的作业时，仍走软件调度的 `DMA_PAGE_FAULTED`。
- 开发板实测有一次（包 30.0.1106.1358）归属没有取到作业，原因未查到；`RkgHwqFaultPlanFor` 在两条来源都取不到时逐槽打出该 VM 的组与各队列表头的取值，供下一次上板判读。
- 判定与载荷组装在纯函数 `RkgHwqFaultPlan`，来源的优先级在纯函数 `RkgHwqFaultAttribute`，上报在 `RkgHwqReportPageFaulted`。肇事作业的挑选在 `RkgFaultCulpritPick`。

## 5. 上报

- 字段取值见 [reference.md](reference.md#1.%20页错误上报的字段)。
- 软件调度：`DXGK_INTERRUPT_DMA_PAGE_FAULTED`，按退役表的顺序上报：
  1. `RkgHwqFaultPlanFor` 按肇事作业的退役项在哪里定去向（判定是 `driver/pfplan.h` 的 `RkgPfPlan`），并把位置写进 `Eng->PfMark[AS 号]`：
     - 在退役表上：故障现场（地址、标志、层级、进程）记到这一项上（`RKG_FENCE_TRACK.Fault` = `RKG_TRACK_FAULT_PAGE`），这一项成为故障项。
     - 被抢占保留在组的 `HeldList` 上：同样记到这一项上。原号已随抢占应答移出系统的硬件队列，这一项等系统重提交时换上新号再进退役表。
     - 已不在任何表上：只记下肇事组，杀组之后把故障记在组上（`RKG_GROUP.PfNext`），由这个上下文的下一次提交接过。
     - 冷路径丢掉的提交也是故障项（`RKG_TRACK_FAULT_COLD`），两种同一种处理。
  2. `RkgSchedReportFaults` 按 `PfMark` 写一行 `pagefault: page fault AS… fence … : <去向>`，计数加一。
  3. 杀组后肇事组的作业带错退役。故障项与它之前的提交都完成之后，`RkgRetireAdvanceLocked` 按 `RkgPsRetireReportPlan` 的步骤上报：故障项之前未上报的提交先报一次 `DMA_COMPLETED`（取那一段的最后一个），再报这一项的 `DMA_PAGE_FAULTED`（行 `pagefault: DMA_PAGE_FAULTED fence … (reported in retire order; fence source: …)`），最后报这一批最后一个 fence 的完成；已被故障抬到的号不再重报。
  4. 报的号是故障项到表头时的号：肇事提交自己的号、认领保留项的重提交的新号，或接过 `PfNext` 的那次提交的号。这些号都在系统的硬件队列里。上报前再按"最后完成值 < 号 ≤ 最后提交值"查一次，不满足时不报，按完成报这个号。细节见[调度与提交 › 完成上报与栅栏 › 节点 0 的页错误上报](../../scheduling/fences/design.md#KMD-SCH-FENCE-PF%20节点%200%20的页错误上报)。
- 系统处理 `DMA_PAGE_FAULTED` 时按 `FaultedFenceId` 把节点的完成值抬到它（`VidSchiProcessIsrCompletedPacket`）。肇事组之前提交、仍在别的槽上执行的包若先于它被抬过，系统会把它们当成已完成，随后释放它们的分配引用。按退役表顺序上报之后，故障上报时它之前的提交都已完成，报出的号也不会低于已报出的最大编号。
- 节点 0 没有当场上报的路径：不在系统硬件队列里的号不报，报出的号也不会低于最后上报值。`driver/wddmif.h` 的 `RkgFenceReportFaulted` 仍把页错误上报计入"最后上报值"（`RKG_DEVICE.LastCompletedFenceId`），与完成上报的 `RkgFenceReportCompleted` 共用；它的改报分支（号低于最后上报值时改报那个值）在节点 0 上不会走到。
- 带故障的保留项与组上的 `PfNext` 在上下文销毁、整卡复位、引擎停止与冷重装时放掉，不上报，写一行 `released without DMA_PAGE_FAULTED`。设备已被系统置错时，系统不再交来这个上下文的提交，故障留到上下文销毁时放掉。
- 软件调度下找不到肇事作业时不发通知：这样的载荷只带 `FENCE_INVALID`，系统会把它搬进处理硬件队列页错误的 DPC，那里没有硬件上下文可归属，判 `0x119` 子类型 `0xD`。这时组已由 `RkgGroupKillVm` 判 `FATAL_FAULT` 并终止，该 VM 上没有在途作业，不发通知也没有 fence 等着退役。第一次写全原因，之后只写现场与计数。
- 硬件调度：`DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED`，由 `RkgSchedReportFaults` 当场上报，见上一节。
- 上报持 `RetireLock` 调 `RkgNotifyInterrupt`，经同步例程在 DIRQL 调 `DxgkCbNotifyInterrupt`，随后 `DxgkCbQueueDpc`。

上报不带 `ADAPTER_RESET_REQUIRED`、`ENGINE_RESET_REQUIRED` 与 `FATAL_HARDWARE_ERROR`。驱动已经自己杀掉出错的组，系统侧的后续动作由 dxgkrnl 决定。

## 6. 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 杀组之后、不持 `SchedLock` 或 `AsLock` 上报 | 杀组要 `SchedLock`，上报要 `RetireLock`；分开做避免嵌套 | 在 `SchedLock` 或 `AsLock` 内上报 | 代码 |
| 软件调度的页错误记到肇事退役项上，按退役表顺序上报 | 系统按 `FaultedFenceId` 抬节点完成值；当场上报会让仍在执行的更早提交被当成已完成。冷丢失已按这个做法上报，两条故障路径合成一条 | 杀组之后当场上报 | `[SDK: shared/d3dkmddi.h:1003-1078]`、系统反汇编 `dxgmms2!VidSchDdiNotifyInterruptWorker` 的页错误分支、开发板实测（1874707 之后，后提交的 1874775 先页错误，先提交的 1874774 仍在执行） |
| 肇事作业在 CS 故障事件里定 | panthor 按取出点给作业标错；归属取在飞表头时取到的可能是别的队列、别的组的作业 | 取各队列在飞表头里最早的作业 | `[参考: linux/panthor/panthor_sched.c:1521-1555, 2135-2144]` |
| 只杀在槽的 `ACTIVE` 组 | 只有这些组占着固件槽，需要收 `TERMINATE` | 杀掉该 VM 的全部组 | 代码 |
| AS0 故障不报页错误 | MCU 故障没有可归属的进程 | 归到某个进程 | 代码 |
| 软件调度下找不到肇事作业时不发通知 | 当载荷只带 `FENCE_INVALID` 时，系统把它搬进硬件队列页错误 DPC，没有硬件上下文就判 `0x119` 子类型 `0xD`（开发板实测三次整机蓝屏）；组已被杀掉、没有 fence 等着退役，不发也不丢信息 | 照旧发 `FENCE_INVALID` 的通知 | 开发板实测 |
| `FENCE_INVALID` 只在找不到肇事包时置 | 头文件要求只在确定不了时置，避免掩盖可用 fence | 每条故障都置 | `[SDK: d3dkmddi.h:1065-1066]` |
| 上报层号用叶 = 0 | 与分页操作 `UPDATE_PAGE_TABLE` 同口径 | 直接填硬件 LPAE 级 | 维护者决定 |
| 计数只进日志 | 不加 ABI，不改 Escape 应答 | 新增 Escape 查询 | 代码 |
| 硬件调度下的页错误一律报 `HWQUEUE_PAGE_FAULTED` | 系统在硬件调度下把这个通知交给处理硬件队列页错误的 DPC，那个 DPC 只认硬件队列载荷里的对象；报 `DMA_PAGE_FAULTED` 它没有可归属的目标 | 按上下文类型分别报两种中断 | `[SDK: shared/d3dkmddi.h:1106-1132]`、开发板实测 `0x119`/`0xD` |
| 找不到肇事作业时载组的硬件上下文并置 `HW_CONTEXT_VALID` | 置了 `FENCE_INVALID` 而没有 `HW_CONTEXT_VALID`、复位位也没有置时，系统的 DPC 记录 `0x119` 子类型 `0xD` 并进入出错处理 | 只置 `FENCE_INVALID`、联合体留空 | 系统反汇编（`dxgmms2!VidSchiProcessHwQueuePageFaultedDpc`）、开发板实测（`PageFaultFlags` = 0x2） |
| 连组的硬件上下文也没有时不报，只记日志 | 报出去就是一次蓝屏；不报只少一条通知，出错的组已经杀掉了 | 照报，让系统自己判 | `driver/hwq.c` 的 `RkgHwqReportPageFaulted` |
| 候选按运行时队列句柄认硬件队列的作业 | 提交可以不给进度栅栏的 CPU 映射（改用建队列时给的那份），按映射判会把硬件队列的作业当成软件调度的作业，整批归属作废 | 按进度栅栏的 CPU 映射判 | `driver/submit.c` 的 `RkgHwqFaultPlanFor` |
| 页错误上报的 fence 计入节点 0 的"最后上报值" | 系统按 `FaultedFenceId` 抬节点完成值，驱动之后报更小的编号就是倒退，被判 `0x119` 子类型 1 并蓝屏 | 页错误上报只带肇事 fence，不进单调性 | 系统反汇编 `dxgmms2!VidSchiVerifyDriverReportedFenceId` 与 `dxgmms2!VidSchDdiNotifyInterruptWorker` 的页错误分支；开发板实测 `0x119` 子类型 1（`Arg2` 1874774、`Arg3` 1874775） |
| 肇事项已不在任何表上时，故障记给这个上下文的下一次提交 | 原号不在系统的硬件队列里，报它是 `0x119` 子类型 1；改报最后上报值时系统只写 ETW，故障丢失 | 当场上报并把号抬到最后上报值 | 系统反汇编 `dxgmms2!VidSchiProcessIsrCompletedPacket`、`VidSchiProcessIsrFaultedPacket`，见[调度、提交与完成 › 页错误上报](../../../external/dxgkrnl/scheduling.md#页错误上报) |
| 分块堆的初始链、首块与 `TILER_OOM` 的处理照 kbase；heap context 的共享属性两种都写，缺省照 kbase（不共享），`HeapCtxShare = 1` 为 panthor 的内部共享 | 对照 Zink 片元作业读多边形列表的页错误时，本驱动与 panthor 逐项相同，与 kbase 有三处不同；两份参考不同时照 Arm 的内核驱动。共享属性是三处里唯一碰到空闲链读写的一处，参考里查不到它对这颗 GPU 的影响，写成开关，一次上板判别（[testing.md §2.4](testing.md#2.4%20Zink%20片元作业读多边形列表的页错误) 第 9 条） | 把分块堆的初始块数由 2 改为 8：只推迟空闲链被取用，缺省设置下的错误还在 | `[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_tiler_heap.c:134-204]`、`[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:1909-1960]`、`[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_heap_context_alloc.c:183-184]`，§14 |

## 7. 并发、IRQL 与加锁

| 执行体 | IRQL | 拿什么锁 | 做什么 |
|---|---|---|---|
| ISR | DIRQL | 只做 `Interlocked` | 认领中断、清 `INT_CLEAR`、记 `Irq[n].Pending` |
| DPC | DISPATCH | `EvtLock` | 记 `PendingMmu`、置唤醒原因 |
| DPC | DISPATCH | 不持驱动锁 | 读 AS 故障状态，记 `mmu:` 行 |
| 调度线程 | PASSIVE | `HwGate` 共享 → `AsLock` | 读 AS 寄存器、填现场、关 AS |
| 调度线程 | PASSIVE | `HwGate` 共享 → `SchedLock` | 收 CS 事件、取肇事作业、杀组 |
| 调度线程 | PASSIVE 升至 DISPATCH | `SchedLock` → `RetireLock` | 把故障记到肇事退役项或保留项上；杀组之后把故障记到组的 `PfNext` |
| 提交 DDI | PASSIVE 升至 DISPATCH | `SchedLock` → `RetireLock` | 认领保留项或接过 `PfNext`；项已在表头时在提交 DDI 内上报（只持 `RetireLock`） |
| 任一推进退役表的线程 | ≤ DISPATCH | `RetireLock` | 按退役表顺序上报页错误 |
| 分页执行（记录路径持 `PagingLock`，立即路径在 `BuildPagingBuffer` 线程） | PASSIVE 升至 DISPATCH | 该 VM 的 `HistLock` | 叶级 `UPDATE_PAGE_TABLE` 执行后记一条映射变更 |
| 调度线程 | PASSIVE 升至 DISPATCH | 该 VM 的 `HistLock`（不持 `AsLock`、`HwGate`） | 查映射变更表，拷出两条记录，放锁后写归属行 |
| CS 事件处理（调度线程或杀组路径） | PASSIVE | `HwGate` 共享 → `SchedLock` | `CS_FATAL` 时填命令流转储请求、取 VM 引用 |
| 调度线程 | PASSIVE | 先 `SchedLock`（只取走请求），再 `HwGate` 共享（只清缓存），读内存时不持锁 | 命令流转储 |
| 调度线程 | PASSIVE 升至 DISPATCH | `PfPreLock`（不持别的锁） | 命令流转储时拷出出错队列的提交前快照 |
| 提交 DDI（`RkgWddmSubmit`，开关 `PfPreRead` 开时） | PASSIVE；存表时升至 DISPATCH | 读内存时不持锁；存表时只持 `PfPreLock` | 提交前快照：读流与目标行，存进引擎的快照表 |

- 锁序：`HwGate` 先于 `SchedLock` 与 `AsLock`；`AsLock` 先于 `FlushLock`；`RetireLock` 是最低层。见[进程地址空间 › 锁与并发](../../memory/process-vm/design.md#锁与并发)。
- 持 `HwGate` 共享时，复位与引擎停止都不能同时收回 AS。
- `RkgVmFaultsTake` 返回时已放掉 `AsLock`，`RkgSchedHandleMmuFaults` 随即放掉 `HwGate`，之后才杀组，杀组不嵌套在它们里面。
- 持 `SchedLock` 时不得再拿 `HwGate`。杀组在获得 `SchedLock` 之前先拿 `HwGate` 共享。
- 上报期间会进同步例程的 DIRQL 回调。调用方只持 `RetireLock`，不持其它驱动锁。
- 页错误处理与复位并发时，`Tdr.Active`、`Faulted`、引擎状态三道门决定用户 AS 的页错误做不做。AS0 的故障不受 `Faulted` 这一道拦：引擎已判死之后到达的 AS0 故障照样处理，关掉 MMU 中断屏蔽的 AS0 位（第 2 节），否则固件继续访问出错的地址会反复进中断。整卡 TDR 进行中与引擎挂起时 AS0 的故障也不做：前者的屏蔽位在复位时已写回，后者由温恢复重新打开。
- `HistLock` 是只保护映射变更表的自旋锁，持它时不取别的锁、不写日志。归属行（`RkgVmFaultDiag`）在 `RkgSchedHandleMmuFaults` 放掉 `AsLock` 与 `HwGate` 之后读表，不与 `AsLock` 嵌套。`AsLock` 是 `KMUTEX`（`RKG_LOCK`），即使嵌套，在它之内取自旋锁也合法，但这里不需要。
- 命令流转储的 `MmCopyMemory` 只在 PASSIVE、不持任何驱动锁时调用。提交前快照同样如此：它在 `RkgWddmSubmit` 取 `HwGate` 与 `SchedLock` 之前读内存。
- `PfPreLock` 是只保护提交前快照表的自旋锁，持它时只拷内存，不取别的锁、不写日志，因此不与任何锁嵌套。它与引擎的其它锁一起在 `engine.c` 的 `RkgEngineInit` 中以 `KeInitializeSpinLock` 初始化。

## 8. 边界

- 引擎判死、TDR 进行中、内部复位进行中：用户 AS 的故障位被丢弃，由复位统一收。AS0 的位是例外，引擎判死之后到达的 AS0 故障仍关掉它的中断屏蔽位（第 2 节）：MMU 的 AS 寄存器与中断屏蔽属于 GPU，页错误处理自己判断硬件能不能访问。
- 一轮里多个用户 AS 同时故障：逐个 AS 形成现场，逐个 VM 杀组，再逐条上报。
- 一轮里多条故障的肇事 fence 互不相同，后一条可能比前一条小（各自 VM 未完成作业的编号无关顺序）。故障项在退役表里按 fence 顺序上报，不会倒退。
- 同一退役项上已有冷丢失时再来页错误，只报先记的那一种。

## 9. 映射变更表与归属行

无参考：panthor 的页错误处理只打印故障状态与地址（`panthor_mmu_irq_handler`），不记映射历史。本驱动的页表归 VidMm，出错地址属于哪个分配、何时映射与解除，只能由驱动在执行叶级页表更新时自己记下。

- 每个进程 VM 一张环形表（`RKG_VM_X.Hist`，`driver/pfscene.h` 的 `RKG_PFS_HIST`），256 条，满了覆盖最旧的。VM 建立时随对象清零，随 VM 释放。
- 另有一张只收解除的环形表（`RKG_VM_X.Unmaps`，`RKG_PFS_UNMAPS`），1024 条。同一条记录、同一把 `HistLock`，解除时两张表各写一条；归属行的"最近一次解除"只查这张。
  - 原因：增删频繁的进程里 256 条只覆盖几百毫秒。12-26 文明 6 的那次页错误，出错地址 0.75 s 前已解除，期间该进程 682 次叶级解除、399 次映射，256 条只覆盖 184 ms，旧的归属行写成 `never unmapped in the recorded window`。1024 条解除在那次的频度下约覆盖 1.1 s。
  - 每个 VM 多占约 40 KiB 非分页内存（每条 40 字节）。
- 记录时机：叶级（Level 0）`UPDATE_PAGE_TABLE` 执行时写完表之后（`RkgPgExecUpdate` 调 `RkgVmMapHistNote`），不是生成时。记录路径在执行时才写页表，生成早于执行。
- 每条记：
  - 区间：`FirstPteVirtualAddress` 起，项数 × 4 KiB，右开。
  - 动作：第一项 `Valid = 1` 记映射，`Valid = 0` 记解除。
  - 分配序号：分配日志 `alloc … (#<n>)` 里的 `<n>`。分配句柄只在生成记录时可查，执行时不再读 `hAllocation`。因此生成时经 `RkgAllocQuery` 取到序号，写进分页记录头的 `AllocSeq`，执行时读。没有分配或不是本驱动的分配记 0。立即路径同样填。
  - 时刻：`GpuNow100ns`。
  - 执行时节点 0 最后上报完成的 fence（`LastCompletedFenceId`）。
- 分页记录头保持 64 字节：`AllocSeq` 与 `DriverProtection` 合占原来一个 64 位字段，`DriverProtection` 只用 `RKG_PROT_*` 的低 3 位。写栅栏记录（`hwq.h` 的 `RKG_HWQ_FENCE_HDR_BYTES`）与提交路径的遍历都按 64 字节的头算。
- 写入不记日志：开发板上每次测量都有数十条映射变更，逐条写行会淹没日志。表只在页错误时读出。
- 归属行：`RkgVmFaultsTake` 写完 `E vm: unhandled page fault` 行，`RkgSchedHandleMmuFaults` 放掉 `AsLock` 与 `HwGate` 之后，对每个故障的用户 AS 的 VM（持 VM 引用）调 `RkgVmFaultDiag` 查表，写一行 `W vm: fault va …`。查表是纯函数 `RkgPfsHistFind`：从最新一条往前，取覆盖出错地址的最新一条（现状）与覆盖它的最近一次解除。格式见 [reference.md](reference.md#2.%20日志行)。
- 每次设备启动的前 16 次页错误写这一行（注册表 `PfFirst` 不为 0 时取它的值）；之后只计数，每 64 次写一行 `D`，行尾的 `#<n>` 是计数。计数在引擎对象里，重启 GPU 设备之后从 1 重新计。
- 归属行不改故障处理的结果：杀组、`FATAL_FAULT`、上报与 AS 关闭的次序与取值不变。

## 10. CS 致命错误的命令流转储

无参考：panthor 出错时只打印异常码与 `fatal_info`，不转储命令流 [参考: linux/panthor/panthor_sched.c:1489-1512]；Arm 的 kbase 有 CS 转储，但本机没有它的源码（`ref/rockchip-kbase` 只有 `SOURCE.txt` 与中断文件）。转储的内容按定位"命令流前端从内存取到一个非地址值并拿它去读"所需的证据定：出错那一刻 GPU 看到的用户流、同一队列的初始化流，以及两段流里 `MOVE48` 立即数指向的内存。驱动不解码，交给离线对照。

- 初始化流：每个队列记下第一个写环的非空作业（seqno 1）的流地址与长度（`RKG_QUEUE.InitStreamAddr`、`InitStreamSize`，`RkgQueuePushLocked`）。
- 现场（`RkgCsProcessIrqLocked` 的 `CS_FATAL` 一支，持 `HwGate` 共享与 `SchedLock`）：写完 `sched: CS_FATAL` 行之后调 `RkgPfDumpRequestLocked`。它按 `ring extract` 在该队列的未完成作业表（`InFlight`）里找覆盖它的作业（`RingStart ≤ extract < RingEnd`，`JsJobCoversExtract`），把组号、CSG、CS、fence、seqno、流地址与长度、初始化流、`extract`、`insert`、异常码与 `info` 拷进 `RKG_ENGINE.PfDump`，并取组 VM 的一个引用。这一步在杀组清空未完成作业表之前。找不到覆盖作业时只转储初始化流，首行写 `no in-flight job covers extract <x>`。
- 引用取 VM 而不是进程对象：VM 的最后一个引用才释放进程对象（`RkgVmRelease` → `RkgProcessPut`），持 VM 引用即保证进程对象与页表根地址这个值在转储时可取；页表本身归 VidMm，进程销毁后会被回收：转储先查 `Vm->Destroyed`（无锁读），检查之后进程仍可能被销毁，这时读到的是已回收物理页的旧内容，不会访问已释放的虚拟地址，转储内容不可信。只持进程对象的引用（`RkgProcessGet`）不保活 VM，`RKG_PROCESS.Vm` 可能已释放。
- 转储在调度线程每轮放掉 `HwGate` 与 `SchedLock` 之后、与 tiler OOM 同一步做（`RkgSchedPfDumpRun`），写法照 `RkgSchedTilerOom`：在 `SchedLock` 下只取走请求，放锁之后处理。不用工作项：调度线程已有"锁外处理"这一步，页错误一轮里杀组与转储都在同一线程依次发生。别的线程（杀组、挂起收尾）处理的 `CS_FATAL` 同样挂进请求，等调度线程下一轮醒来再转储。调度线程退出时，挂着的请求写放弃行、放引用。设备删除时（`engine.c` 的 `RkgEngineCleanup`，在调度线程停止之后、各模块的设备级清理与释放引擎上下文之前）再回收一次，同样写放弃行、放引用：兜住调度线程从没建起，或别的线程在调度线程退出之后才挂上的请求。重复回收是安全的：没有挂着的请求时挂起标志为 0，函数直接返回。
- 转储之前清一次 GPU 缓存（`GpuDevFlushCaches`，L2 与 LSC clean + invalidate），让 GPU 写过的数据回到内存。引擎不在 `READY` 或硬件不可用时跳过，首行写 `caches not flushed`。清缓存超时只写原因，不请求复位。
- 读内存：按进程页表把 GPU VA 换成物理地址，按页 `MmCopyMemory`（`MM_COPY_MEMORY_PHYSICAL`）读（`paging.c` 的 `RkgPagingGpuRead`，与进度栅栏映射共用 `RkgPgVirtToPa`、`RkgPgReadPhys`）。不建 CPU 映射：用户分配的 CPU 映射是写合并，再建一个缓存属性不同的映射会造成属性别名。某一页没有映射时，该段从这一页起写 `not mapped at +<偏移>` 并停止该段。
- 内容与上限：
  - 出错作业的用户流：流长度按 8 字节取整，最多 4096 字节。
  - 初始化流：最多 256 字节。
  - 两段流里每条 `MOVE48`（位 63～56 = 1）的立即数（位 47～0）不小于 `0x1000` 的，按首次出现的次序去重，最多 32 个，每个读 64 字节（立即数不按 8 字节对齐时从向下取整的地址读）。判定是纯函数 `RkgPfsMov48Targets`。目标只是候选：PanVK 用 `MOVE48` 装节点地址、子队列上下文地址与查询报告地址。
  - 子队列上下文：来自初始化流、目的寄存器是 r90 的那个目标（纯函数 `RkgPfsIsCtxTarget`、`RkgPfsFindCtx`）读 128 字节，分两行写（`+0x00`～`+0x7f`），覆盖两条时间戳链 `+0x60`～`+0x7f`。这 128 字节读不到时只写一行 `target <va> (mov48 r90 …): not mapped`，第二行与下面两条 `user syncobjs` 行都不写。r90 是 PanVK 的 `PANVK_CS_REG_SUBQUEUE_CTX_START`（`cs_subqueue_ctx_reg`，v10；v12 起是 122），见 mesa 树 `src/panfrost/vulkan/csf/panvk_cmd_buffer.h`。
  - 同步对象数组与它之后的一行：上下文的第一个字是用户态同步对象数组的地址，读数组的前 48 字节写三个子队列的序号与状态（`user syncobjs <va> (iter_sb …)`），再读 `<va> + 0x40` 起的一行（`RkgPfsFragDiagVa`、`RkgPfsFragDiagDecode`，偏移 `RKG_PFS_SYNC_FRAG_DIAG` 与 PanVK 的 `PANVK_FRAG_DIAG_OFFSET` 是同一个值），写 `user syncobjs <va> +40: vt passes …, fragment pass … (… with tiling), wait point …, vt seqno …`；读不到时写 `+40: not mapped`。这一行是 PanVK 片元一侧的诊断记录 `frag_diag`（mesa 树 `src/panfrost/vulkan/csf/panvk_frag_diag.h`），字段见 [reference.md §2.2](reference.md#2.2%20命令流转储pfdump)。放在同步对象数组之后而不放在子队列上下文里，原因是转储只有报 `CS_FATAL` 的那一条子队列：片元作业出错时报 `CS_FATAL` 的可以是计算子队列（开发板实测，六次都是 `CS 2`），它的上下文没有哪条流写；三条子队列的上下文第一个字相同，数组在队列建好时分配 192 字节（每个子队列 64 字节），三个同步对象只占前 48 字节，这一行在已有的分配之内，不论转储的是哪一条子队列都读得到。只在判别实验 `frag_sync_log` 打开时由 GPU 写入，关时都是 0（建队列时清零）。这一行只读，不改调度。
  - 时间戳链：从上下文取 `render.ts_chain`（`+0x60`）与 `render.ts_done_chain`（`+0x70`）的 `{head, tail}`（`RkgPfsCtxChains`）；`head` 不为 0 的链从 `head` 起顺 `next`（节点 `+0x00`）读最多 4 个节点，每个节点 24 字节（`next`、`reports`、`avail`，PanVK 的 `struct panvk_cs_timestamp_query`）。遇到读不到的节点、不按 8 字节对齐的 `next` 或已读过的地址（防环）就停（`RkgPfsChainWalk`）。
  - 节点邻近的行：对顺链读到的每个节点，读"节点首字节所在 64 字节行的前一行"到"节点末字节所在行"，两条链合并去重，每次转储最多 16 行（`RkgPfsNodeLines`）。目的：时间戳节点 24 字节可能跨两行，出错时 `next` 已被命令流改写，看它所在的行与前后行在出错时被什么内容占着，与提交前快照（第 11 节）逐行对照。
  - 一遍渲染的平铺器上下文（`submit.c` 的 `RkgPfdTilerLog`，纯函数 `RkgPfsTilerSrcReg`、`RkgPfsMov48RegTargets`、`RkgPfsFbdVa`、`RkgPfsTilerCtxDecode`）：片元作业的多边形列表读取器（请求者 `plr`）经帧缓冲描述符找到平铺器上下文，再按其中的 Polygon List 读分块指针表。报 `CS_FATAL` 的常是同组的另一条子队列（开发板实测都是计算子队列 `CS 2`），所以请求时（`RkgPfDumpRequestLocked`）另把同组顶点与分块子队列（`CS 0`）、片元子队列（`CS 1`）此刻的取出点、插入点、在飞作业数与覆盖取出点的作业拷进请求（`RKG_PF_DUMP_REQ.Peer`，报 `CS_FATAL` 的那一条不重复）。转储时每条写一行 `peer cs<k>`；有覆盖作业时读它的流（至多 32768 字节，开发板实测顶点与分块流 20176 字节），找目的寄存器是 r40 的 `MOVE48`：`CS 0` 的 r40 是 IDVS 的 `TILER_CTX`，立即数就是平铺器上下文；`CS 1` 的 r40 是 FRAGMENT 的 `FBD_POINTER`，去掉低 6 位标志是帧缓冲描述符，其第一行第 8 个 64 位字（32 位字 14～15，`Tiler`）是平铺器上下文。每个上下文读第一行（32 位字 0～13 按 mesa 树 `src/panfrost/genxml/v10.xml` 的 `Tiler Context` 解码），再读 Polygon List 的低 48 位之下 2 行与它起 2 行，逐字分类，并在本遍的块里找出错地址的来源（`polygon list <va> source` 一行，纯函数 `RkgPfsPassChunks`、`RkgPfsPlistSrcAdd`；出错地址由 `vm.c` 的 `RkgVmFaultsTake` 记在 VM 上，请求时拷进 `RKG_PF_DUMP_REQ.FaultVa`）。报 `CS_FATAL` 的若本身是 `CS 0` 或 `CS 1`，从它已读的 4096 字节流里同样找。每条流至多跟 4 个不同的上下文，多出的写一行计数。只在命令缓冲不带 `SIMULTANEOUS_USE` 时有 `MOVE48`（带时上下文从描述符环装入）；zink 录命令缓冲不带它。r40 的寄存器号与 CS 号对子队列的对应是 PanVK 与 v10 的取证读法，常量在 `driver/pfscene.h`。不取 CS 寄存器的现值：固件接口没有读命令流寄存器的请求，本机参考里查不到。
- 这些偏移与布局是对 PanVK 当前结构的取证读法，常量集中在 `driver/pfscene.h`；PanVK 的结构变了要同步改。驱动不解码别的结构。
- 出错时的指令地址（未取）：`CS_FATAL` 行里的 `cmd_ptr` 是 CS 输出区 `status_cmd_ptr` 的快照，固件在致命错误时是否刷新它、`CS_FATAL_INFO` 对 `CS_BUS_FAULT` 的含义，本机参考里都查不到。因此不另取，也不在杀组之前发状态请求（那会改变杀组的次序）。查过的位置与词：`ref/linux/panthor/`（`panthor_fw.h` 的 `status_cmd_ptr`、`panthor_sched.c` 的 `cs_slot_process_fatal_event_locked` 只打印 `fatal_info`）、`ref/rockchip-kbase/`（只有 `SOURCE.txt` 与中断文件）、mesa 树 `src/panfrost/genxml/v10.xml`（没有 `CMD_PTR`）、`docs/external/`；搜索词 `status_cmd_ptr`、`STATUS_CMD_PTR`、`CMD_PTR`、`fatal_info`。
- 每次设备启动的前 4 次 `CS_FATAL` 做转储（注册表 `PfFirst` 不为 0 时取它的值），之后只计数：在 `CS_FATAL` 行之后写一行 `I`，同一原因只写第一次，之后每 64 次一行。`CS_FAULT` 不转储（可恢复，不杀组）。
- 一次转储最多约 320 行（首行、流 128 行、初始化流 8 行、目标 32 行、上下文的第二行与第三行、两条链 2 行、节点邻近的行 16 行、提交前快照的对照行 16 行、读不到的说明行与结束行，再加平铺器上下文一段：每条子队列一行现场，每个上下文至多 9 行（帧缓冲描述符、上下文两行、堆描述符、多边形列表之下 2 行与它起 2 行、逐字分类一行、出错地址的来源一行），每条流至多 4 个上下文与一行计数，两条子队列合计约 76 行；再加片元作业开始时的快照环一段：头一行、每个写过的槽一行（至多 8 行），每个片元平铺器上下文一行挑槽结果与至多 8 行原文，开发板上一次转储通常只有一两个片元上下文，约 20 行，`frag_plist_snap` 关时只有一行 `off`）。上下文的第三行每个上下文目标一行，比只有两行时一次转储最多多 32 行。
- 转储不改故障处理：请求只拷值、取引用，不等待；读内存在杀组与上报之后，不改它们的次序与取值。

## 11. 提交前快照

无参考：panthor 没有这类诊断。出错时节点的 `next` 已被命令流自己写成 0，单看出错时的内容，分不出"用户态驱动经写合并映射写的 `next = 0` 在提交时尚未到达内存"与"提交之后这一行被别的内容整行写盖"。快照取写门铃寄存器之前物理内存里的同一行，供逐字对照。

- 开关：服务键 `Parameters` 下 `PfPreRead`（`REG_DWORD`），缺省 0 = 关，非 0 = 开；`StartDevice` 读一次（`driver/device.c`，存进 `RKG_ENGINE.PfPreRead`）。关时提交路径只多一次判断，不读内存、不写日志。第一次做快照时写一行 `I pfdump pre-read: on`。
- 位置：`RkgWddmSubmit` 建好作业之后、取 `HwGate` 与 `SchedLock` 之前。此时作业尚未入队，门铃寄存器尚未写入。IRQL 是 PASSIVE：调用链是 `DxgkDdiSubmitCommandVirtual`（`_IRQL_requires_(PASSIVE_LEVEL)` [SDK: shared/d3dkmddi.h:5236-5245]）→ `ddi_submit.c` 的 `RkgSubmitUser`（走到这里的分支不持驱动锁）→ `RkgWddmSubmit`。函数内另查一次 IRQL，不是 PASSIVE 时不做快照、写原因行。
- 内容：对这次提交的每个非空子队列流，读流（最多 4096 字节）→ 取 `MOVE48` 目标（`RkgPfsMov48Targets`，最多 32 个）→ 读每个目标所在的 64 字节行与后一行（`RkgPfsTargetLines`，最多 64 行），读法与命令流转储相同（按进程页表、`MmCopyMemory`）。快照不清 GPU 缓存：要看的正是 GPU 读之前内存里的内容。读不到的行只记"没有映射"。
- 存放：引擎里一张 8 格的表（`RKG_ENGINE.PfPre`），键是（组的日志编号、队列号），每个队列只留最近一次提交；格满时覆盖写入最早的一格。表放在引擎里、不放进每个 `RKG_QUEUE`：每格约 4.6 KiB，每个队列一份要给每个组多占数十 KiB 非分页内存，而开关缺省是关的。整张表由 `PfPreLock` 保护。
- 对照：命令流转储写完节点邻近的行之后，按出错作业的（组、队列）取快照。快照的 fence 与出错作业相同时，对节点邻近的每一行写一行 `pre`；不同时写一行说明快照是哪个 fence 的；表里没有这个队列（被别的队列挤出）时写一行说明。节点邻近的行里"节点首字节所在行的前一行"不一定在快照里（快照按目标取所在行与后一行），这样的行写 `not in the snapshot`。
- 做不成快照的原因（IRQL 不是 PASSIVE、组没有 VM 或进程已销毁、分配不到读缓冲、页表走查打不开）各写一行 `W pfdump pre-read:`，同一原因只写第一次与之后每 64 次；提交仍正常进行。
- 只覆盖软件调度的普通提交。硬件队列的提交入口在 DISPATCH 调用（`RkgHwqSubmitToQueue`），不能读物理内存，没有快照；它出错时转储写"没有这个队列的快照"。
- 代价：开关开时每次提交多读约 4～8 KiB 物理内存并建一次页表走查。只供上板取证，不在性能测量时打开。

## 12. 来源解码与现场扫描

来源解码照厂商内核驱动的做法：`AS_FAULTSTATUS` 高 16 位的来源编号拆成核编号、微 TLB 位与内部请求者编号，再按核的种类与读写方向查名字（表与出处见 `driver/pfscene.h`）。解码是纯函数（`RkgPfsFaultDecode` 等，`driver/pfscene_calc.c`），`E mmu` 与 `E vm` 两行都带，不受开关控制。

现场扫描无参考：panthor 与厂商驱动都没有这类诊断。目的是在不依赖任何假说的前提下回答两个问题：出错地址这个值存在哪一块内存的哪个偏移；出错时哪个子队列持有哪种端点。

- 开关：注册表 `PfScan`（`REG_DWORD`，缺省 0 = 关；非 0 按 1）与 `PfFirst`（次数上限，缺省 0 = 内建值），`StartDevice` 读一次，改动后重启 GPU 设备生效；两者都是保留在代码里的诊断开关，只供上板取证。`PfScan` 打开时每次设备启动前 4 次页错误（`PfFirst` 可调）各写一组 `pfscan` 现场扫描行并做内存扫描（内存扫描见下一条），关时 `RkgSchedHandleMmuFaults` 不取队列现场、不扫内存，只在每次设备启动前 4 次页错误写 `pfheap` 堆现场（见本节"堆现场"一条）；打开时堆行随扫描写成 `pfscan #<n> heap`，不重复写 `pfheap`。`PfFirst` 非 0 时归属行、命令流转储、`pfscan` 与 `pfheap` 四项的次数上限都取这个值，最大 1024；0 时归属行前 16 次，其余三项各前 4 次。
- 子队列现场（`RkgGroupPfSceneLog`）：在停用地址空间之前调用，只持 `HwGate` 共享。`RkgSchedHandleMmuFaults` 先经 `RkgVmFaultScanVms` 在 `AsLock` 下取出错的 VM 并加引用（放掉 `AsLock` 之后返回），经 `RkgVmPfScanClaim` 登记序号、读出错地址，再调本函数；函数内取 `SchedLock`。这样做是因为锁序里 `SchedLock` 在 `AsLock` 之外。只读固件接口页与环接口页，不发请求。
- 内存扫描（`RkgVmPfScan`）：在停用地址空间、放开 `AsLock` 与 `HwGate` 之后、杀组之前做，持 VM 引用。不在停用之前做的理由：扫描要遍历整个进程的四级页表并逐页读物理内存，至多读 1 GiB，耗时可达数百毫秒，不能持着 `AsLock` 与 `HwGate` 做；停用地址空间时已清过 GPU 缓存，物理内存里的内容比停用之前更完整；物理读不依赖地址空间是否启用。
- 读法：`RkgPagingGpuScan` 按进程根表遍历有效的叶项，逐页经 `MmCopyMemory` 读出，交给回调；回调用纯函数 `RkgPfsScanWords` 找低 48 位落在出错地址 ±0x80 里的字（高 16 位不比：开发板上出错地址在内存里出现时高位带着别的位，见 [reference.md §2.2](reference.md#2.2%20命令流转储pfdump) 末条）。页数有上限，到上限时停并在 `hits` 行注明。
- 归属：命中的地址在内核对象预留区里时，先查分块堆的块表（`RkgHeapPfFind`），再查预留区的内核映射；在预留区之外时查映射变更表（用户分配的序号与区间）。
- 输出量：每次扫描最多 16 处命中，每处 4 行；每个堆最多 16 个块头（`PfHeapAll` 打开时 64 个，见 [testing.md §2.5](testing.md#2.5%20增量渲染页错误的探针开关)）。`pfscan` 的次数上限与命令流转储相同（每次设备启动前 4 次，`PfFirst` 可调）。
- 堆现场在开关关时缺省也写（`vm.c` 的 `RkgVmPfHeapLog`）：每次设备启动的前 4 次页错误（`RKG_PF_HEAP_FIRST`，`PfFirst` 可调）在归属行之后、杀组之前各写一组 `pfheap #<n>` 行，内容与 `pfscan #<n> heap` 相同（`heap.c` 的 `RkgHeapPfLog`：每个堆一行上下文、每块一行块头；`PfHeapAll` 打开时每堆写到 64 块，关时 16 块），不扫内存、不取 `SchedLock`；之后只在第一次超出时写一行 `I`，其余只计数。取 4 次是与命令流转储的缺省次数相同，同一次页错误的 `pfdump` 与堆行都在；一组只有"每个堆一行上下文加每块一行块头"，开发板实测 3 块的堆是 4 行。开关开时堆行随扫描写成 `pfscan #<n> heap`，不重复写。块头按块表的次序写：初始块挂表尾、增长出的块也挂表尾，所以表头是最早分出的块。
- 扫描不改故障处理：杀组、`FATAL_FAULT`、上报与地址空间停用的次序与取值不变，只是杀组之前多了读内存的时间。
- 中断服务例程里读故障寄存器与清中断位的次序没有改成 panthor 的次序：那是中断路径上不带开关的改动。`E mmu`（DPC 读）与 `E vm`（调度线程读）两行各带一份解码，两次读数不同可以从日志看出。

## 13. 片元作业结束的等待

无参考：上游 PanVK 在 `issue_fragment_jobs` 里让结束片元作业、描述符环上的同步对象自增与遮挡查询这三处延迟操作只等当前迭代记分板槽，信号置下一个槽 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5177-5184]。这只在"作业留在发出它的那一槽"时成立。

- 现象：Zink 的 `glbench -s fill` 偶发页错误，现场是 `requester 6 (plr)` 读多边形列表（[troubleshooting.md](troubleshooting.md) 表里的那一行）。判别实验各跑 40 次，只等当前槽时 40 次里出现 15 次（开发板实测，读数与判据见 [testing.md §2.4](testing.md#2.4%20Zink%20片元作业读多边形列表的页错误) 第 5 条）。同一实验里"等全部迭代槽"一组的 0/40 不能归因：那一组的等待掩码含要置信号的下一个槽（见下面"等待掩码去掉下一个槽"一条），片元作业没有执行。
- 原因（推断，由 [testing.md §2.4](testing.md#2.4%20Zink%20片元作业读多边形列表的页错误) 第 5 条上板确认）：本驱动的片元流在预编译内核发到它上面时换到下一个槽（几何着色器、细分、网格着色器、图元计数与统计查询、按字节数的变换反馈绘制、间接绘制的逐实例属性修正）。换槽之前发出的片元作业留在旧槽上，只等当前槽就等不到它：下一遍的分块器可以在这遍的片元作业还在读多边形列表时把块退回并重写。
- 做法：这三处延迟操作等的掩码取全部迭代槽去掉下一个槽（`dev->csf.sb.all_iters_mask` 去掉 `SB_ITER(sb_upd_ctx.next_sb)` 一位），信号仍置下一个槽，下一遍的同一段代码在这遍结束之前不会开始。只作用于 PAN_ARCH 小于 11 的直接等待；11 起的延迟操作经间接掩码表达，等哪一槽由 `cs_iter_sb_update` 的上下文决定。
- 等待掩码去掉下一个槽：
  - 约束：延迟操作要置信号的记分板槽在它开始等待之前就已加一，等待掩码含这一槽时它等的是自己，永远等不完；`cs_defer` 为此断言等待掩码不含信号槽 [参考: ext-src/mesa-main/src/panfrost/genxml/cs_builder.h:785-788]。结束片元作业的信号置在下一个槽上，掩码取全部迭代槽时正含这一槽：带断言的构建在第一次结束渲染通道时断言失败，D3D12 图形探针在第一次绘制时退出（开发板实测，退出码 `-1073740791`）；不带断言的构建录出等自己的指令，片元流停住，直到超时恢复 [推断]。
  - 不少等：`cs_iter_sb_update` 的每个分支先同步等下一个槽，再把它选为端点槽 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_cmd_buffer.h:814-821]；到这三处延迟操作时，下一个槽上只有本遍结束片元作业自己的信号。上游的注释原文："No need to wait for sb_upd_ctx.next_sb, this is taken care of in the cs_iter_sb_update() preamble." [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5174-5175]
  - 取值：Mali-G610 每个 CS 有 8 个记分板槽（开发板实测，[外部组件 › Mali-G610 › 开发板](../../../external/mali-g610/board.md)），迭代槽是 3～7 号，`all_iters_mask` 为 `0xf8`。下一个槽是 3 号时三处等 `0xf0`，是 7 号时等 `0x78`；当前槽与其余迭代槽都在掩码里。
- 不记"发出本遍 `RUN_FRAGMENT` 的那一槽"的理由：那样等待最少，但要逐个核对片元流换槽的全部路径，漏一处就回到只等当前槽的老问题；等全部迭代槽不依赖换槽路径。
- 代价：片元流每一遍多等前一遍的这些延迟操作完成，与分块的重叠少一层。只改等待掩码，命令流的其余部分与上游逐条相同。
- 与上游的不同：上游只等当前槽，本驱动等下一个槽以外的全部迭代槽。上游的预编译内核只发到计算子队列，没有这种换槽，等当前槽即可。
- 开关 `frag_end_wait_all` 保留名字与解析，但不再改变行为：打开时只写一行日志，说明这已经是缺省做法（[设备内存 › 一致性诊断开关](../../../umd-common/kmod-win/device-memory/design.md#一致性诊断开关)）。留着这个名字，旧驱动包的进程日志仍能归因到同一项。
- 上板结果：这一改动把同一负载的复现率从 15/40 降到 5/40，没有去掉触发条件（[testing.md §3](testing.md#3.%20验证记录) 里改等全部迭代槽之后的两行）。页错误与同一负载偶发的填充读回为 0，最终由作业序言的缓存失效取值消除：片元子队列不失效其它缓存，顶点与分块、计算两条子队列失效其它缓存之前先等片元子队列（[环的设计](../../scheduling/rings/design.md)缺省 `JobFlushCleanMask` 一段）。在这样的序言取值下，切片 `zink-fill` 两段各 40 次全过（见同一份验证记录）。等待掩码这一改动仍是缺省做法。


## 14. 分块堆与 TILER_OOM 回复的对照

对象是 §13 的现象：Zink 的 `glbench -s fill` 偶发 `requester 6 (plr)` 读多边形列表的页错误，初始 8 块时 20 次不出现、缺省 2 块时 20 次出现 8 次，初始 4、5 块或不增长时仍有（开发板实测）。按 kbase、panthor 与上游 PanVK 逐项对照分块堆的建堆、块头、增长、回复与回收。实现与开关见[内核缓冲与 tiler 堆的设计](../../memory/kernel-buffers/design.md)。

- 与两份参考都相同：块地址编码 `(va & ~0xFFF) | (size >> 12)`；新块的块头 64 字节写零；增长出来的块不链，地址经回复交给固件；回复把同一个编码地址写进 `heap_start` 与 `heap_end`、应答 `TILER_OOM`、翻 CSG 的门铃请求位再敲门铃；`in_flight = vt_start - frag_end`、`pending = vt_end - frag_end`；超过目标或到上限时回 0 块；分到块而组已离槽时退回 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_sched.c:1495-1582] [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf.c:1909-1960]。
- 与 kbase 不同、已改为照 kbase 的三处：
  1. 初始链的方向与首块：kbase 尾插，上一个块链到新块，首块是最早分配的那个；panthor 与原来的本驱动头插，首块是最后分配的那个。两种链都从首块走完全部初始块，固件看到的块数与大小相同，不会让片元作业读到未链接的块。
  2. `TILER_OOM` 已应答（挂起再恢复时固件把 ack 置成 req）、组不在运行或 VM 有过页错误时，kbase 不处理；原来的本驱动照样分块、写回复。开发板上这一现场的两次回复事件都挂着，不在本现象的路径上。
  3. 游标不合理时 kbase 按 1/1 申请，panthor 与原来的本驱动判队列出错。开发板读数 `vt_start 4 vt_end 3 frag_end 3` 合理，不在本现象的路径上。
- heap context 的共享属性：kbase 映射成不共享，panthor 与原来的本驱动是内部共享。heap context 的首字是空闲链的表头，`FINISH_FRAGMENT` 把用过的块挂回去，分块器在预留链用完之后从这里取块；三处差别里只有这一处碰到空闲链的读写。共享属性对这两种读写的影响在参考与手册里都查不到 [推断]，所以写成开关，缺省照 kbase。
- 没有改的差别：
  - 销毁次序：kbase 先同步终止组再释放堆；WDDM 下系统推迟销毁上下文，堆可能先于组销毁。开发板这一现场里上一个组在第 9 次建堆之前约 80 ms 已被终止，中间有一次 L2 清理，不在本现象的路径上。
  - kbase 释放 heap context 时清 L2 里的那一行，只在 GPU 架构号不小于 12 时执行；Mali-G610 的架构号是 10，不执行。
  - kbase 在内存紧张时从空闲的堆里回收块（shrinker），运行时不涉及。
  - Vulkan 驱动的初始块数 2（上游 5）：4、5 块时照样出现，不是原因；`FINISH_FRAGMENT` 与上游相同，等待掩码见 §13。
- 现场读数的读法：块序号按池计数，进程在第 9 次建堆之前建过、销毁过 8 个堆，所以第 9 个堆的两块是 17、18，增长出 19，不是同一个堆里的块被反复回收。页错误时的块头是固件与分块器改写之后的状态：`0x600000` 的 `next` 是 `0x800200`、另两块与 heap context 首字为 0，说明三块都不在空闲链上，`0x600000 → 0x800200` 是分块器把增长出来的块接在后面写的 [推断]。"三块没有连成一条"不说明驱动维护的链断了。
- 判别与修复后的判据：[testing.md §2.4](testing.md#2.4%20Zink%20片元作业读多边形列表的页错误) 第 9 条。
