---
id: DSP-MPO-CHECK
title: 能力与配置核对
paths:
  - driver/dispout_mpo.h
  - driver/dispout_mpo_calc.c
  - driver/dispout_mpo.c
  - driver/dispout_calc.c
  - driver/qai.c
  - driver/ddi.c
  - test/hosttest_mpo.c
  - test/disp/hosttest_mpo.h
  - test/disp/mpo_check.c
  - test/disp/mpo_pool.c
  - test/disp/mpo_win.c
  - test/disp/mpo_flip.c
  - test/run-disp.ps1
---
# 能力与配置核对

本模块回答每个显示源能叠几个平面，并逐平面核对系统送来的叠加请求。
能叠几个由[图层池](../layer-pool/README.md)的规划决定。核对不通过时给出第几个平面、哪个字段、取值多少，
调用方据此写一条带原因的日志（`RkgDispCalcMpoCheck3`，`driver/dispout_mpo_calc.c`）。

## 职责

- 按本源的平面数填一份能力：平面数（每口最多 3）、RGB 平面数（等于平面数）、YUV 平面数（池里叠加窗口中
  Esmart 的个数）、能力位与两个缩放倍率（`RkgDispCalcMpoCaps`、`RkgDispCalcMpoYuvPlanes`）。
- 源号与端口号不同号：按 `Tgt[].Feed` 找源所在的口，复制时取第一个口，`Feed` 都不匹配时用 `Src[源].TargetMask`
  的第一个目标。两个表都由 `CommitVidPn` 写，因此重启设备后第一次提交之前找不到这个源：能力行写 `port unknown`
  并说明池按哪个口算，核对按备选的口照旧判。求不到端口时返回 0 个平面或拒绝，并写源、字段与取值
  （`RkgDispGetMultiPlaneOverlayCaps`、`RkgDispCheckMultiPlaneOverlaySupport3`，`driver/dispout_mpo.c`；
  `RkgDispCalcMpoSourcePort`，`driver/dispout_mpo_calc.c`）。
