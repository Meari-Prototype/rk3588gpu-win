# 单引擎复位的对外接口、开关与日志

本文写单引擎复位对外的复位 DDI、注册表开关、原因码、计数器与日志行的含义。做法见 [design.md](design.md)，测试见 [testing.md](testing.md)。

## 1. 复位 DDI

| 项 | 内容 |
|---|---|
| DDI（软件调度） | `DxgkDdiResetEngine`，入口 `RkgDxgkResetEngine`（`driver/ddi_tdr.c`），实现 `RkgEngineResetRun`（`driver/engreset.c`） |
| DDI（硬件调度） | `DxgkDdiResetHwEngine` 与 `DxgkDdiResumeHwEngine`，入口 `RkgDxgkResetHwEngine`、`RkgDxgkResumeHwEngine`；只在 `HwSchActive` 非 0 时挂表 |
| 开关关（写了 0） | 计数 `RKG_DDI_RESETENGINE`，记一行 `W`，回 `STATUS_UNSUCCESSFUL` |
| 开关开、返回成功 | 按 [design.md](design.md) 的 1～11 步；写 `LastAbortedFenceId`，回 `STATUS_SUCCESS` |
| 开关开、返回失败 | 记一行 `W`，写出条件与取值，回 `STATUS_UNSUCCESSFUL`；系统改走整卡复位 |
| 出参 | 返回成功写 `LastAbortedFenceId`：有未完成包取最后提交，没有未完成包取最后完成；返回失败不写 |

