# CPU 与 GPU 之间的一致性

本文记录 RK3588 上 CPU 写入的数据怎样对 Mali-G610 可见：硬件是否 IO 一致，WDDM 与 VidMm 的规则，ARM64 的屏障规则，Linux panthor 与 mesa 的做法，以及本项目的现状与对照。

- 文档号：`EXT-COH`。

术语：

- IO 一致（I/O coherent）：设备访问内存时侦听 CPU 缓存。设备读到 CPU 缓存里尚未写回的数据，CPU 无需做缓存维护。
- 写合并（WC，write-combined）：CPU 映射的内存属性为 Normal Non-cacheable。CPU 不缓存这段内存，写入可以在 CPU 的写缓冲里合并后再到达内存。
- 写回（WB，write-back）：CPU 映射的内存属性为 Normal Write-back Cacheable。写入先进 CPU 缓存，缓存行被换出或被清理时才到达内存。
- 缓存属性别名：同一物理页同时存在缓存属性不同的映射，例如一个写合并映射和一个写回映射。

## 1. 结论

| 项 | 事实 | 依据 |
|---|---|---|
| RK3588 的 GPU 是否 IO 一致 | 否。设备树的 `gpu` 节点没有 `dma-coherent` 属性 | 第 2 节 |
| GPU 侧的缓存 | GPU 页表的缓存映射使用写回属性与 Mali 内部共享域，GPU L2 缓存这些数据，但不侦听 CPU 缓存 | 第 5.2 节 |
| CPU 侧的映射 | VidMm 缺省以写合并内存分配后备存储；分配报告 `Cached` 时，VidMm 负责在非一致段上清理 CPU 缓存 | 第 3.2 节 |
| 新页的内容 | `MmAllocatePagesForMdlEx` 缺省把分配的页填零；用户态创建分配时未设置 `AllowNotZeroed`，即要求零页 | 第 3.4 节 |
| 清零经过的映射 | 文档未写明清零经过哪种缓存属性的映射，也未写明清零之后由谁清理 CPU 缓存。未确认 | 第 3.4 节 |
| CPU 写对 GPU 可见所需的屏障 | 写入 Normal 内存的数据可以留在写缓冲里。设备读取之前，写入的 CPU 须执行覆盖系统域的 `DSB`（或在门铃寄存器写入之前执行 `DMB OSHST` 一类的屏障） | 第 4 节 |
| 缓存属性别名与按 VA 的缓存维护 | Arm 强烈建议不要给同一位置建属性不同的别名；万一有别名，写非写回别名之前须先清理或失效该位置。按 VA 的维护不看该 VA 的内存类型，效果对同一物理位置的全部 VA 别名可见；维护要等同一颗 CPU 的 `DSB` 才算完成 | 第 4.1 节（Arm ARM 原文） |

## 2. RK3588 的一致性

- Rockchip BSP 内核 6.1 的 `rk3588s.dtsi` 中，`gpu: gpu@fb000000` 节点没有 `dma-coherent`，整个文件也没有该属性 `[参考: ext-src/rockchip-kernel-rk3588s-dtsi/rk3588s.dtsi:2952-2975]`。
- Linux 主线的 `rk3588-base.dtsi` 中，`gpu: gpu@fb000000` 节点同样没有 `dma-coherent` `[参考: ext-src/linux-mainline-video/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:449-465]`。
- panthor 按设备树判定一致性。原文："Start with no coherency, and update it if the device is flagged coherent."，随后 `ptdev->coherent = device_get_dma_attr(ptdev->base.dev) == DEV_DMA_COHERENT;` `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gpu.c:492-497]`。
- 因此，panthor 在 RK3588 上选择 `GPU_COHERENCY_NONE`。开发板实测 `GPU_COHERENCY_PROTOCOL` 为 31（NONE），见 [Mali-G610 开发板实测值](mali-g610/board.md)。

## 3. WDDM 与 VidMm 的规则

### 3.1 光圈段的标志

