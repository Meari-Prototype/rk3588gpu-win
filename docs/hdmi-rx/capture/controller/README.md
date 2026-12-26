---
id: HRX-CAP-CTRL
title: HDMI 接收控制器
paths:
  - acpi/gpu0-ssdt.asl
  - hdmirx/hrx_regs.h
  - hdmirx/hrx_calc.h
  - hdmirx/hrx_calc_pwr.h
  - hdmirx/hrx_calc_phy.h
  - hdmirx/hrx_calc_sig.h
  - hdmirx/hrx_calc_sigfsm.h
  - hdmirx/hrx_edid.h
  - hdmirx/hrx_hw.c
  - hdmirx/hrx_diag.h
  - hdmirx/hrx_signal.c
  - hdmirx/hrx_diag.c
  - test/hosttest_hrx.c
  - test/hrx/hosttest_hrx.h
  - test/hrx/test_res.c
  - test/hrx/test_power.c
  - test/hrx/test_edid.c
  - test/hrx/test_diag.c
  - test/hrx/test_signal.c
  - test/hrx/test_sigstate.c
  - driver/dispout_edid.c
---
# HDMI 接收控制器

本模块为接收控制器上电、写 EDID、控制热插拔、检测信号源的 5V，配置 PHY，等待信号锁定并识别时序与色彩格式，生成信号描述；并规定测试 ACPI 表中接收控制器节点的内容。

## 职责

- 负责：`HRX0` 节点的资源；接收控制器的时钟、复位、引脚复用与 GRF 位；只读快照与"能否上电""能否访问"两项判定；上电与下电；EDID 的生成、写入与回读；HPD；5V 检测；子模块初始化与 PHY 配置；信号状态机、锁定、时序与色彩格式识别、AVI 信息帧；信号描述；开关 `HdmiRxEnable`、`EdidProfile` 的含义。
- 不负责：帧 DMA、缓冲与格式转换，归[帧写入与缓冲](../frame-dma/README.md)（`HRX-CAP-FDMA`）。
- 不负责：驱动骨架、资源解析与寄存器块的映射、日志环、诊断属性集的入口与 `hrxdiag`，归[Windows 采集接口](../avstream/README.md)（`HRX-CAP-AVS`）。本模块提供诊断请求的硬件部分。
- 不负责：音频 FIFO、音频时钟与 I2S7，归[输入音频](../audio/README.md)（`HRX-CAP-AUD`）。
- 不负责：`PD_VO1` 与显示输出共用的父时钟。本模块仅检查它们已打开。
- 不负责：测试 ACPI 表的编译、核对与安装，归[ACPI 表](../../../install/acpi/README.md)（`INS-ACPI`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| ACPI 节点 | `HRX-CAP-CTRL-ACPI` | `HRX0` 的硬件 ID 与资源 | `acpi/gpu0-ssdt.asl` |
| 寄存器与快照 | `HRX-CAP-CTRL-REG` | 寄存器定义、29 个寄存器的快照、解码与两项判定 | `hdmirx/hrx_regs.h`、`hdmirx/hrx_calc_pwr.h`（由伞头 `hrx_calc.h` 包含）、`hdmirx/hrx_hw.c` |
| 上电与下电 | `HRX-CAP-CTRL-PWR` | 步骤表、执行器、回读核对、回退与"失效"状态 | `hdmirx/hrx_calc_pwr.h`、`hdmirx/hrx_hw.c` |
| EDID | `HRX-CAP-CTRL-EDID` | 两档 EDID 的生成、写入与回读 | `hdmirx/hrx_edid.h`（生成）、`hdmirx/hrx_hw.c` 的 `HrxHwEdidWrite` 与 `HrxHwEdidReadback` |
| 热插拔与 5V | `HRX-CAP-CTRL-HPD` | 5V 检测脚的配置、GPIO 中断与电平读取、去抖；HPD 的置位与撤销 | `hdmirx/hrx_driver.c`（检测脚的配置 `HrxFiveVPinSetup`、中断连接、ISR 与 DPC）、`hdmirx/hrx_hw.c` 的 `HrxHwHpdSet` 与 `HrxHwFiveVSample`、`hdmirx/hrx_calc_pwr.h` 的去抖 `HrxFiveVDebounce` 与配置序列 `HrxBuildFiveVPinPlan` |
| PHY 与子模块 | `HRX-CAP-CTRL-PHY` | 子模块初始化、PHY 配置、PHY 寄存器的间接读写 | `hdmirx/hrx_calc_phy.h`（步骤表与执行环）、`hdmirx/hrx_hw.c` 的 `HrxHwPhyConfigure`（MMIO、等待与计时） |
| 信号状态机 | `HRX-CAP-CTRL-SIG` | 状态机、锁定、时序与色彩格式、AVI 信息帧、信号变化 | `hdmirx/hrx_signal.c`、`hdmirx/hrx_calc_sig.h`、`hdmirx/hrx_calc_sigfsm.h` |

