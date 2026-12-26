# 共享后备存储的设计

本文件写判定次序、`Flags2` 的置位、适配器上的链与锁、取用与销毁。系统侧的核对与 `pBackingStore` 的性质见 [platform.md](platform.md)。

## 概述

| 对象 | 内容 | 归属 |
|---|---|---|
| `RKG_ALLOC.KmdShared` | 1 = 这块分配在私有数据里带了新位且判定通过 | 分配对象的一个字段（`alloc.c`），建分配时写一次 |
| `RKG_ALLOC.KmdBacking` | 系统交来的后备存储地址（最近一次为准；NULL = 系统未交来） | 分配对象的一个字段，只经 `alloc.c` 的包装读写 |
| `RKG_BSTOR_ENTRY` | 链节点：分配句柄、归属进程、`Label`、尺寸、地址 | 适配器的链 `RKG_BSTOR_DEV.List`，`SetAllocationBackingStore` 成功时建、销毁分配时摘掉 |
| `RKG_BSTOR_DEV` | 特性开关、链、互斥量、各拒绝原因的计数 | `GPU_DEVICE` 的尾部，`StartDevice` 重建 |
| `RKG_BSTOR_VIEW` | 取用方拿到的地址、大小、分配引用与持着的互斥量 | 调用方的栈上，`RkgBstorRelease` 放锁、放引用并清零 |
| `RKG_BSTOR_LOCKED` | 锁住的一段视图：这段页的 MDL 与锁住页的系统映射 | 调用方的栈上，`RkgBstorViewUnlockRange` 解除映射、解锁、释放 MDL 并清零 |

- 分配对象的布局只在 `alloc.c` 里可见。`bstor.c` 只经三条包装访问：`RkgAllocRefByHandle`（取引用）、`RkgAllocUnref`（放引用）、`RkgAllocBstorBackingSet`（校验新位并读/写地址）。链节点自带取用所需的几项，因此摘链与查找都不必碰分配对象的内部。
- 链节点在非分页池，分配对象也在非分页池。互斥量是 `KGUARDED_MUTEX`（APC 级），持锁时可以查看节点、取一个引用、分配一个节点、读写后备存储的视图，不写日志。

## KMD-MEM-BSTOR-NEW 建分配时的判定

用户态在分配私有数据 `RKG_ALLOC_PRIV2.Base.Flags` 里置新位 `RKG_ALLOC_PRIV_F_SHARE_KMD`（`0x0080`）。`alloc.c` 在建分配时调纯函数 `RkgBstorAllocVerdict`，按下面的次序得到结果；不带这一位的分配不调判定之后的任何新代码，输出与改动前逐字节相同。

| 次序 | 条件 | 结果 | 原因码（日志里的名称） |
|---|---|---|---|
| 0 | 私有数据没有 `RKG_ALLOC_PRIV_F_SHARE_KMD` | 不请求，按普通分配建 | `not requested (no RKG_ALLOC_PRIV_F_SHARE_KMD)` |
| 1 | 系统没有打开这个特性（`Bstor.OsEnabled` 为 0） | 拒绝 | `the OS did not enable SHARE_BACKING_STORE_WITH_KMD` |
| 2 | 段集合不是 `0x1`（只有光圈段） | 拒绝 | `the segment set is not only the aperture segment` |
| 3 | 不是共享分配（`DXGK_CREATEALLOCATIONFLAGS.Resource` 为 0） | 拒绝 | `the allocation is not shared (flags.Resource is 0)` |
| 4 | 后备是已有系统内存（跨适配器堆） | 拒绝 | `the allocation is backed by existing system memory` |
| 5 | 带 `RKG_ALLOC_PRIV_F_SCANOUT` | 拒绝 | `the allocation is a scanout primary (F_SCANOUT)` |
| 6 | 带 `RKG_ALLOC_PRIV_F_SCANOUT_TEST` | 拒绝 | `the allocation is a scanout test allocation (F_SCANOUT_TEST)` |
| 7 | 带 `RKG_ALLOC_PRIV_F_DISPLAYABLE` | 拒绝 | `the allocation is a displayable candidate (F_DISPLAYABLE)` |
| — | 以上都不满足 | 接受 | `accepted` |

拒绝回 `STATUS_INVALID_PARAMETER`，建分配失败；日志写分配序号、私有数据的 `Flags`、段集合、共享与否、已有系统内存与否、特性开关，同一原因只写第一次（之后只计数）。接受时：

