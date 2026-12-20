# 电源循环测试入口的设计

本文件写 Escape `0x813` 怎么把一次断电与上电串起来、两种模式各调哪些入口、先拒什么、冷模式下旧组的执行状态怎么记与怎么上报，以及这些做法的理由。接口与日志见 [reference.md](reference.md)。

- 文档号：`KMD-HIB-CYCLE`。

## 概述

入口是诊断类 Escape `0x813`，管理级加 Level 2，与 `0x810`～`0x812` 同一套权限。执行体是 `RkgPowerCycleTest`，它在一次调用里取 `CtlLock`、判参数、断电、停留、重启、回写结果。入口不自己写硬件步骤：断电与重启都调别的模块的入口。

一次循环固定三段：断电、按 `OffMs` 停留、重启。回参分别给三段用时（微秒）与挂起、终止的组数。

## KMD-HIB-CYCLE-ENTRY 入口与一次循环

### 触发条件

当用户态发诊断类 Escape `0x813`、`PowerCycleTest` 为 1，且 `HwState` 为 `FW_RUNNING`、引擎为 `READY` 时，入口执行一次循环。同一个原因连续被拒时只写第一行日志，之后只计数。

### 流程

调用者不持锁。执行体先按 2 s 上限取 `CtlLock`，之后全程持锁、PASSIVE 级。

1. 用纯函数判开关、`OffMs`、`Mode`、`HwState` 与引擎状态。不允许就直接返回，原因写日志，什么都不访问。
2. 在调度锁下数在槽组数，供回参计算挂起与终止数。
3. 断电：调与 `SetPowerState`（D3 睡眠）同一份编排 `GpuAdapterPowerDownLocked`，按 `PowerActionSleep` 选路，开关值按模式给（温模式 1、冷模式 0）。它先停选档线程取样、让 TDR 弃权、给视频单元下电。
   - 温模式进 `GpuPowerSuspendLocked`：挂起组、停 MCU、关 AS0、L2 下电、整卡断电，`HwState` 记 `OFF_KEPT`。
   - 冷模式进 `GpuTeardownLocked`：强停引擎（全部组终止）、`GpuQuiesce`、收回固件段与页表与池，`HwState` 回 `OFF`。这一次调用把入口标为可恢复冷路径，旧组带冷丢失标志。
4. 按 `OffMs` 停留。用 `KeDelayExecutionThread` 睡眠，不占 CPU；上限 500 ms，留在 TDR 的 2 s 以内。
5. 重启：调与 `SetPowerState`（D0）同一份编排 `GpuAdapterPowerUpLocked`。成功后它给视频单元上电、记实际频率、让选档线程继续。
   - 温模式进 `GpuWarmResumeLocked`：上电、软复位、L2 上电、重拷全部段、启动 MCU、恢复引擎。
   - 冷模式进 `GpuBringupLocked`，与 D0 冷路径相同，从主机侧镜像副本重装。
6. 回写三段用时、两个 `NTSTATUS`、两个失败步骤、两端的 `HwState`、模式与组数，写一行结束日志。
7. 放 `CtlLock`，再调显示恢复 `RkgDispAdapterPowerUpBody`（两种模式都调，判定与恢复与 D0 相同），`Hide` 传 FALSE：系统不知道发生过这次恢复，之后不会调 `SetVidPnSourceVisibility(TRUE)`，先把源置为不可见会让桌面一直黑屏。

### 两种模式

| 项 | 温模式（`Mode` 0） | 冷模式（`Mode` 1） |
|---|---|---|
| 断电 | `GpuPowerSuspendLocked` | `GpuTeardownLocked` |
| 组 | 能运行的挂起保留，其余终止 | 全部终止 |
| 固件段、AS0 页表、内存池 | 保留 | 收回，再在 bringup 里重装 |
| 重启 | `GpuWarmResumeLocked` | `GpuBringupLocked` |
| 重启后 `HwState` | `FW_RUNNING` | `FW_RUNNING`（bringup 成功） |
| 设备对象 | 不动 | 不动 |

