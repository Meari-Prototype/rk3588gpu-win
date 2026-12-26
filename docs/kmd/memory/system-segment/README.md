---
id: KMD-MEM-SYS
title: 系统内存段
paths:
  - driver/qai.c
  - driver/vopmmu.h
  - driver/rk_seg.h
  - driver/alloc.c
---
# 系统内存段

驱动向 VidMm 报告的第 1 个内存段：一个系统内存光圈（aperture）段。`vop_mmu` 未就绪时是 256 MiB 的簿记段，就绪时是 1 GiB 的光圈段（段内地址就是 IOVA）；两种情况都不预留内存，分配的后备页由 VidMm 从系统内存给出。

## 职责

- 负责：应答 `QUERYSEGMENT4` 的两趟查询，写第 1 个段描述符。
- 负责：报告 `DRIVERCAPS.ApertureSegmentCommitLimit`，与段描述符的 `CommitLimit` 同为 256 MiB（未就绪）或 1 GiB（就绪）。
- 不负责：光圈段的映射、`vop_mmu` 页表与故障中断处理，归[光圈段与 vop_mmu 映射](../scanout-segment/README.md)（`KMD-MEM-SCAN`）。
- 不负责：分配落在哪个段、段集合与 `PreferredSegment`，归[分配与共享](../allocations/README.md)（`KMD-MEM-ALLOC`）。
- 不负责：页表格式、分页缓冲和页表段号，归[GPU 页表与分页操作](../page-tables/README.md)（`KMD-MEM-PT`）。
- 不负责：`qai.c` 中其它的查询类型。

### 两趟查询

1. 首趟的判据是 `NbSegment == 0` 或 `pSegmentDescriptor == NULL`。驱动只写 `NbSegment`，不碰输出结构的其它成员。
2. 第二趟按 `SegmentDescriptorStride` 写描述符。步长为 0 时按 `sizeof(DXGK_SEGMENTDESCRIPTOR4)` 回填。槽位不足时只写能放下的条数并记一行 'W'，不越界。
3. 两趟用同一份判据算段数：驱动只报光圈段一个（`NbSegment` 恒为 1）。查询期间就绪位不变。

两趟的槽数与步长由系统给：第二趟的 `NbSegment` 是槽数，`SegmentDescriptorStride` 是入参也是出参。规则见 [paging-segments.md 的"段"一节](../../../external/dxgkrnl/paging-segments.md#段)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/qai.c` | `RkgQaiQuerySegment4`、`RkgQaiSegPreserve`、`RkgQaiApertureReady`、`RkgQaiSeg4Before`；`RkgQaiDriverCaps` 的 `ApertureSegmentCommitLimit`；QAI 日志 |
| `driver/rk_seg.h` | 段号常量 `RKG_SEG_APERTURE`（光圈段段号 1）；`rk3588gpu.h` 与 `vopmmu.h` 包含它 |
| `driver/alloc.c` | 光圈段的段号与段集合位号；默认分配放在光圈段 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[硬件访问](../../hw-access/README.md)（`KMD-HW`）
被依赖：[扫描与翻页](../../../display/scanout/README.md)（`DSP-SCAN`）、[调度与提交](../../scheduling/README.md)（`KMD-SCH`）
<!-- docs-tree:deps:end -->

## 排障

现象按原样写日志原文；完整日志行见 [reference.md](reference.md)。

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `qai: QUERYSEGMENT4 first pass (NbSegment in 0, descriptors 0000000000000000, stride in 0): NbSegment out 1` | 退役后驱动只报光圈段一个，段数恒为 1 | 看第二趟描述符的基址与长度；未就绪时基址 0、256 MiB，就绪时基址为光圈 IOVA、长 1 GiB | 这是退役后的常态；光圈段不可用的排查见[光圈段排障](../scanout-segment/troubleshooting.md) |
| `W qai: QUERYSEGMENT4 second pass: N descriptor slots for M segments; reporting K` | dxgkrnl 给的描述符槽位少于要报的段数 | 看同一行的槽位数与段数 | 驱动只写 K 条，不越界；确认调用方的 `NbSegment` 入参 |
| `I qai: QUERYSEGMENT4: output buffer ... too small for DXGK_QUERYSEGMENTOUT4` 后跟 `W ddi: QueryAdapterInfo -> 0xc0000023` | 输出缓冲小于一个 `DXGK_QUERYSEGMENTOUT4` | 看 `in`、`out` 两个字节数 | 驱动返回 `STATUS_BUFFER_TOO_SMALL`；调用方按结构大小重发 |
| `W ddi: QueryAdapterInfo -> 0xc000000d (type 11 QUERYSEGMENT4, ...)` | `PhysicalAdapterIndex` 非 0，或输入不足一个 `DXGK_QUERYSEGMENTIN4` | 看同一行的 `in` 字节数 | 驱动返回 `STATUS_INVALID_PARAMETER`；只接受适配器 0 |

## 本目录的文件

- [design.md](design.md)：为什么报一个系统内存光圈段、段号与页表段号的选择。
- [platform.md](platform.md)：本模块的段取值、`QUERYSEGMENT4` 应答与开发板观察；段与步长的系统规则见 [dxgkrnl 的分页、段与 GPU 地址](../../../external/dxgkrnl/paging-segments.md)。
- [reference.md](reference.md)：应答字段、日志行与开发板取值。
- [testing.md](testing.md)：开发板判据与验证记录。
