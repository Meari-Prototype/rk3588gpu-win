# MCU 启动与全局接口的参考

本文件写本模块操作的寄存器、超时、对外码与参数、状态字段和日志行。寄存器全图在 `driver/regs.h`，共享段结构在 `driver/csffw.h`。

- 文档号：`KMD-FW-BOOT`。

## 寄存器写值

| 寄存器 | 偏移 | 写值 | 时机 |
|---|---|---|---|
| `JOB_INT_CLEAR` | `0x1004` | `0xFFFFFFFF` | 启动第 2 步，在设屏蔽之前 |
| `JOB_INT_MASK` | `0x1008` | `0xFFFFFFFF`（中断）或 `0`（轮询） | 启动第 2 步 |
| `GPU_INT_MASK`、`MMU_INT_MASK` | `0x28`、`0x2008` | `0x00020103`、`0x0000FFFF` | 同一步，随 `GpuSetMasks` 一起写 |
| `MCU_CONTROL` | `0x700` | `2`（AUTO） | 启动第 3 步 |
| `MCU_CONTROL` | `0x700` | `0`（DISABLE） | 停机，在 `GLB_HALT` 与屏蔽清零之后 |
| `CSF_DOORBELL(0)` | `0x80000` | `1` | 全局初始化、`GLB_HALT`、每次 PING |
| `JOB_INT_CLEAR` | `0x1004` | `0x80000000` | 轮询等应答时清 `GLOBAL_IF` |
| `JOB_INT_MASK` | `0x1008` | `0` | 停机，先关 JOB 再写 `MCU_CONTROL` |

`MCU_STATUS`（`0x704`）只读。取值：`0` 为 DISABLED、`1` 为 ENABLED、`2` 为 HALT、`3` 为 FATAL。

## 超时

| 项 | 值 |
|---|---|
| 等 `GLOBAL_IF`（MCU 启动） | 缺省 1000 ms，入参可改，上限 60 s |
| 等 CFG 应答 | 100 ms |
| 等 `MCU_STATUS == HALT` | 1 s |
| 等 `MCU_STATUS == DISABLED` | 缺省 100 ms，入参可改，上限 10 s |
| PING 等 ack | 缺省 100 ms，`GpuOpPing` 上限 10 s；经 Escape 时驱动把入参限制在 100 ms |
| L2 上电（本模块补做时） | 20 ms |
| 清缓存（MCU 运行过后再启动时） | 100 ms |

## 对外码与参数

WDDM 版把固件生命周期的四个码保留为占位，恒返回 `RKGPU_ST_EOPNOTSUPP`，不看参数、不操作硬件。因此工具发不出启动请求；启动只由 bringup、复位后半段与温重启触发。

| 码 | 名称 | 属性 | 对本模块的作用 |
|---|---|---|---|
| `0x809` | `FW_LOAD` | 管理级 + Level 2 + 已退役 | 恒返回"不支持" |
| `0x80A` | `FW_START` | 同上 | 恒返回"不支持" |
| `0x80B` | `FW_STOP` | 同上 | 恒返回"不支持" |
| `0x80C` | `FW_UNLOAD` | 同上 | 恒返回"不支持" |
| `0x80D` | `PING` | 管理级 + Level 2 | 进入 `GpuOpPing`；引擎非 `OFF` 时被拒 |
| `0x80F` | `MCU_READ` | 管理级 + Level 2 | 按 MCU VA 读共享段，用于核对控制区 |

`FW_START` 与 `PING` 的入出参结构仍在驱动内部使用。`FW_START` 只由 bringup、复位后半段与温重启在驱动内部调用；`PING` 的结构在 Escape 与驱动内共用：

| 结构 | 字段 |
|---|---|
| `RK3588GPU_FW_START_IN` | `Flags`（只认 `F_POLL`）、`TimeoutMs`（0 表示 1000） |
| `RK3588GPU_FW_START_OUT` | `Result`、`McuStatus`、`ByIrq`、`JobRawStat`、`GlbVersion`、`GlbFeatures`、`GlbInputVa`、`GlbOutputVa`、`GroupNum`、`GroupStride`、`PerfcntSize`、`InstrFeatures` |
| `RK3588GPU_PING_IN` | `TimeoutMs`（0 表示 100）、`Flags`（只认 `F_POLL`） |
| `RK3588GPU_PING_OUT` | `Result`、`ReqBefore`、`ReqAfter`、`Ack`、`ByIrq` |

