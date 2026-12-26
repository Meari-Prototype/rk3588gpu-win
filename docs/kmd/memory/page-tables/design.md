# GPU 页表与分页操作的设计

本文件写页表怎么写入、分页记录怎么生成与执行、KMD 叶表怎么维护。页表格式和外部规则见 [platform.md](platform.md)。

## 概述

| 对象 | 分配者 | 本驱动怎么访问 | 表项写者 |
|---|---|---|---|
| VidMm 的各级页表与用户叶表 | VidMm | `PageTableAddress.CpuVirtual`（`CPU_VIRTUAL` 模式） | 本驱动经 `UPDATE_PAGE_TABLE` 写，VidMm 也写 |
| 进程预留区的 KMD 叶表 | 本驱动，表页缓存 | 内核写合并映射 `LeafCpu[]` | 本驱动直接写 |
| 进程预留区的 KMD level-1 表 | 本驱动，表页缓存 | 内核写合并映射 `KmdL1Cpu` | 本驱动在 `CreateProcess` 预填，此后不变 |

- VidMm 的页表页由 VidMm 分配和回收，本驱动不释放。
- 每进程预留区 256 MiB，按 2 MiB 对齐，内部放 128 张 KMD 叶表与 1 张 KMD level-1 表。
- KMD 叶表页共 512 KiB/进程；叶表页是写合并映射，写完 PTE 后不做 DC 清理。
- 驱动不建用户地址空间的页表树：页表页由 VidMm 分配，本模块只按 `DXGK_PTE` 写描述符。

## KMD-MEM-PT-PROC 进程对象与根表

