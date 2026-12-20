---
id: DSP-TOP-ILACE
title: 隔行输出
paths:
  - driver/dispout_edid.h
  - driver/dispout_edid.c
  - driver/dispout_calc.c
  - driver/dispout_regs.h
  - driver/dispout_vidpn.c
  - driver/dispout_mode.c
  - driver/dispout_vop2.c
  - driver/dispout_flip.c
  - driver/dispout_hdmiqp.h
  - tools/board/display-mode.ps1
  - test/edid_test.c
  - test/hosttest_disp.c
---
# 隔行输出

EDID 收隔行 DTD 与 1080i 一类的 CTA VIC；模式结构带隔行标志；VOP2 按两场写时序；VidPN 报告隔行的扫描顺序与场频。两个口（含第一个口的换模式六步）都能换到 1080i，目标 2 不报隔行。

- 文档状态：设计、接口与测试。

## 职责

- 负责：模式结构的隔行位 `RKG_DISP_EDID_MODE.Interlaced`；纵向四值一律存整帧值（1080i60 存 1080/1084/1094/1125）。
- 负责：解析 EDID 的隔行 DTD。标志位 bit7 置位时按 CEA 隔行表的换算规则把半场值翻成整帧值；立体位（bits 6:5）仍拒绝。
- 负责：收录隔行 VIC（5、10、11、20、25、26、39、40、46）；像素重复的 1440 与 2880 宽在查表之后丢掉。
- 负责：模式比较与刷新率：隔行位参与"是同一条模式"的判定；场频 = 时钟 × 2 ÷ 总像素数。
- 负责：VOP2 的隔行时序：七笔时序字（加 `VS_ST_END_F1` 与 `VACT_ST_END_F1`）、两笔后处理、`LINE_FLAG` 取第二场、`DSP_CTRL` 的 P2I / 场极性 / 隔行三位。
- 负责：VidPN 报隔行的扫描顺序（隔行上场优先）与场频；提交时按扫描顺序在报告过的模式里精确匹配；拒绝隔行下场优先与 OTHER。
- 负责：HDMI 的 AVI 对隔行 DTD（没有 CTA VIC）写 0；PHY 的锁相环按一场的像素时钟取档。
- 负责：`GetScanLine` 在隔行时按 VOP2 的行计数报当前行，按整帧总行数取模。
- 负责：板上脚本 `tools/board/display-mode.ps1` 的 `-Interlaced`、`-ListModes` 的 `i` 键与 1080i50 / 1080i60 两行。
- 不负责：需要像素重复的隔行格式（480i、576i 一类的 720(1440) 宽）。模式结构没有重复标记，VOP2 侧没有按像素重复写过时序。
- 不负责：目标 2（DP）的隔行输出。DP 控制器的隔行没有验证过，`RkgDispDpModeTable` 把它滤掉；DP 通路的扩展开[USB-C DisplayPort 输出](../../../usbc-dp/README.md)（`DPA`）。
- 不负责：立体 3D（帧封装、上下与左右并排），归[立体 3D](../stereo/README.md)（`DSP-TOP-S3D`）。
- 不负责：EDID 的读取、校验、能力块与链路上限，归[EDID 读取与解析](../../monitors/edid/README.md)（`DSP-MON-EDID`）。本模块只加隔行的解析与收录规则。
- 不负责：时序字与 `DSP_CTRL` 的其余字段，归[视频端口与图层](../../hdmi/vp-layers/README.md)（`DSP-HDMI-VP`）。

## 组成

