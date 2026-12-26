---
id: KMD-HWS
title: 硬件调度
paths: []
---
# 硬件调度

本模块按 Windows 的硬件队列与硬件调度（HAGS）工作：系统把上下文与硬件队列建在驱动上，提交经硬件队列进来，再由本驱动的调度线程与 CSF 固件决定执行顺序。六个下级模块已有代码，原生栅栏与用户态直接提交两个下级模块只有占位文档；本文只写它们之间的配合、与[调度与提交](../scheduling/README.md)的分工和共用的规则，模块内部的细节见各自文档。

## 硬件调度生效时的路径

开关 `HwSch` 为 1 且系统允许时，引擎的 `HwSchActive` 为 1（`driver/device.c` 的 `GpuHwSchHandshake`）。此后系统按下面的顺序使用本模块。

| 序 | 系统调用 | 驱动做什么 | 归哪个小模块 |
|---|---|---|---|
| 1 | `CreateContext`，标志含 `HwQueueSupported` | 普通上下文接受这个标志，上下文因此可以在自己的任务组上挂硬件队列；系统上下文与 GDI 空上下文只建簿记 | [硬件上下文与硬件队列](hw-queues/README.md) |
| 2 | `CreateHwContext` | 有进程预留时建一个 WDDM 任务组；没有预留时只建簿记 | [硬件上下文与硬件队列](hw-queues/README.md) |
| 3 | `CreateHwQueue` | 有组的归属取组里下一个 CS 队列号；系统与 GDI 上下文建无组队列，同时记下进度栅栏 | [硬件上下文与硬件队列](hw-queues/README.md) |
| 4 | `SubmitCommandToHwQueue` | 有组的队列把作业挂进待发表，由调度线程照现有路径写环、写队列门铃寄存器；无组队列由 CPU 执行私有命令表或一条 blt/fill 记录 | [硬件队列提交与进度栅栏](hwq-submit/README.md) |
| 5 | 作业退完 | 把 64 位进度值按序写进系统提供的栅栏内存，再报 `DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED` | [硬件队列提交与进度栅栏](hwq-submit/README.md) |
| 6 | `SignalMonitoredFence` | 在私有命令表末尾追加一条写栅栏记录并登记，提交线程执行到这条时按登记的地址与值写 | [硬件队列提交与进度栅栏](hwq-submit/README.md) |
| 7 | `SetupPriorityBands`、`SetContextSchedulingProperties`、`NotifyFocusPresent` | 带、量子与宽限期换算成档位与时间片；焦点出现时让出一次 | [优先级带与调度属性](priority-bands/README.md) |
| 8 | `SuspendContext`、`ResumeContext`、`ResetHwEngine`、`ResumeHwEngine` | 让组离槽、排回绑定扫描；复位按引擎作废受影响的硬件上下文 | [上下文挂起恢复与引擎复位](suspend-reset/README.md) |
| 9 | `SetSchedulingLogBuffer` | 组状态变化时往系统的环形缓冲写一条带 GPU 时间戳的条目 | [调度日志](sched-log/README.md) |

## 与软件调度的分工

[调度与提交](../scheduling/README.md)写软件调度下的提交链，本目录写硬件队列专属的部分。两者共用同一套组、队列、锁和中断上报；共用部分只在这里写一句结论，细节链接过去。

| 内容 | 写在哪 |
|---|---|
| 上下文与任务组的创建、销毁，退役表与 `DMA_COMPLETED` 上报 | [上下文与任务组](../scheduling/contexts/README.md)、[完成上报与栅栏](../scheduling/fences/README.md) |
| 命令环、队列门铃寄存器、完成扫描、作业超时 | [命令环与门铃](../scheduling/rings/README.md) |
| CSG 槽位、换出、时间片轮转、固件优先级 | [槽位调度与优先级](../scheduling/slot-scheduling/README.md) |
| 抢占请求与中途抢占 | [抢占](../scheduling/preemption/README.md) |
| 硬件上下文映射成任务组、硬件队列占组里的 CS 号、无组队列 | 本目录的[硬件上下文与硬件队列](hw-queues/README.md) |
| 硬件队列的提交、无组队列的 CPU 执行、进度栅栏与三种中断 | 本目录的[硬件队列提交与进度栅栏](hwq-submit/README.md) |
| 优先级带到档位、时间片与焦点让出 | 本目录的[优先级带与调度属性](priority-bands/README.md) |
| 系统级挂起恢复、引擎复位与作废回调 | 本目录的[上下文挂起恢复与引擎复位](suspend-reset/README.md) |
| 调度日志缓冲与条目 | 本目录的[调度日志](sched-log/README.md) |

