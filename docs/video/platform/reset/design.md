# 复位的设计

本文件写 vdec0 的软复位与硬复位的步骤表、复位之后重新打开 IOMMU 分页的时机、复位序列与上电序列的衔接，以及这些选择的理由。寄存器、位与 Linux 的做法见 [platform.md](platform.md)。

## 概述

复位把一个解码核带回可编程的初始状态。vdec0 用两条路径：

| 路径 | 什么时候用 | 复位范围 | 复位之后 |
|---|---|---|---|
| 软复位 | 上电链第 4 步（每次上电都执行）；视频引擎的单引擎复位的第一步（随后接硬复位，见[超时与单引擎复位](../../engine/engine-reset/design.md)） | function 段的寄存器 | 重新写入寄存器即可，IOMMU 的分页不动 |
| 硬复位 | 解码核的状态不可信时；上电链在打开分页之前用它把整个单元带回初始状态 | `PD_RKVDEC0` 的整个单元，含两组 IOMMU | 重新打开两组 IOMMU 的分页 |

- 硬复位一律走复位线，不调用固件服务（"设计选择"一节）。
- 两条步骤表都由纯函数生成，与上电、下电共用执行器 `RkgVidSeqRun` 与步骤表结构 `RKG_VID_SEQ_STEP`（`driver/video_seq_calc.h`）。执行器的寄存器分组增加"vdec0 窗口"一组（`RKG_VID_SP_VDEC0`，偏移按窗口基址算），该组的读写回调只在"能否访问"判定通过之后提供。
- AV1 没有软复位寄存器，只有一条路径：复位线加 PMU 的总线空闲握手，见"AV1 的复位"一节（表在 `driver/video_av1_calc.h`）。
- 编码核（VEPU580）有两条路径：寄存器里的软复位（控制段 `0x014` 起）与 CRU 的复位线。两条都只用在出错之后（复位入口与探测模式 2），上电链不做软复位。复位分两段：先软复位，安全清除在约 5 µs 内没有完成不算失败、写完软复位的其余各笔，再拉复位线；随后重新打开它的两组 IOMMU 分页，见"编码核的复位"一节（表在 `driver/video_venc_calc.h`）。
- vdec1 与 vdec0 同为 VDPU381 族，也是两条路径：软复位与 CRU 的复位线；复位入口先软复位，上电链与探测模式 2 等不到就绪位才拉复位线，引擎复位（出错之后）一律拉复位线，已打开分页的组关闭之后再重新打开两组分页，见"vdec1 的复位"一节（表在 `driver/video_vdec1_calc.h`）。
- VDPU121 与 vdec0 同为 VDPU2 族，也是两条路径：软复位寄存器 `0x4E8` 与 `SOFTRST_CON(44)` 的 `A_VPU`、`H_VPU`；复位入口先软复位、等不到就拉复位线，随后关闭已打开的分页并重新打开它的一组分页，见"VDPU121 的复位"一节（表在 `driver/video_v121_calc.h`）。
- 执行器的轮询点每 1 µs 读一次、超时 10 ms，与上电序列相同；命令重发的次数上限见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)。
- 序列在 `PASSIVE_LEVEL` 执行，调用者持 `CtlLock`；每个写 vdec0 窗口的步骤之前写一行 `D` 级日志并调用 `GpuLogPersist` 落盘，理由与上电序列相同：写错时整机可能停止响应，日志文件的最后一行是出错前的步骤。

## 复位之前的条件

两条序列都在下列条件全部成立之后才开始。任一项不成立时不写任何寄存器，按失败处理：

1. "能否上电"判定通过，并且上电序列已经完成。
2. 重读快照，"能否访问"判定通过：两个域已上电，总线已撤出空闲，vdec0 的门控已打开，复位线已撤销。
3. vdec0 窗口已映射（资源表认出 vdec0，`RkgVidCalcWinFromRes` 返回 1）。

## 软复位的步骤表

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 清中断与状态位：function 段 `0x380` ← 0 | `0x00000000` | —（不读回，见本节第 4 条） |
| 2 | 启动软复位：function 段 `0x2C` ← bit20，整字直写 | `0x00100000` | — |
| 3 | 延时 5 µs | — | — |
| 4 | 等软复位就绪：读 function 段 `0x380` | — | bit9 为 1，超时 10 ms |
| 5 | 清就绪位与中断：function 段 `0x380` ← 0 | `0x00000000` | —（不读回） |

- 第 1 步先清掉上一次留下的中断与就绪位。厂商驱动在复位之前同样先写 `0x380` 为 0（关中断）`[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1459、:1479]`。
- 第 2 步整字直写，不读改写：厂商驱动的写法就是整字写 bit20 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1840]`。
- 第 4 步等不到 bit9 时按失败处理，不再执行第 5 步。厂商驱动此时只写一行错误日志，仍写 `0x380` 为 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1842-1845]`。本项目停在失败点，避免把"软复位没有完成"视为完成。
- 写 `0x380` 为 0 之后不读回核对：这一寄存器的状态位由硬件随时改写，读出非 0 不代表写入没有生效。清源是否成功由第 4 步的读数与后续的读寄存器确认。
- 软复位之后 IOMMU 的分页不动：软复位只写 function 段的两个偏移，IOMMU 在窗口的 `+0x700` 与 `+0x740` `[推断]`。开发板上的现象与此一致：一次页错误之后连做七次软复位，两组 IOMMU 再没有报任何中断，此后每个作业都以硬件超时结束。因此软复位不能单独用来从页错误或作业出错中恢复。

## 硬复位的步骤表

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 清中断与状态位：function 段 `0x380` ← 0 | `0x00000000` | —（不读回） |
| 2 | 拉住五根复位线：`SOFTRST_CON(40)` ← 写使能与复位位 | `0x03980398` | 读回 bit3、4、7、8、9 为 1 |
| 3 | 延时 5 µs | — | — |
| 4 | 撤销五根复位线：`SOFTRST_CON(40)` ← 只写写使能 | `0x03980000` | 读回 bit3、4、7、8、9 为 0 |

