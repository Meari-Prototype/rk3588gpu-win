# 上下文与任务组的接口

本文件列出 DDI 契约、私有数据、`ContextInfo` 回填、日志和计数。组状态与销毁流程见[设计](design.md)。

## DDI

| DDI | IRQL | 输入 | 输出 | 返回值 |
|---|---|---|---|---|
| `DxgkDdiCreateContext` | PASSIVE | `hDevice`、`NodeOrdinal`、`EngineAffinity`、`Flags`、私有数据 | `ContextInfo`、`hContext` | `STATUS_SUCCESS`、`INVALID_PARAMETER`、`NOT_SUPPORTED`、`DEVICE_NOT_READY`、`DEVICE_BUSY`、`INSUFFICIENT_RESOURCES`、`NO_MEMORY`、`ACCESS_DENIED`、`INVALID_DEVICE_STATE` |
| `DxgkDdiDestroyContext` | PASSIVE | `hContext` | — | `STATUS_SUCCESS`；句柄 magic 不对返回 `INVALID_PARAMETER` |

- `hContext` 入参是 dxgkrnl 的运行时句柄，出参被驱动改成自己的 `RKG_CONTEXT *`；dxgkrnl 之后原样传回 `[SDK: d3dkmddi.h:1585]`。
- `hDevice` 是 `CreateDevice` 返回的 `RKG_DEVICE *`。上下文经 `hKmdProcess` 找 `RKG_PROCESS`，再取 `RKG_VM`（`RkgDxgkCreateContext`）。
- `NodeOrdinal` 只支持 0；`EngineAffinity` 只记录，不参与调度。

`CreateContext` 的返回分支：

| 情况 | 返回 |
|---|---|
| `Flags.SystemProtectedContext` 为 1（受保护系统上下文） | `STATUS_NOT_SUPPORTED`（不要求视频保护区分页上下文） |
| 3.2 档：`Flags.TestContext` 为 1（内核态测试上下文；`DXGK_CREATECONTEXTFLAGS` 自接口 3.2 起才有这个位） | `STATUS_NOT_SUPPORTED`（没有声明 `KERNEL_MODE_TESTING`） |
| 3.0 档：`Flags.Value` 带 `0x20`（系统转来的用户态 `TestContext`；这一档的结构里该位属 `Reserved`，驱动不检查） | 不单独处理，按普通上下文继续往下判 |
| 引擎状态不是 `READY` / `RESETTING`（普通上下文） | `STATUS_DEVICE_NOT_READY` |
| 已有 64 个 WDDM 组 | `STATUS_DEVICE_BUSY` |
| 进程没有预留区或 GPU 内核驱动的叶表 | `STATUS_INSUFFICIENT_RESOURCES` |
| 要硬件队列，且硬件调度没生效 | `STATUS_NOT_SUPPORTED` |
| 私有数据缺失、magic 或版本不对、`Flags` 非 0、队列数越界 | `STATUS_INVALID_PARAMETER` |
| 组参数不合格（优先级、mask、环大小、队列数超 CS 槽） | `STATUS_INVALID_PARAMETER` |
| 组优先级为 REALTIME，或 HIGH 且没有特权 | `STATUS_ACCESS_DENIED` |
| CSIF 寄存器参数不可用（`cs_reg_count`、`unpreserved_cs_reg_count`、`scoreboard_slot_count`） | `STATUS_INVALID_DEVICE_STATE` |

## 上下文私有数据

`pPrivateDriverData` 指向 `RKG_CTX_PRIV`，长度至少 104 B。`Flags` 必须为 0；版本为 1；magic 为 `'XKGR'`。

| 字段 | 类型 | 含义 |
|---|---|---|
| `Magic` | `uint32` | `RKG_CTX_PRIV_MAGIC` |
| `Version` | `uint16` | 1 |
| `Flags` | `uint16` | 必须 0；系统上下文用 `CreateContext.Flags.SystemContext` 识别 |
| `GroupPriority` | `uint8` | 0 LOW、1 MEDIUM、2 HIGH；REALTIME 拒绝，HIGH 要特权或映像名命中 |
| `MaxCompute` / `MaxFragment` / `MaxTiler` | `uint8` | 每类最大核数，不得大于对应 mask 的置位数 |
| `QueueCount` | `uint8` | 1..8，且不超过本板 CS 槽数 |
| `ComputeMask` / `FragmentMask` / `TilerMask` | `uint64` | 必须是 `shader_present` / `tiler_present` 的子集 |
| `Queues[8]` | `RKG_CTX_QUEUE_PRIV` | 每项 8 B：`Priority`（0..15）、`Reserved[3]`、`RingSize`（4 KiB..64 KiB，2 的幂） |

