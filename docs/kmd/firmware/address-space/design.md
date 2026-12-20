# 固件地址空间的设计

本文件说明 AS0 页表的形状、固件段与表页共用的连续池、建表与启停的顺序，以及失败时的处理。页表描述符的通用位定义与用户 AS 的写法见[GPU 页表与分页操作 › platform.md](../../memory/page-tables/platform.md)。

- 文档号：`KMD-FW-AS`。

## 概述

AS0 由三部分组成：一块连续物理内存池、建在池上的四级页表、操作 AS 寄存器启停它的代码。`MCUPT` 挂在 `Dev->Mmu.Pt`，只记录根表地址、表页数与已映射页数；`mcupt.c` 不引用内核头文件，表页通过 `MCUPT_OPS` 回调从池里分配。

| 结构 | 归属 | 关键字段 |
|---|---|---|
| `MCUPT` | `Dev->Mmu.Pt`；`mmu.c` 初始化并填入回调，之后 `mcupt.c` 只改自己的计数 | `Ops`、`RootPa`、`Root`、`TablePages`、`PagesMapped` |
| `MCUPT_OPS` | 由 `mmu.c` 填：`AllocTable` 从池发一页，`TableCpu` 按物理地址反查 CPU 指针 | `Ctx` 是 `Dev` |
| `GPU_POOL` | `Dev->Pool`，只有 `mem.c` 写；其它模块只读其中的地址、用量与属性 | `Va`、`Pa`、`Size`、`Used`、`WriteCombine` |
| `GPU_MMU` | `Dev->Mmu`；`Built` 在根表建好时置真，`As0Enabled` 由启用与停用改写 | `Pt`、`Built`、`As0Enabled` |
| 表项本体 | 池里的表页，8 字节对齐的 64 位 `volatile` 读写 | L0～L2 是表描述符，L3 是页描述符 |
| 主机自测的表页 | 测试程序用模拟物理地址分配器代替池，编同一份 `mcupt.c` | — |

## KMD-FW-AS-PT 页表与描述符

### 页表形状

- 四级，每级 9 位索引、512 项、一页 4 KiB。
- 索引取 VA 的位：L0 为 `[47:39]`、L1 为 `[38:30]`、L2 为 `[29:21]`、L3 为 `[20:12]`。
- VA 上限为 2^48，PA 上限为 2^40；越界返回 `MCUPT_E_RANGE`。
- 只用 4 KiB 页描述符，不写 2 MiB 块描述符。
- 表描述符为下一级表 PA`[47:12]` 与 `0b11` 按位或；不设 NSTable、APTable、XNTable，也不加 Linux 的软件位 bit55。
- 页描述符为属性模板与 PA`[47:12]` 按位或；模板的低两位固定 `0b11`，模板里不许带地址位。
- 同一页已映射过再映射，返回 `MCUPT_E_BUSY`，不改任何表项。

开发板实测：本板固件的 7 个可加载段落在 6 个 2 MiB 区里，表页为 L0 一张、L1 一张、L2 一张、L3 六张，共 9 页；页描述符 224 个。

### 属性模板

段属性由固件段的标志计算：没有 WR 位就是只读，没有 EX 位就是不可执行，cache mode 等于 CACHED 才可缓存。

| 段类型 | 模板值 | 本板用在 |
|---|---|---|
| 只读、不可执行、可缓存 | `0x0060000000000FC7` | MCU VA 0、0x400000、0x410000、0x01000000 |
| 只读、可执行、可缓存 | `0x0000000000000FC7` | 代码段 0x00800000 |
| 可写、不可执行、可缓存 | `0x0060000000000F47` | 数据段 0x02000000 |
| 可写、不可执行、非缓存 | `0x0060000000000E43` | shared 段 0x04000000 |

- 可缓存用 `AttrIdx1`（WB）加内部共享 `SH=IS`；非缓存用 `AttrIdx0`（NC）加外部共享 `SH=OS`。
- `AF`、`nG`、`AP[1]` 与类型位恒置；只读再加 `AP[2]`，不可执行再加 `UXN|PXN`。
- 四个模板与 `McuPtAttr` 的计算在编译期用 `CSF_C_ASSERT` 对过。

`McuPtMemattrFromMair` 与 `McuPtTranscfg` 只被主机自测调用，驱动直接使用 `MCUPT_MEMATTR` 与 `MCUPT_TRANSCFG` 常量。

### 核对映射与故障位判读

