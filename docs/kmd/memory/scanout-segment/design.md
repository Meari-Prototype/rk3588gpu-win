# 光圈段与 vop_mmu 映射的设计

硬件与系统约束见 [platform.md](platform.md)，对外字段与日志见 [reference.md](reference.md)。

## 概述

本模块是光圈段（第 1 段）的 `vop_mmu` 映射：规划光圈 IOVA 与页表对象、应答光圈页的 `MAP` / `UNMAP`、打开与关闭两组分页并处理故障中断，以及接管、停机交回与休眠恢复的生命周期次序。纯函数在 `driver/vopmmu_calc.c`，可在用户态编译进主机单测；表对象与寄存器入口在 `driver/vopmmu.c`。

可上屏的缓冲改走 VOP2 的 IOMMU 之后，光圈段（第 1 段）的段地址就是 IOVA，`vop_mmu` 是这段地址的页表。本模块两个微模块：IOVA 规划与页表对象（`KMD-MEM-SCAN-PLAN`）与打开关闭与故障中断（`KMD-MEM-SCAN-MMU`），见下两节。

## KMD-MEM-SCAN-PLAN IOVA 规划与页表对象

本微模块负责规划与表对象本身：纯函数在 `driver/vopmmu_calc.c`，页表页与哑页的分配、释放和填表在 `driver/vopmmu.c`。写 `vop_mmu` 的寄存器（打开与关闭分页、清 TLB、故障中断）在下一个微模块（`KMD-MEM-SCAN-MMU`）。

### 规划

- 光圈固定 1 GiB（`RKG_VOPMMU_APERTURE_SIZE`），段描述符的 `BaseAddress` 就报光圈基址 B，翻页与垂直同步上报都用系统给的含基址地址。
- 就绪后 `QUERYSEGMENT4` 只报光圈段一个：`Size` 与 `CommitLimit` 都是 1 GiB，标志字带 `DirectFlip`（加 `LocalBudgetGroup` 与待机、休眠保留位后为 `0x00080585`；光圈段不报在光圈段上无效的 `PopulatedFromSystemMemory`），`DRIVERCAPS.ApertureSegmentCommitLimit` 取同一个 1 GiB。
- B 取 `0x4000_0000`、`0x8000_0000`、`0xC000_0000` 中第一个与固件帧缓冲恒等窗口（按 4 MiB 目录项取整）不相交的。窗口不超过 48 MiB，最多占两个候选，总能定下一个；三个都被占到时不建表。
- 驱动自管的固定区间都在 `[0, 0x0400_0000)` 之内，与光圈不重叠：

| IOVA 区间 | 用途 |
|---|---|
| `0x0000_0000`～`0x003F_FFFF` | 保护区：目录项无效，MST 写 0 或很小的错误地址时立即报页错误 |
| `0x0040_0000`～`0x0040_FFFF` | 光标缓冲 16 页 |
| `0x0041_0000`～`0x0042_CFFF` | 两个口的 3D 表缓冲，各 13 页 |
| `0x0080_0000`～`0x00FF_FFFF` | 画面回读的取帧缓冲，8 MiB（最大输出 1920×1080×4 = 2025 页，尾部留给哨兵核对） |
| `0x0100_0000`～`0x03FF_FFFF` | 蓝屏缓冲，最多 48 MiB |
| `[B, B + 0x4000_0000)` | 光圈，VidMm 管理；建表时全部指向驱动哑页 |
| `[FwScanPa, FwScanPa + 行距 × 高)` | 固件帧缓冲的恒等映射（IOVA = 物理地址） |

- 恒等窗口的目录项范围按 4 MiB 取整：头一项是 `FwScanPa >> 22`，末一项是 `(末尾 − 1) >> 22`。`FwScanPa` 为 0、长度为 0、窗口越过 4 GiB（MST 是 32 位），或窗口与自管区重叠时都不建恒等窗口；最后一种情况接管要先把第一个口的桌面窗口关掉。
- 开发板实测的窗口与目录项：Windows 1080p `0xE76E0000` + `0x7E9000` 占 `0x39D`～`0x39F`（3 项），4K 开机 `0xE5D10000` + `0x1FA4000` 占 `0x397`～`0x39F`（9 项）；Armbian 打开分页时页错误地址 `0xE69D0800` 的 `dte_index: 0x39a`、`pte_index: 0x1d0` 与 `0xE69D0000` 的换算一致。
- 恢复分类逐组判：`STATUS` 的分页位为 0 时打开；分页已开且 `DTE_ADDR` 与本驱动目录地址按 `[31:4]` 一致时保持；否则换目录。不先关再开，因为分页已开时窗口可能正扫光圈里的 IOVA。
- 接管时的强制复位：两组 `DTE_ADDR` 都为 0 且 `STATUS` 的分页位与页错误位都为 0 时不发（固件交来的复位值），否则发。Windows 下固件交来 `STATUS` 为 `0x18`、`DTE_ADDR` 为 0；Armbian 下为 `0x19` 与 `0x30B`（分页开、页错误态未解除），后者要发。

### 页表对象

- 一张设备级页表：一张目录页（1024 项，一项管 4 MiB）加按需的页表页（各 1024 项）。两组 `DTE_ADDR` 写同一个目录地址。
- 建表时一次分配齐：目录页、光圈全部 256 张页表页、恒等窗口覆盖的页表页、一张驱动哑页。光圈全部表项先填成驱动哑页，恒等窗口按 IOVA = 物理地址填表项，其余目录项保持无效；映射路径上不再分配。
- 页表项为有效、可读、可写（撤下之后经哑页的访问仍要保持可用）；目录项只要有效位。编码复用视频 IOMMU 的第 2 版（`driver/rk_iommu_v2.h` 的 `RkgVidMmuEnt`），支持 40 位物理地址，目录页与页表页都不要求在 4 GiB 以下。
- 表页从表页缓存要（`RkgTablePageAlloc`：4 KiB、写合并、交出前已清零，见[GPU 页表与分页操作](../page-tables/design.md)）。写表只用 4 字节对齐的 32 位 volatile 访问，写完之后做一次 `dsb`（`GpuBarrier`），不做 DC 清理。
- 任何一张页分配失败：把已分配的页全部还回缓存、对象清空、写一行 'W'（目录项、已分配张数），调用者不打开分页。
- 拆表先清"已建好"，再等正在读页表页的读者全部离开，然后把页表页、哑页与目录页逐个还回缓存。建与拆都在 `PASSIVE`，持下一节的 `vop_mmu` 互斥体，与 MAP/UNMAP 的写表互斥。
- 读者计数：翻页的地址核对（`RkgVopMmuScanCheck`，可在 `DIRQL`）与渲染页表项的换算（`RkgVopMmuAperturePte`，在分页缓冲的生成与执行里、`PASSIVE`）不拿互斥体，它们读页表页之前调 `RkgVopMmuReadEnter` 把计数加一、读完调 `RkgVopMmuReadLeave` 减一。进入先加计数、再原子读"已建好"，没有表时把计数减回去并回 0，调用者不读页表页（核对回 `RKG_VOPMMU_SCAN_NOTREADY`、换算回 `RKG_VOPMMU_APTE_NOTREADY`）。写方"清已建好（全屏障）→ 读计数"、读方"加计数（全屏障）→ 读已建好"，两边都是全屏障的原子操作，至少一方看到对方的写：读者读到"已建好"为 1 时拆表必然看到它的计数而等待，拆表读到计数为 0 时之后进入的读者必然读到"已建好"为 0。两个函数在任何 `IRQL` 都可调，不取锁、不等待、不分配、不写日志。
- 等待有界：每 1 ms 看一次计数，上限 1000 ms（`RKG_VOPMMU_READER_POLL_MS`、`RKG_VOPMMU_READER_WAIT_MS`）。读者只是一段有界的内存读，不取锁、不等待、不分配，在 `DIRQL` 或 `DISPATCH` 运行时在数微秒内离开；`PASSIVE` 的读者可能被抢占，等待以调度时间片计。计数本来为 0 时不等待（建表失败一支调用拆表本体时"已建好"为 0，读者进不来）。等到上限仍有读者时不还页：还在读的读者读到的仍是映射着的内存，写一行 'E' 写明还有几个读者、留了几页，这些页不再被引用，泄漏到重启。拆表在持互斥体（KMUTEX、`PASSIVE`）时等待，读者从不取这把锁、也不等任何东西，不会互等；这把锁仍是叶子锁。

