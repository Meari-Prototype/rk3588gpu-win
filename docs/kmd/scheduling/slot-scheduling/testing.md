# 槽位调度的测试

## 单元测试

主机测试覆盖本模块的纯判定；绑槽、换出与轮转本身不在主机上执行。

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：`SELFTEST-CORE: PASS`。

```
pwsh -NoProfile -File test\run-sched.ps1
```

结果：`RESULT: PASS`，编译为 MSVC x64 `/W4 /WX`，0 警告。

| 组 | 覆盖 |
|---|---|
| `KMD-SCH-SLOT-EVICT suspend gate` | 换出、中途抢占、系统挂起三种原因在预留区可达与不可达时的结果；H20d 的 28 次开发板换出输入复测；vm 22 的 6 个空闲组脱链现场回放，结果为挂起 6、忙组留槽 0、其它留槽 0。组号、槽号与可达状态取开发板实测，门控时刻与其它状态组合是设想值 |
| `KMD-HWS-SUSP-CTX deferred suspend` | `RkgResvOsSuspendDeferPlan` 的八种输入组合；离开 `ACTIVE` 优先于恢复，恢复优先于可达，恢复可达后才发送，继续等待时不启动 ack 超时 |
| `KMD-SCH-SLOT slot scheduler: no file I/O on the scheduler thread, unbound-job watch` | `RkgSchedPersistPlan`：没有新内容、限速内没有 `W`/`E`、到期、有 `W`/`E` 不等限速、落盘线程在与不在；`RkgBindWatchPlan`：没有组在等、未满 500 ms 时按剩余时长再布置、等满时叫醒并写一行、同一次等待不再写、引擎不可绑槽时不写不叫醒、再布置不短于 1 ms。输入取开发板实测的调度线程停顿现场（约 3.3 秒） |
| `KMD-SCH-SLOT sched thread stall timing` | `RkgSchedStallPlan`（`driver/hwq_calc.c`，`test\sched\test_hwqsub.c`）：开发板现场的换算值（一轮 3.3 秒、醒来按时）写一行并计数；400 ms 不写不计数、恰好 500 ms 算慢轮；同量级 1 秒后只计数不写行、10 秒后再写；更长的一轮（新纪录、4 秒）不受限速；醒来迟 1.7 秒而该轮只有 100 ms 时迟到记在 `LateTicks`、该轮不算慢；时钟读数早于醒来、没有输入、没有输出三种情形。3.3 秒与 1.7 秒取开发板实测，其余时长是设想值。加上这一条之前，`test\sched\test_hwqsub.c`（原 `test\hosttest_sched.c`）编不过（`RKG_SCHED_STALL_IN` / `RKG_SCHED_STALL_MS` 未声明），`testun-sched.ps1` 报 `RESULT: FAIL` |
| `KMD-MEM-PT resvlink groups` | `RkgResvGroupDecide`：预留区脱链时空闲的 WDDM 组挂起、有未完成作业的留槽、已有挂起请求或不是 WDDM 组的留槽、不是 `ACTIVE` 或不能运行时不处理；页错误时一律 `FATAL_FAULT`。脱链等待已发请求不改变这些判定。详见[页表的测试](../../memory/page-tables/testing.md) |
| `KMD-SCH-SLOT-EVICT tiler OOM suspend hold` | `RkgSuspOomWait` 在开发板实测的暂缓现场（回过 0 块、门铃已确认、作业没完成、没再报 OOM）下只有增量渲染一个原因；开发板实测的两种放行现场原样输入（`TILER_OOM pending 0, job progress 1, doorbell pending 0` 与 `TILER_OOM pending 1, job progress 0, doorbell pending 1`）都不再暂缓；门铃没确认、回了新块、没回复过用设想值；五项输入的 32 种组合逐个核对；`RkgSuspOomHoldAct` 对开发板实测的 116、379、1035、2476 µs、放行前的 1233、1099～4088 µs 与 12 ms 暂缓、上限减 1 µs 与上限；挂起在途的判据 `RkgSuspInFlight`；`RkgSuspPreemptLimitAfterHold`（扣 12 ms 剩 888000 µs、扣到上限剩 800000 µs、不够扣为 0）；诊断注入开关原值的归一（没有、0、200、5000、5001）；发起方 0x80 与其余六种不重叠 |

