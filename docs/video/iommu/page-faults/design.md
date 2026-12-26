# 视频页错误的设计

本文件写故障怎样产生、归属怎样确定、上报的字段、栅栏号的单调性、与复位和抢占的顺序、并发规则，以及这些选择的理由。

## 概述

两组 IOMMU 各有页错误与总线错两位中断，共用一路中断线（GSIV 128）。这两组属于引擎 0（vdec0）；引擎 1（AV1）的 VSI IOMMU 有自己的一路中断；引擎 2（编码核 0）另有两组同版的 IOMMU，每组一路中断；引擎 3（vdec1）也有两组同版的 IOMMU，每组一路中断；引擎 5（VDPU121）、引擎 6（rkjpegd）与引擎 7～10（VEPU121 四核）各有一组同版的 IOMMU，每核一路中断；引擎 11、12（RGA3 两核）各有一组同版的 IOMMU（本核窗口 `+0xF00`），每核一路中断；引擎 13（IEP2）有一组同版的 IOMMU（本单元窗口 `+0x800`），与单元共用一路中断。各引擎的故障都按引擎归属，见下面的"按引擎"、"编码核"、"VEPU121 四核"、"RGA3 两核"、"IEP2"与两核节点的说明。一次故障的处理分三段：

| 段 | 位置 | 做什么 |
|---|---|---|
| 认领与清源 | ISR，`DIRQL` | 读 `INT_STATUS`、`PAGE_FAULT_ADDR`、`STATUS`，按顺序清源，并进待处理位 |
| 解码与归属 | DPC，`DISPATCH` | 解出种类与读写，找到肇事作业，写日志 |
| 上报与复位 | 工作项，`PASSIVE` | 填载荷上报，复位视频引擎 |

- 三段分开的原因：上报要经同步例程调用 `DxgkCbNotifyInterrupt`，复位要持 `CtlLock` 并调用 `RkgVidReset`，两者都不能在 `DIRQL` 或 `DISPATCH` 里做。
- 故障的种类与读写由[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/design.md)的六步解码给出：`INT_STATUS` 的低两位表示页错误与总线错，`STATUS` 的 bit5 表示页错误由写访问引起。

## 按引擎

一次故障属于读出这几组寄存器的那个引擎（引擎 0 = vdec0 / 节点 1，引擎 1 = AV1 / 节点 2，引擎 2 = 编码核 0 / VEPU580 的节点，引擎 3 = vdec1 / 节点 1 的第二引擎，引擎 5、6 与 7～10 = VDPU121、rkjpegd 与 VEPU121 四核各自己的节点，引擎 11、12 = RGA3 两核 / 视频处理节点，核 1 是第二引擎；引擎 13 = IEP2 / RGA3 之后的视频处理节点）：解码之后归属到**该引擎**队首的作业，现场（故障地址、种类、读写、肇事作业的值与读回诊断的现场）拷进该引擎自己的字段，复位也排给该引擎。一个引擎的故障与复位不影响另一个引擎正在执行的作业。

| 项 | 引擎 0（vdec0） | 引擎 1（AV1） | 引擎 2（编码核 0） | 引擎 3（vdec1） |
|---|---|---|---|---|
| 故障寄存器 | 两组 IOMMU 的 `INT_STATUS`、`PAGE_FAULT_ADDR`、`STATUS` | VSI IOMMU 的 `0x384`、`0x380` | 两组 IOMMU 的同一组寄存器（组窗口 +0x00 与 +0x40） | 两组 IOMMU 的同一组寄存器（vdec1 的组窗口） |
| 故障的读回诊断 | 第 2 版的影子目录与 GPU 页表 | VSI 的影子 PTA 页、目录项、页表项与 GPU 页表 | 与引擎 0 共用每进程那一份第 2 版影子页表，读法相同 | 与引擎 0 共用每进程那一份第 2 版影子页表，读法相同 |
| 上报的载荷 | `DmaPageFaulted`，节点序 1、引擎序 0 | `DmaPageFaulted`，节点序 2、引擎序 0 | `DmaPageFaulted`，编码节点的节点序、引擎序 0 | `DmaPageFaulted`，节点序 1、引擎序 0（与 vdec0 同一个节点） |
| 判定（`RkgVidPfAction`、`RkgVidPfShouldMap`） | 同一个纯函数，`WaitEnd` 为 0 | 同一个纯函数，`WaitEnd` 为 0 | 同一个纯函数，`WaitEnd` 为 1（时机见"编码核"一节） | 同一个纯函数，`WaitEnd` 为 0 |
| 现场与计数 | `Eng[0]` | `Eng[1]` | `Eng[2]` | `Eng[3]` |
| 故障之后什么时候复位 | 上报之后立即 | 上报之后立即 | 等硬件看门狗或软件超时结束作业再复位 | 上报之后立即 |
| 故障时的中断屏蔽 | ISR 把两组 `INT_MASK` 写 0、不发"页错误已处理" | VSI 没有屏蔽寄存器 | 同引擎 0 | 同引擎 0（vdec1 的两组） |

