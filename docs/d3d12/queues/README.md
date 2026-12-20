---
id: D12-QUE
title: 队列与同步
paths: []
---
# 队列与同步

命令队列建在节点 0 的上下文上，提交把 PanVK 命令缓冲交给队列。栅栏管监视与 GPU 侧信号、等待，时间戳频率与 CPU/GPU 时钟校准。队列优先级只收全局实时一位，所有队列按 MEDIUM 建，全局实时退回普通并记一次。共用数据：队列、栅栏与分配的生命周期一起由运行时回调管理。提交前的分页栅栏等待与[内存与缓冲资源](../memory/README.md)的驻留共用。边界：命令记录归[命令列表与计算命令](../commands/README.md)与[绘制、拷贝与 Bundle](../draw/README.md)；呈现归[呈现与 DXGI](../present/README.md)。本模块已实现三类命令队列的建拆与提交、栅栏对象与驻留、时间戳频率的读取与队列优先级。

## 下级模块

<!-- docs-tree:begin -->
- [命令队列](command-queues/README.md)（`D12-QUE-QUEUE`）：直接、计算、复制三类队列，建在节点 0 的上下文上。
- [提交](submission/README.md)（`D12-QUE-SUB`）：ExecuteCommandLists 把 PanVK 命令缓冲交给队列上下文。
- [栅栏](fences/README.md)（`D12-QUE-FENCE`）：监视栅栏；队列在 GPU 侧的信号与等待。
- [时间戳频率与校准](timestamps/README.md)（`D12-QUE-TS`）：时间戳频率与 CPU、GPU 时钟校准。
- [队列优先级](priority/README.md)（`D12-QUE-PRIO`）：优先级映射到上下文私有数据；内核驱动不支持时退回普通并记一次。
<!-- docs-tree:end -->
