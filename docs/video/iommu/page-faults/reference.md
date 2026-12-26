# 视频页错误的接口

本文件写解码与归属用到的函数、上报字段逐项、计数器与日志行。规则与理由见 [design.md](design.md)。

## 1. 解码与归属

故障的解码已经由[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)提供，本模块直接使用，不另定义：

| 现有定义 | 位置 | 内容 |
|---|---|---|
| `RKG_VID_MMU_FAULT` | `driver/rk_iommu_v2.h` | `Kind`（`RKG_VID_MMU_FLT_*`）、`Write`、`Iova`、`Clear`（写给 `INT_CLEAR` 的值） |
| `RkgVidMmuFault(IntStatus, Status, PageFault, RKG_VID_MMU_FAULT *Out)` | 同上 | 出参返回；`Kind` 取 `INT_STATUS` 低两位，`Write` 取 `STATUS` 的 bit5，`Clear` 取 `INT_STATUS` 原值 |

`RkgVidMmuFault` 的调用点是引擎描述里的故障解码（引擎 0 的在 `driver/vdec.c`，引擎 2 的在 `driver/video_venc_hw.c`），由 `vidJobDpcRun` 调用：ISR 已把三组的读数并进待处理位，DPC 逐组解码。引擎 1 的 VSI 故障用 `RkgVidVsiFault`（`driver/video_vsi_calc.h`）：`Kind` 取 `0x384` 的低 3 位，`Iova` 取 `0x380` 的读数，`Write` 恒 0（三个状态位不区分读写）。

本模块新增的函数，放在 `driver/video_rst_calc.h`（经伞头 `driver/video_calc.h` 包含），主机单测直接包含：

```c
/* DPC 里一次故障读数的动作（三个引擎共用；WaitEnd：0 = 上报后立刻复位，1 = 等硬件看门狗或软件超时） */
#define RKG_VID_PFA_IGNORE  0u   /* 不动作 */
#define RKG_VID_PFA_LOG     1u   /* 没有在飞的作业：只写日志与计数 */
#define RKG_VID_PFA_COUNT   2u   /* 复位期间，或已判故障之后又一个故障：只计数 */
#define RKG_VID_PFA_REPORT  3u   /* 第一次故障：记录现场 */
#define RKG_VID_PFA_END     4u   /* WaitEnd 为 1、已判故障的作业遇到硬件看门狗：按失败上报，随后复位 */
uint32_t RkgVidPfAction(uint32_t WaitEnd, uint32_t HaveJob, uint32_t Resetting, uint32_t Kind, uint32_t Faulted,
                        uint32_t Watchdog);

/* 上报用的栅栏号：肇事栅栏号低于最后上报值时改报后者 */
uint32_t RkgVidPfFence(uint32_t JobFenceId, uint32_t LastFenceId, uint32_t *Raised);

/* 这一段本应有没有映射：三条范围条件（4 GiB、预留区、0xFFE00000） */
uint32_t RkgVidPfShouldMap(uint64_t Iova, uint64_t ResvStart, uint64_t ResvSize);
```

- `HaveJob` 由肇事引擎的队列给出（队首非空且正在执行即为 1），`Resetting` 是该引擎的复位待处理标志（`Eng[i]` 的 `VidResetAsk`），`Kind` 是 `RkgVidMmuFault` 或 `RkgVidVsiFault` 解出的种类，`Faulted` 是队首带不带"已判故障"，`Watchdog` 是这一次状态读数里的硬件超时位。
- 故障的归属：故障属于读出这几组寄存器的那个引擎，节点序由 `vdec.c` 的 `vidJobNodeOf` 按节点表换算（`RkgVidJobNodeOfEngine`；三个单元都在时引擎 0 → 节点 1，引擎 1 → 节点 2，引擎 2 → 节点 3）。一个引擎的故障只归属它自己的节点，不抬别的节点的完成值。单测按同一张表核对节点归属与动作。
- DPC（`vidJobDpcRun`）按 `RkgVidPfAction` 决定动作：没有中断恒不动作；`WaitEnd` 为 0 时已判故障的作业不再动作（等复位）；复位期间只计数；没有作业只记日志；其余是第一次故障。`WaitEnd` 为 1 时已判故障的作业遇到看门狗位（不在复位中）收尾，即使这一次没有故障种类，其余故障只计数。`WaitEnd` 取自引擎描述的 `PfWaitEnd`。
- `RkgVidPfFence` 的三行结果：肇事栅栏号高于最后上报值 → 原样报、`Raised` = 0；相等 → 原样报、`Raised` = 0；低于 → 改报最后上报值、`Raised` = 1。高低按 32 位栅栏号的回绕比较（`(int32_t)(A - B)`）；最后上报值为 0（这个节点还没有报过完成）时一律原样报。
- `RkgVidPfShouldMap` 与影子页表用的是同一组范围判定（`RkgVidShadAllow`）：三条都成立返回 1。两种结果都按页错误上报，差别只在日志（影子页表被改写之后没有同步，还是用户态给了越界的地址）。

