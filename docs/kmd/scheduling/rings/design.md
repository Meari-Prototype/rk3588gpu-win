# 命令环与门铃的设计

每个队列的命令环是驱动与固件之间唯一的作业通道。驱动写环、改 insert、写队列门铃寄存器；固件读指令、前移 extract、在作业末尾自增同步对象里的 seqno。完成怎么判、fence 怎么报见[完成上报与栅栏](../fences/README.md)，超时与复位见[故障检测](../../recovery/fault-detection/README.md)。

## 概述

一个组按队列数建三种内核 BO（`RkgGroupBuild`）：

| 对象 | 大小 | 地址来源 | 缓存 |
|---|---|---|---|
| 命令环 `RKG_QUEUE.Ring` | 每队列 4～64 KiB，2 的幂 | 本进程的内核对象预留区 | 非缓存 |
| 接口页 `RKG_QUEUE.Iface` | 8 KiB | MCU 窗口（AS0） | 非缓存 |
| 同步对象 `RKG_GROUP.Syncobjs` | 队列数 × 16 B | 本进程的内核对象预留区 | 非缓存 |

接口页的布局固定：

```
+0x0000  input.insert    u64   驱动写：下一个要写的字节偏移
+0x0008  input.extract   u64   驱动写：驱动看到的固件读取位置
+0x1000  output.extract  u64   固件写：已读到的字节偏移
+0x1008  output.active   u32   固件写
```

同步对象每队列 16 B：`seqno`（u64）、`status`（u32）、填充（u32）。环大小在创建组时校验：4 KiB～64 KiB 且是 2 的幂（`JsRingSizeValid`）。普通上下文的大小来自用户态私有数据 `RKG_CTX_PRIV.Queues[i].RingSize`。

同步对象的槽在队列号被占用时归零（`JsSyncobjSlotReset`，`RkgGroupAddHwQueue`）。硬件队列的号在队列拆掉之后收回再用，槽里留着旧队列的累计序号；新队列的软件序号从 1 起，完成判定是"同步对象的序号不小于作业序号"（`JsJobDone`），槽不归零时新队列的作业一入环就会被判为完成。归零在这个 CS 槽编程与启动之前做，此时旧队列已停，没有别的写者。panthor 的队列号不复用，同步对象页在建组时整页清零 [参考: linux/panthor/panthor_sched.c 的 `panthor_group_create`]，它没有这一步。

## KMD-SCH-RING-PUSH 命令环与推入

### 触发条件

推入由 `RkgQueuePushLocked` 完成，调用者持 `HwGate` 共享与 `SchedLock`。当组在槽上、能运行且待发表非空时，函数尝试写环；任一条件不成立时直接返回。

### 流程

1. 队头作业被抢占保留（`Track->Held`）时停住；后面的作业不越过它。
2. 空流：取当前 seqno 作标记，插到未完成表尾，占一个完成点，不写环。
3. 诊断开关 `CrossGroupOrder` 打开时，WDDM 作业按提交号判能不能写环，不能就停住，后面的作业不越过它（见下文"跨组按提交号写环"）。开关缺省关，这一步不做。
4. 读 `output.extract`，判环空间（`driver/hwq_calc.c` 的 `RkgHwqRingPlan`，见下文"记账与流控"）。写入这个作业后"insert − extract 所在作业的起点"会到达环大小就停住，写一行 `stays queued`，等固件前移 extract。
5. 填指令参数，生成 16 条指令。
6. 队列 seqno 加 1，写环并前移 `Q->Insert`（`JsRingWrite`）。
7. 队列没有截止时刻时记下一次，作为超时检查的起点。
8. 一批写完后做一次屏障，抄 `output.extract` 到 `input.extract`，写 `input.insert`，写队列门铃寄存器（`GpuRingDoorbell`）。

两个调用点：

| 调用点 | 推入范围 | 条件 |
|---|---|---|
| 提交 DDI `RkgWddmSubmit` | 本次提交涉及的队列 | 组已绑槽、引擎就绪、硬件可用、没有待处理抢占、引擎未判死 |
| 调度线程 `RkgSchedPushAllLocked` | 所有在槽组的所有队列 | 每轮主循环一次 |

### 记账与流控

