// ddi_ctx.c：设备与上下文的建毁（原 ddi.c 第 1、2 节）。设备簿记与管理员位（CreateDevice 时按调用进程的令牌定一次），
//   四种上下文（普通、系统、空、视频）的构造与销毁各一份，视频节点的节点序拒绝（RkgVidNodeRefuse，ddi_tdr.c 与
//   ddi_misc.c 的按节点查询也调）。挂表与 RkgLog* 包装在 ddi.c。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-CTX、VID-ENG-NODE
//
// 主要函数：
//   RkgCallerIsElevatedAdmin        CreateDevice 时查一次调用进程的令牌（elevated 才算管理员）；显示状态查询在 Escape 现场也调
//   RkgDeviceLookup                 Escape 用：在本适配器的设备表里认 hDevice；认不出返回 NULL
//   RkgDxgkCreateDevice/DestroyDevice   设备簿记；虚拟机进程的设备一律不给管理员位（vmpolicy.h 的 RkgPvAdminGranted）；
//                                    DestroyDevice 代为销毁还挂着的上下文与硬件上下文
//   RkgDxgkCreateContext/DestroyContext 四种上下文按类型建毁（RkgContextNew / RkgContextDestroy）；普通上下文核 RKG_CTX_PRIV、
//                                    建组；虚拟机进程跳过按映像名的优先级映射（RkgPvSkipImagePrioMap）；拒绝 Flags.TestContext；
//                                    硬件调度的拒绝写出开关与系统的状态
#include <ntifs.h>              // SeTokenIsAdmin / SeQueryInformationToken / PsReferencePrimaryToken（令牌查询）
#include "ddi_priv.h"         // 本组几份共用的内部声明（句柄 → 上下文、观察日志限频、互调的原型）
#include "video.h"            // GPU_VIDEO 的定义与视频域入口（RkgVidEncResDetach 等提交、复位、上下文的视频一半；
                              //   DestroyProcess 清视频作业的 RkgVidJobPurge）
#include "dispout.h"          // RkgDispIrqInit / RkgDispControlInterrupt（显示中断与 ControlInterrupt）
#include "hwq.h"              // 硬件调度开关 HwSch 的取值归一、特性握手判定与节点元数据的三个位

// 系统/分页上下文的 ContextInfo：DmaBufferPrivateDataSize 按分页记录定（64 KiB，
// 与 qai.c 的 QUERYSEGMENT4.PagingBufferPrivateDataSize 同值）
#define RKG_SYSCTX_DMA_BUFFER_SIZE       (64u * 1024)
// 三类上下文的 DMA 缓冲段集合一律是光圈段：段集合的位号是段 Id − 1，光圈段 Id 见 vopmmu.h 的 RKG_SEG_APERTURE。
// VidMmInitDmaPool 要求该段带 Aperture 标志（qai.c 的 QUERYSEGMENT 只把光圈段报成 Aperture）。
#define RKG_CTX_DMA_SEGMENT_SET          (1u << (RKG_SEG_APERTURE - 1u))
#define RKG_SYSCTX_DMA_SEGMENT_SET       RKG_CTX_DMA_SEGMENT_SET
#define RKG_PAGING_PRIVATE_DATA_SIZE     (64u * 1024)         // ≥ 8256 = 64 + 512×16（一张满表的 UPDATE 记录）
C_ASSERT(RKG_PAGING_PRIVATE_DATA_SIZE >= FIELD_OFFSET(RKG_PAGING_REC, Pte) + 512u * sizeof(DXGK_PTE));

// =====================================================================================================================
// 1. 设备簿记与管理员位（CreateDevice 时按调用进程的令牌定一次，虚拟机进程一律不给）
// =====================================================================================================================

// 两处虚拟机进程的日志各记一次，之后只计数（同一个原因只写第一次）。计数只进
// 日志，不进 RKG_DIAG——0xE01 的布局与用户态共用，加字段要升 ABI。位 0 用 vmpolicy.h 的 RkgPvSeenBit(0)。
static volatile LONG RkgVmAdminSeen;         // 位 0：已记过 "admin rights not granted"
static volatile LONG RkgVmAdminTimes;        // 带虚拟机进程标志的建设备次数（含记过的那一次）
static volatile LONG RkgVmPrioMapSeen;       // 位 0：已记过"虚拟机进程跳过按映像名映射"
static volatile LONG RkgVmPrioMapTimes;      // 虚拟机进程的普通上下文个数（含记过的那一个）

// 一个令牌是否为 elevated 管理员：SeTokenIsAdmin（Administrators 组且启用——UAC 过滤 token 里该组是 deny-only，
// 返回 FALSE）且 TokenElevation.TokenIsElevated。SeQueryInformationToken 的 TokenElevation 查询分配一块缓冲，由这里释放；
// 查询失败按非管理员。调用者持令牌的引用（或持主令牌 / 主体上下文的锁）。PASSIVE。
static BOOLEAN
RkgTokenIsElevatedAdmin (_In_ PACCESS_TOKEN Tok)
{
  PTOKEN_ELEVATION Elev = NULL;
  BOOLEAN          Admin;

  Admin = SeTokenIsAdmin(Tok);
  if (Admin) {
    if (NT_SUCCESS(SeQueryInformationToken(Tok, TokenElevation, (PVOID *)&Elev)) && Elev != NULL) {
      Admin = (BOOLEAN)(Elev->TokenIsElevated != 0);
      ExFreePool(Elev);
    } else {
      Admin = FALSE;
    }
  }
  return Admin;
}

// 当前进程的主令牌是否为 elevated 管理员。CreateDevice 在创建者进程的上下文里被调 [推断]。
// 显示状态查询（escape.c 的 RkgEscDispState）不要求带设备，它在 Escape 现场调本函数判调用进程；原型在 wddmif.h。
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN
RkgCallerIsElevatedAdmin (VOID)
{
  PACCESS_TOKEN Tok;
  BOOLEAN       Admin;

  Tok = PsReferencePrimaryToken(PsGetCurrentProcess());
  if (Tok == NULL) {
    return FALSE;
  }
  Admin = RkgTokenIsElevatedAdmin(Tok);
  PsDereferencePrimaryToken(Tok);
  return Admin;
}

// 调用线程的有效令牌是否为 elevated 管理员：有客户端令牌（模拟）时取它，否则取本进程的主令牌，判定同上。
// Escape 分发层在管理级码上用它复核调用方——模拟成普通用户的线程即使建设备时是管理员，也在这里被拒。
// 主体上下文由 SeCaptureSubjectContext 取、SeLockSubjectContext 锁住，判完 SeUnlockSubjectContext 再
// SeReleaseSubjectContext，令牌用 SeQuerySubjectContextToken 这个宏取（[SDK: km/ntifs.h] 的这四个）：
// 解锁之后令牌不再由上下文引用，本函数不再访问它。Escape 在 PASSIVE、调用者进程的上下文里
// 执行（docs/kmd/diagnostics/diag-escapes/design.md 的“权限”一节）。原型在 wddmif.h。
_IRQL_requires_(PASSIVE_LEVEL)
BOOLEAN
RkgCallerThreadIsElevatedAdmin (VOID)
{
  SECURITY_SUBJECT_CONTEXT Ctx;
  PACCESS_TOKEN            Tok;
  BOOLEAN                  Admin;

  SeCaptureSubjectContext(&Ctx);
  SeLockSubjectContext(&Ctx);
  Tok = SeQuerySubjectContextToken(&Ctx);            // 宏：有 ClientToken 取它，否则取 PrimaryToken
  Admin = (Tok != NULL) ? RkgTokenIsElevatedAdmin(Tok) : FALSE;
  SeUnlockSubjectContext(&Ctx);
  SeReleaseSubjectContext(&Ctx);
  return Admin;
}

