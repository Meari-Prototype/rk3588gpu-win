# 诊断计数与故障注入的设计

本文件写计数存在哪里、谁在什么 IRQL 上加、快照与停机汇总的口径，以及手动复位与判死注入两条流程。逐项计数、接口与判据见 [reference.md](reference.md)。

## 存储、归属与清零

| 项目 | 内容 |
|---|---|
| 结构 | `RKG_DIAG`：四类下标（QAI 类型、DDI 入口、中断路、分页标量），另有新 DDI、硬件调度 DDI、分页操作、分配与空包 |
| 归属 | 适配器上下文 `GPU_DEVICE` 的 `Diag` 字段，跟着适配器走 |
| 分配 | `AddDevice` 用非分页池分配并清零，计数从 0 开始 |
| 未知 QAI 表 | 8 个槽，`Type` 置 -1 表示空槽 |
| 槽数 | QAI 64、DDI 64、新 DDI 10、硬件调度 DDI 14、未知 QAI 8、分页操作 32、分页标量 48 |
| 与共享头对齐 | 0xE01 出参的每个槽数与共享头逐个 `C_ASSERT` 核对 |

清零只有一次：适配器重新枚举时随上下文分配一起清零。`StopDevice`、0xE01、任何复位都不清零。因此对账只能看两次快照的差值。

## 另一份只进日志的计数

`RKG_WSTAT` 挂在 `RKG_ENGINE.WStat` 上，记调度新路径的计数（上下文、提交、绑槽、退役、抢占、挂起与恢复、轮转、空上下文、中途抢占、呈现 GPU 拷贝登记等）。它不进 0xE01：那张表的下标与长度是对用户态的接口，加项要升 ABI。

- `RkgWStatLog` 打一行 `I sched counts (<原因>): …`，只在计数与节点 fence 有变化时打，调度线程的 persist 点限速 1 s 一次，`StopDevice` 再打一次。有没有变化由变化签名判断（`RkgWStatSigCalc`）：两个节点 fence 与每个计数都按 32 位原样零扩展，再按无符号 64 位乘 131 与 3 累加、按 2^64 取模，计数再大也只是回绕。签名只用来判断有没有变化，不是对外可比的标识。
- `Suspends`、`SuspendTimeouts`、`Resumes`、`EvictForAs` 只在这行里出现，`RKG_DIAG` 没有对应字段。
- 停设备时另打 `present blt reg counts` 一行，取自 `RKG_WSTAT` 的 `PBlt*`。
- 行有上限：`GPU_LOG_LINE_MAX` 是 512 字符（`driver/log.c`），超出的部分被截掉。板上实测 `sched counts` 原来被截在 510 字符
  （行尾停在 `mid_suspend 50 mid_r`），按同一批取值的完整格式串约 601 字符：`mid_resume` 之后到 `mid_susp_ack_max` 这些字段
  从来没能打出来。现在拆成三行——`sched counts`、`sched mid`（中途抢占与保留项那一组）、`sched offslot`（离槽等待与
  `slot_kept`/`reorder_skip`）。加字段前按最长取值量一遍长度，判截断看**尾部字段在不在**，不看长度：主机单测
  `test_kmd_sched` 的 `offslot-back-counts` 逐行核最后一个字段（`null_submit`、`mid_susp_ack_max`、`reorder_skip`）。

## 累加点与 IRQL

写入口是 `wddmif.h` 的内联函数，全部用 `InterlockedIncrement`、`InterlockedExchangeAdd` 一类原子操作，没有锁。

| 计数组 | 谁写 | IRQL |
|---|---|---|
| `Qai[]`、未知 QAI 表 | `QueryAdapterInfo` 入口 | PASSIVE |
| `Ddi[]`、`NewDdi[]`、`HwDdi[]` | 每个 DDI 入口第一行；ISR、DPC 也在自己入口计数 | 各入口自身的级别 |
| `IsrClaimed[]`、`IsrNotOurs[]`、`IsrWhileOff[]` | 中断服务例程 | DIRQL |
| `Dpc` | DPC 例程 | DISPATCH |
| `NotifyInterrupt` | 通知中断的回调 | DPC 或 DIRQL |
| `EscapeBySeg[]` | Escape 分发之前 | PASSIVE |
| `PgOp[]`、`Pg[]` | 分页与地址空间操作 | PASSIVE |
| `Alloc*`、`NullSubmits` | 五个分配 DDI 与提交入口 | PASSIVE |

不加锁的理由：同一份结构被 DIRQL 的中断例程与 PASSIVE 的 DDI 同时写。普通自增会丢更新，加锁又会把中断路径拖进锁竞争。

## 快照（0xE01）

