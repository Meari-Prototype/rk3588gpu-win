# 页错误的测试

本文写页错误路径的开发板工具、判据与已有验证记录。

## 1. 主机自测

页错误的代码在 `vm.c`、`group.c` 与 `submit.c`，都依赖硬件寄存器与调度线程。处置次序（`group.c` 的 `RkgSchedHandleMmuFaults` 与 `vm.c` 的分段入口）由下面的 kshim 用例在登记了 GPU MMIO 窗口的主机现场上走通：AS0 屏蔽位、同一批里 AS0 复位请求的先后、杀组与放引用、`PfScan` 开时的行序；上报到 dxgkrnl 与真实固件下的杀组仍只能上板。上报顺序的纯函数 `RkgPsRetireReportPlan` 由 KMD-RCV-PF（开发板实测 1874707、1874774、1874775 的回放：先报 1874774 完成，再报 1874775 故障，故障已抬到的完成不重报）与 H32（冷丢失）覆盖；肇事作业的挑法 `RkgFaultCulpritPick` 由 H44 覆盖。硬件队列故障的载荷判定、归属来源的优先级与肇事作业的挑法是纯函数（`RkgHwqFaultPlan`、`RkgHwqFaultAttribute`、`RkgFaultCulpritPick`），由主机单测 H44 覆盖，含"连续推入两笔、表头已退役、后一笔出错"（报出的是出错那一笔的进度值）。那里的真实输入是开发板实测的进度栅栏 1 与运行时队列句柄 `FFFFAD8820C1D990`（包 30.0.1106.1358，「progress fence 1 -> group 4130 CSG 0 CS 1」与「create hw queue … rt FFFFAD8820C1D990」两行）。AS5、va `0x111000`、status `0x7cd002c3` 是故障现场的字段，不进这两个函数的入参（它们只出现在 `pagefault:` 行里）。

