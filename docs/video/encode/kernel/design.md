# 编码单元（内核）的设计

本文件写 VEPU580 两核的平台纯逻辑：四块窗口的识别、编码快照与解码、三项判定、目标分频、两核的上电与下电表、两核的 CRU 复位表、两个核随启动设备与 D0 的上电链与下电链（前置条件、链上的表与失败回退；编码核 1 的链在核 0 的链之后、它有自己的一份前置条件与失败回退），以及这部分代码的边界与设计选择。寄存器、位与开发板读数见 [platform.md](platform.md)；上电与下电序列在电源与时钟模块中的位置见[电源域与时钟的设计](../../platform/power-clock/design.md)的编码核一节；复位线在复位模块中的位置见[复位的设计](../../platform/reset/design.md)的编码核一节。

## 概述

编码单元没有命令处理器，作业是一张寄存器写表，由用户态按可写区段生成、内核核对后逐条写进单元。平台部分负责把两核从断电状态带到寄存器可以访问的状态，并在读写之前判定能否访问。这部分是纯计算：输入是翻译后的 ACPI 资源表、寄存器快照里的值与执行器回调读到的值，输出是识别结果、判定结果与要写的寄存器内容。纯函数一律放在头文件（`driver/video_venc_calc.h`），驱动与主机单测包含同一份代码。

| 内容 | 函数 | 输入 |
|---|---|---|
| 四块窗口的识别 | `RkgVidVencCalcWinFromRes` | ACPI 资源表 |
| 快照、解码 | `RkgVidVencCruFlatten`、`RkgVidVencGpll`、`RkgVidVencGateOn`、`RkgVidVencRstHeld`、`RkgVidVencClks` | `RKG_VID_VENC_SNAP` |
| 三项判定（上电按核两个入口）与核 0 能否下电 | `RkgVidVencCanPowerOn`、`RkgVidVencCanPowerOn1`、`RkgVidVencCanAccess0`、`RkgVidVencCanAccess1`、`RkgVidVencCanPowerOff0` | `RKG_VID_VENC_SNAP` |
| 两核的上电、下电表 | `RkgVidVenc0SeqUp`、`RkgVidVenc0SeqDown`、`RkgVidVenc1SeqUp`、`RkgVidVenc1SeqDown` 与 `RkgVidVencSeqPowerOn`、`RkgVidVencSeqPowerOff` | 执行器回调 |
| 两核的 CRU 复位表 | `RkgVidVenc0SeqRst`、`RkgVidVenc1SeqRst` 与 `RkgVidVencSeqReset` | 执行器回调 |
| 上电链的前置条件与开关的读结果 | `RkgVidVencChainSkip`、`RkgVidVencSwitchReadReason`、`RKG_VID_SW_ENC_REG_NAME` | 六项布尔状态、注册表读的状态码 |
| 上电链上的三张表与失败回退 | `RkgVidVencSeqPre`、`RkgVidVencSeqIrqOn`、`RkgVidVencSeqIrqOff`、`RkgVidVencSeqChainHead` 与 `RkgVidVencSeqChainPre`、`RkgVidVencSeqChainIrqOn`、`RkgVidVencSeqChainIrqOff`、`RkgVidVencSeqChainDown`、`RkgVidVencUpFailPlan` | 执行器回调、失败的步号 |
| 编码核 0x000 的读数核对 | `RkgVidVencChainHwIdOk` | 一个读数 |

### 边界

- 窗口的映射与解除映射归[视频资源并入 GPU 节点](../../../install/acpi/merge-video/README.md)所写的 `driver/video_hw.c` 的 `RkgVidWinMapFromRes`（由 `GpuParseResources` 调）；本模块只给出识别结果。窗口映射之后不读写其中的寄存器：电源域断电时读写会阻塞总线。
- 步骤表的执行器 `RkgVidSeqRun`、步骤结构 `RKG_VID_SEQ_STEP`、回调结构 `RKG_VID_SEQ_CB` 在 `driver/video_seq_calc.h`，判定结构 `RKG_VID_CHK` 与"同一原因只写第一次"的记法在 `driver/video_calc.h`，与 vdec0、AV1 共用。
- 编码核的上电链调用点与开关归[电源域与时钟](../../platform/power-clock/README.md)；本文件只给出前置条件、链上的三张表与失败回退的纯逻辑，MMIO 回调、写前落盘与日志在 `driver/video_venc_hw.c` 的 `RkgVidVencLifeUp`、`RkgVidVencLifeDown`，开关的读取在 `driver/video_hw.c` 的 `vidUnitSwitchRead`（三个开关同一份读法）。
- 中断分支归[中断分派](../../platform/interrupts/README.md)；按需探测与 `gpudiag` 项归[诊断](../../platform/diagnostics/README.md)；编码节点、提交与完成读回归[节点与上下文](../../engine/nodes/README.md)与[作业执行与完成](../../engine/jobs/README.md)。
- 两组 IOMMU 的寄存器操作归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)；可写区段与写表的内容归[编码寄存器库](../h264-regs/README.md)。
- 纯逻辑不分配内存、不写日志、没有全局可写状态。

## 窗口识别

四块窗口的基址与最小长度登记在 `driver/video_calc.h` 的已知视频窗口表，识别函数 `RkgVidVencCalcWinFromRes` 从第 8 块内存起按基址识别：

| 窗口 | 基址 | 最小长度 | 输出字段 |
|---|---|---|---|
| 编码核 0 | `0xFDBD0000` | `0x6000` | `HaveCore0`、`Core0Pa`、`Core0Len` |
| 编码核 0 的 IOMMU 组 | `0xFDBDF000` | `0x80` | `HaveMmu0`、`Mmu0Pa`、`Mmu0Len` |
| 编码核 1 | `0xFDBE0000` | `0x6000` | `HaveCore1`、`Core1Pa`、`Core1Len` |
| 编码核 1 的 IOMMU 组 | `0xFDBEF000` | `0x80` | `HaveMmu1`、`Mmu1Pa`、`Mmu1Len` |

