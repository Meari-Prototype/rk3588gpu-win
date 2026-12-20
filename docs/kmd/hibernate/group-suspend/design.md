# 任务组全部挂起的设计

本文件写 GPU 断电前把全部在槽任务组挂起的做法：逐槽判定、预留区挂起门、两批请求、清缓存、解绑与日志，以及引擎状态的转移、锁与返回值。代码在 `driver/group.c` 的 `RkgSchedSuspendAllLocked`、`driver/engine.c` 的 `RkgEngineSuspend` 与 `RkgEngineResume`，判定在 `driver/pwrsave_calc.c` 与 `driver/resvlink.h`。参考实现是 panthor 的 `panthor_sched_suspend` 与 `panthor_device_suspend`。

- 文档号：`KMD-HIB-GSUSP`。

## 概述

两个微模块共用 `RKG_ENGINE` 里的一份状态，没有按阶段复制的结构。

| 对象 | 谁写 | 谁读 |
|---|---|---|
| `Eng->Slots[]`：组、CSG 与 CS 接口指针 | 引擎启动时建；绑槽与解绑时改 | 逐槽判定、收尾 |
| `G->State`、`G->Slot` | `RkgCsgSyncStateLocked` 按 ack 改状态，解绑清槽号 | 逐槽判定、调度线程 |
| `Eng->State` | 引擎挂起与恢复 | 提交路径、渲染入口、温断电与温重启 |
| `Eng->PsSuspendedGroups`、`Eng->PsUnboundVms` | 每次挂起覆盖成计数 | 温重启的日志与结果 |
| `Eng->WStat.Suspends`、`Eng->WStat.SuspendTimeouts` | 逐槽收尾时加一 | 日志（`sched counts`） |
| `Eng->PsMask[]`、`Eng->PsMasksSaved` | 挂起保存，恢复还原 | 中断屏蔽的还原 |

组对象、命令环、接口页、同步对象与挂起缓冲在挂起期间都不动。它们只在用户销毁上下文时释放。

## KMD-HIB-GSUSP-SLOT 逐槽请求与收尾

### 触发条件

当引擎要挂起时，`RkgEngineSuspend` 持硬件门独占与调度锁调用 `RkgSchedSuspendAllLocked`。调用者已经停看门狗，调度线程停在共享门外，不会绑槽、写环或读 CSG 接口。

### 流程

全程 PASSIVE 级，下列步骤在一次调用里做完。

1. 读 8 个槽的占用：组是否在槽、组的 `State`、`RkgGroupCanRun` 的结果，以及挂起门 `RkgGroupSuspendGate` 的结果（组所在进程的预留区是否可达，见下面的“预留区挂起门”一节）。
2. 用 `RkgPsSlotRequestResv` 逐槽定第一次请求。能运行且预留区可达的组发 `SUSPEND`；能运行而预留区不可达的组、不能运行的组发终止；空槽与已挂起的组不发。预留区不可达的组另写一行 `W` 日志。
3. 经 CSG 批量请求（`RKG_CSG_UPD_CTX`）一次写完第一批请求（写各槽 CSG 输入区的 `Req`），写一次全局门铃寄存器（doorbell 0，掩码里是 CSG 位），再逐槽等 ack。全部槽共用一个截止时刻，上限是挂起的固件确认上限 4100 ms（kbase 等 CSG 挂起用的 `csg_suspend_timeout_ms`：固件 4000 ms 加主机余量 100 ms，`driver/suspack.h`）：开发板实测确认要 41～255 ms，100 ms 会把正在运行的组误判为挂起失败、改为终止。已有挂起请求在途的槽照样排进这一批：`SUSPEND` 是状态值，重写不改变请求。
4. 有挂起确认时清 L2 与 LSC 缓存，上限 100 ms。
5. 用 `RkgPsPlan` 定每槽去向与整体结果。挂起超时的槽进 `EscalateMask`。
6. 对 `EscalateMask` 经同一个批量请求一次写完 `TERMINATE`、写一次全局门铃寄存器（doorbell 0）、等 ack，上限 100 ms。这一批是尽力而为：终止没 ack 也按终止处理。
7. 逐槽收尾：
   - 保留的组：收残留事件，解绑，状态保持 `SUSPENDED`，`WStat.Suspends` 加一。
   - 终止的组：收残留事件、扫描一次完成、复位该槽的 CS 槽、置 `TERMINATED`、解绑，再按终止后处理带错完成。
   - 空槽只写一行 `D` 级日志。
