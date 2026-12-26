// kshim_sync.c：每线程 IRQL 与持锁栈、锁序检查、各类锁与事件、等待、临界区、工作线程，以及用例的开始与结束。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 锁按对象地址识别。第一次获取（或初始化）时登记一条锁记录；持有 A 时获取 B，在锁序图中记一条 A -> B 的边。
// 获取 B 时若图中已有从 B 到当前持有的某把锁 A 的路径，就是 AB-BA 反转（两条线程各走一边即死锁），即使这一次并未真的
// 死锁也报违例。尝试获取（Wait 为 FALSE、超时为 0）不会阻塞，不检查锁序，但获取成功后照常入栈。
// 锁所在的池块释放、锁被重新初始化、用例开始时，对应的记录与边清除，免得地址复用后把新锁当成旧锁。
//
// 真实的互斥由锁记录实现：取不到时让出 CPU 重试。只有一条线程（没有存活的工作线程）时没有谁能放锁，直接报死锁；
// 有工作线程时按真实时间最多等 10 秒。等待事件、定时器时同理：单线程下按虚拟时钟推进到下一个定时器到期再看，
// 既不会到期也没有超时的等待报死锁。
#include "kshim.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __SANITIZE_ADDRESS__
#include <sanitizer/common_interface_defs.h>
#endif

#define KSHIM_MAX_THREADS 64
#define KSHIM_MAX_HELD    16
#define KSHIM_MAX_LOCKS   256
#define KSHIM_WAIT_MS     10000   // 有工作线程时，取锁或等待的真实时间上限
#define KSHIM_MAX_WAIT    64      // KeWaitForMultipleObjects 的对象数上限（MAXIMUM_WAIT_OBJECTS）

// 锁的种类；字符串用于违例信息。
enum { LK_SPIN = 1, LK_FAST, LK_GUARDED, LK_MUTEX, LK_ERES };
static const char *const kKind[] = { "lock", "KSPIN_LOCK", "FAST_MUTEX", "KGUARDED_MUTEX", "KMUTEX", "ERESOURCE" };

typedef struct {
  const VOID *Lock;
  UCHAR Kind;
  BOOLEAN Shared;     // ERESOURCE 以共享方式持有
} KSHIM_HELD;

struct _KSHIM_THREAD {
  ULONG Index;        // 违例信息中的线程号，1 起
  KIRQL Irql;
  LONG Crit;          // KeEnterCriticalRegion 层数；持有 KMUTEX 也计入（获取 KMUTEX 同样禁用普通内核 APC）
  LONG Guarded;       // 持有 KGUARDED_MUTEX 的层数
  ULONG Held;
  KSHIM_HELD Stack[KSHIM_MAX_HELD];
  HANDLE Pid;
};

typedef struct {
  const VOID *Addr;   // NULL 为空位
  UCHAR Kind;
  BOOLEAN Live;       // ERESOURCE：已 ExInitializeResourceLite、尚未 ExDeleteResourceLite
  KSHIM_THREAD *Owner;  // 独占持有者
  LONG Depth;         // 独占的递归层数
  LONG Shared;        // ERESOURCE 的共享持有数（各线程合计）
  char Name[40];
} KSHIM_LOCK;

static KSHIM_THREAD g_threads[KSHIM_MAX_THREADS];
static volatile LONG g_nthreads;
static volatile LONG g_live;          // 已启动、尚未汇合的工作线程
static __declspec(thread) KSHIM_THREAD *t_self;
static PVOID volatile g_big_owner;
static LONG g_big_depth;
static KSHIM_LOCK g_locks[KSHIM_MAX_LOCKS];
static ULONG g_nlocks;                // g_locks 中用过的最高位置 + 1
static ULONG64 g_edge[KSHIM_MAX_LOCKS][KSHIM_MAX_LOCKS / 64];
static char g_case[64] = "(no case)";

// ---- 线程、全局锁与违例 ----
KSHIM_THREAD *kshim_self(VOID)
{
  if (!t_self) {
    LONG i = InterlockedIncrement(&g_nthreads) - 1;
    if (i >= KSHIM_MAX_THREADS) kshim_fail("VERIFIER", "too many threads: kshim keeps %d thread records", KSHIM_MAX_THREADS);
    t_self = &g_threads[i];
    t_self->Index = (ULONG)i + 1;
    t_self->Pid = (HANDLE)4;
  }
  return t_self;
}

ULONG kshim_thread_index(const KSHIM_THREAD *T) { return T ? T->Index : 0; }
ULONG kshim_live_threads(VOID) { return (ULONG)g_live; }
const char *kshim_case_name(VOID) { return g_case; }
PKTHREAD kshim_current_thread(VOID) { return (PKTHREAD)kshim_self(); }

// 全局锁的持有者用 TLS 变量的地址标识：每条线程一个，不依赖线程记录（登记线程记录之前也能用）。
VOID kshim_big_lock(VOID)
{
  PVOID me = (PVOID)&t_self;
  if (g_big_owner == me) { g_big_depth++; return; }
  while (InterlockedCompareExchangePointer((PVOID volatile *)&g_big_owner, me, NULL) != NULL) kshim_os_yield();
  g_big_depth = 1;
}

VOID kshim_big_unlock(VOID)
{
  if (--g_big_depth == 0) InterlockedExchangePointer((PVOID volatile *)&g_big_owner, NULL);
}

DECLSPEC_NORETURN VOID kshim_fail(const char *Category, const char *Fmt, ...)
{
  char msg[1024];
  va_list ap;
  va_start(ap, Fmt);
  vsnprintf(msg, sizeof msg, Fmt, ap);
  va_end(ap);
  KSHIM_THREAD *t = t_self;
  printf("KSHIM-%s: %s [case '%s', thread %lu, IRQL %u]\n", Category, msg, g_case, t ? t->Index : 0ul, t ? t->Irql : 0u);
  fflush(stdout);
#ifdef __SANITIZE_ADDRESS__
  __sanitizer_print_stack_trace();
#endif
  fflush(stderr);
  _exit(KSHIM_EXIT_VIOLATION);
}

static const char *IrqlName(KIRQL Irql)
{
  return Irql == PASSIVE_LEVEL ? "PASSIVE_LEVEL" : Irql == APC_LEVEL ? "APC_LEVEL" : Irql == DISPATCH_LEVEL ? "DISPATCH_LEVEL" : "DIRQL";
}

