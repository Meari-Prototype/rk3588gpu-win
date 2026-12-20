// bstor.h：共享后备存储（DXGK_FEATURE_SHARE_BACKING_STORE_WITH_KMD）的建分配判定、适配器级状态与取用接口。
// 文档：KMD-MEM-BSTOR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 两段：
//   * 纯判定（原因码、RkgBstorAllocVerdict、RkgBstorBackingOk、原因名）：内核与主机单测（test/hosttest_core.c 的
//     KMD-MEM-BSTOR 组）编同一份。实现只在 bstor_calc.c，本段只用定宽整数，不引用 ntddk.h 与 rk3588gpu.h。
//   * 内核侧（状态结构、链节点、DDI 与取用函数的声明）：只在 _KERNEL_MODE 下可见。RKG_BSTOR_DEV 进 GPU_DEVICE
//     的尾部（rk3588gpu.h 在 ntddk.h 之后包含本头，此时 LIST_ENTRY、KGUARDED_MUTEX 已可用）。
//
// 系统只在驱动报支持之后才可能调 SetAllocationBackingStore，所以 StartDevice 先问系统允不允许打开这个特性，结果存
// RKG_BSTOR_DEV.OsEnabled（2.7 档不问，恒 0）。建分配时用户态在私有数据里带 RKG_ALLOC_PRIV_F_SHARE_KMD，判定通过
// 才置 Flags2.ShareBackingStoreWithKmd 与 CpuVisible；系统随后交来后备存储的系统空间视图，驱动记下地址并按"归属进程 +
// 私有数据 Label"交给取用方。规则与依据见 docs/kmd/memory/shared-backing-store/design.md。
#pragma once

#include "rk3588gpu_wddm.h"
#include "ddilevel.h"   // RKG_DDI_LEVEL：3.0 的槽位与入参类型只在 30 档及以上编译

// ---- 判定结果与拒绝原因（RkgBstorAllocVerdict 与各入口共用；每个拒绝原因一个计数，日志同一原因只写第一次） ----------
// 0 = 私有数据没有 RKG_ALLOC_PRIV_F_SHARE_KMD：按普通分配建，不调判定之后的任何新代码，输出与不带这一位时逐字节相同。
#define RKG_BSTOR_ALLOC_NOT_REQUESTED 0u    // 没有新位
#define RKG_BSTOR_ALLOC_OK            1u    // 可以共享：置 Flags2.ShareBackingStoreWithKmd、CpuVisible = 1
#define RKG_BSTOR_R_OS_OFF            2u    // 系统没有打开 SHARE_BACKING_STORE_WITH_KMD（StartDevice 查询为关）
#define RKG_BSTOR_R_SEGMENT_SET       3u    // 段集合不是只有光圈段（0x1），系统与驱动都不接受
#define RKG_BSTOR_R_NOT_SHARED        4u    // 不是共享分配（DXGK_CREATEALLOCATIONFLAGS.Resource 为 0）
#define RKG_BSTOR_R_EXISTING_SYSMEM   5u    // 后备是已有系统内存（跨适配器堆）
#define RKG_BSTOR_R_SCANOUT           6u    // 带 RKG_ALLOC_PRIV_F_SCANOUT（主表面）
#define RKG_BSTOR_R_SCANOUT_TEST      7u    // 带 RKG_ALLOC_PRIV_F_SCANOUT_TEST（扫描测试分配）
#define RKG_BSTOR_R_DISPLAYABLE       8u    // 带 RKG_ALLOC_PRIV_F_DISPLAYABLE（可显示候选）
#define RKG_BSTOR_R_ARGS              9u    // SetAllocationBackingStore 的入参为空
#define RKG_BSTOR_R_ADDR             10u    // pBackingStore 为空或不是 4 KiB 对齐
#define RKG_BSTOR_R_HANDLE           11u    // hDriverAllocation 不是本驱动的共享分配（或已销毁）
#define RKG_BSTOR_R_NO_MEMORY        12u    // 链节点分配失败
#define RKG_BSTOR_R_COUNT            13u    // 原因码的个数（计数数组的长度）

// 建分配时"能不能共享后备存储"的判定。次序固定（design.md 的 KMD-MEM-BSTOR-NEW 一节）：
//   新位在不在 → 系统开没开 → 段集合只有光圈段 → 共享分配 → 没有已有系统内存与三个上屏标志位。
// 返回 RKG_BSTOR_ALLOC_NOT_REQUESTED、RKG_BSTOR_ALLOC_OK 或 RKG_BSTOR_R_* 之一。纯函数，任意 IRQL 可调。
uint32_t RkgBstorAllocVerdict(uint32_t PrivFlags, uint32_t SegSet, uint32_t Shared, uint32_t ExistingSysMem,
                              uint32_t OsEnabled);
