---
id: KMD-MEM-VM
title: 进程地址空间
paths:
  - driver/vm.c
  - driver/vmfault.h
  - driver/vamap.c
  - driver/vamap.h
  - driver/paging.c
  - driver/render.h
---
# 进程地址空间

每个进程一个 GPU 地址空间。驱动为它分配一个用户 AS 槽（共 7 个），记录 VidMm 给的根表，并把内核对象映射进本进程的预留区。

## 职责

- 负责：每进程建一个 VM 对象，保存 AS 槽、根表、引用计数和 tiler 堆池的簿记。
- 负责：分配、启用、复用、回收 AS 槽 1～7；AS0 固定给 MCU。
- 负责：记录根表物理地址：`SetRootPageTable` 优先，Level 3 更新观察值只在没有 DDI 值时使用。
- 负责：分页写 PTE 后按需刷新该 VM 的 AS。
- 负责：提供内核对象映射原语：用户进程写预留区的 KMD 叶表，AS0 走 MCU 窗口。
- 负责：页错误时关掉出错的用户 AS，并把故障现场交给调度线程。
- 负责：引擎挂起时解绑全部用户 AS，恢复时按需重新绑。
- 负责：维护纯逻辑库 `vamap.c`：区间树、区间分配器。
- 不负责：GPU 页表项的内容、分页操作、预留区叶表分配与上级项改写，归[GPU 页表与分页操作](../page-tables/README.md)（`KMD-MEM-PT`）。
- 不负责：内核 BO 的物理页、写合并映射、tiler 堆增长，归[内核缓冲与 tiler 堆](../kernel-buffers/README.md)（`KMD-MEM-KBUF`）。
- 不负责：组的 CSG 槽、换入换出、绑槽前的腾槽判断，归[槽位调度与优先级](../../scheduling/slot-scheduling/README.md)。
- 不负责：页错误的 `DMA_PAGE_FAULTED` 上报字段、杀组后的组状态，归[页错误处理](../../recovery/page-faults/README.md)。
- 不负责：TDR 与整卡复位流程，归[TDR 复位与重启](../../recovery/tdr/README.md)。
- 不负责：AS0 页表与 MCU 地址空间，归[固件地址空间](../../firmware/address-space/README.md)。
- 不负责：分配对象、共享表面、驻留簿记，归[分配与共享](../allocations/README.md)（`KMD-MEM-ALLOC`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| AS 槽 | `KMD-MEM-VM-AS` | 分配、启用、复用、回收 AS 槽；下槽进 LRU；挂起与恢复 | `driver/vm.c` 的 `RkgVmActive`、`RkgVmIdle`、`RkgVmAsAvailable`、`RkgVmReleaseAsLocked`、`RkgVmSuspendAllAs`、`RkgVmResumeAllAs`、`RkgVmReleaseAllAs` |
| 根表与 AS 刷新 | `KMD-MEM-VM-ROOT` | 记根表物理地址与项数、DDI 与观察值的优先级、写 PTE 后刷新 AS | `driver/vm.c` 的 `RkgVmSetRoot`、`RkgVmFlushRange`、`RkgVmAsFlushLocked` |
| 内核对象映射 | `KMD-MEM-VM-KMAP` | 把内核 BO 映射进进程预留区或 MCU 窗口，以及解除映射 | `driver/vm.c` 的 `RkgVmMapKernel`、`RkgVmUnmapKernel`、`RkgVmResvWrite` |
| 页错误 | `KMD-MEM-VM-FAULT` | 读 MMU 故障寄存器、关出错 AS、把现场交给调度线程 | `driver/vm.c` 的分段入口 `RkgVmFaultsTake`、`RkgVmFaultDiag` 等（原型在 `driver/vmfault.h`；处置次序在 `driver/group.c` 的 `RkgSchedHandleMmuFaults`） |
| 地址区间纯逻辑 | `KMD-MEM-VM-VAMAP` | 区间树、最低地址首次适配的区间分配器 | `driver/vamap.c`、`driver/vamap.h` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/vm.c` | VM 对象、AS 槽、根表、AS 刷新、内核映射、页错误、VM_GET_STATE |
| `driver/vamap.c`、`driver/vamap.h` | 区间树、区间分配器；纯逻辑，不访问硬件 |
| `driver/paging.c` | 进程对象与内核对象预留区；建 VM（`RkgDxgkCreateProcess`）、`SetRootPageTable` 的调用点；毁 VM 由 `driver/ddi_misc.c` 的 `RkgDxgkDestroyProcess` 在锁外调 `RkgVmProcessDestroy`，前半在本文件的 `RkgPgDestroyBegin`（原型在 `driver/pgproc.h`） |
| `driver/render.h` | `RKG_VM`、`RKG_PROCESS`、`RKG_AS_SLOT` 与导出原型 |
| `driver/vmfault.h` | 页错误的处置入口（`group.c`）与 `vm.c` 分段入口的原型、锁与 IRQL 前提 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[硬件访问](../../hw-access/README.md)（`KMD-HW`）
被依赖：[扫描与翻页](../../../display/scanout/README.md)（`DSP-SCAN`）、[调度与提交](../../scheduling/README.md)（`KMD-SCH`）
<!-- docs-tree:deps:end -->

- 依赖：`driver/paging.c` 的进程对象与预留区；`driver/mcupt.c` 的 `McuPtAttr` 与 `McuPtLockRegion`；`driver/gem.c` 的表页缓存；`driver/hw.c` 的寄存器读写与轮询；`driver/reset.c` 的复位请求。
- 被依赖：`driver/paging.c` 建毁进程与根表；`driver/group.c` 绑槽与页错误杀组；`driver/gem.c` 内核 BO 映射；`driver/escape.c` 的 VM_GET_STATE；`driver/ddi_tdr.c`、`driver/reset.c` 的 AS 全部收回。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 对象归属、生命周期、AS 槽、根表、刷新、内核映射、页错误、锁规则、设计选择 |
| [reference.md](reference.md) | 导出函数、Escape、计数器、日志行、`vamap` 接口 |
| [platform.md](platform.md) | 本模块的 AS 用法、MMU 中断处理、VidMm 与 dxgkrnl 的规则、开发板取值；寄存器与故障编码见外部文档 |
| [testing.md](testing.md) | 主机自测、开发板测试、验证记录、未覆盖项 |
| [troubleshooting.md](troubleshooting.md) | 现象、原因、检查方法、处理 |

## 术语

| 术语 | 指代 |
|---|---|
| AS | GPU 的地址空间槽，共 8 个；AS0 给 MCU，AS1～AS7 给用户进程 |
| AS 槽 | 引擎里 `As[]` 的一项，记录占用它的 VM |
| 根表 | GPU 页表的第 3 级表，`AS_TRANSTAB` 指向它 |
| 预留区 | 每进程在 `CreateProcess` 时预留的 GPU VA 区间 |
| KMD 叶表 | 预留区内由本驱动分配并写入的第 0 级页表 |
| MCU 窗口 | AS0 上给内核对象用的 GPU VA 区间 |
| LRU | 仍占 AS、但没有组在槽上的 VM 链表 |
| VM | `RKG_VM`，一个进程的 GPU 地址空间簿记 |