- 第 2、4 步都是整字直写，写使能（高 16 位）覆盖 bit3、4、7、8、9，不读改写，也不改同一寄存器里的 bit2（`A_RKVDEC_CCU`）：CCU 的复位不归本模块。写使能与写值的对应关系同 Linux 的软复位协议 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/softrst.c:37-38、:69-70]`。
- 五根复位线与设备树的 `video_a`、`video_h`、`video_core`、`video_cabac`、`video_hevc_cabac` 一一对应 `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:420-428]`。
- 不写 PMU 的总线空闲请求，不复位 BIU 的两位（bit5、bit6）：理由见"设计选择"。
- 第 4 步之后 IOMMU 的设置不再可信，必须重新打开分页，见下一节。
- 硬复位之后不单独读产品号核对：本次复位的读写通路由"重新打开分页"第 1 步的 `STATUS` 读确认，读出 `0xFFFFFFFF` 时按失败处理。

## 复位之后重新打开分页

| 复位 | 是否重新打开分页 | 依据 |
|---|---|---|
| 软复位 | 否 | IOMMU 的寄存器不在软复位写的两个偏移内 `[推断]` |
| 硬复位 | 是，两组各一次，先组 0 后组 1 | 复位线覆盖整个单元的总线接口，厂商驱动复位之后一律重新打开 IOMMU `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:719]` |

硬复位之后到重新打开分页之前的顺序固定：

1. 把 `0x380` 读一次，确认解码核已退出复位（读数为 `0xFFFFFFFF` 时按失败处理）。这一步由执行器的读并比较操作完成。
2. 按[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"打开分页"步骤表打开两组分页，写进同一张空页目录的地址。
3. 重新打开之后读两组 `STATUS`，bit0 为 1 即分页已打开。

- 空页目录在 vdec0 窗口识别成功之后第一次需要时分配，拆除设备时释放；分配与写合并映射按 [GPU 页表与分页操作的设计](../../../kmd/memory/page-tables/design.md) 的预留区叶表一节，清零之后只做 `dsb sy`、不做 DC 清理，见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"空页目录"一节。
- 打开分页时把 `INT_MASK` 固定写 0：本次不接收视频中断，ISR 也不会读没有打开中断的单元。页错误与总线错两位由上电链的最后一步在置"视频在运行"之后打开，打开分页不写 3，见[中断分派的设计](../interrupts/design.md)的"屏蔽与标志的先后"。

## 失败处理

| 失败位置 | 处理 |
|---|---|
| 复位之前的条件 | 不写任何寄存器，写一行原因（项、寄存器组、偏移与读数），返回 `STATUS_DEVICE_NOT_READY` |
| 软复位第 1～5 步 | 停在失败步，写一行 `E`（步号、窗口偏移、期望值与最后读数），不重试 |
| 硬复位第 1～4 步 | 停在失败步，写一行 `E`；复位线已拉住时先撤销（第 4 步的写值再写一次），再按失败返回 |
| 重新打开分页 | 按已打开的分组倒序关闭分页，写一行 `E`，视频状态记为"失效" |

- 失败之后整条上电链按已执行的步骤倒序关闭视频（关闭分页、下电），GPU 不受影响。
- 复位线拉住时撤销失败，状态同样记为"失效"：整机可能停止响应，不再继续访问视频单元。

## AV1 的复位

AV1 解码单元（VDPU981）没有软复位寄存器，复位走厂商的写法：请求总线空闲，拉住两根复位线，5 µs 后撤销，撤销空闲请求。步骤表 `RkgVidAv1SeqRst` 在 `driver/video_av1_calc.h`，与 vdec0 的表共用执行器 `RkgVidSeqRun` 与步骤结构；PMU 与 CRU 的偏移与位见 [platform.md](../power-clock/platform.md) 的 AV1 复位位一节。

### 复位之前的条件

1. "能否为 AV1 上电"判定通过，并且 AV1 的上电表已经完成（见[电源域与时钟的设计](../power-clock/design.md)的 AV1 一节）。
2. 重读快照，"能否访问 AV1"判定通过：`PD_AV1` 已上电，总线已撤出空闲，六个门控已打开，四根复位线已撤销。

### 步骤表

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 请求 `PD_AV1` 总线空闲 | `0x10C` ← `0x02000200` | 等 `0x118` bit9 为 1，再等 `0x120` bit9 为 1，各 10 ms |
| 2 | 拉住两根复位线 | `SOFTRST_CON(68)` ← `0x00240024` | 读回 bit2、bit5 为 1 |
| 3 | 延时 5 µs | — | — |
| 4 | 撤销两根复位线 | `SOFTRST_CON(68)` ← `0x00240000` | 读回 bit2、bit5 为 0 |
| 5 | 撤销空闲请求 | `0x10C` ← `0x02000000` | — |
| 6 | 等撤出 | — | 等 `0x118` bit9 为 0，再等 `0x120` bit9 为 0，各 10 ms |

- 共 9 个子步。拉住的两根是 bit2（`A_AV1`，设备树 `video_a`）与 bit5（`P_AV1`，设备树 `video_h`），写使能只覆盖这两位；BIU 的 bit1、bit4 不拉（"设计选择"一节）。
- 第 2、4 步整字直写，写使能（高 16 位）与写值的对应关系同 vdec0 硬复位的两笔。
- 第 1、5、6 步的握手与上电、下电表的同一结构；第 6 步等不到撤出时按失败处理，不重试。
- 复位之后 VSI IOMMU 的分页要关闭再打开，随后清 VSI 的 `0x384`。复位入口 `RkgVidAv1Reset` 接在表后执行，次序见下一节。

### 复位入口

`RkgVidAv1Reset`（`driver/video_av1_hw.c`）是 AV1 的唯一复位入口，次序固定：

1. 重读快照，"能否访问 AV1"判定不通过时不写任何寄存器，返回 `STATUS_DEVICE_NOT_READY`。
2. 进入时"AV1 在运行"为真则经同步例程清标志：复位表拉住复位线的 5 µs 之内与 VSI 关闭分页之后，ISR 都不得读两块窗口。
3. 复位表（上一节），第 2～4 步失败时表内先按第 4 步的写值撤销一次，不留单元在复位保持；第 1～4 步失败时再按第 5 步的写值撤销空闲请求，不留 `PD_AV1` 的空闲请求挂着。
4. 读 swreg0 核对不为 0 与 `0xFFFFFFFF`：复位没有把单元带回可编程状态时按失败处理。
5. 写 swreg1 ← 0（启动与中断状态清零）。
6. 关闭 VSI 分页（`0x388` ← 0），再用设备级空目录重新打开：复位线覆盖整个单元的总线接口，分页状态随之作废。空目录在第一次需要时分配，拆除设备时释放，写法与 vdec0 的空页目录相同。
7. 清 VSI 的 `0x384`：打开分页之前残留的中断状态作废，保持"标志为真时分页必已打开且 `0x384` 已清"的不变量。
8. 进入时标志为真且全部成功时经同步例程把标志置回。

调用点：

- 整卡复位与慢复位：按引擎循环，AV1 在运行时由引擎 1 自己的复位体调用（见"整卡复位"一节）；AV1 没上电时不写任何寄存器，只清引擎 1 的队列。节点 1 自己的单引擎复位不动 AV1：两个单元的复位线互相独立。整卡复位那一条不持 `CtlLock`，独占由整卡复位的硬件闸门保证。
- 探测单元 2 的模式 2：持 `CtlLock`，进入时"AV1 在运行"为假，全程不置标志；失败点按探测的失败阶段出参。
- 节点 2 的每作业超时、页错误与系统的 `ResetEngine node 2`：`vid_reset.c` 的复位体 `vidRecoverRun` 先清引擎 1 的队列（被中止的作业按失败上报），再调同一入口；调用时持 `CtlLock`，进入时"AV1 在运行"为真，复位成功之后标志置回。

### 失败处理

| 失败位置 | 处理 |
|---|---|
| 复位之前的条件 | 不写任何寄存器，写一行原因（项、寄存器组、偏移与读数），返回 `STATUS_DEVICE_NOT_READY` |
| 步骤表第 1～6 步 | 停在失败步，写一行 `E`（步号、寄存器偏移、期望值与最后读数），不重试；复位线已拉住时入口先按第 4 步的写值撤销一次；第 1～4 步失败时（第 5 步没有执行）再按第 5 步的写值撤销空闲请求，不等撤出，之后返回 |
| 复位之后的 swreg0 核对 | 写一行原因（项、解码器窗口偏移与读数），不写 swreg1、不打开分页，按失败返回 |
| VSI 重新打开分页 | 先写 `0x388` ← 0 关掉分页，写一行 `E`，按失败返回 |
| 设备级空 VSI 目录的表页分配 | 分页保持关闭，按分配器的状态返回；不标"失效"，下一次复位或上电重试 |

- 复位表、swreg0 核对与 VSI 打开分页失败时 AV1 标为"失效"，保持"AV1 在运行"为假，本次加载期间不再为 AV1 上电（上电链与下电链的入口按失效状态拒绝）；vdec0 与 GPU 不受影响。表页分配失败是主机的资源问题，不标"失效"。
- 复位失败不反序下电：对状态不明的单元少写为妙，电源状态由下一次"能否为 AV1 上电"的判定核对（与探测的口径相同）。
- 模式 2 的探测在复位失败之后不读寄存器，仍然执行两条下电表。

## 编码核的复位

VEPU580 两核各有一条经 CRU 复位线的复位路径，本节写它。编码核另有一个寄存器里的软复位（窗口偏移 `0x014` 起的三笔，厂商驱动的安全复位），它与复位线是两条路径：软复位只把该核带回可编程的初始状态，不动电源域、不动门控、不动两组 IOMMU 的分页。复位线的步骤表 `RkgVidVenc0SeqRst`、`RkgVidVenc1SeqRst` 在 `driver/video_venc_calc.h`，与 vdec0 的表共用执行器 `RkgVidSeqRun` 与步骤结构；偏移与位见 [platform.md](../power-clock/platform.md) 的"编码核的复位位"一节。

### 复位之前的条件

两条序列都在下列条件全部成立之后才开始。任一项不成立时不写任何寄存器，按失败处理：

1. 该核的上电表已经完成（核 1 另要求核 0 已上电，见[电源域与时钟的设计](../power-clock/design.md)的编码核一节）。
2. 重读快照，"能否访问编码核 0"（核 1 为"能否访问编码核 1"）判定通过。

### 步骤表

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 拉住 A、H、CORE 三根复位线 | `SOFTRST_CON(47)` ← `0x00700070`（核 1 为 `SOFTRST_CON(48)`） | 读回 bit4～6 为 1 |
| 2 | 延时 5 µs | — | — |
| 3 | 撤销三根复位线 | `SOFTRST_CON(47)` ← `0x00700000` | 读回 bit4～6 为 0 |

- 共 3 个子步。写使能只覆盖 bit4～6（`H_RKVENC0`、`A_RKVENC0`、`RKVENC0_CORE`）；整字直写，不读改写，同一寄存器里的其他位不变。
- BIU 的两根（bit2、bit3）不拉：设备树为 rkvenc0、rkvenc1 只列 `video_a`、`video_h`、`video_core` 三根，厂商驱动也只拉设备树列出的三根 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2474-2480]`。
- 不发 PMU 的总线空闲请求：设备树的编码核节点带 `rockchip,skip-pmu-idle-request`，厂商驱动在这种情况下不写 PMU `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.h:823-829]`。
- 复位线覆盖本核的整个单元，含它的两组 IOMMU 接口。两组 IOMMU 的页目录与分组状态是否随之作废未确认；vdec0 的硬复位之后两组分页一律重开，本入口照同一做法 [推断]；本表只写复位线，复位入口在表之后重新打开两组分页，见"复位入口"一节。编码核的 IOMMU 与 vdec0 同为第 2 版，读写序列见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)。
- 入口 `RkgVidVencSeqReset` 失败时补写一次撤销（第 3 步的写值），不留单元在复位保持，与 AV1 的同一做法。

### 失败处理

| 失败位置 | 处理 |
|---|---|
| 复位之前的条件 | 不写任何寄存器，写一行原因（项、寄存器组、偏移与读数） |
| 步骤表第 1～3 步 | 停在失败步，写一行 `E`（步号、寄存器偏移、期望值与最后读数），不重试 |
| 撤销的一笔也失败 | 状态记为"失效"，本次加载期间不再访问编码核 |
| 复位入口的软复位等不到 bit2 | 不算失败：软复位的其余子步照样执行，写一行 `W` 原因（只写第一次，之后计数），接着做 CRU 复位 |
| 复位入口的软复位（第 3 步以外）与 CRU 复位表 | 停在失败步，写一行 `E`；编码标为失效（下一节） |
| 复位入口读 `0x000` 的核对 | 写一行原因（项、编码核窗口偏移与读数），不打开分页，编码标为失效 |
| 复位入口关闭或打开两组分页 | 写一行 `E`（组号、步号、偏移、期望值与最后读数），编码标为失效 |
| 复位入口两组 `INT_MASK` 写 3 | 把两组屏蔽写回 0、清"编码在运行"，编码标为失效 |

- 复位失败不反序下电：对状态不明的单元少写为妙，电源状态由下一次"能否为编码核 1 上电"（核 0 为"能否为编码单元上电"）的判定核对。
- 编码标为失效之后，上电链与复位入口都按失效状态拒绝：上电链写一行 `W` 之后整条不执行（跳过原因 2），复位入口不写任何寄存器，本次加载期间不再为编码上电，也不再读写编码窗口与它的 IOMMU 组窗口；下电链只执行核 0 的下电表（PMU 与 CRU，"编码在运行"为真时连它也不执行）。vdec0、AV1 与 GPU 不受影响。

### 软复位的步骤表

编码核的软复位写编码核窗口控制段的四处寄存器：`0x014` 是清除请求（1 = 安全清除、2 = 启动前的准备、0 = 空闲），`0x024` 是中断屏蔽（位为 1 表示屏蔽），`0x028` 是中断清除（写 1 清），`0x02C` 是状态（bit2 是安全清除完成）。步骤表 `RkgVidVencSeqSoftRst` 在 `driver/video_venc_calc.h`，由执行器 `RkgVidSeqRunPolls` 执行，两个核共用同一张表（窗口由调用者按核选）。

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 屏蔽全部中断 | `0x024` ← `0x000003FF` | 不读回 |
| 2 | 请求安全清除 | `0x014` ← 1 | 不读回 |
| 3 | 等安全清除完成 | — | 读 `0x02C` 的 bit2 为 1，每 1 µs 读一次，最多 5 次；等不到不算失败，接着执行第 4 步 |
| 4 | 启动前的准备 | `0x014` ← 2 | 不读回 |
| 5 | 延时 5 µs | — | — |
| 6 | 回到空闲 | `0x014` ← 0 | 不读回 |
| 7 | 清全部中断 | `0x028` ← `0xFFFFFFFF` | 不读回 |
| 8 | 清状态 | `0x02C` ← 0 | 不读回 |

- 写序与写值与厂商的 `rkvenc_soft_reset` 逐笔相同：`int_mask_base` ← `0x3FF`、`enc_clr_base` ← 1、以 `readl_relaxed_poll_timeout` 等 `int_sta_base` 的 `RKVENC_SCLR_DONE_STA`（bit2，上限 5 µs）、`enc_clr_base` ← 2、`udelay(5)`、`enc_clr_base` ← 0、`int_clr_base` ← `0xFFFFFFFF`、`int_sta_base` ← 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2427-2451]`。RK3588 的编码核节点是 `rockchip,rkv-encoder-v2-core`，用 `rkvenc_ccu_data`，寄存器表是 `rkvenc_v2_hw_info`：`enc_clr_base` = `0x0014`、`int_mask_base` = `0x0024`、`int_clr_base` = `0x0028`、`int_sta_base` = `0x002c` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:360、:421-425、:2814-2820、:2866-2869]`。
- 第 3 步的上限照厂商取约 5 µs（5 次读、每次之间 1 µs）。厂商在超时时只打一行 `safe reset failed`，第 4～8 步照样执行，返回值交给 `rkvenc_reset` 决定是否拉复位线；本表同样执行完八个子步，结果分三种：完成（bit2 置起）、超时（bit2 没有置起，八个子步仍都执行）、失败（第 3 步以外的子步，六笔写不读回，实际不会出现）。超时时第 3 步的读数与轮询次数留给调用者写原因行。
- 开发板实测：刚上电、没有作业的编码核请求安全清除之后 `0x02C` 恒为 `0x00000000`，1000 次轮询 bit2 都不置起。因此上电链不做软复位（见[电源域与时钟的设计](../power-clock/design.md)的"编码核 0 的上电链"），软复位只在出错之后执行。
- 六笔写不读回核对：这几处的读回语义没有资料（中断屏蔽与中断清除是写 1 清的类型），清源是否生效由第 3 步的读数与之后的读核对。
- 软复位不发 PMU 的总线空闲请求：设备树给编码核带 `rockchip,skip-pmu-idle-request`，与复位线的做法相同，见本节第 3 条。
- 软复位不补写、不回退：它只写控制段的四处寄存器，没有要撤销的寄存器；失败或超时的点由执行器填进 `RKG_VID_SEQ_FAIL`（步号、寄存器偏移、期望值、最后读数与轮询次数）。
- 软复位只把该核带回可编程的初始状态，不动电源域、门控与两组 IOMMU 的分页。超时时由调用者（复位入口、探测模式 2）接着拉该核的复位线，见下面的"复位入口"一节。

