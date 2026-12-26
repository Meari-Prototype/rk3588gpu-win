# 电源域与时钟的设计

本文件写 vdec0 及其父域的上电与下电序列、时钟的选源与分频、只读快照与可访问性判定、调用者与开关，以及并发规则与设计选择。寄存器偏移、位与 Linux 的做法见 [platform.md](platform.md)。

## 概述

本模块经 PMU 与 CRU 把 vdec0（VDPU381 解码核 0）从断电、门控状态带到寄存器可以访问的状态，用完后按相反顺序断电。PMU 与 CRU 的映射由 GPU 内核驱动的[上电与时钟](../../../kmd/hw-access/power-clock/README.md)（`KMD-HW-PWR`）建立，本模块只读写其中属于视频的位。

四个微模块按固定顺序配合：

| 微模块 | 做什么 | 是否写寄存器 |
|---|---|---|
| `VID-PLAT-PWR-REG` | 读 PMU 与 CRU 中与视频有关的 23 个寄存器，解码，判定能否上电、能否访问 | 否 |
| `VID-PLAT-PWR-CLK` | 给出各时钟的目标选源与分频，核对 GPLL | 否（写入由序列执行） |
| `VID-PLAT-PWR-SEQ` | 生成并执行上电、下电与回退的步骤表 | 是 |
| `VID-PLAT-PWR-LOW` | 低速段（`GATE_CON(44)` bit1、5）按单元位掩码计数：由 0 变非 0 时开，变 0 时关 | 是 |
| `VID-PLAT-PWR-EN` | 决定何时调用上电与下电 | 否 |

- 步骤表由纯函数生成，执行器经四个回调（读、写、延时 1 µs、写前通知）访问寄存器。主机单测用模拟的寄存器运行同一个执行器，覆盖每一步与每个超时分支。
- 首个上电对象是 vdec0：`PD_VDPU` → `PD_RKVDEC0` → vdec0 的设备时钟。`PD_VCODEC` 由固件保持上电，本模块只检查它，不写它（"设计选择"一节）。
- AV1（`PD_AV1`）按同一套步骤表扩展：快照、两项判定与三张步骤表在 `driver/video_av1_calc.h`，执行器 `RkgVidSeqRun` 与判定结构原样复用，见本文的"AV1（PD_AV1）"一节。vdec1、编码核与 VDPU121 照同一写法再加，见各自的单元一节。

## VID-PLAT-PWR-REG 寄存器定义与只读快照

### 触发条件

- 启动设备成功之后读一次快照（`device.c` 末尾调用 `RkgVidSnapshot`），写两行 `I` 级日志（PMU 与 CRU 各一行）。
- 诊断探测在上电前、上电后、下电后各读一次，结果放进出参，见[诊断](../diagnostics/reference.md)。
- 上电序列执行前做"能否上电"判定，读寄存器前做"能否访问"判定。

### 快照

快照是 23 个 32 位寄存器，顺序固定。结构 `RKG_VID_SNAP` 与解码、判定的纯函数在 `driver/video_calc.h`，读与写日志的函数在 `driver/video_hw.c`：

| 组 | 寄存器 |
|---|---|
| PMU（9 个） | `0x10C`、`0x118`、`0x120`、`0x14C`、`0x180`、`0x1A0`、`0x1F0`、`0x1F8`、`0x290` |
| CRU 选源与分频（5 个） | `CLKSEL_CON(89)`、`(90)`、`(91)`、`(98)`、`(99)` |
| CRU 门控（3 个） | `GATE_CON(40)`、`(44)`、`(45)` |
| CRU 复位（2 个） | `SOFTRST_CON(40)`、`(44)` |
| CRU GPLL（4 个） | `GPLL_CON0`、`GPLL_CON1`、`GPLL_CON2`、`MODE_CON0` |

- PMU 与 CRU 在常开域，读快照在任何时机、任何 IRQL 下都安全。PMU 或 CRU 没有映射时不读，快照标为无效：`RkgVidUnitSnapRead` 把结构里的 `Valid` 置 0，`RkgVidSnapshot` 此时只写一行 `W` 说明原因，不写两行快照日志。
- 三个单元（vdec0、AV1、编码核 0）的快照是同一种结构："`Valid` 加若干个 32 位寄存器"。读法只有一份：`RkgVidSnapRdTab`（`driver/video_calc.h`）按单元的寄存器表逐项读，读的次序就是表的次序，也是结构的声明次序；三张表是 `RkgVidSnapRegs`（vdec0，23 个）、`RkgVidAv1SnapRegs`（AV1，17 个）与 `RkgVidVencSnapRegs`（编码核，19 个），表与结构的条数由静态断言核对，次序由主机单测核对。
- 解码由纯函数完成（输入是快照里的值，不访问硬件）：九个视频域各自的状态（上电、断电、过渡中）由 `RkgVidPdState` 解出，空闲请求、空闲应答与内存状态由 `RkgVidPdIdleReq`、`RkgVidPdIdleAck`、`RkgVidPdMemOn` 解出；vdec0 十个门控与七根复位线由 `RkgVidGateOn`、`RkgVidRstHeld` 解出；各时钟的源、分频与计算出的频率由 `RkgVidClks` 解出。GPLL 按寄存器计算（`RkgVidGpll`）；固定源按开发板 Linux 下的读数计算：`clk_200m_src` 198 MHz、`clk_400m_src` 396 MHz、`clk_100m_src` 100 MHz、`clk_50m_src` 50 MHz、`clk_1000m_src` 1000 MHz、`xin24m` 24 MHz（开发板实测，`clk_summary`）。固定源在 Windows 下的实际频率未确认，NPLL 与 SPLL 的频率未查到，它们解码为 0；解码结果仅用于日志，不用于判定。

### 能否上电

各条链只检查本链自己要切换的域，不要求无关的同级域断电；与别的单元共用、已经由别的单元上电的域按"已满足"处理，链里不重复上电、也不越过别的单元去断电。`RkgVidVdec0CanPowerOn`（驱动的 vdec0 入口按 `VdpuRefs != 0` 调用）、`RkgVidVdpuCanPowerOn`（公共段首用，即 `VdpuRefs == 0`）与不带掩码的 `RkgVidCanPowerOn` 按下表逐项判定，返回第一个不满足的项、寄存器在哪一组（PMU 或 CRU）、偏移与读数。以下各项全部满足时才能执行上电序列。任一项不满足时不写任何寄存器，写一行原因，写出寄存器名与读数；同一原因（项与读数都不变）只在第一次写行，之后只计数，原因变化时重写一行（`RkgVidChkLogAgain`），反复探测不会用同一行占满日志：

1. 快照有效。
2. `PD_VCODEC` 已上电：`0x14C` bit2 为 0，且 `0x180` bit2 为 0。
3. 本链要切换的域已断电，共享父域处于对应状态：
   - 公共段首用（`RkgVidVdpuCanPowerOn`）：`PD_VDPU` 已断电（`0x14C` bit10 为 1，`0x290` bit9 为 0）。
   - vdec0 首用（`VdpuRefs == 0`，走原表切 `PD_VDPU` 与 `PD_RKVDEC0`）：`PD_VDPU` 与 `PD_RKVDEC0` 都已断电（`0x14C` bit10、8 为 1，`0x290` bit9、7 为 0）。
   - vdec0 复用公共段（`VdpuRefs != 0`，走 vdec0 段表只切 `PD_RKVDEC0`）：`PD_VDPU` 已上电、撤出空闲且两个根时钟打开（`0x14C` bit10 为 0、`0x290` bit9 为 1、`0x120` bit8 为 0、`GATE_CON(44)` bit0、2 为 0），且 `PD_RKVDEC0` 已断电（`0x14C` bit8 为 1，`0x290` bit7 为 0）。不要求同级的 `PD_RKVDEC1`、`PD_AV1`、`PD_RGA30` 断电。
4. GPLL 可用：`MODE_CON0[3:2]` 为 1，`GPLL_CON2[15:0]` 为 0，按 `GPLL_CON0`、`GPLL_CON1` 计算为 1188 MHz。

### 能否访问

上电序列完成后、读 vdec0 的任何寄存器之前，重读快照，`RkgVidCanAccess` 按下表逐项判定，返回第一个不满足的项、寄存器与读数。以下各项全部满足时才能读：

1. `0x290` bit9 与 bit7 为 1：`PD_VDPU`、`PD_RKVDEC0` 已上电。
2. `0x120` bit8 与 bit6 为 0：两个域的总线已撤出空闲。
3. `GATE_CON(40)` 的 bit0、1、3～9 为 0：vdec0 的九个门控已打开。
4. `GATE_CON(44)` 的 bit0、bit2 为 0：`aclk_vdpu_root` 与 `hclk_vdpu_root` 已打开。
5. `SOFTRST_CON(40)` 的 bit3～9 为 0，`SOFTRST_CON(44)` 的 bit4～6 为 0：没有复位线拉着。

- 判定不通过时不读，按失败处理并执行下电序列。

## VID-PLAT-PWR-CLK 选源与分频

### 目标

所有可分频的时钟取 GPLL（1188 MHz）÷2 = 594 MHz；总线时钟取常开的固定源。

| 寄存器 | 写入值 | 结果 |
|---|---|---|
| `CLKSEL_CON(98)` | `0x07FF0001` | `aclk_vdpu_root` = GPLL ÷2 = 594 MHz；`aclk_vdpu_low_root` = `clk_400m_src`（396 MHz）；`hclk_vdpu_root` = `clk_200m_src`（198 MHz） |
| `CLKSEL_CON(99)` | `0x007F0001` | `aclk_jpeg_decoder_root` = GPLL ÷2 = 594 MHz |
| `CLKSEL_CON(89)` | `0xFFFF0204` | `hclk_rkvdec0_root` = `clk_200m_src`（198 MHz）；`aclk_rkvdec0_root` = GPLL ÷2；`aclk_rkvdec_ccu` = GPLL ÷2 |
| `CLKSEL_CON(90)` | `0x1FFF0041` | `clk_rkvdec0_ca` = GPLL ÷2；`clk_rkvdec0_hevc_ca` = GPLL ÷2 |
| `CLKSEL_CON(91)` | `0x003F0001` | `clk_rkvdec0_core` = GPLL ÷2 |

- 每个寄存器一笔整字写，写使能只覆盖本表的字段，同一寄存器中的其他字段不变。选源与分频在同一笔里改变，不出现中间组合。
- 写入时这些时钟的门控都已关闭，下游的电源域都已断电。
- 写后读回，各字段必须等于目标值；不等时按失败处理。
- 每次上电都重写，不沿用固件留下的值。

### 与设备树频率的关系

上表的频率都不高于设备树的上限：`aclk_rkvdec0` 800 MHz，`clk_rkvdec0_core` 与 `clk_rkvdec0_ca` 600 MHz，`clk_rkvdec0_hevc_ca` 1000 MHz，`aclk_rkvdec_ccu` 600 MHz，`aclk_jpeg_decoder` 600 MHz。解码性能所需的频率（例如 `clk_rkvdec0_hevc_ca` 取 `clk_1000m_src`）随解码作业接入时调整，调整只改本表。

## VID-PLAT-PWR-SEQ 上电与下电序列

### 步骤表与执行器

- 纯函数按单元生成步骤表。每一步是以下操作之一：写寄存器；轮询某些位等于目标值（带超时）；读回核对；延时；记录某一位供后续步骤判断。vdec0 的上电表是 `driver/video_calc.h` 的 `RkgVidSeqUp`（38 个子步，步号 1～15），下电表是 `RkgVidSeqDown`（16 个子步，步号 1～7）；子步带着 design 表里的步号，失败时按它回报。
- 执行器 `RkgVidSeqRun`（同一头文件的纯函数）按表逐步执行，经回调读写 PMU 与 CRU。失败时停在该步，返回步号、寄存器组与偏移、掩码下的期望值、最后读数与轮询次数，再执行对应的回退表；`RkgVidSeqPowerOn`、`RkgVidSeqPowerOff` 在执行器外加上回退与结果（完成、失败但回退完成、失效）。
- 轮询每 1 µs 读一次，超时取 10 ms，与 Linux 相同；10 ms 即至多 10000 次读。
- 执行器的步骤种类（`driver/video_seq_calc.h` 的 `RKG_VID_SEQ_*`）：

  | 种类 | 值 | 动作与判定 |
  |---|---|---|
  | `WRITE` | 0 | 写一笔；`Mask` 非 0 时读回，`(读数 & Mask) == Expect` |
  | `POLL` | 1 | 每 1 µs 读一次，`(读数 & Mask) == Val` 通过，最多读 10000 次（约 10 ms，部分调用者另给次数） |
  | `DELAY` | 2 | 延时 `Val` 微秒 |
  | `REC` | 3 | 读一位记下来：掩码内有位为 1 时记 1 |
  | `WROR` | 4 | 读改写：写读数与 `Val` 按位或的值；`Mask` 非 0 时读回核对 |
  | `CMDWAIT` | 5 | 写命令，轮询另一寄存器；等不到时重发命令，最多重发 3 次 |
  | `RECZ` | 6 | 读一位记下来：掩码内的位全为 0 时记 1 |
  | `RDNEQ` | 7 | 读一笔，读数等于 `Val` 时失败 |
  | `POLL_LONG` | 8 | 长轮询：每 100 µs 读一次，`(读数 & Mask) == Val` 通过，最多读 1000 次（约 100 ms）；次数不随调用者给的轮询上限变。瑞芯微 IOMMU 的强制复位用它，见[瑞芯微 IOMMU 的设计](../../iommu/rk-iommu/design.md)的"强制复位" |

