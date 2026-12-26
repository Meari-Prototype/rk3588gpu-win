# 作业执行与完成的设计

本文件写提交怎样按引擎分流与入队、启动作业的九步、ISR 与 DPC 的分工、抢占的应答、并发规则，以及这些选择的理由。逐笔寄存器与判定表见 [reference.md](reference.md)。

## 概述

每个视频引擎一次只执行一个作业。`GPU_VIDEO` 的 `Eng[RKG_VID_ENGINE_COUNT]`（`driver/video.h`）给每个引擎各一套队列、锁与计数：0 是 vdec0（VDPU381），1 是 AV1（VDPU981），2 是编码核 0（VEPU580），3 是 vdec1（VDPU381 的第二个解码核，节点 1 的第二引擎——它的分派与按序上报见[两核调度的设计](../multicore/design.md)，本文件写各引擎共用的队列与上报机制），4 是编码核 1（编码节点的第二引擎），5 是 VDPU121（旧格式解码单元），6 是 rkjpegd（JPEG 解码），7～10 是 VEPU121 的四个编码核，11、12 是 RGA3 的两核，13 是 IEP2（去隔行单元）。vdec0 与 AV1 的节点序固定是 1 与 2；编码核 0 的节点序由节点表按在运行的单元给出（1、2 或 3），VDPU121 与 rkjpegd 依次接在编码节点之后。每套队列的队首是正在执行的作业，其后是等待的作业；同一个节点上系统可能连续提交多次，队列按先来先执行处理。各套队列的队首、锁与计数互不影响。

提交按上下文的节点序选队列：`driver/video_node_calc.h` 的 `RkgVidJobEngineOfNode` 把节点序换成引擎号（vdec0 是 0、AV1 是 1、编码核 0 是 2，节点 1 的第二引擎 vdec1 是 3，VDPU121 是 5，rkjpegd 是 6），其余节点序没有视频引擎；完成与抢占上报按 `RkgVidJobNodeOfEngine` 换回节点序，每个节点各自的最后上报值不与节点 0 混用。引擎描述（描述对象在各单元文件，vdec0 的在 `driver/vdec.c`；`driver/vdec.c` 的指针表 `vidEngDesc` 按引擎号排，十四个引擎都有一项、都是常量）给每个引擎的单元号、"在运行"标志、窗口、作业描述、切换页目录、故障解码、页错误的读回诊断、访存用的影子格式（提交时按它取第 2 版目录或 VSI 的 PTA 页），以及复位与下电用的几项（见[超时与单引擎复位](../engine-reset/design.md)的"按引擎"一节）；节点序由节点表按引擎号换算。

作业路径（提交、启动、DPC 判定、页错误、完成）的函数四个引擎各只有一份，函数体里不按引擎号分支，按引擎不同的部分都取自引擎描述：

| 描述的项 | vdec0 / vdec1 / VDPU121 / rkjpegd | AV1 | 编码核 0 |
|---|---|---|---|
| `UserSeqOff`：写表副本里用户序号的偏移（结果环按它识别作业） | `RKG_VID_SUB_DEC_PRIV.UserSeq` 的偏移（3088；3088 字节提交不读取） | `RKG_VID_SUB_DEC_PRIV.UserSeq` 的偏移（3088） | `RKG_VID_SUB_ENC_PRIV.UserSeq` 的偏移（16400） |
| `NoWindow`：启动时窗口缺失的原因行 | vdec0、vdec1 无；VDPU121、rkjpegd 各输出一行 | 没有 | 写 `failed (encoder window)` 一行 |
| `JudgeAfterStart`：启动位写出之前到达的位不判 | 否 | 否 | 是（`0x020` 在 `0x028` 之前写） |
| `DecErrSnap`：解码核出错状态字，接在完成行与失败行里 | vdec0、vdec1 为 `0x384`～`0x39C`；VDPU121、rkjpegd 无 | 没有 | 没有 |
| `JobSoftReset`：作业后补的软复位（作业描述要求时） | rkjpegd 为 `RkgVidJpgdJobSoftReset`；其余无 | 没有 | 没有 |
| `ResultPut`：上报完成之前写结果环 | 提交包含非 0 用户序号时，将判定与状态读数写入上下文结果环 | 同左 | 读状态段写进上下文的结果环 |
| `PfMasked`：没有作业的页错误也要复位 | 是（ISR 屏蔽两组） | 否 | 是（ISR 屏蔽两组） |
| `PfWaitEnd`：页错误之后等硬件看门狗或软件超时再复位 | 否（立刻复位） | 否（立刻复位） | 是 |
| `PfStatus`、`PfDirRead`：页错误行的状态字段与页目录寄存器的读回 | 那一组的 `STATUS`；两组 `DTE_ADDR` | VSI `0x384`；`0x38C` | 那一组的 `STATUS`；两组 `DTE_ADDR` |
| `Log`：作业开始、切换页目录失败与完成、失败行、拒绝启动行里影子目录的写法、页错误的各行 | `vdec:` 行首，写两组 IOMMU 的读数 | `vdec:` 行首，写 PTA | `vdec:` 与 `video: venc` 行首，写第 2 版目录 |

日志行的原文逐字沿用（探针与开发板判据按行首与关键片段找行），只是从按引擎号的分支移进了描述的日志函数。生命周期上的五行也在 `Log` 里：队列就绪（`RkgVidJobInit`；编码核 0 在编码没有上电时不写）、上电时"等复位"标志清掉或保留、复位工作项分配失败（`RkgVidRstInit`）与停止之后工作项仍在排队（`RkgVidRstDone`）；vdec0 的行首是 `vdec:`，AV1 与编码核 0 的行首是 `vdec: engine <n> (node <m>):`。节点表发布之前（首次启动设备的上电链与它的失败路径）这些行里的节点序取描述的 `NodeEarly`：vdec0 写 1、AV1 写 2、编码核 0 写 0。

`driver/ddi.c` 的三个系统接口同样不按单元号分支，经 `driver/vdec.c` 导出的三个函数按引擎号取描述：

| 接口 | 取的项 | 用途 |
|---|---|---|
| `RkgDxgkQueryEngineStatus` | `RkgVidEngRunning`（本引擎单元的"在运行"标志）；`RkgVidEngSys`（描述的 `Sys`） | 引擎状态的判定；日志行里的编解码字样与节点序之后要不要写单元名 |
| `RkgErResetVideoNode`（`ddi_tdr.c`，单引擎复位的视频节点一支） | `RkgVidEngSys` | 复位行里的编解码字样 |
| `RkgCreateVideoContext` | `RkgVidEngHasResultRing`（描述带 `ResultPut`） | 上下文要不要挂结果环；影子表的失败行按建的是哪一种影子表（`RkgVidNodeShadowSet`）选 |

`Sys` 的三份在 `driver/video_node_calc.h`（`RKG_VID_ENG_SYS`：vdec0 与 AV1 写 `decode`、编码核 0 写 `encode`；`QueryEngineStatus` 一行 vdec0 不写单元名，另两个写 `RkgVidJobUnitName` 给的名字）。

作业描述 `RKG_VID_JOB_DESC`（`driver/video_job_calc.h`）是每个引擎的作业步骤与判定所需的全部数据：第二段的固定笔、要写 0 的地址高半（只有 AV1）、用户条目的窗口前缀、启动位、结束作业的位、就绪位、错误掩码与硬件超时位。逐笔生成、补写与完成判定各只有一份（`RkgVidJobSteps`、`RkgVidJobStep`、`RkgVidJobDumpLines`、`RkgVidJobDumpLine`、`RkgVidJobJudge`），以描述为参数。描述是 vdec0 的 `RkgVidJobVdec0`（`driver/video_job_calc.h`）、AV1 的 `RkgVidJobAv1`（`driver/video_av1_calc.h`）、编码核 0 的 `RkgVidJobVenc`（`driver/video_venc_calc.h`）、VDPU121 的两份（`RkgVidJobV121`、`RkgVidJobV121NoClr`，`driver/video_v121_calc.h`，见下面"VDPU121 的两份作业描述"）、rkjpegd 的 `RkgVidJobJpgd`（`driver/video_jpgd_calc.h`，见下面"rkjpegd 的作业描述"）RGA3 的 `RkgVidJobRga3`（`driver/video_rga3_calc.h`，见下面"RGA3 的作业描述"）与 IEP2 的 `RkgVidJobIep2`（`driver/video_iep2_calc.h`，见下面"IEP2 的作业描述"）。切换页目录是按引擎的执行体：`vidEngVdec0Switch`、`vidEngAv1Switch`（内部执行 VSI 的切换目录表）与 `vidEngVencSwitch`（内部执行编码核两组 IOMMU 的切换目录表），VDPU121 是 `vidEngV121Switch`（一组 `RkgVidMmuBankV121` 的切换表）、rkjpegd 是 `RkgVidJpgdSwitch`（一组 `RkgVidMmuBankJpgd` 的切换表，`driver/video_jpgd_hw.c`），IEP2 是 `RkgVidIep2Switch`（一组 `RkgVidMmuBankIep2` 的切换表，`driver/video_iep2_hw.c`）；`vidEngVdec0Switch` 在 `driver/vdec.c`，其余在各自的单元文件（`vidEngAv1Switch` 在 `driver/video_av1_hw.c`、`vidEngVencSwitch` 在 `driver/video_venc_hw.c`、`vidEngV121Switch` 在 `driver/video_v121_hw.c`）。

### 启动寄存器取用户值与作业后补软复位

作业描述另有三个字段，供启动寄存器同时带格式控制位的单元使用。vdec0、AV1 与编码核 0 的三份描述填"没有"（`StartUserReg` = `RKG_VID_JOB_NO_USER_START`（`0xFFFF`）、`StartUserMask` = 0、`AfterResetIfClear` = 0），它们的笔序与行为因此不变；VDPU121 与 rkjpegd 的描述都用了这三个字段。

| 字段 | 含义 |
|---|---|
| `StartUserReg` | 带启动位、又要取用户值的寄存器（单元内偏移）。`0xFFFF` = 没有：条目的 `Reg` 按 `0xFFFC` 取低位之后比较，永远等不到 `0xFFFF` |
| `StartUserMask` | 用户值里可以并进启动笔的位 |
| `AfterResetIfClear` | 判为完成、且状态读数在这些位上全为 0 时，启动下一个作业之前补一次软复位；0 = 不补 |

