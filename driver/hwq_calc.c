// hwq_calc.c：硬件调度开关与特性握手的纯判定；硬件上下文与硬件队列的参数判定与队列号分配。
// 本文件的函数都不带状态。
// 提交到硬件队列的入参判定、入队路由与进度栅栏的顺序。
// 优先级带与调度属性的判定（带 → 档位、量子与宽限期 → 时间片、取槽 rank）。
// 上下文挂起恢复的四种现场。
// 引擎复位的上下文作废判定、恢复引擎的判定、TDR 载荷的读取判定。
// 内核提交的写栅栏记录——追加判定、载荷的编码与解码、执行时的写值判定、序号回绕、登记表的登记与查对。
// 调度日志的入参判定、32 字节条目的编码与解码、原子头的环形游标。
// 拆硬件队列：组里的作业怎样了结、CS 号怎样收回（RkgHwqDestroyPlan / RkgHwqIndexPlan）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// HwSch 取值的四条（没有或 0、2、1、其它）见 RkgHwSchRegMap；特性查询用头文件的 DXGKARGCB_ISFEATUREENABLED
// [SDK: shared/d3dkmddi.h]，回调在 2.6 接口块 [SDK: km/dispmprt.h]，
// DXGK_FEATURE_HWSCH 在 2.6 起就有 [SDK: shared/d3dukmdt.h]，
// 节点元数据的三个位 [SDK: shared/d3dkmdt.h 的 DXGK_NODEMETADATA_FLAGS]。
// 硬件上下文的私有数据沿用建上下文的 RKG_CTX_PRIV 格式，硬件队列的私有数据是 RKG_HWQ_PRIV；
// 队列上限来自 D3DKMDDI 的每组 CS 数（引擎的 CsSlotCount = min(cs_slot_count, 8)，见 engine.c 与 render.h）。
// 本文件不包含 rk3588gpu.h / ntddk.h，类型用 uint32_t / uint64_t，才能进主机单测 test/run-core.ps1 的 KMD-HWS-VER、KMD-HWS-HWQ 与 KMD-HWS-SUB 组。
// 文档：KMD-HWS
#include "hwq.h"
#include "hwq_calc.h" // 引擎复位窗口里的上报判定（RkgHwqWinPlan 等）
#include "jobseq.h"   // JS_FENCE_BYTES：有组队列上追加的写栅栏指令长度
#include "killplan.h" // 杀组之后的上报判定（RkgKillReportPlan），硬件调度的一支是本文件的 RkgHwqJobTimeoutPlan

// 硬件队列提交的私有数据沿用 RKG_SUB_PRIV 的格式，只用一个子队列项：长度 = 头 16 B + 一项 40 B。
RKGPU_W_STATIC_ASSERT(RKG_HWQ_SUB_PRIV_BYTES == 16u + sizeof(RKG_SUB_QUEUE), "hw queue submit private data is header + one queue entry");

// 注册表原值换算成内部开关值。一次性开关（2）要先把注册值写回 0：整机复位后再开机时，驱动读到的就是 0，
// 硬件调度保持关闭，不必在别的系统里改文件。写回失败时不能保证这一点，因此按 0 处理。3 是"只询问"，换算成内部的 2。
// 其余取值（没有、0、1、非法值）原样交给 RkgHwSchPlan，非法值的原因由它给。
uint32_t
RkgHwSchRegMap (uint32_t Present, uint32_t RegValue, uint32_t WriteOk, RKG_HWSCH_MAP *Out)
{
  RKG_HWSCH_MAP M;

  M.WriteBack = 0u;
  M.Present = (Present != 0u) ? 1u : 0u;
  M.Value = (Present != 0u) ? RegValue : 0u;
  M.Reason = RKG_HWSCH_MAP_PLAIN;
  if (Present != 0u && RegValue == RKG_HWSCH_REG_ONCE) {
    M.WriteBack = 1u;
    M.Value = (WriteOk != 0u) ? RKG_HWSCH_ON : RKG_HWSCH_OFF;
    M.Reason = (WriteOk != 0u) ? RKG_HWSCH_MAP_ONCE_ON : RKG_HWSCH_MAP_ONCE_FAILED;
  } else if (Present != 0u && RegValue == RKG_HWSCH_REG_QUERY) {
    M.Value = RKG_HWSCH_QUERY_ONLY;
    M.Reason = RKG_HWSCH_MAP_QUERY;
  }
  if (Out != NULL) {
    *Out = M;
  }
  return M.Reason;
}

const char *
RkgHwSchMapName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWSCH_MAP_PLAIN:       return "used as read";
    case RKG_HWSCH_MAP_ONCE_ON:     return "one-shot: written back to 0, switch 1 for this driver load";
    case RKG_HWSCH_MAP_ONCE_FAILED: return "one-shot: writing 0 back failed, switch 0";
    case RKG_HWSCH_MAP_QUERY:       return "query only (internal switch 2)";
    default:                        return "?";
  }
}

// 开关归一（内部开关值）：没有这个值按缺省报告支持（同 1）；显式写 0 与 0、1、2 以外的值回 0 档（不询问系统、
// 不声明支持）。1 与 2 原样保留，两者在 StartDevice 里都询问系统，区别只在允不允许声明。
uint32_t
RkgHwSchNormalize (uint32_t Present, uint32_t Value)
{
  if (Present == 0) {
    return RKG_HWSCH_ON;
  }
  if (Value == RKG_HWSCH_ON || Value == RKG_HWSCH_QUERY_ONLY) {
    return Value;
  }
  return RKG_HWSCH_OFF;
}

// 判定顺序：开关 → 回调是否成功 → 系统答复。回调失败时 Enabled 不可信，按不允许处理并单列原因，
// 免得把"回调失败"写成"系统不允许"。
uint32_t
RkgHwSchPlan (uint32_t Present, uint32_t Value, uint32_t OsAllows, uint32_t CallbackOk, RKG_HWSCH_PLAN *Out)
{
  if (Out == NULL) {
    return RKG_HWSCH_R_OFF;
  }
  Out->Mode = RkgHwSchNormalize(Present, Value);
  Out->Query = (Out->Mode == RKG_HWSCH_OFF) ? 0u : 1u;
  Out->Declare = 0;
  if (Out->Mode == RKG_HWSCH_OFF) {
    // Present 且 Value 不是 0 却没有归一成 1、2：值是 0、1、2 以外的数
    Out->Reason = (Present != 0 && Value != 0) ? RKG_HWSCH_R_BAD_SWITCH : RKG_HWSCH_R_OFF;
  } else if (Out->Mode == RKG_HWSCH_QUERY_ONLY) {
    Out->Reason = RKG_HWSCH_R_QUERY_ONLY;
  } else if (CallbackOk == 0) {
    Out->Reason = RKG_HWSCH_R_CALLBACK;
  } else if (OsAllows == 0) {
    Out->Reason = RKG_HWSCH_R_OS_DENIED;
  } else {
    Out->Reason = RKG_HWSCH_R_ENABLED;
    Out->Declare = 1;
  }
  return Out->Reason;
}

const char *
RkgHwSchReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWSCH_R_OFF:        return "switch off";
    case RKG_HWSCH_R_BAD_SWITCH: return "switch value not 0, 1, 2 or 3 (treated as 0)";
    case RKG_HWSCH_R_QUERY_ONLY: return "switch 3: query the OS only, no support declared";
    case RKG_HWSCH_R_ENABLED:    return "the OS allows hardware scheduling";
    case RKG_HWSCH_R_OS_DENIED:  return "the OS does not allow hardware scheduling";
    case RKG_HWSCH_R_CALLBACK:   return "the OS feature query failed";
    default:                     return "?";
  }
}

// 三个位的取值：ContextSchedulingSupported = 1、RingBufferFenceRelease = 1、
// MaxInFlightHwQueueBuffers = 0。不声明时三位全 0，节点不报硬件调度能力。
void
RkgHwSchNodeFlags (uint32_t Declare, RKG_HWSCH_NODE *Out)
{
  if (Out == NULL) {
    return;
  }
  Out->ContextSchedulingSupported = (Declare != 0) ? 1u : 0u;
  Out->RingBufferFenceRelease     = (Declare != 0) ? 1u : 0u;
  Out->MaxInFlightHwQueueBuffers  = 0u;
}

// ---- 硬件上下文与硬件队列 ---------------------------------------------------------------------------------------

// 硬件上下文：长度 0 走缺省参数；0 < 长度 < sizeof(RKG_CTX_PRIV) 拒绝；长度够时核 Magic / Version / Flags 与
// QueueCount（0 或超过 Limit 拒绝，1..Limit 原样用）。超长只取前缀（调用方拷贝时截断），与建上下文同一条规则。
uint32_t
RkgHwCtxPlan (uint32_t PrivLen, uint32_t Magic, uint32_t Version, uint32_t Flags,
              uint32_t PrivQueueCount, uint32_t Limit, RKG_HWCTX_PLAN *Out)
{
  if (Out == NULL) {
    return RKG_HWCTX_R_OK;
  }
  Out->Action = RKG_HWCTX_A_DEFAULT;
  Out->Reason = RKG_HWCTX_R_OK;
  Out->QueueCount = 1u;
  if (PrivLen == 0u) {
    return Out->Reason;                              // 没有私有数据：缺省 1 个队列
  }
  if (PrivLen < (uint32_t)sizeof(RKG_CTX_PRIV)) {
    Out->Action = RKG_HWCTX_A_REJECT;
    Out->Reason = RKG_HWCTX_R_SHORT;
    return Out->Reason;
  }
  if (Magic != RKG_CTX_PRIV_MAGIC || Version != RKG_CTX_PRIV_VERSION || Flags != 0u) {
    Out->Action = RKG_HWCTX_A_REJECT;
    Out->Reason = RKG_HWCTX_R_FIELDS;
    return Out->Reason;
  }
  if (PrivQueueCount == 0u || PrivQueueCount > Limit) {
    Out->Action = RKG_HWCTX_A_REJECT;
    Out->Reason = RKG_HWCTX_R_QCOUNT;
    return Out->Reason;
  }
  Out->Action = RKG_HWCTX_A_USE_PRIV;
  Out->QueueCount = PrivQueueCount;
  return Out->Reason;
}

// 队列号：组建成时已有 UsedCount 个（0..UsedCount-1 被占），硬件队列取下一个号；上限内返回 UsedCount，满返回 NO_INDEX。
uint32_t
RkgHwQueueAllocIndex (uint32_t UsedCount, uint32_t Limit)
{
  return (UsedCount < Limit) ? UsedCount : RKG_HWQ_NO_INDEX;
}

// 硬件队列：长度 0 走缺省（优先级 0、环 64 KiB）；0 < 长度 < sizeof(RKG_HWQ_PRIV) 拒绝；长度够时核
// Magic / Version / Flags、Priority（0..15）与 RingSize（规则核对结果由调用方给，见 hwq.h 的说明）。超长取前缀。
uint32_t
RkgHwQueuePrivPlan (uint32_t PrivLen, uint32_t Magic, uint32_t Version, uint32_t Flags,
                    uint32_t Priority, uint32_t RingSize, uint32_t RingSizeValid, RKG_HWQ_PLAN *Out)
{
  if (Out == NULL) {
    return RKG_HWQ_R_OK;
  }
  Out->Action = RKG_HWQ_A_DEFAULT;
  Out->Reason = RKG_HWQ_R_OK;
  Out->Priority = 0u;
  Out->RingSize = 0x10000u;                          // 64 KiB = 规则上限（jobseq.h 的 JS_RING_MAX_SIZE）
  if (PrivLen == 0u) {
    return Out->Reason;                              // 没有私有数据：缺省优先级与环长
  }
  if (PrivLen < (uint32_t)sizeof(RKG_HWQ_PRIV)) {
    Out->Action = RKG_HWQ_A_REJECT;
    Out->Reason = RKG_HWQ_R_SHORT;
    return Out->Reason;
  }
  if (Magic != RKG_HWQ_PRIV_MAGIC || Version != RKG_HWQ_PRIV_VERSION || Flags != 0u) {
    Out->Action = RKG_HWQ_A_REJECT;
    Out->Reason = RKG_HWQ_R_FIELDS;
    return Out->Reason;
  }
  if (Priority > 0xFu) {
    Out->Action = RKG_HWQ_A_REJECT;
    Out->Reason = RKG_HWQ_R_PRIO;
    return Out->Reason;
  }
  if (RingSizeValid == 0u) {
    Out->Action = RKG_HWQ_A_REJECT;
    Out->Reason = RKG_HWQ_R_RING;
    return Out->Reason;
  }
  Out->Action = RKG_HWQ_A_USE_PRIV;
  Out->Priority = Priority;
  Out->RingSize = RingSize;
  return Out->Reason;
}

// 硬件调度一族 DDI 的名字（"ddi counts" 行）。名字与 wddmif.h RKG_DDI 表的拼写一致（去掉 RkgLog 包装的差异）。
const char *
RkgHwDdiName (uint32_t Slot)
{
  switch (Slot) {
    case RKG_HWDDI_CREATEHWCONTEXT:         return "CreateHwContext";
    case RKG_HWDDI_DESTROYHWCONTEXT:        return "DestroyHwContext";
    case RKG_HWDDI_CREATEHWQUEUE:           return "CreateHwQueue";
    case RKG_HWDDI_DESTROYHWQUEUE:          return "DestroyHwQueue";
    case RKG_HWDDI_SUBMITCOMMANDTOHWQUEUE:  return "SubmitCommandToHwQueue";
    case RKG_HWDDI_SETUPPRIORITYBANDS:      return "SetupPriorityBands";
    case RKG_HWDDI_NOTIFYFOCUSPRESENT:      return "NotifyFocusPresent";
    case RKG_HWDDI_SETCONTEXTSCHEDULING:    return "SetContextSchedulingProperties";
    case RKG_HWDDI_SUSPENDCONTEXT:          return "SuspendContext";
    case RKG_HWDDI_RESUMECONTEXT:           return "ResumeContext";
    case RKG_HWDDI_RESETHWENGINE:           return "ResetHwEngine";
    case RKG_HWDDI_RESUMEHWENGINE:          return "ResumeHwEngine";
    case RKG_HWDDI_SIGNALMONITOREDFENCE:    return "SignalMonitoredFence";
    case RKG_HWDDI_SETSCHEDULINGLOGBUFFER:  return "SetSchedulingLogBuffer";
    default:                                return "?";
  }
}

uint32_t
RkgHwqCreateHwContextEntry (const RKG_HWQ_CTX_ENTRY_INPUT *In, RKG_HWQ_CTX_ENTRY_PLAN *Out)
{
  if (Out == NULL) {
    return RKG_HWQ_CTX_ENTRY_R_OK;
  }
  Out->Action = RKG_HWQ_CTX_ENTRY_NOT_IMPLEMENTED;
  Out->Reason = RKG_HWQ_CTX_ENTRY_R_OK;
  Out->NodeOrdinal = 0u;
  Out->EngineAffinity = 0u;
  Out->Flags = 0u;
  Out->Private.Action = RKG_HWCTX_A_DEFAULT;
  Out->Private.Reason = RKG_HWCTX_R_OK;
  Out->Private.QueueCount = 1u;
  if (In == NULL) {
    Out->Reason = RKG_HWQ_CTX_ENTRY_R_NULL_ARG;
    return Out->Reason;
  }
  Out->NodeOrdinal = In->NodeOrdinal;
  Out->EngineAffinity = In->EngineAffinity;
  Out->Flags = In->Flags;
  (void)RkgHwCtxPlan(In->PrivLen, In->PrivMagic, In->PrivVersion, In->PrivFlags, In->PrivQueueCount, In->Limit,
                     &Out->Private);
  if (In->HandleKind == RKG_HWQ_CTX_HANDLE_NULL) {
    Out->Reason = RKG_HWQ_CTX_ENTRY_R_NULL_DEVICE;
    return Out->Reason;
  }
  if (In->HandleKind != RKG_HWQ_CTX_HANDLE_DEVICE) {
    Out->Reason = RKG_HWQ_CTX_ENTRY_R_NON_DEVICE;
    return Out->Reason;
  }
  if (In->ArgPresent == 0u) {
    Out->Reason = RKG_HWQ_CTX_ENTRY_R_NULL_ARG;
    return Out->Reason;
  }
  if (Out->Private.Action == RKG_HWCTX_A_REJECT) {
    switch (Out->Private.Reason) {
      case RKG_HWCTX_R_SHORT:   Out->Reason = RKG_HWQ_CTX_ENTRY_R_PRIV_SHORT; break;
      case RKG_HWCTX_R_QCOUNT:  Out->Reason = RKG_HWQ_CTX_ENTRY_R_PRIV_QCOUNT; break;
      default:                  Out->Reason = RKG_HWQ_CTX_ENTRY_R_PRIV_FIELDS; break;
    }
    return Out->Reason;
  }
  if (In->NodeOrdinal != 0u) {
    Out->Reason = RKG_HWQ_CTX_ENTRY_R_NODE;
    return Out->Reason;
  }
  Out->Action = RKG_HWQ_CTX_ENTRY_PROCEED;
  return Out->Reason;
}