私有数据的结构和大小由共享头里的静态断言钉住（`driver/rk3588gpu_wddm.h`）。

## ContextInfo 回填

| 字段 | 普通上下文 | 空（GDI）上下文 | 系统上下文 |
|---|---|---|---|
| `DmaBufferSize` | 64 KiB | 64 KiB | 64 KiB |
| `DmaBufferSegmentSet` | `0x1` | `0x1` | `0x1` |
| `DmaBufferPrivateDataSize` | 336（`sizeof(RKG_SUB_PRIV)`） | 336 | 64 KiB |
| `AllocationListSize` | 0 | 256（GDI 上下文要求） | 0 |
| `PatchLocationListSize` | 0 | 0 | 0 |
| `Caps.NoPatchingRequired` | 1 | 1 | 1 |
| `Caps.DriverManagesResidency` | 1 | 0 | 0 |
| `PagingCompanionNodeId` | 0 | 0 | 0 |

依据：三种上下文与视频上下文的公共部分由 `RkgContextPublish` 回填（`driver/ddi_ctx.c`），各类型只给 DMA 缓冲大小、私有数据大小、分配表长度与驻留一项。视频上下文的私有数据大小是 `sizeof(RKG_VID_SUB_PRIV)`，驻留为 0。

- 段集合的位号是"段号 − 1"。四种上下文都用光圈段 1 的位 `0x1`：`1u << (RKG_SEG_APERTURE - 1u)`（段号常量在 `driver/rk_seg.h`），三个常量各有一条 `C_ASSERT` 钉住。
- `VidMmInitDmaPool` 要求段集合指向带 Aperture 标志的段；本适配器只有光圈段带该标志，其他段都不是光圈段。系统上下文一旦建 DMA 池，指向非光圈段就不合格，所以系统上下文同样用 `0x1`。
- `Caps.Value` 为 `0x1` 表示只置 `NoPatchingRequired`；`0x3` 表示再置 `DriverManagesResidency`。

## 注册表开关

- 创建普通上下文时按映像名映射优先级，命中则把组优先级提到 HIGH（`RkgDxgkCreateContext`）；`PriorityProcesses` 开关见[槽位调度与优先级](../slot-scheduling/reference.md#注册表开关)。
- 本模块没有控制上下文数量或组数量的开关；64 是编译期常量（`driver/render.h` 的 `RKG_WDDM_GROUP_LIMIT`）。

## 日志

| 日志前缀 | 含义 |
|---|---|
| `ddi: create context` | 普通上下文建成，带组编号、flags、affinity、pid 和逐队列参数 |
| `ddi: context` | 普通上下文的进程、VM、根表和 `ContextInfo` 全值 |
| `ddi: create system context` | 系统上下文建成，带 `ContextInfo` 的 DMA 大小、段集合与私有数据大小 |
| `ddi: null context` | 空上下文建成，带设备 flags 和 `ContextInfo` |
| `ddi: destroy context` / `ddi: destroy null context` / `ddi: destroy video context` / `ddi: destroy system context` | 四种上下文的销毁（同一个函数 `RkgContextDestroy`），带设备、组编号、提交次数和调用来源 |
| `ddi: destroy device ... still open` | 设备销毁时还有上下文没关；四种上下文都由它代为销毁，剩余计数只记日志 |
| `sched: wddm group ... built` | 组簿记和内核缓冲建成，未绑槽 |
| `sched: wddm group ... rejected` | 组参数不合格（本模块的参数检查） |
| `sched: wddm group ... kernel objects failed` | 内核缓冲分配失败 |
| `sched: wddm group ... destroyed` | 组销毁，带原槽号、状态和是否留在槽里 |
| `sched: group ... killed` | 组终止后处理完成 |
| `sched: pre-reset group ...` | TDR 复位前收组，标 `culprit` 或 `innocent` |
| `sched counts` | 周期汇总；`ctx A/B rej C` 是建/毁/拒 |

绑槽与换出的日志（`bound`、`has work but cannot bind yet`、`bind deferred`、`bind/start failed`）和 `bind` / `wait` / `fail` 三个计数见[槽位调度与优先级](../slot-scheduling/reference.md)。

## 计数器

`RKG_WSTAT` 只进日志，不改 `0xE01` 的布局。

| 字段 | 含义 |
|---|---|
| `CtxCreated` / `CtxDestroyed` / `CtxRejected` | 普通上下文建成 / 销毁 / 被拒 |
| `NullCtxCreated` / `NullCtxDestroyed` / `NullCtxSubmits` | 空上下文的建、毁和其上提交 |
| `SubmitDead` | 组已不能收作业时被取消的提交 |

与槽位相关的 `stop_offslot`、`prio_map` 等计数见[槽位调度与优先级](../slot-scheduling/reference.md#计数器)。
