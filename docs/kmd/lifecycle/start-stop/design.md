# 启动、停止与撤销的设计

本文件写本模块四个微模块的流程、失败后的撤销、加锁与状态字段，以及这些选择的理由。开关取值与日志行见 [reference.md](reference.md)，系统侧的行为见 [platform.md](platform.md)。

## 概述

一个适配器的生命周期由 `GPU_DEVICE` 一份状态描述：`HwState` 记硬件到哪一步，`HwOn` 记驱动是否开着电，`Started` 记适配器是否可用，`PowerState` 记最近一次电源请求。七个生命周期 DDI 与 bringup、拆除都读写这同一份状态，没有按阶段复制的结构。

启动分两层：`RkgDxgkStartDevice` 做参数、资源、映射与簿记，`GpuBringupLocked` 做硬件六步。失败时第一层按已完成的阶段撤销，第二层按 `HwState` 反序拆。拆除同理：`GpuShutdownTeardown` 等锁并记日志，`GpuQuiesce` 按 `HwState` 拆硬件。

## KMD-LC-START-PNP PnP 入口与电源编排

### 触发条件

系统在设备枚举、启动、停止、移除、卸载与电源状态变化时分别调对应的 DDI。七个入口都在 PASSIVE 调用，`ResetDevice` 例外：头文件无 IRQL 注记，系统可能在蓝屏或休眠前调。

### 流程

| 入口 | 做什么 |
|---|---|
| `RkgDxgkAddDevice` | 分配清零的 `GPU_DEVICE`，紧接着分配清零的 `GPU_VIDEO`（`GPU_DEVICE.Vid`），记 PDO、`HwState = OFF`、`PowerState = PowerDeviceUnspecified`，初始化锁、事件、rundown、中断三路基址与诊断表，登记 `RKG_CORE_HOOKS`（见下面"核心文件调上层的表"），建引擎上下文。失败时释放已分配的 `GPU_VIDEO` 与设备上下文 |
| `RkgDxgkStartDevice` | 清失败三项，记 DDI 计数，检查入参，分配 16 KiB 暂存区，存回调表与句柄，读故障注入开关，取系统特性接口并做硬件调度握手，取设备信息，解析资源，映射 PMU 与 CRU，定计时频率，读参数，建池与光圈段页表对象，建显示上下文，持 `CtlLock` 走 bringup，bringup 成功后按 `VideoEnable` 给视频单元上电，置三个状态字段，记实际频率 |
| `RkgDxgkStopDevice` | 记 DDI 计数，输出计数行，`GpuShutdownTeardown(Release = TRUE)`（先给视频单元下电，再拆 GPU），释放暂存区 |
| `RkgDxgkRemoveDevice` | 记 DDI 计数，让 TDR 弃权；还有映射、池或光圈段映射时先做一次拆除；放显示上下文、引擎上下文与残留设备簿记；落盘、存注册表、关日志；释放暂存区、`GPU_VIDEO` 与设备上下文 |
| `RkgDxgkUnload` | 记一行卸载日志，注销 ETW，落盘并关日志 |
| `RkgDxgkResetDevice` | 只做一次原子计数 |
| `RkgDxgkSetPowerState` | 设备号不是显示适配器时转给显示侧；D0 走 bringup（可先走温重启），bringup 成功后按 `VideoEnable` 给视频单元上电；D3 与关机走拆除（先给视频单元下电）；其余动作按 D3 处理 |

- `StartDevice` 先按只计算适配器把源数与子设备数置 0，建显示上下文后由 `RkgDispCounts` 覆盖。
- `StartDevice` 的三个字段在 bringup 成功之后置：`IrqConnected`、`Started`、`PowerState = D0`。bringup 全程三组中断屏蔽为 0，只靠轮询，中断到这一步才连。
- `SetPowerState` 的 D0 分支在 bringup 前后各调一次日志开关，期间只写已打开的文件、不新开文件。恢复时存储栈可能没有回到 D0。
- `SetPowerState` 的子设备请求不拿 `CtlLock`：显示路径要拿 `Disp->Lock` 写寄存器，持 `CtlLock` 之后再拿会让显示器关闭等 GPU 的拆除锁。

### 并发与加锁

- IRQL：七个入口都在 PASSIVE。`ResetDevice` 可能在高 IRQL 被调，只做原子计数。
- 持有的锁：启动、停止、D3 拆除与回到 D0 的 bringup 都在 `CtlLock` 下串行。同一时刻只允许一个调用改硬件状态。
- `RemoveDevice` 遍历设备簿记不加锁：移除期间系统不再并发调用其它 DDI。
- `ResetDevice` 不取锁、不写日志。