- `CreateProcess` 建进程对象与 VM 簿记；非系统进程在 `DxgkCbReserveGpuVirtualAddressRange` 中预留 256 MiB，`AllowUserModeMapping = 0`，起点由 VidMm 选。时机与大小口径见[预留区](../../../external/dxgkrnl/paging-segments.md#预留区)。
- 预留成功后一次分 128 张 KMD 叶表；任一张失败则已分的全还，进程照建但没有 CSF 内核对象。
- `DestroyProcess` 标进程魔数失效、清预留区的链接位、放进程持有的 VM 引用。它不立即释放叶表；叶表随 `RkgProcessRelease` 在 VM 最后一个引用释放时归还。
- `DestroyProcess` 的编排在 `driver/ddi_misc.c` 的 `RkgDxgkDestroyProcess`（L4）：`paging.c` 的前半 `RkgPgDestroyBegin`（查句柄、计数、魔数失效、虚拟机进程的退出清理、链接位全清）→ 持 `PagingLock`：摘出活进程表（`paging.c` 的 `RkgPgProcLiveRemove`）→ 清本进程的视频作业（`vid_reset.c` 的 `RkgVidJobPurge`）→ 还影子页表（`vmmu.c` 的 `RkgVidShadRelease`）→ 放锁 → 拆 VM（`vm.c` 的 `RkgVmProcessDestroy`）。两段原型在 `driver/pgproc.h`。编排放在 L4 是因为 `ddi_misc.c` 向下调 `vid_reset.c`、`vmmu.c`、`vm.c`、`paging.c` 不成环，`paging.c` 因此不点名调视频、不包含 `video.h` 与 `vmmu.h`；"进程销毁通知"不进 `RKG_PG_HOOKS`，由编排直接调。普通进程的组在 `DestroyProcess` 之前已随上下文销毁，要在这里终止组的只有虚拟机进程：`RkgPvVmWorkerCleanup`、`RkgPvVmGuestTeardown` 留在 `paging.c` 的前半里，组终止照旧经 `RKG_PG_HOOKS.GroupsTerm`——它们与来宾快照、工作者进程锁、`RkgPvVmLifeAction` 的动作位交织，拆开要对外暴露 4 个函数的协议，留在原处逐字保住次序。
- `SetRootPageTable` 经 `hContext → 设备 → 进程 → VM` 记根表物理地址与项数；DDI 来源优先。`Address.SegmentId != 0`、地址不对齐或越过 40 位时记一行 'W'，仍照记。
- 根级（Level 3）UPDATE 执行完后，把目标表物理地址记为观察值；DDI 没给过根表时，观察值经 `RkgVmSetRoot` 落到 VM。
- `GetRootPageTableSize` 返回 `NumberOfPte × 8`；4 级根表通常 4 KiB。
- 分页进程是 VidMm 用来执行分页操作的那个进程，它的页表由本驱动在需要时先建好。

## KMD-MEM-PT-EMIT 记录生成与格式

### 记录的格式与写入口

- `RkgPgEmit` 把一条记录写进 `pDmaBufferPrivateData`，同时在 DMA 缓冲写 8 字节令牌 `{Op, RecBytes}`；私有数据指针与 DMA 缓冲指针一起前移，余量相应减。
- 记录 = 64 字节头 + 附加数据。整条字节数由 `RKG_PAGING_REC_BYTES` 算，令牌占 `RKG_PAGING_DMA_TOKEN_BYTES`；写出去的 `RecBytes` 与提交端读回的步进用同一公式。
- 记录条数 = `DmaBufferSize / 8`。记录在私有数据里首尾相接，步进 = 上一条的整条字节数。
- 私有数据余量不够时返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`（`0xC01E0001`），调用者把已写进度记进 `MultipassOffset`，dxgkrnl 换缓冲重调。
- 多块续写的语义：返回这个码时 VidMm **照常提交当前缓冲**，缓冲里已写进的记录照常执行，再换一块缓冲、按 `MultipassOffset` 续写同一个操作。原文 "for a given requested paging operation that fills multiple paging buffers, the scheduler calls the driver's DxgkDdiSubmitCommand function multiple times for each partial paging buffer to submit each buffer independently" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_buildpagingbuffer.md:83]`；示例代码的注释 "If STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER, submit the current paging buffer to the scheduler to let the GPU start working on a partial transfer."（同文件 :225-230）。因此生成函数返回这个码时只结束**没写进缓冲的那一条**记录的锁（`RkgPgEmit` 失败时缓冲与参数一字节不动），已写进的记录照常持锁，等执行时结束。开发板上 level 2 的 512 项拆成 284 + 228 两块时，若把前一块的锁也结束，执行时报 `pg update dropped: lock token ... is already finished ... level 2 idx 0 n 284`，[0, 1 GiB) 的 level-1 表项没写，GPU 停止响应。
- 一张表的项数超过私有数据余量时按余量切块，`MultipassOffset` 记住已写项数。
- `insufficient` 计数只记这个返回码，不写 'W'；切块是正常行为。

### 各操作的记录生成

- `UPDATE_PAGE_TABLE`：`RkgPgBuildUpdate` 校验更新模式、层级和 PTE 指针，按余量定本次写几项，再交给 `RkgPgEmit`。`Repeat` 置位时记录只带 1 项 PTE，执行时复制到 `Num` 项。
- 生成记录之前先锁住目标页表页（`RkgPgPtLock`）：`IoAllocateMdl` + `MmProbeAndLockPages(Mdl, KernelMode, IoModifyAccess)`，COPY 锁目的与源两页，锁住之后才写记录。锁不住（地址不是页对齐的内核地址、MDL 或旁表项分配不到、`MmProbeAndLockPages` 抛异常、锁上之后换不出物理地址、锁住的 MDL 的 `PFN[0]` 不是 `物理地址 >> PAGE_SHIFT`）时这条不排队：在 DDI 内核对保存的 CPU 地址仍映射本次操作开始时看到的那一页，再按立即路径当场写这一段（`Queued = FALSE`、令牌 0）。退路与取舍见"记录执行时的页表访问"。
- 记录尾（v2）：UPDATE 记录在 PTE 之后带 `{目标表物理地址, 锁令牌}`（16 字节，`RKG_PG_TAIL_UPDATE_BYTES`），COPY 记录带 `{目的表 PA, 源表 PA, 目的令牌, 源令牌}`（32 字节，`RKG_PG_TAIL_COPY_BYTES`）。物理地址取在锁页之后（同一次观测），两个宏在 `driver/wddmif.h`，记录格式与执行端共用一份定义。尾计入 `DataBytes`，`Flags` 置私有位 `RKG_PG_RF_PT_PA`。用途见"记录执行时的页表访问"。
- `COPY_PAGE_TABLE_ENTRIES`：`RkgPgBuildCopy` 每个 range 一条记录，附加数据只有记录尾。生成时不读源表；同一分页包里前面的更新能在执行时影响这次拷贝。
- `FLUSH_TLB`：`RkgPgBuildFlushTlb` 写一条记录，与前面的页表写保持顺序。
- `MAP_APERTURE_SEGMENT` / `UNMAP_APERTURE_SEGMENT`：经 `RKG_PG_HOOKS.Aperture` 交 `driver/dispout_core.c` 的 `RkgDispPagingAperture` 应答光圈段的映射与撤下，当场写 `vop_mmu` 页表。
- `pDmaBuffer == NULL` 时生成函数当场调执行函数，分页进程页表初始化采用这条路径。
- 没有私有数据区时也当场执行并记 'E'，避免分页一直等待。
- `InitialUpdate` 只记日志，不改变执行路径。

## KMD-MEM-PT-UPD 执行与提交分派

### 一次页表更新的执行路径

1. dxgkrnl 调 `DxgkDdiBuildPagingBuffer`（`RkgDxgkBuildPagingBuffer`），操作是 `DXGK_OPERATION_UPDATE_PAGE_TABLE`。
2. `RkgPgBuildUpdate` 校验后写记录（写之前先锁住目标页表页）；`pDmaBuffer == NULL` 时当场执行。
3. 分页包提交后，在分页锁下按令牌数遍历私有数据，逐条调 `RkgPagingExecute`：软件调度时在 `DdiSubmitCommandVirtual` 里；硬件调度时由 `driver/hwq_exec.c` 的 `RkgHwqRunPagingTable` 执行系统上下文硬件队列的提交（调度线程执行暂存的副本，或 PASSIVE 提交时当场执行）。
4. `RkgPagingExecute` 先核对记录携带的附加数据长度，再按 `Op` 分派到与立即路径共用的执行函数。
5. `RkgPgExecUpdate` 逐项翻译并写入 64 位描述符（见"PTE 翻译与缓存清理"），然后执行 `dsb`、DC 清理和可选的 AS 刷新。
6. 记录执行失败只记日志并继续后续记录。分页包不能失败，重放要求记录幂等，见[分页包](../../../external/dxgkrnl/paging-segments.md#分页包)。

### 各操作的执行

- 更新：`RkgPgExecUpdate` 从目标表第 `StartIndex` 项起逐项写；`Repeat` 时源只有 1 项，复制 `Num` 项。写完 `dsb`、DC 清理，再按该 VM 是否占 AS 决定刷新。目标表经哪个地址访问见下一节。
- 更新覆盖预留区上级项时，该项改写指向 KMD 叶表或 KMD level-1 表；链接位与脱链判定见"预留区叶表与链接"。
- 根级（Level 3）更新执行完，把目标表物理地址记为根表观察值；DDI 没给过根表时经 `RkgVmSetRoot` 落到 VM。
- 进程已不在（`hProcess` 非 NULL 但不在设备的活进程表 `Dev->ProcList` 里，`RkgPgProcLive`）时计 `proc_gone`：排队的记录作废、一项不写；立即路径跳过改写与 AS 刷新，其余按原样写。按表比指针，不解引用可能已释放的进程对象；`DestroyProcess` 在分页锁内摘表。
- 复制：`RkgPgExecCopy` 执行时才读源表，源、目的地址按 `CPU_VIRTUAL` 模式解释成 CPU VA；不是内核 VA 或下标越界就拒绝。拷完执行 `dsb` 与目的区 DC 清理。
- 复制记录不带进程：`DXGK_BUILDPAGINGBUFFER_COPY_RANGE` 没有 `hProcess` [SDK: shared/d3dkmddi.h:4676-4683]，目的表属于哪个进程定位不到，按"影响全部进程"处理。拷完把本设备全部进程的视频影子页表清空（`RkgVidShadHook` 的进程传空，见[影子页表](../../../video/iommu/shadow-tables/design.md)的"复制页表项"）。
- 执行时的错误行（更新或复制记录被拒、level-1 下标与 VA 对不上、有项写成无效）共用一个序号：前 8 次写 'E'，之后写 'D'，行尾带 `error line <序号>`；`bad` 计数照记。
- 刷新：`RkgPgExecFlush` 只在该 VM 占 AS 时做 LOCK/FLUSH/UNLOCK；不占 AS 时记一行 'D'，无硬件动作。

### 记录执行时的页表访问

- `PageTableAddress.CpuVirtual` 的有效期 WDK 没有规定 [SDK: shared/d3dkmddi.h 的 `DXGK_PAGETABLEUPDATEADDRESS`]；`CPU_VIRTUAL` 模式按文档是把 UpdatePageTable 当立即操作做的模式 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tile-resources.md:57-59]。记录执行晚于 DDI，因此按"只在 DDI 调用期间有效"处理。
- 开发板实测：硬件调度下强杀进程后，调度线程执行系统队列上暂存的记录时进程对象还在，页表的 CPU 映射已撤。按保存的地址写蓝屏 `0x50`（写已释放的页）；开着 Driver Verifier 时是 `0xC4` 参数 `0x85`（`MmMapLockedPages called to map, but the caller hasn't locked down the MDL pages`）。两起都发生在"核对保存的 CPU 地址之后再写页表"的窗口里：核对那一刻页还是好的，写的时候 VidMm 已经回收了它。系统队列的进度栅栏在记录执行完才推进，VidMm 撤表没有等这笔已交未执行的提交。
- 生成时锁住的那一页在记录结束之前回收不了（`RkgPgPtLock`，见"各操作的记录生成"），所以"核对"不再是唯一的保证：核对之后 VidMm 在别的线程撤表，本驱动写的仍是手里锁着的那一页。
- 记录尾里只放 64 位令牌，锁、MDL 与打开期间的映射放在设备上的旁表 `Dev->PgPtList`（`RKG_PG_PTLOCK`）：自旋锁 `Dev->PgPtLock`，令牌由 `Dev->PgPtNextToken` 单调发放、永不复用，0 表示没锁上。记录里不放指针：私有数据会被系统复制或重提交，字节里放指针会在副本上重复解锁。
- 执行契约（`RkgPgPtOpen` / `RkgPgPtUnlock`）：
  - 按令牌查旁表。查不到 = 这条已经结束（重复执行、系统重提交的副本、复位后的重放）→ 整条作废、一项不写，记一行 'D'（`RkgPgPtDuplicate`，行尾带 `duplicate #<序号>`）；
  - 令牌在表里、但这一页正被另一条路径打开（同一条令牌被执行与丢弃同时碰到，按"并发、IRQL 与加锁"一节的不变量不该发生）→ 这条不写、也不结束这把锁，锁由持有者收尾，前 8 次记 'E' 之后 'D'（`RKG_PG_PT_BUSY`）。按已结束处理会去解对方正在用的映射与 MDL，对方随即写到已释放的内存；
  - 查到再核对保存的 CPU 地址：`MmGetPhysicalAddress(CpuVirtual)`（不解引用，没有映射时为 0）必须仍等于记录尾里的物理地址，也必须等于旁表记的物理地址。不是 = VidMm 已撤掉这张表（或那个地址已映射到别的页）→ 作废、一项不写，计 `bad` 并记 `pg update #n dropped: page table ... VidMm took the CPU mapping away ...`（COPY 为 `pg copy (destination|source) #n dropped`，见 `RkgPgPtGone`）；
  - `hProcess` 已被 `DestroyProcess` 摘下的记录作废（`RkgPgProcLive`）：该进程的 AS 已不再指向这些表，VidMm 随时回收它们；
  - 读写页表一律经旁表里那个已锁 MDL 建的单页系统映射，不再经保存的地址访问。映射请求 `MmWriteCombined`：页已有缓存类型时新映射沿用已有类型 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-mmmaplockedpagesspecifycache.md:92]`；落到没有类型的例外时请求值生效，与 VidMm 后备存储缺省的写合并一致（[CPU 与 GPU 之间的一致性](../../../external/cpu-gpu-coherency.md) 第 3.2 节），两份映射不形成属性别名。经这份映射的次序见"DC 清理"。MDL 由 `IoAllocateMdl` 建好、不再 `MmInitializeMdl`（那会清掉 `MDL_ALLOCATED_FIXED_SIZE`，`IoFreeMdl` 把 MDL 还给错误的分配器）。无法建立映射时这条作废、一项不写，限次记一行（`RKG_PG_PT_NOMAP`）——不退回 CPU 地址，退回去就是本次修掉的那个窗口。
- 结束锁的判据：**同一令牌的这条记录以后还可能被执行吗**。还可能 → 不结束；不会了 → 结束（`RkgPgPtUnlock`：按令牌查，查不到即视为已结束，幂等）。按这条判据，结束锁的路径是：
  - 执行完、作废、被拒；
  - 生成时写不下的那一条（`RkgPgBuildUpdate` / `RkgPgBuildCopy` 返回 `INSUFFICIENT_DMA_BUFFER` 时，只有它没写进缓冲；已写进的随缓冲提交，见"记录的格式与写入口"）；
  - `driver/ddi_submit.c` 的重提交跳过（`RkgRetirePagingResubmit` 为真：这份已执行过，副本不会再执行）；
  - `driver/submit.c` 的 `RkgJobFree`（系统上下文的私有命令表在队列拆除与复位窗口被丢弃）：硬件队列没有以同一份私有数据重提交的语义：私有数据 "will be freed upon the return from DxgkDdiSubmitCommandToHwQueue" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_submitcommandtohwqueue.md:73]`，`Flags.Resubmission` 的文档只写了 `DXGKARG_SUBMITCOMMAND` 与 `DxgkDdiSubmitCommandVirtual` `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_submitcommandflags.md:103]`；整卡复位之前系统经 `VidSchiSimulateProgressFenceCompletion` 替已交的提交写进度栅栏、按完成收尾，不重交（[挂起与复位](../../hw-scheduling/suspend-reset/design.md) 设计表"升级前的收尾"一行）；
  - 设备停止与卸载（`RkgPagingPtLocksDrain`）：先按分页缓冲的批次结束"系统建了这份缓冲、之后没提交"的记录（`RkgPgPtEndBuiltBuffers`，见下一条），剩下的（取锁时没有缓冲归属的不该存在）才交给 'E' 行的最后一次核对；
  - **系统建了分页缓冲、没提交**：一把锁从取锁活到"这条记录不会再执行"，可能跨好几次生成调用——一份分页缓冲里的记录要到系统提交之后才执行。系统会把建好的缓冲留在手里、之后不再提交（开发板实测：每次设备停止都剩几百把锁，`locked − unlocked` = 288～570，而 `pg counts` 的 `records − executed` 恰好是它的两倍：每份缓冲里一条更新（带一把锁）与一条 `FLUSH_TLB`），这种缓冲里的记录永远不会执行，系统也没有回调告诉驱动。因此每份缓冲有一个批次号（`Dev->PgPtBatch`，换缓冲时 +1，见 `RkgPgPtBufferEnter`），设备停止时批次号更早的锁按这一条结束（'I' 行带条数与批次），停止时还开着的那一份照旧结束但记 'W'（系统仍可能提交它）。
