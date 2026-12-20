---
id: KMD-LC
title: 设备生命周期
paths: []
---
# 设备生命周期

本中模块管一个适配器从驱动加载到设备移除的整条链：`DriverEntry` 登记函数表，PnP 送来设备时按顺序启动，停止与移除时反过来拆掉。向系统声明的接口版本贯穿全程。五个小模块各管一段，本文件只写段与段的交接：谁在什么条件下被调用、顺序为什么这样、失败落在哪一步。

## 从加载到能接受提交

`DriverEntry` 只填表，访问硬件的是 `StartDevice`。下表按系统的调用次序列出。

| 序 | 谁 | 做什么 | 归哪个小模块 |
|---|---|---|---|
| 1 | 系统 | 加载 `.sys`，调 `DriverEntry`：初始化日志、注册 ETW、读显示开关与三个特性开关、填表、交 `DxgkInitialize` | [驱动入口与 DDI 表](driver-entry/README.md)（`KMD-LC-ENTRY`） |
| 2 | dxgkrnl | 接管分发表，之后按表调各入口 | 同上 |
| 3 | PnP | 枚举到 `ACPI\RKCP3005` 后调 `AddDevice`：分配 `GPU_DEVICE`、初始化锁与事件、建引擎上下文。不访问硬件，不读参数 | [启动、停止与撤销](start-stop/README.md)（`KMD-LC-START`） |
| 4 | dxgkrnl | 问 `WDDMDEVICECAPS`。此时没有硬件，只用编译期常量答 | [适配器能力报告](adapter-caps/README.md)（`KMD-LC-CAPS`） |
| 5 | 驱动 | `StartDevice`：存回调表与句柄、解析资源、映射 PMU 与 CRU、定计时频率、读参数、建池与光圈段页表对象、建显示上下文 | [启动、停止与撤销](start-stop/README.md) |
| 6 | 驱动 | 持 `CtlLock` 走 bringup 六步，见下一节 | 硬件访问、固件与 MCU、调度与提交 |
| 7 | 驱动 | 置 `IrqConnected`、`Started`、`PowerState`，记实际频率，返回成功 | [启动、停止与撤销](start-stop/README.md)、[运行频率](../power/clock-rate/README.md) |
| 8 | 驱动包装层 | 本体成功后初始化并放行 VOP2 中断 | [显示输出](../../display/README.md) |
| 9 | dxgkrnl、VidMm | 依次查 `PHYSICALADAPTERCAPS`、`GPUMMUCAPS`、`PAGETABLELEVELDESC`、`GPUVERSION`、`QUERYSEGMENT4`，再建进程、设备、上下文 | [适配器能力报告](adapter-caps/README.md)、[显存管理](../memory/README.md) |
| 10 | dxgkrnl | 提交经 `SubmitCommandVirtual` 进入驱动 | [调度与提交](../scheduling/README.md) |

### bringup 的六步

`GpuBringupLocked`（`driver/device.c`）是唯一的启动序列。每一步先查 `HwState`，只在它的起点状态执行。

| 步 | 做什么 | 归哪个小模块 | `HwState` 变化 |
|---|---|---|---|
| 1 | 上电，并按选定频率写时钟 | [上电与时钟](../hw-access/power-clock/README.md) | `OFF` → `ON` |
| 2 | 软复位 | [复位与缓存维护](../hw-access/reset-cache/README.md) | 不变 |
| 3 | L2 上电 | 同上 | 不变 |
| 4 | 读固件文件、建 AS0、逐段映射 | [固件与 MCU](../firmware/README.md) | `ON` → `FW_LOADED` |
| 5 | 启动 MCU、校验控制区、全局初始化（含核心空闲参数） | 同上 | `FW_LOADED` → `FW_RUNNING` |
| 6 | 启动引擎、读 CSG/CS 接口、起调度线程与看门狗 | [调度与提交](../scheduling/README.md) | 引擎 `OFF` → `READY` |

- 同一份六步也被回到 D0 复用。区别是固件从内存副本装，不读文件。
- bringup 全程靠轮询：`IrqConnected` 到第 7 步才置，中断不参与启动。
- `HwState` 为 `BROKEN` 时 `GpuBringupLocked` 直接返回 `STATUS_DEVICE_HARDWARE_ERROR`，不访问寄存器。

