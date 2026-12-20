// kshim_sched.c：虚拟单调时钟、定时器、DPC 与工作项。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 时钟以 100 ns 为单位，只在测试推进（kshim_clock_advance_us）、驱动忙等（KeStallExecutionProcessor）、驱动睡眠
// （KeDelayExecutionThread）与单线程下的超时等待中前进，与真实时间无关，同一测试每次运行结果相同。
// 时钟写进 ki_user_shared_data（wdm.h 在 RELOCATABLE_USER_SHARED_DATA 下读它）：KeQueryInterruptTime、
// KeQuerySystemTime、KeQueryTickCount 三个宏直接读到虚拟时钟。
//
// 推进时按到期时刻先后（同一时刻按设置先后）逐个触发定时器：时钟先停在该定时器的到期时刻，置位定时器对象，
// 把它的 DPC 排队并立即执行排队的 DPC（DISPATCH_LEVEL），再看下一个。忙等只改时钟、不触发：忙等的线程可能持有
// 自旋锁，在它的上下文里运行 DPC 会把 DPC 取同一把锁误报为重入。
// 工作项只排队，由测试用 kshim_work_run 按任意次序逐个执行（PASSIVE_LEVEL），以复现特定的交错。
#include "kshim.h"
#include <stdio.h>
#include <string.h>

#define KSHIM_MAX_TIMERS 128
#define KSHIM_MAX_DPCS   128
#define KSHIM_MAX_WORK   256
#define KSHIM_SYSTIME_BASE 0x1DC7AB192810000ull   // 2026-01-01 00:00:00 UTC（自 1601 年起的 100 ns 数）：虚拟系统时间的起点
#define KSHIM_TICK         156250ull              // 时钟中断间隔 15.625 ms（100 ns 单位），KeQueryTimeIncrement 的返回值
#define TAG_WORKITEM       'IWoI'                 // 内存中依次为 "IoWI"
#define TAG_EXTIMER        'TxEk'                 // "kExT"：ExAllocateTimer 的对象

// wdm.h 在 RELOCATABLE_USER_SHARED_DATA 下声明的外部对象：SharedUserData 指向它。
KUSER_SHARED_DATA ki_user_shared_data;

typedef struct {
  PKTIMER Timer;
  PKDPC Dpc;
  ULONG64 Due;
  ULONG64 Period;     // 100 ns 单位；0 为一次性
  ULONG Seq;          // 设置先后，同一到期时刻按它排序
} KSHIM_TIMER;

typedef struct {
  PDEVICE_OBJECT Device;
  BOOLEAN Queued;
} KSHIM_WORKITEM;     // PIO_WORKITEM 指向它

typedef struct {
  KTIMER Timer;
  KDPC Dpc;
  PEXT_CALLBACK Callback;
  PVOID Context;
} KSHIM_EXTIMER;      // PEX_TIMER 指向它：一个 KTIMER 加一个回调 EXT_CALLBACK 的 DPC

typedef struct {
  KSHIM_WORKITEM *Item;
  PIO_WORKITEM_ROUTINE Routine;
  PIO_WORKITEM_ROUTINE_EX RoutineEx;
  PVOID Context;
} KSHIM_WORK;

static volatile ULONG64 g_now = KSHIM_CLOCK_START;
static KSHIM_TIMER g_timers[KSHIM_MAX_TIMERS];
static ULONG g_ntimers, g_timer_seq;
static PKDPC g_dpcq[KSHIM_MAX_DPCS];
static ULONG g_ndpc;
static KSHIM_WORK g_work[KSHIM_MAX_WORK];
static ULONG g_nwork;

// 写共享数据：KSYSTEM_TIME 先写 High2Time，再整体写低 8 字节（LowPart 与 High1Time），读者按原件的宏读。
static VOID SetTime(volatile KSYSTEM_TIME *T, ULONG64 V)
{
  T->High2Time = (LONG)(V >> 32);
  *(volatile ULONG64 *)T = V;
}

static VOID PublishClock(VOID)
{
  SetTime(&ki_user_shared_data.InterruptTime, g_now);
  SetTime(&ki_user_shared_data.SystemTime, KSHIM_SYSTIME_BASE + g_now);
  ki_user_shared_data.TickCountQuad = g_now / KSHIM_TICK;
}

ULONG64 kshim_clock_now(VOID) { return g_now; }

