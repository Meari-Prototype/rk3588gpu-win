---
id: DSP-MPO-POOL
title: 图层池与槽位规划
paths:
  - driver/dispout_mpo.h
  - driver/dispout_mpo_calc.c
  - driver/dispout_mpo.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_scan_k.h
  - driver/dispout_vop2.c
  - driver/dispout_cursor.c
  - driver/dispout_core.c
  - driver/dispout_post.c
  - test/hosttest_mpo.c
  - test/disp/hosttest_mpo.h
  - test/disp/mpo_pool.c
  - test/disp/mpo_win.c
  - test/disp/mpo_cluster.c
  - test/run-disp.ps1
  - driver/dispout_calc.c
---
# 图层池与槽位规划

多平面叠加要先把每口能用的窗口排好。上下次序按 WDK 的层号规则：层 0 在最上
（"The top plane (in the z-direction) has index zero"，
[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_plane3.md:55-57]）。
每口的槽区间自上而下是：光标窗口、承载层 0 的桌面窗口（按"当前桌面窗口"的记录 `DeskWin`，缺省是固件点着的那个 Esmart
窗口）、层 1 的叠加窗口、层 2 的叠加窗口，每口最多三个平面。本模块按 `OVL_LAYER_SEL`（`0x604`）与 `OVL_PORT_SEL`（`0x608`）
最后写入的值计算每口的桌面与两个叠加窗口表：窗口编号、槽、混合器偏移、总线号与两个读通道号；排不出来时给出原因
（`RkgDispMpoPoolFill`，`driver/dispout_mpo_calc.c`）。换桌面窗口的两张布局要对调两个窗口的槽，层序由第一个口换窗与第二个口
绑桌面时按本模块的层序计划写定（`RkgDispCalcMpoLayerOrder`）。端口绑上桌面之后，本模块按这张表核对叠加窗口能不能交给翻页并
做一次性写（Esmart 的窗口延迟那一字节，Cluster 不写）；读通道号与总线号由每帧翻页的写表按这张表写。撤回时关窗口，读通道号与
总线号不写回。

## 职责

- 判断本口的窗口能不能进池。判据三条：窗口的归属字段等于本口的视频端口、窗口的槽在本口的槽区间里、
  叠加窗口的槽低于桌面（或上一层叠加）窗口的槽。桌面加层 1 都成立才报两个平面，层 2 也成立时报三个平面；
  层 2 判不过时前两层照报。
