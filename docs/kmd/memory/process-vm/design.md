# 进程地址空间的设计

## 概述

- 每个进程一个 `RKG_VM`，由 `CreateProcess` 分配，系统进程也有。
- VM 不持有页表。用户页表和用户 VA 归 VidMm，VM 只保存 AS 槽与根表物理地址。
- `RKG_VM` 的引用来源：所属进程一个，每个组一个，每个内核 BO 一个，tiler 堆池的上下文 BO 也算一个。
- `vm.c` 的私有外壳 `RKG_VM_X` 在 `RKG_VM` 之后多以下字段：
  - `AsFaulted`（`AsLock`）：AS 因页错误被关成 UNMAPPED，槽仍归本 VM。
  - `AsOffDestroyed`（`AsLock`）：进程已销毁而组仍在槽上，AS 已关成 UNMAPPED，槽归本 VM 到最后一个引用。与 `AsFaulted` 一样表示硬件 AS 已关，但不会被重新启用。
  - `HistLock` 与 `Hist`：映射变更表（叶级 `UPDATE_PAGE_TABLE` 的执行记录）与只保护它的自旋锁，页错误时按出错地址查。
- 一条内核映射用 `RKG_KMAP` 记录：VA 节点、BO 引用、标志。节点同时挂在进程预留区或 MCU 窗口的区间树里。
- AS 槽表在引擎上：`As[GPU_AS_COUNT]`、`AsAllocMask`、`AsLru`。`As[0]` 是 MCU。
- 进程对象由所属 VM 的最后一个引用释放，不在 `DestroyProcess` 里立即释放。

### 生命周期

1. `CreateProcess` 建进程对象，再调 `RkgVmCreateForProcess` 建 VM。VM 的引用计数为 1，归进程。
2. `CreateContext` 取一个 VM 引用交给组。`DestroyContext` 释放组后，组释放链放这个引用。
3. `DestroyProcess` 先把进程魔数置为已失效、清预留区链接位，再调 `RkgVmProcessDestroy`。
4. `RkgVmProcessDestroy` 置已销毁位，尝试放 AS，销毁 tiler 堆池，报残留内核映射，放进程持有的引用。
5. 仍有组在 CSG 槽上时，第 4 步把 AS 当场关成 UNMAPPED 并置 `AsOffDestroyed`。槽保留到最后一个引用。
6. 最后一个引用进入 `RkgVmRelease`：放 AS、销毁堆池、查内核映射泄漏、调 `RkgProcessRelease`、减 VM 计数、释放 VM。
7. `RkgProcessRelease` 释放 128 张 KMD 叶表、区内 VA 分配器和进程本体。
8. 引擎停止时 `RkgVmReleaseAllAs(Eng, TRUE)` 逐个关 AS；复位时传 `FALSE`，只改软件账。

> 注意：`RkgVmProcessDestroy` 之后调用者不得再访问 `Vm` 与它的进程对象。

## KMD-MEM-VM-AS AS 槽