- 识别规则与 vdec0、AV1 相同：长度不足的块不识别，写出第一个这样的块的序号（`ShortIndex`，按资源描述符顺序从 1 起）；同一基址出现多块时取第一块长度足够的，重复的忽略；基址不在这四块之列的块由 vdec0 的识别报出，本函数不重复报。
- 前 7 块内存归显示判定，不参与识别；返回 1 表示至少认出一块，旧表（只有 vdec0 的八块内存、带 AV1 的十块内存）返回 0。
- IOMMU 组窗口长 `0x80`，盖住组 0 与组 1（各 `0x40`）。资源表只提供"有这一块"，组内两个基址由偏移计算。

## 编码快照与解码

快照是 19 个 32 位寄存器，结构 `RKG_VID_VENC_SNAP` 另立，不改 vdec0 的快照结构 `RKG_VID_SNAP`（vdec0 的诊断出参布局不变）：

| 组 | 个数 | 寄存器 |
|---|---|---|
| PMU | 9 | `0x10C`、`0x118`、`0x120`、`0x14C`、`0x180`、`0x1A0`、`0x1F0`、`0x1F8`、`0x290` |
| 编码核的 CRU | 6 | `CLKSEL_CON(102)`、`(104)`、`GATE_CON(47)`、`(48)`、`SOFTRST_CON(47)`、`(48)` |
| GPLL | 4 | `GPLL_CON0`、`GPLL_CON1`、`GPLL_CON2`、`MODE_CON0` |

- PMU 的 9 个与 vdec0 的同一组寄存器，读一次两边都覆盖；`Status`（`0x180`）带上是为了与 vdec0 的快照同序，两核没有 `status` 位，判定用 `repair` 位。
- `Valid` 为 0 表示 PMU 或 CRU 没有映射，其余字段无意义；判定与解码在 `Valid` 为 0 时按失败返回。
- `RkgVidVencCruFlatten` 按声明顺序把编码核的六个 CRU 寄存器平铺成诊断出参的 `SnapVenc` 一行；PMU 与 GPLL 的同名寄存器在 vdec0 的快照行里。
- `RkgVidVencGpll` 把四个 GPLL 寄存器交给 `RkgVidGpll` 计算频率并核对；`RkgVidVencGateOn`、`RkgVidVencRstHeld` 按核解出门控与复位线的状态；`RkgVidVencClks` 解出本核的三个时钟（名称、选源、分频与频率），与 vdec0 的十时钟同一套结构。

## 三项判定

五个判定函数共用返回口径：全部满足时返回 1；否则返回 0，并在 `RKG_VID_CHK` 里填第一个不满足的项号、寄存器组（PMU 或 CRU）、偏移与读数。调用者在写拒绝行之前调 `RkgVidChkLogAgain`：同一原因（项与读数都不变）只在第一次写行，之后只计数。逐项的位与条件见[电源域与时钟的设计](../../platform/power-clock/design.md)的编码核一节。

| 判定 | 函数 | 成立的含义 | 调用时机 |
|---|---|---|---|
| 能否为编码单元上电 | `RkgVidVencCanPowerOn` | 快照有效、`PD_VCODEC` 已上电、两核都已断电、GPLL 可用 | 执行核 0 的上电表之前 |
| 能否为编码核 1 上电 | `RkgVidVencCanPowerOn1` | 快照有效、`PD_VCODEC` 已上电、`PD_VENC1` 已断电、GPLL 可用，另要核 0 已上电且撤出空闲 | 执行核 1 的上电表之前 |
| 能否访问编码核 0 | `RkgVidVencCanAccess0` | 核 0 已上电、总线已撤出空闲、五个门控已打开、五根复位线已撤销 | 读写编码核 0 窗口之前 |
| 能否访问编码核 1 | `RkgVidVencCanAccess1` | 核 1 已上电、总线已撤出空闲、七个门控已打开、五根复位线已撤销，另要核 0 的四个门控已打开 | 读写编码核 1 窗口之前 |
| 核 0 能否下电 | `RkgVidVencCanPowerOff0` | 快照有效、`PD_VENC1` 已断电（`0x14C` bit7 为 1、`0x290` bit6 为 0） | 下电链执行核 0 的下电表之前 |

- 两个"能否上电"要求两核都断电（核 1 的入口只要求核 1 断电）：上电表按核执行，第 1 步关闭的门控只服务本核，从两核都断电的状态开始。
- 两个"能否访问"的第 4 项只查 `SOFTRST_CON` 的 bit2～6。BIU 的两根（bit2、bit3）本模块不拉；判定把 bit2～6 一起核对，任何一根被置位都按不可访问处理。
- 判定不通过时不写任何寄存器；"能否访问"不通过时按失败处理并关闭本核。

## 目标分频

`CLKSEL_CON(102)`（核 1 为 `(104)`）一笔整字写 `0xFFFF0208`，写使能 `0xFFFF`，字段 `0x0208`：

| 字段 | 位 | 值 | 结果 |
|---|---|---|---|
| `hclk_rkvencN_root` 选源 | `[1:0]` | 0 | `clk_200m_src`（198 MHz） |
| `aclk_rkvencN_root` 选源 | `[8:7]` | 0 | GPLL |
| `aclk_rkvencN_root` 分频 | `[6:2]` | 2 | ÷3 = 396 MHz |
| `clk_rkvencN_core` 选源 | `[15:14]` | 0 | GPLL |
| `clk_rkvencN_core` 分频 | `[13:9]` | 1 | ÷2 = 594 MHz |

- 写后读回低 16 位，必须等于 `0x0208`；不等时上电表停在第 2 步。
- 取 GPLL 整数分频的理由与 vdec0 的同一行设计选择：GPLL 是固定的 1188 MHz 系统 PLL；AUPLL 可能随音频设置改变，CPLL 与 GPU 的 750 MHz 档共用。
- 三个频率都不高于设备树的上限（`aclk` 500 MHz、`core` 800 MHz、`hclk` 不写频率），见 [platform.md](platform.md) 的时钟一节。开发板实测固件留下的是 CPLL ÷3 与 AUPLL ÷1。

