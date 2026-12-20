---
id: DSP-SCAN-SLINE
title: 扫描行查询
paths:
  - driver/dispout_flip.c
  - driver/dispout_calc.c
  - driver/dispout_regs.h
  - driver/ddi.c
---
# 扫描行查询

实现 `GetScanLine`：按时间估算目标对应的视频端口当前扫描到第几行，并说明是否在消隐区。两个 HDMI 口与目标 2（DP）都报。

## 职责

- 从这个目标的视频端口最近一次垂直同步到查询时刻的时长占一帧的比例，换算出当前扫描行。
- 目标 0 是第一个口（VP2），目标 1 是第二个口（VP1），目标 2 是 DP（VP0）。目标号只收已向系统报告的目标（开关 `DpPort` = 0 时没有目标 2）。第一个口要已接管，第二个口要已点亮，目标 2 要有生效的模式（`DpAppliedValid`）。
- 行号落在消隐区时，报最后一个有效行并置 `InVerticalBlank`。
- 数据不足时返回错误，不编一个行号。

## 边界

- 垂直同步中断、每口同步时刻与帧长的测量归[垂直同步中断](../vsync/README.md)。本模块只读本口的那两个值。
- 扫描地址与翻页路径归[翻页](../flip/README.md)。
- 行号的 0 是第一个有效行，不是帧首：行计数（`dsp_vcnt`）的 0 是场同步起点，换算时减掉有效区起始行，见[相位](design.md#相位：行计数的%200%20落在哪一行)。
- 可变模式、固定模式与隔行时序读硬件行计数 `dsp_vcnt`；名义模式的逐行时序按时间估算，估出来的也是这个行计数，相位只有一处。
- VP 时序寄存器（含总行数、有效区起止行与隔行第二场的起止行）的布局归[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#视频端口时序与%20DSP_CTRL)。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_flip.c` | DDI `RkgDispGetScanLine`：取输入、判范围、填结果与日志 |
| `driver/dispout_calc.c` | 纯函数 `RkgDispCalcScanTarget`（目标判定）、`RkgDispCalcVtTotal`（取总行数）、`RkgDispCalcScanActiveStart`（取有效区起始行）与 `RkgDispCalcScanLine`、`RkgDispCalcScanLineVcnt`（换算行号，相位在后者） |
| `driver/dispout_regs.h` | 输入结构 `RKG_DISP_SCAN_DESC`、`DSP_VTOTAL_VS_END`、`DSP_VACT_ST_END`、`DSP_VACT_ST_END_F1` 偏移、帧长的合理范围 |
| `driver/ddi.c` | 挂表 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 排障

"现象"一列按日志原文写。日志行的完整含义见 [reference.md](reference.md)。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `W disp.flip: scanline rejected (#N): target T is not a reported target (reported target mask 0xM)` | 目标号不小于 3，或不是已报告的目标（位图 `0x3` 时的目标 2） | 同一行的目标号与位图 | 查调用方给的目标号与开关 `DpPort` |
| `W disp.flip: scanline not available (#N): target 2, the dp target is not lit (vp0 has no applied mode)` | 目标 2 还没有点亮（DP 没有开流） | 找 `disp.dp: video on` | 正常：VP0 不出帧时没有行号 |
| `W disp.flip: scanline not available (#N): target 0, the first port was not taken over …` | 没有 VOP2 映射，或读回的固件扫描地址不可用 | 找 `disp: port 0 taken over` 与 `disp: context created` | 查 `GpuDisplay` 与接管结果 |
| `W disp.flip: scanline not available (#N): target 1, the second port is not lit` | 第二个口没有点亮（没接显示器，或复制时待机） | 找 `VP1 FS_FIELD enabled for the second port` | 正常：口不出帧时没有行号 |
| `W disp.flip: scanline not available (#N): target … vp … vsync … period … total lines … active lines …` | 数据不足：没有同步、帧长越界、模式没提交 | 看同一行的四个数 | 先让垂直同步运行起来；关掉 `CRTC_VSYNC` 后帧长会停在旧值 |
| 行号在有效区边界附近来回跳 | 相位已定（帧首 = 场同步起点），位置由估算精度与 `vblank` 的边界决定 | 同一行的 `phase`、`vcnt` 与 `vblank` 值 | 见 [design.md](design.md) 的相位一节；估算精度仍是已知限制 |

## 本目录的文件

- [design.md](design.md)：为什么按时间估算、输入从哪来、换算规则、已知限制与设计选择。
- [reference.md](reference.md)：DDI 的返回值、日志行、系统要的行号范围。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。

寄存器与硬件事实只在[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md) 与
[垂直同步中断的 platform.md](../vsync/platform.md) 里写，本目录不单开 `platform.md`。
