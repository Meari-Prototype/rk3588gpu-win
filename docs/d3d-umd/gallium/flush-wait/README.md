---
id: D3D-GAL-FLUSH
title: Flush 与等待
paths:
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/drivers/panfrost/pan_job.c
  - mesa:src/gallium/drivers/panfrost/pan_fence.c
  - mesa:src/gallium/drivers/panfrost/pan_fence.h
  - mesa:src/gallium/drivers/panfrost/pan_context.h
  - mesa:src/gallium/drivers/panfrost/pan_wddm_sync.h
---
# Flush 与等待

本模块写 D3D 用户态驱动的 Flush、栅栏的取值与等待，以及供前端的上下文同步口。

## 职责

- Flush 只提交：前端 Flush 调 `pipe->flush` 后做一次设备丢失检查，检查里再冲一次批取快照、用超时 0 查，不阻塞；`panfrost_flush`（`pan_context.c`）交完全部批就返回，不等栅栏。
- 空批不建：Windows 下没有当前批就不新建批，只交已有的批（`pan_job.c` 的冲全部批）。
- 栅栏对象：提交成功时把上下文栅栏与点拷成快照（快照持句柄持有者的一个引用，可比重建/销毁后的上下文活得久）；点 0 表示从未提交（`pan_fence.c` 的 `panfrost_fence_create`）。信号量与按 NT 句柄导入的栅栏的句柄只属于那一份快照，最后一个引用放掉时关掉（`pan_fence_life.h`）。
- 栅栏等待：超时 0 只读值；相对时长先换成绝对时刻再等；无限超时原样传（`pan_fence.c` 的 `panfrost_fence_finish`）。
- 上下文等待：先看有没有未上报的提交失败（有就回 `-ENODEV`），否则等到上下文当前点；点 0 直接返回成功（`pan_context.c` 的 `panfrost_wait_context_fence`）。驱动自己等已经交到 GPU 的工作（重建的 init 批、拆上下文之前的在途批）时不看失败标记，只按栅栏读数等（`pan_fence_wait.h` 的 `pan_context_fence_waiter`）。
- 同步口：向前端提供三个操作：只读查询、上下文时间线屏障、等本上下文空闲（`pan_context.c` 的 `panfrost_wddm_context_sync`、`pan_wddm_sync.h`）。
- 提交栅栏：每个上下文一条自己的 monitored fence，不借 VM 时间线的点（`pan_csf.c` 的 `csf_wddm_submit_finish`）。BO 的空闲按每个上下文的读写点判（`pan_bo_sync.h`），也不用 VM 时间线。
- 排进 GPU 的等待与信号：上下文另持快照一个引用，到上下文栅栏推过排入点加一才放（`pan_fence_life.h` 的 `pan_fence_keep`，`pan_fence.c` 的 `panfrost_fence_keep_for_context`）。
- 跨进程同步：`fence_server_sync` 先交出本上下文未提交的批次再排 GPU 等待，排之前读到 TDR 饱和值时不排；`fence_server_signal` 先交出批次再排 GPU 信号，信号失败时由 CPU 等作业到点（上限 5 秒）再推栅栏，超时按组级失败处理（`pan_context.c` 的 `panfrost_fence_server_sync`、`panfrost_fence_server_signal`）。

## Flush 之后怎样等

| 要等的东西 | 用什么 |
|---|---|
| 某一次提交 | 在 Flush 时取栅栏，再按超时等它 |
| 本上下文当前点 | 上下文等待，不经过 `pipe_fence` |
| 运行时排在本上下文上的等待 | 同步口的屏障操作 |

- 超时 0 的等待只读栅栏值，不进内核（`panfrost_fence_finish`）。
- 等待到设备丢失（`-ENODEV`、TDR 饱和值）或快照带 `error` 时返回失败并记一行原因，同时把复位状态置上；调用方据此报错，不读回未写入的结果。
- 谁取栅栏、谁等：查询的 EVENT 见[查询](../../pipeline/queries/README.md)，交帧前的等见[flip 与合成交换链](../../present/flip-swapchain/README.md)，丢失查询见[设备丢失](../device-lost/README.md)，共享资源 CPU 访问前的屏障见[跨进程共享资源](../../resources/shared-resources/README.md)。

## D3D 运行时与系统的规则

监视栅栏由系统推进，复位时被信号到最大值，读到饱和值按设备丢失处理。提交只入队、Flush 只许上报设备移除这些系统规则见 [调度、提交与完成](../../../external/dxgkrnl/scheduling.md) 的 monitored fence 一节与 [TDR 与引擎复位](../../../external/dxgkrnl/tdr.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 提交的顺序、组、失败收账 | [panfrost Windows 后端](../panfrost-win/README.md) |
| 复位状态的置位、检查点与上报 | [设备丢失](../device-lost/README.md) |
| 栅栏原语、VM 时间线、BO 读写点 | [同步](../../../umd-common/kmod-win/sync/README.md) |
| 共享资源何时做屏障 | [跨进程共享资源](../../resources/shared-resources/README.md) |

## 代码位置

| 内容 | 位置 |
|---|---|
| Flush | `src/gallium/frontends/d3d10umd/Device.cpp`、`src/gallium/drivers/panfrost/pan_context.c` |
| 批的提交与冲全部批 | `src/gallium/drivers/panfrost/pan_job.c` |
| 栅栏的建、引用、等待、取值 | `src/gallium/drivers/panfrost/pan_fence.c`、`pan_fence.h` |
| 上下文等待与同步口 | `src/gallium/drivers/panfrost/pan_context.c`、`pan_context.h` |
| 同步口的对外声明 | `src/gallium/drivers/panfrost/pan_wddm_sync.h` |

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：Flush 为什么不等待、栅栏为什么是快照、超时 0 与设备丢失的处理、跨进程同步的等待与信号怎样排进上下文、上下文栅栏的等待与组故障后的重建、提交成功而信号失败时怎样记账、同步口的取舍。
- [reference.md](reference.md)：同步口的接口、返回码与日志行。
- [testing.md](testing.md)：等待判定的主机单测，组故障后的重建与销毁组的板上步骤，开发板上的验证记录。