- `McuPtVerify` 按 `McuPtWalk` 的同一顺序逐级读描述符，与调用者给的期望物理地址比对，结果分五种：一致；没有根表或 VA 越界；第 n 级描述符低两位不是 `0b11`；第 n 级表描述符指向的地址不是本页表的表页；L3 的物理地址与期望不同。各级读到的描述符一并交回。
- `McuPtFaultDecode` 把 `MMU_INT_RAWSTAT`、`GPU_FAULTSTATUS` 与 AS0 的 `FAULTSTATUS` 判读成页错误掩码、命令完成掩码、总线错误及其地址空间。位定义与依据见 [MCU 启动的平台规则 › 故障位](../mcu-boot/platform.md#故障位)。
- 两个函数都只被固件启动失败的现场判读调用，见 [MCU 启动的设计 › 启动失败的现场判读](../mcu-boot/design.md#启动失败的现场判读)。

### 并发与加锁

- IRQL：与调用者相同，实际都在 `PASSIVE_LEVEL`。
- 持有的锁：无。池只有一条使用路径，调用者持 `CtlLock`；改 MCU 窗口的页时调用者持 `McuWinLock` 与 `HwGate`。

## KMD-FW-AS-POOL 连续内存池

### 分配

- 大小依次试 4 MiB、2 MiB；保护属性依次试 `PAGE_READWRITE | PAGE_WRITECOMBINE`、`PAGE_READWRITE | PAGE_NOCACHE`。
- 物理地址上界为 `0xFFFFFFFF`，即必须低于 4 GiB。
- 取得后核对 4 KiB 对齐且整块低于 4 GiB；不满足就释放并继续试下一档。
- 用了哪种属性记进 `Pool.WriteCombine`，日志与 `GET_STATE` 都报告。
- 池在 `StartDevice` 试分一次，失败只记日志；装载（`GpuOpFwLoad`）时再试一次。

低于 4 GiB 是硬要求：描述符的输出地址只有 40 位，MCU 也只能寻址 4 GiB。

### 发页

- 按页顺序往后发，不回收单页；`Used` 归零只有两条路：`GpuPoolReset` 与整池释放。
- 物理地址不需要额外映射表：第 i 页的地址等于 `Pa + i × 4096`。
- 发页时用 `CsfNcZero` 清零，不用 `memset` 或 `RtlZeroMemory`。
- 每块的分配记一行 `I`，包含内核 VA、PA、MCU VA 与大小，即地址三元组。

清零与拷贝只走对齐的 4/8 字节访问，原因是这块内存是 Device 属性：非对齐访问和 `DC ZVA` 会触发对齐异常。

### 反查与释放

- `GpuPoolPaToVa` 只接受池内已发出的范围；越界返回 `NULL`。
- 释放整池用 `MmFreeContiguousMemory`，然后把 `Pool` 结构清零。
- 拆除失败时 `Dev->Leaked` 置位，池故意不释放：GPU 可能还在写它。

## KMD-FW-AS-AS0 AS0 启停与查询

### 建 AS0 并启用

1. 分池；已有池就直接用。
2. `GpuPoolReset` 把 `Used` 归零，页内容等到发页时再清。
3. 建根表：从池里发一页当 L0，记下 PA 与 CPU 指针。
4. 逐段：按段大小发页、拷贝初始数据、按段属性写页描述符，每个段记一行 `I`。
5. 记一行汇总：页描述符数、表页数、池用量与属性。
6. 屏障：ARM64 上是 `dsb`，x64 编译时退化为 `KeMemoryBarrier`。
7. 写 `AS_TRANSTAB`、`AS_MEMATTR`、`AS_TRANSCFG`，都是 64 位、先低后高。
8. 输出 `AS_COMMAND UPDATE` 这一行日志，随后落盘。
9. 发送 `AS_COMMAND UPDATE`：先等 `AS_ACTIVE` 为 0，写完命令再等为 0，两段各 100 ms。
10. 回读三个寄存器与 `AS_STATUS` 并记日志；成功则把 `As0Enabled` 置真。

第 6、7、9 步与用户 AS 是同一份实现（`driver/vm.c` 的 `GpuDevAsProgram` 与 `GpuDevAsSendCmd`），与 panthor 的 MCU VM 经同一个 `as_send_cmd_and_wait` 相同 [参考: linux/panthor/panthor_mmu.c:556-659]。等待状态在 `Dev->MmuWait`（`driver/mmuwait.h`），AS0 与用户 AS 共用：

- 一次等待超时，MMU 标记为无响应，写一行 `E`，并经 `RkgResetRequest` 请求一次复位（引擎不在 `READY` 或 `RESETTING` 时这一请求不起作用，由调用者按返回码处理）。
- 标记之后的 AS 命令不等待、不写寄存器，返回 `STATUS_IO_DEVICE_ERROR`，只在第一次写原因。
- GPU 软复位成功之后（`GpuGpuReset`）或复位收回全部用户 AS 时清标记。

第 9 步的等待在前 2 ms 每 10 µs 轮询一次，之后每 1 ms 一次。`GpuPoll32` 会睡眠，只能在 `PASSIVE_LEVEL` 调用。

### 停用 AS0

停用按 panthor 的 `panthor_mmu_as_disable` 的次序进行，先置 UNMAPPED，后清缓存，两步都在 `GpuAs0Disable` 之内 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:619-653]：

1. `AS_TRANSTAB` 写 0、`AS_MEMATTR` 写 0、`AS_TRANSCFG` 写 UNMAPPED（0x1）。
2. 发送 `AS_COMMAND UPDATE` 并等 `AS_ACTIVE` 归零，写一行 `mmu: AS0 -> UNMAPPED done` 或 `FAILED`。失败时直接返回，`As0Enabled` 不改。成功则把 `As0Enabled` 置假，并把出参 `Unmapped`（调用者可传 NULL）置真，调用者据此区分失败在哪一步。
3. 清 GPU 缓存（clean+invalidate）并等完成（`GpuDevFlushCaches`，持 `Dev->FlushLock`）。成功写一行 `mmu: AS0 disable: flush caches ... done`，超时写一行 `E`。`GpuAs0Disable` 返回这一步的结果。
4. 两步都成功之后才能回收段与表页：卸载路径在停用之后才调 `GpuFwRelease`；池本身留到拆除时才 `GpuPoolFree`。

清缓存必须在 UNMAPPED 生效之后。panthor 在这一步的注释写明：清缓存放在 `UPDATE(UNMAPPED)` 之后，才能保证此后没有页表遍历再把这个地址空间的数据拉进缓存，内存交还系统之前的写回才是完整的 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:645-650]。次序反过来时，清缓存完成到 UNMAPPED 生效之间，MCU 的访问或页表遍历仍可把行写进 L2，这些行可能在内存池释放之后才写回 [推断]。