## 上电与下电

每核两张表，按核 0 的上电表（`RkgVidVenc0SeqUp`，9 个设计步 16 个子步）：

| 子步 | 步 | 动作 | 写值 | 读回与判定 |
|---|---|---|---|---|
| 1 | 1 | 关闭将要改动的五个门控 | `GATE_CON(47)` ← `0x00730073` | bit0、1、4、5、6 全为 1 |
| 2 | 2 | 写选源与分频 | `CLKSEL_CON(102)` ← `0xFFFF0208` | 低 16 位等于 `0x0208` |
| 3 | 3 | 打开切换期间的四个门控 | `GATE_CON(47)` ← `0x00330000` | bit0、1、4、5 全为 0 |
| 4 | 4 | 记录内存状态 | 读 `0x1F8` bit14 | 记录为 0 时执行第 6 步 |
| 5 | 5 | 本核上电 | `0x14C` ← `0x00400000` | — |
| 6 | 6 | 等内存电源链 | — | `0x1F0` bit14 为 1，10 ms |
| 7 | 6 | 延时 20 µs | — | — |
| 8 | 6 | 断内存电 | `0x1A0` ← `0x00400040` | — |
| 9 | 6 | 等内存断电 | — | `0x1F8` bit14 为 1，10 ms |
| 10 | 6 | 内存上电 | `0x1A0` ← `0x00400000` | — |
| 11 | 6 | 等内存上电 | — | `0x1F8` bit14 为 0，10 ms |
| 12 | 7 | 等本核上电 | — | `0x290` bit5 为 1，10 ms |
| 13 | 8 | 撤销空闲请求 | `0x10C` ← `0x00100000` | — |
| 14 | 8 | 等应答撤出 | — | `0x118` bit4 为 0，10 ms |
| 15 | 8 | 等空闲撤出 | — | `0x120` bit4 为 0，10 ms |
| 16 | 9 | 打开核心时钟 | `GATE_CON(47)` ← `0x00400000` | bit0、1、4、5、6 全为 0 |

下电表（`RkgVidVenc0SeqDown`，3 个设计步 6 个子步）：

| 子步 | 步 | 动作 | 写值 | 读回与判定 |
|---|---|---|---|---|
| 1 | 1 | 请求总线空闲 | `0x10C` ← `0x00100010` | — |
| 2 | 1 | 等应答 | — | `0x118` bit4 为 1，10 ms |
| 3 | 1 | 等空闲 | — | `0x120` bit4 为 1，10 ms |
| 4 | 2 | 本核断电 | `0x14C` ← `0x00400040` | — |
| 5 | 2 | 等断电 | — | `0x290` bit5 为 0，10 ms |
| 6 | 3 | 关闭五个门控 | `GATE_CON(47)` ← `0x00730073` | bit0、1、4、5、6 全为 1 |

核 1 的两张表与核 0 同一形状，只换下表各项：

| 项 | 核 0 | 核 1 |
|---|---|---|
| 门控寄存器 | `GATE_CON(47)` | `GATE_CON(48)` |
| 关五个、七个门控 | `0x00730073` | `0x007F007F` |
| 切换期间的门控 | `0x00330000`（bit0、1、4、5） | `0x003F0000`（bit0～5） |
| 打开核心时钟 | `0x00400000`（bit6） | `0x00400000`（bit6） |
| 选源与分频 | `CLKSEL_CON(102)` | `CLKSEL_CON(104)` |
| 内存的链与状态位 | `0x1F0`、`0x1F8` bit14 | bit15 |
| 上电、断电 | `0x14C` ← `0x00400000`、`0x00400040` | `0x00800000`、`0x00800080` |
| 内存断电、上电 | `0x1A0` ← `0x00400040`、`0x00400000` | `0x00800080`、`0x00800000` |
| 空闲请求、撤销 | `0x10C` ← `0x00100010`、`0x00100000` | `0x00200020`、`0x00200000` |
| 应答与空闲位 | `0x118`、`0x120` bit4 | bit5 |
| 上电判定位 | `0x290` bit5 | bit6 |

- 第 6 步的六个子步挂第 4 步的记录：记录为 1（内存已断电）时整组跳过。开发板实测 Windows 下两核的 `0x1F8` bit14、bit15 为 1（内存断电），第 6 步跳过；内存仍上电的那一支尚未在板上出现。
- 写值全是整字直写，写使能在高 16 位，每一笔只覆盖本核的位；核 1 的表不写 `GATE_CON(47)`。
- 入口 `RkgVidVencSeqPowerOn` 按核选表，记录数组有 6 项（下标 0～5，用到 4 与 5）；`RkgVidVencSeqPowerOff` 同一形状。两个入口都不回退：失败时返回步号、寄存器组、偏移、掩码下的期望值与最后读数，由调用者按已执行的步骤反序关闭。
- 时间与超时：轮询每 1 µs 读一次、超时 10 ms，内存复位前的延时 20 µs；与 vdec0、AV1 相同。

## 两核的 CRU 复位表

每核 3 个子步（`RkgVidVenc0SeqRst`、`RkgVidVenc1SeqRst`）：

| 步 | 动作 | 写值 | 读回 |
|---|---|---|---|
| 1 | 拉住 A、H、CORE 三根复位线 | `SOFTRST_CON(47)` ← `0x00700070`（核 1 为 `(48)`） | bit4～6 为 1 |
| 2 | 延时 5 µs | — | — |
| 3 | 撤销三根复位线 | `SOFTRST_CON(47)` ← `0x00700000` | bit4～6 为 0 |

- 写使能只覆盖 bit4～6；BIU 的两根（bit2、bit3）不拉：设备树的两核只列 A、H、CORE 三根。
- 不发 PMU 的总线空闲请求：设备树的两核带 `rockchip,skip-pmu-idle-request`。理由与 `SOFTRST_CON` 的位见[复位的设计](../../platform/reset/design.md)的编码核一节。
- 入口 `RkgVidVencSeqReset` 在失败时补写一次撤销（第 3 步的写值），不留单元在复位保持，与 AV1 的同一做法。