- 光圈段（aperture segment）仅是地址空间。VidMm 把分配的系统内存页重定向到光圈段的地址范围，驱动通过页表实现重定向 `[网页: https://learn.microsoft.com/windows-hardware/drivers/display/linear-aperture-space-segments]`。
- `CacheCoherent`：原文 "specifies whether the aperture segment can maintain cache coherency with cacheable pages that are mapped into the aperture. This member can be set only with setting the **Aperture** member" `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_segmentflags]`。
- `CpuVisible`：原文 "This member has no meaning for an aperture segment"（主表面未设置 `UseAlternateVA` 的情况除外）。出处同上。
- `PopulatedFromSystemMemory`：原文 "This flag is invalid and ignored on aperture segments."。出处同上。
- `DXGK_GPUMMUCAPS.CacheCoherentMemorySupported`：原文 "Indicates that the driver supports the *CacheCoherent* bits in the page table entry and can do I/O coherent transfer to system memory." `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_gpummucaps]`。
- 这些位的定义：`DXGK_SEGMENTFLAGS`（`CacheCoherent` 为 0x10）、`DXGK_GPUMMUCAPS` `[SDK: shared/d3dkmddi.h]`（本机 WDK 10.0.28000）。

### 3.2 分配的缓存属性

- `DXGK_ALLOCATIONINFOFLAGS` 与 `DXGK_ALLOCATIONINFOFLAGS_WDDM2_0` 的 `CpuVisible`、`Cached` 两位含义相同 `[SDK: shared/d3dkmddi.h]`。
- `Cached`：原文 "by default, the allocation backing store is stored as write-combined memory. When a cached-memory allocation is used in a segment that is not cache coherent (for example, a memory segment or AGP segment), the video memory manager ensures coherency for the content of the allocation by flushing it from the processor's cache at the appropriate time." `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_allocationinfoflags_wddm2_0]`。
- `Cached` 与已有内存：原文 "If the existing memory was mapped cacheable but the driver fails to set the **Cached** member, the video memory manager cannot ensure data coherency, and corruption occurs."。出处同上。
- `CpuVisible`：驱动须设置该位，用户态驱动才能成功调用 `pfnLockCb`。出处同上。
- `D3DKMT_CREATEALLOCATIONFLAGS` 的 `CreateWriteCombined`、`CreateCached` 是保留位，原文 "This member is reserved and should be set to zero." `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/d3dkmthk/ns-d3dkmthk-_d3dkmt_createallocationflags]`。用户态不能经这两位选择缓存属性。

### 3.3 系统与驱动的分工

| 事项 | 负责方 | 依据 |
|---|---|---|
| 后备存储的缓存属性 | VidMm：缺省写合并；驱动报告 `Cached` 时为写回 | 第 3.2 节 |
| 写回分配在非一致段上的 CPU 缓存清理 | 文档只写"适当的时候"，没有写是哪些时机。光圈段的映射是常驻的（一次 `Lock2` 活到分配销毁），锁与换页都不发生在提交边界上，因此本项目不靠 VidMm：由内核对可缓存分配按地址做，用户态在映射边界请它做（WDDM 段 Escape 0xE12，第 3.5 节） | 第 3.2 节、第 3.5 节 |
| 段是否一致、GPU 页表是否支持一致位 | 驱动经 `CacheCoherent` 与 `CacheCoherentMemorySupported` 如实报告 | 第 3.1 节 |
| 光圈段的地址重定向（GPU 页表） | 驱动，经 `DxgkDdiBuildPagingBuffer` 的映射操作 | 第 3.1 节 |
| 光圈段映射时的缓存一致性 | 段报 `CacheCoherent` 时才是驱动的义务：VidMm 置 `MapApertureSegment.Flags.CacheCoherent`，原文 "the driver must ensure that cache coherency is enforced on the pages that are mapped"；本平台段报 0，这一位因此从不置，VidMm 也不再要求驱动在映射时做维护（第 3.5 节） | 第 3.1 节、第 3.5 节 |
| 写合并写入在提交时已到达内存 | 文档未写明。未确认 | — |
| GPU 缓存的清理与失效 | 驱动。WDDM 文档没有 GPU 缓存的规则 | — |

### 3.4 新页的清零

