# ETW 事件与诊断报告：接口与事件参考

本文件列 GPU 内核驱动自己的 ETW provider 的对外接口：provider 标识、关键字、事件与字段、`ControlEtwLogging` 的日志行，以及启动失败时交给系统的诊断数据。做法与理由见 [design.md](design.md)，采集与判据见 [testing.md](testing.md)。

## provider

| 项 | 取值 |
|---|---|
| 名字 | `RK3588Gpu.Kmd` |
| GUID | `396706f7-045a-57af-ac75-04ce12ebcd0e` |
| 类型 | TraceLogging，事件自带字段名与类型 |
| 注册 | `DriverEntry` 里、`DxgkInitialize` 之前 |
| 注销 | `RkgDxgkUnload`；`DxgkInitialize` 失败时没有 Unload，在失败出口注销 |
| 注册失败 | 只写一行 `W` 日志，驱动仍然加载；未注册的句柄上写事件是空操作 |
| 开销 | provider 没开时先判级别与关键字，不求参数、不写 |
| 字段内容 | 只有数字，不含进程名、路径等字符串 |

- GUID 由名字派生：把名字转大写、按 UTF-16 大端取字节，前面拼 16 字节固定签名，算 SHA1，取前 16 字节，第 8 字节的高 4 位改成 5。算法与核对值见 `[SDK: shared/TraceLoggingProvider.h]`：`MyProvider` 得 `b3864c38-4273-58c5-545b-8b3608343471`，本 provider 得表里的 GUID。按名字开会话和按 GUID 开会话等价。
- 事件元数据随 `etw.c` 进 `.rdata`。驱动的 `.rdata` 不在 `PAGE` 段里，是非分页的 `[推断]`。

## 关键字

会话的关键字与本表按位相与，非 0 才写。高频事件单独一位，缺省采集不带它们。