- 硬件有 8 个 AS。AS0 固定给 MCU，用户进程用 1～7。
- 引擎启动时要求 `AS_PRESENT` 至少有一个用户 AS，否则返回硬件错误。
- 组第一次绑槽时调 `RkgVmActive`。已有 AS 时只加计数，不重复启用。
- 进程已 `DestroyProcess`（VM 的 `Destroyed` 已置）时拒绝，返回 `STATUS_INVALID_DEVICE_STATE` 并写原因：VidMm 正在回收该进程的页表，AS 不能再指向这个根表。`Destroyed` 在 AS 锁内置位，与这里的判定互斥：置位之后不会再有新的绑定。panthor 的页表归 VM 自己，不需要这一检查 [参考: linux/panthor/panthor_mmu.c:713-832]；本驱动的页表归 VidMm。
- 引擎必须是 READY 或 RESETTING，硬件必须可用；否则返回 `STATUS_INVALID_DEVICE_STATE`，第一次写原因（引擎状态与硬件状态），之后只计数。
- 根表物理地址为 0 时改用进程记下的观察值；仍为 0 则返回 `STATUS_DEVICE_NOT_READY`，组等下一轮。
- 找空槽从 AS1 起，条件是不在 `AsAllocMask` 且出现在 `as_present` 里。
- 没有空槽时回收 LRU 头部的 VM：先对它的 AS 做一次完整的停用（见下文"停用 AS"），成功后再释放槽、交给新 VM 启用；该 VM 的 AS 已因页错误或进程销毁关掉时跳过停用。停用失败时返回该失败，槽仍归原 VM，复位第 ⑤ 步收回全部 AS。LRU 为空返回 `STATUS_DEVICE_BUSY`。理由：panthor 换出槽时同样整套停用 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:774]；停用之后到新 VM 启用之间，旧 VM 的页表不再被遍历。代价是换出时多一条 `UPDATE`。
- 启用 AS：清该 AS 的故障位、打开 MMU 中断位、执行内存屏障、写 `TRANSTAB`/`MEMATTR`/`TRANSCFG`、发 `UPDATE`。
- 最后一个组下槽时 `RkgVmIdle` 只把 VM 放进 LRU，不关 AS。
- 关闭 AS 见下文"停用 AS"。
- `RkgVmReleaseAsLocked` 清槽表、`AsAllocMask`、`AsId`、`ActiveCnt`、LRU 链接、`AsFaulted` 与 `AsOffDestroyed`，减用户 AS 计数。
- 进程销毁而组仍在槽上时，AS 关成 UNMAPPED 并记 `AsOffDestroyed`，槽保留到最后一个引用。它与 `AsFaulted` 一样表示"硬件 AS 已关"，但不会被 `RkgVmActive` 重新启用。
- 绑槽前调度线程用 `RkgVmAsAvailable` 过门：已有 AS、能回收、或还有空槽才腾槽。
- 引擎挂起时 `RkgVmSuspendAllAs` 把全部用户 AS 关掉并解绑，VM 对象、根表与进程保留；恢复时 `RkgVmResumeAllAs` 只清残余槽，绑槽时再按需启用。

### 停用 AS

`RkgAsDisable` 停用一个用户 AS，步骤照 panthor 的 `panthor_mmu_as_disable` [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:619-653]，与 AS0 的停用（[固件地址空间](../../firmware/address-space/design.md)的"停用 AS0"）同一次序：

1. 关该 AS 的 MMU 故障中断位。
2. 写 `TRANSTAB = 0`、`MEMATTR = 0`、`TRANSCFG = UNMAPPED`，发 `UPDATE` 并等完成。
3. 清缓存（`GpuDevFlushCaches`）。

