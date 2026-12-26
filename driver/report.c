// report.c：完成上报的唯一路径（SynchronizeExecution → NotifyInterrupt → QueueDpc 的同步例程）与每节点的中断上报器
//   （DMA_COMPLETED、DMA_PREEMPTED、DMA_PAGE_FAULTED），图形节点与视频节点共用。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-FENCE、KMD-HW-IRQ、VID-ENG-NODE
//
// 原型在 wddmif.h 第 10.1 节与 hwq_calc.h（RkgNotifyInterruptValue）。调用方：hwq.c、submit.c、vdec.c、dispout_irq.c、
// dispout_pfn.c 与 ddi.c 的 PreemptCommand。日志串的 "ddi:" 前缀照旧（tools/lib/kernel-faults.ps1 等按它认行）。
#include "wddmif.h"
#include "video.h"            // 视频节点的主引擎与最后完成值（RkgVidJobEngineOfNode、Eng[].VidLastFence）；节点表经 RKG_CORE_HOOKS.VidNodeTable
#include "core_hooks.h"       // RKG_CORE_HOOKS：视频节点表（VidNodeTable，video_hw.c 的 RkgVidNodeTableGet）
#include "hwq_calc.h"         // 引擎复位窗口的上报门控（RkgHwqWinGateSync / RkgHwqWinGateLog，实体在 hwq.c）

// =====================================================================================================================
// 完成上报（唯一的上报路径：SynchronizeExecution → NotifyInterrupt → QueueDpc；DPC 里的 NotifyDpc 在 hw.c）
// =====================================================================================================================

typedef struct _RKG_NOTIFY_CTX {
  PGPU_DEVICE                      Dev;
  DXGKARGCB_NOTIFY_INTERRUPT_DATA  Data;
  ULONG64                          Value;   // 复位窗口门控用的值（见 hwq_calc.h 的 RkgNotifyInterruptValue）
  RKG_HWQ_WIN_NOTE                 Note;    // 门控的结论（同步例程里填，放锁之后写日志）
} RKG_NOTIFY_CTX;

// 同步例程（DIRQL，与 ISR 互斥）。DxgkCbNotifyInterrupt 只能在 ISR 或这里调，之后必须调 DxgkCbQueueDpc
// （d3dkmddi.h 的 DXGKCB_NOTIFY_INTERRUPT、dispmprt.h 的 DXGKCB_QUEUE_DPC）。
// 先过引擎复位窗口的门控（hwq.c 的 RkgHwqWinGateSync）：窗口表也只在同步例程里改，判定与上报在同一次持中断锁里做完，
// 不会与 ResetHwEngine / ResumeHwEngine 的开关窗口交错。门控截下的上报不调 NotifyInterrupt、不排 DPC。
static BOOLEAN
RkgNotifyInterruptSync (_In_ PVOID Ctx)
{
  RKG_NOTIFY_CTX *C = (RKG_NOTIFY_CTX *)Ctx;

  if (RkgHwqWinGateSync(&C->Data, C->Value, &C->Note) != RKG_HWQ_WIN_REPORT) {
    return TRUE;
  }
  C->Dev->Iface.DxgkCbNotifyInterrupt(C->Dev->DxgkDeviceHandle, &C->Data);
  InterlockedIncrement(&C->Dev->Diag.NotifyInterrupt);
  (VOID)C->Dev->Iface.DxgkCbQueueDpc(C->Dev->DxgkDeviceHandle);
  return TRUE;
}

// 经同步例程报一次中断事件；没送出去（同步回调失败）返回 FALSE 并记 'E'（≤ DISPATCH）。不是 static：wddmif.h 声明，
// submit.c 的退役表、抢占与页错误上报也调用
BOOLEAN
RkgNotifyInterrupt (_In_ PGPU_DEVICE Dev, _In_ const DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data)
{
  return RkgNotifyInterruptValue(Dev, Data, 0ull);
}

