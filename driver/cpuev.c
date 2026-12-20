// cpuev.c：内核态 CPU 事件（DXGK_FEATURE_KMD_SIGNAL_CPU_EVENT）的对象一侧与置位一侧——CreateCpuEvent 建对象并挂链、
//   DestroyCpuEvent 摘链并释放，两者共用的拒绝计数；事件源经 RkgCpuEvPost 把事件并进 32 项的待报环，预分配的工作项在
//   PASSIVE 持链的互斥量逐对象调 DxgkCbSignalEvent。
// 文档：KMD-UAPI-CPUEV
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：docs/kmd/uapi/cpu-event/design.md（判定次序、对象字段、链与锁、置位的路径与 IRQL、停止设备时的处理）；
// platform.md（系统侧的调用条件：建对象只在 SignalByKmd 且设备非空时调，销毁只有 DXGADAPTERSYNCOBJECT::Stop 一个调用点，
// 适配器停止时也走到它）。
// 参数判定、待报环的合并与匹配在 cpuev_calc.c（纯函数，主机单测同一份）。本文件只做：先核系统有没有打开特性，再按判定
// 次序拒绝或建对象，挂链与摘链在 Dev->CpuEv.Lock 下完成，放锁之后写日志、分配与释放对象；以及置位一侧的三个入口。
// 锁序：Dev->CpuEv.Lock 是叶子锁（持它时不拿别的锁、不写日志、不在里面等事件）；Dev->CpuEv.RingLock（自旋锁）护待报环
// 与排队标志，RkgCpuEvPost 可在 DISPATCH 与持任何锁时调，持它时不写日志。工作项只在 PASSIVE 取 Dev->CpuEv.Lock。
#include "ddilevel.h"
#include "wddmif.h"      // 经 render.h 带进 rk3588gpu.h：GPU_DEVICE 的 CpuEv、RKG_DEVICE 与 RkgDeviceFromHandle、
                         // RkgProcessFromHandle、Diag.NewDdi
#include "cpuev.h"      // 经 render.h 带进 rk3588gpu.h 的 RkgDriverObject：DriverEntry 登记的本驱动对象，工作项以它作 IoObject

// =====================================================================================================================
// 0. 拒绝计数
// =====================================================================================================================

// 每个拒绝原因一个计数，同一原因只在第一次写全行（调用方判断返回值 == 1）。Dev 为空或原因越界时不做，返回 0。
_Use_decl_annotations_
LONG
RkgCpuevNoteRefusal (PGPU_DEVICE Dev, ULONG Reason)
{
  if (Dev == NULL || Reason >= RKG_CPUEV_R_COUNT) {
    return 0;
  }
  return InterlockedIncrement(&Dev->CpuEv.Refused[Reason]);
}

// =====================================================================================================================
// 1. 链上的对象（只在持 Dev->CpuEv.Lock 时访问）
// =====================================================================================================================

// 按对象指针在链上找对象；链表与 Magic 都对不上时返回 NULL。hKmdCpuEvent 是驱动的对象指针，系统原样交回；
// 判断链上成员而不是只看 Magic，可以挡掉"不属于本适配器"与"已销毁"的指针，也不会摘错链。
static RKG_CPUEV *
RkgCpuevFindLocked (_In_ PGPU_DEVICE Dev, _In_ HANDLE hKmdCpuEvent)
{
  if (hKmdCpuEvent == NULL) {
    return NULL;
  }
  for (PLIST_ENTRY P = Dev->CpuEv.List.Flink; P != &Dev->CpuEv.List; P = P->Flink) {
    RKG_CPUEV *C = CONTAINING_RECORD(P, RKG_CPUEV, Link);

    if ((HANDLE)C == hKmdCpuEvent && C->Magic == RKG_CPUEV_MAGIC) {
      return C;
    }
  }
  return NULL;
}

// 链上还挂着几个对象。StopDevice 用它决定写不写"还有对象没销毁"那一行。
_Use_decl_annotations_
ULONG
RkgCpuevCount (PGPU_DEVICE Dev)
{
  ULONG Count = 0;

  if (Dev == NULL) {
    return 0;
  }
  KeAcquireGuardedMutex(&Dev->CpuEv.Lock);
  for (PLIST_ENTRY P = Dev->CpuEv.List.Flink; P != &Dev->CpuEv.List; P = P->Flink) {
    Count++;
  }
  KeReleaseGuardedMutex(&Dev->CpuEv.Lock);
  return Count;
}

