---
id: DSP-MPO-VSYNC
title: 多平面完成上报
paths:
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_scan_k.h
  - driver/dispout_diagout.h
  - driver/dispout_calc.c
  - driver/dispout_mpo_calc.c
  - driver/dispout_mpo.c
  - tools/gpudiag.ps1
  - driver/dispout_mpo.h
  - driver/dispout_flip.c
  - driver/dispout_irq.c
  - driver/qai.c
  - test/hosttest_disp.c
  - test/hosttest_mpo.c
  - test/disp/hosttest_mpo.h
  - test/disp/mpo_flip.c
---
# 多平面完成上报

本模块在每次垂直同步时告诉系统：多平面翻页交来的那一帧已经上屏。系统按这个通知推进该源的翻页队列。
适配器报告了多平面叠加以后，dwm 的每帧呈现都带多平面标志，系统仅认带图层 PresentId 的完成通知；
按地址报的 `CRTC_VSYNC` 完成不了这些翻页，2 秒后系统按翻页队列超时进入超时恢复（蓝屏转储的调用栈）。

## 职责

- 每源记一份"待生效的一笔"：一次设扫描地址调用提到的每一层（开着的与关掉的，含层 0）的 `PresentId`、叠加层的窗口
  MST、层 0 的扫描地址，打上写组序号；同一帧里的几次调用合成一笔（`RkgDispMpoPend`，`driver/dispout_mpo.c`；
  纯函数 `RkgDispCalcMpoSetPut`，`driver/dispout_mpo_calc.c`）。
- 帧起点中断按"整笔写组 + 本口 `CFG_DONE` 位自清"判这一笔生效，整笔合进"已生效的一笔"（`RkgDispIsrSource`，
  `driver/dispout_irq.c`；`RkgDispMpoLatch`；判据 `RkgDispCalcFlipConfirmed`，`driver/dispout_calc.c`；合并
  `RkgDispCalcMpoSetLatch`）。不读窗口的 MST 与 `WIN_EN`。
- 不写寄存器的一笔（被拒、口关着、源不可见）直接记成已生效（`RkgDispMpoScanPut`）。
- 按适配器能力、已生效的层 0 编号与等确认的翻页，决定这次报 `CRTC_VSYNC` 还是
  `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2`（`RkgDispCalcVsyncKind`，`driver/dispout_calc.c`）。
- 填通知：按地址报时填目标号与扫描地址；按编号报时已生效的一笔里编号非 0 的每一层一项（层号与编号，含这一笔关掉、
  带了编号的层），项数与层号不越过 `MaxOverlayPlanes`（`RkgDispVsyncFill`，`driver/dispout_flip.c`；
  `RkgDispCalcMpoVsyncPlanes`，`driver/dispout_mpo_calc.c`）。DPC 按序号锁读一致的一份（`RkgDispMpoScanRead`）。
- 关着的口由还在出帧的口代报，地址与各层编号取已生效的同一笔（`RkgDispCalcOffTargetPa`，`driver/dispout_calc.c`；
  `driver/dispout_irq.c`）。