| 位 | 名字 | 用在哪 |
|---|---|---|
| `0x1` | 复位 | `ResetRequest`、`ResetFromTimeout`、`RestartFromTimeout`、`ResetEngine` |
| `0x2` | 故障 | `MmuFault` |
| `0x4` | 固件 | `FirmwareHalt`、`FirmwareReload` |
| `0x8` | 抢占 | `Preempt` |
| `0x10` | 分页（高频） | `PagingOp` |
| `0x20` | 翻页（高频） | `FlipDone` |
| `0x40` | 控制 | `DxgkDriverEvents` |
| `0x80` | 视频 | `VideoJobFailed`、`VideoEngineReset`、`VideoMmuFault`，见[视频的诊断](../../../video/platform/diagnostics/design.md#三个-etw-事件) |
| `0xff` | 全部 | — |

## 事件

级别值同 ETW：2 错误、3 警告、4 信息、5 详细。分页与翻页完成是详细级，只在会话选到 5 时才写。

| 事件 | 关键字 | 级别 | 字段 | 挂点 | IRQL |
|---|---|---|---|---|---|
| `ResetRequest` | `0x1` | 3 | `Reason`、`Node`、`LastCompletedFenceId` | `RkgResetRequest` | ≤ DISPATCH |
| `ResetFromTimeout` | `0x1` | 3 | `Stage`、`Begin`、`Status`、`ElapsedUs` | `RkgDxgkResetFromTimeout` | PASSIVE |
| `RestartFromTimeout` | `0x1` | 4 | `Stage`、`Begin`、`Failed`、`Status`、`ElapsedUs` | `RkgDxgkRestartFromTimeout` | PASSIVE |
| `ResetEngine` | `0x1` | 3 | `Node`、`Status` | `RkgDxgkResetEngine` | PASSIVE |
| `MmuFault` | `0x2` | 2 | `As`、`FaultStatus`、`Exception`、`Access`、`Address`、`FaultExtra` | `GpuLogAsFaults` | DISPATCH（DPC） |
| `FirmwareHalt` | `0x4` | 4 | `Status`、`McuStatus`、`ElapsedUs` | `GpuMcuHaltAndDisable` | PASSIVE |
| `FirmwareReload` | `0x4` | 4 | `Status`、`McuStatus`、`ElapsedUs` | `GpuFwReloadAndStart` | PASSIVE |
| `Preempt` | `0x8` | 4 | `FenceId`、`Result`、`Removed`、`LastCompletedFenceId` | `RkgSchedPreemptRequest`、`RkgSchedPreemptTake`、`RkgRetireAdvanceLocked`、`RkgPreemptGenDropLog` | ≤ DISPATCH |
| `PagingOp` | `0x10` | 5 | `Operation`、`Segment`、`Bytes`、`Fence`、`Status` | `RkgDxgkBuildPagingBuffer` | PASSIVE |
| `FlipDone` | `0x20` | 5 | `Source`、`Targets`、`ScanPa`、`VsyncCount` | `RkgDispDpcReportSource` | DISPATCH（DPC） |
| `DxgkDriverEvents` | `0x40` | 4 | `Enable`、`Flags`、`Level` | `RkgDxgkControlEtwLogging` | PASSIVE |

### 复位四个

| 字段 | 含义 |
|---|---|
| `Reason` | 原因码，同 `RKGPU_RESET_*`：1 ping 超时、2 CSG ack 超时、3 清缓存超时、4 AS 超时、5 CS 不可恢复、6 MCU 页错误、7 手动、8 整卡 TDR、9 单引擎复位 |
| `Node` | 调度节点，恒 0：本驱动只有一个节点 |
| `LastCompletedFenceId` | 打这条时的最后完成 fence，与同一时刻的日志行一致 |
| `Stage` | 停在哪一步：1～4 是 `ResetFromTimeout` 的 ①～④，5～8 是 `RestartFromTimeout` 的 ⑤～⑧；0 是 `ResetFromTimeout` 刚进 DDI。`RestartFromTimeout` 开始时取前一次停在的步骤 |
| `Begin` | 1 = 进 DDI，0 = 出 DDI。每个 DDI 各两条 |
| `Failed` | 1 = 硬件步骤有一步失败，`RestartFromTimeout` 走 LOST 分支 |
| `Status` | DDI 返回码。两个 TDR DDI 目前恒成功（返回失败会蓝屏） |
| `ElapsedUs` | 从 `ResetFromTimeout` 开始的微秒数。`Begin` = 1 时为 0；没有 TDR 在运行的 `RestartFromTimeout` 也报 0 |

- `ResetRequest` 只在故障位与复位待处理位的 0→1 跳变上打一次，同一原因的反复请求直接丢弃，不计数、不再打。
- 已经有 TDR 在运行时又进来的 `ResetFromTimeout` 不打事件：那次的时间与阶段属于已经开始的复位，记进去会误导。
- `ResetEngine` 目前恒返回 `STATUS_UNSUCCESSFUL`（`0xC0000001`），即失败后交整卡复位。

### `MmuFault`

| 字段 | 含义 |
|---|---|
| `As` | 地址空间号，0 是 MCU，1～7 是用户进程 |
| `FaultStatus` | `AS_FAULTSTATUS` 的原值：bit7～bit0 异常码、bit9～bit8 访问类型、bit10 decoder 与 slave、bit31～bit16 source id |
| `Exception` | `FaultStatus` 的低 8 位 |
| `Access` | `FaultStatus` 的 bit9～bit8 |
| `Address` | `AS_FAULTADDRESS` 的原值 |
| `FaultExtra` | `AS_FAULTEXTRA` 的原值 |

- 只在 `FaultStatus` 非 0 时打。为 0 的那一类多半是 `IRQ_TEST` 写 `RAWSTAT` 触发的，不是页错误，只进日志。
- 在 DPC 里打，只做一次写事件，不分配、不拿可能睡眠的锁。

### `FirmwareHalt`、`FirmwareReload`

| 字段 | 含义 |
|---|---|
| `Status` | 这一步的返回码；成功是 `STATUS_SUCCESS`，失败是函数返回给调用者的失败码 |
| `McuStatus` | 停下之后的 `MCU_STATUS` 原值；重载在成功时取 `FW_START` 的输出 |
| `ElapsedUs` | 从函数入口到打事件的微秒数；`FirmwareHalt` 的包含超时时的 `GpuDumpState` |

- `FirmwareHalt` 挂在 `GpuMcuHaltAndDisable`，四条路径都打：`FW_STOP`、`FW_START` 的失败回退、引擎复位的前置停止、`GpuQuiesce` 的关机与睡眠。
- `FirmwareReload` 挂在 `GpuFwReloadAndStart`：状态不对、AS0 使能失败、`FW_START` 失败、成功四个出口各打一次；前两个出口的 `McuStatus` 填 0。
- 两个都在 PASSIVE 路径上，可以调 `GpuNowUs`。

### `Preempt`

| 字段 | 含义 |
|---|---|
| `FenceId` | 这次抢占请求的 `PreemptionFenceId` |
| `Result` | 走到哪一步：1 发起、2 取请求并摘掉未上环的项、3 取请求但没有可摘的项、4 中途抢占、5 报 `DMA_PREEMPTED`、6 被丢弃（抢占代数变了） |
| `Removed` | 随 `Result`：4 是发了挂起请求的组数，其余为 0（2、3 是保留的取值，驱动不再发） |
| `LastCompletedFenceId` | 同一时刻的最后完成 fence；`Result` = 5 时就是通知里的 `LastCompletedFenceId` |

- 一次抢占请求最多 5 条：发起、取请求或中途、报、丢弃这几种按实际路径出现，同一步只打一条。

### `PagingOp`

| 字段 | 含义 |
|---|---|
| `Operation` | `DXGK_OPERATION_*` 的数值：0 `TRANSFER`、1 `FILL`、2 `DISCARD_CONTENT`、8 `VIRTUAL_TRANSFER`、9 `VIRTUAL_FILL`、11 `UPDATE_PAGE_TABLE`、12 `FLUSH_TLB`、14 `COPY_PAGE_TABLE_ENTRIES`、15 `NOTIFY_RESIDENCY`、16 `SIGNAL_MONITORED_FENCE` `[SDK: shared/d3dkmddi.h]` |
| `Segment` | 目标段的 `SegmentId`（`TRANSFER`、`FILL` 取目标，`NOTIFY_RESIDENCY` 取物理地址的段），其余 0 |
| `Bytes` | 本操作搬的字节数；`UPDATE_PAGE_TABLE` 与 `COPY_PAGE_TABLE_ENTRIES` 是页表项数乘 8，`FLUSH_TLB` 是 `EndVirtualAddress - StartVirtualAddress` |
| `Fence` | 只有 `SIGNAL_MONITORED_FENCE` 有值，取 `MonitoredFenceValue`，其余 0 |
| `Status` | DDI 的返回码 |

- 挂点在 DDI 出口，一次 `BuildPagingBuffer` 一条，返回值已经定下。
- 高频：只写事件、不写日志；会话选 `0x10` 且级别 5 才有。

### `FlipDone`

- 字段：`Source` 源号、`Targets` 当次报的 `CRTC_VSYNC` 目标数、`ScanPa` 上报的扫描地址、`VsyncCount` 打这条时的 `RKG_DISP.Irq.VsyncCount`。
- 挂点在垂直同步 DPC 的 `RkgDispDpcReportSource`，一个源一次上报一条。两个口各调一次，双口时一轮两条；`Targets` 为 0 时不打。
- `VsyncCount` 只在量帧的口（第一个口）加一，第二个口取用的源可能不变；它能对上 `GetScanLine` 用的帧计数，不是每个源的独立计数。
- DPC 里只做一次写事件，不分配、不拿可能睡眠的锁。

### `DxgkDriverEvents`

- 三个字段就是 DDI 的三个入参。`Flags` 对接口版本不低于 `0x5008` 的驱动恒为 0。
- 只在 DxgKrnl 的 `DriverEvents`（`0x400`）由关变开、由开变关时各来一次。

## `ControlEtwLogging` 的日志行

- 日志：`ddi: ControlEtwLogging enable=%u flags=0x%x level=%u`，`I` 级（`RkgEtwControlLogging`）。
- 同一个 DDI 还把 `Enable` 与 `Level` 存进两个全局变量，不打别的东西。
- 驱动不设注册表开关：ETW 会话就是开关。

## 启动失败的诊断数据

系统在适配器启动失败后调这个 DDI，把驱动给的两个字符串与数据块放进带驱动数据的 live dump。字段与长度按 SDK 头文件 `[SDK: km/dispmprt.h]`。

| 项 | 取值 |
|---|---|
| DDI | `DxgkDdiCollectDiagnosticInfo`，WDDM 2.6 段 |
| 本体 | `RkgDxgkCollectDiagnosticInfo`，`driver/device.c` |
| 挂表 | `DRIVER_INITIALIZATION_DATA.DxgkDdiCollectDiagnosticInfo`，经 `RkgLogCollectDiagnosticInfo` 包装 |
| 何时调 | `AddDevice` 或 `StartDevice` 失败；黑屏诊断（类型 3） |
| 入参 | 物理设备对象（PDO）与 `DXGKARG_COLLECTDIAGNOSTICINFO` |
| 返回 | 恒 `STATUS_SUCCESS`；参数为空时返回 `STATUS_INVALID_PARAMETER` |
| IRQL | 头文件标 PASSIVE；高于 PASSIVE 时只写两个字符串，不读写数据块 |

### 按 PDO 找设备

- 结构里的 `hAdapter` 是 `AddDevice` 回的上下文；`AddDevice` 失败时为 NULL `[网页: learn DXGKARG_COLLECTDIAGNOSTICINFO]`。驱动把它当 `PGPU_DEVICE`，再比较 `Dev->Pdo` 与入参 PDO 相等才使用。
- 驱动不解引用 PDO：它由 dxgkrnl 创建，驱动的 `GPU_DEVICE` 里也没有 magic 之类的签名。PDO 是唯一能核对“这是自己的设备”的字段。
- `AddDevice` 失败时没有上下文（`hAdapter` 为 NULL），只写两个字符串，数据块长度回 0。
- 找到了设备时，失败步骤与返回码取自 `Dev->StartFailAt`、`Dev->StartFailHit` 与 `StartDevice` 的失败出口：失败出口把返回码记进文件静态变量 `g_RkgStartFailStatus`。

### `BucketingString`（64 字节）

| 条件 | 格式 | 例 |
|---|---|---|
| 有设备、命中注入点 | `RK3588GPU_START_STEP_<步骤>_<返回码>` | `RK3588GPU_START_STEP_AFTER_L2_ON_C000007B` |
| 有设备、bit8 也置位 | `RK3588GPU_START_STEP_<步骤>_TD_<返回码>` | `RK3588GPU_START_STEP_BEFORE_START_OK_TD_C0000483` |
| 有设备、没有命中注入点 | `RK3588GPU_START_STEP_UNKNOWN_<返回码>` | `RK3588GPU_START_STEP_UNKNOWN_C00000B5` |
| 没有设备 | `RK3588GPU_START_NO_DEVICE` | — |

- 返回码写 8 位大写十六进制，不带 `0x`。
- 步骤记号与 `Parameters\StartFailAt` 的注入点一一对应：

| 注入点 | 步骤记号 | `StartDevice` 的返回码 |
|---|---|---|
| 1 | `BEFORE_POWER_ON` | `0xC00000B5` |
| 2 | `AFTER_POWER_ON` | `0xC00000B5` |
| 3 | `AFTER_SOFT_RESET` | `0xC00000B5` |
| 4 | `AFTER_L2_ON` | `0xC000007B` |
| 5 | `AFTER_FW_LOAD` | `0xC00000B5` |
| 6 | `AFTER_FW_START` | `0xC0000483` |
| 7 | `AFTER_ENGINE_START` | `0xC0000483` |
| 8 | `BEFORE_START_OK` | `0xC0000483` |
| 9 | `BEFORE_RESOURCES` | `0xC0000182` |
| 10 | `AFTER_MMIO_MAP` | `0xC000009A` |

- 返回码是驱动实际返回给系统的值；上表是开发板上注入时的取值（`tools/board/startfail.ps1` 的期望值）。
- 表外的注入点（0、11、`0xFF`）写 `UNKNOWN`。bit8 只在 `StartFailHit` 为真时生效。

### `DescriptionString`（128 字节）

系统规定两个字符串只能含 `0x21`～`0x7E` 的字符，空格用下划线代替 `[网页: learn DXGKARG_COLLECTDIAGNOSTICINFO]`。

| 条件 | 格式 | 例 |
|---|---|---|
| 有设备 | `rk3588gpu_<版本>:_start_failed_at_<步骤>,_status_0x<返回码>`，bit8 时末尾加 `,_teardown_timeout` | `rk3588gpu_<版本>:_start_failed_at_AFTER_L2_ON,_status_0xC000007B` |
| 没有设备 | `rk3588gpu_<版本>:_no_device_(AddDevice_failed)` | — |

- 版本取 `GPU_DRIVER_VERSION`。为空时写 `?`。
- 两个字符串与诊断类型无关：类型 3（黑屏）与启动失败报同样的内容。

### 数据块

- 内容是日志环最后 `min(BufferSizeIn, 16 KiB)` 字节的原始文本，格式与 `CollectDbgInfo` 相同（`[秒.微秒] 级别 消息\n`）。
- 读环用 `GpuLogRead`：先读进非分页暂存区，放锁后再拷到 `pBuffer`。
- `BufferSizeOut` 回填实际写入的字节数；没有设备、没有缓冲或暂存区分配失败时回 0。
- 暂存区优先用 `Dev->DbgInfoStage`，与 `CollectDbgInfo` 共用忙标志 `Eng->DbgInfoBusy`：抢不到时跳过拷贝，不等待。
- `StartDevice` 的失败出口会释放 `DbgInfoStage`，而系统在失败返回之后才调本 DDI，因此暂存区为空时临时分配一块 16 KiB 非分页缓冲，用完就放。
- `BufferSizeIn` 大于 16 KiB 时只交 16 KiB，并写一行日志说明截断。
- 只放日志原文。日志里只有驱动写的数字、状态与进程号，不添加其他用户数据。

### 日志行

| 时机 | 级别 | 原文 |
|---|---|---|
| 正常写完 | `I` | `ddi: CollectDiagnosticInfo type %u: wrote %u bytes (buffer %u, ring tail %llu, dropped %llu)` |
| 没有设备 | `I` | `ddi: CollectDiagnosticInfo type %u: no device, wrote 0 bytes` |
| 没有数据块 | `I` | `ddi: CollectDiagnosticInfo type %u: no data block (pBuffer %p, BufferSizeIn %u), wrote 0 bytes` |
| 高于 PASSIVE | `I` | `ddi: CollectDiagnosticInfo type %u at irql %u: log not copied (paged pBuffer), wrote 0 bytes` |
| 分配暂存区失败 | `W` | `ddi: CollectDiagnosticInfo type %u: cannot allocate a %u-byte staging buffer, wrote 0 bytes` |
| 暂存区忙 | `I` | `ddi: CollectDiagnosticInfo type %u: staging buffer busy, wrote 0 bytes` |
| 长度截断 | `I` | `ddi: CollectDiagnosticInfo type %u: log tail truncated to %u of %u bytes (staging buffer limit)` |
| 参数为空 | `E` | `ddi: CollectDiagnosticInfo: pCollectDiagnosticInfo is NULL -> STATUS_INVALID_PARAMETER` |
| PDO 对不上 | `W` | `ddi: CollectDiagnosticInfo: hAdapter %p has Pdo %p, incoming PDO %p: not this adapter, strings only` |

- `type` 是 `DXGK_DIAGNOSTICINFO_TYPE` 的数值：1 `AddDevice`、2 `StartDevice`、3 黑屏。
- 内核日志只有类型与字节数。两个字符串只写进系统缓冲（live dump），驱动不把它们打进日志。
- 拒绝时写出对象、字段与取值：参数为空写 `pCollectDiagnosticInfo`，PDO 对不上写 `hAdapter`、`Pdo` 与入参 PDO。

## 开会话

按 GUID 开一个临时会话（`-ets`，不改系统设置），关键字 `0xff` 取全部，级别 5 取全部：

```
logman start rkkmd -p {396706f7-045a-57af-ac75-04ce12ebcd0e} 0xff 5 -o C:\rock5t\tmp\etw\kmd.etl -ets
logman stop rkkmd -ets
```

- 只要复位事件时关键字写 `0x1`。
- 只用名字开时写 `-p RK3588Gpu.Kmd`，其余参数相同。
- 转成文本用 `tracerpt kmd.etl -of CSV -o kmd.csv`，字段不依赖 manifest。
- 采集与判据见 [testing.md](testing.md)。
