# GPU 页表与分页操作的排障

本文件按"现象 → 原因 → 检查方法 → 处理"列出页表与分页操作的常见问题。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 走表 `levels=1 ... desc=0x497003 ... read_fail` | `DXGK_PTE.PageAddress` 被当成字节地址，写出的表描述符指向错误页 | 对比 `pg upd#` 的 `pte[...] raw ... pa ...` 与下级表 `pt ... (pa ...)`；相等的是 `raw << 12` | 按页帧号读法写表项：`PageAddress << 12`。改后走表 `levels=4`、72/72 通过 |
| `pg resv unlink: ...` 后 GPU 取环页错误，或 `resv_unlink` 增长 | VidMm 静默释放装预留项的 level-1 表，没发 `NotifyEviction` | 看 `pg upd#` 的 Level 2 项是否被置无效；看 `resv_unlink`、`resv_relink_l2`、`linked_mask` | 有 KMD level-1 时接回（`resv_relink_l2`）；Level 3 或无 KMD level-1 时脱链：槽上没有在途作业的组挂起离槽，有在途作业的组留在槽上，见下文"进程退出时的预留区脱链" |
| 整机蓝屏 `0x119`（`VIDEO_SCHEDULER_INTERNAL_ERROR`）子类型 `0xD`，`Arg4` 落在预留区（`0x211000`、`0x2110c0` 一类地址），栈上有 `dxgmms2!VidSchiProcessHwQueuePageFaultedDpc` | 预留区上级项已写成无效之后，固件挂起组时把 CS 现场（tiler 堆上下文在预留区里）写回该 VM，落在不可达地址上，触发根级写页错误 | 找同一轮的脱链行与驱逐钩子行（前缀 `pg`，正文分别以 `unlink:`、`evict hook:` 起头），看两者与写表的时间次序；看 `mmu:`/`pagefault:` 行里的故障地址是否就是堆上下文地址 | 脱链按"清链接位 → 挂起槽上空闲组 → 写无效项"的次序做（`RkgResvUnlinkFirst`）。次序反过来时每次进程退出都可能出错 |
| `E vm: AS… AS_ACTIVE bit stuck …` 之后大批 `pg update`/`pg flush_tlb` 立刻返回、`resv_unlink` 不再增长 | MMU 已判无响应，AS 命令被跳过，页表仍然写进去但 TLB 失效没做 | 看 `as_flush_fail` 与 `retire: paging fence … held until the GPU reset` 行；看随后的 `tdr: ResetEngine` | 预期路径：等整卡复位重建 AS 后再报完成。不要按单条分页包失败处理 |
| 同一进程先有 `W pg resv unlink`，之后 `W sched: wddm group N has work but cannot bind yet: reservation NOT linked`，约 2.2 s 后 `W tdr: ResetEngine ... STATUS_UNSUCCESSFUL` | 进程销毁全部设备后再建设备，VidMm 复用 level-2 表页重建，页里留着 KMD level-1 指针。只比原值的判定把它当成记录重放，没有重新置位 | 按 pid 找 `pg resv unlink` 之后该进程的 `pg upd# ... lvl 2` 与 `lvl 3`，看 `pa` 是否与销毁前相同；看 `pg resv relink l2` 打的是哪一种（见下文"销毁全部设备后再建设备时组绑不上"） | 原值相同且链接位全置才算重放；链接位不全时全置并计 `resv_relink_l2` |
| `W pg resv root rebuilt but reservation unlinked: proc ... level 3 idx 0 written valid while 0/128 leaf tables are linked ...` | 根表项已重建，但预留区所在的 level-2 项没有经 UPDATE 改写，链接位不全，调度不会绑组。驱动只知道 level-2 表的物理地址，不读它，也不改位 | 往前找同一进程最近的 `pg upd# ... lvl 2` 与 `lvl 1`：看 Level 2 是否写过第 0 项、Level 1 是否覆盖第 1～128 项（预留区 `[0x200000, 0x10200000)` 时） | 这是没识别的重建顺序。保留整段日志，按该顺序补识别与主机单测用例 |
| `pg upd# ... leaf-level update ... falls into its KMD leaf-table reservation ...` | VidMm 写了 KMD 管理的预留区叶表范围；正常不应出现 | 看 `resv_leaf_write` 是否非 0；核对更新地址是否落在 `[ResvStart, ResvStart + ResvSize)` | 本模块只记录并按原样写，不能阻止；保留日志和计数，核对预留区边界与 KMD 叶表分配 |
| `pg update ignored: mode ... level ... entries ... n ...` | 更新模式不是 `CPU_VIRTUAL`，或层级 ≥ 4，或 PTE 指针为空 | 查 `QUERYSEGMENT4` 的 `PageTableUpdateMode` 和 `PAGETABLELEVELDESC`；查调用方的层级 | 修适配器能力或调用方；本模块不写任何项 |
| `pg update: paging buffer has no private data ... executed immediately` | `PagingBufferPrivateDataSize` 为 0，记录无处可放 | 查 `QUERYSEGMENT4` 的私有数据大小是否为 64 KiB | 修分页缓冲参数；临时行为是当场执行，功能不丢但失去延迟语义 |
| `insufficient` 持续增长，或分页包只执行了部分记录 | 一张表超过私有数据余量，按块重调；记录步进与消费端不一致时会在中途停下 | 看 `insufficient`、`records`、`executed`；核对记录头字节数与 `DataBytes` | 切块是正常行为；持续增长时查私有数据大小与记录头字节数 |
| `pg set_root: ... root seg ... off ...` 带 `W`，或走表 `root_pa=0` | `SetRootPageTable` 没来、上下文找不到，或根表地址不是段 0、未对齐、越过 40 位 | 看 `pg root:` 观察值、`F_ROOT`、`F_ROOT_OBSERVED`，以及 VM 里的根表字段 | DDI 根表优先；没有 DDI 值时改用 Level 3 观察值 |
| `pg update #n dropped: page table ... (pa ... when queued) now maps pa ...; VidMm took the CPU mapping away before this queued record ran (the page itself is still locked), nothing written`（COPY 为 `pg copy (destination\|source) #n dropped`） | 排队的记录执行时，保存的 CPU 地址已不再映射生成时锁住的那一页：VidMm 撤掉了这张表（或那个地址已映射到别的页）。硬件调度下强杀带在途工作的进程时出现 | 对照同一进程的 `pg destroy_process` 与系统队列 `system context submit fence` 行的先后；`bad` 同步增加 | 记录已作废、一项未写，属预期；页本身还锁着（结束这条记录时解锁）。同一活进程反复出现才说明 VidMm 在表还在用时撤了映射，需留现场 |
| `pg update dropped: lock token ... is already finished (duplicate record: re-executed, or a copy the OS resubmitted), nothing written`（COPY 为 `pg copy (destination)`、`pg copy (source)` 的同形行） | 执行端在旁表里查不到记录尾的令牌：这条记录已经结束——同一份记录被执行了两次，或是系统复制、重提交出来的副本（复位后的重放同理） | 看行尾的 `duplicate #<序号>`；对照同一 fence 的重提交行（`ddi: paging fence ... resubmission ...`） | 预期行为：作废、一项不写，不计 `bad`。分页风暴时每条一行 `D` |
| `pg pt lock: <原因>: the paging record is not queued (n=<序号>)` | 生成记录时锁不住目标页表页：地址不是页对齐的内核地址、分配不到 MDL、`MmProbeAndLockPages raised 0x...`、锁上之后换不出物理地址、`field MDL PFN[0] is ..., want pa >> 12 = ...`（锁住的不是页表那一页）、分配不到旁表项 | 看原因段与 `n=`；前 8 次 `E`，之后 `D` | 这一条不排队，改在 DDI 内当场写（见下两行）；页表页资源长期紧张时查非分页池与 MDL 配额 |
| `pg update: page table ... cannot be locked for the queued record: entries ... written in place inside the DDI instead (fallback #n)` | 同上，这条记录改走立即路径。进入 DDI 时与锁失败后各观测一次目标页的物理地址，两者相同才写 | `bad` 与 `immediate` 同步增加；`fallback #` 只增 | 退化路径但不丢功能。同一进程反复出现时查非分页池与旁表项分配 |
| `pg update: page table ... cannot be locked for the queued record and no longer maps the page it did when the operation started: entries ... not written (fallback #n)` | 锁不住，且两次观测到的物理地址不同（VidMm 在 DDI 期间已换掉这一页）：这一段一项不写 | `bad` 增加，`immediate` 不增加 | 这一段已作废，属预期；配对的 `pg pt lock:` 行同上 |
| `pg copy: page tables ... cannot be locked for the queued record: ... in place inside the DDI instead` / `... not copied (fallback #n)` | COPY 的两张表任一张锁不住：两张都还映射到开始时的页就在 DDI 内当场拷；任一张核对不过则整个 range 一项不写（只拷一半会留下源与目的不一致的页表） | `bad` 增加；`immediate` 只在当场拷时增加 | 同上；一个 range 一项都没拷时按同一进程的页表内容核对 |
| `pg exec: no system mapping for the locked page table pa ... (...): the record is dropped, nothing written (n=<序号>)` | 页锁住了，但无法建立系统映射（系统 PTE 或非分页内存不足）：这条作废、一项不写，不退回保存的 CPU 地址 | 前 8 次 `E`，之后 `D` | 预期是资源不足；反复出现时查系统 PTE 与非分页池 |
| `pg exec: lock token ... is in use by another path (a record is being executed and dropped at the same time, which the per-token serialisation rules out): the record is dropped without ending the lock, the holder ends it (n=<序号>)` | 令牌还在旁表里，但这一页正被另一条路径打开：这条不写、也不结束这把锁（解掉对方正在用的映射与 MDL，对方会写到已释放的内存），锁由持有者收尾 | 看行里的令牌，找同一令牌的 `pg exec`、`pg drop` 行；前 8 次 `E`，之后 `D` | 按"执行侧都在 `PagingLock` 下、丢弃侧各在自己的锁下"的不变量不该出现；出现时留档并按并发规则查这两条路径 |
| `pg drop: N locked page table(s) ended without their record being executed (M record(s) scanned)` | 丢弃路径（重提交跳过、队列拆除与复位窗口）结束了未执行的记录占的锁。生成函数写不下（多块续写）时**不该**出现：那时只结束没写进缓冲的那一条，不走这条行；若紧跟着同一令牌的 `already finished ... n <块长>`，说明生成端把已写进缓冲的记录的锁也结束了，那一块整块作废；`D` 级 | 与同一 fence 的重提交行、拆除行一起看 | 预期行为。`M` 小于这一包的记录条数说明记录长度不自洽、剩下几条由设备停止时的核对收尾 |
| `pg pt locks: N page table page(s) ended at <停止或卸载的原因> without their record being executed: the OS built the paging buffers holding those records and never submitted them (buffer batch below b; locked a, unlocked u, n ended this way so far)` | 设备停止或卸载时，批次号更早的分页缓冲里还有锁：系统建了那份缓冲、之后没提交，里面的记录永远不会执行（开发板实测每次停止 288～570 个，`pg counts` 的 `records − executed` 恰好是它的两倍）。`I` 级，属预期收尾 | 与同一轮的 `paging counts` 一起看：`records − executed` ≈ 2 × 这里的 `N`，说明每份缓冲是一条更新（带一把锁）加一条 `FLUSH_TLB` | 这条路径结束它们；`n` 每次停止累加，用来核对上一轮留下的锁确实都收在这里 |
| `pg pt locks: N page table page(s) of the paging buffer still open at <停止或卸载的原因> (batch b) ended as well` | 停止时还开着的那一份缓冲里也有锁：系统仍可能提交它，结束之后那些记录执行时按"已结束"作废、一项不写。`W` 级 | 正常路径上不该出现（系统每次换缓冲之前会先提交上一份）；出现时与同一轮的 `already finished` 行一起看 | 照旧结束，不把锁带过这次停止 |
| `pg pt locks: N page table page(s) still locked at <停止或卸载的原因> (locked a, unlocked b, next token t) and none of them belongs to a paging buffer (batch 0): a record path missed its unlock; ending them one by one` | 设备停止或卸载时在途计数不为零、而剩下的锁没有缓冲归属：取锁的路径没记批次（不该存在），属缺陷信号，由最后一次核对报出 | `a − b ≠ 0` 且上面两条 'I'/'W' 行都没有覆盖它 | 这里逐项解锁、释放；代价是那几个页表页在停止之前一直被锁着。把这一行的三个计数与最近的记录日志一起留档 |
| `pg pt unlock: token ... is still mapped at ... (open without close); unmapped before the pages are unlocked` | 结束一把锁时它的系统映射还开着：先解映射、再解锁（顺序反了会用到已释放的 MDL） | 看行里的令牌与地址，找对应的 `pg exec` 行 | 不该发生，属缺陷信号；先解映射是防御，功能不丢 |
| `pg update #n: process ... is gone ...; queued record dropped` | 排队的记录执行前进程已 `DestroyProcess` | 看 `proc_gone` 与 `pg destroy_process` 的先后 | 预期行为：该进程的页表不再使用，记录作废 |
| `pg exec: update record carries ... bytes ... skipped`；`pg exec: update record ... carries no record tail (page-table physical address + lock token); the saved CPU address is not trusted after the DDI, nothing written`（COPY 为 `carries no record tail (page-table physical addresses + lock tokens)`） | 记录头 `DataBytes` 与 `Num` 不一致，或记录没有带 v2 的尾（UPDATE 应为 `Num × 16 + 16`，COPY 为 32），生产端和消费端 ABI 不同 | 核对记录头字节数、记录步进与 `sizeof(DXGK_PTE)`；看 `DataBytes` 是否等于 `Num × 16 + 16` | 重建驱动与工具；旧格式（尾里只有物理地址）的记录不再被接受。记录路径只拒绝该条，后续继续 |
| `pg resv rewrite while still marked linked` | 整条预留区改写时 128 个链接位仍全置；有 KMD level-1 时是接回后的常态，没有时是漏识别或记录重放 | 查 `KmdL1Pa` 是否为 0；查 `resv_relink_l2` 和之前的脱链日志 | 有 KMD level-1 时按 `D` 处理；没有时核对静默释放识别 |