### 核心文件调上层的表

非 L4 的核心文件（`gpu_rtpm.c`、`fw.c`、`alloc.c`、`reset.c`、`hwq_exec.c`、`report.c`、`group.c`）不点名调用显示、视频与 L4（`ddi.c`、`escape.c`、`device.c`、`qai.c`）的函数，只经 `GPU_DEVICE.CoreHooks` 指向的表 `RKG_CORE_HOOKS`（`driver/core_hooks.h`）调。`RkgDxgkAddDevice` 在 `PgHooks` 之后登记一份静态常量表 `kRkgCoreHooks`，早于 `RkgEngineInit` 与交出设备上下文，设备生命期内不变；调用方不判表指针与表项为空。写法与 `hw.c` 的 `RKG_IRQ_SINKS`（`irq_sink.h`）、`vm.c` / `paging.c` 的 `RKG_PG_HOOKS`（`pg_hooks.h`）相同：新增一项只改结构与 `device.c` 的表，一律追加到结构末尾，kshim 的 `core-hooks-table` 按名字核每一项。

| 项 | 提供方 | 调用方 |
|---|---|---|
| `GpuPowerOff`、`GpuPowerOn` | `device.c` 的 `GpuRtpmPowerOffLocked`、`GpuRtpmPowerOnLocked` | `gpu_rtpm.c` 的 `gpuRtpmDo`（切换工作项）与 `RkgGpuRtpmSuspend`（停止之前的同步唤醒），持 `CtlLock`、PASSIVE |
| `VopHandbackGet`、`VopHandbackLoad`、`VopStatusNow`、`VopLogPowerOrder` | `vopmmu.c` 的 `RkgVopMmuHandbackGet`、`RkgVopMmuStatusNow`、`RkgVopMmuLogPowerOrder`，`dispout_core.c` 的 `RkgVopMmuHandbackLoad` | `fw.c` 的 `GpuFwStartFailReport`（MCU 启动失败时的 vop_mmu 关联行）；`VopStatusNow` 另有 `group.c` 的 `RkgCsgSuspStuckNoteLocked`（挂起卡住的现场行） |
| `VopReady`、`VopTableDirPa` | `vopmmu.c` 的 `RkgVopMmuReady`、`RkgVopMmuTableDirPa` | `alloc.c` 的 `RkgDxgkCreateAllocation`（光圈段就绪位与页表目录）；`VopReady` 另有 `group.c` 的 `RkgCsgSuspStuckNoteLocked`（挂起卡住的现场行） |
| `DispRefreshRate`、`DispRotation` | `dispout_vidpn.c` 的 `RkgDispCommitRefreshRate`、`RkgDispDescribeRotation` | `alloc.c` 的 `RkgDxgkDescribeAllocation`（共享表面的刷新率、每次的旋转） |
| `VidSlowReset` | `vid_reset.c` 的 `RkgVidSlowReset` | `reset.c` 的 `RkgResetRun`（第 ⑧ 步之后清视频队列并复位视频单元，持 `CtlLock`、PASSIVE） |
| `DispBltExec` | `dispout_blt.c` 的 `RkgDispBltExecute` | `hwq_exec.c` 的 `RkgHwqExecGdiRecord`（GDI 位块记录的执行端，持 `PagingLock`、PASSIVE） |
| `VidNodeTable` | `video_hw.c` 的 `RkgVidNodeTableGet` | `report.c` 的 `RkgReportLastOf`（视频节点的主引擎，任意 IRQL） |
| `VopFaultCount` | `vopmmu.c` 的 `RkgVopMmuFaultCount` | `group.c` 的 `RkgCsgSuspStuckNoteLocked`（挂起卡住的现场行，持 `SchedLock`） |

取舍：

- 一项都不下沉：被调函数读的都是显示或视频域自己的静态量、寄存器窗口或注册表（`vopmmu.c` 的就绪位、页表、错误计数与寄存器窗口，`dispout_core.c` 的交还记录，`dispout_vidpn.c` 的提交记录，`video_hw.c` 的节点表），没有与域无关的部分可以搬进核心。`GpuRtpmPower*Locked` 不搬出 `device.c`：它们连着 D 状态路径共用的温重启、拆除与 bringup 一串，只搬两个函数边还在。
- 一张表、按调用方命名：表里每一项都是原来那个函数，固定表与点名调用逐字等价；按域登记要另做发布与撤回的同步，回归面大；调用方分散在多个核心文件，按域拆表会让同一个文件经几张表调。
- 停机交回由 L4 决定停不停：DDI 外壳 `RkgDispStopDeviceAndReleasePostDisplayOwnership` 在 `device.c`，计 DDI 次数后调显示域的本体 `RkgDispPostStopAndRelease`，本体返回成功（交回已就绪）才由外壳调 `RkgDxgkStopDevice`；本体不回调 L4。返回成功就是"需要停设备"的上报，不另加出参。