VOID kshim_require_irql(const char *Api, KIRQL Max)
{
  KSHIM_THREAD *t = kshim_self();
  if (t->Irql > Max) {
    kshim_fail("VERIFIER", "IRQL: %s called at IRQL %u (%s); allowed at most %u (%s)", Api, t->Irql, IrqlName(t->Irql), Max, IrqlName(Max));
  }
}

// ---- 锁记录与锁序图（调用方持有全局锁） ----
static LONG LockFind(const VOID *Addr)
{
  for (ULONG i = 0; i < g_nlocks; i++) if (g_locks[i].Addr == Addr) return (LONG)i;
  return -1;
}

static const char *LockDesc(LONG Li)
{
  static char buf[4][96];
  static ULONG next;
  char *b = buf[next++ % 4];
  const KSHIM_LOCK *l = &g_locks[Li];
  if (l->Name[0]) snprintf(b, sizeof buf[0], "%s '%s' (%p)", kKind[l->Kind], l->Name, l->Addr);
  else snprintf(b, sizeof buf[0], "%s %p", kKind[l->Kind], l->Addr);
  return b;
}

static VOID LockDrop(LONG Li)
{
  for (ULONG i = 0; i < KSHIM_MAX_LOCKS; i++) g_edge[i][Li / 64] &= ~(1ull << (Li % 64));
  RtlZeroMemory(g_edge[Li], sizeof g_edge[Li]);
  RtlZeroMemory(&g_locks[Li], sizeof g_locks[Li]);
}

static LONG LockGet(const VOID *Addr, UCHAR Kind, const char *Api)
{
  LONG li = LockFind(Addr);
  if (li >= 0) {
    if (g_locks[li].Kind == 0) g_locks[li].Kind = Kind;   // 先 kshim_lock_name、后使用的锁：种类按第一次使用定下
    if (g_locks[li].Kind != Kind) {
      kshim_fail("VERIFIER", "lock type: %s uses %p as %s, but it was first used as %s", Api, Addr, kKind[Kind], kKind[g_locks[li].Kind]);
    }
    return li;
  }
  for (ULONG i = 0; i < KSHIM_MAX_LOCKS; i++) {
    if (!g_locks[i].Addr) {
      g_locks[i].Addr = Addr;
      g_locks[i].Kind = Kind;
      if (i >= g_nlocks) g_nlocks = i + 1;
      return (LONG)i;
    }
  }
  kshim_fail("VERIFIER", "too many lock objects: %s on %p; kshim tracks %d locks per case", Api, Addr, KSHIM_MAX_LOCKS);
}

static LONG LockOwnerIndex(const KSHIM_LOCK *L) { return L->Owner ? (LONG)L->Owner->Index : 0; }

// 重新初始化即一把新锁：持有中的锁不得重新初始化；未持有的清除旧的边与状态，名字保留。
static VOID LockReinit(const VOID *Addr, UCHAR Kind, const char *Api)
{
  kshim_big_lock();
  LONG li = LockFind(Addr);
  if (li >= 0 && g_locks[li].Kind == Kind) {
    if (g_locks[li].Owner || g_locks[li].Shared) {
      kshim_fail("VERIFIER", "re-initialize: %s on %s held by thread %ld", Api, LockDesc(li), LockOwnerIndex(&g_locks[li]));
    }
    char name[sizeof g_locks[li].Name];
    memcpy(name, g_locks[li].Name, sizeof name);
    LockDrop(li);
    g_locks[li].Addr = Addr;
    g_locks[li].Kind = Kind;
    memcpy(g_locks[li].Name, name, sizeof name);
  }
  kshim_big_unlock();
}

// 锁序图中 From 能否经若干条边到达 To。
static BOOLEAN Reach(LONG From, LONG To)
{
  ULONG64 seen[KSHIM_MAX_LOCKS / 64] = { 0 };
  LONG stack[KSHIM_MAX_LOCKS];
  ULONG sp = 0;
  stack[sp++] = From;
  seen[From / 64] |= 1ull << (From % 64);
  while (sp) {
    LONG n = stack[--sp];
    if (n == To) return TRUE;
    for (ULONG w = 0; w < KSHIM_MAX_LOCKS / 64; w++) {
      ULONG64 bits = g_edge[n][w] & ~seen[w];
      seen[w] |= bits;
      while (bits) {
        ULONG b;
        BitScanForward64(&b, bits);
        bits &= bits - 1;
        stack[sp++] = (LONG)(w * 64 + b);
      }
    }
  }
  return FALSE;
}

static VOID OrderCheck(KSHIM_THREAD *T, LONG Li, const char *Api)
{
  for (ULONG i = 0; i < T->Held; i++) {
    LONG hi = LockFind(T->Stack[i].Lock);
    if (hi < 0 || hi == Li) continue;
    if (Reach(Li, hi)) {
      kshim_fail("VERIFIER", "lock order: %s: thread %lu acquires %s while holding %s, but %s was acquired before %s earlier; "
        "AB-BA order can deadlock", Api, T->Index, LockDesc(Li), LockDesc(hi), LockDesc(Li), LockDesc(hi));
    }
  }
  for (ULONG i = 0; i < T->Held; i++) {
    LONG hi = LockFind(T->Stack[i].Lock);
    if (hi >= 0 && hi != Li) g_edge[hi][Li / 64] |= 1ull << (Li % 64);
  }
}

static ULONG HeldCount(const KSHIM_THREAD *T, const VOID *Lock)
{
  ULONG n = 0;
  for (ULONG i = 0; i < T->Held; i++) if (T->Stack[i].Lock == Lock) n++;
  return n;
}

static BOOLEAN Available(const KSHIM_LOCK *L, const KSHIM_THREAD *T, BOOLEAN Shared)
{
  if (L->Owner && L->Owner != T) return FALSE;
  return Shared || L->Owner == T || L->Shared == 0;
}

static VOID SetIrql(KSHIM_THREAD *T, KIRQL New)
{
  T->Irql = New;
  kshim_mem_set_paged_poison(New >= DISPATCH_LEVEL && g_live == 0);
  if (New < DISPATCH_LEVEL) {
    for (ULONG i = 0; i < T->Held; i++) {
      if (T->Stack[i].Kind == LK_SPIN) {
        kshim_big_lock();
        LONG li = LockFind(T->Stack[i].Lock);
        kshim_fail("VERIFIER", "IRQL: thread %lu lowered IRQL to %u (%s) while still holding %s", T->Index, New, IrqlName(New),
          li >= 0 ? LockDesc(li) : "a spin lock");
      }
    }
  }
}