### 复位入口

`RkgVidVencReset`（`driver/video_venc_hw.c`）是编码核 0 的复位入口，前半段的步骤由 `RkgVidVencRstRun`（`driver/video_venc_calc.h`）经执行器走完。次序固定：

| 步 | 动作 | 不通过或失败之后 |
|---|---|---|
| 1 | 核对编码核 0 的两块窗口已映射，编码不是失效状态 | 不写任何寄存器，返回 `STATUS_DEVICE_NOT_READY`，写一行原因（窗口地址或编码单元的 `State`） |
| 2 | 重读快照，"能否访问编码核 0"判定 | 不写任何寄存器，返回 `STATUS_DEVICE_NOT_READY`，原因行写判定项、寄存器组、偏移与读数 |
| 3 | 取设备级的空页目录（与 vdec0 共用；第一次需要时分配） | 不写任何寄存器，编码保持复位之前的分页，电源状态与失效状态都不动，按分配器的状态返回 |
| 4 | 先屏蔽：两组 `INT_MASK` ← 0、`0x020` ← 0、`0x024` ← `0x3FF`（下电链的头四笔），随后进入时"编码在运行"为真则经同步例程清标志 | 屏蔽写不进去时不清标志（ISR 继续认领并清源），编码标为失效，不再往下写；清标志不失败（例程取不到时直接清） |
| 5 | 软复位（上一节的 8 个子步） | 第 3 步等不到 bit2（约 5 µs）不算失败：八个子步都执行完，写一行 `W` 原因（只写第一次），进第 6 步；第 3 步以外的子步失败按失败，编码标为失效 |
| 6 | 只在第 5 步超时时：CRU 复位（A、H、CORE 三根复位线，5 µs，不写 PMU） | 停在失败步，编码标为失效 |
| 7 | 读 `0x000` 与 `0x02C`，核对 `0x000` 不为 0 与 `0xFFFFFFFF`（`0x02C` 只进结果行） | 编码标为失效 |
| 8 | 两组重新打开分页，指向设备级的空页目录（先组 0 后组 1，打开表先清未处理的页错误、分页仍开着时才进停顿），不先关闭；随后读两组的 `STATUS` | 编码标为失效 |
| 9 | 进入时标志为真：经同步例程置回标志，随后两组 `INT_MASK` ← 3 | 屏蔽写 3 失败时把两组屏蔽写回 0、清标志、编码标为失效 |

- 第 5、6 步是两段：软复位只写编码窗口控制段的四处寄存器，等不到 `0x02C` 的 bit2 说明安全清除没有完成，软复位仍写完其余各笔，再拉复位线。厂商的 `rkvenc_reset` 先调 `rkvenc_soft_reset`，它返回超时且三根复位线都在时打 `soft reset timeout, use cru reset`，再拉复位线，本驱动与它同一取舍 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2427-2482]`。软复位的超时只是"改走 CRU 复位"的条件，复位入口的成败取第 7、8 步的判定。
- 第 6 步只拉设备树列出的 A、H、CORE 三根（`SOFTRST_CON(47)` 的 bit4～6，`SRST_H_RKVENC0`、`SRST_A_RKVENC0`、`SRST_RKVENC0_CORE`；核 1 是 `SOFTRST_CON(48)` 的同三位）`[参考: ext-src/rockchip-kernel-6.1-mpp/arch/arm64/boot/dts/rockchip/rk3588s.dtsi:4926-4928][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:485-497]`。厂商在拉复位线前后各调一次 `mpp_pmu_idle_request`，设备树的编码核节点带 `rockchip,skip-pmu-idle-request` 时它直接返回 0，不写 PMU；本驱动因此不写 PMU `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2471-2481]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.h:823-829]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2174]`。
- 日志：软复位超时的原因行是 `video: venc0 reset: the safe clear did not complete (0x02c bit2 never set, last 0x<读数> after <n> polls of 1 us); the soft reset wrote its remaining steps and the cru reset of the a, h and core lines follows (first time; later ones are only counted)`（`W`，复位入口与探测模式 2 共用一个计数，只写第一次）。完成行是 `video: venc reset done: hwid 0x<0x000>, status 0x<0x02C>, group 0 status 0x<读数>, group 1 status 0x<读数>, cru <0|1> (safe clear misses <次数>), paging reopened on both groups (dte 0x<编码>, running <0|1>)`；失败行 `video: venc reset failed at stage <n> (cru <0|1>, hwid 0x<读数>, status 0x<读数>): …` 带复位之后读到的 `0x000` 与 `0x02C`（没有读到时为 0）。
- 第 7、8 步一律执行，与走了哪条路径无关：复位线覆盖整个单元的总线接口，复位之后页目录地址与分组状态不再可信，两组分页必须重新打开；软复位之后也重开，入口只有一条路径，行为的差异少一处；软复位是否让两组 IOMMU 的寄存器回到初值没有资料 [推断]。
- 重开之后两组指向设备级的空页目录，任何访问都触发页错误，这是预期的保护：编码节点的作业在启动时把两组切到本进程的影子目录（[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"切换页目录"），复位之后第一次启动仍然切换。
- 第 9 步的先后与上电链第 9、10 步相同：打开分页的第 6 子步把两组 `INT_MASK` 写死为 0，置"编码在运行"之前屏蔽必须为 0（这段时间到来的中断没有认领者），置好之后才写 3，见[中断分派的设计](../interrupts/design.md)的编码核一节。
- 第 4 步先屏蔽、后清标志，与下电链同一次序：反过来时，清标志之后、屏蔽之前到来的电平中断没有认领者。厂商的软复位第一笔同样是 `0x024` ← `0x3FF` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2427-2503]`。此后每一个失败出口两组屏蔽都保持为 0：软复位第 1 笔再写一次 `0x024` ← `0x3FF`，重新打开分页的第 6 子步再写 `INT_MASK` ← 0。
- 进入时"编码在运行"为假则全程不置标志，第 9 步不写屏蔽：单元没有作业、也没有要恢复的中断上报。
- 开发板实测：编码核 0 上电后探测模式 1 读到 `0x000` = `0x50603312`、两组 `STATUS` = `0x00000018`，请求安全清除之后 `0x02C` 恒为 `0x00000000`。CRU 复位与复位之后重新打开分页还没有板上证据，第一次走到时按"整机可能停止响应"处理（见 [testing.md](testing.md)）。

#### 编码核 1 的复位入口

`RkgVidVenc1Reset`（`driver/video_venc_hw.c`）是编码核 1 的复位入口，与核 0 的入口同一次序（上表第 1～9 步），换掉的是核 1 的窗口、单元、两组 IOMMU 与复位线：`RkgVidVencCanAccess1` 做访问判定，软复位写核 1 窗口的控制段，CRU 复位拉 `SOFTRST_CON(48)` 的 A、H、CORE 三根，重新打开分页指向同一张设备级空页目录。前半段由 `RkgVidVencRstRunCore` 按核号走；`RkgVidVencRstRun` 是核 0 的那一条（同一函数，核号为 0）。

- 调用点是编码核 1 的上电链（每次都执行）与接入后的引擎复位体。核 1 刚上电、没有作业，安全清除不会完成（与核 0 的板上实测同一现象），上电链这一趟总走核 1 的 CRU 复位。
- 失败只把核 1 标为失效（`RKG_VID_ST_BROKEN`）：本次加载期间不再为核 1 上电，也不再读写核 1 的窗口与它的 IOMMU 组窗口。编码核 0、vdec0 与 AV1 的门控、电源位、分页与标志不受影响。
- 日志的行文与核 0 同形，行首与序列名换成 `venc1`（`venc1 reset refused`、`venc1 reset start`、`venc1-soft-reset`、`venc1-cru-reset`、`venc1-iommu-on`/`-off`、`venc1 reset done`/`failed`）。


### 整卡复位

整卡复位（`RKG_VID_RST_WHY_ADAPTER`）与慢复位按引擎循环（`vid_reset.c` 的 `RkgVidTdrReset`、`RkgVidSlowReset`），每个在运行的引擎走它自己的复位体，三个视频单元各复位自己：

| 引擎 | 单元 | 写的寄存器 | 由谁做 |
|---|---|---|---|
| 0 | vdec0 | `SOFTRST_CON(40)` 的五根复位线，随后两组分页重新打开 | 复位体 `vidRecoverRun` 经引擎 0 的描述调 `RkgVidReset`（`driver/video_hw.c`） |
| 1 | AV1 | `SOFTRST_CON(68)` 的两根，随后 VSI 分页关闭再打开 | 复位体 `vidRecoverRun` 经引擎 1 的描述调 `RkgVidAv1Reset` |
| 2 | 编码核 0 | 软复位的控制段，必要时 `SOFTRST_CON(47)` 的三根；随后它的两组分页重新打开 | 复位体 `vidRecoverRun` 经引擎 2 的描述调 `RkgVidVencReset`（`driver/video_venc_hw.c`） |

- 判据只看这个引擎自己：它的计时器与工作项建立过、单元在运行（纯函数 `RkgVidAdapterPlan`）。不在运行的单元一笔寄存器都不写，只清它的队列。
- 三个单元的复位互不依赖：vdec0 不在运行或复位失败时，编码核 0 照样复位；编码的复位失败只把编码标为失效，vdec0 与 AV1 的复位结果、日志行与分页不变。三个单元的复位线互相独立。
- 复位体先停本引擎的队列（被复位掉的作业按失败上报完成），再复位单元、清"等复位"、推队列，与单引擎复位是同一段代码；经本引擎的 `VidResetRun` 互斥，本引擎的复位工作项正在复位时这一次并进那一次。
- 整卡复位那一条不持 `CtlLock`，独占由整卡复位的 `HwGate` 保证；编码的入口只写自己的窗口与 `SOFTRST_CON(47)`。

### 探测模式 2 的复位与分页

单元 3、4 的探测模式 2 在"能否访问编码核 0/1"判定通过之后依次执行：软复位（`RkgVidVencSeqSoftReset`）→ 安全清除等不到时该核的 CRU 复位（`RkgVidVencSeqReset`，核 0 拉 `SOFTRST_CON(47)`、核 1 拉 `SOFTRST_CON(48)` 的 A、H、CORE 三根）→ 用设备级的空页目录打开该核的两组分页（`RkgVidMmuOnRunBank`，`RkgVidVencMmuBank`）→ 读编码核的 `0x000`、`0x02C` 与两组 IOMMU 的 `DTE_ADDR`、`STATUS` → 关闭该核的两组分页（`RkgVidMmuOffRunBank`，先组 1 后组 0）→ 下电（单元 4 反序）。两段由 `RkgVidVencMode2Run` 串起来，复位段失败时后一段不执行。

- 复位段与复位入口同一取舍：软复位超时不算失败，写一行 `W` 原因（与复位入口共用计数，只写第一次），接着做 CRU 复位。复位之后的结果就是随后读数行里的 `0x02C` 与两组 `STATUS`；完成行是 `video: venc<k> reset done (cru <0|1>, safe clear misses <次数>); paging opened on both groups (dte 0x<编码>)`。
- 开发板实测：编码核刚上电时 `0x02C` 恒为 `0x00000000`，模式 2 的软复位等不到 bit2；按上一条它接着走 CRU 复位，不再在 `stage 7 (reset) step 3` 失败。

