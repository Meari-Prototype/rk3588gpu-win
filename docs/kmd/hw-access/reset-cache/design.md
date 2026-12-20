# 复位与缓存维护的设计

本文件写四条硬件序列的步骤、顺序理由，以及调用者要守的状态与加锁约定。寄存器的偏移和写值见 [platform.md](platform.md)，函数签名与日志行见 [reference.md](reference.md)。

## 三种复位

| 复位 | 命令或寄存器 | 作用范围 | 本驱动的用法 |
|---|---|---|---|
| 软复位 | `GPU_CMD = 0x101` | GPU 自身逻辑：MCU 停下、AS0 配置清掉、L2 掉电 | 上电 bringup、复位路径、固件卸载 |
| GPU 内部硬复位 | `GPU_CMD = 0x201` | 同一条命令通路发出的复位；范围未确认 [推断] | 只有 `GpuOpReset` 的硬复位参数会发，当前没有调用者 |
| CRU 硬复位 | `CRU_SOFTRST_CON66` bit4，随后电源域断一次再上电 | 复位线只管 GPU 核，不需要 GPU 命令通路；总线接口与互连一侧由后面的电源域一段处理 | TDR 在软复位超时后试一次；`StartDevice` 的残留状态恢复在软复位超时或核对不过时试一次（开关 `StartLeftoverHardReset` 缺省 1，写 0 不用） |

GPU 内部硬复位与软复位走同一个函数，只换命令字。`GpuOpReset` 只在 `Type` 为 `RK3588GPU_RESET_HARD` 时发 `0x201`，而唯一能传这个参数的 Escape 0x806 恒返回不支持，因此这条命令没有执行路径。

## 软复位与 GPU 内部硬复位

1. 写 `GPU_INT_BASE + INT_CLEAR = RESET_COMPLETED`，清掉上一次留下的完成位。
2. 按调用者的要求选屏蔽：轮询模式写 0，否则写 `GPU_INTERRUPTS_MASK`。
3. 清掉 `Seen`、`Pending` 里要等的位，并清 `IrqEvent`。
4. 写 `GPU_CMD`。
5. 等完成位，超时 100 ms。
6. 再清一次完成位，按 `Irq->Info.Mask` 把三组屏蔽全部重写。

这几步的顺序不能换：

- 先清完成位再开屏蔽。反过来的话，`INT_RAWSTAT` 里残留的完成位会在开屏蔽的瞬间进 ISR。
- 最后才发命令。若先发命令再布置等待，DPC 可能在 `GpuArmWait` 之后才把位并进 `Seen`，`GpuWaitIrq` 就会在复位没有完成时返回成功。

复位的副作用：

| 副作用 | 后果 |
|---|---|
| 屏蔽值丢失（复位清零三组 `INT_MASK`，见 [platform.md](platform.md)） | 事后必须按记录重写，否则屏蔽值全是 0 |
| MCU 停下，AS0 的 `TRANSTAB`、`TRANSCFG` 被清 | 调用者把 AS0 记成未启用，重新启动前要重新启用 |
| L2 掉电 | 复位后必须给 L2 上电，否则 MCU 取指失败 |

## CRU 硬复位

1. 检查 CRU 已映射；没映射就不访问寄存器，返回 `STATUS_DEVICE_NOT_READY`。`HwOn` 仍为真时（软复位成功、随后的 L2 上电失败）先把三组屏蔽清零，再关 `HwOn` 并等寄存器的访问者离开，记一行 `W`。
2. 写 `CRU_SOFTRST_CON66 = 0x00100010`：高 16 位写使能，bit4 置位。
3. 忙等 10 µs。
4. 写 `0x00100000` 清 bit4。
5. 读回，记 `softrst66`、`gate66`、`gate67`、`sel158`。
6. 修簿记：`HwOn = TRUE`、`As0Enabled = FALSE`；TDR 路径另把 `HwState` 改成 `FW_RUNNING`（`GpuCruHardReset`），启动路径（只在开关 `StartLeftoverHardReset=1` 时走）留在 `ON`（`GpuCruPulse`）。
7. 调用者让 GPU 核停下：停 MCU、软复位（TDR 是重试一次 `GpuFwResetHalt`）。
8. 电源域一段（`GpuHardResetPowerCycle`，只在驱动侧电源路径上做）：L2 下电、三组屏蔽清零、关 `HwOn`；请求 GPU 总线空闲，等 `PMU 0x118` 与 `0x120` 的 bit0 各 10 ms；得到应答才下电，再走 P1～P4 上电、前置检查、核对 `GPU_ID`、软复位、L2 上电，记一行 `W hard reset: GPU power domain cycled …`。等不到应答时撤回请求、电源域不动、不启动固件，写一行 `E … {PMU 0x118 BUS_IDLE_ACK0 bit0 (GPU), expected 1 / actual 0} …`，调用者进 `BROKEN`。ACPI 或手动电源路径回"不支持"并写一行 `W`，调用者照旧启动固件。

