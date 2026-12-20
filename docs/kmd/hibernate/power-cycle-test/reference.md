# 电源循环测试入口的接口与日志

本文件写 Escape `0x813` 的权限、入参、回参、开关、拒绝原因与日志行。做法见 [design.md](design.md)。

- 文档号：`KMD-HIB-CYCLE`。

## Escape 0x813 POWER_CYCLE

| 项 | 内容 |
|---|---|
| 码 | `0x813`，紧接 `0x812 WRITE_PHYS`；`0x814` 留给模拟固件接管显示 |
| 权限 | 管理级加 Level 2：必须带 `hDevice`，创建该设备的进程是提升的管理员，且 `Flags.HardwareAccess = 1` |
| 入参 | `RK3588GPU_POWER_CYCLE_IN`，8 字节 |
| 回参 | `RK3588GPU_POWER_CYCLE_OUT`，80 字节 |
| 信封 `status` | 信封合法时恒为 `STATUS_SUCCESS`；循环本身的成败在 `Result.Status` 与 `Result.Step` |
| 执行位置 | `driver/device.c` 的 `RkgPowerCycleTest`，PASSIVE，持 `CtlLock` |

## 入参

| 字段 | 取值 | 越界时 |
|---|---|---|
| `OffMs` | 断电停留毫秒数，0..500 | 大于 500：拒绝，原因 `refused (OffMs out of range)`，`Result.Status` 为 `STATUS_INVALID_PARAMETER` |
| `Mode` | 0 = 温（温断电加温重启）；1 = 冷（冷拆除加冷 bringup） | 不是 0 或 1：拒绝，原因 `refused (Mode not 0 or 1)` |

`OffMs` 为 0 合法：只断电不等待，仍完整走一次断电与上电。上限 500 ms 是为了连同挂起与重启的耗时留在 TDR 的 2 s 以内。

