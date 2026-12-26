# 硬件队列提交与进度栅栏的测试

本文件写本模块的单元测试、开发板测试与验证记录。

## 单元测试

内核与主机单测编同一份 `driver/hwq_calc.c`；环空间的单测另编 `driver/jobseq.c`，用它的 `JsRingWrite` 测跨环尾的写入，用 `JsRingSpace` 复现改动前软件调度的判定作对照。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| KMD-HWS-SUB、KMD-HWS-SUB、KMD-HWS-SUB、H51 | 提交入参判定（不带入参 `Flags` 的写法 `RkgHwqSubmitPlan`）、入队路由、乱序完成的写值顺序；页错误归属（含"连续推入两笔、表头已退役、后一笔出错"，报出的是出错那一笔的进度值）与看门狗超时；写栅栏记录，以及比较交换循环在系统于读与交换之间写入更大、相等、更小的值时的结果；无组队列的提交与栅栏写地址 | `pwsh -NoProfile -File test\run-core.ps1` |
| H51（GDI 记录与写栅栏分路） | `RkgHwqGdiRecordPlan` 的执行、长度不足、Size 不符、无操作四档（记录长度取 `sizeof(RKG_DISP_BLT_REC)` = 336）；`RkgHwqFenceRoute` 的三种提交类型（0、1、2）、有组队列的 `RENDERGDI` 与 `PRESENTBLT`（走 GPU 写值）、越界值 3 与 0xffffffff | `pwsh -NoProfile -File test\run-core.ps1` |
| `KMD-HWS-SUB-STAGE submit check` | 提交核对 `RkgHwqSubmitCheck`：内核写的呈现记录按入参的 Present 一类的位放行；入参 `Flags` 的各个具名位逐位单独输入；用户态提交只收私有数据 `Flags` 0；呈现记录的流在参数块之后（参数块在前的布局、加长了写值指令）时放行并给出执行范围，流不 64 字节对齐、在 DMA 缓冲之前、长度 0、末尾不是 DMA 末尾时拒绝；用户态提交的流仍须与 DMA 入参一致；私有数据短于头加一个队列项、队列数、`LatestFlush`、版本、魔数与进度栅栏不合格时拒绝；返回给系统的状态 `RkgHwqSubmitReturn`（失败一律 `STATUS_INVALID_PARAMETER`） | `pwsh -NoProfile -File test\run-sched.ps1` |
| `KMD-HWS-SUB-KFEN grouped queue fence` | 有组队列上 GPU 写栅栏的判定 `RkgHwqFenceGpuPlan`：开发板实测的呈现记录头放行；私有数据余量不够、头不是呈现记录（`'DBLT'`、`Flags` 0 或带空流同步位、版本 2、两个队列项）、流长度 0 或不是 8 的倍数、流不对齐或在 DMA 之前、加长越过 32 位、栅栏地址 0 或不对齐或越过 48 位时拒绝，DMA 余量 88 回 DMA 不够、正好 96 放行；`JsFenceStore` 的 12 条指令逐条核编码（WAIT 掩码、刷新号、`FLUSH_CACHE2` 字段、地址、64 位值分两条 `MOV32`、`STORE_MULTIPLE` 只写 8 字节），不出现 `SYNC_SET64`；不合格地址不写指令 | `pwsh -NoProfile -File test\run-sched.ps1` |
| `KMD-HWS-SUB-STAGE ring space` | 写环前的环空间判定 `RkgHwqRingPlan`：连续推入 32、33、64 个作业时每一步写环还是排队、写环后到上限的次数；取出点在作业中间时整段作业算占用；取出点前进后排队的作业按序写入；跨环尾的写入位置；作业起点的换算 `RkgHwqRingJobStart`；64 KiB 环；不合格的输入（含插入点不是作业长度的倍数） | `pwsh -NoProfile -File test\run-sched.ps1` |
| `KMD-HWS-SUB-STAGE ring job start` | 开发板排队行的插入点与取出点逐行回放：按作业起点算 4096 的各行，上一次写入现判不写；按作业起点算 3968 的各行，判不能再写一个作业，写到这个状态的那一次放行；`[0xF80, 0x1000)` 在取出点为 0、0x8、0x78 时都不写 | 同上 |
| `KMD-HWS-SUB-KFEN fence registry` | 写栅栏记录的登记表 `RkgHwqFenceSlotPut`、`RkgHwqFenceSlotClaim`：驱动生成的记录与登记一致时按登记的地址与值写，再来一次按重放不写；伪造的记录（同一序号换 CPU 地址、值或 GPU 地址，没有登记的序号，同槽的另一个序号，另一个设备）一律拒绝，且不改动登记；同槽登记覆盖未执行的旧登记时回报，旧记录随后被拒；序号回绕；不合格输入；写值规则与进度栅栏同一份 | `pwsh -NoProfile -File test\run-sched.ps1` |
| `KMD-HWS-SUB-SYS gdi record registry` | `'DBLT'` 记录的登记表 `RkgHwqGdiSealPut`、`RkgHwqGdiSealClaim`：驱动生成的记录与登记相同时执行一次，再来一次拒绝；伪造的记录（改目的 VA、`hKmdProcess`、矩形坐标或最后 4 个字节，另一个设备）一律拒绝，且不改动登记；连续登记 65 条不执行时只覆盖最旧的一条并回报，被覆盖的那条随后被拒；不合格输入 | `pwsh -NoProfile -File test\run-sched.ps1` |
| `test_kmd_disp` 的 `host-gdi-rec-register` | 显示侧经宿主窄头 `driver/host_gdi.h` 的 `RkgGpuGdiRecRegister` 登记 `'DBLT'` 记录，与 `RkgHwqGdiRecRegister` 进同一张表：登记一条之后认领一次得到、再认领得不到；再登记一条，改一个字节的拷贝认领不到、原记录认领得到 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_disp` |
| `test_kmd_dispext` 的 `dispext-pblt-cs-regs` | 呈现 GPU 拷贝路线经 `RkgGpuCsParamRegs`（`driver/host_gdi.h`，实现在 `driver/hwq.c`）取队列的参数寄存器：寄存器 96、非保留 3、scoreboard 4 时拒绝（`STATUS_INVALID_PARAMETER`、`REGS` 一格加 1、DMA 不写不前移、写一行 `disp.pblt: reject queue cs registers`）；非保留 4 时按指令字核两条 MOV 的寄存器号 92、94 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_dispext` |
| `KMD-SCH-RING-PUSH ring space` | 软件调度的作业经同一个判定：空环、半环、跨环尾时与改动前（`JsRingSpace` 剩余不小于作业长度就写）逐值相同；逐值扫描中，按作业起点的占用不大于"环长 − 2 个作业"时，与改动前两条路径的判定都相同，不同之处都是现判排队；现判放行的每一处，按作业起点与按 64 字节缓存行的起点算都小于环长 | 同上 |
| `KMD-HWS-SUB-STAGE job timeout kill report and cancel class` | 作业超时杀组的上报判定 `RkgHwqJobTimeoutPlan`：硬件调度开、组带硬件上下文、不带标记 → 标记并报 `GPU_ENGINE_TIMEOUT`；已带标记 → 不再报；组没有硬件上下文 → 按现有规则不报、写一行原因；硬件调度关 → 按现有规则。作废路径的分类 `RkgHwqCancelClass`：组带标记 → 等系统作废一类；不带 → 现行一类 | `pwsh -NoProfile -File test\run-sched.ps1` |
| `KMD-HWS-SUB-FENCE reset victim fence hold` | 复位核心收尾受害组时的进度栅栏（来源 `RESET`）：`RkgHwqHoldArmPlan` 的两档（记进受害表、有上下文句柄）与判定次序；开发板实测的六笔作业全部暂扣、栅栏留在 4、4、7，三格的值、作业数、暂扣时的栅栏值与错误码；作废成功三格丢弃、驱动不写；作废失败、没有调回调、没有作废结果三种都补写 6、6、9，原因分开；队列已拆不写；暂扣中作业正常完成、队列号已拆照写；乱序退役取大值与它的写地址；同一队列号换了队列对象另记一格；表满时新队列照写、已有队列仍并入；按组取格 | `pwsh -NoProfile -File test\run-sched.ps1` |
| `test_kmd_sched` 的 `hwsch-reset-hold-invalidated`、`hwsch-reset-hold-invalidate-failed`、`hwsch-reset-hold-no-result` | 与驱动其余源文件整份链接的状态机：组不带暂扣标记时 `RkgHwqHoldJob` 不暂扣；替复位核心置标记、交开发板实测的六笔带错作业，栅栏不动、不上报；再调 `RkgDxgkResetHwEngine`（核心没有可终止的组，组带"待作废"标记补进受害表）：作废成功时三格丢弃，栅栏仍是 4、4、7，不上报；作废失败时补写 6、6、9、报三次 `MONITORED_FENCE_SIGNALED`，DDI 回 `STATUS_UNSUCCESSFUL`；组没有作废结果时补写，DDI 回成功 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` |
| `KMD-HWS-SUB-FENCE killed group fence hold` | 驱动杀组之后的进度栅栏（来源 `KILL`、`WAITCTX`）：开发板实测的组 4111（栅栏 4、4、7，带错退役的作业 5、6，5、6，8、9，错误码 0xc00000b5）六笔全部暂扣，栅栏留在 4、4、7，不是改动前写出的 5、5、8；杀组之后 cs 3 的提交（值 7）并进 cs 3 的格；作废之前拆 cs 3 时按组号、队列号与队列对象取出这一格（`RkgHwqHoldTakeQueue`；对象不符、组号 0、空指针取不到）补写到 7，其余两格不动；没有作废结果而组仍带待作废标记时留下（`kept`），作废成功丢弃、作废失败或没调回调补写、队列已拆不写；三个来源、`kept` 与新增原因的日志名 | `pwsh -NoProfile -File test\run-sched.ps1` |
| `test_kmd_sched` 的 `hwsch-kill-hold-invalidated`、`hwsch-kill-hold-queue-destroyed`、`hwsch-kill-hold-adapter-reset` | 与驱动其余源文件整份链接的状态机，输入取开发板实测：组 4111 在 CSG 4、硬件上下文 FFFF888F3A4FEEB0，cs 3/4/5 的六笔提交（DMA 1fb3f0000+152、1fb3d0000+312，1fb3e0000+112、1fb3c0000+272，1fff41c00+736、1fff42400+1064，进度值 5、6，5、6，8、9）经 `RkgHwqSubmitToQueue` 与 `RkgHwqDrainSubmitLocked` 进组、挪到在飞链，栅栏 4、4、7；`RkgGroupKillLocked(G, RKG_KILL_JOB_TIMEOUT)` 之后栅栏不动、锁内不上报、六笔暂扣、没有 `after the job failed` 行，放锁后恰好一次 `GPU_ENGINE_TIMEOUT`、没有 `MONITORED_FENCE_SIGNALED`。之后三种次序：杀组之后 cs 3 又到一笔（值 7）也暂扣，`RkgDxgkResetHwEngine` 作废成功，三格（7、6、9）丢弃、驱动一笔不写；作废之前 `RkgGroupRemoveHwQueue` 拆 cs 3，cs 3 补写到 6、报一次完成，作废之后 cs 4、cs 5 丢弃；作废之前整卡复位（`RkgHwqHoldAbandonAll`），三格丢弃、不写。每个用例结束时暂扣表为空。去掉杀组的暂扣时第一条核对失败，日志与开发板相同（`5 written (was 4) after the job failed (0xc00000b5); MONITORED_FENCE_SIGNALED reported`） | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` |
| `KMD-HWS-SUB-FENCE reports in the engine reset window` | 复位窗口的上报判定 `RkgHwqWinOpen`、`RkgHwqWinPlan`、`RkgHwqWinResume`：窗口外照常报；窗口里 `MONITORED_FENCE_SIGNALED`、`DMA_COMPLETED`、`DMA_PAGE_FAULTED`、`DMA_PREEMPTED`、`NATIVE_FENCE_SIGNALED` 压住，最大完成号按 32 位回绕比较、进度值取最大值不回退；`GPU_ENGINE_TIMEOUT`（16）丢弃；`SUSPEND_CONTEXT_COMPLETED`（17）与 `HWQUEUE_PAGE_FAULTED`（12）压住，原因取 `RKG_HWQ_WIN_R_SYS_GATED`，压住数各加 1，同一窗口的第二笔页错误只计数；`SCHEDULING_LOG_INTERRUPT`（15）与类型 0、21（SDK 之外）照常报，原因 `RKG_HWQ_WIN_R_NOT_GATED`；另一节点不受影响；Resume 时有压住的补报（带出压住的挂起完成与硬件队列页错误各 1 笔）、没有的不补报、窗口没开的不补报；补报之后窗口关闭 | `pwsh -NoProfile -File test\run-sched.ps1` |