这样做之后整改计划 E-6 的前提之一成立：非 L4 核心文件不点名调用显示、视频与 L4，L4 成根，核心文件不再与显示、视频同在驱动的调用大环里。

## KMD-LC-START-RES 资源与启动参数

### 触发条件

`StartDevice` 获得 `DxgkCbGetDeviceInformation` 的设备信息之后。

### 流程

1. 解析翻译后的资源表：第一块内存资源是 GPU 寄存器，建 MMIO 映射；第 2～6 块是显示窗口（VOP2、HDMI0、HDMI1、PHY0、PHY1），交给显示侧判定来源；其后是视频的寄存器窗口（vdec0 及其 IOMMU、AV1 两块）。
2. 中断资源按 `_CRS` 顺序受理 8 路：前三路（job、mmu、gpu）进 `Irq[]`；第 4 路交给显示侧记 VOP2 的信息；第 5～8 路（vdec0、vdec0 的 IOMMU、AV1、AV1 的 VSI IOMMU）记成视频的资源信息。第 9 路起忽略并记一行 `W`。
3. 要求一块内存与至少 3 路中断；不满足返回 `STATUS_DEVICE_CONFIGURATION_ERROR`。
4. 映射 PMU 与 CRU。失败返回 `STATUS_INSUFFICIENT_RESOURCES`。
5. 选定 GPU 一侧的时基：`CNTFRQ_EL0` 在 1 MHz～100 MHz 之间时用它，否则用 `KeQueryPerformanceCounter` 的频率，再否则按 24 MHz。GPU 时间戳与固件定时器共用这个时基，取值的依据见[性能数据与时钟校准的平台事实](../../diagnostics/perf-data/platform.md)。
6. 读服务键 `Parameters` 的启动参数，读失败只记日志、用缺省值。
7. 建内存池并建光圈段页表对象。失败只记一行 `W`，不中止启动。

- 启动参数包括 `JobTimeoutMs`、`BoQuotaMB`、`FirmwarePath`、`FwPrioReorder`、`PriorityProcesses`、`TimeSliceMs`、`StallKickMs`、`GpuClockMHz`、`GpuDvfs`、`GpuThermalTripC`、`EngineReset`、`GpuPv`、`WarmPower`、`PowerCycleTest`、`HwCounters` 与 `Vop2Irq`。
- 上报给系统的节点数在 bringup 与视频上电链之后由 `RkgVidNodesSet`（`driver/qai.c`）定下，`StopDevice` 清零，下一次 `StartDevice` 按当时的开关与上电结果重算。系统特性接口（3.2 档）在 `StartDevice` 开头取、存进 `GPU_DEVICE`，`StopDevice` 清掉。各开关的含义写在所属模块，总表见[注册表参数](../../diagnostics/registry/reference.md)。
- 这些参数只在 `StartDevice` 读一次。改后要重启设备。
- 资源不足只影响该步：池、光圈段页表对象与显示上下文失败都降级继续，硬件六步失败才让启动失败。

### 故障注入

`GpuReadStartFailAt` 在 `StartDevice` 开头读 `Parameters\StartFailAt`，`GpuStartFailHit` 在十个注入点按"该步失败"处理。低 8 位不在 1～10 或有其它位时记一行 `W` 后按关处理。注入值生效时启动一定失败；删掉这个值并重启设备才能恢复。

## KMD-LC-START-BRING 启动序列与撤销

### 触发条件

`StartDevice` 与回到 D0 都调 `GpuBringupLocked`。区别是 `FromFile`：`StartDevice` 从文件读固件，D0 从主机侧镜像副本重装。

### 流程

每一步先查 `HwState`，只在它的起点状态执行；失败即停，`Step` 与 `StepNo` 记最后执行到的那一步。

| 步 | 做什么 | 失败时的 `HwState` |
|---|---|---|
| 1 | 上电，按选定频率写时钟 | `OFF` |
| 2 | 软复位 | `ON` |
| 3 | L2 上电 | `ON` |
| 4 | 读固件、建 AS0、逐段映射 | `ON` |
| 5 | 启动 MCU、校验控制区、全局初始化 | `FW_LOADED` |
| 6 | 启动引擎、读 CSG/CS 接口、起调度线程与看门狗 | `FW_RUNNING` |