- 硬件的延时回调（`driver/video_hw.c` 的 `vidSeqDelayUs`）按时长与 IRQL 分：不超过 50 µs 的在任何级都用 `KeStallExecutionProcessor` 忙等；更长的在 `PASSIVE` 级用 `KeDelayExecutionThread`，在更高的级拆成每次不超过 50 µs 的忙等。WDK 对忙等的要求是"you must minimize the stall interval, typically to less than 50 microseconds" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-kestallexecutionprocessor.md:65]`；`KeDelayExecutionThread` 只许在 `APC_LEVEL` 及以下调用 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-kedelayexecutionthread.md:26]`，它的时长受系统时钟粒度限制，每次至少等到下一个时钟节拍 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/timer-accuracy.md:13]`。因此 `PASSIVE` 级的长轮询在等不到时会从约 100 ms 拉长到秒级；长轮询只许用在 `PASSIVE` 级的路径上，更高的级上 1000 次 100 µs 的忙等不可接受。现有步骤表的延时都不超过 20 µs，行为不变。
- 入口 `RkgVidUnitPowerOn`、`RkgVidUnitPowerOff` 在 `driver/video_hw.c`，三个单元同一份：先做判定（上电前"能否上电"），执行单元的步骤表，维护"失效"状态，返回 `STATUS_SUCCESS`、`STATUS_DEVICE_NOT_READY`（PMU 或 CRU 没有映射，或判定不通过）、`STATUS_INVALID_DEVICE_STATE`（失效）或 `STATUS_IO_DEVICE_ERROR`（序列或回退失败）。调用者是各单元的上电链与下电链，以及探测入口 `RkgVidProbe`（Escape `VIDEO_PROBE`，持 `CtlLock` 调用），见[诊断](../diagnostics/reference.md)。

### 单元描述与公共实现

三个视频单元的硬件访问只有一份实现，按单元不同的部分都在单元描述 `RKG_VID_UNIT_DESC`（`driver/video.h`）里。每个单元的描述定义在它自己的文件里：vdec0 的 `RkgVidUnitDescVdec0` 在 `driver/video_hw.c`，AV1 的 `RkgVidUnitDescAv1` 在 `driver/video_av1_hw.c`，编码核 0 的 `RkgVidUnitDescVenc0` 在 `driver/video_venc_hw.c`；`RkgVidUnitDescOf` 按单元下标（`RKG_VID_UNIT_*`）取描述。步骤表是头文件里的静态数组，每个源文件各有一份，写前通知按步骤的地址认表：描述里的步骤表地址与序列函数因此取自执行它们的那个文件。

| 描述项 | 内容 | vdec0 / AV1 / 编码核 0 |
|---|---|---|
| `Tag` | 拒绝行与失效行的单元名 | 空 / `av1 ` / `venc ` |
| `Broken` | 失效行的后半句 | `video unit marked broken` / `the av1 unit is marked broken` / `the encoder is marked broken` |
| `SeqUp`、`SeqDown`、`SeqRoll` | 上电、下电与回退的序列名 | `power-on`、`power-off`、`rollback` / `av1-power-on`、`av1-power-off`、`av1-rollback` / `venc0-power-on`、`venc0-power-off`、`venc0-rollback` |
| `ChkPowerOn`、`ChkAccess`、`ChkPmuCru` | 判定拒绝行的对象名；编码的行把 PMU 与 CRU 合写为 `pmu/cru` | `power-on`、`access` / `av1 power-on`、`av1 access` / `venc power-on`、`venc access`、`pmu/cru` |
| `CoreTag` | 单元窗口写的 `D` 行行首（按核） | 无 / 无（用序列名） / `venc0`、`venc1` |
| `Names` | 写前通知的"步骤表 → 序列名"表（`RkgVidSeqStepName`） | `RkgVidVdec0SeqNames` / `RkgVidAv1SeqNames` / `RkgVidVencSeqNames` |
| `SnapRegs`、`CanPowerOn`、`CanAccess` | 快照的寄存器表与两项判定 | `RkgVidSnapRegs`、`RkgVidCanPowerOn`、`RkgVidCanAccess` / AV1 的三项 / 编码核的三项（访问判定取核 0） |
| `SeqPowerOn`、`SeqPowerOff` | 上电（含回退）与下电的步骤表 | `RkgVidSeqPowerOn`、`RkgVidSeqPowerOff` / `RkgVidAv1SeqPowerOn`、`RkgVidAv1SeqPowerOff` / `RkgVidVenc0SeqPowerOn`、`RkgVidVenc0SeqPowerOff` |
| `ChainUp`、`ChainDown` | 单元整条上电链与下电链的入口，返回单元是否进入目标状态（上电后"在运行"为真；下电后未标为失效且已断电）。运行时的节点上电与下电按它调用；`RkgVidLifeDown` 与运行时的节点上电、下电都调它，写序与起点逐笔相同 | vdec0 的上电链与拆出的下电链 / AV1、编码核 0、编码核 1、vdec1、VDPU121、rkjpegd 两条链的入口 |
| `Isr` | 本单元的中断分支（DIRQL）。`driver/video_hw.c` 的 `RkgVidIsrAll`（`hw.c` 的 ISR 调它）按次序表 `RkgVidIsrOrder` 依次调，每个都调、不短路；不在表里的单元填 `NULL`。一族多核时整族一份的槽只填核 0（VEPU121 的分支自己循环四核；RGA3 两核各有一个适配函数，核号由描述决定） | `RkgVidIsr` / `RkgVidAv1Isr` / `RkgVidVencIsr` |
| `Dpc` | 本单元的 DPC 计数入口（DISPATCH）。`RkgVidDpcAll`（`hw.c` 的 DPC 调它）先调 `RkgVidJobDpc`，再按 `RkgVidDpcOrder` 调；vdec1、RGA3 与 IEP2 没有自己的入口，填 `NULL` | `RkgVidDpc` / `RkgVidAv1Dpc` / `RkgVidVencDpc` |
| `LifeDown` | 整设备下电时本单元（或本族）的下电链。`RkgVidLifeDown` 按 `RkgVidDownOrder` 调（表里另有一项停引擎 0、1 的超时定时器与复位工作项），最后是 vdec0 的尾段；一族多核时只填核 0（VEPU121 一起关四核、RGA3 一起关两核） | 无（vdec0 的下电是 `RkgVidLifeDown` 的尾段） / `RkgVidAv1LifeDown` / `RkgVidVencLifeDown` |
| `ReadCores` | 本族共用的核掩码开关的读取。`RkgVidSwitchesRead` 在本族开关非 0 时经核 0 的描述调一次；只有 VEPU121 核 0（`RkgVidJpegeCoresRead`）与 RGA3 核 0（`RkgVidRgaCoresRead`）填 | 无 / 无 / 无 |
| `SwName`、`SwNameA`、`SwUnit`、`SwOnWhen` | 上电开关的值名与开关行的单元名、"何时上电" | `VideoEnable` / `VideoAv1` / `VideoEnc` |
| `Probe*` | 按需探测的分发（见[诊断](../diagnostics/reference.md)） | — |

公共实现（`driver/video_hw.c`）：

- 执行器的四个回调 `RkgVidSeqCb` 与上下文 `RKG_VID_SEQ_CTX`：读写按寄存器组选 PMU、CRU 或单元的窗口（vdec0 窗口、AV1 的解码器与 VSI 窗口、编码核与它的 IOMMU 组窗口，编码核按上下文的 `Core` 选核 0 或核 1），整字直写。PMU 与 vdec0 窗口的写由执行器的写前通知写 `D` 行并落盘；其余窗口的写由写回调写同一格式的 `D` 行并落盘。上下文的 `Quiet` 为 1 时两处都不写。`RkgVidSeqCtxInit` 在两处置 `Quiet`：作业启动时切换页目录（每一笔都有界）；运行时电源触发的第 2 次起的切换（不写 `D` 行、不落盘，第 1 次仍然写，用它在第一次上电挂死时指出最后一步）。单元链里直接写的 `D` 行（AV1 上电链第 4 步的那一笔）用同一判据 `RkgVidSeqQuiet` 跳过。
- 失败行 `RkgVidSeqLogFail`、`RkgVidSeqLogFailGroup`；寄存器组在日志里的名字三个单元同一张表（`pmu`、`cru`、`vdec0`、`vsi`、`av1`、`venc`、`venc iommu`）。
- 快照的读 `RkgVidUnitSnapRead`；判定拒绝与读数无效的原因行 `RkgVidUnitChkLog`（`video: <对象> refused: item <n> <组> 0x<偏移> = 0x<读数>`，同一原因只写第一次，原因变化时重写）；"能否访问"判定 `RkgVidUnitAccessOk`。
- 上电与下电的入口 `RkgVidUnitPowerOn`、`RkgVidUnitPowerOff`；VDPU 公共段的取与放 `RkgVidVdpuGet`、`RkgVidVdpuPut`（引用计数与两张拆分表见上面"公共段与引用计数"一节）；标失效 `RkgVidUnitBroken`；"在运行"标志 `RkgVidUnitSetRunning`（只在同步例程里改）；三个开关的读取。
- 每个单元一份的状态在 `GPU_VIDEO` 的 `Unit[]`（`RKG_VID_UNIT_ST`：开关换算结果与去重、电源链状态、"失效"与没有映射的拒绝计数、判定拒绝的原因段、链的计数、"在运行"标志），三个单元互不连坐。

### 上电

前提："能否上电"判定通过。

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭将要改动的门控 | `GATE_CON(40)` ← `0x03FF03FF`；`GATE_CON(44)` ← `0xFCAFFCAF`；`GATE_CON(45)` ← `0x01BF01BF` | 读回这些位全为 1 |
| 2 | 写选源与分频 | 见"选源与分频"的表 | 读回字段等于目标 |
| 3 | 打开 `PD_VDPU` 切换期间的时钟 | `GATE_CON(44)` ← `0xFCAF0000`；`GATE_CON(45)` ← `0x01BF0000` | 读回这些位全为 0 |
| 4 | 记录 `PD_VDPU` 的内存状态 | 读 `0x1F8` bit18 | 为 0 时执行第 6 步 |
| 5 | `PD_VDPU` 上电 | `0x14C` ← `0x04000000` | — |
| 6 | `PD_VDPU` 内存复位（仅第 4 步为 0 时） | 等 `0x1F0` bit18 为 1；延时 20 µs；`0x1A0` ← `0x04000400`；等 `0x1F8` bit18 为 1；`0x1A0` ← `0x04000000`；等 `0x1F8` bit18 为 0 | 各 10 ms |
| 7 | 等 `PD_VDPU` 上电 | — | `0x290` bit9 为 1，10 ms |
| 8 | 撤销 `PD_VDPU` 的空闲请求 | `0x10C` ← `0x01000000` | 等 `0x118` bit8 为 0，再等 `0x120` bit8 为 0，各 10 ms |
| 9 | 打开 `PD_RKVDEC0` 切换期间的时钟 | `GATE_CON(40)` ← `0x007F0000` | 读回 bit0～6 为 0 |
| 10 | 记录 `PD_RKVDEC0` 的内存状态 | 读 `0x1F8` bit16 | 为 0 时执行第 12 步 |
| 11 | `PD_RKVDEC0` 上电 | `0x14C` ← `0x01000000` | — |
| 12 | `PD_RKVDEC0` 内存复位（仅第 10 步为 0 时） | 同第 6 步，位换成 bit16，`0x1A0` 写 `0x01000100` 与 `0x01000000` | 各 10 ms |
| 13 | 等 `PD_RKVDEC0` 上电 | — | `0x290` bit7 为 1，10 ms |
| 14 | 撤销 `PD_RKVDEC0` 的空闲请求 | `0x10C` ← `0x00400000` | 等 `0x118` bit6 为 0，再等 `0x120` bit6 为 0，各 10 ms |
| 15 | 关闭只在切换期间需要的时钟，打开 vdec0 的设备时钟 | `GATE_CON(44)` ← `0xFCAAFCAA`；`GATE_CON(45)` ← `0x01BF01BF`；`GATE_CON(40)` ← `0x03840004` | 读回：`GATE_CON(40)` 低 10 位为 `0x004`，`GATE_CON(44)` bit0、2 为 0 |

- 第 15 步之后，`GATE_CON(40)` 仅 bit2（CCU）关闭；`GATE_CON(44)` 仅 bit0、bit2 打开；`GATE_CON(45)` 的切换位全部关闭。
- Windows 冷启动时 `0x10C` 的视频位为 0，而 `0x118`、`0x120` 的对应位为 1（开发板实测）。上电后这两位是否自行变为 0 未确认。第 8、14 步按 Linux 的写法再写一次撤销并等待；等不到时按超时回退，不会访问视频单元。
- 第 1 步关闭的门控只服务于 `PD_VDPU` 与 `PD_RKVDEC0` 下的单元。"能否上电"判定已确认这些域都已断电，因此关闭它们不影响正在工作的单元。

### 下电

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 打开 `PD_RKVDEC0` 切换期间的时钟 | `GATE_CON(40)` ← `0x007F0000` | — |
| 2 | 请求 `PD_RKVDEC0` 总线空闲 | `0x10C` ← `0x00400040` | 等 `0x118` bit6 为 1，再等 `0x120` bit6 为 1，各 10 ms |
| 3 | `PD_RKVDEC0` 断电 | `0x14C` ← `0x01000100` | 等 `0x290` bit7 为 0，10 ms |
| 4 | 打开 `PD_VDPU` 切换期间的时钟 | `GATE_CON(44)` ← `0xFCAF0000`；`GATE_CON(45)` ← `0x01BF0000` | — |
| 5 | 请求 `PD_VDPU` 总线空闲 | `0x10C` ← `0x01000100` | 等 `0x118` bit8 为 1，再等 `0x120` bit8 为 1，各 10 ms |
| 6 | `PD_VDPU` 断电 | `0x14C` ← `0x04000400` | 等 `0x290` bit9 为 0，10 ms |
| 7 | 关闭全部门控 | `GATE_CON(40)` ← `0x03FF03FF`；`GATE_CON(44)` ← `0xFCAFFCAF`；`GATE_CON(45)` ← `0x01BF01BF` | 读回 |

- 下电后 `0x10C` 的 bit6、bit8 保持为 1。下一次上电的第 8、14 步撤销它们。Linux 空闲时同样保持空闲请求（[platform.md](platform.md#Linux%20空闲时)）。
- 第 2、5 步等不到空闲时不断电：总线未空闲时切断电源，正在进行的访问不会完成 `[推断]`。此时返回失败，保留现场。

### 失败与回退

| 失败位置 | 回退 |
|---|---|
| "能否上电"判定 | 不写任何寄存器 |
| 上电第 1～3 步 | 执行下电第 7 步 |
| 上电第 5～8 步 | 写 `0x14C` ← `0x04000400`，等 `0x290` bit9 为 0；再执行下电第 7 步 |
| 上电第 9～15 步、"能否访问"判定 | 执行下电第 1～7 步 |
| 下电任一步 | 不再继续，状态记为"失效" |

- 回退本身失败时，状态记为"失效"，写一行 `E`。本次加载期间不再执行上电序列，直到设备重新启动。
- 每一次失败都写出：单元、序列（上电、下电或回退）、步号、寄存器偏移、期望值与最后读数。

### 公共段与引用计数

`PD_VDPU` 加两个根时钟（`aclk_vdpu_root`、`hclk_vdpu_root`）是 vdec0、vdec1、AV1（以及以后的单元）共同的父域与公共时钟，合称"VDPU 公共段"。公共段有引用计数（`GPU_VIDEO` 的 `VdpuRefs`，按单元号的位掩码），取与放的入口是 `driver/video_hw.c` 的 `RkgVidVdpuGet` / `RkgVidVdpuPut`，返回与序列同一套结果（完成、失败但回退完成、失效）。

原上电表与下电表按 VDPU 与 vdec0 的子步拆出四张新表（都在 `driver/video_calc.h`，子步原样搬动，No 沿用原表的设计步号）：

| 表 | 子步 | 内容 |
|---|---|---|
| `RkgVidVdpuSeqUp`、`RkgVidVdpuSeqDown` | 20 / 9 | 原表属于 VDPU 的子步：`GATE_CON(44)`、`(45)`、`CLKSEL_CON(98)`、`(99)`、`PD_VDPU` 的上电、内存复位与撤销空闲 |
| `RkgVidVdec0SegUp`、`RkgVidVdec0SegDown` | 18 / 7 | 其余子步：`GATE_CON(40)`、`CLKSEL_CON(89)`～`(91)`、`PD_RKVDEC0` |

- 主机单测核"原表 = 公共段表 ∪ vdec0 段表"：全字段逐行、条数相同（上电 38、下电 16），两张表各自保持原表里的相对次序。
- 原表 `RkgVidSeqUp` / `RkgVidSeqDown` 原样保留：vdec0 上电时公共段的引用为 0（首用）与 vdec0 下电时它是最后一个使用者，都走原表，写序与已上板的路径逐笔相同。原表的第 1、2、15 步各有两边的子步，两张拆分表串接出的写序与原表不同，因此不能互相替代。
- 回退规则随表走：公共段上电失败按原表同一张"失败与回退"表收窄到 VDPU 的子步回退（第 1～3 步失败只补下电第 7 步的两个门控写，第 5～8 步失败从下电第 6 步起，第 15 步失败执行整条公共段下电）；vdec0 段的第 1、2 步失败只补下电第 7 步的 `GATE_CON(40)` 写，第 9 步起失败执行整条 vdec0 段下电。

vdec0 的链按掩码选表（`RkgVidUnitPowerOn` / `RkgVidUnitPowerOff` 经 vdec0 描述的序列函数，成功置位或清 vdec0 的位）：

| 掩码 | 上电 | 下电 |
|---|---|---|
| 0（vdec0 首用 / 最后一个使用者） | 原表 | 原表 |
| 非 0（公共段已被别的单元占着） | vdec0 段表 | vdec0 段表 |

`RkgVidVdpuGet(Dev, Unit)` 的步骤：掩码已有本单元的位时直接返回（同一单元重复取，掩码不变、不产生写）；掩码非 0 时只置位（公共段本来就是上电的）；掩码为 0（第一个使用者）先做公共段"能否上电"判定（`RkgVidVdpuCanPowerOn`，只核 `PD_VDPU` 断电与公共前提；拒绝时一行原因，记在 `GPU_VIDEO` 的 `VdpuChk` 段，同一原因只在第一次写行，原因变化时重写），通过后执行公共段的上电表（失败按回退切片回退，回退也失败把取引用的单元标为失效，掩码保持 0），成功后置位并写一行 `I`：`video: vdpu power-on done (refs 0x<n>)`，掩码写出当时的占用者。`RkgVidVdpuPut(Dev, Unit)`：掩码没有本单元的位时直接返回；清位后掩码仍非 0 时到此为止；变 0 时执行公共段的下电表，失败把放引用的单元标为失效，成功后写一行 `I`：`video: vdpu power-off done`。两个入口都在 `PASSIVE_LEVEL`、持 `CtlLock`，序列开始前与每个写 PMU 的步骤之前落盘（与单元的序列同一规则）。

- 写前通知的 `D` 行序列名：`vdpu-power-on`、`vdpu-power-off`；上电这一趟里的回退改称 `vdpu-rollback`。公共段的表不在执行单元的描述里，写前通知的认表用序列上下文的覆盖表（`RKG_VID_SEQ_CTX` 的 `AltNames`），单元描述的 `Names` 不用改。
- 公共段"能否上电"判定（`RkgVidVdpuCanPowerOn`）只在掩码为 0 时做：掩码非 0 时 `PD_VDPU` 本来就是上电的，只置位不切硬件。快照取 vdec0 那一份 23 个寄存器（PMU 与 GPLL 段对公共段的判定够用）。
- AV1 的上电链开头取引用（`RkgVidAv1LifeUp` 的第 0 步）、下电链末尾放引用（`RkgVidAv1LifeDown` 的收尾）。vdec0 占着公共段时取放都只改掩码、不产生写；运行时电源单独为 AV1 上电或下电而 vdec0 已经断电时（整设备下电先走 AV1 的链而 vdec0 已不在运行，也是这种情形），AV1 是唯一的使用者，取引用执行公共段的上电表、放引用执行公共段的下电表，下电表失败时放引用写自己的 `E` 行并把 AV1 标为失效；取引用失败时 AV1 的整条链不执行（与"vdec0 失败时 AV1 不上电"同一规则）。上电链在取引用之后的任一步失败时，收尾把引用放回去（AV1 的下电表本身失败、单元可能仍上着电的那一支除外：引用留着，掩码里保持 AV1 的位，vdec0 的下电按"公共段还有使用者"走 vdec0 段的下电表）。
- 下电链的收尾次序与计数：下电表 → 放低速段（持低速段的单元）→ 放公共段 → 计下电次数并写完成行。完成行与 `chains down` 只在两段都放好之后才成立，两个失败的支都不写它。低速段放失败时掩码仍记在本单元名下、公共段不放（父时钟的状态不明）；公共段放失败时引用位已在放引用入口里清掉而 `PD_VDPU` 可能仍上着电。两种情形都写一行 `E` 并把该单元标为失效，下一次上电因此被上电链入口拒绝，不会在电源状态不明时执行。

### 写日志与落盘

- 每一个写 PMU 的步骤之前写一行 `D` 级日志（`video: <序列> step <步号> pmu <偏移> <= <写值>`），随后调用 `GpuLogPersist` 把日志写进文件；CRU 的写不写行。序列开始前（判定通过之后）也落盘一次：下电的第一笔写是 CRU，若只按写 PMU 落盘，卡在下电第 1 步时断电重启后的日志文件看不出序列已开始。
- 原因：写 PMU 或读视频寄存器出错时整机可能停止响应。落盘之后，断电重启时日志文件的最后一行就是出错前的那一步。
- 代价：每次上电与下电增加约 6 次文件写入，另加序列开始前的一次。

### 并发与加锁

- 两个序列都在 `PASSIVE_LEVEL` 执行，调用者持 `CtlLock`。GPU 自己的上电、下电与运行中调频也在 `CtlLock` 下写 PMU 与 CRU，因此视频与 GPU 的写入不会交错。
- PMU 与 CRU 的写入都是整字直写，写使能只覆盖视频的位，不读改写。即使与 ACPI 方法的写入交错，也不会改到对方的位。
- 序列不访问 GPU 寄存器，不要求 GPU 已上电，也不改 `HwOn`。

## VID-PLAT-PWR-EN 调用者与开关

| 调用者 | 何时调用 | 说明 |
|---|---|---|
| 诊断探测 | 开发者或测试脚本经 Escape 请求时 | 三种模式在一次请求内完成：0 只上电与下电；1 在上电与下电之间读 11 个寄存器；2 做上电链的第 1～7 步，再关闭分页与下电。见[诊断](../diagnostics/reference.md) |
| 第一次用到 vdec0 | `VideoEnable` 为 1 或 2，且打开视频设备或提交第一笔视频作业时 | 由运行时电源把节点带回 F0，执行上电链，见[启动、停止与撤销的设计](../../../kmd/lifecycle/start-stop/design.md)。视频已在运行时不再执行：上电链的前提是相关域已断电，重复的 D0 再执行一次只会关掉视频的可用性。软件调度与硬件调度（`HwSch` = 1 混合调度）下条件一致，具体见下面"上电链"一节 |
| 停止设备与 D3 | 上电链已成功时 | 在 GPU 拆除之前执行下电链 |
| 启动设备的失败撤销 | 上电链已成功、bringup 之后的失败出口 | 在 GPU 拆除之前执行下电链，与停止设备、D3 同一条规则：拆除会解映射 vdec0 与 AV1 的窗口，并释放空页目录与 AV1 的空 VSI 目录 |
| 第一次用到 AV1 | `VideoAv1` 为 1 或 2，且 vdec0 的上电链这次成功时 | 在 vdec0 的上电链成功之后执行 AV1 的上电链，见下面"AV1 的上电链"一节 |
| 停止设备与 D3（AV1） | AV1 的上电链已成功时 | 在 vdec0 的下电链之前先关闭 AV1，见下面"AV1 的下电链"一节 |
| 第一次用到编码核 0 | `VideoEnc` 为 1 或 2，且五项前置条件都满足时 | 在 vdec0 与 AV1 的链判定之后执行编码核 0 的上电链，见下面"编码核 0 的上电链"一节 |
| 停止设备与 D3（编码核 0） | 编码核 0 的上电链已成功时 | 在 vdec0 与 AV1 的下电链之前关闭编码核 0，见下面"编码核 0 的下电链"一节 |
| 第一次用到 vdec1 | `VideoDec1` 为 1 或 2，且四项前置条件都满足时 | 在 vdec0 与 AV1 的链之后执行 vdec1 的上电链，见下面"vdec1 的上电链"一节 |
| 停止设备与 D3（vdec1） | vdec1 的上电链已成功时 | 在 vdec0 的下电链之前关闭 vdec1（编码的下电之后），见下面"vdec1 的下电链"一节 |
| 第一次用到 RGA3 | `VideoRga` 为 1 或 2，且四项前置条件都满足时 | 在所有其他视频单元的链之后，按 `Parameters\VideoRgaCores` 选中的核、核 0 与核 1 依次执行 RGA3 的上电链，见下面"RGA3 的上电链与下电链"一节 |
| 停止设备与 D3（RGA3） | 任一核的"在运行"为真时 | 在下电链的最前，核 1、核 0 依次关闭，见下面"RGA3 的上电链与下电链"一节 |
| 第一次用到 IEP2 | `VideoIep` 为 1 或 2，且四项前置条件都满足时 | 在所有其他视频单元的链之后（最后一个）执行 IEP2 的上电链，见下面"IEP2 的上电链与下电链"一节 |
| 停止设备与 D3（IEP2） | IEP2 的"在运行"为真时 | 在下电链的最前（RGA3 两核之前）关闭 IEP2，见下面"IEP2 的上电链与下电链"一节 |

### 上电链

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | "能否上电"判定 | 不写任何寄存器，写一行原因 |
| 2 | 上电序列（`RkgVidUnitPowerOn`，15 步） | 按上电序列的回退表处理 |
| 3 | 重读快照，"能否访问"判定 | 执行下电序列 |
| 4 | 软复位（function 段 `0x2C`、`0x380`，5 步） | 执行下电序列 |
| 5 | 硬复位（`SOFTRST_CON(40)` 的五根复位线，4 步） | 撤销复位线，再执行下电序列 |
| 6 | 打开两组 IOMMU 分页，`INT_MASK` ← 0（固定值） | 关闭已打开的分组，再执行下电序列 |
| 7 | 读产品号与两组的 `STATUS`、`DTE_ADDR`，写一行 `I` 级日志 | 读数无效时按失败处理 |
| 8 | 经同步例程置"视频在运行" | 按失败处理 |
| 9 | 两组 `INT_MASK` ← 3（页错误与总线错误两位） | — |

- 第 4、5 步的步骤表见[复位的设计](../reset/design.md)，第 6 步见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)，第 8、9 步见[中断分派的设计](../interrupts/design.md)。
- 第 6 步固定写 0，第 9 步才写 3：打开分页不打开页错误与总线错两位，避免置标志之前反复进入中断。第 8、9 步两步恒执行，两组 `INT_MASK` 在第 9 步之前一直是 0。
- 诊断探测的模式 2 与第 1～7 步相同，之后按第 6 步的屏蔽值（0）关闭分页与下电：探测不置标志，也不打开屏蔽。
- 上电链全程在 `PASSIVE_LEVEL`、持 `CtlLock`；第 4 步起写 vdec0 窗口，每一笔之前写一行 `D` 级日志并落盘。
- 三个前置条件不满足时整条上电链都不执行：vdec0 窗口没有映射时不为一次必然失败的复位与打开分页上电；视频状态为失效（`RKG_VID_ST_BROKEN`）时本次加载期间不再上电，置失效的那一次已经写过 `E` 行；视频已在运行时同样不执行。前两条各写一行 `W` 说明原因（同一原因只写第一次，之后计数），"视频已在运行"不写 `W`（重复的 D0 不是异常，只是没有事可做）。混合调度开放后，`HwSch` = 1 不再跳过视频单元按需上电（视频节点照常报出并走软件调度，见[节点与上下文的设计](../../engine/nodes/design.md)）。这些条件都只关视频的可用性，启动设备与回到 D0 仍返回成功。

### 下电链

| 步 | 动作 |
|---|---|
| 1 | 两组 `INT_MASK` ← 0，屏蔽视频中断（写回上电链第 9 步打开的两位） |
| 2 | 经同步例程清"视频在运行"，等持有者离开 |
| 2a | 停单元：清引擎 0 的队列，清掉了已经启动的队首或引擎 0 还有扣留时先复位 vdec0（软复位加硬复位）；复位失败时不再往下执行 |
| 3 | 关闭两组分页（每组 5 步），成功之后还引擎 0 的扣留 |
| 4 | 下电序列（`RkgVidUnitPowerOff`，7 步） |
| 5 | 写一行 `I` 级日志，带产品号、两组的 `STATUS` 与 `DTE_ADDR`，以及本模块与中断的计数 |

五个单元（vdec0、AV1、编码核 0、vdec1 与编码核 1）的下电链在关闭分页之前都经过同一段"停单元"（`driver/vid_reset.c` 的 `RkgVidEngPowerDownStop`）：清本引擎的整队；清掉了已经启动、尚未报完成的队首（单元可能还在执行它），或本引擎还有扣留的影子页表（进程销毁清掉了队首、排的复位因下电没有执行）时，先做本引擎的单元复位（与复位体同一个入口），之后才关闭分页；关闭分页成功之后还本引擎的扣留（`RkgVidShadReleaseHeldEng`）。单元复位失败时单元可能仍在访存：不关闭分页、不下电、不还扣留，写一行 `E`。次序照厂商与主线：先停引擎、再复位、最后释放映射，主设备停下之后才关分页 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2025-2031][参考: 同文件:2061-2071][参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1331-1338]`。

- 顺序固定：先屏蔽、再清标志、然后关闭分页与下电。反过来的结果有两个：屏蔽之前的最后一路中断落在"没有运行"的状态里被丢掉；分页在中断还能到来时就被关闭。
- 第 1 步写 vdec0 窗口的两处 `INT_MASK`（`0x71C`、`0x75C`）：上电链第 9 步打开了页错误与总线错两位，这一步在清标志之前把它们写回 0，之后不会再有新的视频中断。关闭分页的第 3 步还会再写一次 0。
- 第 1、3 步写 vdec0 窗口，每一笔之前写一行 `D` 级日志并落盘，与上电链的规则相同；第 4 步写 PMU 的每一笔按"写日志与落盘"一节落盘。下电链全程在 `PASSIVE_LEVEL`、持 `CtlLock`。
- 第 3、4 步失败时视频状态记为"失效"，写一行 `E`；GPU 的拆除仍然继续。
- vdec0 窗口没有映射时一笔寄存器都不写：清标志之后直接返回，第 3、4 步都不执行，视频单元保持上电；原因行由窗口判定写（对象是窗口的物理地址与映射地址，同一原因只写第一次，之后计数）。启动设备的撤销在 GPU 拆除之前调用本链，因此正常路径上窗口仍然映射。
- 清队列的范围随调用者不同，寄存器写相同。整设备下电（`RkgVidLifeDown`）在第 2a 步之后、关闭分页之前，以及"不在运行""窗口已解映射"两个提前返回里，清全部引擎的队列：其余单元的下电链在它们没有上电时提前返回，队列里排着的作业由这里一并清掉。运行时的节点 1 下电（单元描述的 `ChainDown`）只清引擎 0 的队列：别的节点此刻可能正在执行作业，清它们的队列会把正在执行的作业按失败报完成，并把这些引擎停在"等复位"上，而它们的单元既没有复位也没有断电；节点 1 切换期间到达的作业按[运行时电源](../runtime-power/design.md)的"切换期间的清队列"跨过这一次下电。

### 失败只关视频

- 上电链任一步失败时，按已执行的步骤倒序关闭视频：屏蔽中断、清标志（若已置）、关闭分页（只关闭已打开的分组）、下电序列。屏蔽写 0 失败时清标志推到关闭分页之后（关闭分页的第 3 步再写一次 0），理由见[中断分派的设计](../interrupts/design.md)的"屏蔽与标志的先后"。启动设备与回到 D0 仍返回成功，GPU 不受影响。
- 屏蔽写 0 失败、关闭分页也失败时不清标志、也不下电：屏蔽可能仍非 0，标志留着让 ISR 继续认领并清源，单元也必须仍可访问（断电之后 ISR 读 vdec0 窗口会挂总线）。这一支之后状态为"失效"，设备重新启动之前视频不再上电。
- 每次失败写一行 `E` 级日志，写阶段（上电链的步号）、寄存器、期望值、最后读数与 `NTSTATUS`。同一原因只在第一次写行，之后计数。
- 视频的状态保存在 `GPU_VIDEO` 的 `State`：`RKG_VID_ST_BROKEN` 表示上一次的下电或回退失败，本次加载期间不再执行上电链，直到设备重新启动。
- 视频不可用时，诊断探测返回"失效"（`STATUS_INVALID_DEVICE_STATE`），诊断与作业不读视频寄存器。

### 开关 `VideoEnable`

注册表开关 `VideoEnable`（DWORD，启动设备与每次回到 D0 时读取；先读持久状态键，没有再读服务键的 `Parameters` 子键）：

| 取值 | 行为 |
|---|---|
| 没有这个值（缺省） | 按 1 执行，写一行 `video: switch absent from Parameters\VideoEnable: powering the video unit … (the default is on)` |
| 0 | 启动设备与 D0 时不为视频单元上电，按需上电也不上电，写一行 `video: switch 0 from Parameters\VideoEnable: the video unit stays off (the default is on)`。诊断探测可以使用 |
| 1 | 启动设备与每次回到 D0 时执行上电链，停止设备与 D3 时执行下电链。视频在运行时诊断探测返回"设备忙"（`STATUS_DEVICE_BUSY`） |
| 2 | 一次性的 1：先把值写回持久状态键里的 0 并调用 `ZwFlushKey`，两步都成功之后才按 1 执行；任一步失败时本次不上电，写一行原因 |

- 取值 2 要先写回 0 并刷新，再上电：开机早期（会话管理器之前）`ZwFlushKey` 返回 `STATUS_REGISTRY_IO_FAILED`，驱动在这个时期写不了注册表。开机时把值设为 2 的结果是本次不上电；运行中重启 GPU 设备时把值设为 2，只生效一次。
- 写回落在持久状态键（`IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState`）；参数键按系统规定只读，驱动不改它。读取时持久状态优先，所以写回的 0 覆盖参数键里的 2；要再用 2 试一次，先把持久状态键里的同名值删掉或改成 2。
- 写回之后才上电的第二个原因：上电使整机停止响应时，断电重启后开关已经是 0，不会每次都上电。
- 取值不是 0、1、2 时按 0 处理，写一行 `W` 级日志说明收到的取值。
- 缺省开：十个单元开关（`VideoEnable`、`VideoAv1`、`VideoEnc`、`VideoDec1`、`VideoEnc1`、`VideoLegacy`、`VideoJpeg`、`VideoJpege`、`VideoRga`、`VideoIep`）的值不存在时都按 1 处理（单元描述的 `SwDefaultOn` 为 1，换算是纯函数 `RkgVidSwitchPlanDef`），GPU 内核驱动的 INF 也为这十个值写 1；显式 0 仍不上电。上电使整机停止响应的开发板，要把对应的值设为 0 才能停下。
- 诊断探测不读 `VideoEnable`，只在视频单元由本模块断电时执行。视频在运行时，模式 0、1、2 的探测都返回"设备忙"：这三种模式的前提都是相关域已断电，而运行中的视频不能再上电一次。

### 开关 `VideoAv1`

注册表开关 `VideoAv1`（DWORD，先读持久状态键、再读服务键的 `Parameters` 子键，启动设备与每次回到 D0 时读取）控制 AV1 解码单元是否随上电链上电。取值的换算照 `VideoEnable` 的同一纯函数（`RkgVidSwitchPlan`），只是值名不同：

| 取值 | 行为 |
|---|---|
| 没有这个值（缺省） | 按 1 执行，写一行 `video: switch absent from Parameters\VideoAv1: powering the av1 unit … (the default is on)` |
| 0 | 不为 AV1 上电，写一行 `video: switch 0 from Parameters\VideoAv1: the av1 unit stays off (the default is on)`。诊断探测可以使用 |
| 1 | vdec0 的上电链成功之后执行 AV1 的上电链（见下面"AV1 的上电链"一节），下电链之前先关 AV1 |
| 2 | 一次性的 1：先把值写回 0 并调用 `ZwFlushKey`，两步都成功之后才按 1 执行；任一步失败时本次不上电，写一行原因 |

- 取值 2 的写回在任何提前返回之前完成（与 `VideoEnable` 同一做法）：即使 vdec0 的链因为"已在运行"、失效或硬件调度而不执行，这一次的"一次性"也已被消耗，不会留到下一次 D0 才生效。
- 取值不是 0、1、2 时按 0 处理，写一行 `W` 级日志说明收到的取值；值读不出来或不是 `REG_DWORD` 同样按 0 处理。拒绝行与 `VideoEnable` 的同一记法：同一原因只在第一次写行，之后计数，原因或取值变化时重写一行。
- `VideoAv1` 为 1 而 vdec0 的上电链失败（或这次没有执行）时，这次不为 AV1 上电：`PD_AV1` 挂在 `PD_VDPU` 下，"能否为 AV1 上电"的前提不成立。开关保持 1，下一次回到 D0 时重试。
- 两个开关的读法对称：日志行把 `Parameters\VideoEnable` 换成 `Parameters\VideoAv1`，"the video unit" 换成 "the av1 unit"，取值 1 的行多一句"after the vdec0 power-on chain"（AV1 在链之后）。

### AV1 的上电链

vdec0 的上电链成功之后执行（"能否为 AV1 上电"的四个前提——快照有效、`PD_VDPU` 已上电且撤出空闲、`PD_AV1` 已断电、GPLL 可用——此时全部成立）。三个前置条件不满足时整条不执行：AV1 的状态为失效（上一次的上电链、下电或复位失败之后，本次加载期间不再为 AV1 上电，写一行 `W`，同一原因只在第一次写）；AV1 的两块窗口没有映射齐（旧表或映射失败，写一行 `W`，同一记法）；`VideoAv1` 为 0 时同样整条不执行、一句日志都不记。

链的第 0 步是取公共段的引用，因此本链不要求 vdec0 在运行：运行时的节点 2 上电时节点 1 可以仍关着，公共段由掩码为 0 的那一支单独上电。"vdec0 的链成功才调 AV1"的次序在按需上电时保留（节点上电的次序不变）。

| 步 | 动作 | 失败时 |
|---|---|---|
| 0 | 取 VDPU 公共段的引用（`RkgVidVdpuGet`）；vdec0 已占着时只置位、不产生写 | 一行 `E`，整条不执行（拒绝与失败的原因行由取引用写） |
| 1 | AV1 上电表（`RkgVidUnitPowerOn`：判定、上电表与回退切片） | 判定拒绝与序列失败各自的 W/E 行已写，回退已把 AV1 关回断电；链条只写一行 `E`，把公共段的引用放回去 |
| 2 | 重读快照，"能否访问 AV1"判定 | 执行 AV1 的下电表 |
| 3 | 读 swreg0，核对不为 0 与 `0xFFFFFFFF`（判据与探测模式 1 的第 1 项相同，板上实测的取值随探测记录） | 执行 AV1 的下电表 |
| 4 | `swreg1` ← 0（启动与中断状态清零，上电后的残留不可知；写之前写一行 `D` 级日志并落盘） | （写没有读回核对，不会失败） |
| 5 | 建立设备级空 VSI 目录（见下面"设备级空 VSI 目录"一节），VSI 打开分页指向它 | 分配失败：写原因行，执行 AV1 的下电表；打开失败：先写 `0x388` ← 0 关闭分页，再执行 AV1 的下电表 |
| 6 | 置"AV1 在运行"（随中断接入建立：经同步例程改，与 ISR 互斥，置位在分页打开之后） | — |
| 7 | 建立引擎 1 的超时定时器、DPC 与复位工作项（`RkgVidRstInit`） | 工作项分配失败写一行原因；其余不影响上电 |

- 任一步失败写一行 `E` 级日志（阶段、NTSTATUS 与要执行的反序关闭），随后只按已执行的步骤反序关闭：上电表的失败不算（入口的回退切片已经处理），之后的失败先关已打开的分页，再执行 AV1 的下电表。vdec0 的门控、电源位与"视频在运行"标志不受影响，启动设备与 D0 仍返回成功。
- 完成后写一行 `I`：`video: av1 power-on chain done: hwid 0x<读数> (chains up <n>, down <n>)`，两个计数是 AV1 上电链与下电链已完成的次数。
- 打开分页的每一笔 VSI 写之前写一行 `D` 级日志并落盘（`av1-power-on` 前缀，见[诊断](../diagnostics/reference.md)），与 vdec0 上电链第 4 步起的规则相同。

### 设备级空 VSI 目录

打开分页指向设备级的空目录：一张 PTA 页（第 0 项指向一张 1024 项全部无效的目录）加那张目录，各 4 KiB，都在 4 GiB 以下。第一次打开分页时分配（gem.c 表页缓存的 4 GiB 以下取页入口），此后一直用同一对页，拆除设备时随 vdec0 的空页目录一起释放。`0x38C` 写 PTA 页的物理地址，目录的编码地址写在 PTA[0] 里：Linux 与厂商都把 PTA 页的地址写进 TLB array base，目录页另有 PTA[0] 指向它 `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:544、:258-266][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu-av1d.c:186-190]`。分配不到时写一行 `W`（同一原因只在第一次写，之后计数），AV1 不上电。视频单元一旦发起访问，任何地址都触发故障，这是预期的保护，与第 2 版的空页目录同一用意。