- 跳过笔：用户条目里 `Reg` 等于 `StartUserReg` 的每一条生成为跳过笔（`RKG_VID_JOB_ST_SKIP`），不写；启动笔写 `(最后一条这样的条目的值 & StartUserMask) | StartVal`，没有这样的条目时写 `StartVal`。多条时全部跳过、取最后一条，与"按次序逐条写，后写的覆盖先写的"一致；校验不因重复条目拒绝。总笔数不变（`RkgVidJobSteps` 不改），笔号与下标仍一一对应，失败作业补写与日志的笔数口径不变；补写里跳过笔写成 `skip [0x<窗口偏移>] 0x<条目的值>`。启动笔的写值由 `RkgVidJobStartValue` 在生成启动笔时扫描一次条目得出（一次作业一次）。
- 依据：厂商的 `mpp_write_req` 跳过带启动位的寄存器，`run` 的最后写 `reg[en] | START` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2485-2497][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu1.c:410-424]`。不取"同一寄存器先按条目写一次、最后再写一次"：第一次写就可能提前启动单元。
- 跳过笔只在用户条目一段出现，与编码核 0 固定段里的延时笔（`RKG_VID_JOB_ST_DELAY`）是两种笔：延时笔不对应任何条目，跳过笔不等待。
- 作业后补软复位：`RkgVidJobAfterReset(D, Status)` 在 `AfterResetIfClear` 非 0 且 `(Status & AfterResetIfClear) == 0` 时回 1。DPC 判为完成、且它回 1 时，在本引擎的 `VidJobLock` 内、出队与清"在执行"之前调用引擎描述的 `JobSoftReset`：此刻"在执行"仍为 1，别的处理器上的推队列不会在复位当中启动下一个作业。入口在 `DISPATCH` 上执行，只许写寄存器与几十微秒以内的有界轮询，不取别的锁、不等待。入口失败（或描述要求补而没有入口）时，在同一段锁里置"等复位"，放锁之后写一行 `E`（`after-job soft reset error`，写出引擎、节点、栅栏号、返回值、状态读数与掩码；前 16 次写行，之后只计数），仍然报完成（作业本身已完成），再按引擎错误（`RKG_VID_RST_WHY_ERROR`，解码单元的复位行写 `decoder error`）排一次复位，复位完成之前不启动下一个作业。依据：厂商 rkjpegd 的 `jpgdec_finish` 在中断状态的 `soft_rest_rdy`（bit14）为 0、且没有已请求的复位时补一次软复位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:383-421]`；软复位本身是写 `0x004` 的 bit5、在 10 µs 内轮询 bit14 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:281-300]`，在 `DISPATCH` 上可以执行。补软复位放在 DPC 而不放在下一次提交的路径里：DPC 是唯一同时知道判定结果与下一个作业的地方，放到提交路径会让空闲的单元带着没有复位的状态等到下一次提交。失败与超时的作业不补：它们随后走引擎复位。

### rkjpegd 的作业描述

rkjpegd 的作业笔序：固定 1 笔清 `0x004`（上一次作业留下的启动、状态与软复位位一并清掉），然后是按用户条目、内存屏障与启动笔。窗口前缀 `UserBase` 是 0（单元寄存器从窗口 `+0x000` 起），启动寄存器是单元内偏移 `0x004`，它同时带启动位：这一条用户条目生成为跳过笔，启动笔写 `(用户值 & 0x0001009E) | 0x0D`。

| 项 | `RkgVidJobJpgd` |
|---|---|
| 固定笔 | `0x004` ← 0 |
| 用户条目 | 17 条（单元 5 的全部可写偏移，`0x004`～`0x044`） |
| 启动笔 | `0x004` ← `(用户值 & 0x0001009E) \| 0x0D` |
| 笔数 | 20 |
| `EndMask`、`DoneBit`、`ErrMask`、`TimeoutBit` | `0x00003E00`、`0x00000200`、`0x00003C00`、`0x00001000` |
| `AfterResetIfClear` | `0x00004000`（bit14 `soft_rest_rdy`） |

- 允许位是 bit1～4、7、16：`StartVal` 的 `0x0D` 强制 bit0 启动与 bit2、bit3，bit5（软复位使能）不放行，用户条目因此不能在一次作业里再触发软复位。
- `EndMask` 取就绪位 bit9 与错误位 bit10～13 之并，不含 bit6（原始中断，ISR 按它认领）与 bit8：只置这两位时作业不结束，等软件超时。判定只看 `0x004` 的读数与一组 IOMMU 的故障位：`0x340`、`0x4340` 完成，`0xB40`、`0x2140`、`0x540` 失败，`0x1140`、`0x1340` 硬件超时，`0x140` 不结束。rkjpegd 没有可读的出错状态字，失败行只写 `0x004` 与 IOMMU 的读数。
- 作业后补软复位：判为完成而 `0x004` 的 bit14 为 0 时，DPC 在出队之前调用引擎描述的 `JobSoftReset`（`RkgVidJpgdJobSoftReset`，`driver/video_jpgd_hw.c`）。入口执行软复位表（`RkgVidJpgdSeqSoftReset`，轮询上限 `RKG_VID_JPGD_RST_POLLS` = 100 次、每次 1 µs），执行器上下文置 `Quiet`，只写 `0x004` 与 `0x008`；不拉 CRU 的复位线、不重开分页，分页表与 `DTE_ADDR` 都不动。失败时写一行 `E`（停在哪一步、偏移、期望值与最后读数）并返回失败，由通用的失败路径报完成、按引擎错误排复位；成功只在第一次写一行 `I`（`0x004` 复位前后的读数、步数与轮询上限）。
- 依据：`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:281-302、:408-416、:692-716]`。

### VDPU121 的两份作业描述

VDPU121 的作业笔序：先软复位（`0x4E4` ← 0、`0x4E8` ← 1，等 5 µs），再清中断状态（`0x4DC` ← 0），再清缓存（`0xC10` ← 1），然后是按用户条目、内存屏障与启动笔。窗口前缀 `UserBase` 是 `0x400`（解码段从窗口 `+0x400` 起），启动寄存器是单元内偏移 `0x0E4`（窗口偏移 `0x4E4`），它同时带启动位：这一条用户条目生成为跳过笔，启动笔写 `(用户值 & 0x0003F434) | 0x31`。

| 项 | `RkgVidJobV121` | `RkgVidJobV121NoClr` |
|---|---|---|
| 固定笔 | `0x4E4` ← 0、`0x4E8` ← 1、延时 5 µs、`0x4DC` ← 0、`0xC10` ← 1 | 前四笔，没有 `0xC10` 一笔 |
| 用户条目 | 107 条（单元 4 的全部可写偏移，`0x0C8`～`0x278` 去掉 `0x0DC`、`0x0E8`） | 同左 |
| 启动笔 | `0x4E4` ← `(用户值 & 0x0003F434) \| 0x31` | 同左 |
| 笔数 | 114 | 113 |
| `EndMask`、`DoneBit`、`ErrMask`、`TimeoutBit` | `0x00003370`、`0x10`、`0x00003160`、`0x2000` | 同左 |
| `AfterResetIfClear` | 0 | 0 |

- 选哪一份由开关 `VideoLegacyClrCache` 定：上电链读一次（`video_v121_hw.c` 的 `vidV121ClrCacheRead`），换算结果存进 VDPU121 单元的 `ClrCache`，作业生成时按它选描述（`driver/vdec.c` 的 `vidEngJobOf`）。值不存在或为 1 用 `RkgVidJobV121`，0 用 `NoClr`，其它值按 1 并在第一次写一行 `W`。作业期间不变。厂商在 RK3588 上每个作业都写清缓存、主线在 RK3568 上不写，`0xC10` 的含义没有查到，因此保留这个开关供对照。
- `EndMask` 取完成位、错误位与 bit9（片中断）之并 `0x3370`，不含 bit0：bit0 是每一次被认领的中断都会置起的"中断已置"（厂商的 `VDPU2_DEC_INT_RAW`）。`ErrMask` 照厂商 `vdpu_isr` 的 `err_mask`，不含 bit9 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:579-621]`。bit9 放进 `EndMask`：厂商在每一次中断里都结束当前作业；ISR 认领时已整字写 `0x4E4` ← `0x10`（清启动位、关解码时钟），本驱动不用片模式，只有 bit9 而没有完成位的一次中断之后单元不会再完成，不结束作业时只能等软件超时。只置 bit0 而 `EndMask` 里没有位时作业继续，等软件超时。
- 判定只看 `0x4DC` 的读数与一组 IOMMU 的故障位：`0x11` 完成、`0x31` 失败、`0x2001` 硬件超时、`0x201` 失败（只有片中断）、`0x211` 完成（完成位与片中断同在）、`0x01` 不结束。故障位与 vdec0 的同一组（`RKG_VID_JOB_MMU_FAULT`）。VDPU121 没有可读的出错状态字，失败行只写 `0x4DC` 与 IOMMU 的读数。
- 每作业先软复位、之后只等 5 µs、不轮询、不重开分页：依据是主线对 VP8 多实例的注释与开发板判据的 B3、B4 读数（软复位在 5 次读之内归 0、前后 `DTE_ADDR` 相同）。
- 依据：`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:55-70、:353-354、:579-590]`。

### VEPU121 的两份作业描述

VEPU121 的作业笔序：固定笔先写清缓存（`0xC10` ← 1，可省略），再写 `0x19C` ← `0x00000020` 切到 JPEG 编码模式（`[5:4]` = 2；写表校验的 `entry.enc_format` 项保证用户 `0x19C` 的格式位已是 2，这一笔把模式固定下来，其余位写 0），然后是按用户条目、内存屏障与启动笔。窗口前缀 `UserBase` 是 0（单元寄存器从核窗口 `+0x000` 起），启动寄存器是单元内偏移 `0x19C`，它同时带启动位：这一条用户条目生成为跳过笔，启动笔写 `(用户值 & 0x1FF1FFF0) | 1`。四个核共用同一份描述：作业表的偏移是核窗口内的偏移，四核相同，换核的基址由引擎描述的窗口回调给。

| 项 | `RkgVidJobJpege` | `RkgVidJobJpegeNoClr` |
|---|---|---|
| 固定笔 | `0xC10` ← 1、`0x19C` ← `0x00000020` | 只有 `0x19C` ← `0x00000020` |
| 用户条目 | 184 条（单元 6 的全部可写偏移 `0x000`～`0x2DC`；提交上限 384 条） | 同左 |
| 启动笔 | `0x19C` ← `(用户值 & 0x1FF1FFF0) \| 1` | 同左 |
| 笔数 | 188 | 187 |
| `EndMask`、`DoneBit`、`ErrMask`、`TimeoutBit` | `0x76`、`0x06`、`0x70`、`0x40` | 同左 |
| `AfterResetIfClear` | 0 | 0 |

- `0x1FF1FFF0` 是宏块高 `[28:20]`、宏块宽 `[16:8]`、帧类型 `[7:6]` 与格式 `[5:4]`：启动笔只取用户值里定义过的位，bit0 启动位恒置；未定义的位（含 bit3 熔丝）与高位不并进启动笔。写表校验另保证宏块宽高非 0，启动笔照用户值写出。
- 判定只看 ISR 存下的 `0x1B4` 读数与一组 IOMMU 的故障位：`0x1403`、`0x11405`、`0x11407` 完成——`DoneBit` 是 bit1（帧完成）与 bit2（片完成）之并 `0x06`，任一位为 1 都算完成，错误掩码内没有位时才判完成（分段编码的非末段以 RST 收尾、开片完成中断）；`0x1441`、`0x1443` 硬件超时；`0x1411`、`0x1421`、`0x1423` 失败；`0x1409`、`0x1401`（只有 bit0 原始中断或 bit3 熔丝）与 0 不结束，等软件超时。错误掩码 `0x70` 是 bit4 总线错、bit5 缓冲满与 bit6 硬件超时之并。
- 两份描述而不是一份加条件笔，照 VDPU121 的做法：选哪一份由开关 `VideoJpegeClrCache` 定（缺省写清缓存，= 0 时不写）。`0xC10` 的含义没有查到：厂商在 RK3588 上每作业写、主线不写，保留开关供对照。
- 每作业不复位：厂商只在错误后复位（`vepu_isr` 置 `reset_request`），失败与超时走现有的按引擎复位路径。页目录切换与清 TLB 在作业表之前由 `RkgVidMmuSwitchRun` 做（现有模型，所有单元相同），不在描述里。
- 结果环随描述（照编码核 0）：四项描述的 `UserSeqOff` 是 `RKG_VID_SUB_ENC_PRIV.UserSeq` 的偏移（16400，提交私有数据末尾的 8 字节），`ResultPut` 是四个读回包装（`vidEngJpege0ResultPut`～`3`，各传各的核号）。`RkgVidEngHasResultRing` 对引擎 7～10 为真，建单元 6 的上下文时经现有路径挂 16 项的结果环；DPC 判定之后、上报之前由它读执行作业的那个核的 `0x0D4` 与 `0x1A0`（该核在运行、窗口已映射时），连同 ISR 存下的 `0x1B4` 交给 `RkgVidJpeResultFill` 换算（`BsBytes` 在内核里除以 8），写进上下文的结果环；读不到时判定照填、读数全 0、`ReadOk` = 0——用户态等的是这个用户序号，环里不缺项。取回仍走 Escape `VIDEO_ENC_RESULT`（0xE0A），定位链的单元判定收单元 3 与单元 6 两个编码单元，入口语义不变。
- 依据：`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vepu2.c:36-79、:60-74、:357-397]`、`[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu2_hw_jpeg_enc.c:154-156、:189-197]`。

### RGA3 的作业描述

RGA3 的作业只用从模式：固定三笔先写系统段（`0x000` ← `0x804`、`0x008` ← 0、`0x004` ← 0，这个次序照厂商 `rga3_set_reg` 的从模式分支），然后是 48 个命令寄存器（单元 7 写表的全部可写偏移 `0x100`～`0x1BC`）、内存屏障与启动笔 `0x000` ← `0x805`（预写值 | bit0 `rga_start`）。窗口前缀 `UserBase` 是 0：写表条目的偏移就是核窗口内的偏移。两核共用同一份描述 `RkgVidJobRga3`（`driver/video_rga3_calc.h`）：作业表的偏移是单元窗口内的偏移，两核相同，换核的基址由引擎描述的窗口回调给。

| 项 | `RkgVidJobRga3` |
|---|---|
| 固定笔 | `0x000` ← `0x804`、`0x008` ← 0、`0x004` ← 0 |
| 用户条目 | 48 条（单元 7 的全部可写偏移 `0x100`～`0x1BC`） |
| 启动笔 | `0x000` ← `0x805` |
| 笔数 | 53 |
| `EndMask`、`DoneBit`、`ErrMask`、`TimeoutBit` | `0x3F3FCEEF`（`RKG_VID_RGA3_INT_ALL`）、`0x09`、`0x3F3FCEE6`、0 |
| `AfterResetIfClear` | 0 |