- 第 2 版 IOMMU 的故障（引擎 0、引擎 2 与引擎 3）：ISR 认领页错误时先把这个 IOMMU 两组的 `INT_MASK` 写 0，再清 TLB，不发"页错误已处理"，与厂商的页错误回调同一次序：回调在中断里经 `rockchip_iommu_mask_irq` 屏蔽各组，随后 `rk_iommu_irq` 读到屏蔽为 0 就不发命令 5 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:715-738][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:1542-1552]`。IOMMU 停在页错误状态、不再反复报同一个错误；复位重新打开分页之后，引擎 0 与引擎 3 由动作清单的 MASK 步、引擎 2 由 `RkgVidVencReset` 的末步、引擎 5、6 与 7～10 由 `RkgVidV121MaskOn`、`RkgVidJpgdMaskOn` 与 `RkgVidJpege<n>MaskOn`、引擎 11 与 12 由 `RkgVidRga3<n>MaskOn` 写回屏蔽。没有在执行的作业时（不会有硬件超时把它结束）DPC 排一次页错误那一档的复位，否则屏蔽一直为 0、之后的页错误不再上报。
- 引擎 1 的故障同样送出 `DMA_PAGE_FAULTED`（节点序 2），载荷的字段与引擎 0 相同，只是栅栏号的单调性看 `Eng[1].VidLastFence`。VSI 的三个状态位不区分种类与读写方向：`RkgVidVsiFault` 把低 3 位原样记为种类、`0x380` 的读数为故障地址，`Write` 恒 0。
- 归属用的"本应有没有映射"的判定与故障的计数也各引擎一份：`Eng[i]` 的 `VidPfRange`、`VidPfFenceRaised` 等只在那一份上累加。节点序按引擎查节点表（`RkgVidJobNodeOfEngine`：引擎 0 与引擎 3 → 节点 1，引擎 1 → 节点 2，引擎 2 → 编码节点的节点序）。
- 十三个引擎走同一段代码（`driver/vdec.c` 的 `vidJobDpcRun`，`driver/vid_reset.c` 的 `vidPfScene`、`vidPfReport`）。按引擎不同的部分都在引擎描述里：故障解码、页目录寄存器的读回、页错误行与事件的状态字段、时机（`PfWaitEnd`）、没有作业时要不要复位（`PfMasked`：ISR 屏蔽了中断的引擎要复位才能重新打开）与各行的行文。
- 两引擎节点（节点 1 的 vdec1 在运行）：两个引擎的页错误共用节点 1 的上报器与上报表。肇事作业的完成还没有按提交次序报出时（先提交的作业正在另一引擎上执行、还没有结果），页错误上报推迟（`RkgVidMcPfReady`），故障作业成为上报表表头之后才上报；推迟中的现场与完成路径的补报在上报表锁内判完"取不取"并清"待上报位"，两边不会一个清 0、一个又置 1；两个核的页错误都推进节点 1 的同一个 `VidLastFence`（存在主引擎）。见[两核调度的设计](../../engine/multicore/design.md)的 `VID-ENG-MCORE-FAULT`。

## 编码核（引擎 2）

编码核 0 的两组 IOMMU 与 vdec0 同一版、同一套寄存器（组基址在编码核的 IOMMU 组窗口 +0x00 与 +0x40），每组各有一路中断，共三路进 GPU 的同一个 ISR。故障的种类、读写方向与地址由同一对函数解出（`RkgVidMmuFault`），归属到引擎 2 队首那个作业的进程与上下文；读回诊断与 vdec0 相同（影子目录项、它指向的页表项、GPU 页表的叶描述符），因为编码核与 vdec0 共用每进程那一份第 2 版的影子页表。

与 vdec0 的差别是处理的**时机**：故障的这一刻不复位。照厂商的做法，编码核的页错误在 ISR 里把两组的 `INT_MASK` 写 0、不发"页错误已处理"（同一个故障不会反复进 ISR，`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:3053-3088]`），DPC 记录归属与现场，作业继续执行到硬件看门狗（`0x02C` 的 bit8）或 2 秒的软件超时为止，之后才复位；页错误在复位清队列、上报完成之后上报。编码核没有单独的强制复位，中途拉复位线会把还在写码流的单元停在未知状态（[超时与单引擎复位](../../engine/engine-reset/design.md)的"编码核的页错误"）。

| 情况 | 做什么 |
|---|---|
| 第一次故障，队首有正在执行的作业，本引擎没有在复位 | 记录归属与现场（故障地址、组、种类、读写、栅栏号、进程号、上下文、影子目录、GPU 页表根、两组 `DTE_ADDR` 的读回）、写一行 `E`（两组 `INT_MASK` 已由 ISR 写 0）、输出一次 `VideoMmuFault` 事件；不复位 |
| 已经判过故障的作业、看门狗（bit8）到了 | 把作业摘出队列、按失败上报完成（判定名 `timeout`），再排一次页错误那一档的复位：先定论失败、再复位，页错误在复位清队列之后上报 |
| 已经判过故障的作业、另一个组又报故障 | 只计数（`Eng[2]` 的 `VidPfDuringReset`），不改屏蔽、不读寄存器 |
| 复位期间（含等看门狗的那一段）到达的故障 | 只计数，不读也不写任何 MMIO：`RkgVidVencReset` 进入时已经清"编码在运行"，ISR 因此不读编码核的窗口 |
| 没有正在执行的作业 | 只写日志与计数，不报告（没有可填的栅栏号）；有页错误位时排一次复位，重新打开分页并写回两组屏蔽 |
| 软件超时（2 秒）先到 | 超时的复位体按超时收尾（写一行 `E`、按失败上报完成），再复位；这一次复位也报页错误（现场已经记下，复位之后没有别人再报它） |

- 判定写成纯函数 `RkgVidPfAction`（`driver/video_rst_calc.h`，四个引擎共用）：入参是时机（`WaitEnd`，编码核为 1）、"队首有正在执行的作业"、本引擎的"复位待处理"、故障种类、队首带不带"已判故障"、本次状态读数的硬件超时位（编码核是 `0x02C` 的 bit8）；出参是动作（不动作、只记日志、只计数、记录现场、收尾并复位）。单测按同一张表核对。
- 看门狗那一次中断不带 IOMMU 读数：两组的屏蔽在第一次故障时已写 0，之后的中断只有 `0x02C`。因此已判故障的作业遇到 bit8 时，即使这一次没有故障种类也收尾；厂商同样在错误中断（含看门狗位）里结束任务，与 IOMMU 无关 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:151-154][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1789-1795]`。复位期间到达的看门狗位不收尾，交给复位。
- 屏蔽写在 ISR（`driver/video_hw.c` 的 `RkgVidMmuIsrGroup`，vdec0 与编码核共用）：两组的 `INT_MASK`（组基址 + 0x1C：编码核组 0 是 0x01C、组 1 是 0x05C）写 0，与打开分页的第 6 子步同一个值。
- 复位的日志行：`video: venc page fault group <G> addr ...`、`video: venc page fault reported: ...`、`video: venc job <F> ended by the hardware watchdog after a page fault ...`、`video: venc page fault walk: ...`（读回诊断）。
- 故障之后作业还留在队首的那 2 秒里，进程可能销毁、影子页表可能还回表页缓存：读回诊断读到的可能是已经归还、甚至已经分给别人的页，判定可能报出表不一致。与 AV1 的 VSI 影子同一情形（扣留只由引擎 0 的清队列做）。

