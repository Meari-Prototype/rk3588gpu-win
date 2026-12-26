# 中断与 DPC 的参考

本文件写 0x808 IRQ_TEST 的行为、中断相关的计数器与日志行。

## 开关

本模块没有注册表开关。中断随设备启停：`StartDevice` 成功后置 `IrqConnected`，`StopDevice` 与拆除时清。

显示控制器那条中断线的开关见[垂直同步中断的 reference.md](../../../display/scanout/vsync/reference.md)。

## Escape 0x808 IRQ_TEST

让一条线触发一次，再看 ISR 有没有认领。

- 码表属性是管理级加 Level 2：调用必须带 `hDevice`，该设备由管理员进程创建，并把 `D3DKMT_ESCAPE.Flags.HardwareAccess` 置 1。
- 超时先夹到 500 ms，驱动内部允许到 10 s。
- 入参 8 字节：`Which`（0 job、1 mmu、2 gpu）与 `TimeoutMs`（0 表示缺省 500）。

前提条件与返回值：

| 条件 | 结果 |
|---|---|
| `HwState` 不是 `ON`、`FW_LOADED`、`FW_RUNNING` | `STATUS_INVALID_DEVICE_STATE`，`Step` = `STATE` |
| `Which` ≥ 3 或 `TimeoutMs` > 10 s | `STATUS_INVALID_PARAMETER` |
| `IrqConnected` 为假 | `STATUS_DEVICE_NOT_READY`，`Step` = `IRQ` |
| 都满足 | 触发这一路并等 ISR |
| 三路：以等待 0 取 `HwGate` 共享没有取到（单引擎复位正持独占或在排队；整卡 TDR 与 IRQ_TEST 的 Escape 不会同时运行） | `STATUS_DEVICE_BUSY`，`Step` = `STATE`，屏蔽不改；每路第一次写一行 `W`，之后只计数 |
| 三路：取到锁之后 GPU 寄存器不可用（`HwOn` 为假或 `BROKEN`） | `STATUS_INVALID_DEVICE_STATE`，`Step` = `STATE`，屏蔽不改；每路第一次写一行 `E`，之后只计数 |

触发与判定：

