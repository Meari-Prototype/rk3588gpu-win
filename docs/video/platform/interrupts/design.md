# 中断分派的设计

本文件写视频的二十七路中断怎么登记、其中二十七路（vdec0 的两路、AV1 的两路、编码核 0 的三路、编码核 1 的三路、vdec1 的两路、VDPU121 的两路、rkjpegd 的两路、VEPU121 四核的八路、RGA3 两核的两路与 IEP2 的一路）怎么在 ISR 里读寄存器并写什么、DPC 写什么日志与计数、"视频在运行""AV1 在运行""编码在运行""编码核 1 在运行""vdec1 在运行""VDPU121 在运行""rkjpegd 在运行""RGA3 核 n 在运行"与"IEP2 在运行"九个标志与屏蔽（或分页）的先后，以及这些选择的理由。VEPU121 的八路按核各有一个分支，RGA3 的两路按核各有一个分支，IEP2 的一路有一个分支（每路同时服务单元与它的 IOMMU）。寄存器的偏移与中断位见 [platform.md](../platform.md)、[瑞芯微 IOMMU 第 2 版的硬件事实](../../iommu/rk-iommu/platform.md)与 [Verisilicon IOMMU 1.2 的硬件事实](../../iommu/vsi-iommu/platform.md)。

## 概述

视频单元有二十七路电平中断：vdec0 的解码核（SPI 95，GSIV 127）、vdec0 的 IOMMU（SPI 96，GSIV 128）、AV1 解码器（SPI 108，GSIV 140）、AV1 的 VSI IOMMU（SPI 109，GSIV 141）、编码核 0/1 与它们各自的 IOMMU 组（SPI 101/99/100/104/102/103，GSIV 133/131/132/136/134/135），vdec1 的解码核与它的 IOMMU（SPI 97/98，GSIV 129/130，接在编码核之后），VDPU121 的解码器与它的 IOMMU（SPI 119/118，GSIV 151/150）、rkjpegd 与它的 IOMMU（SPI 129/130，GSIV 161/162，接在 VDPU121 之后）、VEPU121 四个核与各自的 IOMMU（SPI 122/121、124/123、126/125、128/127，GSIV 154/153、156/155、158/157、160/159，接在 rkjpegd 之后）、RGA3 两个核（SPI 114/115，GSIV 146/147，接在 VEPU121 之后；每路同时是该核与它的 IOMMU 的中断）、IEP2（SPI 117，GSIV 149，接在 RGA3 之后；这一路同时是单元与它的 IOMMU 的中断）。二十七路都进 GPU 内核驱动的同一个 ISR 的判断链；每一路各有自己的分支，流程分别见下文各节。

| 位置 | 做什么 |
|---|---|
| 资源登记 | 把各路中断的 GSIV 与触发方式记进视频的资源信息，不进 GPU 的三路 `Irq[]`；登记数组共二十七项，现行表二十七路齐全 |
| ISR | 标志（"视频在运行""AV1 在运行""编码在运行""编码核 1 在运行"或"vdec1 在运行"）为真时读本单元的寄存器、清源、原子记位、排 DPC |
| DPC | 解码记下的位，写日志与计数；同一原因只写第一次 |
| 上电链（vdec0） | 打开分页时把两组 `INT_MASK` 写 0（固定值）；置标志之后由上电链末步打开页错误与总线错两位 |
| 下电链（vdec0） | 先屏蔽两位，再清标志，然后关闭分页与下电 |
| 上电链（编码核 0） | `0x020`、两组 `INT_MASK` 在置标志之前都为 0；置标志之后由上电链末步打开两组 `INT_MASK` 的两位 |
| 下电链（编码核 0） | 两组 `INT_MASK`、`0x020`、`0x024` 先写回，再清标志，然后关闭分页与下电 |
| 上电链（vdec1） | 打开分页时把两组 `INT_MASK` 写 0（固定值）；置标志之后由上电链末步打开页错误与总线错两位 |
| 下电链（vdec1） | 先屏蔽两位，再清标志，然后停单元（清引擎 3 的队列，按需复位）、关闭分页与下电 |
| 上电链（VDPU121） | 打开一组分页时把 `INT_MASK` 写 0（固定值）；置标志之后由上电链末步打开页错误与总线错两位 |
| 下电链（VDPU121） | 先屏蔽两位，再清标志，然后停单元（清引擎 5 的队列，按需复位）、关闭分页与下电、放两段的引用 |
| 上电链（rkjpegd） | 打开一组分页时把 `INT_MASK` 写 0（固定值）；置标志之后由上电链末步打开页错误与总线错两位 |
| 下电链（rkjpegd） | 先屏蔽两位，再清标志，然后停单元（清本引擎的队列，按需复位）、关闭分页与下电、放公共段的引用 |
| 上电链（IEP2） | 打开一组分页时把 `INT_MASK` 写 0（固定值）；链末先置标志、再建本引擎的超时定时器与复位工作项（`RkgVidRstInit`），最后打开中断（`INT_CLR` ← `0xFFFFFFFF`、`INT_EN` ← `0x33`） |
| 下电链（IEP2） | 先停超时定时器与复位工作项（`RkgVidRstDone`），再写一组 `INT_MASK` ← 0、关中断（`INT_EN` ← 0）；两笔都写成才清标志，然后停单元（`RkgVidEngPowerDownStop`）、关闭分页、还扣留（`RkgVidShadReleaseHeldEng`），最后下电与放两段的引用。任一笔屏蔽写不进时标志留到关闭分页成功之后再清 |

- 线中断的 `MessageNumber` 恒为 0，ISR 无法从参数知道是哪一路，因此每一路中断都进同一个 ISR，由各分支读自己的状态寄存器判断是否本单元的中断。
- 视频分支的位置与显示分支相同：在 `HwOn` 判断之前、显示分支之后（`driver/hw.c` 的 `RkgDxgkInterruptRoutine` 经回调表 `RKG_IRQ_SINKS` 的视频一项（`Domain[1]`）调 `RkgVidIsrAll`）。次序的唯一出处是 `driver/video_hw.c` 的两张单元次序表，各单元经单元描述的 `Isr`、`Dpc` 槽调用，`hw.c` 不点名调各单元：
  - ISR（`RkgVidIsrOrder`，11 项）：vdec0（`RkgVidIsr`）、AV1（`RkgVidAv1Isr`）、编码核 0（`RkgVidVencIsr`）、编码核 1（`RkgVidVenc1Isr`）、vdec1（`RkgVidVdec1Isr`）、VDPU121（`RkgVidV121Isr`）、rkjpegd（`RkgVidJpgdIsr`）、VEPU121（`RkgVidJpegeIsr`，一个分支循环四核）、RGA3 核 0 与核 1（`RkgVidRga3Isr` 的核 0、核 1，索引 24、25）、IEP2（`RkgVidIep2Isr`，索引 26）。每个分支都调，不因前面已认领而跳过：各分支自己清自己的电平源。
  - DPC（`driver/hw.c` 的 `RkgDxgkDpcRoutine` 在 `RkgDispDpc` 之后经回调表 `RKG_IRQ_SINKS` 的视频一项（`Domain[1]`）调 `RkgVidDpcAll`）：先调用作业模块的 `RkgVidJobDpc`（它取走 vdec0、vdec1、VDPU121、rkjpegd、VEPU121 四核、RGA3 两核与 IEP2 的待处理位并判定作业），再按 `RkgVidDpcOrder`（7 项）调用 `RkgVidDpc`、`RkgVidAv1Dpc`、`RkgVidVencDpc`、`RkgVidVenc1Dpc`、`RkgVidV121Dpc`、`RkgVidJpgdDpc`、`RkgVidJpegeDpc`。vdec1、RGA3 与 IEP2 没有单独的 DPC 入口，它们的待处理位只在 `RkgVidJobDpc` 里取走。
- ISR 只做读状态、清源、原子记位与排 DPC；解码、日志与计数在 DPC 里做。

## 资源登记

| 单元 | SPI | GSIV | 测试 ACPI 表的位置 | 触发方式 |
|---|---|---|---|---|
| vdec0 的解码核 | 95 | 127 | `_CRS` 中 vop 之后的第一路视频中断 | `Level`、`ActiveHigh`、`Exclusive` |
| vdec0 的 IOMMU | 96 | 128 | 紧随其后的一路 | 同左 |
| AV1 解码器 | 108 | 140 | 第 3 路视频中断 | 同左 |
| AV1 的 VSI IOMMU | 109 | 141 | 第 4 路视频中断 | 同左 |
| 编码核 0 | 101 | 133 | 第 5 路视频中断 | 同左 |
| 编码核 0 的 IOMMU 组 0 | 99 | 131 | 第 6 路视频中断 | 同左 |
| 编码核 0 的 IOMMU 组 1 | 100 | 132 | 第 7 路视频中断 | 同左 |
| 编码核 1 | 104 | 136 | 第 8 路视频中断 | 同左 |
| 编码核 1 的 IOMMU 组 0 | 102 | 134 | 第 9 路视频中断 | 同左 |
| 编码核 1 的 IOMMU 组 1 | 103 | 135 | 第 10 路视频中断 | 同左 |
| vdec1 的解码核 | 97 | 129 | 第 11 路视频中断（接在编码核之后） | 同左 |
| vdec1 的 IOMMU | 98 | 130 | 第 12 路视频中断 | 同左 |
| VDPU121 的解码器 | 119 | 151 | 第 13 路视频中断（接在 vdec1 之后） | 同左 |
| VDPU121 的 IOMMU | 118 | 150 | 第 14 路视频中断 | 同左 |
| rkjpegd | 129 | 161 | 第 15 路视频中断 | 同左 |
| rkjpegd 的 IOMMU | 130 | 162 | 第 16 路视频中断 | 同左 |
| VEPU121 核 0 | 122 | 154 | 第 17 路视频中断（接在 rkjpegd 之后） | 同左 |
| VEPU121 核 0 的 IOMMU | 121 | 153 | 第 18 路视频中断 | 同左 |
| VEPU121 核 1 | 124 | 156 | 第 19 路视频中断 | 同左 |
| VEPU121 核 1 的 IOMMU | 123 | 155 | 第 20 路视频中断 | 同左 |
| VEPU121 核 2 | 126 | 158 | 第 21 路视频中断 | 同左 |
| VEPU121 核 2 的 IOMMU | 125 | 157 | 第 22 路视频中断 | 同左 |
| VEPU121 核 3 | 128 | 160 | 第 23 路视频中断 | 同左 |
| VEPU121 核 3 的 IOMMU | 127 | 159 | 第 24 路视频中断 | 同左 |
| RGA3 核 0 | 114 | 146 | 第 25 路视频中断（接在 VEPU121 之后；同时是核 0 与它的 IOMMU 的中断） | 同左 |
| RGA3 核 1 | 115 | 147 | 第 26 路视频中断（同时是核 1 与它的 IOMMU 的中断） | 同左 |
| IEP2 | 117 | 149 | 第 27 路视频中断（接在 RGA3 之后；同时是单元与它的 IOMMU 的中断） | 同左 |

