# 任务组全部挂起的接口与日志

本文件列 GPU 断电前挂起全部在槽组的入口、返回值、日志行与计数器。做法见 [design.md](design.md)。

- 文档号：`KMD-HIB-GSUSP`。

## 逐槽请求与收尾

| 项 | 内容 |
|---|---|
| 函数 | `NTSTATUS RkgSchedSuspendAllLocked(PRKG_ENGINE Eng)`，原型在 `driver/pwrsave.h` |
| 调用者 | `RkgEngineSuspend`，在硬件门独占与调度锁下、PASSIVE 级调用 |
| 前置条件 | 看门狗已停、调度线程已被硬件门独占挡住、硬件可用（否则返回失败） |
| 作用范围 | 只动 CSG 槽位与组状态；不关 AS、不停 MCU、不动固件段与内存池 |

纯判定：

| 函数 | 输入 | 输出 |
|---|---|---|
| `RkgPsSlotRequest(Present, State, CanRun)` | 一个槽的占用 | 第一次请求：`RKG_PS_ACT_NONE`、`SUSPEND`、`TERMINATE` |
| `RkgPsSlotRequestResv(Present, State, CanRun, Unlinked)` | 同上，加预留区是否不可达 | 同上；本来是 `SUSPEND` 而 `Unlinked` 非 0 时回 `TERMINATE` |
| `RkgPsPlan(In, Out)` | 8 槽的占用、预留区是否不可达与 ack、硬件是否可用、清缓存是否失败 | 每槽的动作与去向、两批掩码、各计数、整体结果 |
| `RkgResvGroupDecide(In)`（`driver/resvlink.h`） | 原因 `RKG_RG_CAUSE_PWRSUSP`、组状态、能否运行、预留区是否可达 | 能运行的组：可达回 `RKG_RG_SUSPEND`，不可达回 `RKG_RG_KEEP_UNMAPPED`；其余回 `RKG_RG_NONE` |

`RkgPsPlan` 的输入与输出结构是 `driver/pwrsave.h` 的 `RKG_PS_IN` 与 `RKG_PS_PLAN`。逐槽输入的 `Unlinked` 由 `driver/group.c` 的挂起门 `RkgGroupSuspendGate` 给出：它取 `RkgProcessResvLinked`，交给 `RkgResvGroupDecide`，结果是 `RKG_RG_KEEP_UNMAPPED` 时置 1。调度器的换出用同一个挂起门。`RKG_PS_PLAN.UnlinkedCount` 是因预留区不可达由 `SUSPEND` 改成终止的组数。

## 返回值

| 值 | 含义 | 调用者 |
|---|---|---|
| `STATUS_SUCCESS` | 全部组已按判定收好：保留的记 `SUSPENDED`，终止的记 `TERMINATED` | 继续停 MCU、断电 |
| `STATUS_DEVICE_HARDWARE_ERROR` | 清 L2/LSC 失败、有终止没 ack、或硬件不可用 | 退回冷路径 |

没 ack 的组不会留在槽上：状态记 `TERMINATED`、解绑、正在执行与待发的作业带错完成。冷路径的 `RkgSchedKillAll` 对它们幂等。

## 日志行

日志前缀是 `pwrsave:`。每槽一行，槽号、组、动作、ack 用时与去向都写在同一行。字符串用英文。