停用的结果有三种：

| 结果 | AS0 | `As0Enabled` | 内存池 |
|---|---|---|---|
| 两步都成功 | 已停用，缓存已写回 | 假 | 可以释放 |
| `UPDATE` 失败 | 状态未知，MMU 可能仍在遍历池里的页表 | 不改 | 不能释放 |
| `UPDATE` 成功，清缓存失败 | 已停用，L2 的脏行没有确认写回 | 假 | 不能释放 |

与 panthor 的差别：AS0 的 MMU 中断屏蔽由固件启动与复位统一设置，AS0 页错误时由页错误处理关掉，启停 AS0 时不改；AS0 不使用 `LOCK`，没有"先 `UNLOCK`"一步。

### 查询

- `GpuMcuVaToCpu` 走表得到物理地址，再由 `GpuPoolPaToVa` 换成 CPU 指针。它只换算一页之内的地址，跨页由调用者自己切。
- `GpuQueryAsDump` 读一个地址空间的 AS 寄存器，可选地在 CPU 侧走一遍驱动自己的 AS0 页表。
- `GpuQueryMcuRead` 按 MCU VA 读驱动为 MCU 映射的内存，每页查一次表。

### 并发与加锁

| 操作 | IRQL | 锁 |
|---|---|---|
| 分池、建表、逐段映射、启停 AS0 | `PASSIVE_LEVEL`（会睡眠等寄存器） | `CtlLock` |
| 发页与清零 | 与调用者相同，实际都在 `PASSIVE_LEVEL` | 无（池只有一条使用路径） |
| 改 MCU 窗口的页 | `PASSIVE_LEVEL` | `McuWinLock`、`HwGate` |
| `AS_DUMP`、`MCU_READ` | `PASSIVE_LEVEL` | `CtlLock`（最多等 2 s）；走表与读内存期间另持 `McuWinLock` |
| `AS_DUMP` 读寄存器本体 | 不高于 `DISPATCH_LEVEL` | `HwRundown` 保护；GPU 未由驱动上电时返回 `STATUS_DEVICE_NOT_READY` |

## 失败处理

