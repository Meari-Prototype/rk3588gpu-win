---
id: DSP-MPO-PSCL
title: 合成后缩放
paths:
  - driver/dispout_mpo_calc.c
  - driver/dispout_mpo.c
  - driver/dispout_core.c
  - driver/qai.c
  - driver/ddi.c
  - driver/dispout_calc.c
---
# 合成后缩放

本模块规定第 3 版核对与翻页怎样处理系统给的合成后参数：把合成后的整幅变换折算进各平面、光标与复制第二个口的窗口缩放，并声明虚拟模式。

合成后参数（post composition）：系统在第 3 版核对与翻页里给每个源附带的一项整幅变换，含翻转位、源矩形、目标矩形与旋转。
它要求硬件把各平面合成之后、源矩形内的画面整体缩放到目标矩形 [SDK: d3dkmddi.h:6514-6534]。

## 结论

| 问题 | 结论 |
|---|---|
| 系统何时给非恒等的合成后参数 | 只可能在 dwm 的虚拟模式下（桌面分辨率小于源模式时，源矩形是桌面那一块，目标矩形是放大后的位置）；虚拟模式要求驱动声明 `VirtualModeSupport`，本驱动仅在开关 `PostComp` 为 1 时声明。开发板实测单屏虚拟模式（桌面 1280×720、源模式 1920×1080）下核对一侧没有合成后参数：dwm 让平面 0 自己从 1280×720 放大到整幅。带叠加平面与 DWM 复制两种情形未取证。详见 [design.md](design.md#系统何时给合成后参数) |
| 视频端口的后处理缩放能不能做 | 不能。它以整幅合成结果为输入，只能缩小到有效区内的一块，做不到"取源矩形一块再放大" |
| 折算进各窗口能不能做 | 能做：每个平面、光标与复制的第二个口都要按合成后变换重算窗口，AFBC 桌面还要支持裁源矩形 |
| 做不做 | 做，用折算进各窗口的做法。声明虚拟模式会改变复制与单屏的模式行为，由开关控制、缺省关，上板逐项验证之后再缺省开。做法见 [design.md](design.md#结论：折算进各窗口) |

## 职责

下面是现行代码的处理。

- 负责：合成后参数的处理口径。核对一侧：恒等的一项（不翻转、不旋转、源矩形等于目标矩形且是整幅模式）等于没给；
  不恒等的一项先判能否折算（`RkgDispCalcMpoPostCompJudge`），再把各平面的目标矩形从源矩形 S 映到目标矩形 T
  （`RkgDispCalcMpoPostCompFoldPlane`），按折算后的平面走核对的各条判据（`RkgDispCalcMpoCheck3`，均在
  `driver/dispout_mpo_calc.c`）。翻页按平面原值写窗口，各条都通过时核对仍整次拒绝（`PostFlip` 为 0）。
  逐项取出合成后参数、按源交给组的是 `RkgDispMpoPostCompTake` 与 `RkgDispMpoCheck3Body`（`driver/dispout_mpo.c`）。
- 负责：开关 `PostComp`（`REG_DWORD`，`Parameters` 键，缺省 0）。驱动加载时读一次，改后要重启 GPU 设备。两种取值：

  | 取值 | 类型 16 应答的 `VirtualModeSupport` | `DxgkDdiGetPostCompositionCaps` | 系统取到的放大与缩小倍率 |
  |---|---|---|---|
  | 没写、0，或 1 以外的值 | 0 | 不安装 | 1.0/1.0（内核替驱动返回） |
  | 1 | 1 | 安装 | 4.0/1.0 |

  放大 4.0 是 Cluster 窗口的放大上限；缩小 1.0 是因为核对拒绝一切缩小。
  三处取同一份判定结果：纯函数 `RkgDispCalcMpoPostCompSwitch`（`driver/dispout_mpo_calc.c`），由 `RkgDispPostCompWantedAtLoad`（`driver/dispout_core.c`）在驱动加载时调用并记下；
  类型 16 的应答在 `driver/qai.c`，安装在 `driver/ddi.c` 的显示 DDI 段，能力查询的本体是 `RkgDispGetPostCompositionCaps`（`driver/dispout_mpo.c`）。
- 负责：开关为 1 的前提。全部视频输出子设备的 `ChildUid` 高 8 位须为 0，否则系统在适配器初始化时返回 `0xC0000059`。
  驱动在加载时按两个口都上报的子设备表核对；有子设备不满足时按 0 处理，并写原因行。本驱动的 `ChildUid` 是 0 与 1（`RkgDispCalcChildTable`，`driver/dispout_calc.c`），满足这一条。
- 负责：开关的两种取值下，核对的判定相同。开关为 1 时系统可能给出非恒等的合成后参数，核对按上一条折算判定，结论都是整次拒绝。
- 负责：翻页一侧不按合成后参数改写窗口，仅在第 3 版翻页的原始参数行里写出它（`RkgDispMpoRawWrite`，`driver/dispout_mpo.c`）。
  每源记最近一次翻页带的合成后参数，与上一次不同时另写一条原始参数行，不受原始参数行的限次影响，每源每次加载最多 64 条
  （`RkgDispCalcMpoFlipPostDue`，`driver/dispout_mpo_calc.c`；`RkgDispMpoRawNote`，`driver/dispout_mpo.c`）。
- 负责：核对一侧的合成后参数原始行（`RkgDispMpoPostCompRaw`，`driver/dispout_mpo.c`）。日志行见下面"日志"一节。
- 不负责：每个平面的缩放、翻转与旋转，归[能力与配置核对](../caps-check/README.md)（`DSP-MPO-CHECK`）与[多平面翻页](../plane-flip/README.md)（`DSP-MPO-FLIP`）。
- 不负责：源模式与目标模式不同时的路径缩放，以及复制模式两个口各自的缩放，归[复制模式](../../hdmi/clone-mode/README.md)。

## 限制

- 系统给出非恒等的合成后参数时，核对整次拒绝（折算不可行时写出哪一项、哪一个平面越界；可行时写出翻页一侧的限制），
  dwm 改为自己合成这一帧 `[推断]`。代价：这一帧不使用叠加平面。
- 开关 `PostComp` 为 0（缺省）时：
  - 能力查询 `D3DKMTGetPostCompositionCaps` 返回 1.0/1.0。
  - 切换到显示器也支持的较低分辨率时，系统可能换时序，显示器重新同步一次。
- 开关 `PostComp` 为 1 时：
  - 系统进入虚拟模式之后给出的非恒等合成后参数仍被核对拒绝，这些帧由 dwm 自己合成，不使用叠加平面。按合成后参数重算窗口的做法见 [design.md](design.md#结论：折算进各窗口)。
  - 声明虚拟模式改变全系统的行为：复制可能改用 DWM 复制，缺省缩放策略、模式列表与光标的坐标口径随之改变（见 [design.md](design.md#声明虚拟模式之后的系统行为)）。
- 两种取值下，内核都不会为独立翻页生成带合成后缩放的翻页：多平面能力报告的拉伸可用，内核不采用这条路径。
- 已知限制：开发板上取证的三种情形（单屏虚拟模式、带叠加平面的虚拟模式、两个口分辨率不同的复制）系统都不发非恒等的合成后参数，dwm 改用平面自己的缩放。翻页按合成后参数折算窗口、光标与复制第二个口的这三项没有系统输入可依，不实施；系统给出这类参数时由核对整次拒绝、dwm 自己合成这一帧，画面正确，只是这一帧不用叠加平面。

## 日志

| 行 | 时机 | 含义 |
|---|---|---|
| `disp: PostComp … (default\|registry), effective … (…): VirtualModeSupport …, DxgkDdiGetPostCompositionCaps hooked\|not hooked, post composition MaxStretchFactor …/1000, MaxShrinkFactor …/1000; … video output child(ren) checked` | 驱动加载，显示 DDI 挂着时 | 开关的原值与来源、有效值与原因、三处对外行为 |
| `disp: PostComp … ignored, treated as 0: video output child … of … has ChildUid 0x…, ChildUid & 0xff000000 = 0x… is not 0; …` | 驱动加载 | 开关为 1 而有子设备号不满足，按 0 处理 |
| `disp: Parameters\PostComp read failed (0x…): using the default 0` | 驱动加载 | 值读不出来（例如类型不是 `REG_DWORD`），取缺省 |
| `disp.mpo: post composition caps source … call … (PostComp …, effective …): MaxStretchFactor …/1000 (0x…), MaxShrinkFactor …/1000 (0x…)` | 每次能力查询 | 源号、本次加载的调用序号与报出的两个倍率 |
| `disp.mpo: check source … raw post composition #… (entry … of …; identity, accepted\|not identity, judged by folding it into the planes of this source): Flags 0x… SrcRect l,t,r,b DstRect l,t,r,b Rotation …, mode W×H` | 核对里某个源的合成后参数或模式与上一次写出的不同时 | 系统给的四项原值，以及恒等放行还是交给折算判定。每源最多 64 行 |
| `disp.mpo: check source … rejected (Mpo …): plane … layer … window …, field …, value …; <原因>; post composition src l,t,r,b dst l,t,r,b folded into the planes; src … dst … alloc W×H layout …` | 折算判定拒绝时（同一源、同一字段只写第一次） | 原因是能否折算的判定（字段 `pPostComposition`）、平面越出 S、折算后某一条判据，或 `post composition folds into the planes, but the flip writes the planes unfolded`；行末平面矩形是折算后的 |
| `disp.mpo: flip3 source … raw #… (…[, post composition change … of at most 64]): … post composition none\|<指针> (flags 0x… src l,t,r,b dst l,t,r,b rot …)` | 第 3 版翻页的原始参数行：驱动加载后的前几次调用；另在本源的合成后参数与上一次不同时写，括号里带 `post composition change` 与序号 | 翻页带的合成后参数；指针为空时写 `none` |

## 代码位置

本模块没有单独的源文件。上面"职责"一节列出的函数分布在能力与配置核对、多平面翻页、适配器能力与显示上下文的源文件里。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内核侧呈现](../../present/README.md)（`DSP-PRES`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[截屏与录屏](../../../d3d-umd/present/screen-capture/README.md)（`D3D-PRES-CAPT`）、[硬件翻转队列](../../scanout/hw-flip-queue/README.md)（`DSP-SCAN-HWFQ`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：系统何时给合成后参数、声明虚拟模式之后的系统行为、取值范围、硬件能力、折算的可行性与选定的做法。
- [testing.md](testing.md)：开关的主机单测与开发板判据。
- [platform.md](platform.md)：上述结论的原文依据：SDK 头文件、dxgkrnl 反汇编、VOP2 参考源码与微软文档。
- dxgkrnl 一侧的完整反汇编事实在 [dxgkrnl 的虚拟模式与合成后参数](../../../external/dxgkrnl/virtual-mode.md)。