- 温模式是默认的验证目标：它覆盖“断电期间提交只入队、恢复后组按 `RESUME` 绑回”这条路径。
- 冷模式用于对照：它的日志应与 D3、D0 冷路径相同（`engine: stop`、`sched: engine stop`、`quiesce`、`mem: pool reset`、`bringup`）。它不模拟系统移除设备；设备移除与重建由 `StopDevice`、`StartDevice` 负责。

### 拒绝的顺序

纯函数按固定顺序判，越靠前的原因优先写进日志。

| 顺序 | 条件 | 原因串 | 回参 `Result.Status` |
|---|---|---|---|
| 1 | `PowerCycleTest` 为 0 | `refused (PowerCycleTest 0)` | `STATUS_INVALID_DEVICE_STATE` |
| 2 | `OffMs` 超过 500 | `refused (OffMs out of range)` | `STATUS_INVALID_PARAMETER` |
| 3 | `Mode` 不是 0 或 1 | `refused (Mode not 0 or 1)` | `STATUS_INVALID_PARAMETER` |
| 4 | `HwState` 不是 `FW_RUNNING` | `refused (HwState not FW_RUNNING)` | `STATUS_INVALID_DEVICE_STATE` |
| 5 | 引擎不是 `READY` | `refused (engine not Ready)` | `STATUS_INVALID_DEVICE_STATE` |

- 开关在前：关着时不必看参数，日志只说开关。
- 状态只收 `HwState FW_RUNNING` 与引擎 `READY`：循环要从“GPU 正在运行”开始。复位中、已停、故障、已挂起都不接受；`OFF_KEPT` 说明上一次循环没有收尾，也不接受。
- 拒绝时 `Result.Step` 记 `RK3588GPU_PC_STEP_REFUSED`（1）。
- 取不到 `CtlLock`（有别的操作一直持锁）也拒绝，返回 `STATUS_DEVICE_BUSY`，`Result.Step` 同样是 1；这一种原因单独计数。

### 失败时怎么收尾

- 温断电失败：D3 编排写一行 `E`，当场退回冷拆除 `GpuTeardownLocked`（收回可能保留的内存并终止全部组）；随后的 D0 编排走冷 bringup。`Result.Step` 记 `RK3588GPU_PC_STEP_SUSPEND`（2），`SuspendStep` 与 `SuspendStatus` 保留失败那一步。
- 温重启失败：先 `GpuTeardownLocked`，再冷 bringup。`Result.Step` 记 `RK3588GPU_PC_STEP_RESUME`（3），`ResumeStep` 是温重启的失败步骤（`RKG_PS_WSTEP_*`），`ResumeStatus` 是最终冷 bringup 的结果。
- 冷模式的拆除或 bringup 失败：不再重试，原样返回状态码。`HwState` 是 `BROKEN` 时 bringup 只写日志、不访问寄存器。
- 冷拆除之后 `HwState` 既不是 `OFF` 也不是 `BROKEN` 时，按硬件错误返回：电源可能还开着，不能把“没断成电”报成成功。
- 失败路径上组都终止了，回参的 `GroupsSuspended` 为 0、`GroupsTerminated` 等于循环开始时的在槽组数。

### 并发与加锁

| 项 | 做法 |
|---|---|
| 锁 | 执行体持 `CtlLock`；引擎挂起内部取硬件门独占，再取调度锁 |
| 取锁上限 | 2 s，与两个查询 Escape 的取锁上限相同；超时返回 `STATUS_DEVICE_BUSY` |
| IRQL | 全程 PASSIVE：挂起等 ack、清缓存、下电、`KeDelayExecutionThread` 都要求 PASSIVE |
| 新增的 DIRQL 等待 | 无 |
| 提交 | 不受 `CtlLock` 影响。引擎已挂起时提交入待发队列，不就地推入；恢复后调度线程按 `RESUME` 绑回 |
| 停留上限 | 500 ms；连同挂起与重启的耗时留在 TDR 的 2 s 以内 |

## KMD-HIB-CYCLE-COLD 冷模式与冷丢失上报

### 触发条件

冷模式拆除会终止全部组并收回内存，旧上下文的执行状态随冷重装消失。驱动用冷丢失标志把这件事告诉用户态：旧组之后的提交不执行，按 fence 报一次故障。

### 冷丢失标志的判定