- 表中现有三十一路中断：job 124、mmu 125、gpu 126 进 `Irq[]`，vop 188 与二十七路视频中断 127、128、140、141、133、131、132、136、134、135、129、130、151、150、161、162、154、153、156、155、158、157、160、159、146、147、149 只登记资源信息 [GPU 设备节点的资源与方法](../../../install/acpi/gpu-node/reference.md)。视频中断按 vop 的做法登记：记下 GSIV、翻译后向量与触发方式，不进 `Irq[]`。合法的路数是 2、4、10、12、16、24、26、27（`driver/video_life_calc.h` 的 `RKG_VID_IRQ_RES_*`）。
- 登记的日志：先写一行路数，再按单元各写一行 `I`，每行都在内核日志的单行上限（512 字节，含行首时刻与换行）之内。十二路写在同一行时约 650 字符，超过上限，行尾几路被截掉，因此按单元拆开；最长的一行（编码核的三路）约 240 字符。只写资源表登记到的单元：只有 vdec0 一对的表写 vdec0 一行，vdec0 加 AV1 四路的表再写 AV1 一行，十路的表（没有 vdec1）再写两个编码核各一行，十二路的表再写 vdec1 一行，十六路的表再写 VDPU121、rkjpegd 各一行，二十四路的表再写 VEPU121 的四个核各一行，二十六路的表再写 RGA3 一个单元一行，二十七路的表再写 IEP2 一个单元一行。二十七路齐全时共 14 行：路数行写 `27 video interrupt(s) of 31 interrupt resource(s)`，其后是十三个单元各一行。路数为 0 时不写；路数不是 2、4、10、12、16、24、26、27 时说明表里遗漏了中断，只写一行 `W`，写出路数与最后一路的 GSIV，不写各单元。行的格式见[诊断与日志的参考](../diagnostics/reference.md)。

  | 单元 | 一行里的各路（索引） |
  |---|---|
  | `vdec0` | `vdec0`（0）、`iommu`（1） |
  | `av1` | `av1`（2）、`av1 iommu`（3） |
  | `venc0` | `venc0`（4）、`venc0 iommu0`（5）、`venc0 iommu1`（6） |
  | `venc1` | `venc1`（7）、`venc1 iommu0`（8）、`venc1 iommu1`（9） |
  | `vdec1` | `vdec1`（10）、`vdec1 iommu`（11） |
  | `vdpu121` | `vdpu121`（12）、`vdpu121 iommu`（13） |
  | `jpegd` | `jpegd`（14）、`jpegd iommu`（15） |
  | `jpe0` | `jpe0`（16）、`jpe0 iommu`（17） |
  | `jpe1` | `jpe1`（18）、`jpe1 iommu`（19） |
  | `jpe2` | `jpe2`（20）、`jpe2 iommu`（21） |
  | `jpe3` | `jpe3`（22）、`jpe3 iommu`（23） |
  | `rga3` | `rga3 core0 (unit and iommu)`（24）、`rga3 core1 (unit and iommu)`（25） |
  | `iep2` | `iep2 (unit and iommu)`（26） |

- VDPU121 的两路已接入 ISR 分支（见下文"VDPU121 的两路中断"一节）；rkjpegd 的两路与 VEPU121 的八路也各自接入（见下文两节）；RGA3 的两路按核各有一个分支（见下文"RGA3 的两路中断"一节）；IEP2 的一路同样接入 `RkgVidIep2Isr`（见下文"IEP2 的一路中断"一节），这一路同时是单元与它的 IOMMU 的中断（SPI 117，GSIV 149）。不上电的单元不会拉中断；万一来了，VDPU121、rkjpegd 与 IEP2 的分支因各自的"在运行"为假而不认领，VEPU121 的分支按核循环、只读"在运行"为真的核，`RkgDxgkInterruptRoutine` 不读其余单元的窗口，`HwOn` 为假时记 `IsrWhileOff`、为真时读 GPU 的三个 `INT_STAT` 都为 0 时记 `IsrNotOurs`，都返回 `FALSE`（不是本设备的中断）。
- vdec1 的上电链按它自己需要的路数判：视频中断不少于 `RKG_VID_IRQ_RES_VDEC1` 路（十二路，含 vdec1 的一对）时正常执行，十二路、十六路、二十四路、二十六路与二十七路的表都满足；少于十二路时整条不执行，写一行 `W`，写出实际路数与所需路数。
- VDPU121 的上电链按同一条做法判：不少于 `RKG_VID_IRQ_RES_VDPU121` 路（十四路，含它的一对）时正常执行，十四路、十六路、二十四路、二十六路与二十七路的表都满足；少于十四路（十路、十二路的旧表）时整条不执行、写一行 `W`，VDPU121 不上电。完整的 ACPI 表是十二路、十六路、二十四路、二十六路与二十七路，十四路只出现在判定里，不是一个完整的表。
- 不进 `Irq[]` 的原因：`Irq[]` 的三项带着 GPU 的屏蔽镜像与计数，供 `GpuSetMask`、`GpuReprogramMasks` 与 0x800 诊断使用；视频的屏蔽写在 IOMMU 的 `INT_MASK` 与 vdec0 的 `0x380` 里（AV1 的两路没有屏蔽寄存器，见下文"AV1 的两路中断"一节；编码核的屏蔽是它的 `0x020`、`0x024` 与两组 `INT_MASK`，见下文"编码核 0 的三路中断"一节），与 GPU 的三组屏蔽无关。
- 资源表里没有这些中断路时，中断的行为与现在相同，设备仍然正常启动；资源表里只有 vdec0 的两路（旧表）时，AV1 的分支因"AV1 在运行"为假而一笔寄存器都不读；只有 vdec0 与 AV1 的四路（并入编码核之前的表）时，编码核的六路没有登记，行为与那时相同；编码核 0 的三路没有登记，或"编码在运行"为假时，编码的分支同样一笔寄存器都不读；vdec1 的两路没有登记（十路齐全的表）时 vdec1 的上电链整条不执行（见[电源域与时钟的设计](../power-clock/design.md)的"vdec1 的上电链"一节），vdec1 不上电，它的分支因"vdec1 在运行"为假而一笔寄存器都不读。
- 各路的寄存器地址不随中断号来：vdec0 用窗口基址，两组 IOMMU 用窗口的 `+0x700` 与 `+0x740`，AV1 用它的解码器与 VSI 两块窗口基址，编码核 0/1 用各自窗口基址、它们的 IOMMU 组 0/1 在各自组窗口的 `+0x00` 与 `+0x40`。资源表只提供"有这些中断"这一事实。

## "视频在运行"标志

- 新字段，与 `HwOn` 并列，只在同步例程中修改：`RkgDxgkSynchronize` 包 `DxgkCbSynchronizeExecution`，回调在 `DIRQL` 执行、与 ISR 互斥。写法与 `GpuSetHwOn` 相同：置位前重新初始化 rundown，清零后等持有者离开。
- ISR 读它一次，为假时立即返回 `FALSE`，不读任何视频寄存器。
- 置位只在上电链的倒数第二步（打开屏蔽之前）；清零只在下电链的屏蔽之后。上电链与下电链都在 `PASSIVE_LEVEL`、持 `CtlLock`。
- 不把"分页已打开"当作可读的条件：分页状态在 ISR 里读不到，读它本身就是一次寄存器访问。

## ISR 的步骤

| 步 | 动作 | 说明 |
|---|---|---|
| 1 | 读"视频在运行"标志，为假时返回 `FALSE` | 不读视频寄存器 |
| 2 | 读 vdec0 的 function 段 `0x380` | 中断与状态位 |
| 3 | `0x380` 非 0 时写 `0x380` 为 0 | 撤掉电平线，同时清状态位 |
| 4 | 逐组读 `INT_STATUS` | 为 0 时本组没有中断 |
| 5 | 本组有中断时按[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"页错误与总线错误的读取与清除"执行 | 读 `PAGE_FAULT_ADDR`、`STATUS`（待处理位里已经有页错误位时不重读这两格：先到先留），写命令 4、命令 5、`INT_CLEAR` |
| 6 | 把 `0x380` 的读数与两组的 `INT_STATUS` 用原子操作并进待处理位 | 多路中断可能在不同 CPU 上并发进入 |
| 7 | 记到位的计数，调用 `DxgkCbQueueDpc`，返回 `TRUE` | 一个分支都没认领时返回 `FALSE` |

- 认领的判据：vdec0 的 `0x380` 非 0，或任一组的 `INT_STATUS` 非 0。两者都为 0 时不认领，交给后面的 GPU 三路判断。
- 清源的值取自刚读到的读数，不用常量：只清本次认领的位。
- ISR 中不写日志、不等待、不分配内存。
- 目前不提交作业，vdec0 的 `0x380` 在复位时已写 0，解码核的中断不会到来；第 2、3 步仍按表中的顺序执行，作业接入之后由作业启动的步骤打开状态位。

## DPC 的步骤

| 步 | 动作 |
|---|---|
| 1 | 用原子操作取走待处理位 |
| 2 | 解码 vdec0 的状态位：`0x380` 的 bit2～bit9，即就绪、总线、错误、超时、缓冲空、运动矢量错误、CABAC 完成、软复位就绪 |
| 3 | 解码两组的故障：`INT_STATUS` 的 bit0 页错误、bit1 总线错误；`STATUS` 的 bit5 读或写；`PAGE_FAULT_ADDR` 的 IOVA |
| 4 | 按原因写日志：同一原因只写第一次，之后只计数；原因变化时重写一行 |
| 5 | 计数并进诊断，日志与计数由[诊断](../diagnostics/README.md)（`VID-PLAT-DIAG`）暴露 |
| 6 | 下电时在 `I` 级的下电行里带上各计数 |

- 日志的键是"哪一组、哪种原因、读或写"，同一键再次出现时只加计数。原因：一个坏地址会被反复访问，逐次写行会让日志被重复行占满。
- 计数至少包括：解码核的各种状态位、两组的页错误、两组的写页错误、两组的总线错误。
- DPC 在 `DISPATCH` 执行；本模块的解码与日志不访问视频寄存器（ISR 已经读完并清源），因此不需要持 `HwRundown`。节点 1 接入之后 DPC 会启动作业、写视频寄存器，因此下电之前节点 1 上必须没有正在执行的作业（下电链在清标志之后清队列），见[作业执行与完成的设计](../../engine/jobs/design.md)。

## 屏蔽与标志的先后

| 时机 | 动作 | 说明 |
|---|---|---|
| 上电链：打开分页 | 两组 `INT_MASK` ← 0 | 打开分页的步骤表把这个值写死为 0 |
| 上电链：置标志 | 经同步例程置"视频在运行" | 之后 ISR 才会读视频寄存器 |
| 上电链：打开屏蔽 | 两组 `INT_MASK` ← 3（页错误与总线错误两位） | 标志已置，中断到来时 ISR 一定认领；打开分页写的 0 不变 |
| 下电链：屏蔽 | 两组 `INT_MASK` ← 0 | 先屏蔽，之后不会有新的视频中断 |
| 下电链：清标志 | 经同步例程清"视频在运行"，等持有者离开 | 在途的 ISR 已经读完并返回 |
| 下电链：其余 | 关闭分页、下电 | 寄存器仍可访问，读写通路仍在 |
| 复位入口（进入时标志为真） | 先把 `INT_MASK` 写 0，再经同步例程清标志，然后才写第一笔复位寄存器；复位成功后经同步例程置回标志，复位体的屏蔽补写再把 `INT_MASK` 写回两位 | 复位保持期间单元的寄存器不可访问，ISR 不得读窗口；vdec1、VDPU121、rkjpegd、VEPU121 四核与编码核的复位入口同一次序。屏蔽写 0 失败时不复位、标失效、标志保留 |

- 顺序不能交换：先打开屏蔽再置标志时，中断可能在标志为假期间到来，被 ISR 丢掉；先清标志再屏蔽时，屏蔽之前的最后一路中断会被丢掉。
- 上电链失败时按同样的顺序退回：先把 `INT_MASK` 写 0，再清标志（若已置），然后关闭分页与下电。写 0 失败时把清标志推到关闭分页之后：关闭分页的第 3 子步会再写一次 0，在此之前标志仍为真，持续到来的中断仍被 ISR 认领并清源，不会形成中断风暴。下电链的第 1、2 步同样处理。
- 全过程中不出现"中断已打开而 ISR 不认领"的状态：两组 `INT_MASK` 只有在上电链的最后一步才非 0。退回时屏蔽写 0 失败、关闭分页也失败的那一支是例外中的例外：那时标志保留、单元也不下电，ISR 继续认领并清源，不出现"标志为假而中断仍开着"。状态记为"失效"，设备重新启动之前不再上电。

## AV1 的两路中断

AV1 解码器（VDPU981，SPI 108，GSIV 140）与它的 VSI IOMMU（SPI 109，GSIV 141）是视频的另外两路电平中断，与 vdec0 的两路进同一个 ISR：AV1 的分支（`RkgVidAv1Isr`，`driver/video_av1_hw.c`）在 `RkgVidIsrOrder` 里排在 vdec0 的分支（`RkgVidIsr`）之后，`RkgVidAv1Dpc` 在 `RkgVidDpcOrder` 里排在 `RkgVidDpc` 之后。与 vdec0 的两路有三点不同：门控的标志是"AV1 在运行"（`Av1Running`）；VSI 没有屏蔽寄存器，"打开中断"靠标志与分页的先后；中断源的位面不同（vdec0 的 `0x380` 与两组 `INT_STATUS` 换成 swreg1 与 VSI 的 `0x384`）。认领的判据、位定义、解码项的名称与日志级别、先后状态的书面形式在 `driver/video_av1_calc.h`（`RkgVidAv1IrqClaim`、`RkgVidAv1StBits`、`RkgVidAv1StName`、`RkgVidAv1StLevel`、`RkgVidAv1IrqOrderStep`）。

### 标志

- "AV1 在运行"（`GPU_VIDEO` 的 `Unit[RKG_VID_UNIT_AV1].Running`）与"视频在运行"同一写法：只在同步例程里改（三个单元同一个 `RkgVidUnitSetRunning` 经 `RkgDxgkSynchronize`，中断没有连上时直接改），ISR 读它一次，为假时立即返回 `FALSE`，不读任何 AV1 与 VSI 的寄存器。
- 置位只在 AV1 上电链的末步（打开分页并清过 VSI 的 `0x384` 之后）；清零只在 AV1 下电链清完引擎 1 的队列之后（关闭分页之前）。上电链与下电链都在 `PASSIVE_LEVEL`、持 `CtlLock`。
- 不用电源状态字段（`Av1On`）当门控：它管"下电链要不要先关 AV1"，语义与"寄存器此刻可读"不同；与 vdec0 不把"分页已打开"当条件的理由相同。

### ISR 的步骤

| 步 | 动作 | 说明 |
|---|---|---|
| 1 | 读"AV1 在运行"标志，为假（或两块窗口没有映射齐）时返回 `FALSE` | 不读 AV1 与 VSI 的寄存器 |
| 2 | 读解码器窗口的 swreg1（`0x004`） | 启动与中断状态 |
| 3 | bit8 或 bit12～bit18 任一为 1 时写 swreg1 ← 0 | 撤掉电平线。厂商的 ISR 读 `0x004` 后写 0，主线写 swreg1 ← 0 |
| 4 | 读 VSI 的 `0x384`，`& 7` 非 0 时读 `0x380` 记故障 IOVA、写 `0x384` ← 0 | VSI 的中断状态占低 3 位，含义没有资料，原样记下 |
| 5 | 把 swreg1 与 `0x384` 的读数用原子操作并进待处理位 | 两路中断可能在不同 CPU 上并发进入 |
| 6 | 计数，调用 `DxgkCbQueueDpc`，返回 `TRUE` | 两个源都没有认领时返回 `FALSE`，交给后面的 GPU 三路判断 |

- 认领的判据：swreg1 的 bit8（原始中断位）或 bit12～bit18（完成与六个错误位）任一为 1，或 VSI `0x384` 的低 3 位非 0。两者都为 0 时不认领。
- swreg1 的位含义：bit8 是原始中断位，厂商驱动称为 `DEC_INT_RAW` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:47]`；bit12 是完成，bit13～bit18 依次是总线错、缓冲空、ASO 错、码流错、slice、超时 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:40-46]`。厂商驱动的错误掩码是 `0x7E000`（bit13～bit18），任一置起即请求复位；bit8 与 bit12 不在掩码里 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:195][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:677-678]`。同族的 Hantro G2 解码核把同一位置的 bit8 定为中断请求位，中断处理在它为 0 时判"不是本单元的中断"，为 1 时再看完成位与各错误位 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_g2_regs.h:24-35][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_g2.c:55-66]`。开发板实测：正常完成的作业 swreg1 = `0x00001100`（bit8 与 bit12），总线错误为 `0x00002109` 与 `0x00003101`（都含 bit8 与 bit13），bit8 在完成与总线错误时都置起。
- 清源写常量 0，与 vdec0 的"清源的值取自刚读到的读数"不同：swreg1 与 `0x384` 的清法都是整字写 0（两家 Linux 驱动的同一写法），没有"只清本次认领的位"的问题。
- ISR 中不写日志、不等待、不分配内存。
- 作业接入之后 AV1 会自己产生中断：完成位与 VSI 的页错误在作业执行期间到来。上电链把 swreg1 写 0，`0x384` 在打开分页之后清 0；第 2～4 步仍按表中的顺序执行。