// 按包装函数写出的调用号重核认可集合（dxgkrnl.sys 的反汇编结论）：
//   5110 CreateHwQueue：SUCCESS / NOT_IMPLEMENTED / NO_MEMORY；
//   5114 SetSchedulingLogBuffer、5115 SetupPriorityBands、5116 NotifyFocusPresent：同上一组；
//   5117 SetContextSchedulingProperties、5118 SuspendContext、5119 ResumeContext：SUCCESS / NOT_IMPLEMENTED。
// 其余入口的包装函数本次没核到（5132 ResetHwEngine 不过滤，5135 SignalMonitoredFence 的集合包含
// INSUFFICIENT_DMA_BUFFER），保持原值。
int32_t
RkgHwqDdiReturn (uint32_t Slot, int32_t Status)
{
  const int32_t Success = 0;
  const int32_t NotImplemented = (int32_t)0xC0000002u;
  const int32_t NoMemory = (int32_t)0xC0000017u;
  const int32_t Pending = 0x00000103;

  if (Slot == RKG_HWDDI_CREATEHWCONTEXT || Slot == RKG_HWDDI_DESTROYHWCONTEXT ||
      Slot == RKG_HWDDI_RESUMEHWENGINE) {
    return (Status == Success || Status == NotImplemented || Status == NoMemory) ? Status : NotImplemented;
  }
  if (Slot == RKG_HWDDI_CREATEHWQUEUE || Slot == RKG_HWDDI_SETUPPRIORITYBANDS ||
      Slot == RKG_HWDDI_SETSCHEDULINGLOGBUFFER || Slot == RKG_HWDDI_NOTIFYFOCUSPRESENT) {
    return (Status == Success || Status == NotImplemented || Status == NoMemory) ? Status : NotImplemented;
  }
  if (Slot == RKG_HWDDI_SUBMITCOMMANDTOHWQUEUE) {
    return (Status == Success || Status == NotImplemented) ? Status : NotImplemented;
  }
  if (Slot == RKG_HWDDI_SETCONTEXTSCHEDULING || Slot == RKG_HWDDI_RESUMECONTEXT) {
    return (Status == Success || Status == NotImplemented) ? Status : NotImplemented;
  }
  if (Slot == RKG_HWDDI_SUSPENDCONTEXT) {
    // 包装函数还放行 STATUS_PENDING（在槽时挂起交给调度线程，完成中断随后报）
    return (Status == Success || Status == NotImplemented || Status == Pending) ? Status : NotImplemented;
  }
  if (Slot == RKG_HWDDI_SIGNALMONITOREDFENCE) {
    switch ((uint32_t)Status) {
    case 0x00000000u: case 0xC0000002u: case 0xC0000008u: case 0xC0000017u: case 0xC000001Du: case 0xC0000096u:
    case 0xC000009Au: case 0xC01E0001u: case 0xC01E0008u: case 0xC01E0200u:
      return Status;
    default:
      return NotImplemented;
    }
  }
  return Status;                                     // ResetHwEngine 的包装函数不核返返回值，原样交回
}

// 规则与依据见 hwq.h。不返返回 STATUS_NOT_IMPLEMENTED：系统把它当成"已经交给 GPU"，这笔提交的进度栅栏永远不到。
int32_t
RkgHwqSubmitReturn (int32_t Status)
{
  const int32_t InvalidParameter = (int32_t)0xC000000Du;

  return (Status == 0) ? 0 : InvalidParameter;
}

uint32_t
RkgHwqRejectAction (uint32_t Seen)
{
  if (Seen == 1u) {
    return RKG_HWQ_REJECT_FIRST;
  }
  if (Seen != 0u && (Seen % 64u) == 0u) {
    return RKG_HWQ_REJECT_PERIODIC;
  }
  return RKG_HWQ_REJECT_SUPPRESS;
}

// ---- 硬件队列提交与进度栅栏 -------------------------------------------------------------------------------

// 提交入参的判定顺序：DMA 三样 → 私有数据（长度四档 + 字段）→ 进度栅栏两样。先核 DMA 是因为私有数据可以没有，
// 而环上要执行的就是这块缓冲：地址不 64 字节对齐、长度不是 8 的倍数或为 0，环上的命令流无法原子地执行。
// 私有数据的 Flags 分两档：0 是用户态提交；RKG_SUB_F_PRESENT_BLT 是 DxgkDdiPresent 的 GPU 拷贝路线写的呈现记录，
// 只在入参带 Present 一类的位（运行时的呈现提交）时收。记录同样只有一个子队列项；它的命令流在参数块之后：
// Present 前移 pDmaBuffer 的是参数块加指令区，SignalMonitoredFence 在其后追加写值指令并把 StreamSize 加长，运行时
// 按两次前移的总量提交 DmaBufferSize，所以命令流的末尾就是 DMA 缓冲的末尾。用户态提交的流与 DMA 入参一致。
// 收下时 Out->StreamAddr / StreamSize 是作业执行的范围。
uint32_t
RkgHwqSubmitCheck (const RKG_HWQ_SUB_INPUT *In, RKG_HWQ_SUB_PLAN *Out)
{
  uint64_t StreamAddr;
  uint64_t StreamSize;

  if (Out == NULL || In == NULL) {
    return RKG_HWQ_SUB_R_OK;
  }
  Out->Action = RKG_HWQ_SUB_A_REJECT;
  Out->Reason = RKG_HWQ_SUB_R_OK;
  Out->LatestFlush = 0u;
  Out->Flags = 0u;
  Out->Reserved = 0u;
  Out->StreamAddr = 0u;
  Out->StreamSize = 0u;
  StreamAddr = In->DmaVa;
  StreamSize = In->DmaSize;
  if (In->DmaSize == 0u) {
    Out->Reason = RKG_HWQ_SUB_R_DMA_ZERO;
    return Out->Reason;
  }
  if ((In->DmaVa & 63u) != 0u) {
    Out->Reason = RKG_HWQ_SUB_R_DMA_ALIGN;
    return Out->Reason;
  }
  if ((In->DmaSize & 7u) != 0u) {
    Out->Reason = RKG_HWQ_SUB_R_DMA_SIZE;
    return Out->Reason;
  }
  if (In->PrivLen != 0u) {
    if (In->PrivLen < RKG_HWQ_SUB_PRIV_BYTES) {
      Out->Reason = RKG_HWQ_SUB_R_PRIV_SHORT;
      return Out->Reason;
    }
    if (In->PrivMagic != RKG_SUB_PRIV_MAGIC || In->PrivVersion != RKG_SUB_PRIV_VERSION ||
        (In->PrivFlags != 0u && In->PrivFlags != RKG_SUB_F_PRESENT_BLT)) {
      Out->Reason = RKG_HWQ_SUB_R_PRIV_FIELDS;
      return Out->Reason;
    }
    if (In->PrivFlags == RKG_SUB_F_PRESENT_BLT && (In->SubmitFlags & RKG_HWQ_SUB_ARG_PRESENT_MASK) == 0u) {
      Out->Reason = RKG_HWQ_SUB_R_PRIV_PRESENT;      // 呈现记录只由运行时的呈现提交带来
      return Out->Reason;
    }
    if (In->PrivQueueCount != 1u) {
      Out->Reason = RKG_HWQ_SUB_R_PRIV_QUEUE;
      return Out->Reason;
    }
    if (In->PrivFlags == RKG_SUB_F_PRESENT_BLT) {
      // 呈现记录：流从 DMA 缓冲之内起、64 字节对齐、长度非 0 且是 8 的倍数，末尾正好是 DMA 缓冲的末尾
      if (In->PrivStreamAddr < In->DmaVa || (In->PrivStreamAddr & 63u) != 0u ||
          In->PrivStreamSize == 0u || (In->PrivStreamSize & 7u) != 0u ||
          In->PrivStreamAddr - In->DmaVa > In->DmaSize ||
          In->PrivStreamSize != In->DmaSize - (In->PrivStreamAddr - In->DmaVa)) {
        Out->Reason = RKG_HWQ_SUB_R_PRIV_STREAM;
        return Out->Reason;
      }
    } else if (In->PrivStreamAddr != In->DmaVa || In->PrivStreamSize != In->DmaSize) {
      Out->Reason = RKG_HWQ_SUB_R_PRIV_STREAM;
      return Out->Reason;
    }
    StreamAddr = In->PrivStreamAddr;
    StreamSize = In->PrivStreamSize;
    if ((In->PrivLatestFlush & RKG_HWQ_SUB_FLUSH_MASK) != 0u) {
      Out->Reason = RKG_HWQ_SUB_R_PRIV_FLUSH;
      return Out->Reason;
    }
    Out->LatestFlush = In->PrivLatestFlush & ~RKG_HWQ_SUB_FLUSH_MASK;
    Out->Flags = In->PrivFlags;
  }
  if (In->FenceCpuVa == 0u || (In->FenceCpuVa & 7u) != 0u) {
    Out->Reason = RKG_HWQ_SUB_R_FENCE_VA;            // 64 位原子写要求 8 字节对齐
    Out->Flags = 0u;
    return Out->Reason;
  }
  if (In->FenceId == 0u) {
    Out->Reason = RKG_HWQ_SUB_R_FENCE_ID;
    Out->Flags = 0u;
    return Out->Reason;
  }
  Out->Action = RKG_HWQ_SUB_A_ACCEPT;
  Out->StreamAddr = StreamAddr;
  Out->StreamSize = StreamSize;
  return Out->Reason;
}

uint32_t
RkgHwqSubmitPlan (uint64_t DmaVa, uint64_t DmaSize, uint32_t PrivLen, uint32_t PrivMagic, uint32_t PrivVersion,
                  uint32_t PrivFlags, uint32_t PrivQueueCount, uint64_t PrivStreamAddr, uint64_t PrivStreamSize,
                  uint32_t PrivLatestFlush, uint64_t FenceCpuVa, uint64_t FenceId, RKG_HWQ_SUB_PLAN *Out)
{
  RKG_HWQ_SUB_INPUT In;

  In.SubmitFlags = 0u;
  In.PrivLen = PrivLen;
  In.DmaVa = DmaVa;
  In.DmaSize = DmaSize;
  In.PrivMagic = PrivMagic;
  In.PrivVersion = PrivVersion;
  In.PrivFlags = PrivFlags;
  In.PrivQueueCount = PrivQueueCount;
  In.PrivStreamAddr = PrivStreamAddr;
  In.PrivStreamSize = PrivStreamSize;
  In.PrivLatestFlush = PrivLatestFlush;
  In.Reserved = 0u;
  In.FenceCpuVa = FenceCpuVa;
  In.FenceId = FenceId;
  return RkgHwqSubmitCheck(&In, Out);
}

// 入队路由：两个条件都成立才进待发链。组不能收活（销毁 / 判死 / 冷丢失）或队列号已被拆掉时当场作废——进度栅栏
// 由完成路径按序推进，系统不会一直等。
uint32_t
RkgHwqSubmitRoute (uint32_t GroupCanAccept, uint32_t QueueAlive)
{
  return (GroupCanAccept != 0u && QueueAlive != 0u) ? RKG_HWQ_ROUTE_PENDING : RKG_HWQ_ROUTE_CANCEL;
}

// 取出点所在作业的起点。用取模而不用掩码，作业长度不必是 2 的幂。
uint64_t
RkgHwqRingJobStart (uint64_t Extract, uint64_t JobBytes)
{
  return (JobBytes == 0u) ? Extract : Extract - (Extract % JobBytes);
}

// 写环前的环空间判定，规则、约束与开发板依据见 hwq.h。先核环长与作业长度，再核插入点的对齐、两个偏移的先后与占用，
// 最后按"写入后插入点 − 取出点所在作业的起点严格小于环长"给结论。之前已经到达环长的也判 FULL。
uint32_t
RkgHwqRingPlan (uint64_t RingSize, uint64_t Insert, uint64_t Extract, uint64_t JobBytes)
{
  uint64_t Held;

  if (RingSize == 0u || (RingSize & (RingSize - 1u)) != 0u || JobBytes == 0u || JobBytes >= RingSize) {
    return RKG_HWQ_RING_BAD_SIZE;
  }
  if ((Insert % JobBytes) != 0u) {
    return RKG_HWQ_RING_BAD_ALIGN;
  }
  if (Extract > Insert) {
    return RKG_HWQ_RING_BAD_EXTRACT;
  }
  if (Insert - Extract > RingSize) {
    return RKG_HWQ_RING_BAD_USED;
  }
  // Held 比 Insert − Extract 多出的部分小于 JobBytes，因此 Held + JobBytes 小于 RingSize 的三倍，不会溢出。
  Held = Insert - RkgHwqRingJobStart(Extract, JobBytes);
  return (Held + JobBytes < RingSize) ? RKG_HWQ_RING_WRITE : RKG_HWQ_RING_FULL;
}

const char *
RkgHwqRingPlanName (uint32_t Plan)
{
  switch (Plan) {
    case RKG_HWQ_RING_WRITE:       return "the job fits and insert - job start stays below the ring size";
    case RKG_HWQ_RING_FULL:        return "insert - (start of the job holding the extract) would reach the ring size";
    case RKG_HWQ_RING_BAD_EXTRACT: return "the extract offset is ahead of the insert offset";
    case RKG_HWQ_RING_BAD_USED:    return "insert - extract is already larger than the ring size";
    case RKG_HWQ_RING_BAD_SIZE:    return "the ring size is not a power of two or the job does not fit an empty ring";
    case RKG_HWQ_RING_BAD_ALIGN:   return "the insert offset is not a multiple of the job size, so the job start cannot be derived";
    default:                       return "?";
  }
}

// 跨组按提交号写环的逐项判定，规则见 hwq.h。先认本提交自己的项与提交号不更小的项（停下、放行），再跳过不挡的项。
uint32_t
RkgOrderGateStep (uint32_t EntryFence, uint32_t JobFence, uint32_t IsOwnEntry, int32_t Remaining, uint32_t Paging,
                  uint32_t SameGroup)
{
  if (IsOwnEntry != 0u || (int32_t)(EntryFence - JobFence) >= 0) {
    return RKG_ORDER_CLEAR;
  }
  if (Paging != 0u || Remaining <= 0 || SameGroup != 0u) {
    return RKG_ORDER_NEXT;
  }
  return RKG_ORDER_BLOCKED;
}

// 同一个作业只回收一次。判定的唯一输入是作业现在的归属（RKG_JOB.Owner / RKG_HWQ_JOB_*）：
//   QUEUE 还在组的队列链表上 → 先摘一次（SchedLock 下），再回收；
//   BATCH 已经由排空 / 拆除路径摘到本地批 → 直接回收，不再访问链表；
//   HWQ   还挂在硬件队列的待发表上 → 拒绝：待发表由 SubLock 护，只有排空 / 拆队列能摘它；
//   NONE  已经回收过（或从未挂链）→ 拒绝；没有归属的作业不能再被摘，否则 VRF 记 0x139 参数 3（链表项重复摘除）。
uint32_t
RkgHwqReclaimPlan (uint32_t Owner, RKG_HWQ_RECLAIM_PLAN *Out)
{
  RKG_HWQ_RECLAIM_PLAN P;

  P.NextOwner = RKG_HWQ_JOB_NONE;
  switch (Owner) {
    case RKG_HWQ_JOB_QUEUE:
      P.Action = RKG_HWQ_RECLAIM_UNLINK;
      break;
    case RKG_HWQ_JOB_BATCH:
      P.Action = RKG_HWQ_RECLAIM_FREE;
      break;
    case RKG_HWQ_JOB_HWQ:
      P.Action = RKG_HWQ_RECLAIM_HELD;
      break;
    default:
      P.Action = RKG_HWQ_RECLAIM_ALREADY;
      break;
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.Action;
}

const char *
RkgHwqReclaimName (uint32_t Action)
{
  switch (Action) {
    case RKG_HWQ_RECLAIM_UNLINK:  return "still on a group queue list, unlink once then reclaim";
    case RKG_HWQ_RECLAIM_FREE:    return "already off the lists in a local batch, reclaim now";
    case RKG_HWQ_RECLAIM_HELD:    return "still on the hardware queue staged list, the drain must take it off under SubLock first";
    case RKG_HWQ_RECLAIM_ALREADY: return "already reclaimed (or never linked), refusing a second reclaim";
    default:                      return "?";
  }
}

// 复位后的第一次排空要不要写首行。ResetFromTimeout 每轮把 Tdr.T0 写成新的时刻，重启成功后 Tdr.Stage
// 恒为 8，所以用 T0 而不是 Stage 区分两轮复位；LoggedT0 是已经写过首行的那一轮。窗口里（TdrActive != 0）与
// 重启阶段没走完（Stage < 5）时都不写；关闭硬件调度时没有硬件队列，也不写。
uint32_t
RkgHwqDrainFirstPlan (uint32_t HwSchActive, uint32_t TdrActive, uint32_t Stage,
                      uint64_t ResetT0, uint64_t LoggedT0, uint64_t *OutLoggedT0)
{
  if (OutLoggedT0 != NULL) {
    *OutLoggedT0 = LoggedT0;
  }
  if (HwSchActive == 0u || TdrActive != 0u || Stage < 5u || ResetT0 == 0u || ResetT0 == LoggedT0) {
    return RKG_HWQ_DRAIN_FIRST_IDLE;
  }
  if (OutLoggedT0 != NULL) {
    *OutLoggedT0 = ResetT0;
  }
  return RKG_HWQ_DRAIN_FIRST_LOG;
}

const char *
RkgHwqSubReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_SUB_R_OK:          return "accepted";
    case RKG_HWQ_SUB_R_DMA_ZERO:    return "the DMA buffer size is 0";
    case RKG_HWQ_SUB_R_DMA_ALIGN:   return "the DMA buffer address is not 64-byte aligned";
    case RKG_HWQ_SUB_R_DMA_SIZE:    return "the DMA buffer size is not a multiple of 8";
    case RKG_HWQ_SUB_R_PRIV_SHORT:  return "the private data is shorter than the header and one queue entry";
    case RKG_HWQ_SUB_R_PRIV_FIELDS: return "the private data magic, version or flags are wrong";
    case RKG_HWQ_SUB_R_PRIV_PRESENT:
      return "the private data carries RKG_SUB_F_PRESENT_BLT but the submission flags have no present bit";
    case RKG_HWQ_SUB_R_PRIV_QUEUE:  return "the private data queue count is not 1";
    case RKG_HWQ_SUB_R_PRIV_STREAM: return "the private data stream does not match the DMA buffer";
    case RKG_HWQ_SUB_R_PRIV_FLUSH:  return "the latest flush id has bits 24..30 set";
    case RKG_HWQ_SUB_R_FENCE_VA:    return "the progress fence cpu va is null or not 8-byte aligned";
    case RKG_HWQ_SUB_R_FENCE_ID:    return "the progress fence id is 0";
    default:                        return "?";
  }
}

// 完成顺序：只有比当前值大才写。同一队列的作业本应按序完成，扫描先看到大的值时把它写下去，此后读到的旧值
// 不再回退——栅栏的值就是"到这条提交为止都完成"。
uint32_t
RkgHwqProgressAdvance (uint64_t Current, uint64_t Incoming, uint64_t *Out)
{
  if (Incoming <= Current) {
    return 0u;
  }
  if (Out != NULL) {
    *Out = Incoming;
  }
  return 1u;
}

