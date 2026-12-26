---
id: VID-MMU-VSI
title: Verisilicon IOMMU 1.2
paths:
  - driver/video_vsi_calc.h
  - test/hosttest_core.c
  - driver/vdec.c
  - driver/vid_reset.c
  - driver/video_av1_hw.c
---
# Verisilicon IOMMU 1.2

本模块驱动 AV1 解码器的 Verisilicon IOMMU 1.2：页表项、目录项与 PTA 项的编码，打开与关闭分页、切换页目录、清除 TLB 三类操作，以及故障中断的读取与清除。

- 表项编码、四张步骤表与故障解码已实现（纯逻辑，见"代码位置"）。打开与关闭分页、切换目录的硬件入口（上电链、下电链、复位与作业路径）和影子页表按本模块编码的写入已接入；故障对应到进程与上下文、作业判失败与上报见[视频页错误](../page-faults/README.md)。

## 职责

- 负责：VSI 的表项编码（页表项、目录项、PTA 项）与 IOVA 的两级下标；打开分页、关闭分页、切换目录、刷 TLB 四张步骤表；中断状态与故障的解码。
- 不负责：每个进程的 PTA 页与页表内容、影子同步，归[影子页表](../shadow-tables/README.md)（`VID-MMU-SHAD`）。
- 不负责：故障对应到进程与上下文、作业判失败，归[视频页错误](../page-faults/README.md)（`VID-MMU-PF`）。
- 不负责：瑞芯微第 2 版的 IOMMU（vdec0 等单元），归[瑞芯微 IOMMU 第 2 版](../rk-iommu/README.md)（`VID-MMU-RKMMU`）。
- 不负责：电源域与时钟，归[电源域与时钟](../../platform/power-clock/README.md)（`VID-PLAT-PWR`）。

## 代码位置

表项编码与解码（页表项 `RkgVidVsiPte` 与 `RkgVidVsiPtePa`、目录项 `RkgVidVsiDte` 与 `RkgVidVsiDtePa`、PTA 项 `RkgVidVsiPta` 与 `RkgVidVsiPtaPa`）、IOVA 的两级下标（`RkgVidVsiSlot`）、四张步骤表与故障解码（`RkgVidVsiFault`）都在 `driver/video_vsi_calc.h`（纯函数，主机单测直接包含）。四张表的执行入口：打开分页 `RkgVidVsiOnTable` 由 `RkgVidVsiOn` 执行，关闭分页 `RkgVidVsiOffTable` 由 `RkgVidVsiOff` 执行，刷 TLB `RkgVidVsiFlushTable` 由 `RkgVidVsiFlush` 执行，切换目录 `RkgVidVsiSwitchTable` 由 `RkgVidVsiSwitch` 执行。表由纯函数生成，经执行器 `RkgVidSeqRun` 用 `RKG_VID_SEQ_CB` 的四个回调访问寄存器，寄存器组用 `RKG_VID_SP_VSI`（MMIO 空间的第 4 个取值），偏移是 VSI 窗口内的偏移；主机单测（`test\hosttest_core.c` 的 `VID-MMU-VSI` 一节）用模拟寄存器运行同一份表。

硬件入口：打开与关闭分页由上电链、下电链与复位调用，切换目录由节点 2 的作业启动调用，故障的读取与清除在 AV1 的 ISR 中执行；故障的归属、上报与读回诊断在 `driver/vdec.c` 的 `vidJobDpcRun` 与 `driver/vid_reset.c` 的 `vidPfReport`、`vidPfWalkVsi`；AV1 的切换目录与目录读回在 `driver/video_av1_hw.c`（`vidEngAv1Switch`、`vidPfDirVsi`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频单元平台](../../platform/README.md)（`VID-PLAT`）
被依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：表项编码、打开与关闭分页的步骤表、切换页目录、刷 TLB、故障的读取与清除、超时、并发与加锁、设计选择；本模块读写的 VSI 窗口寄存器表。
- [platform.md](platform.md)：寄存器、页表格式、与第 2 版的差异，以及 Linux 读写寄存器的状态。