## 销毁全部设备后再建设备时组绑不上

现象：同一进程销毁全部设备后再建设备并提交，新组一直不能绑，约 2.2 秒后调度超时，复位后桌面恢复。与图形接口无关，任何进程照此顺序都会遇到。开发板上一个 Vulkan 应用在 `vkCreateDevice` 时三次复现三次。

日志原文（节选）：

```
I pg resv relink l2 #11: process FFFE6855F6E7010 (pid 0000000000001A44) level-2 idx 0 set invalid by VidMm (level-1 table silently freed, no NotifyEviction): entry rewritten to the KMD level-1 table pa 2fb1d2000, reservation stays linked (128/128)
W pg resv unlink: proc FFFE6855F6E7010 (pid 0000000000001A44) level 3 idx 0 set invalid by VidMm (level-2 table freed = no user mapping left in the first 512 GiB, silent, no NotifyEviction): reservation unlinked
W pg resv evict hook: process FFFE6855F6E7010 (pid 0000000000001A44) vm 18 AS2 active 0: unlinked (0/128 linked now); no groups on CSG slots, nothing to terminate
D pg upd#4153 queued: proc FFFE6855F6E7010 lvl 2 pt FFFFFF006A941000 (pa 52c00c000) idx 0 n 512 rep 0 init 1 evict 0 64k 0 prot 2 va 0 mode 0 alloc 0000000000000000 (none flags 0 excl 0) as 2
D   pte[0] flags 0 valid 0 seg 0 raw 0 pa 0
D pg resv relink l2: process FFFE6855F6E7010 level-2 idx 0 already points at the KMD level-1 table (record replay); not counted
W sched: wddm group 4115 has work but cannot bind yet: reservation NOT linked (process FFFE6855F6E7010), root 52c00a000 (vm 18); jobs stay pending, retried every round
W tdr: ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL
```

