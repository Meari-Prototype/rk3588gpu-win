# 故障检测的设计

本文写引擎运行时驱动检查什么、判死的条件、判死之后各执行体怎样让位，以及锁与 IRQL 的规则。

## 1. 检测点

| 检测对象 | 触发条件 | 阈值 | 处理 | 代码 |
|---|---|---|---|---|
| 固件全局接口 | 翻 `GLB_PING` 后 ack 位没翻回 | 100 ms | 原因 1，判死引擎 | `GpuIfacePing`（`driver/iface.c`） |
| CSG 状态、端点配置、状态刷新 | 请求位与 ack 位不一致 | 100 ms | 原因 2，判死引擎；调用点还回 `STATUS_DEVICE_HARDWARE_ERROR` | `RkgCsgWaitAcks`、`RkgCsgStartLocked`（`driver/group.c`） |
| CSG 的 ack 状态值 | ack 的状态域是 0、1、2、3 之外的值 | 立即 | 原因 2，判死引擎 | `RkgCsgSyncStateLocked`（`driver/group.c`） |
| 清缓存 | `CLEAN_CACHES_COMPLETED` 中断没到 | 100 ms | 原因 3，判死引擎 | `RkgFlushCaches`（`driver/vm.c`） |
| AS 命令 | `AS_STATUS.AS_ACTIVE` 没清零 | 100 ms | 原因 4，判死引擎 | `RkgAsWaitReady`（`driver/vm.c`） |
| 命令流致命异常 | `CS_FATAL` 的事件类型是 `0x41` | 立即 | 原因 5，判死引擎 | `RkgCsProcessIrqLocked` 的事件分支（`driver/group.c`） |
| MCU 的地址空间 | AS0 出页错误 | 立即 | 原因 6，判死引擎 | `RkgVmFaultsTake`（`driver/vm.c`，`driver/group.c` 的 `RkgSchedHandleMmuFaults` 调） |
| 固件进展计时器 | CSG 收到 `PROGRESS_TIMER_EVENT` | 固件侧计时 | 组标 `Timedout`，同一轮杀组，上报同作业超时（见[驱动杀组之后的上报](#3.4%20驱动杀组之后的上报)） | `RkgSchedProcessEventsLocked`（`driver/group.c`） |
| 队列进展 | 未完成队列的 `extract` 与完成 seqno 都不前进 | `JobTimeoutMs`，缺省 5000 ms | 先查完成、再读 CS 阻塞原因；仍不前进就杀组（硬件调度下先按组判：同组还有能运行的队列、或到期的队列在等另一个在槽组占着的端点时续期，组里有 CS 在执行时先发抢占探测，见[硬件调度下作业超时到期的改判](#3.7%20硬件调度下作业超时到期的改判)）；杀组之后硬件调度下报引擎超时、软件调度下报 `DMA_PAGE_FAULTED`（见[驱动杀组之后的上报](#3.4%20驱动杀组之后的上报)） | `RkgSchedCheckTimeoutsLocked`（`driver/submit.c`） |
| 引擎响应 | 最老的未完成队列停滞超过 `JobTimeoutMs` | 5000 ms | `QueryEngineStatus` 回无响应 | `RkgSchedEngineResponsive`（`driver/submit.c`） |

- 看门狗、CSG ack、清缓存、AS 命令和 AS0 页错误都在检测到失败的当场调 `RkgResetRequest`。
- `CS_FAULT` 只把当前未完成作业标错，不判死引擎（`RkgCsProcessIrqLocked`、`RkgQueueFaultLocked`）。
- 命令流致命异常里只有 `0x41`（不可恢复）判死；其它类型只把组标成 fatal（`RkgCsProcessIrqLocked`），同一轮事件轮杀组，上报见第 3.4 节。
- 阈值都是编译期常量，只有作业超时与停滞门铃有注册表开关。见 [reference.md](reference.md#1.%20注册表开关)。

## 2. 看门狗

- `Eng->Watchdog` 是一次性定时器，到期由 `RkgWatchdogDpc` 调 `RkgEngineWake(RKG_WAKE_WATCHDOG)`。DPC 不访问硬件，也不访问调度数据结构。
- 定时器在引擎 START、每次 ping 成功、复位 ⑧ 之后重新布置（`RkgWatchdogStart`）。
- 调度线程收到 `RKG_WAKE_WATCHDOG` 后调 `RkgWatchdogRun`。它先看引擎状态，只对 READY、没有待处理复位、没有判死的引擎发 ping。
- ping 在 `HwGate` 共享下进行，与复位和引擎停止互斥。
- 硬件不在 `FW_RUNNING` 时不 ping，也不重新布置定时器。
- ping 失败时记 `E watchdog: FW ping timeout` 并调 `RkgResetRequest`，原因 1；不再重新布置。
- `GpuIfacePing` 翻 `GLB_PING`、写全局门铃寄存器（doorbell 0）、等 ack。失败时调 `GpuDumpState` 导出寄存器与固件接口现场。
- 取消定时器后已排队的 DPC 仍可能运行一次。它只置唤醒位，`RkgWatchdogRun` 按状态决定做不做。

## 3. 队列与作业超时

- 每个队列记 `LastProgress` 与 `Deadline`。`extract` 前进或完成 seqno 前进都更新两者并重置超时时钟：清零离槽簿记（`SuspSlept`、`SuspCount`）；若此刻队列正离槽（`SuspSince != 0`），记账起点移到进展时刻、`SuspRemain` 刷新为整份超时。
- 组离槽（调度换出、系统挂起，`RkgCsSlotResetLocked`）时，有未完成作业的队列把剩余超时存进 `SuspRemain`、记下离槽起点 `SuspSince`，`Deadline` 清零；回槽（`RkgCsSlotProgLocked`）时按 `RkgJobTimeoutResumeDeadline` 从剩余时间接着算，离槽的时长不计入作业超时（对照 panthor 的 `queue_suspend_timeout_locked` / `queue_resume_timeout` [参考: linux/panthor/panthor_sched.c:1108-1150]）。例外：这个队列阻塞（`SYNC_WAIT` 且 scoreboard 为 0）、整组都空闲或阻塞、组还能运行时计时不停，`Deadline` 保持，离槽组同样到期（`RkgJobTimeoutKeepsRunning`）——能解开等待的只有外部信号，要给它限时。离槽的时长累计在 `SuspSlept`、次数累计在 `SuspCount`，只用于杀组原因行。
- 离槽中的进展也可达：离槽组到期时先只读内存查一次完成（`RkgQueueCheckCompletionLocked`，见下一条），收到的完成同样计入进展。它把离槽记账的起点移到进展时刻、`SuspRemain` 刷新为整份超时，因此回槽的截止时间 = 回槽时刻 + 整份超时，而不是离槽时保存的剩余接着走。于是每段离槽区间都整体落在 `LastProgress` 之后：`SuspSlept` 不会超过进展以来的时长，杀组原因行的 `waited`（期间减 `SuspSlept`）只含在槽时间、相减不会下溢。
- 到期后先只读内存查一次完成（`RkgQueueCheckCompletionLocked`）。有完成就续期；仍无进展就判超时。检查不向固件发请求、不等待，也不因为 `SYNC_WAIT` 续期（panthor 的 `queue_timeout_work` / `queue_timedout_job` [参考: linux/panthor/panthor_sched.c:3413-3494]）。硬件调度下判超时之前另按第 3.7 节改判：同组有能运行的队列时续期，组里有 CS 在执行时先发抢占探测。
- 阻塞与空闲位（`RKG_GROUP.IdleQueues`、`BlockedQueues`）由固件确认挂起或 `CSG_STATUS_UPDATE` 时同步（`RkgCsgSyncQueuesStateLocked`）：`UNBLOCKED` 且环已取空、scoreboard 为 0 是空闲；`SYNC_WAIT` 且 scoreboard 为 0 是阻塞。`CSG_STATUS_UPDATE` 由超时检查对"过了半个超时还没有进展"的在槽组异步发出（`RkgCsgStatusUpdateAsyncLocked`），之后的检查看确认；槽上有挂起在等确认时不发。超过 100 ms 未确认就判引擎无响应（原因 2），同一次检查里不再向其余槽发请求。
- 离槽组（`SUSPENDED`）里计时没有停的队列在同一个检查里判到期（`RkgJobTimeoutOffSlotDue`），到期且仍没有完成就杀组；离槽的组不发固件请求，作业带错完成。
- 判超时时把组标 `Timedout` 并调 `RkgGroupKillLocked`，先写一行 `W sched: job timeout: group … CSG … queue … blocked reason … idle … blocked …, waited … ms, suspends …, deadline …`（组号、槽号（`CSG <n>`；组已离槽时写 `off slot`）、队列、固件最后一次刷新时的阻塞原因与组的空闲、阻塞位、在槽上累计等待、自最近一次进展以来离槽的次数、截止时间；同一个组只写一次）。`waited` 不含停表的离槽时长（期间减去 `SuspSlept`；离槽中的进展把记账起点移到进展时刻，每段离槽区间都整体落在 `LastProgress` 之后，相减不会下溢）：离槽次数多说明是"被频繁换出"，离槽次数为 0 而 waited 超限说明是"确实挂死"。未完成作业以 `STATUS_IO_TIMEOUT` 带错完成，待发作业以 `STATUS_CANCELLED` 完成，fence 仍然按序退役；GPU 端 syncobj 写成最后的 seqno、status = `~0`，因此 `DestroyContext` 不再等这个组的完成事件。
- 这条路径在日志里连写三行，核对一次杀组要把三行看全：`W sched: job timeout: group … waited … ms, suspends …, deadline …`（原因行）、`W retire: fence <n> finished with error 0xc00000b5`（每次退役里第一个带错的 fence 一行，0xC00000B5 是 `STATUS_IO_TIMEOUT`）、`I sched: group <n> killed (… timedout 1 …) cause job timeout, report <上报>`（`RkgGroupKillLocked` 收掉组）。`killed` 行的 `cause` 是杀组原因，`report` 是杀组之后怎样让系统知道（第 3.4 节）。软件调度下另有一行 `W killed: DMA_PAGE_FAULTED fence <n>: …`：带杀组故障的那一项按页错误报，不计入 `finished with error` 一行。
- 这条路径只杀组，不判死引擎，因此 VidSch 看到的 fence 仍在前进；组不在槽后不会再产生新的超时。
- 杀组时 `TERMINATE` 的 ack 超时，会再调 `RkgResetRequest`（原因 2），这时才升级成判死。
- 固件自己的进展计时器到期时只置 `G->Timedout`。同一轮 `RkgSchedProcessEventsLocked` 发现组不能再运行，按上面的路径杀掉，原因记 `firmware progress timer`：事件轮里置 `Timedout` 的只有它，组带 `Destroyed` 时记 `context destroyed`，其余（`Fatal` 或 `FatalQueues`）记 `CS fatal error`（`RkgKillCauseOfFlags`）。上报与作业超时相同（第 3.4 节）。

### 3.1 停滞门铃

- 固件不会因为 CPU 改了同步对象就重查挂起的 `SYNC_WAIT`。
- 在槽 ACTIVE 队列有未完成作业且 `StallKickMs` 没有进展时，驱动写一次全局门铃寄存器（doorbell 0），让固件重查全部挂起的同步等待。
- `StallKickMs = 0` 关闭此行为。每轮只写一次，且只针对第一个阻塞的队列。
- 日志从第 1 次之后每 64 次记一行。

### 3.2 作业超时的诊断行

杀组行只有超时队列自己的阻塞原因。阻塞原因是 5（`RESOURCE`，命令流在等端点）时，判断它为什么等不到还需要三类事实。`RkgSchedTimeoutDiagLocked`（`driver/submit.c`）在杀组行之前把它们写出，行的格式见[接口与开关](reference.md)，判读见[排障](troubleshooting.md)。

- 每次开机只对前 8 次作业超时写（`RKG_JT_DIAG_MAX`），之后不写。
- 端点行：每个在槽 CSG 一行，写驱动申请的端点（`CSG_EP_REQ`）、固件当前分给它的端点（`CSG_STATUS_EP_CURRENT`）、固件记的申请（`CSG_STATUS_EP_REQ`）、`CSG_RESOURCE_DEP` 与 `CSG_STATUS_STATE`。三个端点字段的位域相同：位 7～0 计算端点数，位 15～8 片元端点数，位 19～16 分块端点数 `[参考: linux/panthor/panthor_fw.h:165-167]`；`CSG_STATUS_EP_CURRENT` 与 `CSG_STATUS_EP_REQ` 采用同一位域是推断 `[推断]`。
- 命令流行：每个在槽组里有未完成作业的 CS 一行，写这条命令流申请的资源（`CS_STATUS_REQ_RESOURCE`：位 0 计算、位 1 片元、位 2 分块、位 3 IDVS）、阻塞原因、scoreboard、`CS_STATUS_WAIT` 与指令地址（`CS_STATUS_CMD_PTR`）。
- 诊断只读接口内存里已有的取值，不向固件发请求、不等待：取值是固件上一次刷新时的（它确认 SUSPEND 或 `CSG_STATUS_UPDATE` 的时刻）；超时组所在的槽在过半个超时时由检查异步请求过一次刷新，确认过时行里记 `refreshed 1`，其余记 `refreshed 0`。
- 构成行：超时队列一行，把自最近一次进展以来的在槽时间分成两段。
  - `runnable`：组能运行的时间。
  - `suspend request in flight`：CSG SUSPEND 已发出、固件还没有确认的时间（`RKG_QUEUE.SuspAckWait`，离槽时按槽上挂起请求记录的发出时刻 `RKG_CSG_SLOT.Susp.SentAt` 计算）。这段时间里固件正在停这个组，组仍在槽上，因此计入杀组行的 `waited`。括号里的 `not counted against the timeout` 是其中已经加回剩余超时的部分（`RKG_QUEUE.SuspCredited`），规则见[挂起请求在途的时长不计入作业超时](#3.3%20挂起请求在途的时长不计入作业超时)。
  - `moved` 与 `unchanged`：相邻两次离槽之间 `CS_STATUS_CMD_PTR` 变了与没变的次数。固件在确认 SUSPEND 时刷新各 CS 的状态字段 `[参考: linux/panthor/panthor_sched.c:1271]`，驱动在离槽时读。`extract` 只在环里的一个作业执行完才前进；作业用 `CALL` 进入的命令流内部的进展只能从这个地址看出。
- 开发板实测（四个进程并行运行 Vulkan 一致性测试的同步用例，10 次作业超时）：被杀的 10 个组各被挂起 66～148 次，挂起确认平均 28～53 ms；同一遍里另一个组被挂起 110 次，确认平均 0.3 ms，没有超时。组 5838 被杀之前的 7 个周期里，回槽到下一个 SUSPEND 发出只有 0.1～0.5 ms，SUSPEND 到确认 60～62 ms。这些抢占都是别的进程的分页包引起的，同一份清单单进程运行时整遍只有 2 次抢占。这组数据是在"每个抢占请求都挂起全部正在执行的组、挂起请求在途的时间计入作业超时"的规则下取得的，是现行两条规则的依据：抢占只挂起仍在执行被切下包的组（[抢占的设计](../../scheduling/preemption/design.md)第 2.3 节），以及下一节。

### 3.3 挂起请求在途的时长不计入作业超时

- 作业超时只计组能运行的在槽时间。CSG SUSPEND 发出之后、固件确认之前，组仍在槽上，但固件正在停它，命令流不前进；这段时长在离槽时加回剩余超时（`RkgCsSlotResetLocked`，判定在 `driver/jobtimeout.h` 的 `RkgJobTimeoutAckCredit` 与 `RkgJobTimeoutCreditAckWait`）。
- 与 panthor 的差别：panthor 的计时到 CS 槽复位才停，挂起请求在途的时间计入 `[参考: linux/panthor/panthor_sched.c:1237]`。panthor 只在时间片轮转时挂起组；本驱动另有抢占、系统挂起与槽位换出三个来源，挂起频繁得多。开发板实测一个组回槽后 0.5 ms 就收到下一次 SUSPEND、固件 62 ms 后才确认，按 panthor 的口径它的 5 s 超时几乎全部耗在这段时间上。
- 这条差别在本驱动仍有触发场景：槽位换出、时间片轮转与抢占都会在组回槽后很快再挂起它，挂起确认实测 40～255 ms，所以加回保留。
- 加回量有三条限制：
  1. 只加回截止时间到期之前的那一部分。到期之后的时间本来就没有从剩余超时里扣；整个挂起都发生在到期之后时加回 0，回槽后的第一轮检查立即到期。
  2. 加回后的剩余不超过整份超时。
  3. 自最近一次进展以来累计加回量不超过一份超时（`RKG_QUEUE.SuspCredited`，进展时清零）。
- 第 3 条保证没有进展的队列在有限时间内被处理：它在槽上的时间（能运行的时间加挂起请求在途的时间）最多两份 `JobTimeoutMs` 就到期，接连的挂起不能把判定无限推后。按开发板实测的周期（能运行 487 µs、挂起在途 62296 µs）一直重复，队列在第 160 个周期、在槽约 10 s 时到期。
- 没有挂起活动的队列不受影响：在槽 `JobTimeoutMs` 没有进展即到期。

### 3.4 驱动杀组之后的上报

驱动自己杀组（不判死引擎）时，组的作业带错完成、fence 照常按序退役。系统看到的是一批完成的提交，不知道这批工作已被丢弃；驱动不另报，应用拿到的设备移除原因就是 `S_OK`。所以每次杀组都要判定怎样让系统知道。

- 所有杀组点都经 `RkgGroupKillLocked(G, Cause)`（`driver/group.c`）并给出原因（`RKG_KILL_CAUSE`，`driver/killplan.h`）。杀组函数在终止之前调 `RkgSchedKillReportLocked`（`driver/submit.c`），按纯函数 `RkgKillReportPlan`（`driver/hwq_calc.c`）的结果做上报准备；杀组点自己不置标记、不上报。
- `RkgKillReportPlan` 与 `RkgKillCauseName` 的 `switch` 不带 `default`：新增原因而没写规则时 MSVC 报 C4062，内核与主机单测都按 `/W4 /WX` 编译，漏写即编译失败。主机单测逐个原因核对两种调度方式下的结果，规则表的长度与枚举项数不等时编译失败。
- 杀组行写出原因与判定：`I sched: group <g> killed (destroyed <d> timedout <t> fatal_queues <m>) cause <原因>, report <判定>`。判定是 `none`、`none (no hw context)`、`GPU_ENGINE_TIMEOUT` 或 `DMA_PAGE_FAULTED`。

| 原因 | 杀组点 | 日志里的原因 | 硬件调度 | 软件调度 |
|---|---|---|---|---|
| `RKG_KILL_JOB_TIMEOUT` | 作业超时（`RkgSchedCheckTimeoutsLocked`） | `job timeout` | 报 `GPU_ENGINE_TIMEOUT`，`ResetHwEngine` 作废硬件上下文 | 报 `DMA_PAGE_FAULTED` |
| `RKG_KILL_SUSPEND_TIMEOUT` | CSG 挂起不确认、升级为终止（`RkgCsgSuspendStepLocked`） | `suspend timeout` | 同上 | 同上；节点上报已扣住等 TDR 时不另报（第 3.5 节） |
| `RKG_KILL_PROGRESS_TIMER` | 固件进展计时器（事件轮，组上只有 `Timedout`） | `firmware progress timer` | 同上 | 同上 |
| `RKG_KILL_CS_FATAL` | `CS_FATAL`（事件轮，组上有 `Fatal` 或 `FatalQueues`） | `CS fatal error` | 同上；类型 `0x41` 已判死引擎，交 TDR，不另报 | 同上；`0x41` 同左 |
| `RKG_KILL_SUSPEND_FAULT` | 挂起时带着未处理的 CS 致命错误（`RkgCsgSuspendStepLocked`） | `suspended with a pending CS fault` | 同上 | 同上 |
| `RKG_KILL_HEAP_GROW` | 分块堆扩展失败，内存不足以外的错误（`RkgGroupProcessTilerOom`） | `tiler heap growth failed` | 同上 | 同上 |
| `RKG_KILL_QUEUE_STOP` | 拆硬件队列时 CS 停不下来（`RkgGroupRemoveHwQueue`） | `hw queue could not be stopped` | 同上 | 同上 |
| `RKG_KILL_BIND_FAIL` | 绑槽或 `START` 失败（`RkgSchedBindWaitingLocked`） | `bind or start failed` | 同上 | 同上 |
| `RKG_KILL_PAGE_FAULT` | MMU 页错误（`RkgGroupKillVm`） | `page fault` | 不另报：页错误路径自己报（[页错误处理](../page-faults/README.md)） | 同左 |
| `RKG_KILL_DESTROY` | 上下文销毁（`RkgGroupDestroyWddm`） | `context destroyed` | 不报：系统自己在拆这个上下文 | 同左 |
| `RKG_KILL_VM_CLOSE` | 虚拟机关闭（`RkgGroupsOfVmTerminate`） | `virtual machine closed` | 不报 | 同左 |

`RkgKillReportPlan` 的判定次序：

1. 原因不是作业出错（页错误、上下文销毁、虚拟机关闭），组进来时已不在活状态（`CREATED`、`ACTIVE`、`SUSPENDED` 之外），引擎已判死（`Eng->Faulted`，TDR 接手），或者软件调度的挂起超时已扣住节点 0 的上报等 TDR：不另报。
2. 硬件调度打开：按 `RkgHwqJobTimeoutPlan`。组带硬件上下文（`RKG_GROUP.hHwContext`）、不带"待作废"标记时置标记，放锁后报一次 `GPU_ENGINE_TIMEOUT`；组没有硬件上下文时没有可作废的对象，写一行原因（第一次写出，之后计数）；已带标记时不重复。
3. 软件调度：WDDM 上下文的组（提交带系统的 fence）报 `DMA_PAGE_FAULTED`；其余组不报。

#### 硬件调度

硬件调度下系统不判单个组的超时：开发板实测（`HwSch` = 2）组 4185 被作业超时杀掉之后 75 秒里没有 `tdr:` 行、没有 `ResetHwEngine`、应用拿到的设备移除原因一直是 `S_OK`，约 3480 笔后续提交被当场写栅栏丢弃；同一挂死由系统自己判超时的那一次（`kmtsmoke -Hang`）约 2 秒就走 `ResetHwEngine`。开发板实测（`HwSch` = 1）固件进展计时器在系统超时之前收掉 CSG 5 上的组 4116 时同样如此：应用拿到 `S_OK`。驱动不报，系统不会来。本驱动的做法是报 `GPU_ENGINE_TIMEOUT`，等系统调 `ResetHwEngine`，驱动在里面对受影响的硬件上下文调 `DxgkCbInvalidateHwContext`——系统把它们所在的设备标成出错、不再提交 [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md]。`GPU_ENGINE_TIMEOUT` 的载荷只有节点与引擎序号 [SDK: shared/d3dkmddi.h:1148-1152]。`HWQUEUE_PAGE_FAULTED` 的载荷允许故障不是页错误（`FaultedVirtualAddress` 取 0，用 `FaultErrorCode` 描述错误）[SDK: shared/d3dkmddi.h:1111]，本驱动只在页错误时报它。

- 上报不在杀组函数里发：杀组函数持 `SchedLock`（`KMUTEX`），而 `RkgNotifyInterrupt` 的约定是持别的锁时不调（同步例程升到 `DIRQL`，见 `driver/report.c`；现有页错误与看门狗的上报点都在不持 `SchedLock` 处）。标记置位，调度线程放锁之后补报（`RkgSchedTimeoutReportFlush`）；同一轮杀多个组也只报一次，作废对象由 `ResetHwEngine` 在组上逐个找带标记的（载荷装不下组号）。杀组也发生在调度主循环放锁之后（分块堆扩展失败）与别的线程（拆硬件队列），杀组函数因此同时叫醒调度线程，由它下一轮补报。上报行写这次补报所覆盖的第一个杀组原因：`E hwq: GPU_ENGINE_TIMEOUT (node 0 engine 0): group killed by the driver (<原因>) (engine timeout #<n>)`。
- `ResetHwEngine` 把带标记的组补进受害组快照、当主因组作废（`driver/hwq.c`）：杀掉的组已 `TERMINATED`、没有未完成作业，进不了复位核心自己的快照。作废成功后清标记。规则写在[上下文挂起恢复与引擎复位](../../hw-scheduling/suspend-reset/design.md#硬件调度下的复位调用约定)。
- 杀组时带错退役的作业不写进度栅栏，暂扣到作废结果出来（来源 `KILL`，`RkgGroupKillExLocked` 在判定为报引擎超时的那一次杀组里置 `RKG_GROUP.HwqHoldArm`）：进度栅栏的写入表示"所跟踪的 DMA 缓冲到头了" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-dxgkarg_createhwqueue.md:77]，作废之前写就是向系统报完成，系统先按完成处理排在挂死提交之后的应用 `Signal`，约 150 ms 之后才作废上下文、置设备出错，应用的完成事件到达时读到的是 `Signal` 的值而不是 `UINT64_MAX`（开发板实测：组 4111 的栅栏 4 → 5、6，`first=0x1`）。作废成功时丢弃，系统置错之后由它写栅栏；作废失败、没有作废结果时补写；作废之前拆硬件队列时拆队列返回之前补写；升级为整卡复位时丢弃。做法、结算与日志见[硬件队列提交与进度栅栏 › 要作废硬件上下文的组的进度栅栏](../../hw-scheduling/hwq-submit/design.md#要作废硬件上下文的组的进度栅栏)。
- 到作废为止到达的提交照旧带错退役，进度栅栏并进同一张暂扣表（来源 `WAITCTX`）。栅栏停着不会让系统多判一次超时：系统随后调的 `ResetHwEngine` 作废上下文、自己写栅栏；`GPU_ENGINE_TIMEOUT` 没有送达时，节点上仍有未完成的包、栅栏不动，系统到 `TdrDelay` 自己判超时（[超时检测与恢复 › 判死的前提](../../../external/dxgkrnl/tdr.md#判死的前提)），同样走到 `ResetHwEngine`。作废行单独一类（`waits for the OS to invalidate its hw context`，`RkgHwqCancelClass` 判定），见[硬件队列提交](../../hw-scheduling/hwq-submit/design.md#KMD-HWS-SUB-STAGE%20提交入队与作业交接)。作废之后系统不再向这台设备的提交（`VidSchMarkDeviceAsError` 的收尾，见[硬件队列提交与进度栅栏的设计](../../hw-scheduling/hwq-submit/design.md#KMD-HWS-SUB-STAGE%20提交入队与作业交接)第 2 步），这一类随之绝迹。
- 判死路径（原因 1..6）与整卡复位不受本节影响：`RkgHwqTimeoutPlan` 的上报规则不变（看门狗与注入共用，见[上下文挂起恢复与引擎复位 › 硬件调度下的复位调用约定](../../hw-scheduling/suspend-reset/design.md#硬件调度下的复位调用约定)）。

#### 软件调度

WDK 对软件调度下作业出错的上报有规定：`DXGK_INTERRUPT_DMA_PAGE_FAULTED` "should be raised when a GPU encounters an error condition that requires OS to perform a recovery action, such as putting the running packet device in error or resetting the GPU" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_interrupt_type.md:91]；故障不是页错误时 `FaultedVirtualAddress` 取 `D3DGPU_NULL`，用 `FaultErrorCode` 描述错误 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkargcb_notify_interrupt_data.md:219]。`DXGK_INTERRUPT_DMA_FAULTED` 标注 "Reserved for system use. Do not use in your driver." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_interrupt_type.md:69]，驱动不用。系统收到类型 9 后把队头包标为页错误、把它所属的设备置错，之后这个设备的提交在调用驱动之前就被丢弃（[调度、提交与完成 › 页错误上报](../../../external/dxgkrnl/scheduling.md#页错误上报)）。置错是设备级的：同一设备上的其它上下文随之不能再提交。

- 杀组函数置 `RKG_GROUP.KillFault`，原因记在 `KillCause`。终止后处理让作业带错完成时，第一个带退役项的作业的退役项记杀组故障（`RKG_TRACK_FAULT_KILL`，`RkgQueueFailJobsLocked`），随即清 `KillFault`：一次杀组只记一项，设备置错之后其余的包不需要另报。
- 带杀组故障的项与页错误的故障项按同一套规则报（[完成上报与栅栏 › 节点 0 的页错误上报](../../scheduling/fences/design.md#KMD-SCH-FENCE-PF%20节点%200%20的页错误上报)）：到退役表头时报，号要满足"最后完成值 < 号 ≤ 最后提交值"。载荷是地址 0、`PageFaultFlags` 0（不请求复位：组已终止，引擎照常运行）、`FaultErrorCode` 走厂商分支（`IsDeviceSpecificCode` 1，`DeviceSpecificCode` 为 `RKG_FAULT_CODE_GROUP_KILLED`，值 2）[SDK: shared/d3dkmdt.h:2337-2355]。日志写 `W killed: DMA_PAGE_FAULTED fence <号>: the group was killed by the driver (<原因>), its work was dropped (vendor code 2, va 0, no reset requested; fence source: <来源>, original fence <原号>), process <进程>`。
- 组上没有带退役项的作业时（例如作业都已完成），故障记给这个上下文的下一次提交（`RKG_GROUP.PfNext`，`RkgGroupKillFaultToNextLocked`），写一行 `W killed: wddm group <g> (context <c>) was killed by the driver (<原因>) with no submission left to carry the error: DMA_PAGE_FAULTED goes out with the next submission of the context (no-submission kill #<n>)`。下一次提交的退役项接过它（组已不能收活，作业不执行），按这次提交的号报。组上已记着一条页错误时不另记：它报出时设备同样置错。
- 带杀组故障的作业被中途抢占扣下（项在组的 `HeldList` 上）时，与带页错误的保留项同样处理：组没销毁时整表留着，系统换新号重提交时按新号报；上下文销毁、整卡复位与引擎停止时放掉，写一行不上报的原因。
- 挂起超时已扣住节点 0 的上报等 TDR 时不另报：单引擎复位的中止范围让系统把设备判为丢失（第 3.5 节）。

### 3.5 软件调度的挂起超时

- CSG 挂起超时且该组有还在系统队列里的提交时，驱动先暂停节点 0 的完成类上报，再请求终止任务组。固件确认 `TERMINATE` 后释放槽。终止也未确认时组继续占槽，单引擎复位返回失败，由系统升级整卡复位。
- 中途抢占扣下的提交在抢占应答前仍在系统队列里。驱动暂停上报 `DMA_PREEMPTED`、`DMA_COMPLETED` 等会改变节点进展或完成值的通知，保留最后提交值和其余提交的退役记录。时间片轮转等挂起使用同一规则，按退役表确认该组是否仍有未完成提交。
- `ResetEngine` 成功时终止仍可执行这些提交的组，取最后提交值为 `LastAbortedFenceId`，同时更新驱动的最后完成值、撤回待应答的抢占，恢复上报。Windows 把中止范围内含有渲染包的设备判为丢失。遇到在途分页包等失败条件时走整卡复位，由 `RestartFromTimeout` 收尾。依据见[单引擎复位](../../../external/dxgkrnl/tdr.md#单引擎复位)。

### 3.6 硬件调度的挂起超时

硬件调度下系统用 `SuspendContext` 挂起上下文，驱动发 CSG `SUSPEND`，固件确认后报 `SUSPEND_CONTEXT_COMPLETED`。永不结束的作业会让固件一直不确认，到上限（`RKG_CSG_SUSPEND_TIMEOUT_US`，4100 ms）时 `RkgCsgSuspendStepLocked`（`driver/group.c`）把请求升级为终止任务组。

- 升级时按第 3.4 节杀组（原因 `suspend timeout`；挂起时带着未处理的 CS 致命错误的是 `suspended with a pending CS fault`）：组带硬件上下文时杀组函数置"待作废"标记，调度线程放锁之后补报一次 `GPU_ENGINE_TIMEOUT`，`ResetHwEngine` 把带标记的组补进受害组快照并作废它的硬件上下文。
- 带标记的组不报 `SUSPEND_CONTEXT_COMPLETED`（`RkgCsgSuspReportLocked`）：终止确认、组离槽之后照旧规则会按"挂起完成"报一次，系统随之按正常挂起收尾，应用不知道这批工作已被丢弃。系统作废上下文时把它的在途挂起按完成了结，被作废的上下文不需要补报挂起完成（[硬件调度下的复位窗口与整卡收尾](../../../external/dxgkrnl/tdr.md#硬件调度下的复位窗口与整卡收尾)的"作废的上下文"一行）。不报时写一行原因（`SUSPEND_CONTEXT_COMPLETED not reported: the group waits for ResetHwEngine ...`），第一次写出，之后只计数。
- 别的原因杀掉的组（作业超时、固件进展计时器、命令流致命错误等）同样带标记，若它恰有系统挂起在途，也按这一条不报。
- 固件确认了挂起、但组带着未处理的 CS 致命错误时（`RkgSuspStepActs` 的 FATAL 一支），先按挂起完成解绑、报 `SUSPEND_CONTEXT_COMPLETED`，再杀组（原因 `suspended with a pending CS fault`）：组带硬件上下文时同样置标记、补报 `GPU_ENGINE_TIMEOUT`，系统随后作废这个上下文。
- 没有硬件上下文的组（旧式上下文）不置标记，照旧报挂起完成；软件调度的挂起超时见第 3.5 节。

### 3.7 硬件调度下作业超时到期的改判

硬件调度下系统不判单个上下文的超时（第 3.4 节），驱动的作业超时是唯一的挂死判据。Windows 判超时看能不能抢占、不看跑了多久：一直能被抢占的任务没有触发点（[超时检测与恢复 › 进展与抢占](../../../external/dxgkrnl/tdr.md#进展与抢占)）。所以硬件调度下队列到期、查过完成仍没有进展时，先按 `RkgJobTimeoutExpiryPlan`（`driver/jobtimeout.h`）判，再决定杀不杀（`RkgSchedTimeoutExpiryLocked`，`driver/submit.c`）。软件调度照旧到期即杀组。

- 开发板实测（驱动包 30.26.1212.2101，`D12-ADV-RT:vkd3d-rt`，`HwSch` 1）：组 4850（CSG 6）的 CS 3、CS 4 在 `SYNC_WAIT`，CS 5 在等计算端点（blocked reason 5、`req_resource 00000001`、scoreboards `00000000`），本组 `status_ep_cur 00000000`、`executing 00`；端点被同时在槽的组 4860（CSG 3）占着（`status_ep_cur 00000004`，它的 CS 5 blocked reason 1、scoreboards `000000c3` 在执行），该组按"同组还有能运行的队列"每 5 s 续期。组 4850 的 queue 5 自己的 5000 ms 到期被判死、整组被杀、报 `GPU_ENGINE_TIMEOUT`：合法地排队等另一个组让出端点，不是挂死。
- 开发板实测（驱动包 30.26.1212.1805，`HwSch` 1，vkd3d 的 `test_raytracing_huge_dispatch`）：组 5044 的三条硬件队列里，CS 3、CS 4 在 `SYNC_WAIT` 等同组 CS 5 做完约 30 s 的派发，CS 5 在执行（blocked reason 1、scoreboards `00000033`，CSG `status_ep_cur 00000004`），作业一个个完成；CS 3 按自己的 5 s 到期，整组被杀、报 `GPU_ENGINE_TIMEOUT`。`HwSch` 0 下同一测试 3 次都在约 32 s 通过。
- 判定次序。"位图"指固件最后一次刷新时的空闲、阻塞与执行位（`RKG_GROUP.IdleQueues`、`BlockedQueues`、`ExecQueues`，`RkgCsgSyncQueuesStateLocked` 同时记下刷新时刻 `StatusSyncAt`）：

| 现场 | 结果 | 处理 |
|---|---|---|
| 槽上的挂起请求带抢占探测位；或位图早于这一次上槽（`StatusSyncAt` 小于 `SlotStart`，接口页可能是槽上一个组留下的） | 等 | 不判，下次检查再看。过了截止时间的队列每次检查都请求 `CSG_STATUS_UPDATE`，确认上限 100 ms |
| 到期的队列在 `SYNC_WAIT` 阻塞，同组还有能运行的队列（有未完成作业、不空闲也不阻塞） | 续期 | 截止时间 = 现在 + 一份超时，`RKG_QUEUE.JtRenews` 加一，`LastProgress` 不动。进展按组判（panthor 的 `group_is_idle` 口径），能运行的那条队列有自己的截止时间 |
| 到期的队列自己在等引擎资源（阻塞原因 5 即 `RESOURCE`）、本组没有 CS 在执行，而同一时刻另有在槽的组占着端点（它的 `CSG_STATUS_EP_CURRENT` 非 0）并且有进展 | 续期（等资源，上限 6 次） | 截止时间 = 现在 + 一份超时，`RKG_QUEUE.JtResRenews` 加一，`LastProgress` 不动；连续第 7 次到期照旧杀组。两个条件缺一个就不走这一支 |
| 组里有 CS 在执行，挂起门开着 | 抢占探测 | 发 `SUSPEND`，发起方 `RKG_SUSP_PROBE`（0x10）；已有请求在途时只并入。这个槽有未确认的 `STATUS_UPDATE` 时先等它确认：固件在 `SUSPEND` 的状态转换完成之前不确认同一个请求字里的其它请求，状态刷新会超过确认上限 |
| 其余 | 杀组 | 照第 3 节 |

- 等资源续期的依据（`RkgJobTimeoutExpiryPlan` 的 `RKG_JT_EXP_RENEW_RES`，`driver/jobtimeout.h`）：到期队列自己的阻塞原因从它的 CS 输出页取（`CS_STATUS_BLOCKED_REASON` = 5）；另一个在槽组的 `status_ep_cur` 从它的 CSG 输出页取（`RkgSchedTimeoutEndpointOwnerLocked`，`driver/submit.c`）。那个"有进展"是三条里任一条：它的 CS 在执行（固件记的执行位与它的未完成队列相交）、它有队列在最近一份 `JobTimeoutMs` 之内有过进展（`RKG_QUEUE.LastProgress`）、它在最近一份 `JobTimeoutMs` 之内续过一份作业超时（`RKG_GROUP.JtRenewAt`）。三项都只读已有的簿记与接口内存，不向固件发请求、不等待，并且和其余几支一样要求到期组的位图在这次上槽之后刷新过。
- 上限：连续因等资源续期不超过 `RKG_JT_RES_RENEW_MAX`（6 次，`JobTimeoutMs` 缺省 5000 时 30 s），超过就照旧杀组。上限只防两个组互相等对方的死循环：占着端点的那组自己挂死时由它自己的作业超时（抢占探测不确认、系统挂起超时）抓到，等资源的一组不需要一直等下去。这个"有进展"也只是截断的依据、不是那个组还活着的证明：两个组可以互相作证——A 组的 `JtRenewAt` 在 A 自己续期时刷新，而 A 的那次续期又可能正是"B 占着端点并且还在动"给的（B 同理），于是两边的判据互相成立；截住它的就是这个上限。判定本身是 `RkgJobTimeoutOwnerProgress`（三条判据依次：有未完成队列在最近一份超时之内有进展、执行位与未完成队列相交、最近一份超时之内续过作业超时）。
- "在执行"（`RkgJobTimeoutCsExecuting`）：CSG 分到了端点（`CSG_STATUS_EP_CURRENT` 非 0），CS 有 scoreboard，阻塞原因是 `UNBLOCKED` 或 `SB_WAIT`。在等同步对象、资源或进展的 CS 不算。
- 探测确认：上限 `RKG_SUSP_PROBE_LIMIT_US`（1.7 s，同中途抢占按节点进展算的窗口；开发板上深递归光追的挂起确认最长 802 ms）。组离槽，离槽簿记照常记（离槽次数、相邻两次离槽之间指令地址变没变）。`RkgGroupJtProbePassedLocked`（`driver/group.c`）给每条有未完成作业的队列一份整份超时：停表的队列回槽时从它算，计时没停的队列（离槽时阻塞且整组空闲）从现在算。`RKG_QUEUE.JtProbes` 加一；`LastProgress` 不动，杀组行的 `waited` 照样从上一次真进展算。组还有作业，绑槽步骤随即 `RESUME`。
- 探测不确认：照第 3.6 节升级为终止任务组，原因 `suspend timeout`，组带硬件上下文时报 `GPU_ENGINE_TIMEOUT`。死循环的计算着色器挂起不确认，从最后一次进展到杀组约 5 s + 1.7 s。
- 探测确认了、但挂起在途期间出了 `CS_FAULT`：不算通过，按挂起带故障收组（原因 `suspended with a pending CS fault`，组带硬件上下文时报 `GPU_ENGINE_TIMEOUT`，软件调度下报 `DMA_PAGE_FAULTED`），原因行写 `with a fault during probe suspend … CS_FAULT on CS mask <位图>`。开发板实测（`DSP-MPO-FLIP:tdr-close`，`HwSch` 1，`d3d12probe -hang`）：死循环的着色器上固件先对全部 6 个 CS 报 `CS_FAULT` exception 0x69（`CSF_RES_EVICTION_TIMEOUT`，逐出超时），约 80 ms 后才确认挂起；这些故障在挂起判定之前已被事件轮应答，判定只看未应答的事件位，于是判了通过，组回槽，应用的围栏照样完成。挂起在途期间（不论发起方）应答掉的 `CS_FAULT` 记进这一笔请求的位图、判定时并进输入，判 OK 之后收残留事件才写出的同样改判（`driver/suspack.h` 的"挂起在途期间的 CS 故障"）。
- 真挂死照旧被抓到：整组阻塞或空闲、没有 CS 在执行、执行中的 CS 不响应挂起、占着端点的组自己不再动、固件进展计时器、命令流致命错误，都杀组。
- 挂起门不开（预留区不可达，挂起的写回会页错误）时发不了探测，照旧杀组，并写一行原因。
- 代价：长作业每份超时多一次挂起与恢复；等资源的一组每份超时多一次续期（最多 6 次）；续期期间这个组一直请求 `CSG_STATUS_UPDATE`（与改动前过了半个超时之后相同）。
- 不变的：软件调度；离槽组的到期判定（`RkgJobTimeoutOffSlotDue`）；`QueryEngineStatus` 仍按最老未完成队列的 `LastProgress` 回答（硬件调度下开发板日志里系统没有调过它）。

## 4. 判死

- `RkgResetRequest` 按原因分两半。1～6 号只置 `Faulted`，7 号（手动）与内部慢复位才排调度线程的 `RkgResetRun`。
- 先写 `FaultReason` 再置 `Faulted`，读侧看到 `Faulted = 1` 时原因已就绪。
- 已判死时再请求是空操作：`Faulted` 的 0→1 只成功一次，`FaultReason` 保持判死那一次的原因。原因：调度线程在判死之后不再发起检测，但分页线程的 AS 命令超时与清缓存超时不经它的判死门，会在判死之后到达；`FaultReason` 决定 TDR ②③ 发不发 `TERMINATE`，也决定硬件调度下引擎复位由驱动自己做还是交给系统，后到的原因不能改掉它。
- 两个请求同时到达、都看到没有判死时，以置位成功的那一次的原因为准。
- 判死只在引擎状态是 READY 或 RESETTING 时接受；OFF 与 LOST 没有可判死的对象，停止中的引擎不会被拉回活动。

判死的后果：

| 后果 | 代码 |
|---|---|
| 提交仍入队，但不推环；等 TDR 后由 VidSch 重提交 | `RkgWddmSubmit` |
| 调度线程推入被 `Faulted` 门挡住 | `RkgSchedPushAllLocked` |
| 主循环跳过页错误处理、CSG 事件、完成扫描、超时检查、绑槽与推入 | `RkgSchedThread` |
| 看门狗不再 ping，也不再重新布置 | `RkgWatchdogRun` |
| 组的绑槽、挂起、时间片轮转、绑槽换出都跳过 | `RkgSchedBindWaitingLocked`、`RkgSchedMakeRoomLocked`、`RkgSchedRotateLocked` |

判死后各 DDI 的行为见 [TDR 复位与重启 › 接口](../tdr/reference.md)。

清 `Faulted` 的入口有四个：

| 入口 | 代码 |
|---|---|
| TDR 的 `RestartFromTimeout` ⑧ | `RkgDxgkRestartFromTimeout` |
| `RkgTdrAbandon`（TDR 未重启就拆除） | `RkgTdrAbandon` |
| 引擎停止 | `RkgSchedTerminateAllLocked` 的停止分支 |
| 手动慢复位 ⑧ | `RkgResetRun` |

- 判死不改引擎状态，仍是 READY。因此渲染类 IOCTL 仍然进入，只是作业不前进。
- 限制：引擎空闲时判死没有未完成 fence，fence 不推进会等到下一次提交才被 VidSch 看到。这是接受的代价。

## 5. 与 TDR 的衔接

- 判死后交 VidSch TDR；原因码与 `TERMINATE` 规则见 [TDR 复位与重启 › 停止阶段](../tdr/design.md)。
- Windows 侧的 TDR 规则与注册表键见 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)。

## 6. 并发、IRQL 与锁

| 谁 | IRQL | 持什么锁 | 做什么 |
|---|---|---|---|
| `RkgWatchdogDpc` | DISPATCH | 无 | 只置唤醒位 |
| `RkgWatchdogRun` | PASSIVE | `HwGate` 共享 | 发 ping、等 ack |
| `RkgSchedCheckTimeoutsLocked` | PASSIVE | `HwGate` 共享 + `SchedLock` | 查进展、读 CS 状态、杀组 |
| `RkgSchedProcessEventsLocked` | PASSIVE | 同上 | 处理 CSG/CS 事件、杀不能再运行的组 |
| `RkgAsWaitReady`、`RkgFlushCaches` | PASSIVE | `HwGate` 共享 + `AsLock` 或 `FlushLock` | 等命令完成 |
| `RkgResetRequest` 的调用者 | ≤ DISPATCH | 任意 | 只做原子操作、日志、置事件 |

- CSG ack 等待在 `SchedLock` 下进行，最长 100 ms；等待节奏是先忙等约 2 ms，再每 1 ms 轮询。
- `SchedLock` 保护槽表、队列的 `LastProgress`/`Deadline` 与离槽簿记（`SuspRemain`/`SuspSince`/`SuspSlept`/`SuspCount`）及 `InFlight` 表。`RkgSchedEngineResponsive` 读同一个 `LastProgress` 时也拿它。
- `RkgResetRequest` 只做 `Interlocked` 与 `RkgEngineWake`，可在持任何锁、DPC 里调用。
- `Faulted`、`FaultReason`、`ResetPending` 由 `Interlocked` 维护，读侧不加锁。
- 检测与判死路径本身不分配内存、不写日志文件。复位路径的落盘见[复位诊断信息 › 与落盘的关系](../reset-diagnostics/design.md#6.%20与落盘的关系)。

## 7. 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 内部触发只判死，不复位 | WDDM 下整卡复位只能由 VidSch 发起；驱动自己复位会与 TDR 抢硬件 | 在调度线程里直接执行慢复位 | 维护者决定 |
| 先写原因再置 `Faulted` | 当读侧看到 `Faulted = 1` 时，`FaultReason` 必须已经就绪，否则 ②③ 获得旧原因、按错误的原因决定发不发 `TERMINATE`。因此先写原因再置位 | 先置位再写原因 | 代码 |
| 原因 1、2、6 在 TDR ②③ 不发 `TERMINATE` | 当原因表示固件已无响应时，`TERMINATE` 只会白等 100 ms 的 ack。因此这三种原因跳过 `TERMINATE`，其余原因照发 | 统一发 `TERMINATE` | 维护者决定 |
| 作业超时只杀组 | 应用获得错误，引擎与其它组继续运行；判死会让同节点上无关的进程一起丢设备 | 作业超时也判死引擎 | 代码 |
| 硬件调度下挂起超时升级为终止时同样置待作废标记，带标记的组不报挂起完成 | 照旧报挂起完成时，系统按正常挂起收尾，永不结束的作业被丢弃而应用不知道；系统作废上下文时自己了结在途挂起 | 照旧报挂起完成（应用不知道工作被丢）；不报也不置标记（系统等不到挂起完成，只能等它自己判超时） | [硬件调度下的复位窗口与整卡收尾](../../../external/dxgkrnl/tdr.md#硬件调度下的复位窗口与整卡收尾)的"作废的上下文"一行 |
| 硬件调度下杀组另报一次引擎超时，等 `ResetHwEngine` 作废硬件上下文 | 系统不判单个组的超时，不报就没有人作废被杀组的上下文，应用永远收不到设备移除，后续提交被一笔笔当场写栅栏丢弃（开发板实测 75 秒约 3480 笔） | 只杀组不报（等系统 TDR）；杀组直接判死引擎（连带丢别的进程的设备） | 开发板实测（组 4185）；[SDK: nc-d3dkmddi-dxgkddi_resethwengine.md] |
| 硬件调度下杀组时带错退役的作业暂扣进度栅栏，等 `ResetHwEngine` 的作废结果 | 当场写栅栏、报完成时，系统在作废之前先按完成处理排在挂死提交之后的应用 `Signal`，应用读到 1、约 150 ms 后才读到设备移除；软件调度下同一挂死报 `DMA_PAGE_FAULTED`、不按完成处理，应用读到 `UINT64_MAX`。暂扣之后两种调度的可见结果一致 | 杀组当场写栅栏（开发板实测 `first=0x1`）；杀组时直接调 `DxgkCbInvalidateHwContext`（WDK 只写了在 `ResetHwEngine` 里调，在别处调的系统行为没有依据） | 开发板实测（组 4111，驱动包 30.0.1206.1404）；`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-dxgkarg_createhwqueue.md:77]`；[作废的上下文](../../../external/dxgkrnl/tdr.md#硬件调度下的复位窗口与整卡收尾) |
| 杀组的上报放在放锁之后 | `RkgNotifyInterrupt` 的调用约定是持别的锁时不调（同步例程升 `DIRQL`，`SchedLock` 是 `KMUTEX`，现有上报点都在不持 `SchedLock` 处）；标记置位，同一轮放锁后补报，延迟不大于一轮调度 | 在杀组点直接经 `RkgNotifyInterrupt` 上报 | `driver/report.c` 的 `RkgNotifyInterrupt` 与其锁约定（wddmif.h 第 10 节）；`driver/hwq.c` 的上报调用点注释 |
| 所有杀组点经同一个杀组函数并给出原因，上报由一个纯函数按原因判定 | 杀组点各自置标记时，新加或漏改的杀组点就不上报，应用拿到 `S_OK`（开发板实测：固件进展计时器收掉组 4116）。原因是杀组函数的必填参数，判定的 `switch` 不带 `default`，漏写规则在编译期报出，主机单测逐个原因核对 | 各杀组点自己调置标记的函数 | 开发板实测（CSG 5、组 4116）；`driver/killplan.h` |
| 软件调度下驱动杀组报 `DMA_PAGE_FAULTED`（地址 0、厂商码 2、不置复位标志） | WDK 规定类型 9 用于"需要系统做恢复动作"的作业错误，故障不是页错误时地址取 0、用错误码描述；系统据此把设备置错，应用收到设备移除。组已终止、引擎照常运行，不请求复位 | 只让作业带错完成（应用拿到 `S_OK`）；`DXGK_INTERRUPT_DMA_FAULTED`（WDK 标为系统保留）；判死引擎走 TDR（连带丢别的进程的设备） | [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_interrupt_type.md:69-91]；[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkargcb_notify_interrupt_data.md:219] |
| 用 `output.extract` 与完成 seqno 判进展 | 两者都是驱动可读的固件簿记，不依赖 GPU 时间戳 | 按作业开始时戳算 | 代码 |
| 超时只看完成与取出点，不发请求、不因 `SYNC_WAIT` 续期；离槽时"阻塞且整组空闲"的队列计时不停 | 与 panthor 相同：被阻塞的队列等的是外部信号时，计时不停才能给它限时；检查里同步等 `STATUS_UPDATE` 会持 `SchedLock` 等 100 ms，等不到就判引擎死、丢掉整卡，失败后还会对下一个到期队列再等一次 | 到期先同步发 `STATUS_UPDATE`、同组有能运行的队列就续期 | `[参考: linux/panthor/panthor_sched.c:1108-1150, 3413-3494]` |
| 硬件调度下到期时先按组判、再发抢占探测（第 3.7 节） | 系统不判单个上下文的超时，驱动是唯一的判据，口径要与 Windows 一致：看能不能抢占，不看跑了多久。合法的长计算（开发板实测约 30 s 的光追派发）按队列各自 5 s 判会被误杀；合法地排队等另一个组让出端点（开发板实测组 4850 等组 4860 的计算端点）同样是误杀。位图取异步刷新的结果（过了截止时间的队列每轮请求、下一轮看确认），检查里不同步等 `STATUS_UPDATE`，上一行否决的做法的问题不出现 | 照 panthor 到期即杀（误杀合法长计算与合法排队）；只调大 `JobTimeoutMs`（挂死要等更久才被抓到，仍有上限）；按 CS 指令地址变没变判进展（等 scoreboard 的大派发指令地址不动）；等资源一组无限续期（两个组互相等时都判不出死） | 开发板实测（vkd3d 的 `test_raytracing_huge_dispatch`，驱动包 30.26.1212.1805，`HwSch` 0 与 1 各 3 次；`D12-ADV-RT:vkd3d-rt`，驱动包 30.26.1212.2101，组 4850 等组 4860 的端点）；[超时检测与恢复 › 进展与抢占](../../../external/dxgkrnl/tdr.md#进展与抢占) |
| 离槽的时长不计入作业超时 | 桌面持续合成时读提示词的长包被调度抢占挂起 25 次，挂起的累计时长把 5 s 的在槽等待顶过上限，正常的包在恢复瞬间被杀。保存剩余时间、回槽接着算后，只有真正在槽上没有进展的时间才判超时；挂死的作业没有进展也上不了别的组的当 | 按 `LastProgress + JobTimeoutMs` 算绝对截止时间（挂起也计时） | 开发板实测（71d-klog、74-job-timeouts） |
| 阻塞时写全局门铃寄存器（doorbell 0） | 当 CPU 改了同步对象时固件不会重查等待；写这个寄存器能让固件重查全部挂起的 `SYNC_WAIT`。因此按 `StallKickMs` 周期写一次 | 只等作业超时 | 代码 |
| ping 周期 12 s、ack 100 ms | 沿用 panthor 的看门狗参数 | 更短的周期（日志与唤醒开销变大） | 参考实现 |
| 判死不改引擎状态 | 保持 READY 以便 `ENGINE` 属性的 IOCTL 与 TDR 都能进入 | 新加一个 DEAD 状态 | 维护者决定 |

## 8. 已知限制

- 新提交会重置等待：`RkgQueuePushLocked` 在 `Deadline == 0` 时把 `LastProgress` 置 Now。队列离槽时若没有未完成作业（只有 Pending），`SuspRemain` 不保存；回槽后每次推入都从推入时刻重新起算 5 s，待发作业的提交节奏可以无限推迟超时。目标场景（单队列、有未完成作业）不受影响：未完成的作业离槽时保存剩余，回槽接着算。
