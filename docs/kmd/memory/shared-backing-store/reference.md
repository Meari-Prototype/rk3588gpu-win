# 共享后备存储的接口

## DxgkDdiSetAllocationBackingStore

| 项 | 内容 |
|---|---|
| 首参 | `hAdapter` |
| 入参 | `DXGKARG_SETALLOCATIONBACKINGSTORE.hDriverAllocation`（`CreateAllocation` 回的驱动句柄）、`pBackingStore`（系统空间地址）[SDK: shared/d3dkmddi.h:929-933] |
| IRQL | PASSIVE [SDK: shared/d3dkmddi.h:939-946] |
| 返回 | `SUCCESS`、`NOT_SUPPORTED`（特性没打开）、`INVALID_PARAMETER`（参数不合格）、`NO_MEMORY`（链节点分不到） |
| 挂表 | 30、31、32 档恒挂；27、29 档没有这个槽位。槽位是否存在由编译级别定，`ddilevel.h` 的 `RkgDdiNewSlotHooked` 对本槽位不看开关 |

调用次序与返回条件见 [design.md](design.md#kmd-mem-bstor-ddi-setallocationbackingstore)。

## 建分配的判定

纯函数 `RkgBstorAllocVerdict(PrivFlags, SegSet, Shared, ExistingSysMem, OsEnabled)` 的入参与结果：

| 入参 | 来源 | 取值 |
|---|---|---|
| `PrivFlags` | 分配私有数据 `RKG_ALLOC_PRIV2.Base.Flags` | 新位 `RKG_ALLOC_PRIV_F_SHARE_KMD` = `0x0080`；其余位不参与判定 |
| `SegSet` | 分配上报表的读/写段集合 | `0x1` = 只有光圈段（接受）；`0x2`、`0x3` 拒绝 |
| `Shared` | `DXGK_CREATEALLOCATIONFLAGS.Resource` | 1 = 共享分配 |
| `ExistingSysMem` | 跨适配器堆（`RkgStdCreateFlags` 的 `Heap`） | 1 = 后备是已有系统内存 |
| `OsEnabled` | `StartDevice` 查询的特性开关 | 1 = 系统允许打开 |

结果码与原因名：

| 值 | 常量 | 日志里的名称 |
|---|---|---|
| 0 | `RKG_BSTOR_ALLOC_NOT_REQUESTED` | `not requested (no RKG_ALLOC_PRIV_F_SHARE_KMD)` |
| 1 | `RKG_BSTOR_ALLOC_OK` | `accepted` |
| 2 | `RKG_BSTOR_R_OS_OFF` | `the OS did not enable SHARE_BACKING_STORE_WITH_KMD` |
| 3 | `RKG_BSTOR_R_SEGMENT_SET` | `the segment set is not only the aperture segment` |
| 4 | `RKG_BSTOR_R_NOT_SHARED` | `the allocation is not shared (flags.Resource is 0)` |
| 5 | `RKG_BSTOR_R_EXISTING_SYSMEM` | `the allocation is backed by existing system memory` |
| 6 | `RKG_BSTOR_R_SCANOUT` | `the allocation is a scanout primary (F_SCANOUT)` |
| 7 | `RKG_BSTOR_R_SCANOUT_TEST` | `the allocation is a scanout test allocation (F_SCANOUT_TEST)` |
| 8 | `RKG_BSTOR_R_DISPLAYABLE` | `the allocation is a displayable candidate (F_DISPLAYABLE)` |
| 9 | `RKG_BSTOR_R_ARGS` | `the DDI arguments are NULL` |
| 10 | `RKG_BSTOR_R_ADDR` | `the backing store address is NULL or not page aligned` |
| 11 | `RKG_BSTOR_R_HANDLE` | `the allocation handle is not a shared allocation of this driver` |
| 12 | `RKG_BSTOR_R_NO_MEMORY` | `out of memory for the backing store entry` |

地址检查 `RkgBstorBackingOk(Backing)`：非 0 且低 12 位为 0 回 1。

## 分配私有数据

`RKG_ALLOC_PRIV.Flags`（`uint16_t`）的新位：

| 位 | 名称 | 含义 |
|---|---|---|
| `0x0080` | `RKG_ALLOC_PRIV_F_SHARE_KMD` | 用户态要求这块分配的后备存储与内核共享；判定通过才置 `Flags2` |

已有的位不变：`0x1`、`0x2`、`0x4`、`0x8`、`0x10`、`0x20` 的语义见[分配与共享的接口](../allocations/reference.md#分配级私有数据)。

## 上报给 VidMm 的字段（带新位的分配）

| 字段 | 值 |
|---|---|
| `Flags2.Value` | `0x1`（只置 `ShareBackingStoreWithKmd`，其余位 0）；只在 3.0 及以上接口与 64 位构建存在 [SDK: shared/d3dkmddi.h:3850-3871、:3944-3954] |
| `FlagsWddm2.CpuVisible` | 1 |
| 段号与读/写集合 | 与同样私有数据不带新位时相同；判定只接受集合 `0x1` |

## 取用接口

| 函数 | 入参 | 出参 / 返回 |
|---|---|---|
| `RkgBstorAcquire` | 适配器、归属进程（可为 NULL）、`Label` | `RKG_BSTOR_VIEW`（地址、大小、分配引用）；`STATUS_SUCCESS` / `STATUS_NOT_FOUND` |
| `RkgBstorRelease` | 视图 | 放互斥量、放引用并清零 |
| `RkgBstorViewRead` | 视图、偏移、目标缓冲、字节数（1～64）、`&Done` | `STATUS_SUCCESS`（读全）；视图已解除时 `MmCopyMemory` 的失败码，`MmCopyMemory` 返回成功而没有读全时 `STATUS_PARTIAL_COPY`；参数越界 `STATUS_INVALID_PARAMETER`。`Done` 是实际拷贝的字节数 |
| `RkgBstorViewLockRange` | 视图、偏移、字节数（1～64）、`&Lk`（`RKG_BSTOR_LOCKED`） | `STATUS_SUCCESS` 时 `Lk.Mdl` 与 `Lk.Sys` 都非空：`Mdl` 锁住这一段，`Sys` 是这段第一个字节的系统映射；参数越界 `STATUS_INVALID_PARAMETER`；`IoAllocateMdl` 分不到或映射不了 `STATUS_INSUFFICIENT_RESOURCES`；`MmProbeAndLockPages` 抛异常（视图已解除的一类）回异常码 |
| `RkgBstorViewUnlockRange` | `&Lk` | 无（解除映射、解锁、释放 MDL 并清零两项；`Mdl` 为 NULL 时不做） |
| `RkgBstorViewWrite` | 视图、偏移、源缓冲、字节数（1～64）、`&Done` | 先核对读，失败码同 `RkgBstorViewRead` 且一个字节也不写；再锁页，失败码同 `RkgBstorViewLockRange` 且 `Done` 为 0；锁住之后经锁住的映射写入并回 `STATUS_SUCCESS`，`Done` 是写入的字节数 |
| `RkgBstorOnDestroy` | 适配器、分配句柄 | 无（摘链、清地址） |
| `RkgBstorStopDev` | 适配器、场合名 | 无（`StopDevice`、`RemoveDevice` 与 `StartDevice` 重建链头之前排空链；链从未初始化时是空操作） |

`RkgBstorAcquire` 在 PASSIVE 调用。成功时持有一个分配引用，并持着适配器的共享后备存储互斥量返回（APC 级），用完必须调 `RkgBstorRelease`；其间不写日志、不取别的锁，除 `RkgBstorViewRead`、`RkgBstorViewWrite` 与 `RkgBstorViewLockRange` / `RkgBstorViewUnlockRange` 之外不再调本模块的函数。视图地址可能已被系统解除，读写只经这几个函数，规则见 [design.md](design.md#访问规则)。

## Escape 0x816 BSTOR_PEEK

诊断类 Escape，管理级 + Level 2（`RKGPU_ESCF_DIAG2`），按 `Label` 找一块共享分配的后备存储，读 16 字节；`Flags` 的 bit0 置位时先写 16 字节再读。参数结构与静态断言在 `driver/rk3588gpu_wddm.h` §4，分发点是 `driver/escape.c` 的 `RkgEscBstorPeek`。

入参 `rkgpu_esc_bstor_in`（32 字节）：

| 字段 | 偏移 | 含义 |
|---|---|---|
| `Label` | 0 | `RKG_ALLOC_PRIV.Label` 的值；只按值比较，不解引用 |
| `Offset` | 8 | 后备存储里的字节偏移；`Offset` + 16 不得超过分配尺寸 |
| `Flags` | 12 | 只认 bit0（`RKGPU_ESC_BSTOR_F_WRITE` = 1）：先写 `Write[16]` 再读；其余位非 0 回 `STATUS_INVALID_PARAMETER` |
| `Write[16]` | 16 | bit0 置位时写进 `Offset` 处的 16 字节 |

出参 `rkgpu_esc_bstor_out`（24 字节）：

| 字段 | 偏移 | 含义 |
|---|---|---|
| `Found` | 0 | 0 = 没有找到（信封 `status` 成功）；1 = 找到 |
| `Size` | 4 | 分配尺寸（4 KiB 取整后） |
| `Read[16]` | 8 | `Offset` 处的 16 字节 |

- 归属进程：Escape 分发层已把 `hDevice` 识别为 `RKG_REQ.Device`，有设备时 `Owner = RkgProcessFromHandle(Device->hKmdProcess)`，与 `alloc.c` 的 `RkgAllocCallerProcess` 同一口径（分配归属就是它）；没有 `hDevice` 时 `Owner = NULL`，只按 `Label` 找，日志行写明 `no hDevice, matched by label only`。本码是管理级，分发层已要求 `hDevice`，后一路只是防御。
- 参数拒绝：`Flags` 的其它位非 0、`Offset` + 16 大于分配尺寸，都回 `STATUS_INVALID_PARAMETER`。原因行写出对象（`Label`、归属进程）、字段与取值；同一个码在同一步只写第一次。
- 找不到：`Found` = 0、信封 `status` = `STATUS_SUCCESS`，`Size` 与 `Read` 为 0。分配销毁之后（`RkgBstorOnDestroy` 已摘链）用原 `Label` 也找不到。
- 读写这 16 字节时持着共享后备存储的互斥量（APC 级）；视图只在一次调用内用完，写日志之前先调 `RkgBstorRelease`。这套规则见 [design.md](design.md#kmd-mem-bstor-use-取用与销毁)。
- 读经 `RkgBstorViewRead`（`MmCopyMemory`），写经 `RkgBstorViewWrite`（先核对读，再锁住这 16 字节所在的页、只经锁住页的映射写）。视图已被系统解除（分配让出并被丢弃提交）、不可读或锁不住页时，信封 `status` 是失败码（`MmCopyMemory` 的失败码、`STATUS_PARTIAL_COPY` 或锁页的失败码），出参全 0；写这一步失败时一个字节也不写。拒绝行写出视图地址、`Label`、归属进程、尺寸、偏移、哪一步（`read via MmCopyMemory` 或 `write (check read via MmCopyMemory, then MmProbeAndLockPages)`）、失败码与拷贝的字节数。
- 调用方在调用期间保持这块分配的 `Lock2` 映射：含 CPU 映射的分配让出被系统拒绝，视图不会在调用中途被解除。写入在没有 `Lock2` 映射时仍有驱动挡不住的情形，见 [design.md](design.md#访问规则)。
- 工具：`kmtprobe bstor`（见 [testing.md](testing.md) 与[内核测试工具 › bstor](../../../testing/board/kmt-tools/README.md#bstor共享后备存储的-16-字节往返)）。

## 日志

| 行 | 级别 | 含义 |
|---|---|---|
| `ddi: SetAllocationBackingStore allocation %p: backing store %p size %llx owner pid %p label %llx` | `I` | 记下了地址；重复调用时末尾带 `(replaced the previous address)` |
| `ddi: SetAllocationBackingStore ... -> STATUS_...` | `W` | 拒绝；同一原因只写第一次，行里带原因名与字段原值 |
| `alloc: create %u/%u rejected: share backing store with KMD refused (...)` | `W` | 建分配时拒绝；带私有标志、段集合、共享与否、已有系统内存与否、特性开关，同一原因只写第一次 |
| `bstor: allocation %p leaves the list on destroy (backing store %p)` | `D` | 销毁摘链 |
| `bstor: <stop device\|remove device\|start device (left from the previous start)>: allocation %p (label %llx, size %llx, backing store %p, owner %p, magic %08lx) is still on the list, no DestroyAllocation reached the driver before this point; the list node is freed, the allocation is not touched` | `W` | 停止或拆除时链上还有节点（正常路径上不出现），逐个写出前 4 个后释放 |
| `bstor: <场合>: %lu list nodes freed in total (the first 4 are listed above)` | `W` | 排空的节点多于 4 个时写总数 |
| `escape BSTOR_PEEK: label <值> not found (owner <指针>)`、`… found, size <值> offset <值> flags <值>` | `I` | 0x816 每次调用一行：没找到或读到并写出的 16 字节 |
| `escape BSTOR_PEEK: label <值> owner <指针> acquire -> <状态>, reported found=0` | `W` | 匹配到的分配已销毁或取引用失败，仍按"没找到"回答 |
| `escape BSTOR_PEEK (0x816) refused at <步>: backing store view <地址> (label <值> owner <指针> size <值> offset <值>): <read via MmCopyMemory\|write (check read via MmCopyMemory, then MmProbeAndLockPages)> -> <状态>, <n>/16 bytes: unmapped (offered and discarded), unreadable or not lockable; <nothing written\|the 16 bytes were written before the read failed>` | `W` | 视图读不到或锁不住页：系统已解除视图、页不可读、页锁不住；写已完成而随后的读失败时末段写 `the 16 bytes were written before the read failed`。同一个码在同一步只写第一次，之后只计数 |

## 计数器

| 计数 | 位置 | 含义 |
|---|---|---|
| `Diag.NewDdi[RKG_DDI_NEWSLOT_SETALLOCATIONBACKINGSTORE]` | `RKG_DIAG` | 这个 DDI 被调的次数；"stop device" 的 `ddi counts` 行按名字打出 |
| `Bstor.Refused[RKG_BSTOR_R_*]` | `GPU_DEVICE.Bstor` | 各拒绝原因的累计次数；只在日志的"同一原因只写第一次"里用到，`StartDevice` 清零 |
