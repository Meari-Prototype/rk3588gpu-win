# 系统内存段的设计

段的协议字段与 VidMm 规则见 [platform.md](platform.md)，日志与开发板取值见 [reference.md](reference.md)。

## 一个系统内存光圈段

本驱动没有显存，所有 GPU 内存都来自系统内存。WDDM 2.0 要求适配器恰好报一个光圈（aperture）段，系统内存段是隐式的 0 号段。因此驱动报一个光圈段，段号 1。

段长与基址分两种情形，由 VOP2 的 IOMMU（`vop_mmu`，见[光圈段与 vop_mmu 映射](../scanout-segment/design.md)）是否就绪决定：

- 未就绪：256 MiB，基址 0。这个段不预留内存，也不做地址翻译；它只让 VidMm 有一个可以放置系统内存分配的段，上屏分配在未就绪路径上不获得光圈映射。
- 就绪：1 GiB，基址是光圈的 IOVA 基址 B（`0x4000_0000`、`0x8000_0000`、`0xC000_0000` 中第一个与固件帧缓冲恒等窗口不相交的），并且只报这一个段。系统给的段内地址直接就是 VOP2 用的 IOVA；带 `AccessedPhysically` 的分配（主表面、可扫描的可显示候选）驻留到本段时驱动把散页写进 `vop_mmu` 的页表，撤下时改指哑页。这样不需要预留一块连续的物理内存，调整窗口时也没有 CPU 拷贝。

1 GiB 装得下 32 块 4K，并高于系统缺省的直接翻转门槛（200 MB）。`DRIVERCAPS.ApertureSegmentCommitLimit` 与段描述符的 `CommitLimit` 取同一个值，避免 VidMm 的提交上限与段描述符互相矛盾。

## 描述符取值

| 字段 | 值 | 原因 |
|---|---|---|
| `Flags.Aperture` | 1 | 这是光圈段，不是显存段 |
| `Flags.CpuVisible` | 1 | CPU 可以直接访问系统内存 |
| `Flags.PopulatedFromSystemMemory` | 0 | 原文 "This flag is invalid and ignored on aperture segments."，光圈段不报 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_segmentflags.md:98]`。`docs/external/dxgkrnl/paging-segments.md` 没有 VidMm 对光圈段读这一位的记录 |
| `Flags.DirectFlip` | 0（未就绪）、1（就绪） | 就绪时段内承载直接翻转的主表面：系统按带这一位的段合计判直接翻转 |
| `Flags.CacheCoherent` | 0 | 平台 `_CCA` 为 0 |
| `Flags.PreservedDuringStandby`、`Flags.PreservedDuringHibernate` | 1、1 | 段由系统内存构成，内容在休眠映像里；系统在待机与休眠前不把它逐出 |
| `Flags.PartiallyPreservedDuringHibernate` | 0 | 整段保留，不需要部分保留 |
| `Flags.LocalBudgetGroup` | 1（`0x00080000`） | 应用分配驻留在本光圈段，置位后本段驻留用量计入 VidMm 本地预算组；五档 DDI 级别与只计算变体均满足接口版本条件。未就绪时合成标志字为 `0x00080185`，就绪时加 `DirectFlip` 为 `0x00080585` |
| `BaseAddress` | 0（未就绪）、光圈 IOVA 基址 B（就绪） | 未就绪时没有硬件 GART，光圈内地址不做翻译；就绪时段地址就是 IOVA，系统给的段内地址直接交给 VOP2 |
| `Size` | 256 MiB（未就绪）、1 GiB（就绪） | 未就绪时是簿记上限；就绪时承载全部可上屏的分配 |
| `CommitLimit` | 同 `Size` | 内存段的提交上限等于段大小 |
| `SystemMemoryEndAddress` | 0 | 没有独立的系统内存窗口 |
| `CpuTranslatedAddress` | 0 | 同未就绪时的 `BaseAddress`：CPU 侧不按段地址访问 |
| `NumInvalidMemoryRanges` | 0 | 没有保存区或无效范围；`Vpr*` 与 `NumUEFIFrameBufferRanges` 全为 0 |

保留位的组合由纯函数 `RkgPsSegPreserve`（`driver/pwrsave_calc.c`）判定。组合不合法时不设任何保留位，并记一行 'W' 写明段号、字段与取值。

当适配器上报的光圈段未置预算组标志时，VidMm 将它归入无预算组（开发板实测 ETW `ReportSegment` 中 `MemorySegmentGroup` 为 2）。同时，VidMm 自动创建的隐式系统内存段（`ReservedSysMem | LocalBudgetGroup`）归入本地预算组（`MemorySegmentGroup = 0`），系统据此计算本地段组的 `Budget`（非 0）。当应用分配按光圈段创建并经 `MakeResident` 登记驻留时，VidMm 按光圈段的预算组归属累加进程用量（开发板实测 ETW `VidMmProcessUsageChange` 记入 `MemorySegmentGroup = 2`，`MemorySegmentGroup = 0` 恒为 0）。此时用户态经 `D3DKMTQueryVideoMemoryInfo` 查询本地段组（`D3DKMT_MEMORY_SEGMENT_GROUP_LOCAL`）得到的 `CurrentUsage` 恒为 0，用户态无法据此计算驻留压力 `[参考: ext-src/ms-learn-vidmm-budget/nf-d3dkmthk-d3dkmtqueryvideomemoryinfo.md]` `[参考: ext-src/ms-learn-vidmm-budget/ns-d3dkmthk-_d3dkmt_queryvideomemoryinfo.md]` `[SDK: shared/d3dkmthk.h:2901-2905、5271-5282]`。集成显卡通常将主光圈段标记为参与进程驻留预算，专用于特殊用途资源的段不标记 `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/process-residency-budgets.md:15]`。`ApplicationTarget`（`0x00008000`）已在头文件中标明弃用，由 `LocalBudgetGroup`（`0x00080000`）与 `NonLocalBudgetGroup`（`0x00100000`）取代 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_segmentflags.md:160-164,178-184]` `[SDK: shared/d3dkmddi.h:2577-2587]`。因此，纯函数 `RkgQaiApertureSegFlags`（`driver/ddilevel.h`）在 `DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_0`（`0x5023`）`[SDK: shared/d3dukmdt.h:40]` 时为基础标志与保留位（`0x00000185`）或入 `LocalBudgetGroup`，得到 `0x00080185`（与开发板实测的软件渲染适配器 WARP 光圈段 `0x00080415` 同样置 `LocalBudgetGroup` 并归入 `MemorySegmentGroup = 0`）。本驱动支持的五档 DDI 级别（27、29、30、31、32，接口版本 `0xC004`～`0x11007`）以及显示变体与只计算变体（`RKG_MCDM`）均满足该条件；若 `LocalBudgetGroup` 未置位，启动日志输出一行说明。

