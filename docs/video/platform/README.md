---
id: VID-PLAT
title: 视频单元平台
paths: []
---
# 视频单元平台

电源域与时钟、复位、中断分派、运行时电源、诊断是视频单元能工作的平台前提。共用数据：上电与复位是其他视频模块的前提。中断分派把各单元的中断交给[视频引擎与调度](../engine/README.md)的节点。诊断汇总状态、计数与 ETW 事件。边界：节点与作业归[视频引擎与调度](../engine/README.md)；整卡复位归 GPU 内核驱动。上述平台前提均已实现，开发板记录见各微模块的 testing.md；硬件没有的编解码格式见[硬件没有的编解码格式](unsupported-codecs/README.md)。

各视频单元的寄存器窗口、中断、IOMMU、电源域、时钟与复位，以及访问视频寄存器的规则，见 [platform.md](platform.md)。

## 下级模块怎样配合

- 电源域与时钟先为一个单元上电，并给出"能否访问"判定；其他模块仅在判定通过后读写该单元的寄存器。
- 诊断的按需探测调用电源域与时钟的上电与下电序列，在两者之间读寄存器。探测与 GPU 的上电、下电共用 GPU 内核驱动的 `CtlLock`。

## 下级模块

<!-- docs-tree:begin -->
- [电源域与时钟](power-clock/README.md)（`VID-PLAT-PWR`）：视频单元各电源域的上下电与空闲握手；时钟门控与分频；开关 VideoEnable。
- [复位](reset/README.md)（`VID-PLAT-RST`）：解码器软复位与硬复位；复位后重编程 IOMMU；整卡复位时一并复位。
- [中断分派](interrupts/README.md)（`VID-PLAT-IRQ`）：电源域开着才读各单元的中断状态；清中断源，DPC 分派到节点。
- [运行时电源](runtime-power/README.md)（`VID-PLAT-RTPM`）：空闲时断电源域、按需上电；每个视频引擎报一个电源组件。
- [诊断](diagnostics/README.md)（`VID-PLAT-DIAG`）：视频状态 Escape、gpudiag 的视频项、日志、计数与 ETW 事件。
- [硬件没有的编解码格式](unsupported-codecs/README.md)（`VID-PLAT-NOHW`）：VC-1、H.264 10 位与 4:2:2、AVS2 解码，AV1 与 VP9 编码：解码与编码单元都不支持。
<!-- docs-tree:end -->

## 本目录的文件

- [platform.md](platform.md)：各视频单元与图像处理单元的寄存器窗口、中断、IOMMU、电源域、时钟与复位；两份设备树的差异；访问规则。