- 清缓存放在 `UPDATE(UNMAPPED)` 之后。理由同 panthor 第 645～650 行的原文注释：`UNMAPPED` 生效之后不再有页表遍历把这个 VM 的数据拉进缓存，这时清缓存写回的才是全部脏行；之后进程退出、VidMm 回收页表与页时，L2 不会再把脏行写回已经交还系统的内存。先清缓存的话，清完到 `UNMAPPED` 生效之间 GPU 仍可经这个 AS 访问并写进 L2。
- 失败语义照 panthor：第 2 步失败（AS 命令超时，或 MMU 早先已标记无响应而跳过）直接返回该状态，不清缓存，AS 状态未知；第 2 步成功再清缓存，返回清缓存的结果。第 2 步超时与清缓存超时都请求一次复位，跳过时复位在标记时已请求过。引擎已不在 READY 或 RESETTING（引擎停止、挂起）时复位请求不起作用，调用方照样收回槽。
- "第 2 步成功、清缓存失败"时硬件 AS 已是 `UNMAPPED`。各调用方的处理：页错误（已置 `AsFaulted`）、进程销毁而组仍在槽上（置 `AsOffDestroyed`）、放 AS、引擎停止、引擎挂起都照样把簿记记成"AS 已关"或收回槽，与硬件一致；换出槽失败时槽仍归原 VM，簿记把一个硬件已 `UNMAPPED` 的 AS 当作活的（panthor 的 `goto out_unlock` 相同），已请求的复位在第 ⑤ 步收回全部 AS，原 VM 下次绑槽时重新启用。复位到来之前原 VM 若被复用，绑槽走"仍占着 AS、直接用"一支（panthor 的 `out_make_active` 相同），不经 `RkgAsEnable`；停用的第 1 步已关掉这个 AS 的故障中断位，只有 `RkgAsEnable` 会重新打开，中断服务例程按 `INT_STAT` 认领，屏蔽掉的故障不进页错误处理。结果是 GPU 经这个 AS 的访问不会报页错误，作业停住，由清缓存超时时已请求的复位（或系统的超时检测）收回 [推断]。
- 步骤次序与失败判定写成纯函数 `RkgMmuAsDisableRun`（`driver/mmuwait.h`，内核与主机单测编同一份），三步经回调执行。
- 两步各写一行日志，带调用原因（见[参考](reference.md)）。调用原因与级别：页错误、引擎停止、引擎挂起、进程销毁而组仍在槽上写 'I'；换出槽与放 AS 写 'D'（正常负载下频繁发生）。
- 与参考的差别：清缓存沿用全驱动唯一的一份序列 `GpuDevFlushCaches`（`GPU_FLUSH_CLEAN_INV`：L2 与 LSC 清理并失效，其余缓存失效），panthor 的 `as_disable` 对其余缓存传 0。多做的是对只读缓存的失效，不把数据写回内存，不影响停用的正确性。本驱动的 `LOCK`/`UNLOCK` 都在同一次持 AS 锁里做完，停用时不会遇到锁着的区域，没有 panthor 的"有锁定区域先 `UNLOCK`"一步。
- 调用点都在 AS 锁之下等待 AS 命令（每条最多 100 ms）与清缓存（最多 100 ms），panthor 同样在 `slots_lock` 之下等待：

| 调用点 | 路径 | 持的锁 |
|---|---|---|
| `RkgVmActive` | 绑组时没有空槽，换出 LRU 头 | 硬件门（调用者已持，调度线程持共享）、调度锁、AS 锁 |
| `RkgVmReleaseAllAs(TRUE)` | 引擎停止 | 硬件门独占、AS 锁 |
| `RkgVmSuspendAllAs` | 引擎挂起 | 硬件门独占、AS 锁 |
| `RkgVmDropAs` | 放 AS（VM 最后一个引用，或进程销毁时没有组在槽上） | 硬件门共享、AS 锁 |
| `RkgVmProcessDestroy` | 进程销毁而组仍在槽上 | 硬件门共享、AS 锁 |
| `RkgVmFaultsTake` | 用户 AS 页错误（`group.c` 的 `RkgSchedHandleMmuFaults` 调） | 硬件门共享、AS 锁（调度线程） |

### AS 命令的等待

一条 AS 命令（`UPDATE`、`LOCK`、`UNLOCK`）分两步等 `AS_STATUS.AS_ACTIVE` 清零：写 `AS_COMMAND` 之前一次，写入之后再一次，每次最多 100 ms，每 10 µs 读一次。时限与 Linux panthor 的 `wait_ready` 相同，两者都把超时当作 MMU 已无响应、要复位，不当作可以再等一段时间。

