# GPU 页表与分页操作的外部规则

本文件记录本模块的取值、VidMm 与 dxgkrnl 的行为，以及开发板上确认的取值。GPU 页表格式与描述符位见 [GPU 页表格式](../../../external/mali-g610/paging.md)。

## GPU 地址空间能力

- 页表格式、层数、每级位数、页大小、VA 与 PA 位数、表项大小见 [GPU 页表格式](../../../external/mali-g610/paging.md#地址空间能力)。
- 本驱动报 `DXGK_PAGETABLEUPDATE_CPU_VIRTUAL` 更新模式，页表段号 0（系统内存），页表 4096 字节、按 4096 对齐。
- 大页与 64 KiB 页都不支持。
- 根表固定 4 KiB、512 项；`GetRootPageTableSize` 按 `NumberOfPte × 8` 返回。
- WDDM 的层级编号以叶表为 0、根表为 3；LPAE 硬件级 = `3 − Level`。

## 描述符格式

- 描述符的宽度、对齐、输出地址位、索引位与属性位见 [GPU 页表格式 › 描述符格式](../../../external/mali-g610/paging.md#描述符格式)。
- 用户 AS 的 `AS_MEMATTR`、`AS_TRANSCFG` 与 AS0 相同；页表遍历属性是写回（WB）。

## 地址空间与 TLB

- 每个进程一个 VM，占 7 个 AS 槽之一。
- 根表、TLB 维护的寄存器与顺序见 [GPU 页表格式 › AS 与 TLB](../../../external/mali-g610/paging.md#AS%20与%20TLB)；本模块在换根表、改活动 AS 的 PTE、AS 离槽时按它执行。
- `RkgAsUnlockRegion` 已包含缓存刷新，不重复清。

## 缓存与一致性

- 平台 `_CCA = 0`，GPU 与 CPU 不保证 I/O 一致。
- 立即路径：写完 PTE 后 `dsb sy` → DC 清理 → `dsb sy`。
- 记录路径：经锁住的页表页建的写合并映射（`MmWriteCombined`，页已有类型时沿用）写前清理 → `dsb` → 写 → `dsb` → 写后清理 → `dsb`。写前清理防万一形成写回别名时旧脏行写回盖掉新项（Arm ARM B2.11），次序与原文见 [design.md](design.md) 的"DC 清理"。
- DC 清理用 `KeInvalidateRangeAllCaches`，范围 = 访问目标表所用地址 + `StartIndex × 8`（立即路径是 `CpuVirtual`，记录路径是锁住的页表页经已锁 MDL 建的系统映射，见 [design.md](design.md) 的"记录执行时的页表访问"），长度 = `Num × 8`。按 VA 的维护作用在该 VA 换算到的物理位置上，对同一物理页的全部 VA 别名可见（Arm ARM D7.5.9.14、D8.18.1）。
- `KeInvalidateRangeAllCaches` 在 ARM64 上按 VA 维护，返回前完成，可在 ≤ DISPATCH 调用。
- KMD 叶表页是写合并映射，写 PTE 后不做 DC 清理。
- GPU 侧缺省缓存；分配带 `F_UNCACHED` 或 `DriverProtection` 带 `RKG_PROT_UNCACHED` 时才用非缓存属性。
- dxgkrnl 自有的叶页（`hAllocation == NULL` 且本批首项有效）一律映成 GPU 非缓存，避免 fence 读到旧值。

## VidMm 与 dxgkrnl 的规则

### 页表更新

- `DXGK_PTE` 的字段口径、`CPU_VIRTUAL` 更新模式，以及 `Repeat`、`InitialUpdate`、`NotifyEviction` 三个标志的语义，见[页表项与更新](../../../external/dxgkrnl/paging-segments.md#页表项与更新)。
- `Valid = 0` 的项表示无效；`Zero`、`LargePage`、`PageTablePageSize` 在本平台不使用。
- `Use64KBPages` 置位时驱动记一行 'W'，仍按 4 KiB 处理。
- 更新模式不是 `CPU_VIRTUAL`、层级 ≥ 4 或 PTE 指针为空时，驱动记日志并按空操作完成。

### BuildPagingBuffer 与提交

- 返回码、记录的落点与重放要求见[分页包](../../../external/dxgkrnl/paging-segments.md#分页包)。
- 放不下记录时返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`，并回写 `MultipassOffset`。VidMm 照常提交当前缓冲、再换缓冲续写（`nc-d3dkmddi-dxgkddi_buildpagingbuffer.md:83`），所以已写进缓冲的记录照常持锁、照常执行。
- 记录写在 `pDmaBufferPrivateData`，不写在 `pDmaBuffer`。每写一条记录，同时在 DMA 缓冲写 8 字节令牌，并把 `pDmaBuffer` 前移。
- 记录尾带 `{页表物理地址, 锁令牌}`（UPDATE 16 字节，COPY 32 字节）。页表页在生成记录时（DDI 内、CPU 地址有效）用 `MmProbeAndLockPages(Mdl, KernelMode, IoModifyAccess)` 锁住，VidMm 在记录执行完之前回收不了那一页；锁不住时这条不排队，改在 DDI 内核对后当场写。
- 记录执行晚于 DDI：保存的 CPU 地址只在 DDI 调用期间视为有效，执行时只用来核对，写页表经锁住那一页的 MDL 建的系统映射。
- 分页包按 `DmaBufferSize / 8` 计算记录条数，逐条执行。
- `NOTIFY_RESIDENCY` 只更新驻留簿记；本驱动没有光圈 GART。

### 预留区

- 预留的时机、大小口径、系统置无效、一张表不能两家共用、上级表被驱逐的处理，见[预留区](../../../external/dxgkrnl/paging-segments.md#预留区)。

## 物理内存访问

- 按物理地址读页表用 `MmCopyMemory(..., MM_COPY_MEMORY_PHYSICAL, ...)`；读前核对地址在 `MmGetPhysicalMemoryRanges` 的范围内，避免读 MMIO 触发外部中止。读不涉及锁，写不按这个口径做：排队的记录写页表用的是生成时锁住的那一页，不经物理地址借位建映射（Driver Verifier 的 `0xC4` 参数 `0x85` 拦的就是后者）。
- HWQ 进度栅栏不建驱动映射：栅栏页由系统持有，本驱动只有分页进程页表里的物理地址，锁不住也映射不了（理由见 [design.md](design.md) 的"进度栅栏页的映射属性"一节）；写地址取提交给的或建队列给的 CPU 映射。

## 开发板实测

| 项 | 值 |
|---|---|
| 分页包记录与执行数 | 312/312、177/177、312/312（三段） |
| 页表页物理地址例 | `0x4972fd000`、`0x4b9303000` |
| 失败时的表描述符 | `desc=0x497003`，走表 `read_fail` |
| 修正后的表描述符 | `0x4F56B1003`、`0x4F56B2003`，走表 `levels=4` |
| 缺省叶描述符属性 | `attridx=1(WB) sh=3 ap_ro=0 xn=0` |
| 非缓存叶描述符属性 | `attridx=0(NC) sh=2` |
| 预留区上级项 | `walk_resv` 到 level-1 项，等于 KMD 叶表物理地址 |

- 分页包执行时 `records == executed`，没有丢记录。
- 页表页落在系统内存，不在光圈段。