### AV1 的下电链

在 vdec0 的下电链之前执行（`RkgVidLifeDown` 里 AV1 的那一句；运行时的节点 2 下电只执行本链，vdec0 不受影响）。这一句也在"视频不在运行""vdec0 窗口已解除映射"两个提前返回之前：运行时电源可以先单独关掉节点 1，而节点 2 的 AV1 仍上着电，这时整设备下电只能由这一句为 AV1 下电、关闭它指向设备级空 VSI 目录的分页，拆除设备随后才能归还那两页。

| 步 | 动作 | 失败时 |
|---|---|---|
| 0 | 停引擎 1 的超时定时器、DPC 与复位工作项（`RkgVidRstDone`）；`RkgVidLifeDown` 已经停过时按"停止中"跳过 | — |
| 1 | 停单元（`RkgVidEngPowerDownStop`）：清引擎 1 的队列，等"正在写寄存器的那一次启动"归 0，被中止的作业按失败上报；清掉了已经启动的队首或引擎 1 还有扣留时先复位 AV1（`RkgVidAv1Reset`） | 复位失败：不关分页、不下电，写一行 `E`；vdec0 的下电链仍然执行，公共段的引用留着。复位入口的"能否访问 AV1"判定拒绝时一笔不写、不标失效，下电链在这里把 AV1 标为失效：`Av1On` 已清，不标时"下电完成"的回答为是，单元却仍带电、分页仍开 |
| 2 | 清"AV1 在运行"（随中断接入建立；VSI 没有屏蔽寄存器，标志清零之后才关闭分页，先后随中断那一节写） | — |
| 3 | VSI 关闭分页（`0x388` ← 0，一笔写），之后还引擎 1 的扣留 | （写没有读回核对，不会失败） |
| 4 | AV1 下电表（`RkgVidUnitPowerOff`，3 步） | 状态记为"失效"，写一行 `E`；vdec0 的下电链仍然执行，公共段的引用留着 |
| 5 | 放 VDPU 公共段的引用（`RkgVidVdpuPut`）：别的单元还占着时只清位、不产生写；AV1 是最后一个使用者时（vdec0 已经下电而 AV1 仍上电，例如运行时电源先关了节点 1）掩码变 0，执行公共段的下电表。AV1 不持低速段，收尾只有这一步 | 放引用不返回完成（公共段的下电表失败、没有映射或单元号越界）：放引用写自己的 `E` 行，链条再写一行 `E` 并把 AV1 标为失效；完成行与 `chains down` 不写 |

- 清队列排在清标志与关闭分页之前：队首可能还在按本进程的 PTA 访存，清队列要等的那一次启动可能正在写 `0x38C`。
- AV1 的下电失败不阻断 vdec0 的下电链：到这一步时 AV1 上没有在执行的作业（队列已清、"AV1 在运行"已清，作业不跨过下电链），切断 `PD_VDPU` 不会截断链条自己放行的访问；握手等不到的原因已经在 E 行与失效状态里，AV1 在设备重新启动之前不再上电。
- AV1 没有上电（`Av1On` 为 0，或两块窗口已经解除映射）时一笔寄存器都不写，多个调用点重复调用是安全的；实际是否仍上电由下一次"能否为 AV1 上电"的判定核对。
- 两段都放好之后才计下电次数并写一行 `I`：`video: av1 power-off chain done (chains up <n>, down <n>; irq isr <n> dpc <n>; swreg1 <n> <n> <n> <n> <n> <n> <n> <n>; vsi <n> <n> <n>)`。`chains up`、`down` 是 AV1 上电链与下电链已完成的次数；`irq isr`、`dpc` 是 ISR 认领与 DPC 处理 AV1 中断的次数；`swreg1` 后的八个数依次按原始中断、完成、总线错、缓冲空、ASO 错、码流错、slice、超时计数；`vsi` 后的三个数按 VSI 的 `0x384` 的 bit0～bit2 计数。各项的位义见[诊断的参考](../diagnostics/reference.md)的日志表。关闭分页的写之前写一行 `D` 级日志并落盘（`av1-power-off` 前缀）。

### 开关 `VideoEnc`

注册表开关 `VideoEnc`（DWORD，先读持久状态键、再读服务键的 `Parameters` 子键，启动设备与每次回到 D0 时读取）控制编码核 0 是否在第一次用到时上电。取值的换算照 `VideoEnable`、`VideoAv1` 的同一纯函数（`RkgVidSwitchPlan`），只是值名不同：

| 取值 | 行为 |
|---|---|
| 没有这个值（缺省） | 按 1 执行，写一行 `video: switch absent from Parameters\VideoEnc: powering encoder core 0 … (the default is on)` |
| 0 | 不为编码核上电，写一行 `video: switch 0 from Parameters\VideoEnc: encoder core 0 stays off (the default is on)`。编码核仍可经诊断探测上电与读 |
| 1 | 在 vdec0 与 AV1 的链判定之后执行编码核 0 的上电链（见下面"编码核 0 的上电链"一节），下电在 vdec0 与 AV1 的下电之前 |
| 2 | 一次性的 1：先把值写回 0 并调用 `ZwFlushKey`，两步都成功之后才按 1 执行；任一步失败时本次不上电，写一行原因 |

- 取值 2 的写回在任何提前返回之前完成（与 `VideoEnable`、`VideoAv1` 同一做法）：即使编码核的窗口没有映射、状态失效或这次已在运行，这一次的"一次性"也已被消耗，不会留到下一次 D0 才生效。
- 取值不是 0、1、2 时按 0 处理，写一行 `W` 级日志说明收到的取值。值存在但读不出来（不是 `REG_DWORD`、空串、长度不对）同样按 0 处理并写一行原因；只有"值不存在"是缺省（按 1 上电并写一行 `I`）。拒绝行与 `VideoEnable` 的同一记法：同一原因只在第一次写行，之后计数，原因或取值变化时重写一行。
- 编码核 1 有自己的开关 `VideoEnc1` 与自己的一条链，`VideoEnc` 只影响核 0：核 1 的上电在编码核 0 的链之后、下电在编码核 0 之前，见[编码的核心设计](../../encode/kernel/design.md)的"编码核 1 的上电链与下电链"一节。理由：`PD_VENC1` 挂在 `PD_VENC0` 下，核 1 的两根链接门控也挂在核 0 的时钟下；核 1 的上电表以核 0 已上电为前提。

### 编码核 0 的上电链

顺序固定排在 vdec0 与 AV1 的链判定之后，只为日志可读：编码核的上电不经过 `PD_VDPU`，"能否为编码单元上电"只核对 `PD_VCODEC` 已上电（`0x14C` 的 bit2 为 0 即已上电；开发板实测：Windows 冷启动时为 `0x0000FFF9`，bit2 为 0）。因此 vdec0 的上电链提前返回或失败时，编码的上电链仍然执行：两边的输入互不引用。

四项前置条件不满足时整条不执行，写一行 `W`（同一原因只写第一次，之后计数；混合调度下 `HwSch` = 1 不再跳过编码核上电）：

| 前置条件 | 原因 |
|---|---|
| 编码核 0 的窗口与它的 IOMMU 组窗口都已映射 | 第 4 步起要读写这两块窗口；旧表没有它们 |
| 编码的状态不是"失效" | 上一次的链、下电或复位失败之后不再上电，置失效的那一次已写过 `E` |
| 编码未在运行 | 重复的 D0 再执行一次只会关掉编码的可用性 |
| 不是只计算变体（`RKG_MCDM`） | 只计算变体不报告编码节点 |

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | "能否为编码单元上电"判定：快照有效、`PD_VCODEC` 已上电、两核都已断电、GPLL 可用（`RkgVidUnitPowerOn` 的判定段） | 一笔寄存器都不写，写一行原因 |
| 2 | 核 0 的上电表（`RkgVidUnitPowerOn` 经 `RkgVidVenc0SeqPowerOn`：上电表 16 子步与失败时的回退切片） | 回退已把核 0 关回断电；回退也失败时写两行失败点（上电与回退）与一行失效行，状态记为"失效" |
| 3 | 重读快照，"能否访问编码核 0"判定 | 不读写编码窗口，执行核 0 的下电表 |
| 4 | 读 `0x000`，核对不为 0 与 `0xFFFFFFFF` | 执行核 0 的下电表 |
| 5 | `0x024` ← `0x3FF`、`0x020` ← 0、`0x028` ← `0xFFFFFFFF` | 执行核 0 的下电表 |
| 6 | 清中断与清状态：`0x028` ← `0xFFFFFFFF`、`0x02C` ← 0（不做软复位，不轮询） | 执行核 0 的下电表 |
| 7 | 两组 IOMMU 打开分页，指向设备级空页目录（打开表的第 6 子步把 `INT_MASK` 写 0） | 已打开的一组由打开分页的入口倒序关掉，再执行核 0 的下电表 |
| 8 | 读两组的 `STATUS`、`DTE_ADDR`（`0x000` 用第 4 步的读数），写一行 `I` | 只读，不会失败 |
| 9 | 置"编码在运行"，再记电源状态（`EncOn`） | 不会失败 |
| 10 | 两组 `INT_MASK` ← 3（页错误与总线错误两位） | 两块屏蔽写回 0、清标志、关闭两组分页，再执行核 0 的下电表 |

