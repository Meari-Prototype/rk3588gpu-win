---
id: KMD-MEM
title: 显存管理
paths: []
---
# 显存管理

本模块把 VidMm 的显存工作分成段、分配、页表、进程地址空间与内核缓冲。七个小模块各管一部分，这里只写它们之间的配合；模块内部的细节见各自的文档。

## 对象与归属

| 对象 | 模块 |
|---|---|
| 段 1 系统内存段描述符 | [系统内存段](system-segment/README.md)（`KMD-MEM-SYS`） |
| 光圈段（第 1 段）与 `vop_mmu` 映射 | [光圈段与 vop_mmu 映射](scanout-segment/README.md)（`KMD-MEM-SCAN`） |
| WDDM 分配与共享表面 | [分配与共享](allocations/README.md)（`KMD-MEM-ALLOC`） |
| 标准分配私有数据 | [标准分配](standard-allocations/README.md)（`KMD-MEM-STD`） |
| 用户页表 | [GPU 页表与分页操作](page-tables/README.md)（`KMD-MEM-PT`） |
| 预留区与 KMD 叶表 | [GPU 页表与分页操作](page-tables/README.md)、[进程地址空间](process-vm/README.md)、[内核缓冲与 tiler 堆](kernel-buffers/README.md) |
| VM 与 AS 槽 | [进程地址空间](process-vm/README.md)（`KMD-MEM-VM`） |
| 内核 BO 与 tiler 堆 | [内核缓冲与 tiler 堆](kernel-buffers/README.md)（`KMD-MEM-KBUF`） |

## 段、分配、页表、地址空间

段是 VidMm 放置分配的容器，分配只做簿记，记录段选择与标志。用户页表项由 VidMm 给出，本模块只负责写入。页表服务于进程地址空间，地址空间由 AS 槽承载。

### 段与分配