`KMD-HWS-SUB-STAGE submit check` 的输入：

- 开发板实测（硬件调度打开，`d3d11probe -window 600 1` 的第一次 Present）：入参 `Flags.Value` 0x2，私有数据 336 字节，魔数 `0x534B4752`，版本 1，`Flags` 0x2，`QueueCount` 1，`StreamAddr` `0x800000011000`，`StreamSize` 32，`LatestFlush` 0，DMA `0x800000011000`+32，进度栅栏 CPU 地址 `0xFFFFC1057E810180`、号 1。判放行，按内核写的呈现记录收；同一份私有数据按入参 `Flags.Value` 0 判时拒绝。
- 开发板实测的用户态提交：DMA `0x183000`+464、入参 `Flags.Value` 0、`LatestFlush` 0、进度栅栏号 3；私有数据长度日志里没有，按 56 字节设想。判放行。
- SDK 枚举：`DXGK_SUBMITCOMMANDFLAGS` 的九个具名位与保留位 bit31 各单独输入一次，只有 `Present`、`RedirectedPresent`、`Flip`、`FlipWithNoWait` 放行呈现记录。
- 返回状态：开发板实测的内部状态 `0xC000000D` 原样返回；设想值 `STATUS_INSUFFICIENT_RESOURCES`、`STATUS_DEVICE_REMOVED`、`STATUS_NOT_IMPLEMENTED`、`STATUS_PENDING` 都换成 `STATUS_INVALID_PARAMETER`，成功回 0。
- 设想值：私有数据 55、16、56 字节；流地址偏 64 字节而 DMA 长度 32；流在 DMA 开头、DMA 长度 96 而记录的流长度 32；参数块在前的布局：DMA 96 流 +64 长 32、DMA 192 流 +64 长 128（加长了 96 字节）、六个子矩形 DMA 672 流 +384 长 288 放行，DMA 672 流长 192（追加了指令却没加长记录）、流 +32、流在 DMA 之前、长度 0 拒绝，用户态提交偏移 64 的流拒绝；队列数 2；`LatestFlush` 的 bit24；版本 2；`'DBLT'` 头；`RKG_SUB_F_EMPTY_SYNC`、两位同置、0x8000；进度栅栏号 0 与不对齐的地址；入参或输出为空。

