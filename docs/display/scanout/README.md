---
id: DSP-SCAN
title: 扫描与翻页
paths: []
---
# 扫描与翻页

本文件写一帧从 dwm 提交到第一个口扫描输出的全过程，以及下级模块共用的数据与规则。模块内部的细节见各自的文档。

边界：把主表面送上屏幕，也就是换扫描地址、垂直同步、扫描行、光标、叠加和颜色。呈现请求的判定归[内核侧呈现](../present/README.md)（`DSP-PRES`）。

## 一帧的路径

下面的路径假定第一个口已经接管，接管归[第一个口接管](port0-takeover/README.md)（`DSP-SCAN-PORT0`）。主表面位于光圈段（段 1）。翻页也只接受这一段。

| 顺序 | 发生什么 | 归哪个模块 |
|---|---|---|
| 1 | dwm 在 GPU 上把桌面画进主表面 | 内核侧呈现 › [主表面](../present/primary/README.md) |
| 2 | dwm 发 flip 类 Present，驱动接受，不生成 GPU 命令 | 内核侧呈现 › [flip 类 Present](../present/flip-present/README.md) |
| 3 | 合成完成后 dxgkrnl 调 `DxgkDdiSetVidPnSourceAddress`，给出光圈段与段地址 | [翻页](flip/README.md) |
| 4 | 换算成物理地址，核对整面，经唯一写点写两笔寄存器 | [翻页](flip/README.md) |
| 5 | 下一个场取走影子寄存器，第一个口改为扫描新地址；本口的提交位随之自清 | [第一个口接管](port0-takeover/README.md) |
| 6 | 帧开始（场）中断进 ISR：清源、计数、读回 MST 核对新地址已生效 | [垂直同步中断](vsync/README.md) |
| 7 | DPC 上报 `CRTC_VSYNC`，带上确认过的扫描地址 | [垂直同步中断](vsync/README.md) |
| 8 | dxgkrnl 释放上一块缓冲，dwm 开始合成下一帧 | [内核侧呈现](../present/README.md) |
| 9 | 系统随时可查询扫描到第几行，驱动按时间估算；本口在可变模式或固定模式下改读硬件行计数 | [扫描行查询](scanline/README.md) |

第 6 步和第 7 步出自同一个中断，分工不同：ISR 只认领与记账，上报在 DPC 里做。