// =====================================================================================================================
// 1b. 已知 Escape D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE（类型 2）的用途
//     用户态把 Usage[0]（种类位集）与 Usage[1]（组过滤）交给驱动；驱动按 hDevice 与 hKmdCpuEvent 找到对象，把两个值
//     存进 Kinds 与 GroupFilter。判定次序（design.md 的 KMD-UAPI-CPUEV-USAGE 一节「分流与判定次序」表）：长度不等于结构大小 → hDevice 认不出 → 对象不在链上或
//     对象的设备与 hDevice 不同 → 用途判定拒绝 → 收下。每个拒绝返返回 STATUS_INVALID_PARAMETER 并写一行原因（同一原因
//     只写第一次，之后只计数）。
//     安全虚拟机发来的类型 2 也走这里：RkgDxgkEscape 在调用安全虚拟机的分类之前就把它分出来（其余类型仍由
//     RkgEscSecureKnownEscape 返返回 STATUS_NOT_SUPPORTED）。
// =====================================================================================================================

// 3.0 起的档上把本头的版面与 SDK 的结构逐个偏移核对（2.7、2.9 档的头文件没有这个结构）。
#if DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_0
C_ASSERT(sizeof(RKG_CPUEV_USAGE_ESCAPE) == sizeof(D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE));
C_ASSERT(FIELD_OFFSET(RKG_CPUEV_USAGE_ESCAPE, hKmdCpuEvent) == FIELD_OFFSET(D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE, hKmdCpuEvent));
C_ASSERT(FIELD_OFFSET(RKG_CPUEV_USAGE_ESCAPE, Usage) == FIELD_OFFSET(D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE, Usage));
#endif

/* 已知 Escape 的收口（见上）。入参：Dev = 适配器，Device = 分发层用 RkgDeviceLookup 认出的 hDevice（可为 NULL），
 * pEscape = 系统给的 Escape 参数（pPrivateDriverData 至少 PrivateDriverDataSize 字节）。
 * PASSIVE。持 Dev->CpuEv.Lock 找对象、核设备、存 Kinds 与 GroupFilter；锁外写日志。 */