读回诊断的解码也放在 `driver/video_rst_calc.h`：引擎 0 用 `RkgVidPfWalkDecode` 与 `RkgVidPfWalkJudge`（第 2 版的两级表），引擎 1 用 `RkgVidPfWalkDecodeVsi` 与 `RkgVidPfWalkJudgeVsi`（VSI 的 PTA → 目录 → 页表，页表项高 8 位在 `[11:4]`，没有可读位）。

## 2. 上报字段

`DXGKARGCB_NOTIFY_INTERRUPT_DATA` 的 `DmaPageFaulted`，中断类型 `DXGK_INTERRUPT_DMA_PAGE_FAULTED`。

| 字段 | 填入 |
|---|---|
| `FaultedFenceId` | 肇事作业的提交栅栏号；低于 `LastFenceId` 时填 `LastFenceId` |
| `FaultedVirtualAddress` | `RKG_VID_MMU_FAULT.Iova`（引擎 0）或 `RKG_VID_VSI_FAULT.Iova`（引擎 1，ISR 记下的 `0x380` 读数） |
| `FaultedProcessHandle` | 肇事作业的进程句柄 |
| `PageFaultFlags` | `Write` 为 1 时置 `WRITE`；不置其它位 |
| `NodeOrdinal`、`EngineOrdinal` | 肇事引擎的节点序（引擎 0 是 1，引擎 1 是 2）、0 |
| `PageTableLevel` | 0 |
| `FaultErrorCode` | `{IsDeviceSpecificCode = 0, GeneralErrorCode = DXGK_GENERAL_ERROR_PAGE_FAULT}` |
| `FaultedPrimitiveAPISequenceNumber` | `ULONGLONG_MAX` |
| `FaultedPipelineStage` | `DXGK_RENDER_PIPELINE_STAGE_UNKNOWN`（0） |
| `FaultedBindTableEntry` | `UINT_MAX` |

字段的含义与 3D 的同名字段相同，见[故障与恢复的接口](../../../kmd/recovery/page-faults/reference.md)。

## 3. 计数器

故障的计数已经由[中断分派](../../platform/interrupts/README.md)实现，本模块不另建。前三项只属于引擎 0（vdec0 的两组 IOMMU）；引擎 1 的 VSI 计数是 `IrqAv1MmuCount[3]` 与 `IrqAv1MmuShown[3]`（`0x384` 的三个状态位各一项），地址是 `IrqAv1Iova`：

| 现有计数器 | 位置 | 内容 |
|---|---|---|
| `IrqMmuCount[2][3]` | `GPU_VIDEO` | 两组各自的页错误读、页错误写、总线读错误次数 |
| `IrqMmuShown[2][3]` | `GPU_VIDEO` | 该组该原因是否已经写过一行 |
| `IrqIova[2]`、`IrqStatus[2]` | `GPU_VIDEO` | 两组最近的 `PAGE_FAULT_ADDR` 与 `STATUS` 读数 |
| `IrqAv1MmuCount[3]`、`IrqAv1MmuShown[3]` | `GPU_VIDEO` | VSI `0x384` 三个状态位各自的次数与"已写过"标志 |
| `IrqAv1Iova` | `GPU_VIDEO` | VSI 最近的 `0x380` 读数（故障 IOVA） |

本模块新增的计数（都在肇事引擎的字段里，下标 0 是 vdec0 / 节点 1，1 是 AV1 / 节点 2）：

| 计数器 | 含义 |
|---|---|
| `VidLastFence` | 该节点（该引擎）的最后上报值（完成与页错误共用一条） |
| `VidPfReported` | 该引擎上报的次数 |
| `VidPfNoJob` | 该引擎没有正在执行的作业而没有上报的次数 |
| `VidPfDuringReset` | 该引擎复位期间到达、被忽略的故障数 |
| `VidPfRange` | 故障地址不在影子范围内的次数 |
| `VidPfFenceRaised` | 肇事栅栏号低于最后上报值、改报的次数 |
| `VidPfDropped` | 已有现场等着上报、又被一次新的故障撞上而丢弃的次数（先到先留：等上报的那一份不被覆写） |

归属用的字段也在肇事引擎的字段里：DPC 把 `VidPfIova`、`VidPfGroup`、`VidPfKind`、`VidPfWrite`、`VidPfFence`、`VidPfPid`、`VidPfCtx`、`VidPfProcess` 拷成值并置 `VidPfPending`，工作项在 `PASSIVE` 读这些值上报（从 DPC 到上报之间进程可能销毁，指针活不到那时）。两个引擎各有这样一组，互不覆盖。

## 4. 日志行