8. 解绑完全部组后重排一次固件优先级。离槽的组可能占着 HIGH 档。
9. 写汇总行，按下面的返回值表返回。

### 每槽怎么判

判定分两段。第一段只看占用（`RkgPsSlotRequest`），第二段看 ack 与清缓存结果（`RkgPsPlan`）。两段都是纯函数。

| 槽的占用 | 第一次请求 | ack 与清缓存 | 最后去向 |
|---|---|---|---|
| 空槽 | 不发 | — | 不动，日志一行 `empty` |
| 能运行（`ACTIVE`，`RkgGroupCanRun` 为真） | `SUSPEND` | ack 到、清缓存成功 | `kept suspended`：解绑，保留 |
| 能运行 | `SUSPEND` | 没 ack | `terminated (suspend timed out)`：改发终止，只作废它 |
| 能运行 | `SUSPEND` | ack 到、清缓存失败 | `terminated (cache flush failed)`：不再恢复，直接终止 |
| 能运行、预留区不可达 | `TERMINATE` | ack 到 | `terminated (reservation not linked)`：CS 现场丢失，只作废这个组，恢复后不 `RESUME` |
| 能运行、预留区不可达 | `TERMINATE` | 没 ack | `terminated (terminate not acked)`：按终止处理，调用者退回冷路径 |
| 已终止、已判死、未启动 | `TERMINATE` | ack 到 | `terminated (cannot run)` |
| 同上 | `TERMINATE` | 没 ack | `terminated (terminate not acked)`：按终止处理，调用者退回冷路径 |
| 已挂起 | 不发 | — | `kept suspended (was already suspended)`：只把槽空出 |

- “能运行”的判据在 `RkgGroupCanRun`：状态是 `ACTIVE`、未销毁、未超时、没有致命错误。
- 预留区可不可达只对能运行的组起作用。不能运行的组本来就发终止；已挂起的组与空槽不发请求，固件不写回现场。
- 挂起确认后，`RkgCsgSyncStateLocked` 把组状态改成 `SUSPENDED`，并复位该槽的 CS 槽。
- 终止确认后同一函数把状态改成 `TERMINATED`。收尾不能因为看到 `TERMINATED` 就跳过：这个槽仍要解绑并带错完成。
- 整体结果有五种：`empty`、`all suspended`、`mixed`、`all terminated`、`flush failed`。预留区不可达的组记在终止数里：与保留的组同在时是 `mixed`，只有这类组时是 `all terminated`，两者都按成功继续断电。
- 硬件不可用时一个请求都不发：全部按未确认的终止收，整体结果是 `all terminated`。

开发板实测：两组在槽那一刻全部确认，判 `all suspended`；一次挂起超时（`0xc00000b5 acked 00000000 state 1, 114238 us`）判 `mixed`，只有超时的那个组终止。

### 预留区挂起门