// 带值版本（hwq_calc.h）：Value 只交给复位窗口的门控。被门控截下时返回 FALSE，原因由 hwq.c 的 RkgHwqWinGateLog 写（同一原因
// 只写第一次），调用方按"没送出"处理：每节点上报器不写回最后上报值，补报时按压住过的最大值再走一遍单调判定。
BOOLEAN
RkgNotifyInterruptValue (_In_ PGPU_DEVICE Dev, _In_ const DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data, _In_ ULONG64 Value)
{
  RKG_NOTIFY_CTX C;

  if (Dev->Iface.DxgkCbNotifyInterrupt == NULL || Dev->Iface.DxgkCbQueueDpc == NULL) {
    GpuLog('E', "ddi: notify interrupt type %d before StartDevice: dropped", (int)Data->InterruptType);
    return FALSE;
  }
  RtlZeroMemory(&C, sizeof(C));
  C.Dev = Dev;
  C.Data = *Data;
  C.Value = Value;
  if (!RkgDxgkSynchronize(Dev, RkgNotifyInterruptSync, &C)) {
    GpuLog('E', "ddi: DxgkCbSynchronizeExecution failed: interrupt type %d not reported", (int)Data->InterruptType);
    return FALSE;
  }
  if (C.Note.Action != RKG_HWQ_WIN_REPORT) {
    RkgHwqWinGateLog(&C.Note);
    return FALSE;
  }
  return TRUE;
}

// ---- 每节点的中断上报器 ---------------------------------------------------------------------------------------------
// 三种节点完成通知（DMA_COMPLETED、DMA_PREEMPTED、DMA_PAGE_FAULTED）只经下面三个入口送出。载荷的字段属于同一个节点
// [SDK: shared/d3dkmddi.h 的 DXGKARGCB_NOTIFY_INTERRUPT_DATA]：栅栏号、节点序与"最后完成的栅栏号"都按入参的节点取，不跨节点混用。
// 每个节点一把最低层自旋锁（GPU_DEVICE.ReportLock[节点序]），锁内依次读该节点的最后上报值、判单调、经同步例程上报、
// 写回，四步不被同一节点的另一条上报插入。不加锁时两条路径会各自读到同一个旧值、都判为超前，后报的那一条编号可能
// 更小，系统判 0x119 子类型 1。持锁时只调 RkgNotifyInterrupt（同步例程在 DIRQL 调 DxgkCbNotifyInterrupt 与
// DxgkCbQueueDpc），不拿别的锁；锁序见 wddmif.h。≤ DISPATCH。
// 最后上报值的存放处：节点 0 是 Dev->LastCompletedFenceId（TDR、单引擎复位与诊断都读它），节点 1～3 是节点表给该节点的视频引擎的
// GPU_VIDEO.Eng[引擎号].VidLastFence。节点 0 的值另有一处写：单引擎复位（submit.c 的 RkgRetireEngineReset）在 RetireLock
// 下把它置为 LastAbortedFenceId；节点 0 的三种上报都在 RetireLock 下调用，不会与这次写交错。
// 三个上限都跟随主引擎数（video_calc.h 的 RKG_VID_ENGINE_MASTER_COUNT）：有中断上报器的节点数（rk3588gpu.h）、
// 可抢占的视频节点上限（wddmif.h 不能包含 video_calc.h，保留字面量）与节点序上限。第二引擎（vdec1 与编码核 1）
// 不产生自己的节点，加它们的描述不改这些上限。它们是上限，报给系统的节点数仍是节点表的 Count。节点数不能超过
// 系统的节点上限 DXGK_MAX_ASYMETRICAL_PROCESSING_NODES（64）[SDK: shared/d3dkmddi.h]，节点表按引擎号的上界
// 定长，同样在内
C_ASSERT(RKG_REPORT_NODES == 1u + RKG_VID_ENGINE_MASTER_COUNT);
C_ASSERT(RKG_PREEMPT_VIDEO_NODE_MAX == RKG_VID_ENGINE_MASTER_COUNT);
C_ASSERT(RKG_PREEMPT_VIDEO_NODE_MAX == RKG_VID_NODE_MAX);
C_ASSERT(RKG_REPORT_NODES == RKG_VID_NODE_COUNT_MAX);
C_ASSERT(1u + RKG_VID_ENGINE_SLOTS <= DXGK_MAX_ASYMETRICAL_PROCESSING_NODES);

