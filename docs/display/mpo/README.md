---
id: DSP-MPO
title: 多平面叠加
paths: []
---
# 多平面叠加

多平面叠加（MPO）让一路输出在同一帧里扫出几层画面：桌面一层，叠加层压在它上面，各层由 VOP2 的窗口取数。
本模块把 Windows 的这套能力接到 VOP2：先排好每口能用的窗口，再判系统送来的平面能不能放，然后每帧按平面写窗口，
最后按平面报完成。开关与档位是这块的总口径，诊断从 `gpudiag` 取。

## 开关与档位

注册表 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 下的 `Mpo` 在显示上下文建立时读一次，缺省 1：

| `Mpo` | 报告给系统的能力 | 核对放行几个平面 | 每帧翻页 |
|---|---|---|---|
| 0 | 不报叠加平面，每源 1 个平面；接口 3.2 档另报"支持多平面、仅桌面一个平面" | 仅放行单平面 | 单平面 |
| 1（缺省） | 按每口的池报告 | 按池放行，最多三个平面 | 各平面一笔提交 |
| 2（探查档） | 按每口的池报告 | 仅放行单平面；两个以上一律拒绝并写 `probe mode` | 单平面；一次超时恢复之后开关写回 0 并刷盘 |

- 桌面窗口开关 `DeskCluster` 没写在注册表里时跟着 `Mpo` 取值：`Mpo` 为 1 时取 3（两个口的桌面都放在 Cluster 窗口上），
  `Mpo` 为 0 或 2 时取 0。注册表里写了 `DeskCluster` 时按写的值（`RkgDispCalcDeskClusterDefault`，`driver/dispout_mpo_calc.c`）。
- 原因：系统只在每口有 3 个平面时才给窗口程序做叠加，每口 2 个平面时从不尝试（开发板实测）。每口 3 个平面要求桌面在
  Cluster 窗口上，叠加窗口才凑得出两个。因此缺省档同时把两个口的桌面换到 Cluster 窗口。
- 回退：写 `Mpo` = 0 一项即可，叠加平面与 Cluster 桌面一起退回，两个口回到 ESMART2、ESMART0 桌面。
- 改开关要重启 GPU 设备才生效。启动日志 `disp: DeskCluster <值> (registry|default, follows Mpo): …` 写出取值与来源。
- 档位的取值、适配器能力位与探查档的自退出见[能力与配置核对](caps-check/README.md)。

## 一帧的路径

1. 系统按第 3 版入口（`DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3`）送来这次翻页的平面表；两版关平面的入口并到同一处
   `RkgDispMpoApply`（`driver/dispout_flip.c`）。