### DPC 的解码与计数

| 待处理位 | 解码 | 日志级别 |
|---|---|---|
| swreg1 的读数 | 8 个项按位号列出：bit8（原始中断）、bit12（完成）、bit13～bit18（总线错、缓冲空、ASO 错、码流错、slice、超时） | 原始中断位与完成位 `D`，六个错误位 `E` |
| VSI `0x384` 的读数 | 低 3 位按位号逐位记（三个状态位的含义没有资料），故障 IOVA 取 ISR 记下的 `0x380` 读数 | `E` |

- 计数在 `GPU_VIDEO` 的 `IrqAv1Count`、`IrqAv1MmuCount`（每项一个），ISR 与 DPC 的次数在 `IrqAv1IsrCount`、`IrqAv1DpcCount`；下电链的完成行带全部计数。
- 日志的键是"哪个位"，同一键再次出现时只加计数。bit8 也有自己的计数项；它在完成与总线错误时都置起，正常运行时它的计数随作业增长。
- swreg1 各项的级别按完成判定的错误掩码定（`RkgVidAv1StLevel`）：位在错误掩码 `0x7E000` 里的六项为 `E`，bit8 与 bit12 为 `D`。正常完成的作业（swreg1 = `0x00001100`）只解出这两项，不写 `E` 行；错误位置起时写该位的 `E` 行（每一位只写第一次），判定失败的 `vdec: job <n> failed` 一行也是 `E`。

### 标志与分页的先后

VSI 没有屏蔽寄存器，vdec0 那套"先屏蔽再清标志"做不到，中断的开关只能靠标志与分页的先后（`RkgVidAv1IrqOrderStep` 是它的书面形式）：

| 时机 | 动作 | 说明 |
|---|---|---|
| 上电链：打开分页 | 打开分页表（`0x38C`、`0x1AC`、`0x380`、`0x388`、刷 TLB、读回） | 此后 VSI 才可能产生页错误中断 |
| 上电链：清 `0x384` | `0x384` ← 0 | 打开分页之前残留的状态作废：标志置位之后 ISR 认领的第一路中断一定是标志置位之后到来的 |
| 上电链：置标志 | 经同步例程置"AV1 在运行" | 此后 ISR 才会读 AV1 与 VSI 的寄存器 |
| 下电链：清引擎 1 的队列 | `RkgVidEngPowerDownStop`：清掉节点 2 的作业并等"正在写寄存器的那一次启动"归 0，被中止的作业按失败上报；清掉了已经启动的队首时先复位 AV1 | 关闭分页之前必须先清队列：队首可能还在按本进程的 PTA 访存，清队列要等的那一次启动可能正在写 `0x38C` |
| 下电链：清标志 | 经同步例程清"AV1 在运行"（关闭分页之前） | 在途的 ISR 已经读完并返回 |
| 下电链：关闭分页、下电 | `0x388` ← 0、下电表 | 寄存器在断电之前仍可读，但 ISR 已经不来读 |

- 不变量："标志为真时分页必已打开且 `0x384` 已清"、"关闭分页时标志必已清"。
- 顺序不能交换：先置标志再清 `0x384` 时，ISR 会把残留的旧状态当成一次中断认领并计数；关闭分页之后再清标志时，在途的 ISR 会读到正在关闭的单元。
- "分页开着而标志为假"的窗口两侧都有，与 vdec0 的"中断已打开而 ISR 不认领"对应，但这里不可避免：VSI 没有屏蔽寄存器，窗口里的中断不被认领，电平线保持，GPU 的 ISR 把它记成 `NotOurs` 或 `WhileOff`。上电侧把窗口压到最小（清 `0x384` 紧接置标志），标志置位之后的第一次 ISR 认领并清源；下电侧由下电把源清掉。窗口只有一次上电、下电各一个，不与作业并发（下电链在清标志之前先清引擎 1 的队列并等"正在写寄存器的那一次启动"归 0）。
- 清队列排在清标志之前：清队列要等的那一次启动可能正在写 `0x38C`，而队首作业可能还在按 VSI 的 PTA 访存；先清队列再清标志，关闭分页时单元上已经没有节点 2 的作业。
- 上电链失败时的反序关闭（关闭分页 → 下电表）都发生在标志置位之前，不需要清标志；打开分页失败的那一支由回退先把 `0x388` 写 0。

## 编码核 0 的三路中断

编码核 0（VEPU580，SPI 101，GSIV 133）与它的 IOMMU 组 0/1（SPI 99/100，GSIV 131/132）是视频的另外三路电平中断，与 vdec0、AV1 的四路进同一个 ISR：编码的分支（`RkgVidVencIsr`，`driver/video_venc_hw.c`）在 `RkgVidIsrOrder` 里排在 AV1 的分支（`RkgVidAv1Isr`）之后，`RkgVidVencDpc` 在 `RkgVidDpcOrder` 里排在 `RkgVidAv1Dpc` 之后。与 vdec0 的两路有三点不同：门控的标志是"编码在运行"（`EncRunning`）；中断源是编码核的 `0x02C` 与编码核自己那两组 `INT_STATUS`（vdec0 用的是窗口内 `+0x700`、`+0x740` 的两组）；编码核有一位是看门狗中断，ISR 在清源之后一并把它屏蔽掉。认领的判据、十位解码表、解码项的名称与级别、看门狗屏蔽在 `driver/video_venc_calc.h`（`RkgVidVencIrqClaim`、`RkgVidVencStBits`、`RkgVidVencStName`、`RkgVidVencStLevel`、`RkgVidVencWatchdogMask`）；标志与屏蔽的先后由上电链、下电链与复位入口调用表的次序保证，主机单测按这几张表的写序核对；两组 IOMMU 的读取与清源用 vdec0 的同一个函数 `RkgVidMmuIsrGroup`，只换窗口与组基址。

编码核 1 的三路（SPI 104，GSIV 136；IOMMU 组 0/1 的 SPI 102/103，GSIV 134/135）与核 0 的三路同一套，在核 0 的分支之后另立一段：`RkgVidVenc1Isr` 在 `RkgVidIsrOrder` 里排在 `RkgVidVencIsr` 之后，`RkgVidVenc1Dpc` 在 `RkgVidDpcOrder` 里排在 `RkgVidVencDpc` 之后。门控的标志是“编码核 1 在运行”（`Unit[RKG_VID_UNIT_VENC1].Running`），为假或核 1 的两块窗口没有映射齐时立即返回 `FALSE`；认领、`0x028` 清源与看门狗屏蔽与核 0 相同，两组 `INT_STATUS` 用同一个 `RkgVidMmuIsrGroup`，窗口换成核 1 的两块。读数进核 1 自己的待处理位（`IrqPendVenc1`、`IrqPendVenc1Mmu`）与计数（`IrqVenc1Count`、`IrqVenc1MmuCount`、`IrqVenc1IsrCount`、`IrqVenc1DpcCount`）。核 1 的作业判定随编码节点的第二引擎接入：在那之前 `RkgVidVenc1Dpc` 只解码、计数并写行，不推进任何作业；接入之后在同一处把读数交给按引擎的判定。

### 标志

