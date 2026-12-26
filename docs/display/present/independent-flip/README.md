---
id: DSP-PRES-IFLIP
title: 直接翻转
paths:
  - driver/qai.c
  - driver/dispout_calc.c
  - driver/alloc.c
  - driver/dispout_flip.c
  - driver/dispout.h
  - driver/dispout_diagout.h
  - driver/ddi.c
  - test/hosttest_core.c
---
# 直接翻转

本模块处理直接翻转的内核一侧：向系统报告能力，给光圈段加 `DirectFlip` 标志，把共享可显示分配放进光圈段，在翻页时按分配记录核对要扫描的缓冲，并为排障记录翻页诊断。代码约 1,300 行，按四套机制分成四个微模块。

直接翻转指 dwm 不合成，直接把应用交换链的缓冲送交显示控制器扫描；独立翻转指进入直接翻转之后，应用的帧不经 dwm 的呈现直接翻页。两者是否真正发生，前半由系统能力与段决定，后半由 dwm 的决定与内核固定缓冲的核对决定。

## 职责

| 项 | 做什么 |
|---|---|
| 能力 | `GpuDisplay` 为 1 且 `vop_mmu` 就绪时报告 `SupportDirectFlip` 与 `FlipCaps.FlipIndependent`；不成立时不报 |
| 段大小 | 光圈段的簿记上限：`vop_mmu` 未就绪时 256 MiB，就绪时 1 GiB，与段描述符的 `CommitLimit` 同值 |
| 段门槛 | 带 `DirectFlip` 标志的段上报系统的段长低于 200 MB 时写一行警告，写出段大小与门槛。系统在适配器初始化时自己清掉 `SupportDirectFlip`，驱动无法改写这个结果 |
| 段标志 | 光圈段描述符加 `DirectFlip`（0x400）；VidMm 只在带这个标志的段里为直接翻转的分配钉页并扫描 |
| 可显示分配的段集合 | 共享可显示缓冲缺省打 `F_DISPLAYABLE | F_NO_CPU_VISIBLE`（0x21），放光圈段、读/写集合 0x1；换算格式不是 `A8R8G8B8`、`X8R8G8B8`、`A8B8G8R8`（含没有表面描述的）时降回普通共享的段 1、集合 0x1，并写一行降回原因；带非间接 `pPrimaryDesc` 时由用户态再置 `Flags.Primary` 并填 `VidPnSourceId` |
| 提交模式核对 | 提交模式不是 32 位 RGB、行距装不下一行，或整面不小于 4 GiB 时，这次翻页返回 `STATUS_INVALID_PARAMETER`、不写硬件 |
| 按分配核对 | 提交模式核对之后，按 `hAllocation` 的分配记录再核宽、高、行距与格式。路径旋转不是 IDENTITY 时可显示分配判不兼容；主表面与其它分配不按旋转判。每帧翻页不兼容时不写硬件、把本次地址记成已扫、仍然报完成；模式切换照旧写硬件。记录读不到时不核对、照原路径写 |
| 翻页诊断 | `Parameters\FlipTrace` 非 0 时，每个翻页 DDI 调用（层 0）与第 3 版多平面翻页写通的每层叠加层各记一条环形记录，类别转变按源与层另记转变表；停设备时写 `disp flip counts` 行，再转储成 `disp.flip: trace dump` 日志。缺省关，关时一笔不写 |

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 能力与段门槛 | `DSP-PRES-IFLIP-CAP` | 报告两个能力位、为光圈段加 `DirectFlip` 标志、判段长是否达到 200 MB、核提交模式 | `driver/qai.c` 的 `RkgQaiDriverCaps`、`RkgQaiQuerySegment4`；`driver/dispout_calc.c` 的 `RkgDispCalcDirectFlipCaps`、`RkgDispCalcApertureSeg`、`RkgDispCalcSegFlags`、`RkgDispCalcDirectFlipSegOk`、`RkgDispCalcDirectFlipMode` |
| 可显示分配的段选择 | `DSP-PRES-IFLIP-SEG` | 按主表面、可显示候选、`F_NO_CPU_VISIBLE`、显示开关选首选段与读/写集合，决定报不报 `CpuVisible` | `driver/dispout_calc.c` 的 `RkgDispCalcAllocSegPlan`；`driver/alloc.c` 的 `RkgDxgkCreateAllocation` |
| 翻页核对与降级 | `DSP-PRES-IFLIP-CHK` | 读分配记录快照，分类为 dwm 主表面、可显示分配或其它，比较宽高、行距、格式与旋转；不兼容时降级 | `driver/dispout_flip.c` 的 `RkgDispFlipApply`、`RkgDispSetVidPnSourceAddress`；`driver/alloc.c` 的 `RkgAllocQueryFlip`；`driver/dispout_calc.c` 的 `RkgDispCalcFlipClass`、`RkgDispCalcDirectFlipAlloc`、`RkgDispCalcFlipDownReasonName`、`RkgDispCalcFlipDownKey` |
| 翻页诊断 | `DSP-PRES-IFLIP-TRC` | 任意 IRQL 记翻页环形（层 0 与叠加层）与按源、层分开的类别转变表，停设备时写计数行并转储 | `driver/dispout_flip.c` 的 `RkgDispFlipTraceRecord`、`RkgDispFlipTraceOverlays`、`RkgDispFlipTraceDump`；`driver/dispout_calc.c` 的 `RkgDispCalcFlipTraceFill`、`RkgDispCalcFlipTransRecord`、`RkgDispCalcFlipTransPrevName`、`RkgDispCalcFlipCountsLine`；`driver/ddi.c` 的 `RkgDiagLogCounters` |