- 任一次等待超时即判 MMU 无响应：写一行 'E' 写明 AS、命令、超时发生在写命令之前还是之后、最后的 `AS_STATUS`、等了多久与引擎状态，请求一次整卡复位，本次命令返回 `STATUS_DEVICE_HARDWARE_ERROR`。
- 标记之后 AS 命令不再等待、不写寄存器，直接返回跳过（`RKG_ST_MMU_SKIPPED`）。只有标记后的第一次跳过写一行 'W' 写明最初停止响应的 AS 与当时的命令，之后只计数。原因：当 GPU 挂死时 `LOCK` 等不到在途访问结束，`AS_ACTIVE` 一直保持；不设标记时每条页表更新都要等满 100 ms 再失败，开发板实测一次挂死后 41 s 里等了 369 次，分页路径被拖住，系统的超时检测随之推迟。
- 复位收回全部 AS 之后清标记，另报标记期间跳过的命令数；引擎停止与恢复时也清，GPU 软复位成功之后同样清（`GpuGpuReset`）。清过标记后，下一条 AS 命令若仍无响应就再等一次时限、重新标记。
- 等待状态与标记只有一份，在 `GPU_DEVICE.MmuWait`：MCU 的 AS0 与用户 AS 1～7 用同一个实现（`driver/vm.c` 的 `GpuDevAsSendCmd`），与 panthor 的 MCU VM 经同一个 `as_send_cmd_and_wait` 相同。用户 AS 的命令在 AS 锁下改它；AS0 的命令只在引擎停止、bringup、拆除（持 `CtlLock`）或整卡复位（持硬件门独占）时执行，与用户 AS 的命令不并发。
- 成功的等待记录最长一次；不短于 10 ms、是新的最大值且诊断行未满 8 行时写一行 'W'，用来看重负载下离时限还有多远。
- TLB 失效没做成时分页包怎么处理，见[GPU 页表与分页操作](../page-tables/design.md)（`KMD-MEM-PT`）的"TLB 失效没做成时的分页包"。

### 能否写硬件、能否当场放页

本模块全部写 GPU 寄存器的操作经同一个入口 `RkgVmHwEnter`：取硬件门 `HwGate` 共享（独占者都持门有界，等门的时长有上限），读一次判定输入，交给纯函数 `RkgVmHwDecide`（`driver/vmgate.h`，主机单测与内核同一份）。做法对照 panthor：MMU 操作只用 `drm_dev_enter` 判设备是否还在，复位前后由 `panthor_mmu_pre_reset`、`panthor_mmu_post_reset` 统一收回全部 AS [参考: linux/panthor/panthor_mmu.c:1982-2032]；解除映射时 `LOCK` 失败就不拆映射、不放页 [参考: linux/panthor/panthor_mmu.c:3233-3246]。本驱动的整卡 TDR 分两个 DDI：`ResetFromTimeout` 在本 DDI 内持硬件门独占做完硬件步骤，返回后到 `RestartFromTimeout` 之前是清理期（`Tdr.Active` 为 1），别的线程仍然能取得硬件门。持独占做硬件步骤期间只有复位线程自己会走到本模块的入口（持独占再取共享），判定只在这一段（`Tdr.Stage` 2～6）按复位进行到哪一步判；清理期与其它时刻按通常规则判，清理期 AS0 已重新启用、MCU 在运行，MCU 窗口的映射与解除照常发 `LOCK`/`UNLOCK`。

| 判定 | 条件 | 调用点怎么做 |
|---|---|---|
| 可写硬件 | 不在复位线程的 ②～⑦ 里、引擎 READY 或 RESETTING（含 TDR 清理期）、已上电且没判死、该地址空间已启用 | 正常发 AS 命令 |
| GPU 已停 | 复位线程在 ⑤～⑦ 里（`Tdr.Stage` 4～6）且第 ④ 步（MCU 停、软复位）没失败（`Tdr.Failed` = 0）；已下电；引擎 OFF 或 SUSPENDED；地址空间没有启用（AS0 的 `As0Enabled` 为假） | 只改簿记；AS 寄存器已随复位清掉或已关，TLB 里没有可用的旧项，可以当场放页 |
| GPU 可能仍在运行 | 复位线程在 ②③④ 里（`Tdr.Stage` 2～3），或在 ⑤～⑦ 里而复位已失败；硬件已判死；引擎 LOST | 只改簿记；不放页，映射挂到延迟链 |

