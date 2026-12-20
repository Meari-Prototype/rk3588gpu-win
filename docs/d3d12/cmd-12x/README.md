---
id: D12-X12
title: 12_x 命令与状态扩展
paths: []
---
# 12_x 命令与状态扩展

这组小模块是 12_x 才有的命令与状态扩展，按 D3D12 的层级位与选项位分别开关。增强屏障与渲染通道接口改命令记录与资源状态机。间接执行的状态参数、视图实例化、可编程采样位置与其它选项改命令与管线状态的记录方式。共用数据：对外报告哪一档 12_x 能力，由[加载与设备](../loading/README.md)的能力回答汇总。着色器模型报告来自[绑定层级 3 与着色器模型 6.x](../sm6/README.md)。增强屏障的布局映射与[纹理与格式](../textures/README.md)的布局共用。边界：功能等级 12_0 要求平铺资源层级 2；开发板的 Mali-G610 上平铺资源判定为层级 1（原始与结构化缓冲的带状态读无法翻译、PanVK 的 mip 尾起点早于层级 2 的打包起点），逐项判定因此停在 12_0 的 `tiled_tier2` 一项，见[层级 2 语义](../tiled/tier2/README.md)。命令列表本身的结构归[命令列表与计算命令](../commands/README.md)。

现状：增强屏障、渲染通道接口、间接执行的状态参数、视图实例化与其它 12_x 选项已实现。渲染通道接口报扩展特性 10 与 `RenderPassTier=1`，`RK_D3D12_RPASS=0` 时退回层级 0 由运行时转换；视图实例化在 PanVK 报视口号输出时报 `ViewInstancingTier=1`。间接执行的状态参数收全部 1.0 与 1.1 的参数，1088 报 `1_1`。可编程采样位置不实施：1006 固定回答 `ProgrammableSamplePositionsTier=0`，运行时不把按区域的解析与深度模板的最小、最大解析交给驱动。

## 下级模块

<!-- docs-tree:begin -->
- [增强屏障](enhanced-barriers/README.md)（`D12-X12-EBAR`）：全局、纹理、缓冲三组增强屏障；布局与 AFBC；与传统屏障共存。
- [渲染通道接口](render-pass-ddi/README.md)（`D12-X12-RPASS`）：显式加载、存储、解析与挂起恢复的渲染通道接口。
- [间接执行的状态参数](indirect-state/README.md)（`D12-X12-ISTAT`）：每条间接命令改根参数与顶点、索引缓冲（层级 1.0，所有设备都要支持）；层级 1.1 的递增常量。
- [视图实例化](view-instancing/README.md)（`D12-X12-VINST`）：视图实例掩码，层级 1。
- [可编程采样位置](sample-positions/README.md)（`D12-X12-SPOS`）：SetSamplePositions，层级 1。
- [其它 12_x 选项](options-12x/README.md)（`D12-X12-OPT`）：动态深度偏移、动态条带切断、正反面分开的模板参考值等能力位。
- [异步命令](async-commands/README.md)（`D12-X12-ASYNC`）：由增强屏障同步、可以并发执行的拷贝、清除与解析命令。
- [栅栏屏障](fence-barriers/README.md)（`D12-X12-FBAR`）：栅栏屏障第 1 级（D3D12_FENCE_BARRIERS_TIER_1）：屏障完成时写栅栏，等待同一次命令列表执行里先写的栅栏。第 2 级要原生栅栏与用户态直接提交，随它们等系统开放。
<!-- docs-tree:end -->