按现行代码，`pg resv unlink` 行与驱逐钩子行的级别是 `I`；没有组在槽上时，驱逐钩子行以 `nothing to suspend` 结尾。节选里这两行的级别与行尾以此为准。

原因：

- 销毁时 Level 2 第 0 项置无效，驱动把它改写成 KMD level-1 指针。随后 Level 3 第 0 项置无效，链接位清成 0。
- 重建时 VidMm 复用同一张 level-2 表页（`pa 52c00c000`），整表写入且第 0 项无效。页里仍是销毁前写的 KMD level-1 指针。
- 只比原值的判定看到原值相同就当记录重放，不置位。根表项随后写成有效，硬件页表已连通，但链接位一直是 0，调度不绑组。

检查方法：

1. 按 pid 找该进程的 `pg resv unlink`。
2. 在它之后找该进程的 `pg upd# ... lvl 2 ... idx 0` 与 `lvl 3 ... idx 0`，核对 `pa` 与销毁前是否相同。
3. 看紧接着的 `pg resv relink l2` 是哪一种日志。

处理：判定改为"原值相同且链接位全置才算重放"，在 `RkgResvLinkDecide` 里，主机单测 H20 按上面的顺序回放。

改后的判据（开发板实测通过）：同一位置改打下面这行，接着该进程的新组打 `I sched: wddm group N bound: ... (reservation linked)`，不再出现 `cannot bind yet: reservation NOT linked`。

