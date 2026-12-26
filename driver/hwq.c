// hwq.c：硬件调度（HAGS）的 DDI。四个建毁 DDI：
//   CreateHwContext  = 一个 WDDM 任务组（RkgGroupCreateWddmEx；私有数据沿用建上下文的 RKG_CTX_PRIV 格式）；
//   DestroyHwContext = 拆组与残留硬件队列；
//   CreateHwQueue    = 组里新增一个 CS 队列号（RkgGroupAddHwQueue：环、接口页；同步对象随组建组按上限预分），
//                      记下系统给的进度栅栏句柄与 CPU / GPU 两个映射；
//   DestroyHwQueue   = 拆掉这个队列号（RkgGroupRemoveHwQueue：末位的号连同它前面连续的废弃号缩返回 QueueCount，中间的号标为废弃（Dead））。
// 第五个 DDI：SubmitCommandToHwQueue（不高于 DISPATCH）——判定入参后建作业、挂进该队列的待发表、
// 叫醒调度线程；调度线程照现有路径写环、写门铃寄存器，完成时按队列顺序把 64 位进度值原子写到进度栅栏。
// 上报：写进度栅栏成功后报 MONITORED_FENCE_SIGNALED；硬件队列的页错误报 HWQUEUE_PAGE_FAULTED；
// 看门狗判超时报 GPU_ENGINE_TIMEOUT。三条都走 report.c 的 RkgNotifyInterrupt（同步例程 → NotifyInterrupt → QueueDpc）。
// 内核提交的栅栏：SignalMonitoredFence 在私有命令表末尾追加一条写栅栏记录与一个 DMA 令牌，
// 并把同一条载荷登记进驱动自己的表；执行端（RkgHwqFenceRecExecute，分页命令表与 GDI 执行端共用）只认登记过的记录，
// 写的地址与值取登记的那一份，不取私有数据里的。
// 调度日志：SetSchedulingLogBuffer 记录系统缓冲，group.c 的组状态变化点写带 GPU 时间戳的条目；
// 命中系统指定索引时经 RkgNotifyInterrupt 报 SCHEDULING_LOG_INTERRUPT。
// 系统上下文的栅栏映射：建队列只给 GPU 映射（CPU 映射为 NULL）时，经分页进程页表把 GPU VA 换成内核
// 可写地址（paging.c 的 RkgPagingFenceMap），系统队列的提交完成时用它写进度栅栏；映射随队列建、随队列放。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// DDI 与入参 [SDK: shared/d3dkmddi.h 的 DXGKARG_CREATEHWCONTEXT、DXGKARG_CREATEHWQUEUE、DXGKDDI_DESTROYHWCONTEXT、
// DXGKDDI_DESTROYHWQUEUE 与 DXGKARG_SUBMITCOMMANDTOHWQUEUE（IRQL 不高于 DISPATCH）]，五个槽位都在 2.2 接口块的
// DriverInitialization [SDK: km/dispmprt.h]。
// 进度栅栏的句柄与两个映射在建队列时给出 [SDK: shared/d3dkmddi.h 的 DXGKARG_CREATEHWQUEUE]；提交入参另给一份内核
// CPU 映射 [SDK: shared/d3dkmddi.h 的 DXGKARG_SUBMITCOMMANDTOHWQUEUE]。
// 挂表条件：Parameters\HwSch 换算、归一后为 1（ddi.c DriverEntry；注册表写 1 或 2）。注册表写 0 或 3 时五个槽位保持 NULL，
// DDI 表、节点元数据、CreateContext 都保持原样。
// 读者文档见 docs/kmd/hw-scheduling/hw-queues/README.md 与 docs/kmd/hw-scheduling/hwq-submit/README.md。
// 文档：KMD-HWS
#include "hwq.h"
#include "hwq_calc.h"  // 引擎复位窗口里的上报门控、复位时作废硬件上下文与失败写栅栏日志限次的纯判定
#include "wddmif.h"    // RkgGroupDestroyWddm；render.h 的原型经它已可见
#include "engreset.h"  // RkgErCulpritMark（复位判主因含 PendInvalidate）
#include "jobseq.h"    // JsRingSizeValid（硬件队列私有数据的环长核对，与建上下文同一条规则）、JsParamsFromCsif
#include "host_gdi.h"  // RkgGpuGdiRecRegister / RkgGpuCsParamRegs：给显示文件的两个窄入口（实现在本文件）
#include "reset.h"     // GpuIfacePing（ResumeHwEngine 与单引擎复位第 4 步同一个 100 ms ping）

C_ASSERT(RKG_HWDDI_COUNT <= RKG_DIAG_HWDDI_SLOTS);
C_ASSERT(RKG_HWCTX_MAGIC != RKG_DEVICE_MAGIC && RKG_HWCTX_MAGIC != RKG_CONTEXT_MAGIC &&
         RKG_HWCTX_MAGIC != RKG_PROCESS_MAGIC && RKG_HWCTX_MAGIC != RKG_PROCESS_MAGIC_DEAD);
C_ASSERT(RKG_HWQ_MAGIC != RKG_HWCTX_MAGIC);
/* 纯判定段（hwq_calc.c）不包含 render.h，两个魔数在 hwq.h 里镜像了一份，这里锁住两边一致 */
C_ASSERT(RKG_HWQ_HWCTX_MAGIC == RKG_HWCTX_MAGIC);
C_ASSERT(RKG_HWQ_RKGCTX_MAGIC == RKG_CONTEXT_MAGIC);

// 拒绝日志：同一原因第一次写全（对象、字段、取值），之后只计数，每 64 次重报一行计数。
// 模块级计数只用于日志限频；驱动只管一块 GPU，重建设备后累计值仍在（口径同 ddi.c 的 RkgObsCount）。
static LONG RkgHwqRejCtxNullDevice;  // CreateHwContext：hDevice == NULL
static LONG RkgHwqRejCtxNonDevice;   // CreateHwContext：首参不是 RKG_DEVICE（含启动期适配器句柄）
static LONG RkgHwqRejCtxNullArg;     // CreateHwContext：有效设备，pCreateContext == NULL
static LONG RkgHwqRejCtxDestroy;     // DestroyHwContext：句柄无效
static LONG RkgHwqRejQCreateCtx;     // CreateHwQueue：硬件上下文句柄无效
static LONG RkgHwqRejQCreateArg;     // CreateHwQueue：有效上下文，pCreateHwQueue == NULL
static LONG RkgHwqRejQDestroy;       // DestroyHwQueue：句柄无效
static LONG RkgHwqRejCtxPrivUnreadable; // 上下文私有数据不可读
static LONG RkgHwqRejCtxPrivShort;    // 上下文私有数据非零但不足 RKG_CTX_PRIV
static LONG RkgHwqRejCtxPrivFields;   // 上下文私有数据 Magic / Version / Flags 不合格
static LONG RkgHwqRejCtxPrivQCount;   // 上下文私有数据队列数为 0 或超上限
static LONG RkgHwqRejCtxNode;         // 上下文节点不是 0
static LONG RkgHwqRejCtxAlloc;        // RKG_HWCTX 分配失败
static LONG RkgHwqRejCtxEngine;       // 引擎不是 READY / RESETTING
static LONG RkgHwqRejCtxGroupLimit;   // WDDM 组数到护栏
static LONG RkgHwqRejQNoGroup;       // 队列所属上下文没有组
static LONG RkgHwqRejQPrivUnreadable; // 队列私有数据不可读
static LONG RkgHwqRejQPrivShort;     // 队列私有数据非零但不足 RKG_HWQ_PRIV
static LONG RkgHwqRejQPrivFields;    // 队列私有数据 Magic / Version / Flags 不合格
static LONG RkgHwqRejQPrivPrio;      // 队列私有数据优先级超范围
static LONG RkgHwqRejQPrivRing;      // 队列私有数据环长不合格
static LONG RkgHwqRejQFenceCpu;      // 进度栅栏 CPU 映射为空
static LONG RkgHwqRejQGroup;         // RkgGroupAddHwQueue 拒绝
static LONG RkgHwqRejQAlloc;         // 队列簿记分配失败
static LONG RkgHwqRejSubAdapter;   // 提交：hAdapter == NULL
static LONG RkgHwqRejSubArg;       // 提交：pSubmitCommandToHwQueue == NULL
static LONG RkgHwqRejSubQueue;     // 提交：硬件队列句柄无效
static LONG RkgHwqRejSubNoQueue;   // 提交：硬件队列没有 CS 队列
static LONG RkgHwqRejSubNoCtx;     // 提交：硬件队列没有所属上下文
static LONG RkgHwqRejSubWrongDev;  // 提交：硬件队列属于另一适配器
static LONG RkgHwqRejSubStatus;    // 提交内部失败被映射成 dxgkrnl 接受的返回值
static LONG RkgHwqSubRefused;      // 提交回失败的总次数（无论原因；系统据此把设备标成出错）

// 返回 TRUE = 第一次，调用方接着写全原因（对象、字段、取值）；FALSE = 之后只计数，本函数每 64 次重报一行。
static BOOLEAN
RkgHwqRejectGate (volatile LONG *Seen, _In_z_ PCSTR Short)
{
  LONG N = InterlockedIncrement(Seen);
  uint32_t Action = RkgHwqRejectAction((uint32_t)N);

  if (Action == RKG_HWQ_REJECT_PERIODIC) {
    GpuLog('W', "hwq: same rejection, total %ld: %s", N, Short);
  }
  return (Action == RKG_HWQ_REJECT_FIRST) ? TRUE : FALSE;
}

static PRKG_HWCTX
RkgHwCtxFromHandle (HANDLE h)
{
  PRKG_HWCTX H = (PRKG_HWCTX)h;

  return (H != NULL && H->Magic == RKG_HWCTX_MAGIC) ? H : NULL;
}

static PRKG_HWQ
RkgHwQFromHandle (HANDLE h)
{
  PRKG_HWQ W = (PRKG_HWQ)h;

  return (W != NULL && W->Magic == RKG_HWQ_MAGIC) ? W : NULL;
}

// 硬件队列的归属。两个建上下文入口都能挂硬件队列：CreateHwContext 建出的 RKG_HWCTX，
// 与 CreateContext 带 Flags.HwQueueSupported 建出的 RKG_CONTEXT。按句柄的魔数分辨，不靠调用方约定。
// WrongDev = 1 表示句柄本身合法但属于另一个适配器（调用方按错误路径拒绝）。
typedef struct _RKG_HWQ_OWNER {
  uint32_t     Kind;       // RKG_HWQ_OWNER_*
  uint32_t     Null;       // 1 = 归属是 GDI 空上下文（RKG_CONTEXT.Null）：无组队列里它只执行 blt/fill 记录
  uint32_t     Magic;      // 读到的魔数（日志）
  PRKG_HWCTX   HwCtx;
  PRKG_CONTEXT Ctx;
  RKG_GROUP   *Group;
  PGPU_DEVICE  Dev;
  PRKG_DEVICE  Device;
  BOOLEAN      WrongDev;
} RKG_HWQ_OWNER;

static VOID
RkgHwqOwnerResolve (HANDLE h, PGPU_DEVICE Dev, RKG_HWQ_OWNER *O)
{
  PRKG_HWCTX   H = (PRKG_HWCTX)h;
  PRKG_CONTEXT C = (PRKG_CONTEXT)h;

  RtlZeroMemory(O, sizeof(*O));
  O->Kind = RKG_HWQ_OWNER_INVALID;
  if (H != NULL && H->Magic == RKG_HWCTX_MAGIC) {
    O->Kind = RKG_HWQ_OWNER_HWCTX;
    O->Magic = H->Magic;
    O->HwCtx = H;
    O->Group = H->Group;
    O->Dev = H->Dev;
    O->Device = H->Device;
  } else if (C != NULL && C->Magic == RKG_CONTEXT_MAGIC) {
    O->Kind = RkgHwqOwnerFromMagic(C->Magic, (uint32_t)(C->HwQueueSupported ? 1u : 0u));
    O->Null = (uint32_t)(C->Null ? 1u : 0u);
    O->Magic = C->Magic;
    O->Ctx = C;
    O->Group = C->Group;
    O->Dev = C->Dev;
    O->Device = C->Device;
  } else {
    O->Magic = (H != NULL) ? H->Magic : 0u;
    return;
  }
  O->WrongDev = (BOOLEAN)(Dev != NULL && O->Dev != Dev);
}

// 没有私有数据时的组参数：1 个队列、MEDIUM、全核 mask、环 64 KiB。mask 取引擎启动时读到的 GPU_INFO
// （RkgGroupCheckParams 按"⊆ present"核对，取全集即"不裁剪"）。
static VOID
RkgHwCtxPrivDefaults (PRKG_ENGINE Eng, RKG_CTX_PRIV *Priv)
{
  RtlZeroMemory(Priv, sizeof(*Priv));
  Priv->Magic = RKG_CTX_PRIV_MAGIC;
  Priv->Version = RKG_CTX_PRIV_VERSION;
  Priv->Flags = 0;
  Priv->GroupPriority = RKG_CTX_PRIO_MEDIUM;
  Priv->MaxCompute = 0;
  Priv->MaxFragment = 0;
  Priv->MaxTiler = 0;
  Priv->ComputeMask = Eng->GpuInfo.shader_present;
  Priv->FragmentMask = Eng->GpuInfo.shader_present;
  Priv->TilerMask = Eng->GpuInfo.tiler_present;
  Priv->QueueCount = 1;
  Priv->Queues[0].Priority = 0;
  Priv->Queues[0].RingSize = 0x10000u;               // 64 KiB = 环长上限（jobseq.h 的 JS_RING_MAX_SIZE）
}

// 挂上设备的硬件上下文链（DevListLock 只护链）。
static VOID
RkgHwCtxLink (_In_ PRKG_DEVICE D, _Inout_ PRKG_HWCTX H)
{
  KIRQL Irql;

  KeAcquireSpinLock(&D->Dev->DevListLock, &Irql);
  InsertTailList(&D->HwCtxList, &H->DevLink);
  KeReleaseSpinLock(&D->Dev->DevListLock, Irql);
  InterlockedIncrement(&D->HwContexts);
}

static VOID
RkgHwCtxUnlink (_In_ PRKG_DEVICE D, _Inout_ PRKG_HWCTX H)
{
  KIRQL Irql;

  KeAcquireSpinLock(&D->Dev->DevListLock, &Irql);
  if (!IsListEmpty(&H->DevLink)) {
    RemoveEntryList(&H->DevLink);
    InitializeListHead(&H->DevLink);
  }
  KeReleaseSpinLock(&D->Dev->DevListLock, Irql);
  InterlockedDecrement(&D->HwContexts);
}

static VOID RkgHwqDestroyOne(_Inout_ PRKG_HWQ W, _In_z_ PCSTR Why);   // 实现见 DestroyHwQueue 一节
static VOID RkgHwqFailLogForgetVa(_In_opt_ PVOID CpuVa);              // 实现见进度栅栏一节

// DestroyHwContext 与 DestroyDevice 的最后处理共用：拆残留硬件队列（正常系统先 DestroyHwQueue）、放组引用、放簿记。Why 进日志。
static VOID
RkgHwCtxDestroy (_In_ PRKG_HWCTX H, _In_z_ PCSTR Why)
{
  PRKG_DEVICE D = H->Device;
  PGPU_DEVICE Dev = H->Dev;
  PRKG_ENGINE Eng = RkgEng(Dev);
  RKG_GROUP  *G = H->Group;
  ULONG       Handle = (G != NULL) ? G->Handle : 0;
  ULONG       TornDown = 0;

  for (;;) {
    PRKG_HWQ W = NULL;
    KIRQL    Irql;

    KeAcquireSpinLock(&Dev->DevListLock, &Irql);
    if (!IsListEmpty(&H->HwQList)) {
      W = CONTAINING_RECORD(H->HwQList.Flink, RKG_HWQ, Link);
      RemoveEntryList(&W->Link);
      InitializeListHead(&W->Link);
      InterlockedDecrement(&H->HwQueues);
    }
    KeReleaseSpinLock(&Dev->DevListLock, Irql);
    if (W == NULL) {
      break;
    }
    TornDown++;
    RkgHwqDestroyOne(W, Why);
  }
  RkgHwCtxUnlink(D, H);
  if (G != NULL) {
    RkgGroupDestroyWddm(Eng, G);                     // 放上下文持有的组引用（TERMINATE + 解绑 + 作业带错完成）
  }
  H->Magic = 0;
  ExFreePoolWithTag(H, RKG_POOL_TAG);
  GpuLog('I', "ddi: destroy hw context (group %u, %u hw queue(s) torn down) %s", Handle, TornDown, Why);
}

// DXGKDDI_CREATEHWCONTEXT（PASSIVE）。硬件上下文 = 一个 WDDM 任务组；所在进程没有内核对象预留区时只建簿记（System = 1），
// 对齐系统上下文"不建组、不占槽"的做法——它的队列本就无处放（环与同步对象要在进程 VM 的预留区）。
NTSTATUS APIENTRY RkgDxgkCreateHwContext(IN_CONST_HANDLE hDevice, INOUT_PDXGKARG_CREATEHWCONTEXT pCreateContext)
{
  PRKG_DEVICE              D = (PRKG_DEVICE)hDevice;
  DXGKARG_CREATEHWCONTEXT *A = pCreateContext;
  PGPU_DEVICE              Dev;
  PRKG_ENGINE              Eng;
  RKG_CTX_PRIV             Priv;
  RKG_HWQ_CTX_ENTRY_INPUT  EntryIn;
  RKG_HWQ_CTX_ENTRY_PLAN   EntryPlan;
  PRKG_PROCESS             P;
  PRKG_HWCTX               H;
  RKG_GROUP               *G = NULL;
  BOOLEAN                  HasResv;
  BOOLEAN                  ValidDevice;
  ULONG                    Limit;
  ULONG                    Groups = 0;
  PLIST_ENTRY              E;
  NTSTATUS                 St;

  ValidDevice = (BOOLEAN)(D != NULL && D->Magic == RKG_DEVICE_MAGIC);
  Dev = ValidDevice ? D->Dev : (PGPU_DEVICE)hDevice;
  if (Dev != NULL) {
    RkgDiagCountHwDdi(Dev, RKG_HWDDI_CREATEHWCONTEXT);   // 启动期适配器句柄也计入 5115
  }
  Eng = ValidDevice ? RkgEng(Dev) : NULL;
  RtlZeroMemory(&Priv, sizeof(Priv));
  RtlZeroMemory(&EntryIn, sizeof(EntryIn));
  EntryIn.HandleKind = (D == NULL) ? RKG_HWQ_CTX_HANDLE_NULL
                                   : (ValidDevice ? RKG_HWQ_CTX_HANDLE_DEVICE : RKG_HWQ_CTX_HANDLE_OTHER);
  EntryIn.ArgPresent = (A != NULL) ? 1u : 0u;
  if (ValidDevice && A != NULL && A->pPrivateDriverData != NULL && A->PrivateDriverDataSize != 0) {
    __try {
      RtlCopyMemory(&Priv, A->pPrivateDriverData,
                    (A->PrivateDriverDataSize < sizeof(Priv)) ? A->PrivateDriverDataSize : sizeof(Priv));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      if (RkgHwqRejectGate(&RkgHwqRejCtxPrivUnreadable, "create hw context: private data not readable")) {
        GpuLog('W', "hwq: create hw context on device %p: private data %p not readable (0x%08x) -> STATUS_NOT_IMPLEMENTED",
               D, A->pPrivateDriverData, GetExceptionCode());
      }
      return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, STATUS_INVALID_PARAMETER);
    }
  }
  Limit = (Eng != NULL && Eng->CsSlotCount < RKG_MAX_CS_PER_CSG) ? Eng->CsSlotCount : RKG_MAX_CS_PER_CSG;
  EntryIn.Limit = Limit;
  if (A != NULL) {
    EntryIn.NodeOrdinal = A->NodeOrdinal;
    EntryIn.EngineAffinity = A->EngineAffinity;
    EntryIn.Flags = A->Flags.Value;
    EntryIn.PrivLen = A->PrivateDriverDataSize;
  }
  EntryIn.PrivMagic = Priv.Magic;
  EntryIn.PrivVersion = Priv.Version;
  EntryIn.PrivFlags = Priv.Flags;
  EntryIn.PrivQueueCount = Priv.QueueCount;
  (VOID)RkgHwqCreateHwContextEntry(&EntryIn, &EntryPlan);
  if (EntryPlan.Action != RKG_HWQ_CTX_ENTRY_PROCEED) {
    switch (EntryPlan.Reason) {
      case RKG_HWQ_CTX_ENTRY_R_NULL_DEVICE:
        if (RkgHwqRejectGate(&RkgHwqRejCtxNullDevice, "create hw context: null device handle")) {
          GpuLog('W', "hwq: create hw context: hDevice is NULL, pCreateContext %p -> STATUS_NOT_IMPLEMENTED", A);
        }
        break;
      case RKG_HWQ_CTX_ENTRY_R_NON_DEVICE:
        if (RkgHwqRejectGate(&RkgHwqRejCtxNonDevice, "create hw context: non-device handle")) {
          GpuLog('W', "hwq: create hw context: hDevice %p is not RKG_DEVICE (magic %08x); startup/system hardware "
                 "contexts are not implemented -> STATUS_NOT_IMPLEMENTED", hDevice, (D != NULL) ? D->Magic : 0u);
        }
        break;
      case RKG_HWQ_CTX_ENTRY_R_NULL_ARG:
        if (RkgHwqRejectGate(&RkgHwqRejCtxNullArg, "create hw context: null argument")) {
          GpuLog('W', "hwq: create hw context on device %p: pCreateContext is NULL -> STATUS_NOT_IMPLEMENTED", hDevice);
        }
        break;
      case RKG_HWQ_CTX_ENTRY_R_NODE:
        if (RkgHwqRejectGate(&RkgHwqRejCtxNode, "create hw context: node not 0")) {
          GpuLog('W', "hwq: create hw context on device %p: node %u (single node 0) -> STATUS_NOT_IMPLEMENTED",
                 D, EntryPlan.NodeOrdinal);
        }
        break;
      case RKG_HWQ_CTX_ENTRY_R_PRIV_SHORT:
        if (RkgHwqRejectGate(&RkgHwqRejCtxPrivShort, "create hw context: short private data")) {
          GpuLog('W', "hwq: create hw context on device %p: private data %u bytes (need 0 or %u = RKG_CTX_PRIV) -> "
                 "STATUS_NOT_IMPLEMENTED", D, A->PrivateDriverDataSize, (ULONG)sizeof(RKG_CTX_PRIV));
        }
        break;
      case RKG_HWQ_CTX_ENTRY_R_PRIV_FIELDS:
        if (RkgHwqRejectGate(&RkgHwqRejCtxPrivFields, "create hw context: bad private data fields")) {
          GpuLog('W', "hwq: create hw context on device %p: private data magic %08x version %u flags %x -> "
                 "STATUS_NOT_IMPLEMENTED", D, Priv.Magic, Priv.Version, Priv.Flags);
        }
        break;
      case RKG_HWQ_CTX_ENTRY_R_PRIV_QCOUNT:
        if (RkgHwqRejectGate(&RkgHwqRejCtxPrivQCount, "create hw context: bad private queue count")) {
          GpuLog('W', "hwq: create hw context on device %p: private queue count %u (valid 1..%u) -> "
                 "STATUS_NOT_IMPLEMENTED", D, Priv.QueueCount, Limit);
        }
        break;
    }
    return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, STATUS_INVALID_PARAMETER);
  }
  // 运行时电源断电期间（RtpmOff 为 1、SUSPENDED）同样放行：建组只用缓存的 GPU_INFO 与 CSIF、只改内存（gpu_rtpm_calc.h）
  if (RkgGpuRtpmCtxCreateOk((uint32_t)Eng->State, (InterlockedCompareExchange(&Eng->RtpmOff, 0, 0) != 0) ? 1u : 0u) == 0u) {
    if (RkgHwqRejectGate(&RkgHwqRejCtxEngine, "create hw context: engine not ready")) {
      GpuLog('W', "hwq: create hw context on device %p: field Eng->State %ld (need READY or RESETTING, or SUSPENDED by the "
             "runtime power off; RtpmOff %ld) -> STATUS_DEVICE_NOT_READY", D, Eng->State, Eng->RtpmOff);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, STATUS_DEVICE_NOT_READY);
  }
  P = RkgProcessFromHandle(D->hKmdProcess);
  HasResv = (BOOLEAN)(P != NULL && P->Vm != NULL && P->LeafCount == RKG_RESV_LEAVES);
  if (HasResv) {
    if (EntryPlan.Private.Action == RKG_HWCTX_A_DEFAULT) {
      RkgHwCtxPrivDefaults(Eng, &Priv);
    }
    RkgLockAcquire(&Eng->SchedLock);                 // 同 RkgCreateUserContext：数一遍 WDDM 组（宽松护栏）
    for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
      Groups++;
    }
    RkgLockRelease(&Eng->SchedLock);
    if (Groups >= RKG_WDDM_GROUP_LIMIT) {
      if (RkgHwqRejectGate(&RkgHwqRejCtxGroupLimit, "create hw context: WDDM group guardrail")) {
        GpuLog('W', "hwq: create hw context on device %p: %lu WDDM groups already exist (guardrail %u) -> STATUS_NOT_IMPLEMENTED",
               D, Groups, (ULONG)RKG_WDDM_GROUP_LIMIT);
      }
      return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, STATUS_DEVICE_BUSY);
    }
    RkgVmGet(P->Vm);                                 // 转给组（RkgGroupCreateWddmEx 成功持有、失败放）
    St = RkgGroupCreateWddmEx(Eng, P->Vm, &Priv, FALSE, &G);
    if (!NT_SUCCESS(St)) {
      GpuLog('W', "hwq: create hw context on device %p: wddm group rejected 0x%08x (group.c logged the fields)", D, St);
      return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, St);
    }
  }
  H = (PRKG_HWCTX)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*H), RKG_POOL_TAG);
  if (H == NULL) {
    if (G != NULL) {
      RkgGroupDestroyWddm(Eng, G);
    }
    if (RkgHwqRejectGate(&RkgHwqRejCtxAlloc, "create hw context: bookkeeping allocation failed")) {
      GpuLog('W', "hwq: create hw context on device %p: RKG_HWCTX allocation of %u bytes (non-paged) failed -> STATUS_NO_MEMORY",
             D, (ULONG)sizeof(*H));
    }
    return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWCONTEXT, STATUS_NO_MEMORY);
  }
  H->Magic = RKG_HWCTX_MAGIC;
  H->Dev = Dev;
  H->Device = D;
  H->hRtHwContext = A->hHwContext;
  H->NodeOrdinal = EntryPlan.NodeOrdinal;
  H->CreateFlags = EntryPlan.Flags;
  H->Group = G;
  H->System = (BOOLEAN)(G == NULL);
  H->HwQueues = 0;
  InitializeListHead(&H->HwQList);
  InitializeListHead(&H->DevLink);
  RkgHwCtxLink(D, H);
  if (G != NULL) {
    G->hHwContext = A->hHwContext;                   // 引擎复位后按它调 DxgkCbInvalidateHwContext
    G->SchedLogContext = (HANDLE)H;                  // 日志条目用返回给系统的驱动句柄，不用运行时句柄
  }
  A->hHwContext = (HANDLE)H;
  A->ContextCaps.UseIoMmu = 1;                       // GPU 用自己的 MMU（GpuMmu）取址 [推断]
  GpuLog('I', "ddi: create hw context %p on device %p: rt %p node %u flags 0x%x; %s queues %u (priv %u bytes, process %p "
         "leaves %u)", H, D, H->hRtHwContext, H->NodeOrdinal, H->CreateFlags,
         (G != NULL) ? "wddm group" : "bookkeeping only (no KMD leaf-table reservation, no group)", EntryPlan.Private.QueueCount,
         A->PrivateDriverDataSize, P, (P != NULL) ? P->LeafCount : 0);
  return STATUS_SUCCESS;
}

// DXGKDDI_DESTROYHWCONTEXT（PASSIVE，单参）。
NTSTATUS APIENTRY RkgDxgkDestroyHwContext(IN_CONST_HANDLE hHwContext)
{
  PRKG_HWCTX H = RkgHwCtxFromHandle(hHwContext);

  if (H == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejCtxDestroy, "destroy hw context: bad handle")) {
      GpuLog('W', "hwq: destroy hw context: handle %p is not a live hardware context -> STATUS_NOT_IMPLEMENTED", hHwContext);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_DESTROYHWCONTEXT, STATUS_INVALID_PARAMETER);
  }
  RkgDiagCountHwDdi(H->Dev, RKG_HWDDI_DESTROYHWCONTEXT);
  RkgHwCtxDestroy(H, "(DestroyHwContext)");
  return STATUS_SUCCESS;
}

// 组作废用的上下文句柄（判定是纯函数 RkgHwqInvalidateHandlePlan，规则见 hwq_calc.h）。CreateContext 带 HwQueueSupported
// 建出的上下文在这里记：DxgkCbInvalidateHwContext 的 hHwContext 是系统交给 DxgkDdiCreateContext 的运行时句柄
// [SDK: shared/d3dkmddi.h 的 DXGKARGCB_INVALIDATEHWCONTEXT]。开发板实测系统不调 CreateHwContext，应用的上下文全部走这一路；不记的话
// ResetHwEngine 终止了组也作废不了它，系统继续向它提交，应用收不到设备移除。在建硬件队列时记，而不在建上下文时记：
// 只有带硬件队列的上下文才会有作业被复位终止。组的句柄由引擎复位与作业超时杀组在 SchedLock 下读，这里同样在
// SchedLock 下写。PASSIVE。
static LONG RkgHwqInvHandleRejects[RKG_HWQ_INVH_DRIVER + 1u];   // 不记句柄的次数，按判定分槽（日志限频）
static LONG RkgHwqInvHandleRecords;                              // 记下句柄的次数（前几次写 'I'）

static VOID
RkgHwqRecordInvalidateHandle (PRKG_ENGINE Eng, PRKG_CONTEXT C, RKG_GROUP *G)
{
  uint32_t Plan;
  HANDLE   Before;
  LONG     Nth;

  if (Eng == NULL || C == NULL || G == NULL) {
    return;
  }
  RkgLockAcquire(&Eng->SchedLock);
  Before = G->hHwContext;
  Plan = RkgHwqInvalidateHandlePlan((uint64_t)(ULONG_PTR)Before, (uint64_t)(ULONG_PTR)C->hRtContext,
                                    (uint64_t)(ULONG_PTR)C);
  if (Plan == RKG_HWQ_INVH_RECORD) {
    G->hHwContext = C->hRtContext;
  }
  RkgLockRelease(&Eng->SchedLock);
  if (Plan == RKG_HWQ_INVH_RECORD) {
    Nth = InterlockedIncrement(&RkgHwqInvHandleRecords);
    GpuLog(Nth <= 32 ? 'I' : 'D', "hwq: context %p (group %u): hw context handle for DxgkCbInvalidateHwContext = runtime "
           "context handle %p from CreateContext (HwQueueSupported) (record #%ld)", C, G->Handle, C->hRtContext, Nth);
  } else if (Plan != RKG_HWQ_INVH_KEEP && Plan < RTL_NUMBER_OF(RkgHwqInvHandleRejects)) {
    Nth = InterlockedIncrement(&RkgHwqInvHandleRejects[Plan]);
    if (Nth == 1) {
      GpuLog('W', "hwq: context %p (group %u): no hw context handle recorded for DxgkCbInvalidateHwContext: field "
             "hRtContext %p, driver handle %p: %s; an engine reset that terminates this group cannot invalidate it "
             "(#%ld for this reason)", C, G->Handle, C->hRtContext, C, RkgHwqInvalidateHandleName(Plan), Nth);
    }
  }
}