- 只做从模式的原因：主模式要内核把命令缓冲放进 IOMMU 的地址空间，本驱动的写表在内核内存里；厂商在 IOMMU 设备上同样只用从模式，注释原文 "Currently there is no iova allocated for storing cmd for the IOMMU device, so the iommu device needs to use the slave mode" `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2134-2136]`。`0x804` 是 `RGA_LGC_CLK_ON`（bit2）与 `FRMEND_AUTO_RSTN_EN`（bit11）之并，`CMD_MODE`（bit1）为 0 `[参考: 同文件 :2179-2181][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:73-81]`。
- `0x804` 与 `0x805` 由内核定死，不由用户给：`SYS_CTRL` 在系统段，写表的校验范围只有命令段（用户写不到），启动位也只能由内核写。
- 中断使能不在作业里写：上电链与单元复位入口已写 `INT_EN` ← `0x3F3FCEEF`，与本描述的 `EndMask` 同一张位图；每作业不复位，失败与超时走现有的按引擎复位路径。
- 判定只看 ISR 存下的 `INT_RAW` 读数与一组 IOMMU 的故障位：厂商对单任务把 `FRM_DONE`（bit0）与 `CMD_LINE_FINISH`（bit3）任一置起当作完成 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2290-2294]`，`RkgVidJobJudge` 对 `DoneBit` 判"任一位为 1"，两位都收。错误掩码 `0x3F3FCEE6` 是厂商 `m_RGA3_INT_ERROR_MASK` 的 22 个错误位（bit1 `RGA_MMU_INTR`、bit2 读总线错、bit15 写总线错等）`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/include/rga3_reg_info.h:83-144]`；bit4 与 bit8（两个窗口读完，厂商注释 "not error"）与 bit13（厂商注释该信号无效，每次都会拉起）不在 `EndMask` 里，只置它们时作业不结束，等软件超时。RGA3 没有硬件超时位（厂商头的中断位里没有超时位），`TimeoutBit` 为 0，作业不结束时由按引擎的 1.2 秒软件预算收尾。
- 判定位的依据与误差：bit4、bit8 是"窗口读完"而不是帧完成，进 `EndMask` 会让只读完一个窗口的半途状态提前结束作业；bit13 每次都拉起，进任何掩码都会误判。
- 结果环：RGA3 不是解码单元，不挂结果环（`ResultPut` 为空，提交私有数据 3088 字节、不带用户序号）。

### IEP2 的作业描述

IEP2 的作业按厂商每个作业的写法：固定三笔先写内核定的三个寄存器（`0x008` `WORK_MODE` ← 1、`0x050` `TIMEOUT_CFG` ← `0x83FFFFFF`、`0x020` `INT_EN` ← `0x33`），然后是 60 个配置寄存器（单元 8 的全部可写偏移 `0x004`～`0x17C`）、内存屏障与启动笔 `0x000` ← 1。窗口前缀 `UserBase` 是 0：写表条目的偏移就是窗口内的偏移。

| 项 | `RkgVidJobIep2` |
|---|---|
| 固定笔 | `0x008` ← 1、`0x050` ← `0x83FFFFFF`、`0x020` ← `0x33` |
| 用户条目 | 60 条（单元 8 的全部可写偏移 `0x004`～`0x17C`） |
| 启动笔 | `0x000` ← 1 |
| 笔数 | 65 |
| `EndMask`、`DoneBit`、`ErrMask`、`TimeoutBit` | `0x31`、`0x01`、`0x30`、`0x20` |
| `AfterResetIfClear` | 0 |

- 三个固定寄存器由内核写：`WORK_MODE` 固定 IEP2 模式（厂商在 RK3588 上只用这一种），`TIMEOUT_CFG` 保证每个作业都会结束（页错误之后要等它收尾），`INT_EN` 与上电链、单元复位入口写的是同一个值 `0x33`。用户写表里没有这三个偏移，写不到它们 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:394、:465-466、:626-630]`。
- 判定只看 ISR 存下的 `INT_STS` 读数与一组 IOMMU 的故障位：`0x1`、`0x3` 完成；`0x10`、`0x11` 失败（总线错）；`0x20`、`0x21`、`0x30` 硬件超时；`0x2`（只有 OSD 区超限）与 0 不结束，等软件超时。OSD 区超限不在结束位里：厂商的中断处理对它回应 `IRQ_NONE` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h:43-58][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:649-664]`。
- 页错误之后不立刻复位（照厂商）：ISR 屏蔽一组 IOMMU 的中断，作业由硬件超时收尾之后再复位，与编码核同一支（`PfMasked`、`PfWaitEnd` 都为真）。
- 结果环：与编码、解码同一套环仓库（`Dev->Vid->EncRes` 的链表、锁与 `RingSeq`/VM 核对），每个 IEP2 上下文一个 16 项的环，环项是 `rkgpu_video_iep_result`（264 字节的检测寄存器原值）。`UserSeqOff` 是 `RKG_VID_SUB_ENC_PRIV.UserSeq` 的偏移（16400，单元 8 与编码共用提交私有数据），`ResultPut` 是 `vidEngIep2ResultPut`：判定之后、上报之前由 `RkgVidIepResultSnap` 读回检测寄存器（IEP2 在运行、窗口已映射且本次判定了正在执行的作业时；否则只填判定、`ReadOk` = 0）。环的类型由单元的类别决定（编码、解码、IEP2 三类），建上下文时按节点的单元号选中其中一类，查找与写入都核对类别，三类不会串槽。用户态经 Escape `VIDEO_IEP_RESULT`（0xE0C）按用户序号取回，字段与读的次序见[诊断的接口](../../../kmd/diagnostics/diag-escapes/reference.md)的 0xE0C 一节。
- 中断使能不在作业之外另定：`0x020` 是固定三笔的最后一笔，与 `EndMask` 同一张位图。

| 环节 | 谁执行 | IRQL |
|---|---|---|
| 提交分流、校验、入队 | `driver/ddi.c` 的提交入口 | `PASSIVE` |
| 启动下一个作业 | 提交入口（队列空闲时）、DPC | `PASSIVE`、`DISPATCH` |
| 读状态、清源、上报完成 | ISR | `DIRQL` |
| 启动下一个、写日志 | DPC | `DISPATCH` |
| 超时与复位 | 系统工作项（`driver/vid_reset.c` 的复位工作项） | `PASSIVE` |

## 提交分流

`RkgDxgkSubmitCommandVirtual` 现有的第一段判定是分页提交与上下文类型。视频提交在"普通上下文"分支之前判定，条件是上下文对象的 `Video` 字段为 1。

| 条件 | 处理 |
|---|---|
| 上下文为视频上下文，`DmaBufferSize` 为 0 且写表里没有条目（或私有数据读不出来） | 空提交：入队为"只报完成"的作业，轮到时按序完成，与现有的空提交相同 |
| 上下文为视频上下文，`DmaBufferSize` 为 0 但写表里有条目 | 仍然执行，写一行 `W`：单元不读 DMA 缓冲，一次合法的作业可以带 0 字节命令缓冲。开发板实测用户态的 0 字节提交到不了这里（`dxgkrnl` 受理但不下发 `[推断]`），这一档只在系统送来的提交上出现 |
| 上下文为视频上下文，分页标志置位 | `STATUS_INVALID_PARAMETER`，写原因：视频上下文没有分页记录 |
| 上下文为视频上下文，其余 | `RkgVidSubmit`（`driver/vdec.c`）：校验、拷进队列、必要时启动，回 `STATUS_SUCCESS` |
| 其余 | 现有分支，逐字不变 |

- 判据是上下文对象的 `Video` 字段：视频单元没有命令处理器、不建组（`Group` 为 `NULL`），因此这一支必须排在"普通上下文"分支之前，判在分页分支之前。
- 私有数据在提交入口一次复制进队列（非分页副本：解码节点接受 3088 字节与带 8 字节用户序号的 3096 字节两种长度，编码节点接受 16408 字节）：此后用户态修改输入缓冲不影响该作业，驱动也不再访问用户态缓冲。写表位于私有数据缓冲开头用户态驱动的一段，长度由 `RkgVidSubPrivPlan` 按 `DmaBufferUmdPrivateDataSize` 判定，不按整块缓冲的 `DmaBufferPrivateDataSize` 判定 `[SDK: d3dkmddi.h:5218-5232]`。副本分配失败时返回 `STATUS_INSUFFICIENT_RESOURCES`，作业不入队。
- 校验不通过时作业仍入队，但带"只报完成"标记：系统按提交栅栏号等完成通知，不登记会使该进程的等待永不结束。它必须等前面的作业都报完才报，否则节点 1 的完成号会倒退——因此排进同一队列、按同一顺序出队，而不是走 3D 的延迟完成表（那张表报的是节点 0）。
- 空提交与"只报完成"的作业共用 `RKG_VID_JOB_F_NOEXEC`：它们完成时不写任何寄存器。
- 视频提交按节点表进 `Eng[节点序对应的引擎号]`。`RkgVidJobUnitOfEngine` 给出本引擎期望的写表单元号，校验按它选表（`RkgVidValidSubmit` 的期望单元号）：写表的单元号与上下文的节点不一致时按原因码 2 拒绝，`RkgVidJobUnitName` 给出拒绝行里的单元名。节点序在节点表里没有视频引擎时回 `STATUS_INVALID_PARAMETER`。
- 两引擎节点（节点表的引擎集合有两位，见[两核调度的设计](../multicore/design.md)）在提交入口多一步分派：同一把节点上报表锁里查上下文的绑定（有在途作业就进它绑定着的引擎；绑定表满时按上报表链表回退）、按 `RkgVidMcPick` 在两个引擎里选队列深度较小的可用引擎、把上下文的在途数加一并把作业按提交次序登记进节点的上报表。选引擎与登记必须同一把锁，否则两个线程同时提交同一上下文可能各选一个引擎。单引擎节点没有这一步，直接进主引擎。分派之后本引擎的提交计数（`VidSubmit`、`VidSubmitOk`、各原因的拒绝）按选中的引擎记。

## 启动作业

前提是该进程的影子页目录已建立（见[影子页表](../../iommu/shadow-tables/design.md)），本引擎在运行，本引擎的队列空闲。五道判定按固定顺序做（纯函数 `RkgVidJobStartCheck`，`driver/video_job_calc.h`）：第一道读的是引擎描述的"在运行"标志与窗口，"在运行"是本引擎单元（描述的 `PwrUnit`）的 `Running`；窗口 vdec0 就是 `Vdec0`，引擎 1 就是 `Av1`，引擎 2 就是编码核窗口（两块窗口都映射齐才算有窗口）；启动序列的笔数与逐笔生成按该引擎的作业描述，切换页目录取自引擎描述（vdec0 的 `vidEngVdec0Switch` 内部执行 `RkgVidMmuSwitchRun`）。

| 序 | 判定 | 不满足时 |
|---|---|---|
| 1 | "视频在运行"为真，且 vdec0 的窗口有映射 | 一笔寄存器都不写：视频可能已断电，写它的寄存器会挂总线 |
| 2 | 视频没有被标为失效（上电链、复位或整卡复位失败时置起） | 不启动：单元停在哪里不知道，一笔寄存器都不写；日志与"没有在运行"分开写 |
| 3 | 没有等复位的原因（上一个作业有错误位或页错误） | 不启动，留在队列里等复位 |
| 4 | 队首有一个要执行的作业 | 没有就什么都不做 |
| 5 | 作业记下的影子目录物理地址不为 0 | 拒绝该作业：`DTE_ADDR` 写 0 等于打开分页却指向物理 0 |

判定 1 排在最前：视频关闭时启动作业会读到、写到断电单元的寄存器。

推队列（`vidJobPump`）在这五道判定之前另有一道：本引擎"复位待处理"（`VidResetAsk`）为真时放锁返回，不启动、不写拒绝行、不计 `VidRefused`。复位期间到达的作业仍然校验、入队，留在队列里等复位（见[超时与单引擎复位的设计](../engine-reset/design.md)的"复位之后的恢复"）；复位成功之后复位体的推队列按序启动它们。不写拒绝行的原因：`not started: waiting for the engine reset` 是复位异常的迹象（`vdecprobe` 的 `empty_no_reset` 与本模块测试第 10 条按它判失败），复位期间留队等待是正常状态。不执行的作业（空提交、拒绝）在这一道之前按序报完成：报完成不写寄存器，复位期间照旧放行。

| 步 | 动作 | 依据 |
|---|---|---|
| 1 | 两组切换页目录：分页打开时进入停顿，在停顿中写 `DTE_ADDR` ← 本进程影子目录物理地址的第 2 版编码、读回核对 `[31:4]`、写命令 4（清除整个 TLB），再退出停顿。任一组失败时不做第 2～8 步 | 切换页目录后才能访问本进程的缓冲；主线只在停顿中写这个寄存器 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:950-973]`；启动之前清 TLB，与厂商驱动相同 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:551-552]`。步骤表见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"切换页目录" |
| 2 | 写 `0x02C` ← `0x01000062` | 打开时钟门控（bit1）、硬件超时（bit5）、缓冲空的状态位（bit6）与像素范围检测（bit24），中断不屏蔽（bit4 为 0）`[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-regs.h:70-88][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:235-238]` |
| 3 | 写 `0x380` ← 0 | 清上一个作业留下的状态位：`0x380` 是状态寄存器，没有使能位，厂商内核与主线只在中断处理里读它、再写 0 `[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:855-871][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-regs.h:38-42][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1460-1476][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-657]` |
| 4 | 写 cache 尺寸 `0x51C`、`0x55C`、`0x59C` ← `0x13`；写清 cache `0x510`、`0x550`、`0x590` ← 1 | 与厂商驱动相同，六个寄存器由内核写 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:533-539]` |
| 5 | 按条目数组的顺序写用户条目 | 每条寄存器只出现一次（校验已保证），顺序不影响结果 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:541-549]` |
| 6 | 写内存屏障 | 启动位之前必须把前面的寄存器写出去 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:559-560]` |
| 7 | 写 `0x028` ← 1 | 启动位，最后一个写 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:561][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:71-74]` |
| 8 | 起动本作业的超时计时 | 每作业 1.2 s（严格早于 TDR 假设 2 s），见[超时与单引擎复位](../engine-reset/design.md) |

- 第 1 步失败（停顿命令没有应答，或 `DTE_ADDR` 读回与写值的 `[31:4]` 不同）时不写启动位、不起动计时：作业出队，按失败报完成，计 `VidJobFail` 与 `VidSwFail`，前 16 次写一行 `E vdec: job <N> failed (page directory switch): ...`（行文见 [reference.md](reference.md) 第 7 节），然后推下一个作业，下一个作业从头再切换一次。不置"等复位"、不排复位：启动位没有写，单元没有执行这个作业，没有要靠复位才能清掉的状态；停顿命令可以重发，下一个作业从头再切换一次。排复位反而会让复位体清队列，连带清掉排在后面、本可正常执行的作业。
- 第 1 步由 `driver/rk_iommu_v2.h` 的 `RkgVidMmuSwitchRun` 执行；第 2～7 步由 `RkgVidJobStep` 按 vdec0 的作业描述逐笔生成（固定的 8 笔、用户条目、屏障、启动位），这张表不含 IOMMU 的寄存器。
- 第 2 步的取值 `0x01000062` 与 MPP、主线相同：MPP 在三种格式上都置 `dec_clkgate_e`（bit1）`[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:480][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1044][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:794]`，三种格式的统计设置都置 `pix_range_detection_e`（bit24）`[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:177]`；`dec_timeout_e` 与 `buf_empty_en` 置 1、`dec_irq_dis` 为 0。软复位时同一寄存器写 `0x00100000`（bit20 `softrst_en_p`），见[复位](../../platform/reset/design.md)。
- 第 2 步的两位里 `buf_empty_en` 仍未验证；`dec_timeout_e`（bit5）已上板验证——切片 `VID-VKV-DEC:cts-video`（包 `30.26.1214.2315`，HwSch 1）出现 36 条 `E vdec: job <N> failed (timeout)`，签名逐字相同（`0x380 = 0x00000023`、`fail bits 0x00000020`、`0x384/0x388/0x38C = 0/0/0`、两组 IOMMU 干净），而驱动侧 2 秒预算一次都没到（`timed out after … us` 0 行；该包对应旧预算 2 s，现行每作业软件预算 1.2 s）。阈值是**调用方**写表里的 reg032（公共段 `0x080`，四档，内核不写，见[公共层的接口](../../decode-regs/common/reference.md)第 1 节）：失败作业的实测时限 26637 µs（首档 `0x00EFFFFF`）与 80153 µs（第二档 `0x02CFFFFF`）反推都是 590 MHz，即恰好等于 reg032 个核周期——超时位是"到点"置起来的，不是被提前掐断；同一时段的成功作业最慢 13656 µs。因此没有按原来的退路清掉 bit5：清掉之后这 36 条会变成等满 2 秒再失败（该读数来自旧预算；现行 1.2 s），既掩盖"单元真停住"那一类，也让每次失败多花 1.9 秒。归属由失败行后面的一行 `W` 给出（`vdec: engine <n> (node <n>): job <N> hardware timeout ownership: …`，判据 `RkgVidJobTmoVerdict` 的四档 late / no threshold / cold / stalled，行文见 [reference.md](reference.md) 第 7 节）。
- reg032 的下限钳制：驱动不写这一格时，调用方给的档位同时是"一帧最多能跑多久"。切片 `VID-VKV-DEC:cts-video`（请求 `20261215-1537-board-run`）的 21 条硬件超时给出取值分布：12 条 `0x00EFFFFF`（实测 26545～26950 µs）、9 条 `0x02CFFFFF`（79962～81704 µs），反推 577～592 MHz 各行一致；同一切片 183 个完成作业最慢 14545 µs。四档里的前三档（`0x00EFFFFF` ≈ 26 ms、`0x02CFFFFF` ≈ 79 ms、`0x04FFFFFF` ≈ 140 ms 按 600 MHz 折算）都短于驱动自己的每作业软件预算 1.2 秒，于是合法而慢的一帧在预算之前就被单元掐断。改动是钳制而不是改判定：低于下限的取值不采用、改写下限（`RKG_VID_JOB_TMO_AXI_MHZ` 600 MHz 折算的 1.0 s 下限 = `0x23C34600`；12-15 那一版起采用的旧下限是 2 s = `0x47868C00`），高于下限（第四档 `0xFFFFFFFF` ≈ 7.2 s）照用，写表里没有这一格时用下限补写一格（不补写会留着上一个作业的值，那可能正是被钳掉的小阈值）。下限取 600 MHz 的理由：主线用 AXI 时钟把这一格折成时间（`rkvdec.c` 的 `rkvdec_schedule_watchdog`：watchdog = 2 × 阈值 ÷ axi_rate），板上反推最多 592 MHz，故下限在硬件侧折回约 1.0135 s（592 MHz）～1.0399 s（577 MHz），严格早于 1.2 s 的软件预算与 TDR 假设 2 s（Floor < 预算 < TDR；旧下限 2 s 在板上折回 2.03 s，与预算、TDR 同窗）——驱动的每作业定时器先到，硬件这一档只作为最后的处理。只对 VDPU381 的两个解码核做（单元 1、2 的公共段最后一格），AV1 与编码核的同偏移不是这个意思。行文见 [reference.md](reference.md) 第 7 节的两行（启动作业处的"调用方给的值 / 实际用的值"与硬件超时的归属读数）。未修的部分：这 21 条是不是"真慢"仍要板上读数回答——钳到下限之后它们要么在 1.2 秒内完成，要么由驱动的软件超时收尾（每条多花约 1.2 秒（旧预算下约 1.9 秒），21 条约 25 秒）；若仍然超时，方向在码流与访存一侧。
- 第 3 步写 0 的理由：`0x380` 是状态寄存器，bit0 是中断、bit1 是中断的原状态、bit2～bit9 是各状态位，没有使能位；写非 0 的 `0x3FC` 会把错误位与超时位直接置起，每个作业都会被判失败 `[推断]`。写 0 清掉上一个作业留下的状态位，与 ISR 的清源、软复位的第 1、5 步相同；后者已在板上走过（`D video: reset-soft step 1 vdec0 0x480 <= 0x00000000`）。依据见 [reference.md](reference.md) 第 5 节。
- 第 4 步的 cache 尺寸值 `0x13` 是 `RKVDEC_CACHE_PERMIT_CACHEABLE_ACCESS`、`RKVDEC_CACHE_PERMIT_READ_ALLOCATE`、`RKVDEC_CACHE_LINE_SIZE_64_BYTES` 三位 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h:90-92]。
- 启动不逐笔写日志：前 64 次启动只写"作业开始"与"切换页目录完成"两行，写完之后叫醒落盘线程（`GpuLogPersistAsync`），不同步落盘。原因：启动在锁外写寄存器时持着"正在启动"的计数（`VidJobStartRef`），清队列要等它归 0 才能释放作业；逐笔写行并同步落盘时每笔约 3 ms，开发板实测 174 笔的一次启动约 550 ms，这段时间里进程销毁、下电与复位的清队列都只能等。不写逐笔日志时一次启动在数十微秒内写完。
- 作业失败时补写写表：错误位、硬件超时、每作业 1.2 秒软件超时、页错误与切换页目录失败的作业，从作业里的写表副本按启动时的次序把第二段的全部笔补写一次（每行 8 笔，行文见 [reference.md](reference.md) 第 7 节），判读失败帧时据此核对写进单元的每一个寄存器。补写按前 16 个作业限次。正常完成的作业不补写：输出不对而作业判"完成"的帧，写表由探针的 `-dump` 在电脑上给出。
- 第 1 步的每一笔都有界：轮询超时之后停在失败步，原因行写出组、步号、寄存器、期望值与最后读数，因此不需要逐笔日志来定位卡在哪一步。
- SRAM 行缓冲（见 [SRAM 行缓冲](../../iommu/sram-rcb/design.md)的"提交与启动的替换"）：作业带替换标志、且本引擎的描述有窗口时（vdec0 与 vdec1），第 5 步的用户条目里固定表那八类行缓冲写成窗口内的地址（窗口 IOVA 加块内偏移），INTER_ROW 与 FILT_COL 保留用户态给的地址；只改写值，笔数、笔序与偏移不变。没有窗口的引擎（AV1、编码核 0 与编码核 1）一笔都不替换。失败作业补写写表时仍写用户态的原值，替换的笔数与窗口另写一行。每个解码核在每次启动设备之后，第一个替换过且判为完成的作业读回十个行缓冲寄存器写一行 `I`。

引擎 1（AV1）的启动分两段。第一段是 VSI 的切换目录（`vidEngAv1Switch`，`driver/video_av1_hw.c`）：关闭分页，写 `0x38C` ← 本进程 PTA 页的物理地址，再按打开分页的整张表重新打开、刷 TLB、读回 `0x388` 的 bit0 为 1（PTA 基址只在分页由关到开时生效）。VSI 没有停顿与命令寄存器，只在单元空闲时切换（队首作业开始之前，上一个作业已报完成）。第二段由 `RkgVidJobStep` 按 AV1 的作业描述生成：`swreg1` ← 0、作业校验的地址表（65 条，`driver/video_wtab.h` 的 `RkgVidValidVdpu981Address`）里每个地址的高半寄存器 ← 0、用户条目、内存屏障、`swreg1` ← bit0。AV1 的寄存器号就是窗口内的字节偏移，没有 vdec0 的 `0x100` 前缀；地址寄存器成对排列，高半在低半之前 4 字节。完成判定只看 `swreg1`：bit12 为就绪、bit13～18 为错误掩码（`0x7E000`）、bit18 为硬件超时。逐笔与判定表见 [reference.md](reference.md) 第 10 节。

引擎 2（编码核 0）的启动分两段。第一段与 vdec0 是同一张切换目录的表（`RkgVidMmuSwitchTable`），组基址换成编码核 IOMMU 组窗口的 `+0x00` 与 `+0x40`（`RkgVidVencMmuBank`），执行体是 `vidEngVencSwitch`（`driver/video_venc_hw.c`）：分页打开时进入停顿，在停顿中写两组的 `DTE_ADDR`、读回核对 `[31:4]`、清整表 TLB，再退出停顿。任一组失败、或组窗口没有映射时，第二段一笔都不写，作业按失败完成。第二段由 `RkgVidJobStep` 按编码核 0 的作业描述生成：`0x014` ← 2 → 延时 5 µs → `0x014` ← 0 → `0x5300` ← 2 → `0x020` ← `0x1F7`、`0x024` ← 0、`0x028` ← `0xFFFFFFFF` → `0x304` ← 0 → 用户条目 → 内存屏障 → `0x010` ← `0x100`。编码核的寄存器号也是窗口内的字节偏移（没有 `0x100` 前缀）；启动位永远是最后一笔，它之前必有一笔屏障；`0x014` 的两笔之间是一笔纯延时，不能插别的寄存器写。完成判定只看 `0x02C`：bit0 完成、bit8 看门狗（判定名写 `timeout`）、bit4～bit7 与 bit9 是错误位；页错误由两组的 `INT_STATUS` 给出，排在最前。只有完成位与错误位结束作业：链表节点完成、安全清除完成与片完成（bit1～bit3）单独置起时作业继续，与厂商的中断处理相同 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:1766-1796]`。码流溢出（bit4）判失败：厂商在溢出时移动写指针继续编码，本驱动不做。逐笔与判定表见 [reference.md](reference.md) 第 11 节。

