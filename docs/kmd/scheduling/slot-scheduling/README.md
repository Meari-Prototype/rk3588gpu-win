---
id: KMD-SCH-SLOT
title: 槽位调度与优先级
paths:
  - driver/group.c
  - driver/suspack.h
  - driver/render.h
  - driver/ddi_ctx.c
  - driver/ddi_tdr.c
  - driver/submit.c
  - driver/engine.c
  - driver/vm.c
---
# 槽位调度与优先级

本板固件报 8 个 CSG 槽位，一个槽位同一时刻放一个任务组。本模块负责绑槽与换出、分配固件优先级，并让 dwm 等进程先拿槽。

## 职责

- 维护静态槽表，每项记录占用它的组和接口指针（`Eng->Slots`）。
- 调度线程在组有作业且满足条件时绑槽启动（`RkgSchedBindWaitingLocked`、`RkgGroupBindStartLocked`）。
- 解绑：地址空间计数减一、进 LRU，清队列门铃号，清槽表项（`RkgGroupUnbindLocked`）。
- 分配固件优先级，在槽位变化时重排；HIGH 档先拿槽（`RkgFwPrioFormula`、`RkgSchedFwPrioReorderLocked`）。
- 槽位或地址空间不够时腾位置：换出空闲组、按 VM 换出、轮转。
- 把 `dwm.exe` 与白名单进程映射为 HIGH 档（`RkgDxgkCreateContext`、`RkgGroupCreateWddmEx`）。
- 维护换入换出的计数与日志。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 绑槽与启动 | `KMD-SCH-SLOT-BIND` | 从调度线程扫描可绑组、找空槽、激活地址空间、写 CSG/CS 配置、START / RESUME 与 ack、解绑；未绑槽作业的看护；调度线程不做文件 I/O | `driver/group.c` 的 `RkgSchedBindWaitingLocked`、`RkgGroupBindStartLocked`、`RkgGroupBindLocked`、`RkgGroupUnbindLocked`、`RkgCsgStartLocked`、`RkgCsgSlotProgLocked`；`driver/submit.c` 的 `RkgBindWatchPublish`、`RkgBindWatchDpc`；`driver/hwq_calc.c` 的 `RkgBindWatchPlan`、`RkgSchedPersistPlan` |
| 档位与固件优先级 | `KMD-SCH-SLOT-PRIO` | 档位取值、取槽次序、固件优先级公式与重排、映像名映射 HIGH、时间片参数来源 | `driver/group.c` 的 `RkgGroupTier`、`RkgGroupRank`、`RkgFwPrioFormula`、`RkgSchedFwPrioReorderLocked`、`RkgGroupSetScheduling`；`driver/ddi_ctx.c` 的 `RkgDxgkCreateContext` |
| 换出与轮转 | `KMD-SCH-SLOT-EVICT` | 选空闲组、按 VM 整组换出、SUSPEND 序列、时间片轮转、换入；预留区脱链时挂起空闲的组 | `driver/group.c` 的 `RkgSchedPickSuspendLocked`、`RkgSchedMakeRoomLocked`、`RkgSchedEvictVmLocked`、`RkgCsgSuspendRequestLocked`、`RkgSchedSuspendPollLocked`、`RkgSchedRotateLocked`、`RkgGroupVmUnlinked`；`driver/resvlink.h` 的 `RkgResvGroupDecide` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 组对象的创建、销毁、句柄与上下文私有数据 | [上下文与任务组](../contexts/README.md) |
| 作业入队、写命令环、队列门铃寄存器、完成扫描与 fence 上报 | [命令环与门铃](../rings/README.md)、[完成上报与栅栏](../fences/README.md) |
| VidSch 抢占请求的应答、保留提交与重新提交认领 | [抢占](../preemption/README.md) |
| CSG ack 超时之后的整卡复位与上下文判定 | [TDR 复位与重启](../../recovery/tdr/README.md) |
| AS 槽的分配、启用、LRU 回收 | [进程地址空间](../../memory/process-vm/README.md) |
| 组的寄存器复位、清缓存 | [复位与缓存维护](../../hw-access/reset-cache/README.md) |
| 固件事件的内容 | [故障检测](../../recovery/fault-detection/README.md) |
| 作业带错完成 | [命令环与门铃](../rings/README.md)、[完成上报与栅栏](../fences/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/group.c` | 槽表、绑槽与解绑、CSG/CS 编程、固件优先级、换出与轮转、杀组、复位与停止时的收尾；挂起请求的 tiler OOM 暂缓（`RkgCsgOomWaitLocked`）与诊断注入开关（`RkgSchedOomSuspendTest`）。 |
| `driver/suspack.h` | 挂起请求记录的纯判定：发起方位、在途判据、确认上限、tiler OOM 回复前后的暂缓条件与上限（`RkgSuspOomWait`、`RkgSuspOomHoldAct`）。 |
| `driver/render.h` | `RKG_CSG_SLOT`、`RKG_GROUP` 的槽与优先级字段、`RKG_ENGINE.Slots`、计数结构。 |
| `driver/ddi_ctx.c` | 按进程映像名映射 HIGH 档。 |
| `driver/submit.c` | 调度线程主循环、绑槽等待时 10 ms 轮询、未绑槽作业的看护定时器、轮末日志落盘、计数汇总行。 |
| `driver/engine.c` | 从固件摘要计算槽数、映射各槽接口、报告 `csg_slots_total`。 |
| `driver/vm.c` | 绑槽与解绑调用的 `RkgVmActive`、`RkgVmIdle`、`RkgVmAsAvailable`。 |

## 依赖

- 依赖：`driver/engine.c` 的槽数与接口映射；`driver/vm.c` 的 AS 槽；`driver/gem.c` 的内核 BO；`driver/jobseq.c` 的环参数检查；`driver/reset.c` 的复位请求；`driver/heap.c` 的 tiler 堆。
- 被依赖：`driver/submit.c` 的调度线程每轮调用绑槽与事件处理；`driver/ddi_ctx.c` 的上下文创建与 `driver/ddi_tdr.c` 的 TDR DDI；`driver/escape.c` 的状态查询。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 槽表、绑槽、优先级、换出与轮转、锁与并发规则、设计选择。 |
| [reference.md](reference.md) | 调度入口函数、注册表开关、日志行、计数器、查询字段。 |
| [platform.md](platform.md) | 本模块的编槽做法、开发板实测值、VidSch 的相关规则；槽位接口见外部文档。 |
| [testing.md](testing.md) | 测试工具、判据、验证记录、未覆盖项。 |
| [troubleshooting.md](troubleshooting.md) | 现象、原因、检查方法、处理。 |

## 术语

| 术语 | 指代 |
|---|---|
| CSG | 命令流组。固件调度和占槽的单位 |
| 槽位 | CSG 槽位。本板 8 个，同一时刻放一个组 |
| 在槽 | 组的 `Slot >= 0`，已绑到某个槽位 |
| 离槽 | 组的 `Slot == -1`，不在任何槽位 |
| 换出 | 给在槽组发 SUSPEND，等固件确认后解绑 |
| 换入 | 把离槽组重新绑槽，挂起过的组发 RESUME |
| 冻结 | 换出时组还有正在执行的作业，作业留在固件挂起缓冲里，换入后继续 |
| 固件优先级 | CSG `endpoint_req` 里的 4 位优先级，值越大越优先 |
| 档位 | 组的优先级类别：LOW、MEDIUM、HIGH |
| 时间片 | 一个组连续在槽的时长上限，缺省 50 ms |
| 等槽组 | 有作业、因槽位或 AS 不够而绑不上槽的组 |
