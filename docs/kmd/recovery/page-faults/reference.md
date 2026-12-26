# 页错误的接口与日志

本文写页错误上报的字段填法、日志行、计数器与组状态。

## 1. 页错误上报的字段

本驱动只有一个节点 0。节点与引擎序号都填 0。下表是 `DmaPageFaulted` 的字段；硬件队列的载荷见 [§1.1](#1.1%20硬件队列的载荷)。

| 字段 | 填入 |
|---|---|
| `FaultedFenceId` | 故障项到达退役表头时的号：肇事 WDDM 作业自己的号；被抢占保留的，取认领它的重提交的新号；肇事项已不在任何表上的，取接过故障的下一次提交的号。由退役表在它之前的提交都完成之后上报，满足"最后完成值 < 号 ≤ 最后提交值" |
| `FaultedPrimitiveAPISequenceNumber` | `ULONGLONG_MAX` |
| `FaultedPipelineStage` | `DXGK_RENDER_PIPELINE_STAGE_UNKNOWN`（0） |
| `FaultedBindTableEntry` | `UINT_MAX` |
| `PageFaultFlags` | 写故障加 `WRITE`；找不到肇事包加 `FENCE_INVALID`；硬件调度下没有肇事作业、只有组的硬件上下文时再加 `HW_CONTEXT_VALID` |
| `FaultedVirtualAddress` | `AS_FAULTADDRESS` 的读值 |
| `NodeOrdinal`、`EngineOrdinal` | 0 |
| `PageTableLevel` | 由异常码换算，叶 = 0 |
| `FaultErrorCode` | `{IsDeviceSpecificCode = 0, GeneralErrorCode = DXGK_GENERAL_ERROR_PAGE_FAULT}` |
| `FaultedProcessHandle` | 该 VM 所属进程的 `hDxgkProcess`；取不到时 NULL |

- 访问类型为 3（write）才置 `WRITE`。execute、read、atomic 都不置。
- 层号只在异常码 `0xC0`～`0xDB` 且低 3 位不超过 3 时换算；其他异常码填 0。
- `FenceValid` 为假时，`FaultedFenceId` 填 `LastCompletedFenceId`，并置 `FENCE_INVALID`。
- `FaultedFenceId` 不得低于已报出的最大编号：系统按它抬节点 0 的完成值，报低了就判 `0x119` 子类型 1。系统按它抬完成值时也把它之前的提交当作完成，所以驱动在它之前的提交都完成之后才报（退役表顺序）。节点 0 没有当场上报的路径，上报器的改报分支（低于最后上报值时改报那个编号，记 `ddi: node 0 page fault fence … below the last reported …`）在节点 0 上不会走到。页错误上报同样计入完成上报的单调性，见 [调度与提交 › 完成上报与栅栏 › 退役表与完成上报](../../scheduling/fences/design.md#KMD-SCH-FENCE-RET%20退役表与完成上报)。
- 本驱动不置 `ADAPTER_RESET_REQUIRED`、`ENGINE_RESET_REQUIRED`、`FATAL_HARDWARE_ERROR`。
- 已声明硬件调度时改报 `DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED`，字段是同一个结构之外的硬件队列载荷：`FaultedFenceId` 是进度栅栏号（64 位），`FaultedVirtualAddress` 是故障地址，联合体里按标志位三选一。见 [§1.1](#1.1%20硬件队列的载荷)。

### 1.1 硬件队列的载荷

`DXGKARGCB_NOTIFY_INTERRUPT_DATA` 的 `HwQueuePageFaulted`。[SDK: shared/d3dkmddi.h:1106-1132]

| 字段 | 填入 |
|---|---|
| `FaultedFenceId` | 肇事硬件队列作业的进度值；没有肇事作业时 0 |
| `FaultedVirtualAddress` | `AS_FAULTADDRESS` 的读值 |
| `FaultedPrimitiveAPISequenceNumber` | `ULONGLONG_MAX` |
| `FaultedHwQueue` | 运行时硬件队列句柄（建队列时系统给的 `hHwQueue`），且必须是本设备启动之后为这个进程交来的那一个（`RkgHwqRtHandleLive`）；有 `HW_CONTEXT_VALID` 时不填 |
| `FaultedHwContext` | 组的运行时硬件上下文句柄（建上下文时系统给的入参）；只在 `HW_CONTEXT_VALID` 时填 |
| `FaultedProcessHandle` | 只在 `PROCESS_HANDLE_VALID` 时填。本驱动不置这一位 |
| `PageFaultFlags` | 写故障加 `WRITE`；没有肇事作业加 `FENCE_INVALID`；载硬件上下文时加 `HW_CONTEXT_VALID` |

来源按优先级取：肇事的硬件队列作业 → 组的硬件上下文。肇事作业要求进度值与运行时队列句柄齐，**且那个句柄是本设备启动之后为这个进程交来的**，缺一样就降一级；两条都没有时不发通知（见第 1.1 节最后一条）。

| `NodeOrdinal`、`EngineOrdinal`、`FaultedPipelineStage`、`FaultErrorCode` | 与 `DmaPageFaulted` 同 |

- 三个句柄共用联合体的一槽，只能填一个。填哪个由 `PageFaultFlags` 的 `HW_CONTEXT_VALID`（0x40）与 `PROCESS_HANDLE_VALID`（0x80）决定，两位都是 `DXGK_PAGE_FAULT_FLAGS` 的位定义。[SDK: shared/d3dkmdt.h:2309-2330]
- 置了 `FENCE_INVALID`（0x2）、没有置 `HW_CONTEXT_VALID`（0x40）、复位位也没有置时，该 DPC 记录 `0x119`（`VIDEO_SCHEDULER_INTERNAL_ERROR`）子类型 `0xD` 并进入出错处理；`PROCESS_HANDLE_VALID`（0x80）只决定联合体取哪个对象，置了不影响这条判定。因此这种情况本驱动不发通知，只记 `W hwq:` 行并计数。这一条取自系统反汇编 `dxgmms2!VidSchiProcessHwQueuePageFaultedDpc`（只测 0x40、0x4、0x8 三位）与开发板实测（`PageFaultFlags` = 0x2）。
- `HW_CONTEXT_VALID` 与 `PROCESS_HANDLE_VALID` 都没有 `ADAPTER_RESET_REQUIRED` 那样的附加要求；本驱动只用“载硬件上下文”这一种组合，不置 `PROCESS_HANDLE_VALID`。
- 句柄要先核一遍：`FaultedHwQueue` 只填系统在本设备启动之后为这个进程交来的那一个（`CreateHwQueue` 记账、`DestroyHwQueue` 删、`StartDevice` 清空，见 `RkgHwqRtHandleLive`）。设备重启之前交来的、已拆队列的、别的进程的句柄系统在那个 DPC 里解不出队列对象，读到空指针就是 `0xD1`（开发板实测：载荷只带这个句柄、没有 `FENCE_INVALID`）；核不上就降级到组的硬件上下文，再没有就只记日志不报，`D hwq: page fault attribution:` 之后另有一行 `W` 写明句柄与进程。

## 2. 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `mmu: AS%u fault status=%08x (exception 0x%02x, access %u, %s, source 0x%04x) addr=%016llx extra=%016llx; core %u (%s) utlb %u requester %u (%s) access %s` | `E`，状态为 0 时 `W` | DPC 读到的故障状态与地址；分号之后是来源编号的解码，见 §2.4 |
| `vm: unhandled page fault in AS%u (vm %u) at va %016llx: status %08x (exception 0x%02x, access %u, %s, source 0x%04x); core %u (%s) utlb %u requester %u (%s) access %s` | `E` | 调度线程读到的现场；解码同上一行。两行的状态字是先后两次读寄存器的结果，可以逐字段比对 |
| `vm: AS0 (MCU) page fault: AS0 fault interrupt masked until the engine is reset, restarted or resumed (MMU INT_MASK %08lx -> %08lx)` | `W`，每次关屏蔽一行 | `AS0` 页错误关掉了 MMU 中断屏蔽的第 0 位：固件继续访问出错的地址不再反复进中断。括号里是关之前与之后的屏蔽值。这一位由固件启动、`START`、慢复位⑧、TDR 重启⑧、硬件调度的引擎复位与温恢复重新打开。位已经关着时不再写这一行 |
| `vm: fault va %llx in vm %u: <现状>; <最近解除> (fault line #%ld)` | `W`；每次设备启动第 16 次之后每 64 次一行 `D`（上限可由 `PfFirst` 调，见 §2.5） | 出错地址在该 VM 映射变更表里的归属，紧跟在各 AS 的 `vm: unhandled page fault` 行之后。两段的取值见 §2.1 |
| `sched: CS_FATAL group %u CSG %lu CS %lu: command stream not dumped: %s (CS_FATAL #%ld, this reason #%ld)` | `I`，每种原因第一次与之后每 64 次 | 这次 `CS_FATAL` 不转储：每次设备启动的前 4 次（`PfFirst` 可调）已经转储过、组没有 VM、该 CS 没有队列对象，或转储请求的格子都占着 |
| `pfscan #%lu …` 一组 | `W` | 开关 `PfScan` 开时的页错误现场扫描，格式见 §2.4 |
| `pfscan: only the first %lu page fault(s) of each device start are scanned (PfFirst %lu); page fault #%ld …` | `I`，只写第一次 | 扫描的次数到了上限，之后的页错误不扫描 |
| `start device: PfScan %lu, PfFirst %lu (…)` | `I`，两个值有一个不是 0 时 | 设备启动时读到的开关值与由它得出的三个上限；第三个是 `pfscan`（`PfScan` 开）或 `pfheap`（关）的次数 |
| `pfheap #%lu …` 一组 | `W` | 开关 `PfScan` 关时（缺省）页错误的分块堆现场：每个堆一行上下文、每块一行块头，不扫内存，以 `pfheap #<n> done (vm <v> fault va <va>)` 结束。每次设备启动前 4 次（`PfFirst` 可调），格式见 §2.4 |
| `pfheap: only the first %lu page fault(s) of each device start log the tiler heaps (PfFirst %lu); page fault #%ld …` | `I`，只写第一次 | 堆现场的次数到了上限，之后的页错误只计数 |
| `pfdump #%lu: …` 一组 | `W` | `CS_FATAL` 的命令流转储，格式见 §2.2 |
| `pfdump pre-read: on (PfPreRead %lu): …` | `I`，本次加载第一次做快照时 | 开关 `PfPreRead` 已开，提交前快照开始工作（§2.3） |
| `pfdump pre-read: fence %u on wddm group %u not snapshotted: %s (this reason #%ld)` | `W`，每种原因第一次与之后每 64 次 | 这次提交没做快照：IRQL 不是 PASSIVE、组没有 VM 或进程已销毁、分配不到读缓冲、页表走查打不开（其后带走查的原因）。提交仍正常进行 |
| `sched: group %u on faulting VM %u: FATAL_FAULT (faulted fence %u%s)` | `W` | 该组被标成 fatal；括号里是肇事 fence，找不到时是 `, none in flight` |
| `sched: group %u killed (destroyed %u timedout %u fatal_queues %08x) cause %s, report %s` | `I` | 组终止完成；页错误杀组的原因是 `page fault`、上报是 `none`（页错误由本模块自己报），其余原因与上报见[故障检测 › 驱动杀组之后的上报](../fault-detection/design.md#34-驱动杀组之后的上报) |
| `pagefault: page fault AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) fence %u level %lu process %p: queued on the retire entry, DMA_PAGE_FAULTED follows when every earlier fence has completed` | `W` | 软件调度：故障已记到肇事退役项上，上报要等它之前的提交都完成。虚拟机进程的行在 `process %p` 之后加 `, vm …`（或 `, vm unknown`） |
| `pagefault: page fault AS%lu … fence %u … : queued on the held entry (the submission was preempted and left the system's hardware queue), DMA_PAGE_FAULTED goes out with the fence of its resubmission` | `W` | 软件调度：肇事项被抢占保留，故障记在保留项上，等重提交的新号 |
| `pagefault: page fault AS%lu … fence %u … : the faulting submission is on no table any more, DMA_PAGE_FAULTED goes out with the next submission of this context once the group is dead` | `W` | 软件调度：肇事项已不在任何表上，杀组之后故障记在组上（`RKG_GROUP.PfNext`） |
| `pagefault: fence %u (AS%lu vm %lu, wddm group %lu, context %p) is on no table any more (…): not reported now, the page fault at va %llx goes out with the next submission of this context` / `… is not reported (%s)` | `W` | 上一行的结果：记到组上了，或没记的原因（上下文已不在、在销毁、组没被判死、组上已记着一条） |
| `pagefault: held fence %u of wddm group %u carried a page fault at va %llx: resubmitted as fence %u, …` / `pagefault: fence %u of wddm group %u (context %p) takes over the page fault at va %llx of fence %u: …` | `W` | 重提交认领了带故障的保留项；或一次提交接过组上的故障 |
| `pagefault: DMA_PAGE_FAULTED fence %u va %llx flags 0x%lx level %lu process %p (reported in retire order; fence source: %s, original fence %u; last completed %u, last submitted %u)` | `W` | 退役表按序报出了这条页错误（在它之前的 `retire: DMA_COMPLETED` 之后）；来源是肇事作业的退役项、认领保留项的重提交，或这个上下文的下一次提交 |
| `pagefault: held fence %u of wddm group %u (…) carried a page fault at va %llx: released without DMA_PAGE_FAULTED (%s)` / `pagefault: fence %u of wddm group %u (…) carried a page fault at va %llx for the next submission of the context: released without DMA_PAGE_FAULTED (%s)` | `W` | 保留项或组上的故障没等到可报的号就放掉（上下文销毁、整卡复位、引擎停止、冷重装），不上报 |
| `pagefault: DMA_PAGE_FAULTED AS%lu vm %lu va %llx status %08x flags 0x%lx process %p%s not reported: no faulting job in flight (#%ld)` | `W` | 软件调度下找不到肇事作业，这一条没有上报：载荷只带 `FENCE_INVALID`，系统会判 `0x119` 子类型 `0xD`。第一次写全原因，之后只写现场与计数；`process %p` 之后的 `%s` 是虚拟机归属后缀（宿主进程为空串，写法见[故障归属与虚拟机退出清理 › reference.md](../../../virtualization/kmd-pv/fault-cleanup/reference.md)） |
| `pagefault: HWQUEUE_PAGE_FAULTED AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) progress fence %llu rt hw queue %p hw context %p%s%s process %p%s` | `W` | 硬件队列的故障已上报；两个句柄里只有一个是有效值（另一个是 `0`）；最后的 `%s` 是虚拟机归属后缀（宿主进程为空串） |
| `hwq: HWQUEUE_PAGE_FAULTED va %llx: progress fence %llu, rt hw queue %p, hw context %p, flags 0x%x level %lu, process %p (hw queue fault #%ld, fallback #%ld%s%s)` | `W` | 硬件队列的故障已送进通知例程；`%s` 为 `, fence unknown` / `, reported against the hardware context` |
| `hwq: page fault attribution: AS%lu vm %lu va %llx: no source (slots %lu, groups matched %lu, in-flight candidates %lu, culprit %s rank %lu): the fault is logged without a notification, later occurrences are only counted (#%ld)` | `D`，前 8 次与之后每 64 次 | 两条来源都没有（肇事的硬件队列作业、组的硬件上下文）。括号里是判定依据：槽数、匹配到的组数、有在飞作业的队列数、挑中的作业是 `none` 还是软件调度的作业，及其取出依据（0 在飞表头、1 覆盖取出点、2 `CS_FAULT`） |
| `hwq: page fault attribution: slot %lu group %u state %u vm %lu queues %u, this VM` / `…, another VM` 与随后的 `… slot %lu group %u cs %lu: no queue object, this VM` / `… cs %lu: the in-flight list is empty, this VM` / `… cs %lu: head progress %llu runtime queue %p, this VM` | `D`，前 8 次故障 | 上一条的展开：槽里有组的都打一行（状态、队列数、组的 VM 号，是本 VM 的写 `this VM`、别的 VM 的写 `another VM`），是本 VM 的组再逐队列打一行，取值是这三种之一：没有队列对象、未完成表为空、表头的进度值与运行时队列句柄。槽里没有组时这一槽一行都不打。匹配组数为 0 说明槽 / VM / 状态这道门没过；候选数为 0 而匹配组数为 1 说明未完成表是空的 |
| `hwq: HWQUEUE_PAGE_FAULTED va %llx not reported: neither the faulting job (progress fence, runtime hw queue) nor the group's hardware context is known, and the system bugchecks 0x119 subtype 0xD without one (hw queue fault, unreported #%ld, fallback #%ld); flags 0x%x level %lu, process %p` | `W` | 没有可归属的对象，这一条没有上报；出错的组已经杀掉了 |
| `retire: fence %u finished with error 0x%08x (job failed / cancelled; reported as completed so the node keeps moving)` | `W` | 被杀组的作业带错退役。fatal 的错误码是 `0xC000000D` |
| `ddi: node %u page fault fence %u is below the last reported %ld: reported %u instead (the system takes the faulted fence as the node's completed fence, a lower number is an invalid fence ID: 0x119 subtype 1); later occurrences of this reason are only counted` | `W`，每个节点只记第一次 | 肇事 fence 比已报出的最大编号小，改报后者。节点 0 的页错误只在号大于最后完成值时上报，不出现这一行 |
| `ddi: DxgkCbSynchronizeExecution failed: interrupt type %d not reported` | `E` | 上报没有送到系统 |

- `pagefault:` 行的 va 按十六进制打印，fence 按十进制打印；va 不带 `0x` 前缀。
- `sched: CS_FATAL …` 行由 CS 事件路径另记，可能紧跟在 `vm:` 行之后。`CS_FAULT` 一行格式相同，只是开头换成 `CS_FAULT`、字段取自 CS 输出区的 fault 一组：

  ```
  sched: CS_FATAL group %u CSG %u CS %u: exception 0x%x data 0x%x info 0x%llx; ring extract %llx insert %llx; status snapshot cmd_ptr %llx blocked_reason %u status_wait %08x scoreboards %08x
  ```

  | 字段 | 来源 | 是不是出错那一刻的值 |
  |---|---|---|
  | `exception`、`data`、`info` | CS 输出区的 `fatal`（或 `fault`）与 `fatal_info`（或 `fault_info`） | 是，固件随事件写 |
  | `ring extract` | 该队列环接口的输出区 `extract`，单调字节偏移 | 是：固件随命令流前进写回，panthor 的 `CS_FAULT` 处理同样在事件里直接读它定位作业 [参考: linux/panthor/panthor_sched.c:1540]。与推入行 `sched: fence … CS <n>: seqno … ring [<起>, <止>)` 对照，落在哪个区间就是哪次推入的作业 |
  | `insert` | 主机自己的写入点 | 是 |
  | `cmd_ptr`、`blocked_reason`、`status_wait`、`scoreboards` | CS 输出区的 `status_cmd_ptr`、`status_blocked_reason`（取低 4 位）、`status_wait`、`status_scoreboards` [参考: linux/panthor/panthor_fw.h:82] | 不一定：固件在组挂起与 CSG `STATUS_UPDATE` 确认时刷新这一组 [参考: linux/panthor/panthor_sched.c:1271]，本驱动在队列半个作业超时没有进展时发的 `STATUS_UPDATE`（`RkgCsgStatusUpdateAsyncLocked`）也会刷新；固件在 CS 出错时是否也刷新，本机参考里查不到，按不刷新处理 [推断]。事件里不另发请求，行里因此标 `status snapshot`。组自上槽以来没有挂起、也没有状态请求时，这是更早的快照。判法：`cmd_ptr` 落在出错那次推入的流里（推入行的 `stream <地址>+<字节数>`）或等于出错地址，才当作出错时的指令位置 |

  两块都在 CPU 一侧不经缓存（CS 输出区在固件共享段，环接口是写合并映射），读之前做一道内存屏障，不需要缓存维护。

### 2.1 归属行的取值

- `<现状>` 是覆盖出错地址的最新一条变更：
  - 映射：`mapped by alloc #<序号> [<起>, <止>) at <时刻> ms`。
  - 解除：`not mapped`。
  - 表里没有覆盖它的记录：`no mapping change covers it in the last <n> changes (oldest at <时刻> ms)`，`<n>` 是表里的条数（最多 256），括号里是最旧一条的时刻。
- `<最近解除>` 查解除映射表（只收解除，1024 条，见 [design.md §9](design.md#9.%20映射变更表与归属行)），三种写法：
  - 查到：`last unmapped at <时刻> ms (alloc #<序号> [<起>, <止>), last completed fence <f>)`。
  - 查不到，表里是 VM 建立以来的全部解除（累计不超过 1024 次）：`never unmapped since the vm was created (<n> unmap(s) recorded)`。这才说明这个地址在本 VM 里从没解除过。
  - 查不到，表已覆盖过：`not unmapped in the last <n> unmaps (oldest at <时刻> ms)`。只说明最近 `<n>` 次解除里没有它，更早的不知道。
  - 12-26 之前的驱动在映射变更表里查，查不到一律写 `never unmapped in the recorded window`，在增删频繁的进程里会误报。
- 序号是分配日志 `alloc %p (#%ld)` 里的号；解除的记录多数是 0（VidMm 解除映射时不给分配句柄）。
- 时刻是开机以来的毫秒数（`GpuNow100ns / 10000`）。它与日志行首的 `[秒.微秒]` 是同一个钟（`driver/log.c` 的 `GpuLogWrite` 用 `GpuNow100ns` 写行首），可以直接对照。
- `last completed fence` 是那次解除执行时节点 0 最后上报 `DMA_COMPLETED` 的号。
- 时效：表在叶级 `UPDATE_PAGE_TABLE` **执行**时记，不是生成时；`pg upd#` 行是生成时写的，两者的时刻可能相差一个分页包的延迟。
- 地址从来没有映射过时（例如读到一个被当成地址的数据），这一行写 `no mapping change covers it …` 与 `never unmapped since the vm was created …`（解除不到 1024 次时）或 `not unmapped in the last …`。映射变更表只覆盖最近 256 次变更，更早的映射会被挤出。

### 2.2 命令流转储（`pfdump`）

```
pfdump #<n>: group <g> CSG <s> CS <c> fence <f> seqno <q> exception 0x<e> info 0x<i> extract <x> insert <y>; stream <va>+<size>, init stream <va>+<size>, <m> mov48 target(s)[; caches not flushed (<原因>)]
pfdump #<n> stream +<off>: <w0> <w1> <w2> <w3>
pfdump #<n> init +<off>: <w0> <w1> <w2> <w3>
pfdump #<n> target <va> (mov48 r<reg> at <stream|init> +<off>): <w0> … <w7>
pfdump #<n> target <va> (mov48 r90 at init +<off>, subqueue context): <w0> … <w7>
pfdump #<n> target <va> +40: <w8> … <w15>
pfdump #<n> user syncobjs <va> (iter_sb <i>): vertex/tiler seqno <q> status <s>, fragment seqno <q> status <s>, compute seqno <q> status <s>
pfdump #<n> user syncobjs <va> +40: vt passes <p>, fragment pass <p> (<t> with tiling), wait point <w>, vt seqno <q>
pfdump #<n> chain ts head <va> tail <va>: <节点 va>{<next> <reports> <avail>} … <结尾>
pfdump #<n> chain ts_done head <va> tail <va>: <节点 va>{<next> <reports> <avail>} … <结尾>
pfdump #<n> line <va>: <w0> … <w7>
pfdump #<n> pre <va>: <w0> … <w7>
pfdump #<n> cs<k> fbd <va> (mov48 r40 <指针> at stream +<off>): tiler_ctx <va>
pfdump #<n> cs<k> tiler ctx <va> (<来处>): polygon_list <原文> (va <va>, high 16 bits <hhhh>) heap <va> geom_buf <va> geom_buf_size <字节> completed_top <va> completed_bottom <va> hierarchy_mask 0x<m> sample_pattern <p> fb <宽>x<高> layers <c> layer_offset <o>; words 0-13 <w0> … <w6>
pfdump #<n> cs<k> tiler ctx <va> +40: <w0> … <w7>
pfdump #<n> cs<k> heap desc <va> (tiler ctx <va>): size <字节> base <va> bottom <va> top <va>; words 0-7 <w0> … <w3>
pfdump #<n> cs<k> polygon list <va> <±off> (tiler ctx <va>): <w0> … <w7>
pfdump #<n> cs<k> polygon list <va> scan (tiler ctx <va>): <r> of <b> byte(s) read, <范围>; <z> zero, <p> in completed chunk(s), <c> in the current chunk <块>, <o> other[: +<off> <原文>, …]
pfdump #<n> cs<k> polygon list <va> source (tiler ctx <va>): fault va <va>; words equal to it under mask 0000ffffffffff80 in <m> chunk(s) [<块>[(current)] …]: <r> of <b> byte(s) read, <h> hit(s)[: <va> (<±off>) <原文>, …][; nearest <va> (<±off>) <原文>, distance <d>]
pfdump #<n> peer cs<k>: group <g> fence <f> seqno <q> extract <x> insert <y>, <j> job(s) in flight; stream <va>+<size>, <r> of <b> byte(s) read[ (<原因>)]
pfdump #<n> done: <总行数> line(s)
```

- `<n>` 是这次设备启动以来第几次 `CS_FATAL`，只有前 4 次有转储（`PfFirst` 不为 0 时取它的值，见 §2.5）。重启 GPU 设备之后从 1 重新计。
- 转储的是报 `CS_FATAL` 的那一条 CS（首行的 `CS <c>`），不一定是页错误里出错的作业所在的 CS。片元作业读多边形列表出错之后，同组里报 `CS_FATAL` 的可以是另一条子队列：开发板实测，`glbench -s fill` 的六次片元作业页错误（`pfscan` 的 `cs1` 一行 `job at extract` 指向片元作业）都由计算子队列 `CS 2` 报 `CS_FATAL`（`exception 0x48`），转储里的流与上下文都是计算子队列的。同组顶点与分块、片元两条子队列的在飞作业与它们的平铺器上下文写在本组末尾的平铺器上下文一段（见下文）。
- 找不到覆盖 `extract` 的作业时，首行的 `fence … seqno …` 不写，`stream …` 一段换成 `no in-flight job covers extract <x>`，只转储初始化流。
- `fence` 是覆盖作业的提交 fence（与推入行 `sched: fence <f> -> …` 相同）；硬件队列的作业是进度值（与 `hwq: progress fence <f> -> …` 相同）。`stream <va>+<size>` 与同一作业推入行的 `stream` 相同。
- `init stream` 是同一队列 seqno 1 那次推入的流；队列还没有推入过非空作业时是 `0+0`。
- 流的每行 4 个字，每个字 16 位十六进制，`+<off>` 是该行第一个字在流里的字节偏移；末行不足 4 个字时只写读到的字。流长度按 8 字节取整，用户流最多 4096 字节，初始化流最多 256 字节。
- 某一页读不到时，这一段写 `pfdump #<n> <stream|init>: not mapped at +<off>` 并停止，`<off>` 是读不到的那一页在流里的起点。
- `target` 行：两段流里 `MOVE48` 的立即数（不小于 `0x1000`、去重、最多 32 个），各读 64 字节（8 个字）。`r<reg>` 是目的寄存器，`+<off>` 是这条 `MOVE48` 首次出现的字节偏移。立即数不按 8 字节对齐时，8 个字从向下取整到 8 字节的地址起。读不到时写 `: not mapped`。
- 内存读不了时（进程已销毁、根表未知、分配不到缓冲）首行之后只有一行 `pfdump #<n>: memory not read: <原因>`。
- `done` 的行数含首行与 `done` 行本身。
- 引擎停止、调度线程退出时，挂着的转储写一行 `pfdump #<n>: group … not dumped: the scheduler thread is stopping`，不读内存。
- 时效：内容是调度线程放锁之后读到的内存，晚于出错时刻（同一轮里杀组之后）。读之前清过一次 GPU 缓存；首行带 `caches not flushed` 时，GPU 缓存里没写回的数据不在转储里。

以下几行是对 PanVK 当前结构的取证读法（偏移与布局见 `driver/pfscene.h` 的注释，取自 mesa 树 `src/panfrost/vulkan/csf/panvk_cmd_buffer.h` 的 `struct panvk_cs_subqueue_context` 与 `struct panvk_cs_timestamp_query`）。PanVK 的结构变了，这几行的读法与驱动里的常量要同步改。

- 子队列上下文：初始化流里 `MOVE48 r90` 的目标读 128 字节，`target` 行后加 `, subqueue context`，第二行 `target <va> +40:` 是 `+0x40`～`+0x7f`。第二行的第 5、6 个字是 `ts_chain` 的 `head`、`tail`（`+0x60`、`+0x68`），第 7、8 个字是 `ts_done_chain` 的 `head`、`tail`（`+0x70`、`+0x78`）。
- `chain` 行：每条链一行，节点按顺链次序写 `<va>{<next> <reports> <avail>}`。`<结尾>` 是以下之一：
  - `end`：读到 `next = 0`；
  - `empty`：`head` 为 0，不顺读；
  - `<va>{not mapped}`：这个节点读不到（没有映射，或地址不按 8 字节对齐），停止这一链；
  - `loop back to <va>`：`next` 指向已读过的节点，停止（防环）；
  - `more from <va> (only 4 nodes are read)`：读满 4 个节点，`next` 仍不为 0。
- `user syncobjs` 行：子队列上下文的第 1 个字是用户态同步对象数组的地址，第 2 个字的低 32 位是 `iter_sb`。数组每项 16 字节（64 位序号、32 位状态），按顶点与分块、片元、计算三个子队列的次序各读一项，与 `pfscan` 的 `kernel syncobj` 对照可以看出哪个子队列的进度超前。数组归这个组共用：三个子队列的上下文里记的是同一个地址，所以读任何一个子队列的上下文都得到三个子队列的序号。序号在队列建好时由 CPU 写成 1，顶点与分块那一个此后每一遍 `flush_tiling` 加一，另外每个要别的子队列等它的屏障（`panvk_vX_cmd_buffer.c` 的 `emit_barrier`）也加一，所以它减 1 不等于分块的遍数；分块的遍数看下面 `+40` 一行的 `vt passes`。数组读不到时写 `pfdump #<n> user syncobjs <va>: not mapped`。
- `user syncobjs <va> +40:` 行：同步对象数组之后的一行（`<va> + 0x40` 起 64 字节，偏移与字段见 `driver/pfscene.h` 的 `RKG_PFS_SYNC_FRAG_DIAG` 与 `RkgPfsFragDiagDecode`），是 PanVK 片元一侧的诊断记录（mesa 树 `src/panfrost/vulkan/csf/panvk_frag_diag.h`）。`vt passes` 是顶点与分块流进入结束分块的遍数（`flush_tiling` 在发出结束分块与同步对象自增之前加一，所以本遍的信号一定晚于这次加一；自增本身还要等记分板），`fragment pass` 是片元流第几遍（`wait_finish_tiling` 每等完一遍加一，含只清屏、没有分块的渲染通道），括号里的 `<t> with tiling` 是其中有分块的遍数（与 `flush_tiling` 入口的判断相同，没有分块的渲染通道不发结束分块，也不加 `vt passes`），`wait point` 是片元流这一次等分块完成的门限（顶点与分块同步对象的序号要大于它，等待才通过），`vt seqno` 是等完之后读到的顶点与分块同步对象序号。五个值由 GPU 在 Vulkan 驱动的判别实验 `frag_sync_log` 打开时写入，关时都是 0（建队列时清零）；`wait point`、`vt seqno` 与两个片元遍数是同一次等待之后一起写的。这一行归队列共用：两条流写的是同一行，地址取自子队列上下文的第一个字，三条子队列的上下文里是同一个值，所以不论转储的是哪一条子队列都读到它，`with tiling` 与 `vt passes` 数的是同一类遍，可以直接相比。三个同步对象只占数组的前 48 字节，这一行在数组已有的 192 字节分配之内。上下文的第一个字不像地址或这一行读不到时写 `user syncobjs <va> +40: not mapped`。
- 上下文找不到时只有一行 `chain: no subqueue context (no MOVE48 r90 in the init stream)`；上下文读不到时只有一行 `chain: subqueue context <va> not mapped`。这两种情况没有 `line` 与 `pre` 行。
- `line` 行：两条链读到的每个节点，从"节点首字节所在 64 字节行的前一行"到"节点末字节所在行"，合并去重，按节点的先后（先 `ts` 后 `ts_done`）排列，每行 8 个字，最多 16 行；读不到写 `line <va>: not mapped`；超出 16 行的写一行 `line: <k> more line(s) not read (at most 16 per dump)`。例如节点 0x1e3fe0b78 得 0x1e3fe0b00、0x1e3fe0b40、0x1e3fe0b80 三行，`next` 是 0x1e3fe0b40 那一行的第 8 个字。
- `pre` 行：只在开关 `PfPreRead` 开、且有 `line` 行时写，见 §2.3。

平铺器上下文一段在 `pre` 行之后、`done` 之前，用来看出错的片元作业读的是哪一份平铺器上下文、它的 Polygon List 指向哪里（读法的出处与常量见 `driver/pfscene.h` 的"一遍渲染的平铺器上下文"）：

- 每行都是"对象 地址 (来处): 字段 值 …"。`cs<k>` 是子队列：`cs0` 顶点与分块，`cs1` 片元（PanVK 建组的次序）。计算子队列没有这一段。
- 先是报 `CS_FATAL` 的那一条（它本身是 `cs0` 或 `cs1` 时，从首行那段流里找），再是同组另外两条中的 `cs0`、`cs1`，每条一行 `peer cs<k>`：此刻的取出点、插入点、在飞作业数，覆盖取出点的作业的 fence、seqno 与流。流读至多 32768 字节，`<r> of <b> byte(s) read` 是读到的字节数；读不全时括号里写 `not mapped from there`（从读到处起没有映射）、`no memory for the stream buffer` 或 `the stream address is not 8-byte aligned`。没有作业覆盖取出点时这一行写 `peer cs<k>: group <g> extract <x> insert <y>, <j> job(s) in flight, no in-flight job covers extract`，不读流。
- `cs0`：流里目的寄存器是 r40（IDVS 的 `TILER_CTX`）的 `MOVE48`，立即数就是平铺器上下文，`(<来处>)` 写 `mov48 r40 at stream +<off>`。
- `cs1`：流里目的寄存器是 r40（FRAGMENT 的 `FBD_POINTER`）的 `MOVE48`，`<指针>` 是立即数原文，去掉低 6 位标志是帧缓冲描述符 `fbd <va>`；`tiler_ctx` 是描述符第一行的第 8 个 64 位字。随后的上下文行 `(<来处>)` 写 `fbd <va>`。两个描述符指向同一个上下文时上下文只写一次。
- `tiler ctx` 行：上下文第一行的 32 位字 0～13 按 `Tiler Context` 解码。`polygon_list` 是分块器本遍写下的值的原文（每遍开始时 PanVK 清零，分块器第一次分块时写入）。它的高 16 位不是地址：开发板上两次页错误现场的原文是 `00080000009f5480`、`00080000007e4680`，高 16 位都是 `0008`，低 48 位都落在本遍 `completed_top` 那一块里；括号里的 `va` 是低 48 位（GPU 虚拟地址 48 位），`high 16 bits` 是位 63:48，下面的 `polygon list` 行都按 `va` 读（此前按原文读，开发板上两行都是 `not mapped`）。高位的含义没有参考；`heap` 是堆描述符；`geom_buf` 与 `geom_buf_size` 是几何缓冲；`completed_top`、`completed_bottom` 是片元作业结束时退回堆的区间；`fb`、`layers` 存的是"值 − 1"，这里已加 1。`words 0-13` 是这 14 个字的原文（7 个 64 位字，字 5 是 PanVK 从模板拷来的不透明字）。
- `tiler ctx <va> +40` 行：上下文的第二行，32 位字 16～31 的原文（字 24～31 是 `Private state`）。PanVK 每遍开始时把字 16～31 清零，此后只有分块器写。
- `heap desc` 行：上下文字 6～7 指向的堆描述符（`Tiler Heap`，32 字节），`size` 是字 1，`base`、`bottom`、`top` 是字 2～7。PanVK 建队列时写 `base` = 首块、`bottom` = `base` + 64、`top` = `base` + `size`；出错时与这组初值不同，说明有别的写者改过它。
- `polygon list` 行：Polygon List 的 `va` 之下 2 行（`-80`、`-40`）与它起 2 行（`+0`、`+40`），每行 8 个字。之下两行的依据：30.0.1207.848 包两次现场的出错地址，都等于由 `+0`、`+40` 两行的步长往回推出的 `va` − 0x50 处那个字按掩码取的值（见本节末条"读法"）；这两行用来直接核对。`va` 小于行的偏移时写 `below address 0, not read`。
- `polygon list <va> scan` 行：从 `va`（向下取整到 8 字节）逐字读到 `<范围>` 的终点，按每个字分四类计数：`zero` 是 0；`in completed chunk(s)` 是低 48 位落在 `completed_top` 或 `completed_bottom` 解出的块里（块指针的编码同块头的 `next`）；`in the current chunk <块>` 是低 48 位落在堆描述符 `base` 所指的块（分块器此刻在分配的块，大小取堆描述符的 `size`）里、又不在前一类里，堆描述符读不到时写 `the current chunk (heap desc not read)`，`base` 为 0 或读不到时这一类计 0；`other` 是其余（别的块、用户内存、不是地址的数据）。冒号之后是前 4 个 `other` 的字节偏移（相对 `va`）与原文。`<范围>` 是 `to the end of the completed_top chunk <块>`（或 `completed_bottom`），即读到所在块的块尾；两块都不含 `va`、或块尾离 `va` 超过 256 KiB 时是 `the first 262144 byte(s), no completed chunk ends within them`。读到没有映射的页就停，`<r> of <b>` 写读到与要读的字节数，计数只算读到的部分。读的是物理内存，不清 GPU 缓存。
- `polygon list <va> source` 行：找出错地址在本遍的块里从哪里来。块的列表（方括号里）从 `completed_top` 起顺块头的 `next`（编码同上）走到 `completed_bottom`，块头读不到、`next` 为 0 或成环时停下并补上 `completed_bottom`，最后加堆描述符 `base` 所指的当前块（后缀 `(current)`），去重，至多 8 块。逐块逐字比：字的低 48 位与出错地址都去掉低 7 位（掩码 `0000ffffffffff80`）后相等算命中，冒号之后是前 4 处命中的地址、相对 `va` 的偏移与原文，`<h>` 是命中总数。没有命中时写低 48 位离出错地址最近的非零字（`nearest`）与距离，一个非零字也没读到时写 `no nonzero word read`。至多比 8 MiB；读不到的字跳过它所在的 64 字节行，照常往后读，`<r> of <b>` 是读到与比过的字节数。掩码的依据是开发板读数：两族出错地址都是 16 字节记录里带高位的字按这个掩码取出的值（见本节末条"读法"）。同一次页错误没有记下出错地址时写 `source (tiler ctx <va>): no page fault recorded for this vm, not searched`，分配不到缓冲时写 `fault va <va>; no memory for the search buffer`。
- 读不到时：
  - `fbd <va> (…): not mapped`：帧缓冲描述符读不到，不再往下读；
  - `tiler ctx <va> (…): not mapped`：上下文读不到；`tiler ctx 0 (fbd <va>): null, not read`：描述符里没有上下文（只清屏、没有分块的渲染通道）；
  - `polygon list <va> +<off> (…): not mapped`：这一行没有映射；`polygon list 0 (tiler ctx <va>): null, not read`：分块器本遍没有写过 Polygon List（`va` 为 0），这时没有 `scan` 与 `source` 行；
  - `tiler ctx <va> +40: not mapped`：上下文第二行读不到；`heap desc 0 (tiler ctx <va>): null, not read`、`heap desc <va> (…): not mapped`：上下文里没有堆描述符、堆描述符读不到；
  - `tiler ctx: none (no MOVE48 r40 in <n> stream word(s))`：流里没有这条 `MOVE48`（命令缓冲带 `SIMULTANEOUS_USE` 时上下文从描述符环装入，也是这样）；
  - `tiler ctx: <d> more MOVE48 r40 with other values not followed (at most 4 per stream)`：每条流只跟前 4 个不同的值。
- 读法：把 `polygon_list` 的 `va` 与同一次页错误的出错地址、`pfheap`（或 `pfscan`）的块行对照：它落在哪个块里（块地址到块地址加块大小）、是否等于某块的 `next`，`completed_top`、`completed_bottom` 是否落在本堆的块内。`scan` 行的 `other` 不为 0 时，看列出的原文是否指向本遍块之外的块、是否按 `source` 行的掩码与出错地址相等。开发板（30.0.1207.848 包）上两次现场的 `polygon list` 两行都是 16 字节一条、按固定步长排列的记录（第一个字每条加 `0x2_0000_0124`，第二个字的位 63:54 逐条加 1、满 4 条进到低 48 位），不是指向块的指针；两族出错地址都是这种记录的字段：`0x1ce98xxxxxx` 一族是第一个字的低 48 位去掉低 7 位，`0x1046xxxxxxx` 一族是第二个字的低 48 位。按步长往回推第 5 条（`va` − 0x50），两次现场的第一个字都正好得出错地址 [推断]。`-80`、`-40` 两行直接核对这一条，`source` 行给出本遍各块里还有哪些位置存着它。

片元作业开始时的快照环一段在平铺器上下文一段之后、`done` 之前（`submit.c` 的 `RkgPfdPlistSnapLog`，偏移与常量见 `driver/pfscene.h` 的"PanVK 片元作业开始时的快照环"）。只在 Vulkan 驱动的判别实验 `PAN_WDDM_COHERENCY_DIAG=frag_plist_snap` 打开时有内容（[kmod-win 设备内存 › design.md › 一致性诊断开关](../../../umd-common/kmod-win/device-memory/design.md#一致性诊断开关)）：片元流等完分块之后、发出片元作业之前，把这一遍的平铺器上下文（16 个字）与它的分块指针表开头（16 个字）抄进同步对象数组之后的 8 个槽之一，按写入次序轮换。

- `plist snap <va>: count <c> next <n>, 8 slot(s) of 0x140 byte(s) from <slot0>`：头（同步对象数组地址加 `0x80`），`count` 是片元流做过的快照次数，`next` 是下一次写的槽号。
- `plist snap <va>: off (magic <m> slots <s> slot_bytes 0x<b>)`：头的 magic、槽数或槽大小对不上，标志没开（只有这一行）；`plist snap <va>: not mapped`：头读不到。上下文的第一个字不像地址时这一段不写。
- `plist snap slot <k>: seq <q> state <st> tiler ctx <va> polygon_list <pl> completed_top <t> completed_bottom <b> private <p>; now: ctx <ctx>, table <tab>`：每个写过的槽一行（没写过的不写），字段取自快照里的平铺器上下文（`private` 是 64 位字 12，即 `Private state` 的字 24～25）。`state`：`read` 读了表，`no list` 是 Polygon List 低 32 位为 0，`skipped` 是高 32 位不是 `0x00080000`（命令流没有与运算，读不了带标志的地址，不读表），`writing` 是片元流停在这一槽的快照中途（序号已记，内容不全）。`now:` 之后是与此刻内存逐字比的结果：`<n> word(s) differ (mask <m>)`，`mask` 的位 i 是第 i 个 64 位字不同；读不到写 `not mapped`，没有读表写 `table not read`。
- `plist snap for tiler ctx <va>: slot <k> seq <q> state <st> (<m> slot(s) match, newest taken)`：对平铺器上下文一段里每个片元流（`cs1`）的上下文，取 `tiler ctx` 相同、序号最大的槽，随后写快照原文：`plist snap slot <k> ctx <va> +0 at fragment start:`、`+40 at fragment start:` 两行，`state` 为 `read` 时再写 `plist snap slot <k> table <va> +0 at fragment start:`、`+40 at fragment start:` 两行；与此刻不同的一段另写 `… +0 now:`、`… +40 now:` 两行。找不到时写 `plist snap for tiler ctx <va>: no slot (<w> of 8 written)`。
- 读法：对照的是同一遍在片元作业开始时与出错时的内存。`table` 两行与同一组 `polygon list <va> +0`、`+40` 两行（出错时）相同而内容是别的遍的记录：片元作业开始时表就已如此；快照是记录、出错时是指向本遍块的指针：分块器在片元作业开始之后才写到；快照是指向本遍块的指针（或 0）、出错时是记录：开始之后被改写。`ctx` 的 `completed_top`、`completed_bottom`、`private` 在快照与此刻之间变了，说明这份上下文此后又被用过（换了一遍，或分块器还在写）。


### 2.3 提交前快照

- 开关：`HKLM\SYSTEM\CurrentControlSet\Services\<驱动服务名>\Parameters` 下 `PfPreRead`（`REG_DWORD`），非 0 = 开，下一次设备启动生效。测完删除该值。不要在性能测量时打开：开关开时每次提交多读约 4～8 KiB 物理内存，并改变提交的时序。
- 快照取的是每次普通提交在入队、写门铃寄存器之前，用户流里每个 `MOVE48` 目标所在的 64 字节行与后一行的物理内存内容（不清 GPU 缓存）。引擎里保留最近 8 个队列各自的最近一次提交。
- 转储里的对照行写在 `line` 行之后，与 `line` 行一一对应：
  - `pre <va>: <w0> … <w7>`：快照的 fence 与出错作业相同，这一行在写门铃寄存器之前的内容；
  - `pre <va>: not in the snapshot`：快照里没有这一行（快照按目标取所在行与后一行，节点所在行的前一行通常不在里面）；
  - `pre <va>: not mapped`：提交前读这一行时没有映射；
  - `pre: snapshot is for fence <f>, not <g>`：这个队列在出错的提交之后又提交过（或出错作业找不到），快照不是出错那一次的，不写逐行对照；
  - `pre: no snapshot of group <g> queue <q> (the table keeps the latest 8 queues)`：表里没有这个队列，例如被别的队列挤出，或这是硬件队列的提交（硬件队列的提交入口在 DISPATCH，不做快照）。
- 判读（以时间戳节点 0x1e3fe0b78 为例，它的 `next` 是 0x1e3fe0b40 那一行的第 8 个字）。出错时这个字已被命令流在遍历中写成 0，不能单看 `line` 行的值，要看 `pre` 行：
  - 0x1e3fe0b40 的 `pre` 行第 8 个字不是 0：用户态驱动写的 `next = 0` 在提交时尚未到达内存；
  - `pre` 行第 8 个字是 0，且同一地址的 `line` 行第 1～7 个字（同一行里另外两个子队列的延后节点）与 `pre` 行不同：提交之后这一行被别的内容整行写盖；
  - `pre` 行第 8 个字是 0，第 1～7 个字两行相同：两种都不是，把两行原文交修复单。
- 两种模式（开关开与关）的复现率分别记录：开关会改变提交的时序。

### 2.4 来源解码与现场扫描（`pfscan`）

来源解码不受开关控制，`E mmu` 与 `E vm` 两行都带。字段取自 `AS_FAULTSTATUS`：

| 字段 | 位 | 取值 |
|---|---|---|
| `exception` | 位 7～0 | `0xC0`～`0xC4` 是转换错误，低 3 位是页表级别 |
| `access` | 位 9～8 | 0 `ATOMIC`、1 `EXECUTE`、2 `READ`、3 `WRITE` |
| `core` | 来源编号的位 15～9 | 核编号。0～31 是着色器核（`shader`），51 是分块器（`tiler`），其余见 `driver/pfscene.h` 的表 |
| `utlb` | 来源编号的位 8 | 1 时访问来自该核的第二个微 TLB：着色器核是 `load-store-cache`，分块器是 `polygon-list-writer` |
| `requester` | 来源编号的位 7～4 | 核内部的请求者编号。名字按核的种类与读写方向查表，例如着色器核读方向的 6 是 `plr`；表里没有的写 `-` |

- 表取自厂商内核驱动（架构主版本 10 的三张表）[参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_faults_decoder.c、mali_kbase_mmu_faults_decoder_luts.c]。名字是厂商的缩写原文，本机参考里没有全称。

开关 `PfScan` 开时，每次页错误多写一组 `pfscan` 行（每次设备启动只对前 4 次页错误做，`PfFirst` 可调）：

```
pfscan #<n> cs<k>: vm <v> AS<a> fault va <va> group <g> CSG <s>: extract <x> insert <y> cmd_ptr <p> req_resource <掩码> (<端点名…>) blocked_reason <r> status_wait <w> wait_sync_ptr <va> wait_sync_value <值> scoreboards <sb>; <m> job(s) in flight, last seqno <q>; job at extract: seqno <q> fence <f> ring [<起>, <止>) stream <va>+<size>
pfscan #<n> cs<k> state: vm <v> fault va <va> group <g>: req <请求字> ack <应答字> (pending <事件…>), tiler oom noted by the scheduler <0|1>; heap out (values of the last TILER_OOM event of this queue, not the tiler cursor now) address <va> vt_start <a> vt_end <b> frag_end <c>, heap in (the last reply) start <va> end <va>; kernel syncobj seqno <q> status <s>
pfscan #<n>: vm <v> AS<a> fault va <va> status <状态字>: core <c> (<种类>) utlb <u> requester <r> (<名字>) access <访问> exception 0x<e> level <l>[; the fault va is a … sentinel …]
pfscan #<n> hit <i>: va <va> = <字> (vm <v> fault va <va>, fault va - low 48 bits = <差>) in <归属>
pfscan #<n> hit <i> line <va>: <w0> … <w7>
pfscan #<n> hits <总数> (vm <v> fault va <va>: words whose low 48 bits are within 0x80 of it, <k> shown, <页数> page(s) scanned in <t> ms[, stopped at the page limit])
pfscan #<n> heap <h> ctx <va> (…): <w0> … <w7>
pfscan #<n> heap <h> chunk <i> seq <s> at <va> (vm <v>): next <va> size <k> KiB; hdr <w0> … <w7>
pfscan #<n> done (vm <v> fault va <va>)
```

- 每一行都带 `#<n>`、VM 号与出错地址，单独摘出一行也能对上是哪一次。
- `cs<k>` 行：该 VM 在槽上的每个组、每个子队列一行，在停用地址空间之前读。`req_resource` 之后的括号列出这个子队列此刻持有的端点（`compute`、`fragment`、`tiler`、`idvs`），都没有时写 `none`。`job at extract` 是环里覆盖取出点的作业；没有时写 `no in-flight job covers extract`。字段的时效与 `sched: CS_FATAL` 行相同（§2 的表）。没有组在槽上时只有一行 `pfscan #<n> cs: … no group of this vm is on a CSG slot …`。
- `cs<k> state` 行：紧跟同一子队列的 `cs<k>` 行，同一时刻读。`req`、`ack` 是该子队列的请求字与应答字，括号里列出两者不相等的事件位（`tiler_oom`、`fatal`、`fault`，都相等时写 `none`）：有 `tiler_oom` 说明出错时固件正等内核回复堆块。`tiler oom noted by the scheduler` 是调度线程的待处理标记（1 是事件已记下、处理未结束）。`heap out` 是固件随 `TILER_OOM` 上报的堆上下文地址与三个通道计数，`heap in` 是内核上一次回复的块区间；这四项只在一次 `TILER_OOM` 时更新。括号里没有 `tiler_oom` 时，它们是这条队列上一次 `TILER_OOM` 事件时的值，不是出错那一刻分块器的位置，不能用来判断出错时堆写到了哪里；这条队列没有发过 `TILER_OOM` 时是 0。`kernel syncobj` 是内核给这个队列的同步对象此刻的序号与状态。
- `hit` 行：在该进程全部 GPU 映射的物理内存里，逐个 64 位字找低 48 位落在"出错地址 ± 0x80"里的字（低 48 位小于 `0x1000` 的不算）。只比低 48 位：开发板上出错地址在内存里出现时高 16 位带着别的位（例如 `e40001ce980416d2`、`3c00010463000000`，§2.2 末条），按整个 64 位比对不上，此前的 `hits 0` 就是这样来的。`<归属>` 是三种之一：
  - `user alloc #<序号> [<起>, <止>) +<偏移>`：用户分配，序号与归属行相同（§2.1）；
  - `kbo heap <h> chunk seq <s> at <va> +<偏移>`：分块堆的一个块；
  - `kbo [<起>, <止>) +<偏移> (kernel buffer, not a tiler heap chunk)`：别的内核缓冲。
  - 查不到时写 `kernel object reservation [<起>, <止>), no kernel buffer covers it`（地址在内核对象预留区里）或 `user mapping (not in the last 256 mapping changes)`（映射变更表里没有覆盖它的映射记录）。
- 每次扫描最多写 16 处命中；每处命中之后是它所在的 64 字节行与前后各一行（`line`，读不到写 `not mapped`）。`hits` 行的总数含没有写出的命中。`hits 0` 说明这个值不在任何映射的内存里。
- 扫描做不成时写一行 `pfscan #<n> hits: not scanned (…): <原因>`（进程已销毁、根表未知、分配不到缓冲），不写 `hits <数>`。
- `heap` 行：该 VM 每个分块堆的上下文前 64 字节，以及每个块头的前 64 字节（每个堆最多 16 块，多出的写一行 `… more chunk(s) not shown`）。块按块表的次序写，`chunk <i>` 的 0 是最早分出的块；`next` 与 `size` 是块头第一个字的解码（下一块的地址 | 块大小 >> 12），`next 0 size 0 KiB` 是没有链到下一块。
- 开关 `PfScan` 关时（缺省），每次设备启动的前 4 次页错误（`PfFirst` 可调）照样写这两种 `heap` 行，行首是 `pfheap #<n>`，以 `pfheap #<n> done (vm <v> fault va <va>)` 结束。`<n>` 是开关关时页错误的计数，与 `pfdump #<n>`（`CS_FATAL` 的计数）各自计数，按行里的 vm 与出错地址对上。只读堆上下文与块头，不扫内存。
- 出错地址本身是哨兵值时（`KboInit = 2` 的堆块哨兵，或 PanVK 的池哨兵），第二行末尾写出解码结果：堆块的块序号与块内偏移，或池号与块内偏移。
- 时效：`cs<k>` 行在停用地址空间之前读；其余各行在停用地址空间、放开锁之后读，早于杀组。停用时已清过 GPU 缓存。

### 2.5 诊断开关

都在 `HKLM\SYSTEM\CurrentControlSet\Services\<驱动服务名>\Parameters` 下，`REG_DWORD`，设备启动时读一次；改动之后重启 GPU 设备才生效。以下都是保留在代码里的诊断开关，缺省关（0），只供上板取证，测完删除。

| 值 | 缺省 | 含义 |
|---|---|---|
| `PfScan` | 0 | 非 0 按 1。诊断用，只供上板取证。非 0 时每次设备启动的前 4 次页错误（`PfFirst` 可调）各写一组 `pfscan` 行（§2.4）并做内存扫描；关时不扫描，只在每次设备启动的前 4 次页错误写 `pfheap` 堆行（§2.4） |
| `PfFirst` | 0 | 0 时用内建的上限：归属行前 16 次，命令流转储、`pfscan` 与 `pfheap` 各前 4 次。非 0 时四项都取这个值，最大 1024。只供诊断调整次数上限 |
| `PfHeapAll` | 0 | 非 0 按 1。诊断用，只供上板取证。打开后页错误的堆行每个堆写到 64 块（关时 16 块；各行格式不变，超出时提示行里的 at most 上限随开关变）；命令流转储（`pfdump`）对每个解出的 Polygon List 另写其所在块头尾各 256 字节；带硬件队列且队列数不少于 6 的组（D3D12 与硬件调度下的 Vulkan）按 CS 3 顶点与分块、CS 4 片元认角色（关时仍 CS 0/1，不读 CS 4）；其余路径不变。行格式见 [页错误的验证 › 2.5 增量渲染页错误的探针开关](testing.md#2.5%20增量渲染页错误的探针开关) |
| `PushTrace` | 0 | 非 0 按 1。诊断用，只供上板取证。打开后每个写进环的作业记一条推入记录（环满覆盖最旧），页错误时写出推入记录，`vm: unhandled page fault` 行尾加 GPU 时间戳（与 `tiler_oom_diag` 是同一个计数器）；缺省关时不记不写，只多一次调用。行格式见 [页错误的验证 › 2.5 增量渲染页错误的探针开关](testing.md#2.5%20增量渲染页错误的探针开关) |
| `PfPreRead` | 0 | 提交前快照，见 §2.3 |
| `PfSceneSeq` | 0 | 非 0 时，每个组的片元子队列（子队列 1，按 PanVK 的次序）第 `PfSceneSeq` 个作业写环之前，对该组的每条队列写一行 `pfscene ctl #<n> cs<k> state: before cs1 seqno <q> is written to the ring (no fault; extract <x> insert <y>) group <g>: …`，冒号之后的字段与 `pfscan #<n> cs<k> state` 行相同。用作没有页错误时的对照。每次设备启动至多写 4 个组（`PfFirst` 非 0 时取它的值）。写环之前不等于执行之前：环里排在前面的作业可能还没有执行完，按行里的取出点与插入点判断。Gallium 的 panfrost 驱动每个组只有队列 0，对它不写对照行 |

## 3. 计数器

- `sched counts (…)` 里的 `pagefault` 是尝试上报页错误通知的次数；计数在调通知例程之前加，通知失败也算。
- 计数只进日志，不在 Escape 的应答里。

## 4. 组与 VM 的状态

- 被杀组在 `GROUP_GET_STATE` 里回 `FATAL_FAULT`（`0x2`），`fatal_queues` 是该组全部队列的掩码。
- 页错误不改 VM 状态，`VM_GET_STATE` 仍回 `USABLE`（`RkgVmEscGetState`）。见[进程地址空间 › VM_GET_STATE](../../memory/process-vm/reference.md#Escape%200xC04：VM_GET_STATE)。
