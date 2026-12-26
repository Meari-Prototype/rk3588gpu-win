# 作业执行与完成的接口

本文件写提交入口的受理条件、启动作业的逐笔寄存器、ISR 与 DPC 的判定表、启动前的状态寄存器清源、计数器与日志行。规则与理由见 [design.md](design.md)。

## 1. 提交入口

`RkgDxgkSubmitCommandVirtual` 在视频上下文上调用 `RkgVidSubmit`。

| 条件 | 返回 |
|---|---|
| 上下文不是视频上下文 | 现有分支，逐字不变 |
| `Flags.Paging` 置位 | `STATUS_INVALID_PARAMETER`，写一行 `W`（视频上下文没有分页记录） |
| 写表副本（解码 3088 或 3096 字节、编码 16408 字节非分页内存）分配失败 | `STATUS_INSUFFICIENT_RESOURCES`，输出一行 `E`（仅首次），作业不入队 |
| `DmaBufferSize` 为 0 且无用户态私有数据（或写表条目数为 0） | `STATUS_SUCCESS`：空提交，入队为"不执行"的作业，按序完成 |
| `DmaBufferSize` 为 0 但写表里有条目 | `STATUS_SUCCESS`：正常执行，输出一行 `W` 说明该情形（单元不读 DMA 缓冲） |
| 私有数据长度不在本单元允许之列（解码仅允许 3088 或 3096 字节，编码仅允许 16408 字节，RGA3 仅允许 3088 字节）、指针为空或不可读 | `STATUS_SUCCESS`：计入原因码 0（`MAGIC`）并在首次出现时输出长度或可读性原因，入队为"不执行"的作业 |
| 校验不通过 | `STATUS_SUCCESS`：按原因码计数并写原因（`validation/reference.md` 第 2 节），入队为"只报完成" |
| 进程没有影子目录（`VidShadPa` = 0） | `STATUS_SUCCESS`：写原因（原因码"没有影子目录"），入队为"只报完成" |
| 其余 | `STATUS_SUCCESS`，入队并（队列空闲时）启动 |

视频上下文的判据是上下文对象的 `Video` 字段，这一支排在分页分支与"普通上下文"分支之前（`driver/ddi.c`）。

- 空提交的判据是两条同时成立：`DmaBufferSize` 为 0 **且** 写表里没有条目（或私有数据读不出来）。只看 DMA 缓冲的大小不够：视频单元不读 DMA 缓冲，一次合法的作业可以带 0 字节命令缓冲和一张有条目的写表，把它当空提交会静默丢掉一帧。
- 两引擎节点（vdec1 在运行时的节点 1）先按上下文分派再入队：有在途作业的上下文进它绑定着的引擎，没有的进两个可用引擎中队列深度较小的一个（相等取主引擎）；作业受理时同时登记进节点的上报表。分派的规则、绑定与登记见 [multicore/design.md](../multicore/design.md)；单引擎节点直接进主引擎。
- 返回 `STATUS_SUCCESS` 的那些拒绝路径为什么不在返回码上体现：系统按提交栅栏号等完成通知，返回错误但不报完成会让该进程的等待永不结束，而报完成必须严格按栅栏号的顺序——做法是把它们排进同一队列，由队列按序报。这与 3D 节点（校验不通过回 `STATUS_NOT_SUPPORTED`、不登记退役表项）相反，理由与取舍见 [design.md](design.md) 的"提交被拒时为什么返回成功"。`Flags.Paging` 置位的拒绝是唯一的例外（回 `STATUS_INVALID_PARAMETER`、不登记完成）：两引擎节点此刻已把作业登记进上报表，摘出并解绑之后再释放。
- 作业入队之后不再访问用户态缓冲：写表在提交入口拷进非分页池里的一份 3088 字节副本。

## 2. 启动作业的寄存器

按顺序执行，不逐笔写日志：前 64 次启动只写"作业开始"与"切换页目录完成"两行，写完之后叫醒落盘线程（`GpuLogPersistAsync`），不同步落盘。作业失败时从写表副本把第二段的全部笔补写一次（第 7 节"失败作业的写表补写"）。寄存器号是单元内的字节偏移；窗口偏移等于 `0x100` 加寄存器号（vdec0 的 function 段从窗口 `0x100` 起）。

启动分两段。第一段是两组的切换页目录（`RkgVidMmuSwitchRun`，步骤表见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"切换页目录"）。开发板作业开始前两组 `STATUS` 是 `0x19`（分页打开），这时每组 4 笔写：

| 序 | 寄存器 | 窗口偏移（组 0、组 1） | 写值 | 说明 |
|---|---|---|---|---|
| 1 | `COMMAND` | `0x708`、`0x748` | 2 | 进入停顿：等 `STATUS` 的 bit2 为 1 |
| 2 | `DTE_ADDR` | `0x700`、`0x740` | 影子目录物理地址的编码 | 第 2 版编码，bit0 为有效位；读回的 `[31:4]` 必须等于写值的 `[31:4]` |
| 3 | `COMMAND` | `0x708`、`0x748` | 4 | 清除整个 TLB，写入即完成 |
| 4 | `COMMAND` | `0x708`、`0x748` | 3 | 退出停顿：等 `STATUS` 的 bit2 为 0 |

任一组失败时第二段一笔都不写，作业按失败完成。第二段由纯函数 `RkgVidJobStep` 按 vdec0 的作业描述 `RkgVidJobVdec0` 生成，代码里没有第二份寄存器号：

| 序 | 寄存器 | 窗口偏移 | 写值 | 说明 |
|---|---|---|---|---|
| 1 | `0x02C` | `0x12C` | `0x01000062` | 中断不屏蔽；时钟门控（bit1）、硬件超时（bit5）、缓冲空状态（bit6）与像素范围检测（bit24）打开，与 MPP、主线相同 |
| 2 | `0x380` | `0x480` | 0 | 清上一个作业留下的状态位：`0x380` 是状态寄存器，没有使能位 |
| 3 | `0x51C`、`0x55C`、`0x59C` | `0x61C`、`0x65C`、`0x69C` | `0x00000013` | cache 尺寸与属性 |
| 4 | `0x510`、`0x550`、`0x590` | `0x610`、`0x650`、`0x690` | 1 | 清 cache |
| 5 | 用户条目 | 各条目的偏移加 `0x100` | 条目里的值 | 按条目数组的顺序，条目数 0～384 |
| 6 | 内存屏障 | — | — | 启动位之前必须写完（`KeMemoryBarrier`） |
| 7 | `0x028` | `0x128` | 1 | 启动位，整个序列的最后一笔 |

- 第二段的笔数 = 8 + 条目数 + 2（屏障与启动位）：空写表 10 笔，384 条上限 394 笔；开发板第一个作业 164 条是 174 笔。"作业开始"一行的 `step(s)` 是这个数，不含第一段。
- 作业的启动时刻（`RKG_VID_JOB.T0`）取在写启动位那一笔之前：完成行的微秒数与每作业软件预算 1.2 s（严格早于 TDR 假设 2 s）都从启动位起算，不含切换页目录的时间。启动位写出去之后作业可能在别的处理器上完成并被释放，因此 `T0` 在写之前记进作业，布置超时计时器用局部的副本。
- 一次启动的耗时：不写逐笔日志时数十微秒（切换页目录的停顿在数微秒内应答，第二段至多 394 笔寄存器写）；最坏是切换页目录的轮询超时，两组合计 180 ms。开发板实测：逐笔写行并同步落盘时每笔约 3 ms，174 笔的一次启动约 550 ms，提交到栅栏约 600 ms，其中解码本身 93 µs。
- 前 64 次启动的"作业开始"一行在切换页目录之前读两组 IOMMU 的 `STATUS`、`INT_RAWSTAT`、`INT_MASK` 与 `DTE_ADDR` 一并写出：上一个作业留下的页错误或停顿状态在这一行就能看到。切换完成之后再写一行，给出两组 `DTE_ADDR` 的读回与 `STATUS`。
- 启动之前做五道判定（`RkgVidJobStartCheck`）：视频在运行且窗口有映射 → 视频没有标为失效 → 不在等复位 → 队首有要执行的作业 → 影子目录地址不为 0。任一条不满足都不写任何寄存器，原因行只写第一次。"标为失效"与"没有在运行"分成两档：两者的处理相同，日志不同（前者是复位或整卡复位失败，后者是没上电或正在下电）。