static volatile LONG *
RkgReportLastOf (_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal)
{
  UINT EngIx;

  if (NodeOrdinal == 0u) {
    return &Dev->LastCompletedFenceId;
  }
  EngIx = (UINT)RkgVidJobEngineOfNode(Dev->CoreHooks->VidNodeTable(Dev), NodeOrdinal);   // 节点序 → 引擎号按节点表
  return (EngIx < (UINT)RKG_VID_ENGINE_COUNT) ? &Dev->Vid->Eng[EngIx].VidLastFence : NULL;
}

// 节点序没有上报器（不是 0，也不是节点表里的视频节点）：调用点漏判，载荷不送出。原因行只写第一次，之后计数
static volatile LONG RkgReportBadNode;

static VOID
RkgReportBadNodeLog (_In_z_ PCSTR What, _In_ UINT NodeOrdinal, _In_ UINT FenceId)
{
  if (InterlockedIncrement(&RkgReportBadNode) == 1) {
    GpuLog('W', "ddi: %s fence %u not reported: field NodeOrdinal %u has no reporter (nodes 0..%u); later occurrences "
           "of this reason are only counted", What, FenceId, NodeOrdinal, (UINT)RKG_REPORT_NODES - 1u);
  }
}

BOOLEAN
RkgReportCompleted (_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal, _In_ UINT FenceId)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;
  volatile LONG                  *Last = RkgReportLastOf(Dev, NodeOrdinal);
  LONG                            Was;
  uint32_t                        LastReported = 0;
  BOOLEAN                         Sent = FALSE;
  KIRQL                           Irql;

  if (Last == NULL) {
    RkgReportBadNodeLog("DMA_COMPLETED", NodeOrdinal, FenceId);
    return FALSE;
  }
  KeAcquireSpinLock(&Dev->ReportLock[NodeOrdinal], &Irql);
  Was = *Last;
  if (RkgFenceReportCompleted((uint32_t)FenceId, (uint32_t)Was, &LastReported) == RKG_FENCE_REPORT_SKIP) {
    KeReleaseSpinLock(&Dev->ReportLock[NodeOrdinal], Irql);
    GpuLog('W', "ddi: node %u DMA_COMPLETED fence %u is not after the last reported %ld: not reported", NodeOrdinal,
           FenceId, Was);
    return FALSE;
  }
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_DMA_COMPLETED;
  D.DmaCompleted.SubmissionFenceId = FenceId;
  D.DmaCompleted.NodeOrdinal = NodeOrdinal;
  D.DmaCompleted.EngineOrdinal = 0;
  if (RkgNotifyInterrupt(Dev, &D)) {
    InterlockedExchange(Last, (LONG)LastReported);
    Sent = TRUE;
    if (NodeOrdinal == 0u) {
      InterlockedExchange64(&Dev->Node0ProgressAt, (LONG64)GpuNow100ns());   // 抢占的回报期限按它算（render.h）
    }
  }
  KeReleaseSpinLock(&Dev->ReportLock[NodeOrdinal], Irql);
  return Sent;
}

BOOLEAN
RkgReportPreempted (_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal, _In_ UINT PreemptionFenceId,
                    _Out_opt_ PUINT LastCompleted)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;
  volatile LONG                  *Last = RkgReportLastOf(Dev, NodeOrdinal);
  BOOLEAN                         Sent;
  KIRQL                           Irql;

  if (LastCompleted != NULL) {
    *LastCompleted = 0;
  }
  if (Last == NULL) {
    RkgReportBadNodeLog("DMA_PREEMPTED", NodeOrdinal, PreemptionFenceId);
    return FALSE;
  }
  KeAcquireSpinLock(&Dev->ReportLock[NodeOrdinal], &Irql);
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_DMA_PREEMPTED;
  D.DmaPreempted.PreemptionFenceId = PreemptionFenceId;
  // 抢占前最后完成的提交 [SDK: shared/d3dkmddi.h 的 DXGKARGCB_NOTIFY_INTERRUPT_DATA.DmaPreempted] = 该节点已报出的最后完成值
  D.DmaPreempted.LastCompletedFenceId = (UINT)*Last;
  D.DmaPreempted.NodeOrdinal = NodeOrdinal;
  D.DmaPreempted.EngineOrdinal = 0;
  Sent = RkgNotifyInterrupt(Dev, &D);
  if (Sent && NodeOrdinal == 0u) {
    InterlockedExchange64(&Dev->Node0ProgressAt, (LONG64)GpuNow100ns());     // 抢占完成也算进展（render.h）
  }
  KeReleaseSpinLock(&Dev->ReportLock[NodeOrdinal], Irql);
  if (LastCompleted != NULL) {
    *LastCompleted = D.DmaPreempted.LastCompletedFenceId;
  }
  return Sent;
}

