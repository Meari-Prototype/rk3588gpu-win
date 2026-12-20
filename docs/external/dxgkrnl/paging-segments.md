# 分页、段与 GPU 地址

- 文档号：`EXT-DXG-PAGE`。

本文件写段、光圈映射、分配、已有系统内存堆、分页包、驻留、页表项、预留区与让出分配的系统规则。反汇编的映像版本见 [README](README.md#映像版本)，依据写明相关函数。

## 段

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 只报告一个 aperture 段 | WDDM 2.0 及以上的适配器 | 要求报告恰好一个 aperture 段。系统内存段是隐式的 0 号段 | 报告一个 aperture 段。把分配放进系统内存要用 aperture 的段号，不是 31 号伪段。报告了 aperture 段就要能应答光圈段的映射操作 | `—` |
| 光圈段的提交额度 | `DRIVERCAPS.ApertureSegmentCommitLimit` | VidMm 按它限制这个段能提交的量 | 与段描述符的 `CommitLimit` 报告同一个值。本驱动两处同值：`vop_mmu` 未就绪时 256 MiB，就绪时 1 GiB | `[SDK: d3dkmddi.h 的 DXGK_DRIVERCAPS.ApertureSegmentCommitLimit]` |
| 段描述符的提交协议 | 查询 `QUERYSEGMENT4` | 分两趟：首趟只让驱动写 `NbSegment`；第二趟的 `NbSegment` 是槽数，`SegmentDescriptorStride` 是入参也是出参 | 首趟不写其它成员；第二趟写出的条数不超过槽数，超出结构的部分不写 | 开发板实测 |
| 段集合的位号 | 分配里报告的读、写段集合 | dxgmms2 的 `VerifySegmentSet` 先用有效掩码 `(1 << 段数) − 1` 过一遍，再按位取段数组。位 i 对应第 i 个段描述符，也就是段号 i + 1 | 光圈段（段 1）的位是 `0x1`。按段号本身填会指到不存在的段 | `—` |
| 段数可能多一段 | 同上 | VidMm 在驱动报告的段数之外可能再加一段自己用的，有效掩码随之变宽 | 位号仍按驱动报告的段计算。多出来的那一位不要用 | `[推断]` |
| 驱逐集合为 0 | 分配报告的 `EvictionSegmentSet` | 0 表示不用该段做驱逐移动 | 报告 0。不要用读集合顶替 | 开发板实测 |
| 页表段号 | `PAGETABLELEVELDESC.PageTableSegmentId` | 段号必须指向已报告的段。只报告一个段时填 2 不成立 | 页表由 VidMm 从系统内存分配时填 0 | 开发板实测 |

- 页表段号填错有两种表现：MCDM 变体在 StartDevice 成功后蓝屏，Display 变体在 AddAdapter 被拒。
- 段集合填错时，拒绝发生在 VidMm 的 `CreateVidMmAllocations`。驱动的 Create 与 Open 都成功，用户态才取得 `0xC000000D`（开发板实测）。

### GpuMmu 主表面的放段与光圈映射

GPU 渲染 VA、VidMm 内部段号、翻页 DDI 的段地址各有独立用途。ETW 的 `AdapterAllocation.PreferredSegment` 表示创建时的首选段，实际换入须与 `ReportSegment`、`PagingOpSysmemCommit` 和对应设备分配的 `PageInAllocation` 核对。

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 适配器启用隐式段，候选是光圈段，分配未置 `AccessedPhysically`，进入隐式段改选分支 | VidMm 改用隐式系统内存段。开发板实测三块 `ManagedPrimary` 的首选光圈段带 `DirectFlip`，实际换入隐式段，只有渲染页表更新 | 由 GPU VA 访问系统内存。主表面的扫描路径须有已验证的段地址来源 | dxgmms2 的 `VIDMM_PHYSICAL_ADAPTER::CreatePhysicalAllocation`、`PageInAllocation` 和 `VIDMM_SYSMEM_SEGMENT::CommitResource`；开发板实测 |
| 系统内存分配有渲染引擎物理访问需求，置 `AccessedPhysically` 且放入光圈 | VidMm 在驻留期间为它占用光圈范围，光圈提交经 `MapApertureRange` 和 `MapVideoApertureSegment` 下发映射 | 按渲染引擎的实际寻址方式置位。根据分页包提供的页和范围建表、解除映射 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-segments.md:47-68]`；dxgmms2 的 `VIDMM_APERTURE_SEGMENT::CommitResource` |
| WDDM IoMmu 模型的主表面即将显示 | WDK 规定 VidMm 在显示前把它映入光圈 | 实现系统管理的 CPU/GPU 共享地址空间与 PASID 契约，使显示控制器可访问光圈地址 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/iommu-model.md:19-36]` |
| 适配器按 WDDM DMA remapping 契约使用逻辑地址光圈映射 | 适用的映射经 `MAP_APERTURE_SEGMENT2` 交出逻辑地址，`AccessedPhysically` 是该操作的分配条件 | 按 `MapAperture2Supported`、ADL 和 DMA 地址契约实现。需要 CPU 访问时按文档请求 `MapApertureCpuVisible` | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/iommu-dma-remapping.md:72、:113-131]` |
| 需要从翻页事件确认显示地址 | `MMIOFlipMultiPlaneOverlay` 带 `FlipToDriverAllocation`、`FlipToSegmentId`、`FlipToPhysicalAddress`。开发板实测隐式段的翻页字段为段号 0、地址 0 | 用翻页事件、驱动句柄和 present ID 对齐。0/0 时没有可编程的光圈扫描地址 | dxgmms2 的 `VIDMM_PHYSICAL_ADAPTER::GetAllocationPhysicalAddress` 和 `VidSchiBindFlipPhysicalAddress`；开发板实测 |

将显示控制器的私有 IOMMU 用作光圈页表，需要 VidMm 为相关分配实际提供映射和扫描地址。内存段可提供稳定的扫描段地址，段内容由分页操作搬入、搬出。[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-segments.md:24-35]

## 分配

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 建分配的四个步骤 | 用户态建分配 | `CreateAllocationObjects` → `CreateDriverAllocations`（调驱动的 CreateAllocation）→ `OpenAllocations` → `CreateVidMmAllocations` | 驱动返回成功不代表 VidMm 接受。段集合、首选段、标志的错误要到第四步才暴露 | 开发板实测 |
| 取回分配句柄 | 驱动要按系统传入的 `hAllocation` 找回自己的对象 | `DxgkCbGetHandleData` 对 WDDM ≥ 2.0 的适配器，在 `GraphicsDrivers\WDDM2LockManagement` 非 0 时返回 NULL，并记 triage「WDDM2 driver calls WDDM1.x DDI!」。该值缺省为 1。实现选择在 dxgkrnl 的 `DxgGetHandleDataCB` 与 `DXGGLOBAL::Initialize` | 用 `DxgkCbAcquireHandleData` 与 `DxgkCbReleaseHandleData`，成对、同一个 `Type`，不要跨 DDI 保留 | `—` |
| 不能跨 DDI 持有 | 同上 | Acquire 成功时持有分配对象的 rundown 保护（`DxgkAcquireHandleDataCB`、`DxgkReleaseHandleDataCB`）。系统销毁分配时要等它 | 取得要的数据就 Release，不要保留 | `—` |
| `DeviceSpecific` 的取值 | Open 里取自己的对象 | `DxgGetHandleDataCB` 里 0 取分配对象记下的驱动句柄，即驱动在 CreateAllocation 返回的 `hAllocation`。1 取另一个字段，那是 Open 之后才写的 `hDeviceSpecificAllocation` | 用 0。1 那条在 Open 期间还是 0 | `—` |
| 保留字段的组合 | 分配同时置 `PermanentSysMem`、`CpuVisible` 与共享类位（`Flags` 位 29～31） | VidMm 返回 `0xC000000D`，triage 是「Shareable, ManagedPrimary and Primary can't be specified in combination with PermanentSysMem」 | 资源类分配不报告 `PermanentSysMem` | 开发板实测 |
| 私有数据查询两趟 | 建含私有数据的分配 | 第一次 `pAllocationPrivateDriverData` 是 NULL，只查询大小；第二次包含缓冲。同一份数据随后原样传给 `CreateAllocation` | 第一次只返回大小，第二次按大小写满。两趟报告的大小要一致 | `—` |
| aperture 段的可见性 | 段含 `Aperture`，分配的 `FlagsWddm2.CpuVisible` 为 0 | 驱动 Create 与 Open 都成功后，系统自己 Close 再 Destroy，用户态得到 `0xC000000D` | aperture 段里的分配报告 `CpuVisible = 1` | 开发板实测 |
| `CreateShared` 的伴随标志 | 共享分配 | `CreateShared` 必含 `CreateResource`，驱动的可见差别只在 `DXGK_CREATEALLOCATIONFLAGS.Resource` | 按 `Resource` 区分资源类分配 | 开发板实测 |
| 标准分配含资源标志 | 显示栈建标准分配 | 标准分配的 `CreateAllocation` 含 `Flags.Resource = 1`。板上只在类型 2（影子表面）观察到，类型 1、3、4 未验证 | 按 `Flags.Resource` 识别资源级私有数据 | 开发板实测 |
| 驻留地址的两个字段 | 收 `NOTIFY_RESIDENCY` | `DXGK_PHYSICAL_ADDRESS` 把段号与段内偏移分开放：`SegmentId` 与 `SegmentOffset` | 偏移按段内口径解释。离开段号，偏移没有意义 | `—` |
| 描述分配 | Present 之前，或建资源类分配 | `DXGCONTEXT::Present` 里三处调 `DdiDescribeAllocation`。第三次失败一律返回 `0xC000000D`；成功后取描述的宽高与 VidPn 源当前模式比，不等返回 `0xC01E0005` | 能描述主表面类分配与可能作为 Present 源的分配；描述要与提交模式一致 | `—` |

- 描述失败就到不了 `DxgkDdiPresent`。三处调用都在它之前。
- 前两处把驱动的 `NTSTATUS` 原样返回，第三处一律返回 `0xC000000D`。

### 从已有系统内存打开 D3D12 堆

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 应用调 `OpenExistingHeapFromAddress` | D3D12Core 检查已有堆支持、分配起始地址、提交状态、保护与区域大小。通过后用 `D3DKMT_STANDARDALLOCATIONTYPE_EXISTINGHEAP` 申请跨适配器标准分配 | 保持可访问、已提交的后备区域及跨适配器堆所需的基础支持 | `[SDK: d3dkmthk.h:1514-1549]`；D3D12Core 的地址校验及标准分配调用；`[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device3-openexistingheapfromaddress]` |
| KMD 收到已有堆的标准分配查询 | 开发板实测 `StandardAllocationType=4`、`GdiType=7`、`Width=65536`、`Height=1`、`Format=0`。类型 7 是 `D3DKMDT_GDISURFACE_TEXTURE_CROSSADAPTER`。dxgkrnl 先询问私有数据大小，首轮失败会原样返回 `NTSTATUS`；D3D12Core 把 `STATUS_INVALID_PARAMETER` 转为 `E_INVALIDARG` | 按字节描述处理这类标准分配，正确回答大小及私有数据。图像尺寸和像素格式校验适用于普通图像 | `[SDK: d3dkmdt.h:1274-1284、:1380-1399]`；dxgkrnl 的 `DXGDEVICE::CreateStandardAllocation`；开发板实测 |
| 创建 DDI 采用 `ExistingSysMem` 后备 | VidMm 使用当前进程中页对齐、整页长度的已有范围，锁定语义与常驻系统内存相同 | 按实际缓存属性报告 `Cached`，并满足 `CpuVisible` 要求。`PermanentSysMem`、`Protected`、`ExistingKernelSysMem` 与 `ExistingSysMem` 互斥 | `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_allocationinfoflags_wddm2_0.md:69-95]` |
| DRED 建立自动面包屑缓冲 | D3D12Core 经同一个已有堆入口创建自动缓冲的堆。已有堆调用失败时退出该构造 | 保持后备在设备移除后仍可供 CPU 读取。验证时分别核对有无建成缓冲、录制写入和移除后的链表 | D3D12Core 对 `ID3D12Device3::OpenExistingHeapFromAddress` 的调用；`[参考: ext-src/DirectX-Specs/d3d/DeviceRemovedExtendedData.md:26-40]` |

## 用户态的 GPU 地址与 CPU 映射

用户态经 D3DKMT 管分配的 GPU 地址与 CPU 映射。D3D 用户态驱动与 Vulkan 驱动的 Windows 后端共用这些规则。

| 规则 | 条件 | 系统的行为 | 对用户态的要求 | 依据 |
|---|---|---|---|---|
| 指定地址映射 | `D3DDDI_MAPGPUVIRTUALADDRESS.BaseAddress` 非 0 | 按指定地址映射，返回的 `VirtualAddress` 等于请求值。板上验证：指定 BaseAddress 与页子区间被接受，GPU 经该地址访问正确 | 用户态自己保证地址不越界、不与别的映射冲突 | `[SDK: d3dukmdt.h:1595-1604]` |
| 让系统选址 | `BaseAddress = 0` | VidMm 自己选址并回填 `VirtualAddress`。同一 allocation 可以映射到多个 VA。VidMm 自动选址不限于 [0x10000, 1 GiB)，会落进同进程里其它设备没预留的空洞。板上证据（`vkswap` 进程）：同一进程里有 WSI 建的 D3D11 设备（内核设备 `FFFFE401365CDA30`）和 Vulkan 逻辑设备；D3D 用户态驱动按 `BaseAddress = 0` 映射，VidMm 把它的 11 块小分配放进 0xFFF00000～0xFFF1C000。这一段在 1 GiB 以上，是 Vulkan 自管地址堆尚未用到的空洞；Vulkan 的堆从高往低分到 0xFFF1C000 时遇到冲突，`D3DKMTMapGpuVirtualAddress` 返回 `0xC0000001` | `MinimumAddress`、`MaximumAddress` 可给范围；不传时由系统定。按显式地址映射的一方要把自管区间按 NO_ACCESS 向 VidMm 预留，自动选址才会跳过它。Vulkan 驱动的修法（建 VM 时预留 [1 GiB, 4 GiB)，预留区里的映射按 NoAccess 重新映射来解除，销毁 VM 时按预留起点放掉整段）见 [kmod Windows 后端 › 设备与显存 › 同进程的 D3D11 设备映射进 Vulkan 的地址堆](../../umd-common/kmod-win/device-memory/README.md#同进程的%20D3D11%20设备映射进%20Vulkan%20的地址堆)。`vkinterop` 5/5 通过、退出不再断言 | `[SDK: d3dukmdt.h:1596-1599]`、开发板实测 |
| 释放的单位是块 | `D3DKMTFreeGpuVirtualAddress` | VidMm 按块管理地址空间：一块预留，或一块不在预留里的独立映射，各计一块；落在预留里的映射不成块。`BaseAddress` 不是某块的起点时返回 `0xC000000D`。因此，预留里的映射不能按自己的地址 Free。按块起点 Free 时整块放掉、不核对 Size，预留里尚未解除的映射一起没了。预留的起点要 64 KiB 对齐，4 KiB 对齐返回 `0xC000000D` | 解除预留里的一段映射：用 `hAllocation = 0`（NoAccess）对同一段再调一次 `D3DKMTMapGpuVirtualAddress`，这一段仍属预留，自动选址进不来。销毁时按预留起点 Free 一次 | 开发板实测 |
| API 分配的 VA 归分配 | 用 `D3DKMTMapGpuVirtualAddress` 建的映射 | 官方 Remarks：分配销毁时释放这段 VA；也可以显式 `D3DKMTFreeGpuVirtualAddress`，但必须与分配销毁同步 | 不要在分配销毁之后再 Free：区间可能已收回再发出，迟到的 Free 会拆掉别人的映射 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/nf-d3dkmthk-d3dkmtmapgpuvirtualaddress]` |
| 推迟销毁 | `D3DKMTDestroyAllocation2` 的 `Flags = 0`（`AssumeNotInUse = 0`） | VidMm 等已排队的命令执行完才销毁分配；VA 随销毁一起回收 | 用户态不必先等 GPU 空闲再销毁 | `[SDK: d3dukmdt.h:576-592]` |
| CPU 映射入口 | 用户态要 CPU 指针 | `D3DKMTLock2` 返回分配的 CPU 虚拟地址，`D3DKMTUnlock2` 解除映射。WDDM 2.0 起取代 Lock/Unlock | 缓存属性由分配与映射侧决定，`Lock2` 的标志位没有缓存语义 | `[SDK: d3dkmthk.h:5130-5146]` |