`KMD-HWS-SUB-KFEN grouped queue fence` 的输入：

- 开发板实测：呈现记录头（私有数据 336 字节、`'SKGR'` 版本 1、`Flags` 0x2、1 个队列）、DMA 地址 `0x800000011000` 与 DMA 缓冲 65536 字节、CSIF（寄存器 96、非保留 4、scoreboard 8 → 寄存器 92、94，等待掩码 0xFF）、栅栏目标值 4294968092。
- 设想值：流放在 DMA + 64、长 32；栅栏 GPU 地址 `0x1C0008`（`SignalMonitoredFence` 在有组队列上还没有板上取值）；值 `UINT64_MAX`（设备复位时系统写的饱和值）。

`KMD-HWS-SUB-KFEN fence registry` 的输入：

- `SignalMonitoredFence` 还没有板上取值。CPU 地址取开发板实测的监视栅栏内核映射 `0xFFFFC1057E810180`（上文 `submit check` 第一条的进度栅栏地址）。
- 伪造的 CPU 地址取 `0xFFFFF78000000000`；序号 7、8、9、263、265、`0xFFFFFFFF`、0，值 5、3、4、10、11 与全 1 是设想值。

`KMD-HWS-SUB-SYS gdi record registry` 的输入：

- 开发板实测的 Present 取值：info 布局（1）、源 VA `0x109e9000` 在段 1、目的 VA `0x10200000` 在段 2、记录大小 `0x150`。
- 设想值：1920×1080、行距 7680、一个 640×480 的目的矩形、`hKmdProcess` `0xFFFF808FC0003000`；伪造时目的 VA 换成 `0x40000000`、`hKmdProcess` 换成 `0xFFFF808FC0004000`、矩形下边换成 `0x7FFFFFFF`、最后 4 个字节换成 1。

