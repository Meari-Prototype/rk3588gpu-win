# 优先级带与调度属性的设计

本文件写带参数怎么变成档位与时间片、取槽次序怎么排、焦点让出怎样在调度线程生效，以及这些做法受的约束。

## 概述

系统在打开硬件调度后按顺序调三个 DDI：`SetupPriorityBands` 给四个带的缺省参数，`SetContextSchedulingProperties` 在上下文首次提交前给这个上下文的带与属性，`NotifyFocusPresent` 在焦点窗口出现时通知驱动。驱动把前两个换算成组上的字段与次序键，让第三个触发一次让出检查。

| 系统提供的东西 | 变成什么 | 落在哪里 |
|---|---|---|
| 四个带的三组参数、目标占比 | 引擎的 `Band*100ns[]`、`BandTargetNormalPct`、`BandsValid` | 引擎对象 |
| 上下文的带号 | 档位与"排最前" | 组的 `Prio`、`RtFront` |
| REALTIME 级别、进程内优先级 | 钳到 0..31 与 -7..+7 | 组的 `RtLevel`、`InProcPrio` |
| 量子与两个宽限期 | 毫秒，上限 1000 | 组的 `BandSliceMs`、`BandGraceMs` |
| 焦点出现 | 一次不看时间片等待的轮转 | 引擎的 `FocusYield` |

## KMD-HWS-PRIO-BAND 优先级带与调度属性

### 触发条件

当系统调 `SetupPriorityBands` 或 `SetContextSchedulingProperties`（都在 `PASSIVE`）时，进入这一节。

### 流程

1. `SetupPriorityBands` 先撤引擎的 `BandsValid`，把四个带的三组参数原样抄进引擎，再写目标占比并置 `BandsValid`。抄参数期间读方看到 0 时会退回缺省，不会读到半套参数。
2. 目标占比超出 0..50 时钳到 50 并写一行 `W`。头文件写这个字段的缺省是 10，驱动只记录并按钳后的值保存。
3. `SetContextSchedulingProperties` 依次核适配器、入参、`hContext`、句柄魔数与归属适配器。两种上下文句柄都认：`CreateHwContext` 的 `RKG_HWCTX` 与 `CreateContext` 的 `RKG_CONTEXT`。
4. `RkgHwqBandPlan` 先核带号（0..3，含 `DXGK_SCHEDULING_PRIORITY_BAND_COUNT` 的 4 都拒绝），映射档位，钳两个级别，再计算时间片与宽限期：

| 字段 | 规则 |
|---|---|
| 带 → 档位 | IDLE 低、NORMAL 中、FOCUS 高、REALTIME 高且排最前 |
| `realtimeBandPriorityLevel` | 只对 REALTIME 有意义；超出 0..31 钳到边界并标 `(clamped)` |
| `inProcessPriority` | 超出 -7..+7 钳到边界并标 `(clamped)` |
| `quantum` | 0 时取 `processQuantumForBand[带]`，再取引擎的 `TimeSliceMs`（注册表 `Parameters\TimeSliceMs`，缺省 50 ms；0 表示关闭轮转） |
| 两个宽限期 | 0 时取 `processGracePeriodForBand[带]`；各自换算后取较大者作为组的宽限期 |
| 换算 | 100 ns 向上取整成毫秒，不足 1 ms 按 1 ms，上限 1000 ms（`RkgHwqBandSliceMs`） |

5. 上下文没有组时（系统上下文、GDI 空上下文）只写一行说明并返回成功。系统可能对它们也调这个 DDI，拒绝会让设备进代码 43，而它们本来就不参与 GPU 调度。
6. 有组时 `RkgGroupSetScheduling` 在 `SchedLock` 下写组的六个字段，返回组是否在槽上。在槽时日志末尾写"下次绑槽生效"：档位与固件优先级要等下一次绑槽的全量编程。

### 并发与加锁

- IRQL：两个 DDI 都在 `PASSIVE`；`SetupPriorityBands` 写引擎的数组时不加锁，用 `BandsValid` 的置位顺序保证读方不会用到半套参数。
- 组的调度字段在 `SchedLock` 下改。绑定扫描、轮转与固件优先级重排都在同一把锁下读，因此读到的是完整的六个字段。
- 两个级别的钳制与时间片换算都是纯函数，不带锁，主机单测与内核用同一份。

## KMD-HWS-PRIO-FOCUS 取槽次序与焦点让出

### 触发条件