- 分配对象的 `KmdShared` 置 1，`KmdBacking` 清 NULL。
- `DXGK_ALLOCATIONINFO.Flags2.Value` 置 `0x1`（只置 `ShareBackingStoreWithKmd`，其余位 0）。这个字段在头文件里只在 3.0 及以上接口和 64 位构建可见 [SDK: shared/d3dkmddi.h:3850-3871、:3944-3954]，所以置位在 `#if` 里，2.7 与 2.9 档不编这段。
- `FlagsWddm2.CpuVisible` 写 1。判定已排除主表面与可显示候选，能走到这里的分配段集合恒为 `0x1`，光圈段的后备是系统内存，分配天然对 CPU 可见。

### 为什么这样判

- **"是否共享分配"用 `DXGK_CREATEALLOCATIONFLAGS.Resource`**。驱动看不到 `CreateShared`：`DXGK_CREATEALLOCATIONFLAGS` 只有一个 `Resource` 位 [SDK: shared/d3dkmddi.h:3977-3987]，而用户态的 `CreateShared` 必带 `CreateResource`。真正的"共享"由 dxgmms2 在建分配时独立核（见 [platform.md](platform.md)），驱动这一层只用来拒绝明显不满足的请求。`PermanentSysMem` 的报法也用同一判据。
- **段集合只接受 `0x1`**。系统要求共享后备存储的分配"only in the aperture memory segment"；本驱动只向 VidMm 报一个段（光圈段），合法集合就是 `0x1`。
- **已有系统内存取跨适配器堆**。本驱动唯一会由应用交来内存的分配是 D3D12 的跨适配器堆（`RkgStdCreateFlags` 的 `Heap`），`FlagsWddm2.ExistingSysMem` 本驱动从不报 1，所以判定用这个来源，而不是一个恒 0 的入参。
- **三个上屏位一律拒绝**。上屏分配的后备由 VidMm 按段放置，扫描控制器按物理地址读；共享后备存储交出的是系统空间的一个视图，两者不能同时成立。主表面（`F_SCANOUT`）、扫描测试分配（`F_SCANOUT_TEST`）与可显示候选（`F_DISPLAYABLE`）都排除。

## KMD-MEM-BSTOR-DDI SetAllocationBackingStore

`DxgkDdiSetAllocationBackingStore` 在 3.0 起的初始化表里有槽位，3.0 及以上接口才拷这个字段 [SDK: shared/d3dkmddi.h:929-946]。本驱动在 30、31、32 档恒挂 `RkgDxgkSetAllocationBackingStore`（不看开关 `NewDdiStubs`）；27、29 档没有这个槽位。

| 次序 | 条件 | 返回 | 原因码 |
|---|---|---|---|
| 1 | 特性开关为 0 | `STATUS_NOT_SUPPORTED` | `RKG_BSTOR_R_OS_OFF` |
| 2 | 入参为空 | `STATUS_INVALID_PARAMETER` | `RKG_BSTOR_R_ARGS` |
| 3 | `pBackingStore` 为空或不是 4 KiB 对齐 | `STATUS_INVALID_PARAMETER` | `RKG_BSTOR_R_ADDR` |
| 4 | `hDriverAllocation` 不是本驱动带新位建的分配，或已销毁 | `STATUS_INVALID_PARAMETER` | `RKG_BSTOR_R_HANDLE` |
| 5 | 链节点分不到 | `STATUS_NO_MEMORY`（把刚写进分配的地址改回原值） | `RKG_BSTOR_R_NO_MEMORY` |
| — | 通过 | `STATUS_SUCCESS` | — |

- 第 4、5 步与记地址、挂链在同一次持互斥量里做。销毁分配先置"已销毁"、再持同一把互斥量摘链，所以两者不会交错成"校验通过之后分配被销毁、节点仍然挂上链"。日志在放锁之后写。
- 成功时记地址、挂链、写一行 `I`：分配句柄、地址、尺寸、归属进程号、`Label`，重复调用加一句 "replaced the previous address"。同一分配可以再调一次：让出并丢弃提交之后 `Reclaim` 会以新地址再调，驱动以最近一次给的指针为准，覆盖 `KmdBacking` 与节点里的地址。
- 地址本身不做访问与校验之外的处理；`pBackingStore` 是节对象的系统空间视图，可分页（见 [platform.md](platform.md)）。

## KMD-MEM-BSTOR-USE 取用与销毁