要点：

- 复位线只复位 GPU 核：寄存器形态与软复位成功后一致，但 GPU 的总线接口（bit8～12、bit14 的 BIU）与互连上没有完成的事务不在它的作用域里。开发板实测：脉冲之后停 MCU、软复位、L2 上电、AS0 都成功，`MCU_CONTROL = AUTO` 之后 MCU 停在 `enabled`、控制区 `version` 为 0、没有故障位，随后又停不下、软复位超时。只做寄存器访问的步骤都成功、第一笔访存停住；"硬复位之后与软复位成功之后一样"只对 GPU 寄存器成立；对照冷启动的 bringup，复位路径写过的 GPU 寄存器（一致性协议、L2、AS0、屏蔽、`MCU_CONTROL`）没有漏项，缺的是冷启动每次都有的电源域上电。
- 只动 bit4 `SRST_GPU`，其余位（bit5、bit8～12、bit14）保持原值；总线接口要在总线空闲握手之后才能复位，由第 8 步的下电一并完成（Linux 断电前同样先对 NIU 发空闲请求 [参考: linux/soc/pm-domains.c:664-669]）。
- 闸门不过时不启动固件：此时 MCU 的第一笔取指会使刚复位好的 GPU 再次停止响应；不启动则 GPU 核停在干净状态，下一次 `StartDevice` 还能再试。
- CRU 在常开域，GPU 电源域关着或命令通路停止响应时也能写。这是它相对 `GPU_CMD` 的价值。
- 复位线不动 CRU 的时钟配置，上电时设的频率保持 [推断]，日志里记下 `sel158` 供核对。
- 脉冲期间 `HwOn` 为假：ISR、DPC 与持 `HwRundown` 的入口在这段时间不访问 GPU 寄存器。复位线置位时寄存器接口是否应答没有依据 [推断]。软复位超时进来时进入 `BROKEN` 的一步已经关了 `HwOn`；`HwOn` 仍为真的入口由第 1 步关掉。关之前清屏蔽的原因同进入 `BROKEN`：`HwOn` 为假时 ISR 不清源，电平线不能留着。
- 把 `HwState` 改回 `FW_RUNNING` 只是为了让重试的 `GpuFwResetHalt` 通过入口检查。
- 不撤销进入 `BROKEN` 时置的 `Leaked` 标志，池保守留到下次重启，只多占内存。
- 复位线这一段在开发板上触发过一次，第 8 步还没有在板上走过。

## L2 上电与下电

上电：

1. 写 `GPU_COHERENCY_PROTOCOL = 31`（NONE）。
2. 等 `L2_PWRTRANS` bit0 = 0，确认上一次转换已结束。
3. 写 `GPU_L2_PWRON = 1`（64 位，先写低字）。
4. 等 `L2_READY` bit0 = 1，超时 20 ms。

下电：先等 `L2_PWRTRANS` bit0 = 0，写 `GPU_L2_PWROFF = 1`，再等 `L2_PWRTRANS` bit0 = 0 与 `L2_READY` bit0 = 0。

要点：

