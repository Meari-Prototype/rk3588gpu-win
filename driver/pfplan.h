// pfplan.h：节点 0 的页错误记到哪里、何时上报、报哪个号。
// 文档：KMD-RCV-PF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 preemptplan.h：不引用 ntddk.h 与 render.h，内核（submit.c）与主机单测（test/hosttest_sched.c）编同一份；
// 定宽整数取 rk3588gpu_wddm.h 的双模式定义。输入是调用方取的快照，这里只做判定：不访问锁、不读写寄存器、不解引用指针。
//
// 系统一侧的规则（dxgmms2.sys 10.0.26100.9444 的反汇编，整理在 docs/external/dxgkrnl/scheduling.md 的"页错误上报"一节）：
//  - 软件调度节点上，DMA_PAGE_FAULTED 的 FaultedFenceId 必须落在 [节点最后完成值, 节点最后提交值]，越界蓝屏 0x119 子类型 1。
//  - 通过检查后，系统从这个节点的硬件队列（已交给驱动、未完成的包）队头起逐个弹包：号不等的按已完成处理，停在号相等的
//    包上，把它标为页错误、把它的设备置错。号在区间内而队列里没有这个包时，同样蓝屏 0x119 子类型 1。
//  - 抢占应答之后，被抢占的包已移出系统的硬件队列，日后换新号重提交。所以被保留的包只能按重提交的新号报。
//  - 报的号等于最后完成值时，系统通过检查后什么也不做，故障丢失。
//  - 硬件调度节点上，类型 9 不带 FENCE_INVALID 当场蓝屏 0x119 子类型 0xD；要报类型 12（HWQUEUE_PAGE_FAULTED），
//    它不查 fence 区间，按硬件队列或硬件上下文句柄找设备。
// 由此，本驱动报出的类型 9 的号只取退役表头那一项（它之前的提交都已报完成，它本身已交给系统、没报完成），并且满足
// "最后完成值 < 号 ≤ 最后提交值"；不满足时不报、只写日志。
#pragma once

#include "rk3588gpu_wddm.h"

// 肇事项的位置（RKG_PFP_IN.Where）
#define RKG_PFP_AT_RETIRE   0u   // 肇事作业的退役项在退役表上
#define RKG_PFP_AT_HELD     1u   // 肇事作业的退役项被抢占保留（组的 HeldList），等系统换新号重提交
#define RKG_PFP_AT_CLEARED  2u   // 有退役项，但已不在任何表上（保留项被放弃而作业仍在执行，或复位清过表）
#define RKG_PFP_AT_NONE     3u   // 找不到肇事作业，或肇事作业没有退役项
#define RKG_PFP_AT_HEAD     4u   // 带故障的退役项到达退役表头，现在要上报

// 判定结果（RKG_PFP_OUT.Action）
#define RKG_PFP_RECORD_RETIRE 1u // 记到退役项上：到表头时上报
#define RKG_PFP_RECORD_HELD   2u // 记到保留项上：重提交认领时随项换新号进退役表，到表头时按新号上报
#define RKG_PFP_RECORD_NEXT   3u // 组被判死之后记在组上（RKG_GROUP.PfNext），由这个上下文的下一次提交接过（它的包在系统的硬件
                                 // 队列里）；在那之前只写日志
#define RKG_PFP_REPORT_DMA    4u // 现在报 DMA_PAGE_FAULTED，FaultedFenceId = Out.Fence
#define RKG_PFP_REPORT_HWQ    5u // 现在报 HWQUEUE_PAGE_FAULTED（载荷由 hwq_calc.c 的 RkgHwqFaultPlan 定）
#define RKG_PFP_LOG_ONLY      6u // 不报，只写日志（原因见 Out.Why）

// 不报的原因（RKG_PFP_OUT.Why；其它结果为 RKG_PFP_WHY_NONE）
#define RKG_PFP_WHY_NONE        0u
#define RKG_PFP_WHY_NO_CULPRIT  1u // 找不到肇事作业：带 FENCE_INVALID 的类型 9 在软件调度下判 0x119/0xD
#define RKG_PFP_WHY_REPORTED    2u // 号不在最后完成值之后：系统已算它完成，报了等于不报（等于时）或判非法（小于时）
#define RKG_PFP_WHY_AHEAD       3u // 号在最后提交值之后：系统没见过这个号，判 0x119/1
#define RKG_PFP_WHY_HWSCH       4u // 硬件调度节点：类型 9 判 0x119/0xD，退役表上的故障项不能按类型 9 报
#define RKG_PFP_WHY_BAD_WHERE   5u // 位置取值越界（调用方的错）

typedef struct _RKG_PFP_IN {
  uint32_t HwSchNode;      // 1 = 节点是硬件调度节点（已声明硬件调度，或肇事作业属于硬件队列）
  uint32_t Where;          // RKG_PFP_AT_*
  uint32_t Fence;          // 只在 RKG_PFP_AT_HEAD 时用：表头那一项当前的号
  uint32_t LastCompleted;  // 节点 0 的最后完成值（驱动最后报给系统的完成或页错误的号）
  uint32_t LastSubmitted;  // 节点 0 的最后提交值（系统交来的最大号）
} RKG_PFP_IN;

