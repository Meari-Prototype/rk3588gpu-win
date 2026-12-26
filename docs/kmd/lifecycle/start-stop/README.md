---
id: KMD-LC-START
title: 启动、停止与撤销
paths:
  - driver/device.c
  - driver/core_hooks.h
  - driver/ddi.c
  - driver/hw.c
  - driver/core_state.c
  - driver/engine.c
  - driver/ddilevel.h
  - driver/pwrsave.h
  - driver/pwrsave_calc.c
  - driver/feature.c
  - test/hosttest_core.c
  - tools/board/startfail.ps1
---
# 启动、停止与撤销

本模块编排 GPU 的一次启用：从 PnP 送来设备对象，到适配器可以接受提交；停止、移除时按相反顺序拆掉。启动的每一步都可能失败，失败时在这里撤销已完成的步骤。

## 职责

- `AddDevice` 分配并初始化设备上下文。不访问硬件，不读参数。
- `StartDevice` 存回调表与句柄、取资源、建映射、读参数、建池、bringup。任一步失败就撤销并返回失败。
- `StopDevice` 停引擎、拆电，再放显示上下文、光圈段映射、池与映射。
- `RemoveDevice` 做最后的拆除，然后放引擎上下文、残留簿记、日志与设备上下文。
- `SetPowerState` 只做编排：D0 重走 bringup，D3 与关机走拆除。D0 与 D3 的两条路径见[设备电源状态](../../power/device-power-states/README.md)。
- `Unload` 收尾日志；`ResetDevice` 只记计数。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| PnP 入口与电源编排 | `KMD-LC-START-PNP` | 七个生命周期 DDI 的入口、参数检查、加锁与状态字段 | `driver/device.c` 的 `RkgDxgkAddDevice`、`RkgDxgkStartDevice`、`RkgDxgkStopDevice`、`RkgDxgkRemoveDevice`、`RkgDxgkUnload`、`RkgDxgkResetDevice`、`RkgDxgkSetPowerState` |
| 资源与启动参数 | `KMD-LC-START-RES` | 解析翻译后的资源表、映射 MMIO、定计时频率、读服务键参数、读故障注入开关 | `driver/device.c` 的 `GpuParseResources`、`GpuReadStartParams`、`GpuReadStartFailAt`、`GpuStartFailHit`、`GpuFailStart` |
| 启动序列与撤销 | `KMD-LC-START-BRING` | 六步 bringup、失败注入点、三层撤销 | `driver/device.c` 的 `GpuBringupLocked`、`GpuStartUnwindHwLocked`、`GpuStartFailExit`、`GpuReleaseHwLocked` |
| 拆除 | `KMD-LC-START-TEAR` | 按已到达的状态反序拆电、等锁上限、`BROKEN` 终点 | `driver/device.c` 的 `GpuQuiesce`、`GpuTeardownLocked`、`GpuShutdownTeardown`；`driver/hw.c` 的 `GpuEnterBroken` |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/device.c` | 本模块的主体：七个生命周期 DDI 与 bringup、拆除、资源解析、参数读取；`kRkgCoreHooks` 在 AddDevice 登记 |
| `driver/core_hooks.h` | 核心文件调显示、视频与 L4 的表 `RKG_CORE_HOOKS`（`device.c` 的 `kRkgCoreHooks` 在 AddDevice 登记） |
| `driver/hw.c` | `GpuEnterBroken`：拆除失败时转入 `BROKEN` 终点（不再访问寄存器、不下电、内存不放） |
| `driver/core_state.c` | `GpuStateName`：日志里 `HwState` 的名字 |
| `driver/ddi.c` | 包装 `RkgLogStartDevice`、`RkgLogStopDevice` 在生命周期 DDI 前后各做一件事（放行与关闭 VOP2 中断） |
| `driver/engine.c` | `RkgEngineInit`、`RkgEngineStart`、`RkgEngineForceStop`、`RkgEngineCleanup`：引擎上下文的建与放，引擎启停 |
| `driver/ddilevel.h` | `RkgDdiLevelName`：`add device` 行与 `start device` 行输出的级别名字 |
| `driver/pwrsave.h`、`driver/pwrsave_calc.c` | D0 与 D3 的选路纯函数，归[设备电源状态](../../power/device-power-states/README.md) |
| `driver/feature.c` | `RkgFeatureGetSystemInterface`、`RkgFeatureQueryOsEnabled`：`StartDevice` 里取系统特性接口与硬件调度握手 |
| `test/hosttest_core.c` | 不含本模块：生命周期 DDI 依赖硬件，只能上板测 |
| `tools/board/startfail.ps1` | 逐个注入点让启动失败、取回日志、核对撤销、恢复设备 |

## 依赖

- 依赖[上电与时钟](../../hw-access/power-clock/README.md)与[复位与缓存维护](../../hw-access/reset-cache/README.md)：bringup 与拆除的每一步都是它们的函数。
- 依赖[固件与 MCU](../../firmware/README.md)：第 4、5 步读固件、建地址空间、启动 MCU；回到 D0 从内存副本重装。
- 依赖[调度与提交](../../scheduling/README.md)：第 6 步启动引擎；强停引擎时回收组、关闭用户地址空间、停调度线程。
- 依赖[显存管理](../../memory/README.md)：启动时建池并建光圈段页表对象，拆除时释放。
- 依赖[显示输出](../../../display/README.md)：`StartDevice` 建显示上下文，包装层放行 VOP2 中断。
- 被[适配器能力报告](../adapter-caps/README.md)依赖：它读 `Started`，判断依赖硬件的查询能否应答；`StartDevice` 存下的 `DxgkDeviceHandle` 由它回填给 `PHYSICALADAPTERCAPS`。
- 依赖[故障与恢复](../../recovery/tdr/README.md)：停止、移除、D3 三个入口先调 `RkgTdrAbandon` 收回没有等到 `RestartFromTimeout` 的复位（引擎由 `RESETTING` 改为 `LOST`、清 `Tdr.Active`）。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 四个微模块的流程、十个注入点与撤销、加锁与 IRQL、设计选择 |
| [reference.md](reference.md) | `StartFailAt` 开关的效果、本模块的日志行、返回给系统的状态码 |
| [platform.md](platform.md) | 系统在启动失败、停止、移除时的行为 |
| [testing.md](testing.md) | 板上测试的步骤、判据与验证记录 |
| [troubleshooting.md](troubleshooting.md) | 现象、原因、检查方法、处理 |