## KMD-MEM-SCAN-MAP 映射与撤下

带 `AccessedPhysically` 的分配（主表面、格式可扫描的可显示候选与扫描测试分配，见[分配上报表](../allocations/design.md#分配上报表)）在 GpuMmu 模型下由 VidMm 放进光圈段：分配驻留到光圈段时发 `MAP_APERTURE_SEGMENT`，撤下或销毁时发 `UNMAP_APERTURE_SEGMENT`（段 1）。不带这一位的分配换入时被 VidMm 改放隐式系统内存段，不占光圈、不发映射，翻页带回的段号与地址是 0 与 0（开发板实测，见[系统规则](../../../external/dxgkrnl/paging-segments.md)）。WDK 写的是主表面"显示时映射"，本系统映像的 GpuMmu 下没有发生这一种；改为给可上屏的分配报 `AccessedPhysically`，让它们在驻留期间一直映射。

- 时机（开发板实测）：MAP 在驻留时发，UNMAP 在销毁时发；没有显存压力时，应用逐出之后再驻留，中间不撤下映射。
- 容量：可上屏的分配驻留期间一直占着光圈。一个 1080p 输出的三块交换链缓冲约 24 MiB，4K 约 100 MiB；光圈 1 GiB，提交量到上限时由 VidMm 按常规分页逐出。光圈大小不改。

驱动在 `BuildPagingBuffer` 里当场写 VOP 的页表并清整表，不生成分页记录、不搬内容：`driver/paging.c` 经 `RKG_PG_HOOKS.Aperture` 调 `driver/dispout_core.c` 的 `RkgDispPagingAperture`，它按 DDI 字段填请求并写日志，写表在 `driver/vopmmu.c` 的 `RkgVopMmuApertureMap` / `RkgVopMmuApertureUnmap`，核对与逐页填表的纯函数是 `driver/vopmmu_calc.c` 的 `RkgVopMmuCalcApWrite`。

| 步 | MAP（驻留） | UNMAP（撤下） |
|---|---|---|
| 1 | 取段号、段内页偏移、页数、MDL、`MdlOffset`、`Flags.CacheCoherent` 与 `hAllocation` | 取段号、段内页偏移、页数、`DummyPage` 与 `hAllocation` |
| 2 | 核对段号为 1、页数非 0 且偏移加页数不超过光圈页数、MDL 非空且 `MdlOffset` 加页数不超过 MDL 页数 | 核对段号为 1、范围在光圈内、哑页非 0 且页对齐 |
| 3 | 逐页写表项 `RkgVidMmuEnt(PFN[MdlOffset + i] << 12, 有效+读+写)` | 逐页写 `RkgVidMmuEnt(DummyPage, 有效+读+写)` |
| 4 | `dsb` | `dsb` |
| 5 | 两组分页都开着且就绪为 1 时两组各写一笔命令 4（清整表）；否则记"待清"，打开分页的步骤表里有清 TLB | 同左 |
| 6 | 计数、写日志，回 `STATUS_SUCCESS` | 同左 |

- `hAllocation` 为空（主表面或 DMA 缓冲）仍然映射；`Flags.CacheCoherent` 只进日志，表项编码不分缓存属性。
- 写表只看页表在不在，不看就绪位。就绪位管扫描一侧：为 0 时翻页拒绝、段描述按未就绪取值。页表在而就绪为 0 的情形有两种：
  - 显示引擎复位（`DxgkDdiResetDisplayEngine`）期间：复位前关分页、清就绪，表保留；复位之后按同一张表打开分页、置就绪。VidMm 在这段时间里仍然发 MAP/UNMAP，驱动仍然写表项；分页关着，VOP2 不读表，打开分页的步骤表清 TLB。漏写的话，复位之后光圈里的页与 VidMm 的记录对不上：翻页的首末页核对拒绝新的主表面，渲染页表项换算到哑页或旧页。
  - 表被故意留下（关分页失败，或交回时窗口还在读光圈）：此后重新接管不建也不拆这张表，就绪保持 0。MAP/UNMAP 仍写进这张表，渲染页表项仍按这张表换算；不当场清整表（VOP2 的分页状态不明，不写它的寄存器），翻页仍被拒绝。
- 表未建（接管时跳过或失败）时拒绝、不改表。正常不会走到：表未建时分配不置 `AccessedPhysically`，VidMm 不把分配放进光圈（见[分配上报表](../allocations/design.md#分配上报表)）。
- 拒绝与失败都回 `STATUS_SUCCESS`：`DxgkDdiBuildPagingBuffer` 只在 DMA 缓冲不够时失败（"can fail only if it runs out of space in the paging buffer"），只接受 `SUCCESS` 与 `INSUFFICIENT_DMA_BUFFER`，别的失败码系统按致命错误处理 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_buildpagingbuffer.md]`。回 `SUCCESS` 之后 VidMm 认为这一段已经映射或撤下，而表项没有变，两边的记录不一致；拒绝因此按错误记 'E'：越界、段号不对、MDL 越界、哑页无效、表未建各写对象、字段与取值，同一原因只写第一次，之后只计数。
- 表项写在写合并页上，32 位对齐单笔写。IOMMU 并发读表时读到旧值或新值，旧值只会是驱动哑页或上一块已换下的页。
- 计数器有 MAP 与 UNMAP 的次数与页数、写表之后的清整表次数与"待清"标志，供 0xE03 与 `gpudiag` 读取。

### 关窗锁存先于撤下映射与 UNMAP 在扫核对

当 VOP2 的 Cluster 窗口以 AFBC 模式扫描光圈缓冲时，若窗口尚未关闭且 `CFG_DONE` 尚未在帧起点自清，VidMm 即执行 `UNMAP_APERTURE_SEGMENT` 将表项改指可写的 `DummyPage`，AFBC 解码器会从 `DummyPage` 读取超块头并将非零偏移加在 `AFBCD_HDR_PTR` 上，生成落在光圈之外的越界读地址并触发 `vop_mmu` 页错误（开发板实测：端口 1 的 CLUSTER1 扫描 `0x41030000` 时收到 `SetVidPnSourceVisibility(FALSE)` 未等 `CFG_DONE` 自清即返回，5 ms 后 `UNMAP_APERTURE_SEGMENT` 将 2072 页改指 `DummyPage`，同帧内触发组 0 读页错误 `0xa5756140`，`STATUS` 为 `0x0000020b`、`page_fault_bus_id` 为 8 `[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:1047]`，TRM 与 Linux 驱动未给出该内部主设备编号到窗口 AXI 读通道号的对应表 `[推断]`）。因此：

1. `SetVidPnSourceVisibility(FALSE)`（`driver/dispout_vidpn.c` 的 `RkgDispVisibilityApply`，纯函数 `RkgDispCalcVisCloseAction`）在出帧的视频端口上清除桌面窗口使能位并提交 `CFG_DONE` 后，必须轮询等待 `CFG_DONE` 自清再返回系统。
2. 多平面叠加接口收到全部平面关闭提交时（系统关平面，以及第 1 版、第 3 版关掉全部平面的呈现），每个口按以下次序判定桌面窗口（纯函数 `RkgDispCalcMpoAllOffDesk`，完整说明见[多平面翻页 › 全部平面关闭的规则](../../../display/mpo/plane-flip/design.md#全部平面关闭的规则)）：
   1. 桌面窗口没有开着：只关开着的叠加窗口。
   2. 显示 IOMMU 就绪、口在出帧，且桌面窗口的扫描地址在光圈之内（开发板上是 `[0x40000000, 0x80000000)`）：同一笔提交清除桌面窗口与叠加窗口的使能位并发本口 `CFG_DONE`，在 `PASSIVE_LEVEL` 且视频端口出帧时等待 `CFG_DONE` 自清后再返回、报这次呈现完成。理由同第 1 条：上报完成之后，VidMm 就可以撤下这块缓冲。
   3. 其余情况（扫描地址经恒等窗口，是固件画面或退役前扫描段留下的旧地址；IOMMU 没有就绪；口没有就绪）：桌面层保持开启、继续扫描上一帧，只关叠加窗口。这些地址不会因报完成而被撤下，保持开启可以避免整帧变成背景色。
3. 整卡复位：`DxgkDdiResetFromTimeout` 返回时 GPU 不得再读写任何内存，原文为 "guarantees that the GPU is not writing or reading any memory by the time that DxgkDdiResetFromTimeout returns" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resetfromtimeout.md]`；系统在它返回之后、调用 `DxgkDdiRestartFromTimeout` 之前清理资源，光圈段里的分配以 `UNMAP_APERTURE_SEGMENT` 撤下 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:25-29]`。因此 `RkgDxgkResetFromTimeout`（`driver/ddi_tdr.c`）调的显示一段（收在 `driver/dispout_core.c` 的 `RkgDispTdrReset`）持 `Disp->Lock`，按以下次序做：清硬件翻转队列（`RkgDispHwfqFlush`）→ 关叠加窗口（`RkgDispMpoPlanesReset`）→ 等出帧的口上未锁存的提交 → 关扫描光圈的窗口（`RkgDispTdrScanStop`，`driver/dispout_core.c`，纯函数 `RkgDispCalcTdrScanClose` 在 `driver/dispout_calc.c`）。持锁与次序的理由见[TDR 复位与重启 › 流程](../../recovery/tdr/design.md#流程)。`RkgDispTdrScanStop` 做的事：
   1. 读窗口之前，在出帧的视频端口上等 `CFG_DONE` 里未锁存的提交自清：本口 `CFG_DONE` 自清之前读回的是生效的旧值，清队列之前已回放、未锁存的一笔或关叠加窗口那一笔要先生效，读回的才是返回时的状态。
   2. 读取 VOP2 的 8 个图层窗口：使能位、按 `OVL_PORT_SEL` 归属的视频端口、该端口是否出帧，以及扫描地址（`YRGB_MST`；Esmart 半平面 YUV 的 `CBR_MST`；Cluster 开着 AFBC 时的 `AFBCD_HDR_PTR`）。
   3. 窗口开着、显示 IOMMU 就绪且任一扫描地址在光圈之内的，清除使能位；各窗口所属视频端口的 `CFG_DONE` 与关窗的使能笔在同一次中断同步里写出。判定与平面全关的桌面窗口相同（`RkgDispCalcMpoAllOffDesk`）：经恒等窗口的固件画面、驱动自管区里的光标与蓝屏缓冲不关，系统不会撤下这些地址。
   4. 在出帧的视频端口上轮询 `CFG_DONE` 自清（预算 100 ms、5 ms 一步，与可见性关闭一路相同）。不出帧的端口不取数，只写进影子寄存器、不等。等不到时写一行 `W`，`DxgkDdiResetFromTimeout` 仍然返回 `STATUS_SUCCESS`（返回失败即蓝屏）。
   5. 关了桌面窗口的口清掉层 0 的几何记录。越过显示 IOMMU 就绪的核对之后，三个目标（两个 HDMI 口与目标 2）都置整卡复位关窗标记（`RKG_DISP.Reset.TdrDeskHold`，按目标号每个目标一份），不只是这一次关了窗口的目标：关着的窗口与留着扫描固件画面的窗口，翻页记下的主表面同样是复位前的地址。复位之后的窗口由第一笔翻页按可见状态重开：这个目标第一笔写本目标窗口的翻页在写新地址的同一笔 `CFG_DONE` 里按源的可见状态写使能位并清标记；在那之前可见性打开不写使能位，按记录写窗口的路径（休眠恢复的重放、口电源开的扫描一步、第二个口绑定、目标 2 提交时点亮 VP0）不在旧地址上开窗。理由：WDK 写明复位时系统逐出全部分配、复位之后重画桌面，没有写复位之后会再调 `SetVidPnSourceVisibility(TRUE)`；窗口地址寄存器里是撤了映射的旧地址，只写使能位就是在旧地址上扫描。规则、各开窗路径与依据见[翻页 › 整卡复位之后桌面窗口的重开](../../../display/scanout/flip/design.md#整卡复位之后桌面窗口的重开)。开发板实测：`ResetFromTimeout` 返回之后系统先调用 `SetVidPnSourceVisibility(FALSE)` 与提交模式，第一笔翻页写整张窗口表之后再调用 `SetVidPnSourceVisibility(TRUE)`（读数为 `visibility: source 0 -> visible 1`，随后 `source 0 port 1 window 1: desktop window opened`）；这是一次实测的次序，不是文档保证。
   6. 不放在 `DxgkDdiRestartFromTimeout` 里做：撤映射发生在两次调用之间。
   7. 没有显示上下文、VOP2 没有映射或 IOMMU 没有就绪时一笔不写；Cluster 电源域关着时只置复位关窗标记，不读写窗口块。
   8. 调用方持 `Disp->Lock`：驱动自己的线程与工作项（热插拔线程的链路重建、10 秒重写回、推迟的点亮等）持这把锁才写窗口块或开关 Cluster 域，持有方清单见[TDR 复位与重启 › 显示一段持 `Disp->Lock`](../../recovery/tdr/design.md#显示一段持-disp-lock)。本 DDI 与其它驱动函数互斥，例外是运行时电源管理的 `DxgkDdiSetPowerComponentFState` 与 `DxgkDdiPowerRuntimeControlRequest`，此外只有中断与 DPC 仍会进入 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:21-23]`，写组经中断同步与 ISR 串行。这两个例外不会在复位期间关掉 Cluster 域：
      1. `DxgkDdiSetPowerComponentFState` 对显示组件只记下目标 F 状态并排一个工作项（`driver/rtpm_hub.c` 的 `RkgDxgkSetPowerComponentFState` 经登记表交 `driver/dispout_pwr.c` 的 `RkgDispPwrFState`）。工作项持 `Disp->Lock` 执行 `RkgDispPwrSwitch`：F1 一支只读回 `SYS_PD_CTRL` 与 `SYS_STATUS0` 并记录，不写寄存器；F0 一支只给各域上电。
      2. `DxgkDdiPowerRuntimeControlRequest` 只记电源管理的控制状态，并取或放显示组件的活跃引用（`RkgDispPwrControl`），不写寄存器。
      3. Cluster 域只在关停最后一个出帧的口时、于关窗之后写待机之前关掉（`RkgDispPwrPdOffBeforeStandby`，由 `driver/dispout_mode.c` 的关停步骤调用），不在 F 状态切换里关。复位开始时 Cluster 域已经关着的，本入口按第 7 条不读写窗口块。