// 相对（负值）或绝对系统时间（正值）换算成虚拟中断时间的到期时刻。
static ULONG64 DueOf(LONGLONG Time)
{
  if (Time <= 0) return g_now + (ULONG64)(-Time);
  ULONG64 sys = KSHIM_SYSTIME_BASE + g_now;
  return (ULONG64)Time > sys ? g_now + ((ULONG64)Time - sys) : g_now;
}

static LONG TimerIndex(const KTIMER *Timer)
{
  for (ULONG i = 0; i < g_ntimers; i++) if (g_timers[i].Timer == Timer) return (LONG)i;
  return -1;
}

static LONG DpcIndex(const KDPC *Dpc)
{
  for (ULONG i = 0; i < g_ndpc; i++) if (g_dpcq[i] == Dpc) return (LONG)i;
  return -1;
}

// ---- 时间查询 ----
ULONG64 KeQueryInterruptTimePrecise(PULONG64 QpcTimeStamp)
{
  *QpcTimeStamp = g_now;
  return g_now;
}

LARGE_INTEGER KeQueryPerformanceCounter(PLARGE_INTEGER PerformanceFrequency)
{
  LARGE_INTEGER c;
  if (PerformanceFrequency) PerformanceFrequency->QuadPart = 10000000;   // 计数单位与中断时间相同：100 ns
  c.QuadPart = (LONGLONG)g_now;
  return c;
}

VOID KeQuerySystemTimePrecise(PLARGE_INTEGER CurrentTime) { CurrentTime->QuadPart = (LONGLONG)(KSHIM_SYSTIME_BASE + g_now); }
ULONG KeQueryTimeIncrement(VOID) { return (ULONG)KSHIM_TICK; }

// ---- DPC ----
VOID KeInitializeDpc(PRKDPC Dpc, PKDEFERRED_ROUTINE DeferredRoutine, PVOID DeferredContext)
{
  kshim_big_lock();
  if (DpcIndex(Dpc) >= 0) kshim_fail("VERIFIER", "DPC: KeInitializeDpc(%p) while it is queued", Dpc);
  kshim_big_unlock();
  RtlZeroMemory(Dpc, sizeof *Dpc);
  Dpc->Type = 19;   // DpcObject
  Dpc->DeferredRoutine = DeferredRoutine;
  Dpc->DeferredContext = DeferredContext;
}

static BOOLEAN QueueDpc(PRKDPC Dpc, PVOID A1, PVOID A2)
{
  if (DpcIndex(Dpc) >= 0) return FALSE;
  if (g_ndpc == KSHIM_MAX_DPCS) kshim_fail("SCHED", "DPC: more than %d DPCs queued", KSHIM_MAX_DPCS);
  Dpc->SystemArgument1 = A1;
  Dpc->SystemArgument2 = A2;
  g_dpcq[g_ndpc++] = Dpc;
  return TRUE;
}

BOOLEAN KeInsertQueueDpc(PRKDPC Dpc, PVOID SystemArgument1, PVOID SystemArgument2)
{
  kshim_big_lock();
  BOOLEAN r = QueueDpc(Dpc, SystemArgument1, SystemArgument2);
  kshim_big_unlock();
  return r;
}

BOOLEAN KeRemoveQueueDpc(PRKDPC Dpc)
{
  kshim_big_lock();
  LONG i = DpcIndex(Dpc);
  if (i >= 0) memmove(&g_dpcq[i], &g_dpcq[i + 1], (g_ndpc-- - (ULONG)i - 1) * sizeof g_dpcq[0]);
  kshim_big_unlock();
  return i >= 0;
}

static VOID DpcTramp(PVOID Ctx)
{
  PKDPC d = (PKDPC)Ctx;
  d->DeferredRoutine(d, d->DeferredContext, d->SystemArgument1, d->SystemArgument2);
}

ULONG kshim_dpc_run_all(VOID)
{
  ULONG n = 0;
  for (;;) {
    kshim_big_lock();
    if (!g_ndpc) { kshim_big_unlock(); return n; }
    PKDPC d = g_dpcq[0];
    memmove(&g_dpcq[0], &g_dpcq[1], --g_ndpc * sizeof g_dpcq[0]);
    kshim_big_unlock();
    char what[96];
    snprintf(what, sizeof what, "DPC %p routine %p", d, d->DeferredRoutine);
    kshim_call_at_irql(DISPATCH_LEVEL, DpcTramp, d, what);
    n++;
  }
}

VOID KeFlushQueuedDpcs(VOID)
{
  kshim_require_irql("KeFlushQueuedDpcs", PASSIVE_LEVEL);
  kshim_dpc_run_all();
}