- `MmAllocatePagesForMdlEx`：原文 "By default, **MmAllocatePagesForMdlEx** fills the pages that it allocates with zeros." 调用者可以用 `MM_DONT_ZERO_ALLOCATION` 跳过清零；此时，原文 "A kernel-mode driver must first zero this memory if the driver is going to make the memory visible to user-mode software" `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/nf-wdm-mmallocatepagesformdlex]`。
- 同一函数的 `CacheType` 参数，原文 "indicates the type of caching that is allowed for the requested memory"。出处同上。
- `MmWriteCombined`：原文 "The requested memory should not be cached by the processor, but writes to the memory can be combined by the processor." `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/ne-wdm-_memory_caching_type]`。
- `D3DKMT_CREATEALLOCATIONFLAGS.Zeroed`：输出位，原文 "Set when the allocation was fulfilled with zeroed pages." `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/d3dkmthk/ns-d3dkmthk-_d3dkmt_createallocationflags]`。头文件注释为 "out: set when allocation fulfilled by zero pages" `[SDK: shared/d3dkmthk.h:1570]`。
- `D3DKMT_CREATEALLOCATIONFLAGS.AllowNotZeroed`：输入位，原文 "Indicates that the allocation can be created without zeroing the pages." `[SDK: shared/d3dkmthk.h:1576]`。
- 未确认：VidMm 为光圈段分配后备页时调用哪个内存管理器函数，清零在分配时还是在首次映射时进行，清零经过哪种缓存属性的映射，清零之后是否清理 CPU 缓存。微软文档没有写明，需要反汇编 `dxgmms2` 或采集 ETW 才能确认。
- 已有映射的缓存属性：`MmMapLockedPagesSpecifyCache` 原文 "in nearly all cases, the pages already have an associated cache type, and this cache type is used by the new mapping." `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-mmmaplockedpagesspecifycache.md:92]`。
- `MmCopyMemory` 的物理地址读取：文档没有写明经过哪种缓存属性的映射 `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/ntddk/nf-ntddk-mmcopymemory]`。未确认。

### 3.5 光圈段上缓存分配的一致性由谁做

这一节是本项目对第 3.2、3.3 节那个"适当的时候"的落地结论。