- 第一段第 2 笔的写值由影子页表给出，编码规则见[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/platform.md)。开发板实测：写 `0x4BF1D401` 读回 `0x4BF1D400`，硬件不保存低 4 位；作业目录 `0x14E8CC000` 的写值是 `0x4E8CC101`，期望读回 `0x4E8CC100`。
- 第二段第 5 步不写内核自管的寄存器：校验已经保证用户条目里没有它们。
- 本节是引擎 0（vdec0）的启动序列。引擎 1（AV1）的第一段是 VSI 的切换目录，第二段的固定笔与寄存器号都不同，见第 10 节。

## 3. ISR 的判定

ISR 在 `DIRQL`，只把读数搬进待处理位。实现在 `driver/video_hw.c`，本模块不改：它不认识作业，也不因为队列里有作业而多读一个寄存器。

| 步 | 动作 |
|---|---|
| 1 | 读 `0x380`（窗口 `0x480`），与待处理位做原子或 |
| 2 | 写 `0x380` ← 0，清掉认领的状态位 |
| 3 | 两组各读 `INT_STATUS`（`0x720`、`0x760`）、`PAGE_FAULT_ADDR`（`0x70C`、`0x74C`）、`STATUS`（`0x704`、`0x744`），按[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/design.md)的顺序清源 |
| 4 | 排 DPC |

`0x380` 的读数非 0 即认领。判定用 bit2（就绪）、错误掩码 bit3、bit4、bit5、bit7 与其中的 bit5（超时）。

## 4. DPC 的判定表

| 状态位的组合 | 判定 | 动作 |
|---|---|---|
| 两组的 `INT_STATUS` 有页错误或总线错 | 页错误 | 按[视频页错误](../../iommu/page-faults/design.md)处理 |
| bit2 置起，bit3、bit4、bit5、bit7 都为 0 | 完成 | 上报 `DMA_COMPLETED`，启动下一个；bit6（缓冲空）与 bit8（cabac 结束）不在错误掩码里，随就绪位置起时仍判完成 |
| 不是完成，bit5（超时）置起 | 硬件超时 | 上报完成，写 `E` 行，复位视频引擎 |
| 其余（错误位置起，或读数非 0 而没有就绪位：只有中断位、bit6、bit8 或 bit9） | 失败 | 同上 |
| 读数为 0 且没有故障位 | 不判定 | 不动队列 |

厂商驱动把 bit4～bit7 当作错误掩码 `0xf0` 并触发复位；本模块把 bit3（总线错）也视为失败，因为它意味着单元读到了错误的数据，bit6 不在错误掩码里。每一个中断都结束作业：主线在中断里只要就绪位置起就完成、否则失败，厂商在中断之后无条件结束作业（依据见 design.md 的 DPC 一节）。开发板实测：正常完成的读数是 `0x00000107`，硬件超时是 `0x00000023`。

判定的优先次序与最终动作（纯函数 `RkgVidJobJudge` 给判定，`driver/vdec.c` 的 `RkgVidJobDpc` 执行）。入口有三条规矩：**先判故障、再判 `0x380`**（只有 IOMMU 报页错误、解码核一位都没置时也判 `FAULT`）；**只在队列里有正在执行的作业时判定**（没作业时读到的位不属于任何作业，不判、不动队列）；**`0x380` 的待处理位由本函数取走并放进 `VidJobTakeVdec0`**，随后的 `RkgVidDpc` 只计这个字段——一份位只判一次、只计一次（只读不取会让另一 CPU 的 DPC 拿上一个作业的位把刚启动的作业判成完成）。

| 判定 | 优先 | DPC 做的事 | 随后由复位工作项做的事（[超时与单引擎复位](../engine-reset/design.md)） |
|---|---|---|---|
| 页错误（`FAULT`） | 1 | 计数、写第一行 `E`、置"等复位"；作业留在队首；排复位（原因 `page fault`） | 清队列时报完成、上报 `DMA_PAGE_FAULTED`、软复位与硬复位、重开两组分页 |
| 无（`NONE`，读数为 0） | 2 | 不动队列 | — |
| 完成（`DONE`，bit2 且错误掩码为 0） | 3 | 报 `DMA_COMPLETED`（节点 1）、出队、启动下一个 | — |
| 硬件超时（`TIMEOUT`，bit5） | 4 | 计数、写 `E`（带两组 IOMMU 的读数）、置"等复位"、报完成，再排复位（原因 `decoder error`） | 软复位与硬复位、重开两组分页、放开队列 |
| 失败（`FAIL`，其余） | 5 | 同上 | 同上 |