编码核 0 的作业只在"编码在运行"为真时启动：`VideoEnc` 为 0 时编码节点不在节点表里，引擎 2 不会收到提交；编码单元的 `Running` 为假时第一道判定不通过，一笔寄存器都不写。重启之后 `EncState` 为"失效"时第二道判定不通过，一直到设备重新启动。

## ISR

`RkgDxgkInterruptRoutine` 在显示分支之后、`HwOn` 判断之前调用 `driver/video_hw.c` 的 `RkgVidIsrAll`，它按 `RkgVidIsrOrder` 经单元描述第一个调到 `RkgVidIsr`；这个调用点与它的实现（`driver/video_hw.c`）本模块一处都不改：ISR 不认识作业，"视频在运行"为假时立即返回、不读视频寄存器，认领的判据也只有两处读数非 0。

ISR 只做四件事，都在 `DIRQL` 且不等待、不分配、不写日志：

1. 读 `0x380`，把读到的值并进待处理位。
2. 写 `0x380` ← 0，清掉本次认领的状态位。写 0 是厂商驱动的清源做法 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-659]`。
3. 读两组的 `STATUS`、`PAGE_FAULT_ADDR`，并进待处理位，按[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/design.md)的顺序清源。
4. 排 DPC。

完成与否不在 ISR 里判断：ISR 只把读数放进待处理位，判定在 DPC 里做。原因是一个作业的完成要上报给系统、要启动下一个、要写日志，这三件事都不能在 `DIRQL` 里做。

## DPC

`RkgDxgkDpcRoutine` 调 `driver/video_hw.c` 的 `RkgVidDpcAll`，它先调 `RkgVidJobDpc`（本模块），再按 `RkgVidDpcOrder` 调各单元的 DPC（`RkgVidDpc` 排第一）：前者判作业、上报、启动下一个，后者照旧按位计数并写第一行日志。`RkgVidJobDpc` 取走 `0x380` 与两组 `INT_STATUS` 的待处理位，交接给 vdec0（引擎 0）的 `VidJobTakeVdec0` 与 `VidJobTakeMmu[]`，再按 vdec0 的作业描述判定（`RkgVidJobJudge`）。AV1 的读数与判定在 `RkgVidAv1Dpc` 里接入：它取走 `swreg1` 与 VSI `0x384` 的待处理位之后调用 `RkgVidAv1JobDpc`（本模块），后者把 `swreg1`、由三个 VSI 状态位映射出的故障位与 `0x384` 的原值交给同一个 `vidJobDpcRun`（引擎 1；`0x384` 的原值由 `RkgVidVsiFault` 解出种类与地址，故障归属到节点 2）。随后的 `RkgVidDpc` 只计这两个交接字段，逐位计数与"同一原因只写第一次"因此不重复也不遗漏。判定表如下：

vdec1（引擎 3）的待处理位（`IrqPendVdec1` 与 `IrqPendVdec1Mmu[]`，`video_vdec1_hw.c` 的 ISR 并进来）也由 `RkgVidJobDpc` 取走（经 `vidJobDpcRun` 之前的 `vidVdec1JobDpc`），它是这三个字段唯一的取走者，DPC 里没有 vdec1 自己的入口：同一份位在这里交给引擎 3 的判定（`vidJobDpcRun`，行义与 vdec0 完全相同——位义、判定表与页错误的处置都是 vdec0 的那一份，窗口与故障读数是 vdec1 自己的），随后按 vdec0 的同一张解码表逐位计数并写第一行。取走之后到达的位留给下一次 DPC（ISR 每次认领都排 DPC），与 vdec0 同一规则。没有正在执行的作业时（例如 `VideoEnable` 为 0 而 `VideoDec1` 为 1）`vidJobDpcRun` 不动队列、不报完成，读数只计数；故障按"没有作业"计数并写一行 `W`（只写第一次），页错误另排一次引擎 3 的复位（重新打开分页并补写屏蔽）。

| 判断 | 条件 | 动作 |
|---|---|---|
| 页错误 | 两组的 `INT_STATUS` 有页错误或总线错 | 按[视频页错误](../../iommu/page-faults/design.md)处理 |
| 完成 | `0x380` 的 bit2（就绪）置起，且错误掩码（bit3、bit4、bit5、bit7）里没有位置起 | 上报 `DMA_COMPLETED`，启动下一个作业 |
| 硬件超时 | 其余情况里 bit5 置起 | 与失败同一处理，判定名写 `timeout` |
| 失败 | 其余一切：错误位置起，或中断到了而就绪位没有置起 | 上报完成（按失败），写一行 `E` 级日志记下状态位与两组 IOMMU 的读数，排一次复位视频引擎 |

- 判定按主线写：主线的中断处理只要就绪位置起就完成、否则失败 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1460-1476][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:423-438]`；厂商内核在中断之后无条件结束作业，读数与错误掩码相交时另请求复位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-717][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:675-688]`。两家都没有"中断之后继续等"，因此 vdec0 与 AV1 的每一个中断都结束作业（作业描述的 `EndMask` 取全部位），读数为 0 且没有故障时不判定。
- bit3～bit8 是总线错、错误、超时、缓冲空、colmv 参考错、cabac 结束 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h:60-69]。厂商驱动把 `0xf0`（bit4～bit7）当作错误掩码触发复位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:82]`。
- 缓冲空的位（bit6）不在错误掩码里：随就绪位一起置起时判完成。MPP 的用户态把缓冲空当作帧错误 `[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:930-932]`；是否把它并进错误掩码，要用一致性码流上板核对。
- 开发板实测：正常完成的读数是 `0x00000107`（两个中断位、就绪与 cabac 结束），硬件超时是 `0x00000023`。
- 上报完成走全驱动共用的每节点上报器（`driver/ddi.c` 的 `RkgReportCompleted`、`RkgReportPreempted`、`RkgReportPageFaulted`）：经同步例程调用 `DxgkCbNotifyInterrupt`，之后 `DxgkCbQueueDpc`。`vdec.c` 直接调用它们，载荷里的节点序按引擎的节点表换算（`vidJobNodeOf`），单调性只看该节点自己的最后上报值；页错误的载荷由 `vid_reset.c` 的 `vidPfReport` 填好再交给 `RkgReportPageFaulted`。
- 上报器每个节点一把最低层自旋锁：读最后上报值、判单调、上报、写回在锁内一步完成。同一引擎有几条路径会上报完成：DPC 在锁内出队、放锁之后才上报；提交泵在另一个处理器上把不执行或被拒的作业出队上报；清队列在锁外逐个上报摘下的作业；超时收尾。没有这把锁时，DPC 的 5 可能在清队列报出 6、7 之后才报出（两边都读到旧值 4），系统判 `0x119` 子类型 1。有了锁，晚到的 5 判为不超前、不报，写一行 `W`：报出 7 时 5 已经出队并结束，系统按 7 推进完成值时 5 也算完成。
- 两引擎节点的上报多一层"按提交次序"的闸门（[两核调度的设计](../multicore/design.md)的 ORDER 一节）：作业受理时挂进节点的上报表链表，完成判定把它的结果栏标定，然后从表头起把连续的、已有结果的作业依次上报并移出；后完成而排在别的作业后面的，结果先暂存，等它之前的作业上报时跟着报出。判过故障的作业不在这里报：它按[页错误的现行做法](../../iommu/page-faults/design.md)留在引擎队列里等复位，复位清队列按失败报出它的完成，随后页错误的上报跟着补报。单引擎节点不经这一层，逐笔与起点相同。
- 启动下一个作业在 DPC 里做：`DISPATCH` 下可以调用启动作业的那一段代码，它只用自旋锁与写寄存器，不等待。
- 判定的优先次序是页错误 → 不结束作业 → 完成 → 硬件超时 → 失败（纯函数 `RkgVidJobJudge`）。页错误排在最前：单元已经读到不该读的地址，之后无论它有没有报就绪都要先复位。完成要求错误掩码里没有位：错误位置起时解码结果不可用。
- 错误位与硬件超时的处理：写一行 `E` 记下哪几位置起与两组 IOMMU 的读数、把"等复位"标志置 1、上报完成（系统按栅栏号推进），再排一次复位（原因 `decoder error`）；复位完成之前不再启动新作业。复位本身在[超时与单引擎复位](../engine-reset/README.md)的工作项里执行（软复位之后硬复位并重开两组分页）：DPC 不在 `DISPATCH` 上取 `CtlLock`（它是 `KMUTEX`，只能 `PASSIVE` 取）。DPC 不排复位时，下一个作业停在"等复位"，系统两秒之后判节点 1 超时并把提交它的设备置为出错（开发板实测）。
- 页错误的处理，以及它的后果：作业留在队首、不报完成（它的栅栏号要等复位之后按故障上报推进），只把作业标成"已判故障"、置"等复位"并写第一行 `E`。**后果必须写清**：
  - 节点 1 从这一刻起完全停住：队首那个作业不报完成，后面的作业一个都不启动，节点 1 的完成号与全部栅栏都停在那里。
  - "等复位"标志由 DPC 排的那一次复位（原因 `page fault`）在复位成功之后清；复位之外的出路是清队列——下电链（停设备、D3、关机）与进程销毁各有一处（见"下电与进程销毁时的清队列"）。
  - 因此标了"已判故障"的作业**不许**再被报成 `DMA_COMPLETED`：单元迟到的就绪位不算完成。判过故障之后到达的任何状态位都被忽略，直到这个作业被清队列或复位拿走——否则同一个作业先被报成完成、又被 T7 报成页错误，两条通知落在同一个栅栏号上。
