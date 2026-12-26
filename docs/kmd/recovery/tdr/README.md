---
id: KMD-RCV-TDR
title: TDR 复位与重启
paths:
  - driver/ddi_tdr.c
  - driver/reset.c
  - driver/render.h
  - driver/group.c
  - driver/submit.c
  - driver/rtpm_hub.c
  - driver/host_tdr.h
  - driver/core_state.c
---
# TDR 复位与重启

Windows 检测到 GPU 任务超时后，驱动分两个 DDI 完成整卡复位与重启：先停止 GPU，再重新加载固件。`ENGINE_CTL` 的手动慢复位走同一套步骤，只在驱动内一条控制流里做完。

## 职责

- 实现 TDR 的五个 DDI 入口（另加 `CollectDbgInfo`，共六个 DDI）：`ResetFromTimeout`、`RestartFromTimeout`、`QueryDependentEngineGroup`、`QueryEngineStatus`、`ResetEngine`（`RkgDxgkResetFromTimeout`、`RkgDxgkRestartFromTimeout`、`RkgDxgkQueryDependentEngineGroup`、`RkgDxgkQueryEngineStatus`、`RkgDxgkResetEngine`）。
- `ResetFromTimeout` 做复位步骤 ①～⑦：落盘现场、停看门狗、拿 `HwGate` 独占、终止在槽组、停止 MCU 并软复位 GPU、收回用户 AS、重载固件、清空槽；返回前放 `HwGate`。
- `RestartFromTimeout` 只做步骤 ⑧：恢复中断、把引擎置回 READY（失败时 LOST）、重布看门狗，再补报 fence。
- 两个 DDI 之间用 `RKG_TDR` 传状态；`HwGate` 独占只在 `ResetFromTimeout` 内持有，两段之间驱动处于常态，系统的清理期送来的分页记录照常执行。
- 报引擎进展。引擎判死时 `QueryEngineStatus` 恒回“无响应”。
- 手动慢复位：`ENGINE_CTL` 的 `RESET` 排一次 `RkgResetRun`，由 `RkgResetManual` 轮询等结果。
- 在 StopDevice、RemoveDevice 和 D3 睡眠入口收回未完成的 TDR 状态（`RkgTdrAbandon`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 停止阶段 | `KMD-RCV-TDR-STOP` | ①～⑦：落盘、停看门狗、`HwGate` 独占、`RESETTING`、在槽组尽力 `TERMINATE`、主因与连带判定、AS 账面释放、固件重载、停 MCU 与软复位、CRU 硬复位重试 | `driver/ddi_tdr.c` 的 `RkgDxgkResetFromTimeout`；`driver/group.c` 的 `RkgSchedPreReset`、`RkgSchedTerminateAllLocked` |
| 重启阶段 | `KMD-RCV-TDR-BOOT` | ⑧：屏蔽恢复与 READY/LOST、看门狗、fence 补报；拆除入口收回未完成的 TDR | `driver/ddi_tdr.c` 的 `RkgDxgkRestartFromTimeout`、`RkgTdrAbandon`；`driver/vm.c` 的 `RkgVmReleaseAllAs`；`driver/fw.c` 的 `GpuFwReloadAndStart`；`driver/engine.c` 的 `RkgEngineMapIfaces`；`driver/submit.c` 的 `RkgRetireTdrRestart`；`driver/group.c` 的 `RkgSchedPostReset` |
| 手动慢复位 | `KMD-RCV-TDR-SLOW` | ②～⑧ 在调度线程里一条控制流做完，供诊断与故障注入后逃生 | `driver/reset.c` 的 `RkgResetRun`、`RkgResetManual`、`RkgResetLockCtl` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 固件无应答、命令超时、队列无进展的检测与判死 | [故障检测](../fault-detection/README.md) |
| MCU 停、清缓存、软复位、L2 上电、CRU 硬复位的寄存器序列 | [复位与缓存维护](../../hw-access/reset-cache/README.md) |
| 复位前的日志快照与 `CollectDbgInfo` | [复位诊断信息](../reset-diagnostics/README.md) |
| 页错误的上报与杀组 | [页错误处理](../page-faults/README.md) |
| 组的槽位、抢占、上下文状态 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md)、[上下文与任务组](../../scheduling/contexts/README.md) |
| fence 的退役与完成上报 | [完成上报与栅栏](../../scheduling/fences/README.md) |
| 手动复位的入口与故障注入的 Agent 码 | [诊断计数与故障注入](../../diagnostics/counters-fault-injection/README.md) |
| 单引擎复位与硬件调度下的 `ResetHwEngine` | [单引擎复位](../engine-reset/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi_tdr.c` | 五个 TDR 相关 DDI 的入口与 `RkgTdrAbandon`（包装与挂表在 `driver/ddi.c`）。 |
| `driver/reset.c` | 12 s 看门狗、复位请求、慢复位 `RkgResetRun` 与 `RkgResetManual`。 |
| `driver/render.h` | `RKG_TDR`、`RKGPU_RESET_TDR`、引擎状态与 `Tdr` 字段。 |
| `driver/group.c` | 复位 ②③ 的 `RkgSchedPreReset`、复位 ⑦ 的 `RkgSchedPostReset`。 |
| `driver/submit.c` | 调度线程的 `Tdr.Active` 门、`RkgRetireTdrRestart`、`RkgSchedEngineResponsive`。 |
| `driver/rtpm_hub.c` | 取 `HwGate` 独占之前等运行时电源切换的静默期 `RkgRtpmHubTdrQuiesce`：组件 0 与视频两段，共用从 `Tdr.T0` 起算的 3000 ms，按事件醒。 |
| `driver/host_tdr.h` | 宿主窄头：`RkgHostTdrActive` 的声明。视频运行时电源（`driver/video_rtpm.c`）与显示引擎复位（`driver/dispout_resume.c`）经它读"整卡复位进行中"，不包含 `render.h`、不读 `Tdr.Active`。 |
| `driver/core_state.c` | `RkgHostTdrActive` 的实现：`Dev->Eng` 为空时 FALSE，否则互锁读 `Tdr.Active`。 |

## 依赖

- 依赖：`driver/fw.c` 的 `GpuFwResetHalt` 与 `GpuFwReloadAndStart`；`driver/hw.c` 的 `GpuCruHardReset` 与中断屏蔽；`driver/vm.c` 的 `RkgVmReleaseAllAs`；`driver/engine.c` 的 `RkgEngineMapIfaces`。
- 被依赖：`driver/device.c` 的拆除与电源入口；`driver/ddi_tdr.c` 的 `RkgDxgkResetEngine`；`driver/qai.c` 的能力声明。

## 本目录的文件

- [design.md](design.md)：三个微模块的流程、状态与门、并发与锁、上下文与 fence、失败路径、时间预算、设计选择。
- [reference.md](reference.md)：六个 DDI、日志行、计数器、诊断入口。
- [platform.md](platform.md)：Windows 的 TDR 规则、注册表键、板上实测时序、桌面在 GPU 上合成时的抢占。
- [testing.md](testing.md)：开发板测试的做法、验证记录、未覆盖项。
- [troubleshooting.md](troubleshooting.md)：蓝屏码、日志现象、查法、处理。

## 术语

| 术语 | 指代 |
|---|---|
| TDR | Windows 的超时检测与恢复机制 |
| `ResetFromTimeout` | TDR 的第一阶段，停止 GPU |
| `RestartFromTimeout` | TDR 的第二阶段，重启引擎 |
| `HwGate` | 保护 GPU 寄存器的 `ERESOURCE`；复位持独占 |
| `Tdr.Active` | 一个 TDR 正在两个 DDI 之间进行的标志 |
| LOST | 引擎复位失败后的状态，不再处理固件事件 |
| 主因 | 复位前已置 `Timedout` 或 `Fatal` 的组 |
| 连带 | 其余在复位时被一起收掉的组 |