| 函数 | 做什么 | IRQL |
|---|---|---|
| `RkgBstorAcquire(Dev, Owner, Label, &View)` | 持互斥量按"归属进程 + `Label`"找有地址的节点，取一个分配引用，回地址与大小。成功时持着互斥量返回；没找到或取不到引用时放锁返回 | 在 PASSIVE 调用，成功返回后是 APC |
| `RkgBstorRelease(&View)` | 放互斥量，再放分配引用，清视图 | 持锁时在 APC 调用，返回后是 PASSIVE |
| `RkgBstorViewRead(&View, Offset, Dst, Bytes, &Done)` | 经 `MmCopyMemory(MM_COPY_MEMORY_VIRTUAL)` 读视图的一段（1～64 字节）进栈上的中转缓冲，读全才拷给调用方；视图已解除时返回失败码，不蓝屏 | 在取用与放锁之间（APC） |
| `RkgBstorViewLockRange(&View, Offset, Bytes, &Lk)` | 锁住这一段（1～64 字节）的页并把这些页另映射一份：`IoAllocateMdl` → `MmProbeAndLockPages` → `MmMapLockedPagesSpecifyCache`，回 MDL 与锁住页的系统映射；每条失败路径按反序收回已取的资源 | 在取用与放锁之间（APC） |
| `RkgBstorViewUnlockRange(&Lk)` | 解除那份映射、解锁、释放 MDL 并清零两项；`Mdl` 为 NULL 时不做 | 在取用与放锁之间（APC） |
| `RkgBstorViewWrite(&View, Offset, Src, Bytes, &Done)` | 先按同一段做核对读（同 `RkgBstorViewRead`），读不全就不写；读全之后锁住这几页，只经锁住页的映射写，写完解除映射与锁 | 在取用与放锁之间（APC） |
| `RkgBstorOnDestroy(Dev, hAlloc)` | 持互斥量摘链、清分配记下的地址，放锁后释放节点 | PASSIVE |
| `RkgBstorStopDev(Dev, Why)` | 停止与拆除时排空链：持互斥量摘下全部节点，放锁后逐个写 `W` 并释放，不访问分配对象 | PASSIVE |

- `Owner` 为 NULL 时只按 `Label` 找。
- 取用方从 `RkgBstorAcquire` 到 `RkgBstorRelease` 一直持着互斥量。销毁分配（`RkgBstorOnDestroy`）与换地址（`SetAllocationBackingStore` 再调一次）都取同一把互斥量，因此它们等在途的访问结束才向系统返回，系统不会在访问中途因这两种操作解除视图。
- 取用方持锁期间只做有界的拷贝：不写日志、不取别的锁，除两个视图读写函数之外不再调本模块的函数（互斥量不可重入）。日志与拒绝行在 `RkgBstorRelease` 之后写。
- 取用函数另持一个分配引用，分配对象不会在视图有效期间被释放。取引用时核对句柄仍是带新位建的、未销毁的分配。
- 系统解除视图（让出并丢弃提交）时不调任何 DDI，驱动不知道地址已经失效，互斥量挡不住这一种；视图因此只在一次短的段落内用完，不跨系统调用的返回，并且只经两个视图读写函数访问（见下一节）。
- 销毁在 `DestroyAllocation` 里做：放创建引用之前摘链，之后取用方找不到它。销毁是系统最后一次碰这块分配，此时不再有后备存储地址。
- `DestroyAllocation` 是驱动得知分配销毁的唯一 DDI，摘链不能提前。用户态的销毁请求缺省由系统推迟，到达 `DestroyAllocation` 之前的查询仍找得到原 `Label`（见 [platform.md](platform.md) 的"生命周期"一节）。

### 访问规则