- 判定只在有正在执行的作业时做：`0x380` 与两组 `INT_STATUS` 的待处理位由 `RkgVidJobDpc` 用原子交换取走、交接给随后的 `RkgVidDpc` 计数（逐位计数与"同一原因只写第一次"由它写），一份位只判一次、只计一次；队列里没有正在执行的作业时不判定、不动队列——那时的读数不属于任何作业（复位留下的软复位就绪、上一个作业的迟到中断）。
- VDPU121（引擎 5）的 `0x4DC` 与一组 `INT_STATUS` 走同一套：`RkgVidJobDpc` 末尾的 `vidV121JobDpc` 取走读数、交接给引擎 5 的 `VidJobTakeVdec0` 与 `VidJobTakeMmu[0]`，再交给 `vidJobDpcRun` 按 `RkgVidJobV121`（或 `NoClr`）判定；随后的 `RkgVidV121Dpc` 只计交接字段并写第一行。页错误时只屏蔽那一组，复位重新打开分页并补写屏蔽（`RkgVidV121MaskOn`）。
- rkjpegd（引擎 6）的 `0x004` 与一组 `INT_STATUS` 同左：`RkgVidJobDpc` 末尾的 `vidJpgdJobDpc` 取走读数、交接给引擎 6 的 `VidJobTakeVdec0` 与 `VidJobTakeMmu[0]`，再交给 `vidJobDpcRun` 按 `RkgVidJobJpgd` 判定；随后的 `RkgVidJpgdDpc` 只计交接字段并写第一行。页错误时只屏蔽那一组，复位重新打开分页并补写屏蔽（`RkgVidJpgdMaskOn`）。
- IEP2（引擎 13）的 `INT_STS` 与一组 `INT_STATUS` 同左：`RkgVidJobDpc` 末尾的 `vidIep2JobDpc` 取走读数、交给 `vidJobDpcRun` 按 `RkgVidJobIep2` 判定，并按故障解码的记法把这一组的页错误按种类计数（`IrqIep2MmuCount`）；它是这两个待处理字段唯一的取走者。页错误之后不立刻复位：作业执行到硬件超时，之后由复位工作项复位；ISR 已把这一组屏蔽，`RkgVidIep2MaskOn` 在复位重新打开分页之后写回。
- 先判故障、再判 `0x380`：只有 IOMMU 报页错误而解码核一位状态都没置时必须判出故障。判定的输入是"两处读数的组合"，不是"`0x380` 里挑一位"。
- 编码核 0（引擎 2）的作业在判定之后、上报之前读一次状态段：`0x02C` 与 `0x4000`、`0x4004`、`0x4008`、`0x400C`、`0x4020`、`0x402C`、`0x4030`、`0x4034` 九个读数，连同提交时的用户序号、栅栏号与判定结果写进该上下文的结果环（16 项，满了覆盖最旧的），用户态经 Escape `VIDEO_ENC_RESULT`（0xE0A）按用户序号取回。同一条读法也用在复位之前的同步路径上：软件 1.2 秒超时收尾与被复位清掉的作业各读一次；不执行的作业、启动失败与校验拒绝不读，环里留 `ReadOk` = 0。ISR 不读这九个寄存器。字段、读的判据与五条读状态段的路径见[编码单元（内核）的接口](../../encode/kernel/reference.md)第 5 节。
- VEPU121 四核（引擎 7～10）的读法同上、读数不同：判定之后读执行作业的那个核的 `0x0D4`（码流位数）与 `0x1A0`（`MB_CTRL` 诊断），`0x1B4` 用 ISR 存下的原值（ISR 认领时已写 `0x1B4` ← 0，寄存器里读不回）；换算、写环与 `ReadOk` = 0 的各条路径与编码核 0 相同，字段语义见[编码单元（内核）的接口](../../encode/kernel/reference.md)第 6 节。四个描述的 `ResultPut` 各有一份包装、各传各的核号，公共体不按核号分支；执行核就是本引擎对应的核，不需要像编码核那样按节点内引擎序选核。
- 五个解码引擎（vdec0、vdec1、AV1、VDPU121、rkjpegd，对应单元 1、2、4、5）共用 `vidEngDecResultPut` 与同一套 16 项上下文结果环仓库：当提交私有数据为 3096 字节（`RKG_VID_SUB_DEC_PRIV`）且 `UserSeq` 非 0 时，在判定之后、上报栅栏完成之前将用户序号、提交栅栏号、判定结果（完成 1、失败 2、超时 3、页错误 4 分开记录）及判定所用的硬件状态读数（VDPU381 的 `0x380`、VDPU981 的 `swreg1`、VDPU121 的 `0x4DC`、rkjpegd 的 `0x004`，以及 RK IOMMU 的 `INT_STATUS` 或 VSI 的 `0x384`）写入所属解码上下文的结果环；vdec0 与 vdec1 另在 DPC 判定之后、出队之前读出错状态字 `0x384`～`0x39C`，连同 `0x380` 的 bit6（缓冲空）归成码流错误位与出错宏块数，随作业锁存，写进结果项的 `ErrRead`、`StreamErr` 与 `ErrMbs`（位的含义见[诊断转义的接口](../../../kmd/diagnostics/diag-escapes/reference.md)的 0xE0B 一节），供用户态经 Escape `VIDEO_DEC_RESULT`（`0xE0B`）按用户序号查询。DPC 判定页错误时先将当时的单元状态读数与 IOMMU 状态读数保存在作业结构上，待复位清队列上报栅栏完成之前按页错误（4）写入结果环；软件 1.2 秒超时、复位中止与整卡复位期间延迟失败的作业同样在栅栏上报前写环（`ReadOk` = 0）；3088 字节提交与 `UserSeq` 为 0 的提交不写结果环。RGA3（单元 7）不是解码单元，不挂结果环。

