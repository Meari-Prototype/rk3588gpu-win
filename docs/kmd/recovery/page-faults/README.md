---
id: KMD-RCV-PF
title: 页错误处理
paths:
  - driver/hw.c
  - driver/engine.c
  - driver/vm.c
  - driver/vmfault.h
  - driver/group.c
  - driver/submit.c
  - driver/hwq.c
  - driver/hwq_calc.c
  - driver/ddi.c
  - driver/report.c
---
# 页错误处理

GPU 访问无效的 GPU VA 时，MMU 报故障。本模块判定出错的地址空间，终止该进程在槽的任务组，并向 Windows 报告页错误。

## 职责

- 收 MMU 中断的故障位，读故障状态与故障地址（`RkgDxgkInterruptRoutine`、`GpuIrqDpcLine`、`GpuLogAsFaults`）。
- 按 AS 号找到占用它的 VM，形成故障现场（处置次序在 `group.c` 的 `RkgSchedHandleMmuFaults`；读寄存器、填现场、关 AS 在 `vm.c` 的 `RkgVmFaultsTake`）。
- 终止该 VM 在 CSG 槽上的任务组，取肇事包的 fence（`RkgGroupKillVm`）。
- 填充并上报 `DXGK_INTERRUPT_DMA_PAGE_FAULTED`；已声明硬件调度时报 `DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED`，没有肇事作业时载组的硬件上下文（`RkgSchedReportFaults`、`RkgHwqFaultPlan`、`RkgHwqReportPageFaulted`）。
- 上报的 fence 号计入节点 0 的"最后上报值"：系统按 `FaultedFenceId` 抬节点完成值，驱动之后不得报更小的编号（`RkgFenceReportFaulted`）。
- 关掉出错的用户 AS，让该 VM 上的作业出错（`RkgAsDisable`）。
- 记录 `pagefault` 计数。

## 边界

| 不归本模块 | 归谁 |
|---|---|
| AS 的关闭序列、故障 AS 的占槽与重新启用 | [进程地址空间 › 页错误](../../memory/process-vm/design.md#KMD-MEM-VM-FAULT%20页错误) |
| AS0 的故障：排整机复位，不报页错误 | [TDR 复位与重启](../tdr/README.md) |
| 任务组的通用终止机制 | [调度与提交 › 上下文与任务组](../../scheduling/contexts/README.md) |
| 被杀组 fence 的退役与 `DMA_COMPLETED` | [调度与提交 › 完成上报与栅栏](../../scheduling/fences/README.md) |
| MMU 中断的认领与 DPC 接线 | [硬件访问 › 中断与 DPC](../../hw-access/interrupts/README.md) |
| CS 的 fatal 事件（非法指令、`CS_FAULT`） | [调度与提交 › 上下文与任务组](../../scheduling/contexts/README.md)；不报页错误 |
| 硬件队列的建立与进度栅栏 | [硬件调度](../../hw-scheduling/README.md) |
| 单引擎复位 | [单引擎复位](../engine-reset/README.md) |

## 代码位置

| 文件 | 做什么 |
|---|---|
| `driver/hw.c` | ISR 认领 MMU 中断并清 `INT_CLEAR`；DPC 记 `mmu:` 行（`RkgDxgkInterruptRoutine`、`GpuIrqDpcLine`、`GpuLogAsFaults`）。 |
| `driver/engine.c` | 把故障位记进 `PendingMmu` 并唤醒调度线程（`RkgEngineOnIrq`）。 |
| `driver/vmfault.h` | 处置入口 `RkgSchedHandleMmuFaults` 与 `vm.c` 分段入口的原型，各自的锁与 IRQL 前提。 |
| `driver/vm.c` | 分段入口：`RkgVmFaultsTake` 读 AS 寄存器、填现场、关 AS（出错地址记在 VM 上）；`RkgVmFaultDiag` 写归属行与现场扫描行；`RkgVmFaultHwOk`、`RkgVmFaultScanVms`、`RkgVmPfScanClaim` 是门的判定与现场扫描的登记。 |
| `driver/group.c` | `RkgSchedHandleMmuFaults`：处置次序（现场扫描、读现场、归属行、硬件队列归属、杀组、放引用）；`RkgGroupKillVm`、`RkgGroupKillLocked`：终止组、取肇事 fence。 |
| `driver/submit.c` | `RkgSchedReportFaults`：填字段、上报、计数；`RkgHwqFaultPlanFor`：杀组之前取肇事作业的归属。 |
| `driver/hwq.c`、`driver/hwq_calc.c` | `RkgHwqFaultPlan`、`RkgHwqReportPageFaulted`：硬件队列故障的归属与上报。 |
| `driver/report.c` | `RkgNotifyInterrupt`：经同步例程调 `DxgkCbNotifyInterrupt`。 |
| `driver/vm.c` | `RkgVmFaultsTake` 对每个出错的 AS 调一次 `RkgCpuEvPost(Dev, Vm->Process, RKG_CPUEV_KIND_PAGE_FAULT, 0)`：注册了页错误 CPU 事件的对象由工作项随后置位（见[内核态 CPU 事件](../../uapi/cpu-event/design.md)的"置位路径"）。 |

## 依赖

- 依赖 `engine.c` 的事件交接：DPC 记位，调度线程取位。
- 依赖 `vm.c` 的 AS 与 VM 绑定：读 AS 寄存器要持 `AsLock`。
- 依赖 `group.c` 的杀组：页错误只给出要杀的 VM 与故障现场。
- 依赖 `report.c` 的通知例程：通知必须在 `RetireLock` 下、在锁外段发出。
- 被 `submit.c` 的调度线程调用，不持有调度锁。

## 本目录的文件

- [design.md](design.md)：从 MMU 中断到上报的处理顺序、终止组的规则、锁与 IRQL。
- [platform.md](platform.md)：本模块的上报口径与板上证据；故障状态编码见外部文档；dxgkrnl 的页错误通知规则。
- [reference.md](reference.md)：两种页错误载荷的字段填法、日志行、计数器、组状态。
- [testing.md](testing.md)：开发板工具、判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：页错误相关现象的查法。

## 术语

| 术语 | 指代 |
|---|---|
| AS | GPU 地址空间，每 4 GiB 一个号；AS0 是 MCU 自己的 |
| 故障现场 | `RKG_FAULT_INFO`：AS、状态、地址、VM、进程句柄、肇事 fence |
| 肇事包 | 出错 VM `InFlight` 表头里最早的 WDDM 作业 |
| `FENCE_INVALID` | 找不到肇事包时置的 `PageFaultFlags` 位 |
| `HW_CONTEXT_VALID` | 归不到硬件队列、但归得到组的硬件上下文时置的 `PageFaultFlags` 位；与 `FENCE_INVALID` 一起用 |
| 组的硬件上下文 | 建组时系统给的运行时硬件上下文句柄（`G->hHwContext`），联合体里可代替队列句柄 |
