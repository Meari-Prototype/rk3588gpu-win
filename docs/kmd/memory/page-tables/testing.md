# GPU 页表与分页操作的测试

本文件列出页表逻辑的主机测试、开发板测试和验证记录。

## 主机测试

命令：

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：编译 0 警告，最后一行 `SELFTEST-CORE: PASS`。

KMD-MEM-PT 组编译 `driver/mcupt.c`，覆盖：

| 内容 | 检查点 |
|---|---|
| 属性模板 | `McuPtAttr` 的 8 种组合逐位等于手算值；RO、不可执行、非缓存与 `mcupt.h` 四个模板的值 |
| AS 锁定区 | `McuPtLockRegion` 的手算值、2 的幂、≥ 32 KiB、最小覆盖、20000 个随机区间；越过 `2^48` 的区间（整个地址空间、长度 `2^64 − 1`、相加回绕、尾部越界、起点越界）收进 `[0, 2^48)`，宽度不超过 47（设想值） |

KMD-MEM-PT 组只编头文件 `driver/resvlink.h`。`paging.c` 的 `RkgPgExecUpdate` 用同一份判定，决定 Level 2、3 更新时预留区链接位怎样变。

| 内容 | 检查点 |
|---|---|
| 预留区下标 | 开发板预留区 `[0x200000, 0x10200000)` 在 Level 2、3 落在第 0 项，在 Level 1 是第 1～128 项；跨 1 GiB 时 Level 2 占两项 |
| 是否同一张表 | `RkgResvLinkSameTable`：第一个 512 GiB 的 level-2 表覆盖开发板预留区；512 GiB 起的其它 level-2 表不覆盖，第 0 项置无效也不接回；根表只有一张（设想值，开发板上没有取到 Level 2 记录在 512 GiB 以上的地址） |
| 开发板顺序回放 | 按开发板日志回放建表、销毁、重建：销毁时 Level 2 接回、Level 3 脱链；重建时复用的 level-2 表页仍是 KMD level-1 指针、链接位为 0，判为复用后接回，最后 128/128 已链接 |
| 只比原值的判定 | 同一顺序按"原值相同即重放"判，链接位停在 0，Level 3 重建时报根表已重建但未链上，与开发板现象一致 |
| 记录重放 | 原值已是 KMD level-1 且 128/128 时再执行同一条 Level 2 记录，不重复计数 |
| 单项判定 | 部分链接位、带 `NotifyEviction`、没有 KMD level-1、没盖住预留区所在项、Level 0 与越界的 Level 4 等边界 |

同一头文件里的 `KMD-MEM-PT resvlink groups` 覆盖预留区脱链与页错误时对在槽组的处理（`RkgResvGroupDecide`，`driver/group.c` 的
`RkgGroupVmUnlinked` 与页错误杀组共用）：进程退出脱链时没有在途作业的 WDDM 组挂起离槽、有在途作业的留槽、已有挂起请求在等
确认或不是 WDDM 组的留槽、组不是 `ACTIVE` 或已不能运行时不处理；页错误时 `ACTIVE` 的组一律判 `FATAL_FAULT`。输入取开发板
实测：OpenCL Math 段进程退出时的组没有在途作业（`faulted fence 0, none in flight`）。