// 栅栏内存当前值的三档含义（规则见 hwq.h）：比较与 RkgHwqProgressAdvance 同一条，只多分出"全 1"一档。
// 全 1 是系统作废硬件上下文时写的哨兵，此后再也写不进；比要写的值更大的普通值说明系统已经替这一笔写过（或者这块
// 内存已经属于别人），两种情形都不该被当成"驱动把栅栏倒退了"。
uint32_t
RkgHwqFenceState (uint64_t Current, uint64_t Incoming)
{
  if (Current == 0xFFFFFFFFFFFFFFFFull) {
    return RKG_HWQ_FENCE_SATURATED;
  }
  return (Incoming <= Current) ? RKG_HWQ_FENCE_AHEAD : RKG_HWQ_FENCE_RAISE;
}

// 系统栅栏内存的比较交换写法（规则见 hwq.h）。每次交换失败都重读：别人写入的值可能已经不小于 Value，此时不写。
uint32_t
RkgHwqFenceRaiseWith (void *Ctx, RKG_HWQ_FENCE_READ_FN *Read, RKG_HWQ_FENCE_CAS_FN *Cas, uint64_t Value,
                      uint64_t *Before)
{
  uint64_t Current;
  uint64_t Write = 0;

  if (Before != NULL) {
    *Before = 0;
  }
  if (Read == NULL || Cas == NULL) {
    return 0u;
  }
  for (;;) {
    Current = Read(Ctx);
    if (RkgHwqProgressAdvance(Current, Value, &Write) == 0u) {
      if (Before != NULL) {
        *Before = Current;
      }
      return 0u;
    }
    if (Cas(Ctx, Write, Current) == Current) {
      if (Before != NULL) {
        *Before = Current;
      }
      return 1u;
    }
  }
}

// 调度线程轮末的落盘方式（规则见 hwq.h）。到期或有 'W' / 'E' 行时落盘：落盘线程在跑就只叫醒它，不在才同步写。
uint32_t
RkgSchedPersistPlan (const RKG_SCHED_PERSIST_IN *In)
{
  if (In == NULL || (In->NewData == 0u && In->Deferred == 0u)) {
    return RKG_SCHED_PERSIST_NONE;
  }
  if (In->Warn == 0u && In->Now - In->Last < In->PeriodTicks) {
    return RKG_SCHED_PERSIST_DEFER;
  }
  return (In->ThreadRunning != 0u) ? RKG_SCHED_PERSIST_KICK : RKG_SCHED_PERSIST_SYNC;
}

// 未绑槽作业看护的到期判定（规则见 hwq.h）。
uint32_t
RkgBindWatchPlan (const RKG_BIND_WATCH_IN *In, RKG_BIND_WATCH_PLAN *Out)
{
  RKG_BIND_WATCH_PLAN P;

  P.WaitedTicks = 0u; P.RearmTicks = 0u; P.Log = 0u; P.Wake = 0u; P.Rearm = 0u;
  if (In != NULL && In->Since != 0u && In->EngineReady != 0u) {
    P.WaitedTicks = (In->Now > In->Since) ? In->Now - In->Since : 0u;
    P.Rearm = 1u;
    if (P.WaitedTicks < In->LimitTicks) {
      P.RearmTicks = In->LimitTicks - P.WaitedTicks;   // 还没等满：到满的时刻再看
    } else {
      P.Wake = 1u;
      P.Log = (In->Logged != In->Since) ? 1u : 0u;      // 同一次等待只写一行
      P.RearmTicks = In->LimitTicks;                    // 仍在等：每个周期再叫醒一次
    }
    if (P.RearmTicks < 10000u) {
      P.RearmTicks = 10000u;
    }
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.Wake;
}

// 调度线程一轮的停顿判定（规则见 hwq.h）。超过上限的一轮都算 Slow（调用方用它计数）；写不写由限速决定：还没写过、
// 比已经写过的最长一轮更长（新纪录）、或距上一次写行已满 RKG_SCHED_STALL_LOG_MS 时写。
uint32_t
RkgSchedStallPlan (const RKG_SCHED_STALL_IN *In, RKG_SCHED_STALL_PLAN *Out)
{
  RKG_SCHED_STALL_PLAN P;

  P.ElapsedTicks = 0u; P.LateTicks = 0u; P.Slow = 0u; P.Log = 0u;
  if (In != NULL) {
    P.ElapsedTicks = (In->Now > In->WokeAt) ? In->Now - In->WokeAt : 0u;
    P.LateTicks = (In->WokeAt > In->WakeDue) ? In->WokeAt - In->WakeDue : 0u;
    if (P.ElapsedTicks >= In->LimitTicks) {
      P.Slow = 1u;
      if (In->RecordTicks == 0u || P.ElapsedTicks > In->RecordTicks || In->LastLogAt == 0u ||
          In->Now - In->LastLogAt >= In->LogPeriodTicks) {
        P.Log = 1u;
      }
    }
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.Log;
}

// ---- 完成与故障的上报 ---------------------------------------------------------------------------------------

// 页错误归属：肇事作业是硬件队列的作业才改报 HWQUEUE_PAGE_FAULTED；否则软件调度的路径一字不动。
// 进度值与队列句柄都齐时才载 FaultedHwQueue；缺一样就置 FENCE_INVALID，改载组的硬件上下文（SDK 的联合体规定：
// FENCE_INVALID 不置时这个字段是 FaultedHwQueue，置了而 HW_CONTEXT_VALID 也是它）
// [SDK: shared/d3dkmddi.h 的 DXGKARGCB_NOTIFY_INTERRUPT_DATA]。硬件调度下连硬件上下文都没有时不报：系统没有可归属的对象就判 0x119/0xD。
uint32_t
RkgHwqFaultPlan (uint32_t FoundHwJob, uint64_t Progress, uint64_t RtHandle, uint32_t HwSchActive,
                 uint64_t HwContext, RKG_HWQ_FAULT_PLAN *Out)
{
  if (Out == NULL) {
    return RKG_HWQ_FAULT_DMA;
  }
  Out->Progress = 0u;
  Out->RtHandle = 0u;
  Out->HwContext = 0u;
  Out->FenceInvalid = 0u;
  Out->HwContextValid = 0u;
  Out->Report = 1u;
  Out->Kind = (FoundHwJob != 0u || HwSchActive != 0u) ? RKG_HWQ_FAULT_HWQUEUE : RKG_HWQ_FAULT_DMA;
  if (Out->Kind == RKG_HWQ_FAULT_DMA) {
    return Out->Kind;                                // 软件调度：调用方仍然报 DMA_PAGE_FAULTED
  }
  if (FoundHwJob != 0u && Progress != 0u && RtHandle != 0u) {
    Out->Progress = Progress;                        // 肇事作业找到了：载队列句柄，不带 FENCE_INVALID
    Out->RtHandle = RtHandle;
    return Out->Kind;
  }
  Out->FenceInvalid = 1u;
  if (HwContext != 0u) {
    Out->HwContextValid = 1u;                        // 没有队列句柄时至少载硬件上下文
    Out->HwContext = HwContext;
    return Out->Kind;
  }
  Out->Report = 0u;                                  // 两样都没有：报了系统也判非法，只记日志
  return Out->Kind;
}

// 软件调度的页错误载荷：写访问置 WRITE；找不到肇事作业时置 FENCE_INVALID。规则与依据见 hwq.h 的声明处。
uint32_t
RkgDmaFaultPlan (uint32_t FenceValid, uint32_t Write, RKG_DMA_FAULT_PLAN *Out)
{
  if (Out == NULL) {
    return 0u;
  }
  Out->Flags = (Write != 0u) ? RKG_PF_WRITE : 0u;
  Out->Report = 1u;
  if (FenceValid == 0u) {
    Out->Flags |= RKG_PF_FENCE_INVALID;
    Out->Report = 0u;                                // 系统把它搬进硬件队列的页错误 DPC，判 0x119/0xD
  }
  return Out->Report;
}

// 肇事作业的挑法见 hwq.h 的 RKG_FAULT_CAND。
uint32_t
RkgFaultCulpritPick (const RKG_FAULT_CAND *Cands, uint32_t Count)
{
  uint32_t Best = Count;
  uint32_t i;

  if (Cands == NULL) {
    return Count;
  }
  for (i = 0; i < Count; i++) {
    const RKG_FAULT_CAND *C = &Cands[i];

    if (Best == Count || C->Rank > Cands[Best].Rank) {
      Best = i;
      continue;
    }
    if (C->Rank == Cands[Best].Rank && C->HwJob == 0u && Cands[Best].HwJob == 0u &&
        (int32_t)(C->FenceId - Cands[Best].FenceId) < 0) {
      Best = i;                                      // 同一档的两个软件调度作业：提交早的那个先出错
    }
  }
  return Best;
}

// 按优先级挑归属来源：肇事的硬件队列作业 → 组的硬件上下文。作业的三样（进度值、队列句柄、句柄是本设备启动之后为
// 这个进程交来的那一个）缺一样就降一级：只报一半的载荷系统判 0x119 子类型 0xD，报系统认不得的句柄那个 DPC 解不出
// 队列对象、读空指针蓝屏 0xD1（见 page-faults/reference.md）。载荷的组装仍交给 RkgHwqFaultPlan，两种上报的
// 分支因此只有一处。
uint32_t
RkgHwqFaultAttribute (const RKG_HWQ_FAULT_SRC *In, RKG_HWQ_FAULT_PLAN *Out, uint32_t *Source)
{
  uint32_t           Src = RKG_HWQ_FAULT_SRC_NONE;
  uint32_t           HwSchActive = 0u;
  uint64_t           Progress = 0u;
  uint64_t           RtHandle = 0u;
  uint64_t           HwContext = 0u;

  if (In != NULL) {
    HwSchActive = In->HwSchActive;
    HwContext = In->HwContext;
    if (In->JobValid != 0u && In->JobProgress != 0u && In->JobRtHandle != 0u && In->JobRtLive != 0u) {
      Src = RKG_HWQ_FAULT_SRC_JOB;
      Progress = In->JobProgress;
      RtHandle = In->JobRtHandle;
    } else if (HwContext != 0u) {
      Src = RKG_HWQ_FAULT_SRC_HWCTX;
    }
  }
  if (Source != NULL) {
    *Source = Src;
  }
  return RkgHwqFaultPlan((Src == RKG_HWQ_FAULT_SRC_JOB) ? 1u : 0u, Progress, RtHandle, HwSchActive, HwContext, Out);
}

// 看门狗判超时：只在已声明硬件调度、这一次由"没判死"变成"已判死"、且原因是固件 ping 超时（原因 1）时报。
// 报 GPU_ENGINE_TIMEOUT 等于请系统复位引擎；硬件 ack 超时（原因 2..6）与手册复位（7）、TDR（8）都不走这里。
uint32_t
RkgHwqTimeoutPlan (uint32_t HwSchActive, uint32_t FaultedBefore, uint32_t FaultedAfter,
                   uint32_t FaultReason, uint32_t PingReason)
{
  if (HwSchActive == 0u || FaultedBefore != 0u || FaultedAfter == 0u) {
    return 0u;
  }
  return (FaultReason == PingReason) ? 1u : 0u;
}

// 注入故障的上报与看门狗共用同一条"只报 ping 超时"的规则（RkgHwqTimeoutPlan）：注入只对 READY 引擎，
// RkgResetRequest 恒把引擎置成已判死，FaultedAfter 固定取 1。
uint32_t
RkgHwqInjectReportPlan (uint32_t HwSchActive, uint32_t FaultedBefore, uint32_t FaultReason, uint32_t PingReason)
{
  return RkgHwqTimeoutPlan(HwSchActive, FaultedBefore, 1u, FaultReason, PingReason);
}

// 杀组在硬件调度下的上报判定：硬件调度开、组带硬件上下文、还没标记 → 标记并报一次；其余不报。规则的总说明
// 在 hwq.h 的声明处；各杀组原因经 RkgKillReportPlan 走到这里。
uint32_t
RkgHwqJobTimeoutPlan (uint32_t HwSchActive, uint32_t HasHwContext, uint32_t AlreadyPending)
{
  if (HwSchActive == 0u) {
    return RKG_HWQ_JOBTO_KEEP;                       // 软件调度不走这一支（RkgKillReportPlan 另判）
  }
  if (HasHwContext == 0u) {
    return RKG_HWQ_JOBTO_KEEP_NOCTX;                 // 没有可作废的对象：不报，调用方写一行原因
  }
  return (AlreadyPending != 0u) ? RKG_HWQ_JOBTO_KEEP : RKG_HWQ_JOBTO_MARK_REPORT;
}

// 杀组之后的上报方式（规则与依据见 killplan.h 的文件头）。先按原因分出"组的工作因错误被丢弃、应用必须知道"的
// 一类，再按调度方式选上报通道。switch 不带 default：新增原因而没有写规则时编译报 C4062。
uint32_t
RkgKillReportPlan (const RKG_KILL_IN *In)
{
  uint32_t JobError = 0u;

  switch (In->Cause) {
  case RKG_KILL_JOB_TIMEOUT:
  case RKG_KILL_SUSPEND_TIMEOUT:
  case RKG_KILL_PROGRESS_TIMER:
  case RKG_KILL_CS_FATAL:
  case RKG_KILL_SUSPEND_FAULT:
  case RKG_KILL_HEAP_GROW:
  case RKG_KILL_QUEUE_STOP:
  case RKG_KILL_BIND_FAIL:
    JobError = 1u;
    break;
  case RKG_KILL_PAGE_FAULT:                          // 页错误路径自己报（DMA_PAGE_FAULTED 或 HWQUEUE_PAGE_FAULTED）
  case RKG_KILL_DESTROY:                             // 系统自己在拆上下文
  case RKG_KILL_VM_CLOSE:
  case RKG_KILL_CAUSE_COUNT:                         // 不是原因（越界值）
    break;
  }
  if (JobError == 0u || In->Live == 0u || In->EngineFaulted != 0u || In->WaitForTdr != 0u) {
    return RKG_KILL_REPORT_NONE;                     // 组已终止过、引擎判死或扣着上报等 TDR：TDR 把设备判丢失
  }
  if (In->HwSch != 0u) {
    switch (RkgHwqJobTimeoutPlan(1u, In->HasHwContext, In->PendInvalidate)) {
    case RKG_HWQ_JOBTO_MARK_REPORT:
      return RKG_KILL_REPORT_INVALIDATE;
    case RKG_HWQ_JOBTO_KEEP_NOCTX:
      return RKG_KILL_REPORT_NOCTX;
    default:
      return RKG_KILL_REPORT_NONE;                   // 已带标记：系统已经收到过上报
    }
  }
  return (In->Wddm != 0u) ? RKG_KILL_REPORT_DMA_FAULT : RKG_KILL_REPORT_NONE;   // 非 WDDM 的组没有系统 fence
}

RKG_KILL_CAUSE
RkgKillCauseOfFlags (uint32_t Destroyed, uint32_t Timedout)
{
  if (Destroyed != 0u) {
    return RKG_KILL_DESTROY;
  }
  return (Timedout != 0u) ? RKG_KILL_PROGRESS_TIMER : RKG_KILL_CS_FATAL;
}

const char *
RkgKillCauseName (RKG_KILL_CAUSE Cause)
{
  const char *Name = "unknown cause";

  switch (Cause) {
  case RKG_KILL_JOB_TIMEOUT:     Name = "job timeout"; break;
  case RKG_KILL_SUSPEND_TIMEOUT: Name = "suspend timeout"; break;
  case RKG_KILL_PROGRESS_TIMER:  Name = "firmware progress timer"; break;
  case RKG_KILL_CS_FATAL:        Name = "CS fatal error"; break;
  case RKG_KILL_SUSPEND_FAULT:   Name = "suspended with a pending CS fault"; break;
  case RKG_KILL_HEAP_GROW:       Name = "tiler heap growth failed"; break;
  case RKG_KILL_QUEUE_STOP:      Name = "hw queue could not be stopped"; break;
  case RKG_KILL_BIND_FAIL:       Name = "bind or start failed"; break;
  case RKG_KILL_PAGE_FAULT:      Name = "page fault"; break;
  case RKG_KILL_DESTROY:         Name = "context destroyed"; break;
  case RKG_KILL_VM_CLOSE:        Name = "virtual machine closed"; break;
  case RKG_KILL_CAUSE_COUNT:     break;
  }
  return Name;
}

const char *
RkgKillReportName (uint32_t Report)
{
  switch (Report) {
  case RKG_KILL_REPORT_NONE:       return "none";
  case RKG_KILL_REPORT_NOCTX:      return "none (no hw context)";
  case RKG_KILL_REPORT_INVALIDATE: return "GPU_ENGINE_TIMEOUT";
  case RKG_KILL_REPORT_DMA_FAULT:  return "DMA_PAGE_FAULTED";
  default:                         return "unknown";
  }
}

// 当场作废的细分：组带"待作废"标记 → 等系统作废一类，否则现行一类。前两个入参是路由的现场取值，不参与判定
// （路由已判 CANCEL 才到得了这里），保留是为了单测能按开发板实测的那一笔整组输入。
uint32_t
RkgHwqCancelClass (uint32_t GroupCanAccept, uint32_t QueueAlive, uint32_t PendingInvalidate)
{
  (void)GroupCanAccept;
  (void)QueueAlive;
  return (PendingInvalidate != 0u) ? RKG_HWQ_CANCEL_WAIT_CTX : RKG_HWQ_CANCEL_PLAIN;
}

// ---- 优先级带与调度属性 -------------------------------------------------------------------------------------

// 头文件对每个字段的合法范围 [SDK: shared/d3dkmddi.h 的 DXGKARG_SETUPPRIORITYBANDS 与 DXGKARG_SETCONTEXTSCHEDULINGPROPERTIES]。
// 带号、REALTIME 级别与进程内优先级超出范围时的做法是本驱动定的 [推断]：带号不认识的拒绝（系统给的枚举值只有 0..3），
// 两个级别钳到边界并计数，因为拒绝一个上下文会让设备进代码 43，而钳边界不影响正确性。

// 100 ns → 毫秒：向上取整（不足 1 ms 的时间片没有意义）。先除后补余数，0xFFFFFFFFFFFFFFFF 也不溢出。
uint32_t
RkgHwqBandSliceMs (uint64_t Value100ns, uint32_t DefaultMs)
{
  uint64_t Ms;

  if (Value100ns == 0u) {
    return DefaultMs;
  }
  Ms = Value100ns / 10000u + (((Value100ns % 10000u) != 0u) ? 1u : 0u);
  if (Ms > (uint64_t)RKG_HWQ_SLICE_MAX_MS) {
    Ms = RKG_HWQ_SLICE_MAX_MS;
  }
  return (uint32_t)Ms;
}

// 带 → 档位：IDLE 低、NORMAL 中、FOCUS 高、REALTIME 高且排最前。带号不认识时返回 0，出参不写（调用方按原值日志）。
uint32_t
RkgHwqBandTier (uint32_t Band, uint32_t *Tier, uint32_t *FrontMost)
{
  uint32_t T;
  uint32_t F = 0u;

  switch (Band) {
    case RKG_HWQ_BAND_IDLE:     T = RKG_HWQ_TIER_LOW;    break;
    case RKG_HWQ_BAND_NORMAL:   T = RKG_HWQ_TIER_MEDIUM; break;
    case RKG_HWQ_BAND_FOCUS:    T = RKG_HWQ_TIER_HIGH;   break;
    case RKG_HWQ_BAND_REALTIME: T = RKG_HWQ_TIER_HIGH;   F = 1u; break;
    default:                    return 0u;
  }
  if (Tier != NULL) {
    *Tier = T;
  }
  if (FrontMost != NULL) {
    *FrontMost = F;
  }
  return 1u;
}

// 目标占比：头文件写 0..50、缺省 10 [SDK: shared/d3dkmddi.h 的 DXGKARG_SETUPPRIORITYBANDS]。超出范围钳到边界（返回 1），缺省值不变。
uint32_t
RkgHwqBandTargetPct (uint32_t Value, uint32_t *Out)
{
  if (Value > 50u) {
    if (Out != NULL) {
      *Out = 50u;
    }
    return 1u;
  }
  if (Out != NULL) {
    *Out = Value;
  }
  return 0u;
}

// 上下文调度属性的判定：先核带号，再钳两个级别，然后算时间片与宽限期。宽限期取"同优先级"与"低优先级"两个字段换算后的
// 较大者：本驱动的轮转不区分这两种抢占，取较大者对两个语义都成立 [推断]。
uint32_t
RkgHwqBandPlan (uint32_t Band, int32_t RtLevel, int32_t InProcPriority, uint64_t Quantum,
                uint64_t GraceSame, uint64_t GraceLower, const uint64_t *BandQuantum100ns,
                const uint64_t *BandGrace100ns, uint32_t DefaultSliceMs, RKG_HWQ_BAND_PLAN *Out)
{
  uint32_t Tier = 0u;
  uint32_t Front = 0u;
  uint32_t GraceA;
  uint32_t GraceB;

  if (Out == NULL) {
    return RKG_HWQ_BAND_R_OK;
  }
  Out->Action = RKG_HWQ_BAND_A_REJECT;
  Out->Reason = RKG_HWQ_BAND_R_OK;
  Out->Band = Band;
  Out->Tier = 0u;
  Out->FrontMost = 0u;
  Out->RtLevel = 0u;
  Out->InProcPriority = 0;
  Out->SliceMs = 0u;
  Out->GraceMs = 0u;
  Out->RtClamped = 0u;
  Out->InProcClamped = 0u;
  if (RkgHwqBandTier(Band, &Tier, &Front) == 0u) {
    Out->Reason = RKG_HWQ_BAND_R_BAND;
    return Out->Reason;
  }
  Out->Tier = Tier;
  Out->FrontMost = Front;
  if (Front != 0u) {
    if (RtLevel < 0) {
      Out->RtLevel = 0u;
      Out->RtClamped = 1u;
    } else if (RtLevel > (int32_t)RKG_HWQ_RT_LEVEL_MAX) {
      Out->RtLevel = RKG_HWQ_RT_LEVEL_MAX;
      Out->RtClamped = 1u;
    } else {
      Out->RtLevel = (uint32_t)RtLevel;
    }
  }
  if (InProcPriority < RKG_HWQ_INPROC_MIN) {
    Out->InProcPriority = RKG_HWQ_INPROC_MIN;
    Out->InProcClamped = 1u;
  } else if (InProcPriority > RKG_HWQ_INPROC_MAX) {
    Out->InProcPriority = RKG_HWQ_INPROC_MAX;
    Out->InProcClamped = 1u;
  } else {
    Out->InProcPriority = InProcPriority;
  }
  if (Quantum == 0u && BandQuantum100ns != NULL) {
    Quantum = BandQuantum100ns[Band];                // 系统没有给这个上下文量子：用带的缺省量子
  }
  Out->SliceMs = RkgHwqBandSliceMs(Quantum, DefaultSliceMs);
  if (GraceSame == 0u && BandGrace100ns != NULL) {
    GraceSame = BandGrace100ns[Band];
  }
  if (GraceLower == 0u && BandGrace100ns != NULL) {
    GraceLower = BandGrace100ns[Band];
  }
  GraceA = RkgHwqBandSliceMs(GraceSame, 0u);
  GraceB = RkgHwqBandSliceMs(GraceLower, 0u);
  Out->GraceMs = (GraceA > GraceB) ? GraceA : GraceB;
  Out->Action = RKG_HWQ_BAND_A_APPLY;
  return Out->Reason;
}

const char *
RkgHwqBandName (uint32_t Band)
{
  switch (Band) {
    case RKG_HWQ_BAND_IDLE:     return "idle";
    case RKG_HWQ_BAND_NORMAL:   return "normal";
    case RKG_HWQ_BAND_FOCUS:    return "focus";
    case RKG_HWQ_BAND_REALTIME: return "realtime";
    default:                        return "?";
  }
}

const char *
RkgHwqBandReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_BAND_R_OK:   return "accepted";
    case RKG_HWQ_BAND_R_BAND: return "the priority band is not 0..3";
    default:                  return "?";
  }
}