- 逐项读进共享头的出参，不加锁：读的过程中别的 CPU 还在加，各字段不是同一时刻的值。
- 逐项拷而不是整块拷的理由归 0xE01 自己的实现，见[诊断类 Escape 的 design.md](../diag-escapes/design.md#设计选择)。
- 出参 ABI 5 为 1064 字节、ABI 4 为 1048 字节，工具按 `size` 与 `abi` 核对。
- 尾部 `esc_*` 是本次调用的进程号、线程号、IRQL 与形态位，不参与对账。
- 读不改计数，也不清零。

## 停机汇总

`StopDevice` 先计自己的 DDI 计数，再把整份计数打成日志行，然后才拆硬件（`RkgDiagLogCounters`）。只打非零项，一行放不下就续行，全零打 `(none)`。

汇总有八组：DDI、QAI、未知 QAI、分页操作、分页标量、分配与空包、呈现计数、调度新路径计数。呈现计数归[扫描与翻页](../../../display/scanout/README.md)，新路径计数归[提交环](../../scheduling/rings/reference.md)。

放在 `StopDevice` 的理由：拆硬件之后计数不再有意义。这一刻也是开发板日志窗口的切分标记。

## 手动复位（`ENGINE_CTL` 的 `RESET`）

| 顺序 | 做什么 |
|---|---|
| 1 | `RkgIo_ENGINE_CTL` 校验 `op` 为 1～5、`flags` 合法，拒绝写原因 |
| 2 | `timeout_ms` 为 0 或超过 4000 时按 4000（只在这里夹一次） |
| 3 | 引擎不是 READY 就返回 `STATUS_INVALID_DEVICE_STATE` 并写原因 |
| 4 | `RkgResetManual` 记下 `ResetCount` 前值，排一次原因为 manual 的复位 |
| 5 | 每 10 ms 查一次结果 |
| 6 | 成功判据：引擎 READY 且 `ResetCount` 变了 |
| 7 | 失败判据：LOST 返回硬件错误，OFF 返回状态错误，超过等待返回 `STATUS_TIMEOUT` |
| 8 | 复位线程运行完写 `LastResetReason`，成功才把 `ResetCount` 加 1 |
| 9 | 出参回 `reason` = 7、`engine_state`、`hw_state`、`elapsed_us` |

结果按 `ResetCount` 变化判，不看 `engine_state`：RESETTING 停留太短，可能整段读不到。

超时不算失败：驱动返回 `STATUS_TIMEOUT` 时复位仍会在调度线程里做完，出参报 RESETTING。

## 判死注入（`ENGINE_CTL` 的 `FAULT_INJECT`）

| 顺序 | 做什么 |
|---|---|
| 1 | `RkgIo_ENGINE_CTL` 与其它子操作共用参数校验：`flags` 必须 0，`reason` 取 1～6，引擎必须 READY；不满足时写原因 |
| 2 | 记一行警告，调 `RkgResetRequest(reason)` |
| 3 | 原因 1～6 不复位：写 `FaultReason` 再置 `Faulted`，记一行错误 |
| 4 | 调度线程从此不推作业、不报完成、不访问寄存器 |
| 5 | Windows 看不到进展，等 TDR 到期后调复位 DDI |
| 6 | 复位用 `FaultReason` 当原因，成功时 `ResetCount` 加 1 |
| 7 | 出参回 `reason`、`engine_state`、`hw_state`、`elapsed_us` |

注入只置故障标志，不自己执行复位：开发板上要验的正是“驱动停止上报、由 Windows 判死接手”这一段。原因 2～6 经过同一条路径，只是原因码不同。

注入后要有人提交作业：节点上没有正在执行的提交时，系统判不出“无进展”，见[TDR 判死的前提](../../../external/dxgkrnl/tdr.md#判死的前提)。开发板回归脚本因此在注入之后提交一次作业。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 计数放适配器上下文，用原子操作，不加锁 | DIRQL 的例程与 PASSIVE 的 DDI 并发写同一份结构，任意级别都要能加 | 一组自旋锁保护的模块级计数 | 代码 |
| 0xE01 只读、不清零 | 对账靠两次快照的差值；逐项拷而不动已定的共享布局 | 读完清零 | 代码 |
| 新计数先只进日志，不进 0xE01 | 0xE01 布局已定，加字段要升 ABI，工具与驱动得同包 | 每加一个计数就改 0xE01 | 代码 |
| 停机汇总放在 `StopDevice` 开头 | 拆硬件之后计数不再有意义；这一刻也是日志窗口的切分点 | 只在 `RemoveDevice` 打，或只靠 0xE01 | 代码 |
| 判死注入用故障标志等 Windows 判死，不自己复位 | 要验的正是 TDR 接手那一段 | 注入后直接执行复位流程 | 代码 |
| 手动复位的结果按 `ResetCount` 变化判 | RESETTING 太短，读状态不可靠 | 轮询 `engine_state` | 代码 |
