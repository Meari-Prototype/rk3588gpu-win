---
id: KMD-HIB-GSUSP
title: 任务组的全部挂起与恢复
paths:
  - driver/group.c
  - driver/resvlink.h
  - driver/engine.c
  - driver/vm.c
  - driver/submit.c
  - driver/pwrsave.h
  - driver/pwrsave_calc.c
  - test/hosttest_core.c
  - test/hosttest_pwrsave.c
  - test/run-pwrsave.ps1
---
# 任务组的全部挂起与恢复

GPU 断电前本模块把 8 个 CSG 槽位上的任务组挂起并离槽，上电后让它们按 `RESUME` 回到槽上继续执行。组的对象、命令环、接口页、同步对象与挂起缓冲全部保留，状态记 `SUSPENDED`。

系统要求 GPU 上下文跨 D3 继续可用。因此断电时不采用冷路径那种终止全部组的做法。挂起成功的组带现场离槽；挂不住的组当场终止，只作废它自己，整卡不复位。

## 职责

- 负责：逐槽决定发 `SUSPEND` 还是终止，一次写完请求、写一次全局门铃寄存器、逐槽等 ack。组所在进程的预留区不可达时，能运行的组也改发终止：挂起的现场写回会落在不可达的 tiler 堆上下文上。
- 负责：挂起确认后清 L2 与 LSC 缓存；清失败时刚挂起的组全部终止。
- 负责：解绑全部在槽组，保留保留组的资源；终止的组带错完成。
- 负责：引擎一级的挂起与恢复：引擎状态、看门狗、用户 AS 槽的解绑与清空、中断屏蔽的保存与还原。
- 不负责：用户 AS 槽的分配、启用与 LRU 回收，归[进程地址空间](../../memory/process-vm/README.md)。
- 不负责：组对象的创建、销毁、句柄与上下文私有数据，归[上下文与任务组](../../scheduling/contexts/README.md)。
- 不负责：停 MCU、关 AS0、L2 下电、整卡断电，归[温断电与温重启](../warm-power/README.md)。
- 不负责：固件事件的读取与致命错误的判定，归[故障检测](../../recovery/fault-detection/README.md)。
- 不负责：抢占时的挂起与 `DMA_PREEMPTED`，归[抢占](../../scheduling/preemption/README.md)。
- 不负责：清 L2/LSC 的寄存器动作与超时，归[复位与缓存维护](../../hw-access/reset-cache/README.md)的 `RkgFlushCaches`。
- 不负责：冷路径终止旧组之后的上报，归[电源循环测试入口](../power-cycle-test/README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 逐槽请求与收尾 | `KMD-HIB-GSUSP-SLOT` | 逐槽定请求（含预留区挂起门）、两批等待、清缓存、解绑、带错完成与每槽一行日志 | `driver/pwrsave_calc.c` 的 `RkgPsSlotRequest`、`RkgPsSlotRequestResv`、`RkgPsPlan`；`driver/group.c` 的 `RkgSchedSuspendAllLocked`、`RkgGroupSuspendGate`；`driver/resvlink.h` 的 `RkgResvGroupDecide` |
| 引擎挂起与恢复 | `KMD-HIB-GSUSP-ENG` | 引擎状态转移、停看门狗、取硬件门、解绑与清空用户 AS 槽、保存与还原中断屏蔽、挂起期间的提交去向 | `driver/engine.c` 的 `RkgEngineSuspend`、`RkgEngineResume`；`driver/vm.c` 的 `RkgVmSuspendAllAs`、`RkgVmResumeAllAs`；`driver/pwrsave_calc.c` 的 `RkgPsEngineNext`、`RkgPsSubmitRoute` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/group.c` | `RkgSchedSuspendAllLocked`：挂起门、两批请求、清缓存、逐槽收尾与日志。复用 `RkgCsgWaitAcks`、`RkgCsgSyncStateLocked`、`RkgGroupUnbindLocked`、`RkgGroupTermPostLocked`。挂起门 `RkgGroupSuspendGate` 与调度器的换出共用。 |
| `driver/resvlink.h` | 原因 `RKG_RG_CAUSE_PWRSUSP` 与判定 `RkgResvGroupDecide`：断电前挂起只看预留区可不可达。 |
| `driver/engine.c` | `RkgEngineSuspend`、`RkgEngineResume`：停看门狗、取硬件门独占、调组挂起、解绑 AS、改引擎状态、还原中断屏蔽、唤醒调度线程。 |
| `driver/vm.c` | `RkgVmSuspendAllAs`：关掉并解绑用户 AS 槽，VM 与页表保留；`RkgVmResumeAllAs`：清空 AS 槽的分配记录。 |
| `driver/submit.c` | 调度线程在引擎已挂起时空转；两条提交路径按 `RkgPsSubmitRoute` 决定推不推。 |
| `driver/pwrsave.h` | 每槽的输入、动作与去向的取值；引擎状态、动作与提交去向；`RkgPsSlotRequest`、`RkgPsPlan`、`RkgPsEngineNext`、`RkgPsSubmitRoute`；内核入口的原型。 |
| `driver/pwrsave_calc.c` | 纯判定：每槽发什么、挂起超时与清缓存失败怎么改判、整体结果怎么定、引擎状态怎么转移。 |
| `test/hosttest_core.c` | 主机单测 `KMD-HIB-GSUSP pwrsave`、`KMD-HIB-GSUSP psengine`。 |
| `test/hosttest_pwrsave.c`、`test/run-pwrsave.ps1` | 主机单测 `KMD-HIB-GSUSP-SLOT gate`（预留区挂起门的判定）与 `KMD-HIB-GSUSP-SLOT plan`（可达挂起、不可达改发终止），与运行脚本。 |

## 依赖

- 依赖固件的 CSG 状态接口：`SUSPEND`、`TERMINATE` 与状态 ack，复用 CSG 批量请求（`RKG_CSG_UPD_CTX`）与状态同步代码。
- 依赖[复位与缓存维护](../../hw-access/reset-cache/README.md)的 `RkgFlushCaches`。
- 依赖调度线程的绑槽：`RkgSchedBindWaitingLocked` 按 `RESUME` 把有作业或在执行作业的组绑回。
- 被[温断电与温重启](../warm-power/README.md)依赖：温断电在引擎挂起成功之后才停 MCU，温重启在固件启动之后才恢复引擎。
- 被[电源循环测试入口](../power-cycle-test/README.md)依赖：温模式的断电与重启都调用这两个入口。

## 本目录的文件

- [design.md](design.md)：逐槽判定的规则与两批请求的步骤、引擎状态转移、挂起缓冲的归属、锁与 IRQL、设计选择。
- [reference.md](reference.md)：入口函数、返回值、日志行、计数器、引擎状态取值。
- [testing.md](testing.md)：主机单测的覆盖表与板上原值、命令、开发板判据、验证记录。

## 术语

| 术语 | 指代 |
|---|---|
| CSG 槽位 | 固件执行任务组的槽，本板 8 个，同一时刻放一个组 |
| 挂起 | 给 CSG 发 `SUSPEND`，固件把 CS 现场存进挂起缓冲并确认 |
| 已挂起 | 引擎状态 `SUSPENDED`（值 4）：组已离槽、用户 AS 槽已解绑、调度线程空转、提交只入队 |
| 引擎恢复 | `RkgEngineResume`：清 AS 分配记录、还原屏蔽、置回 `READY` 并唤醒调度线程 |
| 在槽 | 组的 `Slot >= 0` |
| 离槽 | 组的 `Slot == -1`，解绑后槽可以给别的组 |
| 挂起缓冲 | 组的 `SuspendBuf`、`ProtmSuspendBuf`，驱动分配的 GPU 内存，存 CS 现场 |
| ack | 固件在 CSG 输出区确认请求，状态域写回目标状态 |
| 冷路径 | 终止全部组、收回固件段、页表与内存池的拆除路径 |