## 抢占

抢占按节点应答：`RkgDxgkPreemptCommand` 把视频节点（节点 1～4）的请求交给 `RkgVidPreempt`（分派规则是 `driver/wddmif.h` 的纯函数 `RkgPreemptRoute`），`RkgVidPreempt` 按节点表（`RkgVidJobEngineOfNode`）取该节点的引擎。单引擎节点把请求记在该引擎的 `VidPreemptAsk` 与 `VidPreemptFence`；两引擎节点在两个引擎的 `VidJobLock`（引擎号小的先取）之内取节点的上报表锁，把请求记在 `RKG_VID_MC_NODE.Ask` 与 `.AskFence`。应答时按 `RkgVidJobNodeOfEngine` 换算回节点序上报，每个视频节点分别上报。

系统对抢占的要求有三条：

- 引擎被要求抢占时，必须让已经开始的 DMA 缓冲执行完，并取消全部还没有开始的 DMA 缓冲 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mcdm-architecture.md:58]`。
- `DMA_PREEMPTED` 的 `LastCompletedFenceId` 之后的提交，系统都当作已被抢占 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkargcb_notify_interrupt_data.md:90]`。
- 被抢占的非分页提交由系统以新的栅栏号重新提交 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-preemption.md:63]`。

因此应答之后，应答时还没有开始的作业既不能再启动，也不能再上报：系统已经撤回它们的栅栏号，报出这样的栅栏号判蓝屏 `0x119`（子类型 1，"驱动上报的栅栏号无效"）。开发板实测：应答（最后完成 2295）之后仍然启动了排在后面的 2296，它完成上报时蓝屏，`Arg2` = `0x8F8`。

判定写成 `driver/video_rst_calc.h` 的纯函数 `RkgVidPreemptPlan`，单引擎节点与两引擎节点同一份。入参：有没有等着的请求、有没有作业在执行（含已经出队、还没有上报完成的作业）、是否在等复位、队列里还没有开始的作业数。判定次序：

| 次序 | 条件 | 动作 |
|---|---|---|
| 1 | 没有请求 | 正常启动队首 |
| 2 | 有请求，有作业在执行或出队待报 | 不启动、不应答，等它结束（解码帧不能中途停下） |
| 3 | 有请求，在等复位，还有未开始的作业 | 不启动、不应答，复位完成后推队列时再判：驱动自己因一个作业排的复位把它们留在队列里，那时按第 4 条摘下；整队清的复位把它们按失败上报 |
| 4 | 其余 | 现在上报 `DMA_PREEMPTED`（节点序与请求相同，带抢占栅栏号与该节点最后完成的栅栏号），未开始的作业全部从队列摘下、释放、不报完成 |

- 在等复位、但没有未开始的作业时按第 4 条当场应答：没有要上报的作业，等下去只会让节点停到系统的抢占超时。
- 判定在四处做：收到请求时（`RkgVidPreempt`）、作业上报完成之后（`vidJobFinish` 调 `vidJobAnswerPreempt`）、清队列之后、推队列时（`vidJobPump`）。推队列在有请求时既不启动作业，也不报不执行作业（空提交、拒绝、整卡复位期间的延迟完成）的完成：它们同样是还没有开始的提交。复位成功之后的推队列会再判一次，因此第 3 条等到的请求在复位完成时应答。
- 单引擎节点在本引擎的 `VidJobLock` 内判定、摘下队列。两引擎节点在两个引擎的 `VidJobLock` 与节点的上报表锁都持有时判定（`vidMcPreemptTry`），"有作业在执行"指任一引擎，"等复位"指任一引擎；只有一个引擎空闲时不应答，否则系统会认为节点已停，而另一引擎还在写内存。
- 两引擎节点的上报表里已有结果、还没有上报的暂存项按"未开始"处理，与两个队列一起摘下、不报完成。理由：两个引擎都空闲、也没有出队待报的作业时，暂存项一定排在一个没有结果的项之后，而那一项只能是还没有开始的作业；它被摘下之后，暂存项的完成不再连续，按提交次序报不出去。系统重新提交时它再执行一次，同一帧的解码结果相同。应答同时记下撤回的栅栏号区间（`vidMcPreemptNoteLocked`），区间内迟到上报段的作业不报完成，见[两核调度的设计](../multicore/design.md)。
- 出队待报计数 `VidReportHold`：作业从队列摘下（完成判定、超时收尾、启动失败、不执行作业的出队）时在同一段 `VidJobLock` 内加一，清队列按要补报的个数一次加上；`vidJobFinish` 上报之后减一，再判应答。计数非 0 时不应答：否则应答会落在"已出队、未上报"的作业之前，它随后的上报就成了被撤回的栅栏号。清队列的补报因此全部报完之后才应答。
- 视频单元没有能中途停下的机制：解码一旦开始就是不可分割的一帧。3D 节点可以按固件指令的边界挂起，视频不行。
- 载荷的四个字段属于同一个节点 `[SDK: shared/d3dkmddi.h:1015-1020]`：最后完成的栅栏号由上报器在该节点的上报锁内取该节点的 `VidLastFence`，不取节点 0 的值。
- 节点序不是上报给系统的节点（不小于节点数，例如 AV1 与编码核都没上电时的节点 2），`RkgDxgkPreemptCommand` 回 `STATUS_INVALID_PARAMETER` 并写一次原因行；节点序在节点表里没有视频引擎时 `RkgVidPreempt` 同样拒绝并写一次原因行。
- 视频的抢占只经过 `driver/vdec.c` 与 `driver/ddi.c` 的抢占入口，不进 3D 的调度线程：3D 调度器会按别的节点的栅栏号抢占，或以 3D 的最后完成值应答。
- 作业结束指完成或失败，两条路径都在上报之后判应答；页错误那一支不算结束（作业还在队首、仍算在执行），不应答。请求在锁内记下、判定在锁内做，记下之后的每一次作业结束与推队列都会再判，不会出现"请求记下之后再也没有人判定、应答悬空"。
- 应答写一行 `D`（节点、抢占栅栏号、最后完成号、摘下的作业数与首末栅栏号），每个节点前 16 次写整行，之后只计数（`VidPreemptDone`、`VidPreemptDropped`）；行文见[接口](reference.md)第 7 节。
- 节点的应答计数（`VidPreemptDone`、`VidPreemptDropped`）在两引擎节点上记在主引擎上：按节点应答是节点上报器的事，计数跟着节点的上报值走。

## 队列与内存

| 项 | 内容 |
|---|---|
| 队列深度 | 一个正在执行加任意多个等待；实际深度由系统的提交节奏决定 |
| 每个作业的内存 | 寄存器写表副本（解码 3088 字节、编码 16408 字节），非分页内存，完成或失败后释放 |
| 队列的锁 | 每引擎一把自旋锁，`GPU_VIDEO.Eng[引擎号].VidJobLock`；只护本引擎的队首指针与计数 |
| 作业的标识 | 提交栅栏号、上下文指针、归属键（提交进程 VM 的 `RKG_VM.Seq`）、进程号、进程的影子目录物理地址、启动时刻 |
| 队列的形状 | 每引擎一条 `GPU_VIDEO.Eng[引擎号].VidJobs`（`LIST_ENTRY`），队首就是正在执行的作业 |
| 两引擎节点的上报表 | `GPU_VIDEO.McNode[节点序]`（`RKG_VID_MC_NODE`）：按提交次序的作业链表加锁、上下文绑定与节点计数；作业从引擎队列移出之后仍挂在链表上，直到被按序上报才释放。单引擎节点不经手，见[两核调度的设计](../multicore/design.md) |

- 作业里记下页目录的物理地址，而不是到场时再查进程对象：进程可能在提交之后销毁，那时查不到页目录。
- 写表副本的分配失败时返回 `STATUS_INSUFFICIENT_RESOURCES` 并写原因，作业不入队。
- 队列不设上限：实际深度由系统的提交节奏决定，一个视频帧一次提交，队列只在解码跟不上时变长。
- 上下文指针只为日志：作业不跟随它（上下文可能在报完成之前销毁）。清队列的判据是归属键：提交时取进程 VM 的 `RKG_VM.Seq`（全设备单调、不复用），按值存下来，不跟随进程对象，作业在进程对象释放之后留在队列里也认得出。进程号只进日志：虚拟机的工作者进程与全部来宾进程在宿主上的 EPROCESS 都是 `vmmem`，进程号相同 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-paravirtualization.md:119-125]`，按进程号清会把同一台虚拟机里别的来宾的作业一并清掉。
- 每套队列与它的锁在第一个视频上下文建立时初始化（`RkgVidJobInit`，`PASSIVE`，每个引擎各建一把锁、一条链表并各自发布 `VidJobReady`；`VidJobReady` 在初始化完成之后才发布）。
- 日志按前 64 次限次（作业开始、切换页目录完成与完成行）：一个视频帧一次启动，不限次会把日志淹没。失败作业的写表补写按前 16 个作业限次。
- 完成行的限次有一个例外：同一节点上一个完成的作业判为失败、超时或页错误时，紧接着的这一个完成行仍然写。这一行带写表条数、耗时与解码核状态字，用来判读故障与引擎复位之后下一个作业有没有正常执行；失败行本身不限次，这一行与它同量。

## 下电与进程销毁时的清队列

队列里的作业占着非分页池（每个 3.2 KB），并保存着一个物理地址（`DTE_ADDR` 要写的那张影子目录）。两处必须清：

| 时机 | 调用方 | 清什么 | 之后 |
|---|---|---|---|
| 下电（停设备、D3、关机、启动设备失败撤销） | `driver/video_hw.c` 的 `RkgVidLifeDown`：编码核 1、编码核 0、vdec1、AV1、vdec0 的下电链在关闭分页之前各经一次 `RkgVidEngPowerDownStop`（清本引擎的整队，清掉了已经启动的队首或本引擎还有扣留时先复位单元），`RkgVidLifeDown` 再清一次各引擎的队列（没有上电的单元排着的作业） | 各自的 `VidJobBusy` 归 0；清掉了已经启动的队首时 `VidJobBlocked` 置 2（下电与整卡复位的整队清遗留：单元随后被复位或断电，重新上电之后可以安全放开），下一次上电由 `RkgVidRstInit` 在队列干净时放开，第二引擎另在每次提交之前由 `vidRstPrepare` 只放开值为 2 的那一份（比较交换，期间被改成 1 时不动）；本引擎影子目录的扣留在关闭分页之后归还 | 下一次上电沿用同一组队列，不重新初始化（`VidJobReady` 不动）；等着的抢占请求按引擎各应答一次 |
| 进程销毁 | `driver/ddi_misc.c` 的 `RkgDxgkDestroyProcess`（前半在 `driver/paging.c` 的 `RkgPgDestroyBegin`），还影子页表之前（`PagingLock` 之内） | 归属键等于该进程 VM 序号的作业（没有就什么都不改；判定是 `video_job_calc.h` 的 `RkgVidJobInPurge`） | 若清的正是正在执行的队首，置"等复位"、**扣住**那份影子页表（见下），并排一次本引擎的复位：复位成功之后才放开队列。这里的"等复位"置 1（单元没有被复位，必须等那一次复位成功） |

`VidJobBlocked` 的两个值：1 = 作业的错误位、超时或页错误置起的，以及进程销毁清掉正在执行的队首时置起的，必须等复位成功才放开；2 = 下电与整卡复位的整队清在清掉正在执行的队首时置起的，单元随后被复位或断电，重新上电之后可以安全放开。`RkgVidJobStartCheck` 按非 0 判，两个值同等挡启动。上电时由各引擎上电链的 `RkgVidRstInit` 在队列干净时清一次（单元已经断电，两个值都可以清）；第二引擎（vdec1、编码核 1）另在每次提交之前由 `vidRstPrepare` 只放开值为 2 的那一份：用 `InterlockedCompareExchange(&VidJobBlocked, 0, 2)`，读到 2 与放开之间没有持锁，期间被改成 1 时交换不成功、什么都不做，那个 1 等复位成功放开。值 1 在那里一律不动。