// 获取。Try 为 TRUE 时取不到即返回 FALSE。
static BOOLEAN LockAcquire(const VOID *Lock, UCHAR Kind, BOOLEAN Shared, BOOLEAN Try, const char *Api)
{
  KSHIM_THREAD *t = kshim_self();
  unsigned long long start = 0;
  kshim_big_lock();
  LONG li = LockGet(Lock, Kind, Api);
  KSHIM_LOCK *l = &g_locks[li];
  if (HeldCount(t, Lock)) {
    if (Kind != LK_MUTEX && Kind != LK_ERES) {
      kshim_fail("VERIFIER", "recursive acquire: %s: thread %lu acquires %s again while holding it; this lock is not recursive",
        Api, t->Index, LockDesc(li));
    }
    if (Kind == LK_ERES && !Shared && l->Owner != t) {
      kshim_fail("VERIFIER", "ERESOURCE upgrade: %s: thread %lu acquires %s exclusive while holding it shared; this deadlocks",
        Api, t->Index, LockDesc(li));
    }
  } else {
    if (!Try) OrderCheck(t, li, Api);
    while (!Available(l, t, Shared)) {
      if (Try) { kshim_big_unlock(); return FALSE; }
      if (g_live == 0) {
        kshim_fail("VERIFIER", "deadlock: %s: thread %lu waits for %s held by thread %ld (%ld shared); no other thread is running",
          Api, t->Index, LockDesc(li), LockOwnerIndex(l), l->Shared);
      }
      if (!start) start = kshim_os_ms();
      else if (kshim_os_ms() - start > KSHIM_WAIT_MS) {
        kshim_fail("VERIFIER", "deadlock: %s: thread %lu waited %d ms for %s held by thread %ld", Api, t->Index, KSHIM_WAIT_MS,
          LockDesc(li), LockOwnerIndex(l));
      }
      kshim_big_unlock();
      kshim_os_yield();
      kshim_big_lock();
      li = LockGet(Lock, Kind, Api);
      l = &g_locks[li];
    }
  }
  if (t->Held >= KSHIM_MAX_HELD) kshim_fail("VERIFIER", "too many locks held: %s: thread %lu holds %d locks", Api, t->Index, KSHIM_MAX_HELD);
  BOOLEAN asShared = Shared && l->Owner != t;
  if (asShared) l->Shared++;
  else { l->Owner = t; l->Depth++; }
  t->Stack[t->Held].Lock = Lock;
  t->Stack[t->Held].Kind = Kind;
  t->Stack[t->Held].Shared = asShared;
  t->Held++;
  kshim_big_unlock();
  return TRUE;
}

// 释放 Owner 线程持有的一层（最近获取的那一层）。返回该锁剩余的独占层数。
static LONG LockRelease(KSHIM_THREAD *Owner, const VOID *Lock, UCHAR Kind, const char *Api)
{
  kshim_big_lock();
  LONG li = LockFind(Lock);
  LONG j = (LONG)Owner->Held - 1;
  while (j >= 0 && Owner->Stack[j].Lock != Lock) j--;
  if (j < 0) {
    if (li >= 0) {
      kshim_fail("VERIFIER", "release by non-owner: %s: thread %lu releases %s it does not hold (exclusive owner thread %ld, %ld shared)",
        Api, Owner->Index, LockDesc(li), LockOwnerIndex(&g_locks[li]), g_locks[li].Shared);
    }
    kshim_fail("VERIFIER", "release by non-owner: %s: thread %lu releases %s %p that no thread holds", Api, Owner->Index, kKind[Kind], Lock);
  }
  KSHIM_LOCK *l = &g_locks[li];
  if (Owner->Stack[j].Kind != Kind) {
    kshim_fail("VERIFIER", "lock type: %s releases %s as %s", Api, LockDesc(li), kKind[Kind]);
  }
  if (Owner->Stack[j].Shared) l->Shared--;
  else if (--l->Depth == 0) l->Owner = NULL;
  LONG depth = l->Depth;
  for (ULONG k = (ULONG)j; k + 1 < Owner->Held; k++) Owner->Stack[k] = Owner->Stack[k + 1];
  Owner->Held--;
  kshim_big_unlock();
  return depth;
}

VOID kshim_lock_name(const VOID *Lock, const char *Name)
{
  kshim_big_lock();
  LONG li = LockFind(Lock);
  if (li < 0) {
    // 还没用过的锁：先占一条记录，种类在第一次使用时定下。
    for (ULONG i = 0; i < KSHIM_MAX_LOCKS && li < 0; i++) {
      if (!g_locks[i].Addr) { li = (LONG)i; g_locks[i].Addr = Lock; if (i >= g_nlocks) g_nlocks = i + 1; }
    }
  }
  if (li >= 0) snprintf(g_locks[li].Name, sizeof g_locks[li].Name, "%s", Name);
  kshim_big_unlock();
}

BOOLEAN kshim_lock_order_known(const VOID *First, const VOID *Then)
{
  kshim_big_lock();
  LONG a = LockFind(First), b = LockFind(Then);
  BOOLEAN r = a >= 0 && b >= 0 && a != b && Reach(a, b);
  kshim_big_unlock();
  return r;
}

BOOLEAN kshim_lock_held_by_current(const VOID *Lock)
{
  KSHIM_THREAD *t = kshim_self();
  kshim_big_lock();
  BOOLEAN r = (Lock != NULL && HeldCount(t, Lock) != 0) ? TRUE : FALSE;
  kshim_big_unlock();
  return r;
}

// ---- IRQL ----
KIRQL KeGetCurrentIrql(VOID) { return kshim_self()->Irql; }

KIRQL KfRaiseIrql(KIRQL NewIrql)
{
  KSHIM_THREAD *t = kshim_self();
  KIRQL old = t->Irql;
  if (NewIrql < old) kshim_fail("VERIFIER", "IRQL: KeRaiseIrql to %u below the current IRQL %u", NewIrql, old);
  SetIrql(t, NewIrql);
  return old;
}

VOID KeLowerIrql(KIRQL NewIrql)
{
  KSHIM_THREAD *t = kshim_self();
  if (NewIrql > t->Irql) kshim_fail("VERIFIER", "IRQL: KeLowerIrql to %u above the current IRQL %u", NewIrql, t->Irql);
  SetIrql(t, NewIrql);
}