| 微模块 | 文档号 | 职责 | 函数与代码 |
|---|---|---|---|
| EDID 与模式 | `DSP-TOP-ILACE-EDID` | 隔行位、DTD 换算、VIC 表与过滤、模式比较、场频 | `RkgDispEdidDtdToMode`、`RkgDispEdidModeInterlaceQuirk`、`RkgDispEdidModeFromVic`、`RkgDispEdidModeIsIlaceRepeat`（`driver/dispout_edid.c`）；`RkgDispCalcModeSame`、`RkgDispCalcModeHz`、`RkgDispCalcModeMilliHz`（`driver/dispout_calc.c`）；`RkgDispDpModeTable`（`driver/dispout_vidpn.c`） |
| VOP2 时序 | `DSP-TOP-ILACE-TIME` | 七笔时序字、后处理、`LINE_FLAG`、`DSP_CTRL` 三位、写表笔数与缓冲 | `RkgDispCalcVpTimingWords`、`RkgDispCalcVpTiming`、`RkgDispCalcPostRegion`、`RkgDispCalcLineFlag`、`RkgDispCalcVpDspCtrl`（`driver/dispout_calc.c`）；调用点 `driver/dispout_mode.c`、`driver/dispout_vop2.c` |
| VidPN 与其余 | `DSP-TOP-ILACE-VIDPN` | 报告、扫描顺序、提交匹配、AVI、扫描行、板上脚本 | `RkgDispCalcReportSignal`、`RkgDispCalcScanOrderOk`、`RkgDispCalcScanOrderName`、`RkgDispCalcModeMatch`、`RkgDispCalcScanLineVcnt`（`driver/dispout_calc.c`）；`RkgDispAddTargetModes`、`RkgDispVidpnPinnedTargetMode`、`RkgDispVidpnScanOrderOk`（`driver/dispout_vidpn.c`）；`RkgDispGetScanLine`（`driver/dispout_flip.c`）；`RkgDispHdmiQpAviVic`（`driver/dispout_hdmiqp.h`） |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_edid.h` | `RKG_DISP_EDID_MODE` 的 `Vic` 与 `Interlaced`、VIC 表项结构 |
| `driver/dispout_edid.c` | DTD 解析与隔行换算、CEA 隔行表、VIC 表与过滤、去重键 |
| `driver/dispout_calc.c` | 模式比较、场频、时序字、后处理、`LINE_FLAG`、`DSP_CTRL`、报告值与匹配键、扫描行 |
| `driver/dispout_regs.h` | `DSP_CTRL` 的三位、`VS_ST_END_F1`、`VACT_ST_END_F1`、`POST_VACT_INFO_F1` 的偏移；`SYS_STATUS0` 的行计数位移 |
| `driver/dispout_vidpn.c` | 目标模式报告、扫描顺序的拒绝、提交匹配、DP 表的过滤与计数 |
| `driver/dispout_mode.c`、`driver/dispout_vop2.c` | 两个口与第一个口换模式六步的写表调用点 |
| `driver/dispout_flip.c` | `GetScanLine` 的隔行分支 |
| `driver/dispout_hdmiqp.h` | AVI 的 VIC 规则 |
| `tools/board/display-mode.ps1` | `-Interlaced`、`-ListModes` 的 `i` 键、1080i50 / 1080i60 两行 |
| `test/edid_test.c`、`test/hosttest_disp.c` | 隔行的 EDID 与模式、时序、报告、扫描行四组单测 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
<!-- docs-tree:deps:end -->

- 依赖[EDID 读取与解析](../../monitors/edid/README.md)的模式收集流程、能力块与链路上限。
- 依赖[视频端口与图层](../../hdmi/vp-layers/README.md)的写表调用点与 `DSP_CTRL` 整字规则。
- 依赖[VidPN 与模式枚举](../vidpn/README.md)的报告与提交路径。
- 被[显示器电源](../../monitors/monitor-power/README.md)与[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)的换模式、唤醒路径间接使用（同一组时序函数）。

## 排障

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `-ListModes` 没有 `1920x1080i@…` 这一项 | 显示器的 EDID 没有隔行 DTD，也没有隔行的 VIC | `display-mode.ps1 -ListModes` 的完整列表；EDID 的模式表 | 换一份带隔行项（如 VIC 5 的 1080i60）的 EDID；目标 2 不提供隔行 |
| 换到 1080i 之后画面上下错位或像半帧 | 时序没有按两场写，或 `DSP_CTRL` 的三位没有置上 | `DSP_CTRL` 是否含 `0xE0`；`VTOTAL_VS_END` 是否为 `0x04650005`；`VS_ST_END_F1` 是否为 `0x02320237` | 查点亮与换模式的写表笔数（隔行 7 笔）与 `DSP_CTRL` 的入参 |
| 1080i60 与 1080p60 分不开，系统换不到隔行那条 | 目标模式的扫描顺序没有交（用户态请求不写 2），或匹配时没有按扫描顺序 | 换模式命令里有没有 `-Interlaced`；`disp.vidpn: target … timing … interlaced` 行 | 用 `-Native -Interlaced`；提交时按 `ScanLineOrdering` 匹配 |
| `disp.vidpn: … pinned target scan ordering = <值> rejected` | pin 回的目标模式扫描顺序是 3、0 或其它 | `W` 行的取值与路径 | 驱动只支持逐行与隔行上场优先；让系统重新 pin 驱动报告过的模式 |
| `disp.flip: scanline not available … interlaced vcnt …` | 模式没提交（有效行为 0）或总行数不合理 | 行里的 vcnt、总行数与有效行 | 等下一次提交之后再看；持续出现时查提交的模式 |

## 本目录的文件

- [design.md](design.md)：EDID 与模式、VOP2 时序、VidPN 与扫描行、并发与设计选择。
- [reference.md](reference.md)：模式字段、VIC 清单、常量、日志行、脚本参数与计数。
- [platform.md](platform.md)：CTA-861 与 Linux 的隔行规则、VOP2 的两场时序、行计数寄存器、HDMI 一侧的行为。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