## 分页包

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 只接受两个返回码 | `BuildPagingBuffer` 要返回失败 | 只接受 `SUCCESS` 与 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`。其它失败码被当致命错误 | 放不下返回 `INSUFFICIENT_DMA_BUFFER`；其余一律返回 `SUCCESS` | `—` |
| 记录只能落在私有数据 | 提交分页包 | `DXGKARG_SUBMITCOMMANDVIRTUAL` 只提供 DMA 缓冲的 GPU VA 与私有数据，没有 DMA 缓冲的 CPU 指针 | 记录写进 `pDmaBufferPrivateData`；DMA 缓冲里放能按大小数出来的令牌 | `—` |
| 分页包会重放 | TDR 之后 | 含 `Flags.Resubmission` 的分页包按原 fence 重放 | 记录必须幂等。重写同值的页表项没有副作用 | `[SDK: d3dkmddi.h:4320]` |
| 执行线程不是调用方 | 分页包的记录在 CPU 上执行 | 在 VidSch 的工作线程里执行：`VidSchiWorkerThread` → `VidSchiRun_PriorityTable` → `VidSchiSubmitPagingCommand` → `VidSchiSendToExecutionQueue` | 不能把 `MmGetVirtualForPhysical` 的结果当系统 VA 写。那个地址可能属于别的进程 | 开发板实测 |
| （已不适用）系统内存侧的映射 | 退役前段 2 的系统内存页拷进拷出 | 退役前段 2 的系统内存页只映射在分配所属的用户进程里，用 MDL 映射系统内存侧：填 PFN、置 `MDL_PAGES_LOCKED`、`MmGetSystemAddressForMdlSafe`；这是缓存映射（`MmCached`），GPU 不经 CPU 缓存访问这些页：读之前、写之后对范围做清缓存与失效。现行换入换出走 `MAP/UNMAP_APERTURE_SEGMENT` 写页表，不做 CPU 拷贝 | 不再需要 | `[参考: ext-src/graphics-driver-samples/render-only-sample/roskmd/RosKmdAdapter.cpp:246-302]`、`[SDK: km/wdm.h:30180-30185]` |
| （已不适用）按 GPU 地址清零与移动 | 退役前段 2 里的新分配要清零，或换出、换入 | 退役前先更新分页进程的页表，再按 GPU 地址发 `VIRTUAL_FILL`，最后才发驻留通知；换出与换入经过 `VIRTUAL_TRANSFER`。现行没有这两路操作，驻留通知在填充之后才到，地址只能从页表换算 | 不再需要 | `—` |
| MDL 侧的下标 | 物理 `TRANSFER` 的系统内存侧（`VIRTUAL_TRANSFER` 没有 MDL，两侧都是 GPU 虚拟地址 `[SDK: d3dkmddi.h:4741-4752]`） | `Transfer.MdlOffset` 是 MDL PFN 数组的页下标，不是字节偏移 | 第 n 页从"映射基址 − 首页 `ByteOffset` + n × 4 KiB"起；可用长度扣首页 `ByteOffset` | `[SDK: d3dkmddi.h:4914]` |
| 放不下时的续写 | `BuildPagingBuffer` 返回 `INSUFFICIENT_DMA_BUFFER` | 换一块 DMA 缓冲重调同一个分页包。`MultipassOffset` 由驱动写进度（重调是否保留该值未在板上确认） | 按 `MultipassOffset` 续写，不从头重写。系统清 0 时只重写同值表项，记录要幂等 | `[SDK: d3dkmddi.h:4887][推断]` |
| 驱逐没有分页 fence | 用户态调 `D3DKMTEvict` 或 `D3DKMTFreeGpuVirtualAddress` | 两个调用都不返回分页 fence。紧接的 `D3DKMTMakeResident` 的 fence 覆盖换出与换入两步 | 要等换出完成，用 `MakeResident` 返回的 fence；`Evict` 没有可等的 | `[SDK: d3dkmthk.h:5121-5128、:5152-5157]` |
| （已不适用）系统线程写用户地址的故障码 | 退役前驱动在 VidSch 工作线程里写 `MmGetVirtualForPhysical` 返回的地址 | `MEMORY_MANAGEMENT (1a)` 的参数 1 为 `0x4477`：驱动写了 System 进程用户空间里未分配的地址，地址在参数 2。现行不再有 CPU 拷贝，不会走到这一类写 | 不再需要 | 开发板实测 |

- 那次蓝屏是 `0x1A`，参数 `0x4477`，出错指令在退役前连续块扫描段的 CPU 拷贝路径；该路径与相关退役函数已随段 2 删除，现行不再有 CPU 拷贝路径，不会走到这一类写。第二个参数就是那个用户态地址（开发板实测）。

### 从显存管理事件识别扫描段传输

下面这几段是引入光圈映射之前、段 2 为可扫描内存段、驱动用 CPU 执行分页时的开发板读数。`vop_mmu` 就绪后扫描缓冲放在光圈段（段 1），换入换出走 `MAP/UNMAP_APERTURE_SEGMENT` 写页表，没有 CPU 拷贝，`MemoryTransfer` 的这几类事件不再对应扫描缓冲的传输；这几段只留作旧配置的对照。

开发板实测，在段 2 为可扫描内存段、驱动用 CPU 执行分页的配置下，DxgKrnl 的 `MemoryTransfer` 可与内核执行日志按方向和字节数核对。

| `uiType` | 事件与执行的对应关系 |
|---|---|
| 0 | 新建扫描缓冲时清零，对应 `virtual_fill`。统计时须限定分配；整条跟踪还会有其他分配的填充事件。 |
| 1 | 系统内存换入段 2，对应 `virtual_transfer dir 1`。 |
| 2 | 段 2 换出到系统内存，对应 `virtual_transfer dir 0`。同一分配、偏移和长度可出现在相邻的不同 DMA 包中。实际复制量按完成执行的字节数计。 |
| 5 | 与同一分配的 `PagingOpDiscard` 配对，实测传输长度为 0；丢弃事件不计入复制字节。 |

开发板实测，写段集合只含段 2、`EvictionSegmentSet=0` 的共享主表面，在创建进程释放后仍可由 VidMm 将内容换出到系统内存。后续引用可以触发 `AllocationFault`、换入及 `PageInAllocation`；也有换出后直接销毁的缓冲。所有权转移本身不足以判定内容可丢弃。

重建一次分配的寿命时，以同一适配器的 `AdapterAllocation Start/Stop` 划分全局句柄的每次使用。开录前已有的分配由 `DCStart` 补入。`TransferAllocationOwnership` 说明记账所有者的变化。核对某个用户态设备是否还持有句柄，要用该设备的 `DeviceAllocation Start/Stop`、`hDevice` 和设备分配句柄。开发板实测，系统打开的记录可在 dwm 上下文中关闭，关闭事件上的 `hDevice` 和 `hThunkAllocation` 均为 0。

## 运行时堆的驻留引用与预算

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 驱动与运行时经各自的分页队列为同一设备分配调用 `MakeResident` | VidMm 在同一设备分配上累加引用。开发板实测同一 `pVidMmAlloc` 从 1 加至 2，首次加入驻留集合时按分配大小记账 | 区分分页队列及栅栏。确定每份驻留引用的持有者和释放时机 | dxgmms2 的 `VIDMM_GLOBAL::MakeResident`；`[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/residency-overview.md:19-23]` |
| 应用 `Evict` 后仍有驱动留下的引用 | VidMm 只减一次，保留该分配的驻留与用量。开发板实测两轮均由 2 降至 1，随后 `MakeResident` 回到 2 且分页栅栏值为 0 | D3D12 可逐出对象的创建驻留应能由应用平衡。额外引用须按自身的使用期限归还 | dxgmms2 的 `VIDMM_GLOBAL::Evict` 和 `VIDMM_ALLOC::HasAnyResidencyReferences`；`[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device-makeresident]` |
| 核对应用是否释放驻留预算 | 开发板实测 64 KiB 提交缓冲在首次驻留时计入本地组，应用逐出仍保有 64 KiB，销毁时归还。第二份引用不使字节数翻倍 | 用 `DeviceAllocation` 连接应用句柄和 VidMm 设备分配，在同一生命周期核对 `VidMmMakeResident`、`VidMmEvict`、实际分页事件和同一段组的 `VidMmProcessUsageChange` | 开发板实测；`[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/process-residency-budgets.md:11-15]` |

## 页表项与更新

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| `PageAddress` 是页帧号 | 分页包里的 `DXGK_PTE` | `PageAddress` 与 `PageTableAddress` 是同一个 union 成员，单位是页帧号 | 左移 12 位才得到字节物理地址；光圈段的页表项经光圈页表换算成物理页 | 开发板实测 |
| 更新模式 | `DXGK_OPERATION_UPDATE_PAGE_TABLE` | `CPU_VIRTUAL` 模式下 `PageTableAddress.CpuVirtual` 是页表的内核 CPU 地址 | 按这个地址写页表项；写后做缓存维护 | `—` |
| `Repeat` | `Flags.Repeat` 置位 | 源页表项只有 1 项，要复制到 N 项 | 按 N 项写同一个值 | `—` |
| `InitialUpdate` | `Flags.InitialUpdate` 置位 | 表示分页进程页表的初始化 | 只影响日志，处理方式不变 | `—` |
| `NotifyEviction` | `Flags.NotifyEviction` 置位 | 该页表即将被驱逐。装预留项的上级表被驱逐时，该进程所有 GPU 映射失效 | 收到后按自己的簿记处理，不要再用那张表 | `—` |
| `Use64KBPages` | `Flags.Use64KBPages` 置位 | 本平台不支持 64 KiB 页 | 按 4 KiB 处理 | `—` |
| 驻留只是簿记，光圈操作写 VOP 的页表 | VidMm 发 `NOTIFY_RESIDENCY`、`MAP/UNMAP_APERTURE_SEGMENT` | 本平台没有 GART，驻留通知不改硬件。光圈段（段 1）的 `MAP/UNMAP` 在 `vop_mmu` 页表建好时由驱动写 VOP 的页表（就绪时当场清 TLB，复位期间就绪为 0 时记"待清"），换下改指 VidMm 给的哑页；页表没建时拒绝并记 'E' | 驻留通知更新簿记即可；光圈的 `MAP/UNMAP` 逐页写表项，拒绝也回 `STATUS_SUCCESS` | `[SDK: shared/d3dkmddi.h:4955-4972]`；做法见[光圈段与 vop_mmu 映射](../../kmd/memory/scanout-segment/design.md) |
| 页表归 VidMm | VidMm 建进程页表 | VidMm 分配并拥有各级页表与普通叶表；`CPU_VIRTUAL` 模式下提供内核 CPU 地址。页表 4 KiB、对齐 4 KiB | 不分配、不释放 VidMm 的页表页，只按传入的地址写表项 | `—` |
| 层级编号 | `UPDATE_PAGE_TABLE` 的 `PageTableLevel` | 系统的层级以叶表为 0、根表为 3；级数与每级位数按 `GPUMMUCAPS` 与 `PAGETABLELEVELDESC` 报告的值 | 换算成硬件级 `3 − Level`。4 级 × 9 位、48 位 VA、只用 4 KiB 页；根表 4 KiB、512 项 | `—` |
| 按物理地址读表 | 遍历页表时描述符可能指向 MMIO 或保留区 | 读 Windows 不管理的物理地址会外部中止 | 读前核对 `MmGetPhysicalMemoryRanges` 的区间，用 `MmCopyMemory(..., MM_COPY_MEMORY_PHYSICAL, ...)` | `—` |

## 预留区

系统提供的预留区是驱动自管页表的正式通道。规则来自 `DxgkCbReserveGpuVirtualAddressRange` 的 Remarks `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkcb_reservegpuvirtualaddressrange]`。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 只能在建进程时预留 | 调 `DxgkCbReserveGpuVirtualAddressRange` | 只在 `DxgkDdiCreateProcess` 内允许，每进程一次定量，之后不能扩 | 在 CreateProcess 里一次留够 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkcb_reservegpuvirtualaddressrange]` |
| 大小按叶表覆盖 | 同上 | 大小、基址、对齐都按叶表覆盖大小计算：4 级 × 9 位 × 4 KiB 得 2 MiB | 大小是 2 MiB 的整数倍；`AllowUserModeMapping = 0` | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkcb_reservegpuvirtualaddressrange]` |
| 预留项由系统置无效 | 预留区建好时，及对应页表每次重新驻留时 | VidMm 把预留项的页表项初始化为无效，驱动可以改写它们指向自己管理的页表 | 每次重新驻留都要重新改写，不能只改一次 | 开发板实测 |
| 一张表不能两家共用 | 预留区内的叶表 | 叶表不能同时由 VidMm 和驱动共享 | 预留区内的叶表由驱动分配并常驻 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkcb_reservegpuvirtualaddressrange]` |
| 上级表被驱逐要处理 | 装着预留项的上级表被驱逐 | 驱动收到 `NotifyEviction`（"the page table is about to be evicted"），该进程所有 GPU 映射失效 | 先把该进程的组挂起或解绑，再放表。系统文档没有这条要求，是按预留区不可达推出的做法 | `[推断]` |

