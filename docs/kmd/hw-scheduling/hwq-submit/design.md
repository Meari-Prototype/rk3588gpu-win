# 硬件队列提交与进度栅栏的设计

本文件写硬件队列提交的三条路径（有组、系统上下文、GDI 空上下文）、进度栅栏的推进与上报、内核提交的栅栏记录，以及这些做法受的约束。

## 概述

硬件队列的一条提交从系统调 `SubmitCommandToHwQueue` 开始，到进度值写进栅栏；三条硬件队列的路随后报完成中断，内核提交那条由写栅栏记录收尾（起点是系统调 `SignalMonitoredFence`）。三条硬件队列的路共用同一个完成出口，差别只在作业由谁执行；判定按路径分（`RkgHwqSubmitPlan`、`RkgHwqSysSubmitPlanVa`、`RkgHwqFencePlan`）。

| 路径 | 执行体 | 执行内容 | 完成判定 |
|---|---|---|---|
| 有组队列 | 调度线程写环，固件执行 | 用户态的 CS 指令流 | 队列 seqno 越过作业的 seqno 时退役，写进度栅栏 |
| 系统上下文队列 | CPU | 私有数据里的分页命令表 | 执行完写进度栅栏 |
| GDI 空上下文队列 | CPU | 私有数据里的至多一条 blt/fill 记录 | 执行完写进度栅栏 |
| 内核提交（分页、GDI、Present blt） | CPU 执行分页记录 | 私有命令表末尾追加的写栅栏记录 | 执行到该记录时写值 |

- 有组队列的作业不进退役表。一次提交的完成由进度栅栏的 64 位值表示，系统按它判完成；原来按 `SubmissionFenceId` 报 `DMA_COMPLETED` 的链只用于软件调度的提交。
- 三条硬件队列的路（有组、系统上下文、GDI 空上下文）都先写值、后上报 `DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED`：系统醒来读栅栏新值。值已经到位时不写值，这一次完成照样上报。反过来先上报的话系统可能读到旧值再等一轮。
- 内核提交那条路只写值、不上报完成中断：执行到写栅栏记录时由 `driver/hwq.c` 的 `RkgHwqFenceRecExecute` 只写值；与硬件队列的完成路径用同一个写法（`RkgHwqFenceRaise`），比较交换、只增不减，读与写之间系统写入更大值时重读，不把栅栏写回小值。`DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED` 只由硬件队列与无组队列的完成路径发出（`RkgHwqProgressSignal`）。
- 值只前进。写之前读栅栏当前值，只有新值更大才写（`RkgHwqProgressAdvance`）。乱序或重复的完成不写值，硬件队列的这一次完成照样上报。

## KMD-HWS-SUB-STAGE 提交入队与作业交接

### 触发条件

当系统在有组队列上调用 `SubmitCommandToHwQueue`（IRQL 不高于 `DISPATCH`），或调度线程从待发表摘取作业，或拆队列要作废待发表上的作业时，进入这一节。

### 流程

