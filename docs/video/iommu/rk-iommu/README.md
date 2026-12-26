---
id: VID-MMU-RKMMU
title: 瑞芯微 IOMMU 第 2 版
paths:
  - driver/video_hw.c
  - driver/video_calc.h
  - driver/rk_iommu_v2.h
  - test/hosttest_core.c
---
# 瑞芯微 IOMMU 第 2 版

本模块驱动视频单元使用的瑞芯微 IOMMU 第 2 版：表项编码、打开与关闭分页、清除 TLB、故障中断，以及上电后对寄存器的只读探测。

- 文档状态：已实现。只读探测、表项编码与解码、打开与关闭分页与清除 TLB 的步骤表、故障解码、设备级空页目录的分配与释放、两组分页的硬件入口都已实现（见"代码位置"与[测试](testing.md)）。视频 ISR 中读故障寄存器并清源也已实现，写法见 [design.md](design.md) 的"页错误与总线错误的读取与清除"。显示侧（VOP2 的 `vop_mmu`）复用同一份步骤表打开与关闭分页、换目录、清 TLB 与处理故障中断，见"显示侧的使用"。

## 职责

- 负责：第 2 版目录项与页表项的编码；打开分页（停顿、写页目录地址、清 TLB、写中断屏蔽、打开分页、退出停顿）与关闭分页；清除 TLB；页错误与总线错误中断的读取与清除；上电后的只读探测。
- 不负责：每个进程的页目录内容与同步，归[影子页表](../shadow-tables/README.md)（`VID-MMU-SHAD`）。
- 不负责：页错误对应到进程与上下文、作业判失败，归[视频页错误](../page-faults/README.md)（`VID-MMU-PF`）。
- 不负责：AV1 解码器的 Verisilicon IOMMU，归[Verisilicon IOMMU 1.2](../vsi-iommu/README.md)（`VID-MMU-VSI`）。
- 不负责：电源域与时钟，归[电源域与时钟](../../platform/power-clock/README.md)（`VID-PLAT-PWR`）。

## 只读探测

vdec0 上电、"能否访问"判定通过之后，诊断探测的模式 1 读下表的寄存器，然后下电。入口与出参见[诊断的参考](../../platform/diagnostics/reference.md)。

| 寄存器 | 物理地址 | 依据：Linux 在同一状态下读它 |
|---|---|---|
| vdec0 产品号（function 段偏移 0） | `0xFDC38100` | 厂商 MPP 驱动在电源域上电、五个时钟打开之后读它，作为硬件号 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2252-2261]`。基址是设备树的第一块窗口 `0xFDC38100` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_common.c:2213-2226]`；寄存器号取自 `rkvdec_v2_hw_info` 的 `reg_id`，即 0 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:33-42、:1680-1686、:1747-1748]` |
| 两组 IOMMU 的 `DTE_ADDR` | `0xFDC38700`、`0xFDC38740` | 主线打开 IOMMU 时读 |
| 两组的 `STATUS` | `0xFDC38704`、`0xFDC38744` | 主线打开 IOMMU 与中断处理时读 |
| 两组的 `PAGE_FAULT_ADDR` | `0xFDC3870C`、`0xFDC3874C` | 主线中断处理时读 |
| 两组的 `INT_STATUS` | `0xFDC38720`、`0xFDC38760` | 主线中断处理时读 |
| 两组的 `AUTO_GATING` | `0xFDC38724`、`0xFDC38764` | 主线打开 IOMMU 时读 |

- 安全条件：`PD_VDPU`、`PD_RKVDEC0` 已上电且总线撤出空闲，vdec0 的门控已打开，复位线已撤销。这正是 Linux 读上述寄存器时的状态，见 [platform.md](platform.md#Linux%20读这些寄存器的状态)。
- 不读 Linux 没有读过的寄存器：`INT_RAWSTAT`、`INT_MASK`、link 段与 cache 段。原因见[视频单元的硬件事实 › 访问规则](../../platform/platform.md#访问规则)。
- 不写任何 IOMMU 寄存器。
- 读数的判定：`STATUS` 或产品号为 `0xFFFFFFFF`、产品号为 0 时判为无效。复位后各寄存器的期望值没有资料，读数记进[测试](../../platform/power-clock/testing.md)的验证记录后再定判据。
- 产品号是寄存器的高 16 位 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.h:44]`。开发板实测 vdec0 的寄存器为 `0x53813F05`，产品号 `0x5381`。两组 IOMMU 的 `STATUS` 都是 `0x00000018`（idle、replay-empty），其余读数见[测试](../../platform/power-clock/testing.md)的验证记录。

## 代码位置

只读探测已实现，在 `driver/video_hw.c` 的探测入口 `RkgVidProbe`（Escape `VIDEO_PROBE` 的模式 1）：上电、"能否访问"判定通过后读上表的 11 个寄存器填诊断出参（产品号进 `HwId`，两组 IOMMU 进 `Mmu[2][5]`），再下电。窗口内偏移与读数判定在 `driver/video_calc.h`（`RkgVidProbeReadOff` 与 `RkgVidProbeReadsOk`）。