## 上电链与下电链

启动设备与每次回到 D0 时，开关 `VideoEnc`（DWORD，`Parameters` 子键）为 1 或 2 时执行编码核 0 的上电链；停止设备、D3、启动设备的失败撤销与关机时执行下电链。取值的换算与 `VideoEnable`、`VideoAv1` 同一纯函数（`RkgVidSwitchPlan`），取值 2 的写回与刷新在任何提前返回之前完成。链在 `PASSIVE_LEVEL`、持 `CtlLock` 运行，上电在 vdec0 与 AV1 的链判定之后，下电在它们的下电之前（只为日志可读，见[电源域与时钟的设计](../../platform/power-clock/design.md)的 VID-PLAT-PWR-EN 的编码一节）。编码核 1 有自己的一条链（开关 `VideoEnc1`），在核 0 的链之后上电、在核 0 之前下电，见下面“编码核 1 的上电链与下电链”一节。

### 前置条件

`RkgVidVencChainSkip` 按固定顺序返回第一个不满足的项；`RKG_VID_VENC_SKIP_NONE` 时执行链。五项都不看 vdec0 与 AV1 的状态，因此 vdec0 的上电链提前返回或失败时，编码的上电链仍然执行（编码核的上电不经过 `PD_VDPU`）。每一项有自己的计数，原因行只在第一次写。

| 项 | 不满足时（`RKG_VID_VENC_SKIP_*`） | 原因 |
|---|---|---|
| 编码核 0 的窗口与它的 IOMMU 组窗口都已映射 | `WIN` | 第 4 步起要读写这两块窗口 |
| 编码的状态不是"失效"（编码单元的 `State`） | `BROKEN` | 上一次的链、下电或复位失败之后不再上电 |
| 编码未在运行（`EncOn`） | `ON` | 重复的 D0 再执行一次只会关掉编码的可用性 |
| 硬件调度不生效（`HwSch` 为 0） | `HWSCH` | 编码节点没有硬件队列，硬件调度生效时它不报告 |
| 不是只计算变体（编译期 `RKG_MCDM`） | `MCDM` | 只计算变体不报告编码节点 |

### 上电链

| 步 | 动作 | 写值 | 失败阶段 |
|---|---|---|---|
| 1 | 能否为编码单元上电（`RkgVidVencCanPowerOn`） | — | `PWRCHK` |
| 2 | 核 0 的上电表（`RkgVidVencUnitUp`，含失败时的回退切片） | 见表 | `PWRSEQ` |
| 3 | 重读快照，能否访问编码核 0（`RkgVidVencCanAccess0`） | — | `ACCCHK` |
| 4 | 读 `0x000`，核对不为 0 与 `0xFFFFFFFF`（`RkgVidVencChainHwIdOk`） | — | `READ` |
| 5 | 屏蔽编码核的全部中断、清中断使能、清全部中断（`RkgVidVencSeqChainPre`） | `0x024` ← `0x3FF`、`0x020` ← 0、`0x028` ← `0xFFFFFFFF` | `PRE` |
| 6 | 清中断与清状态（`RkgVidVencSeqChainClr`，不做软复位、不轮询） | `0x028` ← `0xFFFFFFFF`、`0x02C` ← 0 | `CLR` |
| 7 | 两组打开分页（`RkgVidMmuOnRunBank`，设备级空页目录） | 见表，`INT_MASK` ← 0 是它的第 6 子步 | `MMU` |
| 8 | 读两组的 `STATUS`、`DTE_ADDR` 并写一行 `I` | — | 只读 |
| 9 | 置"编码在运行"（标志随中断接入；本段只记 `EncOn`） | — | 不会失败 |
| 10 | 两组 `INT_MASK` ← 3（`RkgVidVencSeqChainIrqOn`） | 组 0 的 `+0x1C`、组 1 的 `+0x5C` ← 3 | `IRQ` |

- 第 4 步是链上第一笔读编码核的寄存器，之前已经做过"能否访问"判定；第 8 步的读数只进日志，不判有效性：编码核还没有在开发板上过电，两组 `STATUS` 与 `DTE_ADDR` 没有可用的期望值（空闲的编码核 `0x02C` 可以是 0，分页打开前 `DTE_ADDR` 可以是 0）。
- 上电链不做软复位：厂商只在出错之后的复位里做软复位，刚上电、没有作业的编码核不会完成安全清除（开发板实测：请求安全清除之后 `0x02C` 恒为 `0x00000000`），轮询它只会让上电链失败。软复位与等不到安全清除时的 CRU 复位只用在复位入口与探测模式 2，见[复位的设计](../../platform/reset/design.md)的编码核一节。
- 第 6 步只写厂商软复位序列末尾、不依赖安全清除完成的两笔，不写 `0x014`、不等 `0x02C` 的 bit2；第 5、6 步都写 `0x028`，日志里因此有两笔 `0x028` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2446-2447]`。上电链的做法与依据见[电源域与时钟的设计](../../platform/power-clock/design.md)的"编码核 0 的上电链"。
- `0x020` 是中断使能：厂商的表里是 `int_en_base = 0x0020`，编码核的复位与启动作业都没有写过它，写 0 只清掉上电前的残留 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:420-425]`。
- 第 9、10 步的顺序不能交换：先打开屏蔽再置标志时，标志为假期间到来的中断会被 ISR 丢掉（与 vdec0 上电链第 8、9 步同一理由）。
- 每一笔写编码窗口与它的 IOMMU 组窗口之前写一行 `D` 级日志并落盘；写 PMU 与 CRU 的每一笔按执行器的写前通知落盘。卡在其中一笔时，日志文件的最后一行就是它。
- 完成后写一行 `I`：`video: venc power-on chain done: hwid 0x<读数>, group 0 status 0x<读数> dte 0x<读数>, group 1 status 0x<读数> dte 0x<读数>`。