```
I pg resv relink l2 #<n>: process <P> (pid <pid>) level-2 idx 0 set invalid by VidMm while the reservation was unlinked; the entry still held the KMD level-1 pointer pa <KMD level-1 pa> (level-2 table page reused after the unlink): reservation relinked (128/128)
```

## 进程退出时的预留区脱链

现象：进程拆除时，内核日志依次出现下面两行，随后是该进程的 `ddi: destroy context` 与 `ddi: destroy device`：

```
I pg resv unlink: proc … level 3 idx 0 set invalid by VidMm (level-2 table freed = no user mapping left in the first 512 GiB, silent, no NotifyEviction): reservation unlinked
I pg resv evict hook: process … (pid …) vm 5 AS2 active 1: reservation unlinked with group(s) on CSG slots: 1 idle group(s) suspended off their slots (not a fault; they bind again once the reservation is relinked), 0 kept with jobs in flight (an MMU fault on the reservation goes to the page-fault path), 0 kept for other reasons
```

日志原文在 `pg` 之后另有一个编号，这里省略。

出现条件：进程退出时，VidMm 先回收这个进程的全部用户映射，之后才逐个 `DestroyContext`。头 512 GiB 里最后一个用户映射消失时，
VidMm 把 Level 3 第 0 项写成无效，预留区随之脱链；这时进程的组仍在 CSG 槽上，但已没有在途作业。拆除顺序见
[dxgkrnl 的其它规则](../../../external/dxgkrnl/other.md)的"拆除顺序"一行。

