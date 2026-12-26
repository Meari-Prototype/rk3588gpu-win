---
id: DSP-BOOT-HAND
title: 停机交回
paths:
  - driver/dispout_post.c
  - driver/dispout_calc.c
  - driver/dispout_core.c
  - driver/dispout_mode.c
  - driver/dispout_vop2.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/device.c
---
# 停机交回

停止 GPU 设备时把画面交回固件帧缓冲：只留一个口继续出画面，把这块缓冲的信息交给系统，并关掉其余口。

## 职责

- 负责：实现 `DxgkDdiStopDeviceAndReleasePostDisplayOwnership`。系统只在 POST 设备的 PnP stop 时调用它 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_stop_device_and_release_post_display_ownership]。DDI 外壳在 `driver/device.c`（L4：本体成功才停设备），本体是 `RkgDispPostStopAndRelease`（`driver/dispout_post.c`）。
- 负责：选保留哪个口。系统传入的目标能原样保留就保留它；它接着显示器但不能保留时改选第一个口；它没有接显示器时不动硬件，返回 `STATUS_NOT_SUPPORTED`；两个口都不能用时返回 `STATUS_UNSUCCESSFUL`。选择是纯函数 `RkgDispCalcPostKeep`（`driver/dispout_calc.c`）。
- 负责：先交还扫描地址。调 `RkgDispStop`；扫描地址不等于 `FwScanPa` 时经唯一写点写回，并等 40 ms。第一个口一律写回，保留第二个口时它也要扫描这块缓冲。
- 负责：写回之后确认硬件光标图层（第一个口的 ESMART3）关着。`WIN_EN` 已是 0 时一笔不写；是 1 时关掉，按端口 0 的 `CFG_DONE` 提交并读回核对。这一步放在关任何口之前：第一个口关掉之后，这个窗口再没有提交点。
- 负责：保留第二个口时，把它的桌面窗口（`DeskWin[1]`：ESMART0，`DeskCluster` bit1 为 1 时是 CLUSTER1）的 MST 指向固件帧缓冲并读回核对。读回确认之后，按显示器电源的关输出步骤关掉第一个口。第二个口没有保留时，由停设备那一步按显示器电源的关输出步骤关掉。
- 负责：保留第二个口且它的桌面布局是 AFBC 时，先用线性桌面表（固件帧缓冲的宽、高、行距）把 CLUSTER1 整张写成线性并读回确认，再走只写地址一步（`RkgDispSwitchDesk`，`driver/dispout_vop2.c`）。第一个口由 `RkgDispStop` 换回 ESMART2，ESMART2 只有线性表，不另写。
- 负责：写回后读回核对。没有确认时不返回任何信息，返回失败。第一个口的读回与可见性都按 ESMART2 取：当 `DeskCluster` 的 bit0 把桌面换到 CLUSTER2 时，`RkgDispStop` 的反向换窗把桌面记录移回 ESMART2，因此交回系统前的每一笔都落在 `0x1C14` 与窗口 8 上。
- 负责：交回前的清理。把固件帧缓冲清成黑（按马上要报告出去的行距与高度，经 `PAGE_WRITECOMBINE` 映射，CPU 写完解映射），再把保留口的可见性置为打开（写它当前桌面窗口 `DeskWin[口]` 的 `WIN_EN`：Esmart 在 `REGION0_CTRL`，Cluster 在 `WIN_CTRL0`；经中断同步写这一位并提交该口，等 `CFG_DONE` 自清后读回）。任一步做不成时返回 `STATUS_UNSUCCESSFUL`。
- 负责：填 `DisplayInfo`。物理地址取 `FwScanPa`，宽高与行距取接管时选定的初始模式。
- 负责：报告的目标号取选择结果，与真正保留的口一致；ACPI 号只在保留第一个口且取回执成功时沿用回执值。
- 负责：每次写一行 `disp.post: stop+release: target <入参> -> keep port <n> (<规则名>): …`，带保留的口、规则名与两个口各自的去向。日志行的含义见 [reference.md](reference.md)。
- 负责：颜色格式只报告 `X8R8G8B8` 或 `A8R8G8B8`，其它值按 `A8R8G8B8` 报告。
- 负责：返回成功即交回已就绪，由 L4 外壳调 `RkgDxgkStopDevice`（`driver/device.c`）停设备；文档规定成功之后系统不再调 `DxgkDdiStopDevice`。本模块不回调 L4。
- 负责：失败时按原因返回 `STATUS_UNSUCCESSFUL` 或 `STATUS_NOT_SUPPORTED`。系统随后按 Windows 7 的做法调 `DxgkDdiStopDevice` [网页: 同上]。
- 负责：停设备开域超时之后 `PD_ESMART` 仍关着时（`SYS_STATUS0` bit15 为 1），不读写 ESMART1～3 的窗口块，跳过光标、叠加收尾、写回与交还四步，写一行 `E` 说明第一个口没有交回；POST 交还在同一状态下回 `STATUS_UNSUCCESSFUL`，不读 ESMART2 与两个口的光标窗口。判定与后果见 [design.md](design.md#PD_ESMART%20没开时)。
- 负责：停止与移除时按逆序关掉第二个口：热插拔线程 → 关链路 → 图层 → VP1 待机（接口位与 CRU 写回）→ PHY1 复位 → TX_ON 恢复。这几步在 `RkgDispModeOffLocked` 里，由 `RkgDispPort1Off` 持 `Disp->Lock` 调用（`driver/dispout_mode.c`）。
- 负责：停止设备时先关叠加窗口再交回扫描地址。`RkgDispMpoPlanesReset` 在关 Gamma 表那一步关掉两个口的全部叠加窗口，之后才到 `RkgDispStop` 的写回与交回（`driver/dispout_core.c`）。
- 负责：第二个口的待机没有等到回执时再关一次；仍没有确认时保留可扫描内存段。关之前本来就在待机的那一类不读回执、不再关一次、不算泄漏，见 [reference.md](reference.md#第二个口待机回执的处置)。

## 边界

- 不负责：接管读回的 `FwScanPa`、写回条件、等 40 ms 与失败时置 `Dev->Leaked`，归[第一个口接管](../../scanout/port0-takeover/README.md)（`DSP-SCAN-PORT0`）。本模块只调它的 `RkgDispStop`。
- 不负责：帧缓冲几何的来源（回执或回退），归[接管开机画面](../boot-takeover/README.md)（`DSP-BOOT-TAKE`）。
- 不负责：第二个口的点亮、撤回与关输出顺序，归[模式设置](../../topology/mode-set/README.md)（`DSP-TOP-MODE`）与[视频端口与图层](../../hdmi/vp-layers/README.md)（`DSP-HDMI-VP`）。本模块只决定何时、把哪个口的视频端口指向固件帧缓冲，以及何时关掉不用的口。
- 不负责：硬件光标的绑定、解绑与重绑，归[硬件光标](../../scanout/cursor/README.md)（`DSP-SCAN-CURS`）。本模块只读回确认解绑生效，没有生效时补一笔。
- 不负责：桌面窗口的偏移、编号与使能位的定义，归[视频端口与图层](../../hdmi/vp-layers/README.md)（`DSP-HDMI-VP`）与 `dispout_regs.h`。本模块只按纯函数 `RkgDispCalcPostClean` 给的窗口与使能位偏移打开 `WIN_EN`。
- 不负责：Gamma 表的装载与关停，归[Gamma 斜坡接口](../../color/gamma-ramp/README.md)（`DSP-CLR-RAMP`）与[Gamma 查找表](../../color/gamma-lut/README.md)（`DSP-CLR-LUT`）。本模块依赖 `RkgDispStop` 关掉两个口的表；Gamma 没有可复位的状态，缺省表的补写见 [design.md](design.md#交回前的清理)。
- 不负责：蓝屏时把画面写进正在扫描的缓冲，归[蓝屏画面](../bugcheck-screen/README.md)（`DSP-BOOT-BUGC`）。
- 不负责：引擎、显存与中断的停机，归 GPU 内核驱动的设备生命周期。本体成功之后由 `device.c` 的 DDI 外壳调它的 `RkgDxgkStopDevice`，本模块不另写停机顺序。
- 当 `DisableAutoAcpiPostDeivce` 为 1 时，GPU0 不是 POST 设备，系统不会调用本 DDI。这一条未在开发板上验证。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_post.c` | `RkgDispPostStopAndRelease`：选保留哪个口、核对地址、写回两个口、确认光标、关掉不用的口、清帧缓冲、打开保留口的可见性、填 `DisplayInfo`；`RkgDispPostClearFw`、`RkgDispPostCursorOff`、`RkgDispPostVisible`：清理的三步 |
| `driver/dispout_calc.c` | `RkgDispCalcPostKeep`：选保留哪个口；`RkgDispCalcPostClean`：清黑范围与保留口的窗口号；`RkgDispCalcPort1HoldAction`：第二个口待机回执的处置；`RkgDispCalcScanAddrUsable`：`FwScanPa` 是否可用 |
| `driver/dispout_core.c` | `RkgDispStop` 的写回；`RkgDispDestroy` 里停线程、关第二个口、解映射、放上下文；`RkgDispPort1HoldRead`、`RkgDispPort1StandbyBefore`、`RkgDispPort1StandbySettle`：待机回执的读回、关之前的待机位、没有确认时再关一次与保留可扫描内存段；`RkgDispStopSummary`：销毁时的泄漏汇总行 |
| `driver/dispout_mode.c` | `RkgDispPort1Off` 与它调的 `RkgDispModeOffLocked`：图层 → VP1 待机 → PHY1 复位 → TX_ON 恢复；`RkgDispPortPowerOff`：保留第二个口时关第一个口（只置 PHY0 三个复位） |
| `driver/dispout_vop2.c` | `RkgDispSwitchScanBase`、`RkgDispReadBase`：第二个口改为扫描固件帧缓冲与两口的读回 |
| `driver/dispout.h` | 本体原型；`RKG_DISP` 的 `HwCursor` |
| `driver/dispout_calc.h` | `RKG_DISP_POST_KEEP_*` 与 `RKG_DISP_POST_PORT`、`RKG_DISP_POST_KEEP`；`RKG_DISP_POST_CLEAN_*` 与 `RKG_DISP_POST_CLEAN`（清黑范围与窗口号）；`RKG_DISP_CALC_P1HOLD_*`（第二个口待机回执的处置） |
| `driver/dispout_state.h` | `RKG_DISP` 的 `Post.FwScanPa`、`Post.AcquireStatus`、`Post.AcquireInfo` 与第二个口的状态字段（`Port1` 子结构）；只经 `driver/dispout.h` 包含 |
| `driver/device.c` | DDI 外壳 `RkgDispStopDeviceAndReleasePostDisplayOwnership`：计 DDI 次数、调本体、本体成功后停设备；`RkgDxgkStopDevice` 的停机顺序；`RkgDispDestroy` 之后释放光圈段簿记与内存池 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
被依赖：[驱动热更新](../../../install/hot-update/README.md)（`INS-HU`）
<!-- docs-tree:deps:end -->

## 日志

前缀是 `disp.post:`。日志行的含义见 [reference.md](reference.md)。

## 本目录的文件

- [design.md](design.md)：DDI 的调用条件、顺序、数据来源、并发规则与设计选择。
- [reference.md](reference.md)：DDI 的入参、出参、返回码与日志行。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
