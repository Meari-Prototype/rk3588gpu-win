---
id: VID-PLAT-IRQ
title: 中断分派
paths:
  - driver/hw.c
  - driver/video_hw.c
  - driver/video_calc.h
  - driver/video_life_calc.h
  - driver/device.c
---
# 中断分派

本模块处理视频单元的两路电平中断：电源域开着、视频在运行时读各单元的中断状态，清中断源，由 DPC 分派并计数。

- ISR 的视频分支、DPC 的解码与计数、"视频在运行"标志、上电链末步与下电链首步的屏蔽写入都已实现（见"代码位置"），上板判据见 [testing.md](testing.md)。

## 职责

- 负责：vdec0 与它的 IOMMU 两路中断的资源登记（GSIV 与触发方式）；"视频在运行"标志；ISR 读哪些寄存器、清哪些源；DPC 的解码、日志与计数；上电与下电时屏蔽与标志的先后（打开分页写 0，上电链末步才写 3）。
- 不负责：中断对象的创建、DPC 的排队与 GPU 三路的屏蔽，归[中断与 DPC](../../../kmd/hw-access/interrupts/README.md)（`KMD-HW-IRQ`）。
- 不负责：打开与关闭分页、故障寄存器的读写顺序本身，归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)（`VID-MMU-RKMMU`）。
- 不负责：上电与下电的序列，归[电源域与时钟](../../platform/power-clock/README.md)（`VID-PLAT-PWR`）。
- 不负责：页错误对应到进程与上下文、作业判失败，归[视频页错误](../../iommu/page-faults/README.md)（`VID-MMU-PF`）。
- 不负责：作业的完成与出错上报，归[视频引擎与调度](../../engine/README.md)（`VID-ENG`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/hw.c` | ISR 的视频分支：`RkgDxgkInterruptRoutine` 中显示分支之后、`HwOn` 判断之前经回调表 `RKG_IRQ_SINKS` 的视频一项（`Domain[1]`）调 `RkgVidIsrAll`，视频的认领与显示一样计入"已认领"的两处返回 `TRUE`。DPC 的视频分支：`RkgDxgkDpcRoutine` 中 `RkgDispDpc` 之后经同一项调 `RkgVidDpcAll`；表由 `driver/device.c` 的 AddDevice 登记（`driver/irq_sink.h`） |
| `driver/video_hw.c` | 三张单元次序表 `RkgVidIsrOrder`、`RkgVidDpcOrder`、`RkgVidDownOrder`（表项是单元号，次序与理由逐项写在表旁）与两个分派入口：`RkgVidIsrAll` 按 `RkgVidIsrOrder` 依次调各单元描述的 `Isr`（每个都调、不短路），`RkgVidDpcAll` 先调 `RkgVidJobDpc`、再按 `RkgVidDpcOrder` 调各单元描述的 `Dpc`；ISR 的七步 `RkgVidIsr`（读 `0x380` 与两组 `INT_STATUS`、清源、原子记位、排 DPC）、DPC 的六步 `RkgVidDpc`（取位、解码、按原因写日志与计数）、窗口读写 `vidWinRd` 与 `vidWinWr`；三个单元的"在运行"标志的置位与清零 `RkgVidUnitSetRunning`（vdec0 的读取 `RkgVidIsRunning`），按 `GpuSetHwOn` 的写法经 `RkgDxgkSynchronize` 修改；上电链第 9 步（`vidBringUp`）与下电链第 1 步（`RkgVidLifeDown`）的屏蔽写入，下电的 `I` 行带各计数 |
| `driver/video_life_calc.h`（经伞头 `driver/video_calc.h` 包含） | `0x380` 状态位的解码 `RkgVidVdec0StBits`、故障的计数项 `RkgVidIrqFaultKinds`、两组 `INT_MASK` 的开关表 `RkgVidSeqIrqOn` 与 `RkgVidSeqIrqOff` 及其执行 `RkgVidSeqIrqMaskOn`、`RkgVidSeqIrqMaskOff`、"屏蔽与标志的先后"的状态表 `RkgVidIrqOrderStep`、上电链第 9 步的失败阶段 `RKG_VID_UP_STAGE_IRQ`（纯代码，主机单测与驱动共用） |
| `driver/device.c` | `GpuParseResources` 只做分派：视频中断逐路交 `driver/video_hw.c` 的 `RkgVidIrqResource`（不进 `Irq[]`）；资源表里没有这几路时行为与并入前相同 |
| `driver/video_hw.c` | 视频中断的 GSIV、触发方式与翻译后向量记进视频的资源信息（`RkgVidIrqResource`），按路数写 `I` 登记行或 ACPI 表遗漏时的一行 `W`（`RkgVidIrqResReport`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：资源登记、标志、"ISR 的步骤"、"DPC 的步骤"、屏蔽与标志的先后、并发规则、设计选择；本模块读写的 vdec0 窗口寄存器表。
- [testing.md](testing.md)：单元测试的组名与覆盖内容、用例按原样输入的开发板读数、开发板测试的判据与验证记录。