- 错误位与硬件超时由 DPC 立即排复位：不排时下一个作业停在"等复位"，节点 1 两秒之后被系统判超时，系统做单引擎复位并把提交它的设备置为出错，那个设备之后每次提交都回 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`（`0xC01E0200`）。开发板实测：不排复位时两帧之后就是这个码，内核日志在系统复位之前有 `ddi: CollectDbgInfo reason 0x141`。
- 先报完成、后排复位：复位工作项清队列时给排在后面的作业补报完成，先排复位可能让后面的栅栏号先于失败的作业报出。

- 位写在 vdec0 的作业描述里（`RKG_VID_JOB_ST_*`），判定名是 `RKG_VID_JOB_*`；三个引擎的判定是同一个纯函数 `RkgVidJobJudge`。
- 判定名进日志：`none`、`done`、`fail`、`timeout`、`page fault`。
- 页错误判过之后，作业被标成"已判故障"：之后到达的任何状态位（包括迟到的就绪位）都不再处理，既不出队也不报完成。复位或清队列之前，节点 1 的后续作业与全部栅栏停在这里。
- 那个每作业 1.2 s 的软件预算不在这里（严格早于 TDR 假设 2 s）：它由超时定时器判定，见[超时与单引擎复位](../engine-reset/design.md)。
- 本节是引擎 0（vdec0）的判定表。引擎 1（AV1）只看 `swreg1`，位与优先次序见第 10 节。

## 5. 启动前的状态位清源

启动第 6 笔写 `0x380` ← 0。`0x380` 是状态寄存器，没有使能位：bit0 是中断、bit1 是中断的原状态、bit2～bit9 是各状态位，中断屏蔽在 `0x02C` 的 bit4。厂商内核与主线只在中断处理里读它、再写 0，启动前都不写非 0 值；MPP 只读这一段 `[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:855-871][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-regs.h:38-42][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1460-1476][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-657]`。

- 写 0 与 ISR 的清源写法相同（第 3 节），也与软复位的第 1、5 步相同；后者已在板上走过，日志为 `D video: reset-soft step 1 vdec0 0x480 <= 0x00000000`（窗口 `0x480` 即单元偏移 `0x380`）。
- 写非 0 的 `0x3FC` 会把 bit2～bit9 直接置起，其中含错误位与超时位，每个作业都会被判失败 `[推断]`。
- 作业完成后没有中断到来时，查 `0x02C` 的中断屏蔽位（bit4）与第 4 节的判定表，不改这一笔的值。

## 6. 计数器

| 计数器 | 位置 | 含义 |
|---|---|---|
| `VidSubmit` | `GPU_VIDEO` | 进入 `RkgVidSubmit` 的提交数 |
| `VidSubmitOk` | `GPU_VIDEO` | 通过校验、要执行的作业数 |
| `VidJobStart` | `GPU_VIDEO` | 启动作业的次数 |
| `VidJobDone` | `GPU_VIDEO` | 上报完成的次数（含"只报完成"的作业） |
| `VidJobFail` | `GPU_VIDEO` | 有错误位、硬件超时、页错误或切换页目录失败的次数 |
| `VidSwFail` | `GPU_VIDEO` | 切换页目录失败、不写启动位的次数（前 16 次写原因行） |
| `VidReject[12]`、`VidRejectShown[12]` | `GPU_VIDEO` | 校验拒绝按原因码的计数与该原因是否已写过一行 |
| `VidEntryMax` | `GPU_VIDEO` | 通过校验的提交里最多的条目数 |
| `VidRefused[6]`、`VidRefusedShown[6]` | `GPU_VIDEO` | 拒绝启动按原因（`RKG_VID_JOB_GO_*`）的计数与是否已写过一行 |
| `VidAllocFail` | `GPU_VIDEO` | 写表副本分配失败的次数 |
| `VidFaultLogged` | `GPU_VIDEO` | "作业遇到 IOMMU 故障"的原因行是否写过 |
| `VidJobPurged` | `GPU_VIDEO` | 下电与进程销毁的清队列丢弃的作业数（累计） |
| `VidPurgeSlow` | `GPU_VIDEO` | 清队列等"启动写完"超过 50 ms 的次数（照样等到写完为止） |
| `VidPurgeOther` | `GPU_VIDEO` | 进程销毁时正在写寄存器的启动属于别的进程、没有等它的次数 |
| `VidJobDumped` | `GPU_VIDEO` | 失败作业补写写表的次数（前 16 个作业写行，之后只计数） |
| `VidZeroDma` | `GPU_VIDEO` | 0 字节命令缓冲但写表里有条目的提交数 |
| `VidJobStartRef` | `GPU_VIDEO` | 正在写寄存器的那一次启动（0 或 1）：清队列在本次范围里时要等它归 0 |
| `VidJobStartPid` | `GPU_VIDEO` | 那一次启动所属的进程号（`VidJobStartRef` 非 0 时有效，与它在 `VidJobLock` 内一起写）：进程销毁的清队列按它判断要不要等 |
| `VidJobTakeVdec0` | `GPU_VIDEO` | `RkgVidJobDpc` 取走并交给 `RkgVidDpc` 计数的 `0x380` 读数 |
| `VidShadHeldList`（`VidShadHeldLock` 保护） | `GPU_VIDEO` | 影子页表的扣留链：每项 {引擎、进程号、栅栏号、交出的那一份}，见 `driver/vidshadhold.h` |
| `VidQueueDepth` | `GPU_VIDEO` | 队列里的作业数（瞬时值）：已受理而未完成的作业，正在执行的那一个也在内 |
| `VidInflightMax` | `GPU_VIDEO` | `VidQueueDepth` 出现过的最大值：入队时在队列锁里更新，启动设备时清零；`VIDEO_STATE` 版本 4 的 `*InflightMax` 与 `gpudiag state` 的 `video_jobs_inflight` 取它 |
| `VidJobBusy`、`VidJobBlocked` | `GPU_VIDEO` | 队首在执行 / 等复位（标志，不是计数；下电的清队列把两者归 0） |
| `VidJobReady`、`VidJobInit` | `GPU_VIDEO` | 队列已初始化（发布在初始化之后）/ 有一个调用者正在初始化 |
| `VidPreemptAsk`、`VidPreemptFence` | `GPU_VIDEO` | 单引擎节点有抢占请求等着应答，与它的栅栏号（两引擎节点记在 `McNode[节点序].Ask`、`.AskFence`） |
| `VidPreemptDone` | `GPU_VIDEO` | 应答抢占的次数（两引擎节点记在主引擎上） |
| `VidPreemptDropped` | `GPU_VIDEO` | 应答抢占时摘下、不报完成的未开始作业数（累计；两引擎节点记在主引擎上） |
| `VidReportHold` | `GPU_VIDEO` | 已经从队列摘下、还没有上报完成的作业数：摘下作业的那一段队列锁内加一（清队列按要补报的个数加），`vidJobFinish` 上报之后减一。非 0 时不应答抢占 |
| `VidLastFence` | `GPU_VIDEO` | 该引擎所在节点最近上报的栅栏号（单调性只比它；只在该节点的上报锁 `GPU_DEVICE.ReportLock[节点序]` 下写；两引擎节点的两个引擎共用节点表给出的主引擎的那一个） |
| `McNode[节点序]`（`RKG_VID_MC_NODE`） | `GPU_VIDEO` | 两引擎节点的上报表：按提交次序的作业链表（作业对象挂在 `RKG_VID_JOB.OrderLink` 上）与它的锁、上下文绑定与在途数（`Ctx`，`video_mcore_calc.h` 的绑定表，表满时按链表回退）、按节点记的抢占请求（`Ask`、`AskFence`）与节点计数（`Cnt`：`NodeInflightMax`、`PairStart`、`OrderHeld`、`OrderHeldMax`，`VIDEO_STATE` 第 6 版的 `DecMc*`/`EncMc*` 段从这里取）。单引擎节点不经手。字段与判定见 [multicore/design.md](../multicore/design.md) |
| `VidTimeout` | `GPU_VIDEO` | 超时的作业数（由 `VID-ENG-RST` 的定时器 DPC 累加，见[超时与单引擎复位的接口](../engine-reset/reference.md)的计数器表）；诊断汇总行打它 |
| `VidLastStatus` | `GPU_VIDEO` | 最近一次判过的 `0x380` 读数（`RkgVidJobDpc` 判定之后写；诊断汇总行打它） |
| `IrqVdec0Count[8]` | `GPU_VIDEO` | 已有的计数：`0x380` 的 bit2～bit9 各自置起的次数（由中断分派维护，本模块不写它） |

## 7. 日志行

| 时机 | 级别 | 内容 |
|---|---|---|
| 队列初始化 | `I` | 设备、节点序（只在第一次建视频上下文时写一行） |
| 提交入队 | `D` | 提交栅栏号、上下文指针、进程号、条目数（含地址的条数）；前 64 次写，之后不再写 |
| 空提交 | `D` | 提交栅栏号、上下文指针、上下文切换标志、条目数 |
| 0 字节命令缓冲但有条目 | `W` | 提交栅栏号、条目数 |
| 作业开始 | `D` | 提交栅栏号、进程号、条目数、目录物理地址与编码、第二段的总笔数，切换页目录之前两组 IOMMU 的 `STATUS`、`INT_RAWSTAT`、`INT_MASK`、`DTE_ADDR`（`iommu status S0/S1 raw R0/R1 mask M0/M1 dte D0/D1`；前 64 次） |
| 切换页目录完成 | `D` | `vdec: job <N> page directory switched: dte 0x<写值> read back 0x<D0>/0x<D1>, iommu status 0x<S0>/0x<S1>; paging was off on group mask 0x<m>, pending fault acknowledged on group mask 0x<m>`（前 64 次） |
| 切换页目录失败 | `E` | `vdec: job <N> failed (page directory switch): pid <进程号>, dir <目录物理地址> dte 0x<写值>: group <组> step <步号> (<步名>) reg 0x<窗口偏移> expected 0x<期望值> last 0x<最后读数> after <读数次数> read(s); iommu status 0x<S0>/0x<S1> dte 0x<D0>/0x<D1>; the start bit is not written (n=<累计次数>)`；前 16 次写，之后只计数。步名：`read STATUS`、`acknowledge a pending page fault`、`enter stall`、`DTE_ADDR read-back`、`zap TLB`、`enable paging`、`leave stall` |
| 失败作业的写表补写（开头） | `I` | 引擎 0：`vdec: job <N> write table replay (<原因>): pid <进程号>, <条数> entry(ies), <总笔数> step(s) in <行数> line(s), dir <目录物理地址> (dte 0x<写值>); the steps below are in the order they are written (n=<累计个数>)`。引擎 1：同一行把 `dir <目录物理地址> (dte 0x<写值>)` 换成 `pta 0x<PTA 页物理地址>`，总笔数按 AV1 的作业描述算（66 笔固定 + 条目 + 屏障 + 启动位）。原因：`fail`、`timeout`（错误位与硬件超时，DPC 判定）、`timeout, the per-job software budget`（软件超时，每作业预算 1.2 s）、`page fault`（页错误或总线错，复位清队列时补写）、`page directory switch, no step was written`（切换页目录失败，第二段一笔都没写）。前 16 个失败的作业补写，之后只计数（`VidJobDumped`）；只报完成的作业不补写 |
| 失败作业的写表补写（各行） | `D` | `vdec: job <N> steps <首>-<末>/<总笔数>: [0x<窗口偏移>] <- 0x<写值>, …`：每行 8 笔，步号从 1 起，次序与写入次序相同（固定的 8 笔、用户条目、屏障、启动位）；窗口偏移按十六进制小写、不补 0，写值补足 8 位；屏障那一笔写 `barrier`，延时那一笔（只有编码核 0）写 `delay <微秒> us`。174 笔是 22 行，394 笔是 50 行。行文由 `driver/video_job_calc.h` 的 `RkgVidJobDumpLine` 按本引擎的作业描述生成，三个引擎同一写法。开发板实测作业（174 笔）的第 1 行是固定的 8 笔（`0x02C` 的写值现为 `0x01000062`，板上那一次是 `0x00000060`）：`[0x12c] <- 0x00000060, [0x480] <- 0x00000000, [0x61c] <- 0x00000013, [0x65c] <- 0x00000013, [0x69c] <- 0x00000013, [0x610] <- 0x00000001, [0x650] <- 0x00000001, [0x690] <- 0x00000001`，末行以 `barrier, [0x128] <- 0x00000001` 结尾 |
| reg032 的下限钳制 | `I` | 启动作业处（前 64 次启动）一行：`vdec: engine <引擎号> (node <节点序>): job <N> reg032 (the core's own hardware timeout threshold) caller <0x<原值> | none (the write table carries no reg032)> / used 0x<写值>, floor 0x<下限>: <raised to the floor … | the floor is written instead … | kept (at or above the floor)>`。两个数各自独立（`RkgVidJobTmoText`）：`caller` 那一栏是写表里 reg032（公共段 `0x080`）的原值，写表里没有这一条时写 `none`；`used` 是实际写进窗口的值。下限是固定的 1.0 s 折算成 reg032 的计数（1.0 s × 600 MHz = `0x23C34600`，`RkgVidJobTmoFloor`）；下限严格小于每作业软件预算 1.2 s、也早于 TDR 假设 2 s（Floor < 预算 < TDR，旧下限 2 s × 600 MHz = `0x47868C00`）：低于下限的取值抬到下限，高于下限（第四档 `0xFFFFFFFF`）照用，写表里没有这一格时用下限补写一格（不补写会留着上一个作业的值）。只对 VDPU381 的两个解码核（单元 1、2）写这一行 |
| 作业完成 | `I` | 提交栅栏号、判定名、进程号、条目数、从启动位起算的微秒数、是否只报完成（`, not executed`；前 64 次，另加同一节点上一个完成的作业判为失败、超时或页错误之后的那一次）。只报完成的作业里，校验拒绝、没有影子目录与整卡复位期间登记的延迟完成判定名写 `fail`（单引擎复位期间到达的作业留队、复位之后执行，完成行与正常作业相同），空提交写 `done`。由中断判定完成、错误或超时的作业，行末另接解码核的出错状态字：`; decoder 0x384-0x39C = <七个十六进制原值> (frame error <0/1>, stream error <0/1>, stream status 0x<解析出错状态>, colmv ref <序号>, error mb x <列> y <行>, slices <片数>, error mbs <宏块数>)`，字段见第 9 节；软件超时、拒绝与清队列补报的完成没有这一段 |
| 清队列 | `W` | 原因、丢弃的作业数、首个与末个栅栏号、按序上报了几个完成、扣留了影子页表没有 |
| 清队列等启动写完超过 50 ms | `W` | `vdec: <原因>: a job start of pid <进程号> is still writing registers after <微秒> us: waiting until it ends (…)`；写完时另写一行 `vdec: <原因>: the job start of pid <进程号> ended after <微秒> us of waiting; the queue is purged now`。照样等到写完，不标记"等复位" |
| 进程销毁时别的进程的作业正在启动 | `D` | `vdec: process destroyed (vm seq <被销毁进程的 VM 序号>): a job start of pid <启动所属的进程号> (vm seq <启动所属进程的 VM 序号>) is writing registers; it belongs to another process, so it is not waited for and the queue is not marked for a reset (n=<累计次数>)`：只在进程销毁与别的进程的作业启动同时发生时出现。是不是同一进程按 VM 序号（`RKG_VM.Seq`）判，进程号只供对照 |
| 进程销毁时影子页表被扣留 | `W` | 进程对象、进程号、不还页的原因、累计次数 |
| 下电时释放扣留 | `W` | 被扣留的进程号与栅栏号（页还不了） |
| 有错误位或硬件超时 | `E` | 引擎 0：提交栅栏号、判定名、进程号、`0x380` 的读数、哪几位置起，解码核出错状态字的前三个与出错宏块（`0x384/0x388/0x38C = 0x<reg225>/0x<reg226>/0x<reg227>, error mb x <列> y <行>`），两组 IOMMU 的 `STATUS`、`INT_RAWSTAT`、`INT_MASK` 与 `PAGE_FAULT_ADDR`（`iommu status S0/S1 raw R0/R1 mask M0/M1 fault addr A0/A1`），末尾 `the video engine is reset before the next job`；每个失败的作业一行，随后的完成行带全部七个状态字。引擎 1：`vdec: job <N> failed (<判定名>): pid <进程号>, swreg1 = 0x<读数>, fail bits 0x<位图>; the video engine is reset before the next job` |
| 硬件超时的归属读数 | `W` | 失败行之后每个硬件超时一行：`vdec: engine <引擎号> (node <节点序>): job <N> hardware timeout ownership: <实测> us since the start bit (the driver's per-job budget is <预算> us), 0x380 = 0x<读数>, fail bits 0x<位图>, reg032 (the core's own timeout threshold) <调用方给的值 / 实际用的值>, <MHz> MHz implied by the two numbers, <完成数> job(s) completed on this engine since the start device: <判定>`。判定四档（`RkgVidJobTmoVerdict`）：`late (...)` 实测已到每作业软件预算 1200000 µs（严格早于 TDR 假设 2 s，软件的定时器该先结束它）、`no threshold (...)` 写表里没有 reg032（阈值由驱动的下限补写）、`cold (...)` 本次上电以来这个引擎一帧都没完成过、`stalled (...)` 之前完成过作业而这一帧停在硬件侧。`<调用方给的值 / 实际用的值>` 与启动作业那一行同一份正文（`RkgVidJobTmoText`，见上表"reg032 的下限钳制"）：`<MHz>` 按**实际写进窗口的值** ÷ 实测算（推不出来时为 0），钳到下限之后 600000000 个周期的硬件超时在板上约 1013514 µs（592 MHz）～1039861 µs（577 MHz），反推 577～592 MHz（旧下限 2 s 时同一算法得 600 MHz 的读数）；判定四档仍按调用方给的那个值判（判的是写表有没有给、给得够不够） |
| 作业遇到 IOMMU 故障 | `E` | 引擎 0：提交栅栏号、`0x380` 与 `INT_STATUS` 的读数（只第一次）。引擎 1：`vdec: job <N> hit an AV1 fault (swreg1 = 0x<读数>, vsi fault): the job stays at the head of the queue; node 2 stalls until the engine is reset`（只第一次） |
| 页错误的读回诊断 | `E` | 引擎 0：`vdec: job <N> page fault walk: ...`，行文见[影子页表的接口](../../iommu/shadow-tables/reference.md)第 5 节；引擎 1：`vdec: job <N> AV1 page fault walk: addr ...; pta ... (wrote ... read ...); shadow pta[0] ... -> dir ... -> pt ... -> pa ... flags ...; gpu root ... levels ... leaf ... -> pa ...; same page ...; layer: ...`。都由复位工作项写，前 16 次 |
| 抢占请求，不能当场应答 | `D` | `vdec: preempt fence <抢占栅栏号> on node <节点序>: a job is in flight (or the engine waits for its reset), answered when it ends (a decoded frame cannot be stopped halfway); the jobs not yet started are then dropped`。单引擎节点与两引擎节点同一行 |
| 抢占应答 | `D` | `vdec: preempt fence <抢占栅栏号> on node <节点序> answered: DMA_PREEMPTED, last completed <最后完成的栅栏号>; <n> job(s) not yet started dropped without a completion (first fence <首>, last fence <末>), the system resubmits them with new fences (answer <第几次应答>, <累计摘下数> job(s) dropped so far; later answers are only counted)`。当场应答与作业结束后应答同一行；没有摘下作业时首末栅栏号为 0。每个节点前 16 次应答写整行（单引擎节点按引擎计，两引擎节点按主引擎计），之后只计数（`VidPreemptDone`、`VidPreemptDropped`） |
| 校验失败 | `W` | 见[作业校验的接口](../validation/reference.md) |
| 拒绝启动 | `W` | 提交栅栏号、进程号、目录地址、原因（只第一次，之后只计数） |
| 写表副本分配失败 | `E` | 提交栅栏号（只第一次） |
| 单调性拒绝 | `W` | 节点序、栅栏号、最后上报值 |
| 下电链完成与复位完成之后 | `I` | 作业侧的汇总行 `vdec: jobs: nodes <n>, submit <n>, ok <n>, start <n>, done <n>, fail <n>, timeout <n>, reject <n>, nostart <n>, queued <n>, preempt <n>, last 0x<n>`：五项按固定顺序（节点数、作业计数五项 `submit`/`ok`/`start`/`done`/`fail`、拒绝计数（`reject` 校验拒绝与 `nostart` 拒绝启动各一档）、超时计数、最后状态位），字段见第 8 节。一行一次，不受限次影响 |

程序输出使用英文。

## 8. 诊断显示

`pwsh -NoProfile -File toolsgpudiag.ps1 state` 里的 `video_jobs` 一行显示五项：节点数、作业计数、拒绝计数、超时计数、最后一个作业的状态位。数据来自 Escape `0xE08 VIDEO_STATE`（出参 `rkgpu_video_state`，逐字段的偏移与含义见[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/reference.md#0xE08%20VIDEO_STATE)）：`gpudiag` 发一次 Escape，分发点 `driver/escape.c` 的 `RkgEscVideoState` 交给 `driver/video_hw.c` 的 `RkgVidDiagFill`，把 `GPU_VIDEO` 的节点数与各计数当场填进出参，读到的是调用那一刻的值。设备重启之后的任何时刻都能读；旧驱动不认识这个码时打一行 `not reported`，不把 `state` 判失败。

版本 2 的出参在 `video_jobs` 之后另有一行 `video_jobs_av1`：引擎 1（节点 2，VDPU981）的提交、通过、启动、完成、失败、超时、复位、拒绝与故障计数，以及最近一次 `swreg1` 读数。计数取自 `GPU_VIDEO.Eng[RKG_VID_ENGINE_AV1]`，`swreg1` 读数取自同一引擎的 `VidLastStatus`：最近一次判过的作业所依据的读数（含认领位与错误位）。没有正在执行的作业时到达的中断不改它。旧驱动只回版本 1 的 64 字节出参时，`video_jobs` 仍然打印，`video_jobs_av1` 写 `not reported` 与原因（版本 1 没有 AV1 段）。

版本 3 的出参在 `video_jobs_av1` 之后另有一行 `video_jobs_enc`：引擎 2（编码核 0，节点由节点表给出）的同样九项计数，以及 `EncLast`（最近一次判过的作业所依据的 `0x02C` 原值，不给位名）。计数取自 `GPU_VIDEO.Eng[RKG_VID_ENGINE_VENC0]`。驱动回版本 2、回包没有编码段时，这一行写 `not reported` 与原因（版本与字节数）。

```
video_jobs        nodes 2, submit 40, ok 38, start 38, done 37, fail 1, timeout 1, reject 2, nostart 0, queued 0, preempt 1, last 0x00000016 (bit1 irq-raw, bit2 ready, bit4 error)
video_jobs_av1    submit 12, ok 12, start 12, done 12, fail 0, timeout 0, reset 0, reject 0, fault 0, last 0x00001000
video_jobs_enc    submit 30, ok 30, start 30, done 29, fail 1, timeout 0, reset 1, reject 2, fault 0, last 0x00000001
```

- 计数从驱动加载起累计，本码不清零。视频在运行、既没有下电也没有复位过时同样读得到：显示不依赖第 7 节末行的汇总日志。
- 驱动仍写下电链完成与复位完成各一行的汇总日志（第 7 节末行，`driver/vdec.c` 的 `RkgVidJobsLog`；两个调用点是下电链完成（`driver/video_hw.c` 的 `RkgVidLifeDown`）与复位完成（`driver/vid_reset.c` 的 `vidRecoverRun`）），字段依次是 `NodeCount`、`VidSubmit`、`VidSubmitOk`、`VidJobStart`、`VidJobDone`、`VidJobFail`、`VidTimeout`、`VidReject[12]` 的合计（`reject`）、`VidRefused[6]` 的合计（`nostart`）、`VidQueueDepth`、`VidPreemptDone`、`VidLastStatus`，十一个数字加一个状态位。行文与 `video_jobs` 显示一致，词与 `rkgpu_video_state` 的字段一一对应，留给事后查日志。
- `gpudiag` 不解汇总日志行、不读日志环：日志量大时 `vdec: jobs:` 一行很快被覆盖，按日志读在设备重启之后几乎总是落空；Escape 读的是计数本身，不受影响。
- 这条显示不读写任何视频寄存器：0xE08 只读 `GPU_VIDEO` 的计数字段，视频关闭、上电链没有走过时仍然应答，不上电、不访问 vdec0 窗口。
- `queued` 是 `VidQueueDepth`：两个调用点都在清队列之后（下电的清队列与复位路径的清队列），因此它通常为 0，非 0 说明清队列没能把作业摘干净。
- `last` 是 `RkgVidJobDpc` 最近一次判过的 `0x380` 读数（`VidLastStatus`）。bit2～bit9 的名字取 `driver/video_hw.c` 的 `Vdec0Name`，与第 4 节的位表一致：bit2 `ready`、bit3 `bus`、bit4 `error`、bit5 `timeout`、bit6 `buffer empty`、bit7 `colmv ref error`、bit8 `cabac end`、bit9 `soft reset ready`；bit0 `irq` 与 bit1 `irq-raw` 是本表另加的（第 3 节：中断与中断的原状态）。超时由定时器判定、不读 `0x380`，那种情况下 `last` 留着的是上一个作业的位。读数为 0 时打 `no bit set`；置起的位都在 bit10 及以上（本表不命名）时打 `no named bit`。

## 9. 解码核的出错状态字

`0x380` 之后的七个字是解码核在作业结束时留下的出错状态，只读、读取没有副作用。完成判定只看 `0x380`；这七个字只进日志（第 7 节的失败行与完成行），用来定位码流解析在哪个宏块出错 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:873-908]。

| 偏移（function 段） | 窗口偏移 | 寄存器 | 字段 | 日志里的名字 |
|---|---|---|---|---|
| `0x384` | `0x484` | reg225 | bit0 `all_frame_error_flag`（整帧出错）、bit1 `strmd_detect_error_flag`（码流解析单元检测到错误） | `frame error`、`stream error` |
| `0x388` | `0x488` | reg226 | `[27:0]` `strmd_error_status`（码流解析单元的出错状态） | `stream status` |
| `0x38C` | `0x48C` | reg227 | `[3:0]` `colmv_error_ref_picidx`（colmv 出错的参考序号） | `colmv ref` |
| `0x390` | `0x490` | reg228 | `[11:0]` 出错宏块的列、`[27:16]` 出错宏块的行（`cabac_error_ctu_offset_x`、`_y`） | `error mb x`、`y` |
| `0x394` | `0x494` | reg229 | SAO 写出的位置，H.264 不用 | 只打原值 |
| `0x398` | `0x498` | reg230 | `[24:0]` `slicedec_num`（这一帧解过的片数） | `slices` |
| `0x39C` | `0x49C` | reg231 | `frame_ctu_err_num`（这一帧出错的宏块数） | `error mbs` |

- 读的时机：`RkgVidJobDpc` 判出完成、错误或超时之后、作业出队之前，在作业队列的锁里读（`driver/vdec.c` 的 `vidDecErrSnap`）。此刻"在执行"仍为 1，推队列不会启动下一个作业，读到的一定是这个作业的值。
- 视频不在运行或窗口没有映射时一笔都不读，七个原值打 `ffffffff`。
- 拆分是 `driver/video_job_calc.h` 的 `RkgVidDecErrDecode`（纯函数，主机单测 `VID-ENG-JOB` 组）；字段之外的位不进字段。
- 厂商用户态在启动前登记读回 `reg224` 起的状态字，作业结束后由内核驱动读回，再用其中的 `reg225`～`reg227` 判硬件出错 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:878-886][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:930-935]。