VOID kshim_call_at_irql(KIRQL Irql, VOID (*Fn)(PVOID), PVOID Ctx, const char *What)
{
  KSHIM_THREAD *t = kshim_self();
  KIRQL old = t->Irql;
  ULONG held = t->Held;
  LONG crit = t->Crit;
  if (Irql < old) kshim_fail("VERIFIER", "IRQL: %s must run at IRQL %u, but the caller is at IRQL %u", What, Irql, old);
  SetIrql(t, Irql);
  Fn(Ctx);
  if (t->Irql != Irql || t->Held != held || t->Crit != crit) {
    kshim_fail("VERIFIER", "routine return: %s returned at IRQL %u holding %lu lock(s), critical region %ld; expected IRQL %u, %lu lock(s), %ld",
      What, t->Irql, t->Held, t->Crit, Irql, held, crit);
  }
  SetIrql(t, old);
}

VOID kshim_run_at_irql(KIRQL Irql, VOID (*Fn)(PVOID), PVOID Ctx) { kshim_call_at_irql(Irql, Fn, Ctx, "kshim_run_at_irql routine"); }

// ---- 自旋锁 ----
VOID KeInitializeSpinLock(PKSPIN_LOCK SpinLock)
{
  LockReinit(SpinLock, LK_SPIN, "KeInitializeSpinLock");
  *SpinLock = 0;
}

KIRQL KeAcquireSpinLockRaiseToDpc(PKSPIN_LOCK SpinLock)
{
  kshim_require_irql("KeAcquireSpinLock", DISPATCH_LEVEL);
  KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
  LockAcquire(SpinLock, LK_SPIN, FALSE, FALSE, "KeAcquireSpinLock");
  *SpinLock = (KSPIN_LOCK)kshim_self();
  return old;
}

VOID KeReleaseSpinLock(PKSPIN_LOCK SpinLock, KIRQL NewIrql)
{
  KSHIM_THREAD *t = kshim_self();
  if (t->Irql != DISPATCH_LEVEL) kshim_fail("VERIFIER", "IRQL: KeReleaseSpinLock called at IRQL %u; the lock holder runs at DISPATCH_LEVEL", t->Irql);
  if (NewIrql > DISPATCH_LEVEL) kshim_fail("VERIFIER", "IRQL: KeReleaseSpinLock restores IRQL %u above DISPATCH_LEVEL", NewIrql);
  LockRelease(t, SpinLock, LK_SPIN, "KeReleaseSpinLock");
  *SpinLock = 0;
  SetIrql(t, NewIrql);
}

VOID KeAcquireSpinLockAtDpcLevel(PKSPIN_LOCK SpinLock)
{
  KSHIM_THREAD *t = kshim_self();
  if (t->Irql < DISPATCH_LEVEL) {
    kshim_fail("VERIFIER", "IRQL: KeAcquireSpinLockAtDpcLevel called at IRQL %u (%s); requires DISPATCH_LEVEL", t->Irql, IrqlName(t->Irql));
  }
  LockAcquire(SpinLock, LK_SPIN, FALSE, FALSE, "KeAcquireSpinLockAtDpcLevel");
  *SpinLock = (KSPIN_LOCK)t;
}

VOID KeReleaseSpinLockFromDpcLevel(PKSPIN_LOCK SpinLock)
{
  KSHIM_THREAD *t = kshim_self();
  if (t->Irql < DISPATCH_LEVEL) kshim_fail("VERIFIER", "IRQL: KeReleaseSpinLockFromDpcLevel called at IRQL %u", t->Irql);
  LockRelease(t, SpinLock, LK_SPIN, "KeReleaseSpinLockFromDpcLevel");
  *SpinLock = 0;
}

// ---- FAST_MUTEX（ExInitializeFastMutex 是 wdm.h 的内联函数，它调用 KeInitializeEvent 初始化其中的 Event） ----
VOID FASTCALL ExAcquireFastMutex(PFAST_MUTEX FastMutex)
{
  kshim_require_irql("ExAcquireFastMutex", APC_LEVEL);
  KSHIM_THREAD *t = kshim_self();
  KIRQL old = t->Irql;
  LockAcquire(FastMutex, LK_FAST, FALSE, FALSE, "ExAcquireFastMutex");
  SetIrql(t, APC_LEVEL);
  FastMutex->OldIrql = old;
}

VOID FASTCALL ExReleaseFastMutex(PFAST_MUTEX FastMutex)
{
  KSHIM_THREAD *t = kshim_self();
  if (t->Irql != APC_LEVEL) kshim_fail("VERIFIER", "IRQL: ExReleaseFastMutex called at IRQL %u; ExAcquireFastMutex left it at APC_LEVEL", t->Irql);
  LockRelease(t, FastMutex, LK_FAST, "ExReleaseFastMutex");
  SetIrql(t, (KIRQL)FastMutex->OldIrql);
}

// ---- KGUARDED_MUTEX ----
VOID FASTCALL KeInitializeGuardedMutex(PKGUARDED_MUTEX Mutex)
{
  LockReinit(Mutex, LK_GUARDED, "KeInitializeGuardedMutex");
  RtlZeroMemory(Mutex, sizeof *Mutex);
}

VOID FASTCALL KeAcquireGuardedMutex(PKGUARDED_MUTEX Mutex)
{
  kshim_require_irql("KeAcquireGuardedMutex", APC_LEVEL);
  KSHIM_THREAD *t = kshim_self();
  t->Guarded++;
  LockAcquire(Mutex, LK_GUARDED, FALSE, FALSE, "KeAcquireGuardedMutex");
}

VOID FASTCALL KeReleaseGuardedMutex(PKGUARDED_MUTEX Mutex)
{
  KSHIM_THREAD *t = kshim_self();
  LockRelease(t, Mutex, LK_GUARDED, "KeReleaseGuardedMutex");
  t->Guarded--;
}

// ---- 事件与 KMUTEX（DISPATCHER_HEADER.Type 取内核的对象类型值：0 通知事件、1 同步事件、2 互斥体、8/9 定时器） ----
VOID KeInitializeEvent(PRKEVENT Event, EVENT_TYPE Type, BOOLEAN State)
{
  // 作为 FAST_MUTEX 的成员被初始化时（ExInitializeFastMutex），即该 FAST_MUTEX 重新初始化。
  LockReinit((PUCHAR)Event - FIELD_OFFSET(FAST_MUTEX, Event), LK_FAST, "ExInitializeFastMutex");
  RtlZeroMemory(Event, sizeof *Event);
  Event->Header.Type = (UCHAR)Type;
  Event->Header.Size = (UCHAR)(sizeof *Event / sizeof(LONG));
  Event->Header.SignalState = State ? 1 : 0;
  InitializeListHead(&Event->Header.WaitListHead);
}