// 取槽次序的 rank：档位 × 2 + 排最前。REALTIME（高档排最前）是 5，FOCUS 4，MEDIUM 2，LOW 0；奇数位置空着，只作次序键。
// 绑定扫描从 RKG_HWQ_GROUP_RANK_COUNT - 1 起往下走，所以上界必须盖住 5。
uint32_t
RkgHwqGroupRank (uint32_t Tier, uint32_t FrontMost)
{
  return Tier * 2u + ((FrontMost != 0u) ? 1u : 0u);
}

// 固件优先级重排：参与排名的槽 = 有组且没有 CSG SUSPEND 在等 ack（系统挂起，或中途抢占的异步等待）。
// 挂起在途的槽视同已经离槽（它的状态转换还没完成，固件不确认同一个 req 里的 ENDPOINT_CONFIG），
// 因此既不参与排名也不写配置，目标值留它当前的值。其余按 RkgHwqGroupRank 排名：有高档时每槽
// 15 − 排在它前面的槽数，没有高档时用原公式（中档 8..15、低档 0..7）。SkipSlot 只算目标值、不写。
uint32_t
RkgHwqReorderPlan (uint32_t Count, const RKG_HWQ_REORDER_SLOT *Slots, uint32_t ReorderOn, int32_t SkipSlot,
                   RKG_HWQ_REORDER_PLAN *Out)
{
  RKG_HWQ_REORDER_PLAN P;
  uint32_t             s, t;

  if (Slots == NULL || Count == 0u || Count > RKG_HWQ_REORDER_SLOTS ||
      (SkipSlot >= 0 && SkipSlot >= (int32_t)Count)) {
    return RKG_HWQ_REORDER_BAD;
  }
  for (s = 0; s < RKG_HWQ_REORDER_SLOTS; s++) {
    P.Want[s] = 0u;
  }
  P.WriteMask = 0u;
  P.DeferredMask = 0u;
  P.High = 0u;
  for (s = 0; s < Count; s++) {
    if (Slots[s].Present != 0u && Slots[s].SuspPending == 0u && ReorderOn != 0u &&
        Slots[s].Tier == RKG_HWQ_TIER_HIGH) {
      P.High = 1u;
    }
  }
  for (s = 0; s < Count; s++) {
    uint32_t Ahead = 0u, Want;

    if (Slots[s].Present == 0u) {
      continue;
    }
    if (Slots[s].SuspPending != 0u) {
      P.Want[s] = (uint8_t)Slots[s].Cur;
      P.DeferredMask |= 1u << s;
      continue;
    }
    if (P.High != 0u) {
      for (t = 0; t < Count; t++) {
        if (t == s || Slots[t].Present == 0u || Slots[t].SuspPending != 0u) {
          continue;
        }
        if (Slots[t].Rank > Slots[s].Rank || (Slots[t].Rank == Slots[s].Rank && t < s)) {
          Ahead++;
        }
      }
      Want = 15u - Ahead;                        // 固件优先级域是 4 位：15 最高
    } else {
      uint32_t Base = (Slots[s].Tier == RKG_HWQ_TIER_MEDIUM ||
                       (Slots[s].Tier == RKG_HWQ_TIER_HIGH && ReorderOn == 0u)) ? 8u : 0u;

      Want = Base + (RKG_HWQ_REORDER_SLOTS - 1u - s);
    }
    P.Want[s] = (uint8_t)Want;
    if (Want != Slots[s].Cur && s != (uint32_t)SkipSlot) {
      P.WriteMask |= 1u << s;
    }
  }
  if (Out != NULL) {
    *Out = P;
  }
  return RKG_HWQ_REORDER_OK;
}

// 拆硬件队列时组里的作业怎样了结（规则见 hwq.h）。
uint32_t
RkgHwqDestroyPlan (uint32_t InSlotActive, uint32_t HwUsable, uint32_t StopAcked)
{
  if (InSlotActive == 0u) {
    return RKG_HWQ_DESTROY_OFF;
  }
  if (HwUsable != 0u && StopAcked != 0u) {
    return RKG_HWQ_DESTROY_STOPPED;
  }
  return RKG_HWQ_DESTROY_KILL;
}

// 拆掉的队列的环与接口页留不留到组离槽之后（规则见 hwq.h）。
uint32_t
RkgHwqDestroyKeepBo (uint32_t OnSlot, uint32_t InSlotActive, uint32_t StopAcked)
{
  if (OnSlot == 0u) {
    return 0u;
  }
  return (InSlotActive != 0u && StopAcked != 0u) ? 0u : 1u;
}

// 拆硬件队列时 CS 号怎样收回（规则见 hwq.h）。
uint32_t
RkgHwqIndexPlan (uint32_t CsIndex, uint32_t QueueCount, uint32_t Live)
{
  if (CsIndex >= QueueCount || Live == 0u) {
    return RKG_HWQ_INDEX_NONE;
  }
  return (CsIndex + 1u == QueueCount) ? RKG_HWQ_INDEX_SHRINK : RKG_HWQ_INDEX_RETIRE;
}

// 拆号之后的 QueueCount（规则见 hwq.h）。
uint32_t
RkgHwqQueueCountAfter (uint32_t QueueCount, uint32_t DeadMask)
{
  uint32_t Count = (QueueCount > 32u) ? 32u : QueueCount;

  while (Count > 0u && ((DeadMask >> (Count - 1u)) & 1u) != 0u) {
    Count--;
  }
  return Count;
}

// 等 CS 状态请求确认的上限（换算与依据见 hwq.h）。
uint32_t
RkgHwqFwTimeoutMs (uint32_t LowestKhz)
{
  uint64_t Cycles = (RKG_HWQ_FW_TIMEOUT_CYCLES < RKG_HWQ_FW_PING_TIMEOUT_CYCLES) ? RKG_HWQ_FW_TIMEOUT_CYCLES
                                                                                 : RKG_HWQ_FW_PING_TIMEOUT_CYCLES;
  uint64_t Ms = Cycles / ((LowestKhz != 0u) ? LowestKhz : RKG_HWQ_FW_TIMEOUT_REF_KHZ);

  return (Ms >= RKG_HWQ_FW_TIMEOUT_MAX_MS) ? RKG_HWQ_FW_TIMEOUT_MAX_MS : (uint32_t)Ms;
}

// 调度线程这一轮执不执行无组队列（系统 / GDI 上下文）上暂存的提交（规则见 hwq.h）。整卡 TDR 的清理期优先：
// 那一段引擎状态是 RESETTING、判死标志也可能还在，但 GPU 已复位、固件已重载，系统等这些提交推进栅栏。原因只用于日志。
uint32_t
RkgHwqSysRunPlan (const RKG_HWQ_SYSRUN_IN *In, RKG_HWQ_SYSRUN_PLAN *Out)
{
  RKG_HWQ_SYSRUN_PLAN P;

  P.Run = RKG_HWQ_SYSRUN_NO;
  P.Why = RKG_HWQ_SYSRUN_WHY_OFF;
  if (In != NULL) {
    if (In->TdrActive != 0u) {
      P.Run = RKG_HWQ_SYSRUN_HW;
      P.Why = RKG_HWQ_SYSRUN_WHY_TDR;
    } else if (In->EngState == RKG_HWQ_SYSRUN_ENGINE_OFF) {
      P.Why = RKG_HWQ_SYSRUN_WHY_OFF;
    } else if (In->EngState == RKG_HWQ_SYSRUN_ENGINE_SUSPENDED && In->RtpmOff != 0u) {
      P.Run = RKG_HWQ_SYSRUN_HW;                     // 运行时电源断电：CPU 执行，AS 命令由 RkgVmHwDecide 挡住（hwq.h）
      P.Why = RKG_HWQ_SYSRUN_WHY_RTPM_OFF;
    } else if (In->EngState == RKG_HWQ_SYSRUN_ENGINE_SUSPENDED) {
      P.Why = RKG_HWQ_SYSRUN_WHY_SUSPENDED;
    } else if (In->EngState != RKG_HWQ_SYSRUN_ENGINE_READY) {
      P.Why = RKG_HWQ_SYSRUN_WHY_STATE;
    } else if (In->Faulted != 0u) {
      P.Why = RKG_HWQ_SYSRUN_WHY_FAULTED;
    } else if (In->HwOk == 0u) {
      P.Why = RKG_HWQ_SYSRUN_WHY_HW;
    } else {
      P.Run = RKG_HWQ_SYSRUN_HW;
      P.Why = RKG_HWQ_SYSRUN_WHY_NORMAL;
    }
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.Run;
}

const char *
RkgHwqSysRunWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_HWQ_SYSRUN_WHY_TDR:       return "the adapter reset is done and the OS is cleaning up before the restart";
    case RKG_HWQ_SYSRUN_WHY_NORMAL:    return "the engine is ready and the hardware is usable";
    case RKG_HWQ_SYSRUN_WHY_OFF:       return "the engine is stopped";
    case RKG_HWQ_SYSRUN_WHY_SUSPENDED: return "the engine is suspended";
    case RKG_HWQ_SYSRUN_WHY_RTPM_OFF:  return "the GPU is powered off by the runtime power (run on the CPU, no wake)";
    case RKG_HWQ_SYSRUN_WHY_STATE:     return "the engine is lost or an internal reset is running";
    case RKG_HWQ_SYSRUN_WHY_FAULTED:   return "the engine is faulted and the adapter reset has not started yet";
    case RKG_HWQ_SYSRUN_WHY_HW:        return "the engine is ready but the hardware is not usable";
    default:                           return "?";
  }
}

// 复位窗口里暂存系统上下文提交的取舍（规则见 hwq.h）。值比较与栅栏写入的 RkgHwqProgressAdvance 同一条：64 位直比，
// SubmitValue <= FenceNow 即"系统已替它完成"。开发板实测：同一笔提交在 ResetHwEngine 的现场表里栅栏读
// 4294969267、复位窗口里执行时已是 4294969268——系统在两者之间替它写完了栅栏。
uint32_t
RkgHwqSysStalePlan (uint64_t FenceNow, uint64_t SubmitValue, uint32_t ArrivedBeforeReset)
{
  if (ArrivedBeforeReset == 0u) {
    return RKG_HWQ_SYSSTALE_EXEC;
  }
  return (SubmitValue <= FenceNow) ? RKG_HWQ_SYSSTALE_DROP : RKG_HWQ_SYSSTALE_EXEC;
}

// ---- 上下文挂起恢复 ---------------------------------------------------------------------------------------

// 四种现场：已有一笔在等 ack → 不重复发（WAIT，完成报两笔里较大的栅栏，先前记下的恢复意图作废）；已挂起 → 返回成功；离槽 → 没有在跑的 CS，
// 固件无从挂起，返回成功并把标记置上（组冻结时也带未完成作业，重启槽要等 ResumeContext）；其余（在槽，含空闲）→
// 发 CSG SUSPEND，返返回 STATUS_PENDING。在槽空闲也要发：固件只有在 CSG 状态为 SUSPEND 之后才保证不再动这个槽的接口页。
uint32_t
RkgHwqSuspendPlan (uint32_t InSlot, uint32_t InFlight, uint32_t AlreadySuspended, uint32_t Pending,
                   RKG_HWQ_SUSP_PLAN *Out)
{
  uint32_t Action;

  if (Pending != 0u) {
    Action = RKG_HWQ_SUSP_WAIT;
  } else if (AlreadySuspended != 0u) {
    Action = RKG_HWQ_SUSP_DONE;
  } else if (InSlot == 0u) {
    Action = RKG_HWQ_SUSP_DONE;
  } else {
    Action = RKG_HWQ_SUSP_SEND;
  }
  if (Out != NULL) {
    Out->Action = Action;
    Out->InSlot = (InSlot != 0u) ? 1u : 0u;
    Out->InFlight = InFlight;
    Out->MarkSuspended = (Action == RKG_HWQ_SUSP_DONE && AlreadySuspended == 0u) ? 1u : 0u;
    Out->ClearResume = (Action == RKG_HWQ_SUSP_SEND || Action == RKG_HWQ_SUSP_WAIT) ? 1u : 0u;
  }
  return Action;
}

const char *
RkgHwqSuspendActionName (uint32_t Action)
{
  switch (Action) {
    case RKG_HWQ_SUSP_SEND: return "send CSG suspend";
    case RKG_HWQ_SUSP_DONE: return "already off the run list";
    case RKG_HWQ_SUSP_WAIT: return "a suspend is already waiting for the CSG ack";
    default:                return "?";
  }
}