## 10. AV1 作业（引擎 1）

引擎 1 的描述是 `driver/video_av1_hw.c` 的 `RkgVidEngDescAv1`（`driver/vdec.c` 的指针表 `vidEngDesc` 按引擎号取）：单元号 2（`RKG_VID_SUB_UNIT_VDPU981`）、节点序 2、单元 `RKG_VID_UNIT_AV1`（"在运行"读 `GPU_VIDEO.Unit[RKG_VID_UNIT_AV1].Running`）、`vidEngAv1Window`（`GPU_VIDEO.Av1`）、作业描述 `RkgVidJobAv1`（`driver/video_av1_calc.h`）与 `vidEngAv1Switch`（`driver/video_av1_hw.c`）。

### 10.1 启动前的五道判定

| 序 | 判定 | AV1 的取值 | 不满足时 |
|---|---|---|---|
| 1 | "在运行"为真，且窗口有映射 | AV1 单元的 `Running` 为 1，`GPU_VIDEO.Av1` 非空 | 一笔寄存器都不写：AV1 可能已断电 |
| 2 | 没有标为失效 | AV1 单元的 `State` 不是 `RKG_VID_ST_BROKEN` | 不启动，日志写"the video unit is marked broken" |
| 3 | 没有等复位 | `Eng[1].VidJobBlocked` 为 0 | 不启动，留在队列里等复位 |
| 4 | 队首有要执行的作业 | — | 什么都不做 |
| 5 | 影子目录地址不为 0 | `J->ShadPa` = 进程的 `VidShadVsiPta` | 拒绝该作业：`0x38C` 写 0 等于打开分页却指向物理 0 |