// ---- 定时器 ----
VOID KeInitializeTimerEx(PKTIMER Timer, TIMER_TYPE Type)
{
  kshim_big_lock();
  if (TimerIndex(Timer) >= 0) kshim_fail("VERIFIER", "timer: KeInitializeTimerEx(%p) while it is armed", Timer);
  kshim_big_unlock();
  RtlZeroMemory(Timer, sizeof *Timer);
  Timer->Header.Type = Type == NotificationTimer ? 8 : 9;
  Timer->Header.Size = (UCHAR)(sizeof *Timer / sizeof(LONG));
  InitializeListHead(&Timer->Header.WaitListHead);
}

VOID KeInitializeTimer(PKTIMER Timer) { KeInitializeTimerEx(Timer, NotificationTimer); }

static BOOLEAN TimerRemove(const KTIMER *Timer)
{
  LONG i = TimerIndex(Timer);
  if (i < 0) return FALSE;
  g_timers[i] = g_timers[--g_ntimers];
  return TRUE;
}

// 设置（或重设）定时器。DueTime 负值为相对时间、正值为绝对系统时间（100 ns）；Period 为 100 ns 单位，0 为一次性。
static BOOLEAN SetTimer(PKTIMER Timer, LONGLONG DueTime, ULONG64 Period, PKDPC Dpc)
{
  kshim_big_lock();
  BOOLEAN was = TimerRemove(Timer);
  if (g_ntimers == KSHIM_MAX_TIMERS) kshim_fail("SCHED", "timer: more than %d timers armed", KSHIM_MAX_TIMERS);
  KSHIM_TIMER *t = &g_timers[g_ntimers++];
  t->Timer = Timer;
  t->Dpc = Dpc;
  t->Due = DueOf(DueTime);
  t->Period = Period;
  t->Seq = ++g_timer_seq;
  Timer->Header.SignalState = 0;
  kshim_big_unlock();
  return was;
}

BOOLEAN KeSetTimerEx(PKTIMER Timer, LARGE_INTEGER DueTime, LONG Period, PKDPC Dpc)
{
  kshim_require_irql("KeSetTimerEx", DISPATCH_LEVEL);
  if (Period < 0) kshim_fail("VERIFIER", "timer: KeSetTimerEx(%p) with negative period %ld ms", Timer, Period);
  return SetTimer(Timer, DueTime.QuadPart, (ULONG64)Period * 10000, Dpc);
}

BOOLEAN KeSetTimer(PKTIMER Timer, LARGE_INTEGER DueTime, PKDPC Dpc) { return KeSetTimerEx(Timer, DueTime, 0, Dpc); }

BOOLEAN KeCancelTimer(PKTIMER Timer)
{
  kshim_require_irql("KeCancelTimer", DISPATCH_LEVEL);
  kshim_big_lock();
  BOOLEAN was = TimerRemove(Timer);
  kshim_big_unlock();
  return was;
}

BOOLEAN KeReadStateTimer(PKTIMER Timer) { return Timer->Header.SignalState != 0; }

BOOLEAN kshim_sched_next_due(ULONG64 *Due)
{
  kshim_big_lock();
  BOOLEAN any = g_ntimers != 0;
  ULONG64 best = MAXULONG64;
  for (ULONG i = 0; i < g_ntimers; i++) if (g_timers[i].Due < best) best = g_timers[i].Due;
  kshim_big_unlock();
  *Due = best;
  return any;
}

VOID kshim_sched_advance_to(ULONG64 Target, BOOLEAN FireTimers)
{
  for (;;) {
    kshim_big_lock();
    LONG best = -1;
    for (ULONG i = 0; FireTimers && i < g_ntimers; i++) {
      const KSHIM_TIMER *t = &g_timers[i];
      if (t->Due > Target) continue;
      if (best < 0 || t->Due < g_timers[best].Due || (t->Due == g_timers[best].Due && t->Seq < g_timers[best].Seq)) best = (LONG)i;
    }
    if (best < 0) {
      if (Target > g_now) g_now = Target;
      PublishClock();
      kshim_big_unlock();
      break;
    }
    KSHIM_TIMER e = g_timers[best];
    if (e.Due > g_now) g_now = e.Due;
    PublishClock();
    if (e.Period) {
      g_timers[best].Due = e.Due + e.Period;
      g_timers[best].Seq = ++g_timer_seq;
    } else {
      g_timers[best] = g_timers[--g_ntimers];
    }
    e.Timer->Header.SignalState = 1;
    // 与内核相同，到期的定时器 DPC 以到期时的系统时间低、高 32 位作两个系统参数。
    ULONG64 sys = KSHIM_SYSTIME_BASE + g_now;
    if (e.Dpc) QueueDpc(e.Dpc, (PVOID)(ULONG_PTR)(ULONG)sys, (PVOID)(ULONG_PTR)(ULONG)(sys >> 32));
    kshim_big_unlock();
    kshim_dpc_run_all();
  }
  if (FireTimers) kshim_dpc_run_all();
}