typedef struct _RKG_PFP_OUT {
  uint32_t Action;         // RKG_PFP_*
  uint32_t Fence;          // RKG_PFP_REPORT_DMA 时报的号；其它结果为 0
  uint32_t Why;            // RKG_PFP_WHY_*
} RKG_PFP_OUT;

// 号的区间：最后完成值 < 号 ≤ 最后提交值。fence 是 32 位回绕的编号，按差值的符号比较。
static __inline uint32_t
RkgPfFenceInRange (uint32_t Fence, uint32_t LastCompleted, uint32_t LastSubmitted)
{
  return ((int32_t)(Fence - LastCompleted) > 0 && (int32_t)(LastSubmitted - Fence) >= 0) ? 1u : 0u;
}

// 记录与上报的判定。记录时（MMU 页错误归属到肇事作业之后）给出位置；上报时（故障项到达退役表头）给 RKG_PFP_AT_HEAD
// 与号、两个节点值。上报处只照 Out 做。返回 Out->Action。
static __inline uint32_t
RkgPfPlan (const RKG_PFP_IN *In, RKG_PFP_OUT *Out)
{
  Out->Action = RKG_PFP_LOG_ONLY;
  Out->Fence = 0u;
  Out->Why = RKG_PFP_WHY_NONE;
  if (In->Where > RKG_PFP_AT_HEAD) {
    Out->Why = RKG_PFP_WHY_BAD_WHERE;
    return Out->Action;
  }
  if (In->HwSchNode != 0u) {
    if (In->Where == RKG_PFP_AT_HEAD) {
      Out->Why = RKG_PFP_WHY_HWSCH;                  // 硬件调度节点上不发类型 9
    } else {
      Out->Action = RKG_PFP_REPORT_HWQ;              // 类型 12 不受号的规则约束，现在就报
    }
    return Out->Action;
  }
  switch (In->Where) {
  case RKG_PFP_AT_RETIRE:
    Out->Action = RKG_PFP_RECORD_RETIRE;
    break;
  case RKG_PFP_AT_HELD:
    Out->Action = RKG_PFP_RECORD_HELD;               // 原号已不在系统的硬件队列里，不当场报
    break;
  case RKG_PFP_AT_CLEARED:
    Out->Action = RKG_PFP_RECORD_NEXT;               // 原号同样不在系统的硬件队列里；报最后完成值会被系统忽略
    break;
  case RKG_PFP_AT_NONE:
    Out->Why = RKG_PFP_WHY_NO_CULPRIT;
    break;
  default:                                           // RKG_PFP_AT_HEAD
    if ((int32_t)(In->Fence - In->LastCompleted) <= 0) {
      Out->Why = RKG_PFP_WHY_REPORTED;
    } else if ((int32_t)(In->LastSubmitted - In->Fence) < 0) {
      Out->Why = RKG_PFP_WHY_AHEAD;
    } else {
      Out->Action = RKG_PFP_REPORT_DMA;
      Out->Fence = In->Fence;
    }
    break;
  }
  return Out->Action;
}

// 组终止时保留项留不留（group.c 的 RkgGroupTermPostLocked）：组没销毁、保留项里有带页错误的项时整表留着，等系统换新号
// 重提交时认领；其余情形照旧全部放弃。上下文销毁时系统不再给它提交，留着也没有可报的号。返回 1 = 留。
static __inline uint32_t
RkgPfHeldKeep (uint32_t Destroyed, uint32_t HeldPageFault)
{
  return (Destroyed == 0u && HeldPageFault != 0u) ? 1u : 0u;
}

// 一次提交接不接组上记给下一次提交的页错误（submit.c 的 RkgPfNextTakeLocked，重提交认领与新建退役项都调）：组上有这样
// 一条故障、这次提交的退役项还没记故障时接。退役项已先记上冷丢失时只报冷丢失，页错误留在组上给再下一次提交。返回 1 = 接。
static __inline uint32_t
RkgPfNextTake (uint32_t Pending, uint32_t EntryFaulted)
{
  return (Pending != 0u && EntryFaulted == 0u) ? 1u : 0u;
}

// 抢占切表时一项扣不扣（submit.c 的 RkgSchedPreemptCutLocked）：组找到了、能收活时扣；组被判死而没销毁、这一项带页错误时
// 也扣（它的号随抢占应答移出系统的硬件队列，故障要等重提交的新号）；其余丢弃。返回 1 = 扣。
static __inline uint32_t
RkgPfCutHold (uint32_t GroupFound, uint32_t CanAccept, uint32_t Destroyed, uint32_t PageFault)
{
  if (GroupFound == 0u) {
    return 0u;
  }
  return (CanAccept != 0u || (Destroyed == 0u && PageFault != 0u)) ? 1u : 0u;
}

// 不报原因的英文短语（日志用）
static __inline const char *
RkgPfWhyName (uint32_t Why)
{
  switch (Why) {
  case RKG_PFP_WHY_NO_CULPRIT: return "no faulting job with a retire entry";
  case RKG_PFP_WHY_REPORTED:   return "the fence is not after the last completed fence";
  case RKG_PFP_WHY_AHEAD:      return "the fence is after the last submitted fence";
  case RKG_PFP_WHY_HWSCH:      return "hardware scheduling node: DMA_PAGE_FAULTED without FENCE_INVALID is 0x119 subtype 0xD";
  case RKG_PFP_WHY_BAD_WHERE:  return "bad location value";
  default:                     return "none";
  }
}