// ---- 系统在本设备启动之后交来的运行时硬件队列句柄 -------------------------------------------------------------
// 页错误载荷的 FaultedHwQueue 只能填系统认得的句柄：建队列时的 hHwQueue 入参，且是本设备启动之后为那个进程交来的。
// dxgmms2 的处理硬件队列页错误的 DPC 拿它找自己的队列对象，找不到就经空指针读字段（0xD1，Verifier 开着的那一轮
// 三轮转储都是这样：载荷只带这个句柄、没有 FENCE_INVALID）。重启设备之后系统交来的是另一批句柄，拆掉的队列、别的
// 进程的队列也都认不得，所以报之前先核这张表；核不上就降级到组的硬件上下文，再没有就只记日志（不改蓝屏）。
// 表在 CreateHwQueue 记、RkgHwqDestroyOne 删、StartDevice 清空。驱动只管一块 GPU，所以按模块存一份（同本文件暂扣表的口径）。
#define RKG_HWQ_RT_SLOTS 128u
typedef struct _RKG_HWQ_RT_SLOT {
  HANDLE hRt;        // 系统交来的运行时队列句柄；NULL = 空格
  HANDLE hProcess;   // 它所属进程的 hDxgkProcess；NULL = 系统 / GDI 上下文
} RKG_HWQ_RT_SLOT;

static KSPIN_LOCK      RkgHwqRtLock;
static RKG_HWQ_RT_SLOT RkgHwqRtTab[RKG_HWQ_RT_SLOTS];
static LONG            RkgHwqRtOver;      // 表满、句柄没记下的次数（那些句柄的页错误只记日志、不报）

// 队列所属进程的 hDxgkProcess：没有组、组没有 VM 或进程时回 NULL（系统与 GDI 上下文不属于用户进程）。
static HANDLE
RkgHwqOwnerProcess (RKG_GROUP *G)
{
  if (G == NULL || G->Vm == NULL || G->Vm->Process == NULL) {
    return NULL;
  }
  return G->Vm->Process->hDxgkProcess;
}

// 记下一个系统交来的句柄（同一个句柄再交来时更新进程）。表满只计数：那个句柄的页错误上报会核不上，降级后不报。
static VOID
RkgHwqRtRegister (HANDLE hRt, HANDLE hProcess)
{
  KIRQL Irql;
  ULONG Free = RKG_HWQ_RT_SLOTS;
  ULONG i;
  LONG  Over;

  if (hRt == NULL) {
    return;                                    // 系统没给句柄（不该发生）：不记，页错误也不按它报
  }
  KeAcquireSpinLock(&RkgHwqRtLock, &Irql);
  for (i = 0; i < RKG_HWQ_RT_SLOTS; i++) {
    if (RkgHwqRtTab[i].hRt == hRt) {
      RkgHwqRtTab[i].hProcess = hProcess;
      KeReleaseSpinLock(&RkgHwqRtLock, Irql);
      return;
    }
    if (RkgHwqRtTab[i].hRt == NULL && Free == RKG_HWQ_RT_SLOTS) {
      Free = i;
    }
  }
  if (Free != RKG_HWQ_RT_SLOTS) {
    RkgHwqRtTab[Free].hProcess = hProcess;
    RkgHwqRtTab[Free].hRt = hRt;               // 句柄最后写：核表的读到非空句柄时进程已经写好
    KeReleaseSpinLock(&RkgHwqRtLock, Irql);
    return;
  }
  KeReleaseSpinLock(&RkgHwqRtLock, Irql);
  Over = InterlockedIncrement(&RkgHwqRtOver);
  if (Over == 1 || (Over % 64) == 0) {
    GpuLog('W', "hwq: runtime hw queue table full (%u slots): handle %p is not recorded, a page fault attributed to it is "
           "only logged and not reported (#%ld)", (ULONG)RKG_HWQ_RT_SLOTS, hRt, Over);
  }
}

// 放掉一个句柄（DestroyHwQueue / 整卡收尾）。句柄不在表上时什么都不做。
static VOID
RkgHwqRtForget (HANDLE hRt)
{
  KIRQL Irql;
  ULONG i;

  if (hRt == NULL) {
    return;
  }
  KeAcquireSpinLock(&RkgHwqRtLock, &Irql);
  for (i = 0; i < RKG_HWQ_RT_SLOTS; i++) {
    if (RkgHwqRtTab[i].hRt == hRt) {
      RkgHwqRtTab[i].hRt = NULL;               // 句柄先清：之后核这张表的都看不到它
      RkgHwqRtTab[i].hProcess = NULL;
      break;
    }
  }
  KeReleaseSpinLock(&RkgHwqRtLock, Irql);
}

// StartDevice 与整卡收尾：清空（重启之后旧句柄系统不再认得，报出去就是 0xD1）。
VOID
RkgHwqRtForgetAll (VOID)
{
  KIRQL Irql;

  KeAcquireSpinLock(&RkgHwqRtLock, &Irql);
  RtlZeroMemory(RkgHwqRtTab, sizeof(RkgHwqRtTab));
  KeReleaseSpinLock(&RkgHwqRtLock, Irql);
}

// 这个运行时队列句柄是不是本设备启动之后为这个进程交来的那一个：是才允许填进页错误载荷。hProcess 为 NULL 时只核句柄
// （复位窗口里的补报没有记下进程）。任意 IRQL，不持别的锁时调。
_Use_decl_annotations_
BOOLEAN
RkgHwqRtHandleLive (HANDLE hRt, HANDLE hProcess)
{
  KIRQL   Irql;
  ULONG   i;
  BOOLEAN Live = FALSE;

  if (hRt == NULL) {
    return FALSE;
  }
  KeAcquireSpinLock(&RkgHwqRtLock, &Irql);
  for (i = 0; i < RKG_HWQ_RT_SLOTS; i++) {
    if (RkgHwqRtTab[i].hRt == hRt) {
      Live = (hProcess == NULL || RkgHwqRtTab[i].hProcess == hProcess) ? TRUE : FALSE;
      break;
    }
  }
  KeReleaseSpinLock(&RkgHwqRtLock, Irql);
  return Live;
}

// DXGKDDI_CREATEHWQUEUE（PASSIVE，首参 = hHwContext）。硬件队列 = 组里新增一个 CS 队列号；进度栅栏三样
// [SDK: shared/d3dkmddi.h 的 DXGKARG_CREATEHWQUEUE] 原样记下（完成时由提交路径写值）。只簿记的上下文（无组）拒绝。
NTSTATUS APIENTRY RkgDxgkCreateHwQueue(IN_CONST_HANDLE hHwContext, INOUT_PDXGKARG_CREATEHWQUEUE pCreateHwQueue)
{
  RKG_HWQ_OWNER         O;
  DXGKARG_CREATEHWQUEUE *A = pCreateHwQueue;
  PRKG_ENGINE           Eng;
  RKG_HWQ_PRIV          Priv;
  RKG_HWQ_PLAN          Plan;
  PRKG_HWQ              W;
  RKG_QUEUE            *Q = NULL;
  PVOID                 Self;
  PVOID                 FenceVa = NULL;
  PMDL                  FenceMdl = NULL;
  ULONG64               FencePa = 0;
  ULONG                 FencePending = 0;
  PCSTR                 FenceWhy = NULL;
  uint32_t              FencePlan;
  uint32_t              Path;
  NTSTATUS              St;

  if (A != NULL) {
    // 入参在任何拒绝或成功返回之前都完整留下；NativeProgressFence 决定栅栏句柄属于哪一族对象。
    GpuLog('I', "hwq: create hw queue input: context %p rt queue %p flags 0x%x (DisableGpuTimeout %u NoBroadcastSignal %u "
           "NoBroadcastWait %u NoKmdAccess %u UserModeSubmission %u NativeProgressFence %u TestQueue %u Reserved 0x%x) "
           "priv %p+%u progress fence h %u cpu %p gpu %llx", hHwContext, A->hHwQueue, A->Flags.Value,
           A->Flags.DisableGpuTimeout, A->Flags.NoBroadcastSignal, A->Flags.NoBroadcastWait, A->Flags.NoKmdAccess,
           A->Flags.UserModeSubmission, A->Flags.NativeProgressFence, A->Flags.TestQueue, A->Flags.Reserved,
           A->pPrivateDriverData, A->PrivateDriverDataSize, A->hHwQueueProgressFence,
           A->HwQueueProgressFenceCPUVirtualAddress, A->HwQueueProgressFenceGPUVirtualAddress);
  } else {
    GpuLog('I', "hwq: create hw queue input: context %p, pCreateHwQueue is NULL", hHwContext);
  }
  RkgHwqOwnerResolve(hHwContext, NULL, &O);
  if (O.Kind != RKG_HWQ_OWNER_HWCTX && O.Kind != RKG_HWQ_OWNER_CONTEXT) {
    if (RkgHwqRejectGate(&RkgHwqRejQCreateCtx, "create hw queue: bad context handle")) {
      GpuLog('W', "hwq: create hw queue: hHwContext %p is not a live hardware context or a HwQueueSupported context "
             "(magic %08x, owner kind %u), arg %p -> STATUS_NOT_IMPLEMENTED", hHwContext, O.Magic, O.Kind, A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, STATUS_INVALID_PARAMETER);
  }
  Self = (O.Kind == RKG_HWQ_OWNER_HWCTX) ? (PVOID)O.HwCtx : (PVOID)O.Ctx;
  if (A == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejQCreateArg, "create hw queue: null argument")) {
      GpuLog('W', "hwq: create hw queue on context %p: pCreateHwQueue is NULL -> STATUS_NOT_IMPLEMENTED", Self);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, STATUS_INVALID_PARAMETER);
  }
  Eng = RkgEng(O.Dev);
  RkgDiagCountHwDdi(O.Dev, RKG_HWDDI_CREATEHWQUEUE);
  Path = RkgHwqQueuePath(O.Kind, (O.Group != NULL) ? 1u : 0u, O.Null);
  if (Path == RKG_HWQ_QPATH_REJECT) {
    if (RkgHwqRejectGate(&RkgHwqRejQNoGroup, "create hw queue: context has no group")) {
      GpuLog('W', "hwq: create hw queue on context %p (owner kind %u): its process has no KMD leaf-table reservation, the context is "
             "bookkeeping only -> STATUS_NOT_IMPLEMENTED", Self, O.Kind);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, STATUS_NOT_SUPPORTED);
  }
  RtlZeroMemory(&Priv, sizeof(Priv));
  if (A->pPrivateDriverData != NULL && A->PrivateDriverDataSize != 0) {
    __try {
      RtlCopyMemory(&Priv, A->pPrivateDriverData,
                    (A->PrivateDriverDataSize < sizeof(Priv)) ? A->PrivateDriverDataSize : sizeof(Priv));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      if (RkgHwqRejectGate(&RkgHwqRejQPrivUnreadable, "create hw queue: private data not readable")) {
        GpuLog('W', "hwq: create hw queue on context %p: private data %p not readable (0x%08x) -> STATUS_NOT_IMPLEMENTED",
               Self, A->pPrivateDriverData, GetExceptionCode());
      }
      return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, STATUS_INVALID_PARAMETER);
    }
  }
  RtlZeroMemory(&Plan, sizeof(Plan));
  (VOID)RkgHwQueuePrivPlan(A->PrivateDriverDataSize, Priv.Magic, Priv.Version, Priv.Flags, Priv.Priority, Priv.RingSize,
                           (JsRingSizeValid(Priv.RingSize) != 0) ? 1u : 0u, &Plan);
  if (Plan.Action == RKG_HWQ_A_REJECT) {
    switch (Plan.Reason) {
      case RKG_HWQ_R_SHORT:
        if (RkgHwqRejectGate(&RkgHwqRejQPrivShort, "create hw queue: short private data")) {
          GpuLog('W', "hwq: create hw queue on context %p: private data %u bytes (need 0 or %u = RKG_HWQ_PRIV) -> "
                 "STATUS_NOT_IMPLEMENTED", Self, A->PrivateDriverDataSize, (ULONG)sizeof(RKG_HWQ_PRIV));
        }
        break;
      case RKG_HWQ_R_FIELDS:
        if (RkgHwqRejectGate(&RkgHwqRejQPrivFields, "create hw queue: bad private data fields")) {
          GpuLog('W', "hwq: create hw queue on context %p: private data magic %08x version %u flags %x -> "
                 "STATUS_NOT_IMPLEMENTED", Self, Priv.Magic, Priv.Version, Priv.Flags);
        }
        break;
      case RKG_HWQ_R_PRIO:
        if (RkgHwqRejectGate(&RkgHwqRejQPrivPrio, "create hw queue: bad private priority")) {
          GpuLog('W', "hwq: create hw queue on context %p: private priority %u (valid 0..15) -> "
                 "STATUS_NOT_IMPLEMENTED", Self, Priv.Priority);
        }
        break;
      case RKG_HWQ_R_RING:
        if (RkgHwqRejectGate(&RkgHwqRejQPrivRing, "create hw queue: bad private ring size")) {
          GpuLog('W', "hwq: create hw queue on context %p: private ring size %u (need 4 KiB..64 KiB power of two) -> "
                 "STATUS_NOT_IMPLEMENTED", Self, Priv.RingSize);
        }
        break;
    }
    return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, STATUS_INVALID_PARAMETER);
  }
  FencePlan = RkgHwqCreateFencePlan(Path, A->HwQueueProgressFenceGPUVirtualAddress);
  if (FencePlan == RKG_HWQ_FENCE_CREATE_MAP && (O.Device == NULL || O.Device->Magic != RKG_DEVICE_MAGIC)) {
    // 系统队列按 GPU VA 建驱动映射时需要有效的分页进程。
    if (RkgHwqRejectGate(&RkgHwqRejQFenceCpu, "create hw queue: no paging process for the fence mapping")) {
      GpuLog('W', "hwq: create hw queue on context %p: progress fence gpu va %llx needs the paging process of device %p "
             "(owner kind %u, path %u) to build the write mapping, the device is not live -> STATUS_NOT_IMPLEMENTED", Self,
             A->HwQueueProgressFenceGPUVirtualAddress, O.Device, O.Kind, Path);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, STATUS_INVALID_PARAMETER);
  }
  if (FencePlan == RKG_HWQ_FENCE_CREATE_MAP) {
    // 系统上下文只给非零 GPU VA 时按分页进程页表建内核映射；页表尚未描述栅栏页时可由完成路径补建。
    FenceVa = RkgPagingFenceMap((PRKG_PROCESS)O.Device->hKmdProcess, A->HwQueueProgressFenceGPUVirtualAddress,
                                &FenceMdl, &FencePa, &FenceWhy);
    FencePending = (FenceVa != NULL) ? 0u : 1u;
    if (FenceVa == NULL) {
      GpuLog('I', "hwq: create hw queue on context %p: progress fence gpu va %llx not mapped yet: %s; the write address is "
             "retried at submit completion", Self, A->HwQueueProgressFenceGPUVirtualAddress, FenceWhy);
    }
  }
  if (Path == RKG_HWQ_QPATH_GDI && A->HwQueueProgressFenceCPUVirtualAddress == NULL &&
      A->HwQueueProgressFenceGPUVirtualAddress != 0) {
    /* GDI 的 GPU VA 在 GDI 进程的地址空间里，拿分页进程的页表映射会写到别的进程去。不映射，
       只等每次提交给的 CPU 写地址。 */
    GpuLog('I', "hwq: create hw queue on context %p (gdi): progress fence gpu va %llx is not mapped by the driver: it belongs "
           "to the GDI process, not the paging process; each submission supplies the CPU write address", Self,
           A->HwQueueProgressFenceGPUVirtualAddress);
  }
  // 两个地址都为 0：系统建分页队列时不给栅栏。保持 FencePending = 0，提交必须另给 CPU VA，不能映射 GPU VA 0。
  if (Path == RKG_HWQ_QPATH_GROUP) {
    St = RkgGroupAddHwQueue(Eng, O.Group, (UCHAR)Plan.Priority, Plan.RingSize, &Q);
    if (!NT_SUCCESS(St)) {
      if (RkgHwqRejectGate(&RkgHwqRejQGroup, "create hw queue: group rejected")) {
        GpuLog('W', "hwq: create hw queue on context %p (group %u): rejected 0x%08x (queue count %u vs limit, or the group "
               "is gone)", Self, O.Group->Handle, St, O.Group->QueueCount);
      }
      return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, St);
    }
  }
  W = (PRKG_HWQ)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*W), RKG_POOL_TAG);
  if (W == NULL) {
    RkgPagingFenceUnmap(FenceVa, FenceMdl);   // 系统路径刚建的映射跟着失败一起放；组路径 FenceVa 恒 NULL，这是空操作
    if (Q != NULL) {
      RkgGroupRemoveHwQueue(Eng, O.Group, Q->Index);   // 队列号是本调用刚占的，没有作业
    }
    if (RkgHwqRejectGate(&RkgHwqRejQAlloc, "create hw queue: bookkeeping allocation failed")) {
      GpuLog('W', "hwq: create hw queue on context %p: %u byte bookkeeping allocation failed -> "
             "STATUS_NOT_IMPLEMENTED", Self, (ULONG)sizeof(*W));
    }
    return RkgHwqDdiReturn(RKG_HWDDI_CREATEHWQUEUE, STATUS_NO_MEMORY);
  }
  W->Magic = RKG_HWQ_MAGIC;
  W->OwnerKind = O.Kind;
  W->HwCtx = O.HwCtx;
  W->Ctx = O.Ctx;
  W->Dev = O.Dev;
  W->Device = O.Device;
  W->hRtHwQueue = A->hHwQueue;
  W->CsIndex = (Q != NULL) ? Q->Index : RKG_HWQ_NO_INDEX;
  W->QueuePath = Path;
  W->hProgressFence = A->hHwQueueProgressFence;
  W->ProgressFenceReadVa = A->HwQueueProgressFenceCPUVirtualAddress;
  W->ProgressFenceGpuVa = A->HwQueueProgressFenceGPUVirtualAddress;
  W->FenceMapVa = FenceVa;                           // 驱动建的栅栏映射（系统上下文 CPU 映射为空时）
  W->FenceMdl = (FenceVa != NULL) ? FenceMdl : NULL;
  W->FencePending = FencePending;
  W->Queue = Q;                                      // 提交路径在 DISPATCH 直接取它；系统上下文的队列为 NULL
  KeInitializeSpinLock(&W->SubLock);
  InitializeListHead(&W->Subs);
  W->Staged = 0;
  InitializeListHead(&W->Link);
  InitializeListHead(&W->SysLink);
  {
    KIRQL Irql;

    KeAcquireSpinLock(&O.Dev->DevListLock, &Irql);
    if (O.Kind == RKG_HWQ_OWNER_HWCTX) {
      InsertTailList(&O.HwCtx->HwQList, &W->Link);
    } else {
      InsertTailList(&O.Ctx->HwQList, &W->Link);
    }
    if (Path != RKG_HWQ_QPATH_GROUP) {
      InsertTailList(&O.Dev->SysHwQList, &W->SysLink);   // 无组队列：调度线程据此执行延后的提交
    }
    KeReleaseSpinLock(&O.Dev->DevListLock, Irql);
  }
  if (O.Kind == RKG_HWQ_OWNER_HWCTX) {
    InterlockedIncrement(&O.HwCtx->HwQueues);
  } else {
    InterlockedIncrement(&O.Ctx->HwQueues);
  }
  if (Path == RKG_HWQ_QPATH_GROUP && O.Kind == RKG_HWQ_OWNER_CONTEXT) {
    RkgHwqRecordInvalidateHandle(Eng, O.Ctx, O.Group);
  }
  A->hHwQueue = (HANDLE)W;
  // 页错误上报只能用系统这一次交来的句柄（见 RkgHwqRtHandleLive）：记下它与所属进程
  RkgHwqRtRegister(W->hRtHwQueue, RkgHwqOwnerProcess(O.Group));
  if (Path == RKG_HWQ_QPATH_SYSTEM) {
    if (FenceVa != NULL) {
      GpuLog('I', "ddi: create hw queue %p on context %p (system context, no group): rt %p; progress fence h %u cpu NULL gpu %llx "
             "mapped by the driver's page tables (page pa %llx) to %p (priv %u bytes); submissions run the paging command table "
             "on the CPU", W, Self, W->hRtHwQueue, W->hProgressFence, W->ProgressFenceGpuVa, FencePa, FenceVa,
             A->PrivateDriverDataSize);
    } else {
      GpuLog('I', "ddi: create hw queue %p on context %p (system context, no group): rt %p; progress fence h %u cpu %p (read-only) "
             "gpu %llx (priv %u bytes)%s%s; submissions run the paging command table on the CPU", W, Self, W->hRtHwQueue,
             W->hProgressFence, W->ProgressFenceReadVa, W->ProgressFenceGpuVa, A->PrivateDriverDataSize,
             (FencePlan == RKG_HWQ_FENCE_CREATE_SUBMIT) ? ": no driver mapping, each submission supplies the write address" : "",
             (FencePending != 0) ? ": no write address yet, the driver's mapping is retried at submit completion" : "");
    }
  } else if (Path == RKG_HWQ_QPATH_GDI) {
    GpuLog('I', "ddi: create hw queue %p on context %p (gdi context, no group): rt %p; flags 0x%x progress fence h %u cpu %p "
           "gpu %llx (priv %u bytes)%s; submissions execute at most one blt/fill record on the CPU, never the paging command "
           "table", W, Self, W->hRtHwQueue, A->Flags.Value, W->hProgressFence, W->ProgressFenceReadVa, W->ProgressFenceGpuVa,
           A->PrivateDriverDataSize,
           (FencePlan == RKG_HWQ_FENCE_CREATE_SUBMIT) ? ": no create-time fence, each submission supplies the write address" : "");
  } else {
    GpuLog('I', "ddi: create hw queue %p on context %p (group %u): rt %p cs %u prio %u ring %u; progress fence h %u "
           "cpu %p gpu %llx (priv %u bytes)", W, Self, O.Group->Handle, W->hRtHwQueue, W->CsIndex, Plan.Priority,
           Plan.RingSize, W->hProgressFence, W->ProgressFenceReadVa, W->ProgressFenceGpuVa, A->PrivateDriverDataSize);
  }
  return STATUS_SUCCESS;
}

// 放掉驱动建的栅栏映射。三条拆除路都持 SysRunLock、且在 drain 之后调（作业已按序推进栅栏，不再引用
// 它）；例外是 DestroyHwQueue 的设备已失效防御分支，不持锁直接放。
static VOID
RkgHwqFenceMapRelease (_Inout_ PRKG_HWQ W)
{
  if (W->FenceMapVa != NULL) {
    GpuLog('D', "hwq: hw queue %p: progress fence mapping %p (gpu va %llx) released", W, W->FenceMapVa,
           W->ProgressFenceGpuVa);
    RkgPagingFenceUnmap((PVOID)W->FenceMapVa, W->FenceMdl);
    W->FenceMapVa = NULL;
    W->FenceMdl = NULL;
    W->FencePending = 0;
  }
}

// 队列归属的组：硬件上下文与普通上下文各取各的。系统上下文没有组。
static RKG_GROUP *
RkgHwqOwnerGroup (PRKG_HWQ W)
{
  if (W->OwnerKind == RKG_HWQ_OWNER_HWCTX) {
    return (W->HwCtx != NULL && W->HwCtx->Magic == RKG_HWCTX_MAGIC) ? W->HwCtx->Group : NULL;
  }
  return (W->Ctx != NULL && W->Ctx->Magic == RKG_CONTEXT_MAGIC) ? W->Ctx->Group : NULL;
}

// 拆一个硬件队列（DestroyHwQueue、DestroyHwContext、上下文销毁与 DestroyDevice 的最后处理共用）。调用方已把 W 从自己的链上
// 摘下，这里返回前同步了结这条队列的全部作业，再放簿记；DestroyHwQueue 的语义按 panthor 拆组时作业以错误收尾
// [参考: ref/linux/panthor/panthor_sched.c:3789-3820]，系统的 DDI 只有单参、没有写驱动可以拒绝 [SDK: shared/d3dkmddi.h 的 DXGKDDI_DESTROYHWQUEUE]。
//  - 两种队列都先持 SysRunLock（与无组队列的执行、ResetHwEngine 读栅栏现场互斥），作废尚未交给调度线程的提交
//    （RkgHwqDrainQueue，进度栅栏按序推进）。
//  - 有组队列：再拆组里的 CS 号（RkgGroupRemoveHwQueue：停这个 CS、作业带错退役，停不下就终止所在组）。
//  - 无组队列（系统 / GDI 上下文）：再放驱动建的栅栏映射。
// 锁序 SysRunLock → HwGate 共享 → SchedLock。W 在这里释放。PASSIVE。
static VOID
RkgHwqDestroyOne (_Inout_ PRKG_HWQ W, _In_z_ PCSTR Why)
{
  PGPU_DEVICE Dev = W->Dev;
  PRKG_ENGINE Eng = (Dev != NULL) ? RkgEng(Dev) : NULL;
  RKG_GROUP  *G = RkgHwqOwnerGroup(W);
  ULONG       Cs = W->CsIndex;
  ULONG       Path = W->QueuePath;
  D3DKMT_HANDLE hFence = W->hProgressFence;

  if (Eng == NULL) {
    GpuLog('W', "hwq: hw queue %p torn down on %s: the device is gone, freeing the bookkeeping only", W, Why);
    RkgHwqFenceMapRelease(W);                        // 映射不依赖设备，放掉再放簿记，免得漏一个系统 VA 与 MDL
  } else {
    RkgLockAcquire(&Dev->SysRunLock);                // 与无组队列的执行、ResetHwEngine 的栅栏现场表互斥
    RkgHwqDrainQueue(Eng, W);                        // 待发表上的提交先作废（进度栅栏按序推进）
    if (W->Queue == NULL) {
      RkgHwqFenceMapRelease(W);                      // drain 之后放：作废的提交已按序推进栅栏，不再引用它
    } else if (G != NULL) {
      RkgGroupRemoveHwQueue(Eng, G, Cs);             // 组里的待发与未完成作业带错退役，再拆号
    }
    RkgLockRelease(&Dev->SysRunLock);
  }
  RkgHwqFailLogForgetVa((PVOID)(ULONG_PTR)W->ProgressFenceReadVa);   // 作业已全部了结，不再写这个栅栏（只用地址作键）
  RkgHwqRtForget(W->hRtHwQueue);                    // 句柄随队列交还系统：之后的页错误不再按它报（系统认不得了）
  W->Magic = 0;
  ExFreePoolWithTag(W, RKG_POOL_TAG);
  GpuLog('I', "ddi: destroy hw queue (cs %d, progress fence h %u)%s on %s", (Cs == RKG_HWQ_NO_INDEX) ? -1 : (int)Cs, hFence,
         (Path == RKG_HWQ_QPATH_GDI) ? " (gdi context)" : (Path == RKG_HWQ_QPATH_SYSTEM) ? " (system context)" : "", Why);
}

// DXGKDDI_DESTROYHWQUEUE（PASSIVE，单参）。一律返回 STATUS_SUCCESS：返回之前这条队列的作业已全部了结（RkgHwqDestroyOne），
// 系统随后回收进度栅栏，驱动不再写它。句柄不认识时没有可拆的对象，写原因后同样返回成功。
NTSTATUS APIENTRY RkgDxgkDestroyHwQueue(IN_CONST_HANDLE hHwQueue)
{
  PRKG_HWQ W = RkgHwQFromHandle(hHwQueue);
  KIRQL    Irql;

  if (W == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejQDestroy, "destroy hw queue: bad handle")) {
      GpuLog('W', "hwq: destroy hw queue: handle %p is not a live hardware queue: nothing to destroy -> STATUS_SUCCESS",
             hHwQueue);
    }
    return STATUS_SUCCESS;
  }
  if (W->Dev == NULL || W->Device == NULL || W->Device->Magic != RKG_DEVICE_MAGIC) {
    W->Dev = NULL;                                   // 防御：设备先没了还来拆队列（正常不会发生），只放簿记
  } else {
    PGPU_DEVICE Dev = W->Dev;

    RkgDiagCountHwDdi(Dev, RKG_HWDDI_DESTROYHWQUEUE);
    KeAcquireSpinLock(&Dev->DevListLock, &Irql);
    if (!IsListEmpty(&W->Link)) {
      RemoveEntryList(&W->Link);
    }
    InitializeListHead(&W->Link);
    if (!IsListEmpty(&W->SysLink)) {
      RemoveEntryList(&W->SysLink);
    }
    InitializeListHead(&W->SysLink);
    KeReleaseSpinLock(&Dev->DevListLock, Irql);
    if (W->OwnerKind == RKG_HWQ_OWNER_HWCTX) {
      if (W->HwCtx != NULL && W->HwCtx->Magic == RKG_HWCTX_MAGIC) {
        InterlockedDecrement(&W->HwCtx->HwQueues);
      }
    } else if (W->Ctx != NULL && W->Ctx->Magic == RKG_CONTEXT_MAGIC) {
      InterlockedDecrement(&W->Ctx->HwQueues);
    }
  }
  RkgHwqDestroyOne(W, "DestroyHwQueue");
  return STATUS_SUCCESS;
}

// 销毁一个上下文（普通 / 系统 / GDI）之前，把它上面还挂着的硬件队列逐个摘链、交 RkgHwqDestroyOne 拆。
// 调用方保证 C 还活着（DestroyContext 在放 C 之前调）。PASSIVE。
_Use_decl_annotations_
VOID
RkgHwqTeardownContextQueues (PRKG_CONTEXT C, PCSTR Why)
{
  PGPU_DEVICE Dev;
  ULONG       TornDown = 0;
  ULONG       SysCount = 0;
  ULONG       GdiCount = 0;

  if (C == NULL || C->Magic != RKG_CONTEXT_MAGIC || C->Dev == NULL) {
    return;
  }
  Dev = C->Dev;
  for (;;) {
    PRKG_HWQ W = NULL;
    KIRQL    Irql;

    KeAcquireSpinLock(&Dev->DevListLock, &Irql);
    if (!IsListEmpty(&C->HwQList)) {
      W = CONTAINING_RECORD(C->HwQList.Flink, RKG_HWQ, Link);
      RemoveEntryList(&W->Link);
      InitializeListHead(&W->Link);
      if (!IsListEmpty(&W->SysLink)) {
        RemoveEntryList(&W->SysLink);
        InitializeListHead(&W->SysLink);
      }
    }
    KeReleaseSpinLock(&Dev->DevListLock, Irql);
    if (W == NULL) {
      break;
    }
    TornDown++;
    if (W->QueuePath == RKG_HWQ_QPATH_GDI) {
      GdiCount++;
    } else if (W->OwnerKind == RKG_HWQ_OWNER_CONTEXT && W->Queue == NULL) {
      SysCount++;
    }
    InterlockedDecrement(&C->HwQueues);
    RkgHwqDestroyOne(W, Why);
  }
  GpuLog('I', "hwq: context %p: %lu hw queue(s) torn down %s", C, TornDown, Why);
  if (SysCount + GdiCount != 0) {
    GpuLog('I', "hwq: context %p: %lu system queue(s) and %lu gdi queue(s) torn down %s", C, SysCount, GdiCount, Why);
  }
}