`KMD-HWS-SUB-STAGE ring space` 的输入：

- 开发板实测：环长 4096 字节，每个作业 128 字节；取出点为 0 时第 32 个作业的位置是 `[0xF80, 0x1000)`；已完成 1 个作业时第 33 个作业在 `[0x1000, 0x1080)`，已完成 5 个作业时第 37 个作业在 `[0x1200, 0x1280)`。三种现场在开发板上都报 `CS_FATAL` 0x40，`RkgHwqRingPlan` 对这三个作业都判排队。取出点为 0、插入点到 0xF80（31 个作业）时开发板上不报异常，`RkgHwqRingPlan` 对第 31 个作业判写环。
- 开发板实测的作业内取出点：`0x8`、`0x28`、`0x30`、`0x48`（第 1 个作业）与 `0x88`（第 2 个作业）。取出点停在其中任一处时，下一个作业都按整段占用判定。
- 设想值：取出点停在作业边界（128 × 已完成数）、`SYNC_ADD64` 之后的 0x58、作业末尾的 0x78 与 0xF8；CS 每轮执行 3 个作业时 64 个作业全部按序写入，按作业起点的占用始终小于环长；插入点 0x1F80 的作业落在环尾、下一个作业从环头写起；只按 64 字节对齐的插入点 0xFC0 把一个作业分写在环尾与环头，同一个插入点判定不写环；64 KiB 环上同时最多 511 个作业；作业长度 0xC0（不是 2 的幂）时的作业起点换算。