| 情形 | 行 | 级别 |
|---|---|---|
| 空槽 | `pwrsave: CSG <n>: empty` | `D` |
| 挂起保留 | `pwrsave: CSG <n> group <G>: suspend, acked (<us> us) -> kept suspended` | `I` |
| 本来就在挂起状态 | `pwrsave: CSG <n> group <G>: none, not requested (0 us) -> kept suspended (was already suspended)` | `I` |
| 不能运行、终止确认 | `pwrsave: CSG <n> group <G>: terminate, acked (<us> us) -> terminated (cannot run)` | `W` |
| 终止没 ack | `pwrsave: CSG <n> group <G>: terminate, no ack (<us> us) -> terminated (terminate not acked)` | `W` |
| 挂起超时 | `pwrsave: CSG <n> group <G>: suspend, no ack (<us> us); escalate terminate acked (<us> us) -> terminated (suspend timed out)` | `W` |
| 挂起超时、补发的终止也没 ack | 同上，`escalate terminate` 后是 `no ack` | `E` |
| 清缓存失败 | `pwrsave: CSG <n> group <G>: suspend, acked (<us> us) -> terminated (cache flush failed)` | `W` |
| 预留区不可达（原因行，写在请求之前） | `pwrsave: CSG <n> group <G> (vm <id>, process <p> pid <pid>): the reservation is not linked, a suspend would write the CS state (tiler heap context) into it; terminate requested instead, the CS state is lost and the group is not resumed (occurrence <k>)` | `W` |
| 预留区不可达、终止确认 | `pwrsave: CSG <n> group <G>: terminate, acked (<us> us) -> terminated (reservation not linked)` | `W` |
| 预留区不可达、终止没 ack | `pwrsave: CSG <n> group <G>: terminate, no ack (<us> us) -> terminated (terminate not acked)` | `W` |
| 汇总 | `pwrsave: suspend all (<n> slots): <k> kept suspended, <t> terminated, flush <ok\|failed\|not needed> (<us> us) -> <all suspended\|mixed\|all terminated\|empty>` | `I`，返回失败时 `E` |
| 汇总、返回失败 | 汇总行之后：`pwrsave: suspend all failed (result <r>, no-ack terminates <n>): caller must fall back to the cold power path` | `W` |

- `us` 是这一槽等 ack 的用时，由 `GpuNow100ns` 计算，单位微秒。挂起超时的典型值是 114238 附近：1 ms 轮询被推迟。
- `flush` 只在有挂起确认时才做；没有挂起确认写 `not needed`。
- 温路径不写冷路径的 `I sched: engine stop: <n> groups terminated`，那个计数来自 `RkgSchedKillAll`。温路径保留的组数看汇总行。
- 预留区不可达的原因行按 `occurrence` 去重：驱动加载以来的前 8 次与此后每 256 次各写一行，其余只计数。逐槽行每次都写。预留区不可达的组记在汇总行的 `terminated` 里。

## 计数器

| 字段 | 何时加一 |
|---|---|
| `Eng->WStat.Suspends` | 每个挂起确认、解绑的组 |
| `Eng->WStat.SuspendTimeouts` | 每个挂起超时、改发终止的组 |
| `RkgPsUnlinkedTerms`（`driver/group.c` 的文件内变量） | 每个因预留区不可达改发终止的组；只用于原因行的 `occurrence` 与去重 |

前两个计数器只进 `sched counts` 日志，`0xE01` 的布局不变。本模块没有注册表开关，也没有 Escape：是否调用由引擎的挂起入口决定，返回失败时调用者采用冷路径。

## 引擎的挂起与恢复

| 项 | 内容 |
|---|---|
| 函数 | `NTSTATUS RkgEngineSuspend(PGPU_DEVICE Dev)`、`NTSTATUS RkgEngineResume(PGPU_DEVICE Dev)`，原型在 `driver/pwrsave.h`，实现在 `driver/engine.c` |
| 调用者 | 温断电与温重启，持 `CtlLock`、PASSIVE 级 |
| 挂起的前置条件 | 引擎可用、硬件可用；看门狗由本函数停 |
| 恢复的前置条件 | 引擎已挂起，硬件已上电、软复位、重拷固件段并启动 MCU |
| 作用范围 | 挂起：停看门狗、取硬件门独占、组挂起、解绑用户 AS、置状态；恢复：清 AS 分配记录、还原屏蔽、重开 rundown、置状态、唤醒调度线程。都不动组对象、VM、固件段与内存池 |

| 返回 | 含义 | 调用者 |
|---|---|---|
| `STATUS_SUCCESS` | 已挂起（或本来已挂起）、已恢复（或本来就可用） | 继续停 MCU，或交给调度线程绑回组 |
| `STATUS_INVALID_DEVICE_STATE` | 状态转移的非法边（已停、故障、复位中） | 保持原状态，采用冷路径或完整 bringup |
| `STATUS_DEVICE_HARDWARE_ERROR` | 组挂起失败（清缓存失败、有终止没 ack、硬件不可用） | 挂起已退回可用，采用冷路径 |

纯判定：

