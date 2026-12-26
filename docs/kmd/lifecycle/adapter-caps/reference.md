# 适配器能力报告的对外接口与观测

本文件写每种查询类型的输入输出与应答、`DRIVERCAPS` 的字段取值、失败返回码、日志行与计数器。

## 1. 应答的类型

只有下表 16 种类型逐字段应答，按类型号索引。另有 2.9～3.2 新增的类型 34～46 按第 2.6 节回答：34、35 成功，36～46 返回不支持并写原因。共 29 种类型有专门回答。

| 类型号 | 名字 | 输入 | 输出 | 回什么 |
|---|---|---|---|---|
| 0 | `UMDRIVERPRIVATE` | 通常为 NULL | 20 字节头 + 载荷 | 无头时按 `VERSION` 回答；子类型见 2.4 节 |
| 1 | `DRIVERCAPS` | 无 | 584 字节（2.7 档）或 592 字节（2.9 档起） | 见第 3 节 |
| 6 | `NUMPOWERCOMPONENTS` | 无 | 4 字节 | 报告的视频电源组件数：开关 `VideoRtpm` 为 1 时为 1 + 视频节点数，其余为 0（见 2.7 节） |
| 7 | `POWERCOMPONENTINFO` | 4 字节（组件序） | 336 字节 | 该组件的 `DXGK_POWER_RUNTIME_COMPONENT`；报告的组件数为 0 时不支持（见 2.7 节） |
| 10 | `HISTORYBUFFERPRECISION` | 4 字节 | 4 字节 | `PrecisionBits = 0` |
| 11 | `QUERYSEGMENT4` | 4 字节 | 40 字节 | 两趟；段数 = 1（光圈段）；分页缓冲三项见 2.1 节 |
| 13 | `GPUMMUCAPS` | 4 字节 | 24 字节 | GpuMmu、`CPU_VIRTUAL`、48 位 VA、4 级页表 |
| 14 | `PAGETABLELEVELDESC` | 4 字节 | 20 字节 | 每级 9 位索引、4 KiB 表、页表段 0 |
| 15 | `PHYSICALADAPTERCAPS` | 4 字节 | 32 字节（2.6 是 24 字节） | 1、2 或 3 个执行节点（`NumExecutionNodes`，见 2.3 节）；句柄 = `StartDevice` 的 `DeviceHandle`；`VirtualCopyNodeIndex` 为 0 |
| 16 | `DISPLAY_DRIVERCAPS_EXTENSION` | 无 | 4 字节 | `GpuDisplay = 1` 时全 0 返回成功；否则不支持 |
| 20 | `DISPLAYID_DESCRIPTOR` | 4 字节 | 16 字节 | `Length = 0` 返回成功；目标不是上报的子设备返回参数错 |
| 24 | `NODEPERFDATA` | 4 字节 | 44 字节 | 频率 = 所选 GPU 时钟，单位 Hz |
| 25 | `ADAPTERPERFDATA` | 4 字节 | 53 字节 | `PowerStateOverride = 1`，其余为 0 |
| 26 | `ADAPTERPERFDATA_CAPS` | 4 字节 | 28 字节 | 全 0 |
| 27 | `GPUVERSION` | 无 | 128 字节 | `BiosVersion = "n/a"`、`GpuArchitecture = "RK3588 GPU (CSF)"` |
| 29 | `WDDMDEVICECAPS` | 4 字节 | 4 字节 | `WDDMVersion` 按编译级别取 `0x2700`～`0x3200` |

表外的类型号返回 `STATUS_NOT_SUPPORTED`，类型号进未知类型表。

三个性能数据结构的字节数由编译期断言固定为 44 / 53 / 28，与开发板上系统给的输出长度一致。

## 2. 逐类型的取值

### 2.1 `QUERYSEGMENT4`

段与页表格式写在别处，这里只列应答自身的三个值。

| 项 | 值 |
|---|---|
| 首趟判据 | `NbSegment == 0` 或 `pSegmentDescriptor == NULL`；只写 `NbSegment` |
| 描述符步长 | `SegmentDescriptorStride` 视为入参；入参 0 时按结构大小 96 字节并回填 |
| 槽位不足 | 按"要报的段数与槽位数取小"写，并记一行 `W` |