4. `UNMAP_APERTURE_SEGMENT` 成功时 `RkgDispPagingAperture` 调用同一文件里的 `RkgDispUnmapScanCheck`（`driver/dispout_core.c`，纯函数 `RkgVopMmuCalcUnmapScanHit` 在 `driver/vopmmu_calc.c`），读取出帧视频端口下各使能窗口的生效 `WIN_EN`、`YRGB_MST` 与 Esmart 半平面 YUV 的 `CBR_MST`；窗口归属的视频端口按 `OVL_PORT_SEL` 里该窗口的归属字段（窗口表的字段序号 0～7，`RkgDispCalcLayerWinOwner`）取；当 `[Iova, Iova + Pages * 4096)` 与任一使能窗口扫描起点相交时，输出一行 `W` 级日志 `pg unmap_aperture #<n> overlaps active scanout on window …`（含窗口名、使能位、控制寄存器原值、窗口 MST、撤下区间与分配句柄），不改变分页 DDI 的返回值。Cluster 窗口电源域关着或正在关开（`PwrPdOff` 为 1）时与显示引擎复位进行中（`ResetHold` 非 0，AXI 复位关掉全部窗口域、第 8 步才重新打开）时整次跳过、一个窗口块寄存器都不读：读关着的 Cluster 块会使整机停止响应；这两种时候口都已关停或正被复位停下，跳过只少一行诊断。

