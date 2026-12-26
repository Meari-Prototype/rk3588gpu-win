---
id: KMD-HWS-LOG
title: 调度日志
paths:
  - driver/hwq.c
  - driver/hwq.h
  - driver/hwq_calc.c
  - driver/group.c
  - driver/render.h
  - driver/ddi.c
  - driver/ddi_ctx.c
  - test/hosttest_core.c
---
# 调度日志

本模块实现 `SetSchedulingLogBuffer`。驱动记录系统提供的环形缓冲，在任务组状态变化时写一条带 GPU 时间戳的上下文状态条目；写到系统指定的索引时上报 `DXGK_INTERRUPT_SCHEDULING_LOG_INTERRUPT` `[SDK: shared/d3dkmddi.h:5345-5430、1141-1147]`。

## 职责

- 在 `PASSIVE` 接收并记录系统传入的内核 CPU 映射、GPU VA、条目数与中断索引。
- 系统解除缓冲时丢掉记录，此后不再写这块内存；停设备时同样清一次，防止拆除路径写已释放的缓冲。
- 在组上槽、离槽、空闲与就绪时写状态条目。同一状态不重复写。
- 用 `RkgEngineReadTimestamp` 读 `GPU_TIMESTAMP` 作为条目时间戳（`driver/engine.c`）。
- 条目格式、入参判定与环形游标放在纯函数里，主机单测与内核编同一份（`driver/hwq_calc.c`）。
- `SetSchedulingLogBuffer` 的次数进 `stop device: ddi counts`。开关为 0 或 2 时 DDI 槽位保持 NULL；不设缓冲时原调度行为不变。

## 缓冲与入参

`DXGKARG_SETSCHEDULINGLOGBUFFER` 给出一块内核可写的缓冲。驱动不分配、不映射这块内存；GPU VA 只记录，条目由 CPU 写入。

| 字段 | 本驱动的规则 |
|---|---|
| `NodeOrdinal`、`EngineOrdinal` | 只接受 0、0。其它值拒绝，回 `STATUS_NOT_IMPLEMENTED` |
| `NumberOfEntries` | 必须大于 0，除非这一次是解除（与 CPU 指针一起为空） |
| `LogBufferCpuVa` | 必须非空且 8 字节对齐。原子头要求这个对齐。解除时为空 |
| `LogBufferGpuVa` | 原样记录，不参与 CPU 写地址的计算 |
| `InterruptEntry` | 必须在 `0` 到 `NumberOfEntries - 1` 之间 |

判定顺序是节点与引擎、解除、条目数、CPU 指针、指针对齐、中断索引。每种拒绝原因第一次写设备、全部字段与取值，之后只计数，每 64 次写一行。拒绝统一回 `STATUS_NOT_IMPLEMENTED`：dxgkrnl 的包装函数只认可 `STATUS_SUCCESS`、`STATUS_NOT_IMPLEMENTED` 与 `STATUS_NO_MEMORY`，其余返回值另记一条 triage 事件。

设置新缓冲时，驱动在 `SchedLock` 下复位原子头、写入条目数并清头部保留字段，同时复位所有组的日志去重状态。

## 解除