1. 核适配器、入参、队列句柄与魔数，核队列属于这个适配器、归属上下文还在、有组的队列确实带着 CS 队列，四个 DDI 计数各加一。
2. `RkgHwqSubmitCheck` 依次核对 DMA 缓冲地址是否 64 字节对齐、长度是否为 8 的倍数且非 0、私有数据是否可读且字段合格、进度栅栏号是否非 0、栅栏 CPU 地址是否非空且 8 字节对齐。私有数据长度为 0 时不核字段；非 0 时至少 56 字节（`RKG_SUB_PRIV` 的头加一个子队列项），魔数 `'SKGR'`、版本 1、一个子队列项、`LatestFlush` 的保留位为 0。私有数据的 `Flags` 与命令流按来源分两档：
   - 用户态提交（`SubmitCommandToHwQueueCb`）：`Flags` 只许 0，`StreamAddr` 与 `StreamSize` 等于 DMA 入参。用户态的回调没有可置的提交标志，`D3DDDICB_SUBMITCOMMANDTOHWQUEUEFLAGS` 只有保留位 [SDK: um/d3dumddi.h:4136-4164]。
   - 内核写的呈现记录：`Flags` 是 `RKG_SUB_F_PRESENT_BLT`，入参 `Flags` 必须带 Present 一类的位（`Present`、`RedirectedPresent`、`Flip`、`FlipWithNoWait`，与普通提交路径分包用的同一组）[SDK: shared/d3dkmddi.h:4305-4336]，否则按 `RKG_HWQ_SUB_R_PRIV_PRESENT` 拒绝。运行时在硬件队列上呈现时先调 `DxgkDdiPresent`，再把这次 Present 写好的 DMA 缓冲与整块私有数据缓冲交给应用的硬件队列：回调 `SubmitPresentBltToHwQueue` 的私有数据"传给 DdiPresent"，进度栅栏号"在 GPU 上做完这次 Present Blt 时写" [SDK: um/d3dumddi.h:4201-4210]。私有数据缓冲的长度是建上下文时报的 `DmaBufferPrivateDataSize`（本驱动报 `sizeof(RKG_SUB_PRIV)` = 336），这一入参没有用户态与内核两段之分 [SDK: shared/d3dkmddi.h:5249-5261]。开发板实测：入参 `Flags.Value` 0x2（`Present`）、私有数据 336 字节、`'SKGR'` 版本 1、`Flags` 0x2、1 个子队列项、流 `800000011000`+32 与 DMA 入参一致、`LatestFlush` 0、进度栅栏号 1（参数块还在指令之后的布局）。命令流的规则：Present 把参数块放在 DMA 开头、指令区在后，`SignalMonitoredFence` 在指令区末尾追加写值指令并加长 `StreamSize`（[内核提交的栅栏](#KMD-HWS-SUB-KFEN%20内核提交的栅栏)），运行时按两次前移的总量提交 `DmaBufferSize`。由此，流必须 64 字节对齐、长度非 0 且是 8 的倍数、从 DMA 缓冲之内起，并且 `StreamAddr − DmaBufferVirtualAddress + StreamSize = DmaBufferSize`；流就在 DMA 开头时即"流与 DMA 入参一致"。
   - 判定放行时给出作业执行的范围：呈现记录是记录的流，用户态提交与没有私有数据的提交是 DMA 缓冲。
   - 其余 `Flags` 取值（`RKG_SUB_F_EMPTY_SYNC`、两位同置、未定义的位）都拒绝。

   不合格的返回 `STATUS_INVALID_PARAMETER`，日志写全对象、字段与取值。DDI 入口的其余失败（句柄无效、队列没有组、作业分配失败）同样回 `STATUS_INVALID_PARAMETER`（`RkgHwqSubmitReturn`），不回 `STATUS_NOT_IMPLEMENTED`。依据是 dxgkrnl.sys 与 dxgmms2.sys 10.0.26100.9444 的反汇编：
   - dxgkrnl 的包装函数 `ADAPTER_RENDER_DdiSubmitCommandToHwQueue` 认可 `STATUS_SUCCESS`、`STATUS_NOT_IMPLEMENTED` 与 `STATUS_INVALID_PARAMETER`，其余值记一条 triage 事件后原样交回。
   - dxgmms2 的 `SubmitRenderToHwQueue` 收到 `STATUS_NOT_IMPLEMENTED` 时什么都不做：这笔提交仍算交给了 GPU，进度栅栏没有人写，系统约 4 s 后判引擎超时，此后反复调 `ResetHwEngine`（开发板实测）。
   - 收到其余失败时调 `VidSchiMarkDeviceAsError`（原因 0x13）把提交所在的设备标成出错。其中的 `VidSchiRundownHardwareContext` 逐个硬件队列收尾：已经交给驱动的提交由 `VidSchiSimulateProgressFenceCompletion` 写进度栅栏并完成，之后到达的提交不再交给驱动、同样当场写栅栏。应用收到设备移除，引擎不判超时。

   收下的呈现记录与用户态提交经过同一条路径：作业执行 DMA 缓冲里的指令，排在这个应用队列此前的作业之后，完成时写运行时给的进度栅栏。
3. 从非分页池分配一个作业对象，填流地址、长度、cache flush id、进度值与该队列指针，再拿一次 `RKG_HWQ.SubLock` 挂进待发表。叫醒调度线程后返回成功。
4. 调度线程每轮在 `SchedLock` 下摘下待发表（摘取时只嵌套 `DevListLock` 与各队列的 `SubLock`，提交路径只拿后者，没有反序），按提交顺序挂进该队列的待发链。
5. 去向由 `RkgHwqSubmitRoute` 的两个条件决定：组还能收活（`RkgGroupCanAccept` 且没有冷丢失），且队列号还在组里。两个条件有一个不成立就当场作废；作废时进度栅栏仍然按序推进，否则系统一直等这个值。
   作废分两类（纯函数 `RkgHwqCancelClass`）：组带"待作废"标记——驱动把它杀掉之后（作业超时、挂起超时、固件进展计时器、命令流致命错误等）、到系统作废它的硬件上下文为止——的到达提交单独一类，日志写 `dropped: … waits for the OS to invalidate its hw context`（前 8 次 `W`、之后每 64 次 `D`，单独计数），提交照旧带错退役，进度栅栏并进杀组时的暂扣、等作废结果（来源 `WAITCTX`，见[要作废硬件上下文的组的进度栅栏](#要作废硬件上下文的组的进度栅栏)）。系统作废该上下文之后不再向这台设备的提交（`VidSchMarkDeviceAsError` 的收尾，见第 2 步），这一类随之绝迹。不带标记的是现行一类（`dropped: group can accept …`）。被杀组等作废的链路见[故障检测 › 驱动杀组之后的上报](../../recovery/fault-detection/design.md#34-驱动杀组之后的上报)。开发板实测（改动前的现场）：组 4185 被杀之后 75 秒里约 3480 笔提交被当场写栅栏丢弃，系统没有再判超时、也没有作废，应用一直拿不到设备移除；现在杀组另报 `GPU_ENGINE_TIMEOUT`，系统随后调 `ResetHwEngine` 作废。
6. 能收活的作业挂进待发链，之后写环、写队列门铃寄存器、判超时都经现有路径；写环前的环空间判定与软件调度相同，见下文[写环与环满](#写环与环满)。作业的 `SubmissionFenceId` 填进度值的低 32 位，只用于日志。
7. 引擎已挂起或判死时，待发表原样留着，恢复后调度线程再摘。拆队列或拆上下文前，`RkgHwqDrainQueue` 把待发表上的提交全部作废并计数。

### 写环与环满

有组队列的作业与软件调度的作业由同一个函数写环（`driver/submit.c` 的 `RkgQueuePushLocked`），读同一个取出点，按同一个判定决定写环还是留在待发链上（`driver/hwq_calc.c` 的 `RkgHwqRingPlan`）。

1. 取出点：固件写在该 CS 队列接口页 `+0x1000` 处的 `output.extract`（64 位单调字节偏移）。它是 CS 正在执行的指令位置，固件在执行作业的过程中前移它，不只停在作业边界：开发板实测的取值有 `0x8`、`0x28`、`0x30`、`0x48`、`0x88`、`0xA8`、`0x630`、`0xF88`，都落在作业中间（作业内 `0x28` 是 `CALL`，`0x48` 是 `SYNC_ADD64`）。驱动每写一个作业之前读一次；接口页是不经缓存的映射，读之前有内存屏障。读到的值只会落后于固件的实际进度，按它计算的占用只会偏大。
2. 作业起点：插入点（`RKG_QUEUE.Insert`）建队列时为 0，每写一个作业加 128 字节（`JS_JOB_BYTES`，16 条指令），空流标记不移动插入点，因此每个作业的起点都是 128 的倍数。取出点所在作业的起点等于取出点向下取整到 128 的倍数（`RkgHwqRingJobStart`）。写环时插入点按环长取模（`driver/jobseq.c` 的 `JsRingWrite`），写到环尾就从环头接着写，与 panthor 的 `copy_instrs_to_ringbuf` 分两段拷贝的结果相同 [参考: linux/panthor/panthor_sched.c:3148-3173]。环长是 4 KiB～64 KiB 的 2 的幂，作业不会跨过环尾。
3. 规则：写入这个作业之后，"插入点 − 取出点所在作业的起点"必须严格小于环长；否则作业留在待发链上（`RKG_HWQ_RING_FULL`），同一队列后面的作业也不越过它。完成中断与每轮的完成扫描叫醒调度线程后再判，取出点前进之后，待发链上的作业按提交顺序依次写入。因此环上同时最多有"环长 ÷ 128 − 1"个作业（含取出点所在的那个）：4 KiB 环 31 个，64 KiB 环 511 个。
4. 约束：按取整换算作业起点，前提是每个作业正好 128 字节、起点都是 128 的倍数。插入点不是 128 的倍数时这个前提已不成立，判定给出 `RKG_HWQ_RING_BAD_ALIGN`，作业不写环。作业长度改为可变时，作业起点要改为取未完成表里覆盖取出点的那个作业的 `RingStart`（与 CS 故障定位用同一条判定 `JsJobCoversExtract`），不能再取整。其余三种输入也不应出现：取出点大于插入点、插入点 − 取出点已超过环长、环长不是 2 的幂；判定各给原因，作业同样不写环。
5. 软件调度的作业用同一条规则。只有"插入点 − 作业起点"大于"环长 − 2 个作业"时，它与旧判定（`JsRingSpace` 的剩余空间不小于作业长度就写）结果不同：新规则排队，旧判定写。开发板实测：软件调度下 8 个上下文各提交 64 个作业，没有 `CS_FATAL`，环也没有积到这个程度。
6. 依据（开发板实测，硬件调度打开，4 KiB 环、每作业 128 字节，8 个上下文各连续提交 32 个或 64 个作业；固件为接口版本 `v1.5.0` 的 `mali_csffw.bin`，build info 见 [Mali-G610 板上实测值](../../../external/mali-g610/board.md#固件与共享段)（`EXT-MALI-BRD`））：
   - 固件优先级低的几个组在其余组忙时一个作业都没有执行，取出点停在 0。插入点到 0xF80（31 个作业）时没有异常；第 32 个作业写到 `[0xF80, 0x1000)` 之后，该 CS 报 `CS_FATAL` 异常 0x40，即 `CS_CONFIG_FAULT` [参考: linux/panthor/panthor_device.h:436]。
   - 只要求"插入点 − 取出点严格小于环长"时仍报同一异常。内核日志里排队行记下的插入点与取出点，以及该组随后是否出错：

     | 插入点 | 取出点 | 插入点 − 取出点 | 插入点 − 作业起点 | 行数 | 该组随后 |
     |---|---|---|---|---|---|
     | `0x1080` | `0xA8` | 4056 | 4096 | 2 | 报 0x40 |
     | `0x1400` | `0x428` | 4056 | 4096 | 1 | 报 0x40 |
     | `0x1380` | `0x3A8` | 4056 | 4096 | 1 | 报 0x40 |
     | `0x1000` | `0x28` | 4056 | 4096 | 1 | 报 0x40 |
     | `0x1000` | `0x8` | 4088 | 4096 | 1 | 报 0x40 |
     | `0x1F80` | `0xF88` | 4088 | 4096 | 1 | 报 0x40 |
     | `0x1080` | `0x88` | 4088 | 4096 | 2 | 报 0x40 |
     | `0x1000` | `0x30` | 4048 | 4096 | 1 | 报 0x40 |
     | `0x1600` | `0x630` | 4048 | 4096 | 1 | 报 0x40 |
     | `0x1000` | `0x48` | 4024 | 4096 | 1 | 没有出错 |
     | `0xF80` | `0` | 3968 | 3968 | 6 | 没有出错，作业继续推进 |
     | `0x1F80` | `0x1000` | 3968 | 3968 | 1 | 没有出错 |

   - 规律：有排队行的 11 次异常之前，"插入点 − 作业起点"都等于环长；等于环长减 1 个作业的 7 行之后都没有出错。即固件把取出点所在的整个作业计入占用。另有 9 次异常之前没有排队行，写环时的取出点没有记录；其中两组写了 `[0xF80, 0x1000)` 后出错、计数器为 0，取出点在第 1 个作业中间。
   - 出错前后环基址、环长与插入点的对齐都没有变化。
7. 固件内部的判定条件未查到原文：panthor 与 Arm 的 kbase 只给出异常名 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/csf/mali_kbase_csf_registers.h:820]。上表也可以解释为"固件把取出点所在的 64 字节缓存行整行计入占用"（环里的指令按缓存行取指）：这样连 `0x1000`/`0x48` 那一行也对得上（0x1000 − 0x40 = 0xFC0） `[推断]`。作业按 128 字节对齐，作业起点不晚于缓存行起点，按作业起点算的占用不小于按缓存行算的；因此本判定在两种解释下都不会写出让固件出错的状态，代价是取出点在作业后半段时少放一个作业。
8. panthor 写环时不读取出点判环空间，而交给 drm_sched 按额度记账：额度上限是环长 ÷ 8（指令条数），每个作业的额度是它的指令条数 [参考: linux/panthor/panthor_sched.c:3300-3309]、[参考: linux/panthor/panthor_sched.c:3506-3511]。按这个上限，4 KiB 环同样能容纳 32 个不带性能计数的作业。额度何时归还、额度正好用完时是否放行，由 drm_sched 决定；工作区里没有 drm_sched 的源码，这两点未核对。
9. 日志（硬件队列的作业以 `hwq: progress fence <进度值>` 开头，软件调度的作业以 `sched: fence <提交 fence>` 开头）：
   - 作业因环空间不足留在待发链上：`… on group <u> CSG <l> CS <u> stays queued: insert <llx> extract <llx>, the job holding the extract starts at <llx>; insert - job start = <llu> of <u> ring bytes (insert - extract = <llu>), …(ring full #<n>)`。每个作业只写一次，两种作业各自计数，前 32 次 `I`，之后 `D`。
   - 写环后环已到上限（按同一判定已容不下下一个作业）：`… -> group <u> CSG <l> CS <u> fills the ring to its limit: insert <llx> extract <llx>, the job holding the extract starts at <llx>; insert - job start = <llu> of <u> ring bytes, …(ring limit #<n>)`。两种作业合计，前 32 次 `I`，之后 `D`。出现 `CS_FATAL` 而没有排队行时，按该队列出错前最后一行核对写环时的插入点与取出点。
   - 输入不合格：`… on group <u> CSG <l> CS <u> not written to the ring: ring size <u>, insert <llx>, extract <llx>, job <u> bytes: <原因> (ring check #<n> for this reason)`。每种原因第一次 `W`，之后每 64 次一行 `D`。

### 并发与加锁

- IRQL：DDI 允许到 `DISPATCH`，因此这条路径不等待、不拿 `KMUTEX` 或 `ERESOURCE`、不分配分页内存；作业对象来自非分页池，缓冲区指针是系统在调用期间给的。
- 锁：`RKG_HWQ.SubLock`（自旋锁）只保护这一条待发表。调度线程在 `SchedLock` 下摘取，嵌套顺序是 `SchedLock` → `DevListLock` → `SubLock`，提交路径只拿 `SubLock`，构不成反序。
- 叫醒调度线程的 `RkgEngineWake` 只拿自旋锁并置事件。

## KMD-HWS-SUB-SYS 无组队列的执行

### 触发条件

当系统在系统上下文或 GDI 空上下文的队列上调用 `SubmitCommandToHwQueue`，或调度线程执行这些队列上暂存的提交时，进入这一节。

### 流程

1. 入参只核进度栅栏：写地址二选一（提交给的、驱动建的映射；建队列给的是只读映射，不参与，见[进度栅栏的内核映射](../hw-queues/design.md#KMD-HWS-HWQ-MAP%20进度栅栏的内核映射)）、非空且 8 字节对齐、栅栏号非 0。DMA 地址与长度沿用分页包的做法，不要求 64 字节对齐；长度不是 8 的倍数时按记录条数向下取整，长度 0 就是没有记录。
2. 私有数据是分页命令表，不是 `RKG_SUB_PRIV`，因此不按它核对字段。`PASSIVE` 时当场执行；更高 IRQL 时把命令表拷进非分页内存（上限 64 KiB）、挂进该队列的待发表并叫醒调度线程，由调度线程在 `PASSIVE` 执行。超过上限拒绝并写出长度与上限，避免在 `DISPATCH` 下按任意长度分配。开发板实测：系统的分页包与 GDI 记录都从更高 IRQL 送来，两类提交都写成 `copied … staged`。
3. 系统上下文的执行规则与分页包相同：记录条数是 `DmaBufferSize / 8`，记录头 64 字节，步进 `RKG_PAGING_REC_BYTES`，累计不超过 `DmaBufferPrivateDataSize`；每条调 `RkgPagingExecute`，失败只写日志并继续。
4. GDI 空上下文只执行至多一条 blt/fill 记录与随后的写栅栏记录。执行端只有一份：`driver/hwq_exec.c` 的 `RkgHwqExecGdiRecord`，GDI 队列与没有硬件调度时的空上下文提交（`RkgSubmitNull`）都调它，都在 `PagingLock` 下。私有数据头 4 字节是 `'DBLT'`、长度装得下记录、记录大小对得上时，才考虑执行；判定是纯函数 `RkgHwqGdiRecordPlan`，分"执行""长度不足""Size 不符""无操作"四档，两种不执行的原因按本文件的计数 `RkgHwqGdiRecSkipObs` 限频（前 16 次逐条、之后每 256 次一条）写出原因、`PrivBytes`、`Size` 与记录长度 336。"执行"一档先把整条记录拷到栈上，与 `DxgkDdiPresent` 登记的记录逐字节比对（`RkgHwqGdiRecClaim`，规则见下文"`'DBLT'` 记录的登记"）：有相同的登记才用 `RkgDispBltExecute`（经 `RKG_CORE_HOOKS.DispBltExec` 调 `driver/dispout_blt.c` 的 `RkgDispBltExecute`）执行这份拷贝，否则不执行，写一行 `W`（来源、来源对象、提交号与记录的 `Kind`、`OpCount`、`SrcVa`、`DstVa`、`DstPa`、`hKmdProcess`、目的宽高与行距），只写第一次，之后计数。执行与否都清 magic，免得同一条记录在下一次提交里再来。随后从记录之后（没有 `'DBLT'` 记录时从头）执行 `SignalMonitoredFence` 写下的写栅栏记录，交写栅栏的执行端 `RkgHwqFenceRecExecute`（只按登记的地址与值写，见[内核提交的栅栏](#KMD-HWS-SUB-KFEN%20内核提交的栅栏)），执行后把记录的 `Op` 清成 NOP。读写私有数据套 `__try`：`SubmitCommandToHwQueue` 的私有数据是不是内核副本，头文件与文档都没有写明 `[SDK: shared/d3dkmddi.h:5255-5257]`。**GDI 队列绝不执行分页命令表**：GDI 进程的地址空间不属于分页进程，执行错了就是拿别的进程的页表写显存。
5. 执行完把这一笔的进度值按"只前进"写到生效地址，再上报完成中断；值已经到位时不写也上报（见[进度栅栏与故障上报](#KMD-HWS-SUB-FENCE%20进度栅栏与故障上报)第 1 步）。内联执行先执行该队列上更早排队的提交，因此同一队列的完成顺序与提交顺序一致。
6. 执行完那一处把 `RKG_HWQ.LastExecutedValue` 抬到这一笔的进度值（`RkgHwqRaise64` 的比较交换，只增不减），收下暂存的提交时不动；提交路径另把本笔生效的栅栏写地址记进 `RKG_HWQ.LastFenceCpuVa`（系统上下文分页队列建队列不给栅栏，地址随每笔提交来）。两个值只供 `ResetHwEngine` 的栅栏现场表写出。整卡 TDR 的清理期里这些提交照常执行；复位窗口里"复位之前已暂存、系统已替它写完栅栏"的提交除外——那一档丢弃、不执行分页记录（`RkgHwqSysStalePlan` 判定），见[上下文挂起恢复与引擎复位 › 整卡复位的清理期](../suspend-reset/design.md#整卡复位的清理期)。
7. 拆队列、拆上下文或设备拆除时，未执行的提交按序推进度栅栏后释放；不执行记录，系统也不会一直等这个值。

### 并发与加锁

- IRQL：DDI 入口可能是 `DISPATCH`；执行一律在 `PASSIVE`（`PagingLock` 与 `HwGate` 都是 `KMUTEX`）。
- `SysRunLock`（`KMUTEX`）串行化无组队列的执行与拆除。锁序是 `SysRunLock` → `PagingLock` → `HwGate` → `SchedLock` → `DevListLock`；调度线程在放掉 `HwGate` 与 `SchedLock` 之后才调执行函数，避免与 `PagingLock` 反序。
- 无组队列没有 `RKG_QUEUE`，作业不建组引用、不进退役表；调度线程的常规摘取只处理有组队列，无组队列由 `RkgHwqRunSystemSubmits` 在 `PASSIVE` 单独处理。

### `'DBLT'` 记录的登记

- 记录里有内核对象指针（`hKmdProcess`）、两个 GPU 地址与表面尺寸，`RkgDispBltExecute` 按它们走页表、映射物理页再写。私有数据在 `DxgkDdiPresent` 与执行之间经过系统转交，驱动无法证明执行时读到的就是自己写的那一条。因此执行端只执行驱动登记过的记录。
- 登记：`DxgkDdiPresent` 在空上下文上调 `RkgDispBltPresent`（`driver/dispout_blt.c`），它在栈上写好、核完整条 336 字节的记录，拷进私有数据开头之后，当场把栈上这一份登记进驱动自己的表（经 `driver/host_gdi.h` 的 `RkgGpuGdiRecRegister` 转调 `driver/hwq.c` 的 `RkgHwqGdiRecRegister`），不从私有数据读回。表是全驱动一张 64 格的环，每格记下所属设备与"未执行"标志；满了覆盖最旧的一格，覆盖了未执行的登记时写一行 `W`，那条旧记录之后到达会被拒绝。
- 认领：执行端拷出的记录与同一设备的未执行登记逐字节比对（纯函数 `RkgHwqGdiSealClaim`）。有相同的才执行，并把那一格放掉，一条登记只执行一次；执行的是栈上的拷贝，比对之后不再读私有数据。
- 表由一把静态零值的 `EX_SPIN_LOCK` 保护，锁内只做拷贝与比较。

## KMD-HWS-SUB-FENCE 进度栅栏与故障上报

### 触发条件

当有组队列的作业退役或被作废、无组队列的一笔提交执行完，或调度线程处理页错误、看门狗判超时时，进入这一节。系统调 `ResetHwEngine` 成功返回到调 `ResumeHwEngine` 之间，这些上报经[引擎复位窗口里的上报](#引擎复位窗口里的上报)的门控。

### 流程

1. 写值与上报（`RkgHwqProgressSignal`，驱动写进度栅栏的唯一函数；写值一步是 `RkgHwqFenceRaise`，写栅栏记录的执行端用同一个）：比较交换、只增不减——读栅栏当前值，新值更大时以读到的值为比较值交换，交换失败（读与写之间系统写入了更大的值）就重读再判，不把栅栏写回小值（循环在 `driver/hwq_calc.c` 的 `RkgHwqFenceRaiseWith`，读与交换经回调，主机单测以回调模拟系统在读与交换之间写入）；再上报 `MONITORED_FENCE_SIGNALED`（节点 0、引擎 0）。值已经到位时（重复、乱序的完成，或别处已经推进过）不写值，这一次完成照样上报：系统等的是完成通知，通知少一次它就不再送下一笔分页包，整卡复位的两个 DDI 之间会停住。依据与开发板实测见[上下文挂起恢复与引擎复位](../suspend-reset/design.md#整卡复位的清理期)。写值与不写值两个计数在各自的分支里加一（日志里的 `signal #n`、`skip #n`）；上报计数在 `RkgHwqProgressSignal` 调的上报例程 `RkgHwqSignalReport` 里加一（`report #n`），两个分支都经过它。八字节对齐在提交时核过。
2. 写值时只访问系统提供的栅栏内存，不访问 `RKG_HWQ`：组终止那条路可能在拆队列之后才退完作业，那时队列对象已经释放。
   作业带错退役（组被终止、提交到达时组已不能收活）时写的那一行按栅栏地址限次（纯函数 `RkgHwqFailLogNote`，表 8 格，满了按轮转顶掉最旧的一格）：每个地址只写第一条 `W hwq: progress fence at <地址>: <值> written (was <值>) after the job failed (<状态>); … later writes to this fence after failed jobs are only counted`，之后只计数，计数每到 256 的倍数写一行 `D … <n> writes for failed jobs so far …`；拆队列时清掉该地址的格，多于一次时写一行 `I … <n> writes for failed jobs in total until the hw queue was destroyed`。提交各自带栅栏写地址，同一队列的提交可能写到不止一个地址，每个地址各有一条全行。开发板实测（改动前）：系统直接调 `ResetHwEngine` 终止组 4114 之后，它的一条硬件队列的提交写到两个栅栏地址，60 秒里共写了 4019 行 `after the job failed`（3479 与 540 行）。
3. 页错误归属在杀组之前取（`RkgHwqFaultPlanFor`）。肇事作业由 `RkgSchedFaultCulpritLocked` 定，与 panthor 按取出点定位作业相同 [参考: linux/panthor/panthor_sched.c:1521-1555]：先收本次要杀的"在槽 `ACTIVE`"组的 CS 事件，每个队列取 `CS_FAULT` 已标错的作业，没有时取覆盖该 CS 当前取出点的作业，再没有时取在飞表头；队列之间按 `RkgFaultCulpritPick` 挑（依据靠前的优先，同一依据取候选顺序的前一项；硬件队列的进度值属于各自的队列，不比大小）。挑中的作业带着建队列时系统给的运行时队列句柄才算硬件队列的作业，取它的进度值与句柄；否则取第一组匹配的运行时硬件上下文句柄（来源的优先级在纯函数 `RkgHwqFaultAttribute`）。两样存进现场，之后才杀组，上报只按现场填载荷。详见[页错误处理 › 肇事作业与终止任务组](../../recovery/page-faults/design.md#3.%20肇事作业与终止任务组)。
4. 已声明硬件调度时页错误报 `HWQUEUE_PAGE_FAULTED`：找到肇事作业时 `FaultedFenceId` 是进度栅栏号（64 位）、`FaultedHwQueue` 是运行时队列句柄；没有肇事作业时置 `DXGK_PAGE_FAULT_FENCE_INVALID` 与 `DXGK_PAGE_FAULT_HW_CONTEXT_VALID`，联合体里放组的硬件上下文。归不到任何对象时不发通知，记一行 `D hwq: page fault attribution:`（带槽数、匹配到的组数、候选数与肇事作业的取出依据）、逐槽的 `D`（有组的槽各一行：组、状态、队列数、组的 VM 号；是本 VM 的组再逐队列给未完成表头，取值为"没有队列对象/表为空/表头的进度值与运行时队列句柄"三种之一）与一行 `W hwq:`——系统在硬件调度下遇到这种载荷没有可归属的目标，以 `0x119` 子类型 `0xD` 终止系统。字段与标志位见[页错误处理 › 硬件队列的载荷](../../recovery/page-faults/reference.md#1.1%20硬件队列的载荷)。
5. 看门狗超时由 `RkgHwqTimeoutPlan` 判定：只在已声明硬件调度、引擎从"没判死"变成"已判死"、且原因是固件 ping 超时（原因 1）时报 `GPU_ENGINE_TIMEOUT`。原因 2～6 由系统的 TDR 接手，调度线程留一行说明原因与两个状态。驱动杀组（作业超时、挂起超时、固件进展计时器、命令流致命错误等，各原因的规则在 `RkgKillReportPlan`）在硬件调度下按 `RkgHwqJobTimeoutPlan` 判定：组带硬件上下文、组不带标记时置"待作废"标记并报一次 `GPU_ENGINE_TIMEOUT`，让系统走 `ResetHwEngine` 作废被杀组的硬件上下文、应用收到设备移除；杀组函数持 `SchedLock`，上报在放锁之后补。链路的依据与开发板实测见[故障检测 › 驱动杀组之后的上报](../../recovery/fault-detection/design.md#34-驱动杀组之后的上报)。
6. 报 `GPU_ENGINE_TIMEOUT` 之后系统会调 `ResetHwEngine`，复位步骤见[上下文挂起恢复与引擎复位](../suspend-reset/README.md)。

### 并发与加锁

- 调用点在调度线程（`PASSIVE`）。写值那次持 `SchedLock`（在作业退役路径上），上报经 `RkgNotifyInterrupt` 的同步例程，与 ISR 互斥。
- 页错误与超时的上报不持 `SchedLock`：现场已在杀组前采集完，载荷只用现场。
- 系统也写这块内存：提交被拒或上下文被作废后，`VidSchiRundownHardwareContext` 用 `VidSchiSimulateProgressFenceCompletion` 替已交出的提交写进度栅栏（反汇编结论）。所以写函数用比较交换，不用无条件写。

### 引擎复位窗口里的上报

复位窗口指系统对一个节点调 `DxgkDdiResetHwEngine` 成功返回之后、调 `DxgkDdiResumeHwEngine` 之前的这段时间。窗口里该节点的完成类中断一律不报给系统：栅栏的内存值照常写，中断压到 `ResumeHwEngine` 进入时补报。

**系统的规则**

- WDK 的约定："The engine isn't considered resumed yet after DxgkDdiResetHwEngine is called … The OS needs to re-enable interrupts from this engine and synchronize its state with the reset GPU engine. After that, the OS will enable interrupts and call DxgkDdiResumeHwEngine" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resethwengine.md:67]、[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resumehwengine.md:64]。
- dxgmms2.sys 10.0.26100.9444 的 `VidSchiResetHwEngine`（反汇编结论）：调驱动的 `DxgkDdiResetHwEngine`，再调 `KeFlushQueuedDpcs`；驱动回成功时在锁内把该节点调度器对象的复位状态字置 2；接着 `TdrCollectDbgInfoStage2`、`TdrCompleteRecoveryContext`，然后清掉该节点在一张位图里的位、把状态字写回 0，最后调驱动的 `DxgkDdiResumeHwEngine`。驱动回失败时同样清位、写回 0，但不调 `ResumeHwEngine`，改走整卡复位。
- `VidSchDdiNotifyInterruptWorker`（同一版本，反汇编结论）按载荷的节点与引擎序找到调度器节点，读同一个状态字：
  - `DMA_COMPLETED`（1）、`DMA_PREEMPTED`（2）、`DMA_PAGE_FAULTED`（9）、`MONITORED_FENCE_SIGNALED`（11）、`NATIVE_FENCE_SIGNALED`（19）：状态 1 时静默丢弃，状态 2 时以 `0x119` 子类型 `0x10` 终止系统。这几类的判定还受工作函数的第三个入参控制，入参为 0 时不判状态 2：驱动经 `DxgkCbNotifyInterrupt` 上报时（`VidSchDdiNotifyInterrupt`）入参为 1，系统自己合成通知时（`VidSchiCallNotifyInterruptAtISR`）为 0，因此驱动的上报一律受判定。
  - `HWQUEUE_PAGE_FAULTED`（12）、`SUSPEND_CONTEXT_COMPLETED`（17）：工作函数里不判，交 ISR 处理函数 `VidSchiProcessIsrHwQueuePageFaulted`、`VidSchiProcessIsrSuspendContextCompleted`；两者各自查下一条的位图与同一个状态字，判法与完成类相同：位为 1 或状态 1 时静默丢弃，状态 2 时以 `0x119` 子类型 `0x10` 终止系统。
  - `SCHEDULING_LOG_INTERRUPT`（15）、`GPU_ENGINE_TIMEOUT`（16）：处理函数 `VidSchiProcessIsrSchedulingLogFull`、`VidSchiProcessIsrGpuEngineTimeout` 不读状态字与位图。
  - 完成类与 12、17 另查一张按节点的位图（`RTL_BITMAP`），该节点的位为 1 时静默丢弃。`ResetHwEngine` 返回之后用 `RtlClearBitEx` 清的就是这张位图里该节点的位；整卡复位判定恢复时 `VidSchiReportHwHang` 用 `RtlClearAllBitsEx` 清空整张位图。经 `RtlSetBitEx` 置这张位图的调用只在 `VidSchEscape` 里，其它写法没有逐条查；DDI 执行期间的完成类上报是否被静默丢弃，未查明 `[推断]`。
- 整卡复位不置状态 2：状态字只在 `VidSchiResetHwEngine` 的成功一支置 2。升级为整卡复位时，`VidSchiReportHwHang` 在 dxgkrnl 调 `DxgkDdiResetFromTimeout` 之前经 `VidSchiCompleteAllPendingCommand` 了结在途工作：已交出的包替它们写进度栅栏、按完成处理，在途的挂起请求按完成了结。系统的规则全文见 [TDR 与引擎复位 › 硬件调度下的复位窗口与整卡收尾](../../../external/dxgkrnl/tdr.md#硬件调度下的复位窗口与整卡收尾)。
- 开发板实测（硬件调度打开，引擎超时注入）：系统调 `ResetHwEngine`，驱动在 DDI 内自行复位、返回成功；调度线程随即执行暂存的系统上下文分页提交（进度值 4294970219～4294970221），给节点 0 报 `MONITORED_FENCE_SIGNALED`（这一笔的进度值 4294970220，上一笔 4294970219，该队列已提交的最大值 4294970221），系统以 `0x119` 子类型 `0x10` 终止。上报的值单调、不超过已提交的最大值，也属于系统上下文的分页队列；违规的只是上报的时机。

**门控**

1. 所有中断上报都经 `driver/report.c` 的 `RkgNotifyInterruptValue`（`RkgNotifyInterrupt` 是它不带值的形式）进同步例程，同步例程先调 `driver/hwq.c` 的 `RkgHwqWinGateSync`，判为上报才调 `DxgkCbNotifyInterrupt` 并排 DPC。门控只有这一处，调用点不另加判断。
2. `RkgHwqWinGateSync` 按类型从载荷取节点序与值（`DMA_COMPLETED` 取提交号，`DMA_PREEMPTED` 取抢占号，`DMA_PAGE_FAULTED` 与 `HWQUEUE_PAGE_FAULTED` 取肇事号；`MONITORED_FENCE_SIGNALED` 的载荷不带值，由 `RkgHwqProgressSignal` 把这一次写的进度值另行交来；`SUSPEND_CONTEXT_COMPLETED` 的载荷不带节点序，取节点 0），交纯函数 `RkgHwqWinPlan`（`driver/hwq_calc.c`）判定。判定次序：
   1. 载荷不属于有窗口的节点（显示中断等不带节点序的类型、节点序超出 4）→ 上报。
   2. 节点的窗口没开 → 上报。
   3. 完成类（1、2、9、11、19）→ 压住，累计进窗口：提交号与肇事号合成一个最大完成号（32 位回绕比较），抢占号记最后一次，进度值记最大值。
   4. `GPU_ENGINE_TIMEOUT` → 丢弃，不补报。依据是上面的 WDK 原文：系统在调 `ResumeHwEngine` 之前不允许这个引擎的中断。引擎刚复位完，此时若又判死，`ResumeHwEngine` 的判定（`RkgHwqResumePlan` 看判死标志）返回失败，系统整卡复位，超时不会丢失；补报反而让系统对刚复位的引擎再排一次复位。
   5. `SUSPEND_CONTEXT_COMPLETED`（17）与 `HWQUEUE_PAGE_FAULTED`（12）→ 压住，原因 `R_SYS_GATED`：系统对这两类同样判节点的位图与状态字（见上文），窗口里上报会以 `0x119` 子类型 `0x10` 终止系统。挂起完成的载荷不带节点序，`RkgHwqWinGateSync` 对它取节点 0（本驱动只有节点 0 是硬件调度节点，系统按上下文所属的节点判）；页错误的第一笔载荷由门控存下（`RkgHwqWinHoldFault`），其余笔只计数。
   6. 其余类型（15 等）→ 上报：`VidSchiProcessIsrSchedulingLogFull` 与 `VidSchiProcessIsrGpuEngineTimeout` 不读状态字与位图，只有它们与未知类型在窗口里上报不受系统检查。
3. 截下的上报回 `FALSE`，调用方按"没送出"处理：每节点上报器（`RkgReportCompleted` 等）不写回最后上报值。截下时写一行 `W hwq: node <n> <类型> value <值> held|dropped: <原因>`，同一原因只写第一次，之后只计数。
4. 开窗口：`RkgDxgkResetHwEngine` 在返回成功之前调 `RkgHwqWinOpenNode`，同时写一行 `I hwq: reset hw engine node <n>: completion reports of this node are held until ResumeHwEngine …`。返回失败时不开（系统改走整卡复位，不调 `ResumeHwEngine`）。
5. 关窗口与补报：`RkgDxgkResumeHwEngine` 一进入（只核过适配器与入参非空、DDI 计数之后，各项恢复判定之前）调 `RkgHwqWinResumeReplay`：纯函数 `RkgHwqWinResume` 拷出窗口并关闭（压住的页错误载荷随窗口一起取出）；有压住的上报时按"完成号 → 抢占 → 栅栏中断 → 硬件队列页错误 → 挂起完成"的次序各补报一次，节点 0 的前两种在 `RetireLock` 下调每节点上报器，上报器在锁内按最后上报值判单调（补报的号不超前时不送，例如单引擎复位已把节点 0 的最后完成值推进到最后提交值）。页错误先核肇事对象还在：运行时队列句柄不再是活队列、或硬件上下文已销毁时不报，写一行原因；还在时按存下的载荷重报一次（门控拿不到进程句柄，重报的那一行不带它）。挂起完成在 `HwGate` 共享与 `SchedLock` 下按 `driver/hwq.c` 的待补报表找组（`RkgHwqWinReplaySusp`），按 `RkgHwqWinSuspendReplayPlan` 重判后补报，组已不在册、已销毁、没有运行时句柄、句柄取错的不报并写一行原因。写一行 `W hwq: resume hw engine node <n>: reset window closed: held <总数> report(s) (…max fence <号>…max progress value <值>; suspend context <k>; hw queue page fault <k>), dropped <n> engine timeout(s); replayed: …`。窗口开着而没有压住的，写一行 `I … held 0 report(s) … nothing to replay`。
6. 被复位终止的组，它的作业与之后到达的提交带错退役时写的栅栏（`after the job failed` 一类）按时间分三段：
   - `ResetHwEngine` 执行期间：复位核心带错退役组里的作业。随后要被作废的受害组，栅栏暂扣到作废结果出来，作废失败或没有作废时在开窗口之前补写（见下节[要作废硬件上下文的组的进度栅栏](#要作废硬件上下文的组的进度栅栏)）；其余作业照写栅栏并上报。这时窗口处于关闭状态，上报经同步例程正常送出；系统在 DDI 执行期间对该节点的完成类上报静默丢弃（上文位图一条，`[推断]`），栅栏的内存值已写。开发板实测照写 2 笔，没有 `0x119`。
   - 窗口里：到达的写仍然写栅栏，中断按第 2 步压住，`ResumeHwEngine` 进入时补报。
   - 窗口之后：`ResetHwEngine` 已作废组的上下文，系统不再向它提交，这一类写不再出现。没作废时系统继续提交，每笔被当场作废、写栅栏并正常上报 `MONITORED_FENCE_SIGNALED`：开发板实测（改动前）4017 行，第一行在 `ResumeHwEngine` 之后 68 ms，没有 `0x119`。作废的条件见[上下文挂起恢复与引擎复位 › 作废用的上下文句柄](../suspend-reset/design.md#作废用的上下文句柄)。
7. 系统上下文的分页提交在窗口里仍在 CPU 上执行、仍写栅栏，只是完成中断被压住。分页记录只改页表与内存，不经过被复位的引擎；系统在窗口里读栅栏内存同步状态（WDK 原文的 "synchronize its state"），补报的中断让它在 `ResumeHwEngine` 之后再读一次。
8. 系统不调 `ResumeHwEngine` 时清窗口：窗口表是模块级的静态表，`ResumeHwEngine` 之外没有别处关窗口。`ResetHwEngine` 成功之后系统若改走整卡复位，或停设备、再启动设备，开着的窗口会一直压住该节点的完成类上报：整卡复位的清理期里分页栅栏的中断送不出去，系统等不到清理期结束就不调 `RestartFromTimeout`。三个入口关掉全部窗口（`driver/hwq.c` 的 `RkgHwqWinAbandonAll`，判定是纯函数 `RkgHwqWinAbandon`）：
   - `ResetFromTimeout` 返回之前（只在已声明硬件调度时）。放在返回之前而不是入口：它返回之后系统才开始清理期，清理期的分页栅栏中断必须送得出去 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:19-38]。所核版本的 dxgmms2 在 `ResetHwEngine` 成功之后总是先调 `ResumeHwEngine`，窗口在它的入口已关，整卡复位的路径也不置状态 2（见上文），这一处遇到开着的窗口的情况只作防御。
   - `StopDevice` 的入口与 `StartDevice` 的入口（在 `RkgDxgkStartDevice` 之前）。
   - 压住的上报丢弃，不补报，压住的页错误载荷一并清掉：升级为整卡复位之前，系统已经替已交出的包写好进度栅栏、按完成处理，并把在途的挂起请求按完成了结（上文"整卡复位不置状态 2"一条）；整卡复位之后 `RestartFromTimeout` 另把节点 0 的最后完成值推进到最后提交值并补报 `DMA_COMPLETED`。设备停止之后不再上报。
   - 每个开着的窗口写一行 `hwq: <入口>: reset window of node <n> was still open (no ResumeHwEngine): held <k> report(s) (dma … max fence …, preempt …, fence signal … max progress value …, suspend context …, hw queue page fault …), dropped <m> engine timeout(s): <原因>`：压住过上报的写 `W`（原因 `… closed, held reports discarded …`），开着而空的写 `I`；没开的窗口不写。整卡复位与设备启停不频繁，这一行不限次。
   - 之后系统若仍调 `ResumeHwEngine`，窗口已关，判为"窗口没开"，不会补报第二次。

**同步**

- 窗口表（每节点一份，`driver/hwq.c` 的 `RkgHwqWin`）只在 `DxgkCbSynchronizeExecution` 的同步例程里读写：门控在上报的同步例程里读，开与关各走一次同步例程（`RkgHwqWinSyncProc`）。同步例程在 DIRQL 持本适配器的中断锁，与 ISR、与其它同步例程互斥；"判定 → 上报"与"开窗口""关窗口"因此不交错。
- 中断没连上（或同步回调失败）时开关窗口直接改：那时上报也走不到同步例程，没有并发的读者。清窗口（第 8 步）用同一方式：`ResetFromTimeout` 与 `StopDevice` 的入口中断还连着，走同步例程（`RkgHwqWinAbandonSyncProc`）；`StartDevice` 的入口处中断未连接，直接改。
- ISR 与 DPC 不读窗口表：驱动的 ISR 不直接调 `DxgkCbNotifyInterrupt`，DPC 只调 `DxgkCbNotifyDpc`。
- 截下的日志在放掉中断锁之后写（`RkgHwqWinGateLog`），同步例程里不取锁、不写日志。

### 要作废硬件上下文的组的进度栅栏

组的硬件上下文随后要被作废时，组里带错退役的作业（`submit.c` 的 `RkgJobRetire`）不写进度栅栏，按队列记下应写的最大值，暂扣到作废结果出来：作废成功之后丢弃，由系统了结时写；作废失败或没有作废时补写。进度栅栏的写入表示"所跟踪的 DMA 缓冲到头了" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-dxgkarg_createhwqueue.md:77]，作废之前写就是向系统报完成；不在作废之前照写的理由与开发板读数见[设计选择](#设计选择)。暂扣有三个来源，记在 `RKG_GROUP.HwqHoldArm`（`RKG_HWQ_HOLD_SRC_*`，日志行首写出）：

| 来源 | 什么时候 | 置标记的地方 | 日志行首 |
|---|---|---|---|
| `RESET` | `ResetHwEngine` 的复位核心终止受害组，组带硬件上下文句柄、记进了作废用的受害表 | `group.c` 的 `RkgSchedTerminateVictimsLocked`，终止后处理前后 | `reset hw engine` |
| `KILL` | 驱动杀组（作业超时、挂起超时、固件进展计时器、命令流致命错误等）并判定报 `GPU_ENGINE_TIMEOUT`（`RKG_KILL_REPORT_INVALIDATE`），组刚置上"待作废"标记 | `group.c` 的 `RkgGroupKillExLocked`，从收残留完成到终止后处理 | `group killed by the driver` |
| `WAITCTX` | 带"待作废"标记的组在作废之前收到的提交，排空时带错退役（`RKG_HWQ_CANCEL_WAIT_CTX`） | `hwq_exec.c` 的 `RkgHwqDrainSubmitLocked`，每笔退役前后 | `submission to a group killed by the driver` |

系统作废上下文时先置设备出错，再了结已交出的包：`VidSchiMarkDeviceAsError` 置错之后，`VidSchiRundownHardwareContext` 对已交出的包 `VidSchiSimulateProgressFenceCompletion`（只增不减），最后 `VidSchiSignalRegisteredSyncObjects` 把同步对象置为恒有信号（dxgmms2 反汇编，见 [TDR 与引擎复位 › 硬件调度下的复位窗口与整卡收尾](../../../external/dxgkrnl/tdr.md#硬件调度下的复位窗口与整卡收尾)）。暂扣时这批提交只经系统的了结完成，完成在置错之后。

**流程**（判定是 `driver/hwq_calc.c` 的纯函数，表与日志在 `driver/hwq.c`）

1. 挂标记：收尾之前调 `RkgHwqHoldArmGroup`，按 `RkgHwqHoldArmPlan` 判定，次序：组会被作废（`RESET` 给"记进了受害表"，受害表满了没记进去的组不会被作废；`KILL`、`WAITCTX` 给"带待作废标记"）→ 组有硬件上下文句柄。成立时置 `RKG_GROUP.HwqHoldArm` 为来源，收尾之后恢复原值。标记只在 `SchedLock` 下、这一段收尾里有效。
2. 暂扣：`RkgJobRetire` 写栅栏之前调 `RkgHwqHoldJob`。组带标记时按 `RkgHwqHoldRetire` 判定，次序：作业失败（正常完成的作业照写）→ 队列号没拆（拆队列时 `DestroyHwQueue` 返回之前要写完全部作业的栅栏）→ 暂扣表里已有这条队列（并入：作业数加一，值取大，写地址取值最大那一笔的）→ 有空格（记新格，同时记下栅栏内存此刻的值）→ 表满（照写）。三个来源共用 `driver/hwq.c` 的模块级暂扣表，64 格，一格是一个组的一条队列，只在 `SchedLock` 下读写。`RKG_QUEUE.HwqLastDone` 照抬：驱动这一侧作业已了结。
3. 结算：`ResetHwEngine` 对受害表逐项调完作废回调之后、写汇总行之前调 `RkgHwqHoldSettle`，逐格按 `RkgHwqHoldSettlePlan` 判定，次序：这个组作废成功 → 丢弃（系统了结时自己写）；组不在册、队列号上不再是暂扣时那一条队列或已拆 → 不写（系统已回收栅栏）；本次没有这个组的作废结果而组仍带"待作废"标记（本次取受害表之后才被杀）→ 留在表里，等它的 `GPU_ENGINE_TIMEOUT` 带来的下一次 `ResetHwEngine`；其余补写（`RkgHwqProgressSignal`，带第一笔的错误码）。没有调回调（判定不作废、回调表里没有）、回调失败、本次没有该组的结果三种补写，原因分开记。复位核心返回失败、`ResetHwEngine` 提前返回时同样结算一次，复位核心的格按"没有作废结果"补写，杀组的格留着（系统改走整卡复位，见第 6 步）。
4. 时机：结算在按失败返回与开复位窗口之前。失败返回时系统改走整卡复位，补写的值在它了结在途工作之前已在栅栏里；成功返回时窗口尚未打开，补写的完成中断照常送出，不会以 `0x119` 子类型 `0x10` 终止系统。
5. 作废之前拆队列：`group.c` 的 `RkgGroupRemoveHwQueue` 在 `SchedLock` 下置队列号废弃之后，调 `RkgHwqHoldReleaseQueueLocked` 把这条队列的格（按组号、队列号与队列对象取，`RkgHwqHoldTakeQueue`）当场补写：系统在 `DestroyHwQueue` 返回之后回收栅栏，暂扣不能留到作废结果出来。之后这条队列带错退役的作业判为"队列号已拆"，照序写在补写的值之后。
6. 整卡复位与重新启动：`ResetFromTimeout` 返回之前（只在已声明硬件调度时，放掉 `HwGate` 之后取 `SchedLock`）与 `StartDevice` 的入口（此时引擎与调度线程都不存在，不取锁）调 `RkgHwqHoldAbandonAll` 丢弃全表，每格写一行：系统在调 `ResetFromTimeout` 之前已了结全部硬件上下文、替已交出的包写了进度栅栏（[TDR 与引擎复位](../../../external/dxgkrnl/tdr.md#硬件调度下的复位窗口与整卡收尾)"升级前系统了结在途工作"一行），之后补写只会多报一次完成；组号按引擎从头编，上一次启动留下的格会对上新组。
7. 不会无限期暂扣：除第 3、5、6 步之外，`GPU_ENGINE_TIMEOUT` 没有送达时，节点上仍有未完成的包、栅栏不动，系统到 `TdrDelay` 自己判超时（[TDR 与引擎复位 › 判死的前提](../../../external/dxgkrnl/tdr.md#判死的前提)），同样走到 `ResetHwEngine`。
8. 不经复位核心的一支不暂扣：引擎因固件 ping 超时判死、驱动在 DDI 内自行复位（`RkgHwqResetHwSelf`）时，组经整卡复位的同一份步骤终止，作业照写栅栏。软件调度不暂扣：驱动杀组时第一个带错完成的提交报 `DMA_PAGE_FAULTED`，系统不按完成处理（[故障检测 › 软件调度](../../recovery/fault-detection/design.md#软件调度)）。

**日志**（`<来源>` 是上表最后一列）

| 行 | 级别 | 含义 |
|---|---|---|
| `hwq: <来源>: group <g> (hw context <p>): progress fences not held: <原因> (first time for this reason; …)` | `W`，同一原因只写第一次，之后每 64 次一行 `D` | 组不暂扣：组超出受害表容量、组没有硬件上下文句柄 |
| `hwq: <来源>: group <g> cs <q> progress fence at <p>: value <v> held, not written (fence memory <m>, job failed 0x<状态>): discarded if the hw context is invalidated, written back otherwise (…)` | `W` | 一条队列的第一笔作业被暂扣；同一条队列之后的作业（含 `WAITCTX` 的提交）只并进这一格 |
| `hwq: <来源>: group <g> cs <q> progress fence value <v> not held, written as the job fails: <原因> (first time for this reason; …)` | `W`，同一原因只写第一次，之后每 64 次一行 `D` | 带标记的组里照写的作业：作业正常完成、队列号已拆、暂扣表满 |
| `hwq: reset hw engine: group <g> cs <q> progress fence at <p>: held value <v> (<n> job(s), fence memory <m1> when held, <m2> before settling) <discarded\|written back\|dropped\|kept>: <原因>` | `W` | 结算一格：丢弃、补写、不写或留下。`before settling` 是结算之前栅栏内存的值：丢弃时它已到暂扣的值，说明系统在作废回调里同步了结并写了栅栏 |
| `hwq: hw queue destroy: group <g> cs <q> progress fence at <p>: held value <v> (…) written back: the hw queue is destroyed before its hw context is invalidated, …` | `W` | 第 5 步：作废之前拆队列，补写这一格 |
| `hwq: <ResetFromTimeout\|StartDevice>: group <g> cs <q> progress fence at <p>: held value <v> (<n> job(s), fence memory <m1> when held) dropped: the adapter is reset or restarted, …` | `W` | 第 6 步：整卡复位或重新启动，丢弃这一格 |

## KMD-HWS-SUB-KFEN 内核提交的栅栏

### 触发条件

当系统建好分页包或内核提交（GDI、Present blt）之后调 `SignalMonitoredFence`（`PASSIVE`）时，进入这一节。

### 流程

1. 写法按队列分两种，同一种队列只有一种写法。按提交类型与队列分路 `[SDK: shared/d3dkmddi.h:5598-5603]`（纯函数 `RkgHwqFenceRoute`）：

   | `KernelSubmissionType` | 去向 | 谁写值 |
   |---|---|---|
   | `BUILD_PAGING_BUFFER`（0） | 分页队列 | CPU：记录放在写入点（分页记录之后），`RkgPagingExecute` 按序执行 |
   | `RENDERGDI`（1）、`PRESENTBLT`（2），无组队列 | GDI / 系统上下文的队列 | CPU：写入点上是 Present 写下的 `'DBLT'` 记录时放在它后面，否则放在写入点；GDI 执行端执行完 blt/fill 记录再执行它。写入点上是不完整的 `'DBLT'` 记录时拒绝 |
   | `RENDERGDI`（1）、`PRESENTBLT`（2），有组队列 | 应用的硬件队列 | GPU：在呈现记录的命令流末尾追加写值指令，见第 9 步 |
   | 其余取值 | — | 拒绝 |

   拒绝写一行 `W`（类型、队列、私有数据头与长度、原因），返回 `STATUS_NOT_SUPPORTED`，每种原因只写第一次。第 2～8 步是无组队列的写法：分页与内核提交的私有命令表在 CPU 上逐条执行，DMA 缓冲里不写 GPU 命令。驱动在私有命令表里写一条 96 字节的记录（64 字节记录头与 32 字节载荷），并在 DMA 缓冲写一个 8 字节令牌 `{Op, RecBytes}`，把 `pDmaBuffer` 与 `DmaSize` 前移。
2. 判定：CPU 地址非空且 8 字节对齐、私有命令表剩得下 96 字节、DMA 缓冲剩得下 8 字节（`RkgHwqFencePlan`）。缓冲放不下时返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`，一个字节都不写，系统换更大的缓冲重调；CPU 地址不合格返回 `STATUS_INVALID_PARAMETER`。两种原因分开限频。
3. 记录序号逐条加一，32 位回绕（`0xFFFFFFFF` 之后回 0）；内核侧用比较交换推进，日志里的 `#n` 用于配对追加与执行。
4. 写记录之前，把同一条载荷（序号、GPU 地址、CPU 地址、值）登记进驱动自己的登记表：全驱动 256 槽，槽位 = 序号 & 255，每槽记下所属设备与状态（空、未执行、已执行）（`RkgHwqFenceSlotPut`）。登记覆盖了一条未执行的旧登记时写一行 `W`；那条旧记录之后到达会被拒绝。
5. 执行端只有一个：`RkgHwqFenceRecExecute`。分页命令表（`RkgPagingExecute` 的 `SIGNAL_MONITORED_FENCE` 分支，分页包与系统上下文队列都经它）与 GDI 执行端（`driver/hwq_exec.c` 的 `RkgHwqExecGdiFences`）都调它。它先按 `RKG_HWQ_FENCE_REC` 解码；长度不足、保留位非 0、CPU 地址为空或不对齐时不执行。
6. 解码后按序号查登记表（`RkgHwqFenceSlotClaim`）：
   - 槽空着、属于别的设备，或登记的是另一个序号：不是本驱动生成的记录，不写。
   - 序号对上，但 GPU 地址、CPU 地址或值与登记的不同：记录被改写或伪造，不写。
   - 与登记一致、未执行：按登记的那份地址与值写，槽改为已执行。写之前读栅栏当前值，只有登记的值更大才写。
   - 与登记一致、已执行：重放（私有数据只读、清不了 `Op`，或同一笔重提交），不写。
   - 前两种写一行 `W`（来源、来源对象、提交号、记录的四个字段与槽里的登记），每种原因只写第一次，之后计数；分页命令表上的拒绝另计 `RKG_PGC_BAD`。
7. 执行端不使用私有数据里的 CPU 地址：私有数据是驱动与系统之间转交的缓冲，驱动无法证明执行时读到的那一条是自己写的，载荷只起查表的作用。
8. GPU 地址只用于查对与日志：无组队列的写栅栏在 CPU 上执行，不用 GPU 地址定位。
9. 有组队列（`RkgHwqFenceGpuAppend`）：DMA 缓冲是 GPU 执行的命令流，Present 的 GPU 拷贝路线写的是参数块在前、指令区在后的一帧，DMA 写入点在指令区末尾，私有数据写入点上是它写的 `RKG_SUB_PRIV`（见[blit 与颜色填充类 Present](../../../display/present/blt-present/design.md)）。做法照 panthor 在作业末尾写同步对象 [参考: linux/panthor/panthor_sched.c:3260-3268]：
   - 判定（纯函数 `RkgHwqFenceGpuPlan`，原因 `RKG_HWQ_FGPU_R_*`）：写入点上的私有数据放得下头加一个子队列项，是 `'SKGR'` 版本 1、`Flags` 正好 `RKG_SUB_F_PRESENT_BLT`、一个子队列项；记录的流长度非 0 且是 8 的倍数、地址 64 字节对齐且不在 DMA 缓冲之前、加长后不越过 32 位；`MonitoredFenceGpuVa` 非 0、8 字节对齐、在 48 位内；队列的 CS 寄存器号取得到。DMA 余量不到 96 字节时返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`，其余不合格写一行 `W`（队列、上下文、类型、栅栏、私有数据头与流、DMA、寄存器号、原因与返回的状态码）返回 `STATUS_NOT_SUPPORTED`，每种原因只写第一次。
   - 指令（`driver/jobseq.c` 的 `JsFenceStore`，12 条、96 字节）：`WAIT(all)` 等拷贝完成 → `MOV32` 刷新号 0、`FLUSH_CACHE2`（L2 与 LSC 写回）、`WAIT(all)` → `MOV48` 栅栏地址、两条 `MOV32` 装 64 位值 → `STORE_MULTIPLE` 写 8 字节 → `WAIT(all)` → 再写回一次缓存并等完成。寄存器用队列 CS 参数的 `rX:rX+1` 与 `rX+2:rX+3`（本板 92、94）。指令字段按 mesa 的 `genxml/v10.xml`，写主机可见值的顺序照 panvk 的 `panvk_cmd_reset_queries` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/csf/panvk_vX_cmd_query.c:135-150]。
   - 不用 `SYNC_SET64`：它除了写 64 位值，还在 `Address + 8` 写错误状态 [参考: mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml:836-845]，CSF 的同步对象因此是 16 字节（值、错误、填充）；monitored fence 只有 8 字节，后面的内存不属于它。
   - 写完把 `pDmaBuffer` 前移 96、`DmaSize` 减 96，记录的 `StreamSize` 加 96；私有数据写入点不前移。提交时 `RkgHwqSubmitCheck` 核"流的末尾 = DMA 缓冲末尾"，作业执行到写值指令为止。
   - 这一路不登记、不写 CPU 执行端的记录。系统读到新值靠作业退役时的 `MONITORED_FENCE_SIGNALED`（`RkgHwqProgressSignal`）：GPU 写值在作业完成之前。日志 `hwq: kernel fence on grouped hw queue …` 前 32 次 `I`，之后 `D`。

### 并发与加锁

- IRQL：`PASSIVE`。入参的缓冲位置与余量都是 `[in/out]`，追加完由系统用前移后的值当这次提交的长度。
- 记录序号用比较交换推进，不加锁；同一时刻可能有多个线程追加记录。
- 登记表由一把 `EX_SPIN_LOCK` 保护（静态零值即已初始化）。登记与查表在锁内只做拷贝与比较，不写日志、不访问栅栏内存；写值在锁外。
- 执行端在分页提交线程、GDI 执行端或调度线程里（都持 `PagingLock`）；写值只访问登记的栅栏内存。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 有组队列收私有数据 `Flags` 为 `RKG_SUB_F_PRESENT_BLT` 的提交，条件是入参带 Present 一类的位 | 硬件调度下运行时把 `DxgkDdiPresent` 写好的 DMA 缓冲交给应用的硬件队列，私有数据就是内核写的那份记录；只收 `Flags` 0 时这一帧被拒，进度栅栏到不了，系统反复复位引擎（开发板实测）。用户态的提交回调没有可置的标志，Present 一类的位只能来自运行时；用户态提交的规则因此不放宽 | 只收 `Flags` 0；或不看入参的位、凡带这一位都收（用户态可以伪造这一位） | [SDK: um/d3dumddi.h:4136-4164]、[SDK: shared/d3dkmddi.h:4305-4336]；开发板实测 |
| 提交失败回 `STATUS_INVALID_PARAMETER`，不回 `STATUS_NOT_IMPLEMENTED` | 系统对 `STATUS_NOT_IMPLEMENTED` 不做处理，这笔提交的进度栅栏永远不到，引擎约每 3 s 复位一次停不下来（开发板实测）；其余失败让系统把设备标成出错并替已交出的提交写进度栅栏，应用收到设备移除 | 失败一律映射成 `STATUS_NOT_IMPLEMENTED`（只看包装函数的认可集合） | dxgkrnl.sys、dxgmms2.sys 10.0.26100.9444 的反汇编（`ADAPTER_RENDER_DdiSubmitCommandToHwQueue`、`SubmitRenderToHwQueue`、`VidSchiMarkDeviceAsError`、`VidSchiRundownHardwarePacket`）；`driver/hwq_calc.c` 的 `RkgHwqSubmitReturn` |
| 给每个硬件队列加一条自旋锁待发表 | DDI 允许在 `DISPATCH` 调用，而 `SchedLock` 与退役表都是 `KMUTEX` 下的结构。因此提交只做自旋锁下的挂链，慢活交给调度线程 | 在提交路径里直接拿 `SchedLock` | `driver/hwq_exec.c` 的 `RkgHwqSubmitToQueue` |
| 有组队列的作业不进退役表 | 完成由进度栅栏表示，系统按它判完成；再经退役表会与软件调度的提交顺序互相牵制 | 复用退役表报 `DMA_COMPLETED` | `driver/submit.c` 的 `RkgJobRetire` |
| 两条调度路径的作业写入后，"插入点 − 取出点所在作业的起点"都必须严格小于环长，否则留在待发链上 | 固件把取出点所在的整个作业计入占用，这个差值等于环长时报 `CS_CONFIG_FAULT`，该组被杀，其后的作业按失败收尾；留在待发链上的作业在取出点前进后按序写入，完成顺序不变。两条路径共用一个判定，软件调度在环未接近满时结果不变 | 只要求"插入点 − 取出点严格小于环长"（开发板实测仍出错）；软件调度沿用 `JsRingSpace`（剩余不小于作业长度即写，允许写满）；按取出点所在缓存行的起点算（能解释全部板上数据，但比按作业起点宽）；按 panthor 的额度记账、不读取出点 | 开发板实测；`driver/hwq_calc.c` 的 `RkgHwqRingPlan` |
| 组不能收活或队列号已拆时当场作废并推进栅栏 | 不推进就是 TDR；作废的作业没有执行，系统照样要看到这次提交完成 | 留在待发表等组恢复 | `driver/hwq_calc.c` 的 `RkgHwqSubmitRoute` |
| 系统上下文的队列由 CPU 执行分页命令表 | 本驱动的分页引擎在 CPU 上执行（分页包同一做法），系统上下文与分页进程是同一个地址空间 | 给系统上下文建组、在 GPU 上执行分页记录 | `driver/hwq_exec.c` 的 `RkgHwqRunSystemQueue` |
| GDI 队列只执行一条 blt/fill 记录，不执行分页表 | GDI 进程的地址空间不属于分页进程，执行分页表会拿错页表写显存 | 两种无组队列共用一套执行函数 | `driver/hwq_calc.c` 的 `RkgHwqGdiRecordPlan` |
| `'DBLT'` 记录只执行与 `DxgkDdiPresent` 登记逐字节相同的拷贝 | 记录里的进程指针与 GPU 地址决定写哪些物理页；只核 magic 与 Size 时，到达执行端的任何一段私有数据都能指定写入目标。整条比对不必改记录布局（布局在显示模块） | 只核 magic 与 Size；在记录里加序号字段按序号查表 | `driver/hwq_calc.c` 的 `RkgHwqGdiSealClaim` |
| 高 IRQL 的提交把命令表拷进非分页内存 | `PagingLock` 是 `KMUTEX`，`DISPATCH` 下不能拿；不拷就无法延后执行 | 在 `DISPATCH` 下直接执行 | `driver/hwq_calc.c` 的 `RkgHwqSysSubmitRoute` |
| 写地址按"提交给的 → 驱动映射"二选一，不写建队列给的地址 | 建队列给的是只读映射 `[SDK: shared/d3dkmddi.h:1655]`，提交给的才是"本次栅栏的内核地址" `[SDK: shared/d3dkmddi.h:5259]`；系统自建的分页队列建队列时不给栅栏，有的系统只给 GPU 地址，要用驱动映射补上 | 建队列给的地址作次选 | `driver/hwq_calc.c` 的 `RkgHwqSysSubmitPlanVa` |
| 复位窗口里压住完成类中断，`ResumeHwEngine` 进入时按最大值补报一次 | 系统在 `ResetHwEngine` 成功返回到调 `ResumeHwEngine` 之间把节点的复位状态置 2，收到该节点的完成类中断就判 `0x119` 子类型 `0x10`（开发板实测）；WDK 约定这段时间里系统不允许该引擎的中断。栅栏值仍然写，补报让系统在恢复之后读到新值 | 调度线程在窗口里停住系统分页提交的执行（分页不经过被复位的引擎，没有必要）；窗口里直接丢掉完成中断、不补报（系统可能一直等这一次通知） | [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resethwengine.md:67]；dxgmms2.sys 10.0.26100.9444 的反汇编（`VidSchiResetHwEngine`、`VidSchDdiNotifyInterruptWorker`）；`driver/hwq_calc.c` 的 `RkgHwqWinPlan` |
| 门控放在上报原语的同步例程里，不放在各调用点 | 上报的调用点分布在提交、退役、抢占、页错误、超时与视频节点各处，只有同步例程是唯一出口；判定与开关窗口都在中断锁内，不会交错 | 在 `RkgHwqProgressSignal` 等调用点各加判断 | `driver/report.c` 的 `RkgNotifyInterruptValue`、`driver/hwq.c` 的 `RkgHwqWinGateSync` |
| 复位核心收尾随后要被作废的受害组时，作业带错退役不写进度栅栏，暂扣到 `DxgkCbInvalidateHwContext` 的结果出来：成功丢弃，失败或没有作废时在开复位窗口之前补写 | 照写时系统先按完成处理排在挂死提交之后的应用 `Signal`：应用的完成事件到达时栅栏读到 1，之后才读到设备移除。暂扣时这批提交只经系统作废上下文后的了结完成，完成事件到达那一刻栅栏已是 `UINT64_MAX`。开发板实测（硬件调度，`d3d12probe -hang` 的第一个适配器，两种写法各跑一次）：照写 `step=fence_wait … completed=0x1`、`step=fence_after_removed PASS … first=0x1`；暂扣 `completed=0xffffffffffffffff saturated=1`、`first=0xffffffffffffffff`。两种写法的 `breadcrumbs`、`recover` 都 PASS，内核日志的 `E` 行都是 2 行 | 退役时照写进度栅栏、上报 `MONITORED_FENCE_SIGNALED`，之后再作废上下文 | 开发板实测；dxgmms2.sys 10.0.26100.9444 的反汇编（`VidSchiMarkDeviceAsError`、`VidSchiRundownHardwareContext`）；`driver/hwq_calc.c` 的 `RkgHwqHoldRetire` |
| 驱动杀组并报 `GPU_ENGINE_TIMEOUT` 时，杀组与之后到达的提交带错退役同样暂扣进度栅栏，等 `ResetHwEngine` 的作废结果；作废之前拆队列时补写，整卡复位与重新启动时丢弃 | 上一行只覆盖复位核心的受害组。驱动的作业超时（5000 ms）先到时，组由驱动杀掉，系统的 `ResetHwEngine` 在杀组之后才来（开发板实测约 151 ms），杀组时照写就是在作废之前报完成。开发板实测（驱动包 30.0.1206.1404，组 4111 CSG 4）：杀组当场写出栅栏 5、5、8 并报 `MONITORED_FENCE_SIGNALED`，两个适配器都是 `completed=0x1`、`first=0x1`，暂扣行 0 条。软件调度下同一挂死报 `DMA_PAGE_FAULTED`，读数本来就是 `first=0xffffffffffffffff` | 杀组时照写（上述读数）；杀组时直接调 `DxgkCbInvalidateHwContext`（WDK 只写了在 `ResetHwEngine` 里调，别处调的系统行为没有依据） | 开发板实测；`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-dxgkarg_createhwqueue.md:77]`、`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resethwengine.md:65]`；`driver/group.c` 的 `RkgGroupKillExLocked` |
| 窗口里的 `GPU_ENGINE_TIMEOUT` 丢弃、不补报 | 系统在调 `ResumeHwEngine` 之前不允许该引擎的中断；引擎此时若又判死，`ResumeHwEngine` 返回失败、系统整卡复位，超时不丢 | 压住并补报（会让系统对刚复位的引擎再排一次复位） | [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resumehwengine.md:64] |
| 先写值、后报完成中断 | 系统收到中断就去读栅栏；先报中断会读到旧值，再等一轮或判超时 | 先报中断再写值 | `driver/hwq.c` 的 `RkgHwqProgressSignal` |
| 只写连续前进的最大值 | 系统按单调的栅栏值判完成，倒退或重复的值会打乱它的判断 | 谁完成就写谁 | `driver/hwq_calc.c` 的 `RkgHwqProgressAdvance` |
| 页错误归属按 CS 故障事件与取出点定肇事作业 | GPU 的页错误不带队列号；CS 事件按"作业的环区间覆盖取出点"标错，定位到的就是出错那一笔，表头已退役、后一笔出错时也报后一笔的进度值 | 取在飞表头里进度值最小的一个；另记一张推入记录表作第二条来源（两份簿记，表头退役后记录仍留着已完成那一笔的值） | `[参考: linux/panthor/panthor_sched.c:1521-1555, 2135-2144]`；`driver/submit.c` 的 `RkgSchedFaultCulpritLocked`、`driver/hwq_calc.c` 的 `RkgFaultCulpritPick` |
| 已声明硬件调度时页错误一律按硬件队列上报，没有肇事作业时载组的硬件上下文 | 系统在硬件调度下把这个通知交给处理硬件队列页错误的 DPC；载荷里没有可归属的对象时它判 `0x119` 子类型 `0xD` | 没有肇事作业就报 `DMA_PAGE_FAULTED` | `[SDK: shared/d3dkmddi.h:1116-1121]`、开发板实测 |
| 候选按运行时队列句柄认硬件队列的作业 | 提交可以不给进度栅栏的 CPU 映射（改用建队列时给的那份），按映射判会把硬件队列的作业当成软件调度的作业，整批归属作废 | 按进度栅栏的 CPU 映射判 | `driver/submit.c` 的 `RkgHwqFaultPlanFor` |
| 只在固件 ping 超时时报引擎超时 | 其余原因（CSG ack、flush、地址空间超时、CS 不可恢复、MCU 页错误）由系统的 TDR 接手，驱动再报会造成两条复位路径 | 任何判死都报 `GPU_ENGINE_TIMEOUT` | `driver/hwq_calc.c` 的 `RkgHwqTimeoutPlan` |
| 无组队列上内核提交的栅栏用命令表记录而不是 GPU 命令 | 分页与内核提交由 CPU 执行，DMA 缓冲里没有 GPU 命令可插 | 在 DMA 缓冲里写 GPU 写栅栏指令 | `driver/hwq.c` 的 `RkgDxgkSignalMonitoredFence` |
| 有组队列上由 GPU 在命令流末尾写栅栏 | DMA 缓冲本来就是 GPU 执行的命令流，与 panthor 在作业末尾写同步对象相同；有组队列上只留这一种写法，不与 CPU 执行端交叉 | 退役时由 CPU 按私有数据里追加的地址与值写（同一种队列会有两种写法） | [参考: linux/panthor/panthor_sched.c:3260-3268] |
| 写值用 `STORE_MULTIPLE` 加缓存写回，不用 `SYNC_SET64` | `SYNC_SET64` 另写 `Address + 8` 的错误状态，monitored fence 只有 8 字节 | `SYNC_SET64` | [参考: mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml:836-845] |
| 写栅栏的地址与值只取驱动登记表里的那一份 | 私有数据在追加与执行之间经过系统转交；用户态的提交私有数据也落在同一块缓冲的开头 `[SDK: shared/d3dkmddi.h:5223-5225]`。只靠"这条路上只有系统组件提交"挡住伪造，依据在系统一侧且文档没有写全；按私有数据里的地址写，一旦有伪造的记录到达就是任意内核地址写 | 信任私有数据里的 CPU 地址；只核对私有数据的 UMD 段长度为 0（GDI 硬件队列的提交入参没有这一项） | `driver/hwq_calc.c` 的 `RkgHwqFenceSlotClaim` |