当调度线程每轮做绑定扫描（`RkgSchedBindWaitingLocked`）、要换出在槽组（`RkgSchedRotateLocked`），或系统调 `NotifyFocusPresent`（`PASSIVE` 到 `DISPATCH`）时，进入这一节。

### 流程

1. 次序键：`RkgHwqGroupRank(档位, 排最前)` 等于档位乘 2 加排最前。REALTIME 落在 5，FOCUS 4，MEDIUM 2，LOW 0；奇数位置空着，只作次序键。
2. 绑定扫描从 `RKG_HWQ_GROUP_RANK_COUNT - 1`（5）起逐级往下，同一轮里先让高档等槽组拿槽；同档内按组链的顺序。扫描上界必须盖住 5，否则 REALTIME 组永远等不到槽。
3. 在槽组里有高档组时，`RkgSchedFwPrioReorderLocked` 按次序键重排固件优先级：每槽的值是 15 减去排在它前面的在槽组数（档位更高，或同档排最前，或同档同前但槽号更小），从 15 递减，逐槽取值互不相同。写入 4 位优先级域，翻 `ENDPOINT_CONFIG`，一次写 CSG 门铃寄存器并逐槽等 ack；ack 超时排复位、组留在槽上。目标值、要写的槽与这次没有写的槽由纯函数 `RkgHwqReorderPlan`（`driver/hwq_calc.c`）给出。
4. 有 CSG `SUSPEND` 在等 ack 的槽不参与重排：判据是槽的挂起请求记录在途（`driver/suspack.h` 的 `RkgSuspInFlight`），不论发起方是换出、轮转、抢占还是系统挂起。不排进名次，不写它的 `ENDPOINT_CONFIG`，目标值留当前值。当固件正在做这个槽的 `SUSPEND` 状态转换时，同一个 `req` 里的 `ENDPOINT_CONFIG` 得不到确认，这一笔要等满 100 ms 再判 ack 超时、随后按整卡复位收：这一条来自开发板实测的那一例（两笔挂起在 85 与 52 µs 内确认，随后对其中一个槽的端点配置一个也没有确认），以及参考实现只对仍在运行列表上的组发端点配置的做法（启动新组时状态与端点配置放在同一个 `upd_ctx` `[参考: linux/panthor/panthor_sched.c:2383-2393]`，换出路径先 `SUSPEND`、确认后才发端点配置 `[参考: linux/panthor/panthor_sched.c:2277-2292]`），"状态转换未完成时不确认同一 req 里的端点配置"只对正在做 `SUSPEND` 状态转换的槽成立 `[推断]`。挂起确认后组解绑，解绑时的重排得到同一组取值，因此不必补发。日志行末尾写出这次没有写的槽号。
5. 在槽组里没有高档组时不重排：每个在槽组按原公式取值（MEDIUM 8..15、LOW 0..7，按槽唯一）。这时逐槽取值与没有硬件调度时相同，一条固件请求都不发。高档组的判定只看参与重排的槽：唯一的高档组正在挂起时，其余槽按原公式取值。这时其余槽的新值可能与仍在槽上的高档组旧值相同：例如槽 5 的高档组在挂起、保留旧值 11，槽 4 的中档组新值也是 8 + 7 − 4 = 11。该组正在挂起、不可运行、随后在这次 ack 收尾时解绑，撞值窗口只持续到那时，因此可接受。
6. `NotifyFocusPresent` 只做两件事：把 `Eng->FocusPresent` 置 1，叫醒调度线程（`RKG_WAKE_FOCUS`）。这条路径可以在 `DISPATCH` 调用，因此不拿锁、不等待。
7. 调度线程下一轮取下标志，置 `Eng->FocusYield` 并计数 `FocusChecks`。同一次唤醒的换出检查里，只有高档（含 REALTIME）等槽组可以跳过两道时间片门（等槽组的 `WaitSince` 与引擎的 `RotateDue`），把一个在槽的低档忙组立刻换出去；`FocusYield` 用完就清，只放行一次。
8. 没有可换的对象（没有高档等槽组，或没有可换的在槽组）时什么也不做，`FocusSkipped` 加一，日志写一行 `D`。

关闭硬件调度时的例外：挂起请求在途的槽同样被跳过，与 `HwSch` 无关。"关闭硬件调度时逐值不变"只适用于没有挂起在等 ack 的现场；这一处是唯一例外。

### 并发与加锁