- 挂起不是只读操作：固件把 CS 现场写回组所在的 VM，其中 tiler 堆上下文在该进程的内核对象预留区里，每个堆 64 B。开发板实测：`heap: vm 3 pool created: contexts 211000 (128 x 64 B)`。
- 预留区的上级页表项写成无效之后再挂起，固件的写回触发写访问的根级翻译错误，系统随即以 `0x119` 子类型 `0xD` 停机。开发板实测：换出路径上出现三次，故障地址是 `0x2110c0`、`0x211080` 与 `0x211000`。终止不写回现场，在同一位置终止组时没有页错误。
- 判定：`RkgGroupSuspendGate` 取 `RkgProcessResvLinked` 的结果（预留区的链接位是否全置），交给 `driver/resvlink.h` 的 `RkgResvGroupDecide`，原因是 `RKG_RG_CAUSE_PWRSUSP`。调度器的空闲换出、时间片轮转与按 VM 换出调用同一个函数，原因是 `RKG_RG_CAUSE_SWAP`。两种原因都只看预留区可不可达，不看在途作业：断电前在途的作业冻在挂起缓冲里。
- 结果是 `RKG_RG_KEEP_UNMAPPED`（不可达）时，该槽的 `Unlinked` 置 1，`RkgPsSlotRequestResv` 把 `SUSPEND` 改成 `TERMINATE`。
- 换出遇到不可达的组时让它留在槽上。断电前不能这样做：随后要停 MCU、整卡断电，槽必须全部空出。因此断电前改发终止，只作废这一个组，其余组仍然挂起。
- 出现的时机：进程退出时 VidMm 先收回用户映射，预留区随之脱链，之后系统才调 `DestroyContext`。这段时间里组可能仍在槽上：脱链时有在途作业，或挂起没有发出，或脱链处理已清掉链接位、正在等硬件门与调度锁。最后一种情形下预留区的表项实际仍有效，挂起门按链接位判为不可达。这一判定偏保守，代价是丢掉一个即将销毁的组的现场。
- 日志：判为不可达时写一行 `W`，写明槽、组、VM、进程与 pid；`occurrence <n>` 是累计次数，前 8 次与此后每 256 次各写一行。逐槽行的去向是 `terminated (reservation not linked)`。行文见 [reference.md](reference.md)。

### 清 L2 与 LSC

- 挂起确认只表示固件把现场写进了挂起缓冲，缓存里的数据不保证已写回内存。清缓存之后现场才算落定。
- 顺序与 panthor 相同：先等全部挂起 ack，再清缓存，最后解绑。
- 用 `RkgFlushCaches`：`GPU_FLUSH_CACHES(CLEAN|INV, CLEAN|INV, 0)`，即 `GPU_CMD 0x00003304`，与 AS 停用时同一套动作。
- panthor 在这里只 clean（`CACHE_CLEAN, CACHE_CLEAN, 0`）。本驱动沿用统一的 clean+inv，多一次 invalidate 不影响正确性。
- 清缓存失败时 `RkgFlushCaches` 已经排了复位请求。本入口不再另排，直接返回失败，由调用者退回冷路径。

### 挂起缓冲的归属

- 挂起缓冲不是固件的内部状态，是驱动为每个组分的内核 BO（`G->SuspendBuf`、`G->ProtmSuspendBuf`）。地址在编 CSG 槽时写进 `SuspendBuf` 与 `ProtmSuspendBuf` 字段。
- 固件把 CS 现场存进这块 GPU 内存。`GLB_HALT` 只停 MCU 的执行，不访问 GPU 内存，也不改驱动手里的 BO。
- panthor 的做法相同：挂起缓冲随组分配，挂起时把 GPU 地址写进 CSG 接口。
- panthor 的慢复位重拷全部固件段之后，挂起的组照样按 `RESUME` 恢复，说明固件接口允许跨 MCU 重启恢复现场 `[参考: linux/panthor/panthor_fw.c:1264-1289][参考: linux/panthor/panthor_sched.c:2826-2954]`。
- 本板的接口版本与 panthor 的用法一致：CSG `SUSPEND` 与挂起缓冲字段已用于空闲换出与中途抢占，开发板实测换出正常确认。
- 结论：`GLB_HALT` 之后挂起缓冲仍然有效，不需要固件额外保留状态。

### 返回值与退回冷路径