LONG KeSetEvent(PRKEVENT Event, KPRIORITY Increment, BOOLEAN Wait)
{
  UNREFERENCED_PARAMETER(Increment);
  UNREFERENCED_PARAMETER(Wait);
  kshim_require_irql("KeSetEvent", DISPATCH_LEVEL);
  return InterlockedExchange((LONG volatile *)&Event->Header.SignalState, 1);
}

LONG KeResetEvent(PRKEVENT Event)
{
  kshim_require_irql("KeResetEvent", DISPATCH_LEVEL);
  return InterlockedExchange((LONG volatile *)&Event->Header.SignalState, 0);
}

VOID KeClearEvent(PRKEVENT Event) { InterlockedExchange((LONG volatile *)&Event->Header.SignalState, 0); }
LONG KeReadStateEvent(PRKEVENT Event) { return Event->Header.SignalState; }

VOID KeInitializeMutex(PRKMUTEX Mutex, ULONG Level)
{
  UNREFERENCED_PARAMETER(Level);
  kshim_require_irql("KeInitializeMutex", PASSIVE_LEVEL);
  LockReinit(Mutex, LK_MUTEX, "KeInitializeMutex");
  RtlZeroMemory(Mutex, sizeof *Mutex);
  Mutex->Header.Type = 2;
  Mutex->Header.Size = (UCHAR)(sizeof *Mutex / sizeof(LONG));
  Mutex->Header.SignalState = 1;
  InitializeListHead(&Mutex->Header.WaitListHead);
}

LONG KeReleaseMutex(PRKMUTEX Mutex, BOOLEAN Wait)
{
  UNREFERENCED_PARAMETER(Wait);
  kshim_require_irql("KeReleaseMutex", DISPATCH_LEVEL);
  KSHIM_THREAD *t = kshim_self();
  LONG prev = Mutex->Header.SignalState;
  LONG depth = LockRelease(t, Mutex, LK_MUTEX, "KeReleaseMutex");
  t->Crit--;
  Mutex->Header.SignalState = 1 - depth;
  if (!depth) Mutex->OwnerThread = NULL;
  return prev;
}

// 等事件或定时器置位：WaitAll 为 FALSE 时任一置位即返回其序号（STATUS_WAIT_0 + i），为 TRUE 时全部置位才返回。
// 单线程时按虚拟时钟推进到下一个定时器到期再看；有工作线程时按真实时间等。
static NTSTATUS WaitObjects(ULONG Count, DISPATCHER_HEADER **H, BOOLEAN WaitAll, PLARGE_INTEGER Timeout, const char *Api)
{
  KSHIM_THREAD *t = kshim_self();
  ULONG64 now = kshim_clock_now();
  ULONG64 deadline = MAXULONG64;
  if (Timeout) {
    // 负值为相对时间（100 ns），正值为绝对系统时间；系统时间与中断时间在 kshim 中同步推进。
    LARGE_INTEGER sys;
    KeQuerySystemTime(&sys);
    deadline = Timeout->QuadPart <= 0 ? now + (ULONG64)(-Timeout->QuadPart)
             : (Timeout->QuadPart > sys.QuadPart ? now + (ULONG64)(Timeout->QuadPart - sys.QuadPart) : now);
  }
  unsigned long long start = 0;
  for (;;) {
    kshim_big_lock();
    LONG hit = -1;
    ULONG n = 0;
    for (ULONG i = 0; i < Count; i++) {
      if (H[i]->SignalState > 0) { n++; if (hit < 0) hit = (LONG)i; }
    }
    if (WaitAll ? n == Count : hit >= 0) {
      // 同步事件、同步定时器：满足一次等待后复位
      for (ULONG i = 0; i < Count; i++) {
        if ((WaitAll || i == (ULONG)hit) && (H[i]->Type == 1 || H[i]->Type == 9)) H[i]->SignalState = 0;
      }
      kshim_big_unlock();
      return WaitAll ? STATUS_SUCCESS : (NTSTATUS)(STATUS_WAIT_0 + hit);
    }
    kshim_big_unlock();
    if (kshim_clock_now() >= deadline) return STATUS_TIMEOUT;
    if (g_live) {
      if (!start) start = kshim_os_ms();
      unsigned long long waited = kshim_os_ms() - start;
      if (deadline != MAXULONG64 && waited * 10000 >= deadline - now) { kshim_sched_advance_to(deadline, TRUE); return STATUS_TIMEOUT; }
      if (waited > KSHIM_WAIT_MS) {
        kshim_fail("VERIFIER", "deadlock: %s: thread %lu waited %d ms for %lu object(s), first %p (type %u), never satisfied", Api, t->Index,
          KSHIM_WAIT_MS, Count, H[0], H[0]->Type);
      }
      kshim_os_yield();
      continue;
    }
    ULONG64 due;
    if (kshim_sched_next_due(&due) && due <= deadline) { kshim_sched_advance_to(due, TRUE); continue; }
    if (deadline != MAXULONG64) { kshim_sched_advance_to(deadline, TRUE); return STATUS_TIMEOUT; }
    kshim_fail("VERIFIER", "deadlock: %s: thread %lu waits forever for %lu object(s), first %p (type %u, not signaled); no timer is armed "
      "and no other thread is running", Api, t->Index, Count, H[0], H[0]->Type);
  }
}

static BOOLEAN IsSignalType(UCHAR Type) { return Type == 0 || Type == 1 || Type == 8 || Type == 9; }

NTSTATUS KeWaitForSingleObject(PVOID Object, KWAIT_REASON WaitReason, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable, PLARGE_INTEGER Timeout)
{
  UNREFERENCED_PARAMETER(WaitReason);
  UNREFERENCED_PARAMETER(WaitMode);
  UNREFERENCED_PARAMETER(Alertable);
  BOOLEAN zero = Timeout && Timeout->QuadPart == 0;
  kshim_require_irql(zero ? "KeWaitForSingleObject (zero timeout)" : "KeWaitForSingleObject", zero ? DISPATCH_LEVEL : APC_LEVEL);
  DISPATCHER_HEADER *h = (DISPATCHER_HEADER *)Object;
  if (h->Type == 2) {
    PRKMUTEX m = (PRKMUTEX)Object;
    if (!LockAcquire(m, LK_MUTEX, FALSE, zero, "KeWaitForSingleObject(KMUTEX)")) return STATUS_TIMEOUT;
    KSHIM_THREAD *t = kshim_self();
    t->Crit++;
    m->OwnerThread = (PKTHREAD)t;
    m->Header.SignalState--;
    return STATUS_SUCCESS;
  }
  if (!IsSignalType(h->Type)) {
    kshim_fail("VERIFIER", "unsupported: KeWaitForSingleObject on object %p of dispatcher type %u; kshim supports events, timers and KMUTEX",
      Object, h->Type);
  }
  return WaitObjects(1, &h, FALSE, Timeout, "KeWaitForSingleObject");
}