- "编码在运行"（`GPU_VIDEO` 的 `Unit[RKG_VID_UNIT_VENC0].Running`）与"视频在运行"同一写法：只在同步例程里改（`RkgVidUnitSetRunning` 经 `RkgDxgkSynchronize`，中断没有连上时直接改），ISR 读它一次，为假（或该核的两块窗口没有映射齐）时立即返回 `FALSE`，不读任何编码核与 IOMMU 组窗口的寄存器。
- 置位只在上电链第 9 步（两组 `INT_MASK` 写 3 之前）；清零在下电链第 5 步（两组屏蔽写回 0 之后、关闭分页之前）与上电链失败的反序关闭里（同样在屏蔽写回 0 之后）。上电链与下电链都在 `PASSIVE_LEVEL`、持 `CtlLock`。
- 不用电源状态字段（`EncOn`）当门控：它管"下电链要不要先关编码"。下电链进入时清 `EncOn`，标志留到第 5 步才清：第 1～3 步写回屏蔽之前的最后一路中断仍要有认领者，`EncOn` 与"寄存器此刻可读"无关。与 vdec0 不把"分页已打开"当条件的理由相同。

### ISR 的步骤

| 步 | 动作 | 说明 |
|---|---|---|
| 1 | 读"编码在运行"标志，为假（或两块窗口没有映射齐）时返回 `FALSE` | 不读编码核与 IOMMU 组窗口的寄存器 |
| 2 | 读编码核窗口的 `0x02C` | 完成、溢出、错误与看门狗的状态位 |
| 3 | 非 0 时写 `0x028` ← 读数 | 撤掉电平线；清源的值取自刚读到的读数，只清本次认领的位，与 vdec0 的 `0x380` ← 0 同一做法 |
| 4 | bit8（看门狗）置起时写 `0x024` ← `0x100` | 整字写：写 `0x100` 只置 bit8、其余九位写 0；作业路径已把 `0x024` 写 0，因此这一笔只改到 bit8。编码核在触发之后仍在计时，不屏蔽会反复置起这一位 |
| 5 | 逐组读 `INT_STATUS` | 为 0 时本组没有中断 |
| 6 | 本组有中断时按[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"页错误与总线错误的读取与清除"执行 | 读 `PAGE_FAULT_ADDR`、`STATUS`，写命令 4、命令 5、`INT_CLEAR`；与 vdec0 同一个函数 `RkgVidMmuIsrGroup` |
| 7 | 把 `0x02C` 与两组 `INT_STATUS` 的读数用原子操作并进待处理位 | 三路中断可能在不同 CPU 上并发进入 |
| 8 | 记到位的计数，调用 `DxgkCbQueueDpc`，返回 `TRUE` | 三个源都没有认领时返回 `FALSE`，交给后面的 GPU 三路判断 |

- 认领的判据：`0x02C` 非 0，或任一组的 `INT_STATUS` 非 0。厂商的 ISR 只在 `0x02C` 为 0 时返回 `IRQ_NONE` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1728-1735]`，本驱动用同一判据；表外的高位（bit10 以上）也认领——读数原样写回 `0x028` 就能撤掉电平线，认领比丢掉安全。
- 看门狗屏蔽写在清源之后：先撤电平线再屏蔽这一位。`0x024` 是整字写的逐位屏蔽（1 = 屏蔽）：写 `0x100` 之后寄存器就是 `0x100`，bit8 置 1，其余九位写 0。作业路径已把 `0x024` 写 0，因此这一笔只改到 bit8；链上 `0x020` 为 0，其余九位即使解屏蔽也不产生中断。上电链第 5 步与下电链第 3 步会重写 `0x3FF`。
- ISR 中不写日志、不等待、不分配内存；编码核 `0x02C` 的读数只用于日志与计数，配对错位不影响清源。两组的 `PAGE_FAULT_ADDR` 与 `STATUS`（`IrqVencIova`、`IrqVencStatus` 与 vdec0 的 `IrqIova`、`IrqStatus` 同一处理）不是只给日志用的：DPC 经引擎描述的 `FaultDecode` 把它们解成上报给系统的故障地址与读写标志，因此待处理位里已经有页错误位时 ISR 不覆写这一对读数，保留第一次的那一份（先到先留，判定是 `RkgVidMmuIsrKeepScene`）。
- 编码核还没有在开发板上过电：`0x02C` 的读数按 0（上电链第 5 步清过的状态）、`0xFFFFFFFF` 与任意非零值三类输入核对，第 3、4 步的写值在第一次上电后按日志核对。

### DPC 的解码与计数

| 待处理位 | 解码 | 日志级别 |
|---|---|---|
| `0x02C` 的读数 | 十项按位号列出：bit0 完成、bit1 链表节点完成、bit2 安全清除完成、bit3 片完成、bit4 码流溢出、bit5 总线写满、bit6 写总线错、bit7 读总线错、bit8 看门狗、bit9 链表错 | 完成类四项（bit0～bit3）走 `D`，溢出与五个错误位（bit4～bit9）走 `E` |
| 两组 `INT_STATUS` 的读数 | bit0 页错误、bit1 总线读错误；`STATUS` 的 bit5 分读或写；故障地址取 ISR 记下的 `PAGE_FAULT_ADDR` | `E` |

- 计数在 `GPU_VIDEO` 的 `IrqVencCount`（`0x02C` 的十项，每项一个）与 `IrqVencMmuCount[组][原因]`（每组的页错误读、页错误写、总线读错误），ISR 与 DPC 的次数在 `IrqVencIsrCount`、`IrqVencDpcCount`。
- 日志的键是"哪个位"与"哪一组、哪种原因、读或写"，同一键再次出现时只加计数。原因：一个坏地址会被反复访问，逐行写会让日志被重复行占满。
- 溢出也走 `E`：本驱动把码流溢出判为失败，不按厂商的做法移动写指针续编。

### 标志与屏蔽的先后

每个编码核有三处屏蔽：`0x020`（中断使能，链上写 0，作业期间由启动步骤写 `0x1F7`）、`0x024`（中断屏蔽，上电链与下电链写 `0x3FF`，ISR 见到看门狗时把它改成 `0x100`）与两组 `INT_MASK`（上电链最后一步写 3、下电链第 1 步写 0）。核 1 的三处是同名的寄存器，写在核 1 自己的窗口与它的 IOMMU 组窗口里，次序与核 0 相同（核 1 的上电链第 5～7 步与下电链第 1、3 步）。先后按"上板时的已知问题"第 11 行定：电平中断在标志置位之前出现时没有认领者，会一直触发。

| 时机 | 动作 | 说明 |
|---|---|---|
| 上电链第 5 步 | `0x020` ← 0、`0x024` ← `0x3FF`、`0x028` ← `0xFFFFFFFF` | 清上电之前残留的使能、屏蔽与中断状态；此后到第 10 步之前中断不会到来 |
| 上电链第 6 步 | `0x028` ← `0xFFFFFFFF`、`0x02C` ← 0 | 再清一次中断与状态（厂商软复位序列末尾的两笔，不请求安全清除、不轮询；上电链不做软复位）；`0x024` 仍为 `0x3FF` |
| 上电链第 7 步 | 两组 `INT_MASK` ← 0（打开分页的第 6 子步） | 打开分页把这个值写死为 0 |
| 上电链第 9 步 | 经同步例程置"编码在运行" | 置位时 `0x020` 与两组 `INT_MASK` 都为 0：这期间到来的中断没有认领者，靠屏蔽为 0 保证它不会到来 |
| 上电链第 10 步 | 两组 `INT_MASK` ← 3（页错误与总线错两位） | 标志已置，中断到来时 ISR 一定认领 |
| 下电链第 1 步 | 两组 `INT_MASK` ← 0 | 先屏蔽：此后不会有新的编码中断 |
| 下电链第 2、3 步 | `0x020` ← 0、`0x024` ← `0x3FF` | 与第 1 步同向；两组 `INT_MASK` 与 `0x020`、`0x024` 四笔都写回之后中断彻底关闭 |
| 下电链第 5 步 | 经同步例程清"编码在运行" | 在途的 ISR 已经读完并返回；屏蔽之前的最后一路中断由标志为真的 ISR 认领并清源 |
| 下电链第 6、7 步 | 关闭两组分页、执行下电表 | ISR 已经不来读 |

- 顺序不能交换：置标志时若 `0x020` 或两组 `INT_MASK` 不为 0，中断可能在标志为假期间到来，落在一个没有认领者的状态里、电平线保持（"上板时的已知问题"第 11 行）；先清标志再写回屏蔽时，屏蔽之前的最后一路中断会被丢掉（与 vdec0 的同一规则）。标志只在第 5 步清，不随 `EncOn` 提前清。
- 上电链失败时的反序关闭按同样的顺序退回：先把两组 `INT_MASK` 写回 0（第 10 步可能已经写了 3），再清标志，然后关闭分页与下电。写 0 失败时把清标志推到关闭分页之后：关闭分页的第 3 子步会再写一次 0，在此之前标志仍为真，持续到来的中断仍被 ISR 认领并清源。
- 下电链的窗口分支（两块窗口已经解除映射）只清标志、不写寄存器：寄存器的读写都要窗口，此时一笔都不写，ISR 另判窗口为空。
- 全过程中不出现"中断已打开而 ISR 不认领"的状态：两组 `INT_MASK` 只在"编码在运行"为真之后才非 0。

### 本模块读写的编码核窗口寄存器

编码核 0 的窗口基址 `0xFDBD0000`，它的 IOMMU 组窗口基址 `0xFDBDF000`（组 0 在 `+0x00`、组 1 在 `+0x40`，每组 `0x40` 字节）。表外不读写；打开、关闭分页的各笔属于上电链、下电链与复位，软复位与 CRU 复位的各笔只属于复位（复位入口与探测模式 2），见[电源域与时钟的设计](../power-clock/design.md)与[复位的设计](../reset/design.md)。

| 寄存器（窗口内偏移） | 读写 | 写值 | 依据 |
|---|---|---|---|
| 编码核 `0x02C` | 读 | — | 厂商的中断处理的第一笔读 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1728]`，寄存器号 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:425]` |
| 编码核 `0x028` | 写 | 读到的 `0x02C` | 厂商的中断处理读到状态之后写回同一值 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1737]`，寄存器号 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:424]` |
| 编码核 `0x024` | 写 | `0x00000100`（bit8） | 厂商的"防止看门狗中断风暴"一笔 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1739-1745]`，寄存器号 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:423]` |
| 两组 `INT_STATUS`：`0x020`、`0x060` | 读 | — | 第 2 版 IOMMU 的中断处理第一笔读 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:609-612]` |
| 两组 `PAGE_FAULT_ADDR`：`0x00C`、`0x04C` | 读 | — | 中断处理读 IOVA `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:615]` |
| 两组 `STATUS`：`0x004`、`0x044` | 读 | — | 中断处理解读写位 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:620-623]` |
| 两组 `INT_MASK`：`0x01C`、`0x05C` | 写 | 0（页错误时，两组都写） | 厂商的页错误回调在中断里屏蔽各组 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:715-738][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:1542-1552]` |
| 两组 `COMMAND`：`0x008`、`0x048` | 写 | 4（清除整个 TLB）；不写 5（页错误已处理），屏蔽已为 0 | 中断处理写这两条命令 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:641-642]` |
| 两组 `INT_CLEAR`：`0x018`、`0x058` | 写 | 读到的 `INT_STATUS` | 中断处理末尾清中断 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:652]` |

## vdec1 的两路中断

