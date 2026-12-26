# 温断电与温重启的接口与日志

本文件列 D3 温断电与 D0 温重启的入口、返回值、失败步骤、开关、`HwState` 取值与日志行。步骤见 [design.md](design.md)。

- 文档号：`KMD-HIB-WARM`。

## 入口

| 项 | 内容 |
|---|---|
| 函数 | `static NTSTATUS GpuPowerSuspendLocked(PGPU_DEVICE Dev, PCSTR Why, PULONG StepOut)` |
| 调用者 | `RkgDxgkSetPowerState` 的 D3 非关机分支，持 `CtlLock`，PASSIVE |
| 前置条件 | `HwState` 为 `FW_RUNNING`（或已是 `OFF_KEPT`）、`HwOn` 为真、引擎可用或已挂起 |
| 作用范围 | 引擎挂起、停 MCU、清缓存、关 AS0、L2 下电、整卡断电；不释放组、VM、固件段、页表、池与镜像副本 |
| 幂等 | `HwState` 已是 `OFF_KEPT` 时不动寄存器，返回成功 |

固件那一步：

| 项 | 内容 |
|---|---|
| 函数 | 设备启停层的三个公共函数，原型在 `driver/rk3588gpu.h`：`NTSTATUS GpuFwPreReset(PGPU_DEVICE Dev, BOOLEAN OnHang, PULONG McuStatus)`、`NTSTATUS GpuMmuSuspend(PGPU_DEVICE Dev)`、`NTSTATUS GpuGpuSuspend(PGPU_DEVICE Dev, BOOLEAN Fast)` |
| 调用者 | `GpuPowerSuspendLocked`（`OnHang = FALSE`、`Fast = TRUE`），持 `CtlLock`，PASSIVE；冷拆除 `GpuQuiesce` 与整卡复位 `GpuFwResetHalt` 用同样三个 |
| 作用范围 | `GLB_HALT` 加 `MCU_CONTROL = DISABLE`、清缓存加 AS0 置 `UNMAPPED`、L2 下电加屏蔽清零与关 `HwOn`；`HwState` 记 `FW_LOADED` |
| 不做 | 不调 `GpuFwRelease`、不下电、不进 `BROKEN`：失败只返回状态码，由调用者退回冷路径 |

温重启的入口：

| 项 | 内容 |
|---|---|
| 选路 | 纯函数 `RkgPsWarmResumeRoute(HwState, EngState, WarmPower)`；`OFF_KEPT` 加 `SUSPENDED` 加开关非 0 才走温重启 |
| 入口 | `static NTSTATUS GpuWarmResumeLocked(PGPU_DEVICE Dev, PCSTR Why, PULONG StepOut)` |
| 调用者 | D0 编排 `GpuAdapterPowerUpLocked`（`RkgDxgkSetPowerState` 的 D0 分支与电源循环测试共用），持 `CtlLock`，PASSIVE |
| 硬件与固件 | `GpuHwUpLocked`（与冷 bringup 共用）：上电、软复位、L2 上电；随后 `GpuFwReloadAndStart` |
| 软件收尾 | `RkgEngineResume`：清 AS 槽分配记录、还原屏蔽、重开 `Eng->Rundown`、置回 `READY`、唤醒调度线程 |
| 失败退回 | `GpuTeardownLocked`：终止全部组、收回段、页表与池，再 `GpuBringupLocked(FromFile = FALSE)` |

## 返回值与失败步骤

| 返回 | 含义 | `StepOut` |
|---|---|---|
| `STATUS_SUCCESS` | 已断电并保留内存，或本来就在这个状态 | `RK3588GPU_STEP_DONE` |
| `STATUS_INVALID_DEVICE_STATE` | `HwState` 不是 `FW_RUNNING` 或 `HwOn` 为假；没访问寄存器 | `RK3588GPU_STEP_STATE` |
| 引擎挂起的错误 | 组挂起失败；引擎已退回可用 | `RK3588GPU_STEP_STATE` |
| 停 MCU 的错误 | `MCU_STATUS` 没到 HALT 或 `DISABLE` 超时 | `RK3588GPU_STEP_MCU_HALT` |
| 清缓存的错误 | 缓存写回超时 | `RK3588GPU_STEP_RESET` |
| 关 AS0 的错误 | `AS_COMMAND` 超时 | `RK3588GPU_STEP_AS_ENABLE` |
| L2 下电的错误 | `L2_PWRTRANS` 没清 | `RK3588GPU_STEP_L2` |
| 下电序列的错误 | 驱动侧 PMU/CRU 或 ACPI 的 `PWOF`/`CLKD` 失败 | `RK3588GPU_STEP_PRECHECK` 或 `RK3588GPU_STEP_ACPI` |

