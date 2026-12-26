---
id: KMD-MEM-SCAN
title: 光圈段与 vop_mmu 映射
paths:
  - driver/vopmmu_calc.c
  - driver/vopmmu.c
  - driver/vopmmu.h
  - driver/rk_iommu_v2.h
  - driver/rk_seg.h
  - driver/qai.c
  - driver/paging.c
  - driver/dispout_core.c
  - driver/alloc.c
  - driver/escape.c
---
# 光圈段与 vop_mmu 映射

驱动向 VidMm 报告的光圈段（第 1 段）由 VOP2 的 IOMMU（`vop_mmu`）映射：段地址就是 IOVA，`vop_mmu` 是这段地址的页表。本模块规划光圈 IOVA 与页表对象、应答光圈页的 `MAP` / `UNMAP`、打开与关闭两组分页并处理故障中断，以及接管、停机交回与休眠恢复的生命周期次序。

## 职责

- 负责：光圈段的 IOVA 规划、`vop_mmu` 页表对象的建与拆、驱动哑页与固件帧缓冲的恒等窗口；`vopmmu_calc.c` 的纯函数可进主机单测。
- 负责：应答 VidMm 对光圈段（段 1）的 `MAP_APERTURE_SEGMENT` / `UNMAP_APERTURE_SEGMENT`：把页写进 `vop_mmu` 的页表（`MAP`）、撤下时改指 VidMm 给的哑页（`UNMAP`），两组分页开着且就绪时清整表。写表只看页表在不在：显示引擎复位期间就绪为 0 而表还在，`MAP` / `UNMAP` 仍然写进表；表未建时拒绝并记 'E'。
- 负责：复用[瑞芯微 IOMMU 第 2 版](../../../video/iommu/rk-iommu/README.md)（`VID-MMU-RKMMU`）的步骤表打开与关闭 `vop_mmu` 的两组分页、换目录与清 TLB（VOP 的 Bank），并在显示中断里处理页错误与总线错误（清整表、发"页错误已处理"、风暴保护）。
- 负责：接管时建表并打开两组分页、置就绪；停机交回时核对各开着的窗口都在恒等窗口里，再关分页、放表与蓝屏缓冲；休眠恢复按逐组分类打开或换目录。
- 不负责：分配落在哪个段、段集合、主表面标记，归[分配与共享](../allocations/README.md)（`KMD-MEM-ALLOC`）。
- 不负责：分页记录的生成、GPU VA 走表与页表项写入，归[GPU 页表与分页操作](../page-tables/README.md)（`KMD-MEM-PT`）。
- 不负责：`SetVidPnSourceAddress` 的提交模式核对与写硬件，归[翻页](../../../display/scanout/flip/README.md)。
- 不负责：第 1 个系统内存段，归[系统内存段](../system-segment/README.md)（`KMD-MEM-SYS`）。
- 不负责：硬件光标、VOP2 图层与显示时序，归[扫描与翻页](../../../display/scanout/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| IOVA 规划与页表对象 | `KMD-MEM-SCAN-PLAN` | 光圈基址与恒等窗口的规划、光圈内的范围与页下标、翻页的首末页核对、恢复分类与强制复位判定；页表页与哑页的分配与释放、填表 | `driver/vopmmu_calc.c` 的 `RkgVopMmuCalcPlan`、`RkgVopMmuCalcApertureRange`、`RkgVopMmuCalcPageIdx`、`RkgVopMmuCalcScanCheck`、`RkgVopMmuCalcRestore`、`RkgVopMmuCalcForceReset`；`driver/vopmmu.c` 的 `RkgVopMmuTableBuild`、`RkgVopMmuTableTearDown` |
| 映射与撤下 | `KMD-MEM-SCAN-MAP` | 应答段 1 的 `MAP` / `UNMAP`：核对段号、光圈范围、MDL 与哑页，逐页写表项、`dsb`、清整表；拒绝写出原因并回 `SUCCESS`；MAP/UNMAP 的次数与页数 | `driver/dispout_core.c` 的 `RkgDispPagingAperture`（`driver/paging.c` 经 `RKG_PG_HOOKS.Aperture` 调）；`driver/vopmmu.c` 的 `RkgVopMmuApertureMap`、`RkgVopMmuApertureUnmap`、`RkgVopMmuApStats`、`RkgVopMmuSetReady`；`driver/vopmmu_calc.c` 的 `RkgVopMmuCalcApWrite` |
| 打开关闭与故障 | `KMD-MEM-SCAN-MMU` | VOP 的 Bank 与两组步骤表（打开、关闭、换目录、清 TLB）、`AUTO_GATING` 只写不核、第 8 步超时后置 bit1 重试；显示中断的 MMU 分支（页错误解码、清整表、发"页错误已处理"）、风暴保护与垂直同步恢复、DPC 的故障行 | `driver/vopmmu_calc.c` 的 `RkgVopMmuPagingOnCb`、`RkgVopMmuPagingOffCb`、`RkgVopMmuDirSwitchCb`、`RkgVopMmuZapTlbCb`、`RkgVopMmuIsrRun`、`RkgVopMmuIsrVsync`；`driver/vopmmu.c` 的 `RkgVopMmuPagingOn`、`RkgVopMmuStop`、`RkgVopMmuZapTlb`、`RkgVopMmuIrqClaim`、`RkgVopMmuIrqHandle`、`RkgVopMmuIrqFrame`、`RkgVopMmuIrqLog`；ISR 的调用点在 `driver/dispout_irq.c` |
| 生命周期 | `KMD-MEM-SCAN-LIFE` | 接管时建表、必要时先关第一个口桌面窗口、打开两组分页并置就绪；停机交回时核对每个还开着的窗口都在恒等窗口里，再清中断认领标志、关分页、放表与蓝屏缓冲；休眠恢复按逐组的分类打开或换目录，并安排第一个口此刻读的地址 | `driver/vopmmu_calc.c` 的 `RkgVopMmuCalcTakeoverOrder`、`RkgVopMmuCalcHandbackCheck`、`RkgVopMmuCalcResume`、`RkgVopMmuCalcResumeOrder`、`RkgVopMmuPagingOnGroupCb`、`RkgVopMmuDirSwitchGroupCb`；`driver/vopmmu.c` 的 `RkgVopMmuIrqMask`、`RkgVopMmuRestorePlan`、`RkgVopMmuRestoreRun`；`driver/dispout_core.c` 的 `RkgDispIommuTakeover`、`RkgDispIommuHandback`；`driver/dispout_resume.c` 的 `RkgDispResumeIommu` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/vopmmu_calc.c` | 光圈基址与恒等窗口的规划、范围与页下标、首末页核对、恢复分类、强制复位判定、接管与交回与恢复的次序、MAP/UNMAP 的核对与逐页填表；VOP 的 Bank 与两组步骤表的入口（含单组入口）、故障中断的解码与风暴恢复 |
| `driver/vopmmu.c` | `vop_mmu` 窗口的映射、页表对象的建与拆、驱动哑页、恒等窗口的填表与恢复时补表项、光圈的映射与撤下（MAP/UNMAP 的应答与计数）；两组寄存器的 MMIO 回调、打开与关闭分页、换目录、清 TLB、两组 `INT_MASK`、认领标志、ISR 与 DPC 的入口；停机交回的核对与恢复计划的执行 |
| `driver/vopmmu.h` | `vop_mmu` 的窗口、偏移与光圈规划常量，规划、页表对象、MAP/UNMAP 请求、步骤表与故障中断的原型 |
| `driver/rk_iommu_v2.h` | 与视频共用的瑞芯微 IOMMU 第 2 版：表项编码 `RkgVidMmuEnt`、状态位、Bank 结构与打开、关闭、换目录、清 TLB 的步骤表（`vopmmu.c`、`vopmmu_calc.c` 直接包含，执行器经它带入） |
| `driver/rk_seg.h` | 段号 `RKG_SEG_APERTURE`、段内地址口径 `RKG_SEG_FORM_*`、`RKG_PAGE_SIZE` 与 `RkgSegSetHasSeg`（`rk3588gpu.h` 与 `vopmmu.h` 包含） |
| `driver/qai.c` | 第二趟只写一个光圈段描述符（段标志、基址、长度与保留位） |
| `driver/paging.c` | 段 1 的 `MAP` / `UNMAP` 经 `RKG_PG_HOOKS.Aperture` 分派；段 1 渲染页表项经 `RKG_PG_HOOKS.AperturePa` 换算 |
| `driver/dispout_core.c` | `RkgDispPagingAperture`：段 1 的 `MAP` / `UNMAP` 应答；`UNMAP` 成功时的在扫窗口核对 `RkgDispUnmapScanCheck` |
| `driver/alloc.c` | 段标志 `F_SCANOUT`、`F_SCANOUT_TEST` 与上屏分配的段选择 |
| `driver/escape.c` | 0xE03 `DISP_STATE` 的光圈与映射计数字段 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[硬件访问](../../hw-access/README.md)（`KMD-HW`）
被依赖：[扫描与翻页](../../../display/scanout/README.md)（`DSP-SCAN`）、[调度与提交](../../scheduling/README.md)（`KMD-SCH`）
<!-- docs-tree:deps:end -->

- 依赖：设备启动时的开关缓存、分页进程的页表、VidMm 的驻留通知。
- 被[硬件光标](../../../display/scanout/cursor/README.md)依赖：光标缓冲映射在自管 IOVA 区间。
- 被[分配与共享](../allocations/README.md)依赖：上屏分配放进光圈段。
- 被[GPU 页表与分页操作](../page-tables/README.md)依赖：用本段的纯函数换算光圈段的页表项。
- 被[翻页](../../../display/scanout/flip/README.md)依赖：用本模块的地址核对整面。

## 本目录的文件

- [design.md](design.md)：光圈规划与页表对象、映射与撤下、接管与交回与恢复的次序、并发规则与设计选择。
- [platform.md](platform.md)：光圈 IOVA、页表与系统侧的事实。
- [reference.md](reference.md)：0xE03 字段、日志行与计数器。
- [testing.md](testing.md)：主机单测与验证记录。
- [troubleshooting.md](troubleshooting.md)：蓝屏、分页未确认、记录被拒与泄漏的处理。