// 后备存储地址能不能用：非 0 且按 4 KiB 页对齐（系统给的是节对象的整页系统空间视图）。返回 1 = 可以。纯函数。
uint32_t RkgBstorBackingOk(uint64_t Backing);
// 判定结果 / 拒绝原因的英文名（日志用；不认识的值回 "?"）。纯函数。
const char *RkgBstorReasonName(uint32_t Reason);

// 内核侧的判据是"这个编译单元有完整的内核头"（照 dispout_hpd.h 的 _NTDDK_ 用法）：驱动源文件经 rk3588gpu.h 包含
// ntddk.h，此时 _NTDDK_ 已定义；纯函数文件 bstor_calc.c（内核与主机两处都编）与主机单测没有 ntddk.h，这一整段跳过。
#if defined(_NTDDK_)

// rk3588gpu.h 稍后定义的 GPU_DEVICE 与 render.h 稍后定义的 RKG_PROCESS：本头被 rk3588gpu.h 先包含，只能前向声明。
struct _GPU_DEVICE;
struct _RKG_PROCESS;

#define RKG_BSTOR_ENTRY_MAGIC 0x42474B52u   // 'R','K','G','B'（RKG_BSTOR_ENTRY.Magic）

// 链节点：一次 SetAllocationBackingStore 成功的分配一个。挂在 RKG_BSTOR_DEV.List 上，出链时释放。
// 分配对象 RKG_ALLOC 的布局只在 alloc.c 里可见，节点只保存取用所需的几项；释放分配对象之后取用函数找不到它。
typedef struct _RKG_BSTOR_ENTRY {
  LIST_ENTRY              Link;       // Dev->Bstor.List
  uint32_t                Magic;      // RKG_BSTOR_ENTRY_MAGIC
  HANDLE                  hAlloc;     // CreateAllocation 返回给系统的 hAllocation（RKG_ALLOC*，只经 alloc.c 的包装使用）
  struct _RKG_PROCESS    *Owner;      // 建分配时记下的归属进程（与 RKG_ALLOC.Owner 同一指针，只比较、不解引用）
  uint64_t                Label;      // RKG_ALLOC_PRIV.Label（用户态放的标签指针值）
  uint64_t                Size;       // RKG_ALLOC.Size（4 KiB 取整后，与 DXGK_ALLOCATIONINFO.Size 同）
  void                   *Addr;      //  最近一次系统给的 pBackingStore；NULL = 还没记过
} RKG_BSTOR_ENTRY;

typedef struct _RKG_BSTOR_DEV {
  ULONG          OsEnabled;                  // 1 = 系统允许驱动打开这个特性（StartDevice 问一次；2.7 档不问，恒 0）
  volatile LONG  Refused[RKG_BSTOR_R_COUNT]; // 各拒绝原因的累计次数（RkgBstorNoteRefusal）；日志同一原因只写第一次
  LIST_ENTRY     List;                       // RKG_BSTOR_ENTRY 链；StartDevice 重建，StopDevice / RemoveDevice 排空
  KGUARDED_MUTEX Lock;                       // 护 List 与各节点的 Addr（StartDevice 初始化；只在 PASSIVE 取）
} RKG_BSTOR_DEV;

// 取用函数交出的视图：地址、大小、持有的分配引用与持着的锁。取用成功时持着 RKG_BSTOR_DEV.Lock 返回，RkgBstorRelease
// 放锁并放引用：销毁分配与换地址都取这把锁，等在途的访问结束才向系统返回。系统解除视图（让出并丢弃提交）时不调
// 任何 DDI，这把锁挡不住，Addr 可能已经失效：取用方不按 Addr 直接读写，一律经 RkgBstorViewRead / RkgBstorViewWrite
// （见 design.md 的访问规则）。
typedef struct _RKG_BSTOR_VIEW {
  void               *Addr;     // 后备存储的系统空间视图（最近一次 SetAllocationBackingStore 给的地址）
  uint64_t            Size;     // 分配尺寸（RKG_BSTOR_ENTRY.Size）
  void               *Alloc;    // 持有的分配引用（不透明，RkgBstorRelease 用它放引用）
  struct _GPU_DEVICE *Dev;      // 非空 = 持着这个适配器的 Bstor.Lock（RkgBstorRelease 放）
} RKG_BSTOR_VIEW;