- 空页目录与 vdec0 共用同一张：没有分配过时按同一入口分配（`video_hw.c` 的 `RkgVidMmuDirDte`）。分配失败时一笔寄存器都不写，`FailStage` 为 8（IOMMU），`FailStep` 为 0。
- 复位段的失败（软复位第 3 步以外的子步，或 CRU 复位表）记在 `FailStage` 7、打开或关闭分页的失败记在 `FailStage` 8；`FailStep`、`FailOffset` 按各自的步骤表（见 [diagnostics/reference.md](../diagnostics/reference.md) 的 `FailStage` 一表）。
- 关闭分页失败时仍然执行该核的下电表：这次上电由探测自己做、探测结束之后没有别的使用者，分页状态不明时更要断电；该核标为失效，以后不再上电，出参记为分页阶段。编码核不取 `PD_VDPU` 的公共段与低速段，下电表切断的是它自己的 `PD_VENC0` 与 `PD_VENC1`（单元 4 先核 1、再核 0），别的单元不受影响。下电随后也失败时出参保留分页阶段，下电的失败另写它自己的原因行。
- 模式 2 打开分页之后不建上下文，也不映射任何页：读写的是同一张全部无效的空页目录，任何访问都触发页错误，这是预期的保护。
- 模式 2 的 CRU 复位与之后打开分页还没有板上证据，第一次走到时按"停下时整机可能停止响应"处理（见 [testing.md](testing.md)）。

## vdec1 的复位

第二个解码核与 vdec0 同为 VDPU381 族：软复位寄存器与就绪位在 vdec1 窗口内的偏移与 vdec0 相同（布局相同，function 段在窗口 `0xFDC48000` 的 `+0x100` 起），另外还有一条经 `SOFTRST_CON(41)` 复位线的 CRU 复位。两张步骤表 `RkgVidVdec1SeqSoftRst`、`RkgVidVdec1SeqCruRst` 在 `driver/video_vdec1_calc.h`，与 vdec0 的表共用执行器 `RkgVidSeqRun` 与步骤结构；偏移与位见 [platform.md](../power-clock/platform.md) 的"vdec1 的复位位"一节。两张表的调用点是复位入口 `RkgVidVdec1Reset`（见下面"复位入口"一节）；上电链与探测模式 2 经复位入口执行它们。

### 复位之前的条件

1. 公共段已上电，vdec1 的上电表已经完成（见[电源域与时钟的设计](../power-clock/design.md)的 vdec1 一节）。
2. 重读快照，"能否访问 vdec1"判定通过：`PD_RKVDEC1` 已上电，总线已撤出空闲，九个门控已打开，七根复位线已撤销。

### 软复位的步骤表

软复位只写 vdec1 窗口的两处寄存器，5 个子步，与 vdec0 的软复位表同一张表换窗口（`RKG_VID_SP_VDEC1`）：

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 清上一次留下的中断与就绪位 | `0x480` ← 0 | 不读回 |
| 2 | 启动软复位 | `0x12C` ← `0x00100000`（bit20） | 不读回 |
| 3 | 延时 5 µs | — | — |
| 4 | 等软复位就绪 | — | 读 `0x480` 的 bit9 为 1，超时 10 ms |
| 5 | 清就绪位与中断 | `0x480` ← 0 | 不读回 |

- 第 4 步等不到 bit9 时按失败返回，不执行第 5 步；失败点由执行器填进 `RKG_VID_SEQ_FAIL`（步号、窗口内偏移、期望的位与最后读数），调用者写一行原因。软复位不补写、不回退：它只写这两处寄存器，没有要撤销的寄存器（与 vdec0 的同一做法）。
- 软复位只把该核带回可编程的初始状态，不动电源域、门控与两组 IOMMU 的分页：IOMMU 的寄存器不在软复位写的两个偏移内。

### CRU 复位的步骤表

CRU 复位拉住与释放 `SOFTRST_CON(41)` 的五根复位线，3 个子步（拉住、延时、撤销），写法与编码核的复位线同一套（不做 PMU 的总线空闲请求）：

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 拉住五根复位线 | `SOFTRST_CON(41)` ← `0x01CC01CC` | 读回 bit2、3、6、7、8 为 1 |
| 2 | 延时 5 µs | — | — |
| 3 | 撤销五根复位线 | `SOFTRST_CON(41)` ← `0x01CC0000` | 读回五根为 0 |

- 五根是 bit2（`H_RKVDEC1`）、bit3（`A_RKVDEC1`）、bit6（`RKVDEC1_CA`）、bit7（`RKVDEC1_HEVC_CA`）、bit8（`RKVDEC1_CORE`），设备树 `video_h`、`video_a`、`video_cabac`、`video_hevc_cabac`、`video_core` 五根，掩码 `0x01CC`；与 vdec0 硬复位的五根（`SOFTRST_CON(40)` bit3、4、7、8、9，掩码 `0x0398`）同名同位序前移一位。BIU 的两根（bit4、bit5）不拉：设备树没有把它们列进 vdec1 的复位（[platform.md](../power-clock/platform.md) 的"vdec1 的复位位"一节）。
- 写使能只覆盖掩码内的五位，整字直写，不读改写，同一寄存器里的其他位不变；拉住与撤销之间延时 5 µs。
- 入口 `RkgVidVdec1SeqCruReset` 失败时补写一次撤销（第 3 步的写值 `0x01CC0000`），不留单元在复位保持，与编码核、AV1 的同一做法。
- 复位线覆盖整个单元的总线接口，含它的两组 IOMMU；复位之后页目录地址与分组状态不再可信，分页由复位入口关闭再重新打开（见下面"复位入口"一节）[推断]。

### 复位入口

`RkgVidVdec1Reset`（`driver/video_vdec1_hw.c`）是 vdec1 的复位入口。调用点是 vdec1 的上电链（[电源域与时钟的设计](../power-clock/design.md)的"vdec1 的上电链"一节，每次上电都执行）与探测单元 1 的模式 2（[诊断](../diagnostics/reference.md)）；多核调度把节点 1 接成两个引擎之后，引擎的复位体也经它调用。次序固定：

| 段 | 动作 | 失败时 |
|---|---|---|
| 1 | 核对 vdec1 窗口已映射 | 不写任何寄存器，返回 `STATUS_DEVICE_NOT_READY`，写一行原因（窗口的物理地址与映射地址） |
| 2 | 软复位（上面的软复位表，5 子步） | 转第 3 段的 CRU 复位 |
| 3 | 按纯函数 `RkgVidVdec1ResetPlan`（`driver/video_rst_calc.h`）拉 CRU 复位线（上面的 CRU 复位表，3 子步）：用途 `RKG_VID_VDEC1_RST_UP`（上电链、探测模式 2）只在软复位等不到就绪位时拉；用途 `RKG_VID_VDEC1_RST_ERROR`（引擎复位体）一律拉 | 失败时表内已补一笔撤销、复位线不留在拉着；vdec1 标为"失效"，写一行 `E`，返回 `STATUS_IO_DEVICE_ERROR` |
| 4 | 读产品号（function 段偏移 0），核对不为 0 与 `0xFFFFFFFF` | 写一行原因（项、偏移与读数），vdec1 标为"失效"，返回 `STATUS_IO_DEVICE_ERROR` |
| 5 | 取设备级的空页目录（与 vdec0、编码核共用；第一次需要时分配） | 不写任何寄存器，vdec1 的分页保持原样，电源与失效状态都不动，按分配器的状态返回（主机的资源问题，不标"失效"） |
| 6 | 已打开分页的组先关闭（按各组 `STATUS` 的分页位判；刚上电的单元两组都没开，一笔关闭都不写） | 关不掉时分页状态不明：vdec1 标为"失效"，写一行 `E`；调用者不下电、也不放公共段（断电之前还要读它） |
| 7 | 两组重新打开分页指向设备级空页目录（打开表的第 6 子步把 `INT_MASK` 写 0） | 已打开的一组由打开分页的入口倒序关掉；关不掉时同上一段，其余失败 vdec1 标为"失效"，返回 `STATUS_IO_DEVICE_ERROR` |

- 只复位 vdec1 自己，不照厂商把两个核都复位：本驱动不经 CCU（[电源域与时钟的设计](../power-clock/design.md)的 vdec0 一节），两核的复位线互相独立。
- 出错之后（页错误、错误位、硬件超时与软件超时）的复位在软复位之后一律拉 CRU 复位线，与 vdec0 的软复位加硬复位同一做法。厂商驱动在 RK3588 上每次复位都走 CRU 复位（经固件），两核调度时先软复位、再 CRU 复位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1839-1859][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1487-1503、:1591-1597]`。开发板实测：页错误之后只做软复位时，软复位的就绪位仍然置起（`0x380` 读到 `0x00000202`），两组分页重新打开、`STATUS` 回到 `0x00000019`，但 vdec1 上的下一个作业在 26.7 ms 时以 `0x380` = `0x00000023`（硬件超时）结束，一个像素都没有写出。上电链与探测模式 2 的单元刚上电，软复位完成即可，不拉复位线。
- 复位之后不需要补写解码核的寄存器：中断使能、cache 设置与清除、超时阈值（function 段 `0x080`）都由每个作业的启动序列重写（[作业执行与完成的设计](../../engine/jobs/design.md)），两组 IOMMU 由第 6、7 段重新打开、`INT_MASK` 由调用者补写。厂商驱动的上电与复位之后同样不写解码核的寄存器，cache 设置在每次启动时写 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1690-1722、:2055-2072]`。
- CRU 复位表用带 CRU 写前通知的执行器副本 `RkgVidSeqCbCru`：拉住与撤销两笔之前各写一行 `D`（`video: vdec1-cru-reset step <n> cru 0xaa4 <= 0x<值>`）并落盘。
- 不做"能否访问 vdec1"判定：调用者（上电链、探测模式 2 与引擎复位体）已经判定过。
- "vdec1 在运行"为真时进入（引擎复位体；下电链的屏蔽写 0 失败时经停单元进入）：在第 2 段的第一笔复位写之前，先把两组 `INT_MASK` 写 0，再经同步例程清标志。复位保持期间单元的寄存器不可访问，ISR 不得再读窗口；先屏蔽后清标志，屏蔽之前的最后一路中断仍由标志为真的 ISR 认领并清源（与编码核的复位入口同一次序，见[中断分派的设计](../interrupts/design.md)的"屏蔽与标志的先后"）。屏蔽写 0 失败时不复位：vdec1 标为"失效"、标志保留（ISR 仍认领并清源），写一行 `video: vdec1 reset failed before the soft reset: the two interrupt masks could not be written to 0; ...`，返回 `STATUS_IO_DEVICE_ERROR`。复位成功后经同步例程把标志置回；两组 `INT_MASK` 停在打开分页写的 0，由复位体的屏蔽补写写回。进入时标志为假（上电链、探测模式 2、下电链清过标志之后的停单元）时全程不改标志、不写屏蔽。
- 第 2～4、6、7 段的失败都把 vdec1 标为"失效"：本次加载期间不再为 vdec1 上电（上电链按失效状态跳过），直到设备重新启动。
- 每一笔写 vdec1 窗口的寄存器之前写一行 `D` 级日志并落盘；进入时写一行 `I`（用途 `RKG_VID_VDEC1_RST_UP`：`video: vdec1 reset start: soft reset, the cru reset if the ready bit never sets, …`；用途 `RKG_VID_VDEC1_RST_ERROR`：`video: vdec1 reset start (after an error): soft reset, then the cru reset, …`），完成后写一行 `I`：没有拉复位线时 `video: vdec1 soft reset done; paging opened on both groups (dte 0x<地址>)`，拉了时 `video: vdec1 reset done (soft reset <done|timed out>, cru reset done); paging opened on both groups (dte 0x<地址>)`。
- 出参 `Done` 是完成的复位（`RKG_VID_VDEC1_DONE_SOFT`、`RKG_VID_VDEC1_DONE_CRU` 的组合）；引擎复位体按它累加软复位与硬复位两个计数（复位完成一行的 `soft` 与 `hard`）。

