---
id: DSP-BOOT-BUGC
title: 蓝屏画面
paths:
  - driver/dispout_post.c
  - driver/dispout_vop2.c
  - driver/dispout_vidpn.c
  - driver/dispout_core.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_scan_k.h
  - driver/dispout_calc.c
  - driver/dispout_mpo.c
  - driver/vopmmu.c
---
# 蓝屏画面

蓝屏时把在出画面的口的桌面窗口指到一块事先备好、映射在 `vop_mmu` 自管区的蓝屏缓冲，再把系统的蓝屏画面用 CPU 写进这块缓冲。不经过 GPU。

## 职责

- 负责：备蓝屏缓冲。`vop_mmu` 就绪时，每次提交模式之后按各目标模式的最大 宽 × 4 × 高 取一块，映射系统空间与 IOVA `0x0100_0000`；只增不减，超过 48 MiB 或分配失败时写 `W`、蓝屏不可用；停机交回时释放（`RkgDispPostBsBufferSync`、`RkgDispPostBsBufferFree`，`driver/dispout_post.c`）。
- 负责：实现 `DxgkDdiSystemDisplayEnable`。按 `TargetId` 与其余仍在出画面的目标取清单（纯函数 `RkgDispCalcBsPick`）：主目的地的源取为该目标提供画面的那一个（`Disp->Tgt[].Feed`），`Feed` 未填写时退回同号源；目标 1 要接着显示器并已点亮、目标 2（DP）要已点亮才当其余的一路（`RkgDispPostSystemDisplayEnable`，`driver/dispout_post.c`）。
- 负责：先清掉本驱动开着的叠加窗口，叠在桌面之上的叠加平面会盖住蓝屏画面。只清窗口的 `WIN_EN`，再写本口的 `CFG_DONE`（`RkgDispMpoBsClose`，`driver/dispout_mpo.c`）。
- 负责：锁存主目标的模式（宽、高、行距 宽 × 4、格式 `A8R8G8B8`），再对清单里每个目标写一张 MST 为缓冲 IOVA 的线性整表与本目标的 `CFG_DONE`；窗口宽高取该口模式与锁存值的较小者。所有口扫同一块缓冲，`BsOther*` 一律置空（`RkgDispPostBsEnableIova`，`driver/dispout_post.c`）。不读 MST，不等待。
- 负责：没有显示上下文、目标号越界、目标 1 没有报进拓扑或没有接显示器、目标 2 没有点亮时返回 `STATUS_NOT_SUPPORTED`；蓝屏缓冲不存在、主目标的模式为 0 或装不下、主目的地的窗口表排不出来时返回 `STATUS_UNSUCCESSFUL`。
- 负责：实现 `DxgkDdiSystemDisplayWrite`。只使用 Enable 锁存的值，把源图裁到锁存的宽高之内（纯函数 `RkgDispCalcBsClip`），逐行用 CPU 复制进蓝屏缓冲，只写一遍；写完之后加内存屏障，保证写合并内存在 VOP2 的 DMA 读之前可见。

## 边界