| 情形 | 返回 | 调用者 |
|---|---|---|
| 全部挂起保留、部分终止、没有在槽组 | `STATUS_SUCCESS` | 继续停 MCU、关 AS0、L2 下电、整卡断电 |
| 清 L2/LSC 失败 | `STATUS_DEVICE_HARDWARE_ERROR` | 退回冷路径 |
| 第一次终止没 ack | 同上 | 退回冷路径 |
| 补发的终止没 ack | 同上 | 退回冷路径 |
| 硬件不可用（`RkgSchedHwOk` 为假） | 同上 | 退回冷路径，一个请求都不发 |

- 返回失败前已经把能收的组收好：保留的组仍是 `SUSPENDED`，终止的组已是 `TERMINATED`。冷路径的 `RkgSchedKillAll` 对二者都幂等。
- 本入口不置引擎判死、不排整卡复位。挂起或终止没 ack 说明固件不可信，但随后的停 MCU 一定失败，由调用者退回冷路径统一收拾。
- 每次调用写两行汇总：成功一行 `I`，失败另加一行 `W`，写明结果值与没 ack 的终止数。

### 与现有终止路径的差别

| 项 | `RkgSchedKillAll`（冷路径） | `RkgSchedSuspendAllLocked`（温路径） |
|---|---|---|
| 能运行的组 | `TERMINATE` | `SUSPEND`；预留区不可达时 `TERMINATE` |
| 挂起确认的组 | 不存在 | 状态 `SUSPENDED`，资源全部保留 |
| 正在执行的作业 | 带错完成 | 冻在挂起缓冲里，恢复后继续 |
| 同步对象 | 写 `~0` 解开等待者 | 不动 |
| 清缓存 | 由后续停 MCU 的流程做 | 解绑前做一次，失败退回冷路径 |
| 地址空间 | `RkgVmReleaseAllAs` 关掉全部用户 AS | 解绑时 `RkgVmIdle`，VM 与页表保留 |
| 槽位 | 全部空出 | 全部空出 |

### 并发与加锁