// 锁住的一段视图：VIEW 描述的那块后备存储里的 [Offset, Offset + Bytes)。只在 RkgBstorViewLockRange 成功之后有效，用完必须
// 调一次 RkgBstorViewUnlockRange。锁住之后经 Sys 读写这一段，不经 View.Addr：地址可能已被系统解除，锁住的页不会。
// 加锁与解锁单独成函数而不是藏在写函数里，是因为单测要摆出「锁住之后系统解除视图、再经锁住的映射写」的先后：那个窗口只有
// 几条指令，线程竞争复现不了。
typedef struct _RKG_BSTOR_LOCKED {
  PMDL   Mdl;   // 锁住 [Offset, Offset + Bytes) 的 MDL；NULL = 没有锁住
  PUCHAR Sys;   // 锁住的页的系统映射，对应这一段的第一个字节
} RKG_BSTOR_LOCKED;

// alloc.c 交给 bstor.c 的分配快照（RKG_ALLOC 布局私有，bstor.c 不访问）。
typedef struct _RKG_BSTOR_ALLOC_INFO {
  struct _RKG_PROCESS *Owner;     // 建分配时记下的归属进程；没有记到时为 NULL
  uint64_t             Label;     // RKG_ALLOC_PRIV.Label
  uint64_t             Size;      // 分配尺寸（4 KiB 取整后）
  void                *Addr;      // 写地址之前 A->KmdBacking 的原值；NULL = 还没记过
} RKG_BSTOR_ALLOC_INFO;

// ---- 入口（bstor.c 实现） ----------------------------------------------------------------------------------------
// 3.0 起恒挂在初始化表上：系统没有打开特性时写原因返返回 STATUS_NOT_SUPPORTED，参数不合格写原因回
// STATUS_INVALID_PARAMETER，成功记地址、挂链、写一行 'I'。重复调用（Reclaim 重新提交）以新地址覆盖。PASSIVE。
#if RKG_DDI_LEVEL >= 30
NTSTATUS APIENTRY RkgDxgkSetAllocationBackingStore(_In_ HANDLE hAdapter,
                                                   _In_ const DXGKARG_SETALLOCATIONBACKINGSTORE *pArgs);
#endif
// 记一次拒绝（InterlockedIncrement），回这个原因累计的次数（1 = 第一次，调用方写全行）。Reason 越界返回 0。
LONG RkgBstorNoteRefusal(_In_ struct _GPU_DEVICE *Dev, _In_ ULONG Reason);
// 停止与拆除时排空链（device.c 的 StopDevice、RemoveDevice，以及 StartDevice 重建链头之前）：持互斥量摘下全部节点，
// 放锁后逐个写 'W'（Why、分配句柄、Label、尺寸、地址、归属进程）并释放；不访问分配对象。正常路径上链已空，不写日志。
// 链从未初始化（List.Flink 为 NULL）时直接返回。PASSIVE；可重复调用。
VOID RkgBstorStopDev(_In_ struct _GPU_DEVICE *Dev, _In_z_ PCSTR Why);
// 销毁分配之前由 alloc.c 调用（KmdShared 为 1 时）：持互斥量摘链、清分配记下的地址，放锁后释放节点。
// 取用方持同一把锁访问视图，本函数返回时没有在途的访问；之后取用函数找不到它。PASSIVE。
VOID RkgBstorOnDestroy(_In_ struct _GPU_DEVICE *Dev, _In_ HANDLE hAlloc);
// 按"归属进程 + 私有数据 Label"找已记过地址的分配，取一个分配引用后返回地址与大小。找不到返返回 STATUS_NOT_FOUND。
// Owner 为 NULL 时只按 Label 找。在 PASSIVE 调用；成功时持着 Bstor.Lock 返回（APC_LEVEL），用完必须调
// RkgBstorRelease，其间不写日志、不取别的锁，除 RkgBstorViewRead、RkgBstorViewWrite 与 RkgBstorViewLockRange /
// RkgBstorViewUnlockRange 之外不再调本模块的函数。失败时不持锁。
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgBstorAcquire(_In_ struct _GPU_DEVICE *Dev, _In_opt_ struct _RKG_PROCESS *Owner, _In_ ULONG64 Label,
                         _Out_ RKG_BSTOR_VIEW *View);
