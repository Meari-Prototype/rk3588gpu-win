# 温断电与温重启的设计

本文件写 D3 温断电怎么选路、断电路径每一步做什么、哪些内存保留、失败怎么退回冷路径，以及 D0 温重启的顺序与失败退回。代码在 `driver/device.c` 的 `GpuPowerSuspendLocked`、`GpuWarmResumeLocked` 与两份编排 `GpuAdapterPowerDownLocked`、`GpuAdapterPowerUpLocked`，设备启停层的 `GpuFwPreReset`（`driver/fw.c`）、`GpuMmuSuspend`（`driver/mmu.c`）、`GpuGpuSuspend`（`driver/hw.c`），选路与步骤名在 `driver/pwrsave_calc.c`。参考实现是 panthor 的 `panthor_device_suspend`，挂起顺序为调度、固件、MMU、GPU、电源 `[参考: linux/panthor/panthor_device.c:598-602]`。

- 文档号：`KMD-HIB-WARM`。

## 概述

温路径与冷路径做同样四件事：挂起引擎、停 MCU、关 AS0 与 L2、整卡断电。差别只有一件：温路径不调 `GpuFwRelease`、不 `GpuPoolFree`、不释放镜像副本。段内容、页表页与池里的数据都留在原处。

组与用户 AS 槽由引擎挂起处理：能运行的组挂起保留，用户 AS 槽全部解绑，VM 与页表保留。断电后 `HwState` 记 `OFF_KEPT`（5）。D0 分支看到它就只重启硬件，不重装固件段、不重建内存池。

| 对象 | 温路径 | 冷路径 |
|---|---|---|
| `HwState` | `OFF_KEPT`（5） | `OFF`（0） |
| 组与用户 AS 槽 | 挂起的组保留，AS 槽解绑 | 组全部终止，AS 全部关闭 |
| 固件段、AS0 页表、GPU 侧内存池 | 保留 | 收回 |
| 主机侧镜像副本 | 保留 | 保留，留给 D0 冷路径重装 |
| 调度线程 | 继续运行，空转 | 退出 |

冷路径的拆除细节与镜像副本的寿命见[启动、停止与撤销](../../lifecycle/start-stop/README.md)与[固件重载](../../firmware/reload/README.md)，这里不重复。

## KMD-HIB-WARM-ROUTE 选路与开关

当系统给 GPU 发 D3 或 D0 时，`RkgDxgkSetPowerState` 先用纯函数定路径，再按结果调用入口。两条选路都用固定顺序判，越靠前的原因优先写进日志。

### D3 选路

`RkgPsPowerRoute(ActionType, EngState, HwState, WarmPower)` 返回一个原因码。

| 顺序 | 条件 | 结果 | 理由 |
|---|---|---|---|
| 1 | `ActionType` 是 `Shutdown`（4）、`ShutdownReset`（5）、`ShutdownOff`（6） | `RKG_PS_POWER_COLD_ACTION` | 关机系另有分支，永远采用冷路径 |
| 2 | `WarmPower` 为 0 | `RKG_PS_POWER_COLD_SWITCH` | 开关明确要求现行行为 |
| 3 | 引擎状态不是 `READY`（1）或 `SUSPENDED`（4） | `RKG_PS_POWER_COLD_ENGINE` | 已停要完整 bringup，复位中要等，故障采用冷路径 |
| 4 | `HwState` 不是 `FW_RUNNING`（3）或 `OFF_KEPT`（5） | `RKG_PS_POWER_COLD_HW` | 温断电要 `GLB_HALT` 停 MCU；MCU 没运行就没有这一步 |
| 5 | 以上都不成立 | `RKG_PS_POWER_WARM` | 四件事同时成立 |

- `ActionType` 的取值是 `POWER_ACTION`：`None` 0、`Reserved` 1、`Sleep` 2、`Hibernate` 3、`Shutdown` 4、`ShutdownReset` 5、`ShutdownOff` 6、`WarmEject` 7、`DisplayOff` 8 `[SDK: ntpoapi.h:2081-2089]`。
- 开发板实测：`action 3`、`engine 1`、`HwState FW_RUNNING`、开关缺省 1，判温路径。
- 已经断电且保留内存时再收到 D3 判温路径；温断电入口按幂等返回，不再断一次电。
- `WarmPower` 为 0（`RKG_PS_POWER_COLD_SWITCH`）时不写原因行，只写冷拆除一行 `<来由>: D3: cold teardown, HwState <name>, power path <n>`；其余冷原因先写一行 `<来由>: D3: warm path not taken: <reason> (action <n>, engine <n>, HwState <name>, WarmPower <n>)`，再写冷拆除一行。`<来由>` 是 `power D3`（`RkgDxgkSetPowerState`）或 `power cycle`（电源循环测试）。关机系的 `ActionType` 在 `RkgDxgkSetPowerState` 里先分去 `GpuShutdownTeardown`，不进这段选路；`<reason>` 为 `cold (shutdown action)` 只在调用者传入关机系取值时写出，现行两个调用者都不传。