- 出口核对：每步都成功却没到 `HwState == FW_RUNNING` 且引擎 `READY` 时，按 `STATUS_DEVICE_HARDWARE_ERROR` 处理。
- 入口先查 `BROKEN`：处于该状态时直接返回 `STATUS_DEVICE_HARDWARE_ERROR`，不访问寄存器。
- 视频单元的上电链在 bringup 成功之后调用（`RkgVidLifeUp`，同一把 `CtlLock` 内）：读 `Parameters\VideoEnable`，取值 1 或 2 时上电、复位并打开两组 IOMMU 分页。视频是可选功能，上电链失败只关视频并写一行 `E`，bringup 的返回值与启动设备的结果都不变。见[电源域与时钟的设计](../../../video/platform/power-clock/design.md)。
- 启动设备在视频上电链之前分配运行时电源的工作项（`RkgVidRtpmInit`，失败只写一行 `W`）；回到 D0 时上电链之后调 `RkgVidRtpmResume` 重新允许排工作项。见[运行时电源的设计](../../../video/platform/runtime-power/design.md)。

### 十个注入点

注入点按执行顺序编号。9、10 在资源阶段，执行顺序在 1 之前，编号放在后面，让 1～8 与执行顺序一致。

| 注入点 | 日志里的名称 | 失败落在哪一步 |
|---|---|---|
| 1 | `before power on` | 上电 |
| 2 | `after power on` | 软复位 |
| 3 | `after soft reset` | L2 上电 |
| 4 | `after l2 on` | 固件装载 |
| 5 | `after fw load` | MCU 启动 |
| 6 | `after fw start` | 引擎启动 |
| 7 | `after engine start` | bringup 末尾核对 |
| 8 | `before start ok` | 置三个字段之后、返回成功之前 |
| 9 | `before resources` | 取翻译后的资源表 |
| 10 | `after mmio map` | 映射 PMU 与 CRU |

- 注入跳过的是失败那一步本身，步内自带的回退也一并跳过；`StartDevice` 层的撤销仍然执行。
- 注入值的 bit8 让撤销中的 `GpuQuiesce` 把一次 L2 下电成功报成超时，进入现有的失败分支。撤销里没有 L2 下电步骤时记一行 `bit 8 not used`。

### 撤销的三层

| 层 | 谁做 | 覆盖什么 |
|---|---|---|
| 步内回退 | 各步自己的函数 | 该步已经改过的硬件：上电退回、MCU 停机、固件释放 |
| `StartDevice` 层 | `GpuStartUnwindHwLocked` → `RkgVidLifeDown` → `GpuReleaseHwLocked` | bringup 开始之后的失败：强停引擎、按已到达的状态反序拆、放镜像副本、放池、解映射、清 `IrqConnected` 与 `Started` |
| 收尾 | `GpuStartFailExit` | 释放 CPU 事件的工作项（`RkgCpuevStopDev`）与 16 KiB 暂存区、记一行撤销结果、落盘、存注册表 |

- 撤销不区分"这一步执行过没有"：每步只在它的起点状态执行，按已到达的状态反序拆即可。
- 资源阶段失败只解映射，不进 `GpuStartUnwindHwLocked`：那时没有池、没有固件。
- 撤销中拆除失败就进 `BROKEN`：驱动此后不再访问寄存器、不下电，池与页表保留。
- `BROKEN` 只活在本次设备上下文里。同一上下文里 `HwState == BROKEN` 时，D0、重启引擎与再次 bringup 一律拒绝：GPU 可能仍在访问本上下文保留的内存池。panthor 在 `panthor_device_unplug` 之后同样不再访问硬件，不在原上下文里重试 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_device.c:150-153]。
- 设备被移除再添加时，新上下文从 `OFF` 重新开始，看不到上一个上下文的 `BROKEN`。它唯一能看到的痕迹是 GPU 电源域在上电前已开着，处理见下一节。
- 回到 D0 的 bringup 失败不撤销，留给随后的 D3 或 `StopDevice`。
- 注入点 8 的撤销另还原 `PowerState`：`GpuReleaseHwLocked` 只清 `IrqConnected` 与 `Started`。
- 注入点 8 在运行时电源的空闲计时器布置之后。它的撤销在取 `CtlLock` 之前先调 `RkgVidRtpmSuspend` 与 `RkgGpuRtpmSuspend`，与停止设备相同：两处的工作项要取 `CtlLock`，持锁等不到已排队的工作项，解除映射之后工作项才会运行。
- CPU 事件的工作项在 `StartDevice` 开头分配，失败时由收尾函数释放：`StartDevice` 失败之后系统不调 `StopDevice`。`RemoveDevice` 里的同一次调用此时是空操作。

### 新上下文的残留状态恢复