- 返回失败后系统改走整卡复位，见[系统要求](README.md#系统要求)。
- 返回成功有三种日志：终止了受害组的 `done` 行、没有未完成包的 `nothing outstanding` 行，以及两者共有的 `fences` 行；原文见第 5 节。
- 每次调用都打一个 ETW `ResetEngine` 事件，`Status` 是真实返回码（`RkgEtwResetEngine`）。
- 句柄为空时 `RkgDxgkResetEngine` 回 `STATUS_UNSUCCESSFUL`；`RkgDxgkResetHwEngine` 回 `STATUS_INVALID_PARAMETER`，并写一行原因。

## 2. 注册表开关

| 项 | 内容 |
|---|---|
| 名称 | `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\EngineReset` |
| 类型 | `REG_DWORD` |
| 取值 | 没有或非 0 = 开；写 0 = 关 |
| 缺省 | 1（开）；键不存在、类型不对或读失败都按 1 |
| 生效时机 | StartDevice 读一次，存进 `Eng->EngineReset`；之后改注册表要重启 GPU 设备 |
| 读取点 | `GpuReadStartParams`，与 `TimeSliceMs` 同处 |

- 关时超时恢复只走整卡复位；开（缺省）时才允许 `ResetEngine` 做单引擎复位。
- 开关不改 DDI 声明。`SupportPerEngineTDR` 与开关无关，系统照旧先调 `ResetEngine`。
- 回退：把值写成 0，再重启 GPU 设备（`pnputil /restart-device`，或禁用后启用），不需要换驱动包。
注入开关 `TermAckDrop` 用同一套读取与开机闸门，只供测试：

| 项 | 内容 |
|---|---|
| 名称 | `HKLM\SYSTEM\CurrentControlSet\Services
k3588gpu\Parameters\TermAckDrop` |
| 类型 | `REG_DWORD` |
| 取值 | 0 = 关；`1` = 旧写法（同 `0x00010000`：自动选槽、每次都丢、只丢 `TERMINATE`）；2 及以上按位域（见下表）。单选槽 0 不能写 `1`（那是旧写法），写 `0x00010001` |
| 缺省 | 0（关）；键不存在、类型不对或读失败都按 0 |
| 生效时机 | `StartDevice` 读一次（`GpuReadStartParams` 里、`GpuReadTdrSoftResetFailSwitch` 之后）；改后要重启 GPU 设备 |
| 开机闸门 | 每次开机的第一次 `StartDevice` 把参数键里的值按 0 处理并写一行 `W`（上一次开机留下的值不注入）；本次开机记进持久状态键 `TermAckDropBoot` |
| 一次性 | 复位用过一次即作废（`Dev->TermAckDropUsed`），之后的状态请求照常按固件确认收尾；每次设备启动由 `RkgSchedResetTermAckDrop` 把文件级量清回 ；`StartDevice` 之后 `RKG_TERMACK_ARM_DELAY_MS`（5 s，`driver/render.h`）之内一次都不丢——设备重启自己会拆上一次留在引擎上的上下文，那一笔 `TERMINATE` 会把一次性注入消耗掉（开发板 `x-t501-s5-mid`：开关在 282.442 s 读到、283.538 s 就命中，步骤到 306 s 才跑） |
| 解释点 | `group.c` 的 `RkgTermAckDropDecode`（值 → 槽掩码 / 第几次 / 类型位）与 `RkgTermAckDropHit`（判这一笔丢不丢）；自动选槽用 `RKG_TERMACK_SLOT_ANY` |
| 日志 | 真正丢掉一笔时一行 `W sched: fault injection TermAckDrop (Parameters\TermAckDrop value 0x…): CSG n <类型> ack treated as not arrived`；复位用掉后一行 `W sched: fault injection TermAckDrop (…) used up by this reset` |

| 位 | 含义 |
|---|---|
| `[7:0]` | 槽掩码，bit i = CSG i，可多位；`0` = 自动选槽（本设备启动里发出被丢类型请求的头几个槽，个数由 `[15:12]` 定）。槽号写死在板上不可靠：桌面那几组先占住 CSG 0～5，`kmtsmoke` 的组会落到 CSG 6（包 30.26.1215.1226 的 `x-t501-s3-two` 掩码 `0x03` 一次都没命中），能用自动选槽就用自动选槽 |
| `[15:12]` | 自动选槽时选几个（`0` 或 `1` = 一个，`2` = 头两个发出被丢类型的槽……）；只在 `[7:0]` 为 0 时有意义 |
| `[11:8]` | 丢该槽第几次同类请求：`0` = 每一次（含重发）、`1` = 只丢第一次、`2` = 只丢第二次…… |
| `16` / `17` / `18` | 丢 `TERMINATE` / `SUSPEND` / `START`·`RESUME` 的确认；三位都不写 = 只丢 `TERMINATE`（与旧值一致） |
| 计数的范围 | "第几次"按"该槽该类型的状态请求"累计，与是哪一组的请求无关：同一槽上别的进程的抢占、销毁也会推进计数，所以写 `1` 命中的不一定是动手的那一次；要精确命中某一组当前表达不了。 |

场景表（五个注入值与各切片的判据）见[单引擎复位的验证](testing.md)。

## 3. 原因码

| 值 | 名字 | 含义 |
|---|---|---|
| 9 | `RKGPU_RESET_ENGINE` | 单引擎复位 |

- 原因码写进 `rkgpu_device_info.last_reset_reason`；`CollectDbgInfo` 的 `BucketingKey` 也取这个值。
- 驱动内部另有 8 = 整卡 TDR，只在驱动里定义（`driver/render.h` 的 `RKGPU_RESET_TDR`），不进共用头文件。
- 9 由 `RkgEngineResetRun` 返回成功时写入 `LastResetReason`；没有未完成包的 `OK_NOTHING` 与收尾 0 组的复位也写 9，只是不加计数。`gpudiag` 的名表已能显示它。
- `RkgResetReasonName` 仍没有 9；单引擎复位本身不打印原因名，只有别处用原因名打印 9 时会显示 `?`。

## 4. 计数器

| 字段 | 偏移 | 含义 |
|---|---|---|
| `rkgpu_device_info.engine_reset_count` | 112 | 单引擎复位返回成功并终止了受害组的次数 |

- 这个字段占用原来的 `reserved[0]`，`reserved` 从 8 项减到 7 项，结构大小仍是 176 字节。
- 只有返回成功并收尾了受害组（`RKG_ER_OK` 且收尾组数不为 0）的复位加一。没有未完成包的 `RKG_ER_OK_NOTHING` 返回成功但不加：板上每次 TDR 系统连续调两次，第二次就是这种，计数只加第一次。一个组都没收的复位也不加。
- 整卡的 `reset_count` 不变：单引擎复位不计入整卡复位次数。
- `gpudiag engine info` 多一行 `engine resets <n>`。

## 5. 日志行

程序输出的字符串用英文；下面是板上会看到的原文。

| 情形 | 行 |
|---|---|
| 启动，缺省（没有这个值）与非 0 都打 1，写 0 打 0 | `I start device: engine reset 1 (EngineReset; 1 = terminate only the groups with outstanding work on a timeout, 0 = whole adapter reset)` |
| 收到复位调用，开关关（写了 0） | `W tdr: ResetEngine node <n> engine <n> -> STATUS_UNSUCCESSFUL (escalate to adapter reset)`；系统每调一次写一行，不按条件合并。软件调度的 `ResetEngine` 与硬件调度的 `ResetHwEngine` 都写这一行（后者 `node 0 engine 0`），系统随后升级整卡复位。例外：硬件调度下 ping 超时判死（原因 1）与 CSG 应答超时判死（原因 2）的引擎由 `ResetHwEngine` 在 DDI 内自行复位，不进复位核心，不写这一行 |
| 开关开、返回失败 | `W tdr: ResetEngine node <n> engine <n> -> STATUS_UNSUCCESSFUL (<条件与取值>): escalate to adapter reset`；同一条件之后写 `D tdr: ResetEngine node <n> engine <n> -> STATUS_UNSUCCESSFUL (…): same condition, occurrence #<n>` |
| 开关开、`TERMINATE` 不 ack | `E sched: engine-reset: CSG <n> terminate not acked (group <n>, field Ack, timeout 100 ms): engine faulted, reason <n>, escalate to adapter reset` |
| 开关开、没有未完成包 | `W tdr: ResetEngine node <n>: nothing outstanding (fence <F>): last aborted = last completed, no group touched` |
| 开关开、终止了受害组 | `W tdr: ResetEngine node <n>: done in <us> us: <N> group(s) terminated, last aborted fence <F> (completed <C>), firmware kept running` |
| 开关开、逐组（在槽） | `W sched: engine-reset group <G> CSG <n>: culprit\|aborted (in-flight <n>, held <n>, terminate <0\|1>)`；虚拟机进程的主因组另带 `vm <GUID> (<name>) timeouts <n>` |
| 开关开、逐组（不在槽） | `W sched: engine-reset group <G> off slot (was suspended\|created): …` |
| 开关开、清表 | `I tdr: engine reset: retire table flushed (<n> entries), last completed <C> -> <F> (submitted <S>), preempt request and waits withdrawn, PreemptGen <n>` |
| 开关开、清表时仍有保留的分页包 | `W tdr: engine reset: field Eng->HeldPagingCount is <n>, expected 0: not touched, caller must fail on paging` |
| 开关开、返回成功之前 | `I tdr: ResetEngine node <n>: fences last completed <C>, last submitted <S>, last aborted <F>, engine reset count <K>`；`OK_NOTHING` 时行尾多 ` (unchanged, nothing outstanding)`，返回成功但收尾 0 组时多 ` (unchanged, no group terminated)` |
| `CollectDbgInfo` 遇到忙标志 | `I ddi: CollectDbgInfo re-entered: staging buffer busy, log not copied` |
| 硬件调度、无硬件上下文 | `I hwq: reset hw engine node 0: group <g> has no hw context (legacy or bookkeeping-only context), nothing to invalidate` |
| 硬件调度、回调表缺入口 | `E hwq: reset hw engine node 0: DxgkCbInvalidateHwContext is not in the callback table (group <g>, hw context <p>); the affected contexts cannot be invalidated -> STATUS_UNSUCCESSFUL` |

- 启动行每次都打，写 0 时其他行不变。回退与回归判据靠它核对注册表的实际值。
- 失败的条件与取值举例：`engine state 3, HwState LOST`、`engine faulted (reason 1)`、`field Tdr.Active is 1`、`firmware PING failed (0xc00000b5, timeout 100 ms)`、`paging outstanding with the snapshot held (retire table 0 paging entries, field Eng->HeldPagingCount 1)`、`victim groups over capacity (distinct live groups with render entries 17, cap 16; field VictimCount cleared to 0)`。

## 术语

见 [README.md](README.md#术语)。
