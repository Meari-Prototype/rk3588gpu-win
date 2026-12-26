---
id: HRX-CAP-FDMA
title: 帧写入与缓冲
paths:
  - hdmirx/hrx_dma.c
  - hdmirx/hrx_conv.c
  - hdmirx/hrx_calc.h
  - hdmirx/hrx_calc_frame.h
  - hdmirx/hrx_calc_pin.h
  - hdmirx/hrx_conv.h
  - test/hosttest_hrx.c
  - test/hrx/hosttest_hrx.h
  - test/hrx/test_fdma.c
  - test/hrx/test_conv.c
  - test/hrx/test_diag.c
---
# 帧写入与缓冲

本模块为当前信号分配 4 GB 以下的物理连续缓冲，配置接收控制器的帧 DMA，在 `dma` 中断里轮转缓冲，并把完成的帧从硬件的存储格式转换为应用协商的格式。

## 职责

- 负责：连续缓冲池；帧 DMA 的配置、开始与停止；`dma` 中断的连接、ISR 与 DPC；缓冲轮转与丢帧；完成帧的时间戳；格式转换（BGR24、NV24、NV16、NV12 到 NV12、YUY2、RGB32）与最近邻缩放；无信号帧的内容；帧导出诊断的硬件部分。缓冲用 DMA 适配器的公共缓冲，缓存属性由系统按设备的 `_CCA` 决定，不需要维护（见 [design.md](design.md) 的"缓存维护"）。
- 不负责：信号描述的生成与信号变化的检测，归[HDMI 接收控制器](../controller/README.md)（`HRX-CAP-CTRL`）。本模块按信号描述工作，收到变化通知后停止 DMA。
- 不负责：AVStream 的帧缓冲、引脚状态、数据范围与时间戳的换算，归[Windows 采集接口](../avstream/README.md)（`HRX-CAP-AVS`）。本模块提供"取一帧完成的帧"与"转换到给定缓冲"两个接口。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 缓冲池 | `HRX-CAP-FDMA-BUF` | 按信号描述计算缓冲大小与平面偏移，分配与释放连续缓冲 | `hdmirx/hrx_calc_frame.h`、`hdmirx/hrx_dma.c` |
| 帧 DMA 与轮转 | `HRX-CAP-FDMA-DMA` | 存储格式与 DMA 配置、中断、缓冲状态机、时间戳、错误计数、停止 | `hdmirx/hrx_calc_frame.h`、`hdmirx/hrx_calc_pin.h`、`hdmirx/hrx_dma.c` |
| 缓存维护 | `HRX-CAP-FDMA-CACHE` | 按公共缓冲与 `_CCA` 的规则判定不需要维护（缓冲是不可缓存的映射）；转换耗时的开发板判据 | `hdmirx/hrx_dma.c` |
| 格式转换 | `HRX-CAP-FDMA-CONV` | 12 种输入与输出的组合、缩放、无信号帧 | `hdmirx/hrx_conv.c`、`hdmirx/hrx_conv.h` |

## 代码位置

`hrx_dma.c` 已有缓冲池的分配与释放、帧 DMA 的配置与开始停止、中断与轮转（`HRX-CAP-FDMA-BUF`、`HRX-CAP-FDMA-DMA`）；`hrx_conv.c` 已有格式转换（`HRX-CAP-FDMA-CONV`：BGR24 与三种 NV 输入到 NV12、YUY2、RGB32 的九种组合、缩放与无信号帧）。

| 文件 | 内容 |
|---|---|
| `hdmirx/hrx_calc_frame.h`（经伞头 `hrx_calc.h` 包含） | 纯函数：缓冲大小与平面偏移（`HrxFrameLayoutCompute`）、存储格式与 DMA 配置值、缓冲状态机的转换 |
| `hdmirx/hrx_dma.c` | DMA 适配器与缓冲池、中断连接、ISR 与 DPC、开始与停止（已实有） |
| `hdmirx/hrx_conv.h`、`hdmirx/hrx_conv.c` | 格式转换与缩放（已实有；主机单测与驱动共用，C 实现，可另加 NEON 实现） |
| `test/hosttest_hrx.c`、`test/hrx/hosttest_hrx.h`、`test/hrx/test_fdma.c`、`test/hrx/test_conv.c`、`test/hrx/test_diag.c` | 本模块的主机单测：骨架 `test/hosttest_hrx.c` 与共用头 `test/hrx/hosttest_hrx.h` 与另外三个采集模块共用；帧布局、缓冲状态机、寄存器写值、画面判读与 `dma start fence` 在 `test_fdma.c`，格式转换（含 NEON 等价性、分带、分段耗时与排空）在 `test_conv.c`，`FRAME` 诊断的出参布局在 `test_diag.c` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[ACPI 表](../../../install/acpi/README.md)（`INS-ACPI`）
被依赖：无
<!-- docs-tree:deps:end -->

- 依赖 `HRX-CAP-CTRL` 的信号描述与"能否访问"判定；依赖 `HRX-CAP-AVS` 解析的 `dma` 中断资源。

## 本目录的文件

- [design.md](design.md)：缓冲大小与数量、分配时机（DMA 适配器的公共缓冲）、DMA 配置、缓冲状态机、中断与 DPC、缓存维护（按 `_CCA` 不做维护）、格式转换的算法与色彩矩阵、无信号帧、并发、设计选择。
- [platform.md](platform.md)：帧 DMA 的寄存器、存储格式与内存布局、地址宽度、行距规则、中断，Windows 的连续内存与缓存维护接口，逐条标出处。
