---
id: D12-QUE-FENCE
title: 栅栏
paths:
  - mesa:src/panfrost/d3d12/d3d12_fence.h
  - mesa:src/panfrost/d3d12/d3d12_fence.c
  - mesa:src/panfrost/d3d12/d3d12_queue_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fence_test.c
---
# 栅栏

栅栏对象：保存运行时给的两个 GPU 地址与标志，在队列上校验 GPU 侧信号与等待的句柄。

## 职责

- 负责：三个设备核心表项 `pfnCalcPrivateFenceSize`、`pfnCreateFence` 与 `pfnDestroyFence`。栅栏对象就地构造在运行时给的私有内存里，保存 `FenceCount` 为 1 的那一项的两个 GPU 地址与标志。
- 负责：命令队列表的 `pfnSignalFence` 与 `pfnWaitForFence`。校验队列与栅栏句柄，不改 `PhysicalAdapterMask`。
- 不负责：栅栏的信号、等待与 CPU 等待。运行时自己在队列的上下文上发出 GPU 信号与等待，自己做 CPU 等待，也自己经内核取时钟校准。
- 不负责：栅栏背后的显存。栅栏没有分配；驻留、逐出、让出与收回跳过它，归[驻留与逐出](../../memory/residency/README.md)（`D12-MEM-RES`）。
- 不负责：时间戳频率与校准，归[时间戳频率与校准](../timestamps/README.md)（`D12-QUE-TS`）。
- 不负责：命令列表与队列的配对，归[命令队列](../command-queues/README.md)（`D12-QUE-QUEUE`）与[提交](../submission/README.md)（`D12-QUE-SUB`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_fence.h`、`d3d12_fence.c` | 栅栏对象与五个入口：算私有内存大小、建栅栏、拆栅栏、信号、等待 |
| mesa 的 `src/panfrost/d3d12/d3d12_queue_area.c` | queues 一区的按区填表：把三个栅栏设备核心表项与两个队列表项装进表 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fence_test.c` | 栅栏对象的单测（`D12-QUE-FENCE (object)`） |

## 本目录的文件

- [design.md](design.md)：运行时与驱动的分工、建栅栏的校验、信号与等待的校验、驻留与逐出对栅栏的处理。
- [reference.md](reference.md)：五个入口、对象字段、常量、接受的取值、拒绝的字段与原因短语、日志行。
- [testing.md](testing.md)：单测的用例表与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
<!-- docs-tree:deps:end -->
