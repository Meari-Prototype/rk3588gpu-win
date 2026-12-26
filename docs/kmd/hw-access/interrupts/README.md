---
id: KMD-HW-IRQ
title: 中断与 DPC
paths:
  - driver/hw.c
  - driver/irq_sink.h
  - driver/ddi.c
  - driver/report.c
  - driver/device.c
  - driver/escape.c
  - driver/engine.c
  - driver/iface.c
  - driver/rk3588gpu.h
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_ioctl.h
  - driver/regs.h
---
# 中断与 DPC

处理 GPU 的 job、mmu、gpu 三条中断。中断由 dxgkrnl 连接，驱动只提供两个单入口回调：一个 ISR 认领并清源，一个 DPC 分派。

## 职责

- 在 `AddDevice` 定下三路的寄存器基址，在 `StartDevice` 按 `_CRS` 顺序登记资源信息。
- ISR 固定按 job、mmu、gpu 的顺序读三组 `INT_STAT`。非 0 就写 `INT_CLEAR` 撤掉电平线、并进 `Pending`、计数，再排 DPC。
- DPC 取走 `Pending`、并进 `Seen`，按路分派：把 job 与 mmu 的事件转给调度线程、应答固件的 `GLB_IDLE`、记故障现场，最后无条件调 `DxgkCbNotifyDpc`。
- 给等待者提供两种等待：中断模式睡在 `IrqEvent` 上，轮询模式读 `INT_RAWSTAT`。两个都用同一套触发前的清位。
- 写三组 `INT_MASK` 并留一份镜像（`Irq[].Info.Mask`）；复位之后的重写见[复位与缓存维护](../reset-cache/README.md)。
- 用同步例程与 ISR 互斥：`RkgDxgkSynchronize` 是 `DxgkCbSynchronizeExecution` 的包装。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 显示控制器（VOP2）的垂直同步中断、`ControlInterrupt` | [垂直同步中断](../../../display/scanout/vsync/README.md) |
| 引擎状态机、job 事件的语义、怎么排给 CSG 槽 | [调度与提交](../../scheduling/README.md) |
| 用户 AS 的页错误处理与 `DMA_PAGE_FAULTED` 上报 | [进程地址空间](../../memory/process-vm/README.md)、[页错误处理](../../recovery/page-faults/README.md) |
| 复位命令序列、复位后重写屏蔽的动作 | [复位与缓存维护](../reset-cache/README.md) |
| 上电、门控、频率 | [上电与时钟](../power-clock/README.md) |
| TDR 的触发时机与两个 DDI | [TDR 复位与重启](../../recovery/tdr/README.md) |
| 三个计数器的完整清单与故障注入 | [诊断计数与故障注入](../../diagnostics/counters-fault-injection/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/hw.c` | `GpuIrqInitLines`（三路基址与回调表的登记）、`GpuIrqRecordResource`；ISR `RkgDxgkInterruptRoutine`；DPC `RkgDxgkDpcRoutine` 与每路处理 `GpuIrqDpcLine`、`GpuLogAsFaults`、日志限速；`RkgDxgkSynchronize`、`GpuSetHwOn`；`GpuEnterBroken`；`GpuSetMask`、`GpuSetMasks`、`GpuReprogramMasks`；`GpuArmWait`、`GpuSeen`、`GpuWaitIrq`；`GpuOpIrqTest`。回调显示、视频、调度、固件接口与 vop_mmu 只经回调表，不点名调上层 |
| `driver/irq_sink.h` | `RKG_IRQ_SINKS`：`hw.c` 回调上层的唯一入口（两个域的 `Isr`、`Dpc`，`EngineLine`、`GlbEvents`、`GlbStop`、`GpuPowerNote`），见 [design.md 的回调上层的表](design.md#回调上层的表) |
| `driver/ddi.c` | 两个 DDI 挂进 `DRIVER_INITIALIZATION_DATA` |
| `driver/report.c` | `RkgNotifyInterruptSync` 与 `RkgNotifyInterrupt` 的完成上报链 |
| `driver/device.c` | AddDevice 登记回调表 `kRkgIrqSinks`；解析翻译后的资源表、登记三路并计 `IrqCreated`；bringup 成功后置 `IrqConnected`，拆除时清 |
| `driver/escape.c` | 0x808 的分发；0x800 里的计数经同步例程拷出；0xE01 的计数块 |
| `driver/engine.c` | `RkgEngineOnIrq`（经回调表的 `EngineLine`）：把 job 的全部位与 mmu 的故障位记给调度线程 |
| `driver/iface.c` | `GpuIfaceGlbEvents`（经回调表的 `GlbEvents`）：DPC 里应答 `GLB_IDLE`；`GpuIfaceStop`：进 `BROKEN` 时经回调表的 `GlbStop` 调 |
| `driver/rk3588gpu.h` | `GPU_IRQ` 结构、`Diag` 的五个计数、`HwOn` 与 `IrqConnected` |
| `driver/rk3588gpu_wddm.h` | 三路的索引与 GSIV、`rkgpu_esc_irq_info`、IRQ_TEST 的入出参；`driver/rk3588gpu_ioctl.h` 的 `RK3588GPU_IRQ_*`、`RK3588GPU_IRQ_INFO` 是它们的别名 |
| `driver/regs.h` | 三路基址、`INT_*` 四个偏移、各路中断位 |

## 依赖与被依赖

- 依赖寄存器访问前提：只有 `HwOn` 为真时才读 GPU 寄存器。
- 依赖 `driver/device.c` 在 AddDevice 登记的回调表 `kRkgIrqSinks`（`driver/irq_sink.h`）：`hw.c` 回调显示、视频、调度、固件接口与 vop_mmu 只经它。
- 依赖 `driver/engine.c` 的 `RkgEngineOnIrq`（回调表的 `EngineLine`）：它只在 `Eng->EvtLock` 下记位并置 `SchedWake`。
- 依赖全局接口就绪标志：没有就绪时 DPC 不访问共享区。
- 被依赖：固件启动与 `GLB_PING` 等固件事件，走 JOB 路的 `GLOBAL_IF` 位。
- 被依赖：清缓存与 AS 命令的等待，走 GPU 与 MMU 路。
- 被依赖：软复位等复位完成位。
- 被依赖：[复位与缓存维护](../reset-cache/README.md) 在复位后调 `GpuReprogramMasks`。
- 被依赖：[垂直同步中断](../../../display/scanout/vsync/README.md) 在同一个 ISR 与 DPC 里各有一个分支（回调表的显示一项）。
- 被依赖：0x808 IRQ_TEST、0x800 与 0xE01 的诊断输出，见 [reference.md](reference.md)。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 三路的识别、ISR 与 DPC 的分工、等待与屏蔽、同步例程、并发与设计选择。 |
| [platform.md](platform.md) | 中断线的资源映射、本模块的用法、开发板实测值；中断寄存器、位定义与 ISR/DPC 的系统规则见外部文档。 |
| [reference.md](reference.md) | 0x808 IRQ_TEST 的行为、计数器、日志行。 |
| [testing.md](testing.md) | 主机单测的缺口、开发板判据与验证记录。 |