## VEPU121 四核（引擎 7～10）

四个核各有一组同版的 IOMMU（核 n 的组在核窗口 `+0x800`），每核一路中断进 GPU 的同一个 ISR。故障的种类、读写方向与地址由同一对函数解出（`RkgVidMmuFault`），读数取该核的 ISR 记下的存根；归属到本核引擎队首那个作业的进程与上下文；读回诊断与 vdec0 相同（四个核与 vdec0 共用每进程那一份第 2 版的影子页表）。

与编码核 0 的时机相同：故障的这一刻不复位。照厂商 `mpp_vepu2.c` 的 `vepu_iommu_fault_handle`，ISR 先撤本核的电平线、再屏蔽本核那一组的 `INT_MASK`（写 0、不发"页错误已处理"，同一个故障不会反复进 ISR），DPC 记录归属与现场，作业继续执行到硬件超时（`0x1B4` 的 bit6）或 2 秒的软件超时为止，之后才复位；页错误在复位清队列、上报完成之后上报。某个核的复位只动它自己的一组与一根复位线，其余三核与 VDPU121、rkjpegd 不受影响。

| 情况 | 动作 |
|---|---|
| 第一次故障，队首有正在执行的作业，本核没有在复位 | 记录归属与现场（故障地址、组、种类、读写、栅栏号、进程号、上下文、影子目录、GPU 页表根、本核一组 `DTE_ADDR` 的读回）、写一行 `E`（本核一组的 `INT_MASK` 已由 ISR 写 0）、输出一次 `VideoMmuFault` 事件；不复位 |
| 已经判过故障的作业、该组又报故障 | 只计数，不改屏蔽、不读寄存器；本核硬件超时位（`0x1B4` 的 bit6）到达时收尾 |
| 复位期间（含等超时的那一段）到达的故障 | 只计数，不读也不写任何 MMIO：复位入口进入时已经清"本核在运行"，ISR 因此不读本核的窗口 |
| 没有正在执行的作业 | 只写日志与计数，不报告（没有可填的栅栏号）；有页错误位时排一次本核的复位，重新打开分页并写回屏蔽 |