## 边界

| 不负责什么 | 归谁 |
|---|---|
| 每帧翻页、扫描地址换算与垂直同步上报 | [翻页](../../scanout/flip/README.md)（`DSP-SCAN-FLIP`）、[垂直同步](../../scanout/vsync/README.md)（`DSP-SCAN-VSYNC`） |
| 主表面识别与放进光圈段 | [主表面](../primary/README.md)（`DSP-PRES-PRIM`）、[光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/README.md)（`KMD-MEM-SCAN`） |
| dwm 调用的 `CheckDirectFlipSupport` | [D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/README.md)（`D3D-LOAD-D111`） |
| 多平面叠加 | [多平面叠加](../../mpo/README.md)（`DSP-MPO`） |
| 系统怎样判定直接翻转与独立翻转支持、门槛的来源 | [翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/qai.c` | `RkgQaiDriverCaps` 报 `SupportDirectFlip` 与 `FlipCaps.FlipIndependent`；`RkgQaiQuerySegment4` 写光圈段的描述符与 `DirectFlip` 标志 |
| `driver/dispout_calc.c` | 能力位组合、段标志、段长门槛、提交模式、可显示分配的段选择、翻页分类与核对、降级原因名与计数键、诊断记录填充 |
| `driver/alloc.c` | `RkgDxgkCreateAllocation` 的段选择与 `CpuVisible` 填报；`RkgAllocQueryFlip` 在 DIRQL 下只读分配记录快照 |
| `driver/dispout_flip.c` | 每帧翻页与模式切换的核对、降级、写硬件；翻页诊断的记录与转储 |
| `driver/dispout.h` | 开关名 |
| `driver/dispout_diagout.h` | 翻页诊断：诊断条数 `RKG_DISP_FLIP_TRACE_N` 等、`RkgDispFlipTraceRecord`、`RkgDispFlipTraceDump` 的原型；只经 `driver/dispout.h` 包含 |
| `driver/dispout_calc.h` | `RKG_DISP_FLIP_ALLOC`、`RKG_DISP_DFLIP_MODE`、`RKG_DISP_FLIP_TRACE_ENTRY`、`RKG_DISP_FLIP_TRANS`、`RKG_DISP_DFLIP_CAPS`；门槛常量 |
| `driver/ddi.c` | 停设备时的 `disp present counts`、`disp flip counts` 与翻页诊断转储 |
| `test/hosttest_core.c` | H22 门槛与段选择、DSP-PRES-IFLIP 翻页核对、DSP-PRES-IFLIP 诊断记录、按层的转变与计数行 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
被依赖：[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）、[截屏与录屏](../../../d3d-umd/present/screen-capture/README.md)（`D3D-PRES-CAPT`）、[呈现与 DXGI](../../../d3d12/present/README.md)（`D12-PRES`）、[Miracast 无线投屏](../../miracast/README.md)（`DSP-MIRA`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）
<!-- docs-tree:deps:end -->

- 依赖：有可用的光圈段（段 1，见[光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/README.md)）；翻页路径按就绪位核对段号。
- 依赖：系统只在带 `DirectFlip` 标志的段合计不小于 200 MiB 时保留驱动报的 `SupportDirectFlip`，否则在适配器初始化时清掉。判定条件见[直接翻转与独立翻转的能力判定](../../../external/dxgkrnl/flip-vsync.md#直接翻转与独立翻转的能力判定)。
- 被依赖：dwm 只有在用户态 `CheckDirectFlipSupport` 返回 TRUE 之后才可能翻到应用的缓冲；拒绝依据见 [D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/README.md)。
- 被依赖：用户态驱动为带 `MISC_SHARED | MISC_DISPLAYABLE_SURFACE` 的共享资源分配打可显示类私有标志（缺省 0x21）；内核把可显示分配的段集合放进光圈段。

## 系统为什么拒绝共享分配带 Primary 位

共享建分配被系统回滚时，`pfnAllocateCb` 返回 `0x80070057`：内核日志显示驱动建好了分配，系统随即自己关闭并销毁它，驱动没有拒绝行。查明的拒绝规则有两条，各挡一种建法。

| 规则 | 条件 | 结果 |
|---|---|---|
| 第一条 | 用户态置 `D3DDDI_ALLOCATIONINFO2.Flags.Primary`，且分配带 Shareable 内部位，且设备是旧模式 | dxgmms2 的 triage 2799 只核 `Primary`（内部位 30）：旧模式设备置 `Primary`，非旧模式设备置 `ManagedPrimary`（内部位 31）。分配的 `Shareable` 位与位 30 同时置位即拒绝，位 31 与 `Shareable` 同时出现不拒绝。退役前板上实测带 `Primary` 的 seg2 档共享可显示分配（0x21 + `alloc2 Flags=0x1`）建得出，且缺省档下 dwm 固定应用缓冲成功，两件事都要求设备不是旧模式，因此本驱动的应用设备走的是位 31 那条 |
| 第二条 | 分配报 `CpuVisible`，且读/写段集合含非光圈段 | dxgmms2 以 triage 2634 拒绝，原文是 Shareable 与 CpuVisible 共用时段集合必须全为光圈段 |

只置 `Primary`、不报 `CpuVisible` 时系统接受。退役连续块后共享可显示缓冲放光圈段、报 `CpuVisible`，段集合 `0x1` 全为光圈段；dwm 的主表面不共享、没有 Shareable 位，不受第二条约束。带 `Primary` 放光圈段也被接受：按普通共享建的可显示候选就是这一种（私有标志 0、段 1、集合 0x1 全光圈、报 `CpuVisible`），它的 `Primary` 位不是可选的——dxgkrnl 对带 `SharedDisplayable` 的建分配要求 `SwapChainBackBuffer`、`NumAllocations` 非 0 与 `Flags.Primary` 三项齐备，缺 `Primary` 时建分配在那一层就被拒、到不了内核驱动（开发板实测换算格式不能扫描的两种格式正是这样失败的），依据见[可显示分配能力的系统处理](../../../external/dxgkrnl/displayable.md)。

- 用户态对格式能扫描的共享可显示缓冲打 `F_DISPLAYABLE | F_NO_CPU_VISIBLE`（0x21），内核把它放光圈段、不报 `CpuVisible`；分类是 `UmdPolicy.h` 的 `SharedAllocPlanFor`，没有开关。
- 带非间接 `pPrimaryDesc` 的资源都置 `Flags.Primary` 并填 `VidPnSourceId`（rosumd 的规则；dxgkrnl 对带 `SharedDisplayable` 的建分配也要求它）。
- 置 `Primary` 的原因是内核固定直接翻转缓冲时要求每个分配带“直接翻转主表面”内部位（分配内部标志 `0x2000`）。该内部位只在用户态置了 `Flags.Primary`、运行时建分配带 `CreateShared` 与 `SwapChainBackBuffer`、设备不是旧模式、适配器保留 `SupportDirectFlip` 四个条件都满足时置位。缺这一位时 dwm 的固定接口返回失败，同一帧退出直接翻转。
- 退役前的 `ScanSegMB`（预留段大小的注册表开关）已随扫描段退役删除，驱动不再读取。

## 段长为什么够 200 MiB 门槛

系统缺省的直接翻转门槛是 200 MB。段不小于门槛时系统保留驱动报的 `SupportDirectFlip`，低于门槛时在适配器初始化时清 0。`vop_mmu` 就绪后带 `DirectFlip` 的是光圈段，长 1 GiB，高于门槛；未就绪时光圈段簿记上限 256 MiB，同样不低于门槛。退役前从段尾扣 64 KiB 给硬件光标、预留失败退回 128 MiB 的口径已随扫描段退役删除。

退役前的读数与这条门槛一致：段 256 MiB 时 `d3d11probe -presentcaps` 的类型 19 为 1、类型 28 为 0，段 128 MiB 时类型 19 返回 0。

## 翻页何时真正进入直接翻转

- dwm 在呈现之前会查询用户态的 `CheckDirectFlipSupport`，用户态按交换链资源与 dwm 交换链资源是否同尺寸、同格式族、行距是否满足、是否带 `IMMEDIATE` 回答。回答 TRUE 只表示用户态认为兼容，实际是否进入直接翻转还取决于 dwm 内部决定与内核固定缓冲的核对。
- 内核固定直接翻转缓冲时要求每个分配带“直接翻转主表面”内部位（见上文）。缺这一位时固定失败，dwm 在同一帧退出直接翻转并仍然合成。
- 判断有没有真的进入直接翻转，看停设备的翻页诊断。"进入"有两种形态：
  - 层 0：转变表里出现 `layer 0 ...: dwm primary surface -> displayable allocation`，表示应用缓冲作为桌面层送到了翻页 DDI。
  - 叠加层：转变表里出现 `layer 1 ...: none -> displayable allocation`（或 `layer 2`），表示多平面叠加打开时，应用缓冲由叠加层的窗口扫出。这时层 0 仍然只有 dwm 主表面。
- 两种形态都没有、转变表只有层 0 的主表面，表示 dwm 仍在合成自己的主表面。
- 计数看停设备的 `disp flip counts` 行：`layer0_displayable` 或 `layer1_displayable`、`layer2_displayable` 随应用的帧增长。这一行只在 `FlipTrace` 开着时写，不依赖 Present 调用；dwm 的帧走第 3 版多平面翻页时没有 `disp present counts` 行。
- dwm 的场景条件与内部决定属于 dwm 的行为，结论与链接见 [程序与 dwm](../../../external/apps-dwm/README.md)。本模块只提供能力、段与核对。

## 限制

- 直接翻转需要可用的光圈段，且带 `DirectFlip` 标志的段合计不小于 200 MB。段小于门槛时系统清掉 `SupportDirectFlip`，直接翻转不生效；驱动收不到这次清除的通知。
- 每帧翻页只在提交模式与分配记录都兼容时写硬件。可显示分配带非 IDENTITY 路径旋转时判不兼容；主表面与其它分配不按旋转判。
- 分配记录读不到时不冻结桌面：这次翻页按原路径写硬件，分类记其它，每种原因第一次写一行日志。
- 每帧翻页不兼容时不拒绝、不报失败，只降级：不写任何寄存器，把本次地址记成已扫，仍然报完成。拒绝或不报完成会让系统每帧重发同一帧，dwm 一直等待。
- `FlipTrace` 缺省关。关时不分配记录、不写日志、不计叠加层的分类，也没有 `disp flip counts` 行；打开后停设备转储一次最多约 200 行。

## 本目录的文件

- [design.md](design.md)：四个微模块的工作原理、核对规则、降级语义与设计选择。
- [testing.md](testing.md)：主机单测、开发板测试、诊断采集与验证记录。
- [troubleshooting.md](troubleshooting.md)：dwm 判兼容后不进入直接翻转的现象、查法、未确认的原因与板上对照。