判据只看入口与组状态，是纯函数 `RkgPsColdLostMark`：

| 输入 | 结果 |
|---|---|
| 入口不是可恢复冷路径（温路径的单组终止、普通销毁、D3、关机、停机、移除设备、`ENGINE_CTL STOP`） | 不置 |
| 组已销毁 | 不置 |
| 组是复位后清表留下的 `DEAD` | 不置：上下文已随复位失效，系统已把 fence 当完成报出 |
| 其余 | 置 |

只有冷模式的分支与温模式的两条失败回退把入口标为冷路径，引擎强停把标志传到终止每个旧组的地方。

### 提交与上报顺序

- 旧组之后的普通提交、空包与重提交只登记退役项，不执行命令，提交仍返回 `STATUS_SUCCESS`。
- 上报走 `DXGK_INTERRUPT_DMA_PAGE_FAULTED`：`FaultedVirtualAddress` 为 0，`FaultErrorCode.IsDeviceSpecificCode` 为 1，厂商码为 `RKG_FAULT_CODE_COLD_CONTEXT_LOST`（值 1），不置复位标志，所属设备因此进入错误状态而硬件不再复位 `[SDK: shared/d3dkmdt.h:2337-2355]`。
- 一批退役项最多 8 项。顺序由纯函数 `RkgPsRetireReportPlan` 定：故障项（冷丢失与页错误）按 fence 顺序原位上报——它之前未上报的普通项先报一次完成（`DMA_COMPLETED`，取紧挨故障项之前的那个 fence），再报这个故障；最后报这一批最后一个 fence 的完成。这样每个 fence 的结果都按提交顺序到达用户态，故障不会落在比它大的完成之后。
- 上报在退役锁下做，冷停释放调度锁后立即推进退役表。
- 用户态因此看到旧上下文提交后 fence 饱和成 `UINT64_MAX` 或等待失败，恢复要靠新建设备与新的上下文 `[推断]`。
- 每一条冷丢失提交写一行日志，前 8 条是 `W` 级，之后是 `D` 级。

### 限制

`SubmitCommandVirtual` 在退役表项或作业分配失败时返回 `STATUS_NO_MEMORY`。该 DDI 只准返回 `STATUS_SUCCESS`，或对畸形数据返回 `STATUS_INVALID_PARAMETER` `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_submitcommandvirtual#return-value]`。这个返回码与约束不符，牵涉退役表的可恢复性；本模块按现状记录，不改这个返回值。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两种模式都调 `SetPowerState` 的 D3 与 D0 编排 | 视频单元、选档线程、TDR 弃权、温冷选路与失败回退只有一份，测试通过才能说明真实 D3/D0 的路径正确 | 测试入口另写一份编排 | 代码 |
| 冷模式按开关 0 选冷路径 | 与 `WarmPower` 为 0 时的系统 D3、D0 逐字相同，对照才有意义 | 只做温模式，冷模式返回不支持 | 代码 |
| 开关缺省 0 | 入口会在系统不知情时断 GPU 电，只能由人显式打开 | 缺省 1 | 维护者决定 |
| 上限 500 ms | 注入的断电时间要短于 TDR 的 2 s，避免调度器把它当成停止响应 | 不设上限 | 维护者决定 |
| 拒绝与参数校验放纯函数 | 主机单测能穷举开关、`OffMs`、`Mode` 与状态组合，不必上板 | 全写在执行体里 | 代码 |
| 失败后自动冷 bringup | 测试循环失败也要把设备留在可用状态，否则下一次循环无法开始 | 失败后保持断电或 `BROKEN` | 代码 |
| 不删除设备 | 这个入口只验证硬件与上下文跨断电；设备的移除与重建归 PnP | 模拟 `D3cold` 移除设备 | `[推断]` |
| 冷丢失标志只在可恢复冷路径置 | 温路径的组还有现场可恢复，PnP 停止与 D3 会让系统重建设备与上下文；只有冷模式在设备仍可用时丢了上下文 | 所有终止旧组的路径都置 | 代码 |
| 先报冷丢失故障、再报完成 | 同一批里故障项可能夹在普通完成之间，先报完成会让用户态先看到 fence 前进 | 按 fence 顺序混在一起报 | 代码 |