- 判定与编码核 0 同一个纯函数 `RkgVidPfAction`（`WaitEnd` 为 1）；屏蔽写在 ISR（`RkgVidMmuIsrGroup` 的组基址表按核填，两组各填一项、都指本核的 `+0x800`）。
- 复位的日志行：`video: jpe<n> page fault ...`、`video: jpe<n> page fault reported: ...`、`video: jpe<n> job <F> ended by the hardware watchdog after a page fault ...`（行首带核号，与 `VID-PLAT` 的单元日志同一套）。

## RGA3 两核（引擎 11、12）

两个核各有一组同版的 IOMMU（核 n 的组在本核窗口 `+0xF00`），每核一路中断进 GPU 的同一个 ISR。故障的种类、读写方向与地址由同一对函数解出（`RkgVidMmuFault`），读数取该核的 ISR 记下的存根；归属到本核引擎队首那个作业的进程与上下文；读回诊断与 vdec0 相同（两核与 vdec0 共用每进程那一份第 2 版的影子页表）。

与 vdec0 的时机相同、与编码核和 VEPU121 不同：故障的这一刻立即复位本核，不等作业结束。RGA3 没有硬件超时中断（厂商寄存器头的中断位里没有超时位），等作业自然结束只能等 2 秒的软件超时；照厂商 IOMMU 故障回调的做法，故障时立即软复位单元、不等作业结束 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_iommu.c:224-253]`。本驱动的立即复位走引擎的复位工作项：先做厂商的软复位，此时 IOMMU 一组仍停在页错误上；之后关闭分页时先写命令 5 放掉停住的那一笔，再强制复位并重新打开分页。次序与厂商相同（厂商的 IOMMU 中断处理先调回调做软复位，回调返回之后才写 `ZAP_CACHE` 与 `PAGE_FAULT_DONE`），见[复位的设计](../../platform/reset/design.md)的 RGA3 两核一节与[超时与单引擎复位](../../engine/engine-reset/design.md)。ISR 先处理 IOMMU 一组、再读 `INT_RAW`，页错误位（`INT_RAW` 的 bit1）在引擎描述的错误掩码里，判定先判页错误；`PfMasked` 为真，没有作业的页错误也要复位一次，重新打开分页并补写本核的屏蔽。

| 情况 | 动作 |
|---|---|
| 第一次故障，队首有正在执行的作业，本核没有在复位 | 记录归属与现场（故障地址、组、种类、读写、栅栏号、进程号、上下文、影子目录、GPU 页表根、本核一组 `DTE_ADDR` 的读回）、写一行 `E`（本核一组的 `INT_MASK` 已由 ISR 写 0）、输出一次 `VideoMmuFault` 事件；立即排本核的复位 |
| 复位期间到达的故障 | 只计数，不读也不写任何 MMIO：复位入口进入时已经清"本核在运行"，ISR 因此不读本核的窗口 |
| 没有正在执行的作业 | 只写日志与计数，不报告（没有可填的栅栏号）；有页错误位时排一次本核的复位，重新打开分页并写回屏蔽 |

- 判定与其它引擎同一个纯函数 `RkgVidPfAction`（`WaitEnd` 为 0）；屏蔽写在 ISR（`RkgVidMmuIsrGroup`，RGA3 的组基址表按核填、每项都指本核的 `+0xF00`）。
- 一个核的故障只复位它自己：两核对系统合报一个节点，但页错误的现场、上报与复位都按引擎分开，另一核正在执行的作业与它的计时器、现场都不动。
- 复位的日志行：`video: rga<n> page fault ...`、`video: rga<n> page fault reported: ...`（行首带核号）；没有"硬件看门狗结束作业"一行（`PfWaitEnd` 为假，页错误之后立刻复位）。

## IEP2（引擎 13）

IEP2 有一组同版的 IOMMU（本单元窗口 `+0x800`），与单元共用一路中断（SPI 117、GSIV 149）进 GPU 的同一个 ISR。故障的种类、读写方向与地址由同一对函数解出（`RkgVidMmuFault`），读数取 ISR 记下的存根（`IrqIep2Status`、`IrqIep2Iova`）；归属到本引擎队首那个作业的进程与上下文；读回诊断与 vdec0 相同（与 vdec0 共用每进程那一份第 2 版的影子页表）。

与编码核同一支、与 vdec0 和 RGA3 不同：故障的这一刻不复位，作业继续执行到硬件超时（每个作业都写了 `0x83FFFFFF` 的 `TIMEOUT_CFG`），之后按失败上报并复位。依据是厂商的故障回调在屏蔽 IOMMU 中断之后只记一次复位请求、作业仍然等中断结束 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:875-900、:666-696]`。描述的 `PfMasked` 与 `PfWaitEnd` 都为真，ISR 屏蔽这一组的中断，没有作业的页错误也要复位一次。

