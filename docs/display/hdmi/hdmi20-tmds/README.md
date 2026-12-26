---
id: DSP-HDMI-H20
title: HDMI 2.0 高码率
paths:
  - driver/dispout_ddc.c
  - driver/dispout_calc.c
  - driver/dispout_hdmiqp.h
  - driver/dispout_hdmiqp.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_core.c
  - driver/dispout_hpd.c
  - driver/dispout_mode.c
---
# HDMI 2.0 高码率

TMDS 字符率在 340～600 MHz 之间的输出：源端开扰码、TMDS 时钟走 1/40 档，并经 DDC 写显示器的 SCDC 让显示器跟着换比率与解扰码。字符率高于 600 MHz 的模式不报：HDMI 2.1 的 FRL 链路不实施。按机制分成三个微模块。

## 职责

- 负责：按显示器的 EDID 计算这台显示器能收的最大字符率（链路上限），高于它的模式不报。
- 负责：链路计划。按像素时钟、位深、EDID、链路上限、回退开关与显示器是否声明 SCDC，计算字符率、码率、要不要扰码、走哪一档时钟比，以及七种拒绝原因。见 [design.md › DSP-HDMI-H20-LINK](design.md#DSP-HDMI-H20-LINK%20链路计划与开关)。
- 负责：点亮与换模式时按字符率决定扰码与 1/40 时钟比，在控制器配置之后、PHY lane 之前写显示器的 SCDC 与源端扰码。见 [design.md › DSP-HDMI-H20-LINK](design.md#DSP-HDMI-H20-LINK%20链路计划与开关)。
- 负责：关输出时排在关图层与撤回视频端口之前关扰码；显示器重新上电或插拔之后按当时的 EDID 重做，并按秒守护显示器的配置位。见 [design.md › DSP-HDMI-H20-WATCH](design.md#DSP-HDMI-H20-WATCH%20SCDC%20守护)。
- 负责：经 DDC 写一个字节与读写显示器 SCDC；I2CM 软复位之后先丢弃一笔。见 [design.md › DSP-HDMI-H20-DDC](design.md#DSP-HDMI-H20-DDC%20SCDC%20传输与丢弃一笔)。
- 负责：每口的链路状态记在软件里，供诊断与守护判读。
- 不负责：EDID 里三种能力块的识别与链路上限的算法，归 [EDID 读取与解析](../../monitors/edid/README.md)（`DSP-MON-EDID`）。
- 不负责：1/40 档写进哪些 PHY 寄存器，归 [HDMI PHY 与锁相环](../phy-pll/README.md)（`DSP-HDMI-PHY`）。
- 不负责：控制器配置的六步与 AVI 信息帧，归 [HDMI 控制器](../controller/README.md)（`DSP-HDMI-CTRL`）。执行入口的代码位置在那个模块里，本模块管链路的外部事实、算法与顺序。
- 不负责：什么时候点亮、什么时候换模式，归[第一个口的模式切换](../port0-mode-switch/README.md)（`DSP-HDMI-P0SW`）与 [VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）。
- 不负责：热插拔线程本身的节拍与 HPD 状态，归[热插拔](../../monitors/hotplug/README.md)（`DSP-MON-HPD`）。本模块只在它的轮询末尾占一拍。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| SCDC 传输与丢弃一笔 | `DSP-HDMI-H20-DDC` | 经 I2CM 读写显示器 SCDC 的一个或多个字节；I2CM 按需初始化，软复位之后先丢弃一笔；按口 DDC 锁与失败去重 | `driver/dispout_ddc.c` 的 `RkgDispDdcAccess`、`RkgDispDdcHpdHigh`、`RkgDispDdcRead`、`RkgDispDdcWrite`、`RkgDispDdcMod`、`RkgDispDdcWaitDone`、`RkgDispDdcFlush`、`RkgDispDdcElapsedMs`、`RkgDispDdcUnmap`、`RkgDispDdcRecover`、`RkgDispDdcReadByte`、`RkgDispDdcWriteByte`、`RkgDispDdcCount`、`RkgDispDdcInit`、`RkgDispDdcScdcDiag`、`RkgDispDdcXferTell`、`RkgDispDdcXferLevel`、`RkgDispDdcXferFail`、`RkgDispDdcXferStart`、`RkgDispDdcXferStop`、`RkgDispDdcScdcRead`、`RkgDispDdcScdcReadEx`、`RkgDispDdcScdcWrite`、`RkgDispDdcScdcWriteEx`；`driver/dispout_calc.c` 的 `RkgDispCalcDdcIctrl0`、`RkgDispCalcDdcSclConfig`、`RkgDispCalcDdcStartActs`、`RkgDispCalcDdcByteActs`、`RkgDispCalcDdcFailLevel` |
| 链路计划与开关 | `DSP-HDMI-H20-LINK` | 链路计划与七种拒因；这一拍动哪几步；开扰码、关扰码、重写显示器 SCDC 的入口与日志 | `driver/dispout_calc.c` 的 `RkgDispCalcLinkPlan`、`RkgDispCalcLinkPlanName`、`RkgDispCalcScdcTmdsWrite`、`RkgDispCalcScdcByteValid`、`RkgDispCalcPort1LinkStateInit`、`RkgDispCalcScdcSourceVersion`、`RkgDispCalcLinkStateFromSnapClock`、`RkgDispCalcLinkStateName`、`RkgDispCalcLinkSteps`；`driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpScdcRead8`、`RkgDispHdmiQpScdcWrite8`、`RkgDispHdmiQpHpdHigh`、`RkgDispHdmiQpLinkWhy`、`RkgDispHdmiQpScdcClear`、`RkgDispHdmiQpTmdsText`、`RkgDispHdmiQpScrambWrite`、`RkgDispHdmiQpLinkDone`、`RkgDispHdmiQpLinkSet`、`RkgDispHdmiQpLinkOff`、`RkgDispHdmiQpScdcRestore` |
| SCDC 守护 | `DSP-HDMI-H20-WATCH` | 每秒一拍读显示器的 `0x20`/`0x21`/`0x40`、判健康、掉了就重写；宽限期；第一个口的放行 | `driver/dispout_hpd.c` 的 `RkgDispHpdScdcWatch`；`driver/dispout_calc.c` 的 `RkgDispCalcScdcHealth`、`RkgDispCalcScdcHealthName`、`RkgDispCalcScdcWatchHealth`、`RkgDispCalcScdcWatchStep`、`RkgDispCalcScdcGraceStart`、`RkgDispCalcScdcGraceActive`、`RkgDispCalcScdcWatchFailLevel`、`RkgDispCalcScdcWatchHold`、`RkgDispCalcScdcWatchHeldLevel`、`RkgDispCalcPort0ScdcWatch`、`RkgDispCalcScdcErrReadGate`、`RkgDispCalcScdcErrLane`、`RkgDispCalcScdcErrCounts` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_ddc.c` | 经 DDC 写一个字节、读写显示器 SCDC 的入口、一次传输里的按口 DDC 锁、I2CM 初始化与丢弃那一笔 |
| `driver/dispout_calc.c` | `0xF4` 的三段取值、链路计划、这一拍的写入决定、SCDC 字节的取值与校验、宽限期与健康判定（纯函数） |
| `driver/dispout_hdmiqp.h` | 链路计划的接口与拒因码、`SCRAMB_CONFIG0` 的偏移、SCDC 寄存器号与位、开与关与重写的执行入口原型 |
| `driver/dispout_hdmiqp.c` | 开扰码、关扰码与重写显示器 SCDC 的三个执行入口 |
| `driver/dispout.h` | `Disp->Link[]`（每口的链路状态与最后读数） |
| `driver/dispout_state.h` | 链路记录的类型 `RKG_DISP_LINK`；`Disp->Ddc.DdcLock[]` 与 SCDC 失败的去重位图、计数；只经 `driver/dispout.h` 包含 |
| `driver/dispout_core.c` | `Disp->Link[]` 与 `DdcLock[]` 的初值 |
| `driver/dispout_hpd.c` | 热插拔线程里每秒一次的 SCDC 守护 |
| `driver/dispout_mode.c` | 诊断查询 0xE04 的现场读错误计数 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 排障

本模块在开发板上出过的三个问题：每秒重写显示器的 SCDC、点亮后第一次守护拍重写、冷开机掉一次 HPD。

| 现象（原文） | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 4K60 下守护每秒重写：`W disp.hpd: scdc watch port 1: tmds config bits lost (scdc 0x20 0x90, 0x21 0x90, 0x40 0x90; ...)`，`gpudiag link` 的 `restores` 每秒加 1；`link set` 行写 `sink version 144`、`scdc tmds_config 0x90 -> 0x93` | I2CM 软复位之后的第一笔在数据进 `RDDATA` 之前就报完成位，单字节的 SCDC 读取到的是上一次 DDC 读剩下的字节（这里是 Pixio EDID 的末字节 `0x90`）；读改写再把它写进显示器的 `0x20` | 四个寄存器读到同一个字节、且随前一笔 DDC 读变：是旧字节。设 `HdmiTestMask` = `0x400` 看 `disp.ddc: scdc diag` 行，丢弃那一笔的 `polls` 很小、`rddata` 与 1 ms 后的值不同 | 事务开头不软复位；每次软复位之后先读一笔本从机的只读寄存器丢掉（SCDC 读 `0x01`）、等 1 ms 再做真正的读写；`0x20` 只整字写 `0x02`、`0x03`、`0x00`；守护先判读数合不合规范，不合规范只读不写。见 [platform.md › 软复位之后的第一笔](platform.md#软复位之后的第一笔) |
| 4K60 点亮后约 0.6 s 的第一次守护拍出现 `W disp.hpd: scdc watch port 1: sink is not descrambling (scdc 0x20 0x03, 0x21 0x00, 0x40 0x00; char rate 594000 khz, state on) -> rewrite the sink tmds config` | Pixio 在点亮后第一次守护拍仍未报解扰；运行中快照能读到 `0x01`，说明需要锁定时间，具体时延未测。不设宽限期时守护不留锁定时间，第一拍读到"没解扰"就重写 `0x20`。`0x20` 本身已是 `0x03`，丢的不是配置位 | 看 `0x21 0x00` 与 `W` 行离 `port 1 link set: ... state on` 的时间（约 0.6 s）；`gpudiag link` 的 `scdc20 0x03`、`scdc21` bit0 = 0。对照 `ScdcGraceMs` = 0 时能复现 | 缺省 2000 ms 宽限期内"没解扰"只记 `D` 行、不重写；配置位丢失仍然重写。见 [design.md › 点亮或换模式后的 SCDC 宽限期](design.md#点亮或换模式后的%20SCDC%20宽限期) |
| 冷开机时系统第一次给 Pixio 提交 4K60，`port 1 mode change to 3840x2160` 之后约 1.45 s 出 `hdmi1 status change ... connected 0`，约 0.55 s 后接回；之后系统退回 1080p | 显示器自身的行为，与守护重写无关。缺省宽限期下三次冷开机掉 HPD 之前都没有 `W` 行；`ScdcGraceMs` = 0 时有 `W` 行，掉 HPD 的时刻同样在换模式行之后 1.44～1.46 s。运行中 1080p → 4K60 不掉 | 量 `port 1 mode change to 3840x2160` 到 `connected 0` 的时间差，看两行之间有没有 `W ... rewrite` 行 | 驱动不处理。掉 HPD 后按普通拔插走，接回后系统回到 1080p，桌面正常 |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 三个微模块的触发条件、链路计划与拒因、三档状态、写入决定、开与关的顺序、守护的一拍、锁与并发、设计选择 |
| [platform.md](platform.md) | 显示器的 SCDC 寄存器、源端要写的两个偏移、经 DDC 写一个字节、第一个口的 DDC、门槛与上限、开发板实测值 |
| [reference.md](reference.md) | 只读观察面 0xE04 `DISP_LINK` 与 `gpudiag link`：每一格读什么、值由谁填、三档扰码状态、新鲜度与"没读过"的记法、现场读错误计数的门判与预算、日志行 |
| [testing.md](testing.md) | 电脑回归、正式构建、开发板上用 `gpudiag link` 读哪几格与逐步期望、验证记录 |

## 术语

| 术语 | 定义 |
|---|---|
| 链路计划 | 一条模式的字符率、码率与"要不要扰码、走哪一档时钟比"的计算结果 |
| 链路上限 | 按显示器 EDID 计算得到的这台显示器能收的最大字符率 |
| 扰码状态 | 这一口当前有没有开源端扰码；因为读不回来，只能记在软件里。"未知"表示本驱动没有在这一口上写过扰码 |
| 丢弃那一笔 | I2CM 每次软复位之后、真正的传输之前先发的那一笔读，结果丢掉：SCDC 读显示器 `0x01`，HDCP 探测读 `0x3A` 的 `0x40`，读 EDID 读 `0x50` 的 `0x00` |
| 写入决定 | 按扰码状态、要不要扰码、显示器有无 SCDC 与真实 HPD 计算得到的"这一拍动不动、动哪几步"；返回 0 是零写入 |
| 守护的一拍 | 热插拔线程每 1 s 对第二个口做的那一次"读三个读数 → 判健康 → 需要时重写显示器的两位" |
| 1/40 时钟比 | 扰码时 TMDS 时钟线运行字符率的 1/4（每位 1/40）；其余是 1/10 |
| SCDC | 显示器上经 DDC 访问的状态与控制寄存器组，I2C 从机地址 `0x54` |
