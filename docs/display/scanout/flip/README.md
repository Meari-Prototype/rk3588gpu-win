---
id: DSP-SCAN-FLIP
title: 翻页
paths:
  - driver/dispout_flip.c
  - driver/dispout_calc.c
  - driver/dispout_irq.c
  - driver/dispout_vop2.c
  - driver/dispout_regs.h
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_diagout.h
  - driver/dispout_diag.c
  - driver/escape.c
---
# 翻页

系统调 `SetVidPnSourceAddress` 时，本模块把主表面的段地址换成物理地址、核对该写，再经唯一写点交给源号对应的端口扫描。

## 职责

- 只接光圈段（段 1）；按源的目标位图写接这个源的口，复制开着时复制源不写目标 1，其余一律拒绝。
- 口要先就绪：端口 0 看接管读回的固件扫描地址，端口 1 看是否已点亮。
- 按提交模式核对整面：在光圈段内、4 GiB 以下、页对齐、格式能直接扫描。
- 换模式的开关非 0 时，写端口 0 之前先判断缓冲够不够端口 0 当前的窗口；不够就让端口 0 扫描固件帧缓冲，这次翻页
  仍然记账、仍然报完成。判定见 [design.md › 端口 0 的缓冲长度判定](design.md#桌面窗口：一份描述、一个写点)。
- 每帧路径只写本口桌面的地址（线性两笔、AFBC 三笔），布局变化时写整张表；写成功后才置待确认地址。
- 模式切换走 PASSIVE 慢路径，写后轮询读回。
- 拒绝时计一次 `FlipReject`、限频记一行 'W'，一笔寄存器都不写。
- 成功时计 `FlipCount`，并记下本次的地址口径 `AddrForm`。
- 多平面叠加的设扫描地址接在同一个核对上：第 1 版与第 3 版（`…Overlay3`）都接源 0、源 1 与一个平面，两版共用一段
  处理 `RkgDispMpoApply`。
- 那一路的平面数为 0 或平面没开时不写寄存器、继续扫描上一帧，计数并限频记一行；这一行打本源的扫描地址。
- 两版的拒绝计数在 `gpudiag disp` 的 `mpo` 行（第 3 版是扩展时源 1 的每帧翻页），不在 `flip / reject` 那一行。
- 每帧与模式切换的日志行带上分配句柄与提交号，可以从日志读出这次翻页用的是哪块分配、哪次提交之后。

## 边界

- 写口的寄存器归[第一个口接管](../port0-takeover/README.md)（端口 0）与[视频端口与图层](../../hdmi/vp-layers/README.md)
  （端口 1）。本模块只调用 `RkgDispIssueDeskTable`、`RkgDispIssueBaseLayout` 与 `RkgDispSwitchDesk`。
- 段地址换算与光圈段簿记归[光圈段与 `vop_mmu` 映射](../../../kmd/memory/scanout-segment/README.md)。
- 垂直同步中断、`ControlInterrupt` 与 `CRTC_VSYNC` 上报归[垂直同步中断](../vsync/README.md)。本模块只读它确认的结果。
- 扫描行查询归[扫描行查询](../scanline/README.md)。`RkgDispGetScanLine` 与本模块同文件，不属本模块。
- 提交模式由 [VidPn 与模式枚举](../../topology/vidpn/README.md) 与[模式设置](../../topology/mode-set/README.md)
  记录。本模块只读源记录里的副本。
- 能力位 `SupportDirectFlip` 与光圈段的 `DirectFlip` 标志归[适配器能力报告](../../../kmd/lifecycle/adapter-caps/README.md)。
  本模块只核对提交模式能否直接扫描。
- 呈现请求的判定归 [flip 类 Present](../../present/flip-present/README.md)。本模块只管把地址送上硬件。
- 第一个口的时序不在本模块改。改时序归[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_flip.c` | 入口 `RkgDispSetVidPnSourceAddress`、多平面叠加两版的入口 `RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay` 与 `…Overlay3`、两版共用的 `RkgDispMpoApply`、拒绝 `RkgDispFlipReject`、拒绝原因的用词 `RkgDispFlipWhy` 与 `RkgDispMpoWhy`、两个口桌面窗口的选写法 `RkgDispFlipDeskPlan`、不写时的日志 `RkgDispFlipDeskHold` 与写成之后的记录 `RkgDispFlipDeskDone`（判定纯函数 `RkgDispCalcDeskFlipPlan` 在 `driver/dispout_calc.c`） |
| `driver/dispout_irq.c` | 闭环的另一半：ISR 按本口 `CFG_DONE` 位自清确认 `PendingPa`，DPC 上报确认过的地址 |
| `driver/dispout_vop2.c` | 每帧路径：窗口由本驱动描述时写整张表 `RkgDispIssueDeskTable`（排表 `RkgDispVop2DeskTableWrites`），窗口不归本驱动描述时只写地址 `RkgDispIssueBaseLayout`；慢路径 `RkgDispSwitchDesk`（整张表或只写地址，写、提交、等、读回经 `RkgDispVop2Settle`）与它的线性只写地址入口 `RkgDispSwitchScanBase`；读回 `RkgDispReadBase` |
| `driver/dispout_calc.c` | 纯函数：选口 `RkgDispCalcFlipTargets`、整面长度 `RkgDispCalcFlipSpan`、可否直接扫描 `RkgDispCalcDirectFlipMode` |
| `driver/dispout_regs.h` | 拒绝原因码 `RKG_DISP_FLIP_REJ_*`；核对的输入 `RKG_DISP_FLIP_DESC` |
| `driver/dispout_state.h` | 源记录的 `PendingPa`、`ScanPa`、`AddrForm`；每口桌面窗口的布局与格式 `DeskState`；计数 `FlipCount`、`FlipReject`、`MpoCount`、`MpoOff`、`MpoReject`、`Mpo3Count`、`Mpo3Off`、`Mpo3Reject` |
| `driver/escape.c` | 0xE03 `DISP_STATE` 的显示侧字段与末尾的追加块；两版多平面翻页的计数块由 `driver/dispout_diag.c` 的 `RkgDispMpoCountStateFill` 填 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 排障

见 [troubleshooting.md](troubleshooting.md)。两台扩展时多平面叠加入口拒收源 1 的每帧翻页，第一个口不刷新、
改拓扑后 dwm 停止响应，是其中一条。

## 本目录的文件

- [design.md](design.md)：核对顺序、两条写路径、生效确认、并发与加锁规则、设计选择。
- [platform.md](platform.md)：VOP2 与系统对翻页的约束、整面长度的口径、开发板实测值。
- [reference.md](reference.md)：DDI 的输入与返回码、0xE03 字段、日志行、计数器。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：现象 → 原因 → 怎么查 → 处理。