- IRQL：`NotifyFocusPresent` 允许到 `DISPATCH`，因此只做一次原子写与一次唤醒；绑定扫描与换出在调度线程的 `PASSIVE` 下运行。
- `FocusPresent`、`FocusYield`、`FocusChecks`、`FocusSkipped` 都是引擎上的原子计数或标志。取标志与清标志都在调度线程，写入方只有 DDI，不构成竞争。
- 绑定扫描与固件优先级重排在 `SchedLock` 下；重排还要持 `HwGate` 共享并等 ack，因此它在调度线程里做，不在 DDI 里做。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 四个带映射到三个档位，REALTIME 与 FOCUS 同档 | 固件的优先级域只有 4 位，本驱动的档位只有三档；FOCUS 与 REALTIME 的差别用"排最前"表示，不需要第四档 | 加第四档并改组的档位字段 | `driver/hwq_calc.c` 的 `RkgHwqBandTier` |
| 次序键取档位乘 2 加排最前 | 一个整数就能同时表达档位与同档内的先后，绑定扫描与固件优先级重排都用它 | 分两步比较档位与排最前 | `driver/hwq_calc.c` 的 `RkgHwqGroupRank` |
| 绑定扫描的上界取 `RKG_HWQ_GROUP_RANK_COUNT` | 上界必须盖住 REALTIME 的 5，否则 REALTIME 组永远等不到槽 | 按档位数 3 扫描 | `driver/group.c` 的 `RkgSchedBindWaitingLocked` |
| 宽限期取两个字段换算后的较大者 | 本驱动的轮转不区分同优先级与低优先级两种抢占，较大者对两个语义都成立 `[推断]` | 只取同优先级那一个 | `driver/hwq_calc.c` 的 `RkgHwqBandPlan` |
| 只有带号不认识时才拒绝 | 拒绝会让上下文创建失败、设备进代码 43；两个级别越界只钳边界，不影响调度正确性 | 任何越界都拒绝 | `driver/hwq_calc.c` 的 `RkgHwqBandPlan` |
| 带间宽限期与目标占比只保存、不参与调度 | CSF 固件只按 4 位优先级调度在槽的组，没有可编程的带宽配额 `[推断]` | 在驱动里按占比分配带宽 | `driver/hwq.c` 的 `RkgDxgkSetupPriorityBands` |
| 上下文没有组时只记录、返回成功 | 系统可能对系统上下文与 GDI 空上下文也调；拒绝会让设备进代码 43，而它们不参与 GPU 调度 | 返回不支持 | `driver/hwq.c` 的 `RkgDxgkSetContextSchedulingProperties` |
| 固件优先级只在有高档在槽时重排 | 没有高档时按原公式取值与没有硬件调度时逐值相同，一条固件请求都不发；有高档时才需要让高档排到前面 | 每次绑槽都重排 | `driver/group.c` 的 `RkgSchedFwPrioReorderLocked` |
| CSG `SUSPEND` 在等 ack 的槽不写 `ENDPOINT_CONFIG`（系统挂起与中途抢占的异步等待都算） | 当固件正在做这个槽的 `SUSPEND` 状态转换时，同一个 `req` 里的端点配置得不到确认，这一笔等满 100 ms 后判 ack 超时、排整卡复位（开发板实测：两笔 `SUSPEND` 在 85 与 52 µs 内确认，随后对同一槽的端点配置一个也没有确认；参考实现的启动路径把状态与端点配置放在同一个 `upd_ctx`，换出路径不混 `[参考: linux/panthor/panthor_sched.c:2383-2393、2277-2292]`，因此这一结论只对正在做 `SUSPEND` 状态转换的槽成立 `[推断]`）。挂起确认后组离槽，离槽时的重排得到同一组取值 | 整次重排推迟到挂起 ack 收尾之后；按参考实现的做法把状态与端点配置合成一条请求 | `driver/hwq_calc.c` 的 `RkgHwqReorderPlan` |
| 挂起在途的槽不排进名次 | 该组随这次挂起离开运行列表，名次按"已经离槽"计算，其余槽的目标值与解绑后的重排一致，不必补发第二笔 | 保留它在名次里，只跳过写 | `driver/hwq_calc.c` 的 `RkgHwqReorderPlan` |
| 焦点让出只放行一次 | 焦点事件可能很频繁，每次都对全部在槽组做一次不看时间片的轮转会让低档组饿死 | 焦点出现时连续轮转直到高档组在槽 | `driver/group.c` 的 `RkgSchedBindWaitingLocked`、`RkgSchedRotateLocked` |
