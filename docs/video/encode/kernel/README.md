---
id: VID-ENC-KERN
title: 编码单元（内核）
paths:
  - driver/video_venc_calc.h
  - driver/device.c
  - driver/video.h
  - driver/video_calc.h
---
# 编码单元（内核）

VEPU580 两核的电源、时钟、复位、中断、IOMMU 与可写寄存器表；编码节点。AV1、VP9 编码硬件没有，不报。

- 文档状态：设计（本页写设计，实现状态见模块注册表）。

## 职责

- 识别测试 ACPI 表里编码核 0/1 与它们各自两组 IOMMU 的四块窗口。启动设备按识别结果建立映射，不读写其中的寄存器。
- 编码核的快照与解码：19 个寄存器，其中 PMU 9 个、编码核的 CRU 寄存器 6 个、GPLL 4 个。
- 三项判定：能否为编码单元上电（核 0 与核 1 各一个入口）、能否访问编码核 0、能否访问编码核 1。每项返回第一个不满足的项、寄存器组、偏移与读数。
- 目标分频（`CLKSEL_CON(102)`、`(104)`），两核的上电表、下电表与 CRU 复位表。

## 边界

- 窗口的映射与解除映射归[视频资源并入 GPU 节点](../../../install/acpi/merge-video/README.md)的 `driver/video_hw.c`（`RkgVidWinMapFromRes` 与 `RkgVidUnmapAll`，由 `GpuParseResources` 与拆除路径调）；步骤表的执行器与共用结构在 `driver/video_calc.h`。
- 编码核上电链的调用点与开关归[电源域与时钟](../../platform/power-clock/README.md)；中断分支归[中断分派](../../platform/interrupts/README.md)；按需探测与 `gpudiag` 项归[诊断](../../platform/diagnostics/README.md)；编码节点、提交与完成读回归[节点与上下文](../../engine/nodes/README.md)与[作业执行与完成](../../engine/jobs/README.md)。
- 两组 IOMMU 的寄存器操作归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)；可写区段与写表归[编码寄存器库](../h264-regs/README.md)。
- AV1 与 VP9 编码硬件没有，不报。

## 代码位置

| 内容 | 位置 |
|---|---|
| 四块窗口的识别、快照与解码、三项判定、目标分频、六张步骤表 | `driver/video_venc_calc.h`（纯函数，驱动与主机单测共用） |
| 识别结果的映射、四块窗口的在位标志与六路中断的登记 | `driver/video_hw.c` 的 `RkgVidWinMapFromRes` 与 `RkgVidIrqResource`（由 `driver/device.c` 的 `GpuParseResources` 调）、`driver/video.h` |
| 已知视频窗口表 | `driver/video_calc.h` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [platform.md](platform.md) | 窗口与 IOMMU、电源域、时钟上限、复位、上电与下电的写值、访问规则、开发板读数 |
| [design.md](design.md) | 窗口识别、快照与解码、三项判定、目标分频、两核的上电与下电表、CRU 复位表、边界、设计选择 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[Miracast 无线投屏](../../../display/miracast/README.md)（`DSP-MIRA`）
<!-- docs-tree:deps:end -->