### 失败与回退

任一步失败写一行 `E` 级日志（阶段、`NTSTATUS` 与要关的部分），随后按 `RkgVidVencUpFailPlan` 只关编码：

| 失败阶段 | 屏蔽写回 0 | 关闭分页 | 下电表 |
|---|---|---|---|
| `PWRCHK`（第 1 步） | 否 | 否 | 否：一笔寄存器都没写 |
| `PWRSEQ`（第 2 步） | 否 | 否 | 否：入口已按已执行的子步回退到断电；回退也失败时状态记为"失效" |
| `ACCCHK`～`CLR`（第 3～6 步） | 否 | 否 | 是 |
| `MMU`（第 7 步） | 否 | 否 | 是：已打开的一组由打开分页的入口倒序关掉 |
| `STAT`、`FLAG`（第 8、9 步，不会失败） | 否 | 是 | 是 |
| `IRQ`（第 10 步） | 是 | 是 | 是 |

- 回退的范围只有编码自己的四项（屏蔽、分页、下电与阶段），结构 `RKG_VID_VENC_UP_FAIL` 里没有 vdec0 与 AV1 的字段：vdec0 与 AV1 的门控、电源位、分页与"视频在运行"标志不受影响，启动设备与 D0 仍返回成功。
- 关闭分页或下电表失败时状态记为"失效"（`RKG_VID_ST_BROKEN`）：本次加载期间不再为上电执行任何一步，只按同一原因计数；设备重新启动之后才重新判定。
- 探测（`VIDEO_PROBE` 的单元 3、4）不改"编码在运行"标志：上电与下电在同一次请求内完成，失败由出参的 `Result` 与 `FailStage` 给出。例外是模式 2 的关闭分页失败：该核标为失效（`RKG_VID_ST_BROKEN`），本次加载期间不再为它上电。

### 下电链

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | 两组的 `INT_MASK` ← 0（`RkgVidVencSeqChainDown` 的前两笔） | 写失败仍继续：关闭分页的第 3 子步会再写一次 0 |
| 2 | `0x020` ← 0 | — |
| 3 | `0x024` ← `0x3FF` | — |
| 4 | 停单元（`RkgVidEngPowerDownStop`：清引擎 2 的队列，清掉了已经启动的队首或引擎 2 还有扣留时先复位编码核） | 复位失败：不关闭分页、不下电，写一行 `E`；复位入口的"能否访问编码核 0"判定拒绝时一笔不写、不标失效，下电链在这里把编码标为失效 |
| 5 | 清"编码在运行"（关闭分页之前） | — |
| 6 | 两组关闭分页（先组 1、后组 0，各 5 子步） | 状态记为"失效"，写一行 `E`，不下电 |
| 7 | 重读快照，核 0 能否下电（`RkgVidVencCanPowerOff0`：`PD_VENC1` 已断电） | 核 1 仍带电：不执行下电表，状态记为"失效"，写一行 `E`（判定项、寄存器与读数，核 1 的"在运行"与状态） |
| 8 | 核 0 的下电表（`RkgVidVencSeqPowerOff`，3 个设计步 6 子步） | 状态记为"失效"，写一行 `E` |

- 顺序固定：先屏蔽、再清标志、然后关闭分页与下电。反过来的结果与 vdec0 相同：屏蔽之前的最后一路中断落在"没有运行"的状态里被丢掉；分页在中断还能到来时就被关闭。
- 第 7 步的理由：`PD_VENC1` 在 `PD_VENC0` 之下，核 1 的两根链接门控挂在核 0 的 `hclk`、`aclk` 下 `[参考: ext-src/rockchip-kernel-rk3588s-dtsi/rk3588s.dtsi:3908-3933][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2432-2433]`。核 1 的下电链没有走完（失效而"在运行"仍为真、停单元失败、关闭分页失败、下电表失败）时核 1 仍带电，此时执行核 0 的下电表会切掉核 1 的父域与父时钟，ISR 再读核 1 的窗口会挂总线。核 1 正常下电时它的下电表已等到 `0x290` bit6 为 0，判定直接通过。
- 第 1 步之前先停引擎 2 的超时定时器与复位工作项（`RkgVidRstDone`），上电链在置"编码在运行"之后建立它们（`RkgVidRstInit`）。
- `EncOn` 为假（没有上电）时一笔寄存器都不写，五个调用点重复调用是安全的；已上电但两块窗口已经解除映射时同样一笔都不写，写一行 `W` 记下两块窗口的指针。
- 编码已失效（编码单元的 `State`，复位或上一次序列失败）时不再读写编码窗口与它的 IOMMU 组窗口：清引擎 2 的队列；"编码在运行"为假且核 1 已断电（第 7 步的判定）时只执行核 0 的下电表（PMU 与 CRU），为真时（屏蔽没有写进去，ISR 仍在认领并清源）整条不执行、单元保持上电。各写一行 `W`；核 1 仍带电时写第 7 步的那一行 `E`。
- 每一条把编码标为失效的路径都先处理好标志：复位入口与上电链的回退在失效出口按各自的规则屏蔽并清标志；整卡复位失败时（`RestartFromTimeout` 判死在运行的单元），`RkgVidVencQuiesce` 先按复位入口的前几段做"能否访问"判定、写两组 `INT_MASK` ← 0、`0x020` ← 0、`0x024` ← `0x3FF`，四笔都写进去才经同步例程清标志，然后才标失效。"失效且标志为真"因此只出现在屏蔽确实没有写进去（或判定不通过、一笔都没写）的情形。
- 关闭分页之前读一次两组的 `STATUS` 与 `DTE_ADDR`（关闭分页的第 4 子步把 `DTE_ADDR` 写回 0），完成后写一行 `I`：`video: venc power-off chain done: hwid 0x<读数>, ... (chains up <n>, down <n>)`。
- 下电失败不阻断 vdec0 与 AV1 的下电链：编码上没有分页与作业跨过自己的下电链，切断 `PD_VENC0` 只影响编码核自己。