vdec1 的解码核（VDPU381 核 1，SPI 97，GSIV 129）与它的 IOMMU（SPI 98，GSIV 130）是视频的另外两路电平中断，与 vdec0、AV1、编码核 0 的七路进同一个 ISR：vdec1 的分支（`RkgVidVdec1Isr`，`driver/video_vdec1_hw.c`）在 `RkgVidIsrOrder` 里排在编码核 0 与编码核 1 的分支（`RkgVidVencIsr`、`RkgVidVenc1Isr`）之后；DPC 一侧没有 vdec1 自己的入口，待处理位由作业模块的 `RkgVidJobDpc` 取走（见下一段）。与 vdec0 的两路只有两点不同：门控的标志是"vdec1 在运行"（`Unit[RKG_VID_UNIT_VDEC1].Running`）；中断源在 vdec1 的窗口里（vdec0 的 `0x380` 与两组 `INT_STATUS` 换成 vdec1 窗口内同偏移的寄存器，两核是同一 IP，位义相同）。认领的判据、清源的顺序与两组 IOMMU 的读取都用 vdec0 的同一份代码（`RkgVidMmuIsrGroup`，窗口换成 vdec1 的；0x380 的解码用 `RkgVidVdec0StBits`，位义与 vdec0 相同）。

vdec1 是节点 1 的第二引擎（引擎 3，见[多核调度](../../engine/multicore/README.md)）。它的待处理位（`IrqPendVdec1` 与两组 `IrqPendVdec1Mmu[]`）只有一个取走者：`RkgVidJobDpc`（`driver/vdec.c`，经 `vidVdec1JobDpc`）取走之后交引擎 3 的作业判定（`vidJobDpcRun`），随后逐位计数并写第一行（同一原因只写第一次）。取走之后才到的位留在待处理位里，ISR 每次认领都排 DPC，下一次 DPC 一定处理它们（与 vdec0 同一规则）；同一份位因此只判一次、只计一次，不会出现只被计数、没有进判定的位。没有正在执行的作业时（`VideoEnable` 为 0 而 `VideoDec1` 为 1，vdec1 上电却不收作业）作业判定不动队列、不报完成，状态位只计数，故障按"没有作业"计数并写一行 `W`。

### 标志

- "vdec1 在运行"与"视频在运行"同一写法：只在同步例程里改（`RkgVidUnitSetRunning` 经 `RkgDxgkSynchronize`，中断没有连上时直接改），ISR 读它一次，为假（或窗口没有映射）时立即返回 `FALSE`，不读 vdec1 窗口的任何寄存器。
- 置位只在 vdec1 上电链的倒数第二步（打开屏蔽之前）；清零只在 vdec1 下电链的屏蔽之后（屏蔽写 0 失败时推到关闭分页之后）。上电链与下电链都在 `PASSIVE_LEVEL`、持 `CtlLock`。
- 不把电源状态当作可读的条件：vdec1 没有单独的电源状态字段，"能否访问"判定与公共段的掩码是链上的概念，ISR 只看标志。

### ISR 与 DPC 的步骤

ISR 的七步与 vdec0 的同一张表（见上文"ISR 的步骤"），只有三处不同：第 1 步读的是"vdec1 在运行"；第 2、3 步读写的寄存器是 vdec1 窗口的 `0x480`（段内 `0x380`）；第 4、5 步的窗口换成 vdec1 的（两组 `INT_STATUS` 在 `0x720`、`0x760`）。DPC 与 vdec0 的差别只在日志行的行首（`vdec1`）与计数的位置（`GPU_VIDEO` 的 `IrqVdec1Count`、`IrqVdec1MmuCount`、`IrqVdec1IsrCount`、`IrqVdec1DpcCount`）：解码核的八个状态位（bit2～bit9，名称与级别与 vdec0 相同）、两组的页错误读、页错误写与总线错误，各自一个计数，同一原因只在第一次写行。

- 认领的判据：vdec1 的 `0x480` 非 0，或任一组的 `INT_STATUS` 非 0。两者都为 0 时不认领，交给后面的 GPU 三路判断。
- 不收作业时（`VideoEnable` 为 0 的独立路径）vdec1 上电之后安静地待着，日志里出现它的行就是故障或误触发的信号；收作业时每个作业的完成都带一次就绪位的认领与计数。
- ISR 中不写日志、不等待、不分配内存；待处理位与计数用 `Interlocked` 操作。
- 下电时 vdec1 的下电行带上这些计数，写法与 vdec0 的下电行相同：`irq isr` 与 `irq dpc` 取 `IrqVdec1IsrCount` 与 `IrqVdec1DpcCount`，其后是 vdec1 的八个状态位计数与两组的三个故障计数（格式见[诊断与日志的参考](../diagnostics/reference.md)）。

### 标志与屏蔽的先后

与 vdec0 的同一张表（见上文"屏蔽与标志的先后"）：上电链打开分页写 `INT_MASK` ← 0，置标志，末步才写 3；下电链先屏蔽、再清标志、然后停单元、关闭分页与下电。两组 `INT_MASK` 在"vdec1 在运行"为真之前都是 0，不出现"中断已打开而 ISR 不认领"的状态；上电链失败与下电链写 0 失败时的处理也与 vdec0 相同（清标志推到关闭分页之后，关闭分页也失败时标志与引用都保留）。

## VDPU121 的两路中断

VDPU121 的解码器（SPI 119，GSIV 151）与它的 IOMMU（SPI 118，GSIV 150）是视频的第十三、十四路电平中断，接在 vdec1 之后、rkjpegd 与 VEPU121 四核的八路之前，与前面十二路进同一个 ISR：VDPU121 的分支（`RkgVidV121Isr`，`driver/video_v121_hw.c`）在 `RkgVidIsrOrder` 里排在 vdec1 的分支（`RkgVidVdec1Isr`）之后，`RkgVidV121Dpc` 在 `RkgVidDpcOrder` 里排在 `RkgVidVenc1Dpc` 之后。SPI 119 在设备树里同时是 AVS+ 的中断，但 AVS+ 节点在这块板上 `disabled`，实际只有 VDPU121 使用这一路；窗口 `0xFDB51000` 起的那一段本驱动不访问。

VDPU121 的上电链按它自己需要的路数判：视频中断不少于 `RKG_VID_IRQ_RES_VDPU121` 路（十四路，含它的一对）时正常执行；少于十四路（例如旧的十二路表）时整条不执行，写一行 `W`，写出实际路数与所需路数，VDPU121 不上电。

### 标志

- "VDPU121 在运行"（`GPU_VIDEO` 的 `Unit[RKG_VID_UNIT_VDPU121].Running`）与"视频在运行"同一写法：只在同步例程里改（`RkgVidUnitSetRunning` 经 `RkgDxgkSynchronize`，中断没有连上时直接改），ISR 读它一次，为假（或窗口没有映射）时立即返回 `FALSE`，不读 VDPU121 窗口的任何寄存器。
- 置位只在上电链的倒数第二步（一组 `INT_MASK` 写 3 之前）；清零只在下电链的屏蔽之后（屏蔽写 0 失败时推到关闭分页之后）。上电链与下电链都在 `PASSIVE_LEVEL`、持 `CtlLock`。
- 不用电源状态当门控：VDPU121 没有单独的状态字段，"能否访问"判定与两段的掩码是链上的概念，ISR 只看标志。

### ISR 的步骤

| 步 | 动作 | 说明 |
|---|---|---|
| 1 | 读"VDPU121 在运行"标志，为假（或窗口没有映射）时返回 `FALSE` | 不读 VDPU121 窗口与它的 IOMMU 组 |
| 2 | 读解码段的 `0x4DC` | 中断与状态位 |
| 3 | bit0 为 0 时不认领；为 1 时写 `0x4DC` ← 0 与 `0x4E4` ← `0x10` | 撤掉电平线，再照厂商关解码时钟（`VDPU2_DEC_CLOCK_GATE_EN`） |
| 4 | 读一组 `INT_STATUS`（`+0x820`），非 0 时按[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"页错误与总线错误的读取与清除"执行 | 读 `PAGE_FAULT_ADDR`、`STATUS`，写命令 4、命令 5、`INT_CLEAR`；与 vdec0 同一个函数 `RkgVidMmuIsrGroup`，组基址 `0x800` |
| 5 | 把 `0x4DC` 与一组的 `INT_STATUS` 用原子操作并进待处理位 | 两路中断可能在不同 CPU 上并发进入 |
| 6 | 记到位的计数，调用 `DxgkCbQueueDpc`，返回 `TRUE` | 两个源都没有认领时返回 `FALSE`，交给后面的 GPU 三路判断 |

- 认领的判据：`0x4DC` 的 bit0（厂商的 `VDPU2_DEC_INT_RAW`）为 1，或一组的 `INT_STATUS` 非 0。
- `0x4DC` 的位义与厂商的 VDPU2 相同：bit0 原状态、bit1 中断屏蔽、bit4 完成、bit5 总线错、bit6 缓冲空、bit8 ASO 错、bit9 片、bit12 码流错、bit13 超时 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:55-65]`。
- 清源写常量 0（`0x4DC` 整字写 0），与厂商的 `vdpu_irq` 相同；`0x4E4` ← `0x10` 是整字写，只置时钟门控位、其余位写 0。
- ISR 中不写日志、不等待、不分配内存；待处理位与计数用 `Interlocked` 操作。

### DPC 的解码与计数

| 待处理位 | 解码 | 日志级别 |
|---|---|---|
| `0x4DC` 的读数 | 八项按位号列出：bit0 原状态、bit4 完成、bit5 总线错、bit6 缓冲空、bit8 ASO 错、bit9 片、bit12 码流错、bit13 超时 | 原状态与完成位 `D`，六个错误位 `E` |
| 一组的 `INT_STATUS` | bit0 页错误、bit1 总线读错误；`STATUS` 的 bit5 分读或写；故障地址取 ISR 记下的 `PAGE_FAULT_ADDR` | `E` |

- 计数在 `GPU_VIDEO` 的 `IrqV121Count`（`0x4DC` 的八项，每项一个）与 `IrqV121MmuCount`（该组的页错误读、页错误写、总线读错误），ISR 与 DPC 的次数在 `IrqV121IsrCount`、`IrqV121DpcCount`。八项的顺序是上面解码表的次序。
- 取走与判定在 `RkgVidJobDpc` 末尾的 `vidV121JobDpc`（`driver/vdec.c`）：取走 `0x4DC` 与该组 `INT_STATUS` 的待处理位，交接给引擎 5 的完成判定；`RkgVidV121Dpc` 按交接的取走字段计数并按原因写第一次的行。厂商内核在解码期间两组 IOMMU 中断的计数始终为 0（开发板实测），上电之后出现的 IOMMU 行即是页错误或总线错。
- DPC 与 vdec0 的差别只在行首（`v121`）与计数的位置；同一原因只在第一次写行，之后只加计数，下电行看得到全部计数。

### 标志与屏蔽的先后

与 vdec0 的同一张表（见上文"屏蔽与标志的先后"）：上电链打开分页写 `INT_MASK` ← 0，置标志，末步才写 3；下电链先屏蔽、再清标志、然后关闭分页与下电。一组 `INT_MASK` 在"VDPU121 在运行"为真之前都是 0，不出现"中断已打开而 ISR 不认领"的状态；上电链失败与下电链写 0 失败时的处理也与 vdec0 相同（清标志推到关闭分页之后，关闭分页也失败时标志与两段引用都保留）。

## rkjpegd 的两路中断

rkjpegd 的解码器（SPI 129，GSIV 161）与它的 IOMMU（SPI 130，GSIV 162）是视频的第十五、十六路电平中断，接在 VDPU121 之后、VEPU121 四核的八路之前，与前面十四路进同一个 ISR：rkjpegd 的分支（`RkgVidJpgdIsr`，`driver/video_jpgd_hw.c`）在 `RkgVidIsrOrder` 里排在 VDPU121 的分支（`RkgVidV121Isr`）之后，`RkgVidJpgdDpc` 在 `RkgVidDpcOrder` 里排在 `RkgVidV121Dpc` 之后。

rkjpegd 的上电链按它自己需要的路数判：视频中断不少于 `RKG_VID_IRQ_RES_JPEGD` 路（十六路，含它的一对）时正常执行；少于十六路（例如旧的十四路表）时整条不执行，写一行 `W`，写出实际路数与所需路数，rkjpegd 不上电。

### 标志

- "rkjpegd 在运行"（`GPU_VIDEO` 的 `Unit[RKG_VID_UNIT_JPEGD].Running`）与"视频在运行"同一写法：只在同步例程里改（`RkgVidUnitSetRunning` 经 `RkgDxgkSynchronize`，中断没有连上时直接改），ISR 读它一次，为假（或窗口没有映射）时立即返回 `FALSE`，不读 rkjpegd 窗口的任何寄存器。
- 置位只在上电链的第 9 步（一组 `INT_MASK` 写 3 之前）；清零只在下电链的屏蔽之后（屏蔽写 0 失败时推到关闭分页之后）。上电链与下电链都在 `PASSIVE_LEVEL`、持 `CtlLock`。
- 不用电源状态当门控：rkjpegd 没有单独的状态字段，"能否访问"判定与公共段的掩码是链上的概念，ISR 只看标志。

### ISR 的步骤

| 步 | 动作 | 说明 |
|---|---|---|
| 1 | 读"rkjpegd 在运行"标志，为假（或窗口没有映射）时返回 `FALSE` | 不读 rkjpegd 窗口与它的 IOMMU 组 |
| 2 | 读 `0x004` | 启动、中断使能与状态同一个寄存器 |
| 3 | bit6 为 0 时不认领；为 1 时写 `0x004` ← 0 | bit6 是厂商的 `JPGDEC_IRQ_RAW`；产品号小于 `0xdb1f0006` 的单元只写这一笔，厂商对 VPU720 另写的清除掩码不写 |
| 4 | 读一组 `INT_STATUS`（`+0x4A0`），非 0 时按[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"页错误与总线错误的读取与清除"执行 | 读 `PAGE_FAULT_ADDR`、`STATUS`，写命令 4、命令 5、`INT_CLEAR`；与 vdec0 同一个函数 `RkgVidMmuIsrGroup`，组基址 `0x480` |
| 5 | 把 `0x004` 与一组的 `INT_STATUS` 用原子操作并进待处理位 | 两路中断可能在不同 CPU 上并发进入 |
| 6 | 记到位的计数，调用 `DxgkCbQueueDpc`，返回 `TRUE` | 两个源都没有认领时返回 `FALSE`，交给后面的 GPU 三路判断 |

- 认领的判据：`0x004` 的 bit6 为 1，或一组的 `INT_STATUS` 非 0。
- `0x004` 的其余位：bit0 启动、bit5 软复位使能、bit14 软复位完成（厂商的 `JPGDEC_START_EN`、`JPGDEC_SOFT_REST_EN`、`JPGDEC_SOFT_RSET_READY`）；作业完成与错误位由作业的完成判定使用 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:43、:56-65]`。
- `RkgVidMmuIsrGroup` 按 `RKG_VID_MMU_GROUPS` 写每一组的 `INT_MASK`：rkjpegd 只有一组，ISR 传入的基址表两项都是 `0x480`，第二遍是对同一个寄存器的写 0（幂等），不写窗口里其它偏移。
- ISR 中不写日志、不等待、不分配内存；待处理位与计数用 `Interlocked` 操作。

