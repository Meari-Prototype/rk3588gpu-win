---
id: DSP-SCAN-VRR
title: 可变刷新率
paths:
  - driver/dispout_vrr.h
  - driver/dispout_vrr_calc.c
  - driver/dispout_vrr_k.h
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_vrr.c
  - driver/dispout_vidpn.c
  - driver/dispout_dp.c
  - driver/dispout_dp.h
  - driver/dispout_flip.c
  - driver/dispout_irq.c
  - driver/dispout_vop2.c
  - driver/dispout_resume.c
  - driver/dispout_core.c
  - driver/dispout_post.c
  - driver/ddi.c
  - driver/feature.c
  - driver/rk3588gpu.vcxproj
---
# 可变刷新率

本模块判定显示器与链路能否按可变刷新率工作，并在独立翻转时改写当前帧的总行数，使这一帧在翻页处结束前肩。

## 职责

- 按目标的链路类型、DPCD `0x007` 的 bit6 与 EDID 的范围描述符判定能否可变刷新率，经 `DxgkDdiUpdateMonitorLinkInfo` 报 `VariableRefresh`。
- DP 链路在能力成立时把 DPCD `0x107` 的 bit7 置 1，显示器从此忽略主链路属性里的时序参数。
- 维护每个目标的帧长引擎：名义时序、最长帧与三种模式 `NOMINAL`、`VARIABLE`、`FIXED`。
- 带 `FlipImmediateNoTearing` 的翻页进入可变模式：写完扫描地址之后读当前行，把这一帧的总行数改为名义值、当前行加保护行数或不写。
- 帧开始（场）中断里把总行数写回名义值或最长帧，下一帧重新从最长帧开始等翻页。
- 可变模式与固定模式下，`GetScanLine` 改读硬件行计数。
- 时序写组期间、超时恢复、停机交回与停设备时清掉引擎状态。

## 边界