`StartDevice` 在 `GpuHwUpLocked` 里、真要上电（`HwState == OFF`）时，于调用 `GpuOpPowerOn` 之前读一次 `PMU_BISR_STATUS4`，判据与上电 P3 相同（`PMU_GPU_REPAIR_BIT`）。电源域已开着时记 `LeftoverOn`，上电完成之后、现有软复位之前做恢复。步骤照 panthor 慢复位 `panthor_device_reset_work` 的前半段 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_device.c:139-142]：

| 步 | 做什么 | 对应的参考 |
|---|---|---|
| 1 | 写一行 `W`，一次写全 `MCU_STATUS`、`MCU_CONTROL`、`GPU_STATUS`、三路 `INT_RAWSTAT`、`L2_READY`、AS0 的 `TRANSCFG` 与 `STATUS` | — |
| 2 | 三路 `INT_MASK = 0`，三路 `INT_CLEAR = 0xFFFFFFFF` | job 一路对应 `panthor_fw_pre_reset` 里的 `panthor_irq_suspend` [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_fw.c:1249]；MMU 一路对应 `panthor_mmu_pre_reset` 里的 `panthor_irq_suspend`，panthor 在停 MCU 之后才做 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:1985]；panthor 复位路径不屏蔽 GPU 一路；GPU 一路的屏蔽与三路 `INT_CLEAR` 是本驱动的做法：本驱动轮询等待，照 `GpuEnterBroken` 的写法 |
| 3 | `MCU_STATUS` 不是 `DISABLED` 时经 `GpuMcuHaltAndDisable` 停 MCU：写 `MCU_CONTROL = DISABLE`，等 `MCU_STATUS == DISABLED`，上限 100 ms；超时只记日志，照样往下做 | `panthor_fw_stop`：10 µs 间隔、100000 µs 上限，超时只报 `Failed to stop MCU` [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_fw.c:1167-1176] |
| 4 | 现有的软复位一步（`GpuOpReset`，轮询，100 ms） | `panthor_gpu_soft_reset`：`INT_CLEAR = RESET_COMPLETED` → `GPU_CMD = GPU_SOFT_RESET` → 等 `RESET_COMPLETED`，100 ms [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gpu.c:397-440] |
| 5 | 复位后核对（`driver/startleft.h` 的 `RkgStartLeftCheck`）：`MCU_STATUS == MCU_STATUS_DISABLED` 且 `GPU_STATUS` 的 `GPU_STATUS_ACTIVE`（bit0）为 0 | `panthor_fw_regs.h` 的 `MCU_STATUS_DISABLED = 0`、`panthor_gpu_regs.h` 的 `GPU_STATUS_ACTIVE = BIT(0)` [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_fw_regs.h:15] [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gpu_regs.h:52] |
| 6 | 结论 `CLEAN`：写一行 `I`，再按正常次序 L2 上电、装固件、启动。开关 `StartLeftoverHardReset=1` 时先把电源域断一次再上电（`GpuHardResetPowerCycle`：总线空闲握手为闸门、下电、P1～P4、软复位、L2 上电），闸门不过或循环失败进 `BROKEN`，固件不启动 | `panthor_hw_l2_power_on` → `panthor_fw_post_reset`；电源域一段见[复位与缓存维护的设计](../../hw-access/reset-cache/design.md#cru-硬复位) |
| 7 | 软复位超时或结论不是 `CLEAN`（`MCU_NOT_DISABLED`、`GPU_ACTIVE`）：写一行 `E`，进 `BROKEN`，`StartDevice` 以 `STATUS_DEVICE_HARDWARE_ERROR` 失败，失败步沿用 `reset soft` 的步码。开关 `StartLeftoverHardReset=1` 时改为补一次 CRU 硬复位（复位线脉冲 → 停 MCU → 软复位 → 再核对），一次为限；通过后接第 6 步，仍不过写一行 `E`、进 `BROKEN` | panthor 复位失败时 `panthor_device_unplug`，此后不再访问硬件；开关为 1 时同 TDR 的 HardRetry（`driver/reset.c`） |

- 结论 `CLEAN` 之后本次启动仍在后面某一步失败时，`bringup … FAILED` 一行末尾加 `; this start recovered leftover GPU state (soft reset done[, after one CRU hard reset][, power domain cycled]) first`（方括号两段只在开关 `StartLeftoverHardReset=1` 时出现）。这种组合说明恢复所做的几步不足以清除上一个上下文留下的状态，只能整机重启；驱动不再加重试。开发板实测：上一个上下文停在 `MCU could not be stopped after a failed FW_START` 之后的重启，上电时 `MCU_STATUS` 为 0、软复位报完成且 `GPU_STATUS` 为 0，固件启动照样超时，失败现场与第一次相同。
- 不发 `GLB_HALT`：新上下文没有上一个上下文的全局接口映射。`GpuMcuHaltAndDisable` 在全局接口没有就绪时写 `mcu: global interface not ready: no GLB_HALT, disabling directly`，直接 DISABLE，与 `panthor_fw_pre_reset(ptdev, true)` 不发 HALT 相同。
- 不在复位前清缓存：panthor 的复位路径在软复位前不清缓存；上一个上下文的内存池保留到重启，L2 里的脏行只会写回那份内存。
- 核对只看 `GPU_STATUS` 的 bit0：panthor 的复位与启动路径不读 `GPU_STATUS_PWR_ACTIVE`（bit1）等其余位。
- 补一次 CRU 硬复位加电源域循环（开关 `StartLeftoverHardReset` 缺省 1；写 0 时不自动硬复位、不断电源域）：
  - CRU 复位线作为启动路径的升级步骤已经定下，见[复位与缓存维护的设计](../../hw-access/reset-cache/design.md#设计选择)的最后两条；`GPU_CMD = 0x201` 仍不用。
  - 电源域开着时断电要先发总线空闲请求；上一个上下文的 MCU 有一笔访问停住时，空闲请求可能等不到应答，回退路径会留下更难判断的状态 [推断]。
  - 开关 `StartLeftoverHardReset`（先持久状态键、再参数键，`StartDevice` 读一次；没有这个值即 1）。依据：开发板实测上一个上下文留下停不下的 MCU 之后，此后每次装包都失败、只能重启开发板；`CLEAN` 之后固件无法启动的几次都没有经过电源域上电，而正常的启动每次都从断电状态上电。断电之前先发总线空闲请求、等应答（闸门）；等不到应答时撤回请求、电源域不动、不启动固件、进 `BROKEN`，不会在总线忙时断电。
- 进 `BROKEN` 之后的撤销与现有规则相同：`GpuQuiesce` 入口见 `BROKEN` 直接返回，不访问寄存器、不下电；`GpuEnterBroken` 把 `Leaked` 置 1，本上下文的内存池同样保留到重启。
- 只在 `StartDevice` 判（`GpuBringupLocked` 的 `FromFile` 为 TRUE）。D0 的温重启与冷 bringup 不判：它们在同一个上下文里，之前的 D3 已由本上下文停过 MCU。温断电只在下电成功之后才记 `OFF_KEPT`，驱动侧电源路径的下电等到 `PMU_BISR_STATUS4` bit1 为 0 才算成功，温重启时电源域因此通常是关着的；但没有驱动侧电源路径（`PowerPath` 为 none 或 manual）时下电一步不动电源域，温重启时电源域仍开着属正常，不能当成残留状态。
- 同一上下文里 `StopDevice` 的下电失败、随后 `StartDevice` 再次调用时，电源域同样开着；这时 MCU 已由本上下文停下，恢复路径照样执行，预期结论为 `CLEAN`，不影响启动 [推断]。

## KMD-LC-START-TEAR 拆除

### 触发条件

`StopDevice`、关机类 `SetPowerState`、D3 睡眠与休眠、`RemoveDevice` 的最后处理路径。

### 流程

`GpuShutdownTeardown` 先让 TDR 弃权，再等 `CtlLock`，先等 5 s：

1. 记一行入口日志，带 `HwState`、电源路径与 `HwOn`；5 s 内无法获得锁时在这一行追加原因。
   - 关机（`Release = FALSE`）：追加 `CtlLock busy for 5 s … teardown skipped`，跳过硬件拆除。适配器上下文不释放，持锁的操作之后回来时内存仍然有效。
   - `StopDevice` 与 `RemoveDevice` 的最后处理路径（`Release = TRUE`）：追加 `CtlLock busy for 5 s … waiting without a limit …`，落盘并存注册表，然后不设上限地等锁。取得锁之后记一行 `W`，继续拆除。
2. 获得锁时，`Release = TRUE` 走 `GpuReleaseHwLocked`，否则走 `GpuTeardownLocked`。
3. 记一行结束日志，落盘，存注册表。

- `StopDevice` 与 `RemoveDevice` 不能跳过拆除：这两个入口返回之后系统收回中断与硬件资源，`RemoveDevice` 还释放适配器上下文。跳过拆除就返回时，仍持锁的操作会读写已解除映射的寄存器与已释放的内存。
- 这一处等待不设上限的代价：持锁的操作不返回时，停止设备停在这里。此时日志文件与注册表副本的最后一行是 `waiting without a limit`，往前找持锁的操作留下的最后一行。

`GpuQuiesce` 按 `HwState` 反序拆：

| 起点状态 | 拆什么 |
|---|---|
| `FW_RUNNING` | `GpuFwPreReset`：停 MCU 并禁用它，回到 `FW_LOADED`。HALT 或 DISABLE 超时只记日志，记下 MCU 没有确认停下（`McuStopFailed`），继续往下拆 |
| `FW_LOADED` 或 AS0 已启用 | `GpuMmuSuspend`：把 AS0 置为 UNMAPPED，再清缓存，清 MMU 屏蔽 |
| MCU 已确认停下 | `GpuGpuSuspend(Fast = TRUE)`：L2 下电，三组屏蔽与 `INT_CLEAR` 清零，清 `HwOn`，等 rundown |
| MCU 没有确认停下 | `GpuGpuSuspend(Fast = FALSE)`：软复位，MCU 随之复位；其余同上 |
| `GpuMmuSuspend` 失败或 L2 下电失败 | 补一次软复位，记日志，然后进 `BROKEN` |
| 软复位失败 | 进 `BROKEN`，失败步记为 MCU halt |
| 其余 | 释放段内存与页表，`HwState = OFF`，按电源路径下电 |

- 固件一段的超时不算失败，做法照 panthor：`panthor_fw_pre_reset` 在 HALT 等不到时只告警、按非快速复位处理，`panthor_fw_stop` 在 DISABLE 等不到时只报错，随后 `panthor_gpu_suspend` 在非快速复位时改做软复位 [参考: linux/panthor/panthor_fw.c:1162-1171、1229-1246] [参考: linux/panthor/panthor_gpu.c:420-429]。DISABLE 超时也按没有停下处理、改做软复位，这一点比 panthor 保守：MCU 没确认停下时只下 L2，不能保证它不再访问内存 [推断]。
- D3 温断电在 MCU halt 一步失败时退回冷拆除；这时 `HwState` 已是 `FW_LOADED`，`GpuFwPreReset` 不再停 MCU，`McuStopFailed` 保留温断电那一次的结果，冷拆除照样改做软复位。日志行 `quiesce (<原因>): the MCU did not confirm the stop …` 写出这一判断。

- `BROKEN` 状态下 `GpuQuiesce` 直接返回，不访问寄存器、不下电。
- 三个停机函数是设备启停层的公共部分，按 panthor 的 `panthor_fw_pre_reset`、`panthor_mmu_suspend`、`panthor_gpu_suspend` 分开 [参考: linux/panthor/panthor_device.c:139-145、:598-602]；D3 温断电与整卡复位用同样三个。
- `GpuQuiesce` 里的 `GpuFwRelease` 只收回 GPU 侧，主机侧镜像副本保留给 D0 重装。副本只在 `GpuReleaseHwLocked` 里释放。
- 关机与 `StopDevice` 做同一件事，两处都做、幂等。日志落盘是容忍式的：文件写不了就存注册表。
- 视频单元的下电链在 `GpuShutdownTeardown` 取得 `CtlLock` 之后（`GpuReleaseHwLocked` 与 `GpuTeardownLocked` 之前）调用（`RkgVidLifeDown`）；D3 与关机的分支同样在拆 GPU 之前调用；启动设备的失败撤销里它是 `GpuStartUnwindHwLocked` 的第一条语句。撤销与停止设备、D3 同一条规则：早于 GPU 拆除，因为拆除会解映射 vdec0 窗口并释放空页目录。下电链的动作是清"视频在运行"、关闭两组 IOMMU 分页、下电。下电失败只影响视频（状态记为"失效"），GPU 的拆除仍然继续。见[电源域与时钟的设计](../../../video/platform/power-clock/design.md)。
- 运行时电源的工作项先于 `CtlLock` 停下（`RkgVidRtpmSuspend`）：它要取 `CtlLock`，持锁等它会死等。停止设备、D3、电源循环测试与启动设备在返回成功之前那一点的失败撤销都在取锁之前调它；它置"停止中"并在锁外每 1 ms 读一次"已排队"，上限 1 s。之后提交不再排工作项，工作项早退、不访问硬件。
- 下电链之后重同步运行时电源的状态（`RkgVidRtpmResync`）：各引擎的 `RtpmOff` 与 `RtpmHold` 清零、各组件回 F0。停止设备的拆除里另把报告的组件数与节点数一起清零：两种电源组件查询因此同源回答 0（`NUMPOWERCOMPONENTS` 回 0，`POWERCOMPONENTINFO` 回参数错），不会出现组件数回 0 而组件信息仍按旧表应答。工作项在拆除硬件时释放（`RkgVidRtpmFree`），下一次启动设备重新分配。
- 启动设备在视频上电链之前分配运行时电源的工作项（`RkgVidRtpmInit`）；回到 D0 时上电链之后调 `RkgVidRtpmResume`，重新允许排工作项。见[运行时电源的设计](../../../video/platform/runtime-power/design.md)。
- 拆显示上下文排在放池与解映射之前：显示侧还要读 VOP2 映射。
- `RemoveDevice` 只在还有映射、池或光圈段映射时才做一次最后的拆除。正常路径上 `StopDevice` 已经做完了。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `StartDevice` 自己做完整 bringup | WDDM 下没有人替驱动上电，`StartDevice` 成功才算适配器可用 | 等管理员工具手动触发上电 | 代码 |
| 任一步失败就让 `StartDevice` 失败并撤销 | 半启动的适配器会被系统继续调用，状态不可预期 | 返回成功，留待后台重试 | 代码 |
| 拆除分三处：`StopDevice` 管硬件、`RemoveDevice` 管软件、D3 只拆硬件 | 系统给的时机不同，重复做必须幂等 | 只在一个 DDI 里全做完 | 代码 |
| D3 保留三处映射与主机侧固件副本 | 回到 D0 要重写寄存器、重装固件；重新映射没有收益 | D3 全部释放，D0 重新映射并读文件 | 维护者决定 |
| 关机路径最多等 `CtlLock` 5 s | 有操作阻塞时不能让关机无限挂住；关机不释放适配器上下文，跳过拆除不会留下悬空的内存 | 无限等锁 | 代码 |
| `StopDevice` 与 `RemoveDevice` 等满 5 s 之后继续等，不设上限 | 返回之后硬件资源与适配器上下文被收回，持锁的操作再访问它们会让系统崩溃；停在等待里可以从日志查明原因 | 跳过拆除并返回成功 | 代码 |
| `ResetDevice` 只计数 | 头文件无返回值，时机可能在任意 IRQL，不能等锁或睡眠 | 排一次慢复位并等完 | 代码 |
| 显示中断的放行与关闭放在 DDI 包装层 | 只有 `StartDevice` 本体成功之后才能放行 VOP2 中断；拆除时要在显示上下文释放之前关闭 | 放进 `device.c` 本体 | 代码 |
| 失败时统一留诊断线索 | 设备无法启动时日志文件可能没有写成，暂存区与注册表副本还在 | 只依赖日志文件 | 代码 |
| 注入开关走注册表而不是编译开关 | 开发板上能逐个点复现，不必重新生成驱动包 | 只在调试构建里编译进注入点 | 代码 |
| 池、光圈段页表对象与显示上下文失败只降级 | 这三项不影响 GPU 起来；缺它们只是少功能 | 任一项失败就让启动失败 | 代码 |
| 新上下文按"上电前电源域已开着"判残留状态，先停 MCU 再软复位，核对不过即进 `BROKEN` | 新上下文看不到上一个上下文的 `BROKEN`，电源域是唯一痕迹；步骤与超时照 panthor 的慢复位；核对不过时提前报告，不再等 1 s 的固件启动超时 | 软复位失败后自动硬复位或断电源域重来 | panthor `panthor_device_reset_work` |

## 本模块写的状态

`HwState`、`HwOn`、`IrqConnected` 归[硬件访问](../../hw-access/README.md)，启动与拆除只是它们的写入时机。本模块自己负责的字段：

| 字段 | 含义 | 谁写 |
|---|---|---|
| `Started` | 1 = `StartDevice` 成功，`StopDevice` 之后为 0 | `StartDevice`、`GpuReleaseHwLocked` |
| `IrqCreated` | 资源表里登记到的中断数，3 或 4 | 资源解析，拆除时清 0 |
| `PowerState` | 最近一次 `SetPowerState` 的目标状态 | `SetPowerState`、`StartDevice` |
| `DbgInfoStage` | `CollectDbgInfo` 与 `CollectDiagnosticInfo` 的 16 KiB 暂存区 | `StartDevice` 分配，`StopDevice`、`RemoveDevice`、失败出口释放 |
| `StartFailAt`、`StartFailHit`、`SimTeardownTimeout` | 故障注入的取值、本次是否命中、模拟拆除超时 | `StartDevice` 读，撤销时用 |
| `Leaked` | 1 = 拆除失败，池故意不释放 | `GpuEnterBroken` |
| `LeftoverOn` | 1 = 本次 `StartDevice` 上电前 GPU 电源域已开着，要做残留状态恢复 | `GpuHwUpLocked`（每次开头清零） |
| `LeftoverRecovered` | 1 = 残留状态恢复的复位后核对为 `CLEAN` | `GpuHwUpLocked`（每次开头清零） |