// 挂起完成中断的判定。已销毁排第一：DestroyContext 返回后系统会释放运行时句柄对象，系统在中断级解析它时读到的是
// 已释放的内存。运行时句柄为空或等于驱动句柄，都说明没有取到系统的句柄；报出去系统同样会在中断级读非法地址。
// 三种不报的情形都让这次挂起停在"已发、未完成"，由系统的超时检测收尾，代价远小于在中断级读非法地址。
uint32_t
RkgHwqSuspendReportPlan (uint64_t RtHandle, uint64_t DrvHandle, uint32_t Destroyed)
{
  if (Destroyed != 0u) {
    return RKG_HWQ_SUSP_RPT_DESTROYED;
  }
  if (RtHandle == 0u) {
    return RKG_HWQ_SUSP_RPT_NO_RT;
  }
  if (RtHandle == DrvHandle) {
    return RKG_HWQ_SUSP_RPT_DRIVER;
  }
  return RKG_HWQ_SUSP_RPT_SEND;
}

const char *
RkgHwqSuspendReportName (uint32_t Plan)
{
  switch (Plan) {
    case RKG_HWQ_SUSP_RPT_SEND:      return "report with the runtime handle";
    case RKG_HWQ_SUSP_RPT_DESTROYED: return "context destroyed, not reported";
    case RKG_HWQ_SUSP_RPT_NO_RT:     return "no runtime handle recorded, not reported";
    case RKG_HWQ_SUSP_RPT_DRIVER:    return "runtime handle equals the driver handle, not reported";
    default:                         return "?";
  }
}

// ---- 引擎复位与恢复 ---------------------------------------------------------------------------------------

// 受害组的硬件上下文作废判定：有硬件上下文就作废。连带位取组的 Innocent——终止时用复位前已置的 Timedout 认主因：
// 主因组 Innocent = 0；其余受害组（包括还未完成的）Innocent = 1。没有组预先置 Timedout 时认不出主因，一律按主因。
// 头文件里 CollateralDamage = 1 正是"不是挂死的主因、但受牵连" [SDK: shared/d3dkmddi.h 的 DXGK_INVALIDATEHWCONTEXTFLAGS]。
// 旧式上下文与只簿记的上下文没有硬件上下文句柄，不调回调（系统自己按 CreateContext 的句柄收拾）。
uint32_t
RkgHwqResetCtxPlan (uint32_t HasHwContext, uint32_t Innocent, RKG_HWQ_RESET_CTX_PLAN *Out)
{
  uint32_t Action = (HasHwContext != 0u) ? RKG_HWQ_RESET_CTX_INVALIDATE : RKG_HWQ_RESET_CTX_SKIP;

  if (Out != NULL) {
    Out->Action = Action;
    Out->Collateral = (HasHwContext != 0u && Innocent != 0u) ? 1u : 0u;
  }
  return Action;
}

// ResetHwEngine 对判死引擎的处置（规则见 hwq.h）：判死原因是固件 ping 超时（原因 1）或 CSG 应答超时（原因 2）、引擎 READY
// 且没有整卡 TDR 时自行复位——这两条原因都是固件不再应答请求，交单引擎复位核心只会先等满 PING（100 ms）再等满
// TERMINATE 的 ack（100 ms），然后失败升级整卡复位。其余档按现有规则：没判死（单引擎复位核心仍然跑）、原因 3..6
// （清缓存 / AS 命令 / CS_FATAL / MCU 页错误，固件可能还在应答，交核心试）、引擎 OFF/LOST（没有可复位的运行现场，返回
// 失败交系统）、整卡 TDR 进行中（两个 DDI 不能叠着跑）。
uint32_t
RkgHwqResetHwSelfPlan (uint32_t Ready, uint32_t TdrActive, uint32_t Faulted, uint32_t FaultReason,
                       uint32_t PingReason, uint32_t CsgAckReason)
{
  if (Faulted == 0u || Ready == 0u || TdrActive != 0u) {
    return RKG_HWQ_RESETHW_EXISTING;
  }
  return (FaultReason == PingReason || FaultReason == CsgAckReason) ? RKG_HWQ_RESETHW_SELF
                                                                   : RKG_HWQ_RESETHW_EXISTING;
}

// ResumeHwEngine 的判定：与单引擎复位的第 2、4 步同一组条件，只是没有快照（恢复不改任何组）。
uint32_t
RkgHwqResumePlan (uint32_t HwSchActive, uint32_t Ready, uint32_t HwOk, uint32_t Faulted, uint32_t TdrActive,
                  RKG_HWQ_RESUME_PLAN *Out)
{
  uint32_t Reason;

  if (HwSchActive == 0u) {
    Reason = RKG_HWQ_RESUME_R_NOT_HWSCH;
  } else if (Ready == 0u) {
    Reason = RKG_HWQ_RESUME_R_STATE;
  } else if (HwOk == 0u) {
    Reason = RKG_HWQ_RESUME_R_HW;
  } else if (Faulted != 0u) {
    Reason = RKG_HWQ_RESUME_R_FAULTED;
  } else if (TdrActive != 0u) {
    Reason = RKG_HWQ_RESUME_R_TDR;
  } else {
    Reason = RKG_HWQ_RESUME_OK;
  }
  if (Out != NULL) {
    Out->Action = Reason;
    Out->Reason = Reason;
  }
  return Reason;
}

const char *
RkgHwqResumeReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_RESUME_OK:          return "ok";
    case RKG_HWQ_RESUME_R_NOT_HWSCH: return "hardware scheduling not declared";
    case RKG_HWQ_RESUME_R_STATE:     return "engine state";
    case RKG_HWQ_RESUME_R_HW:        return "hardware not usable";
    case RKG_HWQ_RESUME_R_FAULTED:   return "engine faulted";
    case RKG_HWQ_RESUME_R_TDR:       return "adapter TDR in progress";
    case RKG_HWQ_RESUME_R_PING:      return "firmware ping";
    default:                         return "?";
  }
}

// 栅栏现场的分类，依据见 hwq.h。被拒的那一笔先判：它不在驱动手里，驱动的作业计数与它无关；系统已经替它写过
// 进度栅栏时，栅栏内存不小于它的值，不视为停滞。驱动手里还有作业时交给复位核心：未完成的作业带错退役时写栅栏。
uint32_t
RkgHwqHangPlan (const RKG_HWQ_HANG_IN *In, RKG_HWQ_HANG_PLAN *Out)
{
  uint32_t Kind = RKG_HWQ_HANG_NONE;
  uint64_t Value = 0u;

  if (In != NULL && In->GroupQueue != 0u) {
    if (In->RefusedValue != 0u && In->RefusedReadable != 0u && In->RefusedCurrent < In->RefusedValue) {
      Kind = RKG_HWQ_HANG_REFUSED;
      Value = In->RefusedValue;
    } else if (In->Held > 0) {
      Kind = RKG_HWQ_HANG_BUSY;
    }
  }
  if (Out != NULL) {
    Out->Kind = Kind;
    Out->Value = Value;
  }
  return Kind;
}

const char *
RkgHwqHangKindName (uint32_t Kind)
{
  switch (Kind) {
    case RKG_HWQ_HANG_NONE:    return "none";
    case RKG_HWQ_HANG_BUSY:    return "jobs held by the driver";
    case RKG_HWQ_HANG_REFUSED: return "refused submission, its fence never arrived";
    default:                   return "?";
  }
}

uint64_t
RkgHwqHangSigStep (uint64_t Sig, uint64_t Value)
{
  uint32_t i;

  for (i = 0u; i < 8u; i++) {
    Sig ^= (Value >> (i * 8u)) & 0xFFu;
    Sig *= 0x100000001B3ull;                         // FNV-1a 64 位的乘数
  }
  return Sig;
}

// TDR 载荷：驱动只读系统的 [in] 字段，不写。只在硬件调度、TDR 类型是引擎超时（6）、载荷装得下
// DXGK_TDR_PAYLOAD_ENGINE_TIMEOUT 时读并记日志；两个计数是系统给的值，原样带出供日志。
uint32_t
RkgHwqTdrPlan (uint32_t HwSchActive, uint32_t TdrType, uint32_t PayloadBytes, uint32_t PayloadNeed,
               uint32_t PendingSuspends, uint32_t ReadyQueues, RKG_HWQ_TDR_PLAN *Out)
{
  uint32_t Action = (HwSchActive != 0u && TdrType == RKG_HWQ_TDR_TYPE_ENGINE_TIMEOUT && PayloadBytes >= PayloadNeed)
                        ? RKG_HWQ_TDR_FILL
                        : RKG_HWQ_TDR_SKIP;

  if (Out != NULL) {
    Out->Action = Action;
    Out->PendingSuspends = PendingSuspends;
    Out->ReadyQueues = ReadyQueues;
  }
  return Action;
}

// ---- 内核提交的写栅栏记录 -----------------------------------------------------------------------------------

// 追加前的判定。先核 CPU VA：它是系统给的内核映射，执行时要按 64 位原子写，空或不对齐都无法安全写；
// 再看两个缓冲的余量，私有命令表要放得下记录头与载荷，DMA 缓冲要放得下一个令牌。
uint32_t
RkgHwqFencePlan (uint32_t PrivBytes, uint32_t DmaBytes, uint64_t CpuVa, RKG_HWQ_FENCE_PLAN *Out)
{
  uint32_t Reason;

  if (CpuVa == 0ull) {
    Reason = RKG_HWQ_FENCE_R_CPUVA;
  } else if ((CpuVa & 7ull) != 0ull) {
    Reason = RKG_HWQ_FENCE_R_ALIGN;
  } else if (PrivBytes < RKG_HWQ_FENCE_HDR_BYTES + RKG_HWQ_FENCE_REC_BYTES) {
    Reason = RKG_HWQ_FENCE_R_PRIV;
  } else if (DmaBytes < RKG_HWQ_FENCE_TOKEN_BYTES) {
    Reason = RKG_HWQ_FENCE_R_DMA;
  } else {
    Reason = RKG_HWQ_FENCE_R_OK;
  }
  if (Out != NULL) {
    Out->Action = (Reason == RKG_HWQ_FENCE_R_OK) ? RKG_HWQ_FENCE_A_APPEND : RKG_HWQ_FENCE_A_REJECT;
    Out->Reason = Reason;
  }
  return Reason;
}

// 编码：只写载荷的五个字段。校验与追加判定的前两样相同（CPU VA 空、不对齐），另把 Out 为空当"只判定"。
uint32_t
RkgHwqFenceRecEncode (uint32_t Index, uint64_t GpuVa, uint64_t CpuVa, uint64_t Value, RKG_HWQ_FENCE_REC *Out)
{
  uint32_t Reason;

  if (CpuVa == 0ull) {
    Reason = RKG_HWQ_FENCE_R_CPUVA;
  } else if ((CpuVa & 7ull) != 0ull) {
    Reason = RKG_HWQ_FENCE_R_ALIGN;
  } else {
    Reason = RKG_HWQ_FENCE_R_OK;
  }
  if (Reason == RKG_HWQ_FENCE_R_OK && Out != NULL) {
    Out->Index = Index;
    Out->Flags = 0;
    Out->GpuVa = GpuVa;
    Out->CpuVa = CpuVa;
    Out->Value = Value;
  }
  return Reason;
}

// 解码：长度、Flags、CPU VA 三样不合格都拒绝。执行端靠 Flags = 0 认出本驱动的记录，不把别的记录当写栅栏执行。
uint32_t
RkgHwqFenceRecDecode (const RKG_HWQ_FENCE_REC *In, uint32_t Bytes, RKG_HWQ_FENCE_REC *Out)
{
  uint32_t Reason;

  if (In == NULL || Bytes < RKG_HWQ_FENCE_REC_BYTES) {
    Reason = RKG_HWQ_FENCE_R_BYTES;
  } else if (In->Flags != 0u) {
    Reason = RKG_HWQ_FENCE_R_FLAGS;
  } else if (In->CpuVa == 0ull) {
    Reason = RKG_HWQ_FENCE_R_CPUVA;
  } else if ((In->CpuVa & 7ull) != 0ull) {
    Reason = RKG_HWQ_FENCE_R_ALIGN;
  } else {
    Reason = RKG_HWQ_FENCE_R_OK;
  }
  if (Reason == RKG_HWQ_FENCE_R_OK && Out != NULL) {
    Out->Index = In->Index;
    Out->Flags = In->Flags;
    Out->GpuVa = In->GpuVa;
    Out->CpuVa = In->CpuVa;
    Out->Value = In->Value;
  }
  return Reason;
}


// 登记表的两个判定。四个字段逐个比，不比 Flags：解码已要求它为 0。
static int
RkgHwqFenceRecSame (const RKG_HWQ_FENCE_REC *A, const RKG_HWQ_FENCE_REC *B)
{
  return A->Index == B->Index && A->GpuVa == B->GpuVa && A->CpuVa == B->CpuVa && A->Value == B->Value;
}

uint32_t
RkgHwqFenceSlotPut (RKG_HWQ_FENCE_SLOT *Tab, uint32_t Count, uint64_t Owner, const RKG_HWQ_FENCE_REC *Rec)
{
  RKG_HWQ_FENCE_SLOT *S;
  uint32_t            Prev;

  if (Tab == NULL || Rec == NULL || Owner == 0ull || Count == 0u || (Count & (Count - 1u)) != 0u) {
    return RKG_HWQ_FSLOT_FREE;
  }
  S = &Tab[Rec->Index & (Count - 1u)];
  Prev = S->State;
  S->Owner = Owner;
  S->State = RKG_HWQ_FSLOT_LIVE;
  S->Reserved = 0u;
  S->Rec = *Rec;
  return Prev;
}

uint32_t
RkgHwqFenceSlotClaim (RKG_HWQ_FENCE_SLOT *Tab, uint32_t Count, uint64_t Owner, const RKG_HWQ_FENCE_REC *Rec,
                      RKG_HWQ_FENCE_SLOT *Out)
{
  RKG_HWQ_FENCE_SLOT *S;
  uint32_t            Claim;

  if (Out != NULL) {
    Out->Owner = 0ull;
    Out->State = RKG_HWQ_FSLOT_FREE;
    Out->Reserved = 0u;
    Out->Rec.Index = 0u;
    Out->Rec.Flags = 0u;
    Out->Rec.GpuVa = 0ull;
    Out->Rec.CpuVa = 0ull;
    Out->Rec.Value = 0ull;
  }
  if (Tab == NULL || Rec == NULL || Owner == 0ull || Count == 0u || (Count & (Count - 1u)) != 0u) {
    return RKG_HWQ_FCLAIM_NONE;
  }
  S = &Tab[Rec->Index & (Count - 1u)];
  if (S->State == RKG_HWQ_FSLOT_FREE || S->Owner != Owner || S->Rec.Index != Rec->Index) {
    Claim = RKG_HWQ_FCLAIM_NONE;
  } else if (!RkgHwqFenceRecSame(&S->Rec, Rec)) {
    Claim = RKG_HWQ_FCLAIM_DIFF;
  } else if (S->State == RKG_HWQ_FSLOT_DONE) {
    Claim = RKG_HWQ_FCLAIM_REPLAY;
  } else {
    Claim = RKG_HWQ_FCLAIM_OK;
  }
  if (Out != NULL) {
    *Out = *S;                                       // OK 时带回的是改 DONE 之前的内容（LIVE）
  }
  if (Claim == RKG_HWQ_FCLAIM_OK) {
    S->State = RKG_HWQ_FSLOT_DONE;
  }
  return Claim;
}

const char *
RkgHwqFenceClaimName (uint32_t Claim)
{
  switch (Claim) {
    case RKG_HWQ_FCLAIM_OK:     return "registered";
    case RKG_HWQ_FCLAIM_REPLAY: return "registered and already executed";
    case RKG_HWQ_FCLAIM_NONE:   return "not registered by SignalMonitoredFence";
    case RKG_HWQ_FCLAIM_DIFF:   return "differs from the registered record";
    default:                    return "?";
  }
}

// 记录序号 +1。无符号加法在 0xFFFFFFFF 之后返回 0，与内核侧 CAS 推进用的是同一条规则。
uint32_t
RkgHwqFenceRecNextIndex (uint32_t Index)
{
  return Index + 1u;
}

const char *
RkgHwqFenceReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_FENCE_R_OK:    return "ok";
    case RKG_HWQ_FENCE_R_CPUVA: return "the fence CPU VA is null";
    case RKG_HWQ_FENCE_R_ALIGN: return "the fence CPU VA is not 8-byte aligned";
    case RKG_HWQ_FENCE_R_BYTES: return "the fence record is too small";
    case RKG_HWQ_FENCE_R_FLAGS: return "the fence record flags are not 0";
    case RKG_HWQ_FENCE_R_PRIV:  return "no room in the private command table";
    case RKG_HWQ_FENCE_R_DMA:   return "no room in the DMA buffer";
    default:                        return "?";
  }
}

// ---- 调度日志 ----------------------------------------------------------------------------------------------

// DDI 入参判定。CPU VA 要按 64 位原子头读写，所以在指针非空之外另核 8 字节对齐。
// 条目数 0 且 CPU VA 为空是系统解除缓冲的调用，判为 UNBIND 并返回成功；条目数 0 而指针非空仍是入参错误。
uint32_t
RkgHwqSchedLogPlan (uint32_t Node, uint32_t Engine, uint32_t NumberOfEntries,
                    uint64_t LogBufferCpuVa, uint32_t InterruptEntry, RKG_HWQ_SCHED_LOG_PLAN *Out)
{
  uint32_t Reason;
  uint32_t Release = 0u;                              // 1 = 这一次调用是解除（主机单测与内核编同一份文件，不用 Windows 类型）

  if (Node != 0u || Engine != 0u) {
    Reason = RKG_HWQ_SCHED_LOG_R_NODE;
  } else if (NumberOfEntries == 0u) {
    Release = (LogBufferCpuVa == 0ull) ? 1u : 0u;
    Reason  = (Release != 0u) ? RKG_HWQ_SCHED_LOG_R_OK : RKG_HWQ_SCHED_LOG_R_ENTRIES;
  } else if (LogBufferCpuVa == 0ull) {
    Reason = RKG_HWQ_SCHED_LOG_R_BUFFER;
  } else if ((LogBufferCpuVa & 7ull) != 0ull) {
    Reason = RKG_HWQ_SCHED_LOG_R_ALIGN;
  } else if (InterruptEntry >= NumberOfEntries) {
    Reason = RKG_HWQ_SCHED_LOG_R_INTERRUPT;
  } else {
    Reason = RKG_HWQ_SCHED_LOG_R_OK;
  }
  if (Out != NULL) {
    Out->Action = (Reason != RKG_HWQ_SCHED_LOG_R_OK) ? RKG_HWQ_SCHED_LOG_A_REJECT
                : (Release != 0u) ? RKG_HWQ_SCHED_LOG_A_UNBIND : RKG_HWQ_SCHED_LOG_A_ACCEPT;
    Out->Reason = Reason;
  }
  return Reason;
}