| 情况 | 动作 |
|---|---|
| 第一次故障，队首有正在执行的作业，本引擎没有在复位 | 记录归属与现场（故障地址、组、种类、读写、栅栏号、进程号、上下文、影子目录、GPU 页表根、这一组 `DTE_ADDR` 的读回）、写一行 `E`（一组的 `INT_MASK` 已由 ISR 写 0）、输出一次 `VideoMmuFault` 事件；作业留在队首等硬件超时，超时之后按失败上报并排复位 |
| 复位期间到达的故障 | 只计数，不读也不写任何 MMIO：复位入口进入时已经清"在运行"，ISR 因此不读本单元的窗口 |
| 没有正在执行的作业 | 只写日志与计数，不报告（没有可填的栅栏号）；有页错误位时排一次本引擎的复位，重新打开分页并写回屏蔽 |

- 判定与其它引擎同一个纯函数 `RkgVidPfAction`（`WaitEnd` 为 1）；屏蔽写在 ISR（`RkgVidMmuIsrGroup`，组基址表两项都指 `0x800`，与 VDPU121、rkjpegd 的同一写法）。
- 复位的日志行：`video: iep2 page fault group ...`、`video: iep2 job <F> ended by the hardware timeout after a page fault ...`、`video: iep2 page fault reported: ...`（`PfWaitEnd` 为真，因此有"硬件超时结束作业"一行）。

