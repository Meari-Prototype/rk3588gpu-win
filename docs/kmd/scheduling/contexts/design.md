# 上下文与任务组的设计

本文件写上下文与组的对象归属、建立顺序、状态变化、销毁路径和故障收尾。

## 概述

一次 `CreateContext` 给 dxgkrnl 一个不透明句柄。普通上下文背后是一个组；组什么时候上 GPU、占哪个 CSG 槽，由[槽位调度与优先级](../slot-scheduling/README.md)决定。对象与引用如下。

| 对象 | 创建者 | 生命周期 | 引用与约束 |
|---|---|---|---|
| `RKG_DEVICE` | `CreateDevice` | 到 `DestroyDevice` | 每个 dxgkrnl 设备一个；字段有 `hRtDevice`、`hKmdProcess`、管理员位、`CtxList` |
| `RKG_CONTEXT` | `CreateContext` | 到 `DestroyContext` 或 `DestroyDevice` | 交给 dxgkrnl 的 `hContext` 就是它的指针；普通上下文持一个组引用 |
| `RKG_GROUP` | 普通上下文的 `CreateContext` | 组引用归零后进释放链 | 槽、正在执行的作业各持一个引用；WDDM 组不进文件的句柄表 |
| `RKG_VM` | 进程地址空间模块 | 随进程 | 组持一个引用，直到组释放 |

- `hContext` 的校验只比 `RKG_CONTEXT_MAGIC`；提交时另比 `C->Dev`，防止把别的适配器的句柄传进来（`RkgDxgkSubmitCommandVirtual`）。
- 组的 `Handle` 是 `0x1000 + 序号`，只作日志编号；驱动没有用户可见的组句柄表。Escape 只能经 `hContext` 找到组（`RkgGroupEscGetState`）。
- 组的引用计数归零后挂 `Eng->GroupRelease`，调度线程下一轮在锁外调 `RkgGroupFree` 放内核缓冲和 VM 引用。

## KMD-SCH-CTX-LIFE 上下文与组的建立

### 触发条件

当 dxgkrnl 调 `DxgkDdiCreateContext` 时，驱动按 `CreateContext.Flags` 与私有数据分流：

- `Flags.SystemContext` 为 1 时走系统上下文，不校验私有数据。
- `Flags.GdiContext` 为 1 且私有数据为 0 时走空上下文。
- 其余走普通上下文，要求 `pPrivateDriverData` 指向长度至少 104 B 的 `RKG_CTX_PRIV`。

### 流程

普通上下文分两段：`CreateContext` 只建簿记和内核缓冲，第一次有作业且绑槽条件成立时才上 GPU。

