---
id: D11-CS
title: 计算着色器
paths: []
---
# 计算着色器

计算着色器的三个小模块都已接通：着色器对象的建与删、计算阶段的四个绑定入口、派发与间接派发（含管线统计的 CS 调用数）。线程组上限见[线程组上限](group-limits/README.md)。11.0 新增段里与计算有关的入口已全部换成真实现（六个 `*SetShaderWithIfaces` 也已换成真实现，见[接口与动态链接](../sm5/interfaces/README.md)）；剩下的 24 个拒绝槽是外壳与域、延迟上下文与命令列表一类，见 [D3D11.1 接口 › 11.0 新增段的拒绝桩](../../d3d-umd/loading/d3d11-1/design.md#D3D-LOAD-D111-STUB%2011.0%20新增段的拒绝桩)。本中模块收计算着色器的三个小模块：着色器对象与绑定、调度与间接调度、线程组上限。这里写三者怎样配合、共用哪些事实、边界在哪里。

## 总体介绍

三个小模块按一次派发的顺序配合。先建出计算着色器并绑定它读的资源视图、采样器与常量缓冲，再由调度入口提供线程组数，最后按线程组上限核对派发参数。

1. [着色器对象与绑定](shader-binding/README.md)（`D11-CS-BIND`）：建删计算着色器，绑定 SRV、采样器与常量缓冲。
2. [调度与间接调度](dispatch/README.md)（`D11-CS-DISP`）：`Dispatch` 与 `DispatchIndirect`。
3. [线程组上限](group-limits/README.md)（`D11-CS-LIMIT`）：每组线程数、每维上限与寄存器约束。

### 共用的事实

| 事实 | 内容 | 依据 |
|---|---|---|
| 入口的位置 | 计算着色器的入口只在 D3D11.0 的函数表里；D3D10.1 的表里没有这些入口 | `[SDK: um/d3d10umddi.h:2386、:2367-2372、:2540-2552]`、`[SDK: um/d3d10umddi.h:1855-1980]` |
| 当前报告的等级 | 缺省报告 11_1，关闭开关可压到 11_0 或 10_1，档位与开关见[功能等级上报](../feature-level/reporting/README.md) | — |
| 等级位的编码 | 11_0 的级别值是 2，`Caps` 按 `1 << 级别` 编码 | `[SDK: um/d3d10umddi.h:7297、:7315]` |
| 状态刷新 | 运行时回调表里计算有 5 项；本驱动一项都不调，每个设状态入口立即绑给 pipe（与 VS / PS 相同），理由见[着色器对象与绑定 › 状态刷新回调](shader-binding/README.md#状态刷新回调) | `[SDK: um/d3d10umddi.h:6867-6871]` |
| `um/` 指哪里 | 依据里的 `um/` 指 `if_re/packages/Microsoft.Windows.WDK.ARM64.10.0.26100.6584/c/Include/10.0.26100.0/um/`；本机的 WDK 安装目录里没有这个头文件 | — |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 报告哪几档功能等级、建设备时收哪张表 | [设备创建与功能等级](../../d3d-umd/loading/device-creation/README.md) |
| 着色器字节码的解析与到 NIR 的翻译 | [着色器模型 4](../../d3d-umd/shader-translation/sm4/README.md) |
| 可读写资源的视图、槽位与格式位 | [可读写资源](../uav/README.md) |
| 提交、栅栏与 Flush | [panfrost Windows 后端](../../d3d-umd/gallium/panfrost-win/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [着色器对象与绑定](shader-binding/README.md)（`D11-CS-BIND`）：计算着色器的建删，以及它的 SRV、采样器、常量缓冲绑定。
- [调度与间接调度](dispatch/README.md)（`D11-CS-DISP`）：Dispatch 与 DispatchIndirect；0 组不派发；管线统计的调用数。
- [线程组上限](group-limits/README.md)（`D11-CS-LIMIT`）：每组线程按硬件上限报 1024，以及每维上限与寄存器约束。
<!-- docs-tree:end -->