// 设备查找（render.h 的声明写了调用约束）：hDevice 是 CreateDevice 交回 dxgkrnl 的驱动句柄（RKG_DEVICE*），dxgkrnl 在
// DDI 入参（DXGKARG_ESCAPE.hDevice 等）里原样交回。只在本适配器的 DevList 里按指针比对，不解引用调用方给的值：
// 不是本适配器的设备、已销毁的设备与随意的值都返回 NULL。
_Use_decl_annotations_
PRKG_DEVICE
RkgDeviceLookup (PGPU_DEVICE Dev, HANDLE hDevice)
{
  PLIST_ENTRY E;
  KIRQL       Irql;
  PRKG_DEVICE Found = NULL;

  if (Dev == NULL || hDevice == NULL) {
    return NULL;
  }
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  for (E = Dev->DevList.Flink; E != &Dev->DevList; E = E->Flink) {
    PRKG_DEVICE D = CONTAINING_RECORD(E, RKG_DEVICE, Link);
    if ((HANDLE)D == hDevice) {
      Found = D;
      break;
    }
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  return Found;
}

/* d3dkmddi.h 的 DXGKDDI_CREATEDEVICE（PASSIVE）。簿记设备：收下系统给的 Flags（记入设备对象，日志里标出系统设备位），
 * 并按调用进程的令牌定管理员位。
 * 半虚拟化：hKmdProcess 指向的进程对象带虚拟机进程标志时 IsAdmin 一律为假。来宾进程的调用在宿主的 vmmem
 * 上下文里执行，主令牌是宿主的，令牌判定会把来宾进程当成管理员，而诊断 Escape 就按这一位放行。判定本身在
 * vmpolicy.h 的 RkgPvAdminGranted（纯函数）；取不到进程对象时按非虚拟机处理。
 * "admin rights not granted" 只记第一次，之后只计数。 */
NTSTATUS APIENTRY RkgDxgkCreateDevice(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CREATEDEVICE pCreateDevice)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    PRKG_DEVICE D;
    PRKG_PROCESS P;
    ULONG       VmClass;
    BOOLEAN     TokenAdmin;
    KIRQL       Irql;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_CREATEDEVICE);                 /* 每个入口先计数 */
    if (pCreateDevice == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    D = (PRKG_DEVICE)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*D), RKG_POOL_TAG);
    if (D == NULL) {
        return STATUS_NO_MEMORY;
    }
    D->Magic = RKG_DEVICE_MAGIC;
    D->Dev = Dev;
    D->hRtDevice = pCreateDevice->hDevice;           /* in：运行时句柄 */
    D->CreateFlags = pCreateDevice->Flags.Value;
    D->hKmdProcess = pCreateDevice->hKmdProcess;
    D->Pid = PsGetCurrentProcessId();
    P = RkgProcessFromHandle(D->hKmdProcess);        /* 不认识的句柄返回 NULL，按非虚拟机处理 */
    VmClass = (P != NULL) ? (ULONG)RkgPvProcessClass(P->VmProcess, P->VmWorkerProcess) : 0ul;
    TokenAdmin = RkgCallerIsElevatedAdmin();         /* 令牌判定照旧做，虚拟机进程的做法是把它按成假 */
    D->IsAdmin = (BOOLEAN)RkgPvAdminGranted(VmClass, (ULONG)TokenAdmin);
    if (VmClass != 0ul) {
        UNICODE_STRING N;
        LONG           Old;
        LONG           Nth;

        RkgProcessVmName(P, &N);
        Old = InterlockedOr(&RkgVmAdminSeen, RkgPvSeenBit(0));
        Nth = InterlockedIncrement(&RkgVmAdminTimes);
        if (RkgPvFirstLog((int32_t)Old, 0)) {
            GpuLog('I', "ddi: create device %p: VM process, admin rights not granted (process %p, class %u, name %wZ, token "
                   "admin %u, pid %p); later VM devices are only counted #%ld", D, P, VmClass, &N, TokenAdmin, D->Pid, Nth);
        }
    }
    InitializeListHead(&D->CtxList);                 /* 本设备的普通上下文链 */
    InitializeListHead(&D->HwCtxList);               /* 本设备的硬件上下文链（DestroyDevice 代为销毁） */
    KeAcquireSpinLock(&Dev->DevListLock, &Irql);
    InsertTailList(&Dev->DevList, &D->Link);
    KeReleaseSpinLock(&Dev->DevListLock, Irql);
    pCreateDevice->hDevice = (HANDLE)D;              /* out：驱动句柄（Escape 的 hDevice 就是它） */
    GpuLog('I', "ddi: create device %p (rt %p, flags 0x%x%s, pid %p, admin %u, kmd process %p)", D, D->hRtDevice,
           D->CreateFlags, pCreateDevice->Flags.SystemDevice ? " system" : "", D->Pid, D->IsAdmin, D->hKmdProcess);
    return STATUS_SUCCESS;
}

static VOID RkgContextDestroy(_In_ PRKG_CONTEXT C, _In_z_ PCSTR Why);    /* 前置声明 */
static PCSTR RkgContextKindName(_In_ ULONG Kind);                         /* 前置声明 */

/* d3dkmddi.h 的 DXGKDDI_DESTROYDEVICE（单参 hDevice）。簿记销毁。
   还挂着的普通上下文（dxgkrnl 正常会先 DestroyContext）代为销毁——组 TERMINATE + 解绑后再放，'W' */
NTSTATUS APIENTRY RkgDxgkDestroyDevice(IN_CONST_HANDLE hDevice)
{
    PRKG_DEVICE D = RkgDeviceFromHandle(hDevice);
    PGPU_DEVICE Dev;
    KIRQL       Irql;

    if (D == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Dev = D->Dev;
    RkgDiagCountDdi(Dev, RKG_DDI_DESTROYDEVICE);
    for (;;) {
        PRKG_CONTEXT C = NULL;

        KeAcquireSpinLock(&Dev->DevListLock, &Irql);
        if (!IsListEmpty(&D->CtxList)) {
            C = CONTAINING_RECORD(D->CtxList.Flink, RKG_CONTEXT, DevLink);
        }
        KeReleaseSpinLock(&Dev->DevListLock, Irql);
        if (C == NULL) {
            break;
        }
        GpuLog('W', "ddi: destroy device %p: %scontext %p still open, destroying it first", D, RkgContextKindName(C->Kind), C);
        RkgContextDestroy(C, "(by DestroyDevice)");
    }
    RkgHwCtxCleanupDevice(D);                        /* 硬件上下文同款最后处理（hwq.c） */
    KeAcquireSpinLock(&Dev->DevListLock, &Irql);
    RemoveEntryList(&D->Link);
    KeReleaseSpinLock(&Dev->DevListLock, Irql);
    GpuLog(D->Contexts ? 'W' : 'I', "ddi: destroy device %p (%ld context(s) still open)", D, D->Contexts);
    D->Magic = 0;
    ExFreePoolWithTag(D, RKG_POOL_TAG);
    return STATUS_SUCCESS;
}

// =====================================================================================================================
// 2. 上下文（普通、系统、空、视频四种；构造 RkgContextNew 与销毁 RkgContextDestroy 各一份）
// =====================================================================================================================

// 普通（GpuMmu 虚拟）上下文的 ContextInfo——COS GPUVA 模式（DriverManagesResidency），
// DmaBufferSize 取非 0 的 64 KiB（dxgkrnl 是否拿它限 CommandLength 未查到，0 有挡掉全部提交的风险），私有数据 = sizeof(RKG_SUB_PRIV)
// （D3D 用户态驱动的私有数据上限）。
// 段集合不能是 0，开发板转储为证：应用的 Blt 类呈现在 DXGCONTEXT::Present 里首次给普通上下文建 DMA 池，dxgkrnl 给 GDI 上下文
// 建特权 DMA 池（DXGCONTEXT::EnsurePriviledgedDmaPool → dxgmms2!VidMmInitDmaPool）；段集合 0 时 AddDmaBufferToPool 走连续内存
// 分支、不建 VidMm 分配，随后拿空分配映射 GPU VA 而 0x3B。池只在第一次需要 DMA 缓冲时才建，不走旧式 Present 的上下文不受影响。
#define RKG_USRCTX_DMA_BUFFER_SIZE       (64u * 1024)
#define RKG_USRCTX_DMA_SEGMENT_SET       RKG_CTX_DMA_SEGMENT_SET
#define RKG_USRCTX_PRIVATE_DATA_SIZE     ((UINT)sizeof(RKG_SUB_PRIV))      // 336
#define RKG_NULLCTX_DMA_SEGMENT_SET      RKG_CTX_DMA_SEGMENT_SET
C_ASSERT(RKG_SYSCTX_DMA_SEGMENT_SET == (1u << (RKG_SEG_APERTURE - 1u)));
C_ASSERT(RKG_USRCTX_DMA_SEGMENT_SET == (1u << (RKG_SEG_APERTURE - 1u)));
C_ASSERT(RKG_NULLCTX_DMA_SEGMENT_SET == (1u << (RKG_SEG_APERTURE - 1u)));

// ---- 上下文的构造与销毁（四种类型共用一份；类型见 render.h 的 RKG_CTX_KIND_*） ----------------------------------------

// 分配并填公共字段：Magic、类型与三个类型布尔量、所属设备、运行时句柄、节点序、引擎亲和、建立标志，初始化硬件队列链、
// 设备链节点与呈现登记锁（其余字段由 ExAllocatePool2 清零）。不挂链、不计数：建法里可能失败的步骤都在 RkgContextPublish 之前。
static PRKG_CONTEXT
RkgContextNew (_In_ PRKG_DEVICE D, _In_ const DXGKARG_CREATECONTEXT *A, _In_ ULONG Kind)
{
  PRKG_CONTEXT C = (PRKG_CONTEXT)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*C), RKG_POOL_TAG);

  if (C == NULL) {
    GpuLog('W', "ddi: create context on device %p: cannot allocate RKG_CONTEXT (%u bytes, kind %lu) -> STATUS_NO_MEMORY", D,
           (ULONG)sizeof(*C), Kind);
    return NULL;
  }
  C->Magic = RKG_CONTEXT_MAGIC;
  C->Kind = Kind;
  C->System = (BOOLEAN)(Kind == RKG_CTX_KIND_SYSTEM);
  C->Null = (BOOLEAN)(Kind == RKG_CTX_KIND_NULL);
  C->Video = (BOOLEAN)(Kind == RKG_CTX_KIND_VIDEO);
  C->Dev = D->Dev;
  C->Device = D;
  C->hRtContext = A->hContext;
  C->NodeOrdinal = A->NodeOrdinal;
  C->EngineAffinity = A->EngineAffinity;
  C->CreateFlags = A->Flags.Value;
  InitializeListHead(&C->HwQList);
  InitializeListHead(&C->DevLink);
  KeInitializeSpinLock(&C->PBltLock);
  return C;
}