调用者失败后写一行 `E`，再调 `GpuTeardownLocked`。那一步不再看失败步骤：它对已挂起的组、已停的 MCU 与未释放的段都幂等。

温重启的返回与失败步骤（`StepOut` 用 `RKG_PS_WSTEP_*`）：

| 返回 | 含义 | `StepOut` |
|---|---|---|
| `STATUS_SUCCESS` | 硬件已重启、固件段已重拷、MCU 已运行、引擎回 `READY` | `RKG_PS_WSTEP_DONE` |
| `STATUS_INVALID_DEVICE_STATE` | 没有保留的固件段或镜像副本；没访问寄存器 | `RKG_PS_WSTEP_FW` |
| 上电的错误 | `GpuOpPowerOn` 失败，状态码与步骤码由它带出 | `RKG_PS_WSTEP_POWER_ON` |
| 软复位的错误 | 复位超时 | `RKG_PS_WSTEP_RESET` |
| L2 上电的错误 | `L2_PWRTRANS` 没清或 `L2_READY` 没起 | `RKG_PS_WSTEP_L2_ON` |
| 固件重装的错误 | AS0 使能、段重拷、`FW_START` 或全局初始化失败 | `RKG_PS_WSTEP_FW` |
| 引擎恢复的错误 | `RkgEngineResume` 拒绝，例如状态不是 `SUSPENDED` | `RKG_PS_WSTEP_ENGINE` |

步骤名（`RkgPsWarmStepName`）：

| 值 | 字符串 |
|---|---|
| 0 `RKG_PS_WSTEP_POWER_ON` | `power on` |
| 1 `RKG_PS_WSTEP_RESET` | `reset soft` |
| 2 `RKG_PS_WSTEP_L2_ON` | `l2 on` |
| 3 `RKG_PS_WSTEP_FW` | `firmware reload and start` |
| 4 `RKG_PS_WSTEP_ENGINE` | `engine resume` |
| 5 `RKG_PS_WSTEP_DONE` | `none` |

温重启失败后 `GpuAdapterPowerUpLocked` 写一行 `E`，再调 `GpuTeardownLocked` 收回保留的内存并终止全部组，最后走 `GpuBringupLocked` 冷 bringup。

## 开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|---|
| `WarmPower` | 服务键 `Parameters` 下 `REG_DWORD` | 0 = 冷路径；非 0 = 温路径（归一成 1） | 1 | `StartDevice` 的 `GpuReadStartParams` 读一次，之后不改 |
| `WarmPower` | `GPU_DEVICE.WarmPower` | 0 或 1 | 1 | 每次 `SetPowerState(D3)` 由 `RkgPsPowerRoute`、`SetPowerState(D0)` 由 `RkgPsWarmResumeRoute` 读 |

- 键不存在或类型不对：保持缺省 1，不写值。
- 启动日志：`start device: warm power <0|1> (WarmPower; 1 = suspend the groups and keep the memory on D3, 0 = the cold path)`。

## `HwState` 取值

| 值 | 名字 | 含义 | 何时出现 |
|---|---|---|---|
| 0 | `OFF` | 未上电，内存已收：绝不访问寄存器 | 冷路径拆除成功、启动前 |
| 1 | `ON` | 上电，MCU 未运行 | `POWER_ON` 成功 |
| 2 | `FW_LOADED` | 段已装，MCU 未运行 | `FW_LOAD` 成功、温断电停 MCU 后 |
| 3 | `FW_RUNNING` | MCU 已运行，全局接口已读 | `FW_START` 成功 |
| 4 | `BROKEN` | 停机失败，内存故意保留，需重启 | 冷路径失败 |
| 5 | `OFF_KEPT` | 断电且保留内存：寄存器不可访问，段、AS0 页表、池与镜像副本都在 | 温断电成功 |

`OFF_KEPT` 定义在 `driver/rk3588gpu_wddm.h`（`RKGPU_ESC_HW_OFF_KEPT`，驱动内部用别名 `RK3588GPU_HW_OFF_KEPT`），名字表在 `driver/core_state.c` 的 `GpuStateName`。