### D0 选路

`RkgPsWarmResumeRoute(HwState, EngState, WarmPower)` 的判定顺序是开关、`HwState`、引擎状态。

| 顺序 | 条件 | 结果 |
|---|---|---|
| 1 | `WarmPower` 为 0 | `RKG_PS_RESUME_COLD_SWITCH` |
| 2 | `HwState` 不是 `OFF_KEPT` | `RKG_PS_RESUME_COLD_STATE` |
| 3 | 引擎不是 `SUSPENDED` | `RKG_PS_RESUME_COLD_ENGINE` |
| 4 | 以上都不成立 | `RKG_PS_RESUME_WARM` |

- `HwState` 是 `OFF_KEPT` 但走不了温重启（开关为 0 或引擎不是挂起）时，先收回保留的内存，再走冷 bringup。不能把保留的段、页表与池遗漏。
- `HwState` 不是 `OFF_KEPT` 时只调 `GpuBringupLocked`，与冷路径相同。

### 步骤名与结果

温重启的五个步骤各有一个编号（`RKG_PS_WSTEP_*`）与英文名（`RkgPsWarmStepName`），失败行与单测都按它取名。成功时步骤归一成 `DONE`，名字是 `none`。

`RkgPsWarmResumeOutcome` 只看状态码：非负即成功，把步骤归一成 `DONE`；负值把步骤与状态码原样带给调用者。保留的组数与 VM 数照原样带出，取自温断电记下的计数。

### 引擎入口的放行

三个渲染入口（ENGINE 属性 IOCTL、`0xC00` Escape、QAI 查询）共用 `RkgPsEntryGate`。判定顺序是状态、rundown：状态不是 `READY` 时报“引擎不可用”，状态是 `READY` 而 rundown 已收掉时报“rundown 已收掉”。

挂起在置 `SUSPENDED` 之后才收 rundown，两个条件同时不合格时报状态。这样 `engine is SUSPENDED, not Ready` 这类行不会消失。

### 开关