系统性能计数器与 `D3DKMTQueryVideoMemoryInfo` 的统计口径不同（性能计数器内部公式无公开文档参考）。开发板实测与 ETW 对照表明，在两段均未置预算组标志时：

- `\GPU Process Memory(*)\Dedicated Usage` 统计驻留在光圈段的分配（退役前历史读数：`dwm` 为 `24.3 MB`～`32.4 MB`，与当时可扫描段已提交分配字节数一致）。
- `\GPU Process Memory(*)\Shared Usage` 统计驻留在系统内存与光圈段的分配。
- `\GPU Process Memory(*)\Local Usage` 对应进程在本地预算组（`MemorySegmentGroup = 0`）上的物理提交量（与 ETW `VidMmProcessCommitmentChange` 的 `MemorySegmentGroup = 0` 一致，统计隐式系统内存段的提交页）。稳态下该值常与 `Shared Usage` 相同；在设备挂起或部分页未提交时可低于 `Shared Usage`（开发板实测曾出现 `dwm` 的 `Shared Usage = 36.7 MB` 而 `Local Usage = 33.4 MB`，以及 `vlc` 的 `Shared Usage = 179.8 MB` 而 `Local Usage = 0.7 MB`）。
- `\GPU Non Local Adapter Memory(*)\Non Local Usage` 不存在（统一内存适配器无非本地段组）。

因此，性能计数器反映已提交的物理驻留量（`Commitment`），而 `D3DKMTQueryVideoMemoryInfo` 的 `CurrentUsage` 反映 `MakeResident` 按驱动上报段预算组记账的进程预算用量（`Usage`，对应 ETW `VidMmProcessUsageChange`）。

## 两趟查询

`QUERYSEGMENT4` 分两趟：