- 各调用点的做法：放 AS（`RkgVmDropAs`）只放槽号、`ActiveCnt` 与 LRU，硬件 AS 由随后的复位或停引擎关掉；进程销毁时 GPU 已停记 `AsOffDestroyed`，可能仍在运行则留给复位；记根表只记、不发 `UPDATE`；刷新范围见下文"分页后的 AS 刷新"；建内核映射在"可能仍在运行"时回 `STATUS_DEVICE_NOT_READY`；解除内核映射见下文"延迟放页"。
- 原因行由 `RkgVmHwNote` 写：同一调用点、同一判定只写第一次（对象、判定与全部输入、做了什么），之后只计数。
- 复位线程在第 ⑥ 步重启固件之后 MCU 又在运行，此时仍判"GPU 已停"：第 ②③ 步已终止全部组，重启后的固件不再访问这些组的内核对象，用户 AS 在第 ⑤ 步已全部收回（依据 `RkgResetSteps` 的步骤次序）[推断]。

### 延迟放页

- 解除内核映射时 TLB 没有失效（判定为"GPU 可能仍在运行"，或 `LOCK`/`UNLOCK` 失败），映射记录 `RKG_KMAP` 连同 BO 引用挂到 `Eng->KmapDeferred`（AS 锁保护），写一行 'I'（前 8 次，之后 'D'）。
- 进程预留区的映射仍然清叶表 PTE、还 VA，只把页留着：新映射在这段 VA 上会再发一次 `LOCK`/`UNLOCK`，或在复位之后、AS 重新启用时才可见。
- MCU 窗口的映射同样先清 AS0 的 PTE、还 VA，只把页留着。每条记录记下来源（MCU 窗口或进程预留区）。
- `RkgVmReleaseAllAs`（复位第 ⑤ 步、引擎停止，都持硬件门独占）收回全部 AS 之后放 BO 引用。硬件没有确认停下时整条不放，留到下一次收回：第 ④ 步失败的 TDR，或硬件已判死（`BROKEN`）。`BROKEN` 时 GPU 的电源与 MCU 留在原状，可能仍在访问这些页；进入 `BROKEN` 时 `HwOn` 已关，`HwOn` 为 0 不能说明 GPU 已下电。`BROKEN` 的页按"内存不释放"的规则留到重启。
- 引擎停止时 MCU 仍在运行、AS0 仍启用，MCU 窗口来源的项的 TLB 没有失效过，留在链上：复位第 ⑤ 步（软复位已清掉 TLB）或引擎对象释放时再放。引擎对象释放（`RkgEngineCleanup` 调 `RkgVmKmapDrainIdle`）在拆除走完之后，固件已停、AS0 已关；这时仍是 `BROKEN` 或 AS0 仍启用则不放，写一行 'W'。

## KMD-MEM-VM-ROOT 根表与 AS 刷新

- `SetRootPageTable` 取 `Address.SegmentOffset` 当根表物理地址，经 `hContext → 设备 → 进程 → VM` 找到 VM。
- VM 记根表地址与项数，并把"来自 DDI"置真。
- VM 已占 AS 且可写硬件时，同一次 AS 锁内写 `TRANSTAB` 并发 `UPDATE`；不能写硬件时只记根表，下次绑定时用它启用。硬件门只在快查发现占着 AS 时拿。
- 快查与加锁之间被绑上 AS 时，放锁、拿硬件门、重来一轮。锁层次不允许在 AS 锁内拿硬件门。
- 分页执行到 Level 3 更新时，把目标表物理地址记为观察值。
- DDI 没给过根表时，观察值落到 VM 的根表字段；DDI 值优先，观察值与 DDI 值不一致时只记 'W'，不覆盖。
- 调度线程绑槽前也按 DDI 值、再按观察值取根表；两者都没有就不绑。
- 根表项数不改硬件行为；走表 Escape 会读出它。开发板上用户上下文为 512。

### 分页后的 AS 刷新

