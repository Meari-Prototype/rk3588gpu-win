---
id: DSP-MPO-AFBC
title: Cluster 窗口与 AFBC
paths:
  - driver/dispout_mpo.h
  - driver/dispout_mpo_calc.c
  - driver/dispout_vop2.c
  - test/hosttest_mpo.c
  - test/disp/hosttest_mpo.h
  - test/disp/mpo_cluster.c
  - driver/dispout_flip.c
  - driver/dispout_dpsurf.c
---
# Cluster 窗口与 AFBC

本模块把桌面与叠加平面放进 VOP2 的 Cluster 窗口扫描。Cluster 窗口块的寄存器写表（线性）在本模块；
AFBC 布局核对也归本模块。

## 职责

- 打开一个线性 Cluster 窗口的 13 笔写清单，关闭的两笔，都是纯函数，仅算不写
  （`RkgDispCalcMpoClusterOpenWrites`，`driver/dispout_mpo_calc.c`；`RKG_DISP_MPO_CL_WRITES`，`driver/dispout_mpo.h`）。
- 打开一个 AFBC 的 Cluster 窗口的 20 笔写清单（`RkgDispCalcMpoClusterAfbcWrites`；笔数常量
  `RKG_DISP_MPO_CL_AFBC_WRITES`）。从 AFBC 换回线性没有专用的写表：蓝屏与停机交回都按线性打开表整张写，见
  [design](design.md)"从 AFBC 换回线性"一节。
- 行缓冲半块位（`AFBCD_CTRL` 的 bit7，块内 `+0x6C`）：线性的 Cluster 也要写 1，否则每 16 行仅有前 8 行有内容。
  依据写在本目录的 design 与 platform。
- 打开前的电源核对：`SYS_STATUS0` bit8～11 是 CLUSTER0～3，有一位不是 0 就不开并写是父域还是本域；驱动不写
  `SYS_PD_CTRL`（`RkgDispCalcMpoClusterPower`，`driver/dispout_mpo_calc.c`）。
- 线性缩放：仅写亮度一组（`SCL_FACTOR_YRGB` 与 `WIN_CTRL1` 的两个模式位），上限 4 倍。
- 第二个口的桌面已经接上这张表：`DeskCluster` bit1 = 1 时第二个口的桌面绑 CLUSTER1，绑定用 13 笔写清单与电源核对，
  撤回用关窗两笔，序列与调用时机见[视频端口与图层](../../hdmi/vp-layers/design.md)。
- 目标 2（DP）的桌面窗口是 CLUSTER0，也接上同一张表：点亮 VP0 与每帧翻页都按这块缓冲的布局写整张表（AFBC 20 笔或
  线性 13 笔），读通道号 2/3、总线 0、父域电源位 bit8。缓冲的布局、格式、分配宽高与行距由翻页记下，点亮按扫描地址取回
  （`RkgDispFlipDpSurface`）；调用时机见[翻页的设计](../../scanout/flip/design.md#目标-2dp的翻页)。
- 第一个口的桌面也接上了：`DeskCluster` bit0 = 1 时接管之后换 CLUSTER2，走同一张 13 笔写清单加 ESMART2 的
  `WIN_EN` 清 0，一笔提交；读回不符当场按快照原样写回（ESMART2 开、CLUSTER2 关，就是关窗那两笔加 `REGION0_CTRL` 的
  快照值），停机换回用同一张关窗表。时机与前提见[第一个口接管](../../scanout/port0-takeover/design.md)
  （`RkgDispPort0DeskSwitchTo`，`driver/dispout_vop2.c`；`driver/dispout_calc.c`）。
- 三张表的调用方：打开表（线性 13 笔与 AFBC 20 笔）由叠加平面的每帧写表（`RkgDispMpoFlipPlane`，
  `driver/dispout_mpo_calc.c`）与桌面窗口的写表调用。桌面窗口三处（每帧翻页的桌面整张表、第二个口的桌面绑定
  `RkgDispLayerBindCommon`、第一个口换窗 `RkgDispPort0DeskSwitchTo`）都经同一个函数 `RkgDispVop2WinTable`
  （`driver/dispout_vop2.c`）排表，提交之后按写组逐笔读回（`RkgDispVop2GroupCheck`，同一寄存器只比最后一笔）。AFBC 布局的核对在 `surfdesc.h` 与 `alloc.c`（分配时）。
  目标 2 的两处（点亮 `RkgDispVp0DeskTable` 经同一函数、每帧翻页 `RkgDispFlipDpTable` 直接填两张表的入参）不经过
  `DeskGeom`/`DeskState` 这些按口定长的记录。


## 边界

- 窗口与槽位的规划、层序与归属归[图层池](../layer-pool/README.md)；能力查询与逐平面核对归[能力与配置核对](../caps-check/README.md)。
- Esmart 窗口的叠加写表归[多平面翻页](../plane-flip/README.md)；本模块的表接四个 Cluster 窗口（CLUSTER0～3），
  叠加池仍只用 CLUSTER1～3（池的布局表里没有 CLUSTER0，它归 VP0）。
- 换桌面窗口的时机（与每帧翻页互斥、读回不符时写回）归换窗口的调用路径；本模块仅回答"写哪些寄存器"。
- 寄存器与字段的事实本身在[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#Cluster%20窗口)。

## 代码位置

- 原型与块内偏移、掩码常量在 `driver/dispout_mpo.h`；实现与 Esmart 写表同文件，在 `driver/dispout_mpo_calc.c` 的 Cluster 窗口一节。
- `RkgDispCalcMpoClusterOpenWrites`：打开的写清单；`RkgDispCalcMpoClusterCloseWrites`：关窗口的两笔
  （`WIN_CTRL0` bit0 与 `CLUSTER_CTRL` bit0）；`RkgDispCalcMpoClusterPower`：电源核对。驱动的读回按写组逐笔比
  （`RkgDispVop2GroupCheck`，`driver/dispout_vop2.c`）。
- `RkgDispCalcMpoClusterAfbcWrites`：AFBC 打开的 20 笔。块内偏移、掩码、AFBC 格式码与两种 10 位
  格式的常量都在 `driver/dispout_mpo.h` 的 AFBC 那一节。
- 单测在 `test/disp/mpo_cluster.c` 的 `DSP-MPO-AFBC cluster` 与 `DSP-MPO-AFBC cluster afbc`（影子寄存器夹具在骨架 `test/hosttest_mpo.c`，原型在 `test/disp/hosttest_mpo.h`；含 CLUSTER0 与 CLUSTER1 逐笔对比的
  "同一张表、只有块偏移差 0x200" 用例）。
- 调用方：第二个口的桌面绑定（`RkgDispLayerBindGeom` 经 `RkgDispLayerBindCommon`，`DeskCluster` bit1 = 1 时接上）、第一个口的换桌面窗口
  （`RkgDispPort0DeskSwitchTo`，`DeskCluster` bit0 = 1 时接上）与目标 2 的点亮、每帧翻页（`RkgDispVp0DeskTable`、
  `RkgDispFlipDpTable`）都在用这张表（`driver/dispout_vop2.c`、`driver/dispout_flip.c`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内核侧呈现](../../present/README.md)（`DSP-PRES`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[截屏与录屏](../../../d3d-umd/present/screen-capture/README.md)（`D3D-PRES-CAPT`）、[硬件翻转队列](../../scanout/hw-flip-queue/README.md)（`DSP-SCAN-HWFQ`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- `design.md`：写清单的口径与设计选择。
- `platform.md`：板上读数与窗口延迟的处理。
- `testing.md`：单元测试的覆盖与上板判据。
