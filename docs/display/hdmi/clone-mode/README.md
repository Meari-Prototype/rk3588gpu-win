---
id: DSP-HDMI-CLONE
title: 复制模式
paths:
  - driver/dispout_vidpn.c
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_state.h
---
# 复制模式

复制模式让两个口输出同一路像素：两个口各用自己的视频端口与时序，两个桌面窗口扫描同一个源的扫描缓冲。复制只指"一个源接两个目标"（源 0 或源 1 都可以）。两台显示器可以用各自的分辨率：桌面的宽与高不超过较小那台显示器的最大宽与最大高（系统选复制源的规则），与桌面不同宽高的那个口由自己的桌面窗口缩放。单路径"只用第二台"（源到目标 1 一条路径）不是复制：目标 1 报自己的 EDID 模式表，用自己的时序扫描那个源的缓冲。替换前的做法（`hdmi1` 改由 VP2 驱动）已删除：复制不再有进入与退出函数，颜色、光标、显示器电源与唤醒沿用逐口路径。多平面叠加仍有单端口实现的限制：复制源含叠加层时核对以 `clone` 原因拒绝，由 DWM 为两个目标合成；第二个口的池仅保留桌面，但 VP1 仍正常取数。

## 职责

- 负责：复制拓扑的提交与模式枚举：`CommitVidPn` 按每个目标的路径分别点亮与换模式；每条路径按自己目标的模式表建模式集，复制源的模式集在第一条路径处理时取两张目标表的并集里不超过共同上限的尺寸（每条对两个目标都可行，已 pin 的目标按 pin 住的有效区核对）；缩放支持位按已 pin 的模式报。见 [design.md › 做法](design.md#做法)、[design.md › 模式枚举](design.md#模式枚举)。
- 负责：复制源的主路径（`ImportanceOrdinal` 最小，相同时目标号小）与 `DescribeAllocation` 按主路径目标的生效模式报刷新率。见 [design.md › 模式枚举](design.md#模式枚举)。
- 负责：复制拓扑的校验与提交：逐条路径用缩放计划核对源与目标，两个目标同一口径；两条路径都已 pin 的内容旋转相同。见 [design.md › 模式枚举](design.md#模式枚举)。
- 负责：翻页逐口写与逐口确认、垂直同步按目标上报、没点亮的目标由另一个口代报（规则见 [design.md › 翻页](design.md#翻页)、[design.md › 垂直同步上报](design.md#垂直同步上报)）。
- 负责：开机恢复的单路径"源到目标 1"不是复制。目标 1 用自己的模式表，`Tgt[1].Feed` 指到那个源，图层绑它的扫描地址。
- 不负责：两个目标怎么组成拓扑、Commit 的通用记账，归 [VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）。
- 不负责：`hdmi1` 控制器的寄存器序列与 AVI 信息帧，归 [HDMI 控制器](../controller/README.md)（`DSP-HDMI-CTRL`）。
- 不负责：PHY1 的锁相环算式，归 [HDMI PHY 与锁相环](../phy-pll/README.md)（`DSP-HDMI-PHY`）。
- 不负责：目标 1 的 `CRTC_VSYNC` 怎么按目标号上报，归[垂直同步中断](../../scanout/vsync/README.md)（`DSP-SCAN-VSYNC`）。
- 不负责：第二个口与第一个口各自的换模式、关输出与图层绑定，归 [模式设置](../../topology/mode-set/README.md)（`DSP-TOP-MODE`）与 [视频端口与图层](../vp-layers/README.md)（`DSP-HDMI-VP`）。

## 代码位置

| 内容 | 位置 |
|---|---|
| 复制拓扑的提交接线：按 `Tgt[1].Feed`、`Tgt[0].Feed` 分别换模式 | `driver/dispout_vidpn.c` 的 `RkgDispCommitVidPn` |
| 每条路径按自己目标的模式表枚举、复制源的源模式集、缩放与旋转支持位、主路径、路径缩放 | `driver/dispout_vidpn.c` 的 `RkgDispEnumVidPnCofuncModality`、`RkgDispEnumOnePathModality`、`RkgDispEnumCloneSrcModes`、`RkgDispLogCloneSrcSet`、`RkgDispCommitPlanSource`、`RkgDispCommitPort0Mode`、`RkgDispPort1Bind`；`driver/dispout_calc.c` 的 `RkgDispCalcCloneSrcBound`、`RkgDispCalcCloneSrcModesPinned`、`RkgDispCalcScaleSupportSets`、`RkgDispCalcCloneRotSupport`、`RkgDispCalcPathScale` |
| 复制旋转核对、主路径目标、`RKG_DISP.Src[i].PrimaryTgt` | `driver/dispout_vidpn.c` 的 `RkgDispIsSupportedVidPn`、`RkgDispCommitPlanSource`；`driver/dispout_calc.c` 的 `RkgDispCalcCloneRotCheck`、`RkgDispCalcPrimaryTarget`；`driver/dispout_state.h`（源记录 `RKG_DISP_SOURCE`） |
| 翻页逐口写与确认、关着的目标代报 | `driver/dispout_calc.c` 的 `RkgDispCalcFlipWriteTargets`、`RkgDispCalcFlipConfirmed`、`RkgDispCalcVsyncOffTargets` |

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
| [design.md](design.md) | 两个口各用自己时序与缩放的复制：做法、模式枚举、翻页与垂直同步、热插拔与回退，系统与硬件的规则、缩放、依赖与设计选择 |
| [reference.md](reference.md) | 入口、状态字段与日志行 |
| [testing.md](testing.md) | 主机单测的组名与覆盖、开发板判据与验证记录 |
| [troubleshooting.md](troubleshooting.md) | 复制时系统改用别的源模式、设置页分辨率不可选、源模式集缺分辨率：现象、原因、怎么查、怎么处理 |

## 术语

| 术语 | 定义 |
|---|---|
| 复制模式 | 一个源接两个目标，两个口各用自己的视频端口与时序扫描同一个源的缓冲 |
| 扩展模式 | 两个源各驱一个目标，两个口各扫自己的源 |
| 单路径 | 一个源只接目标 1；目标 1 用自己的模式与扫描地址，不是复制 |
| 主路径 | 一个源的多条路径里 `ImportanceOrdinal` 最小的那条，相同时目标号小的那条；刷新率按它的生效目标模式报 |
