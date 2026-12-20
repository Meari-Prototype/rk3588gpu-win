---
id: D12-CMD
title: 命令列表与计算命令
paths: []
---
# 命令列表与计算命令

一次计算提交按固定顺序经过这些下级模块。命令分配器提供记录用的内存，命令列表在内存里记录，命令缓冲接入把记录写进 PanVK 的命令缓冲。最后由队列提交。派发、缓冲拷贝与立即写入、缓冲 UAV 清除、缓冲与全局屏障、时间戳查询都是命令列表里的一种命令。间接派发多一层从缓冲取参数。共用数据：命令分配器与命令列表的生命周期绑定在一起。根参数在派发前上传的约定与[描述符与根签名](../binding/README.md)共用。CSF 流块复用与[查询、预测与间接绘制](../queries-indirect/README.md)的 CSF 辅助相关。边界：图形绘制与纹理拷贝归[绘制、拷贝与 Bundle](../draw/README.md)；提交与栅栏归[队列与同步](../queues/README.md)。九个下级模块都已实现：运行时建设备时要的命令池、命令录制器与命令列表能建出，命令列表能录制并在直接、计算或复制队列上执行。本中模块写命令列表的对象、录制入口的状态解析与计算一侧的命令；绘制、纹理拷贝、图形根参数与渲染目标的各项在[绘制、拷贝与 Bundle](../draw/README.md)、[图形管线](../gfx-pipelines/README.md)与[渲染目标](../render-targets/README.md)的模块里，经本中模块的解析函数核对录制态。屏障按列表所属的队列取着色器阶段，图形着色器写的 UAV 同样被同步。

## 下级模块

<!-- docs-tree:begin -->
- [命令分配器](allocators/README.md)（`D12-CMD-ALLOC`）：命令分配器的建立与复位，CSF 流块复用。
- [命令列表](command-lists/README.md)（`D12-CMD-LIST`）：命令列表的创建、复位、关闭与错误回报。
- [命令缓冲接入](cmdbuf-hook/README.md)（`D12-CMD-HOOK`）：从 D3D12 分配器取 PanVK 命令缓冲。
- [派发](dispatch/README.md)（`D12-CMD-DISP`）：Dispatch；根参数在派发前上传。
- [缓冲拷贝与立即写入](buffer-copy/README.md)（`D12-CMD-BCOPY`）：缓冲拷贝、立即写入与原子拷贝。
- [缓冲 UAV 清除](uav-clear/README.md)（`D12-CMD-UCLR`）：缓冲 UAV 的整数与浮点清除。
- [缓冲与全局屏障](buffer-barriers/README.md)（`D12-CMD-BBAR`）：缓冲转换、UAV 屏障与拆分屏障；CSF 子队列等待与缓存冲洗。
- [时间戳查询](timestamp-queries/README.md)（`D12-CMD-TSQ`）：时间戳查询堆、EndQuery 与查询解析。
- [间接派发](dispatch-indirect/README.md)（`D12-CMD-DINDR`）：只含派发的命令签名，带计数缓冲的间接执行。
<!-- docs-tree:end -->