判定 1 的窗口是 AV1 解码器窗口（`0xFDC70000`，长 `0x800`）。判定 5 的地址是 VSI 的 PTA 页物理地址，不是 vdec0 的影子目录。

### 10.2 第一段：VSI 的切换目录

`vidEngAv1Switch` 先关闭 VSI 的分页，把本进程的 PTA 页物理地址写进 `0x38C`，再按打开分页的整张表重新打开、刷 TLB，读回分页已打开。PTA 基址只在分页由关到开时生效（开发板实测，见 [Verisilicon IOMMU 1.2 的设计](../../iommu/vsi-iommu/design.md)的"切换页目录"）。表由 `RkgVidVsiSwitchTable` 生成：

| 序 | 设计步 | 寄存器 | 写值 | 说明 |
|---|---|---|---|---|
| 1 | 1 | `0x388` | 0 | 关闭分页 |
| 2 | 2 | `0x38C` | PTA 页物理地址 | 分页关闭时写 |
| 3 | 3 | `0x1AC` | `BIT28` | 同打开分页 |
| 4 | 4 | `0x380` | `BIT0` | AHB 异常控制 |
| 5 | 5 | `0x388` | `BIT0` | 打开分页 |
| 6 | 6 | `0x184` | `BIT4` | 开始清 TLB |
| 7 | 6 | `0x184` | 0 | 结束清 TLB |
| 8 | 7 | `0x388` | 读回 bit0 为 1 | 分页已打开；每 1 µs 读一次，超时 10 ms |