// 只支持事件与定时器（KMUTEX 与它们混在一起等的写法 kshim 不模拟）。
NTSTATUS KeWaitForMultipleObjects(ULONG Count, PVOID Object[], WAIT_TYPE WaitType, KWAIT_REASON WaitReason, KPROCESSOR_MODE WaitMode,
  BOOLEAN Alertable, PLARGE_INTEGER Timeout, PKWAIT_BLOCK WaitBlockArray)
{
  UNREFERENCED_PARAMETER(WaitReason);
  UNREFERENCED_PARAMETER(WaitMode);
  UNREFERENCED_PARAMETER(Alertable);
  BOOLEAN zero = Timeout && Timeout->QuadPart == 0;
  kshim_require_irql(zero ? "KeWaitForMultipleObjects (zero timeout)" : "KeWaitForMultipleObjects", zero ? DISPATCH_LEVEL : APC_LEVEL);
  DISPATCHER_HEADER *h[KSHIM_MAX_WAIT];
  if (Count == 0 || Count > KSHIM_MAX_WAIT) kshim_fail("VERIFIER", "KeWaitForMultipleObjects: Count %lu outside 1..%d", Count, KSHIM_MAX_WAIT);
  if (Count > THREAD_WAIT_OBJECTS && !WaitBlockArray) {
    kshim_fail("VERIFIER", "KeWaitForMultipleObjects: %lu objects need a WaitBlockArray (THREAD_WAIT_OBJECTS is %d)", Count, THREAD_WAIT_OBJECTS);
  }
  for (ULONG i = 0; i < Count; i++) {
    h[i] = (DISPATCHER_HEADER *)Object[i];
    if (!IsSignalType(h[i]->Type)) {
      kshim_fail("VERIFIER", "unsupported: KeWaitForMultipleObjects object %lu (%p) has dispatcher type %u; kshim supports events and timers",
        i, Object[i], h[i]->Type);
    }
  }
  return WaitObjects(Count, h, WaitType == WaitAll, Timeout, "KeWaitForMultipleObjects");
}

// ---- ERESOURCE ----
static KSHIM_THREAD *ThreadFromId(ERESOURCE_THREAD Id)
{
  for (LONG i = 0; i < g_nthreads; i++) if ((ERESOURCE_THREAD)&g_threads[i] == Id) return &g_threads[i];
  return NULL;
}

NTSTATUS ExInitializeResourceLite(PERESOURCE Resource)
{
  kshim_require_irql("ExInitializeResourceLite", DISPATCH_LEVEL);
  LockReinit(Resource, LK_ERES, "ExInitializeResourceLite");
  RtlZeroMemory(Resource, sizeof *Resource);
  kshim_big_lock();
  g_locks[LockGet(Resource, LK_ERES, "ExInitializeResourceLite")].Live = TRUE;
  kshim_big_unlock();
  return STATUS_SUCCESS;
}

NTSTATUS ExDeleteResourceLite(PERESOURCE Resource)
{
  kshim_require_irql("ExDeleteResourceLite", APC_LEVEL);
  kshim_big_lock();
  LONG li = LockFind(Resource);
  if (li < 0 || !g_locks[li].Live) kshim_fail("VERIFIER", "ERESOURCE: ExDeleteResourceLite on %p, which is not an initialized ERESOURCE", Resource);
  if (g_locks[li].Owner || g_locks[li].Shared) {
    kshim_fail("VERIFIER", "ERESOURCE: ExDeleteResourceLite on %s still held (exclusive owner thread %ld, %ld shared)", LockDesc(li),
      LockOwnerIndex(&g_locks[li]), g_locks[li].Shared);
  }
  LockDrop(li);
  kshim_big_unlock();
  return STATUS_SUCCESS;
}

static BOOLEAN EresAcquire(PERESOURCE Resource, BOOLEAN Shared, BOOLEAN Wait, const char *Api)
{
  kshim_require_irql(Api, APC_LEVEL);
  KSHIM_THREAD *t = kshim_self();
  if (t->Irql == PASSIVE_LEVEL && t->Crit == 0 && t->Guarded == 0) {
    kshim_fail("VERIFIER", "ERESOURCE: %s on %p at PASSIVE_LEVEL outside a critical region (KeEnterCriticalRegion missing)", Api, Resource);
  }
  kshim_big_lock();
  LONG li = LockFind(Resource);
  if (li < 0 || !g_locks[li].Live) kshim_fail("VERIFIER", "ERESOURCE: %s on %p before ExInitializeResourceLite", Api, Resource);
  kshim_big_unlock();
  return LockAcquire(Resource, LK_ERES, Shared, !Wait, Api);
}

BOOLEAN ExAcquireResourceExclusiveLite(PERESOURCE Resource, BOOLEAN Wait) { return EresAcquire(Resource, FALSE, Wait, "ExAcquireResourceExclusiveLite"); }
BOOLEAN ExAcquireResourceSharedLite(PERESOURCE Resource, BOOLEAN Wait) { return EresAcquire(Resource, TRUE, Wait, "ExAcquireResourceSharedLite"); }

VOID FASTCALL ExReleaseResourceLite(PERESOURCE Resource)
{
  kshim_require_irql("ExReleaseResourceLite", DISPATCH_LEVEL);
  LockRelease(kshim_self(), Resource, LK_ERES, "ExReleaseResourceLite");
}

VOID ExReleaseResourceForThreadLite(PERESOURCE Resource, ERESOURCE_THREAD ResourceThreadId)
{
  kshim_require_irql("ExReleaseResourceForThreadLite", DISPATCH_LEVEL);
  KSHIM_THREAD *owner = ThreadFromId(ResourceThreadId);
  if (!owner) {
    kshim_fail("VERIFIER", "ERESOURCE: ExReleaseResourceForThreadLite on %p with thread id 0x%Ix, which ExGetCurrentResourceThread never returned",
      Resource, ResourceThreadId);
  }
  LockRelease(owner, Resource, LK_ERES, "ExReleaseResourceForThreadLite");
}

BOOLEAN ExIsResourceAcquiredExclusiveLite(PERESOURCE Resource)
{
  kshim_big_lock();
  LONG li = LockFind(Resource);
  BOOLEAN r = li >= 0 && g_locks[li].Owner == kshim_self();
  kshim_big_unlock();
  return r;
}