// 记下这条队列上最近一笔被拒的提交（进度值与栅栏写地址成对，在 SubLock 下写），ResetHwEngine 判定停滞队列时读它。
// 地址为空或不 8 字节对齐时记 NULL：那一笔的栅栏无从读起，判定按"不可读"处理。≤ DISPATCH。
static VOID
RkgHwqNoteRefused (PRKG_HWQ W, const DXGKARG_SUBMITCOMMANDTOHWQUEUE *A)
{
  PVOID CpuVa = A->HwQueueProgressFenceCpuVa;
  KIRQL Irql;

  if (CpuVa != NULL && ((ULONG_PTR)CpuVa & 7u) != 0u) {
    CpuVa = NULL;
  }
  KeAcquireSpinLock(&W->SubLock, &Irql);
  W->RefusedValue = A->HwQueueProgressFenceId;
  W->RefusedFenceCpuVa = CpuVa;
  KeReleaseSpinLock(&W->SubLock, Irql);
  InterlockedIncrement(&W->RefusedCount);
}

// DXGKDDI_SUBMITCOMMANDTOHWQUEUE（IRQL 不高于 DISPATCH）。硬件队列的提交只做三件事：核句柄、计数、交 hwq_exec.c 建作业并挂进
// 该队列的待发表。全程只用自旋锁与原子操作，不等待、不拿 KMUTEX / ERESOURCE、不分配分页内存（作业用 NonPaged 池）。
// 失败一律返回 STATUS_INVALID_PARAMETER（RkgHwqSubmitReturn）：系统把提交所在的设备标成出错并替这笔提交写进度栅栏；
// 返回 STATUS_NOT_IMPLEMENTED 时系统把这笔提交当成已交给 GPU，进度栅栏永远不到。
NTSTATUS APIENTRY RkgDxgkSubmitCommandToHwQueue(IN_CONST_HANDLE hAdapter,
                                                IN_CONST_PDXGKARG_SUBMITCOMMANDTOHWQUEUE pSubmitCommandToHwQueue)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  PRKG_HWQ    W;
  NTSTATUS    St;
  NTSTATUS    OutSt;

  if (Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejSubAdapter, "submit to hw queue: null adapter")) {
      GpuLog('W', "hwq: submit to hw queue: hAdapter is NULL, arg %p -> STATUS_INVALID_PARAMETER", pSubmitCommandToHwQueue);
    }
    return RkgHwqSubmitReturn(STATUS_INVALID_PARAMETER);
  }
  if (pSubmitCommandToHwQueue == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejSubArg, "submit to hw queue: null argument")) {
      GpuLog('W', "hwq: submit to hw queue on adapter %p: pSubmitCommandToHwQueue is NULL -> STATUS_INVALID_PARAMETER", Dev);
    }
    return RkgHwqSubmitReturn(STATUS_INVALID_PARAMETER);
  }
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_SUBMITCOMMANDTOHWQUEUE);
  RkgErNothingStreakReset();                       // 系统有新提交：连续"无事可做"的计数重来（规则见 engreset.h）
  W = RkgHwQFromHandle(pSubmitCommandToHwQueue->hHwQueue);
  if (W == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejSubQueue, "submit to hw queue: bad hw queue handle")) {
      GpuLog('W', "hwq: submit to hw queue: hHwQueue %p is not a live hardware queue (magic %08x), adapter %p -> "
             "STATUS_INVALID_PARAMETER", pSubmitCommandToHwQueue->hHwQueue, (W != NULL) ? W->Magic : 0u, Dev);
    }
    return RkgHwqSubmitReturn(STATUS_INVALID_PARAMETER);
  }
  if (W->Dev != Dev) {
    if (RkgHwqRejectGate(&RkgHwqRejSubWrongDev, "submit to hw queue: queue belongs to another adapter")) {
      GpuLog('W', "hwq: submit to hw queue: hHwQueue %p belongs to adapter %p, not %p -> STATUS_INVALID_PARAMETER",
             pSubmitCommandToHwQueue->hHwQueue, W->Dev, Dev);
    }
    return RkgHwqSubmitReturn(STATUS_INVALID_PARAMETER);
  }
  if (W->OwnerKind == RKG_HWQ_OWNER_HWCTX && W->HwCtx == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejSubNoCtx, "submit to hw queue: queue has no context")) {
      GpuLog('W', "hwq: submit to hw queue: hHwQueue %p has no hardware context, adapter %p -> STATUS_INVALID_PARAMETER",
             pSubmitCommandToHwQueue->hHwQueue, Dev);
    }
    return RkgHwqSubmitReturn(STATUS_INVALID_PARAMETER);
  }
  if (W->OwnerKind == RKG_HWQ_OWNER_CONTEXT && W->Ctx == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejSubNoCtx, "submit to hw queue: queue has no context")) {
      GpuLog('W', "hwq: submit to hw queue: hHwQueue %p has no driver context, adapter %p -> STATUS_INVALID_PARAMETER",
             pSubmitCommandToHwQueue->hHwQueue, Dev);
    }
    return RkgHwqSubmitReturn(STATUS_INVALID_PARAMETER);
  }
  if (W->Queue == NULL && RkgHwqOwnerGroup(W) != NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejSubNoQueue, "submit to hw queue: queue has no CS queue")) {
      GpuLog('W', "hwq: submit to hw queue: hHwQueue %p has a group but no CS queue, adapter %p -> STATUS_INVALID_PARAMETER",
             pSubmitCommandToHwQueue->hHwQueue, Dev);
    }
    return RkgHwqSubmitReturn(STATUS_INVALID_PARAMETER);
  }
  St = RkgHwqSubmitToQueue(Dev, W, pSubmitCommandToHwQueue);
  OutSt = RkgHwqSubmitReturn(St);
  if (OutSt == STATUS_SUCCESS && Dev->Eng != NULL) {
    // 运行时电源：与内核态提交同一规则。作业已进待发表（Staged 已加），空闲计时器取消；F1 期间受理的作业只入队、
    // 不推入（调度线程在引擎挂起时不拉待发表），置"要打开"，上电后由调度线程拉下推入。只用自旋锁，不高于 DISPATCH
    // 无组队列（系统 / GDI 上下文，QueuePath 为 SYSTEM 或 GDI）的提交由 CPU 执行、不上 GPU：不取消计时器、不唤醒，断电
    // 期间由调度线程仍然执行（hwq.h 的 RkgHwqSysRunPlan）。只有组队列的作业要 GPU
    if (W->QueuePath == RKG_HWQ_QPATH_GROUP) {
      RkgGpuRtpmIdleCancel(Dev);
      if (InterlockedCompareExchange(&RkgEng(Dev)->RtpmOff, 0, 0) != 0) {
        RkgGpuRtpmSubmitInF1(Dev, "hardware queue submit");
      }
    }
  }
  if (OutSt != St && RkgHwqRejectGate(&RkgHwqRejSubStatus, "submit to hw queue: internal failure mapped")) {
    GpuLog('W', "hwq: submit to hw queue %p on adapter %p: internal status 0x%08x -> STATUS_INVALID_PARAMETER", W, Dev, St);
  }
  if (OutSt != STATUS_SUCCESS) {
    // 系统对失败的处理写在 hwq.h 的 RkgHwqSubmitReturn：设备标成出错、已交出的提交由系统写进度栅栏。第一次写全，之后计数。
    LONG Nth = InterlockedIncrement(&RkgHwqSubRefused);

    RkgHwqNoteRefused(W, pSubmitCommandToHwQueue);
    if (Nth == 1) {
      GpuLog('W', "hwq: submit to hw queue %p: progress fence %llu (cpu %p) refused with 0x%08x; the OS marks the submitting "
             "device as errored and completes its handed-over submissions, so this fence does not wait for an engine reset "
             "(refusal #%ld; later refusals are only counted, per queue on the ResetHwEngine table)", W,
             pSubmitCommandToHwQueue->HwQueueProgressFenceId,
             pSubmitCommandToHwQueue->HwQueueProgressFenceCpuVa, OutSt, Nth);
    } else if ((Nth % 64) == 0) {
      GpuLog('D', "hwq: same refusal of hw queue submissions, total %ld", Nth);
    }
  }
  return OutSt;
}

// 一个硬件队列作业退完（完成、出错或作废）时推进度栅栏。只按序前进：比内存里的当前值大才写，重复或乱序的旧值
// 不写（纯函数 RkgHwqProgressAdvance）；64 位值经下面的 RkgHwqFenceRaise 以比较交换原子写（8 字节对齐在提交时核过）。
// 持 SchedLock 调（退役按队列顺序）。只访问系统给的栅栏内存，不访问 RKG_HWQ（见 hwq.h 的说明）。
// 写完之后报 DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED。系统按这个中断醒来读进度栅栏；不报的话值写了
// 也看不见，系统会一直等到 TDR。上报走 RkgNotifyInterrupt 的同步例程（与 ISR 互斥后 NotifyInterrupt + QueueDpc），
// 不直接调 NotifyInterrupt。只带节点与引擎序号，一次上报覆盖已经推进到的值。
// 值不需要写（重复、乱序完成，或别处已经推进过）时仍然要报——系统要知道"这一次提交完成了"，
// 值与通知是两件事。系统的分页管线串行：漏掉一次完成通知，下一笔分页包就不送来，整卡复位的两个 DDI 之间就卡住。
static LONG RkgHwqProgressWrites;    // 写进进度栅栏的次数（日志限频）
static LONG RkgHwqProgressSkips;     // 乱序或重复、没有写值的次数（值没写，完成通知照样送）
static LONG RkgHwqMonitoredReports;  // MONITORED_FENCE_SIGNALED 报出的次数（"ddi counts" 之外进日志）

// 报一次 MONITORED_FENCE_SIGNALED（引擎 0）[SDK: shared/d3dkmddi.h]。Value 是这一次写的进度值：载荷不带它，
// 只交给复位窗口的门控写日志与补报（RkgNotifyInterruptValue）。返回 TRUE = 送出去了；被复位窗口压住时返回 FALSE。
static BOOLEAN
RkgHwqSignalReport (PGPU_DEVICE Dev, ULONG Node, ULONG64 Value)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;

  if (Dev == NULL) {
    return FALSE;                                    // 不会发生（调用方先核过设备）
  }
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED;
  D.MonitoredFenceSignaled.NodeOrdinal = Node;
  D.MonitoredFenceSignaled.EngineOrdinal = 0;
  if (!RkgNotifyInterruptValue(Dev, &D, Value)) {
    return FALSE;                                    // 已写 'E' 与原因，或被复位窗口压住（门控已写原因）
  }
  InterlockedIncrement(&RkgHwqMonitoredReports);
  return TRUE;
}

// RkgHwqFenceRaiseWith 的两个回调：Ctx 是系统给的栅栏内存（8 字节对齐在提交时核过）。
static uint64_t
RkgHwqFenceRead (void *Ctx)
{
  return (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)Ctx, 0, 0);
}

// 读系统栅栏内存的当前值（复位窗口的丢弃判定 RkgHwqSysStalePlan 用，见 hwq_exec.c）。与写入共用同一比较交换原语。
_Use_decl_annotations_
ULONG64
RkgHwqFencePeek (PVOID CpuVa)
{
  if (CpuVa == NULL) {
    return 0;
  }
  return RkgHwqFenceRead(CpuVa);
}

static uint64_t
RkgHwqFenceCas (void *Ctx, uint64_t Write, uint64_t Expect)
{
  return (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)Ctx, (LONG64)Write, (LONG64)Expect);
}

// 驱动写系统栅栏内存的唯一写法（进度栅栏与写栅栏记录共用）：比较交换、只增不减。系统也写这块内存（提交被拒或
// 上下文被作废后 VidSchiSimulateProgressFenceCompletion 替已交出的提交写栅栏，docs/kmd/hw-scheduling/hwq-submit/design.md）。
// 循环在 hwq_calc.c 的 RkgHwqFenceRaiseWith（主机单测模拟并发写入）。返回 TRUE = 写了；*Before 带回最后一次读到的值。
static BOOLEAN
RkgHwqFenceRaise (PVOID CpuVa, ULONG64 Value, ULONG64 *Before)
{
  uint64_t Seen = 0;
  BOOLEAN  Wrote = (RkgHwqFenceRaiseWith(CpuVa, RkgHwqFenceRead, RkgHwqFenceCas, Value, &Seen) != 0u) ? TRUE : FALSE;

  *Before = Seen;
  return Wrote;
}

// 作业失败之后写进度栅栏的日志限次（判定是纯函数 RkgHwqFailLogNote，规则见 hwq_calc.h）。组被终止之后它的作业与
// 到达的提交都带错退役、照序推进栅栏：开发板实测一个硬件队列 60 秒里写了 4019 行 "after the job failed"。每个栅栏
// 地址只写第一条全行，之后只计数。表与轮转位置由静态零值的 EX_SPIN_LOCK 保护，锁内只查表，日志在放锁之后写。
// 调用方在 PASSIVE～DISPATCH（调度线程、无组队列的执行、拆队列）。
static RKG_HWQ_FAILLOG_SLOT RkgHwqFailLogTab[RKG_HWQ_FAILLOG_SLOTS];
static uint32_t             RkgHwqFailLogNext;
static EX_SPIN_LOCK         RkgHwqFailLogLock;

static VOID
RkgHwqFailWriteLog (PVOID CpuVa, ULONG64 Write, ULONG64 Current, NTSTATUS Error, BOOLEAN Reported, LONG Signal)
{
  KIRQL    Irql;
  uint32_t Note;
  uint32_t Nth = 0;

  Irql = ExAcquireSpinLockExclusive(&RkgHwqFailLogLock);
  Note = RkgHwqFailLogNote(RkgHwqFailLogTab, RKG_HWQ_FAILLOG_SLOTS, &RkgHwqFailLogNext, (uint64_t)(ULONG_PTR)CpuVa, &Nth);
  ExReleaseSpinLockExclusive(&RkgHwqFailLogLock, Irql);
  if (Note == RKG_HWQ_FAILLOG_FIRST) {
    GpuLog('W', "hwq: progress fence at %p: %llu written (was %llu) after the job failed (0x%08x); MONITORED_FENCE_SIGNALED "
           "%s (signal #%ld, report #%ld); later writes to this fence after failed jobs are only counted", CpuVa, Write,
           Current, Error, Reported ? "reported" : "NOT reported", Signal,
           (LONG)InterlockedCompareExchange(&RkgHwqMonitoredReports, 0, 0));
  } else if (Note == RKG_HWQ_FAILLOG_SUMMARY) {
    GpuLog('D', "hwq: progress fence at %p: %u writes for failed jobs so far, latest %llu (was %llu), MONITORED_FENCE_SIGNALED "
           "%s", CpuVa, Nth, Write, Current, Reported ? "reported" : "NOT reported");
  }
}

// 拆队列时清掉它的进度栅栏在限次表里的格，写出总数（只有第一条的不写）。地址随后可能分给别的队列。
_Use_decl_annotations_
static VOID
RkgHwqFailLogForgetVa (PVOID CpuVa)
{
  KIRQL    Irql;
  uint32_t N;

  if (CpuVa == NULL) {
    return;
  }
  Irql = ExAcquireSpinLockExclusive(&RkgHwqFailLogLock);
  N = RkgHwqFailLogForget(RkgHwqFailLogTab, RKG_HWQ_FAILLOG_SLOTS, (uint64_t)(ULONG_PTR)CpuVa);
  ExReleaseSpinLockExclusive(&RkgHwqFailLogLock, Irql);
  if (N > 1u) {
    GpuLog('I', "hwq: progress fence at %p: %u writes for failed jobs in total until the hw queue was destroyed", CpuVa, N);
  }
}

_Use_decl_annotations_
BOOLEAN
RkgHwqProgressSignal (PGPU_DEVICE Dev, PVOID CpuVa, ULONG64 Value, NTSTATUS Error)
{
  ULONG64  Current;
  ULONG64  Write = Value;
  LONG     Nth;
  BOOLEAN  Reported = FALSE;

  if (CpuVa == NULL) {
    return FALSE;                                    // 没有写地址：栅栏不写、不报，返回 FALSE 让调用方知道没报
  }
  if (!RkgHwqFenceRaise(CpuVa, Value, &Current)) {
    // 值已经到位：不写，但这一次提交的完成照样报。系统等的是这个通知，不是值的差。
    // 两档分开写：全 1 是系统作废硬件上下文时写的哨兵（这块内存也可能已被回收复用），此后再也写不进；其余是内存里的
    // 值已经更大（系统替这一笔写过，或者重复的完成）。都不写"乱序"，因为驱动只写系统给过的值、只增不减。
    uint32_t State = RkgHwqFenceState(Current, Value);

    Reported = RkgHwqSignalReport(Dev, 0u, Value);
    Nth = InterlockedIncrement(&RkgHwqProgressSkips);
    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog(Nth <= 8 ? 'W' : 'D', "hwq: progress fence at %p: value %llu not written, the fence is already %llu (%s); "
             "MONITORED_FENCE_SIGNALED %s (skip #%ld, report #%ld)", CpuVa, Value, Current,
             (State == RKG_HWQ_FENCE_SATURATED) ? "the all-ones sentinel the OS writes when it invalidates the hw context, "
             "or the memory has been reused: this fence is never written again"
             : "ahead of this value: the OS wrote it for this submission, or the completion repeated",
             Reported ? "reported" : "NOT reported", Nth, (LONG)InterlockedCompareExchange(&RkgHwqMonitoredReports, 0, 0));
    }
    return Reported;
  }
  Reported = RkgHwqSignalReport(Dev, 0u, Value);     // 先写值、后报中断：系统醒来看得到新值
  Nth = InterlockedIncrement(&RkgHwqProgressWrites);
  if (Error != STATUS_SUCCESS) {
    RkgHwqFailWriteLog(CpuVa, Write, Current, Error, Reported, Nth);
  } else if (Nth <= 32) {
    GpuLog('I', "hwq: progress fence at %p: %llu written (was %llu); MONITORED_FENCE_SIGNALED %s (signal #%ld, report #%ld)",
           CpuVa, Write, Current, Reported ? "reported" : "NOT reported", Nth,
           (LONG)InterlockedCompareExchange(&RkgHwqMonitoredReports, 0, 0));
  }
  return Reported;
}

// ---- 要作废硬件上下文的组：暂扣进度栅栏（做法见 hwq_calc.h；判定是 hwq_calc.c 的纯函数） ----------------------------
// 暂扣表是模块级的一张表（驱动只管一块 GPU），只在 SchedLock 下读写：记格在 RkgJobRetire（持 SchedLock），结算在
// RkgDxgkResetHwEngine 里取 SchedLock 做，拆队列时的补写在 RkgGroupRemoveHwQueue（持 SchedLock）。复位核心与杀组
// 记的格到下一次 ResetHwEngine 结算；那一次取受害表之后才被杀的组的格留到再下一次（RKG_HWQ_HOLD_KEEP）。
// 例外：StartDevice 时引擎还没建、没有调度线程，RkgHwqHoldAbandonAll 不取锁。
static RKG_HWQ_HOLD_SLOT RkgHwqHoldTab[RKG_HWQ_HOLD_SLOTS];
static LONG              RkgHwqHoldSkips[RKG_HWQ_HOLD_R_QUEUE_GONE + 1u];   // 不暂扣、按原样写的次数，按原因

// 不暂扣时的原因行：同一原因第一次写全，之后每 64 次一行计数（RkgHwqRejectAction）。
static VOID
RkgHwqHoldSkipLog (uint32_t Src, uint32_t Reason, ULONG Group, ULONG Cs, ULONG64 Value)
{
  LONG     Nth = InterlockedIncrement(&RkgHwqHoldSkips[(Reason <= RKG_HWQ_HOLD_R_QUEUE_GONE) ? Reason : 0u]);
  uint32_t Action = RkgHwqRejectAction((uint32_t)Nth);

  if (Action == RKG_HWQ_REJECT_FIRST) {
    GpuLog('W', "hwq: %s: group %u cs %u progress fence value %llu not held, written as the job fails: %s "
           "(first time for this reason; later ones are only counted)", RkgHwqHoldSrcName(Src), Group, Cs, Value,
           RkgHwqHoldReasonName(Reason));
  } else if (Action == RKG_HWQ_REJECT_PERIODIC) {
    GpuLog('D', "hwq: %s: progress fences not held for the same reason, %ld times: %s", RkgHwqHoldSrcName(Src), Nth,
           RkgHwqHoldReasonName(Reason));
  }
}

_Use_decl_annotations_
UCHAR
RkgHwqHoldArmGroup (RKG_GROUP *G, BOOLEAN Listed, UCHAR Src)
{
  uint32_t Reason = RKG_HWQ_HOLD_R_OK;
  uint32_t Note;
  LONG     Nth;

  if (RkgHwqHoldArmPlan(Listed ? 1u : 0u, (G->hHwContext != NULL) ? 1u : 0u, &Reason) == RKG_HWQ_HOLD_ARM) {
    return Src;
  }
  // 这个组不会被作废（超出受害表容量、没有上下文句柄）：作业退役时按原样写，写一行原因
  Nth = InterlockedIncrement(&RkgHwqHoldSkips[(Reason <= RKG_HWQ_HOLD_R_QUEUE_GONE) ? Reason : 0u]);
  Note = RkgHwqRejectAction((uint32_t)Nth);
  if (Note == RKG_HWQ_REJECT_FIRST) {
    GpuLog('W', "hwq: %s: group %u (hw context %p): progress fences not held: %s (first time for this reason; later ones "
           "are only counted)", RkgHwqHoldSrcName(Src), G->Handle, G->hHwContext, RkgHwqHoldReasonName(Reason));
  } else if (Note == RKG_HWQ_REJECT_PERIODIC) {
    GpuLog('D', "hwq: %s: groups not held for the same reason, %ld times: %s", RkgHwqHoldSrcName(Src), Nth,
           RkgHwqHoldReasonName(Reason));
  }
  return (UCHAR)RKG_HWQ_HOLD_SRC_NONE;
}

_Use_decl_annotations_
BOOLEAN
RkgHwqHoldJob (RKG_GROUP *G, RKG_QUEUE *Q, PVOID CpuVa, ULONG64 Value, NTSTATUS Error)
{
  uint32_t Reason = RKG_HWQ_HOLD_R_OK;
  uint32_t Action;
  ULONG    Cs = (Q != NULL) ? Q->Index : 0u;

  if (G == NULL || G->HwqHoldArm == RKG_HWQ_HOLD_SRC_NONE || Q == NULL) {
    return FALSE;                                    // 正常退役：不查表、不写日志
  }
  Action = RkgHwqHoldRetire(RkgHwqHoldTab, RKG_HWQ_HOLD_SLOTS, 1u, (Error != STATUS_SUCCESS) ? 1u : 0u, Q->Dead ? 1u : 0u,
                            G->Handle, Cs, (uint64_t)(ULONG_PTR)Q, Value, (uint64_t)(ULONG_PTR)CpuVa,
                            RkgHwqFencePeek(CpuVa), (uint32_t)Error, &Reason);
  if (Action == RKG_HWQ_HOLD_KEPT) {
    // 每条队列第一笔写一行；同一条队列之后的作业只并进这一格（作业数与最大值在结算行写出）
    GpuLog('W', "hwq: %s: group %u cs %u progress fence at %p: value %llu held, not written (fence memory %llu, job failed "
           "0x%08x): discarded if the hw context is invalidated, written back otherwise (before the reset window opens, or "
           "when the hw queue is destroyed first)", RkgHwqHoldSrcName(G->HwqHoldArm), G->Handle, Cs, CpuVa, Value,
           RkgHwqFencePeek(CpuVa), (ULONG)Error);
    return TRUE;
  }
  if (Action == RKG_HWQ_HOLD_MORE) {
    return TRUE;
  }
  RkgHwqHoldSkipLog(G->HwqHoldArm, Reason, G->Handle, Cs, Value);
  return FALSE;
}

_Use_decl_annotations_
VOID
RkgHwqHoldReleaseQueueLocked (PGPU_DEVICE Dev, RKG_GROUP *G, RKG_QUEUE *Q)
{
  RKG_HWQ_HOLD_SLOT S;
  ULONG64           Now;
  RkgHwGateAssertHeld(G->Eng);
  RkgLockAssertHeld(&G->Eng->SchedLock);

  while (RkgHwqHoldTakeQueue(RkgHwqHoldTab, RKG_HWQ_HOLD_SLOTS, G->Handle, Q->Index, (uint64_t)(ULONG_PTR)Q, &S) != 0u) {
    // 队列号刚置废弃，系统还没拿回栅栏（DestroyHwQueue 没返回），记下的写地址仍可写
    Now = RkgHwqFencePeek((PVOID)(ULONG_PTR)S.Va);
    (VOID)RkgHwqProgressSignal(Dev, (PVOID)(ULONG_PTR)S.Va, S.Value, (NTSTATUS)S.Error);
    GpuLog('W', "hwq: hw queue destroy: group %u cs %u progress fence at %p: held value %llu (%u job(s), fence memory %llu "
           "when held, %llu before settling) %s: %s", S.Group, S.Cs, (PVOID)(ULONG_PTR)S.Va, S.Value, S.Jobs, S.First, Now,
           RkgHwqHoldSettleName(RKG_HWQ_HOLD_WRITE_BACK), RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_QUEUE_DESTROY));
  }
}

_Use_decl_annotations_
VOID
RkgHwqHoldAbandonAll (PRKG_ENGINE Eng, PCSTR Why)
{
  RKG_HWQ_HOLD_SLOT S;

  if (Eng != NULL) {
    RkgLockAcquire(&Eng->SchedLock);
  }
  // 不读栅栏内存：队列可能已拆、地址已被系统回收
  while (RkgHwqHoldTake(RkgHwqHoldTab, RKG_HWQ_HOLD_SLOTS, 0u, &S) != 0u) {
    GpuLog('W', "hwq: %s: group %u cs %u progress fence at %p: held value %llu (%u job(s), fence memory %llu when held) "
           "%s: %s", Why, S.Group, S.Cs, (PVOID)(ULONG_PTR)S.Va, S.Value, S.Jobs, S.First,
           RkgHwqHoldSettleName(RKG_HWQ_HOLD_DROP), RkgHwqHoldReasonName(RKG_HWQ_HOLD_R_ADAPTER_RESET));
  }
  if (Eng != NULL) {
    RkgLockRelease(&Eng->SchedLock);
  }
}

// ---- 页错误与超时的上报 -------------------------------------------------------------------------------------
// 两条都走 RkgNotifyInterrupt（同步例程 → NotifyInterrupt → QueueDpc），不在 DPC 或任意线程里直接调 NotifyInterrupt。
// 调用点在调度线程、不持 SchedLock（submit.c 的 RkgSchedReportFaults 与主循环），IRQL 为 PASSIVE。
static LONG RkgHwqHwqFaults;        // HWQUEUE_PAGE_FAULTED 报出的次数（用户态日志之外给验收数数）
static LONG RkgHwqFaultFallbacks;   // 没找到肇事作业、改载硬件上下文的次数（页错误行带出，不另输出日志）
static LONG RkgHwqFaultsUnreported; // 连硬件上下文都没有、没有报给系统的次数
static LONG RkgHwqEngineTimeouts;   // GPU_ENGINE_TIMEOUT 报出的次数

// 硬件队列所在 VM 的页错误。载荷按 SDK 的 HwQueuePageFaulted：FaultedFenceId 是进度栅栏号（64 位），
// FaultedHwQueue 是运行时队列句柄；两者缺一时置 FENCE_INVALID 并载组的硬件上下文（HW_CONTEXT_VALID）
// [SDK: shared/d3dkmddi.h 的 DXGKARGCB_NOTIFY_INTERRUPT_DATA]。系统在硬件调度下没有可归属的对象就判 0x119 子类型 0xD，所以连硬件上下文都没有时
// 只记日志、不报（Plan->Report 为 0）。
// 页错误已经杀掉组；这里只把现场交给系统，不置 ADAPTER_RESET_REQUIRED / ENGINE_RESET_REQUIRED（与软件调度的页
// 错误上报同一口径）。
_Use_decl_annotations_
VOID
RkgHwqReportPageFaulted (PGPU_DEVICE Dev, const RKG_HWQ_FAULT_PLAN *Plan, ULONG64 Addr, ULONG Flags, ULONG Level,
                         HANDLE hProcess)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;
  LONG                            Nth;

  if (Dev == NULL || Plan == NULL) {
    return;
  }
  if (Plan->Report == 0) {
    Nth = InterlockedIncrement(&RkgHwqFaultsUnreported);
    GpuLog('W', "hwq: HWQUEUE_PAGE_FAULTED va %llx not reported: neither the faulting job (progress fence, runtime hw "
           "queue) nor the group's hardware context is known, and the system bugchecks 0x119 subtype 0xD without one "
           "(hw queue fault, unreported #%ld, fallback #%ld); flags 0x%x level %lu, process %p", Addr, Nth,
           (LONG)InterlockedCompareExchange(&RkgHwqFaultFallbacks, 0, 0), Flags, Level, hProcess);
    return;
  }
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED;
  D.HwQueuePageFaulted.FaultedFenceId = Plan->Progress;
  D.HwQueuePageFaulted.FaultedVirtualAddress = Addr;
  D.HwQueuePageFaulted.FaultedPrimitiveAPISequenceNumber = ~0ull;   // DXGK_PRIMITIVE_API_SEQUENCE_NUMBER_UNKNOWN
  if (Plan->HwContextValid != 0) {                                  // 联合体：与 Queue / Process 共一槽
    D.HwQueuePageFaulted.FaultedHwContext = (HANDLE)(ULONG_PTR)Plan->HwContext;
    Flags |= (ULONG)DXGK_PAGE_FAULT_HW_CONTEXT_VALID;
    (VOID)InterlockedIncrement(&RkgHwqFaultFallbacks);
  } else {
    D.HwQueuePageFaulted.FaultedHwQueue = (HANDLE)(ULONG_PTR)Plan->RtHandle;
  }
  if (Plan->FenceInvalid != 0) {
    Flags |= (ULONG)DXGK_PAGE_FAULT_FENCE_INVALID;
  }
  D.HwQueuePageFaulted.NodeOrdinal = 0;
  D.HwQueuePageFaulted.EngineOrdinal = 0;
  D.HwQueuePageFaulted.FaultedPipelineStage = DXGK_RENDER_PIPELINE_STAGE_UNKNOWN;
  D.HwQueuePageFaulted.FaultedBindTableEntry = ~0u;                 // DXGK_BIND_TABLE_ENTRY_UNKNOWN
  D.HwQueuePageFaulted.PageFaultFlags = (DXGK_PAGE_FAULT_FLAGS)Flags;
  D.HwQueuePageFaulted.PageTableLevel = Level;
  D.HwQueuePageFaulted.FaultErrorCode.IsDeviceSpecificCode = 0;
  D.HwQueuePageFaulted.FaultErrorCode.GeneralErrorCode = DXGK_GENERAL_ERROR_PAGE_FAULT;
  Nth = InterlockedIncrement(&RkgHwqHwqFaults);
  GpuLog('W', "hwq: HWQUEUE_PAGE_FAULTED va %llx: progress fence %llu, rt hw queue %p, hw context %p, flags 0x%x level "
         "%lu, process %p (hw queue fault #%ld, fallback #%ld%s%s)", Addr, Plan->Progress,
         (Plan->HwContextValid != 0) ? NULL : (PVOID)(ULONG_PTR)Plan->RtHandle,
         (Plan->HwContextValid != 0) ? (PVOID)(ULONG_PTR)Plan->HwContext : NULL, Flags, Level, hProcess, Nth,
         (LONG)InterlockedCompareExchange(&RkgHwqFaultFallbacks, 0, 0),
         (Plan->FenceInvalid != 0) ? ", fence unknown" : "",
         (Plan->HwContextValid != 0) ? ", reported against the hardware context" : "");
  (VOID)RkgNotifyInterrupt(Dev, &D);
}