## VDPU121 的复位

VDPU121（VDPU2 族的旧格式解码器）有两条路径：寄存器里的软复位与 CRU 的 `A_VPU`、`H_VPU` 两根复位线。两张步骤表 `RkgVidV121SeqSoftRst`、`RkgVidV121SeqCruRst` 在 `driver/video_v121_calc.h`，与其余单元共用执行器 `RkgVidSeqRun` 与步骤结构；偏移与位见 [platform.md](../power-clock/platform.md) 的 VDPU 的复位位一节。

### 复位之前的条件

1. 公共段与低速段已上电，VDPU121 的上电表已经完成。
2. 重读快照，"能否访问 VDPU121"判定通过，通路核对表通过（读 `0x4DC` 不为全 1）。
3. 关闭分页再重新打开之前，已打开分页的组先关闭。

### 软复位的步骤表

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 清启动与时钟门控位 | `0x4E4` ← 0 | 不读回 |
| 2 | 清中断状态 | `0x4DC` ← 0 | 不读回 |
| 3 | 启动软复位 | `0x4E8` ← 1 | 不读回 |
| 4 | 等软复位完成 | — | 读 `0x4E8` 为 0，超时 10 ms |

- 4 个子步。轮询用现有的 `RKG_VID_SEQ_POLL`（上限 10 ms），比厂商的 5 µs 宽，不另加种类；等不到时按失败返回，不补写。
- 软复位只写解码段的三个偏移，不动电源域、门控与 IOMMU 的分页：IOMMU 的寄存器在 `+0x800`，不在这些偏移内。开发板实测（探测模式 2）：软复位前后 `DTE_ADDR` 都是同一值，分页没有被关掉。软复位因此不能单独用来从页错误中恢复。
- 软复位完成得很快：开发板实测（探测模式 2），写 `0x4E8` ← 1 之后连读 10 次，第 1 次就读到 0。作业前的软复位只延时 5 µs、不轮询，依据就是这个读数。

### CRU 复位的步骤表

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 拉住 `A_VPU`、`H_VPU` | `SOFTRST_CON(44)` ← `0x03000300` | 读回 bit8、9 为 1 |
| 2 | 延时 5 µs | — | — |
| 3 | 撤销两根复位线 | `SOFTRST_CON(44)` ← `0x03000000` | 读回 bit8、9 为 0 |

- 3 个子步。写使能只覆盖 bit8、9：不拉 BIU 的三根（bit4～6），也不写同一寄存器里的其余位（bit7、bit10～15 属 JPEG 解码与编码核）。整字直写，不读改写。
- 复位线同时复位同一窗口的 VEPU2 编码段与 AVS+；两者本驱动都不使用，没有副作用。
- 入口 `RkgVidV121SeqCruReset` 在第 1 步或第 3 步失败时补写一次撤销（第 3 步的写值 `0x03000000`），不留单元在复位保持，与 vdec1、编码核、AV1 的同一做法。
- 厂商在软复位失败时拉住 `rst_a`、`rst_h`，延时 5 µs 再撤销，注释写明不能省，否则复位之后 IOMMU 不工作 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_vdpu2.c:637-660]`。
- 复位线覆盖整个单元的总线接口，含它的 IOMMU；复位之后页目录地址与分组状态不再可信，已打开分页的组关闭之后再重新打开它的一组分页（`Groups = 1`，强制复位在前）`[推断]`。

### 复位入口

`RkgVidV121Reset` 在 `driver/video_v121_hw.c`，与 vdec1 的复位入口同一套约定：不做"能否访问 VDPU121"判定，调用者（引擎复位体与下电链的停单元）已经判定过；"VDPU121 在运行"为真时进入，第 1 步之前先把一组 `INT_MASK` 写 0、再经同步例程清标志，屏蔽写 0 失败时标失效、标志保留、不复位，复位成功后把标志置回（写法与理由见 vdec1 的复位入口一节）。只复位 VDPU121，不读写同窗口的 VEPU2 段与 AVS+。调用者持 `CtlLock`、`PASSIVE_LEVEL`。上电链不调用本函数：第 7、8 步内联执行同样的四张表。

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | 软复位表 `RkgVidV121SeqSoftRst` | 转第 2 步 |
| 2 | CRU 复位表 `RkgVidV121SeqCruRst`（入口 `RkgVidV121SeqCruReset`，失败时补写一次撤销） | 段 2，标失效 |
| 3 | 通路核对表 `RkgVidV121SeqRstGuard`（读 `0x4DC` 不为全 1） | 段 3，标失效 |
| 4 | 设备级空页目录（`RkgVidMmuDirDte`） | 不标失效，返回分配器的状态，分页保持原样 |
| 5 | 已打开分页的一组先关闭（按 `STATUS` 的分页位判，没有打开时一笔都不写） | 段 5，标失效，分页状态不明 |
| 6 | 强制复位并重新打开一组分页（打开的第 6 子步写 `INT_MASK` ← 0） | 段 4，标失效 |

- 进入时写一行 `I` 并落盘（`video: v121 reset start: ...`），第一笔写窗口之前再落盘一次；完成后写一行 `I`（`video: v121 reset done; paging opened on one iommu group (dte 0x<编码>)`）。
- 段 2～4 的失败写一行 `video: v121 reset failed at stage <n> (...)`（`<n>` 为 2 CRU 复位、3 通路核对、4 关闭或打开分页），前面另有失败步或读数行；段 5（关闭已打开的一组失败）写 `video: paging close failed; the vdp121 unit is marked broken until the device restarts`。段 5 返回后调用者不下电、也不放两段引用——分页状态不明时断电会丢掉唯一的线索。
- 只关闭已打开分页的组：接入后的引擎复位路径（单元带着打开的分页复位）才真正关闭，刚上电的路径一笔都不写；关闭表第 1 步的停顿命令以"分页已打开"为前提。与 vdec1 的复位入口同一做法。

## rkjpegd 的复位

rkjpegd（JPEG 解码单元）有两条路径：寄存器里的软复位与 CRU 的 `A_JPEG_DECODER`、`H_JPEG_DECODER` 两根复位线。两张步骤表 `RkgVidJpgdSeqSoftRst`、`RkgVidJpgdSeqCruRst` 在 `driver/video_jpgd_calc.h`，与其余单元共用执行器 `RkgVidSeqRunPolls`、`RkgVidSeqRun` 与步骤结构；偏移与位见 [platform.md](../power-clock/platform.md) 的 VDPU 的复位位一节。

### 复位之前的条件

1. 公共段已上电，rkjpegd 的上电表已经完成。
2. 重读快照，"能否访问 rkjpegd"判定通过，产品号核对通过（读 `0x000`）。
3. 关闭分页再重新打开之前，已打开分页的组先关闭。

### 软复位的步骤表

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 读 `0x004` 的 bit0 记下来 | — | 记录 1 = 单元正在运行 |
| 2 | 单元空闲（记录为 0）时置强制软复位有效 | `0x008` ← `0x00020000` | 不读回 |
| 3 | 置软复位使能 | `0x004` ← 读到的值 \| `0x20` | 不读回 |
| 4 | 等软复位完成 | — | 读 `0x004` 的 bit14 为 1，每 1 µs 一次，最多 100 次 |
| 5 | 清 `0x004` | `0x004` ← 0 | 不读回 |

- 5 个子步。第 2 步是条件步：只有单元空闲（bit0 为 0）才写 `0x008` 的 bit17，厂商的注释写 "if hw is idle, need to set force_softreset_valid bit to reset"；第 3 笔是读改写，读到的状态位一并写回，与厂商相同；第 5 笔是厂商 `jpgdec_reset` 的最后一笔，不论软复位成败都写：成功时由表的第 5 步写，失败时由入口 `RkgVidJpgdSeqSoftReset` 在返回之前补写同一笔，不经步骤表，失败记录仍是失败的那一步（步号、偏移、期望值、最后读数与轮询次数）。失败时补写的理由：表的第 5 步没有执行，单元会停在"软复位使能仍然有效"的状态，此后读 `0x004` 的 bit0 得不到空闲。
- 完整复位一路（软复位失败之后接着做 CRU 复位）因此比厂商多一笔 `0x004` ← 0：补写的一笔在拉复位线之前，随后的 CRU 复位表第 4 步再写一次；两笔都只是清启动与使能位，对单元无副作用。厂商的 `jpgdec_reset` 只在末尾写一次。
- 轮询上限是 `RKG_VID_JPGD_RST_POLLS` = 100（每次 1 µs，约 100 µs），不用执行器缺省的 10 ms：这张表在作业完成后还要由 DPC 执行，运行在 DISPATCH 级，失败时忙等 10 ms 太长。厂商只等 10 µs。
- 软复位只写 `0x004` 与 `0x008`，不动门控、复位线与 IOMMU 的分页：IOMMU 的寄存器在 `+0x480`，不在这些偏移内。因此软复位不能单独用来从页错误中恢复；开发板判据读软复位前后的 `DTE_ADDR` 与 `STATUS` 核对这一点。

### CRU 复位的步骤表

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 拉住 `A_JPEG_DECODER`、`H_JPEG_DECODER` | `SOFTRST_CON(45)` ← `0x000C000C` | 读回 bit2、3 为 1 |
| 2 | 延时 5 µs | — | — |
| 3 | 撤销两根复位线 | `SOFTRST_CON(45)` ← `0x000C0000` | 读回 bit2、3 为 0 |
| 4 | 清 `0x004` | `0x004` ← 0 | 不读回 |

- 4 个子步。写使能只覆盖 bit2、3：不拉 `A_JPEG_DECODER_BIU`（`SOFTRST_CON(44)` bit7，设备树没有用），也不写同一寄存器里的其余位（bit0、1 属 JPEG 编码核 3，bit4～6 属 IEP2）。整字直写，不读改写。
- 入口 `RkgVidJpgdSeqCruReset` 在第 1 步或第 3 步失败时补写一次撤销（第 3 步的写值 `0x000C0000`），不留单元在复位保持，与 vdec1、编码核、AV1 的同一做法；失败时不再写第 4 步的 `0x004` ← 0，单元按失效处置。
- 厂商在软复位失败时拉住 `rst_a`、`rst_h`，延时 5 µs 再撤销，注释写明不能省，否则复位之后 IOMMU 不工作，最后不论成败写 `0x004` ← 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:699-713]`。
- 复位线覆盖整个单元的总线接口，含它的 IOMMU；复位之后页目录地址与分组状态不再可信，已打开分页的组应当关闭之后再重新打开它的一组分页（`Groups = 1`，强制复位在前）`[推断]`。

### 复位入口