// 条目编码：操作恒为 CONTEXT_STATE_CHANGE，保留域全部写 0。SDK 没定义"未定"或"未指定"状态，合法输入就是 0..3。
uint32_t
RkgHwqSchedLogEntryEncode (uint64_t GpuTimeStamp, uint64_t Context, uint32_t State, RKG_HWQ_SCHED_LOG_ENTRY *Out)
{
  if (State > RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY) {
    return RKG_HWQ_SCHED_LOG_R_STATE;
  }
  if (Out != NULL) {
    Out->GpuTimeStamp = GpuTimeStamp;
    Out->OperationType = RKG_HWQ_SCHED_LOG_OPERATION_CONTEXT_STATE_CHANGE;
    Out->ReservedOperationTypeBits = 0u;
    Out->Context = Context;
    Out->NewContextState = State;
    Out->Reserved = 0u;
  }
  return RKG_HWQ_SCHED_LOG_R_OK;
}

// 条目解码：先核长度，再核操作、状态与两个保留域。Out 与 In 可以相同，先读字段再写回不会丢数据。
uint32_t
RkgHwqSchedLogEntryDecode (const RKG_HWQ_SCHED_LOG_ENTRY *In, uint32_t Bytes, RKG_HWQ_SCHED_LOG_ENTRY *Out)
{
  RKG_HWQ_SCHED_LOG_ENTRY Temp;
  uint32_t                Reason;

  if (In == NULL || Bytes < RKG_HWQ_SCHED_LOG_ENTRY_BYTES) {
    return RKG_HWQ_SCHED_LOG_R_BYTES;
  }
  if (In->OperationType != RKG_HWQ_SCHED_LOG_OPERATION_CONTEXT_STATE_CHANGE) {
    Reason = RKG_HWQ_SCHED_LOG_R_OPERATION;
  } else if (In->NewContextState > RKG_HWQ_SCHED_LOG_STATE_READY_STANDBY) {
    Reason = RKG_HWQ_SCHED_LOG_R_STATE;
  } else if (In->ReservedOperationTypeBits != 0u || In->Reserved != 0u) {
    Reason = RKG_HWQ_SCHED_LOG_R_RESERVED;
  } else {
    Reason = RKG_HWQ_SCHED_LOG_R_OK;
  }
  if (Reason != RKG_HWQ_SCHED_LOG_R_OK || Out == NULL) {
    return Reason;
  }
  Temp = *In;
  *Out = Temp;
  return Reason;
}

// 环形游标：当前低 32 位就是要写的条目。写完一条后低 32 位 +1；到条目数时返回 0，同时高 32 位 +1。
// 原子头只由 SchedLock 下的写者更新，所以这里不需要 CAS；InterlockedExchange64 的发布仍在调用方做。
uint32_t
RkgHwqSchedLogCursor (uint64_t Atomic, uint32_t NumberOfEntries, uint32_t InterruptEntry,
                      RKG_HWQ_SCHED_LOG_CURSOR *Out)
{
  uint32_t Index = (uint32_t)(Atomic & 0xFFFFFFFFull);
  uint32_t Wrap = (uint32_t)(Atomic >> 32);
  uint32_t Next;
  uint32_t Reason;

  if (NumberOfEntries == 0u) {
    Reason = RKG_HWQ_SCHED_LOG_R_ENTRIES;
  } else if (Index >= NumberOfEntries) {
    Reason = RKG_HWQ_SCHED_LOG_R_HEADER;
  } else if (InterruptEntry >= NumberOfEntries) {
    Reason = RKG_HWQ_SCHED_LOG_R_INTERRUPT;
  } else {
    Reason = RKG_HWQ_SCHED_LOG_R_OK;
  }
  if (Reason != RKG_HWQ_SCHED_LOG_R_OK || Out == NULL) {
    return Reason;
  }
  Next = Index + 1u;
  if (Next == NumberOfEntries) {
    Next = 0u;
    Wrap++;
  }
  Out->EntryIndex = Index;
  Out->WraparoundCount = (uint32_t)(Atomic >> 32);
  Out->Interrupt = (Index == InterruptEntry) ? 1u : 0u;
  Out->Reserved = 0u;
  Out->NextAtomic = ((uint64_t)Wrap << 32) | Next;
  return Reason;
}

// ---- 建上下文入口建出的上下文上的硬件队列 ---------------------------------------------------------------

// 开关 1 且系统允许（HwSchActive）时硬件调度才真正生效；DDI 表在 DriverEntry 按开关 1 挂上。两个条件都成立才接受
// CreateContext 的 HwQueueSupported。只满足一个时按原样拒绝：没挂表时建出的队列没有人处理，系统允许但驱动没挂表时
// 系统也不会走到这里。
uint32_t
RkgHwqAcceptHwQueueSupported (uint32_t HwSchActive, uint32_t HwQueueDdiHooked)
{
  return (HwSchActive != 0u && HwQueueDdiHooked != 0u) ? RKG_HWQ_ACCEPT_YES : RKG_HWQ_ACCEPT_NO;
}

// 句柄的种类按魔数分辨。RKG_CONTEXT 还要求它建的时候带了 HwQueueSupported：没带的上下文不能挂队列，
// 调用方按无效句柄拒绝，不把它当成系统上下文去执行分页表。
uint32_t
RkgHwqOwnerFromMagic (uint32_t Magic, uint32_t CtxHwQueueSupported)
{
  if (Magic == RKG_HWQ_HWCTX_MAGIC) {
    return RKG_HWQ_OWNER_HWCTX;
  }
  if (Magic == RKG_HWQ_RKGCTX_MAGIC) {
    return (CtxHwQueueSupported != 0u) ? RKG_HWQ_OWNER_CONTEXT : RKG_HWQ_OWNER_CTX_NOFLAG;
  }
  return RKG_HWQ_OWNER_INVALID;
}

// 建队列走哪条路。只有两种归属能占组里的 CS 号：硬件上下文与普通上下文，且必须有组。硬件上下文没有组表示所在
// 进程没有内核对象预留区（只簿记），拒绝。普通上下文没有组时按 CtxNull 分两种：系统上下文执行分页命令表；
// GDI 空上下文只执行 blt/fill 记录（它的地址空间不属于分页进程，绝不能走分页表）。
uint32_t
RkgHwqQueuePath (uint32_t OwnerKind, uint32_t HasGroup, uint32_t CtxNull)
{
  if (OwnerKind == RKG_HWQ_OWNER_CONTEXT) {
    if (HasGroup != 0u) {
      return RKG_HWQ_QPATH_GROUP;
    }
    return (CtxNull != 0u) ? RKG_HWQ_QPATH_GDI : RKG_HWQ_QPATH_SYSTEM;
  }
  if (OwnerKind == RKG_HWQ_OWNER_HWCTX) {
    return (HasGroup != 0u) ? RKG_HWQ_QPATH_GROUP : RKG_HWQ_QPATH_REJECT;
  }
  return RKG_HWQ_QPATH_REJECT;
}

// 系统自己建分页队列时不给进度栅栏对象或映射；SubmitPagingToHwQueue 随后从分页包取本次栅栏的两个地址。
// 两个建队列地址都为 0 是有效输入，不是需要按 GPU VA 0 建映射的延后档（dxgmms2.sys 的反汇编结论）。
// 系统上下文给了非零 GPU VA 时按分页进程页表建写映射，作为提交没给写地址时的备选。
// GDI 队列：系统建队列时两个地址也为 0 （dxgkrnl.sys 的反汇编结论）；它的 GPU VA 属于
// GDI 进程，驱动不能拿分页进程的页表去映射。有组的队列由 GPU 写栅栏、CPU 收尾时写提交给的地址，不建映射。
uint32_t
RkgHwqCreateFencePlan (uint32_t Path, uint64_t GpuVa)
{
  return (Path == RKG_HWQ_QPATH_SYSTEM && GpuVa != 0ull) ? RKG_HWQ_FENCE_CREATE_MAP : RKG_HWQ_FENCE_CREATE_SUBMIT;
}

// 系统上下文队列的提交去向。PagingLock 是 KMUTEX：调用方在 PASSIVE 时当场执行分页表；更高 IRQL 时把命令表拷进
// 非分页内存，交给调度线程执行。别的归属不走这一条。
uint32_t
RkgHwqSysSubmitRoute (uint32_t OwnerKind, uint32_t AtPassive)
{
  if (OwnerKind != RKG_HWQ_OWNER_CONTEXT) {
    return RKG_HWQ_SYSSUB_REJECT;
  }
  return (AtPassive != 0u) ? RKG_HWQ_SYSSUB_INLINE : RKG_HWQ_SYSSUB_STAGED;
}

// 系统上下文队列的提交判定：分页命令表的私有数据不是 RKG_SUB_PRIV，只核进度栅栏。DMA 地址与长度沿用现有分页包
// 的做法（不要求 64 字节对齐；长度按记录条数向下取整），判定顺序：CPU VA → 栅栏号。
uint32_t
RkgHwqSysSubmitPlan (uint64_t FenceCpuVa, uint64_t FenceId)
{
  if (FenceCpuVa == 0ull || (FenceCpuVa & 7ull) != 0ull) {
    return RKG_HWQ_SYS_R_FENCE_VA;
  }
  if (FenceId == 0ull) {
    return RKG_HWQ_SYS_R_FENCE_ID;
  }
  return RKG_HWQ_SYS_R_OK;
}

// 写地址二选一：提交给的优先（SDK 注明它是"本次栅栏的内核 CPU VA"），驱动映射其次，选中者写入 *EffCpuVa。建队列给的
// 是只读映射，不参与。两处都空时按 FencePending 分档：映射还没建成（分页进程的页表当时还没描述栅栏页）就放行，完成
// 路径在 PASSIVE 补建；判定顺序与 RkgHwqSysSubmitPlan 一致：CPU VA → 栅栏号。
uint32_t
RkgHwqSysSubmitPlanVa (uint64_t SubmitCpuVa, uint64_t DriverCpuVa, uint32_t FencePending, uint64_t FenceId,
                       uint64_t *EffCpuVa)
{
  uint64_t Eff = (SubmitCpuVa != 0ull) ? SubmitCpuVa : DriverCpuVa;

  *EffCpuVa = Eff;
  if (Eff == 0ull) {
    if (FenceId == 0ull) {
      return RKG_HWQ_SYS_R_FENCE_ID;
    }
    return (FencePending != 0u) ? RKG_HWQ_SYS_R_OK : RKG_HWQ_SYS_R_FENCE_VA;
  }
  return RkgHwqSysSubmitPlan(Eff, FenceId);
}

const char *
RkgHwqSysSubReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_SYS_R_OK:       return "ok";
    case RKG_HWQ_SYS_R_FENCE_VA: return "the progress fence CPU VA is null or not 8-byte aligned";
    case RKG_HWQ_SYS_R_FENCE_ID: return "the progress fence id is 0";
    default:                     return "?";
  }
}

// dwm 的 GDI 空上下文可能带 HwQueueSupported 来建。硬件调度真正生效时接受它；没生效时
// 拒绝（系统不会为没挂表的驱动建队列）。没有这一位时照原样建空上下文。
uint32_t
RkgHwqNullCtxPlan (uint32_t Flags, uint32_t HwSchActive, uint32_t HwQueueDdiHooked)
{
  if ((Flags & RKG_HWQ_CTXFLAG_HWQUEUESUPPORTED) == 0u) {
    return RKG_HWQ_NULLCTX_NONE;
  }
  return (RkgHwqAcceptHwQueueSupported(HwSchActive, HwQueueDdiHooked) == RKG_HWQ_ACCEPT_YES)
             ? RKG_HWQ_NULLCTX_ACCEPT
             : RKG_HWQ_NULLCTX_REJECT;
}

// GDI 队列的私有数据按 RkgSubmitNull 的判定执行：头是 'DBLT' 且长度装得下记录、记录的 Size 等于记录大小时执行；
// 否则不执行。头不是 'DBLT' 是正常的 no-op（系统的空提交），不记拒绝。
uint32_t
RkgHwqGdiRecordPlan (uint32_t PrivBytes, uint32_t Magic, uint32_t Size, uint32_t RecBytes)
{
  if (PrivBytes < sizeof(uint32_t) || Magic != RKG_HWQ_GDI_REC_MAGIC) {
    return RKG_HWQ_GDI_NOP;
  }
  if (PrivBytes < RecBytes) {
    return RKG_HWQ_GDI_SKIP_SHORT;
  }
  if (Size != RecBytes) {
    return RKG_HWQ_GDI_SKIP_SIZE;
  }
  return RKG_HWQ_GDI_EXEC;
}

const char *
RkgHwqGdiPlanName (uint32_t Plan)
{
  switch (Plan) {
    case RKG_HWQ_GDI_NOP:        return "no 'DBLT' record";
    case RKG_HWQ_GDI_EXEC:       return "'DBLT' record";
    case RKG_HWQ_GDI_SKIP_SHORT: return "private data is shorter than the 'DBLT' record";
    case RKG_HWQ_GDI_SKIP_SIZE:  return "the 'DBLT' record size does not match";
    default:                     return "?";
  }
}

// 'DBLT' 记录登记表的两个判定（规则见 hwq.h）。逐字节比较整条记录：记录里任何一个字段被改都对不上。
uint32_t
RkgHwqGdiSealPut (RKG_HWQ_GDI_SEAL *Tab, uint32_t Count, uint32_t *Next, uint64_t Owner, const uint8_t *Rec)
{
  RKG_HWQ_GDI_SEAL *S;
  uint32_t          Prev;
  uint32_t          i;

  if (Tab == NULL || Next == NULL || Rec == NULL || Owner == 0ull || Count == 0u) {
    return 0u;
  }
  S = &Tab[*Next % Count];
  *Next = (*Next + 1u) % Count;
  Prev = S->Live;
  S->Owner = Owner;
  S->Live = 1u;
  S->Reserved = 0u;
  for (i = 0u; i < RKG_HWQ_GDI_REC_BYTES; i++) {
    S->Rec[i] = Rec[i];
  }
  return Prev;
}

uint32_t
RkgHwqGdiSealClaim (RKG_HWQ_GDI_SEAL *Tab, uint32_t Count, uint64_t Owner, const uint8_t *Rec)
{
  uint32_t k;
  uint32_t i;

  if (Tab == NULL || Rec == NULL || Owner == 0ull) {
    return 0u;
  }
  for (k = 0u; k < Count; k++) {
    RKG_HWQ_GDI_SEAL *S = &Tab[k];

    if (S->Live == 0u || S->Owner != Owner) {
      continue;
    }
    for (i = 0u; i < RKG_HWQ_GDI_REC_BYTES && S->Rec[i] == Rec[i]; i++) {
    }
    if (i == RKG_HWQ_GDI_REC_BYTES) {
      S->Live = 0u;                                  // 一条登记只执行一次
      return 1u;
    }
  }
  return 0u;
}

// SignalMonitoredFence 的分路（规则见 hwq.h）。GdiPlan 是写入点上的 RkgHwqGdiRecordPlan 结果，只对 1、2 两类有意义。
uint32_t
RkgHwqFenceRoute (uint32_t Type, uint32_t GroupQueue, uint32_t GdiPlan)
{
  if (Type == 0u) {
    return RKG_HWQ_FENCE_ROUTE_PAGING;
  }
  if (Type != 1u && Type != 2u) {
    return RKG_HWQ_FENCE_ROUTE_REFUSE_TYPE;
  }
  if (GroupQueue != 0u) {
    return RKG_HWQ_FENCE_ROUTE_GPU;
  }
  if (GdiPlan == RKG_HWQ_GDI_SKIP_SHORT || GdiPlan == RKG_HWQ_GDI_SKIP_SIZE) {
    return RKG_HWQ_FENCE_ROUTE_REFUSE_GDI;
  }
  return RKG_HWQ_FENCE_ROUTE_GDI;
}

const char *
RkgHwqFenceRouteName (uint32_t Route)
{
  switch (Route) {
    case RKG_HWQ_FENCE_ROUTE_PAGING:      return "appended to the paging command table";
    case RKG_HWQ_FENCE_ROUTE_GDI:         return "placed after the 'DBLT' record for the GDI queue executor";
    case RKG_HWQ_FENCE_ROUTE_GPU:         return "written by GPU instructions appended to the present command stream";
    case RKG_HWQ_FENCE_ROUTE_REFUSE_TYPE: return "unknown kernel submission type";
    case RKG_HWQ_FENCE_ROUTE_REFUSE_GDI:  return "an incomplete 'DBLT' record sits at the write position";
    default:                              return "?";
  }
}

RKGPU_W_STATIC_ASSERT(RKG_HWQ_FGPU_BYTES == JS_FENCE_BYTES, "the appended fence instructions are JsFenceStore's 12");

// 有组队列上 GPU 写栅栏的判定（规则见 hwq.h）。命令流的核对与提交时 RkgHwqSubmitCheck 对呈现记录的核对同口径：
// 这里放行的记录，加长之后在提交时仍满足"64 字节对齐、长度是 8 的倍数"。
uint32_t
RkgHwqFenceGpuPlan (const RKG_HWQ_FGPU_IN *In)
{
  if (In == NULL || In->PrivBytes < RKG_HWQ_SUB_PRIV_BYTES) {
    return RKG_HWQ_FGPU_R_PRIV;
  }
  if (In->Magic != RKG_SUB_PRIV_MAGIC || In->Version != RKG_SUB_PRIV_VERSION || In->Flags != RKG_SUB_F_PRESENT_BLT ||
      In->QueueCount != 1u) {
    return RKG_HWQ_FGPU_R_RECORD;
  }
  if (In->StreamSize == 0u || (In->StreamSize & 7u) != 0u || (In->StreamAddr & 63u) != 0u ||
      (In->DmaGpuVa != 0u && In->StreamAddr < In->DmaGpuVa) ||
      In->StreamSize > 0xFFFFFFFFu - RKG_HWQ_FGPU_BYTES) {
    return RKG_HWQ_FGPU_R_STREAM;
  }
  if (In->FenceGpuVa == 0u || (In->FenceGpuVa & 7u) != 0u || In->FenceGpuVa > 0xFFFFFFFFFFF8ull) {
    return RKG_HWQ_FGPU_R_FENCE;
  }
  if (In->DmaBytes < RKG_HWQ_FGPU_BYTES) {
    return RKG_HWQ_FGPU_R_DMA;
  }
  return RKG_HWQ_FGPU_R_OK;
}