ULONG ExIsResourceAcquiredSharedLite(PERESOURCE Resource) { return HeldCount(kshim_self(), Resource); }

// ---- 临界区 ----
VOID KeEnterCriticalRegion(VOID)
{
  kshim_require_irql("KeEnterCriticalRegion", APC_LEVEL);
  kshim_self()->Crit++;
}

VOID KeLeaveCriticalRegion(VOID)
{
  KSHIM_THREAD *t = kshim_self();
  if (t->Crit <= 0) kshim_fail("VERIFIER", "critical region: KeLeaveCriticalRegion without a matching KeEnterCriticalRegion (thread %lu)", t->Index);
  t->Crit--;
  if (t->Crit == 0 && t->Guarded == 0 && t->Irql == PASSIVE_LEVEL) {
    for (ULONG i = 0; i < t->Held; i++) {
      if (t->Stack[i].Kind == LK_ERES) {
        kshim_big_lock();
        kshim_fail("VERIFIER", "critical region: thread %lu leaves its critical region while holding %s", t->Index, LockDesc(LockFind(t->Stack[i].Lock)));
      }
    }
  }
}

// ---- EX_RUNDOWN_REF：Count 的第 0 位表示已开始拆除，其余位为引用数 × 2 ----
VOID FASTCALL ExInitializeRundownProtection(PEX_RUNDOWN_REF RunRef) { RunRef->Count = 0; }
VOID FASTCALL ExReInitializeRundownProtection(PEX_RUNDOWN_REF RunRef) { RunRef->Count = 0; }
VOID FASTCALL ExRundownCompleted(PEX_RUNDOWN_REF RunRef) { RunRef->Count = 1; }

BOOLEAN FASTCALL ExAcquireRundownProtection(PEX_RUNDOWN_REF RunRef)
{
  kshim_require_irql("ExAcquireRundownProtection", DISPATCH_LEVEL);
  for (;;) {
    LONG64 c = (LONG64)RunRef->Count;
    if (c & 1) return FALSE;
    if (InterlockedCompareExchange64((LONG64 volatile *)&RunRef->Count, c + 2, c) == c) return TRUE;
  }
}

VOID FASTCALL ExReleaseRundownProtection(PEX_RUNDOWN_REF RunRef)
{
  kshim_require_irql("ExReleaseRundownProtection", DISPATCH_LEVEL);
  for (;;) {
    LONG64 c = (LONG64)RunRef->Count;
    if (c < 2) kshim_fail("VERIFIER", "rundown: ExReleaseRundownProtection on %p without a matching acquire (Count 0x%llx)", RunRef, c);
    if (InterlockedCompareExchange64((LONG64 volatile *)&RunRef->Count, c - 2, c) == c) return;
  }
}

VOID FASTCALL ExWaitForRundownProtectionRelease(PEX_RUNDOWN_REF RunRef)
{
  kshim_require_irql("ExWaitForRundownProtectionRelease", APC_LEVEL);
  InterlockedOr64((LONG64 volatile *)&RunRef->Count, 1);
  unsigned long long start = kshim_os_ms();
  while (RunRef->Count != 1) {
    if (g_live == 0 || kshim_os_ms() - start > KSHIM_WAIT_MS) {
      kshim_fail("VERIFIER", "deadlock: ExWaitForRundownProtectionRelease on %p waits for %llu reference(s) that no running thread releases",
        RunRef, (ULONG64)(RunRef->Count >> 1));
    }
    kshim_os_yield();
  }
}

// ---- 工作线程 ----
typedef struct {
  VOID (*Fn)(PVOID);
  PVOID Ctx;
  void *Os;
} KSHIM_WORKER;

static unsigned __stdcall WorkerMain(void *P)
{
  KSHIM_WORKER *w = (KSHIM_WORKER *)P;
  KSHIM_THREAD *t = kshim_self();
  w->Fn(w->Ctx);
  // 交给别的线程代为释放的 ERESOURCE 可以留着；其余的锁、IRQL 与临界区须在线程返回前复原。
  ULONG held = 0;
  for (ULONG i = 0; i < t->Held; i++) if (t->Stack[i].Kind != LK_ERES) held++;
  if (t->Irql != PASSIVE_LEVEL || held || t->Guarded) {
    kshim_fail("VERIFIER", "thread exit: worker thread %lu returns at IRQL %u holding %lu lock(s), guarded region %ld", t->Index, t->Irql, held, t->Guarded);
  }
  return 0;
}

PVOID kshim_thread_start(VOID (*Fn)(PVOID), PVOID Ctx)
{
  kshim_require_irql("kshim_thread_start", PASSIVE_LEVEL);
  KSHIM_WORKER *w = (KSHIM_WORKER *)calloc(1, sizeof *w);
  if (!w) kshim_fail("VERIFIER", "kshim_thread_start: out of host memory");
  w->Fn = Fn;
  w->Ctx = Ctx;
  InterlockedIncrement(&g_live);
  w->Os = kshim_os_thread_start(WorkerMain, w);
  if (!w->Os) kshim_fail("VERIFIER", "kshim_thread_start: _beginthreadex failed");
  return w;
}

VOID kshim_thread_join(PVOID Thread)
{
  KSHIM_WORKER *w = (KSHIM_WORKER *)Thread;
  kshim_os_thread_join(w->Os);
  InterlockedDecrement(&g_live);
  free(w);
}

// ---- EX_SPIN_LOCK 的独占方式：与 KSPIN_LOCK 同一套检查（IRQL、锁序、重入），锁记录按地址登记 ----
// 锁变量本身不写：EX_SPIN_LOCK 只有 4 字节，驱动也不读它。
KIRQL ExAcquireSpinLockExclusive(PEX_SPIN_LOCK SpinLock)
{
  kshim_require_irql("ExAcquireSpinLockExclusive", DISPATCH_LEVEL);
  KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
  LockAcquire((const VOID *)(ULONG_PTR)SpinLock, LK_SPIN, FALSE, FALSE, "ExAcquireSpinLockExclusive");   // PEX_SPIN_LOCK 带 volatile，锁记录只按地址
  return old;
}