`RkgVidJpgdReset` 在 `driver/video_jpgd_hw.c`，与 vdec1、VDPU121 的复位入口同一套约定：不做"能否访问 rkjpegd"判定，调用者（引擎复位体与下电链的停单元）已经判定过；"rkjpegd 在运行"为真时进入，第 1 步之前先把一组 `INT_MASK` 写 0、再经同步例程清标志，屏蔽写 0 失败时标失效、标志保留、不复位，复位成功后把标志置回（写法与理由见 vdec1 的复位入口一节）。只复位 rkjpegd，不改动同一窗口里的 JPEG 编码四核。调用者持 `CtlLock`、`PASSIVE_LEVEL`：重新打开分页的强制复位带约 100 ms 的长轮询，`KeDelayExecutionThread` 只能在 `PASSIVE` 用。上电链不调用本函数：第 6、7 步内联执行同样的表。

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | 软复位表 `RkgVidJpgdSeqSoftRst` | 转第 2 步 |
| 2 | CRU 复位表 `RkgVidJpgdSeqCruRst`（入口 `RkgVidJpgdSeqCruReset`，失败时补写一次撤销） | 段 2，标失效 |
| 3 | 通路核对（`vidJpgdPathCheck`，读 `0x000` 的产品号） | 段 3，标失效 |
| 4 | 设备级空页目录（`RkgVidMmuDirDte`） | 不标失效，返回分配器的状态，分页保持原样 |
| 5 | 已打开分页的一组先关闭（按 `STATUS` 的分页位判，没有打开时一笔都不写） | 段 5，标失效，分页状态不明 |
| 6 | 强制复位并重新打开一组分页（打开的第 6 子步写 `INT_MASK` ← 0） | 段 4，标失效 |

- 进入时写一行 `I` 并落盘（`video: jpgd reset start: ...`），第一笔写窗口之前再落盘一次；完成后写一行 `I`（`video: jpgd reset done; paging opened on one iommu group (hwid 0x<hwid> dte 0x<编码>)`）。
- 段 2～4 的失败写一行 `video: jpgd reset failed at stage <n> (cru|path|mmu): ...`，前面另有失败步或读数行；段 5（关闭已打开的一组失败）写 `video: paging close failed; the jpegd unit is marked broken until the device restarts`。段 5 返回后调用者不下电、也不放公共段的引用——分页状态不明时断电会丢掉唯一的线索。
- 复位之后一组 `INT_MASK` 停在打开分页写的 0；引擎复位体的第 3 步用 `RkgVidJpgdMaskOn` 把页错误与总线错两位写回（写后读回核对）。
- 只关闭已打开分页的组：接入后的引擎复位路径（单元带着打开的分页复位）才真正关闭，刚上电的路径一笔都不写；关闭表第 1 步的停顿命令以"分页已打开"为前提。

## VEPU121 四核的复位

VEPU121 的每个核只有一条复位路径：CRU 的 `A_JPEG_ENCODER<n>`、`H_JPEG_ENCODER<n>` 两根复位线。VEPU2 没有软复位寄存器（厂商的 `vepu_reset` 也只用 CRU 复位），单元复位就是这张 CRU 复位表；四核的表 `RkgVidJpe0SeqCruRst`～`3` 在 `driver/video_jpege_calc.h`，由同一个宏按核生成，执行函数是 `RkgVidJpeSeqCruReset`。偏移与位见 [platform.md](../power-clock/platform.md) 的 VDPU 的复位位一节。

### 复位之前的条件

1. 公共段与低速段已上电，核 n 的上电表已经完成。
2. 重读快照，"能否访问核 n"判定通过，通路核对表通过（读 `0x1B4` 不为全 1）。
3. 关闭分页再重新打开之前，已打开分页的一组先关闭。

### CRU 复位的步骤表

每核 6 个子步（下表是核 1 的值；核 0～2 的写值依次是 `0x0C000000`、`0x30000000`、`0xC0000000`，核 3 的复位寄存器是 `SOFTRST_CON(45)` `0xAB4`、写值 `0x00030000`）：

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 停住编码与格式寄存器 | `0x19C` ← 0 | 不读回 |
| 2 | 延时 5 µs | — | — |
| 3 | 拉住 `A_JPEG_ENCODER1`、`H_JPEG_ENCODER1` | `SOFTRST_CON(44)` ← `0x30003000` | 读回 bit12、13 为 1 |
| 4 | 延时 5 µs | — | — |
| 5 | 撤销两根复位线 | `SOFTRST_CON(44)` ← `0x30000000` | 读回 bit12、13 为 0 |
| 6 | 清中断状态 | `0x1B4` ← `0x00000200` | 不读回 |

- 写使能只覆盖本核的两位：核 0～2 在 `SOFTRST_CON(44)` 的 bit10～15，核 3 在 `SOFTRST_CON(45)` 的 bit0、1。不写同一寄存器里的其余位（`SOFTRST_CON(44)` 的 bit4～7 是 BIU 与 JPEG 解码的复位线，`SOFTRST_CON(45)` bit2、3 属 rkjpegd），也不写门控。整字直写，不读改写。
- 第 6 步是厂商 `vepu_reset` 的最后一笔（`VEPU2_INT_CLEAR`，bit9）：复位之后中断状态停在已知值，上电链在打开分页之后另行写中断屏蔽。第 1 步是厂商的第一笔（`VEPU2_REG_ENC_EN` 写 0）。
- 入口 `RkgVidJpeSeqCruReset` 在第 3 步或第 5 步失败时按第 5 步的写值补写一次撤销（本核的两位，只写写使能），不留核在复位保持，与 vdec1、编码核、AV1 的同一做法；失败时不再写第 6 步。
- CRU 复位清掉本核 IOMMU 的页目录并关掉分页：复位线覆盖本核的总线接口，含它的一组 IOMMU，复位之后 `DTE_ADDR` 与 `STATUS` 回到上电时的初值。开发板实测（探测模式 2，四核读数相同；复位之前的 `DTE_ADDR` 是打开分页写进去的设备级空页目录，各次启动分配的地址不同）：

  | 时刻 | `DTE_ADDR` | `STATUS` |
  |---|---|---|
  | CRU 复位之前（强制复位并打开分页之后） | `0x511F0400`（设备级空页目录） | `0x00000019`（分页已开、空闲、重放缓冲为空） |
  | CRU 复位之后 | `0x00000000` | `0x00000018`（分页关、空闲、重放缓冲为空） |

- 因此复位之后要重新打开分页（`Groups = 1`，强制复位在前）。重新打开之前"已打开分页的一组先关闭"一步读到分页没开，一笔都不写；各单元共用的关闭分页对分页没开的组同样不写命令，只写 `INT_MASK` 与 `DTE_ADDR`、按已关闭返回（见[瑞芯微 IOMMU 的设计](../../iommu/rk-iommu/design.md)的"关闭分页"）。
- 复位入口的其余次序（通路核对、关闭分页、强制复位并重新打开一组分页、失败标失效）与其余单元同一约定：不做"能否访问"判定，调用者已经判定过；复位之前先屏蔽、后清"在运行"（见下节）；只复位本核，其余三核与 VDPU121、rkjpegd 不受影响。

### 复位入口

`RkgVidJpegeReset` 在 `driver/video_jpege_hw.c`，按核号取单元与四张表，与 vdec1、VDPU121、rkjpegd 的复位入口同一套约定：不做"能否访问核 n"判定，调用者（引擎复位体与下电链的停单元）已经判定过；第 1 步之前先把本核一组 `INT_MASK` 写 0、再经同步例程清"核 n 在运行"，屏蔽写 0 失败时标失效、标志保留、不复位，复位成功后把标志置回（写法与理由见 vdec1 的复位入口一节）；进入时标志为假（下电链已屏蔽并清标志，再经停单元调用）时直接复位、全程不改标志——核仍带电，时钟与分页都在；窗口没有映射时拒绝且不写任何寄存器。只复位本核，其余三核与 VDPU121、rkjpegd 不受影响。调用者持 `CtlLock`、`PASSIVE_LEVEL`：重新打开分页的强制复位带约 100 ms 的长轮询，`KeDelayExecutionThread` 只能在 `PASSIVE` 用（整卡复位那一条不持 `CtlLock`、持 `HwGate`）。上电链不调用本函数：第 6～8 步内联执行同样的表。

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | CRU 复位表 `RkgVidJpe<n>SeqCruRst`（`RkgVidJpeSeqCruReset` 按核取表，失败时补写一次撤销） | 段 2，标失效 |
| 2 | 通路核对表 `RkgVidJpe<n>SeqGuard`（读 `0x1B4` 不为全 1） | 段 3，标失效 |
| 3 | 设备级空页目录（`RkgVidMmuDirDte`） | 不标失效，返回分配器的状态，分页保持原样 |
| 4 | 已打开分页的一组先关闭（按 `STATUS` 的分页位判，没有打开时一笔都不写；第 1 步的 CRU 复位已把分页关掉，这一步通常一笔都不写） | 段 5，标失效，分页状态不明 |
| 5 | 强制复位并重新打开一组分页（打开的第 6 子步写 `INT_MASK` ← 0） | 段 4，标失效 |

- 进入时写一行 `I` 并落盘（`video: jpe<n> reset start: the cru reset table, then the access guard and one iommu group reopened after a force reset`），第一笔写本核窗口之前再落盘一次；完成后写一行 `I`（`video: jpe<n> reset done; paging opened on one iommu group (dte 0x<编码>)`）。
- 段 2～4 的失败写一行 `video: jpe<n> reset failed at stage <n> (cru|guard|mmu): the core is marked broken until the device restarts`，前面另有失败步行；段 5（关闭已打开的一组失败）写 `video: paging close failed; the jpege core <n> is marked broken until the device restarts`。段 5 返回后调用者不下电、也不放两段引用——分页状态不明时断电会丢掉唯一的线索。
- 复位之后一组 `INT_MASK` 停在打开分页写的 0；接入后的引擎复位体用单元描述里的屏蔽补写把页错误与总线错两位写回（写后读回核对）。本包没有引擎描述，补写入口由引擎一侧接入。
- 只关闭已打开分页的组：CRU 复位在前，复位之后分页已经关闭（开发板实测，见上节），引擎复位路径与刚上电的路径在这一步都一笔不写；保留这一步，复位表与关闭分页的次序与 VDPU121、rkjpegd 的复位入口一致。

## RGA3 两核的复位

RGA3 的每个核只有一条复位路径：CRU 的三根复位线。核 0 是 `SOFTRST_CON(45)` `0xAB4` 的 bit12（`RGA3_0_CORE`）、bit11（`A_RGA3_0`）、bit10（`H_RGA3_0`）；核 1 是 `SOFTRST_CON(76)` `0xB30` 的 bit6（`RGA3_1_CORE`）、bit5（`A_RGA3_1`）、bit4（`H_RGA3_1`）。两张表 `RkgVidRga30SeqCruRst`、`RkgVidRga31SeqCruRst` 在 `driver/video_rga3_calc.h`，执行函数是 `RkgVidRga3SeqCruReset`（按核号取表）。偏移与位见 [platform.md](../power-clock/platform.md) 的 RGA3 的复位位一节。