驱动的处理（`RkgGroupVmUnlinked`，`driver/group.c`；判定 `RkgResvGroupDecide`，`driver/resvlink.h`）：

| 槽上的组 | 处理 | 日志 |
|---|---|---|
| 没有在途作业的 WDDM 组 | 按普通挂起离槽，不判出错。离槽后有新作业时，绑槽要等预留区重新链接 | 计入驱逐钩子行的 `idle group(s) suspended` |
| 有在途作业 | 留在槽上，不抢先判出错。GPU 真访问预留区时 MMU 报页错误，由页错误路径判 `FATAL_FAULT` | `W sched: group <n> (vm <v>) kept on CSG <s> after the reservation unlink: <k> job(s) in flight; …` |
| 已有挂起请求在等确认，或不是 WDDM 组 | 留在槽上 | `I sched: group <n> (vm <v>) kept on CSG <s> after the reservation unlink: …` |
| 门或硬件不可用，挂起没有发出 | 留在槽上，由复位或 `DestroyContext` 收掉 | `I sched: group <n> (vm <v>) kept on CSG <s> after the reservation unlink: no suspend sent (…)` |

原因：脱链只说明预留区不可达，GPU 不一定访问它。把脱链当页错误处理时，拆除路径每个进程都会写 `FATAL_FAULT` 行：
开发板实测 OpenCL Math 两段各 106 个子测试全过，每段仍有 6 行
`W sched: group … on faulting VM …: FATAL_FAULT (faulted fence 0, none in flight)`，括号里写明没有在途作业。

