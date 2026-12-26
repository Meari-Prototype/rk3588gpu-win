---
id: KMD-MEM-PT
title: GPU 页表与分页操作
paths:
  - driver/paging.c
  - driver/pgproc.h
  - driver/ddi_misc.c
  - driver/ddi_submit.c
  - driver/pg_hooks.h
  - driver/rk3588gpu.h
  - driver/device.c
  - driver/resvlink.h
  - driver/mcupt.c
  - driver/mcupt.h
---
# GPU 页表与分页操作

本模块把 VidMm 的页表更新翻译成 ARM LPAE 描述符并写入页表，并管理进程预留区里的 KMD 叶表。

## 职责

- 负责：规定 GPU 页表的格式：4 级、每级 9 位、4 KiB 页、48 位 VA、40 位 PA。
- 负责：处理 `DxgkDdiBuildPagingBuffer` 的页表类操作，生成 CPU 执行记录或当场执行。
- 负责：把 `DXGK_PTE` 翻译成 LPAE 页描述符或表描述符。
- 负责：创建进程时分配预留区的 KMD 叶表与 KMD level-1 表，执行时改写预留区上级项。
- 负责：为诊断工具提供只读查询：根表、预留区、叶表与链接状态。
- 不负责：分配、回收 VidMm 的页表页。VidMm 的页表页由 VidMm 分配，本模块只写入：立即路径经 `CpuVirtual`；排队的记录在生成时（DDI 内）锁住目标页表页，执行时经这把锁的 MDL 建的写合并系统映射写（写前、写后各做一次 DC 清理），记录以后不会再执行时才结束锁。私有数据写不下（多块续写）时只结束没写进缓冲的那一条，已写进的随缓冲照常提交、执行。表已被 VidMm 撤掉、或记录的锁令牌已结束（重复执行、系统重提交的副本）时作废，一项不写。
- 不负责：决定 GPU VA、建 AS 槽、绑槽，归[进程地址空间](../process-vm/README.md)（`KMD-MEM-VM`）。
- 不负责：光圈段的映射、`vop_mmu` 页表与故障中断处理，归[光圈段与 vop_mmu 映射](../scanout-segment/README.md)（`KMD-MEM-SCAN`）。
- 不负责：分配的创建、打开和驻留簿记，归[分配与共享](../allocations/README.md)（`KMD-MEM-ALLOC`）。本模块只查询分配私有标志。
- 不负责：页错误、TDR 和 AS 槽回收。页错误的处置在 `driver/group.c` 的 `RkgSchedHandleMmuFaults`，读现场、关 AS 在 `driver/vm.c`。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 进程对象与根表 | `KMD-MEM-PT-PROC` | `CreateProcess`/`DestroyProcess`、根表记录与大小应答、分页进程 | `driver/paging.c` 的 `RkgDxgkCreateProcess`、`RkgPgDestroyBegin`（DestroyProcess 的前半）、`RkgPgProcLiveRemove`、`RkgDxgkSetRootPageTable`、`RkgDxgkGetRootPageTableSize`；DestroyProcess 的编排在 `driver/ddi_misc.c` 的 `RkgDxgkDestroyProcess` |
| 记录生成与格式 | `KMD-MEM-PT-EMIT` | `BuildPagingBuffer` 的记录生成、记录格式与令牌写出、生成时锁住页表页 | `driver/paging.c` 的 `RkgPgEmit`、`RkgPgPtLock`、`RkgPgBuildUpdate`、`RkgPgBuildCopy`、`RkgPgBuildFlushTlb`；光圈段 `MAP`/`UNMAP` 经 `RKG_PG_HOOKS.Aperture` 交 `driver/dispout_core.c` 的 `RkgDispPagingAperture` |
| 执行与提交分派 | `KMD-MEM-PT-UPD` | 各操作的执行、提交时的分派、按令牌打开与结束页表锁、丢弃路径 | `driver/paging.c` 的 `RkgPagingExecute`、`RkgPgPtOpen`、`RkgPgPtUnlock`、`RkgPagingDropRecords`、`RkgPagingPtLocksDrain`、`RkgPgExecUpdate`、`RkgPgExecCopy`、`RkgPgExecFlush`、`RkgDxgkBuildPagingBuffer` |
| PTE 翻译与缓存清理 | `KMD-MEM-PT-XLAT` | `DXGK_PTE` 到 LPAE 的翻译、分页日志的 PTE 记录、DC 清理 | `driver/paging.c` 的 `RkgPteFromDxgk`、`RkgPgLogUpdate`、`RkgDcCleanRange` |
| 预留区叶表与链接 | `KMD-MEM-PT-RESV` | KMD 叶表与 level-1 表的分配、上级项改写、静默释放后的接回与脱链 | `driver/paging.c` 的 `RkgPgLeavesAlloc`、`RkgProcessRelease`、`RkgPgResvSlots`、`RkgPgLinkSet`、`RkgProcessResvLinked`、`RkgPgEvictHook`；`driver/resvlink.h` 的 `RkgResvLinkDecide` |