VOID kshim_clock_advance_us(ULONG64 Us)
{
  // 触发的 DPC 在调用者的线程上运行：调用者不得持有自旋锁，也不得在 DISPATCH_LEVEL。
  kshim_require_irql("kshim_clock_advance_us", APC_LEVEL);
  kshim_sched_advance_to(g_now + Us * 10, TRUE);
}

VOID KeStallExecutionProcessor(ULONG MicroSeconds)
{
  kshim_sched_advance_to(g_now + (ULONG64)MicroSeconds * 10, FALSE);
}

VOID (*volatile kshim_delay_hook)(VOID) = NULL;

NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE WaitMode, BOOLEAN Alertable, PLARGE_INTEGER Interval)
{
  UNREFERENCED_PARAMETER(WaitMode);
  UNREFERENCED_PARAMETER(Alertable);
  kshim_require_irql("KeDelayExecutionThread", APC_LEVEL);
  kshim_sched_advance_to(DueOf(Interval->QuadPart), TRUE);
  VOID (*hook)(VOID) = kshim_delay_hook;
  if (hook) hook();
  if (kshim_live_threads()) kshim_os_yield();
  return STATUS_SUCCESS;
}

// ---- 高精度定时器 EX_TIMER（ExAllocateTimer 一族）：建在上面的定时器与 DPC 之上 ----
static KDEFERRED_ROUTINE ExTimerDpc;

static VOID ExTimerDpc(PKDPC Dpc, PVOID Ctx, PVOID A1, PVOID A2)
{
  UNREFERENCED_PARAMETER(Dpc);
  UNREFERENCED_PARAMETER(A1);
  UNREFERENCED_PARAMETER(A2);
  KSHIM_EXTIMER *t = (KSHIM_EXTIMER *)Ctx;
  if (t->Callback) t->Callback((PEX_TIMER)t, t->Context);
}

PEX_TIMER ExAllocateTimer(PEXT_CALLBACK Callback, PVOID CallbackContext, ULONG Attributes)
{
  UNREFERENCED_PARAMETER(Attributes);
  kshim_require_irql("ExAllocateTimer", DISPATCH_LEVEL);
  KSHIM_EXTIMER *t = (KSHIM_EXTIMER *)kshim_mem_alloc_tracked(sizeof *t, TAG_EXTIMER, "ExAllocateTimer");
  if (!t) return NULL;
  KeInitializeTimerEx(&t->Timer, NotificationTimer);
  KeInitializeDpc(&t->Dpc, ExTimerDpc, t);
  t->Callback = Callback;
  t->Context = CallbackContext;
  return (PEX_TIMER)t;
}

BOOLEAN ExSetTimer(PEX_TIMER Timer, LONGLONG DueTime, LONGLONG Period, PEXT_SET_PARAMETERS Parameters)
{
  UNREFERENCED_PARAMETER(Parameters);
  kshim_require_irql("ExSetTimer", DISPATCH_LEVEL);
  if (Period < 0) kshim_fail("VERIFIER", "timer: ExSetTimer(%p) with negative period %lld", Timer, Period);
  KSHIM_EXTIMER *t = (KSHIM_EXTIMER *)Timer;
  return SetTimer(&t->Timer, DueTime, (ULONG64)Period, &t->Dpc);
}

BOOLEAN ExCancelTimer(PEX_TIMER Timer, PEXT_CANCEL_PARAMETERS Parameters)
{
  UNREFERENCED_PARAMETER(Parameters);
  return KeCancelTimer(&((KSHIM_EXTIMER *)Timer)->Timer);
}