// 看门狗判超时：报 DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT（节点 0、引擎 0，单节点单引擎），系统据此走单引擎复位。
// 只在 RkgHwqTimeoutPlan 返回 1 时调（已声明硬件调度、本次由没判死变成已判死、原因是固件 ping 超时）。
_Use_decl_annotations_
BOOLEAN
RkgHwqReportEngineTimeout (PGPU_DEVICE Dev, PCSTR Why)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;
  LONG                            Nth;

  if (Dev == NULL) {
    return FALSE;
  }
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT;
  D.GpuEngineTimeout.NodeOrdinal = 0;
  D.GpuEngineTimeout.EngineOrdinal = 0;
  Nth = InterlockedIncrement(&RkgHwqEngineTimeouts);
  GpuLog('E', "hwq: GPU_ENGINE_TIMEOUT (node 0 engine 0): %s (engine timeout #%ld)", Why, Nth);
  // 上报之前置"等系统复位"：系统随后的 ResetHwEngine 与 ResumeHwEngine 要引擎 READY，期间整个 GPU 不得运行时断电
  RkgGpuRtpmHwResetAwait(Dev);
  return RkgNotifyInterrupt(Dev, &D);
}

// ---- 引擎复位窗口里的上报门控（判定是 hwq_calc.c 的纯函数，规则见 hwq_calc.h） -----------------------------------------
// 系统对节点调 ResetHwEngine 成功返回之后，dxgmms2 在锁内把该节点的复位状态置 2，直到调 ResumeHwEngine 之前才写回 0；
// 状态为 2 时收到该节点的完成类中断就以 0x119 子类型 0x10 终止系统（dxgmms2.sys 10.0.26100.9444 的
// VidSchiResetHwEngine 与 VidSchDdiNotifyInterruptWorker 反汇编）。WDK 的约定相同：ResetHwEngine 之后引擎不算恢复，
// 系统重新允许该引擎的中断之后才调 ResumeHwEngine [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/
// nc-d3dkmddi-dxgkddi_resumehwengine.md:64]。
// 所有上报都经 report.c 的 RkgNotifyInterruptValue → 同步例程 → RkgHwqWinGateSync，门控只有这一处。
// 同步：窗口表只在 DxgkCbSynchronizeExecution 的同步例程里读写（DIRQL，持本适配器的中断锁，与 ISR、与其它同步例程
// 互斥）——门控在上报的同步例程里读，置位（ResetHwEngine 成功返回前）与清除（ResumeHwEngine 进入时）各走一次同步例程。
// ISR 与 DPC 不读窗口表：本驱动的 ISR 不直接调 DxgkCbNotifyInterrupt，DPC 只调 DxgkCbNotifyDpc。
// 驱动只管一块 GPU，窗口表按模块存一份（同本文件拒绝计数的口径）。
C_ASSERT(RKG_HWQ_WIN_NODES == RKG_REPORT_NODES);
C_ASSERT(RKG_HWQ_INT_DMA_COMPLETED == (ULONG)DXGK_INTERRUPT_DMA_COMPLETED);
C_ASSERT(RKG_HWQ_INT_DMA_PREEMPTED == (ULONG)DXGK_INTERRUPT_DMA_PREEMPTED);
C_ASSERT(RKG_HWQ_INT_DMA_PAGE_FAULTED == (ULONG)DXGK_INTERRUPT_DMA_PAGE_FAULTED);
C_ASSERT(RKG_HWQ_INT_MONITORED_FENCE_SIGNALED == (ULONG)DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED);
C_ASSERT(RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED == (ULONG)DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED);
C_ASSERT(RKG_HWQ_INT_SCHEDULING_LOG_INTERRUPT == (ULONG)DXGK_INTERRUPT_SCHEDULING_LOG_INTERRUPT);
C_ASSERT(RKG_HWQ_INT_GPU_ENGINE_TIMEOUT == (ULONG)DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT);
C_ASSERT(RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED == (ULONG)DXGK_INTERRUPT_SUSPEND_CONTEXT_COMPLETED);
// NATIVE_FENCE_SIGNALED 只在 WDDM 3.1 起的头里有 [SDK: shared/d3dkmddi.h 的 DXGK_INTERRUPT_TYPE]；更低的 DDI 级别没有这个名字，
// 驱动也不报它，只有纯判定里按取值 19 认。
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_1)
C_ASSERT(RKG_HWQ_INT_NATIVE_FENCE_SIGNALED == (ULONG)DXGK_INTERRUPT_NATIVE_FENCE_SIGNALED);
#endif

static RKG_HWQ_WIN RkgHwqWin[RKG_HWQ_WIN_NODES];      // 每节点一份；只在同步例程里读写
static LONG        RkgHwqWinSeen[RKG_HWQ_WIN_R_COUNT]; // 门控截下的次数，按原因（日志限频）
static LONG        RkgHwqWinNoWindow;                  // ResumeHwEngine 进入时没有开着的窗口的次数

// 窗口里压住的第一笔硬件队列页错误。载荷在门控（同步例程，持中断锁，与窗口表同一份互斥）里存下，关窗时随窗口一起取出，
// ResumeHwEngine 之后补报；同一窗口里其余笔只计数（窗口的 HeldFault）。补报要的字段就是上报函数的入参，另存进程句柄：
// 门控只获得载荷，载荷的联合体里是队列或硬件上下文句柄，不是进程句柄。
typedef struct _RKG_HWQ_WIN_FAULT {
  ULONG             Valid;    // 1 = 存了载荷
  ULONG             Count;    // 压住的笔数（含第一笔）
  RKG_HWQ_FAULT_PLAN Plan;    // 归属：进度值、运行时队列句柄或硬件上下文句柄、两个标志位
  ULONG64           Addr;     // FaultedVirtualAddress
  ULONG             Flags;    // PageFaultFlags 里属于故障本身的位（不含驱动补上的两个标志位）
  ULONG             Level;    // PageTableLevel
} RKG_HWQ_WIN_FAULT;

static RKG_HWQ_WIN_FAULT RkgHwqWinFault;               // 只在同步例程里读写

// 门控判为压住时把这一笔硬件队列页错误的载荷存下：第一笔存全，其余只计数。同步例程里调。
static VOID
RkgHwqWinHoldFault (const DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data, ULONG64 Value)
{
  RKG_HWQ_WIN_FAULT *F = &RkgHwqWinFault;
  ULONG              Flags = (ULONG)Data->HwQueuePageFaulted.PageFaultFlags;

  F->Count++;
  if (F->Valid != 0u) {
    return;
  }
  F->Valid = 1u;
  F->Plan.Kind = RKG_HWQ_FAULT_HWQUEUE;
  F->Plan.Report = 1u;
  F->Plan.Progress = Value;                          // FaultedFenceId：进度栅栏号
  F->Plan.FenceInvalid = ((Flags & (ULONG)DXGK_PAGE_FAULT_FENCE_INVALID) != 0) ? 1u : 0u;
  if ((Flags & (ULONG)DXGK_PAGE_FAULT_HW_CONTEXT_VALID) != 0) {
    F->Plan.HwContextValid = 1u;
    F->Plan.HwContext = (uint64_t)(ULONG_PTR)Data->HwQueuePageFaulted.FaultedHwContext;
  } else {
    F->Plan.RtHandle = (uint64_t)(ULONG_PTR)Data->HwQueuePageFaulted.FaultedHwQueue;
  }
  F->Addr = Data->HwQueuePageFaulted.FaultedVirtualAddress;
  F->Flags = Flags & ~((ULONG)DXGK_PAGE_FAULT_FENCE_INVALID | (ULONG)DXGK_PAGE_FAULT_HW_CONTEXT_VALID);
  F->Level = Data->HwQueuePageFaulted.PageTableLevel;
}

// 关窗之后要补报的挂起完成：压住时按组编号记下（组编号是 0x1000 + 组序号，一次驱动加载内不复用），关窗之后补报并清掉。
// 表满时只计数，多出的那几笔等系统的超时检测。只在 SchedLock 下读写：上报在调度线程持 SchedLock 时做，补报与整卡收尾
// 也先取 SchedLock。
#define RKG_HWQ_WIN_SUSP_MAX 16u
static ULONG RkgHwqWinSuspPending[RKG_HWQ_WIN_SUSP_MAX];   // 组编号，0 = 空格
static ULONG RkgHwqWinSuspOver;                             // 表满之后没有记下的次数

// 记下（Pending = TRUE）或清掉（FALSE）一个组的待补报标记。SchedLock。
static VOID
RkgHwqWinSuspMark (ULONG Group, BOOLEAN Pending)
{
  ULONG i;
  ULONG Free = RKG_HWQ_WIN_SUSP_MAX;

  for (i = 0; i < RKG_HWQ_WIN_SUSP_MAX; i++) {
    if (RkgHwqWinSuspPending[i] == Group) {
      if (!Pending) {
        RkgHwqWinSuspPending[i] = 0u;
      }
      return;
    }
    if (RkgHwqWinSuspPending[i] == 0u && Free == RKG_HWQ_WIN_SUSP_MAX) {
      Free = i;
    }
  }
  if (!Pending) {
    return;                                          // 没有它的格子
  }
  if (Free == RKG_HWQ_WIN_SUSP_MAX) {
    RkgHwqWinSuspOver++;
    return;
  }
  RkgHwqWinSuspPending[Free] = Group;
}

_Use_decl_annotations_
ULONG
RkgHwqWinGateSync (const DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data, ULONG64 Value, RKG_HWQ_WIN_NOTE *Note)
{
  ULONG    Node = MAXULONG;
  uint32_t Reason = RKG_HWQ_WIN_R_NO_NODE;
  uint32_t Action;

  RtlZeroMemory(Note, sizeof(*Note));
  // 按类型取节点序与值。只取驱动会报、且载荷带节点序的类型；挂起完成的载荷不带节点序，取节点 0（本驱动只有节点 0 是
  // 硬件调度节点，系统按上下文所属的节点判）；显示中断等其余类型不属于任何窗口。
  switch (Data->InterruptType) {
    case DXGK_INTERRUPT_DMA_COMPLETED:
      Node = Data->DmaCompleted.NodeOrdinal;
      Value = Data->DmaCompleted.SubmissionFenceId;
      break;
    case DXGK_INTERRUPT_DMA_PREEMPTED:
      Node = Data->DmaPreempted.NodeOrdinal;
      Value = Data->DmaPreempted.PreemptionFenceId;
      break;
    case DXGK_INTERRUPT_DMA_PAGE_FAULTED:
      Node = Data->DmaPageFaulted.NodeOrdinal;
      Value = Data->DmaPageFaulted.FaultedFenceId;
      break;
    case DXGK_INTERRUPT_MONITORED_FENCE_SIGNALED:
      Node = Data->MonitoredFenceSignaled.NodeOrdinal;
      break;
    case DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED:
      Node = Data->HwQueuePageFaulted.NodeOrdinal;
      Value = Data->HwQueuePageFaulted.FaultedFenceId;
      break;
    case DXGK_INTERRUPT_GPU_ENGINE_TIMEOUT:
      Node = Data->GpuEngineTimeout.NodeOrdinal;
      break;
    case DXGK_INTERRUPT_SUSPEND_CONTEXT_COMPLETED:
      Node = 0;
      break;
    default:
      break;
  }
  Action = RkgHwqWinPlan((Node < RKG_HWQ_WIN_NODES) ? &RkgHwqWin[Node] : NULL, (uint32_t)Data->InterruptType, Value,
                         &Reason);
  if (Action == RKG_HWQ_WIN_HOLD && Data->InterruptType == DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED) {
    RkgHwqWinHoldFault(Data, Value);                 // 第一笔存载荷，关窗之后补报
  }
  Note->Action = Action;
  Note->Reason = Reason;
  Note->Type = (ULONG)Data->InterruptType;
  Note->Node = Node;
  Note->Value = Value;
  if (Action != RKG_HWQ_WIN_REPORT && Reason < RKG_HWQ_WIN_R_COUNT) {
    Note->Nth = InterlockedIncrement(&RkgHwqWinSeen[Reason]);
  }
  return Action;
}

_Use_decl_annotations_
VOID
RkgHwqWinGateLog (const RKG_HWQ_WIN_NOTE *Note)
{
  if (Note == NULL || Note->Action == RKG_HWQ_WIN_REPORT || Note->Nth != 1) {
    return;                                          // 第二次起只计数；次数在 ResumeHwEngine 的补报行里写出
  }
  GpuLog('W', "hwq: node %lu %s value %llu %s: %s; later occurrences of this reason are only counted (per window on the "
         "ResumeHwEngine line)", Note->Node, RkgHwqWinTypeName(Note->Type), Note->Value,
         (Note->Action == RKG_HWQ_WIN_HOLD) ? "held" : "dropped", RkgHwqWinReasonName(Note->Reason));
}

// 窗口的置位与清除（同步例程里做，见上文"同步"）。
#define RKG_HWQ_WIN_OP_OPEN  0u
#define RKG_HWQ_WIN_OP_CLOSE 1u

typedef struct _RKG_HWQ_WIN_SYNC {
  ULONG       Node;
  ULONG       Op;          // RKG_HWQ_WIN_OP_*
  uint32_t    Plan;        // CLOSE：RkgHwqWinResume 的结果
  uint32_t    Reason;      // CLOSE：原因
  RKG_HWQ_WIN Snap;        // CLOSE：关窗口前的内容
  RKG_HWQ_WIN_FAULT Fault; // CLOSE：压住的硬件队列页错误载荷
} RKG_HWQ_WIN_SYNC;

static BOOLEAN
RkgHwqWinSyncProc (PVOID Ctx)
{
  RKG_HWQ_WIN_SYNC *S = (RKG_HWQ_WIN_SYNC *)Ctx;

  if (S->Op == RKG_HWQ_WIN_OP_OPEN) {
    RkgHwqWinOpen(&RkgHwqWin[S->Node]);
    RtlZeroMemory(&RkgHwqWinFault, sizeof(RkgHwqWinFault));   // 上一个窗口的载荷已经取出或已丢弃
  } else {
    S->Plan = RkgHwqWinResume(&RkgHwqWin[S->Node], &S->Snap, &S->Reason);
    if (S->Snap.HeldFault != 0u) {
      S->Fault = RkgHwqWinFault;                    // 关窗后补报用
    }
    RtlZeroMemory(&RkgHwqWinFault, sizeof(RkgHwqWinFault));
  }
  return TRUE;
}

// 中断没连上（或同步回调失败）时直接改：那时 RkgNotifyInterrupt 也走不到同步例程，没有并发的读者。
static VOID
RkgHwqWinRun (PGPU_DEVICE Dev, RKG_HWQ_WIN_SYNC *S)
{
  if (!Dev->IrqConnected || !RkgDxgkSynchronize(Dev, RkgHwqWinSyncProc, S)) {
    (VOID)RkgHwqWinSyncProc(S);
  }
}

// 系统不再调 ResumeHwEngine 时关掉全部节点的窗口（判定是纯函数 RkgHwqWinAbandon，理由见 hwq_calc.h）。
typedef struct _RKG_HWQ_WIN_ABANDON {
  uint32_t    Plan[RKG_HWQ_WIN_NODES];
  uint32_t    Reason[RKG_HWQ_WIN_NODES];
  RKG_HWQ_WIN Snap[RKG_HWQ_WIN_NODES];
} RKG_HWQ_WIN_ABANDON;

static BOOLEAN
RkgHwqWinAbandonSyncProc (PVOID Ctx)
{
  RKG_HWQ_WIN_ABANDON *S = (RKG_HWQ_WIN_ABANDON *)Ctx;
  ULONG                n;

  for (n = 0; n < RKG_HWQ_WIN_NODES; n++) {
    S->Plan[n] = RkgHwqWinAbandon(&RkgHwqWin[n], &S->Snap[n], &S->Reason[n]);
  }
  RtlZeroMemory(&RkgHwqWinFault, sizeof(RkgHwqWinFault));   // 整卡收尾已把在途的挂起与页错误了结，载荷一并丢掉
  return TRUE;
}

// 调用点（ddi.c）：ResetFromTimeout 返回之前（只在已声明硬件调度时）、StopDevice 与 StartDevice 的入口。PASSIVE。
// 同步方式与开关窗口相同：中断连着时（ResetFromTimeout 返回之前、StopDevice 入口）走同步例程，没连上时（StartDevice
// 入口）直接改。
// 每个开着的窗口写一行（整卡复位与设备启停不频繁，不限次）；全部关着时不写。
_Use_decl_annotations_
VOID
RkgHwqWinAbandonAll (PGPU_DEVICE Dev, PCSTR Why)
{
  RKG_HWQ_WIN_ABANDON S;
  PRKG_ENGINE         Eng;
  ULONG               n;

  if (Dev == NULL) {
    return;
  }
  RtlZeroMemory(&S, sizeof(S));
  if (!Dev->IrqConnected || !RkgDxgkSynchronize(Dev, RkgHwqWinAbandonSyncProc, &S)) {
    (VOID)RkgHwqWinAbandonSyncProc(&S);
  }
  for (n = 0; n < RKG_HWQ_WIN_NODES; n++) {
    if (S.Reason[n] == RKG_HWQ_WIN_R_NOT_OPEN) {
      continue;
    }
    GpuLog((S.Plan[n] == RKG_HWQ_WIN_DISCARD) ? 'W' : 'I', "hwq: %s: reset window of node %lu was still open (no "
           "ResumeHwEngine): held %u report(s) (dma %u max fence %u, preempt %u, fence signal %u max progress "
           "value %llu, suspend context %u, hw queue page fault %u), dropped %u engine timeout(s): %s", Why, n,
           S.Snap[n].Held, S.Snap[n].HeldDma, S.Snap[n].Fence, S.Snap[n].HeldPreempt, S.Snap[n].HeldSignal,
           S.Snap[n].Progress, S.Snap[n].HeldSusp, S.Snap[n].HeldFault, S.Snap[n].Dropped,
           RkgHwqWinReasonName(S.Reason[n]));
  }
  // 待补报表一并清掉：整卡收尾已把在途的挂起请求按完成了结，设备停着不上报。
  // SchedLock 在 AddDevice 的 RkgEngineInit 里初始化，三个调用点都是 PASSIVE 且不持 SchedLock。
  Eng = RkgEng(Dev);
  if (Eng != NULL) {
    ULONG Marked = 0u;

    RkgLockAcquire(&Eng->SchedLock);
    for (n = 0; n < RKG_HWQ_WIN_SUSP_MAX; n++) {
      if (RkgHwqWinSuspPending[n] != 0u) {
        RkgHwqWinSuspPending[n] = 0u;
        Marked++;
      }
    }
    RkgLockRelease(&Eng->SchedLock);
    if (Marked != 0u) {
      GpuLog('I', "hwq: %s: %u held SUSPEND_CONTEXT_COMPLETED report(s) dropped: the mark is cleared, the OS timeout "
             "detection finishes those suspends", Why, Marked);
    }
  }
}

// ResetHwEngine 成功返回之前调（PASSIVE）：开该节点的窗口。
static VOID
RkgHwqWinOpenNode (PGPU_DEVICE Dev, ULONG Node)
{
  RKG_HWQ_WIN_SYNC S;

  if (Node >= RKG_HWQ_WIN_NODES) {
    return;
  }
  RtlZeroMemory(&S, sizeof(S));
  S.Node = Node;
  S.Op = RKG_HWQ_WIN_OP_OPEN;
  RkgHwqWinRun(Dev, &S);
  GpuLog('I', "hwq: reset hw engine node %lu: completion reports of this node are held until ResumeHwEngine (the OS "
         "bugchecks 0x119 subtype 0x10 on them in between); fence values are still written", Node);
}
// 硬件队列页错误的补报（关窗之后，PASSIVE）：先核肇事对象还在（队列已拆、上下文已销毁时不报，写原因），再按存下的载荷
// 重报一次。载荷里的进程句柄门控无法获得，重报的这一行不带它，原文写在压住的那一行里。
static VOID
RkgHwqWinReplayFault (PGPU_DEVICE Dev, const RKG_HWQ_WIN_FAULT *F)
{
  PCSTR Why = NULL;

  if (F->Valid == 0u) {
    Why = "no payload was recorded for it";
  } else if (F->Plan.HwContextValid != 0u) {
    PRKG_HWCTX H = RkgHwCtxFromHandle((HANDLE)(ULONG_PTR)F->Plan.HwContext);

    if (H == NULL || H->Dev != Dev) {
      Why = "the hw context it was reported against is gone";
    }
  } else if (RkgHwqRtHandleLive((HANDLE)(ULONG_PTR)F->Plan.RtHandle, NULL) == FALSE) {
    Why = "the runtime hw queue handle is not one the system handed over in this device start (queue destroyed, device "
          "restarted, or another process's queue)";
  }
  if (Why != NULL) {
    GpuLog('W', "hwq: resume hw engine node 0: reset window closed: HWQUEUE_PAGE_FAULTED va %llx (progress fence %llu, "
           "rt hw queue %p, hw context %p) held %u time(s) not replayed: %s", F->Addr, F->Plan.Progress,
           (F->Plan.HwContextValid != 0u) ? NULL : (PVOID)(ULONG_PTR)F->Plan.RtHandle,
           (F->Plan.HwContextValid != 0u) ? (PVOID)(ULONG_PTR)F->Plan.HwContext : NULL, F->Count, Why);
    return;
  }
  GpuLog('W', "hwq: resume hw engine node 0: reset window closed: replaying HWQUEUE_PAGE_FAULTED va %llx (progress fence "
         "%llu, rt hw queue %p, hw context %p), %u held in the window", F->Addr, F->Plan.Progress,
         (F->Plan.HwContextValid != 0u) ? NULL : (PVOID)(ULONG_PTR)F->Plan.RtHandle,
         (F->Plan.HwContextValid != 0u) ? (PVOID)(ULONG_PTR)F->Plan.HwContext : NULL, F->Count);
  RkgHwqReportPageFaulted(Dev, &F->Plan, F->Addr, F->Flags, F->Level, NULL);
}

// 挂起完成的补报（关窗之后）：在 SchedLock 下按待补报表找组，逐组按 RkgHwqWinSuspendReportPlan 重判。压住时由
// RkgHwqReportSuspendCompleted 记下组编号（返回 GATED），这里清掉；组已不在册（销毁或收尾）、没有运行时句柄、句柄取错的
// 不报，写一行原因。补报走与调度线程相同的一条路，窗口已关，仍然送出。HwGate 共享在前、SchedLock 在后，与调度线程的
// 锁序相同。
static VOID
RkgHwqWinReplaySusp (PGPU_DEVICE Dev, PRKG_ENGINE Eng)
{
  PLIST_ENTRY E;
  ULONG       Sent = 0u, Dropped = 0u, Over, n;

  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  for (n = 0; n < RKG_HWQ_WIN_SUSP_MAX; n++) {
    ULONG      Handle = RkgHwqWinSuspPending[n];
    RKG_GROUP *G = NULL;
    uint32_t   Why = RKG_HWQ_SUSP_RPT_SEND;
    uint32_t   Plan;

    if (Handle == 0u) {
      continue;
    }
    RkgHwqWinSuspPending[n] = 0u;
    for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
      RKG_GROUP *C = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

      if (C->Handle == Handle) {
        G = C;
        break;
      }
    }
    if (G == NULL) {
      Dropped++;
      GpuLog('W', "hwq: resume hw engine node 0: reset window closed: SUSPEND_CONTEXT_COMPLETED of group %u not "
             "replayed: the group is not live any more (destroyed, or finished by the adapter teardown)", Handle);
      continue;
    }
    Plan = RkgHwqWinSuspendReplayPlan(1u, (uint64_t)(ULONG_PTR)G->SuspOsCtx, (uint64_t)(ULONG_PTR)G->SchedLogContext,
                                      (G->Destroyed != FALSE) ? 1u : 0u, &Why);
    if (Plan != RKG_HWQ_WIN_REPLAY_SEND) {
      Dropped++;
      GpuLog('W', "hwq: resume hw engine node 0: reset window closed: SUSPEND_CONTEXT_COMPLETED of group %u (runtime "
             "handle %p, driver handle %p, fence %llu) not replayed: %s", G->Handle, G->SuspOsCtx, G->SchedLogContext,
             G->SuspOsFence, RkgHwqSuspendReportName(Why));
      continue;
    }
    if (RkgHwqReportSuspendCompleted(Dev, G->SuspOsCtx, G->SchedLogContext, G->SuspOsFence, 0u, G->Handle) ==
        RKG_HWQ_SUSP_OUT_GATED) {
      Dropped++;                                     // 窗口又被打开（理论上不会有）：已重新记入待补报表
      GpuLog('W', "hwq: resume hw engine node 0: reset window closed: SUSPEND_CONTEXT_COMPLETED of group %u (runtime "
             "handle %p, fence %llu) held again by a reset window that opened meanwhile", G->Handle, G->SuspOsCtx,
             G->SuspOsFence);
      continue;
    }
    Sent++;
  }
  Over = RkgHwqWinSuspOver;
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  if (Sent != 0u || Dropped != 0u || Over != 0u) {
    GpuLog('W', "hwq: resume hw engine node 0: reset window closed: %u held SUSPEND_CONTEXT_COMPLETED report(s) replayed, "
           "%u not replayed (%u report(s) so far had no free slot in the pending table of %u and wait for the OS "
           "timeout detection)", Sent, Dropped, Over, RKG_HWQ_WIN_SUSP_MAX);
  }
}

// ResumeHwEngine 进入时调（PASSIVE，调用方不持锁）：关窗口，按压住过的最大值各补报一次，写一行进度。系统此时已经重新
// 允许该引擎的中断（WDK 说明页），补报经同一门控，窗口已关，仍然送出。补报次序与退役表相同：先完成号、再抢占、再
// 栅栏中断；然后是硬件队列页错误（核肇事对象还在）与挂起完成（按组重判）。节点 0 的 DMA_COMPLETED 与 DMA_PREEMPTED 按
// wddmif.h 的声明在 RetireLock 下调上报器，上报器在锁内判单调：补报的号不超前于该节点已报出的最后完成值时不送
// （单引擎复位已把它推进到最后提交值）。
static VOID
RkgHwqWinResumeReplay (PGPU_DEVICE Dev, PRKG_ENGINE Eng, ULONG Node)
{
  RKG_HWQ_WIN_SYNC S;
  BOOLEAN          DmaSent = FALSE, PreSent = FALSE, SigSent = FALSE;
  UINT             Last = 0;
  KIRQL            Irql;

  if (Node >= RKG_HWQ_WIN_NODES) {
    return;
  }
  RtlZeroMemory(&S, sizeof(S));
  S.Node = Node;
  S.Op = RKG_HWQ_WIN_OP_CLOSE;
  RkgHwqWinRun(Dev, &S);
  if (S.Plan != RKG_HWQ_WIN_REPLAY) {
    if (S.Reason == RKG_HWQ_WIN_R_EMPTY) {
      GpuLog('I', "hwq: resume hw engine node %lu: reset window closed, held 0 report(s), dropped %u engine "
             "timeout(s): nothing to replay", Node, S.Snap.Dropped);
    } else if (InterlockedIncrement(&RkgHwqWinNoWindow) == 1) {
      GpuLog('W', "hwq: resume hw engine node %lu: %s: nothing to replay; later occurrences are only counted", Node,
             RkgHwqWinReasonName(S.Reason));
    }
    return;
  }
  if (S.Snap.HeldDma != 0u) {
    if (Node == 0u && Eng != NULL) {
      KeAcquireSpinLock(&Eng->RetireLock, &Irql);
      DmaSent = RkgReportCompleted(Dev, Node, S.Snap.Fence);
      KeReleaseSpinLock(&Eng->RetireLock, Irql);
    } else {
      DmaSent = RkgReportCompleted(Dev, Node, S.Snap.Fence);
    }
  }
  if (S.Snap.HeldPreempt != 0u) {
    if (Node == 0u && Eng != NULL) {
      KeAcquireSpinLock(&Eng->RetireLock, &Irql);
      PreSent = RkgReportPreempted(Dev, Node, S.Snap.PreemptFence, &Last);
      KeReleaseSpinLock(&Eng->RetireLock, Irql);
    } else {
      PreSent = RkgReportPreempted(Dev, Node, S.Snap.PreemptFence, &Last);
    }
  }
  if (S.Snap.HeldSignal != 0u) {
    SigSent = RkgHwqSignalReport(Dev, Node, S.Snap.Progress);
  }
  if (S.Snap.HeldFault != 0u) {
    RkgHwqWinReplayFault(Dev, &S.Fault);
  }
  if (S.Snap.HeldSusp != 0u && Eng != NULL) {
    RkgHwqWinReplaySusp(Dev, Eng);
  }
  GpuLog('W', "hwq: resume hw engine node %lu: reset window closed: held %u report(s) (DMA_COMPLETED or "
         "DMA_PAGE_FAULTED %u, max fence %u; DMA_PREEMPTED %u, fence %u; fence signaled %u, max progress value %llu; "
         "suspend context %u; hw queue page fault %u), dropped %u engine timeout(s); replayed: DMA_COMPLETED %s, "
         "DMA_PREEMPTED %s (last completed %u), MONITORED_FENCE_SIGNALED %s", Node, S.Snap.Held, S.Snap.HeldDma,
         S.Snap.Fence, S.Snap.HeldPreempt, S.Snap.PreemptFence, S.Snap.HeldSignal, S.Snap.Progress, S.Snap.HeldSusp,
         S.Snap.HeldFault, S.Snap.Dropped,
         (S.Snap.HeldDma == 0u) ? "-" : (DmaSent ? "sent" : "not sent"),
         (S.Snap.HeldPreempt == 0u) ? "-" : (PreSent ? "sent" : "not sent"), Last,
         (S.Snap.HeldSignal == 0u) ? "-" : (SigSent ? "sent" : "not sent"));
}

// ---- 整卡复位清理期（Tdr.Active 为 1）的系统上下文提交与上报 ----------------------------------------------------------
// 开发板现场（0x9F 子码 4）：ResetFromTimeout 返回之后 VidMm 在 PurgeAllSegments 里交一条系统命令并一直等它的进度栅栏，
// 系统因此不调 RestartFromTimeout，适配器复位锁被占住，deqp-vk 与关机的 PnP 线程都卡在这把锁上。这一段里驱动原有的两行
// （hwq_exec.c 的 submit to system context 与下面的 progress fence written）只在前 32 次写 'I'，之后是 'D'、不进内核日志，
// 所以现有日志分不出"这条命令根本没交下来"与"交了、也执行了，完成没报出去"。这里给清理期的每一次提交与每一步上报各写
// 一行 'W'，每轮复位只写前 RKG_HWQ_TDRLOG_LIMIT 行、之后只计数，RestartFromTimeout 与 RkgTdrAbandon 写一行合计
// （判定是 hwq_calc.c 的纯函数 RkgHwqTdrLogNote / RkgHwqTdrLogClose）。表在自旋锁下读写，日志在放锁之后写。
static RKG_HWQ_TDRLOG RkgHwqTdrLog;
static EX_SPIN_LOCK   RkgHwqTdrLogLock;