## 代码位置

下表列出本模块的代码。

| 文件 | 内容 |
|---|---|
| `acpi/gpu0-ssdt.asl` | `Device (HRX0)` |
| `hdmirx/hrx_regs.h` | 接收控制器、PMU、CRU、IOC、GRF、GPIO2 中快照涉及的 29 个偏移与位、选源分频的字段、母钟频率；引脚复用与上下拉的字段（含 5V 检测脚 `GPIO2_B7` 的 `VCCIO3_5_IOC` 0x124 `[15:14]`）；接收控制器自身的 EDID 存储与 HPD 寄存器（`CORE_CONFIG`、`SCDC_CONFIG`、`DMA_CONFIG10`、`DMA_CONFIG11`、`DMA_STATUS14` 及其位） |
| `hdmirx/hrx_calc.h`（伞头）、`hrx_calc_pwr.h`、`hrx_calc_sig.h`、`hrx_calc_sigfsm.h` | 伞头保留资源解析、块表、注册表开关与就绪结论并按顺序包含 7 个自足子头；`hrx_calc_pwr.h` 含纯函数快照表 `HrxSnapRegs`、两项判定 `HrxCheckPowerReady`/`HrxCheckAccessReady`、快照解码 `HrxDecodeSnapshot`（含 5V 检测脚的复用与上下拉）、5V 去抖 `HrxFiveVDebounce`（10 个采样、至少 7 次为 0 判有 5V）、检测脚配置是否就位的 `HrxFiveVPinConfigured` 与配置序列 `HrxBuildFiveVPinPlan`、上电与恢复步骤表的生成 `HrxBuildPowerOnPlan`/`HrxBuildPowerOffPlan` 与执行器 `HrxRunSteps`（回调：读、写、延时、每一步之前的通知）；`hrx_calc_sig.h` 含信号描述的解码 `HrxSignalDecode`、锁定条件判定 `HrxSignalLockCondition`、合理性检查 `HrxSignalTimingValid` 与不通过的是哪一条规则 `HrxSignalTimingReason`、"不支持"判定 `HrxSignalUnsupported`；`hrx_calc_sigfsm.h` 含信号状态机的转换 `HrxSignalTransition`（动作列表、下一状态、下一次等待的毫秒数与未锁定的原因）、信号线程一轮处理的 `HrxSignalPlanRound`（单飞闸被占或收到退出请求时跳过每轮的动作，状态与两个计数不变）、动作的种类与各自的等待 `HrxSignalActionKind`/`HrxSignalActionWaitMs`、三个状态的轮询周期 `HrxSignalStatePollMs`、信号描述的更新与代号 `HrxSignalPublish`/`HrxSignalNextGeneration`（主机单测与驱动共用） |
| `hdmirx/hrx_edid.h` | 纯函数 `HrxBuildEdid`（档位 0 或 1，两块共 256 字节，逐块算校验和）：内容表（[design.md](design.md#HRX-CAP-CTRL-EDID%20EDID)）的两档差异是 VIC 表（第 1 档另加 97、96）、范围限制的行频与像素时钟上限、HDMI 厂商数据块的 TMDS 上限与 HDMI 论坛厂商数据块；时序取值见 [platform.md](platform.md#EDID%20与%20CTA-861)；`HrxBuildEdidVariant` 生成诊断 `REPLUG` 的五种变体（720p、无 YCbCr、无 CTA、SAD 44.1 kHz、QS=0），`HrxEdidBlockSum`/`HrxEdidParseOk` 供驱动侧核对 |
| `hdmirx/hrx_hw.c` | 只读快照 `HrxHwSnapshot`（先读常开域的五类块，再查门控读 `VO1_GRF` 与 `GPIO2`）与两行快照日志；上电 `HrxPowerOn`（"能否上电"判定、每步写前落盘、回退与 FAILED 状态；已上电时幂等返回成功）与下电 `HrxPowerOff`（按上电前快照恢复；IDLE 先撤销 HPD 的两笔写）；只读探测 `HrxHwProbeRead`（先查窗口已映射与"能否访问"，落盘后按 `hrx_diag.h` 的 11 个偏移只读）；EDID 写入与回读 `HrxHwEdidWrite`/`HrxHwEdidReadback`（守卫加落盘后按 [registers.md](../../../external/rk3588-hdmirx/registers.md#EDID%20与热插拔) 的四步：`DMA_CONFIG11` 的从地址与两个使能位、逐字节 `DMA_CONFIG10`、读回走 `DMA_STATUS14`、最后清两个使能位；写入前先撤销 HPD 并记下时刻）、HPD `HrxHwHpdSet`（`SCDC_CONFIG` 的 HPDLOW 读改写与 `CORE_CONFIG` 整字写，撤销时记时刻）、5V 采样 `HrxHwFiveVSample`（读 `GPIO2` `EXT_PORT` bit15 前查 `PCLK_GPIO2`，并核对检测脚的复用与上下拉，间隔 1 ms 采样 10 次）、信号状态机的硬件访问（一次原始读数 `HrxHwSignalRawRead`、信号变化的状态位 `HrxHwSignalStatusRead`、AVI 信息帧的状态位 `HrxHwAviInfoFrameStatus`、数据通路的复位 `HrxHwDatapathReset`、`POWERPROVIDED` 的置与清 `HrxHwPowerProvidedSet`、TMDS 时钟比 `HrxHwTmdsRatioSet`、拔出处理 `HrxHwUnplugHandle`、同步极性的翻转 `HrxHwSyncPolarityToggle`、`axi` 的复位 `HrxHwAxiReset`） |
| `hdmirx/hrx_calc_phy.h`、`hdmirx/hrx_hw.c` | 子模块与 PHY 配置的计划与执行器——`HrxBuildPhyPlan` 生成步骤表（每次上电后的第一次配置在固定 41 步之前先执行 22 步一次性初始化）、`HrxRunPhyPlan` 只经回调读写寄存器与等待、`HrxHwPhyConfigure` 提供 MMIO、1 ms 睡眠、微秒等待与同基准计时，每步结果留在 `HRX_PHY_RESULT.Step`，见 [design.md](design.md#HRX-CAP-CTRL-PHY%20PHY%20与子模块) |
| `hdmirx/hrx_signal.c` | 信号状态机的线程（`HrxSignalStart` 与 `HrxSignalStop`）——三个事件（5V 变化、诊断请求、退出）、每一轮的读数与判定、动作的执行、HPD 的置位与撤销（置位前补足 143 ms，置位的前提是已写入并核对过 EDID；撤销发生在去抖后没有 5V 与等待锁定失败时，信号变化时不动 HPD）、信号描述的更新与状态变化的日志；等待类的动作按 `hdmirx/hrx_calc_sigfsm.h` 的 `HrxSignalActionKind` 与 `HrxSignalActionWaitMs` 分派；驱动计数与状态转换环在每轮提交时计入（`HrxSignalCountRound`），调试开关开着时写原始读数与 AVI 信息帧的转储行（`HrxDebugRound`），见 [design.md](design.md#计数、事件环与调试开关)；诊断 `REPLUG` 由本线程持单飞闸执行（写变体 EDID、按低电平等待、置 HPD），其后各轮记录失锁、重锁与就绪并置完成事件 |
| `hdmirx/hrx_diag.c`、`hdmirx/hrx_diag.h` | 诊断属性 `SIGNAL`（属性号 8）的出参 `HRX_DIAG_SIGNAL`（版本 2，536 字节：状态机状态、是否由状态机管理、`HRX_SIGNAL` 全部字段、最近一次的 `HRX_SIGNAL_RAW`、三个锁定条件、连续失败次数、未锁定原因与进入当前状态以来的毫秒数，以及由原始读数算出的信号源属性、交叉核对、"不支持"的原因码与 TMDS 时钟为 0 的毫秒数，见 [design.md](design.md#信号源属性与交叉核对)）与处理函数 `HrxDiagSignalHandler`（开关为 1 时在 `SigLock` 内复制线程的字段；开关为 0 且已上电时持单飞闸读一次原始读数并解析，不写寄存器、不改状态机；未上电时结果为 `STATUS_DEVICE_NOT_READY`）；`READY` 版本 2 的驱动计数、`EVENTS`（属性号 15，计数与最近 32 次状态转换）与 `DEBUG`（属性号 16，运行时调试开关）与 `REPLUG`（属性号 17，GET 带 8 字节入参，出参 `HRX_DIAG_REPLUG` 64 字节；handler 只登记参数并等 `ReplugDoneEvent`/`SigExitEvent`，不取单飞闸），见 [design.md](design.md#计数、事件环与调试开关) |
| `test/hosttest_hrx.c`、`test/hrx/hosttest_hrx.h`、`test/hrx/test_res.c`、`test/hrx/test_power.c`、`test/hrx/test_edid.c`、`test/hrx/test_diag.c`、`test/hrx/test_signal.c`、`test/hrx/test_sigstate.c` | 本模块的主机单测（骨架 `test/hosttest_hrx.c` 与共用头 `test/hrx/hosttest_hrx.h` 与另外三个采集模块共用，各组在 `test/hrx/` 下按主题分文件：快照表、两项判定与开关在 `test_res.c`，步骤表与执行器、5V 去抖与检测脚的配置、子模块与 PHY 的步骤表在 `test_power.c`，EDID 的写入序列、读出比较、DDC 与 HPD 的读改写、两档 EDID 的生成在 `test_edid.c`，诊断出参的布局与去重键在 `test_diag.c`，就绪结论与信号单测组的锁定条件、时序、色彩格式、合理性、"不支持"、信号源属性与交叉核对在 `test_signal.c`，状态机、信号线程、退出、收尾、计数与事件环在 `test_sigstate.c`。快照表与 EDID、HPD 寄存器的偏移位，Armbian 与 Windows 两组实测输入、全开与全关两组；步骤表与 design.md 的表逐项对照，执行器在模拟寄存器上覆盖全部成功、每一步回读不符、恢复中回读不符三类分支；5V 去抖 7 次与 6 次低电平的边界与开发板五种接线；5V 检测脚的配置序列用开发板快照核对写入值、次序与写入前后的寄存器值；EDID 用 `RkgDispEdidParseEx` 解析核对两档的校验和、VIC 表、首选时序、名称、TMDS 上限与音频描述符，五种诊断变体另核对两块校验和、首选 720p、YCbCr 声明、CTA 存在性、SAD 44.1 kHz 与 QS，另编译 `driver/dispout_edid.c`，不修改它；replug 的受理/就绪/超时纯函数与状态机 LOCKED→WAIT→重锁的动作和计数；信号单测组（锁定条件、时序、色彩格式、合理性、"不支持"五节与状态机的状态、等待、已锁定三节，共八节），输入由解码结果反推、不是开发板读数；信号线程一组（动作的执行顺序、单飞闸被占与收到退出请求时的处置、动作的种类与各自的等待、三个状态的轮询周期、信号描述的更新与代号）；信号线程退出一组（等待数组里退出事件排第一、退出请求置位后线程醒来即退出，输入用开发板转储里的事件状态）；收尾一组（停止设备、移除、进入 D3 与关机等信号线程与单飞闸各最多 2 秒，线程不在时限内退出时取闸、撤销 HPD、下电与设备上下文的归属）） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[ACPI 表](../../../install/acpi/README.md)（`INS-ACPI`）
被依赖：无
<!-- docs-tree:deps:end -->

- 依赖 `HRX-CAP-AVS` 解析的资源与映射的寄存器块、日志环与落盘函数。
- 依赖社区驱动 `rk3xgpio` 提供 5V 检测脚的 GPIO 中断；中断不可用时改为轮询，见 [design.md](design.md#HRX-CAP-CTRL-HPD%20热插拔与%205V)。
- 依赖显示输出保持 `PD_VO1` 上电与共用父时钟打开。

## 本目录的文件

- [design.md](design.md)：`HRX0` 节点、快照与两项判定、上电与下电步骤表、EDID 的内容、5V 与 HPD、PHY 初始化、信号状态机、并发、失败与回退、设计选择。
- [platform.md](platform.md)：本模块用到的硬件事实与 CTA-861 的时序，逐条标出处；Windows 下的读数。
- [testing.md](testing.md)：主机单测、开发板测试与验证记录。