帧率跟显示器的刷新率走。开发板实测的同步频率见[垂直同步中断的硬件事实](vsync/platform.md#开发板实测值)。

链上任一环不成立，后面的步骤就停住：

- 接管失败时显示源报 0；没有源就没有可翻的页面 `[推断]`。
- 翻页被拒时一笔寄存器都不写，只计一次 `FlipReject`。
- 扫描地址不可用时 DPC 不上报，免得系统按不存在的地址安排翻转计时。

## 一次翻页的数据交接

接管读回的地址记进 `FwScanPa`，它是停机交还的目标。每帧的新地址先落在 `PendingPa`。ISR 读回 MST 与它相等时才升为 `ScanPa`。DPC 只报 `ScanPa`。

三个字段的含义、归属与访问方式见[第一个口接管的设计](port0-takeover/design.md#数据结构与归属)。翻页自己另记地址口径 `AddrForm` 与两个计数，见[翻页的设计](flip/design.md#数据结构与归属)。

两条写路径的确认时机不同：慢路径在返回前读回，每帧路径等下一次中断。

## 共用的规则

- 换扫描地址只有一条路：经唯一写点，只有 MST 与 `CFG_DONE` 两笔；中断屏蔽、清除、使能是另一条写路径，归[垂直同步中断](vsync/design.md#接入与使能)。写清单与时机见[第一个口接管的设计](port0-takeover/design.md#写第一个口的寄存器)。
- 每帧的路径不加锁、不分配、不睡眠。它可能在 DISPATCH 或 DIRQL 被调，与中断共享的量只用 `Interlocked*`。
- 先写地址，再写 `CFG_DONE`，顺序不能反。语义见[显示控制器 VOP2 与 HDMI 的写与读](../../external/vop2-hdmi/README.md#写与读的语义)。
- 写完不等于生效。只有读回一致才算生效：慢路径轮询读回，每帧路径等下一次中断。见[翻页的设计](flip/design.md#生效确认)。
- 两个开关 `GpuDisplay` 与 `Vop2Irq` 改了要重启 GPU 设备。取值与生效时机见[第一个口接管的参考](port0-takeover/reference.md#注册表开关)。
- 日志按模块分前缀：`disp:`、`disp.vop2:`、`disp.flip:`、`disp.irq:`。
- 扫描期间 `DSP_VTOTAL_VS_END` 只有一个写点 `RkgDispVrrWriteVtotal`（`driver/dispout_vrr.c`），写值带立即生效位；模式设置的时序写组按自己的写法写这一组寄存器，写组期间引擎一笔不写。规则见[可变刷新率的设计](vrr/design.md#DSP-SCAN-VRR-ENG%20拉长前肩的引擎)。
- 这条链的状态只看 0xE03：`AddrForm`、`ScanPa`、`FlipCount`、`FlipReject`、`VsyncCount`、`IsrCount` 都在里面。读法见[诊断类 Escape](../../kmd/diagnostics/diag-escapes/README.md)。

## 链的范围

- 第一个口的时序沿用固件设定的值，本目录的模块不改它。改时序归[第一个口的模式切换](../hdmi/port0-mode-switch/README.md)。
- 第二个口不接管固件：驱动点亮它时自己写时序，时序与图层归[视频端口与图层](../hdmi/vp-layers/README.md)，点亮与待机由[模式设置](../topology/mode-set/README.md)在 Commit 时触发。点亮之后，源 1 接目标 1 时翻页写端口 1 的扫描地址；写哪个口由该源的目标位图决定，不与源号绑定。第二个口的帧开始（场）中断也在点亮时打开。
- 硬件光标是第一个口上的 ESMART3 图层，归[硬件光标](cursor/README.md)；它挂在桌面之上，一帧的合成里包含它。
- 多平面叠加与颜色各有自己的模块，DDI 都已挂上：[多平面叠加](../mpo/README.md)在同一帧里写叠加窗口，[颜色与 Gamma](../color/README.md)在 Commit 成功后装载。本目录只写桌面图层的扫描地址。
- 硬件翻转队列在翻页之上加一层驱动侧的排队：[硬件翻转队列](hw-flip-queue/README.md)按系统给的目标时刻回放第 3 版翻页，写翻页日志并按类型 18 上报；它不改变一帧的写入与生效确认，本目录其余模块的路径不变。
- 帧长引擎在[可变刷新率](vrr/README.md)：每个目标一份，扫描期间只改 `DSP_VTOTAL_VS_END` 的高 16 位，按帧拉长或结束垂直前肩，模式的进入与退出由翻页与帧开始中断决定。周期帧通知在[周期帧通知](periodic-frame/README.md)：按行标志 1 的比较行上报，不改变一帧的写入与生效确认。

## 下级模块

<!-- docs-tree:begin -->
- [第一个口接管](port0-takeover/README.md)（`DSP-SCAN-PORT0`）：沿用固件设定的时序，只换扫描地址。
- [翻页](flip/README.md)（`DSP-SCAN-FLIP`）：SetVidPnSourceAddress 写扫描地址，下一次垂直同步时生效。
- [垂直同步中断](vsync/README.md)（`DSP-SCAN-VSYNC`）：接入显示控制器中断，实现 ControlInterrupt，上报垂直同步。
- [扫描行查询](scanline/README.md)（`DSP-SCAN-SLINE`）：实现 GetScanLine，报告当前扫描行。
- [硬件光标](cursor/README.md)（`DSP-SCAN-CURS`）：用一个图层显示鼠标光标。
- [硬件翻转队列](hw-flip-queue/README.md)（`DSP-SCAN-HWFQ`）：WDDM 3.0 硬件翻转队列：系统一次交多个带目标时刻的翻页，驱动在垂直同步中断里按时刻执行，写翻页日志，处理取消。要求打开硬件调度。
- [可变刷新率](vrr/README.md)（`DSP-SCAN-VRR`）：报告可变刷新率链路能力；按帧拉长垂直前肩，独立翻转时随帧刷新（内置屏与 DP）。
- [呈现时长与 48 Hz 刷新](present-duration/README.md)（`DSP-SCAN-PDUR`）：CheckPresentDurationSupport 回答真实能力；翻页带呈现时长时切到 48 Hz 一类刷新率。
- [周期帧通知](periodic-frame/README.md)（`DSP-SCAN-PFN`）：CreatePeriodicFrameNotification：在垂直同步前的指定时刻周期性通知。
- [画面回读](writeback/README.md)（`DSP-SCAN-WB`）：用 VOP2 写回通道把一个视频端口混合后的画面写进内存，经诊断 Escape 交给板上取帧工具判读；开发板判据据此代替看屏。
<!-- docs-tree:end -->