`WarmPower` 在启动设备时读一次，非 0 归一成 1；键不存在或类型不对时保持缺省 1。含义与日志见 [reference.md › 开关](reference.md#开关)。

## KMD-HIB-WARM-OFF 温断电

调用者是 D3 编排 `GpuAdapterPowerDownLocked`（`RkgDxgkSetPowerState` 与电源循环测试共用）：它持 `CtlLock`，先停选档线程取样、让 TDR 弃权、给视频单元下电，再按选路进入温断电，全程 PASSIVE。下列步骤在一次调用里做完，第 3～5 步是设备启停层的三个公共函数，冷拆除与整卡复位用的是同样三个。

1. 读 `HwState` 与 `HwOn`。已是 `OFF_KEPT` 直接返回成功；不是 `FW_RUNNING` 或没上电返回 `STATUS_INVALID_DEVICE_STATE`，调用者退回冷路径。
2. `RkgEngineSuspend`：置引擎状态“已挂起”、停看门狗、取硬件门独占、挂起全部在槽组、解绑全部用户 AS 槽。
3. `GpuFwPreReset(OnHang = FALSE)`（`driver/fw.c`）：发 `GLB_HALT`、等 `MCU_STATUS` 的 HALT，再写 `MCU_CONTROL = DISABLE`；`Dev->HwState` 记 `FW_LOADED`，MCU 已停，段与页表都在。
4. `GpuMmuSuspend`（`driver/mmu.c`）：`GpuAs0Disable` 先把 AS0 置 `UNMAPPED`（`AS_COMMAND UPDATE` 并等完成），再清缓存（clean+inv，`GPU_CMD 0x00003304`）；MMU 屏蔽 0。
5. `GpuGpuSuspend(Fast = TRUE)`（`driver/hw.c`）：L2 下电；三组屏蔽清零、写三个 `INT_CLEAR`、`GpuSetHwOn(FALSE)`（等 rundown 里的寄存器访问退出）。
6. `GpuPowerDown`：按 `PowerPath` 反向下电（驱动侧 PMU/CRU 序列，或 ACPI 的 `PWOF` 加 `CLKD`）；成功后 `PowerPath` 回 `NONE`。
7. `Dev->HwState = OFF_KEPT`，写结束行。

顺序的依据：panthor 在断电前按调度器、固件、MMU、GPU、电源的顺序挂起。本驱动把调度器与 MMU 的软件部分放在引擎挂起里，固件、GPU、电源三步在温断电里，顺序相同。

## 保留与收回的边界

| 对象 | 温路径（成功） | 冷路径（开关 0 或温路径失败） |
|---|---|---|
| 组对象、环、接口页、同步对象、挂起缓冲 | 保留，状态 `SUSPENDED` | 终止，`RkgSchedKillAll` |
| 用户 AS 槽 | 解绑，VM 对象与页表保留 | `RkgVmReleaseAllAs` 关闭 |
| 固件段（`Fw` 的段池） | 保留，内容不变 | `GpuFwRelease` 收回 |
| AS0 页表页 | 保留 | 收回 |
| GPU 侧内存池 | 保留 | `GpuPoolFree` 或池重置 |
| 主机侧镜像副本 `Fw.Image` | 保留 | 保留，留给 D0 冷路径重装 |
| MMIO、PMU、CRU 映射 | 保留 | 保留 |
| 调度线程与看门狗 | 线程继续运行（空转），看门狗停 | 线程退出 |

- 温路径没有释放以上任何对象，失败退回时不存在重复释放；冷路径只释放一次。
- `GpuFwRelease` 是冷路径唯一收回固件段的地方，温路径不调它。
- 镜像副本只在 `GpuReleaseHwLocked` 释放，即 `StopDevice`、`RemoveDevice` 的最后处理与 `StartDevice` 失败三处。

## 锁、IRQL 与失败退回

| 项 | 做法 |
|---|---|
| 锁 | 调用者持 `CtlLock`；引擎挂起内部取硬件门独占，再取调度锁 |
| IRQL | 全程 PASSIVE；等 ack、清缓存、L2 与下电都睡眠轮询 |
| 新增的 DIRQL 等待 | 无 |
| 中断 | 引擎挂起已把三组屏蔽写成 0；停 MCU 后没有新中断 |
| 失败 | 返回失败步骤与状态码，写一行 `E`，随即调 `GpuTeardownLocked`；该函数对已挂起或已终止的组、已收回或未收回的段都幂等 |

失败步骤码沿用 `RK3588GPU_STEP_*`，每一码在温路径里对应一步：引擎挂起为 `STATE`（`engine suspend`），停 MCU 为 `MCU_HALT`（`MCU halt`），清缓存与关 AS0 为 `AS_ENABLE`（`AS0 disable`），L2 为 `L2`（`L2 power off`），下电为 `PRECHECK`（`GPU power off`）或 `ACPI`（`GPU power off (ACPI)`）。失败行同时写出这一步的英文名与状态码。

## KMD-HIB-WARM-ON 温重启

`HwState` 为 `OFF_KEPT`、引擎为 `SUSPENDED`、开关非 0 时，D0 编排 `GpuAdapterPowerUpLocked` 走温重启 `GpuWarmResumeLocked`。第 1～3 步是与冷 bringup 共用的 `GpuHwUpLocked`，引擎部分在 `RkgEngineResume`。

| 顺序 | 步骤 | 做什么 | 失败步骤名 |
|---|---|---|---|
| 1 | 上电 | `GpuOpPowerOn`：`HwState` 先临时记 `OFF` 过它的状态闸门，内存不动 | `power on` |
| 2 | 软复位 | `GpuOpReset`：`RESET_SOFT`、`F_POLL`；复位清掉 AS0 的 `TRANSTAB` 与 `TRANSCFG` | `reset soft` |
| 3 | L2 上电 | `GpuOpL2Power`：`On = 1` | `l2 on` |
| 4 | 固件重装与启动 | `HwState` 记 `FW_LOADED`，`GpuFwReloadAndStart` 以原页表使能 AS0、重拷全部段、启动 MCU 与全局初始化 | `firmware reload and start` |
| 5 | 引擎恢复 | `RkgEngineResume`：清 AS 槽分配、还原屏蔽、重开 rundown、置回 `READY`、唤醒调度线程 | `engine resume` |

- 依据：panthor 的复位后半段先激活 MCU 的 VM（AS0），再按快复位或慢复位重拷段，最后启动 MCU `[参考: linux/panthor/panthor_fw.c:1255-1281]`。
- 温重启不调 `GpuFwResetHalt`：它的前置是 `HwState` 为 `FW_RUNNING` 且 `HwOn`，而 D0 温重启从已断电的 `OFF_KEPT` 进入，调用它必然返回 `STATUS_INVALID_DEVICE_STATE`。
- 温断电保留了段、AS0 页表与池，第 4 步不调 `GpuFwLoadFromImageCopy`（那会重装并换掉段池），只用 `GpuFwReloadAndStart` 重拷段内容。
- 成功后 `RkgEngineResume` 让有作业或在执行作业的组按 `RESUME` 绑回槽。
- 引擎恢复除了置回 `READY`，还要重开 `Eng->Rundown`。挂起用 `ExWaitForRundownProtectionRelease` 把它收掉，之后 `ExAcquireRundownProtection` 一律失败；不重开则 `0xC00` 查询、ENGINE 属性与 QAI 查询一直返回 `STATUS_INVALID_DEVICE_STATE`。
- 重开 rundown 放在置 `READY` 之前。此刻状态仍是 `SUSPENDED`，新进入者已被状态挡住，重开时没有在途者；置 `READY` 之后重开会把在途者的引用一起作废。挂起失败回退 `READY` 的那条路同样重开。
- 冷路径不需要单独重开：`RkgEngineStopLocked` 收掉 rundown 之后，冷 bringup 的 `RkgEngineStartLocked` 在置 `READY` 之前调 `ExReInitializeRundownProtection`。
- 日志：成功写 `power D0: warm resume OK (<k> group(s) kept, <m> VM(s))`；失败写 `power D0: warm resume FAILED at <步骤名> status 0x<status>: reclaiming the kept memory before the cold bringup`。步骤名与状态码由 `RkgPsWarmResumeOutcome` 带出，组数与 VM 数取温断电保留的计数。
- D0 期间不新开日志文件：整段仍包在 `GpuLogSetNoOpen(TRUE)` 里。
- 失败退回：先 `GpuTeardownLocked` 收回保留的内存并终止全部组，再 `GpuBringupLocked(FromFile = FALSE)` 从镜像副本重装。
  - `RkgEngineForceStop` 终止全部组，含挂起保留的。
  - `GpuQuiesce` 在 `HwOn` 时停 MCU、清缓存、关 AS0、L2 下电；随后总是 `GpuFwRelease` 收回固件段与 AS0 页表，并 `GpuPoolReset` 收回内存池。
  - `GpuFwRelease` 不动主机侧镜像副本，副本留给冷 bringup。
  - 温路径没有释放过这些内存，冷路径只释放一次，不存在重复释放。
- 断电期间不访问 GPU 寄存器：中断、看门狗、地址空间刷新与分页路径遇到 `OFF_KEPT` 都跳过并计数。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 温断电单独一个函数，不给 `GpuQuiesce` 加开关 | `GpuQuiesce` 是冷路径唯一的停机实现，改它会同时改关机与 `StopDevice` | 在 `GpuQuiesce` 里加 `KeepMemory` 参数 | 代码 |
| 停 MCU、关 AS0、L2 下电分别由固件、MMU、GPU 三个模块各提供一个函数 | 与 panthor 的 `panthor_fw_pre_reset`、`panthor_mmu_suspend`、`panthor_gpu_suspend` 相同；冷拆除、温断电、整卡复位只组合它们，停机步骤只有一份 | 每条路径各写一遍停机序列 | `[参考: linux/panthor/panthor_device.c:139-145、:598-602]` |
| 失败重走 `GpuTeardownLocked` | 它已经处理“组可能已挂起、段可能已停”的状态，并保留镜像副本 | 温路径自己写一套回退 | 代码 |
| `OFF_KEPT` 单列一个 `HwState` | `OFF` 表示内存已收、寄存器不可碰；温断电的内存还在，D0 与分页路径要区分 | 继续用 `OFF` 加一个布尔值 | 代码 |
| `WarmPower` 缺省 1 | D3 只发生在休眠与电源循环测试里，温路径失败会自动退回冷路径 | 缺省 0，等上板验证后再开 | 维护者决定 |
| 已断电保留内存再收到 D3 直接返回成功 | 系统的电源转换可能重复到达，重复断一次电没有意义 | 再执行一遍下电序列 | `[推断]` |
| 关 AS0 放在清缓存之后 | 与 `GpuQuiesce` 的步骤顺序相同；缓存写回时 AS0 还要能翻译 | 先关 AS0 再清缓存 | 代码 |
| 温重启的失败步骤只有五个 | 每一步对应一个可观察的硬件或固件动作，失败行能直接说明停在哪一步 | 只返回一个状态码 | 代码 |