## 归属

故障地址本身不带作业信息，归属依靠**那个引擎**队列里正在执行的作业：

| 情况 | 归属 |
|---|---|
| 队列里有正在执行的作业 | 该作业的进程、上下文、提交栅栏号 |
| 没有正在执行的作业 | 不归属到作业，日志写"没有正在执行的作业"，不报告页错误 |
| 故障来自上一次复位之前的作业 | 不归属，日志写"复位之前的故障"，不报告页错误 |

- 不归属到作业时不上报：`FaultedFenceId` 没有可填的值，上报之后系统会按 `FENCE_INVALID` 处理并抬该节点的完成值（引擎 0 是节点 1，引擎 1 是节点 2），反而可能让一个正常作业被当成失败。日志与计数保留，查明原因靠它。
- 归属用的进程指针在 DPC 里取好并拷成值（进程对象可能在复位期间销毁），与[故障与恢复](../../../kmd/recovery/page-faults/design.md)的现场快照做法相同。
- 影子页表在这一步只用来判断这一段本应有没有映射：本应有而缺失说明页表被改写之后没有同步，写一行 `W` 级日志；本就不该有（预留区、`0xFFE00000` 以上）说明用户态给了越界的地址，写一行 `W` 级日志。两种都按页错误上报，系统的处理相同。引擎 1 用 VSI 的影子 PTA 页与目录，范围条件与引擎 0 相同（IOVA 是 32 位，4 GiB 以上不会出现）。
- `0xFFE00000` 以上是 SRAM 行缓冲的两个窗口（见 [SRAM 行缓冲](../sram-rcb/design.md)的"窗口内的页错误"）。作业带替换标志时，落在本核窗口 1 MiB 跨度里的故障写一行 `W` 给出窗口名、故障地址、窗口的 IOVA 与长度、末尾地址：地址不小于末尾时是行缓冲越过了本核 SRAM 的末尾（那里没有映射，写不进另一个核的 SRAM），小于末尾时是窗口的某一页没有映射。上报、复位与 `VidPfRange` 的计数不变。

## 上报的字段

按软件调度的 `DmaPageFaulted` 上报，节点序取肇事引擎的节点序（引擎 0 是 1，引擎 1 是 2）。视频节点在硬件调度打开时（混合调度）也走驱动的软件调度，因此不需要 `HWQUEUE_PAGE_FAULTED`。

| 字段 | 填入 |
|---|---|
| `FaultedFenceId` | 肇事作业的提交栅栏号；不低于该节点的最后上报值 |
| `FaultedVirtualAddress` | `PAGE_FAULT_ADDR` 的最近读数 |
| `FaultedProcessHandle` | 肇事作业的进程句柄（`hDxgkProcess`） |
| `PageFaultFlags` | 写访问加 `WRITE`；找不到肇事作业时不报告，因此不置 `FENCE_INVALID` |
| `NodeOrdinal`、`EngineOrdinal` | 肇事引擎的节点序（1 或 2）、0 |
| `PageTableLevel` | 0（叶级，影子页表只有叶级的页表项） |
| `FaultErrorCode` | `{IsDeviceSpecificCode = 0, GeneralErrorCode = DXGK_GENERAL_ERROR_PAGE_FAULT}` |
| `FaultedPrimitiveAPISequenceNumber` | `ULONGLONG_MAX` |
| `FaultedPipelineStage` | `DXGK_RENDER_PIPELINE_STAGE_UNKNOWN`（0） |
| `FaultedBindTableEntry` | `UINT_MAX` |