// 一次上报的结论写成一行里的短语（-1 = 没有写地址、没走到上报）。
static PCSTR
RkgHwqTdrReportText (LONG Reported)
{
  if (Reported > 0) {
    return "reported";
  }
  return (Reported == 0) ? "NOT reported" : "not attempted (no write address)";
}

// 节点 n 的复位窗口现在开着没有。窗口表只在同步例程里改（DIRQL，本驱动只有一块 GPU），这里的读只进日志、不参与判定：
// 清理期没有 ResetHwEngine / ResumeHwEngine 在改它，读到的值就是那一刻的值。
_Use_decl_annotations_
BOOLEAN
RkgHwqWinIsOpenNode (ULONG Node)
{
  return (Node < RKG_HWQ_WIN_NODES && RkgHwqWin[Node].Open != 0u) ? TRUE : FALSE;
}

// 清理期的一次系统上下文提交或一步上报（调用条件见 hwq_calc.h）。超过本轮上限的那几笔只计数，返回前不再格式化。
_Use_decl_annotations_
VOID
RkgHwqTdrSysNote (PGPU_DEVICE Dev, uint32_t Mask, PCSTR Step, const void *Queue, ULONG Cs, const void *Fence,
                  ULONG64 Value, ULONG64 FenceBefore, LONG Reported)
{
  PRKG_ENGINE Eng;
  KIRQL       Irql;
  ULONG       Note;
  uint32_t    Nth = 0u;
  PCSTR       Why = "";

  Eng = RkgEng(Dev);
  Irql = ExAcquireSpinLockExclusive(&RkgHwqTdrLogLock);
  Note = RkgHwqTdrLogNote(&RkgHwqTdrLog, (Eng != NULL) ? (uint64_t)Eng->Tdr.T0 : 0ull, Mask, &Nth);
  ExReleaseSpinLockExclusive(&RkgHwqTdrLogLock, Irql);
  if (Note != RKG_HWQ_TDRLOG_WRITE) {
    return;                                          // 本轮已写满：合计行里带出条数
  }
  if (Reported == 0) {
    // 没报出去的原因：门控只有一处（RkgHwqWinGateSync），窗口开着时就是它压住；其余是同步例程失败或回调没挂，各有 'E' 行
    Why = RkgHwqWinIsOpenNode(0u) ? " (the node 0 reset window is open: see the gate reason line)"
                                  : " (no reset window is open: DxgkCbSynchronizeExecution failed, or the interrupt was "
                                    "not accepted: see the 'E' line)";
  }
  GpuLog('W', "hwq: reset cleanup (Tdr.Active 1, stage %u): %s: queue %p cs %d fence %p value %llu (fence memory "
         "before %llu), MONITORED_FENCE_SIGNALED %s%s (line %u of %u this round; the counts are on the "
         "RestartFromTimeout / abandon line)",
         (Eng != NULL) ? Eng->Tdr.Stage : 0u, Step, Queue, (Cs == RKG_HWQ_NO_INDEX) ? -1 : (int)Cs, Fence, Value,
         FenceBefore, RkgHwqTdrReportText(Reported), Why, Nth, (ULONG)RKG_HWQ_TDRLOG_LIMIT);
}

// RestartFromTimeout（清 Tdr.Active 之前）与 RkgTdrAbandon 里调：一行合计。0 笔提交那一档就是判据 A——清理期系统那条命令
// 根本没交到 DxgkDdiSubmitCommandToHwQueue；有提交而 RKG_HWQ_TDRK_HELD 不为 0 那一档是判据 B，被压住的原因在上面的行里。
_Use_decl_annotations_
VOID
RkgHwqTdrRoundSummary (PGPU_DEVICE Dev, PCSTR Why)
{
  PRKG_ENGINE    Eng;
  KIRQL          Irql;
  uint32_t       Any;
  uint32_t       Lines = 0u, Over = 0u;
  RKG_HWQ_TDRCNT Count;

  Eng = RkgEng(Dev);
  RtlZeroMemory(&Count, sizeof(Count));
  Irql = ExAcquireSpinLockExclusive(&RkgHwqTdrLogLock);
  Any = RkgHwqTdrLogClose(&RkgHwqTdrLog, (Eng != NULL) ? (uint64_t)Eng->Tdr.T0 : 0ull, &Count, &Lines, &Over);
  ExReleaseSpinLockExclusive(&RkgHwqTdrLogLock, Irql);
  if (Any == 0u) {
    GpuLog('W', "hwq: %s: no system context submission reached the driver while Tdr.Active was 1 (stage %u, %llu us since "
           "ResetFromTimeout): the cleanup command never came to DxgkDdiSubmitCommandToHwQueue, so nothing here waited on "
           "an unreported fence", Why, (Eng != NULL) ? Eng->Tdr.Stage : 0u,
           (Eng != NULL) ? (GpuNowUs() - Eng->Tdr.T0) : 0ull);
    return;
  }
  GpuLog('W', "hwq: %s: reset round system submissions (Tdr.Active 1): %u arrived (%u executed inline, %u staged for the "
         "scheduler), %u executed by the scheduler, %u dropped as stale; MONITORED_FENCE_SIGNALED %u sent, %u not sent; "
         "%u line(s) written, %u more only counted", Why, Count.N[RKG_HWQ_TDRK_SEEN], Count.N[RKG_HWQ_TDRK_INLINE],
         Count.N[RKG_HWQ_TDRK_STAGED], Count.N[RKG_HWQ_TDRK_RAN], Count.N[RKG_HWQ_TDRK_DROP],
         Count.N[RKG_HWQ_TDRK_REPORT], Count.N[RKG_HWQ_TDRK_HELD], Lines, Over);
}

// ddi.c 的 DestroyDevice 调：还挂着的硬件上下文代为销毁。
_Use_decl_annotations_
VOID
RkgHwCtxCleanupDevice (PRKG_DEVICE D)
{
  PGPU_DEVICE Dev = D->Dev;

  for (;;) {
    PRKG_HWCTX H = NULL;
    KIRQL      Irql;

    KeAcquireSpinLock(&Dev->DevListLock, &Irql);
    if (!IsListEmpty(&D->HwCtxList)) {
      H = CONTAINING_RECORD(D->HwCtxList.Flink, RKG_HWCTX, DevLink);
    }
    KeReleaseSpinLock(&Dev->DevListLock, Irql);
    if (H == NULL) {
      break;
    }
    GpuLog('W', "ddi: destroy device %p: hw context %p still open, destroying it first", D, H);
    RkgHwCtxDestroy(H, "(by DestroyDevice)");
  }
}

// ---- 优先级带与调度属性（三个 DDI 的入口；判定在 hwq_calc.c，落到组上在 group.c） --------------------------
// 系统在打开硬件调度后按下面的顺序调：[SDK: shared/d3dkmddi.h 的 DXGKDDI_SETUPPRIORITYBANDS、DXGKDDI_SETCONTEXTSCHEDULINGPROPERTIES 与 DXGKDDI_NOTIFYFOCUSPRESENT]。SetupPriorityBands 给四个带的缺省参数；
// SetContextSchedulingProperties 在上下文首次提交前给带、REALTIME 级别、进程内优先级、量子与两个宽限期；
// NotifyFocusPresent 在焦点窗口变化时告知，驱动让出一次。三者都在 2.4 接口块，只有 HwSch = 1 时挂表。
// 时间片与宽限期的单位：入参是 100 ns，驱动换算成毫秒（纯函数 RkgHwqBandSliceMs），上限 1 s。

C_ASSERT(RKG_HWQ_BAND_COUNT == DXGK_SCHEDULING_PRIORITY_BAND_COUNT);
C_ASSERT(RKG_HWQ_BAND_COUNT == RKG_PRIO_BAND_COUNT);

static LONG RkgHwqRejBandSetupAdapter; // SetupPriorityBands：hAdapter == NULL
static LONG RkgHwqRejBandSetupArg;     // SetupPriorityBands：入参为空
static LONG RkgHwqRejBandNotifyAdapter; // NotifyFocusPresent：hAdapter == NULL
static LONG RkgHwqRejBandCtxAdapter;   // SetContextSchedulingProperties：hAdapter == NULL
static LONG RkgHwqRejBandCtxArg;       // SetContextSchedulingProperties：入参为空
static LONG RkgHwqRejBandCtxNull;      // SetContextSchedulingProperties：hContext == NULL
static LONG RkgHwqRejBandCtxMagic;     // SetContextSchedulingProperties：上下文魔数不合格
static LONG RkgHwqRejBandCtxWrongDev;  // SetContextSchedulingProperties：上下文属于另一适配器
static LONG RkgHwqRejBandId;           // SetContextSchedulingProperties：带号不认识

// 拒绝日志（与上面几条同一口径）：每个原因第一次写全对象、字段与取值，之后只计数，每 64 次重报一行。
static BOOLEAN
RkgHwqBandRejectGate (_In_z_ PCSTR Short, volatile LONG *Seen)
{
  LONG N = InterlockedIncrement(Seen);
  uint32_t Action = RkgHwqRejectAction((uint32_t)N);

  if (Action == RKG_HWQ_REJECT_PERIODIC) {
    GpuLog('W', "hwq: same priority band rejection, total %ld: %s", N, Short);
  }
  return (Action == RKG_HWQ_REJECT_FIRST) ? TRUE : FALSE;
}

// DXGKDDI_SETUPPRIORITYBANDS（PASSIVE）。四个带三组参数（带间宽限期、带内进程量子、带内进程宽限期，100 ns 单位）与
// targetNormalBandPercentage 原样存进引擎。字段没有合法范围可拒（0 都是合法值），占比超出 0..50 钳到边界并写一行。
// 系统在一次设备启动里调一次；上下文调度属性从这里取带的缺省值，所以先存参数再置 BandsValid（读方按它决定用不用数组）。
NTSTATUS APIENTRY RkgDxgkSetupPriorityBands(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETUPPRIORITYBANDS pSetupPriorityBands)
{
  PGPU_DEVICE                       Dev = (PGPU_DEVICE)hAdapter;
  IN_CONST_PDXGKARG_SETUPPRIORITYBANDS A = pSetupPriorityBands;
  PRKG_ENGINE                       Eng;
  uint32_t                          Pct = 0;
  ULONG                             Clamped;
  ULONG                             i;

  if (Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejBandSetupAdapter, "setup priority bands: null adapter")) {
      GpuLog('W', "hwq: setup priority bands: hAdapter is NULL, arg %p -> STATUS_NOT_IMPLEMENTED", A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETUPPRIORITYBANDS, STATUS_INVALID_PARAMETER);
  }
  if (A == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejBandSetupArg, "setup priority bands: null argument")) {
      GpuLog('W', "hwq: setup priority bands on adapter %p: pSetupPriorityBands is NULL -> STATUS_NOT_IMPLEMENTED", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETUPPRIORITYBANDS, STATUS_INVALID_PARAMETER);
  }
  Eng = RkgEng(Dev);
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_SETUPPRIORITYBANDS);
  InterlockedExchange(&Eng->BandsValid, 0);          // 先撤有效位：读方看到 0 时只会在半套参数上退回缺省
  for (i = 0; i < RKG_HWQ_BAND_COUNT; i++) {
    Eng->BandGrace100ns[i] = A->gracePeriodForBand[i];
    Eng->BandQuantum100ns[i] = A->processQuantumForBand[i];
    Eng->BandProcGrace100ns[i] = A->processGracePeriodForBand[i];
  }
  Clamped = RkgHwqBandTargetPct(A->targetNormalBandPercentage, &Pct);
  Eng->BandTargetNormalPct = Pct;
  InterlockedExchange(&Eng->BandsValid, 1);
  GpuLog('I', "hwq: priority bands from the OS: grace %llu/%llu/%llu/%llu, quantum %llu/%llu/%llu/%llu, process grace "
         "%llu/%llu/%llu/%llu (100 ns); target normal band %u%%", A->gracePeriodForBand[0], A->gracePeriodForBand[1],
         A->gracePeriodForBand[2], A->gracePeriodForBand[3], A->processQuantumForBand[0], A->processQuantumForBand[1],
         A->processQuantumForBand[2], A->processQuantumForBand[3], A->processGracePeriodForBand[0],
         A->processGracePeriodForBand[1], A->processGracePeriodForBand[2], A->processGracePeriodForBand[3], Pct);
  if (Clamped != 0) {
    GpuLog('W', "hwq: priority bands: targetNormalBandPercentage %u is outside 0..50, clamped to %u (the other band values "
           "are kept as given)", A->targetNormalBandPercentage, Pct);
  }
  return STATUS_SUCCESS;
}

// DXGKDDI_NOTIFYFOCUSPRESENT（PASSIVE..DISPATCH）。焦点窗口出现：置标志并叫醒调度线程，它本轮做一次让出检查
// （RkgSchedBindWaitingLocked 消费标志；让出检查允许一次不看时间片等待的轮转）。这条路径只置一个原子变量与置事件，
// 可以在 DISPATCH 调。日志第一次与前 8 次各写一行，之后只计数（系统切换焦点可能很频繁）。
NTSTATUS APIENTRY RkgDxgkNotifyFocusPresent(IN_CONST_HANDLE hAdapter)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  PRKG_ENGINE Eng;
  static LONG Calls;

  if (Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejBandNotifyAdapter, "notify focus present: bad adapter")) {
      GpuLog('W', "hwq: notify focus present: adapter handle is NULL -> STATUS_NOT_IMPLEMENTED");
    }
    return RkgHwqDdiReturn(RKG_HWDDI_NOTIFYFOCUSPRESENT, STATUS_INVALID_PARAMETER);
  }
  Eng = RkgEng(Dev);
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_NOTIFYFOCUSPRESENT);
  InterlockedExchange(&Eng->FocusPresent, 1);
  RkgEngineWake(Eng, RKG_WAKE_FOCUS);
  if (InterlockedIncrement(&Calls) <= 8) {
    GpuLog('I', "hwq: focus present: the scheduler thread does one yield check now (focus #%ld)", Calls);
  }
  return STATUS_SUCCESS;
}

// DXGKDDI_SETCONTEXTSCHEDULINGPROPERTIES（PASSIVE）。带、REALTIME 级别、进程内优先级、量子与两个宽限期：核带号（0..3），钳两个级别，
// 把量子与宽限期换算成时间片（纯函数 RkgHwqBandPlan），再写到上下文的任务组上。没有组的上下文（系统 / GDI 上下文）
// 只记一行，返回成功：系统可能对它们也调，拒绝会让设备进代码 43，而它们本来就不参与 GPU 调度。
NTSTATUS APIENTRY RkgDxgkSetContextSchedulingProperties(IN_CONST_HANDLE hAdapter,
                                                        IN_CONST_PDXGKARG_SETCONTEXTSCHEDULINGPROPERTIES pSetContextSchedulingProperties)
{
  PGPU_DEVICE                                  Dev = (PGPU_DEVICE)hAdapter;
  IN_CONST_PDXGKARG_SETCONTEXTSCHEDULINGPROPERTIES A = pSetContextSchedulingProperties;
  PRKG_ENGINE                                  Eng;
  RKG_HWQ_OWNER                                O;
  PVOID                                        Self;
  RKG_HWQ_BAND_PLAN                            Plan;
  BOOLEAN                                      InSlot;
  static LONG                                  NoGroup;

  if (Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejBandCtxAdapter, "set context scheduling: null adapter")) {
      GpuLog('W', "hwq: set context scheduling: hAdapter is NULL, arg %p -> STATUS_NOT_IMPLEMENTED", A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, STATUS_INVALID_PARAMETER);
  }
  if (A == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejBandCtxArg, "set context scheduling: null argument")) {
      GpuLog('W', "hwq: set context scheduling on adapter %p: argument is NULL -> STATUS_NOT_IMPLEMENTED", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, STATUS_INVALID_PARAMETER);
  }
  Eng = RkgEng(Dev);
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_SETCONTEXTSCHEDULING);
  if (A->hContext == NULL) {
    if (RkgHwqBandRejectGate("set context scheduling: null context", &RkgHwqRejBandCtxNull)) {
      GpuLog('W', "hwq: set context scheduling on adapter %p: hContext is NULL -> STATUS_NOT_IMPLEMENTED", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, STATUS_INVALID_PARAMETER);
  }
  // 两种上下文句柄都认——CreateHwContext 的 RKG_HWCTX 与 CreateContext 的 RKG_CONTEXT。
  RkgHwqOwnerResolve(A->hContext, Dev, &O);
  if (O.Kind == RKG_HWQ_OWNER_INVALID) {
    if (RkgHwqBandRejectGate("set context scheduling: bad context magic", &RkgHwqRejBandCtxMagic)) {
      GpuLog('W', "hwq: set context scheduling on adapter %p: context %p has magic %08x (owner kind %u) -> "
             "STATUS_NOT_IMPLEMENTED", Dev, A->hContext, O.Magic, O.Kind);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, STATUS_INVALID_PARAMETER);
  }
  if (O.WrongDev) {
    if (RkgHwqBandRejectGate("set context scheduling: context belongs to another adapter", &RkgHwqRejBandCtxWrongDev)) {
      GpuLog('W', "hwq: set context scheduling on adapter %p: context %p belongs to adapter %p -> STATUS_NOT_IMPLEMENTED",
             Dev, A->hContext, O.Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, STATUS_INVALID_PARAMETER);
  }
  Self = (O.Kind == RKG_HWQ_OWNER_HWCTX) ? (PVOID)O.HwCtx : (PVOID)O.Ctx;
  RtlZeroMemory(&Plan, sizeof(Plan));
  (VOID)RkgHwqBandPlan((uint32_t)A->priorityBand, (int32_t)A->realtimeBandPriorityLevel, (int32_t)A->inProcessPriority,
                       A->quantum, A->gracePeriodSamePriority, A->gracePeriodLowerPriority,
                       (Eng->BandsValid != 0) ? Eng->BandQuantum100ns : NULL,
                       (Eng->BandsValid != 0) ? Eng->BandProcGrace100ns : NULL, Eng->TimeSliceMs, &Plan);
  if (Plan.Action == RKG_HWQ_BAND_A_REJECT) {
    if (RkgHwqBandRejectGate("set context scheduling: bad priority band", &RkgHwqRejBandId)) {
      GpuLog('W', "hwq: set context scheduling on context %p (%u): priority band %u is outside 0..%u, realtime level %ld, "
             "in-process %ld -> STATUS_NOT_IMPLEMENTED (%s)", Self, (ULONG)A->priorityBand, (ULONG)A->priorityBand,
             RKG_HWQ_BAND_COUNT - 1u, (LONG)A->realtimeBandPriorityLevel, (LONG)A->inProcessPriority,
             RkgHwqBandReasonName(Plan.Reason));
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, STATUS_INVALID_PARAMETER);
  }
  if (O.Group == NULL) {
    if (InterlockedIncrement(&NoGroup) == 1) {
      GpuLog('I', "hwq: set context scheduling on context %p (owner kind %u): no WDDM group (system / GDI context), band %u %s "
             "recorded in the log only (same reason as CreateHwContext bookkeeping only)", Self, O.Kind,
             (ULONG)A->priorityBand, RkgHwqBandName(Plan.Band));
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, STATUS_SUCCESS);
  }
  InSlot = RkgGroupSetScheduling(Eng, O.Group, Plan.Band, Plan.Tier, Plan.FrontMost, Plan.RtLevel, Plan.InProcPriority,
                                 Plan.SliceMs, Plan.GraceMs);
  GpuLog('I', "hwq: context %p (group %u): band %u %s -> tier %u (%s%s), quantum %llu x100ns -> slice %u ms, grace same %llu / "
         "lower %llu x100ns -> %u ms, rt level %u%s, in-process %ld%s%s", Self, O.Group->Handle, Plan.Band,
         RkgHwqBandName(Plan.Band), Plan.Tier,
         (Plan.Tier == RKG_HWQ_TIER_LOW) ? "low" : ((Plan.Tier == RKG_HWQ_TIER_MEDIUM) ? "medium" : "high"),
         (Plan.FrontMost != 0) ? ", frontmost" : "", A->quantum, Plan.SliceMs, A->gracePeriodSamePriority,
         A->gracePeriodLowerPriority, Plan.GraceMs, Plan.RtLevel, (Plan.RtClamped != 0) ? " (clamped)" : "",
         (LONG)Plan.InProcPriority, (Plan.InProcClamped != 0) ? " (clamped)" : "",
         InSlot ? " (group on a slot: tier and fw prio take effect on the next bind)" : "");
  return RkgHwqDdiReturn(RKG_HWDDI_SETCONTEXTSCHEDULING, STATUS_SUCCESS);
}

// ---- 上下文挂起恢复（两个 DDI 的入口；判定在 hwq_calc.c，落到组上在 group.c） ---------------------------------
// 系统在 HwSch 下按"把上下文移出运行列表"的语义调这两个 DDI：SuspendContext 给一个上下文句柄与挂起栅栏
// [SDK: shared/d3dkmddi.h 的 DXGKARG_SUSPENDCONTEXT]，ResumeContext 只有句柄 [SDK: shared/d3dkmddi.h 的 DXGKARG_RESUMECONTEXT]。
// hContext 在硬件调度下是 CreateHwContext 回的那个句柄；旧式上下文（HwQueueSupported = 0 的 CreateContext）会不会也被
// 系统拿来调这一族 DDI，未查到，两种句柄都认。没有组的上下文（系统 / GDI 上下文）按"已经不在运行列表上"返回成功，
// 与 SetContextSchedulingProperties 对它们的做法一致。
static LONG RkgHwqRejSuspAdapter; // SuspendContext：hAdapter == NULL
static LONG RkgHwqRejSuspArg;     // SuspendContext：入参为空
static LONG RkgHwqRejSuspCtx;     // SuspendContext：上下文句柄不认识
static LONG RkgHwqRejSuspWrongDev; // SuspendContext：上下文属于另一适配器
static LONG RkgHwqRejResAdapter;  // ResumeContext：hAdapter == NULL
static LONG RkgHwqRejResArg;      // ResumeContext：入参为空
static LONG RkgHwqRejResCtx;      // ResumeContext：上下文句柄不认识
static LONG RkgHwqRejResWrongDev; // ResumeContext：上下文属于另一适配器
static LONG RkgHwqSuspNoGroup;   // SuspendContext：上下文没有 WDDM 组（系统 / GDI 上下文）
static LONG RkgHwqResNoGroup;    // ResumeContext：上下文没有 WDDM 组（系统 / GDI 上下文）

// 两个 DDI 共用的句柄解析。*Known = 1 表示句柄是本驱动建的（两种之一）；*What 供日志；*Rt 回建这个上下文时系统给的
// 运行时句柄（挂起完成中断要带它，见 RkgHwqSuspendReportPlan），不认识的句柄返回 NULL。返回组；没有组返回 NULL。
static RKG_GROUP *
RkgHwGroupFromContext (HANDLE h, PGPU_DEVICE Dev, PCSTR *What, PBOOLEAN Known, PBOOLEAN WrongDev, HANDLE *Rt)
{
  PRKG_HWCTX H = RkgHwCtxFromHandle(h);
  PRKG_CONTEXT C;

  *Known = FALSE;
  *WrongDev = FALSE;
  *What = "not a live context of this adapter";
  *Rt = NULL;
  if (H != NULL) {
    if (H->Dev == Dev) {
      *Known = TRUE;
      *What = "hw context";
      *Rt = H->hRtHwContext;
      return H->Group;
    }
    *WrongDev = TRUE;
    *What = "hw context belongs to another adapter";
    return NULL;
  }
  C = (PRKG_CONTEXT)h;
  if (C != NULL && C->Magic == RKG_CONTEXT_MAGIC) {
    if (C->Dev == Dev) {
      *Known = TRUE;
      *What = "context";
      *Rt = C->hRtContext;
      return C->Group;
    }
    *WrongDev = TRUE;
    *What = "context belongs to another adapter";
  }
  return NULL;
}

// DXGKDDI_SUSPENDCONTEXT（PASSIVE）。判定与发 CSG SUSPEND 在 group.c（RkgGroupSuspendContext）：离槽 / 已挂起返回成功，
// 在槽返回 STATUS_PENDING；ack、解绑与完成中断由调度线程做。交给 group.c 的句柄是建上下文时系统给的运行时句柄：
// 完成中断要带的是它，不是本 DDI 入参里的驱动句柄（见 hwq.h 的 RkgHwqSuspendReportPlan）。驱动句柄在组上另有一份
// （SchedLogContext），日志用它。
NTSTATUS APIENTRY RkgDxgkSuspendContext(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SUSPENDCONTEXT pSuspendContext)
{
  PGPU_DEVICE                     Dev = (PGPU_DEVICE)hAdapter;
  IN_CONST_PDXGKARG_SUSPENDCONTEXT A = pSuspendContext;
  PRKG_ENGINE                     Eng;
  RKG_GROUP                      *G;
  PCSTR                           What;
  BOOLEAN                         Known;
  BOOLEAN                         WrongDev;
  HANDLE                          Rt;

  if (Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejSuspAdapter, "suspend context: null adapter")) {
      GpuLog('W', "hwq: suspend context: hAdapter is NULL, arg %p -> STATUS_NOT_IMPLEMENTED", A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SUSPENDCONTEXT, STATUS_INVALID_PARAMETER);
  }
  if (A == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejSuspArg, "suspend context: null argument")) {
      GpuLog('W', "hwq: suspend context on adapter %p: argument is NULL -> STATUS_NOT_IMPLEMENTED", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SUSPENDCONTEXT, STATUS_INVALID_PARAMETER);
  }
  Eng = RkgEng(Dev);
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_SUSPENDCONTEXT);
  G = RkgHwGroupFromContext(A->hContext, Dev, &What, &Known, &WrongDev, &Rt);
  if (!Known) {
    if (WrongDev) {
      if (RkgHwqRejectGate(&RkgHwqRejSuspWrongDev, "suspend context: context belongs to another adapter")) {
        GpuLog('W', "hwq: suspend context on adapter %p: handle %p is %s -> STATUS_NOT_IMPLEMENTED", Dev, A->hContext,
               What);
      }
    } else if (RkgHwqRejectGate(&RkgHwqRejSuspCtx, "suspend context: bad context handle")) {
      GpuLog('W', "hwq: suspend context on adapter %p: handle %p is not a live context of this adapter -> STATUS_NOT_IMPLEMENTED",
             Dev, A->hContext);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SUSPENDCONTEXT, STATUS_INVALID_PARAMETER);
  }
  if (G == NULL) {
    if (InterlockedIncrement(&RkgHwqSuspNoGroup) == 1) {
      GpuLog('I', "hwq: suspend context %p (%s, no WDDM group: system / GDI context): nothing on the run list, fence %llu -> "
             "STATUS_SUCCESS", A->hContext, What, A->contextSuspendFence);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SUSPENDCONTEXT, STATUS_SUCCESS);
  }
  return RkgHwqDdiReturn(RKG_HWDDI_SUSPENDCONTEXT, RkgGroupSuspendContext(Eng, G, Rt, A->contextSuspendFence));
}

// DXGKDDI_RESUMECONTEXT（PASSIVE）。清挂起标记并叫醒调度线程（有作业的组下一轮按 RESUME 回槽）。
NTSTATUS APIENTRY RkgDxgkResumeContext(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_RESUMECONTEXT pResumeContext)
{
  PGPU_DEVICE                   Dev = (PGPU_DEVICE)hAdapter;
  IN_CONST_PDXGKARG_RESUMECONTEXT A = pResumeContext;
  RKG_GROUP                    *G;
  PCSTR                         What;
  BOOLEAN                       Known;
  BOOLEAN                       WrongDev;
  HANDLE                        Rt;

  if (Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejResAdapter, "resume context: null adapter")) {
      GpuLog('W', "hwq: resume context: hAdapter is NULL, arg %p -> STATUS_NOT_IMPLEMENTED", A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESUMECONTEXT, STATUS_INVALID_PARAMETER);
  }
  if (A == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejResArg, "resume context: null argument")) {
      GpuLog('W', "hwq: resume context on adapter %p: argument is NULL -> STATUS_NOT_IMPLEMENTED", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESUMECONTEXT, STATUS_INVALID_PARAMETER);
  }
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_RESUMECONTEXT);
  G = RkgHwGroupFromContext(A->hContext, Dev, &What, &Known, &WrongDev, &Rt);   // 恢复不报中断，Rt 不用
  if (!Known) {
    if (WrongDev) {
      if (RkgHwqRejectGate(&RkgHwqRejResWrongDev, "resume context: context belongs to another adapter")) {
        GpuLog('W', "hwq: resume context on adapter %p: handle %p is %s -> STATUS_NOT_IMPLEMENTED", Dev, A->hContext,
               What);
      }
    } else if (RkgHwqRejectGate(&RkgHwqRejResCtx, "resume context: bad context handle")) {
      GpuLog('W', "hwq: resume context on adapter %p: handle %p is not a live context of this adapter -> STATUS_NOT_IMPLEMENTED",
             Dev, A->hContext);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESUMECONTEXT, STATUS_INVALID_PARAMETER);
  }
  if (G == NULL) {
    if (InterlockedIncrement(&RkgHwqResNoGroup) == 1) {
      GpuLog('I', "hwq: resume context %p (%s, no WDDM group: system / GDI context): nothing to resume -> STATUS_SUCCESS",
             A->hContext, What);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESUMECONTEXT, STATUS_SUCCESS);
  }
  return RkgHwqDdiReturn(RKG_HWDDI_RESUMECONTEXT, RkgGroupResumeContext(RkgEng(Dev), G));
}

// 挂起确认后的完成中断（调度线程，持 HwGate 共享与 SchedLock）：带建上下文时系统给的运行时句柄与挂起栅栏
// [SDK: shared/d3dkmddi.h 的 DXGKARGCB_NOTIFY_INTERRUPT_DATA]，走 RkgNotifyInterrupt 的同步例程（与进度栅栏上报同一口径）。
// 系统在中断级解析这个句柄，句柄不对时访问非法地址，整机复位而且来不及落盘日志。因此前两次报之前先写一行、落盘一次：
// 出事时日志文件停在这一行。落盘在锁内做：只写已打开的日志文件，只拿日志文件的互斥体与日志环的自旋锁，
// 持这两把锁时不再拿别的锁，所以锁序不变；每次驱动加载最多两次，持锁多出的时间是两次写文件。
// 门控把它压住时返回 GATED：这一笔按组编号记进待补报表，ResumeHwEngine 关窗之后由
// RkgHwqWinReplaySusp 补报；送出去或按计划不报时清掉那一格。调用方持 SchedLock（待补报表的读写只在它下）。
static LONG RkgHwqSuspReports;       // 报出的次数
static LONG RkgHwqSuspNotReported;   // 判定为不报的次数（RkgHwqSuspendReportPlan 返回 SEND 以外的值）
static LONG RkgHwqSuspGated;         // 引擎复位窗口压住的次数
#define RKG_HWQ_SUSP_PERSIST_REPORTS 2