`RkgVidJobPurge` 对每个引擎各做一次 `vidJobPurgeRun`（`driver/vid_reset.c`）：五个引擎（vdec0、AV1、编码核 0、vdec1、编码核 1）各有自己的队列，`RKG_VID_ENGINE_COUNT` 是遍历的上界；vdec0 的队列带影子页表的扣留与归还，AV1 的队列不涉及 vdec0 的影子页表。五个单元的下电链（vdec0、AV1、编码核 0、vdec1、编码核 1）在关闭分页之前各调一次 `RkgVidEngPowerDownStop`（只清本引擎）：清队列要等"正在写寄存器的那一次启动"归 0，被中止的作业按失败上报；清掉的若是已经启动的队首，先复位单元，关闭分页时单元上已经没有作业。编码核已失效时的下电链只调 `RkgVidJobPurgeOne`（核 0 清引擎 2、核 1 清引擎 4，都不复位）。返回值是各引擎清掉的作业数之和。下面的判定对每一套队列分别成立。

- 摘作业之前先判"正在写寄存器的那一次启动"与本次清理的关系（纯函数 `RkgVidPurgeStartPlan`，`driver/video_job_calc.h`）。启动在锁外读它自己那个作业里的写表副本（3.2 KB 非分页），那个作业被释放就是释放后使用：

| 情况 | 处理 | 理由 |
|---|---|---|
| 没有启动在写寄存器 | 直接清 | — |
| 进程销毁，启动属于别的进程 | 不等；不置"等复位"、不清"在执行"、不撤销那个作业的超时计时；清被销毁进程的作业 | 那个作业不在本次范围里，不会被摘下或释放；它写进 `DTE_ADDR` 的是自己进程的影子目录，与被销毁的进程无关 |
| 进程销毁，启动属于被销毁的进程 | 等它写完，再按"清掉正在执行的队首"一支处理（置"等复位"、扣住影子页表） | 它的作业由本次清理释放，不等就是释放后使用；它写进 `DTE_ADDR` 的是该进程的影子目录，单元之后可能按这张目录访存，因此还要扣住这份目录 |
| 下电、上电与复位的整队清 | 等它写完再清 | 它的作业一定在范围里 |

- 等待不设上限，直到写完：一次启动的时长有上限——不写逐笔日志时数十微秒，最坏是切换页目录的轮询超时（两组合计 180 ms）。先每轮忙等 100 µs，约 50 ms 之后改为每轮睡 1 ms；等过 50 ms 时写一行 `W`，写完时再写一行。
- 不设固定的短上限：短上限会在启动偏慢时误判。开发板实测：进程 `0x26E0` 销毁时进程 `0x2678` 的作业正在逐笔落盘写寄存器（174 笔约 550 ms），清队列等满 50 ms 后把队列标为"等复位"；那个作业正常完成，下一个作业停在"等复位"，没有任何一方排复位，节点 1 约 3 秒后被系统判超时并做单引擎复位，提交它的设备之后每次提交都回 `0xC01E0200`。
- 只清别的进程排在后面的作业时不撤销超时计时：队首那个作业还在执行，撤销会让它失去每作业 1.2 秒的超时。撤销在 `VidJobLock` 内做，放锁之后另一个处理器启动的下一个作业布置的是它自己的计时。
- 清出来又不补报的作业（进程销毁里不在队首连续段的那一段）同时离开两引擎节点的上报表：它们不会再有完成判定，留在表里就是悬挂项；上下文的在途数随之减一。摘出用节点的上报表锁（此刻不持引擎的 `VidJobLock`）。
- 两引擎节点的作业分在节点的两个引擎上：清队列对节点的每个引擎各做一次（`RkgVidJobPurge` 按引擎号遍历全部有描述的引擎）；每套队列各自只补报从它的队首起连续属于本次清理的那一段（`RkgVidPurgeReports`，`driver/video_rst_calc.h`），两个引擎的上报表按提交次序排：一套队列的中止者不会越过另一套队列还在执行的栅栏号。节点复位（系统要求的 `ResetEngine`）同样对节点的全部引擎各清一次，见[超时与单引擎复位](../engine-reset/design.md)的"系统要求的单引擎复位"。
- 清出来的作业里只补报**从队首起连续的那一段**的完成：中间隔着别的进程的作业时补报会越过还在执行的栅栏号，那个号之后的真实完成会被单调性检查判 `SKIP` 丢掉，而单元还在为它写内存。剩下那些只释放、不报，交给下电与复位路径收尾。
- 补报的判定名按作业自己的标志：空提交报 `done`，校验拒绝与被执行到一半被丢掉的报 `fail`。
- 不这么做会怎样：下电之后 DPC 不会再到来，队首的 `VidJobBusy` 永远是 1，下一次上电之后每个提交都只入队、都不启动（`vidJobPump` 在第一处判定就返回），而队列不设上限，非分页池随每一次提交无界增长。"停用再启用 20 次"那条板上判据正是踩在这里。
- 进程销毁那一处不是可选的：目录页还回表页缓存之后可能已经分给别的进程的 KMD 叶表，单元按存下来的物理地址访存就会写到别人的页表上。
- 因此清掉的若是正在执行的队首，还要**扣住那份影子页表**：`RkgVidJobPurge` 在摘下队首的同一段 `VidJobLock` 里经 `RkgVidShadHoldPut`（`driver/vmmu.c`，扣留项在取锁之前分配）在设备的扣留链 `Dev->Vid->VidShadHeldList` 上登记一项 {引擎、影子格式、归属键、进程号、栅栏号}，链不设上限，同一进程在几个引擎上各有一项。进程销毁时 `driver/paging.c` 对它的每一份影子各自判断（`RkgVidShadHandOver`）：凡是这一份的格式（第 2 版对应 vdec0 与编码核 0，VSI 对应 AV1）、本进程归属键、未交出的项都取得这一份、不还页，改写一行 `W`；一项都没有才正常归还。进程号只进日志。宁可多留一份，也不还一张单元还在按 `DTE_ADDR` 用的页。
- 这一份的量级：目录页 4 KiB + 该进程已分配的页表页（每张 4 KiB，最多 1024 张 = 4 MiB）+ 外壳对象约 32 KiB（四级走表缓冲占大头）。
- 扣留不是永久的：复位成功、单元已经停下之后，复位路径（`VID-ENG-RST`）调用 `RkgVidShadReleaseHeldEng(Dev, 引擎)` 只摘这个引擎的项：已交出、链上没有别的项再拿着的那一份用它自带的 `Ops` 把目录与页表页还回表页缓存、释放外壳对象（共用第 2 版影子的另一个引擎还拿着时由它停下之后还），未交出的只撤掉登记；vdec0、AV1、编码核 0 与 vdec1 的下电链在关闭分页之后各摘自己引擎的项。进程对象那时可能已经销毁，因此摘链只用登记项里记下的指针。规则的纯函数在 `driver/vidshadhold.h`。
- 复位之前不得还影子页表：`driver/reset.c` 的复位动作清单里有这一条（见[超时与单引擎复位](../engine-reset/design.md)）。

## 运行时电源切换期间的队列

节点的运行时下电不丢作业：单元断电之前队列是空的（下电判定要求"队列为空、没有作业在执行、没有复位待处理、没有等复位"），此后到达的作业仍然入队、不启动（引擎的 `RtpmOff` 与 `RtpmHold` 让 `vidJobPump` 在启动之前返回），驱动自己把节点带回 F0，上电链完成之后从队首起启动。与普通的 D3 相比有三处不同：

| 位置 | 普通下电、D0 | 运行时电源的切换（`RtpmSwitching` 非 0） |
|---|---|---|
| 提交入口 | 单元不在运行时入队，推队列按"视频不在运行"拒绝并把作业报成失败 | 仍然受理：入队、不启动，置本组件的"要打开"并排一次工作项，计 `ArrivedInF1` |
| 下电链的停单元（`RkgVidEngPowerDownStop`） | 清本引擎的整队并报失败 | 不清：队列里只有切换开始之后到达、未启动的作业。`VidJobBusy` 非 0 时退回清队列并写一行 `E` |
| 上电链的清队列（`RkgVidRstInit`） | 清"上一次下电之后才进来的作业" | 不清：那些作业正是切换期间到达的，要跨过这一次下电与上电 |

留下的作业不带着已回收的影子目录跨过上电：进程销毁另有按 VM 序号的清队列（`RkgVidJobPurge`，对每个引擎各做一次，不看"在运行"），作业的 `ShadPa` 因此要么随进程一起清掉，要么仍是有效的影子。这两项由纯函数 `RkgVidRtpmDownStop` 与 `RkgVidRtpmRstInitPurge` 决定（`driver/video_rtpm_calc.h`）；`Parameters\VideoRtpm` 为 0 时两个标志恒为 0，两条路径与上面两表左列逐值相同。状态与锁见[运行时电源](../../platform/runtime-power/design.md)。

## 提交被拒时为什么返回成功

节点 1 的拒绝（校验不通过、没有影子目录、私有数据读不出来）都回 `STATUS_SUCCESS`，作业以"只报完成"的方式按序报掉。3D 节点不是这样：它的提交校验不通过时回 `STATUS_NOT_SUPPORTED`、不登记退役表项（见[调度与提交](../../../kmd/scheduling/README.md)）。两处不同，原因有两层：

- 系统按提交栅栏号等完成通知，而节点 1 的完成必须严格按栅栏号顺序报。提交入口若返回错误又跳过这个栅栏号，那个进程在这一条队列上的等待就没有尽头；若当场报完成，又可能越过前面还在执行的作业，让完成号倒退。排进同一条队列、按序报是唯一同时满足两件事的做法。
- 用户态要知道"被拒了"：靠日志（`validation/reference.md` 第 2 节的原文，同一原因只写第一次）与计数（`VidReject[12]`），不靠返回值。这与 3D 的做法相反，是本模块已知的取舍：系统侧看不到失败：本模块因此不把这类作业计入 `VidJobFail`，也不改变节点 1 的完成语义。

## 并发与加锁

| 位置 | IRQL | 规则 |
|---|---|---|
| 提交、入队 | `PASSIVE` | 按节点序选引擎（两引擎节点持节点上报表锁分派并登记），持该引擎的 `VidJobLock` 改队列；校验与拷贝在锁外 |
| 启动作业 | `PASSIVE` 或 `DISPATCH` | 持 `VidJobLock` 取队首，之后释放锁再写寄存器 |
| ISR | `DIRQL` | 只读寄存器与置待处理位，不持有 `VidJobLock`，也不持有节点上报表锁 |
| DPC | `DISPATCH` | 持 `VidJobLock` 取队列；上报完成在引擎锁外（两引擎节点在节点上报表锁内经系统回调上报） |
| 超时与复位 | `PASSIVE` | 持 `VidJobLock` 清队列；复位本身在 `CtlLock` 内 |

- 几把锁的次序（两引擎节点用到全部三层）：引擎的 `VidJobLock`（引擎号小的先取）→ 节点的上报表锁（`GPU_VIDEO.McNode[节点序].Lock`）→ `GPU_DEVICE.ReportLock[节点序]`。上报表锁内只动链表、上下文绑定与计数、经系统回调的上报（`RkgReportCompleted` 一类），以及页错误推迟上报的就绪判定与取出（`RkgVidPfTakeVerdict`：比较与拷贝，判定与清待上报位在同一段临界区里），不写日志、不分配、不调用系统回调以外的函数——日志与作业的释放在放锁之后。没有哪个路径反向取锁：清队列在引擎锁之内取上报表锁（摘不补报的作业），完成路径在放掉引擎锁之后才取上报表锁，提交的分派只取上报表锁。ISR 不取这几把锁。