### 渲染页表的页表项对光圈页的换算

带 `AccessedPhysically` 的分配驻留在光圈段时，VidMm 给渲染引擎写 GPU 页表项（`DXGK_PTE`）用的段号是 1。渲染引擎经自己的页表按物理地址访问系统内存，要的是这一页的物理地址，不是光圈里的 IOVA；WDK 没有写明这种页表项的 `PageAddress` 是段内页号还是光圈地址 [SDK: shared/d3dukmdt.h]，驱动两种都按光圈页表换算：

1. `RkgVopMmuCalcApPteIova`（`driver/vopmmu.h`）把 `PageAddress` 换成光圈 IOVA：值落在 `[B, B + 0x4000_0000)` 内按光圈地址用；小于光圈长度的按段内页号加 B。段内页号小于光圈页数（`0x40000`），两种口径在各自合法的范围内不重叠。
2. `RkgVopMmuAperturePte`（`driver/vopmmu.c`）读这一页的光圈页表项，`RkgVopMmuCalcApPteEnt` 核对它有效、且不指向驱动哑页或 VidMm 的哑页，解出的物理地址交给分页代码。
3. `driver/paging.c` 的 `RkgPgPtePa`：段 1 的页表项一律经 `RKG_PG_HOOKS.AperturePa`（`driver/vopmmu.c` 的 `RkgVopMmuAperturePa`，包第 2 步与三条原因串）走上面两步，只看页表在不在、不看就绪位（显示引擎复位期间就绪为 0 而表还在，表项是这一页当前的映射）。该页没有映射（表项无效或指向哑页）、页地址不在光圈里、表未建时拒绝，这条页表项写成无效项并记一行原因（前 8 次 'E'，之后 'D'）。段 1 的页地址不按物理页号左移：那样得到的是光圈内的偏移，当成物理地址会让 GPU 读写低端的任意物理内存。段 0（分页缓冲段）的换算不变。

- 查表只在分页缓冲的生成与执行（都在 PASSIVE）里做；不拿 `vop_mmu` 互斥体、不分配、不写日志。读表项是单笔 32 位对齐读，与翻页的首末页核对同一口径：MAP/UNMAP 正在改这一项时读到的旧值是哑页、按"没有映射"拒绝，新值是映射好的页。
- VidMm 先发 MAP（驻留）再更新渲染页表，驻留后的页表项总能查到映射；逐出时先更新页表项（无效）再发 UNMAP。

## KMD-MEM-SCAN-MMU 打开与关闭分页、故障中断

`vop_mmu` 与视频单元用的是同一个 IP 的第 2 版：组内偏移、状态位、命令码与判定都相同。这里复用[瑞芯微 IOMMU 第 2 版](../../../video/iommu/rk-iommu/design.md)的三张步骤表与执行器，只加一份 Bank（两组在窗口内 `+0x000` 与 `+0x100`，寄存器组 `RKG_VID_SP_VOP_MMU`）与访问窗口的 MMIO 回调。视频各单元的 Bank 与表项逐项不变。

显示侧与视频的三处差别：

| 项 | 视频 | 显示（VOP 的 Bank） |
|---|---|---|
| 打开分页第 7 步 `AUTO_GATING` | 写 bit31 后读回核对 | 只写不核（Bank 的 `GateNoCheck` = 1）：写值仍是读到的值置 bit31、bit1:0 保持，读回不参与判定。开发板实测 Windows 下固件交来时读回 `0x00000003`、Armbian 下 `0x80000003` |
| 强制复位 | 按单元的 Bank 固定（用到它的两个单元都只有 1 组） | 由调用者给：接管时按 `RkgVopMmuCalcForceReset` 的读回决定，恢复时按逐组的恢复分类。2 组且强制复位的组合在本项目里第一次出现，复位按组插在该组自己的打开步骤之前：组 0 复位、打开，再组 1 |
| 打开分页第 8 步轮询超时 | 判失败 | 把两组的 `AUTO_GATING` bit1（`mmu_cfg_mode`）置 1 后重试一趟（不再强制复位）。bit1 为 0 时配置要等某个 VP 的帧起点才生效，轮询可能一直等不到；两组的 bit1 本来就是 1 时不重试、原样返回失败 |

次序与前提：