_Use_decl_annotations_
ULONG
RkgHwqReportSuspendCompleted (PGPU_DEVICE Dev, HANDLE hRtContext, HANDLE hDrvContext, ULONG64 Fence, ULONG Destroyed,
                              ULONG Group)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;
  uint32_t                        Plan;
  LONG                            Nth;

  if (Dev == NULL) {
    RkgHwqWinSuspMark(Group, FALSE);
    return RKG_HWQ_SUSP_OUT_SKIPPED;
  }
  Plan = RkgHwqSuspendReportPlan((uint64_t)(ULONG_PTR)hRtContext, (uint64_t)(ULONG_PTR)hDrvContext, Destroyed);
  if (Plan != RKG_HWQ_SUSP_RPT_SEND) {
    Nth = InterlockedIncrement(&RkgHwqSuspNotReported);
    GpuLog((Plan == RKG_HWQ_SUSP_RPT_DESTROYED) ? 'W' : 'E', "hwq: suspend context %p (group %u, rt %p, fence %llu): %s; "
           "SUSPEND_CONTEXT_COMPLETED not reported, the OS timeout detection finishes this suspend (not reported #%ld)",
           hDrvContext, Group, hRtContext, Fence, RkgHwqSuspendReportName(Plan), Nth);
    RkgHwqWinSuspMark(Group, FALSE);
    return RKG_HWQ_SUSP_OUT_SKIPPED;
  }
  Nth = InterlockedIncrement(&RkgHwqSuspReports);
  if (Nth <= RKG_HWQ_SUSP_PERSIST_REPORTS) {
    GpuLog('I', "hwq: suspend context %p (group %u): reporting SUSPEND_CONTEXT_COMPLETED with the runtime handle %p, fence %llu "
           "(report #%ld, log persisted before the report)", hDrvContext, Group, hRtContext, Fence, Nth);
    GpuLogPersistIfOpen();
  }
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_SUSPEND_CONTEXT_COMPLETED;
  D.SuspendContextCompleted.hContext = hRtContext;
  D.SuspendContextCompleted.ContextSuspendFence = Fence;
  if (!RkgNotifyInterrupt(Dev, &D)) {
    // 没送出去：被引擎复位窗口压住（门控已写原因行），或同步例程失败（report.c 已写 'E'）。两种都按待补报处理：压住的由
    // RkgHwEngine 的补报送出，失败的补报一次也不比丢掉这次挂起差（系统对同值的迟到上报静默忽略）。第一次单独写一行，
    // 之后只计数。
    Nth = InterlockedIncrement(&RkgHwqSuspGated);
    if (Nth == 1) {
      GpuLog('W', "hwq: suspend context %p (group %u, rt %p, fence %llu): SUSPEND_CONTEXT_COMPLETED not sent: held by the "
             "engine reset window (the gate line before) or the sync routine failed (the line before); the group is marked "
             "and it is replayed when ResumeHwEngine closes the window (first such report; later ones are only counted)",
             hDrvContext, Group, hRtContext, Fence);
    }
    RkgHwqWinSuspMark(Group, TRUE);
    return RKG_HWQ_SUSP_OUT_GATED;
  }
  RkgHwqWinSuspMark(Group, FALSE);
  return RKG_HWQ_SUSP_OUT_SENT;
}

// ---- 引擎复位与恢复（两个 DDI 的入口；复位核心复用 engreset.c 的 RkgEngineResetRun，作废回调在本文件） -------------------
// 入参与回调 [SDK: shared/d3dkmddi.h 的 DXGKDDI_RESETHWENGINE、DXGK_INVALIDATEHWCONTEXTFLAGS、
// DXGKARGCB_INVALIDATEHWCONTEXT 与 DXGKDDI_RESUMEHWENGINE]，回调表 [SDK: km/dispmprt.h]。步骤、锁序、超时与失败条件全部沿用单引擎
// 复位（docs/kmd/recovery/engine-reset/），本文件只加两件硬件调度特有的事：
//   1. 终止完受害组之后，对其中带硬件上下文的组调 DxgkCbInvalidateHwContext——主因组不带连带位，旁观者（终止时判为
//      没有未完成作业、只带保留项）带连带位；
//   2. ResumeHwEngine 判过之后唤醒调度线程，让其余上下文按槽位调度继续跑。
static LONG RkgHwqResetHwNullAdapter; // ResetHwEngine：hAdapter == NULL
static LONG RkgHwqResetHwNullArg;     // ResetHwEngine：入参为空
static LONG RkgHwqResetHwBadNode;     // ResetHwEngine：节点或引擎序不是 0
static LONG RkgHwqResumeHwNullAdapter; // ResumeHwEngine：hAdapter == NULL
static LONG RkgHwqResumeHwNullArg;    // ResumeHwEngine：入参为空
static LONG RkgHwqResumeHwBadNode;    // ResumeHwEngine：节点或引擎序不是 0
static LONG RkgHwqResetHwNoHwSch;     // ResetHwEngine：引擎没声明硬件调度（槽位本不该挂表）
static LONG RkgHwqResumeHwNoHwSch;    // ResumeHwEngine：同上
static LONG RkgHwqInvalidateNoCb;     // 回调表里没有这一项的次数（老系统）
static LONG RkgHwqResumeHwFails[RKG_HWQ_RESUME_R_PING + 1u]; // ResumeHwEngine：按具体失败原因分别计数

// 两个 DDI 共用的节点核对。节点 0、引擎序 0 是唯一合法的组合（单节点单引擎）；其余按参数无效拒。
static BOOLEAN
RkgHwqHwEngineNodeOk (PGPU_DEVICE Dev, ULONG Node, ULONG Engine, volatile LONG *Seen, PCSTR What)
{
  if (Node == 0 && Engine == 0) {
    return TRUE;
  }
  if (RkgHwqRejectGate(Seen, What)) {
    GpuLog('W', "hwq: %s on adapter %p: node %u engine %u (single node 0, engine 0); request rejected", What, Dev,
           Node, Engine);
  }
  return FALSE;
}

// ResumeHwEngine 的失败出口：一行 'W' 写清对象、字段与取值，返回 STATUS_NOT_IMPLEMENTED 让系统整卡复位（5154 包装接受该值）。
static NTSTATUS
RkgHwqResumeHwFailed (PRKG_ENGINE Eng, PGPU_DEVICE Dev, ULONG Reason)
{
  LONG Nth = InterlockedIncrement(&RkgHwqResumeHwFails[Reason]);
  uint32_t Action = RkgHwqRejectAction((uint32_t)Nth);

  if (Action == RKG_HWQ_REJECT_FIRST) {
    GpuLog('W', "hwq: resume hw engine on adapter %p: %s (engine state %ld, HwState %s, HwOn %u, faulted %ld reason %u, "
           "Tdr.Active %ld) -> STATUS_NOT_IMPLEMENTED: escalate to adapter reset", Dev, RkgHwqResumeReasonName(Reason),
           (Eng != NULL) ? Eng->State : 0, GpuStateName((Dev != NULL) ? Dev->HwState : 0), (Dev != NULL) ? Dev->HwOn : 0u,
           (Eng != NULL) ? Eng->Faulted : 0, (Eng != NULL) ? Eng->FaultReason : 0u, (Eng != NULL) ? Eng->Tdr.Active : 0);
  } else if (Action == RKG_HWQ_REJECT_PERIODIC) {
    GpuLog('D', "hwq: resume hw engine: same failure again, %ld times (%s)", Nth, RkgHwqResumeReasonName(Reason));
  }
  return RkgHwqDdiReturn(RKG_HWDDI_RESUMEHWENGINE, STATUS_UNSUCCESSFUL);
}

// DXGKDDI_RESETHWENGINE（PASSIVE）。节点 0 的引擎复位：1～11 步与 ResetEngine 同一段（终止出错的组、清退役表、
// LastAborted 计数、唤醒调度线程），随后作废受影响的硬件上下文。核心返回失败时不调回调：系统接着做整卡复位，会作废全部上下文。
// 判死原因是 ping 超时或 CSG 应答超时的引擎不再交核心（这两条原因下固件不应答 PING 与 TERMINATE 的 ack，核心恒返回失败，
// 系统整卡复位之后不再调 RestartFromTimeout，开发板实测两次都是这样、之后关机卡住），改由 RkgHwqResetHwSelf 在本 DDI 内
// 跑与整卡同一份复位步骤，返回成功。

// 自行复位时受影响组的快照容量。超出只计数：那些组的硬件上下文不作废，系统在 ResumeHwEngine 之前不向它们提交，
// 它们死组上的提交按现有规则带错退役并照序推进栅栏。
#define RKG_HWQ_RESETHW_SELF_CAP 32u

// ---- 引擎复位 DDI 的逐步进度与等待上限（步骤表与判定是 hwq_calc.c 的纯函数，规则见 hwq_calc.h） -------------------------
// 进度行只在前 RKG_HWQ_RSTEP_LOG_ROUNDS 轮 ResetHwEngine（及其后的 ResumeHwEngine）里写；失败与超限每一步只写第一次，
// 之后只计数。每写一行就叫醒落盘线程（不等文件）：整机停住时文件里留下停在哪一步。两个 DDI 由系统串行调用
// [SDK: shared/d3dkmddi.h 的 DXGKDDI_RESETHWENGINE]，轮次与计数不加锁。
static LONG RkgHwqRStepRound;                          // ResetHwEngine 的轮次（1 起）
static LONG RkgHwqRStepBad[RKG_HWQ_RSTEP_COUNT];      // 每一步失败或超限的次数

// 一步做完之后调：按纯函数判去向，写进度或原因行，回去向（RKG_HWQ_RSTEP_NEXT / FAIL）。T0 是这一步开始的时刻
// （GpuNowUs），Detail 是这一步读到的值（可为 ""）。
static uint32_t
RkgHwqRStepNote (ULONG Step, uint32_t Status, ULONG64 T0, PCSTR Detail)
{
  RKG_HWQ_RSTEP_PLAN P;
  ULONG64            Us = GpuNowUs() - T0;
  LONG               Round = RkgHwqRStepRound;
  LONG               Nth;

  RtlZeroMemory(&P, sizeof(P));
  (VOID)RkgHwqResetStepPlan(Step, Status, Us, &P);
  if (P.Action == RKG_HWQ_RSTEP_FAIL || P.Reason == RKG_HWQ_RSTEP_R_OVERRUN) {
    Nth = (Step < RKG_HWQ_RSTEP_COUNT) ? InterlockedIncrement(&RkgHwqRStepBad[Step]) : 1;
    if (Nth == 1) {
      GpuLog((P.Action == RKG_HWQ_RSTEP_FAIL) ? 'E' : 'W', "hwq: engine reset round %ld step %lu (%s, waits on %s): %llu us, "
             "limit %u ms%s%s: %s; later occurrences of this step are only counted", Round, Step, RkgHwqResetStepName(Step),
             RkgHwqResetStepWaitName(Step), Us, P.LimitMs, (Detail[0] != '\0') ? ", " : "", Detail,
             RkgHwqResetStepReasonName(P.Reason));
    }
  } else if (Round >= 1 && Round <= (LONG)RKG_HWQ_RSTEP_LOG_ROUNDS) {
    GpuLog('I', "hwq: engine reset round %ld step %lu (%s): done in %llu us (limit %u ms)%s%s", Round, Step,
           RkgHwqResetStepName(Step), Us, P.LimitMs, (Detail[0] != '\0') ? ", " : "", Detail);
  }
  (VOID)GpuLogPersistAsync();
  return P.Action;
}

// HwGate 独占，限时 LimitMs。ERESOURCE 的独占获取不带超时：每 1 ms 试一次不等待的获取，到上限仍无法获得返回 FALSE（此时
// 已离开临界区）。拿到时与 RkgHwGateExclusive 等价，用 RkgHwGateRelease 释放。PASSIVE。
static BOOLEAN
RkgHwqGateExclusiveBounded (PRKG_ENGINE Eng, ULONG LimitMs)
{
  ULONG64 T0 = GpuNowUs();

  KeEnterCriticalRegion();
  for (;;) {
    if (ExAcquireResourceExclusiveLite(&Eng->HwGate, FALSE)) {
      return TRUE;
    }
    if (GpuNowUs() - T0 >= (ULONG64)LimitMs * 1000u) {
      KeLeaveCriticalRegion();
      return FALSE;
    }
    GpuSleepMs(1);
  }
}

// 无法获得 HwGate 时的读数：等门的线程数、调度线程停在哪一步与停了多久（RKG_SCHED_PHASE_*）。
static VOID
RkgHwqGateDetail (PRKG_ENGINE Eng, PCHAR Buf, size_t Cb)
{
  ULONG64 PhaseAt = (ULONG64)InterlockedCompareExchange64(&Eng->SchedPhaseAt, 0, 0);
  ULONG64 Now = GpuNow100ns();

  (VOID)RtlStringCbPrintfA(Buf, Cb, "HwGate not acquired: shared waiters %lu, exclusive waiters %lu, scheduler phase %ld "
                           "for %llu us (woke why 0x%lx)", ExGetSharedWaiterCount(&Eng->HwGate),
                           ExGetExclusiveWaiterCount(&Eng->HwGate), InterlockedCompareExchange(&Eng->SchedPhase, 0, 0),
                           (PhaseAt != 0 && Now > PhaseAt) ? (Now - PhaseAt) / 10u : 0ull,
                           (ULONG)InterlockedCompareExchange(&Eng->SchedWokeWhy, 0, 0));
}

// ping 超时或 CSG 应答超时判死的引擎在本 DDI 内自行复位（计划是纯函数 RkgHwqResetHwSelfPlan，调用方先判过）。
// 单引擎复位核心（engreset.c 的 RkgEngineResetRun）对判死引擎一律返回失败：它要先 PING 固件（100 ms）、再对受害组发 TERMINATE 等 ack
// （100 ms），固件已判无响应时两步都等不到；系统对失败的反应是升级整卡复位，而硬件调度下两次注入的整卡复位完成
// 之后系统都没有再调 RestartFromTimeout（开发板实测：ResetFromTimeout 之后内核日志只剩 load 与 vsync 行，系统清理
// 期的第一笔分页一直没送到驱动），随后关机卡住。
// 这里照 RkgResetRun ①～⑧的骨架做同一份复位（ResetFromTimeout 同款，不取 CtlLock：HwGate 独占在本函数手里，
// 取 CtlLock 会与慢复位的次序反序）：
//   快照：带硬件上下文、复位前还不是 DEAD / TERMINATED 的组。这一轮会经 pre-reset 把在槽与不在槽的 CREATED /
//         SUSPENDED 组全部终止（group.c 的 RkgSchedTerminateAllLocked，Reset = TRUE），它们全部是 WDK 说明页说的
//         "受引擎复位影响的运行上下文" [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md]，都要作废。主因与连带位的判定和
//         终止路径同一条：复位前已置 Timedout / Fatal 的组是主因，认不出时一律按主因。
//   ① RESETTING、停看门狗、HwGate 独占、JOB/MMU 屏蔽 0（HwState 不是 FW_RUNNING 时按 ResetFromTimeout 同款只做簿记）；
//   ②～⑦ RkgResetSteps（与整卡 TDR 同一份；原因取判死原因，pre-reset 对 ping 超时与 MCU 页错误不发 TERMINATE，
//         对 CSG 应答超时只跳过记了账的那几个槽）；
//   ⑧ 屏蔽恢复、计数、READY、看门狗；判死标志由复位取代（与 reset.c 同款）；RkgRetireEngineReset 清退役表、
//      撤抢占（单引擎复位核心第 9 步同一份，LastAborted 取驱动的最后提交值——系统也把节点的最后完成置到它）。
// 组的硬件上下文作废在调用者的共用段做（HwGate 已放，与现有路径同序）。返回 STATUS_SUCCESS 并经 *VicCount 带回快照数；
// 复位失败（引擎进 LOST）时返回 STATUS_UNSUCCESSFUL 交系统整卡复位。PASSIVE；本 DDI 与提交类 DDI 一级同步，系统保证
// 不与 SubmitCommand / BuildPagingBuffer 并发 [SDK: shared/d3dkmddi.h 的 DXGKDDI_RESETHWENGINE]。
static NTSTATUS
RkgHwqResetHwSelf (PGPU_DEVICE Dev, PRKG_ENGINE Eng, RKG_ER_VICTIM_OUT *Vic, ULONG VicCap, PULONG VicCount)
{
  PLIST_ENTRY E;
  ULONG64     T0;
  ULONG64     TStep;
  ULONG       Stage = 0, HardReset = 0, N = 0, Over = 0, NoCtx = 0;
  BOOLEAN     Failed;
  BOOLEAN     CulpritKnown = FALSE;
  LONG        SavedState;
  CHAR        Detail[160];

  *VicCount = 0;
  T0 = GpuNowUs();
  // HwGate 独占限时：无法获得说明有持门的路径停住了，再等会越过 TdrDdiDelay（0x116）；按失败返回交系统整卡复位。
  // 此时还没有改任何状态（State 仍是 READY，看门狗仍在）。
  if (!RkgHwqGateExclusiveBounded(Eng, RKG_HWQ_RESET_GATE_MS)) {
    RkgHwqGateDetail(Eng, Detail, sizeof(Detail));
    (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_GATE, RKG_HWQ_RSTEP_ST_TIMEOUT, T0, Detail);
    return STATUS_UNSUCCESSFUL;
  }
  (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_GATE, RKG_HWQ_RSTEP_ST_OK, T0, "");
  RkgWatchdogStop(Eng);
  SavedState = InterlockedCompareExchange(&Eng->State, RKGPU_ENGINE_RESETTING, RKGPU_ENGINE_READY);
  if (SavedState != RKGPU_ENGINE_READY) {
    // 计划判过 READY；State 只会被持 HwGate 的路径改，独占已到手，这里只是防御
    GpuLog('W', "hwq: reset hw engine node 0: engine state %ld (not READY) when the self reset took the gate, HwState %s: "
           "nothing to reset -> STATUS_UNSUCCESSFUL", SavedState, GpuStateName(Dev->HwState));
    RkgHwGateRelease(Eng);
    return STATUS_UNSUCCESSFUL;
  }
  if (Dev->HwOn && Dev->HwState == RK3588GPU_HW_FW_RUNNING) {
    Failed = FALSE;
    GpuSetMask(Dev, RK3588GPU_IRQ_JOB, 0);
    GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0);
  } else {
    Failed = TRUE;                                   // 与 ResetFromTimeout 同款：不访问硬件，簿记步骤，返回失败交整卡复位
    GpuLog('W', "hwq: reset hw engine node 0: engine READY but HwState %s: interrupt masks left alone, the self reset "
           "takes the LOST path", GpuStateName(Dev->HwState));
  }
  // 快照受影响组：HwGate 已独占、State 已是 RESETTING，调度线程不再改组状态。第一遍认主因，第二遍填表。
  // 第一遍不跳过 TERMINATED：驱动先杀（超时/作业出错）的组已 TERMINATED、带 PendInvalidate 等本次作废，是真凶；
  // 漏掉它会把其余正常组按主因标成 collateral 0。
  RkgLockAcquire(&Eng->SchedLock);
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    if (G->State == RKG_GROUP_DEAD) {
      continue;
    }
    if (RkgErCulpritMark((G->Timedout != FALSE) ? 1u : 0u, (G->Fatal != FALSE) ? 1u : 0u, G->FatalQueues,
                         (G->PendInvalidate != 0) ? 1u : 0u) != 0) {
      CulpritKnown = TRUE;
      break;
    }
  }
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
    BOOLEAN    Bad;

    if (G->State == RKG_GROUP_DEAD || G->State == RKG_GROUP_TERMINATED) {
      continue;
    }
    if (G->hHwContext == NULL) {
      NoCtx++;
      continue;
    }
    Bad = (BOOLEAN)((G->Timedout != FALSE) || (G->Fatal != FALSE) || (G->FatalQueues != 0));
    if (N < VicCap) {
      Vic[N].Group = G->Handle;
      Vic[N].Innocent = (!Bad && CulpritKnown) ? 1u : 0u;
      Vic[N].hHwContext = G->hHwContext;
      N++;
    } else {
      Over++;
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  *VicCount = N;
  if (NoCtx != 0) {
    GpuLog('I', "hwq: reset hw engine node 0: %lu live group(s) without a hw context (legacy or bookkeeping-only), nothing "
           "to invalidate for them", NoCtx);
  }
  if (Over != 0) {
    GpuLog('W', "hwq: reset hw engine node 0: %lu more group(s) with a hw context over the snapshot cap %u: their contexts "
           "are not invalidated, the OS keeps them from submitting until ResumeHwEngine", Over, RKG_HWQ_RESETHW_SELF_CAP);
  }
  // ②～⑦：硬件步骤一次做完（reset.c，与整卡 TDR 同一份）；软复位失败补一次 CRU 硬复位再重试（ResetFromTimeout 同款）。
  // 里面每个等待各自限时，超时由 fw.c、iface.c 写原因行并使本步失败（引擎进 LOST，下面返回失败）。
  TStep = GpuNowUs();
  Failed = RkgResetSteps(Eng, Eng->FaultReason, Failed, TRUE, &Stage, &HardReset, &Failed);
  (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "stage %lu, hard reset %lu, HwState %s, MCU_STATUS %lu", Stage, HardReset,
                           GpuStateName(Dev->HwState), Dev->McuStatus);
  (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_HW, Failed ? RKG_HWQ_RSTEP_ST_ERROR : RKG_HWQ_RSTEP_ST_OK, TStep, Detail);
  // ⑧ + 收尾（复位取代 fault 状态——成功 = 引擎全新；失败 = LOST）
  if (InterlockedExchange(&Eng->Faulted, 0) != 0) {
    GpuLog('I', "hwq: reset hw engine node 0: engine fault flag cleared by the self reset");
  }
  if (!Failed) {
    GpuSetMasks(Dev, GPU_INTERRUPTS_MASK, 0x1u, JOB_INT_ALL);
    InterlockedIncrement64(&Eng->ResetCount);
  } else if (Dev->HwOn && Dev->HwState != RK3588GPU_HW_BROKEN) {
    GpuSetMask(Dev, RK3588GPU_IRQ_JOB, 0);
    GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0);
  }
  Eng->LastResetReason = Eng->FaultReason;
  (VOID)InterlockedCompareExchange(&Eng->State, Failed ? RKGPU_ENGINE_LOST : RKGPU_ENGINE_READY, RKGPU_ENGINE_RESETTING);
  if (!Failed) {
    RkgWatchdogStart(Eng);
  }
  RkgRetireEngineReset(Dev, (UINT)InterlockedCompareExchange(&Dev->LastSubmittedFenceId, 0, 0));
  RkgHwGateRelease(Eng);
  if (!Failed) {
    GpuLog('W', "hwq: reset hw engine node 0: engine faulted (reason %u): the driver reset it inside the DDI in %llu us "
           "(stage %u, hard reset %u): %lu live group(s) affected, %lu hw context(s) to invalidate; engine READY, the OS "
           "resumes with ResumeHwEngine", Eng->FaultReason, GpuNowUs() - T0, Stage, HardReset, N + NoCtx + Over, N);
    RkgEngineWake(Eng, RKG_WAKE_SUBMIT);
    return STATUS_SUCCESS;
  }
  GpuLog('E', "hwq: reset hw engine node 0: self reset failed (stage %u, hard reset %u): engine LOST -> "
         "STATUS_UNSUCCESSFUL, escalate to adapter reset", Stage, HardReset);
  RkgEngineWake(Eng, RKG_WAKE_SUBMIT);
  return STATUS_UNSUCCESSFUL;
}

// 作废成功之后清组的"待作废"标记（SchedLock 短临界区）。按组号与上下文句柄认组：拿到句柄再清，
// 组已销毁（DestroyContext 摘链）时找不到——标记随组一起没了，不用补。作废失败时不清：ResetHwEngine 整体回
// 失败交整卡复位，标记留着，之后一轮复位再试。
static VOID
RkgHwqGroupInvalidateDone (PRKG_ENGINE Eng, ULONG Handle, HANDLE hHwContext)
{
  PLIST_ENTRY E;

  RkgLockAcquire(&Eng->SchedLock);
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    if (G->Handle == Handle && G->hHwContext == hHwContext && G->PendInvalidate != 0) {
      G->PendInvalidate = 0;
      G->Timedout = FALSE;
      G->Fatal = FALSE;
      G->FatalQueues = 0u;
      if (G->State == RKG_GROUP_TERMINATED) {
        G->State = RKG_GROUP_DEAD;                   // 已作废的僵尸组不再算坏组（engreset.c 的 OtherBad 单罪犯保护）
      }
      break;
    }
  }
  RkgLockRelease(&Eng->SchedLock);
}

// 结算暂扣表：ResetHwEngine 拿到作废结果之后、开复位窗口之前调；复位核心失败提前返回时也调，那时 N 为 0。表空时只取放
// 一次 SchedLock。Vic / Inv 是这一轮受害项的组号与作废结果（RKG_HWQ_HOLD_INV_*），表里不在其中的组按"没有作废结果"
// 处理：组仍带"待作废"标记（这一轮取受害表之后才被杀）时留在表里等下一次 ResetHwEngine，否则补写。补写之前取
// SchedLock 核对组仍在册、队列号上仍是暂扣时那一条队列且没拆：拆队列在 SchedLock 下置 Dead 并当场补写这条队列的格
// （RkgHwqHoldReleaseQueueLocked），DestroyHwQueue 返回之前系统不回收栅栏，所以核对通过时记下的写地址仍然可写。每一格
// 写一行：丢弃、补写、不写或留下，带作业数、暂扣时与此刻栅栏内存里的值（丢弃时看系统了结有没有已经写到）。PASSIVE，
// 调用方不持驱动锁。
static VOID
RkgHwqHoldSettle (PGPU_DEVICE Dev, PRKG_ENGINE Eng, const RKG_ER_VICTIM_OUT *Vic, const UCHAR *Inv, ULONG N)
{
  PLIST_ENTRY       E;
  ULONG             i, k;

  RkgLockAcquire(&Eng->SchedLock);
  for (k = 0; k < RKG_HWQ_HOLD_SLOTS; k++) {
    RKG_HWQ_HOLD_SLOT S = RkgHwqHoldTab[k];
    uint32_t Outcome = RKG_HWQ_HOLD_INV_NONE;
    uint32_t Reason = RKG_HWQ_HOLD_R_OK;
    uint32_t Alive = 0u;
    uint32_t Waits = 0u;
    uint32_t Action;
    ULONG64  Now = 0;

    if (S.Group == 0u) {
      continue;
    }
    for (i = 0; i < N; i++) {
      if (Vic[i].Group == S.Group) {
        Outcome = Inv[i];
        break;
      }
    }
    for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
      RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

      if (G->Handle == S.Group) {
        RKG_QUEUE *Q = (S.Cs < G->QueueCount) ? G->Queues[S.Cs] : NULL;

        Alive = (Q != NULL && (uint64_t)(ULONG_PTR)Q == S.Queue && !Q->Dead) ? 1u : 0u;
        Waits = (G->PendInvalidate != 0 && G->hHwContext != NULL) ? 1u : 0u;
        break;
      }
    }
    Action = RkgHwqHoldSettlePlan(Outcome, Alive, Waits, &Reason);
    if (Alive != 0u) {
      Now = RkgHwqFencePeek((PVOID)(ULONG_PTR)S.Va);   // 队列已拆时不读：地址可能已被系统回收
    }
    if (Action != RKG_HWQ_HOLD_KEEP) {
      RtlZeroMemory(&RkgHwqHoldTab[k], sizeof(RkgHwqHoldTab[k]));
    }
    if (Action == RKG_HWQ_HOLD_WRITE_BACK) {
      (VOID)RkgHwqProgressSignal(Dev, (PVOID)(ULONG_PTR)S.Va, S.Value, (NTSTATUS)S.Error);
    }
    GpuLog('W', "hwq: reset hw engine: group %u cs %u progress fence at %p: held value %llu (%u job(s), fence memory %llu "
           "when held, %llu before settling) %s: %s", S.Group, S.Cs, (PVOID)(ULONG_PTR)S.Va, S.Value, S.Jobs, S.First, Now,
           RkgHwqHoldSettleName(Action), RkgHwqHoldReasonName(Reason));
  }
  RkgLockRelease(&Eng->SchedLock);
}