- 两条模型共用组的字段与 `SchedLock`，也共用 `RkgNotifyInterrupt` 这个中断出口（`driver/report.c`）。后者先经同步例程与 ISR 互斥，再调 `DxgkCbNotifyInterrupt` 与 `DxgkCbQueueDpc`，DPC 末尾调 `DxgkCbNotifyDpc`。
- 硬件队列的作业不进退役表：完成由进度栅栏表示，系统按栅栏值判完成。软件调度的作业仍由退役表按提交顺序报 `DMA_COMPLETED`（见[完成上报与栅栏](../scheduling/fences/README.md)）。
- 硬件调度生效时，软件调度的提交、绑槽与轮转路径仍然工作：节点 0 上带 `HwQueueSupported` 的上下文使用硬件队列的待发表，其余上下文与全部视频节点（节点 1 起，`GetNodeMetadata` 三个调度标志位恒为 0）继续经软件调度提交路径（`SubmitCommandVirtual`、`PreemptCommand`、`ResetEngine`）并照常按需上电（见[节点与上下文](../../video/engine/nodes/design.md)）。
- 引擎复位与 TDR 归[故障与恢复](../recovery/README.md)；硬件调度下只增加两件事：作废受影响的硬件上下文、恢复其余上下文的调度。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 组、槽位、环、退役表、抢占 | [调度与提交](../scheduling/README.md) |
| 引擎复位核心、TDR 与整卡重启 | [故障与恢复](../recovery/README.md) |
| 进程地址空间与内核缓冲 | [显存管理](../memory/README.md) |
| 适配器能力报告的其余类型 | [适配器能力报告](../lifecycle/adapter-caps/README.md) |
| 原生栅栏（第二阶段） | 本目录的[原生栅栏](native-fence/README.md)，没有代码 |
| 用户态直接提交（第三阶段） | 本目录的[用户态直接提交](user-submission/README.md)，没有代码 |

## 开关与挂表

- DDI 表在 `DriverEntry` 决定，改开关后要重载驱动。`HwSch` 为 1 时 `driver/ddi.c` 的 `DriverEntry` 挂下面 14 项：`CreateHwContext`、`DestroyHwContext`、`CreateHwQueue`、`DestroyHwQueue`、`SubmitCommandToHwQueue`、`SetupPriorityBands`、`NotifyFocusPresent`、`SetContextSchedulingProperties`、`SuspendContext`、`ResumeContext`、`ResetHwEngine`、`ResumeHwEngine`、`SignalMonitoredFence`、`SetSchedulingLogBuffer`，并写一行 `ddi: hardware scheduling DDIs hooked (HwSch=1: …)`。
- 开关没有、为 0、为 2 或取值非法时，这 14 个槽位保持 NULL，DDI 表、节点元数据与 `CreateContext` 的拒绝路径与没有这个开关时相同。
- 编译级别为 3.2 时另挂 `CollectDbgInfo2`，只用来读系统传入的引擎超时 TDR 载荷，见[上下文挂起恢复与引擎复位](suspend-reset/README.md)。
- 不挂的硬件调度 DDI 有 `DxgkDdiSwitchToHwContextList`、`DxgkDdiUpdateHwContextState`、`DxgkDdiBeginExclusiveAccess`、`DxgkDdiEndExclusiveAccess`、`DxgkDdiPresentToHwQueue`、`DxgkDdiValidateSubmitCommand`，以及原生栅栏一族的 `DxgkDdiCreateNativeFence` 等六项。槽位保持 NULL，系统按不支持处理。

## 依赖

- 依赖：CSF 固件的组、队列、同步对象与门铃寄存器接口。
- 依赖：显存管理的分配、页表与进程预留区；上下文与任务组；命令环与门铃。
- 依赖：[接口版本与特性握手](version-feature/README.md)报告的 WDDM 版本与 `HwSchActive`。
- 被依赖：`driver/ddi_ctx.c` 的 `RkgCreateUserContext`、`RkgCreateNullContext` 与两个销毁入口按本模块的判定接受或拆除硬件队列；`driver/submit.c` 的调度线程按本模块的待发表与进度栅栏推进；`kmtsmoke -hwqueue` 按本模块的私有数据格式建队列并提交。

## 下级模块