AS0 页错误关掉 MMU 中断屏蔽第 0 位、判死之后照常处理、温恢复之后重新打开，这三段由 kshim 用例 `as0-fault-masks-mmu-irq`（`test/kshim/test_kmd_sched_tdr.c`）覆盖。用法与 kshim 的取值：`kshim_mmio_add` 登记 GPU 的 MMIO 窗口并把 `Dev->Regs` 指向它，`Dev->HwOn` 置真、`HwState` 置 `FW_RUNNING`，按固件启动之后的样子打开第 0 位，写入故障状态与地址之后调 `RkgSchedHandleMmuFaults`。断言依次是：不产生用户 AS 的现场（`*Count` 为 0）、引擎判死且原因是 MCU 页错误（6）、`Info.Mask` 与 `INT_MASK` 寄存器的第 0 位都为 0、`INT_CLEAR` 写过这一位、日志里有 `E vm: unhandled page fault in AS0` 与 [reference.md](reference.md#2.%20日志行) 的 `W vm: AS0 (MCU) page fault …` 一行；再调一次（模拟屏蔽生效之前已经排着的故障）不再写屏蔽行、第 0 位仍为 0；随后按挂起时记下的屏蔽（第 0 位是关的）调 `RkgEngineResume`，返回成功且 `Info.Mask` 与寄存器的第 0 位重新为 1。真实输入：故障状态字 `0x047002c2` 取开发板实测的用户 AS 页错误（[进程地址空间 › 测试](../../memory/process-vm/testing.md)）；AS0 页错误在开发板上没有触发过，地址 `0x04010000` 是设想值，取 MCU 的 shared 段 `[0x04000000, 0x04010000)` 之后的第一页（[固件地址空间 › 平台](../../firmware/address-space/platform.md)）。

处置次序的另三条 kshim 用例在 `test/kshim/test_kmd_sched_state.c`（原 `test_kmd_sched.c` 第 18 节）。现场：引擎 `READY`、登记 GPU 的 MMIO 窗口、`HwOn` 置真、固件接口不置就绪（`RkgSchedHwOk` 为假：杀组不发 `TERMINATE`、直接离槽）；进程经 `RkgDxgkCreateProcess` 真建，`RkgVmSetRoot` 给根表 PA `0x100000`（不在 kshim 的假物理地址空间里，现场扫描按物理地址读不到、只扫 0 页），`RkgVmActive` 让它的 VM 占 AS1。故障状态字同上取开发板实测的 `0x047002c2`，地址 `0x12345000` 是设想值。

- `mmu-fault-as0-reason-first`：`AsBits = 0x3`，AS0 与 AS1 同一批；AS1 的 `AS_STATUS` 一直置 `AS_ACTIVE`，停用发 `UPDATE` 之前等不到空闲，`GpuDevAsSendCmd` 超时、排第二个复位请求（`AS_TIMEOUT`）。断言 `FaultReason` 是 MCU 页错误（6）、AS1 的现场照常进 `Out`（1 项、`As == 1`），且日志里 `vm: AS1 AS_ACTIVE bit stuck` 一行在 AS0 的页错误行之后（第二个复位请求确实发生过）。
- `sched-mmu-fault-kills-group`：在槽 0 上摆一个 `ACTIVE` 组（`CsgWaitingGroup`，一条队列、没有待发作业），组的 VM 是故障 VM；`AsBits = 0x2`。断言该组 `Fatal`、`FatalQueues = 0x1`、`TERMINATED` 且已离槽，日志有 `sched: group <g> on faulting VM <v>: FATAL_FAULT`，`Out` 一项，VM 的 `UnhandledFault` 置位，VM 引用计数回到调用前。
- `sched-mmu-fault-pfscan-order`：同一现场、`Eng->PfScan = 1`。断言行序：`pfscan #<n> cs`（固件接口不可用，写"no group of this vm is on a CSG slot"那一行）< `vm: unhandled page fault in AS1` < `vm: fault va 12345000` < `pfscan #<n> done (vm …` < `FATAL_FAULT`，扫描完成行带同一出错地址。`<n>` 是文件级计数、不随用例复位，从日志读出再配对。

`test/kshim/test_kmd_mem.c` 的 `vm-as-suspend-resume` 第 4 步经同一入口走用户 AS 页错误（AS1）：现场进出参、VM 的故障字段置位、AS 关成 `UNMAPPED`，收 AS 时不再停用第二次。

归属行与命令流转储的纯函数（`driver/pfscene_calc.c`）由 `test/run-sched.ps1`（`test/sched/test_pfs.c`）覆盖：

- `RkgPfsHistFind`（节 `KMD-RCV-PF mapping history lookup`）。开发板实测输入：`glbench -s fill` 缺省模式出错的组，出错前四次叶级更新依次是解除 `[0x1e40a0000, +0x10000)`、映射同一段（分配 #7100）、解除 `[0x1e4060000, +0x10000)`、映射同一段（分配 #7104），时刻取各 `pg upd#` 行首。查 `0x1e4060100` 得现状"映射分配 7104"、最近解除第 3 条；查出错地址 `0x1ce98024b00` 两项都为空；查段尾之后的 `0x1e4070000` 两项都为空（区间右开）。另有段首、段内最后一个字、最新一条是解除、空表，以及写 300 条后最旧 44 条不可见、最新一条下标 43 的设想值。
- `RkgPfsMov48Targets`（节 `KMD-RCV-PF mov48 targets`）。开发板实测输入：`JsPrepare` 按推入行 `stream 1e4060000+2416 sync 202020`、`latest_flush` 0、CSIF 96/4/8（寄存器 92 / 94）生成的 16 条里，目标恰为 `0x1e4060000` 与 `0x202020`，`MOVE48 r94, #1` 不计。另有重复立即数只计一次、跨两段流去重、`0xFFF` 与 `0x1000` 的边界、`MOVE32` / `CALL` / 操作码 `0x81` 不计、40 个目标截到 32 个的设想值。

- `RkgPfsIsCtxTarget`、`RkgPfsFindCtx`、`RkgPfsCtxChains`、`RkgPfsChainWalk`、`RkgPfsNodeLines`、`RkgPfsTargetLines`（节 `KMD-RCV-PF subqueue context and timestamp chains`）。开发板实测输入：`glbench -s fill` 缺省模式出错的一次（fence 49110 seqno 35）的 `pfdump #4`，即初始化流 `015a0001fffde580 1700000000000003`、2416 字节用户流的 302 个字、节点 `0x1e3fe0000` 与 `0x1e3fe0b78` 出错时的前 3 个字。用户流得 11 个目标、加初始化流共 12 个（与转储首行相同），第 12 个是上下文 `0x1fffde580`；目的寄存器改成 r66 或来自用户流的 r90 都不判为上下文。上下文 `+0x60`～`+0x7f` 填按转储推出的读数（`ts {0x1e3fe0b78, 0x1e3fe0b78}`、`ts_done {0x1e3fe0000, 0x1e3fe0b78}`），解析出两条链；按两个节点的实测内容顺链，`ts` 读 1 个、`ts_done` 读 2 个，都停在 `next = 0`；`head` 为 0 不读。防环（指回自身、两个节点互指）、`next` 为出错地址 `0x1ce98041780`（读不到）、`next` 不按 8 字节对齐、5 个节点的链截到 4 个是设想值。节点邻近的行：`0x1e3fe0b78` 得 3 行、加 `0x1e3fe0000` 共 5 行（含 `0x1e3fdffc0`），去重、第 0 行没有前一行、上限截断。提交前快照的行：11 个目标得 17 行，与脚本按同一规则计算的次序逐行相同，含 `0x1e3fe0b40` 与 `0x1e3fe0b80`；40 个目标截到 32 个、共 64 行。

- `RkgPfsTilerSrcReg`、`RkgPfsMov48RegTargets`、`RkgPfsFbdVa`、`RkgPfsTilerCtxDecode`（节 `KMD-RCV-PF tiler context of a pass (tiler ctx)`）。开发板实测输入：计算子队列 `CS 2` 的初始化流 `015a0001fffda500 1700000000000003` 里没有 r40 的目标；出错地址 `0x10463000000` 当作 Polygon List 解码。设想值：`CS 0`、`CS 1` 找 r40，`CS 2`、`CS 3` 不找；流里重复的值、r66、操作码 2 与小于 `0x1000` 的立即数不算，8 个不同的值只跟前 4 个、另 4 条记作没跟；帧缓冲描述符指针去掉低 6 位；上下文按 `v10.xml` 编的一行（fb 1920x1080、Hierarchy Mask 0xFFF、heap `0x1fffd0000`、几何缓冲 `0x1fffd1000` / 65536）解出各字段，另核对掩码 13 位、样本模式 3 位、层偏移 9 位有符号（-1）与几何缓冲大小 12 位的边界。

- `RkgPfsPlistScanAdd` 的当前块一类（节 `KMD-RCV-PF polygon list address and scan (plist scan)`）。开发板实测输入：30.0.1207.848 包 D 段的上下文字 0～13 与堆描述符原文（`base 600000`、`size 2097152`）。一组 8 个字分得 0 一个、本遍块（`completed_top` `0x800000`、`completed_bottom` `0x400000`）两个、当前块 `0x600000` 三个（含高位带标志的、块里最后一个字）、其它两个（`D` 段 `+0` 的第一个字 `e40001d898041c86` 与本遍块的块尾 `0xa00000`）；当前块的块尾 `0x800000` 落在本遍块里，按本遍块计。

- `RkgPfsPlrPtrMatch`、`RkgPfsPlistSrcAdd`、`RkgPfsPassChunks`（节 `KMD-RCV-PF fault va source in the polygon list (plist source)`）。开发板实测输入：30.0.1207.848 包 D 段 `polygon list +0/+40` 与 P 段 `+0` 的原文、出错地址 `0x1ce98041680` 与 `0x1ce98034b00`、两段的块头与堆描述符。核对：两行原文是按同一步长排列的 16 字节记录；往回推第 5 条的第一个字 D 是 `e40001ce980416d2`、P 是 `e40001ce98034b4a`，按掩码 `0000ffffffffff80` 都等于出错地址，`+0` 的那一个不等；`0x10463000000`、`0x10464000000` 一族是第二个字的低 48 位；掩码为 0 不算、同一 128 字节格算、下一格不算。D 段之下 8 条（推算值）加两行原文只有 `0x9f5430`（`va` − 0x50）一处命中；只有两行原文时没有命中，最近的是 `+0` 的第一个字（距离 `0xa00000606`）；命中 6 处只记前 4 处。块的列表：D 是 `0x800000 → 0x400000` 再加当前块 `0x600000`（只读 1 个块头），P 是 `0x400000 → 0x600000` 再加 `0x800000`；块头读不到时补 `completed_bottom`、当前块已列过不重复、`next` 指回自己时停、链长于上限时截断、没有块时为 0。

- `RkgPfsScanMatch` 的低 48 位比较（节 `KMD-RCV-PF scan match`）。开发板实测输入：30.0.1207.848 包推出的记录字 `e40001ce980416d2` 对出错地址 `0x1ce98041680`、`3c00010463000000` 对 `0x10463000000`，都命中；同一串记录里相邻的字不命中；接近 48 位上限时上界不回绕。

平铺器上下文一段的写行（`submit.c` 的 `RkgPfdTilerLog`）由 kshim 用例 `pfdump-tiler-ctx`（`test/kshim/test_kmd_sched_oom.c`，`test/run-kshim.ps1 -Only test_kmd_sched`）覆盖：读 GPU 内存换成一张按地址查的内存表，表里没有的地址按没有映射处理。核对 `cs1` 经帧缓冲描述符 `0x1e4011000`（指针带标志 1）找到上下文 `0x1e4030000` 并写出字段与字 0～13 的原文；Polygon List 是开发板实测的出错地址 `0x10463000000` 时两行都写 `not mapped`；描述符读不到写 `fbd … not mapped`；只清屏的通道写 `tiler ctx 0 … null, not read`；`MOVE48 r38` 不跟。`cs0` 的上下文 `0x1e4030080` 的 Polygon List 在开发板实测的增长块 `0x800000`（`TILER_OOM … vt_start 4 vt_end 3 frag_end 3 -> reply chunk 800200`）块头之后的 `0x800040`，第一行读出、第二行 `not mapped`；上下文读不到写 `not mapped`；Polygon List 为 0 时写 `null, not read`。计算子队列不写；流里没有 r40 时写一行 `none`。`cs1` 一组的出错地址是 `0x10463000000`，`cs0` 一组是 0（`source` 行写 `not searched`），两组的多边形列表都多 `-80`、`-40` 两行与 `source` 一行（13 行、14 行）。另有 30.0.1207.848 包 D 段一组：帧缓冲描述符 `0x1e3fa01c0` → 上下文 `0x1e3fa0140`，两行上下文、堆描述符（`base 600000 bottom 731b40 top 7bc800`）与 `polygon list +0/+40` 都是原文，`-80`、`-40` 两行是按记录步长推出的值，出错地址 `0x1ce98041680`。核对四行 `polygon list` 都按 `9f5480` 读出；`scan` 行写 `128 of 43904 byte(s) read, …; 0 zero, 0 in completed chunk(s), 0 in the current chunk 600000, 16 other: …`；`source` 行写 `in 3 chunk(s) [800000 400000 600000(current)]: 320 of 6291456 byte(s) read, 1 hit(s): 9f5430 (-50) e40001ce980416d2`；共 10 行。每种情况核对返回的行数与日志行数相同。

缺省的堆现场（`heap.c` 的 `RkgHeapPfLog`，行首 `pfheap`）由 kshim 用例 `heap-chain-board`（`test/kshim/test_kmd_mem.c`）里的一项覆盖：开发板实测的堆（上下文 `0x200000`，块 `0x400000`、`0x600000`、增长块 `0x800000`，2048 KiB，上限 64，target in flight 65535），块头换成页错误时的实测读数（`0x600000` 的 next 是 `0000000000800200`，另两块为 0），出错地址 `0x10463000000`。核对一行上下文与三行块头、块按从旧到新写成 `chunk 0`～`chunk 2`、`600000` 的 next 解成 `800000` 与 `2048 KiB`，共 4 行，没有 `pfscan` 行。

驱动里其余的取数与写行（`vm.c` 的 `RkgVmMapHistNote`、`RkgVmFaultHistLog`、`RkgVmPfHeapLog` 的次数控制，`submit.c` 的 `RkgPfDumpRequestLocked`（含同组子队列的现场）、`RkgSchedPfDumpRun`、同组子队列读流的 `RkgPfdPeerLog`、提交前快照 `RkgPfPreSnap`，`paging.c` 的 `RkgPagingGpuRead`）依赖页表与调度线程，只能上板。

片元作业结束的等待掩码（[design.md §13](design.md#13.%20片元作业结束的等待)）在 mesa 树里，由 x64 套件 `d3d12-pvk` 的 `D12-PVK-DEV` 覆盖（`src/panfrost/d3d12/tests/d3d12_draw_panvk_cases.c` 的 `check_frag_end_waits`）。用例在假 kmod 设备上按开着断言的构建录一条完整的渲染通道（一次绘制、一次带索引绘制），结束通道时走驱动的 `issue_fragment_jobs`：等待掩码含信号槽时 `cs_defer` 在这里断言失败，程序退出。录完之后逐条解包片元流，核对四项：片元流里没有一条延迟操作等自己的信号槽；五个分支的结束片元作业都等全部迭代槽去掉自己的信号槽（当前槽与其余迭代槽都在掩码里）；每个分支在结束片元作业之前先只等下一个槽；同一分支里其后等迭代槽的同步对象自增用同一个掩码。真实输入：假 kmod 回 8 个记分板槽，与开发板实测的 Mali-G610 相同，迭代槽掩码 `0xf8`。

## 2. 开发板测试

### 2.1 工具与命令

| 工具 | 命令 | 看什么 |
|---|---|---|
| kmtsmoke | `kmtsmoke-arm64.exe -Fault` | CS 写未映射的 VA：MMU 故障、杀组、`DMA_PAGE_FAULTED`、fence 带错退役 |
| kmtsmoke | `kmtsmoke-arm64.exe -Fault -GroupState` | 故障后立刻读 `GROUP_GET_STATE`，应含 `FATAL_FAULT` |
| galsmoke | `galsmoke.exe -Mode fault` | 经 D3D 用户态驱动把 RT 的地址改成未映射的 2^46，经过同一条内核路径 |
| kmtsmoke | 故障后跑正常链 | 设备仍可用，后续提交正常完成 |

### 2.2 判据

- 时间序上出现 `E mmu:`、`E vm: unhandled page fault`、`W sched: group … FATAL_FAULT`。
- `E vm: unhandled page fault in AS<n>` 之后依次有 `I vm: AS<n> -> UNMAPPED done (page fault)` 与 `I vm: AS<n> disable: flush caches (GPU_CMD …) done (page fault)`，两行的 AS 号与页错误行相同，都在 `FATAL_FAULT` 行之前；没有 `vm: AS<n> -> UNMAPPED FAILED` 行。
- `FATAL_FAULT` 行里的 fence 与 `pagefault: page fault … queued` 行的 fence 相同；该 fence 以 `0xC000000D` 退役，`pagefault: DMA_PAGE_FAULTED fence …` 行出现在它之前全部提交的 `retire: DMA_COMPLETED` 之后。
- 两个上下文并行时（上下文 A 提交长任务、B 随后提交必然页错误的流）：B 的 `pagefault: DMA_PAGE_FAULTED … fence F` 出现在 A 的 `retire: DMA_COMPLETED fence E` 之后，没有 `below the last reported` 行，A 的结果正确。
- 没有 `pagefault: DMA_PAGE_FAULTED … not reported: no faulting job in flight` 行，说明找到了肇事包。
- `PageTableLevel` 与异常码对得上：`0xC0` 对应 3，`0xC3` 对应 0。
- `sched counts` 的 `pagefault` 从 0 变 1，`tdr_flushed` 不变；日志没有 `tdr:` 行。
- `-Fault -GroupState` 回 `state=0x2(FATAL_FAULT) fatal_queues=0x1`；不带 `hContext` 时回 `EINVAL`。
- galsmoke 回 `RESULT PASS fault_observed`，随后 `-Mode clear` 仍 PASS。
- 用户态看到设备丢失（fence 为 `UINT64_MAX`），设备本身仍能开设备、跑 Escape。

### 2.3 页错误归属行与命令流转储

复现用 `glbench.exe -s fill`（Zink，缺省模式），每次运行取一段内核日志。判据：

- 每次有页错误的运行，在 `E vm: unhandled page fault` 之后有一行 `W vm: fault va <va> in vm <id>: …`。出错地址不属于任何分配时，这一行写 `no mapping change covers it …` 与 `never unmapped since the vm was created …` 或 `not unmapped in the last …`（写法见 [reference.md §2.1](reference.md#2.1%20归属行的取值)）。
- 每次设备启动的前 4 次 `CS_FATAL` 各有一组 `pfdump #<n>` 行，以 `pfdump #<n> done:` 结束；`stream` 一段的地址与同一 fence 推入行的 `stream <va>+<size>` 相同（例如 `1e4060000+2416`）。
- 第 5 次 `CS_FATAL` 起只有一行 `I sched: CS_FATAL … command stream not dumped: only the first 4 …`（之后每 64 次一行）。
- 杀组、`FATAL_FAULT`、`DMA_PAGE_FAULTED` 的行与次序与没有诊断时相同；`glbench -s fill -r 3` 的结果不变。
- 没有新的蓝屏、复位或 `E` 级行（页错误本身的 `mmu:`、`vm:` 行除外）。
- 每组 `pfdump #<n>` 里，上下文目标有两行（`subqueue context` 与 `+40`），其后是 `user syncobjs` 两行（三个序号一行与 `+40` 一行），再有 `chain ts …` 与 `chain ts_done …` 各一行，再是 `line` 行。读法：`ts` 的 head 与 tail 都是 0x1e3fe0b78、`ts_done` 的 head 是 0x1e3fe0000 且 tail 是 0x1e3fe0b78（地址以同组 `MOVE48` 目标为准），说明进入流时两条链都是空的；任一 `head` 不是本次提交的节点，说明有上一次提交留下的链头。
- 每组 `pfdump #<n>` 的 `done` 之前，有同组另外两条子队列各一行 `peer cs<k>`（报 `CS_FATAL` 的是 `CS 2` 时是 `peer cs0` 与 `peer cs1`）；有覆盖作业的那一条之后是平铺器上下文一段：`cs1 fbd … tiler_ctx <va>`、`cs<k> tiler ctx <va> (…): polygon_list …`、`tiler ctx <va> +40`、`heap desc`、四行 `polygon list <va> -80/-40/+0/+40`、`polygon list <va> scan …, <c> in the current chunk <块>, …` 与 `polygon list <va> source (…): fault va <va>; …`，或写明读不到的原因；`source` 行的 `fault va` 与同一次 `E vm: unhandled page fault` 行的地址相同。格式与读法见 [reference.md §2.2](reference.md#2.2%20命令流转储（`pfdump`）)。
- 开关 `PfScan` 关时（缺省），每次设备启动的前 4 次页错误各有一组 `pfheap #<n>` 行：每个堆一行 `heap <h> ctx`、每块一行 `heap <h> chunk <i> seq <s> at <va> (vm <v>): next <va> size <k> KiB; hdr …`，以 `pfheap #<n> done (vm <v> fault va <va>)` 结束，`vm` 与出错地址和同一次的 `E vm: unhandled page fault` 行相同；第 5 次起只有一行 `I pfheap: only the first 4 …`。
- 另以 `PfPreRead = 1` 运行同一复现：有一行 `I pfdump pre-read: on`；出错的运行里 `line` 行之后有同样多的 `pre` 行（或一行说明快照不是这一次的）。判读见 [reference.md §2.3](reference.md#2.3%20提交前快照)。两种模式的复现率分别记录。
- 现场扫描（`PfScan = 1`）的处置次序由切片 `pfscan-kmt` 判（见"判据汇总"）：`kmtsmoke -Fault` 确定地触发一次用户 AS 页错误，`pfscan #1 cs` 在页错误行之前，`pfscan #1 done` 在归属行 `vm: fault va` 之后、`FATAL_FAULT` 之前，且与页错误行同 vm、同一出错地址。这是 `driver/group.c` 的 `RkgSchedHandleMmuFaults` 的次序：`RkgVmPfScanClaim` → `RkgGroupPfSceneLog` → `RkgVmFaultsTake` → `RkgVmFaultDiag` → 杀组。

### 2.4 Zink 片元作业读多边形列表的页错误

用途：判别[排障表](troubleshooting.md)里这一页错误的候选原因。负载与前几轮相同：`glbench -s fill`（离屏），注册表 `PfScan = 1`、`PfFirst = 256`，每个模式改完开关后重启 GPU 设备，全部模式在同一次开机里交替分两段运行，每模式 40 次。

| 模式 | 开关 | 用途 |
|---|---|---|
| D | 全部删除（缺省） | 新缺省的读数 |
| P | `FlushIdMode = 1` | 每个作业序言都无条件刷新，复现率最高的条件；各子队列的序言随缺省（`JobFlushCleanMask` 缺省 0x50002：CS 1 不失效其它缓存，CS 0 与 CS 2 失效其它缓存前等 CS 1）。第 1～12 条的 P 读数取自改缺省之前的驱动包，当时与 O 相同。切片 `zink-fill` 与 `zink-fill-qclean` 的后一段 |
| O | `FlushIdMode = 1`、`JobFlushCleanMask = 0`（切片 `zink-fill-qclean` 的前一段；`zink-fill-snap`、`zink-fill-delay`、`zink-fill-vtsys` 三片也另设这一项） | 各子队列的序言都清理并失效（含失效其它缓存）：改缺省之前的 P，作阳性对照 |
| Q | `FlushIdMode = 1`、`JobFlushOp = 3` | 与 P 只差序言不失效其它缓存 |
| T | `FlushIdMode = 1`，`glbench` 的环境变量 `PAN_WDDM_COHERENCY_DIAG=tiling_wait_all` | 与 P 只差 Vulkan 驱动结束分块时等全部迭代记分板槽 |
| F | `FlushIdMode = 1`，`glbench` 的环境变量 `PAN_WDDM_COHERENCY_DIAG=frag_end_wait_all` | 不再改变行为，与 P 相同：片元队列结束作业、释放描述符环与遮挡查询这几处延迟操作缺省就等下一个槽以外的全部迭代记分板槽。名字与解析保留，为的是让旧驱动包的日志仍能归因到同一项 |
| W | `FlushIdMode = 1`，`glbench` 的环境变量 `PAN_WDDM_COHERENCY_DIAG=frag_sync_log` | 与 P 只差片元与顶点分块两条流在队列同步对象数组之后的一行记下两侧的遍号、门限与等完之后读到的序号；复现率应与 P 相当，取的是现场读数 |
| S | `FlushIdMode = 1`，`glbench` 的环境变量 `PAN_WDDM_COHERENCY_DIAG=frag_plist_snap`（切片 `zink-fill-snap`） | 与 P 只差片元流在发出片元作业之前把这一遍的平铺器上下文与分块指针表开头抄进同步对象数组之后的 8 槽环；不是修复判据，取的是出错那一遍在片元作业开始时的内存，判读见第 10 条 |
| L | `FlushIdMode = 1`，`glbench` 的环境变量 `PAN_WDDM_COHERENCY_DIAG=frag_start_delay`（切片 `zink-fill-delay`） | 与 S 在同一处，做两倍于快照的读写往返，只读写同步对象数组那块分配，不读平铺器上下文与分块指针表；与 S 对照，判快照压住页错误靠的是片元作业晚开始，还是读这两段本身。不是修复判据，判读见第 11 条 |
| V | `FlushIdMode = 1`，`glbench` 的环境变量 `PAN_WDDM_COHERENCY_DIAG=vt_sync_system`（切片 `zink-fill-vtsys`） | 与 P 只差顶点与分块流结束分块之后给片元流的那次同步加一用 SYSTEM 作用域（缺省 CSG）；修法实验，判读见第 12 条 |
| A、B | `FlushIdMode = 1`、`JobFlushCleanMask = 5` 或 `2`（`zink-fill-qclean` 改缺省之前的两段，已撤） | A 让顶点与分块、计算两条队列的序言只清理，B 只让片元队列只清理；当时的掩码不看同一次提交有没有别的流。读数见第 13 条 |

判据（数值的来由：同一负载的 `FlushIdMode = 1` 在两个驱动包上合计 60 次出现 17 次，开发板实测；Fisher 精确检验双侧，0/40 对 6/40 为 0.026，0/40 对 5/40 为 0.055）：

1. Q 为 0/40、P 不少于 6/40：失效其它缓存是触发条件（候选一）。
2. T 为 0/40、P 不少于 6/40：片元作业等分块的那条提前路径是触发条件（候选二）。T 的进程日志里须有"预编译内核发到顶点与分块命令流"的那一行，没有这一行说明负载没有经过这条路径，T 的结果不能归因。
3. P 不多于 1/40：与 17/60 相比 Fisher 双侧不大于 0.001，说明经 `GPU_CMD` 的清缓存不再失效其它缓存之后，触发条件已经去掉；此时 Q、T 与 P 不能判别，记录 D 的读数。
4. P 不少于 6/40、Q 与 T 都不少于 3/40：两个候选都不成立，转查片元队列等分块的同步点在出错时的取值。
5. 候选三（上一遍的片元作业还在读多边形列表、它用的堆块已被下一遍的分块器重写）还没有判定。此前 F 为 0/40、P 为 15/40 的那一次不能归因：F 的等待掩码含要置信号的下一个槽，片元作业没有执行（[design.md §13](design.md#13.%20片元作业结束的等待) "等待掩码去掉下一个槽"一条）。现在缺省就等下一个槽以外的全部迭代槽，`frag_end_wait_all` 不再改变行为，F 与 P 相同；候选三按现在 P 的读数与此前只等当前槽时 P 的 15/40 对照判，检验与第 3 条相同，取单侧（单侧 p 用脚本按超几何分布算出）：P 不多于 2/40（0/40、1/40、2/40 的 p 依次为 0.000006、0.00006、0.00033）判为成立，修法与依据见 design.md §13；P 不少于 3/40（p 不小于 0.0013）判为这一做法没有去掉触发条件，按第 6、7 条接着查。
6. W 的现场（候选四）：取出错那一次的 `pfdump #<n>`，读同一组转储的 `user syncobjs <va> +40:` 一行（读法见 [reference.md §2.2](reference.md#2.2%20命令流转储（`pfdump`）)）。这一行归队列共用，不论报 `CS_FATAL` 的是哪一条子队列都读得到；进程日志里 `frag_sync_log` 那一行带 `(syncobjs +0x40)`，说明 Vulkan 驱动写的是这一行。比较的是括号里的 `<t> with tiling`（片元流通过等待的、有分块的遍数）与 `vt passes`（顶点与分块流进入结束分块的遍数）：两个数都从建队列起累计，不按提交清零，数的是同一类遍；只清屏、没有分块的渲染通道两边都不计（它只加 `fragment pass`），不需要再找偏移。
   - 成立：出错那一次 `with tiling` 大于 `vt passes`，且 `wait point` 小于 `vt seqno`（这一次等待确实通过了）。片元流通过的有分块的等待比顶点与分块流进入的结束分块还多，说明它等的不是本遍的分块信号，门限用的进度号偏低。
   - 不成立：出错那一次 `with tiling` 不大于 `vt passes`：片元流每一次通过等待时，本遍的结束分块都已开始发出，这一条不支持。`vt passes` 数的是发出，不是完成：结束分块之后的同步对象自增要等记分板，门限只偏低不到一遍时看不出来，这时 `vt seqno − wait point` 只作记录（1 表示正好等到最近一次自增）。
   - `user syncobjs <va> +40: not mapped`，或 `fragment pass` 为 0（开关没有生效，进程日志里没有带 `(syncobjs +0x40)` 的那一行）时按判不出处理。
   - `user syncobjs` 行的顶点与分块序号不能当作分块的遍数：屏障也给它加一。
   - W 的复现率与 P 相差 6/40 以上时，说明诊断记录本身改变了时序，它的读数不能用。
7. W 不支持、Q 也不成立（F 不再改变行为，不能用）：转查堆接近用满时 `TILER_OOM` 的回复与块头链的维护。已按 kbase、panthor 与上游 PanVK 逐项对照（结论见 [design.md §14](design.md#14.%20分块堆与%20TILER_OOM%20回复的对照)）：回复的块地址编码、回 0 块的条件与游标的用法和两份参考相同；与 kbase 不同的三处（初始链的方向与首块、已应答与不合理游标的处理、heap context 的共享属性）改为照 kbase，其中共享属性留注册表开关 `HeapCtxShare` 作对照，判读见第 9 条。止血办法"初始块数由 2 改为 8"（`heap_chunks8`，每台设备的堆多占 12 MiB）不作为修法：缺省的初始 2 块也要不出错。
8. 其余情况（例如 P 在 2～5 之间）：判不出，各模式再运行 40 次后合并判读。
9. 修复后的判据与共享属性的判别：上板切片 `zink-fill`（`HeapCtxShare` 缺省 0，heap context 不共享，照 kbase）与 `zink-fill-ctx-is`（`HeapCtxShare = 1`，内部共享，照 panthor）各在同一次开机里先跑缺省设置 40 次（D）、再跑 `FlushIdMode = 1` 40 次（P）。每段数内核日志里的页错误行（`E mmu`、`E vm`、`CS_FATAL`、`DMA_PAGE_FAULTED`）与 `requester 6 (plr)`、`E vm: unhandled page fault`；切片判 PASS 即两段都是 page fault lines in 0 of 40、80 次都以 0 退出。门槛同第 1、2 条：P 不少于 6/40 算复现，0/40 对 6/40 的 Fisher 双侧 p = 0.026。两片运行的是驱动包里的 `glbench.exe`（板上 `{probe}\glbench.exe`，ARM64 在包根）：判据文件从这两片推出探针名单 `glbench`，生成驱动包时名单里的程序随包放进包根，没有编出时出包停下（见[驱动包目录](../../../install/package/build/README.md#驱动包目录)）。`glbench` 那一步没有 `usage: ` 行、`fill-d.txt` 末行是 `ZFILL done runs=1 ok=0`（`zink-fill`）或 `ZFILL done runs=40 ok=0`（`zink-fill-ctx-is`）时，先看包根有没有 `glbench.exe`，这一次的读数不计入判读。`zink-fill` 的每段在第一次非 0 退出后即停止（末行 `ZFILL done runs=<n> ok=<n-1>`），只判修好与否，不给复现率；判读表里 `zink-fill` 的 P 取最近一次 40 次全跑的读数（开发板实测：缺省 8/40、P 15/40），`zink-fill-ctx-is` 每段仍跑满 40 次。

   | `zink-fill` 的 P | `zink-fill-ctx-is` 的 P | 判读 | 处理 |
   |---|---|---|---|
   | 0/40 | 不少于 6/40 | heap context 的共享属性是触发条件：内部共享时 FINISH_FRAGMENT 退回的空闲链与分块器取块的读写不一致，同一块被交出两次，片元作业读到被下一遍重写的多边形列表 [推断] | 删去开关与内部共享一支，结论与读数写进 [design.md §14](design.md#14.%20分块堆与%20TILER_OOM%20回复的对照) |
   | 0/40 | 0/40 | 共享属性不是触发条件；照 kbase 改的初始链与 `TILER_OOM` 处理（或同一驱动包里的其它改动）去掉了触发条件，两者在这一组读数上分不开 | 删去开关，保留 kbase 的缺省；D 只记读数 |
   | 不少于 6/40 | 不少于 6/40 | [design.md §14](design.md#14.%20分块堆与%20TILER_OOM%20回复的对照) 对照出的三处都不是触发条件 | 转查 Vulkan 驱动的 `FINISH_FRAGMENT`：退回的块范围（分块描述符的 `completed_top`/`completed_bottom`）与它等的记分板槽；打开 `PfScan` 取出错时的块头与 heap context |
   | 不少于 6/40 | 0/40 | 与推断相反：不共享反而触发 | 缺省改回内部共享，按第 8 条再各跑 40 次确认 |
   | 其余（1～5/40） | — | 判不出 | 两片各再跑 40 次后合并判读 |

   判读表只看 P：D 仍是切片 PASS 的条件（`zink-fill` 两段都要 0 of 40），但不用于判别哪一种解释成立（理由同下一段）。`zink-fill` 的启动行须有 `start device: HeapCtxShare 0 (`，`zink-fill-ctx-is` 须有 `HeapCtxShare 1`；内核日志里的 `heap: vm <n> pool created: … (128 x 64 B, non-shareable)` 或 `inner shareable` 说明这一次的 heap context 按哪种属性映射。

10. S 的现场（分块指针表在片元作业开始时是什么）：切片 `zink-fill-snap` 在第一次非 0 退出后即停止。进程日志（`fill-s.txt`）须有一行 `panvk: coherency diag frag_plist_snap:`，没有说明开关没有生效，读数不计。取内核日志（`fill-s-klog.txt`）里第一组 `pfdump #<n>`，按 [reference.md §2.2](reference.md#2.2%20命令流转储（`pfdump`）) 读三处：
   - 同一组的 `cs1 tiler ctx <va> (fbd …)` 行（出错的片元作业用的上下文）与 `cs1 polygon list <pl> +0`、`+40` 两行（出错时的表）；
   - `plist snap for tiler ctx <va>: slot <k> seq <q> state <st>` 行，`<va>` 同上；
   - 该槽的 `plist snap slot <k>: … now: ctx …, table …` 行与随后的 `… table <pl> +0 at fragment start:`、`+40 at fragment start:` 两行（与此刻不同时另有 `… now:` 两行）。

   | 快照的表（片元作业开始时） | 出错时的表 | 判读 |
   |---|---|---|
   | 别的遍的 16 字节记录（同 30.0.1207.1212 包的现场：每条第二个字 `3f00010463…`、`3c00010463…` 一类） | 与快照相同（`table … 0 word(s) differ`） | 片元作业开始时表就已是旧内容：分块器没有写到这一遍的表，或写到了别处。转查分块器写表的地址（`Polygon List` 与 `completed_top`/`completed_bottom` 的块是否一致）与本遍取块的路径 |
   | 别的遍的记录 | 指向本遍块的指针（低 48 位落在 `completed_top`、`completed_bottom` 或当前块里） | 分块器在片元作业开始之后才写到：等分块完成的同步点放早了（片元作业等到的不是分块写完） |
   | 指向本遍块的指针，或 0 | 别的遍的记录 | 片元作业开始之后表被改写：转查谁在这一遍片元作业结束之前重用了这块内存（下一遍的分块器、`FINISH_FRAGMENT` 退回的块） |

   - 该槽的 `ctx … word(s) differ` 不为 0：看 `+0 now` 两行里 `completed_top`/`completed_bottom`（字 5、6）与 `+40` 一行第 5 个字（`Private state`）是否变了。变了说明这份上下文在快照之后又被用过（下一遍，或分块器在片元作业开始之后还在写），表的对照要与之一起看。
   - 找不到槽（`no slot`）、槽的 `state` 是 `writing`、`skipped` 或 `no list`，或 `plist snap … off`：这一次判不出，写明原因；`skipped` 时记下 `polygon_list` 的高 32 位。
   - S 跑满 40 次都没有出错时（`ZFILL done runs=40 ok=40`）：快照可能改变了时序，这一次判不出，只记读数；P 的最近读数是 15/40。按第 11 条用 L 对照。
11. L 与 S 的对照（快照压住页错误靠的是什么）：切片 `zink-fill-delay` 只跑 L 一段，在第一次非 0 退出后即停止。
   - 进程日志（`fill-s.txt`）须有一行 `panvk: coherency diag frag_start_delay:`，没有说明开关没有生效，读数不计。
   - L 跑满 40 次都没有出错（`ZFILL done runs=40 ok=40`）：起作用的是片元作业晚开始。片元作业开始时看不到分块器的写。转查等分块完成的同步点，对应第 10 条表的第二行。
   - 第 1～10 次出错（末行 `ZFILL done runs=<n> ok=<n-1>`，n 不大于 10）：L 与 P 相当。P 按 15/40 算，前 10 次都不出错的概率约 0.009。起作用的是经命令流读平铺器上下文与分块指针表本身 [推断]：这次读可能把两段带进了某一级缓存，也可能读的往返改变了它们的可见性。转查这两段的缓存属性，以及分块器写回之后的刷新。
   - 第 11～39 次出错：空转压住了一部分，这一次判不出，再跑一次合并判读。
12. V 的修法实验（第 11 条判为片元作业晚开始之后）：切片 `zink-fill-vtsys` 只跑 V 一段，在第一次非 0 退出后即停止。
   - 进程日志（`fill-s.txt`）须有一行 `panvk: coherency diag vt_sync_system:`，没有说明开关没有生效，读数不计。
   - V 跑满 40 次都没有出错：片元流等到信号时，片元作业看不到这一遍的分块结果；SYSTEM 作用域的同步在加一之前把它写出去。把这一作用域改为缺省，再按第 9 条用 `zink-fill` 判 D、P 两段。
   - 第 1～10 次出错：作用域不是原因（P 按 15/40 算，前 10 次都不出错的概率约 0.009），转查片元作业读多边形列表时的缓存（例如上一遍留下的、同一块内存的旧行）。
   - 第 11～39 次出错：判不出，再跑一次合并判读。
13. 按子队列改序言（第 12 条判为作用域不是原因之后）。改缺省之前的三轮读数（同一负载、`FlushIdMode = 1`，开发板实测）：A 合计 4/120，B 合计 0/120；同一次开机的 P（当时即 O）14/40，0/40 对 14/40 的 Fisher 双侧约 4e-5。任一侧的序言只清理都压住，B 更低，据此把 B 做成缺省（片元子队列只清理）。另加"同一次提交另有非空流"条件的一版在 30.0.1208.7 上读数 O 12/40、P 14/40，条件让缺省失效，已撤。现在切片 `zink-fill-qclean` 跑 O、P 两段，各跑满 40 次，不在第一次出错时停止；出错次数取 `fill-o.txt`、`fill-p.txt` 里 `exit` 不为 0 的行数，与内核日志里 `requester 6 (plr)` 的行数对照。下面的门限以同一次开机的 O 不少于 6/40 为前提；O 也不多于 1/40 时这个包复现不了，P 的读数不计。
   - 内核日志须有 `start device: JobFlushCleanMask 0x0 (default 0x50002;`（O 段）与 `start device: JobFlushCleanMask 0x50002 (default;`（P 段与收尾）；缺了说明开关没有生效或没有删净，读数不计。
   - P 不多于 1/40：缺省压住了这个页错误。修复的判据仍是切片 `zink-fill`（D、P 两段都是 page fault lines in 0 of 40）。
   - P 不少于 6/40（Fisher 双侧 0.026 起，同上）：先核对启动行确是 `JobFlushCleanMask 0x50002 (default;`；是的话片元队列不失效其它缓存加 CS 0/CS 2 等片元已不足以压住，回到 L2 失效本身。
   - 缺省改过两次：掩码选中的子队列原先只清理（`0x011`），后改为清理并失效 L2 与 LSC、只不失效其它缓存（`0x033`），原因是只清理时片元流会读到 L2 里 CPU 改写之前的命令流（D3D12 视频 10 位转换 12/80 出错，见[环的设计](../../scheduling/rings/design.md)）；随后缺省从 `0x2` 升为 `0x50002`（高位位 16 与位 18 让 CS 0 与 CS 2 在按 `0x233` 失效其它缓存前先等此前入队的 CS 1 片元作业完成），消除 `0x2` 下偶发的 Zink 填充读回为 0 与 PLR 读页错误。改之前的 P 读数是旧缺省时的读数。
   - 2～5 次：判不出，再跑一次合并判读。

D 只记读数：真实复现率 2.5% 时 40 次全不出现的概率为 0.36，0/40 不能证明已消除。

每次出错的运行另外核对：`mmu:` 行的请求者、`vm: fault va` 行、三个队列 `pfscan #<n> cs<k>:` 行的 `extract`（落在哪个作业的哪一条指令），以及距同一 fence 推入行的时间。

### 2.5 增量渲染页错误的探针开关

用途：保留在代码里的诊断开关，缺省关，只供上板取证。现象是 D3D12DynamicIndexing 每帧把分块堆用满、靠增量渲染画完，偶发 `requester 6 (plr)` 读页错误。两个开关都在服务键 `Parameters` 下，`REG_DWORD`，设备启动时读一次；缺省 0（关），非 0 按 1 打开；改后重启 GPU 设备生效。缺省关时不改变行为（`PushTrace` 只多一次调用）：

| 键 | 取值与缺省 | 开后的作用 |
|---|---|---|
| `PfHeapAll` | `REG_DWORD`，缺省 0（关）；非 0 按 1 | 页错误的堆行每个堆写到 64 块（关时每堆 16 块；各行格式不变，超出时提示行里的 at most 上限随开关变）；命令流转储（`pfdump`）对每个解出的 Polygon List 另写其所在块头尾各 256 字节；带硬件队列且队列数不少于 6 的组（D3D12，以及硬件调度下的 Vulkan）按 CS 3 顶点与分块、CS 4 片元认角色（关时仍 CS 0/1，不读 CS 4）。只供上板取证/诊断，其余路径不变 |
| `PushTrace` | `REG_DWORD`，缺省 0（关）；非 0 按 1 | 每个写进环的作业记一条推入记录（环满覆盖最旧）；页错误时写出推入记录；`vm: unhandled page fault` 行尾加 GPU 时间戳（与 `tiler_oom_diag` 是同一个计数器）。缺省关时不记不写，只多一次调用 |

开后多出的行（除 vm fault 行是 E 级外都是 W 级；开关缺省关时这些行都不写）：

- 启动行：`PfHeapAll` 与 `PushTrace` 任一为 1 时写一行 `start device: PfHeapAll <0|1> PushTrace <0|1> (page fault diagnostics: …)`；两个都是 0 时不写，缺省的启动日志不变。
- 堆行：`pfheap #<n> heap <h> chunk <k> seq <s> at <va> (vm <v>): next <va> size <KiB> KiB; hdr <8 个字>`，`PfHeapAll` 开时每个堆至多 64 行（关时 16 行），超出的写一行 `… more chunk(s) not shown`。现场扫描（`PfScan` 非 0）写同形的 `pfscan #<n> heap …` 行。
- 块头尾（`PfHeapAll` 开）：`pfdump #<n> cs<k> polygon list <pl> chunk <块地址> head +<偏移>: <8 个字>` 与 `… tail +<偏移>: …`，头尾各 4 行；地址不在任何块里时写一行 `pfdump #<n> cs<k> polygon list <pl>: not in a tiler heap chunk of vm <v>`。
- 带硬件队列且队列数不少于 6 的组的转储角色（`PfHeapAll` 开，D3D12 与硬件调度下的 Vulkan）：CS 3 按顶点与分块读寄存器，CS 4 按片元先读帧缓冲描述符；CS 5 与建组时的 CS 0/1/2 不认。关时仍按 CS 0/1，不读 CS 4。行里写的仍是真实的 CS 号。
- 推入记录（`PushTrace` 开；环满覆盖最旧）：先写头行 `pushtrace #<n>: <m> push(es) of this GPU before the fault (vm <v> fault va <va>; gpu timestamp <ticks>)`，再从旧到新每条一行 `pushtrace #<n> <k>/<m>: t <100ns> gpu_ts <ticks> group <g> cs <c> fence <f> seqno <s> preamble 0x<233|033|011>|none flush_id 0x<x> wait_frag <0|1> hwq <0|1>`。头行的时间戳取自取快照的时刻。普通提交在提交线程上就地推入，快照里可能有页错误之后的推入，先后按 `gpu_ts` 与 vm fault 行的时间戳比。
- vm fault 行（`PushTrace` 开）：`vm: unhandled page fault …` 行尾追加 `; gpu timestamp <十进制>`；关时行格式逐字节不变。它与推入记录、Vulkan 驱动 `tiler_oom_diag` 环的时间戳（`X-ISS-VK-CMD-GFX-T560 oomdiag` 各行，读法见 [docs/vulkan/commands/graphics/testing.md](../../../vulkan/commands/graphics/testing.md)）是同一个计数器。

次数：推入记录与块头尾每次设备启动至多写 `PfFirst` 组（`PfFirst` 为 0 时取内建上限 4），堆行另受 2.3 节的 `pfheap` 次数限制。需要多写时把 `PfFirst` 调大，最大 1024。

设置：开关都在服务键 `Parameters` 下（`REG_DWORD`），写值后需重启 GPU 设备生效。手工设过时，用完删掉 `PfHeapAll` 与 `PushTrace` 两个值，再重启 GPU 设备。

## 3. 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-10 | 0.0.1010.2233 | `-Fault` 全链走通：fence 648 带错退役，设备可用 |
| 2026-10-11 | 0.0.1011.203 | `-Fault -GroupState` 回 `FATAL_FAULT`，`fatal_queues 0x1` |
| 2026-10-11 | 0.0.1011.1223 | execute 的权限故障走同一链：exception `0xcb`、`PageTableLevel` 0（硬件级 3）、fatal_queues `0x7` |
| 2026-10-12 | 0.0.1012.1510 | galsmoke 注入故障：exception `0xc0`、`PageTableLevel` 3（硬件级 0）、fence 878 带错退役，后续 clear PASS |
| 2026-10-21 | 0.0.1021.1139 | 回归中的用户 AS 页错误：杀组、上报、fence 带错退役 |
| 2026-11-06 | 0.0.1105.2337 | 一致性测试"先等待后发信号"272 条以 4 个进程并行跑完：没有蓝屏，完成编号倒退的 `0x119` 没有再出现；页错误的组被杀（`DMA_PAGE_FAULTED` 296 行）。这组 0 条通过，原因是用户态的 GPU 信号被系统拒绝，不在本路径 |
| 2026-11-06 | 30.0.1106.1358 | 未通过：打开硬件调度，`kmtsmoke -Fault -GroupState`。页错误发生，组被杀（`FATAL_FAULT`，`fatal_queues 0x3`），但归属没有取到作业（`progress fence 0`、`(FENCE_INVALID)`），驱动按设计不发通知，系统没有收到页错误。程序等到的栅栏是 1，判 `fault_unconfirmed`。关闭硬件调度时同一测试通过 |
| 2026-11-07 | 30.0.1107.353 | 打开硬件调度：`kmtsmoke -Fault -GroupState` 退出码 0、`RESULT PASS`；`HWQUEUE_PAGE_FAULTED` 带 `progress fence 1` 与不为 0 的运行时队列，没有 `not reported`；`state=0x2(FATAL_FAULT)`、`fatal_queues=0x3`；没有蓝屏，桌面时钟在走，系统事件 4101、141 为 0 |
| 2026-11-30 | 30.0.1130.1214 | `glbench -s fill` 每模式 20 次、同一次开机：提交时取刷新号 0/20，每作业无条件刷新（`FlushIdMode = 1`）8/20 |
| 2026-11-30 | 30.0.1130.1412 | 同一负载每模式 40 次、同一次开机：缺省 1/40，`FlushIdMode = 1` 9/40（与缺省相比 Fisher 双侧 0.0143），只清理不失效（`JobFlushOp = 2`）0/40，`JobFlushStress = 4` 2/40，`FlushIdMode = 1` 加初始 4 块、5 块的堆 3/40、4/40。19 次现场的请求者都是 `plr` 读，出错的都是片元作业，命中用户分配与分块堆的行都是 0，`hits 0`。归属与现场扫描在板上走通 |
| 2026-12-04 | 30.0.1204.157 | 同一负载每模式 40 次、同一次开机：`OLD`（即 P）15/40、`C`（`JobFlushOp = 2`）1/40、`F`（等全部迭代槽）0/40、`W` 8/40。F 对 OLD 单侧 Fisher 精确检验 p 0.0000，差 −0.375、95% 区间 [−0.530, −0.216]。F 的读数不能归因：F 的等待掩码含要置信号的下一个槽，片元作业没有执行，候选三未判定（§2.4 第 5 条）。F 的进程日志有 `wddm: coherency diag: frag_end_wait_all` 一行，只说明开关已生效；W 的转储里 `fragment pass` 都是 0，按第 6 条判不出。做法见 [design.md §13](design.md#13.%20片元作业结束的等待) |
| 2026-12-04 | 30.0.1204.1722 | 片元作业结束的三处延迟操作改等下一个槽以外的全部迭代槽之后，P（`FlushIdMode = 1`）40 次、同一次开机：5/40 出现 `E vm: unhandled page fault`（requester 6，plr 读；出错地址 `10460400000` 1 次、`10463000000` 3 次、`7498047f80` 1 次；命中用户分配与分块器堆块都是 0）。与只等当前槽时的 15/40 相比，单侧超几何 p 0.0094，不到 §2.4 第 5 条的门槛：候选三不成立，复现率下降但触发条件没有去掉，接着按第 6、7 条查 |
| 2026-12-04 | 30.0.1204.1722 | W（`FlushIdMode = 1` 加 `frag_sync_log`）40 次、同一次开机：6/40（与同一包 P 的 5/40 相差 1 次，读数可用）；六组 `pfdump` 的 `target … +100` 一行都是 `fragment pass 0, wait point 0, vt seqno 0`，候选四没有结论。这一格不能用：六组转储都是报 `CS_FATAL` 的计算子队列 `CS 2`，读的是计算子队列上下文（`1fffda500`）的 `+0x100`，而 Vulkan 驱动只写顶点与分块、片元两条子队列的上下文；同一组的 `user syncobjs 1fffda000` 一行有数（第一组顶点与分块 40、片元 46、计算 46），说明转储读到了队列的内存。现在两边都改为同步对象数组之后的 `+40` 一行，重采时按 §2.4 第 6 条判读 |
| 2026-12-05 | 30.0.1205.1712 | 未运行：切片 `zink-fill` 与 `zink-fill-ctx-is` 的 `glbench` 一步报找不到 `glbench.exe`，两片各两段都是 `ZFILL done runs=40 ok=0`，§2.4 第 9 条没有读数。原因在生成驱动包一侧：探针名单 `PROBES=d3d12probe,glbench` 里的 `glbench` 编出了 ARM64 与 x64 版，但只有固定的几个探针进包，`glbench.exe` 没有放进包根。现在名单里的程序都按 `{probe}` 的布局进包，缺产物时出包停下 |
| 2026-12-08 | 30.0.1208.30 | 通过：切片 `zink-fill` 的 D、P 两段都是 `ZFILL done runs=40 ok=40`，没有页错误行；启动行的 `JobFlushCleanMask` 是当时的缺省 `0x2`。`zink-fill-qclean` 同包通过 |
| 2026-12-10 | 30.26.1210.2221 | 未通过：同一切片 D 段第 3 次 `glbench` 退出 1（`ZFILL done runs=3 ok=2`），是填充读回为 0，内核一侧没有页错误。`0x2` 下这类读回为 0 多轮合计 10/940、5/300、1/300，原因是顶点与分块子队列序言的其它缓存失效与上一遍在途的片元作业重叠（[环的设计](../../scheduling/rings/design.md)缺省掩码一节） |
| 2026-12-11 | 30.26.1211.1555 | 通过：缺省掩码改为 `0x50002`（顶点与分块、计算两条子队列失效其它缓存之前先等片元子队列）之后，同一切片 D、P 两段都是 `ZFILL done runs=40 ok=40`，启动行为 `JobFlushCleanMask 0x50002 (default; …)` |

## 4. 未覆盖项

- 软件调度下 `FENCE_INVALID` 分支没在板上出现。
- AS0 页错误没在板上触发。
- 同一轮多个用户 AS 同时故障没在板上出现。
- 引擎判死或 TDR 进行中到达的用户 AS 页错误不处理；这条门没有单独用例。AS0 的一支（判死之后仍关掉屏蔽位）由主机用例 `as0-fault-masks-mmu-irq` 覆盖；同一批 AS0 与用户 AS 一起出错时复位原因的先后由 `mmu-fault-as0-reason-first` 覆盖。
- 硬件调度下 `HWQUEUE_PAGE_FAULTED` 已在板上上报。系统收到之后没有发起复位，适配器之后仍能打开、建设备；更长时间的行为没有观察。
- 硬件调度下 `-Fault` 的判定用肇事组的 `GROUP_GET_STATE`（`FATAL_FAULT` 且 `fatal_queues` 非 0），板上通过。
- 来源解码与现场扫描（`PfScan`）已在 `glbench -s fill` 上走通（见验证记录）。主机单测 `test/sched/test_pfs.c` 覆盖解码（四个实测状态字得核 0、2、16、18 与请求者 6）、值匹配的边界（出错地址 ±0x80）与哨兵的编码解码。
- 提交前快照没有板上判据；快照表被别的队列挤出、硬件队列提交没有快照两种情况没有单独用例。归属行、命令流转储与时间戳链的板上判据见“判据汇总”，节点邻近的行只记录。

## 判据汇总

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/vm.c` `gpu-win:driver/vmfault.h` `gpu-win:driver/group.c` `gpu-win:driver/submit.c` `gpu-win:driver/heap.c` `gpu-win:driver/pfscene_calc.c` `gpu-win:driver/pfscene.h` | `—` |
| `sched` | L2 | `pwsh -NoProfile -File test\run-sched.ps1` | `^RESULT: PASS$` |
| `kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched,test_kmd_mem` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `pfdump-kmt` | 切片 | `KMD-RCV-PF:pfdump-kmt` | `—` |
| `pfdump-vkgfx` | 切片 | `KMD-RCV-PF:pfdump-vkgfx` | `—` |
| `pfscan-kmt` | 切片 | `KMD-RCV-PF:pfscan-kmt` | `—` |

- `sched` 跑归属行与命令流转储的纯函数（`test/sched/test_pfs.c`），`kshim` 跑 AS0 屏蔽位、处置次序的三条用例（`mmu-fault-as0-reason-first`、`sched-mmu-fault-kills-group`、`sched-mmu-fault-pfscan-order`）、`test_kmd_mem` 的 `vm-as-suspend-resume` 与平铺器上下文一段的写行（第 1 节）。
- `pfscan-kmt` 是第 2.3 节末条：开关 `PfScan = 1` 由运行器设置并重启 GPU 设备、切片结束时删掉并重启，`kmtsmoke -Fault` 确定地触发一次用户 AS 页错误。判据覆盖启动行 `start device: PfScan 1, PfFirst 0`、`fault` 一步自己的 `RESULT PASS mode=fault`、子队列现场 `W pfscan #1 cs` 早于页错误行、`W pfscan #1 done` 与页错误行同 vm 同地址且晚于归属行 `W vm: fault va`、早于 `FATAL_FAULT`，页错误之外的 `E` 级行、没有超时恢复，以及出错之后设备仍可用。`hits` 与子队列现场的原文只记录。
- `pfdump-kmt` 是第 2.3 节的确定性一种：先重启一次 GPU 设备，让本片的转储是这次启动的第 1 组；判据覆盖页错误行、同一地址同一 VM 的 `vm: fault va` 归属行与两者的先后、`CS_FATAL`、`pfdump #1` 的组行与 `done` 行、`FATAL_FAULT`、页错误之外的 `E` 级行、没有超时恢复，以及出错之后设备仍可用（`RESULT PASS`）。`kmtsmoke` 的流不是 PanVK 录的、没有子队列上下文，`chain`、`pfheap` 与转储首行只记录；开发板读数就是这一行的原文：30.26.1212.1450 上的 `KMD-RCV-PF:pfdump-kmt.chain` 记的是 `W pfdump #1 chain: no subqueue context (no MOVE48 r90 in the init stream)`。
- PanVK 录的流里的时间戳链与子队列上下文原来由切片 `pfdump-zink` 判，现在没有板上切片：那一片的前提是 `glbench -s fill` 在 40 次里自然复现一次片元页错误，而 30.26.1212.1425 的整轮因蓝屏作废、.1450 上模式 O 是 `ZFILL done runs=40 ok=40`，两次都没取到一组转储；此前同一负载的复现率是缺省 8/40、模式 O 15/40，现在已是 0/40，这个前提随时不成立。确定能触发的办法只有 `kmtsmoke -Fault` 写的未映射地址那一类，它录的流不是 PanVK 的；GL 一侧（`glbench`、PanVK）没有把某条命令改成读未映射地址的注入接口，驱动侧也只有启动失败的 `StartFailAt` 与引擎的 `FAULT_INJECT`（不是页错误），没有既确定触发又保留子队列上下文的办法。因此删去那一片，不把偶发复现留作前提。子队列上下文与两条时间戳链的读法仍写在第 2.3 节与 [reference.md §2.2](reference.md#2.2%20命令流转储（`pfdump`）)，解析它们的主机单测是 `sched` 一组（`RkgPfsCtxChains`、`RkgPfsChainWalk` 等），平铺器上下文的写行由 kshim 用例 `pfdump-tiler-ctx` 覆盖；现在缺的只是这些读数的板上实测。这一条现在由 `pfdump-vkgfx` 以注入的方式补上（见上一条），不再依赖自然复现。
- `pfdump-vkgfx` 是同一节的另一种，触发是注入而不是自然复现：探针 `vkgfx --pf` 在六项测试与 noattach 各项之后按测试 3 的管线再画一次，顶点取自一块只给这一笔用的缓冲，录完命令、提交之前把它销毁并释放内存，顶点作业取到的地址在本进程的 VM 里已没有映射，MMU 报页错误（原来按绑定偏移 `0x40000000` 注入：带断言编的 Vulkan 运行时在 `vkCmdBindVertexBuffers` 里断言 `offset <= buffer->size`（`vk_buffer.h`）退出，包 30.26.1214.613 上 `exit 10`、一笔也没提交）；命令缓冲由 PanVK 录，所以出错那一笔作业的转储带子队列上下文与时间戳链。判据取注入行 `-- pf inject: draw test 3…`、页错误行 `E vm: unhandled page fault in AS<n> (vm <n>) at va <地址>: `、同一地址的归属行 `W vm: fault va <地址> in vm <n>: ` 与两者的先后、`W sched: CS_FATAL group <g> CSG <s> CS <c>: exception 0x…`、`W pfdump #1: group …` 与 `W pfdump #1 done: <n> line(s)`、`FATAL_FAULT`、页错误之外没有 `E` 级行、没有 `tdr: ResetFromTimeout`，以及注入之后设备仍可用（紧接着一次不带 `--pf` 的 `vkgfx` 打 `RESULT pass=<n> fail=0 exit=0`）。转储的 `pfheap` 与首行只记录。时间戳链按第 2.3 节与 reference.md §2.2 的读法判三条自洽的读数：两条链各一行（`chain ts` 与 `chain ts_done`，各恰好一行）；非空链的第一个节点就是这一行的 `head`（`driver/submit.c` 的 `RkgPfdChainLog` 只在 `head` 为 0 时写 ` empty`，否则从 `head` 起顺链，两个地址都按 `%llx` 写，所以判据用反向引用比对同一行里的两个地址）；有节点就有 `line` 行（§2.2 的 `line` 行按节点写）。两条链都为空（两个 `head` 都是 0）时这三条判 SKIP，这一次没有节点可读。节点里的 `next`、`reports`、`avail` 与链尾的五种结尾（` end`、`empty`、`loop back to …`、`…{not mapped}`、`more from …`）随负载而变，仍只记录。注入能不能让顶点作业读到未映射地址取决于释放内存时那段 GPU 地址是否随即解除映射、提交之前没有被别的分配占用；这一点只有开发板能确认：主机上跑 `vkgfx --pf` 只会走到 `PF wait:` 就退出 0，判不出注入是否生效，所以本片在主机侧不判；板上若只有注入行 `-- pf inject:` 而没有页错误行 `E vm: unhandled page fault`，按本片判据算失败而不是只记录，因为它说明这次注入没打中，后面那组转储也就没有可判的对象。