出错的步骤码：`STEP_MCU_BOOT`（12）表示没有及时看到 `GLOBAL_IF`；`STEP_GLB_IFACE`（13）表示控制区或全局初始化被拒；`STEP_PING`（14）表示 PING 没有及时收到 ack；`STEP_MCU_HALT`（15）表示 MCU 没有在时限内到 `HALT` 或 `DISABLED`。

工具入口：`gpudiag.ps1 ping [-Count n] [-Irq] [-TimeoutMs n]` 与 `gpudiag.ps1 mcu <va> [len]`；`fw start` 保留只为确认"不支持"。

## 状态字段

| 字段 | 含义 |
|---|---|
| `Fw.Shared`、`Fw.SharedSize` | 共享段的 CPU 指针与字节数，由装载阶段填 |
| `Fw.GlbIn`、`Fw.GlbOut` | 全局 input/output 的 CPU 指针，校验通过后填 |
| `Fw.IfaceReady` | 全局接口可用；`ReqLock` 保护 |
| `Fw.Ran` | 启动时置真，作用见[固件重载](../reload/design.md) |
| `Dev->GlbVersion` | 最近一次读到的接口版本 |
| `Dev->McuStatus` | 最近一次读到的 `MCU_STATUS` |

## 日志

| 级别 | 格式 | 含义 |
|---|---|---|
| `I` | `fw: MCU_CONTROL = AUTO (timeout %u ms, %s)` | 开始写 `MCU_CONTROL`，第二个参数说明等待方式 |
| `I` | `fw: MCU booted after %llu us (by %s), MCU_STATUS %u (%s)` | 看到 `GLOBAL_IF`，附耗时与 `MCU_STATUS` |
| `E` | `fw: Failed to boot MCU (status=%s) within %u ms` | 超时；随后导出寄存器现场 |
| `I` | `fw: L2 not powered, powering it on first` | 启动前补上 L2 上电 |
| `W` | `fw: fault state after a failed FW_START: %s; MMU RAWSTAT … GPU_FAULTSTATUS … AS0 FAULTSTATUS …` | 启动失败时 GPU 一侧的故障位判读（`MMU RAWSTAT` 的 bit16 是 AS0 命令完成，不是故障） |
| `W` | `fw: this start followed a hard reset that cycled the GPU power domain (bus idle granted after %u polls: …): {MCU boot, JOB_INT_RAWSTAT GLOBAL_IF within %u ms, expected 1 / actual 0}, MCU_STATUS %u: the stall is outside the GPU power domain …` | 硬复位的电源域一段之后启动超时且没有故障位：GPU 寄存器与总线接口已是冷启动形态，停住的地方在电源域之外 |
| `W` | `fw: vop_mmu link: last handback force reset mask 0x%lx, grp0 status 0x%08lx, grp1 status 0x%08lx, fault iova 0x%08llx in grp%lu (%s); now grp0 status 0x%08lx, grp1 status 0x%08lx (%s); PMU 0x118 %08x (GPU ack bit0 %lu, VOP bits 13:14 %lu), PMU 0x120 %08x (GPU idle bit0 %lu, VOP bits 13:14 %lu)` | 启动失败时显示 IOMMU 的关联行：上一次停机交回的强制复位掩码、两组 `STATUS` 与出错 IOVA，此刻两组 `vop_mmu` 的 `STATUS`，以及 PMU 0x118（总线空闲应答）与 0x120（总线空闲状态）。掩码之后的括号说明那份交回记录的来源，见下一条 |
| `W` | `fw: vop_mmu power order 1/3: last handback (%s, record version %lu, force reset mask 0x%lx): grp0 <位>, grp1 <位>` / `… 1/3: no handback record, nothing to decode` | 紧接上一行：交回那一刻两组 `STATUS` 的位读法（`<位>` 写成 `0x… (paging P, idle I, replay empty R, fault write\|read 0x<iova> bus 0x<id>)`，没有页错误时末项是 `no fault`）；`fault iova 0` 是 IOVA 0 的页错误还是没有页错误看这里 |
| `W` | `fw: vop_mmu power order 2/3: GPU power domain before that handback: cut, at the cut grp0 <位>, grp1 <位>; fault mask 0x%lx[: a group held a faulted access across the cut]` / `… on (the driver had not cut it …)` / `… not recorded (a version 1 record …)` | 交回之前 GPU 电源域断没断电、断电那一刻两组的位（版本 2 交回记录的 +40 起） |
| `W` | `fw: vop_mmu power order 3/3: now grp0 <位>, grp1 <位>; last GPU power-off in this image: <grp0 …, grp1 … \| none>` | 此刻两组的位，与这份映像里最近一次 GPU 断电那一刻的位（TDR 的电源域循环在同一份映像里） |
| `W` | `fw: AS0 page table check (CPU side): …; …` | AS0 入口段与共享段的页表核对（CPU 侧读表项） |
| `I` | `glb: CSF FW using interface v%u.%u.%u, Features %#x Instrumentation features %#x` | 控制区版本与特性 |
| `I` | `glb: input_va %08x output_va %08x group_num %u stride %#x …` | 控制区布局与 CSG0/CS0 特性 |
| `E` | `glb: Firmware version is 0. Firmware may have failed to boot` | 固件没写版本，通常等于没运行 |
| `E` | `glb: control area rejected: %s (CSG %d, CS %d)` | 控制区校验失败，指出第几个 CSG/CS |
| `E` | `glb: interface version %08x, expected %08x` | 版本不是 `0x01050000` |
| `I` | `glb: init core_en_mask %016llx poweroff_timer %#x progress_timer %#x idle_timer %#x ack_irq_mask %#x req %08x ack %08x (cntfrq %llu)` | 全局初始化写了什么 |
| `D` | `glb: events %08x (req %08x ack %08x), GLB_IDLE acked` | 处理了一次固件事件。只带 `GLB_IDLE` 的事件限频：首次与每 1024 次一行，行尾 `(idle ack #n)` 是累计数（[内核日志](../../diagnostics/kernel-log/reference.md)的“限频的行”）；事件带别的位时照常每次写 |
| `I` | `glb: GLB_HALT requested (req %08x)` | 已置 HALT 位并写全局门铃寄存器 |
| `I` | `glb: CFG request acked: req %08x ack %08x (by %s)` | 配置应答到齐 |
| `E` | `glb: CFG request NOT acked: …` | 100 ms 内没等到，随后导出寄存器现场 |
| `I` | `ping: req %08x -> %08x, ack %08x, acked after %llu us (by %s)` | 诊断入口的一次 PING |
| `E` | `ping: req %08x -> %08x, ack %08x, TIMEOUT after %llu us (by %s)` | 诊断入口的 PING 超时 |
| `D` | `watchdog: ping req %08x ack %08x acked after %llu us (by %s)` | 看门狗的一次 PING，每 12 s 一行 |
| `E` | `watchdog: ping req %08x ack %08x TIMEOUT after %llu us (by %s)` | 看门狗 PING 超时，随后排复位 |
| `W` | `fw: vop_mmu link: no handback recorded in the device key nor in this adapter image; now grp0 status 0x%08lx, grp1 status 0x%08lx (%s); PMU 0x118 %08x …, PMU 0x120 %08x …` | 设备硬件键下那个易失子键里读不到交回记录，这份驱动映像里也没有：本次开机还没有交还过，或者交还时写记录失败（见 `vopmmu: the handback record was NOT written to the device key`） |
| `I` | `mcu: halt done, MCU_STATUS %u (%s), halt_status %#x` | `GLB_HALT` 后看到 HALT |
| `W` | `mcu: global interface not ready: no GLB_HALT, disabling directly` | 接口没有启动，跳过 HALT |
| `I` | `mcu: MCU_CONTROL = DISABLE done, MCU_STATUS %u (%s)` | 停机完成 |

关联行掩码之后的括号有三种写法，说明那份交回记录是从哪里取的：`read back from the device key, the image may have been reloaded since that handback` 表示读回自该设备硬件键下的易失子键（上一次交还发生在驱动映像重载之前，这份映像里没有记录）；`recorded in this adapter image` 表示硬件键里读不到、用的是这份映像里刚记下的那份（设备停用再启用之间没有重载，或者写记录失败）；两种都取不到时整行换成上表中 `no handback recorded in the device key nor in this adapter image` 那一句。只放在适配器上下文里不够的原因见[排障 › 检查方法](troubleshooting.md#检查方法)。