分页缓冲的段号、大小与私有区三项属于 `QUERYSEGMENT4` 的应答，取值见[GPU 页表与分页操作第 5 节](../../memory/page-tables/reference.md#分页缓冲与适配器能力)。段的标志位、基址与大小见[系统内存段](../../memory/system-segment/README.md)与[可扫描内存段](../../memory/scanout-segment/README.md)。

### 2.2 `GPUMMUCAPS` 与 `PAGETABLELEVELDESC`

| 字段 | 值 |
|---|---|
| `ReadOnlyMemorySupported` | 1（LPAE `AP[2]`） |
| `NoExecuteMemorySupported` | 1（LPAE `UXN\|PXN`） |
| `ZeroInPteSupported`、`DualPteSupported` | 0（只用 4 KiB 页） |
| `ExplicitPageTableInvalidation`、`InvalidTlbEntriesNotCached` | 0 |
| `CacheCoherentMemorySupported` | 0（`_CCA = 0`） |
| `PageTableUpdateRequireAddressSpaceIdle` | 0（可在用中改表再刷新） |
| `PageTableUpdateMode` | `DXGK_PAGETABLEUPDATE_CPU_VIRTUAL` |
| `VirtualAddressBitCount` | 48 |
| `PageTableLevelCount` | 4 |
| `PageTableIndexBitCount` | 9（四级相同） |

页表大小与对齐、页表段号、大页与 64 KiB 页支持都在两个结构的应答里，取值见[GPU 页表与分页操作第 5 节](../../memory/page-tables/reference.md#分页缓冲与适配器能力)。`LevelIndex` 以叶表为 0，取值不小于 4 时返回参数错。

### 2.3 `PHYSICALADAPTERCAPS`、`WDDMDEVICECAPS` 与两个固定值类型

| 字段 | 值 |
|---|---|
| `NumExecutionNodes` | `driver/video_hw.c` 的 `RkgVidNodes`：1；视频可用且硬件调度没有生效时为 2（节点 1 是视频解码 VDPU381），AV1 的上电链也完成时为 3（节点 2 是 AV1 解码 VDPU981），见[节点与上下文](../../../video/engine/nodes/design.md)。节点数由 `StartDevice` 在视频上电链之后经 `RkgVidNodesSet` 算一次，`StopDevice` 清零；`StartDevice` 之前一律回 1。与 `GpuEngineTopology.NbAsymetricProcessingNodes` 同一个来源，系统按这一处逐节点调用 `GetNodeMetadata` |
| `PagingNodeIndex` | 0 |
| `DxgkPhysicalAdapterHandle` | `StartDevice` 存下的 `DXGKRNL_INTERFACE::DeviceHandle` |
| `Flags.GpuMmuSupported`、`Flags.IoMmuSupported` | 1、0 |
| `VPRPagingNode` | 0 |
| `VirtualCopyNodeIndex` | 0 |
| `WDDMDEVICECAPS.WDDMVersion` | `RkgDdiLevelWddmVersion(RKG_DDI_LEVEL)`，缺省级别 30 报 `0x3000` |
| `NUMPOWERCOMPONENTS` | 报告的组件数（开关 `VideoRtpm` 为 1 时为 1 + 视频节点数，其余为 0；见 2.7 节） |
| `HISTORYBUFFERPRECISION.PrecisionBits` | 0（不采集 GPU 时间戳历史） |
| `GPUVERSION.BiosVersion`、`GpuArchitecture` | 常量串，不读硬件 |

`WDDMDEVICECAPS` 在 `StartDevice` 之前就到，只能用编译期常量应答。

`WDDMVersion` 是 `DXGKDDI_WDDMv2_7` 到 `DXGKDDI_WDDMv3_2` 五个枚举值之一；用户态读回的 `D3DKMT_DRIVERVERSION` 是另一套枚举（`KMT_DRIVERVERSION_WDDM_2_7` 等）。两者数值相同，含义不同，不要混用 [SDK: shared/d3dkmthk.h:1959]。

### 2.4 `UMDRIVERPRIVATE`

类型 0 回 20 字节头 + 子类型载荷，未带头时按 `VERSION` 回答。头的字段、三个子类型与各载荷大小见[适配器私有信息的对外接口](../../uapi/adapter-private-info/reference.md#请求与应答)；字段含义与用户态一侧的用法见[适配器私有信息](../../uapi/adapter-private-info/README.md)。

### 2.5 显示打开时的两项

| 项 | 内容 |
|---|---|
| `DISPLAY_DRIVERCAPS_EXTENSION` | 能力位全 0，与旧显示驱动相同；这个类型必须应答，否则系统无法创建显示相关对象 |
| `DISPLAYID_DESCRIPTOR` | 对上报的子设备回 `Length = 0`；`TargetId` 与子设备 UID 同号 |

`GpuDisplay = 0` 时两项都返回不支持，其余类型的应答逐项不变。

### 2.6 2.9～3.2 的新类型 34～46

系统在 2.9 以后新增了这张表里的类型。回答方式由一个纯函数按类型与编译级别给出，主机单测 `H38` 用同一份函数判。

| 类型号 | 名字 | 引入 | 输出 | 回答与原因 |
|---|---|---|---|---|
| 34 | `PHYSICAL_MEMORY_CAPS` | 2.9 | 8 字节 | 成功；`HighestVisibleAddress` = 2^40 − 1。GPU 物理地址 40 位 |
| 35 | `IOMMU_CAPS` | 2.9 | 4 字节 | 成功，能力位全 0：不做 IOMMU 隔离、DMA 重映射与 GPU VA IOMMU |
| 36 | `HARDWARERESERVEDRANGES2` | 3.1 | 按系统给 | 不支持：本驱动不报保留内存范围，与 22 号类型相同 |
| 37 | `NATIVE_FENCE_CAPS` | 3.1 | 按系统给 | 不支持：原生栅栏未实现 |
| 38 | `USERMODESUBMISSION_CAPS` | 3.1 | 按系统给 | 不支持：用户态直接提交没有握手，门铃未实现 |
| 39 | `DIRTYBITTRACKINGCAPS` | 3.2 | 按系统给 | 不支持：页式显存管理与脏位跟踪未实现 |
| 40 | `DIRTYBITTRACKINGSEGMENTCAPS` | 3.2 | 按系统给 | 不支持：逐段的脏位跟踪未实现 |
| 41 | `SCATTER_RESERVE` | 3.2 | 按系统给 | 不支持：分散保留属于页式显存管理 |
| 42 | `QUERYPAGINGBUFFERINFO` | 3.2 | 按系统给 | 不支持：页式显存管理未实现；分页缓冲的三项由 `QUERYSEGMENT4` 报 |
| 43 | `QUERYSEGMENTCOUNT` | 3.2 | 按系统给 | 不支持：GPU 分区未实现；段数由 `QUERYSEGMENT4` 报 |
| 44 | `QUERYSEGMENT5` | 3.2 | 按系统给 | 不支持：GPU 分区未实现；段由 `QUERYSEGMENT4` 报 |
| 45 | `QUERYMMUCOUNT` | 3.2 | 按系统给 | 不支持：GPU 分区与按进程的 MMU 未实现 |
| 46 | `QUERYMMUS` | 3.2 | 按系统给 | 不支持：GPU 分区与 MMU 描述未实现 |

- 类型 33、47、48 不在表里，仍按未知类型处理并计入未知表。47 在开发板上被 3.2 系统查询过一次，`in 0 out 4`。
- 编译级别低于类型的引入级别时，这个类型号在那一档的头文件里没有名字，按未知类型处理。返回码与更低的档相同，都返回 `STATUS_NOT_SUPPORTED`，差别只在是否进未知表，供上板按级别二分。
- 34、35 的输出不足结构大小时返回 `STATUS_BUFFER_TOO_SMALL`；36～46 不读入参，直接返回 `STATUS_NOT_SUPPORTED`。
- 回答方式、原因文字与两个结构大小只在 `driver/ddilevel.h` 写一份；`driver/qai.c` 用 `C_ASSERT` 把头文件里的枚举名与结构大小各核一次。

### 2.7 `NUMPOWERCOMPONENTS` 与 `POWERCOMPONENTINFO`

两个类型回答视频节点的运行时电源组件，取值见[运行时电源的参考](../../../video/platform/runtime-power/reference.md)。开关 `VideoRtpm` 在启动设备时读一次（见[注册表值](../../diagnostics/registry/reference.md)）。

| 项 | 内容 |
|---|---|
| 组件表 | 与节点表在同一处、同一次建立（`RkgVidNodesSet`）：组件 0 是节点 0（只有 F0，标志 0），其后每个视频节点一个组件（F0、F1，标志 `0x6`）。开关为 1 时报告这张表，为 2 时表照建但不报告，为 0 时一个组件都不建 |
| 类型 6 的输出 | 报告的组件数（`UINT`）。`StartDevice` 之前与 `StopDevice` 之后节点表没有建，回答 0 |
| 类型 7 的输入 | 组件序（`UINT`）；不足 4 字节或组件序不小于报告的组件数时返回 `STATUS_INVALID_PARAMETER`，写一行 `W` 带入参长度、组件序与组件数 |
| 类型 7 的输出 | `StateCount`、`States`、`ComponentMapping`（引擎类型与节点序）、`Flags`、`ComponentGuid`、`ComponentName`、`ProviderCount = 0`；不足 336 字节时返回 `STATUS_BUFFER_TOO_SMALL` |
| 报告的组件数为 0 | 类型 6 回 0；类型 7 落到未知类型，返回 `STATUS_NOT_SUPPORTED`，类型号进未知表。与没有运行时电源时逐笔相同 |

`DXGK_POWER_RUNTIME_COMPONENT` 的大小（336）与八个成员的偏移、`DXGK_MAX_F_STATES`、`DXGK_POWER_COMPONENT_NAME_SIZE`、`DXGK_MAX_POWER_COMPONENT_PROVIDERS` 的值由 `driver/qai.c` 的 `C_ASSERT` 固定。开关、组件名、GUID 与两种查询的日志行见[运行时电源的参考](../../../video/platform/runtime-power/reference.md)，组件为何与节点一一对应见[运行时电源的设计](../../../video/platform/runtime-power/design.md)。

## 3. `DRIVERCAPS` 的字段

| 字段 | 值 |
|---|---|
| `HighestAcceptableAddress` | 0xFFFFFFFFFF（GPU 物理地址 40 位） |
| `MaxAllocationListSlotId` | 0（无分配列表，虚拟寻址） |
| `ApertureSegmentCommitLimit` | 256 MiB（`vop_mmu` 未就绪）、1 GiB（就绪，与段描述的 `CommitLimit` 同值） |
| `InterruptMessageNumber` | 0（线中断） |
| `NumberOfSwizzlingRanges` | 0 |
| `SchedulingCaps` | `MultiEngineAware`、`PreemptionAware`、`LowIrqlPreemptCommand` 为 1，其余为 0 |
| `MemoryManagementCaps` | `VirtualAddressingSupported`、`GpuMmuSupported`、`CrossAdapterResource` 为 1；`IoMmuSupported`、`DedicatedPagingEngine` 为 0；`PagingNode = 0` |
| `MemoryManagementCaps.CrossAdapterResource` | 1（WDDM 1.3 起有效）。系统把它合成用户态查询 22 的 `SupportCrossAdapterResource`（位 5）；HLK 的 `WDDM2.4 Mandatory Caps` 在 `SupportContextlessPresent` 之后检查这一位 |
| `MemoryManagementCaps.ParavirtualizationSupported` | 开关 `GpuPv` 未设或非 0 时为 1（缺省 1），写 0 为 0 |
| `MemoryManagementCaps.SectionBackedPrimary` | `GpuDisplay = 1` 且 `vop_mmu` 就绪时为 1，其余为 0（只计算变体为 0） |
| `GpuEngineTopology.NbAsymetricProcessingNodes` | 1；视频可用且硬件调度没有生效时为 2（节点 1 是视频解码，见[节点与上下文](../../../video/engine/nodes/design.md)） |
| `WDDMVersion` | 按编译级别取 `0x2700`～`0x3200` |
| `PreemptionCaps` | 200（图元边界、dispatch 边界） |
| `SupportNonVGA` | 1 |
| `SupportPerEngineTDR` | 1 |
| `SupportRuntimePowerManagement` | 报告的组件数非 0 时为 1（开关 `VideoRtpm` 为 1 且至少有一个视频节点），其余为 0 |
| `InternalGpuVirtualAddressRangeStart`、`End` | 2^47 与 2^48 |
| `MiscCaps.ComputeOnly` | 只计算变体为 1；显示变体为 0 |
| `MiscCaps.SupportContextlessPresent` | 挂 `DxgkDdiPresent` 的变体为 1；只计算变体为 0（不挂呈现 DDI） |
| `MiscCaps.IndependentVidPnVSyncControl` | 0（不挂 `DxgkDdiControlInterrupt3`，这一位必须为 0） |
| `MiscCaps.DisplayableSupport` | 3.0 档起，显示打开、`vop_mmu` 就绪（光圈段可用）且开关 `Displayable` 非 0 时为 1，否则为 0 |
| `MiscCaps.CursorDoesNotSupportXorBlendWithMultiPlaneOverlay` | 3.2 档起，报告硬件光标（`HwCursor` 非 0 且光标图层已绑上）时为 1，否则为 0；同档的 `NoHybridDiscreteDListDllMuxSupport` 见第 4 节 |
| `FlipCaps.FlipOnVSyncMmIo` | 显示变体为 1；只计算变体置 0 |
| `SupportSmoothRotation` | `GpuDisplay = 1` 时为 1 |
| `PresentationCaps.NoScreenToScreenBlt`、`NoOverlapScreenBlt`、`DriverSupportsCddDwmInterop` | `GpuDisplay = 1` 时都为 1 |
| `SupportDirectFlip` | `GpuDisplay = 1` 且 `vop_mmu` 就绪（光圈段可用）时为 1 |
| `SupportMultiPlaneOverlay` | `GpuDisplay = 1`、开关 `Mpo` 非 0，且至少一个口的池有两个平面时为 1 |
| `MaxOverlayPlanes` | 同上，取两个口池平面数的最大值（含桌面那一层） |

- 表里没列的成员为 0。
- 调度能力位与抢占粒度的含义见[抢占的能力报告](../../scheduling/preemption/reference.md#能力报告)。
- `FlipOnVSyncMmIo` 是系统的强制项，见[适配器启动与显示能力查询](../../../external/dxgkrnl/adapter-startup.md#FlipOnVSyncMmIo%20必须置位)。
- `SupportRuntimePowerManagement` 的取值与为假时的效果见[运行时电源管理](../../power/runtime-pm/README.md)与[运行时电源的参考](../../../video/platform/runtime-power/reference.md)。

## 4. WDDM 1.3～3.0 新增能力位的逐位核对

板上报的接口级别是 3.0。1.3 到 3.0 之间 `DXGK_DRIVERCAPS` 与它的子结构新增了下面这些位与字段 [SDK: shared/d3dkmddi.h:2467-2478、:2507-2508、:2276-2284]。逐位列出本驱动的取值与原因，供换级别或加特性时对照。

| 位或字段 | 引入 | 本驱动 | 原因 |
|---|---|---|---|
| `MiscCaps.SupportContextlessPresent` | 2.4 | 实现了 `DxgkDdiPresent` 的变体为 1，只计算变体为 0（HLK 是否豁免 `ComputeOnly` 适配器未验证） | HLK 的失败原文要求这一位为 1；呈现路径不依赖上下文（见 [design.md](design.md#无上下文呈现supportcontextlesspresent)） |
| `MiscCaps.Detachable` | 2.4 | 0 | 板载 GPU，不可热插拔 |
| `MiscCaps.VirtualGpuOnly` | 2.5 | 0 | 本适配器给宿主机上的应用用，不是只给虚拟机用 |
| `MiscCaps.ComputeOnly` | 2.6 | 只计算变体为 1 | MCDM 的声明，INF 用 `ComputeAccelerator` 类，见[构建变体](../build-variants/README.md) |
| `MiscCaps.IndependentVidPnVSyncControl` | 2.7 | 0 | 不挂 `DxgkDdiControlInterrupt3`；置 1 时系统在适配器初始化让本驱动失败 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_controlinterrupt3] |
| `MiscCaps.NoHybridDiscreteDListDllSupport` | 2.8 | 0 | 只对混合系统的独显有意义，本板是集成 GPU |
| `MaxHwQueuedFlips`、`HwQueuedFlipCaps` | 2.9 | 声明时 `MaxHwQueuedFlips` 报 8，否则报 0；`HwQueuedFlipCaps` 恒全 0 | 声明要求级别不低于 3.0、开关 `HwFlipQueue` = 1、硬件调度生效、系统允许 `HWFLIPQUEUE`、适配器报多平面叠加、有显示上下文，见[硬件翻转队列的能力与握手](../../../display/scanout/hw-flip-queue/design.md#DSP-SCAN-HWFQ-CAP%20能力与握手)；`HwQueuedFlipCaps` 留给系统用 |
| `MiscCaps.DisplayableSupport` | 3.0 | 显示打开、`vop_mmu` 就绪（光圈段可用）、开关 `Displayable` 非 0 时为 1 | 见 design.md 的可显示分配一节 |
| `MemoryManagementCaps.CrossAdapterResource` | 1.3 | 1 | 跨适配器资源由系统与 VidMm 建，本驱动按普通共享分配收下；HLK 的 `WDDM2.4 Mandatory Caps` 要求这一位为 1（见第 4 节末条） |
| `MemoryManagementCaps.IoMmuSecureModeSupported` | 2.4 | 0 | 没有 IOMMU，不做 DMA 重映射 |
| `MemoryManagementCaps.DisableSelfRefreshVRAMInS3` | 2.4 | 0 | 显存不自刷新，进 S3 前仍然断电 |
| `MemoryManagementCaps.IoMmuSecureModeRequired` | 2.7 | 0 | 同上：不支持 IOMMU 就不要求安全模式 |
| `MemoryManagementCaps.MapAperture2Supported` | 2.9 | 0 | 只有一个光圈段，没有第二段可映射 |
| `MemoryManagementCaps.CrossAdapterResourceTexture`、`CrossAdapterResourceScanout` | 2.9 | 0 | 不做跨适配器的纹理与扫描资源 |

- 上表只覆盖到 3.0。以下五位不属于所报的 30 档：`DXGK_VIDSCHCAPS` 的 `NativeGpuFence` 与 `OptimizedNativeFenceSignaledInterrupt`、`DXGK_VIDMMCAPS` 的 `AlwaysPoweredVRAM` 是 3.1 档的字段，`MiscCaps` 的 `NoHybridDiscreteDListDllMuxSupport` 与 `CursorDoesNotSupportXorBlendWithMultiPlaneOverlay` 是 3.2 档的字段；头文件在这几档以下把这些位计入 `Reserved` [SDK: shared/d3dkmddi.h:2018-2023、:2285-2286、:2479-2484]，`driver/qai.c` 也只在 `RKG_DDI_LEVEL >= 32` 时写后两位（光标那一位写在报硬件光标的分支里）。因此本包的 `DRIVERCAPS` 里没有这五位，系统读不到。
- 报到 3.1 档时：两位原生栅栏位与 `AlwaysPoweredVRAM` 都报 0——原生栅栏没有实现，显存不常供电。
- 报到 3.2 档时：`NoHybridDiscreteDListDllMuxSupport` 报 0（本板不是混合系统）。`CursorDoesNotSupportXorBlendWithMultiPlaneOverlay` 的方向相反：它是"不支持"位，取 1 才表示光标不做与多平面叠加的异或混色。本板的硬件光标把单色、彩色与带掩码彩色三种像素都转成预乘 ARGB 再混合，单色格式 AND 1、XOR 1 的反色与带掩码彩色的异或都做不出来（见[光标图层的能力表](../../../display/scanout/cursor/design.md)）。`RkgQaiDriverCaps` 因此在报告硬件光标的同一个分支里按光标能力报 1：判据与 `PointerCaps` 相同，`HwCursor` 非 0 且光标图层已绑上。没报硬件光标时（`HwCursor = 0`、图层没绑上，或显示没开、只计算变体）这一位保持 0——那时光标由系统画，不受本驱动这条路径的限制 [推断]。有关的取舍见 [design.md](design.md#光标不做与多平面叠加的异或混色cursordoesnotsupportxorblendwithmultiplaneoverlay)。31、32 档的包未在开发板上运行。
- 无上下文呈现这一位的驱动侧约定与现状对照见 [design.md](design.md#无上下文呈现supportcontextlesspresent)。
- 跨适配器资源这一位的查询链路与取舍见 [design.md](design.md#跨适配器资源crossadapterresource)。
- HLK 的 `WDDM2.4 Mandatory Caps` 两轮各失败一处（开发板实测）：第一轮在 `main.cpp` 第 65 行判 `SupportContextlessPresent` 为 0；第二轮这一项已作为 `Msg` 通过，改在 `main.cpp` 第 69 行判 `SupportCrossAdapterResource` 为 0，失败值 `0xc0000001`。两处对应的驱动侧字段分别是 `MiscCaps` 位 0 与 `MemoryManagementCaps` 位 4；上表是驱动侧自查与这两轮的结论。

## 5. 失败返回码

| 情况 | 返回 |
|---|---|
| 适配器句柄或参数包为 NULL | `STATUS_INVALID_PARAMETER` |
| 需要输入的类型，输入为 NULL 或不足结构大小 | `STATUS_INVALID_PARAMETER` |
| 输出小于结构大小 | `STATUS_BUFFER_TOO_SMALL` |
| `DISPLAYID_DESCRIPTOR` 输出不足 | `STATUS_BUFFER_TOO_SMALL`（不是参数错） |
| 24/25/26 的输入值为非 0 | `STATUS_INVALID_PARAMETER` |
| `POWERCOMPONENTINFO` 的入参不足 4 字节或组件序越界 | `STATUS_INVALID_PARAMETER` |
| `POWERCOMPONENTINFO` 的输出不足 336 字节 | `STATUS_BUFFER_TOO_SMALL` |
| 报告的组件数为 0 时的 `POWERCOMPONENTINFO` | `STATUS_NOT_SUPPORTED` |
| 未列出的类型 | `STATUS_NOT_SUPPORTED` |
| `StartDevice` 之前查询 `PHYSICALADAPTERCAPS` | `STATUS_DEVICE_NOT_READY` |
| `StartDevice` 之前查询 `DEVICE_INFO` 或 `DEV_QUERY` 子类型 | `STATUS_DEVICE_NOT_READY` |
| `UMDRIVERPRIVATE` 头不合法 | `STATUS_INVALID_PARAMETER` |
| `QUERYSEGMENT4`、`GPUMMUCAPS` 等的适配器序号非 0 | `STATUS_INVALID_PARAMETER` |

系统对其中哪几项容忍，见 [platform.md](platform.md)。

## 6. 日志行

每种（类型，状态码，细分）的第一次调用记一行，之后只计数（次数在 `Diag.Qai`）；细分是 `QUERYSEGMENT4` 的首趟与第二趟、`UMDRIVERPRIVATE` 的子类型。格式固定。

```
I qai: type 1 (DRIVERCAPS) in 0 out 584 -> 0x00000000
```

- `QUERYSEGMENT4` 另记一行首趟或第二趟，带段数、步长与分页缓冲三项。
- `DRIVERCAPS` 另记一行，带抢占粒度、三个能力字（`presentation caps`、`flip caps`、`misc caps`）、直接翻转两项与 `displayable`。`misc caps` 是 `MiscCaps` 的 32 位取值，位 0 是 `SupportContextlessPresent`。
- `UMDRIVERPRIVATE` 另记一行子类型、魔数、载荷长度与启动状态。
- 24/25/26 失败时另记输入原值。
- `POWERCOMPONENTINFO` 的两种入参拒绝各记一行 `W`，带组件序、入参长度与报告的组件数，之后只计数；同一原因只写第一次。
- `NUMPOWERCOMPONENTS` 的回答随开关变化，回答值在每次启动设备的一行 `video: rtpm: ...` 里写出，本类型的调用行不重复写。
- 状态非成功时再记一行 `W`，带类型号与名字。
- 34～46 例外：第一次被查询时写一行带类型名、入出大小、回答与原因，之后只计数，不再每调记一行。
- 成功的 24/25/26 只记第 1 次和每第 256 次，因为系统反复轮询，见[询问的时机](../../../external/dxgkrnl/adapter-startup.md#询问的时机)。
- 虚拟机发来的查询另记一行，每种类型只记第一次。

开发板实例：

```
I qai: type 15 (PHYSICALADAPTERCAPS) in 4 out 24 -> 0x00000000
I qai: type 47 (64BITONLYCAPS) in 0 out 4 -> 0xc00000bb
I qai:   QUERYSEGMENT4 second pass (NbSegment in 1, descriptors FFFFFB8EA3FFFDA8): stride 104 -> 104 (descriptor 96 bytes), NbSegment out 1, paging buffer segment 0 size 4096 private 65536
```

日志的落地、轮转与 `I`/`W` 等级见[内核日志](../../diagnostics/kernel-log/README.md)。

## 7. 计数器

| 计数 | 含义 |
|---|---|
| `Diag.Qai[类型号]` | 每个类型被查询了几次；表有 64 个槽 |
| `Diag.Qai[34]`～`[46]` | 2.9～3.2 的新类型被查询了几次；识别后不进未知表，第一次被查询另写一行日志 |
| 未知类型表 | 类型号不小于 64 的查询，以及应答为不支持的已知类型；最多 8 项 |
| `Diag.Ddi[QUERYADAPTERINFO]` | 本 DDI 被调用总次数 |

两个表经诊断 Escape `0xE01` 读出，字段与工具见[计数器与故障注入](../../diagnostics/counters-fault-injection/README.md)。

## 8. 影响应答的开关

本模块自己不读注册表。影响应答的三处状态由其它模块写好，放在 `GPU_DEVICE` 与 `RKG_DISP` 里。

| 状态 | 影响哪个应答 | 谁写 |
|---|---|---|
| 所选 GPU 时钟 `GpuClockMhz` | 24 的频率与最大频率 | 上电选频时写，切换 D0 时可改 |
| 显示开关 `GpuDisplay` | 16、20 两项是否应答；`SupportSmoothRotation`、`PresentationCaps`、`SupportDirectFlip` | `StartDevice` |
| 可显示分配开关 `Displayable` | `MiscCaps.DisplayableSupport`（与 `GpuDisplay`、`vop_mmu` 就绪即光圈段可用一起判） | 显示上下文建立时读一次，缺省 1；改后要重启 GPU 设备 |
| 多平面叠加开关 `Mpo` 与两个口的池 | `SupportMultiPlaneOverlay`、`MaxOverlayPlanes` | 显示上下文建立时读开关；`DRIVERCAPS` 时按层序与归属现算两个口的池 |
| 开关 `GpuPv` | `MemoryManagementCaps.ParavirtualizationSupported` | `StartDevice` 读一次 |
| 开关 `VideoRtpm` | 6 与 7 两种查询的回答、`SupportRuntimePowerManagement` | `StartDevice` 的 `RkgVidNodesSet` 读一次；改后要重启 GPU 设备 |

选频的档次与注册表开关见[运行频率](../../power/clock-rate/README.md)。
