# 复位与缓存维护的接口

本文件写本模块的导出函数、前提状态、输出和日志行。步骤与顺序理由见 [design.md](design.md)。

## 导出函数

`driver/rk3588gpu.h` 声明，全部在 `driver/hw.c` 实现。

| 函数 | 前提 | 作用 | 返回 |
|---|---|---|---|
| `GpuGpuReset(Dev, Cmd, TimeoutMs, Poll, &ByIrq)` | `HwOn`；调用者持 `CtlLock`（TDR 路径不持，见 TDR 文档）；函数内持 `Dev->FlushLock` | 发 `GPU_CMD`，等复位完成位；成功后清 MMU 无响应标记 | 成功；超时 `STATUS_IO_TIMEOUT` |
| `GpuCruHardReset(Dev)` | 只要 CRU 已映射，不看 `HwState` | 脉冲 `SRST_GPU`，并把簿记修成可重试的状态 | 成功；CRU 未映射 `STATUS_DEVICE_NOT_READY` |
| `GpuL2Power(Dev, On, TimeoutUs)` | `HwOn`；调用者持 `CtlLock`（TDR 路径不持，见 TDR 文档） | 给 L2 上电或下电 | 成功；超时 `STATUS_IO_TIMEOUT` |
| `GpuFlushCaches(Dev)` | `HwOn`；调用者持 `CtlLock`（TDR 路径不持，见 TDR 文档） | 调本文件（`driver/hw.c`）的 `GpuDevFlushCaches`（持 `Dev->FlushLock`，100 ms），成功写一行 `I` | 成功；超时 `STATUS_DEVICE_HARDWARE_ERROR` |
| `GpuReprogramMasks(Dev)` | `HwOn` | 按 `Irq->Info.Mask` 重写三组屏蔽；复位之后用 | 无 |
| `GpuDumpState(Dev, Why)` | `HwOn` | 失败现场：MCU、GPU、中断、故障寄存器、全局接口。`RAWSTAT` 行末尾 `mmu pagefault-as 0x…` 是 MMU 原始值低 16 位（每位一个 AS 的页错误），`done-as 0x…` 是高 16 位（每位一个 AS 的命令完成，不是总线错误）[参考: linux/panthor/panthor_mmu.c:661-665] | 无 |
| `GpuOpReset(Dev, &In, &Out)`（`driver/fw.c`） | `HwState` 为 `ON` 或 `FW_LOADED`；调用者持 `CtlLock` | 包装：可选先清缓存，再发软复位或 GPU 内部硬复位 | 写 `Out->Result`，不返回值 |
| `GpuOpL2Power(Dev, &In, &Out)` | `HwState` 为 `ON`；调用者持 `CtlLock` | 包装：给 L2 上电或下电，带回四个寄存器的读值 | 写 `Out->Result`，不返回值 |

TDR 路径的调用者不持 `CtlLock`：慢复位先拿 `CtlLock` 再拿 `HwGate` 独占，TDR 已持 `HwGate` 时再拿它会反序。该路径靠 dxgkrnl 的互斥与 `HwGate` 独占，见[TDR 复位与重启](../../recovery/tdr/design.md)。

`TimeoutMs` 传 0 时用缺省值：复位 100 ms、清缓存 100 ms、L2 20 ms。

## 前提状态

| `HwState` | 本模块允许的操作 |
|---|---|
| `OFF` | 都不允许：不能读 GPU 寄存器 |
| `ON` | 四条序列都可以 |
| `FW_LOADED` | 复位可以（先清缓存再复位）；L2 上下电包装不允许 |
| `FW_RUNNING` | 只有复位路径的组合序列 `GpuFwResetHalt`，它自己先停 MCU |
| `BROKEN` | 都不允许，只能重启。例外是 CRU 硬复位，它把状态修回可重试 |

`GpuOpReset` 的输入：

| 字段 | 含义 |
|---|---|
| `Type` | `RK3588GPU_RESET_SOFT` 或 `RK3588GPU_RESET_HARD` |
| `Flags` | `RK3588GPU_F_POLL` 置位则屏蔽保持 0，靠读 `RAWSTAT` 等 |
| `TimeoutMs` | 0 用 100 ms；大于 60000 返回 `STATUS_INVALID_PARAMETER` |

输出里的 `ByIrq` 说明完成是 ISR 认领的还是轮询看到的；`GpuRawStat`、`GpuStatus` 是结束时的寄存器值。