- 逐平面核对第 3 版的请求：平面数与层号、层号与分到的窗口（层 1、层 2 按这一次调用分派池里的叠加窗口，
  线性 YUV 只进 Esmart、AFBC 只进 Cluster，见[图层池](../layer-pool/design.md#层与叠加窗口的对应按调用分派)）、
  格式（NV12、YUY2 只放行叠加层，P010 与其它 YUV 四字符码拒）、YUV 平面的分配必须在光圈段、
  源与目标矩形、`ClipRect`、路径缩放后的目标矩形、缩放倍率与降采样奇宽、旋转、翻转、混合、颜色空间
  （RGB 平面等于本源的输出色彩空间；YUV 平面按矩阵选择判，见[YUV 平面](../yuv-planes/README.md)）、
  拉伸质量、SDR 白点、合成后参数。叠加层与翻页共用 `RkgDispCalcMpoPathMap` 做路径换算；复制源含叠加层时以 `clone`
  原因拒绝并交由 DWM 合成，仅桌面层不受影响。倍率上限与翻转按分到的窗口类别收紧：Cluster 窗口 4 倍、一位翻转都不收；
  Esmart 窗口 8 倍、收垂直翻转（`RkgDispCalcMpoCheck3`）。
- 10 位格式 31 只在 Cluster 窗口且 AFBC 时放行；AFBC 平面只许 Cluster 窗口、源矩形左上为 0、
  源宽高等于分配宽高。线性 31 与格式 35 拒，原因写 `10-bit linear cannot be scanned`
  （`RkgDispCalcMpoCheck3`，`driver/dispout_mpo_calc.c`；判据见
  [10 位主表面扫描](../../hdr/argb10-scanout/design.md)）。
- 一次调用可以跨源：第 3 版每个平面自带 `VidPnSourceId`。驱动逐平面取源号，按源分组，每组用本组源的端口、
  池与模式宽高各判一遍；任一组不合格整次拒绝，报的是整次调用里的平面序号与那个组的源号
  （`RkgDispCheckMultiPlaneOverlaySupport3`，`driver/dispout_mpo.c`；`RkgDispCalcMpoCheck3Groups`，
  `driver/dispout_mpo_calc.c`）。
- 关着的平面跳过；平面数为 0 或全关着时返回"关平面"，不写任何窗口。
- 拒绝时给出源号、平面序号、字段码与取值。字段码有固定的英文名，供日志与诊断用（`RkgDispCalcMpoFieldName`）。
- 拒绝时另按平面写一行取证：层号、窗口、格式、布局、分配句柄、建立这块分配的进程号与资源种类；放行行同样写这几项。
  拒绝行只写第一个不合格的平面，这几项才看得出被拒的平面属于谁（`RkgDispMpoEvidenceLog`、`RkgDispMpoPassLog`、
  `RkgDispCalcMpoLayerWindow`）。
- 整次调用因一个源被拒时，同一次调用里的其它源各写一行归属（`the call was rejected for source <失败源> (…)`），
  它们的拒绝计数因此也有原因可查（`RkgDispMpoRejectOthers`，`driver/dispout_mpo.c`）。
- 能力查询与核对两个 DDI 已挂在显示 DDI 段，由开关 `Mpo` 管，缺省 1。`Mpo` = 1 时按池放行，适配器报
  `SupportMultiPlaneOverlay` 与 `MaxOverlayPlanes`；`Mpo` = 2 是探测档，能力按池报、核对每个源仅放行一个平面；
  `Mpo` = 0 时不报叠加平面，但接口 3.2 档仍报 `SupportMultiPlaneOverlay` 与 1 个平面，否则 3.2 档的 dwm 输出路径
  调不到核对（`RkgDispCalcMpoDriverCaps`，`driver/dispout_mpo_calc.c`；`driver/qai.c` 的适配器能力；
  `driver/ddi.c` 的显示 DDI 段）。
- 合成后参数：恒等的一项（不缩放、不翻转、不旋转、整幅）等于没给（`RkgDispCalcMpoPostCompIdentity`）；
  不恒等的一项折算进各平面再判（`RkgDispCalcMpoPostCompJudge`、`RkgDispCalcMpoCheck3`），翻页不写折算后的平面，
  各条都通过时仍整次拒绝。判据见 [design.md](design.md#合成后参数)。
- 探查档的自退出：`Mpo` = 2 时本次加载一发生超时恢复，就把持久状态键里的 `Mpo` 改回 0 并刷盘（参数键里管理员写的 2 不动），日志写一行原因；
  下次开机不再进探查档（`RkgDispMpoProbeExitCheck`，`driver/dispout_mpo.c`；`RkgDispCalcMpoProbeExit`，
  `driver/dispout_calc.c`）。
- 报告了 `SupportMultiPlaneOverlay` 时置 `MpoCapsOn`，[多平面完成上报](../plane-vsync/README.md)据此改报带 `PresentId`
  的完成通知（`driver/qai.c`）。

## 组成

| 名称 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 能力与档位 | `DSP-MPO-CHECK-CAPS` | 三档开关的平面数上限；`DeskCluster` 跟着 `Mpo` 的缺省；适配器的两项多平面能力；每源六项能力与两个倍率位型；YUV 平面数与拉伸 YUV；能力查询 DDI 与限频日志；探查档自退出 | `driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoMode`、`RkgDispCalcMpoLimits`、`RkgDispCalcDeskClusterDefault`、`RkgDispCalcMpoDriverCaps`、`RkgDispCalcMpoCaps`、`RkgDispCalcMpoYuvPlanes`；`driver/dispout_mpo.c` 的 `RkgDispMpoStartup`、`RkgDispMpoProbeExitCheck`、`RkgDispMpoCapsOut`、`RkgDispMpoCapsLog`、`RkgDispGetMultiPlaneOverlayCaps`；`driver/qai.c` 的适配器能力 |
| 逐平面核对 | `DSP-MPO-CHECK-PLANE` | 层号归位；叠加窗口分派；合成后参数的恒等判定；按层号、窗口、格式、分配段、矩形、倍率、旋转、翻转、混合、颜色空间、拉伸质量与白点逐平面判 | `driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoLayerSet`、`RkgDispCalcMpoAssign`、`RkgDispCalcMpoAssignPlanes`、`RkgDispCalcMpoPlaneNeed`、`RkgDispCalcMpoPostCompIdentity`、`RkgDispCalcMpoCheck3`、`RkgDispCalcMpoFieldName`；`driver/dispout_mpo.c` 的 `RkgDispMpoPostCompOk` |
| 源到端口与按源分组 | `DSP-MPO-CHECK-GROUP` | 由 `Tgt[].Feed` 与 `Src[].TargetMask` 求源所在的口；把一次调用按源分组，逐组核对并把组内序号换成整次调用的序号 | `driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoSourcePort`、`RkgDispCalcMpoSourcePortName`、`RkgDispCalcMpoCheck3Groups`；`driver/dispout_mpo.c` 的 `RkgDispMpoSourcePort`、`RkgDispMpoNoPort` |
| 两个 DDI 的计数与日志 | `DSP-MPO-CHECK-DDI` | 核对入口的计数与限频；拒绝、放行、探测档与归属行的日志；拒绝时逐平面的取证行（层、窗口、格式、布局、分配句柄、进程号与资源种类）；0xE03 末尾的计数块 | `driver/dispout_mpo.c` 的 `RkgDispCheckMultiPlaneOverlaySupport3`、`RkgDispMpoCheck3Body`、`RkgDispMpoRejectOthers`、`RkgDispMpoLogReject`、`RkgDispMpoProbeLog`、`RkgDispMpoPassLog`、`RkgDispMpoEvidenceLog`、`RkgDispMpoDdiStateFill` |

## 边界

- 每口能放几个平面、用哪个窗口，归[图层池](../layer-pool/README.md)。本模块仅用池计算来的平面数与两项窗口。
- 写窗口寄存器、关平面与每帧翻页归[多平面翻页](../plane-flip/README.md)。
- 平面完成的判定与上报归[多平面完成上报](../plane-vsync/README.md)。
- YUV 平面的格式表、矩阵选择与 Esmart 的写表归[YUV 平面](../yuv-planes/README.md)；本模块只用它们的结论。
- 线路上的颜色空间与 Gamma 归[颜色与 Gamma](../../color/README.md)。本模块判平面属性里的输入颜色空间与本源的输出色彩空间。

## 代码位置

| 文件 | 本模块的部分 |
|---|---|
| `driver/dispout_mpo.h` | 能力结构 `RKG_DISP_MPO_CAPS`、平面入参 `RKG_DISP_MPO_PLANE_IN`、核对入参 `RKG_DISP_MPO_CHECK3_IN`、按源分组的 `RKG_DISP_MPO_CHECK3_GROUP_IN` 与 `RKG_DISP_MPO_CHECK3_GROUPS_IN`、结果 `RKG_DISP_MPO_CHECK3`、窗口分派的 `RKG_DISP_MPO_ASSIGN_IN` 与 `RKG_DISP_MPO_ASSIGN`、字段码、放行的枚举取值与两个倍率位型、窗口类别与块内偏移的两个助手 |
| `driver/dispout_mpo_calc.c` | `RkgDispCalcMpoCaps`、`RkgDispCalcMpoYuvPlanes`、`RkgDispCalcMpoCheck3`、`RkgDispCalcMpoCheck3Groups`、`RkgDispCalcMpoLayerSet`、`RkgDispCalcMpoAssign`、`RkgDispCalcMpoAssignPlanes`、`RkgDispCalcMpoPlaneNeed`、`RkgDispCalcMpoTally`、`RkgDispCalcMpoOtherSources` 与 `RkgDispCalcMpoFieldName` |
| `driver/dispout_mpo.c` | 两个 DDI `RkgDispGetMultiPlaneOverlayCaps`、`RkgDispCheckMultiPlaneOverlaySupport3`；开关 `Mpo` 的三档处置、池平面数的查询与启动日志；探查档的自退出 `RkgDispMpoProbeExitCheck` |
| `driver/dispout_calc.c` | 探查档自退出的判定 `RkgDispCalcMpoProbeExit` |
| `driver/qai.c` | 开关非 0 且池可用时置 `SupportMultiPlaneOverlay` 与 `MaxOverlayPlanes`，同时置 `MpoCapsOn` |
| `driver/ddi.c` | 显示 DDI 段的能力查询与核对两项 |
| `test/hosttest_mpo.c`、`test/disp/hosttest_mpo.h` | `hosttest_mpo` 的骨架（`Check`、`Section`、影子寄存器夹具与 `main`）与共用头（用例原型、板上读数宏） |
| `test/disp/mpo_check.c` | 主机单测 `DSP-MPO-CHECK check`、`DSP-MPO-CHECK ports`、`DSP-MPO-YUV assign` 与 `DSP-MPO-CHECK layer window` |
| `test/disp/mpo_pool.c` | 主机单测 `DSP-MPO-CHECK caps`、`DSP-MPO-CHECK defaults` |
| `test/disp/mpo_win.c` | 主机单测 `DSP-MPO-CHECK path map`、`DSP-MPO-YUV yuv check` |
| `test/disp/mpo_flip.c` | 主机单测 `DSP-MPO-CHECK ddi count`、`DSP-MPO-CHECK layers` |
| `test/run-disp.ps1` | 第 4 段编译并运行 `hosttest_mpo`，本模块的用例与图层池共用同一支可执行文件 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内核侧呈现](../../present/README.md)（`DSP-PRES`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[截屏与录屏](../../../d3d-umd/present/screen-capture/README.md)（`D3D-PRES-CAPT`）、[硬件翻转队列](../../scanout/hw-flip-queue/README.md)（`DSP-SCAN-HWFQ`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- `design.md`：能力的取值、逐平面判据与检查顺序、数据结构与设计选择。
- `platform.md`：能力接口的字段、枚举取值与 VOP2 的硬件限制。
- `testing.md`：主机单测的输入、覆盖清单与开发板判据。
- `troubleshooting.md`：现象、原因与处理。