1. 首趟的判据是 `NbSegment == 0` 或 `pSegmentDescriptor == NULL`。驱动仅写 `NbSegment`，不修改分页缓冲三项，也不修改其它成员。
2. 第二趟把入参 `NbSegment` 当描述符槽数，把 `SegmentDescriptorStride` 当步长。步长为 0 时按 `sizeof(DXGK_SEGMENTDESCRIPTOR4)` 回填。
3. 写出的条数取 `min(要报的段数, 槽数)`；槽位不足时记一行 'W'，不越界。
4. 每条描述符只写 `min(Stride, sizeof(DXGK_SEGMENTDESCRIPTOR4))` 字节。

两趟用同一个判据算段数：驱动只报光圈段一个，首趟报的条数与第二趟写出的条数一致。`vop_mmu` 就绪位在 StartDevice 接管之后置起、设备拆除路径清 0，查询期间稳定。

## 段号与段集合

- 段号从 1 开始；0 是 `DXGK_SEGMENT_ID_INVALID`，31 是系统内存伪段。
- VidMm 的段集合位号是段号减 1：光圈段（段号 1）对应 `0x1`。
- 默认分配用 `PreferredSegment.SegmentId0 = 1`、读/写集合 `0x1`；驱逐集合为 0。
- 集合位号写错时，拒绝发生在 VidMm 建分配，驱动侧看不到失败，见[段](../../../external/dxgkrnl/paging-segments.md#段)。

## 页表与分页缓冲的段号

- `PageTableSegmentId` 与 `PagingProcessPageTableSegmentId` 都是 0：页表由 VidMm 从系统内存分配，更新模式是 `CPU_VIRTUAL`。
- 当页表段号指向一个没有报告的段时，MCDM 变体在 StartDevice 后蓝屏，Display 变体在 AddAdapter 被拒。因此段号选 0，不填 2。
- 分页缓冲的段号、大小与私有数据大小属于[GPU 页表与分页操作](../page-tables/README.md)。

## 依赖

- 依赖 `DxgkDdiQueryAdapterInfo` 在 PASSIVE 调用。
- 第 1 个段另外读 `vop_mmu` 就绪位与页表规划里的光圈 IOVA 基址；这两项在 StartDevice 接管之后确定，系统在设备启动返回之后才查询段。
- 被[分配与共享](../allocations/README.md)依赖：用段号 1 放默认分配。
- 被[GPU 页表与分页操作](../page-tables/README.md)依赖：用段号 0 放页表与分页缓冲。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 报一个合成的系统内存光圈段 | 全部内存来自系统内存；WDDM 2.0 要求一个光圈段 | 报一个没有后备的显存段 | 维护者决定 |
| `vop_mmu` 就绪后段长改 1 GiB、只报这一个段 | 光圈承载全部可上屏的分配，1 GiB 装得下 32 块 4K、达到直接翻转门槛；系统给的段内地址就是 IOVA | 保留 256 MiB | `docs/kmd/memory/scanout-segment/design.md` |
| `BaseAddress` 与 `CpuTranslatedAddress` 都填 0 | 未就绪时没有 GART，GPU 用页表映射，光圈只表示系统内存 | 实现 GART 或光圈映射表 | 维护者决定 |
| 就绪时 `BaseAddress` 报光圈 IOVA 基址 B，`CpuTranslatedAddress` 仍为 0 | 翻页写进 VOP2 的就是系统给的段内地址，不做换算；CPU 侧不按段地址访问 | 段基址报 0、驱动在翻页时加偏移 | `docs/external/dxgkrnl/flip-vsync.md` |
| 两趟共用同一份段数判据 | 首趟报多少，第二趟就写多少，避免截断 | 首趟固定返回 1，第二趟再追加 | 维护者决定 |
| 光圈段设待机与休眠保留位 | 段的内容在休眠映像里，系统逐出它就要在恢复时重建 | 不设保留位 | 代码 |
| 页表段号用 0 | 页表由 VidMm 从系统内存分配；只报光圈段一个，不填别的段号 | 按参考实现填别的段号 | 维护者决定 |
| `ApertureSegmentCommitLimit` 等于段 `CommitLimit` | 两个上限必须一致，VidMm 才按同一额度记账 | 能力报告保留 0 | 维护者决定 |
| 第 1 个段置 `LocalBudgetGroup`，不置 `ApplicationTarget` | 集成显卡由主光圈段承载应用分配，置位后本地预算组 `CurrentUsage` 统计本段驻留分配；`ApplicationTarget` 已标明弃用 | 不置预算组标志，或置已弃用的 `ApplicationTarget` | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/process-residency-budgets.md:15]`、`[SDK: shared/d3dkmddi.h:2582-2587]` |