检查方法：

1. 看两行是不是同一 pid、同一个 VM。
2. 看后面几毫秒内是否出现同一进程的 `ddi: destroy context` 与 `ddi: destroy device`。按这个顺序出现就是拆除路径。
3. 进程退出时仍有 `FATAL_FAULT` 行：先核对驱动版本；版本正确时看前面有没有 `kept on CSG … job(s) in flight` 与
   `E mmu:` 行，有就是脱链之后 GPU 真访问了预留区，按[页错误处理](../../recovery/page-faults/README.md)查。
4. `FATAL_FAULT` 出现在运行中、前面没有 `pg resv unlink` 时是真页错误，按页错误处理查。

处理：拆除路径的这两行不处理。要判断有没有真实故障，看计数行的 `pagefault`、`tdr_flushed` 与 `tdr/reset`，它们都为 0
就只是拆除。

## 分页缓冲放不下的 0xC01E0001 不写 W 行

现象：一张页表记录放不进分页缓冲余量时，`BuildPagingBuffer` 返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`（`0xC01E0001`）。这一码不写日志：一帧复杂场景下不会刷出大量 `W ddi: BuildPagingBuffer -> 0xc01e0001`。

出现条件：驱动把一张放不下的表按余量切块，返回这个码并写 `MultipassOffset` 记进度，系统换更大的缓冲重调。切块是正常行为，判读见上表"`insufficient` 持续增长"一行。

为什么无害：系统只接受 `STATUS_SUCCESS` 与这一码两个返回码。计数器 `insufficient` 在数它，进 0xE01 的 `paging` 块。

处理：不处理。`BuildPagingBuffer` 的其它非成功返回码照旧写 `W ddi: BuildPagingBuffer -> 0x<码>` 行；其它 DDI 的非成功返回码照旧写 `W`。

## 通用检查顺序

1. 确认驱动与工具版本一致；记录头的 `DataBytes` 不对时先重建两端。
2. 取第一条 `pg upd#` 和对应的 `pte[...] raw ... pa ...`，确认段号、页帧号和层级。
3. 用 0xE02 走表，比较 `table_pa[]`、`desc[]` 和 `out_pa`；先看 `levels` 停在哪一级。
4. 读停止设备时的 `paging counts`，确认 `records == executed`、`pte_written` 与操作数相符；同一段日志里不该有 `pg pt locks:` 行，有就是漏了解锁（见上表）。
5. 涉及预留区时，比较 `resv_start`、`linked_mask`、`kmd_leaf_pa` 与接回、脱链日志。