NTSTATUS APIENTRY RkgDxgkResetHwEngine (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_RESETHWENGINE pResetHwEngine)
{
  PGPU_DEVICE                   Dev = (PGPU_DEVICE)hAdapter;
  INOUT_PDXGKARG_RESETHWENGINE  A = pResetHwEngine;
  PRKG_ENGINE                   Eng;
  RKG_ER_VICTIM_OUT             Vic[RKG_HWQ_RESETHW_SELF_CAP];
  uint32_t                      Src[RKG_HWQ_RESETHW_SELF_CAP];   // 每个受害项的复位来源（RKG_HWQ_RESET_SRC_*，0 = 本次复位终止）
  UCHAR                         Inv[RKG_HWQ_RESETHW_SELF_CAP];   // 每个受害项的作废结果（RKG_HWQ_HOLD_INV_*），结算暂扣表用
  RKG_HWQ_INV_PLAN              Plan;
  DXGKARGCB_INVALIDATEHWCONTEXT Cb;
  RKG_HWQ_HANG_REPORT           Hang;
  PLIST_ENTRY                   E;
  ULONG                         VicN = 0;
  ULONG                         PendN = 0, OverN = 0;
  ULONG                         i, Invalidated = 0, Bad = 0;
  NTSTATUS                      St;
  NTSTATUS                      ResetSt;             // 复位核心（或自行复位）的结果；作废循环把 St 当回调结果复用，这里留一份
  ULONG64                       TStep;
  LONG                          Round;
  BOOLEAN                       Self;
  CHAR                          Detail[96];

  if (Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqResetHwNullAdapter, "reset hw engine: null adapter")) {
      GpuLog('W', "hwq: reset hw engine: hAdapter is NULL, arg %p -> STATUS_INVALID_PARAMETER", A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESETHWENGINE, STATUS_INVALID_PARAMETER);
  }
  if (A == NULL) {
    if (RkgHwqRejectGate(&RkgHwqResetHwNullArg, "reset hw engine: null argument")) {
      GpuLog('W', "hwq: reset hw engine on adapter %p: argument is NULL -> STATUS_INVALID_PARAMETER", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESETHWENGINE, STATUS_INVALID_PARAMETER);
  }
  Eng = RkgEng(Dev);
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_RESETHWENGINE);
  if (!RkgHwqHwEngineNodeOk(Dev, A->NodeOrdinal, A->EngineOrdinal, &RkgHwqResetHwBadNode, "reset hw engine")) {
    return RkgHwqDdiReturn(RKG_HWDDI_RESETHWENGINE, STATUS_INVALID_PARAMETER);
  }
  if (Eng == NULL || Eng->HwSchActive == 0) {
    if (InterlockedIncrement(&RkgHwqResetHwNoHwSch) == 1) {
      GpuLog('W', "hwq: reset hw engine on adapter %p: hardware scheduling not declared (field HwSchActive 0); the slot should "
             "not be hooked -> STATUS_UNSUCCESSFUL", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESETHWENGINE, STATUS_UNSUCCESSFUL);
  }
  // 先取各硬件队列的栅栏现场并判定停滞队列（现场变了才写全表，相同只计数），再把留在无组队列栅栏里的静默档推进值换成
  // 真实值：系统判引擎挂住而驱动没有未完成的提交时，它等的值往往就压在推进值底下，或者是一笔驱动手里已经没有的提交。
  // 复位核心之前做，现场还没被终止组改动。
  RkgHwqResetHwEngineFences(Eng, "ResetHwEngine", &Hang);
  RtlZeroMemory(Vic, sizeof(Vic));
  RtlZeroMemory(Src, sizeof(Src));                   // 复位核心与自行复位填的受害项都是本次复位终止的组
  RtlZeroMemory(Inv, sizeof(Inv));
  // 新的一轮：之后每一步的进度行与超限行都带这个轮次（RkgHwqRStepNote）。
  Round = InterlockedIncrement(&RkgHwqRStepRound);
  if (Round <= (LONG)RKG_HWQ_RSTEP_LOG_ROUNDS) {
    GpuLog('I', "hwq: engine reset round %ld: ResetHwEngine node %u engine %u entered; each step below writes one progress "
           "line in the first %u rounds (failures and overruns always)", Round, A->NodeOrdinal, A->EngineOrdinal,
           RKG_HWQ_RSTEP_LOG_ROUNDS);
  }
  // 判死原因是 ping 超时或 CSG 应答超时的引擎由 RkgHwqResetHwSelf 在本 DDI 内复位（计划是纯函数，规则见 hwq.h）；
  // 其余按现有规则交核心。
  Self = (BOOLEAN)(RkgHwqResetHwSelfPlan((Eng->State == RKGPU_ENGINE_READY) ? 1u : 0u, (Eng->Tdr.Active != 0) ? 1u : 0u,
                                         (Eng->Faulted != 0) ? 1u : 0u, Eng->FaultReason,
                                         RKGPU_RESET_PING_TIMEOUT, RKGPU_RESET_CSG_ACK_TIMEOUT) == RKG_HWQ_RESETHW_SELF);
  if (Self) {
    St = RkgHwqResetHwSelf(Dev, Eng, Vic, (ULONG)RTL_NUMBER_OF(Vic), &VicN);   // 两步的进度行在函数里写
  } else {
    TStep = GpuNowUs();
    St = RkgEngineResetRun(Dev, 0, 0, NULL, Vic, (ULONG)RTL_NUMBER_OF(Vic), &VicN);
    (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "status 0x%08x, %lu victim(s)", St, VicN);
    (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_CORE, NT_SUCCESS(St) ? RKG_HWQ_RSTEP_ST_OK : RKG_HWQ_RSTEP_ST_ERROR, TStep, Detail);
  }
  ResetSt = St;
  // 核心失败时也照样往下走：先把驱动杀掉的组作废掉，再把失败交回去（返回点在下面的作废与结算之后）。系统随后做的整卡
  // 复位同样是一次复位，被它收掉的组所在设备一样要标成出错；跳过作废时整卡复位之后那个应用读到的仍是
  // hr=0x00000000 name=ok（开发板实测：两个应用各挂一次，只有一个拿到 device_reset）。本片的注入就是开关 EngineReset = 0，
  // 它让核心直接回失败、每一次挂死都升级成整卡复位；而整卡复位之后不会再来一次 ResetHwEngine，不在这里作废就等于
  // 让两组的硬件上下文一直等到进程销毁。
  TStep = GpuNowUs();
  // 驱动杀掉的组（作业超时、挂起超时、固件进展计时器、命令流致命异常等，原因见 killplan.h）带"待作废"标记（submit.c 的
  // RkgSchedKillReportLocked 置，判定是 RkgKillReportPlan）。它已 TERMINATED、
  // 没有未完成作业，进不了上面两条复位路径的受害组快照，开发板实测它的硬件上下文因此从来没被作废过：组 4185 被杀
  // 之后 75 s 里约 3480 笔提交被当场写栅栏丢弃，整段没有 ResetHwEngine、没有设备移除。这里把带标记的组补进快照、
  // 一律算主因（连带位 0）：WDK 约定本 DDI 要作废"受引擎复位影响的全部运行上下文"，系统把作废的上下文所在设备
  // 标成出错、不再提交，应用收到设备移除 [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md]。
  RkgLockAcquire(&Eng->SchedLock);
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);
    BOOLEAN    Dup = FALSE;

    if (G->PendInvalidate == 0 || G->hHwContext == NULL) {
      continue;
    }
    for (i = 0; i < VicN; i++) {                   // 防重：同一上下文已在核心的快照里时只补一次（正常到不了）
      if (Vic[i].hHwContext == G->hHwContext) {
        Dup = TRUE;
        break;
      }
    }
    if (Dup) {
      continue;
    }
    if (VicN < RKG_HWQ_RESETHW_SELF_CAP) {
      Vic[VicN].Group = G->Handle;
      Vic[VicN].Innocent = 0;
      Vic[VicN].hHwContext = G->hHwContext;
      Src[VicN] = RKG_HWQ_RESET_SRC_JOB_TIMEOUT;
      VicN++;
      PendN++;
    } else {
      OverN++;
    }
  }
  RkgLockRelease(&Eng->SchedLock);
  (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "%lu killed group(s) added, %lu over the cap", PendN, OverN);
  (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_PEND, RKG_HWQ_RSTEP_ST_OK, TStep, Detail);
  if (PendN != 0) {
    GpuLog('W', "hwq: reset hw engine node 0: %u group(s) killed by the driver (timeout or job error) wait for their hw context "
           "to be invalidated, added to the victim list as culprits", PendN);
  }
  if (OverN != 0) {
    GpuLog('E', "hwq: reset hw engine node 0: %u killed group(s) with a hw context over the victim cap %u: their contexts are "
           "not invalidated, their submissions keep being dropped until the adapter reset", OverN, RKG_HWQ_RESETHW_SELF_CAP);
  }
  // 逐个受害项判作废（纯函数 RkgHwqResetInvalidatePlan，规则见 hwq_calc.h）。受害表里只有已终止的组：复位核心与
  // 自行复位填的是这一次终止的组，上面补进的是作业超时杀掉的组。不论复位由谁触发，被终止的组都作废其上下文，系统
  // 随即把所在设备标成出错、不再向它提交 [SDK: nc-d3dkmddi-dxgkddi_resethwengine.md]。回调在 SchedLock 与 HwGate
  // 之外调（PASSIVE，系统的回调可能等待）。
  TStep = GpuNowUs();
  for (i = 0; i < VicN; i++) {
    RtlZeroMemory(&Plan, sizeof(Plan));
    Inv[i] = (UCHAR)RKG_HWQ_HOLD_INV_SKIPPED;        // 没有调回调时的结果；调了回调时下面按返回值记
    (VOID)RkgHwqResetInvalidatePlan(Src[i], 1u, (Vic[i].hHwContext != NULL) ? 1u : 0u, Vic[i].Innocent, &Plan);
    if (Plan.Action != RKG_HWQ_RESET_CTX_INVALIDATE) {
      GpuLog('W', "hwq: reset hw engine node 0: group %u (%s) not invalidated: %s", Vic[i].Group,
             RkgHwqResetSourceName(Src[i]), RkgHwqResetInvalidateReasonName(Plan.Reason));
      continue;
    }
    if (Dev->Iface.DxgkCbInvalidateHwContext == NULL) {
      if (InterlockedIncrement(&RkgHwqInvalidateNoCb) == 1) {
        GpuLog('E', "hwq: reset hw engine node 0: DxgkCbInvalidateHwContext is not in the callback table (group %u, hw context "
               "%p); the affected contexts cannot be invalidated -> STATUS_UNSUCCESSFUL", Vic[i].Group, Vic[i].hHwContext);
      }
      Bad++;
      continue;
    }
    RtlZeroMemory(&Cb, sizeof(Cb));
    Cb.hAdapter = Dev->DxgkDeviceHandle;
    Cb.hHwContext = Vic[i].hHwContext;
    Cb.Flags.CollateralDamage = Plan.Collateral;
    St = Dev->Iface.DxgkCbInvalidateHwContext(&Cb);
    Inv[i] = (UCHAR)(NT_SUCCESS(St) ? RKG_HWQ_HOLD_INV_OK : RKG_HWQ_HOLD_INV_FAILED);
    if (NT_SUCCESS(St)) {
      Invalidated++;
      RkgHwqGroupInvalidateDone(Eng, Vic[i].Group, Vic[i].hHwContext);   // 作废成功，清"待作废"标记
      GpuLog('I', "hwq: reset hw engine node 0: hw context %p (group %u, %s) %s -> STATUS_SUCCESS", Vic[i].hHwContext,
             Vic[i].Group, RkgHwqResetSourceName(Src[i]), RkgHwqResetInvalidateReasonName(Plan.Reason));
    } else {
      Bad++;
      GpuLog('E', "hwq: reset hw engine node 0: hw context %p (group %u) invalidate failed (collateral %u) -> 0x%08x; "
             "escalate to adapter reset", Vic[i].hHwContext, Vic[i].Group, Plan.Collateral, St);
    }
  }
  // 复位核心与杀组暂扣的进度栅栏：作废成功的组丢弃（系统了结时自己写），其余补写（取受害表之后才被杀的组留到下一次）。
  // 放在下面按失败返回与开复位窗口之前：失败返回时系统改走整卡复位，补写的值在它了结在途工作之前已在栅栏里；成功
  // 返回时窗口还没开，补写的完成中断仍然送出。
  if (!NT_SUCCESS(ResetSt)) {
    // 失败返回时系统改走整卡复位，了结在途工作时自己写进度栅栏，ResetFromTimeout 再丢弃全表：这里只让这一轮真作废成功
    // 的格丢弃，其余按"没有作废结果"处理（等整卡复位），免得在它了结之前先报完成。
    for (i = 0; i < VicN; i++) {
      if (Inv[i] != RKG_HWQ_HOLD_INV_OK) {
        Inv[i] = (UCHAR)RKG_HWQ_HOLD_INV_NONE;
      }
    }
  }
  RkgHwqHoldSettle(Dev, Eng, Vic, Inv, VicN);
  GpuLog(Bad != 0 ? 'E' : 'W', "hwq: reset hw engine node 0: %u group(s) terminated, %u hw context(s) invalidated, %u failed; "
         "%u hw queue(s) whose refused submission's fence never arrived (diagnostic only), fence table %s (unchanged #%u)%s",
         VicN, Invalidated, Bad, Hang.Refused, (Hang.TableWritten != 0u) ? "written" : "unchanged, only counted", Hang.Repeat,
         (Bad != 0 || !NT_SUCCESS(ResetSt)) ? ": escalate to adapter reset" : "");
  (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "%lu invalidated, %lu failed", Invalidated, Bad);
  if (RkgHwqRStepNote(RKG_HWQ_RSTEP_INVALIDATE, (Bad != 0) ? RKG_HWQ_RSTEP_ST_ERROR : RKG_HWQ_RSTEP_ST_OK, TStep, Detail) ==
      RKG_HWQ_RSTEP_FAIL) {
    return RkgHwqDdiReturn(RKG_HWDDI_RESETHWENGINE, STATUS_UNSUCCESSFUL);
  }
  if (!NT_SUCCESS(ResetSt)) {
    // 复位核心失败，系统改走整卡复位（本片的注入就是如此：开关 EngineReset = 0 让每一次挂死都升级）。驱动杀掉的组已在
    // 上面作废，所在设备由系统标成出错，应用读到 device_reset。不开复位窗口：系统不调 ResumeHwEngine。
    return RkgHwqDdiReturn(RKG_HWDDI_RESETHWENGINE, ResetSt);
  }
  // 成功返回：系统随即把该节点的复位状态置 2，到调 ResumeHwEngine 之前收到该节点的完成类中断就判 0x119 子类型 0x10。
  // 返回之前开窗口，之后的完成类上报压到 ResumeHwEngine 进入时补报（门控见上文 RkgHwqWinGateSync）。失败返回时系统
  // 不调 ResumeHwEngine、改走整卡复位，不开窗口。
  TStep = GpuNowUs();
  RkgHwqWinOpenNode(Dev, A->NodeOrdinal);
  // 不在这里同步落盘：写穿文件的用时没有上限（开发板实测每次约 5 ms），本 DDI 的每个等待都要有上限。各步的进度行已叫醒落盘线程
  // （RkgHwqRStepNote）；返回之后随即蓝屏时，没落盘的行留在内存日志环里，从完整内核转储读出。
  (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_WINDOW, RKG_HWQ_RSTEP_ST_OK, TStep, "");
  return RkgHwqDdiReturn(RKG_HWDDI_RESETHWENGINE, STATUS_SUCCESS);
}

// DXGKDDI_RESUMEHWENGINE（PASSIVE）。恢复其余上下文的调度：判定与单引擎复位的第 2、4 步同一组条件（READY、硬件可用、
// 没判死、没有整卡 TDR），再 PING 固件一次；判过就唤醒调度线程，在槽的组与有作业的离槽组各自照槽位调度继续跑。
// 判不过返回 STATUS_NOT_IMPLEMENTED，由系统收尾成整卡复位。
NTSTATUS APIENTRY RkgDxgkResumeHwEngine (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_RESUMEHWENGINE pResumeHwEngine)
{
  PGPU_DEVICE                   Dev = (PGPU_DEVICE)hAdapter;
  INOUT_PDXGKARG_RESUMEHWENGINE A = pResumeHwEngine;
  PRKG_ENGINE                   Eng;
  RKG_HWQ_RESUME_PLAN           Plan;
  PLIST_ENTRY                   E;
  ULONG                         Live = 0, InSlot = 0, s;
  NTSTATUS                      Ping;
  ULONG64                       TStep;
  CHAR                          Detail[160];

  if (Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqResumeHwNullAdapter, "resume hw engine: null adapter")) {
      GpuLog('W', "hwq: resume hw engine: hAdapter is NULL, arg %p -> STATUS_NOT_IMPLEMENTED", A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESUMEHWENGINE, STATUS_INVALID_PARAMETER);
  }
  if (A == NULL) {
    if (RkgHwqRejectGate(&RkgHwqResumeHwNullArg, "resume hw engine: null argument")) {
      GpuLog('W', "hwq: resume hw engine on adapter %p: argument is NULL -> STATUS_NOT_IMPLEMENTED", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESUMEHWENGINE, STATUS_INVALID_PARAMETER);
  }
  Eng = RkgEng(Dev);
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_RESUMEHWENGINE);
  // 进入时先关该节点的复位窗口并补报窗口里压住的完成类上报：系统调本 DDI 之前已把节点的复位状态写回 0、重新允许
  // 该引擎的中断 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resumehwengine.md:64]。
  // 放在各项判定之前：不论本 DDI 返回成功还是失败（失败时系统随后整卡复位），系统都已允许该节点的中断，压住的上报都在
  // 这里送出。
  TStep = GpuNowUs();
  RkgHwqWinResumeReplay(Dev, Eng, A->NodeOrdinal);
  (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_REPLAY, RKG_HWQ_RSTEP_ST_OK, TStep, "");
  if (!RkgHwqHwEngineNodeOk(Dev, A->NodeOrdinal, A->EngineOrdinal, &RkgHwqResumeHwBadNode, "resume hw engine")) {
    return RkgHwqDdiReturn(RKG_HWDDI_RESUMEHWENGINE, STATUS_INVALID_PARAMETER);
  }
  if (Eng == NULL || Eng->HwSchActive == 0) {
    if (InterlockedIncrement(&RkgHwqResumeHwNoHwSch) == 1) {
      GpuLog('W', "hwq: resume hw engine on adapter %p: hardware scheduling not declared (field HwSchActive 0); the slot should "
             "not be hooked -> STATUS_NOT_IMPLEMENTED", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_RESUMEHWENGINE, STATUS_UNSUCCESSFUL);
  }
  // 第 1 次判定不拿锁（HwOk 要访问共享段，放到 HwGate 之后再看）。
  RtlZeroMemory(&Plan, sizeof(Plan));
  if (RkgHwqResumePlan(1u, (Eng->State == RKGPU_ENGINE_READY) ? 1u : 0u, 1u, (Eng->Faulted != 0) ? 1u : 0u,
                       (Eng->Tdr.Active != 0) ? 1u : 0u, &Plan) != RKG_HWQ_RESUME_OK) {
    return RkgHwqResumeHwFailed(Eng, Dev, Plan.Reason);
  }
  // HwGate 独占限时（同 ResetHwEngine 的自行复位）：无法获得时返回失败，系统整卡复位。
  TStep = GpuNowUs();
  if (!RkgHwqGateExclusiveBounded(Eng, RKG_HWQ_RESET_GATE_MS)) {
    RkgHwqGateDetail(Eng, Detail, sizeof(Detail));
    (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_RESUME_GATE, RKG_HWQ_RSTEP_ST_TIMEOUT, TStep, Detail);
    return RkgHwqDdiReturn(RKG_HWDDI_RESUMEHWENGINE, STATUS_UNSUCCESSFUL);
  }
  (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_RESUME_GATE, RKG_HWQ_RSTEP_ST_OK, TStep, "");
  if (RkgHwqResumePlan(1u, (Eng->State == RKGPU_ENGINE_READY) ? 1u : 0u, RkgSchedHwOk(Eng) ? 1u : 0u,
                       (Eng->Faulted != 0) ? 1u : 0u, (Eng->Tdr.Active != 0) ? 1u : 0u, &Plan) != RKG_HWQ_RESUME_OK) {
    RkgHwGateRelease(Eng);
    return RkgHwqResumeHwFailed(Eng, Dev, Plan.Reason);
  }
  TStep = GpuNowUs();
  Ping = GpuIfacePing(Dev, GPU_TIMEOUT_PING_MS);
  (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "status 0x%08x", Ping);
  (VOID)RkgHwqRStepNote(RKG_HWQ_RSTEP_PING, NT_SUCCESS(Ping) ? RKG_HWQ_RSTEP_ST_OK :
                        ((Ping == STATUS_IO_TIMEOUT) ? RKG_HWQ_RSTEP_ST_TIMEOUT : RKG_HWQ_RSTEP_ST_ERROR),
                        TStep, Detail);
  if (!NT_SUCCESS(Ping)) {
    RkgHwGateRelease(Eng);
    return RkgHwqResumeHwFailed(Eng, Dev, RKG_HWQ_RESUME_R_PING);
  }
  // 计数只为日志：在册组里还有作业的照槽位调度继续，在槽的保持不动。
  RkgLockAcquire(&Eng->SchedLock);
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    if (Eng->Slots[s].Group != NULL) {
      InSlot++;
    }
  }
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    Live++;
  }
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  RkgGpuRtpmHwResetDone(Dev);                        // 单引擎复位做完：整个 GPU 的运行时电源可以再判空闲
  RkgEngineWake(Eng, RKG_WAKE_SUBMIT | RKG_WAKE_SUSPEND);
  GpuLog('I', "hwq: resume hw engine node 0: %u live group(s), %u on CSG slots (%u free), ping %u ms ok; scheduler woken, the "
         "remaining contexts keep running under slot scheduling", Live, InSlot, Eng->CsgSlotCount - InSlot, GPU_TIMEOUT_PING_MS);
  return STATUS_SUCCESS;
}


// ---- 内核提交的栅栏（SignalMonitoredFence） -------------------------------------------------------------------
// 入参 [SDK: shared/d3dkmddi.h 的 DXGKARG_SIGNALMONITOREDFENCE]，槽位在 2.5 接口块 [SDK: km/dispmprt.h]。
// 无组队列（系统上下文、GDI 空上下文）上的分页与内核提交由 CPU 执行（RkgPagingExecute、RkgHwqExecGdiRecord），所以
// 这一路不往 DMA 缓冲写 GPU 命令：它在私有命令表末尾追加一条写栅栏记录，再按 BuildPagingBuffer 的约定在 DMA 缓冲写一个
// 8 字节令牌并前移两个指针。系统照前移后的长度提交，执行端逐条执行到这条时按记录序号查登记表，把登记的值写到登记的
// MonitoredFenceCpuVa。有组队列另走 GPU 写值（下面的 RkgHwqFenceGpuAppend）。
//
// 记录与令牌的字节数与分页侧的宏一致（下面的 C_ASSERT 核对）：头 64 字节、载荷 32 字节、令牌 8 字节。
C_ASSERT(RKG_HWQ_FENCE_REC_BYTES == sizeof(RKG_HWQ_FENCE_REC));
C_ASSERT(RKG_HWQ_FENCE_HDR_BYTES == RKG_PAGING_REC_HDR_BYTES);
C_ASSERT(RKG_HWQ_FENCE_TOKEN_BYTES == RKG_PAGING_DMA_TOKEN_BYTES);

static LONG RkgHwqFenceRecs;    // 追加过的写栅栏记录数（CAS 推进序号；日志里的 #n）
static LONG RkgHwqRejFenceNullCtx; // SignalMonitoredFence：hContext == NULL
static LONG RkgHwqRejFenceBadMagic; // SignalMonitoredFence：上下文魔数不合格
static LONG RkgHwqRejFenceNoDev;   // SignalMonitoredFence：上下文 Dev 为空
static LONG RkgHwqRejFenceNullArg; // SignalMonitoredFence：入参为空
static LONG RkgHwqRejFenceWhy[RKG_HWQ_FENCE_R_DMA + 1u];  // 追加判定的拒绝，按 Plan.Reason 分槽
static LONG RkgHwqRejFenceRoute[RKG_HWQ_FENCE_ROUTE_REFUSE_GDI + 1u];  // 分路的拒绝，按 Route 分槽

// 记录序号：先读当前值，按纯函数 +1（32 位回绕），再 CAS 写回；并发时只有赢的那次用这个序号。
// 不用 InterlockedIncrement：回绕规则要留在纯函数里，与主机单测核对的规则是同一份。
static uint32_t
RkgHwqFenceNextIndex (void)
{
  for (;;) {
    LONG Last = InterlockedCompareExchange(&RkgHwqFenceRecs, 0, 0);
    LONG Next = (LONG)RkgHwqFenceRecNextIndex((uint32_t)Last);

    if (InterlockedCompareExchange(&RkgHwqFenceRecs, Next, Last) == Last) {
      return (uint32_t)Next;
    }
  }
}

// 写栅栏记录的登记表（规则见 hwq.h 的 RkgHwqFenceSlotPut / RkgHwqFenceSlotClaim）。全驱动一张，按设备区分归属。
// EX_SPIN_LOCK 按文档用 0 初始化即可，所以表与锁都是静态零值。登记在 SignalMonitoredFence（PASSIVE），查对在执行端
// （PASSIVE，持 PagingLock）；锁内只做拷贝与比较，不写日志。
static RKG_HWQ_FENCE_SLOT RkgHwqFenceTab[RKG_HWQ_FENCE_SLOTS];
static EX_SPIN_LOCK       RkgHwqFenceTabLock;
static LONG               RkgHwqFenceOverwrites;      // 登记覆盖了还没执行的旧登记
static LONG               RkgHwqFenceRejClaim[RKG_HWQ_FCLAIM_DIFF + 1u];  // 执行端拒绝，按查表结果分槽
static LONG               RkgHwqFenceRejDecode;       // 执行端：载荷解码不合格
static LONG               RkgHwqFenceRecWrites;       // 执行端：写成功的次数（日志限频的累计数）

// 'DBLT' 记录的登记表（规则见 hwq.h 的 RkgHwqGdiSealPut / RkgHwqGdiSealClaim），与写栅栏的登记表同一种做法：全驱动
// 一张，按设备区分归属，静态零值的 EX_SPIN_LOCK 保护；锁内只做拷贝与比较。
static RKG_HWQ_GDI_SEAL RkgHwqGdiSeals[RKG_HWQ_GDI_SEALS];
static uint32_t         RkgHwqGdiSealNext;
static EX_SPIN_LOCK     RkgHwqGdiSealLock;
static LONG             RkgHwqGdiSealOverwrites;      // 登记覆盖了还没执行的旧登记

_Use_decl_annotations_
VOID
RkgHwqGdiRecRegister (PGPU_DEVICE Dev, const VOID *Src, const VOID *Rec)
{
  KIRQL    Irql;
  uint32_t Prev;
  LONG     Nth;

  if (Dev == NULL || Rec == NULL) {
    return;
  }
  Irql = ExAcquireSpinLockExclusive(&RkgHwqGdiSealLock);
  Prev = RkgHwqGdiSealPut(RkgHwqGdiSeals, RKG_HWQ_GDI_SEALS, &RkgHwqGdiSealNext, (uint64_t)(ULONG_PTR)Dev,
                          (const uint8_t *)Rec);
  ExReleaseSpinLockExclusive(&RkgHwqGdiSealLock, Irql);
  if (Prev != 0u) {
    Nth = InterlockedIncrement(&RkgHwqGdiSealOverwrites);
    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('W', "hwq: blt/fill record of context %p registered over the oldest of %u slots, which was never executed "
             "(overwritten #%ld); that older record is now refused when it arrives", Src, RKG_HWQ_GDI_SEALS, Nth);
    }
  }
}

_Use_decl_annotations_
BOOLEAN
RkgHwqGdiRecClaim (PGPU_DEVICE Dev, const VOID *Rec)
{
  KIRQL    Irql;
  uint32_t Hit;

  if (Dev == NULL || Rec == NULL) {
    return FALSE;
  }
  Irql = ExAcquireSpinLockExclusive(&RkgHwqGdiSealLock);
  Hit = RkgHwqGdiSealClaim(RkgHwqGdiSeals, RKG_HWQ_GDI_SEALS, (uint64_t)(ULONG_PTR)Dev, (const uint8_t *)Rec);
  ExReleaseSpinLockExclusive(&RkgHwqGdiSealLock, Irql);
  return (Hit != 0u) ? TRUE : FALSE;
}

// host_gdi.h 的两个窄入口：显示文件经它们登记 'DBLT' 记录、取队列的 CS 参数寄存器号，不包含 hwq.h、jobseq.h，
// 也不读引擎上下文的 Csif。
_Use_decl_annotations_
VOID
RkgGpuGdiRecRegister (PGPU_DEVICE Dev, const VOID *Src, const struct _RKG_DISP_BLT_REC *Rec)
{
  RkgHwqGdiRecRegister(Dev, Src, Rec);
}

_Use_decl_annotations_
BOOLEAN
RkgGpuCsParamRegs (PGPU_DEVICE Dev, RKG_GPU_CS_PARAM_REGS *Out)
{
  JS_PARAMS Jp;

  RtlZeroMemory(Out, sizeof(*Out));
  if (Dev->Eng == NULL) {
    return FALSE;
  }
  Out->CsRegCount = Dev->Eng->Csif.cs_reg_count;
  Out->UnpreservedCount = Dev->Eng->Csif.unpreserved_cs_reg_count;
  Out->ScoreboardCount = Dev->Eng->Csif.scoreboard_slot_count;
  if (JsParamsFromCsif(&Jp, Out->CsRegCount, Out->UnpreservedCount, Out->ScoreboardCount) != JS_OK) {
    return FALSE;
  }
  Out->AddrReg = (ULONG)Jp.AddrReg;                   // 取值不超过 cs_reg_count，截断不丢位
  Out->ValReg = (ULONG)Jp.ValReg;
  return TRUE;
}

static uint32_t
RkgHwqFenceRegister (PGPU_DEVICE Dev, const RKG_HWQ_FENCE_REC *Rec)
{
  KIRQL    Irql = ExAcquireSpinLockExclusive(&RkgHwqFenceTabLock);
  uint32_t Prev = RkgHwqFenceSlotPut(RkgHwqFenceTab, RKG_HWQ_FENCE_SLOTS, (uint64_t)(ULONG_PTR)Dev, Rec);

  ExReleaseSpinLockExclusive(&RkgHwqFenceTabLock, Irql);
  return Prev;
}