### DPC 的解码与计数

| 待处理位 | 解码 | 日志级别 |
|---|---|---|
| `0x004` 的读数 | 本单元只计数并按原因写第一次的行（rkjpegd 上电而没有引擎时，此时出现的中断只能是 IOMMU 的故障或误触发）；接入引擎之后由引擎的完成判定取走该份位 | `W` |
| 一组的 `INT_STATUS` | bit0 页错误、bit1 总线读错误；`STATUS` 的 bit5 分读或写；故障地址取 ISR 记下的 `PAGE_FAULT_ADDR` | `E` |

- 计数在 `GPU_VIDEO` 的 `IrqJpgdStCount`（`0x004` 的待处理字到达的次数）与 `IrqJpgdMmuCount`（该组的页错误读、页错误写、总线读错误），ISR 与 DPC 的次数在 `IrqJpgdIsrCount`、`IrqJpgdDpcCount`。
- 厂商内核在解码期间两个 IOMMU 中断的计数始终为 0（开发板实测），上电之后出现的 IOMMU 行即是页错误或总线错。
- DPC 与 VDPU121 的差别只在行首（`jpgd`）：`0x004` 的位义留给作业判定，DPC 不做逐位解码。

### 标志与屏蔽的先后

与 vdec0 的同一张表：上电链打开分页写 `INT_MASK` ← 0，置标志，末步才写 3；下电链先屏蔽、再清标志、然后关闭分页与下电。一组 `INT_MASK` 在"rkjpegd 在运行"为真之前都是 0，不出现"中断已打开而 ISR 不认领"的状态；上电链失败与下电链写 0 失败时的处理也与 vdec0 相同（清标志推到关闭分页之后，关闭分页也失败时标志与公共段的引用都保留）。

## VEPU121 四核的八路中断

VEPU121 的四个核（SPI 122、124、126、128，GSIV 154、156、158、160）与各自 IOMMU（SPI 121、123、125、127，GSIV 153、155、157、159）是视频的第十七～二十四路电平中断，接在 rkjpegd 之后，与前面十六路进同一个 ISR：VEPU121 的分支（`RkgVidJpegeIsr`，`driver/video_jpege_hw.c`，挂在核 0 的单元描述上）在 `RkgVidIsrOrder` 里排在 rkjpegd 的分支（`RkgVidJpgdIsr`）之后，`RkgVidJpegeDpc` 在 `RkgVidDpcOrder` 里排在 `RkgVidJpgdDpc` 之后。一个分支按核循环四核，中断索引与 IOMMU 的索引在按核号的表里（核 n 为 `16 + 2n` 与 `17 + 2n`）。

VEPU121 的上电链按它自己需要的路数判：视频中断不少于 `RKG_VID_IRQ_RES_JPEGE` 路（二十四路，含四核与各自 IOMMU 的八路）时正常执行；少于二十四路（十六路的表）时整条不执行、四核都不上电，写一行 `W`，写出实际路数与所需路数（四核共用这一条前置条件，原因行只在第一次写）。

### 标志

- "核 n 在运行"（`GPU_VIDEO` 的 `Unit[RKG_VID_UNIT_JPEGE0 + n].Running`）与"视频在运行"同一写法：只在同步例程里改（`RkgVidUnitSetRunning` 经 `RkgDxgkSynchronize`，中断没有连上时直接改），ISR 每个核读一次它的标志，为假时跳过这个核、不读它的窗口；窗口没有映射时整条返回 `FALSE`。
- 置位在本核上电链的第 10 步（一组 `INT_MASK` 写 3 之前）；清零在下电链的屏蔽之后（屏蔽写 0 失败时推到关闭分页之后）。上电链与下电链都在 `PASSIVE_LEVEL`、持 `CtlLock`。
- 不用电源状态当门控：四核各自没有单独的状态字段，"能否访问"判定与两段的掩码是链上的概念，ISR 只看标志。

### ISR 的步骤