第 6、7 行同属设计步 6（刷 TLB 的两笔写）；失败行的步号按设计步 1～7 写，不按本表的子步号。

PTA 页地址为 0、超过 32 位或 VSI 窗口没有映射时，第 1 步失败，一笔寄存器都不写。原因行分别写 `the PTA page address is 0`、`the PTA page address is above 32 bits`、`the VSI window is not mapped`，并带栅栏号、进程号与 PTA 值。任一步失败时第二段一笔都不写，作业按失败完成，原因行写 `vsi page directory switch`。

### 10.3 第二段：寄存器写表

第二段由 `RkgVidJobStep` 按 AV1 的作业描述 `RkgVidJobAv1`（`driver/video_av1_calc.h`）生成，笔数 = 66 笔固定（swreg1 与 65 个高半）+ 条目数 + 屏障 + 启动位。寄存器号就是 AV1 窗口内的字节偏移，不另加 `0x100`。

| 序 | 寄存器 | 写值 | 说明 |
|---|---|---|---|
| 1 | `0x004`（swreg1） | 0 | 清上一个作业留下的状态位 |
| 2～66 | 作业校验的地址表（`RkgVidValidVdpu981Address`）65 个地址的高半 | 0 | 高半 = 低半 − 4；见下面的表 |
| 67 起 | 用户条目 | 条目里的值 | 按条目数组的顺序，每条写它自己的偏移 |
| 条目之后 | 内存屏障 | — | 启动位之前必须写完 |
| 最后一笔 | `0x004`（swreg1） | `BIT0` | 启动位，整个序列的最后一笔 |

65 个高半寄存器（按地址表的次序，由地址表生成，代码里没有第二份）：

```
0x100 0x108 0x110 0x118 0x120 0x128 0x130 0x138
0x140 0x148 0x150 0x158 0x160 0x168 0x170 0x178 0x180
0x188 0x190 0x198 0x1A0 0x1A8 0x1B0 0x1B8 0x1C0 0x1C8 0x1D0
0x210 0x218 0x220 0x228 0x230 0x238 0x240 0x248
0x298 0x2A0 0x2A8 0x2B0 0x2B8 0x2C0 0x2C8 0x2D8
0x2F4 0x2FC 0x304 0x30C 0x314 0x31C 0x324 0x32C
0x37C 0x384 0x38C 0x394 0x39C 0x3A4 0x3AC 0x3B4
0x514 0x51C 0x548 0x550 0x56C 0x574
```

- 高半写 0 的理由：VSI 的 IOVA 是 32 位，这些缓冲都在 4 GiB 以下，64 位地址的高半恒为 0。写 0 同时清掉上一个作业留下的高半。
- 成对排列的依据是厂商的寄存器结构（`swreg64` 是 `sw_dec_out_ybase_msb`、`swreg65` 是它的 lsb，其余同）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu_reg.h:24-45]。
- 左列缓冲（低半 `0x15C`、`0x174`、`0x184`、`0x1CC`、`0x1D4`）主线不用，但它们的低半仍在地址表里、用户表会把低半写成 0；高半不写就会留下上一个作业的值，因此一并写 0。对应的高半是 `0x158`、`0x170`、`0x180`、`0x1C8`、`0x1D0`。
- 用户条目里不出现 `0x004`、高半寄存器与 `0x62C` 以上的偏移：校验已经拒绝。

### 10.4 完成判定

完成判定只看 `swreg1`（`0x004`）。位与判定：

| swreg1 的位 | 名称 | 判定 |
|---|---|---|
| bit12 | 完成 | 错误掩码（bit13～bit18）都为 0 时判 `done` |
| bit13 | 总线错 | 失败 |
| bit14 | 缓冲空 | 失败（厂商把它算在错误掩码 `0x7E000` 里） |
| bit15 | ASO 错 | 失败 |
| bit16 | 码流错 | 失败 |
| bit17 | slice | 失败 |
| bit18 | 硬件超时 | 失败，判定名写 `timeout` |

优先次序与 vdec0 相同：VSI 故障 → 读数为 0 时不判定 → bit12 且错误掩码为 0 时完成 → bit18 硬件超时 → 其余一律失败。没有 bit12 的中断（只有 bit8 原始中断位，或 abort 的 bit11、外部超时的 bit21、tile 的 bit23 随 bit8 置起）判失败：主线 `rk3588_vpu981_irq` 与厂商的处理都在中断里结束作业。bit0 是启动位、bit4 是关中断位、bit24 是 `pic_inf`，不进错误掩码。

- 错误位任一为 1 时作业按失败完成并等复位；复位由引擎 1 的复位路径做。
- VSI 的三个状态位（`0x384` 的 bit0～bit2）不区分种类：任一置起都按 `RKG_VID_JOB_MMU_FAULT` 交给判定，判为 `page fault`。故障的种类、地址与归属见[视频页错误](../../iommu/page-faults/design.md)。
- 判定函数是 `RkgVidJobJudge`（`driver/video_job_calc.h`，按 AV1 的作业描述），返回 `RKG_VID_JOB_*` 并填 `RKG_VID_JOB_JUDGE`。

### 10.5 日志