| 对方 | 怎样配合 |
|---|---|
| 调度线程 | 拿硬件门共享。调用者持独占后它进不来，不会绑槽、不会写环、不会读 CSG 接口 |
| `SubmitCommand`、`PreemptCommand` | 系统在进 D3 前保证硬件空闲、没有正在执行的提交；温断电路径也只在 PASSIVE 的电源转换里调用 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/threading-and-synchronization-third-level]` |
| 中断与 DPC | 仍然到达。`RkgEngineOnIrq` 只记 `PendingJob` 并唤醒调度线程，不读写接口区 |
| 看门狗 | 调用者先停，本入口不重启它 |
| 上下文建毁、Escape | 拿调度锁或硬件门共享，等本入口放锁 |

- 锁序：硬件门 → 调度锁 → `AsLock`（解绑内部）→ `FlushLock` → `EvtLock` → `ReqLock`，与现有层次一致。
- 等 ack 与清缓存都在调度锁内忙等或睡眠轮询，与现有换出、终止组同一套做法。
- 全函数在 PASSIVE 级：`RkgFlushCaches` 要求 PASSIVE，不在 DIRQL 下等待。
- 日志在锁内写，与 `SchedLock` 下的其他调用相同。

## KMD-HIB-GSUSP-ENG 引擎挂起与恢复

### 触发条件

- 挂起由温断电入口调用，D3 温路径上是第一步。
- 恢复由温重启入口调用，在固件重装、MCU 启动之后。

两者都由 `RkgDxgkSetPowerState` 的电源转换间接调用，调用者持 `CtlLock`、PASSIVE 级。

### 状态转移

引擎状态 `SUSPENDED` 的值是 4，定义在 `driver/render.h`。0～3 是原有的 `OFF`、`READY`、`RESETTING`、`LOST`。`DEVICE_INFO` 的 `engine_state` 会返回 4。`driver/pwrsave.h` 的 `RKG_PS_ENG_*` 抄同一组编号，`engine.c` 有编译期断言钉住两者相等。

状态转移写成纯函数 `RkgPsEngineNext`，非法边返回 `RKG_PS_ENG_ILLEGAL`，调用者保持原状态并写原因。

| 动作 | 从 | 到 |
|---|---|---|
| 挂起 | 可用 | 已挂起 |
| 挂起 | 已挂起 | 已挂起（幂等） |
| 恢复 | 已挂起 | 可用 |
| 恢复 | 可用 | 可用（幂等） |
| 停止 | 可用、已挂起、故障、已停 | 已停（已停幂等） |
| 挂起 | 已停、故障、复位中 | 不接受 |
| 恢复 | 已停、故障、复位中 | 不接受 |
| 停止 | 复位中 | 不接受 |

停止一行对应现有的 `RkgEngineStopLocked`。它不在本模块里，这张表把这条边写全，供单测与温路径核对。

### 挂起流程

调用者持 `CtlLock`，PASSIVE 级。

1. 用纯函数判边。已挂起时直接返回成功，不重复做。
2. 置引擎状态 `SUSPENDED`，等在途的 ENGINE 属性 IOCTL 退出，停看门狗。此时新的渲染入口立刻被拒，提交仍然入队。
3. 取硬件门独占。调度线程的绑槽、推入与页错误处理都停在门外。
4. 记下此刻三组中断屏蔽（含用户 AS 的故障位），把三组屏蔽写成 0。挂起期间没有在槽组，AS 也马上解绑。
5. 持调度锁调 `RkgSchedSuspendAllLocked`。
6. 组挂起成功：解绑全部用户 AS 槽，返回成功。组挂起失败：还原屏蔽、重开 rundown、状态改回 `READY`、重启看门狗，返回错误；调用者采用冷路径。

不接受的状态（已停、故障、复位中）返回 `STATUS_INVALID_DEVICE_STATE`，日志写原状态与“只有可用能挂起，采用冷路径”。

### 恢复流程

调用者持 `CtlLock`，硬件已由温重启上电、软复位、重拷固件段并启动 MCU。

1. 用纯函数判边。可用时再恢复是幂等；已停与故障不接受：已停要做完整 bringup，故障采用冷路径。
2. 取硬件门独占，清空 AS 槽的分配记录（`AsAllocMask = 1`，AS0 归 MCU）。
3. 还原第 4 步记下的屏蔽，去掉用户 AS 的故障位。AS 槽都空着，绑槽时 `RkgAsEnable` 按需再开。
4. 重开 `Eng->Rundown`，置状态 `READY`，放门，重启看门狗，唤醒调度线程。

重开 rundown 放在置 `READY` 之前。挂起用 `ExWaitForRundownProtectionRelease` 收掉了它，之后 `ExAcquireRundownProtection` 一律失败；此刻状态仍是 `SUSPENDED`，新进入者已被状态挡住，重开时没有在途者。置 `READY` 之后再重开会把在途者的引用一起作废。

有作业或在执行作业的组不需要另外记录：调度线程每轮按 `RkgSchedBindWaitingLocked` 找 `SUSPENDED` 且有作业的组，绑槽时发 `RESUME`。恢复只负责把它们叫醒。

断电前终止的组（不能运行、挂起超时、清缓存失败、预留区不可达）不恢复：

- 断电前的收尾已置 `TERMINATED`、解绑，并按终止后处理（`RkgGroupTermPostLocked`）带错完成：正在执行与待发的作业以 `STATUS_CANCELLED` 完成，GPU 端同步对象写成最后的序号、状态 `~0`，fence 按序退役。
- `RkgSchedBindWaitingLocked` 只绑 `CREATED` 与 `SUSPENDED` 的组。终止的组状态是 `TERMINATED`，恢复后不会对它们发 `RESUME`。
- 恢复后到达这些组的提交按“组不能再收活”处理：作业取消，fence 按序退役，日志 `submit: fence <f> on wddm group <G>: group cannot take work any more ...`。这与运行期间被终止的组相同。
- 不置冷丢失标志。冷丢失标志只用于可恢复冷路径终止的旧组，见[电源循环测试入口](../power-cycle-test/README.md)（`KMD-HIB-CYCLE`）。

### 挂起期间的行为

- 调度线程在取事件之后先看引擎状态。已挂起时只收组释放链，跳过页错误、抢占、绑槽与推入。已到的页错误位作废并计数（`WStat.PsDroppedFaults`）。
- WDDM 提交路径按 `RkgPsSubmitRoute` 判：已挂起只入队、不就地推入、不返回错误。第一次与之后每 64 次提交写一行日志（`WStat.PsSubmits`）。
- 地址空间不再可用：`RkgVmActive` 看 `RkgVmEngineRunning`，已挂起不在其中，返回 `STATUS_INVALID_DEVICE_STATE` 并写一行 `D`。
- 三个渲染入口（ENGINE 属性 IOCTL、`0xC00` Escape、QAI 查询）按 `RkgPsEntryGate` 判放行：状态不是 `READY` 时拒绝并写原因。

### 与强停的差别

| 项 | `RkgEngineStopLocked`（冷） | `RkgEngineSuspend`（温） |
|---|---|---|
| 组 | 全部终止 | 能运行的挂起保留，其余终止 |
| 用户 AS | `RkgVmReleaseAllAs` 关掉全部槽 | `RkgVmSuspendAllAs` 关掉全部槽；VM 与页表保留 |
| 调度线程 | 退出 | 继续运行，空转 |
| 看门狗 | 停 | 停 |
| 中断屏蔽 | 还原成启动前的值 | 记下挂起前的值，恢复时还原 |
| 引擎状态 | `OFF` | `SUSPENDED` |
| 提交 | 引擎已停，组也已失效 | 入待发队列 |

锁序与强停相同：`CtlLock` → 硬件门独占 → 调度锁 → `AsLock`。挂起等 ack 与清缓存都在 PASSIVE 级，不在 DIRQL 下等待。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能运行的组挂起，其余终止 | 系统要求上下文跨 D3 可用；不能运行的组恢复后也执行不了 | 全部挂起，固件不会确认坏组 | `[参考: linux/panthor/panthor_sched.c:2826-2956]` |
| 一次写完、写一次门铃寄存器、逐槽等 ack | 与固件的 CSG 请求模型一致；逐槽写门铃会在同一批里产生多余中断 | 每槽各写各的门铃 | 代码 |
| 挂起超时只作废那个组 | 一个组挂不住不代表整卡不可用，其他组的现场还能保住 | 判定整卡停止响应、等整卡复位 | `[参考: linux/panthor/panthor_sched.c:2851-2902]` |
| 预留区不可达的能运行组改发终止 | 挂起的现场写回落在不可达的 tiler 堆上下文上，触发根级写页错误；终止不写回。断电前槽必须全部空出，组不能像换出那样留在槽上 | 照发 `SUSPEND`；跳过不发、组留槽 | 开发板实测（换出路径的三次 `0x119` 子类型 `0xD`） |
| 挂起门与换出共用一个判定函数 | 两条路径对“预留区可不可达”的判定必须一致，规则只写一次 | 断电路径另写一份链接位判定 | 代码（`RkgGroupSuspendGate`） |
| 清缓存失败时刚挂起的组全部终止 | 现场不保证已写回内存，恢复会读到旧数据 | 仍然保留 | `[参考: linux/panthor/panthor_sched.c:2904-2925]` |
| 终止没 ack 仍退回冷路径 | 固件状态不明时不在温路径上继续断电 | 按成功继续断电 | `[推断]` |
| 组挂起与引擎挂起分成两个函数 | 组一级只动 CSG 槽位与组状态，引擎一级另管状态、看门狗与 AS 槽；两者能分别上板验证 | 一个函数做完全部断电步骤 | 代码 |
| 纯函数做逐槽判定与状态转移 | 8 槽与三种 ack 结果能在主机上全部覆盖，不必上板试 | 全写在 `group.c` 与 `engine.c` 里 | 代码与 `H25`、`H26` |
