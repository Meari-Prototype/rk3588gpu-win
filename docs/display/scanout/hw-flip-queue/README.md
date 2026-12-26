---
id: DSP-SCAN-HWFQ
title: 硬件翻转队列
paths:
  - driver/dispout_hwfq_calc.c
  - driver/dispout_hwfq.h
  - driver/dispout_hwfq.c
  - driver/dispout_hwfq_k.h
  - driver/dispout_flip.c
  - driver/dispout_irq.c
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_scan_k.h
  - driver/dispout_mpo.c
  - driver/qai.c
  - driver/device.c
  - driver/ddi.c
  - driver/feature.c
  - driver/feature_calc.c
  - driver/dispout_core.c
  - driver/dispout_post.c
  - driver/dispout_vidpn.c
  - test/hosttest_hwfq.c
  - mesa/tests/d3d11probe/d3d11probe.c
---
# 硬件翻转队列

系统一次交来多个带目标时刻的翻页时，本模块把未来的帧留在驱动侧的队列里，在帧开始（场）中断中按目标时刻重放，并把每一笔的结果写进系统的翻页日志。

## 职责

- 声明能力：级别不低于 3.0、开关 `HwFlipQueue` 为 1、硬件调度生效、系统允许 `DXGK_FEATURE_HWFLIPQUEUE`、适配器报告了多平面叠加、有显示上下文时，`MaxHwQueuedFlips` 报 8；否则报 0，行为与没有本模块时相同。
- 判定第 3 版设扫描地址的每一次调用：立即执行、入队，或按队列状态返回 `STATUS_RETRY`。
- 把入队的调用保存成定长快照，在目标时刻之前的那次帧开始（场）中断里按快照重建调用，经与入口同一个本体执行。
- 每源每层维护系统给的翻页日志环：每一笔记成已显示（帧开始的计数）或已取消。
- 判已显示的一笔晚在哪一侧：驱动侧晚计 `late`，系统交来时已错过目标所在那一帧的另计 `os late`。
- 按类型 18（`DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3`）上报各层的日志下标：帧开始中断开着、且有一层的中断目标不是 `UINT64_MAX` 时每一帧都报。
- 实现两个取消 DDI，同步取消还在队列里的项。
- 模式切换、第 1 版翻页、超时恢复、停机交回、停设备与蓝屏时按规则清空或冻结队列。
- 队列非空而系统关掉 `CRTC_VSYNC` 时，用镜像的保持位把帧开始（场）中断留着。

## 边界