VOID ExReleaseSpinLockExclusive(PEX_SPIN_LOCK SpinLock, KIRQL OldIrql)
{
  KSHIM_THREAD *t = kshim_self();
  if (t->Irql != DISPATCH_LEVEL) kshim_fail("VERIFIER", "IRQL: ExReleaseSpinLockExclusive called at IRQL %u; the lock holder runs at DISPATCH_LEVEL", t->Irql);
  if (OldIrql > DISPATCH_LEVEL) kshim_fail("VERIFIER", "IRQL: ExReleaseSpinLockExclusive restores IRQL %u above DISPATCH_LEVEL", OldIrql);
  LockRelease(t, (const VOID *)(ULONG_PTR)SpinLock, LK_SPIN, "ExReleaseSpinLockExclusive");
  SetIrql(t, OldIrql);
}

// ---- 其余 ----
VOID kshim_set_process_id(HANDLE Pid) { kshim_self()->Pid = Pid; }
HANDLE PsGetCurrentProcessId(VOID) { return kshim_self()->Pid; }
// 线程号按 kshim 的线程序号给，乘 4 与系统的句柄值同一粒度；同一线程恒定，不同线程不同。
HANDLE PsGetCurrentThreadId(VOID) { return (HANDLE)(ULONG_PTR)(kshim_self()->Index * 4u); }
KPROCESSOR_MODE ExGetPreviousMode(VOID) { return KernelMode; }

VOID KeBugCheckEx(ULONG BugCheckCode, ULONG_PTR P1, ULONG_PTR P2, ULONG_PTR P3, ULONG_PTR P4)
{
  kshim_fail("VERIFIER", "bugcheck: the driver called KeBugCheckEx(0x%lX, 0x%Ix, 0x%Ix, 0x%Ix, 0x%Ix)", BugCheckCode, P1, P2, P3, P4);
}

// ---- 用例 ----
VOID kshim_sync_reset(VOID)
{
  kshim_big_lock();
  for (ULONG i = 0; i < g_nlocks; i++) {
    if (g_locks[i].Addr && (g_locks[i].Owner || g_locks[i].Shared)) {
      kshim_fail("VERIFIER", "case begin: %s is still held by thread %ld", LockDesc((LONG)i), LockOwnerIndex(&g_locks[i]));
    }
  }
  RtlZeroMemory(g_locks, sizeof g_locks);
  RtlZeroMemory(g_edge, sizeof g_edge);
  g_nlocks = 0;
  kshim_big_unlock();
}

VOID kshim_sync_case_end(VOID)
{
  if (g_live) kshim_fail("VERIFIER", "case end: %ld worker thread(s) not joined (kshim_thread_join missing)", g_live);
  kshim_big_lock();
  for (LONG i = 0; i < g_nthreads; i++) {
    KSHIM_THREAD *t = &g_threads[i];
    if (t->Held) kshim_fail("VERIFIER", "case end: thread %lu still holds %lu lock(s), last %s", t->Index, t->Held, LockDesc(LockFind(t->Stack[t->Held - 1].Lock)));
    if (t->Irql != PASSIVE_LEVEL) kshim_fail("VERIFIER", "case end: thread %lu is at IRQL %u (%s), not PASSIVE_LEVEL", t->Index, t->Irql, IrqlName(t->Irql));
    if (t->Crit || t->Guarded) kshim_fail("VERIFIER", "case end: thread %lu is inside %ld critical region(s), %ld guarded region(s)", t->Index, t->Crit, t->Guarded);
  }
  for (ULONG i = 0; i < g_nlocks; i++) {
    if (g_locks[i].Addr && g_locks[i].Live) {
      kshim_fail("VERIFIER", "case end: %s was initialized but not deleted (ExDeleteResourceLite missing)", LockDesc((LONG)i));
    }
  }
  kshim_big_unlock();
}

VOID kshim_sync_on_free(const VOID *Va, SIZE_T Size, const char *Api)
{
  const UCHAR *lo = (const UCHAR *)Va, *hi = lo + Size;
  kshim_big_lock();
  for (ULONG i = 0; i < g_nlocks; i++) {
    const UCHAR *a = (const UCHAR *)g_locks[i].Addr;
    if (!a || a < lo || a >= hi) continue;
    if (g_locks[i].Owner || g_locks[i].Shared) {
      kshim_fail("VERIFIER", "freeing pool: %s frees %p (%Iu bytes) containing %s held by thread %ld", Api, Va, Size, LockDesc((LONG)i),
        LockOwnerIndex(&g_locks[i]));
    }
    if (g_locks[i].Live) {
      kshim_fail("VERIFIER", "freeing pool: %s frees %p (%Iu bytes) containing %s that was not deleted (ExDeleteResourceLite missing)", Api,
        Va, Size, LockDesc((LONG)i));
    }
    LockDrop((LONG)i);
  }
  kshim_big_unlock();
}

VOID kshim_case_begin(const char *Name)
{
  KSHIM_THREAD *t = kshim_self();
  snprintf(g_case, sizeof g_case, "%s", Name);
  if (t->Irql != PASSIVE_LEVEL) kshim_fail("VERIFIER", "case begin: thread %lu is at IRQL %u", t->Index, t->Irql);
  kshim_sched_reset();
  kshim_sync_reset();
  kshim_mmio_reset();
  kshim_mem_reset();
}

VOID kshim_case_end(VOID)
{
  kshim_sched_case_end();
  kshim_sync_case_end();
  kshim_mmio_case_end();
  kshim_mem_case_end();
}

// ---- 生产代码的持锁断言（rk3588gpu.h 的 RkgLockAssertHeld、render.h 的 RkgHwGateAssert*） ----
VOID kshim_lock_assert_held(const VOID *Lock, BOOLEAN Exclusive, const char *Func, const char *What)
{
  KSHIM_THREAD *t = kshim_self();
  ULONG n = 0, sh = 0;
  kshim_big_lock();
  for (ULONG i = 0; i < t->Held; i++) {
    if (t->Stack[i].Lock == Lock) { n++; if (t->Stack[i].Shared) sh++; }
  }
  if (n != 0 && !(Exclusive && sh == n)) { kshim_big_unlock(); return; }
  LONG li = LockFind(Lock);
  if (n == 0) {
    kshim_fail("VERIFIER", "lock not held: %s requires %s (%s) held by the current thread; thread %lu holds %lu lock(s)%s%s",
      Func, What, li >= 0 ? LockDesc(li) : "never acquired", t->Index, t->Held, t->Held ? ", last " : "",
      t->Held ? LockDesc(LockFind(t->Stack[t->Held - 1].Lock)) : "");
  }
  kshim_fail("VERIFIER", "lock held shared: %s requires %s (%s) held exclusive; thread %lu holds it shared", Func, What,
    LockDesc(li), t->Index);
}