- KMD-MEM-PT 与 KMD-MEM-PT 全部通过。
- 同一头文件的 `KMD-MEM-PT resvlink unlink order` 核脱链的处理次序：清链接位与挂起槽上的组排在写无效项之前，挂起时固件写回的 tiler 堆上下文落在仍然可达的映射里。按开发板实测的地址（`0x211000`、`0x2110c0`）回放。
- `KMD-MEM-PT resvlink swap gate` 核调度器换出在槽组时必须预留区可达：不可达时不发 SUSPEND、组留在槽上。输入按开发板 8 个组在 6 个槽上 235 ms 里换出 28 次回放。
- `KMD-MEM-PT cohflush` 组只编头文件 `driver/pgcoh.h`，核诊断开关 `CohFlushOnMap` 的选页 `RkgPgCohFlushPick`：叶级、有效、非 `Repeat` 的项入选；上级表项、无效项与 `Repeat` 记录的项不入选。输入取开发板实测的四条更新（`upd#40588` 与 `upd#26384` 叶级有效项入选、`upd#26425` level-1 有效项与 `upd#26383` `Repeat` 的无效填充不入选），另加叶级非 `Repeat` 的无效项、`Repeat` 的有效项与 Level 1～3 的设想值。
- `KMD-MEM-PT dma page fault report`（编 `driver/hwq_calc.c` 的 `RkgDmaFaultPlan`）核软件调度下找不到肇事作业的页错误不发 `DMA_PAGE_FAULTED`，理由与 0xD 归因见[页错误处理](../../recovery/page-faults/design.md)。
- 该测试不启动 GPU，也不访问真实 VidMm 页表。

### 内核状态机测试

`test/kshim/test_kmd_mem.c` 与 `driver/` 下的源文件、内核垫片 kshim 一起编译成 x64 用户态程序，在电脑上运行生产代码，缺省开 AddressSanitizer。表页缓存（`driver/gem.c`）换成每页单独分配与归还的桩。kshim 在运行中核对 IRQL 与锁序；页被锁住时它记锁引用，`MmFreePagesFromMdl` 只记待释放，最后一个 `MmUnlockPages` 才真正回收宿主内存；每个用例结束时核对池、页与映射 0 泄漏，线程回到 `PASSIVE_LEVEL` 且不持锁。

```
pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_mem,test_kmd_sched
```

