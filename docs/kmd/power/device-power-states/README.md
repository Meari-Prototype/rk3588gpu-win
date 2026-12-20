---
id: KMD-PWR-DPWR
title: 设备电源状态
paths:
  - driver/device.c
  - driver/pwrsave_calc.c
  - driver/ddi.c
  - driver/dispout_child.c
  - driver/engine.c
  - driver/group.c
---
# 设备电源状态

本模块处理 `DxgkDdiSetPowerState`：D3 让整卡断电，D0 把 GPU 重新装上，关机前的 D3 另有一条有等锁上限的拆除。D3 与 D0 各有温、冷两条路径：温路径保留内存，冷路径收回内存。

调用的启动与拆除序列归[启动、停止与撤销](../../lifecycle/start-stop/README.md)，本模块只管电源状态怎么分。

## 职责

- 只处理显示适配器本身的请求。`DeviceUid` 不是 `DISPLAY_ADAPTER_HW_ID` 时转给显示侧做显示器上下电，返回成功。
- D3（含 D1、D2）分两条路径：
  - 温路径：挂起组、停 MCU、关 AS0、L2 下电、整卡断电，内存全部保留，`HwState` 记 `OFF_KEPT`。
  - 冷路径：持 `CtlLock` 强停引擎、拆电、收回固件段与页表，留下主机侧镜像副本。
  - 温路径任一步失败时退回冷路径。
- D0 分两条路径：
  - 温重启：`HwState` 是 `OFF_KEPT`、引擎已挂起、开关 `WarmPower` 非 0 时，上电、软复位、L2 上电、重装并启动固件、恢复引擎。
  - 冷 bringup：其余情况；`HwState` 为 `OFF_KEPT` 时先收回保留的内存（`GpuTeardownLocked`），再从镜像副本重装，不读文件。
- 关机前的 D3：等 `CtlLock` 最多 5 s，无法取得就跳过硬件拆除；仍落盘并写 `SavedLog`。
- D0 期间不新开日志文件，结束时补落一次。

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 上电、下电、设频率的寄存器序列与超时 | [上电与时钟](../../hw-access/power-clock/README.md) |
| 停 MCU、清缓存、L2 下电的硬件步骤 | [复位与缓存维护](../../hw-access/reset-cache/README.md) |
| 从镜像副本重装固件、副本的寿命 | [固件重载](../../firmware/reload/README.md) |
| 强停引擎时回收组、关闭用户地址空间 | [调度与提交](../../scheduling/README.md) |
| 组挂起保留、地址空间槽解绑与恢复 | [任务组的全部挂起与恢复](../../hibernate/group-suspend/README.md) |
| 温断电四步与温重启五步的细节 | [温断电与温重启](../../hibernate/warm-power/README.md) |
| 选哪个运行频率 | [运行频率](../clock-rate/README.md) |
| 空闲时关电 | [运行时电源组件](../runtime-pm/README.md)、[着色器核心空闲关电](../core-idle/README.md) |
| 系统睡眠与休眠的固件前提与恢复 | [系统睡眠与休眠](../../hibernate/platform/README.md) |
| 显示器子设备的电源硬件动作 | [显示器电源](../../../display/monitors/monitor-power/README.md)。本模块只把请求转过去 |

## 代码位置

| 位置 | 内容 |
|---|---|
| `driver/device.c` | `RkgDxgkSetPowerState`、`GpuBringupLocked`、`GpuTeardownLocked`、`GpuPowerSuspendLocked`、`GpuWarmResumeLocked`、`GpuReleaseHwLocked`、`GpuShutdownTeardown`、`GpuQuiesce` |
| `driver/pwrsave_calc.c` | 选路纯函数 `RkgPsPowerRoute`、`RkgPsWarmResumeRoute` 与它们的名字 |
| `driver/ddi.c` | 表项指向包装 `RkgLogSetPowerState`：它调本体 `RkgDxgkSetPowerState`，返回后补一行 `ddi: SetPowerState`（带返回码） |
| `driver/dispout_child.c` | `RkgDispChildPower`，子设备电源请求转给显示侧 |
| `driver/engine.c`、`driver/group.c` | 拆除调的 `RkgEngineForceStop`：停调度线程、收全部组、关用户地址空间 |