// Cancel 为 FALSE 时定时器不得在计时；排队未执行的回调随对象一并撤销。
BOOLEAN ExDeleteTimer(PEX_TIMER Timer, BOOLEAN Cancel, BOOLEAN Wait, PEXT_DELETE_PARAMETERS Parameters)
{
  UNREFERENCED_PARAMETER(Parameters);
  kshim_require_irql(Wait ? "ExDeleteTimer(Wait)" : "ExDeleteTimer", Wait ? APC_LEVEL : DISPATCH_LEVEL);
  KSHIM_EXTIMER *t = (KSHIM_EXTIMER *)Timer;
  kshim_big_lock();
  BOOLEAN armed = TimerIndex(&t->Timer) >= 0;
  kshim_big_unlock();
  if (armed && !Cancel) kshim_fail("VERIFIER", "timer: ExDeleteTimer(%p) with Cancel FALSE while the timer is set", Timer);
  BOOLEAN was = KeCancelTimer(&t->Timer);
  KeRemoveQueueDpc(&t->Dpc);
  kshim_mem_free_tracked(t, "ExDeleteTimer");
  return was;
}

// ---- 工作项 ----
PIO_WORKITEM IoAllocateWorkItem(PDEVICE_OBJECT DeviceObject)
{
  kshim_require_irql("IoAllocateWorkItem", DISPATCH_LEVEL);
  KSHIM_WORKITEM *w = (KSHIM_WORKITEM *)kshim_mem_alloc_tracked(sizeof *w, TAG_WORKITEM, "IoAllocateWorkItem");
  if (w) w->Device = DeviceObject;
  return (PIO_WORKITEM)w;
}

VOID IoFreeWorkItem(PIO_WORKITEM IoWorkItem)
{
  kshim_require_irql("IoFreeWorkItem", DISPATCH_LEVEL);
  if (((KSHIM_WORKITEM *)IoWorkItem)->Queued) kshim_fail("VERIFIER", "work item: IoFreeWorkItem(%p) while it is queued and not yet run", IoWorkItem);
  kshim_mem_free_tracked(IoWorkItem, "IoFreeWorkItem");
}

// 调用者自己分配的工作项：内存是调用者按 IoSizeofWorkItem 分配的池块（计入调用者的泄漏核对），结构与 IoAllocateWorkItem
// 的相同。IoUninitializeWorkItem 之前工作项不得仍在队列里；释放池块时仍在队列里由 kshim_sched_on_free 报出。
ULONG IoSizeofWorkItem(VOID) { return (ULONG)sizeof(KSHIM_WORKITEM); }

VOID IoInitializeWorkItem(PVOID IoObject, PIO_WORKITEM IoWorkItem)
{
  kshim_require_irql("IoInitializeWorkItem", DISPATCH_LEVEL);
  KSHIM_WORKITEM *w = (KSHIM_WORKITEM *)IoWorkItem;
  w->Device = (PDEVICE_OBJECT)IoObject;
  w->Queued = FALSE;
}

VOID IoUninitializeWorkItem(PIO_WORKITEM IoWorkItem)
{
  kshim_require_irql("IoUninitializeWorkItem", DISPATCH_LEVEL);
  if (((KSHIM_WORKITEM *)IoWorkItem)->Queued) {
    kshim_fail("VERIFIER", "work item: IoUninitializeWorkItem(%p) while it is queued and not yet run", IoWorkItem);
  }
}

static VOID QueueWork(PIO_WORKITEM IoWorkItem, PIO_WORKITEM_ROUTINE Routine, PIO_WORKITEM_ROUTINE_EX RoutineEx, PVOID Context, const char *Api)
{
  kshim_require_irql(Api, DISPATCH_LEVEL);
  KSHIM_WORKITEM *w = (KSHIM_WORKITEM *)IoWorkItem;
  kshim_big_lock();
  if (w->Queued) kshim_fail("VERIFIER", "work item: %s(%p) while it is already queued; the second routine would be lost", Api, IoWorkItem);
  if (g_nwork == KSHIM_MAX_WORK) kshim_fail("SCHED", "work item: more than %d work items queued", KSHIM_MAX_WORK);
  w->Queued = TRUE;
  g_work[g_nwork].Item = w;
  g_work[g_nwork].Routine = Routine;
  g_work[g_nwork].RoutineEx = RoutineEx;
  g_work[g_nwork].Context = Context;
  g_nwork++;
  kshim_big_unlock();
}

VOID IoQueueWorkItem(PIO_WORKITEM IoWorkItem, PIO_WORKITEM_ROUTINE WorkerRoutine, WORK_QUEUE_TYPE QueueType, PVOID Context)
{
  UNREFERENCED_PARAMETER(QueueType);
  QueueWork(IoWorkItem, WorkerRoutine, NULL, Context, "IoQueueWorkItem");
}