### 编码核 1 的上电链与下电链

编码核 1 是单独的电源单元（`RKG_VID_UNIT_VENC1`），开关 `VideoEnc1`（DWORD，`Parameters` 子键）为 1 或 2 时随启动设备与每次回到 D0 执行它自己的上电链，取值换算与 `VideoEnable` 同一纯函数。核 1 的链在编码核 0 的链完成之后执行，下电在核 0 的下电链之前：核 1 的两根链接门控挂在核 0 的 `hclk`、`aclk` 下，`PD_VENC1` 在 `PD_VENC0` 下。链由 `driver/video_venc_hw.c` 的 `RkgVidVenc1LifeUp`、`RkgVidVenc1LifeDown` 执行，前置条件、阶段与失败计划在 `video_venc_calc.h`（`RkgVidVenc1ChainSkip`、`RKG_VID_VENC1_UP_STAGE_*`、`RkgVidVenc1UpFailPlan`）。

前置条件按固定顺序返回第一个不满足的项（`RkgVidVenc1ChainSkip`）：

| 项 | 不满足时（`RKG_VID_VENC1_SKIP_*`） | 原因 |
|---|---|---|
| 编码核 0 的上电链已完成（`EncOn`） | `CORE0` | 核 1 的上电表以核 0 已上电为前提（`RkgVidVencCanPowerOn1` 的第 5 项） |
| 核 1 的窗口与它的 IOMMU 组窗口都已映射 | `WIN` | 第 3 步起要读写这两块窗口 |
| 核 1 的状态不是“失效” | `BROKEN` | 复位或上一次序列失败之后不再上电 |
| 核 1 未在运行（`Enc1On`） | `ON` | 重复的 D0 再执行一次只会关掉核 1 的可用性 |

硬件调度与只计算变体的情形由核 0 的链先跳过（核 0 不在运行时第 1 项即拒绝），核 1 的链不另设项。每一项有自己的计数与“只写第一次”的 `W` 行。

上电链：

| 步 | 动作 | 失败阶段 |
|---|---|---|
| 1 | 能否为编码核 1 上电（`RkgVidVencCanPowerOn1`：核 1 已断电、核 0 已上电并撤出空闲、GPLL 可用） | `PWRCHK` |
| 2 | 核 1 的上电表（`RkgVidVenc1SeqPowerOn`，16 个子步，含失败时的回退切片） | `PWRSEQ` |
| 3 | 重读快照，能否访问编码核 1（`RkgVidVencCanAccess1`） | `ACCCHK` |
| 4 | 读 `0x000`，核对不为 0 与 `0xFFFFFFFF`（`RkgVidVencChainHwIdOk`） | `READ` |
| 5 | 复位入口（`RkgVidVenc1Reset`）：两组 `INT_MASK` ← 0、`0x020` ← 0、`0x024` ← `0x3FF` → 软复位 → 等不到 `0x02C` 的 bit2 时拉 `SOFTRST_CON(48)` 的 A、H、CORE 三根 → 读 `0x000` 核对 → 两组重新打开分页（`INT_MASK` ← 0） | `RESET` |
| 6 | 读两组的 `STATUS`、`DTE_ADDR` 并写一行 `I`；经同步例程置“编码核 1 在运行”（`RkgVidUnitSetRunning`），再记 `Enc1On`；随后调 `RkgVidRstInit` 为引擎 4 建立核 1 的超时定时器、DPC 与复位工作项（须在置标志之后：工作项与 DPC 只在标志为真时动硬件） | `FLAG` |
| 7 | 两组 `INT_MASK` ← 3（页错误与总线错两位） | `IRQ` |

- 核 1 刚上电、没有作业，安全清除不会完成（核 0 的开发板实测同一现象：`0x02C` 恒为 `0x00000000`），第 5 步因此总走核 1 的 CRU 复位；这一步的其余次序与核 0 的复位入口相同。
- 第 6 步的读数只进日志，不判有效性：核 1 的两组 `STATUS` 与 `DTE_ADDR` 没有可用的期望值（与核 0 的链同一理由）。
- 核 1 的超时定时器、DPC 与复位工作项在第 6 步建立（引擎接入之后生效），第 1 步之前在下电链里释放，与核 0 的链同一处。

失败与回退（`RkgVidVenc1UpFailPlan`）：第 1、2 段没有要收的（第 2 段的入口已回退到核 1 断电，第 5 段的复位入口自己关闭它打开的组）；第 3～5 段只执行核 1 的下电表；第 6、7 段还要关闭两组分页；第 7 段先把两组的屏蔽写回 0。回退的范围只有核 1 自己的四项，编码核 0 与它的分页、vdec0 与 AV1 都不受影响。

下电链与编码核 0 同一次序，步骤与失败出口如下：

| 步 | 动作 | 失败时 |
|---|---|---|
| 1 | 两组的 `INT_MASK` ← 0（`RkgVidVencSeqChainDown` 的前两笔） | 写失败仍继续：关闭分页的第 3 子步会再写一次 0 |
| 2 | `0x020` ← 0 | — |
| 3 | `0x024` ← `0x3FF` | — |
| 4 | 清引擎 4 的队列（`RkgVidEngPowerDownStop`：清引擎 4 的整队，清掉了已经启动的队首或引擎 4 还有扣留时先复位核 1；复位过之后重写第 1～3 步的四笔屏蔽） | 复位失败：单元可能仍在访存，不关闭分页、不下电、不还扣留，写一行 `E`；复位入口的"能否访问编码核 1"判定拒绝时一笔不写、不标失效，下电链在这里把核 1 标为失效，核 0 的下电链随后在第 7 步的判定上停下、不执行核 0 的下电表 |
| 5 | 清"编码核 1 在运行"（关闭分页之前） | — |
| 6 | 两组关闭分页（先组 1、后组 0，各 5 子步） | 状态记为"失效"，写一行 `E`，不下电 |
| — | 还引擎 4 的扣留（`RkgVidShadReleaseHeldEng`）：分页已关，核 1 不会再按扣住的影子页表访存 | — |
| 7 | 核 1 的下电表（`RkgVidVenc1SeqPowerOff`，3 个设计步 6 子步） | 状态记为"失效"，写一行 `E` |