- 不负责：各源的几何，由[接管开机画面](../boot-takeover/README.md)（`DSP-BOOT-TAKE`）与[VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）在 PASSIVE 路径填写。本模块只读，不修改。蓝屏画面不写[翻页](../../scanout/flip/README.md)（`DSP-SCAN-FLIP`）正在扫的主表面。
- 不负责：光圈段的页表映射与驻留簿记，归[光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/README.md)（`KMD-MEM-SCAN`）。
- 不负责：停机时把扫描地址写回固件值、关第二个口，归[停机交回](../stop-handback/README.md)（`DSP-BOOT-HAND`）。
- 不负责：叠加平面的窗口与层序，归[多平面叠加](../../mpo/layer-pool/README.md)（`DSP-MPO-POOL`）。
- 不负责：把关着的口重新点亮。显示器被显式关闭、第一个口停止输出期间发生蓝屏时，画面仍然写进蓝屏缓冲，但第一个口没有信号，见 [design.md 的“显示器关闭期间的蓝屏”](design.md#显示器关闭期间的蓝屏)。口的关停与唤醒归[显示器电源](../../monitors/monitor-power/README.md)（`DSP-MON-MPWR`）。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_post.c` | `RkgDispPostBsBufferSync`、`RkgDispPostBsBufferFree` 备与放蓝屏缓冲；`RkgDispPostBsTargetState` 取每个目标的状态；`RkgDispPostSystemDisplayEnable` 取清单、清叠加窗口、撤锁存；`RkgDispPostBsEnableIova` 核对缓冲、锁存并逐目标写表；`RkgDispPostBsPinIova` 按目标分派写表，`RkgDispPostBsPinDp` 写目标 2 的 CLUSTER0 线性整表；`RkgDispPostSystemDisplayWrite` 逐行复制 |
| `driver/dispout_vop2.c` | `RkgDispVop2BsDeskTable`：两个 HDMI 口按当前桌面窗口写线性整表与本口 `CFG_DONE` |
| `driver/dispout_vidpn.c` | `CommitVidPn` 与 `SetTimingsFromVidPn` 成功之后调 `RkgDispPostBsBufferSync`（提交模式之后备缓冲） |
| `driver/dispout_core.c` | DDI 外壳：计 DDI 次数后转调本体 |
| `driver/dispout.h` | 两个本体原型 |
| `driver/dispout_scan_k.h` | 备/放缓冲的原型（`RkgDispPostBsBufferSync`、`RkgDispPostBsBufferFree`）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_state.h` | `RKG_DISP` 的 `Bs.Bs*`、`Bs.BsOther*` 锁存字段；`Desk.DeskWin`；只经 `driver/dispout.h` 包含 |
| `driver/dispout_calc.c` | 纯函数 `RkgDispCalcBsClip`（裁剪）、`RkgDispCalcBsPick`（目的地清单）、`RkgDispCalcBsBufSize`（缓冲长度）、`RkgDispCalcBsPlan`（每口写表） |
| `driver/dispout_mpo.c` | `RkgDispMpoBsClose`：按图层池记下的窗口清两个口的叠加窗口 `WIN_EN`，再写本口 `CFG_DONE` |
| `driver/vopmmu.c` | `RkgVopMmuSelfAlloc`、`RkgVopMmuSelfFree`：蓝屏缓冲的页、系统映射与 IOVA `0x0100_0000`；`RkgVopMmuReady`：就绪标志 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
被依赖：[驱动热更新](../../../install/hot-update/README.md)（`INS-HU`）
<!-- docs-tree:deps:end -->

## 日志

两个 DDI 不写日志。它们在任意 IRQL 运行，日志在高于 DISPATCH 的 IRQL 上被丢弃（`driver/log.c`）。DDI 调用次数只进 0xE01 的计数表。

清叠加窗口那一路同样不写日志，也不等待、不获取锁、不分配内存（`RkgDispMpoBsClose`，`driver/dispout_mpo.c`）。

切到蓝屏缓冲那一路每个目标写一张线性整表加 `CFG_DONE`（三个目标全亮时三组）；不读 MST、不等待、不读回核对、不轮询提交位、不写日志（`RkgDispPostBsEnableIova`，`driver/dispout_post.c`）。

蓝屏缓冲的备与放在 PASSIVE 的提交与交回路径上，写 `disp.post:` 行：取到的一段写 `blue screen buffer <长度> bytes (<页数> page(s)) taken and mapped at iova 0x01000000`，释放写 `released`。备不了时写 `W`，写出原因（没有目标模式、最大一帧超过 48 MiB、或取页与映射失败）、目标数、需要的长度与上限；同一原因只写第一次，之后只计数（`RkgDispPostBsBufferSync`、`RkgDispPostBsBufferFree`，`driver/dispout_post.c`）。

## 本目录的文件

- [design.md](design.md)：数据来源、顺序、IRQL 规则、返回码与设计选择。
- [reference.md](reference.md)：DDI 的入参与返回码、锁存字段、没有日志行的原因。
- [testing.md](testing.md)：主机单测与开发板判据。