`KMD-HWS-SUB-STAGE ring job start` 的输入（开发板实测，内核日志排队行原样）：

- 按作业起点算 4096、该组随后报 `CS_FATAL` 0x40 的 11 行：插入点与取出点为 `0x1080`/`0xA8`（2 行）、`0x1400`/`0x428`、`0x1380`/`0x3A8`、`0x1000`/`0x28`、`0x1000`/`0x8`、`0x1F80`/`0xF88`、`0x1080`/`0x88`（2 行）、`0x1000`/`0x30`、`0x1600`/`0x630`。
- 按作业起点算 4096 而该组没有出错的 1 行：`0x1000`/`0x48`。本判定同样不写，比开发板需要的更严。
- 按作业起点算 3968、之后没有出错的 7 行：`0xF80`/`0`（6 行）、`0x1F80`/`0x1000`。
- `[0xF80, 0x1000)`：开发板上有两组写了这一段后出错、计数器为 0，取出点在第 1 个作业中间；单测取 0、0x8（开发板实测的作业内位置）与 0x78（设想值）。

`KMD-SCH-RING-PUSH ring space` 的输入是设想值：开发板上软件调度一直没有积到"环长 − 2 个作业"以上。逐值扫描取插入点 0～0x3000、按 128 字节步进，取出点在"插入点 − 环长"到插入点之间、按 8 字节（取出点的粒度）步进。

`KMD-HWS-SUB-STAGE job timeout kill report and cancel class` 的输入：

- 开发板实测（`HwSch` = 2，`d3d11probe -window 600 1 -winhang 60`）：组 4185 带硬件上下文、被作业超时杀掉（`sched: job timeout: group 4185 CSG 3 queue 1 … killing the group`），此后 75 秒里没有 `tdr:`、没有 `ResetHwEngine`、应用拿到的设备移除原因一直是 `S_OK`，约 3480 笔后续提交被当场写栅栏丢弃。上报判定的输入取 `HwSchActive` 1、`HasHwContext` 1（组带硬件上下文）、`AlreadyPending` 0。作废分类取实测的那一笔：`progress fence 128`、`group can accept 0`、`queue alive 1`，组带标记（`PendingInvalidate` 1）→ 等系统作废一类。
- 设想值：`AlreadyPending` 1（已标记未作废）；组没有硬件上下文（`HasHwContext` 0，旧式或只簿记的上下文）；硬件调度关（`HwSchActive` 0）；同一笔不带标记（`PendingInvalidate` 0，改动前的现场）→ 现行一类；组还能收活（`GroupCanAccept` 1，路由回 `PENDING`，到不了分类）与队列号也拆了（`QueueAlive` 0）的组合。

