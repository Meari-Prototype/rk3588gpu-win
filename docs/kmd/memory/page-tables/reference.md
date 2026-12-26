# GPU 页表与分页操作的接口

本文件列出本模块的 DDI、分页记录、诊断接口、计数器和日志。

## DDI

| DDI | IRQL | 行为 | 返回 |
|---|---|---|---|
| `DxgkDdiCreateProcess` | PASSIVE | 建进程对象与 VM 簿记；非系统进程预留 256 MiB，再分 128 张 KMD 叶表与 1 张 KMD level-1 表 | 成功，或进程/VM 对象分配失败时 `STATUS_NO_MEMORY` |
| `DxgkDdiDestroyProcess` | PASSIVE | 标进程魔数失效、清链接位、放进程持有的 VM 引用 | `STATUS_SUCCESS` |
| `DxgkDdiSetRootPageTable` | PASSIVE | 经上下文找到进程与 VM，记根表物理地址与项数；DDI 来源优先 | 无返回值 |
| `DxgkDdiGetRootPageTableSize` | 任意 | 返回 `NumberOfPte × 8`；4 级根表通常 4 KiB | 字节数 |
| `DxgkDdiBuildPagingBuffer` | PASSIVE | 按操作生成记录或当场执行 | `STATUS_SUCCESS` 或 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` |

- 系统只接受 `STATUS_SUCCESS` 与 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` 两个返回码，其它码当致命错误，见[分页包](../../../external/dxgkrnl/paging-segments.md#分页包)。
- `CreateProcess` 的预留失败不致命：进程照建，日志和计数记录失败。
- `DestroyProcess` 不立即释放叶表；叶表随 VM 最后一个引用释放时归还。
- `SetRootPageTable` 的 `Address.SegmentId != 0`、地址不对齐或越过 40 位时记 'W'，仍照记。

## `BuildPagingBuffer` 的操作

| 操作 | 本模块做什么 |
|---|---|
| `UPDATE_PAGE_TABLE` | 校验后锁住目标页表页、写记录或当场执行；按余量切块（写不下时返回 `INSUFFICIENT_DMA_BUFFER`，只结束没写进缓冲的那一条的锁）；`Repeat` 复制 1 项 |
| `COPY_PAGE_TABLE_ENTRIES` | 每个 range 一条记录，附加数据只有记录尾（锁住目的与源两页）；执行时才读源表 |
| `FLUSH_TLB` | 写一条记录或当场执行；只在该 VM 占 AS 时做 LOCK/FLUSH/UNLOCK |
| `MAP_APERTURE_SEGMENT` / `UNMAP_APERTURE_SEGMENT` | 应答光圈段的映射与撤下，当场写 `vop_mmu` 页表 |
| `NOTIFY_RESIDENCY` | 只更新分配的驻留簿记，无硬件动作 |
| 其它操作 | 记日志、计数，按空操作返回 `SUCCESS` |

- 立即执行判据是 `pDmaBuffer == NULL`；没有私有数据区时也当场执行并记 'E'，避免分页一直等待。
- 锁不住目标页表页时这条记录不排队，改在 DDI 内当场写这一段并仍回 `STATUS_SUCCESS`（计 `bad`，见 design.md 的"记录执行时的页表访问"）。
- `COPY_PAGE_TABLE_ENTRIES` 的源、目的地址按 `CPU_VIRTUAL` 模式解释成 CPU VA；不是内核 VA 就拒绝。

## 分页记录

字段定义见 `driver/wddmif.h` 的 `RKG_PAGING_REC`。

| 字段 | 含义 |
|---|---|
| `Op` | `RKG_POP_*`，值取 `DXGK_BUILDPAGINGBUFFER_OPERATION` |
| `Flags` | `RKG_PRF_NEED_AS_FLUSH`、`RKG_PRF_REPEAT`、`RKG_PRF_INITIAL_UPDATE`；高 16 位私有（`RKG_PG_RF_NOTIFY_EVICTION`、`RKG_PG_RF_PT_PA`） |
| `hProcess` | `BuildPagingBuffer` 传入的进程句柄原样 |
| `CpuVirtual` | 目标页表 CPU 地址；COPY 时是目的页表。只在生成时的 DDI 里可信，执行时只用来核对表是否已撤 |
| `StartIndex` | 起始 PTE 序号；COPY 时是目的起始号；FLUSH 时是根表 `SegmentOffset` |
| `Num` | 项数；FLUSH 时是 `End − Start`；TRANSFER/FILL 时是字节数 |
| `FirstPteVirtualAddress` | 首批 PTE 覆盖的首 GPU VA；COPY 时是源页表地址；FLUSH 时是起始 VA |
| `DriverProtection` | `RKG_PROT_*`；COPY 时是源起始号；FLUSH 时是根表 `SegmentId` |
| `Level` | 0 = 叶表；`>= 1` = 上级表 |
| `DataBytes` | 紧随其后的附加数据字节数；UPDATE 是 `Num × 16 + RKG_PG_TAIL_UPDATE_BYTES`（`Repeat` 时 `16 + 16`）；COPY 是 `RKG_PG_TAIL_COPY_BYTES` = 32（只有记录尾） |
| `Pte[1]` | 变长附加数据，8 字节对齐；UPDATE 的 PTE 之后、COPY 的开头是记录尾，由 `RKG_PG_RF_PT_PA` 标明，字段见下一节 |

- 记录头 64 字节；整条 = 64 + `DataBytes`。
- DMA 缓冲每条记录写 8 字节令牌 `{Op, RecBytes}`。
- 执行端按 `DmaBufferSize / 8` 计算条数，按前一条的 `RecBytes` 步进。
- 分页包按原 fence 重放，见[分页包](../../../external/dxgkrnl/paging-segments.md#分页包)；UPDATE 重写同值 PTE 无副作用。系统复制或重提交出来的副本由记录尾的锁令牌识别：令牌查不到即已结束，整条作废、一项不写。

## 记录尾与页表锁

记录尾在附加数据的末尾，计入 `DataBytes`，`Flags` 置私有位 `RKG_PG_RF_PT_PA`。64 位字按顺序排，物理地址在前、锁令牌在后。

| 操作 | 记录尾 | 字节数 | 备注 |
|---|---|---|---|
| UPDATE | `{目标表 PA, 目标锁令牌}` | `RKG_PG_TAIL_UPDATE_BYTES` = 16 | 物理地址取在锁页之后（同一次观测）；令牌 0 = 没锁上 |
| COPY | `{目的表 PA, 源表 PA, 目的令牌, 源令牌}` | `RKG_PG_TAIL_COPY_BYTES` = 32 | 两张表各一把锁，结束任一张都按整条作废处理 |

- 两个宏在 `driver/wddmif.h`，与 `driver/paging.c` 的生成端、执行端共用一份定义。
- 旁表在 `GPU_DEVICE` 上：`PgPtLock`（`KSPIN_LOCK`）、`PgPtList`（链）、`PgPtNextToken` / `PgPtLocked` / `PgPtUnlocked` / `PgPtInFlight`（`volatile LONG64`）。链上的项是 `driver/paging.c` 的私有类型 `RKG_PG_PTLOCK`，字段 `{Link, Token, Pa, Mdl, Map}`：`Mdl` 是生成时 `MmProbeAndLockPages` 锁住的单页 MDL，`Map` 是打开期间的系统映射（`RkgPgPtOpen` 建、`RkgPgPtClose` 解），`Pa` 是锁住那一刻的物理地址。
- 记录尾只放令牌、不放指针：私有数据会被系统复制或重提交，字节里放指针会在副本上重复解锁。令牌由 `PgPtNextToken` 单调发放、永不复用，旁表里查不到 = 那条记录已经结束（重复执行、重提交的副本、复位后的重放）。

三个计数在 `GPU_DEVICE` 上，不进 `RKG_PGC`，主机测试直接读：

| 计数 | 含义 |
|---|---|
| `PgPtLocked` | 累计锁住的页表页数（生成记录时加） |
| `PgPtUnlocked` | 累计结束的锁数（执行完、作废、丢弃路径都算） |
| `PgPtInFlight` | 在途 = 已锁 − 已解锁；设备停止时核对归零，不为零写一行 'E' 后逐项结束 |

两个导出（`driver/wddmif.h` 声明，`driver/paging.c` 实现，都 ≤ DISPATCH）：

| 导出 | 参数 | 行为 | 返回 |
|---|---|---|---|
| `RkgPagingDropRecords` | `Dev`、记录的字节范围（`PrivData`、`PrivBytes`）、同一范围的 DMA 令牌字节数（`DmaBytes`） | 按执行端同一规则步进，按记录尾的令牌结束未执行的记录占的锁；幂等（执行过的查不到令牌）；记录长度不自洽时提前停（剩下的由设备停止时的核对收尾） | 扫过的记录条数 |
| `RkgPagingPtLocksDrain` | `Dev`、停止或卸载的原因文字 `Why` | 在途不为零时写一行 'E'（带三个计数与原因），把旁表里剩下的逐项解锁、释放；为零时什么都不做 | 无 |

- `RkgPagingDropRecords` 只给"这些记录以后不会再执行"的路径用。调用点：`driver/ddi_submit.c` 的重提交跳过（`RkgRetirePagingResubmit` 为真）、`driver/submit.c` 的 `RkgJobFree`（系统上下文的私有命令表）。
- 不调用的地方：生成函数写不下时（`INSUFFICIENT_DMA_BUFFER`，VidMm 照常提交当前缓冲，只对没写进缓冲的那一条 `RkgPgPtUnlock`）；`ddi_submit.c` 的分页包遍历与 `hwq_exec.c` 的 `RkgHwqRunPagingTable` 两处遍历中断（本函数停在同一条长度检查上，无操作；令牌由 `RkgPagingPtLocksDrain` 收回）。判据与逐处理由见 [design.md](design.md) 的"记录执行时的页表访问"与 `driver/paging.c` 第 2.9 节节首。
- `RkgPagingPtLocksDrain` 在 `GpuShutdownTeardown`（停止设备）与 `RkgDxgkRemoveDevice`（卸载）各调一次。

## Escape 0xE02 走表

结构与大小见共享头 `driver/rk3588gpu_wddm.h`。

| 项 | 内容 |
|---|---|
| 输入 | `rkgpu_pt_walk_in{va, flags, reserved}`，16 字节 |
| 输出 | `rkgpu_pt_walk_out`，144 字节：根表物理地址、预留区、四级表地址与描述符、KMD 叶表地址与 PTE、结果物理地址、级数、flags、AS 信息 |
| 权限 | 管理级；必须带创建设备的 `hDevice` |
| 作用域 | 创建该设备的进程地址空间 |

- flags 包括 `ROOT`、`IN_RESV`、`KMD_LEAF`、`LINKED`、`AS_BOUND`、`READ_FAIL`、`MAPPED`、`ROOT_OBSERVED`、`KMD_L1`。
- 走表由 `vm.c` 的 `RkgVmWalkGpuVa` 读物理页完成；进程事实取自 `RkgProcessQueryPt`。
- `RkgProcessQueryPt` 返回根表、预留区、叶表物理地址与叶描述符快照；`LinkedMask` 只给前 32 张。

## 分页缓冲与适配器能力

| 项 | 值 |
|---|---|
| 分页缓冲段 | 0 |
| 分页缓冲大小 | 4096 字节 |
| 分页私有数据大小 | 64 KiB |
| `PageTableLevelCount` | 4 |
| `PageTableUpdateMode` | `CPU_VIRTUAL` |
| 页表大小 / 对齐 | 4096 / 4096 字节 |
| 页表段号 | 0 |
| 大页 / 64 KiB 页 | 不支持 |

- 64 KiB 私有数据可放一条 512 项的 UPDATE（64 + 8192 字节）。
- 分页缓冲参数由 `QUERYSEGMENT4` 报告。

## 计数器

名称和口径见 `RKG_PGC` 枚举。

| 名称 | 含义 |
|---|---|
| `immediate` | `pDmaBuffer == NULL` 当场执行的次数 |
| `records` | 写进私有数据的记录条数 |
| `executed` | `RkgPagingExecute` 执行的记录条数 |
| `insufficient` | 返回 `INSUFFICIENT_DMA_BUFFER` 的次数 |
| `pte_written` | 写出的页表项数（UPDATE + COPY） |
| `bad` | 参数不合法或写无效项的操作数 |
| `reserved_hits` | Level 1 更新覆盖预留区的操作数 |
| `evict_notify` | 带 `NotifyEviction` 的更新操作数 |
| `process_created` / `process_destroyed` | 进程对象建/毁次数 |
| `resv_ok` / `resv_fail` | 预留成功/失败次数 |
| `set_root` | `SetRootPageTable` 调用次数 |
| `dc_clean` | DC 清理调用次数 |
| `resv_rewrite` | 执行时改写预留项的记录数 |
| `resv_unlink` | 预留区脱链次数 |
| `resv_leaf_write` | VidMm 写 KMD 叶表范围的次数（应为 0） |
| `leaf_alloc` / `leaf_free` / `leaf_fail` | KMD 叶表分配张数、释放张数、失败进程数 |
| `excl_mismatch` | 独占分配映进别的进程的次数（只记 'E'，按原样写） |
| `halloc_ours` / `halloc_foreign` / `halloc_null` | 叶级更新的 `hAllocation` 是本驱动分配、外来句柄、为空的操作数 |
| `as_flush` / `as_flush_fail` | AS 刷新成功/失败次数 |
| `root_as_update` | 根表落到已占 AS 的次数 |
| `proc_gone` | 执行时进程已失效的记录数 |
| `kobj_map` / `kobj_unmap` / `kobj_fail` | 内核对象映射、解除映射、映射失败次数 |
| `resv_relink_l2` | Level 2 静默释放后接回 KMD level-1 的次数 |

- 前 14 项进 0xE01 的 `paging` 块；其余只进 `RKG_DIAG` 和停止设备时的日志。
- `op[]` 计 `BuildPagingBuffer` 调用次数，包含 multipass 重调。
- 页表锁的三个计数（`PgPtLocked`、`PgPtUnlocked`、`PgPtInFlight`）不在这个枚举里，见上一节"记录尾与页表锁"；停止设备时的那一行 'E' 把它们一起写出。

## 日志

以下前缀取自 `driver/paging.c` 的 `GpuLog` 调用。

| 日志 | 含义 |
|---|---|
| `pg upd#<n> queued/immediate: ...` | 一次 UPDATE 的完整参数；前 32 次 `I`，之后 `D` |
| `pte[i] flags ... valid ... seg ... raw ... pa ...` | 前 3 项 PTE 的原值和翻译结果 |
| `pg resv rewrite #...` | 预留项已改写成 KMD 叶表描述符 |
| `pg resv relink l2 #...` | Level 2 项已接回 KMD level-1 |
| `pg update #<n>: process <P> level-2 pt <pt> idx <i> va <va> is not the table that covers the reservation at <起点>: ...` | Level 2 记录的下标盖住预留区所在项，但它写的是别的 512 GiB 的 level-2 表：照 VidMm 给的值写，链接位不变。前 32 次 `I`，之后 `D` |
| 脱链行：前缀 `pg`，正文以 `unlink:` 起头（`proc ... level N idx M set invalid by VidMm ... reservation unlinked (groups on CSG slots were handled before the entry was written)`） | 预留区脱链；组已在写无效项之前处理完 |
| 脱链之前的驱逐钩子行：前缀 `pg`，正文以 `evict hook:` 起头（`reservation about to be unlinked with group(s) on CSG slots: ...`） | 脱链之前处理槽上的组：挂起离槽数、因有在途作业留槽数、因其它原因留槽数；有组留槽时记 `W` |
| `pg update`/`pg flush_tlb: ... LOCK/UNLOCK [va, +size): 0x… (TLB not invalidated: the paging fence waits for the GPU reset)` | 页表已写而 TLB 失效没做成：该分页包压到整卡复位之后报完成。MMU 已判无响应而跳过时记 `D`，超时记 `E` |
| `retire: paging fence N held until the GPU reset: ...` | 压住的分页 fence 与记录数；同一轮复位之前只第一个包记 `W`，其余 `D` |
| `tdr: retire table flushed (N entries, M paging fence(s) held for the reset) ...` | 整卡复位清退役表，随表放掉压住的分页包 |
| `hwq: system context submit fence N: M record(s) left the TLB stale ...` | 硬件队列路径上 TLB 失效没做成；这条路径不压进度栅栏，只记第一次并计数 |
| `pg resv evict: ...` | 收到涉及预留区的 `NotifyEviction` |
| `pg root: ...` / `pg set_root: ...` | 根表观察值和 DDI 根表 |
| `pg copy_pte: ...` / `range ...` | COPY 的 range 数与逐 range 地址 |
| `pg aperture_map/unmap #...` | 光圈段 MAP/UNMAP 的写表与撤下 |
| `pg process ... released: ...` | 叶表已归还 |
| `pg dc-clean(mdl): ...` | MDL 清洁备选失败，退回主路 |
| `pg update rejected/ignored: ...` | 参数不合法，未写任何项 |
| `pg update rejected: pt %p idx %llu n %llu level %u ptes %p (nothing written; error line %ld)` | 执行 UPDATE 记录时参数不合法，未写任何项 |
| `pg update: level-1 pt %p idx %llu does not match va %llx; reservation rewrite skipped for process %p (error line %ld)` | level-1 下标与首项 VA 对不上，预留项不改写 |
| `pg update: %u of %llu entries unsupported/out of range, written as invalid (pt %p idx %llu level %u; error line %ld)` | 有项段号不认识或越界，写成无效项 |
| `pg copy rejected: dst %p[%llu] src %p[%llu] n %llu (nothing written; error line %ld)` | COPY 记录的地址不是内核 VA 或下标越界 |
| `pg pt lock: <原因>: the paging record is not queued (n=<序号>)` | 生成记录时锁不住目标页表页（不是页对齐的内核地址、没有 MDL、`MmProbeAndLockPages` 抛异常、锁上之后换不出物理地址、锁住的 MDL 的 `PFN[0]` 与物理地址不符、旁表项分配不到）：这条不排队、改为当场写；前 8 次 `E`，之后 `D` |
| `pg pt lock: page table %p: field MDL PFN[0] is %llx, want pa >> %u = %llx (MmGetPhysicalAddress %llx, page-aligned %u): the locked page is not the table page, the paging record is not queued (n=%ld)` | 上一行的一种原因：锁住的不是页表那一页（或物理地址不是页对齐），解锁、释放 MDL 后改为当场写；不该出现 |
| `pg update: page table %p cannot be locked for the queued record: ... written in place inside the DDI instead (fallback #<n>)` | 锁不住的退路：已在 DDI 内当场写这一段（计 `bad` 与 `immediate`） |
| `pg update: page table %p cannot be locked for the queued record and no longer maps the page it did when the operation started: ... not written (fallback #<n>)` | 锁不住的退路：两次观测到的物理地址不同，这一段一项不写 |
| `pg copy: page tables %p -> %p cannot be locked for the queued record: ... in place inside the DDI instead (fallback #<n>)` | COPY 的同一对退路行（后一行把 `copies ... in place` 换成 `not copied`，两张表没有全部核对通过） |
| `pg update #<n> dropped: page table <pt> (pa <pa> when queued) now maps pa <pa>; VidMm took the CPU mapping away before this queued record ran (the page itself is still locked), nothing written ...` | 保存的 CPU 地址已不映射记录里的物理地址（表已被 VidMm 撤掉）：作废、一项不写，计 `bad`；COPY 为 `pg copy (destination)`、`pg copy (source)` 的同形行 |
| `pg update dropped: lock token <t> is already finished (duplicate record: re-executed, or a copy the OS resubmitted), nothing written ...` | 令牌不在旁表里：重复执行或系统重提交的副本，作废、一项不写，行尾 `duplicate #<序号>`；'D' 级 |
| `pg exec: no system mapping for the locked page table pa <pa> (<va>): the record is dropped, nothing written (n=<序号>)` | 锁住的页无法建立系统映射：作废、一项不写（不退回 CPU 地址）；前 8 次 `E`，之后 `D` |
| `pg exec: lock token <t> is in use by another path (...): the record is dropped without ending the lock, the holder ends it (n=<序号>)` | 令牌在旁表里但这一页正被另一条路径打开（不该发生）：不写、也不结束这把锁，锁由持有者收尾（`RKG_PG_PT_BUSY`）；前 8 次 `E`，之后 `D` |
| `pg drop: <n> locked page table(s) ended without their record being executed (<m> record(s) scanned)` | 丢弃路径结束的锁数与被扫过的记录条数；'D' 级 |
| `pg pt unlock: token <t> is still mapped at <地址> (open without close); unmapped before the pages are unlocked` | 打开之后没关上就结束锁：先解映射再解锁；不该发生，'W' 级 |
| `pg pt locks: <n> page table page(s) still locked at <停止或卸载的原因> (locked <a>, unlocked <b>, next token <t>): a record path missed its unlock; ending them one by one` | 设备停止或卸载时在途计数不为零：有记录路径漏了解锁，逐项结束；'E' 级 |

- 上面四条执行错误行共用一个序号：前 8 次 'E'，之后 'D'，`error line` 是该序号。

- 前 8 条 `W`/`E` 用原级别，之后降为 `D`，用于限频。
- `pg upd#` 每个 UPDATE 操作只记一次，multipass 重调不重复。
