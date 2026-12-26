---
id: KMD-HWS-HWQ
title: 硬件上下文与硬件队列
paths:
  - driver/hwq.c
  - driver/hwq.h
  - driver/hwq_calc.c
  - driver/group.c
  - driver/paging.c
  - driver/ddi.c
  - driver/ddi_ctx.c
  - driver/render.h
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu.h
  - test/hosttest_core.c
  - test/run-core.ps1
---
# 硬件上下文与硬件队列

本模块实现硬件调度一族的四个建毁 DDI：`CreateHwContext`、`DestroyHwContext`、`CreateHwQueue`、`DestroyHwQueue`。硬件上下文映射成一个 WDDM 任务组，硬件队列映射成组里新占的一个 CS 队列号，与现有的组、队列与内核对象共用同一套结构。系统上下文与 GDI 空上下文上的队列没有组，本模块只建簿记，提交由 CPU 执行（见[硬件队列提交与进度栅栏](../hwq-submit/README.md)）。

## 职责

- 挂表：`HwSch` 为 1 时 `DriverEntry` 把四个 DDI 挂进初始化表，其余取值下四个槽位保持 NULL，见[硬件调度](../README.md)的开关与挂表。
- 建硬件上下文：所在进程有内核对象预留区时建一个 WDDM 任务组（`RkgGroupCreateWddmEx`，与普通上下文同一条建组路径）；没有预留的进程（系统设备）只建簿记，不建组。
- 建硬件队列：有组的归属在组里新增一个 CS 队列号，分配环（进程的内核对象预留区）与接口页（MCU 窗口），记下系统提供的进度栅栏句柄与两个映射（`[SDK: shared/d3dkmddi.h:1648-1659]`）。
- 系统与 GDI 上下文带 `HwQueueSupported` 时接受这个标志，并在其上建无组队列。接受条件与分路见[无组队列与上下文标志](design.md#KMD-HWS-HWQ-PATH%20无组队列与上下文标志)。
- 拆硬件队列与硬件上下文：队列只拆最后一个 CS 号；上下文先把残留队列拆干净，再终止组。
- 拒绝并写原因：句柄、节点、引擎状态、私有数据长度与字段、队列数、优先级、环长、进度栅栏映射各有一类原因；同一具体原因只写第一次，之后每 64 次写一行计数（`RkgHwqRejectGate`）。
- 计数：四个 DDI 各占 `Dev->Diag.HwDdi[]` 的一项，进 `stop device: ddi counts` 汇总行。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 硬件上下文 | `KMD-HWS-HWQ-CTX` | `RKG_HWCTX` 对象、两条建组路径、私有数据缺省、句柄核对、销毁与设备拆除时的代为销毁 | `driver/hwq.c` 的 `RkgDxgkCreateHwContext`、`RkgDxgkDestroyHwContext`、`RkgHwCtxPrivDefaults`、`RkgHwCtxLink`、`RkgHwCtxUnlink`、`RkgHwCtxDestroy`、`RkgHwCtxCleanupDevice`、`RkgHwCtxFromHandle`；`driver/hwq_calc.c` 的 `RkgHwCtxPlan`、`RkgHwqCreateHwContextEntry` |
| 硬件队列的建立 | `KMD-HWS-HWQ-QADD` | 有组队列的建立、归属解析、队列号分配、私有数据判定、组里的环与接口页、同步对象 | `driver/hwq.c` 的 `RkgDxgkCreateHwQueue`、`RkgHwqOwnerResolve`；`driver/hwq_calc.c` 的 `RkgHwQueueAllocIndex`、`RkgHwQueuePrivPlan`；`driver/group.c` 的 `RkgGroupAddHwQueue` |
| 队列号的拆除与回收 | `KMD-HWS-HWQ-QFREE` | 在槽先停该 CS、作业带错了结、停不下才终止组；末位的号缩回、中间的号记为废弃（Dead）；拆号后环与接口页的保留链与释放 | `driver/hwq.c` 的 `RkgDxgkDestroyHwQueue`、`RkgHwqOwnerGroup`；`driver/group.c` 的 `RkgGroupRemoveHwQueue`、`RkgGroupZombieTakeLocked` |
| 无组队列与上下文标志 | `KMD-HWS-HWQ-PATH` | `HwQueueSupported` 的接受判定、系统与 GDI 上下文上的无组队列、队列路径分路、上下文与设备拆除时的收尾 | `driver/hwq.c` 的 `RkgHwqQueuePath` 调用点、`RkgHwqOwnerGroup`、`RkgHwqTeardownContextQueues`；`driver/hwq_calc.c` 的 `RkgHwqAcceptHwQueueSupported`、`RkgHwqNullCtxPlan`、`RkgHwqOwnerFromMagic`、`RkgHwqQueuePath`；`driver/ddi_ctx.c` 的 `RkgCreateUserContext`、`RkgCreateNullContext` |
| 进度栅栏的内核映射 | `KMD-HWS-HWQ-MAP` | 建队列时选进度栅栏的写地址来源、按分页进程页表建驱动映射、拆队列时放映射 | `driver/hwq.c` 的 `RkgHwqFenceMapRelease`；`driver/hwq_calc.c` 的 `RkgHwqCreateFencePlan`；`driver/paging.c` 的 `RkgPagingFenceMap`、`RkgPagingFenceUnmap` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 开关 `HwSch`、特性握手、节点元数据三个位 | [接口版本与特性握手](../version-feature/README.md) |
| 提交入队、进度栅栏的写值与中断上报 | [硬件队列提交与进度栅栏](../hwq-submit/README.md) |
| 优先级带、量子与宽限期 | [优先级带与调度属性](../priority-bands/README.md) |
| `SuspendContext`、`ResumeContext`、引擎复位 | [上下文挂起恢复与引擎复位](../suspend-reset/README.md) |
| 组的绑槽、换出、时间片与固件优先级 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md) |
| 组与上下文的普通创建、销毁 | [上下文与任务组](../../scheduling/contexts/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/hwq.c` | 四个 DDI 入口、拒绝日志的限频、硬件上下文与硬件队列的驱动对象、无组队列的收尾 |
| `driver/hwq.h` | `RKG_HWCTX`、`RKG_HWQ` 两个对象、四个 DDI 的声明、私有数据判定的常量与原型、`RkgDiagCountHwDdi` |
| `driver/hwq_calc.c` | 纯判定：`RkgHwCtxPlan`、`RkgHwQueueAllocIndex`、`RkgHwQueuePrivPlan`、`RkgHwqCreateHwContextEntry`、`RkgHwqCreateFencePlan`、`RkgHwqNullCtxPlan`、`RkgHwqQueuePath`、`RkgHwqOwnerFromMagic`、`RkgHwqAcceptHwQueueSupported`、`RkgHwqDdiReturn`、`RkgHwqRejectAction`、`RkgHwDdiName` |
| `driver/group.c` | `RkgGroupAddHwQueue`、`RkgGroupRemoveHwQueue`，在槽拆除的保留链（`RkgGroupZombieTakeLocked`）；建组时的同步对象按 8 个队列预分 |
| `driver/paging.c` | `RkgPagingFenceMap`、`RkgPagingFenceUnmap`：把进度栅栏的 GPU VA 换成内核可写地址 |
| `driver/ddi.c`、`driver/ddi_ctx.c` | 挂表与 `ddi counts` 行补打四个计数（`ddi.c`）；`CreateDevice` 初始化硬件上下文链、`DestroyDevice` 的收尾、`RkgCreateUserContext` 与 `RkgCreateNullContext` 的接受路径（`ddi_ctx.c`） |
| `driver/render.h` | `RKG_DEVICE` 的 `HwCtxList` 与 `HwContexts`；组的门上限 `RKG_WDDM_GROUP_LIMIT`；两个组函数与保留链的原型 |
| `driver/rk3588gpu_wddm.h` | `RKG_HWQ_PRIV`（硬件队列私有数据） |
| `driver/rk3588gpu.h` | `Diag.HwDdi[]`（4 槽，结构尾部追加，不进 `0xE01`） |
| `test/hosttest_core.c` | H42：私有数据四档长度 × 队列数 0～9、队列号分配、DDI 名字；KMD-HWS-HWQ：启动快照与具体原因判定；KMD-HWS-HWQ：两种上下文归属、两个建队列地址都为 0 时的建队列与提交完成、GDI 空上下文 flags `0x16` / `0x6` 的接受判定与 GDI 路分档 |
| `test/run-core.ps1` | 把 `hwq_calc.c` 编进主机单测 |

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `ddi: hardware scheduling DDIs hooked (HwSch=1: …)` | `I` | 硬件调度 DDI 已挂表。只在开关 1 时出现 |
| `ddi: create hw context <指针> on device <指针>: rt <指针> node <u> flags 0x<x>; wddm group\|bookkeeping only … queues <u> (priv <u> bytes, process <p> leaves <u>)` | `I` | 硬件上下文已建。`bookkeeping only` 表示所在进程没有预留，没有建组 |
| `ddi: create hw queue <指针> on hw context <指针> (group <u>): rt <指针> cs <u> prio <u> ring <u>; progress fence h <u> cpu <p> gpu <llx> (priv <u> bytes)` | `I` | 有组的硬件队列已建。`cs` 是组里的 CS 队列号 |
| `hwq: create hw queue input: context <p> rt queue <p> flags 0x<x> (DisableGpuTimeout … NativeProgressFence <u> …) priv <p>+<u> progress fence h <u> cpu <p> gpu <llx>` | `I` | 每次建队列首先记录全部入参，成功与失败路径都写 |
| `ddi: create hw queue <p> on context <p> (system context, no group): rt <p>; progress fence h <u> cpu <p\|NULL> gpu <llx> …` | `I` | 系统上下文的无组队列已建。两个地址都为 0 时写 `no create-time fence, each submission supplies the write address` |
| `ddi: create hw queue <p> on context <p> (gdi context, no group): rt <p>; flags 0x<x> progress fence h <u> cpu <p\|NULL> gpu <llx> …` | `I` | GDI 空上下文的无组队列已建 |
| `hwq: context <p>: <u> hw queue(s) torn down <原因>`；`hwq: context <p>: <u> system queue(s) and <u> gdi queue(s) torn down <原因>` | `I` | 拆上下文时按路分计数 |
| `ddi: null context <p> (gdi, no group): HwQueueSupported accepted (HwSch <l>, os allows <l>, declared <l>): …` | `I` | GDI 空上下文接受了 `HwQueueSupported` |
| `ddi: null context on device <p>: flags 0x<x> ask for HW queues (GdiContext <u>, HwQueueSupported 1) -> STATUS_NOT_SUPPORTED (HwSch …, os allows …, declared …)` | `W` | 硬件调度没有生效时的拒绝，写出对象、`flags` 取值与开关、系统状态 |
| `sched: wddm group <u> queue <u> added (hw queue): …, slot <l> (takes effect on the next bind)` | `I` | 组里新占一个 CS 号。`slot` 是组当前所在槽，-1 表示不在槽 |
| `sched: wddm group <u> queue <u> removed (hw queue), <u> queue(s) left, slot <l>`（可带后缀 `; ring/iface kept until the group leaves the slot`） | `I` | 拆掉一个队列号。带后缀表示组在槽，环与接口页留到组离槽 |
| `ddi: destroy hw queue (cs <u>, progress fence h <u>)` | `I` | 硬件队列已拆 |
| `hwq: hw queue <p>: progress fence mapping <p> (gpu va <llx>) released` | `D` | 拆队列放掉驱动建的映射 |
| `hwq: <对象> <字段> <取值> -> STATUS_…` | `W`，同一具体原因只写第一次 | 拒绝。之后每 64 次写一行 `hwq: same rejection, total <n>: <短原因>` |
| `diag: stop device: ddi counts: … CreateHwContext=<n> DestroyHwContext=<n> CreateHwQueue=<n> DestroyHwQueue=<n>` | `I` | 四个 DDI 的计数接在既有汇总行（只写非零项） |

## 测试

- 主机单测：`pwsh -NoProfile -File test\run-core.ps1`。H42 按私有数据四档长度乘以队列数 0～9 逐格核对队列号与判定，KMD-HWS-HWQ 核对启动快照，KMD-HWS-HWQ 核对归属、栅栏来源与 GDI 分档。
- 开发板实测（级别 30，开关 1）：系统在 `StartDevice` 返回后先查询能力、取节点元数据，再建设备、进程与分页进程的系统上下文，随后在系统上下文上建硬件队列；GDI 空上下文以 `flags 0x16` 来建，删掉开关后同一个上下文是 `flags 0x6`，只差 `HwQueueSupported` 一位。GDI 队列执行了 10 次提交，`SubmitCommandToHwQueue` 共 3235 次。
- 未上板：系统给 `CreateHwContext` 与 `CreateHwQueue` 送什么非零私有数据；`D3DKMTCreateHwContext` 在本系统上是常量桩，经这条路无法创建硬件上下文（见[用户态建上下文的系统条件](design.md#用户态建上下文的系统条件)）。

## 依赖

- 依赖：[接口版本与特性握手](../version-feature/README.md)的开关 `HwSch`、`HwSchActive` 与节点元数据，以及进程的内核对象预留区（环与同步对象放在那里）。
- 依赖：[槽位调度与优先级](../../scheduling/slot-scheduling/README.md)的建组路径 `RkgGroupCreateWddmEx`、`SchedLock`、`RkgGroupCanAccept` 与绑槽。
- 依赖：[显存管理](../../memory/README.md)的内核缓冲与进程地址空间：环、接口页、同步对象都是常驻内核缓冲。
- 被依赖：[硬件队列提交与进度栅栏](../hwq-submit/README.md)用 `RKG_HWQ` 记的队列号与进度栅栏。
- 被依赖：`driver/ddi_ctx.c` 的两个建上下文入口与两个销毁入口；`kmtsmoke -hwqueue` 按本模块的私有数据格式建队列并提交。

## 本目录的文件

- [design.md](design.md)：对象模型、建毁流程、无组队列的分路、进度栅栏映射的建立与释放、设计选择。

## 术语

| 术语 | 指代 |
|---|---|
| 硬件上下文 | Windows 硬件调度下的上下文对象，本驱动映射成一个 WDDM 任务组 |
| 硬件队列 | Windows 硬件调度下的提交目标，有组时映射成组里新占的一个 CS 队列号 |
| 无组队列 | 系统上下文与 GDI 空上下文上的硬件队列：不占 CS 号，提交由 CPU 执行 |
| 进度栅栏 | 每个硬件队列一个监视栅栏，完成时驱动把 64 位进度值写到系统的内核映射 |
| 内核对象预留区 | 每进程 256 MiB 的 GPU VA 预留，组的环与同步对象等内核对象放在那里 |
| 保留链 | 组上的 `ZombieBo`：拆掉队列号时固件仍在引用的环与接口页，等组离槽后释放 |
