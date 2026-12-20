---
id: D12-QRY
title: 查询、预测与间接绘制
paths: []
---
# 查询、预测与间接绘制

遮挡查询、查询解析与管线统计已实现：遮挡与二值遮挡按段录进命令池的虚拟查询池，跨渲染通道累加，结果在列表关闭与解析之前汇集进查询堆的缓冲；四种非时间戳查询类型采用四路解析（时间戳一路写在[时间戳查询](../commands/timestamp-queries/README.md)）；管线统计由 PanVK 的统计查询计数。共用数据与规则：查询堆收哪些类型、每种查询一项结果的字节数与管线统计位的次序由[查询解析](query-resolve/README.md)统一规定。预测、间接绘制与 CSF 条件与循环辅助也已实现：预测在 GPU 执行到 `SetPredication` 时把 64 位谓词解析成 32 位并快照，被预测的绘制、派发、间接执行、拷贝、清除与解析在命令流里跳过（[预测](predication/README.md)）；间接绘制的三种单动作签名经 PanVK 的间接绘制入口在 GPU 上按条数与计数循环（[间接绘制](draw-indirect/README.md)）；条件跳过包装住发作业的位置，并按缓冲计数循环（[CSF 条件与循环辅助](csf-helpers/README.md)）。只含派发参数的签名仍由[间接派发](../commands/dispatch-indirect/README.md)逐条展开。边界：时间戳查询归[命令列表与计算命令](../commands/README.md)，其中的查询堆、命令列表表三项与首次提交初始化写在[时间戳查询](../commands/timestamp-queries/README.md)。绘制与派发命令本身归[绘制、拷贝与 Bundle](../draw/README.md)与[命令列表与计算命令](../commands/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [遮挡查询](occlusion/README.md)（`D12-QRY-OCC`）：遮挡与二值遮挡查询，跨渲染通道累加。
- [查询解析](query-resolve/README.md)（`D12-QRY-RSLV`）：各类查询的解析与查询堆布局。
- [管线统计](pipeline-stats/README.md)（`D12-QRY-STATS`）：D3D12 管线统计接 PanVK 的模拟。
- [预测](predication/README.md)（`D12-QRY-PRED`）：SetPredication 对绘制、派发、拷贝等命令生效。
- [间接绘制](draw-indirect/README.md)（`D12-QRY-INDIR`）：绘制与带索引绘制的命令签名，带计数缓冲的间接执行。
- [CSF 条件与循环辅助](csf-helpers/README.md)（`D12-QRY-CSF`）：条件跳过与按缓冲计数循环的 CSF 指令封装。按缓冲计数循环已在 PanVK 的间接绘制里；本小模块实际是移植上游 PanVK 的条件渲染，Vulkan 驱动因此多一个扩展。
<!-- docs-tree:end -->