1. 打开：先组 0 后组 1；打开表把两组 `INT_MASK` 写 0，认领标志置起之后才由生命周期路径写 3。
2. 关闭：先组 1 后组 0；调用者在此之前已把两组 `INT_MASK` 写 0，并经中断同步清了认领标志。
3. 换目录：进入时分页已开，停顿 → 写目录 → 清整表 → 退出停顿。
4. 清除 TLB：两组各一笔命令 4，写入即完成、不轮询；MAP/UNMAP 的路径也用它。
5. 打开、关闭与换目录在 `PASSIVE`，每一笔写之前写一行 `D` 并落盘（同视频上电链）。窗口没映射时不访问寄存器，写一行 `W` 说明原因（同一原因只写第一次）。

### 故障中断与风暴保护

`vop_mmu` 与 VOP2 共用 SPI 156，显示 ISR 按寄存器状态认领：只在窗口已映射且认领标志为真时读两组寄存器（标志为假时 `INT_MASK` 一定是 0，电平线不会无人认领）。逐组读 `INT_STATUS`，有位时读 `PAGE_FAULT_ADDR` 与 `STATUS`，按视频的故障解码分出页错误、总线错误与读/写访问。

- 页错误：先把出错的 IOVA 排空（见下一段），再写命令 4（清整表）与命令 5（页错误已处理），最后按读到的 `INT_STATUS` 写 `INT_CLEAR`。阈值以内每次都这么做，画面继续。视频在页错误时只屏蔽、不发命令 5（由复位路径重新打开）；显示没有作业超时复位，不发命令就停在故障态、画面停住。
- 总线错误：只计数，同样写 `INT_CLEAR`。
- 风暴：一帧内同一组超过 256 次页错误（常量 `RKG_VOPMMU_STORM_LIMIT`）时，ISR 把两组 `INT_MASK` 写 0。之后的每个垂直同步里 `STATUS` 的页错误位仍为 1 的组先发一次"页错误已处理"，再把两组屏蔽写回 3。计数在每个垂直同步的帧起点清零（三个 VP 的帧起点各调一次）。屏蔽期间 MMU 停在页错误状态，那一帧扫该地址的图层不完整。
- 运行期排空：只处理**所有已映射区间之外**的出错地址（`RkgVopMmuCalcInterval` 判 `RKG_VOPMMU_IV_OTHER`，即目录项无效、地址在光圈、驱动自管区与固件恒等窗口之外）：把这一处 4 MiB 目录项写成建表时预分配的哑页表（1024 项全指驱动哑页），再清整表、发命令 5。这样组不会带着同一笔未映射的读在页错误态跑上几分钟。光圈、自管区与恒等窗口的地址一个字都不写：那几处的表项由 MAP/UNMAP 与自管区建表负责，它们持 `vop_mmu` 互斥体，而 ISR 不持锁——按区间判定把两类写者分开，同一个目录项不会有两个写者。
- DPC 记日志：每组第一次写全（组号、IOVA、读或写、次数、落在哪个区间——光圈、驱动自管区、恒等窗口或哪个都不是、这一次由 ISR 把该 IOVA 的目录项指到哑页表的次数），之后只计数；风暴与恢复各写一行。区间按建表时的规划判，恒等窗口按 4 MiB 目录项范围算。

### 排空：把出错的 IOVA 指到哑页再发命令 5