| 时机 | 级别 | 内容 |
|---|---|---|
| 作业开始 | `D` | `vdec: job <N> start: pid <进程号>, <条数> entry(ies), pta 0x<PTA 页物理地址>, <笔数> step(s)`（前 64 次） |
| 切换页目录完成 | `D` | `vdec: job <N> vsi page directory switched: pta 0x<PTA 页物理地址>, paging is on`（前 64 次） |
| 切换页目录失败 | `E` | `vdec: job <N> failed (vsi page directory switch): pid <进程号>, pta 0x<地址>: step <步号> (<步名>) reg 0x<偏移> expected 0x<期望值> last 0x<最后读数> after <读数次数> read(s); the start bit is not written (n=<累计次数>)`；步名 `disable paging`、`write PTA`、`write config1 bit28`、`write AHB exception`、`enable paging`、`zap TLB`、`paging on`。写寄存器之前就失败时没有步号与读数，改为 `vdec: job <N> failed (vsi page directory switch): pid <进程号>, pta 0x<地址>: <原因>; the start bit is not written (n=<累计次数>)`，原因见 10.2 |
| 失败或硬件超时 | `E` | `vdec: job <N> failed (<判定名>): pid <进程号>, swreg1 = 0x<读数>, fail bits 0x<位图>; the video engine is reset before the next job`。不写 `0x380`、两组 IOMMU 与解码核的出错状态字：那些只属于 vdec0 |
| 作业遇到 VSI 故障 | `E` | `vdec: job <N> hit an AV1 fault (swreg1 = 0x<读数>, vsi fault): the job stays at the head of the queue; node 2 stalls until the engine is reset`（只第一次；之后的故障只计数） |
| 页错误的上报与读回诊断 | `E` | `vdec: job <N> AV1 page fault: vsi status 0x<0x384> addr 0x<0x380>, pid <进程号> ctx <上下文> fence <N>, reported after the completion`；复位工作项随后写 `vdec: job <N> AV1 page fault walk: …`（PTA、目录项、页表项、GPU 叶描述符与层判定） |
| 作业完成 | `I` | 与 vdec0 同一行文（`vdec: job <N> done (<判定名>): ...`），不带解码核的出错状态字：那七个字只属于 vdec0 |
| 失败作业的写表补写 | `I`、`D` | 与 vdec0 同一行文，开头一行把 `dir <目录> (dte 0x<写值>)` 换成 `pta 0x<PTA 页物理地址>`（`ShadPa` 是 VSI 的 PTA 页，没有 DTE_ADDR）；总笔数按 AV1 的作业描述算。各行按启动时的次序补写第二段的全部笔，正文由 `RkgVidJobDumpLine` 生成（固定的 66 笔、用户条目、屏障、启动位） |

完成判定在 `RkgVidAv1Dpc` 里接入：它取走 `swreg1` 与 VSI `0x384` 的待处理位之后调用 `RkgVidAv1JobDpc`（`driver/vdec.c`），后者把 `swreg1`、由三个 VSI 状态位映射出的故障位与 `0x384` 的原值交给 `vidJobDpcRun`（引擎 1）；`0x384` 的原值由 `RkgVidVsiFault` 解出种类与地址，故障归属到节点 2。

### 10.6 vdec0 不变

三个引擎的启动步骤、完成判定与补写都是同一份纯函数，按各自的作业描述执行；切换页目录各有执行体（vdec0 的 `vidEngVdec0Switch` 内部执行 `RkgVidMmuSwitchRun`）。主机单测 `VID-ENG-JOB` 按引擎各有一组用例。

## 11. 编码核 0 的作业（引擎 2）

引擎 2 的描述是 `driver/video_venc_hw.c` 的 `RkgVidEngDescVenc0`（`driver/vdec.c` 的指针表 `vidEngDesc` 按引擎号取）：单元号 3（`RKG_VID_SUB_UNIT_VEPU580`）、节点序由节点表给出（编码节点是 1、2 或 3）、单元 `RKG_VID_UNIT_VENC0`（"在运行"读 `GPU_VIDEO.Unit[RKG_VID_UNIT_VENC0].Running`）、`vidEngVencWindow`（`GPU_VIDEO.Venc0`，两块窗口都映射齐时才算有窗口）、作业描述 `RkgVidJobVenc`（`driver/video_venc_calc.h`）与 `vidEngVencSwitch`（`driver/video_venc_hw.c`）。

引擎 2 的队列在第一个视频上下文建立时一并初始化；编码未上电（`VideoEnc` 为 0）时不写"队列就绪"那一行，日志与并入编码之前逐字相同。编码未在运行时第一道判定不通过，引擎 2 不启动作业。

### 11.1 启动前的五道判定

| 序 | 判定 | 编码核 0 的取值 | 不满足时 |
|---|---|---|---|
| 1 | "在运行"为真，且两块窗口都有映射 | 编码单元的 `Running` 为 1，`GPU_VIDEO.Venc0` 与 `Venc0Mmu` 都非空 | 一笔寄存器都不写：编码核可能已断电 |
| 2 | 没有标为失效 | 编码单元的 `State` 不是 `RKG_VID_ST_BROKEN` | 不启动，日志写"the video unit is marked broken" |
| 3 | 没有等复位 | `Eng[2].VidJobBlocked` 为 0 | 不启动，留在队列里等复位 |
| 4 | 队首有要执行的作业 | — | 什么都不做 |
| 5 | 影子目录地址不为 0 | `J->ShadPa` = 进程的 `VidShadPa`（第 2 版，与 vdec0 共用每进程那一份） | 拒绝该作业：`DTE_ADDR` 写 0 等于打开分页却指向物理 0 |

判定 1 的窗口是编码核窗口（`0xFDBD0000`，长 `0x6000`）与它的 IOMMU 组窗口（`0xFDBDF000`，长 `0x80`）。判定 5 的地址与 vdec0 是同一种第 2 版影子目录，原因行写 `dir <物理地址>`；引擎 1 的原因行写 `pta`。

### 11.2 第一段：两组的切换页目录

`vidEngVencSwitch` 用与 vdec0 同一张表（`RkgVidMmuSwitchTable`），组基址换成编码核 IOMMU 组窗口的 `+0x00` 与 `+0x40`（`RkgVidVencMmuBank`），寄存器组是 `RKG_VID_SP_VENC_MMU`。分页打开时每组 4 笔：

| 序 | 寄存器（组 0、组 1） | 写值 | 说明 |
|---|---|---|---|
| 1 | `COMMAND` `0x008`、`0x048` | 2 | 进入停顿：等 `STATUS`（`0x004`、`0x044`）的 bit2 为 1 |
| 2 | `DTE_ADDR` `0x000`、`0x040` | 影子目录物理地址的编码 | 读回的 `[31:4]` 必须等于写值的 `[31:4]` |
| 3 | `COMMAND` `0x008`、`0x048` | 4 | 清除整个 TLB |
| 4 | `COMMAND` `0x008`、`0x048` | 3 | 退出停顿：等 `STATUS` 的 bit2 为 0 |

进入时分页没有打开时每组 3 笔（写地址、清 TLB、打开分页）。编码核的上电链与复位都打开两组分页，因此正常启动时按 4 笔一组执行。任一组失败时第二段一笔都不写，作业按失败完成；组窗口没有映射时一笔寄存器都不写，原因行写 `the encoder IOMMU window is not mapped`。

### 11.3 第二段：寄存器写表

第二段由 `RkgVidJobStep` 按编码核 0 的作业描述生成，笔数 = 8 笔固定 + 条目数 + 屏障 + 启动位。寄存器号就是编码核窗口内的字节偏移，不另加 `0x100`。

| 序 | 寄存器 | 写值 | 说明 |
|---|---|---|---|
| 1 | `0x014` | 2 | 启动前的准备（厂商注释"避免页错误"） |
| 2 | — | 延时 5 µs | 两笔 `0x014` 之间不插别的寄存器写 |
| 3 | `0x014` | 0 | 回到空闲 |
| 4 | `0x5300` | 2 | 清硬件计数器 |
| 5 | `0x020` | `0x000001F7` | 打开 bit0、1、2、4、5、6、7、8 九路中断（bit3 片完成不开；MPP 的 `int_en`） |
| 6 | `0x024` | 0 | 不屏蔽 |
| 7 | `0x028` | `0xFFFFFFFF` | 清全部中断 |
| 8 | `0x304` | 0 | 双核握手寄存器：单核不做握手 |
| 9 起 | 用户条目 | 条目里的值 | 按条目数组的顺序，每条写它自己的偏移，条目数 0～2048 |
| 条目之后 | 内存屏障 | — | 启动位之前必须写完 |
| 最后一笔 | `0x010` | `0x00000100` | 启动位（`vepu_cmd` = 1、`lkt_num` = 0），整个序列的最后一笔 |

- 笔数：空写表 10 笔（8 固定 + 屏障 + 启动位），3 条 13 笔，2048 条 2058 笔。启动位只出现一次，它前面一笔一定是屏障。
- `0x014`、`0x020`、`0x024`、`0x028`、`0x010` 都由内核自管：单元 3 的可写区段表不含它们，用户条目里出现时按原因码 7 拒绝。
- 用户条目里不出现 `0x5300` 与 `0x304`：前者在调试段、后者是内核自管，都不在可写区段里。

### 11.4 完成判定

完成判定只看 `0x02C`：