`GpuOpL2Power` 的输出是 `L2Present`、`L2Ready`、`L2PwrTrans`、`ShaderReady` 四个读值。

## 调用点

| 场景 | 调用 |
|---|---|
| 上电 bringup：软复位（轮询）→ L2 上电 | `GpuOpReset`、`GpuOpL2Power` |
| 拆除：清缓存 → L2 下电；失败补一次软复位 | `GpuFlushCaches`、`GpuL2Power`、`GpuGpuReset` |
| 复位路径 | `GpuFwResetHalt`（内部用清缓存、软复位与 L2 上电） |
| TDR 补硬复位 | `GpuCruHardReset` |
| 固件启动 | `GpuOpFwStart`（内部用清缓存与 L2 上电，再启动 MCU） |
| 进程 AS 刷新 | `GpuArmWait`、`GpuWaitIrq` 加同一套命令字，在 `driver/vm.c` |

限制：Escape 0x806 `RESET` 与 0x807 `L2_POWER` 恒返回不支持，两个操作只在上电、拆除与固件启动时由驱动自己调用。

## 日志行

| 级别 | 行 | 含义 |
|---|---|---|
| `I`、`E` | `gpu: soft reset (GPU_CMD 101) done, by irq, rawstat … status …` | 软复位完成；`hard` 字样表示 `0x201` |
| `I`、`E` | `gpu: flush caches (GPU_CMD 00003304) done, by poll, rawstat … status …` | 清缓存完成；失败时附 `rawstat`、`status` |
| `I`、`E` | `l2: power on done: L2_READY … L2_PWRTRANS … SHADER_READY …` | L2 上电或下电的结果 |
| `E` | `l2: L2_PWRTRANS … stuck before power on: L2_READY … SHADER_READY … GPU_STATUS …` | 转换位没有清零就上电或下电 |
| `W` | `cru: SRST_GPU hard reset pulsed: softrst66 … -> … (bit4 0), gate66 … gate67 … sel158 …, HwState … -> …` | CRU 硬复位已发出，附读回值；箭头后是 TDR 的 `FW_RUNNING for the halt retry` 或启动路径的 `ON for the leftover retry`（启动路径只在开关 `StartLeftoverHardReset=1` 时走） |
| `W` | `<reset 或 start device>: hard reset: GPU power domain cycled (bus idle granted after …+… polls, PMU 290 … -> … -> …), soft reset and L2 on: the firmware starts from the cold-boot state (…)` | 硬复位的电源域一段完成 |
| `E` | `<reset 或 start device>: hard reset: GPU bus idle request not granted: {PMU 0x118 BUS_IDLE_ACK0 bit0 (GPU), expected 1 / actual …}, {PMU 0x120 BUS_IDLE_ST0 bit0 (GPU), expected 1 / actual …} …` | 闸门不过：GPU 的总线口在互连上还有未完成的事务；撤回请求、不断电、不启动固件，随后进 `BROKEN` |
| `W` | `<reset 或 start device>: hard reset: power-domain cycle skipped: power path … is not the driver path …` | 非驱动侧电源路径，没有闸门，照旧启动固件。以上三行的 `start device` 只在开关 `StartLeftoverHardReset=1` 时出现 |
| `E` | `cru: hard reset refused: CRU not mapped …` | 常开域没映射，没有访问寄存器 |
| `W` | `cru: hard reset requested while GPU registers are still open (HwState …): interrupt masks cleared and register access closed for the pulse` | 硬复位进来时 `HwOn` 仍为真，脉冲之前已清屏蔽并关 `HwOn` |
| `W` | `fw: engine reset: MCU stop without GLB_HALT (on hang), soft reset, L2 on` | 复位路径开始 |
| `E` | `BROKEN: …` | 复位或停机失败，内存保留，要重启 |

复位失败时另调 `GpuDumpState`，打印 MCU、GPU、中断、故障寄存器与全局接口；清单见[诊断计数与故障注入](../../diagnostics/counters-fault-injection/README.md)。

## 注册表与计数器

本模块没有注册表开关。`GpuClockMHz` 属于[上电与时钟](../power-clock/README.md)，它在 TDR 的软复位与硬复位路径上不生效。

复位次数由调用者计数：慢复位记 `Eng->ResetCount`，TDR 记自己的 `Tdr.HardReset`。两者都不在本模块。
