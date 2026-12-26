// sched_int.h：submit.c、group.c、hwq_exec.c、jtdiag.c 共用的作业外壳、环取址与几个小助手；对外原型仍在 render.h / hwq.h。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-RING-PUSH、KMD-HWS-SUB
//
// 调度器内部件，只进内核与 kshim，不进主机单测（主机单测只编纯函数）。这里的每一样以前在 submit.c / group.c / jtdiag.c
// 各抄一份（RKG_JOB_X、RkgRbIn / RkgRbOut），或是 submit.c 的 static（作业链表的成对操作、RkgHwqRaise64）；
// 收在一处之后，定义改动时各文件一起编不过，不会悄悄走样。
#pragma once

#include "render.h"

// 作业的私有外壳：render.h 的 RKG_JOB 在最前面
// 硬件队列提交的作业（HwProgressCpuVa 非空）不进退役表，完成或作废时按队列顺序推进度栅栏。
// hRtHwQueue：页错误上报要系统给的运行时队列句柄（HwQueuePageFaulted.FaultedHwQueue）。
typedef struct _RKG_JOB_X {
  RKG_JOB   J;
  NTSTATUS  Error;          // SchedLock：CS_FAULT 给覆盖 extract 的作业标的错（panthor dma_fence_set_error(-EINVAL)）
  PVOID     HwProgressCpuVa;   // 进度栅栏的内核 CPU 映射（SubmitCommandToHwQueue 入参；NULL = 普通上下文提交）
  ULONG64   HwProgressValue;   // 这条提交完成时要达到的进度值（HwQueueProgressFenceId）
  HANDLE    hRtHwQueue;        // 硬件队列的运行时句柄（建队列时的 hHwQueue 入参；只用于页错误上报与日志）
  ULONG     HwqRingHeld;       // 1 = 这一笔因环空间不足留在待发链上，排队行已写过（每个作业只写一次）
  ULONG     HwqHeldCounted;    // 1 = 收下时给 J->Queue->HwqHeld 加过一，释放时减回
  ULONG     HwqRetired;        // 1 = 经回收路径（RkgJobRetire）释放：进度栅栏已写
  // ---- 系统上下文队列的提交（没有任务组，提交由 CPU 执行分页命令表） ----
  ULONG     SysQueue;          // 1 = 这条作业属于系统上下文队列：调度线程执行分页表，而不进待发链写环
  ULONG     SysPaging;         // 1 = SysPrivCopy 是分页命令表（系统上下文的队列）：释放时结束它锁住的页表页
  PVOID     SysPrivCopy;       // 私有命令表的非分页副本（只有 DISPATCH 提交才拷；执行完随作业释放）
  ULONG     SysPrivBytes;      // 副本长度
  ULONG     SysDmaBytes;       // DmaBufferSize（记录条数 = 它 / 8，与分页包同一条规则）
  ULONG64   SysStagedT0;       // 暂存时刻（GpuNowUs()）。复位窗口的丢弃判定按它与 Eng->Tdr.T0 比先后
} RKG_JOB_X;

FORCEINLINE volatile CSF_RINGBUF_OUTPUT *
RkgRbOut (RKG_QUEUE *Q)
{
  return (volatile CSF_RINGBUF_OUTPUT *)(Q->Iface->Cpu + CSF_RINGBUF_OUTPUT_OFFSET);
}

FORCEINLINE volatile CSF_RINGBUF_INPUT *
RkgRbIn (RKG_QUEUE *Q)
{
  return (volatile CSF_RINGBUF_INPUT *)Q->Iface->Cpu;
}

// ---- 作业归属与链表操作成对 ----
// 挂上一条链表的同时记下归属；摘下时清归属，并把 Link 收回自环（再摘一次是无害的空操作，但回收本身只认"已经离开链表"）。
// 归属的判定见 hwq.h / hwq_calc.c 的 RkgHwqReclaimPlan。
FORCEINLINE VOID
RkgJobLinkTail (LIST_ENTRY *Head, RKG_JOB *J, UCHAR Owner)
{
  InsertTailList(Head, &J->Link);
  J->Owner = Owner;
}

// 从链表头取一个作业，归属交给调用方。队列链表（SchedLock）与待发表（SubLock）都用这一处，调用方按锁的归属调用。
FORCEINLINE RKG_JOB *
RkgJobTakeHead (LIST_ENTRY *Head, UCHAR NextOwner)
{
  RKG_JOB *J = CONTAINING_RECORD(RemoveHeadList(Head), RKG_JOB, Link);

  InitializeListHead(&J->Link);
  J->Owner = NextOwner;
  return J;
}

// 把记账值抬到 Value（只增不减）。字段只由提交与执行路径写，读者只需单调值。
FORCEINLINE VOID
RkgHwqRaise64 (volatile LONG64 *Field, ULONG64 Value)
{
  LONG64 Cur;

  for (;;) {
    Cur = InterlockedCompareExchange64(Field, 0, 0);
    if ((ULONG64)Cur >= Value) {
      return;
    }
    if (InterlockedCompareExchange64(Field, (LONG64)Value, Cur) == Cur) {
      return;
    }
  }
}

// ---- 定义在 submit.c、hwq_exec.c 调的作业释放与回收 ----
// submit.c：放退役表项与组引用后释放作业（hwq_exec.c 的提交失败与作废路径调）。≤ DISPATCH。
VOID RkgJobFree(PRKG_ENGINE Eng, RKG_JOB *J);
// submit.c：带 Error 信号 Done、释放；返回 FALSE = 拒绝（作业还在待发表上或已经回收过）。SchedLock。
// hwq_exec.c 的排空与拆队列作废调。
BOOLEAN RkgJobRetire(PRKG_ENGINE Eng, RKG_JOB *J, NTSTATUS Error);
// submit.c：作业挂进待发链时取刷新号（规则见定义处）。PASSIVE、持 SchedLock；hwq_exec.c 的排空调。
ULONG RkgFlushIdSampleLocked(PRKG_ENGINE Eng, ULONG Mode, ULONG UserId);

// ---- 定义在 hwq_exec.c、submit.c 的调度线程调 ----
// hwq_exec.c：无组队列（系统 / GDI）上还有没执行的提交（Staged > 0）。submit.c 的 RkgSchedThreadMain 判"这一轮不执行"时调。
BOOLEAN RkgHwqSysStaged(PGPU_DEVICE Dev);
// hwq_exec.c：无组队列的提交被保留、不执行时写一行原因（每种原因只写第一次）。submit.c 的 RkgSchedThreadMain 调。
VOID RkgHwqSysSkipLog(PRKG_ENGINE Eng, uint32_t Why);