`KMD-HWS-SUB-FENCE reset victim fence hold` 的输入：

- 开发板实测（`HwSch` = 2，`d3d12probe -hang` 的 a1）：复位核心终止组 4106（CSG 2，culprit，in-flight 6，硬件上下文 `FFFFCB898B058FB0`），作业以 `0xc00000b5` 带错退役。三条队列：cs 3 栅栏 `FFFFF70BA38A00C0`、cs 4 栅栏 `FFFFF70BA38A0140`、cs 5 栅栏 `FFFFF70BA38A01C0`，复位前栅栏 4、4、7，系统已交 6、6、9，各两笔作业 5、6，5、6，8、9；之后作废成功。暂扣表的队列键取栅栏现场表里的队列地址 `FFFFCB898C3AB490`、`FFFFCB898C3A9F00`、`FFFFCB898C3AA2C0`。
- 设想值：作废失败、没有调回调、没有作废结果；队列已拆；不在受害表里、没有上下文句柄；乱序退役 6、5；表满（64 格）；组号 0、写地址 0、表为空指针。

`KMD-HWS-SUB-FENCE reports in the engine reset window` 的输入：

- 开发板实测（硬件调度打开，引擎超时注入）：`ResetHwEngine` 返回成功之后、`ResumeHwEngine` 之前，节点 0 报 `MONITORED_FENCE_SIGNALED`，进度值 4294970220（上一笔 4294970219，该系统上下文分页队列已提交的最大值 4294970221），系统以 `0x119` 子类型 `0x10` 终止。期望：压住；Resume 进入时补报一次，进度值 4294970220。同一窗口里再来 4294970221 与乱序的 4294970219 时，补报的值取 4294970221。
- 设想值：`DMA_COMPLETED` 0xFFFFFFF0、0xFFFFFFF8 与 `DMA_PAGE_FAULTED` 3（跨 32 位回绕）、`DMA_PREEMPTED` 77、视频节点 1 的 `DMA_COMPLETED` 12。`DXGK_INTERRUPT_TYPE` 没有"未定"一类的取值，另输入 0 与 SDK 之外的 21。

## 开发板测试

1. 打开硬件调度：把 `HwSch` 设为 2，重启 GPU 设备，`wddm27caps` 报 `HwSchEnabled=1`。
2. 运行 `kmtsmoke -Contexts 8 -Submits <N> -Timeout 20000`，N 取 16、32、64。

   结果：三次都是 `RESULT PASS`，`fences_ok=8 data_ok=8`。内核日志没有 `CS_FATAL`、`after the job failed` 与 `dropped: group can accept`。记下 `stays queued` 行与 `fills the ring to its limit` 行的条数；排队行里"insert - job start"一项应等于 3968（环长 − 1 个作业）。

3. 同样打开硬件调度，运行 `kmtsmoke -Kill 6 -KillDelay 0 -Contexts 8 -Submits 64 -KillSharedCounters -Timeout 20000`。

   结果：退出码 0，`SMOKE-28` 与 `SMOKE-29` 没有 FAIL。内核日志没有落在预留区的 `pagefault:` 行，没有 `reset: CSG ack timeout` 与 `tdr: ResetFromTimeout`。

4. 重启 GPU 设备回到软件调度，运行 `kmtsmoke -Contexts 8 -Submits 64` 与 `kmtsmoke -LongMs 3000`。

   结果：前者 `RESULT PASS`，后者 `SMOKE-41 PASS`。内核日志没有 `CS_FATAL`；出现 `sched: fence … stays queued` 行时记下条数。