## 日志行

字符串用英文。选路、温路径与冷拆除的行以来由开头：`RkgDxgkSetPowerState` 写 `power D3`，电源循环测试（Escape 0x813）写 `power cycle`；下表按 `power D3` 写。温断电的步骤在 `<step>` 位置写 `RK3588GPU_STEP_*` 的数字，温重启的步骤用 `RKG_PS_WSTEP_*` 的名字。温路径每步一行，另有引擎与固件模块自己的行。

| 情形 | 行 | 级别 |
|---|---|---|
| 选中温路径 | `power D3: D3: warm path (WarmPower <n>), HwState <name>, power path <n>` | `I` |
| 温断电开始 | `power D3: warm suspend: HwState <name>, power path <n>` | `I` |
| 已断电保留内存 | `power D3: already off with the memory kept (HwState OFF_KEPT): nothing to do` | `I` |
| 条件不满足 | `power D3: warm suspend needs HwState FW_RUNNING and HwOn; now HwState <name>, HwOn <0\|1>` | `E` |
| 第 1 步 | `power D3: step 1/4 engine suspended: <k> group(s) kept, <m> AS slot(s) unbound, HwState <name>` | `I` |
| 第 2 步：发 GLB_HALT 后等 MCU 停在 HALT（1 s） | `mcu: halt <done\|TIMEOUT (1 s)>, MCU_STATUS <n> (<name>), halt_status <hex>`（`halt_status` 按 `%#x` 写出） | 成功 `I`，超时 `E` |
| 第 2 步：写 MCU_CONTROL = DISABLE 后等 MCU 停在 DISABLED | `mcu: MCU_CONTROL = DISABLE <done\|TIMEOUT>, MCU_STATUS <n> (<name>)` | 成功 `I`，超时 `E` |
| 第 2 步：AS0 置为 UNMAPPED | `mmu: AS0 -> UNMAPPED <done\|FAILED> (status 0x<status>)` | 成功 `I`，失败 `E` |
| 第 2 步：AS0 置为 UNMAPPED 之后清缓存成功 | `mmu: AS0 disable: flush caches (GPU_CMD <hex>) done, status <hex>`；清缓存超时时不写这一行，超时行由 `GpuDevFlushCaches` 写出 | `I` |
| 第 2 步完成 | `power D3: step 2/4 MCU halted (MCU_STATUS <n>), AS0 off, caches flushed: HwState <name>`（在上面四行之后写出） | `I` |
| 第 3 步 | `power D3: step 3/4 L2 off, interrupts masked: HwState <name>` | `I` |
| 第 4 步 | `power D3: step 4/4 GPU power off, HwState OFF_KEPT (power off, memory kept: firmware sections, AS0 page tables, pool and the image copy), PMU 290=<hex>` | `I` |
| 任一步失败 | `power D3: warm suspend FAILED: last step '<name>' status 0x<status> step <step>: falling back to the cold teardown, which frees the kept memory` | `E` |
| 温路径没选中（开关为 0 除外） | `power D3: D3: warm path not taken: <reason> (action <n>, engine <n>, HwState <name>, WarmPower <n>)`，`<reason>` 是 `cold (engine not ready)`、`cold (hardware not running)` 或 `cold (shutdown action)`（关机系在 `RkgDxgkSetPowerState` 里先分去 `GpuShutdownTeardown`，现行驱动不写出这一种） | `I` |
| 冷拆除前（选路没选中，或温断电失败后退回） | `power D3: D3: cold teardown, HwState <name>, power path <n>`；开关为 0 时只有这一行，不写上一行 | `I` |
| 温重启开始 | `power D0: warm resume: HwState <name>, engine <n>, <k> group(s) kept, <m> VM(s) unbound` | `I` |
| 硬件与固件起来（上电、软复位、L2 上电，用原页表启用 AS0、重拷全部段并启动 MCU） | `power D0: warm resume: GPU up, firmware sections reloaded, MCU running (HwState <name>)` | `I` |
| 温重启成功 | `power D0: warm resume OK (<k> group(s) kept, <m> VM(s))` | `I` |
| 温重启失败 | `power D0: warm resume FAILED at <步骤名> status 0x<status>: reclaiming the kept memory before the cold bringup` | `E` |
| 已挂起时 ENGINE 属性 IOCTL 进不来 | `engine: ENGINE attribute entry refused: engine is SUSPENDED, not Ready; only resume makes it usable (refusal #1, this reason is logged once, later refusals are counted)` | `W` |
| 已挂起时渲染段 Escape 进不来 | `escape: render engine entry refused: engine is SUSPENDED, not Ready; this code needs a running engine, only resume makes it usable (refusal #1, this reason is logged once, later refusals are counted)` | `W` |
| 引擎入口被拒（状态是 `READY` 而 rundown 已收掉） | `engine: <入口> entry refused: state is <状态名> but the rundown is completed; the suspend closed it at ExWaitForRundownProtectionRelease and only a start or a resume re-opens it, so every entry stays refused until then (refusal #1, this reason is logged once, later refusals are counted)` | `W` |
| 收回保留的内存 | `power D0: kept memory released, HwState <name>, image copy <n> bytes kept for the cold bringup` | `I` |
| 保留内存但走不了温重启 | `power D0: warm resume not taken: <reason>; reclaiming the kept memory before the cold bringup` | `W` |