- 次序照编码核 0、不照 vdec1：两个核是同一个 IP，复位入口是同一份约定（进入时"编码核 1 在运行"为真，复位成功之后把两组 `INT_MASK` 写回 3），核 0 的链已按这份约定写好并上过板；被中止的作业只在"在运行"为真时才读得到状态段，先停单元使核 1 上被中止的作业与核 0 一样带回读数。
- 第 4 步的复位入口进入时标志为真，成功之后把两组 `INT_MASK` 写回 3；因此复位过之后重写一次第 1～3 步的四笔屏蔽，关闭分页与下电期间不会有中断到来。
- 第 1 步之前先停引擎 4 的超时定时器与复位工作项（`RkgVidRstDone`），上电链在置"编码核 1 在运行"之后建立它们（`RkgVidRstInit`）。
- `Enc1On` 为假时一笔寄存器都不写；已上电但两块窗口已经解除映射时同样一笔都不写，写一行 `W` 记下两块窗口的指针。
- 核 1 已失效时不再读写它的窗口：先清引擎 4 的队列（失效的核不会再完成作业），再清掉电源状态；"编码核 1 在运行"为假时只执行核 1 的下电表（PMU 与 CRU），为真时（屏蔽没有写进去，ISR 仍在认领并清源）整条不执行、单元保持上电。各写一行 `W`。
- 核 1 的下电失败不阻断编码核 0 与 vdec0 的下电链：核 0 的下电链仍然屏蔽、清标志、关闭分页，但核 1 仍带电时不执行核 0 的下电表，核 0 标为失效（见上面"下电链"的第 7 步）。

## VEPU121 四核（单元 6）的结果读回

四个 JPEG 编码核各是一个编码节点（引擎 7～10，节点 `VEPU121-0`～`3`），结果环照编码核 0 的同一套机制随上下文：引擎描述带 `UserSeqOff`（`RKG_VID_SUB_ENC_PRIV.UserSeq` 的偏移，16400，提交私有数据末尾的 8 字节）与 `ResultPut`，`RkgVidEngHasResultRing` 对四个引擎为真，`RkgCreateVideoContext` 经现有路径挂 16 项的结果环，Escape `VIDEO_ENC_RESULT`（0xE0A）按用户序号取回——0xE0A 的定位链收单元 3 与单元 6 两个编码单元，单元 6 的上下文与单元 3 的经同一个入口，入口语义不变。作业的笔序与判定表见[作业执行与完成](../../engine/jobs/design.md)的 VEPU121 两节，现状接口与日志行见[编码单元（内核）的接口](reference.md)第 6 节。

设计选择与编码核 0 的读、填分工相同：

- 读回放在本核的硬件文件（`video_jpege_hw.c` 的 `RkgVidJpegeResultSnap`）：DPC 在 `VidJobLock` 内、清在执行标志之前先经引擎描述的 `EncSnap`（`vidEngJpege0EncSnap`～`3`，`driver/video_jpege_hw.c`）锁存寄存器读数，放锁后再由 `ResultPut`（`vidEngJpege0ResultPut`～`3`）写进上下文结果环（非 DPC 收尾路径由 `ResultPut` 作为最后的处理直接读回），避免出队清忙标志后与另一处理器启动的下一作业发生并发竞争。四个核的差别只在按核号的表（窗口基址、电源单元），一个带核号的入口按表取基址，不写四份读数代码。
- 只读 `0x0D4`（码流位数）与 `0x1A0`（`MB_CTRL` 诊断）两个寄存器；`0x1B4` 用 ISR 存下的原值——ISR 认领时已写 `0x1B4` ← 0 清源，DPC 再读只会读到 0，读不回判定依据的那一份。换算在 `video_jpege_calc.h` 的 `RkgVidJpeResultFill`（纯函数，主机单测同一份）：`Status` 取存根、`BsBytes` = `0x0D4 >> 3`（硬件按 64 位访问计数，MPP 与主线同样除以 8；除以 8 放内核，库与探针不必知道硬件单位）、`BsPtr` = `0x0D4`、`EncState` = `0x1A0`，其余五项恒 0。
- 输出缓冲满（`0x1B4` 的 bit5，`RKG_VID_JPEGE_JOB_BUF_FULL_BIT` = `0x20`）按带状态的完成回写结果环、同步静默核寄存器且不触发单引擎异步复位：当输出达到 `0x0D4` 容量上限时，硬件置起 bit5 并在上限处停止写入，不属于总线错或死锁；主线在中断中清源与 `AXI_CTRL` 并结束作业交回用户态，仅在看门狗超时才复位单元 `[参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:405-421][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu_hw.c:489-496][参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/hantro_drv.c:97-129]`。若在 WDDM 异步提交模型下将纯缓冲满归入 `ErrMask` 并排异步 CRU 引擎复位（CRU 复位会清空本核 IOMMU 分页，只能在 `PASSIVE_LEVEL` 工作项重开），用户态收到缓冲满状态后紧接提交的扩容重编作业会因引擎处于复位待处理而被挂为不执行（`ReadOk` = 0）。因此 `RkgVidJobJpege` 将 bit5 归入 `DoneBit`（`0x26`），`ErrMask` 仅保留 bit4 总线错与 bit6 硬件超时（`0x50`）：无总线错、超时与 IOMMU 页错误时判为 `RKG_VID_JOB_DONE`，在 `RkgVidJpegeResultSnap` 读完 `0x0D4` 与 `0x1A0` 后立即同步将本核 `0x19C`（停编码）与 `0x0D8`（清 AXI 控制）写 0 并写 `0x1B4` 清除位（不拉 CRU 复位线以保留 IOMMU 分页），回写 `0x1B4` 原值与 `0x0D4` 长度写入结果环（由用户态 `venc_jpeg_result` 按 `Status` 的 bit5 返回 `VENC_JPEG_RES_STATUS`），并在 `vidEngJpegeResultPutCore`（`driver/video_jpege_hw.c`）中按每核首次出现输出一行 `I` 级日志（核号、栅栏号、`0x1B4` 原值、`BsBytes` 与同步静默且不复位处置），后续仅计数。
- 读的判据与 ISR 同一份：执行作业的那个核"在运行"（它自己的电源单元）、整块窗口已映射。不满足或这一项不该读（不执行的作业、启动失败）时按"没有读"填——判定与栅栏号仍然填写、寄存器各字段 0、`ReadOk` = 0，不跳过这一项：用户态等的是这个用户序号，缺项会让它等到超时。没有 ISR 读数的两条路（软件 2 秒超时、清队列上报中止的作业）没有 `Status` 来源，同一填法。
- VEPU121 不是谁的第二引擎，执行核就是本引擎对应的核：包装不需要像编码核那样按节点内引擎序选核（`RkgVidVencCoreOfOrd`），核号在描述里就已确定。