- 计算三项窗口参数：桌面窗口与两个叠加窗口。槽位表按 CLUSTER0 的归属分两组，见
  [design.md](design.md#DSP-MPO-POOL-PLAN%20槽位与窗口规划)：用哪一张由 `OVL_PORT_SEL` 的集群 0 归属字段
  （`cluster0_sel_port`）决定，不另传开关。第一个口的两张布局没有 CLUSTER0，两组里逐个相同：缺省是 ESMART2 桌面
  （槽 6）、层 1 CLUSTER3（槽 5）、层 2 CLUSTER2（槽 4）；第一个口的记录在 CLUSTER2（`DeskCluster` bit0 换窗成功
  之后）时桌面是 CLUSTER2（槽 6）、层 1 CLUSTER3（槽 5）、层 2 ESMART2（槽 4）。第二个口按 CLUSTER0 归谁分两种：
  归 VP0 时 CLUSTER0 是目标 2 的桌面窗口，本口区间是槽 1～3、池报两个平面，层 2 那一格没有窗口，原因写
  `this layout has no second overlay window …`；归第二个口时 CLUSTER0 是本口最底一格（槽 0），本口区间是槽 0～3、
  池报三个平面，与第一个口同构。第二个口的两种桌面布局也随归属分组：归 VP0 时缺省是 ESMART0 桌面（槽 2）、层 1
  CLUSTER1（槽 1），`DeskCluster` bit1 = 1 时桌面是 CLUSTER1（槽 2）、层 1 ESMART0（槽 1）；归第二个口时再往下多
  一层，缺省是 ESMART0 桌面（槽 2）、层 1 CLUSTER1（槽 1）、层 2 CLUSTER0（槽 0），`DeskCluster` bit1 = 1 时桌面是
  CLUSTER1（槽 2）、层 1 CLUSTER0（槽 1）、层 2 ESMART0（槽 0）。光标窗口（第一个口 ESMART3、第二个口 ESMART1）
  在本口最上面一格，不在任何一张布局里，光标开关不影响平面数。槽表见[平台事实](platform.md)。
- 给出本口的层序计划（`RkgDispCalcMpoLayerOrder`）：把本口槽区间排成光标、桌面、层 1、层 2，只改本口的格。
- 复制模式下第一个口的表照算；第二个口保留桌面项，但只返回桌面一个平面（`Planes` = 1），叠加项为空，原因码是
  `RKG_DISP_MPO_R_DUAL_TARGET`。VP1、VP2 仍各自扫描目标；仅桌面是现行单端口 MPO 写表与完成记录的限制。
  复制源含叠加层时由[能力与配置核对](../caps-check/README.md)以 `clone` 原因拒绝，交由 DWM 合成。
- 开关 `Mpo` 为 0、端口号越界、层序与归属不合本口的判据时，本口返回不可用并给出原因码。
- 启用本口的叠加窗口：核对池里那个窗口关着、电源域开着、读通道号不与同总线的窗口重叠，再做一次性写——Esmart
  是窗口延迟的一字节（值已对时不写），Cluster 没有要写的（`RkgDispMpoPoolEnable`，`driver/dispout_mpo.c`）。
  窗口的身份（两个读通道号与总线号）随每帧翻页的写表写，启用不写、撤回不写回。
- 开关 `Mpo` = 2（探查档）也按池启用：启用仅看 `Mpo` 非 0，与档位无关。窗口仍然关着（`WIN_EN` 为 0），
  翻页仍仅写单平面。
- 窗口已经开着、电源域关着（Esmart 与 Cluster 各看各的位）、读通道号与同总线的桌面或另一个叠加窗口相同
  （重叠）、池报不出平面时不写寄存器。原因按（口，原因）仅写第一次日志，之后仅计数。
- 撤回本口的叠加窗口：清窗口的使能位（Cluster 是 `WIN_CTRL0` 与 `CLUSTER_CTRL` 两个 bit0）并提交，读回使能位。
  寄存器里其它位保持现值。

## 组成

| 名称 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 槽位与窗口规划 | `DSP-MPO-POOL-PLAN` | 按层序与归属算每口的桌面与叠加窗口，判归属、槽、上下关系与混合器；给出原因码与英文原因名；按布局排本口的层序 | `driver/dispout_mpo_calc.c` 的 `RkgDispMpoLayoutOf`、`RkgDispMpoFillWin`、`RkgDispCalcMpoWinIds`、`RkgDispMpoPoolFill`、`RkgDispCalcMpoPool`、`RkgDispCalcMpoPoolName`、`RkgDispCalcMpoLayerOrder` |
| 叠加窗口的启用与撤回 | `DSP-MPO-POOL-ENB` | 启用前的三条核对；启用只做一次性写（Esmart 的窗口延迟），读通道号与总线号由每帧翻页的写表写；撤回时关窗口，读通道号与总线号不写回；蓝屏时关窗口 | `driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoPoolOpen`、`RkgDispCalcMpoPoolInit`、`RkgDispMpoDlyShift`；`driver/dispout_mpo.c` 的 `RkgDispMpoPoolEnable`、`RkgDispMpoPoolDisable`、`RkgDispMpoPoolDisableAll`、`RkgDispMpoBsClose` |

## 边界

- 叠加窗口的写表（11 笔窗口寄存器、关窗口、两种混合器四值）归[多平面翻页](../plane-flip/README.md)。
- 每帧翻页按平面写窗口、关平面与完成上报归[多平面翻页](../plane-flip/README.md)与
  [多平面完成上报](../plane-vsync/README.md)。
- 每源报几个平面、每个平面的格式与缩放核对归[能力与配置核对](../caps-check/README.md)。
- 混合器与槽的算法不在这里重写。槽区间、归属字段、混合器编号由 `driver/dispout_calc.c` 的纯函数算，
  本模块仅调用（`RkgDispCalcLayerSlotRange`、`RkgDispCalcLayerOwner`、`RkgDispCalcMixer`）。
- 层序的写入不在这里：第一个口换窗（`RkgDispPort0DeskSwitchTo`）与第二个口绑桌面（`RkgDispLayerBindGeom` 经 `RkgDispLayerBindCommon`，都在
  `driver/dispout_vop2.c`）按本模块的层序计划经 `RkgDispVop2OvlApply` 写 `OVL_LAYER_SEL`。
- 桌面的图层绑定与 `CFG_DONE` 提交归[视频端口与图层](../../hdmi/vp-layers/README.md)。启用与撤回挂在它的入口上：
  第二个口在绑上桌面的末尾启用、在解绑的开头撤回；第一个口在设备启停与整组写回之后启用与撤回
  （`RkgDispLayerBindGeom`、`RkgDispLayerBindCommon` 与 `RkgDispLayerUnbind`，`driver/dispout_vop2.c`；`RkgDispCursorStart`、`RkgDispCursorStop`、
  `RkgDispCursorAfterRestore`，`driver/dispout_cursor.c`）。
- 硬件光标对 ESMART3 与 ESMART1 的绑定与撤回归[硬件光标](../../scanout/cursor/README.md)。本模块仅读光标开关，
  决定要不要把这两个窗口计入池里；`HwCursor` = 0 时它们归本模块，光标那一套写表不用。
- 蓝屏时清叠加窗口的 `WIN_EN` 归[蓝屏画面](../../boot-bugcheck/bugcheck-screen/README.md)。

## 代码位置

| 文件 | 本模块的部分 |
|---|---|
| `driver/dispout_mpo.h` | 入参 `RKG_DISP_MPO_POOL_IN`（含 `DeskCluster` 位掩码与桌面记录 `DeskWin`）、一项窗口 `RKG_DISP_MPO_WIN`、输出 `RKG_DISP_MPO_POOL`（桌面加两个叠加）、结论与原因码、`RkgDispCalcMpoWinIds` 与池的原型；启用的三条核对 `RKG_DISP_MPO_OPEN_IN`、Esmart 的三笔 `RKG_DISP_MPO_ENABLE_IN` 与 Cluster 的两笔 `RKG_DISP_MPO_ENABLE_CL_IN` 的入参、出参与原型；窗口类别与块内偏移的 `RkgDispCalcMpoWinIsCluster`、`RkgDispCalcMpoWinRegs` |
| `driver/dispout_mpo_calc.c` | 每口按桌面布局的叠加表（层 1、层 2 自上而下，按 CLUSTER0 的归属分两组各两种配置，见 design.md）、窗口的总线与读通道号表（CLUSTER1 6/7、CLUSTER2 2/3、CLUSTER3 6/7）；一项窗口的填充；`RkgDispCalcMpoPool` 与原因名；层序计划 `RkgDispCalcMpoLayerOrder`；启用的三条核对 `RkgDispCalcMpoPoolOpen`、一次性写 `RkgDispCalcMpoPoolInit` |
| `driver/dispout_mpo.c` | 启用 `RkgDispMpoPoolEnable`（两个叠加格、按窗口类别）、撤回 `RkgDispMpoPoolDisable` 与 `RkgDispMpoPoolDisableAll`、蓝屏的 `RkgDispMpoBsClose`，以及仅写一次的拒绝日志；`RkgDispMpoPoolOverlay` 给适配器信息查询本口有没有池与第一层叠加窗口（按窗口布局算、复制模式一项固定不算，答案不随拓扑变） |
| `driver/dispout.h` | 开关 `DeskCluster` 的名字与缺省 |
| `driver/dispout_state.h` | 两个口上字段（`Plane.MpoOverlayOn`、`Plane.MpoOverlayWin`）、每口"当前桌面窗口"记录 `Desk.DeskWin[]` 与开关值 `Desk.DeskCluster`、拒绝计数；只经 `driver/dispout.h` 包含 |
| `driver/dispout_scan_k.h` | 四个原型（`RkgDispMpoPoolEnable`、`RkgDispMpoPoolDisable`、`RkgDispMpoPoolDisableAll`、`RkgDispMpoPoolOverlay`，"图层池的启用与撤回"一节）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_vop2.c` | 第二个口的两个调用点：`RkgDispLayerBindCommon` 末尾与 `RkgDispLayerUnbind` 开头；按层序计划写 `OVL_LAYER_SEL` 与桌面混合器的两处：第一个口换窗 `RkgDispPort0DeskSwitchTo`（`RkgDispPort0OrderAppend`）、第二个口绑桌面 `RkgDispLayerBindCommon` |
| `driver/dispout_cursor.c` | 第一个口的调用点：`RkgDispCursorStart`、`RkgDispCursorStop`、整组写回之后的 `RkgDispCursorAfterRestore`（都在 `HwCursor` = 0 时） |
| `driver/dispout_core.c` | 停设备：`RkgDispStop` 的关表那一步之前调 `RkgDispMpoPoolDisableAll`；建立上下文时读 `DeskCluster` 并定每口的桌面窗口记录（`RkgDispCreate`） |
| `driver/dispout_post.c` | 蓝屏：`RkgDispPostSystemDisplayEnable` 里调 `RkgDispMpoBsClose` |
| `test/hosttest_mpo.c`、`test/disp/hosttest_mpo.h` | `hosttest_mpo` 的骨架（`Check`、`Section`、影子寄存器夹具与 `main`）与共用头（用例原型、板上读数宏） |
| `test/disp/mpo_pool.c` | 主机单测 `DSP-MPO-POOL pool`（两组布局各两种配置的槽位表逐格核对、层序没写定时的拒绝、两组板上读数、几种改坏的布局）、`DSP-MPO-POOL order`（两个口的层序计划，只改本口字段）、`DSP-MPO-POOL slots`、`DSP-MPO-POOL apply` 与 `DSP-MPO-POOL pool regs` |
| `test/disp/mpo_win.c` | 主机单测 `DSP-MPO-POOL enable`（启用与撤回的整字取值、启用的三条核对） |
| `test/disp/mpo_cluster.c` | 主机单测 `DSP-MPO-POOL cl0 window` |
| `test/run-disp.ps1` | 第 4 段编译并运行 `hosttest_mpo`，与 `hosttest_disp` 共用 `driver/dispout_calc.c` |

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.mpo: port %lu overlay %s (vp %lu slot %lu) enabled: smart_dly @0x6f8 0x… -> 0x… (delay 23 in byte %lu…), commit …, readback 0x…; read ids 0x…/0x… and bus %lu are written by every flip, …`（Esmart 叠加窗口） | I / W | 启用的一次性写与读回；值已对时注明 `already that value, not written`、提交写 `not needed`；`W` 表示提交没确认或读回不符（`RkgDispMpoPoolEnable`） |
| `disp.mpo: port %lu overlay %s (vp %lu slot %lu) enabled: nothing to write at enable (read ids 0x…/0x… and bus %lu are written by every flip, the window delay keeps the boot value), …`（Cluster 叠加窗口） | I | 启用不写寄存器（`RkgDispMpoPoolEnable`） |
| `disp.mpo: port %lu overlay not enabled: 原因 (Mpo %lu); no register written` | W | 没启用的原因：池报不出平面、窗口已经开着、电源域关着（Esmart 与 Cluster 各看各的位）、读通道号与同总线的桌面或另一个叠加窗口相同（重叠）。同一口的同一原因仅写第一次（`RkgDispMpoPoolReject`） |
| `disp.mpo: port %lu overlay %s disabled: region0_ctrl @0x… 0x… -> win_en 0 (%lu write(s)), commit …, readback 0x… (win_en 0); read ids and bus are not written back`（Esmart；Cluster 窗口写 `win_ctrl0`，两笔清 `WIN_CTRL0` 与 `CLUSTER_CTRL` 的使能位） | I / W | 撤回：关窗口并提交，读回使能位（`RkgDispMpoPoolDisable`） |
| `disp.cursor: after the port 0 write back (…): HwCursor is 0, esmart3 belongs to the layer pool -> … (Mpo …)` | I | 整组写回之后第一个口的叠加窗口重新启用，或未启用并写出开关值（`RkgDispCursorAfterRestore`，`driver/dispout_cursor.c`） |

蓝屏路径不写日志：它可能在高于 DISPATCH 的 IRQL 上运行（`GpuLogWrite`，`driver/log.c`）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内核侧呈现](../../present/README.md)（`DSP-PRES`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[截屏与录屏](../../../d3d-umd/present/screen-capture/README.md)（`D3D-PRES-CAPT`）、[硬件翻转队列](../../scanout/hw-flip-queue/README.md)（`DSP-SCAN-HWFQ`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- `design.md`：判据、检查顺序、数据结构与设计选择。
- `platform.md`：槽、归属、混合器、总线与读通道号的板上与硬件事实。
- `testing.md`：主机单测的组与用法。