const char *
RkgHwqFenceGpuReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_FGPU_R_OK:     return "ok";
    case RKG_HWQ_FGPU_R_PRIV:   return "the private data at the write position is shorter than a present record";
    case RKG_HWQ_FGPU_R_RECORD: return "the private data at the write position is not a present record written by DxgkDdiPresent";
    case RKG_HWQ_FGPU_R_STREAM: return "the present record's command stream is empty, unaligned, before the DMA buffer or too long";
    case RKG_HWQ_FGPU_R_FENCE:  return "the monitored fence GPU VA is 0, not 8-byte aligned or above 48 bits";
    case RKG_HWQ_FGPU_R_DMA:    return "the DMA buffer has no room for the fence instructions";
    case RKG_HWQ_FGPU_R_REGS:   return "the queue CS registers are not known";
    default:                    return "?";
  }
}

const char *
RkgHwqSchedLogReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_SCHED_LOG_R_OK:        return "ok";
    case RKG_HWQ_SCHED_LOG_R_NODE:      return "the node or engine ordinal is not 0";
    case RKG_HWQ_SCHED_LOG_R_ENTRIES:   return "the number of entries is 0";
    case RKG_HWQ_SCHED_LOG_R_BUFFER:    return "the log buffer CPU VA is null";
    case RKG_HWQ_SCHED_LOG_R_ALIGN:     return "the log buffer CPU VA is not 8-byte aligned";
    case RKG_HWQ_SCHED_LOG_R_INTERRUPT: return "the interrupt entry is outside the log buffer";
    case RKG_HWQ_SCHED_LOG_R_BYTES:     return "the scheduling log entry is too small";
    case RKG_HWQ_SCHED_LOG_R_OPERATION: return "the scheduling log operation is not a context state change";
    case RKG_HWQ_SCHED_LOG_R_STATE:     return "the scheduling log context state is not 0..3";
    case RKG_HWQ_SCHED_LOG_R_RESERVED:  return "the scheduling log reserved fields are not 0";
    case RKG_HWQ_SCHED_LOG_R_HEADER:    return "the first free entry index is outside the log buffer";
    default:                            return "?";
  }
}

// ---- 引擎复位窗口里的上报（规则见 hwq_calc.h） ---------------------------------------------------------------------------

// 窗口清零（不用 memset：本文件不引 string.h，内核与主机都只靠 rk3588gpu_wddm.h 的定宽整数）。
static void
RkgHwqWinClear (RKG_HWQ_WIN *W)
{
  W->Open = 0u;
  W->Held = 0u;
  W->Dropped = 0u;
  W->HeldDma = 0u;
  W->HeldPreempt = 0u;
  W->HeldSignal = 0u;
  W->HeldSusp = 0u;
  W->HeldFault = 0u;
  W->Fence = 0u;
  W->PreemptFence = 0u;
  W->Progress = 0u;
}

void
RkgHwqWinOpen (RKG_HWQ_WIN *W)
{
  if (W == NULL) {
    return;
  }
  RkgHwqWinClear(W);
  W->Open = 1u;
}

uint32_t
RkgHwqWinPlan (RKG_HWQ_WIN *W, uint32_t Type, uint64_t Value, uint32_t *Reason)
{
  uint32_t R;
  uint32_t Action;

  if (W == NULL) {
    R = RKG_HWQ_WIN_R_NO_NODE;
    Action = RKG_HWQ_WIN_REPORT;
  } else if (W->Open == 0u) {
    R = RKG_HWQ_WIN_R_CLOSED;
    Action = RKG_HWQ_WIN_REPORT;
  } else {
    switch (Type) {
      case RKG_HWQ_INT_DMA_COMPLETED:
      case RKG_HWQ_INT_DMA_PAGE_FAULTED:
        // 页错误也让节点的完成值走到肇事号（系统把它当这一号的完成），补报时并进最大完成号，故障载荷不再送出
        if (W->HeldDma == 0u || (int32_t)((uint32_t)Value - W->Fence) > 0) {
          W->Fence = (uint32_t)Value;
        }
        W->HeldDma++;
        W->Held++;
        R = RKG_HWQ_WIN_R_COMPLETION;
        Action = RKG_HWQ_WIN_HOLD;
        break;
      case RKG_HWQ_INT_DMA_PREEMPTED:
        W->PreemptFence = (uint32_t)Value;
        W->HeldPreempt++;
        W->Held++;
        R = RKG_HWQ_WIN_R_COMPLETION;
        Action = RKG_HWQ_WIN_HOLD;
        break;
      case RKG_HWQ_INT_MONITORED_FENCE_SIGNALED:
      case RKG_HWQ_INT_NATIVE_FENCE_SIGNALED:
        if (W->HeldSignal == 0u || Value > W->Progress) {
          W->Progress = Value;
        }
        W->HeldSignal++;
        W->Held++;
        R = RKG_HWQ_WIN_R_COMPLETION;
        Action = RKG_HWQ_WIN_HOLD;
        break;
      case RKG_HWQ_INT_GPU_ENGINE_TIMEOUT:
        // 窗口里引擎刚复位完、系统还没重新允许它的中断；引擎此时若又判死，ResumeHwEngine 的判定返回失败、系统整卡复位，
        // 超时不会丢失。补报反而会让系统对刚复位的引擎再排一次复位。
        W->Dropped++;
        R = RKG_HWQ_WIN_R_TIMEOUT;
        Action = RKG_HWQ_WIN_DROP;
        break;
      case RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED:
      case RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED:
        // dxgmms2 的 VidSchiProcessIsrSuspendContextCompleted 与 VidSchiProcessIsrHwQueuePageFaulted 与完成类一样查节点的
        // 位图与状态字：窗口里上报会被静默丢弃，或以 0x119 子类型 0x10 终止系统。挂起完成的载荷在组上（运行时句柄与挂起
        // 栅栏），关窗之后按组重判再报；页错误的第一笔载荷由 hwq.c 另存，窗口只记笔数。
        if (Type == RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED) {
          W->HeldSusp++;
        } else {
          W->HeldFault++;
        }
        W->Held++;
        R = RKG_HWQ_WIN_R_SYS_GATED;
        Action = RKG_HWQ_WIN_HOLD;
        break;
      default:
        R = RKG_HWQ_WIN_R_NOT_GATED;
        Action = RKG_HWQ_WIN_REPORT;
        break;
    }
  }
  if (Reason != NULL) {
    *Reason = R;
  }
  return Action;
}

uint32_t
RkgHwqWinResume (RKG_HWQ_WIN *W, RKG_HWQ_WIN *Out, uint32_t *Reason)
{
  uint32_t R;

  if (Out != NULL) {
    RkgHwqWinClear(Out);
  }
  if (W == NULL || W->Open == 0u) {
    R = RKG_HWQ_WIN_R_NOT_OPEN;
  } else {
    if (Out != NULL) {
      *Out = *W;
    }
    R = (W->Held != 0u) ? RKG_HWQ_WIN_R_REPLAY : RKG_HWQ_WIN_R_EMPTY;
  }
  if (W != NULL) {
    RkgHwqWinClear(W);                               // 关窗口：Open 与累计一起清掉，下一次复位从零开始
  }
  if (Reason != NULL) {
    *Reason = R;
  }
  return (R == RKG_HWQ_WIN_R_REPLAY) ? RKG_HWQ_WIN_REPLAY : RKG_HWQ_WIN_NOTHING;
}

// 与 RkgHwqWinResume 同样拷出并关闭，结论不同：系统不会再调 ResumeHwEngine，压住的上报丢弃（理由见 hwq_calc.h）。
uint32_t
RkgHwqWinAbandon (RKG_HWQ_WIN *W, RKG_HWQ_WIN *Out, uint32_t *Reason)
{
  uint32_t R;

  if (Out != NULL) {
    RkgHwqWinClear(Out);
  }
  if (W == NULL || W->Open == 0u) {
    R = RKG_HWQ_WIN_R_NOT_OPEN;
  } else {
    if (Out != NULL) {
      *Out = *W;
    }
    R = (W->Held != 0u) ? RKG_HWQ_WIN_R_DISCARD : RKG_HWQ_WIN_R_EMPTY;
  }
  if (W != NULL) {
    RkgHwqWinClear(W);
  }
  if (Reason != NULL) {
    *Reason = R;
  }
  return (R == RKG_HWQ_WIN_R_DISCARD) ? RKG_HWQ_WIN_DISCARD : RKG_HWQ_WIN_NOTHING;
}

const char *
RkgHwqWinReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_WIN_R_CLOSED:     return "the node is not in an engine reset window";
    case RKG_HWQ_WIN_R_NO_NODE:    return "the report does not belong to a node with a reset window";
    case RKG_HWQ_WIN_R_NOT_GATED:  return "the OS does not check the node reset state for this interrupt type "
                                          "(scheduling log full, unknown types)";
    case RKG_HWQ_WIN_R_COMPLETION: return "completion report between ResetHwEngine and ResumeHwEngine (dxgmms2 bugchecks 0x119 "
                                          "subtype 0x10 on it): held, replayed when ResumeHwEngine is entered";
    case RKG_HWQ_WIN_R_TIMEOUT:    return "engine timeout between ResetHwEngine and ResumeHwEngine: dropped (the engine was just "
                                          "reset; a faulted engine fails ResumeHwEngine and the OS resets the adapter)";
    case RKG_HWQ_WIN_R_REPLAY:     return "held completion reports replayed";
    case RKG_HWQ_WIN_R_EMPTY:      return "the reset window was open, nothing was held";
    case RKG_HWQ_WIN_R_NOT_OPEN:   return "no reset window was open (ResetHwEngine did not return success before)";
    case RKG_HWQ_WIN_R_DISCARD:    return "the reset window was still open and the OS will not call ResumeHwEngine for it: "
                                          "closed, held reports discarded (RestartFromTimeout reports the last submitted "
                                          "fence of every node; fence values stay in memory)";
    case RKG_HWQ_WIN_R_SYS_GATED:  return "the OS checks the node reset state for this interrupt type too (dxgmms2 bugchecks "
                                          "0x119 subtype 0x10 while the state is 2, silently drops it while the state is 1): "
                                          "held, replayed when ResumeHwEngine is entered";
    default:                       return "?";
  }
}

uint32_t
RkgHwqWinSuspendReplayPlan (uint32_t Pending, uint64_t RtHandle, uint64_t DrvHandle, uint32_t Destroyed, uint32_t *Why)
{
  uint32_t Plan;

  if (Pending == 0u) {
    return RKG_HWQ_WIN_REPLAY_SKIP;
  }
  Plan = RkgHwqSuspendReportPlan(RtHandle, DrvHandle, Destroyed);
  if (Why != NULL) {
    *Why = Plan;
  }
  return (Plan == RKG_HWQ_SUSP_RPT_SEND) ? RKG_HWQ_WIN_REPLAY_SEND : RKG_HWQ_WIN_REPLAY_DROP;
}

const char *
RkgHwqWinTypeName (uint32_t Type)
{
  switch (Type) {
    case RKG_HWQ_INT_DMA_COMPLETED:             return "DMA_COMPLETED";
    case RKG_HWQ_INT_DMA_PREEMPTED:             return "DMA_PREEMPTED";
    case RKG_HWQ_INT_DMA_PAGE_FAULTED:          return "DMA_PAGE_FAULTED";
    case RKG_HWQ_INT_MONITORED_FENCE_SIGNALED:  return "MONITORED_FENCE_SIGNALED";
    case RKG_HWQ_INT_HWQUEUE_PAGE_FAULTED:      return "HWQUEUE_PAGE_FAULTED";
    case RKG_HWQ_INT_SCHEDULING_LOG_INTERRUPT:  return "SCHEDULING_LOG_INTERRUPT";
    case RKG_HWQ_INT_GPU_ENGINE_TIMEOUT:        return "GPU_ENGINE_TIMEOUT";
    case RKG_HWQ_INT_SUSPEND_CONTEXT_COMPLETED: return "SUSPEND_CONTEXT_COMPLETED";
    case RKG_HWQ_INT_NATIVE_FENCE_SIGNALED:     return "NATIVE_FENCE_SIGNALED";
    default:                                    return "other";
  }
}

// ---- 整卡复位清理期（Tdr.Active 为 1）的系统上下文提交与上报（规则见 hwq_calc.h） --------------------------------------

uint32_t
RkgHwqTdrLogNote (RKG_HWQ_TDRLOG *L, uint64_t Round, uint32_t Mask, uint32_t *Nth)
{
  uint32_t k;

  if (L == NULL) {
    return RKG_HWQ_TDRLOG_COUNT;
  }
  if (L->Round != Round) {
    L->Round = Round;                                // 新的一轮复位：行数与计数从零开始
    L->Lines = 0u;
    L->Over = 0u;
    for (k = 0u; k < RKG_HWQ_TDRK_COUNT; k++) {
      L->Count.N[k] = 0u;
    }
  }
  for (k = 0u; k < RKG_HWQ_TDRK_COUNT; k++) {
    if ((Mask & (1u << k)) != 0u) {
      L->Count.N[k]++;
    }
  }
  L->Lines++;
  if (L->Lines > RKG_HWQ_TDRLOG_LIMIT) {
    L->Over++;
    if (Nth != NULL) {
      *Nth = L->Over;
    }
    return RKG_HWQ_TDRLOG_COUNT;
  }
  if (Nth != NULL) {
    *Nth = L->Lines;
  }
  return RKG_HWQ_TDRLOG_WRITE;
}

uint32_t
RkgHwqTdrLogClose (RKG_HWQ_TDRLOG *L, uint64_t Round, RKG_HWQ_TDRCNT *Count, uint32_t *Lines, uint32_t *Over)
{
  uint32_t k;
  uint32_t Any;

  if (Lines != NULL) {
    *Lines = 0u;
  }
  if (Over != NULL) {
    *Over = 0u;
  }
  if (Count != NULL) {
    for (k = 0u; k < RKG_HWQ_TDRK_COUNT; k++) {
      Count->N[k] = 0u;
    }
  }
  if (L == NULL) {
    return 0u;
  }
  // 只交代这一轮：Round 与表里记的轮次不同时（上一轮收口留下的残留）没有属于它的行，返回 0
  Any = 0u;
  if (L->Round == Round) {
    Any = (L->Lines != 0u) ? 1u : 0u;
    if (Lines != NULL) {
      *Lines = L->Lines;
    }
    if (Over != NULL) {
      *Over = L->Over;
    }
    if (Count != NULL) {
      *Count = L->Count;
    }
  }
  L->Round = Round;                                  // 这一轮收口：下一轮（新的 T0）重新从零开始
  L->Lines = 0u;
  L->Over = 0u;
  for (k = 0u; k < RKG_HWQ_TDRK_COUNT; k++) {
    L->Count.N[k] = 0u;
  }
  return Any;
}

// ---- 引擎复位 DDI 里的等待与上限（规则见 hwq_calc.h） ---------------------------------------------------------------------

// 一步一行：名字、等的对象、上限。HW 一行的上限是它里面各个限时等待之和：MCU DISABLE 100 ms、清缓存 100 ms、软复位
// 100 ms、L2 上电 20 ms，失败补一次 CRU 硬复位后再做一遍这四步，AS0 100 ms、段重拷前清缓存 100 ms、MCU 启动 1000 ms、
// CFG 应答 100 ms，合计约 1.9 s，取 2000 ms。CORE 一行含一次 HwGate 独占、PING 100 ms 与 TERMINATE 应答 100 ms。
typedef struct _RKG_HWQ_RSTEP_ROW {
  const char *Name;
  const char *Wait;
  uint32_t    LimitMs;
} RKG_HWQ_RSTEP_ROW;

static const RKG_HWQ_RSTEP_ROW RkgHwqRStepTab[RKG_HWQ_RSTEP_COUNT] = {
  [RKG_HWQ_RSTEP_GATE]        = { "self-reset gate", "HwGate exclusive (bounded)", RKG_HWQ_RESET_GATE_MS },
  [RKG_HWQ_RSTEP_HW]          = { "hardware reset steps", "MCU stop, soft reset, AS0, firmware reload, MCU boot, GLB CFG ack "
                                  "(each bounded)", 2000u },
  [RKG_HWQ_RSTEP_CORE]        = { "engine reset core", "HwGate exclusive, firmware PING, CSG TERMINATE acks", 1300u },
  [RKG_HWQ_RSTEP_PEND]        = { "killed-group scan", "SchedLock (holder bounded)", 100u },
  [RKG_HWQ_RSTEP_INVALIDATE]  = { "invalidate hw contexts", "DxgkCbInvalidateHwContext (OS callback)", 200u },
  [RKG_HWQ_RSTEP_WINDOW]      = { "open reset window", "DxgkCbSynchronizeExecution (interrupt lock)", 10u },
  [RKG_HWQ_RSTEP_REPLAY]      = { "close window and replay", "DxgkCbSynchronizeExecution and node reporters", 10u },
  [RKG_HWQ_RSTEP_RESUME_GATE] = { "resume gate", "HwGate exclusive (bounded)", RKG_HWQ_RESET_GATE_MS },
  [RKG_HWQ_RSTEP_PING]        = { "resume ping", "GLB PING ack (bounded)", 100u },
};

uint32_t
RkgHwqResetStepLimitMs (uint32_t Step)
{
  return (Step < RKG_HWQ_RSTEP_COUNT) ? RkgHwqRStepTab[Step].LimitMs : 0u;
}

