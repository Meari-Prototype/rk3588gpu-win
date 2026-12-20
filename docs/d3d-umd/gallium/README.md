---
id: D3D-GAL
title: Gallium 后端与同步
paths: []
---
# Gallium 后端与同步

三个小模块叠在同一套底座上：[panfrost Windows 后端](panfrost-win/README.md)（D3D-GAL-PANF）把 panfrost 接到 kmod 的 Windows 后端，[Flush 与等待](flush-wait/README.md)（D3D-GAL-FLUSH）定提交与等待的语义，[设备丢失](device-lost/README.md)（D3D-GAL-LOST）管出错以后的报告。这里写一次绘制从 D3D 调用到提交给内核驱动的全过程。

## 一次绘制从 D3D 调用到提交给内核驱动

1. 运行时调绘制 DDI。d3d10umd 先把脏状态绑定，再调 gallium 的绘制入口（`Draw.cpp` 的绘制入口）。
2. panfrost 把绘制记进当前批。批槽用满、换渲染目标或资源读写冲突时，先交旧批再开新批（`pan_job.c` 的批切换判定）。这是上游 panfrost 的做法。
3. 冲批时逐批提交：应用调 Flush，或 `Present` 里的冲批（`pan_job.c` 的冲全部批、`pan_context.c` 的 `panfrost_flush`）。
4. 每批一次提交，顺序是：取 VM 栅栏快照 → GPU 侧等 → 提交 → GPU 侧信号 → 记点（`pan_csf.c` 的 `csf_submit_batch`）。见 [panfrost Windows 后端 › 一次提交的顺序](panfrost-win/README.md#一次提交的顺序)。
5. 提交经 kmod 的 Windows 后端进 D3DKMT，到内核驱动。见 [任务提交](../../umd-common/kmod-win/submission/README.md)。
6. Flush 只提交、不等待。要等完成时另取栅栏，按超时等。见 [Flush 与等待](flush-wait/README.md)。
7. 提交失败查组状态，等待遇到复位查复位状态；各入口的检查点向运行时报告一次设备移除。见 [设备丢失](device-lost/README.md)。

## 三个小模块共用什么

| 共用 | 说明 | 写在哪 |
|---|---|---|
| 一个上下文一个组 | 组就是一个 WDDM 上下文，提交与栅栏都挂在它上面 | [panfrost Windows 后端](panfrost-win/README.md) |
| `pipe_fence` 是快照 | 上下文栅栏与点的快照，不持有句柄；点 0 表示从未提交 | [Flush 与等待 › 职责](flush-wait/README.md#职责) |
| 同步口 | 供前端的三个操作：只读查询、上下文时间线屏障、等本上下文空闲 | [Flush 与等待 › 职责](flush-wait/README.md#职责) |
| 丢失后早退 | 上下文已丢失时建批、打包、发绘制状态、提交都早退 | [设备丢失 › 丢失之后](device-lost/README.md#丢失之后) |

状态绑定与绘制入口本身归[管线与绘制](../pipeline/README.md)，几何着色器与流输出的派发归[几何着色器与流输出](../gs-so/README.md)；kmod 一侧的设备、显存与同步见 [kmod Windows 后端](../../umd-common/kmod-win/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [panfrost Windows 后端](panfrost-win/README.md)（`D3D-GAL-PANF`）：panfrost 经 kmod 提交任务，用监视栅栏实现栅栏。
- [Flush 与等待](flush-wait/README.md)（`D3D-GAL-FLUSH`）：Flush 只提交、不等待；按栅栏等待 GPU 完成。
- [设备丢失](device-lost/README.md)（`D3D-GAL-LOST`）：GPU 复位、重启设备或原地升级后，向运行时报告一次设备移除；设备移除后 CPU 等待按 100 ms 分段复查，不会一直等待。
<!-- docs-tree:end -->