_Use_decl_annotations_
NTSTATUS
RkgCpuEvUsageEscape (PGPU_DEVICE Dev, PRKG_DEVICE Device, const DXGKARG_ESCAPE *pEscape)
{
  RKG_CPUEV_USAGE_ESCAPE S;
  RKG_CPUEV      *E = NULL;
  PRKG_DEVICE     ObjDevice = NULL;
  uint32_t        Verdict;
  BOOLEAN         OnList = FALSE;
  ULONG           Size;
  LONG            Nth;

  if (Dev == NULL || pEscape == NULL || pEscape->pPrivateDriverData == NULL) {
    return STATUS_INVALID_PARAMETER;                 // 分发层已核过，走不到
  }
  Size = pEscape->PrivateDriverDataSize;
  if (RkgCpuEvUsageSizeVerdict(Size) != RKG_CPUEV_USAGE_OK) {
    // 长度不对时读不到完整的 Usage，对象与字段取值都写不出来：写长度、要求的长度与 hDevice。
    Nth = RkgCpuevNoteRefusal(Dev, RKG_CPUEV_R_USAGE_SIZE);
    if (Nth == 1) {
      GpuLog('W', "escape: CPUEVENTUSAGE size %lu (need %u), hDevice %p -> STATUS_INVALID_PARAMETER (%s); later refusals "
             "of this reason are only counted", Size, (ULONG)sizeof(RKG_CPUEV_USAGE_ESCAPE), pEscape->hDevice,
             RkgCpuevReasonName(RKG_CPUEV_R_USAGE_SIZE));
    }
    return STATUS_INVALID_PARAMETER;
  }
  // 按字节拷进本地：私有数据的对齐没有保证，结构里有 8 字节的 hKmdCpuEvent。
  RtlCopyMemory(&S, pEscape->pPrivateDriverData, sizeof(S));
  if (Device == NULL) {
    Nth = RkgCpuevNoteRefusal(Dev, RKG_CPUEV_R_USAGE_DEVICE);
    if (Nth == 1) {
      GpuLog('W', "escape: CPUEVENTUSAGE hDevice %p, hKmdCpuEvent 0x%llx -> STATUS_INVALID_PARAMETER (%s); later refusals "
             "of this reason are only counted", pEscape->hDevice, (unsigned long long)S.hKmdCpuEvent,
             RkgCpuevReasonName(RKG_CPUEV_R_USAGE_DEVICE));
    }
    return STATUS_INVALID_PARAMETER;
  }
  // 用途判定是纯函数，先算出来；对象与设备的拒绝排在它之前（次序见 design.md 的 KMD-UAPI-CPUEV-USAGE 一节「分流与判定次序」表）。
  Verdict = RkgCpuEvUsageVerdict(S.Usage[0], &S.Usage[2], 6u);
  KeAcquireGuardedMutex(&Dev->CpuEv.Lock);
  E = RkgCpuevFindLocked(Dev, (HANDLE)(ULONG_PTR)S.hKmdCpuEvent);
  if (E != NULL) {
    ObjDevice = E->Device;
    OnList = TRUE;
    if (E->Device != Device) {
      E = NULL;                                      // 对象属于别的设备：不能改它的用途
    } else {
      // 用途合格才写：拒绝时对象保持原值（Usage[0] 为 0 也是合格值，等于停用这个对象）。
      if (Verdict == RKG_CPUEV_USAGE_OK) {
        InterlockedExchange(&E->Kinds, (LONG)S.Usage[0]);
        E->GroupFilter = S.Usage[1];
      }
    }
  }
  KeReleaseGuardedMutex(&Dev->CpuEv.Lock);

  if (E == NULL) {
    Nth = RkgCpuevNoteRefusal(Dev, RKG_CPUEV_R_USAGE_HANDLE);
    if (Nth == 1) {
      GpuLog('W', "escape: CPUEVENTUSAGE hKmdCpuEvent 0x%llx (object device %p, hDevice %p, on adapter list %u) -> "
             "STATUS_INVALID_PARAMETER (%s); later refusals of this reason are only counted",
             (unsigned long long)S.hKmdCpuEvent, ObjDevice, Device, (OnList != FALSE) ? 1u : 0u,
             RkgCpuevReasonName(RKG_CPUEV_R_USAGE_HANDLE));
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (Verdict != RKG_CPUEV_USAGE_OK) {
    Nth = RkgCpuevNoteRefusal(Dev, Verdict);
    if (Nth == 1) {
      if (Verdict == RKG_CPUEV_R_USAGE_RESERVED) {
        GpuLog('W', "escape: CPUEVENTUSAGE object %p, Usage[0] 0x%lx (defined kinds 0x%x) -> STATUS_INVALID_PARAMETER "
               "(%s); later refusals of this reason are only counted", E, (unsigned long)S.Usage[0],
               (ULONG)RKG_CPUEV_KIND_ALL, RkgCpuevReasonName(Verdict));
      } else {
        GpuLog('W', "escape: CPUEVENTUSAGE object %p, Usage[2..7] %lu %lu %lu %lu %lu %lu -> STATUS_INVALID_PARAMETER "
               "(%s); later refusals of this reason are only counted", E, S.Usage[2], S.Usage[3], S.Usage[4], S.Usage[5],
               S.Usage[6], S.Usage[7], RkgCpuevReasonName(Verdict));
      }
    }
    return STATUS_INVALID_PARAMETER;
  }
  GpuLog('I', "escape: CPUEVENTUSAGE object %p (device %p, kinds 0x%lx, group filter %lu)", E, Device, (unsigned long)S.Usage[0],
         S.Usage[1]);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 2. CreateCpuEvent（3.0 起恒挂在初始化表上，见 ddi.c）
// =====================================================================================================================
#if RKG_DDI_LEVEL >= 30

/* d3dkmddi.h 的 DXGKDDI_CREATECPUEVENT（PASSIVE）
 * 入参：hKmdDevice = CreateDevice 写回的设备句柄，hDxgCpuEvent = 系统新分配的对象，Flags = 0（只有保留位）。
 * 次序：系统有没有打开特性 → 判定（入参、Flags、设备、hDxgCpuEvent）→ 分配对象 → 挂链 → 写回 hKmdCpuEvent。
 * 返返回 SUCCESS / NOT_SUPPORTED（特性没打开）/ INVALID_PARAMETER（参数不合格）/ NO_MEMORY（对象分不到）。 */
NTSTATUS APIENTRY
RkgDxgkCreateCpuEvent (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CREATECPUEVENT pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DEVICE D = NULL;
  RKG_CPUEV  *E;
  uint32_t    Verdict;
  LONG        Nth;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  (VOID)RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_CREATECPUEVENT);
  if (Dev->CpuEv.OsEnabled == 0) {
    // 系统没有打开特性时驱动不接对象：建出来也没有人来置位，销毁路径还要多一份簿记。
    Nth = RkgCpuevNoteRefusal(Dev, RKG_CPUEV_R_OS_OFF);
    if (Nth == 1) {
      GpuLog('W', "ddi: CreateCpuEvent device %p dxg event %p flags 0x%x -> STATUS_NOT_SUPPORTED (%s; StartDevice queried "
             "the feature and the OS does not allow it; later refusals of this reason are only counted)",
             (pArgs != NULL) ? pArgs->hKmdDevice : NULL, (pArgs != NULL) ? pArgs->hDxgCpuEvent : NULL,
             (pArgs != NULL) ? pArgs->Flags.Value : 0u, RkgCpuevReasonName(RKG_CPUEV_R_OS_OFF));
    }
    return STATUS_NOT_SUPPORTED;
  }
  D = (pArgs != NULL) ? RkgDeviceFromHandle(pArgs->hKmdDevice) : NULL;
  Verdict = RkgCpuevCreateVerdict((pArgs == NULL) ? 1u : 0u, (pArgs != NULL) ? pArgs->Flags.Value : 0u,
                                  (D != NULL && D->Dev == Dev) ? 1u : 0u,
                                  (pArgs != NULL && pArgs->hDxgCpuEvent == NULL) ? 1u : 0u);
  if (Verdict != RKG_CPUEV_CREATE_OK) {
    Nth = RkgCpuevNoteRefusal(Dev, Verdict);
    if (Nth == 1) {
      GpuLog('W', "ddi: CreateCpuEvent device %p dxg event %p flags 0x%x -> STATUS_INVALID_PARAMETER (%s); later refusals of "
             "this reason are only counted", (pArgs != NULL) ? pArgs->hKmdDevice : NULL,
             (pArgs != NULL) ? pArgs->hDxgCpuEvent : NULL, (pArgs != NULL) ? pArgs->Flags.Value : 0u,
             RkgCpuevReasonName(Verdict));
    }
    return STATUS_INVALID_PARAMETER;
  }
  E = (RKG_CPUEV *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*E), RKG_POOL_TAG);
  if (E == NULL) {
    Nth = RkgCpuevNoteRefusal(Dev, RKG_CPUEV_R_NO_MEMORY);
    if (Nth == 1) {
      GpuLog('W', "ddi: CreateCpuEvent device %p dxg event %p -> STATUS_NO_MEMORY (%s); later refusals of this reason are "
             "only counted", pArgs->hKmdDevice, pArgs->hDxgCpuEvent, RkgCpuevReasonName(RKG_CPUEV_R_NO_MEMORY));
    }
    return STATUS_NO_MEMORY;
  }
  // 字段先填齐再挂链：链上看到的对象总是完整的（放锁之后才写 hKmdCpuEvent）。
  E->Magic = RKG_CPUEV_MAGIC;
  E->hDxgCpuEvent = pArgs->hDxgCpuEvent;
  E->Device = D;
  E->Process = RkgProcessFromHandle(D->hKmdProcess);    // 只用于页错误的目标匹配；不加进程引用，不解引用
  E->Kinds = 0;                                      // 0 = 还没收到用途，不置位
  E->GroupFilter = 0;
  E->Signals = 0;
  KeAcquireGuardedMutex(&Dev->CpuEv.Lock);
  InsertTailList(&Dev->CpuEv.List, &E->Link);
  KeReleaseGuardedMutex(&Dev->CpuEv.Lock);
  pArgs->hKmdCpuEvent = (HANDLE)E;
  GpuLog('I', "ddi: CreateCpuEvent object %p (kmd device handle %p, dxg event %p, device %p)", E, pArgs->hKmdDevice,
         E->hDxgCpuEvent, D);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 3. DestroyCpuEvent（3.0 起恒挂在初始化表上，见 ddi.c）
// =====================================================================================================================

/* d3dkmddi.h 的 DXGKDDI_DESTROYCPUEVENT（PASSIVE）
 * 入参：hKmdCpuEvent = CreateCpuEvent 写回的对象指针。系统只在它为非 0 时调本 DDI。
 * 次序：系统有没有打开特性 → 对象在不在本适配器的链上 → 摘链、清 Magic、放锁后释放。
 * 返返回 SUCCESS / NOT_SUPPORTED（特性没打开）/ INVALID_PARAMETER（句柄为空、已销毁或不是本适配器的对象）。 */
NTSTATUS APIENTRY
RkgDxgkDestroyCpuEvent (IN_CONST_HANDLE hAdapter, IN_CONST_HANDLE hKmdCpuEvent)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  RKG_CPUEV  *E = NULL;
  HANDLE      hDxgCpuEvent = NULL;
  LONGLONG    Signals = 0;
  LONG        Nth;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  (VOID)RkgDiagCountNewDdi(Dev, RKG_DDI_NEWSLOT_DESTROYCPUEVENT);
  if (Dev->CpuEv.OsEnabled == 0) {
    Nth = RkgCpuevNoteRefusal(Dev, RKG_CPUEV_R_OS_OFF);
    if (Nth == 1) {
      GpuLog('W', "ddi: DestroyCpuEvent event %p -> STATUS_NOT_SUPPORTED (%s; StartDevice queried the feature and the OS "
             "does not allow it; later refusals of this reason are only counted)", hKmdCpuEvent,
             RkgCpuevReasonName(RKG_CPUEV_R_OS_OFF));
    }
    return STATUS_NOT_SUPPORTED;
  }
  KeAcquireGuardedMutex(&Dev->CpuEv.Lock);
  E = RkgCpuevFindLocked(Dev, hKmdCpuEvent);
  if (E != NULL) {
    hDxgCpuEvent = E->hDxgCpuEvent;
    Signals = E->Signals;
    RemoveEntryList(&E->Link);
    E->Magic = 0;
  }
  KeReleaseGuardedMutex(&Dev->CpuEv.Lock);
  if (E == NULL) {
    // 句柄为空、已经销毁、或者属于别的适配器：三种都摘不到链上的对象，什么都不做。
    Nth = RkgCpuevNoteRefusal(Dev, RKG_CPUEV_R_HANDLE);
    if (Nth == 1) {
      GpuLog('W', "ddi: DestroyCpuEvent event %p -> STATUS_INVALID_PARAMETER (%s); later refusals of this reason are only "
             "counted", hKmdCpuEvent, RkgCpuevReasonName(RKG_CPUEV_R_HANDLE));
    }
    return STATUS_INVALID_PARAMETER;
  }
  GpuLog('I', "ddi: DestroyCpuEvent object %p (dxg event %p, %lld signal(s))", E, hDxgCpuEvent, Signals);
  ExFreePoolWithTag(E, RKG_POOL_TAG);
  return STATUS_SUCCESS;
}

#endif // RKG_DDI_LEVEL >= 30（两个槽位只在 3.0 档存在）

// =====================================================================================================================
// 4. 置位一侧：待报环、工作项、设备启动与停止
//     事件源（组的 CS_FATAL / CS_FAULT、页错误、引擎复位、CPUEV_FIRE）只调 RkgCpuEvPost：把 (种类, 目标, 组号) 并进
//     32 项的待报环（自旋锁），环非空且没有工作项在排队时排一个预分配的工作项。工作项在 PASSIVE 持 Dev->CpuEv.Lock
//     取空环、遍历对象链，对匹配的对象调 DxgkCbSignalEvent。销毁对象持同一把锁摘链，所以销毁返回之后工作项看不到它。
// =====================================================================================================================

// 环里的一项与这个对象匹配吗（工作项持 Dev->CpuEv.Lock 时调）。目标按种类解释（组故障与页错误按进程、CPUEV_FIRE 按
// 设备、引擎复位全部对象），解释与比较在纯函数 RkgCpuEvObjectMatch 里，内核与主机单测同一份。
static uint32_t
RkgCpuevItemMatches (_In_ const RKG_CPUEV *E, _In_ const RKG_CPUEV_RING_ITEM *Item)
{
  return RkgCpuEvObjectMatch((uint32_t)E->Kinds, E->GroupFilter, Item->Kind, (uint64_t)(ULONG_PTR)E->Device,
                             (uint64_t)(ULONG_PTR)E->Process, Item->Target, Item->Group);
}

// 置位失败：写一行（对象、设备、进程、事件对象、状态码），同一状态码只写第一次。表在 RKG_CPUEV_DEV，工作项是唯一的
// 写者（同一时刻至多一个在跑），不用锁。只在放掉 Dev->CpuEv.Lock 之后调；对象上的三个字段由调用者在持锁时抄好传进来，
// 这里不再解引用对象（放锁之后并发的 DestroyCpuEvent 可能已经释放它）。
static VOID
RkgCpuevSignalFailLog (_In_ PGPU_DEVICE Dev, _In_ const VOID *Obj, _In_ const VOID *Device, _In_ const VOID *Process,
                       _In_ HANDLE hEvent, _In_ NTSTATUS Status)
{
  ULONG i;

  for (i = 0; i < (ULONG)Dev->CpuEv.FailSlots; i++) {
    if (Dev->CpuEv.FailStatus[i] == (LONG)Status) {
      Dev->CpuEv.FailCount[i]++;
      return;
    }
  }
  if (Dev->CpuEv.FailSlots < (LONG)RKG_CPUEV_SIGNAL_FAIL_SLOTS) {
    i = (ULONG)Dev->CpuEv.FailSlots;
    Dev->CpuEv.FailStatus[i] = (LONG)Status;
    Dev->CpuEv.FailCount[i] = 1;
    Dev->CpuEv.FailSlots++;
    GpuLog('W', "cpu event: object %p (device %p, process %p, dxg event %p): DxgkCbSignalEvent -> 0x%08x; the object stays "
           "registered and later failures with this status are only counted", Obj, Device, Process, hEvent, Status);
  } else if (Dev->CpuEv.FailOther++ == 0) {
    GpuLog('W', "cpu event: more than %u distinct DxgkCbSignalEvent failure statuses (first extra 0x%08x); later failures "
           "are only counted", (ULONG)RKG_CPUEV_SIGNAL_FAIL_SLOTS, Status);
  }
}

// 工作项（DelayedWorkQueue，PASSIVE）。每轮取空环、持 Dev->CpuEv.Lock 遍历对象链；环里这期间又有新项就在同一轮里接着做
// ——同一时刻至多一个工作项在排队，排新的没有意义。失败行在放锁之后写。
// "同一对象在一次执行里只置一次"的保证来自这里的扫描方式：对象链只扫描一遍，每个对象在命中第一个环项时就停止比较
// （内层循环的条件 `!Hit`），之后只为它调一次 DxgkCbSignalEvent；环里有多个项命中同一个对象也不会再调一次。所以对象
// 上不需要"已经报过"的标记位。
static IO_WORKITEM_ROUTINE_EX RkgCpuEvWorker;

static VOID
RkgCpuEvWorker (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  PGPU_DEVICE         Dev = (PGPU_DEVICE)Context;
  RKG_CPUEV_RING_ITEM Batch[RKG_CPUEV_RING_CAP];
  // 放锁之后要写的失败行：对象、设备、进程与事件对象在持锁时抄下来（放锁之后并发的 DestroyCpuEvent 可能已经释放对象，
  // 那时再解引用就是释放后引用）。一轮最多抄这么多，超出的只计数。
  struct {
    const VOID *Obj;
    const VOID *Device;
    const VOID *Process;
    HANDLE      hEvent;
    NTSTATUS    Status;
  } Fail[RKG_CPUEV_SIGNAL_FAIL_SLOTS];
  ULONG Count;
  ULONG FailN;
  ULONG FailOver;
  ULONG i;
  KIRQL Old;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(IoWorkItem);
  if (Dev == NULL) {
    return;
  }
  for (;;) {
    KeAcquireSpinLock(&Dev->CpuEv.RingLock, &Old);
    Count = Dev->CpuEv.RingCount;
    if (Count == 0) {
      Dev->CpuEv.Queued = 0;
      KeSetEvent(&Dev->CpuEv.Idle, IO_NO_INCREMENT, FALSE);    // 置位之后 StopDevice 的等待就能返回
      KeReleaseSpinLock(&Dev->CpuEv.RingLock, Old);
      return;
    }
    RtlCopyMemory(Batch, Dev->CpuEv.Ring, (SIZE_T)Count * sizeof(Batch[0]));
    Dev->CpuEv.RingCount = 0;
    KeReleaseSpinLock(&Dev->CpuEv.RingLock, Old);

    FailN = 0;
    FailOver = 0;
    KeAcquireGuardedMutex(&Dev->CpuEv.Lock);
    for (PLIST_ENTRY P = Dev->CpuEv.List.Flink; P != &Dev->CpuEv.List; P = P->Flink) {
      RKG_CPUEV *E = CONTAINING_RECORD(P, RKG_CPUEV, Link);
      DXGKARGCB_SIGNALEVENT Args;
      NTSTATUS St;
      BOOLEAN Hit = FALSE;

      if (E->Magic != RKG_CPUEV_MAGIC) {
        continue;                                    // 链上不该有别的对象；防御
      }
      for (i = 0; i < Count && !Hit; i++) {
        Hit = (RkgCpuevItemMatches(E, &Batch[i]) != 0u) ? TRUE : FALSE;
      }
      if (!Hit) {
        continue;
      }
      RtlZeroMemory(&Args, sizeof(Args));
      Args.hDxgkProcess = NULL;                      // 0：目标由 hEvent + CpuEventObject 指定（进程句柄不填）
      Args.hEvent = E->hDxgCpuEvent;
      Args.Flags = 0;
#if DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_0
      Args.CpuEventObject = 1;                       // 对已有的 KMD CPU 事件对象置位：不核 hEvent、不查 IRQL（SDK 的说明）
#else
      Args.Flags = 1u;                               // 同样的位：2.7、2.9 的头把整 32 位都叫 Reserved，位 0 是 CpuEventObject
#endif
      St = Dev->Iface.DxgkCbSignalEvent(&Args);
      if (NT_SUCCESS(St)) {
        (VOID)InterlockedIncrement64(&E->Signals);
      } else if (FailN < (ULONG)RKG_CPUEV_SIGNAL_FAIL_SLOTS) {
        Fail[FailN].Obj = E;
        Fail[FailN].Device = E->Device;
        Fail[FailN].Process = E->Process;
        Fail[FailN].hEvent = E->hDxgCpuEvent;
        Fail[FailN].Status = St;
        FailN++;
      } else {
        FailOver++;
      }
    }
    KeReleaseGuardedMutex(&Dev->CpuEv.Lock);

    for (i = 0; i < FailN; i++) {
      RkgCpuevSignalFailLog(Dev, Fail[i].Obj, Fail[i].Device, Fail[i].Process, Fail[i].hEvent, Fail[i].Status);
    }
    if (FailOver != 0) {
      Dev->CpuEv.FailOther += (LONG)FailOver;        // 抄不下的失败只计数（表里同一批的状态码已经写过一次）
    }
  }
}

// 事件源的唯一入口：把事件并进待报环、按需排一个工作项。可在 DISPATCH 及以下调、可持任何锁调：只动自旋锁保护的环与
// 排队标志，不取对象链的互斥量、不分配内存、不写日志（没有工作项时只计数，StopDevice 的计数行写出）。系统没有打开
// 特性时没有对象可置位，直接返回。Target 的意义按 Kind（见 cpuev.h）：RESET 与 DISPLAY_CHANGE 传 NULL（前者全部目标、
// 后者适配器上的全部对象）；StopDevice 之后（Stopping = 1）只计 StopPosts、不排队。
_Use_decl_annotations_
VOID
RkgCpuEvPost (PGPU_DEVICE Dev, VOID *Target, ULONG Kind, ULONG Group)
{
  RKG_CPUEV_RING_ITEM Item;
  PIO_WORKITEM       Wi;
  KIRQL              Old;
  BOOLEAN            Queue = FALSE;

  if (Dev == NULL || Dev->CpuEv.OsEnabled == 0) {
    return;
  }
  if (Kind != RKG_CPUEV_KIND_RESET && Kind != RKG_CPUEV_KIND_DISPLAY_CHANGE && Target == NULL) {
    return;                                          // 目标不明（例如组没有所属进程）：不置位，也不视为"全部"
  }
  Item.Kind = Kind;
  Item.Group = (Kind == RKG_CPUEV_KIND_GROUP_FAULT) ? Group : 0u;
  Item.Target = (Target != NULL) ? (uint64_t)(ULONG_PTR)Target : RKG_CPUEV_TARGET_ALL;

  Wi = NULL;
  KeAcquireSpinLock(&Dev->CpuEv.RingLock, &Old);
  if (Dev->CpuEv.Stopping != 0) {
    Dev->CpuEv.StopPosts++;
  } else if (Dev->CpuEv.WorkItem == NULL) {
    Dev->CpuEv.NoWorkCount++;                        // 没有工作项（启动时分配失败）：事件处理不了，只计数
  } else {
    Dev->CpuEv.RingCount = RkgCpuEvRingMerge(Dev->CpuEv.Ring, Dev->CpuEv.RingCount, &Item);
    if (Dev->CpuEv.Queued == 0) {
      Dev->CpuEv.Queued = 1;
      KeClearEvent(&Dev->CpuEv.Idle);
      Wi = Dev->CpuEv.WorkItem;
      Queue = TRUE;
    }
  }
  KeReleaseSpinLock(&Dev->CpuEv.RingLock, Old);

  if (Queue && Wi != NULL) {
    IoQueueWorkItemEx(Wi, RkgCpuEvWorker, DelayedWorkQueue, Dev);
  }
}

// 设备启动（StartDevice）：链、互斥量、拒绝计数、待报环、空闲事件与失败去重表全部重建，再分配并初始化工作项。
// PASSIVE。工作项分配失败或驱动对象没有登记时事件只计数（Post 的 NoWorkCount），StopDevice 的计数行写出。
_Use_decl_annotations_
VOID
RkgCpuevStartDev (PGPU_DEVICE Dev)
{
  PIO_WORKITEM   Item;
  PDRIVER_OBJECT Drv;

  if (Dev == NULL) {
    return;
  }
  InitializeListHead(&Dev->CpuEv.List);
  KeInitializeGuardedMutex(&Dev->CpuEv.Lock);
  RtlZeroMemory((PVOID)Dev->CpuEv.Refused, sizeof(Dev->CpuEv.Refused));
  KeInitializeSpinLock(&Dev->CpuEv.RingLock);
  RtlZeroMemory((PVOID)Dev->CpuEv.Ring, sizeof(Dev->CpuEv.Ring));
  Dev->CpuEv.RingCount = 0;
  Dev->CpuEv.Queued = 0;
  Dev->CpuEv.StopPosts = 0;
  Dev->CpuEv.NoWorkCount = 0;
  Dev->CpuEv.Stopping = 0;
  KeInitializeEvent(&Dev->CpuEv.Idle, NotificationEvent, TRUE);   // 初始 = 没有工作项
  RtlZeroMemory((PVOID)Dev->CpuEv.FailStatus, sizeof(Dev->CpuEv.FailStatus));
  RtlZeroMemory((PVOID)Dev->CpuEv.FailCount, sizeof(Dev->CpuEv.FailCount));
  Dev->CpuEv.FailSlots = 0;
  Dev->CpuEv.FailOther = 0;
  Dev->CpuEv.WorkItem = NULL;
  // 工作项以本驱动的驱动对象作 IoObject。当工作项在排队或正在执行时，系统为这个对象保持一份引用，因此在例程返回之前
  // 本驱动映像不会被卸载。说明页要求 IoObject 是调用者自己的驱动对象或自己的设备对象；交给 IoQueueWorkItem 的工作项
  // 必须是设备对象，交给 IoQueueWorkItemEx 的可以绑驱动对象，本模块用后者。ACPI 的物理设备对象不能作 IoObject：它不是
  // 本驱动的对象，引用保住的是 ACPI。DriverEntry 无条件登记驱动对象；没有登记时不分配工作项，事件只计数。
  Drv = RkgDriverObject();
  if (Drv == NULL) {
    GpuLog('W', "cpu event: no driver object registered by DriverEntry (RkgDriverObject() = NULL): no work item, "
           "events are counted and dropped until the next start device");
  } else {
    Item = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_POOL_TAG);
    if (Item != NULL) {
      IoInitializeWorkItem(Drv, Item);
      Dev->CpuEv.WorkItem = Item;
    } else {
      GpuLog('W', "cpu event: cannot allocate the %lu-byte work item: events are counted and dropped until the next start "
             "device", (ULONG)IoSizeofWorkItem());
    }
  }
  Dev->CpuEv.Started = 1;
}