原因串（`RkgPsPowerRouteName`）：

| 值 | 字符串 |
|---|---|
| 0 `RKG_PS_POWER_WARM` | `warm` |
| 1 `RKG_PS_POWER_COLD_ACTION` | `cold (shutdown action)` |
| 2 `RKG_PS_POWER_COLD_SWITCH` | `cold (WarmPower 0)` |
| 3 `RKG_PS_POWER_COLD_ENGINE` | `cold (engine not ready)` |
| 4 `RKG_PS_POWER_COLD_HW` | `cold (hardware not running)` |

温重启的原因串（`RkgPsWarmResumeRouteName`）：

| 值 | 字符串 |
|---|---|
| 0 `RKG_PS_RESUME_WARM` | `warm` |
| 1 `RKG_PS_RESUME_COLD_SWITCH` | `cold (WarmPower 0)` |
| 2 `RKG_PS_RESUME_COLD_STATE` | `cold (HwState not OFF_KEPT)` |
| 3 `RKG_PS_RESUME_COLD_ENGINE` | `cold (engine not suspended)` |

引擎入口的放行判定（`RkgPsEntryGate`，0xC00 Escape、ENGINE 属性与 QAI 查询三处共用一份）：

| 值 | 字符串 | 条件 |
|---|---|---|
| 0 `RKG_PS_GATE_OK` | `ok` | 引擎 `READY` 且 rundown 可用 |
| 1 `RKG_PS_GATE_REF_STATE` | `refused (engine not Ready)` | 引擎不是 `READY`：已挂起、复位中、故障、已停 |
| 2 `RKG_PS_GATE_REF_RUNDOWN` | `refused (rundown completed)` | 引擎是 `READY` 但 rundown 已收掉 |

- 判定顺序固定：状态、然后 rundown。挂起在置 `SUSPENDED` 之后才收 rundown，两个条件同时不合格时报状态，`engine: ENGINE attribute entry refused: engine is SUSPENDED...` 这类行才不会消失。
- rundown 已收掉是温重启没有重开 rundown 的征状，处理见 [troubleshooting.md](troubleshooting.md)。

## 计数器

本模块没有新计数器。组与 AS 槽的计数在引擎挂起里（`Eng->WStat.Suspends`、`Eng->PsSuspendedGroups`、`Eng->PsUnboundVms`），见[任务组的全部挂起与恢复](../group-suspend/reference.md)。

## 与冷路径的日志差别

- 温路径没有 `engine: stop (power D3) ...`、`sched: engine stop: <n> groups terminated`、`mem: pool reset ...` 与 `quiesce (power D3) ...` 这些行。
- 温路径的 `quiesce` 由第 2 步的 `mcu: halt`、`mcu: MCU_CONTROL = DISABLE`、`mmu: AS0 -> UNMAPPED`、`mmu: AS0 disable: flush caches` 四行与四行 `power D3: step` 取代。
- 温重启成功时没有 `bringup (power D0)` 的 `fw load` 与 `fw start` 两步，由 `power D0: warm resume: GPU up, firmware sections reloaded, MCU running` 与 `engine: resumed` 取代；失败时先有 `power D0: warm resume FAILED ...` 与 `power D0: kept memory released ...`，随后是 `bringup (power D0)`。
- 两条路径都有 `power: uid 0x… -> D3 (action …), from D…, HwState …, engine …` 这一行，它在分支之前写。