- 文档能给的全部依据只有两句：`DXGK_ALLOCATIONINFOFLAGS.Cached` 一节写缓存分配用在非一致段上时由视频内存管理器"ensure coherency … by flushing it from the processor's cache at the appropriate time"（第 3.2 节）；`DxgkDdiBuildPagingBuffer` 的 MAP_APERTURE_SEGMENT 一节写 `MapApertureSegment.Flags.CacheCoherent` 置位时"the driver must ensure that cache coherency is enforced on the pages that are mapped"，且这一位"is set only when cacheable memory is being mapped into a cache-coherent aperture segment and is never set on a non-cache-coherent aperture segment" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_buildpagingbuffer.md:139-141]`。
- 本项目的光圈段报 `CacheCoherent = 0`（第 3.1 节、`driver/qai.c`），所以 VidMm 从不置 `MapApertureSegment.Flags.CacheCoherent`，也从不要求驱动在映射时保证一致性；而"适当的时候"在光圈段上没有对应的时机——分配建好后一次 `MakeResident` 就常驻，锁只有一次（`Lock2` 到分配销毁），换页不发生。开发板实测印证：报出可缓存映射之后视频解码首帧就读到旧内容。
- 所以本项目自己给出一条按地址的入口：WDDM 段 Escape 0xE12 `BO_CPU_SYNC`（`driver/escape.c` 的 `RkgEscBoCpuSync`），用户态在映射边界把自己映射里的一段地址与长度交给内核，内核 `MmProbeAndLockPages` 之后对锁住的页做一次 `KeInvalidateRangeAllCaches`（原文 "flushes the specified virtual address range on each processor's caches and marks each cache's contents invalid"，返回前完成）。位置与 Linux 上 panthor 把 `DRM_IOCTL_PANTHOR_BO_SYNC` 交给内核同一处。
- 为什么不是"提交时由内核按分配表做"：内核要对一段内存做按地址的维护就得有一个在本进程里有效的地址，而提交路径上只有分配句柄（VidMm 给的 MDL 只在 `BuildPagingBuffer` 内有效，留到提交用会碰到"锁住的页"与 Verifier 的 0xC4/0x85 一类问题）；用户态在映射边界手里正好有那个地址。
- 为什么用户态不自己做：Windows 的 aarch64 用户态不能读 `CTR_EL0`、不能执行 `DC CVAC`/`DC CIVAC`，执行了进程以 `STATUS_ILLEGAL_INSTRUCTION`（`0xC000001D`）退出。所以 mesa 在 Windows 上一律选 `cache_ops_windows.c`（粒度固定 64 字节、维护为空），并由 WDDM 后端置 `PAN_KMOD_DEV_FLAG_MMAP_SYNC_THROUGH_KERNEL` 把排队的 BO 同步交给内核。

## 4. ARM64 的屏障规则

Arm 官方的 Arm ARM 正文与学习文档由 `documentation-service.arm.com` 提供，该站点的 robots.txt 禁止自动下载。维护者手动下载了 Arm ARM（DDI0487 M.d，`ext-src/arm-arm-ddi0487/`，来源与哈希见同目录 `SOURCE.md`），缓存属性别名与缓存维护的条款见第 4.1 节。本节下面几条屏障的原文仍取自 Arm 社区博客与 Arm 社区论坛；论坛的回答引用 Arm ARM 的 "Ordering of Memory-mapped device control with payloads" 一节，那一节的规范原文未逐条核对。

- Normal 内存可以缓冲。原文 "Accesses to Normal memory can always be buffered, and in most situations they are also cached - but they can be configured to be uncached. There is no implicit ordering of Normal memory accesses" `[网页: https://developer.arm.com/community/arm-community-blogs/b/architectures-and-processors-blog/posts/memory-access-ordering-part-3---memory-access-ordering-in-the-arm-architecture]`。
- `DMB`：原文 "All data accesses by this processor/core before the DMB will be visible to all other masters within the specified shareability domain before any of the data accesses after it." 出处同上。
- `DSB`：原文 "The Data Synchronization Barrier enforces the same ordering as the Data Memory Barrier, but it also blocks execution of any further instructions until synchronization is complete." 出处同上。
- 写合并内存与非一致设备：对"Normal NC 写入一个非一致的 PCIe BAR"的提问，回答原文 "this is a DSB that you need here"，示例为写数据、`DSB`、再写设备控制寄存器，并写明 "You mention the PCIe in your system is not coherent so you need a DSB ST (store-store, full system) here." `[网页: https://community.arm.com/support-forums/f/architectures-and-processors-forum/45318/how-to-flush-write-buffer-when-memory-attribute-is-normal_nc]`。
- 多数情况下 `DMB OSHST` 可以代替 `DSB`，例外原文 "Memory-mapped, DMA-capable peripherals that are private to a CPU (i.e. inaccessible to other CPUs) still require the DSB." `[网页: https://community.arm.com/support-forums/f/architectures-and-processors-forum/56390/ordering-of-memory-mapped-device-control-with-payloads]`。
- Linux arm64 的 `writel` 在寄存器写入之前执行 `__iowmb()`，其定义为 `#define __io_bw() dma_wmb()` `[参考: ext-src/cpu-gpu-coherency/linux-arch_arm64_include_asm_io.h:124]`。
- 屏障仅约束执行该屏障的 CPU 自己的访问，以及按累积性规则被该 CPU 观察到的访问。当写入数据的 CPU 与写门铃寄存器的 CPU 不同时，两者之间的锁或原子操作通常使用内部共享域的屏障，GPU 不在内部共享域内。由此，写门铃寄存器一侧的 `DSB` 能否保证另一个 CPU 写缓冲里的写合并数据先于门铃寄存器写入到达，未核实 `[推断]`。

### 4.1 缓存属性别名与按 VA 维护

原文取自 Arm ARM DDI0487 M.d（页码为 PDF 页脚编号）。

- 属性不一致的后果，原文 "Bytes written without the Write-Back cacheable attribute within the same Write-Back granule as bytes written with the Write-Back cacheable attribute might have their values reverted to the old values as a result of cache Write-Back." `[参考: ext-src/arm-arm-ddi0487/DDI0487M_d_a-profile_architecture_reference_manual.pdf B2.11 第 B2-331 页]`。即经写合并映射写下的字节，可能被同一缓存行经写回映射留下的旧脏行写回盖掉（第 7.2 节的"可能 2"即此机制）。
- 规避办法第 1 条，原文 "Before writing to a cacheable Location not using the Write-Back attribute, software must invalidate, or clean, a Location from the caches if any agent might have written to the Location with the Write-Back attribute. This avoids the possibility of overwriting the Location with stale data."；同页 "A clean and invalidate instruction can be used instead of a clean instruction, or instead of an invalidate instruction."，并要求在属性不同的访问之间执行 `DMB` `[参考: 同上 B2.11 第 B2-332 页]`。
- 建议，原文 "Arm strongly recommends that software does not use mismatched attributes for aliases of the same Location." `[参考: 同上 B2.11 第 B2-333 页]`。
- 按 VA 的维护不看内存类型，原文 "For VA-based cache maintenance instructions, the instruction operates on the caches regardless of the memory type and cacheability attributes marked for the memory address in the VMSA translation table entries." `[参考: 同上 D7.5.9.14 第 D7-7666 页]`。
- 维护对全部别名可见，原文 "When cache maintenance is done to a memory location, the effect of that cache maintenance is visible to all VA or IPA aliases of that physical memory location."；"The properties of data and unified caches are consistent with implementing the caches as physically-indexed, physically-tagged caches." `[参考: 同上 D8.18.1 第 D8-7876 页]`。
- 维护的完成，原文 "A cache maintenance instruction can complete at any time after it is executed, but is only guaranteed to be complete, and its effects visible to other observers, following a DSB instruction executed by the PE that executed the cache maintenance instruction." `[参考: 同上 D7.5.10 第 D7-7667 页]`。同节还写明，数据缓存维护指令与访问 Normal Inner Non-cacheable 地址的读写之间，没有 `DMB` 或 `DSB` 时可以任意排序。
- 本项目的用法：排队的分页记录经第二份映射写 VidMm 的页表页（`driver/paging.c` 的 `RkgPgExecUpdate`、`RkgPgExecCopy`）。第二份映射请求写合并、页已有类型时沿用已有类型，设计上不形成别名（第 3.2 节、`MmMapLockedPagesSpecifyCache` 文档）；万一落到别名，按上面的规避办法做"写前清理 → `DSB` → 写 → `DSB` → 写后清理 → `DSB`"，清理经第二份映射的 VA 做，按 D7.5.9.14 与 D8.18.1 落在同一物理位置。未核实：`KeInvalidateRangeAllCaches` 在 ARM64 上对应哪条 DC 指令（clean 还是 clean and invalidate）、作用到哪个一致性点。

## 5. Linux panthor 与 mesa 的做法

### 5.1 CPU 侧的映射与清理

- panthor 在非一致设备上缺省以写合并映射 BO；用户态请求 `DRM_PANTHOR_BO_WB_MMAP` 时改为写回 `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gem.c:88-118]`。
- `DRM_PANTHOR_BO_WB_MMAP` 的说明，原文 "The mapping otherwise uses the "Non-Cacheable" attribute if the GPU is not IO coherent." `[参考: ext-src/linux-mainline-panthor/include/uapi/drm/panthor_drm.h:768-775]`。
- 新页的清零经过写回的内核映射。panthor 注释原文 "the zeroing done by the shmem layer at page allocation time happens on a cached mapping which isn't CPU-flushed (at least not on Arm64 where the flush is deferred to PTE setup time ...)" `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gem.c:93-99]`。
- 同一注释说明不清理的后果，原文 "there's a risk of data leak or late corruption caused by a dirty cacheline being evicted." 出处同上 `:100-108`。
- 因此，panthor 在建立写合并的 CPU 映射之前调用 `dma_map_sgtable(..., DMA_BIDIRECTIONAL, 0)`（`panthor_gem_prep_for_cpu_map_locked`），在非一致设备上清理这些页的 CPU 缓存行 `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gem.c:330]`。
- `drm_gem_shmem` 的 `map_wc` 在 arm64 上不改页属性，原文 "Allocating WC pages which are correctly flushed is only supported on x86." `[参考: ext-src/cpu-gpu-coherency/linux-drivers_gpu_drm_drm_gem_shmem_helper.c:249-257]`。
- mesa 仅在 BO 为写回映射且设备不 IO 一致时排队缓存维护 `[参考: ext-src/mesa-main/src/panfrost/lib/kmod/pan_kmod.c:225-230]`。维护指令为 `dc cvac` 或 `dc civac`，批量之后执行 `dsb sy` `[参考: ext-src/mesa-main/src/util/cache_ops_aarch64.c:99-112]`。
- `pan_kmod_flush_bo_map_syncs` 在 `is_io_coherent` 为真时直接返回 `[参考: ext-src/mesa-main/src/panfrost/lib/kmod/pan_kmod.c:191-194]`。PanVK 在提交之前调用它 `[参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c:560]`。
- mesa 的 panthor 后端按内核报告的一致性设置 `is_io_coherent`：`selected_coherency != DRM_PANTHOR_GPU_COHERENCY_NONE` `[参考: ext-src/mesa-main/src/panfrost/lib/kmod/panthor_kmod.c:208-210]`。
- PanVK 的命令缓冲 CS 池与描述符池请求 `PAN_KMOD_BO_FLAG_WB_MMAP`；后端不支持该标志时，`panvk_device_adjust_bo_flags` 去掉它，池改为写合并 `[参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c:966-979]`、`[参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_device.h:183-188]`。
- 写合并的 BO 不做 CPU 缓存维护，用户态也不另加屏障。数据的可见性依靠内核写门铃寄存器之前的 `dma_wmb()`（第 4 节）。

### 5.2 GPU 侧的缓存

- GPU 页表：未请求 `DRM_PANTHOR_VM_BIND_OP_MAP_UNCACHED` 的映射携带 `IOMMU_CACHE` `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:1071-1079]`。
- 非一致时，写回属性映射到 Mali 内部共享域，原文 "As per the Mali Spec, inner and outer-shareable modes aren't allowed for WB memory when coherency is disabled." `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:2175-2216]`。
- 作业开始时，环指令先执行 `FLUSH_CACHE2.clean_inv_all`（L2 与 LSC 清理并失效，其他缓存失效），等待完成后再 `CALL` 用户命令流 `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_sched.c:3197-3224]`。
- 该清理以 `latest_flush` 为条件。原文 "This allows cache flush elimination for the automatic flush+invalidate(all) done at submission time, which is needed to ensure the GPU doesn't get garbage when reading the indirect command stream buffers. If you want the cache flush to happen unconditionally, pass a zero here." `[参考: ext-src/linux-mainline-panthor/include/uapi/drm/panthor_drm.h:992-1002]`。
- 解除映射与解锁区域时清理并失效 GPU 缓存，原文 "to make sure any cacheline eviction is effective before we potentially return memory pointed by this VM to the system" `[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:644-652]`、`[参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:1825-1842]`。

## 6. 本项目的现状与对照

### 6.1 GPU 内核驱动

| 项 | 本项目 | 参考 | 对照 |
|---|---|---|---|
| 光圈段标志 | `RkgQaiQuerySegment4`（`driver/qai.c`）报告 `Aperture`、`CpuVisible`、`PopulatedFromSystemMemory`、两个保留位与 `LocalBudgetGroup`（0x000801C5），不报告 `CacheCoherent` | 非一致平台不报告 `CacheCoherent` | 相符。`PopulatedFromSystemMemory` 在光圈段上无效且被忽略（第 3.1 节），不影响行为 |
| GPU 页表一致位 | `RkgQaiGpuMmuCaps`（`driver/qai.c`）报告 `CacheCoherentMemorySupported = 0` | 第 3.1 节 | 相符 |
| 分配的 `Cached` | `RkgDxgkCreateAllocation`（`driver/alloc.c`）仅对跨适配器堆报告 `Cached`（取值见 `RkgStdCreateFlags`，`driver/stdalloc.h`），其余分配为写合并 | 第 3.2 节 | 相符 |
| GPU 侧缓存属性 | `RkgPteFromDxgk`（`driver/paging.c`）：驱动保护位包含 `RKG_PROT_UNCACHED` 时用 `AttrIdx0`（非缓存），否则用 `AttrIdx1`（写回、Mali 内部共享）；`AS_MEMATTR` 为非一致取值 | 第 5.2 节 | 相符 |
| 作业开始的 GPU 缓存清理 | `JsPrepare`（`driver/jobseq.c`）在 `CALL` 之前发出 `FLUSH_CACHE2.clean_inv_all` 并等待；普通提交与硬件队列提交都经过它。用户态驱动传入的 `LatestFlush` 为 0，内核驱动在收下提交时读 `LATEST_FLUSH` 寄存器代取刷新号，读不到寄存器时保持 0 | 第 5.2 节：清理以 `latest_flush` 为条件，0 表示无条件清理 | 相符 |
| 解除映射与关闭地址空间的 GPU 缓存清理 | `RkgAsUnlockRegion`、`RkgAsDisable`（`driver/vm.c`）先清理 GPU 缓存再解锁或关闭；该 VM 不占硬件地址空间时不清理 | 第 5.2 节 | 相符 |
| 门铃寄存器写入之前的屏障 | `GpuRingDoorbell`（`driver/iface.c`）先执行 `GpuBarrier()`，ARM64 上为 `_DataSynchronizationBarrier()` | 第 4 节 | 写门铃寄存器的 CPU 一侧相符。写数据的 CPU 与写门铃寄存器的 CPU 不同时，未核实 |
| 系统上下文进度栅栏页的映射 | `RkgPagingFenceMap`（`driver/paging.c`）按 PFN 自建 MDL（借 `MDL_PAGES_LOCKED`），经 `MmMapLockedPagesSpecifyCache(…, MmNonCached, …)` 映射 | 第 3.4 节：页已有缓存类型时，新映射采用已有类型 | 页已有类型时沿用；没有类型时与系统对 monitored fence 的 UC 映射一致。系统一侧的映射属性未确认（见 [页表设计](../kmd/memory/page-tables/design.md) 的"进度栅栏页的映射属性"） |
| 排队分页记录写 VidMm 页表页的映射 | `RkgPgPtOpen`（`driver/paging.c`）经生成时锁住的 MDL，`MmMapLockedPagesSpecifyCache(…, MmWriteCombined, …)`；写前清理、写后清理各配 `DSB` | 第 3.2 节、第 4.1 节 | 页已有类型时沿用，没有类型时与 VidMm 缺省的写合并一致；万一形成别名按 B2.11 规避 |
| 提交前快照与转储的内存读取 | `RkgPgReadPhys`（`driver/paging.c`）经 `MmCopyMemory`（物理地址）读取 | 第 3.4 节：读取经过的映射未写明 | 快照读到的是内存还是 CPU 缓存里的内容，未确认 |
| 新页的清零 | 驱动不参与。VidMm 负责（第 3.4 节） | — | 由系统负责，清零的映射未确认 |
| 内核缓冲的清零 | `RkgBoCreate`（`driver/gem.c`）：`MmAllocatePagesForMdlEx` 清零，建写合并内核映射之后做一次 `KeFlushIoBuffers`，再映射进 GPU；分块堆的块头另外显式写零（`driver/heap.c`） | 第 5.1 节：panthor 的内核 BO 在映射进 GPU 之前经 `dma_map_sgtable` 做缓存维护，块头 `memset` 为 0 | 相符；缓存维护与建内核映射的先后与参考不同，理由见[内核缓冲与 tiler 堆的设计](../kmd/memory/kernel-buffers/design.md)。注册表 `KboInit = 0` 关掉这两步，只供对照 |

### 6.2 Vulkan 驱动的 WDDM 后端

| 项 | 本项目 | 参考 | 对照 |
|---|---|---|---|
| `is_io_coherent` | `wddm_dev_query_props`（`src/panfrost/lib/kmod/pan_wddm_kmod.c`）按内核报的 `selected_coherency` 取，本平台为假 | 第 2 节：RK3588 不是 IO 一致，panthor 选择 `GPU_COHERENCY_NONE` | 相符 |
| `is_io_coherent` 的作用 | 为假时每个 BO 不带 `PAN_KMOD_BO_FLAG_IO_COHERENT`，`pan_kmod_flush_bo_map_syncs` 照常送出排队的同步 | 第 5.1 节 | 相符 |
| 支持的 BO 标志 | 内核把 `RKGPU_CAP_BO_WB_MMAP` 与 `RKGPU_CAP_BO_CPU_SYNC` 两位都报出时报告 `PAN_KMOD_BO_FLAG_WB_MMAP` 与 `WB_MMAP_COHERENT`（描述符池、CS 池因此是可缓存映射）；否则不报告、仍是写合并 | 第 5.1 节：非一致时写合并是 panthor 的缺省 | 相符。两位缺一项都不报（第 3.5 节） |
| CPU 映射 | `wddm_bo_mmap` 经 `D3DKMTLock2` 取得 VidMm 的映射：不带可缓存私有标志的分配是写合并，带 `RKG_ALLOC_PRIV_F_CPU_CACHED` 的是写回（`driver/alloc.c` 报 `FlagsWddm2.Cached`） | 第 3.2 节 | 相符 |
| 映射边界的缓存维护 | 用户态一条缓存指令都不执行：Windows 的 aarch64 档选 `src/util/cache_ops_windows.c`（粒度固定 64 字节、维护为空），WDDM 后端建设备时置 `PAN_KMOD_DEV_FLAG_MMAP_SYNC_THROUGH_KERNEL`，`wddm_flush_bo_map_syncs` 把排队的同步逐段经 Escape 0xE12 交给内核（`KeInvalidateRangeAllCaches`） | 第 5.1 节：panthor 把 `DRM_IOCTL_PANTHOR_BO_SYNC` 交给内核 | 相符，位置与上游同一处（第 3.5 节） |
| 提交前的屏障 | 用户态驱动在 `D3DKMTSubmitCommand` 之前不执行屏障 | 第 5.1 节：Linux 用户态同样不加屏障，依靠内核写门铃寄存器之前的屏障 | 与 Linux 相同。是否足够取决于第 4 节末条，未核实 |
| 创建分配的标志 | `D3DKMT_CREATEALLOCATIONFLAGS` 全部清零：未设置 `AllowNotZeroed`；不读回输出位 `Zeroed` | 第 3.4 节 | 要求零页，相符。`Zeroed` 可以用于确认 |
| GPU 侧非缓存映射 | `PAN_KMOD_BO_FLAG_GPU_UNCACHED` 映射为 `RKG_ALLOC_PRIV_F_UNCACHED`，页表项为非缓存（`wddm_bo_alloc_commit`、`wddm_map_driver_protection`） | 第 5.2 节 | 相符 |

## 7. 时间戳节点读错的三种可能与区分方法

现象：PanVK 的时间戳查询节点由 CPU 经写合并映射写入描述符池的新块。GPU 读节点 `next` 所在的 64 字节缓存行时，读到的不是 CPU 写入的 0；同一节点的下一行正确。

PfPreRead 快照：GPU 内核驱动的注册表开关 `PfPreRead` 打开时，每次普通提交在写门铃寄存器之前，经 `RkgPgReadPhys` 读取命令流 `MOVE48` 目标所在缓存行的内容；页错误转储以 `pre` 行写出。读法见 [页错误的接口与日志](../kmd/recovery/page-faults/reference.md)。

### 7.1 可能 1：写合并写入在提交时尚未到达内存

- 前提：写入节点的 CPU 在门铃寄存器写入之前，没有执行覆盖系统域的屏障，写缓冲里仍有该行（第 4 节）。
- 区分：在 `D3DKMTSubmitCommand` 之前，用户态驱动执行 `DSB SY`。复现率降为 0 时，属于可能 1。
- 区分：PfPreRead 快照里 `next` 所在行第 8 个字不为 0 时，属于可能 1。前提是 `MmCopyMemory` 读到的是内存内容（第 3.4 节，未确认）。

### 7.2 可能 2：提交之后，该行被缓存里的旧内容写回覆盖

- 来源 A：CPU 缓存里该物理页的旧脏行。前提是同一页曾经有写回映射（清零或上一个使用者），且映射改为写合并之前没有清理（第 3.4、5.1 节）。
- 来源 B：GPU L2 里该物理页的旧脏行。前提是该页上一次被 GPU 写回映射写过，归还系统之前没有清理 GPU 缓存（第 5.2 节）。作业开始的 `clean_inv_all` 会把这种脏行写回内存，覆盖 CPU 的写入。
- 区分：PfPreRead 快照里该行第 8 个字为 0，而出错时同一行的其余字与快照不同，属于可能 2。
- 区分来源 B：描述符池块改用 `PAN_KMOD_BO_FLAG_GPU_UNCACHED`。复现率降为 0 时，GPU L2 参与其中。
- 区分来源 A：GPU 内核驱动处理 `DXGK_OPERATION_MAP_APERTURE_SEGMENT` 时，对系统传入的 MDL 调用 `KeFlushIoBuffers(Mdl, FALSE, TRUE)`。复现率降为 0 时，CPU 缓存参与其中。`KeFlushIoBuffers` 原文 "flushes the memory region described by an MDL from caches of all processors." `[参考: ext-src/ms-learn-dma-cache/nf-wdm-keflushiobuffers.md]`。限制：该函数在 ARM64 上对没有系统地址映射的 MDL 是否清理，未核实。
- 区分来源：比较错行的旧内容。旧内容是 GPU 地址或 GPU 写入的数据时，倾向来源 B；旧内容是零或 CPU 侧的数据时，倾向来源 A `[推断]`。

### 7.3 可能 3：新页未清零，且 CPU 的写入对 GPU 不可见

- 前提：两项同时成立。CPU 写入不可见即可能 1 的前提；新页未清零仅决定 GPU 读到的旧值。
- 区分：创建描述符池块之后，读回 `D3DKMT_CREATEALLOCATIONFLAGS.Zeroed`。该位恒为 1 时，"未清零"不成立，排除可能 3。
- 区分：PfPreRead 快照里，块内 CPU 尚未写入的区域应全为 0。出现非零时，新页未清零，或零只留在 CPU 缓存里而未到达内存。

### 7.4 判断

以下为推断，未经开发板验证。

- 可能 3 的可能性最低：`AllowNotZeroed` 未设置，系统须提供零页（第 3.4 节）；而且可能 3 的另一半前提就是可能 1。
- 可能 2 的可能性高于可能 1：
  - 错误仅限一个 64 字节缓存行，相邻行正确，符合缓存行粒度的写回覆盖。
  - 错误出现在提交前约 1.7 ms 才建立并映射的新块里。新块使用的物理页刚被回收，旧脏行仅与这类页有关。写缓冲是否排空与页的新旧无关。
  - Linux 上 PanVK 同样以写合并映射写入，用户态同样不加屏障（第 5.1 节）。上游是否出现同类错误，未核实。
- 可能 2 的两个来源之中，本项目的 GPU 侧清理与 panthor 相同（第 6.1 节），CPU 侧清零经过的映射未确认（第 3.4 节）。
- 开发板对照的次序：第 7.2 节的 `GPU_UNCACHED` 对照与第 7.1 节的 `DSB SY` 对照各改一项，分开测量，复现率各记一行。
