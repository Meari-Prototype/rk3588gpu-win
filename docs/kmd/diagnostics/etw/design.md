# ETW 事件与诊断报告的设计

本文件写内核驱动的 provider 与事件、`ControlEtwLogging` 的处理、启动失败的诊断数据，以及用户态驱动分配日志与本模块的交接。系统侧的规则见[诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据)与[D3D 运行时的分配日志](../../../external/d3d-runtime/README.md#用户态驱动的分配日志)。

## 概述

| 部分 | 在哪 | 做什么 |
|---|---|---|
| 内核驱动的 provider | `driver/etw.c`、`driver/etw.h` | TraceLogging provider，复位、故障、固件、抢占、分页、翻页、视频事件 |
| `ControlEtwLogging` | `driver/ddi_misc.c` | 记下状态，写一行日志，打一个事件 |
| 用户态驱动的分配日志 | mesa 的 kmod 层、panfrost、d3d10umd 前端 | 系统规定的 provider，三个事件加 rundown |
| 启动失败的诊断数据 | `driver/device.c`、`driver/ddi.c` | `DxgkDdiCollectDiagnosticInfo` 交日志环尾与两个字符串 |
| 诊断报告 | — | 不做 |

## KMD-DIAG-ETW-EVENT provider 与事件

### provider

- 用 TraceLogging：事件自带字段名，`tracerpt`、WPA 不用 manifest 就能解，开发板上不用注册任何东西 `[SDK: shared/TraceLoggingProvider.h]`。
- 名字 `RK3588Gpu.Kmd`，GUID `396706f7-045a-57af-ac75-04ce12ebcd0e`。GUID 按头文件推荐的算法由名字派生，WPR 可以按名字开 `[SDK: shared/TraceLoggingProvider.h]`。
- 内核态由 `EtwRegister`、`EtwWriteTransfer` 实现，都是 `ntoskrnl` 的导出，不加链接库 `[SDK: shared/TraceLoggingProvider.h]`。
- 在 `DriverEntry` 里、`DxgkInitialize` 之前注册；在 `RkgDxgkUnload` 与 `DriverEntry` 的失败出口注销。
- 注册失败只写一行 `W`，驱动仍然加载：事件是可选的，未注册的句柄上写事件是空操作。
- 事件元数据缺省放 `.rdata`；内核态要求它非分页，provider 句柄与存储也要放非分页段，头文件要求调用方自己保证 `[SDK: shared/TraceLoggingProvider.h]`。驱动的 `.rdata` 不在 `PAGE` 段里，是非分页的 `[推断]`。
- 只有 `driver/etw.c` 包含 `TraceLoggingProvider.h`：那个头文件按模块生成事件元数据与写函数，provider 句柄不能跨模块。其它 `.c` 只调 `etw.h` 的函数。

### 事件

关键字按用途分，高频事件单独一位，缺省采集不带它们。

| 事件 | 关键字 | 级别 | 字段 | 挂点 | IRQL |
|---|---|---|---|---|---|
| `ResetRequest` | `0x1` 复位 | 警告 | `Reason`、`Node`、`LastCompletedFenceId` | `RkgResetRequest` | ≤ DISPATCH |
| `ResetFromTimeout` | `0x1` | 警告 | `Stage`、`Begin`、`Status`、`ElapsedUs` | `RkgDxgkResetFromTimeout` | PASSIVE |
| `RestartFromTimeout` | `0x1` | 信息 | `Stage`、`Begin`、`Failed`、`Status`、`ElapsedUs` | `RkgDxgkRestartFromTimeout` | PASSIVE |
| `ResetEngine` | `0x1` | 警告 | `Node`、`Status` | `RkgDxgkResetEngine` | PASSIVE |
| `MmuFault` | `0x2` 故障 | 错误 | `As`、`FaultStatus`、`Exception`、`Access`、`Address`、`FaultExtra` | `GpuLogAsFaults` | DISPATCH（DPC） |
| `FirmwareHalt`、`FirmwareReload` | `0x4` 固件 | 信息 | `Status`、`McuStatus`、`ElapsedUs` | `GpuMcuHaltAndDisable`、`GpuFwReloadAndStart` | PASSIVE |
| `Preempt` | `0x8` 抢占 | 信息 | `FenceId`、`Result`、`Removed`、`LastCompletedFenceId` | 抢占的五处挂点 | ≤ DISPATCH |
| `PagingOp` | `0x10` 分页（高频） | 详细 | `Operation`、`Segment`、`Bytes`、`Fence`、`Status` | `RkgDxgkBuildPagingBuffer` | PASSIVE |
| `FlipDone` | `0x20` 翻页（高频） | 详细 | `Source`、`Targets`、`ScanPa`、`VsyncCount` | 垂直同步 DPC 里报翻页完成处 | DISPATCH |
| `DxgkDriverEvents` | `0x40` 控制 | 信息 | `Enable`、`Flags`、`Level` | `RkgDxgkControlEtwLogging` | PASSIVE |
| `VideoJobFailed` | `0x80` 视频 | 错误 | `Node`、`Fence`、`Reason`、`Vdec0` | `RkgVidJobDpc`（作业失败行） | DISPATCH（DPC） |
| `VideoEngineReset` | `0x80` | 信息 | `Node`、`Soft`、`Hard`、`Status0`、`Status1` | `vidRecoverRun`（复位完成行） | PASSIVE |
| `VideoMmuFault` | `0x80` | 错误 | `Group`、`Iova`、`Write`、`Status`、`Pid`、`Fence` | `RkgVidJobDpc`（视频页错误行） | DISPATCH（DPC） |

- 翻页事件不在 `SetVidPnSourceAddress` 里打：它可能在中断同步里以 DIRQL 运行，那里要短 `[网页: learn EtwWrite]`。
- ISR 里不打事件，放到 DPC。`EtwWrite` 可以在任何 IRQL 调，但 APC 以上数据必须非分页 `[网页: learn EtwWrite]`。
- 事件不带进程名、路径等字符串，只带数字。
- 三个视频事件（关键字 `0x80`）各自在视频模块对应日志行的同一位置、同一 IRQL 输出一次，事件是日志行的结构化副本，字段取值与日志行相同：`VideoJobFailed` 对应作业失败行、`VideoEngineReset` 对应复位完成行、`VideoMmuFault` 对应视频页错误行。用途、归属与逐字段说明见[视频诊断的设计](../../../video/platform/diagnostics/design.md)。字段由 `driver/etw.h` 的填写函数从日志行的同一组输入计算得出（`RkgEtwVidJobFailFill`、`RkgEtwVidEngineResetFill`、`RkgEtwVidMmuFaultFill`），主机单测覆盖正常输入与越界输入。

### `ControlEtwLogging` 的处理

1. 把 `Enable` 与 `Level` 存进全局变量（`InterlockedExchange`）。它按驱动调，没有适配器上下文。
2. 写一行 `I` 级日志：`ddi: ControlEtwLogging enable=%u flags=0x%x level=%u`。
3. 打 `DxgkDriverEvents` 事件。
4. 不做别的：自己的 provider 由 ETW 直接通知开关；这个回调只在 DxgKrnl 的 `DriverEvents` 翻转时来，频率很低。

### 与内核日志的分工

| 项 | 内核日志 | ETW 事件 |
|---|---|---|
| 何时有 | 一直有，写进文件与 `SavedLog` | 有会话开这个 provider 时才有 |
| 读者 | 回归脚本、`gpudiag`、排障 | WPA、GPUView，与 dxgkrnl 的事件放在同一条时间线上 |
| 内容 | 文本，含拒绝原因与上下文 | 数字字段，便于统计 |
| 高频路径 | 限频，多出来的只计数 | 不限频，靠关键字开关 |

同一件事（复位、故障）两边都写：日志行照旧，事件是它的结构化副本。回归判据仍以日志为准，事件只用于分析。

## KMD-DIAG-ETW-DIAG 启动失败的诊断数据

- 挂 `DxgkDdiCollectDiagnosticInfo`：槽位在 WDDM 2.6 段，不抬接口版本 `[SDK: km/dispmprt.h]`。系统在 `AddDevice`、`StartDevice` 失败后调它，再建带驱动数据块的 live dump；黑屏诊断（类型 3）也调。
- 找设备：结构里的 `hAdapter` 是 `AddDevice` 回的上下文；`AddDevice` 失败时为 NULL `[网页: learn DXGKARG_COLLECTDIAGNOSTICINFO]`。驱动把它当 `PGPU_DEVICE`，比较 `Dev->Pdo` 与入参 PDO 相等才使用；不解引用 PDO。
- `BucketingString`（64 字节）写 `RK3588GPU_START_STEP_<步骤>_<返回码>`，bit8 置位时多一段 `_TD`，没有命中注入点写 `STEP_UNKNOWN`，没有设备写 `RK3588GPU_START_NO_DEVICE`（`RkgDiagBucket`）。
- `DescriptionString`（128 字节）写驱动版本与一句说明。系统要求只用 `0x21`～`0x7E` 的字符，空格用下划线代替，例如 `rk3588gpu_<版本>:_start_failed_at_AFTER_L2_ON,_status_0xC000007B`；没有设备写 `rk3588gpu_<版本>:_no_device_(AddDevice_failed)`（`RkgDiagDescription`）。
- 失败步骤与返回码取自 `Dev->StartFailAt`、`Dev->StartFailHit` 与 `StartDevice` 的失败出口；失败出口把返回码记进文件静态变量 `g_RkgStartFailStatus`，`StartDevice` 入口先清这三项。
- 数据块写日志环尾，长度 `min(BufferSizeIn, 16 KiB)`，回填 `BufferSizeOut`。读环用 `GpuLogRead`，与 `CollectDbgInfo` 一样先读进非分页暂存区、放锁后再拷到 `pBuffer`。
- 暂存区优先用 `Dev->DbgInfoStage`，忙标志 `Eng->DbgInfoBusy` 与 `CollectDbgInfo` 共用；`StartDevice` 的失败出口会释放暂存区，因此为空时临时分配一块 16 KiB 非分页缓冲，用完就放。
- 高于 `PASSIVE` 时只写两个字符串，不读写数据块：数据块要能从分页缓冲拷出。
- 每次调用写一行 `I`：类型与写了多少字节，开发板上用这一行判它被调过。两个字符串只进 live dump，不写日志。live dump 是否落盘取决于系统策略。
- 只放日志原文与驱动写的数字、状态，不添加进程名以外的用户数据。类型 3（黑屏）按同样的内容回答：两个字符串与数据块都不随类型变。

### 诊断报告不做

诊断报告的两个 DDI（`QueryDiagnosticTypesSupport`、`ControlDiagnosticReporting`）只服务面板自刷新与同步锁，RK3588 的 HDMI 输出没有这两样。不挂时系统不调缺省桩，没有副作用；挂一个“报 0 种类型”的 Query 与不挂效果相同。以后接带面板自刷新的屏时再做，槽位在 WDDM 2.4 段，不用改接口版本。

## 用户态驱动的分配日志

D3D 用户态驱动按系统规定的 provider 报“资源 ↔ 内核分配”的映射，并支持 rundown。实现与逐项映射归 [D3D 用户态驱动](../../../d3d-umd/README.md)；本模块只留内核侧要核对的契约。

| 项 | 取值 | 依据 |
|---|---|---|
| provider | `Microsoft-Windows-D3DUmdLogging`，GUID `a688ee40-d8d9-4736-b6f9-6b74935ba3b1`，manifest 型 | `[SDK: um/umdetw.h；um/umdprovider.h]` |
| 事件 1 `MapAllocation` | opcode 1（Start）：建立映射 | `[SDK: um/umdetw.h]` |
| 事件 2 `RundownAllocation` | opcode 3（DC_Start）：rundown 时每个现存映射一条 | `[SDK: um/umdetw.h]` |
| 事件 3 `UnmapAllocation` | opcode 2（Stop）：解除映射，参数与事件 1 相同 | `[SDK: um/umdetw.h]` |
| 共用字段 | 版本 0、通道 `0x10`、级别 0、任务 1、关键字 `0x8000000000000001` | `[SDK: um/umdetw.h]` |
| 负载 | 40 字节紧排：`hD3DAllocation`、`hDxgAllocation`、`Offset`、`Size`、`Usage`（bit0 `Packed`、bit1 `Renamed`）、`Semantic` | `[SDK: um/umdprovider.h]` |

- 每个 BO 对应一个 WDDM 分配，句柄就是 `hDxgAllocation`，`Offset` 为 0、`Size` 为 BO 大小、不置 `Packed`。
- `Semantic` 的 0～5 是系统定义值（资源、DMA 缓冲、上传暂存、只下载暂存、上下文保存），5～`0xFFFF` 给驱动自定。
- 采集用 `tools\board\etw-capture.ps1`：开三个临时会话（两路 `logman -ets`、一路 `wpr -filemode`），不改系统设置。
- 解码用 `tools\etw-umd-decode.ps1`：`tracerpt -of XML` 取负载，按上表解，按（进程，属主，句柄）配对。
- 这个 provider 没有 manifest，`tracerpt` 把负载原样写在 `<BinaryEventData>` 节点里，解码脚本按节点名取。
- 分配日志不设注册表开关：ETW 会话就是开关；登记表必须一直维护，rundown 才能随时报全。

## 开销与开关

| 项 | provider 没开时 |
|---|---|
| 内核驱动的事件 | `TraceLoggingWrite` 先判 provider 的级别与关键字，不开就不求参数、不写 `[SDK: shared/TraceLoggingProvider.h]` |
| 分配日志的事件 | 判一个原子标志 |
| 分配日志的登记表 | 每次建、毁分配与改标签多一次加锁与链表操作；相比建分配本身的内核调用可以忽略 `[推断]` |

不另设注册表开关。ETW 会话本身就是开关。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 内核驱动用 TraceLogging | 自描述，开发板上不装 manifest；工具直接解 | WPP：要 TMF 文件；manifest：要 `mc` 并在开发板上 `wevtutil im` 改系统设置 | 代码 |
| provider GUID 由名字派生 | WPR 能按名字开；与 TraceLogging 的惯例一致 | 随机 GUID | `[SDK: shared/TraceLoggingProvider.h]` |
| `ControlEtwLogging` 只记状态 | 自己的 provider 有自己的开关；它按驱动调、频率低、没有上下文 | 用它开关驱动的事件 | 维护者决定 |
| 事件只带数字字段 | 结构化字段便于统计，WPA 直接可读；字符串会带出用户数据 | 事件里带进程名与路径 | 代码 |
| 高频事件（分页、翻页）单独给关键字与详细级别 | 缺省采集不带它们，避免会话被高频事件填满 | 与其余事件同一关键字 | 代码 |
| 诊断报告不做 | 没有可报的类型；不挂没有副作用 | 挂一个报 0 种类型的 Query | 维护者决定 |
| 不设注册表开关 | ETW 会话就是开关 | 加 `EtwEnable` 一类的参数 | 代码 |
| 两个字符串只进 live dump | 内核日志只留类型与字节数，拒绝原因与上下文靠 dump | 把两个字符串也写进内核日志 | 代码 |
