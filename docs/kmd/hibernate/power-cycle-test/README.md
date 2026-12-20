---
id: KMD-HIB-CYCLE
title: 电源循环测试入口
paths:
  - driver/device.c
  - driver/escape.c
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_ioctl.h
  - driver/pwrsave_calc.c
  - driver/pwrsave.h
  - driver/rk3588gpu.h
  - test/hosttest_core.c
---
# 电源循环测试入口

系统不休眠时，用户态可以用诊断类 Escape `0x813` 让 GPU 做一次断电再上电。温模式复用 D3 温断电与 D0 温重启，冷模式复用冷拆除与冷 bringup。入口只在服务键 `Parameters` 下 `PowerCycleTest` 为 1 时受理，缺省 0 一律拒绝。

这个入口让温路径不依赖系统休眠也能在开发板上验证。断电期间到达的提交仍然入队，恢复后由调度线程绑回并推出。入口不删设备、不改 `Dev->PowerState`，循环结束时设备仍在 D0。

## 职责

- 负责：校验开关、`OffMs`、`Mode`、`HwState` 与引擎状态，拒绝时写原因。
- 负责：把一次循环的三段串起来：断电、按 `OffMs` 停留、重启。
- 负责：回参：整体结果、三段用时、挂起与终止的组数、两端的 `HwState`。
- 负责：冷模式下旧组的冷丢失标志、上报顺序与失败时的收尾。
- 不负责：逐槽挂起组、清 L2/LSC、解绑离槽，归[任务组的全部挂起与恢复](../group-suspend/README.md)。
- 不负责：温断电四步与温重启五步，归[温断电与温重启](../warm-power/README.md)。
- 不负责：冷路径的引擎强停、`GpuQuiesce`、`GpuFwRelease`，归[启动、停止与撤销](../../lifecycle/start-stop/README.md)与[固件重载](../../firmware/reload/README.md)。
- 不负责：注册表参数的读取与缺省值，归[注册表参数](../../diagnostics/registry/README.md)。
- 不负责：Escape 信封、权限与码表，归[诊断类 Escape](../../diagnostics/diag-escapes/README.md)。
- 不负责：连续提交与断言的冒烟循环，归 `kmtsmoke` 所在的工具模块。

本模块只做“把一次断电与上电串起来、计时、报告结果”。挂起哪些组、断电做几步、怎么重启，都由上面的模块决定。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 入口与一次循环 | `KMD-HIB-CYCLE-ENTRY` | 取锁、判定开关与参数、数在槽组、按模式断电与重启、回写结果与日志 | `driver/device.c` 的 `RkgPowerCycleTest`；`driver/escape.c` 的 `0x813` 分支；`driver/pwrsave_calc.c` 的 `RkgPsPowerCycleCheck`、`RkgPsPowerCycleReasonName` |
| 冷模式与冷丢失上报 | `KMD-HIB-CYCLE-COLD` | 冷路径是否给旧组置冷丢失标志、之后的提交怎么处理、退役表按什么顺序上报故障与完成 | `driver/pwrsave_calc.c` 的 `RkgPsColdLostMark`、`RkgPsRetireReportPlan`；`driver/submit.c` 的 `RkgReportTrackFaultLocked`、`RkgRetireAdvanceLocked`；`driver/group.c` 的 `RkgSchedKillAll` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 逐槽挂起组、清 L2/LSC、解绑离槽 | [任务组的全部挂起与恢复](../group-suspend/README.md) |
| 温断电四步与温重启五步 | [温断电与温重启](../warm-power/README.md) |
| 冷路径的引擎强停、`GpuQuiesce`、`GpuFwRelease` | [启动、停止与撤销](../../lifecycle/start-stop/README.md)、[固件重载](../../firmware/reload/README.md) |
| 注册表参数的读取与缺省值 | [注册表参数](../../diagnostics/registry/README.md) |
| Escape 信封、权限与码表 | [诊断类 Escape](../../diagnostics/diag-escapes/README.md) |
| 跨循环的连续提交与断言 | `kmtsmoke -powercycle`（工具模块） |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/device.c` | `RkgPowerCycleTest`：取 `CtlLock`、判定、断电、停留、重启、回写结果与日志；`GpuReadStartParams` 读 `PowerCycleTest`。 |
| `driver/escape.c` | `0x813` 的分发分支：取入参、取出参、调执行体，信封 `status` 恒为成功。 |
| `driver/rk3588gpu_wddm.h` | 码表行 `0x813`；入参 `rkgpu_esc_power_cycle_in`、出参 `rkgpu_esc_power_cycle_out`、模式、`OffMs` 上限与 `Result.Step` 取值。 |
| `driver/rk3588gpu_ioctl.h` | 驱动内部使用的别名 `RK3588GPU_POWER_CYCLE_IN`、`RK3588GPU_POWER_CYCLE_OUT` 与 `RK3588GPU_PC_*`。 |
| `driver/pwrsave_calc.c` | 纯判定 `RkgPsPowerCycleCheck` 与原因名 `RkgPsPowerCycleReasonName`；冷丢失标志判定 `RkgPsColdLostMark` 与上报顺序 `RkgPsRetireReportPlan`。 |
| `driver/pwrsave.h` | `RKG_PS_PC_*` 原因码与 `RKG_PS_PC_OFF_MS_MAX`；冷丢失与上报顺序的取值。 |
| `driver/rk3588gpu.h` | `GPU_DEVICE.PowerCycleTest` 与执行体原型。 |
| `test/hosttest_core.c` | 主机单测 `KMD-HIB-CYCLE pscycle`、`KMD-HIB-CYCLE coldlost`。 |

## 依赖

- 依赖[温断电与温重启](../warm-power/README.md)：温模式的断电与重启直接调它的两个入口，不另写一套硬件步骤。
- 依赖[任务组的全部挂起与恢复](../group-suspend/README.md)：引擎挂起期间提交只入待发队列，恢复后按 `RESUME` 绑回。
- 依赖冷路径的 `GpuTeardownLocked` 与 `GpuBringupLocked`：冷模式直接复用，行为与 D3、D0 的冷路径相同。
- 锁与 D3、D0 相同：`CtlLock` → 硬件门独占 → 调度锁，全程 PASSIVE。
- 被用户态工具依赖：`kmtsmoke -powercycle` 与 `-coldcycle` 按码表打包 `0x813`。

## 本目录文件

- [design.md](design.md)：一次循环的顺序、两种模式、拒绝顺序、冷丢失的判定与上报顺序、锁与设计选择。
- [reference.md](reference.md)：Escape `0x813` 的权限、入参、回参、开关、日志行与原因串。
- [testing.md](testing.md)：主机单测覆盖表与板上原值、命令、开发板判据、验证记录。
- [troubleshooting.md](troubleshooting.md)：拒绝、锁定超时、冷拆除没到 `OFF` 与水位的判读。

## 术语

| 术语 | 指代 |
|---|---|
| 电源循环 | 一次断电、停留、再上电的完整过程 |
| 温模式 | `Mode` 0：复用 D3 温断电与 D0 温重启，内存与组保留 |
| 冷模式 | `Mode` 1：复用冷拆除与冷 bringup，组全部终止、内存收回再重装 |
| 冷丢失 | 冷路径终止的旧组丢了执行状态；之后的提交不执行，按 fence 报一次 `DMA_PAGE_FAULTED` 故障 |
| 停留 | 断电后等待 `OffMs` 毫秒再上电 |
| 拒绝 | 开关、参数或状态不允许，循环没有开始；原因写日志 |