- 只在 PASSIVE（至多 APC）访问这块内存。分区页的映射没有 MDL 锁页，DISPATCH 及以上不能碰。
- 已经确认系统交来的是可分页的系统空间视图（见 [platform.md](platform.md)），但本驱动现在不放宽：取用接口标 `_IRQL_requires_(PASSIVE_LEVEL)`，调用方在 PASSIVE 用完。
- 取用方不写页表、不上 GPU 访问这条地址：它是 CPU 视角的系统空间视图，与分配的 GPU 虚拟地址无关。
- 不按记下的地址直接读写。解除视图的那一刻驱动收不到任何 DDI，也挡不住：让出与丢弃提交没有驱动回调，驻留通知只发给带 `ExplicitResidencyNotification` 的分配（它只能与 `AccessedPhysically` 同置，共享后备存储的分配两者都不带）。按已经解除的系统空间地址直接读写会蓝屏。
- 读经 `RkgBstorViewRead`，用 `MmCopyMemory(MM_COPY_MEMORY_VIRTUAL)`。WDK 原文："If the caller does not control the lifetime of the allocation containing the specified source address, MmCopyMemory might fail or might return inconsistent data, but will not cause a system crash—even for system addresses that are invalid and would trigger a bug check if referenced directly"；不在内存里的页它会先调入；IRQL 至多 `APC_LEVEL`；目标缓冲必须是非分页内存，驱动用栈上的中转缓冲（线程运行期间内核栈常驻）`[参考: ext-src/cpu-gpu-coherency/nf-ntddk-mmcopymemory.md]`。读不全时返回失败码，调用方写拒绝行。
- 写经 `RkgBstorViewWrite`，三步：先按同一段做一次核对读，读不全就一个字节也不写；再锁住这几页、把锁住的页另映射一份，只经这份映射写；写完解除映射、解锁、释放 MDL。
  - 核对读挡住的是最常见的一种：视图早已解除。`MmCopyMemory` 对失效的系统地址返回失败码而不蓝屏（上一条的原文）。
  - 锁页与映射：`IoAllocateMdl` 描述这一段之后，`MmProbeAndLockPages(Mdl, KernelMode, IoWriteAccess)` 在 `__try/__except` 里调（[推断]：说明页只写"这几页不支持所请求的操作"时抛异常，没有单独写"已解除的系统地址"，也没有限定 `UserMode`；驱动接住、不写，回异常码。核对读留在锁页之前，锁页只在核对读与锁页之间的几条指令里才可能遇到已解除的地址）；锁住之后 `MmMapLockedPagesSpecifyCache(Mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute)` 取这一段的系统映射，说明页写明它要求"physical pages that are locked down"、`BugCheckOnFailure` 传 `FALSE`、映射不了回 `NULL` `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-mmmaplockedpagesspecifycache.md:50、:66、:74]`。
  - 收回的顺序：`MmUnmapLockedPages`（解除本驱动建的那一份映射）→ `MmUnlockPages`（解锁，每次锁页都要有一次 `[参考: ext-src/ms-ddi-mmprobeandlockpages/nf-wdm-mmprobeandlockpages.md:92]`）→ `IoFreeMdl`。每条失败路径按反序收回：MDL 分不到就什么都不做；锁页抛异常时释放 MDL；映射不了时解锁、释放 MDL。说明页写明锁页建起的 MDL 由 `MmUnlockPages` 顺带放掉映射 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-mmgetsystemaddressformdlsafe.md:84]`，本驱动仍显式成对调用 `MmMapLockedPagesSpecifyCache` 与 `MmUnmapLockedPages`：说明页允许显式解除这份映射 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-mmunmaplockedpages.md:48]`，先解除映射再解锁使两条路径只有一种收法（kshim 的 `MmUnlockPages` 也要求先解除映射）。
  - IRQL：锁页对可分页的地址要求"IRQL <= APC_LEVEL" `[参考: ext-src/ms-ddi-mmprobeandlockpages/nf-wdm-mmprobeandlockpages.md:100]`，视图可分页（见 [platform.md](platform.md)），持 `Dev->Bstor.Lock`（APC 级）时满足；`IoAllocateMdl`、`MmMapLockedPagesSpecifyCache`（`KernelMode`）、`MmUnmapLockedPages`（系统空间的映射）、`MmUnlockPages` 与 `IoFreeMdl` 都可在至多 `DISPATCH_LEVEL` 调用 `[SDK: wdm.h:33532、29625、29693、29409、34635]`。