运行中的单元复位（作业的错误位、页错误、超时与下电时的停单元）先做厂商的软复位：`SYS_CTRL` ← `0x18`（`CCLK_SRESET` bit4 与 `ACLK_SRESET` bit3），每 1 µs 读一次 `RO_SRST`，`[5:0]` 有一位为 1 即完成，最多 1000 次；之后 `SYS_CTRL` ← 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:1735-1770]`。厂商在这三种情形都用这一条复位，运行中从不拉 CRU 复位线；页错误时它先在 IOMMU 的中断处理里调回调做软复位，回调返回之后才写 `ZAP_CACHE` 与 `PAGE_FAULT_DONE` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga_iommu.c:224-241]`。主线只在探测时、时钟打开之前拉三根复位线 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga.c:671-702]`。软复位读满 1000 次仍没有完成位时，复位入口退回下面的 CRU 复位表（无参考：厂商此时只写一行日志、仍然打开分页；本驱动的复位失败要把核标为失效，因此再拉一次复位线）。

运行中改用软复位的依据是开发板读数：核 0 第一次在页错误之后拉 CRU 复位线，此后同一张写表在核 0 上依次出现读回错位（目的的第一个像素是源图中间的像素）、2 秒超时与越界读（`0x129fec00`，源图之外；这一次读数来自旧 2 s 软件预算，现行每作业软件预算 1.2 s），没有复位过的核 1 同时执行同样的写表都在约 560 µs 内完成。运行中拉复位线时本核的 AXI 读写可能还在途，复位之后的作业收到上一个作业的应答 [推断]。

### 复位之前的条件

1. 核 0 的公共段已上电、本核的上电表已经完成；核 1 不取公共段，本核的上电表已经完成。
2. 重读快照，"能否访问核 n"判定通过，通路核对（读 `VERSION_NUM` 的 `[31:20]` 为 `0x300`）通过。
3. 关闭分页再重新打开之前，已打开分页的一组先关闭（`Groups` 1，强制复位在前）。

### CRU 复位的步骤表

每核 9 个子步，次序 core、axi、ahb，与主线 `rga.c` 的三根复位线次序相同 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga.c:692-702]`：

| 步 | 动作 | 核 0 写值 | 核 1 写值 |
|---|---|---|---|
| 1 | 拉住 core | `0xAB4` ← `0x10001000`（bit12） | `0xB30` ← `0x00400040`（bit6） |
| 2 | 延时 1 µs | — | — |
| 3 | 撤销 core | `0xAB4` ← `0x10000000` | `0xB30` ← `0x00400000` |
| 4 | 拉住 axi | `0xAB4` ← `0x08000800`（bit11） | `0xB30` ← `0x00200020`（bit5） |
| 5 | 延时 1 µs | — | — |
| 6 | 撤销 axi | `0xAB4` ← `0x08000000` | `0xB30` ← `0x00200000` |
| 7 | 拉住 ahb | `0xAB4` ← `0x04000400`（bit10） | `0xB30` ← `0x00100010`（bit4） |
| 8 | 延时 1 µs | — | — |
| 9 | 撤销 ahb | `0xAB4` ← `0x04000000` | `0xB30` ← `0x00100000` |

- 写使能只覆盖本核的一位，整字直写，不读改写，不写同一寄存器里的其余位（核 0 的 `SOFTRST_CON(45)` bit0～3 属 VEPU121 核 3 与 rkjpegd；核 1 的 `SOFTRST_CON(76)` bit2、3 是两根 BIU 复位线，本驱动不拉，只在"能否访问核 1"里核为 0）。也不写门控。
- 表不读回核对：拉住与撤销各带走一笔写使能，失败行写出步号与最后读数。失败时不再补写撤销，调用者按"失效"处置并保持现场。
- CRU 复位是否清掉本核 IOMMU 的页目录并关掉分页还没有开发板读数：厂商的软复位会清，主线只在探测时拉复位线。复位入口在表后关闭已打开的一组分页、强制复位并重新打开；模式 2 读出复位前后的 `DTE_ADDR`、`STATUS` 与复位后的 `VERSION_NUM` 之后把结论补进本节。
- 复位入口 `RkgVidRga3Reset` 在 `driver/video_rga3_hw.c`，按核号取表。次序：置"在运行"为 0（ISR 此后不读本核窗口）→ 软复位（前后各读一次本核一组 IOMMU 的 `DTE_ADDR`、`STATUS` 与 `INT_MASK`，写进完成行）→ 软复位没有完成时本核 CRU 复位表 → 关闭一组分页（有未处理的页错误时先写命令 5，与厂商"先复位单元、再放 IOMMU"的次序相同；失败只写一行：随后的强制复位重新确定分页状态）→ 设备级空页目录 → 强制复位并打开一组分页 → 中断打开表（`INT_CLR` 与 `INT_EN` ← `0x3F3FCEEF`）→ 置"在运行"为 1。不重读开关、不重做上电判定，也不做访问判定；入口只在本核不在运行或窗口未映射时拒绝（在运行即电源、时钟与分页已于上电链就位）。任一步失败（关闭分页除外）把本核标为失效、写一行 `W`，失败时"在运行"保持 0；关闭分页失败只写一行、继续；拒绝时不写任何寄存器。只复位本核，另一核与别的单元不受影响。调用者持 `CtlLock`、`PASSIVE_LEVEL`：重新打开分页的强制复位带约 100 ms 的长轮询。调用者是引擎复位工作项。

## IEP2 的复位