内核状态机测试（`test\kshim\`，整份链接驱动源文件）：

```
pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched
```

结果：`SELFTEST-KSHIM: PASS`。`test_kmd_sched` 里 tiler OOM 暂缓的用例按开发板实测摆一个到了上限的堆（`2 of 2` 与 `8 of 8` chunks，2048 KiB 与 256 KiB，堆上下文 `0x211000`），经 `RkgSchedTilerOom` 回 0 块：

| 用例 | 核对 |
|---|---|
| `oom-hold-ir-susp-arm64-1`、`oom-hold-ir-susp-arm64-2` | 回归：诊断注入开关 `OomSuspendTestUs` 200，按开发板 `ir-susp` 一次运行的头两次暂缓原样输入（组 4105 在 CSG 7，vm 10，`vt_start 2 vt_end 1 frag_end 1` 与 `vt_start 5 vt_end 4 frag_end 4`，回复时 req `04000501` ack `00000001` 与 req `00000501` ack `04000001`），核对日志原文：`heap: vm 10 heap 0 not grown (chunk limit reached): 2 of 2 chunks, 1 render pass(es) in flight (target 65535), 0 fragment job(s) pending`、回 0 块的一行、回复之后正好 200 µs 的 `sched: group 4105 CSG 7 SUSPEND (origin 80) held: queue 0, incremental rendering after its no-chunk TILER_OOM reply is still running (hold #1)` 与 `sched: oom suspend test #1: … reply: held`；1233 µs 后作业完成以 `TILER_OOM pending 0, job progress 1, doorbell pending 0 (released #1)` 发出；第二次 1099 µs 后固件再报 TILER_OOM，以 `TILER_OOM pending 1, job progress 0, doorbell pending 1 (released #2)` 发出，这次 TILER_OOM 不回复（`not replied … #1`）。行尾序号按进程计，这两个用例排在其余 tiler OOM 用例之前。改成不暂缓、挂起在途照样回复（改动之前的写法）时这两个用例的 6 条核对全部失败 |
| `oom-hold-c2m-max2-x64`、`oom-hold-c256k-max8-x86`、`oom-hold-c2m-max2-arm64`、`oom-hold-c256k-max2-x64` | 开发板 `tiler-shrink` 的四次挂起回放（组 4193 在 CSG 1，`vt_start 28 vt_end 27 frag_end 27`，事件位 req `00000501` ack `04000001`）：回复的日志与内容（`not grown (chunk limit reached): 2 of 2 chunks, 1 render pass(es) in flight (target 65535), 0 fragment job(s) pending`、`-> reply chunk 0 (0xc000009a)`、heap_start 0、CS 门铃位翻转、门铃寄存器写一次）；按开发板实测的间隔（379、116、1035、2476 µs）来抢占时不写 SUSPEND、只置位；5 ms 后仍暂缓；固件再报 TILER_OOM 时发出；挂起在途时这次 OOM 不回复。改动之前的写法下这四个用例的 16 条核对全部失败 |
| `oom-hold-next-in-reply` | 暂缓中固件再报 TILER_OOM、调度线程先处理 OOM、后重判挂起请求时，回复路径先发出暂缓的 SUSPEND，再按挂起在途不回复 |
| `oom-hold-doorbell` | 门铃没确认时两个原因都在；确认门铃之后仍等增量渲染，再报 TILER_OOM 才发出 |
| `oom-hold-job-progress` | 没再报 OOM、环的取出点从 0x80 变成 0x100 后发出 |
| `oom-hold-cap` | 上限减 1 µs 仍暂缓、到 100000 µs 照发并写 `W` 行；抢占的确认期限剩 800000 µs |
| `swap-idle-keep-gate` | 走真实的换出对象选择 `RkgSchedPickSuspendLocked`（两趟扫描）：刚回到槽 200 µs 的组在有别的候选时不被换出（`idle_keep` 加 1，挑中的是另一个组）；同样现场但只剩它一个候选时照换（不饿死等槽组）；阈值 2000 µs 的边界放行；安静 30 ms 的组照旧换出；最近进展与连续在槽起点都为 0 的组按 1 s 算，不受门挡。把门整个关掉（条件恒假）时这四组核对全部失败，首行 `FAIL a group back on its slot 200 us ago is not swapped out: picked group 4100 (want 4101), idle_keep 0` |
| `offslot-back-counts` | 走真实的 `RkgHwqDrainSubmitLocked` → `RkgSchedBindWaitingLocked`：组不在槽的一笔提交起算并计 `submit` 1、`UnboundSince` 非 0；同一段等待的第二笔提交不重复计；1500 µs 后绑上时计 `back` 1、`us` 1500、`max` 1500，`bound:` 行带上 `waited 1500 us off slot`；按板上最大读数摆值后两行日志都小于 `GPU_LOG_LINE_MAX`（`sched counts` 479 字符、`sched offslot` 122 字符）且 `sched offslot` 打到最后一个字段 `reorder_skip`（不被 512 截断）。把提交入口的起算去掉、把绑上时的计时删掉，各有一组核对失败（`FAIL a submit on an off-slot group starts one wait: offslot 0, since 0`、`FAIL bound after 1500 us off slot: … back 1, us 0, max 0`） |

## 开发板测试

### 工具与命令

工具是 `kmtsmoke`。计数用 `kmtprobe counters` 读 `0xE01`；`kmtsmoke` 的 `SMOKE-25` 步骤也会打印计数差。命令一律加 `-Timeout 20000`，把「慢」与「挂」分开。

| 目的 | 命令 |
|---|---|
| 组数超过槽数，触发空闲换出与重入槽 | `kmtsmoke -Contexts 12 -Submits 4 -Timeout 20000` |
| 多次换入换出 | `kmtsmoke -Contexts 9 -Submits 64 -Timeout 20000` |
| 不超过槽数时的回归，不得有换出 | `kmtsmoke -Contexts 8 -Submits 16 -Timeout 20000` |
| 进程数超过 AS 数，触发按 VM 换出 | `kmtsmoke -Children 10 -HoldMs 5000 -Timeout 20000` |
| HIGH 映射与抢槽 | 白名单进程运行 `kmtsmoke-hi`，与普通 `kmtsmoke` 混合运行 |
| 时间片轮转 | `kmtsmoke -Contexts 12 -BusyMs 200 -Duration 30 -Timeout 20000` |

### 判据

- 两次 `sched counts (` 行的差是一次测试的计数。`bind` 差 = 上下文数 + `resume` 差。
- 单进程：`suspend` 差 − `resume` 差 ≤ 上下文数 − 8；`timeout` 差 = 0。
- 多进程：`evict_for_as` 差 = `suspend` 差 = 进程数 − 7；`bind_as_full` 差 ≥ 进程数 − 7。
- 日志里不得出现 `invalid state`、`suspend request failed`、`resume request timed out`、`did not resume`、`bind/start failed`。
- 每个测试都要满足：`ctx K/K`、`fence submitted == completed`、无 `pre-reset`、`0xE01` 两次读取平衡。
- HIGH 组：`prio map` 行数与白名单上下文数相同；`fw prio reorder` 行里 HIGH 槽值最高且全体不重复。
- 轮转：`rotate` 差 > 0、`frozen_max` ≥ 1、无 TDR。板上在 VidSch 缺省深度下达不到，见第 3 节。

### 预留区脱链与挂起门

1. 在软件调度下运行 OpenCL 两段，两段都是 `PASSED 11 of 11 tests`；再做一次退出检查：让进程在还有未完成作业时退出。

   结果：`FATAL_FAULT`、`pagefault-not-reported`、`unhandled` 都是 0，没有新的小转储。记录 `skipped as a swap-out candidate` 与两类新挂起门行的数量。

2. 在有未完成作业时结束进程：

   ```
   kmtsmoke -Kill 6 -Contexts 8 -Submits 16 -KillSharedCounters -Timeout 20000
   ```

   结果：退出码 0，`SMOKE-29` 没有 `FAIL`。内核日志没有落在预留区 `[0x200000, 0x10200000)` 的 `pagefault:` 行，没有
   `suspend request failed`、`tdr:` 与新的小转储。出现门控或 `waiting for the already-sent … suspend ack` 行时，同一组随后有
   `DMA_PREEMPTED` 或 `suspended` 行。

开发板没有确定触发“脱链时组仍在槽且已有挂起待确认”的手段。该交错主要由主机纯判定覆盖，板上按以上日志判据检查。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-12 | 0.0.1012.206（mcdm） | 空闲换出、换入槽、按 VM 换出通过。`-Children 10` 的 `evict_for_as` = 3、`bind_as_full` = 3、`process 10/10`、`fence 886/886`；ack 时延见 [platform.md](platform.md)。 |
| 2026-10-12 | 0.0.1012.319（mcdm） | HIGH 映射与固件优先级重排通过。`prio_map` = 2，重排后无重复；优先级值见 [platform.md](platform.md)。 |
| 2026-10-12 | 0.0.1012.916（mcdm） | 时间片轮转未触发，无 TDR。计数见 [platform.md](platform.md)。 |
| 2026-10-12 | 0.0.1012.206（mcdm） | 回归脚本 `run-stage2-t4b.ps1` 输出 `RESULT: PASS (0 failed step(s))`。 |
| 2026-11-08 | 30.0.1108.649 | 调度线程不做文件 I/O、未绑槽看护：OpenCL Math 两段各 106 个子测试全过（`RESULT groups=1 pass=1 fail=0`），没有整卡复位，没有找不到组的作业。进程退出时的 `FATAL_FAULT` 行见[页表的测试](../../memory/page-tables/testing.md) |

## 未覆盖

- 时间片轮转的冻结路径没有在板上触发过。VidSch 缺省深度下抢占先发生，`rotate` 恒为 0。
- 8 个槽全被 HIGH 组占用、以及多个 HIGH 组争同一个槽的次序没有上板验证 `[推断]`。
- `TimeSliceMs = 0` 只做过短作业流回归，没有在「所有组长期忙」的场景下验证。
- `FwPrioReorder = 0` 只用 2 个 HIGH 上下文回归过。
- HLK 的 `TestHighPriorityOverLowPriority` 没有主机单测；开发板上运行这一项时要同时抓内核日志的 `ddi: submit fence`、`sched: wddm group ... bound`、`preempt:` 与 `sched: fw prio reorder`，才能核对两个组的提交号与绑槽顺序；两条失败路径的区分见[系统上下文优先级与提交顺序](design.md#系统上下文优先级与提交顺序)。
