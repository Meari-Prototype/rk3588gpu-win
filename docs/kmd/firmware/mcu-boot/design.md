# MCU 启动与全局接口的设计

本文件写 MCU 从"段已在内存"到"全局接口可用"的过程，以及之后每次与固件通信的规则。段的分配与 AS0 页表见[固件地址空间](../address-space/README.md)，复位后的重拷见[固件重载](../reload/README.md)。

- 文档号：`KMD-FW-BOOT`。

## 概述

启动由 `GpuOpFwStart` 完成，前提是 `HwState` 为 `FW_LOADED`、`Fw.Loaded` 为真、`Mmu.As0Enabled` 为真。启动之后的通信都经共享段：主机写全局 input 的 `req`，固件写 output 的 `ack`，两者按位对应。写完 input 后写全局门铃寄存器，固件才处理请求。

## KMD-FW-BOOT-START 启动与停机

### 触发条件

当 bringup 走到第五步，或复位后半段与温重启需要重新启动 MCU 时，调用者持 `CtlLock`（TDR 路径持 `HwGate` 独占），在 `PASSIVE_LEVEL` 调用 `GpuOpFwStart`。

### 启动五步

| 步 | 动作 | 条件与判定 | 超时 |
|---|---|---|---|
| 0 | MCU 运行过就先清 GPU 缓存，再把全部段重拷一遍 | `Fw.Ran` 为真时执行，见[固件重载](../reload/README.md) | 100 ms |
| 1 | L2 没上电就先上电 | 读 `GPU_L2_READY` 的 bit0，为 0 时执行 | 20 ms |
| 2 | 准备 JOB 中断 | 先写 `JOB_INT_CLEAR = 0xFFFFFFFF`，再按模式设三组屏蔽 | 无 |
| 3 | 写 `MCU_CONTROL = 2`（AUTO），等 `JOB_INT_RAWSTAT` 的 bit31 | 中断模式下等 DPC 记下的 `Seen`，否则轮询 `RAWSTAT` | 缺省 1000 ms |
| 4 | 校验共享段控制区 | `GpuIfaceInit`：`version` 非 0、控制区自洽、`version == 0x01050000` | 无 |
| 5 | 全局初始化并等 CFG 应答 | `GpuIfaceGlobalInit`：写 input、翻 CFG 位、写门铃寄存器、等 ack | 100 ms |

- 第 2 步的顺序不能颠倒。先清 `JOB_INT_CLEAR` 再开屏蔽；顺序反过来时，前一次运行留在 `RAWSTAT` 的 bit31 会在开屏蔽时进入 ISR。
- 第 3 步写 `MCU_CONTROL` 之前先置 `Fw.Ran = TRUE`，保证这次之后的重启会重拷段。
- 第 3 步只判 `GLOBAL_IF`，不判 `MCU_STATUS`。`MCU_STATUS` 记进出参作参考。
- 第 3、4、5 步任一步失败都采用同一条回退：先写现场判读（见下一节），有 AS0 页错误或 MCU 的总线错误就先关 AS0，再停 MCU 回到 `FW_LOADED`；停不下就进入 `BROKEN`。没有故障时不动 AS0，直接停 MCU。
- 关 AS0 由 `GpuAs0Disable` 完成，次序同 panthor 的 `panthor_mmu_as_disable`：先把 AS0 置为 UNMAPPED 并等 `UPDATE` 完成，再清缓存（见[固件地址空间 › 停用 AS0](../address-space/design.md#停用%20AS0)）。日志先写一行 `W fw: <AS0 page fault|GPU bus fault on the MCU address space> after a failed FW_START: AS0 -> UNMAPPED, then flush caches, before stopping the MCU`。MCU 停下但 AS0 停用的任一步失败时同样进入 `BROKEN`，原因串按失败的一步分写（由 `GpuAs0Disable` 的出参 `Unmapped` 选择），其后接 `after an AS0 page fault in a failed FW_START` 或 `after a GPU bus fault on the MCU address space in a failed FW_START`：
  - `UPDATE` 失败：`AS0 not confirmed off (UPDATE to UNMAPPED failed, AS0 state unknown)`，AS0 状态未知。
  - `UPDATE` 成功、清缓存失败：`AS0 disable not completed (AS0 is UNMAPPED, the cache flush after it failed)`，AS0 已停用但缓存没有确认写回。
  - 两种情况下内存池都不能释放。
- `F_POLL` 只影响等待方式，不改步骤。轮询时三组屏蔽保持 0，只看 `RAWSTAT`。

### 段内容与冷启动

段内容在两种启动下的来源不同，两种都不残留上一次运行的内容：

- 同一适配器上下文里的再次启动（复位后半段、温重启）：`Fw.Ran` 为真，第 0 步先清缓存，再由 `GpuFwReloadSections`（`driver/fw.c`）把每个装载段整段清零，从主机侧镜像副本复制段数据。只读段也重拷。
- 新的适配器上下文（重启 GPU 设备、驱动重新加载）：每次启动都是冷启动。`GpuPoolAllocPages`（`driver/mem.c`）分配池页时整段清零，再复制从固件文件读出的段数据；`Fw.Ran` 为假，第 0 步不执行。

第一种与 Linux panthor 的慢复位相同：

- GPU 停止响应时，`panthor_fw_pre_reset` 把 `reset.fast` 置为假 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_fw.c:1239]。
- 非快速复位时，`panthor_fw_post_reset` 调 `panthor_reload_fw_sections(ptdev, true)`，重拷全部段，含只读段 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_fw.c:1269-1274]。
- 每段复制初始数据；带 `CSF_FW_BINARY_IFACE_ENTRY_ZERO` 的段把数据之后的部分清零 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_fw.c:448-470]。本驱动先把整段清零再复制，结果覆盖 panthor 的做法。