- 第 9 步的标志与第 10 步的屏蔽顺序不能交换：先打开屏蔽再置标志时，标志为假期间到来的中断会被 ISR 丢掉（与 vdec0 上电链第 8、9 步同一理由）。
- 任一步失败写一行 `E` 级日志（阶段、`NTSTATUS` 与要关的部分），随后只按已执行的步骤反序关闭编码：两组的屏蔽写回 0（第 10 步失败过时）→ 清"编码在运行" → 关闭两组分页 → 核 0 的下电表。vdec0 与 AV1 的门控、电源位、分页与"视频在运行"标志不受影响，启动设备与 D0 仍返回成功。
- 上电链不做软复位。厂商驱动只在出错之后的 `rkvenc_reset` 里调用软复位 `rkvenc_soft_reset`，`rkvenc_reset` 只挂在 `mpp_hw_ops.reset` 上，由 `mpp_dev_reset` 在有复位请求时调用；时钟打开与运行时恢复都不写编码核的寄存器 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2453-2482、:2505-2514、:2727-2734][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:689-713、:2028-2030、:2634-2637]`。
- 刚上电、没有作业的编码核不会完成安全清除：开发板实测，在上电链里请求安全清除之后 `0x02C` 恒为 `0x00000000`，1000 次轮询 bit2 都不置起，上电链因此失败。软复位只用在出错复位（见[复位的设计](../reset/design.md)的编码核一节），那里轮询超时不算失败。
- 第 6 步只写厂商软复位序列末尾的两笔（`0x028` ← `0xFFFFFFFF`、`0x02C` ← 0），不写 `0x014`、不等 bit2 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2446-2447]`。上电之后 `0x02C` 的读数是 `0x00000000`（开发板实测），这两笔在板上不改变寄存器的值；保留这一步，使"编码在运行"置起之前 `0x02C` 为 0 不依赖上电后的初值，第 7～10 步的步号与日志里的阶段号也保持不变。表是 `RkgVidVencSeqClr`（`driver/video_venc_calc.h`），两笔都不读回。
- `0x020` 是中断使能：厂商的表里是 `int_en_base = 0x0020`，编码核的复位与启动作业都没有写过它 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:420-425]`；上电与下电各写一次 0，作业期间由启动步骤写 `0x1F7`，中断的放行由 `0x024` 的屏蔽位决定。
- 第 4 步的读数只核对不为 0 与 `0xFFFFFFFF`：编码核还没有在开发板上过电，ID 的取值未知 [推断]（开发板判据第 2 步读出后改写）。两组 `STATUS` 与 `DTE_ADDR` 只进日志，不判有效性（空闲的编码核 `0x02C` 可以是 0，分页打开前 `DTE_ADDR` 可以是 0）。
- 每一笔写编码窗口与它的 IOMMU 组窗口之前写一行 `D` 级日志并落盘，与 vdec0 上电链第 4 步起的规则相同。
- 完成后写一行 `I`：`video: venc power-on chain done: hwid 0x<读数>, group 0 status 0x<读数> dte 0x<读数>, group 1 status 0x<读数> dte 0x<读数>`。
- 核 1 不随链上电：上电链只为核 0 执行，核 1 只经诊断探测上电。

### 编码核 0 的下电链

在 vdec0 与 AV1 的下电链之前执行（`RkgVidLifeDown` 在停超时之后、两个提前返回之前调 `RkgVidVencLifeDown`）：

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | 两组的 `INT_MASK` ← 0 | 写失败仍继续：关闭分页的第 3 步会再写一次 0 |
| 2 | `0x020` ← 0（清中断使能） | — |
| 3 | `0x024` ← `0x3FF`（屏蔽编码核的全部中断） | — |
| 4 | 停单元（`RkgVidEngPowerDownStop`）：清引擎 2 的队列；清掉了已经启动的队首或引擎 2 还有扣留时先复位编码核（`RkgVidVencReset`），复位过之后重写第 1～3 步的四笔屏蔽（复位入口成功时把两组 `INT_MASK` 写回 3） | 复位失败：不关分页、不下电，写一行 `E`。复位入口在复位过程中失败时已把编码标为失效；它的"能否访问编码核 0"判定拒绝时一笔不写、不标失效，下电链在这里把编码标为失效：`EncOn` 已清，不标时"下电完成"的回答为是，编码却仍带电、分页仍开 |
| 5 | 清"编码在运行"（随中断那一份接入；关闭分页之前） | — |
| 6 | 两组关闭分页（先组 1、后组 0，各 5 步），成功之后还引擎 2 的扣留（与 vdec0 共用的第 2 版那一份由后停的引擎还） | 状态记为"失效"，写一行 `E`；不下电，vdec0 与 AV1 的下电链仍然执行 |
| 7 | 重读快照，核 0 能否下电（`RkgVidVencCanPowerOff0`：`0x14C` bit7 为 1、`0x290` bit6 为 0，即 `PD_VENC1` 已断电） | 核 1 仍带电：不执行下电表，状态记为"失效"，写一行 `E`；vdec0 与 AV1 的下电链仍然执行 |
| 8 | 核 0 的下电表（3 个设计步 6 子步） | 状态记为"失效"，写一行 `E`；vdec0 与 AV1 的下电链仍然执行 |

- 顺序固定：先屏蔽、再清标志、然后关闭分页与下电。反过来的结果与 vdec0 相同：屏蔽之前的最后一路中断落在"没有运行"的状态里被丢掉；分页在中断还能到来时就被关闭。
- 编码没有上电（`EncOn` 为 0）时一笔寄存器都不写，多个调用点重复调用是安全的；编码已上电但两块窗口已经解除映射时同样一笔都不写，写一行 `W` 记下两块窗口的指针，实际是否仍上电由下一次"能否为编码单元上电"的判定核对。
- 关闭分页之前读一次两组的 `STATUS` 与 `DTE_ADDR`（关闭分页的第 4 步把 `DTE_ADDR` 写回 0），完成后写一行 `I`：`video: venc power-off chain done: hwid 0x<读数>, ... (chains up <n>, down <n>)`。
- 编码的下电失败不阻断 vdec0 与 AV1 的下电链：编码上没有分页与作业跨过自己的下电链，切断 `PD_VENC0` 只影响编码核自己。
- 第 7 步：`PD_VENC1` 在 `PD_VENC0` 之下，核 1 的两根链接门控挂在核 0 的 `hclk`、`aclk` 下，核 1 的下电链没有走完时核 1 仍带电，不能先断它的父域与父时钟，理由与判定项见[编码的核心设计](../../encode/kernel/design.md)的"下电链"一节。核 0 已失效、标志为假而只执行下电表的那一支同样先做这一判定。

### 开关 `VideoDec1`

注册表开关 `VideoDec1`（DWORD，先读持久状态键、再读服务键的 `Parameters` 子键，启动设备与每次回到 D0 时读取）控制第二个解码核 vdec1 是否在第一次用到时上电。取值的换算照 `VideoEnable`、`VideoAv1`、`VideoEnc` 的同一纯函数（`RkgVidSwitchPlan`），只是值名不同：

| 取值 | 行为 |
|---|---|
| 没有这个值（缺省） | 按 1 执行，写一行 `video: switch absent from Parameters\VideoDec1: … (the default is on)` |
| 0 | 不为 vdec1 上电，一句日志都不记。诊断探测可以使用 |
| 1 | 在 vdec0 与 AV1 的链之后执行 vdec1 的上电链（见下面"vdec1 的上电链"一节），下电在 vdec0 的下电之前 |
| 2 | 一次性的 1：先把值写回 0 并调用 `ZwFlushKey`，两步都成功之后才按 1 执行；任一步失败时本次不上电，写一行原因 |

- 取值 2 的写回在任何提前返回之前完成（与另外三个开关同一做法）：即使 vdec1 的链因为前置条件不满足而不执行，这一次的"一次性"也已被消耗，不会留到下一次 D0 才生效。
- 取值不是 0、1、2 时按 0 处理，写一行 `W` 级日志说明收到的取值；值存在但读不出来同样按 0 处理并写一行原因。拒绝行的记法与 `VideoEnable` 相同：同一原因只在第一次写行，之后计数，原因或取值变化时重写一行。
- `VideoDec1` 不要求 vdec0 的上电链成功：vdec1 的上电取的是公共段的引用，`VideoEnable` 为 0 时公共段由 vdec1 自己单独上电（公共段单独上电的第一个用处，见"公共段与引用计数"一节与"vdec1 的上电链"一节）。

### vdec1 的上电链

顺序固定排在 vdec0 与 AV1 的链之后、编码的链之前（只为日志可读；公共段的占用由引用计数管，四个单元互不连坐）。四项前置条件不满足时整条不执行，写一行 `W`（同一原因只写第一次，之后计数）：资源表没有 vdec1 的两路中断（`VideoDec1` 在旧表上没有意义：认领与清除中断都做不到）；vdec1 的窗口没有映射；vdec1 的状态为"失效"（上一次的链、下电或复位失败之后）；已在运行（重复的 D0，静默返回、不写 `W`，与 vdec0 的同一支同一口径）。

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | 取 VDPU 公共段的引用（`RkgVidVdpuGet`；掩码为 0 时公共段单独上电，`VideoEnable` 为 0 的独立路径执行这一支） | 一行 `E`，整条不执行（拒绝与失败的原因行由取引用写） |
| 2 | 重读快照，"能否为 vdec1 上电"判定 | 放公共段的引用，一行 `E`，结束 |
| 3 | vdec1 上电表（`RkgVidUnitPowerOn`：判定、上电表与回退切片） | 回退已把 vdec1 关回断电，链条放公共段的引用并写一行 `E`；回退也失败时 vdec1 已标失效、电源状态不明，公共段的引用保留（引用留着，掩码里保持 vdec1 的位，vdec0 的下电按"公共段还有使用者"走 vdec0 段的下电表） |
| 4 | 重读快照，"能否访问 vdec1"判定 | 执行 vdec1 的下电表，放公共段的引用 |
| 5 | 读产品号（function 段偏移 0），核对不为 0 与 `0xFFFFFFFF` | 执行 vdec1 的下电表，放公共段的引用 |
| 6 | 复位入口（见[复位的设计](../reset/design.md)的 vdec1 一节：软复位，等不到就绪时按 CRU 复位表拉住再撤销五根复位线，读 ID 核对，已打开分页的组关闭、两组重新打开分页指向设备级空页目录） | 执行 vdec1 的下电表，放公共段的引用；分页关不掉的那一支 vdec1 已标失效、保持带电，公共段的引用不放 |
| 7 | 读两组的 `STATUS`、`DTE_ADDR`，写一行 `I` 级日志 | 只读，不会失败 |
| 8 | 经同步例程置"vdec1 在运行"，随后建立引擎 3 的超时定时器、DPC 与复位工作项（`RkgVidRstInit`） | — |
| 9 | 两组 `INT_MASK` ← 3（页错误与总线错误两位） | 两组的屏蔽写回 0、清标志、关闭两组分页，再执行下电表与放引用；第 8 步建立的那一套不在这里停，由下一次下电链的第 0 步停掉 |

- 第 1 步在判定之前：判定只看快照里的 PMU 位，要求公共段已上电；先判定的话 `VideoEnable` 为 0 时公共段还没有上电，判定永远不通过，公共段的独立路径就做不出来。
- 第 8、9 步的先后与 vdec0、编码核相同：先置标志再打开屏蔽，标志为假期间到来的中断靠打开分页写死的 `INT_MASK` ← 0 保证不会到来。
- 任一步失败写一行 `E` 级日志（阶段、`NTSTATUS` 与要关的部分），随后只按已执行的步骤反序关闭 vdec1。vdec0、AV1 与编码的门控、电源位、分页与"在运行"标志不受影响，启动设备与 D0 仍返回成功。
- 第 7 步之后写一行 `I`：`video: vdec1 power-on chain done: hwid 0x<读数>, group 0 status 0x<读数> dte 0x<读数>, group 1 status 0x<读数> dte 0x<读数>`（字段与编码核的完成行同一组）。两组的读数只进日志，不判有效性：vdec1 还没有在开发板上过电，`STATUS` 与 `DTE_ADDR` 没有可用的期望值。
- vdec1 是节点 1 的第二引擎（引擎 3，不报告自己的节点，见[两核调度的设计](../../engine/multicore/design.md)）。第 8 步的 `RkgVidRstInit` 与下电链第 0 步的 `RkgVidRstDone` 成对：`RkgVidRstDone` 不把"已建立"标志 `VidRstInit` 清回 0，下一次上电必须由上电链再调 `RkgVidRstInit` 清"停止中"并重新分配工作项，否则 vdec1 的超时与复位失效。`RkgVidRstInit` 必须在"在运行"之后：工作项与 DPC 只在标志为真时动硬件。每一笔写 vdec1 窗口的寄存器之前写一行 `D` 级日志并落盘，与 vdec0 上电链第 4 步起的规则相同。

### vdec1 的下电链

在 vdec0 与 AV1 的下电链之前、编码的下电之后执行（与上电的次序对称）。`RkgVidLifeDown` 在"视频不在运行"与"窗口已解映射"两个提前返回之前调它，vdec0 这次没有上电时它仍然执行（独立路径的 vdec1 也由这一条下电）：

| 步 | 动作 | 失败时 |
|---|---|---|
| 0 | 停引擎 3 的超时定时器与复位工作项（`RkgVidRstDone`：置"停止中"、取消定时器、等"已排队"归零之后释放工作项）。在"在运行"的判断之前执行：上一次上电留下的那一套同样要停 | 等不到归零时保留工作项到下一次上电复用，写一行 `W` |
| 1 | 两组 `INT_MASK` ← 0 | 写失败仍继续：关闭分页的第 3 步会再写一次 0 |
| 2 | 经同步例程清"vdec1 在运行"（屏蔽写 0 失败时推到关闭分页之后） | — |
| 2a | 停单元（`RkgVidEngPowerDownStop`，与 vdec0、AV1、编码核 0、编码核 1 的下电链同一段）：清引擎 3 的整队，被中止的作业按失败上报完成；清掉了已经启动而没有报完成的队首，或引擎 3 有扣留的影子页表时，先复位 vdec1（复位入口，见[复位的设计](../reset/design.md)的 vdec1 一节） | 复位失败：单元可能仍在访存，不关闭分页、不下电、不放公共段的引用，写一行 `E`。CRU 复位、读 ID 核对、关闭已打开的组与重新打开分页的失败，复位入口已把 vdec1 标为失效；窗口没有映射与设备级空页目录取不到两种失败不标失效，但在这一步不会出现：窗口在本链开头已核对，空页目录在上电链的复位入口里已分配，只随窗口解除映射一起释放 |
| 3 | 两组关闭分页（先组 1、后组 0） | 状态记为"失效"，写一行 `E`；不下电，公共段的引用不放，扣留不还 |
| 3a | 还引擎 3 的扣留（`RkgVidShadReleaseHeldEng`）：分页已关，vdec1 不再按扣住的影子页表访存 | 没有扣留时不做任何事 |
| 4 | vdec1 下电表（4 个设计步 7 个子步） | 状态记为"失效"，写一行 `E`；公共段的引用不放 |
| 5 | 放 VDPU 公共段的引用（`RkgVidVdpuPut`；掩码清到 0 时执行公共段的下电表——独立路径里这就是 `PD_VDPU` 断电）。vdec1 不持低速段，收尾只有这一步 | 放引用不返回完成：放引用写自己的 `E` 行，链条再写一行 `E` 并把 vdec1 标为失效；完成行与 `chains down` 不写 |

- 顺序固定：先屏蔽、再清标志、然后停单元、关闭分页与下电（与 vdec0 的下电链同一规则与理由，见[中断分派的设计](../interrupts/design.md)的"屏蔽与标志的先后"）。先停单元再关闭分页的依据：主线 IOMMU 驱动把 IOMMU 设为主设备运行时电源的供给方（`device_link_add` 带 `DL_FLAG_PM_RUNTIME`），只在主设备挂起之后才挂起 IOMMU、关闭分页 [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1167-1168][参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1330-1338]。
- vdec1 没有上电（"在运行"为假）时一笔寄存器都不写，多个调用点重复调用是安全的；vdec1 已上电但窗口已经解除映射时同样一笔都不写，只清标志并写一行 `W`（同一原因只在第一次写行），实际是否仍上电由下一次"能否为 vdec1 上电"的判定核对。
- 两段都放好之后才计下电次数并写一行 `I`：`video: vdec1 power-off chain done (chains up <n>, down <n>; irq isr <n> dpc <n>; vdec1 <n> <n> <n> <n> <n> <n> <n> <n>; group 0 page <n> write <n> bus <n>; group 1 page <n> write <n> bus <n>)`。`chains up`、`down` 是 vdec1 上电链与下电链已完成的次数；`irq isr`、`dpc` 是 ISR 认领与 DPC 处理 vdec1 两路中断的次数（不含 vdec0）；`vdec1` 后的八个数按 function 段 `0x380` 的 bit2～bit9 计数；每组的三个数按页错误读、页错误写、总线读错误计数。各项的位义见[诊断的参考](../diagnostics/reference.md)的日志表。
- vdec1 的下电失败不阻断 vdec0 与 AV1 的下电链：引擎 3 的队列已在第 2a 步清过，切断 `PD_RKVDEC1` 之后 `PD_VDPU` 仍由 vdec0 或 AV1 占着。

## AV1（PD_AV1）

本节写 AV1 解码单元的电源域与时钟：快照、两项判定、目标分频与上电、下电两张步骤表。纯逻辑在 `driver/video_av1_calc.h`，与 vdec0 共用执行器 `RkgVidSeqRun`、步骤结构 `RKG_VID_SEQ_STEP`、判定结构 `RKG_VID_CHK` 与"同一原因只写第一次"的记法（`RkgVidChkLogAgain`）。寄存器的偏移与位见 [platform.md](platform.md) 的 PMU、AV1 时钟与 AV1 复位位三节。

### 与 vdec0 上电链的先后

- `PD_AV1` 只挂在 `PD_VDPU` 下，它的切换依赖两个 VDPU 根时钟（`aclk_vdpu_root`、`hclk_vdpu_root`）。因此 AV1 的上电表在 vdec0 的上电链完成之后执行，下电表在 vdec0 的下电链之前执行；两张表都不写 `GATE_CON(40)`、`(44)`、`(45)`（调用点见上面 VID-PLAT-PWR-EN 的"AV1 的上电链"与"AV1 的下电链"两节）。
- AV1 上电或下电失败只关 AV1 自己：vdec0 的状态与"视频在运行"标志不受影响，GPU 与显示不受影响。

### 快照

AV1 的快照是 17 个 32 位寄存器（结构 `RKG_VID_AV1_SNAP`）：复用 vdec0 快照的 9 个 PMU 寄存器（同一组寄存器，读一次两边都覆盖），另读 AV1 专用的 `CLKSEL_CON(163)`、`GATE_CON(44)`、`GATE_CON(68)`、`SOFTRST_CON(68)` 四个 CRU 寄存器；GPLL 的四个寄存器与 vdec0 快照的 GPLL 段相同，"能否为 AV1 上电"的第 4 项要用，一并放进本结构。结构另立，不改 `RKG_VID_SNAP`（vdec0 的诊断出参布局保持不变）。

解码：`RkgVidAv1Gpll` 复用 `RkgVidGpll` 的算法；六个门控（`RkgVidAv1GateOn`）与四根复位线（`RkgVidAv1RstHeld`）逐一解出；两个根时钟（`RkgVidAv1Clks`）按 `CLKSEL_CON(163)` 的字段解出源、分频与频率，与 vdec0 的十时钟同一套结构。`GATE_CON(68)` 的六个门控只服务 AV1，开关它们不影响 vdec0。

### 能否为 AV1 上电

`RkgVidAv1CanPowerOn` 逐项判定，返回第一个不满足的项；任一项不满足时不写任何寄存器。调用前提：vdec0 的上电链已经完成（本判定只核对 PMU 的状态，不核对 CRU 的门控——两个 VDPU 根时钟由 vdec0 的链保证）。

1. 快照有效。
2. `PD_VDPU` 已上电且撤出空闲：`0x290` bit9 为 1，且 `0x120` bit8 为 0。
3. `PD_AV1` 已断电：`0x14C` bit12 为 1，且 `0x290` bit11 为 0。
4. GPLL 可用：与 vdec0 的同一判据（PLL 模式、k 为 0、正好 1188 MHz）。

### 能否访问 AV1

上电表完成之后、读 AV1 解码器或 VSI IOMMU 的任何寄存器之前重读快照，`RkgVidAv1CanAccess` 逐项判定，返回第一个不满足的项。以下各项全部满足时才能读：

1. `0x290` bit11 为 1：`PD_AV1` 已上电。
2. `0x120` bit9 为 0：总线已撤出空闲。
3. `GATE_CON(68)` 的 bit0～5 为 0：六个门控已打开。
4. `GATE_CON(44)` 的 bit0 与 bit2 为 0：两个 VDPU 根时钟已打开（两根链接门控挂在它们下面）。
5. `SOFTRST_CON(68)` 的 bit1、2、4、5 为 0：四根复位线都没有拉着。

- 判定不通过时不读，按失败处理并执行下电表。

### 目标分频

一笔整字写 `CLKSEL_CON(163)`，写使能 `0x01FF` 盖住全部三个字段；写后读回，各字段必须等于目标值。

| 时钟 | 写入值 | 结果 |
|---|---|---|
| `CLKSEL_CON(163)` | `0x01FF0002` | `aclk_av1_root` = GPLL ÷3 = 396 MHz；`pclk_av1_root` = `clk_200m_src`（198 MHz） |

- 两个频率都不高于设备树的 400 MHz 上限；`pclk_av1_root` 的源最高 198 MHz，400 MHz 达不到（[platform.md](platform.md) 的 AV1 时钟一节）。
- 每次上电都重写，不沿用固件留下的值；写入时 `GATE_CON(68)` 的六个门控都已关闭（上电表第 1 步）。

### 上电

前提："能否为 AV1 上电"判定通过，且 vdec0 的上电链已完成。

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭将要改动的门控 | `GATE_CON(68)` ← `0x003F003F` | 读回 bit0～5 全为 1 |
| 2 | 写选源与分频 | 见"目标分频"的表 | 读回字段等于目标 |
| 3 | 打开 `PD_AV1` 切换期间的时钟 | `GATE_CON(68)` ← `0x003F0000` | 读回 bit0～5 全为 0 |
| 4 | 记录 `PD_AV1` 的内存状态 | 读 `0x1F8` bit20 | 为 0 时执行第 6 步 |
| 5 | `PD_AV1` 上电 | `0x14C` ← `0x10000000` | — |
| 6 | `PD_AV1` 内存复位（仅第 4 步为 0 时） | 等 `0x1F0` bit20 为 1；延时 20 µs；`0x1A0` ← `0x10001000`；等 `0x1F8` bit20 为 1；`0x1A0` ← `0x10000000`；等 `0x1F8` bit20 为 0 | 各 10 ms |
| 7 | 等 `PD_AV1` 上电 | — | `0x290` bit11 为 1，10 ms |
| 8 | 撤销 `PD_AV1` 的空闲请求 | `0x10C` ← `0x02000000` | 等 `0x118` bit9 为 0，再等 `0x120` bit9 为 0，各 10 ms |

- 共 15 个子步（表 `RkgVidAv1SeqUp`）。第 1 步关闭的六个门控只服务 AV1；"能否为 AV1 上电"已确认 `PD_AV1` 断电，关闭它们不影响正在工作的单元。
- 第 3 步打开的是设备树为 `PD_AV1` 列出的三个时钟加它们的父时钟：两个设备时钟（bit2、bit5）、两个链接门控（bit1、bit4）与两个根时钟（bit0、bit3）。两个 VDPU 根时钟（`GATE_CON(44)` bit0、bit2）已由 vdec0 的上电链打开，本表不写 `GATE_CON(44)`。
- 第 3 步之后六个门控保持打开，直到下电表第 3 步：设备树没有为 `PD_AV1` 单独列出"切换后关闭"的时钟，六个门控也不服务其他单元。
- 第 5～8 步与 vdec0 上电表的第 11～14 步同一结构，位换成 `PD_AV1` 的（pwr bit12、握手 bit9、内存 bit20）。

### 下电

本表在 vdec0 的下电链之前执行：`PD_VDPU` 仍上电、它的时钟仍打开，本表不写 `GATE_CON(44)`。

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 请求 `PD_AV1` 总线空闲 | `0x10C` ← `0x02000200` | 等 `0x118` bit9 为 1，再等 `0x120` bit9 为 1，各 10 ms |
| 2 | `PD_AV1` 断电 | `0x14C` ← `0x10001000` | 等 `0x290` bit11 为 0，10 ms |
| 3 | 关闭 AV1 的六个门控 | `GATE_CON(68)` ← `0x003F003F` | 读回 bit0～5 全为 1 |

- 共 6 个子步（表 `RkgVidAv1SeqDown`）。不需要"打开切换期间的时钟"一步：六个门控在上电表第 3 步之后保持打开。
- 第 1 步等不到空闲时不断电（总线未空闲时切断电源，正在进行的访问不会完成 `[推断]`），返回失败、保留现场，状态记为"失效"，与 vdec0 下电的同一规则。
- 下电后 `0x10C` 的 bit9 保持为 1，下一次上电的第 8 步撤销它；Linux 空闲时同样对已断电的域保持空闲请求。

### 失败与回退

| 失败位置 | 回退 |
|---|---|
| "能否为 AV1 上电"判定 | 不写任何寄存器 |
| 上电第 1～3 步 | 执行下电第 3 步（关门控；还没有写 PMU） |
| 上电第 5～8 步 | 执行下电第 2～3 步（先断 `PD_AV1` 的电再关门控） |
| "能否访问 AV1"判定 | 执行下电表 |
| 下电任一步 | 不再继续，状态记为"失效" |

- 回退切片由 `RkgVidAv1SeqDownFrom` 找出，写法与 vdec0 的 `RkgVidSeqDownFrom` 相同；回退也失败时返回"失效"，本次加载期间不再为 AV1 上电，直到设备重新启动。
- 上电第 5～8 步失败的回退不做空闲握手：单元是本表刚上电的，"能否访问 AV1"还没有执行过，没有访问者；对照 vdec0 上电第 5～8 步失败的同一处理（直接断电，再关门控）。
- 每一次失败都写出：单元、序列（上电、下电或回退）、步号、寄存器偏移、期望值与最后读数；写 PMU 的每一笔之前落盘日志，与 vdec0 的规则相同。

## 编码核（PD_VENC0、PD_VENC1）

本节写编码单元两核的电源域与时钟：快照、三项判定、目标分频、每核各一张上电与下电表。纯逻辑在 `driver/video_venc_calc.h`，与 vdec0、AV1 共用执行器 `RkgVidSeqRun`、步骤结构 `RKG_VID_SEQ_STEP`、判定结构 `RKG_VID_CHK` 与"同一原因只写第一次"的记法（`RkgVidChkLogAgain`）。寄存器的偏移、位与开发板读数见 [platform.md](platform.md) 的"编码核的时钟""编码核的复位位"与"编码核的读数"三节；逐子步的写值与读回核对见[编码单元（内核）的设计](../../encode/kernel/design.md)。

### 与 vdec0、AV1 的先后

- `PD_VENC0` 与 `PD_RKVDEC0`、`PD_AV1` 都挂在 `PD_VCODEC` 下，`PD_VENC1` 挂在 `PD_VENC0` 下。编码核的上电不经过 `PD_VDPU`，不需要 vdec0 或 AV1 先上电；编码核的表不写 `PD_VCODEC`，只核对它已上电（与 vdec0 的同一规则）。
- 两核之间的先后固定：核 0 先上电，核 1 在核 0 之后。核 1 的两个链接门控挂在核 0 的 `hclk_rkvenc0`、`aclk_rkvenc0` 下。
- 两核的上电与下电只关编码核：vdec0 的"视频在运行"标志、AV1 的门控与分页、GPU 与显示都不受影响。
- 自动上电（开关 `VideoEnc`）只为核 0：链在 vdec0 与 AV1 的链判定之后执行，下电在它们的下电之前；核 1 只经诊断探测上电。顺序只为日志可读，两边的判定互不引用——编码核的上电不经过 `PD_VDPU`（见上面 VID-PLAT-PWR-EN 的"开关 `VideoEnc`""编码核 0 的上电链""编码核 0 的下电链"三节）。

### 快照

编码核的快照是 19 个 32 位寄存器（结构 `RKG_VID_VENC_SNAP`）：复用 vdec0 快照的 9 个 PMU 寄存器（同一组寄存器，读一次两边都覆盖），另读编码核专用的 `CLKSEL_CON(102)`、`(104)`、`GATE_CON(47)`、`(48)`、`SOFTRST_CON(47)`、`(48)` 六个 CRU 寄存器；GPLL 的四个寄存器与 vdec0 的 GPLL 段相同，"能否为编码单元上电"的第 4 项要用，一并放进本结构。结构另立，不改 `RKG_VID_SNAP`（vdec0 的诊断出参布局保持不变）。

解码：`RkgVidVencGpll` 复用 `RkgVidGpll` 的算法；门控与复位线的查询由 `RkgVidVencGateOn`、`RkgVidVencRstHeld` 按核解出；三个时钟（`RkgVidVencClks`）按 `CLKSEL_CON(102)` 或 `(104)` 的字段解出源、分频与频率，与 vdec0 的十时钟同一套结构。诊断出参只平铺编码核的六个 CRU 寄存器（`RkgVidVencCruFlatten`，顺序与结构声明一致）；PMU 与 GPLL 的同名寄存器在 vdec0 的快照行里。

### 能否为编码单元上电

`RkgVidVencCanPowerOn` 逐项判定，返回第一个不满足的项；任一项不满足时不写任何寄存器。调用前提：编码核的窗口已映射（快照读得到）。

1. 快照有效。
2. `PD_VCODEC` 已上电：`0x14C` bit2 为 0，且 `0x180` bit2 为 0。
3. `PD_VENC0` 与 `PD_VENC1` 都已断电：`0x14C` 的 bit6、bit7 为 1，且 `0x290` 的 bit5、bit6 为 0。
4. GPLL 可用：与 vdec0 的同一判据（PLL 模式、k 为 0、正好 1188 MHz）。

- 第 3 项要求两核都断电：上电表按核执行，第 1 步关闭的门控只服务本核，上电从两核都断电的状态开始。
- 核 1 另有一个入口 `RkgVidVencCanPowerOn1`：项 1、2、4 相同，第 3 项只要求 `PD_VENC1` 断电（`0x14C` bit7 为 1、`0x290` bit6 为 0），第 5 项要求核 0 已上电且撤出空闲（`0x290` bit5 为 1、`0x120` bit4 为 0）。核 0 未上电或仍空闲时在第 5 项拒绝。

### 能否访问编码核 0 与编码核 1

上电表完成之后、读写编码核窗口的任何寄存器之前重读快照，`RkgVidVencCanAccess0` 与 `RkgVidVencCanAccess1` 逐项判定，返回第一个不满足的项。以下各项全部满足时才能访问：

1. `0x290` bit5（核 1 为 bit6）为 1：本核已上电。
2. `0x120` bit4（核 1 为 bit5）为 0：总线已撤出空闲。
3. `GATE_CON(47)` 的 bit0、1、4、5、6（核 1 为 `GATE_CON(48)` 的 bit0～6）为 0：门控已打开。
4. `SOFTRST_CON(47)`（核 1 为 `SOFTRST_CON(48)`）的 bit2～6 为 0：复位线都没有拉着。
5. 核 1 另要 `GATE_CON(47)` 的 bit0、1、4、5 为 0：核 1 的四个门控挂在核 0 的根时钟与设备时钟下。

- 判定不通过时不读，按失败处理并关闭编码核。

### 目标分频

一笔整字写 `CLKSEL_CON(102)`（核 1 为 `(104)`），写使能 `0xFFFF` 盖住低 16 位的全部字段；写后读回低 16 位，必须等于 `0x0208`。

| 时钟 | 写入值 | 结果 |
|---|---|---|
| `CLKSEL_CON(102)`、`(104)` | `0xFFFF0208` | `hclk_rkvencN_root` = `clk_200m_src`（198 MHz）；`aclk_rkvencN_root` = GPLL ÷3 = 396 MHz；`clk_rkvencN_core` = GPLL ÷2 = 594 MHz |

- 两个频率都不高于设备树的上限：`aclk_rkvencN` 500 MHz，`clk_rkvencN_core` 800 MHz。
- 取 GPLL 整数分频的理由与 vdec0 的同一行设计选择：GPLL 是固定的 1188 MHz 系统 PLL；AUPLL 可能随音频设置改变，CPLL 与 GPU 的 750 MHz 档共用。
- 每次上电都重写，不沿用固件留下的值；写入时本核的门控都已关闭（上电表第 1 步）。开发板实测固件留下的是 CPLL ÷3 与 AUPLL ÷1。

### 上电与下电

上电表按核那张（核 0 为 `RkgVidVenc0SeqUp`，9 个设计步 16 个子步）。

| 步 | 动作 | 核 1 的差别 |
|---|---|---|
| 1 | 关闭将要改动的五个门控 | `GATE_CON(48)` ← `0x007F007F`（七个） |
| 2 | 写选源与分频 | `CLKSEL_CON(104)` |
| 3 | 打开切换期间的四个门控 | `GATE_CON(48)` ← `0x003F0000`（六个） |
| 4 | 记录本核的内存状态（`0x1F8` bit14） | 位换 bit15 |
| 5 | 本核上电：`0x14C` ← `0x00400000` | `0x00800000` |
| 6 | 内存复位（仅第 4 步记录为 0 时）：等链上电、延时 20 µs、断内存电再上电，各 10 ms | 位换 bit15，`0x1A0` 写 `0x00800080` 与 `0x00800000` |
| 7 | 等本核上电：`0x290` bit5 为 1，10 ms | bit6 |
| 8 | 撤销空闲请求，等应答与空闲各 10 ms | `0x10C` ← `0x00200000`，位换 bit5 |
| 9 | 打开本核的核心时钟 | `GATE_CON(48)` ← `0x00400000` |

下电表（核 0 为 `RkgVidVenc0SeqDown`，3 个设计步 6 个子步）：

| 步 | 动作 | 核 1 的差别 |
|---|---|---|
| 1 | 请求总线空闲，等应答与空闲各 10 ms | `0x10C` ← `0x00200020`，位换 bit5 |
| 2 | 本核断电：`0x14C` ← `0x00400040`，等 `0x290` bit5 为 0，10 ms | `0x00800080`，bit6 |
| 3 | 关闭本核的五个门控（读回五位全为 1） | `GATE_CON(48)` ← `0x007F007F`（七个） |

- 上电表第 1 步关闭的门控只服务本核。"能否为编码单元上电"（核 1 为"能否为编码核 1 上电"）已确认本核断电，关闭它们不影响正在工作的单元。
- 第 3 步打开的是设备树为本域列出的时钟加它们的父时钟：核 0 打开 `GATE_CON(47)` 的 bit0、1、4、5；核 1 打开 `GATE_CON(48)` 的 bit0～5。核 1 的表不写 `GATE_CON(47)`。
- 第 4～6 步与 vdec0 上电表的同一结构。开发板实测 Windows 下两核的 `0x1F8` bit14、bit15 为 1（内存断电），第 6 步跳过；内存仍上电的那一支尚未在板上出现。
- 第 9 步之后五个（核 1 为七个）门控全部打开；下电表第 3 步再全部关闭。
- 下电后 `0x10C` 的 bit4（核 1 为 bit5）保持为 1，下一次上电的第 8 步撤销它；与 vdec0、AV1 同一做法。

### 失败与回退

| 失败位置 | 回退 |
|---|---|
| 两项"能否上电"的判定 | 不写任何寄存器 |
| 上电第 1～3 步 | 执行本核下电表的第 3 步（关门控） |
| 上电第 5～8 步 | 执行本核下电表的第 2～3 步 |
| "能否访问"判定 | 执行本核的下电表 |
| 下电任一步 | 不再继续，状态记为"失效" |
| 探测模式 2 关闭该核的两组分页 | 本核标为"失效"，出参记为分页阶段（`FailStage` 为 8，已经记过更早的失败时不覆盖），随后仍然执行本核的下电表 |

- 探测模式 2 的关闭分页失败之后仍然执行该核的下电表：这次上电由探测自己做、探测结束之后没有别的使用者，分页状态不明时更要断电；"失效"只决定这一核以后能否再上电。编码核不取 `PD_VDPU` 的公共段与低速段，下电表切断的是它自己的 `PD_VENC0` 与 `PD_VENC1`，别的单元不受影响。两个域留在上电时"能否为编码单元上电"第 3 项不通过（`0x14C` 的 bit6、bit7 要都是 1），下一次探测直接拒绝，域一直带电。下电随后也失败时出参保留分页阶段，下电的失败另写它自己的原因行。
- 按核的表入口 `RkgVidVencSeqPowerOn` 与 `RkgVidVencSeqPowerOff` 不带回退：失败时返回步号、寄存器组、偏移、期望值与最后读数。核 0 的回退由 `RkgVidVenc0SeqPowerOn` 加上（上电表失败后按上表执行回退切片，结果与 vdec0 的 `RkgVidSeqPowerOn` 同一套：完成、失败但回退完成、失效），上电链经三个单元同一个入口 `RkgVidUnitPowerOn` 调它；单元 4 的两核上电（`RkgVidVencUnitUp`）按核反序关闭，核 0 一段与 `RkgVidVenc0SeqPowerOn` 写同一串寄存器（主机单测逐笔比较）。
- 核 1 的上电失败不回退核 0：核 0 的上电是核 1 的前提，编码核关闭时先关核 1、再关核 0。
- 每一次失败都写出：单元、序列、步号、寄存器偏移、期望值与最后读数；写 PMU 的每一笔之前落盘日志，与 vdec0 的规则相同。

## vdec1（PD_RKVDEC1）

本节写第二个解码核的电源域与时钟：快照、两项判定、目标分频与上电、下电两张步骤表。纯逻辑在 `driver/video_vdec1_calc.h`，与 vdec0、AV1 共用执行器 `RkgVidSeqRun`、步骤结构 `RKG_VID_SEQ_STEP`、判定结构 `RKG_VID_CHK` 与"同一原因只写第一次"的记法（`RkgVidChkLogAgain`）。寄存器的偏移、位与读数见 [platform.md](platform.md) 的 vdec1 时钟、vdec1 复位位与 vdec1 读数三节。单元下标 `RKG_VID_UNIT_VDEC1` = 3，快照进单元描述的联合 `RKG_VID_USNAP`（`driver/video.h`）。两张表的调用点是 vdec1 的上电链与下电链（见上面 VID-PLAT-PWR-EN 的"vdec1 的上电链""vdec1 的下电链"两节）、复位入口与按需探测（[诊断](../diagnostics/reference.md)的单元 1）。

### 与公共段的先后

- `PD_RKVDEC1` 与 `PD_RKVDEC0` 同构，父域是 `PD_VDPU` 与 `PD_VCODEC`（本驱动不操作 `PD_VCODEC`）。vdec1 的上电表在公共段上电之后执行（"能否为 vdec1 上电"判定要求公共段已上电），下电表在公共段下电之前执行；两张表都不写公共段的寄存器（`GATE_CON(44)`、`(45)`、`CLKSEL_CON(98)`、`(99)`，`PD_VDPU` 的 PMU 位）。
- 与 vdec0 的相对次序由调用点定：vdec1 的上电在 vdec0 与 AV1 之后、下电在 vdec0 之前。vdec0 与 vdec1 的门控位与电源位互相独立，一个单元上电或下电失败不影响另一个。

### 快照

vdec1 的快照是 17 个 32 位寄存器（结构 `RKG_VID_VDEC1_SNAP`）：复用 vdec0 快照的 9 个 PMU 寄存器（同一组寄存器，读一次两边都覆盖），另读 vdec1 专用的 `CLKSEL_CON(93)`、`(94)`、`GATE_CON(41)`、`SOFTRST_CON(41)` 四个 CRU 寄存器；GPLL 的四个寄存器与 vdec0 快照的 GPLL 段相同，"能否为 vdec1 上电"的第 4 项要用，一并放进本结构。结构另立，不改 `RKG_VID_SNAP`（vdec0 的诊断出参布局保持不变）。

解码：`RkgVidVdec1Gpll` 复用 `RkgVidGpll` 的算法；九个门控（`RkgVidVdec1GateOn`）与七根复位线（`RkgVidVdec1RstHeld`）逐一解出。`GATE_CON(41)` 的九个门控只服务 vdec1，开关它们不影响 vdec0 与 AV1。

### 能否为 vdec1 上电

`RkgVidVdec1CanPowerOn` 逐项判定，返回第一个不满足的项；任一项不满足时不写任何寄存器。调用前提：公共段已由 `RkgVidVdpuGet` 上电。本判定只核对快照里的 PMU 位，不读公共段的引用掩码——掩码是软件状态，判定只看硬件。

1. 快照有效。
2. `PD_VDPU` 已上电且撤出空闲：`0x290` bit9 为 1，且 `0x120` bit8 为 0。
3. `PD_RKVDEC1` 已断电：`0x14C` bit9 为 1，且 `0x290` bit8 为 0。
4. GPLL 可用：与 vdec0 的同一判据（PLL 模式、k 为 0、正好 1188 MHz）。

### 能否访问 vdec1

上电表完成之后、读写 vdec1 窗口的任何寄存器之前重读快照，`RkgVidVdec1CanAccess` 逐项判定，返回第一个不满足的项。以下各项全部满足时才能访问：

1. `0x290` bit8 为 1：`PD_RKVDEC1` 已上电。
2. `0x120` bit7 为 0：总线已撤出空闲。
3. `GATE_CON(41)` 的 bit0～8 为 0：九个门控已打开。
4. `SOFTRST_CON(41)` 的 bit2～8 为 0：七根复位线都没有拉着。

- 判定不通过时不读，按失败处理并执行下电表。

### 目标分频

两笔整字写 `CLKSEL_CON(93)`、`(94)`，写使能分别盖住本表字段（`0x7FFF`、`0x1FFF`）；写后读回，各字段必须等于目标值。

| 寄存器 | 写入值 | 结果 |
|---|---|---|
| `CLKSEL_CON(93)` | `0x7FFF0204` | `hclk_rkvdec1_root` = `clk_200m_src`（198 MHz）；`aclk_rkvdec1_root` = GPLL ÷2 = 594 MHz；`clk_rkvdec1_ca` = GPLL ÷2 = 594 MHz |
| `CLKSEL_CON(94)` | `0x1FFF0081` | `clk_rkvdec1_hevc_ca` = GPLL ÷2 = 594 MHz；`clk_rkvdec1_core` = GPLL ÷2 = 594 MHz |

- 频率都不高于设备树的上限（`aclk_rkvdec1` 800 MHz，`clk_rkvdec1_core` 与 `clk_rkvdec1_ca` 600 MHz，`clk_rkvdec1_hevc_ca` 1000 MHz）。厂商内核 Armbian 下实测 `clk_rkvdec1_core`、`clk_rkvdec1_ca` 为 594 MHz、`hclk_rkvdec1` 为 198 MHz，与目标一致（[platform.md](platform.md) 的 vdec1 读数一节）。
- 与 vdec0 的目标同一张表（"所有可分频的时钟取 GPLL ÷2、总线时钟取常开固定源"），字段位置按本寄存器的布局换：`CLKSEL_CON(93)` 的三个字段分属三个时钟，`(94)` 的两个分频字段在 bit0 与 bit7。
- 每次上电都重写，不沿用固件留下的值；写入时九个门控都已关闭（上电表第 1 步）。

### 上电

前提：公共段已上电（`PD_VDPU` 上电、两个 VDPU 根时钟已打开），"能否为 vdec1 上电"判定通过。

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭将要改动的门控 | `GATE_CON(41)` ← `0x01FF01FF` | 读回 bit0～8 全为 1 |
| 2 | 写选源与分频 | 见"目标分频"的表 | 读回字段等于目标 |
| 3 | 打开 `PD_RKVDEC1` 切换期间的时钟 | `GATE_CON(41)` ← `0x003F0000` | 读回 bit0～5 全为 0 |
| 4 | 记录 `PD_RKVDEC1` 的内存状态 | 读 `0x1F8` bit17 | 为 0 时执行第 6 步 |
| 5 | `PD_RKVDEC1` 上电 | `0x14C` ← `0x02000000` | — |
| 6 | `PD_RKVDEC1` 内存复位（仅第 4 步为 0 时） | 等 `0x1F0` bit17 为 1；延时 20 µs；`0x1A0` ← `0x02000200`；等 `0x1F8` bit17 为 1；`0x1A0` ← `0x02000000`；等 `0x1F8` bit17 为 0 | 各 10 ms |
| 7 | 等 `PD_RKVDEC1` 上电 | — | `0x290` bit8 为 1，10 ms |
| 8 | 撤销 `PD_RKVDEC1` 的空闲请求 | `0x10C` ← `0x00800000` | 等 `0x118` bit7 为 0，再等 `0x120` bit7 为 0，各 10 ms |
| 9 | 打开 vdec1 的设备时钟 | `GATE_CON(41)` ← `0x01FF0000` | 读回 bit0～8 全为 0 |

- 共 17 个子步（表 `RkgVidVdec1SeqUp`）。第 1 步关闭的九个门控只服务 vdec1；"能否为 vdec1 上电"已确认 `PD_RKVDEC1` 断电，关闭它们不影响正在工作的单元。
- 第 3 步打开的是设备树为 `PD_RKVDEC1` 列出的时钟加它们的父时钟：两个设备时钟（bit2、bit3）、两个链接门控（bit4、bit5）与两个根时钟（bit0、bit1）；`GATE_CON(41)` 没有 CCU 位。两个 VDPU 根时钟（`GATE_CON(44)` bit0、bit2）已由公共段的表打开，本表不写 `GATE_CON(44)`。
- 第 3 步之后九个门控保持打开，直到下电表第 4 步。
- 第 4～8 步与 vdec0 段上电表的第 10～14 步同一结构，位换成 `PD_RKVDEC1` 的（pwr bit9、握手 bit7、内存 bit17）。

### 下电

本表在公共段的下电之前执行：`PD_VDPU` 仍上电、它的时钟仍打开，本表不写 `GATE_CON(44)`、`(45)`。

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 打开 `PD_RKVDEC1` 切换期间的时钟 | `GATE_CON(41)` ← `0x003F0000` | — |
| 2 | 请求 `PD_RKVDEC1` 总线空闲 | `0x10C` ← `0x00800080` | 等 `0x118` bit7 为 1，再等 `0x120` bit7 为 1，各 10 ms |
| 3 | `PD_RKVDEC1` 断电 | `0x14C` ← `0x02000200` | 等 `0x290` bit8 为 0，10 ms |
| 4 | 关闭 vdec1 的九个门控 | `GATE_CON(41)` ← `0x01FF01FF` | 读回 bit0～8 全为 1 |

- 共 7 个子步（表 `RkgVidVdec1SeqDown`）。
- 第 2 步等不到空闲时不断电（总线未空闲时切断电源，正在进行的访问不会完成 `[推断]`），返回失败、保留现场，状态记为"失效"，与 vdec0 下电的同一规则。
- 下电后 `0x10C` 的 bit7 保持为 1，下一次上电的第 8 步撤销它；与 vdec0、AV1 同一做法。

### 失败与回退

| 失败位置 | 回退 |
|---|---|
| "能否为 vdec1 上电"判定 | 不写任何寄存器 |
| 上电第 1～3 步 | 执行下电第 4 步（关门控；还没有写 PMU） |
| 上电第 5～9 步 | 执行下电第 3～4 步（先断 `PD_RKVDEC1` 的电再关门控） |
| "能否访问 vdec1"判定 | 执行下电表 |
| 下电任一步 | 不再继续，状态记为"失效" |

- 回退切片由 `RkgVidVdec1SeqDownFrom` 找出，写法与 vdec0 的 `RkgVidSeqDownFrom` 相同；回退也失败时返回"失效"，本次加载期间不再为 vdec1 上电，直到设备重新启动。
- 上电第 5～9 步失败的回退不做空闲握手：单元是本表刚上电的，"能否访问 vdec1"还没有执行过，没有访问者；对照 vdec0 段与 AV1 的同一处理。
- 每一次失败都写出：单元、序列（上电、下电或回退）、步号、寄存器偏移、期望值与最后读数；写 PMU 的每一笔之前落盘日志，与 vdec0 的规则相同。

## VDPU121（PD_VDPU 下的旧格式解码）

本节写旧格式解码单元 VDPU121（MPEG-1/2、MPEG-4 Part 2、VP8，与 VEPU2 编码段、AVS+ 共用一块 `0xFDB50000` 长 `0x1000` 的窗口）的电源域与时钟：快照、两项判定、上电与下电两张步骤表、读写通路的核对表与一组 IOMMU 的 Bank。纯逻辑在 `driver/video_v121_calc.h`，与其余单元共用执行器 `RkgVidSeqRun`、步骤结构 `RKG_VID_SEQ_STEP`、判定结构 `RKG_VID_CHK` 与"同一原因只写第一次"的记法（`RkgVidChkLogAgain`）。寄存器的偏移、位与读数见 [platform.md](platform.md) 的 `aclk_vpu`、`hclk_vpu` 两行与 VDPU 的复位位一节。单元下标 `RKG_VID_UNIT_VDPU121` 为 5，快照进单元描述的联合 `RKG_VID_USNAP`（`driver/video.h`）。两张表的调用点是 VDPU121 的上电链、下电链、复位入口与按需探测（[诊断](../diagnostics/reference.md)的单元 5）。

### 与公共段、低速段的先后

- VDPU121 没有自己的电源域，在 `PD_VDPU` 下；`PD_VDPU` 与两个 VDPU 根时钟由公共段（`RkgVidVdpuGet`）上电。两个低速段门控（`GATE_CON(44)` bit1 `aclk_vdpu_low_root`、bit5 `aclk_vdpu_low_pre`）是 VDPU121、IEP2 与四个 JPEG 编码核的共同父时钟，由低速段按单元位掩码开关，见下面 `VID-PLAT-PWR-LOW` 一节。
- 上电次序：`RkgVidVdpuGet` → "能否为 VDPU121 上电" → `RkgVidVdpuLowGet` → 上电表 → 重读快照做"能否访问 VDPU121"判定。判定要求公共段已上电，取低速段的写又要求公共段已上电，因此低速段只能放在判定之后；判定失败时只放公共段。判定之后的通路核对、软复位与分页见下面"上电链与下电链"一节。
- 下电次序：关闭分页 → 下电表 → `RkgVidVdpuLowPut` → `RkgVidVdpuPut`。本单元的时钟先关、父时钟后关，与上电相反；放低速段在公共段之前，`PD_VDPU` 在最后一个使用者放引用时才断电。

### 快照

VDPU121 的快照是 8 个 32 位寄存器（结构 `RKG_VID_V121_SNAP`）：PMU 的 `0x290`（PD_VDPU 的 repair 位）与 `0x120`（总线空闲），CRU 的 `CLKSEL_CON(98)`、`CLKSEL_CON(99)`、`GATE_CON(44)`、`GATE_CON(45)`、`SOFTRST_CON(44)` 与 `SOFTRST_CON(45)`。结构另立，不改 `RKG_VID_SNAP`（vdec0 的诊断出参布局保持不变）。读法与其余单元同一份 `RkgVidSnapRdTab`，寄存器表是 `RkgVidV121SnapRegs`（8 项），表的次序就是结构的声明次序。

- 解码段与 IOMMU 的读写用寄存器组 `RKG_VID_SP_VDPU121`（窗口内偏移）。解码段从 `+0x400` 起：中断 `0x4DC`、启动 `0x4E4`、软复位 `0x4E8`、码流地址 `0x500`；IOMMU 组在 `+0x800`，清缓存寄存器在 `+0xC10`。驱动不访问 `+0x000`～`+0x3FF` 的 VEPU2 编码段。

### 能否为 VDPU121 上电

`RkgVidV121CanPowerOn` 逐项判定，返回第一个不满足的项；任一项不满足时不写任何寄存器。调用前提：公共段已由 `RkgVidVdpuGet` 上电，低速段不取。本判定只看硬件，不读任何引用掩码——掩码是软件状态。

1. 快照有效。
2. `PD_VDPU` 已上电且撤出空闲：`0x290` bit9 为 1，且 `0x120` bit8 为 0。
3. `GATE_CON(44)` 的 bit0、2 为 0：`aclk_vdpu_root` 与 `hclk_vdpu_root` 已打开。
4. `CLKSEL_CON(98)` 的 `[8:7]` 与 `[10:9]` 都为 0：`aclk_vdpu_low_root` 选 `clk_400m_src`（396 MHz）、`hclk_vdpu_root` 选 `clk_200m_src`（198 MHz），都是公共段的表写的值。

### 能否访问 VDPU121

上电表完成、低速段取到之后，读写 VDPU121 窗口的任何寄存器之前重读快照，`RkgVidV121CanAccess` 逐项判定，返回第一个不满足的项。以下各项全部满足时才能访问：

1. 快照有效。
2. `GATE_CON(44)` 的 bit0、1、2、5、8、9 为 0（掩码 `0x0327`）：两个 VDPU 根时钟、低速段的两根与设备自己的两根都已打开。核整条父链，不只核设备自己的两个门控：父时钟还关着时读窗口会挂住总线。
3. `SOFTRST_CON(44)` 的 bit4～6、8、9 为 0（掩码 `0x0370`）：VDPU 总线的三根 BIU 复位线与本单元的两根都没有拉着。

- 判定不通过时不读，按失败处理并执行下电表。

### 上电

前提：公共段已上电、低速段已取到，"能否为 VDPU121 上电"判定通过。

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭本单元的两个门控 | `GATE_CON(44)` ← `0x03000300` | 读回 bit8、9 为 1 |
| 2 | 打开本单元的两个门控 | `GATE_CON(44)` ← `0x03000000` | 读回 bit8、9 为 0 |
| 3 | 撤销 `A_VPU`、`H_VPU` 的复位 | `SOFTRST_CON(44)` ← `0x03000000` | 读回 bit8、9 为 0 |

- 共 3 个子步（表 `RkgVidV121SeqUp`）。第 1 步先关后开：起点状态不确定时（例如上一次加载异常退出）先回到已知状态，关一个本来就关的门控没有副作用。
- 写使能只覆盖 bit8、9。bit0、2 属公共段、bit1、5 属低速段，本表不写；不写 PMU，不发空闲请求（设备树的 `vdpu` 节点带 `rockchip,skip-pmu-idle-request`，对 `PD_VDPU` 发空闲请求会停下 vdec0、vdec1 与 AV1）。
- 上电表不读窗口：读窗口之前必须先过"能否访问"判定。
- 上电表与下电表经 `RkgVidSeqCbCru` 执行：每一笔 `GATE_CON(44)`、`SOFTRST_CON(44)` 写之前写一行 D 并落盘（`video: v121-power-on step 1 cru 0x8b0 <= 0x03000300`），与写 PMU、写 vdec0 窗口的通用写前通知同一格式。通用回调 `RkgVidSeqCb` 仍只覆盖 PMU 与 vdec0，其它单元的 CRU 表不写这一行。

### 下电

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭本单元的两个门控 | `GATE_CON(44)` ← `0x03000300` | 读回 bit8、9 为 1 |

- 共 1 个子步（表 `RkgVidV121SeqDown`）。不写复位线、不写 PMU；关闭分页在表之前由链调用，低速段与公共段在表之后由链放。

### 上电链与下电链

开关是 `Parameters\VideoLegacy`（`REG_DWORD`）：没有这个值时按 1 处理（缺省开）；0 不上电；1 上电；2 是一次性的 1，读到之后先写回 0 并 `ZwFlushKey`，两步都成功才按 1 处理。读法与 `VideoEnable`、`VideoAv1`、`VideoDec1` 同一套（`vidUnitSwitchRead` 与纯函数 `RkgVidSwitchPlan`，值名、动作词与"何时上电"取自单元描述）。开关在 `RkgVidSwitchesRead` 读一次，取值 2 的写回与刷新在 vdec0 的链之前完成。

`RkgVidV121LifeUp` 与 `RkgVidV121LifeDown` 都在 `driver/video_v121_hw.c`，在 `PASSIVE_LEVEL`、持 `CtlLock`；上电链在 vdec0、AV1 与 vdec1 的链之后、编码的链之前执行，下电链在 vdec1 与 vdec0 的下电之前（上电的反序）。失败只关 VDPU121，启动设备与 D0 仍返回成功。上电链的前置条件不满足时整条不执行：资源表的视频中断少于 `RKG_VID_IRQ_RES_VDPU121` 路（旧的十二路表没有 VDPU121 的一对，认领与清除中断做不到）、窗口没有映射、状态为"失效"三项各写一行 `W`（同一原因只写第一次）；已在运行（重复的 D0）静默返回，不写日志（与 vdec1 相同）。

| 步 | 上电链 | 说明 |
|---|---|---|
| 1 | 取公共段的引用（`RkgVidVdpuGet`） | 掩码为 0 时公共段单独上电（`VideoEnable` 为 0 的独立路径）；vdec0 已占着时只置位、不产生写 |
| 2 | 重读快照，"能否为 VDPU121 上电"判定 | 不通过时放引用、写一行 `E`、结束；不取低速段 |
| 3 | 取低速段的引用（`RkgVidVdpuLowGet`） | 掩码由 0 变非 0 时执行低速段的上电表 |
| 4 | VDPU121 的上电表 | 判定拒绝与序列失败都在上电入口，回退切片已执行 |
| 5 | 重读快照，"能否访问 VDPU121"判定 | 不通过时不读也不写窗口，整条反序回退 |
| 6 | 通路核对表（读 `0x4DC`） | VDPU121 没有可读的产品号 |
| 7 | 软复位，等不到 `0x4E8` 归 0 时按 CRU 复位表 | 见[复位的设计](../reset/design.md)的 VDPU121 一节 |
| 8 | 设备级空页目录 → 已打开分页的一组先关闭 → 强制复位并打开一组分页 | 打开的第 6 子步写 `INT_MASK` ← 0；目录与 vdec0、编码核共用一张 |
| 9 | 写一行 `I` | 读一组的 `STATUS` 与空页目录的编码，只进日志，不判有效性 |
| 10 | 置"VDPU121 在运行"（经同步例程） | 之前一组 `INT_MASK` 为 0，这期间到来的中断没有认领者，靠屏蔽为 0 保证它不会到来 |
| 11 | 一组 `INT_MASK` ← 3（页错误与总线错两位） | 标志已置，中断到来时 ISR 一定认领 |

- 下电链的次序：一组 `INT_MASK` ← 0 → 清"VDPU121 在运行" → 关闭一组分页 → 下电表 → `RkgVidVdpuLowPut` → `RkgVidVdpuPut` → 计下电次数并写完成行（`video: v121 power-off chain done ...`）。先屏蔽再清标志的理由与 vdec0 相同（屏蔽之前的最后一路中断由标志为真的 ISR 认领并清源）；屏蔽写 0 失败时清标志推到关闭分页之后，关闭分页的第 3 步会再写一次 0。"VDPU121 在运行"为假时整条不执行、一笔寄存器都不写；窗口已经解除映射时只清标志并写一行 `W`。
- 收尾的两段：放低速段失败时掩码仍记在 VDPU121 名下、公共段的引用不放，写一行 `E` 并把单元标为失效；放公共段失败时引用位已清而 `PD_VDPU` 可能仍上着电，同样写一行 `E` 并标失效（公共段的下电表失败时放引用已标过）。两支都不计下电次数、不写完成行。
- 上电链的失败按已执行的步骤反序收尾：一组 `INT_MASK` ← 0（第 11 步失败过时）→ 清标志 → 关闭已打开的分页 → 下电表 → 放低速段 → 放公共段。放低速段在下电表之后，放公共段在最后；放低速段失败时公共段的引用保留（低速段的掩码仍持有），否则父时钟会在子门控还开着时被断掉。
- 上电表失败且回退也失败、以及关闭已打开的分页失败这两支电源状态不明：两段的引用都保留，只写一行 `E`；设备重新启动之前不再为 VDPU121 上电。
- 打开分页在第 8 步（打开分页的命令）或第 9 步（退出停顿）失败时分页可能已经打开、状态不明：先补关一次（与探测模式 2 的同一分支），补关成功按正常反序收尾；补关也失败时标失效、保留两段引用。
- 链写窗口的每一笔之前有一行 `D`，行文 `video: <序列名> vdp121 0x<偏移> <= 0x<写值>`，**没有 `step` 段**（由 `video_hw.c` 的 `vidSeqWr` 写）；写 CRU 的每一笔之前另有一行 `video: <序列名> step <n> cru 0x<偏移> <= 0x<写值>`（`RkgVidSeqCbCru` 的写前通知）。序列名是 `v121-power-on`、`v121-soft-reset`、`v121-cru-reset`、`v121-iommu-on`、`v121-iommu-off`、`v121-irq-mask-on`、`v121-irq-mask-off` 与 `v121-power-off`。`v121-guard` 是通路核对表，只读（`RDNEQ`），不产生任何 `<=` 行，只有失败行用这个名字。`v121-rollback` 只出现在 `RkgVidUnitPowerOn` 内部的回退切片里（那一趟的上下文标着上电）；上电链失败后的收尾调 `RkgVidUnitPowerOff`，它的下电表行是 `v121-power-off`。
- 一组 `INT_MASK` 的写与读回不走步骤表（`vidV121IrqMask`）：写一笔、读回整字比较；窗口的写同样产生 `video: <序列名> vdp121 0x81c <= 0x<写值>` 的 `D` 行，上电链末步（`v121-irq-mask-on`，写 3）、下电链首步与上电链失败收尾（`v121-irq-mask-off`，写 0）各有一次。失败行用 `v121-irq-mask-on` 或 `v121-irq-mask-off` 作序列名。

### 复位入口

`RkgVidV121Reset` 的次序与失败段见[复位的设计](../reset/design.md)的 VDPU121 一节：软复位 → 失败时 CRU 复位 → 通路核对 → 关闭已打开分页 → 强制复位并重新打开一组分页。失败把 VDPU121 标为"失效"；关闭分页失败的那一支分页状态不明，调用者不下电、不放两段引用。上电链不调用它：链在第 7、8 步内联执行同样的四张表（软复位与 CRU 复位、通路核对、关闭分页、打开分页），失败时走本链自己的反序收尾。调用者是引擎复位体与下电链的停单元；它不做"能否访问"判定，进入时"在运行"为真则先屏蔽、后清标志再复位，成功后置回标志（见复位的设计）。

### 读写通路的核对

VDPU121 没有可读的产品号（厂商的 `reg_id` 为 -1，Armbian 下读出的 hw_id 为 0），链与复位里"读 ID 核对"一步换成通路核对表 `RkgVidV121SeqRstGuard`：读一次 `0x4DC`，读数为全 1 时失败，说明单元不可访问——总线不应答或窗口没有映射。上电链、探测模式 2 与复位入口共用这一张表。

### 一组 IOMMU

VDPU121 的 IOMMU 在窗口内 `+0x800`，一组 `0x40` 字节。`RkgVidMmuBankV121` 给出 `Base = {0x800}`、寄存器组 `RKG_VID_SP_VDPU121`、`Groups = 1`、`ForceReset = 1`：节点没有 `rockchip,disable-mmu-reset`，打开分页之前发强制复位（命令 6）。打开、关闭与切换页目录的表由 `RkgVidMmuOnTable` 等按 Bank 生成，见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)。

### 失败与回退

| 失败位置 | 回退 |
|---|---|
| "能否为 VDPU121 上电"判定 | 不写任何寄存器 |
| 上电第 1～3 步 | 执行下电表（关门控一笔） |
| "能否访问 VDPU121"判定 | 执行下电表 |
| 下电任一步 | 不再继续，状态记为"失效" |

- 上电与下电的回退不做空闲握手：单元是刚上电的，没有访问者。回退也失败时返回"失效"，本次加载期间不再为 VDPU121 上电，直到设备重新启动。
- 每一次失败都写出单元、序列、步号、寄存器偏移、期望值与最后读数；日志行首 `video: v121 `（单元描述的 `Tag` 为 `"v121 "`）。

## rkjpegd（PD_VDPU 下的 JPEG 解码）

本节写 JPEG 解码单元 rkjpegd（窗口 `0xFDB90000` 长 `0x500`）的电源域与时钟：快照、两项判定、产品号判定、上电与下电两张步骤表、上电链与下电链、复位入口与一组 IOMMU 的 Bank。纯逻辑在 `driver/video_jpgd_calc.h`，与其余单元共用执行器 `RkgVidSeqRun`、步骤结构 `RKG_VID_SEQ_STEP`、判定结构 `RKG_VID_CHK` 与"同一原因只写第一次"的记法（`RkgVidChkLogAgain`）。寄存器的偏移、位与读数见 [platform.md](platform.md) 的 `aclk_jpeg_decoder`、`hclk_jpeg_decoder` 两行与 VDPU 的复位位一节。单元下标 `RKG_VID_UNIT_JPEGD`，快照进单元描述的联合 `RKG_VID_USNAP`（`driver/video.h`）。两张表的调用点是 rkjpegd 的上电链、下电链、复位入口与按需探测（[诊断](../diagnostics/reference.md)的单元 6）。

### 与公共段的先后

- rkjpegd 没有自己的电源域，在 `PD_VDPU` 下；`PD_VDPU` 与两个 VDPU 根时钟由公共段（`RkgVidVdpuGet`）上电。rkjpegd 不以 vdec0 在运行为前提。
- 本单元自己的四位是 `GATE_CON(44)` bit3 `aclk_jpeg_decoder_root`、bit7 `aclk_jpeg_decoder_pre`（链接门控，链接 `aclk_vdpu_root`）与 `GATE_CON(45)` bit2 `aclk_jpeg_decoder`、bit3 `hclk_jpeg_decoder`。这四位只服务 rkjpegd，不与其他单元共用，因此不另设引用计数，由上电表与下电表直接开关。公共段的 bit0、2 与选源 `CLKSEL_CON(99)` 不归本单元。
- 不拉 `SOFTRST_CON(44)` bit7 `A_JPEG_DECODER_BIU`：设备树没有用这一根，与 vdec0 不复位 BIU 同一规则；"能否访问"判定只核它为 0。
- 不写 PMU、不发空闲请求：`jpegd` 节点带 `rockchip,skip-pmu-idle-request`，对 `PD_VDPU` 发空闲请求会停下 vdec0、vdec1、AV1 与 VDPU121。

### 快照

rkjpegd 的快照是 8 个 32 位寄存器（结构 `RKG_VID_JPGD_SNAP`）：PMU 的 `0x290`、`0x120`，CRU 的 `CLKSEL_CON(98)`、`CLKSEL_CON(99)`、`GATE_CON(44)`、`GATE_CON(45)`、`SOFTRST_CON(44)` 与 `SOFTRST_CON(45)`。结构另立，不与 VDPU121 共用：两个单元的纯逻辑头互不包含，以后任一方加寄存器不影响另一方。读法与其余单元同一份 `RkgVidSnapRdTab`，寄存器表是 `RkgVidJpgdSnapRegs`（8 项），表的次序就是结构的声明次序。

- 单元寄存器 `0x000`～`0x0A4`（42 个）。驱动直接读写的是 `0x000`（产品号，只读）、`0x004`（启动、中断使能与状态同一个寄存器）、`0x008`（系统配置，只在软复位时置 bit17）与 `0x09C`（工作周期数，探测读一次）；`0x004`～`0x044` 的用户段经作业写表写入。读写用寄存器组 `RKG_VID_SP_JPEGD`。
- IOMMU 一组在 `+0x480`，落在设备树给 `jpegd` 节点的 `reg`（长 `0x400`）之外；设备树另有一个 `jpegd_mmu` 节点（`iommu-v2`，一组）。

### 能否为 rkjpegd 上电

`RkgVidJpgdCanPowerOn` 逐项判定，返回第一个不满足的项；任一项不满足时不写任何寄存器。调用前提：公共段已上电。本判定只看硬件，不读引用掩码。

1. 快照有效。
2. `PD_VDPU` 已上电且撤出空闲：`0x290` bit9 为 1，且 `0x120` bit8 为 0。
3. `GATE_CON(44)` 的 bit0、2 为 0：两个 VDPU 根时钟已打开。
4. `CLKSEL_CON(99)` 的 `[6:0]` 为 `0x01`：`aclk_jpeg_decoder_root` 选 GPLL、分频 ÷2 = 594 MHz。Windows 运行中、公共段没有写过时是 `0x60`（SPLL ÷1 = 702 MHz），超过设备树的 600 MHz；这一项在判定里核。

### 能否访问 rkjpegd

上电表完成之后，读写 rkjpegd 窗口的任何寄存器之前重读快照，`RkgVidJpgdCanAccess` 逐项判定，返回第一个不满足的项。以下各项全部满足时才能访问：

1. 快照有效。
2. `GATE_CON(44)` 的 bit0、2、3、7 为 0（掩码 `0x008D`）：两个 VDPU 根时钟与本单元的两个父时钟都已打开。
3. `GATE_CON(45)` 的 bit2、3 为 0（掩码 `0x000C`）：本单元的两个门控已打开。
4. `SOFTRST_CON(44)` 的 bit4～7 为 0（掩码 `0x00F0`）：VDPU 总线的三根 BIU 复位线没有拉着；bit7 是 `A_JPEG_DECODER_BIU`，只核不拉。
5. `SOFTRST_CON(45)` 的 bit2、3 为 0（掩码 `0x000C`）。

- 核整条父链，不只核设备自己的两个门控：父时钟还关着时读窗口会挂住总线。判定不通过时不读，按失败处理并执行下电表。

### 上电

前提：公共段已上电、"能否为 rkjpegd 上电"判定通过。

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭本单元的两个门控 | `GATE_CON(45)` ← `0x000C000C` | 读回 bit2、3 为 1 |
| 2 | 关闭两个父时钟 | `GATE_CON(44)` ← `0x00880088` | 读回 bit3、7 为 1 |
| 3 | 打开两个父时钟 | `GATE_CON(44)` ← `0x00880000` | 读回 bit3、7 为 0 |
| 4 | 打开本单元的两个门控 | `GATE_CON(45)` ← `0x000C0000` | 读回 bit2、3 为 0 |
| 5 | 撤销 `A_JPEG_DECODER`、`H_JPEG_DECODER` 的复位 | `SOFTRST_CON(45)` ← `0x000C0000` | 读回 bit2、3 为 0 |

- 共 5 个子步（表 `RkgVidJpgdSeqUp`）。先关后开：起点状态不确定时先回到已知状态，关一个本来就关的门控没有副作用。
- 两个门控寄存器各写两笔。打开时先 `GATE_CON(44)` 后 `GATE_CON(45)`：父时钟先于子时钟打开；先关的两笔与下电表同一次序，子时钟先关、父时钟后关。写使能只覆盖本单元的四位。
- 上电表不读窗口：读窗口之前必须先过"能否访问"判定。

### 下电

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭本单元的两个门控 | `GATE_CON(45)` ← `0x000C000C` | 读回 bit2、3 为 1 |
| 2 | 关闭两个父时钟 | `GATE_CON(44)` ← `0x00880088` | 读回 bit3、7 为 1 |

- 共 2 个子步（表 `RkgVidJpgdSeqDown`）。不写复位线、不写 PMU。本单元的时钟先关、父时钟后关，与上电相反；与时钟框架关时钟的次序相同，先关本时钟、再递归关父时钟 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/clk/clk.c:1122-1147]`。