- 分页代码执行 `UPDATE_PAGE_TABLE`、`FLUSH_TLB` 后调 `RkgVmFlushRange`。
- 无锁快查 `AsId <= 0` 时直接返回成功，`Flushed = FALSE`，不拿锁。
- 占着 AS 时经 `RkgVmHwEnter` 取门并判定，再在 AS 锁内复查 `AsId` 与 AS 是否已关。
- 可写硬件才发 `AS_LOCKADDR` 与 `LOCK`，然后 `UNLOCK`。`RkgAsUnlockRegion` 内先清缓存。
- GPU 已停时不发命令，返回成功：AS 寄存器已随复位清掉。
- GPU 可能仍在运行时返回 `RKG_ST_VM_TLB_STALE`、`Flushed = TRUE`：分页包压到复位之后才报完成。
- `Size == 0` 不发命令，返回成功。
- 不占 AS 时不刷 TLB：TLB 属于该 AS。绑槽时启用 AS 会重写 `TRANSTAB` 并发 `UPDATE`。

## KMD-MEM-VM-KMAP 内核对象映射

### 用户进程：内核对象预留区

- 入口 `RkgVmMapKernel`，VM 非空时走本进程预留区。
- 前提：进程有预留区分配器、VM 未销毁、叶表齐 128 张。缺一个就返回 `STATUS_INSUFFICIENT_RESOURCES`。
- 在 `ProcessLock` 下从区内分配器取 VA。大小大于等于 2 MiB 按 2 MiB 对齐，否则按 4 KiB。
- 逐页写 KMD 叶表：`McuPtAttr(只读, 不可执行, 缓存) | PFN << 12`，与 MCU 窗口同一份属性模板。写法是 8 字节对齐的 volatile 写。
- 写完做 `dsb sy`，再按需发 AS 的 `LOCK`/`UNLOCK`。叶表页是写合并映射，不需 DC 清理。
- AS 命令失败时清回 PTE、还 VA；复位已由 AS 命令函数排好。判定为"GPU 可能仍在运行"时不建映射，返回 `STATUS_DEVICE_NOT_READY`；"GPU 已停"时只写叶表。
- 成功后取一个 BO 引用，把映射记进 `RKG_KMAP`，计 `kobj_map`。
- 失败计 `kobj_fail` 并记一条 'E'。
- 解除映射 `RkgVmUnmapKernel`：清 PTE、`dsb`、按需刷新、还 VA；放锁后才放 BO 引用。TLB 没有失效时改为挂延迟链，见"延迟放页"。
- 内核 BO 的创建和销毁调用这两个原语。BO 持有 VM 引用，因此叶表与进程对象活到映射拆完。

### AS0：MCU 窗口

- VM 为空时 VA 来自 MCU 窗口 `[0x04200000, 0x08000000)` 的分配器。
- 改表前经 `RkgVmHwEnter` 判定：可写硬件才发 AS0 命令；GPU 已停只改内存；无法取得硬件门或 GPU 可能仍在运行时不建映射，返回 `STATUS_DEVICE_NOT_READY`。窗口 VA 不足或 AS0 页表没建时也拒绝，第一次写原因（窗口范围、请求大小、已有映射数）。
- 顺序：AS0 `LOCK` → 逐页 `McuPtSetPte` → `dsb` → 清缓存与 `UNLOCK`。失败时回滚已写的页。
- 解除映射时，如果引擎已停且调度线程已退出，先按超时循环拿控制锁，避免与固件卸载并发。

## KMD-MEM-VM-FAULT 页错误