- 锁页挡住的情形：核对读与写入之间（几条指令）系统解除了视图。写入落在仍锁住的物理页上，不缺页；这几页此后不再属于视图，写它们不影响任何人，解锁之后由系统回收。说明页写明锁页的用途："This ensures the pages cannot be freed and reallocated while a device driver (or hardware) is still using them" `[参考: ext-src/ms-ddi-mmprobeandlockpages/nf-wdm-mmprobeandlockpages.md:48]`。
- 锁页挡不住的情形：视图早已解除、同一段系统地址又被别的映射占用。锁页只核对这几页允许写，不保证虚拟地址："This routine does not provide any guarantees about the virtual address that describes these pages (that is, the virtual address might be unmapped, reused, and so on). However, the physical pages are guaranteed to be locked on successful return" `[参考: ext-src/ms-ddi-mmprobeandlockpages/nf-wdm-mmprobeandlockpages.md:102]`；核对读与锁页都成功，锁住并写进的是别人的页。驱动收不到视图解除的通知，认不出地址换了主人（见 [platform.md](platform.md) 的"生命周期"），这一种仍靠下一条的调用方规则。
- 调用方的规则：取用期间保持这块分配的 `Lock2` 映射。含 CPU 映射的分配让出被系统拒绝（开发板实测 `nt=0xC000000D offered=0`，见[系统规则 › 让出](../../../external/dxgkrnl/paging-segments.md)），视图因而不会被丢弃提交解除，"视图早已解除、地址被别的映射占用"这一种不出现。反汇编显示这条拒绝取决于 `DxgkVidMmAllowFailOnOfferReclaimErrors` 的返回值，返回 0 时系统仍然让出；这一种情形没有在开发板上见过。`kmtprobe bstor` 在 `Lock2` 与 `Unlock2` 之间发 `0x816`，满足这条规则。

## 并发与锁

- `Dev->Bstor.Lock` 是叶子锁：持它时不拿别的锁、不写日志、不等待。链上的查找、挂链、摘链、取引用、记地址与取用方对视图的读写都在它下面。
- 持锁时处于 APC 级，可以访问可分页的视图；取用方的拷贝可能缺页，销毁分配与换地址在这段时间里等待。
- 大模块共用的锁序表（`driver/wddmif.h` 第 10 节）之外不新增它：它只护自己的链，与日志环的锁一样是叶子锁。
- `StartDevice` 重建链与互斥量。正常路径上 `StopDevice` 之前分配都已销毁，链为空。
- 停止与拆除时排空链（`RkgBstorStopDev`）：`StopDevice`、`RemoveDevice` 各调一次，`StartDevice` 重建链头之前也调一次。链上还有节点说明有分配没有收到 `DestroyAllocation`；这些节点此后不再有用（重建链头之后找不到，`RemoveDevice` 之后适配器对象被释放），持互斥量摘下，放锁后逐个写 `W` 并释放，不让它们泄漏。不访问分配对象本身：节点不持分配引用；之后若系统仍调 `DestroyAllocation`，`RkgBstorOnDestroy` 找不到节点，只清分配记下的地址。链从未初始化（`AddDevice` 清零之后没有经过 `StartDevice`）时是空操作。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 判定做成纯函数 `RkgBstorAllocVerdict` | 建分配路径的判定与主机单测编同一份，48 格逐格核对 | 直接在 `alloc.c` 里写一串 `if` | 本模块 `KMD-MEM-BSTOR` 组 |
| 链节点保存取用所需的几项，不暴露 `RKG_ALLOC` 布局 | `alloc.c` 的对象布局私有，`bstor.c` 只经包装访问 | 把链节点嵌进 `RKG_ALLOC` | 本文件"概述" |
| 已实现的槽位不看开关恒挂 | 真实现的 DDI 不应受记录桩开关控制；`H37` 按级别核对 | 与其余槽位一样受 `NewDdiStubs` 控制 | 接口升级模块的 `reference.md` |
| 重复调用覆盖地址、不另建节点 | `Reclaim` 重新提交时系统以新地址再调一次 | 拒绝第二次调用 | [platform.md](platform.md) |
| 视图只在一次短的段落内有效 | 系统解除视图时不调 DDI，驱动无法知道地址失效 | 长期持有视图 | [platform.md](platform.md) |
| 取用方持互斥量访问视图 | 销毁分配与换地址之后系统解除旧视图；只持分配引用保不住视图，访问中途被解除时读写的是无效的系统地址 | 只持分配引用、放锁之后再访问 | [platform.md](platform.md) 的"生命周期" |
| 读用 `MmCopyMemory`，写经锁页的 MDL 与它的映射、锁页之前先核对读 | 丢弃提交解除视图时没有 DDI，互斥量挡不住：`MmCopyMemory` 对无效的系统地址返回失败码而不蓝屏；锁住的页不受视图解除影响，写入不经过那个随时可能失效的地址 | 按记下的地址直接 `RtlCopyMemory`；只锁页、仍经记下的地址写（锁页不保证虚拟地址）；建地址时就锁住整块视图（常驻，与系统的让出与丢弃提交相冲突，无参考） | 本文件"访问规则"；`ext-src/cpu-gpu-coherency/nf-ntddk-mmcopymemory.md`、`ext-src/ms-ddi-mmprobeandlockpages/nf-wdm-mmprobeandlockpages.md` |