1. 私有数据拷到栈上，校验 magic、版本、`Flags == 0`、`QueueCount` 在 1..8、节点为 0（`RkgCreateUserContext`）。
2. 要硬件队列时，只有硬件调度开关打开且系统允许才接受，否则返回 `STATUS_NOT_SUPPORTED`。
3. 引擎状态必须是 `READY` 或 `RESETTING`，否则返回 `STATUS_DEVICE_NOT_READY`。
4. 现有 WDDM 组数达到 64 返回 `STATUS_DEVICE_BUSY`。
5. 经 `hKmdProcess` 找进程和 VM；进程没有预留区或 GPU 内核驱动的叶表时返回 `STATUS_INSUFFICIENT_RESOURCES`。
6. 组参数检查：优先级、三个 core mask、每类最大核数、队列数不超过 CS 槽数、每队列环大小和优先级（`RkgGroupCheckParams`）。
7. 建组对象和内核缓冲：挂起缓冲两个，大小取自固件全局摘要；命令环、同步对象、接口页的位置和大小见[内核缓冲与 tiler 堆](../../memory/kernel-buffers/design.md#地址来源)；状态 `CREATED`、槽 `-1`（`RkgGroupBuild`、`RkgGroupCreateWddmEx`）。
8. 建 `RKG_CONTEXT`，挂设备的 `CtxList`，回填 `ContextInfo`，把指针写回 `hContext`。

绑槽推后，条件与步骤见[绑槽](../slot-scheduling/design.md#KMD-SCH-SLOT-BIND%20绑槽与启动)。

系统上下文：

- 驱动跳过私有数据校验，只建 `RKG_CONTEXT`，`System = TRUE`（`RkgDxgkCreateContext` 的系统上下文分支）。
- 系统上下文不建组、不占 CSG 槽、没有队列；`Group` 为 `NULL`。
- 它与其它上下文一样挂 `Device->CtxList`：dxgkrnl 正常先调 `DestroyContext`；没有调时 `DestroyDevice` 代为销毁（先拆它的硬件队列）。
- 节点必须是 0。
- `ContextInfo` 按分页记录的大小填，见[接口](reference.md#ContextInfo%20回填)。

空（GDI）上下文：

- dxgkrnl 给 GDI 设备建 `GdiContext` 上下文，且不带 D3D 用户态驱动的私有数据时走空上下文分支（`RkgCreateNullContext`）。
- 空上下文不建组、不占槽、不访问 GPU；提交按序完成，不执行 GPU 命令流。私有数据里带 Blt / ColorFill 记录时由 CPU 执行，之后仍然登记完成。
- `Null = TRUE`，`Group = NULL`；销毁与其它上下文共用 `RkgContextDestroy`，只是跳过组销毁。
- 带私有数据的 `GdiContext` 会进普通上下文分支。代码只按"有无私有数据"分流，不按 `GdiContext` 一刀切。

### 组的初始状态

| 状态 | 含义 | 能收作业 |
|---|---|---|
| `CREATED` | 簿记已建，未绑槽 | 是 |
| `ACTIVE` | 在 CSG 槽上，固件可调度 | 是 |
| `SUSPENDED` | 已换出槽，等 RESUME | 是 |
| `TERMINATED` | 已终止，不再使用 | 否 |
| `DEAD` | 复位后置，不再使用 | 否 |

- `RkgGroupCanAccept` 还排除 `Destroyed`、`Timedout`、`Fatal` 和非 0 的 `FatalQueues`。
- 组不能收作业时，提交仍返回成功：作业按取消完成，fence 按序退役，节点不会因此等不到上报。

### 绑槽

`CreateContext` 不绑槽、不写 CSG/CS、不写门铃寄存器；调度线程在组有作业且根表与预留区就绪时绑槽，成功后组转 `ACTIVE`（`RkgSchedBindWaitingLocked`）。绑槽条件与步骤、START / RESUME 的 ack 和没 ack 时留槽见[槽位调度与优先级的设计](../slot-scheduling/design.md#KMD-SCH-SLOT-BIND%20绑槽与启动)。

## KMD-SCH-CTX-FREE 销毁与故障收尾

### 流程

`DestroyContext`：

1. 从 `Device->CtxList` 摘下，减 `Contexts`，放呈现登记，拆本上下文上的硬件队列，清 magic（`RkgContextDestroy`，四种上下文共用这一份，按类型分派）。
2. 普通上下文调 `RkgGroupDestroyWddm`：置 `Destroyed`，从 `WddmGroups` 摘链，在槽就发 TERMINATE、等 ack、解绑，再放上下文持有的组引用。
3. 组引用归零后进释放链放内核缓冲；销毁后调一次 `RkgRetireAdvance`，把带错完成的作业按序上报。
4. 空上下文与系统上下文没有组，只放内存；视频上下文另减视频上下文数，影子页表归进程，不在这里释放。

组的终止后处理（`RkgGroupKillLocked`）：

- 正在执行的作业按原因带错完成：Fatal 队列返回 `STATUS_INVALID_PARAMETER`，超时返回 `STATUS_IO_TIMEOUT`，其余返回 `STATUS_CANCELLED`。
- 每队列的 GPU 端 syncobj 写最后 seqno，status 写 `~0`，解开等它的 CS。
- 中途抢占保留的提交随组作废。

设备销毁（`RkgDxgkDestroyDevice`）：

- `DestroyDevice` 反复从 `CtxList` 取上下文，逐个调 `RkgContextDestroy`，并记 `W` 日志；四种上下文都在这个范围内。
- 无组队列（系统与 GDI 上下文上的硬件队列）随所属上下文由 `RkgHwqTeardownContextQueues` 拆掉，不另按 `SysHwQList` 清理。随后 `RkgHwCtxCleanupDevice` 代为销毁还挂着的硬件上下文。
- `CtxList` 空后才摘设备链表、放设备；剩余 `Contexts` 非 0 只记日志。

### 故障路径

- 页错误：`RkgSchedHandleMmuFaults`（本模块，`driver/group.c`）在地址空间模块（`driver/vm.c` 的 `RkgVmFaultsTake`）关掉出错的 AS、放掉 `AsLock` 与 `HwGate` 之后调 `RkgGroupKillVm`；本模块杀掉该 VM 所有在槽 `ACTIVE` 组，并取最早未完成的 fence 作为肇事包。上报见[页错误处理](../../recovery/page-faults/README.md)。
- TDR：复位前的 `RkgSchedPreReset` 收掉所有在槽组，置 `DEAD`，按正在执行的作业区分肇事与无辜；不在槽的 `CREATED` / `SUSPENDED` 组也置 `DEAD`。
- 单引擎复位只终止受害组：`RkgSchedTerminateVictimsLocked` 按编号表挑组，在槽 `ACTIVE` 的一次全发 TERMINATE、逐槽等 ack；全部 ack 后逐组收尾（收残留事件、复位 CS 槽、解绑、带错完成、丢弃保留项）。不在槽的受害组只置 `DEAD` 并收尾，其他组不动。任一槽不 ack 时置判死并由调用者返回失败，交整卡复位收拾。
- 复位后上下文对象还在，但组已 `DEAD`，后续提交只按取消完成。程序要销毁并重建上下文或设备。
- 引擎停止（D3、`StopDevice`）收掉在槽组，并把不在槽的组置 `TERMINATED`；D0 后旧上下文不能继续用。

### 并发与加锁

- `CreateContext`、`DestroyContext` 都在 PASSIVE 调用 `[SDK: d3dkmddi.h:1596-1605、1314-1322]`。
- `Eng->SchedLock` 保护 `WddmGroups`、`Slots[]`、组状态、队列和组的绑槽状态。调度线程与上下文的建立/销毁都在它下面改这些字段。
- 改 CSG/CS 接口或写门铃寄存器前先持 `HwGate` 共享，再持 `SchedLock`；顺序不能反。
- TERMINATE 的 100 ms ack 在 `SchedLock` 内等；`HwGate` 共享也在手上。复位方持 `HwGate` 独占，不会与这条路径互等。
- `Dev->DevListLock` 是自旋锁，只保护 `DevList`、`CtxList` 和 `Contexts`；摘链后放锁，再做组终止和释放。
- 释放链用 `EvtLock` 自旋锁摘链；`RkgGroupFree` 不持锁，在 PASSIVE 放页和内核缓冲。
- 四种上下文的建立与销毁都经同一对函数（`RkgContextNew` 加 `RkgContextPublish`、`RkgContextDestroy`），挂链与摘链都在 `DevListLock` 下。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `CreateContext` 只建组簿记，绑槽延后 | 创建时根表 PA 和环 VA 可能都未就绪；提前 START 时固件取不到命令环，组会停在无法执行的状态。因此建立与绑槽分成两段 | 创建时立即绑槽 START | 维护者决定 |
| 用 `Flags.SystemContext` 识别系统上下文 | dxgkrnl 建系统上下文时不填驱动的私有数据；先校验私有数据会把它拒掉。因此按系统给的标志分流 | 用 `RKG_CTX_PRIV.Flags` 的位识别 | 维护者决定 |
| 无私有数据的 GDI 上下文建成空上下文 | dxgkrnl 会给 GDI 设备建这种上下文，D3D 用户态驱动不参与，不能按普通上下文要求私有数据。因此只建簿记、提交按序完成 | 返回 `STATUS_NOT_SUPPORTED` | 开发板实测（GDI 设备上的 `GdiContext` 上下文带 0 B 私有数据） |
| 组数上限用 64 的护栏，不按槽数拒绝 | 槽满时组应排队或换出；创建时按槽数拒绝会让第 9 个上下文无法工作。因此只拦 64 个组 | 组数达到 CSG 槽数就返回 `STATUS_DEVICE_BUSY` | 维护者决定 |
| WDDM 组用 `0x1000 + 序号` 作日志编号 | 组没有用户可见句柄，Escape 经 `hContext` 找组，编号只需唯一可读。因此单独编号，不占文件句柄表 | 复用文件的 1..128 组句柄表 | 维护者决定 |
| 内核缓冲在释放链里锁外释放 | 固件在 TERMINATE ack 前仍可能访问接口页、挂起缓冲和环。因此释放排到调度线程下一轮的锁外 | TERMINATE 超时也当场解绑并释放 | `driver/group.c` 的 `RkgGroupFree` |
| 组持有 VM 引用到释放链 | 进程可能在组还有正在执行的作业时被销毁，VM 和叶表要活到最后。因此引用随组一起放 | 上下文销毁时立即放 VM | `driver/group.c` 的 `RkgGroupCreateWddmEx`、`RkgGroupFree` |