5. 打开硬件调度，运行 `kmtsmoke -LongMs 3000` 与 `kmtsmoke -FatalPreempt`。两个模式建上下文与缺省链相同：带 `HwQueueSupported`，每个上下文建一条硬件队列；包提交经 `SubmitCommandToHwQueue`（进度值等于栅栏值，命令流执行完成后驱动把它写到该队列的进度栅栏），等待与完成判定读这条进度栅栏。软件调度下两项仍走 `SubmitCommand` 与 `SignalSynchronizationObjectFromGpu`，等待读监视栅栏。

   结果：`-LongMs 3000` 回 `RESULT PASS mode=longpreempt`；`-FatalPreempt` 没有 `fatal_blocker_submit`、`fatal_submit` 的 `nt=0xC000000D` 行，`fatal_ddi` 的 `preempt` 计数增加（`preempt=+0` 表示这次运行没有收到抢占请求，两种结果都以内核日志为准）。提交被拒时 `FAIL` 行带 `path=`（hwqueue / software）与 `api=`（所用提交接口名），用于核对拒的是哪条提交链。

6. 打开硬件调度，在会话 1 运行 `d3d11probe -window 600 1`（ARM64）。窗口 256×256，深灰底上一个三角形，颜色慢变，不闪烁。

   结果：`RESULT pass=7 fail=0 exit=0`。内核日志有 `disp.pblt: copy`、`Present #… (blt/fill gpu copy)` 与 `hwq: submit to hw queue … kernel present record (RKG_SUB_F_PRESENT_BLT, private 336 bytes) queued on the app queue` 行；`hwq: submit to hw queue …: … -> STATUS_INVALID_PARAMETER` 行为 0。
   有 `hwq: kernel fence on grouped hw queue … appended` 行时，同一笔提交的排队行 `stream <地址>+<长度>` 的长度比 `disp.pblt: copy … bytes <n>` 大 96，地址等于 `copy` 行的 `stream`；没有 `signal monitored fence on grouped hw queue` 的 `W` 行，没有 `ResetHwEngine` 与 TDR。窗口持续 600 秒画面不停。

出现 `CS_FATAL` 0x40 时，找该组出错前最后一行 `stays queued` 或 `fills the ring to its limit`，核对其中的插入点、取出点与"insert - job start"。

7. 打开硬件调度（`HwSch` = 2），重启后会话 1 运行 `d3d11probe -window 600 1 -winhang 60`（前提：[显示位块呈现](../../../display/present/blt-present/testing.md) 开发板测试的第 10 条已通过——硬件调度下窗口的位块呈现能出图）。

   结果：`win_hang result:` 只认 `outcome=removed`（`GetDeviceRemovedReason` 回 `DXGI_ERROR_DEVICE_HUNG`、`DXGI_ERROR_DEVICE_RESET` 或 `DXGI_ERROR_DEVICE_REMOVED`），`recover_ms` ≤ 10000；`outcome=continued` 或 `stopped` 判 FAIL，前者说明挂起没被判出来——WDDM 超时恢复规定肇事进程的设备被移除，设备留着就是这条恢复链没送到系统。内核日志在 `sched: job timeout: group … killing the group` 之后有 `hwq: GPU_ENGINE_TIMEOUT (node 0 engine 0): job timeout` 一行，随后 `hwq: reset hw engine node 0: … <n> group(s) killed by the job timeout wait …` 与 `… <n> hw context(s) invalidated`；作废窗口里到达的提交写 `dropped: … waits for the OS to invalidate its hw context`（不超过 8 行 `W`），不再有成串的 `progress fence … after the job failed`（不超过 8 行）。没有 `GPU_ENGINE_TIMEOUT` 行或 `after the job failed` 成串时同样未通过。软件调度（`HwSch` = 0）不判这两项：同一挂死约 3 秒执行完、应用不收到设备移除是现行规则。