- 日志写编号变化的前 8 次与之后约每分钟一行合计，板上据此判多平面翻页有没有完成。
- 定位翻页等不到完成：叠加层开与关时写一条集合变化行（关掉的层带这一笔给它的编号）；收下的编号 500 ms 未报出时写一条
  等待行；每源最近一张通知的各层编号与时刻进 `gpudiag disp` 的 `mpo vsync` 行（见
  [design.md](design.md#诊断：集合变化行、等待行与%20gpudiag%20记录)）。

## 边界

- 写扫描地址、核对平面参数归[多平面翻页](../plane-flip/README.md)。本模块仅读它记下的地址与编号。
- `CRTC_VSYNC` 的目标号规则、各口的帧起点中断与关着的目标归[垂直同步](../../scanout/vsync/README.md)；层 0 地址的生效
  与叠加层同一笔，判据在本模块。
- 是否报多平面叠加能力归[能力与配置核对](../caps-check/README.md)与适配器能力查询。
- 叠加平面（图层 1、2）的窗口写表、混合器与"这一帧的 MST 是多少"归[多平面翻页](../plane-flip/README.md)：
  本模块仅记下它计算的 MST（诊断与已扫地址）与 PresentId。

## 代码位置

| 文件 | 本模块的部分 |
|---|---|
| `driver/dispout_state.h` | 源记录（`RKG_DISP_SOURCE`）的 `PendingPresentId`、`ScanPresentId`；`RKG_DISP` 的 `Plane` 子结构：`MpoCapsOn`、`MpoVsyncReports`、按（源，层号）的 `MpoPendId`/`MpoPendPa`/`MpoScanId`/`MpoScanPa`，"一笔提交的完成记账"一组（`MpoCommitSeq`、`MpoFlipTag`、`MpoPendLayers`、`MpoPendClosed`、`MpoScanClosed`、`MpoLatchSeq`、`MpoScanGen`）；`PlaneDiag` 子结构里诊断用的收下、报出与上报记录（`MpoAccId` 起的一节）；日志环记录的集合变化种类 `RKG_DISP_MPO_LOG_SET`（带 `CloseId`）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_scan_k.h` | 记账函数的原型（"多平面翻页的完成上报"一节）；只经 `driver/dispout.h` 包含；`RKG_DISP_VSYNC_*` 在 `driver/dispout_calc.h` |
| `driver/dispout_diagout.h` | 0xE03 末尾 `RKG_DISP_MPO_DDI_STATE` 第 2 版的 `RKG_DISP_MPO_VSYNC_REC`；只经 `driver/dispout.h` 包含 |
| `driver/dispout_calc.c` | 纯函数 `RkgDispCalcFlipConfirmed`（整笔生效的判据）、`RkgDispCalcVsyncKind`、`RkgDispCalcOffTargetPa` |
| `driver/dispout_mpo_calc.c` | 纯函数 `RkgDispCalcMpoSetPut`、`RkgDispCalcMpoSetLatch`、`RkgDispCalcMpoSetOpen`（一笔提交的记账与开着的叠加层）、`RkgDispCalcMpoVsyncPlanes`（通知的平面项）与 `RkgDispCalcMpoWaitLate`（500 ms 等待行） |
| `driver/dispout_mpo.c` | 记账的执行层 `RkgDispMpoPend`、`RkgDispMpoPendDrop`、`RkgDispMpoScanPut`、`RkgDispMpoLatch`、`RkgDispMpoRecordsClear`、`RkgDispMpoPublish`、`RkgDispMpoScanRead`、`RkgDispMpoRecSync`；被拒的一笔 `RkgDispMpoFlipRefusePages`；被拒、不等确认的一笔（`RkgDispFlipRefuseMarkPlan`、`RkgDispFlipRefuseMark`）；集合变化行 `RkgDispMpoSetNote`；0xE03 末尾第 2 版的每源上报记录 `RkgDispMpoDdiStateFill` |
| `tools/gpudiag.ps1` | `disp` 的 `mpo vsync source <N>` 行（`Get-DispMpoVsyncText`） |
| `driver/dispout_mpo.h` | `RKG_DISP_MPO_SET` 与记账规则、几个纯函数的入参与结论码 |
| `driver/dispout_flip.c` | 翻页本体记层 0 的一笔（`RkgDispFlipPend`），被拒、不等确认的一笔交给 `driver/dispout_mpo.c` 的 `RkgDispFlipRefuseMarkPlan`；关窗口时把这一层记成关掉（`RkgDispMpoClosePort`）；第 3 版 DDI 入口记关掉的层的编号与收下的编号（`RkgDispMpoCallRecord`）、集合变化；`RkgDispVsyncFill` 按平面填通知并计数、写日志，`RkgDispMpoVsyncWatch` 记每源上报并写等待行 |
| `driver/dispout_irq.c` | ISR 记本口锁存序号、判整笔生效；DPC 按纯函数选类型、按序号锁读已生效的一笔、调 `RkgDispVsyncFill`（`RkgDispIsrSource` 与两个上报函数） |
| `driver/qai.c` | 报 `SupportMultiPlaneOverlay` 时置 `MpoCapsOn` |
| `test/hosttest_disp.c` | 主机单测 `DSP-MPO-VSYNC mpo flip done`（类型判据）、`DSP-SCAN-FLIP flip per port`（整笔生效的判据） |
| `test/disp/mpo_flip.c`（`hosttest_mpo`，骨架 `test/hosttest_mpo.c`、共用头 `test/disp/hosttest_mpo.h`） | 主机单测 `DSP-MPO-VSYNC vsync`（记账与通知的平面项）、`DSP-MPO-VSYNC commit`（整笔生效的模型：写入、发布、帧起点与 DPC）、`DSP-MPO-VSYNC wait`（开着的叠加层与等待行的判据）、`DSP-MPO-VSYNC close id`（关掉的层的编号随同一笔报出）、`DSP-MPO-FLIP desk off`（层 0 关着的那一笔） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内核侧呈现](../../present/README.md)（`DSP-PRES`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[截屏与录屏](../../../d3d-umd/present/screen-capture/README.md)（`D3D-PRES-CAPT`）、[硬件翻转队列](../../scanout/hw-flip-queue/README.md)（`DSP-SCAN-HWFQ`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- `design.md`：系统怎样比对完成通知、编号的流转、类型的判据、并发与设计选择。
- `testing.md`：主机单测与开发板判据。
- `troubleshooting.md`：现象、原因与处理。
