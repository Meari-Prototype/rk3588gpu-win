# 中断与 DPC 的测试

本文件写主机单测的缺口、开发板判据与验证记录。

## 主机单测

三路中断的 ISR、DPC 与 IRQ_TEST 的执行体直接读写 MMIO、用内核对象（`KEVENT`、`EX_RUNDOWN_REF`）与 dxgkrnl 回调。寄存器访问部分（三路 `INT_STAT` 的读与清、等待、IRQ_TEST 的加锁）仍由开发板核对；回调上层的分派在内核垫片 kshim 里核（`pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched,test_kmd_vidpwr`）：

| 用例 | 文件 | 核什么 |
|---|---|---|
| `TestIrqSinkTable` | `test/kshim/test_kmd_sched_reset.c` | AddDevice 登记的回调表：`Domain[0]` 是显示（`RkgDispIsr`/`RkgDispDpc`），`Domain[1]` 是视频（`RkgVidIsrAll`/`RkgVidDpcAll`），其余四项依次指向 `RkgEngineOnIrq`、`GpuIfaceGlbEvents`、`GpuIfaceStop`、`RkgVopMmuNoteGpuPower` |
| `TestIrqSinkIsrOrder` | 同上 | 换上记录表、`HwOn` 为假，在 `DIRQL` 调 ISR：显示认领、视频认领、都不认领三组，两个域都按表的次序被调（不短路）；有域认领时返回 `TRUE` 且不计 `IsrWhileOff`，都不认领时返回 `FALSE`、`IsrWhileOff[0]` 与 `Irq[0].WhileOff` 各加 1 |
| `TestIrqSinkDpcOrder` | 同上 | 三路摆不读寄存器的位，在 `DISPATCH` 调 DPC：每路先 `EngineLine`，job 路的 `GlbEvents` 只在 `HwRundown` 可取时紧跟其后，之后两个域的 `Dpc` 按表的次序，`DxgkCbNotifyDpc` 最后；三路 `Pending` 清零、`Seen` 记位 |
| `TestIrqSinkBrokenStop` | 同上 | `GpuEnterBroken` 经表的 `GlbStop` 恰调一次，`HwState` 记 `BROKEN` |
| `TestVopMmuGpuPowerSnapshot` | 同上 | 上下电序列经表的 `GpuPowerNote` 写 `vopmmu: at the GPU power-off/on` 两行 |
| `TestVidIsrAllDispatch` | `test/kshim/test_kmd_vidpwr.c` | ISR 经表的视频一项按 `RkgVidIsrOrder` 走到最后一项（IEP2） |

反证（改坏后上面的用例必须失败，已核过）：表里两个域对调、ISR 认领后 `break`、删掉 `GpuEnterBroken` 调 `GlbStop` 的一行、删掉 `GpuPowerSeqOff` 调 `GpuPowerNote` 的一行、DPC 里把域的循环挪到逐路处理之前。

本模块进主机单测的是 IRQ_TEST 的纯函数部分，都在 `test/hosttest_core.c` 的 KMD-HW-IRQ 组（`pwsh -NoProfile -File test\run-core.ps1`）：触发位 `GpuIrqTestTriggerBit`，与改屏蔽的加位、去位取值 `GpuIrqTestMaskAdd`、`GpuIrqTestMaskDrop`（都在 `driver/mcupt.c`）。

触发位：

| 用例 | 输入 | 期望 |
|---|---|---|
| 路号 | `MCUPT_IRQ_TEST_*` | 与 `RKGPU_ESC_IRQ_*` 相同：job 0、mmu 1、gpu 2 |
| job 路 | `Which = 0` | `0x00000001`（CSG 槽 0） |
| mmu 路 | `Which = 1` | `0x00010000`（AS0 的命令完成位，等于 `MMU_INT_CMD_DONE(0)`） |
| gpu 路 | `Which = 2` | `GPU_IRQ_CLEAN_CACHES_COMPLETED` = `0x00020000` |
| mmu 位不是故障位 | mmu 路的位 | 与 `MMU_INT_FAULT_MASK` 相与为 0，落在 `MMU_INT_CMD_DONE_MASK` 里 |
| 越界 | `Which` = 3～66 与 `0xFFFFFFFF` | 回 0 |

加位与去位。"去位"一列写加位时读到的屏蔽、去位时读到的屏蔽，箭头后是写不写与写的值。引擎运行时的屏蔽 `gpu 00020103 mmu 00000001 job ffffffff` 是开发板实测：