### 产品号

`0x000` 的产品号 `[31:16]` 是 prod_num、`[7:0]` 是次版本号，RK3588 上是 `0xdb1f0005`（开发板实测，Armbian 下取证）。`RkgVidJpgdIdOk` 在 `(Id >> 16) == 0xDB1F` 且 `Id < 0xDB1F0006` 时收：厂商对产品号不小于 `0xdb1f0006` 的变体（VPU720、VPU730）另写一笔中断清除掩码，作业后软复位的条件也不同，本驱动不为它们上电。读到 `0xFFFFFFFF`（总线不应答）或 0（窗口没有映射）时自然拒收。读一次产品号同时核了读写通路与这条前提。

### 一组 IOMMU

rkjpegd 的 IOMMU 在窗口内 `+0x480`，一组 `0x40` 字节。`RkgVidMmuBankJpgd` 给出 `Base = {0x480}`、寄存器组 `RKG_VID_SP_JPEGD`、`Groups = 1`、`ForceReset = 1`：节点没有 `rockchip,disable-mmu-reset`，打开分页之前发强制复位（命令 6）。打开、关闭与切换页目录的表由 `RkgVidMmuOnTable` 等按 Bank 生成，见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)。

### 上电链与下电链

开关是 `Parameters\VideoJpeg`（`REG_DWORD`）：没有这个值时按 1 处理（缺省开）；0 不上电；1 上电；2 是一次性的 1，读到之后先写回 0 并 `ZwFlushKey`，两步都成功才按 1 处理。读法与 `VideoEnable`、`VideoLegacy` 同一套（`vidUnitSwitchRead` 与纯函数 `RkgVidSwitchPlan`）。开关在 `RkgVidSwitchesRead` 读一次，取值 2 的写回与刷新在 vdec0 的链之前完成。

