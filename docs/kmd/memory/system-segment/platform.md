# 系统内存段的系统事实

本文件只留本模块的取值与开发板观察。段、`QUERYSEGMENT4` 与段描述符的系统规则见 [paging-segments.md](../../../external/dxgkrnl/paging-segments.md) 与 [adapter-startup.md](../../../external/dxgkrnl/adapter-startup.md)。驱动的段描述符取值与设计理由见 [design.md](design.md)，字段、日志与开发板取值见 [reference.md](reference.md)。

## 段的要求

WDDM 2.0 及以上要求适配器恰好报一个光圈段，系统内存段是隐式的 0 号段；段号、段集合位号与提交额度见 [paging-segments.md 的"段"一节](../../../external/dxgkrnl/paging-segments.md#段)。

- 本驱动的 `DRIVERCAPS.ApertureSegmentCommitLimit` 与段描述符的 `CommitLimit` 同值：`vop_mmu` 未就绪时 256 MiB，就绪时 1 GiB（光圈段承载全部可上屏的分配）。

## QUERYSEGMENT4 的协议

- 输入是 `DXGK_QUERYSEGMENTIN4`，只接受 `PhysicalAdapterIndex == 0`。
- 首趟的判据是 `NbSegment == 0` 或 `pSegmentDescriptor == NULL`；首趟只写 `NbSegment`，第二趟的 `NbSegment` 是槽数。两趟协议见 [paging-segments.md 的"段"一节](../../../external/dxgkrnl/paging-segments.md#段)。
- `SegmentDescriptorStride` 是入参也是出参；怎么按它写回见 [adapter-startup.md 的"能力查询的其它约束"](../../../external/dxgkrnl/adapter-startup.md#能力查询的其它约束)。开发板实测：dxgkrnl 传 104，驱动的结构是 96 字节。
- 第二趟同时回填 `PagingBufferSegmentId`、`PagingBufferSize`、`PagingBufferPrivateDataSize`；这三项属于[GPU 页表与分页操作](../page-tables/README.md)。

## 段描述符的字段语义

| 字段 | WDDM 语义 |
|---|---|
| `BaseAddress` | GPU 侧段基址 |
| `CpuTranslatedAddress` | CPU 侧段基址 |
| `Size` | 上报给 VidMm 的段字节数 |
| `CommitLimit` | 本段可提交的上限 |
| `Flags.Aperture` | 1 = 光圈段 |
| `Flags.CpuVisible` | 1 = CPU 可访问 |
| `Flags.PopulatedFromSystemMemory` | 1 = 内存段由驱动在初始化时分配的系统内存填充；在光圈段上无效且被忽略（原文 "This flag is invalid and ignored on aperture segments."）`[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_segmentflags.md:98]` |
| `Flags.CacheCoherent` | 1 = 缓存一致 |
| `Flags.PreservedDuringStandby`、`Flags.PreservedDuringHibernate` | 1 = 系统在待机、休眠前不逐出本段的内容 |
| `SystemMemoryEndAddress` | 段内系统内存窗口的结束地址 |
| `NumInvalidMemoryRanges` | 无效范围数 |

第 1 个段的逐字段取值与理由见 [design.md](design.md) 的"描述符取值"。字段定义见 `[SDK: d3dkmddi.h:2720-2740]`，段标志位见 `[SDK: d3dkmddi.h:2565-2571]`。

- 带 `Aperture=1` 的段要应答光圈段的映射操作。就绪后 `MAP/UNMAP_APERTURE_SEGMENT` 是光圈段的主路径：驱动把页写进 `vop_mmu` 的页表、撤下时改指哑页。写表只看页表在不在：显示引擎复位期间就绪为 0 而表还在，仍然写；页表没建时分配不置 `AccessedPhysically`、不进光圈，万一来了也按拒绝记 'E'（见 [光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/design.md)）。
- 光圈段的分配报 `CpuVisible = 1`；3.0 档主表面按规则可不报 `CpuVisible`（`driver/alloc.c` 的 `RkgDxgkCreateAllocation`、`driver/ddilevel.h` 的 `RkgDdiLevelAllocCpuVisible`）。光圈段拒绝 `CpuVisible = 0` 见 [paging-segments.md 的"分配"一节](../../../external/dxgkrnl/paging-segments.md#分配)。

## 页表段号

`PAGETABLELEVELDESC.PageTableSegmentId` 必须指向已报的段，见 [paging-segments.md 的"段"一节](../../../external/dxgkrnl/paging-segments.md#段)。

- 当前填 0，页表由 VidMm 从系统内存分配。
- 填别的段号时，只报光圈段一个的情形下 MCDM 变体在 StartDevice 后蓝屏，Display 变体在 AddAdapter 被拒。

## 开发板观察

首趟/第二趟的条数、步长与描述符大小的开发板取值见 [reference.md](reference.md#开发板取值)。