不置 `ADAPTER_RESET_REQUIRED`、`ENGINE_RESET_REQUIRED` 与 `FATAL_HARDWARE_ERROR`：本模块自己复位视频引擎，系统侧的后续动作由 dxgkrnl 决定。这与 3D 的做法一致。

## 栅栏号的单调性

系统的完成值按节点维护：它收到页错误通知时先按 `FaultedFenceId` 把节点 1 的完成值抬上去，之后驱动再报告更小的编号就判 `0x119` 子类型 1。

| 规则 | 做法 |
|---|---|
| 每个视频节点自己记最后上报值 | `Eng[i]` 的 `VidLastFence`，每次上报完成与页错误都推进它 |
| 肇事栅栏号低于最后上报值 | 改报告最后上报值，并写一行 `W` 级日志，只写第一次。"低于"按 32 位栅栏号的回绕比较，最后上报值为 0 时不改报（与 0 号节点的页错误上报同一口径） |
| 复用 3D 的判定函数 | 不复用：`driver/wddmif.h` 的 `RkgFenceReportFaulted` 与 `RkgFenceReportCompleted` 只看节点 0 的值 |

节点 1、节点 2 的最后上报值与节点 0 的分开维护：三个节点各有自己的完成序列，混在一起会让一个节点的正常推进挡住另一个节点。每个节点一份，存在该节点主引擎的 `VidLastFence`（每节点上报器按节点表取主引擎）：节点 1 的两个引擎（vdec0 与 vdec1）共用它，两个引擎的上报按提交次序排在上报表里；节点 2 与编码节点各只有主引擎。引擎号与节点序的换算见 `RkgVidJobNodeOfEngine`。

## 与复位和抢占的顺序

| 时序 | 处理 |
|---|---|
| 页错误与作业完成同时发生 | 先报告完成，再报告页错误：完成已经发生，页错误的作业是同一件 |
| 页错误与超时同时到达 | 先处理页错误（原因明确），超时不再单独上报 |
| 复位进行中又有页错误 | 记日志与计数，不再上报、不再复位 |
| 抢占请求与页错误同时 | 先应答抢占，再报告页错误 |

## 并发与加锁

| 位置 | IRQL | 规则 |
|---|---|---|
| 故障寄存器的读取与清源 | `DIRQL` | 按固定顺序，不等待、不分配、不写日志；故障地址与状态先到先留（见本表下面的一条） |
| 解码与归属 | `DISPATCH` | 持**本引擎**的 `VidJobLock` 取队首作业，拷成值之后释放锁 |
| 记录现场 | `DISPATCH` | 两引擎节点持节点的上报表锁 `GPU_VIDEO.McNode[节点序].Lock`（调用点已放掉 `VidJobLock`）；锁内只判"有没有现场"、只拷贝；单引擎节点不取锁 |
| 上报 | `PASSIVE` | 经每节点上报器 `RkgReportPageFaulted`：在该节点的上报锁 `GPU_DEVICE.ReportLock[节点序]` 内判单调、经 `RkgNotifyInterrupt` 的同步例程上报、推进该引擎的 `VidLastFence` |
| 复位 | `PASSIVE` | 持 `CtlLock`，与[超时与单引擎复位](../../engine/engine-reset/design.md)同一条路径（每个引擎一份复位标志） |

