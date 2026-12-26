---
id: VID-PLAT-RST
title: 复位
paths:
  - driver/video_calc.h
  - driver/video_hw.c
  - driver/video_venc_calc.h
  - driver/video_venc_hw.c
  - driver/device.c
  - driver/video_av1_hw.c
  - driver/vdec.c
  - driver/vid_reset.c
---
# 复位

本模块复位 vdec0、AV1 与编码核：vdec0 的软复位只复位解码核，硬复位经 CRU 的复位线复位整个单元并在之后重新打开 IOMMU 的分页；AV1 的复位经 CRU 的复位线复位，之后重新打开 VSI 的分页；编码核有两套复位，寄存器里的软复位（控制段 `0x014` 起的八步）与经 CRU 复位线的复位（`SOFTRST_CON(47)`、`(48)`）。

- 文档状态：已实现。软复位与硬复位的步骤表、硬复位之后重新打开两组分页、硬件入口 `RkgVidReset` 与探测的模式 2、AV1 的复位入口 `RkgVidAv1Reset` 的调用点、编码核的软复位表与复位线表、编码核 0 的复位入口 `RkgVidVencReset` 与它在本模块的调用点、编码探测模式 2 的软复位与两组分页都已实现（见"代码位置"），上板判据见 [testing.md](testing.md)。

## 职责

- 负责：软复位的步骤表（写 `0x380` 为 0、写 `0x2C` 的 bit20、延时 5 µs、等 `0x380` 的 bit9、再写 `0x380` 为 0）。
- 负责：硬复位的步骤表（写 `0x380` 为 0、拉住 `SOFTRST_CON(40)` 的五根复位线、延时 5 µs、撤销）。
- 负责：硬复位之后重新打开两组 IOMMU 分页的时机（按 IOMMU 的步骤表打开，两组用同一张空页目录的地址）；复位失败时的停点与回写日志。
- 负责：编码核的软复位表（`0x024` ← `0x3FF`、`0x014` ← 1、等 `0x02C` 的 bit2、`0x014` ← 2、延时 5 µs、`0x014` ← 0、`0x028` ← `0xFFFFFFFF`、`0x02C` ← 0）与编码探测模式 2 里"软复位 →（安全清除等不到时）该核的 CRU 复位 → 打开该核两组分页 → 读数 → 关闭两组分页"的串接。
- 负责：编码核 0 的复位入口 `RkgVidVencReset`（软复位 → 等不到 `0x02C` 的 bit2 时 CRU 复位 → 读 `0x000` 核对 → 两组分页重新打开）；整卡复位与慢复位时由引擎 2 的复位体调用。
- 负责：AV1 的复位入口 `RkgVidAv1Reset`（复位表、`swreg0` 核对、`swreg1` ← 0、VSI 分页的关闭再打开与清 `0x384`）；整卡复位与慢复位时由引擎 1 的复位体调用。
- 不负责：上电、下电、时钟选源与门控，归[电源域与时钟](../power-clock/README.md)（`VID-PLAT-PWR`）。
- 不负责：打开与关闭分页的寄存器序列，归[瑞芯微 IOMMU 第 2 版](../../iommu/rk-iommu/README.md)（`VID-MMU-RKMMU`）。
- 不负责：整卡复位与 GPU 的软复位，归 GPU 内核驱动。
- 不负责：作业出错之后决定复位哪一颗引擎，归[视频引擎与调度](../../engine/README.md)（`VID-ENG`）。

## 代码位置

vdec0 的复位只写两处：vdec0 窗口的 function 段（`0x12C`、`0x480`）与 CRU 的 `SOFTRST_CON(40)`（`0xAA0`）。