- `Insert` 与 `Extract` 都是单调的字节偏移，只在写环时按环大小取模。`Insert` 从 0 起，每写一个作业加 128，因此每个作业的起点都是 128 的倍数。
- `Extract` 是 CS 正在执行的指令位置，会落在作业中间。固件把 extract 所在的整个作业计入占用，而且"insert − 该作业起点"等于环大小时报 `CS_CONFIG_FAULT`（开发板实测，硬件调度下）。
- 写环判定：写入这个作业后，"insert − extract 所在作业的起点"必须严格小于环大小（`RkgHwqRingPlan`，与硬件队列的作业共用）。作业起点按 extract 向下取整到 128 的倍数换算；insert 不是 128 的倍数、extract 超过 insert、insert − extract 超过环大小时不写环，并写一行 `not written to the ring` 说明原因。规则的依据与板上数据见[硬件队列提交 › 写环与环满](../../hw-scheduling/hwq-submit/design.md#写环与环满)（`KMD-HWS-SUB-STAGE`）。
- 写环判定不用 `JsRingSpace`（环大小 − (insert − extract)）：它放行"写满整个环"与"extract 在作业中间时 insert − 作业起点到达环大小"两种写入。"insert − 作业起点"不大于环大小减 2 个作业时，两种判定结果相同。
- 写完一个作业后环已到上限（再写一个就会出错）时，写一行 `fills the ring to its limit`，带 insert 与 extract。
- 没有单独的信用计数：环空间就是流控，写环的作业在途上限是环大小除以 128 再减 1（4 KiB 为 31，64 KiB 为 511）。空流标记不占环空间，可额外在途 `[推断]`。
- 环满只挡住队头之后的作业，不丢作业；完成后调度线程接着推。
- `input.extract` 是驱动抄过去的固件读取位置，固件只写 `output.extract`。
- 每队列 seqno 只增不减，作业按 seqno 进未完成表。

### 完成与故障定位

- 环尾的 `SYNC_ADD64` 写本队列的同步对象，地址是组 `Syncobjs` 的 GPU 地址加队列号乘 16。
- 空流不写环，以当前 seqno 放进未完成表，占一个完成点。完成判定与退役表推进见[完成上报与栅栏](../fences/README.md)。
- CS 故障时，`output.extract` 落在哪个作业的 `[RingStart, RingEnd)` 区间，就只给那个作业标错（`JsJobCoversExtract`、`RkgQueueFaultLocked`）。

### 并发与加锁

- `SchedLock` 是 KMUTEX，只能在 PASSIVE 拿。它保护待发表、未完成表、seqno、insert 与截止时刻（`driver/rk3588gpu.h`）。
- 写环与写门铃寄存器只发生在两条可达路径上：提交 DDI 的线程和调度线程。两者都先拿 `HwGate` 共享，再拿 `SchedLock`。
- ISR 与 DPC 不访问环和门铃寄存器，只置待处理位并唤醒调度线程（`RkgEngineOnIrq`）。
- 复位与 TDR 持 `HwGate` 独占，期间任何推入都无法获得共享，环不会被写。
- 环与接口页是非缓存映射，只做 4 或 8 字节对齐的 volatile 读写；写完用屏障而不是缓存维护。
- 作业退役与完成扫描同在 `SchedLock` 段内，推入看到的未完成表与完成扫描一致；退役表推进 `RkgRetireAdvance` 在锁外做。

### 跨组按提交号写环

诊断开关 `Parameters\CrossGroupOrder`（`REG_DWORD`，缺省 0 = 关；非 0 按 1；设备启动时读一次，改后要重启 GPU 设备）。

- 背景：系统的调度器按"一个节点上的包依次执行"安排同步，后交的包开始时，先交的包已经做完。本驱动把每个 WDDM 上下文映射成一个 CSG 组，几个组同时在不同的槽上执行；后交的包可以和别的组先交的包同时执行，退役表只保证完成按序上报。
- 打开时：WDDM 作业写环之前，从退役表头往后看到本作业所属提交自己的那一项为止。其间有一项属于别的组、还没有完成，本作业就留在待发链上，同一队列后面的作业也不越过它；那一项完成时调度线程被叫醒，下一轮推入再判。
- 不挡的项：同一组的项（组内靠队列 FIFO 与子队列之间的同步）、已完成、仍留在表里等弹出的项、分页包与空包登记的项。被抢占扣下的项不在退役表里，也不挡。提交号是 32 位，先后按差值的符号判；看到提交号不小于本作业的项就停。
- 判定是 `driver/hwq_calc.c` 的 `RkgOrderGateStep`。`submit.c` 的 `RkgOrderGateHoldsLocked` 在 `SchedLock` 下短取 `RetireLock` 逐项调用；`RetireLock` 是最低层的锁，持 `SchedLock` 时可以拿。空流标记与硬件队列的作业不判。
- 日志：
  - 启动时写一行 W 级 `start device: EXPERIMENT SWITCH IN EFFECT: CrossGroupOrder 1. …`；开关关时不写。
  - 作业第一次被留下时写 `sched: order gate: fence <f> group <g> CS <q> waits for fence <f2> of group <g2> (…; hold #<n>; …)`，放行时写 `sched: order gate: fence <f> group <g> CS <q> released after <us> us (release #<n>; …)`。两种各写前 16 次与之后每 256 次。
  - 计数汇总行 `sched counts (…)` 之后另写 `sched order gate (<原因>): held <n> released <n> wait total <us> us max <us> us`。
- 代价：不同上下文的包不再在 GPU 上重叠执行，几个上下文同时有活时帧时间变长。只供上板诊断，正常使用不设。

## KMD-SCH-RING-JSEQ 作业指令序列

### 触发条件

当推入要写一个作业时，`JsPrepare` 按 CSIF 寄存器参数生成 16 条指令。参数在引擎启动时由固件摘要计算，并存在 `Eng->Csif` 里。

### 流程

`JsPrepare` 生成 11 条有效指令，补 5 条 0，共 16 条：

| 序 | 指令 | 作用 |
|---|---|---|
| 1 | `MOV32 rV, latest_flush` | 把缓存刷新号放进值寄存器 |
| 2 | `FLUSH_CACHE2.clean_inv_all.no_wait.signal(0) rV` | 清缓存并点亮 scoreboard 0；让用户态写的 CS 流对 GPU 可见 |
| 3 | `MOV48 rA:rA+1, cs.start` | 作业指令流的 48 位地址 |
| 4 | `MOV32 rV, cs.size` | 指令流长度 |
| 5 | `WAIT(0)` | 等第 2 条完成 |
| 6 | `CALL rA:rA+1, rV` | 执行作业本体 |
| 7 | `MOV48 rA:rA+1, sync_addr` | 本队列同步对象的地址 |
| 8 | `MOV48 rV, #1` | 自增量 |
| 9 | `WAIT(all)` | 等全部 scoreboard 信号 |
| 10 | `SYNC_ADD64.system_scope.propagate_err.nowait rA:rA+1, rV`（代码注释拼作 `propage_err`） | 同步对象的 seqno 加 1 |
| 11 | `ERROR_BARRIER` | 让 CS 在作业边界从故障中恢复 |

- 第 9 条让本次作业的 GPU 写在 seqno 自增前完成 `[推断]`（依据 panthor 同序列的顺序）。
- 第 11 条使 CS 故障后能从下一个作业边界继续，驱动据 extract 找出错作业。
- 补齐到 16 条是为了按缓存行取指：取指器按 64 B 缓存行预取。
- 地址寄存器与值寄存器由 CSIF 的工作寄存器数、非保留寄存器数计算；本板是 92 与 94，等待掩码 `0xFF`。
- 环里每个作业固定占 128 B，与用户态指令流长度无关（`JS_JOB_BYTES`）。

### 缓存刷新号

第 1、2 条在作业开始之前按刷新号决定是否清理并失效 GPU 缓存。`FLUSH_CACHE2` 带刷新号 X 时，只有 `LATEST_FLUSH` 寄存器（偏移 `0x10000`）仍等于 X，即取号之后还没有发生过刷新，才真的刷新；X 为 0 时无条件刷新 `[推断]`（依据：panthor 把挂起期间的替身页写成 1 并注明 0 表示总是刷新 `[参考: linux/panthor/panthor_device.c 的 dummy_latest_flush]`；开发板实测带真实刷新号之后页错误的出现率明显下降）。

按刷新号取号是与参考实现一致的改正：它使 Zink 负载的 GPU 页错误出现得更少，没有消除页错误。`FlushIdMode = 1`（每个作业无条件刷新）保留下来，作为复现页错误的手段。这个页错误的现场、与刷新的关系与待定的候选原因见[页错误的排障](../../recovery/page-faults/troubleshooting.md)；`JobFlushOp = 3` 用来把"失效其它缓存"与"失效 L2 与 LSC"分开对照。

取号的做法：

- 上游：用户态在提交之前读一次 `LATEST_FLUSH` 寄存器页，把读到的值给同一次提交的每个作业，panthor 原样放进序言 `[参考: mesa 的 panthor_kmod_get_flush_id；ref/linux/panthor/panthor_sched.c 的 prepare_job_instrs]`。
- 本驱动：用户态后端不映射寄存器页，传来的刷新号恒为 0。内核在收下提交、作业挂进队列的待发链时读一次寄存器代取（`RkgFlushIdSampleLocked`，规则在 `JsFlushIdPick`）。普通提交的各子队列作业用同一次读到的值；硬件队列的一次提交只有一个作业，在调度线程把它从硬件队列的待发表移进待发链时取。
- 等价的前提：取号晚于用户态写完这次提交的数据，早于作业执行。内核取号比用户态取号更晚，只会多刷新，不会少。
- 不把寄存器页映射给用户态的原因：GPU 断电期间这一页不可读，panthor 靠缺页处理把映射换成替身页，Windows 的用户映射没有对应的机制。
- 用户态给了非 0 的刷新号时原样使用。

读不到寄存器与复位之后：

- GPU 断电时不读寄存器，刷新号取 0，作业无条件刷新。panthor 在这段时间给用户态一页内容为 1 的替身页；本驱动不取 1：取 1 的作业在上电后几乎不会刷新，它正确的前提是"断电到上电之间 GPU 缓存一定被清空过"，取 0 只多刷新一次，不依赖这个前提。断电期间到达的作业很少。
- 寄存器窗口不含 `0x10000` 时 GPU 在运行，刷新号同样取 0：每个作业无条件刷新。启动行写明这种情形。
- 复位与电源循环之后寄存器从头计数。作业带的旧号与它不相等时不刷新（复位与断电已经清空缓存），恰好相等时多刷新一次。两种情况都不另外处理，panthor 同样不处理。
- 读到的值位 24～30 不为 0 时取 0（提交核对与 panthor 都拒绝这些位，掩码 `0x7F000000`）。第一次写一行 `sched: LATEST_FLUSH reads 0x<值>, bit(s) 24..30 are set …`（W 级），之后只计数。

读寄存器的锁规则（必须维持）：

- 取号函数在读 `LATEST_FLUSH` 的前后持设备的寄存器访问保护 `Dev->HwRundown`，并在持有期间判 `HwOn`；`HwOn` 为 0 或取不到保护时不读。
- 只持引擎的硬件门（`HwGate`）不够：温断电与运行时电源的挂起做完组挂起就放掉硬件门，之后的下电步骤只持控制锁，而引擎挂起期间提交仍然入队。
- `GpuSetHwOn(FALSE)` 清 `HwOn` 之后等 `HwRundown` 的持有者全部离开才返回，整卡断电排在它之后。任何新增的下电路径必须先经 `GpuSetHwOn(FALSE)` 再断电，否则取号可能读到已断电的寄存器。
- 这条规则没有主机单测（主机单测不含电源路径的并发）；取值规则 `JsFlushIdPick` 有主机单测，断电与窗口不含寄存器各一条。

作业序言不再每次无条件刷新之后，缓存与内存的一致由内核自己的刷新点保证。与 panthor 逐处对照：

| panthor 的刷新点 | 本驱动的对应处 |
|---|---|
| 停用地址空间（`panthor_mmu_as_disable`：回收槽、VM 失效、VM 释放、挂起与复位之前、设备移除） | `vm.c` 的 `RkgAsDisable`（先置 UNMAPPED 再清理并失效）；AS0 在 `mmu.c` 的 AS0 停用 |
| 改页表之后解锁区域（`panthor_vm_unlock_region`：映射、解除映射、回收页） | 用户分配：每条 `UPDATE_PAGE_TABLE` 记录写完页表之后（映射与解除映射相同）以及 `FLUSH_TLB` 记录，都经 `paging.c` 的 `RkgPgAsFlush` → `vm.c` 的 `RkgVmFlushRange`；内核缓冲（含分块堆的块）的映射与解除：`vm.c` 的预留区路径；AS0：`vm.c` 的 MCU 窗口路径。都经 `RkgAsUnlockRegion`，先清理并失效再 UNLOCK |
| 组挂起之后（`panthor_sched_suspend`：只清理） | `group.c` 的挂起收尾（清理并失效） |
| 作业序言（`prepare_job_instrs`） | `jobseq.c` 的 `JsPrepare` |
| 分块堆的块归还（`panthor_heap_return_chunk`）不刷新；块释放时经解除映射刷新 | `heap.c` 释放块时销毁内核缓冲，经上面的解除映射路径 |
| 复位：不单独刷新，软复位清空缓存 | 固件重装与引擎复位之前另清一次（`fw.c`、`hw.c`），比 panthor 多 |

与 panthor 不同之处：

- 用户分配的页表由系统的分页记录写，区域锁定排在写页表之后（写表、屏障、锁定、清理并失效、解锁）；panthor 先锁定再写。
- 该 VM 不占硬件地址空间时不刷新，panthor 相同；绑定地址空间时由 `RkgAsEnable` 的 UPDATE 命令装入写完的页表。
- 系统上下文的提交由 CPU 执行分页命令表，记录只有写页表、拷页表项、`FLUSH_TLB` 与写监视栅栏四类，不写 GPU 可采样的表面内容；写页表之后的刷新即上表第二行。调度线程同一轮里先给硬件队列的作业取号、后执行系统提交，不会使作业读到旧的表面内容。

注册表值（设备启动时读一次，启动行 `start device: FlushIdMode <a> JobFlushOp <b> JobFlushStress <c> PfSceneSeq <d> …` 每次都写）：

| 值 | 缺省 | 含义 |
|---|---|---|
| `FlushIdMode` | 0 | 0：提交时取号。1：不取号，刷新号为 0 的作业保持 0，每个作业无条件刷新（改正之前的行为，供对照）。2：写环时取号，同一批写环的作业读到同一个值（供对照）。表外的值按 0 |
| `JobFlushOp` | 0 | 只供上板实验。0：第 2 条清理并失效（低 12 位 `0x233`）。1：不发第 2 条，序列少一条。2：只清理 L2 与 LSC、不失效（低 12 位 `0x011`）。3：L2 与 LSC 清理并失效、其它缓存不动（低 12 位 `0x033`），与 0 只差"失效其它缓存"一项。表外的值按 0 |
| `JobFlushStress` | 0 | 只供上板实验。非 0（至多 6）时，同组的子队列 0 有已写环而未完成的作业时，这一刻写环的其它子队列作业，第 1、2 条换成"刷新号 0，加这么多条清理并失效"。按 PanVK 的子队列次序（0 顶点与分块、1 片元、2 计算）认子队列。前 8 次与之后每 256 次写一行 `sched: JobFlushStress: …` |
| `JobFlushCleanMask` | 0x50002 | 低位（第 n 位为 1 时）：子队列 n 的作业第 2 条不失效其它缓存，`JobFlushOp` 为 0 时改用低 12 位 `0x033`（L2 与 LSC 照样清理并失效），`JobFlushOp` 为 1、2、3 时照它。高位 `[23:16]`（位 `16 + n` 为 1，n < 8 且 n ≠ 1）：该子队列按 `0x233` 失效其它缓存时，序言先发 `MOV48` + `MOV48` + `SYNC_WAIT64.gt` 等同组片元子队列（CS 1）的内核同步对象到达此前波次/提交已入队的最新片元作业序号，避免失效只读 L1 缓存与在途片元作业重叠（首次、前 8 次与每 256 次写 `sched: JobFlushCleanMask wait-frag: …`）。缺省 0x50002 = 低位 0x2（CS 1 不失效其它缓存）+ 高位位 16 与位 18（CS 0 与 CS 2 失效其它缓存前都等 CS 1）；0 表示各子队列都照 `JobFlushOp`，`0x2`、`0x10002` 等其余值只供上板对照。启动时写一行 `start device: JobFlushCleanMask 0x<值> (…)`，取值是 0x50002 时为 I 级，不是 0x50002 时为 W 级 |

`JobFlushOp` 与 `JobFlushStress` 取非 0 时，启动行之后另写一行 W 级警告 `start device: EXPERIMENT SWITCH IN EFFECT: …`：`JobFlushOp` 为 1 或 2 时作业可能读到 GPU 缓存里的旧数据（画面或缓冲内容错误、GPU 页错误），为 3 时作业之间不再失效只读缓存（纹理、指令），`JobFlushStress` 使每个作业变慢并可能增加 GPU 页错误。正常使用时两个值都不设。

`JobFlushStress` 与 `PfSceneSeq` 按 PanVK 的子队列次序认子队列（0 顶点与分块、1 片元、2 计算）。Gallium 的 panfrost 驱动每个组只有一条队列（队列 0 装全部作业），对它 `JobFlushStress` 永不生效，`PfSceneSeq` 的"子队列 1"不存在、不写对照行。两个开关只对经 PanVK 的负载（含 Zink 与 D3D12 的用户态驱动）有意义。

缺省 `JobFlushCleanMask` 为 `0x50002`：PanVK 的片元子队列（CS 1）作业第 2 条清理并失效 L2 与 LSC、不失效其它缓存（低 12 位 `0x033`）；顶点与分块（CS 0）、计算（CS 2）两条子队列照 `JobFlushOp`（缺省 `0x233`），但在执行 `FLUSH_CACHE2` 之前先用 `SYNC_WAIT64` 等此前波次或更早提交已入队的 CS 1 片元作业完成（同波次不互等）；单队列的组（Gallium 的 panfrost，只有队列 0、无 CS 1）不加等待，照 `JobFlushOp`。

- 不失效其它缓存的依据：开发板上 Zink 的 `glbench -s fill` 在每个作业都无条件刷新（`FlushIdMode = 1`）时，三条队列的序言都按 `0x233` 刷新为 14/40 出现 PLR 读页错误；只让片元队列只清理（`0x011`）为 0/120，只让顶点分块与计算两条队列只清理为 4/120（同一次开机的对照与判读见[页错误的验证](../../recovery/page-faults/testing.md) 2.4 节第 13 条）。三条队列都按 `0x033`（`JobFlushOp = 3`、掩码 0）时，缺省取号与 `FlushIdMode = 1` 各 80 次都是 0 次出错；同一次开机三条都按 `0x233` 为 2/80，其中一次是 PLR 读页错误。片元序言失效其它缓存时丢掉分块器正在用的状态是推断，缓存刷新的硬件行为没有参考可查。
- 片元队列仍要失效 L2 与 LSC 的依据：只清理时，片元流开头的取指与读数排在别的队列的序言之前，读到 L2 里的旧行。开发板实测：D3D12 视频的 10 位转换在工作线程的队列上提交，命令流缓冲在三条子队列之间轮换，片元队列执行 CPU 刚改写、此前计算队列执行过的缓冲时取到旧指令，寄存器得到错值，表现为读 `0x1_000000xx` 一类地址的页错误、非法指令或超时；只清理时两轮 6/80、12/80 出错，三条都按 `0x233` 为 0/120，三条都按 `0x033` 为 0/100。
- 只在同一次提交另有非空流时才让片元序言只清理的做法上板试过：同一包上读数 14/40，与掩码 0 的 12/40 相当，没有采用。
- 高位位 16 与位 18（CS 0 与 CS 2 失效其它缓存前等 CS 1）的依据：仅用低位 `0x2` 时，CS 0 序言的全局其它缓存失效仍与上一遍在途的 CS 1 片元作业重叠，Zink 填充（`glbench -s fill`）偶发读回为 0（多轮开发板实测 10/940、5/300、1/300）并偶发 PLR 读页错误；全关三条队列的其它缓存失效（`0x7`）会导致同一管线原地改写参数再派发时读到旧参数（开发板实测 Vulkan 光追用例 `0x7` 下 25/40，`0x1`、`0x2`、`0x3`、`0x4`、`0x6` 与 `0x50002` 均 40/40）。同包同开机开发板实测：Zink 填充 `0x2` 下 1/300 读回为 0（494 s），`0x50002` 与只等 CS 0 的 `0x10002` 均为 0/300（493 s 与 489 s，用时相同）；`0x50002` 下 Vulkan 光追用例两架构各 40/40、D3D12 视频 10 位转换循环 0/120，且 CS 0 与 CS 2 均命中等待路径，因独立计算提交同样可能紧接在途片元作业，故缺省取 `0x50002` 而非 `0x10002`。
- 仍未覆盖的情形 [推断]：片元作业读的着色器与纹理若被 CPU 在同一地址改写，片元序言不失效其它缓存，要靠同一遍顶点分块作业的序言失效；PanVK 的片元流在发出有绘制的片元作业之前等同一遍的分块完成，所以这类读取在失效之后。没有绘制、不等分块的片元作业与这一失效之间没有先后。环与接口页是非缓存的，不在此列。

### 门铃

| 门铃寄存器 | 编号 | 用途 |
|---|---|---|
| 队列门铃寄存器 | 槽号 + 1（1～8） | 有新作业写进该队列的环 |
| 全局门铃寄存器 | 0 | CSG 状态、endpoint 配置、CS 事件应答、停滞时让固件重评 `SYNC_WAIT` |

- 门铃寄存器地址是 `0x80000 + id × 0x10000`，写 1（`driver/regs.h`、`driver/iface.c`）。
- 写入前先做一次屏障，保证环与接口页的写在门铃寄存器之前对 GPU 可见。
- 一组队列的门铃号在绑槽时统一写入，解绑时清 0；组换槽后门铃号随之改变。
- 一次推入只写一次门铃寄存器，不按作业逐条写。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每队列一个待发 FIFO，由设备调度线程扫描 | 只保留需要的语义；引入框架会带来一整套需要维护的状态机 | `drm_sched` 的实体、依赖回调与信用节流 | 维护者决定 |
| 环空间直接当信用 | 固件已经用 extract 表达消费进度；多一份计数会与固件不同步 | `drm_sched` 的信用计数 | 维护者决定 |
| 写入后"insert − extract 所在作业的起点"严格小于环大小才写，与硬件队列的作业共用一个判定 | 固件把 extract 所在的整个作业计入占用，这个差值等于环大小时报 `CS_CONFIG_FAULT`；共用一个判定，两条调度路径不会一条改了另一条没改 | 剩余空间不小于作业长度就写（`JsRingSpace`，允许写满） | 开发板实测（硬件调度下）；`driver/hwq_calc.c` 的 `RkgHwqRingPlan` |
| 每个作业固定 16 条指令、128 B | 指令条数固定，环空间按作业算最简单 | 按实际指令数计信用 | 维护者决定 |
| 空流不写环，只放 seqno 标记 | 没有 CS 工作，但仍要占一个完成点 | 写一条空指令序列占一个环槽 | `driver/submit.c` 的 `RkgQueuePushLocked` |
| 一批作业写完只写一次门铃寄存器 | 少一次 MMIO 与固件唤醒 | 每个作业写一次门铃寄存器 | `driver/submit.c` 的 `RkgQueuePushLocked` |
| 门铃号 = 槽号 + 1，绑槽时写入 | 固件按门铃号找队列；组换槽后号跟着换 | 建组时固定门铃号 | 维护者决定 |
| 环与接口页非缓存 | CPU 写完即对 GPU 可见，不需要缓存维护 | 可缓存加手动清理 | `RkgGroupBuild` |
| 指令序列带 `ERROR_BARRIER` | CS 故障后能从下一个作业边界继续 | 故障即整组判死 | `driver/jobseq.c` 的 `JsPrepare` |
| 片元子队列的作业序言缺省不失效其它缓存 | 片元序言按 `0x233` 刷新时 Zink 的片元作业偶发 PLR 读页错误；只清理（`0x011`）压住了它，却让片元流读到 L2 里 CPU 改写之前的命令流（D3D12 视频 10 位转换 12/80 出错）；L2 与 LSC 清理并失效、只不失效其它缓存（`0x033`）两边都没有再出现 | 片元只清理（前一个缺省：命令流可见性有缺口）；全部按 `0x233`（与 panthor 相同，PLR 页错误回来，开发板实测 2/80）；各队列序言的失效由内核串行化（代价未知） | 开发板实测（[页错误的验证](../../recovery/page-faults/testing.md) 2.4 节第 13 条） |