// 放掉 RkgBstorAcquire 持的锁与分配引用（并把视图清零）。持锁时在 APC_LEVEL 调用，返回时回到 PASSIVE。
_IRQL_requires_max_(APC_LEVEL) VOID RkgBstorRelease(_Inout_ RKG_BSTOR_VIEW *View);
// 读视图 [Offset, Offset + Bytes)：经 MmCopyMemory(MM_COPY_MEMORY_VIRTUAL) 读进栈上的中转缓冲，读全之后拷进 Dst。
// 视图已被系统解除时返回 MmCopyMemory 的失败码（或读不全时 STATUS_PARTIAL_COPY），不蓝屏、Dst 不动。Bytes 为 1～64，
// 范围须在 View->Size 之内，否则返返回 STATUS_INVALID_PARAMETER。*Done（可空）回实际拷贝的字节数。在取用与放锁之间调用。
_IRQL_requires_max_(APC_LEVEL)
NTSTATUS RkgBstorViewRead(_In_ const RKG_BSTOR_VIEW *View, _In_ ULONG64 Offset, _Out_writes_bytes_(Bytes) PVOID Dst,
                          _In_ ULONG Bytes, _Out_opt_ SIZE_T *Done);
// 锁住视图 [Offset, Offset + Bytes) 的页，并把这些页另映射一份到系统空间。成功时填 Lk（Mdl 与 Sys 都非空），调用方经
// Lk->Sys 读写这一段，写完调一次 RkgBstorViewUnlockRange。锁页之后系统解除视图（让出并丢弃提交）不影响这一份映射与锁住的
// 页。参数规则与 RkgBstorViewRead 相同（Bytes 为 1～64，范围须在 View->Size 之内），不合格返返回 STATUS_INVALID_PARAMETER；
// 每次成功的加锁都要调一次解锁。每条失败路径按反序收回已取的资源，失败时不留下锁住的页或映射。在取用与放锁之间调用。
_IRQL_requires_max_(APC_LEVEL)
NTSTATUS RkgBstorViewLockRange(_In_ const RKG_BSTOR_VIEW *View, _In_ ULONG64 Offset, _In_ ULONG Bytes,
                               _Out_ RKG_BSTOR_LOCKED *Lk);
// 解除 RkgBstorViewLockRange 取的映射与锁、释放 MDL 并清零两项。Mdl 为 NULL 时不做（可重复调用）。
_IRQL_requires_max_(APC_LEVEL)
VOID RkgBstorViewUnlockRange(_Inout_ RKG_BSTOR_LOCKED *Lk);
// 写视图：先按同一段做一次 RkgBstorViewRead 的核对读，读不全就不写并返回它的失败码（视图早已解除这一最常见的情形由核对读
// 挡住）；再锁住这几页、只经锁住页的系统映射写。核对读与写入之间系统解除视图时写入落在仍锁住的页上，这几页此后不再属于
// 视图，解锁之后由系统回收。锁页挡不住"视图早已解除、同一段系统地址又被别的映射占用"：那种情形下锁住并写进的是别人的
// 页，调用方在调用期间保持这块分配的 Lock2 映射（见 design.md 的访问规则）。参数规则与 RkgBstorViewRead 相同。
// *Done（可空）在成功时是写入的字节数，核对读或锁页失败时为 0。
_IRQL_requires_max_(APC_LEVEL)
NTSTATUS RkgBstorViewWrite(_In_ const RKG_BSTOR_VIEW *View, _In_ ULONG64 Offset, _In_reads_bytes_(Bytes) const VOID *Src,
                           _In_ ULONG Bytes, _Out_opt_ SIZE_T *Done);

// ---- alloc.c 的包装（RKG_ALLOC 布局私有，bstor.c 只经这三条访问） -------------------------------------------------
// 认句柄并取一个引用（不认、不带新位或已销毁返返回 STATUS_INVALID_HANDLE，*Out 返回 NULL）。PASSIVE。
NTSTATUS RkgAllocRefByHandle(_In_opt_ struct _GPU_DEVICE *Dev, _In_ HANDLE hAlloc, _Out_ PVOID *Out);
// 放一个引用（= RkgAllocPut）；Alloc 为 NULL 时不做。PASSIVE。
VOID RkgAllocUnref(_In_opt_ PVOID Alloc, _In_z_ PCSTR Why);
// 校验是带 RKG_ALLOC_PRIV_F_SHARE_KMD 建的分配，把 Addr 写进 A->KmdBacking 并回原值与其他几项。
// 不是本驱动分配、已销毁或不带新位返返回 STATUS_INVALID_HANDLE。PASSIVE。
NTSTATUS RkgAllocBstorBackingSet(_In_opt_ struct _GPU_DEVICE *Dev, _In_ HANDLE hAlloc, _In_opt_ void *Addr,
                                 _Out_opt_ RKG_BSTOR_ALLOC_INFO *Info);

#endif // _NTDDK_