// 建成：填 ContextInfo、计数、挂 Device->CtxList、写回驱动句柄。ContextInfo 的公共部分（段集合一律光圈段、不打补丁）在这里，
// 各类型只给 DMA 缓冲大小、私有数据大小、分配表长度与"驻留由驱动管理"四项。
static VOID
RkgContextPublish (_In_ PRKG_CONTEXT C, _Inout_ DXGKARG_CREATECONTEXT *A, _In_ UINT DmaSize, _In_ UINT PrivSize,
                   _In_ UINT AllocList, _In_ BOOLEAN DriverResidency)
{
  PGPU_DEVICE Dev = C->Dev;
  KIRQL       Irql;

  RtlZeroMemory(&A->ContextInfo, sizeof(A->ContextInfo));
  A->ContextInfo.DmaBufferSize = DmaSize;
  A->ContextInfo.DmaBufferSegmentSet = RKG_CTX_DMA_SEGMENT_SET;
  A->ContextInfo.DmaBufferPrivateDataSize = PrivSize;
  A->ContextInfo.AllocationListSize = AllocList;
  A->ContextInfo.PatchLocationListSize = 0;
  A->ContextInfo.Caps.NoPatchingRequired = 1;
  A->ContextInfo.Caps.DriverManagesResidency = DriverResidency ? 1 : 0;
  A->ContextInfo.PagingCompanionNodeId = 0;
  InterlockedIncrement(&C->Device->Contexts);
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  InsertTailList(&C->Device->CtxList, &C->DevLink);
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  A->hContext = (HANDLE)C;
}

static PCSTR
RkgContextKindName (_In_ ULONG Kind)
{
  switch (Kind) {
  case RKG_CTX_KIND_USER:   return "";
  case RKG_CTX_KIND_NULL:   return "null ";
  case RKG_CTX_KIND_VIDEO:  return "video ";
  case RKG_CTX_KIND_SYSTEM: return "system ";
  default:                  return "? ";
  }
}

// CreateContext 的准入门上限：槽满时绑槽排队、空闲组 SUSPEND/RESUME 换进换出，因此准入只留一条宽松护栏挡失控泄漏。
// 数值 RKG_WDDM_GROUP_LIMIT 在 render.h；建硬件上下文共用同一条护栏。

// 映像名 → 优先级映射。取当前进程映像全路径（ntifs.h 的 SeLocateProcessImageName，PASSIVE；
// CreateContext 在创建者进程的上下文里被调 [推断]），比文件名部分（不分大小写）：内建 dwm.exe 或
// Parameters\PriorityProcesses（REG_MULTI_SZ，StartDevice 读一次，device.c）。命中 → 打一行 + prio_map、返回 TRUE（GPU 内核驱动
// 自己提 HIGH，不过特权门；不用截 15 字符的 PsGetProcessImageFileName，也不用要再开句柄的 ZwQueryInformationProcess）。
static BOOLEAN
RkgImagePrioMap (_In_ PRKG_ENGINE Eng)
{
  static const UNICODE_STRING Dwm = RTL_CONSTANT_STRING(L"dwm.exe");   // 内建项（白名单读不到也总有它）
  PUNICODE_STRING Path = NULL;
  UNICODE_STRING  Base, E;
  PCWSTR          P, End;
  ULONG           i;

  if (!NT_SUCCESS(SeLocateProcessImageName(PsGetCurrentProcess(), &Path)) || Path == NULL) {
    return FALSE;
  }
  for (i = Path->Length / sizeof(WCHAR); i > 0 && Path->Buffer[i - 1] != L'\\'; i--) {   // 文件名部分 = 最后一个 '\' 之后
  }
  Base.Buffer = Path->Buffer + i;
  Base.Length = Path->Length - (USHORT)(i * sizeof(WCHAR));
  End = (PCWSTR)((PUCHAR)Eng->PrioProcs + Eng->PrioProcsBytes);
  for (P = Eng->PrioProcs; P < End && *P != L'\0'; P += E.Length / sizeof(WCHAR) + 1) {   // device.c 已强制双 NUL 收尾
    RtlInitUnicodeString(&E, P);
    if (RtlEqualUnicodeString(&Base, &E, TRUE)) {
      goto Hit;
    }
  }
  if (!RtlEqualUnicodeString(&Base, &Dwm, TRUE)) {
    ExFreePool(Path);
    return FALSE;
  }
Hit:
  InterlockedIncrement(&Eng->WStat.PrioMap);
  GpuLog('I', "prio map: process %p image %wZ -> HIGH", PsGetCurrentProcess(), &Base);
  ExFreePool(Path);
  return TRUE;
}

