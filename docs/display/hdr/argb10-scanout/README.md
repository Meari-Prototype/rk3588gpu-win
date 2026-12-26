---
id: DSP-HDR-RGB10
title: 10 位主表面扫描
paths:
  - driver/dispout_calc.c
  - driver/dispout_flip.c
  - driver/dispout_vop2.c
  - driver/dispout_core.c
  - driver/dispout_mode.c
  - driver/dispout_mpo_calc.c
  - driver/dispout_mpo.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_mpo.h
  - test/hosttest_core.c
  - test/hosttest_mpo.c
  - test/disp/hosttest_mpo.h
  - test/disp/mpo_check.c
  - test/hosttest_disp.c
---
# 10 位主表面扫描

本模块决定 10 位 RGB 主表面（DXGI `R10G10B10A2_UNORM`，内核格式 31）能不能直接交给 VOP2 扫描。
只在 Cluster 窗口加 AFBC 上扫；线性 31 与格式 35 降级并写原因。HDR 能用的目标在源模式集里另报一份
31 的源模式（条件与提交记账见 [design.md](design.md) 的"源模式"）。

## 职责

- 每帧翻页按分配记录核对：提交模式是 21（`A8R8G8B8`）或 22（`X8R8G8B8`）时，分配格式 31 加 AFBC、
  且本帧要写的桌面窗口都是 Cluster 才放行；线性 31 与格式 35 降级，原因写
  `10-bit linear cannot be scanned`；31 加 AFBC 但桌面窗口不是 Cluster 时降级，原因写
  `10-bit afbc needs a cluster window`（`RkgDispCalcDirectFlipAlloc`，`driver/dispout_calc.c`）。
- 第 3 版核对：格式 31 只在 Cluster 窗口且 AFBC 时放行；AFBC 平面只许 Cluster 窗口、源矩形左上为 0、
  源宽高等于分配宽高。拒绝时写平面、字段与取值，平面布局从分配快照取（`RkgDispCalcMpoCheck3`，
  `driver/dispout_mpo_calc.c`）。
- 选段：可显示候选的换算格式是 31 时，只有 AFBC 布局才占光圈段；线性 31 降回普通共享段
  （`RkgDispCalcAllocSegPlan`，`driver/dispout_calc.c`）。
- 源模式：开关 `HdrCaps` 为 1、`SetTimings` 非 0（两个开关都缺省为 1）且路径的目标报链路能力位 2 时，每条源模式
  另报一份同尺寸、同行距的格式 31；提交收下后按 21 记。依据见 [design.md](design.md) 的"源模式"一节。
- 桌面窗口：10 位只能经 Cluster 窗口扫。第一个口的桌面记录在接管（启动 GPU 设备）时就换到 CLUSTER2：ESMART2 正在出画面
  时当场换窗；VP2 不出帧（冷启动时固件常不让 PHY0 出像素时钟）或桌面窗口已为分页关掉时，只关两个窗口、写层序并改记录
  （`RkgDispPort0DeskToClusterClosed`，判定 `RkgDispCalcPort0DeskClosedPlan`）。硬件标志与 10 位源模式因此从启动 GPU 设备起
  就按 Cluster 窗口报。整组写回把记录移回 ESMART2 之后，由换模式第 6 步移回。见 [design.md](design.md) 的"桌面窗口的来源"。
- 前提：10 位桌面由 dwm 按 AFBC 建主表面，要 D3D 用户态驱动的
  [AFBC 主表面](../../../d3d-umd/present/afbc-primary/README.md)开着（缺省打开）。关闭 AFBC 时要同时把 `HdrCaps` 写为 0。
- 日志：降级按原因计数（`downgrade_10bit_linear`、`downgrade_10bit_window`），同一原因只写第一次；
  第 3 版拒绝按（源，字段码）去重，行尾接原因串（`driver/ddi.c`、`driver/dispout_mpo.c`）。

## 边界

- AFBC 的布局、分配核对与 Cluster 写表归[Cluster 窗口与 AFBC](../../mpo/cluster-afbc/README.md)。
- 每帧翻页的布局切换、蓝屏退回线性与交回固件归[翻页与扫描地址](../../scanout/flip/README.md)。
- 第 3 版逐平面核对的其余字段（窗口、矩形、倍率、旋转、翻转、混合、颜色空间等）归
  [能力与配置核对](../../mpo/caps-check/README.md)。
- 线路上的 10 位输出、HDR 开关与信息帧归[HDR10 信号](../hdr10-signaling/README.md)与
  [深色](../../color/deep-color/README.md)。
- 用户态把主表面建成 AFBC 的资格判定归 `D3D-PRES-AFBC`（`docs/d3d-umd/present/afbc-primary/`）。

## 代码位置

| 文件 | 本模块的部分 |
|---|---|
| `driver/dispout_calc.c` | `RkgDispCalcDirectFlipAlloc` 的 10 位分支与两个降级原因；`RkgDispCalcAllocSegPlan` 的格式 31 选段 |
| `driver/dispout_flip.c` | `RkgDispFlipApply` 按本帧要写的口取桌面窗口，交给 `RkgDispCalcDirectFlipAlloc` |
| `driver/dispout_vop2.c` | `RkgDispPort0DeskToClusterClosed`：两个窗口都不出画面时把第一个口的桌面记录移到 CLUSTER2 |
| `driver/dispout_core.c` | `RkgDispStart`（接管）按 `RkgDispCalcPort0DeskTakeoverHow` 选当场换窗或只移记录 |
| `driver/dispout_mode.c` | `RkgDispModePort0Layer`（换模式第 6 步）关桌面窗口之后调 `RkgDispPort0DeskToClusterClosed` |
| `driver/dispout_calc.c` | `RkgDispCalcPort0DeskTakeoverHow`：接管走哪条路；`RkgDispCalcPort0DeskClosedPlan`：是否移动的判定 |
| `driver/dispout_mpo_calc.c` | `RkgDispCalcMpoCheck3` 的格式 31 与 AFBC 平面判据；字段名 |
| `driver/dispout_mpo.c` | 第 3 版核对填分配布局与宽高；拒绝行接原因串 |
| `driver/dispout_state.h` | 降级原因码 `RKG_DISP_DFLIP_R_10BIT_LINEAR`、`RKG_DISP_DFLIP_R_10BIT_WINDOW`；只经 `driver/dispout.h` 包含 |
| `driver/dispout_mpo.h` | 平面入参的 `Layout`、`AllocWidth`、`AllocHeight`；字段码 `RKG_DISP_MPO_F_LAYOUT`、`_ALLOC_WIDTH`、`_ALLOC_HEIGHT` |
| `test/hosttest_core.c` | `DSP-PRES-IFLIP flipalloc` 的 10 位用例 |
| `test/disp/mpo_check.c`（`hosttest_mpo`，骨架 `test/hosttest_mpo.c`、共用头 `test/disp/hosttest_mpo.h`） | `DSP-MPO-CHECK check` 的 10 位与 AFBC 平面用例 |
| `test/hosttest_disp.c` | `DSP-SCAN-PORT0 port0 desk switch` 末尾接管与第 6 步移动桌面记录的用例 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- `design.md`：10 位主表面的判据、源模式结论与设计选择。
- `testing.md`：主机单测的输入、覆盖清单与开发板判据。
