# 中断与 DPC 的设计

本文件写三路中断怎么识别、ISR 与 DPC 各做什么、等待与屏蔽怎么配合，以及并发规则。寄存器的偏移与中断位见 [platform.md](platform.md)，对外的 Escape 与日志行见 [reference.md](reference.md)。

## 一个入口，三路靠状态寄存器分辨

WDDM 只给驱动两个回调：`DxgkDdiInterruptRoutine` 与 `DxgkDdiDpcRoutine`。线中断的 `MessageNumber` 恒为 0，ISR 无法从参数知道是哪条线。

因此 ISR 每次都把三组 `INT_STAT` 读一遍：

- 基址在 `AddDevice` 就按 job、mmu、gpu 定死，不依赖 dxgkrnl 连上几路、按什么顺序连。
- 索引与 `_CRS` 顺序一致：job 0、mmu 1、gpu 2。
- 只要有一路非 0 就认领本次中断。dxgkrnl 只连一路时，另两路的状态也会在那一次中断里被读走。

## ISR

顺序固定，四步：

1. 在 `HwOn` 判断之前，按回调表 `RKG_IRQ_SINKS.Domain[]` 的次序（显示、视频）让两个域认领，每个域都调、不短路（见[回调上层的表](#回调上层的表)）。显示（`RkgDispIsr`）排第一，因为 VOP2 与 GPU 不在同一个电源域；这一段归[垂直同步中断](../../../display/scanout/vsync/README.md)，本模块只让它排在前面。视频（`RkgVidIsrAll`，按 `driver/video_hw.c` 的次序表 `RkgVidIsrOrder` 依次调各视频单元的分支）排第二：视频与 GPU 也不在同一个电源域，各单元"在运行"为假时立即返回 `FALSE`、不读自己的寄存器，见[中断分派的设计](../../../video/platform/interrupts/design.md)。
2. `HwOn` 为假时不读任何 GPU 寄存器，只计数并返回 `FALSE`。显示或视频的任一域已认领时返回 `TRUE`，不按 GPU 中断记账。
3. 逐路读 `INT_STAT`。非 0 就写 `INT_CLEAR = 该值` 撤掉电平线，再用原子操作并进 `Pending`、加 `IsrCount`、记 `LastStat` 与 `LastIsrTime`。
4. 三路全 0 时，显示或视频的任一域已认领就返回 `TRUE`，都没有认领才计 `NotOurs` 并返回 `FALSE`；三路有位时调用 `DxgkCbQueueDpc` 后返回 `TRUE`。

第 2 步与第 4 步用同一个量判断"显示或视频已认领"：两个域的返回值在都调用完之后合成一个布尔量，两处都读它。新增与 GPU 不同电源域的域只改 `driver/device.c` 的表（与 `RKG_IRQ_SINK_COUNT`），新增视频单元只改 `driver/video_hw.c` 的次序表与该单元的描述，ISR 不动。

要点：

- 清源的值是刚读到的 `INT_STAT`，不是常量，只清本次认领的位。电平线在清掉之前一直是高，先清再处理才不会重复进中断。
- 多路线中断可能在不同 CPU 上并发进入同一个 ISR。`Pending` 用 `InterlockedOr`、计数用 `InterlockedIncrement`，不能用非原子操作。
- `NotOurs` 与 `WhileOff` 记识别不出来源的调用，落在 `MessageNumber` 那一路。线中断恒 0，这两套计数一律落在 job 的槽，实际是适配器级。
- ISR 里只调用 `DxgkCbQueueDpc`。完成上报用 `DxgkCbNotifyInterrupt`，统一在调度线程经同步例程做。

## DPC

`RkgDxgkDpcRoutine` 在 `DISPATCH` 执行。

1. 三路各用 `InterlockedExchange(&Pending, 0)` 取位，取到的位并进 `Seen`。取位不进同步例程，与 ISR 靠原子操作配合。
2. 有位的路依次执行 `GpuIrqDpcLine`：先经回调表的 `EngineLine` 转发引擎，job 路的 `GLB_IDLE` 应答经回调表的 `GlbEvents`。
3. 有任何位就调用 `KeSetEvent(&Dev->IrqEvent)`，唤醒 `GpuWaitIrq` 的等待者。
4. 按回调表 `Domain[]` 的次序（与 ISR 同序）调两个域的 `Dpc`：显示源待报的垂直同步并入同一个 DPC，归[垂直同步中断](../../../display/scanout/vsync/README.md)；视频的作业判定与各单元的 DPC（`RkgVidDpcAll`）见[中断分派的设计](../../../video/platform/interrupts/design.md)。
5. 最后无条件调用 `DxgkCbNotifyDpc`，本次没有位也调用。

每路的处理：

| 路 | 动作 |
|---|---|
| 全部 | 先由回调表的 `EngineLine`（`RkgEngineOnIrq`）把事件转给调度线程，在 `HwRundown` 之外；引擎不在 `OFF` 时日志限速 |
| job | `GLOBAL_IF` 位交回调表的 `GlbEvents`（`GpuIfaceGlbEvents`）应答 `GLB_IDLE`，在 `HwRundown` 之内；其余位在引擎不接受时记一行 |
| mmu | 低 16 位的每个 AS 故障位读 `AS_FAULTSTATUS`、`AS_FAULTADDRESS`、`AS_FAULTEXTRA` 并解码 |
| gpu | `GPU_FAULT` 读状态与地址；`PROTM_FAULT` 只记一行 |

- 引擎转发：job 的全部位、mmu 的故障位记进 `PendingJob`、`PendingMmu` 并置 `SchedWake`，返回"引擎是否接受"。
- 引擎接受过的 CSG 位不再按"意外中断"上报。引擎不在 `READY` 且本次加载启动过（`Generation` 非 0）时记 `D`，从没启动过才记 `W`。
- 日志限速：引擎不在 `OFF` 时，三路合计每秒最多 16 行 `irq` 日志，多出的只计数，下一秒补一行省略数。窗口用 `Interlocked` 切换，竞态最多多放或少放一两行。
- 访问寄存器前后持 `HwRundown`。无法获得时说明拆除已经开始，这一段跳过。
- mmu 路的位含义与后续处理归[进程地址空间](../../memory/process-vm/README.md)，本模块只解码并打印。

## 回调上层的表

`driver/hw.c` 回调上层只经一张表 `RKG_IRQ_SINKS`（`driver/irq_sink.h`），不点名调用显示、视频、调度、固件接口与 vop_mmu 的函数，`hw.c` 因此不进驱动的调用大环。`driver/device.c` 的 `AddDevice` 经 `GpuIrqInitLines` 登记一份静态常量表 `kRkgIrqSinks`，存进 `Dev->IrqSinks`。写法照运行时电源的执行端登记表 `RKG_RTPM_SINKS`。

| 项 | 指向 | 谁在什么位置调 | IRQL |
|---|---|---|---|
| `Domain[0]`（`disp`）的 `Isr`、`Dpc` | `driver/dispout_irq.c` 的 `RkgDispIsr`、`RkgDispDpc` | ISR 第 1 步排第一；DPC 第 4 步排第一 | `DIRQL`；`DISPATCH` |
| `Domain[1]`（`vid`）的 `Isr`、`Dpc` | `driver/video_hw.c` 的 `RkgVidIsrAll`、`RkgVidDpcAll` | ISR 第 1 步排第二；DPC 第 4 步排第二 | `DIRQL`；`DISPATCH` |
| `EngineLine` | `driver/engine.c` 的 `RkgEngineOnIrq` | `GpuIrqDpcLine` 开头，`HwRundown` 之外 | `DISPATCH` |
| `GlbEvents` | `driver/iface.c` 的 `GpuIfaceGlbEvents` | `GpuIrqDpcLine` 的 job 路有 `GLOBAL_IF` 位时，`HwRundown` 之内 | ≤ `DISPATCH` |
| `GlbStop` | `driver/iface.c` 的 `GpuIfaceStop` | `GpuEnterBroken`，在 `HwState` 记 `BROKEN` 之前 | ≤ `DISPATCH` |
| `GpuPowerNote` | `driver/vopmmu.c` 的 `RkgVopMmuNoteGpuPower` | `GpuPowerSeqOff` 在电源域还开着时（`0`）、`GpuPowerSeqOn` 在总线接回之后（`1`），诊断只读 | 同上下电序列 |

- `Domain[]` 的次序就是 ISR 认领与 DPC 处理的次序。ISR 每个域都调、不短路（各自清自己的电平源），返回值合成一个量。
- 登记时机：`AddDevice` 里早于 `RkgEngineInit` 与把设备上下文交给 dxgkrnl（`*MiniportDeviceContext = Dev`），之后在设备生命期内不变。ISR 在 `DIRQL` 无锁读表；`hw.c` 不判表指针为空，与 `RtpmHub.Sinks` 一样由 `AddDevice` 保证。
- `GlbStop` 与 `GpuPowerNote` 不是中断，但同属"`hw.c` 回调上层"（`GpuEnterBroken` 与上下电序列都在 `hw.c`），一并进表。
- 新增与 GPU 不同电源域的域：`RKG_IRQ_SINK_COUNT` 加一，在 `device.c` 的表里按优先级插一项，ISR 与 DPC 不动。
- 不按域在各自初始化时登记：ISR 在 `DIRQL` 无锁读表；表里每个入口本来就能在域没起来时安全返回（显示没有上下文时返回 `FALSE`，视频不在运行的单元不读窗口，引擎 `OFF` 时 `RkgEngineOnIrq` 什么都不做，`GpuIfaceGlbEvents` 看 `IfaceReady`，vop_mmu 没有窗口时只写 `not read`），固定表与原来的点名调用逐字等价；按域登记要另做发布与撤回的同步，中断路径的回归面大。

## 等待

三个函数配合，语义是"触发硬件前先清掉自己要等的位，再看 ISR 记下的位"。

| 函数 | 做什么 |
|---|---|
| `GpuArmWait` | 清 `Seen`、`Pending` 里的目标位，清 `IrqEvent` |
| `GpuSeen` | 原子读 `Seen` |
| `GpuWaitIrq` | 先看 `Seen`，再看 `INT_RAWSTAT`；超时后再各看一次 |

`GpuWaitIrq` 的规则：

- 只有中断已连上、且该路的屏蔽位包含要等的位时才采用中断模式，否则纯轮询。
- 中断模式下 `RAWSTAT` 先出现而 ISR 没有认领时，再给 ISR 2 ms。超时按轮询结果算，用 `INT_CLEAR` 清掉并记一行 `W`。
- 中断模式睡在 `IrqEvent` 上，每次 1 ms；轮询模式前 2 ms 每 10 µs 忙等，之后每 1 ms 睡一次。
- 超时返回 `STATUS_IO_TIMEOUT`。
- 不能只看 `INT_RAWSTAT`：中断模式下 ISR 已经把它清掉，轮询方会一直看不到。

`GpuArmWait` 必须排在触发命令之前。先触发再布置等待时，DPC 可能晚于 `GpuArmWait` 把位并进 `Seen`，等待就会在硬件没有完成时返回成功。复位序列按这个顺序写，详见[复位与缓存维护](../reset-cache/design.md)。

寄存器轮询（`GpuPollReg`、`GpuPoll32`）不分中断模式，归属上电与复位两类序列，见[上电与时钟](../power-clock/README.md)。

## 屏蔽

- `GpuSetMask` 先更新 `Irq[Index].Info.Mask` 镜像，再写 `Base + INT_MASK`。镜像给 0x800 的诊断与复位后的重写用。
- `GpuReprogramMasks` 按三份镜像整组重写。什么时候要重写见[复位与缓存维护](../reset-cache/design.md)。
- 缺省屏蔽：引擎启动后 MMU 只开 AS0 故障、JOB 全开、GPU 开两个故障位与两个完成位（`0x00020103`），数值见 [板上实测值 › 中断](../../../external/mali-g610/board.md#中断)。
- 用户 AS 的故障位由 `driver/vm.c` 在 AS 启用时逐位打开。
- bringup 全程三组屏蔽为 0，复位与固件启动用轮询模式，只有引擎启动才打开屏蔽。
- TDR 期间先把 JOB、MMU 屏蔽清 0，复位成功再整组恢复。
- 进入 `BROKEN` 或拆除时先三组清 0、三路 `INT_CLEAR` 写满，再把 `HwOn` 置假，免得电平线没人清。

## 同步例程

`HwOn` 是 ISR 第一眼要读的标志，只能在和 ISR 互斥的地方改。

- `RkgDxgkSynchronize` 包 `DxgkCbSynchronizeExecution`，回调在 `DIRQL` 执行、与 ISR 互斥，返回回调的返回值。
- 回调表没有存或回调失败时返回 `FALSE`；`IrqConnected` 为假时调用者不调用它，直接改。
- `GpuSetHwOn(TRUE)` 先调用 `ExReInitializeRundownProtection` 再置位；`GpuSetHwOn(FALSE)` 先清零，再在同步例程外面等所有持有者离开。
- 另有两处用同一机制：0x800 拷 `Irq[]` 计数；完成上报链在同步例程里调 `DxgkCbNotifyInterrupt` 再调 `DxgkCbQueueDpc`。

## 并发、IRQL 与加锁

| 位置 | IRQL | 规则 |
|---|---|---|
| ISR | `DIRQL` | 只读状态、清源、原子记位、排 DPC；不写日志、不等待、不分配 |
| DPC | `DISPATCH` | 取位、转发引擎、日志、应答固件；访问寄存器持 `HwRundown` |
| 同步例程 | `DIRQL` | 只做短动作：改 `HwOn`、拷三份 `Irq[].Info`、报一次中断 |
| 屏蔽（`GpuSetMask` 等） | ≤ `DISPATCH` | 要求 `HwOn` 为真；写入方与各自持的锁见"屏蔽的写入方"一节 |
| 等待（`GpuWaitIrq`） | `PASSIVE` | 轮询分支用 `KeDelayExecutionThread`；中断模式用带超时的 `KeWaitForSingleObject` |
| IRQ_TEST | `PASSIVE` | 由 Escape 调用，先夹超时再执行；持 `CtlLock`，改屏蔽时另持 `HwGate` 共享，mmu 路再持 `AsLock`、gpu 路再持 `FlushLock`，见"IRQ_TEST"一节 |

- `Pending`、`Seen`、两个计数、`Diag` 的各项都只用 `Interlocked` 操作，这三路不加自旋锁。
- ISR 与 DPC 之间：DPC 用 `InterlockedExchange` 取位，取位不依赖同步例程。
- 日志限速的三个全局量也只用 `Interlocked`，允许窗口切换时多放或少放一两行。
- DPC 里拿两把自旋锁：引擎转发的 `Eng->EvtLock` 与应答固件的 `Dev->ReqLock`。

## IRQ_TEST

- 三路的触发位由 `driver/mcupt.c` 的 `GpuIrqTestTriggerBit` 给出：job bit0、mmu bit16、gpu bit17（清缓存完成）。
- mmu 路用 bit16，即 AS0 的命令完成位（`REQ_COMPLETE`），不是故障位，引擎运行与否都一样。DPC 与调度线程只取 `MMU_INT_FAULT_MASK`（bit0～15），触发不会被当成页错误；驱动按 `AS_STATUS` 轮询等 AS 命令完成，ISR 清掉这一位不影响别的路径。位的含义见 [platform.md](platform.md#MMU%20中断的第%2016～31%20位)。
- 三路改屏蔽用同一条规则：加位与去位各做一次短的先读后写，每次都在 `HwGate` 共享之下，再按路取内层锁。加位写"屏蔽 | 位"；去位只在加位时读到的屏蔽本来没有这一位时做，写"屏蔽 & ~位"，本来就有这一位时去位一步什么都不做。不写回加位之前的整份屏蔽：等待期间别处改的位得以保留；等待期间复位把屏蔽清零时，去位写回的仍是 0，不会把复位之前的屏蔽重新打开。两步的取值由 `driver/mcupt.c` 的 `GpuIrqTestMaskAdd`、`GpuIrqTestMaskDrop` 给出。
- 各路的内层锁：
  - mmu 路取 `AsLock`：引擎运行时调度线程在 `HwGate` 共享加 `AsLock` 下经 `RkgMmuIrqSet` 先读后写 MMU 屏蔽里用户 AS 的位。
  - gpu 路取 `Dev->FlushLock`：软复位 `GpuGpuReset` 在这把锁下改写 GPU 屏蔽；别的清缓存也持它，并在进锁时按屏蔽里有没有清缓存完成位选择等中断还是轮询 `RAWSTAT`。gpu 路的加位、清缓存、去位在同一次持 `HwGate` 共享加 `FlushLock` 里做，等待上限是清缓存的 100 ms（`GPU_TIMEOUT_FLUSH_MS`），与用户 AS 路径持 `HwGate` 共享清缓存相同。
  - job 路不取内层锁：JOB 屏蔽的写入方都持 `CtlLock` 或 `HwGate` 独占，IRQ_TEST 持 `CtlLock` 与 `HwGate` 共享时它们进不来。
- 锁序：`CtlLock` → `HwGate` → `AsLock` 或 `FlushLock`，与引擎的锁序（全序见 `driver/wddmif.h` 第 10 节）和 Escape 的硬件计数器采样（`CtlLock` → `HwGate`）一致。job 与 mmu 两路的锁不跨中断等待：加位与去位各取一次，中间等 ISR 时不持锁。
- 加位时以等待 0 取 `HwGate` 共享，取不到就拒绝、不改屏蔽，不等复位做完；去位时等待取得，这一位不会留在屏蔽里。持独占的路径要么同时持 `CtlLock`（引擎停止、挂起与恢复、调度线程的复位，IRQ_TEST 持锁期间它们进不来），要么是不取 `CtlLock`、在一个调用内放门的单引擎复位，等待有界。加位时取不到 `HwGate` 共享，原因只会是单引擎复位。整卡 TDR 的 `ResetFromTimeout` 同样不取 `CtlLock`，但它按第三级同步调用，IRQ_TEST 是第二级 Escape（带 `HardwareAccess`），两级都保证驱动里只有调用它的这一个线程，两者不会同时运行 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:15、28-30]` `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-second-level.md:15、19、29]`。
- 引擎对象不存在时不取 `HwGate` 与 `AsLock`；引擎 `OFF` 时同样取：`HwGate` 与 `AsLock` 在 `AddDevice` 建引擎上下文时初始化，`RemoveDevice` 才释放。

### 屏蔽的写入方

三路屏蔽只经 `driver/hw.c` 的 `GpuSetMask`、`GpuSetMasks` 与 `GpuReprogramMasks` 写。各写入方持的锁：

| 写入方 | 改哪几路 | 持的锁 |
|---|---|---|
| 上电 `GpuOpPowerOn`、残留状态恢复 `GpuLeftoverStopLocked`、软复位操作 `GpuOpReset`（经 `GpuGpuReset`） | 三路 | `CtlLock`（设备启停层的调用者） |
| 固件启动 `GpuOpFwStart`、停 MCU `GpuMcuHaltAndDisable` | 三路、job | `CtlLock`；整卡复位中经 `GpuFwResetHalt`、`GpuFwReloadAndStart` 调用时持 `HwGate` 独占 |
| `GpuGpuReset` | gpu，并按 `Info.Mask` 重写三路 | `FlushLock`，调用者另持 `CtlLock` 或 `HwGate` 独占 |
| `GpuGpuSuspend`、温断电、冷拆除 | 三路 | `CtlLock` |
| ping `GpuOpPing` | job | `CtlLock`（Escape 操作） |
| 引擎启动、引擎停止 | 三路 | `CtlLock` |
| 引擎挂起、恢复 | 三路 | `CtlLock` 与 `HwGate` 独占 |
| 调度线程的复位 `RkgResetRun`（开始时清零 job、mmu，结束时恢复或清零） | 三路 | `CtlLock` 与 `HwGate` 独占 |
| 整卡 TDR 的 `ResetFromTimeout`（开始时清零） | job、mmu | `HwGate` 独占 |
| 单引擎复位 `RkgHwqResetHwSelf`（开始时清零 job、mmu，结束时恢复或清零） | 三路 | `HwGate` 独占 |
| 整卡 TDR 的 `RestartFromTimeout`（恢复或清零） | 三路 | 不持驱动的锁；WDDM 第三级同步，驱动里只有它一个线程 |
| 用户 AS 的故障中断位 `RkgMmuIrqSet` | mmu | `HwGate` 共享与 `AsLock` |
| AS0 停用 `GpuMmuSuspend` | mmu | `CtlLock` |

- `RestartFromTimeout` 是唯一不持驱动锁的写入方。它与 IRQ_TEST 不会同时运行：它按 WDDM 第三级同步调用，IRQ_TEST 是第二级的 Escape（带 `HardwareAccess`），两级都保证驱动里只有调用它的这一个线程 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:13-15、30] [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-second-level.md:13-19、29]。
- `AddDevice` 的 `GpuIrqInitLines` 把三份 `Info.Mask` 置 0 并登记回调表，此时还没有别的线程。

## 依赖

- 依赖[上电与时钟](../power-clock/README.md)：只有 `HwOn` 为真时才读 GPU 寄存器；上电完成之前中断不可用，等待只能轮询。
- 依赖引擎上下文：回调表的 `EngineLine`（`RkgEngineOnIrq`）需要引擎已经建立，引擎在 `OFF` 时只返回"没有接受"。
- 依赖 `driver/device.c` 的 `AddDevice` 登记回调表（见[回调上层的表](#回调上层的表)）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 单入口 ISR 固定读三组状态 | 线中断的 `MessageNumber` 恒 0，没有别的来源可用；dxgkrnl 连几路都不影响正确性 | 每路各建一个中断对象 | 维护者决定 |
| ISR 里清源 | 电平线在清掉之前一直为高，不清就会反复进中断 | 交给 DPC 或线程清 | 代码 |
| `Pending` 用 `InterlockedOr` 并位 | 三路可能在不同 CPU 上并发进 ISR；非原子操作会丢位 | 在中断锁里改 | 维护者决定 |
| 同步例程只留给 `HwOn`、计数拷贝与完成上报 | 取位与等待已用原子操作；进同步例程只增加 `DIRQL` 占用 | 全部改走同步例程 | 维护者决定 |
| 等待同时看 `Seen` 与 `RAWSTAT` | ISR 会先清 `RAWSTAT`，只看它会遗漏事件；只看 `Seen` 则在中断没连上时一直等待 | 只用 `RAWSTAT` | 代码 |
| 引擎不在 `OFF` 时限速日志 | 每个作业完成与每次清缓存都会来一次中断，不限速会淹没日志 | 每路每中断一行 | 代码 |
| DPC 末尾无条件调 `DxgkCbNotifyDpc` | VidSch 在处理 ISR 与同步例程里报的 `NotifyInterrupt`，漏调会丢完成 | 有位才调 | 维护者决定 |
| IRQ_TEST 的判据用该路 `IsrCount` 增量 | WDDM 下引擎恒在运行，清的 `Seen`、`Pending` 会吞掉真实事件 | 清并读 `Seen` | 维护者决定 |
| IRQ_TEST 在引擎运行时也可以执行 | WDDM 下 `StartDevice` 之后恒是 `FW_RUNNING` 加引擎 `READY`，按状态拒绝会让这个码恒回 `STEP_STATE` | 引擎运行时一律拒绝 | 维护者决定 |
| IRQ_TEST 的 mmu 路用命令完成位 bit16 触发 | bit16～31 是 AS n 的命令完成，不是故障（panthor `panthor_mmu_fault_mask`）；DPC 与调度线程只取 bit0～15，引擎运行时触发也不会被当成故障，引擎 `OFF` 时也不再在 DPC 里留一行状态为 0 的 `mmu: AS0 fault` | 用 bit0（页错误位），引擎运行时拒绝 | 参考 |
| IRQ_TEST 的 mmu 路加位、去位各在 `HwGate` 共享 → `AsLock` 下先读后写 | 调度线程在同样两把锁下改同一个屏蔽；只持 `CtlLock` 写回整份旧值会冲掉等待期间调度线程改的位 | 只持 `CtlLock`，结束时写回整份旧值 | 代码 |
| IRQ_TEST 的 job、gpu 两路同 mmu 路，加位、去位都在 `HwGate` 共享下先读后写（gpu 路内层取 `FlushLock`，job 路不取内层锁），只去掉触发位 | 调度线程的复位与单引擎复位在 `HwGate` 独占下改写三路屏蔽，不取 `FlushLock`；写回整份旧值会在等待期间屏蔽被复位清零之后把它重新打开 | job 路只持 `CtlLock`、结束时写回整份旧值；gpu 路只持 `FlushLock` 写回整份旧值 | 代码 |