- 板上实测：预留项被 VidMm 静默置无效是常见路径，重新驻留后要再改写一次。
- 预留区只在 VidMm 建过它所在的 level-1 表之后才有上级项可改写（开发板实测）。

## 让出与收回

用户态驱动可以把暂时不用的分配让出给 VidMm。VidMm 在显存或系统内存紧张时丢弃让出分配的内容，收回时报告内容是否已丢弃。用户态一侧的接口见 [D3D 运行时的"显存让出与收回"](../d3d-runtime/README.md#显存让出与收回)。

本节来自 dxgmms2 与 dxgkrnl 的反汇编，映像与开发板同版本（映像版本见 [README](README.md#映像版本)）。函数名来自公共符号，结构字段没有类型信息。

### 让出

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 入口 | 用户态调 `D3DKMTOfferAllocations` 或运行时回调 `pfnOfferAllocationsCb`、`pfnOfferAllocations2Cb` | dxgkrnl 转给 VidMm 的 `OfferAllocation`，它逐个分配调 `OfferOneAllocation`。dxgkrnl 一段按符号名 `DxgkOfferAllocations`、`DXGDEVICE::OfferAllocations`、`VIDMM_EXPORT::VidMmOfferAllocation` 认定，未逐条反汇编 `[推断]` | GPU 内核驱动不收任何调用 | `[SDK: d3dkmthk.h:5979]` |
| 让出状态 | 让出成功 | `OfferOneAllocation` 把分配上的状态字由 0 改为 1 | `—` | `—` |
| 状态的取值 | 让出、处理让出表、丢弃、收回 | 0 = 没有让出；1、2 = 已让出；3 = 已丢弃。2 是 VidMm 处理过让出表之后的值；`DiscardOfferedAllocation` 只把 2 改成 3，1 到 2 的转换推断发生在 `ProcessPendingOfferList` 调 `VIDMM_SEGMENT::OfferAllocation` 处 `[推断]` | `—` | `—` |
| 优先级越界被拒 | `Priority` 不在 1～4 | `OfferOneAllocation` 返回 `0xC000000D`，记一条 WdLog，写位置标记 5843 | 只传 `LOW`、`NORMAL`、`HIGH`、`AUTO` | `[SDK: d3dukmdt.h:493-500]` |
| 某些分配被拒 | 分配标志字的位 30 或位 31 置位 | 返回 `0xC000000D`，记一条 WdLog，写位置标记 5836。两个位的含义未确认 | 不依赖这两个位的行为 | `—` |
| 分配有在用计数时被拒 | 分配对象里的一个在用计数非 0，且当前进程没有兼容位 | 记一条 WdLog，写位置标记 5864。dxgkrnl 的 `DxgkVidMmAllowFailOnOfferReclaimErrors` 返回非 0 时返回 `0xC000000D`，返回 0 时仍然让出（没有当前进程时返回 1，否则返回进程对象 `DXGPROCESS` 上兼容标志位的反） | 这个计数的含义未确认。让出前先解除 CPU 映射，并且不留未提交的引用 | `—` |
| 让出排在已提交的工作之后 | 分配还被已提交的 GPU 工作引用 | `OfferOneAllocation` 调 `VidSchFlushDevice` 与 `VidSchSubmitDeviceCommand`，设备命令排在已提交的工作之后 `[推断]` | 用户态只要把引用它的批次先提交 | `—` |

### 丢弃

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 丢弃发生在驱逐时 | 已让出的分配在 aperture 段里被驱逐 | `VIDMM_APERTURE_SEGMENT::EvictResource` 依次：解除光圈映射、等分页引擎、使 GPU VA 不驻留、解锁后备页；最后把状态从 2 改为 3，并重置后备页 | 不需要新的分页操作。仍然应答驱逐 | `—` |
| 重置后备页不调驱动 | 同上 | `ResetBackingStore` 经 `VIDMM_RECYCLE_MULTIRANGE::Reset` 与系统的虚拟内存接口处理后备页 | `—` | `—` |
| 驻留通知在段内驱逐之前 | `EvictResources` 驱逐一个分配 | 先调 `NotifyResidency`，驱动收到 `NOTIFY_RESIDENCY`、`Resident = 0`；再调段的 `EvictResource` | 按簿记处理，见下表"驱动收到什么" | `—` |
| GPU VA 失效 | 同上 | `MakeOneVirtualAddressRangeNotResident` 调 `UncommitVirtualAddressRange` 与 `FlushGpuVaTlb`。页表项更新推断经 `UPDATE_PAGE_TABLE` 下发 `[推断]` | 写 VidMm 提供的无效页表项，刷 TLB | `—` |
| 段内让出表的修剪 | VidMm 处理段的让出表 | `ProcessSegmentOfferLists` → `TrimOfferLists` → `TrimOfferList` → `TrimAllocation`、`EvictResources` | 同上 | `—` |
| 系统内存紧张时也丢 | VidMm 处理系统内存的让出表 | `ProcessSystemMemoryOfferList` 先驱逐，再把状态改为 3，重置后备页 | 同上 | `—` |
| 内存段发 `DISCARD_CONTENT` | 分配在内存段（`Aperture = 0`），驱逐到系统内存时内容不需要保留（让出的分配属于这一类 `[推断]`） | `VIDMM_MEMORY_SEGMENT::TransferToSystem` 不移动内容，改调 `DiscardAllocation`。它经 `DdiBuildPagingBuffer` 发 `Operation = 2`，含 `hAllocation`、`SegmentId`、`SegmentAddress` | 应答 `DISCARD_CONTENT`，只返回 `SUCCESS` | `—` |
| 头文件的标注 | `DXGK_OPERATION_DISCARD_CONTENT` | 头文件标 "WDDMv1 Only"，但 VidMm 对内存段仍会发 | 不要按头文件把它当不会来的操作 | `[SDK: d3dkmddi.h:4597、:4649-4660、:4930-4935]` |

### 收回

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 入口 | 用户态调 `D3DKMTReclaimAllocations2` 或回调 `pfnReclaimAllocations2Cb`、`pfnReclaimAllocations3Cb` | dxgkrnl 转给 VidMm 的 `ReclaimAllocation`，它逐个调 `ReclaimOneAllocation`。dxgkrnl 一段按符号名 `DxgkReclaimAllocations2`、`DXGDEVICE::ReclaimAllocations` 认定，未逐条反汇编 `[推断]` | `—` | `[SDK: d3dkmthk.h:6035]` |
| 报告已丢弃 | 收回 | `ReclaimOneAllocation` 原子地把状态清 0。旧值 3 时结果写 1（`D3DDDI_RECLAIM_RESULT_DISCARDED`）；旧值 1 时写 0（`OK`） | 用户态把结果原样报告给运行时 | `[SDK: d3dukmdt.h:1718-1723]` |
| 收回后重新驻留 | 分配还有驻留引用 | VidMm 在分页队列上排一条延迟命令，返回分页 fence | 提交引用它的工作之前，先在 GPU 上等这个 fence | `[SDK: d3dkmthk.h:4776-4795]` |
| 允许解除提交的让出 | 让出含 `AllowDecommit` | 收回时重新提交后备页（`ForceDecommitOffer`、`CommitGlobalBackingStore`）；提交失败时结果是 `NOT_COMMITTED`（该写入点未逐条核 `[推断]`） | 用户态按 `NOT_COMMITTED` 处理 | `[SDK: d3dkmthk.h:4740-4752]` |

### 驱动收到什么

| 时机 | 驱动收到的分页操作 | 本驱动的处理 | 依据 |
|---|---|---|---|
| 让出、收回本身 | 无 | `—` | 见上两表 |
| 让出的分配在段 1 被驱逐 | `NOTIFY_RESIDENCY`（`Resident = 0`）；`UNMAP_APERTURE_SEGMENT`；`UPDATE_PAGE_TABLE` 与 TLB 刷新。后两种按 `UnmapVideoApertureSegment` 与 `MakeOneVirtualAddressRangeNotResident` 的函数名与调用表认定，操作号未逐条核 `[推断]` | 驻留通知记簿记；`vop_mmu` 页表建好时 `UNMAP` 把光圈里的页改指哑页（就绪时当场清整表），页表没建时拒绝并记 'E'；无效项写 0 | `[推断]` |
| 段 1 的分配丢弃 | 无。后备页由 VidMm 重置 | `—` | 见"丢弃"表 |
| 收回后重新驻留 | `MAP_APERTURE_SEGMENT`、`UPDATE_PAGE_TABLE`、`NOTIFY_RESIDENCY`（`Resident = 1`）。光圈映射经虚表 `MapApertureRange`，在 `VIDMM_APERTURE_SEGMENT::CommitResource` 里是间接调用，未逐条核 `[推断]` | 同普通换入 | `—` |

- 驱动不需要为让出新增 DDI 或能力位。本节查到的调用都是已有的分页操作；没有找到读取驱动能力位的分支 `[推断]`。
- `MAP/UNMAP_APERTURE_SEGMENT` 的操作号是 5 与 6，驱动按这两种操作处理光圈的映射（见[光圈段与 vop_mmu 映射](../../kmd/memory/scanout-segment/design.md)）。在驱动实现这两种操作之前的板上日志里检索 `pg operation 5`、`pg operation 6` 都无结果，缺省分支记过 4 次 `W` 级"not expected"；是否出现取决于有没有把分配放进光圈段（开发板实测）。

### 测试用的开关

| 开关 | 作用 | 依据 |
|---|---|---|
| `D3DKMT_VIDMM_ESCAPE`，`Type = SETFAULT`，`NeverDiscardOfferedAllocation`、`AlwaysDiscardOfferedAllocation` | VidMm 故障注入：从不丢弃或总是丢弃让出的分配 | `[SDK: d3dkmthk.h:2714-2716、:2944-2969]` |
| `D3DKMT_ADAPTER_VERIFIER_VIDMM_FLAGS` 的 `AlwaysDiscardOffer`、`NeverDiscardOffer`、`AlwaysProcessOfferList`、`AlwaysDecommitOffer` | 适配器级验证器选项 | `[SDK: d3dkmthk.h:3270-3300、:3314-3319]` |

- 两组开关在零售系统上能否打开，未确认。
- 打不开时，用内存压力触发丢弃：让段 1 的提交量超过额度（未就绪 256 MiB，就绪 1 GiB），见[段](#段)。

### 探针

上面几节来自反汇编；本驱动在板上的实际行为用两个探针查。探针不改驱动、不改注册表。

| 探针 | 命令 | 看哪几行 |
|---|---|---|
| 内核接口 | `kmtprobe-arm64.exe offer` | `T4B-O02`：0 号含 `Lock2` 映射让出的 `nt=`，预期 `0xC000000D`；1 号 `Flags=0`、2 号 `OfferImmediately` 的 `nt=` 与 `offered=` |
| 内核接口 + 压力 | `kmtprobe-arm64.exe offer -OfferPressure 384` | `T4B-O05` 实际建到几块；一次收回后 `T4B-O03` 的 `result=`、`readback=` 与分页 `fence=` |
| 内核接口差值 | 同上 | `T4B-O04` 的 `alloc.*`、`paging.executed`、`op5` / `op6` 差值；配合内核日志的 `resident 0` / `resident 1` 与光圈映射、解除映射行 |
| 用户态入口 | `d3d11probe-arm64.exe -offer` | `interfaces:`、`offer2_basic`（`pDiscarded`）、`offer1_basic`（三态 `result`）、两条反例的 HRESULT |
| 用户态 + 压力 | `d3d11probe-arm64.exe -offer -pressure 384` | `offer2_pressure` 的 `blocks=`、`discarded=`、`readback=` |
| 完整驱动参照 | `d3d11probe-arm64.exe -warp -offer` | 同一组行在 WARP 上的值，板上结果与它对照 |

- 要查明：含 CPU 映射的分配让出时 VidMm 返回什么；超过光圈段额度（未就绪 256 MiB、就绪 1 GiB）后内容何时被丢弃；收回是否返回分页 fence；驱动收到哪些驻留与光圈操作。
- `D3DKMT_VIDMM_ESCAPE` / 适配器验证器的故障注入开关要改注册表，探针不试，只输出 `fault_injection=not tried (registry)`；压力是替代手段。
- 让出/收回的返回码是记录，不判 FAIL；探针退出码 0 只表示执行完成。

旧路径上执行的结果（开发板实测）：

| 查什么 | 结果 | 证据 |
|---|---|---|
| 含 `Lock2` 映射让出 | `nt=0xC000000D(INVALID_PARAMETER) offered=0`。解除映射后内容不变 | 开发板实测 |
| 不含映射让出 | `Flags=0` 与 `OfferImmediately` 都是 `nt=0x00000000 offered=1` | 同上 |
| 超过段 1 额度 | 让出的 96 MiB 之外再建 384 MiB、512 MiB，`resident_blocks=12`、`16`，全部驻留。VidMm 既没有驱逐，也没有丢弃让出的分配 | 同上 |
| 收回 | `nt=0x00000000`，`fence=0`（没有排分页命令），两块都是 `result=ok readback=match` | 同上 |
| 驱动收到什么 | 整段内核日志没有分页操作、驻留通知与光圈行。`T4B-O04` 差值 `resident_on=0 resident_off=0 paging_records=0 op5=0 op6=0`；开机以来 `resident_on`、`resident_off` 都是 0 | 同上 |
| 故障注入开关 | 没试：要改注册表 | `—` |

- "让出"表里的"在用计数"至少包含 CPU 映射：映射未解除时让出被拒。用户态驱动让出前必须先解除 `Lock2` 映射。
- 退役前（未就绪口径）段 1 的提交量超过 256 MiB 也不会驱逐。因此，压力造不出丢弃。要在板上看到丢弃，只能打开故障注入开关。

## 开发板上的证据

| 事实 | 证据 |
|---|---|
| 段集合 `0x2` 被拒、改 `0x1` 后通过，用户态从 `0xC000000D` 变成功 | 开发板实测 |
| `PageAddress` 按字节地址写时页表遍历读不到，左移 12 位后全对 | 开发板实测 |
| `PermanentSysMem` 与共享位同时置位时被拒 | 开发板实测 |
| aperture 段里 `CpuVisible = 0` 被拒 | 开发板实测 |
| 分页包在 VidSch 工作线程里执行 | 开发板实测 |
| 分页包的记录数与执行数相等 | 开发板实测 |