// 普通上下文 = 一个 WDDM 组的簿记。私有数据 RKG_CTX_PRIV 拷到栈上核
// （QueueCount 只核非 0 且 ≤ RKG_MAX_CS_PER_CSG，多队列放开——PanVK 首个 CreateContextVirtual 即 3 队列；> CsSlotCount 与
// 每队列 RingSize/Prio 由 group.c RkgGroupCheckParams 核）→ hDevice → RKG_DEVICE.hKmdProcess → RKG_PROCESS → VM → group.c 建组簿记
// 与内核对象（不绑槽、不 START；绑槽在调度线程）→ RKG_CONTEXT（Group）→ ContextInfo。失败一律记 'W'/'E' + ctx_rejected。
static NTSTATUS
RkgCreateUserContext (_In_ PRKG_DEVICE D, _Inout_ DXGKARG_CREATECONTEXT *A)
{
  PGPU_DEVICE  Dev = D->Dev;
  PRKG_ENGINE  Eng = RkgEng(Dev);
  RKG_CTX_PRIV Priv;
  PRKG_PROCESS P;
  PRKG_CONTEXT C;
  RKG_GROUP   *G = NULL;
  PLIST_ENTRY  E;
  ULONG        Groups = 0;
  ULONG        VmClass;
  BOOLEAN      VmPrio;
  BOOLEAN      HwQueue = FALSE;                      // 这个上下文可以挂硬件队列
  NTSTATUS     St = STATUS_SUCCESS;

  RtlZeroMemory(&Priv, sizeof(Priv));
  if (A->pPrivateDriverData == NULL || A->PrivateDriverDataSize < sizeof(RKG_CTX_PRIV)) {
    St = STATUS_INVALID_PARAMETER;
    GpuLog('W', "ddi: create context on device %p: private data %p / %u bytes (need %u = RKG_CTX_PRIV)", D, A->pPrivateDriverData,
           A->PrivateDriverDataSize, (ULONG)sizeof(RKG_CTX_PRIV));
    goto Reject;
  }
  __try {
    RtlCopyMemory(&Priv, A->pPrivateDriverData, sizeof(Priv));
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    St = STATUS_INVALID_PARAMETER;
    GpuLog('W', "ddi: create context on device %p: private data %p not readable (0x%08x)", D, A->pPrivateDriverData,
           GetExceptionCode());
    goto Reject;
  }
  if (Priv.Magic != RKG_CTX_PRIV_MAGIC || Priv.Version != RKG_CTX_PRIV_VERSION || Priv.Flags != 0) {
    St = STATUS_INVALID_PARAMETER;
    GpuLog('W', "ddi: create context on device %p: RKG_CTX_PRIV magic %08x version %u flags %x (want %08x / %u / 0)", D, Priv.Magic,
           Priv.Version, Priv.Flags, RKG_CTX_PRIV_MAGIC, RKG_CTX_PRIV_VERSION);
    goto Reject;
  }
  if (Priv.QueueCount == 0 || Priv.QueueCount > RKG_MAX_CS_PER_CSG) {
    St = STATUS_INVALID_PARAMETER;                   // 多队列放开；> CsSlotCount 的拒绝留在 group.c（不重复）
    GpuLog('W', "ddi: create context on device %p: QueueCount %u (1..%u) -> STATUS_INVALID_PARAMETER", D, Priv.QueueCount,
           (ULONG)RKG_MAX_CS_PER_CSG);
    goto Reject;
  }
  if (A->NodeOrdinal != 0) {
    St = STATUS_INVALID_PARAMETER;                   // 单节点
    GpuLog('W', "ddi: create context on device %p: node %u (single node 0)", D, A->NodeOrdinal);
    goto Reject;
  }
  if (A->Flags.HwQueueSupported) {
    /* 硬件调度真正生效（开关 1、系统允许、DDI 已挂表）时接受，并记下这个上下文可以挂硬件队列。
       其余情况返回 STATUS_NOT_SUPPORTED，拒绝行写出开关与系统的状态。 */
    if (RkgHwqAcceptHwQueueSupported(Eng->HwSchActive, (Eng->HwSch == RKG_HWSCH_ON) ? 1u : 0u) == RKG_HWQ_ACCEPT_YES) {
      HwQueue = TRUE;                                /* 建成后再写 accepted 行（见本函数末尾），免得先"接受"再拒绝 */
    } else {
      St = STATUS_NOT_SUPPORTED;                     // 不支持 HW 队列（没挂 CreateHwContext/HwQueue）
      /* 原因写明开关与系统的状态——系统代建的硬件队列也走这一条，看日志就知道要开哪个开关。 */
      GpuLog('W', "ddi: create context on device %p: flags 0x%x ask for HW queues -> STATUS_NOT_SUPPORTED (no hardware queue DDI "
             "is hooked yet; HwSch %lu, os allows %lu, declared %lu)", D, A->Flags.Value, Eng->HwSch, Eng->HwSchOsAllows,
             Eng->HwSchActive);
      goto Reject;
    }
  }
  if (!A->Flags.VirtualAddressing) {
    GpuLog('W', "ddi: create context on device %p: flags 0x%x without VirtualAddressing (accepted; the driver only takes GPU VA submission)",
           D, A->Flags.Value);
  }
  // GPU_INFO / CSIF 只在引擎 START 后可用（组参数检查要用）。运行时电源断电期间（RtpmOff 为 1、引擎 SUSPENDED）缓存仍
  //   有效，建组只改内存，同样放行、不唤醒（gpu_rtpm_calc.h 的 RkgGpuRtpmCtxCreateOk）：用户态驱动建设备之后空闲 50 ms
  //   就断电，随后建上下文被拒时应用收到设备移除
  if (RkgGpuRtpmCtxCreateOk((uint32_t)Eng->State, (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) ? 1u : 0u) == 0u) {
    St = STATUS_DEVICE_NOT_READY;
    GpuLog('W', "ddi: create context on device %p: engine state %ld (not READY or RESETTING, and not SUSPENDED by the runtime "
           "power off; RtpmOff %ld) -> STATUS_DEVICE_NOT_READY", D, Eng->State, Eng->RtpmOff);
    goto Reject;
  }
  // 准入用宽松护栏（宏在 RkgCreateUserContext 上方）；绑不上槽的组在调度线程排队 / 换进换出，不是错误
  RkgLockAcquire(&Eng->SchedLock);
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    Groups++;
  }
  RkgLockRelease(&Eng->SchedLock);
  if (Groups >= RKG_WDDM_GROUP_LIMIT) {
    St = STATUS_DEVICE_BUSY;
    GpuLog('W', "ddi: create context on device %p: %lu WDDM groups already exist (admission limit %u) -> STATUS_DEVICE_BUSY", D,
           Groups, RKG_WDDM_GROUP_LIMIT);
    goto Reject;
  }
  P = RkgProcessFromHandle(D->hKmdProcess);
  if (P == NULL || P->Vm == NULL || P->LeafCount != RKG_RESV_LEAVES) {
    St = STATUS_INSUFFICIENT_RESOURCES;              // 无预留区或叶表时，环与同步对象没有地方放
    GpuLog('E', "ddi: create context on device %p: process %p has no reservation / KMD leaf tables (leaves %u, resv status "
           "0x%08x) -> STATUS_INSUFFICIENT_RESOURCES", D, P, (P != NULL) ? P->LeafCount : 0, (P != NULL) ? P->ResvStatus : 0);
    goto Reject;
  }
  RkgVmGet(P->Vm);                                   // 转给组（RkgGroupCreateWddm 成功持有、失败放）
  // 虚拟机进程不按映像名给高优先级。来宾里的 dwm 在宿主看是 vmmem，映像名对不上内建项与
  // Parameters\PriorityProcesses，映射本来就不会命中；第一个虚拟机进程上下文记一行，之后只计数。
  VmClass = (ULONG)RkgPvProcessClass(P->VmProcess, P->VmWorkerProcess);
  VmPrio = FALSE;
  if (RkgPvSkipImagePrioMap(VmClass)) {
    UNICODE_STRING N;
    LONG           Old;
    LONG           Nth;

    RkgProcessVmName(P, &N);
    Old = InterlockedOr(&RkgVmPrioMapSeen, RkgPvSeenBit(0));
    Nth = InterlockedIncrement(&RkgVmPrioMapTimes);
    if (RkgPvFirstLog((int32_t)Old, 0)) {
      GpuLog('I', "ddi: create context on device %p: VM process, image-name priority map skipped (process %p, class %u, "
             "name %wZ); later VM contexts are only counted #%ld", D, P, VmClass, &N, Nth);
    }
  } else {
    VmPrio = RkgImagePrioMap(Eng);                   // 映像名命中时已打 prio map 行；映射不过特权门
  }
  St = RkgGroupCreateWddmEx(Eng, P->Vm, &Priv, VmPrio, &G);
  if (!NT_SUCCESS(St)) {
    goto Reject;                                     // group.c 已记 'W'/'E'
  }
  C = RkgContextNew(D, A, RKG_CTX_KIND_USER);
  if (C == NULL) {
    RkgGroupDestroyWddm(Eng, G);
    St = STATUS_NO_MEMORY;
    goto Reject;
  }
  C->HwQueueSupported = HwQueue;
  C->Group = G;
  G->SchedLogContext = (HANDLE)C;                    // 调度日志的 hKmdContext 用返回给系统的驱动句柄
  RkgContextPublish(C, A, RKG_USRCTX_DMA_BUFFER_SIZE, RKG_USRCTX_PRIVATE_DATA_SIZE, 0, TRUE);
  InterlockedIncrement(&Eng->WStat.CtxCreated);
  // 日志分两行（GpuLog 单行上限 512 字节）；逐队列 "i:p优先级/r环长" 串照 RkgDiagLineAdd 的拼法
  {
    CHAR  Qs[RKG_MAX_CS_PER_CSG * 16 + 1];
    ULONG Qi, Qn = 0;

    Qs[0] = '\0';
    for (Qi = 0; Qi < Priv.QueueCount; Qi++) {
      CHAR   Item[24];
      size_t N = 0;

      (VOID)RtlStringCbPrintfA(Item, sizeof(Item), "%s%u:p%u/r%u", (Qi != 0) ? ";" : "", Qi, Priv.Queues[Qi].Priority,
                               Priv.Queues[Qi].RingSize);
      (VOID)RtlStringCbLengthA(Item, sizeof(Item), &N);
      if (Qn + N >= sizeof(Qs)) {
        break;                                       // 护栏：8 项 × 16 字符必在缓冲内
      }
      RtlCopyMemory(Qs + Qn, Item, N + 1);
      Qn += (ULONG)N;
    }
    GpuLog('I', "ddi: create context %p (wddm group %u) on device %p: rt %p flags 0x%x affinity 0x%x pid %p; priv prio %u max %u/%u/%u "
           "masks c %llx f %llx t %llx queues %u qs %s", C, G->Handle, D, C->hRtContext, C->CreateFlags, C->EngineAffinity,
           PsGetCurrentProcessId(), Priv.GroupPriority, Priv.MaxCompute, Priv.MaxFragment, Priv.MaxTiler, Priv.ComputeMask,
           Priv.FragmentMask, Priv.TilerMask, Priv.QueueCount, Qs);
  }
  GpuLog('I', "ddi: context %p: process %p vm %u reservation linked %u root %llx (%s); ContextInfo dma %u segset 0x%x priv %u "
         "alloclist %u patch %u caps 0x%x (nopatch %u residency %u) companion %u", C, P, P->Vm->Id, RkgProcessResvLinked(D->hKmdProcess),
         P->Vm->RootPa, P->Vm->RootFromDdi ? "SetRootPageTable" : "lvl-3 UPDATE / none yet", A->ContextInfo.DmaBufferSize,
         A->ContextInfo.DmaBufferSegmentSet, A->ContextInfo.DmaBufferPrivateDataSize, A->ContextInfo.AllocationListSize,
         A->ContextInfo.PatchLocationListSize, A->ContextInfo.Caps.Value, (ULONG)A->ContextInfo.Caps.NoPatchingRequired,
         (ULONG)A->ContextInfo.Caps.DriverManagesResidency, A->ContextInfo.PagingCompanionNodeId);
  if (HwQueue) {
    GpuLog('I', "ddi: context %p: HwQueueSupported accepted (HwSch %lu, os allows %lu, declared %lu): it can host hardware "
           "queues on its own WDDM group %u", C, Eng->HwSch, Eng->HwSchOsAllows, Eng->HwSchActive, G->Handle);
  }
  return STATUS_SUCCESS;