下表的 `pv-destroy-terms-group` 一条要调度的组夹具，放在 `test/kshim/test_kmd_sched_state.c`（`test_kmd_sched` 程序），命令因此同时带上 `test_kmd_sched`。
结果：程序一段末行 `RESULT: PASS`，脚本末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`。不带 `-Only` 时运行全部程序。

| 用例 | 条件 | 期望 |
|---|---|---|
| `resv-link-other-l2` | 用户进程建好预留区（开发板实测起点 `0x200000`）之后，VidMm 经立即路径把两张 level-2 表的 512 项都写成无效：一张在地址 0，覆盖预留区；一张在 512 GiB | 地址 0 的表第 0 项写成 KMD level-1 表的描述符，日志有 `pg resv relink l2` 一行；512 GiB 的表第 0 项按系统给的值写，不接回，日志有 `is not the table that covers the reservation` 一行；覆盖预留区的表保持原值，预留区仍链接 |
| `pg-queued-update-pt-live` | 记录路径生成一条叶级更新（开发板日志的 idx 59、3 项，生成时锁住目标页表页），按系统队列暂存路径拷一份命令表，页表还在时经 `RkgHwqRunPagingTable` 执行 | 生成时 `PgPtLocked` +1、在途 1；3 项经锁住的 MDL 建的系统映射写成描述符，`pte_written` +3，没有 `dropped` 行（对照组），执行完 `PgPtUnlocked` +1、在途 0，`bad` 不动；写前、写后各清理一次（`dc_clean` +2、`KeInvalidateRangeAllCaches` +2），最后一次落在 `表 PA + 59 × 8`、长 24 字节；这份映射请求的缓存类型与页自己的（写合并）相同，kshim 的属性不符计数不变 |
| `pg-queued-update-pt-released` | 同上，执行前 VidMm 释放页表（解除映射并还页），进程对象还在 | 撤表之后保存的地址换不出物理地址（`MmGetPhysicalAddress` 为 0）、被锁住的页不还（kshim 的待释放）；记录一项不写，`bad` +1，日志有 `pg update #n dropped: page table ... VidMm took the CPU mapping away ... (the page itself is still locked), nothing written`；结束锁之后 `PgPtUnlocked` +1、在途 0，块数回到分配之前 |
| `pg-queued-update-process-destroyed` | 同上，执行前 `DestroyProcess`，页表仍在 | `DestroyProcess` 不结束这条记录的锁（在途仍 1）；执行时不引用已释放的进程对象，表不动，`proc_gone` +1，日志有 `queued record dropped`，锁在这个作废路径上结束（`PgPtUnlocked` +1、在途 0） |
| `pg-queued-copy-pt-released` | 记录路径生成一条 COPY（生成时锁住目的与源两页，`PgPtLocked` +2）：两张表都在时执行；再生成一条，执行前撤掉目的表 | 第一条照拷、两把锁都结束（累计 2/2）；第二条作废，`bad` +1，日志有 `pg copy (destination) #n dropped` 与 `the page itself is still locked`，累计 4/4、在途 0，源表内容不动 |
| `pg-queued-update-pt-held-until-unlock` | 生成时锁页之后 VidMm 撤表，记录未执行；VidMm 的归还只记待释放（页由记录锁着） | 撤表之后只剩驱动那一个页的宿主内存（MDL 已还、被锁的页不还），保存的地址换不出物理地址；执行时作废、一项不写、`bad` +1 并记同一行原因；结束锁之后页才真正释放（块数回到分配之前） |
| `pg-queued-drop-records` | 记录未执行就丢弃（复位、TDR 的拆除路径）：直接调 `RkgPagingDropRecords` 扫暂存的命令表，再扫一次 | 扫过 1 条，按记录尾的令牌结束锁（`PgPtLocked == PgPtUnlocked`、在途 0），日志有 `pg drop: 1 locked page table(s) ended without their record being executed`；页本身没动（仍映射、表项仍 0）；再扫一次不重复解锁、不再记行（幂等） |
| `pg-queued-update-duplicate` | 系统按同一份命令表再交一次（重提交的副本）：第一份执行完，第二份再执行 | 第一份照写（`pte_written` +3、在途 0）；第二份一条也不写（`pte_written`、`bad`、表项都不变），日志有 `pg update dropped: lock token n is already finished (duplicate record ...), nothing written`，不再解锁（`PgPtLocked == PgPtUnlocked`、在途 0） |
| `pg-queued-update-multipass` | 开发板现场：level 2 的 512 项，第一份私有数据只够 284 项（`HDR + TAIL + 284 × 16` = 4624 字节），返回 `INSUFFICIENT_DMA_BUFFER` 后换第二份续写 228 项；第 0 项指向 level-1 表（PFN `0x156e37`），接缝 283、284 与末项 511 有效，表预先填哨兵；VM 占 AS 1、GPU 判为可能在运行（TLB 失效走 STALE） | 第一份返回码与 `MultipassOffset` = 284，已写进缓冲的那一块**仍持锁**（锁 1、解 0、在途 1），没有 `pg drop:` 行；第二份从 284 续写、在途 2。两份依次执行：每块各写前、写后清理一次（`dc_clean` +2），第一块只写 [0, 284)、之后仍是哨兵，各块的 TLB 失效照发（`as_flush_fail` +1，日志 `AS1 LOCK/UNLOCK [0, +4700000000)` 与 `[4700000000, +3900000000)`）；全程没有 `already finished` 与 `dropped`；512 项全对，level-2 第 0 项指向 level-1 表（[0, 1 GiB) 可达），两把锁都由执行结束 |
| `pg-queued-copy-multipass` | 两个 range 的 COPY，第一份私有数据只够 1 条（96 字节） | 第一份写下 range 0、两把锁保留，range 1 写不下只结束它自己的两把（锁 4 / 解 2）；第二份续写 range 1（锁 6 / 解 4）；两份依次执行后两段照拷，每条记录清理 3 次（源段与目的段写前、目的段写后），累计 6 / 6、在途 0，没有 `already finished` 与 `dropped` |
| `pg-queued-update-process-teardown` | 排队之后 `DestroyProcess`，VidMm 再释放页表（页被记录锁着，只记待释放），再执行 | 执行时 `proc_gone` 作废、一项不写，锁在这条路径上结束；结束之后被锁的页才真正释放，块数回到排队之前 |
| `pg-queued-drain-at-remove` | 暂存的命令表副本丢失（没有执行，也没有经丢弃路径），随后卸载设备；这一条属于停止时还开着的那一份缓冲 | 卸载时 `RkgPagingPtLocksDrain` 先按批次结束它，写 `pg pt locks: 1 page table page(s) of the paging buffer still open at remove device (batch 1) ended as well`（'W'），逐项结束，0 泄漏，不再出现最后一次核对的那行 `page table page(s) still locked` 行 |
| `pg-queued-end-abandoned-buffer` | 系统建了一份分页缓冲、之后没提交（换下一份缓冲即成为"没提交"的那一类），下一份缓冲的记录执行完，随后卸载设备 | 执行前两张表各锁一把（2/0、在途 2），第二份执行后 2/1、在途 1；卸载时批次更早的那把按"系统建了、没提交"结束，写 `pg pt locks: 1 page table page(s) ended at remove device without their record being executed: the OS built the paging buffers holding those records and never submitted them (buffer batch below 2 ...)`（'I'），0 泄漏，没有最后一次核对的那行 `page table page(s) still locked` 行 |
| `pg-queued-end-modes` | 四种结束方式各走一遍：执行完、生成时写不下（DMA 缓冲没有令牌空间）、丢弃路径、缓冲被下一份替换后设备停止 | 每种方式恰好结束一条记录的一把锁、互不重解：`(a)` 执行后 1/1，`(b)` 返回 `INSUFFICIENT_DMA_BUFFER` 后 2/2，`(c)` 丢弃后 3/3，`(d)` 卸载时 5/5，四个阶段在途都回到 0，最后一次由 'I' 行结束、没有最后一次核对的那一行 |
| `pv-destroy-terms-group`（在 `test/kshim/test_kmd_sched_state.c`，不在本程序） | 经 `RkgDxgkCreateProcess` 建一个虚拟机工作者进程与登记到它名下的来宾进程，工作者记过 `SetVirtualMachineData`；槽 0 上摆一个 VM 是来宾 VM 的 `ACTIVE` 组（固件接口不就绪，杀组直接离槽），经 `RkgDxgkDestroyProcess` 销毁来宾，再销毁工作者、放掉组的 VM 引用 | 来宾销毁之后组 `TERMINATED`、离槽、`Destroyed`，日志有 `cleanup: 1 group(s) terminated, 0 left on slots`；工作者对象 `VmGroupsTerm + VmGroupsLeft` 加 1（留槽 0）、`VmGuestCount` 减 1、`VmGuestsGone` 加 1；工作者对象随来宾对象的最后一个引用释放，写 `pg vm cleanup: vm …` 汇总行（`guest processes destroyed 1, groups terminated 1, groups left 0`）。`RkgPgDestroyBegin` 不调 `RkgPvVmGuestTeardown`，或 `RKG_PG_HOOKS.GroupsTerm` 换成空函数时，4 条断言失败 |
| `vid-shad-purge-before-release` | 本进程的作业正在 vdec0 上执行（队首、`VidJobBusy = 1`），进程有一份第 2 版影子，经 `RkgDxgkDestroyProcess` 销毁 | 编排的次序是先清视频作业、后还影子页表：清队列清掉队首、置"等复位"、登记一项 vdec0 的扣留，随后 `RkgVidShadRelease` 把这份影子交给它（扣留项的 `Shad` 等于这份影子、释放计数不变、影子页不还）；`RkgVidShadReleaseHeldEng` 之后还清。两步次序颠倒时影子先还、扣留项拿不到影子，断言失败（`vid-shad-hold-handover` 的扣留是用例自己先登记的，分不出这两种次序） |
| `pg-hooks-table` | 经 `KmdDevAdd` 建设备（走 `RkgDxgkAddDevice`） | `Dev->PgHooks` 非空，9 项逐个等于原来点名调用的函数：`RkgResetRequest`、`RkgGroupVmUnlinked`、`RkgGroupsOfVmTerminate`、`RkgHwqFenceRecExecute`、`RkgVidShadHook`、`RkgVopMmuAperturePa`、`RkgDispPagingAperture`、`RkgAllocQuery`、`RkgAllocNoteResidency` |
| `pg-hooks-route` | 把 `Dev->PgHooks` 临时换成记录表（排复位、写栅栏记录与驻留簿记只记不转，其余转调原表），依次走：清缓存超时（`RAWSTAT` 写 0）、一条 `SIGNAL_MONITORED_FENCE` 分页记录、`NOTIFY_RESIDENCY`、`MAP_APERTURE_SEGMENT`（开发板实测的固件帧缓冲窗口与光圈 `0x41030000`、2072 页）、段 1 页表项的叶级 `UPDATE`、PV 虚拟机进程工作者先销毁来宾后销毁 | `ResetRequest` 一次、原因 `RKGPU_RESET_FLUSH_TIMEOUT`；`FenceRecExec` 一次，来源 `paging command table`、来源对象 NULL、提交号 0、载荷就是 `Rec->Pte`、字节数等于 `DataBytes`；`AllocResidency` 一次，实参与 DDI 字段一致；`Aperture` 一次、`IsMap = 1`、`Args` 就是传进来的那份，日志有 `pg map_aperture #`；叶表项写成光圈这一页背后的物理页（MDL 第 0 页），`AperturePa` 回 1，`AllocQuery`、`VidShadSync` 各一次；两次销毁各经 `GroupsTerm` 终止来宾 VM 一次 |