// 限时等待超时与步骤报失败都去向"失败返回"；做完而超过上限的只记原因（观察类步骤不能中途放弃，限时类步骤到上限
// 时已返回 TIMEOUT，不会走到这一支）。上限按毫秒比，用时按微秒给，到上限当毫秒的整数倍为止不算超。
uint32_t
RkgHwqResetStepPlan (uint32_t Step, uint32_t Status, uint64_t ElapsedUs, RKG_HWQ_RSTEP_PLAN *Out)
{
  uint32_t Action = RKG_HWQ_RSTEP_NEXT;
  uint32_t Reason = RKG_HWQ_RSTEP_R_OK;
  uint32_t Limit = RkgHwqResetStepLimitMs(Step);

  if (Step >= RKG_HWQ_RSTEP_COUNT) {
    Action = RKG_HWQ_RSTEP_FAIL;
    Reason = RKG_HWQ_RSTEP_R_UNKNOWN;
  } else if (Status == RKG_HWQ_RSTEP_ST_TIMEOUT) {
    Action = RKG_HWQ_RSTEP_FAIL;
    Reason = RKG_HWQ_RSTEP_R_TIMEOUT;
  } else if (Status != RKG_HWQ_RSTEP_ST_OK) {
    Action = RKG_HWQ_RSTEP_FAIL;
    Reason = RKG_HWQ_RSTEP_R_ERROR;
  } else if (ElapsedUs > (uint64_t)Limit * 1000u) {
    Reason = RKG_HWQ_RSTEP_R_OVERRUN;
  }
  if (Out != NULL) {
    Out->Action = Action;
    Out->Reason = Reason;
    Out->LimitMs = Limit;
  }
  return Action;
}

uint32_t
RkgHwqResetStepSeq (const uint32_t *Step, const uint32_t *Status, const uint64_t *ElapsedUs, uint32_t N,
                    RKG_HWQ_RSTEP_PLAN *Out)
{
  uint32_t i;

  for (i = 0; i < N; i++) {
    if (RkgHwqResetStepPlan(Step[i], Status[i], ElapsedUs[i], Out) == RKG_HWQ_RSTEP_FAIL) {
      return i;
    }
  }
  return N;
}

const char *
RkgHwqResetStepName (uint32_t Step)
{
  return (Step < RKG_HWQ_RSTEP_COUNT) ? RkgHwqRStepTab[Step].Name : "?";
}

const char *
RkgHwqResetStepWaitName (uint32_t Step)
{
  return (Step < RKG_HWQ_RSTEP_COUNT) ? RkgHwqRStepTab[Step].Wait : "?";
}

const char *
RkgHwqResetStepReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_RSTEP_R_OK:      return "done within the limit";
    case RKG_HWQ_RSTEP_R_OVERRUN: return "done, but over the limit (the wait cannot be abandoned midway)";
    case RKG_HWQ_RSTEP_R_TIMEOUT: return "the bounded wait reached its limit: fail the DDI, the OS escalates to an adapter reset";
    case RKG_HWQ_RSTEP_R_ERROR:   return "the step failed: fail the DDI, the OS escalates to an adapter reset";
    case RKG_HWQ_RSTEP_R_UNKNOWN: return "the step number is not in the table";
    default:                      return "?";
  }
}

// ---- 引擎复位时作废被终止组的硬件上下文（规则见 hwq_calc.h） ------------------------------------------------------------

// 已有句柄排第一：CreateHwContext 记下的句柄与先前记下的句柄都不覆盖。运行时句柄为空或等于驱动句柄，都说明没有
// 取到系统的句柄；拿它调 DxgkCbInvalidateHwContext，系统会把驱动对象视为自己的上下文解析。
uint32_t
RkgHwqInvalidateHandlePlan (uint64_t Existing, uint64_t RtHandle, uint64_t DrvHandle)
{
  if (Existing != 0u) {
    return RKG_HWQ_INVH_KEEP;
  }
  if (RtHandle == 0u) {
    return RKG_HWQ_INVH_NO_RT;
  }
  if (RtHandle == DrvHandle) {
    return RKG_HWQ_INVH_DRIVER;
  }
  return RKG_HWQ_INVH_RECORD;
}

const char *
RkgHwqInvalidateHandleName (uint32_t Plan)
{
  switch (Plan) {
    case RKG_HWQ_INVH_RECORD: return "record the runtime context handle";
    case RKG_HWQ_INVH_KEEP:   return "the group already has a handle, kept";
    case RKG_HWQ_INVH_NO_RT:  return "no runtime context handle was recorded at CreateContext";
    case RKG_HWQ_INVH_DRIVER: return "the runtime context handle equals the driver handle";
    default:                  return "?";
  }
}

// 被终止的组按约定全部作废；没被终止的组 ResumeHwEngine 之后仍然调度，作废它会让无关的应用收到设备移除。
// 句柄为空时没有可作废的对象，只写原因。主因与连带：作业超时杀掉的组就是挂住的组，一律主因；系统直接复位时
// 取组终止时定的旁观者标记（头文件里 CollateralDamage = 1 是"不是主因、但受牵连" [SDK: shared/d3dkmddi.h 的 DXGK_INVALIDATEHWCONTEXTFLAGS]）。
uint32_t
RkgHwqResetInvalidatePlan (uint32_t Source, uint32_t Terminated, uint32_t HasHwContext, uint32_t Innocent,
                           RKG_HWQ_INV_PLAN *Out)
{
  uint32_t Action = RKG_HWQ_RESET_CTX_SKIP;
  uint32_t Collateral = 0u;
  uint32_t Reason;

  if (Terminated == 0u) {
    Reason = RKG_HWQ_INV_R_NOT_TERMINATED;
  } else if (HasHwContext == 0u) {
    Reason = RKG_HWQ_INV_R_NO_CONTEXT;
  } else {
    Action = RKG_HWQ_RESET_CTX_INVALIDATE;
    Collateral = (Source != RKG_HWQ_RESET_SRC_JOB_TIMEOUT && Innocent != 0u) ? 1u : 0u;
    Reason = (Collateral != 0u) ? RKG_HWQ_INV_R_COLLATERAL : RKG_HWQ_INV_R_CULPRIT;
  }
  if (Out != NULL) {
    Out->Action = Action;
    Out->Collateral = Collateral;
    Out->Reason = Reason;
  }
  return Action;
}

const char *
RkgHwqResetInvalidateReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_HWQ_INV_R_CULPRIT:        return "invalidated as the cause of the hang (collateral 0)";
    case RKG_HWQ_INV_R_COLLATERAL:     return "invalidated as collateral damage (collateral 1)";
    case RKG_HWQ_INV_R_NOT_TERMINATED: return "not terminated by the reset, it keeps running after ResumeHwEngine";
    case RKG_HWQ_INV_R_NO_CONTEXT:     return "no OS context handle recorded (bookkeeping-only context), nothing to invalidate";
    default:                           return "?";
  }
}

const char *
RkgHwqResetSourceName (uint32_t Source)
{
  switch (Source) {
    case RKG_HWQ_RESET_SRC_OS:          return "terminated by this ResetHwEngine";
    case RKG_HWQ_RESET_SRC_JOB_TIMEOUT: return "killed earlier by the driver (timeout or job error)";
    default:                            return "?";
  }
}

uint32_t
RkgHwqFailLogNote (RKG_HWQ_FAILLOG_SLOT *Tab, uint32_t Count, uint32_t *Next, uint64_t Key, uint32_t *Nth)
{
  uint32_t i;
  uint32_t Free = Count;
  uint32_t Slot;

  if (Nth != NULL) {
    *Nth = 0u;
  }
  if (Tab == NULL || Count == 0u || Next == NULL || Key == 0u) {
    return RKG_HWQ_FAILLOG_COUNT;
  }
  for (i = 0; i < Count; i++) {
    if (Tab[i].Key == Key) {
      if (Tab[i].Count != 0xFFFFFFFFu) {
        Tab[i].Count++;
      }
      if (Nth != NULL) {
        *Nth = Tab[i].Count;
      }
      return ((Tab[i].Count % RKG_HWQ_FAILLOG_EVERY) == 0u) ? RKG_HWQ_FAILLOG_SUMMARY : RKG_HWQ_FAILLOG_COUNT;
    }
    if (Tab[i].Key == 0u && Free == Count) {
      Free = i;
    }
  }
  if (Free != Count) {
    Slot = Free;
  } else {
    Slot = *Next % Count;                            // 表满：顶掉轮转位置上的格，那个地址再出现时重新算第一条
    *Next = (Slot + 1u) % Count;
  }
  Tab[Slot].Key = Key;
  Tab[Slot].Count = 1u;
  if (Nth != NULL) {
    *Nth = 1u;
  }
  return RKG_HWQ_FAILLOG_FIRST;
}

uint32_t
RkgHwqFailLogForget (RKG_HWQ_FAILLOG_SLOT *Tab, uint32_t Count, uint64_t Key)
{
  uint32_t i;
  uint32_t N;

  if (Tab == NULL || Key == 0u) {
    return 0u;
  }
  for (i = 0; i < Count; i++) {
    if (Tab[i].Key == Key) {
      N = Tab[i].Count;
      Tab[i].Key = 0u;
      Tab[i].Count = 0u;
      return N;
    }
  }
  return 0u;
}

// ---- 要作废硬件上下文的组：进度栅栏的暂扣（做法与判定次序见 hwq_calc.h） ------------------------------------------------

uint32_t
RkgHwqHoldArmPlan (uint32_t Listed, uint32_t HasHwContext, uint32_t *Reason)
{
  uint32_t R = RKG_HWQ_HOLD_R_OK;

  if (Listed == 0u) {
    R = RKG_HWQ_HOLD_R_NOT_LISTED;                   // 不会被作废，系统了结不到它
  } else if (HasHwContext == 0u) {
    R = RKG_HWQ_HOLD_R_NO_CONTEXT;
  }
  if (Reason != NULL) {
    *Reason = R;
  }
  return (R == RKG_HWQ_HOLD_R_OK) ? RKG_HWQ_HOLD_ARM : RKG_HWQ_HOLD_NOARM;
}

uint32_t
RkgHwqHoldRetire (RKG_HWQ_HOLD_SLOT *Tab, uint32_t Cap, uint32_t Armed, uint32_t Failed, uint32_t QueueDead,
                  uint32_t Group, uint32_t Cs, uint64_t Queue, uint64_t Value, uint64_t Va, uint64_t FenceNow,
                  uint32_t Error, uint32_t *Reason)
{
  uint32_t i;
  uint32_t Free = Cap;
  uint32_t R = RKG_HWQ_HOLD_R_OK;
  uint32_t Action = RKG_HWQ_HOLD_WRITE;

  // 没有表、组号 0（与空格同值）或没有写地址时无从暂扣，按不在暂扣中处理：调用方按原样写
  if (Armed == 0u || Tab == NULL || Cap == 0u || Group == 0u || Va == 0u) {
    R = RKG_HWQ_HOLD_R_NOT_ARMED;
  } else if (Failed == 0u) {
    R = RKG_HWQ_HOLD_R_JOB_OK;
  } else if (QueueDead != 0u) {
    R = RKG_HWQ_HOLD_R_QUEUE_DEAD;
  } else {
    for (i = 0; i < Cap; i++) {
      if (Tab[i].Group == Group && Tab[i].Cs == Cs && Tab[i].Queue == Queue) {
        if (Tab[i].Jobs != 0xFFFFFFFFu) {
          Tab[i].Jobs++;
        }
        if (Value > Tab[i].Value) {                  // 只增不减：退役按提交顺序，乱序时也不让小值顶掉大值
          Tab[i].Value = Value;
          Tab[i].Va = Va;
        }
        Action = RKG_HWQ_HOLD_MORE;
        break;
      }
      if (Tab[i].Group == 0u && Free == Cap) {
        Free = i;
      }
    }
    if (Action != RKG_HWQ_HOLD_MORE) {
      if (Free == Cap) {
        R = RKG_HWQ_HOLD_R_TABLE_FULL;
      } else {
        Tab[Free].Group = Group;
        Tab[Free].Cs = Cs;
        Tab[Free].Queue = Queue;
        Tab[Free].Value = Value;
        Tab[Free].Va = Va;
        Tab[Free].First = FenceNow;
        Tab[Free].Jobs = 1u;
        Tab[Free].Error = Error;
        Action = RKG_HWQ_HOLD_KEPT;
      }
    }
  }
  if (Reason != NULL) {
    *Reason = R;
  }
  return Action;
}

uint32_t
RkgHwqHoldTake (RKG_HWQ_HOLD_SLOT *Tab, uint32_t Cap, uint32_t Group, RKG_HWQ_HOLD_SLOT *Out)
{
  uint32_t i;

  if (Tab == NULL || Out == NULL) {
    return 0u;
  }
  for (i = 0; i < Cap; i++) {
    if (Tab[i].Group != 0u && (Group == 0u || Tab[i].Group == Group)) {
      *Out = Tab[i];
      Tab[i].Group = 0u;
      Tab[i].Cs = 0u;
      Tab[i].Queue = 0u;
      Tab[i].Value = 0u;
      Tab[i].Va = 0u;
      Tab[i].First = 0u;
      Tab[i].Jobs = 0u;
      Tab[i].Error = 0u;
      return 1u;
    }
  }
  return 0u;
}

uint32_t
RkgHwqHoldTakeQueue (RKG_HWQ_HOLD_SLOT *Tab, uint32_t Cap, uint32_t Group, uint32_t Cs, uint64_t Queue,
                     RKG_HWQ_HOLD_SLOT *Out)
{
  uint32_t i;

  if (Tab == NULL || Out == NULL || Group == 0u) {
    return 0u;
  }
  for (i = 0; i < Cap; i++) {
    if (Tab[i].Group == Group && Tab[i].Cs == Cs && Tab[i].Queue == Queue) {
      *Out = Tab[i];
      Tab[i].Group = 0u;
      Tab[i].Cs = 0u;
      Tab[i].Queue = 0u;
      Tab[i].Value = 0u;
      Tab[i].Va = 0u;
      Tab[i].First = 0u;
      Tab[i].Jobs = 0u;
      Tab[i].Error = 0u;
      return 1u;
    }
  }
  return 0u;
}

uint32_t
RkgHwqHoldSettlePlan (uint32_t Outcome, uint32_t QueueAlive, uint32_t WaitsInvalidate, uint32_t *Reason)
{
  uint32_t R;
  uint32_t Action;

  if (Outcome == RKG_HWQ_HOLD_INV_OK) {
    R = RKG_HWQ_HOLD_R_INVALIDATED;
    Action = RKG_HWQ_HOLD_DISCARD;
  } else if (QueueAlive == 0u) {
    R = RKG_HWQ_HOLD_R_QUEUE_GONE;                   // 队列已拆：系统已回收栅栏，写地址不再可用
    Action = RKG_HWQ_HOLD_DROP;
  } else if (Outcome == RKG_HWQ_HOLD_INV_NONE && WaitsInvalidate != 0u) {
    // 组在这次 ResetHwEngine 取受害表之后才被杀（作业超时等）：它的 GPU_ENGINE_TIMEOUT 还会带来下一次 ResetHwEngine，
    // 补写就等于在作废之前报完成
    R = RKG_HWQ_HOLD_R_WAIT_INVALIDATE;
    Action = RKG_HWQ_HOLD_KEEP;
  } else {
    R = (Outcome == RKG_HWQ_HOLD_INV_FAILED) ? RKG_HWQ_HOLD_R_INV_FAILED :
        ((Outcome == RKG_HWQ_HOLD_INV_SKIPPED) ? RKG_HWQ_HOLD_R_INV_SKIPPED : RKG_HWQ_HOLD_R_NO_RESULT);
    Action = RKG_HWQ_HOLD_WRITE_BACK;
  }
  if (Reason != NULL) {
    *Reason = R;
  }
  return Action;
}

// 不写 default：本函数内 C4062 按错误处理，RKG_HWQ_HOLD_REASON 增删一项而这里漏写时编译不过；表外的值落到末尾回 "?"。
#pragma warning(push)
#pragma warning(error: 4062)
const char *
RkgHwqHoldReasonName (uint32_t Reason)
{
  switch ((RKG_HWQ_HOLD_REASON)Reason) {
    case RKG_HWQ_HOLD_R_OK:          return "held until the invalidate result";
    case RKG_HWQ_HOLD_R_NOT_LISTED:  return "the group is over the victim list capacity, its hw context is not invalidated";
    case RKG_HWQ_HOLD_R_NO_CONTEXT:  return "the group has no OS hw context handle, nothing is invalidated";
    case RKG_HWQ_HOLD_R_NOT_ARMED:   return "not inside a held engine reset finish";
    case RKG_HWQ_HOLD_R_JOB_OK:      return "the job completed without error";
    case RKG_HWQ_HOLD_R_QUEUE_DEAD:  return "the hw queue is being destroyed, its fences are written before DestroyHwQueue returns";
    case RKG_HWQ_HOLD_R_TABLE_FULL:  return "the hold table is full";
    case RKG_HWQ_HOLD_R_INVALIDATED: return "the hw context was invalidated, the OS writes the fence while it runs the context down";
    case RKG_HWQ_HOLD_R_INV_FAILED:  return "DxgkCbInvalidateHwContext failed";
    case RKG_HWQ_HOLD_R_INV_SKIPPED: return "the hw context was not invalidated";
    case RKG_HWQ_HOLD_R_NO_RESULT:   return "ResetHwEngine ended without an invalidate result for the group";
    case RKG_HWQ_HOLD_R_WAIT_INVALIDATE:
      return "the group was killed after the victim list was taken and still waits for its hw context to be invalidated "
             "by the next ResetHwEngine";
    case RKG_HWQ_HOLD_R_QUEUE_DESTROY:
      return "the hw queue is destroyed before its hw context is invalidated, its fences are written before "
             "DestroyHwQueue returns";
    case RKG_HWQ_HOLD_R_ADAPTER_RESET:
      return "the adapter is reset or restarted, the OS ran the hw contexts down and wrote their progress fences itself";
    case RKG_HWQ_HOLD_R_QUEUE_GONE:  return "the group or the hw queue is gone, the OS reclaimed the fence";
  }
  return "?";
}
#pragma warning(pop)

// 暂扣来源的日志名：写在暂扣、不暂扣两行的行首，说明是哪一处收尾。
const char *
RkgHwqHoldSrcName (uint32_t Src)
{
  switch (Src) {
    case RKG_HWQ_HOLD_SRC_RESET:   return "reset hw engine";
    case RKG_HWQ_HOLD_SRC_KILL:    return "group killed by the driver";
    case RKG_HWQ_HOLD_SRC_WAITCTX: return "submission to a group killed by the driver";
    default:                       return "?";
  }
}

const char *
RkgHwqHoldSettleName (uint32_t Action)
{
  switch (Action) {
    case RKG_HWQ_HOLD_DISCARD:    return "discarded";
    case RKG_HWQ_HOLD_WRITE_BACK: return "written back";
    case RKG_HWQ_HOLD_DROP:       return "dropped";
    case RKG_HWQ_HOLD_KEEP:       return "kept";
    default:                      return "?";
  }
}