| 步 | 动作 | 说明 |
|---|---|---|
| 1 | 按核号的表循环四核（0～3） | 核 n 的"在运行"为假时跳过，不读它的任何寄存器 |
| 2 | 读该核的 `0x1B4` | 中断与状态位 |
| 3 | bit0 为 0 时不认领；为 1 时写 `0x1B4` ← 0 | bit0 是厂商的 `VEPU2_INT_RAW`；写 0 撤掉电平线，与厂商的 `vepu_irq` 相同。主线的 `AXI_CTRL` ← 0 不写：每作业写全 184 个寄存器，那一笔随下一作业重写 |
| 4 | 读该核一组 `INT_STATUS`（`+0x820`），非 0 时按[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"页错误与总线错误的读取与清除"执行 | 与 vdec0 同一个函数 `RkgVidMmuIsrGroup`，组基址 `0x800` |
| 5 | 把 `0x1B4` 与一组的 `INT_STATUS` 用原子操作并进该核的待处理位 | 八路中断可能在不同 CPU 上并发进入 |
| 6 | 四核都没有认领时返回 `FALSE`；有认领时记到位的计数、调用 `DxgkCbQueueDpc`、返回 `TRUE` | 交给后面的 GPU 三路判断的条件与其余分支相同 |

- 认领的判据：`0x1B4` 的 bit0 为 1，或该核一组的 `INT_STATUS` 非 0。
- `0x1B4` 的位义与厂商的 VEPU2 相同：bit0 原状态、bit1 中断屏蔽、bit2 片完成、bit4 完成、bit5 缓冲空、bit6 超时、bit8 屏蔽、bit9 清除、bit10 超时使能、bit12 时钟门控、bit16 片使能 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:36-79]`。控制位（bit10、12、16）由作业写表限定（`EntryCheck` 的第三条要求 bit10 为 1），状态原值原样存下，判定留给引擎。
- `RkgVidMmuIsrGroup` 按 `RKG_VID_MMU_GROUPS` 写每一组的 `INT_MASK`：四核各只有一组，ISR 传入的基址表两项都是 `0x800`，第二遍是对同一个寄存器的写 0（幂等），不写窗口里其它偏移。
- ISR 中不写日志、不等待、不分配内存；待处理位与计数用 `Interlocked` 操作。

### DPC 的解码与计数

| 待处理位 | 解码 | 日志级别 |
|---|---|---|
| 每核 `0x1B4` 的读数 | 本单元只计该核待处理字的到达次数，并按原因写第一次的行（四核上电而没有引擎时，此时出现的中断只能是 IOMMU 的故障或误触发）；接入引擎之后由引擎的完成判定取走同一份位 | `W` |
| 每核一组的 `INT_STATUS` | bit0 页错误、bit1 总线读错误；`STATUS` 的 bit5 分读或写；故障地址取 ISR 记下的 `PAGE_FAULT_ADDR` | `E` |

- 计数在 `GPU_VIDEO` 的 `IrqJpegeStCount[4]`（每核 `0x1B4` 的待处理字到达的次数）与 `IrqJpegeMmuCount[4][3]`（每核一组的页错误读、页错误写、总线读错误）；`IrqJpegeIsrCount` 是 ISR 认领这八路中断的次数，`IrqJpegeDpcCount` 是待处理位的处理次数——一次 DPC 可能取走多个核的 `0x1B4` 待处理字与 IOMMU 待处理位，每取走一份各加 1，不是 DPC 被调用的次数。同一原因只在第一次写行，之后只加计数。
- 取走与判定在引擎接入之后的位置：本包由 `RkgVidJpegeDpc` 取走并计数，四核的待处理位各自一份。

### 标志与屏蔽的先后

与 vdec0 的同一张表：每核上电链打开分页写 `INT_MASK` ← 0，置该核标志，末步才写 3；下电链先屏蔽、再清标志、然后停单元（清本核引擎的队列，按需复位）、关闭分页与下电。一组 `INT_MASK` 在"核 n 在运行"为真之前都是 0，不出现"中断已打开而 ISR 不认领"的状态；上电链失败与下电链写 0 失败时的处理也与 vdec0 相同（清标志推到关闭分页之后，关闭分页也失败时该核标志与两段引用都保留）。

## RGA3 的两路中断

RGA3 的两个核（SPI 114、115，GSIV 146、147）是视频的第二十五、二十六路电平中断，接在 VEPU121 之后。两份设备树都把同一个中断号写在单元节点与它的 IOMMU 节点上（厂商设备树的 `rga3_core0` 与 `rga3_0_mmu` 都是 SPI 114，`rga3_core1` 与 `rga3_1_mmu` 都是 SPI 115）[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4656-4703]；开发板实测 Armbian 的中断表把这两行同时列给 IOMMU 与单元（`GICv3 146 Level fdb60f00.iommu, rga3`、`GICv3 147 Level fdb70f00.iommu, rga3`）。ACPI 的一路中断只能登记一次，因此本表每个核只登记一路：这一路同时是两个来源的中断，即单元自身的完成与出错位、它的 IOMMU 的页错误与总线错。

- 两路进 GPU 的同一个 ISR：`RkgVidRga3Isr` 的核 0、核 1（索引 24、25，经两核单元描述上的两个适配函数）在 `RkgVidIsrOrder` 里排在 VEPU121 的分支之后，各调一次。本核"在运行"为假时立即返回 `FALSE`、不读它的窗口；为真时先按本核的 `Bank` 调 `RkgVidMmuIsrGroup`（组基址 `0xF00`：读 `INT_STATUS`、记下 `PAGE_FAULT_ADDR` 与 `STATUS`、有页错误时屏蔽并清 TLB、最后清中断），再读 `INT_RAW`；`RkgVidRga3Claim`（`INT_RAW` 与 `0x3F3FCEEF` 有交集）为真时存下 `INT_RAW` 与 `STATUS0`、写 `INT_CLR` ← `0x3F3FCEEF`、把读数并进本核的待处理位。两个来源任一认领即认领这一路，计一次认领并排 DPC。先处理 IOMMU 一组：单元与它的 IOMMU 共用一路，单元的 `INT_RAW` bit1（`RGA_MMU_INTR`）也在掩码里，只看 `INT_RAW` 也会认领，但故障地址只能从 IOMMU 读。
- 待处理位由 `vdec.c` 的 `vidRga3JobDpc` 在 `RkgVidJobDpc` 末尾按核取走，判引擎 11、12 的作业并计数。两核各自独立：一路中断只读本核的窗口，另一核不受影响。
- 登记行写成一个单元：`video: interrupt resources: rga3 (index 24-25): rga3 core0 (unit and iommu) gsiv 146 (translated vector ..., level), rga3 core1 (unit and iommu) gsiv 147 (...)`，名字里写明每路同时服务单元与它的 IOMMU。
- 核 n 的单元与 IOMMU 在同一块 `0x1000` 窗口里，IOMMU 在 `+0xF00`，长 `0x100`（两份设备树的 `rga3_n_mmu` 的 `reg`），见 [platform.md](../platform.md) 与 [GPU 设备节点的资源与方法](../../../install/acpi/gpu-node/reference.md)。
- 单元复位入口（由引擎复位工作项调用）在 CRU 复位之后关闭分页（`INT_MASK` ← 0，`INT_EN` 不变）；强制复位与重开分页之后由中断打开表先清 `INT_CLR` 再写 `INT_EN` ← `0x3F3FCEEF`。复位期间"在运行"为假，ISR 不读本核窗口。复位入口在 `PASSIVE`、调用者持 `CtlLock`，重新打开分页的强制复位带约 100 ms 的长轮询。

## IEP2 的一路中断

IEP2（SPI 117，GSIV 149）是视频的第二十七路电平中断，接在 RGA3 之后。设备树把同一个中断号写在单元节点与它的 IOMMU 节点上（厂商设备树的 `iep` 与 `iep_mmu`，基址 `0xfdbb0000` 与 `0xfdbb0800`，都是 `GIC_SPI 117`）[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4883-4915]；开发板实测 Armbian 的中断表把这一行同时列给 IOMMU 与单元：`GICv3 149 Level fdbb0800.iommu, fdbb0000.iep`。ACPI 的一路中断只能登记一次，因此本表只登记一路：这一路同时是单元自身的完成与出错位、它的 IOMMU 的页错误与总线错。

- 这一路进 GPU 的同一个 ISR：`RkgVidIep2Isr` 在 `RkgVidIsrOrder` 里排在 RGA3 的两路之后、表的最后。"IEP2 在运行"为假或窗口没有映射时立即返回 `FALSE`、一笔寄存器都不读；为真时先按一组 IOMMU 的 `Bank` 调 `RkgVidMmuIsrGroup`（组基址 `0x800`：读 `INT_STATUS`、记下 `PAGE_FAULT_ADDR` 与 `STATUS`、有页错误时屏蔽并清 TLB、最后清中断），再读 `INT_STS`（`0x028`）：`RkgVidIep2Claim`（`INT_STS` 与 `0x33` 有交集）为真时存下原值、把读数写回 `INT_CLR`（`0x024`，写 1 清，只清这次读到的位），`RkgVidIep2Pend`（`INT_STS` 与 `0x31` 有交集）为真时把读数并进待处理位。两个来源任一认领即认领这一路，计一次认领并排 DPC。先处理 IOMMU 一组：故障地址与状态只能从它读，且它在认领掩码的 bit1 里。
- `INT_CLR` 写读数、不照厂商 `iep2_irq` 写 `0xFFFFFFFF` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:649-662]`：bit1（`OSD_MAX`）被认领但不结束作业，只有 bit1 的一次中断里，读与写之间置起的 bit0（帧完成）会被全 1 一并清掉，作业等到软件超时。写回读数时新置起的位留在寄存器里，电平线保持，下一次进 ISR 认领；主线 RGA3 驱动同样写回读数 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:293-302]`。
- `INT_EN` 写 `0x33`（bit0 帧完成、bit1 OSD 区超限、bit4 总线错、bit5 超时）；认领按 `0x33`，待处理位按 `0x31`（不含 bit1——厂商的 `iep2_irq` 对只置这一位的状态回应 `IRQ_NONE`，它不结束作业）[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:649-664]。厂商先读 `INT_STS`、再写 `INT_CLR` ← `0xffffffff`，本驱动同一次序；厂商另读一次 `WORK_MODE` 确认是 IEP2 模式，本驱动每个作业都写 `WORK_MODE` ← 1、不用 IEP1 模式，因此不读。
- 待处理位由 `vdec.c` 的 DPC 一段取走（`RkgVidJobDpc` 末尾的 `vidIep2JobDpc`），交给引擎 13 的作业判定；页错误按种类计进 `IrqIep2MmuCount`，DPC 不写逐位日志。单元与 IOMMU 在同一块 `0x1000` 窗口里，IOMMU 在 `+0x800`，长 `0x100`（设备树 `iep_mmu` 的 `reg`），见 [platform.md](../platform.md) 与 [GPU 设备节点的资源与方法](../../../install/acpi/gpu-node/reference.md)。
- 登记行写成一个单元：`video: interrupt resources: iep2 (index 26): iep2 (unit and iommu) gsiv 149 (translated vector ..., level)`，名字里写明这一路同时服务单元与它的 IOMMU。
- 单元复位入口在软复位（等不到时 CRU 复位）、关闭分页与强制复位重开分页之后由中断打开表先清 `INT_CLR` 再写 `INT_EN` ← `0x33`。复位期间"在运行"为假，ISR 不读窗口。复位入口在 `PASSIVE`、调用者持 `CtlLock`，重新打开分页的强制复位带约 100 ms 的长轮询。

## 并发与加锁

| 位置 | IRQL | 规则 |
|---|---|---|
| ISR（vdec0、AV1、编码核 0/1、vdec1、VDPU121、rkjpegd、VEPU121、RGA3 与 IEP2 的分支） | `DIRQL` | 读状态、清源、原子记位、排 DPC；不写日志、不等待、不分配。VEPU121 的分支按核循环，只读"在运行"为真的核；RGA3 按索引 24、25 各调一次，本核"在运行"为假时不读窗口；IEP2 在"在运行"为假或窗口未映射时不读 |
| DPC（vdec0、AV1、编码核 0/1、VDPU121、rkjpegd 与 VEPU121 的分支，与 `RkgVidJobDpc` 里 vdec0、vdec1 与 VDPU121 的取位） | `DISPATCH` | 取位、解码、写日志与计数 |
| 十二个标志的置位与清零 | `DIRQL`（同步例程内） | 只改标志，不做别的动作 |
| 屏蔽的写入（vdec0、编码核、vdec1、VDPU121、rkjpegd、VEPU121、RGA3 与 IEP2 有） | `PASSIVE` | 调用者持 `CtlLock`；此时没有作业，也没有在途的 ISR。编码核写 `0x020`、`0x024` 与两组 `INT_MASK`（ISR 里那笔单一位的屏蔽除外）。AV1 的两路没有屏蔽寄存器，这一行不适用；VEPU121 每核一组 `INT_MASK`；RGA3 每核一组 `INT_MASK` 与 `INT_EN`（打开分页写 `INT_MASK` ← 0，链末打开 `INT_EN`、再写 `INT_MASK` ← 3；下电先清标志再写 `INT_EN` ← 0）；IEP2 是 `INT_EN`（`0x020`，链末写 `0x33`、下电写 0）与一组 `INT_MASK`（打开分页写 0，链末写 3，下电在 `INT_EN` ← 0 之前写 0） |
| 复位路径的逐笔写入（vdec0、AV1、vdec1、VDPU121、rkjpegd、VEPU121、RGA3 与 IEP2 的复位路径） | `PASSIVE` | vdec0 写软复位、硬复位与补写两组 `INT_MASK`；AV1 写复位表、`swreg0` 核对、`swreg1` ← 0 与 VSI 分页的关闭再打开；vdec1 写软复位表、CRU 复位表（等不到就绪时）与两组分页的关闭再打开；VDPU121 写软复位表、CRU 复位表（等不到 `0x4E8` 归 0 时）、通路核对与一组分页的关闭再打开；rkjpegd 写软复位表、CRU 复位表（等不到 `0x004` 的 bit14 时）、产品号核对与一组分页的关闭再打开；VEPU121 每核写 CRU 复位表、通路核对与一组分页的关闭再打开；RGA3 每核写 CRU 复位表、关闭分页、强制复位并打开分页与中断打开表；IEP2 写软复位表、CRU 复位表（等不到 `STATUS` 的 bit0 时）、关闭分页、强制复位并打开分页与中断打开表。调用者持 `CtlLock`（整卡复位那一支持 `HwGate`），此时没有作业 |

- 待处理位与各计数用 `Interlocked` 操作；ISR 里不加自旋锁。
- 上电链与下电链都持 `CtlLock`，与 GPU 的上电、下电串行；视频的寄存器访问不与 GPU 的寄存器访问交错。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 视频分支放在显示分支之后、`HwOn` 判断之前 | 视频与 GPU 不在同一个电源域，GPU 断电时视频中断仍会来；放在 `HwOn` 之后会被当成"断电时的中断"丢掉 | 放在 `HwOn` 判断之后 | 显示分支的同一处理见[中断与 DPC 的设计](../../../kmd/hw-access/interrupts/design.md) |
| 用"视频在运行"标志决定能否读寄存器 | ISR 无法从 `MessageNumber` 分辨来源；标志为假时不读寄存器，视频断电期间不会访问 | 每次中断都读一遍视频寄存器 | [中断与 DPC 的设计](../../../kmd/hw-access/interrupts/design.md) |
| 标志只在同步例程中改 | 与 ISR 互斥；ISR 进来先读它，改动必须是原子的 | 在持 `CtlLock` 的路径里直接写 | `GpuSetHwOn`（`driver/hw.c`） |
| 两路中断不进 `Irq[]` | `Irq[]` 的三项是 GPU 的屏蔽镜像与计数；视频的屏蔽在 IOMMU 与 vdec0 的寄存器里 | 把两路当成第四、第五路 GPU 中断 | [GPU 设备节点的资源与方法](../../../install/acpi/gpu-node/reference.md) |
| 屏蔽在上电链的最后一步打开 | 标志已经置位，中断到来时 ISR 一定认领；不出现"已打开而不认领"的窗口 | 打开分页时就写 3 | — |
| 故障的解码与日志放在 DPC | ISR 中不能写日志；电平线已经清掉，延后解码不会重复进入中断 | ISR 中写日志 | [中断与 DPC 的设计](../../../kmd/hw-access/interrupts/design.md) |
| 同一原因只写第一次，之后计数 | 坏地址会被反复访问，逐次写行会让日志被重复行占满 | 每次中断写一行 | — |
| AV1 的分支放在 vdec0 分支之后、`HwOn` 判断之前 | 与 vdec0 同一理由：AV1 与 GPU 不在同一个电源域，GPU 断电时 AV1 中断仍会来 | 放在 `HwOn` 判断之后 | 本表第 1 行 |
| AV1 用"AV1 在运行"标志决定能否读寄存器 | ISR 无法从 `MessageNumber` 分辨四路来源；标志为假时不读寄存器，AV1 断电期间不会访问 | 每次中断都读一遍 AV1 的寄存器 | 本表第 2 行 |
| AV1 的认领判据含 swreg1 的 bit8 | bit8 是原始中断位，开发板实测完成与总线错误时都置起；bit12～bit18 只覆盖完成与六个错误位，另有中断源（如 pic_inf）时靠原始中断位认领 [推断] | 只按 bit12～bit18 认领 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:47]` |
| AV1 的清源写常量 0 | swreg1 与 VSI `0x384` 的清法都是整字写 0（厂商的 ISR 读 `0x004` 后写 0，主线写 swreg1 ← 0；主线 VSI 的中断处理写 `0x384` ← 0） | 按读数掩码清位（vdec0 的 `0x380` 与 `INT_CLEAR` 那样） | [Verisilicon IOMMU 1.2 的硬件事实](../../iommu/vsi-iommu/platform.md) |
| VSI 没有屏蔽寄存器：标志与分页的先后代替屏蔽 | vdec0 那套"先屏蔽再清标志"没有手段执行；窗口（分页开着而标志为假）里的中断由电平线保持，标志置位后的第一次 ISR 认领并清源 | 打开分页之前置标志（ISR 会在分页序列中途读寄存器） | [Verisilicon IOMMU 1.2 的设计](../../iommu/vsi-iommu/design.md) |
| AV1 的原始中断位与完成位走 `D` 级、六个错误位走 `E` 级 | 正常完成的作业也置起 bit8 与 bit12（开发板实测 swreg1 = `0x00001100`），这两项不是故障；级别按完成判定的错误掩码定，`E` 行与判定的失败是同一组位，正常的作业不写 `E` 行，错误行容易找 | 只有完成位走 `D`（正常的作业也写一行 `E`）；全部走一个级别（vdec0 的做法） | 厂商驱动的错误掩码 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:195]` |
| 编码核的分支放在 AV1 分支之后 | 与 vdec0、AV1 同一理由：编码核与 GPU 不在同一个电源域，GPU 断电时编码中断仍会来；三路进同一个 ISR，`MessageNumber` 分辨不出来源 | 放在 `HwOn` 判断之后；按 GSIV 分开登记 | 本表第 1 行 |
| 编码核用"编码在运行"标志决定能否读寄存器 | 与 vdec0、AV1 同一理由：标志为假时不读寄存器，编码核断电期间不会访问；标志与 `EncOn` 分开，下电链进入时就能清电源状态，而标志留到屏蔽写回之后 | 用 `EncOn` 当门控（它管下电链要不要先关编码，与"寄存器此刻可读"不是一回事） | 本表第 2 行 |
| 看门狗位置起时在 ISR 里写 `0x024` ← `0x100` | 编码核在触发之后仍在计时，不屏蔽会反复置起这一位、形成中断风暴；`0x024` 是整字写的逐位屏蔽（1 = 屏蔽），写 `0x100` 只置 bit8、其余九位写 0，作业路径已把 `0x024` 写 0，这一笔只改到 bit8；链上 `0x020` 为 0，作业期间由启动步骤写 `0x1F7` | 不屏蔽（靠清源撤电平线，看门狗随即再次置起）；写 `0x3FF`（占用上电链的屏蔽字，之后要恢复） | 厂商的同一笔 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1739-1745]` |
| 编码核的 `0x02C` 非 0 即认领，不按位掩码判 | 厂商的 ISR 只在读数为 0 时返回 `IRQ_NONE`；定义之外的高位不构成中断源，但读数原样写回 `0x028` 就能撤掉电平线，认领比丢掉安全 | 只按十位的掩码认领（表外的位置起时会被丢掉、电平线保持） | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1728-1735]` |
| 编码核的溢出位走 `E` 级 | 本驱动把码流溢出判为失败（厂商在溢出时移动写指针续编，本驱动不做），它与五个错误位同属失败判定的范围；完成类四项在正常作业上也置起，走 `D` | 整个 `0x02C` 一个级别（正常的作业也写 `E` 行） | 第 12 行"上板时的已知问题" |
| vdec1 的分支放在编码核 0 分支之后 | 与其余分支同一理由：vdec1 与 GPU 不在同一个电源域，GPU 断电时 vdec1 中断仍会来；九路进同一个 ISR，`MessageNumber` 分辨不出来源 | 放在 `HwOn` 判断之后；按 GSIV 分开登记 | 本表第 1 行 |
| vdec1 的待处理位只由 `RkgVidJobDpc` 取走，没有单独的 DPC 入口 | 取走、判定与计数在同一处：两个取走者之间并进来的位只被计数、不进判定，作业要等每作业 1.2 秒的软件预算收尾；只有一个取走者时，取走之后到达的位一定由下一次 DPC 判定（ISR 每次认领都排 DPC），与 vdec0 同一规则 | 另留一个只计数的 vdec1 DPC 入口 | [作业执行与完成](../../engine/jobs/design.md)的 DPC 一节 |
| vdec1 的解码核与两组 IOMMU 用 vdec0 的同一份 ISR 与解码代码 | 两核是同一 IP：`0x380` 的位义、两组的组内偏移与清源顺序都相同，只有窗口不同 | 给 vdec1 另写一份分支 | [瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md) |
| VDPU121 的分支放在 vdec1 分支之后 | 与其余分支同一理由：VDPU121 与 GPU 不在同一个电源域，GPU 断电时它的中断仍会来；十四路进同一个 ISR，`MessageNumber` 分辨不出来源 | 放在 `HwOn` 判断之后；按 GSIV 分开登记 | 本表第 1 行 |
| VDPU121 的认领按 `0x4DC` 的 bit0，不信任何"读数非 0 即认领" | bit0 是厂商的原始中断位，AVS+ 与 VDPU121 共用 SPI 119，AVS+ 段在窗口 `0xFDB51000` 起、本驱动不访问；只按 bit0 认领时其余位置起由同一次认领之后的 DPC 解码，误触发的源不会被清 | 读数为非 0 即认领 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:579-590]` |
| VDPU121 的待处理位由 `vidV121JobDpc` 唯一取走，交接计数后交给引擎 5 的作业判定 | 与 vdec0 的做法相同：一份位只判一次、只计一次；没有正在执行的作业时只计数，页错误时另排一次引擎 5 的复位 | 另写一份只计数的 ISR 分支 | [作业执行与完成](../../engine/jobs/design.md)的 DPC 一节 |
| VEPU121 用一个分支按核循环，不写四个分支 | 四核的中断、IOMMU 组与状态字在同一形状，差别只在寄存器组、中断索引与日志核名，全部在按核号的表里；一个分支与一个 DPC 入口让"只读在运行中的核"这一条只有一处实现 | 按四个核各写一个 ISR 分支与 DPC 入口 | — |
| VEPU121 的 DPC 用一个按核号的循环取走、判定并交接计数 | 四核的状态字形状相同，差别只在核号；`vidJpegeJobDpc` 对核 0～3 依次调同一个判定，完成位与错误位交给引擎 7～10 的作业判定，不另行逐位写行 | 照厂商的位表逐位解码并写行 | — |