### 能接受提交的条件

| 前提 | 谁置 |
|---|---|
| `Started` 为真 | `StartDevice` 成功路径置，`GpuReleaseHwLocked` 清 |
| 引擎状态为 `READY` | 引擎启动的最后一步置 |
| `HwState` 为 `FW_RUNNING` | 固件启动成功后置 |
| 依赖硬件的私有信息查询有应答 | `Started` 与引擎都在才答，否则返回 `STATUS_DEVICE_NOT_READY` |
| `PHYSICALADAPTERCAPS` 有适配器句柄 | 回填 `StartDevice` 存的句柄，没有就返回未就绪 |

## 停止与移除

拆的方向与上表相反：先停还在运行的软件，再按已到达的状态拆硬件，最后释放软件对象。

| 触发 | 顺序 |
|---|---|
| `StopDevice` 的包装 | 先关 VOP2 场同步中断，再进本体 |
| `StopDevice` 的本体 | 记 DDI 计数并输出计数行，`GpuShutdownTeardown(Release = TRUE)`，再释放 16 KiB 暂存区 |
| 拆除内部 | 让 TDR 弃权，最多等 `CtlLock` 5 s，强停引擎，按状态反序拆电，放主机侧固件副本，拆显示上下文，放光圈段映射，放池，解映射，清 `IrqCreated`、`IrqConnected`、`Started` |
| `RemoveDevice` | 让 TDR 弃权；还有映射、池或光圈段映射时先做一次拆除；放显示上下文、引擎上下文与残留设备簿记；落盘并关日志；放暂存区与设备上下文 |
| `Unload` | 记一行卸载日志，注销 ETW，落盘并关日志 |
| `ResetDevice` | 只记计数，不访问硬件 |