| 用例 | 来源 | 加位 | 去位 |
|---|---|---|---|
| job，`Cur = ffffffff`、`Bit = 00000001` | 开发板实测 | `ffffffff` | `ffffffff` → 不写 |
| job，加位时 `ffffffff`，等待期间复位清零 | 构造 | — | `ffffffff`、`00000000` → 不写，屏蔽保持 0 |
| job，引擎 `OFF`，`Cur = 0` | 构造 | `00000001` | `00000000`、`00000001` → 写 `00000000` |
| mmu，`Cur = 00000001`、`Bit = 00010000`，等待期间调度线程开了 AS2 | 开发板实测（加位）、构造（去位） | `00010001` | `00000001`、`00010005` → 写 `00000005` |
| gpu，`Cur = 00020103`、`Bit = 00020000` | 开发板实测 | `00020103` | `00020103`、`00020103` → 不写 |
| gpu，屏蔽为 0 的轮询状态 | 构造 | `00020000` | `00000000`、`00020000` → 写 `00000000` |
| mmu，加位时 `00000001`，等待期间复位清零 | 构造 | — | `00000001`、`00000000` → 写 `00000000` |

加锁本身（`HwGate` 共享、`AsLock`、`FlushLock` 的获取与拒绝）在 `driver/hw.c`，用内核对象，进不了主机单测，由开发板判据核对。

开发板实测的 `MMU_INT_RAWSTAT` `0x00010000`（固件装载之后一直置着，无故障）的故障判读由 H3b 组的"实测 RAWSTAT 00010000"一项核对，结果为 AS0 命令完成、无页错误、无总线错误。

其余纯函数文件（`vamap`、`syncobj`、`jobseq`、`vopmmu_calc`、`dispout_calc` 等）不含本模块的代码。

## 开发板测试

工具：`gpudiag irqtest`（Escape 0x808）或 `kmtprobe irqtest`，两者都前后各读一次 0xE01 计数。

1. 装包并启动设备。结果：日志里有 `irq job: translated vector …`、`irq mmu: …`、`irq gpu: …` 三行。
2. 依次触发三路。

   ```
   gpudiag irqtest all
   ```

3. 读输出里的 `fired`、`isr_claimed_delta`、`latency` 与 `status`。
4. 读一次诊断计数，核对三路的增量与 `dpc`。

   ```
   gpudiag counters
   ```

判据：

- 每路 `isr_claimed` 增量为 1、`fired` 为 1、操作状态为 0。
- 每路延迟不超过 50 ms。超过说明可能是别路的中断同时认领。
- 适配器级 `isr_not_ours[0]` 的增量不超过 4。
- job 的 `rawstat_after` 为 0；mmu 允许留 `0x00010000`（去位之后别的路径的 AS0 命令再次置上）；gpu 允许留 `0x00000600`。
- mmu 路在引擎运行时同样通过，内核日志有 `irqtest mmu: mask … trigger bit 00010000`，此后没有 `mmu: AS0 fault` 行，调度器计数的 `pagefault` 不增加。
- 引擎运行时三路都没有 `irqtest … refused` 行；运行之后屏蔽仍是 `gpu 00020103 mmu 00000001 job ffffffff`（`gpudiag` 或下一次 `engine:` 行的 `masks`；有用户 AS 在槽时 mmu 多出对应的位）。
- 三路触发之后 `dpc` 增加。一次 DPC 可能处理多路的位，增量不保证等于 3。

> 警告：IRQ_TEST 会写 `INT_RAWSTAT` 或发清缓存命令，抹掉故障现场。怀疑有问题时先取 `gpudiag regs` 与 `gpudiag as0`，最后才执行 IRQ_TEST。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-09 | 0.0.1009.1121 | 三路各触发一次全部通过：`isr_claimed` 增量各 1，延迟 4、7、8 µs，适配器级 `NotOurs` 增量 0 |
| 2026-10-09 | 0.0.1008.1840（KMDF 包） | `gpudiag irqtest` 三路全过：gpu 9 µs、job 7 µs、mmu 7 µs；gpu 路 `rawstat_after` 为 `0x00000600` |
| 2026-11-29 | 电脑 | 主机单测 KMD-HW-IRQ 组 7 项通过：三路触发位、mmu 位与 `MMU_INT_FAULT_MASK` 不相交、越界回 0；IRQ_TEST 的 mmu 路改用 bit16 尚未上板 |
| 2026-11-29 | 电脑 | 主机单测 KMD-HW-IRQ 组加位、去位 7 项通过（三路，含开发板实测的引擎运行时屏蔽）；job、gpu 两路改为 `HwGate` 共享下先读后写尚未上板 |
| 2026-11-29 | 30.0.1129.954 | 通过（引擎运行时）。`kmtprobe irqtest` 三路 `PASS`：job `latency_us=11`、mmu 12、gpu 22，`d_isr_claimed=1`；job、gpu 两路的触发位测试前已在屏蔽中，测试后保留；mmu 路 `mask 000000ff -> 000100ff`，其后 `mmu: AS0 fault` 0 行。`gpudiag irqtest mmu` `mmu_isr_claimed_delta 1`、`mmu_latency 13 us`、`exit=0`；内核日志 E 行 0 |

中断风暴、断电期间进 ISR（`WhileOff`）与 `RAWSTAT` 有位置但 ISR 没认领三种情形都没有在板上触发过，未验证。