8. 打开硬件调度（`HwSch` = 2），连续重启三次；之后在同一配置下照引擎超时注入的做法让系统调一次 `ResetHwEngine`（注入方法见[上下文挂起恢复与引擎复位 › 注入故障走引擎级恢复](../suspend-reset/testing.md#注入故障走引擎级恢复不再升级整卡复位)）。

   结果：每次开机后系统事件没有新的 `41`、`1001`，`wddm27caps` 报 `HwSchEnabled=1`。注入那一次内核日志依次有 `hwq: reset hw engine node 0: completion reports of this node are held until ResumeHwEngine`、零或一行 `hwq: node 0 MONITORED_FENCE_SIGNALED value <n> held: …`（同一原因只有第一行），以及 `hwq: resume hw engine node 0: reset window closed: held <n> completion report(s) … replayed: … MONITORED_FENCE_SIGNALED sent`（没有压住时是 `held 0 completion report(s) … nothing to replay`）；之后没有蓝屏，`resume hw engine node 0: … scheduler woken` 行在补报行之后。出现 `0x119` 子类型 `0x10`，或补报行的 `MONITORED_FENCE_SIGNALED` 写 `not sent` 时未通过（`DMA_COMPLETED not sent` 表示补报的号不超前于节点已报出的最后完成值，不算失败）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-09 | 30.0.1109.1258 | 未通过：`-Submits 32` 与 `-Submits 64` 分别有 1 个、2 个上下文计数不足，内核日志 15 行 `CS_FATAL … exception 0x40`，都在第 32 个作业写满 4 KiB 环之后；`-Submits 16` 通过 |
| 2026-11-09 | 30.0.1109.1424 | 未通过：`-Submits 32` 与 `-Submits 64` 各有 3 个上下文计数不足（`fails=4`），内核日志 26 行 `CS_FATAL … exception 0x40`，同上；`-Submits 16` 通过 |
| 2026-11-09 | 30.0.1109.1823 | 未通过（写环判定只要求"插入点 − 取出点严格小于环长"）：`-Submits 16`、`-Submits 32` 通过；`-Submits 64` 为 `RESULT FAIL mode=full fails=5`、`data_ok=4`，内核日志 4 行 `CS_FATAL … exception 0x40`、1 行 `stays queued`；`-Kill 6 …` 退出码 1，16 行 `CS_FATAL`、18 行 `stays queued`。两段日志里有排队行的 11 次出错之前，"插入点 − 取出点所在作业的起点"都等于环长。软件调度的 `-Submits 64` 与 `-LongMs 3000` 通过，`CS_FATAL` 0 行 |
| 2026-11-09 | 30.0.1109.1939 | 通过（写环判定按取出点所在作业的起点算）：`-Submits 16`、`32`、`64` 都 `RESULT PASS`、`fences_ok=8 data_ok=8`，内核日志 `CS_FATAL` 0、`stays queued` 16、`fills the ring to its limit` 17、页错误 0、TDR 0；作业在飞时结束进程退出码 0、`CS_FATAL` 0；软件调度的 `-Submits 64` 与 `-LongMs 3000` 通过 |
| 2026-11-14 | 30.0.1114.1221 | 未通过（Blt 呈现，`HwSch` = 2，`d3d11probe -window 600 1`）：内核 `DdiPresent` 写出第一帧的拷贝记录，私有数据带 `RKG_SUB_F_PRESENT_BLT`；系统把这份 DMA 交给应用的硬件队列，提交核对只收 0 或 56 字节、不带这一位的私有数据，日志 `arg flags 0x2, private 336 bytes … magic 534b4752 version 1 priv flags 2 queues 1 stream 800000011000+32 … -> STATUS_INVALID_PARAMETER: the private data magic, version or flags are wrong`，返回 `STATUS_NOT_IMPLEMENTED`。4 s 后系统判引擎超时（`CollectDbgInfo reason 0x141`），此后约每 3 s 一轮：`ResetEngine node 0: nothing outstanding (fence 0)`、`reset hw engine node 0: 0 group(s) terminated`、`resume hw engine node 0`，15 min 以上没有停；`pnputil /restart-device` 没有完成，设备停在 `Stopped`，重启开发板后恢复 |
| 2026-11-14 | 30.0.1114.2152 | 通过（Blt 呈现，`HwSch` = 2，`d3d11probe -window 600 1`，ARM64，会话 1）：`RESULT pass=7 fail=0 exit=0`；用户态驱动 `Present path blt: … cb=dxgi.SubmitPresentToHwQueue`；内核 `disp.pblt: copy` 10 行、`Present #… (blt/fill gpu copy)` 18 行；硬件队列提交 `submit to hw queue` 7399 行、系统上下文提交 618 行都是 `0 rejected`，拒绝行 0；页错误、`tdr:`、`ResetEngine`、作业超时 0。删掉 `HwSch` 重启设备回到 `Started`，不开硬件调度时同一程序 `pass=7 fail=0`、故障行 0 |