## 回参

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Result.Status` | 整体 NTSTATUS：成功 0；拒绝是 `STATUS_INVALID_PARAMETER` 或 `STATUS_INVALID_DEVICE_STATE`；失败是断电或重启那一步的状态码。冷拆除后 `HwState` 不是 `OFF` 且不是 `BROKEN` 时为 `STATUS_DEVICE_HARDWARE_ERROR` |
| 4 | `Result.Step` | `RK3588GPU_PC_STEP_*`：0 完成、1 拒绝、2 断电失败、3 重启失败 |
| 8 | `Result.ElapsedUs` | 整个 Escape 的用时，微秒 |
| 16 | `SuspendUs` | 断电（温挂起或冷拆除）用时，微秒 |
| 24 | `OffUs` | 实际断电停留用时，微秒（`OffMs` 的实测值） |
| 32 | `ResumeUs` | 重启（温重启或冷 bringup）用时，微秒 |
| 40 | `SuspendStatus` | 断电那一步的 NTSTATUS |
| 44 | `SuspendStep` | 断电失败步骤 `RK3588GPU_STEP_*`（成功为 0）；冷拆除后 `HwState` 不是 `OFF` 且不是 `BROKEN` 时为 `RK3588GPU_STEP_STATE`（1） |
| 48 | `ResumeStatus` | 重启那一步的 NTSTATUS；温重启失败改走冷 bringup 时是冷 bringup 的结果 |
| 52 | `ResumeStep` | 温重启失败步骤 `RKG_PS_WSTEP_*`（0..5）；冷 bringup 或成功为 0 |
| 56 | `GroupsSuspended` | 挂起保留的组数；冷模式与任何失败路径为 0 |
| 60 | `GroupsTerminated` | 终止的组数；循环开始时在槽的组减去最终挂起保留的组 |
| 64 | `HwStateAfterSuspend` | 断电后的 `HwState` |
| 68 | `HwStateAfterResume` | 重启后的 `HwState` |
| 72 | `Mode` | 原样回写入参 `Mode` |
| 76 | `Reserved` | 0 |

`ResumeStep` 的 0..5 与温重启的步骤名对应：0 `power on`、1 `reset soft`、2 `l2 on`、3 `firmware reload and start`、4 `engine resume`、5 `none`。

## 开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|---|
| `PowerCycleTest` | 服务键 `Parameters` 下 `REG_DWORD` | 0 = 拒绝；非 0 = 接受（归一成 1） | 0 | `StartDevice` 的 `GpuReadStartParams` 读一次，之后不改 |
| `PowerCycleTest` | `GPU_DEVICE.PowerCycleTest` | 0 或 1 | 0 | 每次 Escape `0x813` 由纯函数 `RkgPsPowerCycleCheck` 读 |

- 键不存在或类型不对：保持缺省 0，不写值。
- 启动日志：`start device: power cycle test <0|1> (PowerCycleTest; 1 = accept escape 0x813, 0 = refuse it)`。

## 拒绝原因

纯函数按固定顺序返回原因码，原因串用于日志。

| 值 | 原因码 | 原因串 | 回参 `Result.Status` |
|---|---|---|---|
| 0 | `RKG_PS_PC_OK` | `ok` | 不在拒绝日志里出现 |
| 1 | `RKG_PS_PC_REF_SWITCH` | `refused (PowerCycleTest 0)` | `STATUS_INVALID_DEVICE_STATE` |
| 2 | `RKG_PS_PC_REF_OFFMS` | `refused (OffMs out of range)` | `STATUS_INVALID_PARAMETER` |
| 3 | `RKG_PS_PC_REF_MODE` | `refused (Mode not 0 or 1)` | `STATUS_INVALID_PARAMETER` |
| 4 | `RKG_PS_PC_REF_HW` | `refused (HwState not FW_RUNNING)` | `STATUS_INVALID_DEVICE_STATE` |
| 5 | `RKG_PS_PC_REF_ENGINE` | `refused (engine not Ready)` | `STATUS_INVALID_DEVICE_STATE` |

同一个原因只写第一行日志，之后只计数。取不到 `CtlLock` 是另一条原因，单独计数，返回 `STATUS_DEVICE_BUSY`。

## 日志行

字符串用英文；`<n>` 是十进制，`<hex>` 是 8 位十六进制。

| 情形 | 行 | 级别 |
|---|---|---|
| 开始 | `escape POWER_CYCLE begin: mode <warm\|cold>, OffMs <n>, HwState <name>, engine <n>, <k> group(s) on the slots` | `I` |
| 拒绝 | `escape POWER_CYCLE refused: <reason>, OffMs <n> (max 500), Mode <n>, PowerCycleTest <0\|1>, HwState <name>, engine <n> (this reason is logged once, later refusals are counted)` | `W` |
| 取锁超时 | `escape POWER_CYCLE refused: CtlLock busy for 2000 ms (an operation is stuck); later refusals are counted` | `W` |
| 温重启失败 | `power cycle: warm resume FAILED at <步骤名> status 0x<hex>: reclaiming the kept memory before the cold bringup` | `E` |
| 收回保留的内存 | `power cycle: kept memory released, HwState <name>, image copy <n> bytes kept for the cold bringup` | `I` |
| 温断电失败 | `power cycle: warm suspend FAILED: last step '<步骤名>' status 0x<hex> step <n>: falling back to the cold teardown, which frees the kept memory` | `E` |
| 冷断电没落到 `OFF` | `power cycle: D3: HwState <name> (<n>) after the teardown, not OFF: reporting a hardware error` | `W` |
| 完成 | `escape POWER_CYCLE done: mode <warm\|cold>, suspend <n> us (status 0x<hex>), off <n> us, resume <n> us (status 0x<hex>), <k> group(s) suspended, <m> terminated, HwState <name>` | `I` |
| 失败结束 | 同上，`done` 换成 `FAILED` | `E` |
| 旧组收到提交 | `submit: fence <f> on wddm group <G>: the context was lost in the cold power cycle (state <n>); <n> job(s) not executed, reported as a fault (cold submit #<n>)` | 前 8 条 `W`，之后 `D` |
| 冷丢失故障上报 | `coldlost: DMA_PAGE_FAULTED fence <f>: the context state was lost in the cold power cycle (vendor code <n>, no reset requested), process <p>` | `W` |

## 温路径与 D3、D0 的关系

Escape `0x813` 的温模式与系统的 D3、D0 温路径共用同一份温断电与温重启代码，日志前缀由调用者传入的 `Why` 决定：

| 入口 | 温断电 | 温重启 |
|---|---|---|
| Escape `0x813` 温模式 | `GpuPowerSuspendLocked(Dev, "power cycle", …)` | `GpuWarmResumeLocked(Dev, "power cycle", …)` |
| D3 | `GpuPowerSuspendLocked(Dev, "power D3", …)` | — |
| D0 | — | `GpuWarmResumeLocked(Dev, "power D0", …)` |

- 两个函数的第一行日志都用 `"%s: …"` 写 `Why`，同一段代码在 Escape 下写 `power cycle: …`，在 D3 下写 `power D3: …`，在 D0 下写 `power D0: …`。
- 因此 Escape 的温模式没有 `power D3: step 1/4` 这类行，写的是 `power cycle: step 1/4` 到 `step 4/4`。
- Escape 的温模式也没有 `power D0: warm resume OK`。这一行是 D0 路径在温重启成功后自己写的，不在共用函数里。Escape 的温重启成功标志是 `power cycle: warm resume: GPU up, firmware sections reloaded, MCU running (HwState <name>)`。
- 固件与引擎两层的行不带 `Why` 前缀：`fw: warm restart: power on, …` 与 `fw: warm restart: done, …`，`engine: suspended (…)` 与 `engine: resumed (…)`。
- 冷模式另有冷路径的行：`engine: stop (power cycle)`、`sched: engine stop`、`quiesce`、`mem: pool reset`、`bringup (power cycle)`。

开发板实测的温模式日志顺序：

```text
I power cycle: warm suspend: HwState FW_RUNNING, power path 1
I power cycle: step 1/4 engine suspended: 4 group(s) kept, 3 AS slot(s) unbound, HwState FW_RUNNING
I power cycle: step 2/4 MCU halted (MCU_STATUS <n>), AS0 off, caches flushed: HwState FW_LOADED
I power cycle: step 3/4 L2 off: HwState FW_LOADED
I power cycle: step 4/4 GPU power off, HwState OFF_KEPT (power off, memory kept: firmware sections, AS0 page tables, pool and the image copy), PMU 290=ffff8001
I power cycle: warm resume: HwState OFF_KEPT, engine 4, 4 group(s) kept, 3 VM(s) unbound
I fw: warm restart: power on, soft reset, L2 on, reload all sections from the kept section pool and start the MCU
I fw: warm restart: done, HwState FW_RUNNING, MCU_STATUS 1
I power cycle: warm resume: GPU up, firmware sections reloaded, MCU running (HwState FW_RUNNING)
I engine: resumed (SUSPENDED -> READY, gen 1): 1 group(s) kept, masks gpu 00020103 mmu 00000001 job ffffffff
I escape POWER_CYCLE done: mode warm, suspend 20229 us (status 0x00000000), off 104091 us, resume 31459 us (status 0x00000000), 1 group(s) suspended, 0 terminated, HwState FW_RUNNING
```

第 2 步一行按现行格式串写出，`<n>` 是停下 MCU 之后读到的 `MCU_STATUS`；"AS0 off, caches flushed" 的先后与实际次序一致（先置 AS0 为 UNMAPPED，再清缓存）。其余各行是开发板原文。

## 返回值

| 返回 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 信封合法、回参写得下；循环是否成功看 `Result.Status` |
| `STATUS_INVALID_PARAMETER` | 信封长度、魔数、ABI、`args_size` 或出参容量不符，分发前就失败，缓冲不一定回写 |
| `STATUS_ACCESS_DENIED` | 没带 `hDevice`，或创建设备的进程不是提升的管理员 |
| `STATUS_INVALID_PARAMETER`（信封 `status`） | 没置 `Flags.HardwareAccess`（Level 2） |
| `STATUS_INVALID_DEVICE_REQUEST` | 码不在表里 |

## 工具输出

`kmtsmoke -powercycle <N>` 每 2 s 发一次本 Escape，共 N 次。另一个线程在同一个设备、同一条上下文上持续提交，两次提交之间隔 50 ms（`submit_gap_ms=50`）。每轮一行 `TEST`，末行 `RESULT`。字段与用法见[内核测试工具 › 电源循环](../../../testing/board/kmt-tools/README.md#电源循环（-powercycle%20/%20-coldcycle）)。

间隔是为了让每轮写出的 `D` 级日志远小于日志环。日志环是 2 MB；一次提交写 5 行 `D` 级日志，合计约 0.6～1 KB。一轮 2000/50 = 40 次提交，合计约 25～40 KB，不到环的 2%。没有间隔时一轮有一两万次提交，一轮就能写满整个环。

```text
TEST powercycle 1 PASS mode=warm seq=12 completed=12 data=12 groups=1/0 status=0x00000000 step=0 hw=5/3 alive=1 errors=0 nonmono=0 ms=180
RESULT pass=3 fail=0 exit=0
```

- `status`、`step` 是本 Escape 的 `Result.Status` 与 `Result.Step`；`groups` 是 `GroupsSuspended` 与 `GroupsTerminated`；`hw` 是 `HwStateAfterSuspend` 与 `HwStateAfterResume`（3 = `FW_RUNNING`，5 = `OFF_KEPT`）。温模式成功必须 `hw=5/3` 且 `GroupsSuspended` 大于等于 1：`hw=3/3` 说明电没断，`GroupsSuspended` 为 0 说明提交线程的组没被保留，两种都判 FAIL（`hw_not_off_kept`、`groups_not_suspended`）。
- `seq` 是该上下文同步对象的目标值（每提交一次加一），`completed` 是等到 fence 的作业数，`data` 是数据页的值；正常时 `data` 等于 `completed`。
- 每轮结束后工具再查一次 GPU 信息（同一个 `0xC00` 的 `GPU_INFO`）。查询失败时该轮判 FAIL、`note=` 写 `dev_query_after_resume`，另写一行 `INFO step=dev_query_after_resume round=<i> ... esc_status=0x…`。循环本身走完也不算过：恢复后的引擎入口不可用时，Vulkan 与 D3D 随后无法创建设备。
- 冷模式（`-coldcycle`）每轮先把提交线程停在轮次边界再发 Escape。驱动的回参 `GroupsSuspended` 为 0、`GroupsTerminated` 大于等于 1，旧上下文那一次提交失败（或记 `reused`），新上下文与新的同步对象一次提交成功。设备不会消失：驱动不删自己的设备对象，冷模式只做到“收回资源、断到冷、从镜像副本重装”。
- 回归脚本的 V15 按这个末行与内核日志窗口判：3 轮 `PASS`，窗口里 3 行 `escape POWER_CYCLE done: mode warm`（每行两处 `status 0x00000000`、一处 `0 terminated`）与 3 行 `power cycle: warm resume: GPU up`，没有 `E` 行，没有退回冷路径的行，也没有 `log bytes overwritten`。判法见[回归的判据 › 电源循环的判据（V15）](../../../testing/board/regression/testing.md#电源循环的判据（V15）)。