表项编码与解码（`RkgVidMmuEnt`、`RkgVidMmuEntPa`，[design.md](design.md) 的"表项编码"）、故障解码（`RkgVidMmuFault`）、三张步骤表与两组的执行在 `driver/rk_iommu_v2.h`（`video_calc.h` 在开头包含它，`vop_mmu` 直接包含它）：打开分页 `RkgVidMmuOnTable`（一组 11 个子步）由 `RkgVidMmuOnRun` 先组 0 后组 1 执行，关闭分页 `RkgVidMmuOffTable`（一组 5 个子步）由 `RkgVidMmuOffRun` 先组 1 后组 0 执行，清除 TLB 是 `RkgVidMmuZapTable`（一笔写命令 4）。表由纯函数按组基址生成，经执行器 `RkgVidSeqRun`（`driver/video_seq_calc.h`）用 `RKG_VID_SEQ_CB` 的四个回调访问寄存器，寄存器组用 `RKG_VID_SP_VDEC0`、偏移是 vdec0 窗口内的偏移；主机单测（`test\hosttest_core.c` 的 `VID-MMU-RKMMU` 一节）用模拟寄存器运行同一份表。

设备级空页目录与两组的硬件入口也在 `driver/video_hw.c`：`vidMmuDir` 第一次需要时向 GPU 页表的表页缓存要一张 4 KiB 页（写合并映射、发出前已清零，`RkgTablePageAlloc`），用 `rk_iommu_v2.h` 的 `RkgVidMmuDirEmpty` 核对 1024 项全为 0，做一次 `GpuBarrier`（`dsb sy`）之后不再改它，也不做 DC 清理；它的物理地址按第 2 版编码写进两组的 `DTE_ADDR`。`RkgVidMmuDirFree` 在拆除设备时由 `video_hw.c` 的 `RkgVidUnmapAll` 调用，还给表页缓存。

分页的打开与关闭都在 `driver/video_hw.c`，经公共回调 `RkgVidSeqCb` 执行，只核对 vdec0 窗口是否映射，每个写 vdec0 窗口的步骤之前写一行 `D` 日志并落盘，失败按组写 `E` 行；都在 `PASSIVE_LEVEL`、调用者持 `CtlLock` 下运行，前提是"能否访问"判定已通过。关闭入口是 `RkgVidMmuOff`（先组 1 后组 0，调 `RkgVidMmuOffRun`），关闭也失败时把视频状态记为"失效"。打开没有单独的硬件入口：vdec0 的 `RkgVidReset` 走硬复位时经 `video_calc.h` 的 `RkgVidSeqResetHard` 调 `RkgVidMmuOnRun`（先组 0 后组 1，用设备级空页目录）重新打开两组分页。

视频 ISR 按"页错误与总线错误的读取与清除"的六步读寄存器并清源（`driver/video_hw.c` 的 `RkgVidMmuIsrGroup`，vdec0 与编码核 0 共用）：页错误时两组 `INT_MASK` 写 0、不发"页错误已处理"，由复位路径写回屏蔽。

## 显示侧的使用

显示侧（VOP2 的 `vop_mmu`）也是这个 IP，寄存器组是 `RKG_VID_SP_VOP_MMU`，两组在窗口内 `+0x000` 与 `+0x100`（组内偏移与本模块相同）。它复用同一份打开、关闭、换目录与清除 TLB 的表，只加一份 Bank：组基址表 `RkgVopMmuGroupBase` 在 `driver/vopmmu.h`，入口在 `driver/vopmmu_calc.c`（纯代码）与 `driver/vopmmu.c`（MMIO 回调），说明见[光圈段与 vop_mmu 映射的设计](../../../kmd/memory/scanout-segment/design.md)的"打开与关闭分页、故障中断"一节。

显示侧的 Bank 有两项不同：`GateNoCheck` = 1，打开分页第 7 步只写 `AUTO_GATING` 的 bit31、不按读回判失败（Windows 下固件交来时读回 `0x00000003`，bit31 为 0）；`ForceReset` 由调用者给，接管时两组都还是复位值才不发，2 组且强制复位的组合按组"复位 → 打开"。显示 ISR 的页错误在阈值以内每次都清整表并发"页错误已处理"，超过 256 次/帧才屏蔽两组，见同一节的风暴保护。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频单元平台](../../platform/README.md)（`VID-PLAT`）
被依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：表项编码、设备级的空页目录、打开与关闭分页的步骤表、清除 TLB、故障的读取与清除、超时与命令重发、设计选择；本模块读写的 vdec0 窗口寄存器表。
- [platform.md](platform.md)：寄存器、状态位、命令码、页表格式、厂商设备树的特性标志，以及 Linux 读寄存器的状态。
- [testing.md](testing.md)：单元测试的组名与覆盖内容、用例按原样输入的开发板读数、开发板测试的判据与验证记录。
