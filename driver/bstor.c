// bstor.c：共享后备存储的 DDI 与记账——SetAllocationBackingStore 记系统交来的后备存储地址、适配器上的链、
//   按"归属进程 + 私有数据 Label"的取用函数，以及销毁分配时摘链。
// 文档：KMD-MEM-BSTOR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：docs/kmd/memory/shared-backing-store/design.md（判定次序、地址规则、访问规则、链与锁）；platform.md（系统侧
// 调用条件：建分配只接受光圈段与共享分配，pBackingStore 是节对象的系统空间视图、可分页、只在 PASSIVE 访问，让出并
// 丢弃提交时系统解除视图、Reclaim 时以新地址再调一次）。
// 判定与地址检查在 bstor_calc.c（纯函数，主机单测同一份）；分配对象的布局只在 alloc.c 里可见，这里只经 bstor.h 声明的
// 三条包装访问它：RkgAllocRefByHandle（取引用）、RkgAllocUnref（放引用）、RkgAllocBstorBackingSet（校验新位并读/写
// 后备地址），销毁时的摘链由 alloc.c 调 RkgBstorOnDestroy。
// 锁序：Dev->Bstor.Lock 是叶子锁（持它时不拿别的锁、不写日志、不在里面等事件）。取用函数在锁下取分配引用并持锁
// 返回，取用方在锁下做有界的拷贝，RkgBstorRelease 放锁；记地址、换地址与销毁摘链都在同一把锁下。
#include "ddilevel.h"
#include "wddmif.h"      // 经 render.h 带进 rk3588gpu.h：GPU_DEVICE 的 Bstor、RKG_PROCESS、Diag.NewDdi
#include "bstor.h"

// =====================================================================================================================
// 0. 拒绝计数
// =====================================================================================================================

// 每个拒绝原因一个计数，同一原因只在第一次写全行（调用方判断返回值 == 1）。Dev 为空或原因越界时不做，返回 0。
_Use_decl_annotations_
LONG
RkgBstorNoteRefusal (PGPU_DEVICE Dev, ULONG Reason)
{
  if (Dev == NULL || Reason >= RKG_BSTOR_R_COUNT) {
    return 0;
  }
  return InterlockedIncrement(&Dev->Bstor.Refused[Reason]);
}

// =====================================================================================================================
// 1. 链节点（只在持 Dev->Bstor.Lock 时访问）
// =====================================================================================================================

// 按分配句柄找节点；没有返回 NULL。持锁调用。
static RKG_BSTOR_ENTRY *
RkgBstorFindLocked (_In_ PGPU_DEVICE Dev, _In_ HANDLE hAlloc)
{
  for (PLIST_ENTRY P = Dev->Bstor.List.Flink; P != &Dev->Bstor.List; P = P->Flink) {
    RKG_BSTOR_ENTRY *E = CONTAINING_RECORD(P, RKG_BSTOR_ENTRY, Link);

    if (E->Magic == RKG_BSTOR_ENTRY_MAGIC && E->hAlloc == hAlloc) {
      return E;
    }
  }
  return NULL;
}

// 建一个还没挂链的节点（字段由调用方填）。持锁调用；ExAllocatePool2 在 APC 级可用。
static RKG_BSTOR_ENTRY *
RkgBstorEntryNew (VOID)
{
  RKG_BSTOR_ENTRY *E = (RKG_BSTOR_ENTRY *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*E), RKG_POOL_TAG);

  if (E != NULL) {
    RtlZeroMemory(E, sizeof(*E));
    E->Magic = RKG_BSTOR_ENTRY_MAGIC;
  }
  return E;
}

// =====================================================================================================================
// 2. SetAllocationBackingStore（3.0 起恒挂在初始化表上，见 ddi.c）
// =====================================================================================================================
#if RKG_DDI_LEVEL >= 30