BOOLEAN
RkgReportPageFaulted (_In_ PGPU_DEVICE Dev, _In_ UINT NodeOrdinal, _In_ const RKG_PF_REPORT *P, _Out_opt_ PUINT Reported,
                      _Out_opt_ PBOOLEAN Raised)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA D;
  volatile LONG                  *Last = RkgReportLastOf(Dev, NodeOrdinal);
  LONG                            Was;
  uint32_t                        Report = 0;
  uint32_t                        LastReported = 0;
  uint32_t                        Kind;
  BOOLEAN                         Sent;
  KIRQL                           Irql;

  if (Reported != NULL) {
    *Reported = 0;
  }
  if (Raised != NULL) {
    *Raised = FALSE;
  }
  if (Last == NULL) {
    RkgReportBadNodeLog("DMA_PAGE_FAULTED", NodeOrdinal, P->FenceId);
    return FALSE;
  }
  KeAcquireSpinLock(&Dev->ReportLock[NodeOrdinal], &Irql);
  Was = *Last;
  Kind = RkgFenceReportFaulted((uint32_t)P->FenceId, (uint32_t)Was, &Report, &LastReported);
  RtlZeroMemory(&D, sizeof(D));
  D.InterruptType = DXGK_INTERRUPT_DMA_PAGE_FAULTED;
  D.DmaPageFaulted.FaultedFenceId = (UINT)Report;
  D.DmaPageFaulted.FaultedPrimitiveAPISequenceNumber = ~0ull;   // DXGK_PRIMITIVE_API_SEQUENCE_NUMBER_UNKNOWN（d3dkmdt.h）
  D.DmaPageFaulted.FaultedPipelineStage = DXGK_RENDER_PIPELINE_STAGE_UNKNOWN;
  D.DmaPageFaulted.FaultedBindTableEntry = ~0u;                 // DXGK_BIND_TABLE_ENTRY_UNKNOWN（d3dkmdt.h）
  D.DmaPageFaulted.PageFaultFlags = P->Flags;
  D.DmaPageFaulted.FaultedVirtualAddress = P->Va;
  D.DmaPageFaulted.NodeOrdinal = NodeOrdinal;
  D.DmaPageFaulted.EngineOrdinal = 0;
  D.DmaPageFaulted.PageTableLevel = P->PageTableLevel;
  D.DmaPageFaulted.FaultErrorCode = P->ErrorCode;
  D.DmaPageFaulted.FaultedProcessHandle = P->Process;
  Sent = RkgNotifyInterrupt(Dev, &D);
  if (Sent) {
    InterlockedExchange(Last, (LONG)LastReported);
  }
  KeReleaseSpinLock(&Dev->ReportLock[NodeOrdinal], Irql);
  if (Kind == RKG_FENCE_REPORT_RAISED && InterlockedIncrement(&Dev->ReportFaultRaised[NodeOrdinal]) == 1) {
    GpuLog('W', "ddi: node %u page fault fence %u is below the last reported %ld: reported %u instead (the system takes "
           "the faulted fence as the node's completed fence, a lower number is an invalid fence ID: 0x119 subtype 1); "
           "later occurrences of this reason are only counted", NodeOrdinal, P->FenceId, Was, (UINT)Report);
  }
  if (Reported != NULL) {
    *Reported = (UINT)Report;
  }
  if (Raised != NULL) {
    *Raised = (Kind == RKG_FENCE_REPORT_RAISED) ? TRUE : FALSE;
  }
  return Sent;
}

// 节点 0 的 DMA_COMPLETED："连续完成的最大 fence"由 submit.c 的退役表算好再交来，调用者持 Eng->RetireLock。
VOID
RkgReportDmaCompleted (_In_ PGPU_DEVICE Dev, _In_ UINT FenceId)
{
  (VOID)RkgReportCompleted(Dev, 0u, FenceId);
}