VOID IoQueueWorkItemEx(PIO_WORKITEM IoWorkItem, PIO_WORKITEM_ROUTINE_EX WorkerRoutine, WORK_QUEUE_TYPE QueueType, PVOID Context)
{
  UNREFERENCED_PARAMETER(QueueType);
  QueueWork(IoWorkItem, NULL, WorkerRoutine, Context, "IoQueueWorkItemEx");
}

static VOID WorkTramp(PVOID Ctx)
{
  const KSHIM_WORK *e = (const KSHIM_WORK *)Ctx;
  if (e->Routine) e->Routine(e->Item->Device, e->Context);
  else e->RoutineEx(e->Item->Device, e->Context, (PIO_WORKITEM)e->Item);
}

ULONG kshim_work_pending(VOID) { return g_nwork; }

BOOLEAN kshim_work_run(ULONG Index)
{
  kshim_big_lock();
  if (Index >= g_nwork) { kshim_big_unlock(); return FALSE; }
  KSHIM_WORK e = g_work[Index];
  memmove(&g_work[Index], &g_work[Index + 1], (g_nwork - Index - 1) * sizeof g_work[0]);
  g_nwork--;
  e.Item->Queued = FALSE;   // 与内核相同：例程开始前出队，例程里可以再次排队同一个工作项或释放它
  kshim_big_unlock();
  char what[96];
  snprintf(what, sizeof what, "work item %p routine %p", e.Item, e.Routine ? (PVOID)e.Routine : (PVOID)e.RoutineEx);
  kshim_call_at_irql(PASSIVE_LEVEL, WorkTramp, &e, what);
  return TRUE;
}

ULONG kshim_work_run_all(VOID)
{
  ULONG n = 0;
  while (kshim_work_run(0)) n++;
  return n;
}

// ---- 用例 ----
VOID kshim_sched_on_free(const VOID *Va, SIZE_T Size, const char *Api)
{
  const UCHAR *lo = (const UCHAR *)Va, *hi = lo + Size;
#define IN_BLOCK(p) ((const UCHAR *)(p) >= lo && (const UCHAR *)(p) < hi)
  kshim_big_lock();
  for (ULONG i = 0; i < g_ntimers; i++) {
    if (IN_BLOCK(g_timers[i].Timer) || IN_BLOCK(g_timers[i].Dpc)) {
      kshim_fail("VERIFIER", "freeing pool: %s frees %p (%Iu bytes) containing KTIMER %p / KDPC %p still armed for %llu us later (KeCancelTimer missing)",
        Api, Va, Size, g_timers[i].Timer, g_timers[i].Dpc, (g_timers[i].Due - g_now) / 10);
    }
  }
  for (ULONG i = 0; i < g_ndpc; i++) {
    if (IN_BLOCK(g_dpcq[i])) kshim_fail("VERIFIER", "freeing pool: %s frees %p (%Iu bytes) containing KDPC %p still queued", Api, Va, Size, g_dpcq[i]);
  }
  for (ULONG i = 0; i < g_nwork; i++) {
    if (IN_BLOCK(g_work[i].Item)) kshim_fail("VERIFIER", "freeing pool: %s frees work item %p still queued", Api, g_work[i].Item);
  }
#undef IN_BLOCK
  kshim_big_unlock();
}

VOID kshim_sched_reset(VOID)
{
  kshim_big_lock();
  g_ntimers = g_ndpc = g_nwork = 0;
  g_timer_seq = 0;
  g_now = KSHIM_CLOCK_START;
  PublishClock();
  kshim_big_unlock();
}

VOID kshim_sched_case_end(VOID)
{
  kshim_big_lock();
  if (g_ntimers) {
    kshim_fail("SCHED", "case end: %lu timer(s) still armed, first KTIMER %p due in %llu us (KeCancelTimer missing)", g_ntimers,
      g_timers[0].Timer, (g_timers[0].Due - g_now) / 10);
  }
  if (g_ndpc) kshim_fail("SCHED", "case end: %lu DPC(s) queued but never run, first %p (kshim_dpc_run_all)", g_ndpc, g_dpcq[0]);
  if (g_nwork) {
    kshim_fail("SCHED", "case end: %lu work item(s) queued but never run, first %p routine %p (kshim_work_run)", g_nwork, g_work[0].Item,
      g_work[0].Routine ? (PVOID)g_work[0].Routine : (PVOID)g_work[0].RoutineEx);
  }
  kshim_big_unlock();
  kshim_delay_hook = NULL;   // 钩子只在设置它的用例里有效
}