`RkgVidJpgdLifeUp` 与 `RkgVidJpgdLifeDown` 都在 `driver/video_jpgd_hw.c`，在 `PASSIVE_LEVEL`、持 `CtlLock`。上电链排在最后：vdec0、AV1、vdec1、VDPU121 与编码的链之后；下电链排在最前：VDPU121、vdec1、vdec0 之前（上电的反序）。失败只关 rkjpegd，启动设备与 D0 仍返回成功。上电链的前置条件不满足时整条不执行：资源表的视频中断少于 `RKG_VID_IRQ_RES_JPEGD` 路（十六路，含它的一对；旧的十四路表没有）、窗口没有映射、状态为"失效"三项各写一行 `W`（同一原因只写第一次）；已在运行（重复的 D0）静默返回，不写日志。

| 步 | 上电链 | 说明 |
|---|---|---|
| 1 | 取公共段的引用（`RkgVidVdpuGet`） | 掩码为 0 时公共段单独上电（`VideoEnable` 为 0 的独立路径）；vdec0 已占着时只置位、不产生写 |
| 2 | 重读快照，"能否为 rkjpegd 上电"判定 | 不通过时放引用、写一行 `E`、结束 |
| 3 | rkjpegd 的上电表 | 判定拒绝与序列失败都在上电入口，回退切片已执行 |
| 4 | 重读快照，"能否访问 rkjpegd"判定 | 不通过时不读也不写窗口，整条反序回退 |
| 5 | 通路核对（读 `0x000` 的产品号） | 交给 `RkgVidJpgdIdOk`；第一笔读之前落盘 |
| 6 | 软复位，等不到 `0x004` 的 bit14 时按 CRU 复位表 | 见[复位的设计](../reset/design.md)的 rkjpegd 一节 |
| 7 | 设备级空页目录 → 已打开分页的一组先关闭 → 强制复位并打开一组分页 | 打开的第 6 子步写 `INT_MASK` ← 0；目录与其余单元共用一张 |
| 8 | 写一行 `I` | 读产品号、一组的 `STATUS` 与空页目录的编码，只进日志，不判有效性 |
| 9 | 置"rkjpegd 在运行"（经同步例程） | 之前一组 `INT_MASK` 为 0，这期间到来的中断没有认领者，靠屏蔽为 0 保证它不会到来 |
| 10 | 一组 `INT_MASK` ← 3（页错误与总线错两位） | 标志已置，中断到来时 ISR 一定认领 |

- 下电链的次序：一组 `INT_MASK` ← 0 → 清"rkjpegd 在运行" → 停单元（`RkgVidEngPowerDownStop`：清本引擎的队列，清掉了已启动的队首或本引擎还有扣留时先复位单元，复位失败时不关闭分页、不下电、不放公共段）→ 关闭一组分页 → 还本引擎的扣留（`RkgVidShadReleaseHeldEng`）→ 下电表 → `RkgVidVdpuPut` → 计下电次数并写完成行（`video: jpgd power-off chain done ...`）。rkjpegd 不持低速段，收尾只有放公共段这一步。放引用失败时写一行 `E` 并把单元标为失效（公共段的下电表失败时放引用已标过），完成行与 `chains down` 不写。先屏蔽再清标志的理由与 vdec0 相同；先停单元再关闭分页、关闭分页之后才还扣留，与 vdec1、VDPU121 的下电链同一规则；屏蔽写 0 失败时清标志推到关闭分页之后，关闭分页的第 3 步会再写一次 0。"rkjpegd 在运行"为假时整条不执行、一笔寄存器都不写；窗口已经解除映射时只清标志并写一行 `W`。
- 上电链的失败按已执行的步骤反序收尾：一组 `INT_MASK` ← 0（第 10 步失败过时）→ 清标志 → 关闭已打开的分页 → 下电表 → 放公共段。
- 上电表失败且回退也失败、以及关闭已打开的分页失败这两支电源状态不明：公共段的引用保留，只写一行 `E`；设备重新启动之前不再为 rkjpegd 上电。
- 打开分页在第 8 步（打开分页的命令）或第 9 步（退出停顿）失败时分页可能已经打开、状态不明：先补关一次（与探测模式 2 的同一分支），补关成功按正常反序收尾；补关也失败时标失效、保留公共段的引用。
- 链写窗口的每一笔之前有一行 `D`，行文 `video: <序列名> jpegd 0x<偏移> <= 0x<写值>`；写 CRU 的每一笔之前另有一行 `video: <序列名> step <n> cru 0x<偏移> <= 0x<写值>`（`RkgVidSeqCbCru` 的写前通知）。序列名是 `jpgd-power-on`、`jpgd-soft-reset`、`jpgd-cru-reset`、`jpgd-iommu-on`、`jpgd-iommu-off`、`jpgd-irq-mask-on`、`jpgd-irq-mask-off` 与 `jpgd-power-off`。`jpgd-rollback` 只出现在 `RkgVidUnitPowerOn` 内部的回退切片里。
- 一组 `INT_MASK` 的写与读回不走步骤表（`vidJpgdIrqMask`）：写一笔、读回整字比较；上电链末步、下电链首步与上电链失败收尾各有一次。
- 引擎描述的窗口回调 `RkgVidJpgdWindow`（`driver/video_jpgd_hw.c`）在"rkjpegd 在运行"为假、`HaveJpegd` 为 0 或窗口没有映射时回 `NULL`，与 VDPU121、VEPU121、RGA3、IEP2 的窗口回调同一做法：启动作业的第一道判定读它，回 `NULL` 时一笔寄存器都不写，不访问可能已经断电的窗口。探测与两条链的窗口访问走各自的前提判定，不经这里。

### 复位入口

`RkgVidJpgdReset` 的次序与失败段见[复位的设计](../reset/design.md)的 rkjpegd 一节：软复位 → 失败时 CRU 复位 → 通路核对（产品号）→ 关闭已打开分页 → 强制复位并重新打开一组分页。失败把 rkjpegd 标为"失效"；关闭分页失败的那一支分页状态不明，调用者不下电、不放公共段的引用。上电链不调用它：链在第 6、7 步内联执行同样的表。调用者是引擎复位体，运行在 `PASSIVE_LEVEL`（强制复位的长轮询要用 `KeDelayExecutionThread`）；它不做"能否访问"判定，进入时"在运行"为真则先屏蔽、后清标志再复位，成功后置回标志（见复位的设计）。

### 读写通路的核对

`0x000` 的产品号同时核了读写通路与"本驱动支持的硬件版本"这条前提：读到 `0xFFFFFFFF`（总线不应答）或 0（窗口没有映射）时拒收。上电链、复位入口与探测模式 2 共用同一个函数（`vidJpgdPathCheck`），拒收时写一行 `video: <对象> refused: item 1 jpegd 0x000 = 0x<读数>`。

### 失败与回退

| 失败位置 | 回退 |
|---|---|
| "能否为 rkjpegd 上电"判定 | 不写任何寄存器 |
| 上电任一步 | 执行下电表（两笔关门控） |
| "能否访问 rkjpegd"判定 | 执行下电表 |
| 下电任一步 | 不再继续，状态记为"失效" |

- 上电与下电的回退不做空闲握手：单元是刚上电的，没有访问者。回退也失败时返回"失效"，本次加载期间不再为 rkjpegd 上电，直到设备重新启动。
- 每一次失败都写出单元、序列、步号、寄存器偏移、期望值与最后读数；日志行首 `video: jpgd `（单元描述的 `Tag` 为 `"jpgd "`）。

## VEPU121（PD_VDPU 下的 JPEG 编码四核）

本节写 JPEG 编码单元 VEPU121 四个核（窗口 `0xFDBA0000` 长 `0x10000`，核 n 的寄存器组在 `+n×0x4000`）的电源域与时钟：按核号的常量表、快照、两项判定、每核的上电与下电两张步骤表、读写通路的核对表与每核一组 IOMMU 的 Bank。纯逻辑在 `driver/video_jpege_calc.h`，与其余单元共用执行器 `RkgVidSeqRun`、步骤结构 `RKG_VID_SEQ_STEP`、判定结构 `RKG_VID_CHK` 与"同一原因只写第一次"的记法（`RkgVidChkLogAgain`）。寄存器位与读数见 [platform.md](platform.md) 的 `aclk_jpeg_encoder0`～`3`、`hclk_jpeg_encoder0`～`3` 两行与 VDPU 的复位位一节。四个核是四个电源单元（`RKG_VID_UNIT_JPEGE0`～`3`），单元描述与硬件入口在 `driver/video_jpege_hw.c`，快照进 `RKG_VID_USNAP`（`driver/video.h`）的 `Jpe`。

### 与公共段、低速段、VDPU121、rkjpegd 的先后

- 四个核没有自己的电源域，在 `PD_VDPU` 下；`PD_VDPU` 与两个 VDPU 根时钟由公共段（`RkgVidVdpuGet`）上电。
- 四个 `aclk_jpeg_encoder0`～`3` 的父时钟是 `aclk_vdpu_low_pre`（低速段的第二个门控，`GATE_CON(44)` bit5），四个 `hclk_jpeg_encoder0`～`3` 的父时钟是 `hclk_vdpu_root`（公共段 bit2）。低速段（`GATE_CON(44)` bit1、5）由 `RkgVidVdpuLowGet` / `RkgVidVdpuLowPut` 按单元位掩码开关，四核各占一位，与 VDPU121、IEP2 共用，因此任何一核的上下电表都不写这两位。
- 每核的上电次序：公共段 → "能否为核 n 上电" → 取低速段 → 本核上电表 → "能否访问核 n" → 通路核对与分页。下电次序相反：关闭分页 → 本核下电表 → 放低速段 → 放公共段。判定失败时只放公共段。
- 四核的位与 VDPU121、rkjpegd 不相交：核 0～2 在 `GATE_CON(44)` 的 bit10～15 与 `SOFTRST_CON(44)` 的 bit10～15，核 3 在 `GATE_CON(45)`、`SOFTRST_CON(45)` 的 bit0、1。rkjpegd 占 `GATE_CON(44)` bit3、7 与 `GATE_CON(45)` bit2、3。
- 不写 PMU、不发空闲请求：四个编码核的节点都带 `rockchip,skip-pmu-idle-request`，对 `PD_VDPU` 发空闲请求会停下 vdec0、vdec1、AV1、VDPU121 与 rkjpegd。

### 按核号的表

四核的差别全部放进一张常量表 `RkgVidJpeCore`（4 项）：寄存器组 `RKG_VID_SP_JPEGE0`～`3`、本核门控与复位寄存器的偏移与掩码、"能否访问"要核的整条父链掩码、两路中断索引（核 n 为 `16 + 2n` 与 `17 + 2n`）、日志单元名 `jpe0 `～`jpe3 `、四张步骤表与一组 IOMMU 的 Bank。四张步骤表由同一个宏按核生成，执行函数按核号取表项，代码不按核号分支。

### 快照

四个核共用一份快照，8 个字（结构 `RKG_VID_JPE_SNAP`）：`Valid` 与 PMU 的 `0x290`（PD_VDPU 的 repair 位）、`0x120`（总线空闲），CRU 的 `CLKSEL_CON(98)`、`GATE_CON(44)`、`GATE_CON(45)`、`SOFTRST_CON(44)` 与 `SOFTRST_CON(45)`。五个 CRU 寄存器与两个 PMU 位对四核相同，按核不同的只是判定的掩码；结构另立，不复用 VDPU121 或 rkjpegd 的。读法与其余单元同一份 `RkgVidSnapRdTab`，寄存器表是 `RkgVidJpeSnapRegs`（7 项），表的次序就是结构的声明次序。

- 核 n 的读写用寄存器组 `RKG_VID_SP_JPEGE0 + n`（窗口内偏移）。驱动直接读写的是 `0x0D4`（码流长度，完成后读）、`0x19C`（启动与格式）、`0x1A0`（MB_CTRL，完成后读）、`0x1B4`（中断与状态）与 `0xC10`（清缓存），IOMMU 一组在 `+0x800`；其余 184 个寄存器由作业写表写入。
- `0xC10` 的含义没有查到：只在探测里读一次，读前落盘；作业里的清缓存笔归引擎。

### 能否为核 n 上电

`RkgVidJpeCanPowerOn` 逐项判定，返回第一个不满足的项；任一项不满足时不写任何寄存器。四核用同一组条件，与 VDPU121 相同。调用前提：公共段已上电，低速段不取。本判定只看硬件，不读任何引用掩码。

1. 快照有效。
2. `PD_VDPU` 已上电且撤出空闲：`0x290` bit9 为 1，且 `0x120` bit8 为 0。
3. `GATE_CON(44)` 的 bit0、2 为 0：`aclk_vdpu_root` 与 `hclk_vdpu_root` 已打开。
4. `CLKSEL_CON(98)` 的 `[8:7]` 与 `[10:9]` 都为 0：`aclk_vdpu_low_root` 选 `clk_400m_src`（396 MHz）、`hclk_vdpu_root` 选 `clk_200m_src`（198 MHz），都是公共段的表写的值。

### 能否访问核 n

上电表完成、低速段取到之后，读写核 n 窗口的任何寄存器之前重读快照做本判定，`RkgVidJpeCanAccess` 逐项判定，返回第一个不满足的项。核整条父链的位，不只核本机的两个门控。各核的掩码：

| 核 | `GATE_CON(44)` | `GATE_CON(45)` | `SOFTRST_CON(44)` | `SOFTRST_CON(45)` |
|---|---|---|---|---|
| 核 0 | `0x0C27` | 0 | `0x0C70` | 0 |
| 核 1 | `0x3027` | 0 | `0x3070` | 0 |
| 核 2 | `0xC027` | 0 | `0xC070` | 0 |
| 核 3 | `0x0027` | `0x0003` | `0x0070` | `0x0003` |

1. 快照有效。
2. `GATE_CON(44)` 与上表的掩码为 0：公共段的 bit0、2、低速段的 bit1、5 与本核在 bit10～15 的两位都已打开。
3. `GATE_CON(45)` 与本核的掩码为 0（只核 3 有 bit0、1）。
4. `SOFTRST_CON(44)` 与掩码为 0：VDPU 总线的三根 BIU 复位线（bit4～6）与核 0～2 的两根都没有拉着。
5. `SOFTRST_CON(45)` 与本核的掩码为 0（只核 3 有 bit0、1）。

- 判定不通过时不读，按失败处理并执行本核的下电表。四核的掩码两两不相交，也不与公共段 `0x0005`、低速段 `0x0022`、VDPU121 `0x0300`、rkjpegd `0x0088`、`0x000C` 相交。

### 上电

前提：公共段已上电、低速段已取到，"能否为核 n 上电"判定通过。每核 3 个子步，先关后开：起点状态不确定时（例如上一次加载异常退出）先回到已知状态，关一个本来就关的门控没有副作用。

| 核 | 步 1 关闭本核的门控 | 步 2 打开本核的门控 | 步 3 撤销本核的复位线 |
|---|---|---|---|
| 核 0 | `GATE_CON(44)` ← `0x0C000C00` | `GATE_CON(44)` ← `0x0C000000` | `SOFTRST_CON(44)` ← `0x0C000000` |
| 核 1 | `GATE_CON(44)` ← `0x30003000` | `GATE_CON(44)` ← `0x30000000` | `SOFTRST_CON(44)` ← `0x30000000` |
| 核 2 | `GATE_CON(44)` ← `0xC000C000` | `GATE_CON(44)` ← `0xC0000000` | `SOFTRST_CON(44)` ← `0xC0000000` |
| 核 3 | `GATE_CON(45)` ← `0x00030003` | `GATE_CON(45)` ← `0x00030000` | `SOFTRST_CON(45)` ← `0x00030000` |

- 每步都读回本核的两位：步 1、步 2 的期望为 1、0，步 3 的期望为 0。写使能只覆盖本核的两位，整字直写，不读改写；不写公共段、低速段与 PMU。
- 上电表不读窗口：读窗口之前必须先过"能否访问"判定。
- 四张表经 `RkgVidSeqCbCru` 执行：每一笔 CRU 写之前写一行 `D` 并落盘（`video: <序列名> step <n> cru 0x<偏移> <= 0x<写值>`）。

### 下电

每核 1 个子步：关闭本核的两个门控，写值与上电表第 1 步相同，读回这两位为 1。不写复位线、不写 PMU；关闭分页在表之前由链调用，低速段与公共段在表之后由链放。

### 读写通路的核对

VEPU2 没有可读的产品号，链与复位里"读 ID 核对"一步换成通路核对表 `RkgVidJpe0SeqGuard`～`3`（`RkgVidJpeSeqGuard` 按核取表）：读一次 `0x1B4`，读数为全 1 时失败，说明单元不可访问——总线不应答或窗口没有映射。上电链、探测模式 2 与复位入口共用这一张表。

### 失败与回退

| 失败位置 | 回退 |
|---|---|
| "能否为核 n 上电"判定 | 不写任何寄存器 |
| 上电第 1～3 步 | 执行本核的下电表（关门控一笔） |
| "能否访问核 n"判定 | 执行本核的下电表 |
| 下电任一步 | 不再继续，状态记为"失效" |

- 上电与下电的回退不做空闲握手：单元是刚上电的，没有访问者。回退也失败时返回"失效"，本次加载期间不再为这一核上电，直到设备重新启动；其余三核不受影响。
- 每一次失败都写出单元、序列、步号、寄存器偏移、期望值与最后读数；日志行首 `video: jpe<n> `（单元描述的 `Tag` 为 `"jpe0 "`～`"jpe3 "`）。上电这一趟里执行到的下电表改称 `jpe<n>-rollback`。
- 探测（单元 7）的收尾不论成败都按同一张计划 `RkgVidJpeReclaimPlan`（`driver/video_jpege_calc.h`）执行：已上电而还没有下电的核按核 3～0 执行下电表，再放低速段，最后放公共段，与成功路径的下电同一次序；任一动作失败都接着执行后面的动作。探测里一个核失败之后才标为失效，它的下电表照样执行（探测的下电入口不按"失效"拒绝；探测入口已经拒绝选中核里有失效的请求）。日志与出参见[诊断的参考](../diagnostics/reference.md)的单元 7 一节。

### 开关与上电链、下电链

开关是 `Parameters\VideoJpege`（`REG_DWORD`）：没有这个值时按 1 处理（缺省开）；0 不上电；1 上电；2 是一次性的 1，读到之后先写回 0 并 `ZwFlushKey`，两步都成功才按 1 处理。读法与 `VideoEnable`、`VideoAv1`、`VideoLegacy` 同一套（`vidUnitSwitchRead` 与纯函数 `RkgVidSwitchPlan`），由核 0 的单元读一次（`RKG_VID_UNIT_JPEGE0`，四个描述共用同一个开关名）。取值 2 的写回与刷新在 vdec0 的链之前完成。开关为 0 时不读 `Parameters\VideoJpegeCores`，也不写任何 `video: jpe` 开头的行。

`Parameters\VideoJpegeCores` 在每次 `RkgVidSwitchesRead` 读一次（换算纯函数 `RkgVidJpegeCoresPlan`，与探测读同一份），选中的核按核 0～3 依次上电。每核的上电链是 `vidJpeCoreChainUp`（单元描述的 `ChainUp` 按核指向 `vidJpe0ChainUp`～`vidJpe3ChainUp`），下电链是 `vidJpeCoreChainDown`（单元描述的 `ChainDown` 按核指向 `vidJpe0ChainDown`～`vidJpe3ChainDown`），整设备下电的入口是 `RkgVidJpegeLifeDown`（按核 3～0 依次调下电链）；都在 `driver/video_jpege_hw.c`，在 `PASSIVE_LEVEL`、持 `CtlLock`。上电链排在 vdec0、AV1、vdec1、VDPU121、编码与 rkjpegd 的链之后（RGA3 两核与 IEP2 之前）；下电链由 `RkgVidLifeDown` 调用，核 3～0 依次（上电的反序），在 rkjpegd、VDPU121、vdec1 与 vdec0 之前（IEP2 与 RGA3 两核之后）。失败只关本核，启动设备与 D0 仍返回成功。

上电链的前置条件按核各判：资源表的视频中断少于 `RKG_VID_IRQ_RES_JPEGE` 路（二十四路，含四核与各自 IOMMU 的八路）、窗口没有映射、状态为"失效"三项各写一行 `W`（同一原因只写第一次）；已在运行（重复的 D0）静默返回，不写日志。路数不足的四核共用一个计数，原因行只在第一次写。

| 步 | 上电链 | 说明 |
|---|---|---|
| 1 | 取公共段的引用（`RkgVidVdpuGet`，单元是本核） | 掩码为 0 时公共段单独上电（`VideoEnable` 为 0 的独立路径）；vdec0 已占着时只置位、不产生写 |
| 2 | 重读快照，"能否为核 n 上电"判定 | 不通过时放引用、写一行 `E`、结束 |
| 3 | 取低速段（`RkgVidVdpuLowGet`，本核占掩码一位） | 掩码由 0 变非 0 时打开 `GATE_CON(44)` 的 bit1、5 |
| 4 | 本核的上电表 | 判定拒绝与序列失败都在上电入口，回退切片已执行 |
| 5 | 重读快照，"能否访问核 n"判定 | 不通过时不读也不写窗口，整条反序回退 |
| 6 | 通路核对表（读 `0x1B4`） | 第一笔读本核窗口的寄存器，读之前落盘 |
| 7 | `0x1B4` ← `0x00000200` | 厂商 `vepu_reset` 的最后一笔；上电之后中断状态停在已知值 |
| 8 | 设备级空页目录 → 已打开分页的一组先关闭 → 强制复位并打开一组分页 | 打开的第 6 子步写 `INT_MASK` ← 0；目录与其余单元共用一张 |
| 9 | 写一行 `I` | `video: jpe<n> power-on chain done: group 0 status 0x… dte 0x… int 0x… (chains up …, down …)`，读数只进日志 |
| 10 | 置"核 n 在运行"（经同步例程） | 之前一组 `INT_MASK` 为 0，这期间到来的中断没有认领者，靠屏蔽为 0 保证它不会到来 |
| 11 | 一组 `INT_MASK` ← 3（页错误与总线错两位） | 标志已置，中断到来时 ISR 一定认领 |

- 下电链的次序：一组 `INT_MASK` ← 0 → 清"核 n 在运行" → 停单元（`RkgVidEngPowerDownStop`：清本核引擎的队列，清掉了已启动的队首或本核引擎还有扣留时先复位本核，复位失败时不关闭分页、不下电、不放两段）→ 关闭一组分页 → 还本核引擎的扣留（`RkgVidShadReleaseHeldEng`）→ 本核下电表 → `RkgVidVdpuLowPut` → `RkgVidVdpuPut` → 计下电次数并写一行 `I`：`video: jpe<n> power-off chain done (chains up …, down …; irq isr … dpc …; 0x1b4 words …)`。先屏蔽再清标志的理由与 vdec0 相同；先停单元再关闭分页、关闭分页之后才还扣留，与 VDPU121、rkjpegd 的下电链同一规则；屏蔽写 0 失败时清标志推到关闭分页之后，关闭分页的第 3 步会再写一次 0。"核 n 在运行"为假时整条不执行、一笔寄存器都不写；窗口已经解除映射时只清标志并写一行 `W`。
- 收尾的两段：放低速段失败时掩码仍记在本核名下、公共段的引用不放，写一行 `E` 并把本核标为失效；放公共段失败时引用位已清而 `PD_VDPU` 可能仍上着电，同样写一行 `E` 并标失效（公共段的下电表失败时放引用已标过）。两支都不计下电次数、不写完成行。
- 上电链的失败按已执行的步骤反序收尾：一组 `INT_MASK` ← 0（第 11 步失败过时）→ 清标志 → 关闭已打开的分页 → 下电表 → 放低速段 → 放公共段；收尾前写一行 `E`，写出阶段号、`NTSTATUS` 与要关的四个部分。
- 上电表失败且回退也失败（第 5 段，上电入口已把核标为失效）、关闭已打开的分页失败（第 9 段，标失效）这两支同样收尾：执行本核的下电表（第 9 段）、放低速段、放公共段。失效只决定这一核以后能否再上电，不让 `PD_VDPU` 留在上电状态：`PD_VDPU` 留着电时，此后取公共段的单元在掩码为 0 时都被"能否上电"第 3 项拒绝（`0x14C` 的 bit10 为 0），重启 GPU 设备也不能恢复。
- 收尾里某一步失败也接着执行后面的步骤：下电表失败时写行并标失效，仍放两段；低速段放不掉时掩码不变，仍放公共段——公共段的下电表关闭 `GATE_CON(44)` 的全部门控（含低速段两位）并给 `PD_VDPU` 断电。唯一停下的一支：屏蔽写回 0 失败、关闭分页也失败，"核 n 在运行"仍为真，ISR 还会读本核的窗口，不下电、不放两段，写一行 `E`。
- 打开分页在第 8 步（打开分页的命令）或第 9 步（退出停顿）失败时分页可能已经打开、状态不明：先补关一次（与探测模式 2 的同一分支；分页没开时关闭表不写命令、按已关闭返回），补关成功按正常反序收尾；补关也失败时标失效，同样下电并放两段。
- 链写窗口的每一笔之前有一行 `D`，行文 `video: <序列名> jpe<n> 0x<偏移> <= 0x<写值>`；写 CRU 的每一笔之前另有一行 `video: <序列名> step <n> cru 0x<偏移> <= 0x<写值>`（`RkgVidSeqCbCru` 的写前通知，上下文的序列名按核分）。序列名是 `jpe<n>-power-on`、`jpe<n>-power-off`、`jpe<n>-guard`、`jpe<n>-reset`、`jpe<n>-irq-mask-on`、`jpe<n>-irq-mask-off` 与 `jpege-iommu-on`/`jpege-iommu-off`；`jpe<n>-rollback` 只出现在上电入口内部的回退切片里。
- 运行时电源触发的链从每个组件的第 2 次切换起静默（不写 `D` 行、不落盘）：`RkgVidSeqCtxInit` 读 `RkgVidSeqQuiet`，链里直接写的 `D` 行与落盘用同一判据。

### 运行时电源的两项链入口

四个单元描述的 `ChainUp`、`ChainDown` 指向本核的上电链与下电链。上电完成 = 本核"在运行"为真；下电完成 = 它不在运行且本核没有标为失效。签名与 `Quiet` 规则同其余单元（`RkgVidUnitDesc` 的两项与 `RkgVidSeqQuiet`）。本包没有节点：组件表里还没有 VEPU121 的四个组件，这两项在报出节点之后才会被调用；`RkgVidLifeDown` 与运行时的节点上电已经调它们，`VideoRtpm` 为 0 时每一步、每一笔寄存器写与 `VideoJpege` 为 1 时的链相同。


## RGA3（PD_RGA30 与 PD_RGA31 两核）

本节写 RGA3 两个核（窗口 `0xFDB60000`、`0xFDB70000`，各 `0x1000`，IOMMU 一组在窗口 `+0xF00`）的电源域与时钟：按核号的常量表、快照、每核两项判定、五张上下电步骤表与回退、两张 CRU 复位表、每核一组 IOMMU 的 Bank 与中断开关表。纯逻辑在 `driver/video_rga3_calc.h`，与其余单元共用执行器 `RkgVidSeqRun`、步骤结构 `RKG_VID_SEQ_STEP`、判定结构 `RKG_VID_CHK` 与"同一原因只写第一次"的记法（`RkgVidChkLogAgain`）。单元描述与硬件入口在 `driver/video_rga3_hw.c`。两核是同一个节点的两个引擎（`"RGA3"`），各有自己的电源单元（`RKG_VID_UNIT_RGA3_0`、`_1`）与链，快照进 `RKG_VID_USNAP`（`driver/video.h`）的 `Rga3`。寄存器位与读数见 [platform.md](platform.md) 的 RGA3 的时钟、RGA3 的复位位与 RGA3 的读数三节。