- `resv-link-other-l2` 防止的缺陷：只按下标判断是否接回时，别的 512 GiB 的 level-2 表第 0 项置无效也被改写成指向 KMD level-1 表的描述符，内核专用的预留区挂到用户可达的高地址上，例如 512 GiB + 2 MiB 处能访问 CSF 环与同步对象。
- `pg-queued-*` 防止的缺陷：排队的记录按生成时保存的 `CpuVirtual` 写，硬件调度下强杀进程后，VidMm 已撤的页表在调度线程里被写，开发板蓝屏 `0x50`；进程已销毁时还会解引用已释放的进程对象。主机上修前 ASan 报 `heap-use-after-free`（`RkgPgExecUpdate` 写已还的表页、`RkgPgProc` 读已释放的进程对象）。
- 前七条覆盖的链：记录在生成时（DDI 内）锁住目标页表页，执行时经这把锁的 MDL 建的系统映射写，每条结束路径（写、作废、进程已销毁、丢弃、副本再执行）都结束锁。`-live` 是锁还在时写入的对照组；`-pt-released` 与 `-held-until-unlock` 里 VidMm 撤掉的是被锁住那一页的 CPU 映射；`-drop-records` 走 `RkgPagingDropRecords` 的幂等；`-duplicate` 走令牌查不到的作废。锁不住时的当场写退路与 `RKG_PG_PT_BUSY` 分支（同一条令牌被执行与丢弃同时碰到，不该发生）没有主机用例，判据靠 kshim 自测与代码审查。
- 后四条防止的缺陷：生成函数返回 `INSUFFICIENT_DMA_BUFFER` 时把已写进缓冲的记录的锁也结束，VidMm 照常提交那份缓冲，执行时报 `already finished`、整块作废，开发板上 [0, 1 GiB) 的 level-1 表项没写、GPU 停止响应。把这种写法的 `driver/paging.c` 换回来跑，`-multipass` 两条共 17 处失败、日志出现 `pg update dropped: lock token 1 is already finished ... level 2 idx 0 n 284`。`-process-teardown` 与 `-drain-at-remove` 补上进程拆除之后的执行与卸载时的收尾。
- kshim（`test/kshim`）的自测撑住这条修法在主机上的前提：`pages-locked` 核页被锁住时 `MmFreePagesFromMdl` 只记待释放、最后一个 `MmUnlockPages` 才真正回收、经锁住的 MDL 建映射照常读写；`mdl-map-unlocked`（死亡用例）核"手工填 PFN + 借 `MDL_PAGES_LOCKED`"建映射按 Driver Verifier `0xC4`/`0x85` 报违例；`pages-after-unlock`（死亡用例）核解锁之后经 VidMm 的原地址访问即 ASan 报错；`pages-locked-twice` 核同一页被两个 MDL 各锁一次时锁引用按 MDL 记账、页留到第二个解锁才释放（多块续写时两条记录锁同一张表）；`cache-observe` 核 kshim 记下 `KeInvalidateRangeAllCaches` 的 VA、长度与换算到的物理地址，并在第二份映射请求的缓存类型与页的分配类型不同时计数；`dc-clean-unmapped`（死亡用例）核对已撤的 VA 做缓存维护按违例报；`mdl-reinit`（死亡用例）核 `IoAllocateMdl` 之后再 `MmInitializeMdl` 清掉 `MDL_ALLOCATED_FIXED_SIZE`、`IoFreeMdl` 时按违例报。用例与期望文字见[本机内核垫片测试](../../../testing/host/kmd-unit/README.md#本机内核垫片测试)。页的归属决定清不清得了，两节对照着核：`pg-coh-count` 把诊断开关 `CohFlushOnMap` 打开跑一条叶级记录，选中的页不归本驱动时核记录只为页表页建一个 MDL、目标页一个 MDL 一次映射都没有、一次 `KeFlushIoBuffers` 都不调、写前写后各一次 `KeInvalidateRangeAllCaches` 仍是记录自己的那两次；`pg-coh-own-flush` 让同一条记录的叶项指向驱动自留区（`RkgPgOwn*`）的页，核恰好一次 `KeFlushIoBuffers`（块的那份已锁 MDL）、仍然只建页表页那一个 MDL、按 VA 的缓存维护仍只有那两次，表照旧写对。`pg-fence-refuse` 直接调 `RkgPagingFenceMap`，核只有 GPU 地址时不建映射（返回 NULL、`*MdlOut` 为空、`*PaOut` 为 0）、原因串点名页的归属与 Verifier 的 `0xC4/0x85`、对齐不合格单独报，以及 `RkgPagingFenceUnmap(NULL, NULL)` 是空操作。回退到借标志时报不报，由死亡用例 `mdl-map-unlocked`（手工填 PFN + 借 `MDL_PAGES_LOCKED` 建映射）核。

## 开发板测试

工具：`kmtprobe` 的 `alloc` 与 `walk`，以及 `tools/run-stage2-t4b-mem.ps1`。

1. 运行 `tools/run-stage2-t4b-mem.ps1 -Package <包>`，脚本安装驱动并依次跑五组 `kmtprobe alloc`。
2. 脚本对每个已映射分配的首页发 Escape 0xE02，读回四级表物理地址与描述符。
3. 对预留区起点再走一次表，核对 level-1 项是否指向 KMD 叶表。
4. 停止设备后读 `paging counts` 与 `alloc counts`，核对计数平衡。

判据：

| 测试项 | 判据 |
|---|---|
| 走表 | `levels=4`，叶描述符有效，`out_pa` 与分配映射一致；表物理地址可读 |
| 预留区走表 | `-Va low` 时 `walk_resv` 到 level-1 项，且等于 KMD 叶表物理地址 |
| 缓存属性 | 缺省叶描述符 `attridx=1`、`sh=3`；非缓存轮 `attridx=0`、`sh=2` |
| 叶级越界 | `resv_leaf_write` 差值为 0 |
| 计数 | `records == executed`，`leaf_alloc == leaf_free` |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-09 | 0.0.1009.2240 | 走表与预留区走表失败：`read_fail`，描述符 `0x497003`；分配映射通过 |
| 2026-10-10 | 0.0.1009.2310 | 三段 72 次走表全部通过；`levels=4`；预留区走表、缓存属性、叶级越界通过；无蓝屏 |
| 2026-10-21 | 0.0.1021.1256 | 主机自测通过；系统内存侧改动未上板 |
| 2026-10-25 | 0.0.1025.1357 | 失败：进程销毁全部设备后再建 Vulkan 设备，复用的 level-2 表页被判为记录重放，预留区没接回，任务组绑不上，约 2.2 秒后超时复位 |
| 2026-10-25 | 0.0.1025.1443 | 通过：同一复现条件下复用的表页按"链接位不全"接回，128/128 已链接，没有超时复位；Vulkan 应用 300 帧 `RESULT pass` |
| 2026-11-08 | 30.0.1108.649 | OpenCL Math 两段各 106 个子测试全过，进程退出时每段有 6 行 `sched: group … on faulting VM …: FATAL_FAULT (faulted fence 0, none in flight)`：预留区脱链被当作页错误杀掉没有在途作业的组。改为挂起空闲的组之后的代码未上板 |
| 2026-11-08 | 30.0.1108.1257 | 通过：脱链改为先挂起槽上空闲组、后写无效项之后，Superposition 不再出现 `AS_ACTIVE bit stuck` 与页表锁等待，同轮 Unigine 五项都用满时限、内核 E 行 0、超时恢复与页错误 0 |

## 未覆盖

- `CohFlushOnMap = 1` 对 Zink 页错误复现率的影响只记录、不判（切片 `cohflush`，见“判据汇总”）：归本驱动所有的页（驱动自留区）开关打开时真做缓存写回，不属于它的页（VidMm 的用户分配，只有物理地址）只计数、判别不了旧脏行。开发板上的用户分配都不在自留区里，所以这一片看到的应仍是计数行；自留区那一半由主机单测 `pg-coh-own-flush` 核，上板另立判据。进度栅栏不建映射之后的系统队列提交同样没有板上判据：开发板上每个队列都带 CPU 映射，这条拒绝路径走不到。

- VidMm 主动发 `NotifyEviction` 驱逐页表的形态没有在开发板上触发；现有记录是普通 UPDATE 静默释放。
- 内核对象映射路径的页面错误和大压力场景不在本模块测试内，归[进程地址空间](../process-vm/README.md)与调度模块。

## 判据汇总

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/paging.c` `gpu-win:driver/pgproc.h` `gpu-win:driver/wddmif.h` `gpu-win:driver/rk3588gpu.h` `gpu-win:driver/pgcoh.h` `gpu-win:driver/vm.c` `gpu-win:driver/mcupt.c` `gpu-win:driver/mcupt.h` `gpu-win:driver/resvlink.h` `gpu-win:driver/ddi.c` `gpu-win:driver/ddi_misc.c` `gpu-win:driver/ddi_submit.c` `gpu-win:driver/submit.c` `gpu-win:driver/hwq_exec.c` `gpu-win:driver/device.c` | `—` |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `kshim` | L2 | `pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_mem,test_kmd_sched` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `cohflush` | 切片 | `KMD-MEM-PT:cohflush` | `—` |

- `unit` 与 `kshim` 即"主机测试"一节的两条命令。
- `cohflush` 判诊断开关 `CohFlushOnMap` = 1：切片的开关段与页错误阳性对照模式 O 的两个开关（`FlushIdMode` = 1、`JobFlushCleanMask` = 0）一起写入并重启 GPU 设备，组末恢复。判这次加载的 `FlushIdMode` 与掩码两行、跑一次 `kmtsmoke` 之后有 `pg: CohFlushOnMap on:` 一行、`glbench -s fill` 40 次都运行完、没有超时恢复。出错次数、`pg: CohFlushOnMap:` 计数行与 `requester 6 (plr)` 行只记录。这一片现在证明的是"开关打开时驱动照常跑、只多算一遍选页"，不是清理前后的差别：开关不做缓存维护，判别不了旧脏行，与同一负载不开本开关的 `KMD-RCV-PF:zink-fill-qclean` 模式 O 一段也不再是对照关系。