## 本模块读写的 vdec0 窗口寄存器

窗口基址 `0xFDC38000`；function 段从窗口的 `0x100` 起；两组 IOMMU 的基址是窗口的 `+0x700` 与 `+0x740`。表外不读写。

| 寄存器（窗口内偏移） | 读写 | 写值 | Linux 在同一状态下读写它的依据 |
|---|---|---|---|
| function 段 `0x480`（段内 `0x380`） | 读 | — | 中断处理读它取状态 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-653]` |
| function 段 `0x480` | 写 | `0x00000000` | 中断处理读到状态之后写 0 撤掉电平线 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:656]` |
| 两组 `INT_STATUS`：`0x720`、`0x760` | 读 | — | 中断处理的第一笔读 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:609-612]` |
| 两组 `PAGE_FAULT_ADDR`：`0x70C`、`0x74C` | 读 | — | 中断处理读 IOVA `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:615]` |
| 两组 `STATUS`：`0x704`、`0x744` | 读 | — | 中断处理解读写位 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:620-623]` |
| 两组 `INT_MASK`：`0x71C`、`0x75C` | 写 | 0（页错误时，两组都写） | 厂商的页错误回调在中断里屏蔽各组 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:715-738][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:1542-1552]` |
| 两组 `COMMAND`：`0x708`、`0x748` | 写 | 4（清除整个 TLB）；不写 5（页错误已处理），屏蔽已为 0 | 中断处理写这两条命令 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:641-642]` |
| 两组 `INT_CLEAR`：`0x718`、`0x758` | 写 | 读到的 `INT_STATUS` | 中断处理末尾清中断 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:652]` |
| 两组 `INT_MASK` | 写 | 0（打开分页、关闭分页与下电链第 1 步）、3（上电链第 9 步） | Linux 在打开分页之后写 3、关闭分页写 0 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:962、:931]` |

vdec1 的窗口（基址 `0xFDC48000`）与本表同一套偏移与写值（两核是同一 IP，布局相同）：function 段的 `0x480`（读 `0x380` 的状态、写 0 清源与就绪位）、两组 `INT_STATUS`（`0x720`、`0x760`）、`PAGE_FAULT_ADDR`（`0x70C`、`0x74C`）、`STATUS`（`0x704`、`0x744`）、`INT_MASK`（`0x71C`、`0x75C`，打开分页与下电链写 0、上电链末步写 3）、`COMMAND`（`0x708`、`0x748`）与 `INT_CLEAR`（`0x718`、`0x758`）。软复位写的 `0x12C` 与分页的打开关闭见[复位的设计](../reset/design.md)与[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的 vdec1 各节。

## 本模块读写的 AV1 与 VSI 窗口寄存器

AV1 解码器窗口基址 `0xFDC70000`，VSI IOMMU 窗口基址 `0xFDCA0000`。表外不读写；关闭分页（`0x388` ← 0）与打开分页的各笔属于下电链与上电链，见[电源域与时钟的设计](../power-clock/design.md)与[Verisilicon IOMMU 1.2 的设计](../../iommu/vsi-iommu/design.md)。

| 寄存器（窗口内偏移） | 读写 | 写值 | Linux 在同一状态下读写它的依据 |
|---|---|---|---|
| 解码器窗口 `0x004`（swreg1） | 读 | — | 中断处理读它取状态 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:623-639]` |
| 解码器窗口 `0x004` | 写 | `0x00000000` | 中断处理读到状态之后写 0 撤掉电平线 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:423-439]` |
| VSI `0x384` | 读 | — | 中断处理的第一笔读 `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:192-216]` |
| VSI `0x380` | 读 | — | 中断处理读故障 IOVA `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:192-216]` |
| VSI `0x384` | 写 | `0x00000000` | 中断处理清中断状态 `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:192-216]`；上电链打开分页之后清残留写同一值 |

## 依赖

- 依赖[电源域与时钟](../power-clock/README.md)：上电链与下电链由它执行，本模块的标志设在链的末尾（vdec0）、链的末步与第一步（AV1）与第 9 步（编码核 0）。
- 依赖[复位](../reset/README.md)：复位时 `0x380` 已被写 0，解码核的中断不会到来。
- 依赖[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)：故障的读取与清除按它的步骤表执行。
- 依赖[VSI IOMMU](../../iommu/vsi-iommu/README.md)：AV1 分支对 `0x384`、`0x380` 的读取与清源按它的故障解码执行。
- 依赖 GPU 内核驱动的同步例程与 DPC 排队：`RkgDxgkSynchronize`、`DxgkCbQueueDpc`。
- 被[视频引擎与调度](../../engine/README.md)（`VID-ENG`）依赖：作业的完成与出错由本模块的解码结果驱动。
- 被[诊断](../diagnostics/README.md)（`VID-PLAT-DIAG`）依赖：计数在下电行与诊断出参里读出。