- 归属用的作业信息在 DPC 里拷成值（进程指针、进程号、上下文指针、栅栏号、进程句柄），上报在锁外进行：从 DPC 到上报之间进程可能销毁，指针活不到那时。
- 页错误的处理与复位不并发：本引擎的复位开始时清它自己的"页错误待处理"标志，复位完成之后到达的故障属于下一个作业。另一个引擎的"页错误待处理"与复位都不受影响。
- 故障地址与状态先到先留（第 2 版 IOMMU 的每一组一份）：一组连续两次中断时，第二次的 ISR 可能早于 DPC 取走第一次的读数。待处理位里已经有页错误位时，ISR 不再重读 `PAGE_FAULT_ADDR` 与 `STATUS`，保留第一次的那一份——这两个读数是上报给系统的故障地址与读写标志，不只用于日志。被挡下的那一次照常清源、照常并位；判定是 `RkgVidMmuIsrKeepScene`（`driver/video_life_calc.h`）。
- 现场先到先留：本引擎已经有一份现场等着上报时，新的一次故障不覆写它，只计一次 `VidPfDropped` 并在第一次写一行 `W`。等着的那一份可能是推迟中的（两引擎节点的上报次序未到它），所以"有没有现场"与"能不能取"在同一段临界区里判完（`RkgVidPfTakeVerdict`，`driver/video_mcore_calc.h`）：分开判时，清 0 与判据之间有一段间隙，完成路径在这段间隙里读到 0 就不补报，现场一直留到下一次复位才报。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 上报节点 1 的 `DMA_PAGE_FAULTED` | 视频节点在混合调度下也走驱动的软件调度，系统的软件调度路径认识这个通知 | 照 3D 在硬件调度下上报 `HWQUEUE_PAGE_FAULTED` | [故障与恢复](../../../kmd/recovery/page-faults/design.md) |
| 故障的归属、现场与计数按引擎各一份 | 一次故障由读那几组寄存器的引擎引起：归属到另一个引擎的队首会报错栅栏号，并让那个引擎替它复位 | 一套设备级的现场，两个引擎共用 | [超时与单引擎复位](../../engine/engine-reset/design.md)的"按引擎" |
| 引擎 1 的故障也上报 `DMA_PAGE_FAULTED`，节点序 2 | 节点 2 的作业已经执行，页错误必须让系统按栅栏号推进并让用户态知道哪一帧失败；只计数会让进程的等待停在那个栅栏上 | 引擎 1 的故障只写日志与计数（在它的作业路径接入之前） | `driver/vid_reset.c` 的 `vidPfReport` |
| 节点 1 自己维护最后上报值 | 两个节点的完成序列各走各的，共用一处会互相挡住 | 复用 `RKG_DEVICE.LastCompletedFenceId` | [调度与提交 › 完成上报与栅栏](../../../kmd/scheduling/fences/design.md) |
| 找不到肇事作业时不报告页错误 | `FaultedFenceId` 没有可填的值，上报之后会抬节点 1 的完成值，可能把一个正常作业判成失败 | 按 `FENCE_INVALID` 上报 | [故障与恢复](../../../kmd/recovery/page-faults/design.md) |
| 上报在 `PASSIVE` 的工作项里 | 要经同步例程调用 `DxgkCbNotifyInterrupt` | 在 DPC 里上报 | `driver/report.c` 的 `RkgNotifyInterrupt` 写法 |
| 页错误之后由本模块复位，不等硬件超时 | 故障地址可能是单元的写指针或参考帧指针，不复位则后续作业重复触发同一故障。厂商的做法是页错误时先屏蔽 IOMMU 中断以避免重复触发，作业一直执行到硬件超时，再由超时路径复位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:486-487][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:708-715]`；那一段要等一个硬件超时才结束，本驱动改成上报之后立刻走[单引擎复位](../../engine/engine-reset/design.md) | 只让这一个作业失败，或照厂商等硬件超时 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:486-487]` |
| 不置三个复位位 | 本模块自己复位视频引擎；置了会让系统再做一次整卡恢复 | 置 `ENGINE_RESET_REQUIRED` | [故障与恢复](../../../kmd/recovery/page-faults/design.md) |
| 编码核的故障不在这一刻复位：屏蔽两组、等看门狗或软件超时 | 编码核没有单独的强制复位，故障时厂商把该 IOMMU 两组的中断屏蔽，作业执行到硬件看门狗之后由超时路径复位；中途拉复位线会把还在写码流的单元停在未知状态。屏蔽之后该组不再反复进 ISR，日志与计数按第一次的现场给出 | 与 vdec0 一样上报之后立刻复位 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:3053-3088]`、`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iommu.c:486-487]` |