| `0x02C` 的位 | 名称 | 判定 |
|---|---|---|
| bit0 | 完成 | 错误位（bit4～bit9）都为 0 时判 `done` |
| bit1 | 链表节点完成 | 不结束作业（本段不做链表模式） |
| bit2 | 安全清除完成 | 不结束作业（复位流程等它） |
| bit3 | 片完成 | 不结束作业 |
| bit4 | 码流溢出 | 失败：本驱动不照厂商的做法移动写指针续编 |
| bit5 | 总线写满 | 失败 |
| bit6 | 写总线错 | 失败 |
| bit7 | 读总线错 | 失败 |
| bit8 | 看门狗 | 失败，判定名写 `timeout` |
| bit9 | 链表错 | 失败 |

优先次序与 vdec0 相同：两组的故障 → 没有完成位也没有错误位时不判定（作业继续，与厂商只在帧完成或错误时结束作业相同）→ bit0 且没有错误位时完成 → bit8 硬件超时 → 其余错误位失败。判定函数是 `RkgVidJobJudge`（按编码核 0 的作业描述 `RkgVidJobVenc`），返回 `RKG_VID_JOB_*` 并填 `RKG_VID_JOB_JUDGE`；判定值里的 `FailBits` 是 `0x3F0` 的读数（bit4～bit9）。中断一侧的读数由 `RkgVidVencIsr` 搬进 `IrqPendVenc` 与 `IrqPendVencMmu`，`RkgVidVencDpc` 按 `0x02C` 的十项与两组的故障位计数、写第一行。

- 编码核还没有在开发板上过电：`0x02C` 的 0、`0xFFFFFFFF` 与任意非零值都按同一张表判定；两组 `STATUS`、`DTE_ADDR` 的读数也按这三类输入核对切换页目录。
- 页错误由两组的 `INT_STATUS` 给出，排在所有位之前；故障的归属、上报与复位见[视频页错误](../../iommu/page-faults/design.md)。

### 11.5 日志

| 时机 | 级别 | 内容 |
|---|---|---|
| 作业开始 | `D` | `vdec: job <N> start: pid <进程号>, <条数> entry(ies), dir <目录物理地址> (dte 0x<写值>), <笔数> step(s)`（前 64 次） |
| 切换页目录完成 | `D` | `vdec: job <N> encoding page directory switched: dte 0x<写值>; paging was off on group mask 0x<m>, pending fault acknowledged on group mask 0x<m>`（前 64 次） |
| 切换页目录失败 | `E` | `vdec: job <N> failed (encoding page directory switch): pid <进程号>, dir <目录物理地址> dte 0x<写值>: group <组> step <步号> (<步名>) reg 0x<偏移> expected 0x<期望值> last 0x<最后读数> after <读数次数> read(s); the start bit is not written (n=<累计次数>)`；写寄存器之前就失败时没有步号与读数，改为 `... dir <目录物理地址>: the encoder IOMMU window is not mapped; the start bit is not written (n=<累计次数>)`。前 16 次写，之后只计数 |
| 失败或硬件超时 | `E` | 与 vdec0 同一段判定之后的行文（第 7 节）；编码核的读数取自 `0x02C` |
| 失败作业的写表补写 | `I`、`D` | 与 vdec0 同一行文（`dir <目录> (dte 0x<写值>)`）；总笔数按编码核 0 的作业描述算，各行由 `RkgVidJobDumpLine` 生成，固定段是 8 笔，延时那一笔写 `delay 5 us` |

页面错误的读回诊断、故障归属与复位路径的日志行不属于本节的寄存器集合：`0x02C` 的位与两组 `INT_STATUS` 的读数见[中断分派的设计](../../platform/interrupts/design.md#编码核%200%20的三路中断)的"编码核 0 的三路中断"一节。

### 11.6 vdec0 与 AV1 不变

引擎 0 与引擎 1 的描述、启动步骤、完成判定、日志行与节点序都逐笔不变。引擎 2 的队列、启动步骤与判定只经 `Eng[2]`、`RkgVidVenc*` 与 `vidEngVencSwitch` 取用；主机单测 `VID-ENG-JOB venc` 用固定对照表核 vdec0 与 AV1 的固定段与改动前相同，`VID-ENG-JOB` 的 vdec0 与 AV1 用例原样通过。

## 12. IEP2 的作业（引擎 13）

IEP2 的启动分两段。第一段是切换页目录：与其余单元同一张切换表，用一组 `RkgVidMmuBankIep2`（组 0 在窗口 `+0x800`），执行体是 `RkgVidIep2Switch`（`driver/video_iep2_hw.c`）。第二段由纯函数 `RkgVidJobStep` 按 `RkgVidJobIep2`（`driver/video_iep2_calc.h`）生成，笔数是 3 + 条目数 + 2。

| 序 | 寄存器 | 写值 | 说明 |
|---|---|---|---|
| 1 | `0x008` `WORK_MODE` | 1 | IEP2 模式，内核定 |
| 2 | `0x050` `TIMEOUT_CFG` | `0x83FFFFFF` | 硬件超时一律打开（使能位与 `0x3FFFFFF` 个周期） |
| 3 | `0x020` `INT_EN` | `0x33` | 帧完成 bit0、OSD 区超限 bit1、总线错 bit4、超时 bit5 |
| 4 | 用户条目（60 条） | 条目里的值 | 偏移就是窗口内的偏移（`UserBase` 为 0），`0x004`～`0x17C` |
| 5 | 内存屏障 | — | 启动位之前必须写完 |
| 6 | `0x000` `FRM_START` | 1 | 启动位，整个序列的最后一笔 |

- 笔数：空写表 5 笔，60 条时 65 笔；提交上限 384 条（`RKG_VID_SUB_MAX_ENTRIES`）。
- 请求的方式：一次作业只由一个 64 位的用户写入启动，单元完成后置 `INT_STS` 的位；页错误由一组 `INT_STATUS` 给出，排在最前。
- 完成判定（`RkgVidJobJudge`，读数是 ISR 存下的 `INT_STS`）：

| 读数 | 判定 | 说明 |
|---|---|---|
| `0x1`、`0x3` | 完成 | 帧完成位（bit0）置起，错误掩码 `0x30` 内没有位 |
| `0x2`、`0` | 不结束 | 只有 OSD 区超限（bit1）或一位都没有；等每作业 1.2 秒的软件预算收尾 |
| `0x10`、`0x11` | 失败 | 总线错（bit4） |
| `0x20`、`0x21`、`0x30` | 硬件超时 | 超时位（bit5） |
| 任一读数 + IOMMU 故障位 | 页错误 | 故障优先，作业留在队首等复位 |

- 日志行：`video: iep2 job <N> start: ...`、`video: iep2 job <N> failed (page directory switch): ...`、`video: iep2 job <N> page directory switched: ...`、`video: iep2 job <N> failed (<判定名>): ...`、`video: iep2 page fault group <组> addr 0x<地址> (STATUS 0x<读数>, int_sts 0x<读数>): ...`、`video: iep2 job <N> ended by the hardware timeout after a page fault ...`；行首是 `video: iep2 `，与单元描述的 `Tag` 一致。
- 结果环：每个 IEP2 上下文一个 16 项的环，`UserSeqOff` 是 `RKG_VID_SUB_ENC_PRIV.UserSeq` 的偏移（16400），`ResultPut` 是 `vidEngIep2ResultPut`。判定之后、上报之前（`Read` 为真、IEP2 在运行、窗口已映射）读回 42～58 个检测寄存器，写进一项 264 字节的 `rkgpu_video_iep_result`：

| 读的次序 | 偏移 | 字数 | 放进出参 | 说明 |
|---|---|---|---|---|
| 1 | `0x400`～`0x434` | 14 | `Dect[0..13]` | 场序与下拉的统计；`Dect[10]` 是 `0x428` 的 OSD 区数 |
| 2 | `0x440 + 8i`、`0x444 + 8i` | `2 × min(区数, 8)` | `Osd[0..]` | 区 i 的 X、Y 原值；`i` 不小于 `min(区数, 8)` 的项为 0 |
| 3 | `0x480`～`0x4EC` | 28 | `MvHist[0..27]` | 运动向量直方，每个字两个 16 位箱 |

- 读不到时（作业没有执行、IEP2 不在运行或窗口没有映射）只填判定，`Status` 与三个数组为 0、`ReadOk` = 0。`Status` 是 ISR 认领中断时存下的 `INT_STS` 原值（清源之后读不回）。读写都是寄存器原值，内核不拆位、不换算 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:698-760][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h:157-179]`。
- 取回走 Escape `VIDEO_IEP_RESULT`（0xE0C），按提交时的用户序号取一项；字段与拒绝见[诊断转义的接口](../../../kmd/diagnostics/diag-escapes/reference.md)的 0xE0C 一节。
