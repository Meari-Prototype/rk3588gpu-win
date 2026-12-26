---
id: DSP-MPO-FLIP
title: 多平面翻页
paths:
  - driver/dispout_flip.c
  - driver/dispout_hwfq.c
  - driver/ddi.c
  - driver/ddi_disp.c
  - driver/qai.c
  - driver/dispout_calc.c
  - test/hosttest_disp.c
  - driver/dispout_mpo_calc.c
  - test/hosttest_mpo.c
  - test/disp/hosttest_mpo.h
  - test/disp/mpo_flip.c
  - test/disp/mpo_win.c
  - test/disp/mpo_cluster.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_diagout.h
  - driver/dispout_diag.c
  - driver/escape.c
  - tools/gpudiag.ps1
  - driver/dispout_mpo.c
---
# 多平面翻页

本模块把视频和窗口放到各自的图层上，由显示控制器合成，减少 GPU 合成。

## 职责

- 应答多平面叠加组的两个设扫描地址 DDI：第 1 版 `SetVidPnSourceAddressWithMultiPlaneOverlay` 与第 3 版
  `…Overlay3`。两版都接源 0 与源 1；第 3 版接每口最多三个平面（层 0 桌面、层 1 与层 2 叠加）。
- 报告能叠加几个平面，以及与叠加相关的其它能力位，归[能力与配置核对](../caps-check/README.md)。
- 每个平面绑一个图层和一块扫描缓冲，跟主表面一起交给显示控制器合成。
- 每帧按平面写窗口寄存器，与桌面地址同一笔 `CFG_DONE` 提交；平面关掉时关对应的窗口。
- 记录拒绝的计数与"最近一次拒绝的平面与原因"：分格计数留在 `MpoFlipRejects`，最近一次那笔报在 0xE03 出参末尾
  那一块里，`gpudiag disp` 的 `mpo` 行取它（`RkgDispMpoFlipReject`，`driver/dispout_mpo.c`；
  出参布局见[诊断类 Escape › reference.md](../../../kmd/diagnostics/diag-escapes/reference.md#0xE03%20DISP_STATE)）。

## 组成

| 名称 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| Esmart 叠加窗口写表 | `DSP-MPO-FLIP-WIN` | 由平面属性算 12 笔窗口寄存器与裁剪后的几何；`ClipRect` 与路径坐标映射；关窗口一笔；混合器四笔；格式与 RB 交换 | `driver/dispout_calc.c` 的 `RkgDispCalcMpoPathMap`、`RkgDispCalcMpoCloneReject`；`driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoOverlayPath`、`RkgDispMpoWinIsEsmart`、`RkgDispMpoWinFormat`、`RkgDispMpoWinClipAxis`、`RkgDispMpoWinScaleAxis`、`RkgDispCalcMpoWindowWrites`、`RkgDispCalcMpoWinCloseWrites`、`RkgDispCalcMpoMixerWrites`、`RkgDispCalcMpoWinName`（写表结果码的英文名）、`RkgDispCalcMpoWinLabel`（窗口编号的英文名，例如 `CLUSTER3`；关窗日志与 `dispout_mpo.c` 的日志共用） |
| 拒绝字段与原因名 | `DSP-MPO-FLIP-FIELD` | 写表拒绝后按入参再判一次是哪个字段；字段名与原因名的英文原文 | `driver/dispout_mpo_calc.c` 的 `RkgDispMpoWinClipProbe`、`RkgDispMpoWinProbeSrcLen`、`RkgDispCalcMpoWinRejectField`、`RkgDispCalcMpoWinFieldName`、`RkgDispMpoFlipReject`、`RkgDispCalcMpoFlipName` |
| 每帧写清单与放行数 | `DSP-MPO-FLIP-TABLE` | 按层号排桌面与各叠加层的写清单；关窗清单；一帧放行的平面数 | `driver/dispout_mpo_calc.c` 的 `RkgDispMpoFlipPlane`、`RkgDispCalcMpoFlipTable`、`RkgDispCalcMpoCloseTable`、`RkgDispCalcMpoPlaneAllow`、`RkgDispCalcMpoAllowName` |
| 写点、提交与关窗 | `DSP-MPO-FLIP-EMIT` | 写寄存器与 `CFG_DONE`；关窗口；只换叠加平面与关平面的提交；层 0 列在表里而关着时它的编号随同一笔报出；复位与蓝屏时关掉全部叠加窗口 | `driver/dispout_flip.c` 的 `RkgDispMpoApply`、`RkgDispMpoOverlayFlip`、`RkgDispMpoClosePort`、`RkgDispMpoCloseWin`；`driver/dispout_mpo.c` 的 `RkgDispMpoFlipPrepare`、`RkgDispMpoFlipEmit`、`RkgDispMpoPlanesReset`、`RkgDispMpoBsClose`；`driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoResetWrites` |
| 拒绝的计数与日志 | `DSP-MPO-FLIP-LOG` | 拒绝与通过行的限频计数；DIRQL 记日志环、DPC 写出；平面集合变化行；第 3 版调用的原始参数行与调用分类；0xE03 的最近一次拒绝 | `driver/dispout_mpo.c` 的 `RkgDispMpoFlipRejectNote`、`RkgDispMpoFlipPassNote`、`RkgDispMpoSetNote`、`RkgDispMpoRawNote`、`RkgDispMpoRawKindOf`、`RkgDispMpoFlipLogPut`、`RkgDispMpoFlipLogDrain`；`driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoRawKind`、`RkgDispCalcMpoRawKindName`、`RkgDispCalcMpoRawDue` |

## 边界

- 主表面的扫描地址与每帧翻页归[翻页](../../scanout/flip/README.md)。
- 每口的图层绑定、VP 时序与寄存器写入归[视频端口与图层](../../hdmi/vp-layers/README.md)。
- 呈现请求的类型判断（flip 与 blt）归[内核侧呈现](../../present/README.md)。
- 带叠加平面的 Present 用 `FlipWithMultiPlaneOverlay` 标志，按 flip 类处理（`driver/ddi_disp.c` 的 Present 类型判断）。
- 颜色空间与 Gamma 归[颜色与 Gamma](../../color/README.md)；光标层归[硬件光标](../../scanout/cursor/README.md)。
- dwm 何时把窗口交给独立平面归[程序与 dwm](../../../external/apps-dwm/README.md)。
- 平面完成的判定与上报归[多平面完成上报](../plane-vsync/README.md)；本模块只负责写下地址与编号。

## 代码位置

- 安装了两个设扫描地址 DDI：第 1 版 `SetVidPnSourceAddressWithMultiPlaneOverlay` 与第 3 版 `…Overlay3`，入口分别是
  `RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay`、`RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay3`。
  两版都接源 0 与源 1。
- 两个版本共用一段处理 `RkgDispMpoApply`：核对结果、三个计数、日志行，再把段、地址与第 3 版平面的 `PresentId` 交给
  [翻页](../../scanout/flip/README.md)的本体 `RkgDispFlipApply`（`driver/dispout_flip.c`）。
- 声明硬件翻转队列时，第 3 版入口先调 `RkgDispHwfqSubmit`（`driver/dispout_hwfq.c`）判这一次是立即执行、入队还是重试。
  执行只有 `RkgDispMpo3Run` 一处：入口调用时 `Publish` 为真，返回前发布写组；帧开始时的回放入口 `RkgDispHwfqReplay`
  由快照重建同一次调用再调它，`Publish` 为假，同一源的几项全部回放完之后由 `RkgDispHwfqIsr` 发布一次。
- 第 1 版仅写平面 0（它的入参只有一个平面）；第 3 版按平面表接，平面开着且提供了分配时，走翻页的核对与写点。
- 第 3 版平面的 `PresentId` 随扫描地址记进源记录，由[多平面完成上报](../plane-vsync/README.md)在该帧上屏后报告给系统；
  第 1 版没有编号，记 0（`driver/dispout_flip.c` 的翻页本体）。
- 第 3 版的入参与第 1 版不同：平面表是 `DXGK_MULTIPLANE_OVERLAY_PLANE3` 的指针数组，平面是否开着在平面的
  `InputFlags.Enabled` 里，段与地址在平面的上下文数据 `DXGK_PRIMARYCONTEXTDATA`（`SegmentId` + `SegmentAddress`，
  另一支是 `MmuId` + 虚拟地址）里 [SDK: d3dkmddi.h:6542-6557、:6481-6512]。
- 第 3 版的平面表、平面、上下文表、上下文四个指针都可能为空：先判空再读，判为拒绝并写原因。
- 能力查询 `GetMultiPlaneOverlayCaps` 与第 3 版核对 `CheckMultiPlaneOverlaySupport3` 挂在显示 DDI 段，由开关 `Mpo` 管
  （`driver/ddi.c`）。`CheckMultiPlaneOverlaySupport`、`…Overlay2`、`PostMultiPlaneOverlayPresent` 没挂。
- `SupportMultiPlaneOverlay` 与 `MaxOverlayPlanes` 在开关 `Mpo` 非 0 且至少一个口的池有两个平面时按池置位；
  接口 3.2 档在其余情形也置位，平面数报 1（`RkgDispCalcMpoDriverCaps`；`driver/qai.c`）。判据与原因见
  [能力与配置核对的设计](../caps-check/design.md#DSP-MPO-CHECK-CAPS%20能力与档位)。
  显示能力扩展结构 `DXGK_DISPLAY_DRIVERCAPS_EXTENSION` 整块清零。
- 平面参数的核对是纯函数：第 1 版 `RkgDispCalcMpoCheck`、第 3 版 `RkgDispCalcMpo3Check`，在 `driver/dispout_calc.c`。
  源号越界才拒，源 0 与源 1 都接。单测在 `test/hosttest_disp.c` 的 `DSP-MPO-FLIP mpo`、`DSP-MPO-FLIP mpo3`、`DSP-MPO-FLIP mpo source 1`。
- 叠加窗口的写表也是纯函数，在 `driver/dispout_mpo_calc.c`，按窗口类别与平面分配的布局选：Esmart 的
  `RkgDispCalcMpoWindowWrites` 给 12 笔窗口寄存器（`RkgDispCalcMpoWinCloseWrites` 给关窗口的一笔，
  Esmart 只有线性这一张），Cluster 的 `RkgDispCalcMpoClusterOpenWrites` 给线性的 13 笔、
  `RkgDispCalcMpoClusterAfbcWrites` 给 AFBC 的 20 笔（`RkgDispCalcMpoClusterCloseWrites` 给关窗口的两笔）；
  AFBC 的平面落在 Esmart 叠加窗口上时整次拒绝（原因 `an AFBC plane cannot be scanned on an Esmart window`），
  源矩形不从缓冲左上角起或宽高不等于缓冲宽高时也拒。
  `RkgDispCalcMpoMixerWrites` 给混合器的四笔（不透明四个 0、预乘 Alpha 用光标那四个值）。Esmart 写表还在负坐标与越界时先裁源，裁剪照光标的
  做法；Cluster 写表的目标矩形整个要在屏内，打开前先过电源位核对。单测在 `test/disp/mpo_win.c` 的 `DSP-MPO-FLIP win`、
  `test/disp/mpo_cluster.c` 的 `DSP-MPO-AFBC cluster` 与 `DSP-MPO-AFBC flip afbc overlay`。做法见 [design.md](design.md#DSP-MPO-FLIP-WIN%20叠加窗口的写表)。
- 状态字段：`RKG_DISP` 的 `PlaneDiag.MpoCount`、`PlaneDiag.MpoOff`、`PlaneDiag.MpoReject`（第 1 版）与 `PlaneDiag.Mpo3Count`、`PlaneDiag.Mpo3Off`、`PlaneDiag.Mpo3Reject`
  （第 3 版）。计数在中断同步里改，仅能原子读；`gpudiag disp` 的 `mpo` 行从 0xE03 出参末尾的多平面计数块（`RKG_DISP_MPO_COUNT_STATE`）读出这一组
  （字段在 `driver/dispout_state.h`，块结构在 `driver/dispout_diagout.h`；填充是 `driver/dispout_diag.c` 的 `RkgDispMpoCountStateFill`，
  `driver/escape.c` 的块表只转调；`tools/gpudiag.ps1`）。
- 设扫描地址的拒绝与通过行按版本写成 `disp.mpo: flip1 …` 或 `disp.mpo: flip3 …`；关窗口的行是 `disp.flip: mpo …`
  （`driver/dispout_flip.c`）。第 3 版的原始参数行是 `disp.mpo: flip3 source <N> raw #<n> …`；复位关窗的行是
  `disp.mpo: planes reset (<调用点>): …`（`driver/dispout_mpo.c`）。
- 第 3 版设扫描地址的三个结构在 SDK 头文件里不随接口版本变，3.0 档与 3.2 档是同一份定义
  [SDK: d3dkmddi.h:6284-6305、:6326-6344、:6481-6512、:6542-6557]。`driver/dispout_mpo.c` 开头用编译期断言按 64 位布局
  钉住各字段的偏移（`LayerIndex` 0、`PresentId` 8、`InputFlags` 16、平面结构 144 字节等），两档的正式构建都编这组断言。
- 开发板实测：第 3 版挂上以后，转 180°、转回 0°、切路径时系统共调了 5 次，每次都是
  `disp.flip: mpo3 source 0 planes 1: plane off, no write`（调试级），不蓝屏；按蓝屏那次的经过复现，切路径不再蓝屏。
- 开发板实测：两台扩展时系统把每帧翻页也交给第 3 版。源 1 的那一次平面数为 1、图层 0、开着、上下文 1，
  退役前板上读数：段 2 地址 `0xdf409000`，要写的是端口 0（源 1 的位图 `0x1`）；源 0 报目标 1。更早的包按"不是源 0"拒，
  源 1 的翻页队列阻塞；当前接源 1。

## 已知的硬件能力

- VOP2 用混合槽把窗口叠起来：`OVL_LAYER_SEL` 每 4 位一个槽，`OVL_PORT_SEL` 每窗口 2 位归属。
- RK3588 的混合槽总数是 7。
- 每个 VP 的 port mux 记该口最后一个混合槽号，8 表示该 VP 没有层。
- 每个口绑定的窗口与图层的对应关系见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#主窗与口的对应关系)。
- 驱动判归属时仅读 `OVL_PORT_SEL`、`OVL_LAYER_SEL`、`SYS_PD_CTRL`、`SYS_STATUS0`。
- 窗口有 CLUSTER0～3、ESMART0～3、SMART0～1（最后一对是 RK3568 头文件的命名，RK3588 上这两块是 ESMART2/3），
  每个窗口在 `OVL_LAYER_SEL` 里有一个固定的槽号。
- EDK2 开机把 CLUSTER0/1 + ESMART0/1 分给 VP1，槽号是 [0 1 2 3]；VP2 拿其余四个槽 [4 5 6 7]。
- 各窗口的格式与缩放能力、每口的层数上限：未确认。

## 系统要求

- 多平面叠加组 DDI 是可选的，没挂不会拒绝启动，见 [other.md](../../../external/dxgkrnl/other.md#哪些%20DDI%20可以不实现)。
- 设扫描地址这一项不可选：系统有两条路会调它，两条都不看驱动报的能力位，包装也不判空（dxgkrnl 的
  `VidSchSetVidPnSourceAddressWithMultiPlaneOverlay3` 包装）。
- 能力位为 0 时系统按没有叠加平面处理，合成仍在 GPU 上做 `[推断]`。但上面那两条路照样走：挂上设扫描地址的 DDI
  就能消掉蓝屏，不必置能力位 `[推断]`。
- 能力位为 1 时，dwm 的每帧呈现都带 `FlipWithMultiPlaneOverlay`（flags `0x100c`），系统把每帧翻页交给第 3 版，
  翻页项带多平面标志。这种翻页仅能按图层的 `PresentId` 完成，按地址报的 `CRTC_VSYNC` 完成不了它，2 秒后超时恢复；
  做法见[多平面完成上报](../plane-vsync/README.md)。
- 关平面这一次翻页的平面数与字段、完成判定见 [flip-vsync.md](../../../external/dxgkrnl/flip-vsync.md#关平面翻页)。
- 叠加平面随 Present 一起提交，类型判断见[边界](#边界)的 flip 一条。
- 系统按平面索要格式、位置与缩放能力，这些要求的原文未在本仓库核对，未确认。

### 系统调哪一版

系统有两个版本的设扫描地址接口，各有各的入口。驱动两版都挂，行为相同。

| 系统的动作 | 走哪一版 | 进入的路径 | 依据 |
|---|---|---|---|
| dwm 退出、改显示拓扑（关主表面） | 第 1 版 | `ReleaseVidPnSourceOwner` 或 `SetTimingsFromVidPn` → `DisablePrimaryOnDevice` → 中断同步里调 DDI | 蓝屏转储的调用栈 |
| 销毁一块在平面配置里的分配 | 第 3 版 | `DxgkDestroyAllocation2` → `DxgkDestroyAllocationHelper` → `DxgkDestroyAllocationInternal` → `ADAPTER_DISPLAY::DisableMPOPlanes` → `VIDSCH_EXPORT::VidSchSetVidPnSourceAddressWithMultiPlaneOverlay3` | 蓝屏转储的调用栈；dxgkrnl 的反汇编 |

- 第 3 版这一路仅在源的平面配置里还有这块分配时才走：`DisableMPOPlanes` 先用 `GetLatestPlaneConfigInternal`
  取平面配置，取不到就跳过整段。
- 走到最后一层平面之后，`DisableMPOPlanes` 另调 `DisableAllPlanesOnVidPnSourcesImmediate`。
- 两版的包装都不判空，槽位是适配器对象里存的第 1 版、第 3 版 DDI 入口指针：空槽直接跳到地址 0。
- 第 3 版的包装把入参原样转发，没有把第 3 版转成第 1 版的回退分支：仅挂第 1 版时这一路仍然蓝屏。
- 两版的入参字段不同，对照见 [flip-vsync.md](../../../external/dxgkrnl/flip-vsync.md#第%203%20版：销毁平面上的分配)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内核侧呈现](../../present/README.md)（`DSP-PRES`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[截屏与录屏](../../../d3d-umd/present/screen-capture/README.md)（`D3D-PRES-CAPT`）、[硬件翻转队列](../../scanout/hw-flip-queue/README.md)（`DSP-SCAN-HWFQ`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- `design.md`：一帧多平面翻页从呈现到写的流程、叠加窗口的写表、写清单、关平面、复位时关掉全部叠加窗口、拒绝日志与原始参数行。
- `testing.md`：主机单测与开发板判据。
- `troubleshooting.md`：现象、原因与处理。