Reject:
  InterlockedIncrement(&Eng->WStat.CtxRejected);
  return St;
}

// 空上下文——dxgkrnl / dwm 给 IDD 渲染适配器建的 GDI 上下文（GDI 设备上 flags 0x6 = GdiContext | VirtualAddressing，
// 无 D3D 用户态驱动的私有数据）。不建组、不占 CSG 槽、不访问 GPU；挂 Device->CtxList（销毁走 RkgContextDestroy，组 NULL 只拆簿记）。ContextInfo：
// AllocationListSize = 256（GDI 上下文必须，d3dkmddi.h 的 DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT）；DMA 段集合 0x1
// （见 RKG_NULLCTX_DMA_SEGMENT_SET）；其余同普通上下文，但驻留不归驱动管（没有 D3D 用户态驱动调 MakeResident）。只持 DevListLock
// 硬件调度生效时还接受 HwQueueSupported（开发板实测 dwm 的 GDI 上下文 flags 为 0x16）。系统在建上下文成功后
// 立即为它建硬件队列，随后经它提交 GDI 的 Present；本驱动为这种上下文建无组队列，提交只执行 blt/fill 记录。
static LONG RkgNullCtxRejNode;      // 节点不是 0
static LONG RkgNullCtxRejHwQueue;   // 带 HwQueueSupported，但硬件调度没生效

// 两个拒绝原因各一个计数器：第一次写全对象、字段与取值，之后只计数，每 64 次重报一行。
static BOOLEAN
RkgNullCtxRejectGate (volatile LONG *Seen, PRKG_DEVICE D, _In_z_ PCSTR Short)
{
  LONG     N = InterlockedIncrement(Seen);
  uint32_t Action = RkgHwqRejectAction((uint32_t)N);

  if (Action == RKG_HWQ_REJECT_PERIODIC) {
    GpuLog('W', "ddi: null context on device %p: same rejection, total %ld: %s", D, N, Short);
  }
  return (Action == RKG_HWQ_REJECT_FIRST) ? TRUE : FALSE;
}

static NTSTATUS
RkgCreateNullContext (_In_ PRKG_DEVICE D, _Inout_ DXGKARG_CREATECONTEXT *A)
{
  PGPU_DEVICE  Dev = D->Dev;
  PRKG_ENGINE  Eng = RkgEng(Dev);
  PRKG_CONTEXT C;
  uint32_t     Plan;
  BOOLEAN      HwQueue;

  if (A->NodeOrdinal != 0) {
    /* 单节点。这一条与 HwQueueSupported 分开判，日志才能看出是哪一条拒绝的。 */
    if (RkgNullCtxRejectGate(&RkgNullCtxRejNode, D, "node is not 0 (single node)")) {
      GpuLog('W', "ddi: null context on device %p: node %u (single node 0) -> STATUS_INVALID_PARAMETER", D, A->NodeOrdinal);
    }
    return STATUS_INVALID_PARAMETER;
  }
  Plan = RkgHwqNullCtxPlan(A->Flags.Value, (Eng != NULL) ? Eng->HwSchActive : 0u,
                           (Eng != NULL && Eng->HwSch == RKG_HWSCH_ON) ? 1u : 0u);
  if (Plan == RKG_HWQ_NULLCTX_REJECT) {
    /* 写出对象、字段 flags 与取值，以及开关与系统的状态——看日志就知道要开哪个开关。 */
    if (RkgNullCtxRejectGate(&RkgNullCtxRejHwQueue, D, "HwQueueSupported without hardware scheduling")) {
      GpuLog('W', "ddi: null context on device %p: flags 0x%x ask for HW queues (GdiContext %u, HwQueueSupported 1) -> "
             "STATUS_NOT_SUPPORTED (HwSch %lu, os allows %lu, declared %lu)", D, A->Flags.Value, A->Flags.GdiContext,
             (Eng != NULL) ? Eng->HwSch : 0u, (Eng != NULL) ? Eng->HwSchOsAllows : 0u,
             (Eng != NULL) ? Eng->HwSchActive : 0u);
    }
    return STATUS_NOT_SUPPORTED;
  }
  HwQueue = (Plan == RKG_HWQ_NULLCTX_ACCEPT) ? TRUE : FALSE;
  C = RkgContextNew(D, A, RKG_CTX_KIND_NULL);        // 节点 0（上面已判），Group = NULL
  if (C == NULL) {
    return STATUS_NO_MEMORY;
  }
  C->HwQueueSupported = HwQueue;                     // 硬件调度生效时接受，可挂无组硬件队列
  RkgContextPublish(C, A, RKG_USRCTX_DMA_BUFFER_SIZE, RKG_USRCTX_PRIVATE_DATA_SIZE, DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT,
                    FALSE);
  InterlockedIncrement(&RkgEng(Dev)->WStat.NullCtxCreated);
  GpuLog('I', "ddi: null context %p created on device %p (device flags 0x%x, pid %p): rt %p flags 0x%x affinity 0x%x; ContextInfo dma %u "
         "segset 0x%x priv %u alloclist %u patch %u caps 0x%x", C, D, D->CreateFlags, D->Pid, C->hRtContext, C->CreateFlags,
         C->EngineAffinity, A->ContextInfo.DmaBufferSize, A->ContextInfo.DmaBufferSegmentSet, A->ContextInfo.DmaBufferPrivateDataSize,
         A->ContextInfo.AllocationListSize, A->ContextInfo.PatchLocationListSize, A->ContextInfo.Caps.Value);
  if (HwQueue) {
    GpuLog('I', "ddi: null context %p (gdi, no group): HwQueueSupported accepted (HwSch %lu, os allows %lu, declared %lu): it can "
           "host a hardware queue that executes blt/fill records on the CPU and never the paging command table", C,
           (Eng != NULL) ? Eng->HwSch : 0u, (Eng != NULL) ? Eng->HwSchOsAllows : 0u,
           (Eng != NULL) ? Eng->HwSchActive : 0u);
  }
  return STATUS_SUCCESS;
}