| 时机 | 级别 | 内容 |
|---|---|---|
| 第一次出现某组某原因的故障 | `E` | 组号、故障地址、读或写、`STATUS`、进程号、上下文指针、提交栅栏号（引擎 0）；引擎 1 写 `vdec: job <N> AV1 page fault: vsi status 0x<0x384> addr 0x<0x380>, pid <进程号> ctx <上下文> fence <N>, reported after the completion` |
| 肇事栅栏号低于最后上报值 | `W` | 两次的编号，只写第一次 |
| 已有现场等着上报、又来一次故障 | `W` | 引擎、被丢的栅栏号与故障地址、等上报的栅栏号，只写第一次；之后只加 `VidPfDropped` |
| 上报完成 | `I` | 引擎 0：组号、故障地址、读或写、栅栏号、进程句柄、累计上报次数；引擎 1：`vdec: engine 1 (node 2): AV1 page fault reported: vsi status 0x… addr 0x…, fence N process … (reported N)` |
| 同一原因再次出现 | — | 只加 `IrqMmuCount` / `IrqAv1MmuCount`，不写行 |
| 找不到肇事作业 | `W` | 引擎 0：组号、故障地址、队列状态；引擎 1：`vdec: engine 1 (node 2): vsi fault status 0x… addr 0x… with no job in flight: counted, not reported …`；都只写第一次 |
| 复位期间的故障 | `D` | 引擎 0：组号、故障地址；引擎 1：`vdec: engine 1 (node 2): vsi fault status 0x… addr 0x… while the engine is being reset: counted, not reported`；都只写第一次 |
| 这一段本应没有映射 | `W` | 故障地址、预留区、`0xFFE00000` 以上的界限，只写第一次（引擎 1 的行首写 `engine 1 (node 2)`） |
| 这一段本应有映射而缺失 | `W` | 故障地址、2 MiB 区间的下标，只写第一次 |
| 读回诊断 | `E` | 引擎 0：`vdec: job <N> page fault walk: …`；引擎 1：`vdec: job <N> AV1 page fault walk: addr …; pta … (wrote … read …); shadow pta[0] … -> dir … -> pt … -> pa … flags …; gpu root … leaf …; same page …; layer: …`（前 16 次） |

日志行的原文：

```
E vdec: page fault group 0 addr 0x004bf000 write (STATUS 0x0000003a): pid 0x00001234 ctx ffff800056789000 fence 42, reported after the completion
W vdec: page fault group 1 addr 0x00a00000 with no job in flight: counted, not reported (there is no fence to attribute it to)
W vdec: page fault addr 0xfff00000 is outside the shadow range (4 GiB, the kernel reservation [0x200000, 0x10200000) or above 0xFFE00000): reported as a page fault, the write table gave the address
D vdec: page fault group 0 addr 0x004bf000 while the engine is being reset: counted, not reported
W ddi: node 1 page fault fence 42 is below the last reported 100: reported 100 instead (the system takes the faulted fence as the node's completed fence, a lower number is an invalid fence ID: 0x119 subtype 1); later occurrences of this reason are only counted
I vdec: page fault reported: group 0 addr 0x004bf000 write, fence 42 process ffff800012345000 (reported 1)
W vdec: job 43 page fault addr 0x00500000 dropped: the page fault of job 42 is still waiting to be reported (the first scene is kept, later ones are only counted)
E vdec: job 43 AV1 page fault: vsi status 0x00000001 addr 0x10200000, pid 0x00001234 ctx ffff800056789000 fence 43, reported after the completion
E vdec: job 43 AV1 page fault walk: addr 0x10200000; pta 0x0e8cc000 (wrote 0x0e8cc000 read 0x0e8cc000); shadow pta[0] 0x0e8cd000 -> dir 0x0e8cd000[64] 0x0e8ce001 -> pt 0x0e8ce000[512] 0x52641015 -> pa 0x152641000 flags 0x5; gpu root 0x1f0000 levels 4 leaf 0x60000152641f47 -> pa 0x152641000; same page 1; layer: registers and tables agree: TLB, switch order or table visibility (n=1)
I vdec: engine 1 (node 2): AV1 page fault reported: vsi status 0x00000001 addr 0x10200000, fence 43 process ffff800012345000 (reported 1)
```

程序输出使用英文。

## 5. 与其它模块的接口

| 使用方 | 用到的内容 |
|---|---|
| [作业执行与完成](../../engine/jobs/README.md) | DPC 判定有页错误时调用本模块的上报入口 |
| [超时与单引擎复位](../../engine/engine-reset/README.md) | 上报之后复位肇事引擎；该引擎复位期间拒绝新的上报 |
| [影子页表](../shadow-tables/README.md) | 判断故障地址本应有没有映射 |
| [中断分派](../../platform/interrupts/README.md) | 故障寄存器的读取与清源、`INT_MASK` 的两位、故障计数 |