| 函数 | 输入 | 输出 |
|---|---|---|
| `RkgPsEngineNext(Op, State)` | 动作 `RKG_PS_ENG_OP_SUSPEND`、`RESUME`、`STOP`，当前状态 | 新状态，或 `RKG_PS_ENG_ILLEGAL` |
| `RkgPsSubmitRoute(EngState, Faulted, Bound)` | 引擎状态、是否判死、组是否在槽且硬件可用 | `RKG_PS_SUB_PUSH` 或 `RKG_PS_SUB_DEFER` |
| `RkgPsEntryGate(EngState, RundownCompleted)` | 引擎状态、rundown 是否已收掉 | `RKG_PS_GATE_OK`、`RKG_PS_GATE_REF_STATE`、`RKG_PS_GATE_REF_RUNDOWN` |

引擎状态的值：0 已停、1 可用、2 复位中、3 故障、4 已挂起。4 定义在 `driver/render.h`（`RKGPU_ENGINE_SUSPENDED`）。

日志行（前缀 `engine:` 与 `vm:`，字符串用英文）：

| 情形 | 行 | 级别 |
|---|---|---|
| 挂起开始 | `engine: suspend from <state>` | `I` |
| 挂起成功 | `engine: suspended (READY -> SUSPENDED): <k> group(s) kept, <m> AS slot(s) unbound, submissions are queued until resume` | `I` |
| 已挂起再挂起 | `engine: already suspended (<k> group(s) kept, <m> AS slot(s) unbound), nothing to do` | `I` |
| 非法边 | `engine: suspend refused from <state>: only Ready can suspend; caller must use the cold power path` | `E` |
| 组挂起失败 | `engine: suspend failed at the group suspend step (0x<status>, <k> group(s) kept): state back to Ready, caller must fall back to the cold power path` | `E` |
| 解绑一个 AS 槽（AS 已确认停用：本次停用成功，或此前已因页错误、进程销毁关掉） | `vm: AS<n> -> UNMAPPED (engine suspend), vm <id> (seq <n>) kept with its page tables` | `I` |
| AS 关不掉 | `vm: AS<n> disable on suspend failed 0x<status>; slot released anyway (vm <id> kept)` | `W` |
| 解绑一个没有走完停用的 AS 槽（紧随上一行，或 GPU 寄存器不可用、没有发停用） | `vm: AS<n> slot released without a completed AS disable (engine suspend: <原因>), vm <id> (seq <n>) kept with its page tables`，原因为 `the AS disable failed at UNMAPPED or at the cache flush` 或 `GPU registers not usable`。停用失败时是哪一步失败看前面的行：`UNMAPPED FAILED`（AS 状态未知），或 `UNMAPPED done` 之后清缓存 `TIMEOUT`（硬件 AS 已是 `UNMAPPED`），见 [`process-vm/reference.md`](../../memory/process-vm/reference.md) 的日志表 | `W` |
| 恢复成功 | `engine: resumed (SUSPENDED -> READY, gen <g>): <k> group(s) kept, masks gpu <a> mmu <b> job <c>` | `I` |
| 恢复时还有绑着的槽 | `vm: resume cleared <n> AS slot(s) still bound after suspend` | `W` |
| 挂起期间的提交 | `submit: engine suspended: fence <f> on wddm group <G> queued for resume (<n> job(s), <c> such submits)` | `I` |
| 挂起期间激活 AS | `vm: activate vm <id> refused: engine suspended (no AS slot until resume)` | `D` |

计数器：

| 字段 | 何时加一 |
|---|---|
| `Eng->WStat.PsSubmits` | 已挂起时到达的 WDDM 提交 |
| `Eng->WStat.PsDroppedFaults` | 已挂起时空转的调度线程跳过的页错误位 |
| `Eng->PsSuspendedGroups` | 不计数：每次挂起覆盖成保留的组数 |
| `Eng->PsUnboundVms` | 不计数：每次挂起覆盖成解绑的 AS 槽数 |

引擎入口被拒的行见[温断电与温重启](../warm-power/reference.md)的“引擎入口的放行”一节。

开关：无。温路径是否调用由 `WarmPower` 决定，见[温断电与温重启](../warm-power/reference.md)。