- HDMI 2.1 的可变刷新率（VTEM 包与 HDMI 控制器的改动）不在本模块，两个 HDMI 口一律报告不支持；这一项归[HDMI 2.1 可变刷新率](../../hdmi/hdmi21-vrr/README.md)，定为不实施。
- 名义时序的写入归[视频端口与图层](../../hdmi/vp-layers/README.md)（第二个口与目标 2）与[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)（第一个口）。本模块只读它们写下的时序。
- 呈现时长的可达帧长、翻页带的 `Duration` 与用户态查询归[呈现时长与 48 Hz 刷新](../present-duration/README.md)。两者共用本模块的写点与状态。
- 周期帧通知归[周期帧通知](../periodic-frame/README.md)，不经本模块的引擎，只读它记下的名义时序。
- 扫描地址的核对、写入与生效确认归[翻页](../flip/README.md)。
- 扫描行的其余情形（逐行、名义模式）归[扫描行查询](../scanline/README.md)。
- `UpdateMonitorLinkInfo` 这一 DDI 与能力字段的其余位归 [VidPn 与模式枚举](../../topology/vidpn/README.md)；本模块只提供可变刷新率那一位的结论。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 链路能力与上报 | `DSP-SCAN-VRR-CAP` | 开关、EDID 范围、DPCD 位、判定次序、能力位与 DPCD `0x107` | `driver/dispout_vrr.h` 的 `RkgVrrCalcCaps`、`RkgVrrCalcEdidRange`、`RkgVrrCalcHfVsdbVrr`、`RkgVrrCalcCapsReasonName`；`driver/dispout_vrr_calc.c`；`driver/dispout_vidpn.c` 的 `RkgDispVrrRefresh`；`driver/dispout_dp.c` 的 `RkgDpCalcMsaTimingParIgnoreEn`；`driver/dispout_calc.c` 的 `RkgDispCalcMonitorLinkCaps`；`driver/feature.c` 的 `RkgVrrReadSwitch`、`RkgDispVrrSwitchValue` |
| 拉长前肩的引擎 | `DSP-SCAN-VRR-ENG` | 名义时序、最长帧、当前行连读、唯一写点、帧开始写回、清空点、计数 | `driver/dispout_vrr.c` 的 `RkgDispVrrNoteTiming`、`RkgDispVrrNoteAppliedTarget`、`RkgDispVrrReadLine`、`RkgDispVrrWriteVtotal`、`RkgDispVrrOnFrameStart`、`RkgDispVrrExit`、`RkgDispVrrReset`、`RkgDispVrrCountsLog`、`RkgDispVrrLogDrain`；`driver/dispout_vrr.h` 的 `RkgVrrCalcVtotalMax`、`RkgVrrCalcAboveRange`、`RkgVrrCalcVcntPick`、`RkgVrrCalcWrite`、`RkgVrrCalcNote`、`RkgVrrCalcExit`；`driver/dispout_state.h` 的 `RKG_DISP_VRR_PORT`（`RKG_DISP` 的 `Vrr[]` 在 `driver/dispout.h`） |
| 不撕裂立即翻页与退出 | `DSP-SCAN-VRR-FLIP` | 三版翻页入口的判定、写入的三支、进入与退出、可变模式的扫描行 | `driver/dispout_flip.c` 的 `RkgDispVrrFlipTargets`、`RkgDispMpo3NoTear`、`RkgDispGetScanLine`；`driver/dispout_vrr.c` 的 `RkgDispVrrOnFlip`；`driver/dispout_vrr.h` 的 `RkgVrrCalcNoTear`、`RkgVrrCalcPlaneNoTear`、`RkgVrrCalcFlip`、`RkgVrrCalcScanLine`；`driver/dispout_irq.c` 的帧开始分支 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_vrr.h` | 纯类型、常量与纯函数原型：原因码、模式、`RKG_VRR_GUARD_LINES`、`RKG_VRR_VTOTAL_LIMIT`、`RKG_VRR_MIN_SPAN_HZ`、能力与 EDID 范围的结构 |
| `driver/dispout_vrr_calc.c` | 全部判定：开关归一、EDID 范围、HF-VSDB、能力、最长帧、连读、扫描行、写值、模式转换、退出 |
| `driver/dispout_vrr_k.h` | 内核一侧的原型与清空点的原因码；由 `driver/dispout_mode_k.h` 末尾包含（`dispout.h` 末尾经它展开） |
| `driver/dispout_vrr.c` | 每口的引擎状态、读当前行、唯一写函数、名义时序的发布、帧开始的写回、清空点、模式行与计数行 |
| `driver/dispout.h` | `RKG_DISP` 的 `Vrr[]` |
| `driver/dispout_state.h` | 每目标一份的 `RKG_DISP_VRR_PORT` 与目标记录（`RKG_DISP_TARGET`）的 `VrrCaps`、`VrrCapsValid`；只经 `driver/dispout.h` 包含 |
| `driver/dispout_vidpn.c` | `RkgDispUpdateMonitorLinkInfo` 报能力位；`RkgDispVrrRefresh` 重算能力；提交模式成功与"时序没变"两处记名词或退出 |
| `driver/dispout_dp.c`、`driver/dispout_dp.h` | 能力区的 `MsaTimingParIgnored`；链路配置的 `0x107` bit7 |
| `driver/dispout_flip.c` | 三版入口在写完扫描地址与 `CFG_DONE` 之后调引擎；`GetScanLine` 的非名义模式一支 |
| `driver/dispout_irq.c` | 帧开始（场）中断里调 `RkgDispVrrOnFrameStart`；DPC 写模式行 |
| `driver/dispout_vop2.c`、`driver/dispout_resume.c` | 时序写组开始前置"过期"位 |
| `driver/dispout_core.c`、`driver/dispout_post.c` | 建上下文初始化；停机交回、停设备与超时恢复的调用点（超时恢复两阶段在 `dispout_core.c` 的 `RkgDispTdrReset` / `RkgDispTdrRestart`） |
| `driver/rk3588gpu.vcxproj` | 两个源文件的编译项 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

- [design.md](design.md)：三个微模块的触发条件、流程、并发与设计选择。
- [platform.md](platform.md)：系统的可变刷新率规则、VOP2 的 `dsp_vtotal` 与 `dsp_vcnt`、两台 HDMI 显示器的判读。
- [reference.md](reference.md)：注册表开关、日志行原文、计数器、常量与原因码。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