/* d3dkmddi.h 的 DXGKDDI_SETALLOCATIONBACKINGSTORE（PASSIVE）
 * 入参：hDriverAllocation = CreateAllocation 回的句柄，pBackingStore = 节对象的系统空间视图。
 * 次序：系统有没有打开特性 → 入参 → 地址 → 句柄（本驱动的共享分配、还没销毁）→ 记地址、挂链、写日志。
 * 同一分配可以再调一次（让出并丢弃提交之后 Reclaim 重新提交，系统以新地址再调）；这时覆盖记下的地址、不另建节点。
 * 返返回 SUCCESS / NOT_SUPPORTED（特性没打开）/ INVALID_PARAMETER（参数不合格）/ NO_MEMORY（链节点分不到）。 */
NTSTATUS APIENTRY
RkgDxgkSetAllocationBackingStore (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETALLOCATIONBACKINGSTORE pArgs)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)hAdapter;
  RKG_BSTOR_ALLOC_INFO Info;
  RKG_BSTOR_ENTRY     *E = NULL;
  RKG_BSTOR_ENTRY     *New = NULL;
  NTSTATUS             St;
  ULONG_PTR            Pid = 0;
  BOOLEAN              Replaced;
  BOOLEAN              NoNode = FALSE;                // 链节点分不到（地址已改回原值）
  LONG                 Nth;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  (VOID)RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_SETALLOCATIONBACKINGSTORE);
  if (Dev->Bstor.OsEnabled == 0) {
    // 系统没有打开特性时驱动不能接这块地址：建分配一侧也不会置 Flags2（两条路都守"先问系统"）。
    Nth = RkgBstorNoteRefusal(Dev, RKG_BSTOR_R_OS_OFF);
    if (Nth == 1) {
      GpuLog('W', "ddi: SetAllocationBackingStore allocation %p backing store %p -> STATUS_NOT_SUPPORTED (%s; "
             "StartDevice queried the feature and the OS does not allow it; later refusals of this reason are only counted)",
             (pArgs != NULL) ? (PVOID)pArgs->hDriverAllocation : NULL, (pArgs != NULL) ? pArgs->pBackingStore : NULL,
             RkgBstorReasonName(RKG_BSTOR_R_OS_OFF));
    }
    return STATUS_NOT_SUPPORTED;
  }
  if (pArgs == NULL) {
    Nth = RkgBstorNoteRefusal(Dev, RKG_BSTOR_R_ARGS);
    if (Nth == 1) {
      GpuLog('W', "ddi: SetAllocationBackingStore -> STATUS_INVALID_PARAMETER (%s); later refusals of this reason are only "
             "counted", RkgBstorReasonName(RKG_BSTOR_R_ARGS));
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (RkgBstorBackingOk((uint64_t)(ULONG_PTR)pArgs->pBackingStore) == 0) {
    Nth = RkgBstorNoteRefusal(Dev, RKG_BSTOR_R_ADDR);
    if (Nth == 1) {
      GpuLog('W', "ddi: SetAllocationBackingStore allocation %p backing store %p (offset in page 0x%llx) -> "
             "STATUS_INVALID_PARAMETER (%s); later refusals of this reason are only counted",
             (PVOID)pArgs->hDriverAllocation, pArgs->pBackingStore, (ULONG64)((ULONG_PTR)pArgs->pBackingStore & 0xFFFu),
             RkgBstorReasonName(RKG_BSTOR_R_ADDR));
    }
    return STATUS_INVALID_PARAMETER;
  }
  // 记地址：同时校验是本驱动带新位建的、还没销毁的分配，并取回归属进程、Label、尺寸与记下的地址。
  // 校验、写地址与挂链在同一次持锁里做：销毁一侧（RkgBstorOnDestroy）先置"已销毁"、再持同一把锁摘链，两者因此
  // 不会交错成"校验通过之后分配被销毁、节点仍然挂上链"。取用方持锁访问视图，换地址也要等在途的访问结束。
  KeAcquireGuardedMutex(&Dev->Bstor.Lock);
  St = RkgAllocBstorBackingSet(Dev, pArgs->hDriverAllocation, pArgs->pBackingStore, &Info);
  if (NT_SUCCESS(St)) {
    E = RkgBstorFindLocked(Dev, pArgs->hDriverAllocation);
    if (E == NULL) {
      New = RkgBstorEntryNew();
      if (New != NULL) {
        New->hAlloc = pArgs->hDriverAllocation;
        New->Owner = Info.Owner;
        New->Label = Info.Label;
        New->Size = Info.Size;
        New->Addr = pArgs->pBackingStore;
        InsertTailList(&Dev->Bstor.List, &New->Link);
      } else {
        // 节点分不到：把刚才写进分配的地址改回原值，分配与取用两侧都不留半截状态。
        (VOID)RkgAllocBstorBackingSet(Dev, pArgs->hDriverAllocation, Info.Addr, NULL);
        NoNode = TRUE;
      }
    } else {
      E->Addr = pArgs->pBackingStore;                 // Reclaim 重新提交：以最近一次的地址为准
    }
  }
  KeReleaseGuardedMutex(&Dev->Bstor.Lock);
  if (!NT_SUCCESS(St)) {
    Nth = RkgBstorNoteRefusal(Dev, RKG_BSTOR_R_HANDLE);
    if (Nth == 1) {
      GpuLog('W', "ddi: SetAllocationBackingStore allocation %p backing store %p -> STATUS_INVALID_PARAMETER (%s); "
             "later refusals of this reason are only counted", (PVOID)pArgs->hDriverAllocation, pArgs->pBackingStore,
             RkgBstorReasonName(RKG_BSTOR_R_HANDLE));
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (Info.Owner != NULL) {
    Pid = (ULONG_PTR)Info.Owner->Pid;                 // 只为日志：归属进程由分配的 VM 引用保活
  }
  Replaced = (Info.Addr != NULL);
  if (NoNode) {
    Nth = RkgBstorNoteRefusal(Dev, RKG_BSTOR_R_NO_MEMORY);
    if (Nth == 1) {
      GpuLog('W', "ddi: SetAllocationBackingStore allocation %p backing store %p -> STATUS_NO_MEMORY (%s); later refusals "
             "of this reason are only counted", (PVOID)pArgs->hDriverAllocation, pArgs->pBackingStore,
             RkgBstorReasonName(RKG_BSTOR_R_NO_MEMORY));
    }
    return STATUS_NO_MEMORY;
  }
  GpuLog('I', "ddi: SetAllocationBackingStore allocation %p: backing store %p size %llx owner pid %p label %llx%s", 
         (PVOID)pArgs->hDriverAllocation, pArgs->pBackingStore, Info.Size, (PVOID)Pid, Info.Label,
         Replaced ? " (replaced the previous address)" : "");
  return STATUS_SUCCESS;
}

#endif // RKG_DDI_LEVEL >= 30（SetAllocationBackingStore 的槽位只在 3.0 档存在）

// =====================================================================================================================
// 3. 销毁清理（alloc.c 在释放分配对象之前调，KmdShared 为 1 时）
// =====================================================================================================================

// 持同一把互斥量摘链、把分配记下的地址清回 NULL，之后取用函数找不到它；放锁后释放节点。
// 取用方从 RkgBstorAcquire 到 RkgBstorRelease 一直持这把锁访问视图，所以本函数取到锁时已经没有在途的访问；
// DestroyAllocation 返回之后系统解除视图，不会再有线程读写它。
_Use_decl_annotations_
VOID
RkgBstorOnDestroy (PGPU_DEVICE Dev, HANDLE hAlloc)
{
  RKG_BSTOR_ENTRY *E;
  PVOID            Old = NULL;

  if (Dev == NULL || hAlloc == NULL) {
    return;
  }
  KeAcquireGuardedMutex(&Dev->Bstor.Lock);
  E = RkgBstorFindLocked(Dev, hAlloc);
  if (E != NULL) {
    Old = E->Addr;
    RemoveEntryList(&E->Link);
    E->Magic = 0;
  }
  (VOID)RkgAllocBstorBackingSet(Dev, hAlloc, NULL, NULL);
  KeReleaseGuardedMutex(&Dev->Bstor.Lock);
  if (E != NULL) {
    GpuLog('D', "bstor: allocation %p leaves the list on destroy (backing store %p)", (PVOID)hAlloc, Old);
    ExFreePoolWithTag(E, RKG_POOL_TAG);
  }
}

// =====================================================================================================================
// 4. 取用（BSTOR_PEEK 与内核写入路径调）
// =====================================================================================================================

// 按"归属进程 + 私有数据 Label"找记过地址的分配。Owner 为 NULL 时只按 Label 找。找到后取一个分配引用，并持着
// Dev->Bstor.Lock 返回（View->Dev 非空 = 持着锁），到 RkgBstorRelease 才放：销毁分配与换地址都要取这把锁，所以它们
// 等在途的访问结束之后才向系统返回，系统不会在访问中途因这两种操作解除这个视图。没找到或取不到引用时不持锁返回。
// 调用方的约束：成功返回之后处于 APC_LEVEL（KGUARDED_MUTEX）；到 RkgBstorRelease 之前不写日志、不取别的锁，除下面
// 第 5 节的两个视图读写函数之外不再调本文件的函数（这把锁不可重入），只做有界的拷贝。
// 系统在让出并丢弃提交时解除视图不调任何 DDI，这把锁挡不住那一种，View->Addr 可能已经失效：调用方不得按这个地址
// 直接读写，一律经 RkgBstorViewRead / RkgBstorViewWrite。
_Use_decl_annotations_
NTSTATUS
RkgBstorAcquire (PGPU_DEVICE Dev, PRKG_PROCESS Owner, ULONG64 Label, RKG_BSTOR_VIEW *View)
{
  RKG_BSTOR_ENTRY *E;
  NTSTATUS         St = STATUS_NOT_FOUND;

  if (Dev == NULL || View == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  View->Addr = NULL;
  View->Size = 0;
  View->Alloc = NULL;
  View->Dev = NULL;
  KeAcquireGuardedMutex(&Dev->Bstor.Lock);
  for (PLIST_ENTRY P = Dev->Bstor.List.Flink; P != &Dev->Bstor.List; P = P->Flink) {
    E = CONTAINING_RECORD(P, RKG_BSTOR_ENTRY, Link);

    if (E->Magic != RKG_BSTOR_ENTRY_MAGIC || E->Addr == NULL || E->Label != Label ||
        (Owner != NULL && E->Owner != Owner)) {
      continue;
    }
    // 锁下只取引用：包装不写日志、不分配、不取别的锁。
    St = RkgAllocRefByHandle(Dev, E->hAlloc, &View->Alloc);
    if (NT_SUCCESS(St)) {
      View->Addr = E->Addr;
      View->Size = E->Size;
      View->Dev = Dev;                                // 持锁返回，RkgBstorRelease 放
    }
    break;
  }
  if (View->Dev == NULL) {
    KeReleaseGuardedMutex(&Dev->Bstor.Lock);
  }
  return St;
}

// 放锁、放掉取的引用并清视图。视图为空时不做。先放锁再放引用：放引用可能写日志并释放分配对象，不在叶子锁里做。
_Use_decl_annotations_
VOID
RkgBstorRelease (RKG_BSTOR_VIEW *View)
{
  PVOID Alloc;

  if (View == NULL) {
    return;
  }
  Alloc = View->Alloc;
  View->Addr = NULL;
  View->Size = 0;
  View->Alloc = NULL;
  if (View->Dev != NULL) {
    KeReleaseGuardedMutex(&View->Dev->Bstor.Lock);
    View->Dev = NULL;
  }
  if (Alloc != NULL) {
    RkgAllocUnref(Alloc, "bstor release");
  }
}

// =====================================================================================================================
// 5. 视图的读与写（取用方在 RkgBstorAcquire 与 RkgBstorRelease 之间调用）
// =====================================================================================================================
// 系统在让出并丢弃提交时解除视图，不调任何 DDI（platform.md 的"生命周期"），驱动无法在那一刻挡住或得知；按已经解除的
//   系统空间地址直接读写会蓝屏。
// 读一律经 MmCopyMemory(MM_COPY_MEMORY_VIRTUAL)：WDK 写明调用方不掌握源地址的生命周期时它"might fail or might return
//   inconsistent data, but will not cause a system crash—even for system addresses that are invalid"，不在内存里的页
//   它会先调入；IRQL 至多 APC_LEVEL，持 Bstor.Lock 时满足。目标缓冲必须是非分页内存：先读进栈上的中转缓冲（线程运行
//   期间内核栈常驻），读全之后再拷给调用方。
// 写分三步：先按同一段用 MmCopyMemory 读一次，读不全就不写；再锁住这几页（MmProbeAndLockPages）并把这些页映射一份
//   （MmMapLockedPagesSpecifyCache），只经这份映射写；写完解除映射、解锁、释放 MDL。写命中锁住的物理页，不经过那个随时
//   可能失效的虚拟地址，所以核对读与写入之间系统解除视图时写入落在仍锁住的页上——这些页此后不再属于视图，写它们不影响
//   任何人，解锁之后由系统回收。剩下的一种驱动挡不住：视图早已解除、同一段系统地址又被别的映射占用。锁页只核对这几页
//   允许写，不保证虚拟地址（nf-wdm-mmprobeandlockpages.md 的说明："This routine does not provide any guarantees about
//   the virtual address that describes these pages … However, the physical pages are guaranteed to be locked"），
//   锁住并写进的是别人的页。驱动收不到视图解除的通知，认不出地址换了主人，这一种靠调用方按 design.md 的访问规则在调用
//   期间保持这块分配的 Lock2 映射（含 CPU 映射的分配让出被系统拒绝）。
// 这几个函数都不写日志、不取锁；读不分配，写入另分配一个 MDL（非分页池，APC 级可分配）。返回值与 *Done 由调用方在放锁
//   之后写进日志。
#define RKG_BSTOR_VIEW_IO_MAX 64u   // 一次读写的上限：中转缓冲在栈上

_Use_decl_annotations_
NTSTATUS
RkgBstorViewRead (const RKG_BSTOR_VIEW *View, ULONG64 Offset, PVOID Dst, ULONG Bytes, SIZE_T *Done)
{
  UCHAR           Bounce[RKG_BSTOR_VIEW_IO_MAX];
  MM_COPY_ADDRESS Src;
  SIZE_T          N = 0;
  NTSTATUS        St;

  if (Done != NULL) {
    *Done = 0;
  }
  if (View == NULL || View->Addr == NULL || Dst == NULL || Bytes == 0u || Bytes > RKG_BSTOR_VIEW_IO_MAX ||
      Offset > View->Size || (ULONG64)Bytes > View->Size - Offset) {
    return STATUS_INVALID_PARAMETER;
  }
  Src.VirtualAddress = (PUCHAR)View->Addr + Offset;
  St = MmCopyMemory(Bounce, Src, Bytes, MM_COPY_MEMORY_VIRTUAL, &N);
  if (Done != NULL) {
    *Done = N;
  }
  if (!NT_SUCCESS(St)) {
    return St;
  }
  if (N != Bytes) {
    return STATUS_PARTIAL_COPY;                       // 返回成功而没有读全：按读不到处理
  }
  RtlCopyMemory(Dst, Bounce, Bytes);
  return STATUS_SUCCESS;
}

// 锁住视图的一段并把这些页映射一份到系统空间。参数核对与 RkgBstorViewRead 相同，判定次序：
//   1. 两项清 NULL（失败时调用方看到的就是没有锁住）；
//   2. IoAllocateMdl 建一个描述这一段的 MDL，分不到返返回 STATUS_INSUFFICIENT_RESOURCES；
//   3. __try 里 MmProbeAndLockPages(KernelMode, IoWriteAccess)：页不支持所请求的操作（含视图已经解除）时抛异常，接住、
//      释放 MDL、回异常码。视图可分页，须在至多 APC_LEVEL 调用（持 Bstor.Lock 时满足）；
//   4. MmMapLockedPagesSpecifyCache(MmCached, BugCheckOnFailure = FALSE, NormalPagePriority | MdlMappingNoExecute)：
//      说明页要求 BugCheckOnFailure 传 FALSE、映射不了返回 NULL；映射不了时解锁、释放 MDL、返返回 STATUS_INSUFFICIENT_RESOURCES；
//   5. 填 Lk 返回。每条失败路径按反序收回已经取到的资源。
// 说明页写明 MmProbeAndLockPages 建起的 MDL 由 MmUnlockPages 顺带放掉映射（nf-wdm-mmgetsystemaddressformdlsafe.md 的
//   "remarks"），也写明 MmUnmapLockedPages 可以解除 MmMapLockedPagesSpecifyCache 建的映射（nf-wdm-mmunmaplockedpages.md）；
//   本函数仍显式成对调用这两条，收回只有"解除映射 → 解锁 → 释放 MDL"一种次序，解锁之前不会留下映射。
_Use_decl_annotations_
NTSTATUS
RkgBstorViewLockRange (const RKG_BSTOR_VIEW *View, ULONG64 Offset, ULONG Bytes, RKG_BSTOR_LOCKED *Lk)
{
  PMDL     Mdl;
  PVOID    Sys;
  NTSTATUS St = STATUS_SUCCESS;

  if (Lk == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Lk->Mdl = NULL;
  Lk->Sys = NULL;
  if (View == NULL || View->Addr == NULL || Bytes == 0u || Bytes > RKG_BSTOR_VIEW_IO_MAX ||
      Offset > View->Size || (ULONG64)Bytes > View->Size - Offset) {
    return STATUS_INVALID_PARAMETER;
  }
  Mdl = IoAllocateMdl((PUCHAR)View->Addr + Offset, Bytes, FALSE, FALSE, NULL);
  if (Mdl == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  __try {
    MmProbeAndLockPages(Mdl, KernelMode, IoWriteAccess);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    St = GetExceptionCode();
  }
  if (!NT_SUCCESS(St)) {
    IoFreeMdl(Mdl);                                   // 没有锁住任何页
    return St;
  }
  Sys = MmMapLockedPagesSpecifyCache(Mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
  if (Sys == NULL) {
    MmUnlockPages(Mdl);
    IoFreeMdl(Mdl);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  Lk->Mdl = Mdl;
  Lk->Sys = (PUCHAR)Sys;
  return STATUS_SUCCESS;
}

// 解除映射、解锁、释放 MDL 并清零两项。顺序照系统：MmUnmapLockedPages 解除本函数之前建的那一份映射，MmUnlockPages 解锁
// 页面，IoFreeMdl 释放 MDL（已解锁、已解除映射）。没有 Mdl 时不做。
_Use_decl_annotations_
VOID
RkgBstorViewUnlockRange (RKG_BSTOR_LOCKED *Lk)
{
  if (Lk == NULL || Lk->Mdl == NULL) {
    return;
  }
  MmUnmapLockedPages(Lk->Sys, Lk->Mdl);
  MmUnlockPages(Lk->Mdl);
  IoFreeMdl(Lk->Mdl);
  Lk->Sys = NULL;
  Lk->Mdl = NULL;
}

// 写：1. Src 为空返返回 STATUS_INVALID_PARAMETER；2. 按同一段做核对读（视图还映射着、这几页可读），读不全返回它的失败码；
// 3. 锁住这几页，失败时一个字节也不写、*Done 返回 0；4. 只经锁住页的映射写；5. 解除映射、解锁、释放 MDL，*Done 回写入的
// 字节数。
_Use_decl_annotations_
NTSTATUS
RkgBstorViewWrite (const RKG_BSTOR_VIEW *View, ULONG64 Offset, const VOID *Src, ULONG Bytes, SIZE_T *Done)
{
  UCHAR            Probe[RKG_BSTOR_VIEW_IO_MAX];
  RKG_BSTOR_LOCKED Lk;
  NTSTATUS         St;

  if (Src == NULL) {
    if (Done != NULL) {
      *Done = 0;
    }
    return STATUS_INVALID_PARAMETER;
  }
  St = RkgBstorViewRead(View, Offset, Probe, Bytes, Done);   // 核对读：视图还映射着、这几页可读
  if (!NT_SUCCESS(St)) {
    return St;                                        // 一个字节也不写
  }
  St = RkgBstorViewLockRange(View, Offset, Bytes, &Lk);
  if (!NT_SUCCESS(St)) {
    if (Done != NULL) {
      *Done = 0;
    }
    return St;
  }
  RtlCopyMemory(Lk.Sys, Src, Bytes);                  // 只经锁住页的映射写，不经 View->Addr
  RkgBstorViewUnlockRange(&Lk);
  if (Done != NULL) {
    *Done = Bytes;
  }
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 6. 停止与拆除时排空链（StopDevice、RemoveDevice，以及 StartDevice 重建链头之前）
// =====================================================================================================================
// 正常路径上系统在 StopDevice 之前销毁全部分配，链为空，本函数只检查一次。链非空说明还有分配没有收到 DestroyAllocation：
//   节点此后不再有用（StartDevice 重建链头会让它们再也找不到，RemoveDevice 之后 Dev 被释放），在这里摘下并释放，
//   不让它们泄漏。分配对象本身不访问：节点不持分配引用；之后若系统仍调 DestroyAllocation，RkgBstorOnDestroy 找不到
//   节点，只清分配记下的地址。
// 持锁只做摘链（叶子锁内不写日志），放锁之后逐个写 'W' 并释放。链从未初始化（AddDevice 清零之后没有经过
//   StartDevice）时 List.Flink 为 NULL、锁也没有初始化，直接返回。PASSIVE；可重复调用，第二次是空操作。
#define RKG_BSTOR_DRAIN_LOG_MAX 4u   // 逐个写出的节点数；其余只计入总数

_Use_decl_annotations_
VOID
RkgBstorStopDev (PGPU_DEVICE Dev, PCSTR Why)
{
  LIST_ENTRY       Drained;
  RKG_BSTOR_ENTRY *E;
  ULONG            N = 0;

  if (Dev == NULL || Dev->Bstor.List.Flink == NULL) {
    return;
  }
  InitializeListHead(&Drained);
  KeAcquireGuardedMutex(&Dev->Bstor.Lock);
  while (!IsListEmpty(&Dev->Bstor.List)) {
    InsertTailList(&Drained, RemoveHeadList(&Dev->Bstor.List));
  }
  KeReleaseGuardedMutex(&Dev->Bstor.Lock);
  while (!IsListEmpty(&Drained)) {
    E = CONTAINING_RECORD(RemoveHeadList(&Drained), RKG_BSTOR_ENTRY, Link);
    N++;
    if (N <= RKG_BSTOR_DRAIN_LOG_MAX) {
      GpuLog('W', "bstor: %s: allocation %p (label %llx, size %llx, backing store %p, owner %p, magic %08lx) is still on the "
             "list, no DestroyAllocation reached the driver before this point; the list node is freed, the allocation is "
             "not touched", Why, (PVOID)E->hAlloc, E->Label, E->Size, E->Addr, (PVOID)E->Owner, (ULONG)E->Magic);
    }
    E->Magic = 0;
    ExFreePoolWithTag(E, RKG_POOL_TAG);
  }
  if (N > RKG_BSTOR_DRAIN_LOG_MAX) {
    GpuLog('W', "bstor: %s: %lu list nodes freed in total (the first %u are listed above)", Why, N,
           RKG_BSTOR_DRAIN_LOG_MAX);
  }
}