- DPC 只把 MMU 的故障位记进 `PendingMmu`。调度线程取出后调 `driver/group.c` 的 `RkgSchedHandleMmuFaults`：处置次序（现场扫描、读现场、归属行、杀组、放引用）在那里，本文件只提供读现场、关 AS 与写归属、扫描行的分段入口（`driver/vmfault.h`），不调 `group.c`、`submit.c`。下面各条写的是这些分段入口。
- 函数只认 bit0～15（各 AS 的页错误）；bit16～31 是各 AS 的命令完成（`REQ_COMPLETE`），不是故障 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:655-659 panthor_mmu_fault_mask()]。CSF GPU 的总线错误由 `GPU_FAULTSTATUS` 报告，不在 MMU 中断里。
- 引擎已停或硬件不可用时直接返回，不读 AS 寄存器。
- 持 AS 锁读 `AS_FAULTSTATUS`、`AS_FAULTADDRESS` 并记 'E'。
- AS0 故障表示 MCU 故障，排整机复位，不进上报队列。
- 用户 AS：填故障现场（AS、状态、地址、VM、进程句柄）、置未处理故障标志与 `AsFaulted`、取 VM 引用、关掉该 AS。
- 放 AS 锁和硬件门之后才杀该 VM 在槽的组，并放临时引用。
- 故障 AS 的槽仍归本 VM。下次激活时清故障位并重新启用。
- `DMA_PAGE_FAULTED` 的字段与上报归[页错误处理](../../recovery/page-faults/README.md)。

## KMD-MEM-VM-VAMAP 地址区间纯逻辑

- 区间树是侵入式 AVL 树，按起始地址排序，区间互不重叠。插入时只查下降路径上的前驱与后继。
- 区间分配器在 `[Base, Limit)` 里找最低的、对齐合适的空隙。对齐必须是 2 的幂。
- `vamap.c` 不加锁，由调用者串行化。

## 锁与并发

- 锁序：硬件门 `HwGate`（L2）→ `ProcessLock`/`McuWinLock`（L4）→ AS 锁 `AsLock`（L6）→ 刷新锁 `FlushLock`（L7）。
- 写 AS 寄存器的路径经 `RkgVmHwEnter` 持硬件门共享。引擎停止或复位时批量收回 AS，在硬件门独占下做。
- 单个 VM 的 AS 释放的判定全部在 AS 锁内：`RkgVmDropAs` 先不持门查一次，有 AS 再取门、加锁复查，在无组占用时释放槽；进程销毁时先在 AS 锁内置 `Destroyed`，再尝试放槽，仍有组占用时才把 AS 关成 UNMAPPED，槽保留到最后一个引用。
- 因此 `AsId` 的判断必须在 AS 锁内做。持硬件门共享不能排除另一个线程正在收回同一个 AS。
- `RkgVmActive`、`RkgVmIdle` 不拿硬件门。调用者必须已持硬件门；`RkgVmActive` 允许在调度锁之内调。
- 用户进程：写 KMD 叶表 PTE 与 `dsb` 在 `ProcessLock` 下；`LOCK`/`UNLOCK` 在 AS 锁下，由 `RkgVmAsFlushLocked` 做。
- AS0：改 PTE、`dsb`、`LOCK`/`UNLOCK` 整段在 AS 锁下。
- `RkgVmMapKernel`、`RkgVmUnmapKernel`、`RkgVmPut`、`RkgVmProcessDestroy`、`RkgVmSetRoot`、`RkgVmFlushRange` 自己拿硬件门。调用者不得持调度锁、`ProcessLock`、AS 锁与文件锁。
- 预留区 VA 分配器与 KMD 叶表 PTE 的写由 `ProcessLock` 保护；MCU 窗口由 `McuWinLock` 保护。
- `RkgVmAsAvailable` 只读软件簿记，持 AS 锁，可在调度锁之内调。
- `RkgVmEscGetState` 不读 VM 状态位，直接返回 USABLE；不拿锁，不访问引擎。`vm_id` 不为 0 时返回 `STATUS_INVALID_PARAMETER` 并写原因。
- 延迟链 `Eng->KmapDeferred` 由 AS 锁保护；放页在放锁之后，MCU 窗口的项另取 `McuWinLock`。
- `vamap.c` 不加锁，由调用者串行化。

## 依赖