<!-- docs-tree:begin -->
- [接口版本与特性握手](version-feature/README.md)（`KMD-HWS-VER`）：接口升到 WDDM 2.7；开关 HwSch 缺省关；向系统声明硬件调度与节点能力。特性握手归接口版本升级一行。
- [硬件上下文与硬件队列](hw-queues/README.md)（`KMD-HWS-HWQ`）：硬件上下文与硬件队列的建毁，映射到任务组与 CS 队列。
- [硬件队列提交与进度栅栏](hwq-submit/README.md)（`KMD-HWS-SUB`）：提交入队；完成时写进度栅栏并报中断；页错误与超时的归属；内核提交的栅栏。
- [优先级带与调度属性](priority-bands/README.md)（`KMD-HWS-PRIO`）：优先级带、量子与宽限期映射到固件优先级与时间片；焦点让出。
- [上下文挂起恢复与引擎复位](suspend-reset/README.md)（`KMD-HWS-SUSP`）：SuspendContext、ResumeContext、ResetHwEngine、ResumeHwEngine。
- [调度日志](sched-log/README.md)（`KMD-HWS-LOG`）：SetSchedulingLogBuffer 与日志条目写入。
- [原生栅栏](native-fence/README.md)（`KMD-HWS-NFENC`）：第二阶段，WDDM 3.2 的原生栅栏。
- [用户态直接提交](user-submission/README.md)（`KMD-HWS-USUB`）：第三阶段：门铃建毁与断开重连，用户态写环。
<!-- docs-tree:end -->

> 注意：下级模块列表中的简介与本目录正文不一致时，以正文与各小模块文档为准。

## 已知硬件能力

- GPU 有 8 个 CSG 槽，在槽的组由固件按固件优先级调度（`driver/engine.c` 的 `RkgEngineStart`）。
- 每个组可以带多个 CS 队列，每个队列有自己的命令环与门铃号（`driver/group.c` 的 `RkgGroupAddHwQueue`）。
- 固件支持 CSG 的 START、SUSPEND、RESUME、TERMINATE，用于上下文换入换出（`driver/csffw.h`）。
- CSF 固件的接口是驱动写环、写请求、写 CSG 门铃寄存器、读 ack（`driver/group.c` 的 `RkgCsgStartLocked`）。
- 固件是否实现系统定义的硬件队列协议：没有查到证据，未确认。本模块的硬件队列协议是本驱动自己定的。
- 固件能否按 fence 自主切换上下文、是否需要驱动介入：未确认。
- 硬件是否支持原生栅栏：未确认。

## 系统要求

硬件队列与原生栅栏的系统要求见 [调度、提交与完成 › 硬件队列与原生栅栏](../../external/dxgkrnl/scheduling.md#硬件队列与原生栅栏)。本节只留本驱动的位置。

- 本驱动按编译级别报 WDDM 版本，缺省级别 30 报 3.0，达到硬件调度要求的 2.7 `[SDK: shared/d3dkmddi.h:2397-2402]`。要不要向系统声明支持硬件调度由开关 `HwSch` 决定：取值 1 且系统允许时节点报支持并挂硬件调度 DDI；取值 2 是一次性打开，驱动先把注册值写回 0，这一次加载按 1 处理；取值 3 只询问系统。
- 版本到了 2.7、但没有声明支持硬件调度的驱动，`CreateContext` 遇到 `Flags.HwQueueSupported` 返回 `STATUS_NOT_SUPPORTED`，空上下文同样返回这个状态（`driver/ddi_ctx.c` 的 `RkgCreateUserContext`、`RkgCreateNullContext`）。
- 开发板实测：接口 2.7 档下系统回答 `os allows 0`（三种设法都一样）；接口 30 与 32 档设 `HwSch` = 1 后系统回答 `os allows 1`，见[接口版本与特性握手](version-feature/README.md)的验证记录。

## 术语

| 术语 | 指代 |
|---|---|
| HAGS | Hardware Accelerated GPU Scheduling，Windows 的硬件加速 GPU 调度 |
| 硬件队列 | Windows 提交命令的目标对象，由 GPU 侧调度器取用 |
| 硬件上下文 | 硬件队列所属的上下文，本驱动映射成一个 WDDM 任务组 |
| 无组队列 | 系统上下文与 GDI 空上下文上的硬件队列：没有任务组、不占 CS 号，提交由 CPU 执行 |
| 进度栅栏 | 每个硬件队列一个监视栅栏，完成时驱动把 64 位进度值写进系统的内核映射 |
| 原生栅栏 | 由 GPU 或用户态直接推进的栅栏，不经内核的完成上报；本驱动没有实现 |
| CSF | Mali 的命令流前端固件接口 |