开发板实测：

- 整卡复位中，`fw: all sections reloaded from the image copy` 之后 `MCU booted after 63 us`。
- 固件启动超时的那次冷启动，与成功的冷启动相比，装载日志去掉时间戳与指针后逐行相同，直到 `MCU_CONTROL = AUTO` 为止：内存池物理地址同为 `0x00000000efaf8000`，各段地址、页表页与 AS0 寄存器相同。

因此，"停设备时标记冷启动"与"非首次启动另行重拷可写段"都无需实现：前者在新上下文中已经成立，后者已由第 0 步的全部重拷覆盖。冷启动仍然超时的那种失败另有前提，见[排障 › 固件启动超时且无故障位的前提](troubleshooting.md#固件启动超时且无故障位的前提)：上一个上下文里显示 IOMMU 组 0 停在越界读的页错误态，随后被强制复位或停顿失败。

### 启动失败的现场判读

`GpuOpFwStart` 每次失败、停 MCU 之前由 `GpuFwStartFailReport` 写两行 `W`，各写一次：

1. `fw: fault state after a failed FW_START: <结论>; MMU RAWSTAT …; GPU_FAULTSTATUS …; AS0 FAULTSTATUS … extra …`。故障位按 CSF GPU 的定义判读（`McuPtFaultDecode`，位定义见[平台规则 › 故障位](platform.md#故障位)）：`MMU_INT_RAWSTAT` 的低 16 位是各 AS 的页错误，高 16 位是各 AS 的命令完成；总线错误只看 `GPU_FAULTSTATUS`。结论是 `AS0 page fault`、`GPU bus fault on the MCU address space`、`GPU bus fault on a user address space`、`page fault on a user address space only` 或 `no page fault and no bus fault` 之一。
2. `fw: AS0 page table check (CPU side): entry va 00000000 …; shared va 04000000 …`。从 CPU 一侧沿 AS0 页表把固件入口所在段（MCU VA 0）与共享段的首页逐级重走一遍（`McuPtVerify`），与装载时记下的段物理地址比对。一致时写 `match pa <pa>` 与 L0～L3 四个描述符；不一致时写停在第几级与两边的值：描述符不是表或页描述符、表描述符指向的地址不是池里的表页，或 L3 指向的物理地址与段的物理地址不同。这一行只核对内存中的页表内容，不覆盖 GPU L2 与 TLB 中的内容：AS0 的 `AS_TRANSCFG` 是 `MCUPT_TRANSCFG`（`0x420001c6`，见 `driver/mcupt.h`），含 `PTW_MEMATTR_WB` 与 `PTW_RA`，GPU 走表按写回属性经 L2 读取页表 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu_regs.h:58] [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu_regs.h:62]。

第二行的两种结果：

- 一致：内存中 AS0 的映射正确。GPU 走表时实际用到的描述符是否与内存相同，这一行查不出；L2 或 TLB 中残留旧内容时，GPU 看到的映射可能与内存不同 [推断]。
- 不一致：内存中的页表内容有错。这是池内存的内容问题，与 GPU L2 和 TLB 的状态无关 [推断]。

### 停机

`GpuMcuHaltAndDisable` 做停机的一半：接口就绪时发 `GLB_HALT`，等 `MCU_STATUS == HALT`；随后关 JOB 屏蔽、写 `MCU_CONTROL = DISABLE`，等 `MCU_STATUS == DISABLED`。接口没就绪时跳过 `GLB_HALT`，直接写 `MCU_CONTROL = DISABLE`。任一步超时都导出寄存器现场，并把结果返回给调用者。

复位前半段复用这个函数，但不先发 `GLB_HALT`：引擎可能已经停止响应，`GLB_HALT` 可能不被处理。停机超时只记日志，由调用者继续软复位。

### 并发与加锁

- IRQL：`PASSIVE_LEVEL`。
- 持有的锁：bringup 与慢复位持 `CtlLock`；TDR 的两个 DDI 不持 `CtlLock`，靠 dxgkrnl 的互斥与 `HwGate` 独占把复位与其它操作分开。

## KMD-FW-BOOT-IFACE 控制区校验与全局初始化

### 触发条件

当 MCU 启动、`JOB_INT_RAWSTAT` 的 bit31 出现后，`GpuIfaceInit` 读共享段控制区；校验通过后 `GpuIfaceGlobalInit` 填全局 input 并发送 CFG 请求。

### 控制区校验

共享段是 MCU VA `0x04000000` 那一段，全局控制区在段偏移 0。校验按 panthor 的三层做法，任何一层不合格都返回 `CSF_E_SHARED`：

1. 段长度不小于全局控制区（`0x20`）。
2. `input_va`、`output_va` 换算成段内偏移后，整块 `CSF_GLB_INPUT`（`0x88`）与 `CSF_GLB_OUTPUT`（`0x1C`）落在段内，且偏移是 4 的倍数。
3. `3 ≤ group_num ≤ 31`。
4. 每个 CSG 的控制区在 `0x1000 + i * group_stride`、段内且 4 字节对齐；`8 ≤ stream_num ≤ 32`；CSG 的 input/output VA 有效；`features`、`suspend_size`、`protm_suspend_size`、`stream_num` 与 CSG0 相同。
5. 每个 CS 的控制区在 CSG 控制区 `+0x40 + j * stream_stride`；input/output VA 有效；`features` 与 CS0 相同。

校验通过后，`GlbIn`、`GlbOut` 由两个偏移计算，`IfaceReady` 置真。版本检查单独做一次；版本为 0 时输出一行错误并返回，版本不是 `0x01050000` 时另输出一行。

### 全局初始化写什么

`GpuIfaceGlobalInit` 写完下面的字段才发请求：

| input 字段 | 偏移 | 取值 | 本板值 |
|---|---|---|---|
| `core_en_mask` | `0x18` | `shader_present`，拆成两个 32 位写 | `0x0000000000050005` |
| `poweroff_timer` | `0x14` | `CsfConvTimeout(10000 µs)` | `0xEB` |
| `progress_timer` | `0x10` | `CSF_PROGRESS_TIMER_VALUE` | `0x271000` |
| `idle_timer` | `0x80` | `CsfConvTimeout(800 µs)` | `0x13` |
| `ack_irq_mask` | `0x04` | `CSF_GLB_ACK_IRQ_MASK` | `0x0400050E` |

`req` 分两步改：先把 `GLB_IDLE_EN | GLB_COUNTER_EN`（`0x480`）置成 level 位，再把 `GLB_CFG_MASK`（`0xE`）翻成与 ack 相反。本板启动时 ack 为 0，req 为 `0x48E`。

写完 input、写门铃寄存器之前要有写栅障。等应答的条件是 `((req ^ ack) & 0xE) == 0`，超时 100 ms。Linux panthor 发完 CFG 请求后不等待应答；本驱动多等一次，用来确认固件真的处理了请求 `[参考: linux/panthor/panthor_fw.c:1061-1094]`。

### 打开硬件计数器

当服务键 `Parameters` 下 `HwCounters` 为 1、且 CFG 请求已被应答时，`GpuIfaceGlobalInit` 末尾调用 `GpuHwcEnable`（`driver/iface.c`），打开固件的性能计数器。

- `GpuHwcEnable` 写环形缓冲的地址、样本数与各块的使能掩码，置 `req` 的 `PRFCNT_ENABLE`（bit5，level 位），写全局门铃寄存器，等应答 100 ms。
- 打开失败时只写一行 `E` 日志（`hwc: counters not enabled: …`），计数器保持关闭。`GpuIfaceGlobalInit` 的返回值不受影响，启动继续进行。
- 开关不是 1 时不调用，全局初始化与没有这个开关时相同。
- 每次启动前重拷段，全局 input 会恢复成镜像里的初始值，计数器随之关闭。因此开机、复位后重启与回到 D0 都在这里重新打开一次。
- 写入的字段、握手与日志行见[Mali 硬件性能计数器](../../diagnostics/hw-counters/design.md)。

### 请求与应答的三种位

`req` 是主机写、`ack` 是固件写。位按用途分三类：

| 类 | 含义 | 本模块的用法 |
|---|---|---|
| toggle | 主机把位置成与 ack 相反，写门铃寄存器；固件处理完把它改成一致 | `GLB_CFG_*`、`GLB_PING` |
| level | 主机直接置位或清位，不写门铃寄存器也能生效 | `GLB_IDLE_EN`、`GLB_COUNTER_EN`、`GLB_HALT` |
| event | 固件翻 ack，主机把 ack 抄回 req 表示已处理 | `GLB_IDLE`；硬件计数器打开时另有 `PRFCNT_THRESHOLD`、`PRFCNT_OVERFLOW` |

`req` 的读改写持 `ReqLock`，不用原子指令。共享段是写合并或无缓存映射，这种映射上的 `cmpxchg` 会触发 `SError`。

### 并发与加锁

- IRQL：`PASSIVE_LEVEL`。
- 持有的锁：`CtlLock`；`req` 的读改写另持 `ReqLock`。

## KMD-FW-BOOT-PING 门铃、事件与 PING

### 门铃

触发门铃是一次寄存器写：全局门铃寄存器在 `0x80000`，写 1 触发。本模块只用全局那一路。

写之前执行 `GpuBarrier`，ARM64 上是 `DSB`。input 区的字段必须先生效，固件处理请求时才会读到新值。

### `GLB_IDLE` 应答

固件空闲时把 ack 的 bit26 置成与 req 相反。主机看到 `(req ^ ack) & GLB_EVT_MASK` 里有它，就把 ack 的这一位写入 req，不写门铃寄存器。

两处调用：DPC 收到 `GLOBAL_IF` 时调用一次；轮询等 ack 的循环里同时调用，并清 `JOB RAWSTAT` 的 bit31。这个函数在 DPC（`DISPATCH_LEVEL`）与 `PASSIVE_LEVEL` 都会被调用，因此只做自旋锁内的对齐读写，不等待。

当硬件计数器已打开（`Fw.HwcActive` 为真）时，同一个函数 `GpuIfaceGlbEvents` 另把 `PRFCNT_THRESHOLD`（bit24）与 `PRFCNT_OVERFLOW`（bit25）两位的 ack 写入 req，同样不写门铃寄存器。

- 当这两位不写回时，req 与 ack 一直不同，之后每次调用都会把它们当成新事件写一行 `D` 日志。因此一并写回。
- 本驱动只应答这两个事件，不做其他处理：环形缓冲里的样本只在诊断 Escape 0x815 取样时复制。
- `HwcActive` 在 `ReqLock` 内读取。`HwcActive` 为假时只应答 `GLB_IDLE`，行为与没有硬件计数器时相同。

### `GLB_HALT`

停机前半段用 level 位，不用 toggle：把 `req` 的 bit0 置 1，写门铃寄存器，然后看 `MCU_STATUS` 是否到 `HALT` `[参考: linux/panthor/panthor_fw.c:1186-1196]`。

`GLB_HALT` 不看 ack。判定是 `MCU_STATUS == 2`，超时 1 s；超时时把 `halt_status` 一起写进日志。接口没就绪时跳过这一步，直接写 `MCU_CONTROL = DISABLE`，因为此时共享段不可信。

### PING

两个入口，步骤相同：翻 `GLB_PING`（bit8），写门铃寄存器，等 `((req ^ ack) & 0x100) == 0`。

| 入口 | 调用者 | 与另一个的差别 |
|---|---|---|
| `GpuOpPing` | 诊断入口的 `PING` 码 | 改 JOB 屏蔽（`F_POLL` 时置 0，否则全开），填出参，超时置 `STEP_PING` |
| `GpuIfacePing` | 看门狗，周期 12 s | 不改屏蔽，每次一行 `D` 日志，超时导出寄存器现场 |

- 超时缺省 100 ms，`GpuOpPing` 的上限是 10 s；经 Escape 调用时驱动把入参限制在 100 ms。
- 看门狗超时就排一次复位请求，原因是 ping 超时。
- 诊断入口在引擎非 `OFF` 时被拒，因此工具要在 `engine stop` 之后才能 ping。

### 等应答的节奏

`GpuIfaceWaitAck` 一个循环管三件事：

- 判据：`((req ^ ack) & Mask) == 0`。每次读前加内存栅障。
- 中断模式：屏蔽里有 `GLOBAL_IF` 时睡在 `IrqEvent` 上，每 1 ms 醒一次。
- 轮询模式：10 µs 内每 1 µs 忙等；2 ms 内每 10 µs 忙等；之后每 1 ms 睡一次。轮询时同时应答 `GLB_IDLE`、清 `RAWSTAT` 的 bit31。

超时前最后再查一次，边界上的应答不会被遗漏。

### 并发与加锁

- IRQL：两个 PING 都在 `PASSIVE_LEVEL`；事件应答可能在同一中断对应的 DPC 上执行。
- 持有的锁：`CtlLock`（`GpuOpPing`）或 `HwGate` 共享（看门狗）；`req` 与 `ack` 的读写持 `ReqLock`。
- 停接口先置 `IfaceReady = FALSE`，之后的 DPC 不再访问共享段。
- 按中断等待应答之前先调 `GpuArmWait`，清掉 `Seen`/`Pending` 与事件；旧事件会被当成这次的应答。
- 共享段与段内存只做 4 字节对齐的 `volatile` 读写，不按字节、不非对齐。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 启动后等 CFG 请求被 ack（100 ms） | 只读检查能证明固件真的处理了请求，失败早于引擎启动暴露 | 照 panthor 发完不等 | `[参考: linux/panthor/panthor_fw.c:1061-1094]`、维护者决定 |
| 只判 `GLOBAL_IF`，不把 `MCU_STATUS` 当启动判据 | panthor 也不判；本板实测 `MCU_STATUS` 为 1，但这是参考值 | 以 `MCU_STATUS == ENABLED` 判启动 | 开发板实测 |
| `req` 的读改写用自旋锁，不用原子指令 | 写合并映射上的原子指令会触发 `SError` | `InterlockedXxx` | 代码 |
| 先 `INT_CLEAR` 再开屏蔽 | 残留的 bit31 会在开屏蔽瞬间进入 ISR，被当成启动完成 | 先开屏蔽再清 | 代码 |
| 控制区校验放在驱动，按 `sizeof` 检查每个 input/output | 固件写错布局时早失败，状态码指到第几个 CSG 与 CS | 只读全局控制区，不查下级 | 代码 |
| `GLB_HALT` 用 level 位 | 位定义如此；确认看 `MCU_STATUS` 而不是 ack | 当 toggle 位等 ack | `[参考: linux/panthor/panthor_fw.c:1186-1196]`、维护者决定 |
| 看门狗 ping 不改 JOB 屏蔽 | 引擎运行时常开，改屏蔽会与调度抢中断 | 复用 `GpuOpPing` 并改屏蔽 | 代码 |
| 不在停设备时标记冷启动，不为非首次启动另行重拷可写段 | 新上下文的池页分配即清零、段数据从固件文件读出，每次都是冷启动；同一上下文的再次启动已在第 0 步清零并重拷全部段，与 panthor 的慢复位相同 | 停设备时写冷启动标记；非首次启动只重拷可写段 | `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_fw.c:1269-1274]`、开发板实测 |