### 与公共段的先后

- 核 0 在 `PD_RGA30` 下，`PD_RGA30` 的父域是 `PD_VDPU`。核 0 的链先取公共段（`RkgVidVdpuGet`），再做"能否为核 0 上电"的判定，上电表完成之后才读写窗口；下电时先执行本核的下电表给 `PD_RGA30` 断电，再放公共段。核 0 的 `hclk_rga3_0`、`aclk_rga3_0` 挂公共段的两个 VDPU 根时钟，`clk_rga3_0_core` 由本核的选源寄存器给定，因此核 0 不用低速段。
- 核 1 是顶层域 `PD_RGA31`，与 `PD_VDPU` 无关：不取公共段，不写 `GATE_CON(44)`、`(45)`。只选核 1 时 `PD_VDPU` 始终不上电。
- 两核的位与其余单元不相交：核 0 在 `GATE_CON(45)`、`SOFTRST_CON(45)` 的 bit10～12（公共段 `0x01BF`、VEPU121 核 3 的 bit0、1、rkjpegd 的 bit2、3、IEP2 的 bit4～6、RGA2 的 bit7～9 都不含这三位）；核 1 在 `GATE_CON(76)`、`SOFTRST_CON(76)` 的位，别的单元不写这两个寄存器。
- 上电排在现有各单元的链之后、核 0 与核 1 依次；下电排在 `RkgVidLifeDown` 的最前、核 1 与核 0 依次。一个核失败不影响另一核与别的单元。

### 按核号的表

两核的差别全部放进一张常量表 `RkgVidRga3Core`（2 项）：寄存器组 `RKG_VID_SP_RGA3_0`、`_1`、本核的门控与复位寄存器和三组掩码、选源寄存器与写值及读回核对、电源域的两个寄存器与位及写值、握手位与写值（核 0 没有）、中断索引（24、25）、日志单元名 `rga0 `、`rga1 `、回退切片的设计步号、五张上下电表与两张中断开关表、两项判定的函数、一组 IOMMU 的 Bank。链、探测与复位入口按表取，代码不按核号分支。

| 项 | 核 0 | 核 1 |
|---|---|---|
| 寄存器组 | `RKG_VID_SP_RGA3_0` | `RKG_VID_SP_RGA3_1` |
| 门控 | `GATE_CON(45)` `0x8B4`，掩码 `0x1C00`（bit10、11 切换期间，bit12 core） | `GATE_CON(76)` `0x930`，掩码 `0x0073`（bit0、1 root，bit4、5 hclk/aclk，bit6 core） |
| 复位 | `SOFTRST_CON(45)` `0xAB4`，掩码 `0x1C00`（bit10、11、12） | `SOFTRST_CON(76)` `0xB30`，掩码 `0x0070`（bit4、5、6） |
| 选源 | `CLKSEL_CON(100)` `0x490` ← `0xFF000100` | `CLKSEL_CON(174)` `0x5B8` ← `0xFFFF0201` |
| 电源域 | `PD_RGA30`：`0x14C` bit11、repair bit10、内存 bit19 | `PD_RGA31`：`0x150` bit0、repair bit15、内存 bit24、空闲 bit12 |
| 中断索引 | 24 | 25 |

### 快照

两核共用一份快照，21 个寄存器（结构 `RKG_VID_RGA3_SNAP`）：`Valid`、PMU 的 `0x10C`、`0x118`、`0x120`、`0x14C`、`0x150`、`0x1F0`、`0x1F8`、`0x290`，CRU 的 `CLKSEL_CON(98)`、`(100)`、`(174)`、`GATE_CON(44)`、`(45)`、`(76)`、`SOFTRST_CON(44)`、`(45)`、`(76)` 与四个 GPLL 寄存器。结构另立，不复用 VDPU121、rkjpegd 或 VEPU121 的。读法与其余单元同一份 `RkgVidSnapRdTab`，寄存器表是 `RkgVidRga3SnapRegs`（21 项），表的次序就是结构的声明次序。两核的判定都用这一份，按核不同的只是掩码与判定的函数。

### `PD_RGA31` 的状态

`RkgVidRga3Pd31State` 按三个读数区分三种状态：`0x150` bit0 为 1 且 `0x290` bit15 为 0 时已断电；`0x150` bit0 为 0 且 `0x290` bit15 为 1 且 `0x120` bit12 为 0 时已上电；其余是过渡中。Windows 开机时固件把 `PD_RGA31` 留在上电状态（`0x150` = 0、`0x290` bit15 为 1、`0x120` bit12 为 0），Linux 空闲时它是断电的（`0x150` bit0 为 1、`0x290` bit15 为 0）。

### 能否为核 n 上电

两项判定分别在 `RkgVidRga3CanPowerOn0` 与 `RkgVidRga3CanPowerOn1`，按核号的表存函数指针，链与探测按表取。返回 1 = 全部满足，0 = `RKG_VID_CHK` 填第一个不满足的项。判定只看硬件，不读引用掩码。

能否为核 0 上电（调用前提：公共段已由 `RkgVidVdpuGet` 上电）：1. 快照有效；2. `PD_VDPU` 已上电且撤出空闲（`0x290` bit9 为 1、`0x120` bit8 为 0）；3. `GATE_CON(44)` 的 bit0、2 为 0，`CLKSEL_CON(98)` 的 `[6:0]` = `0x01`（公共段的表写的值；本判定只看 `[6:0]`，`[8:7]`、`[10:9]` 由公共段上电表的读回核对）；4. `PD_RGA30` 已断电（`0x14C` bit11 为 1、`0x290` bit10 为 0）；5. GPLL 可用（PLL 模式、k 为 0、1188 MHz）。

能否为核 1 上电：1. 快照有效；2. `PD_RGA31` 为断电或上电（过渡中拒绝；三个读数在快照里）；3. GPLL 可用。返回值同时给出选哪张上电表：断电走完整表，上电（固件留着）走"固件已上电"表。

### 能否访问核 n

上电表完成之后、读写核 n 窗口的任何寄存器之前重读快照做本判定，不通过时不读。核整条父链的位，不只核本机的门控。

核 0（`RkgVidRga3CanAccess0`）：1. `0x290` bit9 为 1（`PD_VDPU` 已上电）；2. `0x290` bit10 为 1（`PD_RGA30` 已上电）；3. `0x120` bit8 为 0；4. `GATE_CON(44)` 的 bit0、2 为 0；5. `GATE_CON(45)` 的 bit10～12 为 0；6. `SOFTRST_CON(44)` 的 bit4、6 为 0（两根 VDPU 的 BIU 复位线）；7. `SOFTRST_CON(45)` 的 bit10～12 为 0。

核 1（`RkgVidRga3CanAccess1`）：1. `0x290` bit15 为 1；2. `0x120` bit12 为 0；3. `GATE_CON(76)` 的 bit0、1、4、5、6 为 0；4. `SOFTRST_CON(76)` 的 bit2～6 为 0（含 BIU 的两根，本驱动不拉它们，只核为 0）。

### 上电

前提：核 0 的公共段已取到、"能否为核 0 上电"判定通过；核 1 的"能否为核 1 上电"判定通过。上电表先关后开、选源在门控关闭时写。每笔 CRU 写读回核对；写使能只覆盖本核的位，整字直写。

核 0（14 个子步，设计步号 1～10）：

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭本核三个门控 | `GATE_CON(45)` ← `0x1C001C00` | 读回 bit10～12 为 1 |
| 2 | 写选源与分频 | `CLKSEL_CON(100)` ← `0xFF000100` | 读回 `[15:8]` = `0x01` |
| 3 | 打开切换期间的两个时钟 | `GATE_CON(45)` ← `0x0C000000` | 读回 bit10、11 为 0 |
| 4 | 记录内存状态 | 读 `0x1F8` bit19 | 0 = 内存仍上电，执行第 6 步 |
| 5 | `PD_RGA30` 上电 | `0x14C` ← `0x08000000` | — |
| 6 | 内存复位（第 4 步为 0 时） | 等 `0x1F0` bit19 为 1；延时 20 µs；`0x1A0` ← `0x08000800`；等 `0x1F8` bit19 为 1；`0x1A0` ← `0x08000000`；等 `0x1F8` bit19 为 0 | 各 10 ms |
| 7 | 等上电 | `0x290` bit10 为 1 | 10 ms |
| 8 | 撤销空闲请求 | 无：`PD_RGA30` 没有握手 | — |
| 9 | 打开 core 时钟 | `GATE_CON(45)` ← `0x10000000` | 读回 bit10～12 为 0 |
| 10 | 撤销三根复位线 | `SOFTRST_CON(45)` ← `0x1C000000` | 不读回 |

核 1 完整上电（17 个子步）：

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭五个门控 | `GATE_CON(76)` ← `0x00730073` | 读回为 1 |
| 2 | 写选源与分频 | `CLKSEL_CON(174)` ← `0xFFFF0201` | 读回低 16 位 = `0x0201` |
| 3 | 打开切换期间的四个时钟 | `GATE_CON(76)` ← `0x00330000` | 读回为 0 |
| 4 | 记录内存状态 | 读 `0x1F8` bit24 | 0 = 内存仍上电，执行第 6 步 |
| 5 | `PD_RGA31` 上电 | `0x150` ← `0x00010000` | — |
| 6 | 内存复位（第 4 步为 0 时） | 同核 0，位换成 bit24，`0x1A4` 写 `0x00010001`、`0x00010000` | 各 10 ms |
| 7 | 等上电 | `0x290` bit15 为 1 | 10 ms |
| 8 | 撤销空闲请求 | `0x10C` ← `0x10000000`；等 `0x118` bit12 为 0，再等 `0x120` bit12 为 0 | 各 10 ms |
| 9 | 打开 core 时钟 | `GATE_CON(76)` ← `0x00400000` | 读回 `& 0x73` 为 0 |
| 10 | 撤销三根复位线 | `SOFTRST_CON(76)` ← `0x00700000` | 不读回 |

核 1 固件已上电（8 个子步）：第 1～3 步同上；不写 `0x150`、不做内存复位；第 8～10 步同上。固件留下的选源是 CPLL，换源仍要在门控关闭时做，因此先关门控。撤销空闲请求并等待照完整表：等不到时按超时回退，不访问窗口。

### 下电

下电一律走完整下电表，此后两核都与 Linux 空闲时一样处于断电状态。核 0（4 个子步）：`GATE_CON(45)` ← `0x0C000000` → `0x14C` ← `0x08000800`，等 `0x290` bit10 为 0 → `GATE_CON(45)` ← `0x1C001C00`，读回 bit10～12 为 1。核 1（7 个子步）：`GATE_CON(76)` ← `0x00330000` → `0x10C` ← `0x10001000`，等 `0x118` bit12 为 1，再等 `0x120` bit12 为 1 → `0x150` ← `0x00010001`，等 `0x290` bit15 为 0 → `GATE_CON(76)` ← `0x00730073`，读回。不写复位线；关闭分页与关中断在下电表之前由链调用。轮询都用执行器缺省的上限（10 ms）。

### 失败与回退

| 失败位置 | 回退 |
|---|---|
| "能否为核 n 上电"判定 | 不写任何寄存器 |
| 完整表第 1～3 步 | 只补关本核的门控（下电表的最后一笔） |
| 完整表第 5～8 步 | 本域断电并等 repair 为 0，再关本核的门控（下电表的切片） |
| 完整表第 9、10 步 | 执行整张下电表 |
| 固件已上电表任一步 | 执行核 1 的整张下电表 |
| 下电任一步 | 不再继续，状态记为"失效" |

- 回退也失败时返回"失效"，本次加载期间不再为这一核上电，直到设备重新启动；另一核不受影响。每一次失败都写出单元、序列、步号、寄存器偏移、期望值与最后读数；日志行首 `video: rga<n> `。

### 上电链与下电链

两核在第一次用到时上电（开关 `VideoRga` 为 1 或 2），随停止设备、D3 与启动设备的失败撤销下电。上电排在所有其他视频单元的链之后、下电排在下电链的最前（上电的反序），两处都在 `PASSIVE_LEVEL`、持 `CtlLock`；一个核失败只关本核，另一核与别的单元不受影响，启动设备与 D0 仍返回成功。

- 选核：`Parameters\VideoRgaCores`（两位掩码，缺省 `0x3`）选中的核按核 0、核 1 依次执行；探测与链读同一份换算（`RkgVidRgaCoresPlan`）。
- 前置条件按核各判：资源表的视频中断少于 `RKG_VID_IRQ_RES_RGA3`（26）路两核共用一条，写一行 `W` 并计数；本核窗口没有映射与已失效两项每核各写一行 `W`；已在运行（重复的 D0）静默返回；混合调度下 `HwSch` = 1 不再跳过 RGA3 上电。前置条件不满足时一笔寄存器都不写。
- 上电链的次序：核 0 取公共段引用（`RkgVidVdpuGet`，掩码为 0 时公共段单独上电，`VideoEnable` 为 0 的独立路径采用这一分支；vdec0 已占用时只置位、不产生写）→ 重读快照、"能否为核 n 上电"（核 1 由判定选完整上电表或固件已上电表；不通过时放公共段、写一行 `W`、结束）→ 本核上电表 → 重读快照、"能否访问核 n" → 通路核对（读 `VERSION_NUM`，`[31:20]` 为 `0x300` 才收）→ 关闭已打开的一组分页、强制复位并打开一组分页（设备级空页目录）→ 写一行 `I`（版本号、选中的上电表与强制复位的读次数）→ 置"在运行" → 中断打开表（`INT_CLR` 与 `INT_EN` ← `0x3F3FCEEF`）→ 一组 IOMMU 的 `INT_MASK`（窗口内 `0xF1C`）← `0x00000003`（页错误与总线错两位），写后读回核对。核 1 是顶层域，全程不取公共段。
- 最后一步的理由：打开分页的第 6 子步把 `INT_MASK` 写成 0，不写回时页错误不拉中断线，出错的作业只能等软件超时，页错误不被上报；与 IEP2、rkjpegd、VDPU121 的链尾同一次序（置"在运行"之后打开）。读回不符时写失败行，先把 `INT_MASK` 写回 0（写 0 也失败时"在运行"留到关闭分页之后再清，关闭分页的第 3 子步会再写一次 0），再关中断，然后反序回退。
- 下电链的次序：先经同步例程清"在运行"（ISR 此后不读本核窗口）→ 关中断（`INT_EN` ← 0）→ 关闭一组分页 → 本核下电表 → 核 0 放公共段引用 → 计下电次数并写一行 `I`，带两路中断（索引 24、25）的认领次数。下电表失败把本核标为失效、核 0 的公共段引用留着（本核仍上电）；关闭分页失败同样标失效、不动下电表与公共段。放公共段失败时引用位已清而 `PD_VDPU` 可能仍上着电，写一行 `E` 并标失效（公共段的下电表失败时放引用已标过）；这三支都不计下电次数、不写完成行。RGA3 两核都不持低速段，核 1 也不取公共段。
- 上电链失败时按已执行的步骤反序收尾：关中断 → 清"在运行" → 关闭已打开的分页 → 下电表 → 放公共段。上电表的失败已由它自己的回退切片恢复到断电；分页关不掉时本核标为失效，仍执行下电表并放公共段（`PD_VDPU` 不能因此留在上电状态）。失败写一行 `W`，写出核、阶段与 `NTSTATUS`。
- 运行时电源：两个单元描述的 `ChainUp` / `ChainDown` 指向本核的上电链与下电链；链不读开关（开关由 `RkgVidSwitchesRead` 读一次），运行时电源触发的链从第 2 次切换起置 `Quiet`（`RkgVidSeqQuiet`），照 VEPU121 的同一做法。

### 读写通路的核对、中断与 IOMMU

- 通路核对是 `RkgVidRga3IdOk`：读 `VERSION_NUM`（`0x018`）一次，`[31:20]` 为 `0x300` 时收。一次读同时核读写通路与硬件版本；全 1 与 0 自然不收。
- 中断开关表每核两张：打开先清 `INT_CLR` ← `0x3F3FCEEF`，再打开 `INT_EN` ← `0x3F3FCEEF`；关闭只写 `INT_EN` ← 0。`RkgVidRga3Claim` 在 `INT_RAW` 与这组位有交集时认领。一路中断同时是单元与它的一组 IOMMU 的中断：ISR 先查 IOMMU 一组、再查 `INT_RAW`。
- 每核一组 IOMMU 的 `Bank`（`RkgVidMmuBankRga30`、`RkgVidMmuBankRga31`）：组基址 `0xF00`、`Groups` 1、`ForceReset` 1（两个 IOMMU 节点都没有 `rockchip,disable-mmu-reset`）。打开、关闭与切换页目录的表由 `RkgVidMmuOnTable` 等按 Bank 生成。

## IEP2（PD_VDPU 下的去隔行单元）

本节写 IEP2（去隔行单元，窗口 `0xFDBB0000` 长 `0x1000`）的电源域与时钟：快照、两项判定、上电与下电两张步骤表、读写通路的核对与一组 IOMMU 的 Bank。纯逻辑在 `driver/video_iep2_calc.h`，与其余单元共用执行器 `RkgVidSeqRun`、步骤结构 `RKG_VID_SEQ_STEP`、判定结构 `RKG_VID_CHK` 与"同一原因只写第一次"的记法（`RkgVidChkLogAgain`）。寄存器的偏移、位与读数见 [platform.md](platform.md) 的 IEP2 两节。单元下标 `RKG_VID_UNIT_IEP2` 为 13，快照进单元描述共用的联合 `RKG_VID_USNAP`（`driver/video.h`）；单元描述在 `driver/video_iep2_hw.c`，两条链、中断分支与复位入口同在该文件，见下面"IEP2 的上电链与下电链"一节与[中断](../interrupts/design.md)、[复位](../reset/design.md)的设计。

### 与公共段、低速段的先后

- IEP2 没有自己的电源域，在 `PD_VDPU` 下；`PD_VDPU` 与两个 VDPU 根时钟由公共段（`RkgVidVdpuGet`）上电，两个低速段门控（`GATE_CON(44)` bit1、5）由低速段（`RkgVidVdpuLowGet`）按单元位掩码打开。两段与 VDPU121、rkjpegd 和 VEPU121 四核共用，见下面 `VID-PLAT-PWR-LOW` 一节。
- 上电次序：`RkgVidVdpuGet` → "能否为 IEP2 上电" → `RkgVidVdpuLowGet` → 上电表 → 重读快照做"能否访问 IEP2"判定。判定要求公共段已上电，取低速段的写又要求公共段已上电，因此低速段只能放在判定之后；判定失败时只放公共段。
- 下电次序：下电表 → `RkgVidVdpuLowPut` → `RkgVidVdpuPut`。本单元的时钟先关、父时钟后关，与上电相反；`PD_VDPU` 在最后一个使用者放引用时才断电。

### 快照

IEP2 的快照是 12 个 32 位寄存器（结构 `RKG_VID_IEP2_SNAP`）：PMU 的 `0x290`（`PD_VDPU` 的 repair 位）与 `0x120`（总线空闲），CRU 的 `CLKSEL_CON(98)`、`CLKSEL_CON(99)`、`GATE_CON(44)`、`GATE_CON(45)`、`SOFTRST_CON(44)`、`SOFTRST_CON(45)`，以及 GPLL 的 `GPLL_CON0`、`GPLL_CON1`、`GPLL_CON2` 与 `MODE_CON0`（"能否为 IEP2 上电"的第 4 项用 `RkgVidGpll` 核 GPLL 可用，需要这四个读数；失败行要写出原始值）。结构另立，不改 `RKG_VID_SNAP`（vdec0 的诊断出参布局保持不变）。读法与其余单元同一份 `RkgVidSnapRdTab`，寄存器表是 `RkgVidIep2SnapRegs`（12 项），表的次序就是结构的声明次序。

- 单元寄存器与 IOMMU 的读写用寄存器组 `RKG_VID_SP_IEP2`（窗口内偏移）：`0x000` 启动、`0x004` 配置 0、`0x008` 工作模式、`0x014` 状态、`0x020` 中断使能、`0x024` 中断清除、`0x028` 中断状态、`0x02C` 原始中断状态、`0x050` 超时配置、`0x054` 版本号、`0x400` 起的检测结果；IOMMU 一组在 `+0x800`。

### 能否为 IEP2 上电

`RkgVidIep2CanPowerOn` 逐项判定，返回第一个不满足的项；任一项不满足时不写任何寄存器。调用前提：公共段已由 `RkgVidVdpuGet` 上电，低速段不取。本判定只看硬件，不读任何引用掩码。

1. 快照有效。
2. `PD_VDPU` 已上电且撤出空闲：`0x290` bit9 为 1，且 `0x120` bit8 为 0。
3. `GATE_CON(44)` 的 bit0、2 为 0：`aclk_vdpu_root` 与 `hclk_vdpu_root` 已打开。
4. GPLL 可用：PLL 模式、没有小数部分、正好 1188 MHz。核心时钟取 GPLL ÷3，GPLL 不是 1188 MHz 时频率不对。

### 能否访问 IEP2

上电表完成、低速段取到之后，读写 IEP2 窗口的任何寄存器之前重读快照，`RkgVidIep2CanAccess` 逐项判定，返回第一个不满足的项。以下各项全部满足时才能访问：

1. 快照有效。
2. `0x290` bit9 为 1，且 `0x120` bit8 为 0（`PD_VDPU` 已上电、总线已撤出空闲）。
3. `GATE_CON(44)` 的 bit0、1、2、5 为 0（掩码 `0x0027`）：两个 VDPU 根时钟与低速段的两根都已打开。
4. `GATE_CON(45)` 的 bit4～6 为 0（掩码 `0x0070`）：本单元的三个门控已打开。
5. `SOFTRST_CON(44)` 的 bit4～6 为 0（掩码 `0x0070`）：VDPU 总线的三根 BIU 复位线没有拉着。
6. `SOFTRST_CON(45)` 的 bit4～6 为 0（掩码 `0x0070`）：`H_IEP2P0`、`A_IEP2P0`、`IEP2P0_CORE` 没有拉着。

- 判定不通过时不读，按失败处理并执行下电表。

### 选源与分频

