---
id: DSP-HDMI-P0SW
title: 第一个口的模式切换
paths:
  - driver/dispout_calc.c
  - driver/dispout_regs.h
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_mode_k.h
  - driver/dispout_diagout.h
  - driver/dispout_mode.c
  - driver/dispout_vidpn.c
  - driver/dispout_core.c
  - driver/dispout_hdptx.c
  - driver/dispout_hdmiqp.c
  - driver/dispout_ddc.c
  - driver/dispout_flip.c
  - driver/dispout_hpd.c
  - driver/dispout_child.c
  - driver/dispout_vop2.c
  - test/hosttest_disp.c
---
# 第一个口的模式切换

启动时把第一个口（丝印 HDMI 1，VP2、ESMART2 与 PHY0）的整组寄存器读成只读快照。开关 `FirstPortModeset` 非 0 时第一个口由本驱动接管：停止设备时按快照写回，让第一个口回到固件设的样子；还按目标 0 的模式表改写它的时序、PHY0 与图层窗口。开关为 0 时不写回，寄存器留给固件。按机制分成十一个微模块。

## 职责

- 取快照：`RkgDispStart` 读回 VP2 时序之后，按项表把 87 个寄存器读一遍（其中一项是 3D 表控制寄存器；开关 `ColorTransform` 缺省为 1，注册表写 0 时没有这一项，共 86 项），存进 `RKG_DISP.Post.Port0Snap`；再判一次第一个口的时钟：按 VP2 时序算的时钟、它的 1000/1001 一档与按 PHY0 寄存器反算的时钟依次与 PHY0 的 12 项核对，定下两个量——固件实际在出的像素时钟与写回时重走 PHY0 用的时钟。见 [design.md › DSP-HDMI-P0SW-CLK](design.md#DSP-HDMI-P0SW-CLK%20第一个口的时钟)。
- 按快照写回：按项表的倒序把快照写回去，每项读现值再按掩码合入，发一笔端口 0 的 `CFG_DONE` 并等提交位自清；自快照以来换模式写过 PHY0 时，写回最先按写回用的时钟重走 PHY0 的初始化。见 [design.md › DSP-HDMI-P0SW-REV](design.md#DSP-HDMI-P0SW-REV%20整组写回与停止顺序)。
- 写回前判第一个口的显示器换过没有、当前这台收不收得下快照的时序；收不下时不写快照的时序，只把扫描地址交回固件帧缓冲。见 [design.md › DSP-HDMI-P0SW-WBCHK](design.md#DSP-HDMI-P0SW-WBCHK%20写回前的显示器判定)。
- 整组写回之后：写回那一笔 `CFG_DONE` 确认自清后，光标图层绑着时由硬件光标在同一把锁里另发一笔 `CFG_DONE` 重绑；没自清时不重绑，光标记为没绑。停止设备的写回之后不重绑。见 [硬件光标 › 整组写回之后](../../scanout/cursor/design.md#DSP-SCAN-CURS-AFTER%20整组写回之后)。
- 换模式：开关为 1、源 0 接目标 0、不在复制模式、这一源有 pinned 模式时，按目标 0 的模式表换第一个口的时序。第 0 步先判写回用的时钟与窗口几何，再只读核对固件做好的一次性准备。见 [design.md › DSP-HDMI-P0SW-SET](design.md#DSP-HDMI-P0SW-SET%20换模式)。
- 目标 0 的模式表：第一个口的 EDID 给出的模式 ∩ 有锁相环参数，与第二个口同一条规则（同一像素时钟上限、宽高上限与去重），固件模式在表里时排第一。见 [design.md › DSP-HDMI-P0SW-MTBL](design.md#DSP-HDMI-P0SW-MTBL%20目标%200%20的模式表)。
- 端口 0 只扫长度够当前窗口的缓冲；不够时扫描固件帧缓冲；两条路都不够长时关掉图层、等翻页送来够长的缓冲。见 [design.md › DSP-HDMI-P0SW-BUF](design.md#DSP-HDMI-P0SW-BUF%20桌面窗口的待写描述)。
- 换模式失败后按快照写回，再排一次 10 秒后看垂直同步的重写回；一次失败只排一次。见 [design.md › DSP-HDMI-P0SW-RETRY](design.md#DSP-HDMI-P0SW-RETRY%2010%20秒重写回)。
- hdmi0 的两道访问守卫：三路时钟全开才放行 `0xB0` 以上的偏移；每笔访问过一个按方向分开的白名单，名单含第一个口音频配置用的偏移。I2CM 每次软复位之后先丢弃一笔。见 [design.md › DSP-HDMI-P0SW-ACC](design.md#DSP-HDMI-P0SW-ACC%20hdmi0%20的访问守卫与%20SCDC)。
- 停止设备时按步骤表先停热插拔线程、再停 10 秒重写回线程、解绑光标（绑着时）、按快照写回（开关非 0 时）、最后交还扫描地址。见 [design.md › DSP-HDMI-P0SW-REV](design.md#DSP-HDMI-P0SW-REV%20整组写回与停止顺序)。
- 第一个口的插拔：拔掉时清 EDID 缓存与目标 0 的模式表，接上时重读 EDID 并上报连接。时钟在取快照时一次判完，接上这一刻不再补核。见 [design.md › DSP-HDMI-P0SW-HPD](design.md#DSP-HDMI-P0SW-HPD%20第一个口的插拔)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 项表与写回顺序 | `DSP-HDMI-P0SW-TAB` | 哪些寄存器、块内序号、读改写的掩码、写回顺序、提交点与合入算式 | `driver/dispout_calc.c` 的 `RkgDispPort0SnapTable`、`RkgDispCalcSnapItem`、`RkgDispCalcSnapRestoreItem`、`RkgDispCalcSnapCommitAfter`、`RkgDispCalcSnapMerge`、`RkgDispCalcSnapRestoreWrites`、`RkgDispCalcSnapRestoreRelock`、`RkgDispCalcPort0PhyTouchedNext`；`driver/dispout_regs.h` 的 `RKG_DISP_SNAP_ITEM` 与每块项数 |
| 取快照 | `DSP-HDMI-P0SW-SNAP` | 按项表读第一个口、存值、打值行与计数行；记下当前窗口与 Cluster 项是否取全 | `driver/dispout_mode.c` 的 `RkgDispSnapshotPort0`、`RkgDispModeReadFirstPortModeset`、`RkgDispModeSnapSlot`、`RkgDispModeSnapRead`、`RkgDispModeSnapCaptured`、`RkgDispModeSnapWin`、`RkgDispModeSnapWhyLog`、`RkgDispModeLogPort0Avi`；`driver/dispout_calc.c` 的 `RkgDispCalcPort0WinFromRegs` |
| 快照时钟的判定 | `DSP-HDMI-P0SW-CLK` | 按 VP2 时序、它的 1000/1001 一档与 PHY0 寄存器反算的三个候选核对 PHY0 的 12 项，再判 PHY0 在不在出像素时钟，定下"固件实际在出的像素时钟"与"写回重走 PHY0 用的时钟"两个量；只有无从写回时换模式才在第 0 步拒绝 | `driver/dispout_mode.c` 的 `RkgDispSnapshotPort0`、`RkgDispModeSnapClockMatches`、`RkgDispModeSnapClockList`；`driver/dispout_calc.c` 的 `RkgDispCalcPort0SnapClockKhz`、`RkgDispCalcPort0SnapClockConfirm`、`RkgDispCalcPort0SnapClock`、`RkgDispCalcPort0PhyLive`、`RkgDispCalcPort0ClockAlt`、`RkgDispCalcPort0NoClock`；`driver/dispout_pll.c` 的 `RkgDispHdptxRopllRateFromRegs` |
| 整组写回与停止顺序 | `DSP-HDMI-P0SW-REV` | 按快照写回四块、重走 PHY0、提交一次、交还扫描地址；停止设备的步骤表与换模式失败后的处置 | `driver/dispout_mode.c` 的 `RkgDispRestorePort0`、`RkgDispModeRestoreBody`、`RkgDispModeRestoreItem`、`RkgDispModeRestoreCommit`；`driver/dispout_calc.c` 的 `RkgDispCalcStopNext`、`RkgDispCalcPort0FailAction`；`driver/dispout_hdptx.c` 的 `RkgDispHdptxPhyRelock` |
| 写回前的显示器判定 | `DSP-HDMI-P0SW-WBCHK` | 按 EDID 指纹判换过没有，按链路上限与 SCDC 声明判收不收得下快照的时序，给出两档处置 | `driver/dispout_mode.c` 的 `RkgDispModePort0EdidNote`、`RkgDispModePort0EdidFingerprint`；`driver/dispout_calc.c` 的 `RkgDispCalcEdidFingerprint`、`RkgDispCalcPort0WriteBack` |
| 10 秒重写回 | `DSP-HDMI-P0SW-RETRY` | 起一次性线程等 10 秒的垂直同步，没有就再写回一次；取消与线程回收 | `driver/dispout_mode.c` 的 `RkgDispPort0RetryArm`、`RkgDispPort0RetryStop`、`RkgDispModePort0RetryThread` |
| 换模式 | `DSP-HDMI-P0SW-SET` | 校验、第 0 步的拒绝与只读核对、六步硬件动作、失败写回与排重写回 | `driver/dispout_mode.c` 的 `RkgDispPort0SetMode`、`RkgDispModeProgram`（两个口共用的点亮序列）、`RkgDispModePort0Layer`；`driver/dispout_vidpn.c` 的 `RkgDispCommitPort0Mode` |
| 桌面窗口的待写描述 | `DSP-HDMI-P0SW-BUF` | 第 6 步关窗口、记描述，只换窗口时只记描述，翻页按描述与新主表面写整张表；翻页之外（恢复、显示器唤醒）按同一个判定重写 | `driver/dispout_mode.c` 的 `RkgDispPort0DeskWant`、`RkgDispModePort0Layer`、`RkgDispPort0LayerOnly`；`driver/dispout_calc.c` 的 `RkgDispCalcPort0WinPack`、`RkgDispCalcPort0WinUnpack`、`RkgDispCalcPort0LayerFits`、`RkgDispCalcDeskFlipPlan`、`RkgDispCalcPort0ScanPick`、`RkgDispCalcPort0LayerEnWrite`、`RkgDispCalcPort0WaitWarn`、`RkgDispCalcPort0FwFit`；`driver/dispout_flip.c` 的 `RkgDispFlipDeskPlan`、`RkgDispFlipDeskHold`、`RkgDispFlipPort0Watch`、`RkgDispDeskRewrite`；`driver/dispout_vop2.c` 的 `RkgDispDeskClose`、`RkgDispSwitchDesk` |
| 目标 0 的模式表 | `DSP-HDMI-P0SW-MTBL` | EDID ∩ 锁相环参数（复用第二个口的过滤、去重与挑选），固件模式排第一；每条模式报告给系统的时序；第一次提交要不要重配 | `driver/dispout_calc.c` 的 `RkgDispCalcPort0Table`、`RkgDispCalcPort1Modes`、`RkgDispCalcPort1ReportModes`、`RkgDispCalcModeMatch`、`RkgDispCalcPort0FwMode`、`RkgDispCalcPort0KeepFw`、`RkgDispCalcSignalFromMode`；`driver/dispout_vidpn.c` 的 `RkgDispPortModeTable`、`RkgDispCommitPort0Mode` |
| hdmi0 的访问守卫与 SCDC | `DSP-HDMI-P0SW-ACC` | 时钟守卫、访问白名单（含音频寄存器）、软复位之后丢弃一笔、扰码初状态与第一个口的 SCDC 守护 | `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpCmuClocksOn`、`RkgDispHdmiQpAudioRead/Write/Mod`；`driver/dispout_calc.c` 的 `RkgDispCalcHdmi0Access`、`RkgDispCalcHdmi0AccessName`、`RkgDispCalcDdcStartActs`、`RkgDispCalcDdcByteActs`、`RkgDispCalcLinkStateFromSnapClock`、`RkgDispCalcPort0ScdcWatch`、`RkgDispCalcScdcWatchStep` |
| 第一个口的插拔 | `DSP-HDMI-P0SW-HPD` | 拔出清 EDID 缓存与模式表，接上重读 EDID、按断开上报的判定 | `driver/dispout_mode.c` 的 `RkgDispPort0Hotplug`；`driver/dispout_calc.c` 的 `RkgDispCalcPort0HpdSteps`、`RkgDispCalcPort0Reported`、`RkgDispCalcPort0Sample` |

## 边界

- 不管第二个口的点亮、换模式与关输出，归 [模式设置](../../topology/mode-set/README.md)（`DSP-TOP-MODE`）。
- 不管时序怎么从模式算、图层窗口的 11 笔怎么写，归 [视频端口与图层](../vp-layers/README.md)（`DSP-HDMI-VP`）。本模块按快照存与写回现成的值；换模式时只按纯函数算好的写入单元落寄存器，不自己算时序。
- 不管锁相环参数怎么算、PHY 的寄存器怎么反算频率，归 [HDMI PHY 与锁相环](../phy-pll/README.md)（`DSP-HDMI-PHY`）。本模块只按写回用的时钟调用它的重走初始化。
- 不管控制器配置的六步与 AVI 信息帧，归 [HDMI 控制器](../controller/README.md)（`DSP-HDMI-CTRL`）。
- 不管 EDID 怎么读、模式怎么选，归 [EDID 读取与解析](../../monitors/edid/README.md)（`DSP-MON-EDID`）与 [VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）。本模块只按 EDID 建目标 0 的模式表并上报首选。
- 不管扫描地址的接管与交还，归 [第一个口接管](../../scanout/port0-takeover/README.md)（`DSP-SCAN-PORT0`）。写回只把扫描地址写成固件帧缓冲，好让地址与窗口同一帧生效。
- 不管翻页本身，归 [翻页](../../scanout/flip/README.md)（`DSP-SCAN-FLIP`）。翻页写端口 0 之前调本模块的判定纯函数，读本模块记下的窗口。
- 不管光标窗口的绑定与撤回，归 [硬件光标](../../scanout/cursor/README.md)（`DSP-SCAN-CURS`）。本模块只在项表里存光标改到的 6 项，整组写回时按原样写。
- 寄存器偏移、掩码与时钟守卫的外部事实见 [显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_calc.c` | 项表与按表取项、提交点、合入算式的纯函数；目标 0 的模式表与报告给系统的时序；换模式第 0 步与第 6 步的判定；缓冲与"在等"的判定；hdmi0 访问白名单与原因名；I2CM 两层的动作；写回前的显示器判定；停止设备的步骤表与失败处置 |
| `driver/dispout_regs.h` | 项的结构、块号、每块项数、端口 0 的寄存器常量、窗口记录与判定结果常量 |
| `driver/dispout.h` | 开关名与缺省值 |
| `driver/dispout_state.h` | `RKG_DISP_PORT0_SNAP`；`RKG_DISP` 的 `Port0` 子结构：窗口记录 `Port0Win` 与待写描述（`Port0Want` 一节）、生效模式字段；只经 `driver/dispout.h` 包含 |
| `driver/dispout_mode_k.h` | 入口原型（`RkgDispPort0SetMode`、`RkgDispSnapshotPort0`、`RkgDispRestorePort0`、`RkgDispPort0LayerOnly` 等）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_diagout.h` | 换桌面窗口的原型（`RkgDispPort0DeskSwitchTo`、`RkgDispPort0DeskToClusterClosed` 等）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_mode.c` | 取快照、按项读与读改写、发 `CFG_DONE` 并等自清、整组写回本体、换模式六步、10 秒重写回、插拔与 EDID 指纹 |
| `driver/dispout_vidpn.c` | 目标 0 的模式表重建、Commit 里的换模式触发与"与固件时序相同就只记录" |
| `driver/dispout_core.c` | 启动时取快照、停止设备按步骤表写回与交还 |
| `driver/dispout_hdptx.c` | PHY0 的重走初始化（`RkgDispHdptxPhyRelock`） |
| `driver/dispout_hdmiqp.c` | 时钟守卫的取值；控制器配置开头的一次性准备核对 |
| `driver/dispout_ddc.c` | 第一个口的 EDID 与 SCDC 读取、访问白名单的落实、I2CM 初始化与丢弃一笔 |
| `driver/dispout_flip.c` | 翻页一侧按待写描述写第一个口的桌面窗口、2 秒告警 |
| `driver/dispout_hpd.c` | 热插拔线程里第一个口的 SCDC 守护 |
| `driver/dispout_child.c` | 描述符查询读第一个口的 EDID |
| `driver/dispout_vop2.c` | 图层打开与回退的唯一写点 |
| `test/hosttest_disp.c` | `DSP-HDMI-P0SW snap`、`DSP-HDMI-P0SW port0`、`DSP-HDMI-P0SW port0 modes`、`DSP-HDMI-P0SW stop order`、`DSP-HDMI-P0SW port0 relock`、`DSP-HDMI-P0SW port0 layer snap`、`DSP-HDMI-P0SW port0 scan pick`、`DSP-HDMI-P0SW port0 fw fit`、`DSP-HDMI-P0SW port0 scdc watch`、`DSP-HDMI-P0SW port0 4k60`、`D67 port0 fw buf wait`、`DSP-HDMI-P0SW port0 wait timing`、`DSP-HDMI-P0SW port0 write back`、`DSP-HDMI-P0SW port0 cluster snap`、`DSP-HDMI-P0SW port0 desk layer`、`DSP-HDMI-P0SW port0 edid table` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

- [design.md](design.md)：十一个微模块的触发条件、流程、并发规则、依赖与设计选择。
- [reference.md](reference.md)：入口、注册表开关、日志行与计数。
- [testing.md](testing.md)：主机单测、编译、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：第一个口不出 4K60、首选不对、换模式被拒、SCDC 读数不对时怎么查。

## 术语

| 术语 | 定义 |
|---|---|
| 快照 | 启动时只读一次的一整组寄存器值。存进 `RKG_DISP.Post.Port0Snap`，不写硬件 |
| 写回 | 按快照把寄存器改回去。每项读现值、按掩码合入，不整字覆盖 |
| 项表 | 描述快照覆盖哪些寄存器、按什么顺序、读改写的掩码的常量表。本体是纯函数 |
| 块 | 项表的分组，也是点亮顺序：PHY0 锁相环、VOP2 接口位、VP2、HDMI0、窗口块（ESMART2、光标图层、两个 Cluster 与混合器 4/5） |
| 提交点 | 写回序列里发 `CFG_DONE` 的那一项。整张表只有一处 |
| `CFG_DONE` | VOP2 的提交寄存器。写本口的端口位后，影子寄存器在该位被取走时生效 |
| 访问白名单 | 第一个口允许访问的 hdmi0 偏移的名单，按方向分开。名单是第二个口实际访问过的偏移，加上第一个口音频配置用到的偏移 |
| 时钟守卫 | 访问 hdmi0 的 `0xB0` 以上偏移之前的条件检查：三路时钟（IPI、VIDQP、LINKQP）全开 |
| 目标 0 的模式表 | 第一个口的 EDID 给出的模式 ∩ 有锁相环参数，与第二个口同一条规则，固件模式在表里时排第一。开关为 0 或 EDID 没读到时只有接管模式一条 |
| 固件帧缓冲 | 固件点亮第一个口时用的扫描缓冲（`FwScanPa`），长度 = 接管时的行距 × 高，随固件点的模式变 |
| 固件模式 | 固件点在第一个口上的那条时序：固件实际在出的像素时钟加启动时读回的 VP2 时序 |
| 生效模式 | 第一个口实际写进硬件的模式（`Port0Applied`）。Commit 与它比较，相同就一笔不写 |
| 重写回 | 换模式失败、按快照写回之后等 10 秒；第一个口没出画面再写回一次 |
| 待写描述 | 第一个口桌面窗口要的几何与所属提交号：换模式第 6 步与只换窗口的提交记下，翻页送来配得上的缓冲时按它写整张窗口表，与地址同一笔 `CFG_DONE` |
| 丢弃那一笔 | I2CM 每次软复位之后先发的一笔读（SCDC 读显示器的 `0x01`），结果丢掉，让真正那一笔从空闲的总线开始 |