// 设备停止（StopDevice，RemoveDevice 作为最后的处理也调）：先置停止中（之后 RkgCpuEvPost 只计数），再等正在跑或排队
// 的工作项返回，然后反初始化并释放工作项。PASSIVE，不持 Dev->CpuEv.Lock（工作项要取它）。重复调用是空操作。
// 环里剩下的项丢弃（没有工作项了）；拒绝计数与停止中到达的 Post 次数在这个计数行里写出。
// 等到空闲事件即可释放，不必等例程返回：系统在调例程之前已把工作项出队，例程里也可以反初始化并释放它
// （IoUninitializeWorkItem、IoFreeWorkItem 的说明页）。例程置空闲、放 RingLock 之后不再访问工作项与 GPU_DEVICE，之后
// 返回的几条指令仍在已加载的本驱动映像里，由工作项绑定的驱动对象引用保住。
_Use_decl_annotations_
VOID
RkgCpuevStopDev (PGPU_DEVICE Dev)
{
  PIO_WORKITEM Item;
  KIRQL        Old;
  ULONG        Left;
  ULONG        i;

  if (Dev == NULL || InterlockedExchange(&Dev->CpuEv.Started, 0) == 0) {
    return;
  }
  KeAcquireSpinLock(&Dev->CpuEv.RingLock, &Old);
  Dev->CpuEv.Stopping = 1;
  KeReleaseSpinLock(&Dev->CpuEv.RingLock, Old);
  // 不设超时：工作项只做有界的工作（取环、遍历链、调回调），超时之后释放会留下仍在执行的工作项。
  (VOID)KeWaitForSingleObject(&Dev->CpuEv.Idle, Executive, KernelMode, FALSE, NULL);
  Item = Dev->CpuEv.WorkItem;
  Dev->CpuEv.WorkItem = NULL;
  if (Item != NULL) {
    IoUninitializeWorkItem(Item);
    ExFreePoolWithTag(Item, RKG_POOL_TAG);
  }
  KeAcquireSpinLock(&Dev->CpuEv.RingLock, &Old);
  Left = Dev->CpuEv.RingCount;
  Dev->CpuEv.RingCount = 0;
  KeReleaseSpinLock(&Dev->CpuEv.RingLock, Old);
  if (Left != 0 || Dev->CpuEv.StopPosts != 0 || Dev->CpuEv.NoWorkCount != 0) {
    GpuLog('I', "cpu event: stop device dropped %lu pending event(s); %ld post(s) arrived while stopping and %lu post(s) "
           "arrived without a work item, all only counted", Left, Dev->CpuEv.StopPosts, Dev->CpuEv.NoWorkCount);
  }
  for (i = 0; i < RKG_CPUEV_R_COUNT; i++) {
    LONG N = Dev->CpuEv.Refused[i];

    if (N != 0) {
      GpuLog('I', "cpu event: refusal %s: %ld time(s)", RkgCpuevReasonName(i), N);
    }
  }
}