- 不结束锁的路径：`ddi_submit.c` 的分页包遍历与 `hwq_exec.c` 的 `RkgHwqRunPagingTable` 两处遍历中断（记录长度不自洽时停下）。`RkgPagingDropRecords` 会停在同一条长度检查上，调用它实际是无操作；剩下的令牌由设备停止时的 `RkgPagingPtLocksDrain` 收回。各调用点的审计写在 `driver/paging.c` 第 2.9 节节首。丢弃路径统一走 `RkgPagingDropRecords`，导出与 IRQL 见 [reference.md](reference.md)。顺序固定：先 `RkgPgPtClose` 解映射，再 `RkgPgPtUnlock` 解锁（反了会用到已释放的 MDL）。
- 锁不住时的退路（`RkgPgBuildUpdate` / `RkgPgBuildCopy`）：进入 DDI 时先观测一次目标页的物理地址（`RkgPgVaPa`），锁失败后再观测一次（`RkgPgPaStill`），两次数值相同才按立即路径当场写这一段（`Queued = FALSE`、令牌 0、不锁页），不同则这一段一项不写。取舍：
  - 不返回失败码：`DxgkDdiBuildPagingBuffer` 只列 `STATUS_SUCCESS`、`STATUS_GRAPHICS_ALLOCATION_BUSY`、`STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` 三个返回码，没列出的失败码等于让这次分页操作失败，而分页失败在 VidMm 里是致命的（`0x113`/`0x119` 一类），比一条记录走退化路径更糟；
  - 也不用 `INSUFFICIENT_DMA_BUFFER` 逼系统换缓冲重调：重调时还是锁不住，只会空转；
  - 代价：当场写比排队次序早，同一包里"后一条写依赖前一条结果"的次序只在这个退化场景下可能与记录次序不同（已排队的记录之间的相对次序不受影响）。
  - 计数：UPDATE 退路计 `bad` 与 `immediate`；COPY 退路计 `bad`，两张表都核对通过时另计 `immediate`。限次日志的行文见 [troubleshooting.md](troubleshooting.md)。
- 立即路径（`pDmaBuffer == NULL`）在 DDI 里，直接用 `CpuVirtual`，不锁页、令牌为 0。
- `NOP` 直接返回。`SIGNAL_MONITORED_FENCE` 交 `driver/hwq.c` 的 `RkgHwqFenceRecExecute`：按记录序号查 `SignalMonitoredFence` 的登记表，只按登记的地址与值写 fence，只前进，重放或旧记录不写；查不到或与登记不一致时不写并记原因（见[硬件队列提交与进度栅栏](../../hw-scheduling/hwq-submit/design.md)）。
- 未知操作计 `bad`，记 'W'，按空操作返回 `SUCCESS`。

### TLB 失效没做成时的分页包

AS 命令的等待时限、超时之后判 MMU 无响应与跳过规则见[进程地址空间](../process-vm/design.md)（`KMD-MEM-VM`）的"AS 命令的等待"。

- 该 VM 占着 AS、TLB 失效（`LOCK` / `UNLOCK`，含其中的清缓存）没做成时，这个分页包不报完成，压到整卡复位之后。做法是执行结果带 `RKG_PG_ST_WAIT_RESET`，软件调度的分页路径为它登记一个只剩自己的退役表项，整卡复位清表时才报完成。原因：VidMm 收到分页包完成就可能回收旧映射指向的物理页，而 GPU 的 TLB 里可能还留着旧映射；复位让 GPU 不再访问内存、重建全部 AS 之后旧映射才安全。不报完成也让系统的超时检测按时到来，一次停止响应只引起一次复位。
- "没做成"有两种：AS 命令失败（超时，或 MMU 已标记为无响应而跳过），以及判定为"GPU 可能仍在运行"而不能写硬件（`RKG_ST_VM_TLB_STALE`，例如整卡 TDR 窗口里第 ④ 步之前）。判定为"GPU 已停"时不发命令、正常报完成：AS 寄存器已随复位清掉。判定规则见[进程地址空间](../process-vm/design.md)（`KMD-MEM-VM`）的"能否写硬件、能否当场放页"。
- 压住的分页包只用于限频的日志：同一轮复位之前只第一个包写一行 'W'，清表时归 0。分不出退役表项时记 'E' 并仍然报完成，写明原因。
- 硬件队列路径的分页包不压：它的进度栅栏仍然写，第一次遇到 TLB 未失效时写一行 'W' 说明这一点，之后只计数。
- 即时路径（`pDmaBuffer == NULL`）没有分页包可压，只记日志并回 `SUCCESS`。

### DDI 入口与分派