// 唯一的销毁：摘 Device->CtxList、减计数 → 放呈现登记 → 拆本上下文上的硬件队列 → 按类型收尾（普通上下文：组 TERMINATE +
// 解绑、作业带错完成、放组引用；视频上下文：减视频上下文数，影子页表归进程，只在 RkgDxgkDestroyProcess 释放）→ 还池。
// DestroyContext 与 DestroyDevice（最后处理）共用。
static VOID
RkgContextDestroy (_In_ PRKG_CONTEXT C, _In_z_ PCSTR Why)
{
  PGPU_DEVICE Dev = C->Dev;
  PRKG_ENGINE Eng = RkgEng(Dev);
  PRKG_DEVICE D = C->Device;
  RKG_GROUP  *G = C->Group;
  ULONG       Handle = (G != NULL) ? G->Handle : 0;
  ULONG       Kind = C->Kind;
  KIRQL       Irql;

  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  if (!IsListEmpty(&C->DevLink)) {
    RemoveEntryList(&C->DevLink);
    InitializeListHead(&C->DevLink);
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  InterlockedDecrement(&D->Contexts);
  // 登记副本就在 RKG_CONTEXT 里，随还池一起释放；这里先取出写一行，板上据此确认登记的生命周期结束（登记行与这一行的
  // context 指针相同）。锁只护整块拷贝，日志在锁外。
  if (C->PBltValid) {
    RKG_PRESENT_BLT_REG Gone;

    KeAcquireSpinLock(&C->PBltLock, &Irql);
    Gone = C->PBltReg;
    RtlZeroMemory(&C->PBltReg, sizeof(C->PBltReg));
    C->PBltValid = FALSE;
    KeReleaseSpinLock(&C->PBltLock, Irql);
    GpuLog('I', "ddi: context %p released its present blt registration (template %llx/%u swap %llx/%u, queue %u) %s", C,
           Gone.TemplateVa, Gone.TemplateSize, Gone.SwapVa, Gone.SwapSize, Gone.QueueIndex, Why);
  }
  RkgHwqTeardownContextQueues(C, Why);               // 先拆这个上下文上的硬件队列，再拆组
  if (C->Video) {
    RkgVidEncResDetach(Dev, C);                      // 视频上下文的结果环随上下文释放（未挂环时为空操作）
  }
  C->Magic = 0;

  C->Group = NULL;
  switch (Kind) {
  case RKG_CTX_KIND_USER:
    if (G != NULL) {
      RkgGroupDestroyWddm(Eng, G);
    }
    InterlockedIncrement(&Eng->WStat.CtxDestroyed);
    break;
  case RKG_CTX_KIND_NULL:
    InterlockedIncrement(&Eng->WStat.NullCtxDestroyed);
    break;
  case RKG_CTX_KIND_VIDEO:
    GpuLog('I', "ddi: video context %p: node %u, process %p, shadow %p (the shadow is released only with the process); "
           "%ld video context(s) left", C, C->NodeOrdinal, RkgProcessFromHandle(D->hKmdProcess), C->VidShadow,
           InterlockedDecrement(&Dev->Vid->VidCtxCount));
    break;
  default:
    break;
  }
  GpuLog('I', "ddi: destroy %scontext %p on device %p (wddm group %u, %ld submission(s)) %s", RkgContextKindName(Kind), C, D,
         Handle, C->Submits, Why);
  ExFreePoolWithTag(C, RKG_POOL_TAG);
}

// ---- 视频节点与视频上下文（docs/video/engine/nodes） --------------------------------------------------------------------

// 节点序超出报出的节点数时的拒绝。五个入口（建上下文与四个按节点的查询接口）共用。按（入口，节点序）各一个计数：每一格
// 第一次写对象（设备）、入口名、节点序与报出的节点数，之后只计数。入口按名字归格（表外的名字共用最后一格），节点序 3 以上
// 共用一格。Dev->Vid->NodeRefused 是合计。
#define RKG_VNR_APIS             6u
#define RKG_VNR_NODES            4u
static volatile LONG RkgVnrSeen[RKG_VNR_APIS][RKG_VNR_NODES];

NTSTATUS
RkgVidNodeRefuse (_In_ PGPU_DEVICE Dev, _In_ ULONG Nodes, _In_ UINT NodeOrdinal, _In_z_ PCSTR Api)
{
    static const PCSTR Names[RKG_VNR_APIS - 1u] = {
        "create context", "QueryDependentEngineGroup", "QueryEngineStatus", "GetNodeMetadata", "CalibrateGpuClock"
    };
    ULONG Ai = RKG_VNR_APIS - 1u;
    ULONG Ni = (NodeOrdinal < RKG_VNR_NODES) ? NodeOrdinal : (RKG_VNR_NODES - 1u);
    ULONG i;
    LONG  N;

    for (i = 0; i < RKG_VNR_APIS - 1u; i++) {
        if (strcmp(Api, Names[i]) == 0) {
            Ai = i;
            break;
        }
    }
    (VOID)InterlockedIncrement(&Dev->Vid->NodeRefused);
    N = InterlockedIncrement(&RkgVnrSeen[Ai][Ni]);
    if (N == 1) {
        /* 单元按 vdec0、AV1、编码核的次序编成节点（跳过的单元不占号），节点 2 可能是 AV1，也可能是编码核：三个开关的
           生效值与两套链的状态都写出来 */
        GpuLog('W', "ddi: %s on device %p: node %u refused: the adapter reports %lu node(s), so only the nodes below that "
               "exist; the units are numbered in the order vdec0, AV1, encoder as they come up: vdec0 needs the video "
               "power-on chain (Parameters\\VideoEnable=%lu), AV1 its own chain (VideoAv1; Av1Enable=%lu, Av1State=%lu), "
               "the encoder its own chain (VideoEnc; EncEnable=%lu, EncState=%lu), HwSch=%lu. The same entry and node "
               "are only counted after this", Api, Dev, NodeOrdinal, Nodes, Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Enable,
               Dev->Vid->Unit[RKG_VID_UNIT_AV1].Enable, Dev->Vid->Unit[RKG_VID_UNIT_AV1].State,
               Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Enable, Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State,
               (Dev->Eng != NULL) ? Dev->Eng->HwSch : 0ul);
    }
    return STATUS_INVALID_PARAMETER;
}


/* 视频上下文（节点 1 与节点 2）。视频单元没有命令处理器，也没有硬件队列：不建组、不占 CSG 槽，挂 Device->CtxList，
   销毁走 RkgContextDestroy（Group 为 NULL，不拆组）。顺序见
   docs/video/engine/nodes/design.md 的"建上下文的分流"：
     1 节点序没有视频节点（节点 0、超出节点数上限、以及这次没有报出的单元）→ 拒绝：每个视频单元各要自己的上电链
       完成（vdec0 要 VideoEnable，AV1 另要自己的链，编码核要 VideoEnc）
     2 私有数据不合格（长度、指针、magic、版本、单元号）→ 拒绝，写下对象、字段与取值；单元号必须等于节点表给这个
       节点序的单元号（节点 1 收 1 = VDPU381，节点 2 收 2 = VDPU981 或编码核在节点 2 时的 3）
     3 进程的影子页表：AV1 建 VSI 的，其余（vdec0 与编码节点）建第 2 版的、两份共用。只在进程的第一个该节点的视频
       上下文建立时真正建，判重由 RkgVidShadCreate / RkgVidShadCreateVsi 自己做（已建过直接返回成功），这里不判；
       PASSIVE、持 CtlLock；失败按建上下文失败回报
   视频节点的三个调度标志位在 GetNodeMetadata 里报 0，系统因此不为它们建硬件队列。 */
static NTSTATUS
RkgCreateVideoContext (_In_ PRKG_DEVICE D, _Inout_ DXGKARG_CREATECONTEXT *A)
{
    PGPU_DEVICE              Dev = D->Dev;
    const RKG_VID_NODE_TABLE *T;
    ULONG                    Nodes;
    UINT                     Unit;
    RKG_VID_CTX_PRIV         Priv;
    RKG_VID_CTX_RES          Res;
    PRKG_PROCESS             P;
    PRKG_CONTEXT             C;
    uint32_t                 Have;
    uint32_t                 Reason;
    uint32_t                 Pick;
    NTSTATUS                 St;
    LONG                     Nth;

    /* 节点序没有视频节点（节点 0、超出节点序上限、超出报出的节点数、这次没有报出的单元）一律经 RkgVidNodeRefuse 拒绝：
       单元按 vdec0、AV1、编码核的次序编号，节点 2 可能是 AV1，也可能是编码核，原因行把三个开关与两套链的状态都写出 */
    Nodes = RkgVidNodes(Dev);
    T = RkgVidNodeTableGet(Dev);
    Unit = (UINT)RkgVidNodeUnit(T, A->NodeOrdinal);
    if (A->NodeOrdinal == RKG_VID_NODE_3D || A->NodeOrdinal > RKG_VID_NODE_MAX ||
        RkgVidNodeExists(A->NodeOrdinal, Nodes) == 0u || Unit == RKG_VID_NODE_UNIT_NONE) {
        return RkgVidNodeRefuse(Dev, Nodes, A->NodeOrdinal, "create context");
    }
    /* 混合调度下节点 0 走硬件队列，视频节点在 GetNodeMetadata 里报 ContextSchedulingSupported = 0，只走软件调度。
       正常情况下系统在调用驱动前已按节点元数据拒绝带 HwQueueSupported 的建上下文；这里作入口护栏，遇到时返回
       STATUS_NOT_SUPPORTED，同一原因只在第一次写 W 行，之后只计数。 */
    if (A->Flags.HwQueueSupported) {
        Nth = InterlockedIncrement(&Dev->Vid->CtxHwQueue);
        if (Nth == 1) {
            GpuLog('W', "ddi: create context on device %p: node %u flags 0x%x ask for HW queues -> STATUS_NOT_SUPPORTED: "
                   "video node reports ContextSchedulingSupported = 0 (software-scheduled only); the same reason is only "
                   "counted after this (n=%ld)", D, A->NodeOrdinal, A->Flags.Value, Nth);
        }
        return STATUS_NOT_SUPPORTED;
    }

    /* 私有数据先拷到栈上再判：长度够才读调用者的缓冲，读不通（分页内存被换出以外的访问错误）也按参数无效拒绝 */
    RtlZeroMemory(&Priv, sizeof(Priv));
    Have = 0u;
    if (A->pPrivateDriverData != NULL && A->PrivateDriverDataSize >= (UINT)sizeof(Priv)) {
        __try {
            RtlCopyMemory(&Priv, A->pPrivateDriverData, sizeof(Priv));
            Have = 1u;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            /* 读不通调用者的缓冲（访问违例）按参数无效拒绝。原因行只写第一次，之后只计数 */
            Nth = InterlockedIncrement(&Dev->Vid->CtxUnreadable);
            if (Nth == 1) {
                GpuLog('W', "ddi: create context on device %p: node %u refused: private data %p (%u bytes) not readable "
                       "(0x%08x); the same reason is only counted after this (n=%ld)", D, A->NodeOrdinal,
                       A->pPrivateDriverData, A->PrivateDriverDataSize, GetExceptionCode(), Nth);
            }
            return STATUS_INVALID_PARAMETER;
        }
    }
    Reason = RkgVidCtxAccept(A->PrivateDriverDataSize, (Have != 0u) ? &Priv : NULL, T, A->NodeOrdinal, &Res);
    if (Reason != RKG_VID_CTX_R_OK) {
        Nth = InterlockedIncrement(&Dev->Vid->CtxRefused[Reason]);
        if (Nth == 1) {
            switch (Reason) {
            case RKG_VID_CTX_R_SIZE:
                GpuLog('W', "ddi: create context on device %p: node %u refused: private data size %u < %u "
                       "(RKG_VID_CTX_PRIV) (n=%ld)", D, A->NodeOrdinal, Res.Size, (ULONG)sizeof(Priv), Nth);
                break;
            case RKG_VID_CTX_R_NULL:
                GpuLog('W', "ddi: create context on device %p: node %u refused: no private data (RKG_VID_CTX_PRIV, "
                       "%u bytes) (n=%ld)", D, A->NodeOrdinal, (ULONG)sizeof(Priv), Nth);
                break;
            case RKG_VID_CTX_R_MAGIC:
                GpuLog('W', "ddi: create context on device %p: node %u refused: magic 0x%08x != 'VKGR' (n=%ld)", D,
                       A->NodeOrdinal, Res.Magic, Nth);
                break;
            case RKG_VID_CTX_R_VERSION:
                GpuLog('W', "ddi: create context on device %p: node %u refused: version %u != %u (n=%ld)", D,
                       A->NodeOrdinal, Res.Version, (ULONG)RKG_VID_CTX_PRIV_VERSION, Nth);
                break;
            default:
                /* 期望的单元号取节点表：同一个节点序在不同配置下可能是别的单元（编码核可用时节点 2 就是它） */
                GpuLog('W', "ddi: create context on device %p: node %u refused: unit %u != %u (%s) (n=%ld)", D,
                       A->NodeOrdinal, Res.Unit, (ULONG)Unit, RkgVidJobUnitName(Unit), Nth);
                break;
            }
        }
        return STATUS_INVALID_PARAMETER;
    }
    if (Res.Flags != RKG_VID_CTX_FLAGS_NONE) {
        /* 本批没有定义位，非 0 时受理：后续批次在这里加位，此时拒绝会使旧用户态驱动建不出上下文 */
        GpuLog('D', "ddi: create context on device %p: node %u private data flags 0x%x (no bit is defined yet, accepted)",
               D, A->NodeOrdinal, Res.Flags);
    }

    P = RkgProcessFromHandle(D->hKmdProcess);
    if (P == NULL || P->Vm == NULL) {
        /* 没有进程对象或进程没有 VM：分配影子页表没有意义，也没有别处可放。原因行只写第一次，之后只计数 */
        Nth = InterlockedIncrement(&Dev->Vid->CtxNoVm);
        if (Nth == 1) {
            GpuLog('E', "ddi: create context on device %p: node %u refused: process %p (hKmdProcess %p) has no VM (vm %p) "
                   "-> STATUS_INSUFFICIENT_RESOURCES; the same reason is only counted after this (n=%ld)", D,
                   A->NodeOrdinal, P, D->hKmdProcess, (P != NULL) ? P->Vm : NULL, Nth);
        }
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    /* 影子页表在进程的第一个该节点的视频上下文建立时建：AV1 建 VSI 的，vdec0 与编码节点建第 2 版的（两者共用每进程
       那一份：编码核也是第 2 版的 IOMMU）。入口在 vmmu.c，挂在进程的 VidShad / VidShadVsi 上，只在进程销毁时才释放
       （ddi_misc.c 的 RkgDxgkDestroyProcess，持 PagingLock）。已建过的进程由它们直接返回成功。 */
    Pick = RkgVidNodeShadowSet(T, A->NodeOrdinal);
    RkgLockAcquire(&Dev->CtlLock);
    St = (Pick == RKG_VID_SHAD_PICK_VSI) ? RkgVidShadCreateVsi(Dev, P) : RkgVidShadCreate(Dev, P);
    RkgLockRelease(&Dev->CtlLock);
    if (!NT_SUCCESS(St)) {
        /* 建立失败时 vmmu.c 直接返回失败码、自己不写日志：进程或设备对象为空时返回 STATUS_INVALID_PARAMETER，分配失败时
           返回 STATUS_INSUFFICIENT_RESOURCES（影子表记录、PTA 页或目录页都可能没分配到），原因行在这里写 */
        Nth = InterlockedIncrement(&Dev->Vid->ShadFail);
        if (Nth == 1) {
            if (Pick == RKG_VID_SHAD_PICK_VSI) {     /* 失败行按建的是哪一种影子表写 */
                if (St == STATUS_INVALID_PARAMETER) {
                    GpuLog('E', "ddi: create context on device %p: node %u refused: the VSI shadow page table of process %p "
                           "(pid %p) could not be created, status 0x%08x -> STATUS_INVALID_PARAMETER (the device or "
                           "process object is null); the same reason is only counted after this (n=%ld)", D,
                           A->NodeOrdinal, P, P->Pid, St, Nth);
                } else {
                    GpuLog('E', "ddi: create context on device %p: node %u refused: the VSI shadow page table of process %p "
                           "(pid %p) could not be created, status 0x%08x -> STATUS_INSUFFICIENT_RESOURCES (allocation of "
                           "the shadow table record, the PTA page or the directory page failed); the same reason is only "
                           "counted after this (n=%ld)", D, A->NodeOrdinal, P, P->Pid, St, Nth);
                }
            } else {
                GpuLog('E', "ddi: create context on device %p: node %u refused: the shadow page table of process %p (pid %p) "
                       "could not be created, status 0x%08x -> STATUS_INSUFFICIENT_RESOURCES (directory page allocation "
                       "failed); the same reason is only counted after this (n=%ld)", D, A->NodeOrdinal, P, P->Pid, St, Nth);
            }
        }
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    C = RkgContextNew(D, A, RKG_CTX_KIND_VIDEO);       /* 视频单元没有命令处理器：不建组；没有硬件队列 */
    if (C == NULL) {
        return STATUS_NO_MEMORY;
    }
    RkgVidJobInit(Dev);                               /* 作业队列与它的锁（只第一次生效；PASSIVE，CAS 保证一个赢家） */
    /* 编码、解码与 IEP2 上下文的结果环（Escape 0xE0A / 0xE0B / 0xE0C 按用户序号查询）：随上下文分配，
       RkgContextDestroy 释放。分配失败时拒绝创建该上下文，否则用户态无法按用户序号读取作业结果。结果环按本节点的
       单元号选类别（编码、解码、IEP2 三类各一种项），在 RkgContextPublish 之前挂载。 */
    if (RkgVidEngHasResultRing(RkgVidJobEngineOfNode(T, A->NodeOrdinal))) {
        NTSTATUS RingSt = RkgVidEncResAttach(Dev, C, RkgVidResKindOfUnit((uint32_t)Unit));

        if (!NT_SUCCESS(RingSt)) {
            GpuLog('E', "ddi: create context on device %p: node %u refused: the video result ring (%u items, %u bytes) "
                   "could not be allocated -> 0x%08x", D, A->NodeOrdinal, (ULONG)RKGPU_VENC_RESULT_RING,
                   (ULONG)sizeof(RKG_VID_ENC_RES_RING), RingSt);
            C->Magic = 0;
            ExFreePoolWithTag(C, RKG_POOL_TAG);
            return RingSt;
        }
    }
    /* 副本：AV1 记 VSI 的影子，vdec0 与编码节点记第 2 版的那份；释放只在 RkgDxgkDestroyProcess 里做 */
    C->VidShadow = (Pick == RKG_VID_SHAD_PICK_VSI) ? P->VidShadVsi : P->VidShad;
    /* DmaBufferPrivateDataSize 按本节点的单元取提交私有数据上限（RkgVidCtxPrivDataSize）：解码节点为 3096 =
       3088 + 8（兼容 3088 字节的旧调用方，并容纳可选 8 字节用户序号），编码节点为 16408 = 16400 + 8。系统按该值限制每次
       提交的私有数据长度，报小会导致写表或用户序号被截断。 */
    RkgContextPublish(C, A, RKG_USRCTX_DMA_BUFFER_SIZE, RkgVidCtxPrivDataSize(T, A->NodeOrdinal), 0, FALSE);
    InterlockedIncrement(&Dev->Vid->VidCtxCount);
    GpuLog('I', "ddi: create video context %p on device %p: node %u, rt %p, flags 0x%x, affinity 0x%x, process %p "
           "(pid %p) shadow %p; ContextInfo dma %u segset 0x%x privdata %u (%u video context(s) open)", C, D,
           A->NodeOrdinal, C->hRtContext, C->CreateFlags, C->EngineAffinity, P, P->Pid, C->VidShadow,
           A->ContextInfo.DmaBufferSize, A->ContextInfo.DmaBufferSegmentSet, A->ContextInfo.DmaBufferPrivateDataSize,
           (ULONG)Dev->Vid->VidCtxCount);
    /* 按需上电：打开这个节点的视频设备就是"用到它"的第一个事件之一（另一个是第一笔提交）。启动设备时一个单元都没上电，
       这里按节点排一次上电，工作项在 PASSIVE 持 CtlLock 调用单元的链；上电失败只影响这个节点（作业按失败上报、其余单元
       与别的节点仍然），原因与读数在单元的上电结论行里。不持 CtlLock、任何 IRQL 都行：WantOn 只在本模块的自旋锁下
       记一次请求并排工作项 */
    (VOID)RkgVidRtpmWantOnOpen(Dev, A->NodeOrdinal);
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_CREATECONTEXT（PASSIVE）。先判 Flags.SystemContext，跳过私有数据校验，只建簿记。
   普通上下文走 RkgCreateUserContext。系统上下文不建组、不占 CSG 槽 */
NTSTATUS APIENTRY RkgDxgkCreateContext(IN_CONST_HANDLE hDevice, INOUT_PDXGKARG_CREATECONTEXT pCreateContext)
{
    PRKG_DEVICE  D = RkgDeviceFromHandle(hDevice);
    PRKG_CONTEXT C;
    PGPU_DEVICE  Dev;

    if (D == NULL || pCreateContext == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Dev = D->Dev;
    RkgDiagCountDdi(Dev, RKG_DDI_CREATECONTEXT);
    /* 受保护系统上下文（改写视频保护区用的上下文）不接。本驱动不要求保护区分页上下文
       （qai.c 的 VPRPagingContextRequired = 0），系统不应送来这个标志；送来时写对象（设备）、字段（Flags）
       与取值，同一原因只记第一次，之后只计数（与下面 TestContext 的记法相同）。 */
    if (pCreateContext->Flags.SystemProtectedContext) {
        static LONG SystemProtectedSeen;

        if (InterlockedIncrement(&SystemProtectedSeen) == 1) {
            GpuLog('W', "ddi: create context on device %p: flags 0x%x ask for a system protected context -> "
                   "STATUS_NOT_SUPPORTED: no video protected region (VPRPagingContextRequired = 0)",
                   D, pCreateContext->Flags.Value);
        }
        return STATUS_NOT_SUPPORTED;
    }
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_2)
    /* 内核建上下文标志 DXGK_CREATECONTEXTFLAGS.TestContext（0x20）表示内核态测试上下文（KERNEL_MODE_TESTING），
       本驱动没有声明这个特性。d3dkmddi.h 只在接口 3.2 起定义这个位，低于 3.2 时同一位是 Reserved，
       因此条件与头文件相同。用户态的 D3DDDI_CREATECONTEXTFLAGS.TestContext（0x40，d3dukmdt.h）由系统放进
       本结构的 0x20 位交给驱动（开发板实测：内核日志里建上下文的标志为 0x24）。接口低于 3.2 时该位属 Reserved，
       驱动不检查，按普通上下文建成；3.2 起遇到时拒绝，第一次写清对象（设备、实时上下文）、字段
       （Flags.TestContext）与取值。 */
    if (pCreateContext->Flags.TestContext) {
        static LONG TestContextSeen;

        if (InterlockedIncrement(&TestContextSeen) == 1) {
            GpuLog('W', "ddi: CreateContext refused: device %p rt context %p Flags 0x%x has TestContext=1: the kernel-mode "
                   "testing feature KERNEL_MODE_TESTING is not declared", D, pCreateContext->hContext,
                   pCreateContext->Flags.Value);
        }
        return STATUS_NOT_SUPPORTED;
    }
#endif
    if (pCreateContext->NodeOrdinal != 0) {
        /* 节点 1 起都是视频节点（视频单元没有命令处理器，走另一条建法）；这次没有报出的节点序由
           RkgCreateVideoContext 按节点表拒绝。系统上下文只认节点 0（原因行只写第一次，之后只计数） */
        if (pCreateContext->Flags.SystemContext) {
            LONG Nth = InterlockedIncrement(&Dev->Vid->CtxSysNode);

            if (Nth == 1) {
                GpuLog('W', "ddi: create context on device %p: node %u with SystemContext refused: a system context "
                       "exists only on node 0 (flags 0x%x) -> STATUS_INVALID_PARAMETER; the same reason is only counted "
                       "after this (n=%ld)", D, pCreateContext->NodeOrdinal, pCreateContext->Flags.Value, Nth);
            }
            return STATUS_INVALID_PARAMETER;         /* 系统上下文只认节点 0 */
        }
        return RkgCreateVideoContext(D, pCreateContext);
    }
    if (!pCreateContext->Flags.SystemContext) {
        /* 无私有数据的 GDI 上下文 → 空上下文；SystemContext 有无私有数据都走下面的系统上下文分支 */
        if (pCreateContext->Flags.GdiContext && (pCreateContext->pPrivateDriverData == NULL || pCreateContext->PrivateDriverDataSize == 0)) {
            return RkgCreateNullContext(D, pCreateContext);
        }
        return RkgCreateUserContext(D, pCreateContext);
    }
    C = RkgContextNew(D, pCreateContext, RKG_CTX_KIND_SYSTEM);
    if (C == NULL) {
        return STATUS_NO_MEMORY;
    }
    /* 分页进程的系统上下文带 HwQueueSupported 建出。硬件调度生效时记下它可以挂硬件队列；没有组的上下文只能执行
       CPU 分页表（CreateHwQueue 走系统上下文那条路）。不生效时只建簿记。 */
    C->HwQueueSupported = (BOOLEAN)(pCreateContext->Flags.HwQueueSupported &&
        RkgHwqAcceptHwQueueSupported(RkgEng(Dev)->HwSchActive,
                                     (RkgEng(Dev)->HwSch == RKG_HWSCH_ON) ? 1u : 0u) == RKG_HWQ_ACCEPT_YES);
    /* DmaBufferPrivateDataSize 按分页记录的大小定（64 KiB，与 qai.c 的 QUERYSEGMENT4.PagingBufferPrivateDataSize 同值） */
    RkgContextPublish(C, pCreateContext, RKG_SYSCTX_DMA_BUFFER_SIZE, RKG_PAGING_PRIVATE_DATA_SIZE, 0, FALSE);
    GpuLog('I', "ddi: create system context %p on device %p (rt %p, flags 0x%x, affinity 0x%x); ContextInfo dma %u segset 0x%x "
           "priv %u", C, D, C->hRtContext, C->CreateFlags, C->EngineAffinity, pCreateContext->ContextInfo.DmaBufferSize,
           pCreateContext->ContextInfo.DmaBufferSegmentSet, pCreateContext->ContextInfo.DmaBufferPrivateDataSize);
    if (C->HwQueueSupported) {
        GpuLog('I', "ddi: system context %p: HwQueueSupported accepted (HwSch %lu, os allows %lu): it can host a hardware queue "
               "whose submissions run the paging command table on the CPU", C, RkgEng(Dev)->HwSch, RkgEng(Dev)->HwSchOsAllows);
    }
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_DESTROYCONTEXT（单参 hContext）。四种上下文都经 RkgContextDestroy 销毁。 */
NTSTATUS APIENTRY RkgDxgkDestroyContext(IN_CONST_HANDLE hContext)
{
    PRKG_CONTEXT C = RkgContextFromHandle(hContext);

    if (C == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(C->Dev, RKG_DDI_DESTROYCONTEXT);
    RkgContextDestroy(C, "(DestroyContext)");
    return STATUS_SUCCESS;
}