| 失败点 | 处理 |
|---|---|
| 池分不到 | 记 `E`，返回 `STATUS_INSUFFICIENT_RESOURCES`，步骤 `FW_ALLOC` |
| 根表分不到 | 同上；`MCUPT_E_NOMEM` 映射成 `STATUS_INSUFFICIENT_RESOURCES` |
| 某段发页或映射失败 | `GpuFwRelease` 回收全部段与表页，步骤按错误码取 `FW_ALLOC` 或 `FW_MAP` |
| AS0 启用超时 | 记 `GpuDumpState`；停用（置 UNMAPPED、清缓存）两步都成功就回收内存，否则进入 `BROKEN`，原因按失败的一步写（见本表下方） |
| 复位后重新启用失败 | 同样先停用，两步都成功就留在 `FW_LOADED`，否则进入 `BROKEN` |
| 固件启动失败且有 AS0 页错误或 MCU 总线错误 | 先停用 AS0 再停 MCU；MCU 停下但停用失败时进入 `BROKEN`，原因按失败的一步写（见本表下方） |
| 停用时 AS 命令或清缓存超时 | 记 `E`，把错误往上返回；冷拆除（`GpuQuiesce`）补一次软复位之后进入 `BROKEN`；温断电返回失败，由调用者退回冷拆除 |

上表三处停用失败进入 `BROKEN` 时，原因串按失败的一步分写，由 `GpuAs0Disable` 的出参 `Unmapped`（`UPDATE(UNMAPPED)` 是否已成功）选择：

| 失败的一步 | 原因串开头 | 含义 |
|---|---|---|
| `UPDATE(UNMAPPED)` | `AS0 not confirmed off (UPDATE to UNMAPPED failed, AS0 state unknown)` | AS0 处于未知状态，MMU 可能仍在遍历池里的页表 |
| `UPDATE` 成功之后的清缓存 | `AS0 disable not completed (AS0 is UNMAPPED, the cache flush after it failed)` | AS0 已停用，L2 的脏行没有确认写回 |

原因串之后接场景说明：装载时是 L2 或 MMU 还可能访问内存池的说明，固件启动失败时是 `after an AS0 page fault in a failed FW_START` 或 `after a GPU bus fault on the MCU address space in a failed FW_START`；复位后重新启用失败时原因串以 `engine reset: ` 开头。调用者不按 `As0Enabled` 区分两种失败：AS0 启用失败时 `As0Enabled` 本来就是假，`UPDATE(UNMAPPED)` 再失败也读到假。

- 映射失败不回滚已写的表项：池里只有这次加载的段和表页，整池回收即可。
- 表页一律不回收，`McuPtClearPte` 只清页描述符。

## MCU 运行中改表

- 只改 MCU 窗口里的页，逐页调 `McuPtSetPte` 或 `McuPtClearPte`；窗口范围见[进程地址空间 › platform.md](../../memory/process-vm/platform.md#MCU%20窗口与%20AS0)。
- 中间级缺表时仍从池里发页。
- `LOCK`、`dsb`、清缓存、`UNLOCK` 的顺序、回滚与锁都在[进程地址空间](../../memory/process-vm/design.md)里，本模块只管页描述符。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 自己写页表逻辑，不移植 `io-pgtable-arm.c` | 只用 4 KiB 页、固定 48 位 VA，逻辑小，能编进主机自测 | 移植 io-pgtable（GPL-2.0-only，依赖 DMA API） | 代码 |
| 表页与段共用一个池，按页顺序发 | 一块池、一种属性，低于 4 GiB 只查一次 | 每段单独要一块连续内存 | 开发板实测 |
| 池先要 4 MiB，不够再要 2 MiB | 本板固件段共 0xE0000，加上表页 36 KiB，2 MiB 仍有余量 | 只按固定大小要一块 | 开发板实测 |
| 只用 4 KiB 页描述符 | 本板固件段都小于 2 MiB，块描述符没有收益 | panthor 的 2 MiB 块 | 开发板实测 |
| 页表页在 CPU 侧不缓存 | 平台非 coherent，CPU 侧不必做缓存维护，只需写命令前屏障 | 可缓存页表加 DC 清理 | 开发板实测 |
| 表页与段不单独回收 | 池里只有一次加载的东西，整体归零更简单，也不会挪走 GPU 正在走的表 | 逐页释放、按段释放 | 代码 |
| 失败时整池回收 | 段与表页在同一块池里，回收不留半份状态 | 部分回滚 | 代码 |

## 已知限制

- `GpuMcuVaToCpu` 只换算一页之内的地址，跨页由调用者自己切。
- `AS_DUMP` 的走表只走 AS0 的表，`As` 取 1～7 时也一样。
- 池只有 4 MiB 与 2 MiB 两档；2 MiB 也分不到时加载直接失败，没有更小的档。
- 页表不单独作废：拆除时 `GpuFwRelease` 清 `Dev->Mmu` 并归零池游标，池留着；下次装载由 `GpuMmuInit` 在同一个池里重建。