IEP2 的复位有两条路径：先做软复位（`IEP_CONFIG0` 的 bit21），超时再拉 CRU 的三根复位线（`SOFTRST_CON(45)` 的 bit4、5、6，设备树的 `rst_h`、`rst_a`、`rst_s`）。两张表在 `driver/video_iep2_calc.h`（`RkgVidIep2SeqSoftRst`、`RkgVidIep2SeqCruRst`），执行函数是 `RkgVidIep2SeqSoftReset` 与 `RkgVidIep2SeqCruReset`。偏移与位见 [platform.md](../power-clock/platform.md) 的 IEP2 的复位位一节。与 RGA3 不同，IEP2 的软复位有单一位的完成条件（`STATUS` 的 bit0），执行器现有的轮询就能做，因此先软复位、失败再走 CRU 复位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:1017-1043]`。

### 复位之前的条件

1. 公共段与低速段都已取到、本单元的上电表已经完成。
2. 重读快照，"能否访问 IEP2"判定通过；读写通路的核对（读 `0x054` 的 `[31:28]` 为 2）通过。
3. 关闭分页再重新打开之前，已打开分页的一组先关闭（`Groups` 1，强制复位在前）。

### 软复位的步骤表

2 个子步：

| 步 | 动作 | 写值 | 判定 |
|---|---|---|---|
| 1 | 启动软复位 | `IEP_CONFIG0` `0x004` ← `0x00200000`（bit21 `ACLK_SRESET_P`） | — |
| 2 | 等复位完成 | — | 读 `STATUS` `0x014` 的 bit0（`arst_finish_done`）为 1，最多 `RKG_VID_IEP2_RST_POLLS` 次 |

- 轮询上限另取 100（每 1 µs 读一次，约 100 µs），不用执行器缺省的 `RKG_VID_SEQ_POLLS`（10 ms）：厂商只等 5 µs（`readl_relaxed_poll_timeout(..., 0, 5)`）。
- 不先清 `STATUS` 的 bit0：照厂商。上一次复位留下的 bit0 若仍为 1，轮询会立即通过；此时单元本来就是空闲的，不影响结果。bit0 写 1 清零或帧启动清零。
- 软复位只写 `0x004`，不读写 IOMMU 的一组（厂商的软复位也只写 `IEP_CONFIG0` 的 bit21）。开发板读数表明软复位会连带关掉本组分页，见下文 CRU 复位一节末尾。

### CRU 复位的步骤表

7 个子步，次序 A、H、CORE，与厂商 `iep2_reset` 的 `rst_a`、`rst_h`、`rst_s`（依次拉住、延时 5 µs、再依次撤销）相同：

| 步 | 动作 | 写值 |
|---|---|---|
| 1 | 拉住 `A_IEP2P0`（bit5） | `SOFTRST_CON(45)` `0xAB4` ← `0x00200020` |
| 2 | 拉住 `H_IEP2P0`（bit4） | `0xAB4` ← `0x00100010` |
| 3 | 拉住 `IEP2P0_CORE`（bit6） | `0xAB4` ← `0x00400040` |
| 4 | 延时 5 µs | — |
| 5 | 撤销 `A_IEP2P0` | `0xAB4` ← `0x00200000` |
| 6 | 撤销 `H_IEP2P0` | `0xAB4` ← `0x00100000` |
| 7 | 撤销 `IEP2P0_CORE` | `0xAB4` ← `0x00400000` |

- 写使能只覆盖本单元的一位，整字直写，不读改写；不写同一寄存器里的 bit0、1（VEPU121 核 3）、bit2、3（rkjpegd）与 bit10～12（RGA3 核 0），也不写门控。
- 表不读回核对：拉住与撤销各带走一笔写使能，失败行写出步号与最后读数。失败时不再补写撤销，调用者按"失效"处置并保持现场。
- 5 µs 的延时不能省：厂商的注释写明省掉之后复位之后 IOMMU 不工作。
- 两种复位对 IOMMU 一组的影响（开发板读数，探测模式 2：先强制复位并打开分页，再依次做软复位与 CRU 复位）：
  - 复位之前：`DTE_ADDR` 为设备级空页目录的地址，IOMMU `STATUS` `0x00000019`（分页打开）。
  - 软复位：轮询 1 次即读到 `STATUS` `0x014` 的 bit0 为 1（`0x00000000` → `0x00000001`）；之后 IOMMU `STATUS` 为 `0x00000018`（分页关闭），`DTE_ADDR` 保持原值。软复位虽然只写 `IEP_CONFIG0`，实际会关掉本组分页。
  - CRU 复位：之后 `DTE_ADDR` 为 `0x00000000`、`STATUS` `0x00000018`，版本号仍读到 `0x20075708`。
  - 结论：两种复位之后都必须重新打开本组分页；复位入口在复位之后总是关闭、强制复位并重新打开分页，与这一读数相符。

### 复位入口

- 复位入口 `RkgVidIep2Reset` 在 `driver/video_iep2_hw.c`。次序：记下进入时的"IEP2 在运行"并置为 0（ISR 此后不读窗口）→ 软复位表 → 等不到时 CRU 复位表 → 关闭一组分页（失败只写一行：随后的强制复位重新确定分页状态）→ 设备级空页目录 → 强制复位并打开一组分页 → 中断打开表（`INT_CLR` ← `0xFFFFFFFF`、`INT_EN` ← `0x33`）→ 把"IEP2 在运行"恢复成进入时的值。日志写出走了哪一种复位与轮询次数。
- 进入时的标志有两种，与 RGA3 的复位入口同一做法：引擎的复位工作项进入时为真，复位完成后 ISR 继续认领；下电链的停单元进入时已是 0（下电链第 1 步先清标志），单元仍带电、时钟与分页都在，照样复位，结束时保持为 0，随后的关闭分页与下电表期间 ISR 不读窗口。
- 不重读开关、不重做"能否为 IEP2 上电"与"能否访问 IEP2"判定：复位时电源与时钟都在，这两项是上电链的条件。入口只在窗口没有映射时拒绝（主机的资源问题）：写一行 `W`（同一原因只写第一次）、不标失效，返回 `STATUS_DEVICE_NOT_READY`、一笔寄存器都不写。
- 任一步失败（关闭分页除外）把 IEP2 标为失效、写一行 `W`，失败时"在运行"保持 0，ISR 不再读窗口；关闭分页失败只写一行、继续（强制复位会重新确定分页状态）。设备级空页目录取不到也标失效。
- 调用者持 `CtlLock`、`PASSIVE_LEVEL`：重新打开分页的强制复位带约 100 ms 的长轮询（`RKG_VID_SEQ_POLL_LONG`），不能运行在 `DISPATCH` 级或更高。调用者是引擎复位工作项与下电链的停单元。
- 上电链不调用它：链在通路核对之后内联执行"强制复位并打开一组分页"与中断打开表，失败时走本链自己的反序收尾。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 硬复位一律走复位线，不调用 SMC | Windows 内核驱动没有调用固件 SIP 服务的公开接口；开发板固件是否实现该服务未查明。复位线的效果在开发板上可由寄存器读数核对 | 按厂商驱动的做法在有固件服务时调 `sip_smc_vpu_reset` | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1487-1503]` |
| 不发 PMU 的总线空闲请求 | 开发板的 vdec0 节点带 `rockchip,skip-pmu-idle-request`，厂商驱动在这种情况下不写 PMU；电源域已上电、总线时钟已打开时复位线本身即可把总线带回初始状态 | 按厂商驱动的路径先请求总线空闲再复位 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.h:823-829]` |
| 不复位 BIU 的两位（bit5、bit6） | 开发板的 vdec0 节点没有 `niu_a`、`niu_h` 两根复位线；不复位这两位与厂商驱动在本板上的实际行为一致 | 把 bit5、bit6 一并写进写使能 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1299-1304]` |
| 硬复位之后重新打开两组分页 | 复位线覆盖整个单元的总线接口，硬复位之后 IOMMU 的页目录地址与分页状态不再可信 | 复位之后沿用复位前的分页 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:689-726]` |
| 复位之前先写 `0x380` 为 0 | 上一次留下的中断与就绪位会让第 4 步直接通过，把"没有复位"误判为"已复位" | 直接写 `0x2C` 再读 `0x380` | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1459、:1479]` |
| 软复位等不到就绪位即判失败 | 软复位没有完成时继续写寄存器，写入的配置不会生效，解码结果无法预期 | 按厂商驱动的做法写一行错误日志后继续 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1842-1845]` |
| 不读 function 段 `0x440` 的总线空闲位 | 该偏移在厂商设备树的 function 段长度 `0x400` 之外，只有主线设备树的 `0x500` 支持它属于这一段；复位完成与否由 `0x380` 的 bit9 与 `STATUS` 的读确认 | 按厂商驱动的做法读 `0x440` 的 bit0 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1848-1850][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.h:23]` |
| 复位步骤表写在 `driver/video_calc.h`，由执行器执行 | 主机单测用模拟寄存器覆盖每一步与超时分支，上板之前即可查出写值与写使能写错 | 在驱动函数里直接写寄存器 | — |
| AV1 复位发 PMU 的总线空闲握手 | 厂商的 `av1dec_reset` 先 `rockchip_pmu_idle_request(dev, true)` 再拉复位线；vdec0 不发握手是因为开发板的节点带 `rockchip,skip-pmu-idle-request`，AV1 的设备树节点没有这个属性，照厂商的写法 | 照 vdec0 的硬复位不发握手 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:861-880][参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1464-1476]` |
| AV1 只拉 bit2、bit5 两根复位线，不拉 BIU 的 bit1、bit4 | 厂商的 `av1dec_reset` 只拉设备树列出的 `video_a`、`video_h` 两根；BIU 的两根主线只在探测时撤销 | 四根一起拉 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:865-875][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:660-663]` |
| AV1 复位的握手各等一轮应答与撤出（第 1、6 步的轮询） | 厂商写了请求就拉复位线，不等应答；总线没有空闲时拉复位线可能截断在途的访问 `[推断]`，轮询的成本只有至多 10 ms | 照厂商不等应答 | — |
| AV1 没有软复位，只有复位线一条路径 | 厂商与主线都没有为 VDPU981 定义软复位寄存器；总线的初始状态由复位线覆盖整个单元带回 | 照 vdec0 先做一次软复位 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:861-880]` |
| 编码核的复位线只拉 A、H、CORE 三根，不发 PMU 握手 | 设备树的两核只列这三根复位线，且带 `rockchip,skip-pmu-idle-request`；厂商的复位线路径在 skip 的情况下同样不写 PMU | 五根一起拉，或先请求总线空闲 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2474-2480][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.h:823-829]` |
| 编码核的复位表整字直写写使能 | 与 vdec0 硬复位的两笔同一写法；不读改写，同一寄存器里的其他位不变 | 逐根置位、先读后写 | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/softrst.c:37-38、:69-70]` |
| 编码核的软复位等 bit2 约 5 µs，超时不算失败、写完其余各笔再拉复位线 | 与厂商 `rkvenc_soft_reset`、`rkvenc_reset` 相同：超时只是改走 CRU 复位的条件。空闲的编码核不会完成安全清除（开发板实测 `0x02C` 恒为 0），把超时当失败会让复位与探测模式 2 在复位线之前就失败 | 等 1 ms、超时即按失败返回 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2427-2482]` |
| 编码核软复位超时的原因行计数放在 `video_venc_hw.c` 的文件内 | 复位入口与探测模式 2 共用一个"只写第一次"的计数；驱动只服务一块 GPU，计数用 Interlocked 操作改，不依赖调用者持哪一把锁 | 放进 `GPU_VIDEO`（要改共享头 `video.h`） | — |
| 编码核软复位的六笔写不读回核对 | 中断屏蔽与中断清除是写 1 清的类型，读回语义没有资料；清源是否生效由第 3 步的 `0x02C` bit2 与之后的读核对 | 每笔写之后读回比较 | — |
| 探测模式 2 的关闭分页失败时仍然下电并标失效 | 这次上电由探测自己做、探测结束之后没有别的使用者；编码核不取 `PD_VDPU` 的公共段与低速段，下电表切断的是它自己的 `PD_VENC0` 与 `PD_VENC1`，别的单元不受影响。两个域留在上电时"能否为编码单元上电"第 3 项不通过（`0x14C` 的 bit6、bit7 要都是 1），下一次探测直接拒绝，域一直带电。分页状态不明时断电也读不到它，于是把这一核标为失效（以后不再上电）并在出参记下分页阶段 | 关闭失败时不下电，把电源状态留给下一次"能否为编码单元上电"的判定核对 | — |
| 整卡复位与慢复位按引擎循环，编码核 0 由引擎 2 自己的复位体复位 | 编码与 vdec0 互不依赖，只开编码时 vdec0 不在运行；复位掉的作业要由本引擎的队列收尾，复位要经本引擎的复位互斥。挂在 vdec0 硬复位那一步时，vdec0 不在运行就不复位编码，引擎 2 的队列、计时器与"复位待处理"也没人处理 | 在 vdec0 的硬复位步骤里按"复位原因 + 编码在运行"一并复位编码 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md:70-100]` |
| 软复位与 CRU 复位之后都重新打开两组分页，不先关闭 | 两条路径的入口只有一个，行为的差异少一处；复位线覆盖整个单元的总线接口，软复位是否让两组 IOMMU 回到初值没有资料。复位多发生在页错误之后，有未处理页错误的组忽略进入停顿的命令，先关闭会在关闭表第 1 步超时；打开表先清页错误、只在分页仍开着时进停顿，与 vdec0 硬复位之后的重开同一张表 | 先关闭再打开；只在走了 CRU 复位时重开分页 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:689-726][参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:409-420]` |
| vdec1 的复位入口在重新打开分页之前，只关闭已打开分页的组 | 上电链与探测模式 2 调它时单元刚上电、两组都没开分页，关闭表第 1 步的停顿命令以"分页已打开"为前提；按各组 `STATUS` 的分页位判，引擎复位路径（单元带着打开的分页复位）关闭、刚上电的路径一笔都不写 | 两个组一律先执行关闭表 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:409-420]` |
| VDPU121 的复位入口复用上电链的软复位、通路核对与打开分页三张表 | 链与复位要做同一件事；VDPU121 没有产品号可读，通路核对表在链与复位里都是"复位之后读写通路确认"的那一步 | 复位入口另写一份表 | — |
| VEPU121 的复位入口按核复用上电链的 CRU 复位、通路核对与打开分页三张表 | 链与复位要做同一件事，四核的表由同一个宏按核生成；复位入口按核号取表，代码不按核号分支 | 四个核各写一个复位入口与各自的一份表 | — |

## 本模块读写的 vdec0 窗口寄存器

窗口基址 `0xFDC38000`，偏移按窗口算；function 段从窗口的 `0x100` 起。表外不读写。写 vdec0 窗口的每一笔之前调用 `GpuLogPersist`。

| 寄存器（窗口内偏移） | 读写 | 写值 | Linux 在同一状态下读写它的依据 |
|---|---|---|---|
| function 段 `0x12C`（段内 `0x2C`，bit20） | 写 | `0x00100000` | 厂商驱动软复位写 bit20，整字直写 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1840]`；位定义 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h:38]` |
| function 段 `0x480`（段内 `0x380`） | 读 | — | 软复位之后读它查 bit9 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1842-1844]`；中断处理读它取状态 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:650-653]` |
| function 段 `0x480` | 写 | `0x00000000` | 软复位之后清就绪位与中断 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1845]`；复位之前关中断 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:1459、:1479]`；中断处理写 0 撤掉电平线 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:656]` |
| IOMMU 组 0、组 1 的 `STATUS`：`0x704`、`0x744` | 读 | — | 打开分页时读 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:409-421、:468-484]`；读写细节见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md) |

- 硬复位写的是 CRU 的 `SOFTRST_CON(40)`（偏移 `0xAA0`），不在 vdec0 窗口内，见上两张步骤表。
- 读 `STATUS` 的两笔属于"重新打开分页"的确认，读写序列与超时按 IOMMU 的设计执行。
- 编码核的软复位写的是编码核窗口的控制段，不在 vdec0 窗口内：

| 寄存器（编码核窗口内偏移） | 读写 | 写值 | 依据 |
|---|---|---|---|
| `0x014` | 写 | 1（安全清除）、2（启动前的准备）、0（空闲） | 厂商的复位序列 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2427-2503]` |
| `0x024` | 写 | `0x000003FF`（屏蔽全部中断） | 同上；位定义 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:139-151]` |
| `0x028` | 写 | `0xFFFFFFFF`（清全部中断） | 同上 |
| `0x02C` | 读、写 | 读 bit2（安全清除完成）；写 0（清状态）；复位之后读一次进结果行 | 同上 |
| `0x000` | 读 | — | 复位入口在复位之后读它核对单元回到了可编程状态，判据同探测的读数判定；厂商在探测时读一次 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:360-431]` |

- 复位入口另外写它自己的两组 IOMMU 组窗口（关闭与打开分页各 5 笔、组内偏移见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"编码核的 IOMMU 组窗口"）与 CRU 的 `SOFTRST_CON(47)`（走了 CRU 复位时）；两笔 CRU 写不进编码窗口。
- `0x000` 的读数按 0、`0xFFFFFFFF` 与任意非零值三类判，前两类按失败处理（见 "复位入口"一节第 7 步）；开发板实测的编码核 0 产品号是 `0x50603312`。

- 编码核的两组 IOMMU 在它自己的 IOMMU 组窗口内，读写序列与 vdec0 相同，见[瑞芯微 IOMMU 第 2 版的设计](../../iommu/rk-iommu/design.md)的"编码核的 IOMMU 组窗口"。

## 依赖

- 依赖[电源域与时钟](../power-clock/README.md)：复位之前必须上电并通过"能否访问"判定；硬复位写的是该模块映射的 CRU。
- 依赖[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)：硬复位之后重新打开分页。
- 被视频引擎与调度依赖：作业出错、页错误与超时之后的单引擎复位先执行本模块的软复位序列，再执行硬复位序列并重新打开两组分页。
- AV1 的复位与 vdec0 同一依赖关系：复位之前必须通过"能否访问 AV1"判定，写的是该模块映射的 PMU 与 CRU；复位之后关闭再打开 VSI 的分页。
- 编码核的复位依赖同一组模块：复位之前必须通过"能否访问编码核 0"判定，写的是编码核窗口、它的两组 IOMMU 与 `SOFTRST_CON(47)`；复位之后重新打开两组分页，分页指向设备级的空页目录（与 vdec0 共用）。
- 不依赖 GPU 的上电与复位：本模块不访问 GPU 寄存器，不改 `HwOn`。