| 文件 | 内容 |
|---|---|
| `driver/video_calc.h` | 软复位的步骤表 `RkgVidSeqSoftRst`、硬复位的步骤表 `RkgVidSeqHardRst`、硬复位之后的两段确认（`RkgVidSeqRstGuard` 读 `0x380`、`RkgVidSeqMmuOnCheck` 读两组 `STATUS`），入口 `RkgVidSeqSoftReset` 与 `RkgVidSeqResetHard`（纯函数，与上电、下电序列共用执行器 `RkgVidSeqRun`（`driver/video_seq_calc.h`）；硬复位之后经 `RkgVidMmuOnRun`（`driver/rk_iommu_v2.h`）重新打开两组分页） |
| `driver/video_hw.c` | 硬件入口 `RkgVidReset`（`Hard` 为 0 只做软复位，非 0 做硬复位并重新打开两组分页）：提供 vdec0 窗口组的 MMIO 回调（`vidSeqRd`、`vidSeqWr`），每个写 vdec0 窗口的步骤之前写一行 `D` 日志并落盘；失败按复位与 IOMMU 两段写 `E` 行，关闭已打开的分组也失败时把状态记为"失效"。在 `PASSIVE_LEVEL` 执行，调用者持 `CtlLock` |
| `driver/video_hw.c` | 探测模式 2 的调用点：`RkgVidProbe` 在"能否访问"判定通过之后先 `RkgVidReset(Dev, 0, ...)`，再 `RkgVidReset(Dev, 1, ...)`，然后读 11 个寄存器 |
| `driver/video_venc_calc.h` | 编码核的软复位表 `RkgVidVencSeqSoftRst`、入口 `RkgVidVencSeqSoftReset`（第 3 步等 `0x02C` 的 bit2，每 1 µs 读一次、共 5 次，约 5 µs；等不到不算失败，其余子步照样执行，结果记为超时）与模式 2 的两段串接 `RkgVidVencMode2Run`（纯函数，执行器为 `RkgVidSeqRunPolls` 与 `RkgVidMmuOnRunBank`）；复位入口的前半段 `RkgVidVencRstRun` 与各阶段的分类 |
| `driver/video_venc_hw.c` | 编码核 0 的复位入口 `RkgVidVencReset`：核对两块窗口与"能否访问编码核 0"判定、取设备级空页目录、经同步例程清与置"编码在运行"、两组 `INT_MASK` ← 3；失败只把编码标为失效 |
| `driver/video_venc_hw.c` | 编码探测模式 2 的调用点 `vidVencResetPaging`：分配设备级空页目录（`RkgVidMmuDirDte`）、执行 `RkgVidVencMode2Run`、按失败的两段写 `E` 行；读数之后关闭两组分页，关闭失败时把该核标为失效、出参记为分页阶段，随后仍然执行该核的下电表（单元 4 先核 1、再核 0） |
| `driver/device.c` | 上电链的调用点，后续接入：GPU bringup 成功之后先软复位，再硬复位。拆除设备时经 `driver/video_hw.c` 的 `RkgVidUnmapAll` 调 `RkgVidMmuDirFree`（释放空页目录） |
| `driver/video_av1_hw.c` | AV1 的复位入口 `RkgVidAv1Reset`：重读快照做"能否访问 AV1"判定、复位表（`SOFTRST_CON(68)` 的 bit2 与 bit5）、读 `swreg0` 核对、`swreg1` ← 0、关闭再打开 VSI 分页与清 `0x384`；写步骤之前写一行 `D` 日志并落盘，失败按复位、`swreg0` 核对与 VSI 分页三处写 `E` 行 |
| `driver/vid_reset.c` | 调用点：唯一的复位体 `vidRecoverRun` 按引擎描述调 `RkgVidReset`（软复位加硬复位）、`RkgVidAv1Reset` 与 `RkgVidVencReset`；单引擎复位、整卡复位与慢复位都经由它，整卡复位按引擎循环、不持 `CtlLock`，独占由整卡复位的硬件闸门保证 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备生命周期](../../../kmd/lifecycle/README.md)（`KMD-LC`）
被依赖：[视频 IOMMU](../../iommu/README.md)（`VID-MMU`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：软复位与硬复位的步骤表、复位之前的三项条件、复位之后重新打开分页的顺序、失败处理与设计选择；本模块读写的 vdec0 窗口寄存器表。
- [platform.md](platform.md)：复位线与 `SOFTRST_CON(40)` 的位、软复位的寄存器与位含义、Linux 复位的状态与顺序、复位对 IOMMU 的影响、开发板读数。
- [testing.md](testing.md)：单元测试的组名与覆盖内容、用例按原样输入的开发板读数、开发板测试的判据与验证记录。