## 代码位置

- `driver/paging.c`：分页 DDI、记录生成与执行、PTE 翻译、预留区叶表；排队记录的页表锁与旁表也在这里（第 2 节）。光圈段 MAP/UNMAP 的应答经 `RKG_PG_HOOKS.Aperture` 交 `driver/dispout_core.c` 的 `RkgDispPagingAperture`。
- `driver/pgproc.h`：DestroyProcess 在 `driver/paging.c` 的两段（前半 `RkgPgDestroyBegin`、摘出活进程表 `RkgPgProcLiveRemove`）的原型；只给 `driver/ddi_misc.c` 的编排 `RkgDxgkDestroyProcess` 包含（见设计的 `KMD-MEM-PT-PROC`）。
- `driver/ddi_misc.c` 的 `RkgDxgkDestroyProcess`：DestroyProcess 的编排（L4）。调 `RkgPgDestroyBegin`，持 `PagingLock` 摘出活进程表（`RkgPgProcLiveRemove`）、清本进程的视频作业、还影子页表，放锁后调 `driver/vm.c` 的 `RkgVmProcessDestroy`；`paging.c` 因此不点名调视频。
- `driver/pg_hooks.h`：`vm.c` 与 `paging.c` 调上层的表 `RKG_PG_HOOKS`（9 项），`driver/device.c` 的 AddDevice 登记；`driver/rk3588gpu.h` 的 `GPU_DEVICE.PgHooks` 指向它（见设计的"调上层的表"）。
- `driver/rk3588gpu.h` 的 `GPU_DEVICE`：旁表的自旋锁 `PgPtLock` 与链 `PgPtList`，令牌发放 `PgPtNextToken`，三个计数 `PgPtLocked` / `PgPtUnlocked` / `PgPtInFlight`（`driver/device.c` 建链、停止设备与卸载时核对归零）。
- `driver/resvlink.h`：Level 2、Level 3 更新时预留区链接位的判定（纯逻辑）。
- 描述符位、页描述符属性模板 `McuPtAttr` 与 AS 锁定区计算 `McuPtLockRegion` 复用 `driver/mcupt.c`、`driver/mcupt.h`，与 MCU 地址空间同一格式。

驱动里没有用户地址空间的页表树：用户页表由 VidMm 分配，本模块只按 `DXGK_PTE` 写描述符。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[硬件访问](../../hw-access/README.md)（`KMD-HW`）
被依赖：[扫描与翻页](../../../display/scanout/README.md)（`DSP-SCAN`）、[调度与提交](../../scheduling/README.md)（`KMD-SCH`）
<!-- docs-tree:deps:end -->

- 上层：`driver/ddi_submit.c` 的提交路径按记录调用 `RkgPagingExecute`。
- 下层：`driver/vm.c` 的根表与 AS 刷新、`driver/gem.c` 的表页缓存。
- 调上层的表 `RKG_PG_HOOKS`（`driver/pg_hooks.h`）：`driver/alloc.c` 的分配查询与驻留簿记、`driver/group.c` 的组挂起与组终止、`driver/hwq.c` 的写栅栏执行端、`driver/vmmu.c` 的影子页表同步、`driver/vopmmu.c` 的光圈换算与 `driver/dispout_core.c` 的光圈应答都经它分派，本模块不点名调用它们。
- 内核对象映射：`driver/vm.c` 直接写 KMD 叶表 PTE。
- 诊断：`driver/escape.c` 的 0xE02 走表调用 `RkgProcessQueryPt`。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 工作原理、流程、表页归属、并发规则、设计选择 |
| [reference.md](reference.md) | DDI、分页记录、Escape、计数器、日志 |
| [platform.md](platform.md) | 本模块的取值、VidMm 与 dxgkrnl 的规则、缓存与物理内存行为；页表格式见外部文档 |
| [testing.md](testing.md) | 主机测试、开发板测试、验证记录 |
| [troubleshooting.md](troubleshooting.md) | 现象、原因、检查方法、处理 |

## 术语

| 术语 | 指代 |
|---|---|
| VidMm | dxgkrnl 中的显存管理组件 |
| dxgkrnl | Windows 图形内核，负责调用本驱动的 DDI |
| PTE | 页表项，8 字节 LPAE 描述符 |
| 叶表 | 第 0 级页表，表项指向 4 KiB 页 |
| 表描述符 | 指向下一级页表的描述符 |
| PFN | 页帧号，物理地址右移 12 位 |
| KMD 叶表 | 进程预留区内由本驱动分配并写入的叶表 |
| 预留区 | 每进程在 `CreateProcess` 时预留的 GPU VA 区间 |
| AS | 地址空间槽，GPU MMU 的 `AS_TRANSTAB` 指向根表 |