## 依赖

- 依赖[上电与时钟](../../hw-access/power-clock/README.md)与[复位与缓存维护](../../hw-access/reset-cache/README.md)：bringup 与拆除的每一步都是它们的函数。
- 依赖[固件重载](../../firmware/reload/README.md)：D0 用 `GpuFwLoadFromImageCopy`。没有副本时失败，不退回读文件。
- 依赖[任务组的全部挂起与恢复](../../hibernate/group-suspend/README.md)：温断电先挂起全部在槽组，温重启把它们绑回槽。
- 被 `DxgkDdiSetPowerState` 调用，IRQL 是 PASSIVE，见[启动与电源回调的 IRQL](../../../external/dxgkrnl/adapter-startup.md#启动与电源回调的%20IRQL)。

## 测试

选路与失败处理是纯函数，主机自测逐条覆盖；系统调用的 D0 与 D3 只能上板验证。

| 项 | 内容 |
|---|---|
| 覆盖 | `RkgPsPowerRoute` 的五个返回值、`RkgPsWarmResumeRoute` 的四个返回值与原因名、温重启五步的失败步骤名与状态码 |
| 组名 | `KMD-HIB-WARM pswarm`、`KMD-HIB-WARM pwresume` |
| 命令 | `pwsh -NoProfile -File test\run-core.ps1` |
| 判据 | 两个小节都 `0 failed`，末行 `RESULT: PASS`，退出码 0 |

- `H27` 把 `ActionType` 0～8 各输入一遍，核对 4～6（关机系）一律为关机路径；开关的 0、1 与 `0xFFFFFFFF`，引擎五态与 `HwState` 六态各输入一遍，核对退回冷路径的原因与判定顺序。
- `H28` 核对 D0 选路的三条判据与四个原因名；五个失败步骤（上电、软复位、L2 上电、固件重装与启动、引擎恢复）各输入一次状态码，核对原样带出并退回冷 bringup。
- 板上判据：D3 出现 `power: uid 0xffffffff -> D3 (action 3), from D0, HwState FW_RUNNING, engine 1`，随后是所选路径的一行；温路径以 `power D3: step 4/4 GPU power off, HwState OFF_KEPT …` 收尾，冷路径以 `quiesce (power D3): done, HwState OFF` 与 `power D3: host-side firmware image copy (282624 bytes) kept for a D0 reload` 收尾。
- 温重启的板上判据是 `power D0: warm resume: HwState OFF_KEPT, engine 4, N group(s) kept, M VM(s) unbound`，之后跟一行 `power D0: warm resume OK (… group(s) kept, … VM(s))`。
- 开发板实测（系统休眠前的 D3，冷路径）：拆除完成，`quiesce (power D3): done, HwState OFF`，主机侧镜像副本 282624 字节保留；显示侧两个口先收到各自的 D3 请求。D0 没有出现。重启前后 `SavedLog` 相同，没有 `shutdown:` 与 `power:` 行。
- 开发板实测（电源循环测试入口，温路径）：断电与重启各执行多次，`step 1/4` 到 `step 4/4` 齐全，`OFF_KEPT` 之后是 `warm resume: HwState OFF_KEPT, engine 4, 1 group(s) kept, 1 VM(s) unbound`。
- 限制：D3 与 D0 的温路径没有系统调用下的板上记录。

## 本目录文件

- `design.md`：两条路径每步做什么、D3 保留与失效的对象、锁与失败处理、设计选择。
- `reference.md`：入参与返回码、日志行、开关、计数器。
