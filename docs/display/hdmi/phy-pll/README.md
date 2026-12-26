---
id: DSP-HDMI-PHY
title: HDMI PHY 与锁相环
paths:
  - driver/dispout_hdptx.h
  - driver/dispout_pll.c
  - common/ratapprox.h
  - driver/dispout_hdptx.c
  - driver/dispout_regs.h
  - driver/rk3588gpu.h
---
# HDMI PHY 与锁相环

本模块初始化两个口的 HDPTX PHY：按模式计算锁相环参数，按固定顺序写 PHY 本体、HDPTX GRF 与 PMU1CRU，并轮询锁相环与 lane 的就绪位。按机制分成四个微模块。

## 职责

- 负责：按模式的像素时钟给锁相环参数：先查 21 档的表（EDK2 的 20 档加一档，码率到 5 940 000 kHz），查不到用 EDK2 的算式作为最后的处理；像素时钟高于 600 MHz 或码率高于 6 000 000 kHz 的无法计算参数。见 [design.md › DSP-HDMI-PHY-PLL](design.md#DSP-HDMI-PHY-PLL%20锁相环参数)。
- 负责：写锁相环（CMN）一组：复位置位、CMN 固定块与表项值、BIAS/BGR 开、放复位、等 `PHY_CLK_RDY`。见 [design.md › DSP-HDMI-PHY-CMN](design.md#DSP-HDMI-PHY-CMN%20锁相环相)。
- 负责：写 lane 一组：SB 与 LNTOP 块、4 条 lane 的两阶段配置、放 lane 复位、等 `PHY_RDY | PLL_LOCK_DONE`。LNTOP 的时钟档按码率选：码率高于 3 400 000 kHz（字符率高于 340 MHz）走 1/40 档，否则走 1/10 档。见 [design.md › DSP-HDMI-PHY-LANE](design.md#DSP-HDMI-PHY-LANE%20lane%20相)。
- 负责：映射与解映射 PHY、HDPTX GRF、PMU1CRU 与 CRU 四个窗，按计划落寄存器、轮询就绪位；上电前按 BSP 给 PHY 的 APB 复位一个脉冲；失败、停止设备或显示器关闭时按 BSP 的关断顺序给 APB 复位一个脉冲、关 lane、写 lane 与 SB 的空闲值、置三个软复位、关 GRF 三个使能。见 [design.md › DSP-HDMI-PHY-EXEC](design.md#DSP-HDMI-PHY-EXEC%20映射、轮询与失败收口)。
- 负责：第一个口按快照写回、且换模式写过 PHY0 时，按快照时的像素时钟把锁相环与 lane 重走一遍（`RkgDispHdptxPhyRelock`）。见 [design.md › DSP-HDMI-PHY-EXEC](design.md#DSP-HDMI-PHY-EXEC%20映射、轮询与失败收口)。
- 负责：查表拒绝没有 PHY 参数的端口；第一个口另要换模式的开关非 0，开关为 0 时 PHY0 一个位都不写。
- 不负责：PHY 之外的上电前提（`PD_VO1`、hdmi1 与 PHY1 的时钟门、HDPTX 控制器复位）。那些由点亮序列判。
- 不负责：模式从哪来、哪些模式该报。模式表在 [VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）；本模块只按给定的像素时钟计算参数，算不出来返回 0。
- 不负责：HDMI 控制器的配置与 AVI 信息帧，归 [HDMI 控制器](../controller/README.md)（`DSP-HDMI-CTRL`）。
- 不负责：第一个口什么时候换模式、什么时候写回。那归[第一个口的模式切换](../port0-mode-switch/README.md)（`DSP-HDMI-P0SW`），本模块只按给定的像素时钟写 PHY0。
- 不负责：VOP2 的图层与视频端口时序，归 [视频端口与图层](../vp-layers/README.md)（`DSP-HDMI-VP`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 锁相环参数 | `DSP-HDMI-PHY-PLL` | 21 档表、按码率查表、算式作为最后的处理、上限与拒绝 | `driver/dispout_pll.c` 的 `RkgDispHdptxRopllTable`、`RkgDispHdptxRopllCalc`、`RkgDispHdptxRopllFromBitRate`、`RkgDispHdptxRopllFromPixelClock`；`common/ratapprox.h` 的 `RkgRatApprox` |
| 锁相环相 | `DSP-HDMI-PHY-CMN` | CMN 固定块与表项值、BIAS/BGR 与复位、`PHY_CLK_RDY` 轮询；写入计划的构造 | `driver/dispout_hdptx.h` 的 `RkgDispHdptxPhyCmnPlan`、`RkgDispHdptxPut`、`RkgDispHdptxPortUsable`；`driver/dispout_hdptx.c` 的 `RkgDispHdptxCmnRun`、`RkgDispHdptxPhyCmnInit` |
| lane 相 | `DSP-HDMI-PHY-LANE` | SB 与 LNTOP 块、4 条 lane、lane 复位与就绪轮询；时钟档与按口码率记录 | `driver/dispout_hdptx.h` 的 `RkgDispHdptxPhyLanePlan`、`RkgDispHdptxPhyLaneIs1_40`；`driver/dispout_hdptx.c` 的 `RkgDispHdptxLaneRun`、`RkgDispHdptxPhyLaneInit`、`RkgDispHdptxSetBitRate` |
| 映射、轮询与失败收口 | `DSP-HDMI-PHY-EXEC` | 四个窗的映射、按计划写、轮询、关断计划、失败与停止清理、快照时钟的重走初始化 | `driver/dispout_hdptx.h` 的 `RkgDispHdptxDisablePlan`、`RkgDispHdptxPutApbPulse`；`driver/dispout_hdptx.c` 的 `RkgDispHdptxMapCru`、`RkgDispHdptxMap`、`RkgDispHdptxUnmap`、`RkgDispHdptxApply`、`RkgDispHdptxPoll`、`RkgDispHdptxDisable`、`RkgDispHdptxMapForDisable`、`RkgDispHdptxPort0Refuse`、`RkgDispHdptxBegin`、`RkgDispHdptxFailSet`、`RkgDispHdptxPhyCmnInit`、`RkgDispHdptxPhyLaneInit`、`RkgDispHdptxPhyRelock`、`RkgDispHdptxPhyAbort`、`RkgDispHdptxStopCleanup`、`RkgDispHdptxResetsReleased`、`RkgDispHdptxPhyPowerOff` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_hdptx.h` | 写入计划（纯数据与纯函数）、锁相环参数的原型、执行入口原型 |
| `driver/dispout_pll.c` | 锁相环参数的 21 档表与算式（纯函数） |
| `driver/dispout_hdptx.c` | 映射、按计划写、轮询、关断收口、按口记 TMDS 码率 |
| `driver/dispout_regs.h` | 本口的 PHY、HDPTX GRF 基址与三个复位位 |

写入计划与锁相环参数都是纯函数，不包含 `rk3588gpu.h` 与 `ntddk.h`，因此能在电脑上运行单测；执行入口原型在同一个头的 `_NTDDK_` 段。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 四个微模块的触发条件、写入顺序、数据结构、IRQL 与锁、设计选择 |
| [platform.md](platform.md) | PHY 本体、HDPTX GRF、PMU1CRU 的寄存器事实与轮询参数 |
| [testing.md](testing.md) | 主机单测的组名、覆盖范围与命令 |

## 术语

| 术语 | 定义 |
|---|---|
| HDPTX PHY | RK3588 的 HDMI 发送器物理层，每个 HDMI 口一个 |
| CMN | PHY 里与锁相环共用的寄存器块 |
| ROPLL | PHY 的锁相环。TMDS 模式按码率选档 |
| lane | PHY 的 4 条数据通道 |
| TMDS 码率 | 像素时钟乘 10（8bpc 时），单位 kHz |