- 一致性协议必须在上电之前写，上电之后写不生效。
- 每次都写同一个值 31，因此重复上电（连发两次 L2 上电）不改行为。
- 就绪判定按位等 bit0，不用 panthor 的 `(mask & val) == val`。
- 下电时多等 `L2_READY = 0` 是本驱动加的判定，panthor 只等 `PWRTRANS`。
- 固件启动前只在 `L2_READY` bit0 为 0 时上电，已上电就不重复写。
- L2 上电会置上 `GPU_INT_RAWSTAT` 的 bit9、bit10；驱动既不清也不屏蔽这两位，见 [platform.md](platform.md)。

## 清缓存

1. 清掉 `Seen`、`Pending` 里要等的位，并清 `IrqEvent`。
2. 写 `GPU_INT_BASE + INT_CLEAR = CLEAN_CACHES_COMPLETED`。
3. 写 `GPU_CMD = 0x00003304`。
4. 等 `CLEAN_CACHES_COMPLETED`（bit17），超时 100 ms。

要点：

- 命令字的三个字段是 L2、LSC、其它缓存：前两者做 clean+invalidate，其它缓存（只读的 L1 缓存）不动。
- 不失效其它缓存与 panthor 主线相同。上游的理由：失效其它缓存会扰乱硬件按刷新号省去重复刷新的逻辑；TLB 失效已防止读到别的上下文的数据，只读缓存也不会把脏数据写回已还给系统的页，失效它没有必要 [参考: ext-src/zink-fault-upstream-20261130/linux-b1bbfb6c0245.patch] [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:651、1837]。
- 释放固件段之前必须先清缓存：AS0 还指着驱动内存，L2 里可能有 MCU 写过的脏行。
- 清缓存只有一份实现：`driver/vm.c` 的 `GpuDevFlushCaches`，持 `Dev->FlushLock`，与 panthor 用 `cache_flush_lock` 串行化相同 [参考: linux/panthor/panthor_gpu.c:329-375]。超时写一行 `E`，返回 `STATUS_DEVICE_HARDWARE_ERROR`。
- 两个包装决定失败后的处理：`GpuFlushCaches`（固件启停与拆除）成功时另写一行 `I`，失败只返回；`RkgFlushCaches`（引擎运行时，AS 停用与区域解锁）失败时请求一次复位。
- 软复位 `GpuGpuReset` 持同一把 `Dev->FlushLock`：复位不在清缓存的等待中途发出，二者不互相清掉完成位。IRQ_TEST 的 GPU 路取这把锁后改屏蔽、调同一份序列 `GpuDevFlushCachesLocked`、恢复屏蔽，再放锁，不在锁外动这一位。
- 软复位成功后清除 MMU 无响应的标记（见[地址空间 › AS0 启停](../../firmware/address-space/design.md#KMD-FW-AS-AS0%20AS0%20启停与查询)）。

## 复位路径上的组合

复位路径由 `driver/fw.c` 的 `GpuFwResetHalt` 组合本模块的清缓存、软复位与 L2 上电三条序列，步骤与失败后果见[固件重载](../../firmware/reload/design.md)。返回码是 `STATUS_INVALID_DEVICE_STATE`、`STATUS_DEVICE_HARDWARE_ERROR` 或 `STATUS_SUCCESS`。

调用者对失败的处理不同：

| 调用者 | 软复位失败后 |
|---|---|
| 调度线程的慢复位 | 进 `BROKEN`，不再往下执行；引擎最终停在 `LOST` |
| TDR 的 `ResetFromTimeout` | 补一次 CRU 硬复位再重试整段，成功后电源域循环一次；仍失败或闸门不过只标 TDR 失败（闸门不过时不重载固件），DDI 一律返回成功 |
| 上电 bringup | 走 `GpuOpReset` 的软复位，超时按启动失败撤销 |
| 启动时的残留状态恢复（`StartDevice` 上电前 GPU 电源域已开着） | 同一个 `GpuOpReset` 软复位；超时或复位后核对不过（MCU 不是 `DISABLED`，或 `GPU_STATUS` bit0 为 1）时补一次 CRU 硬复位再核对，仍不过进 `BROKEN`；核对通过后电源域循环一次，闸门不过进 `BROKEN`、不启动固件（开关 `StartLeftoverHardReset` 缺省 1；写 0 时软复位清不掉即 `BROKEN`，不硬复位、不断电源域）。步骤见[启动、停止与撤销的设计](../../lifecycle/start-stop/design.md#新上下文的残留状态恢复) |

硬复位之后重试能通过，是因为硬复位把 `HwState` 改回了 `FW_RUNNING`，入口检查重新成立。

`GpuOpReset` 与 `GpuFwResetHalt` 的收尾不同：前者在固件已装的情况下释放段内存并把 `HwState` 退回 `ON`；后者保留段与页表，交给重载流程重启 MCU。

## 状态与加锁

- 四条序列都在 `PASSIVE` 调用，等硬件用轮询或 `IrqEvent`，只有 CRU 的复位脉冲忙等 10 µs。
- 调度线程、上电、拆除、固件卸载路径的调用者持 `CtlLock`；TDR 路径不持，靠 dxgkrnl 的互斥与 `HwGate` 独占，见[TDR 复位与重启](../../recovery/tdr/design.md)。复位和拆除期间还持 `HwGate` 独占，确认未完成的寄存器访问者已经离开。
- `HwOn == FALSE` 或 `HwState == BROKEN` 时绝不读 GPU 寄存器，会挂住总线或引发 SError。
- 复位把屏蔽清零后，屏蔽值由调用者在复位结束时重写：慢复位写启动时那一套值；软复位内部按 `Irq[].Info.Mask` 重写三组屏蔽；清缓存不动屏蔽。
- 三组屏蔽的位含义见[中断与 DPC](../interrupts/README.md)。

## 依赖

- 依赖[上电与时钟](../power-clock/README.md)：四条序列都要 `HwOn` 为真；CRU 硬复位要 CRU 常开域已经映射。
- 依赖[中断与 DPC](../interrupts/README.md)：等复位与清缓存的完成位要用 `GpuArmWait`、`GpuWaitIrq` 与三路屏蔽；复位之后要重写屏蔽。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 等待方式由调用者选（轮询或中断） | 上电 bringup 时中断没有连上，只能轮询 | 一律轮询 | 代码 |
| 软复位超时不自动硬复位 | 硬复位位的作用域没有在板上核实，需要用户批准 | 软复位失败即补硬复位 | 维护者决定 |
| `StartDevice` 的残留状态恢复补一次 CRU 硬复位加电源域循环（开关 `StartLeftoverHardReset` 缺省 1，写 0 回到上一条的做法）；上一条在启动路径上由本条取代，TDR 路径不变 | 开发板实测上一个上下文留下停不下的 MCU 之后，每次装包都失败、只能重启开发板；断电之前以总线空闲应答为闸门，总线忙时不断电 | 维持上一条，遇到即重启开发板 | 已确认 |
| 硬复位之后以总线空闲握手为闸门把电源域断一次再上电 | 复位线不管总线接口；闸门不过时启动固件会使 GPU 再次停止响应 | 复位线之后直接重载固件 | 开发板实测[推断] |
| TDR 路径在软复位超时后补一次 CRU 硬复位 | 命令通路停止响应时 `0x201` 也发不出去，只有复位线还能用 | 只发 `0x201` | 维护者决定 |
| 复位后 `HwState` 退回 `FW_LOADED` | 段与页表还在 DRAM，重载流程直接用 | 释放内存退回 `ON` | 代码 |
| L2 下电多等 `L2_READY = 0` | 只看 `PWRTRANS` 会遗漏核心组没有下电的场合 | 按 panthor 只等 `PWRTRANS` | 代码 |
| L2 就绪按位等 bit0 | 本板 L2 只有一片，按位判定足够，也不用处理掩码 | panthor 的 `(mask & val) == val` | 维护者决定 |
| 复位路径里清缓存失败不判错 | 紧接着的软复位会重置 GPU，清缓存只是尽力写回 [推断] | 清缓存失败也判整段失败 | 代码 |
| 十微秒的复位脉冲用忙等 | 微秒级延时没有别的办法 | 用定时器 | 代码 |
| CRU 硬复位之后把 `HwState` 修回 `FW_RUNNING`，不撤 `Leaked` | 重试要过 `GpuFwResetHalt` 的入口检查；池留到重启只多占内存 | 硬复位后直接判 `BROKEN` | 代码 |