## 调用与并发

- 全部函数是纯函数，没有锁、没有 IRQL 限制；调用者在 `PASSIVE_LEVEL`、持 `CtlLock` 调用执行器与判定，与 vdec0、AV1 的调用点相同。原因：上电、下电与复位要写 PMU 与 CRU，GPU 自己的上电与调频也在 `CtlLock` 下写同一组寄存器。
- MMIO 回调由调用者提供（`RKG_VID_SEQ_CB` 的读、写、延时 1 µs 与写前通知）。写 PMU 的每一笔之前，调用者落盘日志，某一笔使整机停止响应时，断电重启后的日志文件最后一行就是那一步。
- 快照必须在每次判定之前重读：上电表进行中 PMU 与 CRU 的读数一直在变，判定用的是判定那一刻的值。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 平台纯逻辑放在头文件 | `test\run-core.ps1` 只链接固定的几份 `.c`，纯函数放头文件后驱动与主机单测包含同一份代码，表与判定不会走样 | 放在 `.c` 里，单测另链接一份 | — |
| 快照另立结构，PMU 与 GPLL 段复用 vdec0 的寄存器 | vdec0 的诊断出参布局不变；PMU 与 GPLL 是同一组寄存器，读一次两边都覆盖 | 扩 `RKG_VID_SNAP`，或给编码核另读一份 GPLL | [电源域与时钟的硬件事实](../../platform/power-clock/platform.md)的 PMU 一节 |
| 上电判定按核拆成两个入口 | 核 0 与核 1 的断电条件不同：核 0 要求两核都断电，核 1 以核 0 已上电为前提 | 一个入口按核参数选择位 | [电源域与时钟的设计](../../platform/power-clock/design.md)的编码核一节 |
| 目标分频取 GPLL 整数分频与常开固定源 | 与 vdec0 的同一理由：GPLL 固定 1188 MHz；AUPLL 随音频设置变化，CPLL 与 GPU 的 750 MHz 档共用 | 照固件留下的 CPLL ÷3 与 AUPLL ÷1 | `[参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:1731-1743]` |
| 上电表第 1 步关闭本核的全部门控 | 切换分频与电源域期间，下游时钟要按设备树列出的表重新打开；先关闭再打开不会出现中间组合 | 沿用当前的门控状态直接切换 | `[参考: ext-src/linux-mainline-video/drivers/pmdomain/rockchip/pm-domains.c:647-695]` |
| 复位线表放在本模块，上电表不含复位 | 复位不是上电的必要步骤：上电表只做电源、时钟与握手，复位由调用者按单元状态决定何时执行 | 每次上电都拉一次复位线 | [复位的设计](../../platform/reset/design.md) |
| 复位表不拉 BIU 的两位 | 设备树的两核没有列这两根；厂商驱动也只拉列出的三根 | 五根一起拉 | `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvenc2.c:2474-2480]` |
| 上电、下电与复位入口不带回退 | 回退范围取决于调用点已经做到哪一步（分页是否已打开、另一核是否已上电），由调用者按已执行的步骤计算 | 在入口里写死回退表 | [电源域与时钟的设计](../../platform/power-clock/design.md)的 AV1 一节 |
| 上电链的前置条件是五项布尔状态，不含 vdec0 与 AV1 | 编码核的上电不经过 `PD_VDPU`，三个单元的电源域与门控互不重叠；链与 vdec0、AV1 互不连坐，vdec0 的链提前返回时编码仍然上电 | 照 AV1 把编码的链接在 vdec0 的链成功之后 | `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:904-951]` |
| 上电链用 `RkgVidVencUnitUp`，不另写回退 | 上电表的失败要按已执行的子步回退到断电，探测与链对同一件事只有一套逻辑；链额外的失败阶段由 `RkgVidVencUpFailPlan` 决定 | 链里直接执行上电表再自己算回退 | — |
| 失败阶段与要关的部分放进纯结构 | 单测能逐个阶段核对回退范围，链的硬件侧只按结构行事；结构里没有别的单元，回退不会误关 vdec0 与 AV1 | 在 `RkgVidVencLifeUp` 里按步号写一串 if | — |
| 编码核 1 的下电次序照编码核 0、不照 vdec1 | 两个核是同一个 IP、同一份复位入口约定：进入时标志为真则复位之后置回标志并把两组 `INT_MASK` 写回 3，核 0 的链已按这份约定写好并上过板；被中止的作业在"在运行"为真时才读得到状态段，核 1 与核 0 的结果环口径一致 | 照 vdec1 先清标志、后停单元：复位入口进入时标志为假，省掉一次重写屏蔽，代价是核 1 上被中止的作业结果 `ReadOk` 为 0，两个编码核的下电链次序不同 | [多核调度的设计](../../engine/multicore/design.md)的"编码核 1 的下电链与编码核 0 同一次序" |
