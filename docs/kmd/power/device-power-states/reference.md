# 设备电源状态的接口与日志

本文件写这个 DDI 的入参、返回码、日志行、开关与计数器。

## 接口

`DxgkDdiSetPowerState(hAdapter, DeviceUid, DevicePowerState, ActionType)`，PASSIVE `[SDK: dispmprt.h:2316-2326]`。

| 参数 | 取值 | 处理 |
|---|---|---|
| `DeviceUid` | `DISPLAY_ADAPTER_HW_ID` | 本模块处理 |
| `DeviceUid` | 其它 | 转给显示侧做显示器上下电，返回成功 |
| `DevicePowerState` | `PowerDeviceD0` | `HwState` 是 `OFF_KEPT`、引擎已挂起、开关非 0 时走温重启；否则走 bringup |
| `DevicePowerState` | `PowerDeviceD1`、`PowerDeviceD2`、`PowerDeviceD3` | 都按 D3 处理 |
| `ActionType` | `PowerActionShutdown`、`PowerActionShutdownReset`、`PowerActionShutdownOff` | 走 `GpuShutdownTeardown`，不看 `WarmPower` |
| `ActionType` | 其它，且 `WarmPower` 非 0、引擎可用或已挂起、`HwState` 为 `FW_RUNNING` 或 `OFF_KEPT` | 走 `GpuPowerSuspendLocked`（温路径） |
| `ActionType` | 其它，但上面任一条件不成立 | 走 `GpuTeardownLocked`（冷路径） |

| 情形 | 返回 |
|---|---|
| 正常 | `STATUS_SUCCESS` |
| D0 时 bringup 或温重启失败 | 失败那一步的错误码，`PowerState` 不变 |
| D0 时 MMIO 没有映射 | `STATUS_SUCCESS`，只记一行警告 |
| `MiniportDeviceContext` 为 NULL | `STATUS_INVALID_PARAMETER` |

- 拆除失败不返回错误码，驱动自己进 `BROKEN`。

## 日志行

本体先记自己的行，包装在本体返回之后补一行带返回码的。

| 行 | 含义 |
|---|---|
| `ddi: SetPowerState uid 0x… power state … (D…) action … -> 0x…` | 包装的进出记录 |
| `power: uid 0x… -> D… (action …), from D…, HwState …, engine …` | 状态切换起点 |
| `power: D0 before StartDevice mapped the GPU: nothing to do` | D0 时没有 MMIO |
| `power D0: warm resume: HwState …, engine …, … group(s) kept, … VM(s) unbound` | 温重启开始 |
| `power D0: warm resume OK (… group(s) kept, … VM(s))` | 温重启成功，组按 `RESUME` 绑回 |
| `power D0: warm resume FAILED at … status 0x…: reclaiming the kept memory before the cold bringup` | 温重启失败，随后收回保留的内存并走冷 bringup |
| `power D0: warm resume not taken: …; reclaiming the kept memory before the cold bringup` | 有保留内存但走不了温重启，先收回再走冷 bringup |
| `power D0: kept memory released, HwState …, image copy … bytes kept for the cold bringup` | 收回保留的段、页表与池 |
| `fw: warm restart: power on, soft reset, L2 on, reload all sections from the kept section pool and start the MCU` | 温重启的硬件与固件一段 |
| `fw: warm restart: done, HwState …, MCU_STATUS …` | 温重启的硬件与固件一段结束 |
| `power D3: D3: cold teardown, HwState …, power path …` | 冷拆除前：选路没选中温断电（含开关为 0），或温断电失败后退回冷拆除。电源循环测试（Escape 0x813）走同一段编排，这段编排写的各行（本行与下面的温路径、四步、温断电失败、温路径没选中各行）前缀换成 `power cycle:` |
| `power D3: D3: warm path (WarmPower …), HwState …, power path …` | 温路径断电前 |
| `power D3: step 1/4 …` 到 `power D3: step 4/4 GPU power off, HwState OFF_KEPT …` | 温路径四步各一行，末行写 `OFF_KEPT` 与保留的四处内存 |
| `power D3: warm suspend FAILED: last step '…' status 0x… step …: falling back to the cold teardown, which frees the kept memory` | 温路径失败，随后走冷路径；步骤名是英文 |
| `power D3: D3: warm path not taken: … (action …, engine …, HwState …, WarmPower …)` | 选路没选中温断电时写原因，随后是冷拆除一行。原因是 `cold (engine not ready)`、`cold (hardware not running)` 或 `cold (shutdown action)`；开关为 0 时不写这一行。关机系的 `ActionType` 在 `RkgDxgkSetPowerState` 里先分去关机拆除（`GpuShutdownTeardown`），不经过这段选路，现行驱动不会写出 `cold (shutdown action)` |
| `power D3: adapter went through D3, the display is re-taken over at the next D0` | D3 结束，显示留到下一次 D0 接管 |
| `power D3: target 2 output <stopped\|was not on> before the adapter goes down` | 离开 D0 时关目标 2（DP）的输出；`stopped` 时另有 `disp.dp: target 2 output stopped for adapter D3` 写出 `dsp_if_en` 的读回与下电 |
| `shutdown: HwState …, power path …, HwOn …` | 关机分支拆除前；`CtlLock` 等超时会出现 `, CtlLock busy for 5 s …` |
| `bringup (power D0): OK` 或 `bringup (power D0): FAILED: last step '…' status 0x… step …, HwState …, engine … (… ms)` | D0 重装的结果与最后一步 |
| `… host-side firmware image copy (%u bytes) kept for a D0 reload` | D3 之后镜像副本留着 |
| `quiesce (…): done, HwState …, PMU 290=…` | 拆电结束 |

- 日志文件、轮转与注册表副本见[内核日志](../../diagnostics/kernel-log/README.md)。
- `shutdown:` 进入与结束各一行、成对；睡眠分支的结束看 `quiesce (power D3)` 与 `quiesce (power D3): done` 两行。
- 温重启的行集中在 `GpuWarmResumeLocked` 与 `GpuHwUpLocked` 里；D0 期间不新开日志文件。

## 开关

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `WarmPower` | 0 = 非关机 D3 与 D0 走冷路径；非 0 = 温路径（归一成 1） | 1 | `StartDevice` 读一次，之后每次 D3 与 D0 按已读的值选路 |

启动日志：`start device: warm power <0|1> (WarmPower; 1 = suspend the groups and keep the memory on D3, 0 = the cold path)`。温路径的细节见[温断电与温重启](../../hibernate/warm-power/reference.md)；电源循环测试入口另看[电源循环测试入口](../../hibernate/power-cycle-test/README.md)。

## 计数器

- 每次调用给 `RKG_DDI_SET_POWER_STATE` 加一，在 `DeviceUid` 判断之前。
- 计数器的读法与用途见[计数与故障注入](../../diagnostics/counters-fault-injection/README.md)。
