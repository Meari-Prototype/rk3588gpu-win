# 单引擎复位的设计

本文写单引擎复位的两个微模块：判定与快照、复位的执行。代码在 `driver/engreset_calc.c` 与 `driver/engreset.c` 的 `RkgEngineResetRun`（入口与视频节点的分派在 `driver/ddi_tdr.c` 的 `RkgDxgkResetEngine`），受害组终止在 `driver/group.c`，清表在 `driver/submit.c`。系统侧的规则见 [TDR 与引擎复位 › 单引擎复位](../../../external/dxgkrnl/tdr.md#单引擎复位)，硬件与固件的事实见 [CSF 固件格式与接口 › CSG 的终止与整卡复位](../../../external/mali-g610/firmware-csf.md#CSG%20的终止与整卡复位)。

## 概述

- 收到 `ResetEngine` 时，只终止还有未完成包的任务组。没有未完成包的组（例如只在空闲的 dwm）不动。
- 不停 MCU、不软复位、不重载固件，不动 AS 与页表。
- 判定与执行分两层：`RkgErPlan` 是纯函数，输入是调用方在锁下取的快照，输出是结果、`LastAbortedFenceId` 与受害组表；`RkgEngineResetRun` 负责加锁、PING、终止与收尾。
- 硬件调度下 `ResetHwEngine` 复用同一段执行，只在末尾对硬件上下文补失效。

与整卡复位相比：

| 项 | 整卡复位 | 单引擎复位（开关开） |
|---|---|---|
| 没出错进程的设备 | 全部丢失（`DEVICE_REMOVED`），dwm 要重建设备与分配 | 只有包落在区间里的设备丢失；空闲进程不受影响 |
| 驱动耗时 | 30～60 ms | 预计几 ms：在槽的受害组各一次 `TERMINATE` 与 ack `[推断]` |
| 固件状态 | 停 MCU、软复位、重载全部段、重建接口 | 不动；只有被终止的 CSG 槽要复位 CS 槽 |
| 系统侧 | VidMm 清空全部分配，桌面闪一下 | 不清分配 |
| TDR 次数 | 计入 `TdrLimitCount`（60 s 内第 6 次蓝屏 `0x117`） | 不计入；同一进程过多时系统拦下该进程（`0x142`） |

## KMD-RCV-ENG-PLAN 判定与快照

### 触发条件

- 开关为非 0 时，`RkgEngineResetRun` 在第 2 步（不拿锁）与第 5 步之后（持快照）各调一次 `RkgErPlan`。
- 第 2 步的输入只有开关、`READY`、`Tdr.Active`、`Faulted` 与最后完成、最后提交两个 fence。距上一次成功的复位多久不是输入：两次单引擎复位之间不设最小间隔。
- 第 5 步的输入另加快照：退役表项（fence、类型、组）、各组保留表的项、在册组编号、保留的分页包数；硬件调度下把“CS 队列有正在执行的作业”的组各补成一项。

### 流程

1. 开关为 0、引擎不在 `READY`、`Tdr.Active` 为 1、`Faulted` 非 0 时返回失败，原因分别记 `RKG_ER_FAIL_OFF`、`_STATE`、`_TDR`、`_FAULTED`。判定结果是枚举 `RKG_ER_RESULT`（`driver/engreset.h`）；`RkgEngineResetRun` 按结果写失败原因的两个 `switch` 不写 `default`，那一段把 C4062 当错误，增删一个结果而漏写分支时编译不过。
2. 快照里有分页项或保留的分页包时回 `RKG_ER_FAIL_PAGING`：系统看到被丢弃的分页包会升级整卡复位，提前返回失败少一次无效的终止。
3. 去重后的在册受害组超过 `RKG_ER_MAX_VICTIMS`（16）时回 `RKG_ER_FAIL_TOO_MANY`，一个都不终止；日志写实际数与上限。
4. 有未完成包时回 `RKG_ER_OK`，受害组表按在册组去重。
5. 没有未完成包（最后提交等于最后完成，且硬件调度下没有未完成组）时回 `RKG_ER_OK_NOTHING`，`LastAbortedFenceId` 取最后完成值，不处理任何组。但同一节点连续答到 `RKG_ER_NOTHING_STREAK_MAX`（3）次之后改为回 `RKG_ER_FAIL_STUCK`：这期间没有新提交（提交类 DDI 收下作业时把计数清 0）、也没有终止过组，而系统仍在判这个节点超时，说明它等的东西不在驱动的表里（硬件调度下节点栅栏恒 0）。继续答成功等于每 3 s 空转一次、永不升级整卡复位。
6. 有未完成包时 `LastAbortedFenceId` 取驱动的最后提交值（`Dev->LastSubmittedFenceId`）。

- `LastAbortedFenceId` 由提交、分页与重提交路径推进，且只前进。这些入口与 `ResetEngine` 同属 GPU 调度类，不并发，因此驱动取它作为系统快照里的最后提交值 `[推断]`。二者是否总相等未上板验证；不等时可能蓝屏 `0x119`。
- 受害组 = 在退役表或保留表里有项的组。退役表里的项是系统硬件队列里的包，必在区间内；保留的项是中途抢占切下的包，板上每次挂死时肇事包都停在保留表里，系统却仍调了 `ResetEngine`，说明系统没把它当成已抢占，因此也按未完成处理。
- 组按“弱指针 + 组编号”认，在 `Eng->WddmGroups` 里找到才解引用，避免组已释放或地址复用。
- 快照有两张定长表：退役表项加保留项、硬件调度未完成项共 `RKG_ER_ENTRY_CAP`，在册组 `RKG_ER_LIVE_CAP`。越界时回 `RKG_ER_FAIL_SNAPSHOT`；少终止一个组比多回一次失败代价大。

### 并发与加锁

- `RkgErPlan` 是纯函数：不持锁、不访问寄存器、不解引用指针，只读快照。
- 快照在 `SchedLock` 与 `RetireLock` 下取：先 `SchedLock`，再 `RetireLock`，取完立即放自旋锁。
- 失败条件的日志由 `driver/engreset.c` 的 `RkgErFailLog` 统一写：每个条件第一次写 `W`，之后写 `D` 并带次数。重复的条件不会刷屏。

### 挂起等待的收尾判定

- `RkgErSuspendPlan` 决定一笔挂起请求每轮怎么推进：有 CS 致命错误或故障就按致命错误终止这个 CSG，不判引擎死；确认了就离槽；没确认、没故障、没到上限时继续等；到上限升级为终止这个 CSG；整卡 TDR 在进行或引擎已判死时交给复位。条件与日志见[抢占的设计 › 挂起等待与 CS 致命错误](../../scheduling/preemption/design.md#8.%20挂起等待与%20CS%20致命错误)。
- `RkgErDeferVerdict` 与 `RkgErDeferSuspendTakes` 是测试钩子的推迟判定：设定后只押住下一个 CS 致命错误一次，到期或被挂起检查收走即结束。

## KMD-RCV-ENG-RUN 复位的执行

### 触发条件

- 软件调度：`DxgkDdiResetEngine`（`RkgDxgkResetEngine`）计数后按节点分派：节点表里有单元的视频节点交 `RkgErResetVideoNode`，其余调 `RkgEngineResetRun`。
- 硬件调度：`DxgkDdiResetHwEngine`（`RkgDxgkResetHwEngine`）核节点与开关后调同一段，再对受害组的硬件上下文调 `DxgkCbInvalidateHwContext`；`DxgkDdiResumeHwEngine` 负责恢复。

### 流程

1. 计数 DDI 与取入参；开关关时记日志、返回失败，到此为止。
2. 不拿锁先查：见上节第 1 步的五个条件。任一不满足就返回失败。
3. 进临界区，拿 `HwGate` 独占。调度线程的硬件段、中途抢占与绑槽都拿 `HwGate` 共享，此后都停在门外。
4. 拿锁后再查一次状态、硬件可用、未判死、无进行中的 TDR，然后 PING 固件一次（`GpuIfacePing`，100 ms）；不应答就返回失败。
5. 拿 `SchedLock`，再在 `RetireLock` 下取快照（见上节）。快照越界时放锁返回失败。
6. 再调一次 `RkgErPlan`。返回失败时按原因写一行（对象、字段、取值），放锁返回失败。
7. 回 `RKG_ER_OK` 时调 `RkgSchedTerminateVictimsLocked` 终止受害组：
   - 在槽、ACTIVE 的组走 CSG 批量请求（`RKG_CSG_UPD_CTX`，与整卡复位、杀组同一份）：一次全部登记 `TERMINATE`，写一次 CSG 门铃寄存器，逐槽等 ack；收尾同整卡复位（`RkgGroupTermSyncLocked`、`RkgGroupTermPostLocked`）。
   - 任一槽 100 ms 不 ack：记一行 `E`，调 `RkgResetRequest(原因 2)` 置判死，放锁返回失败，由整卡复位收拾。
   - 全部 ack 后，逐组收残留事件与已完成作业、复位 CS 槽、解绑、置 DEAD、正在执行与待发的作业带错完成、丢掉保留项，并写逐组日志。
   - 调用前就已经 `DEAD` 或 `TERMINATED` 的组不重复收尾；本次刚 ack 的组仍要收尾（`RkgErVictimNeedsFinish`）。
   - 已挂起、不在槽上的受害组只做簿记。
8. 回 `RKG_ER_OK` 时调 `RkgRetireEngineReset`：在 `RetireLock` 下清空退役表，把驱动的最后完成值置为 `LastAbortedFenceId`，撤掉等待中与推迟中的抢占，清掉未取走的抢占请求，抢占代数加一。
9. 记 `LastResetReason = RKGPU_RESET_ENGINE`（9）。返回成功且收尾了至少一个受害组时单引擎复位次数加一（`RkgErCountsReset`）；`OK_NOTHING` 与收尾 0 组的不加。
10. 记一行 `I`：最后完成、最后提交、最后中止与计数；`OK_NOTHING` 或收尾 0 组时行尾注明“不变”。
11. 放 `SchedLock`、放 `HwGate`、出临界区，唤醒调度线程，回 `STATUS_SUCCESS`。`LastAbortedFenceId` 按第 6 步填。

- 硬件调度下多一步：对每个受害组按 `RkgHwqResetCtxPlan` 决定是否失效硬件上下文。没有硬件上下文的组只记一行 `I`；回调表里没有 `DxgkCbInvalidateHwContext` 时记一行 `E` 并返回失败。
- 每种失败各打一行，写明对象、字段与取值；同一条件只写第一次，之后写 `D` 级并带次数。

### 并发、锁与 IRQL

| 对方 | 怎样配合 |
|---|---|
| `SubmitCommand`、`PreemptCommand`、`BuildPagingBuffer`、`QueryEngineStatus` | 系统保证不与 `ResetEngine` 并发 |
| `CreateContext`、`DestroyContext` 等零级 DDI | 可能并发；组的建毁拿 `HwGate` 共享或 `SchedLock`，在第 3 步之后等 |
| 调度线程的硬件段（事件、完成扫描、超时、绑槽、推入） | 拿 `HwGate` 共享，被第 3 步挡住 |
| 调度线程的 `RkgRetireAdvance` | 不拿 `HwGate`，只拿 `RetireLock`；可能在复位前报出几个 fence。系统在快照后忽略该节点的中断，最后完成值也会被第 8 步覆盖 |
| 中途抢占 | 调度线程可能已取走抢占请求、正停在 `HwGate` 共享上。抢占请求带代数，获得锁后代数变了就丢掉请求，不再挂起组、不报 `DMA_PREEMPTED`；系统在复位成功后自己收尾这次抢占 |
| ISR 与 DPC | 仍然来；被终止组的 CSG 事件由调度线程下一轮收 |
| 整卡复位 | 第 2、4 步看 `Tdr.Active` 与 `READY`。整卡复位不会在 `ResetEngine` 进行中开始：系统先等它返回 |
| `ENGINE_CTL` 的入口（停、启引擎） | 拿 `CtlLock` 再拿 `HwGate` 独占，在第 3 步之后等。本 DDI 不拿 `CtlLock`，与两个 TDR DDI 同口径 |

- 锁序：`HwGate` 独占 → `SchedLock` → `RetireLock`，与现有层次一致。
- `RetireLock` 是自旋锁，锁内只改表与计数，不等 ack、不写日志文件。
- 等 ack 是忙等，在 `SchedLock` 内，与杀组同口径。
- 引擎状态全程保持 `READY`，不置 `RESETTING`：门由 `HwGate` 独占与抢占代数担当，复位只在一个 DDI 内。
- IRQL：PASSIVE。

### 复位路径的落盘时机

这一处由那次 3.3 s 停顿核到。写穿文件只有一个目的：开发板停止响应时文件里有最后一段日志。它的代价没有上界——等
`mFileMutex`（`KMUTEX`，无超时）再 `ZwWriteFile` 加刷盘，开发板实测一行约 5 ms，那次调度线程停的 3.3 s 就停在
落盘这一步。所以复位路径的规矩是：不在持锁时做它。

- 单引擎复位（本文第 1～11 步）不比别的路径更需要写穿：它不改引擎状态、不做硬件复位，日志留在环里由落盘线程写，
  因此不调 `GpuLogPersist`。
- 慢复位 `RkgResetRun`（`driver/reset.c`，`RkgResetRequest` 的原因 7）持 `CtlLock`：取锁**之前**写穿一次（此前的行都
  进文件），锁内只调 `GpuLogPersistAsync`（只置位落盘事件、不碰文件），放锁之后、复位结果已定时再写穿一次。
- 三种做法里选这一种的理由：写穿的目的（停止响应时文件里有最后一段）保留，而等 `CtlLock` 的一方（调度线程、
  `ENGINE_CTL`）不再被写穿拖住；锁内那一段（`reset: begin` 到复位结论）由落盘线程写，真停止响应时再由下一次开机
  按残留状态标记逐步写穿。另一种做法（持锁期间只置脏标记、完全不写）会把最后一段全押在落盘线程上，而它在开发板上
  还可能建不起来（`PsCreateSystemThread` 失败只留一行 `W`）。
- 主机单测 `slow-reset-persist-not-under-ctllock`（`test\kshim\test_kmd_sched_tdr.c`）核对锁内没有同步写穿：
  `Parameters\LiveLog` 置 1 之后，每次同步落盘都会试开写穿文件（`kmd_stub.c` 的 `ZwCreateFile` 桩记数），
  异步落盘只置位落盘事件、不试开。

## 何时返回失败

返回失败后系统走整卡复位，因此宁可多返回失败，不在状态不明时返回成功。

| 条件 | 理由 |
|---|---|
| 开关为 0 | 维持现状 |
| 引擎不在 `READY`，或 `Tdr.Active` 为 1 | 引擎已停、已 LOST 或正在整卡复位 |
| 引擎已判死（`Faulted`） | 原因 1～6 都表示固件或命令流不可信，见[故障检测](../fault-detection/README.md) |
| PING 100 ms 不应答 | 固件不应答 |
| 有分页包未完成（退役表或 `HeldPaging`） | 系统看到被丢的分页包会升级整卡 |
| 任一受害组 `TERMINATE` 不 ack | 固件不可信，按现有规则判死 |
| 快照或受害组表超过容量 | 状态异常；少终止一个组比多回一次失败代价大 |
| 连续 3 次"没有未完成包"而系统仍判超时（`RKG_ER_FAIL_STUCK`） | 系统等的东西不在驱动的表里；答成功就永远不会升级整卡复位，见下文开发板实测 |

上一次单引擎复位成功之后不久又挂起，不因间隔短返回失败。"复位后很快又挂、是整卡的问题"这一情形由上表的 PING 与 `TERMINATE` 两项查出；同一进程反复挂起由系统的每进程上限处理（`0x142`），见上文与整卡复位的对比表。

- 失败时已终止的组保持终止。整卡复位的 ②③ 对它们幂等。
- 没有未完成包的 `RKG_ER_OK_NOTHING` 必须返回成功：板上系统在一次 TDR 里连续调两次 `ResetEngine`、间隔 40～50 ms，第二次进来时已无未完成包。
- 这条"必须成功"只管一次 TDR 里的那两次：连续第 3 次之后（同期间没有新提交、没有终止过组）回 `RKG_ER_FAIL_STUCK`。开发板实测（批次 `20261213-0620`，驱动包 `30.26.1213.612`，`HwSch` 1）：`KMD-DIAG-DREP:counts` 的 `fresh` 一步重启设备之后，系统每约 3 秒调一次 `ResetEngine`、驱动每次都答 `nothing outstanding (fence 0)`（节点栅栏恒 0、8 条硬件队列的栅栏与驱动记账一致，只有无组队列的栅栏内存被系统推到比提交值大 136），整卡挂住约 80 分钟，其后 9 片全部超时，关机卡 10 分钟、开机 `bugcheck 0x9F` 子码 4（持 PnP 锁的线程等 300 秒）。答失败让系统升级整卡复位，是唯一能把设备真正重启、重新装载固件与启动 MCU 的路径。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `LastAbortedFenceId` 取最后提交值 | 不会让已执行的包被重提交；板上未完成的包只有 0 或 1 个，多判丢失的设备很少 | 取最老未完成包；取已上环的最新包 | `[推断]` |
| 只终止有未完成项的组 | 与系统判丢失的设备一一对应；空闲组仍然可用 | 清空全部在槽组 | 维护者决定 |
| 不设“节点未完成包数”上限 | 系统缺省 14；上限会让各进程的包串行，伤吞吐，换来的只是少判几个设备丢失 | `HwQueuePacketCap = 1` | `[SDK: d3dkmddi.h:2016]` |
| 不停 MCU、不重载固件 | 终止单个 CSG 不影响其他 CSG；固件不可信的情况一律返回失败 | 每次都走整卡的 ④～⑥ | 代码 |
| 有分页包就返回失败 | 系统看到被丢的分页包也会升级整卡，提前返回失败少一次无效的终止 | 仍然复位、等系统升级 | 维护者决定 |
| 全程在一个 DDI 内、不置 `RESETTING` | 系统不会在两次调用之间插别的步骤；`HwGate` 独占已挡住硬件访问 | 拆成两个 DDI 各做一部分 | 维护者决定 |
| 两次单引擎复位之间不设最小间隔 | 系统的 `TdrLimitCount` 只计整卡 TDR，单引擎超时不计入，另有每进程上限；设间隔会把间隔内的第二次挂起变成一次整卡 TDR，反而计入蓝屏计数，硬件调度下还丢掉主因归属（应用拿到 `device_reset`，DRED 没有节点）。整卡级的问题由复位核心的 PING 与 `TERMINATE` 应答查出。开发板实测：`d3d12probe -hang` 两个适配器背靠背，第二次挂起距第一次成功的单引擎复位 3847 ms、3813 ms、4060 ms（硬件调度）与 2985 ms（软件调度），按 5000 ms 的间隔拒绝时都升级为整卡复位 | 距上一次成功的单引擎复位不到 5000 ms 时返回失败、交整卡复位 | 开发板实测；[TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)的次数限制一行；维护者决定 |
| 开关缺省开 | 单引擎复位已在板上回归 0 失败；缺省开时不用每台板先写注册表，写 0 仍能回到整卡复位 | 一直缺省关 | 开发板实测 |
| 主因按复位前已置的 `Timedout`、`Fatal` 认，其余受害组按连带（整卡复位共用，`RkgErResetVerdict`） | 作业超时与单引擎复位路径会先置这些标记；按“有没有未完成作业”猜会把同一时刻仍有残余未完成的连带组当主因 | 逐个受害组按未完成作业判主因 | 代码 |
| 一次调用只处理一个节点 | 本驱动单节点，`ResetHwEngine` 也复用同一个执行体 | 按节点分别复位 | 代码 |