两个段模块向 VidMm 报告放置容器，分配模块决定每条分配进哪个段。`vop_mmu` 未就绪时只报系统内存段；就绪后上屏分配进光圈段。其余分配按标志选段，见[分配与共享的设计](allocations/design.md#段的选择)。标准分配先生成私有数据，分配模块再按普通分配建对象。

### 页表与地址空间

- 用户页表和用户 GPU VA 归 VidMm。本模块在 `UPDATE_PAGE_TABLE` 里按 `CpuVirtual` 写表项，在 `COPY_PAGE_TABLE_ENTRIES` 里直接拷贝表项到用户页表。
- 每进程一个 `RKG_VM`。VM 记 AS 槽、根表物理地址与引用计数，不持有页表。
- 组第一次上槽时，`RkgVmActive` 分一个 AS 槽，把根表物理地址写进 `AS_TRANSTAB`，再发 `UPDATE`。
- 写页表项后，只有该 VM 占着 AS 时才发 `LOCK`/`FLUSH`/`UNLOCK`。不占 AS 时不刷 TLB。
- 预留区叶表与 level-1 表归本模块，页来自[表页缓存](kernel-buffers/design.md#kmd-mem-kbuf-tpc-表页缓存)。VidMm 写 Level 1 覆盖预留区时，本模块把项改指向自己的叶表。细节见[页表设计](page-tables/design.md#kmd-mem-pt-resv-预留区叶表与链接)。

### 内核对象与表页

- 命令环、同步对象、tiler 堆不走分配 DDI。本模块自己分配常驻物理页，再映射进进程预留区或 AS0 的 MCU 窗口。
- 表页缓存的分配与回收见[内核缓冲与 tiler 堆的设计](kernel-buffers/design.md#kmd-mem-kbuf-tpc-表页缓存)。

## 一次分页操作的全过程

VidMm 决定驻留、换出换入或改页表后，把这些动作放进分页包。本模块不分配分配的后备页，只在分页包里看到页表项与传输请求。下表按顺序列出一次分页包从 VidMm 到驱动的路径。

| 顺序 | 发生什么 |
|---|---|
| 1 | VidMm 调 `DxgkDdiBuildPagingBuffer`，每个操作一项：页表更新、页表项复制、TLB 刷新、光圈段的 `MAP_APERTURE_SEGMENT` / `UNMAP_APERTURE_SEGMENT`、驻留通知 |
| 2 | 页表更新先校验层级与 PTE 指针，再定非缓存属性 |
| 3 | 驱动把记录写进 `pDmaBufferPrivateData`，并在 DMA 缓冲写令牌 |
| 4 | 一张表放不进私有数据余量时按余量切块。放不下返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`，`MultipassOffset` 记住进度 |
| 5 | `pDmaBuffer == NULL` 时当场执行。分页进程自己的页表初始化采用这条路径 |
| 6 | dxgkrnl 提交分页包。`SubmitCommandVirtual` 在分页锁下按令牌逐条调 `RkgPagingExecute` |
| 7 | `RkgPagingExecute` 按操作分派。更新写页表，复制拷页表，刷新刷 TLB，光圈 MAP/UNMAP 交给 `vop_mmu` 映射路径 |
| 8 | 更新执行时把 `DXGK_PTE` 翻成 LPAE 描述符，写完做 `dsb` 与 DC 清理 |
| 9 | Level 1 覆盖预留区时，该项写成指向 KMD 叶表的表描述符。Level 3 写完后记根表观察值 |
| 10 | 写完按 VM 是否占 AS 刷新 TLB。占着 AS 时发 LOCK、FLUSH、UNLOCK |
| 11 | 记录失败只记日志并继续。分页包按序上报完成，不能整体失败 |

一次分页包可以同时带页表更新、TLB 刷新与光圈 MAP/UNMAP。驱动按记录顺序执行，后面的记录能看到前面的页表更新。页表更新的记录生成见[页表设计](page-tables/design.md#kmd-mem-pt-emit-记录生成与格式)，执行与提交分派见[页表设计](page-tables/design.md#kmd-mem-pt-upd-执行与提交分派)，光圈映射的核对与填表见[光圈段与 vop_mmu 映射的设计](scanout-segment/design.md)。

页表写完只改了内存。组绑槽时 `RkgVmActive` 把根表物理地址交给 AS；该 VM 已占 AS 时，写完后的刷新立即做。

## 共用的规则

- 用户页表与用户 VA 归 VidMm：驱动不分配、不释放，只按给的 CPU 虚拟地址写表项，见[页表项与更新](../../external/dxgkrnl/paging-segments.md#页表项与更新)。
- 预留区叶表与 level-1 表的分配见[页表设计](page-tables/design.md#kmd-mem-pt-resv-预留区叶表与链接)，释放见[页表参考](page-tables/reference.md#ddi)。
- `BuildPagingBuffer` 只认两个返回码，重放要幂等，见[分页包](../../external/dxgkrnl/paging-segments.md#分页包)。
- 预留区只在 `CreateProcess` 内留一次，一张叶表不能两家共用，见[预留区](../../external/dxgkrnl/paging-segments.md#预留区)。
- 光圈段的段地址是 IOVA，`vop_mmu` 是这段地址的页表。页表项里的 `PageAddress` 在光圈段经光圈页表换算成物理页；系统内存段的页表项按物理页号。
- 完整的 VidMm 与 dxgkrnl 规则见[分页、段与 GPU 地址](../../external/dxgkrnl/paging-segments.md)。各小模块的 `platform.md` 只写本模块要守的部分。

## 不归显存管理

| 不管什么 | 归谁 |
|---|---|
| 固件地址空间 AS0 与 MCU 页表 | [固件地址空间](../firmware/address-space/README.md) |
| 页错误的 `DMA_PAGE_FAULTED` 上报、TDR 与整卡复位 | [页错误处理](../recovery/page-faults/README.md)、[TDR 复位与重启](../recovery/tdr/README.md) |
| 组的 CSG 槽、换入换出、绑槽前的腾槽判断 | [槽位调度与优先级](../scheduling/slot-scheduling/README.md) |
| 换扫描地址、垂直同步与显示时序 | [扫描与翻页](../../display/scanout/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [系统内存段](system-segment/README.md)（`KMD-MEM-SYS`）：向 VidMm 报告一个 256 MiB 的系统内存段。
- [可扫描内存段](scanout-segment/README.md)（`KMD-MEM-SCAN`）：启动时预留 4 GiB 以下的连续内存，作为第二个段报告，存放主表面。
- [分配与共享](allocations/README.md)（`KMD-MEM-ALLOC`）：分配的创建、打开、描述和引用计数，校验共享表面描述。
- [标准分配](standard-allocations/README.md)（`KMD-MEM-STD`）：为 dwm 需要的标准分配生成私有数据。
- [GPU 页表与分页操作](page-tables/README.md)（`KMD-MEM-PT`）：4 级页表；BuildPagingBuffer 生成页表更新操作。
- [进程地址空间](process-vm/README.md)（`KMD-MEM-VM`）：每个进程一个 GPU 地址空间，占用 7 个地址空间槽之一，含内核对象预留区。
- [内核缓冲与 tiler 堆](kernel-buffers/README.md)（`KMD-MEM-KBUF`）：分配命令环等内核缓冲，管理 tiler 堆的增长与回收。
- [与内核共享后备存储](shared-backing-store/README.md)（`KMD-MEM-BSTOR`）：WDDM 3.0 的 SetAllocationBackingStore：建分配判定，记下系统交来的后备存储地址并按归属进程与标签交给取用方。
- [分配通知](alloc-notify/README.md)（`KMD-MEM-ANOTE`）：WDDM 3.2 的分配驱逐与提升前通知，供 AFBC 一类压缩分配在离开设备访问前处理；系统文档标为预发布。
- [页式显存管理器](page-based-mm/README.md)（`KMD-MEM-PBMM`）：页式显存管理器特性：系统只给出特性号，没有公开规定。
- [独立显卡的显存接口](discrete-only/README.md)（`KMD-MEM-DGPU`）：交换范围、CPU 主机孔径与意外移除只用于独立显卡：本 GPU 是统一内存，没有 CPU 孔径，不能热拔。
<!-- docs-tree:end -->