系统在适配器拆除时调一次本 DDI 解除缓冲：`NumberOfEntries` 为 0、`LogBufferCpuVa` 为 NULL、`LogBufferGpuVa` 为 0、`InterruptEntry` 为 0，不看返回值，返回后随即释放缓冲 [dxgkrnl 与 dxgmms2 › 调度日志缓冲](../../../external/dxgkrnl/scheduling.md#调度日志缓冲)。这一步早于 `DxgkDdiStopDevice`。

| 情形 | 驱动 |
|---|---|
| 条目数为 0 且 CPU 指针为空 | 在 `SchedLock` 下清掉引擎上的缓冲、GPU VA、条目数与中断索引，把各组的日志去重状态复位成 `NONE`，写一行解除日志，回 `STATUS_SUCCESS` |
| 条目数为 0 而 CPU 指针非空 | 按入参错误拒绝，保留原来的记录：系统解除时两个字段一起为空 |
| 停设备时指针仍在 | `DxgkDdiStopDevice` 在拆除之前同样清一次，并写一行说明系统没有先解除。原因：拆除路径上的组解绑仍会写条目，不放开就写到系统已释放的内存上 |

`D3` → `D0` 与整卡复位不解除、也不重设缓冲，所以在引擎停止（`RkgEngineStopLocked`）与电源路径上不清指针：清掉之后系统不会再给一次，条目就再也写不了。

## 条目与环形索引

头部 32 字节，每条上下文状态变化条目也是 32 字节。内核用 `C_ASSERT` 核对镜像结构与 SDK 结构的大小和字段偏移。

| 条目字段 | 字节偏移 | 内容 |
|---|---:|---|
| `GpuTimeStamp` | 0 | GPU 计数器的 64 位值 |
| `OperationType` | 8 | 恒为 `CONTEXT_STATE_CHANGE`（0） |
| `ReservedOperationTypeBits` | 12 | 恒为 0 |
| `Context` | 16 | 回给系统的驱动上下文句柄（SDK 的 `ContextStateChange.hKmdContext`） |
| `NewContextState` | 24 | 下表的状态值 0～3 |
| `Reserved` | 28 | 恒为 0 |

原子头 `AtomicWraparoundAndEntryIndex` 的低 32 位是 `FirstFreeEntryIndex`，高 32 位是 `WraparoundCount` `[SDK: shared/d3dkmddi.h:5364-5379]`。当前低 32 位指定本次写入的条目；写完后索引加一，到末尾时索引回 0、回绕计数加一，两个 32 位字段都自然回绕。

写者先填完整条目，执行内存屏障，再原子发布下一游标。系统看到新游标时，对应条目已经完整。

## 组状态映射

SDK 只定义状态名称与数值，没有进一步注释。下面的映射是本驱动的选择 `[SDK: shared/d3dkmddi.h:5350-5356][推断]`。

| 状态 | 值 | 写入时机 |
|---|---:|---|
| `IDLE` | 0 | 在槽组的待发与未完成作业都退完；离槽组没有工作；组终止后离槽 |
| `RUNNING` | 1 | CSG `START` 或 `RESUME` 成功；在槽空闲组又有工作 |
| `READY` | 2 | 离槽组有工作且允许参与绑槽扫描，包括因槽、地址空间或根表未就绪而等待 |
| `READY_STANDBY` | 3 | 组离槽时仍有待发作业或冻结的未完成作业 |

为及时写出 `IDLE`，事件处理在没有待发作业时先收一次完成。这个额外扫描只在系统已经设置日志缓冲时执行，缺省路径不变。

普通上下文使用 `CreateContext` 回的 `RKG_CONTEXT`，硬件上下文使用 `CreateHwContext` 回的 `RKG_HWCTX`。条目使用回给系统的驱动句柄，不使用系统另行传入的运行时句柄。

## 锁、时间戳与中断

- 缓冲替换与全部条目写入都在 `SchedLock` 下，因此同一时刻只有一个写者。
- 时间戳读取沿用 `CalibrateGpuClock` 的 `HwRundown` 保护。读取失败时仍写条目，时间戳置 0；第一次与每 64 次写原因与状态码。
- 当前索引等于 `InterruptEntry` 时，载荷只填节点 0、引擎 0。上报经 `RkgNotifyInterrupt` 的同步例程，再调 `DxgkCbNotifyInterrupt` 与 `DxgkCbQueueDpc`；不在 DPC 中直接调用。
- 头部条目数被改动、或 `FirstFreeEntryIndex` 越界时，不越界写入。日志写出组、上下文、头部字段与原因，并按原因限频。

## 日志与计数

| 日志或计数 | 含义 |
|---|---|
| `hwq: scheduling log buffer set on adapter …` | 记录 CPU 与 GPU 地址、条目数与中断索引 |
| `hwq: scheduling log buffer released on adapter …` | 解除：记下原来的条目数、CPU 与 GPU 地址、中断索引（原来没有缓冲时写明） |
| `hwq: scheduling log buffer still bound at stop device …` | 停设备时指针仍在：写明系统没有先解除，已清掉 |
| `hwq: scheduling log entry #…` | 前 16 条、每 64 条及中断条目的组、状态、时间戳、索引与回绕计数 |
| `hwq: set scheduling log buffer … -> STATUS_NOT_IMPLEMENTED` | 入参拒绝原因与全部字段 |
| `hwq: scheduling log: … GPU timestamp read failed …` | 时间戳读取失败；该条的时间戳为 0 |
| `SetSchedulingLogBuffer` | `stop device: ddi counts` 的第 14 个硬件调度 DDI 计数槽 |
| `SchedLogWrites`、`SchedLogInterrupts` | 已发布条目数与成功上报的日志中断数，只供诊断 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/hwq.c` | DDI 入口、缓冲记录、条目发布与日志中断 |
| `driver/hwq.h` | SDK 镜像条目、原因值、纯函数与内核入口声明 |
| `driver/hwq_calc.c` | 入参判定、编码解码、环形游标与原因名 |
| `driver/group.c` | 上槽、离槽、空闲与就绪的状态变化点 |
| `driver/render.h` | 引擎的缓冲与计数、组的上下文句柄与去重状态 |
| `driver/ddi.c`、`driver/ddi_ctx.c` | 普通上下文的日志句柄（`ddi_ctx.c`）；`HwSch` 为 1 时挂 DDI（`ddi.c`） |
| `test/hosttest_core.c` | KMD-HWS-LOG 一节 |

## 测试

KMD-HWS-LOG 共 34 条，覆盖入参拒绝顺序、解除的入参形态、开发板实测的 2048 条与中断索引 1536、四种 SDK 状态的编码解码往返、保留字段、非法枚举、索引回绕与 DDI 计数名。SDK 没有"未定"或"未指定"的日志操作或状态枚举；测试输入 operation 0 与状态 0～3 的头文件原值，非法值另作防御性输入 `[SDK: shared/d3dkmddi.h:5345-5356]`。

```powershell
pwsh -NoProfile -File test\run-core.ps1
pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\hwq_calc.c
```

## 边界与未验证

| 项 | 归属或现状 |
|---|---|
| 组的绑槽、换出与完成规则 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md)；本模块只记录状态 |
| 硬件队列提交与进度栅栏 | [硬件队列提交与进度栅栏](../hwq-submit/README.md) |
| 系统调用本 DDI 的次数与缓冲大小 | 开发板实测：系统设一次缓冲，2048 条、中断索引 1536，CPU 与 GPU 地址都有值。条目写入与中断上报在已采集的日志里没有出现 |
| 系统解除缓冲 | 适配器拆除时系统以条目数 0、CPU 指针为空调本 DDI 解除，不看返回值，随即释放缓冲，这一步早于 `StopDevice`；D3 → D0 与整卡 TDR 不解除、不重设，见 [dxgkrnl 与 dxgmms2 › 调度日志缓冲](../../../external/dxgkrnl/scheduling.md#调度日志缓冲)。本驱动接受这一组入参并清掉记录，见“解除”一节；解除没有发生时，停设备在拆除之前清一次 |
| 系统如何解释 `READY_STANDBY` | 未确认；本驱动按"离槽但仍有工作"写入 `[推断]` |
| 开发板上 GPU 时间戳是否持续非零 | 未验证：读取失败会留带状态码的限流行 |

## 依赖

- 依赖：[槽位调度与优先级](../../scheduling/slot-scheduling/README.md)的组状态变化点与 `SchedLock`。
- 依赖：[引擎前端](../../lifecycle/driver-entry/README.md)的时间戳读取 `RkgEngineReadTimestamp`。
- 被依赖：无：日志条目只写给系统，驱动没有别的模块读它。

## 术语

| 术语 | 指代 |
|---|---|
| 调度日志 | 系统提供的环形缓冲，记录上下文状态变化 |
| 原子头 | 低 32 位条目索引与高 32 位回绕计数组成的 64 位头字段 |
| 日志中断 | 写到系统指定索引时上报的 `SCHEDULING_LOG_INTERRUPT` |
| 内核上下文句柄 | 驱动在创建上下文时回给系统的句柄，条目中的 `hKmdContext` |