1. 按路选触发的位（`driver/mcupt.c` `GpuIrqTestTriggerBit`）：job 用 bit0（CSG 槽 0）；mmu 用 bit16（AS0 的命令完成位，不是故障，见 [platform.md 的 MMU 中断第 16～31 位](platform.md#MMU%20中断的第%2016～31%20位)），引擎运行与否都一样；gpu 用清缓存命令的完成位 bit17。
2. 读一次该路的 `IsrCount` 作为基线，写开始行并落盘。
3. 先写 `INT_CLEAR` 清掉触发位，再把这一位加进屏蔽，然后触发：job 与 mmu 写 `INT_RAWSTAT = 位`；gpu 写 `GPU_CMD` 的清缓存命令。
4. job 与 mmu 每 1 ms 看一次 `IsrCount`，直到超过基线或超时；gpu 等清缓存完成，上限 100 ms。
5. 去位：加位时读到的屏蔽本来没有触发位时，从当时的屏蔽里去掉这一位；本来就有时不改屏蔽。没触发就清掉触发位并记一行 `E`。

- 三路的第 3 步与第 5 步各是一次短的先读后写，都在 `HwGate` 共享之下，加位写"屏蔽 | 位"，去位写"屏蔽 & ~位"，不写回整份旧值：等待期间别处改的位得以保留，等待期间复位把屏蔽清零时也不会被重新打开。内层锁：mmu 取 `AsLock`（调度线程在同样两把锁下经 `RkgMmuIrqSet` 改用户 AS 的位）；gpu 取 `Dev->FlushLock`，第 3 步到第 5 步在同一次持锁里做（清缓存的设备级实现 `driver/hw.c` 的 `GpuDevFlushCaches` 与软复位抢同一个完成位）；job 不取内层锁。job 与 mmu 的锁不跨中断等待。规则与写入方的锁见 [design.md 的 IRQ_TEST 一节](design.md#IRQ_TEST)。
- 引擎运行时 JOB 屏蔽 `ffffffff` 与 GPU 屏蔽 `00020103` 本来就含 job、gpu 两路的触发位，这两路结束时屏蔽不变，写一行 `I`；MMU 屏蔽正常不含 bit16，开始前已有时写一行 `W`。去位时等待取得 `HwGate`，这一位不会留在屏蔽里。
- 判据是该路 `IsrCount` 的增量，不是清并读 `Seen`。引擎运行时清 `Pending`、`Seen` 会吞掉调度线程要的真实事件。

出参 32 字节：

| 字段 | 含义 |
|---|---|
| `Result.Status`、`Result.Step` | 超时是 `STATUS_IO_TIMEOUT` 加 `IRQ` |
| `Fired` | 1 表示该路的 ISR 认领了它 |
| `RawStatAfter` | 结束时本块的 `INT_RAWSTAT` |
| `LatencyUs` | 触发写入到 ISR 的时间差，两端都用 `KeQueryInterruptTimePrecise` |

`RawStatAfter` 对 job 应为 0。mmu 路可能是 `0x00010000`：去位之后别的路径写 AS0 的 `AS_COMMAND`，bit16 又会置上并保持（不在屏蔽里，不触发中断），不是故障。gpu 路可能留 `0x00000600`，那是 L2 上电留下的 `POWER_CHANGED`，工具会报 `WARN`，不是失败。

## 计数器

0x800 GET_STATE 里的 `Irq[3]`：

| 字段 | 含义 |
|---|---|
| `Gsiv`、`Vector` | 翻译后的向量；两个字段同值，与 ACPI 的 GSIV 124、125、126 不同 |
| `Irql`、`Flags` | 翻译后的 IRQL 与描述符标志 |
| `Mask` | 驱动最后一次写进 `INT_MASK` 的值 |
| `LastStat` | 最后一次认领时读到的 `INT_STAT` |
| `IsrCount` | 该路认领的次数，64 位 |
| `LastIsrTime` | 最后一次认领的时刻，`KeQueryInterruptTimePrecise`，单位 100 ns |
| `NotOurs`、`WhileOff` | 识别不出来源与断电时进 ISR 的次数 |

- `Gsiv` 填的是翻译后的向量。代码用它与 124、125、126 比对，决定记 `I` 还是 `W`。
- 拷贝在同步例程里做，避免读到写了一半的计数字段。

0xE01 的诊断计数：

| 字段 | 含义 |
|---|---|
| `isr_claimed[3]` | 每路认领次数，判据用它的增量 |
| `isr_not_ours[3]` | 每路"三组状态全 0"的次数 |
| `isr_while_off[3]` | 每路断电时进 ISR 的次数 |
| `dpc` | DPC 次数 |
| `notify_interrupt` | `DxgkCbNotifyInterrupt` 次数 |

- 下标与 `Irq[]` 相同：0 job、1 mmu、2 gpu。
- `NotOurs` 与 `WhileOff` 记识别不出来源的调用，两套计数都落在 `MessageNumber` 那一路。线中断恒 0，因此一律落在下标 0，工具按适配器级判断。

## 日志行

前缀是 `irq`，路名是 `job`、`mmu`、`gpu`。

| 行 | 级别 | 含义 |
|---|---|---|
| `irq job: translated vector 2823 (gsiv expected 124) irql 11 affinity ff level` | `I`、`W` | `StartDevice` 登记一路中断。向量与期望值相同记 `I`，不同记 `W` |
| `irq job 0x00000001` | `D` | DPC 每路一行，值是本次取走的位；引擎不在 `OFF` 时限速 16 行/秒 |
| `irq: 12 engine-state irq log lines suppressed in the last window` | `D` | 上一秒被省略的行数 |
| `irq job: bits 00000001 seen in RAWSTAT but the ISR never claimed them` | `W` | 轮询看到位、ISR 2 ms 内没认领，已按轮询结果算成功 |
| `gpu: GPU_FAULT status=00000000 addr=0000000000000000` | `E` | GPU 自己的故障寄存器 |
| `gpu: PROTM_FAULT` | `E` | 保护模式故障 |
| `mmu: AS0 fault status=00000000 (exception 0x00, access 0, slave, source 0x0000) addr=… extra=…` | `E`、`W` | 有故障码记 `E`，状态为 0 记 `W`。页错误位置着而状态为 0 的原因未查明（参考 `panthor_mmu_irq_handler` 对这种读数没有单独处理）；IRQ_TEST 的 mmu 路触发的是命令完成位，不产生这一行 |
| `job: CSG interface bits 0x00000001 while the engine is not READY (gen 3: late ack after STOP, or irqtest)` | `D` | 引擎启动过，这是迟到的应答或测试触发 |
| `job: CSG interface bits 0x00000001 (unexpected in stage 0)` | `W` | 引擎从未启动过的加载里出现的 CSG 位 |
| `irqtest mmu: mask 00000001 -> 00010001, trigger bit 00010000 (isr_count 0, engine running)` | `I` | IRQ_TEST 开始，记触发位与基线。三路的屏蔽值都是持锁之前读的，只作参考 |
| `irqtest mmu: fired=1 latency=7 us rawstat_after=00000000 isr_count=1` | `I`、`E` | IRQ_TEST 结果 |
| `irqtest mmu: no ISR within 500 ms, rawstat 00010000` | `E` | 超时，触发位已清 |
| `irqtest gpu: flush caches (GPU_CMD 00003304) TIMEOUT after 100 ms, rawstat 00000000 status 00000000` | `E` | gpu 路的清缓存超时 |
| `irqtest gpu: no ISR while the flush waited (limit 100 ms), rawstat 00020000` | `E` | gpu 路清缓存期间 ISR 没有认领 |
| `irqtest job refused: HwGate is held exclusively or an exclusive request is waiting (a single-engine reset; engine state 1, HwState FW_RUNNING); the JOB mask is not touched; later refusals of this reason on this line are counted` | `W` | 加位时 `HwGate` 共享没有取到，本次不做；路名为 `job`、`mmu`、`gpu`，屏蔽名为 `JOB`、`MMU`、`GPU`；每路只写第一次 |
| `irqtest mmu refused: GPU registers not usable after taking HwGate (HwOn 0, HwState BROKEN); the MMU mask is not touched; later refusals of this reason on this line are counted` | `E` | 取到锁之后硬件已不可用，本次不做；三路同一格式，每路只写第一次 |
| `irqtest job: trigger bit 00000001 was already in the JOB mask ffffffff before the test; it is left set after the test` | `I`、`W` | 开始前屏蔽里已有触发位，结束时不去位。job、gpu 两路在引擎运行时属正常，记 `I`；mmu 路记 `W` |
| `irqtest mmu: trigger bit 00010000 left in the MMU mask 00010001: GPU registers not usable after the wait (HwOn 0, HwState BROKEN)` | `E` | 等待之后硬件已不可用，没有去位；job 路同一格式 |