- 写扫描地址、叠加窗口、降级与生效确认归[翻页](../flip/README.md)与[多平面叠加](../../mpo/README.md)。本模块只判这一次调用何时执行。
- 中断的接入、ISR 与 DPC 的分工、`ControlInterrupt` 的基本行为归[垂直同步中断](../vsync/README.md)。本模块只加保持位、帧开始计数与类型 18 的填写。
- 硬件调度与特性协商的规则归[硬件调度](../../../kmd/hw-scheduling/README.md)与[接口版本与特性握手](../../../kmd/hw-scheduling/version-feature/README.md)。本模块只声明自己这一项。
- `MaxHwQueuedFlips` 与 `HwQueuedFlipCaps` 两个字段的其余说明归[适配器能力报告](../../../kmd/lifecycle/adapter-caps/README.md)。
- 分配的形状取自 `RkgAllocQueryFlip` 的只读快照，记录的建立与释放归[显存管理](../../../kmd/memory/README.md)。
- 应用的交换链经[独立翻转](../../present/independent-flip/README.md)到达同一个第 3 版入口；本模块按入口给的编号与目标时刻排队。
- 队列的时序不由本模块设置：改造时序归[模式设置](../../topology/mode-set/README.md)与[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_hwfq_calc.c` | 纯函数：开关规范化、声明判定与原因串、挂表判定、下一次帧起点与到时、简单与复杂判定、提交判定、快照的收进与重建、帧开始时的选择、取消与参数核对、日志环与日志缓冲核对、已显示一笔晚在哪一侧、类型 18 的上报判定 |
| `driver/dispout_hwfq.h` | 纯函数的声明；深度、层数、源数、池大小、HDR 上限等常量；快照、队列项、取消请求与日志条目的结构 |
| `driver/dispout_hwfq.c` | 内核侧实体：每源每层的日志环与中断目标、五个 DDI、第 3 版入口的判定与入队、帧开始时的回放、取消、清空与冻结、原因行与统计行的写出、驱动侧晚与系统交来晚的计数 |
| `driver/dispout_hwfq_k.h` | 内核侧实体的跨文件原型与三个 2.9 DDI 的声明 |
| `driver/dispout_flip.c` | 第 3 版入口的判定挂载点；`RkgDispMpo3Run` 是立即执行与回放共用的本体（`Publish` 参数决定写组何时发布）；第 1 版两个入口的清空 |
| `driver/dispout_irq.c` | ISR 记帧开始计数与帧长并调回放；DPC 写原因行、收尾保持位、写统计行；`ControlInterrupt` 的保持位；保持位的工作项 |
| `driver/dispout_calc.c` | `RKG_DISP_IRQ_HWFQ_HOLD` 参与 `RkgDispCalcIrqRearmPorts`；类型判定 `RkgDispCalcVsyncKindEx` |
| `driver/dispout_scan_k.h` | 内核侧实体的大部分跨文件原型（`RkgDispHwfqIsr`、`RkgDispHwfqReplay`、`RkgDispHwfqFlush`、`RkgDispHwfqCancelFlips` 等）；只经 `driver/dispout.h` 包含 |
| `driver/dispout.h`、`driver/dispout_state.h` | `RKG_DISP.Hwfq`（成员在 `driver/dispout.h`，类型 `RKG_DISP_HWFQ` 在 `driver/dispout_state.h`）的全部记录：日志环、中断目标、队列池、时钟、在途一笔的目标时刻与下一次帧开始、两项晚的计数、统计、取消日志环与保持位工作项 |
| `driver/dispout_mpo.c` | 生效、覆盖与直接记账三处写翻页日志；回放经过的写表、混合器与关窗 |
| `driver/qai.c` | 声明判定、`MaxHwQueuedFlips` 与 `HwQueuedFlipCaps`、声明行 |
| `driver/device.c` | `GpuHwfqHandshake`：向系统查询 `DXGK_FEATURE_HWFLIPQUEUE` |
| `driver/ddi.c` | 挂五个 DDI |
| `driver/feature.c`、`driver/feature_calc.c` | 读开关 `HwFlipQueue`（`RkgHwfqReadSwitch`、`RkgHwfqLoadValue`）；特性表第 1 号 `HWFLIPQUEUE` 的回答与原因，3.2 档的两次查询 |
| `driver/dispout_core.c` | 停设备时清空队列、写合计行、清记录、等并释放保持位的工作项；超时恢复两阶段的清空（`RkgDispTdrReset` / `RkgDispTdrRestart`） |
| `driver/dispout_post.c` | 停机交回时清空、蓝屏时冻结 |
| `driver/dispout_vidpn.c` | 提交 VidPn 时清空本源队列 |
| `test/hosttest_hwfq.c` | 主机单测，编同一份纯函数 |
| `mesa/tests/d3d11probe/d3d11probe.c` | `-hwfq` 探针，见[图形测试程序](../../../testing/board/graphics-probes/README.md)的 `-hwfq` 一节 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[硬件调度](../../../kmd/hw-scheduling/README.md)（`KMD-HWS`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

- [design.md](design.md)：七个微模块的触发条件、流程、并发与设计选择。
- [platform.md](platform.md)：WDK 对硬件翻转队列的规则、VOP2 只能深一级排队的事实与出处。
- [reference.md](reference.md)：开关、常量、DDI 的返回码、日志行原文与计数器。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
