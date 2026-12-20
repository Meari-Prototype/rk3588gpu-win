---
id: KMD-HIB-WARM
title: 温断电与温重启
paths:
  - driver/device.c
  - driver/engine.c
  - driver/fw.c
  - driver/mmu.c
  - driver/hw.c
  - driver/pwrsave_calc.c
  - driver/pwrsave.h
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_ioctl.h
  - driver/rk3588gpu.h
  - test/hosttest_core.c
---
# 温断电与温重启

系统让 GPU 进 D3 时，驱动可以不断开内存：任务组挂起保留，固件段、AS0 页表、GPU 侧内存池与主机侧镜像副本都留在原处，只停 MCU、关 AS0、L2 下电、断整卡电。`HwState` 记“断电且保留内存”（`OFF_KEPT`，值 5）。回到 D0 时只重启硬件，组按 `RESUME` 绑回槽。任一步失败退回冷路径：终止全部组、收回段、页表与池。

开关 `WarmPower` 缺省 1；写 0 时 D3 与 D0 都采用冷路径。温路径与冷路径共用同一套固件重载代码：D0 的暖路径用原页表重拷段内容，冷路径从镜像副本重装；两者的分工见[固件重载](../../firmware/reload/README.md)，本模块只写编排。

## 职责

- 负责：D3 之前判采用温路径还是冷路径：`ActionType`、引擎状态、`HwState`、开关四个入参定结果。
- 负责：温断电的顺序：引擎挂起、停 MCU、清缓存、关 AS0、L2 下电、整卡断电，内存全部保留。
- 负责：温重启的顺序：上电、软复位、L2 上电、固件重装与启动、引擎恢复。
- 负责：失败时把失败步骤与状态码写进日志，并退回冷路径。
- 负责：温路径与冷路径的内存边界：哪些对象保留、哪些在回退时收回。
- 不负责：逐槽挂起组、清 L2/LSC、解绑离槽，归[任务组的全部挂起与恢复](../group-suspend/README.md)。
- 不负责：用户 AS 槽的解绑与恢复，归[进程地址空间](../../memory/process-vm/README.md)。
- 不负责：停 MCU 之后的固件生命周期、软复位、L2 上电、段重拷，归[固件重载](../../firmware/reload/README.md)与[复位与缓存维护](../../hw-access/reset-cache/README.md)。
- 不负责：组终止、`RkgVmReleaseAllAs`、调度线程退出，归引擎强停 `RkgEngineStopLocked`（冷路径）。
- 不负责：段在 D3 的保留标志，归[段的保留标志](../segment-flags/README.md)。
- 不负责：系统不休眠时触发一次温断电与温重启，归[电源循环测试入口](../power-cycle-test/README.md)。
- 不负责：休眠映像与 PSCI 关机，归[休眠平台前提](../platform/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 选路与开关 | `KMD-HIB-WARM-ROUTE` | D3 与 D0 的选路、原因名、温重启的步骤名与结果、引擎入口的放行判定；启动时读开关 | `driver/pwrsave_calc.c` 的 `RkgPsPowerRoute`、`RkgPsWarmResumeRoute`、`RkgPsWarmStepName`、`RkgPsWarmResumeOutcome`、`RkgPsEntryGate`；`driver/device.c` 的 `GpuReadStartParams` 与 `RkgDxgkSetPowerState` 的两个分支 |
| 温断电 | `KMD-HIB-WARM-OFF` | 引擎挂起、停 MCU、清缓存、关 AS0、L2 下电、整卡断电，`HwState` 记 `OFF_KEPT` | `driver/device.c` 的 `GpuPowerSuspendLocked`；`driver/fw.c` 的 `GpuFwPreReset`、`driver/mmu.c` 的 `GpuMmuSuspend`、`driver/hw.c` 的 `GpuGpuSuspend` |
| 温重启 | `KMD-HIB-WARM-ON` | 上电、软复位、L2 上电、重拷段并启动 MCU、恢复引擎；失败时收回保留的内存 | `driver/device.c` 的 `GpuWarmResumeLocked`、`GpuHwUpLocked`、`GpuTeardownLocked`；`driver/fw.c` 的 `GpuFwReloadAndStart` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 逐槽挂起组、清 L2/LSC、解绑离槽 | [任务组的全部挂起与恢复](../group-suspend/README.md) |
| 用户 AS 槽的解绑与恢复 | [进程地址空间](../../memory/process-vm/README.md) |
| 停 MCU、软复位、L2 上电、重拷全部段 | [固件重载](../../firmware/reload/README.md) |
| 组终止、`RkgVmReleaseAllAs`、调度线程退出 | 引擎强停 `RkgEngineStopLocked`（冷路径，本模块不改） |
| 段在 D3 的保留标志 | [段的保留标志](../segment-flags/README.md) |
| 系统不休眠时触发一次温断电与温重启 | [电源循环测试入口](../power-cycle-test/README.md) |
| 休眠映像与 PSCI 关机 | [休眠平台前提](../platform/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/device.c` | `GpuPowerSuspendLocked`：温断电四步与幂等；`GpuWarmResumeLocked`：温重启接上固件与引擎；`GpuAdapterPowerDownLocked`、`GpuAdapterPowerUpLocked`：D3 与 D0 的编排，按纯函数选路、失败时经 `GpuTeardownLocked` 收回保留的内存，`RkgDxgkSetPowerState` 与电源循环测试共用；`GpuReadStartParams` 读 `WarmPower`。 |
| `driver/engine.c` | `RkgEngineSuspend`、`RkgEngineResume`：组挂起保留、解绑用户 AS 槽、收起与重开 `Eng->Rundown`、还原屏蔽、置回 `READY`。 |
| `driver/fw.c` | `GpuFwPreReset`：`GLB_HALT` 并停 MCU，段与页表保留；`GpuFwReloadAndStart`：以原页表重拷全部段并启动。`driver/mmu.c` 的 `GpuMmuSuspend` 清缓存并关 AS0，`driver/hw.c` 的 `GpuGpuSuspend` 给 L2 下电。 |
| `driver/pwrsave_calc.c` | 纯判定 `RkgPsPowerRoute`、`RkgPsWarmResumeRoute`、`RkgPsEntryGate`，步骤名 `RkgPsWarmStepName` 与结果 `RkgPsWarmResumeOutcome`。 |
| `driver/pwrsave.h` | `RKG_PS_HW_*`、`RKG_PS_ACTION_*`、`RKG_PS_POWER_*`、`RKG_PS_RESUME_*`、`RKG_PS_WSTEP_*`、`RKG_PS_GATE_*` 与纯函数原型。 |
| `driver/rk3588gpu_wddm.h` | `RKGPU_ESC_HW_OFF_KEPT`（5）与其余五个 `HwState` 取值；`driver/rk3588gpu_ioctl.h` 的 `RK3588GPU_HW_*` 是它们的别名。 |
| `driver/rk3588gpu.h` | `GPU_DEVICE.WarmPower`；`GpuFwPreReset`、`GpuMmuSuspend`、`GpuGpuSuspend` 的原型。 |
| `test/hosttest_core.c` | 主机单测 `KMD-HIB-WARM pswarm`、`KMD-HIB-WARM pwresume`、`KMD-HIB-WARM psentry`。 |

## 依赖

- 依赖[任务组的全部挂起与恢复](../group-suspend/README.md)：温断电先挂起组、解绑用户 AS 槽，再停 MCU。
- 依赖[固件重载](../../firmware/reload/README.md)的 `GpuFwReloadAndStart`：温重启用它以原页表重拷全部段并启动 MCU。
- 依赖[复位与缓存维护](../../hw-access/reset-cache/README.md)：`GpuMcuHaltAndDisable`、`GpuFlushCaches`、`GpuL2Power`。
- 被 `RkgDxgkSetPowerState` 的 D3 分支与 D0 分支调用：D3 进温断电，D0 进温重启，失败都退回冷路径。
- 锁序与冷路径相同：`CtlLock` → 硬件门独占 → 调度锁。

## 本目录的文件

- [design.md](design.md)：三条微模块的做法、选路表、保留与收回的边界、失败退回、锁与设计选择。
- [reference.md](reference.md)：入口、返回值与失败步骤、日志行、开关、`HwState` 取值。
- [testing.md](testing.md)：主机单测覆盖表与板上原值、命令、开发板判据、验证记录。
- [troubleshooting.md](troubleshooting.md)：温循环之后渲染入口被拒的现象、原因与处理。

## 术语

| 术语 | 指代 |
|---|---|
| 温路径 | D3 时保留内存地断电；D0 时只重启硬件 |
| 冷路径 | 终止全部组，收回固件段、AS0 页表与内存池的拆除路径 |
| 温断电 | `GpuPowerSuspendLocked`：挂起引擎、停 MCU、关 AS0、L2 下电、整卡断电 |
| 温重启 | `GpuWarmResumeLocked`：上电、软复位、L2 上电（`GpuHwUpLocked`）、重装段、启动 MCU、恢复引擎；失败先收回内存再走冷 bringup |
| 断电且保留内存 | `HwState` 的值 5（`OFF_KEPT`）：寄存器不可访问，内存仍是断电前的内容 |
| 镜像副本 | 主机侧保留的固件文件内容（`Fw.Image`），D0 的冷路径从它重装 |