_Use_decl_annotations_
NTSTATUS
RkgHwqFenceRecExecute (PGPU_DEVICE Dev, PCSTR SrcKind, const VOID *Src, ULONG64 SubmitId, const VOID *Payload, ULONG Bytes)
{
  RKG_HWQ_FENCE_REC  F;
  RKG_HWQ_FENCE_SLOT Reg;
  ULONG64            Before = 0;
  uint32_t           Reason;
  uint32_t           Claim;
  KIRQL              Irql;
  LONG               Nth;

  if (Dev == NULL || Payload == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(&F, sizeof(F));
  Reason = RkgHwqFenceRecDecode((const RKG_HWQ_FENCE_REC *)Payload, Bytes, &F);
  if (Reason != RKG_HWQ_FENCE_R_OK) {
    if (RkgHwqRejectGate(&RkgHwqFenceRejDecode, "signal monitored fence record: payload cannot be decoded")) {
      GpuLog('W', "hwq: signal_monitored_fence record from %s %p submission %llu: payload %u bytes: %s -> not executed",
             SrcKind, Src, SubmitId, Bytes, RkgHwqFenceReasonName(Reason));
    }
    return STATUS_INVALID_PARAMETER;
  }
  Irql = ExAcquireSpinLockExclusive(&RkgHwqFenceTabLock);
  Claim = RkgHwqFenceSlotClaim(RkgHwqFenceTab, RKG_HWQ_FENCE_SLOTS, (uint64_t)(ULONG_PTR)Dev, &F, &Reg);
  ExReleaseSpinLockExclusive(&RkgHwqFenceTabLock, Irql);
  if (Claim == RKG_HWQ_FCLAIM_NONE || Claim == RKG_HWQ_FCLAIM_DIFF) {
    if (RkgHwqRejectGate(&RkgHwqFenceRejClaim[Claim], RkgHwqFenceClaimName(Claim))) {
      GpuLog('W', "hwq: signal_monitored_fence record from %s %p submission %llu: field Index %u GpuVa %llx CpuVa %llx "
             "Value %llu %s (slot %u holds state %u owner %llx index %u gpu va %llx cpu va %llx value %llu) -> not executed, "
             "nothing written", SrcKind, Src, SubmitId, F.Index, F.GpuVa, F.CpuVa, F.Value, RkgHwqFenceClaimName(Claim),
             F.Index & (RKG_HWQ_FENCE_SLOTS - 1u), Reg.State, Reg.Owner, Reg.Rec.Index, Reg.Rec.GpuVa, Reg.Rec.CpuVa,
             Reg.Rec.Value);
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (Claim == RKG_HWQ_FCLAIM_REPLAY) {
    GpuLog('D', "hwq: signal_monitored_fence #%u from %s %p submission %llu: already executed, value %llu not written again",
           F.Index, SrcKind, Src, SubmitId, Reg.Rec.Value);
    return STATUS_SUCCESS;
  }
  // 地址与值只取登记的那一份：执行端读到的载荷到这里只起查表的作用。
  if (!RkgHwqFenceRaise((PVOID)(ULONG_PTR)Reg.Rec.CpuVa, Reg.Rec.Value, &Before)) {
    GpuLog('D', "hwq: signal_monitored_fence #%u from %s %p: value %llu not written, the fence is already %llu (%llx)",
           F.Index, SrcKind, Src, Reg.Rec.Value, Before, Reg.Rec.CpuVa);
    return STATUS_SUCCESS;
  }
  // 写成功：按提交频率出现，首次与每 1024 次一行，行尾 write #n 是累计数（行首的 #%u 是登记槽号），
  // 见 rk3588gpu.h 的 GpuLogSampled。上面重放与栅栏已到位两行照常每次写。
  Nth = InterlockedIncrement(&RkgHwqFenceRecWrites);
  if (GpuLogSampled(Nth, 1)) {
    GpuLog('D', "hwq: signal_monitored_fence #%u from %s %p submission %llu: %llu written at %llx (was %llu, gpu va %llx) "
           "(write #%ld)", F.Index, SrcKind, Src, SubmitId, Reg.Rec.Value, Reg.Rec.CpuVa, Before, Reg.Rec.GpuVa, Nth);
  }
  return STATUS_SUCCESS;
}

// ---- 有组队列上的写栅栏：GPU 在呈现记录的命令流末尾写值 ---------------------------------------------------------------
// 有组队列的 DMA 缓冲是 GPU 执行的命令流（Present 的 GPU 拷贝路线写的参数块与指令区，dispout_pblt.c）。系统要在这笔
// 呈现执行完时推进 monitored fence，于是对同一条队列调本 DDI（类型 PRESENTBLT）。写法照 panthor 在作业末尾写同步对象
// （queue_run_job，ref/linux/panthor/panthor_sched.c:3260-3268）：命令流末尾追加 JsFenceStore 的 12 条指令，等拷贝完成、
// 清缓存之后由 GPU 写值。私有数据写入点上是 Present 写的 RKG_SUB_PRIV（Present 不前移私有数据写入点），把它的
// StreamSize 加长 96 字节；DMA 写入点前移 96 字节，系统按两次前移的总量提交，RkgHwqSubmitCheck 核"流的末尾 = DMA 末尾"。
// 系统读到新值靠作业退役时的 MONITORED_FENCE_SIGNALED（RkgHwqProgressSignal）：GPU 写值在作业完成之前。
// 这一路不登记、不写 CPU 执行端的记录；CPU 执行端也不处理有组队列。
static LONG RkgHwqFenceGpuRej[RKG_HWQ_FGPU_R_COUNT];    // 按原因分槽
static LONG RkgHwqFenceGpuWrites;                       // 追加过的次数（日志限频与 #n）

static NTSTATUS
RkgHwqFenceGpuAppend (PRKG_CONTEXT C, PGPU_DEVICE Dev, INOUT_PDXGKARG_SIGNALMONITOREDFENCE A, UINT32 PrivBytes, UINT32 DmaBytes)
{
  RKG_SUB_PRIV   *Rec = (RKG_SUB_PRIV *)A->pDmaBufferPrivateData;
  RKG_HWQ_FGPU_IN In;
  JS_PARAMS       Jp;
  CSF_U64         Ins[JS_FENCE_INSTRS];
  uint32_t        Reason;
  UINT32          Before = 0;
  LONG            Nth;

  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(&Jp, sizeof(Jp));
  In.PrivBytes = PrivBytes;
  In.DmaBytes = DmaBytes;
  In.DmaGpuVa = A->DmaBufferGpuVirtualAddress;
  In.FenceGpuVa = A->MonitoredFenceGpuVa;
  if (PrivBytes >= RKG_HWQ_SUB_PRIV_BYTES) {
    In.Magic = Rec->Magic;
    In.Version = Rec->Version;
    In.Flags = Rec->Flags;
    In.QueueCount = Rec->QueueCount;
    In.StreamAddr = Rec->Queues[0].StreamAddr;
    In.StreamSize = Rec->Queues[0].StreamSize;
  }
  Reason = RkgHwqFenceGpuPlan(&In);
  if (Reason == RKG_HWQ_FGPU_R_OK &&
      (Dev->Eng == NULL ||
       JsParamsFromCsif(&Jp, Dev->Eng->Csif.cs_reg_count, Dev->Eng->Csif.unpreserved_cs_reg_count,
                        Dev->Eng->Csif.scoreboard_slot_count) != JS_OK)) {
    Reason = RKG_HWQ_FGPU_R_REGS;
  }
  if (Reason == RKG_HWQ_FGPU_R_OK && JsFenceStore(&Jp, A->MonitoredFenceGpuVa, A->MonitoredFenceValue, Ins) != JS_FENCE_INSTRS) {
    Reason = RKG_HWQ_FGPU_R_FENCE;                   // 判定已核地址，这里不会发生
  }
  if (Reason != RKG_HWQ_FGPU_R_OK) {
    NTSTATUS St = (Reason == RKG_HWQ_FGPU_R_DMA) ? STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER : STATUS_NOT_SUPPORTED;

    if (RkgHwqRejectGate(&RkgHwqFenceGpuRej[Reason], RkgHwqFenceGpuReasonName(Reason))) {
      GpuLog('W', "hwq: signal monitored fence on grouped hw queue %p: context %p type %u, fence gpu va %llx value %llu, "
             "private data %p+%u (magic %08x version %u flags %x queues %u stream %llx+%u), DMA %p+%u (gpu va %llx), "
             "cs regs %u/%u: %s -> 0x%08x", A->hHwQueue, C->hRtContext, (ULONG)A->KernelSubmissionType, A->MonitoredFenceGpuVa,
             A->MonitoredFenceValue, A->pDmaBufferPrivateData, PrivBytes, In.Magic, In.Version, In.Flags, In.QueueCount,
             In.StreamAddr, In.StreamSize, A->pDmaBuffer, DmaBytes, A->DmaBufferGpuVirtualAddress,
             (Dev->Eng != NULL) ? Dev->Eng->Csif.cs_reg_count : 0u,
             (Dev->Eng != NULL) ? Dev->Eng->Csif.unpreserved_cs_reg_count : 0u, RkgHwqFenceGpuReasonName(Reason), St);
    }
    return St;
  }
  RtlCopyMemory(A->pDmaBuffer, Ins, JS_FENCE_BYTES);
  A->pDmaBuffer = (PUCHAR)A->pDmaBuffer + JS_FENCE_BYTES;
  A->DmaSize -= JS_FENCE_BYTES;
  Before = Rec->Queues[0].StreamSize;
  Rec->Queues[0].StreamSize = Before + JS_FENCE_BYTES;   // 私有数据写入点不前移：它就是这份记录
  A->MultipassOffset = 0;
  Nth = InterlockedIncrement(&RkgHwqFenceGpuWrites);
  GpuLog((Nth <= 32) ? 'I' : 'D', "hwq: kernel fence on grouped hw queue %p (#%ld): GPU writes %llu to gpu va %llx (cpu %p, "
         "type %u) after the present copy; stream %llx+%u -> +%u, %u bytes of instructions appended", A->hHwQueue, Nth,
         A->MonitoredFenceValue, A->MonitoredFenceGpuVa, A->MonitoredFenceCpuVa, (ULONG)A->KernelSubmissionType,
         In.StreamAddr, Before, Before + JS_FENCE_BYTES, JS_FENCE_BYTES);
  return STATUS_SUCCESS;
}

// DXGKDDI_SIGNALMONITOREDFENCE（PASSIVE）。入参的缓冲位置与余量都是 [in/out]：追加完把 pDmaBuffer / pDmaBufferPrivateData 前移、
// 两个余量减掉，系统用前移后的值当这次提交的长度。返回 INSUFFICIENT_DMA_BUFFER 时一个字节都没写，系统换更大的缓冲重调。
NTSTATUS APIENTRY RkgDxgkSignalMonitoredFence (IN_CONST_HANDLE hContext,
                                               INOUT_PDXGKARG_SIGNALMONITOREDFENCE pSignalMonitoredFence)
{
  PRKG_CONTEXT                          C = (PRKG_CONTEXT)hContext;
  INOUT_PDXGKARG_SIGNALMONITOREDFENCE   A = pSignalMonitoredFence;
  PGPU_DEVICE                           Dev;
  RKG_HWQ_FENCE_PLAN                    Plan;
  RKG_HWQ_FENCE_REC                     Rec;
  RKG_PAGING_REC                       *Hdr;
  UINT32                                Tok[2];
  UINT32                                Index;
  UINT32                                PrivBytes;
  UINT32                                DmaBytes;
  UINT64                                FenceCpuVa;
  UINT32                                RecBytes;
  UINT32                                Route;
  UINT32                                Skip;

  if (C == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejFenceNullCtx, "signal monitored fence: null context")) {
      GpuLog('W', "hwq: signal monitored fence: hContext is NULL, arg %p -> STATUS_INVALID_HANDLE", A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, STATUS_INVALID_HANDLE);
  }
  if (C->Magic != RKG_CONTEXT_MAGIC) {
    if (RkgHwqRejectGate(&RkgHwqRejFenceBadMagic, "signal monitored fence: bad context magic")) {
      GpuLog('W', "hwq: signal monitored fence: context %p has magic %08x, arg %p -> STATUS_INVALID_HANDLE",
             hContext, C->Magic, A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, STATUS_INVALID_HANDLE);
  }
  if (C->Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejFenceNoDev, "signal monitored fence: context has no device")) {
      GpuLog('W', "hwq: signal monitored fence: context %p has NULL Dev, arg %p -> STATUS_INVALID_HANDLE", hContext, A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, STATUS_INVALID_HANDLE);
  }
  if (A == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejFenceNullArg, "signal monitored fence: null argument")) {
      GpuLog('W', "hwq: signal monitored fence on context %p: argument is NULL -> STATUS_INVALID_HANDLE", hContext);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, STATUS_INVALID_HANDLE);
  }
  Dev = C->Dev;
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_SIGNALMONITOREDFENCE);
  FenceCpuVa = (UINT64)(ULONG_PTR)A->MonitoredFenceCpuVa;
  // 指针不可读时把对应的余量按 0 传：判定按放不下拒绝，不访问那两块缓冲。
  PrivBytes = (A->pDmaBufferPrivateData != NULL) ? A->DmaBufferPrivateDataSize : 0u;
  DmaBytes = (A->pDmaBuffer != NULL) ? A->DmaSize : 0u;
  // 按提交类型分路（规则见 hwq.h 的 RkgHwqFenceRoute）。1、2 两类看写入点上有没有 Present 写下的 'DBLT' 记录：有就把
  // 写栅栏记录放在它后面，GDI 队列的执行端执行完 blt/fill 记录再执行它。
  {
    PRKG_HWQ W = RkgHwQFromHandle(A->hHwQueue);
    uint32_t Magic = 0, Size = 0, Gdi = RKG_HWQ_GDI_NOP;

    if (A->KernelSubmissionType != DXGK_KERNEL_SUBMISSION_BUILD_PAGING_BUFFER && PrivBytes >= sizeof(UINT32)) {
      RtlCopyMemory(&Magic, A->pDmaBufferPrivateData, sizeof(Magic));
      if (PrivBytes >= RKG_HWQ_GDI_REC_BYTES) {
        RtlCopyMemory(&Size, (PUCHAR)A->pDmaBufferPrivateData + sizeof(UINT32), sizeof(Size));
      }
      Gdi = RkgHwqGdiRecordPlan(PrivBytes, Magic, Size, RKG_HWQ_GDI_REC_BYTES);
    }
    Route = RkgHwqFenceRoute((uint32_t)A->KernelSubmissionType, (W != NULL && W->Queue != NULL) ? 1u : 0u, Gdi);
    if (Route == RKG_HWQ_FENCE_ROUTE_GPU) {
      return RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, RkgHwqFenceGpuAppend(C, Dev, A, PrivBytes, DmaBytes));
    }
    if (Route != RKG_HWQ_FENCE_ROUTE_PAGING && Route != RKG_HWQ_FENCE_ROUTE_GDI) {
      if (RkgHwqRejectGate(&RkgHwqRejFenceRoute[Route], RkgHwqFenceRouteName(Route))) {
        GpuLog('W', "hwq: signal monitored fence: context %p field KernelSubmissionType %u, hw queue %p (grouped %u), private "
               "data head %08x size %u (%u bytes), fence %p value %llu: %s -> STATUS_NOT_SUPPORTED", C->hRtContext,
               (ULONG)A->KernelSubmissionType, A->hHwQueue, (W != NULL && W->Queue != NULL) ? 1u : 0u, Magic, Size, PrivBytes,
               A->MonitoredFenceCpuVa, A->MonitoredFenceValue, RkgHwqFenceRouteName(Route));
      }
      return RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, STATUS_NOT_SUPPORTED);
    }
    Skip = (Route == RKG_HWQ_FENCE_ROUTE_GDI && Gdi == RKG_HWQ_GDI_EXEC) ? RKG_HWQ_GDI_REC_BYTES : 0u;
    PrivBytes -= Skip;                               // 判定与写入都从 'DBLT' 记录之后算
  }
  RtlZeroMemory(&Plan, sizeof(Plan));
  if (RkgHwqFencePlan(PrivBytes, DmaBytes, FenceCpuVa, &Plan) != RKG_HWQ_FENCE_R_OK) {
    NTSTATUS St = (Plan.Reason == RKG_HWQ_FENCE_R_PRIV || Plan.Reason == RKG_HWQ_FENCE_R_DMA)
                      ? STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER
                      : STATUS_INVALID_PARAMETER;

    if (RkgHwqRejectGate(&RkgHwqRejFenceWhy[Plan.Reason], RkgHwqFenceReasonName(Plan.Reason))) {
      GpuLog('W', "hwq: signal monitored fence: context %p type %u, fence gpu va %llx cpu va %p value %llu, private data "
             "%p+%u, DMA %p+%u: %s -> 0x%08x", C->hRtContext, (ULONG)A->KernelSubmissionType, A->MonitoredFenceGpuVa,
             A->MonitoredFenceCpuVa, A->MonitoredFenceValue, A->pDmaBufferPrivateData, A->DmaBufferPrivateDataSize,
             A->pDmaBuffer, A->DmaSize, RkgHwqFenceReasonName(Plan.Reason), St);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, St);
  }
  Index = RkgHwqFenceNextIndex();
  if (RkgHwqFenceRecEncode(Index, A->MonitoredFenceGpuVa, FenceCpuVa, A->MonitoredFenceValue, &Rec) != RKG_HWQ_FENCE_R_OK) {
    return RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, STATUS_INVALID_PARAMETER);   // 判定刚核过两样，这里不会发生
  }
  // 先登记、后写记录：执行端只认登记过的记录，地址与值取登记的那一份。
  if (RkgHwqFenceRegister(Dev, &Rec) == RKG_HWQ_FSLOT_LIVE) {
    LONG Nth = InterlockedIncrement(&RkgHwqFenceOverwrites);

    if (Nth <= 8 || (Nth % 64) == 0) {
      GpuLog('W', "hwq: kernel fence #%u on context %p: registry slot %u still held a record that was never executed "
             "(overwritten #%ld; %u slots); that older record is now refused when it arrives", Index, C->hRtContext,
             Index & (RKG_HWQ_FENCE_SLOTS - 1u), Nth, RKG_HWQ_FENCE_SLOTS);
    }
  }
  // 记录：分页记录头（wddmif.h 的 RKG_PAGING_REC）+ 32 字节载荷。头里的 CpuVirtual / FirstPteVirtualAddress / StartIndex 同时带上
  // 三个值，分页日志与执行端按载荷读，头里的这份只为人读。
  Hdr = (RKG_PAGING_REC *)((PUCHAR)A->pDmaBufferPrivateData + Skip);
  RtlZeroMemory(Hdr, RKG_HWQ_FENCE_HDR_BYTES);
  Hdr->Op = RKG_POP_SIGNAL_MONITORED_FENCE;
  Hdr->CpuVirtual = A->MonitoredFenceCpuVa;
  Hdr->StartIndex = Index;
  Hdr->Num = 1;
  Hdr->FirstPteVirtualAddress = A->MonitoredFenceGpuVa;
  Hdr->DataBytes = RKG_HWQ_FENCE_REC_BYTES;
  RtlCopyMemory(Hdr->Pte, &Rec, sizeof(Rec));
  RecBytes = RKG_PAGING_REC_BYTES(Hdr);
  // DMA 令牌 {Op, RecBytes}：ddi.c 的遍历按 DmaBufferSize / 8 定条数，令牌与记录一一对应。
  Tok[0] = RKG_POP_SIGNAL_MONITORED_FENCE;
  Tok[1] = RecBytes;
  RtlCopyMemory(A->pDmaBuffer, Tok, RKG_HWQ_FENCE_TOKEN_BYTES);
  A->pDmaBuffer = (PUCHAR)A->pDmaBuffer + RKG_HWQ_FENCE_TOKEN_BYTES;
  A->DmaSize -= RKG_HWQ_FENCE_TOKEN_BYTES;
  A->pDmaBufferPrivateData = (PUCHAR)A->pDmaBufferPrivateData + Skip + RecBytes;
  A->DmaBufferPrivateDataSize -= Skip + RecBytes;
  A->MultipassOffset = 0;                            // 这条 DDI 只有一条记录，写完就不再有续写进度
  GpuLog((Index <= 32u) ? 'I' : 'D', "hwq: kernel fence #%u: write %llu to %p (gpu va %llx, type %u) %s, %u byte record "
         "+ %u byte token; hw queue %p", Index, A->MonitoredFenceValue, A->MonitoredFenceCpuVa, A->MonitoredFenceGpuVa,
         (ULONG)A->KernelSubmissionType, RkgHwqFenceRouteName(Route), RecBytes, RKG_HWQ_FENCE_TOKEN_BYTES, A->hHwQueue);
  return RkgHwqDdiReturn(RKG_HWDDI_SIGNALMONITOREDFENCE, STATUS_SUCCESS);
}

// ---- 调度日志（SetSchedulingLogBuffer 与组状态条目） ---------------------------------------------------------
// 条目与原子头的 SDK 布局 [SDK: shared/d3dkmddi.h 的 DXGK_SCHEDULING_LOG_ENTRY 与 DXGK_SCHEDULING_LOG_HEADER]，DDI 在 PASSIVE [SDK: shared/d3dkmddi.h 的 DXGKDDI_SETSCHEDULINGLOGBUFFER]。
// 写者都在 SchedLock 下：SetSchedulingLogBuffer 换缓冲与 group.c 的状态变化互斥，不需要另加锁或 CAS 竞争条目。
C_ASSERT(RKG_HWQ_SCHED_LOG_ENTRY_BYTES == sizeof(RKG_HWQ_SCHED_LOG_ENTRY));
C_ASSERT(RKG_HWQ_SCHED_LOG_ENTRY_BYTES == sizeof(DXGK_SCHEDULING_LOG_ENTRY));
C_ASSERT(RKG_HWQ_SCHED_LOG_HEADER_BYTES == sizeof(DXGK_SCHEDULING_LOG_HEADER));
C_ASSERT(FIELD_OFFSET(RKG_HWQ_SCHED_LOG_ENTRY, Context) == FIELD_OFFSET(DXGK_SCHEDULING_LOG_ENTRY, ContextStateChange));
C_ASSERT(FIELD_OFFSET(RKG_HWQ_SCHED_LOG_ENTRY, NewContextState) ==
         FIELD_OFFSET(DXGK_SCHEDULING_LOG_ENTRY, ContextStateChange.newContextState));
C_ASSERT(RKG_HWQ_SCHED_LOG_OPERATION_CONTEXT_STATE_CHANGE == DXGK_SCHEDULING_LOG_OPERATION_CONTEXT_STATE_CHANGE);
C_ASSERT(RKG_HWQ_SCHED_LOG_STATE_IDLE == DXGK_SCHEDULING_LOG_CONTEXT_STATE_IDLE);
C_ASSERT(RKG_HWQ_SCHED_LOG_STATE_RUNNING == DXGK_SCHEDULING_LOG_CONTEXT_STATE_RUNNING);
C_ASSERT(RKG_HWQ_SCHED_LOG_STATE_READY == DXGK_SCHEDULING_LOG_CONTEXT_STATE_READY);
C_ASSERT(RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY == DXGK_SCHEDULING_LOG_CONTEXT_STATE_READY_STANDBY);

static LONG RkgHwqRejLogNullAdapter;                       // SetSchedulingLogBuffer：hAdapter == NULL
static LONG RkgHwqRejLogNullArg;                           // SetSchedulingLogBuffer：入参为空
static LONG RkgHwqRejLogWhy[RKG_HWQ_SCHED_LOG_R_COUNT];  // DDI 判定与写时的坏头，按原因分槽
static LONG RkgHwqSchedLogTsFails;                       // GPU 计数器不可读；条目仍写，时间戳为 0

// 解除系统缓冲的记录：系统解除缓冲的调用与停设备时的防御清除共用。SchedLock 下清引擎上的四个字段，
// 并把各组的日志去重状态复位成 NONE；此后 RkgHwqSchedLogGroupState 看到指针为空就不写，系统释放过的内存不再被写。
// 返回 TRUE 表示调用前绑着缓冲；Out 收调用前的记录，供各入口写自己的日志行。
_Use_decl_annotations_
BOOLEAN
RkgHwqSchedLogRelease (PRKG_ENGINE Eng, RKG_HWQ_SCHED_LOG_BOUND *Out)
{
  RKG_HWQ_SCHED_LOG_BOUND Old;
  PLIST_ENTRY             E;

  RtlZeroMemory(&Old, sizeof(Old));
  if (Eng == NULL) {
    if (Out != NULL) {
      *Out = Old;
    }
    return FALSE;
  }
  RkgLockAcquire(&Eng->SchedLock);
  Old.CpuVa = (uint64_t)(ULONG_PTR)Eng->SchedLog;
  Old.GpuVa = (uint64_t)Eng->SchedLogGpuVa;
  Old.Entries = Eng->SchedLogEntries;
  Old.InterruptEntry = Eng->SchedLogInterruptEntry;
  Eng->SchedLog = NULL;
  Eng->SchedLogGpuVa = 0;
  Eng->SchedLogEntries = 0;
  Eng->SchedLogInterruptEntry = 0;
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    G->SchedLogState = RKG_HWQ_SCHED_LOG_STATE_NONE;
  }
  RkgLockRelease(&Eng->SchedLock);
  if (Out != NULL) {
    *Out = Old;
  }
  return (BOOLEAN)(Old.CpuVa != 0ull || Old.Entries != 0u);
}

// DXGKDDI_SETSCHEDULINGLOGBUFFER（PASSIVE）。只记录系统给的缓冲，不分配、不映射；替换时复位原子头与每组的去重状态。
// 条目数 0 且 CPU VA 为空是系统解除缓冲：丢掉记录、返回 STATUS_SUCCESS，此后不写。
NTSTATUS APIENTRY RkgDxgkSetSchedulingLogBuffer (IN_CONST_HANDLE hAdapter,
                                                 IN_CONST_PDXGKARG_SETSCHEDULINGLOGBUFFER pSetSchedulingLogBuffer)
{
  PGPU_DEVICE                          Dev = (PGPU_DEVICE)hAdapter;
  IN_CONST_PDXGKARG_SETSCHEDULINGLOGBUFFER A = pSetSchedulingLogBuffer;
  PRKG_ENGINE                          Eng;
  DXGK_SCHEDULING_LOG_BUFFER          *Log;
  RKG_HWQ_SCHED_LOG_PLAN               Plan;
  RKG_HWQ_SCHED_LOG_BOUND              Old;
  PLIST_ENTRY                          E;

  if (Dev == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejLogNullAdapter, "set scheduling log buffer: null adapter")) {
      GpuLog('W', "hwq: set scheduling log buffer: hAdapter is NULL, arg %p -> STATUS_NOT_IMPLEMENTED", A);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETSCHEDULINGLOGBUFFER, STATUS_INVALID_PARAMETER);
  }
  if (A == NULL) {
    if (RkgHwqRejectGate(&RkgHwqRejLogNullArg, "set scheduling log buffer: null argument")) {
      GpuLog('W', "hwq: set scheduling log buffer on adapter %p: argument is NULL -> STATUS_NOT_IMPLEMENTED", Dev);
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETSCHEDULINGLOGBUFFER, STATUS_INVALID_PARAMETER);
  }
  Eng = RkgEng(Dev);
  RkgDiagCountHwDdi(Dev, RKG_HWDDI_SETSCHEDULINGLOGBUFFER);
  RtlZeroMemory(&Plan, sizeof(Plan));
  if (RkgHwqSchedLogPlan(A->NodeOrdinal, A->EngineOrdinal, A->NumberOfEntries,
                         (uint64_t)(ULONG_PTR)A->LogBufferCpuVa, A->InterruptEntry, &Plan) != RKG_HWQ_SCHED_LOG_R_OK) {
    if (RkgHwqRejectGate(&RkgHwqRejLogWhy[Plan.Reason], RkgHwqSchedLogReasonName(Plan.Reason))) {
      GpuLog('W', "hwq: set scheduling log buffer on adapter %p: node %u engine %u, entries %u, CPU %p GPU %llx, "
             "interrupt entry %u: %s -> STATUS_NOT_IMPLEMENTED", Dev, A->NodeOrdinal, A->EngineOrdinal,
             A->NumberOfEntries, A->LogBufferCpuVa, A->LogBufferGpuVa, A->InterruptEntry,
             RkgHwqSchedLogReasonName(Plan.Reason));
    }
    return RkgHwqDdiReturn(RKG_HWDDI_SETSCHEDULINGLOGBUFFER, STATUS_INVALID_PARAMETER);
  }
  if (Plan.Action == RKG_HWQ_SCHED_LOG_A_UNBIND) {
    // 系统在适配器拆除时解除缓冲，不看返回值，随即释放内存。丢掉记录之后本驱动不再写这块内存。
    if (RkgHwqSchedLogRelease(Eng, &Old) != FALSE) {
      GpuLog('I', "hwq: scheduling log buffer released on adapter %p: entries %u, CPU %llx GPU %llx, interrupt entry %u",
             Dev, Old.Entries, Old.CpuVa, Old.GpuVa, Old.InterruptEntry);
    } else {
      GpuLog('I', "hwq: scheduling log buffer released on adapter %p: no buffer was bound", Dev);
    }
    return STATUS_SUCCESS;
  }
  Log = A->LogBufferCpuVa;
  RkgLockAcquire(&Eng->SchedLock);
  InterlockedExchange64((volatile LONG64 *)&Log->Header.AtomicWraparoundAndEntryIndex, 0);
  Log->Header.NumberOfEntries = A->NumberOfEntries;
  Log->Header.Reserved[0] = 0;
  Log->Header.Reserved[1] = 0;
  Eng->SchedLog = Log;
  Eng->SchedLogGpuVa = A->LogBufferGpuVa;
  Eng->SchedLogEntries = A->NumberOfEntries;
  Eng->SchedLogInterruptEntry = A->InterruptEntry;
  for (E = Eng->WddmGroups.Flink; E != &Eng->WddmGroups; E = E->Flink) {
    RKG_GROUP *G = CONTAINING_RECORD(E, RKG_GROUP, WddmLink);

    G->SchedLogState = RKG_HWQ_SCHED_LOG_STATE_NONE;
  }
  RkgLockRelease(&Eng->SchedLock);
  GpuLog('I', "hwq: scheduling log buffer set on adapter %p: node %u engine %u, CPU %p GPU %llx, entries %u, interrupt entry %u",
         Dev, A->NodeOrdinal, A->EngineOrdinal, A->LogBufferCpuVa, A->LogBufferGpuVa, A->NumberOfEntries, A->InterruptEntry);
  return STATUS_SUCCESS;
}

// 组状态变化：同一个状态不重复写。先写条目，再发布下一游标，系统读到新游标时条目已完整。
// 时间戳取 GPU_TIMESTAMP（RkgEngineReadTimestamp 的 HwRundown 保护）；硬件不可读时写 0 并按原因限流记失败。
_Use_decl_annotations_
VOID
RkgHwqSchedLogGroupState (PRKG_ENGINE Eng, RKG_GROUP *G, ULONG State)
{
  DXGK_SCHEDULING_LOG_BUFFER *Log;
  RKG_HWQ_SCHED_LOG_CURSOR    Cursor;
  RKG_HWQ_SCHED_LOG_ENTRY     Rec;
  ULONG64                     Atomic;
  ULONG64                     GpuTicks = 0;
  LONG                        Nth;
  NTSTATUS                    TsSt;
  uint32_t                    Reason;
  BOOLEAN                     Reported = FALSE;

  if (Eng == NULL || G == NULL || !G->Wddm || G->SchedLogContext == NULL || G->SchedLogState == (UCHAR)State) {
    return;
  }
  Log = Eng->SchedLog;
  if (Log == NULL || Eng->SchedLogEntries == 0) {
    return;                                             // HwSch=0 或系统还没给缓冲：原行为不变
  }
  if (State > RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY) {
    if (RkgHwqRejectGate(&RkgHwqRejLogWhy[RKG_HWQ_SCHED_LOG_R_STATE], "scheduling log: bad context state")) {
      GpuLog('W', "hwq: scheduling log: group %u context %p has state %u (valid 0..3); entry not written", G->Handle,
             G->SchedLogContext, State);
    }
    return;
  }
  Atomic = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Log->Header.AtomicWraparoundAndEntryIndex, 0, 0);
  RtlZeroMemory(&Cursor, sizeof(Cursor));
  Reason = (Log->Header.NumberOfEntries != Eng->SchedLogEntries) ? RKG_HWQ_SCHED_LOG_R_HEADER
           : RkgHwqSchedLogCursor(Atomic, Eng->SchedLogEntries, Eng->SchedLogInterruptEntry, &Cursor);
  if (Reason != RKG_HWQ_SCHED_LOG_R_OK) {
    if (RkgHwqRejectGate(&RkgHwqRejLogWhy[Reason], RkgHwqSchedLogReasonName(Reason))) {
      GpuLog('W', "hwq: scheduling log: group %u context %p state %u not written: buffer %p header entries %llu (DDI %u), "
             "first free %u wrap %u, interrupt entry %u: %s", G->Handle, G->SchedLogContext, State, Log,
             Log->Header.NumberOfEntries, Eng->SchedLogEntries, (ULONG)(Atomic & 0xFFFFFFFFu), (ULONG)(Atomic >> 32),
             Eng->SchedLogInterruptEntry, RkgHwqSchedLogReasonName(Reason));
    }
    return;
  }
  TsSt = RkgEngineReadTimestamp(Eng, &GpuTicks);
  if (!NT_SUCCESS(TsSt)) {
    Nth = InterlockedIncrement(&RkgHwqSchedLogTsFails);
    if (Nth == 1 || (Nth % 64) == 0) {
      GpuLog('W', "hwq: scheduling log: group %u context %p state %u: GPU timestamp read failed 0x%08x; entry timestamp 0 "
             "(timestamp failure #%ld)", G->Handle, G->SchedLogContext, State, TsSt, Nth);
    }
    GpuTicks = 0;
  }
  Reason = RkgHwqSchedLogEntryEncode(GpuTicks, (uint64_t)(ULONG_PTR)G->SchedLogContext, State, &Rec);
  if (Reason != RKG_HWQ_SCHED_LOG_R_OK) {
    return;                                             // 上面的状态已核过，这里不会发生
  }
  RtlCopyMemory(&Log->Entries[Cursor.EntryIndex], &Rec, sizeof(Rec));
  KeMemoryBarrier();
  InterlockedExchange64((volatile LONG64 *)&Log->Header.AtomicWraparoundAndEntryIndex, (LONG64)Cursor.NextAtomic);
  G->SchedLogState = (UCHAR)State;
  Nth = InterlockedIncrement(&Eng->SchedLogWrites);
  if (Cursor.Interrupt != 0) {
    DXGKARGCB_NOTIFY_INTERRUPT_DATA D;

    RtlZeroMemory(&D, sizeof(D));
    D.InterruptType = DXGK_INTERRUPT_SCHEDULING_LOG_INTERRUPT;
    D.SchedulingLogInterrupt.NodeOrdinal = 0;
    D.SchedulingLogInterrupt.EngineOrdinal = 0;
    Reported = RkgNotifyInterrupt(Eng->Dev, &D);
    if (Reported) {
      InterlockedIncrement(&Eng->SchedLogInterrupts);
    }
  }
  if (Nth <= 16 || (Nth % 64) == 0 || Cursor.Interrupt != 0) {
    GpuLog('D', "hwq: scheduling log entry #%ld: group %u context %p state %u, gpu timestamp %llu, index %u wrap %u; "
           "SCHEDULING_LOG_INTERRUPT %s", Nth, G->Handle, G->SchedLogContext, State, GpuTicks, Cursor.EntryIndex,
           Cursor.WraparoundCount, (Cursor.Interrupt == 0) ? "not due" : (Reported ? "reported" : "NOT reported"));
  }
}