- `RkgDxgkBuildPagingBuffer` 按操作分派：页表类操作交给生成函数；光圈段的 `MAP_APERTURE_SEGMENT` 与 `UNMAP_APERTURE_SEGMENT` 经 `RKG_PG_HOOKS.Aperture` 交给 `driver/dispout_core.c` 的 `RkgDispPagingAperture` 当场写 `vop_mmu` 页表并清整表（`UNMAP` 同时在同一文件里调用 `RkgDispUnmapScanCheck` 核对撤下区间是否与仍在出帧扫描的窗口相交，相交时输出一行 `W` 级诊断日志，见[光圈段与 vop_mmu 映射的设计](../scanout-segment/design.md#关窗锁存先于撤下映射与-unmap-在扫核对)）。
- `NOTIFY_RESIDENCY` 只更新分配的驻留簿记，无硬件动作。
- 其它操作记日志、计数，按空操作返回 `SUCCESS`。
- 入口只回 `SUCCESS` 或 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`；`Dev` 或参数为空时也回 `SUCCESS`，不给 dxgkrnl 致命失败码。
- 每次调用计 DDI 与操作计数，末尾写一条 ETW 分页事件。

### 调上层的表

`driver/vm.c` 与 `driver/paging.c` 对调度、视频、显示与分配簿记的调用只经 `GPU_DEVICE.PgHooks` 指向的表 `RKG_PG_HOOKS`（`driver/pg_hooks.h`），不点名调用这些模块的函数，内存簇因此不进驱动的调用大环。表有 9 项，提供方的签名不变：

| 项 | 提供方 | 调用点 |
|---|---|---|
| `ResetRequest` | `driver/reset.c` 的 `RkgResetRequest` | `driver/vm.c`：AS 命令超时（`GpuDevAsSendCmd`）、清缓存超时（`RkgFlushCaches`、`RkgAsOffFlushCb`）、AS0 页错误 |
| `VmUnlinked` | `driver/group.c` 的 `RkgGroupVmUnlinked` | `RkgPgEvictHook`（预留区脱链前、该 VM 有组在槽时） |
| `GroupsTerm` | `driver/group.c` 的 `RkgGroupsOfVmTerminate` | `RkgPvVmGuestTeardown`、`RkgPvVmWorkerCleanup`（虚拟机进程的组终止） |
| `FenceRecExec` | `driver/hwq.c` 的 `RkgHwqFenceRecExecute` | `RkgPagingExecute` 的 `SIGNAL_MONITORED_FENCE` 分支 |
| `VidShadSync` | `driver/vmmu.c` 的 `RkgVidShadHook` | `RkgPgExecUpdate`、`RkgPgExecCopy` |
| `AperturePa` | `driver/vopmmu.c` 的 `RkgVopMmuAperturePa`（包 `RkgVopMmuAperturePte` 与三条原因串） | `RkgPgPtePa` 的段 1 分支 |
| `Aperture` | `driver/dispout_core.c` 的 `RkgDispPagingAperture` | `RkgDxgkBuildPagingBuffer` 的 `MAP` / `UNMAP_APERTURE_SEGMENT` |
| `AllocQuery` | `driver/alloc.c` 的 `RkgAllocQuery` | `RkgPgBuildUpdate` |
| `AllocResidency` | `driver/alloc.c` 的 `RkgAllocNoteResidency` | `RkgDxgkBuildPagingBuffer` 的 `NOTIFY_RESIDENCY` |

- 登记：`driver/device.c` 的 AddDevice 登记一份静态常量表 `kRkgPgHooks`，早于 `RkgEngineInit` 与交出设备上下文，设备生命期内不变；调用方不判表指针与表项为空。写法与 `driver/hw.c` 的 `RKG_IRQ_SINKS`（`driver/irq_sink.h`，见[中断](../../hw-access/interrupts/design.md)的"回调上层的表"）相同。
- 不按域在 StartDevice 时登记：表里每一项本来就能在对应的域没有起来时安全调用，固定表与原来的点名调用逐字等价；按域登记要另做发布与撤回的同步，回归面大。
- 表的内容不只视频影子同步与光圈：`driver/vm.c` 的排复位、组挂起与组终止、写栅栏执行端、分配查询与驻留簿记一并收进表。只切对调度、视频、显示的边而留下 `driver/alloc.c` 两项时，`paging.c → alloc.c` 仍把内存簇留在大环里。
- 光圈应答放在 `driver/dispout_core.c`（它调的在扫窗口核对 `RkgDispUnmapScanCheck` 本来就在这个文件，改成文件内静态），不放 `driver/vopmmu.c`：放后者会多出 `dispout_core.c` 与 `vopmmu.c` 的一对互调。原型仍在 `driver/vopmmu.h`（不含内核头，`Dev`、`Args` 用 `void *`）。
- 主机单测：`test_kmd_mem` 的 `pg-hooks-table` 核登记的 9 项，`pg-hooks-route` 把表临时换成记录表，经真实入口核各调用点到了表里（见[测试](testing.md)）。

## KMD-MEM-PT-XLAT PTE 翻译与缓存清理

### `DXGK_PTE` 到 LPAE 的翻译

- `RkgPteFromDxgk` 逐项翻译：`Valid == 0` 写 0，表示无效项。
- `Level == 0` 写页描述符：`McuPtAttr(属性) | PA`（`driver/mcupt.c`，全部地址空间共用一份属性模板）。
- `Level >= 1` 写表描述符：`MCUPT_DESC_TABLE | PA`。
- `Zero`、`LargePage`、`PageTablePageSize != 0` 或层级越界时写无效项并计 `bad`。
- 段号只认 0、1；光圈段（段号 1）的页表项经光圈页表换算成物理页。
- 段 0 的 `PageAddress` 按页帧号左移 12 位；段 1（光圈段）的 `PageAddress` 是光圈里的页地址，在 `RkgPgPtePa` 中经 `RKG_PG_HOOKS.AperturePa`（`RkgVopMmuAperturePa` → `RkgVopMmuCalcApPteIova` 与 `RkgVopMmuAperturePte`）查光圈页表换算成底层物理页地址，这是全驱动唯一的取值口。换算只看 `vop_mmu` 页表在不在、不看就绪位（显示引擎复位期间就绪为 0 而表还在）；表项无效、指向哑页或页表未建时写无效项并计错，不按页帧号左移（那样得到的是光圈内偏移，会让 GPU 读写低端的任意物理内存）。
- 只读位来自 `DXGK_PTE.ReadOnly` 或 `DriverProtection` 的 `RKG_PROT_READONLY`；不可执行位同理。
- 缓存只看 `RKG_PROT_UNCACHED`：缺省 GPU 缓存，置位才非缓存。
- dxgkrnl 自有的叶页（`hAllocation == NULL` 且本批首项有效）一律映成 GPU 非缓存：fence 的 GPU 地址要按 I/O 一致映射，本平台不保证一致，进缓存会留旧值。

### 分页日志的 PTE 记录

- `RkgPgLogUpdate` 每个 `UPDATE_PAGE_TABLE` 只记一次 `pg upd#<n>`，multipass 重调不重复；前 32 次 'I'，之后 'D'。
- `pte[i]` 行给前 3 项（`Repeat` 时 1 项）的原值与翻译结果；段号不认识时注明 `(bad segment)`。
- 叶级更新按 `hAllocation` 的归属计 `halloc_ours`、`halloc_foreign`、`halloc_null`。
- `Use64KBPages` 置位只记一行 'W'，仍按 4 KiB 项写。

### DC 清理

- 立即路径：写完描述符 `dsb sy` → DC 清理 → `dsb sy`。范围 = 访问目标表所用地址（见"记录执行时的页表访问"）+ `StartIndex × 8`，长度 = `Num × 8`。
- 记录路径：经新映射 **写前清理 → `dsb` → 写 → `dsb` → 写后清理 → `dsb`**。COPY 的写前清理对源段与目的段各做一次（源段经写合并映射读，先清掉可能留着的脏行），写后只清目的段。清理一律用新映射的地址、在 `RkgPgPtClose` 之前做，不用保存的 `CpuVirtual`（那个地址可能已撤）。
- 写前清理的理由：设计上新映射与 VidMm 的映射同属性、不形成别名；万一落到别名（页没有缓存类型、VidMm 又经写回映射写过它），按 Arm ARM 的规避办法，原文 "Before writing to a cacheable Location not using the Write-Back attribute, software must invalidate, or clean, a Location from the caches if any agent might have written to the Location with the Write-Back attribute." `[参考: ext-src/arm-arm-ddi0487/DDI0487M_d_a-profile_architecture_reference_manual.pdf B2.11 第 B2-332 页]`。不先清，写后那次清理可能把旧脏行写回、盖掉新写的表项（同页 B2-331 的 "might have their values reverted to the old values"；机制同 panthor `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gem.c:93-108]`）。
- 经新映射的 VA 清理为什么作用在同一物理位置：按 VA 的维护 "operates on the caches regardless of the memory type and cacheability attributes" `[参考: 同上 D7.5.9.14 第 D7-7666 页]`，"the effect of that cache maintenance is visible to all VA or IPA aliases of that physical memory location" `[参考: 同上 D8.18.1 第 D8-7876 页]`。
- 每次维护后的 `dsb`：维护 "is only guaranteed to be complete, and its effects visible to other observers, following a DSB instruction executed by the PE that executed the cache maintenance instruction" `[参考: 同上 D7.5.10 第 D7-7667 页]`；写前清理之后的 `dsb` 保证清理不排到经 Normal Non-cacheable 映射的写之后（同页）。
- `RkgDcCleanRange` 用 `KeInvalidateRangeAllCaches`，可在 ≤ DISPATCH 调用，返回前完成；立即路径与记录路径都走它。
- KMD 叶表页是写合并映射，写 PTE 后不做 DC 清理。

### 诊断开关 `CohFlushOnMap`：新映射页的选页、缓存清理与计数

- 本版能做什么：把每条叶级更新指向的页选出来；归本驱动所有的页（`RkgPgOwn*` 那块自留区）真做缓存写回，其余（VidMm 的用户分配）只计数并写日志 —— 后者判别不了 GPU 读到的旧内容是否来自 CPU 缓存里该物理页的旧脏行，因为本驱动没有能锁住、能建映射的地址（下一节）。
- 旧脏行这个假说本身：同一物理页曾有写回映射（清零或上一个使用者），改作写合并映射之前没有清理时，旧脏行被逐出会覆盖 CPU 经写合并映射写下的内容。判读见 [CPU 与 GPU 之间的一致性](../../../external/cpu-gpu-coherency.md) 第 7.2 节。开关打开与否都改变不了这件事。
- 开关：服务 `Parameters` 下的 `CohFlushOnMap`（`REG_DWORD`），缺省 0 关闭，非 0 打开，设备启动时读一次，写法与登记见[注册表参考](../../diagnostics/registry/reference.md)。只供上板取证，性能测量时不打开。
- GPU 分配的页经 `UPDATE_PAGE_TABLE` 映射进 GPU 页表。`MAP_APERTURE_SEGMENT` 只写显示控制器的 `vop_mmu`（`RkgDispPagingAperture`），不写 GPU 页表。因此选页放在 `UPDATE_PAGE_TABLE` 的执行处，而不是光圈段映射处。
- 选页：叶级（Level 0）、有效、不带 `Repeat` 的项入选（`driver/pgcoh.h` 的 `RkgPgCohFlushPick`）。上级表项指向页表页，`Repeat` 记录是同一项填满一段，无效项不指向页，三者都不入选。换算不出物理地址的项另计，写表时它们仍然写成无效项。
- 做法（本版）：`RkgPgCohFlush` 把入选项选出来；`RkgPgOwnMap` 能按物理地址换出块内 VA 的页属于自留区，这一批里只要有一页属于自留区，就调一次 `KeFlushIoBuffers(自留区的 MDL, FALSE, TRUE)`（CPU 写 → 设备读）把这些页的脏行一次写回；不属于自留区的页只计数。**不建 MDL、不建映射**：用的那份 MDL 与映射是自留区建立时的那一份。
- 为什么不属于自留区的页仍然清不了：缓存维护的两个入口都按虚拟地址取内存 —— `KeFlushIoBuffers` 描述的内存由 MDL 给出、MDL 必须是锁住的（原文 "flushes the memory region described by an MDL from caches of all processors" `[参考: ext-src/ms-learn-dma-cache/nf-wdm-keflushiobuffers.md]`），`KeInvalidateRangeAllCaches` 直接要一个 VA；而记录里只有 PTE 的物理地址。按物理地址也换不出可用的 VA：`MmProbeAndLockPages` 要这些页的内核 VA，`MmGetVirtualForPhysical` 在 ARM64 上给的是用户进程地址，`MmCopyMemory` 能按物理地址读、没有按物理地址写的入口。
- 以前的做法（已删）：按 PFN 手工填 MDL、借 `MDL_PAGES_LOCKED` 映射到系统空间再调 `KeFlushIoBuffers`。这些页是 VidMm 的用户分配、不是本驱动分配的页，Driver Verifier 按 `0xC4` 参数 `0x85`（`MmMapLockedPages called to map, but the caller hasn't locked down the MDL pages`）判违例，页在换算物理地址与建映射之间被回收时还是写已释放的页。归本驱动所有的页走的是另一条：页由 `MmAllocatePagesForMdlEx` 分配（页已锁）、映射只建一次，因此既清得了也不触犯这条规则。
- 执行点：`RkgPgExecUpdate` 写页表项之前，有三条路径，都不持自旋锁：记录路径在提交线程、持 `PagingLock`；系统上下文硬件队列的分页命令表由 `driver/hwq_exec.c` 的 `RkgHwqRunPagingTable` 执行（调度线程，或 PASSIVE 时在提交调用线程当场执行），持 `SysRunLock` 与 `PagingLock`；立即路径在 `BuildPagingBuffer` 的调用线程。两把锁都是 `KMUTEX`，持锁时 IRQL 仍为 PASSIVE。选执行时而不选生成时：执行时更靠近 GPU 的首次访问。
- 关闭时不调用、不计数、不写日志，执行路径与没有这个开关时相同。
- 日志：

| 日志 | 级别 | 何时出现 |
|---|---|---|
| `pg: CohFlushOnMap on: the pages each leaf update maps are flushed when they belong to the driver (the driver-managed block, where a locked MDL and a kernel address exist) and only counted otherwise (a VidMm page given only by its physical address cannot be locked or mapped, and a borrowed MDL_PAGES_LOCKED mapping is what verifier 0xC4/0x85 rejects)` | I | 开关打开后第一次选页（每次驱动加载一次） |
| `pg: CohFlushOnMap: <n> page(s) selected, <m> untranslatable entry, <k> flushed in the driver-managed block, <j> left as counters (a page given only by its physical address cannot be locked or mapped)` | I | 累计选页数每跨过 4096 的整数倍写一行 |

### 进度栅栏页的映射属性

- 本驱动不进这张表：`RkgPagingFenceMap` 不再为栅栏页建映射，只回拒绝原因（保持原签名，两个调用方 `driver/hwq.c` 的建队列与 `driver/hwq_exec.c` 的 `RkgHwqSysFenceResolve` 本来就把"没建成"当常态处理）。
- 这份映射买不到：栅栏页由系统为 monitored fence 分配，本驱动只有分页进程页表里的物理地址 —— `MmProbeAndLockPages` 要一个这些页的内核 VA（`MmGetVirtualForPhysical` 在 ARM64 上给的是用户进程地址），`MmCopyMemory` 能按物理地址读、没有按物理地址写的入口，本仓库的参考集里也没有按物理地址给普通内存建映射的依据（`MmAllocateMdlForIoSpace`、`MmMapIoSpaceEx` 都不在其中）。于是只剩"手工填 PFN + 借 `MDL_PAGES_LOCKED`"，Driver Verifier 按 `0xC4`/`0x85` 判违例、页被回收时还写已释放的页，也删掉了。
- 写地址的两个来源照旧：本次提交给的（`DXGKARG_SUBMITCOMMAND` 的 `HwQueueProgressFenceCpuVirtualAddress`，分页包栅栏的两个地址）与建队列给的 CPU 映射（`DXGKARG_CREATEHWQUEUE` 的 `HwQueueProgressFenceCpuVirtualAddress`）。两者都没有时那条提交按 `RKG_HWQ_SYS_R_FENCE_VA` 拒绝，日志写明原因；系统上下文上建队列不给 CPU 映射 `[SDK: shared/d3dkmddi.h]`。
- 本驱动不报原生栅栏，进度栅栏是系统建的普通 monitored fence `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-dxgkarg_createhwqueue.md:81]`。monitored fence 的 CPU 映射，原文 "mapped WB (cacheable) from the point of view of the CPU on platforms supporting I/O coherency, UC (uncached) on other platforms" `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/context-monitoring.md:28]`；开发板上每个硬件队列的进度栅栏都带 CPU 映射（建队列那一行的 `cpu <地址>`），所以这条拒绝路径没有在板上走到过。
- 未查到：系统内核一侧写这一页用哪种映射、这一页由哪个内存管理器函数分配（需要反汇编 `dxgmms2`）。
- 写栅栏仍用 64 位比较交换（`driver/hwq.c` 的 `RkgHwqFenceRaise`）：系统也写这块内存（提交被拒或上下文被作废后替已交出的提交写栅栏，见[硬件队列提交](../../hw-scheduling/hwq-submit/design.md)），改成普通写会失去"只增不减"的保证。ARM64 上独占访问与原子指令对非缓存内存是否成立，`ext-src/cpu-gpu-coherency/` 的 Arm 社区原件没有写到，未查到。

## KMD-MEM-PT-RESV 预留区叶表与链接

| 步骤 | 行为 |
|---|---|
| 预留 | 非系统进程在 `CreateProcess` 内预留 256 MiB，`AllowUserModeMapping = 0` |
| 分配叶表 | 预留成功后一次分 128 张叶表；任一张失败则全还，进程照建但没有 CSF 内核对象 |
| 分配 KMD level-1 | 预留区不跨 1 GiB 时多分 1 张表，预填 128 个叶表描述符；跨 1 GiB 或分配失败时不建 L1 表，退回无 L1 的脱链识别 |
| 改写上级项 | VidMm 的 Level 1 更新覆盖预留区时，把该项改成指向 KMD 叶表的表描述符 |
| 记录链接 | 改写到的叶表在 `LinkedMask` 置位，并计 `resv_rewrite` |
| 驱逐通知 | 记录带 `NotifyEviction` 时清覆盖区的链接位，执行时再清一次 |

- `LinkedMask` 是 128 位的原子位数组：范围由 `RkgPgResvSlots` 按 VA 算，置位与清位由 `RkgPgLinkSet` 做，`RkgProcessResvLinked` 按预留区大小逐字比较。
- 预留区起点不是 2 MiB 对齐时不分叶表，并计 `leaf_fail`。

### 静默释放与 KMD level-1 接回

- VidMm 回收用户映射时可能不发 `NotifyEviction`，改用普通 UPDATE 逐级置无效；`NotifyEviction` 的语义见[页表项与更新](../../../external/dxgkrnl/paging-segments.md#页表项与更新)。
- 预留区 `[0x200000, 0x10200000)` 在 Level 2、Level 3 都落在第 0 项，在 Level 1 是第 1～128 项。下标按本级 9 位取模。
- 下标相同不等于同一张表：每 512 GiB 的地址范围各有一张 level-2 表，它们的第 0 项下标都是 0，只有覆盖预留区的那一张装着通向预留区的项。因此 Level 2、Level 3 的记录先核它写的是不是覆盖预留区的那张表（`RkgResvLinkSameTable`，`driver/resvlink.h`）：一张第 N 级页表覆盖 `2^(12 + 9 × (N + 1))` 字节，记录的 `FirstPteVirtualAddress` 与预留区起点右移这么多位之后相同才算。不是同一张时照 VidMm 给的值写，不接回、不脱链，并写一行日志。不核这一条时，别的 level-2 表的第 0 项写成无效会被接回，KMD level-1 表（内核专用的预留区）就挂到了用户可达的高地址上。
- 只取地址的高位来判：WDK 没有写明上级表记录的 `FirstPteVirtualAddress` 是该表的基址还是表内首项的地址，两种口径右移之后结果相同 `[推断]`。
- Level 2、Level 3 的更新在写表之前取四项事实：是否盖住预留区所在项、该项是否写成无效、写之前的原值、链接位是否全置。
- 判定集中在纯函数 `RkgResvLinkDecide`（`driver/resvlink.h`），主机单测按开发板上的顺序回放。

| 更新 | 条件 | 处理 | 日志与计数 |
|---|---|---|---|
| Level 2 项写成无效 | 有 KMD level-1，原值不是 KMD level-1 指针 | 该项改写指向 KMD level-1，链接位全置 | 接回行，计 `resv_relink_l2` |
| Level 2 项写成无效 | 有 KMD level-1，原值已是 KMD level-1 指针，链接位不全 | 该项改写指向 KMD level-1，链接位全置 | 接回行，注明复用的 level-2 表页，计 `resv_relink_l2` |
| Level 2 项写成无效 | 有 KMD level-1，原值已是 KMD level-1 指针，链接位全置 | 记录重放：该项再写一次，链接位不变 | 只记，不计数 |
| Level 3 项写成无效；或没有 KMD level-1 时 Level 2 项写成无效 | 至少一个链接位置 | 脱链：清全部链接位 → 驱逐钩子挂起槽上空闲组 → 写无效项（顺序见下） | 'I' 脱链行，计 `resv_unlink` |
| Level 3 项写成无效；或没有 KMD level-1 时 Level 2 项写成无效 | 链接位已全清 | 不动（建表期的全无效写入，或从未链接） | 只记 |
| Level 3 项写成有效 | 有 KMD 叶表，链接位不全 | 不动 | 'W' 根表已重建但预留区未链接，前 8 次 'W'，之后 'D' |
| 记录带 `NotifyEviction` | 任意 | 不在这里判，生成时已清位 | 无 |

- 该 VM 有组在 CSG 槽上时，`RkgPgEvictHook` 交给 `RkgGroupVmUnlinked`（`driver/group.c`），按 `RkgResvGroupDecide` 逐组处理：没有在途作业的 WDDM 组按空闲换出的同一序列挂起离槽，不判出错，之后有作业时绑槽要等预留区重新链接；有在途作业的组留在槽上，GPU 真访问预留区时由页错误路径判出错。脱链只说明预留区不可达，GPU 不一定访问它，因此不按页错误杀组。驱逐钩子行在有组因在途作业留槽时记 'W'，其余记 'I'。
- 链接位表示 KMD 的表已挂进页表树。建表自底向上：Level 1 改写或 Level 2 接回时就置位，上级项随后由 VidMm 写成有效。
- 原值相同不能单独证明是记录重放。进程销毁全部设备后再建设备时，复用的 level-2 表页里也留着同一个指针。
- Level 3 写成有效而链接位不全，说明预留区所在的 level-2 项没有经 UPDATE 改写。驱动这时只知道 level-2 表的物理地址，不去读它，只记日志、不改位 `[推断]`。

#### 脱链的顺序

脱链分三步，顺序固定：先清全部链接位，再由驱逐钩子挂起槽上没有在途作业的组，最后才写无效项与做 TLB 维护（`RkgPgExecUpdate` 调 `RkgResvUnlinkFirst` 判定的就是这一条）。

- 清链接位之后，绑槽步骤不再绑该进程的组，但此时预留区在硬件页表里仍然可达。
- CSG SUSPEND 不是只读操作：固件把 CS 现场写回该 VM，其中 tiler 堆上下文就在进程的预留区里。开发板实测的写回地址是 `0x211000`、`0x211080`、`0x2110c0`；预留区上级项已无效时这些写入触发根级写页错误，系统在 `dxgmms2!VidSchiProcessHwQueuePageFaultedDpc` 判 `0x119` 子类型 `0xD`，整机蓝屏。因此挂起必须赶在写无效项之前做。
- 顺序反过来（先写无效项、再挂起）时，每次进程退出都可能在写回处出错。开发板实测：三次 `0x119` 子类型 `0xD` 的 `Arg4` 都落在预留区（`0x211000`、`0x2110c0`）。
- TERMINATE 不写回 CS 现场，同一位置终止组时不产生这类页错误。

#### 销毁全部设备后再建设备

任何进程销毁全部设备、用户映射清空、再建设备并提交，都会走一遍脱链与接回。开发板实测给出 VidMm 的实际顺序（Vulkan 应用先建 D3D11 设备再销毁，接着建 Vulkan 设备）。

1. 销毁：VidMm 把 Level 1、Level 2、Level 3 的第 0 项依次写成无效，都不带 `NotifyEviction`。Level 2 接回，Level 3 脱链。
2. 重建：VidMm 依次写 Level 0、Level 1、Level 2、Level 3，Level 1～3 都是 `InitialUpdate` 的 512 项整表写入。
3. Level 2 复用销毁前的表页，Level 3 仍是原来的根表。Level 1 表页也复用，但改装 1 GiB 对齐的另一段 VA，不再覆盖预留区。
4. Level 2 整表写入时第 0 项无效。写之前，该项仍是销毁时改写的 KMD level-1 指针，VidMm 没有清这张表页。
5. Level 3 第 0 项写成有效，指向这张 level-2 表。硬件页表这时已经连通。

关键日志（原文节选）：

```
I pg resv relink l2 #11: process … level-2 idx 0 set invalid by VidMm (level-1 table silently freed, no NotifyEviction): entry rewritten to the KMD level-1 table pa 2fb1d2000, reservation stays linked (128/128)
W pg resv unlink: proc … level 3 idx 0 set invalid by VidMm (level-2 table freed = no user mapping left in the first 512 GiB, silent, no NotifyEviction): reservation unlinked
D pg resv relink l2: process … level-2 idx 0 already points at the KMD level-1 table (record replay); not counted
W sched: wddm group 4115 has work but cannot bind yet: reservation NOT linked (process …), root 52c00a000 (vm 18); jobs stay pending, retried every round
W tdr: ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL (…)
```

- 原值相同且链接位全置才判为记录重放；否则按复用处理，全置链接位并计 `resv_relink_l2`。
- 第 4 步打接回行并注明复用的 level-2 表页，随后组绑上。开发板实测：同一复现条件下 128/128 已链接，没有超时复位。

### 根表与 AS 刷新

- 根表物理地址由 `SetRootPageTable` 记，Level 3 观察值只在没有 DDI 值时使用。
- VM 占着 AS 时，改表后发 `LOCK → FLUSH → UNLOCK`；不占 AS 时 TLB 无需处理。
- `RkgAsUnlockRegion` 已含缓存刷新，不再单独清一次。
- 锁定区的计算（`driver/mcupt.c` 的 `McuPtLockRegion`）先把区间收进输入地址范围 `[0, 2^48)`，再照 panthor 的 `pack_region_range` 算宽度 `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:570-597]`。与 panthor 不同的原因：panthor 的调用者只传 VM 范围以内的区间，本驱动的区间还来自 `FLUSH_TLB` 的 64 位起止地址 [SDK: shared/d3dkmddi.h 的 DXGK_BUILDPAGINGBUFFER_FLUSHTLB]；起止跨过 `2^48` 或相加回绕时，算出的宽度会超过硬件的 48 位，区间大小的移位也会移出 64 位。超出的部分不在任何页表里，没有可失效的 TLB 项；起点越界时改锁地址空间最后一个 32 KiB 块。

## 并发、IRQL 与加锁

- `CreateProcess`、`DestroyProcess`、`SetRootPageTable`、`BuildPagingBuffer` 都是 PASSIVE；`RkgPagingExecute` 要求 PASSIVE。
- 分页包在 `PagingLock` 下同步执行，同一时刻只有一个分页包写页表。
- 页表锁的四个函数（`RkgPgPtLock`、`RkgPgPtOpen`、`RkgPgPtClose`、`RkgPgPtUnlock`）都 ≤ DISPATCH：`IoAllocateMdl` 与 `MmProbeAndLockPages` 对不分页地址、`MmMapLockedPagesSpecifyCache` 与 `MmUnmapLockedPages` 对系统映射都是这个上限。旁表的字段（含打开期间的 `Map`）一律在 `Dev->PgPtLock` 下读写，持有它时只碰表本身；映射本身在锁外建、解（会分配系统 PTE）。
- 同一条令牌不会一边被执行、一边被丢弃：执行侧都在 `PagingLock` 下（`driver/ddi_submit.c` 的分页包遍历、`driver/hwq_exec.c` 的 `RkgHwqRunPagingTable`）；丢弃侧只有 `ddi_submit.c` 的重提交跳过（就在同一条 `PagingLock` 之内）、`submit.c` 的 `RkgJobFree`（只碰系统上下文的私有命令表，执行与拆除都持 `SysRunLock`，那份副本只有持锁的这一条路径碰）与设备停止之后的 `RkgPagingPtLocksDrain`（此时没有提交在执行）。
- 设备停止（`GpuShutdownTeardown`）与卸载（`RkgDxgkRemoveDevice`）各调一次 `RkgPagingPtLocksDrain`：在途计数 `Dev->PgPtInFlight` 不为零说明有记录没走到结束路径，写一行 'E' 带三个计数，再把旁表里剩下的逐项解锁、释放；为零时什么都不做。正常路径上一条记录都不剩。
- `RkgPgExecUpdate` 不拿 `RKG_LOCK`。叶表物理地址在 `CreateProcess` 后只读，链接位是原子量。
- 预留区 VA 分配器和 KMD 叶表 PTE 的写由 `ProcessLock` 保护。
- 驱逐钩子可能挂起组，锁序是 `PagingLock → HwGate → SchedLock`；每个组最坏等挂起应答 100 ms。整卡复位窗口里无法获得门、引擎已判故障或硬件不可用时不发挂起，组留在槽上由复位或 `DestroyContext` 收掉。
- DC 清理可到 DISPATCH，两个调用点都在 PASSIVE。

### 写门铃寄存器之前的屏障

CPU 经写合并映射写下的命令流与描述符，要在 GPU 收到门铃之前到达内存。下表列出从提交到写门铃的各条路径。`GpuBarrier()` 在 ARM64 上是 `_DataSynchronizationBarrier()`（`DSB SY`），`GpuRingDoorbell`（`driver/iface.c`）在写门铃寄存器之前先执行一次。

| 路径 | 写环与门铃的线程 | 写门铃之前的屏障 |
|---|---|---|
| 普通提交：`SubmitCommandVirtual` → `RkgSubmitUser` → `RkgWddmSubmit`，组在槽上且引擎可用时当场推入 | DDI 调用线程（PASSIVE） | `RkgQueuePushLocked`（`driver/submit.c`）写完环先 `GpuBarrier()`，再写 `insert`，`GpuRingDoorbell` 内再 `GpuBarrier()` |
| 普通提交，不能当场推入（未绑槽、抢占待处理等） | 调度线程（PASSIVE 系统线程）的 `RkgSchedPushAllLocked` | 同上 |
| 硬件队列提交：`SubmitCommandToHwQueue`（≤ DISPATCH）只登记待发表 | 调度线程：`RkgHwqDrainSubmitLocked` 之后 `RkgSchedPushAllLocked` | 同上 |
| 系统队列与 GDI 队列 | 由 CPU 执行分页命令表或 blt 记录，不写 GPU 门铃 | 不适用 |
| 全局门铃（绑槽、请求、长时间没有进展时的提醒） | 调度线程或请求的调用线程 | `GpuRingDoorbell` 内的 `GpuBarrier()`；之前写的是内核自己的接口页 |

- 结论：每条写门铃的路径在写门铃之前都有 `DSB SY`，没有缺屏障的路径。
- 与 Linux 相同：panthor 的 `queue_run_job` 写完环之后 `wmb()`，再写 `insert` 与门铃（`writel` 之前 `__iowmb()`，即 `dma_wmb()`）`[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_sched.c:3343-3366]`、`[参考: ext-src/cpu-gpu-coherency/linux-arch_arm64_include_asm_io.h:124]`。`queue_run_job` 由 drm 调度器在 `panthor-csf-sched` 工作队列上调用（`WQ_UNBOUND`），不是提交 ioctl 的调用线程 `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_sched.c:3481、4174]`。因此 Linux 上用户态写命令流的 CPU 与内核写门铃的 CPU 同样可以不同，用户态同样不加屏障。
- 与 Linux 不同之处：本驱动用 `DSB SY`，强于 Linux 的 `DSB ST` 与 `DMB OSHST`。
- 未核实：写数据的 CPU 与写门铃的 CPU 不同时，写门铃一侧的屏障能否保证另一个 CPU 写缓冲里的写合并数据先到达，取决于屏障的累积性，见 [CPU 与 GPU 之间的一致性](../../../external/cpu-gpu-coherency.md) 第 4 节末条。用户态的 `submit_dsb` 判别开关（[设备与显存](../../../umd-common/kmod-win/device-memory/design.md)）在提交之前由写数据的 CPU 执行 `DSB SY`，用于区分。

## 依赖

- 依赖 VidMm 提供 `CPU_VIRTUAL` 更新模式与页表 CPU 地址。
- 依赖分配模块的 `RkgAllocQuery` 与 `RkgAllocNoteResidency`。
- 依赖内核缓冲的表页缓存分配叶表页。
- 被进程地址空间依赖：根表记录、AS 刷新、内核对象映射写叶表。
- 被引擎停止与复位路径依赖：收回全部 AS 前不再写页表。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 记录放 `pDmaBufferPrivateData`，DMA 缓冲只放令牌 | 提交时只有 GPU VA，没有 DMA 缓冲的 CPU 指针 | 记录放 `pDmaBuffer` | 维护者决定 |
| 分页包在提交线程同步执行 | 只有 CPU 页表写，没有 GPU 作业；同步完成满足按序上报 | 先入调度线程再执行 | 维护者决定 |
| 预留区叶表由本驱动自己管理 | 预留区表项可被驱动覆盖，VidMm 不修改整张叶表 | 让 VidMm 管理预留区叶表 | 维护者决定 |
| Level 2 静默释放时接回 KMD level-1 | 避免每次释放都清链接位、让槽上的组离槽；预留区保持可达 | 根级重建整条链 | 维护者决定 |
| 接回时原值相同且链接位全置才算记录重放 | 脱链清位之后，复用的 level-2 表页里也留着同一个指针；只比原值会把复用当成重放，预留区再也接不回 | 只比原值 | 维护者决定 |
| DC 清理用 `KeInvalidateRangeAllCaches` | 文档化、ARM64 按 VA 维护、返回前完成、可在 ≤ DISPATCH 调用 | MDL 加 `KeFlushIoBuffers` 的主路 | 维护者决定 |
| 只用 4 KiB 页 | GPUMMUCAPS 报告不支持大页和 64 KiB 页 | 2 MiB 块、64 KiB 页 | 维护者决定 |
| 进度栅栏页映射请求 `MmNonCached` | 页已有类型时不起作用；页没有类型时与系统对 monitored fence 的 UC 映射一致，不形成属性别名 | 请求 `MmCached`（页没有类型时形成写回别名） | `MmMapLockedPagesSpecifyCache` 与 Context Monitoring 文档 |
| `CohFlushOnMap` 在执行 `UPDATE_PAGE_TABLE` 时选页、计数 | GPU 页表经它映射；执行时 PASSIVE、不持自旋锁，且更靠近 GPU 首次访问 | 在 `MAP_APERTURE_SEGMENT` 时清理（它不写 GPU 页表）；在生成时清理 | 源码与开发板日志 |
| `CohFlushOnMap` 对自留区的页做一次缓存清理，其余只计数，名字与行为一致 | 自留区的页由 `MmAllocatePagesForMdlEx` 分配（页已锁）、映射只建一次，`KeFlushIoBuffers(自留区的 MDL, FALSE, TRUE)`（CPU 写 → 设备读）做得到；不属于自留区的页仍只有 PTE 的物理地址：缓存维护的两个入口都要 VA，`MmProbeAndLockPages` 也要 VA，`MmCopyMemory` 只有按物理地址读的入口 | 按 PFN 手工填 MDL、借 `MDL_PAGES_LOCKED` 映射后 `KeFlushIoBuffers`（Verifier `0xC4/0x85`，页被回收时写已释放的页） | 源码与 Driver Verifier 规则 |
| 排队的分页记录在生成时（DDI 内）锁住目标页表页 | 执行晚于 DDI，"核对保存的 CPU 地址之后再写"的窗口里 VidMm 已经回收了页；锁住之后这一页在记录结束之前回收不了 | 只核对保存的 CPU 地址（开发板蓝屏 `0x50`）；按物理地址手工填 PFN 借 `MDL_PAGES_LOCKED`（页其实没锁住，Verifier `0xC4/0x85`） | 开发板实测与 Verifier 报告 |
| 记录尾只放 64 位令牌，锁与 MDL 放设备上的旁表 | 私有数据会被系统复制或重提交，字节里放指针会在副本上重复解锁；令牌单调、查不到即已结束，丢弃路径天然幂等 | 记录尾里放 MDL 或锁的指针 | 源码与 Driver Verifier 语义 |
| 生成函数返回 `INSUFFICIENT_DMA_BUFFER` 时只结束没写进缓冲的那一条 | VidMm 照常提交当前缓冲，已写进的记录照常执行 | 把本次调用写进缓冲的记录一并结束（开发板实测 `already finished ... n 284`，GPU 停止响应） | `BuildPagingBuffer` 文档 :83 与示例 :225-230、开发板日志 |
| 不给 gem.c 的表页缓存加引用计数 | VidMm 的页表由 VidMm 从 0 号段分配（`CPU_VIRTUAL` 更新模式），不经本驱动的表页缓存；锁住 VidMm 的页才管用 | 给表页缓存加引用计数（只管得住 KMD 叶表、level-1 表与 VSI/vop_mmu/vmmu 的表） | `driver/qai.c` 的段与更新模式 |
| 记录的映射请求 `MmWriteCombined`，写前清理 + 写后清理，各配 `dsb` | 页已有类型时沿用；没有类型时与 VidMm 缺省一致，不形成别名；万一形成别名，按 Arm ARM B2.11 规避 | 请求 `MmNonCached`（页没有类型时与写合并不一致）；只做写后清理（别名时旧脏行写回盖掉新项） | `MmMapLockedPagesSpecifyCache` 文档、Arm ARM B2.11 / D7.5.9.14 / D8.18.1 |
| 锁不住时在 DDI 内当场写这一段，不返回失败、不逼重调 | `BuildPagingBuffer` 只列三个返回码，其它码等于让这次分页操作失败（VidMm 里致命）；逼重调时仍然锁不住，只会空转 | 返回失败码；返回 `INSUFFICIENT_DMA_BUFFER` 等下一次 | `BuildPagingBuffer` 文档与 VidMm 的分页失败处理 |
| 每进程预留 256 MiB、128 张叶表 | 缺省 tiler 堆可长到 128 MiB，64 MiB 预留装不下；限制堆增长会让复杂场景无法处理 | 预留 64 MiB，或限制堆增长 | 维护者决定 |
| TLB 失效没做成的分页包压到复位之后报完成 | 当 VidMm 先收到完成再回收旧页时，GPU 的 TLB 里可能还留着旧映射。因此把这类包压到复位重建 AS 之后再报，代价是这些包在复位前一直未完成。 | 仍然报完成；在包内重试失效命令 | 开发板实测 |
| 脱链先清链接位、挂起槽上空闲组，后写无效项 | 当挂起写在写无效项之后时，固件写回预留区里的 tiler 堆上下文落在不可达地址上，触发根级写页错误（开发板实测 `0x211000` 等，系统判 `0x119`/`0xD`）。因此先挂起、后写表。 | 先写无效项再挂起；脱链时不挂起 | 开发板实测 |