- 系统在 `StartDevice` 返回失败后不再调 `StopDevice`，直接发移除。因此撤销必须在 `StartDevice` 内做完，`RemoveDevice` 只做最后的处理。系统侧的动作见 [启动与停止 › 启动失败之后](start-stop/platform.md#启动失败之后)。

## 顺序上的约束

| 约束 | 为什么 |
|---|---|
| 显示开关在交表之前定 | 表交出后 dxgkrnl 按它分发，`StartDevice` 不再改表 |
| 反序拆，不判断这一步执行过没有 | 每步只在它的起点状态执行，按已到达的状态拆即可 |
| 显示上下文先于光圈段映射与解映射拆 | 显示侧还要读 VOP2 映射 |
| 引擎先停，再拆电 | 组、用户地址空间与调度线程都挂在引擎上下文上 |
| 停止、移除、D3 三个入口先让 TDR 弃权 | 复位留下的独占会让强停永久阻塞 |
| 启动、停止、D3 都在 `CtlLock` 下串行 | 同一时刻只允许一个调用改硬件状态 |
| 关机路径的等锁有 5 s 上限，睡眠路径没有 | 关机不能挂住；睡眠可以把正在执行的操作等完 |
| 拆除失败进 `BROKEN` | 之后不再访问寄存器，池与页表保留，只能重启 |

## 开关、变体与虚拟化对这条链的影响

| 开关 | 影响 |
|---|---|
| `RKG_MCDM`（编译期） | 只计算变体不挂 `SubmitCommand`、`ControlInterrupt`、`Present` 三个桩，能力报告随之报 `ComputeOnly = 1` |
| `Parameters\GpuDisplay`、启动项标记 `RKGPUDISPLAY` | 决定挂不挂 25 个显示 DDI（`SetTimings` 写 0 时 24 个），也决定能力报告里的显示两项与启动时报的源数、子设备数 |
| `Parameters\HwSch` | 为 1 时表里另挂硬件调度一族的 14 个 DDI，见[硬件调度](../hw-scheduling/README.md) |
| `Parameters\NewDdiStubs` | 为 1 时挂 2.9、3.0 与 3.2 新增槽位的记录桩，见[接口版本升级与特性接口](ddi-upgrade/README.md) |
| `Parameters\StartFailAt` | 让指定的一步失败，撤销仍然执行 |
| 不挂 `QueryCurrentFence` | KMT 版本不低于 2000 时系统豁免这一项 |

- 两个变体的设备类、INF 与安装前提见[构建变体](build-variants/README.md)。本表只记它们改这条链的哪一段。
- 虚拟化没有实现，两个能力位不置位，见 [虚拟化 › 内核侧半虚拟化 › 能力声明与观测日志](../../virtualization/kmd-pv/caps/README.md)。这条链上没有分区相关的步骤 [推断]。

## 共用的数据

启动、停止与能力报告读写 `GPU_DEVICE` 里的同一份状态，没有按阶段复制的结构。

| 字段 | 谁写 | 谁读 |
|---|---|---|
| `Started` | `StartDevice` 成功路径、`GpuReleaseHwLocked` | 能力报告的私有信息查询 |
| `IrqConnected` | bringup 成功后置，拆除时清 | 等中断还是轮询 |
| `DxgkDeviceHandle` | `StartDevice` 存回调表时记下 | `PHYSICALADAPTERCAPS` 回填 |
| `DbgInfoStage` | `StartDevice` 分配，停止与移除时释放 | `CollectDbgInfo`、`CollectDiagnosticInfo` |
| `HwState`、`HwOn` | 各步与拆除写；状态机归硬件访问 | 每个入口先查 |
| `PowerState` | `SetPowerState` 与 `StartDevice` | `SetPowerState` 记入参来源，日志用 |

## 不归本模块

| 不管什么 | 归谁 |
|---|---|
| 上电、设频率、软复位、L2 上下电、清缓存 | [硬件访问](../hw-access/README.md) |
| 固件的读入、地址空间、MCU 启动与重载 | [固件与 MCU](../firmware/README.md) |
| 引擎启动后的调度、组与提交 | [调度与提交](../scheduling/README.md) |
| D0 与 D3 的取舍、空闲关电、运行频率 | [GPU 电源管理](../power/README.md) |
| 段的划分、分配与页表 | [显存管理](../memory/README.md) |
| 复位原因与 TDR 的两个 DDI | [故障与恢复](../recovery/README.md) |
| 日志文件、计数与注册表读取 | [诊断与日志](../diagnostics/README.md) |
| 显示 DDI 的行为、显示源与子设备 | [显示输出](../../display/README.md) |

归属划分以各模块文档的职责与代码位置为准。

## 术语

| 术语 | 指代 |
|---|---|
| 变体 | 同一份源码编出的构建产物：普通 WDDM 变体或只计算变体 |
| bringup | 从上电到引擎 `READY` 的六步，`StartDevice` 与回到 D0 共用 |
| 撤销 | 启动失败后按已到达的状态反序拆掉，`BROKEN` 除外 |
| 只计算变体 | `ComputeOnly = 1` 的构建产物，设备类为 ComputeAccelerator |
| 显示变体 | `ComputeOnly = 0` 的构建产物，可开显示 |
| `BROKEN` | 拆除失败的终点状态，不再访问寄存器，只能重启 |

## 下级模块

<!-- docs-tree:begin -->
- [驱动入口与 DDI 表](driver-entry/README.md)（`KMD-LC-ENTRY`）：注册 DDI 函数表，声明 WDDM 2.7 接口版本。
- [启动、停止与撤销](start-stop/README.md)（`KMD-LC-START`）：按顺序启动 GPU，任一步失败时撤销已完成的步骤。
- [适配器能力报告](adapter-caps/README.md)（`KMD-LC-CAPS`）：回答 QueryAdapterInfo：驱动能力、内存段、页表格式、节点信息。
- [构建变体](build-variants/README.md)（`KMD-LC-VAR`）：同一份源码构建普通 WDDM 变体和只计算变体。
- [接口版本升级与特性接口](ddi-upgrade/README.md)（`KMD-LC-UPG`）：接口从 2.7 升到 3.2，各级新增的槽位与查询类型如实报告不支持；3.2 特性接口；按级别生成驱动包。
<!-- docs-tree:end -->