核心时钟 `clk_iep2p0_core` 取 GPLL ÷3 = 396 MHz（`CLKSEL_CON(99)` `[12]` = 0、`[11:7]` = 2）。不取本模块"可分频时钟取 GPLL ÷2"的规则：手册的复位值就是 ÷3，厂商驱动只设 `aclk`、不设核心时钟，Armbian 下实测 396 MHz；设备树没有给核心时钟定上限，594 MHz 没有在板上运行过 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:910-920]`。`aclk_iep2p0` 的父时钟是低速段的 `aclk_vdpu_low_pre`（最高源 `clk_400m_src` 396 MHz），本模块不写它。

### 上电

前提：公共段已上电、低速段已取到，"能否为 IEP2 上电"判定通过。

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭本单元的三个门控 | `GATE_CON(45)` ← `0x00700070` | 读回 bit4～6 为 1 |
| 2 | 写核心时钟的选源与分频（门控仍关着） | `CLKSEL_CON(99)` ← `0x1F800100` | 读回 `[12:7]` 为 `0x02` |
| 3 | 打开本单元的三个门控 | `GATE_CON(45)` ← `0x00700000` | 读回 bit4～6 为 0 |
| 4 | 撤销三根复位线 | `SOFTRST_CON(45)` ← `0x00700000` | 读回 bit4～6 为 0 |

- 共 4 个子步（表 `RkgVidIep2SeqUp`）。第 1 步先关后开：起点状态不确定时先回到已知状态，关一个本来就关的门控没有副作用。
- 写使能只覆盖 bit4～6。bit4、5 也在公共段的掩码 `0x01BF` 里（切换期间一并关闭），bit0～2 属公共段、bit1、5 属低速段；本表不写这些寄存器里的其余位，不写 PMU，不发空闲请求（设备树的 `iep` 节点带 `rockchip,skip-pmu-idle-request`，对 `PD_VDPU` 发空闲请求会停下同域的其它单元）。
- 上电表不读窗口：读窗口之前必须先过"能否访问"判定。

### 下电

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 关闭本单元的三个门控 | `GATE_CON(45)` ← `0x00700070` | 读回 bit4～6 为 1 |

- 共 1 个子步（表 `RkgVidIep2SeqDown`）。不写复位线、不写 PMU；关闭分页在表之前由链调用，低速段与公共段在表之后由链放。

### 读写通路的核对

IEP2 有可读的版本寄存器：读 `IEP_VERSION_INFO`（`0x054`）一次交给 `RkgVidIep2IdOk`，`[31:28]`（主版本）为 2 才收。一次读同时核了读写通路与硬件版本；读数为 `0xFFFFFFFF`（总线不应答）或 0（窗口没有映射）自然拒收。手册的复位值是 `0x20000000`；厂商不读这个寄存器。

### 一组 IOMMU

IEP2 的 IOMMU 在窗口内 `+0x800`，一组 `0x40` 字节。`RkgVidMmuBankIep2` 给出 `Base = {0x800}`、寄存器组 `RKG_VID_SP_IEP2`、`Groups = 1`、`ForceReset = 1`：`iep_mmu` 节点没有 `rockchip,disable-mmu-reset`，打开分页之前发强制复位（命令 6）。打开、关闭与切换页目录的表由 `RkgVidMmuOnTable` 等按 Bank 生成，见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)。

### 写前通知的序列名

四张表的名字是 `iep2-power-on`、`iep2-power-off`、`iep2-cru-reset`、`iep2-soft-reset`（表 `RkgVidIep2SeqNames`）。上电失败之后的回退执行下电表，那一趟的名字也是 `iep2-power-off`：本单元的下电只有关门控一笔，失败时补的就是它，不另起回退的名字。

### 失败与回退

| 失败位置 | 回退 |
|---|---|
| "能否为 IEP2 上电"判定 | 不写任何寄存器 |
| 上电第 1～3 步 | 执行下电表（关门控一笔） |
| "能否访问 IEP2"判定 | 执行下电表 |
| 下电任一步 | 不再继续，状态记为"失效" |
| 探测模式 2 关闭一组分页（三处：打开失败后的补关、正常路径末尾、下电之前的补关） | IEP2 标为"失效"，出参记为分页阶段（`FailStage` 为 97；已经记过更早的失败时不覆盖），随后照常执行下电表并放低速段与公共段 |

- 探测模式 2 的三处关闭分页（打开失败后的补关、正常路径末尾、下电之前的补关）失败时同一处理：IEP2 标为失效，出参记分页阶段，之后照常执行下电表并放低速段与公共段。理由与 VEPU121 的先例相同（见"设计选择"表）：保留两段引用会让 `PD_VDPU` 一直上电。下电表随后也失败时出参仍是分页阶段。
- 上电与下电的回退不做空闲握手：单元是刚上电的，没有访问者。回退也失败时返回"失效"，本次加载期间不再为 IEP2 上电，直到设备重新启动。
- 每一次失败都写出单元、序列、步号、寄存器偏移、期望值与最后读数；日志行首 `video: iep2 `（单元描述的 `Tag` 为 `"iep2 "`）。

### IEP2 的上电链与下电链

`RkgVidIep2ChainUp` / `RkgVidIep2ChainDown` 两条链体与整设备下电的 `RkgVidIep2LifeDown`（转调 `RkgVidIep2ChainDown`）都在 `driver/video_iep2_hw.c`，在 `PASSIVE_LEVEL`、持 `CtlLock`。上电链排在其余各单元的链之后（vdec0、AV1、vdec1、VDPU121、编码、rkjpegd、VEPU121 与 RGA3 两核之后，最后一个）；下电链排在最前（RGA3 两核之前）。下电由 `video_hw.c` 的 `RkgVidLifeDown` 调用 `RkgVidIep2LifeDown`、上电由运行时电源按组件调用：开关 `VideoIep` 由 `RkgVidSwitchesRead` 与其余单元一起读到单元的 `Enable`（0/1/2 的写回、刷新与拒绝计数在 `vidUnitSwitchRead`），`Enable` 为 0 时运行时电源在调链体之前按 `the unit switch is 0` 拒绝（`driver/video_rtpm.c`），为 1 时调单元描述的上电链。链体不读开关：单元描述的 `ChainUp` / `ChainDown` 指向 `vidIep2ChainUp` / `vidIep2ChainDown`（转调两条链体），运行时电源按组件直接调用（与 RGA3 两核的同一约定）；组件只在这次启动设备已为 IEP2 上过电、上报了节点时建立，"开关为 0"到不了链体。失败只关 IEP2，启动设备与 D0 仍返回成功。

- 前置条件不满足时整条不执行，各写一行 `W`（同一原因只写第一次，之后计数）：资源表的视频中断少于 `RKG_VID_IRQ_RES_IEP2` 路（二十七路，没有 IEP2 的那一路，认领与清除中断做不到）、窗口没有映射、状态为"失效"；混合调度下 `HwSch` = 1 不再跳过 IEP2 上电。已在运行（重复的 D0）静默返回，不写日志。
- 上电链的次序：

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | 取公共段引用（`RkgVidVdpuGet`；掩码为 0 时公共段单独上电） | 放引用、写一行 `W`、结束 |
| 2 | 重读快照，"能否为 IEP2 上电"判定 | 放公共段、写一行 `W`、结束；不取低速段 |
| 3 | 取低速段（`RkgVidVdpuLowGet`） | 放公共段、写一行 `W`、结束 |
| 4 | IEP2 的上电表（4 步） | 入口已按上电表失败执行下电表；放低速段、放公共段 |
| 5 | 重读快照，"能否访问 IEP2"判定 | 不读也不写窗口，整条反序回退 |
| 6 | 通路核对（读 `0x054` 交给 `RkgVidIep2IdOk`） | 同上 |
| 7 | 设备级空页目录、强制复位并打开一组分页 | 第 8、9 子步失败时补关一次；关不掉时标失效、两段引用保留 |
| 8 | 写一行 `I`（版本号与强制复位的长轮询读次数） | — |
| 9 | 经同步例程置"IEP2 在运行" | — |
| 10 | 建本引擎的超时定时器与复位工作项（`RkgVidRstInit`） | 不失败；失败的两支由后续步骤的收尾覆盖 |
| 11 | 中断打开表（`INT_CLR` ← `0xFFFFFFFF`、`INT_EN` ← `0x33`） | 先关中断，再反序回退；第 10 步建立的那一套留给下一次下电链的最前停掉 |
| 12 | 一组 IOMMU 的 `INT_MASK`（`0x81C`）← `0x00000003`（页错误与总线错两位），写后读回核对；日志行 `iep2-irq-mask-on iep2 0x81c <= 0x00000003` | 读回不符时写失败行；先把 `INT_MASK` 写回 0（写 0 也失败时"在运行"留到关闭分页之后再清，关闭分页的第 3 子步会再写一次 0），再关中断，然后反序回退 |

- 第 12 步的原因：打开分页的第 6 子步把 `INT_MASK` 写成 0，这一组的页错误与总线错因此不产生中断。不在链尾写回时，作业访问没有映射的地址只能等硬件超时结束，页错误不被上报（开发板实测：`raw 0x00000001`、`mask 0x00000000`，探针的页错误计数不增加）。次序与 rkjpegd、VDPU121、vdec1 的链尾相同：在置"在运行"之后打开，中断到来时 ISR 一定认领。复位之后的补写走引擎描述的 `MaskOn`（`RkgVidIep2MaskOn`），与这一步共用 `vidIep2EngIrqMask`。
- 置标志在建定时器与打开中断之前（与 RGA3 两核、VDPU121 的链尾同一层次）：链上还没有作业，标志为真之后 ISR 才会认领，而打开使能之前不会有 IEP2 的中断；中断打开表的第一笔已把上一次留下的状态清掉。置标志在 `RkgVidRstInit` 之前：建立体要清队列、按需分配工作项，这些都以"单元在运行"为前提。
- 下电链的次序：停本引擎的超时定时器与复位工作项（`RkgVidRstDone`，在"在运行"的判断之前：上一次上电留下的那一套同样要停，而且在清标志之前停掉，复位工作项就不会把标志置回 1）→ 一组 IOMMU 的 `INT_MASK` ← 0（写后读回核对）→ `INT_EN` ← 0 → 这两步都写好才置"IEP2 在运行"为 0 → 停单元（`RkgVidEngPowerDownStop`：清本引擎的整队，清掉了已启动的队首或本引擎还有扣留时先复位单元）→ 关闭一组分页 → 屏蔽没写成的那一支在这里才清标志 → 还本引擎的扣留（`RkgVidShadReleaseHeldEng`，关闭分页之前不还）→ 下电表 → `RkgVidVdpuLowPut` → `RkgVidVdpuPut` → 计下电次数并写完成行（两段都放好之后才成立）。放低速段失败时掩码仍记在 IEP2 名下、公共段的引用不放，写一行 `E` 并把单元标为失效；放公共段失败时引用位已清而 `PD_VDPU` 可能仍上着电，同样写一行 `E` 并标失效（公共段的下电表失败时放引用已标过）。两支都不计下电次数、不写完成行。
- 两笔屏蔽写好之后才清标志："IEP2 在运行"为假时 ISR 不认领，先清标志再写屏蔽的话，这两笔之间到来的页错误中断没有人清源，电平线一直保持。任一笔没写成时标志保留，ISR 继续认领并清源；关闭分页的第 3 子步会再写一次 `INT_MASK` ← 0，关闭分页成功之后才清标志。失败各写一行 `W`（第 1 步的屏蔽写与第 2 步的关中断各一行），关闭分页失败时标志保留并写行 `E`。复位入口在进入时标志为真（标志保留的那一支）时照常复位，做完把标志恢复成进入时的值。
- 停单元失败时单元可能仍在访存：不关闭分页、不下电、两段引用留着。关闭分页失败时标失效、不动下电表与两段引用（仍上电、分页状态不明）；下电表失败时标失效、两段引用留着。
- "IEP2 在运行"为假时下电链一笔寄存器都不写；窗口已经解除映射时只清标志并写一行 `W`。
- 回退也失败与分页关不掉两支电源状态不明：两段的引用都保留，写一行 `E`，设备重新启动之前不再为 IEP2 上电。

## VID-PLAT-PWR-LOW 低速段的引用计数

`aclk_vdpu_low_root`（`GATE_CON(44)` bit1）与 `aclk_vdpu_low_pre`（bit5，链接 `aclk_vdpu_root`）是 VDPU121、IEP2 与四个 JPEG 编码核的共同父时钟。任何一个单元在下电时关掉这两位，其余使用者访问即挂总线，因此这两位不归任何单元的上电表与下电表：本段按单元位掩码计数，只有掩码由 0 变非 0 时才开、由非 0 变 0 时才关。

- 掩码按电源单元号（`RKG_VID_UNIT_*`）置位，字段是 `GPU_VIDEO` 的 `VdpuLows`（公共段的 `VdpuRefs` 旁边）。只在持 `CtlLock` 的 `PASSIVE_LEVEL` 路径上改，与公共段的取放同一约束。
- 两张步骤表在 `driver/video_calc.h`，紧接公共段一段：

| 表 | 子步 | 内容 |
|---|---|---|
| `RkgVidVdpuLowSeqUp` | 1 | `GATE_CON(44)` ← `0x00220000`：打开 bit1、5 |
| `RkgVidVdpuLowSeqDown` | 1 | `GATE_CON(44)` ← `0x00220022`：关闭 bit1、5 |

- 上电表只写一笔开、不先关后开：掩码为 0 时这两位必然是关的——公共段的上电表第 15 步关掉它们，上一次放本段也关掉它们，多一笔关没有用。VDPU121 自己的 bit8、9 仍先关后开。
- 取放的一步换算 `RkgVidVdpuLowStep(Mask, UnitBit, Get, &NewMask)` 返回要执行哪张表：取时掩码由 0 变非 0 执行上电表，放时由非 0 变 0 执行下电表，其余不执行。同一单元重复取、放一个没有持有的单元、掩码里还有别的单元时都只更新掩码、不写寄存器。
- 取与放的入口 `RkgVidVdpuLowGet(Dev, Unit)` / `RkgVidVdpuLowPut(Dev, Unit)` 在 `driver/video_hw.c`，与公共段同一形状：返回 `RKG_VID_SEQ_DONE` / `RKG_VID_SEQ_FAILED`（低速段的两张表没有回退切片，不会回 `_BROKEN`）；表执行失败时掩码不变、返回 `_FAILED`。日志的对象名是 `vdpu-low`，写出单元、掩码前后的值与是否执行了表；两张表经 `RkgVidSeqCbCru` 执行，每一笔 CRU 写之前写一行 `D` 并落盘（`video: vdpu-low-get step 1 cru 0x8b0 <= 0x00220000`），其它单元的表仍只对 PMU 与 vdec0 窗口写。写前通知的序列名是 `vdpu-low-get`（上电表）与 `vdpu-low-put`（下电表）。
- 调用者先取公共段、再取本段（取本段的写要求公共段已上电、`CLKSEL_CON(98)` 的 `[8:7]` 已选 400M 源，即"能否上电"核的内容），放的次序相反。使用者是 VDPU121、JPEG 编码四核与 IEP2，各占掩码一位；IEP2 的取值与放回在它的上电链与下电链里。

## 按需上电

启动设备与每次回到 D0 都不为任何视频单元上电：`RkgVidSwitchesRead`（`driver/video_hw.c`）只读十一个单元开关，
`RkgVidNodesSet`（`driver/qai.c`）按开关与失效状态建节点表与组件表（与是否已上电无关），`RkgVidRtpmOnDemandArm`
（`driver/video_rtpm.c`）把每个视频组件置 F1。

- 上电：打开视频设备或第一笔视频作业到达时，`RkgVidRtpmWantOn` 排一次工作项，`RkgVidRtpmNodeUp` 把该节点带回
  F0 并执行单元的 `ChainUp`；作业在 F1 期间排队，上电完成后执行。
- 下电：空闲由驱动自己判，每个组件一个空闲计时器（`RKG_VID_RTPM_IDLE_MS`），到期调 `RkgVidRtpmNodeDown` 执行
  `ChainDown`。
- 失败：上电链失败只把该单元标为失效，写一行 `E` 记对象、停在哪一步与期望／实际读数，不报它的节点与能力；GPU 与
  其余单元照常，启动设备、D0 与停设备都返回成功。
- 开关与报告：`Parameters\VideoRtpm` 的三个取值下硬件行为相同（`RkgVidRtpmModeEffective`），开关只决定组件要不要
  报给系统。报给系统的组件是组件表的前 `Reported` 个，所以驱动自管（0、2）时不接显示控制器的组件（`DisplayRtpm`
  为 1 也不接，`qai.c` 写一行"没有报告"），否则显示组件排在未报告的组件之后、系统取不到。

## 结论行

每个单元的上电结论写成一行，判据读这一行与 Escape `VIDEO_UNITS`（`gpudiag video units`），不解析整份日志去推断：

```text
video unit <n>: ready in <ms> ms (<要点>)
video unit <n>: not ready: <步骤> <原因> (<读数>)
```

- 对象名是 `video unit`，编号是单元号（`RKG_VID_UNIT_*`，与探测用的单元号一致）。
- 要点写单元名、上电链完成的次数与产品号；步骤写停在哪一段（开关、硬件调度、前置条件、上电链、状态），读数写开关的
  换算结果、单元状态与上下电次数。
- 组装是纯函数 `RkgVidCalcUnitLine`（`driver/video_calc.h`），输入全部是已经读到的字段，不判硬件。
- Escape `VIDEO_UNITS` 回同一组字段与逐单元一行，不读写视频寄存器，任何电源状态下都可查；启动设备未建表时只回块头。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 不写 `PD_VCODEC`，仅检查它已上电 | 当 `PD_VCODEC` 断电再上电时，需要外部电源 `vdd_vdenc_s0` 有电。Windows 下没有 RK806 驱动，无法确认或打开这一路电源。固件已让 `PD_VCODEC` 保持上电，因此仅检查，它断电时拒绝上电 | 照 Linux 在空闲时关闭 `PD_VCODEC` | 开发板实测：Windows 冷启动时 `0x14C` = `0x0000FFF9`，bit2 为 0 |
| 时钟取 GPLL 整数分频与常开固定源 | GPLL 是 1188 MHz 的固定系统 PLL；AUPLL 可能随音频设置改变，CPLL 与 GPU 的 750 MHz 档共用 | 照 Linux 用 AUPLL 给 `aclk_rkvdec0`（786 MHz）、CPLL 给 `aclk_vdpu_root`（750 MHz） | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:885、:921]` |
| 切换电源域期间打开设备树为该域列出的全部时钟 | 当总线接口没有时钟时，空闲握手可能等不到应答。Linux 在切换期间打开这些时钟，切换后关闭 | 仅打开 vdec0 用到的时钟 | `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:647-695]` |
| 上电前内存仍上电时做内存复位 | Linux 在这种情况下做内存复位，跳过时内存的状态未知 | 不做内存复位 | `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:550-628]` |
| 不读写 QoS 寄存器 | 只读探测不依赖带宽设置；QoS 在域断电时不能访问 | 照 Linux 在下电前保存、上电后恢复 | `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:456-503]` |
| 不经 SMC 通知 BL31 | Linux 的通知仅用于系统挂起时保持域的状态 `[推断]`；本驱动在 D3 时自行下电 | 照 Linux 每次切换后调用 `ROCKCHIP_SIP_SUSPEND_MODE` | `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:637-640]` |
| 前提不是"相关域全部断电"时拒绝上电 | 状态未知时关闭门控或改分频，可能影响正在工作的单元 | 从任意状态接着上电 | — |
| 步骤表由纯函数生成，执行器经回调访问寄存器 | 主机单测能用模拟的寄存器覆盖每一步与每个超时分支；上板前即可发现写值错误 | 在驱动函数中直接写寄存器 | — |
| 序列开始前与每个写 PMU 的步骤之前落盘日志 | 整机停止响应时，日志文件的最后一行指出出错前的动作；下电的第一笔写是 CRU，没有序列前的一次落盘时，卡在 CRU 写上的停止响应在文件里没有记录 | 仅在序列开始前落盘 | — |
| 视频上电接在 GPU bringup 成功之后，下电接在 GPU 拆除之前 | 视频上电失败时启动设备仍要成功；GPU 的拆除会解映射并释放资源，视频的下电必须在它之前完成 | 把视频上电放在 GPU 上电之前 | [启动、停止与撤销的设计](../../../kmd/lifecycle/start-stop/design.md) |
| 上电链在探测与切换设备之外还做复位与打开分页 | 复位会清掉 IOMMU 的设置，上电之后不重新打开分页时视频单元的第一次访问就会触发页错误 | 上电链只上电，复位与分页留给作业路径 | [复位的设计](../reset/design.md) |
| 取值 2 先写回 0 并刷新，再上电 | 开机早期写不了注册表，`ZwFlushKey` 返回 `STATUS_REGISTRY_IO_FAILED`；上电使整机停止响应时，断电重启后开关已是 0 | 把 2 当作 1 的同义词 | 开发板实测：开机早期 `ZwFlushKey` 失败 |
| 视频不可用时 GPU 与诊断仍然工作 | 视频是可选功能，一次上电失败不应让显示与计算停止 | 视频上电失败时让启动设备失败 | — |
| 十个视频单元开关都缺省开 | 新装的开发板不设值就能用全部视频接口与硬件编码；缺省值下各单元按需上电、单元之间乱序上下电在开发板上通过（切片 `VID-PLAT-PWR:on-demand`），视频回归（`VID-TEST-APPS:regress`）在同一缺省值下通过。上电改为按需（见"按需上电"），不用的单元不带电。代价：上电使整机停止响应的开发板要设 0 才能停下 | 只开 `VideoEnable`、`VideoAv1`、`VideoEnc`，其余单元缺省关 | 维护者决定 |
| AV1 的两张表只写 `GATE_CON(68)`，不写 `GATE_CON(44)` | 六个门控只服务 AV1，开关它们不影响 vdec0；两个 VDPU 根时钟由 vdec0 的上电链打开并保持，AV1 的表重复写它们会在 vdec0 运行时改变门控状态 | 照 vdec0 的上电表先关再开 `GATE_CON(44)` 的 bit0、bit2 | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2442-2443]` |
| AV1 的快照另立结构，PMU 与 GPLL 段与 vdec0 同一组寄存器 | vdec0 的诊断出参布局不变；GPLL 是"能否为 AV1 上电"第 4 项的判据，读一次两边都覆盖 | 给 AV1 另读一份独立的 GPLL | — |
| AV1 上电失败的回退不做空闲握手 | 单元是本表刚上电的，"能否访问 AV1"还没有执行过，没有访问者 | 回退先请求总线空闲再断电 | — |
| 空目录用一张 PTA 页加一张清零的目录，`0x38C` 写 PTA 页的物理地址 | 两份参考都把 PTA 页的地址写进 TLB array base，目录的编码地址在 PTA[0] 里；把目录的编码地址直接写进 `0x38C` 会让硬件把目录页当 PTA 读，第 0 项读到的是目录项 0 | 把目录的编码地址直接写进 `0x38C`（省一张页） | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:544、:258-266][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu-av1d.c:186-190]` |
| 表页缓存按块记物理地址上限，4 GiB 以下的取页入口只从 4 GiB 以下的块发放 | VSI 的目录项与 PTA 项只存 32 位物理地址；第 2 版表页的来源（目录都在 4 GiB 以上）编不进 | 复用第 2 版表页的来源，分配之后逐页核对上限 | `[参考: ext-src/linux-mainline-video/drivers/iommu/vsi-iommu.c:246、:258]` |
| AV1 的下电失败不阻断 vdec0 的下电链 | "AV1 上电或下电失败只关 AV1 自己"；到这一步时 AV1 上没有链条放行的访问（"AV1 在运行"已清，作业不跨过下电链），切断 `PD_VDPU` 不新增风险，vdec0 的下电保持与它自己失败时同一形状 | AV1 下电失败时跳过 vdec0 的下电（D3 之后整个视频单元保持上电） | — |
| 取值 2 的写回在任何提前返回之前完成 | 与 `VideoEnable` 同一做法：一次性的开关不管链有没有执行都要消耗掉，否则它留到下一次 D0 才生效 | vdec0 的链执行之后才读 `VideoAv1` | — |
| 编码核的"能否上电"要求两核都断电，核 1 另立入口 | 上电表按核执行，第 1 步关闭的门控只服务本核；核 1 的表以核 0 已上电为前提，从两核都断电的状态开始判断不需要第二个入口 | 一个入口按核参数选择判定位 | `[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4916-4990]` |
| 核 1 的上电与访问判定要求核 0 已上电且撤出空闲 | 核 1 的两个链接门控挂在核 0 的 `hclk_rkvenc0`、`aclk_rkvenc0` 下，`PD_VENC1` 也挂在 `PD_VENC0` 下；核 0 未上电时切换核 1 等不到应答 | 两个核各自独立上电 | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2432-2433][参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:929-951]` |
| 核 1 的上电表不写 `GATE_CON(47)` | 那五个门控只服务核 0，核 0 上电之后保持打开；核 1 复写会改变核 0 正在使用的时钟 | 照核 1 的设备树时钟表再关一次核 0 的门控 | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:940-951]` |
| 编码核的上电链与 vdec0、AV1 的顺序只影响日志 | 编码核的上电不经过 `PD_VDPU`，三个单元的电源域与门控互不重叠；失败只关编码核 | 把编码核接在 vdec0 的上电链之内 | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:904-951]` |
| 编码核上电链的前置条件不满足时都写一行 `W` | 编码是第三个单元、默认不上电，日志要能回答"为什么这次没有上电"；五项各自计数、各自只写第一次，重复的 D0 不会刷屏 | 照 vdec0 对"已在运行"与 `HwSch` 两种情况静默返回 | — |
| 编码核的上电链不做软复位，第 6 步只清中断与状态 | 厂商只在出错之后软复位；空闲的编码核不会完成安全清除，上电时轮询它只会让链失败（开发板实测 `0x02C` 恒为 0）。第 6 步保留不轮询的两笔，步号与日志的阶段号不变 | 删去第 6 步（第 7～10 步改号） | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2427-2482]` |
| 上电链第 5 步与第 6 步都写 `0x028` | 第 5 步关中断（屏蔽、使能、清除三笔）是链自己的前提；第 6 步照厂商软复位序列末尾的两笔清中断与状态，日志里因此有两次 `0x028` | 把第 5、6 步并成一步 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2446-2447]` |
| `0x020` 在链上写 0，作业期间由启动步骤写 `0x1F7` | 厂商的编码核没有写过这个寄存器，编码核的中断放行由 `0x024` 的屏蔽位决定；链上写 0 只清掉上电前的残留，作业期间由启动步骤打开所需的位 | 照 MPP 的其他单元打开中断使能的若干位 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:420-425]` |
| 原表保留，公共段与 vdec0 段另立两份拆分表 | `VideoDec1` 为 0 时已上板的写序必须逐笔不变；拆开重排会改到 vdec0 首用路径的写序。主机单测核"原表 = 两份拆分表的并集"（全字段、条数与相对次序） | 拆开重排原表，只留一份 | — |
| 公共段的引用计数用按单元号的位掩码 | 同一单元重复取放（D0 与探测交错）不会把计数加乱；完成的 I 行写出掩码，日志能回答当时是谁占着公共段 | 整数计数 | — |
| 公共段的五域判定只在掩码为 0 时做 | 掩码非 0 时 `PD_VDPU` 本来就是上电的，判定会在第 3 项拒绝；掩码由 0 变非 0 的那一次判定与 vdec0 首用是同一判定 | 每次取引用都做五域判定 | — |
| vdec1 的链先取公共段、再做"能否为 vdec1 上电"判定 | 判定只看快照里的 PMU 位、要求公共段已上电；先判定的话 `VideoEnable` 为 0 时公共段还没有上电，判定永远不通过，公共段的独立路径（`VideoEnable` 为 0、`VideoDec1` 为 1）做不出来 | 先判定，通过之后再取引用 | — |
| vdec1 的链在 vdec0 与 AV1 之后、编码之前；下电对称 | 日志按 vdec0 → av1 → vdec1 → venc 的次序可读；vdec1 与编码互不依赖（编码不经过 `PD_VDPU`），次序只为日志；下电先编码、再 vdec1、最后 vdec0 与 AV1，与上电对称 | 与编码的先后按模块内部依赖定 | — |
| vdec1 的链在资源表没有 vdec1 的两路中断时不执行 | 认领与清除 vdec1 的中断做不到：上电并打开屏蔽之后中断无人认领，电平线保持。旧表（十路）装 `VideoDec1` 为 1 的驱动只会得到一个上着电却不工作的单元 | 不查中断路数，仍然上电 | — |
| vdec1 的上电表失败且回退也失败时保留公共段的引用 | 电源状态不明时不能再动公共段：vdec1 可能仍上着电，公共段不能在它带电时断电；掩码里保持 vdec1 的位，vdec0 的下电按"公共段还有使用者"走 vdec0 段的下电表，与 AV1 的同一支同一做法 | 回退失败也放引用 | — |
| VDPU121 的链先取公共段、再做"能否为 VDPU121 上电"判定 | 与 vdec1 同一理由：判定只看快照里的 PMU 位与公共段的门控、选源，要求公共段已上电；先判定的话 `VideoEnable` 为 0 时公共段还没有上电，判定永远不通过，公共段的独立路径做不出来 | 先判定，通过之后再取引用 | — |
| VDPU121 的链在 vdec1 之后、编码之前；下电在 vdec1 与 vdec0 之前 | 日志按 vdec0 → av1 → vdec1 → vdp121 → venc 的次序可读；VDPU121 与编码互不依赖（编码不经过 `PD_VDPU`），次序只为日志；下电按上电的反序，先关 VDPU121 再关 vdec1 与 vdec0 | 与编码的先后按模块内部依赖定 | — |
| 低速段在"能否上电"之后取、在下电表之后放 | 取低速段的写要求公共段已上电、`CLKSEL_CON(98)` 的 `[8:7]` 已选 400M 源，正是"能否上电"核的内容；放在下电表之后，本单元的时钟先关、父时钟后关，与上电相反 | 照 JPEG 编码的设计先取两段再判定；下电表之后立即放公共段 | — |
| VDPU121 的上电链与复位入口共用软复位、CRU 复位、通路核对与打开分页四张表 | 链与复位要做同一件事，分成两套写法时一处改了另一处容易漏；两张复位表与两张 IOMMU 表的写序由同一份执行器执行，主机单测覆盖一次即可 | 链里直接写寄存器、复位入口另写一份 | — |
| rkjpegd 的链排在上电的最后、下电的最前 | 与 vdec0 → av1 → vdec1 → vdp121 → venc 的日志次序一致，rkjpegd 是最后接入的单元；下电按上电的反序，先关 rkjpegd 再关 VDPU121、vdec1 与 vdec0 | 把 rkjpegd 接在 VDPU121 之后、编码之前 | — |
| rkjpegd 的链在资源表没有它的一对中断时不执行 | 认领与清除它的两路中断做不到：上电并打开屏蔽之后中断无人认领、电平线保持。与 vdec1、VDPU121 同一判据 | 不查中断路数，仍然上电 | — |
| ISR 只按 `0x004` 的 bit6 认领，不写厂商对 VPU720 另写的清除掩码 | 本驱动只为产品号小于 `0xdb1f0006` 的单元上电，通路核对已经拒掉 VPU720、VPU730；多写那一笔要额外读回产品号 | 照厂商在每个中断里读产品号并分支 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:595-613]` |
| VEPU121 的四个核各一条链、共用一个开关 | 四个核各有自己的电源单元、分页与中断，运行时电源按单元调用链，失效也按核记；开关只有一个，探测与链读同一个值 | 一个单元管四核（一条链、一组分页） | — |
| VEPU121 的开关为 0 时不读 `VideoJpegeCores` | 关掉时判据要求没有任何 `video: jpe` 开头的行，而值不合法时的 `W` 行正是这个开头；这次不上电也不需要选核 | 无条件读一次并写 `W` | — |
| VEPU121 的探测与上电链失败之后照样下电并放两段 | 失效只决定这一核以后能否再上电；保留两段引用会让 `PD_VDPU` 一直上电，此后 `PD_VDPU` 下六个单元的上电都被"能否上电"第 3 项拒绝，重启 GPU 设备也不能恢复（开发板实测：探测模式 2 关闭分页失败之后 `0x14C` = `0x0000FBF8`）。主线关闭 IOMMU 时同样忽略失败继续往下做 | 分页或电源状态不明时保留两段引用、不再写寄存器，等设备重新启动 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:926]` |
| VEPU121 的链排在 jpegd 之后、下电在它之前 | 日志按接入次序可读；下电按上电的反序；四核经公共段与低速段、rkjpegd 经公共段，两者互不依赖 | 接在 VDPU121 之后、编码之前 | — |
| 资源表没有八路 jpege 中断时四核的链整条不执行 | 认领与清除八路中断做不到：上电并打开屏蔽之后中断无人认领、电平线保持。与 vdec1、VDPU121、rkjpegd 同一判据；四核共用一条前置条件、原因行只写第一次，计数在链文件内 | 不查中断路数，仍然上电 | — |