2. 核对每个平面：格式、矩形、缩放、旋转、混合、颜色空间，以及层号与池里的窗口对不对得上。任何一条不合就整次拒绝、一笔不写。
3. 排写清单：平面 0 是桌面窗口的地址，照单平面那条路交给翻页本体；其余平面按这一次调用分派到池里的叠加窗口（线性 YUV 只能进
   Esmart、AFBC 只能进 Cluster、线性 RGB 两种都行），按窗口类别写窗口寄存器与混合器，让出的窗口在同一张清单的最前面关掉
   （`RkgDispMpoFlipPrepare`、`RkgDispCalcMpoFlipTable`、`RkgDispMpoFlipEmit`，`driver/dispout_mpo.c`、`driver/dispout_mpo_calc.c`）。
   分派规则见[多平面翻页的设计 › 叠加窗口的分派与换窗口](plane-flip/design.md#叠加窗口的分派与换窗口)。
4. 叠加窗口的寄存器与桌面那笔地址一起，由同一笔 `CFG_DONE` 提交，因此各层在同一个帧起点生效。
5. 各层的编号与层 0 的地址记成本源待生效的一笔；帧起点中断见到本口 `CFG_DONE` 在这一笔之后自清，就把它整笔搬成已生效；
   DPC 按已生效的一笔填 `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2`（`RkgDispIsrSource`，`driver/dispout_irq.c`；
   `RkgDispMpoLatch`，`driver/dispout_mpo.c`；`RkgDispVsyncFill`，`driver/dispout_flip.c`）。

## 每口能叠几层

每口最多三个平面：桌面加两个叠加窗口。用哪几个窗口由桌面窗口决定；线性 YUV 平面只能放在 Esmart 叠加窗口上，
AFBC 与线性 RGB 可以放在两种窗口上，因此每个口能收的 YUV 平面数等于叠加窗口里 Esmart 的个数：

| 端口 | 桌面窗口 | 叠加窗口（槽从低到高） | 限制 | YUV 平面 |
|---|---|---|---|---|
| 第二个口（VP1） | ESMART0（槽 2） | ESMART1（槽 3） | 一个叠加平面 | 0（`HwCursor` = 1 时没有叠加窗口；= 0 时 ESMART1 收 1 个） |
| 第二个口 | CLUSTER1（槽 1） | ESMART0（槽 2）、ESMART1（槽 3） | 两个叠加平面 | 1（ESMART0；ESMART1 归光标） |
| 第一个口（VP2） | ESMART2（槽 6） | ESMART3（槽 7） | `HwCursor` = 1 时没有叠加平面 | 0（`HwCursor` = 1 时没有叠加窗口；= 0 时 ESMART3 收 1 个） |
| 第一个口 | CLUSTER2（槽 4） | CLUSTER3（槽 5）、ESMART2（槽 6） | 两个叠加平面，不占 ESMART3 | 1（ESMART2） |

- "YUV 平面"一列是能力里的 `MaxYuvPlanes`：池里叠加窗口中 Esmart 的个数（`RkgDispCalcMpoYuvPlanes`）。线性 YUV 只有 Esmart
  窗口收得下（Y2R 与色度平面在它里面），Cluster 窗口只有 AFBC 的 YUV，Windows 没有那种分配格式。
- 第一个口的缺省布局里，硬件光标占着 ESMART3 时本口只有桌面一个平面。
- 第二个口的硬件光标占着 ESMART1：光标开着时，ESMART0 桌面的布局只有桌面一个平面，CLUSTER1 桌面的布局是桌面加
  ESMART0 两个平面。
- 复制模式按第一个口算，第二个口返回不可用。
- 判据三条：窗口的归属字段等于本口的视频端口、窗口的槽在本口的槽区间里、叠加窗口的槽高于桌面窗口的槽。三条都成立才报
  对应数量的平面；层序与归属不合这套布局时不报叠加平面并写原因，本模块不改 `OVL_LAYER_SEL` 与 `OVL_PORT_SEL`。
  槽表见[图层池的平台事实](layer-pool/platform.md)，判据见 `RkgDispCalcMpoPool`（`driver/dispout_mpo_calc.c`）。

## 拒绝与日志

每一处拒绝写对象（源、平面序号、层号、窗口）、字段与取值；同一个原因仅写第一次日志，之后仅计数。每帧走通不写日志。
分格计数留在翻页那一份里，最近一次拒绝（平面序号、层号、端口、原因码、字段码、取值与原因名）另外报在 0xE03 出参的
末尾那一块，`gpudiag disp` 打出来。写法规格见[多平面翻页的设计](plane-flip/design.md)。

## 复位与蓝屏时关掉叠加窗口

超时恢复之后，系统按只有主平面重新开始：先发一次模式切换，再发只列层 0 的第 3 版翻页。WDK 规定没列的平面照旧显示，
驱动不关的话，复位前开着的叠加窗口一直盖在桌面上（开发板实测：全屏游戏把画面放在层 1 的 CLUSTER3 上，超时恢复之后
整屏黑，桌面没有回来）。因此下面四处都关掉两个口上还开着的全部叠加窗口：

| 时机 | 调用点 | 另做的事 |
|---|---|---|
| 超时恢复的第一阶段 | `DxgkDdiResetFromTimeout` | 清掉层 1、层 2 的多平面记录；整段持 `Disp->Lock`，先清硬件翻转队列，关叠加窗口之后再关扫描光圈段的窗口（见下文） |
| 超时恢复的第二阶段 | `DxgkDdiRestartFromTimeout` | 清掉层 1、层 2 的多平面记录；持 `Disp->Lock`，先清硬件翻转队列 |
| 停止设备（交回固件、重启 GPU 设备都经过） | `RkgDispStop` 关表那一步，在撤回叠加窗口之前 | 同上 |
| 蓝屏画面 | `RkgDispPostSystemDisplayEnable` | 不写日志、不改记录 |

整卡复位（`DxgkDdiResetFromTimeout`）的显示一段持 `Disp->Lock`，按以下次序做：

1. 清硬件翻转队列。清空之后中断没有可回放的项，不会重开已关的窗口。
2. 关两个口上的叠加窗口。
3. 在出帧的口上等未锁存的提交自清，之后读回的窗口状态才是返回时的状态。
4. 关掉扫描地址在光圈段之内的窗口（桌面与叠加），在出帧的口上等关窗锁存。经恒等窗口扫描的固件画面与驱动自管区的窗口不关。

复位之后，两个 HDMI 口的桌面窗口只由复位之后这个口的第一笔翻页按源的可见状态重开，地址与使能位在同一笔提交里写出；在那之前，可见性打开、口电源开、第二个口绑定等路径都不开窗，因为窗口地址寄存器里仍是系统已撤下映射的旧地址。判定与等待见[光圈段 › 关窗锁存先于撤下映射与 UNMAP 在扫核对](../../kmd/memory/scanout-segment/design.md#关窗锁存先于撤下映射与-unmap-在扫核对)，重开的规则与各开窗路径见[翻页 › 整卡复位之后桌面窗口的重开](../scanout/flip/design.md#整卡复位之后桌面窗口的重开)，整段的次序与持锁见[TDR 复位与重启 › 流程](../../kmd/recovery/tdr/design.md#流程)。

模式切换的慢路径（普通的设扫描地址）同样关掉本口两层叠加窗口。清单与日志见
[多平面翻页的设计](plane-flip/design.md#复位时关掉全部叠加窗口)。

## 诊断

- `gpudiag vop2`：读 VOP2 主窗前 `0x2000` 字节，解出每口的槽区间与归属、开着的窗口、读通道号（重号标出）与电源位。
- `gpudiag disp`：末尾三行 `mpo`，报每口池里的叠加窗口与开关、叠加窗口现读的地址与已确认的扫描地址、两个平面的翻页与
  拒绝计数、最近一次拒绝的平面与原因。
- `gpudiag counters`：两版的多平面 count/off/reject。
- 内核日志 `disp.mpo: flip3 source <N> raw #<n> (…)`：第 3 版调用的原始参数与调用的分类，显示上下文建好之后前 6 次与
  其后 4 次没有开着的平面的调用各记一组，用来核对系统实际送来的字段。格式见
  [多平面翻页的设计](plane-flip/design.md#第%203%20版调用的原始参数行)。
- 上述三处的读法与样例见[诊断工具 › reference.md](../../testing/helpers/diag-tools/reference.md) 的"disp 的 mpo 行"与
  "vop2 的 ARGS_OFFSET 报错"两节；出参布局见
  [诊断类 Escape › reference.md](../../kmd/diagnostics/diag-escapes/reference.md#0xE03%20DISP_STATE) 的 0xE03 一节。

## 下级模块

<!-- docs-tree:begin -->
- [图层池与槽位规划](layer-pool/README.md)（`DSP-MPO-POOL`）：启动时排好两个口的窗口、读通道号、混合器与窗口延迟，不改层序：桌面在 Cluster 窗口，叠加平面用另一个 Cluster 与 Esmart，光标在最上层；每口桌面加两个叠加平面加光标。
- [能力与配置核对](caps-check/README.md)（`DSP-MPO-CHECK`）：回答叠加能力；逐平面核对格式、缩放（Cluster 4 倍、Esmart 8 倍）、矩形、混合与颜色空间，失败写第几个平面与原因。
- [多平面翻页](plane-flip/README.md)（`DSP-MPO-FLIP`）：第 3 版设扫描地址按平面写窗口，一次提交生效；关平面的两版入口并入。
- [多平面完成上报](plane-vsync/README.md)（`DSP-MPO-VSYNC`）：中断里按窗口读回地址；DPC 上报带每个平面 PresentId 的垂直同步。
- [YUV 平面](yuv-planes/README.md)（`DSP-MPO-YUV`）：NV12、YUY2 在 Esmart 窗口上扫描，按颜色空间选转换矩阵；叠加窗口按平面分派；用户态报 YUV 叠加格式、建可显示的视频表面。NV16、NV24 硬件能扫，但 Windows 没有对应的分配格式。
- [合成后缩放](post-composition/README.md)（`DSP-MPO-PSCL`）：第 3 版的合成后参数折算进各平面、光标与复制第二个口的窗口缩放；报虚拟模式能力。
- [Cluster 窗口与 AFBC](cluster-afbc/README.md)（`DSP-MPO-AFBC`）：Cluster 窗口的寄存器（线性与 AFBC）、读通道号与电源域；两个口的桌面都挪到 Cluster 窗口；分配的 AFBC 布局核对；蓝屏与交回固件时退回线性。
- [高于双线性的叠加滤波](filter/README.md)（`DSP-MPO-FILT`）：叠加平面缩放时报告并使用高于双线性的滤波（VOP2 的多抽头缩放）。
<!-- docs-tree:end -->
