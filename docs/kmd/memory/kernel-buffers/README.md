---
id: KMD-MEM-KBUF
title: 内核缓冲与 tiler 堆
paths:
  - driver/gem.c
  - driver/heap.c
  - driver/heap.h
  - driver/jobseq.c
  - driver/jobseq.h
  - driver/host_tblpage.h
---
# 内核缓冲与 tiler 堆

本模块分配内核自己使用的缓冲，并管理 tiler 堆。内核缓冲包括队列命令环、固件接口页、挂起缓冲、同步对象、tiler 堆的 context 与 chunk。这些缓冲的物理页由驱动分配并常驻，GPU 地址来自进程的内核对象预留区或 MCU 内核窗口。

## 职责

- 负责：内核 BO。分配物理页、建写合并内核映射、在内核区取 GPU VA 并写页表；引用归零后释放。
- 负责：tiler 堆池。每个 VM 一个池，池里最多 128 个堆，每个堆由若干 chunk 组成。
- 负责：tiler 堆的增长与退回。调度线程处理固件内存不足时调用。
- 负责：表页缓存。按 64 KiB 块向系统要页，按页发给 KMD 叶表使用。
- 不负责：程序显存的分配、共享和描述，归[分配与共享](../allocations/README.md)（`KMD-MEM-ALLOC`）。
- 不负责：GPU 页表格式、PTE 更新和分页操作，归[GPU 页表与分页操作](../page-tables/README.md)（`KMD-MEM-PT`）。
- 不负责：进程 GPU 地址空间和内核对象预留区，归[进程地址空间](../process-vm/README.md)（`KMD-MEM-VM`）。
- 不负责：tiler 内存不足事件的读取、应答与门铃寄存器，归[调度与提交](../../scheduling/README.md)。
- 不负责：系统内存段、可扫描内存段的创建与回收，归[系统内存段](../system-segment/README.md)与[可扫描内存段](../scanout-segment/README.md)。

驱动里只有内核 BO：用户态的显存一律走 WDDM 分配，驱动没有用户可见的 BO 句柄、cookie 与 mmap。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 内核 BO | `KMD-MEM-KBUF-KBO` | 建/拆内核 BO：分配常驻物理页、写合并内核映射、取 GPU VA 并写页表、引用归零释放 | `driver/gem.c` 的 `RkgKboCreate`、`RkgKboDestroy`、`RkgBoCreate`、`RkgBoPut` |
| tiler 堆 | `KMD-MEM-KBUF-HEAP` | 池、堆、chunk 的创建与销毁，增长与退回，堆池随 VM 销毁 | `driver/heap.c` 的 `RkgVmGetHeapPool`、`RkgHeapCreate`、`RkgHeapEscDestroy`、`RkgHeapGrow`、`RkgHeapReturnChunk`、`RkgHeapPoolDestroy`；`driver/jobseq.c` 的纯逻辑 |
| 表页缓存 | `KMD-MEM-KBUF-TPC` | 按 64 KiB 块向系统要页、按页发放与回收、设备删除时保留在用的块 | `driver/gem.c` 的 `RkgTablePageAlloc`、`RkgTablePageFree`、`RkgGemEngineCleanup`；三个取还页入口的原型在 `driver/host_tblpage.h`（`render.h` 包含它） |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/gem.c` | 内核 BO 助手、BO 对象、表页缓存 |
| `driver/host_tblpage.h` | 宿主窄头：表页缓存的 `RkgTablePageAlloc`、`RkgTablePageFree`、`RkgTablePageAllocBelow4G` 三个原型；`render.h` 在原处包含它，视频文件（`driver/video_hw.c`、`driver/video_av1_hw.c`）只包含它 |
| `driver/heap.c`、`driver/heap.h` | tiler 堆池、堆、chunk、增长、退回与两个 Escape 入口 |
| `driver/jobseq.c`、`driver/jobseq.h` | 堆的纯逻辑：chunk 编码、context 步长、创建校验、内存不足判定 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[硬件访问](../../hw-access/README.md)（`KMD-HW`）
被依赖：[扫描与翻页](../../../display/scanout/README.md)（`DSP-SCAN`）、[调度与提交](../../scheduling/README.md)（`KMD-SCH`）
<!-- docs-tree:deps:end -->

- 依赖[进程地址空间](../process-vm/README.md)提供的映射原语与预留区：内核 BO 的 GPU VA 从那里取。
- 依赖[GPU 页表与分页操作](../page-tables/README.md)提供的表页与 KMD 叶表。
- 被调度与提交调用：组的命令环、同步对象、挂起缓冲在创建组时分配。
- 被用户态接口调用：tiler 堆的创建和销毁经 Escape 进入。

## 本目录的文件

- [design.md](design.md)：内核 BO 的生命周期、tiler 堆的结构与增长流程、表页缓存、锁与设计选择。
- [reference.md](reference.md)：两个 Escape 的参数与错误、`kernel_bo_bytes`、分页计数、注册表开关和日志行。
- [platform.md](platform.md)：固件的 tiler 堆协议、Windows 的预留区规则、本板取值。
- [testing.md](testing.md)：单元测试与开发板测试的命令、判据和验证记录。
- [troubleshooting.md](troubleshooting.md)：常见日志与处理。