- 依赖[GPU 页表与分页操作](../page-tables/README.md)提供的根表、叶表与分页记录。
- 依赖[内核缓冲与 tiler 堆](../kernel-buffers/README.md)的表页缓存分配叶表页。
- 依赖寄存器读写与轮询、复位请求两个模块。
- 被调度模块依赖：绑槽、腾槽与页错误杀组。
- 被内核缓冲依赖：内核 BO 的 GPU 地址从这里取。
- 被恢复模块依赖：AS 槽的挂起与恢复。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每进程一个 VM，页表与用户 VA 归 VidMm | VidMm 拥有进程页表，驱动不能直接改 | 驱动自建页表与映射表 | 维护者决定 |
| AS 在首次绑槽时分配，最后一个组下槽只进 LRU | 复用 AS，避免反复关开与清缓存 | 每次解绑都关 AS | 维护者决定 |
| 没有空 AS 时回收 LRU 头的 VM | 用户 AS 只有 7 个，进程可以多于 7 个 | 直接返回忙，不回收 | 维护者决定 |
| DDI 根表优先，Level 3 观察值只在没有 DDI 值时使用 | `SetRootPageTable` 是 DDI 契约，观察值只是执行路径的副作用 | 以最后一次观察值为准 | 维护者决定 |
| 内核对象写预留区的 KMD 叶表 | 预留区表项允许驱动改成自己管理的页表 | 上下文分配与 `MapContextAllocation` | 维护者决定 |
| 用户 AS 页错误只关该 AS 并杀该 VM 的组 | 其它进程不受影响，设备可继续用 | 页错误就整卡复位 | 代码 |
| VM 不因页错误变成不可用 | 页表归 VidMm；页错误只杀组，VM 下次激活时重新启用 AS，没有要报 UNUSABLE 的状态 | 页错误后把 VM 标成不可用，后续 Escape 全部失败 | 代码 |
| AS0 页错误按 MCU 故障整机复位 | 固件自己的地址空间出错，驱动无法局部恢复 | 只关 AS0 | 代码 |
| VM 最后一个引用才放进程对象与叶表 | 残留内核对象还持 VM 引用，提前放页会写到已释放内存 | `DestroyProcess` 里立即释放 | 维护者决定 |
| 进程已销毁但组还在槽上时，AS 关成 UNMAPPED | VidMm 马上回收页表，AS 不能再指着它；不排整机复位 | 保持 AS 不动，等组自己退出 | 代码 |
| 用户 AS 停用先置 `UNMAPPED` 并 `UPDATE`，再清缓存；换出槽同样整套停用 | `UNMAPPED` 生效之后不再有页表遍历把该 VM 的数据拉进缓存，清缓存写回的才是全部脏行，VidMm 回收页表与页之后 L2 不再写回 | 先清缓存再置 `UNMAPPED`；换出槽只清缓存、不置 `UNMAPPED` | [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:619-653] |
| 引擎挂起时解绑全部用户 AS | 挂起后硬件状态重来，恢复前任何 AS 都不该被当成活的 | 保留槽位，恢复后沿用 | 代码 |
| `vamap` 节点由调用者预分配，库内不分配内存 | 在锁里调用不会因内存失败半途而废 | 库内部分配节点 | 维护者决定 |
| 区间分配用最低地址首次适配 | 地址可预测，便于日志与复现 | 最高地址或随机分配 | 维护者决定 |
| 一次等待超时即判 MMU 无响应，之后跳过 AS 命令 | 当 GPU 挂死时 `AS_ACTIVE` 一直保持，每条页表更新都要等满时限再失败（开发板实测一次挂死后 41 s 里 369 次），分页路径被拖住、系统的超时检测随之推迟。因此一次超时即标记并只请求一次复位，之后的命令不再等待也不写寄存器。 | 每条命令都等满时限；连续多次超时才标记 | 开发板实测 |
| 跳过的命令只在第一次写原因 | 当 GPU 挂死期间有大量 AS 命令被跳过时，逐条写原因会让日志被重复行占满。因此只写第一次，之后用计数汇总。 | 每条跳过都写一行 | 开发板实测 |