- 上表对每个引擎各自成立：每个引擎的 ISR 分支与 DPC 只搬本引擎的读数（vdec0 的 `0x380`、AV1 的 `swreg1` 与 VSI 的 `0x384`、编码核 0 的 `0x02C`，各带自己的 IOMMU 读数）、只动本引擎的队列；每把 `VidJobLock` 只护本引擎的队首与计数。
- ISR 不持有 `VidJobLock`，避免 `DIRQL` 与提交入口互锁；它需要的只有待处理位与原子计数。
- "视频在运行"为假时 ISR 立即返回，不读任何视频寄存器。这条规则已经由[中断分派](../../platform/interrupts/design.md)实现。
- 启动路径不取 `PagingLock`：影子页表与正在执行的作业本来就不互斥（重走期间可能读到改了一半的表项，按 IOMMU 页错误处理），而 `PagingLock → HwGate → AsLock` 是既定的次序，在 DPC 里取最外层的 `PagingLock` 就是反序。启动只用 `VidJobLock` 取队首，之后在锁外写寄存器。
- 写完影子表项之后不清 TLB：影子只由分页路径写，作业期间内容不变；整表清除在作业开始时、两组都在停顿中做一次。例外是解除映射：影子清掉一项已经映射的表项时，那一条分页记录返回之前对正在用这份影子执行作业的单元按 IOVA 清那一行（在引擎的 `VidJobLock` 内判定），见[影子页表的设计](../../iommu/shadow-tables/design.md)的"可见性"一节。
- 复位与启动的互斥靠"等复位"标志：复位进行中/需要复位时不再启动；标志的清除在 `VID-ENG-RST` 的复位路径与清队列里。
- 切换页目录失败的作业在仍持有"正在启动"的计数时出队：清队列等这个计数归 0 之后才摘作业，因此这时它一定还是队首，出队之后清队列看不到它。
- **DPC 会写视频寄存器**：完成之后启动下一个作业就在 DPC 里，第一笔是切换页目录的停顿命令。切换页目录有轮询点，正常时停顿在数微秒内应答；最坏耗时见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"切换页目录"。这与[中断分派的设计](../../platform/interrupts/design.md)原先"DPC 不访问视频寄存器"的说法不同，那一处已按本模块改正。由此有两个假定与一个窗口：
  - 假定一：下电（D3、停设备、关机）之前节点 1 上没有正在执行的作业。下电链先写两组 `INT_MASK` 为 0、经同步例程清"视频在运行"，再清队列（`RkgVidJobPurge`）。
  - 假定二：进程销毁之前该进程的作业已经清掉。`driver/ddi_misc.c` 的 `RkgDxgkDestroyProcess`（前半在 `driver/paging.c` 的 `RkgPgDestroyBegin`）在还影子页表之前清这个进程的作业。
  - 启动在锁外写寄存器，而它读的是作业里的写表副本，因此"正在写寄存器的那一次启动"必须有引用计数：`vidJobPump` 在 `VidJobLock` 内写 `VidJobStartVmSeq`（启动所属进程的归属键）与 `VidJobStartPid`（只进日志）、把 `VidJobStartRef` 加一，写完减一；`RkgVidJobPurge` 在摘作业之前于同一把锁内按 `RkgVidPurgeStartPlan` 判定：启动在本次范围里时等它归 0（不设上限），属于别的进程时不等（见"下电与进程销毁时的清队列"）。清队列不靠"先把 `VidJobBusy` 归 0 来关门"——那只挡住新的启动，挡不住已经进入写寄存器的那一次，也不能抹掉别的进程正在执行的作业的"在执行"标志。
  - 等待不会死等：启动路径不取 `PagingLock`、`CtlLock` 与 `HwGate`（清队列的调用者持其中之一），它的每一个轮询都有超时，因此启动总会写完。等待在锁外进行，忙等约 50 ms 之后改为睡眠，不占用自旋锁。
  - `VidJobBusy` 与队首绑定：只有原始队首属于本次清理范围（`All`，或队首的归属键等于要清的进程的归属键）时才清它、才置"等复位"。清别的进程的作业不动这两个标志。
- 下电与进程销毁共用同一个清队列，但它不取 `PagingLock`：进程销毁那一处是在 `PagingLock` 之内调用的（次序 `PagingLock` → `VidJobLock`），启动路径按设计不取 `PagingLock`，两处次序一致，没有反序。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 作业由内核直接写寄存器启动 | 视频单元没有命令处理器，不读 DMA 缓冲 | 让用户态在 DMA 缓冲里放命令流 | [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:541-561] |
| 一次只执行一个作业 | 一个单元一个引擎；两个作业同时写寄存器会互相覆盖 | 多作业并行 | — |
| 完成判定放在 DPC | 上报完成、启动下一个、写日志都不能在 `DIRQL` 里做 | 在 ISR 里上报 | `driver/ddi.c` 的 `RkgNotifyInterruptSync` 写法 |
| ISR 只搬读数 | ISR 在 `DIRQL`，不等待、不分配、不写日志 | 在 ISR 里判错误位并复位 | [中断分派的设计](../../platform/interrupts/design.md) |
| `0x02C` 由内核写固定值 `0x01000062` | 它同时含中断屏蔽、时钟门控、硬件超时、缓冲空与像素范围检测的使能，用户态写会关掉中断或打开不该打开的状态；取值与 MPP、主线相同 | 让用户态在写表里写 `0x02C`；写 `0x60` | [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-regs.h:70-88] |
| 启动前写 `0x380` ← 0，不写 `0x3FC` | `0x380` 是状态寄存器，没有使能位；写非 0 会把错误位与超时位直接置起，每个作业都被判失败 | 写 `0x3FC` 打开 bit2～bit9 | `[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:855-871][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-657][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1460-1476]` |
| 启动位最后写，写前执行内存屏障 | 启动位一旦写 1 单元立即开始按现有寄存器解码 | 把启动位与其它条目一起写 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:559-561]` |
| 每次启动都切页目录并清 TLB | 上一个是别的进程的作业，页目录必须切换；清 TLB 保证读到本进程的表 | 只在进程变化时切换 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:551-552]` |
| 校验失败也登记完成 | 系统按提交栅栏号等完成通知，不登记会使进程的等待永不结束 | 直接返回错误、不登记完成 | `driver/ddi.c` 的完成上报做法 |
| 拒绝的作业走视频队列按序完成 | 3D 的延迟完成表报的是节点 0，从那里报节点 1 的栅栏号会把两个序列搅在一起；排队完成天然保序 | 复用 `RkgRetireCompleteNow` | `driver/submit.c` 的退役表 |
| 三种上报按节点共用一个上报器 | 载荷与单调性只写一处；每节点一把锁让同一节点的几条上报路径不交错 | 节点 0 与视频节点各写一套载荷、视频不持锁 | `driver/ddi.c` 的 `RkgReportCompleted`、`RkgReportPreempted`、`RkgReportPageFaulted` |
| 节点 1 的最后上报值与节点 0 分开 | 两个节点各有自己的完成序列，混用会让一个节点的正常推进挡住另一个 | 复用 `RKG_DEVICE.LastCompletedFenceId` | [视频页错误](../../iommu/page-faults/design.md)的"栅栏号的单调性" |
| 启动不同步落盘，只叫醒落盘线程 | 启动持着"正在启动"的计数，同步落盘一次约 3 ms，清队列在这段时间里只能等；`GpuLogPersist` 也只在 PASSIVE 合法，而启动路径也从 DPC（DISPATCH）进 | 每一笔都在 PASSIVE 下同步落盘 | `driver/log.c` 的 `GpuLogPersistAsync` |
| 复位不在 DPC 里做 | `CtlLock` 是 `KMUTEX`，只能 `PASSIVE` 取；`DISPATCH` 上取不到 | 在 DPC 里复位并重开 IOMMU | `driver/rk3588gpu.h` 的 `RKG_LOCK` |
| 待处理位取走并交接给计数的一方 | 一份位只判一次、只计一次；只读不取会让另一 CPU 的 DPC 拿上一个作业的位把刚启动的作业判成完成，交回（先取走再并回去）会让同一份位被二次判定 | 只读不取；取走、判完再并回去 | `driver/hw.c` 的 DPC 可被重复排队 |
| 中断之后没有"继续等"一档 | 主线与厂商都在中断里结束作业：就绪才完成，其余失败；等下一次中断或 1.2 秒软件超时只会把一帧的失败拖成超时 | 只有就绪、错误或超时位才判定，其余等待 | `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1460-1476]` |
| 判定只在有正在执行的作业时做 | 没有作业时的读数没有归属（复位留下的软复位就绪、上一个作业的迟到中断），判它只会误报 | 有读数就判 | — |
| 判过故障的作业不再报完成 | 同一个栅栏号先报完成、再被 `VID-ENG-RST` 报成页错误，是两条通知落在同一号上 | 迟到的就绪位也当完成 | [视频页错误](../../iommu/page-faults/design.md)的"栅栏号的单调性" |
| 下电与进程销毁各清一次队列 | 下电之后 DPC 不会再来，队首的"在执行"永远归不了 0，下一次上电全停、非分页池无界增长；进程销毁时作业里的物理地址指向已经还回去的目录页 | 交给复位路径统一清 | 本文件"下电与进程销毁时的清队列" |
| 清队列等"启动写完"的引用计数 | 启动在锁外读作业里的写表副本，释放后使用是池损坏 | 只在锁里判、锁外写，不计数 | — |
| 进程销毁不等别的进程的启动 | 那个作业不在清理范围里，不会被释放；它写进 `DTE_ADDR` 的是自己进程的目录。等它、等不到就标"等复位"，会让一个正常完成的作业之后的节点 1 停住，直到系统超时复位（开发板实测） | 不论启动属于哪个进程都等，等满 50 ms 就标"等复位" | 本文件"下电与进程销毁时的清队列" |
| 等启动写完不设上限 | 一次启动的时长有上限（切换页目录的轮询超时两组合计 180 ms）；固定的短上限只会在启动偏慢时误判 | 等 50 ms，等不到就标"等复位" | 本文件"并发与加锁" |
| "在执行"与队首绑定 | 按进程清队列时抹掉别的进程正在执行的作业的标志，会让下一个提交把正在执行的作业再启动一遍 | 清队列一律把 `VidJobBusy` 归 0 | 本文件"下电与进程销毁时的清队列" |
| 只补报队首起连续的那一段 | 越过正在执行的栅栏号补报，它的真实完成会被单调性检查丢掉，而单元还在为它写内存 | 清出的作业全部补报 | [视频页错误](../../iommu/page-faults/design.md)的"栅栏号的单调性" |
| 正在执行的队首被清掉时扣住影子页表 | 单元可能还在按那张目录访存，还回表页缓存后可能分给别的进程 | 仍然还页 | 本文件"下电与进程销毁时的清队列" |
| 启动与完成日志按前 64 次限次 | 一个视频帧一次启动，逐次写行在 60 帧下是每秒上百行，与中断模块每秒 16 行的取向相反 | 每次都写、每次都落盘 | [中断与 DPC 的设计](../../../kmd/hw-access/interrupts/design.md)的日志限速 |
| 启动不逐笔写日志，失败时从写表补写 | 逐笔写行并落盘每笔约 3 ms，开发板实测 174 笔的一次启动约 550 ms，清队列要等它写完；判读失败帧要的是失败作业写进单元的每一个寄存器，补写给出同样的偏移与写值 | 前 64 次启动逐笔写行并落盘 | 本文件"启动作业"一节 |
| 抢占在作业结束时应答 | 解码不可中途停下 | 立即打断并复位单元 | [超时与单引擎复位](../engine-reset/design.md) |
| 队列用自旋锁，ISR 不参与 | ISR 在 `DIRQL`，与提交入口互锁会拖长中断延迟 | ISR 也持有同一把锁 | — |
| 作业队列按引擎参数化 | 三个单元的窗口、页表格式与作业步骤不同，各自一套队列与锁才能互不干扰 | 给 AV1 另写一份队列逻辑，到多核调度时再合并 | `driver/video.h` 的 `RKG_VID_JOB_ENG`、`driver/vdec.c` 的 `vidEngDesc` |
| 作业步骤与判定按描述执行、实现只留一份 | 三个引擎的步骤与判定同形，差别只在数据；每个引擎一份描述，逐笔生成、补写与判定各一份，改判定规则时三个引擎一起改 | 每个引擎各写一份 Steps / Step / DumpLine / Judge | `driver/video_job_calc.h` 的 `RKG_VID_JOB_DESC` |
| 两引擎节点的完成经节点上报表按序上报 | 两个引擎的完成通知必须按提交次序到达系统（节点只有一个单调推进的完成值）；先完成的作业排在别的作业后面时结果先暂存，等它之前的作业上报时跟着报出 | 各引擎直接上报，越序的由单调性检查作为最后的处理拒绝 | [两核调度的设计](../multicore/design.md)的 ORDER 一节 |
| 两引擎节点的抢占请求记在节点上 | 节点只有一个抢占应答：只在一个引擎空闲时应答，系统会认为节点已停而另一引擎还在写内存；最后一个空闲的引擎应答一次 | 请求与应答都按引擎各一份 | 本文件"抢占"一节 |
| 应答抢占时摘下未开始的作业，有请求时不启动 | 系统要求取消还没有开始的 DMA 缓冲，并把 `LastCompletedFenceId` 之后的提交当作已被抢占、以新栅栏号重新提交；应答之后再启动并上报它们，报出的是被撤回的栅栏号（开发板实测蓝屏 `0x119` 子类型 1） | 应答之后仍然启动队列里的作业，靠上报段跳过被撤回的栅栏号（单元仍会在系统认为已撤回的作业上写内存） | 本文件"抢占"一节 |
| 出队待报的作业挡住应答 | 作业出队与上报之间、清队列逐个补报之间应答，随后的上报会落在被撤回的栅栏号上 | 只看"在执行"标志 | 本文件"抢占"一节 |
| 页错误上报推迟到肇事作业的完成报出之后 | 系统把页错误栅栏号当作该节点的完成值：它之前提交的作业还没有结果时先报故障号，那些作业的真实完成会被单调性检查丢掉（上报器判 SKIP） | 复位清队列之后照旧立刻报页错误 | [视频页错误](../../iommu/page-faults/design.md)的"栅栏号的单调性" |
| vdec1 的待处理位只由 `RkgVidJobDpc` 取走 | 判定与计数同一份位只过一次；DPC 里没有第二个取走者，取走之后到达的位一定由下一次 DPC 判定（ISR 每次认领都排 DPC），不会只被计数、不进判定。行义、判定表与页错误处置与 vdec0 共用一份 | 另留一个只计数的 vdec1 DPC 入口（它在两次取走之间取得的位只计数、不判定，作业要等 1.2 秒软件超时收尾） | 本文件"DPC"一节 |