组停在页错误态时，命令 5 之后硬件重放同一笔读又出错：出错的 IOVA 没有映射，关窗与撤映射都撤不回已经发出的访问，`STATUS` 的 bit4（`replay_buffer_empty`）因此一直是 0。以前唯一的出路是强制复位：组带着未完成的读跨过 GPU 的断电与上电，固件的下一次启动就起不来（见[固件启动超时且无故障位的前提](../../firmware/mcu-boot/troubleshooting.md#固件启动超时且无故障位的前提)）。现在的做法是排空：

| 出错地址落在 | 写哪一项 | 写什么 |
|---|---|---|
| 这一块 4 MiB 的目录项无效 | 目录项（`RKG_VOPMMU_DRAIN_DIR`） | 哑页表的目录项值（建表时算好），整块读到驱动哑页 |
| 目录项有效、这一页的页表项无效 | 页表项（`RKG_VOPMMU_DRAIN_PTE`） | 驱动哑页的页表项值 |
| 两项都有效 | 不写（只清整表再发命令 5） | — |

- 次序固定：写表项 → 命令 4（清整表）→ 命令 5 → 轮询 `STATUS` 的 bit1 为 0 且 bit4 为 1。命令 5 一定在写表之后：硬件重放的那笔读要读到新表项。驱动侧的写表回调在返回之前做一次 `dsb`，排空的循环里不再另插栅栏。
- 轮数上限 `RKG_VOPMMU_DRAIN_ROUNDS` = 16，每轮 100 次轮询、每次间隔 10 µs（一轮最多 1 ms）。**出错地址变了才做下一轮**：地址没变说明写的表项不是这一笔读要的，再做一轮也只等到同一个地址，直接收工。
- 哑页表在建表时分配（`driver/vopmmu.c` 的 `RkgVopMmuTableBuildBody`，与驱动哑页、目录页同一份表页缓存），交回与 ISR 的排空路径都不分配内存：ISR 在 `DIRQL` 上不能分配。
- 两个调用点：停机交回（`RkgVopMmuStopCb`，两组里页错误位为 1 的组各排一次，之后照常停顿与关分页）与运行期（ISR，只处理目录项无效的那一类）。停机交回时排空成功就不再做强制复位；排空不成时照旧强制复位，`W` 行带上排空的最后读数（轮数、表项笔数、最后的 `STATUS` 与 IOVA）。
- 排空的结局有三种：页错误位为 0 且重放缓冲为空（收工，`I` 行 `drained`）；页错误位已为 0 而重放缓冲仍不为空（`ReplayPending`，这一组已不带页错误，随后按"分页已开、无页错误"的常规路径关分页、不强制复位，`W` 行写 `page fault cleared but the replay buffer is still not empty`）；仍在页错误态（同一地址不再变，或做满 16 轮，`W` 行写 `still in the page fault state`，随后才谈强制复位）。
- 停机交回的路径在 `PASSIVE` 且持 `vop_mmu` 互斥体，写成 `D` 系列的"I"行；ISR 的写只有计数（进 DPC 的故障行），不在 `DIRQL` 写日志。


IRQL 与锁：打开、关闭与换目录在 `PASSIVE`，生命周期路径另持 `Disp->Lock`；MAP/UNMAP 与建表、打开关闭分页、换目录持同一把 `vop_mmu` 互斥体（`RKG_LOCK`，KMUTEX，第一次进入时初始化），ISR、垂直同步、DPC 与翻页的地址核对不拿这把锁；翻页核对在 `DIRQL`、渲染页表项的换算在 `PASSIVE` 只做读者计数的两次原子加减（`RkgVopMmuReadEnter` / `RkgVopMmuReadLeave`）与读表项。ISR 与垂直同步在 `DIRQL`，不拿锁、不写日志、不分配，只用 `READ_REGISTER_ULONG` / `WRITE_REGISTER_ULONG` 与忙等；DPC 在 `DISPATCH`，只读 ISR 记下的状态与写日志。

## KMD-MEM-SCAN-LIFE 生命周期：接管、停机交回与休眠恢复

三条路径的次序由纯函数给出，驱动按它逐条执行（`driver/vopmmu_calc.c`，驱动入口在 `driver/vopmmu.c`、`driver/dispout_core.c`、`driver/dispout_resume.c`）。三条不变量：

- 表先于打开分页：分页打开的那一刻 VOP2 读到的每个地址都要在表里（恒等窗口或自管区的表项）。
- 恒等不了时关第一个口桌面窗口排在打开分页之前：窗口关着不读任何缓冲，画面是背景色。
- 认领标志先于两组 `INT_MASK` 写 3：标志置起之前 ISR 不读写寄存器，而打开分页的表已把两组 `INT_MASK` 写成 0；交回时相反，先写 0、经中断同步清标志，再关分页。

### 接管（`RkgDispStart`，PASSIVE）

次序是 `RkgVopMmuCalcTakeoverOrder` 的输出：

| 步 | 动作 |
|---|---|
| 1 | 读 `FwScanPa`、第一个口快照与两组寄存器（只读；这一遍的读数决定发不发强制复位） |
| 2 | 建表：目录页、光圈 256 张页表页、恒等窗口、驱动哑页 |
| 3 | 恒等不了（快照几何取不到、窗口与自管区重叠、越过 4 GiB）时关第一个口桌面窗口：第一个口在出帧时等提交自清，关不上就不打开分页；不出帧（`RkgDispPort0NotScanning`）时只写影子寄存器、不等 |
| 4 | 按 `RkgVopMmuCalcForceReset` 的结论决定发不发强制复位，打开两组分页（先组 0 后组 1） |
| 5 | 置认领标志 |
| 6 | 两组 `INT_MASK` 写 3 |
| 7 | 置就绪 |
| 8 | 桌面换 CLUSTER2（MST 仍写 `FwScanPa`，恒等）；没有恒等窗口时跳过，窗口由第一笔翻页按主表面重新打开 |
| 9 | 叠光标图层（槽 IOVA） |

- 固件窗口的长度取第一个口快照的 `esmart2` 几何（行距 × 高），快照取不到时取回执的几何；都取不到就不建恒等窗口，走第 3 步。
- 打开分页时 VOP2 可能还开着的窗口：按本板实测，接管快照只读到了 ESMART2（第一个口桌面，扫描固件帧缓冲）与 ESMART3（光标，六项全 0）；ESMART0/1、CLUSTER 与 DP 的 VP0 在接管时没有读取，第二个口在开发板上没有点亮。因此恒等窗口只覆盖 ESMART2，恒等不了时只关它；其余窗口按"固件只点亮 POST 设备的第一个口"处理。
- 光标缓冲与两口 3D 表缓冲不在这里分配：光标缓冲由第 9 步的 `RkgDispCursorStart` 取 16 页并映射（失败只降级为软件光标，就绪保持 1），3D 表缓冲由 `RkgDispCtmCreate` 早先分配、在各自第一次装表时映射。
- 任何一步失败：已打开的组按关闭表倒序关掉（执行器内做），表与已取的页全部还掉，就绪为 0，写 'E' 说明停在哪一步；分页关着时 VOP2 按物理地址读，画面仍是固件画面。回退关闭也失败（执行器回 `BROKEN`）时不还表：那一组可能还按它读，表与缓冲按泄漏保留（`RkgVopMmuKeepTable` 置起，此后同一设备不再建表直到重启）。此后接管建表得到 `RKG_VOPMMU_BUILD_REFUSED`：既不建也不拆，就绪清 0；表被拒绝或泄漏之后光圈不可用，必须重启设备，重启前不重新启用显示路径。
- 就绪只在"显示变体 + `GpuDisplay` = 1 + 接管成功"时置起；第 8、9 步与后续的 MAP/UNMAP、光标、3D 表、蓝屏都按它就绪与否选 IOVA 或物理地址。

### 停机交回（`RkgDispDestroy` 的 `RkgDispStop` 之后，PASSIVE）

1. 现有各步把两个口的 MST 写回 `FwScanPa` 并读回确认、两个口的 3D 表关掉（`RkgDispColorStop`）、光标图层解绑、叠加窗口关、第二个口关输出或从未点亮。
2. 核对（`RkgVopMmuCalcHandbackCheck`）：VOP2 的 8 个图层窗口（桌面、光标、叠加与 DP 目标的 CLUSTER0）逐个读使能位与 MST，只跳过"已确认不再取数"的窗口：第二个口的 VP1 按交回路径 `RkgDispPort1StandbySettle` 的结论，不确认就仍然要核；DP 的 VP0 按视频流已关且控制器已下电判；VP2 不跳过。其余还开着的窗口的 MST 起点都要落在恒等窗口里（不比整面长度：第二个口的窗口长度没有可靠来源）。整组写回会把快照里的使能位重新写进寄存器；只信前面的关窗步骤不够。第二个口的桌面在保留它的交回路径里已由 `RkgDispPostStopAndRelease` 换到固件地址。
3. 不通过：不关分页、置 `Dev->Leaked`、页表与缓冲都不放，写 'W' 说明是哪个窗口（图层窗口号，含它所处的口）、读回的地址与恒等窗口范围，并把就绪清 0；计数进停止设备的汇总行（`vop_mmu paging`）。
4. 两组 `INT_MASK` 写 0，经中断同步（`RkgDxgkSynchronize`）清认领标志。
5. 按 `RkgVopMmuCalcStopPlan` 与 `RkgVopMmuStop`（`driver/vopmmu_calc.c`、`driver/vopmmu.c`）关闭两组分页，顺序为先组 1 后组 0：
   - 两组 `STATUS` 的分页位与页错误位都已为 0（例如 `0x18`）时，不发送任何命令。
   - `STATUS` 的页错误位为 1 的组先排空（`RkgVopMmuDrainGroup`：把出错的 IOVA 指到哑页、清整表、发命令 5，最多 16 轮，出错地址变了才做下一轮，见[排空](#排空把出错的-iova-指到哑页再发命令-5)）。排空之后页错误位为 0 的组按常规路径关分页，不再强制复位。
   - 分页已开且无页错误的组（例如 `0x19`）执行进入停顿、关闭分页、清 `INT_MASK` 与 `DTE_ADDR`、退出停顿 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:922-936]`。
   - 排空之后仍在页错误态的组（肇事 IOVA 的表项写了还是同一笔读再出错，或者一轮之后地址不变、或者做满 16 轮）先按主线 `rk_iommu_enable_stall` 发送命令 5 再尝试进入停顿与关闭分页 `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:421-445]`；硬件忽略进入停顿命令而超时后，因第 2 步核对已确认全部使能窗口都在扫描恒等窗口，对该组执行 `rk_iommu_force_reset`（写 `DTE_ADDR` 为 `0xCAFEB000` 并轮询读回、发命令 6 强制复位、长轮询 `DTE_ADDR` 归 0、写 `INT_MASK` 为 0 并核对 `STATUS` 的分页位与页错误位归 0）`[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:510-544][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/iommu/rockchip-iommu.c:585-633]`，并输出一行 `W` 说明该组由强制复位清除残留故障，行里带排空的最后读数（轮数、表项笔数、最后的 `STATUS` 与 IOVA）。强制复位只在排空之后做；只有强制复位本身仍超时失败时，才置 `Dev->Leaked` 并保留表与缓冲。
6. 就绪清 0；撤蓝屏缓冲的锁存（`BsActive`、`BsVa`）并把缓冲改指哑页、还页；拆表（页表页、目录页、驱动哑页）。光标缓冲已由 `RkgDispStop` 的光标一步改指哑页并释放，3D 表缓冲随显示上下文的销毁释放。

### 交回记录的持久化：跨驱动映像重载

第 5 步的交回记录（强制复位掩码、两组最后的 `STATUS`、出错 IOVA 与组号）不只留在文件级静态里：PnP 重启 GPU 设备会让驱动映像重载（内核日志里能看到重新装载与 `DxgkInitialize` 的行），静态随之清零，固件启动失败时那一行就查不到上一次交还的现场。因此交回收尾（`RkgVopMmuStop` 之后）把它写进该设备硬件键下的一个易失子键：

| 项 | 值 |
|---|---|
| 键 | 设备硬件键（`IoOpenDeviceRegistryKey` 取 `PLUGPLAY_REGKEY_DEVICE`）下的子键 `RkgVopMmuHandback`，建键时带 `REG_OPTION_VOLATILE` |
| 值 | `Last`，`REG_BINARY`，64 字节（版本 2；升级之前写的版本 1 的 40 字节照样读回） |
| 内容 | 按代码次序（`RkgVopMmuCalcHandbackPack`，逐字节小端）：+0 标识 `0x5642484B`、+4 版本 2、+8 长度 64、+12 `Have`、+16 强制复位掩码、+20 组 0 的 `STATUS`、+24 组 1 的 `STATUS`、+28 出错组号、+32 出错 IOVA 的低 32 位、+36 高 32 位；版本 2 接着 +40 起是交回之前 GPU 电源域断电那一刻的读数（`Have`、`Mapped`、两组 `STATUS`、两组出错 IOVA）；与结构体的对齐和填充无关（`RkgVopMmuCalcHandbackPack`/`Unpack`） |

- 每次交还覆盖，不累积；写失败只写一行 'W'（含子键、值名、字节数与状态码，同一原因只写第一次），不影响交回本身。
- 固件启动失败时先读回这份（`RkgVopMmuHandbackLoad`），读不到才用这份映像里记的那份（`RkgVopMmuCalcHandbackPick` 的取舍顺序），两份都取不到时那一行写"没有交回记录"。读回失败同样每种原因只写一行 'W'（子键与值名，以及标识、版本、长度、类型、字节数与状态码里读得到的那几项）；子键不存在按"本次开机还没有交还过"处理、不写日志，打不开的其它原因（例如拒绝访问）要写。
- 标为易失是为了整机重启之后不留：它要跨的是映像重载，不是重启。读写都在 PASSIVE，交写在停机交回的收尾、读在固件启动失败那一处。
- 断电那一刻的读数（版本 2）：停机先断 GPU 电源域、后做显示交回，交回那一刻的读数分不出"断电时有没有组带着页错误"。`GpuPowerSeqOff` 在断电写之前调 `RkgVopMmuNoteGpuPower(0)` 读两组 `STATUS` 与在页错误态的组的 `PAGE_FAULT_ADDR`，`GpuPowerSeqOn` 的 P4 之后调 `RkgVopMmuNoteGpuPower(1)`；交回时 GPU 仍在断电里才把断电读数带进记录。只读，只在接管探测读过两组之后读（之前 VOP2 可能没被固件上电）。

### 受控页错误注入开关 `Parameters\VopMmuFaultTest`

服务键 `Parameters\VopMmuFaultTest`（`REG_DWORD`，缺省 0）用于在开发板上复现单组未映射只读页错误并验证停机交回恢复（`driver/dispout_core.c` 的 `RkgDispFaultTestTry`，纯函数 `RkgDispCalcVopMmuFaultTestPlan` 在 `driver/dispout_calc.c`）。开关在显示上下文建立时读一次，此后每次尝试注入之前重读（`RkgDispFaultTestSwitchRefresh`）：值变了清掉"已注入一次"的记录并写一行 `I`，改后不用重启 GPU 设备，下一次可见性打开即按新值。

- 未设置、为 0 或其它取值时不输出日志、不读写任何寄存器。
- 值为 1 时，每次建立显示上下文后在首个置为可见且正在出帧的 HDMI 口上触发一次：当桌面位于 Cluster 窗口（端口 0 为 CLUSTER2、端口 1 为 CLUSTER1）时，选取同口底槽未启用的空闲 Esmart 窗口（端口 0 为 ESMART2、端口 1 为 ESMART0；桌面仍在 Esmart 时退选同口未启用的光标 Esmart 窗口），写入 `16×16` 线性 XRGB8888 窗口表读取保护区间地址 `0x00001000`（目录项 0 无效），经 `RkgDispVop2Settle` 提交并等待一帧生效触发只读页错误，紧接着提交关窗两笔并等待 `CFG_DONE` 自清。空闲窗口位于不透明桌面层之下且仅开启一帧，桌面画面不闪烁。
- 值为 2 时只认第二个口：它的 ESMART0（AXI0，组 0）读 `0x3FC00000`——目录项 `0xFF` 无效，地址恰在光圈基址 `0x40000000` 之下，与开发板上那次致命故障的诱因同一个形状（组 0 读 `0x3FA8C180`、组 1 读 `0x3FA7C080`，都在光圈基址之下）。同样一帧之后关窗。第一个口上不注入；第二个口没有点亮或 ESMART0 已经使能时不触发（规划回 0）。这一档用来在开发板上按需造出"停机交回时组 0 带着页错误"，核排空与固件启动。

### 休眠恢复（`RkgDispAdapterPowerUpBody`，PASSIVE）

页表在非分页内存里，随休眠映像回来；两组可能仍开着（只经过适配器 D3 时电源域不掉电），也可能被固件复位。`RkgVopMmuRestorePlan` 读两组后由 `RkgVopMmuCalcResume` 逐组分类，`RkgVopMmuRestoreRun` 按 `RkgVopMmuCalcResumeOrder` 执行：

1. 逐组：分页位为 0 打开；分页已开且 `DTE_ADDR` 与本驱动目录一致就保持；分页已开而目录不同就换目录。不先关再开。
2. 打开任何一组之前安排第一个口此刻读的地址（`RkgVopMmuCalcResume` 的 `Fw`）：已在恒等窗口里不动；不在且不与光圈、自管区重叠、在 4 GiB 以内就补一段恒等表项（把规划的窗口扩成并集）；与光圈或自管区重叠、越过 4 GiB、或长度不知道就先关第一个口桌面窗口再打开。两组都保持时不关窗口（那个地址在光圈或自管区的已映射表项里）。
3. 补恒等表项或关窗口失败时不打开任何组：打开之后 VOP2 会按 IOVA 读那个地址。失败写 'W'，下一次适配器 D0 重做同一套判定。
3a. 补进表项之后按与 MAP/UNMAP 同一条判定清整表（`RkgVopMmuCalcZapNeeded`：两组分页都开着就当场清，否则记"待清"）。两组都保持时不会再执行带清 TLB 的打开或换目录表，这一笔不清，新表项就不生效。
3b. 恢复时关过第一个口桌面窗口、而显示判定是"未变"时，恢复之后按最近一次翻页的主表面重写一次桌面：不重写则屏上是背景色，要等到下一次翻页。
4. 逐组写之后按现有分类重写桌面（地址是主表面的光圈 IOVA）。

### 页表对象是一份文件级静态

页表对象（目录页、页表页、哑页与规划）是 `driver/vopmmu.c` 的文件级一份，这是对设计报告第 4.3 节"对象（显示上下文里一份）"的明示偏差：本驱动只有一个适配器、一个显示上下文，表的建与拆都随同一设备的启动与停止（接管时重建、交回时拆掉），没有并发的第二个实例，功能上与放在显示上下文里等价；寄存器窗口的映射（同一文件的静态）同样按这一前提只守一份。把它移进 `RKG_DISP` 要改 `driver/dispout.h` 与 `driver/dispout_state.h`（子结构）的布局，并在退役旧段时再改一遍，本次不做。

### VidMm 的哑页记两个

翻页的首末页核对与 VidMm 最近一次 `UNMAP` 给的 `DummyPage` 比较；这里记两个不同的值（第一个与最新的一个）。WDK 把哑页当设备范围内的常量，万一换了，只与最近一个比较会遗漏还指向旧哑页的段。

## 依赖

- 依赖设备启动时的开关缓存、分页进程的页表、VidMm 的驻留通知。
- 被硬件光标依赖：光标缓冲映射在自管 IOVA 区间（`0x0040_0000` 起）。
- 被翻页与分配依赖：光圈段选择与地址核对用本模块的纯函数。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 段地址等于光圈 IOVA | 就绪后段地址是光圈里的 IOVA，`vop_mmu` 是这段地址的页表，翻页与渲染页表项都按它翻译 | 段基址与 CPU 基址分开，运行时再加偏移 | 维护者决定 |
| 段地址只认含基址口径，地址落在光圈 `[B, B + Size)` | `BaseAddress` 是段的 GPU 逻辑基址 [SDK: shared/d3dkmddi.h:2723]；两种口径并存时会重叠、换算错 | 段基址报 0、段地址全按段内偏移；两种口径都接受 | 按 `BaseAddress` 的定义 |
| `vop_mmu` 准备失败只降级 | 显示不可用不应让 GPU 渲染路径启动失败 | 准备失败就让 StartDevice 回错 | 维护者决定 |
| 交回核对未确认时不关分页、不释放表 | 分页一关，窗口的 MST 按物理地址读；不在恒等窗口里的地址读到的不是它该读的页。核对不通过时留表与缓冲，宁漏不放 | 拆除失败也释放表与缓冲 | 维护者决定 |
| 接管的次序由纯函数给出，恒等不了时关桌面窗口排在打开分页之前 | 分页打开的那一刻 VOP2 读到的每个地址都要在表里；固件窗口不能恒等映射时，关掉桌面窗口之后它只出背景色、不读任何缓冲 | 先开分页再关窗口；用图层级 MMU 旁路位 | 设计报告第 4.5 节；Windows 下固件交来两组 `STATUS` `0x18`、`DTE_ADDR` 0、无恒等窗口时开分页会按物理地址读（Armbian 的页错误就是这一种） |
| 认领标志先于两组 `INT_MASK` 写 3 | 打开分页的表把两组写 0；标志置起之前 ISR 不读写寄存器，标志置起之后才让中断进来，没有"中断已开而没人认领"的窗口 | 打开分页的同时写 3 | 视频 IOMMU 的"屏蔽与标志的先后"（[瑞芯微 IOMMU 第 2 版](../../../video/iommu/rk-iommu/design.md)） |
| 交回先核对再关分页 | 分页一关，窗口的 MST 按物理地址读；不在恒等窗口里的地址读到的不是它该读的页。核对不通过时留表与缓冲，宁漏不放 | 写完回就直接关分页 | 设计报告第 4.5 节"停机交回"第 3 步 |
| 恢复逐组分类，不先关再开 | 分页已开时窗口可能正扫光圈里的 IOVA，关掉的那一刻 VOP2 按物理地址读 | 恢复时先关两组再打开 | 设计报告第 4.5 节"休眠恢复"第 1 步 |
| 恢复时按第一个口此刻的 MST 补恒等窗口或先关窗口 | 固件可能把画面换到别的物理地址；补表项与关窗口是两条互斥的路（补表项会盖掉光圈的表项） | 只在接管时的 `FwScanPa` 上建恒等窗口 | 设计报告第 4.5 节"休眠恢复"第 2 步 |
| 页表对象是文件级一份 | 本驱动只有一个显示上下文，表的建与拆都在同一设备的重启前后，没有并发的第二个实例 | 移进显示上下文按实例分配 | 代码：`driver/vopmmu.c` 的 `RkgVopMmuTable` |
| VidMm 的哑页记两个不同的值 | WDK 把哑页当常量；万一换了，只与最近一个比较会遗漏还指向旧哑页的段 | 只记最近一个 | 代码：`RkgVopMmuScanCheck`（`driver/vopmmu.c`） |
| 交回与运行期先排空（把出错的 IOVA 指到哑页、发命令 5）再停顿或返回，强制复位只在排空失败之后 | 命令 5 之后硬件重放同一笔未映射的读，页错误清不掉，组带着未完成的读被强制复位、跨过 GPU 的断电与上电之后固件的下一次启动失败（开发板实测：有这一前提的重启都失败、没有的都成功） | 交回时直接强制复位（开发板实测导致 `fw: Failed to boot MCU`）；在 ISR 里分配内存建哑页表（`DIRQL` 不能分配） | 开发板实测（整卡复位之后那次重启与另一次重启的现场）；TRM 第二册第 1047 页 `STATUS` bit4；主线 `rk_iommu_force_reset` 没有处理挂起事务的步骤 [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:510-541] |
| 可上屏的分配报 `AccessedPhysically`，驻留期间一直映射 | GpuMmu 下 VidMm 只对带这一位的分配给光圈地址：不带时换入隐式系统内存段、翻页地址 0/0、整次开机没有光圈映射（开发板实测）；带时驻留即发 MAP（开发板实测）。WDK 建议只在渲染引擎按物理地址访问时置位，本驱动为显示控制器置位，不是通用做法 | 沿用 WDK 的"主表面显示时映射" | 开发板实测；`docs/kmd/memory/allocations/design.md` 的"分配上报表" |
| 段 1 的渲染页表项经光圈页表换算成物理页 | 就绪后段 1 的 `PageAddress` 是光圈里的页地址，渲染引擎按物理地址访问；WDK 未写明口径，按光圈页表换算对两种口径都成立，没有映射的页拒绝而不是指向别处 | 把段 1 的页表项照旧按物理页号左移（指向内存 `0x4000_0000` 起的别的页） | 代码：`RkgPgPtePa`（`driver/paging.c`）、`RkgVopMmuAperturePte`（`driver/vopmmu.c`） |
